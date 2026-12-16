#include "LabBridge.h"
#include <QDataStream>
#include <QIODevice>
#include "HantekOutput.h"
#include "GdmHoldPanel.h"
#include "PackageGeometry.h"
#include "CarrierGeometry.h"
#include "PackagePreview.h"
#include "UnoHeaderPosition.h"
#include "bench_display_nets.h"
#include "instruments/gdm8341/GdmScpi.h"
#include "instruments/hdg3000b/HdgScpi.h"
#include "ngspice_backend.h"
#include <QColor>
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QFont>
#include <QPainter>
#include <QPen>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QCryptographicHash>
#include <QJsonObject>
#include <QQuickWindow>
#include <QQmlListReference>
#include <QSaveFile>
#include <QUrl>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <set>
#include <string_view>
#include <utility>

namespace lab3d {
namespace {

constexpr float kelvinShankRadius=.00021f, kelvinShankHeight=.0055f;
constexpr float kelvinTouchBottomMm=.12f, kelvinTouchTopMm=kelvinShankHeight*1000.f-.45f;
constexpr double kelvinPi=3.14159265358979323846;
constexpr bool passiveKelvinPose(std::string_view mode) {
    return mode=="1x" || mode=="10x" || mode=="off";
}

static const double kScopeVdivSteps[] = {0.005, 0.01, 0.02, 0.05, 0.1, 0.2, 0.5, 1.0, 2.0, 5.0, 10.0};
static const double kScopeSdivSteps[] = {
    1e-6, 2e-6, 5e-6, 1e-5, 2e-5, 5e-5, 1e-4, 2e-4, 5e-4,
    1e-3, 2e-3, 5e-3, 1e-2, 2e-2, 5e-2, 0.1, 0.2, 0.5, 1.0
};

std::string benchExportTitle(const lab::LabBenchState& bench) {
    if (bench.tecLabId.empty()) return "Mesa libre · Preset " + std::to_string(bench.presetId);
    const auto info = lab::curriculum::findCurriculumExperiment(bench.tecLabId);
    return info ? info->courseCode + " · " + bench.tecLabId : bench.tecLabId;
}

// Build exports in memory and replace only a fully written destination. Failed
// writes must not truncate an existing design or leave a stale success notice.
bool saveExport(const QString& path, std::string_view payload, QString& notice) {
    const auto fail = [&](const QString& reason) {
        notice = QStringLiteral("No se pudo exportar %1: %2").arg(QFileInfo(path).fileName(), reason);
        return false;
    };
    if (path.trimmed().isEmpty()) return fail(QStringLiteral("ruta no válida"));
    if (payload.empty()) return fail(QStringLiteral("contenido vacío"));
    if (!QDir().mkpath(QFileInfo(path).absolutePath())) return fail(QStringLiteral("carpeta no disponible"));
    QSaveFile file(path);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly)) return fail(file.errorString());
    const auto bytes = static_cast<qint64>(payload.size());
    if (file.write(payload.data(), bytes) != bytes || !file.flush()) {
        const auto reason = file.errorString();
        file.cancelWriting();
        return fail(reason);
    }
    if (!file.commit()) return fail(file.errorString());
    return true;
}

// Keep the raw evaluator values intact for clients. The user-facing criterion
// is expressed in the measured unit; an error percentage alone is not a limit.
QVariantMap presentTecEvaluation(const lab::electronics::TecLabEvaluation& evaluation) {
    using namespace lab::electronics;
    const auto doc = QJsonDocument::fromJson(QByteArray::fromStdString(tecLabEvaluationToJson(evaluation)));
    auto result = doc.object().toVariantMap();
    const auto experiment = lab::curriculum::findCurriculumExperiment(evaluation.labId);
    const auto legacy = findTecLab(evaluation.labId);
    const auto* targets = legacy ? &legacy->targets
                        : experiment ? &experiment->rubricTargets : nullptr;
    result["requiresEvaluation"] = false;
    result["hasBankRubric"] = evaluation.totalCount > 0;
    if (experiment) result["courseCode"] = QString::fromStdString(experiment->courseCode);
    auto checks = result.value("checks").toList();
    const auto number = [](double v) {
        return QString::number(v, 'g', 5);
    };
    for (auto& item : checks) {
        auto check = item.toMap();
        const auto metric = check.value("metricId").toString();
        const auto unit = check.value("unit").toString();
        const auto measured = check.value("measured");
        QString label = check.value("label").toString();
        const bool valid = !measured.isNull() && std::isfinite(measured.toDouble());
        QString reading = valid ? number(measured.toDouble()) + " " + unit
                                : QStringLiteral("sin lectura");
        QString criterion;
        if (targets) {
            const auto target = std::find_if(targets->begin(), targets->end(),
                [&](const auto& t) { return t.metricId == metric.toStdString(); });
            if (target != targets->end()) {
                // Both catalogs permit absolute OR percentage error, but
                // the explicit minimum tolerance applies only to legacy labs.
                const double ref = target->expectedValue;
                const double tol = legacy
                    ? std::max({target->absTolerance, std::abs(ref)*target->tolerancePct/100., 1.e-9})
                    : std::max(target->absTolerance, std::max(std::abs(ref), 1.e-9)*target->tolerancePct/100.);
                check["allowedDeviation"] = tol;
                check["upperBound"] = ref + tol;
                check["lowerBound"] = ref - tol;
                if (unit == "bool") {
                    if (valid) reading = measured.toDouble() > 0.5 ? QStringLiteral("sí") : QStringLiteral("no");
                    criterion = ref > 0.5 ? QStringLiteral("debe cumplirse") : QStringLiteral("debe ser no");
                } else if (evaluation.labId == "lab10_bridge_rectifier" && metric == "scope.ch2_vpp") {
                    // Vpp is non-negative. The allowed deviation includes zero.
                    label = QStringLiteral("Rizado en RL (CH2)");
                    criterion = QStringLiteral("máximo %1 %2 · ref. %3 %2")
                        .arg(number(ref+tol), unit, number(ref));
                    if (valid && std::abs(ref)>1.e-9)
                        criterion += QStringLiteral(" · desvío de la ref. %1 % (no es el límite)")
                            .arg(number(check.value("errorPct").toDouble()));
                } else {
                    criterion = QStringLiteral("ref. %1 ± %2 %3").arg(number(ref), number(tol), unit);
                }
            }
        }
        check["criterionText"] = criterion;
        check["displayText"] = label + ": " + reading
            + (criterion.isEmpty() ? QString{} : QStringLiteral(" · ") + criterion);
        item = check;
    }
    result["checks"] = checks;
    return result;
}

// A refresh and an explicit evaluation resolve the same catalog and display
// the same criteria. Extra solves/sweeps stay out of the interactive redraw.
QVariantMap evaluateBenchPractice(const lab::LabBenchState& state, const lab::LabBenchOutput& output,
                                  bool runAdditionalMeasurements) {
    const auto& id = state.tecLabId;
    if (lab::electronics::findTecLab(id))
        return presentTecEvaluation(lab::electronics::evaluateTecLab(id, state, output));
    if (!runAdditionalMeasurements) {
        const auto exp = lab::curriculum::findCurriculumExperiment(id);
        const bool deferred = exp && std::any_of(exp->rubricTargets.begin(), exp->rubricTargets.end(),
            [](const auto& t) {
                return t.metricId == "bode_peak_hz" || t.metricId == "bode_q" ||
                       t.metricId.starts_with("cmos_v:") || t.metricId.starts_with("pf:") ||
                       t.metricId.starts_with("filter_ac:");
            });
        if (deferred) {
            return {{"labId", QString::fromStdString(id)}, {"courseCode", QString::fromStdString(exp->courseCode)},
                    {"title", QString::fromStdString(exp->title)}, {"passed", false}, {"hasBankRubric", true},
                    {"requiresEvaluation", true}, {"checks", QVariantList{}},
                    {"totalCount", static_cast<int>(exp->rubricTargets.size())},
                    {"summary", QStringLiteral("Evaluación pendiente. Ejecute la rúbrica para medir este montaje.")}};
        }
    }
    return presentTecEvaluation(lab::curriculum::evaluateCurriculumExperiment(id, state, output));
}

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

// Oriented Quick 3D box, full local sizes in metres. Respect the surface
// normal even when the two bench endpoints are at different heights.
QVariantMap makeBox(const QVector3D& center, const QVector3D& axisX, const QVector3D& axisY,
                    double dx, double dy, double dz, const QString& color,
                    double metal = 0.0, double rough = 0.42) {
    const auto y = axisY.lengthSquared() > 1.e-12f ? axisY.normalized() : QVector3D(0,1,0);
    auto z = QVector3D::crossProduct(axisX, y);
    if (z.lengthSquared() < 1.e-12f) {
        z = QVector3D::crossProduct(std::abs(y.x()) < .9f ? QVector3D(1,0,0) : QVector3D(0,0,1), y);
    }
    z.normalize();
    const auto x = QVector3D::crossProduct(y, z);
    auto m = quatToMap(QQuaternion::fromAxes(x, y, z).normalized());
    m["kind"] = "box";
    m["px"] = center.x(); m["py"] = center.y(); m["pz"] = center.z();
    m["dx"] = dx; m["dy"] = dy; m["dz"] = dz;
    m["color"] = color; m["metal"] = metal; m["rough"] = rough;
    return m;
}

QVector3D bezier3(const QVector3D& p0, const QVector3D& p1, const QVector3D& p2, const QVector3D& p3, float t) {
    float u = 1.0f - t;
    return u * u * u * p0 + 3.0f * u * u * t * p1 + 3.0f * u * t * t * p2 + t * t * t * p3;
}

// One indexed sweep per insulated run. A wire isn't a chain of overlapping
// cylinders: a transported frame gives the jacket a continuous highlight,
// including the two Bezier spans of a banana lead or a DMM cable.
struct CableSpan {
    QVector3D a, c1, c2, b;
    int steps;
};

class CableSweeps {
    static constexpr int sides = 16;
    QObject* owner;
    QVariantList& out;
    QHash<QByteArray, QQuick3DGeometry*> unused, live;

    QQuick3DGeometry* build(std::initializer_list<CableSpan> spans, float radius) const {
        QVector<QVector3D> spine;
        for (const auto& s : spans) {
            const int n = 2 * s.steps;
            for (int i = spine.isEmpty() ? 0 : 1; i <= n; ++i) {
                auto p = bezier3(s.a, s.c1, s.c2, s.b, float(i) / n);
                if (i > 0 && i < n) p.setY(std::max(.0025f, p.y()));
                if (spine.isEmpty() || (spine.last() - p).lengthSquared() > 1.e-14f)
                    spine.append(p);
            }
        }
        if (spine.size() < 2) return nullptr;
        QVector3D low = spine.front(), high = low;
        QByteArray vertices, indices;
        vertices.reserve((spine.size() * sides + 2 * (sides + 1)) * 6 * sizeof(float));
        indices.reserve(spine.size() * sides * 6 * sizeof(quint32));
        auto vertex = [&](const QVector3D& p, const QVector3D& normal) {
            const float packed[]{p.x(), p.y(), p.z(), normal.x(), normal.y(), normal.z()};
            vertices.append(reinterpret_cast<const char*>(packed), sizeof(packed));
            for (int d = 0; d < 3; ++d) {
                low[d] = std::min(low[d], p[d]);
                high[d] = std::max(high[d], p[d]);
            }
        };
        auto triangle = [&](quint32 a, quint32 b, quint32 c) {
            const quint32 face[]{a, b, c};
            indices.append(reinterpret_cast<const char*>(face), sizeof(face));
        };
        QVector3D u, cap[2][sides], ends[2];
        const int last = int(spine.size()) - 1;
        for (int i = 0; i <= last; ++i) {
            const auto before = i ? (spine[i] - spine[i-1]).normalized() : QVector3D{};
            const auto after = i < last ? (spine[i+1] - spine[i]).normalized() : QVector3D{};
            auto tangent = (before + after).normalized();
            if (tangent.isNull()) tangent = before;
            u -= tangent * QVector3D::dotProduct(u, tangent);
            if (u.lengthSquared() < 1.e-8f)
                u = QVector3D::crossProduct(tangent, std::abs(tangent.y()) < .9f
                                             ? QVector3D(0,1,0) : QVector3D(1,0,0));
            u.normalize();
            const auto v = QVector3D::crossProduct(tangent, u);
            for (int j = 0; j < sides; ++j) {
                const float angle = j * (6.28318530718f / sides);
                const auto radial = u * std::cos(angle) + v * std::sin(angle);
                const auto p = spine[i] + radial * radius;
                vertex(p, radial);
                if (i == 0 || i == last) cap[i == last][j] = p;
                if (i == last) continue;
                const int a = i * sides + j, b = i * sides + (j + 1) % sides;
                triangle(a, b, a + sides);
                triangle(b, b + sides, a + sides);
            }
            if (i == 0 || i == last) ends[i == last] = i ? tangent : -tangent;
        }
        // Split cap normals from the jacket, so plug boundaries stay crisp.
        for (int e : {0,1}) {
            const auto center = quint32(vertices.size() / (6 * sizeof(float)));
            vertex(e ? spine.back() : spine.front(), ends[e]);
            for (int j = 0; j < sides; ++j) {
                vertex(cap[e][j], ends[e]);
                const auto a = center + 1 + j, b = center + 1 + (j + 1) % sides;
                triangle(center, e ? a : b, e ? b : a);
            }
        }
        QQuick3DGeometry* g = new package::ReusableGeometry;
        g->QObject::setParent(owner);
        QQmlEngine::setObjectOwnership(g, QQmlEngine::CppOwnership);
        using A = QQuick3DGeometry::Attribute;
        g->setPrimitiveType(QQuick3DGeometry::PrimitiveType::Triangles);
        g->setStride(6 * sizeof(float));
        g->addAttribute(A::PositionSemantic, 0, A::F32Type);
        g->addAttribute(A::NormalSemantic, 3 * sizeof(float), A::F32Type);
        g->addAttribute(A::IndexSemantic, 0, A::U32Type);
        g->setVertexData(vertices);
        g->setIndexData(indices);
        g->setBounds(low, high);
        return g;
    }

public:
    CableSweeps(QObject* parent, QVariantList& target, const QVariantList& previous)
        : owner(parent), out(target) {
        for (const auto& item : previous) {
            const auto m = item.toMap();
            if (auto* g = m.value("cableGeometry").value<QQuick3DGeometry*>())
                unused.insert(m.value("cablePath").toByteArray(), g);
        }
    }
    ~CableSweeps() {
        // Keep geometry alive through meshesChanged(). Never retain a cache of
        // every previous drag position, or mutate an in-flight render resource.
        for (auto* old : std::as_const(unused)) old->deleteLater();
    }
    void add(std::initializer_list<CableSpan> spans, float radius, const QString& color) {
        if (!spans.size()) return;
        // Exact control points, not wire colour or circuit identity: independent
        // traces may share a shape; their material and inspector state may not.
        QByteArray key;
        for (const auto& s : spans) {
            const float values[]{s.a.x(), s.a.y(), s.a.z(), s.c1.x(), s.c1.y(), s.c1.z(),
                                 s.c2.x(), s.c2.y(), s.c2.z(), s.b.x(), s.b.y(), s.b.z(),
                                 float(s.steps), radius};
            key.append(reinterpret_cast<const char*>(values), sizeof(values));
        }
        auto* g = live.value(key);
        if (!g) {
            g = unused.take(key);
            if (!g) g = build(spans, radius);
            if (!g) return;
            live.insert(key, g);
        }
        auto m = quatToMap(QQuaternion{});
        m["kind"] = "cable";
        m["px"] = 0.; m["py"] = 0.; m["pz"] = 0.;
        m["color"] = color; m["metal"] = 0.; m["rough"] = .375;
        m["rad"] = radius; m["cableSides"] = sides;
        m["cableStart"] = QVariant::fromValue(spans.begin()->a);
        m["cableEnd"] = QVariant::fromValue((spans.end() - 1)->b);
        m["cablePath"] = key;
        m["cableGeometry"] = QVariant::fromValue(g);
        out.append(m);
    }
};

// Stations in mm on one axis. Even a tilted probe keeps its strain relief,
// coloured collar and steel contacts concentric.
struct Shaft {
    QObject* owner;
    QVariantList& meshes;
    QVector3D origin, axis;
    QVector3D at(float mm) const { return origin + axis * (mm * .001f); }
    void section(float a, float b, float radius, const QString& tint,
                 double metal = 0, double roughness = .43,
                 package::Shape shape = package::Shape::Rim) const {
        auto part = makeSegment("cyl", at(a), at(b), radius * .001, tint, metal, roughness);
        part["packageGeometry"] = QVariant::fromValue(package::geometry(owner, shape));
        meshes.append(part);
    }
};

// Dupont pin and shell share the same aperture centre. Keep the 0.5 mm
// square blade mostly inside the socket, not hanging below a floating boot.
// A single shared mould serves every plug; two models per seated contact.
QVector3D appendJumperPlug(const Shaft& port, const std::string& endpoint, const QVector3D& x) {
    const auto anchor = QString::fromStdString(endpoint);
    const float seat = anchor.startsWith("ARD:") ? .16f : -.015f; // mm, raised header lip
    auto pin = makeBox(port.at(-1.4f), x, port.axis, .0005, .0036, .0005, "#BCB8B0", .88, .26);
    pin["jumperPin"] = anchor;
    port.meshes.append(pin);
    auto shell = makeBox(port.at(seat+3.4f), x, port.axis, .00226, .0068, .00226, "#222429", 0., .44);
    shell["packageGeometry"] = QVariant::fromValue(package::geometry(port.owner, package::Shape::BeveledBox));
    shell["jumperShell"] = anchor;
    port.meshes.append(shell);
    return port.at(seat+6.74f);  // overlap the jacket by 60 µm, even at macro zoom
}

void appendBncShell(const Shaft& plug, const QString& collar) {
    plug.section(-1, 6, 7.48f, "#AAA8A3", .88, .24);
    plug.section(.6f, 1.6f, 7.74f, "#C5C1BB", .94, .21);
    plug.section(2, 5, 7.78f, "#8F8E8F", .76, .31);
    plug.section(5.7f, 13, 7.2f, "#252629", .02, .36);
    plug.section(7, 8, 7.46f, "#303136");
    plug.section(9.6f, 10.6f, 7.46f, "#303136");
    plug.section(12, 15.4f, 7.55f, collar, 0., .34);
    plug.section(15.1f, 26, 4.46f, "#1C1D20", 0., .44, package::Shape::CableBoot);
}

void appendProbeGrip(const Shaft& probe, const QString& collar, const std::string& mode = "off") {
    // TEC IMG_0090 / 0091: tapered black hook jacket, hard finger stop,
    // narrow neck with a ground collar and a softer cable gland.
    const QString rubber = "#1D1E21", grip = "#2D2E30";
    probe.section(-.6f, 27.4f, 3.24f, grip, 0., .31, package::Shape::ProbeNose);
    probe.section(1.7f, 2.45f, 1.57f, rubber);
    probe.section(26.6f, 29.7f, 6.8f, rubber, 0., .30, package::Shape::ProbeGuard);
    probe.section(29.6f, 37.5f, 2.67f, "#202124", .03, .27);
    probe.section(33.8f, 36, 3.06f, "#393A3D", .14, .33);
    probe.section(37, 40.7f, 4.89f, rubber, 0., .32);
    probe.section(40, 64, 4.3f, grip, 0., .36);
    // The rocker follows the physical selector, not the channel's screen
    // multiplier. There is no attenuation selector on the direct BNC lead.
    if (mode != "bnc") {
        const auto side = QVector3D::crossProduct(probe.axis, QVector3D(0,1,0)).normalized();
        const auto up = QVector3D::crossProduct(side, probe.axis);
        const float position = mode == "10x" ? 53.4f : mode == "1x" ? 48.6f : 51.f;
        auto recess = makeBox(probe.at(51) + up*.00416f, side, probe.axis,
                              .00265, .0132, .00044, "#121315", 0., .43);
        auto slide = makeBox(probe.at(position) + up*.00455f, side, probe.axis,
                             .00195, .0062, .00064, "#C46527", .02, .33);
        const auto mould = QVariant::fromValue(package::geometry(probe.owner, package::Shape::BeveledBox));
        recess["packageGeometry"] = mould;
        slide["packageGeometry"] = mould;
        probe.meshes.append(recess);
        probe.meshes.append(slide);
    }
    probe.section(61.6f, 65, 4.62f, collar, 0., .35);
    probe.section(64.8f, 79, 3.41f, rubber, 0., .48, package::Shape::CableBoot);
}

struct ScopeSeat {
    bool seated=false;
    QVector3D point, up, outward, normal, farJaw;
    QVector3D socketAxis;
    QString terminal;
};

QVector3D scopeClipAxis(const QVector3D& up, bool right) {
    return (up*.45f+QVector3D(right ? .30f : -.39f,0,.74f)).normalized();
}

void appendScopeHandle(QObject* owner, QVariantList& out, CableSweeps& cables,
                       const ScopeSeat& tip, const QVector3D& plug, const QVector3D& bncAxis,
                       bool ch2, const QString& collar, const ScopeSeat& ground, const std::string& mode) {
    const QString rubber = "#1D1E21", grip = "#2D2E30";
    // An open tip is a parked probe, not a hidden cable or an invented centre hole.
    Shaft probe{owner,out,{-.47f,.00684f,ch2 ? .195f : .171f},QVector3D(.93f,0,-.35f).normalized()};
    if (!tip.seated) {
        probe.section(-4.5f,.7f,.51f,"#C7C6C5",.85,.26);
    } else if (!tip.terminal.isEmpty()) {
        probe.axis=(tip.normal*.95f+tip.outward*.52f+tip.up*.45f).normalized();
        const float incidence=QVector3D::dotProduct(probe.axis,tip.normal);
        if (incidence<.45f) probe.axis=(probe.axis+tip.normal*(.55f-incidence)).normalized();
        probe.origin=tip.point+probe.axis*.0045f;
        const auto key=QStringLiteral("gdsContactTip");
        auto* needle=owner->findChild<QQuick3DGeometry*>(key,Qt::FindDirectChildrenOnly);
        if (!needle) {
            package::detail::Surface profile;
            profile.turn({{0,0},{.018f,.075f},{.47f,.89f},{.54f,1},{1,1},{1,0}});
            needle=package::upload(owner,key,profile);
        }
        auto contact=makeSegment("cyl",tip.point,probe.origin,.00041,"#CFCDD0",.91,.19);
        contact["packageGeometry"]=QVariant::fromValue(needle);
        contact["gdsContact"]=tip.terminal;
        contact["gdsRole"]="tip";
        out.append(contact);
    } else {
        probe.origin=tip.point+tip.up*.0025f;
        probe.axis=(tip.up*.54f+(ch2 ? QVector3D(-.48f,0,-.24f) : QVector3D(-.72f,0,.26f))).normalized();
        if (!tip.socketAxis.isNull()) probe.axis=tip.socketAxis;
        auto pin=makeSegment("cyl",tip.point-tip.up*.002f,probe.origin,.00031,"#CFCDD0",.84,.23);
        pin["gdsRole"]="inserted";
        out.append(pin);
    }
    appendProbeGrip(probe, collar, mode);
    cables.add({{plug, plug + bncAxis * .081f, probe.at(131), probe.at(79), 32}}, .0018f, rubber);
    if (!ground.seated) return;
    const bool direct=!ground.terminal.isEmpty();
    auto axis=scopeClipAxis(ground.up,ch2);
    if (!direct && !ground.socketAxis.isNull()) axis=ground.socketAxis;
    auto jawNormal=ground.up;
    auto centre=ground.point+ground.up*.004f;
    if (direct) {
        centre=(ground.point+ground.farJaw)*.5f;
        jawNormal=(ground.point-ground.farJaw).normalized();
        // Clamp across the lead, not along it. Keep the grip above the board.
        const auto across=[&](QVector3D v){return v-jawNormal*QVector3D::dotProduct(v,jawNormal);};
        axis=across(ground.up*.80f+ground.outward*.25f+QVector3D(0,0,.78f));
        if (axis.lengthSquared()<1.e-5f) axis=across(QVector3D(1,0,0));
        if (QVector3D::dotProduct(axis,ground.up)<0) axis=-axis;
        axis.normalize();
        // A broad post clip pointed back along an axial wire can notch the
        // package. Turn the narrow jaws across the lead, preserving the exact
        // two contact points and the rise needed to miss the next jumper.
        auto rise=QVector3D::crossProduct(jawNormal,ground.outward).normalized();
        if (QVector3D::dotProduct(rise,ground.up)<0) rise=-rise;
        if (std::abs(QVector3D::dotProduct(jawNormal,ground.outward))<.16f &&
            QVector3D::dotProduct(rise,ground.up)>.18f)
            axis=(rise-across(ground.outward).normalized()*.26f).normalized();
    }
    const Shaft clip{owner,out,centre,axis};
    if (!direct) {
        // The board connection needs a metal post. A real lead already supplies it.
        auto post=makeSegment("cyl",ground.point-ground.up*.002f,centre,.00032,"#D6CFBE",.82,.21);
        post["gdsRole"]="post";
        out.append(post);
    }
    const auto side=QVector3D::crossProduct(clip.axis,jawNormal).normalized();
    const auto up=QVector3D::crossProduct(side,clip.axis);
    for (float sign : {-1.f, 1.f}) {
        const auto end=clip.at(6.4f)+up*(sign*.00153f);
        auto jaw=clip.at(-.28f)+up*(sign*.00023f);
        if (direct) {
            const auto metal=sign>0 ? ground.point : ground.farJaw;
            auto pad=makeSegment("cyl",metal,metal+up*(sign*.00033f),.00027,"#D6CFBE",.88,.21);
            pad["gdsContact"]=ground.terminal;
            pad["gdsRole"]=sign>0 ? "nearJaw" : "farJaw";
            out.append(pad);
            jaw=metal+up*(sign*.00046f);
        }
        const double width=direct?.001:.00248;
        auto leaf=makeBox((end+jaw)*.5f, side, end-jaw, width, (end-jaw).length(),
                          .00046, "#CEBDA5", .87, .255);
        if (direct) leaf["gdsRole"]="blade";
        out.append(leaf);
        for (float k : {1.2f, 2.2f, 3.2f}) {
            auto tooth=makeBox(clip.at(k)+up*(sign*((direct ? .00062f : .00014f) + k*.00014f)),
                               side, clip.axis, direct?.00088:.00236, .00035, .00044, "#AD987A", .78, .31);
            if (direct) tooth["gdsRole"]="tooth";
            out.append(tooth);
        }
    }
    clip.section(5.8f, 18.3f, 3.03f, rubber, 0., .47);
    clip.section(5.3f, 6.7f, 3.51f, grip);
    out.append(makeSegment("cyl", clip.at(8.6f)-side*.00319f, clip.at(8.6f)+side*.00319f,
                           .00081, "#A99C86", .78, .32));
    out.append(makeBox(clip.at(12.7f)+up*.00282f, side, clip.axis,
                       .0043, .009, .00131, "#292A2D", 0., .48));
    clip.section(18, 28, 2.34f, grip, 0., .52, package::Shape::CableBoot);
    cables.add({{probe.at(35), probe.at(35) + QVector3D(0, .016f, .045f),
                 clip.at(56), clip.at(28), 14}}, .00094f, rubber);
}

// Width/position follow the shoulders of Shape::Resistor. The solver's
// exact nominal is never replaced by the nearest preferred resistor value.
struct ResistorBand { float start, width; QString tint; };
QList<ResistorBand> resistorColorBands(double ohms, double tolerance) {
    static const char* const ink[] = {
        "#1C1919", "#633013", "#C3241E", "#EE771C", "#F1C51E",
        "#168047", "#2253AC", "#773C8F", "#81868E", "#F5F3EA"
    };
    if (ohms==0.) return {{.445f,.11f,ink[0]}};
    if (!(ohms>=.10 && ohms<1.e12)) return {};
    const auto tol = [=]() -> QString {
        if (tolerance==.05) return ink[8];
        if (tolerance==.1) return ink[7];
        if (tolerance==.25) return ink[6];
        if (tolerance==.5) return ink[5];
        if (tolerance==1.) return ink[1];
        if (tolerance==2.) return ink[2];
        if (tolerance==5.) return "#D4AF37";
        if (tolerance==10.) return "#B5BABD";
        return {}; // ideal simulation or unspecified: don't paint a false 5%
    }();
    int power=static_cast<int>(std::floor(std::log10(ohms)))-1;
    const double pair=ohms/std::pow(10.,power);
    const bool precision=power>-2 && ((tolerance>0. && tolerance<=2.) ||
                                      std::abs(pair-std::round(pair))>1.e-7 || power>9);
    if (precision) --power;
    const double value=ohms/std::pow(10.,power);
    const int significant=static_cast<int>(std::lround(value));
    if (power < -2 || power > 9 || std::abs(value-significant)>1.e-7 ||
        significant<(precision?100:10) || significant>(precision?999:99)) return {};
    const QString multiplier=power==-2?"#B5BABD":power==-1?"#D4AF37":ink[power];
    QList<ResistorBand> result;
    result.append({.12f,.084f, ink[significant/(precision?100:10)]});
    result.append({.332f,.076f, ink[(significant/(precision?10:1))%10]});
    if (precision) result.append({.458f,.076f, ink[significant%10]});
    result.append({precision?.59f:.52f,.076f,multiplier});
    if (!tol.isEmpty()) result.append({.802f,.084f,tol});
    return result;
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
    if (img.isNull()) return;
    m_hantekState.clear();
    m_hantekPixels.clear();
    const QImage::Format fmt = img.format();
    const bool opaqueBgra = !hasAlpha && (fmt == QImage::Format_ARGB32_Premultiplied ||
                                          fmt == QImage::Format_RGB32 ||
                                          fmt == QImage::Format_ARGB32);
    const QImage src = (opaqueBgra || fmt == QImage::Format_RGBA8888)
        ? img : img.convertToFormat(QImage::Format_RGBA8888);
    if (src.isNull()) return;
    const int w = src.width();
    const int h = src.height();
    const qsizetype rowBytes = static_cast<qsizetype>(w) * 4;

    // QQuick3DTextureData retains the upload. Compare its actual bytes, not a
    // sampled hash. RGBA rows can have padding; an odd-width BGRA image can
    // also put the next row on a four-byte (not eight-byte) boundary.
    const auto swizzle = [](quint32 px) {
        return 0xFF000000u | (px & 0x0000FF00u) |
               ((px & 0x00FF0000u) >> 16) | ((px & 0x000000FFu) << 16);
    };
    const auto unchanged = [&] {
        if (size()!=src.size() || format()!=QQuick3DTextureData::RGBA8 || hasTransparency()!=hasAlpha)
            return false;
        const QByteArray prior=textureData();
        if (prior.size()!=rowBytes*h) return false;
        for (int y=0; y<h; ++y) {
            const auto* input=src.constScanLine(h-1-y);
            const auto* old=prior.constData()+qsizetype(y)*rowBytes;
            if (!opaqueBgra) {
                if (std::memcmp(old,input,size_t(rowBytes))) return false;
                continue;
            }
            for (qsizetype offset=0; offset<rowBytes; offset+=4) {
                quint32 px=0;
                std::memcpy(&px,input+offset,4);
                const quint32 rgba=swizzle(px);
                if (std::memcmp(old+offset,&rgba,4)) return false;
            }
        }
        return true;
    };
    if (unchanged()) return;

    QByteArray flipped(rowBytes*h, Qt::Uninitialized);
    auto* dst=flipped.data();
    for (int y=0; y<h; ++y) {
        const auto* input=src.constScanLine(h-1-y);
        auto* row=dst+qsizetype(y)*rowBytes;
        if (!opaqueBgra) {
            std::memcpy(row,input,size_t(rowBytes));
            continue;
        }
        for (qsizetype offset=0; offset<rowBytes; offset+=4) {
            quint32 px=0;
            std::memcpy(&px,input+offset,4);
            const quint32 rgba=swizzle(px);
            std::memcpy(row+offset,&rgba,4);
        }
    }
    setSize(src.size());
    setFormat(QQuick3DTextureData::RGBA8);
    setHasTransparency(hasAlpha);
    setTextureData(flipped);
}

void LabScreenTextureData::updateHantek(const lab::LabBenchState& st,
                                        const lab::LabBenchOutput& out,
                                        const LabBridge& panel) {
    // Match the painter's inputs, not just peaks or one sample in every N.
    // The LCD interpolates 241 points, so a single unobserved element can
    // change a visible edge. The serialized key is compared byte-for-byte.
    const auto selected=panel.hanSelectedParam();
    QByteArray key;
    bool reusable=false;
    {
        QDataStream stream(&key, QIODevice::WriteOnly);
        stream << st.genPower;
        if (st.genPower) {
            const bool second=panel.hanChannel()==2;
            const auto& ch=second ? st.gen2 : st.gen;
            stream << second << ch.on << ch.load50 << QByteArray::fromStdString(ch.wave)
                   << ch.freq << ch.vpp << ch.offset << ch.phaseDeg << ch.duty
                   << QByteArray::fromStdString(ch.modMode) << QByteArray::fromStdString(ch.modShape)
                   << ch.modFreqHz << ch.modDepthPct << ch.fmDevHz << ch.pmDevDeg
                   << ch.fskHopFreqHz << ch.fskHop2FreqHz << ch.fskHop3FreqHz
                   << ch.askAmpVpp << ch.oskTimeS << ch.pwmDevDuty
                   << ch.rampSymmetry << ch.leadEdgeS << ch.trailEdgeS
                   << ch.sweepOn << ch.sweepLog << ch.sweepStartHz << ch.sweepStopHz
                   << ch.sweepTimeS << ch.sweepRetTimeS << ch.sweepHoldTimeS << ch.sweepMarkHz
                   << ch.burstOn << ch.burstCycles << ch.burstPeriodS << ch.burstPhaseDeg
                   << QByteArray::fromStdString(ch.burstMode) << ch.gatePolarityPos
                   << QByteArray::fromStdString(ch.trigSource) << ch.manualTrigSeq
                   << QByteArray::fromStdString(ch.arbPreset) << ch.harmonicOrder
                   << QByteArray::fromStdString(ch.harmonicType) << ch.harmonicAmpRatio << ch.harmonicPhaseDeg
                   << ch.syncOut << st.genCounterOn << out.genCounterValid << out.genCounterHz
                   << out.genCounterDutyPct << st.genClockExt << st.genStartupLast << st.genBrightness
                   << panel.hanStoreSlot() << panel.hanTrigFlash()
                   << selected << panel.hanEntry() << panel.hanMenu() << panel.hanPeriod()
                   << panel.hanDigit() << panel.hanHelp() << panel.hanSoftkeys();
            if (ch.on) {
                const auto& prev=second ? out.genPreview2 : out.genPreview;
                if (prev.size()>=2)
                    stream << QByteArray::fromRawData(reinterpret_cast<const char*>(prev.data()),
                                                       qsizetype(prev.size()*sizeof(prev[0])));
            }
        }
        reusable=stream.status()==QDataStream::Ok;
    }
    if (reusable && m_hantekState==key && size()==m_hantekExtent &&
        format()==QQuick3DTextureData::RGBA8 && !hasTransparency() &&
        textureData()==m_hantekPixels) return;
    const auto rendered=paintHantekScreen(st,out,selected,&panel);
    if (rendered.isNull()) return;
    updateFromImage(rendered);
    if (reusable) {
        m_hantekState=std::move(key);
        m_hantekPixels=textureData();
        m_hantekExtent=rendered.size();
    }
}

void LabBridge::refreshHantekScreen() {
    if (m_hantekTex) m_hantekTex->updateHantek(m_state,m_output,*this);
}

LabBridge::LabBridge(QObject* parent) : QObject(parent) {
    m_avrSliceTimer.setSingleShot(true);
    connect(&m_avrSliceTimer, &QTimer::timeout, this, [this] { advanceAvrSlice(false); });
    m_scopeTex = new LabScreenTextureData();
    m_dmmTex = new LabScreenTextureData();
    m_hantekTex = new LabScreenTextureData();
    m_psuTex = new LabScreenTextureData();
    m_vnaTex = new LabScreenTextureData();
    m_vnaTex->updateFromImage(currentVnaImage());
    m_saTex = new LabScreenTextureData();
    m_saTex->updateFromImage(currentSaImage());

    m_fwBus = new FirmwareBusManager(this);
    m_fwBus->bindTexture(QStringLiteral("gds1202b"), m_scopeTex);
    m_fwBus->bindTexture(QStringLiteral("nanovna_h4"), m_vnaTex);
    m_fwBus->bindTexture(QStringLiteral("tinysa_ultra"), m_saTex);
    m_fwBus->bindTexture(QStringLiteral("hdg3000b"), m_hantekTex);
    connect(m_fwBus, &FirmwareBusManager::profileFrameUpdated, this, [this](const QString& pid, const QImage&) {
        if (pid == QLatin1String("tinysa_ultra")) {
            ++m_saTick;
            emit saFirmwareChanged();
        }
    });
    connect(m_fwBus, &FirmwareBusManager::profileStatusChanged, this, [this](const QString& pid) {
        if (pid == QLatin1String("tinysa_ultra")) {
            if (m_saTex && !saFirmwareLive()) m_saTex->updateFromImage(currentSaImage());
            ++m_saTick;
            emit saFirmwareChanged();
        }
    });

    m_firmware = new FirmwareBridgeClient(this);
    if (const auto gdsProf = lab::firmware::findInstrumentProfile(QStringLiteral("gds1202b"))) {
        m_firmware->setProfile(*gdsProf);
    }
    m_vnaFirmware = new InstrumentFirmwareClient(this);
    if (const auto vnaProf = lab::firmware::findInstrumentProfile(QStringLiteral("nanovna_h4"))) {
        m_vnaFirmware->setProfile(*vnaProf);
    }
    connect(m_vnaFirmware, &InstrumentFirmwareClient::frameUpdated, this, [this](const QImage& frame) {
        if (m_vnaTex && !frame.isNull()) {
            m_vnaTex->updateFromImage(frame);
        }
        ++m_vnaTick;
        emit vnaFirmwareChanged();
    });
    connect(m_vnaFirmware, &InstrumentFirmwareClient::frameCleared, this, [this]() {
        if (m_vnaTex) {
            m_vnaTex->updateFromImage(currentVnaImage());
        }
        ++m_vnaTick;
        emit vnaFirmwareChanged();
    });
    connect(m_vnaFirmware, &InstrumentFirmwareClient::vmBecameReady, this, [this]() {
        if (!m_vnaDut.isEmpty()) {
            m_vnaFirmware->sendDut(m_vnaDut);
        }
        m_notice = QStringLiteral("NanoVNA-H4 Firmware (v1.2.46) conectado en 127.0.0.1:%1").arg(m_vnaFirmware->port());
        emit vnaFirmwareChanged();
        emit stateChanged();
    });
    connect(m_vnaFirmware, &InstrumentFirmwareClient::statusChanged, this, [this]() {
        emit vnaFirmwareChanged();
    });
    connect(m_firmware, &FirmwareBridgeClient::frameUpdated, this, [this](const QImage& frame) {
        if (m_scopeTex && !frame.isNull()) {
            m_scopeTex->updateFromImage(frame);
        }
        ++m_tick;
    });
    connect(m_firmware, &FirmwareBridgeClient::frameCleared, this, [this]() {
        if (m_scopeTex) {
            m_scopeTex->updateFromImage(paintScopeScreen(m_state, displayScopeOutput(), this));
        }
        m_lastFwScreenCh1.clear();
        m_lastFwScreenCh2.clear();
        m_lastFwFreqCh1 = -1.0;
        m_lastFwFreqCh2 = -1.0;
        m_lastFwVdiv1 = -1.0;
        m_lastFwVdiv2 = -1.0;
        m_lastFwSdiv = -1.0;
        m_lastFwCh2On = false;
        ++m_tick;
        emit firmwareChanged();
    });
    connect(m_firmware, &FirmwareBridgeClient::vmBecameReady, this, [this]() {
        m_lastFwScreenCh1.clear();
        m_lastFwScreenCh2.clear();
        m_lastFwFreqCh1 = -1.0;
        m_lastFwFreqCh2 = -1.0;
        m_lastFwVdiv1 = -1.0;
        m_lastFwVdiv2 = -1.0;
        m_lastFwSdiv = -1.0;
        m_lastFwCh2On = false;
        syncScopeToFirmware(true);
        m_notice = QStringLiteral("GDS-1202B Firmware VM (externo) conectado en 127.0.0.1:%1").arg(m_firmware->port());
        emit firmwareChanged();
        emit stateChanged();
    });
    connect(m_firmware, &FirmwareBridgeClient::statusChanged, this, [this]() {
        emit firmwareChanged();
    });
    // UI-only blink: no advanceBench, no triggers or thermal steps.
    connect(&m_psuBlink,&QTimer::timeout,this,[this] {
        if (!psuSettingUp()) return;
        m_psuBlinkOn = !m_psuBlinkOn;
        m_psuTex->updateFromImage(paintPsuScreen(m_state,m_output,this));
    });
    m_zoomPlayTimer.setInterval(220);
    connect(&m_zoomPlayTimer, &QTimer::timeout, this, [this] {
        auto& tb = m_gdsModel.settings().timebase;
        if (!m_gdsPower || !tb.playingZoom || tb.mode != "WINDOW") {
            m_zoomPlayTimer.stop();
            return;
        }
        const double halfSpan = std::max(1e-7, m_state.scope.sdiv * 4.5);
        const double step = std::max(1e-8, m_state.scope.sdiv * (tb.fineScale ? 0.12 : 0.45));
        tb.windowPosition += step;
        if (tb.windowPosition > halfSpan) tb.windowPosition = -halfSpan;
        if (m_scopeTex) m_scopeTex->updateFromImage(currentScopeImage());
        ++m_tick;
        emit stateChanged();
    });
    m_state = lab::makePresetBench(0);
    m_hdgScpi = std::make_unique<lab::hdg3000b::HdgScpi>(m_state);
    m_gdmScpi = std::make_unique<lab::gdm8341::GdmScpi>(m_state);
    m_savedProbeR = m_state.dmm.probeR;
    m_savedProbeB = m_state.dmm.probeB;

    // Cargar atlas estructural derivado de los 15 menús GDS-1202B (cero binarios/bitmaps del fabricante)
    const QString exeDir = QCoreApplication::applicationDirPath();
    const QStringList atlasCandidates = {
        QDir(exeDir).filePath("data/gds1202b/menu_atlas.json"),
        QDir(exeDir).filePath("../data/gds1202b/menu_atlas.json"),
        QDir::current().filePath("data/gds1202b/menu_atlas.json"),
    };
    for (const QString& cand : atlasCandidates) {
        QFile af(cand);
        if (af.exists() && af.open(QIODevice::ReadOnly)) {
            const QByteArray raw = af.readAll();
            std::string err;
            if (m_gdsModel.loadAtlasFromJson(std::string_view(raw.constData(), static_cast<size_t>(raw.size())), &err)) {
                break;
            }
        }
    }
    m_gdsModel.setTraceProvider([this]() -> gds1202b::ScpiTraceView {
        gds1202b::ScpiTraceView view;
        const auto& disp = displayScopeOutput();
        if (m_gdsProbeCompConnected) {
            constexpr int N = 1000;
            const double freq = std::max(1000.0, m_gdsModel.settings().utility.probeCompFreqHz);
            const double span = std::max(1e-7, m_state.scope.sdiv * 10.0);
            const double sr = N / span;
            const double duty = std::clamp(m_gdsModel.settings().utility.probeCompDutyPct / 100.0, 0.05, 0.95);
            m_probeCompBuf.resize(N);
            for (int i = 0; i < N; ++i) {
                const double t = static_cast<double>(i) / sr;
                m_probeCompBuf[static_cast<size_t>(i)] = (std::fmod(t * freq, 1.0) < duty) ? 2.0 : 0.0;
            }
            view.ch1 = m_probeCompBuf;
            view.dt1 = 1.0 / sr;
        } else if (disp.ch1Connected && m_state.scope.ch1On && !disp.ch1Acq.samples.empty()) {
            view.ch1 = disp.ch1Acq.samples;
            view.dt1 = (disp.ch1Acq.sampleRateHz > 0.0) ? (1.0 / disp.ch1Acq.sampleRateHz) : (m_state.scope.sdiv * 10.0 / std::max<size_t>(1, disp.ch1Acq.samples.size()));
        }
        if (disp.ch2Connected && m_state.scope.ch2On && !disp.ch2Acq.samples.empty()) {
            view.ch2 = disp.ch2Acq.samples;
            view.dt2 = (disp.ch2Acq.sampleRateHz > 0.0) ? (1.0 / disp.ch2Acq.sampleRateHz) : (m_state.scope.sdiv * 10.0 / std::max<size_t>(1, disp.ch2Acq.samples.size()));
        }
        // Within a compound SCPI write+query, recompute has not run yet.
        // Never relabel the previous operation or operands as a new trace.
        const auto& math=m_gdsModel.settings().math;
        const auto& scope=m_state.scope;
        const bool syncedMath=math.display && math.type=="DUAL" && scope.mathMode!=0 &&
            math.dualOperator==(scope.mathMode==1 ? "MINUS" : scope.mathMode==2 ? "PLUS" : "MUL") &&
            math.dualSource1==(scope.mathA==1 ? "CH1" : "CH2") &&
            math.dualSource2==(scope.mathB==1 ? "CH1" : "CH2");
        if (syncedMath && disp.ok && disp.tr.ok && !disp.mathSamples.empty()) {
            view.math = disp.mathSamples;
            view.dtMath = (view.dt1 > 0.0) ? view.dt1 : ((view.dt2 > 0.0) ? view.dt2 : 1e-6);
        }
        // F Counter uses the live input, not displayScopeOutput() (which
        // intentionally remains frozen in STOP). A pending compound SCPI
        // source/level change must never expose the old channel's count.
        const auto& trig=m_gdsModel.settings().trigger;
        const auto& sc=m_state.scope;
        const bool second=trig.source=="CH2";
        const bool synced=sc.trigSource==(second ? 2 : 1) && sc.trigLevel==trig.levelHighV &&
                          sc.trigSlope==(trig.edgeSlope=="FALL" ? 1 : 0);
        if (!m_gdsPower || !synced) view.triggerCounter=gds1202b::TriggerCounterReading{};
        else if (!second && m_gdsProbeCompConnected) {
            // The calibrator replaces the CH1 tip. Only count observed
            // crossings, never reuse the bench input or its old frequency.
            if (m_gdsModel.settings().utility.probeCompFreqHz*view.dt1>=.5)
                view.triggerCounter=gds1202b::TriggerCounterReading{gds1202b::TriggerCounterStatus::Aliased};
        } else {
            view.triggerCounter=m_output.triggerCounter;
        }
        return view;
    });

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
    if (m_scopeTex) m_scopeTex->updateFromImage(currentScopeImage());
    ++m_tick;
    emit stateChanged();
}

QImage LabBridge::currentScopeImage() const {
    if (m_firmware && m_firmware->hasLiveFrame()) {
        return m_firmware->latestFrame();
    }
    return paintScopeScreen(m_state, displayScopeOutput(), this);
}

bool LabBridge::startFirmwareVm(int preferredPort) {
    if (!m_firmware) return false;
    const quint16 p = static_cast<quint16>(std::clamp(preferredPort, 1, 65535));
    const bool ok = m_firmware->startLocalVm(p);
    m_notice = ok
        ? QStringLiteral("Iniciando firmware real GDS-1202B en QEMU nativo Windows (127.0.0.1:%1)…").arg(p)
        : (QStringLiteral("Error al iniciar VM GDS-1202B: ") + m_firmware->lastError());
    emit firmwareChanged();
    emit stateChanged();
    return ok;
}

bool LabBridge::connectFirmwareBridge(const QString& host, int port) {
    if (!m_firmware) return false;
    const quint16 p = static_cast<quint16>(std::clamp(port, 1, 65535));
    const bool ok = m_firmware->connectToBridge(host, p);
    m_notice = ok
        ? QStringLiteral("Conectando al puente GDS-1202B Firmware VM en %1:%2…").arg(host).arg(p)
        : (QStringLiteral("Error puente GDS-1202B: ") + m_firmware->lastError());
    emit firmwareChanged();
    emit stateChanged();
    return ok;
}

void LabBridge::stopFirmwareVm(bool stopRemoteDaemon) {
    if (!m_firmware) return;
    m_firmware->disconnectAndStop(stopRemoteDaemon);
    if (m_scopeTex) m_scopeTex->updateFromImage(paintScopeScreen(m_state, displayScopeOutput(), this));
    m_notice = QStringLiteral("Firmware VM GDS-1202B detenido · renderizado nativo C++ restaurado");
    ++m_tick;
    emit firmwareChanged();
    emit stateChanged();
}

bool LabBridge::sendFirmwareButton(const QString& controlName) {
    return m_firmware && m_firmware->sendButton(controlName);
}

bool LabBridge::sendFirmwareKnob(const QString& controlName, int deltaSteps) {
    return m_firmware && m_firmware->sendKnob(controlName, deltaSteps);
}

bool LabBridge::sendFirmwareKnobPush(const QString& controlName) {
    return m_firmware && m_firmware->sendKnobPush(controlName);
}

QImage LabBridge::currentVnaImage() const {
    if (m_vnaFirmware && m_vnaFirmware->hasLiveFrame()) {
        return m_vnaFirmware->latestFrame();
    }
    QImage img(480, 320, QImage::Format_RGB888);
    img.fill(QColor(14, 18, 26));
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(QPen(QColor(45, 78, 108), 1.5));
    const QPointF c(240.0, 168.0);
    p.drawEllipse(c, 112.0, 112.0);
    p.drawEllipse(QPointF(240.0 + 56.0, 168.0), 56.0, 56.0);
    p.drawLine(QPointF(128.0, 168.0), QPointF(352.0, 168.0));
    p.setPen(QColor(220, 236, 250));
    p.setFont(QFont(QStringLiteral("Consolas"), 12, QFont::Bold));
    p.drawText(QRect(16, 12, 448, 24), Qt::AlignLeft | Qt::AlignVCenter,
               QStringLiteral("NanoVNA-H4 · Firmware Real (v1.2.46)"));
    p.setPen(QColor(140, 185, 220));
    p.setFont(QFont(QStringLiteral("Consolas"), 10));
    p.drawText(QRect(16, 286, 448, 22), Qt::AlignCenter,
               QStringLiteral("Inicie FW Real NanoVNA para renderizar la carta de Smith en vivo"));
    return img;
}

bool LabBridge::startVnaFirmwareVm(int preferredPort) {
    if (!m_vnaFirmware) return false;
    const quint16 p = static_cast<quint16>(std::clamp(preferredPort, 1, 65535));
    const bool ok = m_vnaFirmware->startLocalVm(p);
    m_notice = ok
        ? QStringLiteral("Iniciando firmware real NanoVNA-H4 v1.2.46 en QEMU Cortex-M4F (127.0.0.1:%1)…").arg(p)
        : (QStringLiteral("Error al iniciar VM NanoVNA-H4: ") + m_vnaFirmware->lastError());
    emit vnaFirmwareChanged();
    emit stateChanged();
    return ok;
}

bool LabBridge::connectVnaFirmwareBridge(const QString& host, int port) {
    if (!m_vnaFirmware) return false;
    const quint16 p = static_cast<quint16>(std::clamp(port, 1, 65535));
    const bool ok = m_vnaFirmware->connectToBridge(host, p);
    m_notice = ok
        ? QStringLiteral("Conectando al puente NanoVNA-H4 en %1:%2…").arg(host).arg(p)
        : (QStringLiteral("Error puente NanoVNA-H4: ") + m_vnaFirmware->lastError());
    emit vnaFirmwareChanged();
    emit stateChanged();
    return ok;
}

void LabBridge::stopVnaFirmwareVm(bool stopRemoteDaemon) {
    if (!m_vnaFirmware) return;
    m_vnaFirmware->disconnectAndStop(stopRemoteDaemon);
    if (m_vnaTex) m_vnaTex->updateFromImage(currentVnaImage());
    m_notice = QStringLiteral("Firmware VM NanoVNA-H4 detenido");
    ++m_vnaTick;
    emit vnaFirmwareChanged();
    emit stateChanged();
}

bool LabBridge::sendVnaDut(const QString& spec) {
    const QString clean = spec.trimmed();
    if (clean.isEmpty()) return false;
    m_vnaDut = clean;
    const bool ok = m_vnaFirmware && m_vnaFirmware->sendDut(clean);
    m_notice = ok
        ? QStringLiteral("NanoVNA-H4 DUT aplicado: %1").arg(clean)
        : QStringLiteral("NanoVNA-H4 DUT guardado (%1); inicie FW Real para inyectar").arg(clean);
    emit vnaFirmwareChanged();
    emit stateChanged();
    return ok;
}

bool LabBridge::sendVnaPress(const QString& controlName) {
    QString key = controlName.trimmed().toUpper();
    if (key.startsWith(QLatin1String("VNA_BTN_"))) key = key.mid(8);
    if (key != QLatin1String("LEFT") && key != QLatin1String("RIGHT") && key != QLatin1String("PUSH")) {
        return false;
    }
    const bool ok = m_vnaFirmware && m_vnaFirmware->sendButton(key);
    if (ok) {
        m_notice = QStringLiteral("NanoVNA-H4 botón %1").arg(key);
        emit stateChanged();
    }
    return ok;
}

QVariantMap LabBridge::executeVnaShell(const QString& command, int timeoutMs) {
    QVariantMap out;
    out[QStringLiteral("command")] = command.trimmed();
    if (!m_vnaFirmware || !m_vnaFirmware->isConnected()) {
        out[QStringLiteral("ok")] = false;
        out[QStringLiteral("error")] = QStringLiteral("NanoVNA-H4 Firmware VM no conectada");
        return out;
    }
    QString reply, err;
    const bool ok = m_vnaFirmware->sendShellSync(command, &reply, &err, std::clamp(timeoutMs, 1000, 30000));
    out[QStringLiteral("ok")] = ok;
    out[QStringLiteral("reply")] = reply;
    if (!err.isEmpty()) out[QStringLiteral("error")] = err;
    return out;
}

QVariantMap LabBridge::vnaFirmwareStatusMap() const {
    QVariantMap m = m_vnaFirmware ? m_vnaFirmware->statusJson().toVariantMap() : QVariantMap{};
    m[QStringLiteral("dut")] = m_vnaDut;
    m[QStringLiteral("tick")] = m_vnaTick;
    return m;
}

QString LabBridge::bindVnaDutFromBench() {
    // Derive a physical RF load specification directly from active breadboard passive components.
    double rOhm = 0.0;
    double cFarad = 0.0;
    double lHenry = 0.0;
    int rCount = 0, cCount = 0, lCount = 0;
    for (const auto& c : m_state.comps) {
        if (!c.failure.empty() || !c.lifted.empty() || c.pinADisconnected || c.pinBDisconnected) continue;
        const double val = (c.actual > 0.0) ? c.actual : c.nominal;
        if (c.kind == "R" && val > 0.0) { rOhm += val; ++rCount; }
        else if ((c.kind == "C" || c.kind == "CP") && val > 0.0) { cFarad += val; ++cCount; }
        else if (c.kind == "L" && val > 0.0) { lHenry += val; ++lCount; }
    }
    QString spec = QStringLiteral("open");
    if (rCount > 0 && cCount > 0) {
        const double rClamped = std::clamp(rOhm, 1.0, 10000.0);
        const double cPf = std::clamp(cFarad * 1e12, 1.0, 100000.0);
        spec = QStringLiteral("rc_series %1 %2").arg(rClamped, 0, 'f', 2).arg(cPf, 0, 'f', 2);
    } else if (rCount > 0 && lCount > 0) {
        const double rClamped = std::clamp(rOhm, 1.0, 10000.0);
        const double lNh = std::clamp(lHenry * 1e9, 1.0, 1000000.0);
        spec = QStringLiteral("rl_series %1 %2").arg(rClamped, 0, 'f', 2).arg(lNh, 0, 'f', 2);
    } else if (rCount > 0) {
        if (rOhm < 0.5) spec = QStringLiteral("short");
        else if (std::abs(rOhm - 50.0) < 0.5) spec = QStringLiteral("load50");
        else spec = QStringLiteral("res %1").arg(std::clamp(rOhm, 0.5, 100000.0), 0, 'f', 2);
    }
    sendVnaDut(spec);
    return spec;
}

QVariantMap LabBridge::calculateVnaPassive50(const QString& port1, const QString& port2,
                                           const QString& common, double startHz, double stopHz) const {
    const auto result = lab::solveBenchVnaPassive50(m_state, port1.toStdString(), port2.toStdString(),
                                                     common.toStdString(), startHz, stopHz);
    const QByteArray model(lab::BenchVnaSweep::model);
    const auto modelHash = QCryptographicHash::hash(model, QCryptographicHash::Sha256).toHex();
    QVariantList points;
    points.reserve(static_cast<qsizetype>(result.points.size()));
    for (const auto& p : result.points) {
        points.append(QVariantMap{{"f_hz", p.freqHz}, {"s11_re", p.s11.real()}, {"s11_im", p.s11.imag()},
                                  {"s21_re", p.s21.real()}, {"s21_im", p.s21.imag()}});
    }
    return {
        {"ok", result.ok}, {"model", QString::fromLatin1(model)}, {"model_id_sha256", QString::fromLatin1(modelHash)},
        {"z0_ohm", 50.0}, {"source", result.ok ? QStringLiteral("mna_ac") : QString{}}, {"firmware_sent", false},
        {"ports", QVariantMap{{"port1", port1}, {"port2", port2}, {"common", common}}},
        {"points", points}, {"error", QString::fromStdString(result.error)}
    };
}

QVariantMap LabBridge::pushBenchVnaTableToFirmware(const QString& port1, const QString& port2,
                                                   const QString& common, double startHz, double stopHz) {
    QVariantMap calc = calculateVnaPassive50(port1, port2, common, startHz, stopHz);
    if (!calc.value("ok").toBool()) return calc;
    const QVariantList pts = calc.value("points").toList();
    QJsonArray arr;
    for (const auto& item : pts) {
        const auto m = item.toMap();
        arr.append(QJsonObject{
            {"freq_hz", m.value("f_hz").toDouble()},
            {"s11_re", m.value("s11_re").toDouble()},
            {"s11_im", m.value("s11_im").toDouble()},
            {"s21_re", m.value("s21_re").toDouble()},
            {"s21_im", m.value("s21_im").toDouble()},
        });
    }
    bool sent = false;
    if (m_vnaFirmware && m_vnaFirmware->isConnected()) {
        sent = m_vnaFirmware->sendStimulus(QJsonObject{{"kind", QStringLiteral("dut_table")}, {"points", arr}});
    }
    calc["firmware_sent"] = sent;
    if (sent) {
        m_vnaDut = QStringLiteral("dut_table(%1 pts)").arg(pts.size());
        emit vnaFirmwareChanged();
    }
    return calc;
}

bool LabBridge::saFirmwareConnected() const {
    const auto* cli = m_fwBus ? m_fwBus->clientFor(QStringLiteral("tinysa_ultra")) : nullptr;
    return cli && cli->isConnected();
}

bool LabBridge::saFirmwareLive() const {
    const auto* cli = m_fwBus ? m_fwBus->clientFor(QStringLiteral("tinysa_ultra")) : nullptr;
    return cli && cli->hasLiveFrame();
}

QString LabBridge::saFirmwareState() const {
    const auto* cli = m_fwBus ? m_fwBus->clientFor(QStringLiteral("tinysa_ultra")) : nullptr;
    return cli ? cli->stateText() : QStringLiteral("off");
}

QString LabBridge::saFirmwareBadge() const {
    const auto* cli = m_fwBus ? m_fwBus->clientFor(QStringLiteral("tinysa_ultra")) : nullptr;
    return cli ? cli->badgeText() : QStringLiteral("tinySA Ultra · inactivo");
}

QString LabBridge::saFirmwareError() const {
    const auto* cli = m_fwBus ? m_fwBus->clientFor(QStringLiteral("tinysa_ultra")) : nullptr;
    return cli ? cli->lastError() : QString();
}

int LabBridge::saFirmwareFrames() const {
    const auto* cli = m_fwBus ? m_fwBus->clientFor(QStringLiteral("tinysa_ultra")) : nullptr;
    return cli ? cli->framesReceived() : 0;
}

double LabBridge::saFirmwareFps() const {
    const auto* cli = m_fwBus ? m_fwBus->clientFor(QStringLiteral("tinysa_ultra")) : nullptr;
    return cli ? cli->fps() : 0.0;
}

QImage LabBridge::currentSaImage() const {
    if (const auto* cli = m_fwBus ? m_fwBus->clientFor(QStringLiteral("tinysa_ultra")) : nullptr) {
        if (cli->hasLiveFrame()) return cli->latestFrame();
    }
    QImage img(480, 320, QImage::Format_RGB888);
    img.fill(QColor(14, 18, 26));
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(QColor(240, 244, 248));
    QFont f(QStringLiteral("Segoe UI"), 15, QFont::DemiBold);
    p.setFont(f);
    p.drawText(QRect(20, 92, 440, 36), Qt::AlignCenter, QStringLiteral("tinySA Ultra · Analizador de Espectro"));
    p.setFont(QFont(QStringLiteral("Segoe UI"), 10));
    p.setPen(QColor(145, 165, 190));
    p.drawText(QRect(20, 140, 440, 72), Qt::AlignCenter | Qt::TextWordWrap,
               QStringLiteral("Firmware STM32F303 en espera.\nInicie el firmware real para visualizar el espectro FFT en vivo (480x320 win32-shm)."));
    return img;
}

bool LabBridge::startSaFirmwareVm(int preferredPort) {
    if (!m_fwBus) return false;
    QString err;
    const quint16 p = (preferredPort > 0 && preferredPort < 65536) ? static_cast<quint16>(preferredPort) : 18435;
    const bool ok = m_fwBus->startProfile(QStringLiteral("tinysa_ultra"), p, &err);
    m_notice = ok ? QStringLiteral("Iniciando tinySA Ultra Firmware VM en 127.0.0.1:%1...").arg(p)
                  : (QStringLiteral("Error al iniciar VM tinySA Ultra: ") + err);
    emit saFirmwareChanged();
    emit stateChanged();
    return ok;
}

void LabBridge::stopSaFirmwareVm(bool stopRemoteDaemon) {
    if (!m_fwBus) return;
    m_fwBus->stopProfile(QStringLiteral("tinysa_ultra"), stopRemoteDaemon);
    if (m_saTex) m_saTex->updateFromImage(currentSaImage());
    ++m_saTick;
    m_notice = QStringLiteral("tinySA Ultra Firmware detenido");
    emit saFirmwareChanged();
    emit stateChanged();
}

QVariantMap LabBridge::sendSaSpectrumFromBench() {
    const auto& fft = m_output.ch1Fft;
    QJsonArray bins;
    const size_t n = std::min(fft.freqs.size(), fft.magDb.size());
    for (size_t i = 0; i < n && bins.size() < 256; ++i) {
        if (!std::isfinite(fft.freqs[i]) || !std::isfinite(fft.magDb[i])) continue;
        bins.append(QJsonObject{{"freq_hz", fft.freqs[i]}, {"dbm", fft.magDb[i]}});
    }
    if (bins.isEmpty()) {
        bins.append(QJsonObject{{"freq_hz", m_state.gen.freq}, {"dbm", -10.0}});
    }
    const bool sent = m_fwBus && m_fwBus->sendStimulus(QStringLiteral("tinysa_ultra"),
                                                       QJsonObject{{"points", bins}});
    return {
        {"ok", sent},
        {"profile", QStringLiteral("tinysa_ultra")},
        {"bins_sent", bins.size()},
        {"peak_freq_hz", fft.peakFreq},
        {"peak_db", fft.peakDb},
    };
}

QVariantMap LabBridge::executeSaShell(const QString& command, int timeoutMs) {
    return firmwareVmCommand(QStringLiteral("tinysa_ultra"), command, timeoutMs);
}

QVariantList LabBridge::firmwareProfilesList() const {
    QVariantList out;
    for (const auto& p : lab::firmware::allInstrumentProfiles()) {
        QVariantMap row;
        row["id"] = p.id;
        row["display_name"] = p.displayName;
        row["lcd_w"] = p.lcdSize.width();
        row["lcd_h"] = p.lcdSize.height();
        row["default_port"] = static_cast<int>(p.defaultPort);
        row["runnable"] = p.isRunnable();
        row["blocked_reason"] = p.blockedReason;
        if (p.id == QLatin1String("gds1202b")) {
            row["connected"] = firmwareConnected();
            row["vm_ready"] = m_firmware && m_firmware->isVmReady();
            row["state"] = firmwareState();
        } else if (p.id == QLatin1String("nanovna_h4")) {
            row["connected"] = vnaFirmwareConnected();
            row["vm_ready"] = m_vnaFirmware && m_vnaFirmware->isVmReady();
            row["state"] = vnaFirmwareState();
        } else if (m_fwBus) {
            const auto st = m_fwBus->statusJson(p.id);
            row["connected"] = st.value("connected").toBool();
            row["vm_ready"] = st.value("vm_ready").toBool();
            row["state"] = st.value("state").toString();
        }
        out.append(row);
    }
    return out;
}

QVariantMap LabBridge::firmwareVmStart(const QString& profileId, int port) {
    const QString pid = profileId.trimmed().toLower();
    if (pid == QLatin1String("gds1202b")) {
        const bool ok = startFirmwareVm(port > 0 ? port : 18430);
        auto st = firmwareVmStatus(pid);
        st["ok"] = ok;
        return st;
    }
    if (pid == QLatin1String("nanovna_h4")) {
        const bool ok = startVnaFirmwareVm(port > 0 ? port : 18431);
        auto st = firmwareVmStatus(pid);
        st["ok"] = ok;
        return st;
    }
    if (pid == QLatin1String("tinysa_ultra")) {
        const bool ok = startSaFirmwareVm(port > 0 ? port : 18435);
        auto st = firmwareVmStatus(pid);
        st["ok"] = ok;
        return st;
    }
    if (!m_fwBus) return {{"ok", false}, {"error", "FirmwareBusManager no disponible"}};
    QString err;
    const bool ok = m_fwBus->startProfile(pid, port > 0 ? static_cast<quint16>(port) : 0, &err);
    auto st = m_fwBus->statusJson(pid).toVariantMap();
    st["ok"] = ok;
    if (!ok && !err.isEmpty()) st["error"] = err;
    return st;
}

QVariantMap LabBridge::firmwareVmStop(const QString& profileId, bool stopRemoteDaemon) {
    const QString pid = profileId.trimmed().toLower();
    if (pid == QLatin1String("gds1202b")) stopFirmwareVm(stopRemoteDaemon);
    else if (pid == QLatin1String("nanovna_h4")) stopVnaFirmwareVm(stopRemoteDaemon);
    else if (pid == QLatin1String("tinysa_ultra")) stopSaFirmwareVm(stopRemoteDaemon);
    else if (m_fwBus) m_fwBus->stopProfile(pid, stopRemoteDaemon);
    auto st = firmwareVmStatus(pid);
    st["ok"] = true;
    st["stopped"] = true;
    return st;
}

QVariantMap LabBridge::firmwareVmStatus(const QString& profileId) const {
    const QString pid = profileId.trimmed().toLower();
    if (pid.isEmpty()) {
        QVariantMap out;
        out["profiles"] = firmwareProfilesList();
        return out;
    }
    if (pid == QLatin1String("gds1202b")) {
        return m_firmware ? m_firmware->statusJson().toVariantMap() : QVariantMap{{"profile", pid}, {"state", "off"}};
    }
    if (pid == QLatin1String("nanovna_h4")) {
        return vnaFirmwareStatusMap();
    }
    return m_fwBus ? m_fwBus->statusJson(pid).toVariantMap() : QVariantMap{{"profile", pid}, {"state", "off"}};
}

QVariantMap LabBridge::firmwareVmControl(const QString& profileId, const QString& controlName, int deltaSteps, bool push) {
    const QString pid = profileId.trimmed().toLower();
    bool ok = false;
    if (pid == QLatin1String("gds1202b")) {
        if (deltaSteps != 0) ok = sendFirmwareKnob(controlName, deltaSteps);
        else if (push) ok = sendFirmwareKnobPush(controlName);
        else ok = sendFirmwareButton(controlName);
    } else if (pid == QLatin1String("nanovna_h4")) {
        ok = sendVnaPress(controlName);
    } else if (m_fwBus) {
        ok = m_fwBus->sendControl(pid, controlName, deltaSteps, push);
    }
    return {{"ok", ok}, {"profile", pid}, {"control", controlName}, {"delta", deltaSteps}};
}

QVariantMap LabBridge::firmwareVmCommand(const QString& profileId, const QString& command, int timeoutMs) {
    const QString pid = profileId.trimmed().toLower();
    if (pid == QLatin1String("gds1202b")) return executeFirmwareScpi(command);
    if (pid == QLatin1String("nanovna_h4")) return executeVnaShell(command, timeoutMs);
    if (pid == QLatin1String("hdg3000b")) return executeHdgScpi(command);
    if (pid == QLatin1String("gdm8341")) return executeGdmScpi(command);
    QString reply, err;
    const bool ok = m_fwBus && m_fwBus->sendCommandSync(pid, command, &reply, &err, timeoutMs);
    return {{"ok", ok}, {"profile", pid}, {"command", command}, {"reply", reply}, {"error", err}};
}

QVariantMap LabBridge::firmwareVmStimulus(const QString& profileId, const QVariantMap& stimulus) {
    const QString pid = profileId.trimmed().toLower();
    if (pid == QLatin1String("nanovna_h4")) {
        if (stimulus.contains("dut")) {
            const bool ok = sendVnaDut(stimulus.value("dut").toString());
            return {{"ok", ok}, {"profile", pid}};
        }
        const bool ok = m_vnaFirmware && m_vnaFirmware->isConnected() &&
                        m_vnaFirmware->sendStimulus(QJsonObject::fromVariantMap(stimulus));
        return {{"ok", ok}, {"profile", pid}};
    }
    const bool ok = m_fwBus && m_fwBus->sendStimulus(pid, QJsonObject::fromVariantMap(stimulus));
    return {{"ok", ok}, {"profile", pid}};
}

QVariantMap LabBridge::executeHdgScpi(const QString& command) {
    if (!m_hdgScpi) m_hdgScpi = std::make_unique<lab::hdg3000b::HdgScpi>(m_state);
    const auto r = m_hdgScpi->execute(command.toStdString());
    if (r.mutated) recompute(QStringLiteral("Hantek HDG3000B actualizado vía SCPI"));
    return {
        {"ok", r.ok},
        {"instrument", QStringLiteral("HDG3000B")},
        {"command", command},
        {"reply", QString::fromStdString(r.reply)},
        {"error", QString::fromStdString(r.error)},
        {"mutated", r.mutated},
        {"triggered", r.triggered},
    };
}

QVariantMap LabBridge::executeGdmScpi(const QString& command) {
    if (!m_gdmScpi) m_gdmScpi = std::make_unique<lab::gdm8341::GdmScpi>(m_state);
    const auto r = m_gdmScpi->execute(command.toStdString());
    if (r.mutated) recompute(QStringLiteral("GDM-8341 actualizado vía SCPI"));
    return {
        {"ok", r.ok},
        {"instrument", QStringLiteral("GDM8341")},
        {"command", command},
        {"reply", QString::fromStdString(r.reply)},
        {"error", QString::fromStdString(r.error)},
        {"mutated", r.mutated},
        {"measured", r.measured},
    };
}

QVariantMap LabBridge::executeNativeScpi(const QString& command) {
    const QString trimmed = command.trimmed();
    QVariantMap out;
    if (trimmed.isEmpty()) {
        out["ok"] = false;
        out["error"] = QStringLiteral("Empty SCPI command");
        return out;
    }
    if (!m_gdsPower) {
        out["ok"] = false;
        out["error"] = QStringLiteral("GDS-1202B powered OFF");
        return out;
    }
    const auto res = m_gdsModel.executeScpi(trimmed.toStdString());
    if (res.mutated) {
        m_syncingFromScpi = true;
        m_gdsModel.settings().applyToScopeState(m_state.scope);
        m_gdsPopup = QString::fromStdString(m_gdsModel.popupMessage());
        recompute(QStringLiteral("GDS SCPI: %1").arg(trimmed));
        m_syncingFromScpi = false;
    }
    out["ok"] = res.ok;
    out["command"] = trimmed;
    out["reply"] = QString::fromStdString(res.reply);
    out["error"] = QString::fromStdString(res.error);
    out["modified"] = res.mutated;
    out["active_root"] = gdsActiveRoot();
    out["active_node"] = gdsActiveNode();
    return out;
}

QVariantMap LabBridge::executeFirmwareScpi(const QString& command) {
    QVariantMap out;
    out["command"] = command.trimmed();
    if (!m_firmware || !m_firmware->isConnected()) {
        out["ok"] = false;
        out["error"] = QStringLiteral("Firmware VM not connected");
        return out;
    }
    QString reply, err;
    const bool ok = m_firmware->sendScpiSync(command.trimmed(), &reply, &err, 5000);
    out["ok"] = ok;
    out["reply"] = reply;
    out["error"] = err;
    return out;
}

QVariantMap LabBridge::gdsMenuStateMap() const {
    QVariantMap out;
    out["atlas_loaded"] = m_gdsModel.isAtlasLoaded();
    out["roots_count"] = static_cast<int>(m_gdsModel.rootCount());
    out["nodes_count"] = static_cast<int>(m_gdsModel.nodeCount());
    out["edges_count"] = static_cast<int>(m_gdsModel.edgeCount());
    out["power_on"] = m_gdsPower;
    out["language"] = QString::fromStdString(m_gdsModel.language());
    out["overlay_active"] = m_gdsAtlasOverlay;
    out["menu_open"] = m_gdsModel.isMenuOpen();
    out["side_open"] = m_gdsModel.isSideMenuOpen();
    out["active_root"] = gdsActiveRoot();
    out["active_node"] = gdsActiveNode();
    out["side_header"] = QString::fromStdString(m_gdsModel.sideHeader());
    out["popup"] = m_gdsPopup;
    const auto counter=m_gdsModel.scpi().triggerCounter();
    out["trigger_counter_status"]=QString::fromLatin1(gds1202b::triggerCounterStatusName(counter.status));
    out["trigger_counter_hz"]=counter.valid() ? QVariant(counter.frequencyHz) : QVariant{};
    out["trigger_counter_text"]=QString::fromStdString(gds1202b::formatTriggerCounter(counter));
    out["probe_comp_connected"] = m_gdsProbeCompConnected;
    out["ext_trig_connected"] = m_gdsExtTrigConnected;
    out["usb_host_connected"] = m_gdsUsbHostConnected;
    QVariantList bSlots;
    for (const auto& s : m_gdsModel.bottomSlots()) {
        QVariantMap sm;
        sm["slot"] = s.slot;
        sm["key"] = QString::fromStdString(s.key);
        sm["label"] = QString::fromStdString(s.label);
        sm["active"] = s.active;
        bSlots.append(sm);
    }
    out["bottom_slots"] = bSlots;
    QVariantList sSlots;
    for (const auto& s : m_gdsModel.sideSlots()) {
        QVariantMap sm;
        sm["slot"] = s.slot;
        sm["key"] = QString::fromStdString(s.key);
        sm["label"] = QString::fromStdString(s.label);
        sm["active"] = s.active;
        sSlots.append(sm);
    }
    out["side_slots"] = sSlots;
    return out;
}

QVariantMap LabBridge::verifyGdsAtlasEdges() const {
    const auto w = m_gdsModel.verifyAllAtlasEdges();
    QVariantMap out;
    out["total_roots"] = static_cast<int>(w.totalRoots);
    out["total_nodes"] = static_cast<int>(w.totalNodes);
    out["reachable_nodes"] = static_cast<int>(w.reachableNodes);
    out["total_edges"] = static_cast<int>(w.totalEdges);
    out["matched_edges"] = static_cast<int>(w.matchedEdges);
    out["inline_steps_verified"] = static_cast<int>(w.inlineStepsVerified);
    const double pct = (w.totalEdges > 0) ? (100.0 * static_cast<double>(w.matchedEdges) / static_cast<double>(w.totalEdges)) : 0.0;
    out["match_pct"] = pct;
    out["all_matched"] = (w.totalEdges > 0 && w.matchedEdges == w.totalEdges && w.reachableNodes == w.totalNodes && w.divergences.empty());
    QVariantList divs;
    for (const auto& d : w.divergences) divs.append(QString::fromStdString(d));
    out["divergences"] = divs;
    return out;
}

void LabBridge::setGdsLanguage(const QString& lang) {
    m_gdsModel.setLanguage(lang.toStdString());
    refreshScopePanel(m_gdsModel.isSpanish() ? "GDS-1202B Idioma: Español" : "GDS-1202B Language: English");
}

void LabBridge::syncScopeToFirmware(bool force) {
    if (!m_firmware || !m_firmware->isConnected() || !m_firmware->isVmReady()) return;
    const lab::LabBenchOutput& scopeDisp = displayScopeOutput();

    const bool ch2Active = m_state.scope.ch2On && scopeDisp.ch2Connected;
    if (m_skipNextFwScaleSync && !force) {
        m_skipNextFwScaleSync = false;
        m_lastFwVdiv1 = m_state.scope.vdiv1;
        m_lastFwVdiv2 = m_state.scope.vdiv2;
        m_lastFwSdiv = m_state.scope.sdiv;
        m_lastFwCh2On = ch2Active;
    } else if (force || std::fabs(m_state.scope.vdiv1 - m_lastFwVdiv1) > 1e-9 ||
        std::fabs(m_state.scope.vdiv2 - m_lastFwVdiv2) > 1e-9 ||
        std::fabs(m_state.scope.sdiv - m_lastFwSdiv) > 1e-12 ||
        ch2Active != m_lastFwCh2On) {
        m_lastFwVdiv1 = m_state.scope.vdiv1;
        m_lastFwVdiv2 = m_state.scope.vdiv2;
        m_lastFwSdiv = m_state.scope.sdiv;
        m_lastFwCh2On = ch2Active;
        m_firmware->sendScaleSync(m_state.scope.vdiv1, m_state.scope.vdiv2, m_state.scope.sdiv, ch2Active);
    }

    auto quantizeChannel = [](const std::vector<double>& samples, bool connected, bool enabled,
                              double vdiv, double offsetDiv) -> QByteArray {
        constexpr int kOutPts = 500;
        QByteArray out(kOutPts, '\x80');
        const double vd = std::max(1e-3, vdiv);
        if (!connected || !enabled || samples.empty()) {
            const int flat = std::clamp(static_cast<int>(std::llround(128.0 + offsetDiv * 25.0)), 0, 255);
            out.fill(static_cast<char>(flat));
            return out;
        }
        const size_t n = samples.size();
        for (int i = 0; i < kOutPts; ++i) {
            const double pos = (n > 1) ? (static_cast<double>(i) * static_cast<double>(n - 1) / static_cast<double>(kOutPts - 1)) : 0.0;
            const size_t idx = std::min(n - 1, static_cast<size_t>(pos));
            const double frac = pos - static_cast<double>(idx);
            const double v0 = samples[idx];
            const double v1 = (idx + 1 < n) ? samples[idx + 1] : v0;
            const double v = v0 + (v1 - v0) * frac;
            const double divs = (v / vd) + offsetDiv;
            const int code = std::clamp(static_cast<int>(std::llround(128.0 + divs * 25.0)), 0, 255);
            out[i] = static_cast<char>(code);
        }
        return out;
    };

    const QByteArray ch1Bytes = quantizeChannel(
        scopeDisp.ch1Acq.samples, scopeDisp.ch1Connected, m_state.scope.ch1On,
        m_state.scope.vdiv1, m_state.scope.offset1Div);
    const double ch1Freq = (scopeDisp.ch1Connected && m_state.scope.ch1On && scopeDisp.ch1Acq.stats.freq > 0.1)
        ? scopeDisp.ch1Acq.stats.freq : 0.0;
    if (force || ch1Bytes != m_lastFwScreenCh1 || std::fabs(ch1Freq - m_lastFwFreqCh1) > 0.05) {
        m_lastFwScreenCh1 = ch1Bytes;
        m_lastFwFreqCh1 = ch1Freq;
        m_firmware->sendScreenWaveform(0, ch1Freq, ch1Bytes);
    }

    const QByteArray ch2Bytes = quantizeChannel(
        scopeDisp.ch2Acq.samples, scopeDisp.ch2Connected, m_state.scope.ch2On,
        m_state.scope.vdiv2, m_state.scope.offset2Div);
    const double ch2Freq = (scopeDisp.ch2Connected && m_state.scope.ch2On && scopeDisp.ch2Acq.stats.freq > 0.1)
        ? scopeDisp.ch2Acq.stats.freq : 0.0;
    if (force || ch2Bytes != m_lastFwScreenCh2 || std::fabs(ch2Freq - m_lastFwFreqCh2) > 0.05) {
        m_lastFwScreenCh2 = ch2Bytes;
        m_lastFwFreqCh2 = ch2Freq;
        m_firmware->sendScreenWaveform(1, ch2Freq, ch2Bytes);
    }
}

void LabBridge::recompute(const QString& msg) {
    QElapsedTimer totalTimer;
    totalTimer.start();
    // A bench edit, including undo/redo, invalidates a pending layout.
    // Hover and display refreshes alone must not invalidate a preview.
    ++m_schematicRevision;
    m_scopeBodeOverlay = false; // A displayed sweep is bound to the previous bench revision.
    m_schematicSession.reset();
    pruneInstanceFootprints();
    // Remove the load before solving if the touched conductor moved or was lifted.
    // Ordinary board contacts are deliberately independent of component edits.
    const auto validateTouch=[&](DmmTouch& touch,std::string& ep) {
        if (touch.part.empty()) return;
        if (touch.endpoint()!=ep) { touch={}; return; }
        if (std::none_of(m_state.comps.begin(),m_state.comps.end(),[&](const auto& c) {
            return c.id==touch.part && c.kind==touch.kind && c.subtype==touch.subtype &&
                   (c.kind!="R" || c.ratedPowerW<5.) &&
                   c.a==touch.a && c.b==touch.b && c.lifted.empty() &&
                   (!touch.kelvin() || (c.c==touch.c && c.d==touch.d)) &&
                   !c.pinADisconnected && !c.pinBDisconnected;
        })) { ep.clear(); touch={}; }
    };
    validateTouch(m_redTouch,m_state.dmm.probeR);
    validateTouch(m_blackTouch,m_state.dmm.probeB);
    const auto validateScopeTip=[&](DmmTouch& tip,std::string& ep,const std::string& mode) {
        // A direct Kelvin tip needs a passive probe, not a bare BNC
        // termination. Off suspends acquisition; release removes the tip.
        if (tip.kelvin() && !passiveKelvinPose(mode)) {
            tip={};
            ep.clear();
        } else validateTouch(tip,ep);
    };
    validateScopeTip(m_scopeContacts[0].tip,m_state.scope.tip1,m_state.scope.probe1);
    validateTouch(m_scopeContacts[0].ground,m_state.scope.gnd1);
    validateScopeTip(m_scopeContacts[1].tip,m_state.scope.tip2,m_state.scope.probe2);
    validateTouch(m_scopeContacts[1].ground,m_state.scope.gnd2);
    // Later placement/import must not leave a virtual probe in an occupied hole.
    // Both endpoints are board apertures, not component/Kelvin touches.
    auto& aux=m_state.dmm2;
    bool auxDetached=false;
    for (auto* ep:{&aux.probeR,&aux.probeB}) {
        if (!ep->empty() && (!aux.installed || !lab::validDmm2Endpoint(*ep) || dmm2SeatBlocked(*ep))) {
            ep->clear();
            auxDetached=true;
        }
    }
    if (!aux.installed && dmm2ToolSelected()) m_activeTool=QStringLiteral("inspect");
    // Stamping the board is not the same as externally driving every pin:
    // e.g. an LED on D13 must not suppress the virtual thermistor on A0.
    std::set<std::string> wiredUno;
    const auto notePin = [&](const std::string& ep) {
        if (ep.rfind("ARD:",0)==0) wiredUno.insert(ep);
    };
    for (const auto& w : m_state.wires) { notePin(w.a); notePin(w.b); }
    for (const auto& c : m_state.comps) {
        if (!c.pinADisconnected && c.lifted!="a") notePin(c.a);
        if (!c.pinBDisconnected && c.lifted!="b") notePin(c.b);
        notePin(c.c); notePin(c.d); notePin(c.e);
    }
    const auto& scope = m_state.scope;
    if (scope.probe1!="off") { notePin(scope.tip1); notePin(scope.gnd1); }
    if (scope.probe2!="off") { notePin(scope.tip2); notePin(scope.gnd2); }
    notePin(m_state.dmm.probeR); notePin(m_state.dmm.probeB);
    const bool hasArdRefs = m_arduinoCoupled || !wiredUno.empty();
    const bool hadArdRefs = !m_output.externalPinMeasuredV.empty();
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
    if (m_grayCounterActive && m_state.tecLabId == "digital_gray_counter") {
        const int gray = (m_grayStep ^ (m_grayStep >> 1)) & 0x7;
        const bool q0 = (gray & 1) != 0;
        const bool q1 = (gray & 2) != 0;
        const bool q2 = (gray & 4) != 0;
        const double vcc = m_state.psu.on ? std::clamp(m_state.psu.voltage, 0.0, 5.5) : 0.0;
        m_state.externalPinVoltages["H:4:10"] = q0 ? vcc : 0.0;
        m_state.externalPinResistances["H:4:10"] = 50.0;
        m_state.externalPinVoltages["H:4:16"] = q1 ? vcc : 0.0;
        m_state.externalPinResistances["H:4:16"] = 50.0;
        m_state.externalPinVoltages["H:4:22"] = q2 ? vcc : 0.0;
        m_state.externalPinResistances["H:4:22"] = 50.0;
    }

    QElapsedTimer phaseTimer;
    phaseTimer.start();
    m_output = lab::advanceBench(m_state);
    m_lastSolveMs = static_cast<double>(phaseTimer.nsecsElapsed()) * 1e-6;

    // Release stale inputs after unplugging a jumper or changing presets.
    if (hadArdRefs) m_arduino.clearExternalPinDrives();
    if (!wiredUno.empty() && m_output.dc.ok) {
        std::map<std::string, double> pinV, pinI;
        for (const auto& ep : wiredUno) {
            const auto volts = m_output.externalPinMeasuredV.find(ep);
            if (volts == m_output.externalPinMeasuredV.end()) continue;
            const auto name = ep.substr(4);
            pinV[name] = volts->second;
            const auto amps = m_output.externalPinMeasuredI.find(ep);
            if (amps != m_output.externalPinMeasuredI.end()) pinI[name] = amps->second;
        }
        if (!pinV.empty()) m_arduino.applyExternalPinVoltages(pinV, pinI);
    }

    // The reconnect button remembers sockets, not a lifted Kelvin contact.
    if (!m_state.dmm.probeR.empty() && !m_redTouch.kelvin()) m_savedProbeR = m_state.dmm.probeR;
    if (!m_state.dmm.probeB.empty() && !m_blackTouch.kelvin()) m_savedProbeB = m_state.dmm.probeB;
    if (!msg.isEmpty()) m_notice = msg;
    if (auxDetached)
        m_notice=(msg.isEmpty() ? QString() : msg+QStringLiteral(" · "))+
            QStringLiteral("Multímetro 2: punta retirada de un orificio ocupado o no disponible");

    // A legacy/imported setup may combine unsupported functions. The
    // secondary display cannot show both a dual reading and HOLD percent.
    if (m_state.dmm.hold && !lab::gdmCanHold(m_state.dmm)) m_state.dmm.hold=false;
    m_dmmHeld=lab::gdmRetainSample(m_holdValue,m_dmmHeld,m_state.dmm,m_output.dmmMain,m_output.dmmConnected);

    // Undo/redo can restore measurement state without setDmmMode().
    // Never carry a volts comparison into a current or dual reading.
    if (m_compare.active() && !m_compare.compatible(m_state.dmm)) m_compare.reset();
    if (m_math.open() && !m_math.compatible(m_state.dmm)) m_math.reset();
    if (!m_state.dmm.trigExt) m_dmmTrigFrozen = false;
    m_peak.observe(m_state.dmm,m_output.dmmMain,m_output.dmmConnected);
    m_reference.restore(m_state.dmm,m_output.dmmMain,m_output.dmmConnected);
    // Levels are computed from the actual sampled voltage. Preserve DCV/ACV
    // in the circuit outputs, so a log unit cannot masquerade as volts.
    if (m_state.dmm.rel || m_state.dmm.hold || m_state.dmm.minMaxActive || m_math.open() ||
        !m_state.dmm.secondary.empty()) m_level.clear();
    else m_level.refresh(m_state.dmm.mode,m_output.dmmMain,m_output.dmmConnected);

    // FORCE cannot manufacture a valid acquisition. A failed solve must
    // not replace a held trace or disarm SINGLE. An independent reference
    // solver failure does not invalidate a healthy primary measurement.
    const bool acquisitionOk = m_output.ok && m_output.tr.ok;
    const bool capture = acquisitionOk && (m_forceTrigger || m_output.triggerCrossed);
    if (acquisitionOk && ((m_state.scope.run && (!m_state.scope.singleArmed || capture)) || !m_hasFrozenScope)) {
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
    if (!m_syncingFromScpi) {
        m_gdsModel.settings().syncFromScopeState(m_state.scope);
    }
    phaseTimer.restart();
    const lab::LabBenchOutput& scopeDisp = displayScopeOutput();
    if (m_measures.statisticsOn) m_measures.updateStatistics(m_state.scope, scopeDisp);
    {
        auto& app = m_gdsModel.settings().app;
        if (app.activeApp == "GONOGO" && scopeDisp.ch1Connected && !scopeDisp.ch1Acq.samples.empty()) {
            const auto& ref1 = m_scopeRefs[0];
            bool pass = true;
            if (ref1.valid && !ref1.samples.empty()) {
                const double tol = std::max(0.05, std::max(ref1.vpp, 0.5) * (app.goNoGoTolPct / 100.0));
                const std::size_t n = std::min(ref1.samples.size(), scopeDisp.ch1Acq.samples.size());
                for (std::size_t i = 0; i < n; ++i) {
                    if (std::fabs(scopeDisp.ch1Acq.samples[i] - ref1.samples[i]) > tol) { pass = false; break; }
                }
            } else {
                const double limitV = std::max(0.1, m_state.scope.vdiv1 * 3.8 * (1.0 - app.goNoGoTolPct * 0.005));
                pass = (std::fabs(scopeDisp.ch1Acq.stats.vmax) <= limitV && std::fabs(scopeDisp.ch1Acq.stats.vmin) <= limitV);
            }
            app.goNoGoPass = pass;
            if (pass) ++app.goNoGoPassed;
            else ++app.goNoGoFailed;
        } else if (app.activeApp == "DATALOG" && app.dataLogOn) {
            ++app.dataLogCount;
        }
    }
    if (m_scopeTex) m_scopeTex->updateFromImage(currentScopeImage());
    if (!m_syncingFromScpi) {
        syncScopeToFirmware(false);
    }
    if (m_dmmTex) m_dmmTex->updateFromImage(paintDmmScreen(m_state, m_output, this));
    refreshHantekScreen();
    if (m_psuTex) m_psuTex->updateFromImage(paintPsuScreen(m_state, m_output, this));
    m_lastScreensMs = static_cast<double>(phaseTimer.nsecsElapsed()) * 1e-6;

    // A deleted instance must not remain selected or receive stale 2D edits.
    const bool lostSelection = !m_selectedCompId.isEmpty() &&
        std::none_of(m_state.comps.begin(), m_state.comps.end(),
                     [id=m_selectedCompId.toStdString()](const auto& c) { return c.id == id; });
    if (lostSelection) m_selectedCompId.clear();
    if (m_schematicActive) refreshSchematicDiagram();
    if (m_schematicActive || lostSelection) emit schematicChanged();

    if (!m_state.tecLabId.empty()) {
        m_lastTecEval = evaluateBenchPractice(m_state, m_output, false);
        m_lastTecEval["benchRevision"] = schematicBenchRevision();
        emit tecLabChanged();
    } else if (!m_lastTecEval.isEmpty()) {
        m_lastTecEval.clear();
        emit tecLabChanged();
    }

    if (hasArdRefs || hadArdRefs) emit arduinoChanged();

    phaseTimer.restart();
    rebuildDynamicMeshes();
    m_lastMeshesMs = static_cast<double>(phaseTimer.nsecsElapsed()) * 1e-6;
    m_lastRecomputeMs = static_cast<double>(totalTimer.nsecsElapsed()) * 1e-6;
    ++m_tick;
    emit stateChanged();
}

// Switching between an acquired voltage, dB/dBm and its virtual reference
// must not advance the electrical/thermal state or re-arm the scope.
void LabBridge::refreshDmmPanel(const QString& message) {
    m_notice = message;
    m_level.refresh(m_state.dmm.mode,m_output.dmmMain,m_output.dmmConnected);
    if (m_dmmTex) m_dmmTex->updateFromImage(paintDmmScreen(m_state, m_output, this));
    ++m_tick;
    emit stateChanged();
}

QString LabBridge::dmmText() const {
    if (!m_dmmPower) return "APAGADO";
    if (m_dmmMenu.open()) {
        return QString::fromStdString(m_dmmMenu.primaryText() + " " + m_dmmMenu.secondaryText(m_state.dmm));
    }
    if (dmmProbes() && ((lowJack() && fuseOpen()) || (highJack() && fuse12AOpen()))) return "FUSIBLE ABIERTO";
    if (jackMismatch()) return "REVISAR BORNE";
    if (!m_output.dmmConnected) {
        if (dmmProbesDetached()) return "SIN PUNTAS";
        return dmmProbes() ? "MISMO NODO" : "FALTA UNA PUNTA";
    }
    return QString::fromStdString(displayedReading().formatted) + " " + QString::fromStdString(displayedReading().unit);
}

QString LabBridge::dmm2Text() const {
    const auto& aux=m_state.dmm2;
    if (!aux.installed) return QStringLiteral("NO INSTALADO");
    if (aux.fuseOpen) return QStringLiteral("FUSIBLE ABIERTO");
    if (aux.probeR.empty() && aux.probeB.empty()) return QStringLiteral("SIN PUNTAS");
    if (aux.probeR.empty() || aux.probeB.empty()) return QStringLiteral("FALTA UNA PUNTA");
    if (!m_output.dmm2Connected) return QStringLiteral("SIN MEDIDA VÁLIDA");
    const auto& r=m_output.dmm2Main;
    return QString::fromStdString(r.formatted)+(r.unit.empty() ? QString() : QStringLiteral(" ")+QString::fromStdString(r.unit));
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
    if (id == "GDS_KNOB_VARIABLE") return m_state.scope.cursorsOn ?
        m_gdsModel.settings().cursor.selectedPosition()*32. : std::fmod(m_state.scope.trigLevel*90.,360.);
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
    if (id == "GDS_BTN_FFT")      return m_gdsAtlasOverlay && m_gdsModel.currentRoot() == "app";
    if (id == "GDS_BTN_MATH")     return m_mathMenu || m_state.scope.mathMode || m_state.scope.fftOn;
    if (id == "GDS_BTN_ACQUIRE")  return m_state.scope.highResAcq || (m_gdsAtlasOverlay && m_gdsModel.currentRoot() == "acquire");
    if (id == "GDS_BTN_DISPLAY")  return m_gdsAtlasOverlay && m_gdsModel.currentRoot() == "display";
    if (id == "GDS_BTN_HELP")     return m_gdsAtlasOverlay && m_gdsModel.currentRoot() == "help";
    if (id == "GDS_BTN_SAVE_RECALL") return m_gdsAtlasOverlay && m_gdsModel.currentRoot() == "save_recall";
    if (id == "GDS_BTN_UTILITY")  return m_gdsAtlasOverlay && m_gdsModel.currentRoot() == "utility";
    if (id == "GDS_BTN_ZOOM")     return m_gdsModel.settings().timebase.mode == "WINDOW" || (m_gdsAtlasOverlay && m_gdsModel.currentRoot() == "zoom");
    if (id == "GDS_BTN_REF")      return m_gdsAtlasOverlay && m_gdsModel.currentRoot() == "ref";
    if (id == "GDS_BTN_BUS")      return m_gdsModel.settings().bus.display || (m_gdsAtlasOverlay && m_gdsModel.currentRoot() == "bus");
    if (id == "GDS_BTN_POWER")    return m_gdsPower;
    if (id == "GDS_BTN_PLAY_PAUSE") return m_gdsModel.settings().timebase.playingZoom;
    if (id == "GDS_TERM_PROBE_COMP") return m_gdsProbeCompConnected;
    if (id == "GDS_JACK_EXT_TRIG") return m_gdsExtTrigConnected;
    if (id == "GPE_BTN_SERIES")   return m_leftIn;
    if (id == "GPE_BTN_PARALLEL") return m_state.psu.mode != 0;
    if (id == "GPE_BTN_OUTPUT")   return m_state.psu.on;
    if (id == "HAN_BTN_OUT1")     return m_state.genPower && m_state.gen.on;
    if (id == "HAN_BTN_MOD")      return m_state.genPower && generator().modMode != "none" && !generator().modMode.empty();
    if (id == "HAN_BTN_SWEEP")    return m_state.genPower && generator().sweepOn;
    if (id == "HAN_BTN_BURST")    return m_state.genPower && generator().burstOn;
    if (id == "HAN_BTN_TRIGGER")  return m_state.genPower && m_hanTrigFlash;
    if (id == "GDM_BTN_POWER")    return m_dmmPower;
    if (id == "GDM_BTN_MENU")     return m_dmmPower && m_dmmMenu.open();
    if (id == "GDM_BTN_TRIG")     return m_dmmPower && m_state.dmm.trigExt;
    if (id == "GDM_BTN_HOLD")     return m_dmmPower && (m_state.dmm.hold || m_compare.active());
    if (id == "GDM_BTN_REL")      return m_dmmPower && m_state.dmm.rel;
    if (id == "GDM_BTN_MXMN")     return m_dmmPower && (m_state.dmm.minMaxActive || m_math.active());
    if (id == "GDM_BTN_2ND")      return m_dmmPower && (m_dmmSecond || m_level.showingRef() || m_peak.showing() || m_reference.showing());
    if (id == "GDM_BTN_SHIFT")    return m_dmmPower && m_dmmShift;
    if (id == "GPE_BTN_SETVIEW")  return m_psuView;
    if (id == "HAN_BTN_OUT2")     return m_state.genPower && m_state.gen2.on;
    return id == m_lastPressedBtn;
}

QString LabBridge::controlHint(const QString& id) const {
    if (id == "GDS_KNOB_CH1_VDIV") return QString("GDS CH1 Escala Vertical: %1 V/div (rueda/arrastrar)").arg(m_state.scope.vdiv1);
    if (id == "GDS_KNOB_CH2_VDIV") return QString("GDS CH2 Escala Vertical: %1 V/div").arg(m_state.scope.vdiv2);
    if (id == "GDS_KNOB_SDIV")     return QString("GDS Base de Tiempo: %1 s/div").arg(m_state.scope.sdiv);
    if (id == "GDS_KNOB_HPOS")     return QString("GDS Posición Horizontal: %1 div").arg(m_state.scope.hPosDiv, 0, 'f', 2);
    if (id == "GDS_KNOB_VPOS1") return QString("CH1 Position: altura %1 div").arg(m_state.scope.offset1Div, 0, 'f', 2);
    if (id == "GDS_KNOB_VPOS2") return QString("CH2 Position: altura %1 div").arg(m_state.scope.offset2Div, 0, 'f', 2);
    if (id == "GDS_BTN_DEFAULT") return "Default: restablecer el osciloscopio";
    if (id == "GDS_BTN_CURSOR") {
        if (!cursorsOn() || m_gdsModel.currentRoot()!="cursor") return "Cursor: abrir medición";
        return m_state.scope.cursorMode=="HORIZONTAL" ? "Cursor: añadir par vertical" : "Cursor: ocultar ambos pares";
    }
    if (m_gdsAtlasOverlay && m_gdsModel.currentRoot()=="cursor") {
        if (id=="GDS_BTN_SELECT") return "Select: línea 1, línea 2 o ambas";
        if (id.startsWith("GDS_SK_")) {
            const auto key=gds1202b::GdsMenuModel::canonicalKey(id.toStdString());
            for (const auto& slot : m_gdsModel.bottomSlots())
                if (slot.key==key && !slot.label.empty()) return QString::fromStdString(slot.label);
            return "Cursor: opción inactiva";
        }
    }
    if (id == "GDS_BTN_CH1") return m_state.scope.ch1On ? "CH1: ocultar canal 1" : "CH1: mostrar canal 1";
    if (id == "GDS_BTN_CH2") return m_state.scope.ch2On ? "CH2: ocultar canal 2" : "CH2: mostrar canal 2";
    if (id == "GDS_BTN_TRIG_SLOPE") return m_triggerMenu ? "Menu: cerrar ajustes de disparo" : "Menu: configurar el disparo";
    if (id == "GDS_BTN_TRIG_50") return "50 %: centrar el disparo entre el mínimo y el máximo";
    if (id == "GDS_BTN_TRIG_FORCE") return "Force-Trig: forzar un disparo";
    if (id == "GDS_BTN_MENU_OFF") return "Menu Off: cerrar el menú";
    if (id == "GDS_BTN_SELECT") return "GDS Select: confirmar la selección en Measure";
    if (id == "GDS_BTN_MEASURE") return "GDS Measure: añadir o quitar mediciones";
    if (measureMenu()) {
        if (id == "GDS_KNOB_VARIABLE") return "Measure: gire VARIABLE y pulse Select";
        if (id.startsWith("GDS_SIDE_")) return "Measure: tecla lateral " + id.right(1);
    }
    if (id=="GDS_KNOB_VARIABLE") {
        if (!cursorsOn()) return "GDS Ajuste Fino Trigger (Variable)";
        const auto& c=m_gdsModel.settings().cursor;
        return QString("GDS Cursor %1%2: %3 div").arg(c.verticalTarget()?"Y":"X")
            .arg(c.selection==3 ? "1+2" : c.selection==1 ? "1" : "2")
            .arg(c.selectedPosition(),0,'f',2);
    }
    if (id == "GDS_BTN_ACQUIRE")  return m_state.scope.highResAcq ? "GDS Adquisición: High-Res" : "GDS Adquisición: Sample";
    if (id == "GDS_KNOB_TRIG")     return QString("GDS Nivel Trigger: %1 V").arg(m_state.scope.trigLevel, 0, 'f', 2);
    if (id == "GDS_BTN_RUNSTOP")   return m_state.scope.run ? "GDS Run/Stop (activo -> clic congela)" : "GDS Stop (congelado -> clic reanuda)";
    if (id == "GDS_BTN_SINGLE")    return "GDS Single (captura única y congela)";
    if (id == "GDS_BTN_AUTOSET")   return "GDS Autoset (ajusta V/div y s/div)";
    if (id=="GDS_BTN_FFT") return "GDS APP: aplicaciones del GDS-1202B (Go-NoGo, DVM, DataLog, Filter)";
    if (id=="GDS_BTN_MATH") return "GDS MATH: canales, suma, resta, multiplicación y FFT";
    if (id=="GDS_BTN_UTILITY") return "GDS Utility: sistema, idioma, I/O USB-CDC, Probe Comp y calibración";
    if (id=="GDS_BTN_DISPLAY") return "GDS Display: vectores/puntos, persistencia, intensidad y retícula";
    if (id=="GDS_BTN_HELP") return "GDS Help: ayuda interactiva (pulse Help de nuevo para salir)";
    if (id=="GDS_BTN_SAVE_RECALL") return "GDS Save/Recall: guardar/recuperar setups S1-S20, trazas e imágenes";
    if (id=="GDS_BTN_ZOOM") return "GDS Zoom: ventana horizontal de ampliación";
    if (id=="GDS_BTN_PLAY_PAUSE") return "GDS Play/Pause: reproducción de memoria segmentada";
    if (id=="GDS_BTN_REF") return "GDS Ref (R1-R4): formas de onda de referencia";
    if (id=="GDS_BTN_BUS") return "GDS Bus (B1): decodificación serial UART / I2C / SPI / CAN / LIN";
    if (id=="GDS_BTN_HARDCOPY") return "GDS Hardcopy: captura rápida de pantalla / CSV";
    if (id=="GDS_BTN_OPTION") return "GDS Option: no soportado en GDS-1202B (muestra aviso oficial)";
    if (id=="GDS_BTN_SEARCH" || id=="GDS_BTN_SEARCH_LEFT" || id=="GDS_BTN_SEARCH_RIGHT" || id=="GDS_BTN_SET_CLEAR")
        return "GDS Search: no soportado en GDS-1202B (muestra aviso oficial)";
    if (id=="GDS_SK_F5") return "GDS Softkey F5";
    if (id=="GDS_SK_F6") return "GDS Softkey F6";
    if (id=="GDS_JACK_EXT_TRIG") return "GDS EXT Trigger BNC (1 MΩ // 14 pF · bloqueado si CH1 y CH2 están ON)";
    if (id=="GDS_TERM_PROBE_COMP") return m_gdsProbeCompConnected ? "GDS Probe Comp 2 Vpp 1 kHz (conectado a CH1)" : "GDS Probe Comp 2 Vpp 1 kHz (clic conecta/desconecta calibración)";
    if (id=="GDS_TERM_GND") return "GDS Terminal GND (referencia de tierra 0 V PE)";
    if (id=="GDS_PORT_USB_HOST") return "GDS Puerto USB Host frontal (almacenamiento Save/Recall)";
    if (id=="GDS_BTN_POWER") return m_gdsPower ? "GDS Power: apagar osciloscopio" : "GDS Power: encender osciloscopio";
    if (id.startsWith("GDS_SIDE_")) return (m_mathMenu || m_gdsAtlasOverlay) ? "GDS: tecla lateral "+id.right(1) : "Tecla lateral: abra un menú con submenú";
    // The same physical slot has different functions in each scope menu.
    if (id=="GDS_SK_COUPLING" || id=="GDS_SK_FFT" || id=="GDS_SK_INVERT" || id=="GDS_SK_BWLIMIT" ||
        id=="GDS_SK_F5" || id=="GDS_SK_F6" || id=="GDS_SK_PROBE") {
        const int slot = id=="GDS_SK_COUPLING" ? 1 : id=="GDS_SK_FFT" ? 2 : id=="GDS_SK_INVERT" ? 3
                       : id=="GDS_SK_BWLIMIT" ? 4 : id=="GDS_SK_F5" ? 5 : id=="GDS_SK_F6" ? 6 : 7;
        if (m_gdsAtlasOverlay) return QString("F%1: opción del menú en pantalla").arg(slot);
        if (measureMenu()) {
            static constexpr const char* kMeasHints[7] = {
                "F1: Añadir medición (36 ítems: V/I, Time, Delay)",
                "F2: Quitar medición",
                "F3: Gating (Pantalla / Cursores)",
                "F4: Mostrar todas las mediciones (Display All)",
                "F5: Método High-Low (Auto / Histogram / MinMax)",
                "F6: Estadísticas (Mean / Min / Max / StdDev)",
                "F7: Niveles de referencia (90-50-10% / 80-50-20%)"
            };
            return QString::fromUtf8(kMeasHints[slot - 1]);
        }
        if (m_mathMenu) {
            if (slot==1) return "F1: Math dual (+, −, ×, ÷)";
            if (slot==2) return "F2: Espectro de frecuencia (FFT)";
            if (slot==3) return "F3: Math avanzado (expresión)";
            return QString("F%1: opción en Math").arg(slot);
        }
        if (m_triggerMenu) {
            static constexpr const char* kTrigHints[7] = {
                "F1 Type: Edge / Delay / Pulse / Video",
                "F2 Source: CH1 / CH2 / EXT / LINE",
                "F3 Slope: Subida / Bajada / Ambos (Either)",
                "F4 Mode: Auto / Normal",
                "F5 Coupling: DC / AC / HFR / LFR / NoiseRej",
                "F6 Holdoff: tiempo de retención de disparo",
                "F7 Level: 50% / TTL (1.4 V) / ECL (-1.3 V)"
            };
            return QString::fromUtf8(kTrigHints[slot - 1]);
        }
        const QString chTag = QString("CH%1").arg(m_gdsActiveChannel);
        if (slot==1) return QString("F1 Coupling (%1): DC / AC / GND").arg(chTag);
        if (slot==2) return QString("F2 Impedance (%1): entrada fija de 1 MΩ").arg(chTag);
        if (slot==3) return QString("F3 Invert (%1): invertir la señal").arg(chTag);
        if (slot==4) return QString("F4 BW Limit (%1): Full / 20 MHz / 100 MHz").arg(chTag);
        if (slot==5) return QString("F5 Expand (%1): Por Tierra / Por Centro").arg(chTag);
        if (slot==6) return QString("F6 Position (%1): fijar posición vertical a 0 V").arg(chTag);
        return QString("F7 Probe (%1): atenuación de pantalla (1x / 10x / 100x)").arg(chTag);
    }
    if ((m_mathMenu || m_gdsAtlasOverlay) && id.startsWith("GDS_SK_")) return "GDS Softkey: "+id.mid(7);
    if (id == "GDS_JACK_CH1") return QString("GDS Sonda CH1: %1 (clic alterna off/1x/10x/bnc)").arg(probe1());
    if (id == "GDS_JACK_CH2") return m_state.scope.probe2=="off" ? "CH2: conectar sonda 1x" : "CH2: retirar la sonda";
    if (id == "GDM_BTN_POWER") return m_dmmPower ? "GDM Power: apagar multímetro" : "GDM Power: encender multímetro";
    if (id == "GDM_BTN_MENU") return m_dmmShift ? "SHIFT + MENU: USB STO solo en GDM-8342" : (m_dmmMenu.open() ? "MENU: cerrar configuración" : "MENU: SYSTEM / MEAS / I-O");
    if (id == "GDM_BTN_TRIG") return m_dmmShift ? "SHIFT + TRIG: alternar disparo INT / EXT" : (m_state.dmm.trigExt ? "TRIG: adquirir muestra manual (EXT)" : "TRIG: disparo interno continuo");
    if (m_dmmMenu.open() && id.startsWith("GDM_BTN_")) {
        return QString::fromStdString(m_dmmMenu.statusSummary(m_state.dmm));
    }
    if (m_math.selecting() || m_math.editing()) {
        if (id=="GDM_BTN_LEFT" || id=="GDM_BTN_RIGHT") return m_math.selecting() ? "MATH: elegir MX+B / 1/X / REF%" : "MATH: elegir dígito o punto decimal";
        if (id=="GDM_BTN_RANGE_UP" || id=="GDM_BTN_RANGE_DN") return m_math.selecting() ? "MATH: elegir MX+B / 1/X / REF%" : "MATH: ajustar dígito o punto decimal";
        if (id=="GDM_BTN_2ND") return "MATH: cambiar signo (+/-)";
        if (id=="GDM_BTN_AUTO") return "Enter: confirmar parámetro MATH";
        if (id=="GDM_BTN_SHIFT") return "Exit: salir de MATH";
    }
    if (m_compare.editing()) {
        if (id=="GDM_BTN_LEFT" || id=="GDM_BTN_RIGHT") return "COMP: elegir dígito o punto decimal";
        if (id=="GDM_BTN_RANGE_UP" || id=="GDM_BTN_RANGE_DN") return "COMP: editar dígito o mover punto";
        if (id=="GDM_BTN_2ND") return "COMP: cambiar signo (+/-)";
        if (id=="GDM_BTN_AUTO") return m_compare.stage()==lab::GdmComparePanel::Stage::Upper ?
            "Enter: guardar HIGH y pasar a LOW" : "Enter: guardar LOW e iniciar COMP";
        if (id=="GDM_BTN_SHIFT") return "Exit: descartar los límites";
    }
    if (m_reference.editing()) {
        if (id=="GDM_BTN_LEFT" || id=="GDM_BTN_RIGHT") return "REL#: elegir dígito o punto decimal";
        if (id=="GDM_BTN_RANGE_UP" || id=="GDM_BTN_RANGE_DN") return "REL#: editar dígito o mover punto";
        if (id=="GDM_BTN_2ND") return "REL#: cambiar signo (+/-)";
        if (id=="GDM_BTN_AUTO") return "Enter: guardar referencia manual";
        if (id=="GDM_BTN_SHIFT") return "Exit: descartar la edición";
    }
    if (id=="GDM_BTN_LEFT" || id=="GDM_BTN_RIGHT") return QString("GDM tasa de refresco (%1): ◁ ▷ alternan S / M / F").arg(dmmRate());
    if (id=="GDM_BTN_2ND" && m_dmmShift) return "SHIFT + 2ND (LOCAL): devolver control al panel frontal";
    if (id=="GDM_BTN_2ND" && m_state.dmm.rel)
        return m_reference.showing() ? "2ND: volver a la diferencia" : "2ND: ver la referencia REL";
    if (id == "GDM_BTN_ACV") {
        if (m_dmmSecond) return m_dmmShift ? "ACI: corriente alterna como lectura secundaria" : "ACV: tensión alterna como lectura secundaria";
        return m_dmmShift ? "ACI: medir corriente alterna" : "ACV: medir tensión alterna";
    }
    if (id == "GDM_BTN_OHM") {
        if (m_dmmSecond) return "Ω: resistencia como lectura secundaria (solo con Ω primario)";
        if (m_dmmShift) return m_level.relative() ? "Salir de dB" : "Ω con SHIFT: dB respecto de la primera lectura";
        return dmmMode()=="OHM" ? "Ω: comprobar continuidad" : "Ω: medir resistencia";
    }
    if (id == "GDM_BTN_DIODE") {
        if (m_dmmSecond) return "Diodo: vuelva a la lectura principal con 2ND";
        if (m_dmmShift) {
            if (m_level.view()==GdmLevelPanel::View::AbsoluteDbm && m_level.ohms()<50)
                return "Diodo con SHIFT: mostrar W";
            if (m_level.active() && !m_level.relative()) return "Salir de dBm/W";
            return "Diodo con SHIFT: dBm desde DCV o ACV";
        }
        return dmmMode()=="DIODE" ? "Capacitor: medir capacitancia" : "Diodo: medir caída de tensión";
    }
    if (id == "GDM_BTN_MXMN" && m_dmmShift) return m_math.open() ? "SHIFT + MX/MN: desactivar MATH" : "SHIFT + MX/MN: abrir MATH (MX+B, 1/X, REF%)";
    if (id == "GDM_BTN_MXMN") return !m_state.dmm.minMaxActive ? "MX/MN: iniciar registro (MAX)" :
        m_peak.minimum() ? "MX/MN: seleccionar MAX; mantener 2 s para salir" :
                           "MX/MN: seleccionar MIN; mantener 2 s para salir";
    if (id=="GDM_BTN_2ND" && m_state.dmm.minMaxActive)
        return m_peak.showing() ? "2ND: volver a la lectura actual" :
               m_peak.minimum() ? "2ND: recuperar MIN" : "2ND: recuperar MAX";
    if (id == "GDM_BTN_REL") {
        if (m_dmmShift) return "REL con SHIFT: editar la referencia manual";
        return m_state.dmm.rel ? "REL: salir de la lectura relativa" : "REL: usar la lectura como referencia";
    }
    if (id == "GDM_BTN_HOLD") {
        if (m_dmmShift) return m_compare.active() ? "SHIFT + HOLD: salir de COMP" : "SHIFT + HOLD: definir HIGH y LOW";
        if (m_compare.active()) return "Comparación activa; SHIFT + HOLD para salir";
        if (m_state.dmm.hold) return "HOLD: mantenga dos segundos para salir; ↑ ↓ cambian el umbral";
        if (!lab::gdmCanHold(m_state.dmm) || m_dmmSecond || m_level.active())
            return "HOLD: requiere V, A, Ω o Hz/P, sin REL, MX/MN, niveles ni lectura dual";
        return "HOLD: retener la lectura actual";
    }
    if (id=="GDM_BTN_2ND" && m_state.dmm.hold) {
        return "2ND: el visor secundario muestra el umbral de HOLD";
    }
    if (id=="GDM_BTN_AUTO" || id=="GDM_BTN_RANGE_UP" || id=="GDM_BTN_RANGE_DN") {
        const bool up=id=="GDM_BTN_RANGE_UP", automatic=id=="GDM_BTN_AUTO";
        const QString key=automatic ? "Auto/Enter" : up ? "Range +" : "Range −";
        if (m_level.active() && !m_level.relative() && !automatic)
            return key + ": cambiar la resistencia de referencia";
        if (m_dmmSecond) return key + ": vuelva a la lectura principal con 2ND";
        if (m_state.dmm.hold && !automatic)
            return key + (up ? ": aumentar el umbral de HOLD" : ": reducir el umbral de HOLD");
        const auto mode=dmmMode();
        if (mode!="DCV" && mode!="ACV" && mode!="DCI" && mode!="ACI" && mode!="FREQ" &&
            mode!="PERIOD" && mode!="OHM" && mode!="CAP") return key + ": rango fijo en este modo";
        if (automatic) return key + (m_state.dmm.manualFullScale>0. ? ": usar rango automático" : ": fijar el rango actual");
        return key + (up ? ": subir el rango de entrada" : ": bajar el rango de entrada");
    }
    if (id == "GDM_BTN_DCV")       return "GDM-8341 DCV / DCI (con SHIFT)";
    if (id == "GDM_BTN_FREQ")      return "GDM Hz/P: frecuencia y período, rango de entrada en voltios";
    if (id=="GDM_BTN_2ND" && m_level.active())
        return m_level.relative() ? "2ND: alternar tensión y referencia dBm" : "La lectura secundaria muestra Ω";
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
    if (id == "HAN_BTN_MOD") return QString("Mod: 13 modulaciones (%1)").arg(hanModMode().toUpper());
    if (id == "HAN_BTN_SWEEP") return hanSweepOn() ? "Sweep: barrido de frecuencia activo" : "Sweep: configurar barrido lineal/log";
    if (id == "HAN_BTN_BURST") return hanBurstOn() ? "Burst: ráfaga activa (N-Cycle/Inf/Gated)" : "Burst: configurar ráfagas";
    if (id == "HAN_BTN_TRIGGER") return "Trigger: disparar ráfaga/barrido manual";
    if (id == "HAN_PORT_USB_HOST") return "Hantek USB Host frontal (Store/Recall)";
    if (id == "HAN_JACK_OUT1") return QString("Hantek BNC CH1 (50 Ω · %1)").arg(m_state.gen.on ? "ON" : "OFF");
    if (id == "HAN_JACK_OUT2") return QString("Hantek BNC CH2 (50 Ω · %1)").arg(m_state.gen2.on ? "ON" : "OFF");
    if (id=="HAN_BTN_LEFT" || id=="HAN_BTN_RIGHT") return "Mover el cursor decimal";
    if (id == "HAN_BTN_PWR") return m_state.genPower ? "Power: apagar el generador" : "Power: encender el generador";
    if (id == "HAN_BTN_KEY_DOT") return "Punto decimal: introducir una fracción";
    if (id == "HAN_BTN_KEY_SIGN") return "±: cambiar el signo del valor";
    if (id.startsWith("HAN_BTN_KEY_")) return QString("Tecla %1: introducir un dígito").arg(id.right(1));
    if (id == "GDM_JACK_MA") return "Borne 0,5 A (fusible T0.5A) · conexión física de la punta roja";
    if (id == "GDM_JACK_12A") return "Borne 10 A / MAX 12 A (shunt 0,01 Ω) · alta corriente";
    if (id == "GDM_JACK_COM") return "Borne COM (común, máx. 500 Vpk a tierra) · clic conecta/retira puntas";
    if (id == "GDM_JACK_V" && (lowJack() || highJack())) return "Mover punta roja al borne V/Ω";
    if (id == "GDM_JACK_V") {
        if (dmmProbesDetached()) return "GDM Puntas desconectadas (clic conecta)";
        return dmmProbes() ? "GDM Puntas conectadas (clic retira)" : "GDM Una punta conectada (clic retira)";
    }
    if (id == "GPE_JACK_CH1_POS") return QString("GPE Borne CH1+ (Master +): %1 V").arg(psuVout(), 0, 'f', 2);
    if (id == "GPE_JACK_CH1_NEG") return psuMode() == 1 ? "GPE Borne CH1− (COM en Serie)" : "GPE Borne CH1− (retorno Master)";
    if (id == "GPE_JACK_GND")     return "GPE Borne GND (Tierra de protección PE 0,000 V)";
    if (id == "GPE_JACK_CH2_POS") return QString("GPE Borne CH2+ (Slave): %1 V").arg(psuCh2Vout(), 0, 'f', 2);
    if (id == "GPE_JACK_CH2_NEG") return psuMode() == 1 ? "GPE Borne CH2− (salida negativa Serie −V)" : "GPE Borne CH2− (retorno Slave)";
    if (id == "GPE_KNOB_CH1_V")    return QString("GPE-2323 CH1 Voltaje: %1 V (%2; clic alterna paso)").arg(m_state.psu.voltage, 0, 'f', 2).arg(m_psuFineStep ? "fino" : "grueso");
    if (id == "GPE_KNOB_CH1_I")    return QString("GPE-2323 CH1 Corriente límite: %1 A (%2)").arg(m_state.psu.ilimit, 0, 'f', 3).arg(m_psuFineStep ? "fino" : "grueso");
    if (id == "GPE_KNOB_CH2_V")    return QString("GPE-2323 CH2 Voltaje: %1 V (%2)").arg(psuCh2Voltage(), 0, 'f', 2).arg(m_psuFineStep ? "fino" : "grueso");
    if (id == "GPE_KNOB_CH2_I")    return QString("GPE-2323 CH2 Corriente límite: %1 A (%2)").arg(psuCh2Ilimit(), 0, 'f', 3).arg(m_psuFineStep ? "fino" : "grueso");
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
    if (id == "VNA_SCREEN")        return "NanoVNA-H4 Pantalla táctil 480×320 (clic abre menús y marcadores)";
    if (id == "VNA_BTN_POWER")     return vnaFirmwareState() == "off" ? "NanoVNA-H4 Power: iniciar firmware real" : "NanoVNA-H4 Power: detener firmware real";
    if (id == "VNA_BTN_LEFT")      return "NanoVNA-H4 Jog ◀ (izquierda / anterior)";
    if (id == "VNA_BTN_PUSH")      return "NanoVNA-H4 Jog ● (menú / confirmar)";
    if (id == "VNA_BTN_RIGHT")     return "NanoVNA-H4 Jog ▶ (derecha / siguiente)";
    if (id == "VNA_JACK_CH0")      return "NanoVNA-H4 Puerto CH0 (S11 Reflexión · clic enlaza DUT del banco)";
    if (id == "VNA_JACK_CH1")      return "NanoVNA-H4 Puerto CH1 (S21 Transmisión · clic envía tabla S11/S21)";
    if (id == "SA_SCREEN")         return "tinySA Ultra Pantalla táctil 480×320 (clic abre menús y marcadores)";
    if (id == "SA_BTN_POWER")      return saFirmwareState() == "off" ? "tinySA Ultra Power: iniciar firmware real" : "tinySA Ultra Power: detener firmware real";
    if (id == "SA_BTN_LEFT")       return "tinySA Ultra Jog ◀ (izquierda / mover marcador)";
    if (id == "SA_BTN_PUSH")       return "tinySA Ultra Jog ● (menú / confirmar)";
    if (id == "SA_BTN_RIGHT")      return "tinySA Ultra Jog ▶ (derecha / mover marcador)";
    if (id == "SA_JACK_RF")        return "tinySA Ultra Conector RF IN (clic inyecta espectro FFT del banco)";
    if (id == "SA_JACK_CAL")       return "tinySA Ultra Conector CAL OUT (clic alterna salida calibrador 30 MHz)";
    return id;
}

QString LabBridge::activateControl(const QString& rawControlId, int deltaSteps) {
    return activateControlFine(rawControlId, deltaSteps, false);
}

QString LabBridge::activateControlFine(const QString& rawControlId, int deltaSteps, bool fine) {
    if (rawControlId.isEmpty()) return {};
    // Normalizar alias canónicos del plan GDS-1202B (GDS_BTN_APP, GDS_BTN_TRIG_MENU, GDS_SK_F1..F7)
    // preservando compatibilidad 100% con los IDs físicos de scene_manifest.json / PanelAreas.inc.
    QString controlId = rawControlId;
    if (controlId == "GDS_BTN_APP") controlId = "GDS_BTN_FFT";
    else if (controlId == "GDS_BTN_TRIG_MENU") controlId = "GDS_BTN_TRIG_SLOPE";
    else if (controlId == "GDS_SK_F1") controlId = "GDS_SK_COUPLING";
    else if (controlId == "GDS_SK_F2") controlId = "GDS_SK_FFT";
    else if (controlId == "GDS_SK_F3") controlId = "GDS_SK_INVERT";
    else if (controlId == "GDS_SK_F4") controlId = "GDS_SK_BWLIMIT";
    else if (controlId == "GDS_SK_F7") controlId = "GDS_SK_PROBE";
    m_lastPressedBtn = controlId;
    const int dir = (deltaSteps == 0) ? 1 : (deltaSteps > 0 ? 1 : -1);
    const int mag = std::max(1, std::abs(deltaSteps));

    // Reenvío directo de controles físicos 3D del NanoVNA-H4 (VNA_*) y tinySA Ultra (SA_*)
    if (controlId == "VNA_BTN_POWER") {
        if (vnaFirmwareState() == QLatin1String("off")) {
            startVnaFirmwareVm(18431);
            m_notice = QStringLiteral("NanoVNA-H4: iniciando firmware real STM32F303...");
        } else {
            stopVnaFirmwareVm(true);
            m_notice = QStringLiteral("NanoVNA-H4: apagado");
        }
        emit stateChanged();
        return m_notice;
    }
    if (controlId == "VNA_JACK_CH0") {
        if (m_vnaFirmware && m_vnaFirmware->isConnected()) {
            bindVnaDutFromBench();
        } else {
            m_notice = QStringLiteral("NanoVNA-H4 CH0 (S11): encienda el firmware para enlazar el DUT del banco");
            emit stateChanged();
        }
        return m_notice;
    }
    if (controlId == "VNA_JACK_CH1") {
        if (m_vnaFirmware && m_vnaFirmware->isConnected()) {
            pushBenchVnaTableToFirmware(QStringLiteral("H:0:2"), QStringLiteral("H:0:8"), QStringLiteral("H:0:14"), 10e6, 50e6);
        } else {
            m_notice = QStringLiteral("NanoVNA-H4 CH1 (S21): encienda el firmware para medir transmisión S21");
            emit stateChanged();
        }
        return m_notice;
    }
    if (controlId.startsWith("VNA_BTN_")) {
        sendVnaPress(controlId);
        return m_notice;
    }
    if (controlId == "SA_BTN_POWER") {
        if (saFirmwareState() == QLatin1String("off")) {
            startSaFirmwareVm(18435);
            m_notice = QStringLiteral("tinySA Ultra: iniciando firmware real STM32F303...");
        } else {
            stopSaFirmwareVm(true);
            m_notice = QStringLiteral("tinySA Ultra: apagado");
        }
        emit stateChanged();
        return m_notice;
    }
    if (controlId == "SA_JACK_RF") {
        if (saFirmwareLive()) {
            sendSaSpectrumFromBench();
        } else {
            m_notice = QStringLiteral("tinySA Ultra RF IN: encienda el firmware para inyectar el espectro del banco");
            emit stateChanged();
        }
        return m_notice;
    }
    if (controlId == "SA_JACK_CAL") {
        if (saFirmwareLive()) {
            static bool saCalOn = false;
            saCalOn = !saCalOn;
            executeSaShell(saCalOn ? QStringLiteral("caloutput 30") : QStringLiteral("caloutput off"), 3000);
            m_notice = saCalOn ? QStringLiteral("tinySA Ultra CAL OUT: 30 MHz ON")
                               : QStringLiteral("tinySA Ultra CAL OUT: OFF");
            emit stateChanged();
        } else {
            m_notice = QStringLiteral("tinySA Ultra CAL OUT: encienda el firmware para activar salida de calibración");
            emit stateChanged();
        }
        return m_notice;
    }
    if (controlId.startsWith("SA_") && m_fwBus) {
        if (!m_fwBus->routeControlByPrefix(controlId, deltaSteps, deltaSteps == 0)) {
            m_notice = QStringLiteral("tinySA Ultra (%1): encienda el firmware real").arg(controlId);
        } else {
            m_notice = QStringLiteral("tinySA Ultra: %1").arg(controlId);
        }
        emit stateChanged();
        return m_notice;
    }

    // Reenvío bidireccional en vivo al firmware oficial GDS-1000B cuando el puente VM está activo
    if (m_firmware && m_firmware->isConnected() && controlId.startsWith("GDS_")) {
        if (controlId == "GDS_BTN_DEFAULT" || controlId == "GDS_BTN_AUTOSET") {
            m_skipNextFwScaleSync = true;
        }
        if (controlId.startsWith("GDS_KNOB_")) {
            if (deltaSteps == 0) {
                m_firmware->sendKnobPush(controlId);
            } else {
                m_firmware->sendKnob(controlId, deltaSteps);
            }
        } else if (controlId.startsWith("GDS_BTN_") || controlId.startsWith("GDS_SK_") || controlId.startsWith("GDS_SIDE_")) {
            m_firmware->sendButton(controlId);
        }
    }

    // --- GDS-1202B Power & Hardware frontal ---
    if (controlId == "GDS_BTN_POWER") {
        m_gdsPower = !m_gdsPower;
        m_gdsPopup.clear();
        if (!m_gdsPower) {
            m_gdsAtlasOverlay = false;
            m_mathMenu = m_triggerMenu = false;
            m_state.scope.measureMenu = false;
            m_gdsModel.closeMenu();
        }
        refreshScopePanel(m_gdsPower ? "GDS-1202B encendido" : "GDS-1202B apagado");
        return m_notice;
    }
    if (controlId.startsWith("GDS_") && !m_gdsPower) {
        return "GDS-1202B OFF";
    }
    if (controlId == "GDS_TERM_PROBE_COMP") {
        m_gdsProbeCompConnected = !m_gdsProbeCompConnected;
        m_gdsPopup.clear();
        recompute(m_gdsProbeCompConnected ? "GDS Probe Comp: onda cuadrada 2 Vpp / 1 kHz conectada"
                                          : "GDS Probe Comp desconectado");
        return m_notice;
    }
    if (controlId == "GDS_TERM_GND") {
        m_gdsPopup.clear();
        refreshScopePanel("GDS GND Lug: referencia de tierra chasis 0.000 V PE");
        return m_notice;
    }
    if (controlId == "GDS_PORT_USB_HOST") {
        m_gdsUsbHostConnected = !m_gdsUsbHostConnected;
        m_gdsPopup = m_gdsUsbHostConnected ? "USB Flash Drive Ready (Save/Recall)" : "USB Flash Drive Removed";
        refreshScopePanel(m_gdsPopup);
        return m_notice;
    }
    if (controlId == "GDS_JACK_EXT_TRIG") {
        if (m_state.scope.ch1On && m_state.scope.ch2On && !m_gdsExtTrigConnected) {
            m_gdsPopup = "EXT Trigger unavailable when CH1 & CH2 are both ON (GDS-1202B)";
            refreshScopePanel(m_gdsPopup);
            return m_notice;
        }
        m_gdsExtTrigConnected = !m_gdsExtTrigConnected;
        m_gdsPopup.clear();
        if (m_gdsExtTrigConnected) {
            m_state.scope.trigSource = 3;
            m_gdsModel.settings().trigger.source = "EXT";
            recompute("GDS EXT Trigger conectado (1 MΩ // 14 pF, ±2.5 Vpk)");
        } else {
            m_state.scope.trigSource = 1;
            m_gdsModel.settings().trigger.source = "CH1";
            recompute("GDS EXT Trigger desconectado (fuente -> CH1)");
        }
        return m_notice;
    }
    auto performHardcopySave = [this]() -> QString {
        ++m_hardcopySeq;
        QDir outDir(QStringLiteral("evidencias/hardcopy"));
        outDir.mkpath(QStringLiteral("."));
        const auto& hc = m_gdsModel.settings().hardcopy;
        const bool isWfm = (hc.assign == "WAVEFORM");
        const QString ext = isWfm ? QStringLiteral("csv")
                                  : (hc.saveFormat == "BMP" ? QStringLiteral("bmp") : QStringLiteral("png"));
        const QString path = outDir.filePath(QStringLiteral("gds_hardcopy_%1.%2")
                                                 .arg(m_hardcopySeq, 4, 10, QChar('0'))
                                                 .arg(ext));
        bool ok = false;
        if (isWfm) ok = exportScopeCsv(QUrl::fromLocalFile(QFileInfo(path).absoluteFilePath()).toString());
        else ok = currentScopeImage().save(path);
        return ok ? QStringLiteral("Hardcopy guardado: %1").arg(path)
                  : QStringLiteral("Hardcopy (%1): error al escribir %2").arg(QString::fromStdString(hc.assign), path);
    };
    if (controlId == "GDS_BTN_HARDCOPY") {
        const auto fb = m_gdsModel.pressKey("hardcopy");
        m_gdsPopup = performHardcopySave();
        refreshScopePanel(m_gdsPopup.isEmpty() ? QString::fromStdString(fb.statusMessage) : m_gdsPopup);
        return m_notice;
    }
    if (controlId == "GDS_BTN_OPTION" || controlId == "GDS_BTN_SEARCH" ||
        controlId == "GDS_BTN_SEARCH_LEFT" || controlId == "GDS_BTN_SEARCH_RIGHT" ||
        controlId == "GDS_BTN_SET_CLEAR") {
        const auto fb = m_gdsModel.pressKey(controlId.toStdString());
        m_gdsPopup = QString::fromStdString(fb.popupMessage.empty() ? "Not supported for this model!" : fb.popupMessage);
        refreshScopePanel("GDS-1202B: " + m_gdsPopup);
        return m_notice;
    }

    // Trampa modal auténtica del firmware V1.32: estando en Help, solo Help sale de Help
    if (m_gdsAtlasOverlay && m_gdsModel.currentRoot() == "help" && controlId.startsWith("GDS_")) {
        const auto fb = m_gdsModel.pressKey(controlId.toStdString());
        if (controlId == "GDS_BTN_HELP") {
            m_gdsAtlasOverlay = m_gdsModel.isMenuOpen();
            m_gdsPopup.clear();
            refreshScopePanel("GDS Help cerrado");
        } else {
            m_gdsPopup = "Help: " + controlHint(controlId);
            refreshScopePanel("GDS Help (pulse Help para salir): " + controlId);
        }
        return m_notice;
    }

    // Raíces de menú manejadas por el atlas de 15 raíces (GdsMenuModel)
    if (controlId == "GDS_BTN_UTILITY" || controlId == "GDS_BTN_DISPLAY" ||
        controlId == "GDS_BTN_HELP" || controlId == "GDS_BTN_SAVE_RECALL" ||
        controlId == "GDS_BTN_ZOOM" || controlId == "GDS_BTN_PLAY_PAUSE" ||
        controlId == "GDS_BTN_REF" || controlId == "GDS_BTN_BUS" ||
        controlId == "GDS_BTN_FFT") {
        m_mathMenu = false;
        m_triggerMenu = false;
        m_state.scope.measureMenu = false;
        m_measures.closeSide();
        m_gdsPopup.clear();
        if (controlId == "GDS_BTN_PLAY_PAUSE") {
            auto& tb = m_gdsModel.settings().timebase;
            if (tb.mode != "WINDOW") tb.mode = "WINDOW";
            tb.playingZoom = !tb.playingZoom;
            if (tb.playingZoom) m_zoomPlayTimer.start();
            else m_zoomPlayTimer.stop();
            refreshScopePanel(tb.playingZoom ? QStringLiteral("GDS Zoom Play activo")
                                             : QStringLiteral("GDS Zoom Pausa"));
            return m_notice;
        }
        const std::string keyArg = (controlId == "GDS_BTN_FFT") ? "app" : controlId.toStdString();
        const auto fb = m_gdsModel.pressKey(keyArg);
        m_gdsAtlasOverlay = m_gdsModel.isMenuOpen();
        if (controlId == "GDS_BTN_ZOOM") {
            auto& tb = m_gdsModel.settings().timebase;
            if (tb.mode == "WINDOW" && tb.windowScale >= m_state.scope.sdiv) {
                tb.windowScale = std::max(1e-7, m_state.scope.sdiv * 0.2);
            }
            if (tb.mode != "WINDOW") {
                tb.playingZoom = false;
                m_zoomPlayTimer.stop();
            }
        }
        if (fb.settingsChanged) {
            m_syncingFromScpi = true;
            m_gdsModel.settings().applyToScopeState(m_state.scope);
            // GDS_BTN_FFT abre el menú APP del panel frontal y nunca debe activar FFT
            if (controlId == "GDS_BTN_FFT") m_state.scope.fftOn = false;
            recompute(QString::fromStdString(fb.statusMessage));
            m_syncingFromScpi = false;
        } else {
            refreshScopePanel(QString::fromStdString(fb.statusMessage));
        }
        return m_notice;
    }

    // Navegación de softkeys/sidekeys/variable dentro de un menú del atlas activo
    if (m_gdsAtlasOverlay && m_gdsModel.isMenuOpen() &&
        !measureMenu() && !m_mathMenu && !m_triggerMenu &&
        (controlId.startsWith("GDS_SK_") || controlId.startsWith("GDS_SIDE_") ||
         controlId == "GDS_BTN_MENU_OFF" || controlId == "GDS_BTN_SELECT" ||
         (controlId == "GDS_KNOB_VARIABLE" && m_gdsModel.isSideMenuOpen()))) {
        m_gdsPopup.clear();
        const std::string prevNode = m_gdsModel.currentNodeId();
        const std::string keyCanon = gds1202b::GdsMenuModel::canonicalKey(controlId.toStdString());
        gds1202b::ActionFeedback fb;
        if (controlId == "GDS_KNOB_VARIABLE") {
            fb = m_gdsModel.turnEncoder("variable", dir);
        } else {
            fb = m_gdsModel.pressKey(controlId.toStdString());
        }
        m_gdsAtlasOverlay = m_gdsModel.isMenuOpen();
        if (!fb.popupMessage.empty()) m_gdsPopup = QString::fromStdString(fb.popupMessage);
        if (fb.requestedTrig50) {
            return activateControl("GDS_BTN_TRIG_50", 1);
        }
        if (fb.requestedHardcopy) {
            m_gdsPopup = performHardcopySave();
        }
        // Sincronizar acciones reales de Ref R1..R4 y Save Waveform / Zoom Play
        if (prevNode.rfind("ref_", 0) == 0) {
            const int slot1 = std::clamp(m_gdsModel.settings().activeRefSlot + 1, 1, 4);
            if (keyCanon == "f5" || ((prevNode == "ref_001" || prevNode == "ref_005") && keyCanon == "side2")) {
                saveScopeReference(slot1, 1, QString("R%1").arg(slot1));
                m_gdsModel.settings().ref[static_cast<size_t>(slot1 - 1)].display = true;
            } else if ((prevNode == "ref_001" || prevNode == "ref_005") && keyCanon == "side3") {
                saveScopeReference(slot1, 2, QString("R%1").arg(slot1));
                m_gdsModel.settings().ref[static_cast<size_t>(slot1 - 1)].display = true;
            } else if ((prevNode == "ref_001" || prevNode == "ref_005") && keyCanon == "side5") {
                clearScopeReference(slot1);
            } else {
                for (int ri = 0; ri < 4; ++ri) {
                    if (m_scopeRefs[static_cast<size_t>(ri)].valid)
                        m_scopeRefs[static_cast<size_t>(ri)].visible = m_gdsModel.settings().ref[static_cast<size_t>(ri)].display;
                }
            }
        } else if (prevNode == "save_recall_002" && keyCanon == "side4") {
            const int slot1 = std::clamp(m_gdsModel.settings().activeRefSlot + 1, 1, 4);
            saveScopeReference(slot1, m_gdsModel.settings().saveSource, QString("R%1").arg(slot1));
        } else if (prevNode == "zoom_000") {
            auto& tb = m_gdsModel.settings().timebase;
            if (tb.playingZoom && tb.mode == "WINDOW") m_zoomPlayTimer.start();
            else m_zoomPlayTimer.stop();
        }
        if (fb.settingsChanged) {
            m_syncingFromScpi = true;
            m_gdsModel.settings().applyToScopeState(m_state.scope);
            recompute(QString::fromStdString(fb.statusMessage));
            m_syncingFromScpi = false;
        } else {
            refreshScopePanel(QString::fromStdString(fb.statusMessage.empty() ? "GDS menú actualizado" : fb.statusMessage));
        }
        return m_notice;
    }

    // Limpiar aviso popup ante cualquier otra tecla GDS válida
    if (controlId.startsWith("GDS_")) m_gdsPopup.clear();

    // --- GDS-1202B (Perillas 1-2-5 bidireccionales y botones) ---
    // GDS-1000B, pp. 18-19, 42, 44: only a push returns these encoders to zero.
    if (controlId == "GDS_KNOB_HPOS") {
        // Keep the full signed encoder movement. Only the bench viewport is limited.
        if (deltaSteps == 0) m_gdsModel.pushKnob("hpos");
        else m_gdsModel.turnEncoder("hpos", deltaSteps);
        m_state.scope.hPosDiv = std::clamp(m_gdsModel.settings().timebase.positionDivisions(), -4., 4.);
        recompute(deltaSteps == 0 ? QStringLiteral("GDS Push to Zero: HPOS") :
                  QString("GDS Pos Horizontal -> %1 div").arg(m_state.scope.hPosDiv, 0, 'f', 2));
        return m_notice;
    }
    if (deltaSteps == 0 && controlId.startsWith("GDS_KNOB_")) {
        auto& sc = m_state.scope;
        double* position = controlId == "GDS_KNOB_VPOS1" ? &sc.offset1Div :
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
        if (controlId == "GDS_SK_INVERT") {
            m_measures.gatingCursors = !m_measures.gatingCursors;
            m_gdsModel.settings().measure.gating = m_measures.gatingCursors ? "CURSORS" : "SCREEN";
            refreshScopePanel("Measure Gating -> " + m_measures.gatingLabel());
            return m_notice;
        }
        if (controlId == "GDS_SK_BWLIMIT") {
            m_measures.displayAll = !m_measures.displayAll;
            m_gdsModel.settings().measure.displayAll = m_measures.displayAll;
            if (m_measures.displayAll) m_measures.closeSide();
            refreshScopePanel(m_measures.displayAll ? QStringLiteral("Measure: Display All ON (36 ítems)")
                                                    : QStringLiteral("Measure: Display All OFF"));
            return m_notice;
        }
        if (controlId == "GDS_SK_F5") {
            m_measures.highLowMode = (m_measures.highLowMode + 1) % 3;
            m_gdsModel.settings().measure.highLowMethod = m_measures.toMeasureSettings().highLowMethod;
            refreshScopePanel("Measure High-Low -> " + m_measures.highLowLabel());
            return m_notice;
        }
        if (controlId == "GDS_SK_F6") {
            m_measures.statisticsOn = !m_measures.statisticsOn;
            m_gdsModel.settings().measure.statisticsOn = m_measures.statisticsOn;
            if (m_measures.statisticsOn) {
                m_measures.resetStats();
                m_measures.updateStatistics(m_state.scope, displayScopeOutput());
            }
            refreshScopePanel(m_measures.statisticsOn ? QStringLiteral("Measure: Statistics ON")
                                                      : QStringLiteral("Measure: Statistics OFF"));
            return m_notice;
        }
        if (controlId == "GDS_SK_PROBE") {
            m_measures.refLevelPreset = 1 - m_measures.refLevelPreset;
            const auto ms = m_measures.toMeasureSettings();
            m_gdsModel.settings().measure.refHighPct = ms.refHighPct;
            m_gdsModel.settings().measure.refMidPct = ms.refMidPct;
            m_gdsModel.settings().measure.refLowPct = ms.refLowPct;
            refreshScopePanel("Measure Ref Levels -> " + m_measures.refLevelsLabel());
            return m_notice;
        }
        if (controlId.startsWith("GDS_SIDE_") ||
            controlId == "GDS_KNOB_VARIABLE" || controlId == "GDS_BTN_SELECT") {
            if (controlId == "GDS_KNOB_VARIABLE") refreshScopePanel(m_measures.rotate(dir));
            else if (controlId == "GDS_BTN_SELECT") {
                const QString m = m_measures.confirm();
                if (m_measures.statisticsOn) m_measures.updateStatistics(m_state.scope, displayScopeOutput());
                refreshScopePanel(m);
            }
            else refreshScopePanel(m_measures.side(controlId.right(1).toInt()));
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
        m_gdsAtlasOverlay=false;
        m_triggerMenu=false;
        sc.measureMenu=false;
        if (m_mathMenu) { sc.mathMode=0; sc.fftOn=false; m_gdsModel.closeMenu(); }
        else { m_gdsModel.pressKey("math"); }
        m_mathMenu=!m_mathMenu; m_mathAdjust=0;
        recompute(m_mathMenu?"MATH: seleccione Math, FFT o Adv Math abajo":"MATH apagado");
        return m_notice;
    }
    if (m_mathMenu && (controlId.startsWith("GDS_SK_") || controlId.startsWith("GDS_SIDE_") ||
                     (controlId=="GDS_KNOB_VARIABLE" && m_mathAdjust))) {
        auto& sc=m_state.scope;
        if (controlId=="GDS_SK_COUPLING") {
            sc.fftOn=false;
            if (!sc.mathMode) sc.mathMode=2;
            m_gdsModel.settings().math.type = "DUAL";
            m_mathAdjust=0;
        } else if (controlId=="GDS_SK_FFT") {
            sc.fftOn=true; sc.mathMode=0;
            m_gdsModel.settings().math.type = "FFT";
            m_mathAdjust=0;
        } else if (controlId=="GDS_SK_INVERT") {
            sc.fftOn=false;
            if (!sc.mathMode) sc.mathMode=1;
            m_gdsModel.settings().math.type = "ADVANCED";
            m_mathAdjust=0;
        } else if (sc.fftOn) {
            if (controlId=="GDS_SIDE_1") {
                sc.fftSource = (sc.fftSource == 1) ? 2 : 1;
                m_gdsModel.settings().math.fftSource = (sc.fftSource == 2) ? "CH2" : "CH1";
            } else if (controlId=="GDS_SIDE_2") {
                sc.fftWindow = (sc.fftWindow + 1) % 4;
                static constexpr const char* kWin[4] = {"HANNING", "HAMMING", "BLACKMAN", "RECTANGULAR"};
                m_gdsModel.settings().math.fftWindow = kWin[sc.fftWindow];
            } else if (controlId=="GDS_SIDE_3") {
                sc.fftLinear = !sc.fftLinear;
                m_gdsModel.settings().math.fftMag = sc.fftLinear ? "LINEAR" : "DB";
            }
        } else if (sc.mathMode) {
            if (controlId=="GDS_SIDE_1") sc.mathA=3-sc.mathA;
            if (controlId=="GDS_SIDE_2") sc.mathMode=(sc.mathMode % 4) + 1; // − → + → × → ÷ → −
            if (controlId=="GDS_SIDE_3") sc.mathB=3-sc.mathB;
            if (controlId=="GDS_SIDE_4") m_mathAdjust=1;
            if (controlId=="GDS_SIDE_5") m_mathAdjust=2;
            if (controlId=="GDS_KNOB_VARIABLE" && m_mathAdjust==1)
                sc.mathY=std::clamp(sc.mathY+dir*.25,-12.,12.);
            if (controlId=="GDS_KNOB_VARIABLE" && m_mathAdjust==2)
                sc.mathVdiv=kScopeVdivSteps[std::clamp(nearestStepIndex(sc.mathVdiv,kScopeVdivSteps,11)+dir,0,10)];
        }
        static constexpr const char* kWinLbl[4] = {"Hanning", "Hamming", "Blackman", "Rect"};
        recompute(sc.fftOn
                  ? QString("FFT CH%1 · %2 · %3").arg(sc.fftSource).arg(kWinLbl[std::clamp(sc.fftWindow,0,3)]).arg(sc.fftLinear ? "Vrms" : "dB")
                  : (m_mathAdjust ? "MATH: ajuste con VARIABLE" : "MATH de canales de voltaje"));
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
        const double scaleV = (m_state.scope.trigSource == 2) ? m_state.scope.vdiv2
                            : (m_state.scope.trigSource == 3) ? 0.4 : m_state.scope.vdiv1;
        m_state.scope.trigLevel = std::max(-20.0, std::min(20.0, m_state.scope.trigLevel + dir * 0.25 * std::max(0.2, scaleV)));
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
    if (controlId == "GDS_KNOB_VARIABLE") {
        if (m_state.scope.cursorsOn) {
            auto& c=m_gdsModel.settings().cursor;
            if (m_gdsModel.currentRoot()=="cursor") m_gdsModel.turnEncoder("variable",deltaSteps);
            else c.moveSelected(deltaSteps);
            m_state.scope.cx1Div=c.h1Div; m_state.scope.cx2Div=c.h2Div;
            m_state.scope.cy1Div=c.v1Div; m_state.scope.cy2Div=c.v2Div;
            refreshScopeCursors(controlHint(controlId));
        } else {
            m_state.scope.trigLevel = std::max(-20.0, std::min(20.0, m_state.scope.trigLevel + dir * 0.05 * std::max(0.2, m_state.scope.vdiv1)));
            recompute(QString("GDS Trigger Fino -> %1 V").arg(m_state.scope.trigLevel, 0, 'f', 3));
        }
        return m_notice;
    }
    if (controlId == "GDS_BTN_AUTOSET")  { m_gdsAtlasOverlay = false; toggleScopeFlag("autoset"); return m_notice; }
    if (controlId == "GDS_BTN_RUNSTOP")  { toggleScopeFlag("run"); return m_notice; }
    if (controlId == "GDS_BTN_SINGLE")   { toggleScopeFlag("single"); return m_notice; }
    if (controlId == "GDS_BTN_DEFAULT")  { m_gdsAtlasOverlay = false; toggleScopeFlag("default"); return m_notice; }
    if (controlId == "GDS_BTN_MEASURE")  {
        m_gdsAtlasOverlay = false;
        toggleScopeFlag("menu");
        if (m_state.scope.measureMenu) m_gdsModel.pressKey("measure");
        else m_gdsModel.closeMenu();
        return m_notice;
    }
    if (controlId=="GDS_BTN_CURSOR") {
        m_mathMenu=m_triggerMenu=m_state.scope.measureMenu=false;
        m_measures.closeSide();
        if (!m_gdsModel.isAtlasLoaded()) {
            toggleScopeFlag("cursors");
            return m_notice;
        }
        m_gdsModel.pressKey("cursor");
        const auto& c=m_gdsModel.settings().cursor;
        auto& sc=m_state.scope;
        sc.cursorsOn=c.mode!="OFF";
        if (sc.cursorsOn) sc.cursorMode=c.mode;
        m_gdsAtlasOverlay=m_gdsModel.isMenuOpen();
        // Settle the softkeys before painting, including the final OFF frame.
        refreshScopeCursors("GDS Cursor: "+QString::fromStdString(c.mode));
        return m_notice;
    }
    if (controlId == "GDS_BTN_ACQUIRE")  {
        // Primer clic conmuta Sample (0) -> High-Res (3) para compatibilidad directa, luego Peak (1) -> Avg (2) -> Sample (0)
        static const int kNextAcq[4] = {3, 2, 0, 1};
        m_state.scope.acqMode = kNextAcq[std::clamp(m_state.scope.acqMode, 0, 3)];
        m_state.scope.highResAcq = (m_state.scope.acqMode == 3);
        m_mathMenu = m_triggerMenu = false;
        m_state.scope.measureMenu = false;
        m_gdsModel.pressKey("acquire");
        m_gdsAtlasOverlay = m_gdsModel.isMenuOpen();
        static const char* kAcqNames[4] = {"Sample", "Peak Detect", "Average", "High-Res"};
        recompute(QString("GDS Adquisición -> %1").arg(kAcqNames[m_state.scope.acqMode]));
        return m_notice;
    }
    if (controlId == "GDS_BTN_CH1")      {
        m_gdsAtlasOverlay = false;
        if (m_state.scope.ch1On && m_gdsActiveChannel != 1) {
            m_gdsActiveChannel = 1;
            if (m_gdsModel.currentRoot() != "ch1") m_gdsModel.pressKey("ch1");
            refreshScopePanel(QStringLiteral("GDS CH1 seleccionado (menú CH1)"));
        } else {
            m_gdsActiveChannel = 1;
            toggleScopeFlag("ch1");
            m_gdsModel.settings().ch[0].display = m_state.scope.ch1On;
            if (m_state.scope.ch1On) {
                if (m_gdsModel.currentRoot() != "ch1") m_gdsModel.pressKey("ch1");
            } else if (m_gdsModel.currentRoot() == "ch1") {
                m_gdsModel.closeMenu();
            }
        }
        return m_notice;
    }
    if (controlId == "GDS_BTN_CH2")      {
        m_gdsAtlasOverlay = false;
        if (m_state.scope.ch2On && m_gdsActiveChannel != 2) {
            m_gdsActiveChannel = 2;
            if (m_gdsModel.currentRoot() != "ch2") m_gdsModel.pressKey("ch2");
            refreshScopePanel(QStringLiteral("GDS CH2 seleccionado (menú CH2)"));
        } else {
            m_gdsActiveChannel = 2;
            toggleScopeFlag("ch2");
            m_gdsModel.settings().ch[1].display = m_state.scope.ch2On;
            if (m_state.scope.ch2On) {
                if (m_gdsModel.currentRoot() != "ch2") m_gdsModel.pressKey("ch2");
            } else if (m_gdsModel.currentRoot() == "ch2") {
                m_gdsModel.closeMenu();
            }
        }
        return m_notice;
    }
    if (controlId == "GDS_BTN_TRIG_SLOPE") {
        m_gdsAtlasOverlay = false; m_mathMenu=false; m_triggerMenu = !m_triggerMenu;
        if (m_triggerMenu) m_gdsModel.pressKey("trigger");
        else m_gdsModel.closeMenu();
        recompute("Trigger"); return m_notice;
    }
    if (controlId == "GDS_BTN_MENU_OFF") {
        m_gdsAtlasOverlay = false; m_gdsModel.closeMenu();
        m_mathMenu=false; m_triggerMenu = false; m_state.scope.measureMenu = false;
        recompute("GDS: menú cerrado"); return m_notice;
    }

    if (m_triggerMenu && controlId.startsWith("GDS_SK_")) {
        auto& tr = m_gdsModel.settings().trigger;
        if (controlId == "GDS_SK_COUPLING") {
            // F1: Source (preserva compatibilidad con pruebas existentes que rotan fuente en F1)
            const bool dualOn = m_state.scope.ch1On && m_state.scope.ch2On;
            if (tr.source == "CH1") { m_state.scope.trigSource = 2; tr.source = "CH2"; }
            else if (tr.source == "CH2" && !dualOn) { m_state.scope.trigSource = 3; tr.source = "EXT"; }
            else if (tr.source == "EXT") { m_state.scope.trigSource = 4; tr.source = "LINE"; }
            else { m_state.scope.trigSource = 1; tr.source = "CH1"; }
        } else if (controlId == "GDS_SK_FFT") {
            // F2: Trigger Type (EDGE -> DELAY -> PULSE -> VIDEO)
            static constexpr const char* kTypes[4] = {"EDGE", "DELAY", "PULSE", "VIDEO"};
            int idx = 0;
            for (int i = 0; i < 4; ++i) if (tr.type == kTypes[i]) idx = i;
            tr.type = kTypes[(idx + 1) % 4];
        } else if (controlId == "GDS_SK_INVERT") {
            // F3: Slope (Rising -> Falling -> Either)
            m_state.scope.trigSlope = (m_state.scope.trigSlope + 1) % 3;
            tr.edgeSlope = (m_state.scope.trigSlope == 1) ? "FALL" : (m_state.scope.trigSlope == 2 ? "EITHER" : "RISE");
        } else if (controlId == "GDS_SK_BWLIMIT") {
            // F4: Mode (Auto / Normal)
            m_state.scope.trigMode = 1 - m_state.scope.trigMode;
            tr.mode = (m_state.scope.trigMode == 1) ? "NORMAL" : "AUTO";
        } else if (controlId == "GDS_SK_F5") {
            // F5: Trigger Coupling (DC -> AC -> HFR -> LFR -> NoiseRej)
            m_state.scope.trigCoupling = (m_state.scope.trigCoupling + 1) % 5;
            static constexpr const char* kCpl[5] = {"DC", "AC", "HFR", "LFR", "DC"};
            tr.couple = kCpl[m_state.scope.trigCoupling];
            tr.noiseReject = (m_state.scope.trigCoupling == 4);
        } else if (controlId == "GDS_SK_F6") {
            // F6: Holdoff (4ns -> 100ns -> 1us -> 10us -> 1ms)
            static constexpr double kHold[5] = {4e-9, 1e-7, 1e-6, 1e-5, 1e-3};
            int idx = 0;
            for (int i = 0; i < 5; ++i) if (std::fabs(m_state.scope.trigHoldoffS - kHold[i]) < kHold[i] * 0.25) idx = i;
            m_state.scope.trigHoldoffS = kHold[(idx + 1) % 5];
            tr.holdoffS = m_state.scope.trigHoldoffS;
        } else if (controlId == "GDS_SK_PROBE") {
            // F7: Level preset (50% -> TTL 1.4V -> ECL -1.3V)
            if (std::fabs(m_state.scope.trigLevel - 1.4) < 0.05) {
                m_state.scope.trigLevel = -1.3;
                tr.levelHighV = -1.3;
                recompute("GDS Trigger Level -> ECL (-1.30 V)");
                return m_notice;
            } else if (std::fabs(m_state.scope.trigLevel + 1.3) < 0.05) {
                return activateControl("GDS_BTN_TRIG_50", 1);
            } else {
                m_state.scope.trigLevel = 1.4;
                tr.levelHighV = 1.4;
                recompute("GDS Trigger Level -> TTL (1.40 V)");
                return m_notice;
            }
        }
        recompute(QString("GDS Trigger: %1 · %2 · %3").arg(QString::fromStdString(tr.type),
                  QString::fromStdString(tr.source), QString::fromStdString(tr.edgeSlope)));
        return m_notice;
    }
    if (controlId == "GDS_BTN_TRIG_50")  {
        const auto& source=m_gdsModel.settings().trigger.source;
        if (source!="CH1" && source!="CH2") {
            refreshScopePanel("Trigger 50 %: fuente sin traza de entrada");
            return m_notice;
        }
        const auto& held = displayScopeOutput();
        const bool second = m_state.scope.trigSource == 2;
        const auto& acq = second ? held.ch2Acq : held.ch1Acq;
        if (acq.samples.empty() || !(second ? held.ch2Connected : held.ch1Connected) ||
            !(second ? m_state.scope.ch2On : m_state.scope.ch1On) ||
            (second ? m_state.scope.coupling2 : m_state.scope.coupling1)==2) {
            refreshScopePanel("Trigger 50 %: fuente desconectada, apagada o a GND");
            return m_notice;
        }
        const bool inverted = second ? m_state.scope.invert2 : m_state.scope.invert1;
        // Trigger comparisons use the input before display inversion (lab_circuit.cpp).
        m_state.scope.trigLevel = (acq.stats.vmax + acq.stats.vmin) * (inverted ? -.5 : .5);
        recompute(QString("GDS Trigger 50 % -> %1 V").arg(m_state.scope.trigLevel, 0, 'f', 2));
        return m_notice;
    }
    if (controlId == "GDS_BTN_TRIG_FORCE") { m_forceTrigger = true; recompute("GDS Force-Trig"); return m_notice; }
    if (controlId == "GDS_SK_COUPLING")  {
        if (m_gdsActiveChannel == 2) cycleScopeCoupling2();
        else cycleScopeCoupling();
        return m_notice;
    }
    if (controlId == "GDS_SK_INVERT")    {
        if (m_gdsActiveChannel == 2) toggleScopeInvert2();
        else toggleScopeFlag("invert");
        return m_notice;
    }
    if (controlId == "GDS_SK_BWLIMIT")   {
        const int chIdx = (m_gdsActiveChannel == 2) ? 1 : 0;
        auto& bw = m_gdsModel.settings().ch[static_cast<size_t>(chIdx)].bwLimit;
        if (bw == "FULL") bw = "20MHz";
        else if (bw == "20MHz") bw = "100MHz";
        else bw = "FULL";
        const double bwHz = (bw == "20MHz") ? 20e6 : (bw == "100MHz" ? 100e6 : 200e6);
        if (chIdx == 0) {
            m_state.scope.bwLimit = (bw != "FULL");
            m_state.scope.bwLimit1Hz = bwHz;
        } else {
            m_state.scope.bwLimit2Hz = bwHz;
        }
        recompute(QString("GDS CH%1 Bandwidth -> %2").arg(chIdx + 1).arg(QString::fromStdString(bw)));
        return m_notice;
    }
    if (controlId == "GDS_SK_F5")        {
        const int chIdx = (m_gdsActiveChannel == 2) ? 1 : 0;
        auto& exp = m_gdsModel.settings().ch[static_cast<size_t>(chIdx)].expand;
        exp = (exp == "GROUND") ? "CENTER" : "GROUND";
        refreshScopePanel(QString("GDS CH%1 Expand -> %2").arg(chIdx + 1).arg(QString::fromStdString(exp)));
        return m_notice;
    }
    if (controlId == "GDS_SK_F6")        {
        if (m_gdsActiveChannel == 2) {
            m_state.scope.offset2Div = 0.0;
            recompute("GDS CH2 Position -> 0.00 V");
        } else {
            m_state.scope.offset1Div = 0.0;
            recompute("GDS CH1 Position -> 0.00 V");
        }
        return m_notice;
    }
    if (controlId == "GDS_SK_FFT")       {
        refreshScopePanel(QString("GDS CH%1 Impedance: 1 MOhm (fija en GDS-1202B)").arg(m_gdsActiveChannel));
        return m_notice;
    }
    if (controlId == "GDS_SK_PROBE" || controlId == "GDS_JACK_CH1") {
        QString next = (m_state.scope.probe1 == "off") ? "1x" : (m_state.scope.probe1 == "1x" ? "10x" : (m_state.scope.probe1 == "10x" ? "bnc" : "off"));
        if (controlId == "GDS_SK_PROBE") {
            if (m_gdsActiveChannel == 2) {
                const int nextAttn = (m_state.scope.screenAttn2 == 1) ? 10 : (m_state.scope.screenAttn2 == 10 ? 100 : 1);
                setScreenAttn2(nextAttn);
            } else {
                const int nextAttn = (m_state.scope.screenAttn1 == 1) ? 10 : 1;
                setScreenAttn(nextAttn);
            }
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
    if (controlId == "GDM_BTN_POWER") {
        toggleDmmPower();
        return m_notice;
    }
    if (controlId.startsWith("GDM_") && !m_dmmPower) return "GDM-8341 OFF";
    if (controlId == "GDM_BTN_MENU") {
        if (m_dmmShift) {
            m_dmmShift = false;
            refreshDmmPanel("GDM-8341: USB STO disponible solo en el modelo GDM-8342");
            return m_notice;
        }
        toggleDmmMenu();
        return m_notice;
    }
    if (m_dmmMenu.open() && controlId.startsWith("GDM_BTN_")) {
        m_dmmShift = false;
        if (controlId == "GDM_BTN_SHIFT") {
            m_dmmMenu.exitLevel();
        } else if (controlId == "GDM_BTN_AUTO") {
            m_dmmMenu.enter(m_state.dmm);
        } else if (controlId == "GDM_BTN_LEFT" || controlId == "GDM_BTN_RIGHT") {
            m_dmmMenu.moveHorizontal(controlId == "GDM_BTN_LEFT" ? -1 : 1, m_state.dmm);
        } else if (controlId == "GDM_BTN_RANGE_UP" || controlId == "GDM_BTN_RANGE_DN") {
            m_dmmMenu.moveVertical(controlId == "GDM_BTN_RANGE_UP" ? 1 : -1, m_state.dmm);
        } else {
            refreshDmmPanel("GDM MENU: use ↑↓/◁▷ para navegar, Enter confirmar, SHIFT salir");
            return m_notice;
        }
        if (m_dmmMenu.factoryResetPending()) {
            m_dmmMenu.clearFactoryResetFlag();
            const std::string pR = m_state.dmm.probeR, pB = m_state.dmm.probeB;
            const bool f1 = m_state.dmm.fuseOpen, f2 = m_state.dmm.fuse12AOpen;
            const bool lj = m_state.dmm.lowJack, hj = m_state.dmm.highJack;
            m_state.dmm = lab::DmmState{};
            m_state.dmm.probeR = pR; m_state.dmm.probeB = pB;
            m_state.dmm.fuseOpen = f1; m_state.dmm.fuse12AOpen = f2;
            m_state.dmm.lowJack = lj; m_state.dmm.highJack = hj;
            m_peak.clearPanel(); m_reference = {}; m_compare.reset(); m_math.reset();
            m_level = {}; m_dmmSecond = false; m_dmmTrigFrozen = false;
            recompute("GDM-8341: configuración de fábrica restaurada");
            return m_notice;
        }
        if (const auto req = m_dmmMenu.requestedModeSwitch(); !req.empty()) {
            m_dmmMenu.clearRequestedModeSwitch();
            setDmmMode(QString::fromStdString(req));
            return m_notice;
        }
        recompute(QString::fromStdString(m_dmmMenu.statusSummary(m_state.dmm)));
        return m_notice;
    }
    if (controlId == "GDM_BTN_TRIG") {
        if (m_dmmShift) {
            m_dmmShift = false;
            m_state.dmm.trigExt = !m_state.dmm.trigExt;
            m_dmmTrigFrozen = m_state.dmm.trigExt;
            if (m_dmmTrigFrozen) m_dmmTrigSnapshot = m_output.dmmMain;
            recompute(m_state.dmm.trigExt ? "GDM TRIG: modo EXT (pulse TRIG para adquirir muestra)"
                                          : "GDM TRIG: modo INT (disparo continuo)");
            return m_notice;
        }
        triggerDmmNow();
        return m_notice;
    }
    if ((m_math.selecting() || m_math.editing()) && controlId.startsWith("GDM_BTN_")) {
        if (controlId == "GDM_BTN_SHIFT") {
            m_math.reset();
            m_dmmShift = false;
            refreshDmmPanel("GDM: MATH cancelado");
        } else if (controlId == "GDM_BTN_AUTO") {
            const bool ok = m_math.enter(m_state.dmm, m_output.dmmMain, m_output.dmmConnected);
            if (!ok) refreshDmmPanel("GDM MATH: valor inválido o entrada desconectada");
            else if (m_math.editing())
                refreshDmmPanel(QString("GDM MATH: edite %1 · ◁▷ elegir, ↑↓ ajustar, 2ND ±, Enter confirmar")
                                .arg(QString::fromLatin1(m_math.auxWord())));
            else
                refreshDmmPanel(QString("GDM MATH activo (%1) · SHIFT + MX/MN para salir")
                                .arg(QString::fromLatin1(m_math.auxWord())));
        } else if (controlId == "GDM_BTN_2ND" && m_math.editing()) {
            m_math.toggleSign();
            refreshDmmPanel("GDM MATH: signo cambiado (+/-)");
        } else if (controlId == "GDM_BTN_LEFT" || controlId == "GDM_BTN_RIGHT") {
            const int step = (controlId == "GDM_BTN_LEFT") ? -1 : 1;
            if (m_math.selecting()) {
                m_math.stepMode(step);
                refreshDmmPanel(QString("GDM MATH: %1 · Enter para configurar")
                                .arg(QString::fromLatin1(m_math.auxWord())));
            } else {
                m_math.move(step);
                refreshDmmPanel(m_math.selected() == 5 ? "GDM MATH: punto decimal"
                                : QString("GDM MATH: dígito %1").arg(m_math.selected() + 1));
            }
        } else if (controlId == "GDM_BTN_RANGE_UP" || controlId == "GDM_BTN_RANGE_DN") {
            const int step = (controlId == "GDM_BTN_RANGE_UP") ? 1 : -1;
            if (m_math.selecting()) {
                m_math.stepMode(step);
                refreshDmmPanel(QString("GDM MATH: %1 · Enter para configurar")
                                .arg(QString::fromLatin1(m_math.auxWord())));
            } else {
                m_math.change(step);
                refreshDmmPanel(m_math.selected() == 5 ? "GDM MATH: posición decimal"
                                : QString("GDM MATH: dígito %1").arg(m_math.selected() + 1));
            }
        } else {
            refreshDmmPanel("GDM MATH: confirme con Enter o cancele con SHIFT/Exit");
        }
        return m_notice;
    }
    if (m_compare.editing() && controlId.startsWith("GDM_BTN_")) {
        if (controlId=="GDM_BTN_SHIFT") {
            m_compare.reset();
            m_dmmShift=false;
            refreshDmmPanel("GDM: límites de comparación descartados");
        } else if (controlId=="GDM_BTN_AUTO") {
            const bool ok=m_compare.enter(m_state.dmm,m_output.dmmMain,m_output.dmmConnected);
            refreshDmmPanel(!ok ? "GDM: verifique la entrada y que LOW no supere HIGH" :
                            m_compare.editing() ? "GDM: edite el límite LOW y pulse Enter" :
                                                  "GDM: COMP activo; SHIFT + HOLD para salir");
        } else if (controlId=="GDM_BTN_2ND") {
            m_compare.toggleSign();
            refreshDmmPanel("GDM COMP: signo cambiado (+/-)");
        } else if (controlId=="GDM_BTN_LEFT" || controlId=="GDM_BTN_RIGHT" ||
                   controlId=="GDM_BTN_RANGE_UP" || controlId=="GDM_BTN_RANGE_DN") {
            if (controlId=="GDM_BTN_LEFT" || controlId=="GDM_BTN_RIGHT")
                m_compare.move(controlId=="GDM_BTN_LEFT" ? -1 : 1);
            else m_compare.change(controlId=="GDM_BTN_RANGE_UP" ? 1 : -1);
            refreshDmmPanel(m_compare.editor().selected()==5 ? "GDM: posición decimal del límite" :
                             QString("GDM: dígito %1 del límite").arg(m_compare.editor().selected()+1));
        } else refreshDmmPanel("GDM: confirme el límite con Enter o cancele con SHIFT/Exit");
        return m_notice;
    }
    if (m_compare.active() && (controlId=="GDM_BTN_2ND" || controlId=="GDM_BTN_REL" ||
        controlId=="GDM_BTN_MXMN" || controlId=="GDM_BTN_LEFT" ||
        controlId=="GDM_BTN_RIGHT" || (controlId=="GDM_BTN_HOLD" && !m_dmmShift) ||
        ((controlId=="GDM_BTN_OHM" || controlId=="GDM_BTN_DIODE") && m_dmmShift))) {
        m_dmmShift=false;
        refreshDmmPanel("GDM: salga de COMP con SHIFT + HOLD antes de otra función avanzada");
        return m_notice;
    }
    if (m_reference.editing() && controlId.startsWith("GDM_BTN_")) {
        if (controlId=="GDM_BTN_SHIFT") {
            m_reference.cancel();
            refreshDmmPanel("GDM: referencia sin cambios");
            return m_notice;
        }
        if (controlId=="GDM_BTN_AUTO") {
            if (m_reference.commit(m_state.dmm,m_output.dmmConnected)) {
                recompute("GDM: referencia relativa guardada");
            } else refreshDmmPanel("GDM: verifique conexión y lectura; SHIFT para salir");
            return m_notice;
        }
        if (controlId=="GDM_BTN_2ND") {
            m_reference.toggleSign();
            refreshDmmPanel("GDM REL#: signo cambiado (+/-)");
            return m_notice;
        }
        if (controlId=="GDM_BTN_LEFT" || controlId=="GDM_BTN_RIGHT") {
            m_reference.move(controlId=="GDM_BTN_LEFT" ? -1 : 1);
        } else if (controlId=="GDM_BTN_RANGE_UP" || controlId=="GDM_BTN_RANGE_DN") {
            m_reference.change(controlId=="GDM_BTN_RANGE_UP" ? 1 : -1);
        } else {
            refreshDmmPanel("GDM: confirme con Enter o cancele con SHIFT/Exit");
            return m_notice;
        }
        refreshDmmPanel(m_reference.selected()==5 ? "GDM: mover punto decimal" :
                          QString("GDM: dígito %1 de la referencia").arg(m_reference.selected()+1));
        return m_notice;
    }
    if (controlId=="GDM_BTN_LEFT" || controlId=="GDM_BTN_RIGHT") {
        m_dmmShift=false;
        const int dirRate = (controlId == "GDM_BTN_RIGHT") ? 1 : -1;
        static constexpr char kRates[3] = {'S', 'M', 'F'};
        int idx = 1;
        for (int i = 0; i < 3; ++i) if (m_state.dmm.detRate == kRates[i]) idx = i;
        m_state.dmm.detRate = kRates[(idx + (dirRate > 0 ? 1 : 2)) % 3];
        const QString rLabel = (m_state.dmm.detRate == 'S') ? "Slow (2.5 rdg/s)"
                             : (m_state.dmm.detRate == 'F' ? "Fast (40 rdg/s)" : "Medium (10 rdg/s)");
        recompute("GDM tasa de lectura -> " + rLabel);
        return m_notice;
    }
    if (controlId == "GDM_BTN_SHIFT") { m_dmmShift = !m_dmmShift; refreshDmmPanel("SHIFT"); return m_notice; }
    if (controlId == "GDM_BTN_2ND" && m_dmmShift) {
        m_dmmShift = false;
        m_state.dmm.remoteMode = false;
        refreshDmmPanel("GDM LOCAL: control devuelto al panel frontal");
        return m_notice;
    }
    if (m_state.dmm.rel && controlId=="GDM_BTN_2ND") {
        m_dmmShift=false;
        m_reference.show(!m_reference.showing());
        refreshDmmPanel(m_reference.showing() ? "GDM: referencia REL" : "GDM: diferencia de lectura");
        return m_notice;
    }
    if (controlId=="GDM_BTN_MXMN") {
        const bool modifier=m_dmmShift;
        m_dmmShift=false;
        if (modifier) {
            toggleDmmMath();
            return m_notice;
        }
        if (m_math.open()) {
            refreshDmmPanel("GDM: salga de MATH con SHIFT + MX/MN antes de usar MX/MN");
            return m_notice;
        }
        if (m_dmmSecond || m_level.active() ||
            !m_peak.press(m_state.dmm,m_output.dmmMain,m_output.dmmConnected)) {
            refreshDmmPanel("GDM: MX/MN necesita una lectura válida V, A, Ω, F o Hz/P sin dual, HOLD, REL ni niveles");
        } else {
            refreshDmmPanel(m_peak.minimum() ? "GDM: MIN, pulse 2ND para consultar" :
                                               "GDM: MAX, pulse 2ND para consultar");
        }
        return m_notice;
    }
    if (m_state.dmm.minMaxActive && controlId=="GDM_BTN_2ND") {
        m_dmmShift=false;
        m_peak.show(!m_peak.showing());
        refreshDmmPanel(!m_peak.showing() ? "GDM: lectura actual" :
                   m_peak.minimum() ? "GDM: MIN registrado" : "GDM: MAX registrado");
        return m_notice;
    }
    if (m_level.active() && controlId=="GDM_BTN_2ND") {
        m_dmmShift=false;
        m_level.showReference(!m_level.showingRef());
        refreshDmmPanel(m_level.showingRef() ? "GDM: referencia dBm" :
                  m_level.relative() ? "GDM: tensión medida" : "GDM: referencia en ohmios");
        return m_notice;
    }
    if (m_level.active() && !m_level.relative() &&
        (controlId=="GDM_BTN_RANGE_UP" || controlId=="GDM_BTN_RANGE_DN")) {
        m_dmmShift=false;
        m_level.step(controlId=="GDM_BTN_RANGE_UP" ? 1 : -1);
        refreshDmmPanel(QString("GDM: referencia %1 Ω").arg(m_level.ohms()));
        return m_notice;
    }
    if (m_state.dmm.hold && controlId=="GDM_BTN_2ND") {
        m_dmmShift=false;
        refreshDmmPanel("GDM: mantenga HOLD dos segundos para liberar el visor secundario");
        return m_notice;
    }
    if (controlId == "GDM_BTN_2ND") { m_dmmSecond = !m_dmmSecond; recompute("GDM: lectura secundaria"); return m_notice; }
    if (m_dmmSecond && (controlId == "GDM_BTN_DCV" || controlId == "GDM_BTN_ACV" ||
            controlId == "GDM_BTN_FREQ" || controlId == "GDM_BTN_OHM" || controlId == "GDM_BTN_DIODE" ||
            controlId == "GDM_BTN_RANGE_UP" || controlId == "GDM_BTN_RANGE_DN" || controlId == "GDM_BTN_AUTO")) {
        QString key = controlId.mid(8);
        const bool shiftActive = m_dmmShift;
        m_dmmShift = false;
        if (key == "DCV" && shiftActive) key = "DCI";
        else if (key == "ACV" && shiftActive) key = "ACI";
        else if (key == "FREQ" && m_state.dmm.secondary == "FREQ") key = "PERIOD";
        const auto main = dmmMode();
        const bool ok =
            (main == "ACV" && (key == "DCV" || key == "ACV" || key == "FREQ" || key == "PERIOD")) ||
            (main == "DCV" && (key == "ACV" || key == "DCV")) ||
            ((main == "FREQ" || main == "PERIOD") && (key == "ACV" || key == "ACI" || key == "FREQ" || key == "PERIOD")) ||
            (main == "DCI" && (key == "ACI" || key == "DCI")) ||
            (main == "ACI" && (key == "DCI" || key == "ACI" || key == "FREQ" || key == "PERIOD")) ||
            (main == "OHM" && key == "OHM") ||
            (main == "DCACV" && (key == "DCV" || key == "ACV")) ||
            (main == "DCACI" && (key == "DCI" || key == "ACI"));
        if (ok) {
            m_state.dmm.secondary = key.toStdString();
            m_state.dmm.hold = false;
            recompute(QString("GDM 2ND: %1").arg(key));
        } else {
            refreshDmmPanel(QString("GDM 2ND: par %1 + %2 no permitido según tabla del manual; pulse 2ND para volver").arg(main, key));
        }
        return m_notice;
    }
    if (controlId == "GDM_BTN_DCV") { setDmmMode(m_dmmShift ? "DCI" : "DCV"); return m_notice; }
    if (controlId == "GDM_BTN_ACV") { setDmmMode(m_dmmShift ? "ACI" : "ACV"); return m_notice; }
    if (controlId == "GDM_BTN_OHM" || controlId == "GDM_BTN_DIODE") {
        if (m_dmmShift) {
            m_dmmShift = false;
            toggleDmmLevel(controlId == "GDM_BTN_OHM");
            return m_notice;
        }
        if (controlId == "GDM_BTN_OHM") setDmmMode(dmmMode() == "OHM" ? "CONT" : "OHM");
        else setDmmMode(dmmMode() == "DIODE" ? "CAP" : "DIODE");
        return m_notice;
    }
    if (m_dmmShift && (controlId=="GDM_BTN_FREQ" || controlId=="GDM_BTN_REL" || controlId=="GDM_BTN_HOLD")) {
        m_dmmShift=false;
        if (controlId=="GDM_BTN_REL") {
            const bool editing=!m_level.active() && !m_dmmSecond && !m_math.open() &&
                m_reference.begin(m_state.dmm,m_output.dmmMain,m_output.dmmConnected);
            refreshDmmPanel(editing ? "GDM: editar referencia · ◁ ▷ elegir, ↑ ↓ ajustar, 2ND ±, Enter guardar, SHIFT cancelar" :
                            "GDM: referencia requiere lectura válida sin HOLD, MATH, MX/MN, niveles ni dual");
            return m_notice;
        }
        if (controlId=="GDM_BTN_HOLD") {
            toggleDmmComp();
            return m_notice;
        }
        refreshDmmPanel("GDM-8341 no tiene TEMP (disponible solo en GDM-8342)");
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
        m_dmmShift=false;
        pct=lab::gdmStepHoldPct(pct,controlId.endsWith("_UP"));
        refreshDmmPanel(QString("GDM HOLD %1%").arg(pct)); return m_notice;
    }
    if (controlId == "GDM_BTN_REL")      { toggleDmmFlag("rel"); return m_notice; }
    if (controlId == "GDM_BTN_HOLD")     { toggleDmmFlag("hold"); return m_notice; }
    if (controlId=="GDM_BTN_AUTO" || controlId=="GDM_BTN_RANGE_UP" || controlId=="GDM_BTN_RANGE_DN") {
        // Range in counter mode refers to the input (volts), never Hz or seconds.
        const auto mode=dmmMode();
        std::vector<double> spans;
        if (mode=="DCV") spans={.5,5.,50.,500.,1000.};
        else if (mode=="ACV" || mode=="DCACV" || mode=="FREQ" || mode=="PERIOD") spans={.5,5.,50.,500.,750.};
        else if (mode=="DCI" || mode=="ACI" || mode=="DCACI") {
            if (m_state.dmm.highJack && !m_state.dmm.lowJack) spans={5.,10.};
            else spans={.0005,.005,.05,.5};
        }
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
    if (controlId=="GDM_JACK_V" || controlId=="GDM_JACK_MA" || controlId=="GDM_JACK_12A") {
        const QString target = (controlId == "GDM_JACK_MA") ? "MA"
                             : (controlId == "GDM_JACK_12A" ? "12A" : "V");
        const bool alreadyThere =
            (target == "V" && !m_state.dmm.lowJack && !m_state.dmm.highJack) ||
            (target == "MA" && m_state.dmm.lowJack && !m_state.dmm.highJack) ||
            (target == "12A" && !m_state.dmm.lowJack && m_state.dmm.highJack);
        if (!alreadyThere) {
            selectDmmJack(target);
        } else {
            setDmmProbes(dmmProbesDetached());
        }
        return m_notice;
    }
    if (controlId == "GDM_JACK_COM") {
        setDmmProbes(dmmProbesDetached());
        return m_notice;
    }

    if (controlId == "GPE_BTN_POWER") {
        togglePsuPower();
        return m_notice;
    }
    if (controlId == "GPE_JACK_CH1_POS" || controlId == "GPE_JACK_CH1_NEG" ||
        controlId == "GPE_JACK_GND" || controlId == "GPE_JACK_CH2_POS" ||
        controlId == "GPE_JACK_CH2_NEG") {
        if (controlId == "GPE_JACK_GND") {
            m_notice = "GPE Borne GND: tierra de protección chasis PE = 0.000 V";
        } else if (!m_psuPower || !m_state.psu.on) {
            m_notice = QString("%1: salida desactivada (0.000 V)").arg(controlHint(controlId));
        } else if (controlId == "GPE_JACK_CH1_POS" || controlId == "GPE_JACK_CH1_NEG") {
            m_notice = QString("GPE CH1 (%1): V=%2 V · I=%3 A %4")
                .arg(controlId == "GPE_JACK_CH1_POS" ? "+" : "−")
                .arg(psuVout(), 0, 'f', 2).arg(psuIout(), 0, 'f', 3)
                .arg(psuCC() ? "[CC]" : "[CV]");
        } else {
            m_notice = QString("GPE CH2 (%1): V=%2 V · I=%3 A %4%5")
                .arg(controlId == "GPE_JACK_CH2_POS" ? "+" : "−")
                .arg(psuCh2Vout(), 0, 'f', 2).arg(psuCh2Iout(), 0, 'f', 3)
                .arg(psuCh2PanelCC() ? "[CC]" : "[CV]")
                .arg(psuMode() == 1 ? QString(" · Serie=%1 V").arg(psuSeriesVout(), 0, 'f', 2) : QString());
        }
        emit stateChanged();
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
            const bool wasRes = (m_psuSetup == PsuSetup::Resolution);
            if (wasRes) m_psuFour = m_psuChoice;
            else m_psuStartup = m_psuChoice;
            m_psuBlink.stop();
            m_psuSetup = PsuSetup::None;
            if (wasRes) {
                m_notice = m_psuFour ? "Guardado: resolucion LCD de 4 digitos (0.01 V / 0.001 A)"
                                     : "Guardado: resolucion LCD de 3 digitos (0.1 V / 0.01 A)";
            } else {
                m_notice = m_psuStartup ? "Guardado. Salida OFF ahora; proximo encendido ON"
                                        : "Guardado. Salida OFF ahora y al encender";
            }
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
        togglePsuSetView();
        return m_notice;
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
    // --- GPE-2323 (Dual CH1/CH2 + Series/Parallel/Indep + Output + Paso fino/grueso) ---
    if (controlId == "GPE_KNOB_CH1_V" || controlId == "GPE_KNOB_CH1_I" ||
        controlId == "GPE_KNOB_CH2_V" || controlId == "GPE_KNOB_CH2_I") {
        if (deltaSteps == 0) {
            togglePsuFineStep();
            return m_notice;
        }
        const bool useFine = fine || m_psuFineStep;
        const double vStep = useFine ? (m_psuFour ? 0.01 : 0.1) : 0.5;
        const double iStep = useFine ? (m_psuFour ? 0.001 : 0.01) : 0.05;
        auto ps = m_state.psu;
        if (controlId == "GPE_KNOB_CH1_V")
            ps.voltage = std::clamp(std::round((ps.voltage + dir * vStep * mag) * 1000.0) / 1000.0, 0.0, 32.0);
        else if (controlId == "GPE_KNOB_CH1_I")
            ps.ilimit = lab::PsuState::limitA(std::round((ps.ilimit + dir * iStep * mag) * 1000.0) / 1000.0);
        else if (controlId == "GPE_KNOB_CH2_V")
            ps.ch2Voltage = std::clamp(std::round((ps.ch2Voltage + dir * vStep * mag) * 1000.0) / 1000.0, 0.0, 32.0);
        else
            ps.ch2Ilimit = lab::PsuState::limitA(std::round((ps.ch2Ilimit + dir * iStep * mag) * 1000.0) / 1000.0);
        setPsuFull(ps.on, ps.mode, ps.voltage, ps.ilimit, ps.ch2Voltage, ps.ch2Ilimit);
        return m_notice;
    }
    if (controlId == "GPE_BTN_OUTPUT")   { setPsuFull(!m_state.psu.on, m_state.psu.mode, m_state.psu.voltage, m_state.psu.ilimit, m_state.psu.ch2Voltage, m_state.psu.ch2Ilimit); return m_notice; }

    // --- Hantek HDG3000B: series manual §§4.4–4.6, 5–13 ---
    if (controlId.startsWith("HAN_")) {
        const int sk = QStringList{"HAN_SK_BACK","HAN_SK_FREQ","HAN_SK_AMP","HAN_SK_OFFSET",
                                   "HAN_SK_PHASE","HAN_SK_WAVE"}.indexOf(controlId);
        const auto keys = hanSoftkeys();
        auto done = [this](const QString& msg, bool commit=false) {
            if (commit) recompute("Hantek: "+msg);
            else {
                m_notice = "Hantek: "+msg;
                refreshHantekScreen();
                ++m_tick;
                emit stateChanged();
            }
            return m_notice;
        };
        if (controlId == "HAN_BTN_PWR") {
            m_state.genPower = !m_state.genPower;
            if (!m_state.genPower) {
                m_state.gen.on = m_state.gen2.on = false;
            }
            m_hanEntry.clear(); m_hanMenu.clear(); m_hanHelp.clear(); m_hanTrigFlash = false;
            return done(m_state.genPower ? "ON, CH1/2 OFF" : "OFF",true);
        }
        if (!m_state.genPower) return "Hantek OFF";
        if (controlId == "HAN_PORT_USB_HOST") {
            return done(QString("USB Host listo (Store/Recall S1..S10, slot actual S%1)").arg(m_hanStoreSlot));
        }
        if (controlId == "HAN_JACK_OUT1" || controlId == "HAN_JACK_OUT2") {
            const int ch = controlId.endsWith('2') ? 2 : 1;
            selectHanChannel(ch);
            const auto& outG = (ch == 2) ? m_state.gen2 : m_state.gen;
            return done(QString("BNC CH%1 (%2 · %3 · %4)")
                        .arg(ch).arg(outG.on ? "ON" : "OFF", outG.load50 ? "50 Ω" : "HighZ",
                                     QString::fromStdString(outG.wave)));
        }
        if (controlId=="HAN_BTN_HELP") {
            m_hanHelp = m_hanHelp.isEmpty() ? "Pulse una tecla para consultar su función." : QString();
            return done(m_hanHelp.isEmpty()?"Ayuda cerrada":"Ayuda · ? para salir");
        }
        if (!m_hanHelp.isEmpty()) {
            if (sk >= 0) {
                const QString key = keys.at(sk).simplified();
                m_hanHelp = key.isEmpty() ? "Sin asignación en este menú." :
                    (key=="Duty" ? "Duty: porcentaje del período en nivel alto." :
                    (sk==0 ? "Volver sin aplicar la entrada pendiente." :
                    (m_hanEntry.isEmpty() ? "Seleccione: " : "Entrada: ")+key));
            } else if (controlId.startsWith("HAN_BTN_KEY_")) m_hanHelp="Escriba el valor; confirme con la unidad.";
            else if (controlId=="HAN_BTN_LEFT" || controlId=="HAN_BTN_RIGHT") m_hanHelp="Cambie el dígito que ajustará la perilla.";
            else if (controlId.startsWith("HAN_BTN_OUT")) m_hanHelp="Active o apague solo la salida CH"+controlId.right(1)+".";
            else if (controlId=="HAN_KNOB_MAIN") m_hanHelp="Gire para cambiar el dígito resaltado.";
            else if (controlId=="HAN_BTN_WAVE") m_hanHelp="Wave: elija Sine, Square, Triangle, Ramp, Pulse, Noise, Arb, Harmonic o DC.";
            else if (controlId=="HAN_BTN_MOD") m_hanHelp="Mod: modulación AM, FM, PM, ASK, FSK, PSK, PWM, SUM, DSB-SC, BFSK, QPSK u OSK.";
            else if (controlId=="HAN_BTN_SWEEP") m_hanHelp="Sweep: barrido lineal o logarítmico entre Start y Stop.";
            else if (controlId=="HAN_BTN_BURST") m_hanHelp="Burst: ráfagas N-Cycle, Infinite o Gated con disparo INT/EXT/MAN.";
            else if (controlId=="HAN_BTN_TRIGGER") m_hanHelp="Trigger: envía disparo manual inmediato a Sweep o Burst.";
            else if (controlId=="HAN_BTN_CHANNEL") m_hanHelp="Cambie de canal sin apagar las salidas.";
            else if (controlId=="HAN_BTN_DEFAULT") m_hanHelp="P: inicie ambos canales con 1 kHz, 200 mVpp y salidas apagadas.";
            else if (controlId=="HAN_BTN_LOAD") m_hanHelp="Setting: ajuste los parámetros de la señal.";
            else m_hanHelp="Utility: impedancia, Sync, CH1=CH2, unidades, frecuencímetro 80 MHz y Store/Recall.";
            return done("Ayuda · ? para salir");
        }
        auto& g = generator();
        const double maxHz = hanMaxFreqHz();
        if (controlId == "HAN_BTN_TRIGGER") {
            triggerHanManual();
            return m_notice;
        }
        if (controlId == "HAN_BTN_MOD") {
            m_hanEntry.clear();
            if (m_hanMenu == "mod") {
                g.modMode = (g.modMode == "none" || g.modMode.empty()) ? "am" : "none";
                if (g.modMode != "none") { g.sweepOn = false; g.burstOn = false; }
                return done(QString("Modulación -> %1").arg(QString::fromStdString(g.modMode).toUpper()), true);
            }
            m_hanMenu = "mod";
            if (g.modMode == "none" || g.modMode.empty()) {
                g.modMode = "am"; g.sweepOn = false; g.burstOn = false;
                return done("Modulación activa: AM (13 modos en F1)", true);
            }
            return done(QString("Menú Mod (%1)").arg(QString::fromStdString(g.modMode).toUpper()));
        }
        if (controlId == "HAN_BTN_SWEEP") {
            m_hanEntry.clear();
            if (m_hanMenu == "sweep") {
                g.sweepOn = !g.sweepOn;
                if (g.sweepOn) { g.burstOn = false; g.modMode = "none"; }
                return done(g.sweepOn ? "Sweep ON" : "Sweep OFF", true);
            }
            m_hanMenu = "sweep";
            if (!g.sweepOn) {
                g.sweepOn = true; g.burstOn = false; g.modMode = "none";
                return done(QString("Sweep ON (%1: %2..%3 Hz)").arg(g.sweepLog ? "Log" : "Linear").arg(g.sweepStartHz).arg(g.sweepStopHz), true);
            }
            return done("Menú Sweep");
        }
        if (controlId == "HAN_BTN_BURST") {
            m_hanEntry.clear();
            if (m_hanMenu == "burst") {
                g.burstOn = !g.burstOn;
                if (g.burstOn) { g.sweepOn = false; g.modMode = "none"; }
                return done(g.burstOn ? "Burst ON" : "Burst OFF", true);
            }
            m_hanMenu = "burst";
            if (!g.burstOn) {
                g.burstOn = true; g.sweepOn = false; g.modMode = "none";
                return done(QString("Burst ON (%1 · %2 ciclos)").arg(QString::fromStdString(g.burstMode)).arg(g.burstCycles), true);
            }
            return done("Menú Burst");
        }
        if (controlId=="HAN_BTN_DEFAULT") {
            for (auto gp : {&m_state.gen,&m_state.gen2}) {
                *gp = lab::GenState{}; gp->on = false; gp->vpp = .2;
            }
            m_state.genCounterOn = false;
            m_hanPeriod = false;
            m_hanTrigFlash = false;
            selectHanChannel(1);
            return done("P: 1 kHz · 200 mVpp · HighZ · CH1/2 OFF",true);
        }
        if (controlId=="HAN_BTN_CHANNEL") { selectHanChannel(3-m_hanChannel); return m_notice; }
        if (controlId=="HAN_BTN_OUT1" || controlId=="HAN_BTN_OUT2") {
            auto& output = controlId.endsWith('2') ? m_state.gen2 : m_state.gen;
            if (!output.on && lab::hdg3000b::outside(output))
                return done("Revise amplitud y offset antes de activar la salida");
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
            if (m_hanMenu=="wave2") m_hanMenu = "wave";
            else if (m_hanMenu=="load" || m_hanMenu=="units" || m_hanMenu=="counter" || m_hanMenu=="utility2") m_hanMenu="utility";
            else if (m_hanMenu=="store" || m_hanMenu=="sysinfo") m_hanMenu="utility2";
            else m_hanMenu.clear();
            return done("Volver");
        }
        if (!m_hanMenu.isEmpty()) {
            if (m_hanMenu=="wave") {
                if (sk < 0) return done("Seleccione una forma de onda");
                if (sk == 5) { m_hanMenu = "wave2"; return done("Wave 2/2: Pulse, Noise, Arb, Harmonic, DC"); }
                setGenWave(QStringList{"sine","square","triangle","ramp"}.at(sk-1));
                return m_notice;
            }
            if (m_hanMenu=="wave2") {
                if (sk < 0) return done("Seleccione una forma de onda");
                setGenWave(QStringList{"pulse","noise","arb","harmonic","dc"}.at(sk-1));
                return m_notice;
            }
            if (m_hanMenu=="utility") {
                if (sk < 0) return done("Seleccione una opción de Utility");
                if (sk==1 || sk==2) { m_hanChannel=sk; m_hanMenu="load"; m_hanParam="freq"; m_hanDigit=m_hanPeriod?-4:0; }
                else if (sk==3) m_hanMenu="units";
                else if (sk==4) m_hanMenu="counter";
                else if (sk==5) m_hanMenu="utility2";
                return done(keys[sk]);
            }
            if (m_hanMenu=="utility2") {
                if (sk < 0) return done("Seleccione una opción de Utility 2/2");
                if (sk==1) { m_hanMenu="store"; return done(QString("Store/Recall (Slot S%1)").arg(m_hanStoreSlot)); }
                if (sk==2) { m_state.genClockExt = !m_state.genClockExt; return done(m_state.genClockExt ? "Reloj 10 MHz: Externo" : "Reloj 10 MHz: Interno", true); }
                if (sk==3) { m_state.genStartupLast = !m_state.genStartupLast; return done(m_state.genStartupLast ? "Arranque: Last Setup" : "Arranque: Default"); }
                if (sk==4) { m_state.genBrightness = (m_state.genBrightness % 5) + 1; return done(QString("Brillo LCD -> %1/5").arg(m_state.genBrightness)); }
                if (sk==5) { m_hanMenu="sysinfo"; return done("Sys Info: " + m_genVariant); }
            }
            if (m_hanMenu=="load") {
                if (sk < 0) return done("Seleccione Imped, Sync o CH1=CH2");
                if (sk==1) { setGeneratorLoad(!genLoad50()); return m_notice; }
                if (sk==2) { setHanSyncOut(!g.syncOut); return m_notice; }
                if (sk==3) { copyHanChannel(); return m_notice; }
                return done(keys[sk]);
            }
            if (m_hanMenu=="units") {
                if (sk < 0) return done("Pulse F1 para alternar Freq/Period");
                m_hanPeriod=!m_hanPeriod; m_hanDigit=m_hanPeriod?-4:0; m_hanParam="freq";
                return done(m_hanPeriod?"Período en segundos":"Frecuencia en Hz");
            }
            if (m_hanMenu=="counter") {
                if (sk < 0) return done("Configure el frecuencímetro 80 MHz");
                if (sk==1) { toggleHanCounter(); return m_notice; }
                if (sk==2) { m_state.genCounterAcCoupling = !m_state.genCounterAcCoupling; return done(m_state.genCounterAcCoupling ? "Counter Coupling -> AC" : "Counter Coupling -> DC", true); }
                if (sk==3) { m_state.genCounterHfReject = !m_state.genCounterHfReject; return done(m_state.genCounterHfReject ? "Counter HF Reject -> ON" : "Counter HF Reject -> OFF", true); }
                return done(keys[sk]);
            }
            if (m_hanMenu=="store") {
                if (sk == 1) { m_hanStoreSlot = (m_hanStoreSlot <= 1) ? 10 : m_hanStoreSlot - 1; return done(QString("Slot S%1").arg(m_hanStoreSlot)); }
                if (sk == 2) { m_hanStoreSlot = (m_hanStoreSlot >= 10) ? 1 : m_hanStoreSlot + 1; return done(QString("Slot S%1").arg(m_hanStoreSlot)); }
                if (sk == 3) { storeHanSlot(m_hanStoreSlot); return m_notice; }
                if (sk == 4) { recallHanSlot(m_hanStoreSlot); return m_notice; }
                return done("Store/Recall S1..S10");
            }
            if (m_hanMenu=="mod") {
                static const QStringList kMods{"none","am","dsbam","fm","pm","ask","fsk","3fsk","4fsk","psk","bpsk","qpsk","osk","pwm"};
                static const QStringList kShapes{"sine","square","ramp","noise"};
                if (sk == 1) {
                    int idx = kMods.indexOf(QString::fromStdString(g.modMode).toLower());
                    const QString next = kMods.at((idx + 1) % kMods.size());
                    setHanModMode(next);
                    return m_notice;
                }
                if (sk == 2) {
                    g.trigSource = (g.trigSource == "EXT") ? "INT" : "EXT";
                    return done(QString("Mod Source -> %1").arg(QString::fromStdString(g.trigSource)), true);
                }
                if (sk == 3) {
                    int idx = kShapes.indexOf(QString::fromStdString(g.modShape).toLower());
                    g.modShape = kShapes.at((idx + 1) % kShapes.size()).toStdString();
                    return done(QString("Mod Shape -> %1").arg(QString::fromStdString(g.modShape)), true);
                }
                if (sk == 4) { m_hanParam = "modfreq"; m_hanDigit = 1; return done("Mod Freq (use dial o teclado)"); }
                if (sk == 5) { m_hanParam = "moddepth"; m_hanDigit = 0; return done("Mod Depth/Dev/Hop (use dial)"); }
                if (controlId == "HAN_KNOB_MAIN" && deltaSteps != 0) {
                    m_hanAngle = std::fmod(m_hanAngle + dir * mag * 12., 360.);
                    if (m_hanParam == "modfreq") {
                        g.modFreqHz = std::clamp(g.modFreqHz + dir * mag * std::pow(10., std::clamp(m_hanDigit, 0, 4)), 0.1, 1e6);
                        return done(QString("Mod Freq -> %1 Hz").arg(g.modFreqHz), true);
                    }
                    if (g.modMode == "fm") {
                        g.fmDevHz = std::clamp(g.fmDevHz + dir * mag * 50.0, 1.0, maxHz * 0.5);
                        return done(QString("FM Dev -> %1 Hz").arg(g.fmDevHz), true);
                    }
                    if (g.modMode == "fsk" || g.modMode == "3fsk" || g.modMode == "4fsk") {
                        g.fskHopFreqHz = std::clamp(g.fskHopFreqHz + dir * mag * 100.0, 1.0, maxHz);
                        return done(QString("FSK Hop -> %1 Hz").arg(g.fskHopFreqHz), true);
                    }
                    if (g.modMode == "pm") {
                        g.pmDevDeg = std::clamp(g.pmDevDeg + dir * mag * 5.0, 0.0, 360.0);
                        return done(QString("PM Dev -> %1 deg").arg(g.pmDevDeg, 0, 'f', 1), true);
                    }
                    if (g.modMode == "pwm") {
                        g.pwmDevDuty = std::clamp(g.pwmDevDuty + dir * mag * 0.02, 0.01, 0.45);
                        return done(QString("PWM Dev -> %1%").arg(g.pwmDevDuty * 100.0, 0, 'f', 1), true);
                    }
                    g.modDepthPct = std::clamp(g.modDepthPct + dir * mag * 5.0, 0.0, 120.0);
                    return done(QString("Mod Depth -> %1%").arg(g.modDepthPct, 0, 'f', 1), true);
                }
                if (controlId == "HAN_BTN_LEFT" || controlId == "HAN_BTN_RIGHT") {
                    m_hanDigit = std::clamp(m_hanDigit + (controlId.endsWith("LEFT") ? 1 : -1), 0, 4);
                    return done("Mod: posición decimal");
                }
                return done("Menú Mod: F1 Modo, F2 Fuente, F3 Forma, F4 Freq, F5 Profundidad");
            }
            if (m_hanMenu=="sweep") {
                if (sk == 1) { setHanSweepOn(!g.sweepOn, g.sweepLog); return m_notice; }
                if (sk == 2) { g.sweepLog = !g.sweepLog; return done(g.sweepLog ? "Sweep Type -> Log" : "Sweep Type -> Linear", true); }
                if (sk == 3) { m_hanParam = "swstart"; return done("Sweep Start Freq (use dial)"); }
                if (sk == 4) { m_hanParam = "swstop"; return done("Sweep Stop Freq (use dial)"); }
                if (sk == 5) { m_hanParam = "swtime"; return done("Sweep Time (use dial)"); }
                if (controlId == "HAN_KNOB_MAIN" && deltaSteps != 0) {
                    m_hanAngle = std::fmod(m_hanAngle + dir * mag * 12., 360.);
                    if (m_hanParam == "swstart") g.sweepStartHz = std::clamp(g.sweepStartHz + dir * mag * 100.0, 0.1, maxHz);
                    else if (m_hanParam == "swstop") g.sweepStopHz = std::clamp(g.sweepStopHz + dir * mag * 500.0, 0.1, maxHz);
                    else g.sweepTimeS = std::clamp(g.sweepTimeS + dir * mag * 0.1, 0.001, 500.0);
                    return done(QString("Sweep: %1..%2 Hz (%3 s)").arg(g.sweepStartHz).arg(g.sweepStopHz).arg(g.sweepTimeS, 0, 'f', 2), true);
                }
                return done("Menú Sweep: F1 ON/OFF, F2 Lin/Log, F3 Start, F4 Stop, F5 Time");
            }
            if (m_hanMenu=="burst") {
                if (sk == 1) { setHanBurstOn(!g.burstOn, QString::fromStdString(g.burstMode)); return m_notice; }
                if (sk == 2) {
                    g.burstMode = (g.burstMode == "TRIG") ? "INF" : (g.burstMode == "INF" ? "GAT" : "TRIG");
                    return done("Burst Mode -> " + QString::fromStdString(g.burstMode), true);
                }
                if (sk == 3) { m_hanParam = "bcyc"; return done("Burst Cycles (use dial)"); }
                if (sk == 4) { m_hanParam = "bper"; return done("Burst Period (use dial)"); }
                if (sk == 5) {
                    g.trigSource = (g.trigSource == "INT") ? "EXT" : (g.trigSource == "EXT" ? "MAN" : "INT");
                    return done("Burst Trigger -> " + QString::fromStdString(g.trigSource), true);
                }
                if (controlId == "HAN_KNOB_MAIN" && deltaSteps != 0) {
                    m_hanAngle = std::fmod(m_hanAngle + dir * mag * 12., 360.);
                    if (m_hanParam == "bper") g.burstPeriodS = std::clamp(g.burstPeriodS + dir * mag * 0.002, 1e-5, 500.0);
                    else g.burstCycles = std::clamp(g.burstCycles + dir * mag, 1, 1000000);
                    return done(QString("Burst: %1 ciclos · T=%2 ms").arg(g.burstCycles).arg(g.burstPeriodS * 1e3, 0, 'f', 2), true);
                }
                return done("Menú Burst: F1 ON/OFF, F2 Modo, F3 Ciclos, F4 Período, F5 Trigger");
            }
            if (m_hanMenu == "sysinfo") {
                return done("Sys Info: " + m_genVariant + QString(" (máx %1 MHz)").arg(maxHz / 1e6, 0, 'f', 0));
            }
        }
        const bool period = m_hanParam=="freq" && m_hanPeriod;
        const double factor = g.load50 ? .5 : 1.;
        const double minVpp = (g.wave=="noise" ? .01 : .002) * factor;
        if (controlId.startsWith("HAN_BTN_KEY_")) {
            const QString key = controlId.mid(12);
            if (key=="SIGN") {
                const bool allowNeg = (m_hanParam=="offset" || m_hanParam=="phase" ||
                    (m_hanParam=="vpp" && lab::hdg3000b::allowDbm(g)));
                if (allowNeg) {
                    if (m_hanEntry.startsWith('-')) m_hanEntry.remove(0, 1);
                    else m_hanEntry.prepend('-');
                }
            } else if (key=="DOT" && !m_hanEntry.contains('.') && m_hanEntry.size()<11) {
                if (m_hanEntry.isEmpty() || m_hanEntry=="-") m_hanEntry+="0";
                m_hanEntry+=".";
            } else if (key.size()==1 && key[0].isDigit() && m_hanEntry.size()<11) m_hanEntry+=key;
            return done("Seleccione unidad para confirmar");
        }
        if (!m_hanEntry.isEmpty()) {
            if (sk<0) {
                if (controlId == "HAN_KNOB_MAIN" && deltaSteps == 0) {
                    // Push knob confirms numeric entry with primary unit (slot 1)
                    return activateControlFine("HAN_SK_FREQ", 0, false);
                }
                return done("Confirme el valor o pulse Cancel");
            }
            if (sk==5) { m_hanEntry.chop(1); return done("Corregir"); }
            bool ok=false; double v=m_hanEntry.toDouble(&ok);
            if (m_hanParam=="freq") {
                constexpr double seconds[]{1.,1e-3,1e-6,1e-9};
                constexpr double hertz[]{1.,1e3,1e6,1e-3};
                v *= period ? seconds[sk-1] : hertz[sk-1];
                if (period && v>0) v=1./v;
                ok = ok && v>=.1 && v<=maxHz;
                if (ok) g.freq=v;
            } else if (m_hanParam=="phase") {
                ok = ok && v>=-360. && v<=360.;
                if (ok) g.phaseDeg=std::fmod(std::fmod(v,360.)+360.,360.);
            } else if (m_hanParam=="duty") {
                ok = ok && (g.wave=="square" || g.wave=="pulse") && v>=1. && v<=99.;
                if (ok) g.duty=v/100.;
            } else if (m_hanParam=="symmetry") {
                ok = ok && g.wave=="ramp" && v>=0. && v<=100.;
                if (ok) g.rampSymmetry=v/100.;
            } else if (m_hanParam=="edge") {
                const double scale = (sk == 2) ? 1e-6 : 1e-9;
                v *= scale;
                ok = ok && g.wave=="pulse" && v>=5e-9 && v<=0.1;
                if (ok) { g.leadEdgeS = v; g.trailEdgeS = v; }
            } else if (m_hanParam=="harmorder") {
                ok = ok && g.wave=="harmonic" && v>=2. && v<=16.;
                if (ok) g.harmonicOrder = static_cast<int>(std::llround(v));
            } else if (m_hanParam=="vpp") {
                if (sk==4) {
                    ok = ok && lab::hdg3000b::allowDbm(g);
                    v = lab::hdg3000b::sineVppFromDbm(v);
                } else v *= sk==2 ? .001 : sk==3 ? 2.*std::sqrt(2.) : 1.;
                ok = ok && v>=minVpp && v<=20.*factor &&
                    lab::hdg3000b::envelope(g.wave,g.freq,v,g.offset,g.load50)!=lab::hdg3000b::Limit::outside;
                if (ok) g.vpp=v;
            } else {
                v *= sk==2 ? .001 : 1.;
                ok = ok && std::abs(v)<=10.*factor &&
                    lab::hdg3000b::envelope(g.wave,g.freq,g.vpp,v,g.load50)!=lab::hdg3000b::Limit::outside;
                if (ok) g.offset=v;
            }
            if (ok) m_hanEntry.clear();
            return done(ok?"Parámetro aplicado":"Valor fuera del rango simulado",ok);
        }
        if (sk>0) {
            if (g.wave == "ramp" && sk == 5) {
                m_hanParam = "symmetry"; m_hanDigit = 0; return done("Symmetry");
            }
            if (g.wave == "pulse" && sk == 4) {
                m_hanParam = "duty"; m_hanDigit = 0; return done("Pulse Duty");
            }
            if (g.wave == "pulse" && sk == 5) {
                m_hanParam = "edge"; m_hanDigit = 0; return done("Pulse Edge (ns)");
            }
            if (g.wave == "arb" && sk == 5) {
                static const QStringList kArbs{"sinc","expfall","exprise","ecg","gauss","haversine","lorentz","dualtone"};
                int idx = kArbs.indexOf(QString::fromStdString(g.arbPreset).toLower());
                setHanArbPreset(kArbs.at((idx + 1) % kArbs.size()));
                return m_notice;
            }
            if (g.wave == "harmonic" && sk == 4) {
                m_hanParam = "harmorder"; m_hanDigit = 0; return done("Harmonic Order (2..16)");
            }
            if (g.wave == "harmonic" && sk == 5) {
                const QString next = (g.harmonicType == "EVEN") ? "ODD" : (g.harmonicType == "ODD" ? "ALL" : "EVEN");
                setHanHarmonic(g.harmonicOrder, next, g.harmonicAmpRatio, g.harmonicPhaseDeg);
                return m_notice;
            }
            m_hanParam=QStringList{"freq","vpp","offset","phase","duty"}.at(sk-1);
            m_hanDigit=sk==1 && m_hanPeriod ? -4 : 0;
            return done(keys[sk]);
        }
        if (controlId=="HAN_BTN_LEFT" || controlId=="HAN_BTN_RIGHT") {
            const int lo=period?-9:(m_hanParam=="freq"||m_hanParam=="duty"||m_hanParam=="symmetry")?-1:m_hanParam=="phase"?-2:-3;
            const int hi=period?1:m_hanParam=="freq"?7:m_hanParam=="phase"?2:1;
            m_hanDigit=std::clamp(m_hanDigit+(controlId.endsWith("LEFT")?1:-1),lo,hi);
            return done("Cambio de posición decimal");
        }
        if (controlId=="HAN_KNOB_MAIN") {
            if (deltaSteps == 0) {
                return done(QString("Dial confirmado (%1)").arg(m_hanParam));
            }
            const auto previous = g;
            const double delta=dir*mag*std::pow(10.,m_hanDigit);
            m_hanAngle=std::fmod(m_hanAngle+dir*mag*12.,360.);
            if (period) g.freq=1./std::clamp(1./std::max(.1,g.freq)+delta,1./maxHz,10.);
            else if (m_hanParam=="freq") g.freq=std::clamp(g.freq+delta,.1,maxHz);
            else if (m_hanParam=="duty" && (g.wave=="square" || g.wave=="pulse")) g.duty=std::clamp(g.duty+delta/100.,.01,.99);
            else if (m_hanParam=="symmetry" && g.wave=="ramp") g.rampSymmetry=std::clamp(g.rampSymmetry+delta/100.,0.,1.);
            else if (m_hanParam=="edge" && g.wave=="pulse") {
                const double nextEdge = std::clamp(g.leadEdgeS + dir * mag * 5e-9, 5e-9, 0.05);
                g.leadEdgeS = g.trailEdgeS = nextEdge;
            }
            else if (m_hanParam=="harmorder" && g.wave=="harmonic") g.harmonicOrder=std::clamp(g.harmonicOrder+dir*mag,2,16);
            else if (m_hanParam=="phase") g.phaseDeg=std::fmod(std::fmod(g.phaseDeg+delta,360.)+360.,360.);
            else if (m_hanParam=="vpp") g.vpp=std::clamp(g.vpp+delta,minVpp,20.*factor);
            else if (m_hanParam=="offset") g.offset=std::clamp(g.offset+delta,-10.*factor,10.*factor);
            if (lab::hdg3000b::outside(g)) {
                g = previous;
                return done("Amplitud y offset fuera de los límites de la salida");
            }
            return done(period?"Period":m_hanParam,true);
        }
    }
    if (controlId.startsWith("GDS_SIDE_")) {
        const QString idxStr = controlId.right(1);
        refreshScopePanel(QString("GDS Tecla lateral S%1: abra un menú con panel lateral (Measure, Math, Trigger, Display, Utility, Bus, Ref o APP)").arg(idxStr));
        return m_notice;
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
bool LabBridge::hasBoardFaults() const {
    for (const auto& c : m_state.comps) if (!c.failure.empty()) return true;
    return false;
}
bool LabBridge::hasAnyFault() const {
    return fuseOpen() || (dmm2Installed() && dmm2FuseOpen()) || hasBoardFaults();
}
void LabBridge::setLightLux(double lux) {
    if (!std::isfinite(lux)) return;
    m_state.lightLux = std::clamp(lux, 0.1, 100000.0);
    recompute(QString("Iluminación ambiente LDR -> %1 lux").arg(m_state.lightLux, 0, 'f', 1));
}
bool LabBridge::repairComponentById(const QString& id) {
    const auto key=id.toStdString();
    if (std::any_of(m_state.comps.begin(),m_state.comps.end(),[&](const auto& c) {
        return c.id==key && c.failure=="fault_cold_solder";
    })) {
        m_notice=QStringLiteral("Abra Lista del montaje y seleccione Resoldar para esa unión.");
        emit stateChanged();
        return false;
    }
    lab::LabBenchState candidate = m_state;
    if (lab::repairComponent(candidate, key)) {
        pushUndoSnapshot();
        m_state = std::move(candidate);
        recompute("Componente reparado/reemplazado: " + id);
        return true;
    }
    m_notice = "Apague primero las salidas simuladas o verifique el ID del componente";
    emit stateChanged();
    return false;
}
int LabBridge::repairAllFaultsNow() {
    const auto repairableHere=[](const auto& c) {
        return !c.failure.empty() && c.failure!="fault_cold_solder";
    };
    const bool coldJoint=std::any_of(m_state.comps.begin(),m_state.comps.end(),[](const auto& c) {
        return c.failure=="fault_cold_solder";
    });
    const bool boardFaults=std::any_of(m_state.comps.begin(),m_state.comps.end(),repairableHere);
    const bool boardBlocked=boardFaults && !lab::canRepairBoardFaults(m_state);
    const bool repairAux=canReplaceDmm2Fuse();
    auto candidate=m_state;
    const int n=lab::repairAllFaults(candidate);
    QStringList pending;
    if (boardBlocked) pending << QStringLiteral("Apague primero las salidas simuladas para reparar el montaje");
    if (candidate.dmm.fuseOpen) pending << QStringLiteral("GDM: retire ambas puntas para reponer el fusible de mA");
    if (candidate.dmm2.installed && candidate.dmm2.fuseOpen)
        pending << QStringLiteral("Multímetro 2: retire ambas puntas para reponer el fusible");
    if (coldJoint) pending << QStringLiteral("Soldadura fría pendiente: use Resoldar en Lista del montaje");
    if (n == 0) {
        // A rejected attempt must not advance the solver or consume redo history.
        m_notice = pending.isEmpty() ? QStringLiteral("No hay fallos activos") : pending.join(QStringLiteral(" · "));
        emit stateChanged();
        return 0;
    }
    // Session fuses are not part of board undo, even when repaired together.
    if (boardFaults && !boardBlocked) pushUndoSnapshot();
    m_state=std::move(candidate);
    if (repairAux && dmm2ToolSelected()) m_activeTool=QStringLiteral("inspect");
    QString result = QString("Reparaciones virtuales: %1").arg(n);
    if (!pending.isEmpty()) result += QStringLiteral(" · ") + pending.join(QStringLiteral(" · "));
    recompute(result);
    return n;
}
void LabBridge::emptyRcBoard() {
    if (m_state.presetId!=10) return;
    pushUndoSnapshot();
    const bool fuse=m_state.dmm.fuseOpen;
    const bool auxFuse=dmm2FuseOpen(), auxInstalled=dmm2Installed();
    m_state=lab::makePresetBench(10);
    m_state.dmm.fuseOpen=fuse;
    m_state.dmm2.fuseOpen=auxFuse;
    m_state.dmm2.installed=auxInstalled;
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
    QString result=QString("CH1 %1 Vpp    CH2 %2 Vpp").arg(fmt(y.ch1Acq.stats.vpp),fmt(y.ch2Acq.stats.vpp));
    if (!y.mathSamples.empty()) {
        const auto op = sc.mathMode == 1 ? "-" : (sc.mathMode == 2 ? "+" : (sc.mathMode == 3 ? "×" : "÷"));
        const auto unit = sc.mathMode == 3 ? "V²pp" : (sc.mathMode == 4 ? "pp" : "Vpp");
        result += QString("    M (%1%2%3) %4 %5").arg(sc.mathA).arg(op).arg(sc.mathB)
            .arg(fmt(y.mathStats.vpp)).arg(unit);
    }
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
    if (dmm2Installed() && dmm2FuseOpen()) messages << QStringLiteral("Fusible del multímetro 2 abierto · rama mA desconectada");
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
    if (m_state.presetId==8) {
        bool changed = false;
        for (const auto& d : m_state.comps) {
            if (d.id == "LED1") { changed = true; break; }
        }
        if (changed) pushUndoSnapshot();
        for (auto& d:m_state.comps) if (d.id=="LED1") {
            d.ledHex=m_ledColor.toStdString();
            d.nominal=d.actual=1.9+.45*c.greenF()+1.15*c.blueF();
        }
    }
    recompute("LED: "+m_ledColor);
}
void LabBridge::chooseWire(int color) {
    m_wireColor=std::clamp(color,-1,4); setActiveTool("wire");emit stateChanged();
}
bool LabBridge::repairFuse() {
    if (lab::replaceVirtualFuse(m_state)) {
        recompute("Fusible virtual de mA repuesto");
        return true;
    }
    m_notice = fuseOpen() ? "GDM: retire ambas puntas para reponer el fusible de mA"
                          : "GDM: el fusible de mA ya está operativo";
    emit stateChanged();
    return false;
}
void LabBridge::repairCap() {
    for (const auto& c:m_state.comps) if (!c.failure.empty() && c.kind=="CP") {
        lab::LabBenchState candidate = m_state;
        if (lab::replaceVirtualCap(candidate, c.id)) {
            pushUndoSnapshot();
            m_state = std::move(candidate);
            recompute("Capacitor virtual repuesto");
        } else {m_notice="Apague primero las salidas simuladas";emit stateChanged();}
        return;
    }
}
void LabBridge::turnCap() {
    if (m_state.psu.on || (m_state.genPower && (m_state.gen.on || m_state.gen2.on))) {
        m_notice="Apague primero las salidas simuladas";emit stateChanged();return;
    }
    for (auto& c:m_state.comps) if (c.kind=="CP" && c.lifted.empty()) {
        pushUndoSnapshot();
        std::swap(c.a,c.b);recompute("Orientación virtual cambiada");return;
    }
}
void LabBridge::toggleDie(const QString& die) {
    if (m_state.presetId!=9) return;
    for (auto& c:m_state.comps) if (c.id==die.toStdString() && c.kind=="R") {
        pushUndoSnapshot();
        c.lifted=c.lifted.empty()?"a":"";
        recompute("Rama RGB: "+die);
        return;
    }
}

void LabBridge::setActiveTool(const QString& t) {
    if ((t==QLatin1String("dmm2_r") || t==QLatin1String("dmm2_b")) && !dmm2Installed()) return;
    if (m_activeTool == t) return;
    if (m_activeTool=="tool_caliper") m_notice="Calibre cerrado";
    m_activeTool = t;
    if (m_activeTool=="wire_bend")
        m_notice=QStringLiteral("Curva de cable: elija un extremo de un puente entre dos orificios.");
    if (m_activeTool=="trace_net")
        m_notice=QStringLiteral("Rastreo: elija un orificio para ver los contactos unidos por cobre.");
    m_caliperA.clear();
    m_caliperB.clear();
    m_liftId.clear();
    m_pendingHoleA.clear();
    m_movingCompId.clear();
    m_bendWireId.clear();
    m_tracedHole.clear();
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
        outTangent = QVector3D(-0.16f, 0.25f, 0.95f).normalized();
        if (m_state.dmm.highJack && !m_state.dmm.lowJack) return term("GDM_12A");
        return term(m_state.dmm.lowJack ? "GDM_MA" : "GDM_HI");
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
        return unoHeaderPosition(ep.substr(4), outTangent);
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

// tool_caliper / measure_dimension: distances between aperture centres,
// not a collision solver. Use the calibrated sockets, not projected pixels.
static bool caliperSocket(const QString& ep) {
    return ep.startsWith("H:") || ep.startsWith("RAIL:");
}

// Mesh registration, save and preflight all agree on the same physically
// exposed cylinder. Do not read a previous circuit's rebuilt mesh on load.
std::optional<LabBridge::KelvinSurface> LabBridge::kelvinSurface(const lab::BenchComp& c,DmmTouch::Leg leg) const {
    if (!m_hasAssets || c.kind!="SHUNT" || (leg!=DmmTouch::Leg::C && leg!=DmmTouch::Leg::D) ||
        !c.lifted.empty() || c.pinADisconnected || c.pinBDisconnected ||
        !caliperSocket(QString::fromStdString(c.a)) || !caliperSocket(QString::fromStdString(c.b))) return {};
    const auto key=QString::fromStdString(leg==DmmTouch::Leg::C ? c.c : c.d);
    const auto& other=leg==DmmTouch::Leg::C ? c.d : c.c;
    if (!caliperSocket(key)) return {};
    QVector3D tanA,unused,up;
    const auto a=resolveEndpoint3D(c.a,tanA), b=resolveEndpoint3D(c.b,unused);
    const auto axis=b-a, base=resolveEndpoint3D(key.toStdString(),up);
    const auto sameSocket=[&](const std::string& ep) {
        return !ep.empty() && (base-resolveEndpoint3D(ep,unused)).lengthSquared()<1.e-10f;
    };
    if (axis.length()<.0001f || std::abs(QVector3D::dotProduct(axis.normalized(),tanA))>=.0001f ||
        nearestBreadboardEndpoint(base.x(),base.y(),base.z())!=key ||
        sameSocket(c.a) || sameSocket(c.b) || sameSocket(other)) return {};
    up.normalize();
    const auto row=m_assets.breadboard.axisX;
    const auto across=(row-up*QVector3D::dotProduct(row,up)).normalized();
    const auto around=QVector3D::crossProduct(up,across).normalized();
    if (up.isNull() || across.isNull() || around.isNull()) return {};
    return KelvinSurface{base,up,across,around};
}

QVariantMap LabBridge::caliper() const {
    if (!m_hasAssets || m_activeTool!="tool_caliper" || m_caliperA.isEmpty()) return {};
    const bool locked=!m_caliperB.isEmpty();
    // A first click also sets hover=A. That isn't an explicit zero reading.
    const bool preview=m_hoveredHole!=m_caliperA && caliperSocket(m_hoveredHole);
    const QString b=locked ? m_caliperB : (preview ? m_hoveredHole : QString());
    QVector3D normal, unused;
    const auto aPos=resolveEndpoint3D(m_caliperA.toStdString(),normal);
    const auto bPos=b.isEmpty() ? aPos : resolveEndpoint3D(b.toStdString(),unused);
    const auto delta=bPos-aPos;
    const float span=delta.length();
    const auto x=span>1.e-6f ? delta/span : m_assets.breadboard.axisX.normalized();
    const auto z=QVector3D::crossProduct(x,normal).normalized();
    const auto q=QQuaternion::fromAxes(x,normal.normalized(),z).normalized();
    return {{"a",m_caliperA},{"b",b},{"locked",locked},{"mm",1000.*span},
            {"origin",QVariant::fromValue(aPos)},{"rotation",QVariant::fromValue(q)}};
}

void LabBridge::hoverBreadboardPoint(double wx, double wy, double wz) {
    QString ep = nearestBreadboardEndpoint(wx, wy, wz);
    if (ep != m_hoveredHole) {
        m_hoveredHole = ep;
        emit stateChanged();
    }
}

bool LabBridge::scopeToolSelected() const {
    return m_activeTool=="probe_tip" || m_activeTool=="probe_gnd" ||
           m_activeTool=="probe2_tip" || m_activeTool=="probe2_gnd";
}

void LabBridge::placeScopeContact(const QString& ep, const QString& destination,
                                  const DmmTouch& hit, const QVector3D& farJaw) {
    const bool second=m_activeTool.startsWith("probe2_"), tip=m_activeTool.endsWith("_tip");
    auto& sc=m_state.scope;
    auto& contacts=m_scopeContacts[second ? 1 : 0];
    (tip ? contacts.tip : contacts.ground)=hit;
    if (!tip) contacts.farJaw=farJaw;
    auto& end=second ? (tip ? sc.tip2 : sc.gnd2) : (tip ? sc.tip1 : sc.gnd1);
    end=ep.toStdString();
    if (!ep.isEmpty()) {
        auto& mode=second ? sc.probe2 : sc.probe1;
        if (mode=="off") mode="1x";
        if (second) sc.ch2On=true;
    }
    recompute(QString("%1 CH%2 · %3").arg(tip ? "Punta" : "Pinza").arg(second ? 2 : 1).arg(destination));
}

void LabBridge::releaseScopeContact() {
    if (scopeToolSelected()) placeScopeContact({}, "Retirada", {}, {});
}

bool LabBridge::dmm2ToolSelected() const {
    return m_activeTool==QLatin1String("dmm2_r") || m_activeTool==QLatin1String("dmm2_b");
}

bool LabBridge::dmm2SeatBlocked(const std::string& ep) const {
    const auto& s=m_state.scope;
    return occupiedBreadboardSocket(ep) || ep==m_state.dmm.probeR || ep==m_state.dmm.probeB ||
        ep==s.tip1 || ep==s.gnd1 || ep==s.tip2 || ep==s.gnd2;
}

QString LabBridge::aimDmm2(const QVector3D& surface, bool place) {
    if (!m_hasAssets || !dmm2Installed() || !dmm2ToolSelected()) return {};
    auto& m=m_state.dmm2;
    const bool red=m_activeTool==QLatin1String("dmm2_r");
    const QString prefix=red ? QStringLiteral("Multímetro 2 · mA: ") : QStringLiteral("Multímetro 2 · COM: ");
    const auto fail=[&](const QString& reason, const QString& hover=QString()) {
        const auto label=prefix+reason;
        if (place) { m_notice=label; emit stateChanged(); }
        else if (m_hoveredHole!=hover) { m_hoveredHole=hover; emit stateChanged(); }
        return label;
    };
    const auto key=nearestBreadboardEndpoint(surface.x(),surface.y(),surface.z());
    const auto ep=key.toStdString();
    if (ep.empty() || !lab::validDmm2Endpoint(ep))
        return fail(QStringLiteral("elija un orificio de la protoboard"));
    QVector3D unused;
    const auto delta=surface-resolveEndpoint3D(ep,unused);
    const auto& bb=m_assets.breadboard;
    if (std::max(std::abs(QVector3D::dotProduct(delta,bb.axisX)),
                 std::abs(QVector3D::dotProduct(delta,bb.axisY)))>.00065f)
        return fail(QStringLiteral("punta fuera del contacto metálico"));
    if (ep==(red ? m.probeB : m.probeR) || dmm2SeatBlocked(ep))
        return fail(holeLabel(key)+QStringLiteral(" · orificio ocupado"),key);
    if (!place) return fail(holeLabel(key),key);
    auto& lead=red ? m.probeR : m.probeB;
    if (lead==ep) return prefix+holeLabel(key);
    pushUndoSnapshot();
    lead=ep;
    m_hoveredHole=key;
    recompute(prefix+holeLabel(key));
    return prefix+holeLabel(key);
}

QString LabBridge::aimDmm(const QVector3D& eye, const QVector3D& surface, bool place) {
    if (m_activeTool!="dmm_r" && m_activeTool!="dmm_b") return {};
    return aimInstrument(eye,surface,place,false);
}

QString LabBridge::aimScope(const QVector3D& eye, const QVector3D& surface, bool place) {
    if (!scopeToolSelected()) return {};
    return aimInstrument(eye,surface,place,true);
}

// The board hit is the far end of the sightline. Work in mm from there:
// the nearest visible surface has the greatest parameter towards the camera.
// Qt's custom-geometry pick alone would also accept the air inside a bend.
QString LabBridge::aimInstrument(const QVector3D& eye, const QVector3D& surface, bool place, bool scope) {
    if (!m_hasAssets) return {};
    const auto dir=(eye-surface).normalized();
    const float range=(eye-surface).length()*1000.f;
    if (!std::isfinite(range) || range<.01f) return {};
    const auto dot=[](QVector3D a,QVector3D b){ return QVector3D::dotProduct(a,b); };
    const auto cross=[](QVector3D a,QVector3D b){ return QVector3D::crossProduct(a,b); };
    float best=-1.f;
    DmmTouch hit;
    QVector3D farJaw;
    bool shuntSurface=false;
    const bool scopeGround=scope && m_activeTool.endsWith("_gnd");
    const bool grip=scopeGround && place;
    const auto& probeMode=m_activeTool.startsWith("probe2_") ? m_state.scope.probe2 : m_state.scope.probe1;
    const bool acceptKelvin=!scope || (!scopeGround && passiveKelvinPose(probeMode));
    for (const auto& target:m_dmmTargets) {
        const bool kelvinShank=target.surface==DmmTarget::Surface::KelvinShank;
        const auto a=(target.start-surface)*1000.f, b=(target.end-surface)*1000.f;
        const auto mid=(a+b)*.5f;
        const float r=target.radius*1000.f, bound=(b-a).length()*.5f+r;
        if ((mid-dir*dot(mid,dir)).lengthSquared()>bound*bound) continue;
        auto accept=[&](float t,QVector3D n,bool conductive=true) {
            if (!(t>=0 && t<=range && t>best)) return false;
            best=t;
            hit=conductive ? target.touch : DmmTouch{};
            shuntSurface=target.surface!=DmmTarget::Surface::Usual;
            hit.point=surface+dir*(t*.001f);
            hit.normal=(dot(n,dir)<0 ? -n : n).normalized();
            if (grip && !hit.part.empty()) farJaw=hit.point-hit.normal*(2*target.radius);
            return true;
        };
        if (target.mesh<0) {
            // Straight wire above the board, or the insulating body envelope.
            const auto axis=(b-a).normalized();
            const float length=(b-a).length(), slope=dot(dir,axis), bias=dot(a,axis);
            const auto u=dir-axis*slope, v=a-axis*bias;
            const float uu=dot(u,u), uv=dot(u,v), disc=uv*uv-uu*(dot(v,v)-r*r);
            if (uu>1.e-9f && disc>=0) {
                const float t=(uv+std::sqrt(disc))/uu, s=t*slope-bias;
                if (s>=0 && s<=length)
                    accept(t,u*t-v,!kelvinShank || (acceptKelvin && s>=kelvinTouchBottomMm && s<=kelvinTouchTopMm));
            }
            if (std::abs(slope)>1.e-6f) for (float s:{0.f,length}) {
                const float t=(s+bias)/slope;
                // The board and the sleeve hide the ends of the Kelvin shank.
                if ((u*t-v).lengthSquared()<=r*r) accept(t,axis,!kelvinShank);
            }
            continue;
        }
        // Sweeps are already in world space. Shunt covers use the same
        // scaled, oriented package triangles as the rendered bevels.
        const auto m=m_dynamicMeshes.at(target.mesh).toMap();
        const bool box=m.value("kind").toString()=="box";
        const auto* g=m.value(box ? "packageGeometry" : "cableGeometry").value<QQuick3DGeometry*>();
        if (!g) continue;
        const auto vertices=g->vertexData(), indices=g->indexData();
        const auto sides=m.value("cableSides").toUInt();
        const auto centre=target.start;
        const auto rotation=box ? QQuaternion(m.value("qw").toFloat(),m.value("qx").toFloat(),
                                              m.value("qy").toFloat(),m.value("qz").toFloat()) : QQuaternion{};
        const QVector3D scale=box ? QVector3D(m.value("dx").toFloat(),m.value("dy").toFloat(),
                                               m.value("dz").toFloat())*.01f : QVector3D{};
        const qsizetype indexBytes=box ? sizeof(quint16) : sizeof(quint32);
        const auto vertex=[&](qsizetype k,bool opposite=false) {
            quint32 index;
            if (box) {
                quint16 smallIndex;
                std::memcpy(&smallIndex,indices.constData()+k*indexBytes,sizeof(smallIndex));
                index=smallIndex;
            } else std::memcpy(&index,indices.constData()+k*indexBytes,sizeof(index));
            if (opposite) index=index-index%sides+(index%sides+sides/2)%sides;
            float p[3];
            std::memcpy(p,vertices.constData()+index*g->stride(),sizeof(p));
            const auto world=box ? centre+rotation.rotatedVector(QVector3D(p[0]*scale.x(),p[1]*scale.y(),p[2]*scale.z()))
                                 : QVector3D(p[0],p[1],p[2]);
            return (world-surface)*1000.f;
        };
        const auto count=indices.size()/indexBytes;
        for (qsizetype k=0;k+2<count;k+=3) {
            const auto p=vertex(k), e1=vertex(k+1)-p, e2=vertex(k+2)-p;
            const auto h=cross(dir,e2);
            const float det=dot(e1,h);
            if (std::abs(det)<1.e-9f) continue;
            const float u=dot(-p,h)/det;
            if (u<0 || u>1) continue;
            const auto q=cross(-p,e1);
            const float v=dot(dir,q)/det;
            if (v>=0 && u+v<=1 && accept(dot(e2,q)/det,cross(e1,e2)) && grip &&
                sides>=4 && sides%2==0 && k<count-6*sides) {
                // Opposite barycentric point on the actual swept lead, excluding
                // cap triangles. This keeps both clip pads on metal, even on a bend.
                const auto other=vertex(k,true)*(1-u-v)+vertex(k+1,true)*u+vertex(k+2,true)*v;
                farJaw=surface+other*.001f;
            }
        }
    }
    const bool red=m_activeTool=="dmm_r";
    QString ep;
    if (!hit.part.empty()) ep=QString::fromStdString(hit.endpoint());
    else if (best<0) {
        ep=nearestBreadboardEndpoint(surface.x(),surface.y(),surface.z());
        if (caliperSocket(ep)) {
            QVector3D unused;
            const auto d=surface-resolveEndpoint3D(ep.toStdString(),unused);
            const auto& board=m_assets.breadboard;
            if (std::max(std::abs(dot(d,board.axisX)),std::abs(dot(d,board.axisY)))>.00065f)
                ep.clear(); // white plastic between apertures is not a terminal
            if (!ep.isEmpty() &&
                std::any_of(m_state.comps.begin(),m_state.comps.end(),[key=ep.toStdString()](const auto& part) {
                    return part.kind=="SHUNT" && (part.c==key || part.d==key);
                }))
                ep.clear(); // the inserted sense shank already occupies this aperture
        }
    }
    const QString destination=ep.isEmpty() ? (shuntSurface ? "Shunt · sin contacto de medida" : "Aislante · sin contacto") :
        (hit.part.empty() ? QString() : hit.label()+" · ") + holeLabel(ep);
    if (!place) {
        const auto hover=hit.part.empty() ? ep : QString();
        if (hover!=m_hoveredHole) { m_hoveredHole=hover; emit stateChanged(); }
        return destination;
    }
    if (scope) {
        placeScopeContact(ep,destination,hit,farJaw);
        return destination;
    }
    (red ? m_redTouch : m_blackTouch)=hit;
    (red ? m_state.dmm.probeR : m_state.dmm.probeB)=ep.toStdString();
    recompute((red ? "DMM +: " : "DMM COM: ")+destination);
    return destination;
}

QString LabBridge::clickBreadboardPoint(double wx, double wy, double wz) {
    QString ep = nearestBreadboardEndpoint(wx, wy, wz);
    if (ep.isEmpty()) {
        m_notice = "Fuera de los orificios de la protoboard";
        emit stateChanged();
        return m_notice;
    }
    m_hoveredHole=ep; // Touch and keyboard-generated clicks may have no preceding hover.
    if (m_activeTool=="wire_bend") return editBreadboardWireBend(ep);
    if (m_activeTool=="trace_net") {
        if (ep.startsWith("H:") || ep.startsWith("RAIL:")) {
            m_tracedHole=ep;
            m_notice=QStringLiteral("%1 · Sin modificar el circuito. Pulse Esc para salir.").arg(holeLabel(ep));
        } else m_notice=QStringLiteral("Elija un orificio o riel de la placa.");
        emit stateChanged();
        return m_notice;
    }

    if (m_activeTool=="tool_caliper") {
        if (!caliperSocket(ep)) {
            m_hoveredHole=ep;
            m_notice="Borne elevado: el calibre mide entre centros de orificios en el plano de la placa";
        } else {
            if (m_caliperA.isEmpty() || !m_caliperB.isEmpty()) {
                m_caliperA=ep;
                m_caliperB.clear();
            } else {
                m_caliperB=ep;
            }
            m_hoveredHole=ep;
            m_notice=m_caliperB.isEmpty() ? "Calibre: seleccione el segundo centro"
                                          : "Calibre: clic para otra medida, Esc para salir";
        }
        emit stateChanged();
        return m_notice; // No transaction, recomputation, net or component.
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
    if (scopeToolSelected()) {
        placeScopeContact(ep,holeLabel(ep),{},{});
        return m_notice;
    }
    if (m_activeTool == "dmm_r") {
        m_redTouch={};
        m_state.dmm.probeR = ep.toStdString();
        recompute("Punta roja DMM -> " + QString::fromStdString(lab::endpointLabel(ep.toStdString())));
        return m_notice;
    }
    if (m_activeTool == "dmm_b") {
        m_blackTouch={};
        m_state.dmm.probeB = ep.toStdString();
        recompute("Punta negra DMM -> " + QString::fromStdString(lab::endpointLabel(ep.toStdString())));
        return m_notice;
    }
    if (m_activeTool == "leg") {
        const auto target=ep.toStdString();
        if (!m_liftId.isEmpty()) {
            for (auto& c:m_state.comps) if (c.id==m_liftId.toStdString() && !c.lifted.empty()) {
                auto& terminal=c.lifted=="a"?c.a:c.b;
                if ((c.lifted=="a"?c.b:c.a)==target || occupiedBreadboardSocket(target)) {
                    m_notice="Ese orificio ya tiene una patilla o un cable. Elija otro libre.";
                    emit stateChanged();
                    return m_notice;
                }
                pushUndoSnapshot();
                terminal=target;
                (c.lifted=="a" ? c.pinADisconnected : c.pinBDisconnected)=false;
                c.lifted.clear();m_liftId.clear();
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
            if (c.lifted!=leg && !(leg=="a" ? c.pinADisconnected : c.pinBDisconnected))
                pushUndoSnapshot();
            c.lifted=leg; m_liftId=QString::fromStdString(c.id);
            if (m_schematicActive) m_selectedCompId=m_liftId;
            recompute(m_liftId+": patilla libre. Clic para reinsertar");
            return m_notice;
        }
        m_notice="Seleccione el orificio exacto de una patilla";emit stateChanged();return m_notice;
    }
    if (m_activeTool == "inspect") {
        if (m_schematicActive) {
            // An occupied socket is unambiguous only when exactly one
            // physical pin is there. Never guess from a shared copper strip.
            const auto hole=ep.toStdString();
            QString target;
            for (const auto& c : m_state.comps) {
                if (c.a!=hole && c.b!=hole && c.c!=hole && c.d!=hole && c.e!=hole) continue;
                if (!target.isEmpty()) { target.clear(); break; }
                target=QString::fromStdString(c.id);
            }
            setSelectedCompId(target);
        }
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
    // Physical pin hit takes priority over a newer component sharing the same breadboard clip.
    // Only fall back to shared-net lookup when clicking an empty hole on the same strip (R9 rescue).
    const auto componentAtHole = [&]() -> QString {
        const std::string physical = ep.toStdString();
        for (auto it = m_state.comps.rbegin(); it != m_state.comps.rend(); ++it) {
            if (it->a == physical || it->b == physical || (!it->c.empty() && it->c == physical))
                return QString::fromStdString(it->id);
        }
        const std::string net = lab::rawNetOfEndpoint(physical);
        for (auto it = m_state.comps.rbegin(); it != m_state.comps.rend(); ++it) {
            if (lab::rawNetOfEndpoint(it->a) == net || lab::rawNetOfEndpoint(it->b) == net ||
                (!it->c.empty() && lab::rawNetOfEndpoint(it->c) == net))
                return QString::fromStdString(it->id);
        }
        return {};
    };
    if (m_activeTool == "remove") {
        const QString cid = componentAtHole();
        if (!cid.isEmpty()) {
            removeComponent(cid);
            return m_notice;
        }
        m_notice = "Ningún componente conectado a ese orificio";
        emit stateChanged();
        return m_notice;
    }
    // A conductor already in a hole is different from a conductor on the
    // same copper strip. Only the former prevents insertion. Keep the first
    // valid terminal through an unsuccessful attempt at the second.
    const auto contact=breadboardContact(ep);
    const bool sourceLead=m_activeTool=="PSU_CH1_POS" || m_activeTool=="PSU_CH1_NEG";
    if (sourceLead && contact.isEmpty()) {
        m_notice=QStringLiteral("Elija un orificio o riel libre para conectar CH1.");
        emit stateChanged();
        return m_notice;
    }
    if (sourceLead && !contact.value("sourceLead").toString().isEmpty()) {
        m_notice=QStringLiteral("%1 ya usa %2. Retire ese cable o añada un puente en la misma tira.")
                     .arg(contact.value("sourceLabel").toString(),contact.value("sourceLead").toString());
        emit stateChanged();
        return m_notice;
    }
    if (contact.value("blocked").toBool()) {
        m_notice=QStringLiteral("%1 está ocupado por %2.").arg(holeLabel(ep),contact.value("owner").toString());
        const auto alternative=contact.value("alternativeLabel").toString();
        if (!alternative.isEmpty()) m_notice+=QStringLiteral(" En esa tira está libre %1.").arg(alternative);
        emit stateChanged();
        return m_notice;
    }
    // The bench may have been edited in another view since clicking A.
    if (!m_pendingHoleA.isEmpty() && breadboardContact(m_pendingHoleA).value("blocked").toBool()) {
        m_notice=QStringLiteral("El origen %1 ya está ocupado. Seleccione otro orificio.").arg(holeLabel(m_pendingHoleA));
        m_pendingHoleA.clear();
        rebuildDynamicMeshes();
        emit stateChanged();
        return m_notice;
    }
    // A repeated press on A isn't a valid second terminal. Retain the
    // origin just as for an occupied destination; Escape cancels explicitly.
    if (m_pendingHoleA==ep) {
        m_notice=QStringLiteral("%1 sigue como origen. Elija otro orificio o pulse Esc para cancelar.")
                     .arg(holeLabel(ep));
        emit stateChanged();
        return m_notice;
    }
    if (sourceLead) {
        // One click is the board end; the other end was chosen in the
        // catalogue. addWire creates exactly one undo entry, without
        // changing output state, voltage, channel 2 or the earth terminal.
        const auto terminal=m_activeTool;
        if (addWire(terminal,ep,terminal=="PSU_CH1_POS"?0:1)) setActiveTool("inspect");
        return m_notice;
    }
    if (m_activeTool == "move") {
        if (m_movingCompId.isEmpty()) {
            m_movingCompId = componentAtHole();
            if (!m_movingCompId.isEmpty()) {
                m_pendingHoleA.clear();
                m_hoveredHole = ep;
                m_notice = QString("Moviendo %1 -> clic en nuevo terminal A").arg(m_movingCompId);
                rebuildDynamicMeshes();
                emit stateChanged();
                return m_notice;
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

QStringList LabBridge::v4PackageOptions(const QString& familyId) const {
    return package_view::options(familyId);
}

QVariantMap LabBridge::v4PackagePreview(const QString& familyId, int index) {
    return package_view::preview(this,familyId,index);
}

void LabBridge::rebuildDynamicMeshes() {
    // An electrical adjustment need not tear down hundreds of Qt Quick 3D
    // nodes if every mesh and material is unchanged.
    const auto previous = std::move(m_dynamicMeshes);
    m_dynamicMeshes.clear();
    m_dmmTargets.clear();
    m_generatedLeads.clear();
    CableSweeps cables(this, m_dynamicMeshes, previous);
    if (!m_hasAssets) return;

    // 1. Componentes en protoboard (H06: resistencias EIA, capacitores, diodos con patas dentro de hoyos reales)
    using package::Shape;
    const auto shaped = [this](QVariantMap part, Shape shape, double coat=0.) {
        part["packageGeometry"]=QVariant::fromValue(package::geometry(this,shape));
        if (coat>0.) part["coat"]=coat;
        return part;
    };
    const auto ledOffset=[](int pin,bool mixed) {
        return mixed?(pin-1.5f)*.00127f:(pin-.5f)*.00254f;
    };
    // The pin crosses the socket normally. Keep its section inside the
    // aperture straight even when the legs fan out above the board.
    const auto ledPin=[&](const std::string& endpoint,const QVector3D& hole,const QVector3D& normal,
                          const QVector3D& contact,const QVector3D& up,const QVector3D& outward,bool lifted) {
        constexpr float radius=.00021f;
        const auto end=contact+up*.00018f; // inside the matching stamped lead frame
        const auto delta=end-hole;
        const float height=QVector3D::dotProduct(delta,normal);
        const bool straight=!lifted && height>0.f && (delta-normal*height).lengthSquared()<1.e-12f;
        const auto start=lifted?hole+normal*.007f+outward*.0016f:hole-normal*.0035f;
        const auto knee=straight?end:(lifted?start+normal*.00068f:hole+normal*.00103f);
        auto pin=makeSegment("cyl",start,knee,radius,"#C2C6C7",.83,.24);
        if (lifted) {
            auto marker=makeSphere(start,.00067,"#E48B19",.1,.2);
            marker["freeLead"]=true;
            marker["liftM"]=QVector3D::dotProduct(start-hole,normal);
            m_dynamicMeshes.append(marker);
        } else if (endpoint.rfind("H:",0)==0 || endpoint.rfind("RAIL:",0)==0) {
            pin["fitEndpoint"]=QString::fromStdString(endpoint);
            pin["fitSurface"]=QVariant::fromValue(hole);
        }
        m_dynamicMeshes.append(pin);
        if (straight) return;
        // A continuous metal sweep tangent to the socket at one end and
        // the actual package frame at the other. It is not a jumper wire.
        const float reach=std::clamp((end-knee).length()*.32f,.00055f,.00245f);
        const auto begin=knee-normal*.00006f;
        const auto count=m_dynamicMeshes.size();
        cables.add({{begin,begin+normal*reach,end-up*reach,end,12}},radius,"#C2C6C7");
        if (m_dynamicMeshes.size()>count) {
            auto stem=m_dynamicMeshes.last().toMap();
            stem["metal"]=.83;
            stem["rough"]=.24;
            stem["formedLedPin"]=true;
            m_dynamicMeshes.last()=stem;
        }
    };
    const auto drawLed = [&](const QVector3D& foot, const QVector3D& up, const QVector3D& axis,
                             const QColor& rgb, double light, bool mixed) {
        // Ø5 mm epoxy, flanged base, stamped lead frame, recessed die and a
        // single round-top lens. A dark die cannot emit without solved current.
        const QColor resin=rgb.darker(110);
        const auto emission=[&](QVariantMap& part,double gain) {
            part["er"]=light*gain*rgb.redF();
            part["eg"]=light*gain*rgb.greenF();
            part["eb"]=light*gain*rgb.blueF();
            part["lamp"]=true;
        };
        auto skirt=makeSegment("cyl",foot,foot+up*.001f,.0029,resin.name(),0.,.21);
        const auto side=QVector3D::crossProduct(axis,up).normalized();
        if (!side.isNull())
            skirt.insert(quatToMap(QQuaternion::fromAxes(QVector3D::crossProduct(up,side),up,side).normalized()));
        emission(skirt,.53);
        m_dynamicMeshes.append(shaped(skirt,Shape::LedFlange,.58));
        // Contacts are visibly separate, including the four-pin RGB housing.
        const int pins=mixed?4:2;
        for (int j=0;j<pins;++j) {
            const float offset=ledOffset(j,mixed);
            const float height=j==pins-1?.00456f:.0041f;
            const auto pin=foot+axis*offset;
            m_dynamicMeshes.append(makeBox(pin+up*(height*.5f),axis,up,
                                           .00042,height,.00042,"#B9BCC0",.79,.23));
        }
        const auto cup=foot+up*.00422f;
        const auto shelf=ledOffset(pins-1,mixed);
        m_dynamicMeshes.append(makeBox(foot+axis*(shelf*.5f)+up*.00425f,axis,up,
                                        shelf,.00027,.00053,"#B9BCC0",.79,.23));
        m_dynamicMeshes.append(shaped(makeSegment("cyl",cup,cup+up*.00078f,.00116,
                                                   "#D8C99D",.89,.20),Shape::Reflector));
        const auto chip=cup+up*.00043f;
        auto die=makeBox(chip,axis,up,.00062,.00028,.00062,"#734933",.46,.22);
        emission(die,3.1);
        m_dynamicMeshes.append(die);
        if (!mixed) {
            // Gold bond arches over the reflector rim to the die pad.
            const auto wire=foot+axis*ledOffset(0,false)+up*.00408f;
            const auto pad=chip+up*.00013f;
            const auto count=m_dynamicMeshes.size();
            cables.add({{wire,wire+up*.00257f,pad+up*.00104f,pad,10}},.000021f,"#D9B65E");
            if (m_dynamicMeshes.size()>count) {
                auto bond=m_dynamicMeshes.last().toMap();
                bond["metal"]=.90; bond["rough"]=.22; bond["formedComponentPin"]=true;
                m_dynamicMeshes.last()=bond;
            }
        }
        QColor tint=resin;
        tint.setAlpha(mixed?154:207);
        auto lens=makeSegment("cyl",foot+up*.00096f,foot+up*.0086f,.00245,
                              tint.name(QColor::HexArgb),0.,.13);
        lens["glass"]=true;
        emission(lens,1.43);
        m_dynamicMeshes.append(shaped(lens,Shape::Lens,.81));
    };
    std::set<std::string> switchTabs;
    double red=0.,green=0.,blue=0.;
    bool rgbFound=false;
    QVector3D commonPos,commonNormal,commonAxis;
    const lab::BenchComp* rgbParts[3]{};
    // Fig. 1: a panel control and a 10 mm can do not fit on the same
    // 10.16 mm strip. Fold the five leads, never move their socket ends.
    const bool p9Figure1=m_state.tecLabId=="lab9_led_fuse_protection" ||
                         m_state.tecLabId=="lab9_pot_resistance";
    bool p9Pot=false, p9Can=false, p9Free=false, p9Input=false, p9Button=false;
    const bool p9XY=m_state.tecLabId=="lab9_scope_diode_xy";
    const bool p9Figure2=p9XY || m_state.tecLabId=="lab9_scope_divider";
    bool p9R2=false;
    for (const auto& part:m_state.comps) {
        if (p9Figure2 && part.id=="R2" && part.kind=="POT" && part.lifted.empty() &&
            !part.pinADisconnected && !part.pinBDisconnected)
            p9R2=part.a=="H:8:10" && part.b=="H:8:8" && part.c=="H:8:9";
        if (p9Figure1 && part.lifted.empty() && !part.pinADisconnected && !part.pinBDisconnected) {
            if (part.id=="P1" && part.kind=="POT")
                p9Pot=part.a=="H:0:19" && part.b=="H:0:17" && part.c=="H:0:18";
            if (part.id=="C2" && part.kind=="CP")
                p9Can=part.a=="H:3:17" && part.b=="H:3:19";
            if (part.id=="C1" && part.kind=="C")
                p9Input=part.a=="H:1:11" && part.b=="H:5:11";
            if (part.id=="S1" && part.kind=="SW")
                p9Button=part.a=="H:3:6" && part.b=="H:3:11";
            // An older layout has R1.b under the new C2.a bend.
            if (part.id=="R1" && part.kind=="R")
                p9Free=part.a=="H:4:11" && part.b=="H:1:17";
        }
        if (part.kind!="LED" || part.tag!="RGB") continue;
        const int n=part.id=="LED_R"?0:part.id=="LED_G"?1:part.id=="LED_B"?2:-1;
        if (n>=0) rgbParts[n]=&part;
    }
    // Only a true shared cathode is one four-pin device. Individual
    // channels edited onto distinct returns must keep their actual leads.
    const bool sharedRgb=rgbParts[0] && rgbParts[1] && rgbParts[2] &&
        rgbParts[0]->b==rgbParts[1]->b && rgbParts[1]->b==rgbParts[2]->b;
    for (size_t index=0; index<m_state.comps.size(); ++index) {
        const auto& c=m_state.comps[index];
        const double light=index<m_output.compDiags.size()?m_output.compDiags[index].ledLight:0.;
        QVector3D tanA, tanB;
        QVector3D pA = resolveEndpoint3D(c.a, tanA);
        QVector3D pB = resolveEndpoint3D(c.b, tanB);
        QVector3D dir = pB - pA;
        double span = dir.length();
        if (span < 1e-4) continue;
        const qsizetype firstPartMesh = m_dynamicMeshes.size();
        QVector3D ax = dir.normalized();
        float bodyH = 0.0055f;
        QVector3D topA = pA + tanA * bodyH;
        QVector3D topB = pB + tanB * bodyH;
        QVector3D dipA = pA - tanA * 0.0035f;
        QVector3D dipB = pB - tanB * 0.0035f;

        const bool dipPackage=c.kind=="OPAMP" || c.kind=="NE555" || c.kind=="LM3914" || c.kind=="GATE";
        for (bool a:{true,false}) {
            if (c.kind=="LED" || dipPackage) break;
            if (a ? !(c.lifted=="a" || c.pinADisconnected) : !(c.lifted=="b" || c.pinBDisconnected)) continue;
            const auto normal=a?tanA:tanB;
            const auto foot=a?pA:pB;
            auto& end=a?dipA:dipB; auto& bend=a?topA:topB;
            // Leave the hole visible. The free tip is laterally displaced, 7 mm above it.
            end=foot+normal*.007f+(a?-ax:ax)*.0025f;
            bend=foot+normal*.013f;
            auto ring=makeSphere(end,.00125,"#E48B19",.1,.2);
            ring["freeLead"]=true;ring["liftM"]=QVector3D::dotProduct(end-foot,normal);
            ring["freeEndpoint"]=QString::fromStdString(a?c.a:c.b);
            m_dynamicMeshes.append(ring);
        }
        if (sharedRgb && (&c==rgbParts[0] || &c==rgbParts[1] || &c==rgbParts[2])) {
            // Derive the package from its actual four holes; never use a
            // fixed board address or duplicate the common cathode.
            if (!rgbFound) {
                QVector3D normal,anodes[3];
                bool loose=false,commonLoose=false;
                for (int j=0;j<3;++j) {
                    const auto& part=*rgbParts[j];
                    anodes[j]=resolveEndpoint3D(part.a,normal);
                    loose=loose || part.pinADisconnected || part.lifted=="a";
                    commonLoose=commonLoose || part.pinBDisconnected || part.lifted=="b";
                }
                commonNormal=tanB;
                commonAxis=(pB-anodes[0]).normalized();
                if (commonAxis.isNull()) commonAxis=m_assets.breadboard.axisX;
                commonPos=(anodes[0]+anodes[1]+anodes[2]+pB)*.25f+
                          commonNormal*((loose || commonLoose)?.0108f:.0076f);
                ledPin(c.b,pB,tanB,commonPos+commonAxis*ledOffset(3,true),commonNormal,commonAxis,commonLoose);
                rgbFound=true;
            }
            const int pin=c.id=="LED_R"?0:c.id=="LED_G"?1:2;
            ledPin(c.a,pA,tanA,commonPos+commonAxis*ledOffset(pin,true),commonNormal,
                   pin<2?-commonAxis:commonAxis,c.pinADisconnected || c.lifted=="a");
            if (c.id=="LED_R") red=light;
            if (c.id=="LED_G") green=light;
            if (c.id=="LED_B") blue=light;
            continue;
        }
        // Package pitch is independent of the stored endpoints. Only the
        // formed leads span the remaining distance between breadboard holes.
        const bool do201Diode=c.kind=="D" && c.subtype.rfind("1N540", 0)==0;
        const bool smdSmaDiode=c.kind=="SCHOTTKY" && (c.subtype=="SS14" || c.subtype=="SS12" || c.subtype=="SS16");
        const bool smdSmcDiode=c.kind=="SCHOTTKY" && (c.subtype=="SS34" || c.subtype=="SS32" || c.subtype=="SS36");
        const bool smdSot23=(c.kind=="NMOS" && c.subtype=="AO3400A") ||
                            (c.kind=="ZENER" && c.subtype=="BZX84") ||
                            (c.kind=="JFET" && (c.subtype=="J201" || c.subtype=="MMBFJ201"));
        const bool powerTo3=(c.kind=="BJT_NPN" && c.subtype=="2N3055") ||
                            (c.kind=="BJT_PNP" && c.subtype=="MJ2955");
        const bool powerBjt=(c.kind=="BJT_NPN" && c.subtype=="TIP31") ||
                            (c.kind=="BJT_PNP" && c.subtype=="TIP32");
        constexpr double kDo201DiamMm = 5.20, kDo201LenMm = 9.00;
        constexpr double kSmaLenMm = 4.50, kSmaWidMm = 2.60, kSmaHeightMm = 2.15;
        constexpr double kSmcLenMm = 6.90, kSmcWidMm = 5.90, kSmcHeightMm = 2.30;
        constexpr double kSot23LenMm = 2.90, kSot23WidMm = 1.30, kSot23HeightMm = 1.00;
        constexpr double kTo3FlangeLenMm = 39.40, kTo3CanDiamMm = 20.60, kTo3CanHeightMm = 8.50;
        const bool rectifier=c.kind=="D" && (c.subtype=="1N4001" || c.subtype=="1N4001G" || c.subtype=="1N4002" ||
                                             c.subtype=="1N4003" || c.subtype=="1N4004" || c.subtype=="1N4005" ||
                                             c.subtype=="1N4006" || c.subtype=="1N4007" || do201Diode);
        const bool axialDiode=!smdSot23 && (c.kind=="D" || c.kind=="ZENER" || c.kind=="SCHOTTKY" || c.kind=="VARACTOR");
        const bool largeDiode=rectifier || c.kind=="ZENER" || c.kind=="SCHOTTKY";
        const bool epoxyDiode=rectifier || c.kind=="SCHOTTKY";
        const bool powerMos=(c.kind=="NMOS" || c.kind=="PMOS") &&
                            (c.subtype=="IRF540N" || c.subtype=="IRF540" || c.subtype=="IRLZ44N" || c.subtype=="IRF9540N");
        const bool powerTab=c.kind=="IGBT" || c.kind=="TRIAC" ||
                            (c.kind=="REGULATOR" && c.subtype!="TL431" && c.subtype!="LM4040" && c.subtype!="REF02") ||
                            powerMos || powerBjt || powerTo3;
        const bool smallSignal=!powerMos && !powerBjt && !powerTo3 &&
                               (smdSot23 || c.kind=="BJT_NPN" || c.kind=="BJT_PNP" || c.kind=="NMOS" ||
                                c.kind=="PMOS" || c.kind=="SCR" || c.kind=="JFET" ||
                                (c.kind=="REGULATOR" && (c.subtype=="TL431" || c.subtype=="LM4040")));
        const bool powerBlock=c.kind=="R" && c.ratedPowerW>=5.;
        const double leadRadius=largeDiode?.00040:powerTab?.00032:c.kind=="L" || c.kind=="CP"?.00035:
                                c.kind=="R" || c.kind=="FUSE"?.00030:axialDiode || c.kind=="C"?.00025:
                                c.kind=="SHUNT" ? kelvinShankRadius : .00021;
        const auto lead = [&](const QVector3D& a, const QVector3D& b) {
            if ((b-a).lengthSquared()>1.e-12f)
                m_dynamicMeshes.append(makeSegment("cyl",a,b,leadRadius,"#C6C9CA",.82,.24));
        };
        // Keep free, tilted and instrument-mounted parts on their existing
        // supports. Socket bends below apply only to seated board terminals.
        const auto socket=[](const std::string& ep) {
            return ep.starts_with("H:") || ep.starts_with("RAIL:");
        };
        const bool seated=c.lifted.empty() && !c.pinADisconnected && !c.pinBDisconnected &&
                          socket(c.a) && socket(c.b) && std::abs(QVector3D::dotProduct(ax,tanA))<.0001f;
        const bool bendAxial=seated && ((c.kind=="R" && !powerBlock) || axialDiode ||
                                           c.kind=="L" || c.kind=="FUSE") && span>=.0025;
        const bool bendSwitch=seated && c.kind=="SW";
        const bool radialMount=powerTab || smallSignal || powerBlock || c.kind=="POT" ||
                               c.kind=="C" || c.kind=="CP" || c.kind=="NTC" || c.kind=="LDR" ||
                               c.kind=="XTAL" || c.kind=="SHUNT" || c.kind=="MCU_BOARD" ||
                               c.kind=="RISCV" || c.kind=="FPGA" || c.kind=="MEM_IC" ||
                               c.kind=="ECG_MOD" || c.kind=="PLC_MOD" || c.kind=="VLSI_DIE" ||
                               c.kind=="HEATSINK" || c.kind=="INAMP_IC" || c.kind=="RF_IC" ||
                               c.kind=="MSI_IC" || c.kind=="VINST_POD" || c.kind=="RF_MOD" ||
                               c.kind=="PCB_COUPON" || c.kind=="PHYS_RIG";
        if (c.kind!="LED" && c.kind!="BATTERY" && !dipPackage && !bendAxial && !bendSwitch && !(seated && radialMount)) {
            lead(dipA,topA);
            lead(dipB,topB);
            for (const auto& p : {topA,topB})
                m_dynamicMeshes.append(makeSphere(p,leadRadius*1.02,"#C6C9CA",.82,.24));
        }

        auto mid = (topA + topB) * 0.5f;
        if (seated && p9R2 && c.id=="R2")
            mid+=m_assets.breadboard.axisX*.007f-m_assets.breadboard.axisY*.013f;
        // Raise the C1 seal over S1's cover without moving either socket.
        if (seated && p9Input && p9Button && c.id=="C1") mid+=tanA*.0012f;
        if (seated && p9Free && p9Pot && p9Can) {
            constexpr float setback=.0085f;
            if (c.id=="P1") mid+=m_assets.breadboard.axisY*setback;
            if (c.id=="C2") mid-=m_assets.breadboard.axisY*setback;
        }
        const double envelope=c.kind=="R"?.0063:axialDiode?(largeDiode?.0052:.004):
                              c.kind=="L"?.011:c.kind=="FUSE"?.020:.0115;
        const auto bodyLen=static_cast<float>(std::min(span*.82,envelope));
        const auto at=[&](float station){ return mid+ax*(bodyLen*(station-.5f)); };
        const auto bStart=at(0), bEnd=at(1);
        // Keep the inserted portion straight and perpendicular to the board.
        // Swept metal belongs to the component, never to an instrument trace.
        const auto formedPin=[&](const QVector3D& hole,const QVector3D& knee,
                                 std::initializer_list<CableSpan> bends) {
            lead(hole-tanA*.0035f,knee+tanA*.00002f);
            const auto count=m_dynamicMeshes.size();
            cables.add(bends,static_cast<float>(leadRadius),"#BCC0C2");
            if (m_dynamicMeshes.size()>count) {
                auto metal=m_dynamicMeshes.last().toMap();
                metal["metal"]=.82; metal["rough"]=.24; metal["formedComponentPin"]=true;
                m_dynamicMeshes.last()=metal;
            }
        };
        const auto axialLeads=[&]() {
            if (!bendAxial) {
                lead(topA,bStart);
                lead(bEnd,topB);
                return;
            }
            // A quarter-circle tangent to both shank and body, with enough
            // wire inside the end seal to stay continuous at short pitches.
            for (float sign : {-1.f,1.f}) {
                const auto hole=sign<0?pA:pB;
                const auto corner=sign<0?topA:topB;
                const auto along=ax*(-sign);
                const auto end=(sign<0?bStart:bEnd)+along*std::min(.00041f,bodyLen*.18f);
                const float radius=std::min(.00122f,(end-corner).length()*.87f);
                const auto knee=corner-tanA*radius;
                const auto shoulder=corner+along*radius;
                const float handle=radius*.55228475f;
                const auto third=(end-shoulder)/3.f;
                formedPin(hole,knee,{{knee,knee+tanA*handle,shoulder-along*handle,shoulder,6},
                                     {shoulder,shoulder+third,end-third,end,1}});
                if (c.kind=="R" || axialDiode) {
                    const DmmTouch terminal{c.id,c.a,c.b,sign>0 ? DmmTouch::Leg::B : DmmTouch::Leg::A,
                                            {},{},c.kind,c.subtype,{},{}};
                    m_dmmTargets.push_back({terminal,hole,knee,float(leadRadius)});
                    if (m_dynamicMeshes.last().toMap().value("formedComponentPin").toBool())
                        m_dmmTargets.push_back({terminal,knee,end,float(leadRadius),m_dynamicMeshes.size()-1});
                }
            }
        };
        // The seal is a point INSIDE the package: never stop at the nominal
        // underside of a chamfer. With ordinary pitch one straight shank
        // replaces four objects. A different pitch gets a guided metal sweep.
        const auto radialPin=[&](const QVector3D& hole,const QVector3D& normal,
                                 const QVector3D& oldKnee,const QVector3D& seal,float jog=0.f) {
            if (!seated || !radialMount || QVector3D::dotProduct(tanA,normal)<.999f) {
                lead(oldKnee,seal);
                return;
            }
            const auto shift=seal-hole;
            const float rise=QVector3D::dotProduct(shift,tanA);
            const auto run=shift-tanA*rise;
            if (run.lengthSquared()<1.e-12f && jog==0.f) {
                lead(hole-normal*.0035f,seal);
                return;
            }
            const auto knee=hole+normal*std::min(.00332f,.53f*rise);
            const float height=QVector3D::dotProduct(seal-knee,tanA);
            const auto side=QVector3D::crossProduct(ax,tanA).normalized();
            if (jog!=0.f) {
                // A legacy project can order its holes differently than a
                // TO-220 leadframe. Separate crossings in depth, not by
                // swapping the saved nets or fanning bare legs into one lead.
                const auto lane=(knee+seal)*.5f+side*jog;
                const auto ease=(seal-knee)*.17f;
                const auto handle=tanA*(height*.24f);
                formedPin(hole,knee,{{knee,knee+handle,lane-ease,lane,6},
                                     {lane,lane+ease,seal-handle,seal,6}});
            } else if (run.length()>height) {
                const auto along=run.normalized();
                const float r=height*.5f;
                const auto left=knee+(tanA+along)*r,right=seal-(tanA+along)*r;
                const auto third=(right-left)/3.f;
                const float h=.55228475f*r;
                formedPin(hole,knee,{{knee,knee+tanA*h,left-along*h,left,5},
                                     {left,left+third,right-third,right,1},
                                     {right,right+along*h,seal-tanA*h,seal,5}});
            } else {
                const auto handle=tanA*(height*.44f);
                formedPin(hole,knee,{{knee,knee+handle,seal-handle,seal,8}});
            }
        };
        const auto radialLeads=[&](float halfPitch, float height) {
            for (int sign : {-1,1}) {
                const auto seal=mid+ax*(sign*halfPitch)+tanA*height;
                radialPin(sign<0?pA:pB,sign<0?tanA:tanB,sign<0?topA:topB,seal);
            }
        };
        const auto printFace=[&](Shape mark,const QVector3D& center,const QVector3D& right,
                                 const QVector3D& vertical,float width,float height) {
            m_dynamicMeshes.append(shaped(makeBox(center,right,vertical,width,height,.00002,
                                                   "#C6C5BC",0.,.59),mark));
        };

        if (c.kind == "R") {
            const bool burned=(c.failure=="burned");
            if (powerBlock) {
                radialLeads(.00750f,.00179f);
                // Cement/ceramic wirewound power resistor block (5W-100W)
                const auto base = mid + tanA * .0016f;
                const QString ceramic = burned ? "#3A2C25" : "#E8E5DD";
                m_dynamicMeshes.append(shaped(makeBox(base + tanA * .0030f, ax, tanA,
                                                      .0180, .0064, .0064, ceramic, .02, burned ? .92 : .64), Shape::BeveledBox));
                // Distinguish the rough poured fill from its ceramic wall.
                m_dynamicMeshes.append(shaped(makeBox(base+tanA*.00620f,ax,tanA,.01654,.00009,
                    .00510,burned?"#231C19":"#B6B0A0",0.,.84),Shape::BeveledBox));
            } else {
                axialLeads();
                const bool precision=c.tolPct>0. && c.tolPct<=2.;
                const QString enamel=burned?"#37271F":precision?"#6DABB9":"#E3C994";
                // The end seals and painted bands occlude the embedded parts of the wire.
                m_dmmTargets.push_back({{},bStart,bEnd,.00128f});
                auto body=makeSegment("cyl",bStart,bEnd,.00125,enamel,0.,burned?.88:.35);
                m_dynamicMeshes.append(shaped(body,Shape::Resistor,burned?0.:.26));
                if (burned) {
                    auto scorch=makeSegment("cyl",at(.235f),at(.762f),.00128,"#211B17",0.,.94);
                    scorch["burnedComp"]=true;
                    m_dynamicMeshes.append(shaped(scorch,Shape::GlassDiode));
                } else {
                    for (const auto& band : resistorColorBands(c.nominal,c.tolPct)) {
                        const bool metal=band.tint=="#D4AF37" || band.tint=="#B5BABD";
                        const auto radius=band.start<.21f || band.start>.79f?.001268:.001143;
                        auto ink=makeSegment("cyl",at(band.start),at(band.start+band.width),
                                              radius,band.tint,metal?.62:.0,metal?.26:.37);
                        m_dynamicMeshes.append(shaped(ink,Shape::InkBand,.21));
                    }
                }
            }
        } else if (c.kind == "POT") {
            // Panel-mount rotary potentiometer (with shaft & white index line linked to potPos across 270 deg)
            // for EL-2110 Labs 4 & 9 or explicit PANEL_POT subtype; upright Bourns trimmer otherwise.
            const bool isPanelPot = (c.subtype == "PANEL_POT" || c.subtype == "ROTARY" ||
                m_state.tecLabId == "lab4_wheatstone" ||
                m_state.tecLabId.rfind("lab9_", 0) == 0);
            radialLeads(.00254f,.00105f);
            const auto base=mid+tanA*.0007f;
            if (isPanelPot) {
                const auto bodyTop = base + tanA * .0076f;
                const auto bushingTop = bodyTop + tanA * .0048f;
                const auto knobBase = bushingTop + tanA * .0006f;
                const auto knobTop = knobBase + tanA * .0088f;
                // Cylindrical dark phenolic housing + metallic threaded bushing & hex nut
                m_dynamicMeshes.append(shaped(makeSegment("cyl", base, bodyTop, .0072, "#20252C", .18, .44), Shape::SleevedDisc));
                m_dynamicMeshes.append(shaped(makeSegment("cyl", bodyTop - tanA*.0003f, bodyTop + tanA*.0004f, .0074, "#B8C0C6", .82, .28), Shape::Rim));
                m_dynamicMeshes.append(makeSegment("cyl", bodyTop, bushingTop, .0034, "#C4C9CC", .85, .24));
                // Keep the shaft seated in both the bushing and the rotating skirt.
                m_dynamicMeshes.append(makeSegment("cyl", bushingTop - tanA*.0002f,
                                                    knobBase + tanA*.0003f, .0024, "#9CA4AB", .82, .25));
                // Skirted rotary knob with angular pointer rotating across 270 deg (-135..+135) with potPos
                m_dynamicMeshes.append(shaped(makeSegment("cyl", knobBase, knobTop, .0054, "#1A1E24", .08, .42), Shape::SleevedDisc));
                m_dynamicMeshes.append(shaped(makeSegment("cyl", knobTop - tanA*.0006f, knobTop + tanA*.0002f, .0051, "#2A303A", .12, .34), Shape::Rim));
                const float angDeg = static_cast<float>(-135.0 + std::clamp(c.potPos, 0.0, 1.0) * 270.0);
                const auto ptrDir = QQuaternion::fromAxisAndAngle(tanA, angDeg).rotatedVector(ax);
                m_dynamicMeshes.append(makeBox(knobTop + tanA*.00035f + ptrDir*.0021f, ptrDir, tanA, .0042, .00045, .00085, "#F8FAFC", .02, .22));
            } else {
                m_dynamicMeshes.append(shaped(makeBox(base+tanA*.00475f,ax,tanA,.00953,.0095,.00483,
                                                       "#175698",.0,.39),Shape::BeveledBox,.12));
                m_dynamicMeshes.append(shaped(makeBox(base+tanA*.00043f,ax,tanA,.00957,.00075,.0049,
                                                       "#113052",.0,.45),Shape::BeveledBox));
                m_dynamicMeshes.append(shaped(makeBox(base+tanA*.00967f,ax,tanA,.00936,.00036,.00462,
                                                       "#296DAC",.0,.37),Shape::BeveledBox,.12));
                const auto seat=base+tanA*.00985f+ax*.003f;
                const auto head=seat+tanA*.0011f;
                m_dynamicMeshes.append(makeSegment("cyl",seat,seat+tanA*.00013f,.00139,"#142C45",.05,.44));
                m_dynamicMeshes.append(shaped(makeSegment("cyl",seat,head,.001095,"#C99949",.83,.25),Shape::Rim));
                const auto slot=QQuaternion::fromAxisAndAngle(tanA,static_cast<float>(c.potPos*155.)).rotatedVector(ax);
                m_dynamicMeshes.append(makeBox(head+tanA*.00002f,slot,tanA,.00189,.000057,.00028,"#50371B",.35,.54));
            }
            if (!c.c.empty()) {
                QVector3D tanC;
                const auto pC=resolveEndpoint3D(c.c,tanC), topC=pC+tanC*bodyH;
                if (!seated || QVector3D::dotProduct(tanA,tanC)<.999f) lead(pC-tanC*.0035f,topC);
                radialPin(pC,tanC,topC,base+tanA*.00027f);
            }
        } else if (c.kind == "BATTERY") {
            // Portable DC battery cell (Proyecto 1 0..5 V / 9 V) with metallic +/- terminals and 2 insulated leads.
            // Offset clear behind Row A so housing never overlaps decoupling capacitors on the protoboard.
            const auto side = QVector3D::crossProduct(ax, tanA).normalized();
            const auto base = mid - side * .022f + tanA * .0025f;
            m_dynamicMeshes.append(shaped(makeBox(base + tanA*.0075f, ax, tanA, .024, .015, .013, "#1B2330", .10, .38), Shape::BeveledBox, .08));
            m_dynamicMeshes.append(shaped(makeBox(base + tanA*.0132f + ax*.004f, ax, tanA, .011, .0038, .0132, "#C98A1A", .72, .26), Shape::BeveledBox, .05));
            const auto posPost = base + tanA*.0152f - ax*.006f;
            const auto negPost = base + tanA*.0152f + ax*.006f;
            m_dynamicMeshes.append(makeSegment("cyl", posPost, posPost + tanA*.0028f, .0016, "#D63E34", .15, .36));
            m_dynamicMeshes.append(makeSegment("cyl", negPost, negPost + tanA*.0028f, .0016, "#22262C", .15, .42));
            m_dynamicMeshes.append(makeSegment("cyl", posPost + tanA*.0028f, posPost + tanA*.0040f, .0009, "#D8DDE0", .86, .22));
            m_dynamicMeshes.append(makeSegment("cyl", negPost + tanA*.0028f, negPost + tanA*.0040f, .0009, "#D8DDE0", .86, .22));
            // Insulated red (+) and black (-) leads dropping cleanly to endpoints a and b
            cables.add({{posPost + tanA*.0035f, posPost + tanA*.010f, topA + tanA*.008f, topA, 10}}, .00055f, "#D63E34");
            cables.add({{negPost + tanA*.0035f, negPost + tanA*.010f, topB + tanB*.008f, topB, 10}}, .00055f, "#1E2228");
            lead(pA - tanA*.0035f, topA);
            lead(pB - tanB*.0035f, topB);
        } else if (c.kind=="LED") {
            const bool burned=c.failure=="led_burned";
            QColor tint(burned ? QColor("#221C1A") : QColor(QString::fromStdString(c.ledHex)));
            const bool freeA=c.pinADisconnected || c.lifted=="a";
            const bool freeB=c.pinBDisconnected || c.lifted=="b";
            // Adjacent sockets: two parallel, unbent 2.54 mm pitch legs
            // and a 3 mm standoff. Increase forming room only as required.
            const float standoff=(freeA || freeB)?.0108f:
                std::clamp(.003f+.24f*(static_cast<float>(span)-.00254f),.003f,.0076f);
            const auto foot=(pA+pB)*.5f+tanA*standoff;
            ledPin(c.a,pA,tanA,foot+ax*ledOffset(0,false),tanA,-ax,freeA);
            ledPin(c.b,pB,tanB,foot+ax*ledOffset(1,false),tanA, ax,freeB);
            drawLed(foot,tanA,ax,tint.isValid()?tint:QColor("#E13034"),burned?0.:light,false);
            if (burned && seated) {
                // One marker on the actual rendered lens, not an extra
                // contact or a new fault. Shared RGB uses a different body.
                auto lens=m_dynamicMeshes.last().toMap();
                lens["boardLedFault"]=QString::fromStdString(c.id);
                lens["boardLedFaultLocus"]=QVariant::fromValue(foot+tanA*.0086f);
                m_dynamicMeshes.last()=lens;
            }
        } else if (c.kind == "LDR") {
            // Ceramic photoresistor: raised rim, interleaved electrode combs
            // and two independent radial leads. Colour is not a lux readout.
            const auto side = QVector3D::crossProduct(ax, tanA).normalized();
            radialLeads(.00130f,.00179f);
            const auto face = mid + tanA * .0032f;
            m_dynamicMeshes.append(shaped(makeSegment("cyl",mid+tanA*.0014f,face+tanA*.00018f,.0026,
                                                        "#B96942",.02,.45),Shape::SleevedDisc,.23));
            m_dynamicMeshes.append(shaped(makeSegment("cyl",face-tanA*.00021f,face+tanA*.00012f,.00232,
                                                        "#F0CB89",.01,.36),Shape::Rim,.27));
            const auto track = face + tanA * .000155f;
            for (int sign : {-1, 1}) {
                const auto bus = track + ax * (sign * .00162f);
                m_dynamicMeshes.append(makeBox(bus,ax,tanA,.00031,.000065,.00296,"#8B3E28",.22,.31));
                for (int row=0; row<3; ++row) {
                    const auto bar = track + ax*(sign*.00024f) + side*((row-1)*.00099f + sign*.00025f);
                    m_dynamicMeshes.append(makeBox(bar,ax,tanA,.00284,.000065,.00024,"#903D2C",.19,.37));
                }
            }
        } else if (c.kind == "PV_PANEL") {
            // Bench-scale visual sample, not an inferred number of cells in series.
            const auto origin = mid + tanA * .0008f;
            const auto side = QVector3D::crossProduct(ax, tanA).normalized();
            for (int sign : {-1,1}) {
                const auto pad = origin + ax * (sign*.0033f);
                m_dynamicMeshes.append(makeSegment("cyl",sign<0 ? topA : topB,pad,.00021,"#BDC2C4",.77,.25));
            }
            m_dynamicMeshes.append(makeBox(origin,ax,tanA,.018,.0017,.012,"#BBC4CB",.79,.26));
            const auto surface = origin + tanA * .00095f;
            m_dynamicMeshes.append(makeBox(surface,ax,tanA,.0169,.00024,.0109,"#182C48",.18,.19));
            for (int k=-5; k<=5; ++k) {
                m_dynamicMeshes.append(makeBox(surface+ax*(k*.00144f)+tanA*.00014f,ax,tanA,
                                                .000066,.000032,.0107,"#939FB2",.65,.3));
            }
            for (int sign : {-1,1}) {
                m_dynamicMeshes.append(makeBox(surface+side*(sign*.0029f)+tanA*.000173f,ax,tanA,
                                                .0167,.000035,.00017,"#C7CBCE",.77,.28));
            }
        } else if (c.kind == "FUSE") {
            axialLeads();
            const bool blown=c.failure=="fuse_blown";
            auto tube=makeSegment("cyl",at(.18f),at(.82f),.00227,blown?"#AA423831":"#55B5CED4",.0,.13);
            tube["glass"]=true;
            m_dynamicMeshes.append(shaped(tube,Shape::Rim,.75));
            for (int sign : {-1,1}) {
                const float end=sign<0?0.f:1.f;
                const auto cap=makeSegment("cyl",at(end),at(end-sign*.225f),.00250,"#C0C1BC",.87,.25);
                m_dynamicMeshes.append(shaped(cap,Shape::Rim));
                m_dynamicMeshes.append(makeSegment("cyl",at(end-sign*.19f),at(end-sign*.201f),
                                                   .00253,"#7D817F",.76,.35));
                const auto tip=blown?at(.5f+sign*.083f)-tanA*.00061f:mid;
                m_dynamicMeshes.append(makeSegment("cyl",at(end-sign*.19f),tip,.000135,
                                                   blown?"#6F5340":"#E1CC9C",.82,.25));
                if (blown) m_dynamicMeshes.append(makeSphere(tip,.00021,"#5F422E",.68,.39));
            }
        } else if (c.kind == "SW") {
            const bool closed=c.param2>=.5;
            const auto side=QVector3D::crossProduct(ax,tanA).normalized();
            auto base=mid+tanA*.00068f;
            if (bendSwitch) {
                // A tactile SPST has two tabs per node. A second socket may
                // only be used if it belongs to the same physical clip and
                // is free; never short another strip to fake a footprint.
                const auto spare=[&](const std::string& ep,const QVector3D& pos) {
                    const auto id=nearestBreadboardEndpoint(pos.x(),pos.y(),pos.z()).toStdString();
                    QVector3D normal;
                    if (switchTabs.contains(id) || !id.starts_with("H:") || lab::rawNetOfEndpoint(id)!=lab::rawNetOfEndpoint(ep) ||
                        (resolveEndpoint3D(id,normal)-pos).length()>.00002f) return false;
                    for (const auto& part:m_state.comps)
                        if (id==part.a || id==part.b || id==part.c || id==part.d || id==part.e) return false;
                    for (const auto& w:m_state.wires)
                        if (id==w.a || id==w.b) return false;
                    const auto& sc=m_state.scope;
                    return id!=sc.tip1 && id!=sc.gnd1 && id!=sc.tip2 && id!=sc.gnd2 &&
                           id!=m_state.dmm.probeR && id!=m_state.dmm.probeB &&
                           id!=m_state.dmm2.probeR && id!=m_state.dmm2.probeB;
                };
                QVector3D offset;
                for (float sense : {-1.f,1.f}) {
                    const auto fan=side*(sense*.00508f);
                    if (spare(c.a,pA+fan) && spare(c.b,pB+fan)) {
                        offset=fan;
                        break;
                    }
                }
                base=(pA+pB+offset)*.5f+tanA*.00352f;
                const bool four=!offset.isNull();
                for (float sign : {-1.f,1.f}) {
                    const auto hole=sign<0?pA:pB;
                    const auto exit=base+ax*(sign*.00282f);
                    if (!four) {
                        // Legacy two-hole placement: the paired tabs fold
                        // onto a single strap, not into invented contacts.
                        m_dynamicMeshes.append(makeBox(exit+tanA*.00005f,side,tanA,
                                                       .00495,.00037,.00068,"#B9BBBE",.8,.26));
                    }
                    for (float flank : {-1.f,1.f}) {
                        const auto lug=exit+side*(flank*.00223f);
                        m_dynamicMeshes.append(shaped(makeBox(lug+tanA*.00052f,ax,tanA,
                            .00083,.00121,.00059,"#B9BBBE",.81,.23),Shape::BeveledBox));
                        if (!four && flank>0) continue;
                        const auto start=hole+(flank*QVector3D::dotProduct(side,offset)>0 ? offset:QVector3D{});
                        if (four)
                            switchTabs.insert(nearestBreadboardEndpoint(start.x(),start.y(),start.z()).toStdString());
                        const auto knee=start+tanA*.00092f;
                        const auto end=(four?lug:exit)+tanA*.00013f;
                        const float halfRise=QVector3D::dotProduct(end-knee,tanA)*.5f;
                        const auto run=end-knee-tanA*(2.f*halfRise);
                        if (run.length()<.0035f) {
                            formedPin(start,knee,{{knee,knee+tanA*.00132f,end-tanA*.00129f,end,9}});
                        } else {
                            // A long span needs two true bends. Stretching
                            // one S curve would fold its inner radius over.
                            const auto across=run.normalized();
                            const auto step=(tanA+across)*halfRise;
                            const auto left=knee+step, right=end-step;
                            const auto third=(right-left)/3.f;
                            const float h=.55228475f*halfRise;
                            formedPin(start,knee,{{knee,knee+tanA*h,left-across*h,left,5},
                                                  {left,left+third,right-third,right,1},
                                                  {right,right+across*h,end-tanA*h,end,5}});
                        }
                    }
                }
            } else {
                radialLeads(.00246f,.00096f);
            }
            m_dynamicMeshes.append(shaped(makeBox(base+tanA*.00148f,ax,tanA,.006,.00296,.006,
                                                   "#252226",.01,.40),Shape::BeveledBox));
            m_dynamicMeshes.append(shaped(makeBox(base+tanA*.00305f,ax,tanA,.00609,.00033,.00609,
                                                   "#363237",.19,.33),Shape::BeveledBox));
            m_dynamicMeshes.append(shaped(makeBox(base+tanA*.0033f,ax,tanA,.00598,.00023,.00598,
                                                   "#514B4B",.61,.32),Shape::BeveledBox));
            for (int x : {-1,1}) for (int z : {-1,1}) {
                const auto rivet=base+tanA*.00341f+(ax*x+side*z)*.00222f;
                m_dynamicMeshes.append(shaped(makeSegment("cyl",rivet,rivet+tanA*.00024f,.00041,
                                                          "#232327",0.,.39),Shape::Rim));
            }
            const auto seat=base+tanA*.00339f;
            m_dynamicMeshes.append(shaped(makeSegment("cyl",seat,seat+tanA*.00026f,.00199,
                                                       "#1D1C1D",0.,.46),Shape::Rim));
            const auto face=base+tanA*(closed?.00435f:.00507f);
            auto stem=makeSegment("cyl",seat+tanA*.00018f,face,.00170,"#827F7B",0.,.36);
            m_dynamicMeshes.append(shaped(stem,Shape::Rim,.13));
        } else if (axialDiode) {
            axialLeads();
            // K is c.b (positive local axis), including when the user swaps
            // holes. Rectifiers have opaque epoxy; the small signal glass
            // reveals an internal die and two distinct contact seals.
            const double radius=largeDiode?.00135:.0010;
            if (smdSmaDiode || smdSmcDiode) {
                const double sLen = (smdSmcDiode ? kSmcLenMm : kSmaLenMm) * 1e-3;
                const double sWid = (smdSmcDiode ? kSmcWidMm : kSmaWidMm) * 1e-3;
                const double sHt  = (smdSmcDiode ? kSmcHeightMm : kSmaHeightMm) * 1e-3;
                m_dmmTargets.push_back({{},bStart,bEnd,float(sWid*0.5)});
                m_dynamicMeshes.append(shaped(makeBox(mid,ax,tanA,sLen,sHt,sWid,"#24262A",.03,.44),Shape::BeveledBox,.06));
                m_dynamicMeshes.append(makeBox(mid+ax*float(sLen*0.32),ax,tanA,sLen*0.16,sHt+0.00004,sWid+0.00004,"#D5D7DA",.12,.32));
            } else {
                const double effR = do201Diode ? (kDo201DiamMm * 0.5e-3) : radius;
                const auto dStart = do201Diode ? (mid - ax * float(kDo201LenMm * 0.5e-3)) : bStart;
                const auto dEnd   = do201Diode ? (mid + ax * float(kDo201LenMm * 0.5e-3)) : bEnd;
                // Clear glass still insulates; neither the die nor its seals nor
                // the aperture underneath the body is reachable through it.
                m_dmmTargets.push_back({{},dStart,dEnd,float(effR)});
                m_dmmTargets.push_back({{},at(.665f),at(.849f),float(effR+.000018)});
                const auto body=makeSegment("cyl",dStart,dEnd,effR,
                                            epoxyDiode?"#28282B":largeDiode?"#BC8E421F":"#B9CA541D",
                                            0.,epoxyDiode?.39:.17);
                auto capsule=shaped(body,epoxyDiode?Shape::Rectifier:Shape::GlassDiode,epoxyDiode?.14:.62);
                if (!epoxyDiode) {
                    capsule["glass"]=true;
                    for (float end : {0.f,1.f}) {
                        const auto tip=at(end==0.f?.412f:.588f);
                        m_dynamicMeshes.append(makeSegment("cyl",at(end),tip,effR*.51,"#AA8F79",.73,.26));
                    }
                    m_dynamicMeshes.append(makeSegment("cyl",at(.41f),at(.59f),effR*.58,"#40352C",.22,.29));
                }
                m_dynamicMeshes.append(capsule);
                auto ink=makeSegment("cyl",at(.665f),at(.849f),effR+.000018,
                                      epoxyDiode?"#D3D1CB":"#251F1F",.05,.34);
                m_dynamicMeshes.append(shaped(ink,Shape::InkBand,.14));
            }
        } else if (smallSignal || powerTab) {
            const auto side=QVector3D::crossProduct(ax,tanA).normalized();
            const auto base=mid+tanA*(powerTab?.00220f:.00165f);
            const auto type=QString::fromStdString(c.subtype).trimmed().toUpper();
            if (powerTo3) {
                // TO-3 (TO-204AA) steel diamond flange + welded cylindrical cap (2N3055 / MJ2955)
                m_dynamicMeshes.append(shaped(makeBox(base+tanA*.0008f,ax,tanA,
                    kTo3FlangeLenMm*1e-3,.0016,.0254,"#C4C8CC",.88,.24),Shape::BeveledBox,.08));
                m_dynamicMeshes.append(makeSegment("cyl",base+tanA*.0016f,base+tanA*float(.0016+kTo3CanHeightMm*1e-3),
                    kTo3CanDiamMm*0.5e-3,"#BFC4C8",.88,.22));
            } else if (powerTab) {
                // TO-220 class: moulding, metal tab with an actual through
                // bore, and stamped leadframe. The tab joins the BACK of the
                // package and does not cover the matte front identification.
                m_dynamicMeshes.append(shaped(makeBox(base+tanA*.0045f,ax,tanA,
                    .0101,.0091,.0044,"#22252A",.015,.49),Shape::BeveledBox,.07));
                m_dynamicMeshes.append(shaped(makeBox(base+tanA*.01156f-side*.00160f,ax,tanA,
                    .0100,.0062,.0013,"#BFC4C6",.86,.31),Shape::Tab220));
                const bool fixed5V=(type=="LM7805" || type.isEmpty()) &&
                                   (std::abs(c.nominal-5.)<1.e-6 || c.nominal<=.5);
                const auto label=c.kind=="IGBT" ? Shape::PrintIgbt :
                                 c.kind=="TRIAC" ? Shape::PrintTriac :
                                 c.kind=="NMOS" ? Shape::PrintNmos :
                                 c.kind=="PMOS" ? Shape::PrintPmos :
                                 c.kind=="BJT_NPN" ? Shape::PrintNpn :
                                 c.kind=="BJT_PNP" ? Shape::PrintPnp :
                                 fixed5V ? Shape::Print7805 : Shape::PrintReg;
                printFace(label,base+tanA*.00548f+side*.00222f,ax,tanA,
                          c.kind=="TRIAC"?.00685f:.00582f,.00176f);
            } else if (smdSot23) {
                // SOT-23 (TO-236AB) gull-wing plastic moulding on breakout carrier
                m_dynamicMeshes.append(shaped(makeBox(base+tanA*float(kSot23HeightMm*0.5e-3),ax,tanA,
                    kSot23LenMm*1e-3,kSot23HeightMm*1e-3,kSot23WidMm*1e-3,"#22252A",.02,.46),Shape::BeveledBox,.06));
            } else {
                // TO-92 mould: a single curved rear, planar face, mould seam
                // and sprue mark rather than intersecting primitive solids.
                m_dynamicMeshes.append(shaped(makeBox(base+tanA*.002325f,ax,tanA,
                    .00460,.00465,.00365,"#22252A",.025,.49),Shape::FlatBack92,.055));
                const auto dot=base+tanA*.00464f-ax*.00102f;
                m_dynamicMeshes.append(makeSegment("cyl",dot,dot+tanA*.00004f,.00033,"#15191D",.01,.66));
                const auto mark=c.kind=="BJT_NPN" ? Shape::PrintNpn :
                                c.kind=="BJT_PNP" ? Shape::PrintPnp :
                                c.kind=="NMOS" ? Shape::PrintNmos :
                                c.kind=="PMOS" ? Shape::PrintPmos :
                                c.kind=="JFET" ? Shape::PrintJfet : Shape::PrintScr;
                printFace(mark,base+tanA*.00297f+side*.001837f,ax,tanA,.00332f,.00098f);
            }
            // The logical nodes are exactly those of lab_circuit.cpp and
            // engine.cpp. Do not transpose them in a saved project. The
            // default TO-220 leadframes viewed from the printed face use:
            // G-C-E (IGBT), T1-T2-G (BT136), IN-GND-OUT (LM78xx).
            // For other subtypes do not infer undocumented pin assignments.
            const bool tabCenterA=(c.kind=="IGBT" && (type.isEmpty() || type=="IRG4BC20U" || type=="STGP7H60DF")) ||
                                  (c.kind=="TRIAC" && (type.isEmpty() || type.startsWith("BT136")));
            const bool tabCenterB=c.kind=="REGULATOR" && (type.isEmpty() || type.startsWith("LM78"));
            const float pitch=powerTab?.00254f:.00127f;
            const auto leg=[&](const QVector3D& point,const QVector3D& normal,const QVector3D& knee,
                               float atPin,float jog) {
                const auto exit=base+ax*(pitch*atPin);
                const auto foot=exit-tanA*(powerTab?.00137f:.00106f);
                radialPin(point,normal,knee,foot+tanA*.00016f,jog);
                m_dynamicMeshes.append(makeBox((foot+exit)*.5f,ax,tanA,powerTab?.00075:.00046,
                    powerTab?.00169:.00138,powerTab?.00045:.00036,"#BCC1C3",.82,.28));
            };
            leg(pA,tanA,topA,tabCenterA?0.f:-1.f,tabCenterA?.00110f:0.f);
            leg(pB,tanB,topB,tabCenterA?-1.f:tabCenterB?0.f:1.f,
                tabCenterA?-.00110f:tabCenterB?.00110f:0.f);
            if (!c.c.empty()) {
                QVector3D normal;
                const auto point=resolveEndpoint3D(c.c,normal);
                const auto knee=point+normal*bodyH;
                if (!seated || QVector3D::dotProduct(tanA,normal)<.999f) lead(point-normal*.0035f,knee);
                leg(point,normal,knee,(tabCenterA || tabCenterB)?1.f:0.f,tabCenterB?-.00110f:0.f);
            }
        } else if (c.kind == "XTAL") {
            // HC-49 style nickel can: oval stamp, welded foot and isolated
            // feedthroughs centred on 4.88 mm. No oscillator is synthesized.
            const auto base=mid+tanA*.0006f;
            radialLeads(.00244f,.00091f);
            for (float sign:{-1.f,1.f}) {
                const auto via=base+ax*(sign*.00244f);
                m_dynamicMeshes.append(shaped(makeSegment("cyl",via-tanA*.00032f,via+tanA*.00019f,
                    .00072,"#433A32",.06,.43),Shape::CeramicPlug));
            }
            m_dynamicMeshes.append(shaped(makeBox(base+tanA*.00039f,ax,tanA,
                .0112,.00078,.0046,"#9FA8AF",.84,.30),Shape::Quartz));
            m_dynamicMeshes.append(shaped(makeBox(base+tanA*.00266f,ax,tanA,
                .0102,.00399,.0038,"#CED2D4",.88,.26),Shape::Quartz));
        } else if (c.kind == "SHUNT") {
            // The two force leads keep their existing end straps up to the
            // manganin strip. Sense taps are independent and optional.
            const auto base=mid+tanA*.0008f;
            radialLeads(.0054f,.00116f);
            const auto cover=[&](const QVector3D& center,double dx,double dy,double dz,
                                 const char* color,double metal,double rough) {
                const auto mesh=m_dynamicMeshes.size();
                m_dynamicMeshes.append(shaped(makeBox(center,ax,tanA,dx,dy,dz,color,metal,rough),Shape::BeveledBox));
                m_dmmTargets.push_back({{},center,center,float(.5*std::hypot(dx,dy,dz)),
                                        mesh,DmmTarget::Surface::KelvinCover});
            };
            cover(base+tanA*.0012f,.0125,.0022,.0042,"#D8D3C8",.05,.58);
            cover(base+tanA*.00282f,.0105,.0011,.0024,"#956744",.75,.35);
            for (float sign:{-1.f,1.f}) {
                cover(base+ax*(sign*.00555f)+tanA*.00163f,.00153,.00356,.00426,"#C8BCAB",.81,.28);
            }
            // Route the insulated sense leads on opposite lanes when both
            // are present. Only the Bezier handles move: the socket, inserted
            // metal, tap on the strip, and circuit terminal stay unchanged.
            const auto senseLane = !c.c.empty() && !c.d.empty() && c.c != c.d
                ? QVector3D::crossProduct(tanA, ax).normalized() * .001f : QVector3D{};
            const auto addKelvinTap = [&](const std::string& ep,float sign,const char* col) {
                if (ep.empty()) return;
                QVector3D tanK;
                const auto pK = resolveEndpoint3D(ep, tanK);
                const auto topK = pK + tanK * kelvinShankHeight;
                const auto tap = base + ax * (sign * .0042f) + tanA * .0028f;
                lead(pK - tanK * .0035f, topK);
                const auto leg=sign<0 ? DmmTouch::Leg::C : DmmTouch::Leg::D;
                const bool exposed=kelvinSurface(c,leg).has_value();
                const DmmTouch terminal{c.id,c.a,c.b,leg,{},{},c.kind,c.subtype,c.c,c.d};
                m_dmmTargets.push_back({exposed ? terminal : DmmTouch{},pK,topK,kelvinShankRadius,
                                        -1,DmmTarget::Surface::KelvinShank});
                const auto lane = senseLane * sign;
                const auto mesh=m_dynamicMeshes.size();
                cables.add({{topK, topK + tanK*.004f + lane, tap + tanA*.003f + lane, tap, 8}}, .00032f, col);
                if (m_dynamicMeshes.size()>mesh) {
                    const auto* shape=m_dynamicMeshes.at(mesh).toMap().value("cableGeometry").value<QQuick3DGeometry*>();
                    if (shape) {
                        const auto lo=shape->boundsMin(), hi=shape->boundsMax(), center=(lo+hi)*.5f;
                        m_dmmTargets.push_back({{},center,center,(hi-lo).length()*.5f,mesh,DmmTarget::Surface::KelvinCover});
                    }
                }
            };
            addKelvinTap(c.c,-1.f,"#2563EB");
            addKelvinTap(c.d, 1.f,"#D97706");
        } else if (c.kind=="MCU_BOARD" || c.kind=="RISCV" || c.kind=="FPGA" ||
                   c.kind=="MEM_IC" || c.kind=="ECG_MOD" || c.kind=="PLC_MOD" ||
                   c.kind=="VLSI_DIE" || c.kind=="HEATSINK" || c.kind=="INAMP_IC" ||
                   c.kind=="RF_IC" || c.kind=="MSI_IC" || c.kind=="VINST_POD" ||
                   c.kind=="RF_MOD" || c.kind=="PCB_COUPON" || c.kind=="PHYS_RIG") {
            // These are visual project carriers, not additional terminals or
            // hidden circuit elements. Only a/b own the two seated supports.
            using K=carrier::Type;
            const K family=c.kind=="MCU_BOARD"?K::Mcu:c.kind=="RISCV"?K::Risc:
                           c.kind=="FPGA"?K::Fpga:c.kind=="MEM_IC"?K::Memory:
                           c.kind=="ECG_MOD"?K::Ecg:c.kind=="PLC_MOD"?K::Plc:
                           c.kind=="VLSI_DIE"?K::Die:c.kind=="HEATSINK"?K::Sink:
                           c.kind=="INAMP_IC"?K::InAmp:c.kind=="RF_IC"?K::RfIc:
                           c.kind=="MSI_IC"?K::MsiIc:c.kind=="VINST_POD"?K::VinstPod:
                           c.kind=="RF_MOD"?K::RfMod:c.kind=="PCB_COUPON"?K::PcbCoupon:K::PhysRig;
            const auto spec=carrier::style(family);
            radialLeads(spec.halfPitch*.001f,(spec.stand+.26f)*.001f);
            const auto origin=mid+tanA*(spec.stand*.001f);
            carrier::visit(this,family,[&](QQuick3DGeometry* geometry,carrier::FinishParameters surface) {
                constexpr double size=.1/carrier::detail::unit;
                auto model=makeBox(origin,ax,tanA,size,size,size,QString::fromLatin1(surface.colour),
                                   surface.metal,surface.rough);
                model["packageGeometry"]=QVariant::fromValue(geometry);
                model["coat"]=surface.coat;
                m_dynamicMeshes.append(model);
            });
        } else if (dipPackage) {
            // The electrical model has five logical terminals, not a linear
            // five-pin component. Only accept an exact, oriented footprint.
            // PDIP pin numbering is counter-clockwise viewed from the top.
            const auto& board = m_assets.breadboard;
            const auto up = board.axisZ.normalized();
            const auto type = QString::fromStdString(c.subtype).trimmed().toUpper();
            const int columns = c.kind=="LM3914" ? 9 :
                                (c.kind=="GATE" && (type.contains("4017") || type.contains("193") || type.contains("161"))) ? 8 :
                                (c.kind=="GATE" ? 7 : 4);
            constexpr float pitch = .00254f, halfSpan = .00381f;
            // JEDEC MS-001 nominal body lengths: PDIP-8=9.98 mm, PDIP-14/16=19.30 mm, PDIP-18=22.68 mm.
            const float icLen = (columns==7 || columns==8) ? .01930f : (columns*pitch-.00018f);
            const std::string* const ends[]{&c.a,&c.b,&c.c,&c.d,&c.e};
            const int opPins[]{3,2,6,7,4};     // LM741/TL081: +, -, OUT, V+, V-
            const int timerPins[]{2,7,3,8,1};  // engine: TRIG/THR, DISCH, OUT, VCC, GND
            const int gatePins[]{1,2,3,14,7}; // first gate of 74xx00/08/32/86
            const int* pins = nullptr;
            if (c.kind=="OPAMP" && (type.isEmpty() || type=="LM741" || type=="TL081")) pins=opPins;
            if (c.kind=="NE555" && (type.isEmpty() || type=="NE555")) pins=timerPins;
            if (c.kind=="GATE" && (type.isEmpty() || type=="AND" || type=="NAND" ||
                                    type=="OR" || type=="XOR")) pins=gatePins;

            // The LM3914 curriculum, KiCad abstraction and live solver do not
            // agree on c,d,e. Keep all five on distinct carrier pads; do not
            // assert that those logical names are a verified PDIP pinout.
            const auto pinOffset = [&](int n) { return n<=columns ? n-1 : 2*columns-n; };
            const auto hole = [](int col, int row) {
                return std::string("H:")+std::to_string(col)+":"+std::to_string(row);
            };
            int strip=0, sense=1, first=0;
            auto pinHole = [&](int n) {
                const bool firstBank = (n<=columns)==(sense>0);
                return hole(strip+(firstBank ? 5 : 4),first+sense*pinOffset(n));
            };
            // Anchor the physical check on terminal a, then verify every
            // terminal by identity, including the reversed installation.
            // Opening a lead does not relocate the body or change the pin 1 bank.
            // The legacy single lift selector can coexist with two independent
            // open flags. Use the same effective state as the circuit model.
            const bool freeA = c.pinADisconnected || c.lifted=="a";
            const bool freeB = c.pinBDisconnected || c.lifted=="b";
            bool direct = false;
            if (pins && std::abs(board.pitch-pitch)<1.e-6) {
                for (const int base : {0,10}) {
                    for (const int facing : {1,-1}) {
                        strip=base; sense=facing;
                        for (int left=0; left+columns<=63; ++left) {
                            first=left+(sense>0 ? 0 : columns-1);
                            if (pinHole(pins[0])!=c.a) continue;
                            direct=true;
                            for (int i=1;i<5;++i) direct = direct && pinHole(pins[i])==*ends[i];
                            if (direct) break;
                        }
                        if (direct) break;
                    }
                    if (direct) break;
                }
            }
            if (!direct) {
                // Legacy free-form nets: seat a small insulating adapter over
                // the nearest trench. Standoffs leave a clear wiring space.
                int votes[2]{};
                int count=0, sum=0;
                for (const auto* ep : ends) {
                    const auto parts=QString::fromStdString(*ep).split(':');
                    if (parts.size()!=3 || parts[0]!="H") continue;
                    bool okCol=false, okRow=false;
                    const int col=parts[1].toInt(&okCol), row=parts[2].toInt(&okRow);
                    if (!okCol || !okRow || col<0 || col>19 || row<0 || row>62) continue;
                    ++votes[col/10]; ++count; sum+=row;
                }
                strip=votes[1]>votes[0] ? 10 : 0; sense=1;
                first=std::clamp(int(std::lround((count ? double(sum)/count : 31.)-.5*(columns-1))),
                                 1,62-columns);
            }
            const auto along=board.axisX.normalized()*float(sense);
            const auto side=QVector3D::crossProduct(along,up).normalized();
            QVector3D scratchNormal;
            const auto corner=resolveEndpoint3D(pinHole(1),scratchNormal);
            const auto plinth=(corner+resolveEndpoint3D(pinHole(columns+1),scratchNormal))*.5f;
            const auto land = [&](int pin) {
                const float x=(pinOffset(pin)-.5f*(columns-1))*pitch;
                return plinth+along*x+side*(pin<=columns ? halfSpan : -halfSpan);
            };
            const auto fit = [&](const std::string& ep, int pin, const QVector3D& point,
                                 const QVector3D& low, const QVector3D& high) {
                auto shaft=makeSegment("cyl",low,high,.000216,"#C0C5C9",.83,.24);
                shaft["fitEndpoint"]=QString::fromStdString(ep);
                shaft["fitSurface"]=QVariant::fromValue(point);
                shaft["fitMode"]=direct ? "direct" : "breakout";
                shaft["dipPin"]=pin;
                m_dynamicMeshes.append(shaft);
            };
            const auto markOpen = [&](const std::string& ep, int pin, const QVector3D& tip,
                                      const QVector3D& point, const QVector3D& normal) {
                auto marker=makeSphere(tip,.00067,"#E48B19",.1,.2);
                marker["freeLead"]=true;
                marker["freeEndpoint"]=QString::fromStdString(ep);
                marker["dipPin"]=pin;
                marker["liftM"]=QVector3D::dotProduct(tip-point,normal);
                m_dynamicMeshes.append(marker);
            };
            const float deck = direct ? 0.f : .006f;
            if (!direct) {
                const bool barGraph=c.kind=="LM3914";
                const auto carrier=plinth+up*(deck-.00056f)+side*(barGraph?.00372f:0.f);
                m_dynamicMeshes.append(makeBox(carrier,along,up,icLen+.0026,.00112,
                                               barGraph?.0188:.01136,"#165755",.05,.43));
                for (int sign : {-1,1}) {
                    const auto post=plinth+along*(sign*(icLen*.5f+.00034f));
                    m_dynamicMeshes.append(makeBox(post+up*.00246f,along,up,
                                                   .00152,.00494,.00372,"#24282C",.02,.58));
                    const auto socket=plinth+side*(sign*halfSpan)+up*(deck+.00063f);
                    m_dynamicMeshes.append(makeBox(socket,along,up,icLen+.00018,.00126,.00205,
                                                   "#181D23",.01,.48));
                }
                const char* const jackets[]{"#2B7A9A","#D0A048","#397D56","#B64239","#262A31"};
                for (int i=0;i<5;++i) {
                    const auto& ep=*ends[i];
                    if (ep.empty()) continue;
                    const int pin=pins ? pins[i] : 0;
                    const auto pad=pins ? land(pin) : plinth+along*((i-2)*.00145f);
                    const auto exit=pad+up*(deck-.00146f);
                    m_dynamicMeshes.append(makeSegment("cyl",exit,exit+up*.00055f,
                                                       .00061,"#C3B17D",.71,.3));
                    QVector3D normal;
                    const auto point=resolveEndpoint3D(ep,normal);
                    const bool lifted=(i==0 && freeA) || (i==1 && freeB);
                    // Spread loose plugs away from one another; leave their
                    // boots below the underside of the insulating carrier.
                    const auto tangent=(ax-normal*QVector3D::dotProduct(ax,normal)).normalized();
                    const auto tip=lifted ? point+normal*.0021f+tangent*(i==0 ? -.0025f : .0025f)
                                          : point-normal*.0035f;
                    const auto boot=lifted ? tip+normal*.0007f : point+normal*.00085f;
                    if (lifted) {
                        lead(tip,boot);
                        markOpen(ep,pin,tip,point,normal);
                    } else fit(ep,pin,point,tip,boot);
                    const auto start=boot+normal*.00092f;
                    m_dynamicMeshes.append(makeSegment("cyl",boot,start,.00058,jackets[i],0.,.43));
                    // Stagger insulated runs under the socket, never stretch
                    // bare IC fingers into a common conducting fan.
                    const auto lane=(start+exit)*.5f+up*((i-2)*.00042f);
                    const auto ease=(exit-start)*.135f;
                    cables.add({{start,start+normal*.00113f,lane-ease,lane,6},
                                {lane,lane+ease,exit-up*.00102f,exit,6}},.000375f,jackets[i]);
                }
            }

            const auto body=plinth+up*(deck+.0031f);
            m_dynamicMeshes.append(shaped(makeBox(body-up*.00011f,along,up,
                icLen,.00308,.00638,"#222529",.015,.51),Shape::BeveledBox,.055));
            const auto capShape=columns==4?Shape::DipCap8:columns==7?Shape::DipCap14:columns==8?Shape::DipCap16:Shape::DipCap18;
            m_dynamicMeshes.append(shaped(makeBox(body+up*.00163f,along,up,
                icLen-.00034,.00048,.00608,"#303137",.015,.57),capShape));
            m_dynamicMeshes.append(shaped(makeBox(body,along,up,
                icLen+.00007,.00018,.00649,"#393D41",.02,.42),Shape::BeveledBox));
            const auto dimple=body-along*(icLen*.5f-.0013f)+side*.00186f+up*.001866f;
            m_dynamicMeshes.append(shaped(makeSegment("cyl",dimple,dimple+up*.000047f,.00046,
                                                       "#17191D",.02,.66),Shape::SleevedDisc));
            const auto ink=c.kind=="NE555" ? Shape::Print555 :
                           c.kind=="LM3914" ? Shape::Print3914 :
                           c.kind=="GATE" ? Shape::PrintGate :
                           type=="LM741" ? Shape::Print741 : type=="TL081" ? Shape::Print081 : Shape::PrintOp;
            printFace(ink,body+up*.001892f+along*.00044f,along,-side,
                      c.kind=="LM3914"?.00932f:ink==Shape::PrintOp?.00341f:.00684f,.00187f);
            for (int n=1;n<=2*columns;++n) {
                const float sign=n<=columns ? 1.f : -1.f;
                const auto shoulder=land(n)+up*(deck+.0031f);
                const auto elbow=shoulder-up*.00134f;
                // The bent tongue extends 0.22 mm inside the epoxy. Its
                // thin end centres on the actual shank, including the rear bank.
                m_dynamicMeshes.append(shaped(makeBox(shoulder-side*(sign*.00039f)-up*.00061f,
                    along*sign,up,.00090,.00158,.00105,"#BEC3C6",.82,.27),Shape::DipLeg));
                if (direct) {
                    const auto ep=pinHole(n);
                    const auto point=resolveEndpoint3D(ep,scratchNormal);
                    if ((freeA && n==pins[0]) || (freeB && n==pins[1])) {
                        // Fold the original ~3.93 mm lower shank outwards.
                        // Its elbow stays attached; the vacant hole stays clear.
                        const auto tip=elbow+side*(sign*.00329f)+up*.00215f;
                        lead(elbow,tip);
                        markOpen(ep,n,tip,point,up);
                        continue;
                    }
                    // Measured trench width in the current asset is 6.84 mm;
                    // short symmetric bends take the 7.62 mm shoulder pitch
                    // to the actual hole axes rather than moving any endpoint.
                    const auto knee=point+up*.00077f;
                    lead(elbow,knee);
                    fit(ep,n,point,point-up*.0021f,knee);
                } else {
                    const auto ferrule=land(n)+up*(deck+.00126f);
                    m_dynamicMeshes.append(makeSegment("cyl",ferrule-up*.0001f,ferrule+up*.00009f,
                                                       .00057,"#BCA56A",.71,.29));
                    lead(elbow,ferrule-up*.00043f);
                }
            }
            if (c.kind == "LM3914") {
                // Real-voltage 10-LED array beside the LM3914 PDIP-18: uses solved V+ and Vin
                // (never inventing 12 V when unpowered) and real Bar/Dot mode from c.param2.
                auto netV = [&](const std::string& ep) -> double {
                    if (ep.empty()) return 0.0;
                    const std::string raw = lab::rawNetOfEndpoint(ep);
                    if (auto it = m_output.netVolts.find(raw); it != m_output.netVolts.end()) return it->second;
                    return 0.0;
                };
                const double vGnd = netV(c.b);
                const double vSig = netV(c.a) - vGnd;
                const double vSupC = !c.c.empty() ? (netV(c.c) - vGnd) : 0.0;
                const double vSupD = !c.d.empty() ? (netV(c.d) - (!c.e.empty() ? netV(c.e) : vGnd)) : 0.0;
                const double vSupply = !c.c.empty() ? vSupC : vSupD;
                lab::electronics::Lm3914Config lcfg;
                lcfg.inputVoltage = std::max(0.0, vSig);
                lcfg.supplyVoltage = std::max(0.0, vSupply);
                lcfg.scaleMode = (c.nominal > 0.5 && c.nominal <= 6.0)
                    ? lab::electronics::ScaleMode::Calibrated5V
                    : lab::electronics::ScaleMode::Project10V;
                lcfg.displayMode = (c.param2 >= 0.5)
                    ? lab::electronics::DisplayMode::Bar
                    : lab::electronics::DisplayMode::Dot;
                auto lres = (vSupply >= 3.0) ? lab::electronics::computeLm3914(lcfg)
                                             : std::expected<lab::electronics::Lm3914Result, std::string>(std::unexpected("unpowered"));
                const auto bar = plinth + side*.00917f + up*(deck+.0027f);
                m_dynamicMeshes.append(makeBox(bar,along,up,icLen+.00064,.0054,.0064,"#28292F",.02,.48));
                for (int k = 0; k < 10; ++k) {
                    const auto pos = bar + along * (icLen * (-.45f + .10f*k)) + up*.00282f;
                    const bool lit = lres.has_value() && lres->supplyValid && lres->ledStates[k].on;
                    const QString ledCol = (k < 4) ? "#22C55E" : ((k < 7) ? "#EAB308" : "#EF4444");
                    auto seg = makeBox(pos,along,up,.00164,.00038,.00475,
                                       lit ? ledCol : QColor(ledCol).darker(410).name(),.01,.3);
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
        } else if (c.kind == "TRAFO" || c.kind == "VCVS" || c.kind == "VCCS" ||
                   c.kind == "CCVS" || c.kind == "CCCS") {
            // Two separate terminal pairs: a,b = primary/output; c,d = secondary/control.
            // No implied bridge between pairs, and no wire drawn to a missing endpoint.
            const bool transformer = c.kind == "TRAFO";
            auto side = QVector3D::crossProduct(ax,tanA).normalized();
            if (side.isNull()) side = m_assets.breadboard.axisY;
            const auto base = mid + tanA*.0014f;
            for (int bank : {-1,1}) {
                for (int sign : {-1,1}) {
                    const auto terminal = base + ax*(sign*.00381f) + side*(bank*.00381f);
                    m_dynamicMeshes.append(makeBox(terminal,ax,tanA,.00146,.00145,.00131,
                                                   "#BEBFB7",.76,.25));
                    const auto knee = terminal - tanA*.0014f;
                    if (bank < 0) {
                        lead(sign < 0 ? topA : topB,knee);
                    } else {
                        const auto& input = sign < 0 ? c.c : c.d;
                        if (input.empty()) continue;
                        QVector3D normal;
                        const auto pin = resolveEndpoint3D(input,normal);
                        const auto bend = pin + normal*bodyH;
                        lead(pin-normal*.0035f,bend);
                        lead(bend,knee);
                    }
                    lead(knee,terminal);
                }
            }
            if (transformer) {
                // Miniature two-bobbin teaching model. The winding texture is
                // independent of the actual turns ratio and coupling in the solver.
                const auto crown = base + tanA*.0106f;
                m_dynamicMeshes.append(makeBox(base,ax,tanA,.013,.0016,.008,"#383838",.35,.47));
                m_dynamicMeshes.append(makeBox(crown,ax,tanA,.013,.0016,.008,"#363739",.41,.45));
                m_dynamicMeshes.append(makeBox(crown+tanA*.00082f,ax,tanA,.0128,.0001,.0078,"#494A49",.39,.4));
                for (int sign : {-1,1}) {
                    const auto foot = base + ax*(sign*.00332f);
                    const auto end = crown + ax*(sign*.00332f);
                    m_dynamicMeshes.append(makeSegment("cyl",foot,end,.00214,"#482E22",.08,.44));
                    m_dynamicMeshes.append(shaped(makeSegment("cyl",foot+tanA*.0012f,end-tanA*.0012f,
                                                              .00267,"#B96532",.7,.24),Shape::Winding,.31));
                    for (const auto& ring : {foot+tanA*.001f,end-tanA*.001f}) {
                        m_dynamicMeshes.append(shaped(makeSegment("cyl",ring-tanA*.00032f,ring+tanA*.00032f,
                                                                  .00297,"#242425",.03,.45),Shape::Rim));
                    }
                }
            } else {
                // Ideal dependent sources have no physical package. Use one
                // instructional module with distinct V/I marks on the two banks.
                m_dynamicMeshes.append(makeBox(base,ax,tanA,.012,.00155,.0094,"#164C50",.04,.37));
                m_dynamicMeshes.append(makeBox(base+tanA*.00184f,ax,tanA,.0104,.00227,.0085,"#2E373F",.02,.45));
                const auto face = base + tanA*.00302f;
                for (int bank : {-1,1}) {
                    const auto mark = face + side*(bank*.00203f);
                    const bool volts = c.kind[bank<0 ? 2 : 0]=='V';
                    for (int sign : {-1,1}) {
                        const auto stripe = mark + ax*(sign*.00385f);
                        // Blue for the control input and amber for the output.
                        m_dynamicMeshes.append(makeBox(stripe,ax,tanA,.0012,.00008,.0018,
                                                       bank<0 ? "#DD913D" : "#4EABD2",.01,.56));
                        if (volts) {
                            const auto axis = (ax*(sign*.00092f)-side*.00197f).normalized();
                            m_dynamicMeshes.append(makeBox(mark+ax*(sign*.00046f),axis,tanA,
                                                           .00228,.00008,.00029,"#E8E3D2"));
                        } else {
                            m_dynamicMeshes.append(makeBox(mark+side*(sign*.00098f),ax,tanA,
                                                           .00135,.00008,.00027,"#E8E3D2"));
                        }
                    }
                    if (!volts)
                        m_dynamicMeshes.append(makeBox(mark,ax,tanA,.00032,.00008,.00184,"#E8E3D2"));
                }
            }
        } else if (c.kind == "L") {
            axialLeads();
            m_dynamicMeshes.append(makeSegment("cyl",bStart,bEnd,.00177,"#393B36",.11,.52));
            for (int sign : {-1,1}) {
                const float end=sign<0?0.f:1.f;
                const auto flange=makeSegment("cyl",at(end),at(end-sign*.117f),.00225,"#254940",.03,.39);
                m_dynamicMeshes.append(shaped(flange,Shape::Rim,.19));
            }
            const auto copper=makeSegment("cyl",at(.078f),at(.922f),.00225,"#B96837",.73,.27);
            m_dynamicMeshes.append(shaped(copper,Shape::Winding,.33));
        } else if (c.kind=="NTC" || (c.kind=="C" && c.nominal<=1.e-7)) {
            // Radial enamel menisci wrap the lead entries at the disc edge.
            const bool therm=c.kind=="NTC";
            const float pitch=therm?.00127f:.0025f;
            const auto center=mid+tanA*.00438f;
            auto side=QVector3D::crossProduct(ax,tanA).normalized();
            if (side.isNull()) side=m_assets.breadboard.axisY;
            const QString enamel=therm?"#225F71":"#D18534";
            radialLeads(pitch,.00282f);
            auto body=makeSegment("cyl",center-side*.00125f,center+side*.00125f,
                                  therm?.00315:.0035,enamel,.0,.34);
            body[therm?"ntcDisc":"ceramicDisc"]=true;
            m_dynamicMeshes.append(shaped(body,Shape::EpoxyDisc,.37));
            // 104 means 10 * 10^4 pF. Do not paint it onto other values
            // or a thermistor that happens to share the disc silhouette.
            if (!therm && std::abs(c.nominal-1.e-7)<1.e-14) {
                m_dynamicMeshes.append(shaped(makeBox(center+side*.001262f,ax,tanA,.00316,
                    .00136,.00002,"#35281D",.0,.53),Shape::Print104));
            }
            for (int sign : {-1,1}) {
                const auto root=mid+ax*(sign*pitch);
                m_dynamicMeshes.append(shaped(makeSegment("cyl",root+tanA*.00128f,
                    root+tanA*.00312f,.000475,enamel,0.,.34),Shape::GlassDiode,.29));
            }
        } else if (c.kind=="CP" || c.kind=="C") {
            // Insulating sleeve, crimped waist, rubber bung and recessed
            // aluminium vent. The negative band on CP follows terminal B.
            const bool polar=c.kind=="CP";
            const bool bad=polar && !c.failure.empty();
            const float h=bad?.0123f:.010f;
            const float radius=polar?.005f:.0038f;
            const auto base=mid+tanA*.00106f;
            const auto cap=base+tanA*h;
            radialLeads(polar?.0025f:.00127f,.00127f);
            m_dynamicMeshes.append(makeSegment("cyl",base-tanA*.00034f,base+tanA*.00010f,
                                               radius*.77,"#2B2928",.0,.69));
            const auto can=makeSegment("cyl",base,cap,radius,bad?"#7C342B":polar?"#153860":"#245049",.06,.32);
            m_dynamicMeshes.append(shaped(can,Shape::Sleeve,.29));
            const auto top=cap+tanA*.00014f;
            m_dynamicMeshes.append(shaped(makeSegment("cyl",cap-tanA*.00007f,top,radius*.71,
                                                       "#C7C9C6",.73,.31),Shape::Rim));
            // A rolled exposed lip catches a fine highlight outside the vent.
            m_dynamicMeshes.append(shaped(makeSegment("cyl",cap-tanA*.00008f,top+tanA*.00006f,
                                                       radius*.736,"#B3B7B8",.86,.24),Shape::InkBand));
            if (polar) {
                auto side=QVector3D::crossProduct(ax,tanA).normalized();
                if (side.isNull()) side=m_assets.breadboard.axisY;
                const auto negative=QVector3D::crossProduct(tanA,side).normalized();
                auto stripe=makeSegment("cyl",base,cap,radius+.000045f,"#D9DFDA",.04,.37);
                const auto rot=QQuaternion::fromAxes(negative,tanA,side).normalized();
                stripe.insert(quatToMap(rot));
                m_dynamicMeshes.append(shaped(stripe,Shape::Stripe,.17));
                for (float f : {.34f,.56f,.78f}) {
                    const auto mark=base+negative*(radius+.000071f)+tanA*(h*f);
                    m_dynamicMeshes.append(makeBox(mark,side,tanA,.00185,.00044,.000066,"#1F3242",0.,.52));
                }
                m_dynamicMeshes.append(makeBox(cap+negative*.00419f+tanA*.00004f,side,tanA,
                                                .00275,.00011,.00078,"#D9DFDA",0.,.4));
                m_dynamicMeshes.append(makeBox(cap+negative*.00419f+tanA*.00011f,side,tanA,
                                                .00164,.000044,.00023,"#273C51",0.,.4));
                for (float sign : {-1.f,1.f}) {
                    const auto diagonal=(negative+side*sign).normalized();
                    m_dynamicMeshes.append(makeBox(top+tanA*.000014f,diagonal,tanA,.0059,.000035,.00013,
                                                   bad?"#442C1D":"#71777C",.52,.32));
                }
                if (bad) {
                    auto lid=makeSegment("cyl",top-tanA*.00024f,top+tanA*.00294f,.00302,"#B77A51",.53,.38);
                    lid["virtualVent"]=true;
                    m_dynamicMeshes.append(shaped(lid,Shape::EpoxyDisc));
                }
            }
        } else {
            axialLeads();
            m_dynamicMeshes.append(shaped(makeSegment("cyl",bStart,bEnd,.0024,"#2F4E3C",.1,.48),Shape::Rim));
        }

        // Only meshes belonging to this physical component are selectable.
        // Jumpers, probes and the decoration below must stay click-through.
        const auto partId = QString::fromStdString(c.id);
        for (qsizetype i=firstPartMesh; i<m_dynamicMeshes.size(); ++i)
            if (auto* mesh=get_if<QVariantMap>(&m_dynamicMeshes[i]))
                mesh->insert(QStringLiteral("benchPartId"), partId);

        // Selección bidireccional Esquemático 2D <-> Escena 3D (halo cian)
        if (!m_selectedCompId.isEmpty() && c.id == m_selectedCompId.toStdString()) {
            auto halo = makeSphere(mid + tanA * 0.006f, 0.0038, "#00D8FF", 0.0, 0.18);
            halo["er"] = 0.15; halo["eg"] = 1.25; halo["eb"] = 1.5; halo["lamp"] = true;
            m_dynamicMeshes.append(halo);
        }
    }

    // Label the exact segments as they are emitted, never infer a connection from color.
    qsizetype firstLead = m_dynamicMeshes.size();
    const auto tagLead = [&](const QString& key) {
        if (firstLead == m_dynamicMeshes.size()) return;
        m_generatedLeads.insert(key);
        for (; firstLead < m_dynamicMeshes.size(); ++firstLead) {
            auto part = m_dynamicMeshes.at(firstLead).toMap();
            part["externalLead"] = true;
            part["traceKey"] = key;
            m_dynamicMeshes[firstLead] = part;
        }
    };
    // 2. Cables punto a punto reales (instrumentos <-> protoboard <-> puentes)
    static const char* wireCols[5] = {"#B81E1E", "#191A1D", "#D8AC16", "#1C8C38", "#1E58C8"};
    bool generatorPlugMade[2] = {};
    auto cableExit = [&](const std::string& id, const std::string& peer, QVector3D& normal, const QString& color, bool& device) {
        const QVector3D p = resolveEndpoint3D(id, normal);
        const bool header = id.rfind("ARD:",0) == 0;
        device = !header && id.rfind("H:",0) != 0 && id.rfind("RAIL:",0) != 0;
        const Shaft port{this, m_dynamicMeshes, p, normal};
        if (!device)
            return appendJumperPlug(port, id, header ? QVector3D(1,0,0) : m_assets.breadboard.axisX);
        if (id == "GEN_OUT" || id == "GEN_GND" || id == "GEN2_OUT" || id == "GEN2_GND") {
            const int output = id.rfind("GEN2_",0) == 0 ? 1 : 0;
            const bool shield = id == "GEN_GND" || id == "GEN2_GND";
            // TEC IMG_0071: one cable on CH1. Break out signal and shield
            // only at the far end. Either net may be connected first.
            const QVector3D end = port.at(67) + QVector3D(.006f, -.011f, 0);
            const QVector3D axis = (normal + QVector3D(.22f, -.31f, 0)).normalized();
            const Shaft fork{this, m_dynamicMeshes, end, axis};
            if (!generatorPlugMade[output]) {
                const auto firstPlug = m_dynamicMeshes.size();
                generatorPlugMade[output] = true;
                port.section(-4, 7, 7.49f, "#A7A39B", .86, .25);
                port.section(2, 6, 7.84f, "#848583", .79, .31);
                port.section(6.7f, 20, 6.81f, "#222325", 0., .34);
                port.section(19.6f, 31, 5.22f, "#222326", 0., .45, package::Shape::CableBoot);
                for (float a : {9.f, 12.f, 15.f, 18.f})
                    port.section(a, a + 1.38f, 7.15f, "#333437");
                cables.add({{port.at(31), port.at(44), fork.at(-16), end, 9}}, .00236f, "#1A1B1D");
                fork.section(0, 11, 4.23f, "#252628");
                fork.section(1.4f, 2.2f, 4.32f, "#363739");
                fork.section(8.9f, 9.7f, 4.32f, "#363739");
                // Center and shield share the stem up to the fork, not the branch.
                for (auto i = firstPlug; i < m_dynamicMeshes.size(); ++i) {
                    auto part = m_dynamicMeshes.at(i).toMap();
                    part["sharedStem"] = output + 1;
                    m_dynamicMeshes[i] = part;
                }
            }
            normal = (axis + QVector3D(0, shield ? -.14f : .14f, 0)).normalized();
            return fork.at(11) + QVector3D(0, shield ? -.0017f : .0017f, 0);
        }
        if (id.rfind("BP:",0)==0) {
            // TEC IMG_0090/92: jumper exits at the lug below the collar.
            // A lead from an instrument occupies the banana socket above.
            const bool jumper = peer.rfind("H:",0)==0 || peer.rfind("RAIL:",0)==0 ||
                                peer.rfind("BP:",0)==0 || peer.rfind("ARD:",0)==0;
            if (jumper) {
                device=false;
                const Shaft lug{this,m_dynamicMeshes,port.at(-15.2f),m_assets.breadboard.axisX};
                lug.section(6.8f,8.4f,.69f,"#B99052",.76,.3);
                lug.section(8.4f,10.f,.76f,color);
                normal = lug.axis;
                return lug.at(10);
            }
            port.section(-10, 1.7f, 2.03f, "#B9B3AC", .87, .23);
            port.section(1.7f, 3, 5.14f, color);
            port.section(2.85f, 14, 4.61f, color);
            port.section(13.8f, 20, 3.94f, color, 0., .44, package::Shape::CableBoot);
            return port.at(20);
        }

        // Shrouded banana plug on the front panel of the supply.
        port.section(-7, 1.2f, 2.01f, "#B9B6AF", .87, .24);
        port.section(1, 2.8f, 5.42f, color, 0., .34);
        port.section(2.65f, 12, 4.89f, color, 0., .4);
        port.section(11.8f, 18, 3.62f, color, 0., .47, package::Shape::CableBoot);
        return port.at(18);
    };
    // Collect 3D bounding footprints of tall DIP / multi-pin ICs so board jumper wires
    // arch cleanly over IC packages (e.g. LM3914, NE555, OPAMP, GATE, REGULATOR) instead of piercing them.
    struct IcObstacleBox {
        float minX, maxX, minZ, maxZ, topY;
    };
    std::vector<IcObstacleBox> icBoxes;
    for (const auto& c : m_state.comps) {
        if (c.kind != "LM3914" && c.kind != "NE555" && c.kind != "OPAMP" && c.kind != "GATE" &&
            c.kind != "REGULATOR" && c.kind != "POT" && c.kind != "TRAFO" &&
            c.kind != "IGBT" && c.kind != "TRIAC") continue;
        QVector3D tA, tB;
        const QVector3D pA = resolveEndpoint3D(c.a, tA);
        const QVector3D pB = resolveEndpoint3D(c.b, tB);
        float minX = std::min(pA.x(), pB.x());
        float maxX = std::max(pA.x(), pB.x());
        float minZ = std::min(pA.z(), pB.z());
        float maxZ = std::max(pA.z(), pB.z());
        if (!c.c.empty()) {
            QVector3D tC;
            const QVector3D pC = resolveEndpoint3D(c.c, tC);
            minX = std::min(minX, pC.x()); maxX = std::max(maxX, pC.x());
            minZ = std::min(minZ, pC.z()); maxZ = std::max(maxZ, pC.z());
        }
        const float pad = (c.kind == "LM3914") ? 0.013f : 0.0065f;
        const float topY = std::max(pA.y(), pB.y()) + ((c.kind == "POT" || c.kind == "TRAFO") ? 0.018f : 0.011f);
        icBoxes.push_back({minX - pad, maxX + pad, minZ - pad, maxZ + pad, topY});
    }
    auto wireHitsIcTopY = [&](const QVector3D& a, const QVector3D& b) -> float {
        float clearY = 0.0f;
        for (int s = 1; s <= 7; ++s) {
            const float f = float(s) / 8.0f;
            const float x = a.x() + (b.x() - a.x()) * f;
            const float z = a.z() + (b.z() - a.z()) * f;
            for (const auto& bx : icBoxes) {
                if (x >= bx.minX && x <= bx.maxX && z >= bx.minZ && z <= bx.maxZ) {
                    clearY = std::max(clearY, bx.topY + 0.0055f);
                }
            }
        }
        return clearY;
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
            const auto& dest=aInst?w.b:w.a;
            float approachZ = isGenerator ? -.064f : .052f;
            // A-row GPE leads approach from behind the DMM probes. Distinct
            // entry lanes prevent overlapping jackets on the long run. Pick
            // by terminal, never by user colour or endpoint insertion order.
            if (dest.rfind("H:0:",0)==0) {
                if (source=="PSU_POS" || source=="PSU_CH1_POS") approachZ=-.088f;
                if (source=="PSU_NEG" || source=="PSU_CH1_NEG") approachZ=-.028f;
            }
            const QVector3D approach(delta.x() < 0 ? -.115f : .115f, .021f, approachZ);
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
            cables.add({{start, start+board.axisZ*.026f, front-board.axisX*.040f, front, 16},
                        {front, front+board.axisX*.360f, postA ? c2 : c1, postA ? exitB : exitA, 32}},
                       .0016f, col);
            tagLead("wire:" + QString::fromStdString(w.id));
            continue;
        }
        // A vertical banana plug must leave upward rather than back into its body.
        if (aInst && w.a.rfind("BP:",0)==0) c1=exitA+tanA*.075f;
        if (bInst && w.b.rfind("BP:",0)==0) c2=exitB+tanB*.075f;

        if (!aInst && !bInst) {
            const bool uno = w.a.rfind("ARD:",0)==0 || w.b.rfind("ARD:",0)==0;
            if (!uno && !w.bendGuide.empty()) {
                // Bend guide changes the sleeve only. The ordinary plugs above
                // are still the sole contact points, including after reload.
                QVector3D normal;
                const auto guide=resolveEndpoint3D(w.bendGuide,normal);
                const auto vertex=guide+normal*.010f;
                const auto reach=std::clamp(std::min((vertex-exitA).length(),(exitB-vertex).length())*.19f,
                                            .0012f,.008f);
                const auto tangent=(exitB-exitA).normalized()*reach;
                const auto before=m_dynamicMeshes.size();
                cables.add({{exitA,exitA+tanA*.006f,vertex-tangent,vertex,12},
                            {vertex,vertex+tangent,exitB+tanB*.006f,exitB,12}},.00055f,col);
                if (m_dynamicMeshes.size()>before) {
                    auto jacket=m_dynamicMeshes.last().toMap();
                    jacket["boardBend"]=QString::fromStdString(w.bendGuide);
                    jacket["boardBendPoint"]=QVariant::fromValue(vertex);
                    m_dynamicMeshes.last()=jacket;
                }
            } else {
                const float arch = float(uno ? std::clamp(dist*.44, .012, .051)
                                             : std::clamp(dist*.68, .00265, .027));
                QVector3D ctrlA = exitA + tanA * arch;
                QVector3D ctrlB = exitB + tanB * arch;
                const float icClearY = wireHitsIcTopY(exitA, exitB);
                if (icClearY > 0.0f) {
                    ctrlA.setY(std::max(ctrlA.y(), icClearY));
                    ctrlB.setY(std::max(ctrlB.y(), icClearY));
                }
                cables.add({{exitA, ctrlA, ctrlB, exitB, uno ? 24 : 12}},
                           .00055f, col);
            }
        } else if (aInst != bInst) {
            // A thicker patch lead must still fit inside a 2.26 mm shell. Let
            // the last bend feed the mould axially in either insertion order.
            const auto contact = aInst ? exitB : exitA;
            const auto up = aInst ? tanB : tanA;
            const auto approach = (aInst ? c2 : c1) - contact;
            const auto turn = contact + up*.012f + approach*.18f;
            const auto tangent = approach*.09f;
            cables.add({{aInst ? exitA : exitB, aInst ? c1 : c2, turn+tangent, turn, 24},
                        {turn, turn-tangent, contact+up*.007f, contact, 8}}, .00085f, col);
        } else {
            cables.add({{exitA, c1, c2, exitB, 32}}, .00155f, col);
        }
        tagLead("wire:" + QString::fromStdString(w.id));
    }

    // 3. Sondas físicas GDS-1202B (BNC exacto -> cable coaxial -> gancho en tip1 y clip en gnd1)
    // Two board posts can be in the opposite order to their instrument jacks.
    // Only reorient overlapping grip envelopes. Direct jaws stay on the lead.
    const auto& pair=m_state.scope;
    QVector3D clipAxes[2];
    if (pair.probe1!="off" && pair.probe2!="off" &&
        pair.gnd1.starts_with("H:") && pair.gnd2.starts_with("H:") &&
        m_scopeContacts[0].ground.part.empty() && m_scopeContacts[1].ground.part.empty()) {
        QVector3D up1,up2;
        const auto d=resolveEndpoint3D(pair.gnd1,up1)-resolveEndpoint3D(pair.gnd2,up2);
        const auto left=scopeClipAxis(up1,false), right=scopeClipAxis(up2,true);
        const auto gap=[&](const QVector3D& a,const QVector3D& b) {
            const auto c=QVector3D::dotProduct(a,b);
            if (std::abs(c)>.999999f) return 0.f;
            const auto u=QVector3D::dotProduct(a,d), v=QVector3D::dotProduct(b,d);
            const auto arm=[](float t){return std::clamp(t,.0053f,.028f);};
            const auto first=arm((c*v-u)/(1.f-c*c));
            const auto second=arm(c*first+v);
            return (d+a*arm(c*second-u)-b*second).length();
        };
        // Include the 4.30 mm wide tab: hypot(2.15,2.82+0.655) < 4.10 mm.
        constexpr float safeGap=2*.00410f+.00025f;
        if (gap(left,right)<safeGap && !d.isNull()) {
            // Keep both leads facing the user if a wider spread clears the tabs.
            const auto wideR=(up1*.45f+QVector3D(.65f,0,.74f)).normalized();
            const auto wideL=(up2*.45f+QVector3D(-.65f,0,.74f)).normalized();
            if (gap(right,left)>=safeGap) {
                clipAxes[0]=right;
                clipAxes[1]=left;
            } else if (gap(wideR,wideL)>=safeGap) {
                clipAxes[0]=wideR;
                clipAxes[1]=wideL;
            } else {
                // Neighbouring posts: fan the grips apart in the board plane.
                const auto away=d.normalized()*.74f;
                clipAxes[0]=(up1*.45f+away).normalized();
                clipAxes[1]=(up2*.45f-away).normalized();
            }
        }
    }
    for (int channel : {1, 2}) {
        const bool ch2 = channel == 2;
        const auto& probe = ch2 ? m_state.scope.probe2 : m_state.scope.probe1;
        const auto& tip = ch2 ? m_state.scope.tip2 : m_state.scope.tip1;
        const auto& gnd = ch2 ? m_state.scope.gnd2 : m_state.scope.gnd1;
        QVector3D bncTan;
        QVector3D bnc = m_assets.terminals.value(ch2 ? "GDS_CH2" : "GDS_CH1", QVector3D(-0.10f, 0.03f, -0.09f));
        bncTan = QVector3D(0.0f, 0.159318f, 0.987227f).normalized();
        if (probe != "off") {
            QString ringCol = ch2 ? "#30B7D9" : (probe == "10x") ? "#4A5260" : (probe == "bnc" ? "#D2D5DA" : "#E86A92");
            const Shaft bncPlug{this, m_dynamicMeshes, bnc, bncTan};
            appendBncShell(bncPlug, ringCol);
            const auto plugEnd = bncPlug.at(26);

            const auto& contacts=m_scopeContacts[channel-1];
            const auto seat=[&](const std::string& ep,const DmmTouch& touch) {
                ScopeSeat end;
                if (ep.empty()) return end;
                end.seated=true;
                end.point=resolveEndpoint3D(ep,end.up);
                if (!touch.part.empty()) {
                    if (!touch.kelvin()) {
                        QVector3D unused;
                        const auto other=resolveEndpoint3D(touch.leg==DmmTouch::Leg::B ? touch.a : touch.b,unused);
                        end.outward=(end.point-other).normalized();
                    }
                    end.point=touch.point;
                    end.normal=touch.normal;
                    end.terminal=touch.label();
                }
                return end;
            };
            auto ground=seat(gnd,contacts.ground);
            ground.farJaw=contacts.farJaw;
            ground.socketAxis=clipAxes[channel-1];
            auto signal=seat(tip,contacts.tip);
            // The two barrel axes and the return clips fan out around the
            // offset R2. A direct contact or a relocated lead keeps its own pose.
            if (p9R2) {
                const auto& board=m_assets.breadboard;
                const auto axis=[&](float x,float y,float z) {
                    return (board.axisX*x+board.axisY*y+board.axisZ*z).normalized();
                };
                if (tip=="H:7:9" && ch2!=p9XY) signal.socketAxis=axis(-.25f,0,1);
                if (!p9XY && !ch2 && tip=="H:2:8") signal.socketAxis=axis(-.95f,0,.75f);
                if (p9XY && ch2 && tip=="H:2:20") signal.socketAxis=axis(.7f,.06f,.95f);
                if (!ch2 && gnd=="H:0:14") ground.socketAxis=axis(-.1f,.85f,.7f);
                if (ch2 && gnd=="H:4:14") ground.socketAxis=axis(.55f,-.45f,1);
            }
            appendScopeHandle(this,m_dynamicMeshes,cables,signal,plugEnd,bncTan,
                              ch2,ringCol,ground,probe);
        } else if (!ch2) {
            // Sonda desconectada reposando sobre el mesón delante del panel izquierdo (H01 visual: BNC CH1 vacío)
            // Rest the same physical collar and guard on the mat, not a short
            // placeholder cable. Neither loose end changes the electrical state.
            const Shaft loose{this, m_dynamicMeshes, {-.315f,.0078f,.045f},
                              QVector3D(-.88f,0,.475f).normalized()};
            const Shaft probe{this, m_dynamicMeshes, {-.47f,.00684f,.171f},
                              QVector3D(.93f,0,-.35f).normalized()};
            appendBncShell(loose, "#4A5260");
            loose.section(-1.3f, -.94f, 5.8f, "#1F2022", .04, .52);
            loose.section(-1.55f, -1.27f, 3.1f, "#DDD7CB", 0., .44);
            loose.section(-2.2f, -1.45f, .68f, "#BDA16B", .89, .23);
            appendProbeGrip(probe, "#4A5260");
            probe.section(-4.5f, .7f, .51f, "#C7C6C5", .85, .26);
            const QVector3D left(-.53f,.0025f,.138f), front(-.405f,.0025f,.228f);
            cables.add({{loose.at(26), loose.at(75), {-.53f,.0025f,.04f}, left, 17},
                        {left, {-.53f,.0025f,.202f}, {-.47f,.0025f,.228f}, front, 16},
                        {front, {-.305f,.0025f,.228f}, probe.at(140), probe.at(79), 20}},
                       .0018f, "#1D1E21");
        }
        tagLead(ch2 ? "gds:2" : "gds:1");
    }

    // 4. Puntas reales del multímetro GDM-8341 (conectadas a GDM_HI/GDM_MA y GDM_COM -> hoyos probados)
    if (!dmmProbesDetached()) {
        // Each lead remains visible independently, even without a closed circuit.
        auto addDmmProbe = [&](bool black) {
            const auto& ep = black ? m_state.dmm.probeB : m_state.dmm.probeR;
            if (ep.empty()) return;
            QVector3D pTan, hTan;
            const auto port = resolveEndpoint3D(black ? "DMM_LO" : "DMM_HI", pTan);
            const auto hole = resolveEndpoint3D(ep, hTan);
            const QString col = black ? "#1A1B1E" : "#B81E1E";
            const QVector3D normal(-0.1522f, 0.2955f, 0.943f);
            const Shaft plug{this, m_dynamicMeshes, port, normal.normalized()};
            const auto pOut = plug.at(24);
            plug.section(-4, .8f, 2.02f, "#BAB9B4", .84, .23);
            plug.section(.7f, 18, 5.45f, "#DED9CF", 0., .39);
            plug.section(.8f, 2.2f, 5.9f, "#E8E3D8");
            for (float k : {6.f, 8.6f, 11.2f, 13.8f})
                plug.section(k, k+1.25f, 5.85f, "#D3CEC4", 0., .46);
            plug.section(17.7f, 24, 3.65f, "#DDD8CD", 0., .42, package::Shape::CableBoot);
            // IMG_0165 / IMG_0166: pale shafts with coloured tips and a flared stop.
            const auto& touch=black ? m_blackTouch : m_redTouch;
            const bool direct=!touch.part.empty();
            auto axis=(hTan*.62f+QVector3D(black ? .75f : .45f,0,black ? .30f : -.02f)).normalized();
            auto start=hole+hTan*.0018f;
            if (direct) {
                QVector3D unused;
                const auto other=resolveEndpoint3D(touch.leg==DmmTouch::Leg::B ? touch.a : touch.b,unused);
                const auto outward=touch.kelvin() ? QVector3D{} : (hole-other).normalized();
                axis=(hTan*.85f+outward*.55f+touch.normal*.85f).normalized();
                const float incidence=QVector3D::dotProduct(axis,touch.normal);
                if (incidence<.45f) axis=(axis+touch.normal*(.55f-incidence)).normalized();
                start=touch.point+axis*.0029f;
                // The lathed needle's local -Y pole is the picked metal surface.
                // No second pin is inserted into the resistor's occupied hole.
                const auto key=QStringLiteral("gdmContactNeedle");
                auto* needle=findChild<QQuick3DGeometry*>(key,Qt::FindDirectChildrenOnly);
                if (!needle) {
                    package::detail::Surface profile;
                    profile.turn({{0,0},{.016f,.075f},{.83f,.975f},{.90f,1},{1,1},{1,0}});
                    needle=package::upload(this,key,profile);
                }
                auto tip=makeSegment("cyl",touch.point,start,.00045,"#D4D7DC",.93,.16);
                tip["packageGeometry"]=QVariant::fromValue(needle);
                tip["dmmContact"]=touch.label();
                tip["dmmEndpoint"]=QString::fromStdString(touch.endpoint());
                m_dynamicMeshes.append(tip);
            } else {
                m_dynamicMeshes.append(makeSegment("cyl",hole-hTan*.002f,start,.00031,"#D4D7DC",.93,.16));
            }
            const Shaft stylus{this,m_dynamicMeshes,start,axis};
            const QString shell = "#E1DCD0";
            stylus.section(direct ? -.12f : -.35f,10.8f,.45f,"#D4D7DC",.91,.19);
            stylus.section(10.6f, 25, 2.87f, col, 0., .35, package::Shape::ProbeNose);
            stylus.section(24.8f, 30.5f, 3.24f, shell);
            stylus.section(29.6f, 32.7f, 5.89f, shell, 0., .37, package::Shape::ProbeGuard);
            stylus.section(32.5f, 35, 4.15f, "#BCB8AE");
            stylus.section(34.7f, 76, 3.53f, shell, 0., .38);
            stylus.section(36.4f, 37.1f, 3.61f, "#C7C2B8");
            stylus.section(75.7f, 81, 2.96f, shell);
            stylus.section(80.7f, 89, 2.62f, col, 0., .46, package::Shape::CableBoot);
            const QVector3D bend = pOut + QVector3D(.032f, -.003f, .063f);
            cables.add({{pOut, pOut + normal * .026f, bend + QVector3D(-.006f, .007f, -.019f), bend, 9},
                        {bend, bend + QVector3D(.032f, -.061f, .139f), stylus.at(196), stylus.at(89), 40}},
                       .00145f, col);
            tagLead(black ? "gdm:com" : "gdm:red");
        };
        addDmmProbe(false);
        addDmmProbe(true);
    }

    // Two independent contact boots. Do not reuse the primary GDM's jack,
    // 2ND control, cable pose, material, or contact identity.
    if (m_state.dmm2.installed) {
        const auto addAuxContact=[&](const std::string& endpoint, bool com) {
            if (endpoint.empty() || !lab::validDmm2Endpoint(endpoint)) return;
            QVector3D normal;
            const auto hole=resolveEndpoint3D(endpoint,normal);
            const auto tip=hole+normal*.00235f;
            const auto top=hole+normal*.0080f;
            auto pin=makeSegment("cyl",hole-normal*.00165f,tip,.00030f,"#C5CAD3",.86,.20);
            auto boot=makeSegment("cyl",tip,top,.00079f,com?"#6054A0":"#E07228",.02,.40);
            pin["benchDmm2Seat"]=QString::fromStdString(endpoint);
            boot["benchDmm2Seat"]=QString::fromStdString(endpoint);
            m_dynamicMeshes.append(pin);
            m_dynamicMeshes.append(boot);
        };
        addAuxContact(m_state.dmm2.probeR,false);
        addAuxContact(m_state.dmm2.probeB,true);
    }

    if (rgbFound) {
        const auto high=std::max({red,green,blue});
        auto tint=high>.001?QColor::fromRgbF(red/high,green/high,blue/high):QColor("#596368");
        drawLed(commonPos,commonNormal,commonAxis,tint,high,true);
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
        m["rawA"] = QString::fromStdString(c.a);
        m["rawB"] = QString::fromStdString(c.b);
        m["nominal"] = c.nominal;
        m["esr"] = c.esr;
        m["failure"] = QString::fromStdString(c.failure);
        m["subtype"] = QString::fromStdString(c.subtype);
        if (c.kind=="POT") m["potPos"] = c.potPos;
        out.append(m);
    }
    return out;
}

QVariantList LabBridge::wiresList() const {
    QVariantList out;
    for (const auto& w : m_state.wires) {
        QVariantMap m;
        m["id"] = QString::fromStdString(w.id);
        m["rawA"] = QString::fromStdString(w.a);
        m["rawB"] = QString::fromStdString(w.b);
        m["a"] = QString::fromStdString(lab::endpointLabel(w.a));
        m["b"] = QString::fromStdString(lab::endpointLabel(w.b));
        out.append(m);
    }
    return out;
}

// Read-only topology. Do not substitute the frozen acquisition, infer current
// from the presence of a cable, or present ideal node voltages as readings.
QVariantList LabBridge::connectionTraces() const {
    QVariantList rows;
    const lab::BoardNets nets(m_state);
    const auto node = [&](const std::string& ep) {
        return ep.empty() ? QStringLiteral("—") : QString::fromStdString(nets.node(ep));
    };
    const auto label = [](const std::string& ep) {
        if (ep.empty()) return QStringLiteral("sin extremo");
        if (ep == "GEN2_GND") return QStringLiteral("GEN2_GND");
        return QString::fromStdString(lab::endpointLabel(ep));
    };
    const auto append = [&](const QString& key, const QString& title, const QString& route,
                            const QString& detail, int stems = 0) {
        rows.append(QVariantMap{{"traceKey", key}, {"title", title}, {"route", route},
            {"detail", detail}, {"hasMesh", m_generatedLeads.contains(key)}, {"stems", stems}});
    };
    const auto stem = [](const std::string& ep) {
        if (ep == "GEN_OUT" || ep == "GEN_GND") return 1;
        if (ep == "GEN2_OUT" || ep == "GEN2_GND") return 2;
        return 0;
    };
    for (const auto& w : m_state.wires) {
        const auto id = QString::fromStdString(w.id);
        auto detail = QStringLiteral("Nodo %1").arg(node(w.a));
        if (w.a.empty() || w.b.empty()) detail = QStringLiteral("Falta un extremo");
        else if (lab::rawNetOfEndpoint(w.a) == lab::rawNetOfEndpoint(w.b))
            detail += QStringLiteral(" · ya unidos sin este cable");
        for (const auto* end : {&w.a, &w.b}) {
            const auto net = lab::rawNetOfEndpoint(*end);
            if (net == "PSU_CH1_POS" || net == "PSU_CH1_NEG")
                detail += m_state.psu.on && m_state.psu.ch1On ? " · CH1 ON" : " · CH1 OFF";
            else if (net == "PSU_CH2_POS" || net == "PSU_CH2_NEG")
                detail += m_state.psu.on && m_state.psu.ch2On ? " · CH2 ON" : " · CH2 OFF";
            else if (net == "GEN_OUT" || net == "GEN2_OUT") {
                const bool on = m_state.genPower && (net == "GEN_OUT" ? m_state.gen.on : m_state.gen2.on);
                detail += on ? " · salida ON" : " · salida OFF";
            }
        }
        append("wire:" + id, id, label(w.a) + " ↔ " + label(w.b), detail, stem(w.a) | stem(w.b));
    }
    const auto& sc = m_state.scope;
    for (int ch : {1, 2}) {
        const auto& mode = ch == 1 ? sc.probe1 : sc.probe2;
        const auto& tip = ch == 1 ? sc.tip1 : sc.tip2;
        const auto& gnd = ch == 1 ? sc.gnd1 : sc.gnd2;
        const auto key = QStringLiteral("gds:%1").arg(ch);
        const auto title = QStringLiteral("GDS · CH%1").arg(ch);
        if (mode == "off") {
            append(key, title, ch == 1 ? "Sonda en reposo" : "Sin sonda", "Entrada desconectada");
            continue;
        }
        QString detail;
        if (tip.empty() || gnd.empty()) detail = "Entrada incompleta";
        else if (node(tip) == node(gnd)) detail = "Punta y pinza en el mismo nodo " + node(tip);
        else detail = QStringLiteral("Carga %1 · nodos %2 / %3")
                         .arg(QString::fromStdString(mode),node(tip),node(gnd));
        if (!(ch == 1 ? sc.ch1On : sc.ch2On)) detail += " · traza oculta";
        if (m_output.sharedGround) detail += " · retorno común entre nodos";
        const auto& contacts=m_scopeContacts[ch-1];
        const auto target=[&](const auto& touch,const auto& ep) {
            return touch.part.empty() ? label(ep) : touch.label()+" ("+label(ep)+")";
        };
        append(key,title,"Punta "+target(contacts.tip,tip)+" · pinza "+target(contacts.ground,gnd),detail);
    }
    const auto& dm = m_state.dmm;
    QString state;
    if (!dmmProbes()) state = dmmProbesDetached() ? "Sin puntas" : "Falta una punta";
    else if (dm.lowJack && dm.fuseOpen) state = "Fusible de mA abierto";
    else if (dm.highJack && dm.fuse12AOpen) state = "Fusible de 12 A abierto";
    else if (node(dm.probeR) == node(dm.probeB)) state = "Mismo nodo";
    else if (m_output.jackMismatch) state = (dm.lowJack || dm.highJack) ? "Borne incorrecto · shunt conectado" : "Borne incorrecto";
    else state = m_output.dmmConnected ? "Entrada conectada" : "Entrada no confirmada";
    for (const bool red : {true, false}) {
        const auto& end = red ? dm.probeR : dm.probeB;
        const QString jack = red ? (dm.highJack ? "12A" : (dm.lowJack ? "mA" : "V")) : "COM";
        const auto& touch=red ? m_redTouch : m_blackTouch;
        const auto destination=touch.part.empty() ? label(end) : touch.label()+" · "+label(end);
        append(red ? "gdm:red" : "gdm:com", "GDM · " + jack, destination,
               end.empty() ? state : "Nodo " + node(end) + " · " + state);
    }
    return rows;
}

QVariantList LabBridge::diagsList() const {
    QVariantList out;
    const lab::BoardNets nets(m_state);
    for (const auto& d : m_output.compDiags) {
        QVariantMap m;
        m["id"] = QString::fromStdString(d.id);
        m["v"] = d.voltageV;
        m["i"] = d.currentA;
        m["p"] = d.thermal.powerW;
        m["tempC"] = d.thermal.tempC;
        m["hot"] = d.thermal.hot;
        m["damaged"] = d.thermal.damaged;
        // Legacy v is the DC operating point, not the load's RMS reading.
        // Keep legacy keys for saved clients and label the displayed quantity.
        const auto comp = std::find_if(m_state.comps.begin(), m_state.comps.end(),
            [&](const auto& c) { return c.id == d.id; });
        const bool disconnected = d.openBranch || comp == m_state.comps.end()
            || comp->pinADisconnected || comp->pinBDisconnected;
        QString value;
        if (!m_output.ok) {
            value = QStringLiteral("sin solución");
        } else if (disconnected) {
            value = QStringLiteral("rama abierta");
        } else {
            const bool dynamic = (m_state.genPower && (m_state.gen.on || m_state.gen2.on))
                || m_state.psu.rippleVrms > 0. || !m_state.externalPinVoltages.empty();
            const double rms = dynamic ? nets.rms(*comp, m_output) : NAN;
            if (std::isfinite(rms)) {
                m["rmsV"] = rms;
                value = QString::number(rms, 'g', 5) + " V RMS";
            } else if (m_output.dc.ok && std::isfinite(d.voltageV)) {
                value = QString::number(d.voltageV, 'g', 5) + QStringLiteral(" V · punto DC");
            } else {
                value = QStringLiteral("sin lectura");
            }
            if (std::isfinite(d.thermal.tempC))
                value += QStringLiteral(" · %1 °C").arg(d.thermal.tempC, 0, 'f', 1);
        }
        m["displayText"] = QString::fromStdString(d.id) + ": " + value;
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
    m_redTouch={}; m_blackTouch={};
    m_scopeContacts={};
    m_instanceFootprints.clear();
    m_selectedCompId.clear();
    m_caliperA.clear();
    m_caliperB.clear();
    m_tracedHole.clear();
    if (m_activeTool=="tool_caliper") m_activeTool="inspect";
    endPanelHold(true);
    m_hanEntry.clear(); m_hanMenu.clear(); m_hanChannel = 1; m_hanDigit = 0;
    m_hanHelp.clear(); m_hanPeriod = false; m_hanAngle = 0.; m_hanParam = "freq";
    m_hanTrigFlash = false;
    m_dmmPower = true;
    m_dmmTrigFrozen = false;
    m_dmmHeld = m_dmmShift = m_dmmSecond = false;
    m_peak.clearPanel();
    m_reference = {};
    m_compare.reset();
    m_math.reset();
    m_dmmMenu.close();
    m_level = {};
    m_level.selectOhms(m_state.dmm.dbmRefOhms);
    m_mathMenu=false; m_mathAdjust=0;
    m_measures = {};
    m_gdsActiveChannel = 1;
    m_zoomPlayTimer.stop();
    m_gdsPower = true;
    m_gdsAtlasOverlay = false;
    m_gdsProbeCompConnected = false;
    m_gdsExtTrigConnected = false;
    m_gdsPopup.clear();
    m_gdsModel.resetDefault();
    m_psuView = m_psuLock = m_psuFineStep = m_forceTrigger = m_triggerMenu = false;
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
    const bool auxFuse=dmm2FuseOpen(), auxInstalled=dmm2Installed();
    const std::string prevSolver = m_state.solverBackend;
    m_activeTool="inspect";
    m_state = lab::makePresetBench(std::max(0, std::min(14, id)));
    m_state.dmm.fuseOpen=fuse;
    m_state.dmm2.fuseOpen=auxFuse;
    m_state.dmm2.installed=auxInstalled;
    if (!prevSolver.empty()) m_state.solverBackend = prevSolver;
    m_liftId.clear();
    resetPanelState();
    m_hasFrozenScope = false;
    m_savedProbeR = m_state.dmm.probeR.empty() ? "H:4:6" : m_state.dmm.probeR;
    m_savedProbeB = m_state.dmm.probeB.empty() ? "H:4:11" : m_state.dmm.probeB;
    recompute(m_state.presetId == 5
        ? QStringLiteral("Dos cargas de 50 Ω · HighZ es la referencia de amplitud del generador")
        : QString("Preset %1 cargado").arg(m_state.presetId));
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

void LabBridge::scopeSetTraceColor(int channel, const QString& hexColor) {
    const QColor c(hexColor.trimmed());
    if (!c.isValid()) return;
    const std::string hex = c.name(QColor::HexRgb).toStdString();
    if (channel == 1) m_state.scope.ch1ColorHex = hex;
    else if (channel == 2) m_state.scope.ch2ColorHex = hex;
    else if (channel == 3) m_state.scope.mathColorHex = hex;
    else return;
    if (m_scopeTex) m_scopeTex->updateFromImage(currentScopeImage());
    m_notice = QStringLiteral("Color de traza %1 actualizado a %2")
                   .arg(channel == 1 ? QStringLiteral("CH1") : (channel == 2 ? QStringLiteral("CH2") : QStringLiteral("Math")))
                   .arg(QString::fromStdString(hex));
    emit stateChanged();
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
        m_gdsAtlasOverlay = false; m_gdsPopup.clear(); m_gdsExtTrigConnected = false;
        m_gdsModel.resetDefault();
        m_state.scope.measureMenu = false;
        m_measures = {};
        m_state.scope.mathMode=0; m_state.scope.mathY=0.; m_state.scope.mathVdiv=1.;
        m_state.scope.mathA=1; m_state.scope.mathB=2;
        m_state.scope.run = true;
        m_state.scope.vdiv1 = 2.0; m_state.scope.vdiv2 = 2.0; m_state.scope.sdiv = 0.001;
        m_state.scope.hPosDiv = m_gdsModel.settings().timebase.positionDivisions();
        m_state.scope.trigLevel = 0.0; m_state.scope.coupling1 = 0; m_state.scope.bwLimit = false;
        m_state.scope.invert1 = false; m_state.scope.fftOn = false; m_state.scope.cursorsOn = false;
        m_state.scope.cursorSource="CH1"; m_state.scope.cursorMode="BOTH";
        m_state.scope.ch1CurrentProbe=m_state.scope.ch2CurrentProbe=false;
        m_state.scope.cx1Div=-2.; m_state.scope.cx2Div=2.;
        m_state.scope.cy1Div=-1.; m_state.scope.cy2Div=1.;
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
        // The inspector can dismiss cursors opened from the front panel.
        if (!m_state.scope.cursorsOn && m_gdsModel.currentRoot()=="cursor") {
            m_gdsAtlasOverlay=false;
            m_gdsModel.closeMenu();
        }
        refreshScopeCursors(m_state.scope.cursorsOn ? "GDS Cursor ON" : "GDS Cursor OFF");
        return;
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
    m_peak.reset(m_state.dmm);
    m_reference.reset(m_state.dmm);
    m_compare.reset();
    m_math.reset();
    m_dmmMenu.close();
    m_level.clear();
    m_dmmShift = false;
    m_dmmTrigFrozen = false;
    if (dmmMode() != mode) {
        m_dmmSecond = false; m_state.dmm.secondary.clear();
        m_state.dmm.hold = m_state.dmm.rel = false;
        m_state.dmm.manualFullScale = 0.;
    }
    m_state.dmm.mode = mode.toStdString();
    recompute(QString("GDM-8341 -> %1").arg(mode));
}

void LabBridge::setDmmHold(bool on) {
    if (!m_dmmPower) return;
    if (!on) {
        m_state.dmm.hold = false;
        m_dmmHeld = false;
        refreshDmmPanel("GDM: lectura continua");
    } else {
        toggleDmmFlag("hold");
    }
}

void LabBridge::toggleDmmLevel(bool relativeDb) {
    if (!m_dmmPower) return;
    const auto& d = m_state.dmm;
    if (d.hold || d.rel || d.minMaxActive || m_math.open() || m_compare.active() || !d.secondary.empty()) {
        refreshDmmPanel("GDM: salga de HOLD, REL, MATH, COMP, MX/MN o la lectura dual antes de medir niveles");
        return;
    }
    const bool ok = m_level.press(relativeDb, d.mode, m_output.dmmMain, m_output.dmmConnected);
    refreshDmmPanel(!ok ? QStringLiteral("GDM: seleccione DCV o ACV con lectura válida; dB requiere señal no nula") :
              m_level.active() ? QString("GDM: %1").arg(QString::fromStdString(m_level.primary().unit)) :
              QStringLiteral("GDM: tensión medida"));
}

void LabBridge::cycleDmmRate() {
    if (!m_dmmPower) return;
    static constexpr char kRates[3] = {'S', 'M', 'F'};
    int idx = 1;
    for (int i = 0; i < 3; ++i) if (m_state.dmm.detRate == kRates[i]) idx = i;
    m_state.dmm.detRate = kRates[(idx + 1) % 3];
    const QString rLabel = (m_state.dmm.detRate == 'S') ? "Slow (2.5 rdg/s)"
                         : (m_state.dmm.detRate == 'F' ? "Fast (40 rdg/s)" : "Medium (10 rdg/s)");
    recompute("GDM tasa de lectura -> " + rLabel);
}

void LabBridge::selectDmmJack(const QString& jack) {
    const QString j = jack.trimmed().toUpper();
    if (j == "MA" || j == "0.5A" || j == "500MA") {
        m_state.dmm.lowJack = true;
        m_state.dmm.highJack = false;
        recompute("Entrada GDM: borne 0,5 A (fusible T0.5A)");
    } else if (j == "12A" || j == "10A" || j == "HI_A") {
        m_state.dmm.lowJack = false;
        m_state.dmm.highJack = true;
        recompute("Entrada GDM: borne 10 A / MAX 12 A (shunt 0,01 Ω)");
    } else {
        m_state.dmm.lowJack = false;
        m_state.dmm.highJack = false;
        recompute("Entrada GDM: borne V / Ω / Hz");
    }
}

void LabBridge::toggleDmmPower() {
    m_dmmPower = !m_dmmPower;
    if (!m_dmmPower) {
        m_dmmMenu.close();
        m_math.reset();
        m_compare.reset();
        m_reference.cancel();
        m_dmmShift = false;
        m_dmmTrigFrozen = false;
    }
    refreshDmmPanel(m_dmmPower ? "GDM-8341 encendido" : "GDM-8341 apagado");
}

void LabBridge::toggleDmmMenu() {
    if (!m_dmmPower) return;
    m_dmmMenu.toggle();
    refreshDmmPanel(QString::fromStdString(m_dmmMenu.statusSummary(m_state.dmm)));
}

void LabBridge::triggerDmmNow() {
    if (!m_dmmPower) return;
    if (m_state.dmm.trigExt) {
        m_dmmTrigFrozen = false;
        recompute("GDM TRIG: muestra única adquirida (EXT)");
        m_dmmTrigSnapshot = m_output.dmmMain;
        m_dmmTrigFrozen = true;
        refreshDmmPanel("GDM TRIG: muestra única retenida (EXT)");
    } else {
        recompute("GDM TRIG: lectura disparada (INT)");
    }
}

void LabBridge::toggleDmmMath() {
    if (!m_dmmPower) return;
    if (m_math.open()) {
        m_math.reset();
        refreshDmmPanel("GDM: MATH desactivado");
    } else if (!m_level.active() && !m_dmmSecond && !m_compare.active() &&
               m_math.begin(m_state.dmm, m_output.dmmMain, m_output.dmmConnected)) {
        refreshDmmPanel("GDM MATH: MX+B / 1/X / REF% · ↑↓ elegir · Enter confirmar · SHIFT salir");
    } else {
        refreshDmmPanel("GDM: MATH requiere lectura válida sin HOLD, REL, MX/MN, COMP, niveles ni dual");
    }
}

void LabBridge::toggleDmmComp() {
    if (!m_dmmPower) return;
    if (m_compare.active()) {
        m_compare.reset();
        refreshDmmPanel("GDM: comparación desactivada");
    } else {
        const bool ok = !m_level.active() && !m_dmmSecond && !m_math.open() &&
            m_compare.begin(m_state.dmm, m_output.dmmMain, m_output.dmmConnected);
        refreshDmmPanel(ok ? "GDM: límite HIGH · ◁ ▷ elegir, ↑ ↓ ajustar, 2ND ±, Enter guardar, SHIFT cancelar" :
                             "GDM: COMP requiere entrada válida sin REL, HOLD, MATH, niveles, MX/MN ni dual");
    }
}

void LabBridge::togglePsuPower() {
    m_psuBlink.stop();
    m_psuSetup = PsuSetup::None;
    m_psuPower = !m_psuPower;
    m_psuView = m_psuLock = false;
    m_state.psu.on = m_psuPower && m_psuStartup;
    recompute(!m_psuPower ? "GPE apagada. Arrastre SET VIEW u ON/OFF a POWER para configurar" :
              (m_state.psu.on ? "GPE: arranque con salida ON" : "GPE: conectado, salida OFF"));
}

void LabBridge::togglePsuSetView() {
    if (!m_psuPower || psuSettingUp()) return;
    m_psuView = m_state.psu.on && !m_psuView;
    recompute(m_psuView ? "GPE: consignas V/I" : "GPE: lectura de salida");
}

void LabBridge::togglePsuLock() {
    if (!m_psuPower || psuSettingUp()) return;
    m_psuView = false;
    m_psuLock = !m_psuLock;
    if (!m_psuLock) m_state.psu.on = false;
    recompute(m_psuLock ? "GPE: V bloqueado (KEY LOCK)" : "GPE: desbloqueado, salida OFF");
}

void LabBridge::togglePsuFineStep() {
    if (!m_psuPower || psuSettingUp()) return;
    m_psuFineStep = !m_psuFineStep;
    m_notice = m_psuFineStep
        ? (m_psuFour ? "GPE-2323 paso FINO (0.01 V / 0.001 A)" : "GPE-2323 paso FINO (0.1 V / 0.01 A)")
        : "GPE-2323 paso GRUESO (0.5 V / 0.05 A)";
    ++m_tick;
    emit stateChanged();
}

void LabBridge::setPsuFourDigits(bool four) {
    if (m_psuFour == four) return;
    m_psuFour = four;
    if (m_psuTex) m_psuTex->updateFromImage(paintPsuScreen(m_state, m_output, this));
    m_notice = m_psuFour ? "GPE-2323 resolución LCD: 4 dígitos (0.01 V / 0.001 A)"
                         : "GPE-2323 resolución LCD: 3 dígitos (0.1 V / 0.01 A)";
    ++m_tick;
    emit stateChanged();
}

void LabBridge::setPsuStartupOn(bool on) {
    m_psuStartup = on;
    m_notice = m_psuStartup ? "GPE-2323 arranque: salida ON al encender"
                            : "GPE-2323 arranque: salida OFF al encender";
    emit stateChanged();
}

void LabBridge::setPsuRippleMv(double mv) {
    if (!std::isfinite(mv)) return;
    m_state.psu.rippleVrms = std::clamp(mv, 0.0, 200.0) * 1e-3;
    recompute(QString("GPE-2323 ripple AC -> %1 mVrms").arg(m_state.psu.rippleVrms * 1e3, 0, 'f', 1));
}

void LabBridge::setGdsActiveChannel(int ch) {
    m_gdsActiveChannel = (ch == 2) ? 2 : 1;
    refreshScopePanel(QString("GDS canal activo -> CH%1").arg(m_gdsActiveChannel));
}

double LabBridge::hanMaxFreqHz() const {
    const QString v = m_genVariant.toUpper();
    if (v.contains("3015")) return 15e6;
    if (v.contains("3025")) return 25e6;
    if (v.contains("3040") || v.contains("3042")) return 40e6;
    if (v.contains("3060") || v.contains("3062")) return 60e6;
    if (v.contains("3080") || v.contains("3082")) return 80e6;
    return 100e6;
}

void LabBridge::setHanModMode(const QString& mode) {
    if (!m_state.genPower) return;
    const QString m = mode.trimmed().toLower();
    static const QStringList kAllowed{"none","am","dsbam","fm","pm","ask","fsk","3fsk","4fsk","psk","bpsk","qpsk","osk","pwm"};
    if (!kAllowed.contains(m)) return;
    auto& g = generator();
    g.modMode = m.toStdString();
    if (m != "none") { g.sweepOn = false; g.burstOn = false; }
    recompute(QString("Hantek CH%1 Modulación -> %2").arg(m_hanChannel).arg(m.toUpper()));
}

void LabBridge::setHanSweepOn(bool on, bool logSweep) {
    if (!m_state.genPower) return;
    auto& g = generator();
    g.sweepOn = on;
    g.sweepLog = logSweep;
    if (on) { g.burstOn = false; g.modMode = "none"; }
    recompute(QString("Hantek CH%1 Sweep %2 (%3)").arg(m_hanChannel).arg(on ? "ON" : "OFF", logSweep ? "Log" : "Linear"));
}

void LabBridge::setHanBurstOn(bool on, const QString& burstMode) {
    if (!m_state.genPower) return;
    auto& g = generator();
    g.burstOn = on;
    const QString bm = burstMode.trimmed().toUpper();
    if (bm == "TRIG" || bm == "INF" || bm == "GAT") g.burstMode = bm.toStdString();
    if (on) { g.sweepOn = false; g.modMode = "none"; }
    recompute(QString("Hantek CH%1 Burst %2 (%3)").arg(m_hanChannel).arg(on ? "ON" : "OFF", QString::fromStdString(g.burstMode)));
}

void LabBridge::triggerHanManual() {
    if (!m_state.genPower) return;
    auto& g = generator();
    ++g.manualTrigSeq;
    m_hanTrigFlash = true;
    recompute(QString("Hantek CH%1 Trigger manual #%2").arg(m_hanChannel).arg(g.manualTrigSeq));
    QTimer::singleShot(350, this, [this]() {
        if (m_hanTrigFlash) {
            m_hanTrigFlash = false;
            refreshHantekScreen();
            ++m_tick;
            emit stateChanged();
        }
    });
}

void LabBridge::toggleHanCounter() {
    if (!m_state.genPower) return;
    m_state.genCounterOn = !m_state.genCounterOn;
    recompute(m_state.genCounterOn ? "Hantek Counter 80 MHz ON" : "Hantek Counter OFF");
}

void LabBridge::copyHanChannel() {
    if (!m_state.genPower) return;
    if (m_hanChannel == 1) {
        const bool wasOn = m_state.gen2.on;
        m_state.gen2 = m_state.gen;
        m_state.gen2.on = wasOn;
        recompute("Hantek: configuración CH1 copiada a CH2 (CH1=CH2)");
    } else {
        const bool wasOn = m_state.gen.on;
        m_state.gen = m_state.gen2;
        m_state.gen.on = wasOn;
        recompute("Hantek: configuración CH2 copiada a CH1 (CH2=CH1)");
    }
}

void LabBridge::setHanSyncOut(bool on) {
    if (!m_state.genPower) return;
    generator().syncOut = on;
    recompute(QString("Hantek CH%1 Sync Out -> %2").arg(m_hanChannel).arg(on ? "ON" : "OFF"));
}

void LabBridge::setHanRampSymmetry(double sym) {
    if (!m_state.genPower || !std::isfinite(sym)) return;
    generator().rampSymmetry = std::clamp(sym, 0.0, 1.0);
    recompute(QString("Hantek CH%1 Ramp Symmetry -> %2%").arg(m_hanChannel).arg(generator().rampSymmetry * 100.0, 0, 'f', 1));
}

void LabBridge::setHanPulseEdges(double leadS, double trailS) {
    if (!m_state.genPower || !std::isfinite(leadS) || !std::isfinite(trailS)) return;
    auto& g = generator();
    g.leadEdgeS = std::clamp(leadS, 5e-9, 0.1);
    g.trailEdgeS = std::clamp(trailS, 5e-9, 0.1);
    recompute(QString("Hantek CH%1 Pulse Edges -> %2/%3 ns").arg(m_hanChannel)
              .arg(g.leadEdgeS * 1e9, 0, 'f', 1).arg(g.trailEdgeS * 1e9, 0, 'f', 1));
}

void LabBridge::setHanArbPreset(const QString& preset) {
    if (!m_state.genPower || preset.trimmed().isEmpty()) return;
    generator().arbPreset = preset.trimmed().toLower().toStdString();
    recompute(QString("Hantek CH%1 Arb Preset -> %2").arg(m_hanChannel).arg(preset.trimmed()));
}

void LabBridge::setHanHarmonic(int order, const QString& type, double ampRatio, double phaseDeg) {
    if (!m_state.genPower) return;
    auto& g = generator();
    g.harmonicOrder = std::clamp(order, 2, 16);
    const QString t = type.trimmed().toUpper();
    if (t == "EVEN" || t == "ODD" || t == "ALL") g.harmonicType = t.toStdString();
    if (std::isfinite(ampRatio)) g.harmonicAmpRatio = std::clamp(ampRatio, 0.0, 1.0);
    if (std::isfinite(phaseDeg)) g.harmonicPhaseDeg = std::fmod(std::fmod(phaseDeg, 360.0) + 360.0, 360.0);
    recompute(QString("Hantek CH%1 Harmonic N=%2 (%3)").arg(m_hanChannel).arg(g.harmonicOrder).arg(QString::fromStdString(g.harmonicType)));
}

void LabBridge::storeHanSlot(int slot) {
    const int idx = std::clamp(slot, 1, 10) - 1;
    m_hanStoreSlot = idx + 1;
    m_hanSavedCh1[static_cast<std::size_t>(idx)] = m_state.gen;
    m_hanSavedCh2[static_cast<std::size_t>(idx)] = m_state.gen2;
    m_hanSavedValid[static_cast<std::size_t>(idx)] = true;
    m_notice = QString("Hantek: setup guardado en slot S%1").arg(m_hanStoreSlot);
    refreshHantekScreen();
    ++m_tick;
    emit stateChanged();
}

void LabBridge::recallHanSlot(int slot) {
    const int idx = std::clamp(slot, 1, 10) - 1;
    m_hanStoreSlot = idx + 1;
    if (!m_hanSavedValid[static_cast<std::size_t>(idx)]) {
        m_notice = QString("Hantek: slot S%1 vacío (use Store primero)").arg(m_hanStoreSlot);
        refreshHantekScreen();
        emit stateChanged();
        return;
    }
    m_state.gen = m_hanSavedCh1[static_cast<std::size_t>(idx)];
    m_state.gen2 = m_hanSavedCh2[static_cast<std::size_t>(idx)];
    recompute(QString("Hantek: setup recuperado desde slot S%1").arg(m_hanStoreSlot));
}

QVariantMap LabBridge::firmwareVmTouch(const QString& profileId, int x, int y) {
    const QString pid = profileId.trimmed().toLower();
    const int cx = std::clamp(x, 0, 479);
    const int cy = std::clamp(y, 0, 319);
    bool ok = false;
    QString via;
    if (pid == QLatin1String("nanovna_h4")) {
        if (m_vnaFirmware && m_vnaFirmware->isConnected()) {
            ok = m_vnaFirmware->sendTouch(cx, cy, QStringLiteral("tap"));
            via = QStringLiteral("vna_touch_rpc");
            m_notice = QStringLiteral("NanoVNA-H4 táctil (%1, %2)").arg(cx).arg(cy);
        } else {
            m_notice = QStringLiteral("NanoVNA-H4: inicie el firmware real para usar la pantalla táctil");
        }
        emit stateChanged();
    } else if (pid == QLatin1String("tinysa_ultra")) {
        if (m_fwBus && m_fwBus->sendTouch(QStringLiteral("tinysa_ultra"), cx, cy, QStringLiteral("tap"))) {
            ok = true;
            via = QStringLiteral("sa_touch_rpc");
            m_notice = QStringLiteral("tinySA Ultra táctil (%1, %2)").arg(cx).arg(cy);
        } else {
            m_notice = QStringLiteral("tinySA Ultra: inicie el firmware real para usar la pantalla táctil");
        }
        emit stateChanged();
    }
    return {{"ok", ok}, {"profile", pid}, {"x", cx}, {"y", cy}, {"via", via}};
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

bool LabBridge::setDmm2Installed(bool on) {
    auto& aux=m_state.dmm2;
    if (on==aux.installed) return false;
    if (!on && (!aux.probeR.empty() || !aux.probeB.empty())) {
        m_notice=QStringLiteral("Multímetro 2: retire ambas puntas antes de retirar el equipo");
        emit stateChanged();
        return false;
    }
    if (on && (std::any_of(m_state.comps.cbegin(),m_state.comps.cend(),
        [](const auto& part) { return lab::dmm2ElementIdReserved(part.id); }) ||
        std::any_of(m_state.wires.cbegin(),m_state.wires.cend(),
        [](const auto& wire) { return lab::dmm2ElementIdReserved(wire.id); }))) {
        m_notice=QStringLiteral("Multímetro 2: una pieza o cable usa un identificador reservado");
        emit stateChanged();
        return false;
    }
    pushUndoSnapshot();
    aux.installed=on;
    recompute(on ? QStringLiteral("Multímetro 2 instalado · mida corriente CC en serie")
                 : QStringLiteral("Multímetro 2 retirado"));
    return true;
}

bool LabBridge::detachDmm2Probes() {
    auto& aux=m_state.dmm2;
    if (!aux.installed || (aux.probeR.empty() && aux.probeB.empty())) return false;
    pushUndoSnapshot();
    aux.probeR.clear();
    aux.probeB.clear();
    // Do not leave the repair operation armed to attach a new lead.
    if (dmm2ToolSelected()) m_activeTool=QStringLiteral("inspect");
    recompute(QStringLiteral("Multímetro 2: ambas puntas retiradas"));
    return true;
}

bool LabBridge::replaceDmm2FuseNow() {
    if (canReplaceDmm2Fuse() && lab::replaceDmm2Fuse(m_state)) {
        if (dmm2ToolSelected()) m_activeTool=QStringLiteral("inspect");
        recompute(QStringLiteral("Multímetro 2: fusible repuesto"));
        return true;
    }
    m_notice=QStringLiteral("Multímetro 2: retire ambas puntas para reponer el fusible abierto");
    emit stateChanged();
    return false;
}

void LabBridge::toggleDmmFlag(const QString& flag) {
    if (m_compare.active()) {
        refreshDmmPanel("GDM: cierre COMP antes de REL o HOLD");
        return;
    }
    if (m_math.open()) {
        refreshDmmPanel("GDM: salga de MATH con SHIFT + MX/MN antes de REL o HOLD");
        return;
    }
    if (m_reference.editing() || (flag=="hold" && m_state.dmm.rel)) {
        refreshDmmPanel("GDM: salga de REL antes de cambiar la función");
        return;
    }
    if (m_state.dmm.minMaxActive && (flag=="hold" || flag=="rel")) {
        refreshDmmPanel("GDM: termine MX/MN antes de usar REL o HOLD");
        return;
    }
    if (flag == "hold") {
        auto& d=m_state.dmm;
        if (!lab::gdmCanHold(d) || m_dmmSecond || m_level.active()) {
            refreshDmmPanel("GDM: HOLD requiere V, A, Ω o Hz/P, sin niveles ni lectura dual");
            return;
        }
        // Latch what was on the display at the key press. Re-solving the
        // bench here would silently acquire a different sample.
        if (!d.hold) {
            d.hold=true;
            m_dmmHeld=lab::gdmRetainSample(m_holdValue,false,d,m_output.dmmMain,m_output.dmmConnected);
        }
        refreshDmmPanel(QString("GDM HOLD %1% · mantenga dos segundos para salir").arg(d.holdPct));
        return;
    }
    else if (flag == "rel") {
        auto& d=m_state.dmm;
        if (d.rel) m_reference.reset(d);
        else if (m_dmmSecond || m_level.active() || !m_reference.capture(d,m_output.dmmMain,m_output.dmmConnected)) {
            refreshDmmPanel("GDM: REL requiere una lectura válida sin HOLD, MX/MN, niveles ni dual");
            return;
        }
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
    if ((m_compare.active() || m_reference.editing()) && control.startsWith("GDM_BTN_")) return;
    if (control=="GDM_BTN_2ND" && m_state.dmm.rel) {
        m_reference.show(false);
        refreshDmmPanel("GDM: diferencia de lectura");
        return;
    }
    if (control == "GPE_BTN_SETVIEW" && m_psuPower && !psuSettingUp()) {
        m_psuView = false;
        m_psuLock = !m_psuLock;
        if (!m_psuLock) m_state.psu.on = false;
        recompute(m_psuLock ? "GPE: V bloqueado" : "GPE: desbloqueado, salida OFF");
    } else if (control == "GDM_BTN_MXMN" && m_state.dmm.minMaxActive) {
        m_peak.reset(m_state.dmm);
        refreshDmmPanel("GDM: registro MAX/MIN desactivado");
    } else if (control == "GDM_BTN_2ND") {
        if (m_state.dmm.hold) return;
        if (m_state.dmm.minMaxActive) {
            m_peak.show(false);
            refreshDmmPanel("GDM: lectura actual");
            return;
        }
        if (m_level.active()) {
            m_level.showReference(false);
            refreshDmmPanel("GDM: lectura de nivel");
            return;
        }
        m_dmmSecond = false; m_state.dmm.secondary.clear(); recompute("GDM: solo lectura principal");
    } else if (control == "GDM_BTN_HOLD" && m_state.dmm.hold) {
        m_state.dmm.hold=false;
        m_dmmHeld=false;
        refreshDmmPanel("GDM: lectura continua");
    }
}

// In order of the six physical keys. A blank label has no action.
QStringList LabBridge::hanSoftkeys() const {
    if (m_hanMenu=="wave") return {"Return","Sine","Square","Triangle","Ramp","More 1/2"};
    if (m_hanMenu=="wave2") return {"Return","Pulse","Noise","Arb","Harmonic","DC"};
    if (m_hanMenu=="utility") return {"Return","CH1 Set","CH2 Set","Units","Counter","More 1/2"};
    if (m_hanMenu=="utility2") return {"Return","Store/Rec",m_state.genClockExt?"Clock\nEXT":"Clock\nINT",
                                       m_state.genStartupLast?"Start\nLast":"Start\nDef",
                                       QString("Light\n%1/5").arg(m_state.genBrightness),"Sys Info"};
    if (m_hanMenu=="load") return {"Return",genLoad50()?"Imped\n50 Ω":"Imped\nHighZ",
                                   generator().syncOut?"Sync\nON":"Sync\nOFF","CH1=CH2","",""};
    if (m_hanMenu=="units") return {"Return",m_hanPeriod?"Period\n→ Freq":"Freq\n→ Period","","","",""};
    if (m_hanMenu=="counter") return {"Return",m_state.genCounterOn?"Counter\nON":"Counter\nOFF",
                                      m_state.genCounterAcCoupling?"Coupl\nAC":"Coupl\nDC",
                                      m_state.genCounterHfReject?"HF Rej\nON":"HF Rej\nOFF","",""};
    if (m_hanMenu=="store") return {"Return","Slot -","Slot +","Store","Recall",""};
    if (m_hanMenu=="sysinfo") return {"Return","","","","",""};
    if (m_hanMenu=="mod") {
        const auto& g = generator();
        return {"Return", QString("Type\n%1").arg(QString::fromStdString(g.modMode).toUpper()),
                QString("Src\n%1").arg(QString::fromStdString(g.trigSource)),
                QString("Shape\n%1").arg(QString::fromStdString(g.modShape)),
                "ModFreq", "Depth/Dev"};
    }
    if (m_hanMenu=="sweep") {
        const auto& g = generator();
        return {"Return", g.sweepOn ? "Sweep\nON" : "Sweep\nOFF",
                g.sweepLog ? "Type\nLog" : "Type\nLin", "Start\nFreq", "Stop\nFreq", "Sweep\nTime"};
    }
    if (m_hanMenu=="burst") {
        const auto& g = generator();
        return {"Return", g.burstOn ? "Burst\nON" : "Burst\nOFF",
                QString("Mode\n%1").arg(QString::fromStdString(g.burstMode)),
                "Cycles", "Period", QString("Trig\n%1").arg(QString::fromStdString(g.trigSource))};
    }
    if (!m_hanEntry.isEmpty()) {
        if (m_hanParam=="freq" && m_hanPeriod) return {"Cancel","s","ms","µs","ns","Delete"};
        if (m_hanParam=="freq") return {"Cancel","Hz","kHz","MHz","mHz","Delete"};
        if (m_hanParam=="offset") return {"Cancel","V","mV","","","Delete"};
        if (m_hanParam=="edge") return {"Cancel","ns","µs","","","Delete"};
        if (m_hanParam=="harmorder") return {"Cancel","Order","","","","Delete"};
        if (m_hanParam=="vpp") return {"Cancel","Vpp","mVpp",genWave()=="sine"?"Vrms":"",
                                       lab::hdg3000b::allowDbm(generator())?"dBm":"","Delete"};
        return {"Cancel",(m_hanParam=="duty" || m_hanParam=="symmetry")?"%":"deg","","","", "Delete"};
    }
    const QString w = genWave();
    const QString fLbl = m_hanPeriod ? "Period" : "Frequency";
    if (w == "square")   return {"Return", fLbl, "Amplitude", "Offset", "Phase", "Duty"};
    if (w == "ramp")     return {"Return", fLbl, "Amplitude", "Offset", "Phase", "Symmetry"};
    if (w == "pulse")    return {"Return", fLbl, "Amplitude", "Offset", "Duty", "Edge"};
    if (w == "arb")      return {"Return", fLbl, "Amplitude", "Offset", "Phase", "Arb Type"};
    if (w == "harmonic") return {"Return", fLbl, "Amplitude", "Offset", "Order", "HarmType"};
    if (w == "dc")       return {"Return", "", "", "Offset", "", ""};
    if (w == "noise")    return {"Return", "", "Amplitude", "Offset", "", ""};
    return {"Return", fLbl, "Amplitude", "Offset", "Phase", ""};
}

void LabBridge::selectHanChannel(int channel) {
    if (!m_state.genPower) return;
    m_hanChannel = channel == 2 ? 2 : 1;
    m_hanHelp.clear(); m_hanParam = "freq";
    m_hanMenu.clear(); m_hanEntry.clear(); m_hanDigit = m_hanPeriod ? -4 : 0;
    // Selecting an editor does not inject an electrical transition.
    m_notice = QString("Hantek: editar CH%1").arg(m_hanChannel);
    refreshHantekScreen();
    ++m_tick;
    emit stateChanged();
}

void LabBridge::setGeneratorLoad(bool load50) {
    auto& g = generator();
    if (!m_state.genPower || g.load50 == load50) return;
    // HDG3000B manual pp.72-73: display convention, NOT another source.
    const double ratio = load50 ? .5 : 2.;
    g.vpp *= ratio;
    g.offset *= ratio;
    g.load50 = load50;
    recompute(QStringLiteral("Hantek CH%1 · referencia %2 · salida y resistencias sin cambios")
        .arg(m_hanChannel).arg(load50 ? QStringLiteral("50 Ω") : QStringLiteral("HighZ")));
}

void LabBridge::setGenWave(const QString& wave) {
    if (!m_state.genPower) return;
    auto candidate = generator();
    candidate.wave = wave.toStdString();
    if (lab::hdg3000b::outside(candidate)) {
        m_notice = QStringLiteral("Hantek: ajuste amplitud y offset antes de cambiar de forma.");
        emit stateChanged();
        return;
    }
    if (genWave() != wave && (wave == "triangle" || genWave() == "triangle"))
        generator().duty = .5; // Do not carry Square's duty into a triangular preset.
    generator().wave = wave.toStdString();
    m_hanEntry.clear(); m_hanMenu.clear(); m_hanHelp.clear();
    m_hanParam = "freq"; m_hanDigit = m_hanPeriod ? -4 : 0;
    recompute(QString("Hantek HDG3000B -> %1").arg(wave));
}

bool LabBridge::setGenParams(bool on, double freq, double vpp, double offset, bool load50) {
    if (!m_state.genPower) return false;
    if (load50 != generator().load50) { setGeneratorLoad(load50); return true; }
    return setGenFullParams(on,genWave(),freq,vpp,offset,genPhase(),genDuty(),load50);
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
    const bool outChanged = on != ps.on;
    if (changed) {
        ps.mode = mode;
        if (mode != 0) m_leftIn = mode == 2;
        on = false; // manual p.25: tracking transitions disable output
        m_psuLock = false;
        m_psuView = false;
    } else {
        if (!m_psuLock) ps.voltage = std::clamp(ch1V,0.,32.);
        ps.ilimit = lab::PsuState::limitA(ch1I);
        if (mode == 0 && !m_psuLock) ps.ch2Voltage = std::clamp(ch2V,0.,32.);
        if (mode != 2) ps.ch2Ilimit = lab::PsuState::limitA(ch2I);
        if (outChanged) m_psuView = false;
    }
    ps.on = on;
    const char* mname = m_state.psu.mode == 1 ? "Series" : (m_state.psu.mode == 2 ? "Parallel" : "Independent");
    recompute(QString("GPE-2323 %1 | CH1=%2V CH2=%3V | %4").arg(on ? "ON" : "OFF")
              .arg(m_state.psu.voltage, 0, 'f', 2).arg(psuCh2Voltage(), 0, 'f', 2).arg(mname));
}

bool LabBridge::addComponent(const QString& kind, const QString& a, const QString& b, double nominal) {
    if (a.isEmpty() || b.isEmpty() || a == b) {
        m_notice = "Componente inválido: terminales vacíos o idénticos";
        emit stateChanged();
        return false;
    }
    const auto id=nextId(m_state.comps,kind.toStdString());
    if (dmm2Installed() && lab::dmm2ElementIdReserved(id)) {
        m_notice=QStringLiteral("Este identificador se reserva para el multímetro 2");
        emit stateChanged();
        return false;
    }
    pushUndoSnapshot();
    lab::BenchComp c;
    c.id = id;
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
            const auto targetA = newA.toStdString();
            const auto targetB = newB.toStdString();
            if (c.a == targetA && c.b == targetB) {
                // The move tool has cleared its pending selection. Refresh
                // highlights only: no fake history entry and no lost redo.
                m_notice = QStringLiteral("Componente sin cambios: ") + id;
                rebuildDynamicMeshes();
                emit stateChanged();
                return true;
            }
            if (m_suppressUndo) return false;
            pushUndoSnapshot();
            c.a = targetA;
            c.b = targetB;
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

QString LabBridge::encodeKelvinContacts(std::string& json) const {
    QJsonArray rows;
    const auto save=[&](const QString& slot,const DmmTouch& touch,const std::string& ep,
                        std::string_view scopeMode={}) -> QString {
        if (!touch.kelvin()) return {};
        const auto err=[&] { return QStringLiteral("Contacto Kelvin no verificable: %1.").arg(slot); };
        const auto part=std::find_if(m_state.comps.begin(),m_state.comps.end(),
                                     [&](const auto& c){return c.id==touch.part;});
        if (part==m_state.comps.end() || std::count_if(m_state.comps.begin(),m_state.comps.end(),
            [&](const auto& c){return c.id==touch.part;})!=1 ||
            touch.kind!=part->kind || touch.subtype!=part->subtype ||
            touch.a!=part->a || touch.b!=part->b || touch.c!=part->c || touch.d!=part->d ||
            ep.empty() || ep!=touch.endpoint() || (!scopeMode.empty() && !passiveKelvinPose(scopeMode))) return err();
        const auto surface=kelvinSurface(*part,touch.leg);
        if (!surface) return err();
        const auto delta=touch.point-surface->base;
        const auto h=QVector3D::dotProduct(delta,surface->up);
        const auto radial=delta-h*surface->up;
        const double mm=1000.*h;
        constexpr double errorMm=.002;
        if (!std::isfinite(mm) || mm<kelvinTouchBottomMm-errorMm || mm>kelvinTouchTopMm+errorMm ||
            !std::isfinite(radial.length()) || std::abs(radial.length()-kelvinShankRadius)>.000004f ||
            !(QVector3D::dotProduct(radial.normalized(),touch.normal)>.999f)) return err();
        const auto phi=std::atan2(double(QVector3D::dotProduct(radial,surface->around)),
                                 double(QVector3D::dotProduct(radial,surface->across)));
        const QJsonArray anchors{QString::fromStdString(touch.a),QString::fromStdString(touch.b),
                                 QString::fromStdString(touch.c),QString::fromStdString(touch.d)};
        rows.append(QJsonObject{{"slot",slot},{"part",QString::fromStdString(touch.part)},{"kind","SHUNT"},
            {"subtype",QString::fromStdString(touch.subtype)},{"leg",touch.leg==DmmTouch::Leg::C ? "C" : "D"},
            {"anchors",anchors},{"surface","kelvin-shank-v1"},
            {"heightMm",std::clamp(mm,double(kelvinTouchBottomMm),double(kelvinTouchTopMm))},
            {"angleRad",phi>=kelvinPi ? -kelvinPi : phi}});
        return {};
    };
    if (const auto error=save("gdm:red",m_redTouch,m_state.dmm.probeR); !error.isEmpty()) return error;
    if (const auto error=save("gdm:com",m_blackTouch,m_state.dmm.probeB); !error.isEmpty()) return error;
    if (const auto error=save("gds:1:tip",m_scopeContacts[0].tip,m_state.scope.tip1,m_state.scope.probe1);
        !error.isEmpty()) return error;
    if (const auto error=save("gds:2:tip",m_scopeContacts[1].tip,m_state.scope.tip2,m_state.scope.probe2);
        !error.isEmpty()) return error;
    if (rows.isEmpty()) return {};
    if (!json.starts_with("{")) return QStringLiteral("Formato de mesa inesperado.");
    const QJsonObject bundle{{"version",1},{"contacts",rows}};
    json.insert(1,"\n  \"probeContacts3d\": "+QJsonDocument(bundle).toJson(QJsonDocument::Compact).toStdString()+",");
    return {};
}

QString LabBridge::decodeKelvinContacts(const QByteArray& bytes,lab::LabBenchState& bench,
                                        KelvinContacts& contacts,QStringList& detached) const {
    const auto doc=QJsonDocument::fromJson(bytes);
    const auto invalid=QStringLiteral("Contacto Kelvin 3D inválido o incompatible.");
    if (!doc.isObject() && bytes.contains("\"probeContacts3d\"")) return invalid;
    const auto value=doc.object().value("probeContacts3d");
    if (!value.isUndefined()) {
        const auto bundle=value.toObject();
        const auto rows=bundle.value("contacts").toArray();
        if (bundle.size()!=2 || bundle.value("version").toDouble(-1)!=1. || rows.isEmpty() || rows.size()>4)
            return invalid;
        for (const auto& entry:rows) {
            const auto row=entry.toObject();
            const auto slot=row.value("slot").toString();
            if (row.size()!=9 || row.value("surface").toString()!="kelvin-shank-v1" ||
                row.value("kind").toString()!="SHUNT" || !row.value("subtype").isString()) return invalid;
            DmmTouch* touch=nullptr;
            const std::string* endpoint=nullptr;
            if (slot=="gdm:red") { touch=&contacts.red; endpoint=&bench.dmm.probeR; }
            else if (slot=="gdm:com") { touch=&contacts.black; endpoint=&bench.dmm.probeB; }
            else if (slot=="gds:1:tip" && passiveKelvinPose(bench.scope.probe1)) {
                touch=&contacts.scopeTips[0]; endpoint=&bench.scope.tip1;
            } else if (slot=="gds:2:tip" && passiveKelvinPose(bench.scope.probe2)) {
                touch=&contacts.scopeTips[1]; endpoint=&bench.scope.tip2;
            }
            if (!touch || !touch->part.empty() || endpoint->empty()) return invalid;
            const auto id=row.value("part").toString().toStdString();
            const auto part=std::find_if(bench.comps.begin(),bench.comps.end(),[&](const auto& c){return c.id==id;});
            if (id.empty() || part==bench.comps.end() || part->kind!="SHUNT" ||
                std::count_if(bench.comps.begin(),bench.comps.end(),[&](const auto& c){return c.id==id;})!=1 ||
                part->subtype!=row.value("subtype").toString().toStdString()) return invalid;
            const QJsonArray anchors{QString::fromStdString(part->a),QString::fromStdString(part->b),
                                     QString::fromStdString(part->c),QString::fromStdString(part->d)};
            if (row.value("anchors").toArray()!=anchors) return invalid;
            const auto pin=row.value("leg").toString();
            const bool c=pin=="C";
            if ((!c && pin!="D") || *endpoint!=(c ? part->c : part->d)) return invalid;
            const auto leg=c ? DmmTouch::Leg::C : DmmTouch::Leg::D;
            const auto mm=row.value("heightMm").toDouble(-1.);
            const auto phi=row.value("angleRad").toDouble(kelvinPi);
            const auto surface=kelvinSurface(*part,leg);
            if (!surface || !std::isfinite(mm) || mm<kelvinTouchBottomMm || mm>kelvinTouchTopMm ||
                !std::isfinite(phi) || phi< -kelvinPi || phi>=kelvinPi) return invalid;
            const auto normal=surface->across*float(std::cos(phi))+surface->around*float(std::sin(phi));
            const auto point=surface->base+surface->up*float(mm*.001)+normal*kelvinShankRadius;
            *touch={id,part->a,part->b,leg,point,normal,part->kind,part->subtype,part->c,part->d};
        }
    }
    // Without the extension, a logical endpoint on a hole occupied by a
    // sense leg cannot tell us how or even whether the instrument touched it.
    // Keep ordinary free holes (including another hole on that copper strip).
    const auto openAmbiguous=[&](std::string& endpoint,const DmmTouch& touch,const QString& label) {
        if (endpoint.empty() || touch.kelvin()) return;
        if (std::any_of(bench.comps.begin(),bench.comps.end(),[&](const auto& p) {
            return p.kind=="SHUNT" && (p.c==endpoint || p.d==endpoint);
        })) {
            endpoint.clear();
            detached.append(label);
        }
    };
    openAmbiguous(bench.dmm.probeR,contacts.red,"GDM +");
    openAmbiguous(bench.dmm.probeB,contacts.black,"GDM COM");
    openAmbiguous(bench.scope.tip1,contacts.scopeTips[0],"Punta CH1");
    openAmbiguous(bench.scope.tip2,contacts.scopeTips[1],"Punta CH2");
    openAmbiguous(bench.scope.gnd1,{},"Pinza CH1");
    openAmbiguous(bench.scope.gnd2,{},"Pinza CH2");
    return {};
}

bool LabBridge::saveJson(const QString& fileUrl) {
    const QString path = fileUrl.startsWith("file:") ? QUrl(fileUrl).toLocalFile() : fileUrl;
    const auto fail = [&](const QString& reason) {
        m_notice = QStringLiteral("No se pudo guardar %1: %2").arg(path, reason);
        emit stateChanged();
        return false;
    };
    // Write beside the project, never truncate it in place. Even a successful
    // write may fail on flush (full disk) or on replacement (locked project).
    if (!collectProjectDrawing()) return fail(QStringLiteral("Termine de editar el valor del dibujo 2D."));
    std::string txt = lab::benchStateToJson(m_state);
    if (const auto issue=encodeProjectDrawing(txt); !issue.isEmpty()) return fail(issue);
    if (const auto issue=encodeKelvinContacts(txt); !issue.isEmpty()) return fail(issue);
    QSaveFile f(path);
    f.setDirectWriteFallback(false);
    if (!f.open(QIODevice::WriteOnly)) return fail(f.errorString());
    const auto bytes = static_cast<qint64>(txt.size());
    if (f.write(txt.data(), bytes) != bytes || !f.flush()) {
        const auto reason = f.errorString();
        f.cancelWriting();
        return fail(reason);
    }
    if (!f.commit()) return fail(f.errorString());
    // Read-only save must never invalidate an active schematic preview ticket or trigger MNA.
    m_notice = "Guardado: " + path;
    emit stateChanged();
    return true;
}

bool LabBridge::loadJson(const QString& fileUrl) {
    QString path = fileUrl.startsWith("file:") ? QUrl(fileUrl).toLocalFile() : fileUrl;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return false;
    QByteArray raw = f.readAll();
    if (f.error()!=QFileDevice::NoError) return false;
    auto next = lab::parseBenchStateJson(raw.toStdString());
    if (!next) {
        m_notice = "Error JSON: " + QString::fromStdString(next.error());
        emit stateChanged();
        return false;
    }
    Drawing drawing;
    QVariantMap footprints;
    KelvinContacts contacts;
    QStringList detached;
    auto issue=decodeProjectDrawing(raw,*next,drawing,footprints);
    if (issue.isEmpty()) issue=decodeKelvinContacts(raw,*next,contacts,detached);
    if (!issue.isEmpty() || !collectProjectDrawing()) {
        m_notice=issue.isEmpty() ? QStringLiteral("Termine de editar el valor del dibujo 2D.") : issue;
        emit stateChanged();
        return false;
    }
    m_liftId.clear();
    pushUndoSnapshot(true);
    next->dmm.fuseOpen = next->dmm.fuseOpen || m_state.dmm.fuseOpen;
    next->dmm2.fuseOpen = next->dmm2.fuseOpen || dmm2FuseOpen();
    m_state = std::move(*next);
    resetPanelState();
    m_redTouch=std::move(contacts.red);
    m_blackTouch=std::move(contacts.black);
    for (int ch:{0,1}) m_scopeContacts[ch].tip=std::move(contacts.scopeTips[ch]);
    m_instanceFootprints=std::move(footprints);
    const bool replace=!drawing.json.isEmpty();
    if (replace) m_projectDrawing=std::move(drawing);
    else m_projectDrawing.detached=!m_projectDrawing.json.isEmpty();
    m_hasFrozenScope = false;
    auto message="Cargado: " + path;
    if (!detached.isEmpty())
        message+=QStringLiteral(" · Sin pose Kelvin confirmada: %1. Recoloque las sondas.").arg(detached.join(", "));
    recompute(message);
    emit projectDrawingRestored(m_projectDrawing.json,m_projectDrawing.detached,replace);
    emit schematicChanged();
    return true;
}

QImage LabScreenProvider::requestImage(const QString& id, QSize* size, const QSize& requestedSize) {
    Q_UNUSED(requestedSize);
    if (!m_bridge) return {};
    const QString key = id.section('?', 0, 0);
    QImage img;
    if (key == "scope") img = m_bridge->currentScopeImage();
    else if (key == "vna") img = m_bridge->currentVnaImage();
    else if (key == "sa") img = m_bridge->currentSaImage();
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

// HDG3000B §§4.4.1/5.2.9: the backlight latches; the cap does not.
// OUT1 lives in an individual GLB. OUT2 is a single mesh in the chassis,
// whose hk_btn_w is shared with other unlit keys. Replace only its slot;
// mutating hk_btn_w itself would inadvertently light P and ? as well.
QObject* LabBridge::bindHanLamp(QObject* loader,int channel,QObject* lamp) {
    if (!loader || !lamp || (channel!=1 && channel!=2) ||
        lamp->metaObject()->indexOfProperty("emissiveFactor")<0) return nullptr;
    QObject* body=nullptr;
    const auto nodes=loader->findChildren<QObject*>();
    for (auto* node : nodes) {
        if (!node || node->metaObject()->indexOfProperty("pickable")<0 ||
            node->metaObject()->indexOfProperty("materials")<0) continue;
        if (channel==1) {
            // The existing per-control picker gives this model its ID.
            if (node->objectName()!="HAN_BTN_OUT1") continue;
        } else {
            // Refuse a renamed/repositioned or ambiguous future mesh.
            // Qt may omit glTF node names; the two identification paths
            // share the measured local datum (metres), not screen pixels.
            const QString label=node->objectName();
            if (!label.isEmpty() && label!="HK_OUT2_btn") continue;
            const auto p=node->property("position").value<QVector3D>();
            if ((p-QVector3D(.128f,.031f,.1195f)).length()>.000015f) continue;
        }
        if (body) return nullptr;
        body=node;
    }
    if (!body) return nullptr;
    const QQmlListReference materials(body,"materials");
    if (!materials.canAt() || !materials.canCount() || materials.count()!=1) return nullptr;
    auto* previous=materials.at(0);
    if (!previous || !materials.listElementType()) return nullptr;
    if (previous==lamp) return body;
    if (!lamp->metaObject()->inherits(materials.listElementType())) return nullptr;
    if (materials.canReplace()) {
        if (!materials.replace(0,lamp)) return nullptr;
    } else {
        if (!materials.canAppend() || !materials.canClear() || !materials.clear()) return nullptr;
        if (!materials.append(lamp)) {
            materials.append(previous);
            return nullptr;
        }
    }
    return materials.count()==1 && materials.at(0)==lamp ? body : nullptr;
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

void LabBridge::pushUndoSnapshot(bool includeDrawing) {
    if (m_suppressUndo) return;
    m_undoStack.push_back({m_state,m_instanceFootprints,
        includeDrawing ? std::optional{m_projectDrawing} : std::nullopt,
        m_redTouch,m_blackTouch,m_scopeContacts});
    if (m_undoStack.size() > 64) {
        m_undoStack.erase(m_undoStack.begin());
    }
    m_redoStack.clear();
}

bool LabBridge::applyHistory(std::vector<UndoEntry>& from, std::vector<UndoEntry>& to, const QString& label) {
    if (from.empty()) return false;
    // Undoing a contact must never replace a newer local drawing. Undoing a
    // project load restores both documents, with their own footprint choices.
    const bool project=from.back().drawing.has_value();
    if (project && !collectProjectDrawing()) {
        m_notice=QStringLiteral("Termine de editar el valor del dibujo 2D.");
        emit stateChanged();
        return false;
    }
    to.push_back({m_state,m_instanceFootprints,project ? std::optional{m_projectDrawing} : std::nullopt,
                  m_redTouch,m_blackTouch,m_scopeContacts});
    // The meter belongs to the session: board history cannot replace its
    // fuse or undo a valid replacement. A new overload can still trip it.
    from.back().bench.dmm.fuseOpen = fuseOpen();
    from.back().bench.dmm2.fuseOpen = dmm2FuseOpen();
    m_state = std::move(from.back().bench);
    m_liftId.clear(); // History must not keep placement gestures from the previous state.
    m_movingCompId.clear();
    m_pendingHoleA.clear();
    m_bendWireId.clear();
    m_tracedHole.clear();
    const bool footprintsChanged=m_instanceFootprints!=from.back().footprints;
    m_instanceFootprints=std::move(from.back().footprints);
    if (project) m_projectDrawing=std::move(*from.back().drawing);
    m_redTouch = std::move(from.back().redTouch);
    m_blackTouch = std::move(from.back().blackTouch);
    m_scopeContacts = std::move(from.back().scopeContacts);
    from.pop_back();
    m_suppressUndo = true;
    recompute(label);
    m_suppressUndo = false;
    if (project) emit projectDrawingRestored(m_projectDrawing.json,m_projectDrawing.detached,true);
    if (footprintsChanged) emit schematicChanged();
    return true;
}

bool LabBridge::undo() {
    return applyHistory(m_undoStack,m_redoStack,QStringLiteral("Deshacer aplicado"));
}

bool LabBridge::redo() {
    return applyHistory(m_redoStack,m_undoStack,QStringLiteral("Rehacer aplicado"));
}

void LabBridge::clearBreadboard() {
    setPreset(12);
}

void LabBridge::clearBreadboardKeepLab() {
    pushUndoSnapshot();
    const std::string keepLabId = m_state.tecLabId;
    const std::string prevSolver = m_state.solverBackend;
    const bool fuse = m_state.dmm.fuseOpen;
    const bool auxFuse=dmm2FuseOpen(), auxInstalled=dmm2Installed();
    m_state = lab::makePresetBench(12);
    m_state.tecLabId = keepLabId;
    m_state.dmm.fuseOpen = fuse;
    m_state.dmm2.fuseOpen=auxFuse;
    m_state.dmm2.installed=auxInstalled;
    if (!prevSolver.empty()) m_state.solverBackend = prevSolver;
    m_liftId.clear();
    m_pendingHoleA.clear();
    m_movingCompId.clear();
    m_selectedCompId.clear();
    resetPanelState();
    m_hasFrozenScope = false;
    recompute(keepLabId.empty()
        ? QStringLiteral("Protoboard vacía lista para montaje libre")
        : QStringLiteral("Protoboard vacía · arme %1 desde cero y evalúe su rúbrica").arg(QString::fromStdString(keepLabId)));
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
    if (std::isfinite(v) && v > 0.0 && m_customCompValue != v) { m_customCompValue = v; emit stateChanged(); }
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

void LabBridge::setScopeCursorY(const QString& source, double y1, double y2) {
    auto& sc=m_state.scope;
    const auto id=source.toStdString();
    if (!sc.cursorsOn || !lab::isCursorSource(id) ||
        !(std::abs(y1)<=4.) || !(std::abs(y2)<=4.)) return;
    sc.cursorSource=id;
    if (sc.cursorMode=="HORIZONTAL") sc.cursorMode="BOTH";
    sc.cy1Div=y1; sc.cy2Div=y2;
    refreshScopeCursors(QStringLiteral("GDS Cursor Y: %1").arg(source));
}

void LabBridge::refreshScopeCursors(const QString& message) {
    // Reading the graticule must not acquire a trace, consume SINGLE or advance a fault.
    const auto& sc=m_state.scope;
    lab::evaluateScopeCursors(sc,m_output);
    if (m_hasFrozenScope) lab::evaluateScopeCursors(sc,m_frozenScopeOut);
    if (!m_syncingFromScpi) m_gdsModel.settings().syncFromScopeState(sc);
    refreshScopePanel(message);
}

void LabBridge::setScopeMathMode(int mode) {
    m_state.scope.mathMode = std::max(0, std::min(4, mode));
    if (m_state.scope.mathMode) m_state.scope.fftOn=false;
    static const char* kMathNames[5] = {"OFF", "CH1-CH2", "CH1+CH2", "CH1*CH2", "CH1/CH2"};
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
    // The existing numeric API accepts arbitrary values between 50 and 10k.
    // It is separate from, and must never silently override, an active panel.
    m_level = {};
    m_level.selectOhms(m_state.dmm.dbmRefOhms);
    recompute(QString("GDM dBm Ref -> %1 Ohm").arg(m_state.dmm.dbmRefOhms, 0, 'f', 0));
}

void LabBridge::toggleDmmMinMax() {
    if (m_compare.active()) {
        refreshDmmPanel("GDM: cierre COMP antes de MX/MN");
        return;
    }
    auto& d = m_state.dmm;
    if (d.minMaxActive) m_peak.reset(d);
    else if (m_reference.editing() || m_level.active() || m_dmmSecond || !m_peak.press(d,m_output.dmmMain,m_output.dmmConnected)) {
        refreshDmmPanel("GDM: MIN/MAX requiere una lectura válida sin HOLD, REL, dual ni niveles");
        return;
    }
    refreshDmmPanel(d.minMaxActive ? "GDM MIN/MAX registro activo" : "GDM MIN/MAX desactivado");
}

bool LabBridge::setGenFullParams(bool on, const QString& wave, double freq, double vpp,
                                 double offset, double phaseDeg, double duty, bool load50) {
    if (!m_state.genPower) {
        m_notice = QStringLiteral("Hantek: equipo apagado");
        emit stateChanged();
        return false;
    }
    auto g = generator(); // Keep the operation atomic, including the load reference.
    if (!wave.isEmpty()) g.wave = wave.toStdString();
    g.load50 = load50;
    const double factor = load50 ? .5 : 1.;
    g.on = on;
    g.freq = std::clamp(freq,.1,hanMaxFreqHz());
    g.vpp = vpp;
    g.offset = offset;
    if (!std::isfinite(freq) || !std::isfinite(phaseDeg) || !std::isfinite(duty) ||
        lab::hdg3000b::outside(g)) {
        // A rejected transaction must not prevent switching off an invalid imported channel.
        if (!on && generator().on) {
            generator().on = false;
            recompute("Hantek: salida desactivada; valores fuera de rango no guardados");
        } else {
            m_notice = QStringLiteral("Hantek: revise amplitud y offset (límites conjuntos)");
            emit stateChanged();
        }
        return false;
    }
    if (lab::hdg3000b::envelope(g.wave,g.freq,vpp,offset,load50)==lab::hdg3000b::Limit::unspecified) {
        // Preserve the existing teaching limits for unsupported modes, not hardware guarantees.
        g.vpp = std::clamp(vpp,.01*factor,20.*factor);
        g.offset = std::clamp(offset,-10.*factor,10.*factor);
    }
    g.phaseDeg = std::fmod(std::fmod(phaseDeg,360.)+360.,360.);
    g.duty = std::clamp(duty,.01,.99);
    generator() = g;
    recompute(QString("Hantek HDG3000B serie -> %1 %2 Hz %3 Vpp").arg(QString::fromStdString(g.wave)).arg(g.freq).arg(g.vpp));
    return true;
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

void LabBridge::setScopeEndpoints(int channel, const QString& tip, const QString& gnd,
                                  bool writeTip, bool writeGround) {
    if (channel!=1 && channel!=2) return;
    auto& sc=m_state.scope;
    auto& touches=m_scopeContacts[channel-1];
    if (writeTip || !tip.isEmpty()) {
        touches.tip={};
        (channel==2 ? sc.tip2 : sc.tip1)=tip.toStdString();
    }
    if (writeGround || !gnd.isEmpty()) {
        touches.ground={};
        touches.farJaw={};
        (channel==2 ? sc.gnd2 : sc.gnd1)=gnd.toStdString();
    }
    recompute(QString("Terminales osciloscopio CH%1 actualizados").arg(channel));
}

void LabBridge::setDmmEndpoints(const QString& probeR, const QString& probeB) {
    if (!probeR.isEmpty()) { m_redTouch={}; m_state.dmm.probeR=probeR.toStdString(); }
    if (!probeB.isEmpty()) { m_blackTouch={}; m_state.dmm.probeB=probeB.toStdString(); }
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
                                double ratedPowerW, double ratingA, double param2, const QString& subtype, double ratingV) {
    if (a.isEmpty() || b.isEmpty() || a == b) return false;
    // -1 means omitted. Use the same range as the saved-state parser so
    // opening a project cannot silently change a newly assigned rating.
    if (ratingV != -1.0 &&
        (!std::isfinite(ratingV) || ratingV < .1 || ratingV > 100.0 || (kind != "C" && kind != "CP")))
        return false;
    pushUndoSnapshot();
    const std::string sid = id.toStdString();
    for (auto& comp : m_state.comps) {
        if (!sid.empty() && comp.id == sid) {
            const bool replaced = comp.kind != kind.toStdString();
            comp.kind = kind.toStdString(); comp.a = a.toStdString(); comp.b = b.toStdString();
            comp.nominal = nominal; comp.tolPct = tolPct; comp.actual = nominal;
            if (esr >= 0.0) comp.esr = esr;
            comp.potPos = potPos; comp.tag = tag.toStdString();
            if (!cPin.isEmpty()) comp.c = cPin.toStdString();
            if (!dPin.isEmpty()) comp.d = dPin.toStdString();
            if (!ePin.isEmpty()) comp.e = ePin.toStdString();
            if (ratedPowerW > 0.0) comp.ratedPowerW = ratedPowerW;
            else if (replaced) comp.ratedPowerW = lab::BenchComp{}.ratedPowerW;
            if (replaced) comp.ledOnCurrentA = 0.0;
            if (ratingV > 0.0) comp.ratingV = ratingV;
            else if (replaced) comp.ratingV = lab::BenchComp{}.ratingV;
            if (ratingA > 0.0) comp.ratingA = ratingA;
            if (param2 != 0.0) comp.param2 = param2;
            // Null means omitted. An explicit empty string clears the old package.
            if (replaced || !subtype.isNull()) comp.subtype = subtype.toStdString();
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
    if (ratingV > 0.0) comp.ratingV = ratingV;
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
        res = lab::curriculum::makeCurriculumBench(labId.toStdString());
    }
    if (!res) {
        m_notice = "Error cargando práctica: " + QString::fromStdString(res.error());
        emit stateChanged();
        return false;
    }
    pushUndoSnapshot();
    const std::string prevSolver = m_state.solverBackend;
    res->dmm.fuseOpen = res->dmm.fuseOpen || fuseOpen();
    res->dmm2.fuseOpen = res->dmm2.fuseOpen || dmm2FuseOpen();
    res->dmm2.installed = res->dmm2.installed || dmm2Installed();
    m_state = std::move(*res);
    if (!prevSolver.empty()) m_state.solverBackend = prevSolver;
    m_liftId.clear();
    m_pendingHoleA.clear();
    m_movingCompId.clear();
    m_selectedCompId.clear();
    resetPanelState();
    m_hasFrozenScope = false;
    m_grayCounterActive = (labId == "digital_gray_counter");
    m_grayStep = 0;
    if (labId == "digital_arduino_i2c_servos") {
        clearAvrStep();
        m_arduino.selectSketch("dl_p2_i2c_servos_l298n");
        m_arduinoCoupled = true;
        m_arduino.step(0.1);
        emit arduinoChanged();
    }
    recompute("Práctica cargada: " + labId);
    return true;
}

bool LabBridge::setPotPosition(const QString& compId, double pos) {
    const double clamped = std::clamp(pos, 0.0, 1.0);
    for (auto& c : m_state.comps) {
        if (c.kind == "POT" && (compId.isEmpty() || QString::fromStdString(c.id) == compId)) {
            if (std::fabs(c.potPos - clamped) < 1e-6) return true;
            pushUndoSnapshot();
            c.potPos = clamped;
            recompute(QString("Potenciómetro %1 ajustado a %2%").arg(QString::fromStdString(c.id)).arg(std::round(clamped * 100.0)));
            return true;
        }
    }
    return false;
}

bool LabBridge::setLm3914BarMode(const QString& compId, bool barMode) {
    for (auto& c : m_state.comps) {
        if (c.kind == "LM3914" && (compId.isEmpty() || QString::fromStdString(c.id) == compId)) {
            pushUndoSnapshot();
            c.param2 = barMode ? 1.0 : 0.0;
            recompute(QString("LM3914 %1 en modo %2").arg(QString::fromStdString(c.id), barMode ? "BARRA" : "PUNTO"));
            return true;
        }
    }
    return false;
}

bool LabBridge::toggleProyecto1Battery(bool useBattery, double volts) {
    pushUndoSnapshot();
    const double v = std::clamp(volts, 0.0, 15.0);
    m_state.comps.erase(
        std::remove_if(m_state.comps.begin(), m_state.comps.end(),
                       [](const lab::BenchComp& c) { return c.id == "BATT1" && c.kind == "BATTERY"; }),
        m_state.comps.end());
    if (useBattery) {
        // Disconnect PSU CH1 wires (both PSU_POS/PSU_NEG and PSU_CH1_POS/PSU_CH1_NEG) and attach portable battery.
        m_state.psu.ch1On = false;
        m_state.wires.erase(
            std::remove_if(m_state.wires.begin(), m_state.wires.end(),
                           [](const lab::BenchWire& w) {
                               return w.a == "PSU_CH1_POS" || w.b == "PSU_CH1_POS" ||
                                      w.a == "PSU_CH1_NEG" || w.b == "PSU_CH1_NEG" ||
                                      w.a == "PSU_POS" || w.b == "PSU_POS" ||
                                      w.a == "PSU_NEG" || w.b == "PSU_NEG";
                           }),
            m_state.wires.end());
        lab::BenchComp bat;
        bat.id = "BATT1"; bat.kind = "BATTERY"; bat.tag = "BATT1";
        bat.a = "H:0:1"; bat.b = "H:0:31";
        bat.nominal = v; bat.actual = v; bat.param2 = 0.25; bat.ratingA = 2.0;
        m_state.comps.push_back(std::move(bat));
        recompute(QString("Batería portátil %1 V conectada (CH1 desconectado)").arg(v, 0, 'f', 2));
    } else {
        m_state.psu.on = true;
        m_state.psu.ch1On = true;
        bool hasPos = false, hasNeg = false;
        for (const auto& w : m_state.wires) {
            if (w.a == "PSU_CH1_POS" || w.b == "PSU_CH1_POS") hasPos = true;
            if (w.a == "PSU_CH1_NEG" || w.b == "PSU_CH1_NEG") hasNeg = true;
        }
        if (!hasPos) m_state.wires.push_back({"W1", "PSU_CH1_POS", "H:0:1", 0});
        if (!hasNeg) m_state.wires.push_back({"W2", "PSU_CH1_NEG", "H:0:31", 1});
        recompute("Fuente GPE-2323 CH1 restaurada en Proyecto 1");
    }
    return true;
}

QVariantMap LabBridge::grayCounterState() const {
    const int gray = (m_grayStep ^ (m_grayStep >> 1)) & 0x7;
    return {
        {"active", m_grayCounterActive},
        {"step", m_grayStep},
        {"grayValue", gray},
        {"q2", (gray >> 2) & 1},
        {"q1", (gray >> 1) & 1},
        {"q0", gray & 1},
        {"binary", QString("%1%2%3").arg((gray >> 2) & 1).arg((gray >> 1) & 1).arg(gray & 1)}
    };
}

QVariantMap LabBridge::grayCounterStep() {
    m_grayCounterActive = true;
    m_grayStep = (m_grayStep + 1) & 0x7;
    const auto st = grayCounterState();
    recompute(QString("Contador Gray · paso %1 → Q2Q1Q0 = %2").arg(m_grayStep).arg(st.value("binary").toString()));
    return st;
}

QVariantMap LabBridge::grayCounterReset() {
    m_grayCounterActive = true;
    m_grayStep = 0;
    const auto st = grayCounterState();
    recompute("Contador Gray reiniciado → Q2Q1Q0 = 000");
    return st;
}

QVariantMap LabBridge::recomputeTimings() const {
    return {
        {"solveMs", m_lastSolveMs},
        {"screensMs", m_lastScreensMs},
        {"meshesMs", m_lastMeshesMs},
        {"totalMs", m_lastRecomputeMs}
    };
}

bool LabBridge::exportLabReport(const QString& filePathOrUrl) {
    QString path = filePathOrUrl.startsWith("file:") ? QUrl(filePathOrUrl).toLocalFile() : filePathOrUrl;
    QFileInfo fi(path);
    QByteArray content;
    const QString course = m_lastTecEval.value("courseCode", QStringLiteral("Mesa libre")).toString();

    const bool isHtml = path.endsWith(".html", Qt::CaseInsensitive) || path.endsWith(".htm", Qt::CaseInsensitive);
    const lab::BoardNets nets(m_state);
    const QString labLabel = m_state.tecLabId.empty()
        ? QStringLiteral("personalizado")
        : QString::fromStdString(m_state.tecLabId);
    const QString solverName = QString::fromStdString(
        m_output.solverCheck.active.empty() ? m_state.solverBackend : m_output.solverCheck.active);

    // This report describes the current revision, not a held oscilloscope
    // frame. Missing, disabled and indeterminate readings are not zeroes.
    const auto channelText = [&](bool first) -> QString {
        const auto& scope = m_state.scope;
        const auto& trace = first ? m_output.ch1Acq : m_output.ch2Acq;
        if (!m_output.ok || !(first ? scope.ch1On : scope.ch2On)) return QStringLiteral("Sin lectura");
        if (!(first ? m_output.ch1Connected : m_output.ch2Connected)) return QStringLiteral("Sin conexión");
        if (first ? scope.ch1CurrentProbe : scope.ch2CurrentProbe)
            return QStringLiteral("Pinza de corriente · sin lectura de tensión");
        if (trace.samples.empty() || !std::isfinite(trace.stats.vpp) || !std::isfinite(trace.stats.mean))
            return QStringLiteral("Sin lectura");
        const bool periodic = std::isfinite(trace.stats.freq) && trace.stats.freq > 0. &&
                              std::isfinite(trace.stats.period) && trace.stats.period > 0. && !trace.aliased;
        const auto frequency = periodic ? QStringLiteral("f: %1 Hz").arg(trace.stats.freq, 0, 'g', 6)
                                        : QStringLiteral("Frecuencia indeterminada");
        return QStringLiteral("Vpp: %1 V · DC: %2 V · %3")
            .arg(trace.stats.vpp, 0, 'g', 6).arg(trace.stats.mean, 0, 'g', 6).arg(frequency);
    };
    const auto ch1Text = channelText(true);
    const auto ch2Text = channelText(false);
    const auto valueText = [](double value, int precision) {
        return std::isfinite(value) ? QString::number(value, 'f', precision) : QStringLiteral("—");
    };
    const auto diagnostic = [&](std::size_t i) -> const lab::CompDiag* {
        if (!m_output.ok || i >= m_output.compDiags.size() ||
            m_output.compDiags[i].id != m_state.comps[i].id) return nullptr;
        return &m_output.compDiags[i];
    };

    if (isHtml) {
        const auto title = benchExportTitle(m_state);
        const std::string svg = lab::schematics::exportBenchSchematicSvg(m_state, &m_output, title);
        auto escHtml = [](const QString& s) { return s.toHtmlEscaped(); };
        QString html = QStringLiteral(
            "<!DOCTYPE html><html lang=\"es\"><head><meta charset=\"utf-8\">"
            "<title>Informe de Laboratorio — %1</title>"
            "<style>"
            "body{font-family:'Segoe UI',system-ui,sans-serif;max-width:980px;margin:24px auto;padding:0 18px;color:#0f172a;line-height:1.45}"
            "h1{color:#075985;margin-bottom:4px}h2{color:#0c4a6e;border-bottom:1px solid #cbd5e1;padding-bottom:4px;margin-top:22px}"
            ".grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(220px,1fr));gap:10px;margin:14px 0}"
            ".card{background:#f8fafc;border:1px solid #cbd5e1;border-radius:8px;padding:10px 12px;font-size:13px}"
            ".svgwrap{border:1px solid #cbd5e1;border-radius:10px;overflow:hidden;margin:14px 0;background:#0d1520}"
            "table{border-collapse:collapse;width:100%;margin:10px 0;font-size:12.5px}"
            "th,td{border:1px solid #cbd5e1;padding:6px 8px;text-align:left}th{background:#f1f5f9;font-weight:600}"
            ".ok{color:#15803d;font-weight:700}.warn{color:#b91c1c;font-weight:700}"
            "@media print{body{margin:0;max-width:none}.svgwrap{break-inside:avoid}}"
            "</style></head><body>").arg(escHtml(course));
        html += QStringLiteral("<h1>Informe de Laboratorio — %1</h1>").arg(escHtml(course));
        html += QString("<p><b>Práctica / Preset:</b> %1 (Preset %2) &nbsp;·&nbsp; <b>Motor:</b> %3 (ok=%4)</p>")
                    .arg(escHtml(labLabel)).arg(m_state.presetId)
                    .arg(escHtml(solverName), m_output.ok ? "true" : "false");
        html += "<div class=\"grid\">";
        html += QString("<div class=\"card\"><b>Fuente GPE-2323</b><br>CH1: %1 V / %2 mA (%3)<br>CH2: %4 V (%5)</div>")
                    .arg(m_output.psuVout, 0, 'f', 3).arg(m_output.psuIout * 1000.0, 0, 'f', 2)
                    .arg(m_output.psuCC ? "CC" : "CV")
                    .arg(m_output.psuCh2Vout, 0, 'f', 3).arg(m_state.psu.ch2On ? "ON" : "OFF");
        html += QString("<div class=\"card\"><b>Multímetro GDM-8341</b><br>%1<br>Modo: %2</div>")
                    .arg(escHtml(dmmText()), escHtml(QString::fromStdString(m_state.dmm.mode)));
        html += QString("<div class=\"card\"><b>Osciloscopio GDS-1202B · montaje actual</b><br>CH1: %1<br>CH2: %2</div>")
                    .arg(escHtml(ch1Text), escHtml(ch2Text));
        html += "</div>";
        html += "<h2>Esquemático 2D con Telemetría</h2><div class=\"svgwrap\">" + QString::fromStdString(svg) + "</div>";
        html += "<h2>Diagnóstico de Componentes (DC vs AC RMS)</h2><p>—: sin lectura disponible.</p>"
                "<table><tr><th>ID</th><th>Tipo</th><th>Nominal</th><th>Nodos</th><th>V DC (V)</th><th>V RMS (V)</th><th>I DC (mA)</th><th>P (mW)</th><th>Estado</th></tr>";
        for (size_t i = 0; i < m_state.comps.size(); ++i) {
            const auto& c = m_state.comps[i];
            const auto* d = diagnostic(i);
            const QString stTxt = !c.failure.empty() ? ("Fallo: " + QString::fromStdString(c.failure))
                : (d && std::isfinite(d->thermal.tempC) ? QString("%1 °C").arg(d->thermal.tempC, 0, 'f', 1)
                                                        : QStringLiteral("Sin lectura"));
            html += QString("<tr><td>%1</td><td>%2</td><td>%3</td><td>%4 – %5</td><td>%6</td><td>%7</td><td>%8</td><td>%9</td><td>%10</td></tr>")
                        .arg(escHtml(QString::fromStdString(c.id)), escHtml(QString::fromStdString(c.kind)))
                        .arg(c.nominal)
                        .arg(escHtml(QString::fromStdString(c.a)), escHtml(QString::fromStdString(c.b)))
                        .arg(d ? valueText(d->voltageV, 4) : QStringLiteral("—"))
                        .arg(m_output.ok ? valueText(nets.rms(c, m_output), 4) : QStringLiteral("—"))
                        .arg(d ? valueText(d->currentA * 1000., 3) : QStringLiteral("—"))
                        .arg(d ? valueText(d->thermal.powerW * 1000., 2) : QStringLiteral("—"))
                        .arg(escHtml(stTxt));
        }
        html += "</table>";
        if (!m_lastTecEval.isEmpty()) {
            html += "<h2>Evaluación de Rúbrica</h2>";
            html += QString("<p><b>Resumen:</b> %1</p>").arg(escHtml(m_lastTecEval.value("summary").toString()));
            const QVariantList checks = m_lastTecEval.value("checks").toList();
            if (!checks.isEmpty()) {
                html += "<table><tr><th>Estado</th><th>Criterio</th></tr>";
                for (const QVariant& cv : checks) {
                    const QVariantMap cm = cv.toMap();
                    const bool ok = cm.value("passed").toBool();
                    html += QString("<tr><td class=\"%1\">%2</td><td>%3</td></tr>")
                                .arg(ok ? "ok" : "warn", ok ? "CUMPLE" : "REVISAR",
                                     escHtml(cm.value("displayText").toString()));
                }
                html += "</table>";
            }
        }
        html += "</body></html>";
        content = html.toUtf8();
    } else {
        QString md;
        md += QStringLiteral("# Informe de Laboratorio — %1\n\n").arg(course);
        md += QString("- **Práctica / Preset:** `%1` (Preset %2)\n").arg(labLabel).arg(m_state.presetId);
        md += QString("- **Motor activo:** `%1` (`ok=%2`)\n").arg(solverName, m_output.ok ? "true" : "false");
        md += QString("- **Fuente GPE-2323:** CH1=%1 V (I=%2 mA, %3), CH2=%4 V (%5)\n")
                  .arg(m_output.psuVout, 0, 'f', 3).arg(m_output.psuIout * 1000.0, 0, 'f', 2)
                  .arg(m_output.psuCC ? "CC" : "CV")
                  .arg(m_output.psuCh2Vout, 0, 'f', 3).arg(m_state.psu.ch2On ? "ON" : "OFF");
        md += QString("- **Multímetro GDM-8341:** `%1` (%2)\n")
                  .arg(dmmText(), QString::fromStdString(m_state.dmm.mode));
        md += QString("- **Osciloscopio GDS-1202B · montaje actual:** CH1: %1 | CH2: %2\n")
                  .arg(ch1Text, ch2Text);
        md += "\n—: sin lectura disponible.\n";
        md += "\n## Componentes en Protoboard (DC vs RMS)\n\n| ID | Tipo | Nominal | Nodos | V DC (V) | V RMS (V) | I DC (mA) | P (mW) |\n|---|---|---:|---|---:|---:|---:|---:|\n";
        for (size_t i = 0; i < m_state.comps.size(); ++i) {
            const auto& c = m_state.comps[i];
            const auto* d = diagnostic(i);
            md += QString("| `%1` | `%2` | %3 | `%4`–`%5` | %6 | %7 | %8 | %9 |\n")
                      .arg(QString::fromStdString(c.id), QString::fromStdString(c.kind))
                      .arg(c.nominal).arg(QString::fromStdString(c.a), QString::fromStdString(c.b))
                      .arg(d ? valueText(d->voltageV, 4) : QStringLiteral("—"))
                      .arg(m_output.ok ? valueText(nets.rms(c, m_output), 4) : QStringLiteral("—"))
                      .arg(d ? valueText(d->currentA * 1000., 3) : QStringLiteral("—"))
                      .arg(d ? valueText(d->thermal.powerW * 1000., 2) : QStringLiteral("—"));
        }
        if (!m_lastTecEval.isEmpty()) {
            md += "\n## Evaluación de Rúbrica\n\n";
            md += QString("- **Resumen:** %1\n").arg(m_lastTecEval.value("summary").toString());
            for (const QVariant& cv : m_lastTecEval.value("checks").toList()) {
                const QVariantMap cm = cv.toMap();
                md += QString("  - [%1] %2\n")
                          .arg(cm.value("passed").toBool() ? "x" : " ", cm.value("displayText").toString());
            }
        }
        content = md.toUtf8();
    }
    if (!saveExport(path, {content.constData(), static_cast<std::size_t>(content.size())}, m_notice)) {
        emit stateChanged();
        return false;
    }
    m_notice = "Informe exportado: " + fi.fileName();
    emit stateChanged();
    return true;
}

QVariantMap LabBridge::evaluateCurrentTecLab() {
    if (m_state.tecLabId.empty()) {
        return QVariantMap{{"error", "No hay una práctica activa"}, {"passed", false}};
    }
    m_lastTecEval = evaluateBenchPractice(m_state, m_output, true);
    m_lastTecEval["benchRevision"] = schematicBenchRevision();
    emit tecLabChanged();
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

void LabBridge::refreshSchematicDiagram() {
    const auto title = benchExportTitle(m_state);
    std::vector<lab::schematics::SchematicTarget> hits;
    const auto svg = lab::schematics::exportBenchSchematicSvg(
        m_state, &m_output, title, m_selectedCompId.toStdString(), &hits);
    m_schematicSvgDataUri = QStringLiteral("data:image/svg+xml;base64,") +
                           QString::fromLatin1(QByteArray::fromStdString(svg).toBase64());
    m_schematicTargets.clear();
    m_schematicTargets.reserve(qsizetype(hits.size()));
    for (const auto& hit : hits) {
        m_schematicTargets.append(QVariantMap{{"id", QString::fromStdString(hit.id)},
            {"x",hit.x/960.}, {"y",hit.y/560.}, {"w",hit.width/960.}, {"h",hit.height/560.}});
    }
}

void LabBridge::setSchematicPanelActive(bool active) {
    if (m_schematicActive == active) return;
    m_schematicActive = active;
    if (active) {
        refreshSchematicDiagram();
        emit schematicChanged();
    }
}

void LabBridge::setSelectedCompId(const QString& id) {
    if (m_selectedCompId == id) return;
    if (!id.isEmpty() && std::count_if(m_state.comps.begin(), m_state.comps.end(),
        [key=id.toStdString()](const auto& c) { return c.id==key; })!=1) return;
    m_selectedCompId = id;
    if (m_schematicActive) refreshSchematicDiagram();
    rebuildDynamicMeshes();
    emit schematicChanged();
}

void LabBridge::pruneInstanceFootprints() {
    if (m_instanceFootprints.isEmpty()) return;
    std::map<std::string, std::string> idToKind;
    for (const auto& c : m_state.comps) {
        if (!c.id.empty()) idToKind[c.id] = c.kind;
    }
    bool changed = false;
    for (auto it = m_instanceFootprints.begin(); it != m_instanceFootprints.end();) {
        const std::string cid = it.key().toStdString();
        const std::string fp = it.value().toString().trimmed().toStdString();
        auto kit = idToKind.find(cid);
        bool keep = false;
        if (kit != idToKind.end() && !fp.empty()) {
            const auto allowed = lab::schematics::supportedKiCadFootprintsForKind(kit->second);
            keep = std::find(allowed.begin(), allowed.end(), fp) != allowed.end();
        }
        if (!keep) {
            it = m_instanceFootprints.erase(it);
            changed = true;
        } else {
            ++it;
        }
    }
    if (changed) emit schematicChanged();
}

QVariantMap LabBridge::supportedKiCadFootprintsMap() const {
    QJsonDocument doc = QJsonDocument::fromJson(
        QByteArray::fromStdString(lab::schematics::supportedKiCadFootprintsToJson()));
    return doc.object().toVariantMap();
}

QStringList LabBridge::kicadFootprintsForKind(const QString& kind) const {
    QStringList out;
    for (const auto& fp : lab::schematics::supportedKiCadFootprintsForKind(kind.toStdString())) {
        out.append(QString::fromStdString(fp));
    }
    return out;
}

bool LabBridge::setInstanceFootprint(const QString& compId, const QString& footprint) {
    const QString id = compId.trimmed();
    if (id.isEmpty()) return false;
    if (footprint.trimmed().isEmpty()) {
        m_instanceFootprints.remove(id);
        emit schematicChanged();
        return true;
    }
    std::string kind;
    for (const auto& c : m_state.comps) {
        if (c.id == id.toStdString()) { kind = c.kind; break; }
    }
    if (kind.empty()) return false;
    const auto allowed = lab::schematics::supportedKiCadFootprintsForKind(kind);
    const std::string fp = footprint.trimmed().toStdString();
    if (std::find(allowed.begin(), allowed.end(), fp) == allowed.end()) return false;
    m_instanceFootprints[id] = footprint.trimmed();
    emit schematicChanged();
    return true;
}

bool LabBridge::exportKiCadSchematic(const QString& fileUrl) {
    return exportKiCadSchematicWithFootprints(fileUrl, m_instanceFootprints);
}

bool LabBridge::exportKiCadSchematicWithFootprints(const QString& fileUrl, const QVariantMap& footprints) {
    QString path = fileUrl.startsWith("file:") ? QUrl(fileUrl).toLocalFile() : fileUrl;
    std::map<std::string, std::string> fpMap;
    for (auto it = footprints.begin(); it != footprints.end(); ++it) {
        const std::string val = it.value().toString().trimmed().toStdString();
        if (!val.empty()) fpMap[it.key().toStdString()] = val;
    }
    std::string sch;
    try {
        const auto title = benchExportTitle(m_state);
        sch = lab::schematics::exportBenchKiCadSchematicWithFootprints(m_state, title, fpMap);
    } catch (const std::exception& e) {
        m_notice = QStringLiteral("Huella KiCad rechazada: ") + QString::fromUtf8(e.what());
        emit stateChanged();
        return false;
    }
    QFileInfo fi(path);
    if (!saveExport(path, sch, m_notice)) { emit stateChanged(); return false; }
    m_notice = "Esquemático KiCad 10 (.kicad_sch) exportado: " + fi.fileName();
    emit stateChanged();
    return true;
}

bool LabBridge::exportKiCadPcb(const QString& fileUrl, const QVariantMap& footprints, int layers) {
    QString path = fileUrl.startsWith("file:") ? QUrl(fileUrl).toLocalFile() : fileUrl;
    const QVariantMap& effective = footprints.isEmpty() ? m_instanceFootprints : footprints;
    std::map<std::string, std::string> fpMap;
    for (auto it = effective.begin(); it != effective.end(); ++it) {
        const std::string val = it.value().toString().trimmed().toStdString();
        if (!val.empty()) fpMap[it.key().toStdString()] = val;
    }
    const int nLayers = (layers >= 4) ? 4 : 2;
    std::string pcb;
    try {
        const auto title = benchExportTitle(m_state) + " · PCB";
        pcb = lab::schematics::exportBenchKiCadPcb(m_state, title, fpMap, nLayers);
    } catch (const std::exception& e) {
        m_notice = QStringLiteral("Exportación KiCad PCB rechazada: ") + QString::fromUtf8(e.what());
        emit stateChanged();
        return false;
    }
    QFileInfo fi(path);
    if (!saveExport(path, pcb, m_notice)) { emit stateChanged(); return false; }
    m_notice = "PCB KiCad 10 (.kicad_pcb) exportada: " + fi.fileName();
    emit stateChanged();
    return true;
}

bool LabBridge::exportSchematicSvgFile(const QString& fileUrl) {
    QString path = fileUrl.startsWith("file:") ? QUrl(fileUrl).toLocalFile() : fileUrl;
    QFileInfo fi(path);
    const auto title = benchExportTitle(m_state);
    std::string svg = lab::schematics::exportBenchSchematicSvg(m_state, &m_output, title);
    if (!saveExport(path, svg, m_notice)) { emit stateChanged(); return false; }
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
                      : "Arduino Uno: acoplamiento automático según conexiones");
}

QVariantMap LabBridge::arduinoStateMap() const {
    QJsonDocument doc = QJsonDocument::fromJson(QByteArray::fromStdString(m_arduino.toJson()));
    QVariantMap m = doc.object().toVariantMap();
    m["coupled"] = m_arduinoCoupled;
    const auto cycles = m_arduino.avr().totalCycles;
    m["pendingAvrCycles"] = QVariant::fromValue<qulonglong>(
        m_avrStepTarget > cycles ? m_avrStepTarget - cycles : 0);
    m["couplingActive"] = !m_state.externalPinVoltages.empty();
    m["couplingSolved"] = !m_state.externalPinVoltages.empty() && m_output.dc.ok;
    return m;
}

bool LabBridge::arduinoSelectSketch(const QString& sketchId) {
    bool ok = m_arduino.selectSketch(sketchId.toStdString());
    if (ok) {
        clearAvrStep();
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
        clearAvrStep();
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
        clearAvrStep();
        m_arduino.step(0.01);
        emit arduinoChanged();
        recompute("Arduino Uno firmware Intel HEX AVR cargado");
    }
    return QVariantMap{{"ok", ok}, {"error", QString::fromStdString(err)}, {"state", arduinoStateMap()}};
}

QVariantMap LabBridge::arduinoLoadHexFile(const QString& fileUrl) {
    const QString path = fileUrl.startsWith("file:") ? QUrl(fileUrl).toLocalFile() : fileUrl;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) {
        m_notice = QStringLiteral("No se pudo abrir archivo HEX: ") + path;
        emit stateChanged();
        return QVariantMap{{"ok", false}, {"error", f.errorString()}};
    }
    const QByteArray raw = f.read(2 * 1024 * 1024);
    return arduinoLoadHex(QString::fromUtf8(raw));
}

void LabBridge::arduinoStep(double dtSec) {
    if (!std::isfinite(dtSec) || dtSec <= 0.) return;
    const auto dt = std::clamp(dtSec, 0.001, 5.0);
    if (m_arduino.activeSketchId() == "custom_hex") {
        // Never queue a second command while the first is pending.
        const auto& cpu = m_arduino.avr();
        if (m_avrStepTarget || cpu.halted) return;
        m_avrStepTarget = cpu.totalCycles + static_cast<std::uint64_t>(
            std::llround(dt * lab::mcu::ArduinoUno::kClockHz));
        advanceAvrSlice(true);
        return;
    }
    m_arduino.step(dt);
    emit arduinoChanged();
    if (m_arduinoCoupled || !m_state.externalPinVoltages.empty()) recompute();
}

void LabBridge::clearAvrStep() {
    m_avrSliceTimer.stop();
    m_avrStepTarget = 0;
}

void LabBridge::arduinoCancelStep() {
    if (!m_avrStepTarget) return;
    clearAvrStep();
    emit arduinoChanged();
    if (m_arduinoCoupled || !m_state.externalPinVoltages.empty()) recompute();
}

QVariantMap LabBridge::arduinoStepInstruction() {
    clearAvrStep();
    const int cyc = m_arduino.stepSingleInstruction();
    emit arduinoChanged();
    if (m_arduinoCoupled || !m_state.externalPinVoltages.empty()) recompute();
    QVariantMap out = arduinoDebugState();
    out["cyclesDelta"] = cyc;
    return out;
}

QVariantMap LabBridge::arduinoDebugState() const {
    const QJsonDocument doc = QJsonDocument::fromJson(QByteArray::fromStdString(m_arduino.debugSnapshotJson()));
    return doc.object().toVariantMap();
}

QVariantMap LabBridge::arduinoToggleBreakpoint(int pcWord) {
    if (pcWord >= 0 && pcWord < static_cast<int>(lab::mcu::AvrCore::kFlashWords)) {
        const auto pc16 = static_cast<std::uint16_t>(pcWord);
        if (m_arduino.breakpoints().contains(pc16)) m_arduino.removeBreakpoint(pc16);
        else m_arduino.addBreakpoint(pc16);
        emit arduinoChanged();
    }
    return arduinoDebugState();
}

QVariantMap LabBridge::arduinoClearBreakpoints() {
    m_arduino.clearBreakpoints();
    emit arduinoChanged();
    return arduinoDebugState();
}

void LabBridge::arduinoClearSerial() {
    m_arduino.clearSerialLog();
    emit arduinoChanged();
}

QVariantMap LabBridge::componentWorldPos(const QString& compId) const {
    const std::string sid = compId.toStdString();
    for (const auto& c : m_state.comps) {
        if (c.id == sid) {
            QVector3D tA, tB;
            const QVector3D pA = resolveEndpoint3D(c.a, tA);
            const QVector3D pB = resolveEndpoint3D(c.b, tB);
            const QVector3D mid = (pA + pB) * 0.5f;
            return {{"ok", true}, {"id", compId}, {"x", mid.x()}, {"y", mid.y()}, {"z", mid.z()}};
        }
    }
    return {{"ok", false}, {"id", compId}};
}

QString LabBridge::benchStateJson() const {
    return QString::fromStdString(lab::benchStateToJson(m_state));
}

bool LabBridge::restoreBenchStateJson(const QString& json, const QString& notice) {
    const auto parsed = lab::parseBenchStateJson(json.toStdString());
    if (!parsed.has_value()) return false;
    pushUndoSnapshot();
    m_state = *parsed;
    m_hasFrozenScope = false;
    recompute(notice.isEmpty() ? QStringLiteral("Estado de banco restaurado") : notice);
    return true;
}

void LabBridge::advanceAvrSlice(bool first) {
    constexpr auto clock = lab::mcu::ArduinoUno::kClockHz;
    constexpr auto slice = clock / 500; // 2 ms of CPU time, plus the last complete instruction
    constexpr auto notify = clock / 50; // 20 ms simulated cadence for MNA/UI snapshots
    const auto& cpu = m_arduino.avr();
    const auto before = cpu.totalCycles;
    if (m_arduino.activeSketchId() != "custom_hex" || cpu.halted || before >= m_avrStepTarget) {
        arduinoCancelStep();
        return;
    }
    const auto left = m_avrStepTarget - before;
    m_arduino.step(static_cast<double>(std::min(left, slice)) / clock);
    const auto remaining = cpu.totalCycles < m_avrStepTarget ? m_avrStepTarget - cpu.totalCycles : 0;
    if (cpu.halted || !remaining || cpu.totalCycles <= before) clearAvrStep();
    else m_avrSliceTimer.start(1); // yield to Qt; pause, reset and program replacement can cancel
    if (first || !m_avrStepTarget || (left - 1) / notify != (remaining - 1) / notify) {
        emit arduinoChanged();
        if (m_arduinoCoupled || !m_state.externalPinVoltages.empty()) recompute();
    }
}

void LabBridge::arduinoReset() {
    clearAvrStep();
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
    if (m_arduino.activeSketchId() != "custom_hex") m_arduino.step(0.05);
    else if (!m_avrStepTarget && !m_arduino.avr().halted) { arduinoStep(0.05); return; }
    emit arduinoChanged();
    if (m_arduinoCoupled || !m_state.externalPinVoltages.empty()) recompute();
}

void LabBridge::arduinoSendUartRx(const QString& text) {
    if (text.isEmpty()) return;
    m_arduino.sendUartRx(text.toStdString());
    if (m_arduino.activeSketchId() != "custom_hex") m_arduino.step(0.02);
    else if (!m_avrStepTarget && !m_arduino.avr().halted) { arduinoStep(0.02); return; }
    emit arduinoChanged();
}

void LabBridge::arduinoConfigureHardware(double arefVolts, int lcdI2cAddr) {
    if (std::isfinite(arefVolts) && arefVolts > 0.0) m_arduino.setArefVolts(arefVolts);
    if (lcdI2cAddr >= 0 && lcdI2cAddr <= 0x7F) {
        m_arduino.setLcdI2cAddress(static_cast<std::uint8_t>(lcdI2cAddr));
    }
    emit arduinoChanged();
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
            const auto keyA=a.toStdString(), keyB=b.toStdString();
            if (!((w.a==keyA && w.b==keyB) || (w.a==keyB && w.b==keyA))) w.bendGuide.clear();
            w.a=keyA; w.b=keyB; w.color=color;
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
    std::string net = lab::exportBenchSpiceNetlist(m_state);
    if (!saveExport(path, net, m_notice)) { emit stateChanged(); return false; }
    m_notice = "Netlist SPICE (.cir) exportada: " + fi.fileName();
    emit stateChanged();
    return true;
}

int LabBridge::scopeRefDefaultChannel() const {
    const auto& out = displayScopeOutput();
    if (m_state.scope.ch2On && out.ch2Connected && !out.ch2Acq.samples.empty()) return 2;
    return 1;
}

QVariantMap LabBridge::saveScopeReference(int slot, int sourceChannel, const QString& label) {
    QVariantMap res;
    if (slot < 1 || slot > 4) {
        res["ok"] = false;
        res["error"] = "Slot de referencia invalido (use 1 a 4).";
        return res;
    }
    const auto& out = displayScopeOutput();
    const int ch = (sourceChannel == 1 || sourceChannel == 2) ? sourceChannel : scopeRefDefaultChannel();
    const bool okTrace = (ch == 1)
        ? (m_state.scope.ch1On && !m_state.scope.ch1CurrentProbe && out.ch1Connected && !out.ch1Acq.samples.empty())
        : (m_state.scope.ch2On && !m_state.scope.ch2CurrentProbe && out.ch2Connected && !out.ch2Acq.samples.empty());
    if (!out.ok || !okTrace) {
        res["ok"] = false;
        res["error"] = QString("Canal CH%1 sin adquisicion activa para guardar en R%2.").arg(ch).arg(slot);
        return res;
    }
    const auto& acq = (ch == 1) ? out.ch1Acq : out.ch2Acq;
    auto& ref = m_scopeRefs[static_cast<std::size_t>(slot - 1)];
    ref.valid = true;
    ref.visible = true;
    ref.sourceChannel = ch;
    ref.label = label.trimmed().isEmpty() ? QString("CH%1").arg(ch) : label.trimmed();
    ref.dt = acq.dt > 0.0 ? acq.dt : out.dt;
    ref.vdiv = (ch == 1) ? m_state.scope.vdiv1 : m_state.scope.vdiv2;
    ref.offsetDiv = (ch == 1) ? m_state.scope.offset1Div : m_state.scope.offset2Div;
    ref.sdiv = m_state.scope.sdiv;
    ref.mean = acq.stats.mean;
    ref.rms = acq.stats.rms;
    ref.vpp = acq.stats.vpp;
    ref.vmin = acq.stats.vmin;
    ref.vmax = acq.stats.vmax;
    ref.samples = acq.samples;

    refreshScopePanel(QString("Referencia R%1 guardada desde CH%2 (%3): Vmed=%4 V, Vpp=%5 V")
                          .arg(slot).arg(ch).arg(ref.label)
                          .arg(ref.mean, 0, 'f', 3).arg(ref.vpp, 0, 'f', 3));

    res["ok"] = true;
    res["slot"] = slot;
    res["sourceChannel"] = ch;
    res["label"] = ref.label;
    res["samples"] = static_cast<int>(ref.samples.size());
    res["meanV"] = ref.mean;
    res["rmsV"] = ref.rms;
    res["vppV"] = ref.vpp;
    res["vminV"] = ref.vmin;
    res["vmaxV"] = ref.vmax;
    return res;
}

bool LabBridge::setScopeReferenceVisible(int slot, bool visible) {
    if (slot < 1 || slot > 4) return false;
    auto& ref = m_scopeRefs[static_cast<std::size_t>(slot - 1)];
    if (!ref.valid) return false;
    ref.visible = visible;
    m_gdsModel.settings().ref[static_cast<std::size_t>(slot - 1)].display = visible;
    refreshScopePanel(QString("Referencia R%1 %2").arg(slot).arg(visible ? "visible" : "oculta"));
    return true;
}

void LabBridge::clearScopeReference(int slot) {
    for (int i = 0; i < 4; ++i) {
        if (slot == 0 || slot == i + 1) {
            m_scopeRefs[static_cast<std::size_t>(i)] = ScopeRefTrace{};
            m_gdsModel.settings().ref[static_cast<std::size_t>(i)].display = false;
            m_gdsModel.settings().ref[static_cast<std::size_t>(i)].samples.clear();
        }
    }
    refreshScopePanel(slot == 0 ? QStringLiteral("Referencias R1–R4 limpiadas")
                                : QString("Referencia R%1 limpiada").arg(slot));
}

QVariantMap LabBridge::compareScopeReference(int slot, int liveChannel) const {
    QVariantMap res;
    if (slot < 1 || slot > 4) {
        res["ok"] = false;
        res["error"] = "Slot invalido";
        return res;
    }
    const auto& ref = m_scopeRefs[static_cast<std::size_t>(slot - 1)];
    if (!ref.valid || ref.samples.empty()) {
        res["ok"] = false;
        res["error"] = QString("Referencia R%1 vacia").arg(slot);
        return res;
    }
    const int ch = (liveChannel == 1 || liveChannel == 2) ? liveChannel : ref.sourceChannel;
    const auto& out = displayScopeOutput();
    const auto& live = (ch == 1) ? out.ch1Acq : out.ch2Acq;
    const bool liveOk = out.ok && ((ch == 1) ? (m_state.scope.ch1On && out.ch1Connected)
                                             : (m_state.scope.ch2On && out.ch2Connected))
                        && !live.samples.empty();
    if (!liveOk) {
        res["ok"] = false;
        res["error"] = QString("Canal CH%1 sin traza activa").arg(ch);
        return res;
    }
    const std::size_t n = std::min(ref.samples.size(), live.samples.size());
    double sumSq = 0.0, maxAbsDiff = 0.0;
    for (std::size_t i = 0; i < n; ++i) {
        const double d = live.samples[i] - ref.samples[i];
        sumSq += d * d;
        maxAbsDiff = std::max(maxAbsDiff, std::fabs(d));
    }
    const double rmsDiff = (n > 0) ? std::sqrt(sumSq / static_cast<double>(n)) : 0.0;
    res["ok"] = true;
    res["slot"] = slot;
    res["label"] = ref.label;
    res["liveChannel"] = ch;
    res["refMeanV"] = ref.mean;
    res["liveMeanV"] = live.stats.mean;
    res["deltaMeanV"] = live.stats.mean - ref.mean;
    res["refRmsV"] = ref.rms;
    res["liveRmsV"] = live.stats.rms;
    res["deltaRmsV"] = live.stats.rms - ref.rms;
    res["refVppV"] = ref.vpp;
    res["liveVppV"] = live.stats.vpp;
    res["deltaVppV"] = live.stats.vpp - ref.vpp;
    res["vppRatio"] = (ref.vpp > 1e-12) ? (live.stats.vpp / ref.vpp) : 0.0;
    res["rmsDiffV"] = rmsDiff;
    res["maxAbsDiffV"] = maxAbsDiff;
    res["comparedSamples"] = static_cast<int>(n);
    return res;
}

QString LabBridge::scopeRefCompareSummary() const {
    const int slot = scopeRef1Active() ? 1 : (scopeRef2Active() ? 2 : (scopeRef3Active() ? 3 : (scopeRef4Active() ? 4 : 0)));
    if (slot == 0) return {};
    const auto& ref = m_scopeRefs[static_cast<std::size_t>(slot - 1)];
    const QVariantMap cmp = compareScopeReference(slot, ref.sourceChannel);
    if (!cmp.value("ok").toBool()) {
        return QString("R%1 (%2): Vmed=%3V Vpp=%4V")
            .arg(slot).arg(ref.label)
            .arg(ref.mean, 0, 'f', 3).arg(ref.vpp, 0, 'f', 3);
    }
    return QString("R%1(%2) vs CH%3: Vpp %4->%5V (d=%6V) | Vmed %7->%8V")
        .arg(slot).arg(ref.label).arg(ref.sourceChannel)
        .arg(cmp.value("refVppV").toDouble(), 0, 'f', 3)
        .arg(cmp.value("liveVppV").toDouble(), 0, 'f', 3)
        .arg(cmp.value("deltaVppV").toDouble(), 0, 'f', 3)
        .arg(cmp.value("refMeanV").toDouble(), 0, 'f', 3)
        .arg(cmp.value("liveMeanV").toDouble(), 0, 'f', 3);
}

bool LabBridge::exportScopeCsv(const QString& fileUrl) {
    const auto& out=displayScopeOutput();
    const bool trace=(m_state.scope.ch1On && !m_state.scope.ch1CurrentProbe && out.ch1Connected && !out.ch1Acq.samples.empty()) ||
                     (m_state.scope.ch2On && !m_state.scope.ch2CurrentProbe && out.ch2Connected && !out.ch2Acq.samples.empty());
    if (!out.ok || !out.tr.ok || !trace) {
        m_notice = "Sin adquisición válida; se conserva el CSV anterior.";
        emit stateChanged();
        return false;
    }
    std::string csv = lab::scopeOutputToCsv(m_state, out);
    const bool hasR1 = scopeRef1Active();
    const bool hasR2 = scopeRef2Active();
    if (!csv.empty() && (hasR1 || hasR2)) {
        std::istringstream in(csv);
        std::ostringstream merged;
        merged << std::setprecision(15);
        std::string line;
        std::size_t rowIdx = 0;
        bool sawHeader = false;
        while (std::getline(in, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (!sawHeader && !line.empty() && line[0] == '#') {
                merged << line << '\n';
                continue;
            }
            if (!sawHeader) {
                sawHeader = true;
                if (hasR1) {
                    merged << "# ref1_label=" << m_scopeRefs[0].label.toStdString()
                           << ", ref1_ch=" << m_scopeRefs[0].sourceChannel
                           << ", ref1_meanV=" << m_scopeRefs[0].mean
                           << ", ref1_vppV=" << m_scopeRefs[0].vpp << '\n';
                }
                if (hasR2) {
                    merged << "# ref2_label=" << m_scopeRefs[1].label.toStdString()
                           << ", ref2_ch=" << m_scopeRefs[1].sourceChannel
                           << ", ref2_meanV=" << m_scopeRefs[1].mean
                           << ", ref2_vppV=" << m_scopeRefs[1].vpp << '\n';
                }
                merged << line;
                if (hasR1) merged << ",ref1_V";
                if (hasR2) merged << ",ref2_V";
                merged << '\n';
                continue;
            }
            merged << line;
            if (hasR1) {
                merged << ',';
                if (rowIdx < m_scopeRefs[0].samples.size() && std::isfinite(m_scopeRefs[0].samples[rowIdx]))
                    merged << m_scopeRefs[0].samples[rowIdx];
            }
            if (hasR2) {
                merged << ',';
                if (rowIdx < m_scopeRefs[1].samples.size() && std::isfinite(m_scopeRefs[1].samples[rowIdx]))
                    merged << m_scopeRefs[1].samples[rowIdx];
            }
            merged << '\n';
            ++rowIdx;
        }
        csv = merged.str();
    }
    const QString path=fileUrl.startsWith("file:") ? QUrl(fileUrl).toLocalFile() : fileUrl;
    QFileInfo fi(path);
    QSaveFile file(path);
    const auto bytes=static_cast<qint64>(csv.size());
    if (csv.empty() || !QDir().mkpath(fi.absolutePath()) || !file.open(QIODevice::WriteOnly) ||
        file.write(csv.data(),bytes)!=bytes || !file.commit()) {
        m_notice = "No se pudo guardar el CSV: " + file.errorString();
        emit stateChanged();
        return false;
    }
    m_notice = "CSV GDS-1202B exportado: " + fi.fileName();
    emit stateChanged();
    return true;
}

bool LabBridge::exportScopePng(const QString& fileUrl) {
    QString path = fileUrl.startsWith("file:") ? QUrl(fileUrl).toLocalFile() : fileUrl;
    QFileInfo fi(path);
    QDir().mkpath(fi.absolutePath());
    QImage img = currentScopeImage();
    if (!img.save(path)) return false;
    m_notice = "PNG GDS-1202B exportado: " + fi.fileName();
    emit stateChanged();
    return true;
}

} // namespace lab3d
