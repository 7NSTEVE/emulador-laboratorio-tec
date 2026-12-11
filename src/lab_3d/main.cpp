#include "LabBridge.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QQuickStyle>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickWindow>
#include <QTimer>
#include <QUrl>
#include <cstdio>
#include <cstdlib>
#include <cstring>

int main(int argc, char** argv) {
    QGuiApplication app(argc, argv);
    app.setApplicationName("Emulador Laboratorio TEC 3D");
    QQuickStyle::setStyle("Basic");

    int preset = 0;
    QString probe;
    QString dmmProbes;
    QString shotPath;
    QString cameraView = "Mesa";
    bool dark = false;
    bool clickTest = false;

    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--preset") && i + 1 < argc) preset = std::atoi(argv[++i]);
        else if (!std::strcmp(argv[i], "--probe") && i + 1 < argc) probe = QString::fromUtf8(argv[++i]);
        else if (!std::strcmp(argv[i], "--dmm-probes") && i + 1 < argc) dmmProbes = QString::fromUtf8(argv[++i]);
        else if (!std::strcmp(argv[i], "--shot") && i + 1 < argc) shotPath = QString::fromUtf8(argv[++i]);
        else if (!std::strcmp(argv[i], "--camera") && i + 1 < argc) cameraView = QString::fromUtf8(argv[++i]);
        else if (!std::strcmp(argv[i], "--dark")) dark = true;
        else if (!std::strcmp(argv[i], "--click-test")) clickTest = true;
    }

    lab3d::LabBridge bridge;
    bridge.setPreset(preset);
    if (!dmmProbes.isEmpty()) bridge.setDmmProbes(dmmProbes != "off");
    if (!probe.isEmpty()) bridge.setProbe(probe);

    if (clickTest) {
        bridge.setPreset(0);
        bridge.setDmmProbes(false);
        bridge.handlePick("SONDA_PUNTA"); // off -> 1x
        if (bridge.probe1() != "1x" || std::abs(bridge.ch1Dc() - 10.0 / 3.0) > 1e-3) {
            std::fprintf(stderr, "CLICK_TEST FAIL 1x: probe=%s ch1=%.6f\n",
                         bridge.probe1().toUtf8().constData(), bridge.ch1Dc());
            return 2;
        }
        bridge.handlePick("SONDA_PUNTA"); // 1x -> 10x
        if (bridge.probe1() != "10x" || std::abs(bridge.ch1Dc() - 4.761905) > 1e-3) {
            std::fprintf(stderr, "CLICK_TEST FAIL 10x: probe=%s ch1=%.6f\n",
                         bridge.probe1().toUtf8().constData(), bridge.ch1Dc());
            return 2;
        }
        std::printf("CLICK_TEST_3D_OK probe=%s ch1=%.6f\n", bridge.probe1().toUtf8().constData(), bridge.ch1Dc());
        return 0;
    }

    // Ubicar blender/assets/lab_scene.glb relativo al ejecutable o cwd
    QStringList candidates = {
        QDir::current().filePath("blender/assets/lab_scene.glb"),
        QCoreApplication::applicationDirPath() + "/../blender/assets/lab_scene.glb",
        QCoreApplication::applicationDirPath() + "/blender/assets/lab_scene.glb"
    };
    QString glbPath;
    for (const auto& c : candidates) {
        if (QFileInfo::exists(c)) { glbPath = QFileInfo(c).canonicalFilePath(); break; }
    }
    if (glbPath.isEmpty()) {
        std::fprintf(stderr, "No se encontro blender/assets/lab_scene.glb\n");
        return 3;
    }

    QString anchorsPath = QFileInfo(glbPath).absoluteDir().filePath("screen_anchors.json");
    QVariantMap anchorsMap;
    {
        QFile af(anchorsPath);
        if (af.open(QIODevice::ReadOnly)) {
            anchorsMap = QJsonDocument::fromJson(af.readAll()).object().toVariantMap();
        }
    }

    QQmlApplicationEngine engine;
    engine.addImageProvider("labscreens", new lab3d::LabScreenProvider(&bridge));
    engine.rootContext()->setContextProperty("bridge", &bridge);
    engine.rootContext()->setContextProperty("scopeTexData", bridge.scopeTexData());
    engine.rootContext()->setContextProperty("dmmTexData", bridge.dmmTexData());
    engine.rootContext()->setContextProperty("hantekTexData", bridge.hantekTexData());
    engine.rootContext()->setContextProperty("psuTexData", bridge.psuTexData());
    engine.rootContext()->setContextProperty("sceneGlbUrl", QUrl::fromLocalFile(glbPath));
    engine.rootContext()->setContextProperty("screenAnchors", anchorsMap);
    engine.rootContext()->setContextProperty("initialDark", dark);
    engine.rootContext()->setContextProperty("initialCamera", cameraView);
    engine.rootContext()->setContextProperty("shotOutPath", shotPath);

    engine.load(QUrl("qrc:/qml/Main.qml"));
    if (engine.rootObjects().isEmpty()) {
        std::fprintf(stderr, "Fallo cargando qrc:/qml/Main.qml\n");
        return 4;
    }

    if (!shotPath.isEmpty()) {
        QTimer::singleShot(15000, &app, [&app]() {
            std::fprintf(stderr, "Timeout esperando carga de escena 3D\n");
            app.exit(6);
        });
    }

    return app.exec();
}
