#include "instrument_profile.h"

namespace lab::firmware {

const std::vector<InstrumentFirmwareProfile>& allInstrumentProfiles() {
    static const std::vector<InstrumentFirmwareProfile> kProfiles = {
        InstrumentFirmwareProfile{
            .id = QStringLiteral("gds1202b"),
            .displayName = QStringLiteral("GDS-1202B Firmware VM"),
            .lcdSize = QSize(800, 480),
            .pixelFormat = PixelFormat::Rgb888,
            .transport = CommandTransport::UartScpi,
            .backend = BackendKind::QemuArm,
            .status = ProfileStatus::Active,
            .defaultPort = 18430,
            .qemuMachine = QStringLiteral("gds1000b"),
            .keymapRelPath = QStringLiteral("data/gds1202b/keymap.json"),
            .firmwareSearchPaths = {
                QStringLiteral("data/gds1202b/firmware/GDS-1000B-v1.32-oficial.zip"),
                QStringLiteral("gds_vm/GDS-1000B-v1.32-oficial.zip"),
                QStringLiteral("D:/Descargas/GDS-1000B-v1.32-oficial.zip"),
            },
            .blockedReason = {},
        },
        InstrumentFirmwareProfile{
            .id = QStringLiteral("nanovna_h4"),
            .displayName = QStringLiteral("NanoVNA-H4 Firmware (STM32F303)"),
            .lcdSize = QSize(480, 320),
            .pixelFormat = PixelFormat::Rgb565,
            .transport = CommandTransport::UsbCdcShell,
            .backend = BackendKind::QemuArm,
            .status = ProfileStatus::Active,
            .defaultPort = 18431,
            .qemuMachine = QStringLiteral("nanovna-h4"),
            .keymapRelPath = QStringLiteral("data/firmware/nanovna_h4/keymap.json"),
            .firmwareSearchPaths = {
                QStringLiteral("data/firmware/nanovna_h4/NanoVNA.H4.v1.2.46.bin"),
                QStringLiteral("data/firmware/nanovna_h4/nanovna_h4.bin"),
            },
            .blockedReason = {},
        },
        InstrumentFirmwareProfile{
            .id = QStringLiteral("tinysa_ultra"),
            .displayName = QStringLiteral("tinySA Ultra Firmware (STM32F303)"),
            .lcdSize = QSize(480, 320),
            .pixelFormat = PixelFormat::Rgb565,
            .transport = CommandTransport::UsbCdcShell,
            .backend = BackendKind::QemuArm,
            .status = ProfileStatus::Active,
            .defaultPort = 18435,
            .qemuMachine = QStringLiteral("tinysa-ultra"),
            .keymapRelPath = QStringLiteral("data/firmware/tinysa_ultra/keymap.json"),
            .firmwareSearchPaths = {
                QStringLiteral("data/firmware/tinysa_ultra/tinySA4_v1.4-354-gd17726a.bin"),
                QStringLiteral("data/firmware/tinysa_ultra/tinysa_ultra.bin"),
            },
            .blockedReason = {},
        },
        InstrumentFirmwareProfile{
            .id = QStringLiteral("hdg3000b"),
            .displayName = QStringLiteral("Hantek HDG3000B Firmware VM"),
            .lcdSize = QSize(800, 480),
            .pixelFormat = PixelFormat::Rgb888,
            .transport = CommandTransport::UartScpi,
            .backend = BackendKind::QemuArm,
            .status = ProfileStatus::BlockedMissingFirmware,
            .defaultPort = 18432,
            .qemuMachine = QStringLiteral("hdg3000b"),
            .keymapRelPath = QStringLiteral("data/firmware/hdg3000b/keymap.json"),
            .firmwareSearchPaths = {
                QStringLiteral("data/firmware/hdg3000b/hdg3000b.upk"),
            },
            .blockedReason = QStringLiteral(
                "BLOCKED: falta fotografia de la etiqueta trasera para confirmar el submodelo exacto "
                "HDG3000B y el paquete de firmware oficial .upk del fabricante."),
        },
        InstrumentFirmwareProfile{
            .id = QStringLiteral("gdm8341"),
            .displayName = QStringLiteral("GDM-8341 Firmware VM"),
            .lcdSize = QSize(320, 128),
            .pixelFormat = PixelFormat::Rgb888,
            .transport = CommandTransport::UartScpi,
            .backend = BackendKind::QemuArm,
            .status = ProfileStatus::BlockedMissingFirmware,
            .defaultPort = 18433,
            .qemuMachine = QStringLiteral("gdm8341"),
            .keymapRelPath = QStringLiteral("data/firmware/gdm8341/keymap.json"),
            .firmwareSearchPaths = {
                QStringLiteral("data/firmware/gdm8341/gdm8341.dfu"),
            },
            .blockedReason = QStringLiteral(
                "BLOCKED: falta binario de firmware DFU oficial del fabricante e identificacion de la ISA del MCU."),
        },
        InstrumentFirmwareProfile{
            .id = QStringLiteral("gpe2323"),
            .displayName = QStringLiteral("GPE-2323 (Modelo Conductual Nativo)"),
            .lcdSize = QSize(480, 272),
            .pixelFormat = PixelFormat::Rgb888,
            .transport = CommandTransport::BehavioralOnly,
            .backend = BackendKind::BehavioralOnly,
            .status = ProfileStatus::BehavioralPrimary,
            .defaultPort = 18434,
            .qemuMachine = {},
            .keymapRelPath = {},
            .firmwareSearchPaths = {},
            .blockedReason = QStringLiteral(
                "BLOCKED: sin imagen de firmware oficial publica; opera mediante el modelo conductual nativo C++23."),
        },
    };
    return kProfiles;
}

std::optional<InstrumentFirmwareProfile> findInstrumentProfile(const QString& id) {
    const QString norm = id.trimmed().toLower();
    for (const auto& p : allInstrumentProfiles()) {
        if (p.id == norm) return p;
    }
    return std::nullopt;
}

} // namespace lab::firmware
