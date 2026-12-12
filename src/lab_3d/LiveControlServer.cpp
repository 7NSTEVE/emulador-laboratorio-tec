#include "LiveControlServer.h"
#include "ScreenRenderer.h"

#include <QClipboard>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QHostAddress>
#include <QJsonDocument>
#include <QMetaObject>
#include <algorithm>
#include <cmath>

namespace lab3d {
namespace {

QJsonObject schemaObj(const QString& name, const QString& desc, const QJsonObject& props = {}, const QStringList& req = {}) {
    QJsonObject in;
    in["type"] = "object";
    in["properties"] = props;
    if (!req.isEmpty()) {
        QJsonArray ra;
        for (const auto& r : req) ra.append(r);
        in["required"] = ra;
    }
    return QJsonObject{{"name", name}, {"description", desc}, {"inputSchema", in}};
}

QJsonObject prop(const QString& type, const QString& desc = {}) {
    QJsonObject o{{"type", type}};
    if (!desc.isEmpty()) o["description"] = desc;
    return o;
}

QJsonObject propEnum(const QString& type, const QStringList& vals) {
    QJsonArray a;
    for (const auto& v : vals) a.append(v);
    return QJsonObject{{"type", type}, {"enum", a}};
}

} // namespace

LiveControlServer::LiveControlServer(LabBridge* bridge,
                                     AiAgentManager* aiManager,
                                     const ValidatedAssets* assets,
                                     QObject* parent)
    : QObject(parent), m_bridge(bridge), m_ai(aiManager), m_assets(assets) {
    m_discoveryPath = QDir(QString::fromStdString(lab::ai::defaultUserConfigDir())).filePath("live_instance.json");
    if (m_ai) {
        connect(m_ai, &AiAgentManager::aiConfigChanged, this, &LiveControlServer::aiChanged);
        connect(m_ai, &AiAgentManager::transcriptChanged, this, &LiveControlServer::aiChanged);
    }
}

QString LiveControlServer::mcpClientSnippet() const {
    return QString(
        "{\n"
        "  \"mcpServers\": {\n"
        "    \"tec-electronics-lab\": {\n"
        "      \"command\": \"python\",\n"
        "      \"args\": [\"D:/Proyectos/Emulador Electrónica/tools/lab_mcp_server.py\"],\n"
        "      \"env\": { \"LAB_LIVE_URL\": \"%1\" }\n"
        "    }\n"
        "  }\n"
        "}"
    ).arg(endpointUrl().isEmpty() ? QString("http://127.0.0.1:18421/mcp") : endpointUrl());
}

QVariantList LiveControlServer::keyRingForProvider(const QString& providerId) const {
    return m_ai ? m_ai->keyRingStatusVariant(providerId) : QVariantList{};
}

QVariantMap LiveControlServer::configureAiProvider(const QString& id, const QString& baseUrl,
                                                   const QString& model, const QString& strategy, bool setActive) {
    bool ok = false;
    QJsonObject res = executeTool("ai_configure_provider", QJsonObject{
        {"provider_id", id}, {"base_url", baseUrl}, {"model", model},
        {"strategy", strategy}, {"set_active", setActive}
    }, ok);
    res["ok"] = ok;
    return res.toVariantMap();
}

QVariantMap LiveControlServer::addAiApiKey(const QString& providerId, const QString& label, const QString& rawKey) {
    bool ok = false;
    QJsonObject res = executeTool("ai_add_api_key", QJsonObject{
        {"provider_id", providerId}, {"label", label}, {"api_key", rawKey}
    }, ok);
    res["ok"] = ok;
    return res.toVariantMap();
}

QVariantMap LiveControlServer::removeAiApiKey(const QString& providerId, const QString& label) {
    bool ok = false;
    QJsonObject res = executeTool("ai_remove_api_key", QJsonObject{
        {"provider_id", providerId}, {"label", label}
    }, ok);
    res["ok"] = ok;
    return res.toVariantMap();
}

void LiveControlServer::resetAiKeyCooldowns(const QString& providerId) {
    bool ok = false;
    (void)executeTool("ai_reset_key_cooldowns", QJsonObject{{"provider_id", providerId}}, ok);
}

QVariantMap LiveControlServer::runInternalAiPrompt(const QString& prompt, const QString& providerId) {
    bool ok = false;
    QJsonObject args{{"prompt", prompt}};
    if (!providerId.isEmpty()) args["provider_id"] = providerId;
    QJsonObject res = executeTool("ai_run_agent_prompt", args, ok);
    res["ok"] = ok;
    return res.toVariantMap();
}

void LiveControlServer::clearAiTranscript() {
    if (m_ai) m_ai->clearTranscript();
}

void LiveControlServer::copyMcpSnippetToClipboard() {
    if (auto* cb = QGuiApplication::clipboard()) {
        cb->setText(mcpClientSnippet());
    }
}

LiveControlServer::~LiveControlServer() {
    stop();
}

bool LiveControlServer::start(quint16 preferredPort) {
    stop();
    m_server = new QTcpServer(this);
    connect(m_server, &QTcpServer::newConnection, this, &LiveControlServer::onNewConnection);
    bool ok = m_server->listen(QHostAddress::LocalHost, preferredPort);
    if (!ok && preferredPort != 0) {
        ok = m_server->listen(QHostAddress::LocalHost, 0);
    }
    if (!ok) {
        delete m_server;
        m_server = nullptr;
        m_port = 0;
        emit serverStatusChanged();
        return false;
    }
    m_port = m_server->serverPort();
    writeDiscoveryFile();
    emit serverStatusChanged();
    return true;
}

void LiveControlServer::stop() {
    removeDiscoveryFile();
    if (m_server) {
        m_server->close();
        m_server->deleteLater();
        m_server = nullptr;
    }
    m_buffers.clear();
    m_port = 0;
    emit serverStatusChanged();
}

QString LiveControlServer::endpointUrl() const {
    return m_port > 0 ? QString("http://127.0.0.1:%1/mcp").arg(m_port) : QString();
}

void LiveControlServer::writeDiscoveryFile() {
    if (m_discoveryPath.isEmpty() || m_port == 0) return;
    QDir().mkpath(QFileInfo(m_discoveryPath).absolutePath());
    QJsonObject d;
    d["app"] = "tec-electronics-lab-3d";
    d["protocol"] = "mcp-jsonrpc-2.0";
    d["pid"] = static_cast<qint64>(QCoreApplication::applicationPid());
    d["host"] = "127.0.0.1";
    d["port"] = static_cast<int>(m_port);
    d["url"] = endpointUrl();
    d["health_url"] = QString("http://127.0.0.1:%1/health").arg(m_port);
    d["started_utc"] = QDateTime::currentDateTimeUtc().toString(Qt::ISODate);
    QFile f(m_discoveryPath);
    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        f.write(QJsonDocument(d).toJson(QJsonDocument::Indented));
    }
}

