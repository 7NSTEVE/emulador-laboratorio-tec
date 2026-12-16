#include "LiveControlServer.h"
#include "ScreenRenderer.h"
#include "importers/matlab_subset.h"
#include "importers/universal_format_importers.h"
#include "physics/multidomain_engines.h"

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
#include <QUuid>
#include <algorithm>
#include <cmath>
#include <cstdlib>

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


// Share the core contracts between tools/list and dispatch. JSON conversion
// defaults are for omitted inputs only, never for incompatible explicit types.
QJsonArray makeCoreV4Tools() {
    QJsonArray t;
    // 9. Plan v4: Catálogo Maestro Versionado (Plan 809), Sintetizador E3-E192, EM 2D, Electromecánico, Potencia y Fallas
    t.append(schemaObj("v4_catalog_query", "Consulta el catálogo maestro v4 por texto, laboratorio, curso del Plan 809 o estado. Sin filtros devuelve el inventario actual.",
        {{"query", prop("string")}, {"lab_id", prop("string")}, {"course_code", prop("string")}, {"status", prop("string")}}));
    t.append(schemaObj("v4_synthesize_passive", "Sintetiza un pasivo paramétrico IEC 60063 (E3..E192), código de colores/SMD, parásitos y estrés térmico real dependiente de la potencia nominal.",
        {{"kind", propEnum("string", {"R", "C", "L"})}, {"value", prop("number")}, {"e_series", prop("string")},
         {"tol_pct", prop("number")}, {"rated_power_w", prop("number")}, {"applied_voltage_v", prop("number")}}, {"value"}));
    t.append(schemaObj("v4_plan809_traceability", "Devuelve la matriz de trazabilidad entre laboratorios, cursos del Plan Oficial 809 y dominios de software de referencia."));
    t.append(schemaObj("v4_em2d_solve", "Ejecuta el solver electromagnético 2D (Laplace en placas o coaxial, Poisson uniforme en placas, o Biot-Savart/Helmholtz) contrastado con solución analítica.",
        {{"mode", propEnum("string", {"parallel_plate", "coax", "wire", "loop", "helmholtz"})},
         {"p1", prop("number")}, {"p2", prop("number")},
         {"rho_c_m3", prop("number", "Carga volumétrica uniforme en C/m³, solo para parallel_plate. Predeterminado: 0.")}}, {"mode"}));
    t.append(schemaObj("v4_three_phase_analyze", "Red equilibrada de alimentación. Y con neutro, Y_floating sin neutro o delta. Tensión RMS entre líneas positiva, R >= 0 y X en ohmios por rama A/B/C o AB/BC/CA, Z no nula. Solo cálculo; no modifica el banco. FP neto = P/|ΣS|. Cuando la potencia compleja se cancela, powerFactor es null y powerFactorDefined es false.",
        {{"connection", propEnum("string", {"Y", "Y_floating", "delta"})},
         {"v_line_rms_v", prop("number")},
         {"ra_ohm", prop("number")}, {"xa_ohm", prop("number")},
         {"rb_ohm", prop("number")}, {"xb_ohm", prop("number")},
         {"rc_ohm", prop("number")}, {"xc_ohm", prop("number")}},
        {"connection", "v_line_rms_v", "ra_ohm", "xa_ohm", "rb_ohm", "xb_ohm", "rc_ohm", "xc_ohm"}));
    t.append(schemaObj("v4_electromechanical_sim", "Simula máquina CC acoplada (eléctrico+mecánico+térmico+rotor bloqueado) o convertidor conmutado Buck/Boost/Buck-Boost.",
        {{"kind", propEnum("string", {"dc_motor", "buck", "boost", "buck_boost"})},
         {"v_in", prop("number")}, {"param", prop("number")}, {"locked_rotor", prop("boolean")}, {"r_load", prop("number")}}, {"kind"}));
    t.append(schemaObj("v4_fault_and_repair_tool", "Simula una de 14 averías y su reparación en un circuito de prueba aislado (isolated_fixture), sin modificar el banco activo, o expande un IC a transistores (CMOS_INV, TTL_7400, LM741, TL081, NE555, LM3914).",
        {{"fault_id", prop("string")}, {"expand_ic", prop("string")},
         {"repair_actions", QJsonObject{{"type", "array"}, {"items", prop("string")}}}}));
    t.append(schemaObj("v4_em3d_solve", "Ejecuta el solver electromagnético volumétrico 3D: Yee FDTD en cavidad PEC (fdtd), guía de onda TE10 Mur ABC (waveguide, waveguide_cutoff), 3D Berenger PML (pml), FEM tetraédrico 3D P1 (fem_parallel_plate, fem_coax, fem_stl_box, fem_stl_lshape, fem_step_heatsink), coaxial curvo P2 de malla fija (fem_coax_p2) o Laplace/Poisson 3D SOR (parallel_plate_3d, sphere).",
        {{"mode", propEnum("string", {"fdtd", "fdtd_cavity", "waveguide", "waveguide_te10", "waveguide_cutoff", "pml", "fdtd_pml", "fem_parallel_plate", "fem_coax", "fem_coax_p2", "fem_stl_box", "fem_stl_lshape", "fem_step_heatsink", "parallel_plate_3d", "sphere"})}, {"er", prop("number")}}, {"mode"}));
    t.append(schemaObj("v4_plc_run", "Ejecuta código ST personalizado o un escenario PLC IEC 61131-3: motor_starter, tank_level, conveyor_counter o ladder_blocks.",
        {{"program_or_scenario", prop("string")}, {"num_scans", prop("integer")}, {"cycle_time_ms", prop("number")}}, {"program_or_scenario"}));
    t.append(schemaObj("v4_vlsi_tcad_gdsii", "Ejecuta simulación VLSI TCAD de proceso (Deal-Grove + implante LSS + difusión Crank-Nicolson + litografía Rayleigh) o genera y verifica flujo binario Calma GDSII v6.0 + DRC/LVS.",
        {{"mode", propEnum("string", {"tcad_wet", "tcad_dry", "gdsii"})}, {"cell_name", prop("string")},
         {"ox_temp_c", prop("number")}, {"ox_time_min", prop("number")}, {"wavelength_nm", prop("number")}, {"na", prop("number")}}, {"mode"}));
    t.append(schemaObj("v4_rf_ic_sim", "Simula ICs analógicos/RF especializados: PLL CD4046 (Tipo II), DDS AD9833 (28 bits/DAC 10 bits) o multiplicador analógico AD633 (ad633_am, ad633_doubler, ad633_dc).",
        {{"kind", propEnum("string", {"pll", "cd4046", "dds", "ad9833", "ad633_am", "ad633_dsb_sc", "ad633_doubler", "ad633_dc"})},
         {"p1", prop("number")}, {"p2", prop("number")}}, {"kind"}));
    t.append(schemaObj("v4_cad_parametric_step", "Genera y valida un modelo CAD B-Rep paramétrico (carcasa o disipador con aletas) exportando ISO 10303-21 STEP AP214 (Euler V-E+F) + STL binario estanco + R_theta_sa térmico.",
        {{"mode", propEnum("string", {"enclosure", "heatsink"})}, {"material", prop("string")},
         {"width_mm", prop("number")}, {"depth_mm", prop("number")}, {"height_mm", prop("number")},
         {"fin_count", prop("integer")}, {"power_w", prop("number")}}, {"mode"}));
    t.append(schemaObj("arm_cortex_m_run", "Ejecuta el núcleo nativo ARM Cortex-M0/M3 Thumb-16/32 (Flash 64 KB, SRAM 20 KB, GPIOA/C, USART1, SysTick) con demostración sum(1..nMax)+UART.",
        {{"n_max", prop("integer")}}));
    t.append(schemaObj("memory_hierarchy_sim", "Simula jerarquía de memoria con caché L1/L2 asociativa por conjuntos LRU y temporización de buffer de filas SDRAM (sequential o strided) devolviendo tasas de acierto y AMAT.",
        {{"pattern", propEnum("string", {"sequential", "strided"})}}));
    t.append(schemaObj("v4_advanced_device", "Simula semiconductores e ICs avanzados Plan 809: SiC MOSFET (sic_mosfet), GaN HEMT (gan_hemt), referencia TL431 (tl431) o amplificador de instrumentación INA128 (ina128).",
        {{"kind", propEnum("string", {"sic_mosfet", "gan_hemt", "tl431", "ina128"})},
         {"p1", prop("number")}, {"p2", prop("number")}}, {"kind"}));
    t.append(schemaObj("v4_sensor_sim", "Simula sensores de campo Plan 809 y BOM: celda de carga HX711 (hx711), GPS NMEA-0183 GPGGA (gps_nmea), gas MQ (mq_gas), electrodo pH Nernst (ph_nernst), LiDAR UART ToF (lidar_uart), presión MPX5050DP+ADS1115 (mpx5050dp, educativo), Bluetooth HC-05 (hc05_bt), RFID MFRC522 (rc522_rfid), RTC DS1307 (ds1307_rtc), RF XBee 802.15.4 (xbee_rf) o módulo flama/flex/vibración (flame_flex_vib).",
        {{"kind", propEnum("string", {"hx711", "gps_nmea", "mq_gas", "ph_nernst", "lidar_uart", "mpx5050dp", "hc05_bt", "rc522_rfid", "ds1307_rtc", "xbee_rf", "flame_flex_vib"})},
         {"p1", prop("number")}, {"p2", prop("number")}, {"payload", prop("string")}}, {"kind"}));
    t.append(schemaObj("v4_virtual_instrument", "Simula bancos de instrumentos virtuales Plan 809 y BOM: nanovna, smu_4q, saleae_8ch, tinysa, lcr_meter, analog_dmm, analog_scope_crt, mso_mixed, awg_arb, pattern_gen, electronic_load, electrometer, picoammeter, megohmmeter, otdr, component_tester, bench_profile, galvanometer, aneng_sz08, aneng_sz02, wattmeter, freq_counter o ni_elvis.",
        {{"kind", propEnum("string", {"nanovna", "smu_4q", "saleae_8ch", "tinysa", "lcr_meter", "analog_dmm", "analog_scope_crt", "mso_mixed", "awg_arb", "pattern_gen", "electronic_load", "electrometer", "picoammeter", "megohmmeter", "otdr", "component_tester", "bench_profile", "galvanometer", "aneng_sz08", "aneng_sz02", "wattmeter", "freq_counter", "ni_elvis"})},
         {"p1", prop("number")}, {"p2", prop("number")}, {"p3", prop("number")}}, {"kind"}));
    t.append(schemaObj("v4_mcu_multiarch_run", "Ejecuta núcleos ISA C++23 multiarquitectura (PIC16F84A/877A, MSP430G2553, 8051, 6502, STM32, Cortex-M0..M4, ESP32-C3, RP2040/RP2350, AVR ATmega2560/32U4/ATtiny85, DSP Q15, almacenamiento NVMe/SATA/USB, caché L1/L2/L3 + MMU/TLB + BHT).",
        {{"arch", prop("string")}, {"param", prop("integer")}}, {"arch"}));
    t.append(schemaObj("v4_vhdl_fpga_run", "Ejecuta simulador VHDL IEEE 1076 4-estados, perfiles FPGA/CPLD con STA y pines (Nexys 4 DDR Artix-7, Spartan-7, Zynq, Cyclone, MAX10, iCE40, ECP5, CPLD) e ICs digitales BOM (74LS384N Booth, CD40192B, 74LS194A, 2181AS).",
        {{"mode", prop("string")}, {"p1", prop("number")}, {"p2", prop("number")}, {"payload", prop("string")}}, {"mode"}));
    for (qsizetype i = 0; i < t.size(); ++i) {
        QJsonObject tool = t.at(i).toObject();
        QJsonObject schema = tool.value("inputSchema").toObject();
        schema["additionalProperties"] = false;
        tool["inputSchema"] = schema;
        t[i] = tool;
    }
    return t;
}

const QJsonArray& coreV4Tools() {
    static const QJsonArray tools = makeCoreV4Tools();
    return tools;
}

QString coreV4ArgumentError(const QString& name, const QJsonObject& args) {
    static const QJsonObject schemas = [] {
        QJsonObject result;
        for (const auto& item : coreV4Tools()) {
            const auto tool = item.toObject();
            result.insert(tool.value("name").toString(), tool.value("inputSchema"));
        }
        return result;
    }();
    if (!schemas.contains(name)) return {};
    const auto schema = schemas.value(name).toObject();
    const auto properties = schema.value("properties").toObject();
    for (const auto& required : schema.value("required").toArray()) {
        if (!args.contains(required.toString())) return "Falta el argumento: " + required.toString();
    }
    for (auto it = args.constBegin(); it != args.constEnd(); ++it) {
        const auto propSpec = properties.value(it.key()).toObject();
        const auto type = propSpec.value("type").toString();
        const auto v = it.value();
        const bool number = v.isDouble() && std::isfinite(v.toDouble());
        const bool valid = (type == "string" && v.isString())
            || (type == "number" && number)
            || (type == "integer" && number && v.toDouble() == v.toInt())
            || (type == "boolean" && v.isBool())
            || (type == "array" && v.isArray());
        if (!valid || (propSpec.contains("enum") && !propSpec.value("enum").toArray().contains(v)))
            return "Argumento no válido: " + it.key();
    }
    if (name == "v4_em2d_solve" && args.contains("rho_c_m3") && args.value("mode").toString() != "parallel_plate")
        return "rho_c_m3 requiere parallel_plate";
    if (name == "v4_fault_and_repair_tool" && args.contains("expand_ic") && args.contains("fault_id"))
        return "Indique expand_ic o fault_id, no ambos";
    if (name == "v4_mcu_multiarch_run" && args.value("arch").toString().trimmed().isEmpty())
        return "Argumento no válido: arch";
    if (name == "v4_vhdl_fpga_run" && args.value("mode").toString().trimmed().isEmpty())
        return "Argumento no válido: mode";
    return {};
}

} // namespace

LiveControlServer::LiveControlServer(LabBridge* bridge,
                                     AiAgentManager* aiManager,
                                     const ValidatedAssets* assets,
                                     QObject* parent)
    : QObject(parent), m_bridge(bridge), m_ai(aiManager), m_assets(assets) {
    m_discoveryPath = QDir(QString::fromStdString(lab::ai::defaultUserConfigDir())).filePath("live_instance.json");
    m_authToken = QUuid::createUuid().toString(QUuid::Id128);
    if (m_ai) {
        connect(m_ai, &AiAgentManager::aiConfigChanged, this, &LiveControlServer::aiChanged);
        connect(m_ai, &AiAgentManager::transcriptChanged, this, &LiveControlServer::aiChanged);
        connect(m_ai, &AiAgentManager::runningChanged, this, &LiveControlServer::aiChanged);
    }
}

