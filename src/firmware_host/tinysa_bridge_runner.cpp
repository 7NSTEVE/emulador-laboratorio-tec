#include "firmware_host/tinysa_bridge_runner.h"

#include <QCoreApplication>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QThread>

#include <cstdio>

namespace lab::firmware {

TinySaBridgeDaemon::TinySaBridgeDaemon(const Config &cfg, QObject *parent)
    : IFirmwareRunner(parent), m_cfg(cfg) {
    connect(&m_server, &QTcpServer::newConnection, this, &TinySaBridgeDaemon::onNewClient);
    m_probeTimer.setInterval(120);
    connect(&m_probeTimer, &QTimer::timeout, this, &TinySaBridgeDaemon::probeVmReady);
}

TinySaBridgeDaemon::~TinySaBridgeDaemon() {
    shutdown();
}

bool TinySaBridgeDaemon::start(QString *errOut) {
    m_bootTimer.start();

    if (!m_server.listen(QHostAddress::LocalHost, m_cfg.port)) {
        if (errOut) *errOut = QStringLiteral("No se pudo escuchar en %1:%2: %3")
            .arg(m_cfg.host).arg(m_cfg.port).arg(m_server.errorString());
        return false;
    }
    m_cfg.port = m_server.serverPort();

    const QString shmName = QStringLiteral("Local\\LabFwFb_tinysa_ultra_%1").arg(m_cfg.port);
    if (!m_shm.create(shmName, 480, 320)) {
        if (errOut) *errOut = QStringLiteral("No se pudo crear memoria compartida Win32 %1").arg(shmName);
        return false;
    }

    if (!launchQemu(errOut)) {
        return false;
    }

    if (m_cfg.watchStdin) {
        m_stdinWatcher = new StdinWatcher(this);
        connect(m_stdinWatcher, &QThread::finished, this, [this]() {
            shutdown();
            QCoreApplication::quit();
        });
        m_stdinWatcher->start();
    }

    std::fprintf(stdout, "TINYSA_BRIDGE_LISTENING %s:%u\n",
                 m_cfg.host.toUtf8().constData(), static_cast<unsigned>(m_cfg.port));
    std::fprintf(stdout, "FIRMWARE_BRIDGE_LISTENING tinysa_ultra 127.0.0.1:%u\n",
                 static_cast<unsigned>(m_cfg.port));
    std::fflush(stdout);
    m_probeTimer.start();
    return true;
}

bool TinySaBridgeDaemon::launchQemu(QString *errOut) {
    const quint16 cdcPort = pickFreeLoopbackPort();
    const quint16 ctlPort = pickFreeLoopbackPort();
    if (cdcPort == 0 || ctlPort == 0) {
        if (errOut) *errOut = QStringLiteral("No se pudieron asignar puertos loopback para QEMU tinySA Ultra");
        return false;
    }

    const QFileInfo fwInfo(m_cfg.firmwareBin);
    if (!fwInfo.exists() || !fwInfo.isFile()) {
        if (errOut) *errOut = QStringLiteral("Firmware tinySA Ultra no encontrado: %1").arg(m_cfg.firmwareBin);
        return false;
    }

    m_qemu = new QProcess(this);
    m_qemu->setWorkingDirectory(fwInfo.absolutePath());
    m_qemu->setProcessChannelMode(QProcess::MergedChannels);

    QStringList args{
        QStringLiteral("-M"), QStringLiteral("tinysa-ultra"),
        QStringLiteral("-nographic"),
        QStringLiteral("-monitor"), QStringLiteral("none"),
        QStringLiteral("-kernel"), fwInfo.fileName(),
        QStringLiteral("-chardev"),
        QStringLiteral("socket,id=sacdc,host=127.0.0.1,port=%1,server=on,wait=off,nodelay=on").arg(cdcPort),
        QStringLiteral("-chardev"),
        QStringLiteral("socket,id=sactl,host=127.0.0.1,port=%1,server=on,wait=off,nodelay=on").arg(ctlPort),
    };

    m_qemu->start(m_cfg.qemuExe, args);
    if (!m_qemu->waitForStarted(5000)) {
        if (errOut) *errOut = QStringLiteral("QEMU tinysa-ultra fallo al iniciar: %1").arg(m_qemu->errorString());
        return false;
    }

    m_job.init();
    m_job.assignPid(static_cast<unsigned long>(m_qemu->processId()));

    bool ctlOk = false, cdcOk = false;
    for (int i = 0; i < 40; ++i) {
        if (!ctlOk) ctlOk = m_ctl.connectTo(ctlPort, 300);
        if (!cdcOk) cdcOk = m_cdc.connectTo(cdcPort, 300);
        if (ctlOk && cdcOk) break;
        QThread::msleep(50);
    }
    if (!ctlOk || !cdcOk) {
        if (errOut) *errOut = QStringLiteral("No se pudo conectar a sockets QEMU tinysa-ultra (ctl=%1 cdc=%2)")
            .arg(ctlOk).arg(cdcOk);
        shutdown();
        return false;
    }

    sendCtl(QStringLiteral("SHM %1").arg(m_shm.name()), 1500);
    return true;
}

void TinySaBridgeDaemon::shutdown() {
    m_probeTimer.stop();
    m_server.close();
    m_ctl.close();
    m_cdc.close();
    if (m_qemu) {
        if (m_qemu->state() != QProcess::NotRunning) {
            m_qemu->terminate();
            if (!m_qemu->waitForFinished(1200)) {
                m_qemu->kill();
                m_qemu->waitForFinished(1000);
            }
        }
        m_qemu->deleteLater();
        m_qemu = nullptr;
    }
    m_job.close();
    m_shm.destroy();
}

QString TinySaBridgeDaemon::sendCtl(const QString &cmd, int timeoutMs) {
    if (!m_ctl.isConnected()) return {};
    const QByteArray payload = (cmd.trimmed() + QLatin1Char('\n')).toUtf8();
    if (!m_ctl.sendRaw(payload, timeoutMs)) return {};
    QByteArray line;
    if (!m_ctl.readLine(line, timeoutMs)) return {};
    return QString::fromUtf8(line).trimmed();
}

QString TinySaBridgeDaemon::sendShell(const QString &cmd, int timeoutMs, bool *completeOut) {
    if (completeOut) *completeOut = false;
    if (!m_cdc.isConnected()) return {};
    m_cdc.drain();
    const QByteArray payload = (cmd.trimmed() + QLatin1Char('\r')).toUtf8();
    if (!m_cdc.sendRaw(payload, timeoutMs)) return {};

    QByteArray out;
    QElapsedTimer t;
    t.start();
    bool sawPrompt = false;
    while (t.elapsed() < timeoutMs) {
        const QByteArray chunk = m_cdc.readAvailable();
        if (!chunk.isEmpty()) {
            out.append(chunk);
            if (out.endsWith("ch> ") && out.indexOf('\n') >= 0) {
                sawPrompt = true;
                break;
            }
        } else {
            QThread::msleep(10);
        }
    }
    if (completeOut) *completeOut = sawPrompt;
    QString text = QString::fromUtf8(out);
    text.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    text.replace(QLatin1Char('\r'), QLatin1Char('\n'));
    QStringList lines = text.split(QLatin1Char('\n'));
    const QString trimmedCmd = cmd.trimmed();
    for (int i = 0; i < lines.size(); ++i) {
        const QString lt = lines[i].trimmed();
        if (lt == trimmedCmd || lt == (QStringLiteral("ch> ") + trimmedCmd)) {
            lines = lines.mid(i + 1);
            break;
        }
    }
    while (!lines.isEmpty() && (lines.last().trimmed() == QLatin1String("ch>") || lines.last().trimmed().isEmpty())) {
        lines.removeLast();
    }
    return lines.join(QLatin1Char('\n')).trimmed();
}

void TinySaBridgeDaemon::probeVmReady() {
    if (m_vmReady) {
        m_probeTimer.stop();
        return;
    }
    if (!m_shellPromptSeen && m_cdc.isConnected()) {
        const QByteArray chunk = m_cdc.readAvailable();
        if (!chunk.isEmpty()) {
            m_bootBanner.append(chunk);
            if (m_bootBanner.contains("ch> ")) m_shellPromptSeen = true;
        }
    }
    const QString st = sendCtl(QStringLiteral("STATUS"), 400);
    if (st.startsWith(QLatin1String("OK "))) {
        auto parseU64 = [&](const QString &key) -> quint64 {
            const int p = st.indexOf(key + QLatin1Char('='));
            if (p < 0) return 0;
            const int s = p + key.size() + 1;
            int e = st.indexOf(QLatin1Char(' '), s);
            if (e < 0) e = st.size();
            return st.mid(s, e - s).toULongLong();
        };
        m_lcdPx = parseU64(QStringLiteral("lcd_px"));
        const bool readyFlag = st.contains(QLatin1String("ready=1"));
        if (readyFlag && m_lcdPx > 5000) {
            bool complete = false;
            const QString ver = sendShell(QStringLiteral("version"), 2500, &complete);
            if (complete && !ver.isEmpty()) {
                m_version = ver.section(QLatin1Char('\n'), 0, 0).trimmed();
            } else if (m_bootTimer.elapsed() > 4000) {
                m_version = QStringLiteral("tinySA4_v1.4");
            }
            if (!m_version.isEmpty()) {
                sendCtl(QStringLiteral("FRAME"), 800);
                m_vmReady = true;
                m_probeTimer.stop();
                std::fprintf(stderr, "[tinysa_bridge] VM READY in %lld ms: %s (lcd_px=%llu)\n",
                             static_cast<long long>(m_bootTimer.elapsed()),
                             m_version.toUtf8().constData(),
                             static_cast<unsigned long long>(m_lcdPx));
                std::fflush(stderr);
            }
        }
    }
}

QJsonObject TinySaBridgeDaemon::buildStatusObject() {
    const QString st = sendCtl(QStringLiteral("STATUS"), 800);
    auto parseStr = [&](const QString &key) -> QString {
        const int p = st.indexOf(key + QLatin1Char('='));
        if (p < 0) return {};
        const int s = p + key.size() + 1;
        int e = st.indexOf(QLatin1Char(' '), s);
        if (e < 0) e = st.size();
        return st.mid(s, e - s);
    };
    if (!st.isEmpty()) {
        m_lcdPx = parseStr(QStringLiteral("lcd_px")).toULongLong();
        m_specN = parseStr(QStringLiteral("spec_n")).toInt();
        m_freqHz = parseStr(QStringLiteral("freq_hz")).toDouble();
    }
    return QJsonObject{
        {QStringLiteral("ok"), true},
        {QStringLiteral("profile"), QStringLiteral("tinysa_ultra")},
        {QStringLiteral("instrument"), QStringLiteral("tinySA Ultra")},
        {QStringLiteral("ready"), m_vmReady},
        {QStringLiteral("vm_ready"), m_vmReady},
        {QStringLiteral("version"), m_version},
        {QStringLiteral("idn"), QStringLiteral("tinySA-Ultra,%1").arg(m_version)},
        {QStringLiteral("boot_ms"), static_cast<qint64>(m_bootTimer.elapsed())},
        {QStringLiteral("w"), 480},
        {QStringLiteral("h"), 320},
        {QStringLiteral("lcd_w"), 480},
        {QStringLiteral("lcd_h"), 320},
        {QStringLiteral("fps"), 30.0},
        {QStringLiteral("frame_transport"), QStringLiteral("win32-shm")},
        {QStringLiteral("shm_name"), m_shm.name()},
        {QStringLiteral("lcd_px"), static_cast<qint64>(m_lcdPx)},
        {QStringLiteral("spec_n"), m_specN},
        {QStringLiteral("freq_hz"), m_freqHz},
        {QStringLiteral("error"), m_lastError},
    };
}

void TinySaBridgeDaemon::onNewClient() {
    while (QTcpSocket *sock = m_server.nextPendingConnection()) {
        m_clientRx[sock] = QByteArray();
        connect(sock, &QTcpSocket::readyRead, this, [this, sock]() { onClientReadyRead(sock); });
        connect(sock, &QTcpSocket::disconnected, this, [this, sock]() {
            m_clientRx.erase(sock);
            sock->deleteLater();
        });
    }
}

void TinySaBridgeDaemon::onClientReadyRead(QTcpSocket *sock) {
    auto it = m_clientRx.find(sock);
    if (it == m_clientRx.end()) return;
    it->second.append(sock->readAll());
    while (true) {
        const int nl = it->second.indexOf('\n');
        if (nl < 0) break;
        const QByteArray line = it->second.left(nl).trimmed();
        it->second.remove(0, nl + 1);
        if (!line.isEmpty()) handleRequest(sock, line);
    }
}

void TinySaBridgeDaemon::handleRequest(QTcpSocket *sock, const QByteArray &line) {
    QJsonParseError pe{};
    const QJsonDocument doc = QJsonDocument::fromJson(line, &pe);
    QJsonObject resp;
    if (pe.error != QJsonParseError::NoError || !doc.isObject()) {
        resp = QJsonObject{{QStringLiteral("ok"), false}, {QStringLiteral("error"), QStringLiteral("JSON invalido")}};
    } else {
        const QJsonObject req = doc.object();
        const QString cmd = req.value(QStringLiteral("cmd")).toString();
        if (cmd == QLatin1String("status") || cmd == QLatin1String("ping")) {
            resp = buildStatusObject();
        } else if (cmd == QLatin1String("frame") || cmd == QLatin1String("render")) {
            const QString fr = sendCtl(QStringLiteral("FRAME"), 1000);
            ++m_frameSeq;
            resp = QJsonObject{
                {QStringLiteral("ok"), fr.startsWith(QLatin1String("OK"))},
                {QStringLiteral("transport"), QStringLiteral("win32-shm")},
                {QStringLiteral("shm_name"), m_shm.name()},
                {QStringLiteral("w"), 480},
                {QStringLiteral("h"), 320},
                {QStringLiteral("width"), 480},
                {QStringLiteral("height"), 320},
                {QStringLiteral("bytes"), static_cast<qint64>(m_shm.byteSize())},
                {QStringLiteral("seq"), static_cast<qint64>(m_frameSeq)},
                {QStringLiteral("detail"), fr},
            };
            if (req.value(QStringLiteral("include_b64")).toBool(false) && m_shm.data()) {
                QByteArray raw(reinterpret_cast<const char *>(m_shm.data()), static_cast<qsizetype>(m_shm.byteSize()));
                resp.insert(QStringLiteral("rgb_b64"), QString::fromLatin1(raw.toBase64()));
            }
        } else if (cmd == QLatin1String("shell") || cmd == QLatin1String("scpi") || cmd == QLatin1String("command")) {
            const QString scmd = req.value(QStringLiteral("command")).toString(req.value(QStringLiteral("scpi")).toString());
            const int tmo = req.value(QStringLiteral("timeout_ms")).toInt(8000);
            bool complete = false;
            const QString rep = sendShell(scmd, tmo, &complete);
            resp = QJsonObject{{QStringLiteral("ok"), complete}, {QStringLiteral("command"), scmd}, {QStringLiteral("reply"), rep}};
        } else if (cmd == QLatin1String("stimulus") || cmd == QLatin1String("spectrum")) {
            const QJsonArray pts = req.value(QStringLiteral("points")).toArray();
            QString rClr = sendCtl(QStringLiteral("SPECTRUM_CLEAR"), 1000);
            int added = 0;
            for (const QJsonValue &pv : pts) {
                const QJsonObject po = pv.toObject();
                const QString c = QStringLiteral("SPECTRUM_ADD %1 %2")
                    .arg(po.value(QStringLiteral("freq_hz")).toDouble(), 0, 'g', 10)
                    .arg(po.value(QStringLiteral("dbm")).toDouble(), 0, 'g', 7);
                if (sendCtl(c, 500).startsWith(QLatin1String("OK"))) ++added;
            }
            m_specN = added;
            resp = QJsonObject{{QStringLiteral("ok"), rClr.startsWith(QLatin1String("OK"))}, {QStringLiteral("points_loaded"), added}};
        } else if (cmd == QLatin1String("actuators")) {
            resp = QJsonObject{{QStringLiteral("ok"), true}, {QStringLiteral("profile"), QStringLiteral("tinysa_ultra")}, {QStringLiteral("tuned_freq_hz"), m_freqHz}};
        } else if (cmd == QLatin1String("press") || cmd == QLatin1String("control")) {
            QString btn = req.value(QStringLiteral("control")).toString(req.value(QStringLiteral("button")).toString()).toLower();
            if (btn.startsWith(QLatin1String("sa_btn_"))) btn = btn.mid(7);
            else if (btn.startsWith(QLatin1String("sa_"))) btn = btn.mid(3);
            const QString r1 = sendCtl(QStringLiteral("BTN %1 1").arg(btn), 500);
            QThread::msleep(40);
            const QString r2 = sendCtl(QStringLiteral("BTN %1 0").arg(btn), 500);
            resp = QJsonObject{{QStringLiteral("ok"), r1.startsWith(QLatin1String("OK")) && r2.startsWith(QLatin1String("OK"))}};
        } else if (cmd == QLatin1String("touch")) {
            const int x = qBound(0, req.value(QStringLiteral("x")).toInt(0), 479);
            const int y = qBound(0, req.value(QStringLiteral("y")).toInt(0), 319);
            const QString action = req.value(QStringLiteral("action")).toString(QStringLiteral("tap")).toLower();
            bool ok = false;
            QString rep;
            if (action == QLatin1String("release")) {
                sendCtl(QStringLiteral("TOUCH %1 %2 0").arg(x).arg(y), 500);
                rep = sendShell(QStringLiteral("release"), 3000, &ok);
            } else {
                sendCtl(QStringLiteral("TOUCH %1 %2 1").arg(x).arg(y), 500);
                rep = sendShell(QStringLiteral("touch %1 %2").arg(x).arg(y), 3000, &ok);
                if (action != QLatin1String("press")) {
                    QThread::msleep(35);
                    bool relOk = false;
                    sendShell(QStringLiteral("release"), 3000, &relOk);
                    sendCtl(QStringLiteral("TOUCH %1 %2 0").arg(x).arg(y), 500);
                    ok = ok || relOk;
                }
            }
            const QString fr = sendCtl(QStringLiteral("FRAME"), 1000);
            resp = QJsonObject{
                {QStringLiteral("ok"), ok},
                {QStringLiteral("x"), x},
                {QStringLiteral("y"), y},
                {QStringLiteral("action"), action},
                {QStringLiteral("reply"), rep},
                {QStringLiteral("frame"), fr},
            };
        } else if (cmd == QLatin1String("shutdown") || cmd == QLatin1String("quit")) {
            resp = QJsonObject{{QStringLiteral("ok"), true}};
            sock->write(QJsonDocument(resp).toJson(QJsonDocument::Compact) + '\n');
            sock->flush();
            QTimer::singleShot(30, this, [this]() { shutdown(); QCoreApplication::quit(); });
            return;
        } else {
            resp = QJsonObject{{QStringLiteral("ok"), false}, {QStringLiteral("error"), QStringLiteral("Comando no soportado: ") + cmd}};
        }
    }
    sock->write(QJsonDocument(resp).toJson(QJsonDocument::Compact) + '\n');
    sock->flush();
}

} // namespace lab::firmware
