#pragma once
// Opt-in loopback client & native Windows launcher for the GDS-1000B QEMU firmware VM.
// Architectural design notes:
//   - Strictly opt-in (disabled by default; never alters native C++ ScreenRenderer when off).
//   - Connects exclusively to loopback addresses (127.0.0.1 / localhost / ::1).
//   - Uses zero-copy Win32 shared memory for 800x480 LCD frames when available, with TCP GDSF fallback.

#include "../firmware_host/instrument_profile.h"

#include <QByteArray>
#include <QElapsedTimer>
#include <QImage>
#include <QJsonObject>
#include <QObject>
#include <QProcess>
#include <QQueue>
#include <QString>
#include <QTcpSocket>
#include <QTimer>

namespace lab3d {

class FirmwareBridgeClient : public QObject {
    Q_OBJECT
public:
    explicit FirmwareBridgeClient(QObject* parent = nullptr);
    ~FirmwareBridgeClient() override;

    void setProfile(const lab::firmware::InstrumentFirmwareProfile& profile);
    QString profileId() const { return m_profileId; }
    QSize lcdSize() const { return QSize(m_fbW, m_fbH); }

    bool connectToBridge(const QString& host, quint16 port);
    bool startLocalVm(quint16 preferredPort = 18430);
    void disconnectAndStop(bool stopRemoteDaemon = false);

    bool sendButton(const QString& controlName);
    bool sendTouch(int x, int y, const QString& action = QStringLiteral("tap"));
    bool sendKnob(const QString& controlName, int deltaSteps);
    bool sendKnobPush(const QString& controlName);
    bool sendDut(const QString& spec);
    bool sendStimulus(const QJsonObject& stimulus);
    QJsonObject pullActuatorState(int timeoutMs = 2000);
    bool sendScpiSync(const QString& command, QString* outReply, QString* outError = nullptr, int timeoutMs = 12000);
    bool sendShellSync(const QString& command, QString* outReply, QString* outError = nullptr, int timeoutMs = 12000) {
        return sendScpiSync(command, outReply, outError, timeoutMs);
    }
    bool sendScaleSync(double vdiv1, double vdiv2, double sdiv, bool ch2On);
    bool sendScreenWaveform(int ch, double freqHz, const QByteArray& adcSamples);
    bool requestStatusNow();

    bool isConnected() const { return m_socket && m_socket->state() == QAbstractSocket::ConnectedState; }
    bool isVmReady() const { return m_vmReady; }
    bool isLocalVmRunning() const { return m_vmProcess && m_vmProcess->state() != QProcess::NotRunning; }
    bool hasLiveFrame() const { return isConnected() && m_vmReady && !m_latestFrame.isNull(); }

    QString stateText() const { return m_stateText; }
    QString badgeText() const { return hasLiveFrame() ? (m_displayName + QStringLiteral(" (externo)")) : QString(); }
    QString host() const { return m_host; }
    quint16 port() const { return m_port; }
    QString lastError() const { return m_lastError; }
    int framesReceived() const { return m_framesReceived; }
    double fps() const { return m_fps; }
    QImage latestFrame() const { return m_latestFrame; }
    QJsonObject remoteStatus() const { return m_remoteStatus; }

    QJsonObject statusJson() const;

signals:
    void frameUpdated(const QImage& frame);
    void frameCleared();
    void vmBecameReady();
    void statusChanged();

private slots:
    void onSocketConnected();
    void onSocketDisconnected();
    void onSocketReadyRead();
    void onSocketError(QAbstractSocket::SocketError err);
    void onPollTick();
    void onReconnectTick();
    void onVmStdoutReady();
    void onVmStderrReady();
    void onVmFinished(int exitCode, QProcess::ExitStatus exitStatus);

private:
    enum class CmdKind {
        None,
        Status,
        Frame,
        RenderShm,
        Button,
        Knob,
        Sync,
        Screen,
        Quit,
    };

    struct PendingCmd {
        CmdKind kind = CmdKind::None;
        QByteArray wireLine;
        int channel = -1; // used for coalescing Screen updates per channel
    };

    static bool isLoopbackHost(const QString& host);
    void enqueueCommand(const PendingCmd& cmd, bool prioritize = false);
    void pumpNextCommand();
    void handleJsonLine(const QByteArray& line);
    void handleRenderShmLine(const QByteArray& line);
    void tryAttachSharedMemory(const QString& shmName);
    void detachSharedMemory();
    void setState(const QString& newState, const QString& err = {});
    void resetFrameState();

    QTcpSocket* m_socket = nullptr;
    QProcess* m_vmProcess = nullptr;
    QTimer m_pollTimer;
    QTimer m_reconnectTimer;

    QString m_host = QStringLiteral("127.0.0.1");
    quint16 m_port = 18430;
    QString m_stateText = QStringLiteral("off");
    QString m_lastError;
    bool m_vmReady = false;
    bool m_wantConnected = false;
    int m_reconnectAttempts = 0;

    QQueue<PendingCmd> m_queue;
    PendingCmd m_inFlight;
    QByteArray m_rxBuf;
    QByteArray m_vmStdoutBuf;

    QImage m_latestFrame;
    QJsonObject m_remoteStatus;
    int m_framesReceived = 0;
    int m_fpsWindowFrames = 0;
    double m_fps = 0.0;
    QElapsedTimer m_fpsTimer;
    QElapsedTimer m_lastStatusPoll;
    QString m_profileId = QStringLiteral("gds1202b");
    QString m_displayName = QStringLiteral("GDS-1202B Firmware VM");
    lab::firmware::CommandTransport m_transport = lab::firmware::CommandTransport::UartScpi;
    int m_fbW = 800;
    int m_fbH = 480;
    bool isJsonProtocol() const { return m_transport == lab::firmware::CommandTransport::UsbCdcShell; }
    quint32 fbRgbBytes() const { return static_cast<quint32>(m_fbW * m_fbH * 3); }

    QString m_shmName;
    void* m_shmHandle = nullptr;
    const unsigned char* m_shmPtr = nullptr;
};

using InstrumentFirmwareClient = FirmwareBridgeClient;

} // namespace lab3d
