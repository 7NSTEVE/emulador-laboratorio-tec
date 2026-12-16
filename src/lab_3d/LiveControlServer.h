#pragma once
// Puente de control 100 % MCP (interno + externo) embebido en lab_3d.exe.
// Escucha exclusivamente en 127.0.0.1 (loopback) con JSON-RPC 2.0 MCP (/mcp, /rpc, /health)
// y comparte exactamente el mismo registro de herramientas con el agente IA interno.

#include "AiAgentManager.h"
#include "LabBridge.h"
#include "ManifestLoader.h"

#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QQuickWindow>
#include <QTcpServer>
#include <QTcpSocket>

namespace lab3d {

class LiveControlServer : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool mcpListening READ isListening NOTIFY serverStatusChanged)
    Q_PROPERTY(int mcpPort READ portInt NOTIFY serverStatusChanged)
    Q_PROPERTY(QString mcpUrl READ endpointUrl NOTIFY serverStatusChanged)
    Q_PROPERTY(int mcpCallCount READ totalCalls NOTIFY serverStatusChanged)
    Q_PROPERTY(QString mcpLastCall READ lastCallSummary NOTIFY serverStatusChanged)
    Q_PROPERTY(int mcpToolCount READ toolCount CONSTANT)
    Q_PROPERTY(QString mcpClientSnippet READ mcpClientSnippet NOTIFY serverStatusChanged)
    Q_PROPERTY(QString activeAiProvider READ activeAiProvider NOTIFY aiChanged)
    Q_PROPERTY(QString vaultBackend READ vaultBackend CONSTANT)
    Q_PROPERTY(QVariantList aiProviders READ aiProviders NOTIFY aiChanged)
    Q_PROPERTY(QVariantList activeKeyRing READ activeKeyRing NOTIFY aiChanged)
    Q_PROPERTY(QVariantList aiTranscript READ aiTranscript NOTIFY aiChanged)
    Q_PROPERTY(bool aiRunning READ aiRunning NOTIFY aiChanged)
    Q_PROPERTY(QVariantMap lastAiDiff READ lastAiDiff NOTIFY aiChanged)
    Q_PROPERTY(bool hasAiUndoSnapshot READ hasAiUndoSnapshot NOTIFY aiChanged)
    Q_PROPERTY(QStringList aiHighlightedIds READ aiHighlightedIds NOTIFY aiChanged)
public:
    LiveControlServer(LabBridge* bridge,
                      AiAgentManager* aiManager,
                      const ValidatedAssets* assets,
                      QObject* parent = nullptr);
    ~LiveControlServer() override;

    void setWindow(QQuickWindow* win) { m_window = win; }

    bool start(quint16 preferredPort = 18421);
    void stop();

    bool isListening() const { return m_server && m_server->isListening(); }
    quint16 port() const { return m_port; }
    int portInt() const { return static_cast<int>(m_port); }
    QString endpointUrl() const;
    QString discoveryFilePath() const { return m_discoveryPath; }
    int totalCalls() const { return m_callCount; }
    QString lastCallSummary() const { return m_lastCallSummary; }
    int toolCount() const { return toolSchemas().size(); }
    QString mcpClientSnippet() const;
    QString activeAiProvider() const { return m_ai ? m_ai->activeProviderId() : QString(); }
    QString vaultBackend() const { return m_ai ? m_ai->vaultBackendName() : QString("none"); }
    QVariantList aiProviders() const { return m_ai ? m_ai->listProvidersVariant() : QVariantList{}; }
    QVariantList activeKeyRing() const { return m_ai ? m_ai->keyRingStatusVariant(activeAiProvider()) : QVariantList{}; }
    QVariantList aiTranscript() const { return m_ai ? m_ai->transcriptVariant() : QVariantList{}; }
    bool aiRunning() const { return m_ai && m_ai->isAgentRunning(); }
    QVariantMap lastAiDiff() const { return m_lastAiDiff; }
    bool hasAiUndoSnapshot() const { return !m_preAiBenchJson.isEmpty(); }
    QStringList aiHighlightedIds() const { return m_aiHighlightedIds; }
    QString authToken() const { return m_authToken; }

    Q_INVOKABLE QVariantList keyRingForProvider(const QString& providerId) const;
    Q_INVOKABLE QVariantMap configureAiProvider(const QString& id, const QString& baseUrl,
                                                const QString& model, const QString& strategy, bool setActive);
    Q_INVOKABLE QVariantMap addAiApiKey(const QString& providerId, const QString& label, const QString& rawKey);
    Q_INVOKABLE QVariantMap removeAiApiKey(const QString& providerId, const QString& label);
    Q_INVOKABLE void resetAiKeyCooldowns(const QString& providerId);
    Q_INVOKABLE QVariantMap runInternalAiPrompt(const QString& prompt, const QString& providerId = {});
    Q_INVOKABLE QVariantMap revertLastAiChange();
    Q_INVOKABLE void clearAiHighlight();
    Q_INVOKABLE void cancelAiPrompt();
    Q_INVOKABLE void clearAiTranscript();
    Q_INVOKABLE void copyMcpSnippetToClipboard();

    // Registro único de herramientas MCP (usado tanto por MCP externo como por agente IA interno)
    QJsonArray toolSchemas() const;
    QJsonObject executeTool(const QString& name, const QJsonObject& args, bool& ok);
    QJsonObject handleJsonRpc(const QJsonObject& req);

signals:
    void serverStatusChanged();
    void aiChanged();
    void toolExecuted(const QString& toolName, bool ok, const QString& summary);

private slots:
    void onNewConnection();
    void onSocketReadyRead();
    void onSocketDisconnected();

private:
    void writeDiscoveryFile();
    void removeDiscoveryFile();
    void sendHttpResponse(QTcpSocket* sock, int statusCode, const QByteArray& statusText,
                          const QByteArray& contentType, const QByteArray& body);
    QJsonObject buildStateSnapshot() const;

    LabBridge* m_bridge = nullptr;
    AiAgentManager* m_ai = nullptr;
    const ValidatedAssets* m_assets = nullptr;
    QQuickWindow* m_window = nullptr;
    QTcpServer* m_server = nullptr;
    quint16 m_port = 0;
    QString m_discoveryPath;
    QString m_authToken;
    int m_callCount = 0;
    QString m_lastCallSummary;
    QHash<QTcpSocket*, QByteArray> m_buffers;
    QString m_preAiBenchJson;
    QVariantMap m_lastAiDiff;
    QStringList m_aiHighlightedIds;
};

} // namespace lab3d
