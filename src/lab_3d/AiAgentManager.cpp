#include "AiAgentManager.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <algorithm>
#include <chrono>
#include <future>
#include <mutex>
#include <thread>

namespace lab3d {

AiAgentManager::AiAgentManager(std::unique_ptr<lab::ai::ISecretVault> vault,
                               std::unique_ptr<lab::ai::IHttpTransport> transport,
                               const QString& configPathOverride,
                               QObject* parent)
    : QObject(parent),
      m_vault(vault ? std::move(vault) : lab::ai::makePlatformSecretVault("TEC_Lab_Emulator")),
      m_transport(transport ? std::move(transport) : lab::ai::makeWinHttpTransport()) {
    if (!configPathOverride.isEmpty()) {
        m_configPath = configPathOverride;
    } else {
        m_configPath = QDir(QString::fromStdString(lab::ai::defaultUserConfigDir())).filePath("ai_providers.json");
    }
    initDefaultProviders();
    loadConfig();
    for (const auto& pid : m_providerOrder) rebuildKeyRing(pid);
}

void AiAgentManager::initDefaultProviders() {
    m_providers.clear();
    m_providerOrder.clear();
    for (const auto& p : lab::ai::builtinProviderPresets()) {
        ProviderConfig cfg;
        cfg.id = p.id;
        cfg.displayName = p.displayName;
        cfg.protocol = p.protocol;
        cfg.baseUrl = p.defaultBaseUrl;
        cfg.model = p.defaultModel;
        cfg.docsUrl = p.docsUrl;
        cfg.requiresKey = p.requiresKey;
        cfg.strategy = lab::ai::KeyStrategy::Failover;
        m_providers[cfg.id] = std::move(cfg);
        m_providerOrder.push_back(p.id);
    }
}

void AiAgentManager::loadConfig() {
    QFile f(m_configPath);
    if (!f.exists() || !f.open(QIODevice::ReadOnly)) return;
    QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
    if (!doc.isObject()) return;
    QJsonObject root = doc.object();
    QString act = root.value("active_provider").toString();
    if (!act.isEmpty() && m_providers.count(act.toStdString())) {
        m_activeProviderId = act.toStdString();
    }
    QJsonObject provs = root.value("providers").toObject();
    for (auto it = provs.begin(); it != provs.end(); ++it) {
        std::string pid = it.key().toStdString();
        auto pit = m_providers.find(pid);
        if (pit == m_providers.end() || !it.value().isObject()) continue;
        QJsonObject po = it.value().toObject();
        if (po.contains("protocol")) {
            pit->second.protocol = lab::ai::protocolFromString(po.value("protocol").toString().toStdString());
        }
        if (po.contains("base_url")) pit->second.baseUrl = po.value("base_url").toString().toStdString();
        if (po.contains("model")) pit->second.model = po.value("model").toString().toStdString();
        if (po.contains("strategy")) {
            if (auto st = lab::ai::keyStrategyFromString(po.value("strategy").toString().toStdString())) {
                pit->second.strategy = *st;
            }
        }
        if (po.contains("keys") && po.value("keys").isArray()) {
            pit->second.keys.clear();
            for (const auto& kv : po.value("keys").toArray()) {
                if (!kv.isObject()) continue;
                QJsonObject ko = kv.toObject();
                StoredKeyMeta km;
                km.label = ko.value("label").toString().toStdString();
                km.secretRef = ko.value("secret_ref").toString().toStdString();
                km.maskedPreview = ko.value("masked_preview").toString().toStdString();
                if (!km.label.empty() && !km.secretRef.empty()) pit->second.keys.push_back(std::move(km));
            }
        }
    }
}

void AiAgentManager::saveConfig() const {
    if (m_configPath.isEmpty()) return;
    QDir().mkpath(QFileInfo(m_configPath).absolutePath());
    QJsonObject root;
    root["schema_version"] = 1;
    root["vault_backend"] = vaultBackendName();
    root["active_provider"] = QString::fromStdString(m_activeProviderId);
    QJsonObject provs;
    for (const auto& pid : m_providerOrder) {
        const auto& cfg = m_providers.at(pid);
        QJsonObject po;
        po["protocol"] = QString::fromStdString(lab::ai::protocolToString(cfg.protocol));
        po["base_url"] = QString::fromStdString(cfg.baseUrl);
        po["model"] = QString::fromStdString(cfg.model);
        po["strategy"] = QString::fromStdString(lab::ai::keyStrategyToString(cfg.strategy));
        QJsonArray ka;
        for (const auto& km : cfg.keys) {
            QJsonObject ko;
            ko["label"] = QString::fromStdString(km.label);
            ko["secret_ref"] = QString::fromStdString(km.secretRef);
            ko["masked_preview"] = QString::fromStdString(km.maskedPreview);
            ka.append(ko);
        }
        po["keys"] = ka;
        provs[QString::fromStdString(pid)] = po;
    }
    root["providers"] = provs;
    QFile f(m_configPath);
    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        f.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    }
}