void LiveControlServer::removeDiscoveryFile() {
    if (m_discoveryPath.isEmpty()) return;
    QFile f(m_discoveryPath);
    if (!f.exists()) return;
    if (f.open(QIODevice::ReadOnly)) {
        QJsonObject d = QJsonDocument::fromJson(f.readAll()).object();
        f.close();
        // Solo borrar si el descriptor corresponde a este PID
        if (d.value("pid").toVariant().toLongLong() == QCoreApplication::applicationPid()) {
            QFile::remove(m_discoveryPath);
        }
    }
}

void LiveControlServer::onNewConnection() {
    while (m_server && m_server->hasPendingConnections()) {
        QTcpSocket* sock = m_server->nextPendingConnection();
        connect(sock, &QTcpSocket::readyRead, this, &LiveControlServer::onSocketReadyRead);
        connect(sock, &QTcpSocket::disconnected, this, &LiveControlServer::onSocketDisconnected);
    }
}

void LiveControlServer::onSocketDisconnected() {
    auto* sock = qobject_cast<QTcpSocket*>(sender());
    if (!sock) return;
    m_buffers.remove(sock);
    sock->deleteLater();
}

void LiveControlServer::sendHttpResponse(QTcpSocket* sock, int statusCode, const QByteArray& statusText,
                                         const QByteArray& contentType, const QByteArray& body) {
    if (!sock) return;
    QByteArray hdr;
    hdr.append("HTTP/1.1 " + QByteArray::number(statusCode) + " " + statusText + "\r\n");
    hdr.append("Content-Type: " + contentType + "\r\n");
    hdr.append("Content-Length: " + QByteArray::number(body.size()) + "\r\n");
    hdr.append("Connection: close\r\n");
    hdr.append("Cache-Control: no-store\r\n\r\n");
    sock->write(hdr);
    sock->write(body);
    sock->flush();
    sock->disconnectFromHost();
}

void LiveControlServer::onSocketReadyRead() {
    auto* sock = qobject_cast<QTcpSocket*>(sender());
    if (!sock) return;
    QByteArray& buf = m_buffers[sock];
    buf.append(sock->readAll());
    if (buf.size() > 2 * 1024 * 1024) {
        sendHttpResponse(sock, 413, "Payload Too Large", "application/json", "{\"error\":\"payload too large\"}");
        m_buffers.remove(sock);
        return;
    }
    int hdrEnd = buf.indexOf("\r\n\r\n");
    if (hdrEnd < 0) return;

    QByteArray headBytes = buf.left(hdrEnd);
    QList<QByteArray> lines = headBytes.split('\n');
    if (lines.isEmpty()) return;
    QList<QByteArray> reqLine = lines.first().trimmed().split(' ');
    if (reqLine.size() < 2) {
        sendHttpResponse(sock, 400, "Bad Request", "application/json", "{\"error\":\"bad request\"}");
        m_buffers.remove(sock);
        return;
    }
    QByteArray method = reqLine[0].toUpper();
    QByteArray path = reqLine[1];
    int contentLen = 0;
    for (int i = 1; i < lines.size(); ++i) {
        QByteArray l = lines[i].trimmed();
        int col = l.indexOf(':');
        if (col > 0 && l.left(col).trimmed().toLower() == "content-length") {
            contentLen = l.mid(col + 1).trimmed().toInt();
        }
    }
    const int bodyStart = hdrEnd + 4;
    if (buf.size() < bodyStart + contentLen) return; // Esperar resto del body

    QByteArray body = buf.mid(bodyStart, contentLen);
    m_buffers.remove(sock);

    if (method == "GET" && (path == "/health" || path == "/")) {
        QJsonObject h;
        h["status"] = "ok";
        h["app"] = "tec-electronics-lab-3d";
        h["pid"] = static_cast<qint64>(QCoreApplication::applicationPid());
        h["port"] = static_cast<int>(m_port);
        h["controls_count"] = m_assets ? m_assets->controls.size() : 0;
        h["tools_count"] = toolSchemas().size();
        h["active_solver"] = m_bridge ? m_bridge->activeSolverLabel() : QString();
        h["ai_provider"] = m_ai ? m_ai->activeProviderId() : QString();
        sendHttpResponse(sock, 200, "OK", "application/json; charset=utf-8",
                         QJsonDocument(h).toJson(QJsonDocument::Compact));
        return;
    }

    if (method == "POST" && (path == "/mcp" || path == "/rpc")) {
        QJsonParseError pe{};
        QJsonDocument jdoc = QJsonDocument::fromJson(body, &pe);
        if (pe.error != QJsonParseError::NoError || !jdoc.isObject()) {
            QJsonObject err{{"jsonrpc", "2.0"}, {"id", QJsonValue::Null},
                            {"error", QJsonObject{{"code", -32700}, {"message", "Parse error"}}}};
            sendHttpResponse(sock, 400, "Bad Request", "application/json; charset=utf-8",
                             QJsonDocument(err).toJson(QJsonDocument::Compact));
            return;
        }
        QJsonObject resp = handleJsonRpc(jdoc.object());
        sendHttpResponse(sock, 200, "OK", "application/json; charset=utf-8",
                         QJsonDocument(resp).toJson(QJsonDocument::Compact));
        return;
    }

    sendHttpResponse(sock, 404, "Not Found", "application/json", "{\"error\":\"not found\"}");
}

