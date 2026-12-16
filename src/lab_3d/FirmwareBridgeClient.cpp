#include "FirmwareBridgeClient.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QHostAddress>
#include <QJsonDocument>
#include <QRegularExpression>
#include <algorithm>
#include <cstring>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace lab3d {

namespace {

constexpr int kMaxFrameDim = 1920;
constexpr quint32 kMaxFrameBytes = 8u * 1024u * 1024u;
constexpr int kFbW = 800;
constexpr int kFbH = 480;
constexpr quint32 kFbRgbBytes = static_cast<quint32>(kFbW * kFbH * 3);
constexpr int kPollIntervalMs = 16;     // up to ~60 FPS via zero-copy Win32 shared memory
constexpr int kStatusIntervalMs = 300;  // status poll while booting / telemetry refresh
constexpr int kMaxQueueSize = 64;

quint32 readLeU32(const char* p) {
    return (static_cast<quint32>(static_cast<unsigned char>(p[0]))      ) |
           (static_cast<quint32>(static_cast<unsigned char>(p[1])) <<  8) |
           (static_cast<quint32>(static_cast<unsigned char>(p[2])) << 16) |
           (static_cast<quint32>(static_cast<unsigned char>(p[3])) << 24);
}

} // namespace

FirmwareBridgeClient::FirmwareBridgeClient(QObject* parent) : QObject(parent) {
    m_socket = new QTcpSocket(this);
    connect(m_socket, &QTcpSocket::connected, this, &FirmwareBridgeClient::onSocketConnected);
    connect(m_socket, &QTcpSocket::disconnected, this, &FirmwareBridgeClient::onSocketDisconnected);
    connect(m_socket, &QTcpSocket::readyRead, this, &FirmwareBridgeClient::onSocketReadyRead);
    connect(m_socket, &QTcpSocket::errorOccurred, this, &FirmwareBridgeClient::onSocketError);

    m_pollTimer.setInterval(kPollIntervalMs);
    connect(&m_pollTimer, &QTimer::timeout, this, &FirmwareBridgeClient::onPollTick);

    m_reconnectTimer.setInterval(350);
    connect(&m_reconnectTimer, &QTimer::timeout, this, &FirmwareBridgeClient::onReconnectTick);
}

FirmwareBridgeClient::~FirmwareBridgeClient() {
    disconnectAndStop(isLocalVmRunning());
}

bool FirmwareBridgeClient::isLoopbackHost(const QString& host) {
    const QString h = host.trimmed().toLower();
    if (h == "127.0.0.1" || h == "localhost" || h == "::1" || h == "[::1]") {
        return true;
    }
    QHostAddress addr;
    return addr.setAddress(h) && addr.isLoopback();
}

void FirmwareBridgeClient::setState(const QString& newState, const QString& err) {
    const bool changed = (m_stateText != newState) || (!err.isEmpty() && m_lastError != err);
    m_stateText = newState;
    if (!err.isEmpty()) {
        m_lastError = err;
    } else if (newState == "live" || newState == "off") {
        m_lastError.clear();
    }
    if (changed) {
        emit statusChanged();
    }
}

void FirmwareBridgeClient::detachSharedMemory() {
#ifdef _WIN32
    if (m_shmPtr) {
        UnmapViewOfFile(m_shmPtr);
        m_shmPtr = nullptr;
    }
    if (m_shmHandle) {
        CloseHandle(static_cast<HANDLE>(m_shmHandle));
        m_shmHandle = nullptr;
    }
#else
    m_shmPtr = nullptr;
    m_shmHandle = nullptr;
#endif
    m_shmName.clear();
}

void FirmwareBridgeClient::setProfile(const lab::firmware::InstrumentFirmwareProfile& profile) {
    detachSharedMemory();
    m_profileId = profile.id;
    m_displayName = profile.displayName;
    m_transport = profile.transport;
    if (profile.lcdSize.width() > 0 && profile.lcdSize.height() > 0) {
        m_fbW = profile.lcdSize.width();
        m_fbH = profile.lcdSize.height();
    }
    m_port = profile.defaultPort;
    emit statusChanged();
}

void FirmwareBridgeClient::tryAttachSharedMemory(const QString& shmName) {
#ifdef _WIN32
    if (shmName.isEmpty() || !isLoopbackHost(m_host)) return;
    if (m_shmPtr && m_shmName == shmName) return;
    detachSharedMemory();
    HANDLE h = OpenFileMappingA(FILE_MAP_READ, FALSE, shmName.toLatin1().constData());
    if (!h) return;
    const void* p = MapViewOfFile(h, FILE_MAP_READ, 0, 0, fbRgbBytes());
    if (!p) {
        CloseHandle(h);
        return;
    }
    m_shmHandle = h;
    m_shmPtr = static_cast<const unsigned char*>(p);
    m_shmName = shmName;
#else
    Q_UNUSED(shmName);
#endif
}

