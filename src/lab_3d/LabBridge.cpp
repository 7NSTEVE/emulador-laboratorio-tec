#include "LabBridge.h"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QQuickWindow>
#include <QtQuick3D/QQuick3DObject>
#include <QUrl>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>

namespace lab3d {

void LabScreenTextureData::updateFromImage(const QImage& img) {
    QImage rgba = img.mirrored(false, true).convertToFormat(QImage::Format_RGBA8888);
    setSize(rgba.size());
    setFormat(QQuick3DTextureData::RGBA8);
    setHasTransparency(false);
    setTextureData(QByteArray(reinterpret_cast<const char*>(rgba.constBits()), rgba.sizeInBytes()));
}

LabBridge::LabBridge(QObject* parent) : QObject(parent) {
    m_scopeTex = new LabScreenTextureData();
    m_dmmTex = new LabScreenTextureData();
    m_hantekTex = new LabScreenTextureData();
    m_psuTex = new LabScreenTextureData();
    m_state = lab::makePresetBench(0);
    m_savedProbeR = m_state.dmm.probeR;
    m_savedProbeB = m_state.dmm.probeB;
    recompute("Preset 0: Divisor 10 V / 1 MOhm / 1 MOhm");
}

void LabBridge::recompute(const QString& msg) {
    m_output = lab::solveBench(m_state);
    if (!m_state.dmm.probeR.empty()) m_savedProbeR = m_state.dmm.probeR;
    if (!m_state.dmm.probeB.empty()) m_savedProbeB = m_state.dmm.probeB;
    if (!msg.isEmpty()) m_notice = msg;
    if (m_scopeTex) m_scopeTex->updateFromImage(paintScopeScreen(m_state, m_output));
    if (m_dmmTex) m_dmmTex->updateFromImage(paintDmmScreen(m_state, m_output));
    if (m_hantekTex) m_hantekTex->updateFromImage(paintHantekScreen(m_state, m_output));
    if (m_psuTex) m_psuTex->updateFromImage(paintPsuScreen(m_state, m_output));
    ++m_tick;
    emit stateChanged();
}

QString LabBridge::dmmText() const {
    if (!m_output.dmmConnected) return "SIN PUNTAS";
    return QString::fromStdString(m_output.dmmMain.formatted) + " " + QString::fromStdString(m_output.dmmMain.unit);
}

double LabBridge::ch1KnobDeg() const {
    static const double steps[] = {0.05, 0.1, 0.2, 0.5, 1.0, 2.0, 5.0, 10.0};
    for (int i = 0; i < 8; ++i) {
        if (std::fabs(m_state.scope.vdiv1 - steps[i]) < 1e-6) return -120.0 + i * 32.0;
    }
    return 0.0;
}

QVariantList LabBridge::compsList() const {
    QVariantList out;
    for (const auto& c : m_state.comps) {
        QVariantMap m;
        m["id"] = QString::fromStdString(c.id);
        m["kind"] = QString::fromStdString(c.kind);
        m["a"] = QString::fromStdString(lab::endpointLabel(c.a));
        m["b"] = QString::fromStdString(lab::endpointLabel(c.b));
        m["nominal"] = c.nominal;
        out.append(m);
    }
    return out;
}

QVariantList LabBridge::diagsList() const {
    QVariantList out;
    for (const auto& d : m_output.compDiags) {
        QVariantMap m;
        m["id"] = QString::fromStdString(d.id);
        m["v"] = d.voltageV;
        m["i"] = d.currentA;
        m["p"] = d.thermal.powerW;
        m["tempC"] = d.thermal.tempC;
        m["hot"] = d.thermal.hot;
        m["damaged"] = d.thermal.damaged;
        out.append(m);
    }
    return out;
}

QStringList LabBridge::warningsList() const {
    QStringList out;
    for (const auto& w : m_output.warnings) out.append(QString::fromStdString(w));
    return out;
}

void LabBridge::setPreset(int id) {
    m_state = lab::makePresetBench(std::max(0, std::min(4, id)));
    m_savedProbeR = m_state.dmm.probeR.empty() ? "H:4:6" : m_state.dmm.probeR;
    m_savedProbeB = m_state.dmm.probeB.empty() ? "H:4:11" : m_state.dmm.probeB;
    recompute(QString("Preset %1 cargado").arg(m_state.presetId));
}

void LabBridge::setOpMode(int mode) {
    m_state.opMode = std::max(0, std::min(2, mode));
    recompute("Modo actualizado");
}

void LabBridge::setProbe(const QString& mode) {
    std::string pm = mode.toStdString();
    if (pm != "off" && pm != "1x" && pm != "10x") return;
    m_state.scope.probe1 = pm;
    recompute(QString("Sonda CH1: %1").arg(mode));
}

void LabBridge::setScreenAttn(int attn) {
    m_state.scope.screenAttn1 = (attn == 10) ? 10 : 1;
    recompute(QString("Ajuste pantalla GDS-1202B: %1x").arg(m_state.scope.screenAttn1));
}

void LabBridge::setScopeVdiv(double v) {
    m_state.scope.vdiv1 = std::max(0.01, std::min(20.0, v));
    recompute();
}

void LabBridge::setScopeSdiv(double s) {
    m_state.scope.sdiv = std::max(1e-7, std::min(5.0, s));
    recompute();
}

void LabBridge::cycleScopeCoupling() {
    m_state.scope.coupling1 = (m_state.scope.coupling1 + 1) % 3;
    recompute();
}

void LabBridge::toggleScopeFlag(const QString& flag) {
    if (flag == "run") m_state.scope.run = !m_state.scope.run;
    else if (flag == "bw") m_state.scope.bwLimit = !m_state.scope.bwLimit;
    else if (flag == "menu") m_state.scope.measureMenu = !m_state.scope.measureMenu;
    else if (flag == "fft") m_state.scope.fftOn = !m_state.scope.fftOn;
    else if (flag == "autoset") {
        double v = std::max(0.5, std::max(m_output.ch1Acq.stats.vpp, std::fabs(m_output.ch1Dc)));
        for (double vd : {0.05, 0.1, 0.2, 0.5, 1.0, 2.0, 5.0, 10.0}) {
            if (vd * 3.2 >= v) { m_state.scope.vdiv1 = vd; break; }
        }
    }
    recompute();
}

void LabBridge::setDmmMode(const QString& mode) {
    m_state.dmm.mode = mode.toStdString();
    recompute(QString("GDM-8341 -> %1").arg(mode));
}

void LabBridge::setDmmProbes(bool on) {
    if (on) {
        m_state.dmm.probeR = m_savedProbeR.empty() ? "H:4:6" : m_savedProbeR;
        m_state.dmm.probeB = m_savedProbeB.empty() ? "H:4:11" : m_savedProbeB;
    } else {
        m_state.dmm.probeR.clear();
        m_state.dmm.probeB.clear();
    }
    recompute(on ? "Puntas GDM-8341 conectadas" : "Puntas GDM-8341 desconectadas");
}

void LabBridge::toggleDmmFlag(const QString& flag) {
    if (flag == "hold") m_state.dmm.hold = !m_state.dmm.hold;
    else if (flag == "rel") m_state.dmm.rel = !m_state.dmm.rel;
    recompute();
}

void LabBridge::setGenWave(const QString& wave) {
    m_state.gen.wave = wave.toStdString();
    recompute(QString("Hantek HDG3000B -> %1").arg(wave));
}

void LabBridge::setGenParams(bool on, double freq, double vpp, double offset, bool load50) {
    m_state.gen.on = on;
    m_state.gen.freq = std::max(0.1, std::min(5e6, freq));
    m_state.gen.vpp = std::max(0.01, std::min(20.0, vpp));
    m_state.gen.offset = std::max(-10.0, std::min(10.0, offset));
    m_state.gen.load50 = load50;
    recompute();
}

void LabBridge::setPsuParams(bool on, double voltage, double ilimit) {
    m_state.psu.on = on;
    m_state.psu.voltage = std::max(0.0, std::min(32.0, voltage));
    m_state.psu.ilimit = std::max(0.005, std::min(3.0, ilimit));
    recompute();
}

void LabBridge::addComponent(const QString& kind, const QString& a, const QString& b, double nominal) {
    lab::BenchComp c;
    c.id = (kind + QString::number(m_state.comps.size() + 1)).toStdString();
    c.kind = kind.toStdString();
    c.a = a.toStdString();
    c.b = b.toStdString();
    c.nominal = nominal;
    c.actual = nominal;
    m_state.comps.push_back(c);
    recompute(QString("Componente añadido: %1").arg(QString::fromStdString(c.id)));
}

void LabBridge::removeComponent(const QString& id) {
    const std::string sid = id.toStdString();
    m_state.comps.erase(std::remove_if(m_state.comps.begin(), m_state.comps.end(),
                        [&](const lab::BenchComp& c) { return c.id == sid; }),
                        m_state.comps.end());
    recompute(QString("Componente retirado: %1").arg(id));
}

bool LabBridge::saveJson(const QString& fileUrl) {
    QString path = fileUrl.startsWith("file:") ? QUrl(fileUrl).toLocalFile() : fileUrl;
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) return false;
    std::string txt = lab::benchStateToJson(m_state);
    f.write(txt.data(), static_cast<qint64>(txt.size()));
    recompute("Guardado: " + path);
    return true;
}

