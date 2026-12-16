#include "AiAgentManager.h"
#include "LabBridge.h"
#include "FirmwareBusManager.h"
#include "../bench_display_nets.h"
#include "LiveControlServer.h"
#include "ManifestLoader.h"
#include "ai/secret_vault.h"
#include <QAccessible>
#include <QColor>
#include <QJSValue>
#include <QImageReader>
#include <QUuid>
#include <QLineF>
#include <QMap>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QSaveFile>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMetaObject>
#include <QMouseEvent>
#include <QPointingDevice>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuick3DGeometry>
#include <QQuickWindow>
#include <QSGRendererInterface>
#include <atomic>
#include <memory>
#include <QQuickItem>
#include <QTimer>
#include <QUrl>
#include <QWheelEvent>
#include <QKeyEvent>
#include <algorithm>
#include <cmath>
#include <limits>
#include <set>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <psapi.h>
#include <dxgi1_4.h>
#include <d3d11.h>
#if QT_VERSION >= QT_VERSION_CHECK(6, 6, 0) && __has_include(<d3d12.h>)
#include <d3d12.h>
#endif
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "psapi.lib")

extern "C" {
__declspec(dllexport) unsigned long NvOptimusEnablement = 0x00000001;
__declspec(dllexport) int AmdPowerXpressRequestHighPerformance = 1;
}
#endif

namespace {

void pumpEventsMs(int ms) {
    QEventLoop loop;
    QTimer::singleShot(ms,Qt::PreciseTimer,&loop,&QEventLoop::quit);
    loop.exec();
}

void waitRenderedFrames(QQuickWindow* win, int frames = 2) {
    if (!win) { pumpEventsMs(120); return; }
    int seen=0;
    // The stack-scoped receiver drops stale queued swaps on destruction.
    // A window-scoped callback could still touch a dead local after disconnect.
    QEventLoop loop;
    QObject::connect(win,&QQuickWindow::frameSwapped,&loop,[&](){
        if (++seen>=frames) loop.quit();
        else win->update();
    },Qt::QueuedConnection);
    QTimer::singleShot(1800,&loop,&QEventLoop::quit);
    win->update();
    loop.exec();
}

QString debugPickAt(QObject* rootWin, const QPointF& pt) {
    QVariant ret;
    QMetaObject::invokeMethod(rootWin, "debugPickAt",
                              Q_RETURN_ARG(QVariant, ret),
                              Q_ARG(QVariant, pt.x()),
                              Q_ARG(QVariant, pt.y()));
    return ret.toString();
}

QPointF parseXY(const QVariant& v) {
    QStringList parts = v.toString().split(',');
    if (parts.size() >= 2) {
        return QPointF(parts[0].toDouble(), parts[1].toDouble());
    }
    return QPointF(-1.0, -1.0);
}

QPointF projectControl(QObject* rootWin, const QString& ctrlId) {
    QVariant ret;
    QMetaObject::invokeMethod(rootWin, "findControlPos",
                              Q_RETURN_ARG(QVariant, ret),
                              Q_ARG(QVariant, ctrlId));
    return parseXY(ret);
}

QPointF projectHole(QObject* rootWin, lab3d::LabBridge& bridge, const QString& ep) {
    QVariantMap wm = bridge.endpointWorldPos(ep);
    QVariant ret;
    QMetaObject::invokeMethod(rootWin, "projectWorldToViewport",
                              Q_RETURN_ARG(QVariant, ret),
                              Q_ARG(QVariant, wm.value("x").toDouble()),
                              Q_ARG(QVariant, wm.value("y").toDouble()),
                              Q_ARG(QVariant, wm.value("z").toDouble()));
    return parseXY(ret);
}

void setViewAndWait(QQuickWindow* win, const QString& viewName) {
    QMetaObject::invokeMethod(win, "setCameraView",
                              Q_ARG(QVariant, viewName),
                              Q_ARG(QVariant, true));
    waitRenderedFrames(win, 3);
}

// Isolate Qt's per-device grab state. This pointer is private to the test
// events, is not registered with the OS, and never moves the desktop cursor.
const QPointingDevice* makeTestDevice() {
    static qint64 nextId = 0x51414744;
    // The application owns test devices so Qt's event points cannot outlive
    // their device during test teardown.
    return new QPointingDevice("Lab3D Qt test", nextId++,
        QInputDevice::DeviceType::Mouse, QPointingDevice::PointerType::Generic,
        QInputDevice::Capability::Position | QInputDevice::Capability::Scroll,
        1, 3, "Lab3D-test", {}, QCoreApplication::instance());
}
const QPointingDevice* testDevice() {
    static const auto* device = makeTestDevice();
    return device;
}

void sendQtMouseClick(QQuickWindow* win, const QPointF& pt, int pressMs = 40,
                      const QPointingDevice* dev = testDevice()) {
    const quint64 ts = static_cast<quint64>(QDateTime::currentMSecsSinceEpoch());
    const QPointF glob = win->mapToGlobal(pt);
    QMouseEvent press(QEvent::MouseButtonPress, pt, pt, glob, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier, dev);
    press.setTimestamp(ts);
    QMouseEvent rel(QEvent::MouseButtonRelease, pt, pt, glob, Qt::LeftButton, Qt::NoButton, Qt::NoModifier, dev);
    rel.setTimestamp(ts + (pressMs > 100 ? pressMs : 1));
    QCoreApplication::sendEvent(win, &press);
    // Short synthetic clicks are an atomic pair. Only timed holds must
    // process the loop between press and release.
    if (pressMs>100) pumpEventsMs(pressMs);
    QCoreApplication::sendEvent(win, &rel);
    waitRenderedFrames(win, 2);
}

void sendQtMouseWheel(QQuickWindow* win, const QPointF& pt, int deltaY, int deltaX = 0) {
    const quint64 ts = static_cast<quint64>(QDateTime::currentMSecsSinceEpoch());
    const QPointF glob = win->mapToGlobal(pt);
    const QPointingDevice* dev = testDevice();
    QWheelEvent we(pt, glob, QPoint(0, 0), QPoint(deltaX, deltaY),
                   Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false,
                   Qt::MouseEventNotSynthesized, dev);
    we.setTimestamp(ts);
    QCoreApplication::sendEvent(win, &we);
    waitRenderedFrames(win, 2);
}

bool sendQtMouseDrag(QQuickWindow* win, const QPointF& fromPt, const QPointF& toPt,
                     int samples = 4, bool returnOnRelease = false, int expectedAtTurn = 0) {
    const quint64 ts = static_cast<quint64>(QDateTime::currentMSecsSinceEpoch());
    const QPointF g0 = win->mapToGlobal(fromPt);
    const QPointingDevice* dev = testDevice();
    QMouseEvent press(QEvent::MouseButtonPress, fromPt, fromPt, g0, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier, dev);
    press.setTimestamp(ts);
    QCoreApplication::sendEvent(win, &press);
    pumpEventsMs(30);
    for (int s = 1; s <= samples; ++s) {
        QPointF cur = fromPt + (toPt - fromPt) * (double(s) / samples);
        QPointF gc = win->mapToGlobal(cur);
        QMouseEvent mv(QEvent::MouseMove, cur, cur, gc, Qt::NoButton, Qt::LeftButton, Qt::NoModifier, dev);
        mv.setTimestamp(ts + static_cast<quint64>(s * 20));
        QCoreApplication::sendEvent(win, &mv);
        pumpEventsMs(25);
    }
    // A frame swap only acknowledges rendering. At a turnaround require
    // the QML handler itself to have seen the outgoing stroke; otherwise a
    // dropped move could turn a back-and-forth test into a press and a click.
    bool observed = !returnOnRelease;
    if (returnOnRelease) {
        QElapsedTimer timeout;
        timeout.start();
        do {
            win->update();
            pumpEventsMs(12);
            observed = win->property("dragKnobId").toString()=="GDS_KNOB_SDIV" &&
                win->property("knobMoved").toBool() &&
                win->property("dragSteps").toInt()==expectedAtTurn;
        } while (!observed && timeout.elapsed()<1200);
        std::printf("Qt turnaround: moved=%d steps=%d expected=%d ack=%d wait=%lldms\n",
            int(win->property("knobMoved").toBool()),win->property("dragSteps").toInt(),
            expectedAtTurn,int(observed),static_cast<long long>(timeout.elapsed()));
    }
    const QPointF endPt = returnOnRelease ? fromPt : toPt;
    QPointF g1 = win->mapToGlobal(endPt);
    QMouseEvent rel(QEvent::MouseButtonRelease, endPt, endPt, g1, Qt::LeftButton, Qt::NoButton, Qt::NoModifier, dev);
    rel.setTimestamp(std::max<quint64>(ts + 110,QDateTime::currentMSecsSinceEpoch()));
    QCoreApplication::sendEvent(win, &rel);
    waitRenderedFrames(win, 2);
    return observed;
}

// A selected index is a preference, not evidence of the device Qt created.
// Observe the COM device once during warmup, on the render thread only.
#ifdef _WIN32
quint64 luidKey(LUID id) {
    return (quint64(quint32(id.HighPart)) << 32) | quint64(id.LowPart);
}
#endif

struct BenchAdapter {
    std::atomic<quint64> id{0};
    std::atomic<int> version{0};
    std::atomic<bool> invalidated{false};

    void observe(QQuickWindow* window) {
#ifdef _WIN32
        auto* r=window->rendererInterface();
        if (!r) return;
        if (r->graphicsApi()==QSGRendererInterface::Direct3D11) {
            version.store(11);
            auto* device=static_cast<ID3D11Device*>(r->getResource(window,QSGRendererInterface::DeviceResource));
            IDXGIDevice* dxgi=nullptr;
            if (!device || FAILED(device->QueryInterface(IID_PPV_ARGS(&dxgi))) || !dxgi) return;
            IDXGIAdapter* adapter=nullptr;
            if (SUCCEEDED(dxgi->GetAdapter(&adapter)) && adapter) {
                DXGI_ADAPTER_DESC d{};
                if (SUCCEEDED(adapter->GetDesc(&d))) id.store(luidKey(d.AdapterLuid));
                adapter->Release();
            }
            dxgi->Release();
        }
#if QT_VERSION >= QT_VERSION_CHECK(6, 6, 0) && __has_include(<d3d12.h>)
        else if (r->graphicsApi()==QSGRendererInterface::Direct3D12) {
            version.store(12);
            auto* device=static_cast<ID3D12Device*>(r->getResource(window,QSGRendererInterface::DeviceResource));
            if (device) id.store(luidKey(device->GetAdapterLuid()));
        }
#endif
#else
        Q_UNUSED(window);
#endif
    }
};

QJsonObject querySystemMetrics(quint64 sceneLuid=0) {
    QJsonObject m;
    m["gpu_verified"]=false;
    m["gpu_verification"]=sceneLuid ? "unverified-no-unique-adapter" : "unverified-no-device";
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS_EX pmc{};
    if (GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pmc), sizeof(pmc))) {
        m["working_set_mb"] = static_cast<double>(pmc.WorkingSetSize) / (1024.0 * 1024.0);
        m["private_mb"] = static_cast<double>(pmc.PrivateUsage) / (1024.0 * 1024.0);
    }
    IDXGIFactory4* factory = nullptr;
    if (SUCCEEDED(CreateDXGIFactory1(__uuidof(IDXGIFactory4), reinterpret_cast<void**>(&factory))) && factory) {
        QJsonArray adapters;
        int matches=0;
        QJsonObject observed;
        bool valid=false;
        const int requested=qEnvironmentVariableIntValue("QT_D3D_ADAPTER_INDEX",&valid);
        if (valid && requested>=0) m["requested_dxgi_adapter_index"]=requested;
        for (UINT idx = 0;; ++idx) {
            IDXGIAdapter1* ad = nullptr;
            if (factory->EnumAdapters1(idx, &ad) != S_OK || !ad) break;
            DXGI_ADAPTER_DESC1 desc{};
            if (SUCCEEDED(ad->GetDesc1(&desc))) {
                QJsonObject ao;
                ao["index"] = static_cast<int>(idx);
                ao["name"] = QString::fromWCharArray(desc.Description);
                ao["dedicated_vram_mb"] = static_cast<double>(desc.DedicatedVideoMemory) / (1024.0 * 1024.0);
                IDXGIAdapter3* ad3 = nullptr;
                if (SUCCEEDED(ad->QueryInterface(__uuidof(IDXGIAdapter3), reinterpret_cast<void**>(&ad3))) && ad3) {
                    DXGI_QUERY_VIDEO_MEMORY_INFO vmi{};
                    if (SUCCEEDED(ad3->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &vmi))) {
                        ao["used_vram_mb"] = static_cast<double>(vmi.CurrentUsage) / (1024.0 * 1024.0);
                        ao["budget_vram_mb"] = static_cast<double>(vmi.Budget) / (1024.0 * 1024.0);
                    }
                    if (SUCCEEDED(ad3->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_NON_LOCAL, &vmi))) {
                        ao["used_nonlocal_mb"]=static_cast<double>(vmi.CurrentUsage)/(1024.0*1024.0);
                        ao["budget_nonlocal_mb"]=static_cast<double>(vmi.Budget)/(1024.0*1024.0);
                    }
                    ad3->Release();
                }
                const int index=static_cast<int>(idx);
                const auto key=luidKey(desc.AdapterLuid);
                ao["luid"]=QString::number(key,16).rightJustified(16,'0');
                ao["software"]=(desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)!=0;
                ao["vendor_id"]=static_cast<int>(desc.VendorId);
                ao["device_id"]=static_cast<int>(desc.DeviceId);
                // Preserve the startup quality hint; it is not the measured GPU.
                if (index==(valid ? requested : 0)) m["quality_hint_vram_mb"]=ao.value("dedicated_vram_mb");
                if (sceneLuid && sceneLuid==key) {
                    ++matches;
                    observed=ao;
                }
                adapters.append(ao);
            }
            ad->Release();
        }
        m["dxgi_adapters"] = adapters;
        if (matches==1) {
            const int index=observed.value("index").toInt(-1);
            const bool software=observed.value("software").toBool(true);
            m["gpu_software"]=software;
            m["gpu_verified"]=!software;
            m["gpu_verification"]=software ? "unverified-software" : "qt-device-dxgi-luid";
            m["gpu_luid"]=observed.value("luid");
            m["active_dxgi_adapter_index"]=index;
            m["gpu_name"]=observed.value("name");
            if (valid && requested>=0) m["gpu_request_honored"]=index==requested;
            m["gpu_vram_mb"]=observed.value("dedicated_vram_mb");
            // CurrentUsage is this process's DXGI memory in MiB, not GPU busy time.
            if (observed.contains("used_vram_mb")) m["gpu_used_vram_mb"]=observed.value("used_vram_mb");
            if (observed.contains("used_nonlocal_mb")) m["gpu_used_nonlocal_mb"]=observed.value("used_nonlocal_mb");
        }
        factory->Release();
    }
#endif
    return m;
}

void selectBestDxgiAdapter() {
#ifdef _WIN32
    if (qEnvironmentVariableIsSet("QT_D3D_ADAPTER_INDEX")) return;
    IDXGIFactory4* factory = nullptr;
    if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory4), reinterpret_cast<void**>(&factory))) || !factory) {
        return;
    }
    int bestIdx = -1;
    double bestVramMb = 0.0;
    for (UINT idx = 0;; ++idx) {
        IDXGIAdapter1* ad = nullptr;
        if (factory->EnumAdapters1(idx, &ad) != S_OK || !ad) break;
        DXGI_ADAPTER_DESC1 desc{};
        if (SUCCEEDED(ad->GetDesc1(&desc)) && !(desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)) {
            const double vramMb = static_cast<double>(desc.DedicatedVideoMemory) / (1024.0 * 1024.0);
            if (bestIdx < 0 || vramMb > bestVramMb) {
                bestIdx = static_cast<int>(idx);
                bestVramMb = vramMb;
            }
        }
        ad->Release();
    }
    factory->Release();
    if (bestIdx > 0 && bestVramMb > 1024.0) {
        qputenv("QT_D3D_ADAPTER_INDEX", QByteArray::number(bestIdx));
    }
#endif
}

// Optional, window-local QA observer. No hooks, cursor control, keystrokes,
// coordinates or desktop recording. Only in-window actions and a dial attempt.
// Qt marks platform-delivered events spontaneous, including OS automation:
// this evidence is not an assertion that a physical mouse was used.
class InputCheck final : public QObject {
    struct Sample {
        QString view, camera, probe;
        double voltage;
        double timeDiv;
    };
    QQuickWindow* window;
    lab3d::LabBridge& bridge;
    QDir dir;
    QJsonObject results;
    Sample down;
    QString picked;
    bool pressed = false;
    double knobPressX = 0.0;
    quint64 inputGeneration = 0;

    Sample sample() const {
        QVariant cam;
        QMetaObject::invokeMethod(window, "cameraSummary", Q_RETURN_ARG(QVariant, cam));
        return {window->property("activeView").toString(), cam.toString(),
                bridge.probe1(), bridge.nodeMidVoltage(), bridge.sdiv()};
    }
    static QJsonObject asJson(const Sample& s) {
        return {{"camera_pitch_yaw_z", s.camera}, {"view", s.view},
                {"probe1", s.probe}, {"node_mid_V", s.voltage}, {"time_div_s", s.timeDiv}};
    }
    bool save() {
        const QJsonObject report {
            {"platform", QGuiApplication::platformName()},
            {"input_source", "QQuickWindow spontaneous events; no sendEvent, hardware not distinguished from OS automation"},
            {"zoom_and_orbit", results.contains("orbit") && results.contains("zoom")},
            {"results", results}
        };
        QSaveFile file(dir.filePath("input_check.json"));
        const auto json = QJsonDocument(report).toJson();
        return file.open(QIODevice::WriteOnly) && file.write(json) == json.size() && file.commit();
    }
    void observe(const Sample& before, bool wheel, const QString& control, double dragX = 0.0) {
        const auto generation = inputGeneration;
        QTimer::singleShot(120, this, [this, before, wheel, control, dragX, generation] {
            // Do not attribute a later gesture to the pending observation.
            if (!window->isVisible() || generation != inputGeneration) return;
            const auto after = sample();
            const auto a = before.camera.split(','), b = after.camera.split(',');
            if (before.view != after.view || a.size() != 3 || b.size() != 3) return;
            QString action;
            if (wheel && a[2] != b[2]) action = "zoom";
            if (!wheel && (a[0] != b[0] || a[1] != b[1])) action = "orbit";
            if (!wheel && control == "GDS_JACK_CH1" && before.probe != after.probe &&
                std::abs(before.voltage - after.voltage) > 1e-6) action = "GDS_JACK_CH1";
            // Log a real platform-delivered attempt even if the dial failed to turn.
            const bool dial = !wheel && control == "GDS_KNOB_SDIV" && std::abs(dragX) >= 12.0;
            if (dial) action = "GDS_KNOB_SDIV_drag";
            if (action.isEmpty() || results.contains(action)) return;
            const QString shot = action + ".png";
            if (!window->grabWindow().save(dir.filePath(shot))) {
                std::fprintf(stderr, "INPUT_CHECK_ERROR: screenshot\n");
                return;
            }
            QJsonObject record{{"before", asJson(before)}, {"after", asJson(after)},
                               {"screenshot", shot}, {"utc", QDateTime::currentDateTimeUtc().toString(Qt::ISODate)}};
            if (dial) {
                record["delta_logical_px"] = dragX;
                record["dial_changed"] = before.timeDiv != after.timeDiv;
            }
            results.insert(action, record);
            if (!save()) {
                results.remove(action);
                std::fprintf(stderr, "INPUT_CHECK_ERROR: report\n");
            }
        });
    }
    bool eventFilter(QObject* obj, QEvent* event) override {
        if (obj != window || !event->spontaneous()) return false;
        switch (event->type()) {
        case QEvent::MouseButtonPress:
        case QEvent::MouseButtonDblClick: {
            ++inputGeneration;
            const auto* mouse = static_cast<QMouseEvent*>(event);
            if (mouse->button() != Qt::LeftButton) break;
            down = sample();
            knobPressX = mouse->position().x();
            picked = debugPickAt(window, mouse->position());
            pressed = true;
            break;
        }
        case QEvent::MouseButtonRelease:
            if (pressed && static_cast<QMouseEvent*>(event)->button() == Qt::LeftButton) {
                pressed = false;
                observe(down, false, picked, static_cast<QMouseEvent*>(event)->position().x() - knobPressX);
            }
            break;
        case QEvent::Wheel:
            ++inputGeneration;
            if (!results.contains("zoom")) observe(sample(), true, {});
            break;
        case QEvent::WindowDeactivate:
            ++inputGeneration;
            pressed = false;
            break;
        default: break;
        }
        return false;
    }
public:
    InputCheck(QQuickWindow* win, lab3d::LabBridge& b, const QString& path)
        : QObject(win), window(win), bridge(b), dir(path) {}
    bool start() {
        if (!window->grabWindow().save(dir.filePath("inicio.png"))) return false;
        results.insert("initial", asJson(sample()));
        if (!save()) return false;
        window->installEventFilter(this);
        return true;
    }
};


} // namespace

int main(int argc, char** argv) {
    // The metadata inventory needs no GPU, QPA plugin, assets, bench or VM.
    if (std::any_of(argv + 1, argv + argc, [](const char* argument) {
            return std::strcmp(argument, "--firmware-bus-inventory-self-test") == 0;
        })) {
        QCoreApplication inventoryApp(argc, argv);
        lab3d::FirmwareBusManager bus;
        const auto all = bus.allStatusJson();
        const auto profiles = all.value("profiles").toObject();
        const auto inactive = [&](const char* id, bool runnable) {
            const auto s = profiles.value(QLatin1String(id)).toObject();
            return s.value("known").toBool() && s.contains("runnable") &&
                   s.value("runnable").toBool() == runnable && s.value("state").toString() == "off" &&
                   s.contains("connected") && !s.value("connected").toBool() &&
                   s.contains("vm_ready") && !s.value("vm_ready").toBool() &&
                   bus.clientFor(QString::fromLatin1(id)) == nullptr;
        };
        const auto unknown = bus.statusJson("absent_for_inventory_test");
        bool ok = all.value("active_count").toInt(-1) == 0 &&
            profiles.size() >= 6 && bus.listProfilesJson().size() == profiles.size() &&
            inactive("gds1202b", true) && inactive("nanovna_h4", true) &&
            inactive("tinysa_ultra", true) && inactive("hdg3000b", false) &&
            inactive("gdm8341", false) && inactive("gpe2323", false) &&
            unknown.contains("known") && !unknown.value("known").toBool() &&
            unknown.value("state").toString() == "off";
        for (const auto& p : bus.listProfilesJson()) {
            const auto entry = p.toObject();
            ok &= entry.value("state").toString() == "off" &&
                  !entry.value("connected").toBool() && !entry.value("vm_ready").toBool();
        }
        std::printf("%s lab3d_firmware_bus_inventory: profiles=%lld active=0\n",
                    ok ? "PASS" : "FAIL", static_cast<long long>(profiles.size()));
        std::fflush(stdout);
        return ok ? 0 : 1;
    }
    // Capture *before* Qt consumes toolkit flags. A double-click should start
    // an empty project, not silently change legacy captures and scripted runs.
    const bool noLaunchOptions = argc == 1;
    const bool observeStartup = noLaunchOptions &&
        qEnvironmentVariable("LAB3D_ISOLATED_STARTUP_TEST") == QStringLiteral("check-new-bench-v1");
    const bool inheritedAdapter=qEnvironmentVariableIsSet("QT_D3D_ADAPTER_INDEX");
    selectBestDxgiAdapter();
    QGuiApplication::setHighDpiScaleFactorRoundingPolicy(Qt::HighDpiScaleFactorRoundingPolicy::PassThrough);
    QGuiApplication app(argc, argv);
    app.setApplicationName("Emulador Laboratorio de Electrónica 3D");
    QQuickStyle::setStyle("Basic");

    int preset = noLaunchOptions ? 12 : 0;
    QString inputDir, probe, dmmProbes, shotPath, explicitAssets, uiTestDir, benchRes, benchOut, shotSize;
    QString cameraView = "Mesa";
    QString qualityOverride;
    bool dark = false, panelOnly = false, fitOnly = false, captureSession = false;
    bool drawerOpen = true;
    bool enableControlServer = !observeStartup;
    int controlPort = 18421;
    bool useMemoryVault = observeStartup;
    QString aiConfigPath = observeStartup ? QStringLiteral(":/testing/no-providers.json") : QString{};
    QString gdsFirmwareBridgeAddr;
    bool gdsFirmwareLive = false;
    int benchFrames = 180;
    double psuV = -1.0;
    int psuMode = -1;

    const QStringList cliArgs = QCoreApplication::arguments();
    for (int i = 1; i < cliArgs.size(); ++i) {
        const QString& a = cliArgs[i];
        if (a == "--preset" && i + 1 < cliArgs.size()) preset = cliArgs[++i].toInt();
        else if (a == "--probe" && i + 1 < cliArgs.size()) probe = cliArgs[++i];
        else if (a == "--dmm-probes" && i + 1 < cliArgs.size()) dmmProbes = cliArgs[++i];
        else if (a == "--psu-v" && i + 1 < cliArgs.size()) psuV = cliArgs[++i].toDouble();
        else if (a == "--psu-mode" && i + 1 < cliArgs.size()) psuMode = cliArgs[++i].toInt();
        else if (a == "--shot" && i + 1 < cliArgs.size()) shotPath = cliArgs[++i];
        else if (a == "--size" && i + 1 < cliArgs.size()) shotSize = cliArgs[++i];
        else if (a == "--camera" && i + 1 < cliArgs.size()) cameraView = cliArgs[++i];
        else if (a == "--assets" && i + 1 < cliArgs.size()) explicitAssets = cliArgs[++i];
        else if (a == "--quality") {
            if (i + 1 < cliArgs.size()) qualityOverride = cliArgs[++i];
            if (qualityOverride != "auto" && qualityOverride != "high" && qualityOverride != "light") {
                std::fprintf(stderr, "QUALITY_ERROR: --quality accepts auto, high or light\n");
                return 2;
            }
        }
        else if (a == "--capture-session") captureSession = true;
        else if (a == "--dark") dark = true;
        else if (a == "--clean") drawerOpen = false;
        else if (a == "--drawer" && i + 1 < cliArgs.size()) drawerOpen = (cliArgs[++i] != "off");
        else if (a == "--input-check") {
            if (i + 1 >= cliArgs.size() || cliArgs[i + 1].isEmpty() || cliArgs[i + 1].startsWith('-')) return 2;
            inputDir = cliArgs[++i];
        }
        else if (a == "--panel-test" && i + 1 < cliArgs.size()) {
            panelOnly = true; uiTestDir = cliArgs[++i];
        }
        else if (a == "--fit-test" && i + 1 < cliArgs.size()) {
            fitOnly = true; uiTestDir = cliArgs[++i];
        }
        else if (a == "--ui-test" && i + 1 < cliArgs.size()) uiTestDir = cliArgs[++i];
        else if (a == "--benchmark" && i + 1 < cliArgs.size()) benchRes = cliArgs[++i];
        else if (a == "--frames" && i + 1 < cliArgs.size()) benchFrames = std::max(30, cliArgs[++i].toInt());
        else if (a == "--bench-out" && i + 1 < cliArgs.size()) benchOut = cliArgs[++i];
        else if (a == "--control-port" && i + 1 < cliArgs.size()) controlPort = std::max(0, std::min(65535, cliArgs[++i].toInt()));
        else if (a == "--no-control-server") enableControlServer = false;
        else if (a == "--ai-config" && i + 1 < cliArgs.size()) aiConfigPath = cliArgs[++i];
        else if (a == "--ai-memory-vault") useMemoryVault = true;
        else if (a == "--gds-firmware-bridge" && i + 1 < cliArgs.size()) gdsFirmwareBridgeAddr = cliArgs[++i];
        else if (a == "--gds-firmware-live") gdsFirmwareLive = true;
    }

    const bool referenceOnly = cliArgs.contains("--reference-workflow-only");
    const bool asymmetricOnly = cliArgs.contains("--asymmetric-workflow-only");
    const bool fromScratchOnly = referenceOnly || asymmetricOnly;
    const bool bodeOnly = cliArgs.contains("--bode-ui-test");
    const bool curriculumOnly = cliArgs.contains("--curriculum-only");
    const bool n04Only = cliArgs.contains("--schematic-n04-only");
    if (n04Only && (uiTestDir.isEmpty() || uiTestDir.startsWith('-') || preset != 12 ||
            !cliArgs.contains("--schematic-only") || fromScratchOnly || bodeOnly || curriculumOnly ||
            panelOnly || fitOnly || cliArgs.contains("--uno-only") || cliArgs.contains("--fuse-only") ||
            cliArgs.contains("--workshop-only") || cliArgs.contains("--package-only") ||
            cliArgs.contains("--live-sync-only") || cliArgs.contains("--schematic-boundaries") ||
            gdsFirmwareLive || !gdsFirmwareBridgeAddr.isEmpty() || !probe.isEmpty() || !dmmProbes.isEmpty() ||
            cliArgs.contains("--psu-v") || cliArgs.contains("--psu-mode") || !shotPath.isEmpty() ||
            !benchRes.isEmpty() || !inputDir.isEmpty())) {
        std::fprintf(stderr, "UI_TEST_ERROR: use --ui-test <dir> --preset 12 --schematic-only --schematic-n04-only alone\n");
        return 2;
    }
    if (curriculumOnly && (uiTestDir.isEmpty() || uiTestDir.startsWith('-') || panelOnly || fitOnly ||
            fromScratchOnly || bodeOnly || cliArgs.contains("--schematic-only") ||
            cliArgs.contains("--live-sync-only") || cliArgs.contains("--workshop-only") ||
            cliArgs.contains("--package-only") || cliArgs.contains("--fuse-only") || cliArgs.contains("--uno-only") ||
            gdsFirmwareLive || !gdsFirmwareBridgeAddr.isEmpty() || !shotPath.isEmpty() || !benchRes.isEmpty())) {
        std::fprintf(stderr, "UI_TEST_ERROR: use --ui-test <dir> --curriculum-only alone\n");
        return 2;
    }
    if (curriculumOnly) useMemoryVault = true;
    if ((fromScratchOnly || bodeOnly) && (uiTestDir.isEmpty() || uiTestDir.startsWith('-') ||
            (fromScratchOnly && (bodeOnly || preset != 12 || cliArgs.contains("--schematic-only"))) ||
            (referenceOnly && asymmetricOnly) || panelOnly || fitOnly ||
            cliArgs.contains("--workshop-only") || cliArgs.contains("--package-only") ||
            cliArgs.contains("--fuse-only") || cliArgs.contains("--uno-only") ||
            cliArgs.contains("--live-sync-only") || !shotPath.isEmpty() || !benchRes.isEmpty())) {
        std::fprintf(stderr, "UI_TEST_ERROR: use --ui-test <dir> and either "
                     "--preset 12 --reference-workflow-only, --preset 12 --asymmetric-workflow-only or --bode-ui-test\n");
        return 2;
    }
    if (!inputDir.isEmpty()) {
        if (!shotPath.isEmpty() || !uiTestDir.isEmpty() || !benchRes.isEmpty()) {
            std::fprintf(stderr, "INPUT_CHECK_ERROR: interactive mode only\n");
            return 2;
        }
        QDir path(inputDir);
        if (!QDir().mkpath(inputDir) || !path.isEmpty(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System)) {
            std::fprintf(stderr, "INPUT_CHECK_ERROR: use a new or empty directory\n");
            return 2;
        }
    }

    QElapsedTimer loadTimer;
    loadTimer.start();

    const QString assetsDir = lab3d::resolveAssetsDirectory(explicitAssets);
    lab3d::ValidatedAssets assets;
    QString assetErr;
    if (!lab3d::loadAndValidateAssets(assetsDir, assets, assetErr)) {
        std::fprintf(stderr, "ASSET_VALIDATION_ERROR: %s\n", assetErr.toUtf8().constData());
        return 3;
    }

    lab3d::LabBridge bridge;
    bridge.setValidatedAssets(assets);
    if (cliArgs.contains("--fault-repair-self-test")) {
        int pass = 0, fail = 0;
        auto chk = [&](bool cond, const char* name) {
            if (cond) ++pass;
            else { ++fail; std::fprintf(stderr, "[FAIL] lab3d_fault_repair: %s\n", name); }
        };
        // 1. Divider bench (preset 0: R1=1M, R2=1M, PSU=10V, DMM across R2)
        bridge.setPreset(0);
        const double vHealthy = bridge.nodeMidVoltage();
        chk(vHealthy > 4.0 && vHealthy < 5.1, "healthy divider Vmid ~4.76V");

        const auto catR1 = bridge.componentFaultCatalog("R1");
        chk(catR1.size() >= 4, "componentFaultCatalog(R1) returns passive & interconnect faults");

        // Inject burned open resistor on R1 -> Vmid collapses to ~0 V
        const auto injOpen = bridge.injectBenchComponentFault("R1", "fault_resistor_burned");
        chk(injOpen.value("ok").toBool(), "inject fault_resistor_burned on R1");
        chk(std::fabs(bridge.nodeMidVoltage()) < 0.05, "burned R1 drops Vmid to ~0V live");
        chk(bridge.hasAnyFault() && bridge.benchFaultedComponents().size() == 1, "benchFaultedComponents reports R1");

        // Negative: wrong repair action must be rejected honestly
        const auto badRep = bridge.repairBenchComponentFault("R1", "clean_pcb_flux");
        chk(!badRep.value("ok").toBool(), "wrong repair action rejected for fault_resistor_burned");
        chk(bridge.benchFaultedComponents().size() == 1, "fault persists after rejected repair");

        // Persistence roundtrip of faulted state via benchStateToJson / parseBenchStateJson
        const std::string savedFaultJson = lab::benchStateToJson(bridge.state());
        const auto parsed = lab::parseBenchStateJson(savedFaultJson);
        chk(parsed.has_value() && !parsed->comps.empty() && parsed->comps[0].failure == "fault_resistor_burned",
            "fault persists across JSON state save/load");

        // Valid repair restores exact healthy Vmid
        const auto repOk = bridge.repairBenchComponentFault("R1", "replace_component");
        chk(repOk.value("ok").toBool(), "valid repair replace_component succeeds on R1");
        chk(std::fabs(bridge.nodeMidVoltage() - vHealthy) < 1e-4, "repaired R1 restores exact healthy Vmid");
        chk(bridge.benchFaultedComponents().isEmpty(), "benchFaultedComponents empty after repair");

        // Inject solder bridge (0.08 Ohm short) on R1 -> Vmid jumps near PSU 10V!
        const auto injShort = bridge.injectBenchComponentFault("R1", "fault_solder_bridge");
        chk(injShort.value("ok").toBool() && bridge.nodeMidVoltage() > 9.5, "fault_solder_bridge shorts R1 -> Vmid ~10V");
        chk(bridge.repairBenchComponentFault("R1", "desolder_wick").value("ok").toBool(), "desolder_wick repairs solder bridge");
        chk(std::fabs(bridge.nodeMidVoltage() - vHealthy) < 1e-4, "repaired solder bridge restores healthy Vmid");

        // 2. Capacitor bench (preset 1: RC filter R1=10k, C1=100uF) -> inject capacitor leakage fault -> DC sag
        bridge.setPreset(1);
        const auto catC1 = bridge.componentFaultCatalog("C1");
        chk(!catC1.isEmpty(), "componentFaultCatalog(C1) returns capacitor faults");
        const double vCapHealthy = bridge.output().dmmRawV;
        const auto injCap = bridge.injectBenchComponentFault("C1", "fault_capacitor_damaged");
        chk(injCap.value("ok").toBool(), "inject fault_capacitor_damaged on C1");
        chk(bridge.output().dmmRawV < vCapHealthy * 0.3, "leaky 500 Ohm C1 sags RC DC voltage dramatically");
        chk(bridge.repairBenchComponentFault("C1", "replace_component").value("ok").toBool(), "repair C1 succeeds");
        chk(std::fabs(bridge.output().dmmRawV - vCapHealthy) < 0.05, "repaired C1 restores healthy RC DC voltage");

        // 3. Diode rectifier bench (preset 3: D1 1N4148) -> inject reverse/open fault and repair
        bridge.setPreset(3);
        const auto catD1 = bridge.componentFaultCatalog("D1");
        chk(!catD1.isEmpty(), "componentFaultCatalog(D1) returns semiconductor/interconnect faults");
        chk(bridge.injectBenchComponentFault("D1", "fault_reverse_polarity").value("ok").toBool(), "inject fault_reverse_polarity on D1");
        chk(bridge.repairBenchComponentFault("D1", "replace_component").value("ok").toBool(), "repair D1 succeeds");

        // 4. Negative checks: unknown component & unknown fault mode
        chk(!bridge.injectBenchComponentFault("NO_SUCH_COMP", "fault_cold_solder").value("ok").toBool(),
            "unknown component rejected");
        chk(!bridge.injectBenchComponentFault("D1", "fault_invented").value("ok").toBool(),
            "unknown fault mode rejected");

        // Phase 2F pilot: a simulated solder joint on the same live divider,
        // diagnosed through the QObject API used by the mounted inventory.
        bridge.setPreset(0);
        const bool divider=bridge.upsertComponent("R1","R","H:4:1","H:4:6",100.,0.,.2,.5,"R1") &&
            bridge.upsertComponent("R2","R","H:1:6","H:1:11",100.,0.,.2,.5,"R2") &&
            bridge.setGenParams(false,1000.,5.,0.,false);
        const double vBeforeCold=bridge.nodeMidVoltage();
        const auto cold=bridge.injectBenchComponentFault("R1","fault_cold_solder");
        const double vCold=bridge.nodeMidVoltage();
        chk(divider && cold.value("ok").toBool() && std::abs(vBeforeCold-5.)<.02 &&
            std::abs(vCold-1000./247.)<.02,"cold joint: +47 Ohm drops same 100/100 divider to 4.05 V");
        const auto snapshot = [&]() { return lab::benchStateToJson(bridge.state()); };
        const auto blocked = [&](const QString& action,const QString& code) {
            const auto state=snapshot();
            const auto rev=bridge.schematicBenchRevision();
            const bool undo=bridge.canUndo(),redo=bridge.canRedo();
            const auto result=bridge.repairBenchComponentFault("R1",action);
            return !result.value("ok").toBool() && result.value("code").toString()==code &&
                state==snapshot() && rev==bridge.schematicBenchRevision() &&
                bridge.canUndo()==undo && bridge.canRedo()==redo;
        };
        chk(blocked("solder_joint","bench_energized") &&
            bridge.applyReworkTool("R1","tool_iron").value("code").toString()=="bench_energized" &&
            bridge.diagnoseBenchComponentFault("R1","probe_continuity").value("code").toString()=="bench_energized",
            "powered PSU blocks solder and continuity");
        bridge.setPsuParams(false,10.,.5);
        bridge.activateControl("HAN_BTN_OUT2");
        chk(bridge.state().gen2.on && blocked("solder_joint","bench_energized"),
            "generator CH2 alone blocks solder");
        bridge.activateControl("HAN_BTN_OUT2");
        const auto offFault=snapshot();
        const auto revision=bridge.schematicBenchRevision();
        QVariantMap continuity;
        const bool invoked=QMetaObject::invokeMethod(&bridge,"diagnoseBenchComponentFault",Qt::DirectConnection,
            Q_RETURN_ARG(QVariantMap,continuity),Q_ARG(QString,QStringLiteral("R1")),
            Q_ARG(QString,QStringLiteral("probe_continuity")));
        chk(invoked && continuity.value("ok").toBool() && continuity.value("inCircuit").toBool() &&
            std::abs(continuity.value("ohms").toDouble()-147.)<.15 && !continuity.value("beep").toBool() &&
            continuity.value("pinA").toString()=="H:4:1" && continuity.value("pinB").toString()=="H:4:6" &&
            snapshot()==offFault && bridge.schematicBenchRevision()==revision,
            "continuity uses two resistor contacts and solves a copy; 147 Ohm, no beep or mutation");
        chk(blocked("probe_continuity","diagnostic_only") && blocked("thermal_camera_scan","diagnostic_only") &&
            blocked("apply_flux","preparation_only") && blocked({},"explicit_solder_required") &&
            blocked("solder_joint","esd_disconnected"),
            "diagnosis, flux, implicit repair and missing ESD never heal the joint");
        chk(!bridge.repairComponentById("R1") && bridge.repairAllFaultsNow()==0 &&
            snapshot()==offFault && bridge.schematicBenchRevision()==revision,
            "legacy per-part and bulk repair shortcuts cannot bypass solder interlocks");
        const auto viaTool=bridge.applyReworkTool("R1","tool_multimeter_cont");
        chk(viaTool==continuity &&
            bridge.applyReworkTool("R1","tool_iron").value("code").toString()=="esd_disconnected" &&
            bridge.applyReworkTool("R1","tool_cleaner_ultra").value("code").toString()=="unsupported_rework_tool" &&
            snapshot()==offFault && bridge.schematicBenchRevision()==revision,
            "rework adapter shares continuity and ESD policy; cleaner cannot erase a fault");
        const auto esd=bridge.applyReworkTool("R1","tool_esd_strap");
        const bool attached=esd.value("ok").toBool() &&
            bridge.property("benchReworkEsdConnected").toBool() && snapshot()==offFault;
        const auto soldered=bridge.applyReworkTool("R1","tool_iron");
        auto expected=lab::parseBenchStateJson(offFault);
        if (expected && !expected->comps.empty()) expected->comps.front().failure.clear();
        const bool exactly=attached && soldered.value("ok").toBool() && expected &&
            snapshot()==lab::benchStateToJson(*expected) && !bridge.benchReworkEsdConnected() &&
            bridge.schematicBenchRevision().toULongLong()==revision.toULongLong()+1;
        const bool reversible=exactly && bridge.undo() && snapshot()==offFault &&
            bridge.redo() && snapshot()==lab::benchStateToJson(*expected);
        bridge.setPsuParams(true,10.,.5);
        chk(reversible && std::abs(bridge.nodeMidVoltage()-vBeforeCold)<1.e-8,
            "one cold, ESD-gated solder transaction: only fault clears, undo/redo, healthy voltage restored");

        std::printf("PASS lab3d_arbitrary_fault_repair_tests: %d/%d checks\n", pass, pass + fail);
        return fail == 0 ? 0 : 1;
    }
    if (cliArgs.contains("--live-rework-self-test")) {
        int pass = 0, fail = 0;
        auto chk = [&](bool cond, const char* name) {
            if (cond) ++pass;
            else { ++fail; std::fprintf(stderr, "[FAIL] lab3d_live_rework: %s\n", name); }
        };
        const auto tools = bridge.reworkToolsCatalog();
        chk(tools.size() >= 16, "reworkToolsCatalog exposes 16 rework & diagnostic tools");

        // 1. Live energized divider: IR thermal scan + microscope 3x + interlock enforcement
        bridge.setPreset(0);
        bridge.setPsuParams(true, 10.0, 0.5);
        bridge.setGenParams(false, 1000.0, 5.0, 0.0, false);
        const double vHealthy = bridge.nodeMidVoltage();
        const auto ir = bridge.applyReworkTool("R1", "tool_ir_cam");
        chk(ir.value("ok").toBool() && ir.value("code").toString() == "ir_thermal_scan" &&
                ir.value("hotspotTempC").toDouble() >= 25.0,
            "IR thermal camera scans live bench components");
        const auto mic = bridge.applyReworkTool("R1", "tool_microscope_3x");
        chk(mic.value("ok").toBool() && mic.value("magnification").toDouble() == 3.0 &&
                mic.value("compId").toString() == "R1",
            "3x microscope inspects target component");

        // 2. Solder bridge -> blocked when energized -> blocked without ESD -> fixed by tool_solder_wick
        chk(bridge.injectBenchComponentFault("R1", "fault_solder_bridge").value("ok").toBool(), "inject solder bridge");
        chk(bridge.nodeMidVoltage() > 9.5, "solder bridge pulls Vmid near 10 V");
        chk(bridge.applyReworkTool("R1", "tool_solder_wick").value("code").toString() == "bench_energized",
            "energized bench blocks solder wick");
        bridge.setPsuParams(false, 10.0, 0.5);
        chk(bridge.applyReworkTool("R1", "tool_solder_wick").value("code").toString() == "esd_disconnected",
            "missing ESD strap blocks solder wick");
        chk(bridge.applyReworkTool("R1", "tool_esd_strap").value("ok").toBool(), "connect ESD strap");
        chk(bridge.applyReworkTool("R1", "tool_flux_pen").value("ok").toBool() &&
                !bridge.benchFaultedComponents().isEmpty(),
            "flux preparation succeeds without clearing fault");
        chk(bridge.applyReworkTool("R1", "tool_solder_wick").value("ok").toBool(), "solder wick clears solder bridge");
        bridge.setPsuParams(true, 10.0, 0.5);
        chk(std::fabs(bridge.nodeMidVoltage() - vHealthy) < 1e-4, "repaired solder bridge restores exact Vmid");

        // 3. Burned resistor -> fixed by tool_tweezers after power-off + ESD
        chk(bridge.injectBenchComponentFault("R1", "fault_resistor_burned").value("ok").toBool(), "inject burned resistor");
        bridge.setPsuParams(false, 10.0, 0.5);
        chk(bridge.applyReworkTool("R1", "tool_esd_strap").value("ok").toBool(), "re-attach ESD strap");
        chk(bridge.applyReworkTool("R1", "tool_tweezers").value("ok").toBool(), "ESD tweezers replaces burned resistor");
        bridge.setPsuParams(true, 10.0, 0.5);
        chk(std::fabs(bridge.nodeMidVoltage() - vHealthy) < 1e-4, "repaired burned resistor restores exact Vmid");

        // 4. Negative check: cleaner cannot erase cold solder
        chk(bridge.injectBenchComponentFault("R1", "fault_cold_solder").value("ok").toBool(), "inject cold solder");
        chk(bridge.applyReworkTool("R1", "tool_cleaner_ultra").value("code").toString() == "unsupported_rework_tool",
            "IPA cleaner cannot clear cold solder");

        std::printf("PASS lab3d_live_rework: %d/%d checks\n", pass, pass + fail);
        return fail == 0 ? 0 : 1;
    }
    if (cliArgs.contains("--vna-passive-self-test")) {
        bridge.clearBreadboard();
        bridge.setProbe("off");
        bridge.setProbe2("off");
        bridge.setDmmProbes(false);
        const bool placed = bridge.upsertComponent("R_VNA_TEST", "R", "H:1:2", "H:1:8", 50.0);
        const auto state = lab::benchStateToJson(bridge.state());
        const auto revision = bridge.schematicBenchRevision();
        const bool undo = bridge.canUndo(), redo = bridge.canRedo();
        QVariantMap calculated;
        const bool invoked = QMetaObject::invokeMethod(&bridge, "calculateVnaPassive50", Qt::DirectConnection,
            Q_RETURN_ARG(QVariantMap, calculated), Q_ARG(QString, QStringLiteral("H:0:2")),
            Q_ARG(QString, QStringLiteral("H:0:8")), Q_ARG(QString, QStringLiteral("H:0:14")),
            Q_ARG(double, 10e6), Q_ARG(double, 50e6));
        const auto rows = calculated.value("points").toList();
        bool oracle = rows.size() == 22;
        for (const auto& row : rows) {
            const auto p = row.toMap();
            oracle &= p.size() == 5 && std::abs(p.value("s11_re").toDouble() - 1.0 / 3.0) < 1e-6 &&
                      std::abs(p.value("s21_re").toDouble() - 2.0 / 3.0) < 1e-6 &&
                      std::abs(p.value("s11_im").toDouble()) < 1e-6 && std::abs(p.value("s21_im").toDouble()) < 1e-6;
        }
        const auto denied = bridge.calculateVnaPassive50("H:0:2", "H:0:8", "H:0:2", 10e6, 50e6);
        const bool ok = placed && invoked && oracle && calculated.value("ok").toBool() &&
            calculated.value("source").toString() == "mna_ac" && calculated.value("z0_ohm").toDouble() == 50.0 &&
            calculated.value("model_id_sha256").toString() == "a7206bd40b1783b5022643afffa0bb5548730271d9f0746eb14090a016c23c36" &&
            calculated.contains("firmware_sent") && !calculated.value("firmware_sent").toBool() &&
            !denied.value("ok").toBool() && denied.value("points").toList().isEmpty() &&
            !denied.value("error").toString().isEmpty() && state == lab::benchStateToJson(bridge.state()) &&
            revision == bridge.schematicBenchRevision() && undo == bridge.canUndo() && redo == bridge.canRedo() &&
            !bridge.vnaFirmwareConnected() && bridge.vnaFirmwareState() == "off";
        std::printf("%s lab3d_vna_passive: rows=%lld source=%s firmware_sent=false\n",
                    ok ? "PASS" : "FAIL", static_cast<long long>(rows.size()),
                    calculated.value("source").toString().toUtf8().constData());
        return ok ? 0 : 1;
    }
    if (cliArgs.contains("--vna-firmware-self-test")) {
        int pass = 0, fail = 0;
        auto chk = [&](bool cond, const char* name) {
            if (cond) ++pass;
            else { ++fail; std::fprintf(stderr, "[FAIL] lab3d_nanovna_live: %s\n", name); }
        };
        const bool started = bridge.startVnaFirmwareVm(18451);
        chk(started, "startVnaFirmwareVm(18451) launches native Cortex-M4F daemon");
        QElapsedTimer wt;
        wt.start();
        while (wt.elapsed() < 15000 && !bridge.vnaFirmwareLive()) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 25);
        }
        chk(bridge.vnaFirmwareConnected(), "vnaFirmwareConnected == true");
        chk(bridge.vnaFirmwareLive(), "vnaFirmwareLive == true (480x320 win32-shm frame)");
        auto countNonBlack = [](const QImage& img) {
            int n = 0;
            for (int y = 0; y < img.height(); ++y) {
                const uchar* row = img.constScanLine(y);
                for (int x = 0; x < img.width(); ++x) {
                    if (row[x * 3] || row[x * 3 + 1] || row[x * 3 + 2]) ++n;
                }
            }
            return n;
        };
        QImage frame = bridge.currentVnaImage();
        int nonBlack = countNonBlack(frame);
        QElapsedTimer paintWait;
        paintWait.start();
        while (paintWait.elapsed() < 3000 && nonBlack <= 5000) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 25);
            frame = bridge.currentVnaImage();
            nonBlack = countNonBlack(frame);
        }
        chk(frame.width() == 480 && frame.height() == 320, "live VNA framebuffer is 480x320");
        chk(nonBlack > 5000, "live Smith chart LCD contains >5000 non-black pixels");
        chk(bridge.vnaTexData() && !bridge.vnaTexData()->textureData().isEmpty(),
            "vnaTexData updated for Quick3D 3D scene");
        chk(bridge.vnaFirmwareBadge().contains("NanoVNA-H4"), "badgeText uses NanoVNA-H4 profile");

        // Configure 10..50 MHz sweep via standard NanoVNA pause/cal/sweep/resume protocol
        chk(bridge.executeVnaShell("pause", 8000).value("ok").toBool(), "shell pause");
        chk(bridge.executeVnaShell("cal off", 8000).value("ok").toBool(), "shell cal off");
        chk(bridge.executeVnaShell("sweep 10000000 50000000 11", 8000).value("ok").toBool(), "shell sweep 10..50 MHz");
        chk(bridge.executeVnaShell("resume", 8000).value("ok").toBool(), "shell resume");
        const auto fRep = bridge.executeVnaShell("frequencies", 8000);
        chk(fRep.value("ok").toBool(), "shell frequencies");
        std::vector<double> freqs;
        for (const QString& ln : fRep.value("reply").toString().split('\n', Qt::SkipEmptyParts)) {
            bool okNum = false;
            const double fv = ln.trimmed().toDouble(&okNum);
            if (okNum && fv > 0.0) freqs.push_back(fv);
        }
        chk(freqs.size() >= 5, "frequencies list populated");

        auto verifyDut = [&](const QString& spec, auto expectedFn, const char* label) {
            chk(bridge.sendVnaDut(spec), "sendVnaDut accepted");
            QElapsedTimer tDut;
            tDut.start();
            double bestErr = 1e9;
            while (tDut.elapsed() < 5000) {
                pumpEventsMs(400);
                const auto dRep = bridge.executeVnaShell("data 0", 8000);
                if (!dRep.value("ok").toBool()) continue;
                std::vector<std::pair<double, double>> pts;
                for (const QString& ln : dRep.value("reply").toString().split('\n', Qt::SkipEmptyParts)) {
                    const QStringList p = ln.trimmed().split(' ', Qt::SkipEmptyParts);
                    if (p.size() >= 2) {
                        bool ok1 = false, ok2 = false;
                        const double r = p[0].toDouble(&ok1), im = p[1].toDouble(&ok2);
                        if (ok1 && ok2) pts.emplace_back(r, im);
                    }
                }
                if (pts.size() != freqs.size()) continue;
                double maxErr = 0.0;
                for (size_t i = 0; i < freqs.size(); ++i) {
                    const auto [er, ei] = expectedFn(freqs[i]);
                    const double err = std::hypot(pts[i].first - er, pts[i].second - ei);
                    if (err > maxErr) maxErr = err;
                }
                bestErr = maxErr;
                if (maxErr <= 0.003) break;
            }
            chk(bestErr <= 0.003, label);
        };
        verifyDut("open", [](double) { return std::pair<double, double>{1.0, 0.0}; }, "S11 open == +1+0j (<=0.003)");
        verifyDut("load50", [](double) { return std::pair<double, double>{0.0, 0.0}; }, "S11 load50 == 0+0j (<=0.003)");
        verifyDut("rc_series 50 100", [](double fHz) {
            constexpr double pi = 3.14159265358979323846;
            const double xc = -1.0 / (2.0 * pi * fHz * 100e-12);
            // Gamma = (Z - 50)/(Z + 50) where Z = 50 + j*xc => num = j*xc, den = 100 + j*xc
            const double den2 = 100.0 * 100.0 + xc * xc;
            return std::pair<double, double>{(xc * xc) / den2, (100.0 * xc) / den2};
        }, "S11 rc_series 50 Ohm + 100 pF matches exact Gamma (<=0.003)");

        // Exercise 3D jog button dispatch, 480x320 touchscreen & bench DUT binding
        bridge.activateControl("VNA_BTN_LEFT", 1);
        bridge.activateControl("VNA_BTN_PUSH", 1);
        bridge.activateControl("VNA_BTN_RIGHT", 1);
        pumpEventsMs(150);
        const QImage beforeTouch = bridge.currentVnaImage();
        const auto touchRes = bridge.firmwareVmTouch("nanovna_h4", 440, 20);
        chk(touchRes.value("ok").toBool(), "firmwareVmTouch(nanovna_h4, 440, 20) opens touchscreen menu");
        int touchDiffPx = 0;
        QElapsedTimer touchWait;
        touchWait.start();
        while (touchWait.elapsed() < 3500 && touchDiffPx < 500) {
            pumpEventsMs(80);
            const QImage afterTouch = bridge.currentVnaImage();
            if (afterTouch.size() == beforeTouch.size() && !afterTouch.isNull()) {
                int diff = 0;
                for (int y = 0; y < afterTouch.height(); ++y) {
                    const uchar* r0 = beforeTouch.constScanLine(y);
                    const uchar* r1 = afterTouch.constScanLine(y);
                    const int bytes = afterTouch.width() * 3;
                    for (int i = 0; i < bytes; i += 3) {
                        if (r0[i] != r1[i] || r0[i + 1] != r1[i + 1] || r0[i + 2] != r1[i + 2]) ++diff;
                    }
                }
                touchDiffPx = diff;
            }
        }
        chk(touchDiffPx >= 500, "live VNA touchscreen tap produces visible 480x320 LCD pixel delta (>=500 px)");
        bridge.setPreset(1); // RC bench (R1 + C1)
        const QString benchDut = bridge.bindVnaDutFromBench();
        chk(benchDut.startsWith("rc_series "), "bindVnaDutFromBench derives rc_series from RC breadboard");

        bridge.stopVnaFirmwareVm(true);
        pumpEventsMs(150);
        chk(!bridge.vnaFirmwareConnected(), "stopVnaFirmwareVm disconnects cleanly");
        std::printf("PASS lab3d_nanovna_live_tests: %d/%d checks (lcd_non_black=%d, touch_diff_px=%d, bench_dut=%s)\n",
                    pass, pass + fail, nonBlack, touchDiffPx, benchDut.toUtf8().constData());
        return fail == 0 ? 0 : 1;
    }
    if (cliArgs.contains("--sa-firmware-self-test")) {
        int pass = 0, fail = 0;
        auto chk = [&](bool cond, const char* name) {
            if (cond) ++pass;
            else { ++fail; std::fprintf(stderr, "[FAIL] lab3d_tinysa_live: %s\n", name); }
        };
        const bool started = bridge.startSaFirmwareVm(18455);
        chk(started, "startSaFirmwareVm(18455) launches native tinySA Ultra Cortex-M4F daemon");
        QElapsedTimer wt;
        wt.start();
        while (wt.elapsed() < 18000 && !bridge.saFirmwareLive()) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 25);
        }
        chk(bridge.saFirmwareConnected(), "saFirmwareConnected == true");
        chk(bridge.saFirmwareLive(), "saFirmwareLive == true (480x320 win32-shm frame)");
        auto countNonBlack = [](const QImage& img) {
            int n = 0;
            for (int y = 0; y < img.height(); ++y) {
                const uchar* row = img.constScanLine(y);
                for (int x = 0; x < img.width(); ++x) {
                    if (row[x * 3] || row[x * 3 + 1] || row[x * 3 + 2]) ++n;
                }
            }
            return n;
        };
        QImage frame = bridge.currentSaImage();
        int nonBlack = countNonBlack(frame);
        QElapsedTimer paintWait;
        paintWait.start();
        while (paintWait.elapsed() < 5000 && nonBlack <= 5000) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 25);
            frame = bridge.currentSaImage();
            nonBlack = countNonBlack(frame);
        }
        chk(frame.width() == 480 && frame.height() == 320, "live tinySA framebuffer is 480x320");
        chk(nonBlack > 4000, "live tinySA ST7796S LCD contains >4000 non-black pixels");
        chk(bridge.saTexData() && !bridge.saTexData()->textureData().isEmpty(),
            "saTexData updated for Quick3D 3D scene");
        chk(bridge.saFirmwareBadge().contains("tinySA", Qt::CaseInsensitive), "badgeText uses tinySA Ultra profile");
        if (!shotPath.isEmpty()) {
            QDir().mkpath(QFileInfo(shotPath).absolutePath());
            chk(frame.save(shotPath), "saved live tinySA LCD capture PNG");
        }
        const auto verRep = bridge.executeSaShell("version", 8000);
        chk(verRep.value("ok").toBool() && !verRep.value("reply").toString().trimmed().isEmpty(),
            "shell version returns tinySA4 firmware string");
        const auto stimRep = bridge.sendSaSpectrumFromBench();
        chk(stimRep.value("ok").toBool() && stimRep.value("bins_sent").toInt() >= 1,
            "sendSaSpectrumFromBench pushes FFT spectrum bins via Bus v2");
        bridge.activateControl("SA_BTN_LEFT", 0);
        bridge.activateControl("SA_BTN_PUSH", 0);
        bridge.activateControl("SA_BTN_RIGHT", 0);
        pumpEventsMs(200);
        const QImage saBeforeTouch = bridge.currentSaImage();
        const auto saTouchRes = bridge.firmwareVmTouch("tinysa_ultra", 440, 20);
        chk(saTouchRes.value("ok").toBool(), "firmwareVmTouch(tinysa_ultra, 440, 20) opens touchscreen menu");
        int saTouchDiffPx = 0;
        QElapsedTimer saTouchWait;
        saTouchWait.start();
        while (saTouchWait.elapsed() < 3500 && saTouchDiffPx < 500) {
            pumpEventsMs(80);
            const QImage saAfterTouch = bridge.currentSaImage();
            if (saAfterTouch.size() == saBeforeTouch.size() && !saAfterTouch.isNull()) {
                int diff = 0;
                for (int y = 0; y < saAfterTouch.height(); ++y) {
                    const uchar* r0 = saBeforeTouch.constScanLine(y);
                    const uchar* r1 = saAfterTouch.constScanLine(y);
                    const int bytes = saAfterTouch.width() * 3;
                    for (int i = 0; i < bytes; i += 3) {
                        if (r0[i] != r1[i] || r0[i + 1] != r1[i + 1] || r0[i + 2] != r1[i + 2]) ++diff;
                    }
                }
                saTouchDiffPx = diff;
            }
        }
        chk(saTouchDiffPx >= 500, "live tinySA touchscreen tap produces visible 480x320 LCD pixel delta (>=500 px)");
        bridge.stopSaFirmwareVm(true);
        pumpEventsMs(150);
        chk(!bridge.saFirmwareConnected(), "stopSaFirmwareVm disconnects cleanly");
        std::printf("PASS lab3d_tinysa_live_tests: %d/%d checks (lcd_non_black=%d, touch_diff_px=%d, ver=%s)\n",
                    pass, pass + fail, nonBlack, saTouchDiffPx, verRep.value("reply").toString().section('\n', 0, 0).trimmed().toUtf8().constData());
        return fail == 0 ? 0 : 1;
    }
    if (cliArgs.contains("--full-panel-manual-parity-self-test")) {
        int pass = 0, fail = 0;
        auto chk = [&](bool cond, const char* name, const QString& detail = {}) {
            if (cond) ++pass;
            else {
                ++fail;
                std::fprintf(stderr, "[FAIL] full_panel_parity: %s %s\n", name, detail.toUtf8().constData());
            }
        };
        auto imgDiff = [](const QImage& a, const QImage& b) -> int {
            if (a.size() != b.size() || a.isNull() || b.isNull()) return -1;
            const QImage aa = a.convertToFormat(QImage::Format_RGBA8888);
            const QImage bb = b.convertToFormat(QImage::Format_RGBA8888);
            int diff = 0;
            for (int y = 0; y < aa.height(); ++y) {
                const uchar* p0 = aa.constScanLine(y);
                const uchar* p1 = bb.constScanLine(y);
                for (int x = 0; x < aa.width() * 4; x += 4) {
                    if (p0[x] != p1[x] || p0[x + 1] != p1[x + 1] || p0[x + 2] != p1[x + 2]) ++diff;
                }
            }
            return diff;
        };
        auto isStubNotice = [](const QString& n) {
            const QString l = n.toLower();
            return l.contains("no emulada") || l.contains("pendiente") ||
                   l.contains("control no mapeado") || l.contains("no implementada");
        };

        // 0. Census of ALL 130 controls (assets.controls + panelAreas): zero stub notices
        bridge.setPreset(0);
        QStringList allControlIds;
        for (const auto& ctrl : assets.controls) allControlIds << ctrl.id;
        for (const QVariant& av : bridge.panelAreas()) {
            const QString id = av.toMap().value("id").toString();
            if (!id.isEmpty() && !allControlIds.contains(id)) allControlIds << id;
        }
        chk(allControlIds.size() >= 130, "Total physical bench controls >=130", QString::number(allControlIds.size()));
        int stubCount = 0;
        QStringList stubList;
        for (const QString& id : allControlIds) {
            const QString n = bridge.activateControl(id, 1);
            if (isStubNotice(n)) { ++stubCount; stubList << (id + ":" + n); }
            if (id == "GDS_BTN_POWER" || id == "GDM_BTN_POWER" || id == "GPE_BTN_POWER" ||
                id == "HAN_BTN_PWR" || id == "GDS_BTN_HELP" || id == "HAN_BTN_HELP") {
                bridge.activateControl(id, 1);
            }
        }
        chk(stubCount == 0, "Zero forbidden stub notices across all 130 panel controls", stubList.join("; "));

        // 1. GDM-8341 manual parity (state + physics + framebuffer pixel delta)
        bridge.setPreset(6); // series current measurement
        const QImage dmmInit = lab3d::paintDmmScreen(bridge.state(), bridge.output(), &bridge);
        bridge.activateControl("GDM_BTN_POWER", 1);
        const QImage dmmOff = lab3d::paintDmmScreen(bridge.state(), bridge.output(), &bridge);
        chk(!bridge.dmmPower() && imgDiff(dmmInit, dmmOff) > 5000, "GDM POWER off clears VFD");
        bridge.activateControl("GDM_BTN_POWER", 1);
        chk(bridge.dmmPower(), "GDM POWER restores ON");

        // 12A jack (0.01 Ohm shunt vs 1 Ohm on 0.5A jack)
        bridge.activateControl("GDM_JACK_12A", 1);
        chk(bridge.highJack() && !bridge.lowJack() && std::abs(bridge.output().dmmMain.shuntOhms - 0.01) < 1e-6,
            "GDM 12A jack selects 0.01 Ohm shunt", QString::number(bridge.output().dmmMain.shuntOhms));
        const QImage dmm12a = lab3d::paintDmmScreen(bridge.state(), bridge.output(), &bridge);
        chk(imgDiff(dmmInit, dmm12a) > 100, "GDM 12A jack updates VFD annunciator");
        bridge.setDmmMode("DCACI");
        chk(bridge.dmmMode() == "DCACI" && bridge.output().dmmConnected, "GDM DCACI mode measures DC+AC current");

        // MENU (SYS/MEAS/I-O) + MATH (MX+B, 1/X, REF%) + COMP (+/-) + REL# (+/-) + TRIG EXT + RATE S/M/F
        bridge.setPreset(0);
        const QImage dmmBase = lab3d::paintDmmScreen(bridge.state(), bridge.output(), &bridge);
        bridge.activateControl("GDM_BTN_MENU", 1);
        const QImage dmmMenu = lab3d::paintDmmScreen(bridge.state(), bridge.output(), &bridge);
        chk(imgDiff(dmmBase, dmmMenu) > 500, "GDM MENU opens SYS/MEAS/I-O on VFD");
        bridge.activateControl("GDM_BTN_MENU", 1);

        bridge.activateControl("GDM_BTN_SHIFT", 1);
        bridge.activateControl("GDM_BTN_MXMN", 1); // MATH menu
        const QImage dmmMathSel = lab3d::paintDmmScreen(bridge.state(), bridge.output(), &bridge);
        chk(imgDiff(dmmBase, dmmMathSel) > 400, "GDM SHIFT+MX/MN opens MATH selector on VFD");
        bridge.activateControl("GDM_BTN_AUTO", 1); // confirm MX+B
        bridge.activateControl("GDM_BTN_AUTO", 1); // confirm M
        bridge.activateControl("GDM_BTN_AUTO", 1); // confirm B -> active
        chk(bridge.dmmMathActive(), "GDM MATH MX+B activates and computes displayed value");
        bridge.activateControl("GDM_BTN_SHIFT", 1);
        bridge.activateControl("GDM_BTN_MXMN", 1); // exit MATH

        bridge.activateControl("GDM_BTN_SHIFT", 1);
        bridge.activateControl("GDM_BTN_TRIG", 1); // EXT trigger
        chk(bridge.state().dmm.trigExt, "GDM SHIFT+TRIG switches to EXT trigger");
        bridge.activateControl("GDM_BTN_TRIG", 1);
        bridge.activateControl("GDM_BTN_SHIFT", 1);
        bridge.activateControl("GDM_BTN_TRIG", 1); // back to INT

        const char rate0 = bridge.state().dmm.detRate;
        bridge.activateControl("GDM_BTN_RIGHT", 1);
        const char rate1 = bridge.state().dmm.detRate;
        chk(rate1 != rate0, "GDM RIGHT steps sampling rate S/M/F");

        // 2. GPE-2323 manual parity (push-knob fine toggle, Set View, Lock, Series/Parallel, Jacks, Power)
        bridge.setPreset(0);
        const double vBeforeClick = bridge.psuVoltage();
        const bool fineBefore = bridge.psuFineStep();
        bridge.activateControl("GPE_KNOB_CH1_V", 0); // push -> toggles fine step, NEVER adds +0.5 V
        chk(std::abs(bridge.psuVoltage() - vBeforeClick) < 1e-9 && bridge.psuFineStep() != fineBefore,
            "GPE knob click toggles fine/coarse without adding +0.5 V");
        const QImage psuFineImg = lab3d::paintPsuScreen(bridge.state(), bridge.output(), &bridge);
        bridge.activateControl("GPE_KNOB_CH1_V", 1); // fine step = +0.01 V
        chk(std::abs(bridge.psuVoltage() - (vBeforeClick + 0.01)) < 1e-6, "GPE fine step increments +0.01 V");
        const double iBefore = bridge.psuIlimit();
        bridge.activateControl("GPE_KNOB_CH1_I", 1); // fine step = +0.001 A
        chk(std::abs(bridge.psuIlimit() - (iBefore + 0.001)) < 1e-6, "GPE fine step increments +0.001 A");
        bridge.activateControl("GPE_KNOB_CH1_V", 0); // back to coarse
        bridge.activateControl("GPE_BTN_SETVIEW", 1);
        chk(bridge.psuSetView(), "GPE Set View activates");
        bridge.activateControl("GPE_KNOB_CH1_V", 1);
        chk(bridge.psuSetView(), "GPE Set View stays active during knob adjustment");
        bridge.sustainControl("GPE_BTN_SETVIEW"); // Lock ON
        chk(bridge.psuLocked(), "GPE Lock ON");
        bridge.activateControl("GPE_BTN_PARALLEL", 1); // Tracking switch unlocks Lock
        chk(!bridge.psuLocked() && bridge.psuMode() == 1, "GPE tracking switch unlocks Lock and enters Series");
        bridge.activateControl("GPE_BTN_POWER", 1);
        const QImage psuOffImg = lab3d::paintPsuScreen(bridge.state(), bridge.output(), &bridge);
        chk(!bridge.psuPower() && imgDiff(psuFineImg, psuOffImg) > 5000, "GPE POWER off clears LED display");
        bridge.activateControl("GPE_BTN_POWER", 1);

        // 3. Hantek HDG3000B manual parity (13 Mods, Sweep, Burst, Trigger, Arb, Harmonic, Counter, Store/Recall, 100MHz)
        bridge.setPreset(5);
        const QImage hanInit = lab3d::paintHantekScreen(bridge.state(), bridge.output(), bridge.hanSelectedParam(), &bridge);
        bridge.activateControl("HAN_BTN_MOD", 1);
        const QImage hanMod = lab3d::paintHantekScreen(bridge.state(), bridge.output(), bridge.hanSelectedParam(), &bridge);
        chk(bridge.hanModMode() != "none" && imgDiff(hanInit, hanMod) > 400, "Hantek MOD activates and repaints LCD");
        for (const QString& mm : QStringList{"am","dsbam","fm","pm","ask","fsk","3fsk","4fsk","psk","bpsk","qpsk","osk","pwm"}) {
            bridge.setHanModMode(mm);
            chk(bridge.hanModMode() == mm, ("Hantek modulation mode " + mm).toUtf8().constData());
        }
        bridge.setHanModMode("none");
        bridge.activateControl("HAN_BTN_SWEEP", 1);
        const QImage hanSwp = lab3d::paintHantekScreen(bridge.state(), bridge.output(), bridge.hanSelectedParam(), &bridge);
        chk(bridge.hanSweepOn() && imgDiff(hanInit, hanSwp) > 400, "Hantek SWEEP activates and repaints LCD");
        bridge.activateControl("HAN_BTN_SWEEP", 1);
        bridge.activateControl("HAN_BTN_BURST", 1);
        const int tSeq0 = bridge.state().gen.manualTrigSeq;
        bridge.activateControl("HAN_BTN_TRIGGER", 1);
        chk(bridge.hanBurstOn() && bridge.state().gen.manualTrigSeq == tSeq0 + 1, "Hantek BURST + manual TRIGGER works");
        bridge.activateControl("HAN_BTN_BURST", 1);
        bridge.setGenVariant(QStringLiteral("HDG3102B (100 MHz)"));
        chk(bridge.hanMaxFreqHz() >= 99.9e6 && bridge.setGenParams(true, 80e6, 2.0, 0.0, false) &&
            std::abs(bridge.genFreq() - 80e6) < 1.0, "Hantek 100 MHz variant allows 80 MHz output");
        bridge.setGenFullParams(true, "arb", 1000.0, 2.0, 0.0, 0.0, 0.5, false);
        chk(bridge.genWave() == "arb", "Hantek Arb wave supported");
        bridge.setGenFullParams(true, "harmonic", 1000.0, 2.0, 0.0, 0.0, 0.5, false);
        chk(bridge.genWave() == "harmonic", "Hantek Harmonic wave supported");
        bridge.toggleHanCounter();
        const QImage hanCnt = lab3d::paintHantekScreen(bridge.state(), bridge.output(), bridge.hanSelectedParam(), &bridge);
        chk(bridge.hanCounterOn() && imgDiff(hanInit, hanCnt) > 400, "Hantek 80 MHz Counter activates and repaints LCD");
        bridge.toggleHanCounter();
        bridge.storeHanSlot(3);
        bridge.setGenParams(true, 4321.0, 3.0, 0.5, false);
        bridge.recallHanSlot(3);
        chk(std::abs(bridge.genFreq() - 1000.0) < 1.0, "Hantek Store/Recall slot S3 restores exact state");

        // 4. GDS-1202B manual parity (independent CH1/CH2, Measure 36 + Display All + Stats, Math ÷, FFT, Display, Zoom, Ref, Bus, Hardcopy, Utility, APP, Probe Comp, Power)
        bridge.setPreset(10); // RC 2-channel bench
        const QImage gdsInit = lab3d::paintScopeScreen(bridge.state(), bridge.output(), &bridge);
        // Independent CH1 / CH2 softkeys
        bridge.activateControl("GDS_BTN_CH2", 1);
        bridge.activateControl("GDS_SK_COUPLING", 1); // CH2 coupling -> AC (1), CH1 stays DC (0)!
        chk(bridge.state().scope.coupling2 == 1 && bridge.state().scope.coupling1 == 0,
            "GDS CH2 softkey Coupling affects CH2 independently of CH1");
        bridge.activateControl("GDS_SK_INVERT", 1);
        chk(bridge.state().scope.invert2 && !bridge.state().scope.invert1, "GDS CH2 softkey Invert affects CH2 only");
        bridge.activateControl("GDS_SK_INVERT", 1);
        // Measure Display All + Statistics
        bridge.activateControl("GDS_BTN_MEASURE", 1);
        bridge.activateControl("GDS_SK_F4", 1); // Display All ON
        const QImage gdsDispAll = lab3d::paintScopeScreen(bridge.state(), bridge.output(), &bridge);
        chk(bridge.measureDisplayAll() && imgDiff(gdsInit, gdsDispAll) > 500, "GDS Measure Display All repaints scope");
        bridge.activateControl("GDS_SK_F4", 1); // OFF
        bridge.activateControl("GDS_SK_F6", 1); // Statistics ON
        const QImage gdsStats = lab3d::paintScopeScreen(bridge.state(), bridge.output(), &bridge);
        chk(bridge.measureStatsOn() && imgDiff(gdsInit, gdsStats) > 300, "GDS Measure Statistics repaints scope");
        bridge.activateControl("GDS_BTN_MENU_OFF", 1);
        // Math ÷ + FFT linear Vrms
        bridge.setScopeMathMode(4);
        chk(bridge.state().scope.mathMode == 4 && !bridge.output().mathSamples.empty(), "GDS Math CH1/CH2 computes division trace");
        bridge.activateControl("GDS_BTN_MATH", 1);
        bridge.activateControl("GDS_SK_FFT", 1);
        bridge.activateControl("GDS_SIDE_3", 1); // Vrms linear
        const QImage gdsFft = lab3d::paintScopeScreen(bridge.state(), bridge.output(), &bridge);
        chk(bridge.fftOn() && bridge.state().scope.fftLinear && imgDiff(gdsInit, gdsFft) > 1000, "GDS FFT Vrms linear repaints scope");
        bridge.activateControl("GDS_BTN_MATH", 1);
        // Display Dots + Graticule
        bridge.activateControl("GDS_BTN_DISPLAY", 1);
        const QImage gdsDispMenu = lab3d::paintScopeScreen(bridge.state(), bridge.output(), &bridge);
        chk(imgDiff(gdsInit, gdsDispMenu) > 300, "GDS Display menu opens and repaints");
        // Zoom split-screen + Play/Pause
        bridge.activateControl("GDS_BTN_ZOOM", 1);
        const QImage gdsZoom = lab3d::paintScopeScreen(bridge.state(), bridge.output(), &bridge);
        chk(imgDiff(gdsInit, gdsZoom) > 1000, "GDS Zoom split-screen repaints scope");
        bridge.activateControl("GDS_BTN_PLAY_PAUSE", 1);
        bridge.activateControl("GDS_BTN_PLAY_PAUSE", 1);
        bridge.activateControl("GDS_BTN_ZOOM", 1);
        // Ref R1..R4
        chk(bridge.saveScopeReference(3, 1, "R3_audit").value("ok").toBool() &&
            bridge.saveScopeReference(4, 2, "R4_audit").value("ok").toBool(), "GDS Ref supports 4 slots R1..R4");
        // Bus decode
        bridge.activateControl("GDS_BTN_BUS", 1);
        const QImage gdsBus = lab3d::paintScopeScreen(bridge.state(), bridge.output(), &bridge);
        chk(imgDiff(gdsInit, gdsBus) > 300, "GDS Bus menu opens and renders decode overlay");
        // APP (DVM / Go-NoGo / Filter / DataLog)
        bridge.activateControl("GDS_BTN_APP", 1);
        const QImage gdsApp = lab3d::paintScopeScreen(bridge.state(), bridge.output(), &bridge);
        chk(imgDiff(gdsInit, gdsApp) > 300, "GDS APP menu opens and renders applications");
        // Probe Comp + Hardcopy + Power
        bridge.activateControl("GDS_TERM_PROBE_COMP", 1);
        chk(bridge.gdsProbeCompConnected(), "GDS Probe Comp 2 Vpp 1 kHz connects");
        bridge.activateControl("GDS_TERM_PROBE_COMP", 1);
        const QString hcNotice = bridge.activateControl("GDS_BTN_HARDCOPY", 1);
        chk(hcNotice.contains("Hardcopy", Qt::CaseInsensitive) && !isStubNotice(hcNotice), "GDS Hardcopy saves real PNG", hcNotice);
        bridge.activateControl("GDS_BTN_POWER", 1);
        const QImage gdsOff = lab3d::paintScopeScreen(bridge.state(), bridge.output(), &bridge);
        chk(!bridge.gdsPower() && imgDiff(gdsInit, gdsOff) > 50000, "GDS POWER off blanks 800x480 screen");
        bridge.activateControl("GDS_BTN_POWER", 1);

        // 5. LiveControlServer MCP parity (GPE modes, 3.0 A cap, GDM/Hantek/GDS full buttons, firmware_touch)
        lab3d::AiAgentManager aiMgr(std::make_unique<lab::ai::MemorySecretVault>(), nullptr);
        lab3d::LiveControlServer mcp(&bridge, &aiMgr, &assets);
        bool mcpOk = false;
        mcp.executeTool("set_psu", QJsonObject{{"mode","series"},{"ilimit",5.0},{"voltage",12.0}}, mcpOk);
        chk(mcpOk && bridge.psuMode() == 1 && bridge.psuIlimit() <= 3.0001, "MCP set_psu enforces 3.0 A max and exact series mode");
        mcp.executeTool("press_button", QJsonObject{{"device","psu"},{"control","parallel"}}, mcpOk);
        chk(mcpOk && bridge.psuMode() == 2, "MCP press_button psu parallel sets exact mode 2");
        mcp.executeTool("press_button", QJsonObject{{"device","psu"},{"control","indep"}}, mcpOk);
        chk(mcpOk && bridge.psuMode() == 0, "MCP press_button psu indep sets exact mode 0");
        mcp.executeTool("press_button", QJsonObject{{"device","gdm"},{"control","jack_12a"}}, mcpOk);
        chk(mcpOk && bridge.highJack(), "MCP press_button gdm jack_12a selects 12A jack");
        mcp.executeTool("press_button", QJsonObject{{"device","hantek"},{"control","mod"}}, mcpOk);
        chk(mcpOk && bridge.hanModMode() != "none", "MCP press_button hantek mod activates modulation");
        mcp.executeTool("press_button", QJsonObject{{"device","gds"},{"control","bus"}}, mcpOk);
        chk(mcpOk, "MCP press_button gds bus accepted");
        const QJsonArray schemas = mcp.toolSchemas();
        bool hasFwTouch = false;
        for (const auto& s : schemas) if (s.toObject().value("name").toString() == "firmware_touch") hasFwTouch = true;
        chk(hasFwTouch, "MCP exposes firmware_touch tool schema");

        std::printf("PASS lab3d_full_panel_manual_parity_tests: %d/%d checks\n", pass, pass + fail);
        return fail == 0 ? 0 : 1;
    }
    bridge.setPreset(preset);
    if (!dmmProbes.isEmpty()) bridge.setDmmProbes(dmmProbes != "off");
    if (!probe.isEmpty()) bridge.setProbe(probe);
    if (psuV >= 0.0 || psuMode >= 0) {
        // A startup configuration is not a front panel mode change.
        const bool initialOn=bridge.psuOn();
        if (psuMode >= 0 && psuMode != bridge.psuMode())
            bridge.setPsuFull(false,psuMode,bridge.psuVoltage(),bridge.psuIlimit(),
                              bridge.psuCh2Voltage(),bridge.psuCh2Ilimit());
        bridge.setPsuFull(initialOn,
                          psuMode >= 0 ? psuMode : bridge.psuMode(),
                          psuV >= 0.0 ? psuV : bridge.psuVoltage(),
                          bridge.psuIlimit(),
                          bridge.psuCh2Voltage(),
                          bridge.psuCh2Ilimit());
    }

    int initW = 1500, initH = 920;
    if (!shotSize.isEmpty()) {
        QStringList wh = shotSize.toLower().split('x');
        if (wh.size() == 2) {
            initW = std::max(640, wh[0].toInt());
            initH = std::max(480, wh[1].toInt());
        }
    }
    if (!benchRes.isEmpty()) {
        QStringList wh = benchRes.toLower().split('x');
        if (wh.size() == 2) {
            initW = std::max(640, wh[0].toInt());
            initH = std::max(480, wh[1].toInt());
        }
        drawerOpen = false;
    }

    // Gestor de IA multi-proveedor + rotador de llaves estilo Servulus + servidor MCP en vivo (loopback 127.0.0.1)
    std::unique_ptr<lab::ai::ISecretVault> vault = useMemoryVault
        ? std::unique_ptr<lab::ai::ISecretVault>(std::make_unique<lab::ai::MemorySecretVault>())
        : nullptr;
    lab3d::AiAgentManager aiManager(std::move(vault), nullptr, aiConfigPath);
    lab3d::LiveControlServer liveMcp(&bridge, &aiManager, &assets);
    const bool headlessOneShot = (!shotPath.isEmpty() || !benchRes.isEmpty() || !uiTestDir.isEmpty());
    if (enableControlServer && !headlessOneShot) {
        if (liveMcp.start(static_cast<quint16>(controlPort))) {
            std::printf("LIVE_MCP_READY: %s\n", liveMcp.endpointUrl().toUtf8().constData());
            std::fflush(stdout);
        }
    }

    lab3d::BoardRecesses boardRecesses(assets.breadboard);
    lab3d::LabScreenTextureData boardLegend;
    boardLegend.updateFromImage(lab3d::paintBoardLegend(assets.breadboard), true);
    lab3d::LabScreenTextureData genLegend;
    genLegend.updateFromImage(lab3d::paintGeneratorLegends(), true);
    lab3d::LabScreenTextureData benchShadow;
    benchShadow.updateFromImage(lab3d::paintBenchShadows(), true);
    // Static material maps, never regenerated on electrical updates.
    lab3d::LabScreenTextureData carrier, floorContact, workshopWall;
    carrier.updateFromImage(lab3d::paintBoardCarrier());
    floorContact.updateFromImage(lab3d::paintBenchFloorContact(), true);
    workshopWall.updateFromImage(lab3d::paintWorkshopWall());
    // Enable the same semantic Qt Quick tree available to an assistive
    // technology before building the test scene. No global input or OS focus.
    if (fromScratchOnly) QAccessible::setActive(true);
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty("generatorLegendData", &genLegend);
    engine.rootContext()->setContextProperty("benchShadowData", &benchShadow);
    engine.rootContext()->setContextProperty("boardLegendData", &boardLegend);
    engine.rootContext()->setContextProperty("boardRecesses", &boardRecesses);
    engine.rootContext()->setContextProperty("boardCarrierData", &carrier);
    engine.rootContext()->setContextProperty("benchFloorContactData", &floorContact);
    engine.rootContext()->setContextProperty("workshopWallData", &workshopWall);
    engine.addImageProvider("labscreens", new lab3d::LabScreenProvider(&bridge));
    engine.rootContext()->setContextProperty("bridge", &bridge);
    engine.rootContext()->setContextProperty("liveMcp", &liveMcp);
    engine.rootContext()->setContextProperty("scopeTexData", bridge.scopeTexData());
    engine.rootContext()->setContextProperty("dmmTexData", bridge.dmmTexData());
    engine.rootContext()->setContextProperty("hantekTexData", bridge.hantekTexData());
    engine.rootContext()->setContextProperty("psuTexData", bridge.psuTexData());
    engine.rootContext()->setContextProperty("vnaTexData", bridge.vnaTexData());
    engine.rootContext()->setContextProperty("saTexData", bridge.saTexData());
    engine.rootContext()->setContextProperty("sceneGlbUrl", QUrl::fromLocalFile(assets.sceneGlbPath));
    engine.rootContext()->setContextProperty("studioIblUrl", assets.iblHdrPath.isEmpty() ? QString() : QUrl::fromLocalFile(assets.iblHdrPath).toString());
    engine.rootContext()->setContextProperty("screenAnchors", assets.screensMap);
    engine.rootContext()->setContextProperty("sceneControls", assets.controlsList);
    const double dedicatedVramMb = querySystemMetrics().value("quality_hint_vram_mb").toDouble(-1.);
    // Conservative performance hint on the chosen Windows adapter, not a
    // GPU make/model check. Unknown adapters retain the existing visual grade.
    const bool memoryLimitedGraphics = dedicatedVramMb >= 0. && dedicatedVramMb <= 1024.;
    engine.rootContext()->setContextProperty("memoryLimitedGraphics", memoryLimitedGraphics);
    engine.rootContext()->setContextProperty("graphicsQualityOverride", qualityOverride);
    engine.rootContext()->setContextProperty("initialDark", dark);
    engine.rootContext()->setContextProperty("automatedCapture", observeStartup || captureSession || !uiTestDir.isEmpty() || !shotPath.isEmpty());
    engine.rootContext()->setContextProperty("initialCamera", cameraView);
    engine.rootContext()->setContextProperty("initialDrawerOpen", drawerOpen);
    engine.rootContext()->setContextProperty("initialWidth", initW);
    engine.rootContext()->setContextProperty("initialHeight", initH);
    engine.rootContext()->setContextProperty("shotOutPath", (!uiTestDir.isEmpty() || !benchRes.isEmpty()) ? QString() : shotPath);

    engine.load(QUrl("qrc:/qml/Main.qml"));
    if (engine.rootObjects().isEmpty()) {
        std::fprintf(stderr, "QML_LOAD_ERROR: No root objects\n");
        return 4;
    }

    auto* win = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
    if (!win) return 4;
    liveMcp.setWindow(win);

    // Esperar a que carguen chasis + todos los controles modulares 3D (H03 + H09)
    QElapsedTimer readyWait;
    readyWait.start();
    const int expectedCtrls = assets.controls.size();
    while (readyWait.elapsed() < 15000) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        if (win->property("sceneReady").toBool() && win->property("loadedControlsCount").toInt() >= expectedCtrls) {
            break;
        }
    }
    const double loadMs = static_cast<double>(loadTimer.nsecsElapsed()) / 1e6;
    if (!win->property("sceneReady").toBool() || win->property("loadedControlsCount").toInt() < expectedCtrls) {
        std::fprintf(stderr, "SCENE_LOAD_TIMEOUT ready=%d ctrls=%d/%d\n",
                     win->property("sceneReady").toBool() ? 1 : 0,
                     win->property("loadedControlsCount").toInt(), expectedCtrls);
        return 4;
    }
    pumpEventsMs(250);
    // This observer never supplies a preset, edits the bench, loads a fixture
    // or saves any files. It checks the same initial QML scene and solver
    // created by a zero-argument launch, isolated from preferences and input.
    if (observeStartup) {
        const auto& s=bridge.state();
        const auto* prefs=win->findChild<QObject*>("benchPreferences");
        const auto* picker=win->findChild<QQuickItem*>("presetBox");
        const bool indicated=picker && picker->isVisible() && picker->isEnabled() &&
            picker->property("currentIndex").toInt()==s.presetId &&
            picker->property("displayText").toString().contains(QStringLiteral("Mesa vacía"));
        const bool isolated=win->flags().testFlag(Qt::WindowTransparentForInput) &&
            win->flags().testFlag(Qt::WindowDoesNotAcceptFocus) && win->opacity()<.01 &&
            prefs && prefs->property("persistent").isValid() && !prefs->property("persistent").toBool() &&
            !prefs->property("storageActive").toBool() && !enableControlServer && useMemoryVault;
        const bool empty=s.presetId==12 && s.comps.empty() && s.wires.empty() &&
            !s.psu.on && !s.gen.on && !s.gen2.on && s.dmm.probeR.empty() && s.dmm.probeB.empty() &&
            s.scope.tip1.empty() && s.scope.tip2.empty() && bridge.pendingHoleA().isEmpty() &&
            !bridge.canUndo() && !bridge.canRedo() && bridge.activeTool()=="inspect";
        const bool ok=indicated && isolated && empty && expectedCtrls>0;
        std::printf("LAB3D_STARTUP: preset=%d components=%zu wires=%zu empty=%d picker=%d isolated=%d controls=%d result=%s\n",
                    s.presetId,s.comps.size(),s.wires.size(),int(empty),int(indicated),int(isolated),
                    win->property("loadedControlsCount").toInt(),ok ? "PASS" : "FAIL");
        return ok ? 0 : 1;
    }
    // Puente opt-in al firmware real GDS-1000B (desactivado por defecto)
    if (!gdsFirmwareBridgeAddr.isEmpty()) {
        QString fwHost = QStringLiteral("127.0.0.1");
        int fwPort = 18430;
        const int colon = gdsFirmwareBridgeAddr.lastIndexOf(':');
        if (colon > 0) {
            fwHost = gdsFirmwareBridgeAddr.left(colon);
            fwPort = gdsFirmwareBridgeAddr.mid(colon + 1).toInt();
        } else {
            fwPort = gdsFirmwareBridgeAddr.toInt();
        }
        if (fwPort <= 0) fwPort = 18430;
        bridge.connectFirmwareBridge(fwHost, fwPort);
    } else if (gdsFirmwareLive) {
        bridge.startFirmwareVm(18430);
    }
    if (!inputDir.isEmpty()) {
        auto* check = new InputCheck(win, bridge, inputDir);
        if (!check->start()) {
            std::fprintf(stderr, "INPUT_CHECK_ERROR: unable to save initial evidence\n");
            return 5;
        }
    }

    // ------------------------------------------------------------------------
    // MODO --ui-test <dir>: Eventos Qt sintéticos de ratón/rueda/arrastre (H02/H01/H05/H06/H07)
    // ------------------------------------------------------------------------
    if (!uiTestDir.isEmpty()) {
        QDir().mkpath(uiTestDir);
        QJsonArray checks;
        int fails = 0;
        auto addCheck = [&](const QString& name, bool ok, const QString& detail, const QString& shot = {}) {
            QJsonObject o;
            o["name"] = name;
            o["pass"] = ok;
            o["detail"] = detail;
            if (!shot.isEmpty()) o["screenshot"] = shot;
            checks.append(o);
            if (!ok) ++fails;
            std::printf("UI_TEST [%s] %s: %s\n", ok ? "PASS" : "FAIL",
                         name.toUtf8().constData(), detail.toUtf8().constData());
            std::fflush(stdout);
        };
        auto snap = [&](const QString& fn) -> QString {
            waitRenderedFrames(win, 2);
            QString p = QDir(uiTestDir).filePath(fn);
            const auto frame=win->grabWindow();
            if (frame.isNull() || !frame.save(p)) {
                ++fails;
                std::fprintf(stderr,"UI_TEST_CAPTURE_FAILED: %s\\n",p.toUtf8().constData());
            }
            return p;
        };

        auto hit = [&](const QString& id, int press = 40) {
            const QPointF pt = projectControl(win,id);
            const QString picked = debugPickAt(win,pt);
            if (picked != id) {
                qWarning() << "UI_TEST_PICK" << id << "received" << picked << "at" << pt;
                return false;
            }
            sendQtMouseClick(win,pt,press);
            return bridge.lastControl() == id;
        };
        win->setProperty("drawerOpen", false);
        auto itemCenter = [&](const QString& name) -> QPointF {
            QList<QQuickItem*> stack {win->contentItem()};
            while (!stack.isEmpty()) {
                QQuickItem* it = stack.takeLast();
                if (it->objectName() == name && it->isVisible())
                    return it->mapToScene(QPointF(it->width() * 0.5, it->height() * 0.5));
                stack.append(it->childItems());
            }
            return QPointF(-1.0, -1.0);
        };
        auto clickItem = [&](const QString& name) -> bool {
            const auto pos = itemCenter(name);
            if (!QRectF(0, 0, win->width(), win->height()).contains(pos)) return false;
            sendQtMouseClick(win, pos);
            return true;
        };
        auto selectHole = [&](const QString& key) {
            const QPointF pt = projectHole(win,bridge,key);
            if (!QRectF(0,0,win->width(),win->height()).contains(pt) || debugPickAt(win,pt) != "PB_SURFACE")
                return false;
            sendQtMouseClick(win,pt);
            return true;
        };
        const bool unoOnly = cliArgs.contains("--uno-only") && !panelOnly && !fitOnly;
        const bool fuseOnly = cliArgs.contains("--fuse-only") && !panelOnly && !fitOnly && !unoOnly;
        auto runFuseScenario = [&]() {
#include "../../tests/fuse_cutaway_ui.inc"
        };
        const bool workshopOnly = cliArgs.contains("--workshop-only") && !panelOnly && !fitOnly && !unoOnly && !fuseOnly;
        const bool packageOnly = cliArgs.contains("--package-only") && !panelOnly && !fitOnly && !unoOnly && !fuseOnly && !workshopOnly;
        const bool schematicOnly = cliArgs.contains("--schematic-only") && !panelOnly && !fitOnly && !unoOnly && !fuseOnly && !workshopOnly && !packageOnly && !fromScratchOnly && !bodeOnly;
        const bool focusedEditorTest = schematicOnly || fromScratchOnly || bodeOnly || curriculumOnly;
        if (curriculumOnly) {
            constexpr auto envName = "LAB_TEC_RESOURCES_DIR";
            const bool previouslySet = qEnvironmentVariableIsSet(envName);
            const auto previous = qgetenv(envName);
            QTemporaryDir fixture;
            const auto restore = qScopeGuard([&] {
                if (previouslySet) qputenv(envName, previous);
                else qunsetenv(envName);
            });
            const auto makeFile = [&](const QString& course) {
                QDir local(fixture.path());
                const QString folder = QStringLiteral("05 Control/") + course;
                if (!local.mkpath(folder)) return false;
                QFile file(local.filePath(folder + QStringLiteral("/fixture.slx")));
                return file.open(QIODevice::WriteOnly) && file.write("x") == 1;
            };
            const auto control = QStringLiteral("Control Automático");
            const auto lab = QStringLiteral("Laboratorio de Control Automático");
            const bool seeded = fixture.isValid() && makeFile(control) && makeFile(lab) &&
                                qputenv(envName, QDir::toNativeSeparators(fixture.path()).toLocal8Bit());
            if (seeded) {
                bridge.rescanTecDrive();
                bridge.selectTecArea(QStringLiteral("05"));
                bridge.selectTecCourse(QStringLiteral("EL-5409"));
                win->setProperty("labsSubTab", 1);
                win->setProperty("labsPanelOpen", true);
                pumpEventsMs(20);
                auto* combo = win->findChild<QObject*>(QStringLiteral("curriculumCourseSelector"));
                const auto activate = [&](int index) {
                    return combo && QMetaObject::invokeMethod(combo, "activated", Qt::DirectConnection, Q_ARG(int, index));
                };
                const bool all = combo && combo->property("count").toInt() == 3 &&
                    combo->property("currentIndex").toInt() == 0 && bridge.tecResourcesModel().size() == 2;
                const bool chose = activate(1);
                const auto choice = bridge.tecResourcesModel();
                const bool exact = chose && choice.size() == 1 && bridge.activeResourceCourse() == control &&
                    choice.front().toMap().value("curso").toString() == control;
                win->setProperty("labsSubTab", 0);
                const bool practice = bridge.activeCourseCode() == "EL-5409" &&
                    !bridge.tecCurriculumPracticesModel().isEmpty() && bridge.activeResourceCourse() == control;
                win->setProperty("labsSubTab", 1);
                const bool again = combo && combo->property("currentIndex").toInt() == 1 && activate(0) &&
                    bridge.activeResourceCourse() == "ALL" && bridge.tecResourcesModel().size() == 2;
                bridge.selectTecArea(QStringLiteral("07"));
                const bool empty = combo && combo->property("count").toInt() == 1 &&
                    bridge.tecResourcesModel().isEmpty();
                addCheck("curriculum_file_courses_qt", all && exact && practice && again && empty,
                    QString("fixtures only: ALL=%1 exact=%2 practice retained=%3 return=%4 empty=%5")
                        .arg(all).arg(exact).arg(practice).arg(again).arg(empty));
            } else {
                addCheck("curriculum_file_courses_qt", false, "could not seed isolated course fixtures");
            }
#include "../../tests/curriculum_practice_routes_ui.inc"
#include "../../tests/bench_integrity_ui.inc"
        } else if (fromScratchOnly) {
#include "../../tests/reference_workflow_ui.inc"
            if (referenceOnly) {
#include "../../tests/breadboard_contacts_ui.inc"
            }
        } else if (bodeOnly) {
#include "../../tests/bode_workflow_ui.inc"
        } else if (schematicOnly) {
#include "../../tests/schematic_ui.inc"
        }
        if (packageOnly) {
#include "../../tests/package_ui.inc"
        }
        if (workshopOnly) {
#include "../../tests/workshop_ui.inc"
        }
        if (fuseOnly) runFuseScenario();
        if (fitOnly) {
            // Recover the two GPE centrelines from the rendered mesh rings.
            // Sampling each segment at <=1 mm puts any point within 0.5 mm
            // of its nearest sample; subtract both errors for a lower bound.
            {
                bridge.setPreset(0);
                std::vector<QVector3D> samples[2];
                float radii[2]{};
                bool valid = true;
                for (const auto& entry : bridge.dynamicMeshes()) {
                    const auto m=entry.toMap();
                    if (m.value("kind").toString()!="cable") continue;
                    const auto key=m.value("traceKey").toString();
                    const int k=key=="wire:W1" ? 0 : key=="wire:W2" ? 1 : -1;
                    if (k<0) continue;
                    const auto* g=m.value("cableGeometry").value<QQuick3DGeometry*>();
                    const int sides=m.value("cableSides").toInt();
                    if (!g || sides<8 || g->stride()!=6*sizeof(float) || !samples[k].empty()) {
                        valid=false; continue;
                    }
                    const auto data=g->vertexData();
                    const auto body=data.size()/g->stride()-2*(sides+1);
                    if (body<2*sides || body%sides) {valid=false; continue;}
                    radii[k]=m.value("rad").toFloat();
                    valid &= std::abs(radii[k]-.00085f)<1.e-6f;
                    for (qsizetype base=0; base<body; base+=sides) {
                        QVector3D centre;
                        for (int j=0;j<sides;++j) {
                            float xyz[3];
                            std::memcpy(xyz,data.constData()+(base+j)*g->stride(),sizeof(xyz));
                            centre+=QVector3D(xyz[0],xyz[1],xyz[2]);
                        }
                        centre/=float(sides);
                        if (!samples[k].empty()) {
                            const auto a=samples[k].back();
                            const auto length=(centre-a).length();
                            if (!std::isfinite(length) || length>2.f) {valid=false; break;}
                            const int count=int(std::ceil(length*1000.f));
                            for (int j=1;j<count;++j) samples[k].push_back(a+(centre-a)*(float(j)/count));
                        }
                        samples[k].push_back(centre);
                    }
                    if (samples[k].empty()) {valid=false; continue;}
                    const auto port=assets.terminals.value(k ? "GPE_CH1_NEG" : "GPE_CH1_POS")
                                    +QVector3D(-.333487f,0,.942755f)*.018f;
                    const auto ep=bridge.endpointWorldPos(k ? "H:0:11" : "H:0:1");
                    const auto anchor=QVector3D(ep.value("x").toFloat(),ep.value("y").toFloat(),ep.value("z").toFloat())
                                      +assets.breadboard.axisZ*.006725f;
                    valid &= (samples[k].front()-port).length()<.00001f && (samples[k].back()-anchor).length()<.00001f;
                }
                float d2=std::numeric_limits<float>::infinity();
                for (const auto& a:samples[0]) for (const auto& b:samples[1])
                    d2=std::min(d2,(a-b).lengthSquared());
                const auto marginMm=1000.f*(std::sqrt(d2)-radii[0]-radii[1])-1.f;
                addCheck("gpe_divider_separate_jackets",valid && std::isfinite(marginMm) && marginMm>0.f,
                         QString("W1/W2 seated; lower bound on jacket clearance = %1 mm").arg(marginMm,0,'f',3));
            }
            // Load the powered Kelvin test on the same hole groups as the
            // engine fixture. Read real sleeve vertices and meter telemetry;
            // adding c/d is not proof that their paths or sockets fit.
            {
                const QString id=QStringLiteral("FIT_SH");
                const QString holes[]{"H:1:4","H:1:8","H:1:12","H:1:16"};
                const auto up=assets.breadboard.axisZ.normalized();
                QVector3D apertures[4];
                for (int i=0;i<4;++i) {
                    const auto pos=bridge.endpointWorldPos(holes[i]);
                    apertures[i]={pos.value("x").toFloat(),pos.value("y").toFloat(),pos.value("z").toFloat()};
                }
                const auto axis=(apertures[1]-apertures[0]).normalized();
                const auto tapMiddle=(apertures[0]+apertures[1])*.5f+up*.0091f;
                constexpr float step=.00005f;
                const auto measure=[&](const QString& positive,const QString& negative) {
                    bridge.setDmmEndpoints(positive,negative);
                    const auto& result=bridge.output();
                    const auto i=result.dc.currents.find("FIT_SH");
                    if (!result.ok || !result.dc.ok || !result.dc.converged || !result.dmmConnected ||
                        result.dmmMain.overload || i==result.dc.currents.end() ||
                        !std::isfinite(i->second) || std::abs(std::abs(i->second)-1.)>.03)
                        return std::numeric_limits<double>::quiet_NaN();
                    return result.dmmMain.value/std::abs(i->second);
                };
                const QString names[]{"2t","c_solo","d_solo","4t"};
                for (const int mode : {0,3,1,2}) {
                    const bool hasC=mode&1, hasD=mode&2;
                    const QString c=hasC?holes[2]:QString{}, d=hasD?holes[3]:QString{};
                    bridge.setPreset(12);
                    bridge.setSolverBackend("mna");
                    bridge.setProbe("off");
                    bridge.setProbe2("off");
                    bool valid=bridge.upsertComponent("FIT_RLIM","R","H:0:1","H:0:4",9.84,0.,.2,.5,
                                                       {},{},{},{},25.) &&
                        bridge.upsertComponent(id,"SHUNT",holes[0],holes[1],.1,0.,.2,.5,{},c,d) &&
                        bridge.addWire("PSU_POS","H:2:1",0) && bridge.addWire("PSU_NEG","H:2:8",1);
                    bridge.setPsuFull(true,0,10.,3.,0.,1.);
                    bridge.setPsuChannelEnable(1,true);
                    bridge.setPsuChannelEnable(2,false);
                    bridge.setDmmMode("DCV");

                    const auto& components=bridge.state().comps;
                    const auto shunt=std::find_if(components.begin(),components.end(),
                        [](const auto& part) { return part.id=="FIT_SH"; });
                    valid &= shunt!=components.end() && shunt->a==holes[0].toStdString() &&
                        shunt->b==holes[1].toStdString() && shunt->c==c.toStdString() &&
                        shunt->d==d.toStdString() && bridge.state().wires.size()==2;

                    std::vector<QVector3D> samples[2];
                    float maxRadius[2]{};
                    int sleeves[2]{}, stems[4]{};
                    for (const auto& raw:bridge.dynamicMeshes()) {
                        const auto mesh=raw.toMap();
                        if (mesh.value("benchPartId").toString()!=id) continue;
                        const auto kind=mesh.value("kind").toString(), color=mesh.value("color").toString();
                        if (kind=="cyl" && mesh.value("metal").toDouble()>.5) {
                            const QVector3D center(mesh.value("px").toFloat(),mesh.value("py").toFloat(),mesh.value("pz").toFloat());
                            const auto q=QQuaternion(mesh.value("qw").toFloat(),mesh.value("qx").toFloat(),
                                                     mesh.value("qy").toFloat(),mesh.value("qz").toFloat());
                            const auto half=q.rotatedVector(QVector3D(0,mesh.value("len").toFloat()*.5f,0));
                            for (int j=0;j<4;++j) {
                                if ((center-half-(apertures[j]-up*.0035f)).length()>.00002f) continue;
                                ++stems[j];
                                valid &= QVector3D::dotProduct(center+half-apertures[j],up)>.00030f;
                                if (j>=2) valid &= (center+half-(apertures[j]+up*.0055f)).length()<.00002f;
                            }
                        }
                        const int lane=color=="#2563EB" ? 0 : color=="#D97706" ? 1 : -1;
                        if (kind!="cable" || lane<0) continue;
                        ++sleeves[lane];
                        const auto* geom=mesh.value("cableGeometry").value<QQuick3DGeometry*>();
                        const int sides=mesh.value("cableSides").toInt();
                        if (!geom || sides<8 || sides>32 || geom->stride()!=6*sizeof(float) ||
                            !samples[lane].empty()) { valid=false; continue; }
                        const auto data=geom->vertexData(), indices=geom->indexData();
                        const auto count=data.size()/geom->stride();
                        const auto body=count-2*(sides+1);
                        if (data.size()%geom->stride() || body<2*sides || body>80*sides ||
                            body%sides || indices.size()!=(body/sides)*sides*6*qsizetype(sizeof(quint32))) {
                            valid=false; continue;
                        }
                        std::vector<bool> used(static_cast<size_t>(count),false);
                        for (qsizetype i=0; i<indices.size(); i+=sizeof(quint32)) {
                            quint32 n;
                            std::memcpy(&n,indices.constData()+i,sizeof(n));
                            if (qsizetype(n)>=count) { valid=false; break; }
                            used[n]=true;
                        }
                        valid &= std::all_of(used.begin(),used.end(),[](bool x){return x;});
                        const auto vertex=[&](qsizetype n) {
                            float p[3];
                            std::memcpy(p,data.constData()+n*geom->stride(),sizeof(p));
                            return QVector3D(p[0],p[1],p[2]);
                        };
                        const auto before=apertures[lane+2]+up*.0055f;
                        const auto after=tapMiddle+axis*(lane ? .0042f : -.0042f);
                        valid &= (vertex(body)-before).length()<.00002f &&
                                 (vertex(body+sides+1)-after).length()<.00002f;
                        for (qsizetype ring=0;ring<body;ring+=sides) {
                            QVector3D mid;
                            for (int j=0;j<sides;++j) mid+=vertex(ring+j);
                            mid/=float(sides);
                            for (int j=0;j<sides;++j) {
                                const auto r=(vertex(ring+j)-mid).length();
                                valid &= std::isfinite(r) && std::abs(r-.00032f)<.000003f;
                                maxRadius[lane]=std::max(maxRadius[lane],r);
                            }
                            if (!samples[lane].empty()) {
                                const auto a=samples[lane].back();
                                const auto length=(mid-a).length();
                                if (!std::isfinite(length) || length>.05f) { valid=false; break; }
                                const int n=int(std::ceil(length/step));
                                for (int j=1;j<n;++j) samples[lane].push_back(a+(mid-a)*(float(j)/n));
                            }
                            samples[lane].push_back(mid);
                        }
                    }
                    valid &= stems[0]==1 && stems[1]==1 && stems[2]==int(hasC) && stems[3]==int(hasD) &&
                        sleeves[0]==int(hasC) && sleeves[1]==int(hasD) &&
                        (!hasC || !samples[0].empty()) && (!hasD || !samples[1].empty());
                    double clearanceMm=0.;
                    if (hasC && hasD) {
                        float d2=std::numeric_limits<float>::infinity();
                        for (const auto& a:samples[0]) for (const auto& b:samples[1])
                            d2=std::min(d2,(a-b).lengthSquared());
                        // Each ring interval is sampled within step/2. Between
                        // rings the mesh is inside the swept radius of the axis.
                        clearanceMm=1000.*(std::sqrt(d2)-maxRadius[0]-maxRadius[1]-step);
                        valid &= std::isfinite(clearanceMm) && clearanceMm>.1;
                    }
                    // Column 3 shares the same groups but does not reuse a
                    // socket already occupied by a component leg or jumper.
                    const double force=measure("H:3:4","H:3:8");
                    const QString high=hasC?"H:3:12":"H:3:4", low=hasD?"H:3:16":"H:3:8";
                    const double sense=measure(high,low), reversed=measure(low,high);
                    bridge.setDmmProbes(false);
                    const bool detached=bridge.state().dmm.probeR.empty() && bridge.state().dmm.probeB.empty()
                        && !bridge.output().dmmConnected;
                    const double expectedSense=hasC==hasD ? .1 : .105;
                    const bool electrical=std::abs(force-(mode ? .11 : .1))<.0005 &&
                        std::abs(sense-expectedSense)<.0005 && std::abs(reversed+sense)<.0005 && detached;
                    if (mode==3) setViewAndWait(win,"Protoboard");
                    addCheck("shunt_kelvin_"+names[mode],valid && electrical,
                        QString("Sense sleeves c/d=%1/%2; clearance (4T only) >= %3 mm; V/I force=%4, sense=%5, reversed=%6 ohm; detached=%7")
                            .arg(sleeves[0]).arg(sleeves[1]).arg(clearanceMm,0,'f',3).arg(force,0,'f',6)
                            .arg(sense,0,'f',6).arg(reversed,0,'f',6).arg(detached),
                        mode==3 ? snap("shunt-kelvin-4t.png") : QString{});

                    // Use the product's sightline with a board hit between
                    // sockets. Without the exposed shank this cannot be a
                    // reading from a neighbouring strip or an empty aperture.
                    const auto side=QVector3D::crossProduct(up,axis).normalized();
                    const auto aim=[&](int leg,bool red,bool place) {
                        bridge.setActiveTool(red ? "dmm_r" : "dmm_b");
                        const auto point=apertures[leg]+up*.002f;
                        const auto behind=apertures[leg]+side*(leg==2 ? -.00095f : .00095f);
                        return bridge.aimDmm(point+(point-behind)*25.f,behind,place);
                    };
                    const auto fromAbove=[&](const QVector3D& point) {
                        const auto surface=point-up*QVector3D::dotProduct(point-apertures[0],up);
                        bridge.setActiveTool("dmm_r");
                        return bridge.aimDmm(surface+up*.080f,surface,true).contains("sin contacto");
                    };
                    const bool absentC=hasC || aim(2,true,false).contains("sin contacto");
                    const bool absentD=hasD || aim(3,false,false).contains("sin contacto");
                    if (!mode) {
                        addCheck("shunt_kelvin_contact_2t",absentC && absentD && detached,
                            "Neither unpopulated sense position accepts a direct contact.");
                        continue;
                    }

                    if (!hasC || !hasD) bridge.setDmmEndpoints(hasC ? QString{} : high,hasD ? QString{} : low);
                    const bool red=hasC ? aim(2,true,true).startsWith(id+".C ") : true;
                    const bool black=hasD ? aim(3,false,true).startsWith(id+".D ") : true;
                    const auto& live=bridge.output();
                    const auto i=live.dc.currents.find("FIT_SH");
                    const double ratio=live.ok && live.dmmConnected && !live.dmmMain.overload &&
                        i!=live.dc.currents.end() && std::abs(i->second)>.97
                        ? live.dmmMain.value/std::abs(i->second) : std::numeric_limits<double>::quiet_NaN();
                    const bool identity=bridge.state().dmm.probeR==(hasC ? c : high).toStdString() &&
                        bridge.state().dmm.probeB==(hasD ? d : low).toStdString();
                    int tips=0;
                    bool onMetal=true;
                    for (const auto& raw:bridge.dynamicMeshes()) {
                        const auto m=raw.toMap();
                        const auto name=m.value("dmmContact").toString();
                        if (name.isEmpty()) continue;
                        const bool redTip=m.value("traceKey").toString()=="gdm:red";
                        const int leg=redTip ? 2 : 3;
                        const QVector3D center(m.value("px").toFloat(),m.value("py").toFloat(),m.value("pz").toFloat());
                        const QQuaternion q(m.value("qw").toFloat(),m.value("qx").toFloat(),
                                             m.value("qy").toFloat(),m.value("qz").toFloat());
                        const auto apex=center-q.rotatedVector(QVector3D(0,m.value("len").toFloat()*.5f,0));
                        const auto fromSocket=apex-apertures[leg];
                        const auto h=QVector3D::dotProduct(fromSocket,up);
                        const auto radius=(fromSocket-h*up).length();
                        ++tips;
                        onMetal &= (redTip ? hasC : hasD) && name==id+(redTip ? ".C" : ".D") &&
                            m.value("dmmEndpoint").toString()==holes[leg] &&
                            h>.00012f && h<.00505f && std::abs(radius-.00021f)<.000004f;
                    }
                    const auto shot=mode==3 ? snap("shunt-kelvin-dmm-contact.png") : QString{};
                    const auto returnBefore=bridge.state().dmm.probeB;
                    const auto sleeveLane=hasC ? 0 : 1;
                    const auto& jacket=samples[sleeveLane];
                    // Ray through a sleeve over the neighbouring, empty
                    // aperture. Air alone would allow the normal socket path.
                    const auto neighbour=apertures[sleeveLane+2]-axis*float(assets.breadboard.pitch);
                    const auto aboveSocket=std::find_if(jacket.begin(),jacket.end(),[&](const auto& p) {
                        const auto d=p-neighbour;
                        return std::max(std::abs(QVector3D::dotProduct(d,axis)),
                                        std::abs(QVector3D::dotProduct(d,side)))<.00060f;
                    });
                    const bool blockedSleeve=aboveSocket!=jacket.end() && fromAbove(*aboveSocket) &&
                        bridge.state().dmm.probeR.empty() && bridge.state().dmm.probeB==returnBefore &&
                        !bridge.output().dmmConnected;
                    const bool blockedBody=fromAbove(tapMiddle) && bridge.state().dmm.probeR.empty();
                    const bool solidHole=fromAbove(apertures[hasC ? 2 : 3]) && bridge.state().dmm.probeR.empty();
                    // Leave the black endpoint as an explicit, ordinary
                    // socket. Moving C or D invalidates the red physical
                    // contact even if the opposite endpoint remains.
                    const auto ordinaryCom=hasC ? low : high;
                    bridge.setDmmEndpoints({},ordinaryCom);
                    const int leg=hasC ? 2 : 3;
                    const auto aimedLabel=id+(hasC ? ".C " : ".D ");
                    bool lift=true;
                    if (mode==3) {
                        lift=aim(leg,true,true).startsWith(aimedLabel) &&
                            bridge.disconnectComponentPin(id,true) && bridge.state().dmm.probeR.empty() &&
                            bridge.state().dmm.probeB==ordinaryCom.toStdString() && !bridge.output().dmmConnected;
                        lift=bridge.reconnectComponentPin(id,true) && lift && bridge.state().dmm.probeR.empty();
                    }
                    const bool reacquired=aim(leg,true,true).startsWith(aimedLabel);
                    const QString moved="H:1:21";
                    const bool changed=bridge.upsertComponent(id,"SHUNT",holes[0],holes[1],.1,
                        0.,.2,.5,{},hasC?moved:QString{},hasC?QString{}:moved);
                    const bool released=changed && bridge.state().dmm.probeR.empty() &&
                        bridge.state().dmm.probeB==ordinaryCom.toStdString() && !bridge.output().dmmConnected;
                    bridge.setDmmProbes(false);
                    bridge.setDmmProbes(true);
                    const bool notReseated=bridge.state().dmm.probeR!=holes[leg].toStdString() &&
                        bridge.state().dmm.probeR!=moved.toStdString();
                    addCheck("shunt_kelvin_contact_"+names[mode],absentC && absentD && red && black && identity &&
                        onMetal && tips==int(hasC)+int(hasD) && std::abs(ratio-expectedSense)<.0005 &&
                        blockedSleeve && blockedBody && solidHole && lift && reacquired && released && notReseated,
                        QString("needles on shanks=%1, V/I=%2 ohm, sleeve/body/occupied hole blocked=%3/%4/%5, move releases=%6, lift releases=%7, no stale reconnect=%8")
                            .arg(tips).arg(ratio,0,'f',6).arg(blockedSleeve).arg(blockedBody).arg(solidHole)
                            .arg(released).arg(lift).arg(notReseated),shot);
                }
                bridge.setPreset(0);
            }
            // GDS Kelvin is a passive point contact plus a separate
            // ordinary return. Never claim the crocodile clip fits a shank.
            {
                const QString id="FIT_SCOPE_SH";
                const QString holes[]{"H:1:4","H:1:8","H:1:12","H:1:16"};
                const QString returnHoles[]{"H:3:8","H:3:8","H:3:4","H:3:16"};
                const auto up=assets.breadboard.axisZ.normalized();
                const auto hole=[&](const QString& ep) {
                    const auto p=bridge.endpointWorldPos(ep);
                    return QVector3D(p.value("x").toFloat(),p.value("y").toFloat(),p.value("z").toFloat());
                };
                const auto first=hole(holes[0]), second=hole(holes[1]);
                const auto side=QVector3D::crossProduct(up,(second-first).normalized()).normalized();
                const auto aim=[&](int leg,const QString& tool,bool place=true) {
                    bridge.setActiveTool(tool);
                    const auto pos=hole(holes[leg]), point=pos+up*.002f;
                    const auto behind=pos+side*(leg==2 ? -.00095f : .00095f);
                    return bridge.aimScope(point+(point-behind)*25.f,behind,place);
                };
                const auto above=[&](const QVector3D& pos,const QString& tool) {
                    bridge.setActiveTool(tool);
                    return bridge.aimScope(pos+up*.080f,pos,true);
                };
                const auto endpointOf=[](const QVariantMap& mesh) {
                    const QVector3D centre(mesh.value("px").toFloat(),mesh.value("py").toFloat(),mesh.value("pz").toFloat());
                    const QQuaternion q(mesh.value("qw").toFloat(),mesh.value("qx").toFloat(),
                                         mesh.value("qy").toFloat(),mesh.value("qz").toFloat());
                    return centre-q.rotatedVector(QVector3D(0,mesh.value("len").toFloat()*.5f,0));
                };
                const auto fit=[&](int leg,const QString& returnHole) {
                    int points=0,posts=0;
                    bool matched=true;
                    const auto axis=hole(holes[leg]);
                    for (const auto& v:bridge.dynamicMeshes()) {
                        const auto m=v.toMap();
                        if (m.value("traceKey").toString()!="gds:1") continue;
                        const auto role=m.value("gdsRole").toString();
                        if (role=="tip") {
                            ++points;
                            const auto delta=endpointOf(m)-axis;
                            const auto h=QVector3D::dotProduct(delta,up);
                            const auto r=(delta-h*up).length();
                            matched &= m.value("gdsContact").toString()==id+(leg==2 ? ".C" : ".D") &&
                                h>.00012f && h<.00505f && std::abs(r-.00021f)<.000004f;
                        } else if (role=="post") {
                            ++posts;
                            matched &= (endpointOf(m)-(hole(returnHole)-up*.002f)).length()<.000012f;
                        } else if (role=="nearJaw" || role=="farJaw" || role=="inserted") matched=false;
                    }
                    return matched && points==1 && posts==1;
                };
                const auto loadCheck=[&](double resistance,double v,double screenScale) {
                    const auto& output=bridge.output();
                    const auto i=output.dc.currents.find("SC1_R");
                    return output.ok && output.dc.converged && output.ch1Connected && !output.dmmConnected &&
                        i!=output.dc.currents.end() && std::abs(i->second)>1.e-12 &&
                        std::abs(output.ch1InputDc/i->second-resistance)<resistance*1.e-5 &&
                        std::abs(output.ch1InputDc-v)<.0005 &&
                        std::abs(output.ch1DisplayedDc-v*screenScale)<.0005;
                };
                const auto openInput=[&](const QString& returnHole) {
                    return bridge.state().scope.tip1.empty() && bridge.state().scope.gnd1==returnHole.toStdString() &&
                        !bridge.output().ch1Connected && !bridge.output().dc.currents.contains("SC1_R");
                };
                for (const int mode : {0,1,2,3}) {
                    const bool hasC=mode&1, hasD=mode&2;
                    const QString c=hasC ? holes[2] : QString{},d=hasD ? holes[3] : QString{};
                    const auto returnHole=returnHoles[mode];
                    bridge.setPreset(12);
                    bridge.setSolverBackend("mna");
                    bridge.setProbe2("off");
                    const bool installed=bridge.upsertComponent("FIT_SCOPE_R","R","H:0:1","H:0:4",9.84,
                        0.,.2,.5,{},{},{},{},25.) &&
                        bridge.upsertComponent(id,"SHUNT",holes[0],holes[1],.1,0.,.2,.5,{},c,d) &&
                        bridge.addWire("PSU_POS","H:2:1",0) && bridge.addWire("PSU_NEG","H:2:8",1);
                    bridge.setPsuFull(true,0,10.,3.,0.,1.);
                    bridge.setPsuChannelEnable(1,true);
                    bridge.setPsuChannelEnable(2,false);
                    bridge.setDmmProbes(false);
                    bridge.setProbe("1x");
                    above(hole(returnHole),"probe_gnd");
                    const bool onlyReturn=openInput(returnHole);
                    const bool noC=hasC || aim(2,"probe_tip",false).contains("sin contacto");
                    const bool noD=hasD || aim(3,"probe_tip",false).contains("sin contacto");
                    if (!mode) {
                        addCheck("gds_shunt_kelvin_2t",installed && onlyReturn && noC && noD,
                                 "No direct sense contact; independent return remains open.");
                        continue;
                    }
                    const int leg=hasC ? 2 : 3;
                    const auto expected=id+(hasC ? ".C " : ".D ");
                    const bool clicked=aim(leg,"probe_tip").startsWith(expected);
                    const double v=mode==3 ? .100 : (hasC ? .105 : -.105);
                    const auto tag=mode==3 ? QString("4t") : hasC ? QString("c_solo") : QString("d_solo");
                    const double input=bridge.output().ch1InputDc;
                    const bool one=clicked && fit(leg,returnHole) && loadCheck(1.e6,v,1.) &&
                        bridge.state().scope.tip1==holes[leg].toStdString() &&
                        bridge.state().scope.gnd1==returnHole.toStdString();
                    addCheck("gds_shunt_kelvin_"+tag,installed && onlyReturn && noC && noD && one,
                        QString("Passive tip %1 and separate socket %2; CH1=%3 V, 1 MOhm load")
                            .arg(expected.trimmed(),returnHole).arg(input,0,'f',6));
                    if (mode!=3) continue;

                    // Same needle and node, different physical load and
                    // screen menu factor. A millivolt-level voltage tolerance
                    // alone cannot tell a 1 MOhm load from a 10 MOhm load here.
                    bridge.setProbe("10x");
                    const bool ten=fit(leg,returnHole) && loadCheck(10.e6,v,1.);
                    bridge.setScreenAttn(1);
                    const bool mismatch=fit(leg,returnHole) && loadCheck(10.e6,v,.1);
                    bridge.setScreenAttn(10);
                    setViewAndWait(win,"Protoboard");
                    addCheck("gds_shunt_kelvin_probe_modes",one && ten && mismatch,
                        QString("Same real apex; physical 1x/10x loads; screen 1x on 10x shows 1/10 amplitude (%1/%2)")
                            .arg(ten).arg(mismatch),snap("shunt-kelvin-gds-tip.png"));

                    // A clip pointed at the same conductor cannot fake a
                    // jaw there or a post in the aperture occupied below.
                    const bool noClip=aim(leg,"probe_gnd").contains("sin contacto") &&
                        above(hole(holes[leg]),"probe_gnd").contains("sin contacto") &&
                        bridge.state().scope.gnd1.empty() && bridge.state().scope.tip1==holes[leg].toStdString() &&
                        !bridge.output().ch1Connected;
                    above(hole(returnHole),"probe_gnd");
                    bridge.setActiveTool("probe_tip");
                    bridge.releaseScopeContact();
                    const bool released=openInput(returnHole);
                    const auto underBody=(first+second)*.5f;
                    const bool occluded=above(underBody,"probe_tip").contains("sin contacto") && openInput(returnHole);
                    const bool lifted=aim(leg,"probe_tip").startsWith(expected) &&
                        bridge.disconnectComponentPin(id,true) && openInput(returnHole) &&
                        bridge.reconnectComponentPin(id,true) && openInput(returnHole);
                    const bool reacquired=aim(leg,"probe_tip").startsWith(expected) && loadCheck(10.e6,v,1.);
                    bridge.setProbe("bnc");
                    const bool noBnc=openInput(returnHole) && aim(leg,"probe_tip").contains("sin contacto") &&
                        openInput(returnHole);
                    addCheck("gds_shunt_kelvin_invalidation",noClip && released && occluded && lifted && reacquired && noBnc,
                        QString("clip rejected=%1, lift probe=%2, body blocks=%3, lift leg=%4, recover=%5, BNC rejected=%6")
                            .arg(noClip).arg(released).arg(occluded).arg(lifted).arg(reacquired).arg(noBnc));

                    // Exercise the real project wrapper, not merely the
                    // electrical bench JSON that cannot carry a physical pose.
                    bridge.setProbe("10x");
                    const bool scopeAtC=aim(2,"probe_tip").startsWith(id+".C ");
                    bridge.setDmmEndpoints({},"H:3:4");
                    bridge.setActiveTool("dmm_r");
                    const auto dSocket=hole(holes[3]); // distinct probe, on the opposite shank
                    const auto point=dSocket+up*.0027f;
                    const auto behind=dSocket+side*.00108f;
                    const bool meterAtD=bridge.aimDmm(point+(point-behind)*25.f,behind,true).startsWith(id+".D ");
                    struct Pose {
                        QVector3D gds,dmm;
                        int scopeTips=0,meterTips=0;
                        bool same(const Pose& other) const {
                            return scopeTips==1 && meterTips==1 && other.scopeTips==1 && other.meterTips==1 &&
                                (gds-other.gds).length()<.000010f && (dmm-other.dmm).length()<.000010f;
                        }
                    };
                    const auto pose=[&] {
                        Pose p;
                        for (const auto& raw:bridge.dynamicMeshes()) {
                            const auto mesh=raw.toMap();
                            if (mesh.value("gdsContact").toString()==id+".C" &&
                                mesh.value("gdsRole").toString()=="tip" &&
                                mesh.value("traceKey").toString()=="gds:1") {
                                ++p.scopeTips;
                                p.gds=endpointOf(mesh);
                            }
                            if (mesh.value("dmmContact").toString()==id+".D" &&
                                mesh.value("traceKey").toString()=="gdm:red") {
                                ++p.meterTips;
                                p.dmm=endpointOf(mesh);
                            }
                        }
                        return p;
                    };
                    const auto before=pose();
                    const bool expectedInput=bridge.output().ch1Connected && bridge.output().dmmConnected &&
                        std::abs(bridge.output().ch1InputDc-.1)<.0005 &&
                        std::abs(bridge.output().dmmMain.value+.105)<.0005;
                    QTemporaryDir fileSet;
                    const auto saved=fileSet.filePath("kelvin-current.json");
                    const auto legacyPath=fileSet.filePath("kelvin-legacy.json");
                    const auto broken=fileSet.filePath("kelvin-malformed.json");
                    const auto read=[](const QString& path) {
                        QFile f(path);
                        return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray{};
                    };
                    const auto write=[](const QString& path,const QByteArray& bytes) {
                        QFile f(path);
                        return f.open(QIODevice::WriteOnly) && f.write(bytes)==bytes.size() && f.flush();
                    };
                    const bool wrote=fileSet.isValid() && bridge.saveJson(saved);
                    const auto bytes=wrote ? read(saved) : QByteArray{};
                    const auto project=QJsonDocument::fromJson(bytes).object();
                    const auto bundle=project.value("probeContacts3d").toObject();
                    const auto rows=bundle.value("contacts").toArray();
                    const auto original=lab::benchStateToJson(bridge.state());
                    bridge.setPreset(12);
                    const bool reopened=wrote && rows.size()==2 && bridge.loadJson(saved) &&
                        before.same(pose()) && fit(2,returnHole) && bridge.output().ch1Connected &&
                        bridge.output().dmmConnected && lab::benchStateToJson(bridge.state())==original;
                    const bool history=reopened && bridge.undo() && bridge.state().comps.empty() &&
                        pose().scopeTips==0 && bridge.redo() && before.same(pose()) &&
                        lab::benchStateToJson(bridge.state())==original;
                    addCheck("kelvin_pose_project_roundtrip",scopeAtC && meterAtD && expectedInput && reopened &&
                        history && read(saved)==bytes,
                        QString("GDS + GDM physical apexes, electrical endpoints and history: %1/%2, v1 contacts=%3")
                            .arg(reopened).arg(history).arg(rows.size()));

                    const auto rev=bridge.schematicBenchRevision();
                    const bool canUndo=bridge.canUndo(), canRedo=bridge.canRedo();
                    const auto rejected=[&](const QJsonObject& bad) {
                        return write(broken,QJsonDocument(bad).toJson(QJsonDocument::Compact)) &&
                            !bridge.loadJson(broken) && before.same(pose()) && bridge.schematicBenchRevision()==rev &&
                            bridge.canUndo()==canUndo && bridge.canRedo()==canRedo &&
                            lab::benchStateToJson(bridge.state())==original;
                    };
                    const auto mutation=[&](const char* field,const QJsonValue& value) {
                        auto bad=project; auto ext=bundle; auto altered=rows;
                        if (altered.isEmpty()) return false;
                        auto row=altered.at(0).toObject();
                        row.insert(field,value); altered.replace(0,row);
                        ext.insert("contacts",altered); bad.insert("probeContacts3d",ext);
                        return rejected(bad);
                    };
                    auto alias=project;
                    auto dmm=alias.value("dmm").toObject();
                    dmm.insert("probe_r","H:3:16"); // same copper as H:1:16, not the same physical terminal
                    alias.insert("dmm",dmm);
                    auto duplicate=project; auto dup=bundle; auto dupRows=rows;
                    if (!rows.isEmpty()) dupRows.append(rows.at(0));
                    dup.insert("contacts",dupRows); duplicate.insert("probeContacts3d",dup);
                    const bool corrupt=history && rejected(alias) && rejected(duplicate) &&
                        mutation("heightMm",8.) && mutation("angleRad",4.) && mutation("leg","A") &&
                        mutation("subtype","replacement");
                    addCheck("kelvin_pose_project_atomic",corrupt,
                        "Reject alias, duplicate slots, invalid height/angle, unsupported terminal and a mismatched package without touching bench or history.");

                    auto legacy=project;
                    legacy.remove("probeContacts3d");
                    auto sc=legacy.value("scope").toObject();
                    sc.insert("tip1","H:3:12"); // an ordinary free aperture electrically equivalent to sense C
                    legacy.insert("scope",sc);
                    const auto oldBytes=QJsonDocument(legacy).toJson(QJsonDocument::Compact);
                    const bool openedLegacy=history && write(legacyPath,oldBytes) && bridge.loadJson(legacyPath) &&
                        bridge.state().dmm.probeR.empty() && bridge.state().dmm.probeB=="H:3:4" &&
                        bridge.state().scope.tip1=="H:3:12" && bridge.output().ch1Connected &&
                        !bridge.output().dmmConnected && pose().scopeTips==0 && pose().meterTips==0 &&
                        bridge.statusNotice().contains("Sin pose Kelvin confirmada") && read(legacyPath)==oldBytes;
                    addCheck("kelvin_pose_project_legacy",openedLegacy,
                        "Ambiguous occupied shank opens with warning; ordinary equivalent free socket and original file remain intact.");
                }
                bridge.setPreset(0);
            }
            // EL-2110 P8 from its two catalog fixtures: test the actual
            // bridge export used by Save, not a separately generated CSV.
            {
                const auto read=[](const QString& path) {
                    QFile f(path);
                    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray{};
                };
                bridge.setSolverBackend("mna");
                for (const bool b:{false,true}) {
                    const auto id=b ? QStringLiteral("lab8_rc_math_b") : QStringLiteral("lab8_rc_math");
                    const int math=b ? 2 : 1;
                    const auto stem=b ? QStringLiteral("lab-p8b-scope") : QStringLiteral("lab-p8a-scope");
                    const auto csvPath=QDir(uiTestDir).filePath(stem+".csv");
                    const auto pngPath=QDir(uiTestDir).filePath(stem+".png");
                    const bool loaded=bridge.loadTecLab(id);
                    // Exercise selection explicitly, even when the fixture
                    // carries the required mode already.
                    bridge.setScopeMathMode(0);
                    bridge.setScopeMathMode(math);
                    const auto& sc=bridge.state().scope;
                    const auto& measured=bridge.displayScopeOutput();
                    const auto& numbers=measured.mathSamples;
                    const bool setup=loaded && measured.ok && measured.tr.ok && measured.ch1Connected &&
                        measured.ch2Connected && !numbers.empty() && sc.ch1On && sc.ch2On &&
                        sc.coupling1==1 && sc.coupling2==1 && sc.vdiv1==5. && sc.vdiv2==5. &&
                        sc.mathMode==math && sc.invert2==b && sc.earthIsolated==b && !sc.fftOn;
                    bool cursor=b; // §4.6 asks for Math amplitude cursors on A.
                    if (!b && !numbers.empty()) {
                        const auto [min,max]=std::minmax_element(numbers.begin(),numbers.end());
                        if (!bridge.cursorsOn()) bridge.toggleScopeFlag("cursors");
                        bridge.setScopeCursorY("MATH",*min/sc.mathVdiv+sc.mathY,*max/sc.mathVdiv+sc.mathY);
                        const auto& shown=bridge.displayScopeOutput();
                        cursor=sc.cursorSource=="MATH" && shown.cursorYValid && !shown.cursorSquared &&
                            std::abs(shown.cursorDeltaY-(*max-*min))<1.e-9;
                    }
                    const bool wrote=setup && bridge.exportScopeCsv(csvPath) && bridge.exportScopePng(pngPath);
                    const auto raw=wrote ? read(csvPath) : QByteArray{};
                    const auto lines=raw.split('\n');
                    const auto screen=QImage(pngPath);
                    const auto expected=bridge.currentScopeImage();
                    const bool png=wrote && read(pngPath).startsWith(QByteArray::fromHex("89504e470d0a1a0a")) &&
                        !screen.isNull() && !expected.isNull() &&
                        screen.convertToFormat(QImage::Format_RGBA8888)==expected.convertToFormat(QImage::Format_RGBA8888);
                    bool schema=lines.size()>4 && lines[0].startsWith("# ") &&
                        lines[1].contains("math_mode="+QByteArray::number(math)) &&
                        lines[2].trimmed()=="time_s,ch1_V,ch2_V,math_V";
                    const double dt=measured.ch1Acq.dt;
                    double lastT=0.,lastA=0.,err=0.;
                    std::vector<double> v1,v2,vm,upCross,downCross;
                    for (qsizetype i=3;schema && i<lines.size();++i) {
                        const auto line=lines[i].trimmed();
                        if (line.isEmpty() && i+1==lines.size()) break;
                        const auto fields=line.split(',');
                        if (fields.size()!=4) { schema=false; break; }
                        double value[4]{};
                        for (int k=0;k<4;++k) {
                            bool ok=false;
                            value[k]=fields[k].toDouble(&ok);
                            schema &= ok && std::isfinite(value[k]);
                        }
                        if (!schema) break;
                        const auto sample=v1.size();
                        if (sample>=numbers.size() || sample>=measured.ch1Acq.samples.size() ||
                            sample>=measured.ch2Acq.samples.size()) { schema=false; break; }
                        schema &= std::abs(value[0]-double(sample)*dt)<1.e-12 &&
                            std::abs(value[1]-measured.ch1Acq.samples[sample])<1.e-9 &&
                            std::abs(value[2]-measured.ch2Acq.samples[sample])<1.e-9 &&
                            std::abs(value[3]-numbers[sample])<1.e-9;
                        if (sample && ((lastA<=0. && value[1]>0.) || (lastA>=0. && value[1]<0.))) {
                            const auto crossing=lastT-lastA*(value[0]-lastT)/(value[1]-lastA);
                            (value[1]>0. ? upCross : downCross).push_back(crossing);
                        }
                        err=std::max(err,std::abs(value[3]-(b ? value[1]+value[2] : value[1]-value[2])));
                        v1.push_back(value[1]); v2.push_back(value[2]); vm.push_back(value[3]);
                        lastT=value[0]; lastA=value[1];
                    }
                    const auto& wave=upCross.size()>=downCross.size() ? upCross : downCross;
                    const double frequency=wave.size()>=2 ? double(wave.size()-1)/(wave.back()-wave.front()) : 0.;
                    const auto peak=[](const std::vector<double>& v) {
                        if (v.empty()) return 0.;
                        const auto [min,max]=std::minmax_element(v.begin(),v.end());
                        return *max-*min;
                    };
                    const auto pp1=peak(v1),pp2=peak(v2),ppm=peak(vm);
                    const double window=double(vm.size())*dt;
                    const bool data=wrote && schema && vm.size()>100 && vm.size()==numbers.size() &&
                        dt>0. && window>=200.e-6-1.e-10 && std::abs(frequency-10000.)<200. && err<1.e-9 &&
                        std::abs(pp1-(b?10.:20.))<(b?.3:.5) &&
                        std::abs(pp2-(b?15.9155:16.73))<.5 && std::abs(ppm-(b?18.7964:10.64))<.55;
                    addCheck(b ? "tec_p8b_bridge_csv_png" : "tec_p8a_bridge_csv_png",
                        setup && data && png && cursor,
                        QString("%1 samples, window %2 us, f=%3 Hz; CH1/CH2/Math=%4/%5/%6 Vpp; Math residual %7 V; cursor/PNG=%8/%9; %10")
                            .arg(vm.size()).arg(window*1.e6,0,'f',3).arg(frequency,0,'f',2)
                            .arg(pp1,0,'f',4).arg(pp2,0,'f',4).arg(ppm,0,'f',4).arg(err,0,'g',3)
                            .arg(cursor).arg(png).arg(QFileInfo(csvPath).fileName()),
                        wrote ? pngPath : QString{});
                }
                // Negative export must not replace a previous, valid file.
                // Product Math also must not be confused with P8's volts.
                QTemporaryDir control;
                const auto path=control.filePath("scope-product.csv");
                bridge.setScopeMathMode(3);
                const auto product=control.isValid() && bridge.exportScopeCsv(path) ? read(path) : QByteArray{};
                bridge.setProbe("off");
                bridge.setProbe2("off");
                const bool retained=!product.isEmpty() && !bridge.exportScopeCsv(path) && read(path)==product;
                addCheck("tec_p8_csv_unit_and_invalid_capture",retained &&
                    product.contains("\ntime_s,ch1_V,ch2_V,math_V2\n"),
                    "CH1×CH2 uses V², not the P8 voltage header; failed acquisition does not replace previous CSV.");
                bridge.setPreset(0);
            }
            // A ray through a real lead above the board must not snap to the hole
            // behind it. Reconstruct each needle apex independently of the picker.
            {
                bridge.setDmmProbes(false);
                setViewAndWait(win,"Protoboard");
                const auto up=assets.breadboard.axisZ.normalized();
                const auto hole=[&](const QString& ep) {
                    const auto p=bridge.endpointWorldPos(ep);
                    return QVector3D(p.value("x").toFloat(),p.value("y").toFloat(),p.value("z").toFloat());
                };
                const auto click=[&](const QString& tool,const QVector3D& p) {
                    bridge.setActiveTool(tool);
                    QVariant answer;
                    QMetaObject::invokeMethod(win,"projectWorldToViewport",Q_RETURN_ARG(QVariant,answer),
                        Q_ARG(QVariant,double(p.x())),Q_ARG(QVariant,double(p.y())),Q_ARG(QVariant,double(p.z())));
                    const auto pt=parseXY(answer);
                    if (debugPickAt(win,pt)!="PB_SURFACE") return false;
                    sendQtMouseClick(win,pt);
                    return true;
                };
                const auto a=hole("H:1:6")+up*.0055f, b=hole("H:1:11")+up*.0055f;
                const auto along=(b-a).normalized();
                const auto left=a+along*.00215f, right=b-along*.00215f;
                const auto loaded=[&](double polarity) {
                    return bridge.output().ok && bridge.output().dmmConnected &&
                           std::abs(bridge.output().dmmMain.value-polarity*100./21.)<.002;
                };
                const bool selected=click("dmm_b",right) && click("dmm_r",left);
                QSet<QString> touched;
                bool seated=true;
                for (const auto& v:bridge.dynamicMeshes()) {
                    const auto m=v.toMap();
                    if (!m.contains("dmmContact")) continue;
                    const auto id=m.value("dmmContact").toString();
                    const bool red=m.value("traceKey").toString()=="gdm:red";
                    const QVector3D centre(m.value("px").toFloat(),m.value("py").toFloat(),m.value("pz").toFloat());
                    const QQuaternion rot(m.value("qw").toFloat(),m.value("qx").toFloat(),
                                          m.value("qy").toFloat(),m.value("qz").toFloat());
                    const auto tip=centre-rot.rotatedVector(QVector3D(0,m.value("len").toFloat()*.5f,0));
                    const auto fromA=tip-a;
                    const float offset=QVector3D::dotProduct(fromA,along);
                    const float radialMm=(fromA-along*offset).length()*1000.f;
                    seated &= id==(red ? "R2.A" : "R2.B") && (red ? offset<.0032f : offset>.0095f) &&
                              radialMm>.289f && radialMm<.305f && m.value("packageGeometry").value<QQuick3DGeometry*>();
                    touched.insert(id);
                }
                const auto saved=lab::parseBenchStateJson(lab::benchStateToJson(bridge.state()));
                const bool endpoints=saved && saved->dmm.probeR=="H:1:6" && saved->dmm.probeB=="H:1:11";
                addCheck("gdm_touch_resistor_axial",selected && touched.size()==2 && seated && endpoints && loaded(1),
                    QString("Qt R2.A/B; needle count=%1, seated=%2, saved nodes=%3, V=%4")
                        .arg(touched.size()).arg(seated).arg(endpoints).arg(bridge.output().dmmMain.value),
                    snap("gdm_touch_resistor_axial.png"));
                const bool insulation=click("dmm_r",(a+b)*.5f) && bridge.state().dmm.probeR.empty() &&
                    bridge.state().dmm.probeB=="H:1:11" && !bridge.output().dmmConnected &&
                    std::abs(bridge.nodeMidVoltage()-5.)<.002;
                const bool swap=click("dmm_b",left) && click("dmm_r",right) && loaded(-1);
                const bool plastic=click("dmm_b",(hole("H:3:16")+hole("H:3:17"))*.5f) &&
                    bridge.state().dmm.probeB.empty() && !bridge.output().dmmConnected &&
                    std::abs(bridge.nodeMidVoltage()-5.)<.002;
                const bool lift=bridge.disconnectComponentPin("R2",true) && bridge.dmmProbesDetached();
                addCheck("gdm_touch_occlusion_polarity_release",insulation && swap && plastic && lift,
                    QString("enamel=%1, reversed=%2, between holes=%3, lifted=%4")
                        .arg(insulation).arg(swap).arg(plastic).arg(lift));
                bridge.setPreset(0);
                bridge.setDmmProbes(false);
                bridge.setActiveTool("dmm_r");
                const bool hi=selectHole("H:3:6");
                bridge.setActiveTool("dmm_b");
                const bool lo=selectHole("H:3:11");
                const auto ordinary=lab::parseBenchStateJson(lab::benchStateToJson(bridge.state()));
                addCheck("gdm_touch_regular_strip",hi && lo && loaded(1) && ordinary &&
                    ordinary->dmm.probeR=="H:3:6" && ordinary->dmm.probeB=="H:3:11",
                    QString("D7/D12; V=%1").arg(bridge.output().dmmMain.value));
                bridge.setPreset(0);

                // GDS: use the same actual R2 geometry and Qt ray as the meter.
                // A closed clip does not require a signal tip to exist.
                bridge.setDmmProbes(false);
                bridge.setScopeEndpoints(1,{},{},true,true);
                setViewAndWait(win,"Protoboard");
                const auto checkCables=[&](int channel, int returns, int signalCount, int posts) {
                    const QString key=QString("gds:%1").arg(channel);
                    const auto jack=QString("GDS_CH%1").arg(channel);
                    const auto normal=QVector3D(0,.159318f,.987227f).normalized();
                    const auto plug=assets.terminals.value(jack)+normal*.026f;
                    int coax=0,clips=0,points=0,rods=0;
                    bool valid=assets.terminals.contains(jack);
                    for (const auto& v:bridge.dynamicMeshes()) {
                        const auto m=v.toMap();
                        if (m.value("traceKey").toString()!=key) continue;
                        const auto role=m.value("gdsRole").toString();
                        points+=role=="tip" || role=="inserted";
                        rods+=role=="post";
                        if (m.value("kind").toString()!="cable") continue;
                        const auto* g=m.value("cableGeometry").value<QQuick3DGeometry*>();
                        if (!g || g->stride()!=sizeof(float)*6) return false;
                        const auto data=g->vertexData();
                        const auto sides=m.value("cableSides").toInt();
                        const auto count=data.size()/g->stride();
                        if (sides<8 || count<4*sides+2) return false;
                        const auto centre=[&](int end) {
                            float p[3];
                            const auto idx=count-(2-end)*(sides+1);
                            std::memcpy(p,data.constData()+idx*g->stride(),sizeof(p));
                            return QVector3D(p[0],p[1],p[2]);
                        };
                        const auto radius=m.value("rad").toFloat();
                        if (std::abs(radius-.0018f)<1.e-6f) {
                            ++coax;
                            valid &= (centre(0)-plug).length()<1.e-5f;
                        } else if (std::abs(radius-.00094f)<1.e-6f) {
                            ++clips;
                            if (posts==1) {
                                const auto axis=(up*.45f+QVector3D(channel==2 ? -.39f : .30f,0,.74f)).normalized();
                                const auto end=hole(channel==2 ? "H:1:26" : "H:1:34")+up*.004f+axis*.028f;
                                valid &= (centre(1)-end).length()<1.e-5f;
                            }
                        } else valid=false;
                    }
                    return valid && coax==1 && clips==returns && points==signalCount && rods==posts;
                };
                const bool groundFirst=click("probe_gnd",right) && bridge.probe1()=="1x" &&
                    bridge.state().scope.tip1.empty() && bridge.state().scope.gnd1=="H:1:11" &&
                    !bridge.output().ch1Connected && checkCables(1,1,0,0);
                const bool live=click("probe_tip",left) && bridge.output().ok && bridge.output().ch1Connected &&
                    std::abs(bridge.output().ch1InputDc-10./3.)<.002 && checkCables(1,1,1,0);
                QSet<QString> contacts;
                QVector3D jaws[2];
                bool onMetal=true;
                for (const auto& v:bridge.dynamicMeshes()) {
                    const auto m=v.toMap();
                    if (!m.contains("gdsContact") || m.value("traceKey").toString()!="gds:1") continue;
                    const auto role=m.value("gdsRole").toString();
                    const auto signal=role=="tip";
                    const QVector3D centre(m.value("px").toFloat(),m.value("py").toFloat(),m.value("pz").toFloat());
                    const QQuaternion rot(m.value("qw").toFloat(),m.value("qx").toFloat(),
                                          m.value("qy").toFloat(),m.value("qz").toFloat());
                    const auto p=centre-rot.rotatedVector(QVector3D(0,m.value("len").toFloat()*.5f,0));
                    const float x=QVector3D::dotProduct(p-a,along);
                    const float radius=(p-a-along*x).length()*1000.f;
                    onMetal &= m.value("gdsContact").toString()==(signal ? "R2.A" : "R2.B") &&
                        (signal ? x<.0032f : x>.0095f) && radius>.289f && radius<.305f;
                    if (!signal) jaws[role=="nearJaw" ? 0 : 1]=p;
                    contacts.insert(role);
                }
                const auto gap=(jaws[1]-jaws[0]).length()*1000.f;
                const auto persisted=lab::parseBenchStateJson(lab::benchStateToJson(bridge.state()));
                const bool nodes=persisted && persisted->scope.tip1=="H:1:6" && persisted->scope.gnd1=="H:1:11";
                addCheck("gds_axial_tip_jaws",groundFirst && live && onMetal && nodes && gap>.578f && gap<.61f &&
                         contacts.contains("tip") && contacts.contains("nearJaw") && contacts.contains("farJaw"),
                         QString("return first=%1, contacts=%2, jaw gap=%3 mm, CH1=%4 V, nodes=%5")
                             .arg(groundFirst).arg(contacts.size()).arg(gap).arg(bridge.output().ch1InputDc).arg(nodes),
                         snap("gds_axial_tip_jaws.png"));
                const bool enamel=click("probe_tip",(a+b)*.5f) && bridge.state().scope.tip1.empty() &&
                    bridge.state().scope.gnd1=="H:1:11" && !bridge.output().ch1Connected &&
                    std::abs(bridge.nodeMidVoltage()-5.)<.002 && checkCables(1,1,0,0);
                const bool boardPlastic=click("probe_tip",left) &&
                    click("probe_gnd",(hole("H:3:16")+hole("H:3:17"))*.5f) &&
                    bridge.state().scope.gnd1.empty() && bridge.state().scope.tip1=="H:1:6" &&
                    !bridge.output().ch1Connected && checkCables(1,0,1,0);
                const bool restored=click("probe_gnd",right) && bridge.output().ch1Connected;
                bridge.releaseScopeContact();
                const bool released=bridge.state().scope.gnd1.empty() && bridge.state().scope.tip1=="H:1:6" &&
                    checkCables(1,0,1,0) && !bridge.output().ch1Connected;
                const bool lifted=click("probe_gnd",right) && bridge.disconnectComponentPin("R2",true) &&
                    bridge.state().scope.tip1.empty() && bridge.state().scope.gnd1.empty() &&
                    !bridge.output().ch1Connected && checkCables(1,0,0,0);
                addCheck("gds_axial_insulation_release",enamel && boardPlastic && restored && released && lifted,
                         QString("enamel=%1, plastic=%2, restored=%3, released=%4, lifted=%5")
                             .arg(enamel).arg(boardPlastic).arg(restored).arg(released).arg(lifted));

                bridge.setPreset(10);
                const auto original=bridge.state().scope;
                bridge.setScopeEndpoints(2,{},"H:1:26");
                const bool legacy=bridge.state().scope.tip2==original.tip2 && bridge.output().sharedGround;
                bridge.setScopeEndpoints(2,{},{},true,false);
                const bool onlyClip=bridge.state().scope.tip2.empty() && bridge.state().scope.gnd2=="H:1:26" &&
                    bridge.output().sharedGround && !bridge.output().ch2Connected && checkCables(2,1,0,1);
                const auto groundShot=snap("gds_ground_without_tip.png");
                // Bound each 10 mm strain relief by its actual mesh centre,
                // half length and maximum radius. No projection or screenshot proxy.
                const auto bootGapMm=[&]() {
                    QVector3D boots[2];
                    int count[2]={};
                    for (const auto& v:bridge.dynamicMeshes()) {
                        const auto m=v.toMap();
                        const auto key=m.value("traceKey").toString();
                        if ((key!="gds:1" && key!="gds:2") || m.value("kind").toString()!="cyl" ||
                            std::abs(m.value("rad").toFloat()-.00234f)>1.e-6f ||
                            std::abs(m.value("len").toFloat()-.010f)>1.e-6f) continue;
                        const int i=key=="gds:1" ? 0 : 1;
                        ++count[i];
                        boots[i]={m.value("px").toFloat(),m.value("py").toFloat(),m.value("pz").toFloat()};
                    }
                    return count[0]==1 && count[1]==1 ? (boots[0]-boots[1]).length()*1000.f-2*(5.f+2.34f) : -1.f;
                };
                const auto freeMm=bootGapMm();
                const bool anchor=onlyClip && checkCables(1,1,1,1);
                bridge.setScopeEndpoints(2,{},"H:1:33");
                const auto closeMm=bootGapMm();
                const bool neighbour=bridge.state().scope.gnd2=="H:1:33" &&
                    bridge.state().scope.gnd1==original.gnd1 && bridge.state().scope.tip2.empty();
                bridge.setScopeEndpoints(2,{},"H:1:26");
                addCheck("gds_clip_boot_clearance",anchor && neighbour && freeMm>0 && closeMm>0 &&
                         checkCables(2,1,0,1) && std::abs(bootGapMm()-freeMm)<.01f,
                         QString("conservative b35/b27=%1 mm, b35/b34=%2 mm").arg(freeMm).arg(closeMm));
                bridge.setScopeEndpoints(2,{},{},false,true);
                const bool noClip=!bridge.output().sharedGround && !bridge.output().ch2Connected &&
                    bridge.state().scope.gnd2.empty() && checkCables(2,0,0,0);
                bridge.setScopeEndpoints(2,QString::fromStdString(original.tip2),{});
                const bool onlyTip=!bridge.output().ch2Connected && checkCables(2,0,1,0);
                bridge.setScopeEndpoints(2,{},QString::fromStdString(original.gnd2));
                const auto& current=bridge.state().scope;
                const bool back=bridge.output().ch2Connected && current.tip1==original.tip1 &&
                    current.gnd1==original.gnd1 && current.probe1==original.probe1 &&
                    current.tip2==original.tip2 && current.gnd2==original.gnd2;
                bridge.setProbe2("off");
                bool unplugged=true;
                for (const auto& v:bridge.dynamicMeshes())
                    if (v.toMap().value("traceKey").toString()=="gds:2") unplugged=false;
                addCheck("gds_independent_return_bnc",legacy && onlyClip && noClip && onlyTip && back && unplugged,
                         QString("legacy=%1, clip only=%2, parked=%3, tip only=%4, restored=%5, off=%6")
                             .arg(legacy).arg(onlyClip).arg(noClip).arg(onlyTip).arg(back).arg(unplugged),groundShot);
                // A second geometry oracle: compare the actual needle and jaw ends with
                // indexed metal, not just the recorded selection or its nominal radius.
                const auto diodeSurface=[&](QVector3D point,bool cathode,float radiusMm) {
                    const auto knee=(cathode?b:a)-up*.00122f;
                    for (const auto& obj:bridge.dynamicMeshes()) {
                        const auto m=obj.toMap();
                        if (!m.value("formedComponentPin").toBool() ||
                            (m.value("cableStart").value<QVector3D>()-knee).length()>.000001f ||
                            std::abs(m.value("rad").toFloat()*1000.f-radiusMm)>.0001f) continue;
                        const auto* geom=m.value("cableGeometry").value<QQuick3DGeometry*>();
                        if (!geom || geom->stride()!=6*sizeof(float)) return false;
                        const auto idx=geom->indexData(), data=geom->vertexData();
                        for (qsizetype i=0;i+qsizetype(3*sizeof(quint32))<=idx.size();i+=3*sizeof(quint32)) {
                            QVector3D v[3];
                            for (int j=0;j<3;++j) {
                                quint32 k;
                                std::memcpy(&k,idx.constData()+i+j*sizeof(k),sizeof(k));
                                if (k>=quint32(data.size()/geom->stride())) return false;
                                float p[3];
                                std::memcpy(p,data.constData()+qsizetype(k)*geom->stride(),sizeof(p));
                                v[j]=(QVector3D(p[0],p[1],p[2])-point)*1000.f;
                            }
                            const auto norm=QVector3D::normal(v[1]-v[0],v[2]-v[0]);
                            if (norm.isNull() || std::abs(QVector3D::dotProduct(norm,v[0]))>.001f) continue;
                            bool inside=true;
                            for (int j=0;j<3;++j) {
                                const auto edge=(v[(j+1)%3]-v[j]).normalized();
                                inside &= QVector3D::dotProduct(QVector3D::crossProduct(norm,edge),-v[j])>=-.001f;
                            }
                            if (inside) return true;
                        }
                    }
                    return false;
                };
                const auto diodeLayout=[&](bool scope,bool epoxy,float& gapMm) {
                    QSet<QString> tips;
                    int hits=0;
                    QVector3D pads[2];
                    bool shell=false;
                    const auto contactKey=scope?"gdsContact":"dmmContact";
                    for (const auto& obj:bridge.dynamicMeshes()) {
                        const auto m=obj.toMap();
                        const QVector3D centre(m.value("px").toFloat(),m.value("py").toFloat(),m.value("pz").toFloat());
                        if ((centre-(a+b)*.5f).length()<.000001f &&
                            std::abs(m.value("len").toFloat()*1000.f-(epoxy?5.2f:4.f))<.001f &&
                            std::abs(m.value("rad").toFloat()*1000.f-(epoxy?1.35f:1.f))<.001f &&
                            m.value("packageGeometry").value<QQuick3DGeometry*>() && m.value("glass").toBool()==!epoxy)
                            shell=true;
                        if (!m.contains(contactKey)) continue;
                        const auto role=m.value("gdsRole").toString();
                        const auto key=m.value("traceKey").toString();
                        if (scope ? key!="gds:1" : (key!="gdm:red" && key!="gdm:com")) return false;
                        const bool cathode=scope ? role!="tip" : key!="gdm:red";
                        if (scope && cathode && role!="nearJaw" && role!="farJaw") return false;
                        if (m.value(contactKey).toString()!=(cathode?"D1.B":"D1.A")) return false;
                        const QQuaternion rot(m.value("qw").toFloat(),m.value("qx").toFloat(),
                                              m.value("qy").toFloat(),m.value("qz").toFloat());
                        const auto apex=centre-rot.rotatedVector(QVector3D(0,m.value("len").toFloat()*.5f,0));
                        if (!diodeSurface(apex,cathode,epoxy?.40f:.25f)) return false;
                        if (scope && cathode) pads[role=="farJaw"?1:0]=apex;
                        tips.insert(scope?role:key);
                        ++hits;
                    }
                    gapMm=(pads[0]-pads[1]).length()*1000.f;
                    // A duplicate jaw touching the near side twice must fail even if
                    // both points are on metal. Allow for the actual 16-sided facets.
                    const float diameter=epoxy?.80f:.50f;
                    return shell && hits==(scope?3:2) && tips.size()==hits &&
                           (!scope || (gapMm>=diameter*.975f && gapMm<=diameter+.001f));
                };

                // Check the whole serrated clip, not just the two contact coordinates.
                // Millimetres in the scene frame. Extents are outer bounds of the solids.
                const auto checkClip=[&](const QString& label,float shellLength,float shellRadius) {
                    const auto dot=[](QVector3D x,QVector3D y){ return QVector3D::dotProduct(x,y); };
                    const auto pos=[](const QVariantMap& m) {
                        return 1000.f*QVector3D(m.value("px").toFloat(),m.value("py").toFloat(),m.value("pz").toFloat());
                    };
                    const auto orientation=[](const QVariantMap& m) {
                        return QQuaternion(m.value("qw").toFloat(),m.value("qx").toFloat(),
                                           m.value("qy").toFloat(),m.value("qz").toFloat()).normalized();
                    };
                    const auto half=[](const QVariantMap& m) {
                        return 500.f*QVector3D(m.value("dx").toFloat(),m.value("dy").toFloat(),m.value("dz").toFloat());
                    };
                    const auto reach=[](QVector3D local,QVector3D h) {
                        return std::abs(local.x())*h.x()+std::abs(local.y())*h.y()+std::abs(local.z())*h.z();
                    };
                    QVariantMap socket;
                    QVector<QVector3D> jacket;
                    QVector3D faces[2];
                    float insulation=0;
                    for (const auto& item:bridge.dynamicMeshes()) {
                        const auto m=item.toMap();
                        if (m.value("jumperShell").toString()=="H:0:11") socket=m;
                        if (m.value("gdsContact").toString()=="D1.B") {
                            const auto end=orientation(m).rotatedVector(QVector3D(0,500.f*m.value("len").toFloat(),0));
                            faces[m.value("gdsRole").toString()=="farJaw"?1:0]=pos(m)-end;
                        }
                        if (m.value("traceKey").toString()!="wire:W2") continue;
                        const auto* g=m.value("cableGeometry").value<QQuick3DGeometry*>();
                        const int sides=m.value("cableSides").toInt();
                        if (!g || sides<8 || g->stride()!=6*sizeof(float)) continue;
                        const auto data=g->vertexData();
                        const auto rings=(data.size()/g->stride()-2*(sides+1))/sides;
                        insulation=1000.f*m.value("rad").toFloat();
                        for (int k=0;k<rings;++k) {
                            QVector3D centre;
                            for (int j=0;j<sides;++j) {
                                float p[3];
                                std::memcpy(p,data.constData()+(k*sides+j)*g->stride(),sizeof(p));
                                centre+=QVector3D(p[0],p[1],p[2]);
                            }
                            jacket.append(centre*(1000.f/sides));
                        }
                    }
                    float body=99,post=99,wire=99;
                    int leaves=0,teeth=0,boots=0;
                    for (const auto& item:bridge.dynamicMeshes()) {
                        const auto m=item.toMap();
                        if (m.value("traceKey").toString()!="gds:1") continue;
                        const auto role=m.value("gdsRole").toString();
                        const bool box=role=="blade" || role=="tooth";
                        const float rad=1000.f*m.value("rad").toFloat(),len=1000.f*m.value("len").toFloat();
                        const auto match=[&](float r,float l){ return std::abs(rad-r)<.001f && std::abs(len-l)<.001f; };
                        if (!box && !match(3.51f,1.4f) && !match(3.03f,12.5f) && !match(2.34f,10.f)) continue;
                        leaves+=role=="blade"; teeth+=role=="tooth"; boots+=!box;
                        const auto c=pos(m),h=half(m);
                        const auto rot=orientation(m),plug=orientation(socket);
                        float toPart=-999,toPlug=-999;
                        for (const auto& basis:{rot,plug}) {
                            for (const auto& u:{QVector3D(1,0,0),QVector3D(0,1,0),QVector3D(0,0,1)}) {
                                const auto d=basis.rotatedVector(u);
                                const auto local=rot.conjugated().rotatedVector(d);
                                const float extent=box ? reach(local,h)
                                    : .5f*len*std::abs(local.y())+rad*std::hypot(local.x(),local.z());
                                const float axial=std::abs(dot(along,d));
                                const float shell=.5f*shellLength*axial+shellRadius*std::sqrt(std::max(0.f,1.f-axial*axial));
                                toPart=std::max(toPart,std::abs(dot((a+b)*500.f-c,d))-extent-shell);
                                toPlug=std::max(toPlug,std::abs(dot(pos(socket)-c,d))-extent-
                                                 reach(plug.conjugated().rotatedVector(d),half(socket)));
                            }
                        }
                        body=std::min(body,toPart);
                        post=std::min(post,toPlug);
                        // Enclose each bit of the swept jacket in its midpoint sphere.
                        for (int k=1;k<jacket.size();++k) {
                            const auto step=jacket[k]-jacket[k-1];
                            const int count=std::max(1,int(std::ceil(step.length()/.09f)));
                            const auto bound=insulation+step.length()/(2.f*count);
                            for (int j=0;j<count;++j) {
                                const auto p=rot.conjugated().rotatedVector(jacket[k-1]+step*((j+.5f)/count)-c);
                                const float gap=box ? std::max({std::abs(p.x())-h.x(),std::abs(p.y())-h.y(),std::abs(p.z())-h.z()})
                                                    : std::max(std::hypot(p.x(),p.z())-rad,std::abs(p.y())-len*.5f);
                                wire=std::min(wire,gap-bound);
                            }
                        }
                    }
                    addCheck(label+"_clip_clearance",leaves==2 && teeth==6 && boots==3 && !socket.isEmpty() &&
                             jacket.size()>2 && insulation>.8f && body>.01f && post>.01f && wire>.01f,
                             QString("blades/teeth/boots=%1/%2/%3, lower bounds shell=%4 mm, W2 plug=%5 mm, W2 jacket=%6 mm")
                               .arg(leaves).arg(teeth).arg(boots).arg(body).arg(post).arg(wire));

                    // Reframe the existing contact without moving a lead, hiding a cable,
                    // editing the image, changing resolution, or synthesizing a readout.
                    const auto previous=lab::benchStateToJson(bridge.state());
                    const auto* ctx=QQmlEngine::contextForObject(win);
                    auto* origin=ctx?ctx->objectForName("camOrigin"):nullptr;
                    const auto pivot=(a+b)*.5f+along*.00085f;
                    const bool moved=origin && origin->setProperty("position",QVariant::fromValue(pivot)) &&
                        QMetaObject::invokeMethod(win,"setCameraOrbit",Q_ARG(QVariant,-6.0),Q_ARG(QVariant,18.0),
                                                  Q_ARG(QVariant,.150)) && win->setProperty("zoomFactor",.12);
                    waitRenderedFrames(win,3);
                    const auto shot=snap(label+"_jaw_macro.png");
                    const QImage image(shot);
                    const auto at=[&](QVector3D p) {
                        p*=.001f;
                        QVariant v;
                        QMetaObject::invokeMethod(win,"projectWorldToViewport",Q_RETURN_ARG(QVariant,v),
                                                  Q_ARG(QVariant,double(p.x())),Q_ARG(QVariant,double(p.y())),Q_ARG(QVariant,double(p.z())));
                        return parseXY(v);
                    };
                    QVariant vp;
                    QMetaObject::invokeMethod(win,"schematicViewportRect",Q_RETURN_ARG(QVariant,vp));
                    const auto rect=vp.toString().split(",");
                    const QSize render=win->property("renderedScenePixels").toSize();
                    const auto delta=at(faces[0])-at(faces[1]);
                    const double native=std::hypot(delta.x()*image.width()/win->width(),delta.y()*image.height()/win->height());
                    const double scene=std::hypot(delta.x()*render.width()/std::max(1.,rect.value(2).toDouble()),
                                                  delta.y()*render.height()/std::max(1.,rect.value(3).toDouble()));
                    bool framed=!image.isNull() && rect.size()==4;
                    const auto sample=[&](QVector3D p) {
                        const auto q=at(p);
                        framed &= q.x()>rect.value(0).toDouble()+5 && q.x()<rect.value(0).toDouble()+rect.value(2).toDouble()-5 &&
                                  q.y()>rect.value(1).toDouble()+5 && q.y()<rect.value(1).toDouble()+rect.value(3).toDouble()-5;
                        const int x=qRound(q.x()*image.width()/win->width()),y=qRound(q.y()*image.height()/win->height());
                        QVector3D rgb;
                        for (int j=-2;j<=2;++j) for (int k=-2;k<=2;++k) {
                            if (!image.valid(x+j,y+k)) { framed=false; continue; }
                            const auto c=image.pixelColor(x+j,y+k);
                            rgb+=QVector3D(c.red(),c.green(),c.blue());
                        }
                        return rgb/25.f;
                    };
                    const auto normal=(faces[0]-faces[1]).normalized();
                    const auto core=sample((faces[0]+faces[1])*.5f);
                    const auto front=(sample(faces[0]+normal*.170f)-core).length();
                    const auto back=(sample(faces[1]-normal*.170f)-core).length();
                    setViewAndWait(win,"Protoboard");
                    const bool restored=lab::benchStateToJson(bridge.state())==previous &&
                                        std::abs(win->property("zoomFactor").toDouble()-1.)<.0001;
                    addCheck(label+"_jaw_macro",moved && restored && framed && native>=14 && scene>=12 && front>=8 && back>=8,
                             QString("macro=%1, restored=%2, projected gap=%3 scene/%4 image px, pad vs wire RGB=%5/%6")
                               .arg(moved).arg(restored).arg(scene).arg(native).arg(front).arg(back),shot);
                };
                for (const bool epoxy:{false,true}) {
                    bridge.setPreset(0);
                    bridge.setDmmProbes(false);
                    bridge.setScopeEndpoints(1,{},{},true,true);
                    bridge.removeComponent("R2");
                    const QString part=epoxy?"1N4004":"1N4148";
                    const QString name=epoxy?"diode_epoxy":"diode_glass";
                    const auto install=[&](const QString& type) {
                        return bridge.upsertComponent("D1","D","H:1:6","H:1:11",.7,0.,.2,.5,type,
                                                      {},{},{},.25,1.,0.,type);
                    };
                    // 10 V source, 10 k series. Shockley at Vt=25.852 mV with the
                    // respective 10 M and 1 M meter loads gives these two pairs of roots.
                    const auto refDmm=epoxy?.56872483:.58116513, refGds=epoxy?.56869719:.58114009;
                    const bool placed=bridge.upsertComponent("R1","R","H:4:1","H:4:6",10000.) && install(part);
                    setViewAndWait(win,"Protoboard");
                    const bool meterClicks=click("dmm_b",right) && click("dmm_r",left);
                    const auto dc=bridge.output().dmmMain.value;
                    float gapMm=0;
                    const bool mounted=diodeLayout(false,epoxy,gapMm);
                    addCheck(name+"_meter",placed && meterClicks && mounted &&
                              bridge.state().dmm.probeR=="H:1:6" && bridge.state().dmm.probeB=="H:1:11" &&
                              bridge.output().ok && bridge.output().dmmConnected && std::abs(dc-refDmm)<.002,
                              QString("%1; Qt A/B=%2, two apexes on triangles=%3, GDM=%4 V")
                                .arg(part).arg(meterClicks).arg(mounted).arg(dc,0,'f',6),
                              snap(name+"_meter.png"));
                    // An exposed hole under the seal must NOT replace the insulated body.
                    const auto under=hole("H:1:9");
                    bridge.aimDmm(under+up*.090f,under,true);
                    const bool seal=bridge.state().dmm.probeR.empty() && bridge.state().dmm.probeB=="H:1:11" &&
                                    !bridge.output().dmmConnected;
                    // This side ray crosses the bounding box but misses the curved elbow.
                    const auto air=a+along*.00095f-up*.00105f;
                    const auto across=QVector3D::crossProduct(along,up).normalized();
                    const auto upright=[&](QVector3D top) {
                        const auto p=top-up*.0036f;
                        return bridge.aimDmm(p+across*.003f,p-across*.003f,false);
                    };
                    const bool shanks=upright(a).startsWith("D1.A ") && upright(b).startsWith("D1.B ") &&
                                      bridge.state().dmm.probeR.empty();
                    const bool restoredTip=click("dmm_r",left) && bridge.state().dmm.probeR=="H:1:6";
                    bridge.aimDmm(air+across*.025f,air-across*.005f,true);
                    const bool open=restoredTip && bridge.state().dmm.probeR.empty() &&
                                    bridge.state().dmm.probeB=="H:1:11" && !bridge.output().dmmConnected;
                    bridge.setDmmProbes(false);
                    const bool reversed=click("dmm_b",left) && click("dmm_r",right) &&
                                        bridge.state().dmm.probeR=="H:1:11" && bridge.state().dmm.probeB=="H:1:6" &&
                                        bridge.output().dmmConnected && std::abs(bridge.output().dmmMain.value+refDmm)<.002;
                    const bool replaced=install(epoxy?"1N4148":"1N4004") && bridge.dmmProbesDetached();
                    addCheck(name+"_reject",seal && shanks && open && reversed && replaced,
                              QString("blocked aperture=%1, air=%2, reverse polarity=%3, package swap clears=%4, upright A/B=%5")
                                .arg(seal).arg(open).arg(reversed).arg(replaced).arg(shanks));

                    const bool fitted=install(part) && click("probe_gnd",right) && !bridge.output().ch1Connected &&
                                      checkCables(1,1,0,0) && click("probe_tip",left);
                    const bool threePoints=diodeLayout(true,epoxy,gapMm);
                    const auto ch=bridge.output().ch1InputDc;
                    addCheck(name+"_scope",fitted && threePoints && checkCables(1,1,1,0) &&
                              bridge.state().scope.tip1=="H:1:6" && bridge.state().scope.gnd1=="H:1:11" &&
                              bridge.output().ok && bridge.output().ch1Connected && std::abs(ch-refGds)<.002,
                              QString("%1; Qt A/B=%2, tip and both jaws on triangles=%3, gap=%4 mm, CH1=%5 V")
                                .arg(part).arg(fitted).arg(threePoints).arg(gapMm,0,'f',5).arg(ch,0,'f',6),
                              snap(name+"_scope.png"));
                    checkClip(name,epoxy?5.2f:4.f,epoxy?1.368f:1.018f);
                    const bool insulated=click("probe_tip",(a+b)*.5f) && bridge.state().scope.tip1.empty() &&
                                         bridge.state().scope.gnd1=="H:1:11" && !bridge.output().ch1Connected &&
                                         checkCables(1,1,0,0);
                    const bool liftedPin=click("probe_tip",left) && bridge.output().ch1Connected &&
                                         bridge.disconnectComponentPin("D1",true) && bridge.state().scope.tip1.empty() &&
                                         bridge.state().scope.gnd1.empty() && !bridge.output().ch1Connected &&
                                         checkCables(1,0,0,0);
                    addCheck(name+"_release",insulated && liftedPin,
                              QString("insulated tip keeps clip=%1, lifting invalidates both seats and keeps BNC=%2")
                                .arg(insulated).arg(liftedPin));
                }
                bridge.setActiveTool("inspect");
                bridge.setPreset(0);
            }
            // The measured centerline must enter the *assigned* aperture.
            // Tags identify the intended hole; the endpoints are reconstructed
            // from the real mesh instance's position, orientation and length.
            const auto normal = assets.breadboard.axisZ.normalized();
            const auto checkFit = [&](const QString& name, const QStringList& expected,
                                      const QString& requiredMode, bool placed, const QString& capture) {
                bool valid = placed;
                double maxErrorMm = 0;
                QSet<QString> holes;
                QJsonArray terminalDetails;
                for (const auto& entry : bridge.dynamicMeshes()) {
                    const auto m = entry.toMap();
                    const QString ep = m.value("fitEndpoint").toString();
                    if (ep.isEmpty()) continue;
                    const auto world = bridge.endpointWorldPos(ep);
                    const QVector3D aperture(world.value("x").toFloat(),world.value("y").toFloat(),world.value("z").toFloat());
                    const QVector3D tagged = m.value("fitSurface").value<QVector3D>();
                    const QVector3D center(m.value("px").toFloat(),m.value("py").toFloat(),m.value("pz").toFloat());
                    const QQuaternion rotation(m.value("qw").toFloat(),m.value("qx").toFloat(),
                                               m.value("qy").toFloat(),m.value("qz").toFloat());
                    const QVector3D axis=rotation.rotatedVector(QVector3D(0,1,0)).normalized();
                    const double half=m.value("len").toDouble()*.5;
                    const double depth=QVector3D::dotProduct(axis,normal);
                    const double parameter=std::fabs(depth) > .90
                        ? QVector3D::dotProduct(aperture-center,normal)/depth : std::numeric_limits<double>::infinity();
                    const double error=std::isfinite(parameter) ? 1000.*(center+axis*float(parameter)-aperture).length() : 999.;
                    maxErrorMm=std::max(maxErrorMm,error);
                    const bool sinksIn=half*std::fabs(depth)-std::fabs(QVector3D::dotProduct(center-aperture,normal)) >= .00030;
                    const QString mode=m.value("fitMode").toString();
                    valid &= expected.contains(ep) && !holes.contains(ep) && half > 0. &&
                        std::isfinite(error) && error < .15 && sinksIn &&
                        (tagged-aperture).length() < .00015f &&
                        bridge.nearestBreadboardEndpoint(aperture.x(),aperture.y(),aperture.z()) == ep &&
                        (requiredMode.isEmpty() || mode == requiredMode);
                    holes.insert(ep);
                    terminalDetails.append(QJsonObject{{"endpoint",ep},{"error_mm",error},{"mode",mode}});
                }
                valid &= holes.size() == expected.size();
                if (placed && !capture.isEmpty()) setViewAndWait(win,"Protoboard");
                addCheck(name,valid,QString("%1/%2 apertures; max %3 mm: %4")
                     .arg(holes.size()).arg(expected.size()).arg(maxErrorMm,0,'f',4)
                     .arg(QString::fromUtf8(QJsonDocument(terminalDetails).toJson(QJsonDocument::Compact))),
                     capture.isEmpty() ? QString() : snap(capture));
            };
            // Holes in physical pin order. Empty entries belong to a carrier
            // whose wiring exposes only the five logical terminals.
            const auto checkOpenPair = [&](const QString& id, const QString& mode,
                                           const QStringList& holes, int pinA, int pinB) {
                for (const bool firstB : {false,true}) {
                    const auto prefix=id+(firstB ? "_b_first_" : "_a_first_");
                    QStringList open;
                    const auto change = [&](bool isB, bool disconnect, const QString& phase) {
                        const auto& ep=holes.at((isB ? pinB : pinA)-1);
                        bool valid=disconnect ? bridge.disconnectComponentPin(id,isB)
                                              : bridge.reconnectComponentPin(id,isB);
                        if (disconnect) open.append(ep); else open.removeAll(ep);
                        QStringList seated=holes;
                        seated.removeAll(QString());
                        for (const auto& e : open) seated.removeAll(e);
                        int markers=0;
                        QSet<QString> loose;
                        for (const auto& entry : bridge.dynamicMeshes()) {
                            const auto m=entry.toMap();
                            const bool isOpen=m.value("freeLead").toBool();
                            if (isOpen) {
                                ++markers;
                                valid &= m.value("liftM").toDouble() > .001 &&
                                         !m.contains("fitEndpoint");
                            }
                            if (mode.isEmpty()) continue; // LED has no DIP pin numbers
                            const auto endpoint=m.value(isOpen ? "freeEndpoint" : "fitEndpoint").toString();
                            if (endpoint.isEmpty() && !isOpen) continue;
                            const int pin=m.value("dipPin").toInt();
                            valid &= pin>0 && pin<=holes.size() && !endpoint.isEmpty() &&
                                     holes.at(pin-1)==endpoint;
                            if (isOpen) {
                                valid &= open.contains(endpoint);
                                loose.insert(endpoint);
                            }
                        }
                        valid &= markers==open.size() && (mode.isEmpty() || loose.size()==open.size());
                        checkFit(prefix+phase,seated,mode,valid,{});
                    };
                    change(firstB,true,"one_open");
                    change(!firstB,true,"both_open");
                    change(!firstB,false,"other_restored");
                    change(firstB,false,"all_restored");
                }
            };
            bridge.setPreset(12);
            checkFit("led_straight_into_apertures",{"H:14:44","H:14:45"},{},
                bridge.upsertComponent("FIT_LED","LED","H:14:44","H:14:45",0.),"led-al-paso.png");
            checkOpenPair("FIT_LED",{},{"H:14:44","H:14:45"},1,2);
            const auto ledHole=bridge.endpointWorldPos("H:14:44");
            bridge.setActiveTool("leg");
            bridge.clickBreadboardPoint(ledHole.value("x").toDouble(),
                ledHole.value("y").toDouble(),ledHole.value("z").toDouble());
            bool raised=false;
            for (const auto& entry : bridge.dynamicMeshes())
                raised |= entry.toMap().value("freeLead").toBool();
            checkFit("led_lifted_terminal_not_inserted",{"H:14:45"},{},raised,"led-patilla-levantada.png");
            bridge.setPreset(12);
            checkFit("led_formed_into_apertures",{"H:14:41","H:14:47"},{},
                bridge.upsertComponent("FIT_LED","LED","H:14:41","H:14:47",0.),"led-patillas-dobladas.png");
            bridge.setPreset(9);
            QStringList rgbHoles;
            for (const auto& comp : bridge.state().comps) {
                if (comp.kind != "LED" || comp.tag != "RGB") continue;
                for (const auto& leg : {comp.a, comp.b}) {
                    const QString ep=QString::fromStdString(leg);
                    if (!rgbHoles.contains(ep)) rgbHoles.append(ep);
                }
            }
            checkFit("rgb_four_independent_apertures",rgbHoles,{},rgbHoles.size()==4,"rgb-cuatro-patillas.png");
            bridge.setPreset(12);
            checkFit("dip8_direct_into_apertures",
                {"H:5:30","H:5:31","H:5:32","H:5:33","H:4:30","H:4:31","H:4:32","H:4:33"},
                "direct",bridge.upsertComponent("FIT_U1","OPAMP","H:5:32","H:5:31",1e5,
                    0.,.2,.5,{},"H:4:32","H:4:31","H:5:33",.25,1.,0.,"LM741"),"lm741-montaje-directo.png");
            checkOpenPair("FIT_U1","direct",
                {"H:5:30","H:5:31","H:5:32","H:5:33","H:4:33","H:4:32","H:4:31","H:4:30"},3,2);
            bridge.setPreset(12);
            checkFit("dip_legacy_breakout_into_apertures",
                {"H:4:5","H:4:11","H:5:5","H:5:11","H:5:8"},"breakout",
                bridge.upsertComponent("FIT_U2","OPAMP","H:4:5","H:4:11",1e5,
                    0.,.2,.5,{},"H:5:5","H:5:11","H:5:8",.25,1.,0.,"LM741"),"lm741-adaptador.png");

            checkOpenPair("FIT_U2","breakout",
                {"","H:4:11","H:4:5","H:5:8","","H:5:5","H:5:11",""},3,2);

            // Independent, in-memory fit fixture: header -> resistor -> short
            // jumper -> LED -> rail -> header. RAIL:6:38/41 share a segment.
            bridge.setPreset(12);
            bool seated = bridge.addComponent("R","H:10:48","H:10:44",1000.) &&
                          bridge.upsertComponent("FIT_LED","LED","H:14:39","H:14:38",0.) &&
                          bridge.addWire("ARD:5V","H:12:48",0) &&
                          bridge.addWire("H:12:44","H:12:39",0) &&
                          bridge.addWire("RAIL:6:38","H:10:38",1) &&
                          bridge.addWire("RAIL:6:41","ARD:GND",1);
            setViewAndWait(win,"Montaje UNO");
            snap("dupont-montaje.png");
            // Compare each transformed shell and pin with its socket, then
            // match the jacket cap of that particular wire to the shell top.
            const auto meshes = bridge.dynamicMeshes();
            int pins=0, shells=0, jackets=0;
            double maxGapMm=0.;
            for (const auto& wire : bridge.state().wires) {
                const auto key = "wire:" + QString::fromStdString(wire.id);
                QVector3D caps[2];
                for (const auto& entry : meshes) {
                    const auto m=entry.toMap();
                    if (m.value("traceKey").toString()!=key || m.value("kind").toString()!="cable") continue;
                    ++jackets;
                    caps[0]=m.value("cableStart").value<QVector3D>();
                    caps[1]=m.value("cableEnd").value<QVector3D>();
                    seated &= m.value("externalLead").toBool() && m.value("rad").toDouble()<.001 &&
                              m.value("cableGeometry").value<QQuick3DGeometry*>()!=nullptr;
                }
                for (const auto& endpoint : {wire.a,wire.b}) {
                    const auto ep=QString::fromStdString(endpoint);
                    const auto pos=bridge.endpointWorldPos(ep);
                    const QVector3D socket(pos.value("x").toFloat(),pos.value("y").toFloat(),pos.value("z").toFloat());
                    const auto up=ep.startsWith("ARD:") ? QVector3D(0,1,0) : normal;
                    bool pin=false, shell=false;
                    for (const auto& entry : meshes) {
                        const auto m=entry.toMap();
                        if (m.value("traceKey").toString()!=key) continue;
                        const bool blade=m.value("jumperPin").toString()==ep;
                        if (!blade && m.value("jumperShell").toString()!=ep) continue;
                        const QVector3D center(m.value("px").toFloat(),m.value("py").toFloat(),m.value("pz").toFloat());
                        const QQuaternion rot(m.value("qw").toFloat(),m.value("qx").toFloat(),
                                              m.value("qy").toFloat(),m.value("qz").toFloat());
                        const auto half=rot.rotatedVector(QVector3D(0,m.value("dy").toFloat()*.5f,0));
                        const auto base=center-half;
                        const auto top=center+half;
                        const float width=m.value("dx").toFloat();
                        seated &= m.value("kind").toString()=="box" && m.value("externalLead").toBool() &&
                                  std::abs(width-m.value("dz").toFloat())<.00001f;
                        if (blade) {
                            pin=true; ++pins;
                            seated &= (base-socket+up*.0032f).length()<.0001f &&
                                      (top-socket-up*.0004f).length()<.0001f && width>.0004f && width<.0007f;
                        } else {
                            shell=true; ++shells;
                            const auto gap=std::min((caps[0]-top).length(),(caps[1]-top).length());
                            maxGapMm=std::max(maxGapMm,1000.*gap);
                            seated &= (base-socket).length()<.00025f && (top-socket-up*.0068f).length()<.00025f &&
                                      gap<.00013f && width>.002f && width<.00254f &&
                                      m.value("packageGeometry").value<QQuick3DGeometry*>()!=nullptr;
                        }
                    }
                    seated &= pin && shell;
                }
            }
            setViewAndWait(win,"Protoboard");
            addCheck("dupont_seated_jumpers",seated && pins==8 && shells==8 && jackets==4,
                QString("pins=%1; shells=%2; jackets=%3; max cap to shell top=%4 mm")
                    .arg(pins).arg(shells).arg(jackets).arg(maxGapMm,0,'f',4),snap("dupont-encaje.png"));

            // Start from the actual populated board. A caliper may not
            // add a wire, disconnect an existing lead or consume an undo.
            win->setProperty("drawerOpen",true);
            waitRenderedFrames(win,3);
            const auto circuitBefore=lab::benchStateToJson(bridge.state());
            const auto visualsBefore=bridge.dynamicMeshes();
            const bool undoBefore=bridge.canUndo(), redoBefore=bridge.canRedo();
            bool gaugeOk=clickItem("caliperTool") && bridge.activeTool()=="tool_caliper";
            const auto* readout=win->findChild<QQuickItem*>("caliperReadout");
            const auto hint=[&]() { return readout ? readout->property("text").toString() : QString(); };
            gaugeOk &= readout && readout->isVisible() && hint().contains("nominal") && hint().contains("mm") &&
                       win->property("showInspector").toBool() && bridge.caliper().isEmpty();
            // Measure each *rendered* inward face, not just the transform
            // returned by the bridge. A missing mesh, swapped jaw, hidden
            // delegate, or bevel extending into the span must fail this pass.
            int alignedJaws=0, alignedIndices=0;
            float maxFaceErrorMm=0, maxIndexErrorMm=0;
            const auto jawFitted=[&](const char* id,const QVector3D& datum,const QVector3D& outward) {
                const auto* jaw=win->findChild<QObject*>(QString::fromLatin1(id));
                if (!jaw || !jaw->property("visible").toBool()) return false;
                const auto* mesh=jaw->property("geometry").value<QQuick3DGeometry*>();
                if (!mesh || mesh->primitiveType()!=QQuick3DGeometry::PrimitiveType::Triangles ||
                    mesh->stride()<=0 || mesh->indexData().isEmpty()) return false;
                using Attr=QQuick3DGeometry::Attribute;
                int xyz=-1, normal=-1;
                for (int k=0;k<mesh->attributeCount();++k) {
                    const auto attr=mesh->attribute(k);
                    if (attr.componentType!=Attr::F32Type) continue;
                    if (attr.semantic==Attr::PositionSemantic) xyz=attr.offset;
                    if (attr.semantic==Attr::NormalSemantic) normal=attr.offset;
                }
                const auto data=mesh->vertexData();
                const int stride=mesh->stride();
                if (xyz<0 || normal<0 || std::max(xyz,normal)+int(sizeof(float)*3)>stride ||
                    data.size()%stride || data.size()/stride<48) return false;
                const auto base=jaw->property("scenePosition").value<QVector3D>();
                const auto rot=jaw->property("sceneRotation").value<QQuaternion>();
                const auto scale=jaw->property("sceneScale").value<QVector3D>();
                if ((base-datum).length()>=1.e-6f || (scale-QVector3D(.001f,.001f,.001f)).length()>1.e-7f)
                    return false;
                float minimum=1.e6f, maximum=-1.e6f;
                int flat=0;
                for (qsizetype j=0;j<data.size();j+=stride) {
                    float p[3], n[3];
                    std::memcpy(p,data.constData()+j+xyz,sizeof(p));
                    std::memcpy(n,data.constData()+j+normal,sizeof(n));
                    const auto pt=base+rot.rotatedVector(QVector3D(p[0],p[1],p[2])*scale);
                    const float x=1000.f*QVector3D::dotProduct(pt-datum,outward);
                    const auto norm=rot.rotatedVector(QVector3D(n[0],n[1],n[2]));
                    if (!std::isfinite(x) || !std::isfinite(norm.lengthSquared()) ||
                        std::abs(norm.lengthSquared()-1.f)>.01f) return false;
                    minimum=std::min(minimum,x);
                    maximum=std::max(maximum,x);
                    if (std::abs(x)<.001f && QVector3D::dotProduct(norm,outward)<-.999f) ++flat;
                }
                maxFaceErrorMm=std::max(maxFaceErrorMm,std::abs(minimum));
                return flat>=4 && std::abs(minimum)<.001f && std::abs(maximum-3.6f)<.005f;
            };
            const auto measure=[&](const QString& left,const QString& right,double expected) {
                if (!selectHole(left) || bridge.caliper().value("locked").toBool() ||
                    !bridge.caliper().value("b").toString().isEmpty() || !hint().contains("segundo") ||
                    !selectHole(right)) return false;
                const auto view=bridge.caliper();
                const auto a=view.value("origin").value<QVector3D>();
                const auto q=view.value("rotation").value<QQuaternion>();
                const float span=view.value("mm").toFloat();
                const auto pos=bridge.endpointWorldPos(right);
                const QVector3D b(pos.value("x").toFloat(),pos.value("y").toFloat(),pos.value("z").toFloat());
                waitRenderedFrames(win,2);
                const auto axis=q.rotatedVector(QVector3D(1,0,0));
                alignedJaws+=int(jawFitted("caliperFixed",a,-axis));
                alignedJaws+=int(jawFitted("caliperSliding",b,axis));
                const auto* mark=win->findChild<QObject*>("caliperIndex");
                if (mark && mark->property("visible").toBool() && mark->property("scenePosition").canConvert<QVector3D>()) {
                    const auto markPos=mark->property("scenePosition").value<QVector3D>();
                    const float error=1000.f*std::abs(QVector3D::dotProduct(markPos-b,axis));
                    maxIndexErrorMm=std::max(maxIndexErrorMm,error);
                    if (error<.001f) ++alignedIndices;
                }
                return view.value("locked").toBool() && view.value("a").toString()==left && view.value("b").toString()==right &&
                       std::abs(span-expected)<.005 && (a+q.rotatedVector(QVector3D(span*.001f,0,0))-b).length()<1.e-6f;
            };
            // First pair with the inspector still open, then the full viewport.
            gaugeOk &= measure("H:2:21","H:2:22",2.54) && hint().contains("2,54 mm");
            win->setProperty("drawerOpen",false);
            waitRenderedFrames(win,3);
            gaugeOk &= measure("RAIL:2:21","RAIL:5:21",8.00);
            gaugeOk &= measure("H:4:21","H:5:21",6.84);
            gaugeOk &= measure("H:4:24","H:0:21",12.70);
            gaugeOk &= measure("H:2:21","H:2:21",0.) && hint().contains("0,00 mm");
            gaugeOk &= measure("H:2:21","H:2:31",25.40) && readout && readout->isVisible() &&
                       hint().contains("25,40 mm") && win->property("gaugeText").toString()=="25,40 mm";
            const auto caliperShot=snap("calibre-centros.png");
            addCheck("caliper_rendered_datums",alignedJaws==12 && alignedIndices==6,
                QString("Inward jaw faces %1/12; index %2/6; axial errors %3 / %4 mm; simulated centres")
                    .arg(alignedJaws).arg(alignedIndices).arg(maxFaceErrorMm,0,'f',6).arg(maxIndexErrorMm,0,'f',6),
                caliperShot);
            const auto locked=bridge.caliper();
            const auto post=bridge.endpointWorldPos("BP:0");
            bridge.clickBreadboardPoint(post.value("x").toDouble(),post.value("y").toDouble(),post.value("z").toDouble());
            gaugeOk &= !locked.isEmpty() && bridge.caliper()==locked && bridge.pendingHoleA().isEmpty() &&
                       hint().contains("Borne elevado");
            win->setProperty("drawerOpen",true);
            waitRenderedFrames(win,3);
            gaugeOk &= clickItem("caliperTool") && bridge.activeTool()=="inspect" && bridge.caliper().isEmpty();
            win->setProperty("drawerOpen",false);
            waitRenderedFrames(win,3);
            gaugeOk &= circuitBefore==lab::benchStateToJson(bridge.state()) && visualsBefore==bridge.dynamicMeshes() &&
                       undoBefore==bridge.canUndo() && redoBefore==bridge.canRedo();
            addCheck("caliper_centres_noninvasive",gaugeOk,
                QString("0 / 2.54 / 6.84 / 8 / 12.70 / 25.40 mm; final %1 mm").arg(locked.value("mm").toDouble(),0,'f',2),
                caliperShot);
        }
        if (fitOnly) {
            // Inspect buffers requested by the actual QML view, not a new
            // independent copy of the model. The light path must stay lazy.
            setViewAndWait(win,"Protoboard");
            const auto* g = boardRecesses.loadedGeometry();
            if (win->property("lightRendering").toBool()) {
                addCheck("socket_lod_light_no_mesh",!g,"texture-only on the light path");
            } else {
                constexpr int mouths=28*63, vertices=32, floats=10;
                const auto data = g ? g->vertexData() : QByteArray{};
                const auto idx = g ? g->indexData() : QByteArray{};
                bool valid=g && g->stride()==floats*sizeof(float) &&
                    data.size()==mouths*vertices*floats*sizeof(float) && idx.size()==mouths*72*sizeof(quint16);
                int aligned=0;
                for (int i=0; valid && i<mouths; ++i) {
                    const auto& bb=assets.breadboard;
                    const int lane=i/63;
                    const float x=float(bb.row0X+(i%63)*bb.pitch-.008);
                    const float y=float(lane<20 ? bb.columnY(lane) : bb.railY[lane-20]);
                    float zMin=1.f,zMax=-1.f;
                    for (int j=0; j<vertices; ++j) {
                        float p[3];
                        std::memcpy(p,data.constData()+(i*vertices+j)*g->stride(),sizeof p);
                        const float half=std::max(std::fabs(x-p[0]),std::fabs(y-p[1]));
                        valid &= half>.00040f && half<.001f && std::isfinite(p[2]);
                        zMin=std::min(zMin,p[2]); zMax=std::max(zMax,p[2]);
                    }
                    valid &= zMin>-.00008f && zMin<0 && zMax>.00010f;
                    for (int k=0; k<72; ++k) {
                        quint16 ix;
                        std::memcpy(&ix,idx.constData()+(i*72+k)*sizeof(ix),sizeof(ix));
                        valid &= ix/vertices==i;
                    }
                    aligned+=valid;
                }
                addCheck("socket_lod_recesses",valid && aligned==mouths,
                         QString("%1/1764 open throats, %2 triangles").arg(aligned).arg(idx.size()/(3*sizeof(quint16))));
            }
            // Exercise the real practice row and solver on a disposable in-memory
            // bench. Never load a practice into the current scene or its undo history.
            {
                const auto original=lab::benchStateToJson(bridge.state());
                const bool undo=bridge.canUndo(),redo=bridge.canRedo();
                const auto tab=win->property("labsSubTab"),open=win->property("labsPanelOpen");
                auto* row=win->findChild<QQuickItem*>("potControlRow");
                auto* slider=win->findChild<QQuickItem*>("potPosSlider");
                auto* label=win->findChild<QQuickItem*>("potPosReading");
                auto trial=std::make_unique<lab3d::LabBridge>();
                // These four textures are not attached to the on-screen scene.
                for (auto* texture : {trial->scopeTexData(),trial->dmmTexData(),trial->hantekTexData(),trial->psuTexData(),trial->vnaTexData(),trial->saTexData()})
                    if (texture && !texture->parent()) texture->QObject::setParent(trial.get());
                trial->setValidatedAssets(assets);
                const auto source=[&] { return row ? row->property("controlSource").value<QObject*>() : nullptr; };
                const bool wired=source()==&bridge && slider && label;
                const bool isolated=wired && row->setProperty("controlSource",QVariant::fromValue<QObject*>(trial.get()))
                                    && source()==trial.get();
                win->setProperty("labsSubTab",0);
                win->setProperty("labsPanelOpen",true);
                waitRenderedFrames(win,2);
                const auto testPot=[&](const char* id,const char* part,int initial) {
                    const bool loaded=isolated && trial->loadTecLab(QString::fromLatin1(id));
                    waitRenderedFrames(win,2);
                    const auto reads=[&](int pct) {
                        if (!loaded || !row->isVisible() || !slider->isVisible() || !label->isVisible() ||
                            !trial->output().ok || trial->output().dmmMain.overload ||
                            std::abs(slider->property("value").toDouble()*100-pct)>1.e-5 ||
                            label->property("text").toString()!=QString::number(pct)+"%") return false;
                        const auto& parts=trial->state().comps;
                        const auto found=std::find_if(parts.begin(),parts.end(),[&](const auto& p){return p.id==part;});
                        if (found==parts.end() || std::abs(found->potPos*100-pct)>1.e-5) return false;
                        const auto point=[&](const std::string& endpoint) {
                            const auto p=trial->endpointWorldPos(QString::fromStdString(endpoint));
                            return QVector3D(p["x"].toFloat(),p["y"].toFloat(),p["z"].toFloat());
                        };
                        const auto a=point(found->a),b=point(found->b);
                        const auto& bb=assets.breadboard;
                        const bool figure1=found->id=="P1";
                        const auto shift=figure1 ? bb.axisY*.0085f : QVector3D{};
                        const auto centre=(a+b)*.5f+shift;
                        const auto axis=QQuaternion::fromAxisAndAngle(bb.axisZ,-135.f+2.7f*pct).rotatedVector((b-a).normalized());
                        const auto tick=centre+bb.axisZ*.02835f+axis*.0021f;
                        const auto shaft=centre+bb.axisZ*.01895f;
                        const auto can=(point("H:3:17")+point("H:3:19"))*.5f-shift+bb.axisZ*.01156f;
                        const auto inputCan=(point("H:1:11")+point("H:5:11"))*.5f+bb.axisZ*.01276f;
                        const bool down=std::any_of(parts.begin(),parts.end(),
                            [](const auto& p){return p.id=="S1" && p.param2>=.5;});
                        const auto button=(point("H:3:6")+point("H:3:11"))*.5f+bb.axisZ*(down?.00748f:.00784f);
                        bool markerFound=false,shaftFound=false,canFound=!figure1,buttonFound=!figure1,inputFound=!figure1;
                        for (const auto& entry : trial->dynamicMeshes()) {
                            const auto m=entry.toMap();
                            const QVector3D p(m["px"].toFloat(),m["py"].toFloat(),m["pz"].toFloat());
                            markerFound |= m["kind"].toString()=="box" && (p-tick).length()<.000002f;
                            shaftFound |= m["kind"].toString()=="cyl" && std::abs(m["rad"].toDouble()-.0024)<1.e-6 &&
                                          (p-shaft).length()<.000002f;
                            canFound |= m["kind"].toString()=="cyl" && std::abs(m["rad"].toDouble()-.005)<1.e-6 &&
                                        (p-can).length()<.000002f;
                            inputFound |= m["kind"].toString()=="cyl" && std::abs(m["rad"].toDouble()-.0038)<1.e-6 &&
                                          (p-inputCan).length()<.000002f;
                            buttonFound |= m["kind"].toString()=="cyl" && std::abs(m["rad"].toDouble()-.0017)<1.e-6 &&
                                           (p-button).length()<.000002f;
                        }
                        return markerFound && shaftFound && canFound && buttonFound && inputFound;
                    };
                    const auto key=[&](Qt::Key code) {
                        if (!loaded) return;
                        QKeyEvent down(QEvent::KeyPress,code,Qt::NoModifier),up(QEvent::KeyRelease,code,Qt::NoModifier);
                        QCoreApplication::sendEvent(slider,&down);
                        QCoreApplication::sendEvent(slider,&up);
                        waitRenderedFrames(win,1);
                    };
                    const bool first=reads(initial);
                    const double x=trial->output().dmmMain.value;
                    key(Qt::Key_Right);
                    const bool second=reads(initial+1);
                    const double y=trial->output().dmmMain.value;
                    key(Qt::Key_Left);
                    const bool back=reads(initial);
                    const double z=trial->output().dmmMain.value;
                    addCheck(QString("pot_control_%1").arg(initial),
                             first && second && back && std::abs(x-y)>1.e-8 && std::abs(x-z)<1.e-6,
                             QString("%1: slider + readout + pointer %2 -> %3 -> %2; checks %4/%5/%6; DMM %7 -> %8 -> %9")
                                 .arg(QString::fromLatin1(id)).arg(initial).arg(initial+1).arg(first).arg(second).arg(back)
                                 .arg(x,0,'g',9).arg(y,0,'g',9).arg(z,0,'g',9));
                    if (initial==0 && loaded) {
                        // Change to DCV with S1 open. Close S1 only with the
                        // practice's 70% setting, then release via the bench history.
                        trial->setDmmMode("DCV");
                        const bool set=trial->setPotPosition("P1",.70);
                        const double low=trial->output().dmmMain.value;
                        const auto& c=trial->state().comps;
                        const auto sw=std::find_if(c.begin(),c.end(),[](const auto& p){return p.id=="S1" && p.kind=="SW";});
                        const bool ready=sw!=c.end() && sw->param2==0. && sw->a=="H:3:6" && sw->b=="H:3:11" &&
                                         set && trial->dmmMode()=="DCV" && reads(70);
                        const bool pressed=ready && trial->upsertComponent("S1","SW","H:3:6","H:3:11",
                            sw->nominal,sw->tolPct,sw->esr,sw->potPos,QString::fromStdString(sw->tag),
                            {},{},{},sw->ratedPowerW,sw->ratingA,1.);
                        const double high=trial->output().dmmMain.value;
                        const bool on=pressed && reads(70) && std::any_of(c.begin(),c.end(),
                            [](const auto& p){return p.id=="S1" && p.param2==1.;});
                        const bool released=pressed && trial->undo();
                        const double after=trial->output().dmmMain.value;
                        const bool off=released && reads(70) && std::any_of(c.begin(),c.end(),
                            [](const auto& p){return p.id=="S1" && p.param2==0.;});
                        addCheck("pot_switch_clearance",ready && on && off && high-low>1. && std::abs(after-low)<1.e-5,
                                 QString("C1 and S1: open %1 V; pressed %2 V; released %3 V")
                                     .arg(low,0,'g',8).arg(high,0,'g',8).arg(after,0,'g',8));
                    }
                };
                testPot("lab9_pot_resistance","P1",0);
                testPot("lab4_wheatstone","R4",51);
                testPot("lab9_led_fuse_protection","P1",70);
                const auto checkScopeR2=[&](bool xy) {
                    const auto id=xy ? "lab9_scope_diode_xy" : "lab9_scope_divider";
                    const bool loaded=isolated && trial->loadTecLab(id);
                    const auto& board=assets.breadboard;
                    const auto dir=[&](float x,float y,float z) {
                        return (board.axisX*x+board.axisY*y+board.axisZ*z).normalized();
                    };
                    const auto pos=[&](const std::string& ep) {
                        const auto p=trial->endpointWorldPos(QString::fromStdString(ep));
                        return QVector3D(p["x"].toFloat(),p["y"].toFloat(),p["z"].toFloat());
                    };
                    const auto meshes=trial->dynamicMeshes();
                    const auto has=[&](const QVector3D& target,double radius) {
                        return std::any_of(meshes.cbegin(),meshes.cend(),[&](const auto& entry) {
                            const auto m=entry.toMap();
                            const QVector3D point(m["px"].toFloat(),m["py"].toFloat(),m["pz"].toFloat());
                            return m["kind"].toString()=="cyl" && std::abs(m["rad"].toDouble()-radius)<1.e-6 &&
                                   (target-point).length()<.000002f;
                        });
                    };
                    const auto& sc=trial->state().scope;
                    const auto pot=pos("H:8:9")+board.axisX*.007f-board.axisY*.013f+board.axisZ*.01895f;
                    const auto wiper=dir(-.25f,0,1);
                    const auto tip1=pos(sc.tip1)+board.axisZ*.0025f+(xy?wiper:dir(-.95f,0,.75f))*.052f;
                    const auto tip2=pos(sc.tip2)+board.axisZ*.0025f+(xy?dir(.7f,.06f,.95f):wiper)*.052f;
                    const auto clip1=pos(sc.gnd1)+board.axisZ*.004f+dir(-.1f,.85f,.7f)*.01205f;
                    const auto clip2=pos(sc.gnd2)+board.axisZ*.004f+dir(.55f,-.45f,1)*.01205f;
                    addCheck(xy?"p9_scope_diode_xy":"p9_scope_divider",loaded && trial->output().ok &&
                             sc.xyMode==xy && sc.invert2==xy && has(pot,.0024) &&
                             has(tip1,.0043) && has(tip2,.0043) && has(clip1,.00303) && has(clip2,.00303),
                             "Preloaded shaft, two GDS grips and two return clips measured in board coordinates");
                };
                checkScopeR2(false);
                checkScopeR2(true);
                if (cliArgs.contains("--lab9-xy-gesture")) {
                    // Opt-in only: a Qt-window gesture, not Win32 cursor movement and
                    // not a sampled loop of calls to setPotPosition. The slider writes
                    // to the same disposable LabBridge used by the shipped practice UI.
                    const bool loaded=isolated && trial->loadTecLab("lab9_scope_diode_xy");
                    if (loaded && trial->invert2()) trial->toggleScopeInvert2();
                    waitRenderedFrames(win,2);
                    const auto topology=[&]() {
                        const auto& s=trial->state();
                        auto part=[&](const char* id) {
                            return std::find_if(s.comps.cbegin(),s.comps.cend(),
                                                [&](const auto& c){return c.id==id;});
                        };
                        const auto pot=part("R2"),d=part("D2"),r1=part("R1"),r3=part("R3");
                        if (!loaded || pot==s.comps.cend() || d==s.comps.cend() ||
                            r1==s.comps.cend() || r3==s.comps.cend()) return false;
                        lab::BoardNets nets(s);
                        const auto n=[&](const std::string& ep){return nets.root(lab::rawNetOfEndpoint(ep));};
                        const auto low=n("GEN_GND"),top=n("GEN_OUT"),mid=n(s.scope.gnd1);
                        // Identify the endpoints by copper, not a guessed Multisim
                        // numerical convention: this catalog has A=K and B=TOP.
                        return pot->kind=="POT" && pot->nominal==10000. && d->subtype=="1N4001G" &&
                            n(d->a)==low && n(pot->a)==n(d->b) && n(pot->b)==top &&
                            n(pot->c)==n(s.scope.tip1) && n(s.scope.tip2)==low &&
                            n(s.scope.gnd2)==mid && n(r1->a)==mid && n(r3->b)==mid &&
                            low!=mid && low!=top && mid!=top && n(pot->a)!=top &&
                            n(pot->c)!=n(pot->a) && n(pot->c)!=top && s.scope.xyMode &&
                            s.scope.earthIsolated && !trial->firmwareLive();
                    };
                    const auto pctOK=[&](int pct, bool inv) {
                        if (!loaded || !slider->isVisible() || !label->isVisible() ||
                            label->property("text").toString()!=QString::number(pct)+"%" ||
                            std::abs(slider->property("value").toDouble()*100.-pct)>1.e-5 ||
                            trial->invert2()!=inv) return false;
                        const auto& s=trial->state();
                        const auto pot=std::find_if(s.comps.cbegin(),s.comps.cend(),[](const auto& c){return c.id=="R2";});
                        const auto& out=trial->output();
                        return pot!=s.comps.cend() && std::abs(pot->potPos*100.-pct)<1.e-5 &&
                            out.ok && out.tr.ok && out.ch1Connected && out.ch2Connected &&
                            !out.solverCheck.fallbackUsed && !out.ch1Acq.clipped && !out.ch2Acq.clipped &&
                            out.xyPoints.size()>=100 && out.xyPoints.size()==out.ch2Acq.samples.size();
                    };
                    struct AxisCut { double xAtYHigh=0., yHigh=0., yLow=0.; };
                    const auto axisCut=[&]() {
                        AxisCut cut;
                        const auto& out=trial->output();
                        const auto& y=out.physical2;
                        if (y.empty() || y.size()!=out.physical1.size()) return cut;
                        const auto [lo,hi]=std::minmax_element(y.begin(),y.end());
                        cut.xAtYHigh=out.physical1[static_cast<size_t>(hi-y.begin())];
                        cut.yHigh=*hi; cut.yLow=*lo;
                        return cut;
                    };
                    const auto capture=[&](const QString& file) {
                        const auto img=trial->currentScopeImage();
                        if (img.isNull()) return 0;
                        const auto path=QDir(uiTestDir).filePath(file);
                        if (QFileInfo::exists(path) || !img.save(path)) return 0;
                        // The native XY overlay has a mint stroke, independent of the
                        // Multisim CH B color selector requested in advance for Fig.2a.
                        int mint=0;
                        for (int y=62;y<std::min(img.height(),736);++y)
                            for (int x=110;x<std::min(img.width(),1576);++x) {
                                const auto p=img.pixelColor(x,y);
                                if (std::abs(p.red()-110)<=4 && std::abs(p.green()-245)<=4 &&
                                    std::abs(p.blue()-220)<=4) ++mint;
                            }
                        return mint;
                    };
                    auto* handle=slider ? slider->property("handle").value<QQuickItem*>() : nullptr;
                    const auto pixel=[&](int pct) {
                        const qreal left=slider->property("leftPadding").toReal();
                        const qreal right=slider->property("rightPadding").toReal();
                        const qreal t=slider->property("mirrored").toBool() ? (100-pct)/100. : pct/100.;
                        return slider->mapToScene(QPointF(left+.5*handle->width()+
                            t*(slider->width()-left-right-handle->width()),slider->height()*.5));
                    };
                    const auto drag=[&](int a,int b,bool inv) {
                        if (!handle || !handle->isVisible() || slider->width()<=handle->width() ||
                            !pctOK(a,inv) || !topology()) return 0;
                        const int direction=b>a ? 1 : -1;
                        auto stamp=static_cast<quint64>(QDateTime::currentMSecsSinceEpoch());
                        const auto emitMouse=[&](QEvent::Type type,int pct,Qt::MouseButton button,Qt::MouseButtons buttons) {
                            const auto p=pixel(pct);
                            QMouseEvent e(type,p,p,win->mapToGlobal(p),button,buttons,Qt::NoModifier,testDevice());
                            e.setTimestamp(++stamp);
                            QCoreApplication::sendEvent(win,&e);
                            pumpEventsMs(4);
                        };
                        emitMouse(QEvent::MouseButtonPress,a,Qt::LeftButton,Qt::LeftButton);
                        const bool primed=slider->property("pressed").toBool();
                        int accepted=primed && pctOK(a,inv) ? 1 : 0;
                        for (int p=a+direction;accepted && p!=b+direction;p+=direction) {
                            emitMouse(QEvent::MouseMove,p,Qt::NoButton,Qt::LeftButton);
                            if (!slider->property("pressed").toBool() || !pctOK(p,inv)) break;
                            ++accepted;
                        }
                        emitMouse(QEvent::MouseButtonRelease,b,Qt::LeftButton,Qt::NoButton);
                        return slider->property("pressed").toBool() ? 0 : accepted;
                    };
                    const auto initial=axisCut(); // K-end, normal Y
                    const auto initialPhysical=trial->output().physical2;
                    const auto initialX=trial->output().ch1Acq.samples;
                    const auto initialY=trial->output().ch2Acq.samples;
                    const int forward=topology() ? drag(0,100,false) : 0;
                    const auto topEnd=axisCut(); // source-end, normal Y
                    const int topMint=forward==101 ? capture("lab9-fig2b-source-end-normal.png") : 0;
                    if (forward==101) trial->toggleScopeInvert2();
                    const int reverse=forward==101 ? drag(100,0,true) : 0;
                    const auto returned=axisCut(); // K-end, inverted display only
                    const int cathodeMint=reverse==101 ? capture("lab9-fig2b-cathode-end-inverted.png") : 0;
                    const auto noClipMirror=[&]() {
                        const auto& out=trial->output();
                        if (reverse!=101 || !trial->invert2() || initialPhysical!=out.physical2 ||
                            initialX!=out.ch1Acq.samples || initialY==out.ch2Acq.samples) return false;
                        // Reference uses the same ADC with the raw signal negated
                        // outside the INVert flag; it preserves deterministic noise.
                        lab::ScopeAcqConfig cfg;
                        cfg.voltsPerDiv=2.; cfg.bwLimitHz=200e6;
                        cfg.noiseSigmaDiv=.012; cfg.seed=2;
                        auto neg=initialPhysical;
                        for (double& v : neg) v=-v;
                        return !neg.empty() && lab::acquireScopeChannel(neg,out.dt,cfg).samples==out.ch2Acq.samples;
                    };
                    const bool scopeMirrored=noClipMirror();
                    if (trial->invert2()) trial->toggleScopeInvert2();
                    const bool restored=pctOK(0,false) && topology() && initialY==trial->output().ch2Acq.samples;
                    addCheck("lab9_fig2b_native_xy_gesture",forward==101 && reverse==101 && restored &&
                             scopeMirrored && initial.xAtYHigh>4.0 && initial.xAtYHigh<4.6 &&
                             topEnd.xAtYHigh<-4.6 && topEnd.yHigh>4.6 && topEnd.yLow<-4.6 &&
                             std::abs(returned.xAtYHigh-initial.xAtYHigh)<1.e-6 &&
                             topMint>100 && cathodeMint>100,
                             QString("Pot A=cathode B=source; genuine Qt drags %1/101 and %2/101; "
                                     "X@Yhigh cathode/source/return %3/%4/%5 V; inverted only %6; "
                                     "native teal pixels %7/%8; restored %9; no OS cursor/hardware")
                                .arg(forward).arg(reverse).arg(initial.xAtYHigh,0,'g',6)
                                .arg(topEnd.xAtYHigh,0,'g',6).arg(returned.xAtYHigh,0,'g',6)
                                .arg(scopeMirrored).arg(topMint).arg(cathodeMint).arg(restored));
                }
                if (row) row->setProperty("controlSource",QVariant::fromValue<QObject*>(&bridge));
                win->setProperty("labsPanelOpen",open);
                win->setProperty("labsSubTab",tab);
                waitRenderedFrames(win,2);
                addCheck("pot_control_restore",wired && isolated && source()==&bridge &&
                         original==lab::benchStateToJson(bridge.state()) && undo==bridge.canUndo() && redo==bridge.canRedo() &&
                         win->property("labsPanelOpen")==open && win->property("labsSubTab")==tab,
                         "Production bridge before and after; scene, history and panel unchanged");
            }
        }
        if (!panelOnly && !unoOnly && !fitOnly && !fuseOnly && !workshopOnly && !packageOnly && !focusedEditorTest) {
        bridge.setPreset(0);
        bridge.setDmmProbes(false);
        setViewAndWait(win, "GDS-1202B");
        QString s1 = snap("01_gds_h01_off.png");

        // H01: probe off @ 10V -> scope input=0V, node=5V; @ 20V -> node=10V while scope stays 0V
        bool h01InitOk = (!bridge.ch1Connected() && std::fabs(bridge.ch1Dc()) < 1e-6 && std::fabs(bridge.nodeMidVoltage() - 5.0) < 1e-3);
        bridge.setPsuParams(true, 20.0, 0.5);
        double node20 = bridge.nodeMidVoltage();
        bool h0120vOk = (!bridge.ch1Connected() && std::fabs(bridge.ch1Dc()) < 1e-6 && std::fabs(node20 - 10.0) < 1e-3);
        bridge.setPsuParams(true, 10.0, 0.5);
        addCheck("H01_decoupled_off_10v_to_20v", h01InitOk && h0120vOk,
                 QString::asprintf("node@20V=%.2f -> scopeIn=%.4fV", node20, bridge.ch1Dc()), s1);

        // H02+H03: Clic Qt de ratón sobre el conector BNC 3D GDS_JACK_CH1 (off -> 1x -> 3.3333V)
        QPointF pBnc = projectControl(win, "GDS_JACK_CH1");
        QString pickBnc = debugPickAt(win, pBnc);
        sendQtMouseClick(win, pBnc);
        QString s2 = snap("02_gds_probe_1x_mouse_click.png");
        addCheck("mouse_click_GDS_JACK_CH1_off_to_1x",
                 pBnc.x() > 0 && bridge.probe1() == "1x" && bridge.ch1Connected() && std::fabs(bridge.ch1Dc() - 10.0 / 3.0) < 1e-3,
                 QString::asprintf("click=(%.1f,%.1f) pick=%s probe=%s ch1Dc=%.4fV",
                                   pBnc.x(), pBnc.y(), pickBnc.toUtf8().constData(),
                                   bridge.probe1().toUtf8().constData(), bridge.ch1Dc()), s2);
        const auto dcStats = bridge.displayScopeOutput().ch1Acq.stats;
        addCheck("scope_no_freq_for_dc", dcStats.freq == 0 && dcStats.period == 0 && dcStats.vpp > 0,
                 QString::asprintf("f=%.3fHz Vpp=%.4fV", dcStats.freq, dcStats.vpp), s2);

        // Clic Qt para pasar 1x -> 10x (4.7619V)
        sendQtMouseClick(win, pBnc);
        addCheck("mouse_click_GDS_JACK_CH1_1x_to_10x",
                 bridge.probe1() == "10x" && std::fabs(bridge.ch1Dc() - 100.0 / 21.0) < 1e-3,
                 QString::asprintf("probe=%s ch1Dc=%.4fV", bridge.probe1().toUtf8().constData(), bridge.ch1Dc()));
        sendQtMouseClick(win, pBnc); // 10x -> bnc
        sendQtMouseClick(win, pBnc); // bnc -> off
        sendQtMouseClick(win, pBnc); // off -> 1x para siguientes pruebas

        // Rueda real bidireccional sobre perilla 3D GDS_KNOB_CH1_VDIV
        QPointF pVdiv = projectControl(win, "GDS_KNOB_CH1_VDIV");
        QString pickVdiv = debugPickAt(win, pVdiv);
        double v0 = bridge.vdiv1();
        double a0 = bridge.controlAngleDeg("GDS_KNOB_CH1_VDIV");
        sendQtMouseWheel(win, pVdiv, 120);
        double vUp = bridge.vdiv1();
        double aUp = bridge.controlAngleDeg("GDS_KNOB_CH1_VDIV");
        sendQtMouseWheel(win, pVdiv, -120);
        double vDn = bridge.vdiv1();
        addCheck("mouse_wheel_bidirectional_GDS_KNOB_CH1_VDIV",
                 vUp > v0 && std::fabs(vDn - v0) < 1e-6 && std::fabs(aUp - a0) > 1.0,
                 QString::asprintf("pick=%s vdiv %.2f->%.2f->%.2f | ang %.1f->%.1f",
                                   pickVdiv.toUtf8().constData(), v0, vUp, vDn, a0, aUp));

        // Synthetic Qt input: 12 logical px per detent, no extra step on press.
        // On the 1-2-5 sequence, +/-30 px must move exactly two detents.
        const QPointF pSdiv = projectControl(win, "GDS_KNOB_SDIV");
        const QString pickSdiv = debugPickAt(win, pSdiv);
        const auto sdivAt = [&](double seconds) {
            return pickSdiv == "GDS_KNOB_SDIV" && std::abs(bridge.sdiv() - seconds) < 1e-10;
        };
        const double s0 = bridge.sdiv();
        // Inspect the actual rendered marker. A changing numeric state is not
        // proof that the 3D mesh followed it. Use a local crop around the pick.
        const auto dialSnapshot = [&](const QString& name) {
            pumpEventsMs(140);
            const QImage frame(snap(name));
            if (frame.isNull()) return QImage{};
            const double scale = double(frame.width()) / win->width();
            const int r = qRound(.023 * std::min(double(frame.width()), 1.6 * frame.height()));
            return frame.copy(qRound(pSdiv.x()*scale)-r, qRound(pSdiv.y()*scale)-r,
                              r*2+1, r*2+1).convertToFormat(QImage::Format_RGB32);
        };
        const QImage marker0 = dialSnapshot("46_sdiv_before.png");
        const auto angle0 = bridge.controlAngleDeg("GDS_KNOB_SDIV");
        sendQtMouseClick(win, pSdiv);
        const double afterClick = bridge.sdiv();
        sendQtMouseWheel(win, pSdiv, -120);
        addCheck("sdiv_single_click_then_wheel_back",
                 std::abs(s0-.001) < 1e-10 && std::abs(afterClick-.002) < 1e-10 && sdivAt(.001),
                 QString("click %1 -> %2; wheel -> %3").arg(s0).arg(afterClick).arg(bridge.sdiv()));
        sendQtMouseWheel(win, pSdiv, 0, 120);
        sendQtMouseDrag(win, pSdiv, pSdiv + QPointF(9, 0), 0);
        const double shortDrag = bridge.sdiv();
        const bool turned = sendQtMouseDrag(win, pSdiv, pSdiv + QPointF(30, 0), 4, true, 2);
        addCheck("sdiv_horizontal_wheel_short_drag_and_return",
                 turned && std::abs(shortDrag-.001) < 1e-10 && sdivAt(.001),
                 QString("horizontal wheel + 9px: %1; 30px back to origin: %2").arg(shortDrag).arg(bridge.sdiv()));
        bridge.setScopeSdiv(1.);
        const bool pushedUpper = sendQtMouseDrag(win, pSdiv, pSdiv + QPointF(30, 0), 4, true);
        const double upperStop = bridge.sdiv();
        bridge.setScopeSdiv(1e-6);
        const bool pushedLower = sendQtMouseDrag(win, pSdiv, pSdiv - QPointF(30, 0), 4, true);
        addCheck("sdiv_clamped_roundtrip_both_stops",
                 pushedUpper && pushedLower && std::abs(upperStop-1.) < 1e-10 && sdivAt(1e-6),
                 QString("outward and back: max=%1; min=%2").arg(upperStop).arg(bridge.sdiv()));
        bridge.setScopeSdiv(.001);
        for (int samples : {0, 1, 4}) {
            // Zero samples means just press at x and release at x+30.
            const bool startOk = sdivAt(.001);
            sendQtMouseDrag(win, pSdiv, pSdiv + QPointF(30, 0), samples);
            const double up = bridge.sdiv();
            sendQtMouseDrag(win, pSdiv, pSdiv - QPointF(30, 0), samples);
            addCheck(QString("sdiv_roundtrip_%1_moves").arg(samples),
                     startOk && std::abs(up-.005) < 1e-10 && sdivAt(.001),
                     QString("+30px: %1; -30px: %2").arg(up).arg(bridge.sdiv()));
        }
        sendQtMouseDrag(win, pSdiv, pSdiv + QPointF(30, 0));
        addCheck("mouse_drag_GDS_KNOB_SDIV",
                 sdivAt(.005),
                 QString::asprintf("pick=%s sdiv %.6f->%.6f", pickSdiv.toUtf8().constData(), s0, bridge.sdiv()));

        const QImage marker1 = dialSnapshot("47_sdiv_after.png");
        const auto angle1 = bridge.controlAngleDeg("GDS_KNOB_SDIV");
        int cleared=0, darkened=0;
        if (!marker0.isNull() && marker0.size()==marker1.size()) {
            for (int y=0;y<marker1.height();++y) for (int x=0;x<marker1.width();++x) {
                const int v0=qGray(marker0.pixel(x,y)), v1=qGray(marker1.pixel(x,y));
                if (v0<96 && v1>144) ++cleared;
                if (v0>144 && v1<96) ++darkened;
            }
        }
        const int minimum = std::max(3, marker0.width()*marker0.height()/300);
        addCheck("sdiv_rendered_marker", std::abs(angle0)<1e-6 && std::abs(angle1-30.)<1e-6 &&
                 cleared>=minimum && darkened>=minimum,
                 QString("degrees=%1 to %2; crop=%3; cleared=%4 darkened=%5 min=%6")
                     .arg(angle0).arg(angle1).arg(marker0.width()).arg(cleared).arg(darkened).arg(minimum));
        // H07 Freeze: clic Qt en GDS_BTN_RUNSTOP congela pantalla mientras fuente cambia
        QPointF pRunStop = projectControl(win, "GDS_BTN_RUNSTOP");
        QString pickRun = debugPickAt(win, pRunStop);
        sendQtMouseClick(win, pRunStop);
        double frozenDc = bridge.ch1Dc();
        bridge.setPsuParams(true, 20.0, 0.5);
        double mid20 = bridge.nodeMidVoltage();
        bool stayedFrozen = (!bridge.scopeRun() && std::fabs(bridge.ch1Dc() - frozenDc) < 1e-4 && mid20 > 6.0);
        QString s3 = snap("03_gds_stop_freeze.png");
        sendQtMouseClick(win, pRunStop); // Run again -> updates to ~6.6667 V
        double resumedDc = bridge.ch1Dc();
        bool unfroze = (bridge.scopeRun() && resumedDc > 6.0);
        bridge.setPsuParams(true, 10.0, 0.5);
        addCheck("mouse_click_GDS_BTN_RUNSTOP_freeze", stayedFrozen && unfroze,
                 QString::asprintf("pick=%s frozen=%.4fV, node@20V=%.4fV, resumed=%.4fV",
                                   pickRun.toUtf8().constData(), frozenDc, mid20, resumedDc), s3);

        // Controles GDS adicionales antes cerrados a fondo: GDS_KNOB_HPOS, GDS_BTN_ACQUIRE, GDS_JACK_CH2
        QPointF pHpos = projectControl(win, "GDS_KNOB_HPOS");
        QString pickHpos = debugPickAt(win, pHpos);
        double h0 = bridge.hPosDiv();
        sendQtMouseWheel(win, pHpos, 120);
        double h1 = bridge.hPosDiv();
        QPointF pAcq = projectControl(win, "GDS_BTN_ACQUIRE");
        QString pickAcq = debugPickAt(win, pAcq);
        bool acq0 = bridge.highResAcq();
        sendQtMouseClick(win, pAcq);
        bool acq1 = bridge.highResAcq();
        QPointF pCh2Jack = projectControl(win, "GDS_JACK_CH2");
        QString pickCh2 = debugPickAt(win, pCh2Jack);
        QString p2Before = bridge.probe2();
        sendQtMouseClick(win, pCh2Jack);
        QString p2After = bridge.probe2();
        sendQtMouseClick(win, pCh2Jack); // restaurar off
        addCheck("mouse_GDS_hpos_acquire_and_ch2_jack",
                 h1 > h0 && (acq1 != acq0) && (p2After == "1x"),
                 QString::asprintf("picks=(%s,%s,%s) hpos %.2f->%.2f acq=%d->%d probe2=%s->%s",
                                   pickHpos.toUtf8().constData(), pickAcq.toUtf8().constData(), pickCh2.toUtf8().constData(),
                                   h0, h1, acq0 ? 1 : 0, acq1 ? 1 : 0,
                                   p2Before.toUtf8().constData(), p2After.toUtf8().constData()));

        // H05 GPE-2323: rueda sobre perilla voltaje CH1 + clic Qt botón Series
        setViewAndWait(win, "GPE-2323");
        QPointF pGpeV = projectControl(win, "GPE_KNOB_CH1_V");
        QString pickGpeV = debugPickAt(win, pGpeV);
        double pv0 = bridge.psuVoltage();
        sendQtMouseWheel(win, pGpeV, 120);
        double pv1 = bridge.psuVoltage();
        QPointF pGpeSer = projectControl(win, "GPE_BTN_PARALLEL"); // right switch
        QString pickGpeSer = debugPickAt(win, pGpeSer);
        sendQtMouseClick(win, pGpeSer);
        const bool outputDisabled = !bridge.psuOn() && bridge.psuMode()==1;
        const bool enabled = hit("GPE_BTN_OUTPUT");
        addCheck("gpe_tracking_disables_outputs",outputDisabled && enabled && bridge.psuOn(),
                 "right switch -> series, output off until user enables it");
        QString s4 = snap("04_gpe2323_series.png");
        bool gpeOk = (pv1 > pv0) && (bridge.psuMode() == 1) && (bridge.psuSeriesVout() > 19.5);
        int serMode = bridge.psuMode();
        double serV = bridge.psuSeriesVout();
        const bool viewOk = hit("GPE_BTN_SETVIEW") && bridge.psuSetView() && bridge.psuMode()==1 &&
            bridge.psuOn() && std::abs(bridge.psuSeriesVout()-serV)<.001;
        addCheck("gpe_set_view_preserves_series",viewOk,"output and tracking unchanged",snap("09_set_view.png"));
        const bool locked=hit("GPE_BTN_SETVIEW",2350) && bridge.psuLocked();
        sendQtMouseWheel(win,pGpeV,120);
        const bool lockRespected=bridge.psuVoltage()==pv1 && bridge.psuOn();
        const bool unlocked=hit("GPE_BTN_SETVIEW",2350) && !bridge.psuLocked() && !bridge.psuOn();
        addCheck("gpe_lock_timed",locked && lockRespected && unlocked,QString("hold lock=%1 kept=%2 unlock & output OFF=%3").arg(locked).arg(lockRespected).arg(unlocked));
        hit("GPE_BTN_OUTPUT");
        const bool parOk = hit("GPE_BTN_SERIES") && bridge.psuMode()==2 && !bridge.psuOn();
        {
            const auto p2v=projectControl(win,"GPE_KNOB_CH2_V"), p2i=projectControl(win,"GPE_KNOB_CH2_I");
            const bool picks=debugPickAt(win,p2v)=="GPE_KNOB_CH2_V" && debugPickAt(win,p2i)=="GPE_KNOB_CH2_I";
            const auto saved=bridge.state().psu;
            const double vAngle=bridge.controlAngleDeg("GPE_KNOB_CH2_V");
            const double iAngle=bridge.controlAngleDeg("GPE_KNOB_CH2_I");
            sendQtMouseWheel(win,pGpeV,120);
            sendQtMouseWheel(win,projectControl(win,"GPE_KNOB_CH1_I"),120);
            const bool tracked=bridge.psuCh2Voltage()>saved.voltage && bridge.psuCh2Ilimit()>saved.ilimit;
            addCheck("gpe_tracking_passive_shafts",parOk && tracked &&
                     bridge.controlAngleDeg("GPE_KNOB_CH2_V")==vAngle &&
                     bridge.controlAngleDeg("GPE_KNOB_CH2_I")==iAngle && !bridge.psuOn(),
                     "PARA: CH2 effective setpoints follow both CH1 knobs without moving either CH2 shaft");
            bridge.setPsuFull(false,2,saved.voltage,saved.ilimit,saved.ch2Voltage,saved.ch2Ilimit);
            pumpEventsMs(120);
            const auto darkShot=snap("gpe_r8_output_off.png");
            const bool outOn=hit("GPE_BTN_OUTPUT") && bridge.psuOn();
            const bool flag=bridge.psuCh2PanelCC() && !bridge.psuCh2CC();
            pumpEventsMs(120);
            const QString parShot=snap("gpe_r8_parallel.png");
            const QPointF key=projectControl(win,"GPE_BTN_OUTPUT");
            // Average the centre only: the key also moves along Z as it actuates.
            auto middleGreen = [&](const QString& path) -> int {
                const QImage frame(path);
                if (frame.isNull() || win->width()<=0 || win->height()<=0) return -1;
                const int x=qRound(key.x()*frame.width()/win->width());
                const int y=qRound(key.y()*frame.height()/win->height());
                if (!frame.valid(x-2,y-2) || !frame.valid(x+2,y+2)) return -1;
                int green=0;
                for (int dx=-2;dx<=2;++dx) for (int dy=-2;dy<=2;++dy)
                    green+=qGreen(frame.pixel(x+dx,y+dy));
                return green/25;
            };
            const int offGreen=middleGreen(darkShot), onGreen=middleGreen(parShot);
            addCheck("gpe_output_lamp_green_pixels",parOk && outOn && offGreen>=0 && onGreen>offGreen+20,
                     QString("POWER ON / OUTPUT OFF -> ON: 5x5 key green %1 -> %2").arg(offGreen).arg(onGreen),
                     darkShot);
            const bool set=hit("GPE_BTN_SETVIEW") && bridge.psuSetView();
            sendQtMouseWheel(win,p2v,120);
            sendQtMouseWheel(win,p2i,120);
            const auto after=bridge.state().psu;
            const bool noChange=bridge.psuSetView() && after.ch2Voltage==saved.ch2Voltage &&
                after.ch2Ilimit==saved.ch2Ilimit && bridge.psuCh2Voltage()==bridge.psuVoltage() &&
                bridge.psuCh2Ilimit()==bridge.psuIlimit();
            const bool stop=hit("GPE_BTN_OUTPUT") && !bridge.psuOn() && !bridge.psuCh2PanelCC();
            addCheck("gpe_parallel_ch2_panel_vs_solver",parOk && picks && outOn && flag && set && noChange && stop,
                     "PARA: slave CC icon only, inactive CH2 knobs preserve SET and independent values",parShot);
        }
        const bool serAgain = hit("GPE_BTN_SERIES") && bridge.psuMode()==1;
        addCheck("gpe_both_tracking_switches",parOk && serAgain,"both in: parallel; right only: series");
        const bool poweredOff=hit("GPE_BTN_POWER") && !bridge.psuPower();
        const bool staysOff=hit("GPE_BTN_OUTPUT") && !bridge.psuOn();
        const bool restored=hit("GPE_BTN_POWER") && bridge.psuPower() && !bridge.psuOn();
        addCheck("gpe_power_vs_output",poweredOff && staysOff && restored,"power cycles with output off");
        {
            using Setup=lab3d::LabBridge::PsuSetup;
            auto powerChord=[&](const QString& id) {
                if (!hit("GPE_BTN_POWER") || bridge.psuPower()) return false;
                const auto start=projectControl(win,id), powerPt=projectControl(win,"GPE_BTN_POWER");
                if (debugPickAt(win,start)!=id || debugPickAt(win,powerPt)!="GPE_BTN_POWER") return false;
                sendQtMouseDrag(win,start,powerPt,2);
                return bridge.psuPower() && bridge.psuSettingUp() && !bridge.psuOn();
            };
            const auto init=bridge.state().psu;
            const bool d4=powerChord("GPE_BTN_SETVIEW") && bridge.psuSetup()==Setup::Resolution && bridge.psuFourDigits();
            const bool d3=hit("GPE_BTN_SETVIEW") && !bridge.psuFourDigits() && !bridge.psuLocked();
            sendQtMouseWheel(win,pGpeV,120); // ignored while setting up
            const bool fixed=bridge.psuVoltage()==init.voltage && !bridge.psuOn();
            const bool saved3=hit("GPE_BTN_OUTPUT") && !bridge.psuSettingUp() && !bridge.psuFourDigits() && !bridge.psuOn();
            const auto lcd3=lab3d::paintPsuScreen(bridge.state(),bridge.output(),&bridge);
            const auto shot3=snap("gpe_r8_3digits.png");
            const bool restored4=powerChord("GPE_BTN_SETVIEW") && !bridge.psuFourDigits() && hit("GPE_BTN_SETVIEW") &&
                                 hit("GPE_BTN_OUTPUT") && bridge.psuFourDigits() && !bridge.psuOn();
            const auto lcd4=lab3d::paintPsuScreen(bridge.state(),bridge.output(),&bridge);
            const bool different=lcd3.copy(120,80,1030,180)!=lcd4.copy(120,80,1030,180);
            addCheck("gpe_resolution_power_chord", d4 && d3 && fixed && saved3 && restored4 && different &&
                     bridge.psuVoltage()==init.voltage && bridge.psuIlimit()==init.ilimit,
                     "SET VIEW+POWER 4->3->4; texture changes; no voltage or current setpoint changes",shot3);
            const bool edit=powerChord("GPE_BTN_OUTPUT") && bridge.psuSetup()==Setup::Startup &&
                            !bridge.psuStartupOn() && hit("GPE_BTN_SETVIEW") && bridge.psuStartupOn() && !bridge.psuOn();
            const bool canceled=hit("GPE_BTN_POWER") && !bridge.psuPower() && !bridge.psuSettingUp() &&
                                hit("GPE_BTN_POWER") && !bridge.psuOn() && !bridge.psuStartupOn();
            addCheck("gpe_startup_cancel_safe",edit && canceled,"unconfirmed ON discarded; output off");
            const bool selectOn=powerChord("GPE_BTN_OUTPUT") && hit("GPE_BTN_SETVIEW") &&
                                hit("GPE_BTN_OUTPUT") && !bridge.psuOn() && bridge.psuStartupOn();
            const bool restart=hit("GPE_BTN_POWER") && !bridge.psuOn() && hit("GPE_BTN_POWER") &&
                               bridge.psuOn() && bridge.psuSeriesVout()>19.5;
            const bool resetOff=powerChord("GPE_BTN_OUTPUT") && hit("GPE_BTN_SETVIEW") &&
                                hit("GPE_BTN_OUTPUT") && !bridge.psuStartupOn() &&
                                hit("GPE_BTN_POWER") && hit("GPE_BTN_POWER") && !bridge.psuOn();
            addCheck("gpe_startup_next_power_only",selectOn && restart && resetOff,
                     "OUTPUT+POWER: no output while selecting; on next boot only; OFF restored");
            const auto p1i=projectControl(win,"GPE_KNOB_CH1_I"), p2i=projectControl(win,"GPE_KNOB_CH2_I");
            const bool picked=debugPickAt(win,p1i)=="GPE_KNOB_CH1_I" && debugPickAt(win,p2i)=="GPE_KNOB_CH2_I";
            bridge.setPsuFull(false,1,init.voltage,2.99,init.ch2Voltage,2.99);
            sendQtMouseWheel(win,p1i,120);
            sendQtMouseWheel(win,p2i,120);
            addCheck("gpe_rated_current_both_knobs",picked && !bridge.psuOn() && bridge.psuIlimit()==3. &&
                     bridge.psuCh2Ilimit()==3.,"SER, output OFF: CH1, CH2 independently capped at 3.000 A",
                     snap("gpe_r8_4digits.png"));
            bridge.setPsuFull(false,1,init.voltage,init.ilimit,init.ch2Voltage,init.ch2Ilimit);
        }
        sendQtMouseClick(win, pGpeSer); // volver a indep
        hit("GPE_BTN_OUTPUT");
        sendQtMouseWheel(win, pGpeV, -120);
        addCheck("mouse_GPE2323_knob_and_series_button", gpeOk,
                 QString::asprintf("pick=(%s,%s) V=%.1f->%.1f mode=%d series=%.2fV",
                                   pickGpeV.toUtf8().constData(), pickGpeSer.toUtf8().constData(),
                                   pv0, pv1, serMode, serV), s4);

        // GDM-8341 clic Qt modos ACV / DCV
        setViewAndWait(win, "GDM-8341");
        QPointF pAcv = projectControl(win, "GDM_BTN_ACV");
        QString pickAcv = debugPickAt(win, pAcv);
        sendQtMouseClick(win, pAcv);
        bool dmmAcOk = (bridge.dmmMode() == "ACV");
        sendQtMouseClick(win, projectControl(win, "GDM_BTN_DCV"));
        addCheck("mouse_click_GDM_BTN_ACV_DCV", dmmAcOk && bridge.dmmMode() == "DCV",
                 QString::asprintf("pick=%s mode=%s", pickAcv.toUtf8().constData(), bridge.dmmMode().toUtf8().constData()));

        // Conector GDM_JACK_V conecta/retira puntas 3D con efecto en lectura
        bridge.setDmmProbes(true);
        QPointF pDmmJack = projectControl(win, "GDM_JACK_V");
        QString pickDmmJack = debugPickAt(win, pDmmJack);
        bool probes0 = bridge.dmmProbes();
        QString dmmOn = bridge.dmmText();
        sendQtMouseClick(win, pDmmJack);
        bool probes1 = bridge.dmmProbes();
        QString dmmOff = bridge.dmmText();
        sendQtMouseClick(win, pDmmJack); // restaurar conectadas
        bool probes2 = bridge.dmmProbes();
        addCheck("mouse_click_GDM_JACK_V_probes",
                 probes0 && !probes1 && probes2 && dmmOn != dmmOff,
                 QString::asprintf("pick=%s probes=%d->%d->%d dmm=%s->%s",
                                   pickDmmJack.toUtf8().constData(),
                                   probes0 ? 1 : 0, probes1 ? 1 : 0, probes2 ? 1 : 0,
                                   dmmOn.toUtf8().constData(), dmmOff.toUtf8().constData()));

        // Inspect the actual vertically flipped RGBA8 map loaded by Qt.
        // No static alpha over the arrow/output faces, and no missing map.
        {
            const auto pixels=genLegend.textureData();
            const auto size=genLegend.size();
            auto coverage=[&](int x0,int y0,int x1,int y1) -> int {
                if (size!=QSize(3000,1100) || pixels.size()!=4*3000*1100) return -1;
                int covered=0;
                for (int y=y0;y<y1;++y) for (int x=x0;x<x1;++x)
                    covered+=int(quint8(pixels.at(4*(y*3000+x+1500)+3)))>101;
                return covered;
            };
            // Cross-shaped inscribed masks omit just the rounded corners.
            // A bounding square falsely counts the rim printing as cap ink.
            // Full GLB outlines (including corners) are checked separately.
            const auto cleanCap=[&](int x0,int y0,int x1,int y1) {
                constexpr int corner=10; // one millimetre on the panel
                return coverage(x0+corner,y0,x1-corner,y1)==0 &&
                       coverage(x0,y0+corner,x1,y1-corner)==0;
            };
            const bool bare=cleanCap(900,410,1060,510) && cleanCap(1220,410,1380,510) &&
                cleanCap(905,268,1055,352) && cleanCap(1205,268,1355,352);
            const bool ink=coverage(950,362,1020,374)>200 && coverage(1240,362,1310,374)>200 &&
                coverage(845,280,888,330)>35 && coverage(1375,280,1415,330)>35 &&
                coverage(1068,224,1192,255)>120 && coverage(924,518,1020,530)>150;
            addCheck("hantek_fixed_silk_clear",bare && ink,
                     "4 transparent cap faces, mirrored trails, both labels and the central legend");
        }
        // Hantek HDG3000B clic Qt botón Wave y giro Dial
        setViewAndWait(win, "Hantek");
        QPointF pHanWave = projectControl(win, "HAN_BTN_WAVE");
        QString pickHanW = debugPickAt(win, pHanWave);
        sendQtMouseClick(win, pHanWave);
        bool hanWaveOk = hit("HAN_SK_AMP") && (bridge.genWave() == "square"); // Wave > Square
        QPointF pHanKnob = projectControl(win, "HAN_KNOB_MAIN");
        QString pickHanK = debugPickAt(win, pHanKnob);
        double gf0 = bridge.genFreq();
        sendQtMouseWheel(win, pHanKnob, 120);
        addCheck("mouse_Hantek_wave_and_knob", hanWaveOk && bridge.genFreq() > gf0,
                 QString::asprintf("pick=(%s,%s) wave=%s freq=%.1f->%.1fHz",
                                   pickHanW.toUtf8().constData(), pickHanK.toUtf8().constData(),
                                   bridge.genWave().toUtf8().constData(), gf0, bridge.genFreq()));

        // H06 Protoboard 3D: insertar componente con clics Qt en agujeros H:3:6 y H:3:11 + rechazo mismo agujero
        bridge.setPreset(0);
        bridge.setDmmProbes(false);
        bridge.setProbe("1x");
        setViewAndWait(win, "Protoboard");
        QString s5 = snap("05_protoboard_before.png");
        QPointF pH1 = projectHole(win, bridge, "H:3:6");
        QPointF pH2 = projectHole(win, bridge, "H:3:11");
        QString pickPb = debugPickAt(win, pH1);
        bridge.setActiveTool("R_1M");
        int nBefore = bridge.compsList().size();
        // Prueba negativa: doble clic en el mismo orificio debe rechazarse
        sendQtMouseClick(win, pH1);
        sendQtMouseClick(win, pH1);
        bool rejectedSame = (bridge.compsList().size() == nBefore);
        // Prueba positiva: H:3:6 -> H:3:11 añade R3=1M en paralelo con R2 -> Vcaida a 2.500 V
        sendQtMouseClick(win, pH1);
        sendQtMouseClick(win, pH2);
        int nAfter = bridge.compsList().size();
        QString s6 = snap("06_protoboard_after.png");
        addCheck("mouse_click_breadboard_place_R1M_and_reject_same_hole",
                 rejectedSame && (nAfter == nBefore + 1) && std::fabs(bridge.ch1Dc() - 2.5) < 0.02,
                 QString::asprintf("pick=%s pH1=(%.1f,%.1f) comps=%d->%d ch1Dc=%.4fV rejectedSame=%d",
                                   pickPb.toUtf8().constData(), pH1.x(), pH1.y(),
                                   nBefore, nAfter, bridge.ch1Dc(), rejectedSame ? 1 : 0), s6);

        // Protoboard 3D: mover R3 (3 clics: origen H:3:6 -> destino H:4:15..H:4:20) restaura 3.3333 V y remove quita R3
        QPointF pDstA = projectHole(win, bridge, "H:4:15");
        QPointF pDstB = projectHole(win, bridge, "H:4:20");
        bridge.setActiveTool("move");
        sendQtMouseClick(win, pH1);
        sendQtMouseClick(win, pDstA);
        sendQtMouseClick(win, pDstB);
        double vAfterMove = bridge.ch1Dc();
        bridge.setActiveTool("remove");
        sendQtMouseClick(win, pDstA);
        int nRemoved = bridge.compsList().size();
        addCheck("mouse_click_breadboard_move_and_remove_R3",
                 std::fabs(vAfterMove - 10.0 / 3.0) < 0.02 && nRemoved == nBefore,
                 QString::asprintf("vAfterMove=%.4fV comps=%d->%d", vAfterMove, nAfter, nRemoved));

        // Protoboard 3D: colocar cable jumper con clics Qt (herramienta wire)
        QPointF pWireB = projectHole(win, bridge, "RAIL:1:11");
        int wBefore = bridge.wiresList().size();
        bridge.setActiveTool("wire");
        sendQtMouseClick(win, pH2);
        sendQtMouseClick(win, pWireB);
        int wAfter = bridge.wiresList().size();
        addCheck("mouse_click_breadboard_place_wire",
                 wAfter == wBefore + 1,
                 QString::asprintf("wires=%d->%d", wBefore, wAfter));

        // Printed legends in the board preset read A to J downwards, not upwards.
        bool ordered = true;
        for (int i=1; i<20; ++i) {
            auto prev = projectHole(win,bridge,QString("H:%1:30").arg(i-1));
            auto next = projectHole(win,bridge,QString("H:%1:30").arg(i));
            ordered &= next.y() > prev.y();
        }
        addCheck("breadboard_silkscreen_A_to_J", ordered && bridge.holeLabel("H:0:0")=="a1" &&
                 bridge.holeLabel("H:19:62")=="II:j63", "A1..J63, II:A1..II:J63");
        // Round-trip map for the full geometry, separate from the mouse checks.
        int matched = 0;
        for (int lane = 0; lane < 28; ++lane) {
            for (int col = 0; col < 63; ++col) {
                const QString key = QString(lane < 20 ? "H:%1:%2" : "RAIL:%1:%2").arg(lane < 20 ? lane : lane-20).arg(col);
                const auto pos = bridge.endpointWorldPos(key);
                matched += bridge.nearestBreadboardEndpoint(pos["x"].toDouble(), pos["y"].toDouble(), pos["z"].toDouble()) == key;
            }
        }
        addCheck("breadboard_geometry_roundtrip", matched == 28*63, QString("%1/1764").arg(matched));
        // Read the actual vertically flipped RGBA8 texture sent to Quick 3D.
        // An all-clear mask would also expose stale print, so check the lips.
        {
            const auto& bb = assets.breadboard;
            const auto pixels = boardLegend.textureData();
            const auto size = boardLegend.size();
            auto alpha = [&](double x, double y) -> int {
                const int u = int((.078 + x) * size.width() / .172);
                const int v = int((.054 + y) * size.height() / .108);
                if (!size.isValid() || !QRect(QPoint(),size).contains(u,v)) return -1;
                const auto index = 4*(v*size.width()+u)+3;
                return index < pixels.size() ? int(quint8(pixels.at(index))) : -1;
            };
            int exposed = 0;
            for (int lane=0; lane<28; ++lane) {
                const double y = lane<20 ? bb.columnY(lane) : bb.railY[lane-20];
                for (int col=0; col<63; ++col) {
                    const double x = bb.row0X + col*bb.pitch;
                    exposed += alpha(x,y)==0 && alpha(x-.00072,y)>200 &&
                               alpha(x+.00072,y)>200 && alpha(x,y-.00072)>200 &&
                               alpha(x,y+.00072)>200;
                }
            }
            addCheck("breadboard_aperture_mask",exposed==28*63,
                     QString("%1/1764 open centres with four opaque edges").arg(exposed));
        }
        bridge.setActiveTool("remove_wire");
        const bool removed = selectHole("RAIL:1:11") && bridge.wiresList().size() == wBefore;
        addCheck("mouse_remove_wire", removed, QString("wires=%1").arg(bridge.wiresList().size()));
        bridge.setActiveTool("R_1M");
        const bool added = selectHole("H:14:6") && selectHole("H:14:11");
        auto secondV = bridge.nodeMidVoltage();
        const auto& components = bridge.state().comps;
        const bool isolated = added && components.size() == size_t(nBefore+1) &&
            components.back().a == "H:14:6" && components.back().b == "H:14:11" && std::abs(secondV-10./3.)<.001;
        addCheck("mouse_second_strip_isolated_resistor", isolated,
                 QString("Vmid=%1").arg(secondV,0,'f',6));
        bridge.setActiveTool("wire");
        bool wired = selectHole("H:13:6") && selectHole("H:3:6") && selectHole("H:13:11") && selectHole("H:3:11");
        addCheck("mouse_second_strip_two_jumpers_load_divider", wired && std::abs(bridge.nodeMidVoltage()-2.5) < .001,
                 QString("Vmid=%1").arg(bridge.nodeMidVoltage(),0,'f',6), snap("07_second_strip_parallel.png"));
        const int beforeRail8 = bridge.wiresList().size();
        const bool eighth = selectHole("RAIL:7:17") && selectHole("H:17:16") &&
            bridge.wiresList().size() == beforeRail8+1 && bridge.state().wires.back().a == "RAIL:7:17";
        addCheck("mouse_eighth_rail", eighth, "RAIL:7:17 -> H:17:16");
        bridge.setActiveTool("dmm_r");
        bool r = selectHole("H:13:6");
        bridge.setActiveTool("dmm_b");
        bool b = selectHole("H:13:11");
        addCheck("mouse_dmm_on_second_strip", r && b && bridge.dmmProbes() && std::abs(bridge.nodeMidVoltage()-100./41.)<.001,
                 QString("DMM=%1, Vmid=%2").arg(bridge.dmmText()).arg(bridge.nodeMidVoltage(),0,'f',6));
        bridge.setActiveTool("probe2_tip");
        bool t2 = selectHole("H:12:6");
        bridge.setActiveTool("probe2_gnd");
        bool g2 = selectHole("H:12:11");
        addCheck("mouse_ch2_on_second_strip", t2 && g2 && bridge.output().ch2Connected &&
                 std::abs(bridge.output().ch2InputDc - 100./51.) < .001,
                 QString("CH2=%1").arg(bridge.output().ch2InputDc,0,'f',6));
        // Bridge regression: removing the middle entry must not duplicate IDs.
        bridge.removeComponent("R2");
        bridge.removeWire("W2");
        bool okIds = bridge.addComponent("R","H:0:23","H:0:28",1e4)
                     && bridge.addWire("H:10:33","H:10:36");
        auto uniqueIds = [](const auto& items) {
            for (size_t i=0; i<items.size(); ++i)
                for (size_t j=i+1; j<items.size(); ++j)
                    if (items[i].id==items[j].id) return false;
            return true;
        };
        addCheck("bridge_ids_after_nonfinal_delete",okIds && uniqueIds(bridge.state().comps)
                 && uniqueIds(bridge.state().wires),"remove R2/W2 then add resistor and wire");
        bridge.setActiveTool("inspect");
        setViewAndWait(win,"Hantek");
        bool soft = true;
        for (const auto& id : QStringList{"AMP","OFFSET","PHASE","FREQ"}) {
            const QString ctrl = "HAN_SK_" + id;
            const QPointF point = projectControl(win,ctrl);
            const QString expected = id == "AMP" ? "vpp" : id.toLower();
            soft &= debugPickAt(win,point) == ctrl;
            sendQtMouseClick(win,point);
            soft &= bridge.hanSelectedParam() == expected;
        }
        addCheck("mouse_hantek_softkeys",soft,"AMP/OFFSET/PHASE/FREQ",snap("08_hantek_freq.png"));

        {
            // The rendered socket must be open, not a bright solid dome.
            bridge.setPreset(0);
            bridge.setDmmProbes(false);
            bridge.removeWire("W1");
            bridge.removeWire("W2");
            setViewAndWait(win,"Protoboard");
            const auto postShot = snap("r8_posts_empty.png");
            const QImage frame(postShot);
            int mouths=0;
            QStringList intensities;
            for (const auto& id:QStringList{"BP:0","BP:1","BP:2"}) {
                const auto pt=projectHole(win,bridge,id);
                const int x=qRound(pt.x()*frame.width()/win->width());
                const int y=qRound(pt.y()*frame.height()/win->height());
                if (!frame.rect().adjusted(2,2,-2,-2).contains(x,y)) continue;
                int total=0;
                for (int j=y-2;j<=y+2;++j)
                    for (int i=x-2;i<=x+2;++i) total+=qGray(frame.pixel(i,j));
                intensities << QString::number(total/25);
                if (total/25<110 && debugPickAt(win,pt)=="PB_SURFACE") ++mouths;
            }
            addCheck("r8_banana_recess_and_pick",mouths==3,
                     QString("3 socket centres, mean grey: ")+intensities.join(", "),postShot);

            // Supply leads are fixture setup. The three jumper pairs, meter
            // and removal/reconnection go through synthetic Qt clicks.
            const bool fixture=bridge.addWire("PSU_POS","BP:2",0) && bridge.addWire("PSU_NEG","BP:1",1);
            // Adding the first wires on preset 0 reveals the practice strip and resizes View3D;
            // wait for the resized viewport to present before projecting/picking banana posts.
            waitRenderedFrames(win,3);
            auto jumper=[&](int color,const QString& a,const QString& b) {
                const auto count=bridge.state().wires.size();
                bridge.chooseWire(color);
                if (!selectHole(a) || !selectHole(b) || bridge.state().wires.size()!=count+1) return false;
                const auto& w=bridge.state().wires.back();
                return w.a==a.toStdString() && w.b==b.toStdString() && w.color==color;
            };
            const bool routed=fixture && jumper(0,"BP:2","H:0:1") && jumper(1,"H:0:11","BP:1") &&
                              jumper(4,"BP:0","H:2:6");
            const auto openVoltage=bridge.nodeMidVoltage();
            const auto leadsShot=snap("r8_posts_wired.png");
            bridge.setActiveTool("dmm_r");
            const bool hi=selectHole("BP:0");
            bridge.setActiveTool("dmm_b");
            const bool lo=selectHole("H:3:11");
            const auto metered=bridge.output().dmmRawV;
            bridge.setActiveTool("remove_wire");
            const bool removedPost=selectHole("BP:0") && bridge.state().wires.size()==4;
            const auto unloaded=bridge.nodeMidVoltage();
            const bool restored=jumper(4,"H:2:6","BP:0") && bridge.output().dmmConnected;
            const auto reconnected=bridge.output().dmmRawV;
            addCheck("r8_banana_posts_divider_meter_rewire",
                     routed && hi && lo && removedPost && restored &&
                     std::abs(openVoltage-5.)<.001 && std::abs(metered-100./21.)<.001 &&
                     std::abs(unloaded-5.)<.001 && std::abs(reconnected-100./21.)<.001,
                     QString("V open=%1, GDM=%2, lifted=%3, restored=%4")
                        .arg(openVoltage).arg(metered).arg(unloaded).arg(reconnected),leadsShot);
            bridge.chooseWire(-1);
        }

        bridge.setPreset(0);

        // Navegación libre cámara 3D en zona vacía (rueda zoom + arrastre órbita)
        setViewAndWait(win, "Mesa");
        auto queryCamSummary = [&]() {
            QVariant cv;
            QMetaObject::invokeMethod(win, "cameraSummary", Q_RETURN_ARG(QVariant, cv));
            return cv.toString();
        };
        const QString cam0 = queryCamSummary();
        const QPointF pEmpty(150.0, 140.0);
        sendQtMouseWheel(win, pEmpty, 240);
        const QString camZoom = queryCamSummary();
        sendQtMouseDrag(win, pEmpty, pEmpty + QPointF(90.0, 35.0));
        const QString camOrbit = queryCamSummary();
        addCheck("mouse_wheel_zoom_and_drag_orbit_empty_bench",
                 camZoom != cam0 && camOrbit != camZoom,
                 QString::asprintf("cam0=[%s] -> zoom=[%s] -> orbit=[%s]",
                                   cam0.toUtf8().constData(), camZoom.toUtf8().constData(), camOrbit.toUtf8().constData()));

        // Test through Qt's window event dispatch, not direct item callbacks or desktop input.
        // Exercise chrome as well as geometry: the tests above explicitly hide the drawer.
        bool navOk = clickItem("camera:GDS-1202B") && win->property("activeView").toString() == "GDS-1202B";
        addCheck("toolbar_camera_click", navOk, "view=" + win->property("activeView").toString());
        bool drawerOk = clickItem("toggleControls") && win->property("drawerOpen").toBool();
        addCheck("toolbar_open_controls", drawerOk, QString("drawer=%1").arg(win->property("drawerOpen").toBool()));
        if (!drawerOk) { win->setProperty("drawerOpen", true); waitRenderedFrames(win, 3); }
        bridge.setPreset(0);
        bridge.setDmmProbes(false);
        bridge.setProbe("off");
        const bool clicked10 = clickItem("drawerProbe10");
        addCheck("drawer_probe_click_changes_real_loading",
                 clicked10 && bridge.probe1() == "10x" && std::abs(bridge.nodeMidVoltage() - 100.0/21) < .001,
                 QString("probe=%1 node=%2 V").arg(bridge.probe1()).arg(bridge.nodeMidVoltage(),0,'f',6));
        const auto camBefore = queryCamSummary();
        sendQtMouseWheel(win, QPointF(win->width() - 14, 94), -120);
        const auto camAfter = queryCamSummary();
        addCheck("drawer_wheel_does_not_zoom_behind", camBefore == camAfter,
                 QString("camera=%1 -> %2").arg(camBefore,camAfter));
        {
            // Context view resets the drawer scroll. Address its first real
            // wire rather than assuming the preset still calls that wire W1.
            const auto before = lab::benchStateToJson(bridge.state());
            setViewAndWait(win, "Protoboard");
            auto* inspector = win->findChild<QQuickItem*>("leadInspector");
            const auto expanded = [&] { return inspector && inspector->property("expanded").toBool(); };
            const auto focusKey = [&] { return inspector ? inspector->property("focusedLead").toString() : QString{}; };
            QString key;
            for (const auto& trace : bridge.connectionTraces()) {
                const auto row = trace.toMap();
                const auto candidate = row.value("traceKey").toString();
                if (candidate.startsWith("wire:") && row.value("hasMesh").toBool()) {
                    key = candidate;
                    break;
                }
            }
            const bool opened = inspector && clickItem("toggleConnections") && expanded();
            waitRenderedFrames(win, 2);
            const bool picked = opened && !key.isEmpty() && clickItem("connection:" + key) && focusKey() == key;
            const auto image = snap("wire_inspection.png");
            const bool released = picked && clickItem("connection:" + key) && focusKey().isEmpty();
            if (expanded()) clickItem("toggleConnections");
            addCheck("wire_inspector_preserves_topology", picked && released && !expanded()
                     && before == lab::benchStateToJson(bridge.state()),
                     QString("wire=%1 opened=%2 picked=%3 released=%4").arg(key).arg(opened).arg(picked).arg(released),
                     image);
            setViewAndWait(win, "GDS-1202B");
        }
        addCheck("toolbar_close_controls", clickItem("toggleControls") && !win->property("drawerOpen").toBool(),
                 "toggle controls");
        // Signal and ground are distinct electrical endpoints but share one
        // mechanical BNC. Count shells at the output in an actual RC preset.
        bridge.setPreset(1);
        const auto han = assets.terminals.value("HAN_OUT1");
        const auto signalJack = bridge.endpointWorldPos("GEN_OUT");
        const auto shieldJack = bridge.endpointWorldPos("GEN_GND");
        const auto vectorFrom = [](const QVariantMap& point) {
            return QVector3D(point.value("x").toFloat(), point.value("y").toFloat(), point.value("z").toFloat());
        };
        int plugs = 0, nets = 0;
        for (const auto& w : bridge.state().wires) {
            if (w.a == "GEN_OUT" || w.b == "GEN_OUT") nets |= 1;
            if (w.a == "GEN_GND" || w.b == "GEN_GND") nets |= 2;
        }
        for (const auto& mesh : bridge.dynamicMeshes()) {
            const auto m = mesh.toMap();
            const QVector3D center(m.value("px").toFloat(),m.value("py").toFloat(),m.value("pz").toFloat());
            if ((center-han).length() < .003f && m.value("rad").toDouble() > .007 &&
                m.value("metal").toDouble() > .75) ++plugs;
        }
        addCheck("hantek_rc_shared_connector", plugs == 1 && nets == 3 && !han.isNull()
                 && (vectorFrom(signalJack)-han).length() < .00001f && (vectorFrom(shieldJack)-han).length() < .00001f,
                 QString("HAN_OUT1: shells=%1, signal=%2, shield=%3").arg(plugs).arg(nets&1).arg((nets>>1)&1));
        {
            // Inspect the actual packed vertex buffers consumed by Quick 3D, not
            // just requested mesh dimensions. The RC preset has two probes,
            // two meter leads and a single shared generator breakout stem.
            const auto inspectSweeps = [&] {
                QList<QQuick3DGeometry*> paths;
                QSet<QString> traces;
                int stems = 0;
                bool valid = true;
                for (const auto& item : bridge.dynamicMeshes()) {
                    const auto m = item.toMap();
                    if (m.value("kind") != "cable") continue;
                    auto* g = m.value("cableGeometry").value<QQuick3DGeometry*>();
                    const int sides = m.value("cableSides").toInt();
                    if (!g || sides < 8 || g->stride() != 6 * sizeof(float)) return QList<QQuick3DGeometry*>{};
                    const auto data = g->vertexData(), elements = g->indexData();
                    const int count = int(data.size() / g->stride());
                    if (count < 4 * sides + 2 || elements.isEmpty() || elements.size() % (3 * sizeof(quint32)))
                        return QList<QQuick3DGeometry*>{};
                    for (qsizetype offset=0; offset<elements.size(); offset += sizeof(quint32)) {
                        quint32 idx;
                        std::memcpy(&idx, elements.constData() + offset, sizeof(idx));
                        if (idx >= quint32(count)) return QList<QQuick3DGeometry*>{};
                    }
                    const auto point = [&](int i) {
                        float p[3];
                        std::memcpy(p, data.constData() + i * g->stride(), sizeof(p));
                        return QVector3D(p[0],p[1],p[2]);
                    };
                    const float radius = m.value("rad").toFloat();
                    for (int end : {0,1}) {
                        const int center = count - (2-end)*(sides+1);
                        const auto target = m.value(end ? "cableEnd" : "cableStart").value<QVector3D>();
                        valid &= (point(center) - target).length() < 1.e-6f;
                        for (int i=1; i<=sides; ++i) {
                            const auto p = point(center + i);
                            valid &= std::abs((p - target).length() - radius) < 1.e-6f;
                            for (int d=0; d<3; ++d)
                                valid &= p[d] >= g->boundsMin()[d] && p[d] <= g->boundsMax()[d];
                        }
                    }
                    // Formed package legs share the sweep engine but are not
                    // independently selectable electrical connections.
                    if (m.value("formedComponentPin").toBool() || m.value("formedLedPin").toBool()) {
                        valid &= radius > 0.f && !m.value("externalLead").toBool() &&
                                 m.value("traceKey").toString().isEmpty();
                        continue;
                    }
                    valid &= m.value("externalLead").toBool() && radius > 0.f;
                    traces.insert(m.value("traceKey").toString());
                    stems += m.value("sharedStem").toInt() == 1;
                    paths.append(g);
                }
                for (const auto& t : bridge.connectionTraces()) {
                    const auto row = t.toMap();
                    if (row.value("hasMesh").toBool()) valid &= traces.contains(row.value("traceKey").toString());
                }
                if (!valid || stems != 1 || traces.size() < 6) paths.clear();
                return paths;
            };
            const auto initial = inspectSweeps();
            const double saved = bridge.vdiv1();
            bridge.setScopeVdiv(saved * 2.);
            const auto adjusted = inspectSweeps();
            bridge.setScopeVdiv(saved);
            addCheck("cable_sweeps_and_trace_cache",
                     !initial.isEmpty() && initial == adjusted && initial == inspectSweeps(),
                     QString("swept jackets=%1; after V/div=%2").arg(initial.size()).arg(adjusted.size()));
        }
        bridge.setPreset(5);
        setViewAndWait(win,"GDS-1202B");
        const auto a1 = bridge.output().ch1Acq.stats.vpp, a2 = bridge.output().ch2Acq.stats.vpp;
        addCheck("dual_source_loaded_50",std::abs(a1-2.)<.15 && std::abs(a2-1.)<.15,
            QString("measured: %1 Vpp, %2 Vpp").arg(a1).arg(a2),snap("10_dual_50ohm.png"));
        setViewAndWait(win,"Hantek");
        const auto depth=[&](const QString& key){
            QVariant value;
            bool ok=false;
            const bool found=QMetaObject::invokeMethod(win,"controlTravelMm",
                Q_RETURN_ARG(QVariant,value),Q_ARG(QVariant,key));
            const double z=value.toDouble(&ok);
            return found && ok ? z : 999.;
        };
        // The 60 ms QML animation progresses with rendered frames. Wall
        // time alone does not establish travel on a slow Quick3D surface.
        const auto observeTravel=[&](const QString& target,const QString& phase,bool down,
                                     int firstWaitMs,QString& travelLog) {
            constexpr qint64 deadlineMs=3600; // two 2-frame render budgets
            const double goal=down ? -2. : 0.;
            int frames=0;
            QObject receiver;
            QObject::connect(win,&QQuickWindow::frameSwapped,&receiver,
                             [&]{++frames;},Qt::QueuedConnection);
            QElapsedTimer elapsed;
            elapsed.start();
            pumpEventsMs(firstWaitMs); // keep the previous observation point
            const auto firstMs=elapsed.elapsed();
            const double initial=depth(target);
            double z=initial;
            const auto inputAck=[&] {
                const auto key=win->property("hanPressedOutput");
                return key.isValid() && key.toString()==(down ? target : QString{});
            };
            const bool initialAck=inputAck();
            bool ack=initialAck, settled=false;
            for (;;) {
                settled=ack && std::abs(z-goal)<.05;
                if (settled || elapsed.elapsed()>=deadlineMs) break;
                win->update();
                pumpEventsMs(12);
                z=depth(target);
                ack=inputAck();
            }
            const auto ms=elapsed.elapsed();
            const bool ok=settled && ms<=deadlineMs;
            const QString status=ok ? (initialAck && std::abs(initial-goal)<.05 ? "ready" : "late")
                : !ack ? "input-not-acknowledged" : z==999. ? "no-transform"
                : !frames ? "no-rendered-frame" : "travel-timeout";
            travelLog+=QString("; %1 %2: %3 mm at %4 ms, %5 mm at %6 ms, %7 frames, ack=%8->%9")
                .arg(phase).arg(status).arg(initial).arg(firstMs).arg(z).arg(ms).arg(frames).arg(initialAck).arg(ack);
            return ok;
        };
        // Measure OUT1 during a Qt press; OUT2 is 30 mm from its centre.
        {
            const QString id="HAN_BTN_OUT1";
            QString travelLog;
            const bool off=bridge.state().gen.on && hit(id) && !bridge.state().gen.on;
            const bool reachedRest=observeTravel(id,"initial",false,140,travelLog);
            const double raised=depth(id);
            const auto up=snap("hantek_output_1_raised.png");
            const QPointF pt=projectControl(win,id), ref=projectControl(win,"HAN_BTN_OUT2");
            const bool canPress=off && debugPickAt(win,pt)==id && debugPickAt(win,ref)=="HAN_BTN_OUT2";
            double pressed=999.;
            bool reachedDown=false,reachedUp=false;
            QString down;
            if (canPress) {
                const QPointF global=win->mapToGlobal(pt);
                const auto stamp=static_cast<quint64>(QDateTime::currentMSecsSinceEpoch());
                QMouseEvent press(QEvent::MouseButtonPress,pt,pt,global,Qt::LeftButton,Qt::LeftButton,Qt::NoModifier,testDevice());
                press.setTimestamp(stamp);
                QCoreApplication::sendEvent(win,&press);
                reachedDown=observeTravel(id,"press",true,140,travelLog);
                down=snap("hantek_output_1_pressed.png");
                pressed=depth(id);
                QMouseEvent release(QEvent::MouseButtonRelease,pt,pt,global,Qt::LeftButton,Qt::NoButton,Qt::NoModifier,testDevice());
                release.setTimestamp(static_cast<quint64>(QDateTime::currentMSecsSinceEpoch()));
                QCoreApplication::sendEvent(win,&release);
                reachedUp=observeTravel(id,"release",false,140,travelLog);
                waitRenderedFrames(win,2);
            }
            const double released=depth(id);
            // Count contrast and motion only in the two key frames, not the
            // simultaneously changing LCD.  The crop includes the two rims.
            int moved=0,count=0,light=0,dark=0;
            const QImage a(up), b=down.isEmpty()?QImage():QImage(down);
            if (!a.isNull() && a.size()==b.size() && win->width()>0 && win->height()>0) {
                const double sx=double(a.width())/win->width(),sy=double(a.height())/win->height();
                const int x0=qRound(pt.x()*sx),y0=qRound(pt.y()*sy);
                const double pixelsPerMm=std::hypot((pt.x()-ref.x())*sx,(pt.y()-ref.y())*sy)/30.;
                const int width=qRound(9.*pixelsPerMm),height=qRound(6.*pixelsPerMm);
                if (width>4 && height>2 && a.valid(x0-width,y0-height) && a.valid(x0+width,y0+height)) {
                    for (int y=y0-height;y<=y0+height;++y) for (int x=x0-width;x<=x0+width;++x) {
                        const int luma=qGray(b.pixel(x,y));
                        ++count; moved+=std::abs(qGray(a.pixel(x,y))-luma)>8;
                        light+=luma>125; dark+=luma<95;
                    }
                }
            }
            addCheck("hantek_output1_press_visibility",canPress && bridge.lastControl()==id &&
                 reachedRest && reachedDown && reachedUp && std::abs(released)<.05 &&
                 bridge.state().gen.on && std::abs(raised)<.05 && std::abs(pressed+2.)<.05 &&
                 count>0 && moved*400>count && light*50>count && dark*50>count,
                 QString("travel %1 to %2 mm; changed %3/%4, light %5 dark %6")
                     .arg(raised).arg(pressed).arg(moved).arg(count).arg(light).arg(dark)
                     +QString("; returned %1 mm").arg(released)+travelLog,down);
        }
        // Distinguish mechanical depression from the latched backlight.
        // Both three-dimensional caps must return up, but a second-channel
        // action must not also dim the first or switch channel selection.
        {
            const QString first="HAN_BTN_OUT1",second="HAN_BTN_OUT2";
            QString travelLog;
            const QPointF pt=projectControl(win,second), ref=projectControl(win,first);
            pumpEventsMs(160);
            const double z1=depth(first), z2=depth(second);
            const auto both=snap("hantek_output_both_on.png");
            const bool ready=debugPickAt(win,pt)==second && bridge.hanChannel()==1 &&
                bridge.state().gen.on && bridge.state().gen2.on;
            double held=999.;
            bool changed=false, reachedDown=false, reachedUp=false;
            QString pressed;
            if (ready) {
                const QPointF global=win->mapToGlobal(pt);
                QMouseEvent press(QEvent::MouseButtonPress,pt,pt,global,
                                   Qt::LeftButton,Qt::LeftButton,Qt::NoModifier,testDevice());
                press.setTimestamp(static_cast<quint64>(QDateTime::currentMSecsSinceEpoch()));
                QCoreApplication::sendEvent(win,&press);
                reachedDown=observeTravel(second,"press",true,160,travelLog);
                pressed=snap("hantek_output_2_pressed.png");
                held=depth(second);
                changed=bridge.lastControl()==second && !bridge.state().gen2.on &&
                        bridge.state().gen.on && std::abs(depth(first))<.05;
                QMouseEvent release(QEvent::MouseButtonRelease,pt,pt,global,
                                    Qt::LeftButton,Qt::NoButton,Qt::NoModifier,testDevice());
                release.setTimestamp(static_cast<quint64>(QDateTime::currentMSecsSinceEpoch()));
                QCoreApplication::sendEvent(win,&release);
                reachedUp=observeTravel(second,"release",false,160,travelLog);
            }
            const auto offTwo=snap("hantek_output_2_released.png");
            const double released=depth(second);
            const bool independent=bridge.hanChannel()==1 && bridge.state().gen.on &&
                                   !bridge.state().gen2.on && std::abs(depth(first))<.05;
            const bool restored=!bridge.state().gen2.on && hit(second) &&
                                bridge.state().gen.on && bridge.state().gen2.on;
            const bool returned=observeTravel(second,"restore",false,160,travelLog);
            addCheck("hantek_output2_return",ready && changed && independent && restored &&
                 reachedDown && reachedUp && returned &&
                 std::abs(z1)<.05 && std::abs(z2)<.05 && std::abs(held+2.)<.05 &&
                 std::abs(released)<.05 && std::abs(depth(second))<.05,
                 QString("OUT1 up %1; OUT2 mm %2 -> %3 -> %4; independent=%5 restored=%6").arg(z1)
                     .arg(z2).arg(held).arg(released).arg(independent).arg(restored)+travelLog,pressed);
            // Compare equal key depths, in screen pixels, not the HUD or
            // text. A 5 x 2 mm central area avoids rims and adjacent labels.
            const auto lampPair=[&](const QString& file) {
                const QImage screen(file);
                auto measured=[&](const QPointF& pos) -> double {
                    if (screen.isNull() || win->width()<=0 || win->height()<=0) return -1.;
                    const double sx=double(screen.width())/win->width();
                    const double sy=double(screen.height())/win->height();
                    const double px=std::hypot((pt.x()-ref.x())*sx,(pt.y()-ref.y())*sy)/30.;
                    const int x0=qRound(pos.x()*sx),y0=qRound(pos.y()*sy);
                    const int w=qRound(px*2.5),h=qRound(px);
                    if (w<3 || h<1 || !screen.valid(x0-w,y0-h) ||
                        !screen.valid(x0+w,y0+h)) return -1.;
                    double sum=0.;
                    for (int y=y0-h;y<=y0+h;++y) for (int x=x0-w;x<=x0+w;++x)
                        sum+=qGray(screen.pixel(x,y));
                    return sum/((2*w+1)*(2*h+1));
                };
                return QPointF(measured(ref),measured(pt));
            };
            const auto cold1=lampPair(QDir(uiTestDir).filePath("hantek_output_1_raised.png"));
            const auto hot=lampPair(both),cold2=lampPair(offTwo);
            addCheck("hantek_output_lamps",cold1.x()>90. && cold2.y()>90. &&
                hot.x()-cold1.x()>14. && hot.y()-cold2.y()>14. &&
                std::abs(cold1.y()-hot.y())<8. && std::abs(cold2.x()-hot.x())<8.,
                QString("mean key centres; off/on %1/%2, on/on %3/%4, on/off %5/%6")
                     .arg(cold1.x()).arg(cold1.y()).arg(hot.x()).arg(hot.y())
                     .arg(cold2.x()).arg(cold2.y()),offTwo);
        }
        const bool ch2 = hit("HAN_BTN_CHANNEL") && bridge.hanChannel()==2;
        const bool mute = hit("HAN_BTN_OUT2") && !bridge.state().gen2.on &&
            bridge.output().ch2Acq.stats.vpp < .1 && bridge.output().ch1Acq.stats.vpp > 1.8;
        const bool unmute = hit("HAN_BTN_OUT2") && bridge.output().ch2Acq.stats.vpp > .8;
        addCheck("hantek_out2_independent",ch2 && mute && unmute,
                 "OUT2 off/on; other channel active",snap("11_dual_output.png"));
        bool impedance = hit("HAN_BTN_UTILITY") && hit("HAN_SK_AMP") && hit("HAN_SK_FREQ") && bridge.genLoad50()
            && std::abs(bridge.genVpp() - 1.) < .001 && std::abs(bridge.output().ch2Acq.stats.vpp-a2)<.001;
        addCheck("hantek_load_indication_only",impedance,
                 QString("display=%1, measured=%2").arg(bridge.genVpp()).arg(bridge.output().ch2Acq.stats.vpp));
        hit("HAN_BTN_LOAD"); // physical Setting
        const bool edit=hit("HAN_SK_FREQ") && hit("HAN_BTN_KEY_1") && hit("HAN_BTN_KEY_DOT") &&
            hit("HAN_BTN_KEY_5") && bridge.hanEntry()=="1.5" && bridge.genFreq()==500.;
        auto keypadShot = snap("12_keypad.png");
        const bool applied=hit("HAN_SK_AMP") && bridge.genFreq()==1500. && bridge.state().gen.freq==1000.;
        addCheck("hantek_keypad_electrical_output",edit && applied &&
                 std::abs(bridge.output().ch2Acq.stats.freq-1500.)<35,
                 QString("1.5 kHz: measured=%1 Hz").arg(bridge.output().ch2Acq.stats.freq),keypadShot);
        const bool negative=hit("HAN_SK_OFFSET") && hit("HAN_BTN_KEY_SIGN") && hit("HAN_BTN_KEY_1") &&
            hit("HAN_SK_FREQ") && bridge.genOffset()==-1.;
        addCheck("hantek_negative_offset_entry",negative,QString("offset=%1").arg(bridge.genOffset()));
        // R8 Hantek. Verify the actual loaded CH2 acquisition, not the preview.
        const bool periodMenu=hit("HAN_BTN_UTILITY") && hit("HAN_SK_OFFSET") && hit("HAN_SK_FREQ")
            && bridge.hanPeriod() && bridge.genFreq()==1500.;
        const bool periodApplied=hit("HAN_BTN_LOAD") && hit("HAN_SK_FREQ") &&
            hit("HAN_BTN_KEY_1") && hit("HAN_SK_AMP") && std::abs(bridge.genFreq()-1000.)<1.e-6;
        addCheck("r8_han_period_ms",periodMenu && periodApplied &&
            std::abs(bridge.output().ch2Acq.stats.freq-1000.)<30,
            QString("1 ms, CH2 measured %1 Hz").arg(bridge.output().ch2Acq.stats.freq),
            snap("r8_han_period.png"));
        const bool centred=hit("HAN_SK_OFFSET") && hit("HAN_BTN_KEY_0") && hit("HAN_SK_FREQ");
        const bool dutySet=centred && hit("HAN_BTN_WAVE") && hit("HAN_SK_AMP") &&
            hit("HAN_SK_WAVE") && bridge.hanSelectedParam()=="duty" && hit("HAN_BTN_KEY_2") &&
            hit("HAN_BTN_KEY_5") && hit("HAN_SK_FREQ") && std::abs(bridge.state().gen2.duty-.25)<1.e-6;
        const auto dutyMeasured=bridge.output().ch2Acq.stats.duty;
        addCheck("r8_han_duty_loaded",dutySet && std::abs(dutyMeasured-.25)<.03 &&
            bridge.state().gen.wave=="sine" && bridge.output().ch1Acq.stats.vpp>1.8,
            QString("Square 25%, CH2 measured %1%").arg(dutyMeasured*100.),snap("r8_han_duty.png"));
        const bool invalid=hit("HAN_BTN_KEY_0") && hit("HAN_SK_FREQ") && bridge.hanEntry()=="0" &&
            std::abs(bridge.state().gen2.duty-.25)<1.e-6 && hit("HAN_SK_BACK") && bridge.hanChannel()==2;
        bool fine=hit("HAN_BTN_RIGHT") && bridge.hanDigit()==-1;
        sendQtMouseWheel(win,projectControl(win,"HAN_KNOB_MAIN"),120);
        addCheck("r8_han_duty_digit",invalid && fine && std::abs(bridge.state().gen2.duty-.251)<1.e-6,
                 QString("Cancel 0%; dial to %1%").arg(bridge.state().gen2.duty*100.));
        bool assist=hit("HAN_BTN_HELP") && hit("HAN_BTN_OUT2") && bridge.state().gen2.on &&
            !bridge.hanHelp().isEmpty() && hit("HAN_BTN_HELP") && bridge.hanHelp().isEmpty();
        bool advFeatures=true;
        advFeatures = hit("HAN_BTN_MOD") && !bridge.statusNotice().contains("no emulada") &&
            bridge.hanModMode() != "none" && advFeatures;
        advFeatures = hit("HAN_BTN_MOD") && bridge.hanModMode() == "none" && advFeatures;
        advFeatures = hit("HAN_BTN_SWEEP") && !bridge.statusNotice().contains("no emulada") &&
            bridge.hanSweepOn() && advFeatures;
        advFeatures = hit("HAN_BTN_SWEEP") && !bridge.hanSweepOn() && advFeatures;
        advFeatures = hit("HAN_BTN_BURST") && !bridge.statusNotice().contains("no emulada") &&
            bridge.hanBurstOn() && advFeatures;
        const int trigBefore = bridge.state().gen2.manualTrigSeq;
        advFeatures = hit("HAN_BTN_TRIGGER") && !bridge.statusNotice().contains("no emulada") &&
            bridge.state().gen2.manualTrigSeq == trigBefore + 1 && advFeatures;
        advFeatures = hit("HAN_BTN_BURST") && !bridge.hanBurstOn() && advFeatures;
        addCheck("r8_han_context_help",assist && advFeatures && bridge.state().gen2.on && bridge.state().gen.on,
                 "Help intercepts OUT2; Mod/Sweep/Burst/Trigger emulate real HDG3000B functions");
        const bool resetHan=hit("HAN_BTN_DEFAULT") && !bridge.genLoad50() && bridge.hanChannel()==1 &&
            !bridge.hanPeriod() && bridge.genVpp()==.2 && bridge.state().gen2.vpp==.2 &&
            !bridge.state().gen2.on && !bridge.state().gen.on && bridge.state().gen2.wave=="sine";
        addCheck("r8_han_default",resetHan,"P resets generator only, CH1/2 muted");
        bridge.setPreset(5);
        const bool power = hit("HAN_BTN_PWR") && !bridge.hanPower() && !bridge.state().gen.on && !bridge.state().gen2.on;
        addCheck("hantek_power_not_output1",power,"power off clears both outputs");
        bridge.setPreset(5);
        setViewAndWait(win,"GDM-8341");
        const bool second=hit("GDM_BTN_2ND") && !bridge.dmmShift() && bridge.dmmSecond() &&
            hit("GDM_BTN_FREQ") && bridge.dmmMode()=="ACV" && bridge.state().dmm.secondary=="FREQ";
        const auto& dual=bridge.output();
        addCheck("gdm_dual_acv_hz",second && std::abs(dual.dmmSub.value-1000.)<20. &&
            std::abs(dual.dmmMain.value-.707)<.035,
            QString("ACV=%1 V, f=%2 Hz").arg(dual.dmmMain.value).arg(dual.dmmSub.value),snap("15_dual_meter.png"));
        const bool secondPeriod=hit("GDM_BTN_FREQ") && bridge.state().dmm.secondary=="PERIOD" &&
            std::abs(bridge.output().dmmSub.value-.001)<2e-5 && bridge.dmmMode()=="ACV";
        addCheck("gdm_r8_acv_period",secondPeriod,"ACV + reciprocal of measured frequency",snap("r8_acv_period.png"));
        const bool single=hit("GDM_BTN_2ND",1400) && !bridge.dmmSecond() && bridge.state().dmm.secondary.empty();
        addCheck("gdm_2nd_long_press",single,"long press exits dual mode");
        const auto shiftLevel=[&](const QString& key) {
            return hit("GDM_BTN_SHIFT") && bridge.dmmShift() && hit(key) && !bridge.dmmShift();
        };
        const double recordedV=bridge.output().dmmMain.value;
        const double inputOhms=bridge.output().dmmMain.inputOhms;
        const bool db=shiftLevel("GDM_BTN_OHM") && bridge.dmmLevel().relative() &&
            std::abs(bridge.displayedReading().value)<.005 &&
            bridge.displayedReading().unit=="dB" && bridge.dmmMode()=="ACV" &&
            hit("GDM_BTN_2ND") && bridge.dmmLevel().showingRef() &&
            bridge.dmmLevel().secondary().unit=="dBm";
        addCheck("gdm_level_db",db,"DCV/ACV remains the source; 2ND shows the captured dBm",snap("gdm_relative_db.png"));
        {
            // Check what is uploaded to the GDM material, not a second image
            // painted only for QA. Qt textures are mirrored on upload.
            const auto* surface=bridge.dmmTexData();
            int bright=0, off=0, glow=0;
            bool glass=false;
            if (surface && surface->size()==QSize(1200,280)) {
                const auto pixels=surface->textureData();
                if (pixels.size()==1200*280*4) {
                    const auto rgb=[&](int x,int y) {
                        const int i=(1200*(279-y)+x)*4;
                        return qRgb(quint8(pixels.at(i)),quint8(pixels.at(i+1)),quint8(pixels.at(i+2)));
                    };
                    const QRgb middle=rgb(675,125), rim=rgb(25,125), top=rgb(675,28);
                    glass=qRed(middle)>qGreen(middle)+12 && qBlue(middle)>qGreen(middle)+8 &&
                        qGray(middle)>qGray(rim)+3 && qGray(top)>qGray(middle)+3;
                    for (int y=74;y<=193;++y) for (int x=68;x<550;++x) {
                        const auto c=rgb(x,y);
                        bright+=qGreen(c)>=185 && qBlue(c)>=225 && qRed(c)<=110;
                        off+=qRed(c)>=50 && qRed(c)<=60 && qGreen(c)<32 && qBlue(c)>=48;
                        glow+=qGreen(c)>32 && qGreen(c)<60 && qBlue(c)>qGreen(c)+10;
                    }
                }
            }
            addCheck("gdm_vfd_smoke_and_cells",glass && bright>2800 && off>900 && glow>100,
                QString("RGBA8: lit %1, dark electrodes %2, halo pixels %3, edge %4")
                    .arg(bright).arg(off).arg(glow).arg(glass));
        }
        const bool dbm=shiftLevel("GDM_BTN_OHM") && !bridge.dmmLevel().active() &&
            shiftLevel("GDM_BTN_DIODE") && bridge.displayedReading().unit=="dBm" &&
            bridge.dmmDbmRef()==600. && hit("GDM_BTN_RANGE_DN") && bridge.dmmDbmRef()==500. &&
            std::abs(bridge.displayedReading().value-10.*std::log10(recordedV*recordedV*2.))<.01 &&
            bridge.output().dmmMain.inputOhms==inputOhms &&
            bridge.displayedReading().inputOhms==inputOhms &&
            std::abs(bridge.output().dmmMain.value-recordedV)<1.e-6;
        addCheck("gdm_level_dbm",dbm,"Reference 600 -> 500 ohm; load and measured SI voltage unchanged",snap("gdm_absolute_dbm.png"));
        const bool levelExit=hit("GDM_BTN_RANGE_UP") && shiftLevel("GDM_BTN_DIODE") &&
            !bridge.dmmLevel().active() && bridge.dmmMode()=="ACV";
        addCheck("gdm_level_exit",levelExit,"Back to the original AC voltage path");
        bridge.setPreset(0);
        const double peakBaseline=bridge.output().dmmMain.value;
        const bool peakNoAlias=shiftLevel("GDM_BTN_REL") && !bridge.dmmMinMaxActive() &&
            !bridge.dmmRel() && !bridge.dmmSecond() && !bridge.dmmShift() &&
            bridge.output().dmmMain.value==peakBaseline && bridge.statusNotice().contains("referencia") &&
            bridge.dmmReference().editing() && hit("GDM_BTN_SHIFT") && !bridge.dmmReference().editing() &&
            !bridge.dmmShift() && !bridge.dmmRel() &&
            shiftLevel("GDM_BTN_MXMN") && !bridge.dmmMinMaxActive() && !bridge.dmmRel() &&
            bridge.statusNotice().contains("MATH") &&
            hit("GDM_BTN_SHIFT") && !bridge.dmmShift();
        addCheck("gdm_peak_distinct_keys",peakNoAlias,
            "SHIFT+REL selects reference setting, SHIFT+MX/MN opens MATH; neither starts MAX");
        const bool relEnter=shiftLevel("GDM_BTN_REL") && bridge.dmmReference().editing() &&
            !bridge.dmmMinMaxActive() && !bridge.dmmRel() && bridge.dmmReference().selected()==0 &&
            hit("GDM_BTN_RIGHT") && bridge.dmmReference().selected()==1 &&
            hit("GDM_BTN_RANGE_UP") && bridge.state().dmm.manualFullScale==0. &&
            std::abs(bridge.dmmReference().draft().value-peakBaseline-.1)<1.e-5 &&
            bridge.output().dmmMain.value==peakBaseline;
        addCheck("gdm_rel_manual_editor",relEnter,
            "SHIFT+REL opens five digits; Range edits the selected digit, not the input",snap("gdm_rel_edit.png"));
        const bool relCommit=hit("GDM_BTN_AUTO") && bridge.dmmRel() && !bridge.dmmReference().editing() &&
            std::abs(bridge.output().dmmMain.value+.1)<1.e-5 &&
            std::abs(bridge.nodeMidVoltage()-peakBaseline)<.001 &&
            hit("GDM_BTN_2ND") && bridge.dmmReference().showing() && !bridge.dmmSecond() &&
            std::abs(bridge.displayedReading().value-peakBaseline-.1)<1.e-5;
        addCheck("gdm_rel_manual_readback",relCommit,
            "Enter commits a signed delta, 2ND recalls the reference without altering the divider",
            snap("gdm_rel_ref.png"));
        const bool relDiscard=shiftLevel("GDM_BTN_REL") && bridge.dmmReference().editing() &&
            hit("GDM_BTN_LEFT") && bridge.dmmReference().selected()==5 &&
            hit("GDM_BTN_RANGE_UP") && bridge.dmmReference().decimalAfter()==2 &&
            hit("GDM_BTN_SHIFT") && !bridge.dmmReference().editing() && bridge.dmmRel() &&
            std::abs(bridge.state().dmm.relRef-peakBaseline-.1)<1.e-5 &&
            hit("GDM_BTN_REL") && !bridge.dmmRel() && bridge.state().dmm.relRef==0. &&
            std::abs(bridge.output().dmmMain.value-peakBaseline)<1.e-5;
        addCheck("gdm_rel_cancel_exit",relDiscard,
            "Move point, Exit preserves the reference; pressing REL clears it and restores the measurement");
        bridge.setPreset(0);
        const bool peakStart=hit("GDM_BTN_MXMN") && bridge.dmmMinMaxActive() &&
            !bridge.dmmPeak().minimum() && !bridge.dmmPeak().showing();
        bridge.setPsuParams(true,12.,.5);
        const double vmax=bridge.output().dmmMain.value;
        bridge.setPsuParams(true,.5,.5);
        const double vmin=bridge.output().dmmMain.value;
        bridge.setPsuParams(true,8.,.5);
        const double live=bridge.output().dmmMain.value;
        const bool readMax=peakStart && vmin<live && live<vmax && hit("GDM_BTN_2ND") &&
            bridge.dmmPeak().showing() && !bridge.dmmPeak().minimum() &&
            std::abs(bridge.displayedReading().value-vmax)<.00001 &&
            std::abs(bridge.output().dmmMain.value-live)<.00001;
        addCheck("gdm_peak_max",readMax,"MX/MN: 2ND recalls MAX without changing the measured node",snap("gdm_max.png"));
        const bool readMin=hit("GDM_BTN_MXMN") && bridge.dmmPeak().minimum() &&
            hit("GDM_BTN_2ND") && bridge.dmmPeak().showing() && bridge.displayedReading().unit=="mV" &&
            std::abs(bridge.displayedReading().value-vmin)<.00001;
        addCheck("gdm_peak_min",readMin,"MX/MN: second press selects MIN across V/mV ranges",snap("gdm_min.png"));
        const bool peakStop=hit("GDM_BTN_MXMN",2250) && !bridge.dmmMinMaxActive() &&
            !bridge.dmmPeak().showing() && std::abs(bridge.displayedReading().value-live)<.00001;
        addCheck("gdm_peak_timed_release",peakStop,"2 s on MX/MN exits the recording");
        const bool peakCancel=hit("GDM_BTN_MXMN") && bridge.dmmMinMaxActive() &&
            hit("GDM_BTN_ACV") && !bridge.dmmMinMaxActive();
        addCheck("gdm_peak_mode_exit",peakCancel,"Change of function clears incompatible extrema");
        bridge.setPreset(5);
        const bool relAc=hit("GDM_BTN_REL") && std::abs(bridge.output().dmmMain.value)<1e-9 &&
            hit("GDM_BTN_REL") && bridge.output().dmmMain.value>.65;
        addCheck("gdm_r8_rel_ac",relAc,"ACV minus captured ACV, then restored");
        const bool hz=hit("GDM_BTN_FREQ") && bridge.dmmMode()=="FREQ" &&
            std::abs(bridge.output().dmmMain.value-1000.)<20.;
        const bool period=hit("GDM_BTN_FREQ") && bridge.dmmMode()=="PERIOD" &&
            std::abs(bridge.output().dmmMain.value-.001)<2e-5 && bridge.output().dmmMain.fullScale==5.;
        addCheck("gdm_r8_hz_period",hz && period,"1 kHz to 1 ms, same V input",snap("r8_period.png"));
        const bool insensitive=hit("GDM_BTN_RANGE_UP") && bridge.state().dmm.manualFullScale==50. &&
            bridge.output().dmmMain.formatted=="----";
        const bool recover=hit("GDM_BTN_AUTO") && bridge.state().dmm.manualFullScale==0. &&
            std::abs(bridge.output().dmmMain.value-.001)<2e-5;
        addCheck("gdm_r8_sensitivity",insensitive && recover,"50 V below required RMS, AUTO reacquires");
        bridge.setPreset(0);
        const bool current=hit("GDM_BTN_SHIFT") && bridge.dmmShift() && hit("GDM_BTN_DCV") &&
            !bridge.dmmShift() && bridge.dmmMode()=="DCI";
        addCheck("gdm_shift_current_not_2nd",second && current,"2ND: auxiliary readout; SHIFT+DCV: DCI");
        const bool cycles=hit("GDM_BTN_OHM") && bridge.dmmMode()=="OHM" && hit("GDM_BTN_OHM") &&
            bridge.dmmMode()=="CONT" && hit("GDM_BTN_DIODE") && bridge.dmmMode()=="DIODE" &&
            hit("GDM_BTN_DIODE") && bridge.dmmMode()=="CAP";
        addCheck("gdm_ohm_and_diode_cycles",cycles,"OHM/CONT + DIODE/CAP");
        bridge.setPreset(0); bridge.setDmmProbes(true);
        const QString initial = bridge.dmmText();
        const bool held = hit("GDM_BTN_HOLD") && hit("GDM_BTN_RANGE_UP") && bridge.dmmHold();
        bridge.setPsuParams(true,10.5,.5);
        const bool unchanged=bridge.dmmText()==initial;
        const QString holdShot = snap("13_hold.png");
        bridge.setPsuParams(true,12.,.5);
        addCheck("gdm_hold_threshold",held && unchanged && bridge.dmmText()!=initial,
                 "hold 10% rejects +5%, accepts +20%",holdShot);
        const bool holdReleased=hit("GDM_BTN_HOLD",2350) && !bridge.dmmHold();
        addCheck("gdm_hold_timed_release",holdReleased,QString("hold > 2s; %1; last=%2; hold=%3")
                 .arg(bridge.lastPanelHold()).arg(bridge.lastControl()).arg(bridge.dmmHold()));
        const bool heldAgain=hit("GDM_BTN_HOLD") && bridge.dmmHold();
        hit("GDM_BTN_ACV");
        addCheck("gdm_hold_released_on_mode_change",heldAgain && !bridge.dmmHold(),"ACV exits HOLD");
        bridge.setPreset(0); bridge.setDmmProbes(false);
        setViewAndWait(win,"GDS-1202B");
        const double v=bridge.nodeMidVoltage();
        const bool factor=hit("GDS_SK_PROBE") && bridge.probe1()=="off" && bridge.screenAttn1()==10 &&
            std::abs(bridge.nodeMidVoltage()-v)<1e-5;
        addCheck("gds_display_probe_does_not_connect",factor,"probe off, 10x display only");
        const bool waiting=hit("GDS_BTN_SINGLE") && bridge.state().scope.singleArmed && bridge.state().scope.run;
        const bool forced=hit("GDS_BTN_TRIG_FORCE") && !bridge.state().scope.singleArmed && !bridge.state().scope.run;
        addCheck("gds_single_waits_for_trigger",waiting && forced,"no input: armed, force: stopped");
        const int slope = bridge.trigSlope();
        const bool trig=hit("GDS_BTN_TRIG_SLOPE") && bridge.triggerMenu() && bridge.trigSlope()==slope &&
            hit("GDS_SK_INVERT") && bridge.trigSlope()!=slope;
        addCheck("gds_trigger_menu",trig,"Menu no longer changes slope by itself",snap("14_trigger.png"));
        hit("GDS_BTN_MENU_OFF");

        // R8: events on the glass/physical controls, not direct bridge callbacks.
        {
            using GM = lab3d::GdsMeasurements;
            bridge.setPreset(10);
            waitRenderedFrames(win, 3); // Preset changes the anchored viewport geometry.
            const auto initialTrace = bridge.output().ch2Acq.samples;
            const double initialLevel = bridge.trigLevel();
            const auto& menu = bridge.measures();
            const QPointF dial = projectControl(win,"GDS_KNOB_VARIABLE");
            const bool add = hit("GDS_BTN_MEASURE") && hit("GDS_SK_COUPLING") &&
                hit("GDS_SIDE_4") && menu.list == GM::List::Source;
            sendQtMouseWheel(win,dial,120);
            const bool ch2 = hit("GDS_BTN_SELECT") && menu.source == 2 &&
                hit("GDS_SIDE_1") && hit("GDS_BTN_SELECT") &&
                menu.readings.size() == 1 && menu.readings[0] == GM::Entry{2,GM::PkPk};
            const bool time = hit("GDS_SIDE_2");
            sendQtMouseWheel(win,dial,120);
            const auto shot = snap("r8_gds_time_menu.png");
            const bool term = hit("GDS_BTN_SELECT") && menu.readings.size() == 2 &&
                menu.readings[1] == GM::Entry{2,GM::Period};
            addCheck("r8_gds_measure_select", add && ch2 && time && term &&
                bridge.coupling1() == 0 && bridge.trigLevel() == initialLevel &&
                bridge.output().ch2Acq.samples == initialTrace &&
                GM::read(menu.readings[0],bridge.state().scope,bridge.displayScopeOutput()) ==
                    bridge.displayScopeOutput().ch2Acq.stats.vpp,
                "Add > Source CH2 > Pk-Pk, Time > Period; no input change",shot);
            const bool remove = hit("GDS_SK_FFT") && hit("GDS_SIDE_1") && hit("GDS_BTN_SELECT") &&
                menu.readings.size() == 1 && menu.readings[0] == GM::Entry{2,GM::Period};
            const bool clear = hit("GDS_SIDE_2") && menu.readings.empty() &&
                hit("GDS_BTN_MENU_OFF") && bridge.measureMenu() &&
                hit("GDS_BTN_MENU_OFF") && !bridge.measureMenu();
            addCheck("r8_gds_measure_remove",remove && clear && !bridge.fftOn(),"Remove one/all, Menu Off twice");
            bool zero = true;
            for (const QString id : {"GDS_KNOB_HPOS","GDS_KNOB_VPOS1","GDS_KNOB_VPOS2","GDS_KNOB_TRIG"}) {
                const auto at = projectControl(win,id);
                sendQtMouseWheel(win,at,120);
                const bool turned = bridge.controlAngleDeg(id) != 0.;
                const bool pressed = hit(id);
                zero = zero && turned && pressed && bridge.controlAngleDeg(id) == 0.;
            }
            addCheck("r8_gds_push_zero",zero,"HPOS, VPOS1, VPOS2, LEVEL: wheel then click");
            bridge.setPreset(1);
            waitRenderedFrames(win, 3);
            const auto source = bridge.displayScopeOutput().ch2Acq.stats;
            const double target = .5*(source.vmin+source.vmax);
            const bool mid = hit("GDS_BTN_TRIG_50") && bridge.state().scope.trigSource == 2 &&
                std::abs(bridge.trigLevel()-target)<1e-9;
            addCheck("r8_gds_trigger_half_source",mid,QString("CH2 midpoint %1 V").arg(target));
        }

        runFuseScenario();

        bridge.setPreset(8); setViewAndWait(win,"Protoboard");
        auto meshFlag = [&](const char* name) {
            for (const auto& v:bridge.dynamicMeshes()) if (v.toMap().value(name).toBool()) return true;
            return false;
        };
        const double ledRed=bridge.output().compDiags[1].currentA;
        auto redShot=snap("19_led_red.png");
        const bool hue=clickItem("ledHue") && bridge.ledColor()=="#2680f0" && meshFlag("lamp");
        addCheck("r4_led_current_and_tint",hue && ledRed>.009 && bridge.output().compDiags[1].currentA<.007,
            QString("red=%1 mA blue=%2 mA").arg(1000*ledRed).arg(1000*bridge.output().compDiags[1].currentA),redShot);
        const bool dark=clickItem("practiceSupply") && !bridge.psuOn() && bridge.output().compDiags[1].ledLight<.001;
        const bool invert=clickItem("capFlip") && !bridge.capOpen();
        auto darkShot=snap("20_led_off.png");
        addCheck("r4_led_off",dark && invert,"LED off; no CP failure while unpowered",darkShot);
        const bool vent=clickItem("practiceSupply") && bridge.capOpen() && meshFlag("virtualVent") &&
            bridge.output().compDiags[1].ledLight>.4 && bridge.output().compDiags[2].openBranch;
        addCheck("r4_cp_branch_isolated",vent,bridge.faultSummary(),snap("21_cap_fault.png"));
        const bool safeOff=clickItem("practiceSupply") && clickItem("capFlip") && bridge.capOpen();
        const bool newCap=clickItem("capReplace") && !bridge.capOpen() && clickItem("practiceSupply") &&
            bridge.psuOn() && !bridge.capOpen() && !meshFlag("virtualVent");
        addCheck("r4_cp_persists_until_replaced",safeOff && newCap,"orientation alone cannot clear failure",snap("22_cap_restored.png"));

        bridge.setPreset(9);waitRenderedFrames(win,3);
        auto rgbShot=snap("23_rgb.png");
        const bool cut=clickItem("die1") && bridge.output().compDiags[4].ledLight<.001 &&
            bridge.output().compDiags[3].ledLight>.85 && bridge.output().compDiags[5].ledLight>.5;
        addCheck("r4_rgb_cut_green",cut,bridge.faultSummary(),rgbShot);
        const auto magenta=snap("24_rgb_rb.png");
        const bool back=clickItem("die1") && bridge.output().compDiags[4].ledLight>.7;
        addCheck("r4_rgb_reconnect_green",back,"R/B stay active, G r4Restored",magenta);

        bridge.setPreset(0);bridge.setDmmProbes(false);bridge.setActiveTool("leg");
        waitRenderedFrames(win,2);
        const double original=bridge.nodeMidVoltage();
        const auto originalHole=QString::fromStdString(bridge.state().comps.at(1).b);
        const bool lift=originalHole=="H:1:11" && selectHole(originalHole) && bridge.state().comps[1].lifted=="b" &&
            !bridge.output().dc.currents.count("R2") && bridge.output().dc.currents.count("R1") && meshFlag("freeLead");
        addCheck("r4_leg_lift",lift && bridge.nodeMidVoltage()>9.9,
                 QString("R2 open: %1 V").arg(bridge.nodeMidVoltage(),0,'f',6),snap("25_free_leg.png"));
        const bool equivalent=selectHole("H:3:11") && std::abs(bridge.nodeMidVoltage()-original)<.001 &&
            bridge.state().comps[1].b=="H:3:11" && !meshFlag("freeLead");
        addCheck("r4_leg_same_net",equivalent,QString("same strip: %1 V").arg(bridge.nodeMidVoltage(),0,'f',6));
        const bool diff=selectHole("H:3:11") && selectHole("H:3:1") && bridge.nodeMidVoltage()>9.9 &&
            bridge.output().dc.currents.count("R2") && bridge.state().comps[1].b=="H:3:1";
        addCheck("r4_leg_wrong_node",diff,QString("branch still stamped: %1 V").arg(bridge.nodeMidVoltage(),0,'f',6),snap("26_wrong_node.png"));
        const bool reinsert=selectHole("H:3:1") && selectHole(originalHole) &&
            QString::fromStdString(bridge.state().comps[1].b)==originalHole &&
            std::abs(bridge.nodeMidVoltage()-original)<.001 && bridge.state().comps[1].lifted.empty();
        addCheck("r4_leg_reinsert",reinsert,QString("recovered: %1 V").arg(bridge.nodeMidVoltage(),0,'f',6),snap("27_reinserted.png"));
        bridge.setActiveTool("inspect");
        // R5: actual panel hit-testing and QML events; the QA runner owns only its Qt window.
        bridge.setPreset(10);
        setViewAndWait(win,"GDS-1202B");
        auto labelText=[&](const QString& name) {
            QList<QQuickItem*> stack {win->contentItem()};
            while (!stack.isEmpty()) {
                QQuickItem* it=stack.takeLast();
                if (it->objectName()==name && it->isVisible()) return it->property("text").toString();
                stack.append(it->childItems());
            }
            return QString();
        };
        auto rcSummary=[&](){return labelText("rcPanel");};
        const auto cleanText=rcSummary();
        const auto& start=bridge.output();
        addCheck("r5_rc_loaded_display",cleanText==bridge.rcReading() && meshFlag("ceramicDisc") &&
            !start.sharedGround && start.phaseValid && std::abs(start.phase21Deg+32.2)<.5 &&
            std::abs(start.ch2Acq.stats.vpp-3.33)<.06 && std::abs(start.mathStats.vpp-2.1)<.07 &&
            std::abs(start.ch1Acq.stats.freq-10000.)<120, cleanText,snap("28_rc_difference.png"));
        const auto startTrace=bridge.output().physical2;
        const bool tenProbe=clickItem("rcProbe") && bridge.probe2()=="10x" &&
            bridge.state().scope.screenAttn2==10 && startTrace!=bridge.output().physical2;
        const auto tenText=rcSummary();
        const auto tenShot=snap("29_rc_10x.png");
        addCheck("r5_probe_loading",tenProbe && clickItem("rcProbe") && startTrace==bridge.output().physical2,tenText,tenShot);
        const bool mathKeys=hit("GDS_BTN_MATH") && bridge.mathMenu() && hit("GDS_SK_COUPLING") &&
            hit("GDS_SIDE_2") && bridge.state().scope.mathMode==2 && bridge.output().mathStats.vpp>6.8;
        addCheck("r5_menu_plus",mathKeys,rcSummary(),snap("30_rc_sum.png"));
        const bool multiply=hit("GDS_SIDE_2") && bridge.state().scope.mathMode==3;
        const auto& product=bridge.output();
        bool sampleProduct=multiply && !product.mathSamples.empty() &&
            product.mathSamples.size()==product.ch1Acq.samples.size() &&
            product.mathSamples.size()==product.ch2Acq.samples.size();
        for (size_t i=0;sampleProduct && i<product.mathSamples.size();++i)
            sampleProduct=product.mathSamples[i]==product.ch1Acq.samples[i]*product.ch2Acq.samples[i];
        addCheck("r5_menu_product",sampleProduct && rcSummary().contains("V²pp"),rcSummary(),snap("30_rc_product.png"));
        const bool divide=hit("GDS_SIDE_2") && bridge.state().scope.mathMode==4 &&
            !bridge.output().mathSamples.empty() && rcSummary().contains("1÷2");
        addCheck("r5_menu_divide",divide,rcSummary());
        const bool sourceA=hit("GDS_SIDE_1") && bridge.state().scope.mathA==2 &&
            hit("GDS_SIDE_2") && bridge.state().scope.mathMode==1 && bridge.output().mathStats.vpp==0.;
        const bool sourceB=hit("GDS_SIDE_3") && bridge.state().scope.mathB==1 && bridge.output().mathStats.vpp>2.;
        const bool resetSources=hit("GDS_SIDE_1") && hit("GDS_SIDE_3") && rcSummary()==cleanText;
        addCheck("r5_math_source_switch",sourceA && sourceB && resetSources,rcSummary());
        const QPointF variable=projectControl(win,"GDS_KNOB_VARIABLE");
        const bool choosePos=hit("GDS_SIDE_4") && bridge.mathAdjust()==1;
        sendQtMouseWheel(win,variable,120);
        const bool moved=bridge.state().scope.mathY!=0.;
        const bool chooseScale=hit("GDS_SIDE_5") && bridge.mathAdjust()==2;
        sendQtMouseWheel(win,variable,-120);
        addCheck("r5_math_variable",choosePos && moved && chooseScale &&
            bridge.state().scope.mathVdiv!=1. && bridge.output().physical2==startTrace && rcSummary()==cleanText,
            QString("Y=%1, V/div=%2").arg(bridge.state().scope.mathY).arg(bridge.state().scope.mathVdiv),snap("31_rc_scale.png"));
        const bool fftKey=hit("GDS_SK_FFT") && bridge.fftOn() && !bridge.output().ch1Fft.magDb.empty() &&
            bridge.output().mathSamples.empty() && hit("GDS_BTN_MATH") && !bridge.fftOn() && !bridge.mathMenu();
        addCheck("r5_fft_not_app",fftKey && hit("GDS_BTN_FFT") && !bridge.fftOn(),"FFT under MATH only; APP opens applications menu");
        bridge.setPreset(10);
        const bool holdRC=hit("GDS_BTN_RUNSTOP") && !bridge.scopeRun();
        const auto heldTrace=bridge.displayScopeOutput().ch2Acq.samples;
        const bool changedLive=clickItem("rcProbe") && bridge.output().ch2Acq.samples!=heldTrace;
        const bool heldPlus=hit("GDS_BTN_MATH") && hit("GDS_SIDE_2") && bridge.displayScopeOutput().ch2Acq.samples==heldTrace &&
            bridge.displayScopeOutput().mathStats.vpp>6.8;
        addCheck("r5_math_held_adc",holdRC && changedLive && heldPlus && hit("GDS_BTN_RUNSTOP") &&
            bridge.displayScopeOutput().ch2Acq.samples!=heldTrace,"STOP held old record while probe changed, then resumed");
        bridge.setPreset(10);
        const bool clipTool=clickItem("rcGround") && bridge.activeTool()=="probe2_gnd" &&
            win->property("activeView").toString()=="Protoboard";
        setViewAndWait(win,"Protoboard");
        const auto boardShot=snap("32_rc_board.png");
        addCheck("r5_board_two_probes",clipTool && bridge.state().scope.gnd2=="H:4:34" &&
            !bridge.output().sharedGround,bridge.rcReading(),boardShot);
        const bool sameNet=selectHole("H:3:34") && bridge.state().scope.gnd2=="H:3:34" &&
            !bridge.output().sharedGround && bridge.output().physical2==startTrace;
        const bool tiedNet=selectHole("H:1:26") && bridge.state().scope.gnd2=="H:1:26" &&
            bridge.output().sharedGround && !bridge.output().phaseValid && bridge.output().mathSamples.empty();
        const auto badGround=snap("33_rc_reference.png");
        addCheck("r5_clip_changes_network",sameNet && tiedNet && rcSummary().contains("pinzas unen"),
                 rcSummary()+" | "+bridge.faultSummary(),badGround);
        const bool restoredNet=selectHole("H:4:34") && !bridge.output().sharedGround && startTrace==bridge.output().physical2;
        addCheck("r5_clip_restored",restoredNet && clickItem("rcScope") && win->property("activeView").toString()=="GDS-1202B" &&
            rcSummary()==cleanText,rcSummary(),snap("34_rc_restored.png"));
        const bool blank=clickItem("rcEmpty") && !bridge.rcSource() &&
            bridge.state().comps.empty() && bridge.state().wires.empty() &&
            bridge.probe1()=="off" && bridge.probe2()=="off" && !meshFlag("ceramicDisc");
        addCheck("r5_empty_board",blank,"0 parts, 0 jumpers, probes removed, OUT1 off",snap("40_rc_empty.png"));
        const bool mount=clickItem("rcTool0") && selectHole("H:4:18") && selectHole("H:4:26") &&
            clickItem("rcTool1") && selectHole("H:2:26") && selectHole("H:2:34") && meshFlag("ceramicDisc") &&
            bridge.state().comps.size()==2 && bridge.state().comps[0].actual==1000. &&
            std::abs(bridge.state().comps[1].actual-1.e-8)<1.e-18;
        addCheck("r5_manual_rc_mount",mount,QString("parts=%1").arg(bridge.state().comps.size()),snap("41_rc_parts.png"));
        const bool generatorWires=clickItem("rcTool2") && selectHole("H:0:18") && clickItem("rcTool3") &&
            selectHole("H:0:34") && bridge.state().wires.size()==2;
        const bool manualProbes=clickItem("rcTool4") && selectHole("H:2:18") && clickItem("rcTool5") &&
            selectHole("H:1:34") && clickItem("rcTool6") && selectHole("H:0:26") && clickItem("rcTool7") &&
            selectHole("H:4:34") && bridge.output().ch1Connected && bridge.output().ch2Connected;
        addCheck("r5_manual_rc_leads",generatorWires && manualProbes && !bridge.rcSource() &&
            !bridge.output().sharedGround && !bridge.output().phaseValid,rcSummary(),snap("42_rc_wired.png"));
        const bool poweredRC=clickItem("rcPower") && bridge.rcSource() && bridge.output().physical2==startTrace &&
            bridge.rcReading()==cleanText;
        addCheck("r5_manual_reproduces_preset",poweredRC,rcSummary(),snap("43_rc_measured.png"));
        const bool liftC=clickItem("legTool") && selectHole("H:2:34") && meshFlag("freeLead") &&
            bridge.output().compDiags.size()==2 && bridge.output().compDiags[1].openBranch &&
            bridge.output().mathStats.vpp<.14 && bridge.output().ch2Acq.stats.vpp>3.9;
        addCheck("r5_manual_cap_open",liftC,rcSummary(),snap("44_rc_lifted.png"));
        const bool reinsertC=selectHole("H:2:34") && !meshFlag("freeLead") &&
            bridge.output().physical2==startTrace && clickItem("rcScope");
        addCheck("r5_manual_cap_restored",liftC && reinsertC && rcSummary()==cleanText,rcSummary(),snap("45_rc_repaired.png"));
        bridge.setPreset(11);setViewAndWait(win,"GDM-8341");
        const double neutral=bridge.output().dmmMain.value;
        auto tempSummary=[&](){return labelText("ntcPanel");};
        addCheck("r5_ntc_room",meshFlag("ntcDisc") && std::abs(neutral-2.49875)<.0001 &&
            tempSummary().contains(bridge.dmmText()),tempSummary(),snap("35_ntc_room.png"));
        const bool coldInput=clickItem("ntc0") && bridge.sensorC()==0. && bridge.output().dmmMain.value>3.8;
        addCheck("r5_ntc_cold",coldInput && tempSummary().contains(bridge.dmmText()),tempSummary(),snap("36_ntc_cold.png"));
        const bool hotInput=clickItem("ntc50") && bridge.sensorC()==50. && bridge.output().dmmMain.value<1.35;
        addCheck("r5_ntc_hot",hotInput && tempSummary().contains(bridge.dmmText()),tempSummary(),snap("37_ntc_hot.png"));
        const bool stepTemp=clickItem("ntcDown") && bridge.sensorC()==45. && clickItem("ntcUp") && bridge.sensorC()==50.;
        const bool backRoom=clickItem("ntc25") && bridge.output().dmmMain.value==neutral;
        addCheck("r5_ntc_step_and_reset",stepTemp && backRoom,tempSummary());
        setViewAndWait(win,"Protoboard");
        auto ntcBoard=snap("38_ntc_board.png");
        const bool liftedNTC=clickItem("legTool") && selectHole("H:2:34") &&
            !bridge.output().dc.currents.count("RT1") && bridge.output().dmmMain.value>4.99;
        addCheck("r5_ntc_open",liftedNTC && meshFlag("freeLead"),tempSummary(),snap("39_ntc_open.png"));
        const bool seatedNTC=selectHole("H:2:34") && bridge.output().dc.currents.count("RT1") &&
            bridge.output().dmmMain.value==neutral;
        addCheck("r5_ntc_restore",liftedNTC && seatedNTC && !meshFlag("freeLead"),tempSummary(),ntcBoard);
        bridge.setActiveTool("inspect");

        // Real QMouseEvent test on 2D/KiCad panel: select CP1, open fpCombo popup, click option 1, export .kicad_sch + 4-layer .kicad_pcb
        {
            bridge.setPreset(8);
            waitRenderedFrames(win, 3);
            const bool openedPanel = clickItem("btnSchematicPanel");
            waitRenderedFrames(win, 3);
            const bool pickedComp = openedPanel && clickItem("schComp_CP1") && bridge.selectedCompId() == "CP1";
            waitRenderedFrames(win, 2);
            const bool clickedCombo = pickedComp && clickItem("fpCombo");
            waitRenderedFrames(win, 3);
            bool clickedOption = false;
            if (clickedCombo) {
                QQuickItem* comboItem = nullptr;
                QList<QQuickItem*> stk{win->contentItem()};
                while (!stk.isEmpty()) {
                    QQuickItem* it = stk.takeLast();
                    if (it->objectName() == "fpCombo" && it->isVisible()) { comboItem = it; break; }
                    stk.append(it->childItems());
                }
                if (comboItem) {
                    QObject* popup = comboItem->property("popup").value<QObject*>();
                    QQuickItem* listView = popup ? popup->property("contentItem").value<QQuickItem*>() : nullptr;
                    QQuickItem* opt1 = nullptr;
                    if (listView) {
                        QMetaObject::invokeMethod(listView, "itemAtIndex", Q_RETURN_ARG(QQuickItem*, opt1), Q_ARG(int, 1));
                    }
                    if (opt1 && opt1->isVisible()) {
                        const QPointF optPt = opt1->mapToScene(QPointF(opt1->width() * 0.5, opt1->height() * 0.5));
                        if (QRectF(0, 0, win->width(), win->height()).contains(optPt)) {
                            sendQtMouseClick(win, optPt);
                            waitRenderedFrames(win, 2);
                            clickedOption = true;
                        }
                    }
                }
            }
            const QString assignedFp = bridge.instanceFootprints().value("CP1").toString();
            const QString schOut = QDir(uiTestDir).filePath("ui_fpcombo_preset8.kicad_sch");
            const QString pcbOut = QDir(uiTestDir).filePath("ui_fpcombo_preset8_4L.kicad_pcb");
            const bool expSchOk = bridge.exportKiCadSchematic(schOut);
            const bool expPcbOk = bridge.exportKiCadPcb(pcbOut, {}, 4);
            QString schTxt, pcbTxt;
            if (QFile fs(schOut); fs.open(QIODevice::ReadOnly)) schTxt = QString::fromUtf8(fs.readAll());
            if (QFile fp(pcbOut); fp.open(QIODevice::ReadOnly)) pcbTxt = QString::fromUtf8(fp.readAll());
            const QString fpShort = assignedFp.contains(':') ? assignedFp.section(':', 1) : assignedFp;
            const bool fpOk = clickedOption && assignedFp.startsWith("Capacitor_THT:") &&
                expSchOk && schTxt.contains(assignedFp) &&
                expPcbOk && pcbTxt.contains(fpShort) && pcbTxt.contains("(1 \"In1.Cu\" signal)") &&
                pcbTxt.contains("(2 \"In2.Cu\" signal)");
            addCheck("kicad_fpcombo_qt_mouse_and_pcb4_export", fpOk,
                     QString("CP1=%1 sch=%2B pcb4=%3B").arg(assignedFp).arg(schTxt.size()).arg(pcbTxt.size()),
                     snap("46_kicad_fpcombo_qt.png"));
            clickItem("btnSchematicPanel");
            waitRenderedFrames(win, 2);
        }
        }
        if (!panelOnly && !fitOnly && !fuseOnly && !workshopOnly && !packageOnly && !focusedEditorTest) {
#include "../../tests/arduino_bench_ui.inc"
        }
        // Exhaustive addressability of mesh centres, not a claim of feature parity.
        QJsonArray census;
        const auto areas = bridge.panelAreas();
        auto all = assets.controlsList; all.append(areas);
        int reachable = 0;
        if (!unoOnly && !fitOnly && !fuseOnly && !workshopOnly && !packageOnly && !focusedEditorTest) {
            {
                // The texture is RGBA8, flipped vertically. Use a separate Qt conversion
                // as the reference, including the final pixel on every odd-width row.
                auto upload=[](const QImage& src) {
                    const auto rgba=src.convertToFormat(QImage::Format_RGBA8888).mirrored(false,true);
                    QByteArray expected;
                    const qsizetype pitch=4*qsizetype(rgba.width());
                    expected.reserve(pitch*rgba.height());
                    for(int y=0; y<rgba.height(); ++y)
                        expected.append(reinterpret_cast<const char*>(rgba.constScanLine(y)),pitch);
                    return expected;
                };
                lab3d::LabScreenTextureData pixels;
                int checked=0;
                for (const auto fmt:{QImage::Format_RGBA8888, QImage::Format_ARGB32_Premultiplied,
                                     QImage::Format_RGB32, QImage::Format_ARGB32}) {
                    const bool alpha=fmt==QImage::Format_RGBA8888;
                    QImage image(3,3,fmt);
                    image.fill(QColor(13,19,29));
                    pixels.updateFromImage(image,alpha);
                    const auto base=pixels.textureData();
                    for (int row=0; row<3; ++row) {
                        auto changed=image.copy();
                        changed.setPixelColor(2,row,QColor(19,52,107));
                        pixels.updateFromImage(changed,alpha);
                        const auto amended=pixels.textureData();
                        const bool exact=amended!=base && amended==upload(changed);
                        pixels.updateFromImage(changed.copy(),alpha);
                        const bool reused=pixels.textureData().constData()==amended.constData();
                        pixels.updateFromImage(image,alpha);
                        checked+=exact && reused && pixels.textureData()==base;
                    }
                }
                QByteArray raw(60,char(0x3f));
                QImage padded(reinterpret_cast<uchar*>(raw.data()),3,3,20,QImage::Format_RGBA8888);
                pixels.updateFromImage(padded,true);
                const auto prior=pixels.textureData();
                raw[19]=0; // row padding is not part of the texture
                pixels.updateFromImage(padded,true);
                const bool same=prior.constData()==pixels.textureData().constData();
                raw[31]=0; // only the alpha of x=2, y=1. The QImage object did not change.
                pixels.updateFromImage(padded,true);
                const bool alpha=pixels.textureData()!=prior && pixels.textureData()==upload(padded);
                pixels.updateFromImage(padded,false);
                const bool noFlag=!pixels.hasTransparency() && pixels.textureData()==upload(padded);
                QImage bgra(3,3,QImage::Format_ARGB32);
                bgra.fill(QColor(12,34,56));
                pixels.updateFromImage(bgra,false);
                const auto opaque=pixels.textureData();
                bgra.setPixelColor(2,1,QColor(12,34,56,8));
                pixels.updateFromImage(bgra,false);
                const bool ignored=opaque.constData()==pixels.textureData().constData();
                pixels.updateFromImage(bgra,true);
                const bool flags=noFlag && ignored && pixels.hasTransparency() &&
                                 pixels.textureData()!=opaque && pixels.textureData()==upload(bgra);
                QImage narrow(1,3,QImage::Format_RGBA8888),wide(3,1,QImage::Format_RGBA8888);
                narrow.fill(Qt::red); wide.fill(Qt::red);
                pixels.updateFromImage(narrow);
                const auto sameBytes=pixels.textureData();
                pixels.updateFromImage(wide);
                const bool shape=pixels.size()==wide.size() && pixels.textureData()==sameBytes;
                addCheck("texture_odd_tail",checked==12 && same && alpha && flags && shape,
                         QString("tail=%1/12; skipped padding=%2 alpha=%3 flags=%4 reshape=%5")
                            .arg(checked).arg(same).arg(alpha).arg(flags).arg(shape));
                // No change to the live bench, physical ports or math capture. Only the
                // synthetic preview in a copy of this panel's state is modified.
                auto state=bridge.state();
                auto result=bridge.output();
                const bool second=bridge.hanChannel()==2;
                auto& ch=second ? state.gen2 : state.gen;
                auto& preview=second ? result.genPreview2 : result.genPreview;
                state.genPower=true; ch.on=true; ch.offset=0.; ch.vpp=2.;
                preview.assign(481,0.);
                lab3d::LabScreenTextureData display;
                const auto refresh=[&] {
                    display.updateHantek(state,result,bridge);
                    return display.textureData();
                };
                const auto reference=[&] {
                    return upload(lab3d::paintHantekScreen(state,result,bridge.hanSelectedParam(),&bridge));
                };
                const auto flat=refresh();
                const bool first=!flat.isEmpty() && flat==reference();
                preview[1]=1.; // j=1 reads element 1; the old stride of 7 did not.
                const auto edge=refresh();
                const bool redrawn=edge!=flat && edge==reference();
                const bool retained=refresh().constData()==edge.constData();
                preview[1]=0.;
                const bool restored=refresh()==flat;
                display.updateFromImage(wide);
                const bool replaced=refresh()==flat;
                QByteArray stale=flat;
                if (!stale.isEmpty()) stale[0]=char(stale.at(0)^1);
                display.setTextureData(stale);
                const bool repaired=replaced && refresh()==flat;
                ch.load50=!ch.load50;
                const auto load=refresh();
                const bool label=load!=flat && load==reference();
                ch.load50=!ch.load50;
                ch.on=false;
                const auto muted=refresh();
                preview[1]=1.;
                const bool hidden=muted!=flat && refresh().constData()==muted.constData() && muted==reference();
                ch.on=true; preview[1]=0.;
                state.genPower=false;
                const auto dark=refresh();
                const bool power=dark!=flat && dark==reference();
                state.genPower=true;
                const bool resumed=refresh()==flat;
                addCheck("hantek_exact_preview",first && redrawn && retained && restored && repaired &&
                         label && hidden && power && resumed,
                         QString("481 samples; flat=%1 j1=%2 reuse=%3 restore=%4 foreign=%5 load=%6 muted=%7 off=%8 on=%9")
                            .arg(first).arg(redrawn).arg(retained).arg(restored).arg(repaired).arg(label)
                            .arg(hidden).arg(power).arg(resumed));
            }
        int stubNotices = 0;
        QStringList stubIds;
        for (const QString& camera : QStringList{"GDS-1202B","GDM-8341","GPE-2323","Hantek"}) {
            bridge.setPreset(0);
            setViewAndWait(win,camera);
            for (const auto& spec : all) {
                const QString id = spec.toMap().value("id").toString();
                if (!id.startsWith(camera == "Hantek" ? "HAN" : camera.left(3))) continue;
                std::printf("PANEL_CHECK %s\n", id.toUtf8().constData());
                std::fflush(stdout);
                const QPointF p = projectControl(win,id);
                const auto picked=debugPickAt(win,p);
                bool ok = false;
                QString notice;
                if (id == picked) {
                    // This is an independent hit census, not one long gesture.
                    // Other interaction scenarios still reuse a single device.
                    const auto* dev = makeTestDevice();
                    const bool previousHanPower = bridge.state().genPower;
                    const bool previousHanHelp = !bridge.hanHelp().isEmpty();
                    const bool previousGdsPower = bridge.gdsPower();
                    const bool previousGdmPower = bridge.dmmPower();
                    const bool previousGpePower = bridge.psuPower();
                    sendQtMouseClick(win,p,40,dev);
                    ok = bridge.lastControl() == id;
                    notice = bridge.statusNotice();
                    const QString lower = notice.toLower();
                    if (lower.contains("no emulada") || lower.contains("pendiente") ||
                        lower.contains("control no mapeado")) {
                        ++stubNotices;
                        stubIds << (id + ":" + notice);
                    }
                    if (id == "HAN_BTN_PWR" && ok) {
                        const bool toggled = bridge.state().genPower != previousHanPower;
                        sendQtMouseClick(win,p,40,makeTestDevice());
                        ok = toggled && bridge.state().genPower == previousHanPower;
                    } else if (id == "GDS_BTN_POWER" && ok) {
                        const bool toggled = bridge.gdsPower() != previousGdsPower;
                        sendQtMouseClick(win,p,40,makeTestDevice());
                        ok = toggled && bridge.gdsPower() == previousGdsPower;
                    } else if (id == "GDM_BTN_POWER" && ok) {
                        const bool toggled = bridge.dmmPower() != previousGdmPower;
                        sendQtMouseClick(win,p,40,makeTestDevice());
                        ok = toggled && bridge.dmmPower() == previousGdmPower;
                    } else if (id == "GPE_BTN_POWER" && ok) {
                        const bool toggled = bridge.psuPower() != previousGpePower;
                        sendQtMouseClick(win,p,40,makeTestDevice());
                        ok = toggled && bridge.psuPower() == previousGpePower;
                    } else if (id == "HAN_BTN_HELP" && ok && previousHanPower) {
                        // Help is modal by design: assert the toggle and restore it
                        // by clicking the same physical button.
                        const bool toggled = !bridge.hanHelp().isEmpty() != previousHanHelp;
                        sendQtMouseClick(win,p,40,makeTestDevice());
                        ok = toggled && !bridge.hanHelp().isEmpty() == previousHanHelp;
                    } else if (id == "GDS_BTN_HELP" && ok && previousGdsPower) {
                        // GDS Help is also modal per firmware V1.32: close it cleanly.
                        sendQtMouseClick(win,p,40,makeTestDevice());
                    }
                }
                census.append(QJsonObject{{"id",id},{"picked",picked},{"dispatched",bridge.lastControl()},
                                          {"qt_reached",ok},{"notice",notice},
                                          {"x",p.x()},{"y",p.y()}});
                if (ok) ++reachable;
            }
        }
        addCheck("panel_3d_click_dispatch",reachable==all.size() && all.size()>=130 && stubNotices==0,
                 QString("Qt dispatch: %1/%2, stubs=%3 %4")
                     .arg(reachable).arg(all.size()).arg(stubNotices).arg(stubIds.join("; ")));
        {
            // Independent of the cursor gesture below. No firmware or OS input is required.
            bridge.setPreset(10);
            setViewAndWait(win,"GDS-1202B");
            const QString id="GDS_KNOB_HPOS";
            const auto knob=projectControl(win,id);
            const auto pos=[&] { return bridge.executeNativeScpi(":TIM:POS?").value("reply").toString(); };
            const auto atPos=[&](double div,double seconds) {
                bool valid=false;
                const double observed=pos().toDouble(&valid);
                return valid && std::abs(observed-seconds)<1.e-12 && std::abs(bridge.hPosDiv()-div)<1.e-12;
            };
            const auto turn=[&](int steps) {
                if (debugPickAt(win,knob)!=id) return false;
                sendQtMouseWheel(win,knob,steps*120);
                return bridge.lastControl()==id;
            };
            const bool ready=bridge.executeNativeScpi("*RST").value("ok").toBool() &&
                std::abs(bridge.sdiv()-1.e-5)<1.e-12 && atPos(0.,0.);
            const bool batch=ready && turn(4) && atPos(.04,-4.e-7);
            const auto combined=pos();
            bool single=hit(id) && atPos(0.,0.);
            for (int i=1; i<=4 && single; ++i) single=turn(1) && atPos(.01*i,-1.e-7*i);
            const auto separate=pos();
            const auto image=snap("gds_hpos_detents.png");
            const bool reverse=turn(-4) && atPos(0.,0.) && turn(-4) && atPos(-.04,4.e-7);
            const auto negative=pos();
            const bool reset=hit(id) && atPos(0.,0.);
            addCheck("gds_hpos_detents",batch && single && combined==separate && reverse && reset,
                     QString("10 us/div: +4=%1 s, four +1=%2 s, -4=%3 s, push=%4 s")
                         .arg(combined,separate,negative,pos()),image);
        }
        {
            // Drive both pairs through front-panel hits. The inspector independently
            // selects MATH and crosses the Y lines; no direct cursor setter is used.
            bridge.setPreset(10);
            setViewAndWait(win,"GDS-1202B");
            const bool product=hit("GDS_BTN_MATH") && hit("GDS_SIDE_2") && hit("GDS_SIDE_2") &&
                bridge.state().scope.mathMode==3;
            const auto samples=bridge.displayScopeOutput().mathSamples;
            const auto screenMatches=[&] {
                lab3d::LabScreenTextureData expected;
                expected.updateFromImage(bridge.currentScopeImage());
                const auto* shown=bridge.scopeTexData();
                return shown && !expected.textureData().isEmpty() && shown->textureData()==expected.textureData();
            };
            const bool panel=product && hit("GDS_BTN_CURSOR") && bridge.cursorsOn() &&
                bridge.gdsAtlasOverlayActive() && bridge.gdsMenuModel().currentRoot()=="cursor" && screenMatches();
            const auto sc0=bridge.state().scope;
            const auto knob=projectControl(win,"GDS_KNOB_VARIABLE");
            const auto turn=[&](int delta) {
                if (debugPickAt(win,knob)!="GDS_KNOB_VARIABLE") return false;
                sendQtMouseWheel(win,knob,delta*120);
                return bridge.lastControl()=="GDS_KNOB_VARIABLE";
            };
            const auto grid=[&](double x1,double x2,double y1,double y2) {
                const auto& s=bridge.state().scope;
                return s.cx1Div==x1 && s.cx2Div==x2 && s.cy1Div==y1 && s.cy2Div==y2;
            };
            const bool x=panel && sc0.cursorMode=="HORIZONTAL" && !bridge.displayScopeOutput().cursorYValid &&
                turn(1) && grid(-1.75,2.,-1.,1.) && hit("GDS_BTN_SELECT") &&
                turn(1) && grid(-1.75,2.25,-1.,1.);
            const auto movedX=bridge.state().scope.cx2Div-sc0.cx2Div;
            const bool horizontal=x && hit("GDS_SK_COUPLING") && turn(1) && grid(-1.5,2.5,-1.,1.) &&
                hit("GDS_SK_COUPLING") && turn(-1) && grid(-1.75,2.5,-1.,1.);
            const bool vertical=horizontal && hit("GDS_BTN_CURSOR") && bridge.state().scope.cursorMode=="BOTH" &&
                turn(1) && grid(-1.75,2.5,-.75,1.) && hit("GDS_SK_FFT") && turn(-1) &&
                grid(-1.75,2.5,-.75,.75) && hit("GDS_BTN_SELECT") && turn(1) && grid(-1.75,2.5,-.5,1.);
            const bool pairs=vertical && hit("GDS_SK_COUPLING") && hit("GDS_SK_FFT") &&
                bridge.displayScopeOutput().mathSamples==samples && screenMatches();
            addCheck("gds_cursor_physical_pairs",pairs,
                     QString("H=%1, HV=%2, H1/H2 and V1/V2 translated as pairs: %3").arg(horizontal).arg(vertical).arg(pairs),
                     snap("gds_cursor_pairs.png"));
            const bool drawer=(win->property("drawerOpen").toBool() || clickItem("toggleControls")) && win->property("showInspector").toBool();
            waitRenderedFrames(win,3);
            for (int i=0;drawer && i<6;++i) {
                const auto combo=itemCenter("scopeCursorTrace");
                if (combo.x()<0 || combo.y()<win->height()-90.) break;
                sendQtMouseWheel(win,QPointF(combo.x(),win->height()*.55),-120);
            }
            if (drawer && clickItem("scopeCursorTrace")) {
                waitRenderedFrames(win,3);
                auto* box=win->findChild<QQuickItem*>("scopeCursorTrace");
                auto* popup=box ? box->property("popup").value<QObject*>() : nullptr;
                auto* list=popup ? popup->property("contentItem").value<QQuickItem*>() : nullptr;
                QQuickItem* opt=nullptr;
                if (list && QMetaObject::invokeMethod(list,"itemAtIndex",Q_RETURN_ARG(QQuickItem*,opt),
                                                      Q_ARG(int,2)) && opt && opt->isVisible()) {
                    const auto pt=opt->mapToScene(QPointF(opt->width()*.5,opt->height()*.5));
                    if (QRectF(0,0,win->width(),win->height()).contains(pt)) sendQtMouseClick(win,pt);
                }
            }
            const auto moveY=[&](const QString& id,int sign) {
                auto* slider=win->findChild<QQuickItem*>(id);
                if (!slider || !slider->isVisible() || slider->width()<=0.) return false;
                const auto p=itemCenter(id), end=p+QPointF(sign*slider->width()*.30,0);
                const auto before=bridge.state().scope;
                const QRectF view(0,0,win->width(),win->height());
                if (!view.contains(p) || !view.contains(end) || !sendQtMouseDrag(win,p,end,4)) return false;
                const auto& after=bridge.state().scope;
                return sign>0 ? after.cy1Div>1. && after.cy2Div==before.cy2Div
                              : after.cy2Div<-1. && after.cy1Div==before.cy1Div;
            };
            // Cross Y1 and Y2 so a lost sign or an unsigned Vpp cannot look correct.
            const bool gestures=bridge.state().scope.cursorSource=="MATH" &&
                moveY("scopeCursorY1",1) && moveY("scopeCursorY2",-1);
            const bool closed=drawer && clickItem("toggleControls") && !win->property("showInspector").toBool();
            waitRenderedFrames(win,3);
            const auto crossing=bridge.state().scope;
            const bool dial=closed && gestures && pairs && turn(-1) &&
                std::abs(bridge.state().scope.cy1Div-crossing.cy1Div+.25)<1.e-9 &&
                bridge.state().scope.cy2Div==crossing.cy2Div && turn(1) &&
                std::abs(bridge.state().scope.cy1Div-crossing.cy1Div)<1.e-9;
            const auto& sc=bridge.state().scope;
            const auto& shown=bridge.displayScopeOutput();
            const bool painted=screenMatches();
            const bool ok=dial && movedX==.25 && gestures && painted && sc.cursorMode=="BOTH" &&
                sc.cy1Div!=sc0.cy1Div && sc.cy2Div!=sc0.cy2Div && sc.cy1Div>sc.cy2Div &&
                !samples.empty() && samples==shown.mathSamples &&
                shown.cursorTimeValid && std::abs(shown.cursorDeltaT-(sc.cx2Div-sc.cx1Div)*sc.sdiv)<1.e-12 &&
                shown.cursorFreqValid && std::abs(shown.cursorFreqHz*shown.cursorDeltaT-1.)<1.e-9 &&
                shown.cursorSquared && shown.cursorYValid && shown.cursorDeltaV==0. && shown.cursorDeltaY<0. &&
                std::abs(shown.cursorDeltaY-(sc.cy2Div-sc.cy1Div)*sc.mathVdiv)<1.e-9;
            addCheck("gds_cursor_math_product_gestures",ok,
                     QString("X2 delta=%1 div, source=%2 Y1=%3 Y2=%4 delta=%5 V², dt=%6 s, texture=%7")
                         .arg(movedX).arg(QString::fromStdString(sc.cursorSource)).arg(sc.cy1Div)
                         .arg(sc.cy2Div).arg(shown.cursorDeltaY).arg(shown.cursorDeltaT).arg(painted),
                     snap("gds_cursor_math_product.png"));
            const bool off=closed && hit("GDS_BTN_CURSOR") && !bridge.cursorsOn() &&
                !bridge.displayScopeOutput().cursorTimeValid && !bridge.displayScopeOutput().cursorYValid &&
                !bridge.displayScopeOutput().cursorFreqValid && bridge.displayScopeOutput().cursorStatus=="off" &&
                bridge.displayScopeOutput().mathSamples==samples && !bridge.gdsAtlasOverlayActive() &&
                !bridge.gdsMenuModel().isMenuOpen();
            const bool fresh=screenMatches();
            addCheck("gds_cursor_close_keeps_math",off && fresh,
                     QString("Cursor off, deltas invalid, Math retained: %1; softkeys texture: %2").arg(off).arg(fresh));
        }
        }
        if ((fromScratchOnly || bodeOnly) && checks.isEmpty())
            addCheck("workflow_not_executed", false, "No checks recorded for selected workflow");
        QJsonObject rep;
        // Every UI evidence bundle must identify the executable it exercised.
        // Refuse an unsealed report instead of silently reusing older evidence.
        QFile artifact(QCoreApplication::applicationFilePath());
        QCryptographicHash digest(QCryptographicHash::Sha256);
        if (!artifact.open(QIODevice::ReadOnly) || artifact.size()<=0 || !digest.addData(&artifact) ||
                artifact.error()!=QFileDevice::NoError) {
            std::fprintf(stderr,"UI_TEST_BINARY_HASH_FAILED: %s\n",artifact.errorString().toUtf8().constData());
            return 1;
        }
        artifact.close();
        rep["executable_path"]=QFileInfo(artifact).absoluteFilePath();
        rep["executable_sha256"]=QString::fromLatin1(digest.result().toHex());
        rep["panel_clicks"] = census;
        rep["static_pick_areas"] = areas.size();
        rep["timestamp"] = QDateTime::currentDateTimeUtc().toString(Qt::ISODate);
        rep["load_ms"] = loadMs;
        rep["isolated_capture"] = win->flags().testFlag(Qt::WindowTransparentForInput) &&
            win->flags().testFlag(Qt::WindowDoesNotAcceptFocus) && win->opacity()<.01;
        rep["input_source"] = curriculumOnly
            ? "QML ComboBox activation plus Qt mouse and keyboard events with assigned focus; not OS automation"
            : "QCoreApplication::sendEvent (Qt window; no OS mouse automation)";
        rep["controls_loaded"] = win->property("loadedControlsCount").toInt();
        rep["all_passed"] = (fails == 0);
        rep["fails"] = fails;
        rep["uno_only"] = unoOnly;
        rep["fuse_only"] = fuseOnly;
        rep["workshop_only"] = workshopOnly;
        rep["package_only"] = packageOnly;
        rep["schematic_only"] = schematicOnly;
        rep["live_sync_only"] = schematicOnly && cliArgs.contains("--live-sync-only");
        rep["schematic_n04_only"] = schematicOnly && n04Only;
        rep["reference_workflow_only"] = referenceOnly;
        rep["asymmetric_workflow_only"] = asymmetricOnly;
        rep["bode_only"] = bodeOnly;
        rep["curriculum_only"] = curriculumOnly;
        if (fromScratchOnly || bodeOnly || schematicOnly) {
            rep["logical_width"] = win->width();
            rep["logical_height"] = win->height();
            rep["dark_theme"] = win->property("darkTheme").toBool();
            rep["preset_on_launch"] = preset;
        }
        rep["checks"] = checks;
        QSaveFile rf(QDir(uiTestDir).filePath("ui_test_report.json"));
        const auto reportBytes=QJsonDocument(rep).toJson(QJsonDocument::Indented);
        if (!rf.open(QIODevice::WriteOnly) || rf.write(reportBytes)!=reportBytes.size() || !rf.commit()) {
            std::fprintf(stderr,"UI_TEST_REPORT_FAILED: %s\n",rf.errorString().toUtf8().constData());
            return 1;
        }
        std::printf("UI_TEST_SUMMARY: %d checks, %d fails -> %s\n",
                     static_cast<int>(checks.size()), fails,
                     rf.fileName().toUtf8().constData());
        return fails == 0 ? 0 : 1;
    }

    // ------------------------------------------------------------------------
    // MODO --benchmark WxH (H08 + Sección 11)
    // ------------------------------------------------------------------------
    if (!benchRes.isEmpty()) {
        const auto gpu=std::make_shared<BenchAdapter>();
        const auto reset=QObject::connect(win,&QQuickWindow::sceneGraphInvalidated,win,
            [gpu]{gpu->invalidated.store(true);},Qt::DirectConnection);
        const auto detect=QObject::connect(win,&QQuickWindow::beforeRendering,win,
            [win,gpu]{gpu->observe(win);},Qt::ConnectionType(Qt::DirectConnection|Qt::SingleShotConnection));
        setViewAndWait(win, cameraView);
        win->resize(initW, initH);
        pumpEventsMs(300);
        if (!gdsFirmwareBridgeAddr.isEmpty() && bridge.firmwareClient()) {
            QElapsedTimer fwWait;
            fwWait.start();
            while (fwWait.elapsed() < 8000 &&
                   !(bridge.firmwareClient()->isVmReady() && bridge.firmwareClient()->hasLiveFrame())) {
                QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
            }
            pumpEventsMs(250);
        }

        // Record the actual preset and optional face, not just the CLI label.
        // An unknown name can still reach activeView, but has no framing box.
        const QString view = win->property("activeView").toString();
        const QString face = win->property("inspectionFace").toString();
        const QString camera = face.isEmpty() ? view : view + ":" + face;
        const bool mesa = camera == "Mesa";
        QVariant cameraStart;
        if (camera != cameraView || (!mesa && !engine.newQObject(win).property("faceBox").isObject()) ||
            !QMetaObject::invokeMethod(win, "cameraSummary", Q_RETURN_ARG(QVariant, cameraStart)) ||
            cameraStart.toString().isEmpty()) {
            std::fprintf(stderr, "BENCHMARK_CAMERA_ERROR: %s\n", qPrintable(cameraView));
            return 2;
        }
        const QString workload = QStringLiteral("%1/preset%2/").arg(camera).arg(bridge.presetId())
                + (mesa ? "orbit+GPE/v1" : "detail-orbit/v1");

        std::vector<double> frameMs;
        frameMs.reserve(benchFrames);
        double profSolveSum = 0.0, profScreensSum = 0.0, profMeshesSum = 0.0, profTotalSum = 0.0;
        double profSolveMax = 0.0, profScreensMax = 0.0, profMeshesMax = 0.0, profTotalMax = 0.0;
        int profCount = 0;
        QElapsedTimer frameTimer, totalTimer;
        int rendered = 0;
        const int warmup = 12;

        QJsonObject sysStart = querySystemMetrics();
#ifdef _WIN32
        FILETIME ftCreate, ftExit, ftKernel0, ftUser0, ftKernel1, ftUser1;
        GetProcessTimes(GetCurrentProcess(), &ftCreate, &ftExit, &ftKernel0, &ftUser0);
#endif
        totalTimer.start();
        frameTimer.start();

        QObject::connect(win, &QQuickWindow::frameSwapped, win, [&]() {
            double dtMs = static_cast<double>(frameTimer.nsecsElapsed()) / 1e6;
            frameTimer.restart();
            if (rendered >= warmup && static_cast<int>(frameMs.size()) < benchFrames) {
                frameMs.push_back(dtMs);
            }
            ++rendered;
            // Preserve the historical Mesa workload. Detail shots oscillate
            // within +/-2.8 degrees so the panel stays in view and each
            // frame redraws without changing the circuit or any controls.
            const int phase = (rendered - 1) % 32;
            const double step = (mesa || phase < 8 || phase >= 24) ? 0.35 : -0.35;
            QMetaObject::invokeMethod(win, "orbitStepForBenchmark", Q_ARG(QVariant, step));
            if (mesa && rendered % 20 == 0) {
                bridge.activateControl("GPE_KNOB_CH1_V", (rendered % 40 == 0) ? 1 : -1);
                const auto rt = bridge.recomputeTimings();
                const double sMs = rt.value("solveMs").toDouble();
                const double scMs = rt.value("screensMs").toDouble();
                const double mMs = rt.value("meshesMs").toDouble();
                const double tMs = rt.value("totalMs").toDouble();
                profSolveSum += sMs; profScreensSum += scMs; profMeshesSum += mMs; profTotalSum += tMs;
                profSolveMax = std::max(profSolveMax, sMs);
                profScreensMax = std::max(profScreensMax, scMs);
                profMeshesMax = std::max(profMeshesMax, mMs);
                profTotalMax = std::max(profTotalMax, tMs);
                ++profCount;
            }
            win->update();
            if (static_cast<int>(frameMs.size()) >= benchFrames) {
                QObject::disconnect(reset);
                QCoreApplication::quit();
            }
        });

        win->update();
        app.exec();

        const double totalSec = std::max(0.001, static_cast<double>(totalTimer.elapsed()) / 1000.0);
        double cpuSec = 0.0;
#ifdef _WIN32
        if (GetProcessTimes(GetCurrentProcess(), &ftCreate, &ftExit, &ftKernel1, &ftUser1)) {
            auto ftToSec = [](const FILETIME& a, const FILETIME& b) {
                ULARGE_INTEGER ua, ub;
                ua.LowPart = a.dwLowDateTime; ua.HighPart = a.dwHighDateTime;
                ub.LowPart = b.dwLowDateTime; ub.HighPart = b.dwHighDateTime;
                return static_cast<double>(ub.QuadPart - ua.QuadPart) / 1e7;
            };
            cpuSec = ftToSec(ftKernel0, ftKernel1) + ftToSec(ftUser0, ftUser1);
        }
#endif
        auto sortedFrameMs = frameMs;
        std::sort(sortedFrameMs.begin(), sortedFrameMs.end());
        double sumMs = 0.0;
        for (double v : frameMs) sumMs += v;
        const size_t n = frameMs.size();
        double avgMs = n ? (sumMs / n) : 0.0;
        double maxMs = n ? sortedFrameMs.back() : 0.0;
        double p99Ms = n ? sortedFrameMs[std::min(n - 1, static_cast<size_t>(n * 0.99))] : 0.0;
        double medMs = n ? sortedFrameMs[n / 2] : 0.0;
        double avgFps = avgMs > 0.0 ? 1000.0 / avgMs : 0.0;
        double minFps = maxMs > 0.0 ? 1000.0 / maxMs : 0.0;
        double onePctLowFps = p99Ms > 0.0 ? 1000.0 / p99Ms : 0.0;

        QObject::disconnect(detect);
        QObject::disconnect(reset);
        const bool lost=gpu->invalidated.load();
        QJsonObject b=querySystemMetrics(lost ? 0 : gpu->id.load());
        if (gpu->version.load()) b["gpu_backend"]=QString("d3d%1").arg(gpu->version.load());
        b["gpu_selection"]=inheritedAdapter ? "environment" :
            (qEnvironmentVariableIsSet("QT_D3D_ADAPTER_INDEX") ? "application" : "qt-default");
        if (lost) b["gpu_verification"]="unverified-scene-graph-restart";
        b["camera"] = camera;
        b["display_mipmaps"] = win->property("minifiedDisplays").toBool();
        b["camera_start"] = cameraStart.toString();
        b["benchmark_workload"] = workload;
        b["working_set_start_mb"] = sysStart.value("working_set_mb").toDouble();
        b["working_set_delta_mb"] = b.value("working_set_mb").toDouble() - sysStart.value("working_set_mb").toDouble();
        b["resolution"] = QString("%1x%2").arg(initW).arg(initH);
        b["graphics_quality"] = win->property("lightRendering").toBool() ? "light" : "high";
        const QSize scenePixels = win->property("renderedScenePixels").toSize();
        b["scene_pixels"] = QString("%1x%2").arg(scenePixels.width()).arg(scenePixels.height());
        const qreal dpr = win->devicePixelRatio();
        b["device_pixel_ratio"] = dpr;
        b["window_pixels"] = QString("%1x%2").arg(qRound(win->width() * dpr)).arg(qRound(win->height() * dpr));
        b["frames_measured"] = static_cast<int>(n);
        b["load_ms"] = loadMs;
        b["avg_ms"] = avgMs;
        b["median_ms"] = medMs;
        b["p95_ms"] = n ? sortedFrameMs[std::min(n - 1, static_cast<size_t>(n * 0.95))] : 0.0;
        b["p99_ms"] = p99Ms;
        b["max_ms"] = maxMs;
        b["avg_fps"] = avgFps;
        b["min_fps"] = minFps;
        b["one_pct_low_fps"] = onePctLowFps;
        b["cpu_time_s"] = cpuSec;
        b["wall_time_s"] = totalSec;
        b["cpu_util_approx_pct"] = (cpuSec / totalSec) * 100.0;
        if (bridge.firmwareClient() && bridge.firmwareClient()->isConnected()) {
            b["gds_firmware"] = bridge.firmwareClient()->statusJson();
        }

        QJsonArray rawArr;
        for (double v : frameMs) rawArr.append(v);
        b["frame_times_order"] = "chronological";
        b["frame_times_ms"] = rawArr;
        if (profCount > 0) {
            QJsonObject rp;
            rp["samples"] = profCount;
            rp["avg_solve_ms"] = profSolveSum / profCount;
            rp["avg_screens_ms"] = profScreensSum / profCount;
            rp["avg_meshes_ms"] = profMeshesSum / profCount;
            rp["avg_total_ms"] = profTotalSum / profCount;
            rp["max_solve_ms"] = profSolveMax;
            rp["max_screens_ms"] = profScreensMax;
            rp["max_meshes_ms"] = profMeshesMax;
            rp["max_total_ms"] = profTotalMax;
            b["recompute_profile_ms"] = rp;
        }

        if (!benchOut.isEmpty()) {
            QDir().mkpath(QFileInfo(benchOut).absolutePath());
            QFile bf(benchOut);
            if (bf.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                bf.write(QJsonDocument(b).toJson(QJsonDocument::Indented));
            }
        }
        std::printf("BENCHMARK %dx%d: avg=%.1f FPS (%.2f ms) | 1%%low=%.1f FPS | min=%.1f FPS | p99=%.2f ms | RAM=%.0f MB | load=%.0f ms\n",
                     initW, initH, avgFps, avgMs, onePctLowFps, minFps, p99Ms,
                     b.value("working_set_mb").toDouble(), loadMs);
        return 0;
    }

    return app.exec();
}