void FirmwareBridgeClient::resetFrameState() {
    detachSharedMemory();
    const bool hadFrame = !m_latestFrame.isNull();
    m_latestFrame = QImage();
    m_vmReady = false;
    m_framesReceived = 0;
    m_fpsWindowFrames = 0;
    m_fps = 0.0;
    m_queue.clear();
    m_inFlight = PendingCmd{};
    m_rxBuf.clear();
    if (hadFrame) {
        emit frameCleared();
    }
}

bool FirmwareBridgeClient::connectToBridge(const QString& host, quint16 port) {
    if (!isLoopbackHost(host) || port == 0) {
        setState("error", QStringLiteral("Solo se permiten conexiones loopback (127.0.0.1 / localhost)"));
        return false;
    }
    m_host = host.trimmed();
    m_port = port;
    m_wantConnected = true;
    m_reconnectAttempts = 0;
    m_reconnectTimer.stop();
    m_pollTimer.stop();
    resetFrameState();

    if (m_socket->state() != QAbstractSocket::UnconnectedState) {
        m_socket->abort();
    }
    setState("connecting");
    m_socket->connectToHost(m_host, m_port);
    return true;
}

bool FirmwareBridgeClient::startLocalVm(quint16 preferredPort) {
    if (isLocalVmRunning() && isConnected()) {
        return true;
    }
    disconnectAndStop(true);

    m_host = QStringLiteral("127.0.0.1");
    m_port = preferredPort > 0 ? preferredPort : 18430;
    m_wantConnected = true;
    m_reconnectAttempts = 0;
    m_vmStdoutBuf.clear();

    m_vmProcess = new QProcess(this);
    connect(m_vmProcess, &QProcess::readyReadStandardOutput, this, &FirmwareBridgeClient::onVmStdoutReady);
    connect(m_vmProcess, &QProcess::readyReadStandardError, this, &FirmwareBridgeClient::onVmStderrReady);
    connect(m_vmProcess, qOverload<int, QProcess::ExitStatus>(&QProcess::finished),
            this, &FirmwareBridgeClient::onVmFinished);

    const QString exeDir = QCoreApplication::applicationDirPath();
    QString daemonExe;
    const QStringList candidates{
        qEnvironmentVariable("GDS_BRIDGE_DAEMON_EXE"),
        QDir(exeDir).filePath(QStringLiteral("gds_bridge_daemon.exe")),
        QDir(exeDir).filePath(QStringLiteral("../build/gds_bridge_daemon.exe")),
        QDir(exeDir).filePath(QStringLiteral("gds_vm/gds_bridge_daemon.exe")),
    };
    for (const QString& c : candidates) {
        if (!c.isEmpty() && QFileInfo::exists(c)) {
            daemonExe = QFileInfo(c).absoluteFilePath();
            break;
        }
    }
    if (daemonExe.isEmpty()) {
        const QString err = QStringLiteral("No se encontro gds_bridge_daemon.exe junto a lab_3d.exe");
        m_vmProcess->deleteLater();
        m_vmProcess = nullptr;
        m_wantConnected = false;
        setState("error", err);
        return false;
    }

    QStringList args{
        QStringLiteral("--host"), QStringLiteral("127.0.0.1"),
        QStringLiteral("--port"), QString::number(m_port),
        QStringLiteral("--watch-stdin"),
    };
    if (!m_profileId.isEmpty() && m_profileId != QLatin1String("gds1202b")) {
        args << QStringLiteral("--profile") << m_profileId;
    }
    setState("starting");
    m_vmProcess->start(daemonExe, args, QIODevice::ReadWrite);
    if (!m_vmProcess->waitForStarted(3000)) {
        const QString err = QStringLiteral("No se pudo iniciar gds_bridge_daemon.exe: ") + m_vmProcess->errorString();
        m_vmProcess->deleteLater();
        m_vmProcess = nullptr;
        m_wantConnected = false;
        setState("error", err);
        return false;
    }
    // Start probing TCP while native QEMU boots (also triggered immediately on GDS_BRIDGE_LISTENING)
    m_reconnectTimer.start();
    emit statusChanged();
    return true;
}