bool LabBridge::loadJson(const QString& fileUrl) {
    QString path = fileUrl.startsWith("file:") ? QUrl(fileUrl).toLocalFile() : fileUrl;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return false;
    QByteArray raw = f.readAll();
    lab::LabBenchState next;
    std::string err;
    if (!lab::loadBenchStateFromJson(raw.toStdString(), next, err)) {
        m_notice = "Error JSON: " + QString::fromStdString(err);
        emit stateChanged();
        return false;
    }
    m_state = next;
    recompute("Cargado: " + path);
    return true;
}

QString LabBridge::handlePick(const QString& objectName) {
    if (objectName.isEmpty()) return {};
    if (objectName.contains("SONDA") || objectName.contains("PROBE")) {
        QString next = (m_state.scope.probe1 == "off") ? "1x" : (m_state.scope.probe1 == "1x" ? "10x" : "off");
        setProbe(next);
        return "Sonda CH1 -> " + next;
    }
    if (objectName.contains("KNOB_CH1_SCALE")) {
        static const double steps[] = {0.5, 1.0, 2.0, 5.0, 10.0};
        for (int i = 0; i < 5; ++i) {
            if (std::fabs(m_state.scope.vdiv1 - steps[i]) < 0.05) {
                setScopeVdiv(steps[(i + 1) % 5]);
                break;
            }
        }
        return QString("GDS-1202B CH1 Scale -> %1 V/div").arg(m_state.scope.vdiv1);
    }
    if (objectName.contains("BTN_Autoset")) { toggleScopeFlag("autoset"); return "GDS-1202B Autoset"; }
    if (objectName.contains("BTN_RunStop")) { toggleScopeFlag("run"); return m_state.scope.run ? "GDS Run" : "GDS Stop"; }
    if (objectName.contains("BTN_Measure")) { toggleScopeFlag("menu"); return "GDS Measure Menu"; }
    if (objectName.contains("SOFTKEY_0")) { cycleScopeCoupling(); return "GDS Coupling"; }
    if (objectName.contains("SOFTKEY_6")) { setScreenAttn(m_state.scope.screenAttn1 == 1 ? 10 : 1); return "GDS Screen Probe Attn"; }
    if (objectName.contains("GDM_B1_0")) { setDmmMode("DCV"); return "GDM -> DCV"; }
    if (objectName.contains("GDM_B1_1")) { setDmmMode("ACV"); return "GDM -> ACV"; }
    if (objectName.contains("GDM_B1_2")) { setDmmMode("OHM"); return "GDM -> OHM"; }
    if (objectName.contains("GDM_B2_2")) { toggleDmmFlag("hold"); return "GDM Hold"; }
    if (objectName.contains("GDM_PLUG")) { setDmmProbes(!dmmProbes()); return dmmProbes() ? "GDM puntas ON" : "GDM puntas OFF"; }
    if (objectName.contains("HK_JOG") || objectName.contains("HK_G_Wave")) {
        static const char* ws[] = {"sine", "square", "triangle", "ramp", "noise"};
        int idx = 0;
        for (int i = 0; i < 5; ++i) if (m_state.gen.wave == ws[i]) { idx = (i + 1) % 5; break; }
        setGenWave(ws[idx]);
        return QString("Hantek Wave -> %1").arg(ws[idx]);
    }
    if (objectName.contains("HK_OUT1")) {
        setGenParams(!m_state.gen.on, m_state.gen.freq, m_state.gen.vpp, m_state.gen.offset, m_state.gen.load50);
        return m_state.gen.on ? "Hantek Output1 ON" : "Hantek Output1 OFF";
    }
    if (objectName.contains("GPE_")) {
        setPsuParams(!m_state.psu.on, m_state.psu.voltage, m_state.psu.ilimit);
        return m_state.psu.on ? "GPE-2323 Salida ON" : "GPE-2323 Salida OFF";
    }
    return "Objeto 3D: " + objectName;
}

