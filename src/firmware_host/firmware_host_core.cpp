#include "firmware_host_core.h"

#include <QCryptographicHash>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QHostAddress>
#include <QTcpServer>
#include <algorithm>
#include <cstring>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <io.h>
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace lab::firmware {

QString sha256Hex(const QByteArray& data) {
    return QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex());
}

quint16 pickFreeLoopbackPort() {
    QTcpServer probe;
    if (!probe.listen(QHostAddress::LocalHost, 0)) return 0;
    const quint16 p = probe.serverPort();
    probe.close();
    return p;
}

QString findFirstExisting(const QStringList& candidates) {
    for (const QString& c : candidates) {
        if (!c.isEmpty() && QFileInfo::exists(c)) return QFileInfo(c).absoluteFilePath();
    }
    return {};
}

SyncTcpChannel::~SyncTcpChannel() { close(); }

bool SyncTcpChannel::connectTo(quint16 port, int timeoutMs) {
    close();
    m_sock.connectToHost(QHostAddress::LocalHost, port);
    if (!m_sock.waitForConnected(timeoutMs)) {
        m_sock.abort();
        return false;
    }
    m_sock.setSocketOption(QAbstractSocket::LowDelayOption, 1);
    return true;
}

bool SyncTcpChannel::isConnected() const {
    return m_sock.state() == QAbstractSocket::ConnectedState;
}

void SyncTcpChannel::close() {
    if (m_sock.state() != QAbstractSocket::UnconnectedState) {
        m_sock.abort();
    }
    m_rx.clear();
}

void SyncTcpChannel::drain() {
    if (m_sock.bytesAvailable() > 0) {
        m_sock.readAll();
    }
    m_rx.clear();
}

void SyncTcpChannel::drainQuiet(int quietMs) {
    while (m_sock.waitForReadyRead(quietMs)) {
        m_sock.readAll();
    }
    m_rx.clear();
}

QByteArray SyncTcpChannel::readAvailable() {
    if (!isConnected()) return {};
    m_sock.waitForReadyRead(10);
    QByteArray out = m_rx + m_sock.readAll();
    m_rx.clear();
    return out;
}

bool SyncTcpChannel::sendRaw(const QByteArray& bytes, int timeoutMs) {
    if (!isConnected()) return false;
    m_sock.write(bytes);
    m_sock.flush();
    if (m_sock.bytesToWrite() > 0) {
        return m_sock.waitForBytesWritten(timeoutMs);
    }
    return true;
}

bool SyncTcpChannel::readLine(QByteArray& outLine, int timeoutMs) {
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < timeoutMs) {
        while (true) {
            const int nl = m_rx.indexOf('\n');
            if (nl < 0) break;
            const QByteArray cand = m_rx.left(nl).trimmed();
            m_rx.remove(0, nl + 1);
            if (!cand.isEmpty()) {
                outLine = cand;
                return true;
            }
        }
        const int rem = std::max(10, timeoutMs - static_cast<int>(t.elapsed()));
        if (m_sock.waitForReadyRead(std::min(rem, 100))) {
            m_rx.append(m_sock.readAll());
        } else if (!isConnected()) {
            return false;
        }
    }
    if (!m_rx.trimmed().isEmpty()) {
        outLine = m_rx.trimmed();
        m_rx.clear();
        return true;
    }
    return false;
}

void StdinWatcher::run() {
    char buf[64];
    while (true) {
#ifdef _WIN32
        const int r = _read(0, buf, sizeof(buf));
#else
        const ssize_t r = read(0, buf, sizeof(buf));
#endif
        if (r <= 0) break;
    }
}

Win32ShmFramebuffer::~Win32ShmFramebuffer() { destroy(); }