void FirmwareBridgeClient::disconnectAndStop(bool stopRemoteDaemon) {
    m_wantConnected = false;
    m_pollTimer.stop();
    m_reconnectTimer.stop();

    if (m_socket && m_socket->state() == QAbstractSocket::ConnectedState) {
        if (stopRemoteDaemon) {
            m_socket->write(isJsonProtocol() ? QByteArray("{\"cmd\":\"shutdown\"}\n") : QByteArray("QUIT\n"));
            m_socket->flush();
            m_socket->waitForBytesWritten(250);
            m_socket->waitForReadyRead(250);
        }
        m_socket->disconnectFromHost();
        if (m_socket->state() != QAbstractSocket::UnconnectedState) {
            m_socket->abort();
        }
    } else if (m_socket && m_socket->state() != QAbstractSocket::UnconnectedState) {
        m_socket->abort();
    }

    if (m_vmProcess) {
        disconnect(m_vmProcess, nullptr, this, nullptr);
        if (m_vmProcess->state() != QProcess::NotRunning) {
            m_vmProcess->closeWriteChannel(); // triggers --watch-stdin clean shutdown
            if (!m_vmProcess->waitForFinished(2500)) {
                m_vmProcess->terminate();
                if (!m_vmProcess->waitForFinished(1500)) {
                    m_vmProcess->kill();
                    m_vmProcess->waitForFinished(1000);
                }
            }
        }
        m_vmProcess->deleteLater();
        m_vmProcess = nullptr;
    }

    resetFrameState();
    m_remoteStatus = QJsonObject{};
    setState("off");
    emit statusChanged();
}

bool FirmwareBridgeClient::sendButton(const QString& controlName) {
    if (!isConnected() || controlName.trimmed().isEmpty()) return false;
    QString clean = controlName.trimmed();
    clean.replace('\r', ' ');
    clean.replace('\n', ' ');
    PendingCmd cmd;
    cmd.kind = CmdKind::Button;
    if (isJsonProtocol()) {
        const QJsonObject obj{{QStringLiteral("cmd"), QStringLiteral("press")}, {QStringLiteral("control"), clean}};
        cmd.wireLine = QJsonDocument(obj).toJson(QJsonDocument::Compact) + "\n";
    } else {
        cmd.wireLine = QByteArray("BTN ") + clean.toUtf8() + "\n";
    }
    enqueueCommand(cmd, true);
    return true;
}

bool FirmwareBridgeClient::sendTouch(int x, int y, const QString& action) {
    if (!isConnected()) return false;
    const int cx = std::clamp(x, 0, std::max(0, m_fbW - 1));
    const int cy = std::clamp(y, 0, std::max(0, m_fbH - 1));
    PendingCmd cmd;
    cmd.kind = CmdKind::Button;
    if (isJsonProtocol()) {
        const QJsonObject obj{
            {QStringLiteral("cmd"), QStringLiteral("touch")},
            {QStringLiteral("x"), cx},
            {QStringLiteral("y"), cy},
            {QStringLiteral("action"), action.trimmed().isEmpty() ? QStringLiteral("tap") : action.trimmed().toLower()},
        };
        cmd.wireLine = QJsonDocument(obj).toJson(QJsonDocument::Compact) + "\n";
    } else {
        cmd.wireLine = QStringLiteral("TOUCH %1 %2 1\n").arg(cx).arg(cy).toUtf8();
    }
    enqueueCommand(cmd, true);
    return true;
}

bool FirmwareBridgeClient::sendDut(const QString& spec) {
    if (!isConnected() || spec.trimmed().isEmpty()) return false;
    QString clean = spec.trimmed();
    clean.replace('\r', ' ');
    clean.replace('\n', ' ');
    PendingCmd cmd;
    cmd.kind = CmdKind::Sync;
    if (isJsonProtocol()) {
        const QJsonObject obj{{QStringLiteral("cmd"), QStringLiteral("dut")}, {QStringLiteral("spec"), clean}};
        cmd.wireLine = QJsonDocument(obj).toJson(QJsonDocument::Compact) + "\n";
    } else {
        cmd.wireLine = QByteArray("DUT ") + clean.toUtf8() + "\n";
    }
    enqueueCommand(cmd, true);
    return true;
}

bool FirmwareBridgeClient::sendStimulus(const QJsonObject& stimulus) {
    if (!isConnected()) return false;
    QJsonObject req = stimulus;
    req[QStringLiteral("cmd")] = QStringLiteral("stimulus");
    PendingCmd cmd;
    cmd.kind = CmdKind::Sync;
    cmd.wireLine = QJsonDocument(req).toJson(QJsonDocument::Compact) + "\n";
    enqueueCommand(cmd, false);
    return true;
}

