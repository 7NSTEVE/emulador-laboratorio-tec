#include "FirmwareBusManager.h"
#include "LabBridge.h"

#include <QImage>

namespace lab3d {

FirmwareBusManager::FirmwareBusManager(QObject* parent) : QObject(parent) {}

FirmwareBusManager::~FirmwareBusManager() {
    stopAll();
}

QString FirmwareBusManager::normalizeProfile(const QString& id) {
    return id.trimmed().toLower();
}

QString FirmwareBusManager::profileForControlPrefix(const QString& controlName) {
    const QString up = controlName.trimmed().toUpper();
    if (up.startsWith(QLatin1String("GDS_"))) return QStringLiteral("gds1202b");
    if (up.startsWith(QLatin1String("VNA_"))) return QStringLiteral("nanovna_h4");
    if (up.startsWith(QLatin1String("SA_"))) return QStringLiteral("tinysa_ultra");
    if (up.startsWith(QLatin1String("HAN_"))) return QStringLiteral("hdg3000b");
    if (up.startsWith(QLatin1String("GDM_"))) return QStringLiteral("gdm8341");
    if (up.startsWith(QLatin1String("GPE_"))) return QStringLiteral("gpe2323");
    return {};
}

void FirmwareBusManager::bindTexture(const QString& profileId, LabScreenTextureData* texture) {
    const QString pid = normalizeProfile(profileId);
    if (pid.isEmpty()) return;
    m_textures[pid] = texture;
}

FirmwareBridgeClient* FirmwareBusManager::clientFor(const QString& profileId) {
    auto it = m_clients.find(normalizeProfile(profileId));
    return it != m_clients.end() ? it->second : nullptr;
}

const FirmwareBridgeClient* FirmwareBusManager::clientFor(const QString& profileId) const {
    auto it = m_clients.find(normalizeProfile(profileId));
    return it != m_clients.end() ? it->second : nullptr;
}

FirmwareBridgeClient* FirmwareBusManager::ensureClient(const QString& profileId) {
    const QString pid = normalizeProfile(profileId);
    if (auto* existing = clientFor(pid)) return existing;
    const auto prof = lab::firmware::findInstrumentProfile(pid);
    if (!prof.has_value()) return nullptr;
    auto* cli = new FirmwareBridgeClient(this);
    cli->setProfile(*prof);
    connect(cli, &FirmwareBridgeClient::frameUpdated, this, [this, pid](const QImage& img) {
        if (auto tit = m_textures.find(pid); tit != m_textures.end() && tit->second) {
            tit->second->updateFromImage(img);
        }
        emit profileFrameUpdated(pid, img);
    });
    connect(cli, &FirmwareBridgeClient::statusChanged, this, [this, pid]() {
        emit profileStatusChanged(pid);
    });
    m_clients[pid] = cli;
    return cli;
}

QJsonArray FirmwareBusManager::listProfilesJson() const {
    QJsonArray arr;
    for (const auto& p : lab::firmware::allInstrumentProfiles()) {
        const auto* cli = clientFor(p.id);
        arr.append(QJsonObject{
            {QStringLiteral("id"), p.id},
            {QStringLiteral("display_name"), p.displayName},
            {QStringLiteral("lcd_w"), p.lcdSize.width()},
            {QStringLiteral("lcd_h"), p.lcdSize.height()},
            {QStringLiteral("default_port"), static_cast<int>(p.defaultPort)},
            {QStringLiteral("runnable"), p.isRunnable()},
            {QStringLiteral("blocked_reason"), p.blockedReason},
            {QStringLiteral("connected"), cli ? cli->isConnected() : false},
            {QStringLiteral("vm_ready"), cli ? cli->isVmReady() : false},
            {QStringLiteral("state"), cli ? cli->stateText() : QStringLiteral("off")},
        });
    }
    return arr;
}

bool FirmwareBusManager::startProfile(const QString& profileId, quint16 port, QString* errorOut) {
    const QString pid = normalizeProfile(profileId);
    const auto prof = lab::firmware::findInstrumentProfile(pid);
    if (!prof.has_value()) {
        if (errorOut) *errorOut = QStringLiteral("Perfil de firmware desconocido: ") + profileId;
        return false;
    }
    if (!prof->isRunnable()) {
        if (errorOut) *errorOut = prof->blockedReason;
        return false;
    }
    auto* cli = ensureClient(pid);
    if (!cli) return false;
    const quint16 targetPort = (port > 0) ? port : prof->defaultPort;
    const bool ok = cli->startLocalVm(targetPort);
    if (!ok && errorOut) *errorOut = cli->lastError();
    return ok;
}

bool FirmwareBusManager::connectProfile(const QString& profileId, const QString& host, quint16 port, QString* errorOut) {
    const QString pid = normalizeProfile(profileId);
    auto* cli = ensureClient(pid);
    if (!cli) {
        if (errorOut) *errorOut = QStringLiteral("Perfil desconocido: ") + profileId;
        return false;
    }
    const bool ok = cli->connectToBridge(host, port);
    if (!ok && errorOut) *errorOut = cli->lastError();
    return ok;
}

void FirmwareBusManager::stopProfile(const QString& profileId, bool stopRemoteDaemon) {
    if (auto* cli = clientFor(profileId)) {
        cli->disconnectAndStop(stopRemoteDaemon);
    }
}

void FirmwareBusManager::stopAll() {
    for (auto& [_, cli] : m_clients) {
        if (cli) cli->disconnectAndStop(true);
    }
}

bool FirmwareBusManager::sendControl(const QString& profileId, const QString& controlName, int deltaSteps, bool push) {
    auto* cli = clientFor(profileId);
    if (!cli || !cli->isConnected()) return false;
    if (deltaSteps != 0) return cli->sendKnob(controlName, deltaSteps);
    if (push) return cli->sendKnobPush(controlName);
    return cli->sendButton(controlName);
}

bool FirmwareBusManager::sendTouch(const QString& profileId, int x, int y, const QString& action) {
    auto* cli = clientFor(profileId);
    if (!cli || !cli->isConnected()) return false;
    return cli->sendTouch(x, y, action);
}

bool FirmwareBusManager::routeControlByPrefix(const QString& controlName, int deltaSteps, bool push) {
    const QString pid = profileForControlPrefix(controlName);
    if (pid.isEmpty()) return false;
    auto* cli = clientFor(pid);
    if (!cli || !cli->isConnected() || !cli->isVmReady()) return false;
    return sendControl(pid, controlName, deltaSteps, push);
}

bool FirmwareBusManager::sendCommandSync(const QString& profileId, const QString& command,
                                         QString* outReply, QString* outError, int timeoutMs) {
    auto* cli = clientFor(profileId);
    if (!cli || !cli->isConnected()) {
        if (outError) *outError = QStringLiteral("Perfil '%1' no conectado").arg(profileId);
        return false;
    }
    return cli->sendScpiSync(command, outReply, outError, timeoutMs);
}

bool FirmwareBusManager::sendStimulus(const QString& profileId, const QJsonObject& stimulus) {
    auto* cli = clientFor(profileId);
    if (!cli || !cli->isConnected()) return false;
    return cli->sendStimulus(stimulus);
}

QJsonObject FirmwareBusManager::statusJson(const QString& profileId) const {
    const QString pid = normalizeProfile(profileId);
    if (const auto* cli = clientFor(pid)) {
        return cli->statusJson();
    }
    const auto prof = lab::firmware::findInstrumentProfile(pid);
    return QJsonObject{
        {QStringLiteral("profile"), pid},
        {QStringLiteral("known"), prof.has_value()},
        {QStringLiteral("runnable"), prof ? prof->isRunnable() : false},
        {QStringLiteral("connected"), false},
        {QStringLiteral("vm_ready"), false},
        {QStringLiteral("state"), QStringLiteral("off")},
        {QStringLiteral("blocked_reason"), prof ? prof->blockedReason : QStringLiteral("Perfil desconocido")},
    };
}

QJsonObject FirmwareBusManager::allStatusJson() const {
    QJsonObject out;
    QJsonObject map;
    for (const auto& p : lab::firmware::allInstrumentProfiles()) {
        map[p.id] = statusJson(p.id);
    }
    out[QStringLiteral("profiles")] = map;
    out[QStringLiteral("active_count")] = static_cast<int>(m_clients.size());
    return out;
}

} // namespace lab3d
