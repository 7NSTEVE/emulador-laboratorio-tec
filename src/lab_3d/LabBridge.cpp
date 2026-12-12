#include "LabBridge.h"
#include "ngspice_backend.h"
#include <QColor>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QQuickWindow>
#include <QQmlListReference>
#include <QUrl>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <utility>

namespace lab3d {
namespace {

static const double kScopeVdivSteps[] = {0.005, 0.01, 0.02, 0.05, 0.1, 0.2, 0.5, 1.0, 2.0, 5.0, 10.0};
static const double kScopeSdivSteps[] = {
    1e-6, 2e-6, 5e-6, 1e-5, 2e-5, 5e-5, 1e-4, 2e-4, 5e-4,
    1e-3, 2e-3, 5e-3, 1e-2, 2e-2, 5e-2, 0.1, 0.2, 0.5, 1.0
};

QVariantMap quatToMap(const QQuaternion& q) {
    QVariantMap m;
    m["qw"] = q.scalar();
    m["qx"] = q.x();
    m["qy"] = q.y();
    m["qz"] = q.z();
    return m;
}

QVariantMap makeSegment(const QString& kind, const QVector3D& a, const QVector3D& b,
                        double radius, const QString& color, double metal = 0.0, double rough = 0.42) {
    QVector3D diff = b - a;
    float len = diff.length();
    QVector3D mid = (a + b) * 0.5f;
    QQuaternion q = (len > 1e-6f)
        ? QQuaternion::rotationTo(QVector3D(0.0f, 1.0f, 0.0f), diff / len)
        : QQuaternion();
    QVariantMap m;
    m["kind"] = kind;
    m["px"] = mid.x();
    m["py"] = mid.y();
    m["pz"] = mid.z();
    m["qw"] = q.scalar();
    m["qx"] = q.x();
    m["qy"] = q.y();
    m["qz"] = q.z();
    m["len"] = static_cast<double>(len);
    m["rad"] = radius;
    m["color"] = color;
    m["metal"] = metal;
    m["rough"] = rough;
    return m;
}

QVariantMap makeSphere(const QVector3D& p, double radius, const QString& color, double metal = 0.0, double rough = 0.42) {
    QVariantMap m;
    m["kind"] = "sphere";
    m["px"] = p.x();
    m["py"] = p.y();
    m["pz"] = p.z();
    m["qw"] = 1.0; m["qx"] = 0.0; m["qy"] = 0.0; m["qz"] = 0.0;
    m["len"] = radius * 2.0;
    m["rad"] = radius;
    m["color"] = color;
    m["metal"] = metal;
    m["rough"] = rough;
    return m;
}

QVector3D bezier3(const QVector3D& p0, const QVector3D& p1, const QVector3D& p2, const QVector3D& p3, float t) {
    float u = 1.0f - t;
    return u * u * u * p0 + 3.0f * u * u * t * p1 + 3.0f * u * t * t * p2 + t * t * t * p3;
}

void appendCatenaryCable(QVariantList& out, const QVector3D& pA, const QVector3D& p1,
                         const QVector3D& p2, const QVector3D& pB,
                         double radius, const QString& color, int segs = 12) {
    QVector3D prev = pA;
    for (int i = 1; i <= segs; ++i) {
        float t = static_cast<float>(i) / static_cast<float>(segs);
        QVector3D cur = bezier3(pA, p1, p2, pB, t);
        // Clamp above tabletop so wires never penetrate MESA (y >= 0.002)
        if (i < segs) cur.setY(std::max(0.0025f, cur.y()));
        out.append(makeSegment("cyl", prev, cur, radius, color, 0.0, 0.42));
        if (i < segs) out.append(makeSphere(cur, radius * 1.04, color, 0.0, 0.42));
        prev = cur;
    }
}

// Stations in mm on one axis. Keeps collars attached even on tilted probes.
struct Shaft {
    QVariantList& meshes;
    QVector3D origin, axis;
    QVector3D at(float mm) const { return origin + axis * (mm * .001f); }
    void section(float a, float b, float radius, const QString& tint,
                 double metal = 0, double roughness = .43) const {
        meshes.append(makeSegment("cyl", at(a), at(b), radius * .001, tint, metal, roughness));
    }
};

void appendScopeHandle(QVariantList& out, const QVector3D& tip, const QVector3D& normal,
                       const QVector3D& plug, const QVector3D& bncAxis, bool ch2,
                       const QString& collar, const QVector3D& ground, const QVector3D& gndAxis,
                       bool grounded) {
    // TEC IMG_0090 / 0091: narrow hook, finger stop, neck and insulated clip.
    const QString rubber = "#1D1E21", grip = "#2D2E30";
    const QVector3D start = tip + normal * .005f;
    out.append(makeSegment("cyl", tip - normal * .002f, start, .00054, "#CFCDD0", .84, .23));
    const Shaft probe{out, start, (normal * .54f + (ch2 ? QVector3D(-.48f, 0, -.24f)
                                                        : QVector3D(-.72f, 0, .26f))).normalized()};
    probe.section(-.6f, 4, 1.22f, rubber);
    probe.section(4, 10, 1.9f, grip);
    probe.section(10, 16, 2.44f, grip);
    probe.section(16, 27, 3.16f, grip);
    probe.section(27, 29, 6.8f, rubber);
    probe.section(29, 30, 5.6f, grip);
    probe.section(30, 37, 2.6f, rubber);
    probe.section(37, 40, 4.9f, rubber);
    probe.section(40, 64, 4.3f, grip);
    probe.section(44, 45.5f, 4.37f, "#CE6A2D");
    probe.section(62, 65, 4.62f, collar);
    probe.section(65, 75, 2.98f, rubber);
    for (float a : {66.f, 68.5f, 71.f}) probe.section(a, a + 1.2f, 3.31f, grip);
    probe.section(75, 79, 2.39f, rubber);
    appendCatenaryCable(out, plug, plug + bncAxis * .081f, probe.at(131), probe.at(79),
                        .0018, rubber, 32);
    if (!grounded) return;
    const Shaft clip{out, ground + gndAxis * .004f,
                     (gndAxis * .45f + QVector3D(ch2 ? .30f : -.39f, 0, .74f)).normalized()};
    out.append(makeSegment("cyl", ground - gndAxis * .002f, clip.at(0), .00063, "#D6CFBE", .82, .21));
    clip.section(-.65f, 4, 1.11f, "#C6BFAF", .88, .2);
    clip.section(4, 6, 3.3f, grip);
    clip.section(6, 18, 3, rubber);
    clip.section(18, 22, 2.3f, rubber);
    clip.section(22, 28, 1.74f, grip);
    appendCatenaryCable(out, probe.at(35), probe.at(35) + QVector3D(0, .016f, .045f),
                        clip.at(56), clip.at(28), .00094, rubber, 14);
}

void resistorColorBands(double ohms, QString bands[4]) {
    static const char* eiaCols[10] = {
        "#18181A", // 0 Negro
        "#6D3B1A", // 1 Marrón
        "#C82424", // 2 Rojo
        "#E6781E", // 3 Naranja
        "#E8C822", // 4 Amarillo
        "#228C3C", // 5 Verde
        "#2264C8", // 6 Azul
        "#7E38B8", // 7 Violeta
        "#7E828A", // 8 Gris
        "#F2F2EE", // 9 Blanco
    };
    double v = std::max(1.0, ohms);
    int exp = static_cast<int>(std::floor(std::log10(v))) - 1;
    double norm = v / std::pow(10.0, exp);
    int digits = std::max(10, std::min(99, static_cast<int>(std::llround(norm))));
    int d1 = std::max(0, std::min(9, digits / 10));
    int d2 = std::max(0, std::min(9, digits % 10));
    int mult = std::max(0, std::min(9, exp));
    bands[0] = eiaCols[d1];
    bands[1] = eiaCols[d2];
    bands[2] = eiaCols[mult];
    bands[3] = "#D4AF37"; // 5% / precisión dorado
}

// IDs cannot derive from count alone after deleting a non-final item.
template<class Items>
std::string nextId(const Items& items, const std::string& prefix) {
    size_t number = items.size()+1;
    std::string id;
    do { id = prefix + std::to_string(number++); }
    while (std::any_of(items.begin(),items.end(),[&](const auto& item){return item.id == id;}));
    return id;
}

int nearestStepIndex(double val, const double* arr, int n) {
    int best = 0;
    double bestDiff = std::fabs(std::log10(std::max(1e-12, val)) - std::log10(arr[0]));
    for (int i = 1; i < n; ++i) {
        double d = std::fabs(std::log10(std::max(1e-12, val)) - std::log10(arr[i]));
        if (d < bestDiff) { bestDiff = d; best = i; }
    }
    return best;
}

} // namespace

void LabScreenTextureData::updateFromImage(const QImage& img, bool hasAlpha) {
    QImage rgba = img.mirrored(false, true).convertToFormat(QImage::Format_RGBA8888);
    setSize(rgba.size());
    setFormat(QQuick3DTextureData::RGBA8);
    setHasTransparency(hasAlpha);
    setTextureData(QByteArray(reinterpret_cast<const char*>(rgba.constBits()), rgba.sizeInBytes()));
}

LabBridge::LabBridge(QObject* parent) : QObject(parent) {
    m_scopeTex = new LabScreenTextureData();
    m_dmmTex = new LabScreenTextureData();
    m_hantekTex = new LabScreenTextureData();
    m_psuTex = new LabScreenTextureData();
    // UI-only blink: no advanceBench, no triggers or thermal steps.
    connect(&m_psuBlink,&QTimer::timeout,this,[this] {
        if (!psuSettingUp()) return;
        m_psuBlinkOn = !m_psuBlinkOn;
        m_psuTex->updateFromImage(paintPsuScreen(m_state,m_output,this));
    });
    m_state = lab::makePresetBench(0);
    m_savedProbeR = m_state.dmm.probeR;
    m_savedProbeB = m_state.dmm.probeB;
    recompute("Preset 0: Divisor 10 V / 1 MOhm / 1 MOhm (Sonda OFF)");
}

void LabBridge::setValidatedAssets(const ValidatedAssets& assets) {
    m_assets = assets;
    m_hasAssets = true;
    rebuildDynamicMeshes();
    emit stateChanged();
}

const lab::LabBenchOutput& LabBridge::displayScopeOutput() const {
    if ((!m_state.scope.run || m_state.scope.singleArmed) && m_hasFrozenScope) return m_frozenScopeOut;
    return m_output;
}

// Menu navigation never advances the solver, triggers an acquisition or clears HOLD.
void LabBridge::refreshScopePanel(const QString& message) {
    m_notice = message;
    if (m_scopeTex) m_scopeTex->updateFromImage(paintScopeScreen(m_state, displayScopeOutput(), this));
    ++m_tick;
    emit stateChanged();
}

void LabBridge::recompute(const QString& msg) {
    // Sincronizar acoplamiento eléctrico directo Arduino Uno <-> protoboard (MNA)
    bool hasArdRefs = m_arduinoCoupled;
    if (!hasArdRefs) {
        for (const auto& w : m_state.wires) {
            if (w.a.rfind("ARD:", 0) == 0 || w.b.rfind("ARD:", 0) == 0) { hasArdRefs = true; break; }
        }
        if (!hasArdRefs) {
            for (const auto& c : m_state.comps) {
                if (c.a.rfind("ARD:", 0) == 0 || c.b.rfind("ARD:", 0) == 0 || c.c.rfind("ARD:", 0) == 0) {
                    hasArdRefs = true; break;
                }
            }
        }
    }
    if (hasArdRefs) {
        m_state.externalPinVoltages.clear();
        m_state.externalPinResistances.clear();
        m_state.externalPinVoltages["ARD:5V"] = lab::mcu::ArduinoUno::kRail5V;
        m_state.externalPinResistances["ARD:5V"] = 0.2;
        m_state.externalPinVoltages["ARD:3V3"] = lab::mcu::ArduinoUno::kRail3V3;
        m_state.externalPinResistances["ARD:3V3"] = 0.5;
        m_state.externalPinVoltages["ARD:GND"] = 0.0;
        m_state.externalPinResistances["ARD:GND"] = 0.01;
        for (const auto& p : m_arduino.electricalPins()) {
            const std::string key = "ARD:" + p.name;
            m_state.externalPinVoltages[key] = p.theveninV;
            m_state.externalPinResistances[key] = p.theveninR;
        }
    } else {
        m_state.externalPinVoltages.clear();
        m_state.externalPinResistances.clear();
    }

    m_output = lab::advanceBench(m_state);

    if (hasArdRefs && !m_output.externalPinMeasuredV.empty()) {
        std::map<std::string, double> pinV, pinI;
        for (const auto& kv : m_output.externalPinMeasuredV) {
            if (kv.first.rfind("ARD:", 0) == 0) pinV[kv.first.substr(4)] = kv.second;
        }
        for (const auto& kv : m_output.externalPinMeasuredI) {
            if (kv.first.rfind("ARD:", 0) == 0) pinI[kv.first.substr(4)] = kv.second;
        }
        if (!pinV.empty()) m_arduino.applyExternalPinVoltages(pinV, pinI);
    }

    if (!m_state.dmm.probeR.empty()) m_savedProbeR = m_state.dmm.probeR;
    if (!m_state.dmm.probeB.empty()) m_savedProbeB = m_state.dmm.probeB;
    if (!msg.isEmpty()) m_notice = msg;

    if (m_state.dmm.hold && m_output.dmmConnected) {
        const auto& reading = m_output.dmmMain;
        const double threshold = std::abs(m_holdValue.value) * m_state.dmm.holdPct / 100.;
        if (!m_dmmHeld || reading.overload != m_holdValue.overload || reading.unit != m_holdValue.unit ||
            std::abs(reading.value - m_holdValue.value) > threshold) m_holdValue = reading;
        m_dmmHeld = true;
    } else m_dmmHeld = false;

    const bool capture = m_forceTrigger || m_output.triggerCrossed;
    if ((m_state.scope.run && (!m_state.scope.singleArmed || capture)) || !m_hasFrozenScope) {
        m_frozenScopeOut = m_output;
        m_hasFrozenScope = true;
    }
    if (m_state.scope.singleArmed && capture) {
        m_state.scope.singleArmed = false;
        m_state.scope.run = false; // Single congela tras capturar una adquisición válida
    }

    m_forceTrigger = false;
    // Math operates on the held acquisition in STOP, never on the live circuit.
    if (m_hasFrozenScope && (!m_state.scope.run || m_state.scope.singleArmed))
        lab::evaluateScopeMath(m_state.scope,m_frozenScopeOut);
    const lab::LabBenchOutput& scopeDisp = displayScopeOutput();
    if (m_scopeTex) m_scopeTex->updateFromImage(paintScopeScreen(m_state, scopeDisp, this));
    if (m_dmmTex) m_dmmTex->updateFromImage(paintDmmScreen(m_state, m_output, this));
    if (m_hantekTex) m_hantekTex->updateFromImage(paintHantekScreen(m_state, m_output, m_hanParam, this));
    if (m_psuTex) m_psuTex->updateFromImage(paintPsuScreen(m_state, m_output, this));

    // Esquemático 2D SVG vivo en memoria solo cuando el panel está abierto (cero overhead en reposo)
    if (m_schematicActive) {
        std::string title = m_state.tecLabId.empty()
            ? ("TEC EL-2110 · Preset " + std::to_string(m_state.presetId))
            : ("TEC EL-2110 · " + m_state.tecLabId);
        std::string svg = lab::schematics::exportBenchSchematicSvg(m_state, &m_output, title);
        QByteArray b64 = QByteArray::fromStdString(svg).toBase64();
        m_schematicSvgDataUri = QString("data:image/svg+xml;base64,") + QString::fromLatin1(b64);
        emit schematicChanged();
    }

    // Actualizar evaluación de rúbrica solo si hay una práctica EL-2110 activa
    if (!m_state.tecLabId.empty()) {
        auto ev = lab::electronics::evaluateTecLab(m_state.tecLabId, m_state, m_output);
        QJsonDocument doc = QJsonDocument::fromJson(QByteArray::fromStdString(lab::electronics::tecLabEvaluationToJson(ev)));
        m_lastTecEval = doc.object().toVariantMap();
        emit tecLabChanged();
    } else if (!m_lastTecEval.isEmpty()) {
        m_lastTecEval.clear();
        emit tecLabChanged();
    }

    if (hasArdRefs) emit arduinoChanged();

    rebuildDynamicMeshes();
    ++m_tick;
    emit stateChanged();
}

QString LabBridge::dmmText() const {
    if (dmmProbes() && lowJack() && fuseOpen()) return "FUSIBLE ABIERTO";
    if (jackMismatch()) return "REVISAR BORNE";
    if (!m_output.dmmConnected) return dmmProbes() ? "MISMO NODO" : "SIN PUNTAS";
    return QString::fromStdString(displayedReading().formatted) + " " + QString::fromStdString(displayedReading().unit);
}

QVariantList LabBridge::panelAreas() const {
    // Anchored to existing meshes; no new external model files are required.
    struct Area { const char *id, *mesh; QVector3D pt; float w, h; };
    static const Area areas[] = {
#include "PanelAreas.inc"
    };
    QVariantList result;
    for (const auto& a : areas) {
        const QString id = a.id;
        for (const auto& c : m_assets.controls) {
            if (id.left(4) != c.id.left(4)) continue;
            const QVector3D p = a.pt + c.normal * .0026f;
            QVariantMap area = quatToMap(c.quat);
            area["id"] = id;
            area["px"] = p.x(); area["py"] = p.y(); area["pz"] = p.z();
            area["w"] = a.w; area["h"] = a.h;
            result << area;
            break;
        }
    }
    return result;
}

QVariantMap LabBridge::controlAngles() const {
    QVariantMap out;
    out["GDS_KNOB_CH1_VDIV"] = controlAngleDeg("GDS_KNOB_CH1_VDIV");
    out["GDS_KNOB_CH2_VDIV"] = controlAngleDeg("GDS_KNOB_CH2_VDIV");
    out["GDS_KNOB_SDIV"]     = controlAngleDeg("GDS_KNOB_SDIV");
    out["GDS_KNOB_TRIG"]     = controlAngleDeg("GDS_KNOB_TRIG");
    out["GDS_KNOB_VPOS1"]    = controlAngleDeg("GDS_KNOB_VPOS1");
    out["GDS_KNOB_VPOS2"]    = controlAngleDeg("GDS_KNOB_VPOS2");
    out["GDS_KNOB_HPOS"]     = controlAngleDeg("GDS_KNOB_HPOS");
    out["GDS_KNOB_VARIABLE"] = controlAngleDeg("GDS_KNOB_VARIABLE");
    out["GPE_KNOB_CH1_V"]    = controlAngleDeg("GPE_KNOB_CH1_V");
    out["GPE_KNOB_CH1_I"]    = controlAngleDeg("GPE_KNOB_CH1_I");
    out["GPE_KNOB_CH2_V"]    = controlAngleDeg("GPE_KNOB_CH2_V");
    out["GPE_KNOB_CH2_I"]    = controlAngleDeg("GPE_KNOB_CH2_I");
    out["HAN_KNOB_MAIN"]     = controlAngleDeg("HAN_KNOB_MAIN");
    return out;
}

double LabBridge::controlAngleDeg(const QString& id) const {
    if (id == "GDS_KNOB_CH1_VDIV") return -135.0 + nearestStepIndex(m_state.scope.vdiv1, kScopeVdivSteps, 11) * 27.0;
    if (id == "GDS_KNOB_CH2_VDIV") return -135.0 + nearestStepIndex(m_state.scope.vdiv2, kScopeVdivSteps, 11) * 27.0;
    if (id == "GDS_KNOB_SDIV")     return -135.0 + nearestStepIndex(m_state.scope.sdiv, kScopeSdivSteps, 19) * 15.0;
    if (id == "GDS_KNOB_TRIG")     return std::max(-140.0, std::min(140.0, m_state.scope.trigLevel * 22.0));
    if (id == "GDS_KNOB_VPOS1")    return std::max(-140.0, std::min(140.0, m_state.scope.offset1Div * 30.0));
    if (id == "GDS_KNOB_VPOS2")    return std::max(-140.0, std::min(140.0, m_state.scope.offset2Div * 30.0));
    if (id == "GDS_KNOB_HPOS")     return std::max(-140.0, std::min(140.0, m_state.scope.hPosDiv * 32.0));
    if (id == "GDS_KNOB_VARIABLE" && measureMenu()) return 30. * m_measures.index;
    if (id == "GDS_KNOB_VARIABLE") return m_state.scope.cursorsOn ? m_state.scope.cx2Div * 32.0 : std::fmod(m_state.scope.trigLevel * 90.0, 360.0);
    if (id == "GPE_KNOB_CH1_V")    return -135.0 + (m_state.psu.voltage / 32.0) * 270.0;
    if (id == "GPE_KNOB_CH1_I")    return -135.0 + (m_state.psu.ilimit / lab::PsuState::ratedA) * 270.0;
    // The slave follows CH1 electrically, not mechanically. Keep the passive
    // shaft at the independent setting even when the readout is tracking.
    if (id == "GPE_KNOB_CH2_V")    return -135.0 + (m_state.psu.ch2Voltage / 32.0) * 270.0;
    if (id == "GPE_KNOB_CH2_I")    return -135.0 + (m_state.psu.ch2Ilimit / lab::PsuState::ratedA) * 270.0;
    if (id == "HAN_KNOB_MAIN") return m_hanAngle;
    return 0.0;
}

bool LabBridge::controlDepressed(const QString& id) const {
    if (id == "GDS_BTN_RUNSTOP")  return !m_state.scope.run;
    if (id == "GDS_BTN_CH1")      return m_state.scope.ch1On;
    if (id == "GDS_BTN_CH2")      return m_state.scope.ch2On;
    if (id == "GDS_BTN_MEASURE")  return m_state.scope.measureMenu;
    if (id == "GDS_BTN_CURSOR")   return m_state.scope.cursorsOn;
    if (id == "GDS_BTN_FFT")      return false; // APP on the actual panel
    if (id == "GDS_BTN_MATH")     return m_mathMenu || m_state.scope.mathMode || m_state.scope.fftOn;
    if (id == "GDS_BTN_ACQUIRE")  return m_state.scope.highResAcq;
    if (id == "GPE_BTN_SERIES")   return m_leftIn;
    if (id == "GPE_BTN_PARALLEL") return m_state.psu.mode != 0;
    if (id == "GPE_BTN_OUTPUT")   return m_state.psu.on;
    if (id == "HAN_BTN_OUT1")     return m_state.genPower && m_state.gen.on;
    if (id == "GDM_BTN_HOLD")     return m_state.dmm.hold;
    if (id == "GDM_BTN_REL")      return m_state.dmm.rel;
    if (id == "GDM_BTN_2ND")      return m_dmmSecond;
    if (id == "GDM_BTN_SHIFT")    return m_dmmShift;
    if (id == "GPE_BTN_SETVIEW")  return m_psuView;
    if (id == "HAN_BTN_OUT2")     return m_state.genPower && m_state.gen2.on;
    return id == m_lastPressedBtn;
}

QString LabBridge::controlHint(const QString& id) const {
    if (id == "GDS_KNOB_CH1_VDIV") return QString("GDS CH1 Escala Vertical: %1 V/div (rueda/arrastrar)").arg(m_state.scope.vdiv1);
    if (id == "GDS_KNOB_CH2_VDIV") return QString("GDS CH2 Escala Vertical: %1 V/div").arg(m_state.scope.vdiv2);
    if (id == "GDS_KNOB_SDIV")     return QString("GDS Base de Tiempo: %1 s/div").arg(m_state.scope.sdiv);
    if (id == "GDS_KNOB_HPOS")     return QString("GDS Posición Horizontal: %1 div").arg(m_state.scope.hPosDiv, 0, 'f', 2);
    if (id == "GDS_BTN_SELECT") return "GDS Select: confirmar la selección en Measure";
    if (id == "GDS_BTN_MEASURE") return "GDS Measure: añadir o quitar mediciones";
    if (measureMenu()) {
        if (id == "GDS_KNOB_VARIABLE") return "Measure: gire VARIABLE y pulse Select";
        if (id == "GDS_SK_COUPLING") return "Add Measurement";
        if (id == "GDS_SK_FFT") return "Remove Measurement";
        if (id.startsWith("GDS_SK_")) return "Measure: opción no emulada";
        if (id.startsWith("GDS_SIDE_")) return "Measure: tecla lateral " + id.right(1);
    }
    if (id == "GDS_KNOB_VARIABLE") return m_state.scope.cursorsOn ? QString("GDS Cursor X2: %1 div").arg(m_state.scope.cx2Div, 0, 'f', 2) : "GDS Ajuste Fino Trigger (Variable)";
    if (id == "GDS_BTN_ACQUIRE")  return m_state.scope.highResAcq ? "GDS Adquisición: High-Res" : "GDS Adquisición: Sample";
    if (id == "GDS_KNOB_TRIG")     return QString("GDS Nivel Trigger: %1 V").arg(m_state.scope.trigLevel, 0, 'f', 2);
    if (id == "GDS_BTN_RUNSTOP")   return m_state.scope.run ? "GDS Run/Stop (activo -> clic congela)" : "GDS Stop (congelado -> clic reanuda)";
    if (id == "GDS_BTN_SINGLE")    return "GDS Single (captura única y congela)";
    if (id == "GDS_BTN_AUTOSET")   return "GDS Autoset (ajusta V/div y s/div)";
    if (id=="GDS_BTN_FFT") return "GDS APP: aplicaciones no emuladas";
    if (id=="GDS_BTN_MATH") return "GDS MATH: canales, suma, resta y FFT";
    if (id.startsWith("GDS_SIDE_")) return m_mathMenu ? "MATH: tecla lateral "+id.right(1) : "Tecla lateral: abra MATH";
    if (m_mathMenu && id.startsWith("GDS_SK_")) return "MATH: "+id.mid(7);
    if (id == "GDS_SK_PROBE") return "GDS: factor de pantalla (sin cambiar la carga)";
    if (id == "GDS_JACK_CH1") return QString("GDS Sonda CH1: %1 (clic alterna off/1x/10x/bnc)").arg(probe1());
    if (id == "GDM_BTN_DCV")       return "GDM-8341 DCV / DCI (con SHIFT)";
    if (id == "GDM_BTN_FREQ")      return "GDM Hz/P: frecuencia y período, rango de entrada en voltios";
    if (id == "GDM_BTN_2ND")       return "GDM: editar lectura secundaria. Mantenga 1 s para salir";
    if (id == "GDM_BTN_SHIFT") return "SHIFT: DCV/ACV alternan a DCI/ACI";
    if (id.startsWith("GPE_")) {
        if (psuSettingUp()) return "SET VIEW: alternar; ON/OFF: confirmar; POWER: cancelar";
        if (!m_psuPower && id == "GPE_BTN_SETVIEW") return "Arrastre SET VIEW hasta POWER: 3 o 4 digitos";
        if (!m_psuPower && id == "GPE_BTN_OUTPUT") return "Arrastre ON/OFF hasta POWER: salida al encender";
        if (id == "GPE_BTN_POWER") return m_psuPower ? "POWER: apagar fuente" :
            (m_psuStartup ? "POWER: al encender se activa la salida" : "POWER: encender con salida OFF");
        if (id=="GPE_KNOB_CH2_V" && psuMode()!=0) return "Seguimiento: ajuste la tension con CH1";
        if (id=="GPE_KNOB_CH2_I" && psuMode()==2) return "Paralelo: ajuste la corriente con CH1";
    }
    if (id == "HAN_BTN_OUT2") return m_state.gen2.on ? "Hantek Salida CH2 ON" : "Hantek Salida CH2 OFF";
    if (id.startsWith("HAN_SK_")) {
        const int slotIndex=QStringList{"HAN_SK_BACK","HAN_SK_FREQ","HAN_SK_AMP","HAN_SK_OFFSET",
                                        "HAN_SK_PHASE","HAN_SK_WAVE"}.indexOf(id);
        const QString key=hanSoftkeys().value(slotIndex).simplified();
        return key.isEmpty() ? QString("Sin asignación en este menú") : QString("Hantek: ")+key;
    }
    if (id=="HAN_BTN_MOD" || id=="HAN_BTN_SWEEP" || id=="HAN_BTN_BURST" || id=="HAN_BTN_TRIGGER")
        return id.mid(8)+": función no emulada";
    if (id=="HAN_BTN_LEFT" || id=="HAN_BTN_RIGHT") return "Mover el cursor decimal";
    if (id.startsWith("HAN_BTN_KEY_")) return "Teclado: confirmar con la unidad de la pantalla";
    if (id == "GDM_JACK_MA") return "Borne 0,5 A · conexión física de la punta roja";
    if (id == "GDM_JACK_V" && lowJack()) return "Mover punta roja al borne V";
    if (id == "GDM_JACK_V")        return dmmProbes() ? "GDM Puntas conectadas (clic retira)" : "GDM Puntas desconectadas (clic conecta)";
    if (id == "GPE_KNOB_CH1_V")    return QString("GPE-2323 CH1 Voltaje: %1 V (rueda/arrastrar)").arg(m_state.psu.voltage, 0, 'f', 2);
    if (id == "GPE_KNOB_CH1_I")    return QString("GPE-2323 CH1 Corriente límite: %1 A").arg(m_state.psu.ilimit, 0, 'f', 2);
    if (id == "GPE_KNOB_CH2_V")    return QString("GPE-2323 CH2 Voltaje: %1 V").arg(psuCh2Voltage(), 0, 'f', 2);
    if (id == "GPE_KNOB_CH2_I")    return QString("GPE-2323 CH2 Corriente límite: %1 A").arg(psuCh2Ilimit(), 0, 'f', 2);
    if (id == "GPE_BTN_SERIES")    return "Tracking izquierdo: serie / paralelo si el derecho está dentro";
    if (id == "GPE_BTN_PARALLEL")  return "Tracking derecho: independiente / seguimiento";
    if (id == "GPE_BTN_SETVIEW")   return "SET VIEW: consultar V/I. Mantenga 2 s para bloquear tensión";
    if (id == "GPE_BTN_OUTPUT")    return m_state.psu.on ? "GPE-2323 Salida ON" : "GPE-2323 Salida OFF";
    if (id == "HAN_KNOB_MAIN")     return QString("Hantek Dial (%1): ajusta parámetro activo").arg(m_hanParam);
    if (id == "HAN_BTN_OUT1")      return m_state.gen.on ? "Hantek Salida CH1 ON" : "Hantek Salida CH1 OFF";
    if (id == "HAN_BTN_CHANNEL") return "CH1/2: cambia el canal editado sin apagar las salidas";
    if (id == "HAN_BTN_HELP") return "?: ayuda de la siguiente tecla";
    if (id == "HAN_BTN_DEFAULT") return "P: reinicia ambos canales y apaga sus salidas";
    if (id == "HAN_BTN_LOAD") return "Setting: parámetros de la señal";
    if (id == "HAN_BTN_UTILITY") return "Utility: impedancia y unidades";
    if (id == "HAN_BTN_WAVE")      return QString("Hantek Forma de onda: %1").arg(genWave());
    return id;
}

QString LabBridge::activateControl(const QString& controlId, int deltaSteps) {
    if (controlId.isEmpty()) return {};
    m_lastPressedBtn = controlId;
    const int dir = (deltaSteps == 0) ? 1 : (deltaSteps > 0 ? 1 : -1);
    const int mag = std::max(1, std::abs(deltaSteps));

    // --- GDS-1202B (Perillas 1-2-5 bidireccionales y botones) ---
    // GDS-1000B, pp. 18-19, 42, 44: only a push returns these encoders to zero.
    if (deltaSteps == 0 && controlId.startsWith("GDS_KNOB_")) {
        auto& sc = m_state.scope;
        double* position = controlId == "GDS_KNOB_HPOS" ? &sc.hPosDiv :
                           controlId == "GDS_KNOB_VPOS1" ? &sc.offset1Div :
                           controlId == "GDS_KNOB_VPOS2" ? &sc.offset2Div :
                           controlId == "GDS_KNOB_TRIG" ? &sc.trigLevel : nullptr;
        if (position) {
            *position = 0.;
            recompute("GDS Push to Zero: " + controlId.mid(9));
            return m_notice;
        }
    }
    if (measureMenu()) {
        if (controlId == "GDS_SK_COUPLING" || controlId == "GDS_SK_FFT") {
            m_measures.open(controlId == "GDS_SK_COUPLING" ? GdsMeasurements::Page::Add : GdsMeasurements::Page::Remove);
            refreshScopePanel("Measure: elija una opción lateral");
            return m_notice;
        }
        if (controlId.startsWith("GDS_SK_") || controlId.startsWith("GDS_SIDE_") ||
            controlId == "GDS_KNOB_VARIABLE" || controlId == "GDS_BTN_SELECT") {
            if (controlId == "GDS_KNOB_VARIABLE") refreshScopePanel(m_measures.rotate(dir));
            else if (controlId == "GDS_BTN_SELECT") refreshScopePanel(m_measures.confirm());
            else if (controlId.startsWith("GDS_SIDE_")) refreshScopePanel(m_measures.side(controlId.right(1).toInt()));
            else refreshScopePanel("Measure: opción no emulada");
            return m_notice;
        }
        if (controlId == "GDS_BTN_MENU_OFF") {
            if (m_measures.page == GdsMeasurements::Page::None) m_state.scope.measureMenu = false;
            m_measures.closeSide();
            refreshScopePanel("Measure: menú reducido");
            return m_notice;
        }
        if (controlId == "GDS_BTN_MATH" || controlId == "GDS_BTN_TRIG_SLOPE") {
            m_state.scope.measureMenu = false;
            m_measures.closeSide();
        }
    }
    if (controlId == "GDS_BTN_SELECT") {
        refreshScopePanel("Select: abra una lista en Measure");
        return m_notice;
    }
    if (controlId=="GDS_BTN_MATH") {
        auto& sc=m_state.scope;
        m_triggerMenu=false;
        sc.measureMenu=false;
        if (m_mathMenu) { sc.mathMode=0; sc.fftOn=false; }
        m_mathMenu=!m_mathMenu; m_mathAdjust=0;
        recompute(m_mathMenu?"MATH: seleccione Math o FFT abajo":"MATH apagado");
        return m_notice;
    }
    if (m_mathMenu && (controlId.startsWith("GDS_SK_") || controlId.startsWith("GDS_SIDE_") ||
                     (controlId=="GDS_KNOB_VARIABLE" && m_mathAdjust))) {
        auto& sc=m_state.scope;
        if (controlId=="GDS_SK_COUPLING") {
            sc.fftOn=false;
            if (!sc.mathMode) sc.mathMode=2;
            m_mathAdjust=0;
        } else if (controlId=="GDS_SK_FFT") {
            sc.fftOn=true; sc.mathMode=0; m_mathAdjust=0;
        } else if (sc.mathMode) {
            if (controlId=="GDS_SIDE_1") sc.mathA=3-sc.mathA;
            if (controlId=="GDS_SIDE_2") sc.mathMode=(sc.mathMode == 2 ? 1 : 2);
            if (controlId=="GDS_SIDE_3") sc.mathB=3-sc.mathB;
            if (controlId=="GDS_SIDE_4") m_mathAdjust=1;
            if (controlId=="GDS_SIDE_5") m_mathAdjust=2;
            if (controlId=="GDS_KNOB_VARIABLE" && m_mathAdjust==1)
                sc.mathY=std::clamp(sc.mathY+dir*.25,-12.,12.);
            if (controlId=="GDS_KNOB_VARIABLE" && m_mathAdjust==2)
                sc.mathVdiv=kScopeVdivSteps[std::clamp(nearestStepIndex(sc.mathVdiv,kScopeVdivSteps,11)+dir,0,10)];
        }
        recompute(sc.fftOn ? "FFT de CH1" : (m_mathAdjust ? "MATH: ajuste con VARIABLE" : "MATH de canales de voltaje"));
        return m_notice;
    }
    if (controlId == "GDS_KNOB_CH1_VDIV") {
        int idx = nearestStepIndex(m_state.scope.vdiv1, kScopeVdivSteps, 11);
        idx = std::max(0, std::min(10, idx + dir));
        m_state.scope.vdiv1 = kScopeVdivSteps[idx];
        recompute(QString("GDS CH1 -> %1 V/div").arg(m_state.scope.vdiv1));
        return m_notice;
    }
    if (controlId == "GDS_KNOB_CH2_VDIV") {
        int idx = nearestStepIndex(m_state.scope.vdiv2, kScopeVdivSteps, 11);
        idx = std::max(0, std::min(10, idx + dir));
        m_state.scope.vdiv2 = kScopeVdivSteps[idx];
        recompute(QString("GDS CH2 -> %1 V/div").arg(m_state.scope.vdiv2));
        return m_notice;
    }
    if (controlId == "GDS_KNOB_SDIV") {
        int idx = nearestStepIndex(m_state.scope.sdiv, kScopeSdivSteps, 19);
        idx = std::max(0, std::min(18, idx + dir));
        m_state.scope.sdiv = kScopeSdivSteps[idx];
        recompute(QString("GDS Time -> %1 s/div").arg(m_state.scope.sdiv));
        return m_notice;
    }
    if (controlId == "GDS_KNOB_TRIG") {
        m_state.scope.trigLevel = std::max(-20.0, std::min(20.0, m_state.scope.trigLevel + dir * 0.25 * std::max(0.2, m_state.scope.vdiv1)));
        recompute(QString("GDS Trig Level -> %1 V").arg(m_state.scope.trigLevel, 0, 'f', 2));
        return m_notice;
    }
    if (controlId == "GDS_KNOB_VPOS1") {
        m_state.scope.offset1Div = std::max(-4.0, std::min(4.0, m_state.scope.offset1Div + dir * 0.25));
        recompute(QString("GDS Pos CH1 -> %1 div").arg(m_state.scope.offset1Div, 0, 'f', 2));
        return m_notice;
    }
    if (controlId == "GDS_KNOB_VPOS2") {
        m_state.scope.offset2Div = std::max(-4.0, std::min(4.0, m_state.scope.offset2Div + dir * 0.25));
        recompute(QString("GDS Pos CH2 -> %1 div").arg(m_state.scope.offset2Div, 0, 'f', 2));
        return m_notice;
    }
    if (controlId == "GDS_KNOB_HPOS") {
        m_state.scope.hPosDiv = std::max(-4.0, std::min(4.0, m_state.scope.hPosDiv + dir * 0.25));
        recompute(QString("GDS Pos Horizontal -> %1 div").arg(m_state.scope.hPosDiv, 0, 'f', 2));
        return m_notice;
    }
    if (controlId == "GDS_KNOB_VARIABLE") {
        if (m_state.scope.cursorsOn) {
            m_state.scope.cx2Div = std::max(-4.5, std::min(4.5, m_state.scope.cx2Div + dir * 0.25));
            recompute(QString("GDS Cursor X2 -> %1 div").arg(m_state.scope.cx2Div, 0, 'f', 2));
        } else {
            m_state.scope.trigLevel = std::max(-20.0, std::min(20.0, m_state.scope.trigLevel + dir * 0.05 * std::max(0.2, m_state.scope.vdiv1)));
            recompute(QString("GDS Trigger Fino -> %1 V").arg(m_state.scope.trigLevel, 0, 'f', 3));
        }
        return m_notice;
    }
    if (controlId == "GDS_BTN_AUTOSET")  { toggleScopeFlag("autoset"); return m_notice; }
    if (controlId == "GDS_BTN_RUNSTOP")  { toggleScopeFlag("run"); return m_notice; }
    if (controlId == "GDS_BTN_SINGLE")   { toggleScopeFlag("single"); return m_notice; }
    if (controlId == "GDS_BTN_DEFAULT")  { toggleScopeFlag("default"); return m_notice; }
    if (controlId == "GDS_BTN_MEASURE")  { toggleScopeFlag("menu"); return m_notice; }
    if (controlId == "GDS_BTN_CURSOR")   { toggleScopeFlag("cursors"); return m_notice; }
    if (controlId == "GDS_BTN_FFT") { recompute("APP no emulada. FFT se elige en MATH."); return m_notice; }
    if (controlId == "GDS_BTN_ACQUIRE")  {
        // Primer clic conmuta Sample (0) -> High-Res (3) para compatibilidad directa, luego Peak (1) -> Avg (2) -> Sample (0)
        static const int kNextAcq[4] = {3, 2, 0, 1};
        m_state.scope.acqMode = kNextAcq[std::clamp(m_state.scope.acqMode, 0, 3)];
        m_state.scope.highResAcq = (m_state.scope.acqMode == 3);
        static const char* kAcqNames[4] = {"Sample", "Peak Detect", "Average", "High-Res"};
        recompute(QString("GDS Adquisición -> %1").arg(kAcqNames[m_state.scope.acqMode]));
        return m_notice;
    }
    if (controlId == "GDS_BTN_CH1")      { toggleScopeFlag("ch1"); return m_notice; }
    if (controlId == "GDS_BTN_CH2")      { toggleScopeFlag("ch2"); return m_notice; }
    if (controlId == "GDS_BTN_TRIG_SLOPE") { m_mathMenu=false; m_triggerMenu = !m_triggerMenu; recompute("Trigger"); return m_notice; }
    if (controlId == "GDS_BTN_MENU_OFF") {
        m_mathMenu=false; m_triggerMenu = false; m_state.scope.measureMenu = false;
        recompute("GDS: menú cerrado"); return m_notice;
    }

    if (m_triggerMenu && controlId.startsWith("GDS_SK_")) {
        if (controlId == "GDS_SK_COUPLING") m_state.scope.trigSource = 3 - m_state.scope.trigSource;
        if (controlId == "GDS_SK_INVERT") m_state.scope.trigSlope = 1 - m_state.scope.trigSlope;
        if (controlId == "GDS_SK_BWLIMIT") m_state.scope.trigMode = 1 - m_state.scope.trigMode;
        if (controlId == "GDS_SK_PROBE") m_triggerMenu = false;
        recompute("GDS: configuración del disparo"); return m_notice;
    }
    if (controlId == "GDS_BTN_TRIG_50")  {
        const auto& held = displayScopeOutput();
        const bool second = m_state.scope.trigSource == 2;
        const auto& acq = second ? held.ch2Acq : held.ch1Acq;
        if (acq.samples.empty() || !(second ? held.ch2Connected : held.ch1Connected)) {
            refreshScopePanel("Trigger 50 %: fuente desconectada");
            return m_notice;
        }
        const bool inverted = second ? m_state.scope.invert2 : m_state.scope.invert1;
        // Trigger comparisons use the input before display inversion (lab_circuit.cpp).
        m_state.scope.trigLevel = (acq.stats.vmax + acq.stats.vmin) * (inverted ? -.5 : .5);
        recompute(QString("GDS Trigger 50 % -> %1 V").arg(m_state.scope.trigLevel, 0, 'f', 2));
        return m_notice;
    }
    if (controlId == "GDS_BTN_TRIG_FORCE") { m_forceTrigger = true; recompute("GDS Force-Trig"); return m_notice; }
    if (controlId == "GDS_SK_COUPLING")  { cycleScopeCoupling(); return m_notice; }
    if (controlId == "GDS_SK_INVERT")    { toggleScopeFlag("invert"); return m_notice; }
    if (controlId == "GDS_SK_BWLIMIT")   { toggleScopeFlag("bw"); return m_notice; }
    if (controlId == "GDS_SK_PROBE" || controlId == "GDS_JACK_CH1") {
        QString next = (m_state.scope.probe1 == "off") ? "1x" : (m_state.scope.probe1 == "1x" ? "10x" : (m_state.scope.probe1 == "10x" ? "bnc" : "off"));
        if (controlId == "GDS_SK_PROBE") {
            setScreenAttn(m_state.scope.screenAttn1 == 1 ? 10 : 1);
            return m_notice;
        }
        setProbe(next);
        return m_notice;
    }
    if (controlId == "GDS_JACK_CH2") {
        m_state.scope.ch2On = m_state.scope.probe2=="off";
        m_state.scope.probe2 = m_state.scope.ch2On ? "1x" : "off";
        m_state.scope.screenAttn2=1;
        recompute(m_state.scope.ch2On ? "GDS Sonda CH2 -> 1x" : "GDS CH2 OFF");
        return m_notice;
    }

    // --- GDM-8341 ---
    if (controlId == "GDM_BTN_SHIFT") { m_dmmShift = !m_dmmShift; recompute("SHIFT"); return m_notice; }
    if (controlId == "GDM_BTN_2ND") { m_dmmSecond = !m_dmmSecond; recompute("GDM: lectura secundaria"); return m_notice; }
    if (m_dmmSecond && (controlId == "GDM_BTN_DCV" || controlId == "GDM_BTN_ACV" ||
            controlId == "GDM_BTN_FREQ" || controlId == "GDM_BTN_OHM" || controlId == "GDM_BTN_DIODE" ||
            controlId == "GDM_BTN_RANGE_UP" || controlId == "GDM_BTN_RANGE_DN" || controlId == "GDM_BTN_AUTO")) {
        auto key=controlId.mid(8);
        const auto main=dmmMode();
        if (key=="FREQ" && m_state.dmm.secondary=="FREQ") key="PERIOD";
        const bool ok = !m_dmmShift && ((main=="ACV" && (key=="DCV" || key=="FREQ" || key=="PERIOD")) ||
            ((main=="DCV" || main=="FREQ" || main=="PERIOD") && key=="ACV"));
        m_dmmShift=false;
        if (ok) {
            m_state.dmm.secondary=key.toStdString();
            m_state.dmm.hold=false;
        }
        recompute(ok ? QString("GDM 2ND: %1").arg(key) : "Combinación no implementada: 2ND para volver a la lectura primaria");
        return m_notice;
    }
    if (controlId == "GDM_BTN_DCV") { setDmmMode(m_dmmShift ? "DCI" : "DCV"); return m_notice; }
    if (controlId == "GDM_BTN_ACV") { setDmmMode(m_dmmShift ? "ACI" : "ACV"); return m_notice; }
    if (controlId == "GDM_BTN_OHM" || controlId == "GDM_BTN_DIODE") {
        if (m_dmmShift) {
            m_dmmShift = false;
            if (controlId == "GDM_BTN_OHM") setDmmMode("DBM");
            else setDmmMode("DCACV");
            return m_notice;
        }
        if (controlId == "GDM_BTN_OHM") setDmmMode(dmmMode() == "OHM" ? "CONT" : "OHM");
        else setDmmMode(dmmMode() == "DIODE" ? "CAP" : "DIODE");
        return m_notice;
    }
    if (m_dmmShift && (controlId=="GDM_BTN_FREQ" || controlId=="GDM_BTN_REL" || controlId=="GDM_BTN_HOLD")) {
        m_dmmShift=false;
        if (controlId=="GDM_BTN_REL") { toggleDmmMinMax(); return m_notice; }
        recompute(controlId=="GDM_BTN_FREQ" ? "GDM-8341 no tiene TEMP" : "GDM: COMP pendiente");
        return m_notice;
    }
    if (controlId == "GDM_BTN_FREQ") {
        const auto old=dmmMode();
        const auto span=m_state.dmm.manualFullScale;
        setDmmMode(old=="FREQ" ? "PERIOD" : "FREQ");
        if ((old=="FREQ" || old=="PERIOD") && span>0.) { m_state.dmm.manualFullScale=span; recompute(); }
        return m_notice;
    }
    if (m_state.dmm.hold && (controlId == "GDM_BTN_RANGE_UP" || controlId == "GDM_BTN_RANGE_DN")) {
        auto& pct = m_state.dmm.holdPct;
        pct = std::clamp(pct * (controlId.endsWith("_UP") ? 10. : .1), .01, 10.);
        recompute(QString("GDM HOLD %1%").arg(pct)); return m_notice;
    }
    if (controlId == "GDM_BTN_REL")      { toggleDmmFlag("rel"); return m_notice; }
    if (controlId == "GDM_BTN_HOLD")     { toggleDmmFlag("hold"); return m_notice; }
    if (controlId=="GDM_BTN_AUTO" || controlId=="GDM_BTN_RANGE_UP" || controlId=="GDM_BTN_RANGE_DN") {
        // Range in counter mode refers to the input (volts), never Hz or seconds.
        const auto mode=dmmMode();
        std::vector<double> spans;
        if (mode=="DCV") spans={.5,5.,50.,500.,1000.};
        else if (mode=="ACV" || mode=="FREQ" || mode=="PERIOD") spans={.5,5.,50.,500.,750.};
        else if (mode=="DCI" || mode=="ACI") spans={.0005,.005,.05,.5}; // low jack only
        else if (mode=="OHM") spans={500.,5e3,50e3,500e3,5e6,50e6};
        else if (mode=="CAP") spans={5e-9,50e-9,500e-9,5e-6,50e-6};
        else { recompute("GDM: rango fijo"); return m_notice; }
        auto& fs=m_state.dmm.manualFullScale;
        const double active=fs>0. ? fs : m_output.dmmMain.fullScale;
        const auto pos=std::lower_bound(spans.begin(),spans.end(),active);
        int i=std::min(int(pos-spans.begin()),int(spans.size())-1);
        if (controlId=="GDM_BTN_AUTO") fs=fs>0. ? 0. : spans[i];
        else {
            i=std::clamp(i+(controlId.endsWith("_UP") ? 1 : -1),0,int(spans.size())-1);
            fs=spans[i];
        }
        recompute(fs>0. ? "GDM: rango manual" : "GDM: rango AUTO"); return m_notice;
    }
    if (controlId=="GDM_JACK_V" || controlId=="GDM_JACK_MA") {
        const bool low=controlId=="GDM_JACK_MA";
        const bool move=low!=m_state.dmm.lowJack;
        m_state.dmm.lowJack=low;
        if (move && dmmProbes()) recompute(low?"Punta roja: 0,5 A":"Punta roja: V");
        else setDmmProbes(!dmmProbes());
        return m_notice;
    }

    if (controlId == "GPE_BTN_POWER") {
        m_psuBlink.stop();
        m_psuSetup = PsuSetup::None; // unconfirmed choice discarded
        m_psuPower = !m_psuPower;
        m_psuView = m_psuLock = false;
        m_state.psu.on = m_psuPower && m_psuStartup;
        recompute(!m_psuPower ? "GPE apagada. Arrastre SET VIEW u ON/OFF a POWER para configurar" :
                  (m_state.psu.on ? "GPE: arranque con salida ON" : "GPE: conectado, salida OFF"));
        return m_notice;
    }
    if (controlId.startsWith("GPE_") && !m_psuPower) return "GPE OFF";
    if (controlId.startsWith("GPE_") && psuSettingUp()) {
        if (controlId=="GPE_BTN_SETVIEW") {
            m_psuChoice = !m_psuChoice;
            m_psuBlinkOn = true;
            m_psuBlink.start();
            m_notice = m_psuSetup==PsuSetup::Resolution ?
                (m_psuChoice ? "LCD: 4 digitos" : "LCD: 3 digitos") :
                (m_psuChoice ? "Proximo encendido: salida ON" : "Proximo encendido: salida OFF");
            m_notice += ". ON/OFF confirma; POWER cancela";
        } else if (controlId=="GPE_BTN_OUTPUT") {
            if (m_psuSetup==PsuSetup::Resolution) m_psuFour=m_psuChoice;
            else m_psuStartup=m_psuChoice;
            m_psuBlink.stop();
            m_psuSetup=PsuSetup::None;
            m_notice = m_psuStartup ? "Guardado. Salida OFF ahora; proximo encendido ON"
                                    : "Guardado. Salida OFF ahora y al encender";
        } else return m_notice;
        m_psuTex->updateFromImage(paintPsuScreen(m_state,m_output,this));
        ++m_tick;
        emit stateChanged();
        return m_notice;
    }
    // Disabled controls must not clear SET VIEW or alter the independent setpoint.
    if ((controlId=="GPE_KNOB_CH2_V" && psuMode()!=0) ||
        (controlId=="GPE_KNOB_CH2_I" && psuMode()==2)) return controlHint(controlId);
    if (controlId == "GPE_BTN_SETVIEW") {
        m_psuView = m_state.psu.on && !m_psuView;
        recompute(m_psuView ? "GPE: consignas V/I" : "GPE: lectura de salida"); return m_notice;
    }
    if (controlId == "GPE_BTN_SERIES" || controlId == "GPE_BTN_PARALLEL") {
        // Original mesh IDs are misleading: left switch, then right switch.
        if (controlId == "GPE_BTN_SERIES") m_leftIn = !m_leftIn;
        const bool rightIn = (m_state.psu.mode != 0) != (controlId == "GPE_BTN_PARALLEL");
        const int mode = rightIn ? (m_leftIn ? 2 : 1) : 0;
        const auto ps = m_state.psu;
        setPsuFull(ps.on, mode, ps.voltage, ps.ilimit, ps.ch2Voltage, ps.ch2Ilimit);
        return m_notice;
    }
    // --- GPE-2323 (Dual CH1/CH2 + Series/Parallel/Indep + Output) ---
    if (controlId == "GPE_KNOB_CH1_V") {
        double next = std::max(0.0, std::min(32.0, m_state.psu.voltage + dir * 0.5 * mag));
        setPsuFull(m_state.psu.on, m_state.psu.mode, next, m_state.psu.ilimit, m_state.psu.ch2Voltage, m_state.psu.ch2Ilimit);
        return m_notice;
    }
    if (controlId == "GPE_KNOB_CH1_I") {
        double next = lab::PsuState::limitA(m_state.psu.ilimit + dir * 0.05 * mag);
        setPsuFull(m_state.psu.on, m_state.psu.mode, m_state.psu.voltage, next, m_state.psu.ch2Voltage, m_state.psu.ch2Ilimit);
        return m_notice;
    }
    if (controlId == "GPE_KNOB_CH2_V") {
        double next = std::max(0.0, std::min(32.0, m_state.psu.ch2Voltage + dir * 0.5 * mag));
        setPsuFull(m_state.psu.on, m_state.psu.mode, m_state.psu.voltage, m_state.psu.ilimit, next, m_state.psu.ch2Ilimit);
        return m_notice;
    }
    if (controlId == "GPE_KNOB_CH2_I") {
        double next = lab::PsuState::limitA(m_state.psu.ch2Ilimit + dir * 0.05 * mag);
        setPsuFull(m_state.psu.on, m_state.psu.mode, m_state.psu.voltage, m_state.psu.ilimit, m_state.psu.ch2Voltage, next);
        return m_notice;
    }
    if (controlId == "GPE_BTN_OUTPUT")   { setPsuFull(!m_state.psu.on, m_state.psu.mode, m_state.psu.voltage, m_state.psu.ilimit, m_state.psu.ch2Voltage, m_state.psu.ch2Ilimit); return m_notice; }

    // --- Hantek HDG3000B: series manual §§4.4–4.6, 5.2, 13.2 ---
    if (controlId.startsWith("HAN_")) {
        const int sk = QStringList{"HAN_SK_BACK","HAN_SK_FREQ","HAN_SK_AMP","HAN_SK_OFFSET",
                                   "HAN_SK_PHASE","HAN_SK_WAVE"}.indexOf(controlId);
        const auto keys = hanSoftkeys();
        auto done = [this](const QString& msg, bool commit=false) {
            // Reading help or typing must not advance the circuit, arm a fault or
            // trigger an acquisition; update just the local display in this case.
            if (commit) recompute("Hantek: "+msg);
            else {
                m_notice = "Hantek: "+msg;
                if (m_hantekTex)
                    m_hantekTex->updateFromImage(paintHantekScreen(m_state,m_output,m_hanParam,this));
                ++m_tick;
                emit stateChanged();
            }
            return m_notice;
        };
        if (controlId == "HAN_BTN_PWR") {
            m_state.genPower = !m_state.genPower;
            m_state.gen.on = m_state.gen2.on = false;
            m_hanEntry.clear(); m_hanMenu.clear(); m_hanHelp.clear();
            return done(m_state.genPower ? "ON, CH1/2 OFF" : "OFF",true);
        }
        if (!m_state.genPower) return "Hantek OFF";
        if (controlId=="HAN_BTN_HELP") {
            m_hanHelp = m_hanHelp.isEmpty() ? "Pulse una tecla para consultar su función." : QString();
            return done(m_hanHelp.isEmpty()?"Ayuda cerrada":"Ayuda · ? para salir");
        }
        const bool unavailable = controlId=="HAN_BTN_MOD" || controlId=="HAN_BTN_SWEEP" ||
                                 controlId=="HAN_BTN_BURST" || controlId=="HAN_BTN_TRIGGER";
        if (!m_hanHelp.isEmpty()) {
            if (unavailable) m_hanHelp = controlId.mid(8)+": función no emulada.";
            else if (sk >= 0) {
                const QString key = keys.at(sk).simplified();
                m_hanHelp = key.isEmpty() ? "Sin asignación en este menú." :
                    (key=="Duty" ? "Duty: porcentaje del período en nivel alto." :
                    (sk==0 ? "Volver sin aplicar la entrada pendiente." :
                    (m_hanEntry.isEmpty() ? "Seleccione: " : "Entrada: ")+key));
            } else if (controlId.startsWith("HAN_BTN_KEY_")) m_hanHelp="Escriba el valor; confirme con la unidad.";
            else if (controlId=="HAN_BTN_LEFT" || controlId=="HAN_BTN_RIGHT") m_hanHelp="Cambie el dígito que ajustará la perilla.";
            else if (controlId.startsWith("HAN_BTN_OUT")) m_hanHelp="Active o apague solo la salida CH"+controlId.right(1)+".";
            else if (controlId=="HAN_KNOB_MAIN") m_hanHelp="Gire para cambiar el dígito resaltado.";
            else if (controlId=="HAN_BTN_WAVE") m_hanHelp="Elija una forma de onda del canal activo.";
            else if (controlId=="HAN_BTN_CHANNEL") m_hanHelp="Cambie de canal sin apagar las salidas.";
            else if (controlId=="HAN_BTN_DEFAULT") m_hanHelp="P: inicie ambos canales con 1 kHz, 200 mVpp y salidas apagadas.";
            else if (controlId=="HAN_BTN_LOAD") m_hanHelp="Setting: ajuste los parámetros de la señal.";
            else m_hanHelp="Utility: impedancia de carga y unidades.";
            return done("Ayuda · ? para salir");
        }
        if (unavailable) return done(controlId.mid(8)+": función no emulada");
        if (controlId=="HAN_BTN_DEFAULT") {
            for (auto g : {&m_state.gen,&m_state.gen2}) {
                *g = lab::GenState{}; g->on = false; g->vpp = .2;
            }
            m_hanPeriod = false;
            selectHanChannel(1);
            return done("P: 1 kHz · 200 mVpp · HighZ · CH1/2 OFF");
        }
        if (controlId=="HAN_BTN_CHANNEL") { selectHanChannel(3-m_hanChannel); return m_notice; }
        if (controlId=="HAN_BTN_OUT1" || controlId=="HAN_BTN_OUT2") {
            auto& output = controlId.endsWith('2') ? m_state.gen2 : m_state.gen;
            output.on = !output.on;
            return done("CH"+controlId.right(1)+(output.on?" ON":" OFF"),true);
        }
        if (controlId=="HAN_BTN_LOAD" || controlId=="HAN_BTN_WAVE" || controlId=="HAN_BTN_UTILITY") {
            // Historical ID HAN_BTN_LOAD corresponds to Setting.
            m_hanEntry.clear();
            m_hanMenu = controlId.endsWith("WAVE") ? "wave" : controlId.endsWith("UTILITY") ? "utility" : "";
            return done(m_hanMenu.isEmpty() ? "Setting" : m_hanMenu);
        }
        if (sk >= 0 && keys[sk].isEmpty()) return done("Sin asignación en este menú");
        if (sk == 0) {
            m_hanEntry.clear();
            m_hanMenu = (m_hanMenu=="load" || m_hanMenu=="units") ? "utility" : "";
            return done("Volver");
        }
        if (!m_hanMenu.isEmpty()) {
            if (sk < 0) return done("Primero seleccione una opción del menú");
            if (m_hanMenu=="wave") {
                setGenWave(QStringList{"sine","square","triangle","ramp","noise"}.at(sk-1));
                return m_notice;
            }
            if (m_hanMenu=="utility") {
                if (sk==3) m_hanMenu="units";
                else { m_hanChannel=sk; m_hanMenu="load"; m_hanParam="freq"; m_hanDigit=m_hanPeriod?-4:0; }
                return done(keys[sk]);
            }
            if (m_hanMenu=="load") { setGeneratorLoad(!genLoad50()); return m_notice; }
            if (m_hanMenu=="units") {
                m_hanPeriod=!m_hanPeriod; m_hanDigit=m_hanPeriod?-4:0; m_hanParam="freq";
                return done(m_hanPeriod?"Período en segundos":"Frecuencia en Hz");
            }
        }
        auto& g = generator();
        const bool period = m_hanParam=="freq" && m_hanPeriod;
        const double factor = g.load50 ? .5 : 1.;
        if (controlId.startsWith("HAN_BTN_KEY_")) {
            const QString key = controlId.mid(12);
            if (key=="SIGN" && m_hanEntry.isEmpty() && m_hanParam=="offset") m_hanEntry="-";
            else if (key=="DOT" && !m_hanEntry.contains('.') && m_hanEntry.size()<11) {
                if (m_hanEntry.isEmpty() || m_hanEntry=="-") m_hanEntry+="0";
                m_hanEntry+=".";
            } else if (key.size()==1 && key[0].isDigit() && m_hanEntry.size()<11) m_hanEntry+=key;
            return done("Seleccione unidad para confirmar");
        }
        if (!m_hanEntry.isEmpty()) {
            if (sk<0) return done("Confirme el valor o pulse Cancel");
            if (sk==5) { m_hanEntry.chop(1); return done("Corregir"); }
            bool ok=false; double v=m_hanEntry.toDouble(&ok);
            if (m_hanParam=="freq") {
                constexpr double seconds[]{1.,1e-3,1e-6,1e-9};
                constexpr double hertz[]{1.,1e3,1e6,1e-3};
                v *= period ? seconds[sk-1] : hertz[sk-1];
                if (period && v>0) v=1./v;
                ok = ok && v>=.1 && v<=5.e6;
                if (ok) g.freq=v;
            } else if (m_hanParam=="phase") {
                ok = ok && v>=0. && v<=360.;
                if (ok) g.phaseDeg=std::fmod(v,360.);
            } else if (m_hanParam=="duty") {
                // Conservative teaching range; not a bandwidth specification.
                ok = ok && g.wave=="square" && v>=1. && v<=99.;
                if (ok) g.duty=v/100.;
            } else if (m_hanParam=="vpp") {
                v *= sk==2 ? .001 : sk==3 ? 2.*std::sqrt(2.) : 1.;
                ok = ok && v>=.01*factor && v<=20.*factor;
                if (ok) g.vpp=v;
            } else {
                v *= sk==2 ? .001 : 1.;
                ok = ok && std::abs(v)<=10.*factor;
                if (ok) g.offset=v;
            }
            if (ok) m_hanEntry.clear();
            return done(ok?"Parámetro aplicado":"Valor fuera del rango simulado",ok);
        }
        if (sk>0) {
            m_hanParam=QStringList{"freq","vpp","offset","phase","duty"}.at(sk-1);
            m_hanDigit=sk==1 && m_hanPeriod ? -4 : 0;
            return done(keys[sk]);
        }
        if (controlId=="HAN_BTN_LEFT" || controlId=="HAN_BTN_RIGHT") {
            const int lo=period?-9:(m_hanParam=="freq"||m_hanParam=="duty")?-1:m_hanParam=="phase"?-2:-3;
            const int hi=period?1:m_hanParam=="freq"?6:m_hanParam=="phase"?2:1;
            m_hanDigit=std::clamp(m_hanDigit+(controlId.endsWith("LEFT")?1:-1),lo,hi);
            return done("Cambio de posición decimal");
        }
        if (controlId=="HAN_KNOB_MAIN") {
            const double delta=dir*mag*std::pow(10.,m_hanDigit);
            m_hanAngle=std::fmod(m_hanAngle+dir*mag*12.,360.);
            if (period) g.freq=1./std::clamp(1./std::max(.1,g.freq)+delta,1./5.e6,10.);
            else if (m_hanParam=="freq") g.freq=std::clamp(g.freq+delta,.1,5.e6);
            else if (m_hanParam=="duty" && g.wave=="square") g.duty=std::clamp(g.duty+delta/100.,.01,.99);
            else if (m_hanParam=="phase") g.phaseDeg=std::fmod(std::fmod(g.phaseDeg+delta,360.)+360.,360.);
            else if (m_hanParam=="vpp") g.vpp=std::clamp(g.vpp+delta,.01*factor,20.*factor);
            else if (m_hanParam=="offset") g.offset=std::clamp(g.offset+delta,-10.*factor,10.*factor);
            return done(period?"Period":m_hanParam,true);
        }
    }
    return "Control no mapeado: " + controlId;
}

bool LabBridge::hasSensor() const {
    return std::any_of(m_state.comps.begin(),m_state.comps.end(),[](const auto& c){return c.kind=="NTC";});
}
void LabBridge::setSensorC(double celsius) {
    if (!hasSensor() || !std::isfinite(celsius)) return;
    m_state.sensorC=std::clamp(celsius,-20.,80.);
    recompute("NTC: temperatura virtual de la perla");
}
bool LabBridge::hasLdr() const {
    return std::any_of(m_state.comps.begin(),m_state.comps.end(),[](const auto& c){return c.kind=="LDR";});
}
bool LabBridge::hasAnyFault() const {
    if (m_state.dmm.fuseOpen) return true;
    for (const auto& c : m_state.comps) if (!c.failure.empty()) return true;
    return false;
}
void LabBridge::setLightLux(double lux) {
    if (!std::isfinite(lux)) return;
    m_state.lightLux = std::clamp(lux, 0.1, 100000.0);
    recompute(QString("Iluminación ambiente LDR -> %1 lux").arg(m_state.lightLux, 0, 'f', 1));
}
bool LabBridge::repairComponentById(const QString& id) {
    pushUndoSnapshot();
    if (lab::repairComponent(m_state, id.toStdString())) {
        recompute("Componente reparado/reemplazado: " + id);
        return true;
    }
    m_notice = "Apague primero las salidas simuladas o verifique el ID del componente";
    emit stateChanged();
    return false;
}
int LabBridge::repairAllFaultsNow() {
    pushUndoSnapshot();
    int n = lab::repairAllFaults(m_state);
    recompute(n > 0 ? QString("Se reemplazaron %1 componentes/fusibles dañados").arg(n)
                    : "No había fallos activos (apague salidas si persisten)");
    return n;
}
void LabBridge::emptyRcBoard() {
    if (m_state.presetId!=10) return;
    const bool fuse=m_state.dmm.fuseOpen;
    m_state=lab::makePresetBench(10);
    m_state.dmm.fuseOpen=fuse;
    m_state.comps.clear(); m_state.wires.clear();
    m_state.gen.on=false;
    auto& s=m_state.scope;
    s.tip1.clear();s.tip2.clear();s.gnd1.clear();s.gnd2.clear();
    s.probe1=s.probe2="off";
    m_liftId.clear();m_pendingHoleA.clear();m_movingCompId.clear();
    m_activeTool="R_1k";
    resetPanelState();
    m_hasFrozenScope=false;
    recompute("Placa vacia: elija dos orificios para Rm");
}
void LabBridge::toggleProbe2() {
    auto& s=m_state.scope;
    s.probe2=s.probe2=="1x"?"10x":"1x";
    s.screenAttn2=s.probe2=="10x"?10:1;
    s.ch2On=true;
    recompute("Sonda CH2 y factor de pantalla: "+probe2());
}
QString LabBridge::rcReading() const {
    const auto& y=displayScopeOutput();
    const auto& sc=m_state.scope;
    auto fmt=[](double v){return QString::number(v,'f',3);};
    if (y.sharedGround) return "Las pinzas unen dos nodos. Revise el retorno común.";
    if (!sc.ch1On || !sc.ch2On || !y.ch1Connected || !y.ch2Connected)
        return "Se necesitan CH1 y CH2 activos con ambas sondas conectadas.";
    QString result=QString("CH1 %1    CH2 %2").arg(fmt(y.ch1Acq.stats.vpp),fmt(y.ch2Acq.stats.vpp));
    if (!y.mathSamples.empty())
        result+=QString("    M (%1%2%3) %4").arg(sc.mathA).arg(sc.mathMode==1?"-":"+").arg(sc.mathB).arg(fmt(y.mathStats.vpp));
    result+=" Vpp";
    if (y.ch1Acq.clipped || y.ch2Acq.clipped) return result+"   |   Recorte";
    if (y.ch1Acq.aliased || y.ch2Acq.aliased) return result+"   |   Aliasing";
    if (y.phaseValid) result+=QString("   |   CH2/1  %1%2").arg(y.phase21Deg,0,'f',2).arg(QChar(0x00b0));
    return result;
}
bool LabBridge::capOpen() const {
    for (const auto& c:m_state.comps) if (c.kind=="CP" && !c.failure.empty()) return true;
    return false;
}
QString LabBridge::faultSummary() const {
    QStringList messages;
    if (fuseOpen()) messages<<"Fusible DMM abierto · rama mA desconectada";
    else if (jackMismatch()) messages<<"Borne y función incompatibles";
    if (m_output.sharedGround) messages<<"Pinzas a tierra: nodos unidos";
    for (const auto& c:m_state.comps) {
        const auto id=QString::fromStdString(c.id);
        if (!c.failure.empty()) {
            QString reason = "dañado · abierto";
            if (c.failure == "reverse") reason = "polaridad inversa · venteo virtual · abierto";
            else if (c.failure == "overvoltage") reason = "sobretensión · venteo virtual · abierto";
            else if (c.failure == "burned") reason = "sobrepotencia térmica · quemado · abierto";
            else if (c.failure == "led_burned") reason = "sobrecorriente/sobrepotencia LED · quemado · abierto";
            else if (c.failure == "fuse_blown") reason = "fusible fundido por sobrecorriente · abierto";
            messages << (id + ": " + reason);
        }
        if (!c.lifted.empty()) messages<<id+": patilla "+QString::fromStdString(c.lifted).toUpper()+" al aire";
    }
    return messages.join("  |  ");
}
void LabBridge::chooseLed(const QString& color) {
    const QColor c(color);
    if (!c.isValid()) return;
    m_ledColor=c.name();
    // Recolor the demonstration diode or select a color for the placement tool.
    if (m_state.presetId==8) for (auto& d:m_state.comps) if (d.id=="LED1") {
        d.ledHex=m_ledColor.toStdString();
        d.nominal=d.actual=1.9+.45*c.greenF()+1.15*c.blueF();
    }
    recompute("LED: "+m_ledColor);
}
void LabBridge::chooseWire(int color) {
    m_wireColor=std::clamp(color,-1,4); setActiveTool("wire");emit stateChanged();
}
void LabBridge::repairFuse() {
    if (lab::replaceVirtualFuse(m_state)) recompute("Fusible virtual repuesto");
    else {m_notice="Retire primero ambas puntas del simulador";emit stateChanged();}
}
void LabBridge::repairCap() {
    for (const auto& c:m_state.comps) if (!c.failure.empty() && c.kind=="CP") {
        if (lab::replaceVirtualCap(m_state,c.id)) recompute("Capacitor virtual repuesto");
        else {m_notice="Apague primero las salidas simuladas";emit stateChanged();}
        return;
    }
}
void LabBridge::turnCap() {
    if (m_state.psu.on || (m_state.genPower && (m_state.gen.on || m_state.gen2.on))) {
        m_notice="Apague primero las salidas simuladas";emit stateChanged();return;
    }
    for (auto& c:m_state.comps) if (c.kind=="CP" && c.lifted.empty()) {
        std::swap(c.a,c.b);recompute("Orientación virtual cambiada");return;
    }
}
void LabBridge::toggleDie(const QString& die) {
    if (m_state.presetId!=9) return;
    for (auto& c:m_state.comps) if (c.id==die.toStdString() && c.kind=="R") {
        c.lifted=c.lifted.empty()?"a":"";
        recompute("Rama RGB: "+die);
        return;
    }
}

void LabBridge::setActiveTool(const QString& t) {
    if (m_activeTool == t) return;
    m_activeTool = t;
    m_liftId.clear();
    m_pendingHoleA.clear();
    m_movingCompId.clear();
    emit stateChanged();
}

QVector3D LabBridge::resolveEndpoint3D(const std::string& ep, QVector3D& outTangent) const {
    if (!m_hasAssets) { outTangent = QVector3D(0, 1, 0); return QVector3D(0, 0.02f, 0); }

    auto term = [&](const QString& k) -> QVector3D {
        if (m_assets.terminals.contains(k)) return m_assets.terminals.value(k);
        return QVector3D(0, 0.05f, 0);
    };

    if (ep == "PSU_POS" || ep == "PSU_CH1_POS") { outTangent = QVector3D(-0.333487f, 0, 0.942755f); return term("GPE_CH1_POS"); }
    if (ep == "PSU_NEG" || ep == "PSU_CH1_NEG") { outTangent = QVector3D(-0.333487f, 0, 0.942755f); return term("GPE_CH1_NEG"); }
    if (ep == "PSU_CH2_POS") { outTangent = QVector3D(-0.333487f, 0, 0.942755f); return term("GPE_CH2_POS"); }
    if (ep == "PSU_CH2_NEG") { outTangent = QVector3D(-0.333487f, 0, 0.942755f); return term("GPE_CH2_NEG"); }
    if (ep == "PSU_GND")     { outTangent = QVector3D(-0.333487f, 0, 0.942755f); return term("GPE_GND"); }
    if (ep == "GEN_OUT" || ep == "GEN_GND" || ep == "GEN2_OUT" || ep == "GEN2_GND") {
        outTangent = QVector3D(.29499f, .05996f, .9536f).normalized();
        return term(ep.rfind("GEN2_",0) == 0 ? "HAN_OUT2" : "HAN_OUT1");  // inner pin and shield of the same connector
    }
    if (ep == "DMM_HI") {
        bool isCur = m_state.dmm.lowJack;
        outTangent = QVector3D(-0.16f, 0.25f, 0.95f).normalized();
        return term(isCur ? "GDM_MA" : "GDM_HI");
    }
    if (ep == "DMM_LO") {
        outTangent = QVector3D(-0.16f, 0.25f, 0.95f).normalized();
        return term("GDM_COM");
    }
    if (ep.rfind("BP:", 0) == 0) {
        outTangent = m_assets.breadboard.axisZ;
        return term(QString::fromStdString(ep));
    }
    if (ep.rfind("ARD:", 0) == 0) {
        // Virtual Arduino Uno dock along front-right edge of breadboard
        const BreadboardFrame& bb = m_assets.breadboard;
        outTangent = bb.axisZ;
        std::string pname = ep.substr(4);
        int idx = lab::mcu::ArduinoUno::pinIndexFromName(pname);
        if (idx < 0) idx = (pname == "5V") ? 20 : ((pname == "3V3") ? 21 : 22);
        float lx = static_cast<float>(bb.row0X + (40 + (idx % 12)) * bb.pitch);
        float ly = static_cast<float>((idx < 12) ? -0.064 : -0.072);
        return bb.pos + bb.axisX * lx + bb.axisY * ly + bb.axisZ * static_cast<float>(bb.topZ + 0.004);
    }

    const BreadboardFrame& bb = m_assets.breadboard;
    outTangent = bb.axisZ;
    if (ep.rfind("H:", 0) == 0) {
        QStringList ps = QString::fromStdString(ep).split(':');
        if (ps.size() >= 3) {
            int c = std::clamp(ps[1].toInt(), 0, 19);
            int r = std::max(0, std::min(62, ps[2].toInt()));
            float lx = static_cast<float>(bb.row0X + r * bb.pitch);
            float ly = static_cast<float>(bb.columnY(c));
            return bb.pos + bb.axisX * lx + bb.axisY * ly + bb.axisZ * static_cast<float>(bb.topZ);
        }
    }
    if (ep.rfind("RAIL:", 0) == 0) {
        QStringList ps = QString::fromStdString(ep).split(':');
        if (ps.size() >= 3) {
            int idx = std::clamp(ps[1].toInt(), 0, 7);
            int r = std::max(0, std::min(62, ps[2].toInt()));
            float lx = static_cast<float>(bb.row0X + r * bb.pitch);
            float ly = static_cast<float>(bb.railY[idx]);
            return bb.pos + bb.axisX * lx + bb.axisY * ly + bb.axisZ * static_cast<float>(bb.topZ);
        }
    }
    return bb.pos + bb.axisZ * 0.016f;
}

QVariantMap LabBridge::endpointWorldPos(const QString& ep) const {
    QVector3D tan;
    QVector3D p = resolveEndpoint3D(ep.toStdString(), tan);
    QVariantMap m;
    m["x"] = p.x(); m["y"] = p.y(); m["z"] = p.z();
    return m;
}

QVariantMap LabBridge::breadboardInfo() const {
    QVariantMap m;
    if (!m_hasAssets) return m;
    const BreadboardFrame& bb = m_assets.breadboard;
    // Centro de superficie de hoyos sobre PB_CUERPO (+0.008m en X local)
    QVector3D surfCenter = bb.pos + bb.axisX * 0.008f + bb.axisZ * static_cast<float>(bb.topZ + 0.00008);
    QQuaternion q = QQuaternion::fromAxes(bb.axisX.normalized(), bb.axisY.normalized(), bb.axisZ.normalized());
    m["px"] = surfCenter.x();
    m["py"] = surfCenter.y();
    m["pz"] = surfCenter.z();
    m["qw"] = q.scalar();
    m["qx"] = q.x();
    m["qy"] = q.y();
    m["qz"] = q.z();
    return m;
}

QString LabBridge::nearestBreadboardEndpoint(double wx, double wy, double wz) const {
    if (!m_hasAssets) return {};
    QVector3D hit(static_cast<float>(wx), static_cast<float>(wy), static_cast<float>(wz));
    for (int i = 0; i < 3; ++i) {
        QString bp = QString("BP:%1").arg(i);
        if (m_assets.terminals.contains(bp) && (hit - m_assets.terminals.value(bp)).length() < 0.015f) {
            return bp;
        }
    }
    const BreadboardFrame& bb = m_assets.breadboard;
    QVector3D d = hit - bb.pos;
    double lx = QVector3D::dotProduct(d, bb.axisX);
    double ly = QVector3D::dotProduct(d, bb.axisY);
    if (lx < bb.row0X - 0.006 || lx > bb.row0X + 62 * bb.pitch + 0.006) return {};
    if (std::fabs(ly) > 0.056) return {};

    int row = std::max(0, std::min(62, static_cast<int>(std::llround((lx - bb.row0X) / bb.pitch))));
    double bestDist = 1e9;
    QString bestEp;
    if (std::fabs(lx - (bb.row0X + row * bb.pitch)) > bb.pitch * .52) return {};
    for (int c = 0; c < 20; ++c) {
        double hy = bb.columnY(c);
        double dist = std::fabs(ly - hy);
        if (dist < bestDist) {
            bestDist = dist;
            bestEp = QString("H:%1:%2").arg(c).arg(row);
        }
    }
    for (int ri = 0; ri < 8; ++ri) {
        double dist = std::fabs(ly - bb.railY[ri]);
        if (dist < bestDist) {
            bestDist = dist;
            bestEp = QString("RAIL:%1:%2").arg(ri).arg(row);
        }
    }
    return (bestDist <= bb.pitch * .52) ? bestEp : QString();
}

void LabBridge::hoverBreadboardPoint(double wx, double wy, double wz) {
    QString ep = nearestBreadboardEndpoint(wx, wy, wz);
    if (ep != m_hoveredHole) {
        m_hoveredHole = ep;
        emit stateChanged();
    }
}

QString LabBridge::clickBreadboardPoint(double wx, double wy, double wz) {
    QString ep = nearestBreadboardEndpoint(wx, wy, wz);
    if (ep.isEmpty()) {
        m_notice = "Fuera de los orificios de la protoboard";
        emit stateChanged();
        return m_notice;
    }

    if (m_state.presetId==10 && (m_activeTool=="GEN_OUT" || m_activeTool=="GEN_GND")) {
        // One physical lead per terminal: moving it does not leave an invisible jumper.
        for (auto& wire:m_state.wires) {
            if (wire.a==m_activeTool.toStdString() || wire.b==m_activeTool.toStdString()) {
                (wire.a==m_activeTool.toStdString() ? wire.b:wire.a)=ep.toStdString();
                recompute("Terminal trasladado: "+m_activeTool);
                return m_notice;
            }
        }
        addWire(m_activeTool,ep,m_activeTool=="GEN_OUT"?0:1);
        return m_notice;
    }
    if (m_activeTool == "probe2_tip" || m_activeTool == "probe2_gnd") {
        bool tip = m_activeTool == "probe2_tip";
        (tip ? m_state.scope.tip2 : m_state.scope.gnd2) = ep.toStdString();
        m_state.scope.ch2On = true;
        if (m_state.scope.probe2 == "off") m_state.scope.probe2 = "1x";
        recompute((tip ? "Sonda CH2 -> " : "Pinza GND CH2 -> ") + QString::fromStdString(lab::endpointLabel(ep.toStdString())));
        return m_notice;
    }
    if (m_activeTool == "probe_tip") {
        m_state.scope.tip1 = ep.toStdString();
        if (m_state.scope.probe1 == "off") m_state.scope.probe1 = "1x";
        recompute("Sonda CH1 -> " + QString::fromStdString(lab::endpointLabel(ep.toStdString())));
        return m_notice;
    }
    if (m_activeTool == "probe_gnd") {
        m_state.scope.gnd1 = ep.toStdString();
        recompute("Pinza GND CH1 -> " + QString::fromStdString(lab::endpointLabel(ep.toStdString())));
        return m_notice;
    }
    if (m_activeTool == "dmm_r") {
        m_state.dmm.probeR = ep.toStdString();
        recompute("Punta roja DMM -> " + QString::fromStdString(lab::endpointLabel(ep.toStdString())));
        return m_notice;
    }
    if (m_activeTool == "dmm_b") {
        m_state.dmm.probeB = ep.toStdString();
        recompute("Punta negra DMM -> " + QString::fromStdString(lab::endpointLabel(ep.toStdString())));
        return m_notice;
    }
    if (m_activeTool == "leg") {
        const auto target=ep.toStdString();
        if (!m_liftId.isEmpty()) {
            for (auto& c:m_state.comps) if (c.id==m_liftId.toStdString() && !c.lifted.empty()) {
                auto& terminal=c.lifted=="a"?c.a:c.b;
                if ((c.lifted=="a"?c.b:c.a)==target) {
                    m_notice="Ese orificio ya contiene la otra patilla"; emit stateChanged(); return m_notice;
                }
                terminal=target;c.lifted.clear();m_liftId.clear();
                recompute("Patilla insertada en "+QString::fromStdString(lab::endpointLabel(target)));
                return m_notice;
            }
            m_liftId.clear();
        }
        // Match the exact hole, never a neighbouring component on the same strip.
        for (auto it=m_state.comps.rbegin();it!=m_state.comps.rend();++it) {
            auto& c=*it;
            if (c.a!=target && c.b!=target) continue;
            const std::string leg=c.a==target?"a":"b";
            if (!c.lifted.empty() && c.lifted!=leg) continue;
            c.lifted=leg; m_liftId=QString::fromStdString(c.id);
            recompute(m_liftId+": patilla libre. Clic para reinsertar");
            return m_notice;
        }
        m_notice="Seleccione el orificio exacto de una patilla";emit stateChanged();return m_notice;
    }
    if (m_activeTool == "inspect") {
        double v = 0.0;
        std::string raw = lab::rawNetOfEndpoint(ep.toStdString());
        if (m_output.netVolts.count(raw)) v = m_output.netVolts.at(raw);
        m_notice = (m_state.opMode > 0)
            ? QString("Nodo %1 (solver teórico): %2 V").arg(QString::fromStdString(lab::endpointLabel(ep.toStdString()))).arg(v, 0, 'f', 4)
            : QString("Orificio %1 conectado (Use sonda/DMM para medir en Modo Real)").arg(QString::fromStdString(lab::endpointLabel(ep.toStdString())));
        emit stateChanged();
        return m_notice;
    }

    if (m_activeTool == "remove_wire") {
        for (auto w = m_state.wires.rbegin(); w != m_state.wires.rend(); ++w) {
            if (w->a == ep.toStdString() || w->b == ep.toStdString()) {
                removeWire(QString::fromStdString(w->id));
                return m_notice;
            }
        }
        m_notice = "No hay cable en este orificio";
        emit stateChanged();
        return m_notice;
    }
    if (m_activeTool == "remove") {
        std::string netEp = lab::rawNetOfEndpoint(ep.toStdString());
        for (int i = static_cast<int>(m_state.comps.size()) - 1; i >= 0; --i) {
            const auto& c = m_state.comps[static_cast<size_t>(i)];
            if (c.a == ep.toStdString() || c.b == ep.toStdString() ||
                lab::rawNetOfEndpoint(c.a) == netEp || lab::rawNetOfEndpoint(c.b) == netEp) {
                QString cid = QString::fromStdString(c.id);
                removeComponent(cid);
                return m_notice;
            }
        }
        m_notice = "Ningún componente conectado a ese orificio";
        emit stateChanged();
        return m_notice;
    }
    if (m_activeTool == "move") {
        if (m_movingCompId.isEmpty()) {
            std::string netEp = lab::rawNetOfEndpoint(ep.toStdString());
            for (int i = static_cast<int>(m_state.comps.size()) - 1; i >= 0; --i) {
                const auto& c = m_state.comps[static_cast<size_t>(i)];
                if (c.a == ep.toStdString() || c.b == ep.toStdString() ||
                    lab::rawNetOfEndpoint(c.a) == netEp || lab::rawNetOfEndpoint(c.b) == netEp) {
                    m_movingCompId = QString::fromStdString(c.id);
                    m_pendingHoleA.clear();
                    m_hoveredHole = ep;
                    m_notice = QString("Moviendo %1 -> clic en nuevo terminal A").arg(m_movingCompId);
                    rebuildDynamicMeshes();
                    emit stateChanged();
                    return m_notice;
                }
            }
            m_notice = "Clic sobre un orificio conectado al componente a mover";
            emit stateChanged();
            return m_notice;
        }
        if (m_pendingHoleA.isEmpty()) {
            m_pendingHoleA = ep;
            m_hoveredHole = ep;
            m_notice = QString("Mover %1: terminal A=%2 -> clic en destino B").arg(m_movingCompId, QString::fromStdString(lab::endpointLabel(ep.toStdString())));
            rebuildDynamicMeshes();
            emit stateChanged();
            return m_notice;
        }
        QString cid = m_movingCompId, hA = m_pendingHoleA;
        m_movingCompId.clear();
        m_pendingHoleA.clear();
        moveComponent(cid, hA, ep);
        return m_notice;
    }

    // Herramientas de colocación de 2 terminales (wire, R_1M, R_10k, C_100u, D_1N4148)
    if (m_pendingHoleA.isEmpty()) {
        m_pendingHoleA = ep;
        m_hoveredHole = ep;
        m_notice = QString("Origen %1 seleccionado -> clic en destino (%2)").arg(QString::fromStdString(lab::endpointLabel(ep.toStdString())), m_activeTool);
        rebuildDynamicMeshes();
        emit stateChanged();
        return m_notice;
    }

    QString holeA = m_pendingHoleA;
    m_pendingHoleA.clear();
    if (holeA == ep) {
        m_notice = "Error de montaje: terminales A y B en el mismo orificio";
        emit stateChanged();
        return m_notice;
    }
    if (m_activeTool == "wire") {
        addWire(holeA, ep, m_wireColor>=0?m_wireColor:static_cast<int>(m_state.wires.size()) % 5);
    } else if (m_activeTool=="LED") {
        const QColor hue(m_ledColor);
        addComponent("LED",holeA,ep,1.9+.45*hue.greenF()+1.15*hue.blueF());
    } else if (m_activeTool=="R_1k") {
        addComponent("R",holeA,ep,1000.);
    } else if (m_activeTool=="C_10n") {
        addComponent("C",holeA,ep,10.e-9);
    } else if (m_activeTool=="NTC") {
        addComponent("NTC",holeA,ep,1.e4);
    } else if (m_activeTool=="CP") {
        addComponent("CP",holeA,ep,100e-6);
    } else if (m_activeTool == "R_1M") {
        addComponent("R", holeA, ep, 1e6);
    } else if (m_activeTool == "R_10k") {
        addComponent("R", holeA, ep, 10000.0);
    } else if (m_activeTool == "C_100u") {
        addComponent("C", holeA, ep, 100e-6);
    } else if (m_activeTool == "D_1N4148") {
        addComponent("D", holeA, ep, 0.0);
    } else if (m_activeTool == "ZENER_5V1") {
        upsertComponent({}, "ZENER", holeA, ep, 5.1, 5.0, 10.0, 0.5, "1N4733A", {}, {}, {}, 1.0, 0.2, 5.1, "1N4733A");
    } else if (m_activeTool == "FUSE_1A") {
        upsertComponent({}, "FUSE", holeA, ep, 0.1, 0.0, 0.1, 0.5, "F1A", {}, {}, {}, 1.0, 1.0, 0.0, "1A");
    } else if (m_activeTool == "SW") {
        upsertComponent({}, "SW", holeA, ep, 0.05, 0.0, 0.05, 0.5, "SW", {}, {}, {}, 1.0, 1.0, 1.0, "SPST");
    } else if (m_activeTool == "LDR") {
        upsertComponent({}, "LDR", holeA, ep, 10000.0, 10.0, 0.2, 0.5, "LDR", {}, {}, {}, 0.25, 0.1, 0.0, "GL5528");
    } else if (m_activeTool == "POT_10k") {
        upsertComponent({}, "POT", holeA, ep, 10000.0, 10.0, 0.2, 0.5, "POT10k");
    } else if (m_activeTool == "L_10mH") {
        addComponent("L", holeA, ep, 0.01);
    } else if (m_activeTool == "CUSTOM") {
        addComponent(m_customCompKind, holeA, ep, m_customCompValue);
    }
    return m_notice;
}

void LabBridge::rebuildDynamicMeshes() {
    // An electrical adjustment need not tear down hundreds of Qt Quick 3D
    // nodes if every mesh and material is unchanged.
    const auto previous = std::move(m_dynamicMeshes);
    m_dynamicMeshes.clear();
    if (!m_hasAssets) return;

    // 1. Componentes en protoboard (H06: resistencias EIA, capacitores, diodos con patas dentro de hoyos reales)
    auto drawLed = [&](const QVector3D& foot, const QVector3D& up, const QColor& rgb, double light) {
        // Driven only by solved current. A tinted package is visible even while off.
        const auto body=rgb.darker(145).name();
        m_dynamicMeshes.append(makeSegment("cyl",foot,foot+up*.0012f,.0046,body,0.,.29));
        auto lamp=makeSegment("cyl",foot+up*.0012f,foot+up*.006f,.0040,body,0.,.24);
        auto lens=makeSphere(foot+up*.006f,.0040,body,.06,.19);
        for (auto* mesh : {&lamp,&lens}) {
            (*mesh)["er"]=light*1.45*rgb.redF();
            (*mesh)["eg"]=light*1.45*rgb.greenF();
            (*mesh)["eb"]=light*1.45*rgb.blueF();
            (*mesh)["lamp"]=true;
            m_dynamicMeshes.append(*mesh);
        }
        m_dynamicMeshes.append(makeSphere(foot+up*.0095f,.00075,light>.01?"#FFF6DF":"#878992",.2,.12));
    };
    double red=0.,green=0.,blue=0.;
    bool rgbFound=false;
    QVector3D commonPos,commonNormal;
    for (size_t index=0; index<m_state.comps.size(); ++index) {
        const auto& c=m_state.comps[index];
        const double light=index<m_output.compDiags.size()?m_output.compDiags[index].ledLight:0.;
        QVector3D tanA, tanB;
        QVector3D pA = resolveEndpoint3D(c.a, tanA);
        QVector3D pB = resolveEndpoint3D(c.b, tanB);
        QVector3D dir = pB - pA;
        double span = dir.length();
        if (span < 1e-4) continue;
        QVector3D ax = dir.normalized();
        float bodyH = 0.0055f;
        QVector3D topA = pA + tanA * bodyH;
        QVector3D topB = pB + tanB * bodyH;
        QVector3D dipA = pA - tanA * 0.0035f;
        QVector3D dipB = pB - tanB * 0.0035f;

        if (c.lifted=="a" || c.lifted=="b") {
            const bool a=c.lifted=="a";
            const auto normal=a?tanA:tanB;
            const auto foot=a?pA:pB;
            auto& end=a?dipA:dipB; auto& bend=a?topA:topB;
            // Leave the hole visible. The free tip is laterally displaced, 7 mm above it.
            end=foot+normal*.007f+(a?ax:-ax)*.0025f;
            bend=foot+normal*.013f;
            auto ring=makeSphere(end,.00125,"#E48B19",.1,.2);
            ring["freeLead"]=true;ring["liftM"]=QVector3D::dotProduct(end-foot,normal);
            m_dynamicMeshes.append(ring);
        }
        if (c.kind=="LED" && c.tag=="RGB") {
            // Three die entries, but four leads and one package on the physical board.
            QVector3D normal; const auto boardHub=resolveEndpoint3D("H:5:32",normal); const auto hub=boardHub+normal*.008f;
            m_dynamicMeshes.append(makeSegment("cyl",dipA,topA,.00042,"#C6C9CE",.9,.2));
            m_dynamicMeshes.append(makeSegment("cyl",topA,hub,.00042,"#C6C9CE",.9,.2));
            if (!rgbFound) {
                commonPos=hub;commonNormal=normal;
                m_dynamicMeshes.append(makeSegment("cyl",dipB,topB,.00042,"#A5ADBA",.9,.2));
                m_dynamicMeshes.append(makeSegment("cyl",topB,hub,.00042,"#A5ADBA",.9,.2));
                rgbFound=true;
            }
            if (c.id=="LED_R") red=light;
            if (c.id=="LED_G") green=light;
            if (c.id=="LED_B") blue=light;
            continue;
        }
        // Patas metálicas dentro de los hoyos
        m_dynamicMeshes.append(makeSegment("cyl", dipA, topA, 0.00038, "#C6C9CE", 1.0, 0.18));
        m_dynamicMeshes.append(makeSegment("cyl", dipB, topB, 0.00038, "#C6C9CE", 1.0, 0.18));
        m_dynamicMeshes.append(makeSphere(topA, 0.00042, "#C6C9CE", 1.0, 0.18));
        m_dynamicMeshes.append(makeSphere(topB, 0.00042, "#C6C9CE", 1.0, 0.18));

        QVector3D mid = (topA + topB) * 0.5f;
        double bodyLen = std::min(span * 0.72, 0.0115);
        QVector3D bStart = mid - ax * static_cast<float>(bodyLen * 0.5);
        QVector3D bEnd   = mid + ax * static_cast<float>(bodyLen * 0.5);

        m_dynamicMeshes.append(makeSegment("cyl", topA, bStart, 0.00036, "#C6C9CE", 1.0, 0.18));
        m_dynamicMeshes.append(makeSegment("cyl", bEnd, topB, 0.00036, "#C6C9CE", 1.0, 0.18));

        if (c.kind == "R") {
            const bool burned = (c.failure == "burned");
            m_dynamicMeshes.append(makeSegment("cyl", bStart, bEnd, 0.0021, burned ? "#281D16" : "#D4B684", 0.0, burned ? 0.85 : 0.44));
            if (burned) {
                auto scorch = makeSphere(mid, 0.00255, "#19120E", 0.0, 0.92);
                scorch["burnedComp"] = true;
                m_dynamicMeshes.append(scorch);
            } else {
                QString bands[4];
                resistorColorBands(c.nominal, bands);
                for (int k = 0; k < 4; ++k) {
                    float u0 = 0.16f + k * 0.21f;
                    QVector3D r0 = bStart + ax * static_cast<float>(bodyLen * u0);
                    QVector3D r1 = r0 + ax * static_cast<float>(bodyLen * 0.10);
                    m_dynamicMeshes.append(makeSegment("cyl", r0, r1, 0.00218, bands[k], 0.0, 0.36));
                }
            }
        } else if (c.kind == "POT") {
            // Bourns-style blue multiturn trimmer potentiometer + brass adjustment screw + 3rd wiper lead
            m_dynamicMeshes.append(makeSegment("cyl", mid, mid + tanA * 0.0095f, 0.0044, "#1C5FA8", 0.05, 0.36));
            m_dynamicMeshes.append(makeSegment("cyl", mid + tanA * 0.0095f, mid + tanA * 0.0108f, 0.0017, "#D4AE38", 0.92, 0.22));
            if (!c.c.empty()) {
                QVector3D tanC; QVector3D pC = resolveEndpoint3D(c.c, tanC);
                QVector3D topC = pC + tanC * bodyH;
                m_dynamicMeshes.append(makeSegment("cyl", pC - tanC * 0.0035f, topC, 0.00038, "#C6C9CE", 1.0, 0.18));
                m_dynamicMeshes.append(makeSegment("cyl", topC, mid, 0.00036, "#C6C9CE", 1.0, 0.18));
            }
        } else if (c.kind=="LED") {
            const bool burned = (c.failure == "led_burned");
            QColor tint(burned ? QColor("#221C1A") : QColor(QString::fromStdString(c.ledHex)));
            drawLed(mid,tanA,tint.isValid()?tint:QColor("#E13034"), burned ? 0.0 : light);
            m_dynamicMeshes.append(makeSegment("cyl",topA,mid,.00037,"#C6C9CE",.9,.18));
            m_dynamicMeshes.append(makeSegment("cyl",mid,topB,.00037,"#C6C9CE",.9,.18));
        } else if (c.kind == "LDR") {
            const auto center = mid + tanA * 0.0042f;
            m_dynamicMeshes.append(makeSegment("cyl", mid, center, 0.0038, "#D4A86A", 0.0, 0.42));
            m_dynamicMeshes.append(makeSegment("cyl", center, center + tanA * 0.0007f, 0.0033, "#B83B28", 0.05, 0.30));
        } else if (c.kind == "FUSE") {
            const bool blown = (c.failure == "fuse_blown");
            m_dynamicMeshes.append(makeSegment("cyl", bStart, bEnd, 0.0022, blown ? "#38322E" : "#C9DCE8", 0.15, 0.18));
            QVector3D capL = bStart + ax * static_cast<float>(bodyLen * 0.22);
            QVector3D capR = bEnd - ax * static_cast<float>(bodyLen * 0.22);
            m_dynamicMeshes.append(makeSegment("cyl", bStart, capL, 0.00235, "#D0D4DC", 0.92, 0.20));
            m_dynamicMeshes.append(makeSegment("cyl", capR, bEnd, 0.00235, "#D0D4DC", 0.92, 0.20));
            if (!blown) {
                m_dynamicMeshes.append(makeSegment("cyl", capL, capR, 0.00032, "#E8C652", 0.95, 0.15));
            }
        } else if (c.kind == "SW") {
            const bool closed = (c.param2 >= 0.5);
            m_dynamicMeshes.append(makeSegment("cyl", mid, mid + tanA * 0.0048f, 0.0036, "#1E2229", 0.05, 0.42));
            m_dynamicMeshes.append(makeSegment("cyl", mid + tanA * 0.0048f, mid + tanA * (closed ? 0.0068f : 0.0085f),
                                               0.0019, closed ? "#229654" : "#C83434", 0.0, 0.32));
        } else if (c.kind == "ZENER") {
            m_dynamicMeshes.append(makeSegment("cyl", bStart, bEnd, 0.00145, "#C84A18", 0.05, 0.22));
            QVector3D kat0 = bEnd - ax * static_cast<float>(bodyLen * 0.22);
            m_dynamicMeshes.append(makeSegment("cyl", kat0, bEnd, 0.00155, "#161618", 0.0, 0.35));
            QVector3D ring0 = bStart + ax * static_cast<float>(bodyLen * 0.18);
            m_dynamicMeshes.append(makeSegment("cyl", ring0, ring0 + ax * static_cast<float>(bodyLen * 0.12), 0.00152, "#38B6E8", 0.0, 0.30));
        } else if (c.kind == "BJT_NPN" || c.kind == "BJT_PNP" || c.kind == "NMOS") {
            // TO-92 3-pin black semiconductor package
            m_dynamicMeshes.append(makeSegment("cyl", mid, mid + tanA * 0.0065f, 0.0026, "#181A1E", 0.05, 0.42));
            m_dynamicMeshes.append(makeSphere(mid + tanA * 0.0065f, 0.0024, "#1C1E22", 0.05, 0.42));
            if (!c.c.empty()) {
                QVector3D tanC; QVector3D pC = resolveEndpoint3D(c.c, tanC);
                QVector3D topC = pC + tanC * bodyH;
                m_dynamicMeshes.append(makeSegment("cyl", pC - tanC * 0.0035f, topC, 0.00038, "#C6C9CE", 1.0, 0.18));
                m_dynamicMeshes.append(makeSegment("cyl", topC, mid, 0.00036, "#C6C9CE", 1.0, 0.18));
            }
        } else if (c.kind == "OPAMP" || c.kind == "NE555" || c.kind == "LM3914" || c.kind == "GATE") {
            // DIP-8 / DIP-14 / DIP-18 black IC package straddling breadboard center
            const float icLen = (c.kind == "LM3914") ? 0.022f : ((c.kind == "GATE") ? 0.017f : 0.010f);
            QVector3D icA = mid - ax * (icLen * 0.5f) + tanA * 0.0018f;
            QVector3D icB = mid + ax * (icLen * 0.5f) + tanA * 0.0018f;
            m_dynamicMeshes.append(makeSegment("cyl", icA, icB, 0.0038, "#1A1C20", 0.08, 0.44));
            m_dynamicMeshes.append(makeSphere(icA + tanA * 0.0034f, 0.00085, "#E0E4EC", 0.1, 0.35)); // Pin 1 dot
            for (const std::string& extraPin : {c.c, c.d, c.e}) {
                if (extraPin.empty()) continue;
                QVector3D tanE; QVector3D pE = resolveEndpoint3D(extraPin, tanE);
                QVector3D topE = pE + tanE * bodyH;
                m_dynamicMeshes.append(makeSegment("cyl", pE - tanE * 0.0035f, topE, 0.00038, "#C6C9CE", 1.0, 0.18));
                m_dynamicMeshes.append(makeSegment("cyl", topE, mid + tanA * 0.0018f, 0.00036, "#C6C9CE", 1.0, 0.18));
            }
            if (c.kind == "LM3914") {
                // Visual 10-LED bar graph right beside the LM3914 DIP-18
                const double vin = (index < m_output.compDiags.size()) ? std::fabs(m_output.compDiags[index].voltageV) : 0.0;
                lab::electronics::Lm3914Config lcfg;
                lcfg.inputVoltage = vin;
                lcfg.supplyVoltage = std::max(5.0, m_state.psu.on ? m_state.psu.voltage : 12.0);
                lcfg.scaleMode = lab::electronics::ScaleMode::Project10V;
                lcfg.displayMode = lab::electronics::DisplayMode::Bar;
                auto lres = lab::electronics::computeLm3914(lcfg);
                QVector3D side = QVector3D::crossProduct(ax, tanA).normalized();
                for (int k = 0; k < 10; ++k) {
                    const float u = -0.45f + k * 0.10f;
                    QVector3D pos = mid + ax * (icLen * u) + side * 0.0085f + tanA * 0.0025f;
                    const bool lit = lres.has_value() && lres->ledStates[k].on;
                    const QString ledCol = (k < 4) ? "#22C55E" : ((k < 7) ? "#EAB308" : "#EF4444");
                    auto seg = makeSegment("cyl", pos, pos + tanA * 0.0038f, 0.00095, lit ? ledCol : "#2A3038", 0.05, 0.25);
                    if (lit) {
                        QColor qc(ledCol);
                        seg["er"] = 1.4 * qc.redF();
                        seg["eg"] = 1.4 * qc.greenF();
                        seg["eb"] = 1.4 * qc.blueF();
                        seg["lamp"] = true;
                    }
                    m_dynamicMeshes.append(seg);
                }
            }
        } else if (c.kind == "L") {
            m_dynamicMeshes.append(makeSegment("cyl", bStart, bEnd, 0.0023, "#2A7A58", 0.15, 0.38));
            for (int k = 0; k < 3; ++k) {
                float u0 = 0.20f + k * 0.25f;
                QVector3D r0 = bStart + ax * static_cast<float>(bodyLen * u0);
                m_dynamicMeshes.append(makeSegment("cyl", r0, r0 + ax * static_cast<float>(bodyLen * 0.10), 0.00242, "#C87A32", 0.85, 0.26));
            }
        } else if (c.kind=="NTC" || (c.kind=="C" && c.nominal<=1.e-7)) {
            // Non-polar disc / epoxy bead with two radial leads. No fake +/-.
            const bool therm=c.kind=="NTC";
            const auto center=mid+tanA*.0034f;
            const auto side=QVector3D::crossProduct(ax,tanA).normalized()*.0011f;
            auto body=makeSegment("cyl",center-side,center+side,therm?.0034:.0038,
                                  therm?"#185F72":"#C87A2E",.05,.38);
            body[therm?"ntcDisc":"ceramicDisc"]=true;
            m_dynamicMeshes.append(body);
            for (int i:{-1,1}) {
                const auto lead=mid+ax*(i*.00135f);
                m_dynamicMeshes.append(makeSegment("cyl",i<0?topA:topB,lead,.00037,"#C6C9CE",.9,.18));
                m_dynamicMeshes.append(makeSegment("cyl",lead,lead+tanA*.002f,.00037,"#C6C9CE",.9,.18));
            }
        } else if (c.kind=="CP" || c.kind=="C") {
            const bool bad=!c.failure.empty();
            const float h=bad?.014f:.011f;
            m_dynamicMeshes.append(makeSegment("cyl",mid,mid+tanA*h,.0038,bad?"#853929":"#1A3D6E",.15,.28));
            m_dynamicMeshes.append(makeSegment("cyl",mid+tanA*(h-.0002f),mid+tanA*(h+.0004f),.0035,"#D0D4DC",1.,.2));
            m_dynamicMeshes.append(makeSegment("cyl",topA,mid,.00038,"#D5D7DB",.9,.18));
            m_dynamicMeshes.append(makeSegment("cyl",mid,topB,.00038,"#D5D7DB",.9,.18));
            if (c.kind=="CP") {
                const auto stripe=mid+ax*.00355f;
                m_dynamicMeshes.append(makeSegment("cyl",stripe,stripe+tanA*h,.00098,"#E5E8EC",.15,.35));
                const auto side=QVector3D::crossProduct(ax,tanA).normalized()*.0022f;
                const auto minus=mid+ax*.00225f+tanA*(h+.00072f);
                m_dynamicMeshes.append(makeSegment("cyl",minus-side*.64f,minus+side*.64f,.00048,"#141A23"));
                const auto top=mid+tanA*(h+.0006f);
                m_dynamicMeshes.append(makeSegment("cyl",top-side,top+side,.00031,bad?"#402315":"#778693"));
                if (bad) {
                    auto lid=makeSphere(top,.0029,"#C38857",.55,.32);
                    lid["virtualVent"]=true;
                    m_dynamicMeshes.append(lid);
                }
            }
        } else if (c.kind == "D") {
            m_dynamicMeshes.append(makeSegment("cyl", bStart, bEnd, 0.0014, "#D86220", 0.0, 0.25));
            QVector3D kat0 = bEnd - ax * static_cast<float>(bodyLen * 0.22);
            m_dynamicMeshes.append(makeSegment("cyl", kat0, bEnd, 0.00148, "#161618", 0.0, 0.35));
        } else {
            m_dynamicMeshes.append(makeSegment("cyl", bStart, bEnd, 0.0024, "#2F4E3C", 0.1, 0.48));
        }

        // Selección bidireccional Esquemático 2D <-> Escena 3D (halo cian)
        if (!m_selectedCompId.isEmpty() && c.id == m_selectedCompId.toStdString()) {
            auto halo = makeSphere(mid + tanA * 0.006f, 0.0038, "#00D8FF", 0.0, 0.18);
            halo["er"] = 0.15; halo["eg"] = 1.25; halo["eb"] = 1.5; halo["lamp"] = true;
            m_dynamicMeshes.append(halo);
        }
    }

    // 2. Cables punto a punto reales (instrumentos <-> protoboard <-> puentes)
    static const char* wireCols[5] = {"#B81E1E", "#191A1D", "#D8AC16", "#1C8C38", "#1E58C8"};
    bool generatorPlugMade[2] = {};
    auto cableExit = [&](const std::string& id, const std::string& peer, QVector3D& normal, const QString& color, bool& device) {
        const QVector3D p = resolveEndpoint3D(id, normal);
        device = id.rfind("H:", 0) != 0 && id.rfind("RAIL:", 0) != 0;
        const Shaft port{m_dynamicMeshes, p, normal};
        if (id == "GEN_OUT" || id == "GEN_GND" || id == "GEN2_OUT" || id == "GEN2_GND") {
            const int output = id.rfind("GEN2_",0) == 0 ? 1 : 0;
            const bool shield = id == "GEN_GND" || id == "GEN2_GND";
            // TEC IMG_0071: one cable on CH1. Break out signal and shield
            // only at the far end. Either net may be connected first.
            const QVector3D end = port.at(67) + QVector3D(.006f, -.011f, 0);
            const QVector3D axis = (normal + QVector3D(.22f, -.31f, 0)).normalized();
            const Shaft fork{m_dynamicMeshes, end, axis};
            if (!generatorPlugMade[output]) {
                generatorPlugMade[output] = true;
                port.section(-4, 7, 7.49f, "#A7A39B", .86, .25);
                port.section(2, 6, 7.84f, "#848583", .79, .31);
                port.section(7, 20, 6.81f, "#222325");
                port.section(20, 31, 4.78f, "#1C1D1E");
                for (float a : {9.f, 12.f, 15.f, 18.f, 21.f, 24.f, 27.f})
                    port.section(a, a + 1.38f, a < 20 ? 7.15f : 5.17f, "#333437");
                appendCatenaryCable(m_dynamicMeshes, port.at(31), port.at(44), fork.at(-16),
                                    end, .00236, "#1A1B1D", 9);
                fork.section(0, 11, 4.23f, "#252628");
            }
            normal = (axis + QVector3D(0, shield ? -.14f : .14f, 0)).normalized();
            return fork.at(11) + QVector3D(0, shield ? -.0017f : .0017f, 0);
        }
        if (id.rfind("BP:",0)==0) {
            // TEC IMG_0090/92: jumper exits at the lug below the collar.
            // A lead from an instrument occupies the banana socket above.
            const bool jumper = peer.rfind("H:",0)==0 || peer.rfind("RAIL:",0)==0 ||
                                peer.rfind("BP:",0)==0;
            if (jumper) {
                device=false;
                const Shaft lug{m_dynamicMeshes,port.at(-15.2f),m_assets.breadboard.axisX};
                lug.section(6.8f,8.4f,.69f,"#B99052",.76,.3);
                lug.section(8.4f,10.f,.76f,color);
                return lug.at(10);
            }
            port.section(-10,1.7f,2.03f,"#B9B3AC",.87,.23);
            port.section(1.7f,3,5.14f,color);
            port.section(3,14,4.61f,color);
            port.section(14,20,3.65f,color);
            for (float k : {15.f,17.f,19.f}) port.section(k,k+.7f,3.98f,color);
            return port.at(20);
        }

        if (device) {
            port.section(0, 18, 5.2f, color);
            return port.at(18);
        }
        port.section(-3.5f, 4.5f, .48f, "#C8CCD2", 1.0, .18);
        port.section(4.5f, 12, 1.45f, color);
        return port.at(12);
    };
    for (const auto& w : m_state.wires) {
        const QString col = wireCols[std::max(0, std::min(4, w.color))];
        bool aInst, bInst;
        QVector3D tanA, tanB;
        const QVector3D exitA = cableExit(w.a, w.b, tanA, col, aInst);
        const QVector3D exitB = cableExit(w.b, w.a, tanB, col, bInst);

        double dist = (exitB - exitA).length();
        QVector3D c1 = exitA + QVector3D(0, static_cast<float>(std::min(0.055, 0.014 + dist * 0.06)), 0) + (exitB - exitA) * 0.25f;
        QVector3D c2 = exitB + QVector3D(0, static_cast<float>(std::min(0.055, 0.014 + dist * 0.06)), 0) - (exitB - exitA) * 0.25f;
        // Leave the socket along its normal, then let the cable rest on the bench.
        if (aInst) c1 = exitA + tanA * 0.145f;
        if (bInst) c2 = exitB + tanB * 0.145f;
        // Approach the board from the instrument's side in either wiring order.
        if (aInst != bInst) {
            const auto delta = aInst ? exitA - exitB : exitB - exitA;
            // Route the generator fork along the far edge rather than through
            // the ceramic disc and its free pin on the first terminal strip.
            const auto& source=aInst?w.a:w.b;
            const bool isGenerator=source.rfind("GEN",0)==0;
            const QVector3D approach(delta.x() < 0 ? -.115f : .115f, .021f, isGenerator?-.064f:.052f);
            if (aInst) c2 = exitB + approach;
            else c1 = exitA + approach;
        }
        if (aInst) c1.setY(.0025f);
        if (bInst) c2.setY(.0025f);
        // TEC IMG_0090: the supply leads bend away from the hole field.
        // Keep both plug anchors, but route via the left/front edge. Use
        // board axes so the route is independent of endpoint insertion order.
        const bool postA = w.a.rfind("BP:",0)==0;
        const bool postB = w.b.rfind("BP:",0)==0;
        if ((postA && w.b.rfind("PSU_",0)==0) || (postB && w.a.rfind("PSU_",0)==0)) {
            const auto& board = m_assets.breadboard;
            const auto& post = postA ? w.a : w.b;
            const float lane = post=="BP:0" ? .040f : post=="BP:1" ? .020f : 0.f;
            const auto front = board.pos - board.axisX*(.145f+lane)
                                       - board.axisY*(.095f+lane) + board.axisZ*.0045f;
            const auto start = postA ? exitA : exitB;
            appendCatenaryCable(m_dynamicMeshes,start,start+board.axisZ*.026f,
                                front-board.axisX*.040f,front,.0016,col,16);
            appendCatenaryCable(m_dynamicMeshes,front,front+board.axisX*.360f,
                                postA ? c2 : c1,postA ? exitB : exitA,.0016,col,32);
            continue;
        }
        // A vertical banana plug must leave upward rather than back into its body.
        if (aInst && w.a.rfind("BP:",0)==0) c1=exitA+tanA*.075f;
        if (bInst && w.b.rfind("BP:",0)==0) c2=exitB+tanB*.075f;

        appendCatenaryCable(m_dynamicMeshes, exitA, c1, c2, exitB, aInst || bInst ? 0.0016 : 0.0011, col, (aInst || bInst) ? 32 : 12);
    }

    // 3. Sondas físicas GDS-1202B (BNC exacto -> cable coaxial -> gancho en tip1 y clip en gnd1)
    for (int channel : {1, 2}) {
        const bool ch2 = channel == 2;
        const auto& probe = ch2 ? m_state.scope.probe2 : m_state.scope.probe1;
        const auto& tip = ch2 ? m_state.scope.tip2 : m_state.scope.tip1;
        const auto& gnd = ch2 ? m_state.scope.gnd2 : m_state.scope.gnd1;
        QVector3D bncTan;
        QVector3D bnc = m_assets.terminals.value(ch2 ? "GDS_CH2" : "GDS_CH1", QVector3D(-0.10f, 0.03f, -0.09f));
        bncTan = QVector3D(0.0f, 0.159318f, 0.987227f).normalized();
        if (probe != "off" && !tip.empty()) {
            QString ringCol = ch2 ? "#30B7D9" : (probe == "10x") ? "#4A5260" : (probe == "bnc" ? "#D2D5DA" : "#E86A92");
            QVector3D plugEnd = bnc + bncTan * 0.026f;
            m_dynamicMeshes.append(makeSegment("cyl", bnc, bnc + bncTan * 0.016f, 0.0074, "#24262A", 0.15, 0.35));
            m_dynamicMeshes.append(makeSegment("cyl", bnc + bncTan * 0.012f, bnc + bncTan * 0.016f, 0.0079, ringCol, 0.0, 0.35));
            m_dynamicMeshes.append(makeSegment("cyl", bnc + bncTan * 0.016f, plugEnd, 0.0044, "#18191C", 0.0, 0.45));

            QVector3D tipTan, gndTan;
            QVector3D tipPos = resolveEndpoint3D(tip, tipTan);
            QVector3D gndPos = resolveEndpoint3D(gnd, gndTan);
            appendScopeHandle(m_dynamicMeshes, tipPos, tipTan, plugEnd, bncTan, ch2,
                              ringCol, gndPos, gndTan, !gnd.empty());
        } else if (!ch2) {
            // Sonda desconectada reposando sobre el mesón delante del panel izquierdo (H01 visual: BNC CH1 vacío)
            QVector3D restA(-0.29f, 0.006f, 0.045f);
            QVector3D restHook(-0.34f, 0.008f, 0.125f);
            m_dynamicMeshes.append(makeSegment("cyl", restA, restA + QVector3D(0.010f, 0.004f, -0.022f), 0.0074, "#24262A", 0.15, 0.35));
            appendCatenaryCable(m_dynamicMeshes, restA, QVector3D(-0.32f, 0.006f, 0.07f),
                                QVector3D(-0.35f, 0.006f, 0.095f), restHook, 0.0018, "#1A1B1E", 10);
            m_dynamicMeshes.append(makeSegment("cyl", restHook, restHook + QVector3D(-0.020f, 0.004f, 0.022f), 0.0040, "#24262B", 0.0, 0.40));
        }
    }

    // 4. Puntas reales del multímetro GDM-8341 (conectadas a GDM_HI/GDM_MA y GDM_COM -> hoyos probados)
    if (dmmProbes()) {
        QVector3D tR, tB;
        QVector3D portR = resolveEndpoint3D("DMM_HI", tR);
        QVector3D portB = resolveEndpoint3D("DMM_LO", tB);
        QVector3D holeR = resolveEndpoint3D(m_state.dmm.probeR, tR);
        QVector3D holeB = resolveEndpoint3D(m_state.dmm.probeB, tB);

        auto addDmmProbe = [&](const QVector3D& port, const QVector3D& hole, const QVector3D& hTan, const QString& col) {
            const QVector3D normal(-0.1522f, 0.2955f, 0.943f);
            QVector3D pOut = port + normal * 0.024f;
            for (int k : {0,1,2,3}) {
                auto ridge = port + normal * (0.007f + 0.003f*k);
                m_dynamicMeshes.append(makeSegment("cyl", ridge, ridge+normal*.0013f, .0061, "#C5BDB0", 0.0, .42));
            }
            m_dynamicMeshes.append(makeSegment("cyl", port, pOut, 0.0055, "#E8E3D8", 0.0, 0.36));
            // IMG_0165 / IMG_0166: pale shafts with coloured tips and a flared stop.
            const bool black = (port == portB);
            const QVector3D start = hole + hTan * .006f;
            const Shaft stylus{m_dynamicMeshes, start, (hTan * .62f +
                QVector3D(black ? .75f : .45f, 0, black ? .30f : -.02f)).normalized()};
            const QString shell = "#E1DCD0";
            m_dynamicMeshes.append(makeSegment("cyl", hole - hTan * .002f, start, .00052, "#D4D7DC", .93, .16));
            stylus.section(-.4f, 7, .69f, "#D4D7DC", .91, .19);
            stylus.section(7, 12, 1.52f, col);
            stylus.section(12, 19, 2.17f, col);
            stylus.section(19, 25, 2.82f, col);
            stylus.section(25, 30, 3.24f, shell);
            stylus.section(30, 32, 5.89f, shell);
            stylus.section(32, 35, 4.2f, "#BCB8AE");
            stylus.section(35, 75, 3.46f, shell);
            stylus.section(75, 81, 2.89f, shell);
            stylus.section(81, 89, 2.26f, col);
            for (float a : {82.f, 84.f, 86.f})
                stylus.section(a, a + 1, 2.55f, col);
            const QVector3D bend = pOut + QVector3D(.032f, -.003f, .063f);
            appendCatenaryCable(m_dynamicMeshes, pOut, pOut + normal * .026f,
                                bend + QVector3D(-.006f, .007f, -.019f), bend, .00145, col, 9);
            appendCatenaryCable(m_dynamicMeshes, bend, bend + QVector3D(.032f, -.061f, .139f),
                                stylus.at(196), stylus.at(89), .00145, col, 40);
        };
        addDmmProbe(portR, holeR, tR, "#B81E1E");
        addDmmProbe(portB, holeB, tB, "#1A1B1E");
    }

    if (rgbFound) {
        const auto high=std::max({red,green,blue});
        auto tint=high>.001?QColor::fromRgbF(red/high,green/high,blue/high):QColor("#596368");
        drawLed(commonPos,commonNormal,tint,high);
    }
    if (previous != m_dynamicMeshes) emit meshesChanged();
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

QVariantList LabBridge::wiresList() const {
    QVariantList out;
    for (const auto& w : m_state.wires) {
        QVariantMap m;
        m["id"] = QString::fromStdString(w.id);
        m["a"] = QString::fromStdString(lab::endpointLabel(w.a));
        m["b"] = QString::fromStdString(lab::endpointLabel(w.b));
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

void LabBridge::resetPanelState() {
    endPanelHold(true);
    m_hanEntry.clear(); m_hanMenu.clear(); m_hanChannel = 1; m_hanDigit = 0;
    m_hanHelp.clear(); m_hanPeriod = false; m_hanAngle = 0.; m_hanParam = "freq";
    m_dmmHeld = m_dmmShift = m_dmmSecond = false;
    m_mathMenu=false; m_mathAdjust=0;
    m_measures = {};
    m_psuView = m_psuLock = m_forceTrigger = m_triggerMenu = false;
    m_psuBlink.stop();
    m_psuSetup = PsuSetup::None;
    m_psuFour = true;
    m_psuStartup = false;
    m_leftIn = m_state.psu.mode == 2;
    m_psuPower = true;
}

void LabBridge::setPreset(int id) {
    if (m_hasPresetInit) pushUndoSnapshot();
    m_hasPresetInit = true;
    m_pendingHoleA.clear();
    m_movingCompId.clear();
    m_hoveredHole.clear();
    m_lastPressedBtn.clear();
    m_hanParam = "freq";
    const bool fuse=m_state.dmm.fuseOpen;
    const std::string prevSolver = m_state.solverBackend;
    m_activeTool="inspect";
    m_state = lab::makePresetBench(std::max(0, std::min(14, id)));
    m_state.dmm.fuseOpen=fuse;
    if (!prevSolver.empty()) m_state.solverBackend = prevSolver;
    m_liftId.clear();
    resetPanelState();
    m_hasFrozenScope = false;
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
    if (pm != "off" && pm != "bnc" && pm != "1x" && pm != "10x") return;
    m_state.scope.probe1 = pm;
    m_state.scope.screenAttn1 = (pm == "10x") ? 10 : 1;
    recompute(QString("Sonda CH1: %1").arg(mode));
}

void LabBridge::setScreenAttn(int attn) {
    m_state.scope.screenAttn1 = (attn == 10) ? 10 : 1;
    recompute(QString("Ajuste pantalla GDS-1202B: %1x").arg(m_state.scope.screenAttn1));
}

void LabBridge::setScopeVdiv(double v) {
    m_state.scope.vdiv1 = std::max(0.005, std::min(20.0, v));
    recompute();
}

void LabBridge::setScopeSdiv(double s) {
    m_state.scope.sdiv = std::max(1e-7, std::min(5.0, s));
    recompute();
}

void LabBridge::setScopeTrig(double level, int slope) {
    m_state.scope.trigLevel = level;
    m_state.scope.trigSlope = (slope == 1) ? 1 : 0;
    recompute();
}

void LabBridge::cycleScopeCoupling() {
    m_state.scope.coupling1 = (m_state.scope.coupling1 + 1) % 3;
    recompute();
}

void LabBridge::toggleScopeFlag(const QString& flag) {
    if (flag == "run") {
        m_state.scope.singleArmed = false;
        m_state.scope.run = !m_state.scope.run;
        recompute(m_state.scope.run ? "GDS Run" : "GDS Stop (traza congelada)");
        return;
    } else if (flag == "single") {
        m_state.scope.run = true;
        m_state.scope.singleArmed = true;
        recompute("GDS Single captura única");
        return;
    } else if (flag == "default") {
        m_state.scope.singleArmed = false; m_triggerMenu = m_mathMenu = false;
        m_state.scope.measureMenu = false;
        m_measures = {};
        m_state.scope.mathMode=0; m_state.scope.mathY=0.; m_state.scope.mathVdiv=1.;
        m_state.scope.mathA=1; m_state.scope.mathB=2;
        m_state.scope.run = true;
        m_state.scope.vdiv1 = 2.0; m_state.scope.vdiv2 = 2.0; m_state.scope.sdiv = 0.001;
        m_state.scope.trigLevel = 0.0; m_state.scope.coupling1 = 0; m_state.scope.bwLimit = false;
        m_state.scope.invert1 = false; m_state.scope.fftOn = false; m_state.scope.cursorsOn = false;
        recompute("GDS Default Setup");
        return;
    } else if (flag == "ch1") {
        m_state.scope.ch1On = !m_state.scope.ch1On;
    } else if (flag == "ch2") {
        m_state.scope.ch2On = !m_state.scope.ch2On;
    } else if (flag == "bw") {
        m_state.scope.bwLimit = !m_state.scope.bwLimit;
    } else if (flag == "invert") {
        m_state.scope.invert1 = !m_state.scope.invert1;
    } else if (flag == "menu") {
        m_mathMenu = m_triggerMenu = false;
        m_measures.closeSide();
        m_state.scope.measureMenu = !m_state.scope.measureMenu;
        refreshScopePanel(measureMenu() ? "Measure: Add o Remove" : "Measure: menú cerrado");
        return;
    } else if (flag == "fft") {
        m_state.scope.mathMode=0;
        m_state.scope.fftOn = !m_state.scope.fftOn;
    } else if (flag == "cursors") {
        m_state.scope.cursorsOn = !m_state.scope.cursorsOn;
    } else if (flag == "autoset") {
        m_state.scope.singleArmed = false;
        m_state.scope.run = true;
        m_hasFrozenScope = false;
        m_output = lab::advanceBench(m_state);
        double v = std::max(0.5, std::max(m_output.ch1Acq.stats.vpp, std::fabs(m_output.ch1DisplayedDc)));
        for (double vd : kScopeVdivSteps) {
            if (vd * 3.2 >= v) { m_state.scope.vdiv1 = vd; break; }
        }
        if (m_output.ch1Acq.stats.freq > 0.1) {
            double targetSdiv = 0.25 / m_output.ch1Acq.stats.freq; // ~2.5 periodos en 10 divs
            m_state.scope.sdiv = kScopeSdivSteps[nearestStepIndex(targetSdiv, kScopeSdivSteps, 19)];
        }
    }
    recompute();
}

void LabBridge::setDmmMode(const QString& mode) {
    m_dmmShift = false;
    if (dmmMode() != mode) {
        m_dmmSecond = false; m_state.dmm.secondary.clear();
        m_state.dmm.hold = m_state.dmm.rel = false;
        m_state.dmm.manualFullScale = 0.;
    }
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
    if (flag == "hold") {
        if (!QStringList{"DCV", "ACV", "DCI", "ACI", "OHM", "FREQ"}.contains(dmmMode())) {
            recompute("GDM: HOLD no disponible en este modo"); return;
        }
        m_state.dmm.hold = true;
    }
    else if (flag == "rel") {
        auto& d=m_state.dmm;
        if (!d.rel && (!QStringList{"DCV","ACV","DCI","ACI"}.contains(dmmMode()) ||
                     !m_output.dmmConnected || m_output.dmmMain.overload || d.hold)) {
            recompute("GDM: REL implementado solo con lectura válida V/A sin HOLD"); return;
        }
        d.rel=!d.rel;
        d.relRef=d.rel ? m_output.dmmMain.value : 0.;
    }
    recompute();
}

// Monotonic wall time, not animation frames. A hidden or throttled window
// may miss the timer notification; check elapsed time on release as well.
void LabBridge::beginPanelHold(const QString& id) {
    endPanelHold(true);
    m_heldButton=id;
    m_heldSince.start();
    m_holdTimer.setSingleShot(true);
    m_holdTimer.setTimerType(Qt::PreciseTimer);
    connect(&m_holdTimer,&QTimer::timeout,this,&LabBridge::onPanelHold,Qt::UniqueConnection);
    m_holdTimer.start(id=="GDM_BTN_2ND" ? 1001 : 2001);
}

void LabBridge::onPanelHold() {
    if (m_heldButton.isEmpty()) return;
    // If the native timer wakes just before the threshold, retain the press.
    // endPanelHold on release is also authoritative.
    if (m_heldSince.elapsed()<m_holdTimer.interval()) {
        QTimer::singleShot(2,Qt::PreciseTimer,this,&LabBridge::onPanelHold);
        return;
    }
    endPanelHold(false);
}

void LabBridge::endPanelHold(bool cancelled) {
    m_holdTimer.stop();
    const QString id=m_heldButton;
    m_heldButton.clear();
    if (id.isEmpty()) return;
    const auto elapsed=m_heldSince.elapsed();
    m_lastPanelHold=QString("%1 %2ms / %3ms%4").arg(id).arg(elapsed).arg(m_holdTimer.interval())
        .arg(cancelled ? " cancelled" : "");
    if (!cancelled && elapsed >= m_holdTimer.interval()) sustainControl(id);
}

void LabBridge::sustainControl(const QString& control) {
    if (control == "GPE_BTN_SETVIEW" && m_psuPower && !psuSettingUp()) {
        m_psuView = false;
        m_psuLock = !m_psuLock;
        if (!m_psuLock) m_state.psu.on = false;
        recompute(m_psuLock ? "GPE: V bloqueado" : "GPE: desbloqueado, salida OFF");
    } else if (control == "GDM_BTN_2ND") {
        m_dmmSecond = false; m_state.dmm.secondary.clear(); recompute("GDM: solo lectura principal");
    } else if (control == "GDM_BTN_HOLD") {
        m_state.dmm.hold = false; recompute("GDM: lectura continua");
    }
}

// In order of the six physical keys. A blank label has no action.
QStringList LabBridge::hanSoftkeys() const {
    if (m_hanMenu=="wave") return {"Return","Sine","Square","Triangle","Ramp","Noise"};
    if (m_hanMenu=="utility") return {"Return","CH1 Set","CH2 Set","Units","",""};
    if (m_hanMenu=="load") return {"Return",genLoad50()?"Imped\n50 Ω":"Imped\nHighZ","","","",""};
    if (m_hanMenu=="units") return {"Return",m_hanPeriod?"Period\n→ Freq":"Freq\n→ Period","","","",""};
    if (!m_hanEntry.isEmpty()) {
        if (m_hanParam=="freq" && m_hanPeriod) return {"Cancel","s","ms","µs","ns","Delete"};
        if (m_hanParam=="freq") return {"Cancel","Hz","kHz","MHz","mHz","Delete"};
        if (m_hanParam=="offset") return {"Cancel","V","mV","","","Delete"};
        if (m_hanParam=="vpp") return {"Cancel","Vpp","mVpp",genWave()=="sine"?"Vrms":"","","Delete"};
        return {"Cancel",m_hanParam=="duty"?"%":"deg","","","", "Delete"};
    }
    return {"Return",m_hanPeriod?"Period":"Frequency","Amplitude","Offset","Phase",genWave()=="square"?"Duty":""};
}

void LabBridge::selectHanChannel(int channel) {
    if (!m_state.genPower) return;
    m_hanChannel = channel == 2 ? 2 : 1;
    m_hanHelp.clear(); m_hanParam = "freq";
    m_hanMenu.clear(); m_hanEntry.clear(); m_hanDigit = m_hanPeriod ? -4 : 0;
    recompute(QString("Hantek: editar CH%1").arg(m_hanChannel));
}

void LabBridge::setGeneratorLoad(bool load50) {
    auto& g = generator();
    if (!m_state.genPower || g.load50 == load50) return;
    // HDG3000B manual pp.72-73: display convention, NOT another source.
    const double ratio = load50 ? .5 : 2.;
    g.vpp *= ratio;
    g.offset *= ratio;
    g.load50 = load50;
    recompute("Hantek: referencia de carga, salida sin cambios");
}

void LabBridge::setGenWave(const QString& wave) {
    if (!m_state.genPower) return;
    if (genWave() != wave && (wave == "triangle" || genWave() == "triangle"))
        generator().duty = .5; // Do not carry Square's duty into a triangular preset.
    generator().wave = wave.toStdString();
    m_hanEntry.clear(); m_hanMenu.clear(); m_hanHelp.clear();
    m_hanParam = "freq"; m_hanDigit = m_hanPeriod ? -4 : 0;
    recompute(QString("Hantek HDG3000B -> %1").arg(wave));
}

void LabBridge::setGenParams(bool on, double freq, double vpp, double offset, bool load50) {
    if (!m_state.genPower) return;
    auto& g = generator();
    if (load50 != g.load50) { setGeneratorLoad(load50); return; }
    const double factor = load50 ? .5 : 1.;
    g.on = on;
    g.freq = std::clamp(freq,.1,5e6);
    g.vpp = std::clamp(vpp,.01*factor,20.*factor);
    g.offset = std::clamp(offset,-10.*factor,10.*factor);
    recompute();
}

// GPE-2323 manual pp.27-29: hold the key during power-up. The 3D single
// pointer gesture drags the held key onto POWER. Settings live in this bench.
void LabBridge::startPsuSetup(const QString& heldKey) {
    if (m_psuPower || (heldKey!="GPE_BTN_SETVIEW" && heldKey!="GPE_BTN_OUTPUT")) return;
    m_psuPower=true;
    m_state.psu.on=m_psuView=m_psuLock=false;
    m_psuSetup = heldKey=="GPE_BTN_SETVIEW" ? PsuSetup::Resolution : PsuSetup::Startup;
    m_psuChoice = m_psuSetup==PsuSetup::Resolution ? m_psuFour : m_psuStartup;
    m_psuBlinkOn=true;
    m_psuBlink.start(500); // display cadence chosen for the simulation
    recompute(m_psuSetup==PsuSetup::Resolution ?
              "Resolucion LCD: SET VIEW alterna 3/4 digitos; ON/OFF confirma" :
              "Salida al encender: SET VIEW alterna ON/OFF; ON/OFF confirma");
}

void LabBridge::setPsuParams(bool on, double voltage, double ilimit) {
    setPsuFull(on, m_state.psu.mode, voltage, ilimit, m_state.psu.ch2Voltage, m_state.psu.ch2Ilimit);
}

void LabBridge::setPsuFull(bool on, int mode, double ch1V, double ch1I, double ch2V, double ch2I) {
    if (!m_psuPower || psuSettingUp()) return;
    auto& ps = m_state.psu;
    mode = std::clamp(mode,0,2);
    const bool changed = mode != ps.mode;
    if (changed) {
        ps.mode = mode;
        if (mode != 0) m_leftIn = mode == 2;
        on = false; // manual p.25: tracking transitions disable output
    } else {
        if (!m_psuLock) ps.voltage = std::clamp(ch1V,0.,32.);
        ps.ilimit = lab::PsuState::limitA(ch1I);
        if (mode == 0 && !m_psuLock) ps.ch2Voltage = std::clamp(ch2V,0.,32.);
        if (mode != 2) ps.ch2Ilimit = lab::PsuState::limitA(ch2I);
    }
    ps.on = on;
    m_psuView = false;
    const char* mname = m_state.psu.mode == 1 ? "Series" : (m_state.psu.mode == 2 ? "Parallel" : "Independent");
    recompute(QString("GPE-2323 %1 | CH1=%2V CH2=%3V | %4").arg(on ? "ON" : "OFF")
              .arg(m_state.psu.voltage, 0, 'f', 1).arg(psuCh2Voltage(), 0, 'f', 1).arg(mname));
}

bool LabBridge::addComponent(const QString& kind, const QString& a, const QString& b, double nominal) {
    if (a.isEmpty() || b.isEmpty() || a == b) {
        m_notice = "Componente inválido: terminales vacíos o idénticos";
        emit stateChanged();
        return false;
    }
    pushUndoSnapshot();
    lab::BenchComp c;
    c.id = nextId(m_state.comps, kind.toStdString());
    c.kind = kind.toStdString();
    c.a = a.toStdString();
    c.b = b.toStdString();
    c.nominal = nominal;
    c.actual = nominal;
    if (kind=="C" && nominal<=1.e-7) c.esr=2.;
    if (kind=="LED") c.ledHex=m_ledColor.toStdString();
    m_state.comps.push_back(c);
    QString extraWarn = (lab::rawNetOfEndpoint(c.a) == lab::rawNetOfEndpoint(c.b))
        ? " (Aviso: ambos terminales en la misma pista horizontal)" : "";
    recompute(QString("Componente añadido: %1 en %2-%3%4")
              .arg(QString::fromStdString(c.id))
              .arg(QString::fromStdString(lab::endpointLabel(c.a)))
              .arg(QString::fromStdString(lab::endpointLabel(c.b)))
              .arg(extraWarn));
    return true;
}

bool LabBridge::moveComponent(const QString& id, const QString& newA, const QString& newB) {
    if (id.isEmpty() || newA.isEmpty() || newB.isEmpty() || newA == newB) {
        m_notice = "Movimiento inválido: terminales vacíos o idénticos";
        emit stateChanged();
        return false;
    }
    const std::string sid = id.toStdString();
    for (auto& c : m_state.comps) {
        if (c.id == sid) {
            c.a = newA.toStdString();
            c.b = newB.toStdString();
            recompute(QString("Componente %1 movido a %2-%3")
                      .arg(id)
                      .arg(QString::fromStdString(lab::endpointLabel(c.a)))
                      .arg(QString::fromStdString(lab::endpointLabel(c.b))));
            return true;
        }
    }
    m_notice = "Componente no encontrado: " + id;
    emit stateChanged();
    return false;
}

bool LabBridge::addWire(const QString& a, const QString& b, int color) {
    if (a.isEmpty() || b.isEmpty() || a == b) {
        m_notice = "Cable inválido: extremos vacíos o idénticos";
        emit stateChanged();
        return false;
    }
    pushUndoSnapshot();
    lab::BenchWire w;
    w.id = nextId(m_state.wires, "W");
    w.a = a.toStdString();
    w.b = b.toStdString();
    w.color = color;
    m_state.wires.push_back(w);
    recompute(QString("Cable %1 conectado (%2 -> %3)")
              .arg(QString::fromStdString(w.id))
              .arg(QString::fromStdString(lab::endpointLabel(w.a)))
              .arg(QString::fromStdString(lab::endpointLabel(w.b))));
    return true;
}

void LabBridge::removeComponent(const QString& id) {
    pushUndoSnapshot();
    const std::string sid = id.toStdString();
    m_state.comps.erase(std::remove_if(m_state.comps.begin(), m_state.comps.end(),
                        [&](const lab::BenchComp& c) { return c.id == sid; }),
                        m_state.comps.end());
    recompute(QString("Componente retirado: %1").arg(id));
}

void LabBridge::removeWire(const QString& id) {
    pushUndoSnapshot();
    const std::string sid = id.toStdString();
    m_state.wires.erase(std::remove_if(m_state.wires.begin(), m_state.wires.end(),
                        [&](const lab::BenchWire& w) { return w.id == sid; }),
                        m_state.wires.end());
    recompute(QString("Cable retirado: %1").arg(id));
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
    auto next = lab::parseBenchStateJson(raw.toStdString());
    if (!next) {
        m_notice = "Error JSON: " + QString::fromStdString(next.error());
        emit stateChanged();
        return false;
    }
    m_liftId.clear();
    pushUndoSnapshot();
    next->dmm.fuseOpen = next->dmm.fuseOpen || m_state.dmm.fuseOpen;
    m_state = std::move(*next);
    resetPanelState();
    m_hasFrozenScope = false;
    recompute("Cargado: " + path);
    return true;
}

QImage LabScreenProvider::requestImage(const QString& id, QSize* size, const QSize& requestedSize) {
    Q_UNUSED(requestedSize);
    if (!m_bridge) return {};
    const QString key = id.section('?', 0, 0);
    QImage img;
    if (key == "scope") img = paintScopeScreen(m_bridge->state(), m_bridge->displayScopeOutput(), m_bridge);
    else if (key == "dmm") img = paintDmmScreen(m_bridge->state(), m_bridge->output(), m_bridge);
    else if (key == "hantek") img = paintHantekScreen(m_bridge->state(), m_bridge->output(), m_bridge->hanSelectedParam(), m_bridge);
    else if (key == "psu") img = paintPsuScreen(m_bridge->state(), m_bridge->output(), m_bridge);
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

int LabBridge::markSubtreePickable(QObject* root, const QString& ctrlId) {
    if (!root) return 0;
    int count = 0;
    auto checkAndMark = [&](QObject* obj) {
        if (!obj) return;
        if (obj->metaObject()->indexOfProperty("pickable") >= 0) {
            obj->setProperty("pickable", true);
            obj->setObjectName(ctrlId);
            ++count;
            // GPE-2323 manual p.32: green plastic is illuminated only with OUTPUT.
            // Use the imported material, not a second mesh covering the button.
            if (ctrlId == "GPE_BTN_OUTPUT" && obj->metaObject()->indexOfProperty("materials") >= 0) {
                const QQmlListReference materials(obj,"materials");
                if (materials.canCount() && materials.canAt() && materials.count()==1) {
                    auto* mat = materials.at(0);
                    if (!mat || mat->metaObject()->indexOfProperty("emissiveFactor")<0 ||
                        mat->metaObject()->indexOfProperty("baseColor")<0) return;
                    auto light = [this,mat] {
                        const bool lit = psuPower() && psuOn() && !psuSettingUp();
                        mat->setProperty("baseColor",lit ? QColor(93,204,100) : QColor(48,111,55));
                        mat->setProperty("emissiveFactor",QVariant::fromValue(
                            lit ? QVector3D(.042f,.42f,.070f) : QVector3D()));
                    };
                    connect(this,&LabBridge::stateChanged,mat,light);
                    light();
                }
            }
        }
    };
    checkAndMark(root);
    const auto kids = root->findChildren<QObject*>();
    for (QObject* child : kids) {
        checkAndMark(child);
    }
    return count;
}

int LabBridge::markChassisPickable(QObject* sceneRoot) {
    if (!sceneRoot) return 0;
    int count = 0;
    const auto kids = sceneRoot->findChildren<QObject*>();
    for (QObject* child : kids) {
        if (child->objectName().startsWith("PB_CUERPO") &&
            child->metaObject()->indexOfProperty("pickable") >= 0) {
            child->setProperty("pickable", true);
            child->setObjectName("PB_SURFACE");
            ++count;
        }
    }
    return count;
}

void LabBridge::pushUndoSnapshot() {
    if (m_suppressUndo) return;
    m_undoStack.push_back(m_state);
    if (m_undoStack.size() > 64) {
        m_undoStack.erase(m_undoStack.begin());
    }
    m_redoStack.clear();
}

bool LabBridge::undo() {
    if (m_undoStack.empty()) return false;
    m_redoStack.push_back(m_state);
    m_state = std::move(m_undoStack.back());
    m_undoStack.pop_back();
    m_suppressUndo = true;
    recompute("Deshacer aplicado");
    m_suppressUndo = false;
    return true;
}

bool LabBridge::redo() {
    if (m_redoStack.empty()) return false;
    m_undoStack.push_back(m_state);
    m_state = std::move(m_redoStack.back());
    m_redoStack.pop_back();
    m_suppressUndo = true;
    recompute("Rehacer aplicado");
    m_suppressUndo = false;
    return true;
}

void LabBridge::clearBreadboard() {
    setPreset(12);
}

bool LabBridge::ngspiceAvailable() const {
    return lab::probeNgspice().available;
}

QString LabBridge::ngspiceVersion() const {
    auto info = lab::probeNgspice();
    return QString::fromStdString(info.version.empty() ? "ngspice" : info.version);
}

QString LabBridge::crosscheckSummary() const {
    const auto& sc = m_output.solverCheck;
    if (sc.requested == "crosscheck" && sc.crosscheckRan) {
        return QString::asprintf("MNA vs %s: max=%.2f mV (%.3f%%) [%s]",
                                 sc.active.c_str(), sc.maxAbsDiffV * 1000.0, sc.maxRelPct,
                                 sc.within1Pct ? "PASS <1%" : "WARN >1%");
    }
    if (sc.fallbackUsed) {
        return QString("Fallback MNA (%1)").arg(QString::fromStdString(sc.solverError));
    }
    return QString("Motor activo: %1").arg(QString::fromStdString(sc.active));
}

void LabBridge::setCustomCompKind(const QString& k) {
    if (m_customCompKind != k) { m_customCompKind = k; emit stateChanged(); }
}

void LabBridge::setCustomCompValue(double v) {
    if (v > 0.0 && std::fabs(m_customCompValue - v) > 1e-12) { m_customCompValue = v; emit stateChanged(); }
}

void LabBridge::setProbe2(const QString& mode) {
    m_state.scope.probe2 = mode.toStdString();
    m_state.scope.ch2On = (mode != "off");
    recompute("Sonda CH2 -> " + mode);
}

void LabBridge::setScreenAttn2(int attn) {
    m_state.scope.screenAttn2 = (attn == 10) ? 10 : 1;
    recompute(QString("Atenuación pantalla CH2 -> %1x").arg(m_state.scope.screenAttn2));
}

void LabBridge::setScopeVdiv2(double v) {
    m_state.scope.vdiv2 = std::max(0.005, std::min(10.0, v));
    recompute(QString("CH2 V/div -> %1").arg(m_state.scope.vdiv2));
}

void LabBridge::cycleScopeCoupling2() {
    m_state.scope.coupling2 = (m_state.scope.coupling2 + 1) % 3;
    recompute("Acoplamiento CH2 actualizado");
}

void LabBridge::toggleScopeInvert2() {
    m_state.scope.invert2 = !m_state.scope.invert2;
    recompute(m_state.scope.invert2 ? "CH2 Invert ON" : "CH2 Invert OFF");
}

void LabBridge::setScopeMathMode(int mode) {
    m_state.scope.mathMode = std::max(0, std::min(3, mode));
    static const char* kMathNames[4] = {"OFF", "CH1-CH2", "CH1+CH2", "CH1*CH2"};
    recompute(QString("Math -> %1").arg(kMathNames[m_state.scope.mathMode]));
}

void LabBridge::setScopeXyMode(bool on) {
    m_state.scope.xyMode = on;
    if (on) {
        m_state.scope.ch1On = true;
        m_state.scope.ch2On = true;
    }
    recompute(on ? "GDS Modo XY activo (CH1=X, CH2=Y)" : "GDS Modo YT (base de tiempo)");
}

void LabBridge::setScopeAcqMode(int mode) {
    m_state.scope.acqMode = std::clamp(mode, 0, 3);
    m_state.scope.highResAcq = (m_state.scope.acqMode == 3);
    static const char* kAcqNames[4] = {"Sample", "Peak Detect", "Average", "High-Res"};
    recompute(QString("GDS Adquisición -> %1").arg(kAcqNames[m_state.scope.acqMode]));
}

void LabBridge::setDmmManualFullScale(double fullScale) {
    m_state.dmm.manualFullScale = (fullScale > 0.0 && std::isfinite(fullScale)) ? fullScale : 0.0;
    recompute(m_state.dmm.manualFullScale > 0.0
        ? QString("GDM Rango manual -> %1").arg(m_state.dmm.manualFullScale)
        : "GDM Rango AUTO");
}

void LabBridge::setDmmDbmRef(double ohms) {
    if (!std::isfinite(ohms)) return;
    m_state.dmm.dbmRefOhms = std::clamp(ohms, 50.0, 10000.0);
    recompute(QString("GDM dBm Ref -> %1 Ohm").arg(m_state.dmm.dbmRefOhms, 0, 'f', 0));
}

void LabBridge::toggleDmmMinMax() {
    auto& d = m_state.dmm;
    d.minMaxActive = !d.minMaxActive;
    if (d.minMaxActive) {
        d.minVal = 1e30;
        d.maxVal = -1e30;
    }
    recompute(d.minMaxActive ? "GDM MIN/MAX registro activo" : "GDM MIN/MAX desactivado");
}

void LabBridge::setGenFullParams(bool on, const QString& wave, double freq, double vpp,
                                 double offset, double phaseDeg, double duty, bool load50) {
    if (!m_state.genPower) return;
    auto& g = generator();
    if (!wave.isEmpty()) g.wave = wave.toStdString();
    g.load50 = load50;
    const double factor = load50 ? 0.5 : 1.0;
    g.on = on;
    if (std::isfinite(freq)) g.freq = std::clamp(freq, 0.1, 5e6);
    if (std::isfinite(vpp)) g.vpp = std::clamp(vpp, 0.01 * factor, 20.0 * factor);
    if (std::isfinite(offset)) g.offset = std::clamp(offset, -10.0 * factor, 10.0 * factor);
    if (std::isfinite(phaseDeg)) g.phaseDeg = std::fmod(std::fmod(phaseDeg, 360.0) + 360.0, 360.0);
    if (std::isfinite(duty)) g.duty = std::clamp(duty, 0.01, 0.99);
    recompute(QString("Hantek HDG3000B serie -> %1 %2 Hz %3 Vpp").arg(QString::fromStdString(g.wave)).arg(g.freq).arg(g.vpp));
}

void LabBridge::setGenVariant(const QString& variant) {
    if (variant.isEmpty() || m_genVariant == variant) return;
    m_genVariant = variant;
    m_notice = "Hantek variante de referencia: " + variant;
    emit stateChanged();
}

void LabBridge::setPsuChannelEnable(int channel, bool on) {
    if (channel == 2) m_state.psu.ch2On = on;
    else m_state.psu.ch1On = on;
    recompute(QString("GPE-2323 CH%1 %2").arg(channel == 2 ? 2 : 1).arg(on ? "habilitado" : "deshabilitado"));
}

void LabBridge::setScopeEarthIsolated(bool isolated) {
    m_state.scope.earthIsolated = isolated;
    recompute(isolated ? "Aislamiento diferencial / trafo ON (NUNCA desconectar PE física)" : "BNC Tierra común");
}

void LabBridge::setScopeEndpoints(int channel, const QString& tip, const QString& gnd) {
    if (channel == 2) {
        if (!tip.isEmpty()) m_state.scope.tip2 = tip.toStdString();
        if (!gnd.isEmpty()) m_state.scope.gnd2 = gnd.toStdString();
    } else {
        if (!tip.isEmpty()) m_state.scope.tip1 = tip.toStdString();
        if (!gnd.isEmpty()) m_state.scope.gnd1 = gnd.toStdString();
    }
    recompute(QString("Terminales osciloscopio CH%1 actualizados").arg(channel == 2 ? 2 : 1));
}

void LabBridge::setDmmEndpoints(const QString& probeR, const QString& probeB) {
    if (!probeR.isEmpty()) m_state.dmm.probeR = probeR.toStdString();
    if (!probeB.isEmpty()) m_state.dmm.probeB = probeB.toStdString();
    recompute("Puntas DMM reubicadas");
}

void LabBridge::setSolverBackend(const QString& backend) {
    QString b = backend.trimmed().toLower();
    if (b != "mna" && b != "ngspice" && b != "crosscheck") b = "mna";
    m_state.solverBackend = b.toStdString();
    recompute("Motor eléctrico -> " + b);
}

bool LabBridge::upsertComponent(const QString& id, const QString& kind, const QString& a, const QString& b,
                                double nominal, double tolPct, double esr, double potPos, const QString& tag,
                                const QString& cPin, const QString& dPin, const QString& ePin,
                                double ratedPowerW, double ratingA, double param2, const QString& subtype) {
    if (a.isEmpty() || b.isEmpty() || a == b) return false;
    pushUndoSnapshot();
    const std::string sid = id.toStdString();
    for (auto& comp : m_state.comps) {
        if (!sid.empty() && comp.id == sid) {
            comp.kind = kind.toStdString(); comp.a = a.toStdString(); comp.b = b.toStdString();
            comp.nominal = nominal; comp.tolPct = tolPct; comp.actual = nominal;
            if (esr >= 0.0) comp.esr = esr;
            comp.potPos = potPos; comp.tag = tag.toStdString();
            if (!cPin.isEmpty()) comp.c = cPin.toStdString();
            if (!dPin.isEmpty()) comp.d = dPin.toStdString();
            if (!ePin.isEmpty()) comp.e = ePin.toStdString();
            if (ratedPowerW > 0.0) comp.ratedPowerW = ratedPowerW;
            if (ratingA > 0.0) comp.ratingA = ratingA;
            if (param2 != 0.0) comp.param2 = param2;
            if (!subtype.isEmpty()) comp.subtype = subtype.toStdString();
            recompute("Componente actualizado: " + id);
            return true;
        }
    }
    lab::BenchComp comp;
    comp.id = sid.empty() ? nextId(m_state.comps, kind.toStdString()) : sid;
    comp.kind = kind.toStdString(); comp.a = a.toStdString(); comp.b = b.toStdString();
    comp.nominal = nominal; comp.tolPct = tolPct; comp.actual = nominal;
    comp.esr = (esr >= 0.0) ? esr : 0.2;
    comp.potPos = potPos; comp.tag = tag.isEmpty() ? comp.id : tag.toStdString();
    comp.c = cPin.toStdString(); comp.d = dPin.toStdString(); comp.e = ePin.toStdString();
    if (ratedPowerW > 0.0) comp.ratedPowerW = ratedPowerW;
    if (ratingA > 0.0) comp.ratingA = ratingA;
    comp.param2 = param2;
    comp.subtype = subtype.toStdString();
    m_state.comps.push_back(comp);
    recompute("Componente agregado: " + QString::fromStdString(comp.id));
    return true;
}

QVariantList LabBridge::tecLabsModel() const {
    QJsonDocument doc = QJsonDocument::fromJson(QByteArray::fromStdString(lab::electronics::tecLabsCatalogToJson()));
    return doc.object().value("labs").toArray().toVariantList();
}

bool LabBridge::loadTecLab(const QString& labId) {
    auto res = lab::electronics::makeTecLabBench(labId.toStdString());
    if (!res) {
        m_notice = "Error cargando práctica TEC: " + QString::fromStdString(res.error());
        emit stateChanged();
        return false;
    }
    pushUndoSnapshot();
    const std::string prevSolver = m_state.solverBackend;
    m_state = std::move(*res);
    if (!prevSolver.empty()) m_state.solverBackend = prevSolver;
    m_liftId.clear();
    m_pendingHoleA.clear();
    m_movingCompId.clear();
    m_selectedCompId.clear();
    resetPanelState();
    m_hasFrozenScope = false;
    recompute("Práctica TEC EL-2110 cargada: " + labId);
    return true;
}

QVariantMap LabBridge::evaluateCurrentTecLab() {
    if (m_state.tecLabId.empty()) {
        return QVariantMap{{"error", "No hay una práctica TEC EL-2110 activa"}, {"passed", false}};
    }
    auto ev = lab::electronics::evaluateTecLab(m_state.tecLabId, m_state, m_output);
    QJsonDocument doc = QJsonDocument::fromJson(QByteArray::fromStdString(lab::electronics::tecLabEvaluationToJson(ev)));
    m_lastTecEval = doc.object().toVariantMap();
    emit stateChanged();
    return m_lastTecEval;
}

QVariantMap LabBridge::lm3914Evaluate(double inputV, double supplyV, const QString& displayMode,
                                      const QString& scaleMode, double r1, double r2) const {
    lab::electronics::Lm3914Config cfg;
    cfg.inputVoltage = inputV;
    cfg.supplyVoltage = supplyV;
    if (auto dm = lab::electronics::parseDisplayMode(displayMode.toStdString())) cfg.displayMode = *dm;
    if (auto sm = lab::electronics::parseScaleMode(scaleMode.toStdString())) cfg.scaleMode = *sm;
    if (r1 > 0.0) cfg.r1Ohms = r1;
    if (r2 > 0.0) cfg.r2Ohms = r2;
    auto res = lab::electronics::computeLm3914(cfg);
    if (!res) return QVariantMap{{"ok", false}, {"error", QString::fromStdString(res.error())}};
    QJsonDocument doc = QJsonDocument::fromJson(QByteArray::fromStdString(lab::electronics::lm3914ToJson(cfg, *res)));
    QVariantMap m = doc.object().toVariantMap();
    m["ok"] = true;
    return m;
}

void LabBridge::setSchematicPanelActive(bool active) {
    if (m_schematicActive == active) return;
    m_schematicActive = active;
    if (active) {
        std::string title = m_state.tecLabId.empty()
            ? ("TEC EL-2110 · Preset " + std::to_string(m_state.presetId))
            : ("TEC EL-2110 · " + m_state.tecLabId);
        std::string svg = lab::schematics::exportBenchSchematicSvg(m_state, &m_output, title);
        QByteArray b64 = QByteArray::fromStdString(svg).toBase64();
        m_schematicSvgDataUri = QString("data:image/svg+xml;base64,") + QString::fromLatin1(b64);
        emit schematicChanged();
    }
}

void LabBridge::setSelectedCompId(const QString& id) {
    if (m_selectedCompId == id) return;
    m_selectedCompId = id;
    rebuildDynamicMeshes();
    emit schematicChanged();
}

bool LabBridge::exportKiCadSchematic(const QString& fileUrl) {
    QString path = fileUrl.startsWith("file:") ? QUrl(fileUrl).toLocalFile() : fileUrl;
    if (path.isEmpty()) return false;
    QFileInfo fi(path);
    QDir().mkpath(fi.absolutePath());
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) return false;
    std::string title = m_state.tecLabId.empty() ? "TEC EL-2110 Bench" : ("TEC EL-2110 - " + m_state.tecLabId);
    std::string sch = lab::schematics::exportBenchKiCadSchematic(m_state, title);
    f.write(sch.data(), static_cast<qint64>(sch.size()));
    m_notice = "Esquemático KiCad 10 (.kicad_sch) exportado: " + fi.fileName();
    emit stateChanged();
    return true;
}

bool LabBridge::exportSchematicSvgFile(const QString& fileUrl) {
    QString path = fileUrl.startsWith("file:") ? QUrl(fileUrl).toLocalFile() : fileUrl;
    if (path.isEmpty()) return false;
    QFileInfo fi(path);
    QDir().mkpath(fi.absolutePath());
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) return false;
    std::string title = m_state.tecLabId.empty() ? "TEC EL-2110 Schematic" : ("TEC EL-2110 - " + m_state.tecLabId);
    std::string svg = lab::schematics::exportBenchSchematicSvg(m_state, &m_output, title);
    f.write(svg.data(), static_cast<qint64>(svg.size()));
    m_notice = "Esquemático 2D (.svg) exportado: " + fi.fileName();
    emit stateChanged();
    return true;
}

QVariantMap LabBridge::schematicSummaryMap() const {
    auto sum = lab::schematics::summarizeBenchSchematic(m_state);
    QJsonDocument doc = QJsonDocument::fromJson(QByteArray::fromStdString(sum.jsonSummary));
    return doc.object().toVariantMap();
}

void LabBridge::setArduinoCoupled(bool coupled) {
    if (m_arduinoCoupled == coupled) return;
    m_arduinoCoupled = coupled;
    emit arduinoChanged();
    recompute(coupled ? "Arduino Uno acoplado eléctricamente a protoboard (MNA)"
                      : "Arduino Uno en modo independiente");
}

QVariantMap LabBridge::arduinoStateMap() const {
    QJsonDocument doc = QJsonDocument::fromJson(QByteArray::fromStdString(m_arduino.toJson()));
    QVariantMap m = doc.object().toVariantMap();
    m["coupled"] = m_arduinoCoupled;
    return m;
}

bool LabBridge::arduinoSelectSketch(const QString& sketchId) {
    bool ok = m_arduino.selectSketch(sketchId.toStdString());
    if (ok) {
        m_arduino.step(0.05);
        emit arduinoChanged();
        recompute("Arduino Uno sketch -> " + sketchId);
    }
    return ok;
}

QVariantMap LabBridge::arduinoLoadSketch(const QString& code) {
    std::string err;
    bool ok = m_arduino.loadSketchSource(code.toStdString(), err);
    if (ok) {
        m_arduino.step(0.05);
        emit arduinoChanged();
        recompute("Arduino Uno sketch personalizado cargado");
    }
    return QVariantMap{{"ok", ok}, {"error", QString::fromStdString(err)}, {"state", arduinoStateMap()}};
}

QVariantMap LabBridge::arduinoLoadHex(const QString& hexText) {
    std::string err;
    bool ok = m_arduino.loadIntelHex(hexText.toStdString(), err);
    if (ok) {
        m_arduino.step(0.01);
        emit arduinoChanged();
        recompute("Arduino Uno firmware Intel HEX AVR cargado");
    }
    return QVariantMap{{"ok", ok}, {"error", QString::fromStdString(err)}, {"state", arduinoStateMap()}};
}

void LabBridge::arduinoStep(double dtSec) {
    m_arduino.step(std::clamp(dtSec, 0.001, 5.0));
    emit arduinoChanged();
    if (m_arduinoCoupled) recompute();
}

void LabBridge::arduinoReset() {
    m_arduino.reset();
    emit arduinoChanged();
    recompute("Arduino Uno reiniciado (ATmega328P)");
}

void LabBridge::arduinoSetSensors(double distanceCm, double ambientTempC, double lightLux, double potA0Volts) {
    lab::mcu::SensorEnvironment env = m_arduino.sensors();
    if (std::isfinite(distanceCm) && distanceCm >= 0.0) env.distanceCm = distanceCm;
    if (std::isfinite(ambientTempC)) env.ambientTempC = ambientTempC;
    if (std::isfinite(lightLux) && lightLux >= 0.0) env.lightLux = lightLux;
    if (std::isfinite(potA0Volts)) env.potA0Volts = potA0Volts;
    m_arduino.setSensors(env);
    m_arduino.step(0.05);
    emit arduinoChanged();
    if (m_arduinoCoupled) recompute();
}

bool LabBridge::moveComponentPin(const QString& id, bool isPinB, const QString& newEndpoint) {
    if (newEndpoint.isEmpty()) return false;
    const std::string sid = id.toStdString();
    for (auto& c : m_state.comps) {
        if (c.id == sid) {
            pushUndoSnapshot();
            if (isPinB) c.b = newEndpoint.toStdString();
            else c.a = newEndpoint.toStdString();
            recompute("Patilla movida: " + id);
            return true;
        }
    }
    return false;
}

bool LabBridge::disconnectComponentPin(const QString& id, bool isPinB) {
    const std::string sid = id.toStdString();
    for (auto& c : m_state.comps) {
        if (c.id == sid) {
            pushUndoSnapshot();
            if (isPinB) { c.pinBDisconnected = true; c.lifted = "b"; }
            else { c.pinADisconnected = true; c.lifted = "a"; }
            recompute("Patilla desconectada: " + id);
            return true;
        }
    }
    return false;
}

bool LabBridge::reconnectComponentPin(const QString& id, bool isPinB) {
    const std::string sid = id.toStdString();
    for (auto& c : m_state.comps) {
        if (c.id == sid) {
            pushUndoSnapshot();
            if (isPinB) { c.pinBDisconnected = false; if (c.lifted == "b") c.lifted.clear(); }
            else { c.pinADisconnected = false; if (c.lifted == "a") c.lifted.clear(); }
            recompute("Patilla reconectada: " + id);
            return true;
        }
    }
    return false;
}

bool LabBridge::upsertWire(const QString& id, const QString& a, const QString& b, int color) {
    if (a.isEmpty() || b.isEmpty() || a == b) return false;
    pushUndoSnapshot();
    const std::string sid = id.toStdString();
    for (auto& w : m_state.wires) {
        if (!sid.empty() && w.id == sid) {
            w.a = a.toStdString(); w.b = b.toStdString(); w.color = color;
            recompute("Cable actualizado: " + id);
            return true;
        }
    }
    lab::BenchWire w;
    w.id = sid.empty() ? ("W" + std::to_string(m_state.wires.size() + 1)) : sid;
    w.a = a.toStdString(); w.b = b.toStdString(); w.color = color;
    m_state.wires.push_back(w);
    recompute("Cable conectado: " + QString::fromStdString(w.id));
    return true;
}

bool LabBridge::exportSpiceNetlist(const QString& fileUrl) {
    QString path = fileUrl.startsWith("file:") ? QUrl(fileUrl).toLocalFile() : fileUrl;
    QFileInfo fi(path);
    QDir().mkpath(fi.absolutePath());
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) return false;
    std::string net = lab::exportBenchSpiceNetlist(m_state);
    f.write(net.data(), static_cast<qint64>(net.size()));
    m_notice = "Netlist SPICE (.cir) exportada: " + fi.fileName();
    emit stateChanged();
    return true;
}

bool LabBridge::exportScopeCsv(const QString& fileUrl) {
    QString path = fileUrl.startsWith("file:") ? QUrl(fileUrl).toLocalFile() : fileUrl;
    QFileInfo fi(path);
    QDir().mkpath(fi.absolutePath());
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) return false;
    std::string csv = lab::scopeOutputToCsv(m_state, displayScopeOutput());
    f.write(csv.data(), static_cast<qint64>(csv.size()));
    m_notice = "CSV GDS-1202B exportado: " + fi.fileName();
    emit stateChanged();
    return true;
}

bool LabBridge::exportScopePng(const QString& fileUrl) {
    QString path = fileUrl.startsWith("file:") ? QUrl(fileUrl).toLocalFile() : fileUrl;
    QFileInfo fi(path);
    QDir().mkpath(fi.absolutePath());
    QImage img = paintScopeScreen(m_state, displayScopeOutput(), this);
    if (!img.save(path)) return false;
    m_notice = "PNG GDS-1202B exportado: " + fi.fileName();
    emit stateChanged();
    return true;
}

} // namespace lab3d
