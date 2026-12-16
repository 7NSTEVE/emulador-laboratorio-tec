#pragma once

#include "instrument_profile.h"

#include <QByteArray>
#include <QString>
#include <QStringList>
#include <QTcpSocket>
#include <QThread>
#include <cstdint>

namespace lab::firmware {

QString sha256Hex(const QByteArray& data);
quint16 pickFreeLoopbackPort();
QString findFirstExisting(const QStringList& candidates);

// Synchronous loopback line client shared by firmware VM control & SCPI/shell sockets.
class SyncTcpChannel {
public:
    ~SyncTcpChannel();
    bool connectTo(quint16 port, int timeoutMs = 1500);
    bool isConnected() const;
    void close();
    void drain();
    void drainQuiet(int quietMs = 150);
    QByteArray readAvailable();
    bool sendRaw(const QByteArray& bytes, int timeoutMs = 1000);
    bool readLine(QByteArray& outLine, int timeoutMs = 2500);

private:
    QTcpSocket m_sock;
    QByteArray m_rx;
};

// Background thread watching stdin EOF when --watch-stdin is set.
class StdinWatcher : public QThread {
public:
    explicit StdinWatcher(QObject* parent = nullptr) : QThread(parent) {}
    void run() override;
};

// Zero-copy Win32 shared-memory RGB888 framebuffer publisher for any W x H instrument display.
// Supports writing RGB888 directly or converting RGB565 frames into RGB888 in-place.
class Win32ShmFramebuffer {
public:
    Win32ShmFramebuffer() = default;
    ~Win32ShmFramebuffer();
    Win32ShmFramebuffer(const Win32ShmFramebuffer&) = delete;
    Win32ShmFramebuffer& operator=(const Win32ShmFramebuffer&) = delete;

    bool create(const QString& name, int width, int height);
    void destroy();

    bool isValid() const { return m_ptr != nullptr; }
    QString name() const { return m_name; }
    int width() const { return m_width; }
    int height() const { return m_height; }
    quint32 byteSize() const { return m_bytes; }
    uint8_t* data() { return m_ptr; }
    const uint8_t* data() const { return m_ptr; }

    bool writeRgb888(const uint8_t* src, quint32 bytes);
    bool writeRgb565(const uint16_t* srcPixels, quint32 pixelCount);

private:
    QString m_name;
    int m_width = 0;
    int m_height = 0;
    quint32 m_bytes = 0;
    void* m_handle = nullptr;
    uint8_t* m_ptr = nullptr;
};

// RAII Windows Job Object guard ensuring zero orphan child processes on parent exit.
class Win32JobGuard {
public:
    Win32JobGuard() = default;
    ~Win32JobGuard();
    Win32JobGuard(const Win32JobGuard&) = delete;
    Win32JobGuard& operator=(const Win32JobGuard&) = delete;

    bool init();
    bool assignPid(qint64 pid);
    void close();

private:
    void* m_job = nullptr;
};

} // namespace lab::firmware