QJsonObject LiveControlServer::buildStateSnapshot() const {
    QJsonObject res;
    if (!m_bridge) return res;
    std::string stStr = lab::benchStateToJson(m_bridge->state());
    std::string outStr = lab::benchOutputToJson(m_bridge->state(), m_bridge->output());
    res["mode"] = "live_3d";
    res["state"] = QJsonDocument::fromJson(QByteArray::fromStdString(stStr)).object();
    res["output"] = QJsonDocument::fromJson(QByteArray::fromStdString(outStr)).object();

    QJsonObject ui;
    ui["active_tool"] = m_bridge->activeTool();
    ui["wire_color"] = m_bridge->wireColor();
    ui["custom_comp_kind"] = m_bridge->customCompKind();
    ui["custom_comp_value"] = m_bridge->customCompValue();
    ui["can_undo"] = m_bridge->canUndo();
    ui["can_redo"] = m_bridge->canRedo();
    ui["status_notice"] = m_bridge->statusNotice();
    if (m_window) {
        ui["active_view"] = m_window->property("activeView").toString();
        ui["dark_theme"] = m_window->property("darkTheme").toBool();
        ui["drawer_open"] = m_window->property("drawerOpen").toBool();
        ui["ai_panel_open"] = m_window->property("aiPanelOpen").toBool();
        QVariant camV;
        if (QMetaObject::invokeMethod(m_window, "cameraSummary", Q_RETURN_ARG(QVariant, camV))) {
            ui["camera_summary"] = camV.toString();
        }
    }
    res["ui"] = ui;
    res["mcp"] = QJsonObject{{"listening", isListening()}, {"url", endpointUrl()}, {"calls", m_callCount}};
    if (m_ai) {
        res["ai"] = QJsonObject{
            {"active_provider", m_ai->activeProviderId()},
            {"vault_backend", m_ai->vaultBackendName()}
        };
    }
    return res;
}