QImage LabScreenProvider::requestImage(const QString& id, QSize* size, const QSize& requestedSize) {
    Q_UNUSED(requestedSize);
    if (!m_bridge) return {};
    const QString key = id.section('?', 0, 0);
    QImage img;
    if (key == "scope") img = paintScopeScreen(m_bridge->state(), m_bridge->output());
    else if (key == "dmm") img = paintDmmScreen(m_bridge->state(), m_bridge->output());
    else if (key == "hantek") img = paintHantekScreen(m_bridge->state(), m_bridge->output());
    else if (key == "psu") img = paintPsuScreen(m_bridge->state(), m_bridge->output());
    if (size) *size = img.size();
    return img;
}

void LabBridge::saveWindowShot(QObject* windowObj, const QString& path) {
    auto* win = qobject_cast<QQuickWindow*>(windowObj);
    if (!win || path.isEmpty()) {
        QCoreApplication::exit(5);
        return;
    }
    QFileInfo fi(path);
    QDir().mkpath(fi.absolutePath());
    QImage img = win->grabWindow();
    if (!img.save(path)) {
        std::fprintf(stderr, "Error guardando %s\n", path.toUtf8().constData());
        QCoreApplication::exit(5);
        return;
    }
    std::printf("SHOT_3D_OK: %s\n", path.toUtf8().constData());
    QCoreApplication::quit();
}