QJsonObject FirmwareBridgeClient::pullActuatorState(int timeoutMs) {
    QJsonObject out{{QStringLiteral("ok"), false}};
    if (!isConnected() || !isLoopbackHost(m_host) || m_port == 0) {
        out[QStringLiteral("error")] = QStringLiteral("Bridge VM no conectado");
        return out;
    }
    QTcpSocket sock;
    sock.connectToHost(m_host, m_port);
    if (!sock.waitForConnected(std::min(1500, timeoutMs))) {
        out[QStringLiteral("error")] = sock.errorString();
        return out;
    }
    sock.write("{\"cmd\":\"actuators\"}\n");
    sock.flush();
    QByteArray rx;
    QElapsedTimer t;
    t.start();
    while (!rx.contains('\n') && t.elapsed() < timeoutMs) {
        if (!sock.waitForReadyRead(std::max(50, timeoutMs - static_cast<int>(t.elapsed())))) break;
        rx.append(sock.readAll());
    }
    sock.disconnectFromHost();
    const int nl = rx.indexOf('\n');
    const QJsonDocument doc = QJsonDocument::fromJson((nl >= 0) ? rx.left(nl).trimmed() : rx.trimmed());
    if (doc.isObject()) return doc.object();
    out[QStringLiteral("error")] = QStringLiteral("Respuesta actuators invalida");
    return out;
}

bool FirmwareBridgeClient::sendKnob(const QString& controlName, int deltaSteps) {
    if (!isConnected() || controlName.trimmed().isEmpty() || deltaSteps == 0) return false;
    QString clean = controlName.trimmed();
    clean.replace('\r', ' ');
    clean.replace('\n', ' ');
    PendingCmd cmd;
    cmd.kind = CmdKind::Knob;
    if (isJsonProtocol()) {
        QJsonObject req{{QStringLiteral("cmd"), QStringLiteral("press")},
                        {QStringLiteral("control"), clean},
                        {QStringLiteral("steps"), deltaSteps}};
        cmd.wireLine = QJsonDocument(req).toJson(QJsonDocument::Compact) + "\n";
    } else {
        cmd.wireLine = QByteArray("KNOB ") + clean.toUtf8() + " " + QByteArray::number(deltaSteps) + "\n";
    }
    enqueueCommand(cmd, true);
    return true;
}

bool FirmwareBridgeClient::sendKnobPush(const QString& controlName) {
    if (!isConnected() || controlName.trimmed().isEmpty()) return false;
    QString clean = controlName.trimmed();
    clean.replace('\r', ' ');
    clean.replace('\n', ' ');
    PendingCmd cmd;
    cmd.kind = CmdKind::Button;
    if (isJsonProtocol()) {
        QJsonObject req{{QStringLiteral("cmd"), QStringLiteral("press")},
                        {QStringLiteral("control"), clean},
                        {QStringLiteral("push"), true}};
        cmd.wireLine = QJsonDocument(req).toJson(QJsonDocument::Compact) + "\n";
    } else {
        cmd.wireLine = QByteArray("KNOBPUSH ") + clean.toUtf8() + "\n";
    }
    enqueueCommand(cmd, true);
    return true;
}