void AiAgentManager::rebuildKeyRing(const std::string& providerId) {
    auto it = m_providers.find(providerId);
    if (it == m_providers.end()) return;
    const auto& cfg = it->second;
    std::vector<std::string> labels, previews, refs;
    for (const auto& km : cfg.keys) {
        labels.push_back(km.label);
        previews.push_back(km.maskedPreview);
        refs.push_back(km.secretRef);
    }
    lab::ai::ISecretVault* vaultPtr = m_vault.get();
    auto ring = std::make_shared<lab::ai::KeyRing>(
        std::move(labels),
        std::move(previews),
        [vaultPtr, refs](size_t index, lab::ai::SecretValue& out, std::string* err) -> bool {
            if (!vaultPtr || index >= refs.size()) {
                if (err) *err = "Indice de llave fuera de rango";
                return false;
            }
            return vaultPtr->get(refs[index], out, err);
        },
        cfg.strategy);
    m_rings[providerId] = std::move(ring);
}

std::shared_ptr<lab::ai::KeyRing> AiAgentManager::ringFor(const std::string& providerId) const {
    auto it = m_rings.find(providerId);
    return (it == m_rings.end()) ? nullptr : it->second;
}

void AiAgentManager::appendRotationEvent(const std::string& fromLabel,
                                         const std::string& toLabel,
                                         const std::string& reason) {
    m_rotations.push_back({lab::ai::nowEpochMs(), fromLabel, toLabel, reason});
    if (m_rotations.size() > 64) m_rotations.erase(m_rotations.begin());
}

QJsonArray AiAgentManager::listProvidersJson() const {
    QJsonArray arr;
    const int64_t now = lab::ai::nowEpochMs();
    for (const auto& pid : m_providerOrder) {
        const auto& cfg = m_providers.at(pid);
        QJsonObject o;
        o["id"] = QString::fromStdString(cfg.id);
        o["display_name"] = QString::fromStdString(cfg.displayName);
        o["protocol"] = QString::fromStdString(lab::ai::protocolToString(cfg.protocol));
        o["base_url"] = QString::fromStdString(cfg.baseUrl);
        o["model"] = QString::fromStdString(cfg.model);
        o["docs_url"] = QString::fromStdString(cfg.docsUrl);
        o["requires_key"] = cfg.requiresKey;
        o["strategy"] = QString::fromStdString(lab::ai::keyStrategyToString(cfg.strategy));
        o["active"] = (pid == m_activeProviderId);
        o["key_count"] = static_cast<int>(cfg.keys.size());
        int healthy = 0;
        if (auto ring = ringFor(pid)) {
            for (const auto& ks : ring->status(now)) {
                if (!ks.coolingDown) ++healthy;
            }
        }
        o["healthy_keys"] = healthy;
        arr.append(o);
    }
    return arr;
}

QVariantList AiAgentManager::listProvidersVariant() const {
    QVariantList out;
    for (const auto& v : listProvidersJson()) out.append(v.toObject().toVariantMap());
    return out;
}

bool AiAgentManager::configureProvider(const QString& providerId,
                                       const QString& baseUrl,
                                       const QString& model,
                                       const QString& strategy,
                                       bool setActive,
                                       QString* err) {
    std::string pid = providerId.trimmed().toStdString();
    if (const auto* preset = lab::ai::findProviderPreset(pid)) pid = preset->id;
    auto it = m_providers.find(pid);
    if (it == m_providers.end()) {
        if (err) *err = "Proveedor desconocido: " + providerId;
        return false;
    }
    if (!baseUrl.isNull() && !baseUrl.trimmed().isEmpty()) {
        it->second.baseUrl = baseUrl.trimmed().toStdString();
    }
    if (!model.isNull() && !model.trimmed().isEmpty()) {
        it->second.model = model.trimmed().toStdString();
    }
    if (!strategy.trimmed().isEmpty()) {
        auto st = lab::ai::keyStrategyFromString(strategy.trimmed().toLower().toStdString());
        if (!st) {
            if (err) *err = "Estrategia invalida (use failover o round_robin)";
            return false;
        }
        it->second.strategy = *st;
        if (auto ring = ringFor(pid)) ring->setStrategy(*st);
    }
    if (setActive) m_activeProviderId = pid;
    saveConfig();
    emit aiConfigChanged();
    return true;
}

