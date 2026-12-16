#pragma once
// FirmwareBusManager — Gestor multi-instrumento de clientes de firmware real en lab_3d.exe.
// Administra instancias independientes por perfil (gds1202b, nanovna_h4, tinysa_ultra, hdg3000b)
// mapeadas a sus texturas LabScreenTextureData* y enruta controles 3D/MCP por prefijo.

#include "FirmwareBridgeClient.h"
#include "../firmware_host/instrument_profile.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QString>

#include <map>
#include <memory>

namespace lab3d {

class LabScreenTextureData;

class FirmwareBusManager : public QObject {
    Q_OBJECT
public:
    explicit FirmwareBusManager(QObject* parent = nullptr);
    ~FirmwareBusManager() override;

    void bindTexture(const QString& profileId, LabScreenTextureData* texture);
    FirmwareBridgeClient* clientFor(const QString& profileId);
    const FirmwareBridgeClient* clientFor(const QString& profileId) const;
    FirmwareBridgeClient* ensureClient(const QString& profileId);

    QJsonArray listProfilesJson() const;
    bool startProfile(const QString& profileId, quint16 port = 0, QString* errorOut = nullptr);
    bool connectProfile(const QString& profileId, const QString& host, quint16 port, QString* errorOut = nullptr);
    void stopProfile(const QString& profileId, bool stopRemoteDaemon = true);
    void stopAll();

    bool sendControl(const QString& profileId, const QString& controlName, int deltaSteps = 0, bool push = false);
    bool sendTouch(const QString& profileId, int x, int y, const QString& action = QStringLiteral("tap"));
    bool routeControlByPrefix(const QString& controlName, int deltaSteps = 0, bool push = false);
    bool sendCommandSync(const QString& profileId, const QString& command,
                         QString* outReply, QString* outError = nullptr, int timeoutMs = 12000);
    bool sendStimulus(const QString& profileId, const QJsonObject& stimulus);

    QJsonObject statusJson(const QString& profileId) const;
    QJsonObject allStatusJson() const;

signals:
    void profileFrameUpdated(const QString& profileId, const QImage& frame);
    void profileStatusChanged(const QString& profileId);

private:
    static QString normalizeProfile(const QString& id);
    static QString profileForControlPrefix(const QString& controlName);

    std::map<QString, FirmwareBridgeClient*> m_clients;
    std::map<QString, LabScreenTextureData*> m_textures;
};

} // namespace lab3d
