#pragma once
// NanoVnaBridgeDaemon — Host loopback daemon running the unmodified official
// NanoVNA-H4 (STM32F303CCT6, DiSlord/NanoVNA-D v1.2.46) firmware natively on
// Windows x64 inside qemu-system-arm.exe (-M nanovna-h4), reusing firmware_host_core.

#include "firmware_host/firmware_host_core.h"
#include "firmware_host/firmware_runner.h"

#include <QElapsedTimer>
#include <QJsonObject>
#include <QObject>
#include <QProcess>
#include <QString>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>

#include <unordered_map>

namespace lab::firmware {

class NanoVnaBridgeDaemon : public IFirmwareRunner {
    Q_OBJECT
public:
    struct Config {
        QString host = QStringLiteral("127.0.0.1");
        quint16 port = 48770;
        bool watchStdin = false;
        QString qemuExe;
        QString firmwareBin;
    };

    explicit NanoVnaBridgeDaemon(const Config &cfg, QObject *parent = nullptr);
    ~NanoVnaBridgeDaemon() override;

    QString profileId() const override { return QStringLiteral("nanovna_h4"); }
    QSize lcdSize() const override { return QSize(480, 320); }
    bool start(QString *errOut = nullptr) override;
    void shutdown() override;
    bool isVmReady() const override { return m_vmReady; }
    QJsonObject statusJson() override { return buildStatusObject(); }

private:
    bool launchQemu(QString *errOut);
    void probeVmReady();
    void onNewClient();
    void onClientReadyRead(QTcpSocket *sock);
    void handleRequest(QTcpSocket *sock, const QByteArray &line);
    QString sendCtl(const QString &cmd, int timeoutMs = 2000);
    QString sendShell(const QString &cmd, int timeoutMs = 2500, bool *completeOut = nullptr);
    QJsonObject buildStatusObject();

    Config m_cfg;
    QTcpServer m_server;
    std::unordered_map<QTcpSocket *, QByteArray> m_clientRx;

    QProcess *m_qemu = nullptr;
    Win32JobGuard m_job;
    Win32ShmFramebuffer m_shm;
    SyncTcpChannel m_ctl;
    SyncTcpChannel m_cdc;
    QTimer m_probeTimer;
    QElapsedTimer m_bootTimer;
    StdinWatcher *m_stdinWatcher = nullptr;

    QByteArray m_bootBanner;
    bool m_shellPromptSeen = false;
    bool m_vmReady = false;
    QString m_version;
    QString m_lastError;
    quint64 m_frameSeq = 0;
    quint64 m_lcdPx = 0;
    quint64 m_i2sIrqs = 0;
    double m_freqHz = 0.0;
};

} // namespace lab::firmware
