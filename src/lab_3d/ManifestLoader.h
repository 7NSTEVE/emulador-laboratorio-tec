#pragma once
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>
#include <QVector3D>
#include <QQuaternion>

namespace lab3d {

struct ManifestControl {
    QString id;
    QString device;
    QString kind;
    QString action;
    QString glbPath;
    QVector3D pos;
    QQuaternion quat;
    QVector3D normal;
};

struct BreadboardFrame {
    QVector3D pos;
    QVector3D axisX; // along row (0..62)
    QVector3D axisY; // across cols (A..J)
    QVector3D axisZ; // up normal
    double pitch = 0.00254;
    double row0X = -0.070;
    double stripY0 = 0.025;
    double stripY1 = -0.025;
    // RAIL:0..3 keep their original coordinates for existing saved benches.
    double railY[8] = {.046, .0435, .004, -.046, .0065, -.004, -.0065, -.0435};
    double columnY(int c) const {
        const auto center = c < 10 ? stripY0 : stripY1;
        // Looking down at the printed card, A is at +Y and J at -Y.
        const auto local = 9 - (c % 10);
        return center + (local < 5 ? -.0125 : .0045) + (local % 5) * pitch;
    }
    double topZ = 0.0133;
};

struct ValidatedAssets {
    QString assetsDir;
    QString sceneGlbPath;
    QString iblHdrPath;
    QVariantMap screensMap;
    QVariantList controlsList;
    QList<ManifestControl> controls;
    QMap<QString, QVector3D> terminals;
    BreadboardFrame breadboard;
};

// Localiza directorio de assets buscando relativo al ejecutable, CWD o --assets
QString resolveAssetsDirectory(const QString& explicitAssetsDir = {});

// Valida estrictamente existencia de lab_scene.glb, scene_manifest.json, controles y terminales (H09)
bool loadAndValidateAssets(const QString& assetsDir, ValidatedAssets& out, QString& err);

} // namespace lab3d