bool AiAgentManager::addApiKey(const QString& providerId,
                               const QString& label,
                               const QString& rawKey,
                               QString* outMasked,
                               QString* err) {
    std::string pid = providerId.trimmed().toStdString();
    if (const auto* preset = lab::ai::findProviderPreset(pid)) pid = preset->id;
    auto it = m_providers.find(pid);
    if (it == m_providers.end()) {
        if (err) *err = "Proveedor desconocido: " + providerId;
        return false;
    }
    std::string raw = rawKey.trimmed().toStdString();
    if (raw.empty()) {
        if (err) *err = "La API key no puede estar vacia";
        return false;
    }
    std::string cleanLabel = label.trimmed().toStdString();
    if (cleanLabel.empty()) {
        cleanLabel = pid + "/key-" + std::to_string(it->second.keys.size() + 1);
    }
    // Sanitizar referencia de secreto
    std::string safeKeyName;
    for (unsigned char c : cleanLabel) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.') safeKeyName.push_back(static_cast<char>(c));
        else safeKeyName.push_back('_');
    }
    std::string ref = "provider/" + pid + "/" + safeKeyName;
    std::string vErr;
    if (!m_vault || !m_vault->put(ref, raw, &vErr)) {
        if (err) *err = QString("Error guardando secreto cifrado: %1").arg(QString::fromStdString(vErr));
        return false;
    }
    std::string masked = lab::ai::maskSecretPreview(raw);
    if (outMasked) *outMasked = QString::fromStdString(masked);

    // Reemplazar si ya existía etiqueta, si no añadir
    bool updated = false;
    for (auto& km : it->second.keys) {
        if (km.label == cleanLabel) {
            km.secretRef = ref;
            km.maskedPreview = masked;
            updated = true;
            break;
        }
    }
    if (!updated) {
        it->second.keys.push_back({cleanLabel, ref, masked});
    }
    rebuildKeyRing(pid);
    saveConfig();
    emit aiConfigChanged();
    return true;
}

bool AiAgentManager::removeApiKey(const QString& providerId, const QString& label, QString* err) {
    std::string pid = providerId.trimmed().toStdString();
    if (const auto* preset = lab::ai::findProviderPreset(pid)) pid = preset->id;
    auto it = m_providers.find(pid);
    if (it == m_providers.end()) {
        if (err) *err = "Proveedor desconocido: " + providerId;
        return false;
    }
    std::string target = label.trimmed().toStdString();
    auto& vec = it->second.keys;
    for (auto kit = vec.begin(); kit != vec.end(); ++kit) {
        if (kit->label == target) {
            if (m_vault) m_vault->remove(kit->secretRef);
            vec.erase(kit);
            rebuildKeyRing(pid);
            saveConfig();
            emit aiConfigChanged();
            return true;
        }
    }
    if (err) *err = "Llave no encontrada: " + label;
    return false;
}

QJsonObject AiAgentManager::keyRingStatusJson(const QString& providerId) const {
    std::string pid = providerId.trimmed().isEmpty() ? m_activeProviderId : providerId.trimmed().toStdString();
    if (const auto* preset = lab::ai::findProviderPreset(pid)) pid = preset->id;
    QJsonObject res;
    res["provider_id"] = QString::fromStdString(pid);
    res["vault_backend"] = vaultBackendName();
    auto it = m_providers.find(pid);
    if (it == m_providers.end()) {
        res["found"] = false;
        return res;
    }
    res["found"] = true;
    res["display_name"] = QString::fromStdString(it->second.displayName);
    res["strategy"] = QString::fromStdString(lab::ai::keyStrategyToString(it->second.strategy));
    res["model"] = QString::fromStdString(it->second.model);
    res["base_url"] = QString::fromStdString(it->second.baseUrl);
    QJsonArray arr;
    const int64_t now = lab::ai::nowEpochMs();
    if (auto ring = ringFor(pid)) {
        for (const auto& ks : ring->status(now)) {
            QJsonObject o;
            o["label"] = QString::fromStdString(ks.label);
            o["masked_preview"] = QString::fromStdString(ks.maskedPreview);
            o["cooling_down"] = ks.coolingDown;
            o["cooldown_remaining_s"] = ks.coolingDown ? std::max<qint64>(0, (ks.cooldownUntilMs - now) / 1000) : 0;
            o["requests"] = static_cast<qint64>(ks.requests);
            o["failures"] = static_cast<qint64>(ks.failures);
            o["attempts"] = static_cast<qint64>(ks.attempts);
            o["http_failures"] = static_cast<qint64>(ks.httpFailures);
            o["transport_failures"] = static_cast<qint64>(ks.transportFailures);
            o["last_http_status"] = ks.lastHttpStatus;
            o["last_error"] = QString::fromStdString(ks.lastError);
            arr.append(o);
        }
    }
    res["keys"] = arr;
    res["recent_rotations"] = rotationLogJson();
    return res;
}