bool FirmwareBridgeClient::sendScpiSync(const QString& command, QString* outReply, QString* outError, int timeoutMs) {
    if (!isConnected() || !isLoopbackHost(m_host) || m_port == 0) {
        if (outError) *outError = QStringLiteral("Bridge VM no conectado (loopback requerido)");
        return false;
    }
    QString clean = command.trimmed();
    clean.replace('\r', ' ');
    clean.replace('\n', ' ');
    if (clean.isEmpty()) {
        if (outError) *outError = QStringLiteral("Comando SCPI vacío");
        return false;
    }
    QTcpSocket sock;
    sock.connectToHost(m_host, m_port);
    if (!sock.waitForConnected(std::min(2000, timeoutMs))) {
        if (outError) *outError = QStringLiteral("Error conectando canal SCPI loopback: ") + sock.errorString();
        return false;
    }
    QByteArray wire;
    if (isJsonProtocol()) {
        const QJsonObject req{
            {QStringLiteral("cmd"), QStringLiteral("shell")},
            {QStringLiteral("command"), clean},
            {QStringLiteral("timeout_ms"), timeoutMs},
        };
        wire = QJsonDocument(req).toJson(QJsonDocument::Compact) + "\n";
    } else {
        wire = QByteArray("SCPI ") + clean.toUtf8() + "\n";
    }
    sock.write(wire);
    sock.flush();
    if (sock.bytesToWrite() > 0 && !sock.waitForBytesWritten(1000)) {
        if (outError) *outError = QStringLiteral("Timeout enviando SCPI");
        return false;
    }
    QByteArray rx;
    QElapsedTimer timer;
    timer.start();
    while (!rx.contains('\n') && timer.elapsed() < timeoutMs) {
        if (!sock.waitForReadyRead(std::max(50, timeoutMs - static_cast<int>(timer.elapsed())))) break;
        rx.append(sock.readAll());
    }
    sock.disconnectFromHost();
    const int nl = rx.indexOf('\n');
    const QByteArray line = (nl >= 0) ? rx.left(nl).trimmed() : rx.trimmed();
    if (line.isEmpty()) {
        if (outError) *outError = QStringLiteral("Sin respuesta SCPI desde el puente VM");
        return false;
    }
    QJsonParseError perr{};
    const auto doc = QJsonDocument::fromJson(line, &perr);
    if (perr.error != QJsonParseError::NoError || !doc.isObject()) {
        if (outError) *outError = QStringLiteral("Respuesta JSON SCPI inválida");
        return false;
    }
    const auto obj = doc.object();
    if (!obj.value("ok").toBool()) {
        if (outError) *outError = obj.value("error").toString(QStringLiteral("error_scpi_remoto"));
        return false;
    }
    if (outReply) *outReply = obj.value("reply").toString();
    return true;
}

bool FirmwareBridgeClient::sendScaleSync(double vdiv1, double vdiv2, double sdiv, bool ch2On) {
    if (!isConnected()) return false;
    PendingCmd cmd;
    cmd.kind = CmdKind::Sync;
    cmd.wireLine = QByteArray("SYNC ")
                 + QByteArray::number(vdiv1, 'g', 6) + " "
                 + QByteArray::number(vdiv2, 'g', 6) + " "
                 + QByteArray::number(sdiv, 'g', 6) + " "
                 + (ch2On ? "1\n" : "0\n");
    enqueueCommand(cmd, false);
    return true;
}

bool FirmwareBridgeClient::sendScreenWaveform(int ch, double freqHz, const QByteArray& adcSamples) {
    if (!isConnected() || ch < 0 || ch > 3 || adcSamples.size() < 2) return false;
    PendingCmd cmd;
    cmd.kind = CmdKind::Screen;
    cmd.channel = ch;
    cmd.wireLine = QByteArray("SCREEN ") + QByteArray::number(ch) + " "
                 + QByteArray::number(freqHz, 'f', 3) + " "
                 + adcSamples.toHex() + "\n";
    enqueueCommand(cmd, false);
    return true;
}

bool FirmwareBridgeClient::requestStatusNow() {
    if (!isConnected()) return false;
    PendingCmd cmd;
    cmd.kind = CmdKind::Status;
    cmd.wireLine = isJsonProtocol() ? QByteArray("{\"cmd\":\"status\"}\n") : QByteArray("STATUS\n");
    enqueueCommand(cmd, false);
    return true;
}

void FirmwareBridgeClient::enqueueCommand(const PendingCmd& cmd, bool prioritize) {
    // Coalesce duplicate pending Frame / RenderShm / Status / Sync / per-channel Screen commands to avoid lag
    if (cmd.kind == CmdKind::Frame || cmd.kind == CmdKind::RenderShm || cmd.kind == CmdKind::Status) {
        if (m_inFlight.kind == cmd.kind) return;
        for (const auto& q : m_queue) {
            if (q.kind == cmd.kind) return;
        }
    } else if (cmd.kind == CmdKind::Sync) {
        for (int i = m_queue.size() - 1; i >= 0; --i) {
            if (m_queue[i].kind == CmdKind::Sync) {
                m_queue[i] = cmd;
                pumpNextCommand();
                return;
            }
        }
    } else if (cmd.kind == CmdKind::Screen) {
        for (int i = m_queue.size() - 1; i >= 0; --i) {
            if (m_queue[i].kind == CmdKind::Screen && m_queue[i].channel == cmd.channel) {
                m_queue[i] = cmd;
                pumpNextCommand();
                return;
            }
        }
    }

    if (m_queue.size() >= kMaxQueueSize) {
        // Drop oldest Frame / RenderShm request if queue saturated
        for (int i = 0; i < m_queue.size(); ++i) {
            if (m_queue[i].kind == CmdKind::Frame || m_queue[i].kind == CmdKind::RenderShm) {
                m_queue.removeAt(i);
                break;
            }
        }
    }

    if (prioritize) {
        m_queue.prepend(cmd);
    } else {
        m_queue.enqueue(cmd);
    }
    pumpNextCommand();
}

