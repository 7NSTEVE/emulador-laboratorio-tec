#pragma once

#include <QSize>
#include <QString>
#include <QStringList>
#include <optional>
#include <vector>

namespace lab::firmware {

enum class PixelFormat {
    Rgb888,
    Rgb565,
};

enum class CommandTransport {
    UartScpi,
    UsbCdcShell,
    BehavioralOnly,
};

enum class BackendKind {
    QemuArm,
    NativeCortexM,
    Renode,
    BehavioralOnly,
};

enum class ProfileStatus {
    Active,
    BlockedMissingFirmware,
    BehavioralPrimary,
};

struct InstrumentFirmwareProfile {
    QString id;                  // "gds1202b", "nanovna_h4", "hdg3000b", "gdm8341", "gpe2323"
    QString displayName;         // User-facing badge label (brand-clean)
    QSize lcdSize;               // e.g. 800x480 or 480x320
    PixelFormat pixelFormat = PixelFormat::Rgb888;
    CommandTransport transport = CommandTransport::UartScpi;
    BackendKind backend = BackendKind::QemuArm;
    ProfileStatus status = ProfileStatus::Active;
    quint16 defaultPort = 18430;
    QString qemuMachine;         // e.g. "gds1000b" or "nanovna-h4"
    QString keymapRelPath;       // relative path under app dir
    QStringList firmwareSearchPaths;
    QString blockedReason;       // non-empty when status != Active

    quint32 rgb888Bytes() const {
        return static_cast<quint32>(lcdSize.width() * lcdSize.height() * 3);
    }
    bool isRunnable() const {
        return status == ProfileStatus::Active;
    }
};

const std::vector<InstrumentFirmwareProfile>& allInstrumentProfiles();
std::optional<InstrumentFirmwareProfile> findInstrumentProfile(const QString& id);

} // namespace lab::firmware