QVariantList AiAgentManager::keyRingStatusVariant(const QString& providerId) const {
    QVariantList out;
    QJsonArray arr = keyRingStatusJson(providerId).value("keys").toArray();
    for (const auto& v : arr) out.append(v.toObject().toVariantMap());
    return out;
}

bool AiAgentManager::resetCooldowns(const QString& providerId) {
    std::string pid = providerId.trimmed().isEmpty() ? m_activeProviderId : providerId.trimmed().toStdString();
    if (const auto* preset = lab::ai::findProviderPreset(pid)) pid = preset->id;
    auto ring = ringFor(pid);
    if (!ring) return false;
    ring->resetCooldowns();
    emit aiConfigChanged();
    return true;
}

QJsonArray AiAgentManager::rotationLogJson() const {
    QJsonArray arr;
    for (const auto& ev : m_rotations) {
        QJsonObject o;
        o["timestamp_ms"] = static_cast<qint64>(ev.timestampMs);
        o["from"] = QString::fromStdString(ev.fromLabel);
        o["to"] = QString::fromStdString(ev.toLabel);
        o["reason"] = QString::fromStdString(ev.reason);
        arr.append(o);
    }
    return arr;
}

QVariantList AiAgentManager::transcriptVariant() const {
    QVariantList out;
    for (const auto& v : m_transcript) out.append(v.toObject().toVariantMap());
    return out;
}

void AiAgentManager::clearTranscript() {
    m_transcript = QJsonArray();
    emit transcriptChanged();
}

namespace {

QString trimTrailingSlash(const QString& s) {
    QString out = s.trimmed();
    while (out.endsWith('/')) out.chop(1);
    return out;
}

QJsonArray toOpenAiTools(const QJsonArray& mcpSchemas) {
    QJsonArray out;
    for (const auto& v : mcpSchemas) {
        QJsonObject t = v.toObject();
        QJsonObject fn;
        fn["name"] = t.value("name");
        fn["description"] = t.value("description");
        fn["parameters"] = t.value("inputSchema");
        QJsonObject wrap;
        wrap["type"] = "function";
        wrap["function"] = fn;
        out.append(wrap);
    }
    return out;
}

QJsonArray toAnthropicTools(const QJsonArray& mcpSchemas) {
    QJsonArray out;
    for (const auto& v : mcpSchemas) {
        QJsonObject t = v.toObject();
        QJsonObject fn;
        fn["name"] = t.value("name");
        fn["description"] = t.value("description");
        fn["input_schema"] = t.value("inputSchema");
        out.append(fn);
    }
    return out;
}

QJsonArray toGeminiTools(const QJsonArray& mcpSchemas) {
    QJsonArray decls;
    for (const auto& v : mcpSchemas) {
        QJsonObject t = v.toObject();
        QJsonObject fn;
        fn["name"] = t.value("name");
        fn["description"] = t.value("description");
        QJsonObject params = t.value("inputSchema").toObject();
        params.remove("additionalProperties");
        fn["parameters"] = params;
        decls.append(fn);
    }
    QJsonObject wrap;
    wrap["functionDeclarations"] = decls;
    QJsonArray arr;
    arr.append(wrap);
    return arr;
}

} // namespace