bool Win32ShmFramebuffer::create(const QString& name, int width, int height) {
    destroy();
    if (name.isEmpty() || width <= 0 || height <= 0 || width > 1920 || height > 1920) {
        return false;
    }
    const quint32 sz = static_cast<quint32>(width) * static_cast<quint32>(height) * 3u;
#ifdef _WIN32
    HANDLE h = CreateFileMappingA(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sz,
                                  name.toLatin1().constData());
    if (!h) return false;
    void* p = MapViewOfFile(h, FILE_MAP_ALL_ACCESS, 0, 0, sz);
    if (!p) {
        CloseHandle(h);
        return false;
    }
    std::memset(p, 0, sz);
    m_handle = h;
    m_ptr = static_cast<uint8_t*>(p);
    m_name = name;
    m_width = width;
    m_height = height;
    m_bytes = sz;
    return true;
#else
    Q_UNUSED(sz);
    return false;
#endif
}

void Win32ShmFramebuffer::destroy() {
#ifdef _WIN32
    if (m_ptr) {
        UnmapViewOfFile(m_ptr);
        m_ptr = nullptr;
    }
    if (m_handle) {
        CloseHandle(static_cast<HANDLE>(m_handle));
        m_handle = nullptr;
    }
#else
    m_ptr = nullptr;
    m_handle = nullptr;
#endif
    m_name.clear();
    m_width = 0;
    m_height = 0;
    m_bytes = 0;
}

bool Win32ShmFramebuffer::writeRgb888(const uint8_t* src, quint32 bytes) {
    if (!m_ptr || !src || bytes != m_bytes) return false;
    std::memcpy(m_ptr, src, bytes);
    return true;
}

bool Win32ShmFramebuffer::writeRgb565(const uint16_t* srcPixels, quint32 pixelCount) {
    const quint32 expectedPixels = static_cast<quint32>(m_width) * static_cast<quint32>(m_height);
    if (!m_ptr || !srcPixels || pixelCount != expectedPixels) return false;
    uint8_t* dst = m_ptr;
    for (quint32 i = 0; i < pixelCount; ++i) {
        const uint16_t px = srcPixels[i];
        const uint8_t r5 = static_cast<uint8_t>((px >> 11) & 0x1Fu);
        const uint8_t g6 = static_cast<uint8_t>((px >> 5) & 0x3Fu);
        const uint8_t b5 = static_cast<uint8_t>(px & 0x1Fu);
        dst[0] = static_cast<uint8_t>((r5 << 3) | (r5 >> 2));
        dst[1] = static_cast<uint8_t>((g6 << 2) | (g6 >> 4));
        dst[2] = static_cast<uint8_t>((b5 << 3) | (b5 >> 2));
        dst += 3;
    }
    return true;
}

Win32JobGuard::~Win32JobGuard() { close(); }

bool Win32JobGuard::init() {
#ifdef _WIN32
    if (m_job) return true;
    HANDLE j = CreateJobObjectW(nullptr, nullptr);
    if (!j) return false;
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION info{};
    info.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!SetInformationJobObject(j, JobObjectExtendedLimitInformation, &info, sizeof(info))) {
        CloseHandle(j);
        return false;
    }
    m_job = j;
    return true;
#else
    return false;
#endif
}

bool Win32JobGuard::assignPid(qint64 pid) {
#ifdef _WIN32
    if (!m_job || pid <= 0) return false;
    HANDLE hProc = OpenProcess(PROCESS_SET_QUOTA | PROCESS_TERMINATE, FALSE, static_cast<DWORD>(pid));
    if (!hProc) return false;
    const bool ok = AssignProcessToJobObject(static_cast<HANDLE>(m_job), hProc) != 0;
    CloseHandle(hProc);
    return ok;
#else
    Q_UNUSED(pid);
    return false;
#endif
}

void Win32JobGuard::close() {
#ifdef _WIN32
    if (m_job) {
        CloseHandle(static_cast<HANDLE>(m_job));
        m_job = nullptr;
    }
#else
    m_job = nullptr;
#endif
}

} // namespace lab::firmware