QJsonArray LiveControlServer::toolSchemas() const {
    QJsonArray t;
    // 1. Estado, inventario, escena 3D y UI
    t.append(schemaObj("lab_state", "Devuelve estado físico completo, salida del solver, cámara/UI 3D, MCP y proveedor IA activo."));
    t.append(schemaObj("list_instruments", "Lista los 4 instrumentos físicos modelados del laboratorio TEC EL-2110."));
    t.append(schemaObj("list_3d_controls", "Lista los 58 controles físicos 3D (perillas, botones, conectores BNC/jacks) con su ángulo, estado y descripción."));
    t.append(schemaObj("activate_3d_control", "Acciona cualquiera de los 58 controles físicos 3D (clic en botón/jack o giro de perilla con delta_steps).",
        {{"control_id", prop("string", "ID exacto de control 3D (ej. GDS_JACK_CH1, GDS_KNOB_CH1_VDIV, GPE_BTN_SERIES)")},
         {"delta_steps", prop("integer", "Pasos positivos/negativos para perillas (0 o 1 para botones)")}}, {"control_id"}));
    t.append(schemaObj("set_camera_view", "Cambia la vista de cámara 3D del laboratorio (Mesa, Hantek, GDS-1202B, GDM-8341, GPE-2323, Protoboard) o ajusta órbita libre.",
        {{"view", prop("string")}, {"yaw", prop("number")}, {"pitch", prop("number")}, {"distance", prop("number")}}));
    t.append(schemaObj("set_ui_config", "Configura la interfaz 3D en vivo: tema claro/oscuro, panel de controles, panel de Agente IA/MCP, modo operativo y herramienta de protoboard.",
        {{"dark_theme", prop("boolean")}, {"drawer_open", prop("boolean")}, {"ai_panel_open", prop("boolean")},
         {"op_mode", prop("integer")}, {"active_tool", prop("string")}, {"wire_color", prop("integer")},
         {"custom_comp_kind", prop("string")}, {"custom_comp_value", prop("number")}}));
    t.append(schemaObj("capture_3d_viewport", "Captura una imagen PNG real de la ventana GPU 3D actual de lab_3d.exe.",
        {{"path", prop("string", "Ruta absoluta de salida .png")}}, {"path"}));

    // 2. Protoboard libre, componentes, pines, cables, undo/redo, proyectos
    t.append(schemaObj("set_preset", "Carga uno de los presets del laboratorio (0..14; 5=mesa vacía, 6=RC 5V, 7=Lab 8).",
        {{"preset_id", prop("integer")}}, {"preset_id"}));
    t.append(schemaObj("clear_breadboard", "Vacía completamente la protoboard (mesa vacía sin componentes, cables ni sondas)."));
    t.append(schemaObj("place_component", "Coloca o actualiza un componente (R, C, L, D, POT) entre dos orificios.",
        {{"id", prop("string")}, {"kind", propEnum("string", {"R", "C", "L", "D", "POT"})},
         {"a", prop("string")}, {"b", prop("string")}, {"nominal", prop("number")},
         {"tol_pct", prop("number")}, {"esr", prop("number")}, {"pot_pos", prop("number")}, {"tag", prop("string")}},
        {"kind", "a", "b", "nominal"}));
    t.append(schemaObj("move_component", "Mueve ambos terminales de un componente existente a nuevos orificios.",
        {{"id", prop("string")}, {"a", prop("string")}, {"b", prop("string")}}, {"id", "a", "b"}));
    t.append(schemaObj("move_component_pin", "Mueve una sola patilla (A o B) de un componente existente.",
        {{"id", prop("string")}, {"pin", propEnum("string", {"A", "B"})}, {"endpoint", prop("string")}}, {"id", "pin", "endpoint"}));
    t.append(schemaObj("disconnect_pin", "Desconecta o reconecta individualmente la patilla A o B de un componente (circuito abierto físico real).",
        {{"id", prop("string")}, {"pin", propEnum("string", {"A", "B"})}, {"disconnected", prop("boolean")}}, {"id", "pin"}));
    t.append(schemaObj("remove_component", "Retira un componente de la protoboard por su id.",
        {{"id", prop("string")}}, {"id"}));
    t.append(schemaObj("connect_wire", "Conecta un cable jumper o de instrumento (ej. PSU_CH1_POS, GEN_OUT, H:0:1, RAIL:0:1) con color visual 0..4.",
        {{"id", prop("string")}, {"a", prop("string")}, {"b", prop("string")}, {"color", prop("integer")}}, {"a", "b"}));
    t.append(schemaObj("remove_wire", "Retira un cable de la protoboard por su id.",
        {{"id", prop("string")}}, {"id"}));
    t.append(schemaObj("undo", "Deshace el último cambio en el laboratorio (historial de hasta 64 pasos)."));
    t.append(schemaObj("redo", "Rehace el cambio deshecho más reciente."));
    t.append(schemaObj("save_project", "Guarda el estado completo del laboratorio en un archivo JSON.",
        {{"path", prop("string")}}, {"path"}));
    t.append(schemaObj("load_project", "Carga un proyecto JSON y recalcula el circuito completo.",
        {{"path", prop("string")}}, {"path"}));

    // 3. Instrumentos, solver ngspice-47/MNA y exportaciones
    t.append(schemaObj("set_solver_backend", "Selecciona el motor eléctrico: mna (C++), ngspice (ngspice-47 DLL) o crosscheck (ambos con reporte < 1%).",
        {{"backend", propEnum("string", {"mna", "ngspice", "crosscheck"})}}, {"backend"}));
    t.append(schemaObj("measure", "Devuelve telemetría completa de GDS-1202B, GDM-8341, GPE-2323, Hantek HDG3000B y estado del solver."));
    t.append(schemaObj("set_probe", "Configura sonda del GDS-1202B (ch 1 o 2, modo off/bnc/1x/10x, factor pantalla, tip/gnd).",
        {{"ch", prop("integer")}, {"mode", propEnum("string", {"off", "bnc", "1x", "10x"})},
         {"screen_attn", prop("integer")}, {"tip", prop("string")}, {"gnd", prop("string")}}));
    t.append(schemaObj("set_scope_math", "Configura canal matemático del GDS-1202B (off, ch1-ch2, ch1+ch2).",
        {{"mode", propEnum("string", {"off", "ch1-ch2", "ch1+ch2"})}}, {"mode"}));
    t.append(schemaObj("set_ground_isolator", "Activa/desactiva el modelo de transformador de aislamiento / sonda diferencial en el GDS-1202B (nunca desconectar PE física).",
        {{"isolated", prop("boolean")}}, {"isolated"}));
    t.append(schemaObj("set_dmm_mode", "Configura el multímetro GDM-8341 (modo, rango manual, hold, rel y puntas).",
        {{"mode", prop("string")}, {"manual_fs", prop("number")}, {"hold", prop("boolean")}, {"rel", prop("boolean")},
         {"probe_r", prop("string")}, {"probe_b", prop("string")}, {"probes", propEnum("string", {"on", "off"})}}));
    t.append(schemaObj("set_gen", "Configura el generador Hantek HDG3000B (on, wave, freq, vpp, offset, phase, duty, load50).",
        {{"on", prop("boolean")}, {"wave", propEnum("string", {"sine", "square", "triangle", "ramp", "noise"})},
         {"freq", prop("number")}, {"vpp", prop("number")}, {"offset", prop("number")},
         {"phase", prop("number")}, {"duty", prop("number")}, {"load50", prop("boolean")}}));
    t.append(schemaObj("set_psu", "Configura la fuente GW Instek GPE-2323 (on, mode indep/series/parallel, voltage, ilimit, ch2_voltage, ch2_ilimit).",
        {{"on", prop("boolean")}, {"ch1_on", prop("boolean")}, {"ch2_on", prop("boolean")},
         {"mode", propEnum("string", {"indep", "series", "parallel"})},
         {"voltage", prop("number")}, {"ilimit", prop("number")}, {"ch2_voltage", prop("number")}, {"ch2_ilimit", prop("number")}}));
    t.append(schemaObj("press_button", "Pulsa un botón lógico de GDS-1202B, GDM-8341, Hantek HDG3000B o GPE-2323.",
        {{"device", prop("string")}, {"control", prop("string")}}, {"device", "control"}));
    t.append(schemaObj("turn_knob", "Ajusta una perilla a un valor exacto en GDS-1202B, Hantek o GPE-2323.",
        {{"device", prop("string")}, {"control", prop("string")}, {"value", prop("number")}}, {"device", "control", "value"}));
    t.append(schemaObj("read_screen", "Renderiza la pantalla actual de un instrumento (scope, dmm, hantek, psu) en PNG y devuelve su telemetría.",
        {{"instrument", propEnum("string", {"scope", "dmm", "hantek", "psu"})}, {"path", prop("string")}}, {"instrument"}));
    t.append(schemaObj("export_spice_netlist", "Exporta la netlist SPICE estándar (.cir con .print tran) lista para ngspice-47 -b.",
        {{"path", prop("string")}}, {"path"}));
    t.append(schemaObj("export_scope_csv", "Exporta las trazas actuales (CH1, CH2 y Math) del GDS-1202B a CSV.",
        {{"path", prop("string")}}, {"path"}));
    t.append(schemaObj("export_scope_png", "Exporta la pantalla actual del GDS-1202B a PNG.",
        {{"path", prop("string")}}, {"path"}));
    t.append(schemaObj("audit_precision", "Audita en vivo la precisión metrológica del divisor 10V/1M/1M (off/1x/10x) contra Kirchhoff."));

    // 4. Proveedores de IA, rotador de API keys estilo Servulus y agente IA interno
    t.append(schemaObj("ai_list_providers", "Lista los 17 proveedores de IA configurables (Gemini, OpenAI, Anthropic, OpenRouter, NVIDIA NIM, Groq, DeepSeek, Grok, Mistral, Together, Moonshot, GLM, Z.ai, Azure, Ollama, LM Studio, Custom) con su estrategia de rotación y cantidad de llaves sanas (nunca muestra secretos)."));
    t.append(schemaObj("ai_configure_provider", "Configura URL base, modelo, estrategia del rotador (failover o round_robin) y proveedor activo.",
        {{"provider_id", prop("string")}, {"base_url", prop("string")}, {"model", prop("string")},
         {"strategy", propEnum("string", {"failover", "round_robin"})}, {"set_active", prop("boolean")}}, {"provider_id"}));
    t.append(schemaObj("ai_add_api_key", "Guarda cifrada (Windows Credential Manager + DPAPI) una nueva API key en el anillo rotador de un proveedor. Nunca expone el valor en la respuesta.",
        {{"provider_id", prop("string")}, {"label", prop("string")}, {"api_key", prop("string")}}, {"provider_id", "api_key"}));
    t.append(schemaObj("ai_remove_api_key", "Elimina una API key cifrada del anillo rotador y de la bóveda del proveedor.",
        {{"provider_id", prop("string")}, {"label", prop("string")}}, {"provider_id", "label"}));
    t.append(schemaObj("ai_key_ring_status", "Inspecciona salud por llave del rotador (cooldowns, peticiones, fallos, último HTTP, historial de rotaciones; nunca secretos).",
        {{"provider_id", prop("string")}}));
    t.append(schemaObj("ai_reset_key_cooldowns", "Reinicia manualmente los enfriamientos de todas las llaves de un proveedor.",
        {{"provider_id", prop("string")}}));
    t.append(schemaObj("ai_run_agent_prompt", "Envía una instrucción al agente IA interno de la app usando el proveedor y rotador de API keys activos; el agente puede invocar todas las herramientas del laboratorio.",
        {{"prompt", prop("string")}, {"provider_id", prop("string")}, {"max_steps", prop("integer")}}, {"prompt"}));
    return t;
}