QJsonObject AiAgentManager::sendChatTurn(const ProviderConfig& cfg,
                                         const QJsonArray& messages,
                                         const QJsonArray& toolSchemas,
                                         QString& usedKeyLabel,
                                         QString& errOut) {
    if (!m_transport) {
        errOut = "Transporte HTTP no disponible";
        return {};
    }
    auto ring = ringFor(cfg.id);
    if (cfg.requiresKey && (!ring || ring->size() == 0)) {
        errOut = QString("El proveedor %1 requiere al menos una API key configurada").arg(QString::fromStdString(cfg.displayName));
        return {};
    }

    lab::ai::HttpRequest req;
    req.method = "POST";
    req.headers.push_back({"Content-Type", "application/json"});
    QString base = trimTrailingSlash(QString::fromStdString(cfg.baseUrl));
    QString model = QString::fromStdString(cfg.model);

    if (cfg.protocol == lab::ai::ProviderProtocol::Anthropic) {
        req.url = (base.isEmpty() ? QString("https://api.anthropic.com") : base).toStdString() + "/v1/messages";
        req.headers.push_back({"anthropic-version", "2023-06-01"});
        QString sysPrompt;
        QJsonArray anthMsgs;
        for (const auto& mv : messages) {
            QJsonObject m = mv.toObject();
            const QString role = m.value("role").toString();
            if (role == "system") {
                sysPrompt = m.value("content").toString();
            } else if (role == "tool") {
                QJsonObject tr;
                tr["type"] = "tool_result";
                tr["tool_use_id"] = m.value("tool_call_id").toString();
                tr["content"] = m.value("content").toString();
                // Agrupar tool_result consecutivos en un solo turno user (requisito estricto API Anthropic)
                if (!anthMsgs.isEmpty() && anthMsgs.last().toObject().value("role").toString() == "user" &&
                    anthMsgs.last().toObject().value("content").isArray()) {
                    QJsonObject prev = anthMsgs.last().toObject();
                    QJsonArray ca = prev.value("content").toArray();
                    ca.append(tr);
                    prev["content"] = ca;
                    anthMsgs.replace(anthMsgs.size() - 1, prev);
                } else {
                    QJsonArray ca; ca.append(tr);
                    QJsonObject um; um["role"] = "user"; um["content"] = ca;
                    anthMsgs.append(um);
                }
            } else if (role == "assistant" && m.contains("tool_calls") && !m.value("tool_calls").toArray().isEmpty()) {
                QJsonArray blocks;
                const QString txt = m.value("content").toString();
                if (!txt.isEmpty()) {
                    blocks.append(QJsonObject{{"type", "text"}, {"text", txt}});
                }
                for (const auto& tcv : m.value("tool_calls").toArray()) {
                    QJsonObject tc = tcv.toObject();
                    QJsonObject fn = tc.value("function").toObject();
                    QJsonObject inputObj;
                    if (fn.value("arguments").isString()) {
                        QJsonDocument ad = QJsonDocument::fromJson(fn.value("arguments").toString().toUtf8());
                        if (ad.isObject()) inputObj = ad.object();
                    } else if (fn.value("arguments").isObject()) {
                        inputObj = fn.value("arguments").toObject();
                    }
                    blocks.append(QJsonObject{
                        {"type", "tool_use"},
                        {"id", tc.value("id").toString()},
                        {"name", fn.value("name").toString()},
                        {"input", inputObj}
                    });
                }
                anthMsgs.append(QJsonObject{{"role", "assistant"}, {"content", blocks}});
            } else {
                anthMsgs.append(QJsonObject{{"role", role}, {"content", m.value("content").toString()}});
            }
        }
        QJsonObject body;
        body["model"] = model;
        body["max_tokens"] = 1024;
        if (!sysPrompt.isEmpty()) body["system"] = sysPrompt;
        body["messages"] = anthMsgs;
        if (!toolSchemas.isEmpty()) body["tools"] = toAnthropicTools(toolSchemas);
        req.body = QJsonDocument(body).toJson(QJsonDocument::Compact).toStdString();
    } else if (cfg.protocol == lab::ai::ProviderProtocol::Gemini) {
        QString b = base.isEmpty() ? QString("https://generativelanguage.googleapis.com") : base;
        req.url = QString("%1/v1beta/models/%2:generateContent").arg(b, model).toStdString();
        QJsonArray contents;
        QString sysPrompt;
        for (const auto& mv : messages) {
            QJsonObject m = mv.toObject();
            QString role = m.value("role").toString();
            if (role == "system") {
                sysPrompt = m.value("content").toString();
                continue;
            }
            if (role == "tool") {
                QJsonObject fr;
                fr["name"] = m.value("name").toString();
                QJsonObject respObj;
                respObj["result"] = m.value("content").toString();
                fr["response"] = respObj;
                QJsonObject part{{"functionResponse", fr}};
                if (!contents.isEmpty() && contents.last().toObject().value("role").toString() == "user") {
                    QJsonObject prev = contents.last().toObject();
                    QJsonArray ps = prev.value("parts").toArray();
                    if (!ps.isEmpty() && ps.first().toObject().contains("functionResponse")) {
                        ps.append(part);
                        prev["parts"] = ps;
                        contents.replace(contents.size() - 1, prev);
                        continue;
                    }
                }
                QJsonArray parts; parts.append(part);
                contents.append(QJsonObject{{"role", "user"}, {"parts", parts}});
            } else if (role == "assistant" && m.contains("tool_calls") && !m.value("tool_calls").toArray().isEmpty()) {
                QJsonArray parts;
                const QString txt = m.value("content").toString();
                if (!txt.isEmpty()) parts.append(QJsonObject{{"text", txt}});
                for (const auto& tcv : m.value("tool_calls").toArray()) {
                    QJsonObject tc = tcv.toObject();
                    QJsonObject fn = tc.value("function").toObject();
                    QJsonObject argsObj;
                    if (fn.value("arguments").isString()) {
                        QJsonDocument ad = QJsonDocument::fromJson(fn.value("arguments").toString().toUtf8());
                        if (ad.isObject()) argsObj = ad.object();
                    } else if (fn.value("arguments").isObject()) {
                        argsObj = fn.value("arguments").toObject();
                    }
                    parts.append(QJsonObject{{"functionCall", QJsonObject{
                        {"name", fn.value("name").toString()},
                        {"args", argsObj}
                    }}});
                }
                contents.append(QJsonObject{{"role", "model"}, {"parts", parts}});
            } else {
                QJsonArray parts;
                parts.append(QJsonObject{{"text", m.value("content").toString()}});
                contents.append(QJsonObject{{"role", role == "assistant" ? "model" : "user"}, {"parts", parts}});
            }
        }
        QJsonObject body;
        body["contents"] = contents;
        if (!sysPrompt.isEmpty()) {
            QJsonObject sp; sp["text"] = sysPrompt;
            QJsonArray spa; spa.append(sp);
            QJsonObject si; si["parts"] = spa;
            body["systemInstruction"] = si;
        }
        if (!toolSchemas.isEmpty()) body["tools"] = toGeminiTools(toolSchemas);
        req.body = QJsonDocument(body).toJson(QJsonDocument::Compact).toStdString();
    } else {
        // OpenAI-compatible, Ollama (/v1/chat/completions) y Azure OpenAI
        if (cfg.protocol == lab::ai::ProviderProtocol::Ollama) {
            req.url = (base.isEmpty() ? QString("http://127.0.0.1:11434") : base).toStdString() + "/v1/chat/completions";
        } else if (cfg.protocol == lab::ai::ProviderProtocol::AzureOpenAI) {
            req.url = base.toStdString();
        } else {
            req.url = (base.isEmpty() ? QString("https://api.openai.com/v1") : base).toStdString() + "/chat/completions";
        }
        QJsonObject body;
        body["model"] = model;
        body["messages"] = messages;
        body["temperature"] = 0.2;
        if (!toolSchemas.isEmpty()) {
            body["tools"] = toOpenAiTools(toolSchemas);
            body["tool_choice"] = "auto";
        }
        req.body = QJsonDocument(body).toJson(QJsonDocument::Compact).toStdString();
    }

    lab::ai::AuthHeaderSpec auth = lab::ai::authHeaderForProtocol(cfg.protocol);
    struct WorkerResult {
        lab::ai::HttpResponse resp;
        std::vector<std::tuple<std::string, std::string, std::string>> rotations;
        std::string keyLabel;
    };
    struct WorkerState {
        std::atomic<bool> done{false};
        std::mutex mtx;
        WorkerResult result;
    };
    auto ws = std::make_shared<WorkerState>();
    auto transport = m_transport;
    // Ejecutar la petición HTTP en hilo desacoplado para que cancelar NUNCA bloquee el hilo Qt en ~future()
    std::thread([ws, transport, ring, auth, req]() {
        WorkerResult wr;
        if (transport) {
            lab::ai::KeyRotatingHttpClient rotating(
                *transport,
                ring,
                auth,
                [&wr](const std::string& from, const std::string& to, const std::string& reason) {
                    wr.rotations.emplace_back(from, to, reason);
                });
            wr.resp = rotating.send(req);
            wr.keyLabel = rotating.lastUsedLabel();
        } else {
            wr.resp.transportOk = false;
            wr.resp.transportError = "Transporte HTTP no disponible";
        }
        {
            std::lock_guard<std::mutex> lk(ws->mtx);
            ws->result = std::move(wr);
        }
        ws->done.store(true, std::memory_order_release);
    }).detach();
    while (!ws->done.load(std::memory_order_acquire)) {
        if (QCoreApplication::instance()) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 12);
        }
        if (m_cancelRequested.load()) {
            errOut = "Solicitud cancelada por el usuario";
            return {};
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    WorkerResult wr;
    {
        std::lock_guard<std::mutex> lk(ws->mtx);
        wr = std::move(ws->result);
    }
    for (const auto& ev : wr.rotations) {
        appendRotationEvent(std::get<0>(ev), std::get<1>(ev), std::get<2>(ev));
    }
    lab::ai::HttpResponse resp = std::move(wr.resp);
    usedKeyLabel = QString::fromStdString(wr.keyLabel);
    emit aiConfigChanged();

    if (!resp.transportOk) {
        errOut = QString::fromStdString(resp.transportError);
        return {};
    }
    if (resp.status < 200 || resp.status >= 300) {
        errOut = QString("HTTP %1: %2").arg(resp.status).arg(QString::fromStdString(resp.body.substr(0, 400)));
        return {};
    }
    QJsonDocument jdoc = QJsonDocument::fromJson(QByteArray::fromStdString(resp.body));
    if (!jdoc.isObject()) {
        errOut = "Respuesta JSON invalida del proveedor";
        return {};
    }
    QJsonObject raw = jdoc.object();
    QJsonObject norm;
    QJsonArray calls;
    QString text;

    if (cfg.protocol == lab::ai::ProviderProtocol::Anthropic) {
        for (const auto& bv : raw.value("content").toArray()) {
            QJsonObject b = bv.toObject();
            if (b.value("type").toString() == "text") text += b.value("text").toString();
            else if (b.value("type").toString() == "tool_use") {
                QJsonObject tc;
                tc["id"] = b.value("id").toString();
                tc["name"] = b.value("name").toString();
                tc["arguments"] = b.value("input").toObject();
                calls.append(tc);
            }
        }
    } else if (cfg.protocol == lab::ai::ProviderProtocol::Gemini) {
        QJsonArray cands = raw.value("candidates").toArray();
        if (!cands.isEmpty()) {
            QJsonArray parts = cands.first().toObject().value("content").toObject().value("parts").toArray();
            int idx = 0;
            for (const auto& pv : parts) {
                QJsonObject p = pv.toObject();
                if (p.contains("text")) text += p.value("text").toString();
                if (p.contains("functionCall")) {
                    QJsonObject fc = p.value("functionCall").toObject();
                    QJsonObject tc;
                    tc["id"] = QString("gem_call_%1").arg(++idx);
                    tc["name"] = fc.value("name").toString();
                    tc["arguments"] = fc.value("args").toObject();
                    calls.append(tc);
                }
            }
        }
    } else {
        QJsonArray choices = raw.value("choices").toArray();
        if (!choices.isEmpty()) {
            QJsonObject msg = choices.first().toObject().value("message").toObject();
            text = msg.value("content").toString();
            for (const auto& tcv : msg.value("tool_calls").toArray()) {
                QJsonObject tco = tcv.toObject();
                QJsonObject fn = tco.value("function").toObject();
                QJsonObject argsObj;
                if (fn.value("arguments").isString()) {
                    argsObj = QJsonDocument::fromJson(fn.value("arguments").toString().toUtf8()).object();
                } else if (fn.value("arguments").isObject()) {
                    argsObj = fn.value("arguments").toObject();
                }
                QJsonObject tc;
                tc["id"] = tco.value("id").toString();
                tc["name"] = fn.value("name").toString();
                tc["arguments"] = argsObj;
                calls.append(tc);
            }
        }
    }

    norm["text"] = text;
    norm["tool_calls"] = calls;
    return norm;
}