void FirmwareBridgeClient::pumpNextCommand() {
    if (!isConnected() || m_inFlight.kind != CmdKind::None || m_queue.isEmpty()) {
        return;
    }
    m_inFlight = m_queue.dequeue();
    m_socket->write(m_inFlight.wireLine);
}

void FirmwareBridgeClient::onSocketConnected() {
    m_reconnectTimer.stop();
    m_reconnectAttempts = 0;
    m_rxBuf.clear();
    m_inFlight = PendingCmd{};
    m_fpsTimer.start();
    m_lastStatusPoll.start();
    setState("booting");
    requestStatusNow();
    m_pollTimer.start();
    emit statusChanged();
}

void FirmwareBridgeClient::onSocketDisconnected() {
    m_pollTimer.stop();
    resetFrameState();
    if (m_wantConnected && isLocalVmRunning()) {
        setState("connecting");
        m_reconnectTimer.start();
    } else {
        m_wantConnected = false;
        setState("off");
    }
    emit statusChanged();
}

void FirmwareBridgeClient::onSocketError(QAbstractSocket::SocketError) {
    if (m_wantConnected && isLocalVmRunning() && m_reconnectAttempts < 60) {
        m_reconnectTimer.start();
        return;
    }
    const QString err = m_socket ? m_socket->errorString() : QStringLiteral("Error de socket");
    m_pollTimer.stop();
    m_reconnectTimer.stop();
    m_wantConnected = false;
    resetFrameState();
    setState("error", err);
    emit statusChanged();
}

void FirmwareBridgeClient::onReconnectTick() {
    if (!m_wantConnected) {
        m_reconnectTimer.stop();
        return;
    }
    if (isConnected()) {
        m_reconnectTimer.stop();
        return;
    }
    ++m_reconnectAttempts;
    if (m_reconnectAttempts > 80) {
        m_reconnectTimer.stop();
        m_wantConnected = false;
        setState("error", QStringLiteral("Timeout esperando respuesta del demonio %1 en 127.0.0.1:%2")
                                  .arg(m_displayName).arg(m_port));
        return;
    }
    if (m_socket->state() == QAbstractSocket::UnconnectedState) {
        m_socket->connectToHost(m_host, m_port);
    }
}

void FirmwareBridgeClient::onPollTick() {
    if (!isConnected()) return;
    if (!m_vmReady) {
        if (!m_lastStatusPoll.isValid() || m_lastStatusPoll.elapsed() >= kStatusIntervalMs) {
            m_lastStatusPoll.restart();
            requestStatusNow();
        }
        return;
    }
    PendingCmd fcmd;
    if (isJsonProtocol()) {
        if (m_shmPtr != nullptr) {
            fcmd.kind = CmdKind::RenderShm;
            fcmd.wireLine = QByteArray("{\"cmd\":\"frame\"}\n");
            enqueueCommand(fcmd, false);
        }
    } else if (m_shmPtr != nullptr) {
        fcmd.kind = CmdKind::RenderShm;
        fcmd.wireLine = QByteArray("RENDER\n");
        enqueueCommand(fcmd, false);
    } else {
        fcmd.kind = CmdKind::Frame;
        fcmd.wireLine = QByteArray("FRAME\n");
        enqueueCommand(fcmd, false);
    }

    if (!m_lastStatusPoll.isValid() || m_lastStatusPoll.elapsed() >= 2000) {
        m_lastStatusPoll.restart();
        requestStatusNow();
    }
}