QJsonObject LiveControlServer::executeTool(const QString& name, const QJsonObject& args, bool& ok) {
    ok = true;
    ++m_callCount;
    auto finish = [&](const QJsonObject& obj, bool success = true) {
        ok = success;
        m_lastCallSummary = QString("%1 -> %2").arg(name, success ? "OK" : "ERR");
        emit toolExecuted(name, success, m_lastCallSummary);
        emit serverStatusChanged();
        return obj;
    };

    if (!m_bridge) return finish(QJsonObject{{"error", "LabBridge no disponible"}}, false);

    if (name == "lab_state") {
        return finish(buildStateSnapshot());
    }
    if (name == "list_instruments") {
        QJsonArray arr;
        arr.append(QJsonObject{{"id", "gdm8341"}, {"model", "GW Instek GDM-8341"}, {"rin_ohm", 10e6}});
        arr.append(QJsonObject{{"id", "gds1202b"}, {"model", "GW Instek GDS-1202B"}, {"channels", 2}, {"math", true}, {"csv_png", true}});
        arr.append(QJsonObject{{"id", "hdg3000b"}, {"model", "Hantek HDG3000B series"}, {"zout_ohm", 50.0}});
        arr.append(QJsonObject{{"id", "gpe2323"}, {"model", "GW Instek GPE-2323"}, {"channels", 2}, {"max_v", 32.0}, {"max_i", 3.2}});
        return finish(QJsonObject{{"instruments", arr}});
    }
    if (name == "list_3d_controls") {
        QJsonArray arr;
        if (m_assets) {
            for (const auto& c : m_assets->controls) {
                arr.append(QJsonObject{
                    {"id", c.id}, {"kind", c.kind},
                    {"angle_deg", m_bridge->controlAngleDeg(c.id)},
                    {"depressed", m_bridge->controlDepressed(c.id)},
                    {"hint", m_bridge->controlHint(c.id)}
                });
            }
        }
        return finish(QJsonObject{{"count", arr.size()}, {"controls", arr}});
    }
    if (name == "activate_3d_control") {
        QString cid = args.value("control_id").toString();
        int delta = args.value("delta_steps").toInt(1);
        QString msg = m_bridge->activateControl(cid, delta);
        QJsonObject out = buildStateSnapshot();
        out["notice"] = msg;
        return finish(out);
    }
    if (name == "set_camera_view") {
        if (!m_window) return finish(QJsonObject{{"error", "Ventana 3D no inicializada"}}, false);
        if (args.contains("view")) {
            QMetaObject::invokeMethod(m_window, "setCameraView",
                                      Q_ARG(QVariant, args.value("view").toString()),
                                      Q_ARG(QVariant, true));
        }
        if (args.contains("yaw") || args.contains("pitch") || args.contains("distance")) {
            QMetaObject::invokeMethod(m_window, "setCameraOrbit",
                                      Q_ARG(QVariant, args.contains("pitch") ? args.value("pitch").toDouble() : -9999.0),
                                      Q_ARG(QVariant, args.contains("yaw") ? args.value("yaw").toDouble() : -9999.0),
                                      Q_ARG(QVariant, args.contains("distance") ? args.value("distance").toDouble() : -1.0));
        }
        QCoreApplication::processEvents(QEventLoop::AllEvents, 40);
        return finish(buildStateSnapshot());
    }
    if (name == "set_ui_config") {
        if (m_window) {
            if (args.contains("dark_theme")) m_window->setProperty("darkTheme", args.value("dark_theme").toBool());
            if (args.contains("drawer_open")) m_window->setProperty("drawerOpen", args.value("drawer_open").toBool());
            if (args.contains("ai_panel_open")) m_window->setProperty("aiPanelOpen", args.value("ai_panel_open").toBool());
        }
        if (args.contains("op_mode")) m_bridge->setOpMode(args.value("op_mode").toInt());
        if (args.contains("active_tool")) m_bridge->setActiveTool(args.value("active_tool").toString());
        if (args.contains("wire_color")) m_bridge->setWireColor(args.value("wire_color").toInt());
        if (args.contains("custom_comp_kind")) m_bridge->setCustomCompKind(args.value("custom_comp_kind").toString());
        if (args.contains("custom_comp_value")) m_bridge->setCustomCompValue(args.value("custom_comp_value").toDouble());
        return finish(buildStateSnapshot());
    }
    if (name == "capture_3d_viewport") {
        QString path = args.value("path").toString();
        if (!m_window || path.isEmpty()) return finish(QJsonObject{{"error", "Ventana o ruta invalida"}}, false);
        QDir().mkpath(QFileInfo(path).absolutePath());
        QCoreApplication::processEvents(QEventLoop::AllEvents, 40);
        QImage img = m_window->grabWindow();
        bool saved = img.save(path);
        return finish(QJsonObject{{"saved", saved}, {"path", path}, {"width", img.width()}, {"height", img.height()}}, saved);
    }

    if (name == "set_preset") {
        m_bridge->setPreset(args.value("preset_id").toInt(0));
        return finish(buildStateSnapshot());
    }
    if (name == "clear_breadboard") {
        m_bridge->clearBreadboard();
        return finish(buildStateSnapshot());
    }
    if (name == "place_component") {
        QString id = args.value("id").toString();
        QString kind = args.value("kind").toString("R");
        QString a = args.value("a").toString();
        QString b = args.value("b").toString();
        double nom = args.value("nominal").toDouble(1000.0);
        double tol = args.value("tol_pct").toDouble(0.0);
        double esr = args.contains("esr") ? args.value("esr").toDouble() : -1.0;
        double pot = args.value("pot_pos").toDouble(0.5);
        QString tag = args.value("tag").toString(id);
        bool placed = m_bridge->upsertComponent(id, kind, a, b, nom, tol, esr, pot, tag);
        return finish(buildStateSnapshot(), placed);
    }
    if (name == "move_component") {
        bool mv = m_bridge->moveComponent(args.value("id").toString(), args.value("a").toString(), args.value("b").toString());
        return finish(buildStateSnapshot(), mv);
    }
    if (name == "move_component_pin") {
        bool isB = args.value("pin").toString().toUpper() == "B";
        bool mv = m_bridge->moveComponentPin(args.value("id").toString(), isB, args.value("endpoint").toString());
        return finish(buildStateSnapshot(), mv);
    }
    if (name == "disconnect_pin") {
        QString cid = args.value("id").toString();
        bool isB = args.value("pin").toString().toUpper() == "B";
        bool disc = args.contains("disconnected") ? args.value("disconnected").toBool() : true;
        bool done = disc ? m_bridge->disconnectComponentPin(cid, isB) : m_bridge->reconnectComponentPin(cid, isB);
        return finish(buildStateSnapshot(), done);
    }
    if (name == "remove_component") {
        m_bridge->removeComponent(args.value("id").toString());
        return finish(buildStateSnapshot());
    }
    if (name == "connect_wire") {
        QString wid = args.value("id").toString();
        QString a = args.value("a").toString();
        QString b = args.value("b").toString();
        int col = args.contains("color") ? args.value("color").toInt() : -1;
        bool added = wid.isEmpty() ? m_bridge->addWire(a, b, col) : m_bridge->upsertWire(wid, a, b, col);
        return finish(buildStateSnapshot(), added);
    }
    if (name == "remove_wire") {
        m_bridge->removeWire(args.value("id").toString());
        return finish(buildStateSnapshot());
    }
    if (name == "undo") {
        bool u = m_bridge->undo();
        QJsonObject out = buildStateSnapshot();
        out["undone"] = u;
        return finish(out);
    }
    if (name == "redo") {
        bool r = m_bridge->redo();
        QJsonObject out = buildStateSnapshot();
        out["redone"] = r;
        return finish(out);
    }
    if (name == "save_project") {
        QString p = args.value("path").toString();
        bool s = m_bridge->saveJson(p);
        return finish(QJsonObject{{"saved", s}, {"path", p}}, s);
    }
    if (name == "load_project") {
        QString p = args.value("path").toString();
        bool l = m_bridge->loadJson(p);
        return finish(buildStateSnapshot(), l);
    }
    if (name == "set_solver_backend") {
        m_bridge->setSolverBackend(args.value("backend").toString("mna"));
        return finish(buildStateSnapshot());
    }
    if (name == "measure") {
        return finish(buildStateSnapshot().value("output").toObject());
    }
    if (name == "set_probe") {
        int ch = args.value("ch").toInt(1);
        if (args.contains("mode")) {
            if (ch == 2) m_bridge->setProbe2(args.value("mode").toString());
            else m_bridge->setProbe(args.value("mode").toString());
        }
        if (args.contains("screen_attn")) {
            if (ch == 2) m_bridge->setScreenAttn2(args.value("screen_attn").toInt());
            else m_bridge->setScreenAttn(args.value("screen_attn").toInt());
        }
        if (args.contains("tip") || args.contains("gnd")) {
            m_bridge->setScopeEndpoints(ch,
                args.contains("tip") ? args.value("tip").toString() : QString(),
                args.contains("gnd") ? args.value("gnd").toString() : QString());
        }
        return finish(buildStateSnapshot());
    }
    if (name == "set_scope_math") {
        QString m = args.value("mode").toString("off").toLower();
        int mm = (m == "ch1-ch2" || m == "sub") ? 1 : ((m == "ch1+ch2" || m == "add") ? 2 : 0);
        m_bridge->setScopeMathMode(mm);
        return finish(buildStateSnapshot());
    }
    if (name == "set_ground_isolator") {
        m_bridge->setScopeEarthIsolated(args.value("isolated").toBool(false));
        return finish(buildStateSnapshot());
    }
    if (name == "set_dmm_mode") {
        if (args.contains("mode")) m_bridge->setDmmMode(args.value("mode").toString());
        if (args.value("probes").toString() == "off") m_bridge->setDmmProbes(false);
        else if (args.value("probes").toString() == "on") m_bridge->setDmmProbes(true);
        if (args.contains("probe_r") || args.contains("probe_b")) {
            m_bridge->setDmmEndpoints(
                args.contains("probe_r") ? args.value("probe_r").toString() : QString(),
                args.contains("probe_b") ? args.value("probe_b").toString() : QString());
        }
        if (args.contains("hold") && args.value("hold").toBool() != m_bridge->dmmHold()) m_bridge->toggleDmmFlag("hold");
        if (args.contains("rel") && args.value("rel").toBool() != m_bridge->dmmRel()) m_bridge->toggleDmmFlag("rel");
        return finish(buildStateSnapshot());
    }
    if (name == "set_gen") {
        if (args.contains("wave")) m_bridge->setGenWave(args.value("wave").toString());
        m_bridge->setGenParams(
            args.contains("on") ? args.value("on").toBool() : m_bridge->genOn(),
            args.contains("freq") ? args.value("freq").toDouble() : m_bridge->genFreq(),
            args.contains("vpp") ? args.value("vpp").toDouble() : m_bridge->genVpp(),
            args.contains("offset") ? args.value("offset").toDouble() : m_bridge->genOffset(),
            args.contains("load50") ? args.value("load50").toBool() : m_bridge->genLoad50());
        return finish(buildStateSnapshot());
    }
    if (name == "set_psu") {
        int mode = m_bridge->psuMode();
        if (args.contains("mode")) {
            QString ms = args.value("mode").toString().toLower();
            if (ms == "series") mode = 1;
            else if (ms == "parallel") mode = 2;
            else if (ms == "indep") mode = 0;
            else mode = args.value("mode").toInt(mode);
        }
        m_bridge->setPsuFull(
            args.contains("on") ? args.value("on").toBool() : m_bridge->psuOn(),
            mode,
            args.contains("voltage") ? args.value("voltage").toDouble() : m_bridge->psuVoltage(),
            args.contains("ilimit") ? args.value("ilimit").toDouble() : m_bridge->psuIlimit(),
            args.contains("ch2_voltage") ? args.value("ch2_voltage").toDouble() : m_bridge->psuCh2Voltage(),
            args.contains("ch2_ilimit") ? args.value("ch2_ilimit").toDouble() : m_bridge->psuCh2Ilimit());
        return finish(buildStateSnapshot());
    }
    if (name == "press_button") {
        QString dev = args.value("device").toString().toLower();
        QString ctl = args.value("control").toString().toLower();
        if (dev == "gds" || dev == "gds1202b" || dev == "scope") {
            if (ctl == "run_stop") m_bridge->toggleScopeFlag("run");
            else if (ctl == "single") m_bridge->toggleScopeFlag("single");
            else if (ctl == "autoset") m_bridge->toggleScopeFlag("autoset");
            else if (ctl == "default") m_bridge->toggleScopeFlag("default");
            else if (ctl == "ch1") m_bridge->toggleScopeFlag("ch1");
            else if (ctl == "ch2") m_bridge->toggleScopeFlag("ch2");
            else if (ctl == "fft") m_bridge->toggleScopeFlag("fft");
            else if (ctl == "measure") m_bridge->toggleScopeFlag("menu");
            else if (ctl == "bw_limit") m_bridge->toggleScopeFlag("bw");
            else if (ctl == "coupling1") m_bridge->cycleScopeCoupling();
            else if (ctl == "coupling2") m_bridge->cycleScopeCoupling2();
            else if (ctl == "invert2") m_bridge->toggleScopeInvert2();
            else return finish(QJsonObject{{"error", "Control desconocido GDS: " + ctl}}, false);
        } else if (dev == "gdm" || dev == "gdm8341" || dev == "dmm") {
            if (ctl == "hold" || ctl == "rel") m_bridge->toggleDmmFlag(ctl);
            else m_bridge->setDmmMode(ctl.toUpper());
        } else if (dev == "hantek" || dev == "hdg3000b" || dev == "gen") {
            if (ctl == "output1") m_bridge->activateControl("HAN_BTN_OUT1", 1);
            else if (ctl == "wave_next") m_bridge->activateControl("HAN_BTN_WAVE", 1);
            else return finish(QJsonObject{{"error", "Control desconocido Hantek: " + ctl}}, false);
        } else if (dev == "psu" || dev == "gpe2323") {
            if (ctl == "output") m_bridge->activateControl("GPE_BTN_OUTPUT", 1);
            else if (ctl == "series") m_bridge->activateControl("GPE_BTN_SERIES", 1);
            else if (ctl == "parallel") m_bridge->activateControl("GPE_BTN_PARALLEL", 1);
            else return finish(QJsonObject{{"error", "Control desconocido GPE: " + ctl}}, false);
        } else {
            return finish(QJsonObject{{"error", "Instrumento desconocido: " + dev}}, false);
        }
        return finish(buildStateSnapshot());
    }
    if (name == "turn_knob") {
        QString dev = args.value("device").toString().toLower();
        QString ctl = args.value("control").toString().toLower();
        double val = args.value("value").toDouble();
        if (dev == "gds" || dev == "gds1202b" || dev == "scope") {
            if (ctl == "vdiv1") m_bridge->setScopeVdiv(val);
            else if (ctl == "vdiv2") m_bridge->setScopeVdiv2(val);
            else if (ctl == "sdiv") m_bridge->setScopeSdiv(val);
            else if (ctl == "trig") m_bridge->setScopeTrig(val, m_bridge->trigSlope());
            else return finish(QJsonObject{{"error", "Perilla desconocida GDS: " + ctl}}, false);
        } else if (dev == "hantek" || dev == "hdg3000b" || dev == "gen") {
            m_bridge->setGenParams(m_bridge->genOn(),
                ctl == "freq" ? val : m_bridge->genFreq(),
                ctl == "vpp" ? val : m_bridge->genVpp(),
                ctl == "offset" ? val : m_bridge->genOffset(),
                m_bridge->genLoad50());
        } else if (dev == "psu" || dev == "gpe2323") {
            m_bridge->setPsuFull(m_bridge->psuOn(), m_bridge->psuMode(),
                ctl == "voltage" ? val : m_bridge->psuVoltage(),
                ctl == "ilimit" ? val : m_bridge->psuIlimit(),
                ctl == "ch2_voltage" ? val : m_bridge->psuCh2Voltage(),
                ctl == "ch2_ilimit" ? val : m_bridge->psuCh2Ilimit());
        } else {
            return finish(QJsonObject{{"error", "Instrumento desconocido: " + dev}}, false);
        }
        return finish(buildStateSnapshot());
    }
    if (name == "read_screen") {
        QString inst = args.value("instrument").toString("scope").toLower();
        QString outPath = args.value("path").toString();
        if (outPath.isEmpty()) {
            outPath = QDir(QString::fromStdString(lab::ai::defaultUserConfigDir()))
                .filePath(QString("live_%1_screen.png").arg(inst));
        }
        QDir().mkpath(QFileInfo(outPath).absolutePath());
        QImage img;
        if (inst == "scope" || inst == "gds" || inst == "gds1202b") img = paintScopeScreen(m_bridge->state(), m_bridge->displayScopeOutput(), m_bridge);
        else if (inst == "dmm" || inst == "gdm" || inst == "gdm8341") img = paintDmmScreen(m_bridge->state(), m_bridge->output(), m_bridge);
        else if (inst == "hantek" || inst == "hdg3000b" || inst == "gen") img = paintHantekScreen(m_bridge->state(), m_bridge->output(), m_bridge->hanSelectedParam(), m_bridge);
        else if (inst == "psu" || inst == "gpe" || inst == "gpe2323") img = paintPsuScreen(m_bridge->state(), m_bridge->output(), m_bridge);
        else return finish(QJsonObject{{"error", "Instrumento desconocido: " + inst}}, false);
        bool saved = img.save(outPath);
        return finish(QJsonObject{{"instrument", inst}, {"image_path", outPath}, {"saved", saved},
                                  {"telemetry", buildStateSnapshot().value("output").toObject()}}, saved);
    }
    if (name == "export_spice_netlist") {
        QString p = args.value("path").toString();
        bool s = m_bridge->exportSpiceNetlist(p);
        return finish(QJsonObject{{"exported_spice", p}, {"saved", s}, {"bytes", QFileInfo(p).size()}}, s);
    }
    if (name == "export_scope_csv") {
        QString p = args.value("path").toString();
        bool s = m_bridge->exportScopeCsv(p);
        return finish(QJsonObject{{"exported_csv", p}, {"saved", s}, {"bytes", QFileInfo(p).size()}}, s);
    }
    if (name == "export_scope_png") {
        QString p = args.value("path").toString();
        bool s = m_bridge->exportScopePng(p);
        return finish(QJsonObject{{"exported_png", p}, {"saved", s}, {"bytes", QFileInfo(p).size()}}, s);
    }
    if (name == "audit_precision") {
        QJsonArray checks;
        bool allPass = true;
        auto checkDiv = [&](const std::string& pr, double expected) {
            lab::LabBenchState st = lab::makePresetBench(0);
            st.dmm.probeR.clear(); st.dmm.probeB.clear();
            st.scope.probe1 = pr;
            lab::LabBenchOutput out = lab::solveBench(st);
            double got = (pr == "off") ? out.nodeMidVoltage : out.ch1Dc;
            bool p = std::fabs(got - expected) < 1e-4 && (pr != "off" || (!out.ch1Connected && std::fabs(out.ch1Dc) < 1e-9));
            if (!p) allPass = false;
            checks.append(QJsonObject{{"probe", QString::fromStdString(pr)}, {"expected_v", expected}, {"measured_v", got}, {"pass", p}});
        };
        checkDiv("off", 5.0);
        checkDiv("1x", 10.0 / 3.0);
        checkDiv("10x", 100.0 / 21.0);
        return finish(QJsonObject{{"all_passed", allPass}, {"checks", checks}});
    }

    // --- Herramientas de IA multi-proveedor y rotador estilo Servulus ---
    if (!m_ai) return finish(QJsonObject{{"error", "AiAgentManager no disponible"}}, false);

    if (name == "ai_list_providers") {
        return finish(QJsonObject{
            {"active_provider", m_ai->activeProviderId()},
            {"vault_backend", m_ai->vaultBackendName()},
            {"providers", m_ai->listProvidersJson()}
        });
    }
    if (name == "ai_configure_provider") {
        QString err;
        bool cfgOk = m_ai->configureProvider(
            args.value("provider_id").toString(),
            args.contains("base_url") ? args.value("base_url").toString() : QString(),
            args.contains("model") ? args.value("model").toString() : QString(),
            args.contains("strategy") ? args.value("strategy").toString() : QString(),
            args.value("set_active").toBool(false),
            &err);
        return finish(cfgOk ? m_ai->keyRingStatusJson(args.value("provider_id").toString())
                            : QJsonObject{{"error", err}}, cfgOk);
    }
    if (name == "ai_add_api_key") {
        QString masked, err;
        bool added = m_ai->addApiKey(args.value("provider_id").toString(),
                                     args.value("label").toString(),
                                     args.value("api_key").toString(),
                                     &masked, &err);
        if (!added) return finish(QJsonObject{{"error", err}}, false);
        return finish(QJsonObject{
            {"added", true},
            {"provider_id", args.value("provider_id").toString()},
            {"masked_preview", masked},
            {"vault_backend", m_ai->vaultBackendName()},
            {"status", m_ai->keyRingStatusJson(args.value("provider_id").toString())}
        });
    }
    if (name == "ai_remove_api_key") {
        QString err;
        bool removed = m_ai->removeApiKey(args.value("provider_id").toString(), args.value("label").toString(), &err);
        return finish(removed ? QJsonObject{{"removed", true}, {"status", m_ai->keyRingStatusJson(args.value("provider_id").toString())}}
                              : QJsonObject{{"error", err}}, removed);
    }
    if (name == "ai_key_ring_status") {
        return finish(m_ai->keyRingStatusJson(args.value("provider_id").toString()));
    }
    if (name == "ai_reset_key_cooldowns") {
        bool r = m_ai->resetCooldowns(args.value("provider_id").toString());
        return finish(QJsonObject{{"reset", r}, {"status", m_ai->keyRingStatusJson(args.value("provider_id").toString())}}, r);
    }
    if (name == "ai_run_agent_prompt") {
        QString prompt = args.value("prompt").toString();
        QString prov = args.value("provider_id").toString();
        int maxSteps = args.value("max_steps").toInt(6);
        QJsonObject res = m_ai->runAgentPrompt(
            prompt,
            toolSchemas(),
            [this](const QString& tName, const QJsonObject& tArgs, bool& tOk) {
                return executeTool(tName, tArgs, tOk);
            },
            prov, maxSteps);
        return finish(res, res.value("ok").toBool());
    }

    return finish(QJsonObject{{"error", "Herramienta MCP desconocida: " + name}}, false);
}