QJsonObject AiAgentManager::runAgentPrompt(const QString& prompt,
                                           const QJsonArray& toolSchemas,
                                           const ToolExecFn& executeTool,
                                           const QString& providerOverride,
                                           int maxSteps) {
    QJsonObject result;
    std::string pid = providerOverride.trimmed().isEmpty() ? m_activeProviderId : providerOverride.trimmed().toStdString();
    if (const auto* preset = lab::ai::findProviderPreset(pid)) pid = preset->id;
    auto it = m_providers.find(pid);
    if (it == m_providers.end()) {
        result["ok"] = false;
        result["error"] = "Proveedor desconocido: " + QString::fromStdString(pid);
        return result;
    }
    const ProviderConfig& cfg = it->second;

    QJsonObject uEntry;
    uEntry["role"] = "user";
    uEntry["text"] = prompt;
    uEntry["provider"] = QString::fromStdString(cfg.id);
    uEntry["timestamp"] = QDateTime::currentDateTimeUtc().toString(Qt::ISODate);
    m_transcript.append(uEntry);
    emit transcriptChanged();

    QJsonArray messages;
    QJsonObject sysMsg;
    sysMsg["role"] = "system";
    sysMsg["content"] = "Eres el asistente de IA integrado del Emulador del Laboratorio de Electrónica. "
                        "Puedes inspeccionar y operar el 100% del laboratorio 3D usando las herramientas MCP disponibles "
                        "(protoboard, componentes, cables, sondas, 58 controles 3D, osciloscopio GDS-1202B, GDM-8341, "
                        "GPE-2323, Hantek HDG3000B, motor ngspice-47/MNA y exportaciones). "
                        "Responde con rigor metrológico y honestidad técnica.";
    messages.append(sysMsg);
    // Reinyectar historial conversacional reciente (últimos 12 turnos válidos user/assistant)
    const int histEnd = std::max(0, static_cast<int>(m_transcript.size()) - 1);
    const int histStart = std::max(0, histEnd - 12);
    for (int hi = histStart; hi < histEnd; ++hi) {
        const QJsonObject prev = m_transcript.at(hi).toObject();
        const QString role = prev.value("role").toString();
        const QString text = prev.value("text").toString();
        if ((role == "user" || role == "assistant") && !text.isEmpty()) {
            QJsonObject hm;
            hm["role"] = role;
            hm["content"] = text.left(4000);
            messages.append(hm);
        }
    }
    QJsonObject userMsg;
    userMsg["role"] = "user";
    userMsg["content"] = prompt;
    messages.append(userMsg);

    QJsonArray toolTrace;
    QString finalAnswer;
    QString usedKey;
    const int stepsCap = std::max(1, std::min(12, maxSteps));
    m_cancelRequested.store(false);
    m_running.store(true);
    emit runningChanged();
    struct RunGuard {
        AiAgentManager* self;
        ~RunGuard() { self->m_running.store(false); emit self->runningChanged(); }
    } runGuard{this};

    for (int step = 0; step < stepsCap; ++step) {
        if (m_cancelRequested.load()) {
            result["ok"] = false;
            result["error"] = "Cancelado por el usuario";
            result["tool_trace"] = toolTrace;
            return result;
        }
        QString err;
        QJsonObject turn = sendChatTurn(cfg, messages, toolSchemas, usedKey, err);
        if (!err.isEmpty()) {
            QJsonObject eEntry;
            eEntry["role"] = "error";
            eEntry["text"] = err;
            eEntry["provider"] = QString::fromStdString(cfg.id);
            eEntry["key_label"] = usedKey;
            eEntry["timestamp"] = QDateTime::currentDateTimeUtc().toString(Qt::ISODate);
            m_transcript.append(eEntry);
            emit transcriptChanged();
            result["ok"] = false;
            result["error"] = err;
            result["provider"] = QString::fromStdString(cfg.id);
            result["key_label"] = usedKey;
            result["tool_trace"] = toolTrace;
            return result;
        }

        QJsonArray calls = turn.value("tool_calls").toArray();
        QString txt = turn.value("text").toString();
        if (calls.isEmpty()) {
            finalAnswer = txt;
            break;
        }

        // Registrar mensaje assistant con tool_calls para continuidad
        QJsonObject aMsg;
        aMsg["role"] = "assistant";
        aMsg["content"] = txt;
        QJsonArray oaiCalls;
        for (const auto& cv : calls) {
            if (m_cancelRequested.load()) {
                result["ok"] = false;
                result["error"] = "Cancelado por el usuario";
                result["tool_trace"] = toolTrace;
                return result;
            }
            QJsonObject c = cv.toObject();
            QJsonObject fn;
            fn["name"] = c.value("name").toString();
            fn["arguments"] = QString::fromUtf8(QJsonDocument(c.value("arguments").toObject()).toJson(QJsonDocument::Compact));
            QJsonObject wrap;
            wrap["id"] = c.value("id").toString();
            wrap["type"] = "function";
            wrap["function"] = fn;
            oaiCalls.append(wrap);
        }
        aMsg["tool_calls"] = oaiCalls;
        messages.append(aMsg);

        for (const auto& cv : calls) {
            if (m_cancelRequested.load()) {
                result["ok"] = false;
                result["error"] = "Cancelado por el usuario";
                result["tool_trace"] = toolTrace;
                return result;
            }
            QJsonObject c = cv.toObject();
            QString tName = c.value("name").toString();
            QJsonObject tArgs = c.value("arguments").toObject();
            bool tOk = false;
            QJsonObject tOut = executeTool ? executeTool(tName, tArgs, tOk) : QJsonObject{{"error", "No dispatcher"}};
            QString outStr = QString::fromUtf8(QJsonDocument(tOut).toJson(QJsonDocument::Compact));

            QJsonObject tr;
            tr["tool"] = tName;
            tr["arguments"] = tArgs;
            tr["ok"] = tOk;
            tr["result"] = tOut;
            toolTrace.append(tr);

            QJsonObject tMsg;
            tMsg["role"] = "tool";
            tMsg["tool_call_id"] = c.value("id").toString();
            tMsg["name"] = tName;
            tMsg["content"] = outStr.left(8000);
            messages.append(tMsg);
        }
    }

    QStringList summaryParts;
    for (const auto& tv : toolTrace) {
        const QJsonObject to = tv.toObject();
        summaryParts.append(to.value("tool").toString() + (to.value("ok").toBool() ? " (OK)" : " (ERR)"));
    }
    QJsonObject aEntry;
    aEntry["role"] = "assistant";
    aEntry["text"] = finalAnswer;
    aEntry["provider"] = QString::fromStdString(cfg.id);
    aEntry["key_label"] = usedKey;
    aEntry["tool_calls_count"] = toolTrace.size();
    aEntry["tool_trace"] = toolTrace;
    aEntry["tool_summary"] = summaryParts.join(" · ");
    aEntry["timestamp"] = QDateTime::currentDateTimeUtc().toString(Qt::ISODate);
    m_transcript.append(aEntry);
    emit transcriptChanged();

    result["ok"] = true;
    result["provider"] = QString::fromStdString(cfg.id);
    result["model"] = QString::fromStdString(cfg.model);
    result["key_label"] = usedKey;
    result["answer"] = finalAnswer;
    result["tool_trace"] = toolTrace;
    return result;
}

} // namespace lab3d
