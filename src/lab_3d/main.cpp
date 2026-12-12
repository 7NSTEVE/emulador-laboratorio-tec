#include "AiAgentManager.h"
#include "LabBridge.h"
#include "LiveControlServer.h"
#include "ManifestLoader.h"
#include "ai/secret_vault.h"
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QSaveFile>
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
#include <QQuickWindow>
#include <QQuickItem>
#include <QTimer>
#include <QUrl>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <psapi.h>
#include <dxgi1_4.h>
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
const QPointingDevice* testDevice() {
    static auto* device = new QPointingDevice("Lab3D Qt test", 0x51414744,
        QInputDevice::DeviceType::Mouse, QPointingDevice::PointerType::Generic,
        QInputDevice::Capability::Position | QInputDevice::Capability::Scroll,
        1, 3, "Lab3D-test", {}, QCoreApplication::instance());
    return device;
}

void sendQtMouseClick(QQuickWindow* win, const QPointF& pt, int pressMs = 40) {
    const quint64 ts = static_cast<quint64>(QDateTime::currentMSecsSinceEpoch());
    const QPointF glob = win->mapToGlobal(pt);
    const QPointingDevice* dev = testDevice();
    QMouseEvent press(QEvent::MouseButtonPress, pt, pt, glob, Qt::LeftButton, Qt::LeftButton, Qt::NoModifier, dev);
    press.setTimestamp(ts);
    QMouseEvent rel(QEvent::MouseButtonRelease, pt, pt, glob, Qt::LeftButton, Qt::NoButton, Qt::NoModifier, dev);
    rel.setTimestamp(ts + pressMs);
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

QJsonObject querySystemMetrics() {
    QJsonObject m;
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS_EX pmc{};
    if (GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pmc), sizeof(pmc))) {
        m["working_set_mb"] = static_cast<double>(pmc.WorkingSetSize) / (1024.0 * 1024.0);
        m["private_mb"] = static_cast<double>(pmc.PrivateUsage) / (1024.0 * 1024.0);
    }
    IDXGIFactory4* factory = nullptr;
    if (SUCCEEDED(CreateDXGIFactory1(__uuidof(IDXGIFactory4), reinterpret_cast<void**>(&factory))) && factory) {
        QJsonArray adapters;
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
                    ad3->Release();
                }
                const int activeIdx = qEnvironmentVariableIsSet("QT_D3D_ADAPTER_INDEX")
                    ? qEnvironmentVariableIntValue("QT_D3D_ADAPTER_INDEX")
                    : 0;
                if (static_cast<int>(idx) == activeIdx) {
                    m["active_dxgi_adapter_index"] = activeIdx;
                    m["gpu_name"] = ao.value("name");
                    m["gpu_vram_mb"] = ao.value("dedicated_vram_mb");
                    if (ao.contains("used_vram_mb")) m["gpu_used_vram_mb"] = ao.value("used_vram_mb");
                }
                adapters.append(ao);
            }
            ad->Release();
        }
        m["dxgi_adapters"] = adapters;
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
    selectBestDxgiAdapter();
    QGuiApplication app(argc, argv);
    app.setApplicationName("Emulador Laboratorio TEC EL-2110 3D");
    QQuickStyle::setStyle("Basic");

    int preset = 0;
    QString inputDir, probe, dmmProbes, shotPath, explicitAssets, uiTestDir, benchRes, benchOut, shotSize;
    QString cameraView = "Mesa";
    bool dark = false, panelOnly = false;
    bool drawerOpen = true;
    bool enableControlServer = true;
    int controlPort = 18421;
    bool useMemoryVault = false;
    QString aiConfigPath;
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
        else if (a == "--ui-test" && i + 1 < cliArgs.size()) uiTestDir = cliArgs[++i];
        else if (a == "--benchmark" && i + 1 < cliArgs.size()) benchRes = cliArgs[++i];
        else if (a == "--frames" && i + 1 < cliArgs.size()) benchFrames = std::max(30, cliArgs[++i].toInt());
        else if (a == "--bench-out" && i + 1 < cliArgs.size()) benchOut = cliArgs[++i];
        else if (a == "--control-port" && i + 1 < cliArgs.size()) controlPort = std::max(0, std::min(65535, cliArgs[++i].toInt()));
        else if (a == "--no-control-server") enableControlServer = false;
        else if (a == "--ai-config" && i + 1 < cliArgs.size()) aiConfigPath = cliArgs[++i];
        else if (a == "--ai-memory-vault") useMemoryVault = true;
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

    lab3d::LabScreenTextureData boardLegend;
    boardLegend.updateFromImage(lab3d::paintBoardLegend(assets.breadboard), true);
    lab3d::LabScreenTextureData genLegend;
    genLegend.updateFromImage(lab3d::paintGeneratorLegends(), true);
    lab3d::LabScreenTextureData benchShadow;
    benchShadow.updateFromImage(lab3d::paintBenchShadows(), true);
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty("generatorLegendData", &genLegend);
    engine.rootContext()->setContextProperty("benchShadowData", &benchShadow);
    engine.rootContext()->setContextProperty("boardLegendData", &boardLegend);
    engine.addImageProvider("labscreens", new lab3d::LabScreenProvider(&bridge));
    engine.rootContext()->setContextProperty("bridge", &bridge);
    engine.rootContext()->setContextProperty("liveMcp", &liveMcp);
    engine.rootContext()->setContextProperty("scopeTexData", bridge.scopeTexData());
    engine.rootContext()->setContextProperty("dmmTexData", bridge.dmmTexData());
    engine.rootContext()->setContextProperty("hantekTexData", bridge.hantekTexData());
    engine.rootContext()->setContextProperty("psuTexData", bridge.psuTexData());
    engine.rootContext()->setContextProperty("sceneGlbUrl", QUrl::fromLocalFile(assets.sceneGlbPath));
    engine.rootContext()->setContextProperty("studioIblUrl", assets.iblHdrPath.isEmpty() ? QString() : QUrl::fromLocalFile(assets.iblHdrPath).toString());
    engine.rootContext()->setContextProperty("screenAnchors", assets.screensMap);
    engine.rootContext()->setContextProperty("sceneControls", assets.controlsList);
    engine.rootContext()->setContextProperty("initialDark", dark);
    engine.rootContext()->setContextProperty("automatedCapture", !uiTestDir.isEmpty() || !shotPath.isEmpty());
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
            if (debugPickAt(win,pt) != id) return false;
            sendQtMouseClick(win,pt,press);
            return bridge.lastControl() == id;
        };
        win->setProperty("drawerOpen", false);
        if (!panelOnly) {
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

        // H06 Protoboard 3D: insertar componente con clics Qt en agujeros H:4:6 y H:4:11 + rechazo mismo agujero
        bridge.setPreset(0);
        bridge.setDmmProbes(false);
        bridge.setProbe("1x");
        setViewAndWait(win, "Protoboard");
        QString s5 = snap("05_protoboard_before.png");
        QPointF pH1 = projectHole(win, bridge, "H:4:6");
        QPointF pH2 = projectHole(win, bridge, "H:4:11");
        QString pickPb = debugPickAt(win, pH1);
        bridge.setActiveTool("R_1M");
        int nBefore = bridge.compsList().size();
        // Prueba negativa: doble clic en el mismo orificio debe rechazarse
        sendQtMouseClick(win, pH1);
        sendQtMouseClick(win, pH1);
        bool rejectedSame = (bridge.compsList().size() == nBefore);
        // Prueba positiva: H:4:6 -> H:4:11 añade R3=1M en paralelo con R2 -> Vcaida a 2.500 V
        sendQtMouseClick(win, pH1);
        sendQtMouseClick(win, pH2);
        int nAfter = bridge.compsList().size();
        QString s6 = snap("06_protoboard_after.png");
        addCheck("mouse_click_breadboard_place_R1M_and_reject_same_hole",
                 rejectedSame && (nAfter == nBefore + 1) && std::fabs(bridge.ch1Dc() - 2.5) < 0.02,
                 QString::asprintf("pick=%s pH1=(%.1f,%.1f) comps=%d->%d ch1Dc=%.4fV rejectedSame=%d",
                                   pickPb.toUtf8().constData(), pH1.x(), pH1.y(),
                                   nBefore, nAfter, bridge.ch1Dc(), rejectedSame ? 1 : 0), s6);

        // Protoboard 3D: mover R3 (3 clics: origen H:4:6 -> destino H:4:15..H:4:20) restaura 3.3333 V y remove quita R3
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
        auto selectHole = [&](const QString& key) {
            const QPointF pt = projectHole(win,bridge,key);
            if (!QRectF(0,0,win->width(),win->height()).contains(pt) || debugPickAt(win,pt) != "PB_SURFACE")
                return false;
            sendQtMouseClick(win,pt);
            return true;
        };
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
        bridge.setPreset(5);
        setViewAndWait(win,"GDS-1202B");
        const auto a1 = bridge.output().ch1Acq.stats.vpp, a2 = bridge.output().ch2Acq.stats.vpp;
        addCheck("dual_source_loaded_50",std::abs(a1-2.)<.15 && std::abs(a2-1.)<.15,
            QString("measured: %1 Vpp, %2 Vpp").arg(a1).arg(a2),snap("10_dual_50ohm.png"));
        setViewAndWait(win,"Hantek");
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
        for (const auto& feature:QStringList{"MOD","SWEEP","BURST","TRIGGER"})
            assist=hit("HAN_BTN_"+feature) && bridge.statusNotice().contains("no emulada") && assist;
        addCheck("r8_han_context_help",assist && bridge.state().gen2.on && bridge.state().gen.on,
                 "Help intercepts OUT2; unavailable modes never claim active");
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
            const auto source = bridge.displayScopeOutput().ch2Acq.stats;
            const double target = .5*(source.vmin+source.vmax);
            const bool mid = hit("GDS_BTN_TRIG_50") && bridge.state().scope.trigSource == 2 &&
                std::abs(bridge.trigLevel()-target)<1e-9;
            addCheck("r8_gds_trigger_half_source",mid,QString("CH2 midpoint %1 V").arg(target));
        }

        // R4: these events are addressed to our own Qt window, not Windows' desktop.
        bridge.setPreset(6); setViewAndWait(win,"GDM-8341");
        addCheck("r4_series_current",bridge.lowJack() && bridge.dmmProbes() &&
            !bridge.fuseOpen() && std::abs(bridge.output().dmmMain.value-.0151)<.0001,
            bridge.dmmText(),snap("16_series.png"));
        bridge.setPreset(7);
        addCheck("r4_jack_mismatch",bridge.jackMismatch() && !bridge.lowJack() &&
             !bridge.output().dc.currents.count("DMM_BURDEN"),bridge.dmmText(),snap("17_mismatch.png"));
        const bool trip=hit("GDM_JACK_MA") && bridge.fuseOpen() && bridge.lowJack() &&
             !bridge.output().dc.currents.count("DMM_BURDEN") && bridge.output().psuVout>4.9;
        addCheck("r4_fuse_reopens_circuit",trip,bridge.dmmText(),snap("18_open_fuse.png"));
        bridge.setPreset(6);
        const bool carried=bridge.fuseOpen() && !bridge.output().dmmConnected;
        const bool detached=clickItem("practiceLeads") && !bridge.dmmProbes() && bridge.fuseOpen();
        const bool repair=clickItem("repairFuse") && !bridge.fuseOpen();
        const bool r4Restored=clickItem("practiceLeads") && bridge.output().dmmConnected &&
            std::abs(bridge.output().dmmMain.value-.0151)<.0001;
        addCheck("r4_fuse_latch_and_restore",carried && detached && repair && r4Restored,
                 QString("latched=%1 removed=%2 replaced=%3 r4Restored=%4").arg(carried).arg(detached).arg(repair).arg(r4Restored));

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
        const bool lift=selectHole("H:4:11") && bridge.state().comps[1].lifted=="b" &&
            !bridge.output().dc.currents.count("R2") && bridge.output().dc.currents.count("R1") && meshFlag("freeLead");
        addCheck("r4_leg_lift",lift && bridge.nodeMidVoltage()>9.9,
                 QString("R2 open: %1 V").arg(bridge.nodeMidVoltage(),0,'f',6),snap("25_free_leg.png"));
        const bool equivalent=selectHole("H:3:11") && std::abs(bridge.nodeMidVoltage()-original)<.001 &&
            bridge.state().comps[1].b=="H:3:11" && !meshFlag("freeLead");
        addCheck("r4_leg_same_net",equivalent,QString("same strip: %1 V").arg(bridge.nodeMidVoltage(),0,'f',6));
        const bool diff=selectHole("H:3:11") && selectHole("H:3:1") && bridge.nodeMidVoltage()>9.9 &&
            bridge.output().dc.currents.count("R2") && bridge.state().comps[1].b=="H:3:1";
        addCheck("r4_leg_wrong_node",diff,QString("branch still stamped: %1 V").arg(bridge.nodeMidVoltage(),0,'f',6),snap("26_wrong_node.png"));
        const bool reinsert=selectHole("H:3:1") && selectHole("H:4:11") &&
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
        const bool sourceA=hit("GDS_SIDE_1") && bridge.state().scope.mathA==2 &&
            hit("GDS_SIDE_2") && bridge.output().mathStats.vpp==0.;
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
        addCheck("r5_fft_not_app",fftKey && hit("GDS_BTN_FFT") && !bridge.fftOn(),"FFT under MATH only; APP remains unsupported");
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
        }
        // Exhaustive addressability of mesh centres, not a claim of feature parity.
        QJsonArray census;
        const auto areas = bridge.panelAreas();
        auto all = assets.controlsList; all.append(areas);
        int reachable = 0;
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
                if (id == picked) {
                    sendQtMouseClick(win,p);
                    ok = bridge.lastControl() == id;
                }
                census.append(QJsonObject{{"id",id},{"picked",picked},{"dispatched",bridge.lastControl()},
                                          {"qt_reached",ok},
                                          {"x",p.x()},{"y",p.y()}});
                if (ok) ++reachable;
            }
        }
        addCheck("panel_3d_click_dispatch",reachable==all.size() && all.size()==93,
                 QString("Qt dispatch: %1/%2, not parity").arg(reachable).arg(all.size()));
        QJsonObject rep;
        rep["panel_clicks"] = census;
        rep["static_pick_areas"] = areas.size();
        rep["timestamp"] = QDateTime::currentDateTimeUtc().toString(Qt::ISODate);
        rep["load_ms"] = loadMs;
        rep["isolated_capture"] = win->flags().testFlag(Qt::WindowTransparentForInput) &&
            win->flags().testFlag(Qt::WindowDoesNotAcceptFocus) && win->opacity()<.01;
        rep["input_source"] = "QCoreApplication::sendEvent (Qt window; no OS mouse automation)";
        rep["controls_loaded"] = win->property("loadedControlsCount").toInt();
        rep["all_passed"] = (fails == 0);
        rep["fails"] = fails;
        rep["checks"] = checks;
        QFile rf(QDir(uiTestDir).filePath("ui_test_report.json"));
        if (rf.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            rf.write(QJsonDocument(rep).toJson(QJsonDocument::Indented));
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
        setViewAndWait(win, "Mesa");
        win->resize(initW, initH);
        pumpEventsMs(300);

        std::vector<double> frameMs;
        frameMs.reserve(benchFrames);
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
            QMetaObject::invokeMethod(win, "orbitStepForBenchmark", Q_ARG(QVariant, 0.35));
            if (rendered % 20 == 0) {
                bridge.activateControl("GPE_KNOB_CH1_V", (rendered % 40 == 0) ? 1 : -1);
            }
            win->update();
            if (static_cast<int>(frameMs.size()) >= benchFrames) {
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
        std::sort(frameMs.begin(), frameMs.end());
        double sumMs = 0.0;
        for (double v : frameMs) sumMs += v;
        const size_t n = frameMs.size();
        double avgMs = n ? (sumMs / n) : 0.0;
        double maxMs = n ? frameMs.back() : 0.0;
        double p99Ms = n ? frameMs[std::min(n - 1, static_cast<size_t>(n * 0.99))] : 0.0;
        double medMs = n ? frameMs[n / 2] : 0.0;
        double avgFps = avgMs > 0.0 ? 1000.0 / avgMs : 0.0;
        double minFps = maxMs > 0.0 ? 1000.0 / maxMs : 0.0;
        double onePctLowFps = p99Ms > 0.0 ? 1000.0 / p99Ms : 0.0;

        QJsonObject b = querySystemMetrics();
        b["working_set_start_mb"] = sysStart.value("working_set_mb").toDouble();
        b["working_set_delta_mb"] = b.value("working_set_mb").toDouble() - sysStart.value("working_set_mb").toDouble();
        b["resolution"] = QString("%1x%2").arg(initW).arg(initH);
        b["frames_measured"] = static_cast<int>(n);
        b["load_ms"] = loadMs;
        b["avg_ms"] = avgMs;
        b["median_ms"] = medMs;
        b["p99_ms"] = p99Ms;
        b["max_ms"] = maxMs;
        b["avg_fps"] = avgFps;
        b["min_fps"] = minFps;
        b["one_pct_low_fps"] = onePctLowFps;
        b["cpu_time_s"] = cpuSec;
        b["wall_time_s"] = totalSec;
        b["cpu_util_approx_pct"] = (cpuSec / totalSec) * 100.0;

        QJsonArray rawArr;
        for (double v : frameMs) rawArr.append(v);
        b["frame_times_ms"] = rawArr;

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
