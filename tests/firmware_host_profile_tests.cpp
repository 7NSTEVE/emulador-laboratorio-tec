#include "../src/firmware_host/firmware_host_core.h"
#include "../src/firmware_host/instrument_profile.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <iostream>
#include <map>
#include <set>
#include <vector>

namespace {
int g_pass = 0;
int g_fail = 0;

void check(bool cond, const std::string& label, const std::string& detail = {}) {
    if (cond) {
        ++g_pass;
        std::cout << "[PASS] " << label << (detail.empty() ? "" : " | " + detail) << "\n";
    } else {
        ++g_fail;
        std::cerr << "[FAIL] " << label << (detail.empty() ? "" : " | " + detail) << "\n";
    }
}
} // namespace

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    using namespace lab::firmware;

    // Active is a registry state, not evidence of a successful firmware boot.
    struct ExpectedProfile { ProfileStatus status; quint16 port; };
    const std::map<QString, ExpectedProfile> expected{
        {QStringLiteral("gds1202b"), {ProfileStatus::Active, 18430}},
        {QStringLiteral("nanovna_h4"), {ProfileStatus::Active, 18431}},
        {QStringLiteral("tinysa_ultra"), {ProfileStatus::Active, 18435}},
        {QStringLiteral("hdg3000b"), {ProfileStatus::BlockedMissingFirmware, 18432}},
        {QStringLiteral("gdm8341"), {ProfileStatus::BlockedMissingFirmware, 18433}},
        {QStringLiteral("gpe2323"), {ProfileStatus::BehavioralPrimary, 18434}},
    };
    const auto& profiles = allInstrumentProfiles();
    std::set<QString> profileIds;
    for (const auto& profile : profiles) {
        const auto item = expected.find(profile.id);
        check(profileIds.insert(profile.id).second && item != expected.end(),
              "Registry profile ID is expected and unique", profile.id.toStdString());
        if (item == expected.end()) continue;
        const bool runnable = item->second.status == ProfileStatus::Active;
        check(profile.status == item->second.status && profile.defaultPort == item->second.port &&
              profile.isRunnable() == runnable &&
              (runnable ? profile.blockedReason.isEmpty() : profile.blockedReason.startsWith("BLOCKED:")),
              "Registry profile state, port and blocking reason match", profile.id.toStdString());
    }
    check(profileIds.size() == expected.size() && profiles.size() == expected.size(),
          "Registry contains exactly the expected six profile IDs");

    const auto gds = findInstrumentProfile("gds1202b");
    const auto vna = findInstrumentProfile("nanovna_h4");
    const auto tiny = findInstrumentProfile("tinysa_ultra");
    const auto hdg = findInstrumentProfile("hdg3000b");
    const auto gdm = findInstrumentProfile("gdm8341");
    const auto gpe = findInstrumentProfile("gpe2323");
    const auto nope = findInstrumentProfile("unknown_scope");

    check(gds && gds->isRunnable() && gds->lcdSize == QSize(800, 480) && gds->rgb888Bytes() == 800u * 480u * 3u,
          "GDS-1202B profile active (800x480 RGB888)");
    check(vna && vna->isRunnable() && vna->lcdSize == QSize(480, 320) && vna->pixelFormat == PixelFormat::Rgb565,
          "NanoVNA-H4 profile active (480x320 RGB565)");
    check(gds && vna && gds->defaultPort == 18430 && vna->defaultPort == 18431,
          "GDS and NanoVNA profiles have distinct default ports");
    check(vna && vna->backend == BackendKind::QemuArm &&
              vna->firmwareSearchPaths.contains(
                  QStringLiteral("data/firmware/nanovna_h4/NanoVNA.H4.v1.2.46.bin")),
          "NanoVNA profile points to the bundled firmware and QEMU backend");
    check(tiny && tiny->lcdSize == QSize(480, 320) && tiny->pixelFormat == PixelFormat::Rgb565 &&
              tiny->backend == BackendKind::QemuArm && tiny->transport == CommandTransport::UsbCdcShell &&
              tiny->qemuMachine == QStringLiteral("tinysa-ultra"),
          "TinySA Ultra configuration declares RGB565, QEMU and USB CDC; no boot asserted");
    check(hdg && !hdg->isRunnable() && hdg->blockedReason.contains("BLOCKED"),
          "Hantek HDG3000B profile honestly marked BLOCKED pending .upk & rear label");
    check(gdm && !gdm->isRunnable() && gdm->blockedReason.contains("BLOCKED"),
          "GDM-8341 profile honestly marked BLOCKED pending DFU firmware");
    check(gpe && !gpe->isRunnable() && gpe->status == ProfileStatus::BehavioralPrimary,
          "GPE-2323 profile honestly marked BehavioralPrimary");
    check(!nope.has_value(), "Unknown profile rejected cleanly");

    // 2. Generic Win32ShmFramebuffer supports both 800x480 RGB888 and 480x320 RGB565->RGB888
    {
        Win32ShmFramebuffer shm800;
        const QString name1 = QStringLiteral("Local\\lab_fw_test_800_%1").arg(QCoreApplication::applicationPid());
        check(shm800.create(name1, 800, 480) && shm800.byteSize() == 800u * 480u * 3u,
              "Win32ShmFramebuffer creates 800x480 RGB888 mapping");
        std::vector<uint8_t> rgb(shm800.byteSize(), 0x5Au);
        check(shm800.writeRgb888(rgb.data(), static_cast<quint32>(rgb.size())) && shm800.data()[0] == 0x5Au,
              "Win32ShmFramebuffer writes 800x480 RGB888 payload");
        shm800.destroy();
        check(!shm800.isValid(), "Win32ShmFramebuffer cleans up cleanly");

        Win32ShmFramebuffer shm480;
        const QString name2 = QStringLiteral("Local\\lab_fw_test_480_%1").arg(QCoreApplication::applicationPid());
        check(shm480.create(name2, 480, 320) && shm480.byteSize() == 480u * 320u * 3u,
              "Win32ShmFramebuffer creates 480x320 RGB888 target mapping for NanoVNA-H4");
        // Pure red (0xF800), pure green (0x07E0), pure blue (0x001F) in RGB565
        std::vector<uint16_t> px(480u * 320u, 0x0000u);
        px[0] = 0xF800u;
        px[1] = 0x07E0u;
        px[2] = 0x001Fu;
        const bool ok565 = shm480.writeRgb565(px.data(), static_cast<quint32>(px.size()));
        const uint8_t* d = shm480.data();
        check(ok565 && d[0] == 255 && d[1] == 0 && d[2] == 0 &&
              d[3] == 0 && d[4] == 255 && d[5] == 0 &&
              d[6] == 0 && d[7] == 0 && d[8] == 255,
              "Win32ShmFramebuffer converts RGB565 (R,G,B) to full-range RGB888");
        check(!shm480.writeRgb565(px.data(), 100u), "Win32ShmFramebuffer rejects mismatched pixel count");
    }

    // 3. Loopback port picker & Win32 Job Object guard
    {
        const quint16 port = pickFreeLoopbackPort();
        check(port >= 1024, "pickFreeLoopbackPort allocates ephemeral port", std::to_string(port));
        Win32JobGuard guard;
        check(guard.init(), "Win32JobGuard initializes KILL_ON_JOB_CLOSE job object");
    }

    // 4. Daemon --list-profiles and blocked profile rejection (when passed daemon path)
    if (argc >= 2) {
        const QString daemonExe = QString::fromLocal8Bit(argv[1]);
        QProcess proc;
        proc.start(daemonExe, {QStringLiteral("--list-profiles")});
        const bool listed = proc.waitForFinished(5000);
        const QByteArray out = proc.readAllStandardOutput();
        const auto doc = QJsonDocument::fromJson(out);
        const auto root = doc.object();
        const auto arr = root.value("profiles").toArray();
        check(listed && proc.exitStatus() == QProcess::NormalExit && proc.exitCode() == 0 &&
              doc.isObject() && root.value("schema").toString() == QStringLiteral("instrument-firmware-profiles/1") &&
              root.value("profiles").isArray(),
              "gds_bridge_daemon --list-profiles exits normally with JSON schema v1");
        std::set<QString> daemonIds;
        for (const auto& raw : arr) {
            const auto row = raw.toObject();
            const QString id = row.value("id").toString();
            const auto item = expected.find(id);
            check(raw.isObject() && row.value("id").isString() &&
                  daemonIds.insert(id).second && item != expected.end(),
                  "List JSON profile ID is expected and unique", id.toStdString());
            if (item == expected.end()) continue;
            const bool runnable = item->second.status == ProfileStatus::Active;
            const auto reason = row.value("blocked_reason");
            const auto port = row.value("default_port");
            const auto flag = row.value("runnable");
            check(port.isDouble() && port.toDouble() == item->second.port &&
                  flag.isBool() && flag.toBool() == runnable && reason.isString() &&
                  (runnable ? reason.toString().isEmpty() : reason.toString().startsWith("BLOCKED:")),
                  "List JSON state, port and blocking reason match", id.toStdString());
        }
        check(daemonIds.size() == expected.size() && arr.size() == static_cast<qsizetype>(expected.size()),
              "List JSON contains exactly the expected six profile IDs");

        QProcess procBlk;
        procBlk.start(daemonExe, {QStringLiteral("--profile"), QStringLiteral("hdg3000b")});
        procBlk.waitForFinished(5000);
        const QByteArray err = procBlk.readAllStandardError();
        check(procBlk.exitCode() == 3 && err.contains("FIRMWARE_HOST_BLOCKED"),
              "gds_bridge_daemon --profile hdg3000b fails honestly with BLOCKED exit code 3");

        QProcess procRemote;
        procRemote.start(daemonExe, {QStringLiteral("--profile"), QStringLiteral("nanovna_h4"),
                                    QStringLiteral("--host"), QStringLiteral("0.0.0.0")});
        const bool rejected = procRemote.waitForFinished(5000);
        check(rejected && procRemote.exitStatus() == QProcess::NormalExit &&
              procRemote.exitCode() == 2 && procRemote.readAllStandardError().contains("control local IPv4"),
              "NanoVNA refuses a non-loopback address before starting firmware");
    }

    std::cout << "FIRMWARE_HOST_PROFILE_TESTS: pass=" << g_pass << " fail=" << g_fail << "\n";
    return g_fail == 0 ? 0 : 1;
}