void FirmwareBridgeClient::onSocketReadyRead() {
    if (!m_socket) return;
    m_rxBuf.append(m_socket->readAll());

    while (m_inFlight.kind != CmdKind::None) {
        if (m_inFlight.kind == CmdKind::Frame) {
            if (m_rxBuf.size() < 16) return;
            if (std::memcmp(m_rxBuf.constData(), "GDSF", 4) != 0) {
                setState("error", QStringLiteral("Encabezado GDSF inválido desde el puente de firmware"));
                m_socket->abort();
                return;
            }
            const quint32 w = readLeU32(m_rxBuf.constData() + 4);
            const quint32 h = readLeU32(m_rxBuf.constData() + 8);
            const quint32 sz = readLeU32(m_rxBuf.constData() + 12);
            if (w == 0 || h == 0 || w > static_cast<quint32>(kMaxFrameDim) ||
                h > static_cast<quint32>(kMaxFrameDim) || sz > kMaxFrameBytes) {
                setState("error", QStringLiteral("Dimensiones de frame inválidas (%1x%2, %3 B)").arg(w).arg(h).arg(sz));
                m_socket->abort();
                return;
            }
            if (static_cast<quint32>(m_rxBuf.size()) < 16u + sz) return;

            if (sz == w * h * 3u) {
                QImage img(static_cast<int>(w), static_cast<int>(h), QImage::Format_RGB888);
                const char* src = m_rxBuf.constData() + 16;
                const int rowBytes = static_cast<int>(w * 3u);
                for (int y = 0; y < static_cast<int>(h); ++y) {
                    std::memcpy(img.scanLine(y), src + y * rowBytes, static_cast<size_t>(rowBytes));
                }
                m_latestFrame = std::move(img);
                ++m_framesReceived;
                ++m_fpsWindowFrames;
                if (m_fpsTimer.elapsed() >= 1000) {
                    m_fps = static_cast<double>(m_fpsWindowFrames) * 1000.0 / std::max<qint64>(1, m_fpsTimer.elapsed());
                    m_fpsWindowFrames = 0;
                    m_fpsTimer.restart();
                }
                if (m_stateText != "live") {
                    setState("live");
                }
                emit frameUpdated(m_latestFrame);
            }
            m_rxBuf.remove(0, static_cast<int>(16u + sz));
            m_inFlight = PendingCmd{};
            pumpNextCommand();
        } else {
            const int nl = m_rxBuf.indexOf('\n');
            if (nl < 0) return;
            const QByteArray line = m_rxBuf.left(nl).trimmed();
            m_rxBuf.remove(0, nl + 1);
            const CmdKind finishedKind = m_inFlight.kind;
            m_inFlight = PendingCmd{};
            if (finishedKind == CmdKind::Status) {
                handleJsonLine(line);
            } else if (finishedKind == CmdKind::RenderShm) {
                handleRenderShmLine(line);
            }
            pumpNextCommand();
        }
    }
}

void FirmwareBridgeClient::handleRenderShmLine(const QByteArray& line) {
    const QJsonDocument doc = QJsonDocument::fromJson(line);
    if (!doc.isObject()) {
        detachSharedMemory();
        return;
    }
    const auto obj = doc.object();
    if (!obj.value("ok").toBool(false) || !m_shmPtr) {
        detachSharedMemory();
        return;
    }
    const int w = obj.value("w").toInt(obj.value("width").toInt(m_fbW));
    const int h = obj.value("h").toInt(obj.value("height").toInt(m_fbH));
    const quint32 expectedBytes = fbRgbBytes();
    const quint32 sz = static_cast<quint32>(obj.value("bytes").toInteger(expectedBytes));
    if (w != m_fbW || h != m_fbH || sz != expectedBytes) {
        detachSharedMemory();
        return;
    }
    QImage img(w, h, QImage::Format_RGB888);
    const int rowBytes = w * 3;
    for (int y = 0; y < h; ++y) {
        std::memcpy(img.scanLine(y), m_shmPtr + static_cast<size_t>(y) * static_cast<size_t>(rowBytes),
                    static_cast<size_t>(rowBytes));
    }
    m_latestFrame = std::move(img);
    ++m_framesReceived;
    ++m_fpsWindowFrames;
    if (m_fpsTimer.elapsed() >= 1000) {
        m_fps = static_cast<double>(m_fpsWindowFrames) * 1000.0 / std::max<qint64>(1, m_fpsTimer.elapsed());
        m_fpsWindowFrames = 0;
        m_fpsTimer.restart();
    }
    if (m_stateText != "live") {
        setState("live");
    }
    emit frameUpdated(m_latestFrame);
}