QJsonObject LiveControlServer::handleJsonRpc(const QJsonObject& req) {
    QJsonValue id = req.value("id");
    QString method = req.value("method").toString();
    QJsonObject params = req.value("params").toObject();

    if (method == "initialize") {
        return QJsonObject{
            {"jsonrpc", "2.0"}, {"id", id},
            {"result", QJsonObject{
                {"protocolVersion", "2024-11-05"},
                {"capabilities", QJsonObject{{"tools", QJsonObject{}}}},
                {"serverInfo", QJsonObject{{"name", "tec-electronics-lab-3d-live"}, {"version", "2.0.0"}}}
            }}
        };
    }
    if (method == "notifications/initialized" || method == "ping") {
        return QJsonObject{{"jsonrpc", "2.0"}, {"id", id}, {"result", QJsonObject{}}};
    }
    if (method == "tools/list") {
        return QJsonObject{{"jsonrpc", "2.0"}, {"id", id}, {"result", QJsonObject{{"tools", toolSchemas()}}}};
    }
    if (method == "tools/call") {
        QString toolName = params.value("name").toString();
        QJsonObject tArgs = params.value("arguments").toObject();
        bool ok = false;
        QJsonObject out = executeTool(toolName, tArgs, ok);
        QJsonArray content;
        content.append(QJsonObject{
            {"type", "text"},
            {"text", QString::fromUtf8(QJsonDocument(out).toJson(QJsonDocument::Indented))}
        });
        QJsonObject res{{"content", content}};
        if (!ok) res["isError"] = true;
        return QJsonObject{{"jsonrpc", "2.0"}, {"id", id}, {"result", res}};
    }
    return QJsonObject{
        {"jsonrpc", "2.0"}, {"id", id},
        {"error", QJsonObject{{"code", -32601}, {"message", "Method not found: " + method}}}
    };
}

} // namespace lab3d
