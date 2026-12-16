#pragma once
// Gestor multi-proveedor de IA, rotador de API keys estilo Servulus y bucle de agente interno.

#include "ai/key_ring.h"
#include "ai/provider_presets.h"
#include "ai/secret_vault.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QVariantList>
#include <QVariantMap>

#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace lab3d {

struct StoredKeyMeta {
    std::string label;
    std::string secretRef;
    std::string maskedPreview;
};

struct ProviderConfig {
    std::string id;
    std::string displayName;
    lab::ai::ProviderProtocol protocol = lab::ai::ProviderProtocol::OpenAICompat;
    std::string baseUrl;
    std::string model;
    std::string docsUrl;
    bool requiresKey = true;
    lab::ai::KeyStrategy strategy = lab::ai::KeyStrategy::Failover;
    std::vector<StoredKeyMeta> keys;
};

class AiAgentManager : public QObject {
    Q_OBJECT
public:
    using ToolExecFn = std::function<QJsonObject(const QString& toolName, const QJsonObject& args, bool& ok)>;

    explicit AiAgentManager(std::unique_ptr<lab::ai::ISecretVault> vault = nullptr,
                            std::unique_ptr<lab::ai::IHttpTransport> transport = nullptr,
                            const QString& configPathOverride = {},
                            QObject* parent = nullptr);

    QString activeProviderId() const { return QString::fromStdString(m_activeProviderId); }
    QString vaultBackendName() const { return QString::fromStdString(m_vault ? m_vault->backendName() : "none"); }

    // Configuración de proveedores y llaves (nunca devuelve secretos en texto plano)
    QJsonArray listProvidersJson() const;
    QVariantList listProvidersVariant() const;
    bool configureProvider(const QString& providerId,
                           const QString& baseUrl,
                           const QString& model,
                           const QString& strategy,
                           bool setActive,
                           QString* err = nullptr);
    bool addApiKey(const QString& providerId,
                   const QString& label,
                   const QString& rawKey,
                   QString* outMasked = nullptr,
                   QString* err = nullptr);
    bool removeApiKey(const QString& providerId, const QString& label, QString* err = nullptr);
    QJsonObject keyRingStatusJson(const QString& providerId) const;
    QVariantList keyRingStatusVariant(const QString& providerId) const;
    bool resetCooldowns(const QString& providerId);
    QJsonArray rotationLogJson() const;

    // Ejecución del agente IA interno con soporte de tool-calling sobre el laboratorio en vivo
    QJsonObject runAgentPrompt(const QString& prompt,
                               const QJsonArray& toolSchemas,
                               const ToolExecFn& executeTool,
                               const QString& providerOverride = {},
                               int maxSteps = 6);

    QJsonArray transcriptJson() const { return m_transcript; }
    QVariantList transcriptVariant() const;
    void clearTranscript();
    void cancelAgentPrompt() { m_cancelRequested.store(true); }
    bool isAgentRunning() const { return m_running.load(); }

signals:
    void aiConfigChanged();
    void transcriptChanged();
    void runningChanged();

private:
    void initDefaultProviders();
    void loadConfig();
    void saveConfig() const;
    void rebuildKeyRing(const std::string& providerId);
    std::shared_ptr<lab::ai::KeyRing> ringFor(const std::string& providerId) const;
    void appendRotationEvent(const std::string& fromLabel, const std::string& toLabel, const std::string& reason);

    QJsonObject sendChatTurn(const ProviderConfig& cfg,
                             const QJsonArray& messages,
                             const QJsonArray& toolSchemas,
                             QString& usedKeyLabel,
                             QString& errOut);

    std::unique_ptr<lab::ai::ISecretVault> m_vault;
    std::shared_ptr<lab::ai::IHttpTransport> m_transport;
    QString m_configPath;
    std::string m_activeProviderId = "google";
    std::map<std::string, ProviderConfig> m_providers;
    std::vector<std::string> m_providerOrder;
    std::map<std::string, std::shared_ptr<lab::ai::KeyRing>> m_rings;
    std::vector<lab::ai::RotationEvent> m_rotations;
    QJsonArray m_transcript;
    std::atomic<bool> m_cancelRequested{false};
    std::atomic<bool> m_running{false};
};

} // namespace lab3d