QString LiveControlServer::mcpClientSnippet() const {
    const QString exeDir = QCoreApplication::applicationDirPath();
    QString mcpPath = QDir::cleanPath(QDir(exeDir).filePath("../tools/lab_mcp_server.py"));
    if (!QFileInfo::exists(mcpPath)) {
        const QString alt = QDir::cleanPath(QDir(exeDir).filePath("tools/lab_mcp_server.py"));
        if (QFileInfo::exists(alt)) mcpPath = alt;
    }
    mcpPath = QDir::fromNativeSeparators(mcpPath);
    return QString(
        "{\n"
        "  \"mcpServers\": {\n"
        "    \"tec-electronics-lab\": {\n"
        "      \"command\": \"python\",\n"
        "      \"args\": [\"%1\"],\n"
        "      \"env\": { \"LAB_LIVE_URL\": \"%2\" }\n"
        "    }\n"
        "  }\n"
        "}"
    ).arg(mcpPath, endpointUrl().isEmpty() ? QString("http://127.0.0.1:18421/mcp") : endpointUrl());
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

void LiveControlServer::cancelAiPrompt() {
    if (m_ai) m_ai->cancelAgentPrompt();
}

void LiveControlServer::clearAiTranscript() {
    if (m_ai) m_ai->clearTranscript();
}

QVariantMap LiveControlServer::revertLastAiChange() {
    if (!m_bridge || m_preAiBenchJson.isEmpty()) {
        return {{"ok", false}, {"error", "No hay instantánea previa del agente IA"}};
    }
    const bool restored = m_bridge->restoreBenchStateJson(
        m_preAiBenchJson, QStringLiteral("Cambio del agente IA revertido"));
    if (restored) {
        m_preAiBenchJson.clear();
        m_aiHighlightedIds.clear();
        m_lastAiDiff["reverted"] = true;
        emit aiChanged();
    }
    return {{"ok", restored}, {"reverted", restored}};
}

void LiveControlServer::clearAiHighlight() {
    if (!m_aiHighlightedIds.isEmpty()) {
        m_aiHighlightedIds.clear();
        emit aiChanged();
    }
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
    d["token"] = m_authToken;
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
    QByteArray originHdr, hostHdr, tokenHdr, authHdr;
    for (int i = 1; i < lines.size(); ++i) {
        QByteArray l = lines[i].trimmed();
        int col = l.indexOf(':');
        if (col <= 0) continue;
        QByteArray k = l.left(col).trimmed().toLower();
        QByteArray v = l.mid(col + 1).trimmed();
        if (k == "content-length") contentLen = v.toInt();
        else if (k == "origin") originHdr = v;
        else if (k == "host") hostHdr = v;
        else if (k == "x-lab-token") tokenHdr = v;
        else if (k == "authorization") authHdr = v;
    }
    const int bodyStart = hdrEnd + 4;
    if (buf.size() < bodyStart + contentLen) return; // Esperar resto del body

    QByteArray body = buf.mid(bodyStart, contentLen);
    m_buffers.remove(sock);

    // Protección CSRF / DNS-Rebinding en loopback (bloquea Origin/Host externos con HTTP 403)
    auto isLoopbackOrigin = [](const QByteArray& orig) -> bool {
        const QByteArray lo = orig.toLower();
        return lo.startsWith("http://127.0.0.1") || lo.startsWith("http://localhost") ||
               lo.startsWith("http://[::1]");
    };
    auto isLoopbackHost = [](const QByteArray& host) -> bool {
        const QByteArray lh = host.toLower();
        return lh == "127.0.0.1" || lh.startsWith("127.0.0.1:") ||
               lh == "localhost" || lh.startsWith("localhost:") ||
               lh == "[::1]" || lh.startsWith("[::1]:");
    };
    if (!originHdr.isEmpty() && !isLoopbackOrigin(originHdr)) {
        sendHttpResponse(sock, 403, "Forbidden", "application/json",
                         "{\"error\":\"forbidden cross-origin request\"}");
        return;
    }
    if (!hostHdr.isEmpty() && !isLoopbackHost(hostHdr)) {
        sendHttpResponse(sock, 403, "Forbidden", "application/json",
                         "{\"error\":\"forbidden host header\"}");
        return;
    }
    QByteArray suppliedToken = tokenHdr;
    if (suppliedToken.isEmpty() && authHdr.toLower().startsWith("bearer ")) {
        suppliedToken = authHdr.mid(7).trimmed();
    }
    const char* reqAuthEnv = std::getenv("LAB_MCP_REQUIRE_AUTH");
    const bool requireAuth = (reqAuthEnv && reqAuthEnv[0] == '1');
    if (method == "POST" && (path == "/mcp" || path == "/rpc")) {
        if ((!suppliedToken.isEmpty() && suppliedToken != m_authToken.toUtf8()) ||
            (requireAuth && suppliedToken != m_authToken.toUtf8())) {
            sendHttpResponse(sock, 401, "Unauthorized", "application/json",
                             "{\"error\":\"invalid or missing X-Lab-Token\"}");
            return;
        }
    }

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
    ui["dmm_probes_detached"] = m_bridge->dmmProbesDetached();
    // Preserve output.dmm as live electrical telemetry. Report the VFD
    // separately: it can be holding a value or editing a limit.
    const auto& reading=m_bridge->displayedReading();
    const auto& live=m_bridge->output();
    const auto& d=m_bridge->state().dmm;
    const auto& cmp=m_bridge->dmmCompare();
    using Compare=lab::GdmComparePanel;
    QJsonObject display;
    display["primary"]=live.dmmConnected ? QString::fromStdString(reading.formatted) : QStringLiteral("-----");
    display["unit"]=live.dmmConnected ? QString::fromStdString(reading.unit) : QString::fromStdString(d.mode);
    display["shift"]=m_bridge->dmmShift();
    display["hold"]=d.hold;
    if (d.hold) display["hold_pct"]=d.holdPct;
    display["compare"]=cmp.active();
    if (cmp.active()) {
        display["compare_stage"]=cmp.stage()==Compare::Stage::Upper ? "HIGH" :
                                 cmp.stage()==Compare::Stage::Lower ? "LOW" : "MEASURE";
        if (cmp.stage()!=Compare::Stage::Upper) display["high_si"]=cmp.high();
        if (cmp.editing()) display["digit"]=cmp.editor().selected();
        else {
            display["low_si"]=cmp.low();
            const auto result=cmp.classify(d,live.dmmMain,live.dmmConnected);
            display["compare_result"]=result==Compare::Result::Invalid ? QJsonValue(QJsonValue::Null) :
                QJsonValue(QString::fromLatin1(Compare::resultName(result)));
        }
    }
    ui["dmm_panel"]=display;
    ui["can_replace_fuse"] = m_bridge->canReplaceFuse();
    ui["status_notice"] = m_bridge->statusNotice();
    ui["tick"] = m_bridge->screenTick();
    ui["last_pressed_btn"] = m_bridge->lastControl();
    ui["han_channel"] = m_bridge->hanChannel();
    if (m_window) {
        ui["active_view"] = m_window->property("activeView").toString();
        ui["dark_theme"] = m_window->property("darkTheme").toBool();
        ui["drawer_open"] = m_window->property("drawerOpen").toBool();
        ui["ai_panel_open"] = m_window->property("aiPanelOpen").toBool();
        ui["labs_panel_open"] = m_window->property("labsPanelOpen").toBool();
        ui["schematic_panel_open"] = m_window->property("schematicPanelOpen").toBool();
        ui["arduino_panel_open"] = m_window->property("arduinoPanelOpen").toBool();
        ui["analysis_panel_open"] = m_window->property("analysisPanelOpen").toBool();
        ui["selected_comp_id"] = m_bridge->selectedCompId();
        ui["tec_lab_id"] = m_bridge->tecLabId();
        QVariant camV;
        if (QMetaObject::invokeMethod(m_window, "cameraSummary", Q_RETURN_ARG(QVariant, camV))) {
            ui["camera_summary"] = camV.toString();
        }
    }
    res["ui"] = ui;
    res["mcp"] = QJsonObject{{"listening", isListening()}, {"url", endpointUrl()}, {"calls", m_callCount}};
    if (m_bridge->firmwareClient()) {
        res["gds_firmware_vm"] = m_bridge->firmwareClient()->statusJson();
    }
    res["gds_menu_model"] = QJsonObject::fromVariantMap(m_bridge->gdsMenuStateMap());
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
    t.append(schemaObj("list_instruments", "Lista los 4 instrumentos físicos modelados del laboratorio de electrónica EL-2110."));
    t.append(schemaObj("list_3d_controls", "Lista los 58 controles físicos 3D (perillas, botones, conectores BNC/jacks) con su ángulo, estado y descripción."));
    t.append(schemaObj("activate_3d_control", "Acciona cualquiera de los 58 controles físicos 3D (clic en botón/jack o giro de perilla con delta_steps).",
        {{"control_id", prop("string", "ID exacto de control 3D (ej. GDS_JACK_CH1, GDS_KNOB_CH1_VDIV, GPE_BTN_SERIES)")},
         {"delta_steps", prop("integer", "Pasos positivos/negativos para perillas (0 o 1 para botones)")}}, {"control_id"}));
    t.append(schemaObj("set_camera_view", "Cambia la vista de cámara 3D del laboratorio (Mesa, Hantek, GDS-1202B, GDM-8341, GPE-2323, Protoboard, Arduino, Montaje UNO) o ajusta órbita libre.",
        {{"view", prop("string")}, {"yaw", prop("number")}, {"pitch", prop("number")}, {"distance", prop("number")}}));
    t.append(schemaObj("set_ui_config", "Configura la interfaz 3D en vivo: tema claro/oscuro, panel de controles, panel de Agente IA/MCP, paneles Prácticas/Esquemático/Análisis/Digital-MCU, modo operativo y herramienta de protoboard.",
        {{"dark_theme", prop("boolean")}, {"drawer_open", prop("boolean")}, {"ai_panel_open", prop("boolean")},
         {"labs_panel_open", prop("boolean")}, {"schematic_panel_open", prop("boolean")},
         {"arduino_panel_open", prop("boolean")}, {"analysis_panel_open", prop("boolean")},
         {"labs_tab", prop("integer")}, {"analysis_tab", prop("integer")}, {"digital_tab", prop("integer")},
         {"selected_comp_id", prop("string")},
         {"op_mode", prop("integer")}, {"active_tool", prop("string")}, {"wire_color", prop("integer")},
         {"custom_comp_kind", prop("string")}, {"custom_comp_value", prop("number")}}));
    t.append(schemaObj("capture_3d_viewport", "Captura una imagen PNG real de la ventana GPU 3D actual de lab_3d.exe.",
        {{"path", prop("string", "Ruta absoluta de salida .png")}}, {"path"}));
    t.append(schemaObj("get_control_viewport_pos", "Proyecta control o terminal a la ventana Qt (x, y lógicos). Incluye window_width, window_height, window_dpr, inside_window y picked_id de la escena, sin activar el control.",
        {{"control_id", prop("string")}, {"endpoint", prop("string")}}));

    // 2. Protoboard libre, componentes, pines, cables, undo/redo, proyectos
    t.append(schemaObj("set_preset", "Carga uno de los presets del laboratorio (0..14; 5=dos cargas de 50 Ω, 10=RC Lab 8 (fig. 1), 12=mesa vacía, 13=escalón RC 5 V, 14=Lab 8 completo).",
        {{"preset_id", prop("integer")}}, {"preset_id"}));
    t.append(schemaObj("clear_breadboard", "Vacía completamente la protoboard (sin componentes, cables ni sondas).",
        {{"preserve_lab", prop("boolean", "Con true, conserva la guía y la rúbrica activas para montar desde cero.")}}));
    t.append(schemaObj("place_component", "Coloca o actualiza un componente electrónico (pasivo, activo o potencia: R, C, CP, L, D, ZENER, SCHOTTKY, LED, POT, NTC, LDR, FUSE, SW, BJT_NPN, BJT_PNP, NMOS, PMOS, JFET, IGBT, TRIAC, SCR, REGULATOR, OPAMP, NE555, LM3914, GATE, SHUNT, TRAFO, BATTERY, XTAL, PV_PANEL) entre orificios.",
        {{"id", prop("string")},
         {"kind", propEnum("string", {"R", "C", "CP", "L", "D", "ZENER", "LED", "POT", "NTC", "LDR", "FUSE", "SW", "BJT_NPN", "BJT_PNP", "NMOS", "OPAMP", "NE555", "LM3914", "GATE"})},
         {"a", prop("string")}, {"b", prop("string")}, {"c", prop("string")}, {"d", prop("string")}, {"e", prop("string")},
         {"nominal", prop("number")}, {"tol_pct", prop("number")}, {"esr", prop("number")}, {"pot_pos", prop("number")},
         {"rated_power_w", QJsonObject{{"type", "number"}, {"minimum", 0.001}, {"maximum", 1000.0},
                                      {"description", "Potencia nominal en W. Se conserva si se omite al editar el mismo tipo."}}},
          {"rating_v", QJsonObject{{"type", "number"}, {"minimum", .1}, {"maximum", 100.0},
                                   {"description", "Tensión nominal del capacitor C/CP en V. Se conserva al editar si se omite."}}},
         {"rating_a", prop("number")}, {"param2", prop("number")},
         {"subtype", prop("string", "Se conserva al editar el mismo tipo. Una cadena vacía lo borra.")}, {"tag", prop("string")}},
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
    t.append(schemaObj("set_probe", "Sonda GDS-1202B (ch 1 o 2, modo off/bnc/1x/10x y factor de pantalla). Omitir tip o gnd lo conserva; texto vacío retira solo ese extremo.",
        {{"ch", prop("integer")}, {"mode", propEnum("string", {"off", "bnc", "1x", "10x"})},
         {"screen_attn", prop("integer")}, {"tip", prop("string")}, {"gnd", prop("string")}}));
    t.append(schemaObj("set_scope_math", "Configura canal matemático del GDS-1202B (off, ch1-ch2, ch1+ch2, ch1*ch2, ch1/ch2).",
        {{"mode", propEnum("string", {"off", "ch1-ch2", "ch1+ch2", "ch1*ch2", "ch1/ch2"})}}, {"mode"}));
    t.append(schemaObj("set_scope_xy", "Activa o desactiva el modo XY (Lissajous / curva I-V de diodo) del GDS-1202B.",
        {{"enabled", prop("boolean")}}, {"enabled"}));
    t.append(schemaObj("set_scope_acq_mode", "Configura el modo de adquisición del GDS-1202B (0=Sample, 1=PeakDetect, 2=Average, 3=HighRes).",
        {{"mode", prop("integer")}}, {"mode"}));
    t.append(schemaObj("set_ground_isolator", "Activa/desactiva el modelo de transformador de aislamiento / sonda diferencial en el GDS-1202B (nunca desconectar PE física).",
        {{"isolated", prop("boolean")}}, {"isolated"}));
    t.append(schemaObj("set_dmm_mode", "Configura el multímetro GDM-8341 (modo DCV/ACV/DCI/ACI/OHM/CONT/DIODE/CAP/FREQ/PERIOD/DBM/DCACV/DCACI, rango manual, hold, rel, minmax, dbm_ref, jack y puntas).",
        {{"mode", prop("string")}, {"manual_fs", prop("number")}, {"dbm_ref", prop("number")},
         {"hold", prop("boolean")}, {"rel", prop("boolean")}, {"minmax", prop("boolean")},
         {"jack", propEnum("string", {"v", "ma", "12a"})},
         {"probe_r", prop("string")}, {"probe_b", prop("string")}, {"probes", propEnum("string", {"on", "off"})}}));
    t.append(schemaObj("set_dmm_dbm_ref", "Establece la impedancia de referencia dBm del GDM-8341 (2..8000 Ohm).",
        {{"ohms", prop("number")}}, {"ohms"}));
    t.append(schemaObj("toggle_dmm_minmax", "Activa o desactiva el registro MIN/MAX del GDM-8341."));
    t.append(schemaObj("set_gen", "Configura el generador Hantek HDG3000B serie (channel 1/2, on, wave, freq, vpp, offset, phase, duty, load50, mod_mode, sweep_on, burst_on, sync_out, variant_mhz).",
        {{"channel", prop("integer")}, {"on", prop("boolean")},
         {"wave", propEnum("string", {"sine", "square", "triangle", "ramp", "pulse", "noise", "arb", "harmonic", "dc"})},
         {"freq", prop("number")}, {"vpp", prop("number")}, {"offset", prop("number")},
         {"phase", prop("number")}, {"duty", prop("number")}, {"load50", prop("boolean")},
         {"mod_mode", prop("string")}, {"sweep_on", prop("boolean")}, {"burst_on", prop("boolean")},
         {"sync_out", prop("boolean")}, {"variant_mhz", prop("integer")}}));
    t.append(schemaObj("set_psu", "Configura la fuente GW Instek GPE-2323 (on, mode indep/series/parallel, voltage 0..32 V, ilimit 0.01..3.0 A, ch2_voltage, ch2_ilimit, ripple_mv, lock, set_view, fine_step).",
        {{"on", prop("boolean")}, {"ch1_on", prop("boolean")}, {"ch2_on", prop("boolean")},
         {"mode", propEnum("string", {"indep", "series", "parallel"})},
         {"voltage", prop("number")}, {"ilimit", prop("number")}, {"ch2_voltage", prop("number")}, {"ch2_ilimit", prop("number")},
         {"ripple_mv", prop("number")}, {"lock", prop("boolean")}, {"set_view", prop("boolean")}, {"fine_step", prop("boolean")}}));
    t.append(schemaObj("press_button", "Pulsa un botón físico/lógico de GDS-1202B, GDM-8341, Hantek HDG3000B, GPE-2323, NanoVNA-H4 o tinySA Ultra.",
        {{"device", prop("string")}, {"control", prop("string")}}, {"device", "control"}));
    t.append(schemaObj("turn_knob", "Ajusta una perilla a un valor exacto en GDS-1202B, Hantek o GPE-2323.",
        {{"device", prop("string")}, {"control", prop("string")}, {"value", prop("number")}}, {"device", "control", "value"}));
    t.append(schemaObj("read_screen", "Renderiza la pantalla actual de un instrumento (scope, dmm, hantek, psu, vna, sa) en PNG y devuelve su telemetría.",
        {{"instrument", propEnum("string", {"scope", "dmm", "hantek", "psu", "vna", "sa"})}, {"path", prop("string")}}, {"instrument"}));
    t.append(schemaObj("export_spice_netlist", "Exporta la netlist SPICE estándar (.cir con .print tran) lista para ngspice-47 -b.",
        {{"path", prop("string")}}, {"path"}));
    t.append(schemaObj("export_scope_csv", "Exporta las trazas actuales (CH1, CH2, Math y referencias R1/R2 activas) del GDS-1202B a CSV.",
        {{"path", prop("string")}}, {"path"}));
    t.append(schemaObj("export_scope_png", "Exporta la pantalla actual del GDS-1202B a PNG.",
        {{"path", prop("string")}}, {"path"}));
    t.append(schemaObj("scope_save_reference", "Guarda la traza actual de CH1 o CH2 en memoria de referencia R1/R2 del GDS-1202B para superposición y comparación multi-carga.",
        {{"slot", prop("integer")}, {"channel", prop("integer")}, {"label", prop("string")}}));
    t.append(schemaObj("scope_compare_reference", "Compara la traza en vivo de CH1/CH2 contra la referencia almacenada en R1/R2 (Vpp, Vmed, Vrms, diferencia RMS) o limpia referencias.",
        {{"slot", prop("integer")}, {"channel", prop("integer")}, {"action", propEnum("string", {"compare", "show", "hide", "clear"})}}));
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
    t.append(schemaObj("ai_cancel_prompt", "Solicita la cancelación cooperativa de una solicitud de agente IA interno en ejecución."));

    // 5. Fases 5-8: Fallos/Ambiente, 10 Prácticas TEC EL-2110, LM3914, Esquemáticos KiCad 10/SVG y Arduino Uno
    t.append(schemaObj("repair_component", "Repara o reemplaza un componente dañado (resistencia quemada, LED, fusible o capacitor) con las salidas apagadas.",
        {{"id", prop("string")}}, {"id"}));
    t.append(schemaObj("repair_all_faults", "Repara fallos virtuales del banco. El fusible interno de mA del GDM requiere ambas puntas retiradas; dmm_fuse_blocked indica si quedó pendiente."));
    t.append(schemaObj("set_light_lux", "Ajusta la iluminación ambiental virtual (lux) para fotoresistencias LDR.",
        {{"lux", prop("number")}}, {"lux"}));
    t.append(schemaObj("set_sensor_temp", "Ajusta la temperatura virtual (°C) de termistores NTC en la protoboard.",
        {{"celsius", prop("number")}}, {"celsius"}));
    t.append(schemaObj("list_tec_labs", "Lista los montajes de las 10 guías de EL-2110 y el Proyecto 1 LM3914. Cada figura puede tener más de una configuración."));
    t.append(schemaObj("load_tec_lab", "Carga un montaje por su id de list_tec_labs (ej. lab8_rc_math_b, lab9_pot_resistance, lab9_scope_divider, lab9_scope_diode_xy, lab10_bridge_rectifier_5k).",
        {{"lab_id", prop("string")}}, {"lab_id"}));
    t.append(schemaObj("evaluate_tec_lab", "Evalúa la rúbrica metrológica de la práctica EL-2110 activa contra los valores reales resueltos por el motor eléctrico."));
    t.append(schemaObj("lm3914_evaluate", "Evalúa el modelo de hoja de datos TI LM3914 (Proyecto 1 EL-2110) para cualquier voltaje de entrada, alimentación, modo barra/punto y escala.",
        {{"input_v", prop("number")}, {"supply_v", prop("number")},
         {"display_mode", propEnum("string", {"bar", "dot"})},
         {"scale_mode", propEnum("string", {"ti_5v21", "calibrated_5v", "project_10v"})},
         {"r1", prop("number")}, {"r2", prop("number")}}, {"input_v"}));
    t.append(schemaObj("export_kicad_schematic", "Exporta el circuito actual de la protoboard a formato real KiCad 10 (.kicad_sch S-expression) validado con kicad-cli; acepta mapa opcional footprints={id:Lib:Huella}.",
        {{"path", prop("string")}, {"footprints", prop("object", "Mapa opcional {BenchComp.id: 'Biblioteca:Huella'}")}}, {"path"}));
    t.append(schemaObj("list_kicad_footprints", "Lista las huellas KiCad 10 locales verificadas por tipo de componente (con mapeo exacto de pads 1-a-1)."));
    t.append(schemaObj("set_kicad_footprint", "Asigna o limpia la huella KiCad 10 explícita de una instancia concreta del banco por su comp_id (vacío para limpiar).",
        {{"comp_id", prop("string")}, {"footprint", prop("string")}}, {"comp_id"}));
    t.append(schemaObj("export_kicad_pcb", "Exporta el circuito actual a una PCB KiCad 10 de 2 o 4 capas (.kicad_pcb S-expression) ruteada limpia de DRC (--severity-all 0 avisos).",
        {{"path", prop("string")}, {"footprints", prop("object", "Mapa opcional {BenchComp.id: 'Biblioteca:Huella'}")},
         {"layers", prop("integer", "Capas de cobre: 2 (F.Cu/B.Cu) o 4 (F.Cu/In1.Cu/In2.Cu/B.Cu)")}}, {"path"}));
    t.append(schemaObj("export_schematic_svg", "Exporta el esquemático 2D vectorial (.svg) con anotaciones de voltajes de nodo y fallos.",
        {{"path", prop("string")}}, {"path"}));
    t.append(schemaObj("get_schematic_summary", "Devuelve el resumen topológico del esquemático 2D/KiCad (componentes, fuentes, redes, pines, cables y fallos)."));
    t.append(schemaObj("arduino_get_state", "Devuelve el estado completo del Arduino Uno virtual (ATmega328P AVR, pines eléctricos D0..A5, sensores, LCD 16x2, servo, buzzer y Monitor Serial)."));
    t.append(schemaObj("arduino_select_sketch", "Selecciona uno de los sketches integrados del Arduino Uno virtual (blink_d13, pwm_fade_d9, adc_voltmeter_a0, ntc_temp_alarm, hcsr04_servo_radar).",
        {{"sketch_id", prop("string")}}, {"sketch_id"}));
    t.append(schemaObj("arduino_load_sketch", "Compila/interpreta y carga un sketch personalizado en sintaxis Arduino C en el Arduino Uno virtual.",
        {{"code", prop("string")}}, {"code"}));
    t.append(schemaObj("arduino_load_hex", "Carga un firmware binario Intel HEX (.hex) directamente en la memoria Flash del CPU ATmega328P AVR.",
        {{"hex", prop("string")}}, {"hex"}));
    t.append(schemaObj("arduino_step", "Avanza la simulación del Arduino Uno virtual un intervalo dt_sec (actualizando AVR, PWM, ADC, LCD y acoplamiento MNA).",
        {{"dt_sec", prop("number")}}));
    t.append(schemaObj("arduino_set_sensors", "Configura los sensores virtuales acoplados al Arduino Uno (HC-SR04 distancia cm, NTC °C, LDR lux, potenciómetro A0 V).",
        {{"distance_cm", prop("number")}, {"ambient_temp_c", prop("number")}, {"light_lux", prop("number")}, {"pot_a0_volts", prop("number")}}));
    t.append(schemaObj("arduino_set_coupled", "Activa o desactiva el acoplamiento eléctrico directo de los pines del Arduino Uno (ARD:D0..A5) con la protoboard MNA.",
        {{"coupled", prop("boolean")}}, {"coupled"}));
    t.append(schemaObj("arduino_configure_io", "Envía bytes al receptor UART0 RX del ATmega328P y/o configura AREF (V) y dirección I2C del LCD 16x2.",
        {{"uart_rx", prop("string")}, {"aref_volts", prop("number")}, {"lcd_i2c_addr", prop("integer")}}));

    // 6. Puente opt-in al firmware real GDS-1202B (serie GDS-1000B V1.32) en QEMU nativo Windows (127.0.0.1)
    t.append(schemaObj("gds_firmware_status", "Devuelve el estado en vivo del puente al firmware real GDS-1202B (VM nativa Windows QEMU, FPS, transporte SHM/TCP, frames recibidos, estado de conexión y telemetría FPGA/DMA)."));
    t.append(schemaObj("gds_firmware_start", "Inicia la VM local QEMU nativa Windows del firmware oficial GDS-1202B (mode='live') o conecta a un puente loopback existente (mode='bridge', host, port).",
        {{"mode", propEnum("string", {"live", "bridge"})}, {"host", prop("string")}, {"port", prop("integer")}}));
    t.append(schemaObj("gds_firmware_stop", "Detiene/desconecta limpiamente el puente del firmware GDS-1202B y restaura el renderizado nativo C++ del osciloscopio.",
        {{"stop_remote", prop("boolean")}}));
    t.append(schemaObj("gds_firmware_button", "Envía una pulsación física de botón o softkey directamente al firmware real GDS-1202B (ej. GDS_BTN_MEASURE, cursor, autoset, ch2, utility, f1..f7, side1..side5 o código crudo).",
        {{"control", prop("string")}}, {"control"}));
    t.append(schemaObj("gds_firmware_knob", "Gira una perilla rotatoria directamente en el firmware real GDS-1202B (ej. GDS_KNOB_SDIV, GDS_KNOB_CH1_VDIV, GDS_KNOB_CH2_VDIV, GDS_KNOB_TRIG, GDS_KNOB_VARIABLE).",
        {{"control", prop("string")}, {"delta", prop("integer")}}, {"control", "delta"}));
    t.append(schemaObj("gds_scpi", "Ejecuta un comando o consulta SCPI en el núcleo nativo C++23 del GDS-1202B (*IDN?, *RST, *LRN?, :MEASure:<36 ítems>?, :CHAN1..2:*, :TIM:*, :TRIG:*, :ACQ:*, :DISP:*, :CURS:*, :MATH:*, :REF1..4:*, :BUS1:*, :SYST:*).",
        {{"command", prop("string")}}, {"command"}));
    t.append(schemaObj("gds_firmware_scpi", "Envía un comando o consulta SCPI directamente al firmware oficial GDS-1202B en ejecución dentro de QEMU (vía /dev/ttyGS0 -> /dev/ttyPS0).",
        {{"command", prop("string")}}, {"command"}));
    t.append(schemaObj("vna_firmware_status", "Devuelve el estado del puente de firmware real NanoVNA-H4 v1.2.46 (STM32F303 Cortex-M4F, 480x320 win32-shm, DUT activo)."));
    t.append(schemaObj("vna_firmware_control", "Opera el firmware real NanoVNA-H4 v1.2.46: start/stop VM, inyectar DUT (open/short/load50/res/rc_series/rl_series/thru/atten), vincular carga del banco (bind_bench), pulsar jog (LEFT/PUSH/RIGHT), tocar pantalla táctil 480x320 (touch x,y) o ejecutar shell CDC.",
        {{"action", propEnum("string", {"start", "stop", "dut", "bind_bench", "press", "touch", "shell"})},
         {"port", prop("integer")}, {"spec", prop("string")}, {"control", prop("string")},
         {"x", prop("integer")}, {"y", prop("integer")},
         {"command", prop("string")}, {"timeout_ms", prop("integer")}}, {"action"}));
    t.append(schemaObj("gds_menu_state", "Devuelve el estado completo del modelo de menús nativo GDS-1202B (atlas 15 raíces/83 nodos, nodo activo, 7 softkeys inferiores, 5 laterales, popup y hardware frontal)."));
    t.append(schemaObj("gds_parity_run", "Ejecuta una comparación diferencial SCPI rápida (*IDN?, *LRN? y comandos opcionales) entre el núcleo nativo C++23 y la VM de firmware GDS-1202B (si está conectada), y opcionalmente recorre todas las aristas del atlas (verify_atlas_edges=true).",
        {{"commands", QJsonObject{{"type", "array"}, {"items", prop("string")}}},
         {"verify_atlas_edges", prop("boolean")}}));

    // 7. Suite TEC 9 Áreas (Currículo, Importadores, AC/Bode, Control/SLX/MATLAB, DSP/EM/GGB, Verilog/VCD, RISC-V, FV, ADS1115/STL)
    t.append(schemaObj("tec_list_areas", "Lista las 9 áreas curriculares de Ingeniería Electrónica (01..09) con conteo de prácticas y archivos locales (incluye estado de 07 Cursos de Servicio)."));
    t.append(schemaObj("tec_list_practices", "Lista las prácticas curriculares filtradas por área (01..09) o curso (ej. EL-2110, EL-4514, EL-5409).",
        {{"area_code", prop("string")}, {"course_code", prop("string")}}));
    t.append(schemaObj("tec_list_resources", "Consulta el índice solo lectura por área, curso exacto, extensión o búsqueda. Devuelve alias y huella de catálogo.",
        {{"area_code", prop("string")}, {"course_code", prop("string")}, {"ext", prop("string")}, {"query", prop("string")},
         {"max_results", prop("integer")}, {"rescan", prop("boolean")}}));
    t.append(schemaObj("tec_software_compat", "Devuelve la matriz de compatibilidad técnica para el área 08 Software y módulos nativos del emulador."));
    t.append(schemaObj("tec_import_file", "Importa o inspecciona un archivo técnico (.ms14, .pdsprj, .slx, .m, .v, .vcd, .asm, .ino, .ggb, .stl) devolviendo informe forense y SHA-256.",
        {{"path", prop("string")}}, {"path"}));
    t.append(schemaObj("run_ac_bode_sweep", "Ejecuta un barrido AC / Bode sobre el circuito real de la protoboard (MNA AC o ngspice .ac dec) con detección de fc (-3 dB) y f0.",
        {{"f_start_hz", prop("number")}, {"f_stop_hz", prop("number")}, {"points_per_decade", prop("integer")},
         {"use_ngspice", prop("boolean")}, {"show_on_scope", prop("boolean")}}));
    t.append(schemaObj("control_analyze", "Analiza una planta curricular (mass_spring_damper, dc_motor, inverted_pendulum, trms_33942) o función de transferencia num/den (step, pid, impulse, bode, nyquist, rlocus, c2d_zoh, c2d_tustin).",
        {{"plant", prop("string")}, {"num", prop("string")}, {"den", prop("string")},
         {"mode", propEnum("string", {"step", "pid", "impulse", "bode", "nyquist", "rlocus", "c2d_zoh", "c2d_tustin"})},
         {"kp", prop("number")}, {"ki", prop("number")}, {"kd", prop("number")},
         {"t_end", prop("number")}, {"ts", prop("number")}}));
    t.append(schemaObj("control_simulate_slx", "Descomprime, analiza y simula por RK4 un modelo Simulink (.slx) con soporte opcional de variables de workspace.",
        {{"path", prop("string")}, {"workspace", prop("object")}}, {"path"}));
    t.append(schemaObj("matlab_run_script", "Ejecuta en proceso el subconjunto seguro de MATLAB (.m: código o ruta) con puente SymPy opt-in para scripts simbólicos.",
        {{"code_or_path", prop("string")}, {"enable_sympy", prop("boolean")}}, {"code_or_path"}));
    t.append(schemaObj("dsp_analyze_signals", "FFT/PSD, modulación y filtros H(s)/H(z). Pasa bajos: p1 orden, p2 rizado Chebyshev (dB), p3 corte (Hz); notch: p1 f0 (Hz), p2 Q, p3 fs (Hz). am_dsb_sc_tec reproduce fir1(40,W*Ts).",
        {{"mode", propEnum("string", {"fft", "am_dsb_lc", "am_dsb_sc", "am_dsb_sc_tec", "fm", "pm", "ask", "fsk", "bpsk", "qpsk", "butterworth", "chebyshev1", "notch"})},
         {"p1", prop("number")}, {"p2", prop("number")}, {"p3", prop("number")}}, {"mode"}));
    t.append(schemaObj("em_analyze_line_smith", "Calcula impedancia Z_in, Gamma, VSWR, pérdida de retorno, trayectoria Carta de Smith, stub simple o propagación de onda plana (Brewster/Fresnel/skin depth).",
        {{"mode", propEnum("string", {"line", "plane_wave"})},
         {"z0", prop("number")}, {"r_load", prop("number")}, {"x_load", prop("number")},
         {"length_m", prop("number")}, {"freq_hz", prop("number")}, {"vf", prop("number")},
         {"alpha_np_m", prop("number")}, {"solve_stub", prop("boolean")},
         {"er1", prop("number")}, {"er2", prop("number")}, {"sigma2", prop("number")}, {"incidence_deg", prop("number")}}));
    t.append(schemaObj("inspect_ggb_file", "Inspecciona un archivo GeoGebra (.ggb) devolviendo elementos, expresiones, comandos, miniatura PNG y SHA-256.",
        {{"path", prop("string")}}, {"path"}));
    t.append(schemaObj("verilog_simulate", "Simula código o archivo Verilog RTL (.v o preset suma/multiplier) en el motor nativo C++23 generando trazas VCD.",
        {{"source", prop("string")}}, {"source"}));
    t.append(schemaObj("vcd_inspect", "Parsea un archivo de ondas IEEE 1364 (.vcd) y devuelve canales, timescale y transiciones.",
        {{"path", prop("string")}}, {"path"}));
    t.append(schemaObj("riscv_load_and_run", "Ensambla y ejecuta código RISC-V RV32IM (.asm, ruta o preset fibonacci/factorial/sum_array) devolviendo registros x0-x31 y pipeline de 5 etapas.",
        {{"program", prop("string")}, {"action", propEnum("string", {"load", "step", "run", "reset"})}, {"max_steps", prop("integer")}}));
    t.append(schemaObj("pv_sweep_curve", "Barre las curvas I-V y P-V de un módulo fotovoltaico según irradiancia (W/m²) y temperatura (°C) devolviendo Voc, Isc, Vmpp, Impp, Pmpp y FF.",
        {{"irradiance_wm2", prop("number")}, {"temp_c", prop("number")}}));
    t.append(schemaObj("ads1115_ppg_simulate", "Simula adquisición ADC I2C ADS1115 de 16 bits sobre señal PPG sintética educativa con filtro Notch 60 Hz y estimación BPM.",
        {{"target_bpm", prop("number")}, {"hum_60hz_v", prop("number")}, {"sps", prop("number")}}));
    t.append(schemaObj("inspect_stl_file", "Inspecciona un modelo 3D STL binario o ASCII devolviendo triángulos, dimensiones en mm, área, volumen y SHA-256.",
        {{"path", prop("string")}}, {"path"}));

    // 8. Plan v3: Representación Intermedia Universal sin pérdida, Matriz L1–L9, GeoGebra dinámico y Touchstone RF
    t.append(schemaObj("v3_inspect_project", "Inspecciona cualquier archivo o proyecto multi-archivo en el formato canónico UniversalProject (tec.universal-project/3.0), preservando entradas embebidas, dependencias, elementos no soportados y nivel L1–L9.",
        {{"path", prop("string")}}, {"path"}));
    t.append(schemaObj("v3_roundtrip_project", "Ejecuta verificación de round-trip sin pérdida (importar -> editar opcional -> exportar -> reimportar) devolviendo el informe exacto de pérdidas.",
        {{"path", prop("string")}, {"edit_element_id", prop("string")}, {"edit_value", prop("number")}}, {"path"}));
    t.append(schemaObj("v3_interoperability_matrix", "Devuelve la matriz maestra de interoperabilidad Plan v3 (escala L1–L9 por ecosistema, prioridad P0/P1/P2 y brechas técnicas exactas)."));
    t.append(schemaObj("v3_ggb_evaluate", "Evalúa dinámicamente un archivo GeoGebra (.ggb) con valores personalizados de deslizadores devolviendo puntos 2D/3D, curvas f(x), derivadas y JS preservado.",
        {{"path", prop("string")}, {"sliders", prop("object")}}, {"path"}));
    t.append(schemaObj("v3_touchstone_analyze", "Importa y analiza parámetros S de radiofrecuencia Touchstone (.s1p/.s2p/.snp, 1..16 puertos) devolviendo VSWR, Return Loss, Insertion Loss e impedancia Zin.",
        {{"path", prop("string")}}, {"path"}));
    t.append(schemaObj("v3_mat_inspect", "Inspecciona un archivo binario MATLAB Level-5 (.mat, sin comprimir o zlib miCOMPRESSED) en C++23 nativo.",
        {{"path", prop("string")}}, {"path"}));
    t.append(schemaObj("v3_eda_inspect", "Inspecciona archivos Gerber RS-274X, Excellon .drl, VHDL, EAGLE XML, Qucs o mallas 3D OBJ/PLY en C++23 nativo.",
        {{"path", prop("string")}}, {"path"}));

    for (const auto& tool : coreV4Tools()) t.append(tool);
    t.append(schemaObj("v4_robot_6dof", "Calcula cinemática directa DH y cinemática inversa Levenberg-Marquardt de un brazo robótico industrial de 6 GDL.",
        {{"solve_ik", prop("boolean")}, {"tx_mm", prop("number")}, {"ty_mm", prop("number")}, {"tz_mm", prop("number")}}));
    t.append(schemaObj("v4_display_sim", "Simula periféricos de pantalla digitales: protocolo NRZ WS2812B 24-bit GRB (ws2812b) o controlador TFT SPI ILI9341 RGB565 (ili9341).",
        {{"kind", propEnum("string", {"ws2812b", "ili9341"})}, {"p1", prop("number")}, {"p2", prop("number")}}, {"kind"}));
    t.append(schemaObj("v4_monte_carlo_tolerance", "Ejecuta análisis estadístico Monte Carlo (0.01%..20%) comparado contra sensibilidad analítica RSS en divider, rc_cutoff o rlc_resonance.",
        {{"topology", propEnum("string", {"divider", "rc_cutoff", "rlc_resonance"})},
         {"nom1", prop("number")}, {"tol_pct1", prop("number")},
         {"nom2", prop("number")}, {"tol_pct2", prop("number")},
         {"trials", prop("integer")}}, {"topology"}));
    t.append(schemaObj("v4_passive_scale_parasitics", "Analiza pasivos de rango completo (pF..F, nH..H), saturación no lineal de núcleo L(I), ESR/ESL/DCR/SRF, cristales BVD y líneas de retardo.",
        {{"kind", propEnum("string", {"capacitor", "inductor", "cm_choke", "piezo_xtal", "delay_line"})},
         {"value_si", prop("number")}, {"freq_hz", prop("number")},
         {"current_a", prop("number")}, {"temp_c", prop("number")}}, {"kind", "value_si"}));
    t.append(schemaObj("v4_subsystem_model", "Ejecuta modelos físicos/matemáticos C++23 por dominio Plan 809 (semiconductors, analog_ic, digital_msi, memory, sensors, actuators, power_electronics, interconnect, protection, hmi_displays, rf_telecom, electromagnetics, control_robotics, pcb_mfg, vlsi, biomedical_edu, physics_waves, faults_advanced, materials_advanced, sensor_environment, workbench_tools, bom_parametric). Para electromagnetics:point_charges_coulomb: p1/p2 en uC, p3 en m > 0; solo ausentes toman 1, -1, 0.1.",
        {{"domain", prop("string")}, {"model", prop("string")},
         {"p1", prop("number")}, {"p2", prop("number")}, {"p3", prop("number")}}, {"domain", "model"}));
    t.append(schemaObj("v3_hdf5_datasets", "Lee en C++23 nativo superbloque y datasets numéricos (compact/contiguous) de archivos HDF5 / MATLAB v7.3 (.h5/.mat).",
        {{"path", prop("string")}}, {"path"}));
    t.append(schemaObj("set_transistor_level_ics", "Activa o desactiva la expansión opt-in a nivel de transistores (BJT/CMOS) de OPAMP, GATE, NE555, LM3914, REGULATOR y ANALOG_SWITCH en la simulación MNA de la protoboard principal.",
        {{"enabled", prop("boolean")}}, {"enabled"}));
    t.append(schemaObj("v4_fpga_synth_pnr", "Ejecuta síntesis RTL (Yosys), Place-and-Route (nextpnr), STA (icetime) y verificación de bitstream FPGA nativo Windows x64.",
        {{"verilog", prop("string")}, {"family", propEnum("string", {"ice40", "ecp5", "xilinx"})}, {"top_module", prop("string")}}));
    t.append(schemaObj("v4_scada_bus_run", "Ejecuta bus SCADA industrial unificado en loopback (Modbus TCP/RTU CRC-16 + MQTT v3.1.1 + OPC-UA) acoplado a PlcRuntime.",
        {{"scenario", prop("string")}, {"setpoint", prop("number")}, {"scans", prop("integer")}}));
    t.append(schemaObj("v4_em_fem_adaptive", "Resuelve FEM 3D tetraédrico P1/P2 con frontera curva NURBS/analítica y refinamiento adaptativo h por estimador de Kelly.",
        {{"geometry", propEnum("string", {"curved_coax", "eccentric_sphere", "step_nurbs"})},
         {"poly_order", prop("integer")}, {"max_levels", prop("integer")}, {"er", prop("number")}, {"step_path", prop("string")}}));
    t.append(schemaObj("v4_quantum_tcad_run", "Ejecuta solver cuántico autoconsistente Schrödinger-Poisson + transporte Landauer-NEGF para nodos sub-7 nm (FinFET/GAAFET).",
        {{"node", propEnum("string", {"7nm", "5nm", "3nm", "2nm"})}, {"architecture", propEnum("string", {"finfet", "gaafet"})},
         {"gate_length_nm", prop("number")}, {"vdd_v", prop("number")}}));
    t.append(schemaObj("inject_bench_fault", "Inyecta una avería física real (taxonomía v4) sobre cualquier componente activo de la protoboard 3D.",
        {{"comp_id", prop("string")}, {"fault_mode", prop("string")}}, {"comp_id", "fault_mode"}));
    t.append(schemaObj("apply_rework_tool", "Aplica una herramienta de diagnóstico o reparación 3D en vivo (cámara IR, microscopio 3x, continuidad, pulsera ESD, flux, cautín, malla desoldadora, pinza) respetando enclavamientos de energía y ESD.",
        {{"comp_id", prop("string")}, {"tool_id", prop("string")}}, {"tool_id"}));
    t.append(schemaObj("v3_export_ms14", "Exporta el circuito activo a formato experimental .ms14 empaquetado PKWARE DCL con verificación de relectura.",
        {{"path", prop("string")}}, {"path"}));
    t.append(schemaObj("v3_export_pdsprj", "Exporta vista previa digital binaria .pdsprj (CDB7 + ISIS DSN) con verificación local de endpoints.",
        {{"path", prop("string")}}, {"path"}));
    t.append(schemaObj("v3_stl_repair", "Repara aristas no-manifold, triángulos degenerados y orientación normal en una malla 3D STL.",
        {{"input_path", prop("string")}, {"output_path", prop("string")}}, {"input_path", "output_path"}));
    t.append(schemaObj("run_kicad_pcb_drc", "Ejecuta kicad-cli pcb drc --severity-all --format json sobre un archivo .kicad_pcb y devuelve el informe estructurado.",
        {{"path", prop("string")}}, {"path"}));
    t.append(schemaObj("firmware_profiles_list", "Lista todos los perfiles de firmware real del Bus Unificado Multi-Instrumento (GDS-1202B, NanoVNA-H4, tinySA Ultra, HDG3000B, GDM-8341) con su estado."));
    t.append(schemaObj("firmware_vm_start", "Inicia un perfil de firmware real en el Bus Unificado Multi-Instrumento.",
        {{"profile", prop("string")}, {"port", prop("integer")}}, {"profile"}));
    t.append(schemaObj("firmware_vm_stop", "Detiene un perfil de firmware real activo en el Bus Unificado Multi-Instrumento.",
        {{"profile", prop("string")}, {"stop_remote", prop("boolean")}}, {"profile"}));
    t.append(schemaObj("firmware_vm_status", "Consulta el estado en vivo de un perfil específico o de todos los perfiles del Bus Unificado de Firmware.",
        {{"profile", prop("string")}}));
    t.append(schemaObj("firmware_vm_control", "Envía un control físico (botón, encoder o jog) a un perfil del Bus Unificado de Firmware.",
        {{"profile", prop("string")}, {"control", prop("string")}, {"delta", prop("integer")}, {"push", prop("boolean")}}, {"profile", "control"}));
    t.append(schemaObj("firmware_touch", "Envía un toque táctil (x 0..479, y 0..319) a la pantalla LCD 480x320 de NanoVNA-H4 o tinySA Ultra.",
        {{"profile", propEnum("string", {"nanovna_h4", "tinysa_ultra"})}, {"x", prop("integer")}, {"y", prop("integer")}}, {"profile", "x", "y"}));
    t.append(schemaObj("firmware_vm_command", "Ejecuta un comando SCPI o consola shell en el perfil de instrumento especificado.",
        {{"profile", prop("string")}, {"command", prop("string")}, {"timeout_ms", prop("integer")}}, {"profile", "command"}));
    t.append(schemaObj("firmware_vm_stimulus", "Inyecta estímulos de circuito (dut, dut_table S11/S21 o espectro FFT) al perfil de firmware especificado.",
        {{"profile", prop("string")}, {"stimulus", prop("object")}}, {"profile", "stimulus"}));
    t.append(schemaObj("hdg_scpi", "Ejecuta comandos o consultas SCPI del generador Hantek HDG3000B (CH1/CH2, AM/FM/PM/FSK/PWM, SWEEP, BURST, TRIGGER, SYST:ERR?).",
        {{"command", prop("string")}}, {"command"}));
    t.append(schemaObj("gdm_scpi", "Ejecuta comandos o consultas SCPI del multímetro GW Instek GDM-8341 (CONF, MEAS, READ?, FETC?, SENS:DET:RATE, CALC, SYST:ERR?) acoplado al banco real.",
        {{"command", prop("string")}}, {"command"}));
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
    if (const auto error = coreV4ArgumentError(name, args); !error.isEmpty())
        return finish({{"ok", false}, {"error", error}}, false);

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
        QJsonArray paArr;
        for (const auto& v : m_bridge->panelAreas()) {
            const QVariantMap pm = v.toMap();
            const QString pid = pm.value("id").toString();
            paArr.append(QJsonObject{
                {"id", pid}, {"kind", "panel_area"},
                {"depressed", m_bridge->controlDepressed(pid)},
                {"hint", m_bridge->controlHint(pid)}
            });
        }
        return finish(QJsonObject{{"count", arr.size()}, {"controls", arr},
                                  {"panel_areas_count", paArr.size()}, {"panel_areas", paArr},
                                  {"total_pickable_count", arr.size() + paArr.size()}});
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
            else if (args.contains("dark")) m_window->setProperty("darkTheme", args.value("dark").toBool());
            if (args.contains("drawer_open")) m_window->setProperty("drawerOpen", args.value("drawer_open").toBool());
            if (args.contains("ai_panel_open")) m_window->setProperty("aiPanelOpen", args.value("ai_panel_open").toBool());
            if (args.contains("labs_panel_open")) m_window->setProperty("labsPanelOpen", args.value("labs_panel_open").toBool());
            if (args.contains("schematic_panel_open")) m_window->setProperty("schematicPanelOpen", args.value("schematic_panel_open").toBool());
            if (args.contains("arduino_panel_open")) m_window->setProperty("arduinoPanelOpen", args.value("arduino_panel_open").toBool());
            if (args.contains("analysis_panel_open")) m_window->setProperty("analysisPanelOpen", args.value("analysis_panel_open").toBool());
            if (args.contains("labs_tab")) m_window->setProperty("labsSubTab", args.value("labs_tab").toInt());
            if (args.contains("analysis_tab")) m_window->setProperty("analysisSubTab", args.value("analysis_tab").toInt());
            if (args.contains("digital_tab")) m_window->setProperty("digitalSubTab", args.value("digital_tab").toInt());
        }
        if (args.contains("selected_comp_id")) m_bridge->setSelectedCompId(args.value("selected_comp_id").toString());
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
    if (name == "get_control_viewport_pos") {
        if (!m_window) return finish(QJsonObject{{"error", "Ventana 3D no inicializada"}}, false);
        QCoreApplication::processEvents(QEventLoop::AllEvents, 40);
        QVariant posStr;
        if (args.contains("control_id") && !args.value("control_id").toString().isEmpty()) {
            QMetaObject::invokeMethod(m_window, "findControlPos", Q_RETURN_ARG(QVariant, posStr),
                                      Q_ARG(QVariant, args.value("control_id").toString()));
        } else if (args.contains("endpoint") && !args.value("endpoint").toString().isEmpty()) {
            QVariantMap wp = m_bridge->endpointWorldPos(args.value("endpoint").toString());
            QMetaObject::invokeMethod(m_window, "projectWorldToViewport", Q_RETURN_ARG(QVariant, posStr),
                                      Q_ARG(QVariant, wp.value("x").toDouble()),
                                      Q_ARG(QVariant, wp.value("y").toDouble()),
                                      Q_ARG(QVariant, wp.value("z").toDouble()));
        }
        const QStringList parts = posStr.toString().split(',');
        if (parts.size() != 2) return finish(QJsonObject{{"found", false}}, false);
        const double x = parts[0].toDouble(), y = parts[1].toDouble();
        const bool okPos = (x >= 0.0 && y >= 0.0);
        // QML maps to the root item in logical units. An external Win32 client
        // may have a different DPI context; expose the actual window extents,
        // not the render texture size or a guessed system scale factor.
        const auto width = m_window->width(), height = m_window->height();
        const bool inside = okPos && x < width && y < height;
        QVariant hit;
        if (inside)
            QMetaObject::invokeMethod(m_window, "debugPickAt", Q_RETURN_ARG(QVariant, hit),
                                      Q_ARG(QVariant, x), Q_ARG(QVariant, y));
        return finish(QJsonObject{{"found", okPos}, {"x", x}, {"y", y},
                     {"window_width", width}, {"window_height", height},
                     {"window_dpr", m_window->devicePixelRatio()},
                     {"inside_window", inside}, {"picked_id", hit.toString()}}, okPos);
    }

    if (name == "set_preset") {
        m_bridge->setPreset(args.value("preset_id").toInt(0));
        return finish(buildStateSnapshot());
    }
    if (name == "clear_breadboard") {
        const auto preserve = args.value("preserve_lab");
        if (!preserve.isUndefined() && !preserve.isBool())
            return finish(QJsonObject{{"error", "preserve_lab debe ser booleano"}}, false);
        if (preserve.toBool(false)) m_bridge->clearBreadboardKeepLab();
        else m_bridge->clearBreadboard();
        return finish(buildStateSnapshot());
    }
    if (name == "place_component") {
        // Validate before upsertComponent pushes undo and clears the redo stack.
        // Only an absent key means unchanged. Zero, null and nonnumbers are not omissions.
        const auto powerArg = args.value("rated_power_w");
        const double watts = powerArg.toDouble(-1.0);
        if (!powerArg.isUndefined() && (!powerArg.isDouble() || !std::isfinite(watts) ||
                                        watts < 0.001 || watts > 1000.0))
            return finish(QJsonObject{{"error", "rated_power_w debe estar entre 0.001 y 1000 W"}}, false);
        const auto subtypeArg = args.value("subtype");
        if (!subtypeArg.isUndefined() && !subtypeArg.isString())
            return finish(QJsonObject{{"error", "subtype debe ser texto"}}, false);
        QString subtype = subtypeArg.toString();
        if (subtypeArg.isString() && subtype.isEmpty()) subtype = QStringLiteral("");
        QString id = args.value("id").toString();
        QString kind = args.value("kind").toString("R").toUpper();
        const auto voltArg = args.value("rating_v");
        const double ratingV = voltArg.toDouble(-1.0);
        if (!voltArg.isUndefined() && (!voltArg.isDouble() || !std::isfinite(ratingV) ||
                                       ratingV < .1 || ratingV > 100.0 || (kind != "C" && kind != "CP")))
            return finish(QJsonObject{{"error", "rating_v debe ser 0.1–100 V y sólo aplica a capacitores C/CP"}}, false);
        QString a = args.value("a").toString();
        QString b = args.value("b").toString();
        double nom = args.value("nominal").toDouble(1000.0);
        double tol = args.value("tol_pct").toDouble(0.0);
        double esr = args.contains("esr") ? args.value("esr").toDouble() : -1.0;
        double pot = args.value("pot_pos").toDouble(0.5);
        QString tag = args.value("tag").toString(id);
        bool placed = m_bridge->upsertComponent(
            id, kind, a, b, nom, tol, esr, pot, tag,
            args.value("c").toString(), args.value("d").toString(), args.value("e").toString(),
            watts, args.value("rating_a").toDouble(1.0), args.value("param2").toDouble(0.0), subtype, ratingV);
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
        const int ch=args.contains("ch") ? args.value("ch").toInt(-1) : 1;
        if (ch!=1 && ch!=2)
            return finish(QJsonObject{{"error", "ch debe ser 1 o 2"}},false);
        for (const auto* key : {"tip","gnd"}) {
            if (args.contains(key) && !args.value(key).isString())
                return finish(QJsonObject{{"error", QString("%1 debe ser texto").arg(key)}},false);
        }
        if (args.contains("mode")) {
            if (ch == 2) m_bridge->setProbe2(args.value("mode").toString());
            else m_bridge->setProbe(args.value("mode").toString());
        }
        if (args.contains("screen_attn")) {
            if (ch == 2) m_bridge->setScreenAttn2(args.value("screen_attn").toInt());
            else m_bridge->setScreenAttn(args.value("screen_attn").toInt());
        }
        if (args.contains("tip") || args.contains("gnd")) {
            m_bridge->setScopeEndpoints(ch,args.value("tip").toString(),args.value("gnd").toString(),
                                        args.contains("tip"),args.contains("gnd"));
        }
        return finish(buildStateSnapshot());
    }
    if (name == "set_scope_math") {
        QString m = args.value("mode").toString("off").toLower();
        int mm = (m == "ch1-ch2" || m == "sub") ? 1
               : ((m == "ch1+ch2" || m == "add") ? 2
               : ((m == "ch1*ch2" || m == "mul") ? 3 : 0));
        m_bridge->setScopeMathMode(mm);
        return finish(buildStateSnapshot());
    }
    if (name == "set_scope_xy") {
        m_bridge->setScopeXyMode(args.value("enabled").toBool(false));
        return finish(buildStateSnapshot());
    }
    if (name == "set_scope_acq_mode") {
        m_bridge->setScopeAcqMode(args.value("mode").toInt(0));
        return finish(buildStateSnapshot());
    }
    if (name == "set_ground_isolator") {
        m_bridge->setScopeEarthIsolated(args.value("isolated").toBool(false));
        return finish(buildStateSnapshot());
    }
    if (name == "set_dmm_mode") {
        if (args.contains("mode")) m_bridge->setDmmMode(args.value("mode").toString());
        if (args.contains("manual_fs")) m_bridge->setDmmManualFullScale(args.value("manual_fs").toDouble());
        if (args.contains("dbm_ref")) m_bridge->setDmmDbmRef(args.value("dbm_ref").toDouble());
        if (args.value("probes").toString() == "off") m_bridge->setDmmProbes(false);
        else if (args.value("probes").toString() == "on") m_bridge->setDmmProbes(true);
        if (args.contains("probe_r") || args.contains("probe_b")) {
            m_bridge->setDmmEndpoints(
                args.contains("probe_r") ? args.value("probe_r").toString() : QString(),
                args.contains("probe_b") ? args.value("probe_b").toString() : QString());
        }
        if (args.contains("jack")) {
            const QString jk = args.value("jack").toString().toLower();
            if (jk == "v") m_bridge->activateControl("GDM_JACK_V", 1);
            else if (jk == "ma" || jk == "0.5a") m_bridge->activateControl("GDM_JACK_MA", 1);
            else if (jk == "12a" || jk == "10a") m_bridge->activateControl("GDM_JACK_12A", 1);
        }
        if (args.contains("hold") && args.value("hold").toBool() != m_bridge->dmmHold()) {
            if (args.value("hold").toBool()) m_bridge->toggleDmmFlag("hold");
            else m_bridge->sustainControl("GDM_BTN_HOLD"); // explicit state change, not a second short press
        }
        if (args.contains("rel") && args.value("rel").toBool() != m_bridge->dmmRel()) m_bridge->toggleDmmFlag("rel");
        if (args.contains("minmax") && args.value("minmax").toBool() != m_bridge->dmmMinMaxActive()) m_bridge->toggleDmmMinMax();
        return finish(buildStateSnapshot());
    }
    if (name == "set_dmm_dbm_ref") {
        m_bridge->setDmmDbmRef(args.value("ohms").toDouble(600.0));
        return finish(buildStateSnapshot());
    }
    if (name == "toggle_dmm_minmax") {
        m_bridge->toggleDmmMinMax();
        return finish(buildStateSnapshot());
    }
    if (name == "set_gen") {
        if (args.contains("variant_mhz")) {
            const int mhz = args.value("variant_mhz").toInt(60);
            m_bridge->setGenVariant(QString("HDG3%1B (%2 MHz)").arg(mhz == 100 ? "102" : (mhz == 80 ? "082" : (mhz == 30 ? "032" : (mhz == 15 ? "012" : "062")))).arg(mhz));
        }
        if (args.contains("channel")) {
            const int targetCh = (args.value("channel").toInt(1) == 2) ? 2 : 1;
            if (m_bridge->hanChannel() != targetCh) m_bridge->activateControl("HAN_BTN_CHANNEL", 1);
        }
        const bool currentLoad50 = m_bridge->genLoad50();
        const bool load50 = args.value("load50").toBool(currentLoad50);
        // A reference-only change must leave the Thevenin source unchanged.
        const double referenceRatio = load50 == currentLoad50 ? 1.0 : (load50 ? 0.5 : 2.0);
        if (!m_bridge->setGenFullParams(
            args.contains("on") ? args.value("on").toBool() : m_bridge->genOn(),
            args.contains("wave") ? args.value("wave").toString() : m_bridge->genWave(),
            args.contains("freq") ? args.value("freq").toDouble() : m_bridge->genFreq(),
            args.contains("vpp") ? args.value("vpp").toDouble() : m_bridge->genVpp() * referenceRatio,
            args.contains("offset") ? args.value("offset").toDouble() : m_bridge->genOffset() * referenceRatio,
            args.contains("phase") ? args.value("phase").toDouble() : m_bridge->genPhase(),
            args.contains("duty") ? args.value("duty").toDouble() : m_bridge->genDuty(),
            load50))
            return finish(QJsonObject{{"error", m_bridge->statusNotice()}}, false);
        if (args.contains("mod_mode")) m_bridge->setHanModMode(args.value("mod_mode").toString());
        if (args.contains("sweep_on")) m_bridge->setHanSweepOn(args.value("sweep_on").toBool(), false);
        if (args.contains("burst_on")) m_bridge->setHanBurstOn(args.value("burst_on").toBool());
        if (args.contains("sync_out")) m_bridge->setHanSyncOut(args.value("sync_out").toBool());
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
        if (args.contains("ch1_on")) m_bridge->setPsuChannelEnable(1, args.value("ch1_on").toBool());
        if (args.contains("ch2_on")) m_bridge->setPsuChannelEnable(2, args.value("ch2_on").toBool());
        if (args.contains("ripple_mv")) m_bridge->setPsuRippleMv(args.value("ripple_mv").toDouble());
        if (args.contains("fine_step") && args.value("fine_step").toBool() != m_bridge->psuFineStep()) m_bridge->togglePsuFineStep();
        if (args.contains("set_view") && args.value("set_view").toBool() != m_bridge->psuSetView()) m_bridge->activateControl("GPE_BTN_SETVIEW", 1);
        if (args.contains("lock") && args.value("lock").toBool() != m_bridge->psuLocked()) m_bridge->sustainControl("GPE_BTN_SETVIEW");
        const double il1 = std::clamp(args.contains("ilimit") ? args.value("ilimit").toDouble() : m_bridge->psuIlimit(), 0.01, 3.0);
        const double il2 = std::clamp(args.contains("ch2_ilimit") ? args.value("ch2_ilimit").toDouble() : m_bridge->psuCh2Ilimit(), 0.01, 3.0);
        m_bridge->setPsuFull(
            args.contains("on") ? args.value("on").toBool() : m_bridge->psuOn(),
            mode,
            std::clamp(args.contains("voltage") ? args.value("voltage").toDouble() : m_bridge->psuVoltage(), 0.0, 32.0),
            il1,
            std::clamp(args.contains("ch2_voltage") ? args.value("ch2_voltage").toDouble() : m_bridge->psuCh2Voltage(), 0.0, 32.0),
            il2);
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
            else if (ctl == "invert1") m_bridge->activateControl("GDS_SK_INVERT", 1);
            else if (ctl == "invert2") m_bridge->toggleScopeInvert2();
            else if (ctl == "power") m_bridge->activateControl("GDS_BTN_POWER", 1);
            else if (ctl == "utility") m_bridge->activateControl("GDS_BTN_UTILITY", 1);
            else if (ctl == "display") m_bridge->activateControl("GDS_BTN_DISPLAY", 1);
            else if (ctl == "save_recall") m_bridge->activateControl("GDS_BTN_SAVE_RECALL", 1);
            else if (ctl == "zoom") m_bridge->activateControl("GDS_BTN_ZOOM", 1);
            else if (ctl == "play_pause") m_bridge->activateControl("GDS_BTN_PLAY_PAUSE", 1);
            else if (ctl == "ref") m_bridge->activateControl("GDS_BTN_REF", 1);
            else if (ctl == "bus") m_bridge->activateControl("GDS_BTN_BUS", 1);
            else if (ctl == "app") m_bridge->activateControl("GDS_BTN_APP", 1);
            else if (ctl == "help") m_bridge->activateControl("GDS_BTN_HELP", 1);
            else if (ctl == "hardcopy") m_bridge->activateControl("GDS_BTN_HARDCOPY", 1);
            else if (ctl == "trig_menu" || ctl == "trig_slope") m_bridge->activateControl("GDS_BTN_TRIG_SLOPE", 1);
            else if (ctl == "trig_50") m_bridge->activateControl("GDS_BTN_TRIG_50", 1);
            else if (ctl == "trig_force") m_bridge->activateControl("GDS_BTN_TRIG_FORCE", 1);
            else if (ctl == "math") m_bridge->activateControl("GDS_BTN_MATH", 1);
            else if (ctl == "acquire") m_bridge->activateControl("GDS_BTN_ACQUIRE", 1);
            else if (ctl == "cursor") m_bridge->activateControl("GDS_BTN_CURSOR", 1);
            else if (ctl == "select") m_bridge->activateControl("GDS_BTN_SELECT", 1);
            else if (ctl == "menu_off") m_bridge->activateControl("GDS_BTN_MENU_OFF", 1);
            else if (ctl == "probe_comp") m_bridge->activateControl("GDS_TERM_PROBE_COMP", 1);
            else if (ctl == "ext_trig") m_bridge->activateControl("GDS_JACK_EXT_TRIG", 1);
            else if (ctl == "f1") m_bridge->activateControl("GDS_SK_F1", 1);
            else if (ctl == "f2") m_bridge->activateControl("GDS_SK_F2", 1);
            else if (ctl == "f3") m_bridge->activateControl("GDS_SK_F3", 1);
            else if (ctl == "f4") m_bridge->activateControl("GDS_SK_F4", 1);
            else if (ctl == "f5") m_bridge->activateControl("GDS_SK_F5", 1);
            else if (ctl == "f6") m_bridge->activateControl("GDS_SK_F6", 1);
            else if (ctl == "f7") m_bridge->activateControl("GDS_SK_F7", 1);
            else if (ctl == "side1") m_bridge->activateControl("GDS_SIDE_1", 1);
            else if (ctl == "side2") m_bridge->activateControl("GDS_SIDE_2", 1);
            else if (ctl == "side3") m_bridge->activateControl("GDS_SIDE_3", 1);
            else if (ctl == "side4") m_bridge->activateControl("GDS_SIDE_4", 1);
            else if (ctl == "side5") m_bridge->activateControl("GDS_SIDE_5", 1);
            else if (ctl.startsWith("gds_")) m_bridge->activateControl(ctl.toUpper(), 1);
            else return finish(QJsonObject{{"error", "Control desconocido GDS: " + ctl}}, false);
        } else if (dev == "gdm" || dev == "gdm8341" || dev == "dmm") {
            // A button is not a measurement mode. In particular, setting
            // mode="SHIFT" would silently reset the meter to a fictitious mode.
            static const QStringList keys={"shift","hold","rel","mxmn","2nd","auto",
                                           "range_up","range_dn","left","right",
                                           "dcv","acv","ohm","diode","freq",
                                           "power","menu","trig"};
            static const QStringList direct={"dci","aci","cont","cap","period","dbm","dcacv","dcaci"};
            if (keys.contains(ctl)) m_bridge->activateControl("GDM_BTN_" + ctl.toUpper(),1);
            else if (direct.contains(ctl)) m_bridge->setDmmMode(ctl.toUpper());
            else if (ctl == "math") { m_bridge->activateControl("GDM_BTN_SHIFT", 1); m_bridge->activateControl("GDM_BTN_MXMN", 1); }
            else if (ctl == "comp") { m_bridge->activateControl("GDM_BTN_SHIFT", 1); m_bridge->activateControl("GDM_BTN_HOLD", 1); }
            else if (ctl == "db") { m_bridge->activateControl("GDM_BTN_SHIFT", 1); m_bridge->activateControl("GDM_BTN_OHM", 1); }
            else if (ctl == "rate") { m_bridge->activateControl("GDM_BTN_RIGHT", 1); }
            else if (ctl == "jack_v") m_bridge->activateControl("GDM_JACK_V", 1);
            else if (ctl == "jack_ma") m_bridge->activateControl("GDM_JACK_MA", 1);
            else if (ctl == "jack_12a") m_bridge->activateControl("GDM_JACK_12A", 1);
            else if (ctl == "jack_com") m_bridge->activateControl("GDM_JACK_COM", 1);
            else if (ctl.startsWith("gdm_")) m_bridge->activateControl(ctl.toUpper(), 1);
            else return finish(QJsonObject{{"error", "Control desconocido GDM: " + ctl}}, false);
        } else if (dev == "hantek" || dev == "hdg3000b" || dev == "gen") {
            if (ctl == "output1") m_bridge->activateControl("HAN_BTN_OUT1", 1);
            else if (ctl == "output2") m_bridge->activateControl("HAN_BTN_OUT2", 1);
            else if (ctl == "channel") m_bridge->activateControl("HAN_BTN_CHANNEL", 1);
            else if (ctl == "wave_next" || ctl == "wave") m_bridge->activateControl("HAN_BTN_WAVE", 1);
            else if (ctl == "power") m_bridge->activateControl("HAN_BTN_PWR", 1);
            else if (ctl == "mod") m_bridge->activateControl("HAN_BTN_MOD", 1);
            else if (ctl == "sweep") m_bridge->activateControl("HAN_BTN_SWEEP", 1);
            else if (ctl == "burst") m_bridge->activateControl("HAN_BTN_BURST", 1);
            else if (ctl == "trigger") m_bridge->activateControl("HAN_BTN_TRIGGER", 1);
            else if (ctl == "utility") m_bridge->activateControl("HAN_BTN_UTILITY", 1);
            else if (ctl == "setting" || ctl == "load") m_bridge->activateControl("HAN_BTN_LOAD", 1);
            else if (ctl == "default") m_bridge->activateControl("HAN_BTN_DEFAULT", 1);
            else if (ctl == "help") m_bridge->activateControl("HAN_BTN_HELP", 1);
            else if (ctl == "counter") m_bridge->toggleHanCounter();
            else if (ctl == "sync") m_bridge->setHanSyncOut(!m_bridge->hanSyncOut());
            else if (ctl == "copy_ch") m_bridge->copyHanChannel();
            else if (ctl == "left") m_bridge->activateControl("HAN_BTN_LEFT", 1);
            else if (ctl == "right") m_bridge->activateControl("HAN_BTN_RIGHT", 1);
            else if (ctl == "sk_back") m_bridge->activateControl("HAN_SK_BACK", 1);
            else if (ctl == "sk_freq") m_bridge->activateControl("HAN_SK_FREQ", 1);
            else if (ctl == "sk_amp") m_bridge->activateControl("HAN_SK_AMP", 1);
            else if (ctl == "sk_offset") m_bridge->activateControl("HAN_SK_OFFSET", 1);
            else if (ctl == "sk_phase") m_bridge->activateControl("HAN_SK_PHASE", 1);
            else if (ctl == "sk_wave") m_bridge->activateControl("HAN_SK_WAVE", 1);
            else if (ctl.startsWith("han_")) m_bridge->activateControl(ctl.toUpper(), 1);
            else return finish(QJsonObject{{"error", "Control desconocido Hantek: " + ctl}}, false);
        } else if (dev == "psu" || dev == "gpe2323") {
            if (ctl == "output") m_bridge->activateControl("GPE_BTN_OUTPUT", 1);
            else if (ctl == "power") m_bridge->activateControl("GPE_BTN_POWER", 1);
            else if (ctl == "setview") m_bridge->activateControl("GPE_BTN_SETVIEW", 1);
            else if (ctl == "lock") m_bridge->sustainControl("GPE_BTN_SETVIEW");
            else if (ctl == "fine") m_bridge->togglePsuFineStep();
            else if (ctl == "indep") m_bridge->setPsuFull(false, 0, m_bridge->psuVoltage(), m_bridge->psuIlimit(), m_bridge->psuCh2Voltage(), m_bridge->psuCh2Ilimit());
            else if (ctl == "series") m_bridge->setPsuFull(false, 1, m_bridge->psuVoltage(), m_bridge->psuIlimit(), m_bridge->psuCh2Voltage(), m_bridge->psuCh2Ilimit());
            else if (ctl == "parallel") m_bridge->setPsuFull(false, 2, m_bridge->psuVoltage(), m_bridge->psuIlimit(), m_bridge->psuCh2Voltage(), m_bridge->psuCh2Ilimit());
            else if (ctl.startsWith("gpe_")) m_bridge->activateControl(ctl.toUpper(), 1);
            else return finish(QJsonObject{{"error", "Control desconocido GPE: " + ctl}}, false);
        } else if (dev == "vna" || dev == "nanovna" || dev == "nanovna_h4") {
            if (ctl == "left" || ctl == "push" || ctl == "right" || ctl == "power")
                m_bridge->activateControl("VNA_BTN_" + ctl.toUpper(), 1);
            else if (ctl == "ch0" || ctl == "jack_ch0") m_bridge->activateControl("VNA_JACK_CH0", 1);
            else if (ctl == "ch1" || ctl == "jack_ch1") m_bridge->activateControl("VNA_JACK_CH1", 1);
            else return finish(QJsonObject{{"error", "Control desconocido NanoVNA: " + ctl}}, false);
        } else if (dev == "sa" || dev == "tinysa" || dev == "tinysa_ultra") {
            if (ctl == "left" || ctl == "push" || ctl == "right" || ctl == "power")
                m_bridge->activateControl("SA_BTN_" + ctl.toUpper(), 1);
            else if (ctl == "rf" || ctl == "jack_rf") m_bridge->activateControl("SA_JACK_RF", 1);
            else if (ctl == "cal" || ctl == "jack_cal") m_bridge->activateControl("SA_JACK_CAL", 1);
            else return finish(QJsonObject{{"error", "Control desconocido tinySA: " + ctl}}, false);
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
            if (ctl!="freq" && ctl!="vpp" && ctl!="offset")
                return finish(QJsonObject{{"error", "Perilla desconocida Hantek: " + ctl}}, false);
            if (!m_bridge->setGenParams(m_bridge->genOn(),
                ctl == "freq" ? val : m_bridge->genFreq(),
                ctl == "vpp" ? val : m_bridge->genVpp(),
                ctl == "offset" ? val : m_bridge->genOffset(),
                m_bridge->genLoad50()))
                return finish(QJsonObject{{"error", m_bridge->statusNotice()}}, false);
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
        if (inst == "scope" || inst == "gds" || inst == "gds1202b") img = m_bridge->currentScopeImage();
        else if (inst == "dmm" || inst == "gdm" || inst == "gdm8341") img = paintDmmScreen(m_bridge->state(), m_bridge->output(), m_bridge);
        else if (inst == "hantek" || inst == "hdg3000b" || inst == "gen") img = paintHantekScreen(m_bridge->state(), m_bridge->output(), m_bridge->hanSelectedParam(), m_bridge);
        else if (inst == "psu" || inst == "gpe" || inst == "gpe2323") img = paintPsuScreen(m_bridge->state(), m_bridge->output(), m_bridge);
        else if (inst == "vna" || inst == "nanovna" || inst == "nanovna_h4") img = m_bridge->currentVnaImage();
        else if (inst == "sa" || inst == "tinysa" || inst == "tinysa_ultra") img = m_bridge->currentSaImage();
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
    if (name == "scope_save_reference") {
        const int slot = args.contains("slot") ? args.value("slot").toInt(1) : 1;
        const int ch = args.contains("channel") ? args.value("channel").toInt(0) : 0;
        const QString lbl = args.value("label").toString();
        const QVariantMap r = m_bridge->saveScopeReference(slot, ch, lbl);
        return finish(QJsonObject::fromVariantMap(r), r.value("ok").toBool());
    }
    if (name == "scope_compare_reference") {
        const int slot = args.contains("slot") ? args.value("slot").toInt(1) : 1;
        const int ch = args.contains("channel") ? args.value("channel").toInt(0) : 0;
        const QString act = args.value("action").toString("compare");
        if (act == "clear") {
            m_bridge->clearScopeReference(args.contains("slot") ? slot : 0);
            return finish(QJsonObject{{"ok", true}, {"cleared", args.contains("slot") ? slot : 0}}, true);
        }
        if (act == "show" || act == "hide") {
            const bool ok = m_bridge->setScopeReferenceVisible(slot, act == "show");
            return finish(QJsonObject{{"ok", ok}, {"slot", slot}, {"visible", act == "show"}}, ok);
        }
        const QVariantMap r = m_bridge->compareScopeReference(slot, ch);
        return finish(QJsonObject::fromVariantMap(r), r.value("ok").toBool());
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

    // --- Fases 5-8: Fallos, 10 Prácticas TEC EL-2110, LM3914, KiCad/SVG y Arduino Uno ---
    if (name == "repair_component") {
        bool r = m_bridge->repairComponentById(args.value("id").toString());
        QJsonObject out = buildStateSnapshot();
        out["repaired"] = r;
        return finish(out, r);
    }
    if (name == "repair_all_faults") {
        const bool wasOpen = m_bridge->fuseOpen();
        const bool blocked = wasOpen && !m_bridge->canReplaceFuse();
        const int n = m_bridge->repairAllFaultsNow();
        QJsonObject out = buildStateSnapshot();
        out["repaired_count"] = n;
        out["dmm_fuse_replaced"] = wasOpen && !m_bridge->fuseOpen();
        out["dmm_fuse_blocked"] = blocked;
        return finish(out);
    }
    if (name == "set_light_lux") {
        m_bridge->setLightLux(args.value("lux").toDouble(500.0));
        return finish(buildStateSnapshot());
    }
    if (name == "set_sensor_temp") {
        m_bridge->setSensorC(args.value("celsius").toDouble(25.0));
        return finish(buildStateSnapshot());
    }
    if (name == "list_tec_labs") {
        QJsonDocument doc = QJsonDocument::fromJson(QByteArray::fromStdString(lab::electronics::tecLabsCatalogToJson()));
        return finish(doc.object());
    }
    if (name == "load_tec_lab") {
        QString lid = args.value("lab_id").toString();
        bool loaded = m_bridge->loadTecLab(lid);
        QJsonObject out = buildStateSnapshot();
        out["loaded_lab_id"] = lid;
        out["evaluation"] = QJsonObject::fromVariantMap(m_bridge->tecLabEvaluation());
        return finish(out, loaded);
    }
    if (name == "evaluate_tec_lab") {
        QVariantMap ev = m_bridge->evaluateCurrentTecLab();
        return finish(QJsonObject::fromVariantMap(ev), ev.value("passed").toBool());
    }
    if (name == "lm3914_evaluate") {
        QVariantMap res = m_bridge->lm3914Evaluate(
            args.value("input_v").toDouble(5.0),
            args.value("supply_v").toDouble(12.0),
            args.value("display_mode").toString("bar"),
            args.value("scale_mode").toString("project_10v"),
            args.value("r1").toDouble(1210.0),
            args.value("r2").toDouble(8200.0));
        return finish(QJsonObject::fromVariantMap(res), res.value("ok").toBool());
    }
    if (name == "export_kicad_schematic") {
        QString p = args.value("path").toString();
        bool s = args.contains("footprints") && args.value("footprints").isObject()
            ? m_bridge->exportKiCadSchematicWithFootprints(p, args.value("footprints").toObject().toVariantMap())
            : m_bridge->exportKiCadSchematic(p);
        return finish(QJsonObject{{"exported_kicad_sch", p}, {"saved", s}, {"bytes", QFileInfo(p).size()}}, s);
    }
    if (name == "list_kicad_footprints") {
        return finish(QJsonObject::fromVariantMap(m_bridge->supportedKiCadFootprintsMap()), true);
    }
    if (name == "set_kicad_footprint") {
        const QString cid = args.value("comp_id").toString();
        const QString fp = args.value("footprint").toString();
        const bool okFp = m_bridge->setInstanceFootprint(cid, fp);
        return finish(QJsonObject{
            {"comp_id", cid},
            {"footprint", fp},
            {"updated", okFp},
            {"instance_footprints", QJsonObject::fromVariantMap(m_bridge->instanceFootprints())}
        }, okFp);
    }
    if (name == "export_kicad_pcb") {
        QString p = args.value("path").toString();
        QVariantMap fps = args.value("footprints").isObject()
            ? args.value("footprints").toObject().toVariantMap()
            : QVariantMap{};
        const int layers = args.value("layers").toInt(2) >= 4 ? 4 : 2;
        bool s = m_bridge->exportKiCadPcb(p, fps, layers);
        return finish(QJsonObject{{"exported_kicad_pcb", p}, {"layers", layers}, {"saved", s}, {"bytes", QFileInfo(p).size()}}, s);
    }
    if (name == "export_schematic_svg") {
        QString p = args.value("path").toString();
        bool s = m_bridge->exportSchematicSvgFile(p);
        return finish(QJsonObject{{"exported_svg", p}, {"saved", s}, {"bytes", QFileInfo(p).size()}}, s);
    }
    if (name == "get_schematic_summary") {
        return finish(QJsonObject::fromVariantMap(m_bridge->schematicSummaryMap()));
    }
    if (name == "arduino_get_state") {
        return finish(QJsonObject::fromVariantMap(m_bridge->arduinoStateMap()));
    }
    if (name == "arduino_select_sketch") {
        bool s = m_bridge->arduinoSelectSketch(args.value("sketch_id").toString());
        return finish(QJsonObject::fromVariantMap(m_bridge->arduinoStateMap()), s);
    }
    if (name == "arduino_load_sketch") {
        QVariantMap r = m_bridge->arduinoLoadSketch(args.value("code").toString());
        return finish(QJsonObject::fromVariantMap(r), r.value("ok").toBool());
    }
    if (name == "arduino_load_hex") {
        QVariantMap r = m_bridge->arduinoLoadHex(args.value("hex").toString());
        return finish(QJsonObject::fromVariantMap(r), r.value("ok").toBool());
    }
    if (name == "arduino_step") {
        m_bridge->arduinoStep(args.value("dt_sec").toDouble(0.1));
        return finish(QJsonObject::fromVariantMap(m_bridge->arduinoStateMap()));
    }
    if (name == "arduino_set_sensors") {
        const auto cur = m_bridge->arduino().sensors();
        m_bridge->arduinoSetSensors(
            args.contains("distance_cm") ? args.value("distance_cm").toDouble() : cur.distanceCm,
            args.contains("ambient_temp_c") ? args.value("ambient_temp_c").toDouble() : cur.ambientTempC,
            args.contains("light_lux") ? args.value("light_lux").toDouble() : cur.lightLux,
            args.contains("pot_a0_volts") ? args.value("pot_a0_volts").toDouble() : cur.potA0Volts);
        return finish(QJsonObject::fromVariantMap(m_bridge->arduinoStateMap()));
    }
    if (name == "arduino_set_coupled") {
        m_bridge->setArduinoCoupled(args.value("coupled").toBool(false));
        return finish(QJsonObject::fromVariantMap(m_bridge->arduinoStateMap()));
    }
    if (name == "arduino_configure_io") {
        if (args.contains("aref_volts") || args.contains("lcd_i2c_addr")) {
            m_bridge->arduinoConfigureHardware(
                args.value("aref_volts").toDouble(m_bridge->arduino().avr().arefVolts()),
                args.value("lcd_i2c_addr").toInt(static_cast<int>(m_bridge->arduino().avr().lcdI2cAddress())));
        }
        if (args.contains("uart_rx")) {
            m_bridge->arduinoSendUartRx(args.value("uart_rx").toString());
        }
        return finish(QJsonObject::fromVariantMap(m_bridge->arduinoStateMap()));
    }
    if (name == "gds_firmware_status") {
        return finish(m_bridge->firmwareClient() ? m_bridge->firmwareClient()->statusJson()
                                                 : QJsonObject{{"connected", false}, {"state", "unavailable"}});
    }
    if (name == "gds_firmware_start") {
        const QString mode = args.value("mode").toString("live").toLower();
        const int port = args.value("port").toInt(18430);
        bool started = false;
        if (mode == "bridge") {
            const QString host = args.value("host").toString("127.0.0.1");
            started = m_bridge->connectFirmwareBridge(host, port);
        } else {
            started = m_bridge->startFirmwareVm(port);
        }
        QJsonObject out = m_bridge->firmwareClient() ? m_bridge->firmwareClient()->statusJson() : QJsonObject{};
        out["started"] = started;
        return finish(out, started);
    }
    if (name == "gds_firmware_stop") {
        const bool stopRem = args.contains("stop_remote") ? args.value("stop_remote").toBool() : true;
        m_bridge->stopFirmwareVm(stopRem);
        QJsonObject out = m_bridge->firmwareClient() ? m_bridge->firmwareClient()->statusJson() : QJsonObject{};
        out["stopped"] = true;
        return finish(out);
    }
    if (name == "gds_firmware_button") {
        const QString ctl = args.value("control").toString();
        const bool sent = m_bridge->sendFirmwareButton(ctl);
        return finish(QJsonObject{{"sent", sent}, {"control", ctl},
                                  {"status", m_bridge->firmwareClient() ? m_bridge->firmwareClient()->statusJson() : QJsonObject{}}}, sent);
    }
    if (name == "gds_firmware_knob") {
        const QString ctl = args.value("control").toString();
        const bool push = args.value("push").toBool(false);
        const int delta = args.value("delta").toInt(1);
        const bool sent = push ? m_bridge->sendFirmwareKnobPush(ctl) : m_bridge->sendFirmwareKnob(ctl, delta);
        return finish(QJsonObject{{"sent", sent}, {"control", ctl}, {"delta", delta}, {"push", push},
                                  {"status", m_bridge->firmwareClient() ? m_bridge->firmwareClient()->statusJson() : QJsonObject{}}}, sent);
    }
    if (name == "gds_scpi") {
        const QString cmd = args.value("command").toString();
        const QVariantMap res = m_bridge->executeNativeScpi(cmd);
        return finish(QJsonObject::fromVariantMap(res), res.value("ok").toBool());
    }
    if (name == "gds_firmware_scpi") {
        const QString cmd = args.value("command").toString();
        const QVariantMap res = m_bridge->executeFirmwareScpi(cmd);
        return finish(QJsonObject::fromVariantMap(res), res.value("ok").toBool());
    }
    if (name == "vna_firmware_status") {
        return finish(QJsonObject::fromVariantMap(m_bridge->vnaFirmwareStatusMap()));
    }
    if (name == "vna_firmware_control") {
        const QString action = args.value("action").toString().trimmed().toLower();
        if (action == "start") {
            const int port = args.value("port").toInt(18431);
            const bool ok = m_bridge->startVnaFirmwareVm(port);
            QJsonObject out = QJsonObject::fromVariantMap(m_bridge->vnaFirmwareStatusMap());
            out["started"] = ok;
            return finish(out, ok);
        }
        if (action == "stop") {
            m_bridge->stopVnaFirmwareVm(true);
            QJsonObject out = QJsonObject::fromVariantMap(m_bridge->vnaFirmwareStatusMap());
            out["stopped"] = true;
            return finish(out);
        }
        if (action == "dut") {
            const QString spec = args.value("spec").toString();
            const bool ok = m_bridge->sendVnaDut(spec);
            return finish(QJsonObject{{"ok", ok}, {"dut", spec},
                {"status", QJsonObject::fromVariantMap(m_bridge->vnaFirmwareStatusMap())}}, ok);
        }
        if (action == "bind_bench") {
            const QString spec = m_bridge->bindVnaDutFromBench();
            return finish(QJsonObject{{"ok", true}, {"dut", spec},
                {"status", QJsonObject::fromVariantMap(m_bridge->vnaFirmwareStatusMap())}});
        }
        if (action == "press") {
            const QString ctl = args.value("control").toString("PUSH");
            const bool ok = m_bridge->sendVnaPress(ctl);
            return finish(QJsonObject{{"ok", ok}, {"control", ctl}}, ok);
        }
        if (action == "touch") {
            const QVariantMap res = m_bridge->firmwareVmTouch(
                QStringLiteral("nanovna_h4"), args.value("x").toInt(0), args.value("y").toInt(0));
            return finish(QJsonObject::fromVariantMap(res), res.value("ok").toBool());
        }
        if (action == "shell") {
            const QString cmd = args.value("command").toString();
            const int tmo = args.value("timeout_ms").toInt(8000);
            const QVariantMap res = m_bridge->executeVnaShell(cmd, tmo);
            return finish(QJsonObject::fromVariantMap(res), res.value("ok").toBool());
        }
        return finish(QJsonObject{{"error", "Accion NanoVNA no soportada: " + action}}, false);
    }
    if (name == "gds_menu_state") {
        return finish(QJsonObject::fromVariantMap(m_bridge->gdsMenuStateMap()));
    }
    if (name == "gds_parity_run") {
        QJsonArray cmds = args.value("commands").toArray();
        if (cmds.isEmpty()) {
            cmds = QJsonArray{"*IDN?", ":CHAN1:SCAL?", ":TIM:SCAL?", ":TRIG:MOD?", ":ACQ:MOD?"};
        }
        const bool fwReady = m_bridge->firmwareConnected() && m_bridge->firmwareClient() && m_bridge->firmwareClient()->isVmReady();
        QJsonArray comparisons;
        int matched = 0, mismatched = 0;
        for (const auto& cv : cmds) {
            const QString c = cv.toString();
            const QVariantMap nat = m_bridge->executeNativeScpi(c);
            QJsonObject row{{"command", c}, {"native_ok", nat.value("ok").toBool()}, {"native_reply", nat.value("reply").toString()}};
            if (fwReady) {
                const QVariantMap fw = m_bridge->executeFirmwareScpi(c);
                const bool eq = nat.value("ok").toBool() && fw.value("ok").toBool() &&
                                (nat.value("reply").toString().trimmed() == fw.value("reply").toString().trimmed());
                row["firmware_ok"] = fw.value("ok").toBool();
                row["firmware_reply"] = fw.value("reply").toString();
                row["matched"] = eq;
                if (eq) ++matched; else ++mismatched;
            }
            comparisons.append(row);
        }
        QJsonObject out{
            {"firmware_connected", fwReady},
            {"commands_checked", comparisons.size()},
            {"matched", matched},
            {"mismatched", mismatched},
            {"comparisons", comparisons},
            {"native_menu_state", QJsonObject::fromVariantMap(m_bridge->gdsMenuStateMap())}
        };
        bool atlasOk = true;
        if (args.value("verify_atlas_edges").toBool(false)) {
            const QVariantMap aw = m_bridge->verifyGdsAtlasEdges();
            out["atlas_walk"] = QJsonObject::fromVariantMap(aw);
            atlasOk = aw.value("all_matched").toBool();
        }
        return finish(out, (!fwReady || mismatched == 0) && atlasOk);
    }
    if (name == "ai_cancel_prompt") {
        cancelAiPrompt();
        return finish(QJsonObject{{"cancel_requested", true}});
    }

    // --- Suite TEC 9 Áreas (18 herramientas nuevas) ---
    if (name == "tec_list_areas") {
        m_bridge->ensureCurriculumIndexLoaded();
        QJsonObject out;
        out["areas"] = QJsonArray::fromVariantList(m_bridge->tecAreasModel());
        out["drive_summary"] = QJsonObject::fromVariantMap(m_bridge->tecDriveSummary());
        return finish(out);
    }
    if (name == "tec_list_practices") {
        const QString area = args.value("area_code").toString();
        const QString course = args.value("course_code").toString();
        const std::string af = (area.isEmpty() || area == "ALL") ? std::string{} : area.toStdString();
        QJsonDocument doc = QJsonDocument::fromJson(QByteArray::fromStdString(lab::curriculum::tecCurriculumToJson(af)));
        QJsonObject out = doc.object();
        if (!course.isEmpty() && course != "ALL") {
            m_bridge->selectTecCourse(course);
            QJsonArray filtered;
            for (const auto& v : out.value("experiments").toArray()) {
                const auto o = v.toObject();
                if (o.value("courseCode").toString().compare(course, Qt::CaseInsensitive) == 0 ||
                    o.value("courseName").toString().contains(course, Qt::CaseInsensitive)) {
                    filtered.append(o);
                }
            }
            out["experiments"] = filtered;
            out["count"] = filtered.size();
        }
        return finish(out);
    }
    if (name == "tec_list_resources") {
        if (args.value("rescan").toBool(false)) m_bridge->rescanTecDrive();
        const QVariantMap m = m_bridge->queryTecResourcesMap(
            args.value("area_code").toString("ALL"),
            args.value("ext").toString(),
            args.value("query").toString(),
            args.value("max_results").toInt(150),
            args.value("course_code").toString());
        return finish(QJsonObject::fromVariantMap(m));
    }
    if (name == "tec_software_compat") {
        return finish(QJsonObject{{"software", QJsonArray::fromVariantList(m_bridge->softwareCompatModel())}});
    }
    if (name == "tec_import_file") {
        const QVariantMap r = m_bridge->importTecFile(args.value("path").toString());
        return finish(QJsonObject::fromVariantMap(r), r.value("ok").toBool());
    }
    if (name == "run_ac_bode_sweep") {
        const QVariantMap r = m_bridge->runBenchAcSweep(
            args.value("f_start_hz").toDouble(10.0),
            args.value("f_stop_hz").toDouble(1e6),
            args.value("points_per_decade").toInt(20),
            args.value("use_ngspice").toBool(false));
        if (args.contains("show_on_scope")) {
            m_bridge->setScopeBodeOverlay(args.value("show_on_scope").toBool());
        }
        return finish(QJsonObject::fromVariantMap(r), r.value("ok").toBool());
    }
    if (name == "control_analyze") {
        const QString plantOrNum = args.contains("plant") ? args.value("plant").toString()
                                                          : args.value("num").toString("mass_spring_damper");
        const QVariantMap r = m_bridge->runControlAnalysis(
            plantOrNum,
            args.value("den").toString(),
            args.value("mode").toString("step"),
            args.value("kp").toDouble(0.0),
            args.value("ki").toDouble(0.0),
            args.value("kd").toDouble(0.0),
            args.value("t_end").toDouble(10.0),
            args.value("ts").toDouble(0.0));
        return finish(QJsonObject::fromVariantMap(r), r.value("ok").toBool());
    }
    if (name == "control_simulate_slx") {
        const QVariantMap r = m_bridge->runSlxSimulation(
            args.value("path").toString(),
            args.value("workspace").toObject().toVariantMap());
        return finish(QJsonObject::fromVariantMap(r), r.value("ok").toBool());
    }
    if (name == "matlab_run_script") {
        const QVariantMap r = m_bridge->runMatlabScript(
            args.value("code_or_path").toString(),
            args.value("enable_sympy").toBool(false));
        return finish(QJsonObject::fromVariantMap(r), r.value("ok").toBool());
    }
    if (name == "dsp_analyze_signals") {
        const QVariantMap r = m_bridge->runSignalsAnalysis(
            args.value("mode").toString("fft"),
            args.value("p1").toDouble(0.0),
            args.value("p2").toDouble(0.0),
            args.value("p3").toDouble(0.0));
        return finish(QJsonObject::fromVariantMap(r), r.value("ok").toBool());
    }
    if (name == "em_analyze_line_smith") {
        const QString mode = args.value("mode").toString("line").toLower();
        const QVariantMap r = (mode == "plane_wave")
            ? m_bridge->runPlaneWaveAnalysis(
                args.value("freq_hz").toDouble(1e9),
                args.value("er1").toDouble(1.0),
                args.value("er2").toDouble(4.0),
                args.value("sigma2").toDouble(0.0),
                args.value("incidence_deg").toDouble(30.0))
            : m_bridge->runEmSmithAnalysis(
                args.value("z0").toDouble(50.0),
                args.value("r_load").toDouble(100.0),
                args.value("x_load").toDouble(50.0),
                args.value("length_m").toDouble(0.25),
                args.value("freq_hz").toDouble(300e6),
                args.value("vf").toDouble(1.0),
                args.value("alpha_np_m").toDouble(0.0),
                args.value("solve_stub").toBool(true));
        return finish(QJsonObject::fromVariantMap(r), r.value("ok").toBool());
    }
    if (name == "inspect_ggb_file") {
        const QVariantMap r = m_bridge->inspectGgbFile(args.value("path").toString());
        return finish(QJsonObject::fromVariantMap(r), r.value("ok").toBool());
    }
    if (name == "verilog_simulate") {
        const QVariantMap r = m_bridge->verilogSimulate(args.value("source").toString("suma"));
        return finish(QJsonObject::fromVariantMap(r), r.value("ok").toBool());
    }
    if (name == "vcd_inspect") {
        const QVariantMap r = m_bridge->vcdInspectFile(args.value("path").toString());
        return finish(QJsonObject::fromVariantMap(r), r.value("ok").toBool());
    }
    if (name == "riscv_load_and_run") {
        const QString act = args.value("action").toString("run").toLower();
        QVariantMap r;
        if (args.contains("program") && !args.value("program").toString().isEmpty()) {
            r = m_bridge->riscvLoadProgram(args.value("program").toString());
        }
        if (args.contains("breakpoints") && args.value("breakpoints").isArray()) {
            m_bridge->riscvClearBreakpoints();
            for (const auto& bv : args.value("breakpoints").toArray()) {
                r = m_bridge->riscvAddBreakpoint(bv.isString() ? bv.toString() : QString::number(bv.toInteger()));
            }
        }
        if (act == "step") r = m_bridge->riscvStep();
        else if (act == "reset") r = m_bridge->riscvReset();
        else if (act == "clear_breakpoints") r = m_bridge->riscvClearBreakpoints();
        else if (act == "remove_breakpoint") r = m_bridge->riscvRemoveBreakpoint(static_cast<quint32>(args.value("pc").toInteger()));
        else if (act == "set_breakpoint") r = m_bridge->riscvAddBreakpoint(args.value("target").toString());
        else if (act == "run") r = m_bridge->riscvRun(args.value("max_steps").toInt(50000));
        return finish(QJsonObject::fromVariantMap(r), r.value("ok").toBool());
    }
    if (name == "pv_sweep_curve") {
        const QVariantMap r = m_bridge->runPvSweep(
            args.value("irradiance_wm2").toDouble(1000.0),
            args.value("temp_c").toDouble(25.0));
        return finish(QJsonObject::fromVariantMap(r), r.value("ok").toBool());
    }
    if (name == "ads1115_ppg_simulate") {
        const QVariantMap r = m_bridge->runAds1115Ppg(
            args.value("target_bpm").toDouble(72.0),
            args.value("hum_60hz_v").toDouble(0.06),
            args.value("sps").toDouble(250.0));
        return finish(QJsonObject::fromVariantMap(r), r.value("ok").toBool());
    }
    if (name == "inspect_stl_file") {
        const QVariantMap r = m_bridge->inspectStlFile(args.value("path").toString());
        return finish(QJsonObject::fromVariantMap(r), r.value("ok").toBool());
    }
    if (name == "v3_inspect_project") {
        const QVariantMap r = m_bridge->inspectUniversalProject(args.value("path").toString());
        return finish(QJsonObject::fromVariantMap(r), r.value("ok").toBool());
    }
    if (name == "v3_roundtrip_project") {
        const QVariantMap r = m_bridge->roundTripUniversalProject(
            args.value("path").toString(),
            args.value("edit_element_id").toString(),
            args.value("edit_value").toDouble(0.0));
        return finish(QJsonObject::fromVariantMap(r), r.value("ok").toBool());
    }
    if (name == "v3_interoperability_matrix") {
        return finish(QJsonObject::fromVariantMap(m_bridge->interoperabilityMatrixMap()), true);
    }
    if (name == "v3_ggb_evaluate") {
        const QVariantMap r = m_bridge->evaluateGeoGebraDynamic(
            args.value("path").toString(),
            args.value("sliders").toObject().toVariantMap());
        return finish(QJsonObject::fromVariantMap(r), r.value("ok").toBool());
    }
    if (name == "v3_touchstone_analyze") {
        const QVariantMap r = m_bridge->analyzeTouchstoneFile(args.value("path").toString());
        return finish(QJsonObject::fromVariantMap(r), r.value("ok").toBool());
    }
    if (name == "v3_mat_inspect") {
        const auto p = std::filesystem::path(args.value("path").toString().toStdWString());
        const auto mf = lab::importers::readMatV5File(p);
        const QJsonObject obj = QJsonDocument::fromJson(QByteArray::fromStdString(lab::importers::matV5ToJson(mf))).object();
        return finish(obj, mf.ok);
    }
    if (name == "v3_eda_inspect") {
        const auto p = std::filesystem::path(args.value("path").toString().toStdWString());
        const auto rep = lab::importers::inspectEdaOrMeshFile(p);
        const QJsonObject obj = QJsonDocument::fromJson(QByteArray::fromStdString(lab::importers::edaInspectionToJson(rep))).object();
        return finish(obj, rep.ok);
    }
    if (name == "v4_catalog_query") {
        const QString qStr = args.value("query").toString().trimmed();
        const QString labId = args.value("lab_id").toString();
        const QString course = args.value("course_code").toString();
        const QString st = args.value("status").toString();
        const QVariantMap r = (qStr.isEmpty() && labId.isEmpty() && course.isEmpty() && st.isEmpty())
            ? m_bridge->v4CatalogSummary()
            : m_bridge->v4CatalogSearch(qStr, labId, course, st);
        return finish(QJsonObject::fromVariantMap(r), r.value("ok").toBool());
    }
    if (name == "v4_synthesize_passive") {
        const QVariantMap r = m_bridge->v4SynthesizePassive(
            args.value("kind").toString("R"),
            args.value("value").toDouble(1000.0),
            args.value("e_series").toString("E24"),
            args.value("tol_pct").toDouble(1.0),
            args.value("rated_power_w").toDouble(0.25),
            args.value("applied_voltage_v").toDouble(0.0));
        return finish(QJsonObject::fromVariantMap(r), r.value("ok").toBool());
    }
    if (name == "v4_plan809_traceability") {
        const auto plan = m_bridge->v4Plan809Traceability();
        return finish(QJsonObject::fromVariantMap(plan), plan.value("schema").toString() == "tec.plan809-traceability/4.0");
    }
    if (name == "v4_em2d_solve") {
        const QString mode = args.value("mode").toString();
        const bool electrostatic = mode == "parallel_plate" || mode == "coax";
        const QVariantMap r = m_bridge->v4SolveEm2d(
            mode, args.value("p1").toDouble(electrostatic ? 10.0 : 2.0),
            args.value("p2").toDouble(electrostatic ? 4.4 : 0.1),
            args.value("rho_c_m3").toDouble(0.0));
        return finish(QJsonObject::fromVariantMap(r), r.value("ok").toBool());
    }
    if (name == "v4_three_phase_analyze") {
        const QVariantMap r = m_bridge->v4SolveThreePhase(
            args.value("connection").toString(), args.value("v_line_rms_v").toDouble(),
            args.value("ra_ohm").toDouble(), args.value("xa_ohm").toDouble(),
            args.value("rb_ohm").toDouble(), args.value("xb_ohm").toDouble(),
            args.value("rc_ohm").toDouble(), args.value("xc_ohm").toDouble());
        return finish(QJsonObject::fromVariantMap(r), r.value("ok").toBool());
    }
    if (name == "v4_electromechanical_sim") {
        const QString k = args.value("kind").toString("dc_motor").toLower();
        QVariantMap r;
        if (k == "dc_motor") {
            r = m_bridge->v4SimulateMotor(args.value("v_in").toDouble(12.0),
                                          args.value("param").toDouble(0.05),
                                          args.value("locked_rotor").toBool(false));
        } else {
            r = m_bridge->v4SimulatePowerConverter(k, args.value("v_in").toDouble(24.0),
                                                   args.value("param").toDouble(0.5),
                                                   args.value("r_load").toDouble(10.0));
        }
        return finish(QJsonObject::fromVariantMap(r), r.value("ok").toBool());
    }
    if (name == "v4_fault_and_repair_tool") {
        const QString ic = args.value("expand_ic").toString();
        QVariant actions;
        if (args.contains("repair_actions")) {
            if (!ic.isEmpty() || !args.value("repair_actions").isArray())
                return finish({{"error", "repair_actions requiere una lista de herramientas para una avería"}}, false);
            QStringList tools;
            for (const auto& item : args.value("repair_actions").toArray()) {
                if (!item.isString() || item.toString().isEmpty() || item.toString().contains(','))
                    return finish({{"error", "Identificador de herramienta no válido"}}, false);
                tools << item.toString();
            }
            actions = tools;
        }
        const QVariantMap r = !ic.isEmpty()
            ? m_bridge->v4ExpandIcTransistors(ic)
            : m_bridge->v4SimulateFaultRepair(args.value("fault_id").toString("fault_cold_solder"), actions);
        return finish(QJsonObject::fromVariantMap(r), r.value("ok").toBool());
    }
    if (name == "v4_em3d_solve") {
        const QString mode = args.value("mode").toString("fdtd");
        const auto er = args.value("er");
        if (mode.toLower() == "fem_coax_p2" && args.contains("er") &&
            (!er.isDouble() || !std::isfinite(er.toDouble()) || er.toDouble() < 1.0))
            return finish(QJsonObject{{"ok", false}, {"error", "er debe ser un número finito mayor o igual que 1"}}, false);
        const QVariantMap r = m_bridge->v4SolveEm3d(
            mode, er.toDouble(1.0));
        return finish(QJsonObject::fromVariantMap(r), r.value("ok").toBool());
    }
    if (name == "v4_plc_run") {
        const QVariantMap r = m_bridge->v4RunPlc(
            args.value("program_or_scenario").toString("motor_starter"),
            args.value("num_scans").toInt(0),
            args.value("cycle_time_ms").toDouble(0.0));
        return finish(QJsonObject::fromVariantMap(r), r.value("ok").toBool());
    }
    if (name == "v4_vlsi_tcad_gdsii") {
        const QString m = args.value("mode").toString("tcad_wet").toLower();
        if (m != "tcad_wet" && m != "tcad_dry" && m != "gdsii")
            return finish({{"error", "Modo VLSI desconocido"}}, false);
        const QVariantMap r = (m == "gdsii")
            ? m_bridge->v4GenerateGdsii(args.value("cell_name").toString("CMOS_INV_X1"))
            : m_bridge->v4SimulateVlsiTcad(m != "tcad_dry",
                                           args.value("ox_temp_c").toDouble(1000.0),
                                           args.value("ox_time_min").toDouble(60.0),
                                           args.value("wavelength_nm").toDouble(193.0),
                                           args.value("na").toDouble(1.35));
        return finish(QJsonObject::fromVariantMap(r), r.value("ok").toBool());
    }
    if (name == "v4_rf_ic_sim") {
        const QVariantMap r = m_bridge->v4SimulateRfIc(
            args.value("kind").toString(), args.value("p1").toVariant(), args.value("p2").toVariant());
        return finish(QJsonObject::fromVariantMap(r), r.value("ok").toBool());
    }
    if (name == "v4_cad_parametric_step") {
        const QString mode = args.value("mode").toString("enclosure").toLower();
        const QString defaultMat = (mode == "heatsink") ? QStringLiteral("Aluminum_6061") : QStringLiteral("ABS");
        const QVariantMap r = m_bridge->v4GenerateParametricCad(
            mode,
            args.value("material").toString(defaultMat),
            args.value("width_mm").toDouble(100.0),
            args.value("depth_mm").toDouble(70.0),
            args.value("height_mm").toDouble(35.0),
            args.value("fin_count").toInt(10),
            args.value("power_w").toDouble(15.0));
        return finish(QJsonObject::fromVariantMap(r), r.value("ok").toBool());
    }
    if (name == "arm_cortex_m_run") {
        const QVariantMap r = m_bridge->armCortexMRunDemo(args.value("n_max").toInt(10));
        return finish(QJsonObject::fromVariantMap(r), r.value("ok").toBool());
    }
    if (name == "memory_hierarchy_sim") {
        const QVariantMap r = m_bridge->simulateMemoryHierarchyPreset(args.value("pattern").toString("sequential"));
        return finish(QJsonObject::fromVariantMap(r), r.value("ok").toBool());
    }
    if (name == "v4_sensor_sim") {
        const QVariantMap r = m_bridge->v4SimulateSensor(
            args.value("kind").toString("hx711"),
            args.value("p1").toDouble(100.0),
            args.value("p2").toDouble(25.0),
            args.value("payload").toString());
        return finish(QJsonObject::fromVariantMap(r), r.value("ok").toBool());
    }
    if (name == "v4_robot_6dof") {
        const QVariantMap r = m_bridge->v4SolveRobot6Dof(
            args.value("solve_ik").toBool(true),
            args.value("tx_mm").toDouble(260.0),
            args.value("ty_mm").toDouble(90.0),
            args.value("tz_mm").toDouble(240.0));
        return finish(QJsonObject::fromVariantMap(r), r.value("ok").toBool());
    }
    if (name == "v4_display_sim") {
        const QVariantMap r = m_bridge->v4SimulateDisplay(
            args.value("kind").toString("ws2812b"),
            args.value("p1").toDouble(0.0),
            args.value("p2").toDouble(0.0));
        return finish(QJsonObject::fromVariantMap(r), r.value("ok").toBool());
    }
    if (name == "v4_virtual_instrument") {
        const QVariantMap r = m_bridge->v4SimulateVirtualInstrument(
            args.value("kind").toString("nanovna"),
            args.value("p1").toDouble(1.0),
            args.value("p2").toDouble(50.0),
            args.value("p3").toDouble(0.0));
        return finish(QJsonObject::fromVariantMap(r), r.value("ok").toBool());
    }
    if (name == "v4_monte_carlo_tolerance") {
        const QVariantMap r = m_bridge->v4RunMonteCarloTolerance(
            args.value("topology").toString("divider"),
            args.value("nom1").toDouble(10000.0),
            args.value("tol_pct1").toDouble(5.0),
            args.value("nom2").toDouble(10000.0),
            args.value("tol_pct2").toDouble(5.0),
            args.value("trials").toInt(2000));
        return finish(QJsonObject::fromVariantMap(r), r.value("ok").toBool());
    }
    if (name == "v4_passive_scale_parasitics") {
        const QVariantMap r = m_bridge->v4AnalyzePassiveScale(
            args.value("kind").toString("capacitor"),
            args.value("value_si").toDouble(1e-6),
            args.value("freq_hz").toDouble(10000.0),
            args.value("current_a").toDouble(0.5),
            args.value("temp_c").toDouble(25.0));
        return finish(QJsonObject::fromVariantMap(r), r.value("ok").toBool());
    }
    if (name == "v4_subsystem_model") {
        const auto domain = args.value("domain").toString().toLower();
        const auto model = args.value("model").toString().toLower();
        const auto defaults = lab::physics::subsystemDefaults(domain.toStdString(), model.toStdString());
        if (domain == "electromagnetics" && model == "point_charges_coulomb") {
            for (const auto key : {"p1", "p2", "p3"}) {
                if (args.contains(key) && !args.value(key).isDouble())
                    return finish(QJsonObject{{"ok", false}, {"error", "Coulomb: parametro no numerico"}}, false);
            }
        }
        const QVariantMap r = m_bridge->v4SimulateSubsystem(
            domain, model, args.value("p1").toDouble(defaults.p1),
            args.value("p2").toDouble(defaults.p2), args.value("p3").toDouble(defaults.p3));
        return finish(QJsonObject::fromVariantMap(r), r.value("ok").toBool());
    }
    if (name == "v4_mcu_multiarch_run") {
        const QVariantMap r = m_bridge->v4RunMcuMultiArch(
            args.value("arch").toString(),
            args.value("param").toInt(10));
        return finish(QJsonObject::fromVariantMap(r), r.value("ok").toBool());
    }
    if (name == "v4_vhdl_fpga_run") {
        const QVariantMap r = m_bridge->v4RunVhdlFpga(
            args.value("mode").toString(),
            args.value("p1").toDouble(0.0),
            args.value("p2").toDouble(0.0),
            args.value("payload").toString());
        return finish(QJsonObject::fromVariantMap(r), r.value("ok").toBool());
    }
    if (name == "v3_hdf5_datasets") {
        const QVariantMap r = m_bridge->v3InspectHdf5Datasets(args.value("path").toString());
        return finish(QJsonObject::fromVariantMap(r), r.value("ok").toBool());
    }
    if (name == "v4_advanced_device") {
        const QVariantMap r = m_bridge->v4SimulateAdvancedDevice(
            args.value("kind").toString("sic_mosfet"),
            args.value("p1").toDouble(15.0),
            args.value("p2").toDouble(10.0));
        return finish(QJsonObject::fromVariantMap(r), r.value("ok").toBool());
    }
    if (name == "set_transistor_level_ics") {
        const bool enabled = args.value("enabled").toBool(false);
        const bool applied = m_bridge->setTransistorLevelIcs(enabled);
        return finish(QJsonObject{{"ok", true}, {"transistor_level_ics", applied}}, true);
    }
    if (name == "v4_fpga_synth_pnr") {
        const QVariantMap r = m_bridge->v4FpgaSynthPnr(
            args.value("verilog").toString("counter"),
            args.value("family").toString("ice40"),
            args.value("top_module").toString("top"));
        return finish(QJsonObject::fromVariantMap(r), r.value("ok").toBool());
    }
    if (name == "v4_scada_bus_run") {
        const QVariantMap r = m_bridge->v4ScadaBusRun(
            args.value("scenario").toString("tank_motor_hmi"),
            args.value("setpoint").toDouble(75.0),
            args.value("scans").toInt(16));
        return finish(QJsonObject::fromVariantMap(r), r.value("ok").toBool());
    }
    if (name == "v4_em_fem_adaptive") {
        const QVariantMap r = m_bridge->v4EmFemAdaptive(
            args.value("geometry").toString("curved_coax"),
            args.value("poly_order").toInt(2),
            args.value("max_levels").toInt(3),
            args.value("er").toDouble(2.25),
            args.value("step_path").toString());
        return finish(QJsonObject::fromVariantMap(r), r.value("ok").toBool());
    }
    if (name == "v4_quantum_tcad_run") {
        const QVariantMap r = m_bridge->v4QuantumTcadRun(
            args.value("node").toString("3nm"),
            args.value("architecture").toString("gaafet"),
            args.value("gate_length_nm").toDouble(12.0),
            args.value("vdd_v").toDouble(0.70));
        return finish(QJsonObject::fromVariantMap(r), r.value("ok").toBool());
    }
    if (name == "inject_bench_fault") {
        const QVariantMap r = m_bridge->injectBenchComponentFault(
            args.value("comp_id").toString(),
            args.value("fault_mode").toString());
        return finish(QJsonObject::fromVariantMap(r), r.value("ok").toBool());
    }
    if (name == "apply_rework_tool") {
        const QVariantMap r = m_bridge->applyReworkTool(
            args.value("comp_id").toString(),
            args.value("tool_id").toString());
        return finish(QJsonObject::fromVariantMap(r), r.value("ok").toBool());
    }
    if (name == "v3_export_ms14") {
        const QVariantMap r = m_bridge->v3ExportMs14(args.value("path").toString());
        return finish(QJsonObject::fromVariantMap(r), r.value("ok").toBool());
    }
    if (name == "v3_export_pdsprj") {
        const QVariantMap r = m_bridge->v3ExportPdsprj(args.value("path").toString());
        return finish(QJsonObject::fromVariantMap(r), r.value("ok").toBool());
    }
    if (name == "v3_stl_repair") {
        const QVariantMap r = m_bridge->v3RepairStl(
            args.value("input_path").toString(),
            args.value("output_path").toString());
        return finish(QJsonObject::fromVariantMap(r), r.value("ok").toBool());
    }
    if (name == "run_kicad_pcb_drc") {
        const QVariantMap r = m_bridge->runKiCadPcbDrc(args.value("path").toString());
        return finish(QJsonObject::fromVariantMap(r), r.value("ok").toBool());
    }
    if (name == "firmware_profiles_list") {
        return finish(QJsonObject{{"ok", true}, {"profiles", QJsonArray::fromVariantList(m_bridge->firmwareProfilesList())}});
    }
    if (name == "firmware_vm_start") {
        const QVariantMap r = m_bridge->firmwareVmStart(args.value("profile").toString(), args.value("port").toInt(0));
        return finish(QJsonObject::fromVariantMap(r), r.value("ok").toBool());
    }
    if (name == "firmware_vm_stop") {
        const QVariantMap r = m_bridge->firmwareVmStop(args.value("profile").toString(), args.value("stop_remote").toBool(true));
        return finish(QJsonObject::fromVariantMap(r), r.value("ok").toBool());
    }
    if (name == "firmware_vm_status") {
        const QVariantMap r = m_bridge->firmwareVmStatus(args.value("profile").toString());
        return finish(QJsonObject::fromVariantMap(r), true);
    }
    if (name == "firmware_vm_control") {
        const QVariantMap r = m_bridge->firmwareVmControl(
            args.value("profile").toString(),
            args.value("control").toString(),
            args.value("delta").toInt(0),
            args.value("push").toBool(false));
        return finish(QJsonObject::fromVariantMap(r), r.value("ok").toBool());
    }
    if (name == "firmware_touch" || name == "firmware_vm_touch") {
        const QVariantMap r = m_bridge->firmwareVmTouch(
            args.value("profile").toString(),
            args.value("x").toInt(0),
            args.value("y").toInt(0));
        return finish(QJsonObject::fromVariantMap(r), r.value("ok").toBool());
    }
    if (name == "firmware_vm_command") {
        const QVariantMap r = m_bridge->firmwareVmCommand(
            args.value("profile").toString(),
            args.value("command").toString(),
            args.value("timeout_ms").toInt(12000));
        return finish(QJsonObject::fromVariantMap(r), r.value("ok").toBool());
    }
    if (name == "firmware_vm_stimulus") {
        const QVariantMap r = m_bridge->firmwareVmStimulus(
            args.value("profile").toString(),
            args.value("stimulus").toObject().toVariantMap());
        return finish(QJsonObject::fromVariantMap(r), r.value("ok").toBool());
    }
    if (name == "hdg_scpi") {
        const QVariantMap r = m_bridge->executeHdgScpi(args.value("command").toString());
        return finish(QJsonObject::fromVariantMap(r), r.value("ok").toBool());
    }
    if (name == "gdm_scpi") {
        const QVariantMap r = m_bridge->executeGdmScpi(args.value("command").toString());
        return finish(QJsonObject::fromVariantMap(r), r.value("ok").toBool());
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
        auto captureCompMap = [&]() {
            QMap<QString, QString> m;
            if (!m_bridge) return m;
            for (const auto& c : m_bridge->state().comps) {
                m[QString::fromStdString(c.id)] = QString("%1|%2|%3|%4|%5")
                    .arg(QString::fromStdString(c.kind), QString::fromStdString(c.a), QString::fromStdString(c.b))
                    .arg(c.nominal, 0, 'g', 8).arg(QString::fromStdString(c.subtype));
            }
            return m;
        };
        auto captureWireMap = [&]() {
            QMap<QString, QString> m;
            if (!m_bridge) return m;
            for (const auto& w : m_bridge->state().wires) {
                m[QString::fromStdString(w.id)] = QString("%1->%2")
                    .arg(QString::fromStdString(w.a), QString::fromStdString(w.b));
            }
            return m;
        };
        const QString preJson = m_bridge ? m_bridge->benchStateJson() : QString();
        const auto preComps = captureCompMap();
        const auto preWires = captureWireMap();

        QJsonObject res = m_ai->runAgentPrompt(
            prompt,
            toolSchemas(),
            [this](const QString& tName, const QJsonObject& tArgs, bool& tOk) {
                return executeTool(tName, tArgs, tOk);
            },
            prov, maxSteps);

        const auto postComps = captureCompMap();
        const auto postWires = captureWireMap();
        QStringList addedC, modifiedC, removedC, addedW, removedW;
        for (auto it = postComps.cbegin(); it != postComps.cend(); ++it) {
            if (!preComps.contains(it.key())) addedC.push_back(it.key());
            else if (preComps.value(it.key()) != it.value()) modifiedC.push_back(it.key());
        }
        for (auto it = preComps.cbegin(); it != preComps.cend(); ++it) {
            if (!postComps.contains(it.key())) removedC.push_back(it.key());
        }
        for (auto it = postWires.cbegin(); it != postWires.cend(); ++it) {
            if (!preWires.contains(it.key()) || preWires.value(it.key()) != it.value()) addedW.push_back(it.key());
        }
        for (auto it = preWires.cbegin(); it != preWires.cend(); ++it) {
            if (!postWires.contains(it.key())) removedW.push_back(it.key());
        }
        const int totalChanges = addedC.size() + modifiedC.size() + removedC.size() + addedW.size() + removedW.size();
        if (totalChanges > 0) {
            m_preAiBenchJson = preJson;
            m_aiHighlightedIds = addedC + modifiedC;
        }
        QStringList parts;
        if (!addedC.isEmpty()) parts << ("+" + addedC.join(","));
        if (!modifiedC.isEmpty()) parts << ("~" + modifiedC.join(","));
        if (!removedC.isEmpty()) parts << ("-" + removedC.join(","));
        if (!addedW.isEmpty()) parts << ("+" + QString::number(addedW.size()) + " cables");
        if (!removedW.isEmpty()) parts << ("-" + QString::number(removedW.size()) + " cables");
        m_lastAiDiff = {
            {"addedComps", addedC},
            {"modifiedComps", modifiedC},
            {"removedComps", removedC},
            {"addedWires", addedW},
            {"removedWires", removedW},
            {"totalChanges", totalChanges},
            {"reverted", false},
            {"summary", parts.isEmpty() ? QStringLiteral("Sin cambios en el banco") : parts.join(" · ")}
        };
        res["bench_diff"] = QJsonObject::fromVariantMap(m_lastAiDiff);
        emit aiChanged();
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
        const auto rawArgs = params.value("arguments");
        bool ok = false;
        const QJsonObject out = rawArgs.isUndefined() || rawArgs.isObject()
            ? executeTool(toolName, rawArgs.toObject(), ok)
            : QJsonObject{{"ok", false}, {"error", "arguments debe ser un objeto"}};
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