QVariantMap LabBridge::discoverGlbNodes(QObject* root) {
    QVariantMap res;
    QVariantList scopeModels, dmmModels, hantekModels, glassModels;
    QObject* probePivot = nullptr;
    QObject* ch1Knob = nullptr;
    QObject* hkJog = nullptr;
    if (auto* qroot = qobject_cast<QQuick3DObject*>(root)) {
        std::function<void(QQuick3DObject*, const QString&)> walk = [&](QQuick3DObject* node, const QString& parentName) {
            if (!node) return;
            const QString nm = node->objectName();
            const QString eff = nm.isEmpty() ? parentName : nm;
            if (node->metaObject()->indexOfProperty("materials") >= 0) {
                static int mCount = 0;
                if (mCount < 25) {
                    std::fprintf(stderr, "MODEL[%d] name='%s' eff='%s' src='%s'\n",
                                 mCount++, nm.toUtf8().constData(), eff.toUtf8().constData(),
                                 node->property("source").toUrl().toString().toUtf8().constData());
                }
            }
            if (nm == "PROBE_PIVOT") probePivot = node;
            else if (nm == "KNOB_CH1_SCALE") ch1Knob = node;
            else if (nm == "HK_JOG") hkJog = node;

            if (node->metaObject()->indexOfProperty("materials") >= 0) {
                const bool isStaticEnv = (eff == "MESA" || eff == "PARED" || eff.startsWith("VENTANA"));
                node->setProperty("pickable", !isStaticEnv);
                if (eff.startsWith("PANTALLA_5V")) scopeModels.append(QVariant::fromValue<QObject*>(node));
                else if (eff.contains("CRISTAL")) {
                    glassModels.append(QVariant::fromValue<QObject*>(node));
                    node->setProperty("pickable", false);
                } else if (eff.startsWith("GDM_PANTALLA")) dmmModels.append(QVariant::fromValue<QObject*>(node));
                else if (eff.startsWith("HK_PANTALLA")) hantekModels.append(QVariant::fromValue<QObject*>(node));
            }
            for (QQuick3DObject* ch : node->childItems()) walk(ch, eff);
        };
        walk(qroot, {});
    }
    res["scopeModels"] = scopeModels;
    res["dmmModels"] = dmmModels;
    res["hantekModels"] = hantekModels;
    res["glassModels"] = glassModels;
    res["probePivot"] = QVariant::fromValue(probePivot);
    res["ch1Knob"] = QVariant::fromValue(ch1Knob);
    res["hkJog"] = QVariant::fromValue(hkJog);
    std::fprintf(stderr, "GLB_NODES scope=%lld dmm=%lld hk=%lld glass=%lld\n",
                 static_cast<long long>(scopeModels.size()),
                 static_cast<long long>(dmmModels.size()),
                 static_cast<long long>(hantekModels.size()),
                 static_cast<long long>(glassModels.size()));
    return res;
}

} // namespace lab3d