void FirmwareBridgeClient::handleJsonLine(const QByteArray& line) {
    const QJsonDocument doc = QJsonDocument::fromJson(line);
    if (!doc.isObject()) return;
    m_remoteStatus = doc.object();
    const QString shmName = m_remoteStatus.value("shm_name").toString();
    if (!shmName.isEmpty()) {
        tryAttachSharedMemory(shmName);
    }
    const bool readyNow = m_remoteStatus.value("ready").toBool(false)
                       || m_remoteStatus.value("vm_ready").toBool(false);
    const QString remErr = m_remoteStatus.value("error").toString();
    if (!remErr.isEmpty()) {
        setState("error", remErr);
        return;
    }
    if (readyNow && !m_vmReady) {
        m_vmReady = true;
        setState("live");
        emit vmBecameReady();
        // Immediately fetch first frame
        PendingCmd fcmd;
        if (isJsonProtocol()) {
            if (m_shmPtr != nullptr) {
                fcmd.kind = CmdKind::RenderShm;
                fcmd.wireLine = QByteArray("{\"cmd\":\"frame\"}\n");
                enqueueCommand(fcmd, true);
            }
        } else if (m_shmPtr != nullptr) {
            fcmd.kind = CmdKind::RenderShm;
            fcmd.wireLine = QByteArray("RENDER\n");
            enqueueCommand(fcmd, true);
        } else {
            fcmd.kind = CmdKind::Frame;
            fcmd.wireLine = QByteArray("FRAME\n");
            enqueueCommand(fcmd, true);
        }
    }
    emit statusChanged();
}

void FirmwareBridgeClient::onVmStdoutReady() {
    if (!m_vmProcess) return;
    m_vmStdoutBuf.append(m_vmProcess->readAllStandardOutput());
    int nl = -1;
    while ((nl = m_vmStdoutBuf.indexOf('\n')) >= 0) {
        const QString line = QString::fromUtf8(m_vmStdoutBuf.left(nl)).trimmed();
        m_vmStdoutBuf.remove(0, nl + 1);
        if (line.startsWith(QStringLiteral("GDS_BRIDGE_LISTENING ")) ||
            line.startsWith(QStringLiteral("NANOVNA_BRIDGE_LISTENING ")) ||
            line.startsWith(QStringLiteral("FIRMWARE_BRIDGE_LISTENING ") + m_profileId + QLatin1Char(' '))) {
            static const QRegularExpression re(QStringLiteral("127\\.0\\.0\\.1:(\\d+)"));
            const auto m = re.match(line);
            if (m.hasMatch()) {
                m_port = static_cast<quint16>(m.captured(1).toUInt());
            }
            if (!isConnected() && m_socket->state() == QAbstractSocket::UnconnectedState) {
                m_socket->connectToHost(m_host, m_port);
            }
        }
    }
}

void FirmwareBridgeClient::onVmStderrReady() {
    if (!m_vmProcess) return;
    const QString errTxt = QString::fromUtf8(m_vmProcess->readAllStandardError()).trimmed();
    if (errTxt.contains(QStringLiteral("GDS_BRIDGE_ERROR")) ||
        errTxt.contains(QStringLiteral("NANOVNA_BRIDGE_ERROR")) ||
        errTxt.contains(QStringLiteral("TINYSA_BRIDGE_ERROR")) ||
        errTxt.contains(QStringLiteral("FIRMWARE_HOST_ERROR")) ||
        errTxt.contains(QStringLiteral("FIRMWARE_HOST_BLOCKED"))) {
        setState("error", errTxt);
    }
}

void FirmwareBridgeClient::onVmFinished(int exitCode, QProcess::ExitStatus) {
    if (m_wantConnected) {
        setState("error", QStringLiteral("La VM %1 finalizó (código %2)").arg(m_displayName).arg(exitCode));
        m_wantConnected = false;
    }
    m_pollTimer.stop();
    m_reconnectTimer.stop();
    resetFrameState();
    emit statusChanged();
}

QJsonObject FirmwareBridgeClient::statusJson() const {
    QJsonObject o;
    o["profile"] = m_profileId;
    o["display_name"] = m_displayName;
    o["connected"] = isConnected();
    o["vm_ready"] = isVmReady();
    o["local_vm_running"] = isLocalVmRunning();
    o["has_live_frame"] = hasLiveFrame();
    o["state"] = m_stateText;
    o["badge"] = badgeText();
    o["host"] = m_host;
    o["port"] = static_cast<int>(m_port);
    o["frames_received"] = m_framesReceived;
    o["fps"] = m_fps;
    o["frame_transport"] = m_shmPtr ? QStringLiteral("win32-shm") : QStringLiteral("tcp-gdsf");
    o["frame_width"] = m_latestFrame.width();
    o["frame_height"] = m_latestFrame.height();
    o["last_error"] = m_lastError;
    if (!m_remoteStatus.isEmpty()) {
        o["remote"] = m_remoteStatus;
    }
    return o;
}

} // namespace lab3d
