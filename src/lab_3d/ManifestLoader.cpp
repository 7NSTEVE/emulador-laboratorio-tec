#include "ManifestLoader.h"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QUrl>
#include <cmath>

namespace lab3d {
namespace {

bool readVec3(const QJsonValue& val, QVector3D& out) {
    if (!val.isArray()) return false;
    QJsonArray a = val.toArray();
    if (a.size() != 3) return false;
    double v[3];
    for (int i = 0; i < 3; ++i) {
        if (!a[i].isDouble()) return false;
        v[i] = a[i].toDouble();
        if (!std::isfinite(v[i])) return false;
    }
    out = QVector3D(static_cast<float>(v[0]), static_cast<float>(v[1]), static_cast<float>(v[2]));
    return true;
}

bool readQuat(const QJsonValue& val, QQuaternion& out) {
    if (!val.isArray()) return false;
    QJsonArray a = val.toArray();
    if (a.size() != 4) return false;
    double v[4];
    for (int i = 0; i < 4; ++i) {
        if (!a[i].isDouble()) return false;
        v[i] = a[i].toDouble();
        if (!std::isfinite(v[i])) return false;
    }
    out = QQuaternion(static_cast<float>(v[0]), static_cast<float>(v[1]),
                      static_cast<float>(v[2]), static_cast<float>(v[3])).normalized();
    return true;
}

} // namespace

QString resolveAssetsDirectory(const QString& explicitAssetsDir) {
    if (!explicitAssetsDir.isEmpty()) {
        QFileInfo fi(explicitAssetsDir);
        return fi.exists() ? fi.canonicalFilePath() : explicitAssetsDir;
    }
    const QString appDir = QCoreApplication::applicationDirPath();
    QStringList candidates;
    candidates << appDir + "/assets"
               << appDir + "/../blender/assets"
               << QDir::current().filePath("assets")
               << QDir::current().filePath("blender/assets");

    for (const QString& cand : candidates) {
        QFileInfo fi(cand + "/scene_manifest.json");
        if (fi.exists() && fi.isFile()) {
            return QFileInfo(cand).canonicalFilePath();
        }
    }
    return {};
}

bool loadAndValidateAssets(const QString& assetsDir, ValidatedAssets& out, QString& err) {
    if (assetsDir.isEmpty() || !QDir(assetsDir).exists()) {
        err = "Directorio de assets inexistente: " + assetsDir;
        return false;
    }
    QDir dir(assetsDir);
    out.assetsDir = dir.canonicalPath();

    const QString sceneGlb = dir.filePath("lab_scene.glb");
    if (!QFileInfo::exists(sceneGlb) || QFileInfo(sceneGlb).size() < 1024) {
        err = "Falta o está dañado lab_scene.glb en " + out.assetsDir;
        return false;
    }
    out.sceneGlbPath = sceneGlb;

    const QString iblHdr = dir.filePath("lab_ibl.hdr");
    if (QFileInfo::exists(iblHdr)) out.iblHdrPath = iblHdr;

    const QString manifestPath = dir.filePath("scene_manifest.json");
    QFile mf(manifestPath);
    if (!mf.open(QIODevice::ReadOnly)) {
        err = "No se pudo abrir scene_manifest.json: " + manifestPath;
        return false;
    }
    QJsonParseError jerr{};
    const QJsonDocument doc = QJsonDocument::fromJson(mf.readAll(), &jerr);
    if (jerr.error != QJsonParseError::NoError || !doc.isObject()) {
        err = "scene_manifest.json corrupto: " + jerr.errorString();
        return false;
    }
    const QJsonObject root = doc.object();
    if (root.value("version").toInt(0) < 2) {
        err = "Versión de scene_manifest.json inválida o faltante (esperado >= 2)";
        return false;
    }

    // 1. Validar pantallas
    const QJsonObject screens = root.value("screens").toObject();
    for (const char* req : {"scope", "dmm", "hantek", "psu"}) {
        if (!screens.contains(req) || !screens.value(req).isObject()) {
            err = QString("Falta ancla de pantalla '%1' en scene_manifest.json").arg(req);
            return false;
        }
        const QJsonObject s = screens.value(req).toObject();
        QVector3D pos;
        QQuaternion quat;
        if (!readVec3(s.value("pos"), pos) || !readQuat(s.value("quat"), quat) || !s.value("size").isArray() || s.value("size").toArray().size() != 2) {
            err = QString("Ancla de pantalla '%1' mal formada").arg(req);
            return false;
        }
    }
    out.screensMap = screens.toVariantMap();

    // 2. Validar controles interactivos y existencia física de cada GLB
    const QJsonArray ctrls = root.value("controls").toArray();
    if (ctrls.isEmpty()) {
        err = "scene_manifest.json no define controles interactivos (controls vacío)";
        return false;
    }
    out.controls.clear();
    out.controlsList.clear();
    for (int i = 0; i < ctrls.size(); ++i) {
        if (!ctrls[i].isObject()) {
            err = QString("Control #%1 no es un objeto").arg(i);
            return false;
        }
        const QJsonObject co = ctrls[i].toObject();
        ManifestControl mc;
        mc.id = co.value("id").toString();
        mc.device = co.value("device").toString();
        mc.kind = co.value("kind").toString();
        mc.action = co.value("action").toString();
        const QString relGlb = co.value("glb").toString();
        if (mc.id.isEmpty() || mc.device.isEmpty() || mc.kind.isEmpty() || relGlb.isEmpty()) {
            err = QString("Control #%1 tiene campos obligatorios vacíos").arg(i);
            return false;
        }
        mc.glbPath = dir.filePath(relGlb);
        if (!QFileInfo::exists(mc.glbPath) || QFileInfo(mc.glbPath).size() < 256) {
            err = QString("Falta GLB del control '%1': %2").arg(mc.id, mc.glbPath);
            return false;
        }
        if (!readVec3(co.value("pos"), mc.pos) || !readQuat(co.value("quat"), mc.quat) || !readVec3(co.value("normal"), mc.normal)) {
            err = QString("Transformación inválida en control '%1'").arg(mc.id);
            return false;
        }
        out.controls.append(mc);

        QVariantMap vm;
        vm["id"] = mc.id;
        vm["device"] = mc.device;
        vm["kind"] = mc.kind;
        vm["action"] = mc.action;
        vm["glbUrl"] = QUrl::fromLocalFile(mc.glbPath).toString();
        vm["px"] = mc.pos.x();
        vm["py"] = mc.pos.y();
        vm["pz"] = mc.pos.z();
        vm["qw"] = mc.quat.scalar();
        vm["qx"] = mc.quat.x();
        vm["qy"] = mc.quat.y();
        vm["qz"] = mc.quat.z();
        vm["nx"] = mc.normal.x();
        vm["ny"] = mc.normal.y();
        vm["nz"] = mc.normal.z();
        out.controlsList.append(vm);
    }

    // 3. Validar terminales y marco de protoboard
    const QJsonObject terms = root.value("terminals").toObject();
    for (const char* reqT : {"GDS_CH1", "GDM_HI", "GDM_COM", "GPE_CH1_POS", "GPE_CH1_NEG",
                             "GPE_CH2_POS", "GPE_CH2_NEG", "HAN_OUT1", "HAN_OUT2", "BP:0", "BP:1", "BP:2"}) {
        QVector3D tp;
        if (!readVec3(terms.value(reqT), tp)) {
            err = QString("Falta terminal válido '%1' en scene_manifest.json").arg(reqT);
            return false;
        }
    }
    for (auto it = terms.begin(); it != terms.end(); ++it) {
        QVector3D tp;
        if (readVec3(it.value(), tp)) out.terminals[it.key()] = tp;
    }

    const QJsonObject bb = root.value("breadboard").toObject();
    if (!readVec3(bb.value("pos"), out.breadboard.pos) ||
        !readVec3(bb.value("axis_row_blender_x"), out.breadboard.axisX) ||
        !readVec3(bb.value("axis_col_blender_y"), out.breadboard.axisY) ||
        !readVec3(bb.value("axis_up_blender_z"), out.breadboard.axisZ)) {
        err = "Falta marco geométrico válido 'breadboard' en scene_manifest.json";
        return false;
    }
    out.breadboard.pitch = bb.value("pitch").toDouble(0.0);
    if (out.breadboard.pitch <= 0.0 || !std::isfinite(out.breadboard.pitch)) {
        err = "Pitch inválido de protoboard en scene_manifest.json";
        return false;
    }
    out.breadboard.row0X = bb.value("row0_x").toDouble(-0.070);
    out.breadboard.topZ = bb.value("top_z").toDouble(0.0133);
    const QJsonArray sys = bb.value("strip_ys").toArray();
    if (sys.size() == 2) {
        out.breadboard.stripY0 = sys[0].toDouble(0.025);
        out.breadboard.stripY1 = sys[1].toDouble(-0.025);
    }
    const auto rails = bb.value("rail_ys").toArray();
    if (rails.size() == 8) {
        for (int i = 0; i < 8; ++i) {
            if (!rails.at(i).isDouble() || std::abs(rails.at(i).toDouble()) > .054) {
                err = QString("Invalid breadboard rail %1").arg(i);
                return false;
            }
            out.breadboard.railY[i] = rails.at(i).toDouble();
        }
    }
    return true;
}

} // namespace lab3d
