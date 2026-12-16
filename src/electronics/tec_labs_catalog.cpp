#include "electronics/tec_labs_catalog.h"
#include "bench_display_nets.h"
#include "breadboard_verify.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iomanip>
#include <limits>
#include <locale>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <string_view>

namespace lab::electronics {
namespace {

constexpr double kQuietNaN = std::numeric_limits<double>::quiet_NaN();
constexpr double kP9LedLearningRatingW = 0.100;
constexpr double kP9LedDamageRatingW = 0.010;
constexpr double kP9LedOnCurrentA = 0.004;

std::string jsonEscape(std::string_view text) {
    std::string out;
    out.reserve(text.size() + 2);
    out.push_back('"');
    for (unsigned char ch : text) {
        switch (ch) {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (ch < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned int>(ch));
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(ch));
                }
                break;
        }
    }
    out.push_back('"');
    return out;
}

std::string formatJsonNum(double value) {
    if (!std::isfinite(value)) return "null";
    if (std::fabs(value) == 0.0) return "0";
    std::ostringstream os;
    os.imbue(std::locale::classic());
    os << std::setprecision(10) << value;
    return os.str();
}

std::string formatFixed(double value, int decimals) {
    if (!std::isfinite(value)) return "N/A";
    std::ostringstream os;
    os.imbue(std::locale::classic());
    os << std::fixed << std::setprecision(decimals) << value;
    return os.str();
}

lab::LabBenchState makeCleanBaseBench(const std::string& labId, int presetId = -1) {
    lab::LabBenchState st;
    st.presetId = presetId;
    st.opMode = 1; // Aprendizaje
    st.solverBackend = "mna";
    st.tecLabId = labId;
    st.sensorC = 25.0;
    st.lightLux = 500.0;

    st.psu.on = false;
    st.psu.ch1On = false;
    st.psu.ch2On = false;
    st.psu.mode = 0; // Independent
    st.psu.voltage = 0.0;
    st.psu.ilimit = 0.5;
    st.psu.ch2Voltage = 0.0;
    st.psu.ch2Ilimit = 0.5;
    st.psu.rippleVrms = 0.0;

    st.genPower = false;
    st.gen.on = false;
    st.gen.wave = "sine";
    st.gen.freq = 1000.0;
    st.gen.vpp = 5.0;
    st.gen.offset = 0.0;
    st.gen.phaseDeg = 0.0;
    st.gen.duty = 0.5;
    st.gen.load50 = false;

    st.gen2.on = false;
    st.gen2.wave = "sine";
    st.gen2.freq = 1000.0;
    st.gen2.vpp = 5.0;
    st.gen2.offset = 0.0;
    st.gen2.phaseDeg = 0.0;
    st.gen2.duty = 0.5;
    st.gen2.load50 = false;

    st.scope.run = true;
    st.scope.singleArmed = false;
    st.scope.ch1On = false;
    st.scope.ch2On = false;
    st.scope.probe1 = "off";
    st.scope.probe2 = "off";
    st.scope.screenAttn1 = 1;
    st.scope.screenAttn2 = 1;
    st.scope.vdiv1 = 2.0;
    st.scope.vdiv2 = 2.0;
    st.scope.sdiv = 0.001;
    st.scope.trigLevel = 0.0;
    st.scope.trigSlope = 0;
    st.scope.trigMode = 0;
    st.scope.trigSource = 1;
    st.scope.coupling1 = 0;
    st.scope.coupling2 = 0;
    st.scope.bwLimit = false;
    st.scope.invert1 = false;
    st.scope.invert2 = false;
    st.scope.offset1Div = 0.0;
    st.scope.offset2Div = 0.0;
    st.scope.hPosDiv = 0.0;
    st.scope.highResAcq = false;
    st.scope.acqMode = 0;
    st.scope.xyMode = false;
    st.scope.measureMenu = false;
    st.scope.fftOn = false;
    st.scope.mathMode = 0;
    st.scope.mathA = 1;
    st.scope.mathB = 2;
    st.scope.mathVdiv = 1.0;
    st.scope.mathY = 0.0;
    st.scope.earthIsolated = false;
    st.scope.cursorsOn = false;
    st.scope.tip1.clear();
    st.scope.gnd1.clear();
    st.scope.tip2.clear();
    st.scope.gnd2.clear();

    st.dmm.mode = "DCV";
    st.dmm.manualFullScale = 0.0;
    st.dmm.hold = false;
    st.dmm.lowJack = false;
    st.dmm.fuseOpen = false;
    st.dmm.secondary.clear();
    st.dmm.rel = false;
    st.dmm.relRef = 0.0;
    st.dmm.probeR.clear();
    st.dmm.probeB.clear();

    return st;
}

lab::BenchComp makeComp(std::string id,
                        std::string kind,
                        std::string a,
                        std::string b,
                        double nominal,
                        double tolPct = 0.0,
                        std::string tag = "") {
    lab::BenchComp c;
    c.id = std::move(id);
    c.kind = std::move(kind);
    c.a = std::move(a);
    c.b = std::move(b);
    c.nominal = nominal;
    c.tolPct = tolPct;
    c.actual = (c.kind == "D") ? 0.0 : nominal;
    c.tag = tag.empty() ? c.id : std::move(tag);
    return c;
}

lab::BenchWire makeWire(std::string id, std::string a, std::string b, int color) {
    lab::BenchWire w;
    w.id = std::move(id);
    w.a = std::move(a);
    w.b = std::move(b);
    w.color = color;
    return w;
}

const lab::BenchComp* findCompById(const lab::LabBenchState& st, std::string_view id) {
    for (const auto& c : st.comps) {
        if (c.id == id || c.tag == id) return &c;
    }
    return nullptr;
}

const lab::CompDiag* findDiagById(const lab::LabBenchOutput& out, std::string_view id) {
    for (const auto& d : out.compDiags) {
        if (d.id == id) return &d;
    }
    return nullptr;
}

std::expected<Lm3914Result, std::string> solveProyecto1Lm3914(const lab::LabBenchState& st,
                                                              const lab::LabBenchOutput& out) {
    // Proyecto 1 es una práctica sobre el circuito resuelto. Ni el valor
    // programado en la fuente ni una sonda ajena sustituyen las patillas de U1.
    if (!out.ok || !out.dc.ok || !out.dc.converged || !st.psu.on || st.psu.mode != 0 ||
        !st.psu.ch2On || !out.psuCh2Connected || !st.externalPinVoltages.empty() ||
        (st.genPower && (st.gen.on || st.gen2.on)))
        return std::unexpected("Se requiere un punto DC independiente con CH2 conectado.");

    std::set<std::string> ids, occupied;
    // Las puntas pueden tocar una patilla expuesta; no son otro terminal insertado.
    auto contact = [&](const std::string& ep, bool probe = false) {
        bool rail{}; int col{}, row{};
        return breadboard::verify_detail::decode(ep, rail, col, row) && (probe || occupied.insert(ep).second);
    };
    bool ch1Wired = false;
    auto wireEnd = [&](const std::string& ep) {
        if (ep == "PSU_POS" || ep == "PSU_NEG" || ep == "PSU_CH1_POS" || ep == "PSU_CH1_NEG") {
            ch1Wired = true;
            return true;
        }
        return ep == "PSU_CH2_POS" || ep == "PSU_CH2_NEG" || contact(ep);
    };
    for (const auto& w : st.wires)
        if (w.id.empty() || !ids.insert(w.id).second || !wireEnd(w.a) || !wireEnd(w.b))
            return std::unexpected("Cable duplicado, contacto inválido u orificio ocupado.");

    const lab::BenchComp *u = nullptr, *cap = nullptr, *bat = nullptr;
    for (const auto& c : st.comps) {
        if (c.id.empty() || !ids.insert(c.id).second || !contact(c.a) || !contact(c.b) ||
            !c.failure.empty() || !c.lifted.empty() || c.pinADisconnected || c.pinBDisconnected)
            return std::unexpected("Componente repetido, dañado, suelto o sin contacto.");
        if (c.kind == "LM3914" && !u && contact(c.c) && contact(c.d) && contact(c.e)) u = &c;
        else if (c.kind == "CP" && !cap) cap = &c;
        else if (c.kind == "BATTERY" && !bat) bat = &c;
        else if (c.kind != "R") return std::unexpected("Pieza incorrecta o duplicada.");
    }
    if (!u || !cap || st.comps.size() != (bat ? 6u : 5u) || u->nominal != 10. ||
        !std::isfinite(u->param2) || u->param2 < 0. || u->param2 > 1. ||
        !std::isfinite(cap->actual) || std::abs(cap->actual - 10e-6) > 2e-6 ||
        !std::isfinite(cap->ratingV) || cap->ratingV < 25.)
        return std::unexpected("Faltan LM3914 de 10 V, tres resistencias o desacoplo de 10 µF/25 V.");

    const lab::BoardNets nets(st);
    const auto gnd = nets.node(u->b), supply = nets.node(u->c), sig = nets.node(u->a);
    const auto ref = nets.node(u->d), adj = nets.node(u->e), drive = nets.node("PSU_CH2_POS");
    const std::set<std::string> roles{gnd, supply, sig, ref, adj, drive};
    if (roles.size() != 6 || gnd != nets.node("PSU_CH2_NEG") ||
        nets.node(cap->a) != supply || nets.node(cap->b) != gnd)
        return std::unexpected("Revisar cortos, tierra común y polaridad de C_DEC.");
    for (const auto& w : st.wires)
        if (!roles.contains(nets.node(w.a)))
            return std::unexpected("Cable ajeno a la red del proyecto.");
    if (bat) {
        if (ch1Wired || st.psu.ch1On || out.psuCh1Connected || nets.node(bat->a) != supply ||
            nets.node(bat->b) != gnd || !std::isfinite(bat->nominal) || bat->nominal <= 0. ||
            !std::isfinite(bat->ratingA) || bat->ratingA <= .05 ||
            !std::isfinite(bat->param2) || bat->param2 <= 1e-3)
            return std::unexpected("Verificar batería, polaridad y desconexión de CH1.");
    } else if (!st.psu.ch1On || !out.psuCh1Connected || nets.node("PSU_CH1_POS") != supply ||
               nets.node("PSU_CH1_NEG") != gnd) {
        return std::unexpected("CH1 no alimenta V+ y GND del LM3914.");
    }

    // Identificar cada resistencia por la red, no por su etiqueta ni orientación.
    Lm3914Config cfg = kDefaultConfig;
    cfg.r1Ohms = cfg.r2Ohms = cfg.inputSeriesResistanceOhms = 0.;
    for (const auto& c : st.comps) if (c.kind == "R") {
        const auto a = nets.node(c.a), b = nets.node(c.b);
        auto between = [&](const auto& x, const auto& y) {
            return (a == x && b == y) || (a == y && b == x);
        };
        if (!std::isfinite(c.actual) || c.actual <= 0.)
            return std::unexpected("Resistencia sin valor real positivo.");
        if (between(ref, adj)) cfg.r1Ohms = c.actual;
        else if (between(adj, gnd)) cfg.r2Ohms = c.actual;
        else if (between(drive, sig)) cfg.inputSeriesResistanceOhms = c.actual;
    }
    if (cfg.r1Ohms == 0. || cfg.r2Ohms == 0. || std::abs(cfg.inputSeriesResistanceOhms - 39000.) > 1950.)
        return std::unexpected("Verificar R1, R2 y la protección de 39 kΩ en serie con SIG.");

    // No usar Solution::V aquí: una incógnita no reportada no equivale a 0 V.
    auto dc = [&](const std::string& key) {
        const auto it = out.dc.nodeV.find(key);
        return it == out.dc.nodeV.end() ? kQuietNaN : it->second;
    };
    auto close = [](double x, double y, double tol) {
        return std::isfinite(x) && std::isfinite(y) && std::abs(x - y) <= tol;
    };
    cfg.supplyVoltage = dc(supply) - dc(gnd);
    cfg.inputVoltage = dc(sig) - dc(gnd);
    const double vin = dc(drive) - dc(gnd);
    if (bat) {
        if (!close(dc(bat->id + "_BINT") - dc(gnd), bat->nominal, .001) ||
            !std::isfinite(cfg.supplyVoltage) || cfg.supplyVoltage <= 0. ||
            cfg.supplyVoltage > bat->nominal + .001)
            return std::unexpected("Sin punto DC válido de la batería bajo carga.");
    } else if (!close(cfg.supplyVoltage, out.psuVout, .001) ||
               !close(cfg.supplyVoltage, st.psu.voltage, .05)) {
        return std::unexpected("V+ no concuerda con la fuente conectada.");
    }
    if (!close(vin, out.psuCh2Vout, .001) || !close(vin, st.psu.ch2Voltage, .05) ||
        !close(cfg.inputVoltage, vin * 1e7 / (1e7 + cfg.inputSeriesResistanceOhms), .005))
        return std::unexpected("Falta la medida DC en CH2 o en SIG tras la protección y los 10 MΩ de entrada.");
    if (st.dmm.mode != "DCV" || st.dmm.lowJack || st.dmm.hold || st.dmm.rel ||
        !out.dmmConnected || out.dmmMain.overload || out.jackMismatch ||
        !contact(st.dmm.probeR, true) || !contact(st.dmm.probeB, true) ||
        nets.node(st.dmm.probeR) != drive || nets.node(st.dmm.probeB) != gnd ||
        !close(out.dmmMain.value, vin, .05))
        return std::unexpected("Comprobar las dos puntas del GDM en DCV sobre CH2.");

    // La referencia y la carga LED son cálculos del macromodelo, no nodos
    // estampados. El modo de divisor conserva R2; Project10V la recalibraría.
    cfg.scaleMode = ScaleMode::Ti5V21;
    cfg.displayMode = u->param2 >= .5 ? DisplayMode::Bar : DisplayMode::Dot;
    cfg.capacitorMicrofarads = cap->actual * 1e6;
    cfg.ambientCelsius = st.sensorC;
    cfg.sourceResistanceOhms = bat ? bat->param2 : .05; // stampBenchGpe: PSU_CH1_RS
    auto result = solveLm3914DcOperatingPoint(cfg);
    if (result && result->supplyValid) {
        // El MNA estampa U1_SUP, no los sumideros LED. Rechazar al menos
        // una fuente incapaz de cubrir la suma; no simular un punto CC ficticio.
        const double limit = bat ? bat->ratingA : st.psu.ilimit;
        const double demand = cfg.supplyVoltage / 1500. + result->litCount * result->ledCurrentAmps;
        if (!std::isfinite(limit) || limit < demand)
            return std::unexpected("Límite de la fuente inferior a la carga del macromodelo.");
    }
    return result;
}

bool singleP2(std::string_view id) {
    return id == "lab2_single_dci" || id == "lab2_single_dcv";
}
bool dividerP7(std::string_view id) {
    return id == "lab7_divider_400" || id == "lab7_divider_800";
}

// Compare the electrical partition, not the printed breadboard coordinates.
// Equivalent jumpers and reversals of non-polar parts must not change a grade.
// A bridge, a lifted pin or a probe on another net must not pass by coincidence.
bool matchesGuide(const std::string& labId, const lab::LabBenchState& st,
                  bool observeP9Burn = false) {
    auto ref = makeTecLabBench(labId);
    if (!ref) return false;
    const auto& d2 = st.dmm2;
    const bool p9Series = labId == "lab9_led_fuse_protection" && d2.installed &&
                          (!d2.probeR.empty() || !d2.probeB.empty());
    if (p9Series) {
        const auto liveProbe = [](const std::string& mode, const std::string& tip, const std::string& gnd) {
            return mode != "off" && (!tip.empty() || !gnd.empty());
        };
        if (d2.fuseOpen || d2.probeR.empty() || d2.probeB.empty() ||
            !lab::validDmm2Endpoint(d2.probeR) || !lab::validDmm2Endpoint(d2.probeB) ||
            st.comps.size() != ref->comps.size() || st.psu.mode != 0 || st.psu.ch2On ||
            st.psu.rippleVrms != 0. || (st.genPower && (st.gen.on || st.gen2.on)) ||
            !st.externalPinVoltages.empty() || !st.externalPinResistances.empty() ||
            st.dmm.mode != "DCV" || st.dmm.lowJack || st.dmm.rel || st.dmm.hold ||
            liveProbe(st.scope.probe1, st.scope.tip1, st.scope.gnd1) ||
            liveProbe(st.scope.probe2, st.scope.tip2, st.scope.gnd2)) return false;
        // GDM 2 replaces W6 with a resistive branch. Do not short its two nodes
        // in the reference as if the instrument were an ideal board jumper.
        if (std::erase_if(ref->wires, [](const BenchWire& w) { return w.id == "W6"; }) != 1u)
            return false;
    }
    // Fig. 3 has a single load and one independent source. Checking just the
    // expected R1 would miss a parallel bypass, even with stale "good" readings.
    if (labId == "lab1_ohm_dci" &&
        (st.comps.size() != ref->comps.size() || st.psu.mode != 0 ||
         (st.genPower && (st.gen.on || st.gen2.on)) || !st.externalPinVoltages.empty())) return false;
    if (labId=="lab3_kcl_parallel" &&
        (st.comps.size()!=ref->comps.size() || st.psu.mode!=0 || st.psu.ch2On ||
         (st.genPower && (st.gen.on || st.gen2.on)) ||
         !st.externalPinVoltages.empty() || st.dmm.mode!="DCV" || st.dmm.lowJack ||
         st.dmm.hold || st.dmm.rel)) return false;
    if (singleP2(labId)) {
        // Guía 2: la misma resistencia, no un divisor, en las dos mediciones.
        constexpr double values[]{1000,2000,3000,4700,5100,10000,20000,33000,47000,200000,1000000};
        const auto* r = findCompById(st, "R1");
        if (!r || st.comps.size() != 1 || !std::ranges::any_of(values,
            [&](double x){ return x == r->nominal; }) || r->actual != r->nominal ||
            st.psu.voltage != 10. || st.psu.mode != 0 || st.psu.ch2On || st.genPower ||
            st.dmm.mode != ref->dmm.mode || st.dmm.lowJack != ref->dmm.lowJack ||
            st.dmm.rel || st.dmm.hold || (st.dmm.lowJack && st.dmm.fuseOpen)) return false;
        ref->comps.front().nominal = r->nominal;
    }
    if (dividerP7(labId) || labId == "lab7_xy_guide") {
        // No sustituir los 10 Vpp que pide la guía por una consigna de generador.
        const auto& sc = st.scope;
        const auto openVpp = st.gen.vpp * (st.gen.load50 ? 2. : 1.);
        if (st.comps.size() != ref->comps.size() || st.psu.on || st.gen2.on ||
            st.gen.offset != 0. || openVpp != 20. || !sc.run || !sc.ch1On || !sc.ch2On ||
            sc.probe1 != "10x" || sc.probe2 != "10x" || sc.screenAttn1 != 10 ||
            sc.screenAttn2 != 10 || sc.offset1Div != 0. || sc.offset2Div != 0. ||
            sc.mathMode != 0 || sc.vdiv1 != ref->scope.vdiv1 ||
            sc.vdiv2 != ref->scope.vdiv2 || !(sc.sdiv * 10. * st.gen.freq >= 2. - 1e-9))
            return false;
        for (const auto& c : st.comps)
            if ((c.kind == "R" || c.kind == "POT") && c.actual != c.nominal) return false;
        if (dividerP7(labId)) {
            const auto* p = findCompById(st, "P1");
            if (!p || !std::isfinite(p->potPos) || p->potPos < 0. || p->potPos > 1. ||
                (labId == "lab7_divider_400" ? p->potPos <= .5 : p->potPos >= .5)) return false;
        }
    }
    const lab::BoardNets planned(*ref), built(st);
    using Nets = std::map<std::string, std::string>;
    Nets anchors;
    auto tie = [&](Nets& nets, const std::string& pin, const std::string& actual) {
        if (pin.empty()) return true;
        if (actual.empty()) return false;
        const auto a = planned.node(pin), b = built.node(actual);
        if (const auto it = nets.find(a); it != nets.end()) return it->second == b;
        for (const auto& [_, occupied] : nets) if (occupied == b) return false;
        nets.emplace(a, b);
        return true;
    };
    if (ref->psu.on && (!st.psu.on || !st.psu.ch1On ||
        !tie(anchors, "PSU_POS", "PSU_POS") || !tie(anchors, "PSU_NEG", "PSU_NEG"))) return false;
    if (ref->gen.on && (!st.genPower || !st.gen.on || st.gen.wave != ref->gen.wave ||
        std::fabs(st.gen.freq - ref->gen.freq) > 1e-5 || !std::isfinite(st.gen.freq) ||
        !tie(anchors, "GEN_OUT", "GEN_OUT") || !tie(anchors, "GEN_GND", "GEN_GND"))) return false;
    const auto& expected = ref->scope;
    const auto& measured = st.scope;
    if (!tie(anchors, expected.tip1, measured.tip1) || !tie(anchors, expected.gnd1, measured.gnd1) ||
        !tie(anchors, expected.tip2, measured.tip2) || !tie(anchors, expected.gnd2, measured.gnd2) ||
        !tie(anchors, ref->dmm.probeR, st.dmm.probeR) || !tie(anchors, ref->dmm.probeB, st.dmm.probeB))
        return false;
    if (p9Series && (!tie(anchors, "H:2:17", d2.probeR) || !tie(anchors, "H:7:23", d2.probeB)))
        return false;
    if (expected.ch1On && (expected.earthIsolated != measured.earthIsolated ||
        measured.coupling1 != expected.coupling1 || measured.coupling2 != expected.coupling2 ||
        measured.invert1 != expected.invert1 || measured.invert2 != expected.invert2 ||
        measured.xyMode != expected.xyMode)) return false;
    if (expected.mathMode && (measured.mathMode != expected.mathMode ||
        measured.mathA != 1 || measured.mathB != 2 || measured.vdiv1 != 5.0 ||
        measured.vdiv2 != 5.0 || !(measured.sdiv * 10.0 * st.gen.freq >= 2.0 - 1e-9))) return false;
    if (labId == "lab9_scope_divider" && (measured.trigMode != 1 ||
        measured.sdiv != 0.001 || measured.vdiv2 != 2.0)) return false;
    // At most eight parts in these figures. Try both orientations only where
    // the external nets do not determine a unique one (e.g. S1 and F1).
    auto match = [&](auto&& self, std::size_t i, const Nets& nets) -> bool {
        if (i == ref->comps.size()) return true;
        const auto& c = ref->comps[i];
        const auto* a = findCompById(st, c.id);
        if (!a) return false;
        const bool observedBurn = observeP9Burn && p9Series && c.id == "LED_BLUE" &&
            a->ratedPowerW == kP9LedDamageRatingW && a->failure == "led_burned";
        if (c.kind != a->kind || (!a->failure.empty() && !observedBurn) || a->pinADisconnected ||
            a->pinBDisconnected || !a->lifted.empty() || c.nominal != a->nominal ||
            (!c.subtype.empty() && c.subtype != a->subtype)) return false;
        if (c.kind == "SW" && (c.param2 >= 0.5) != (a->param2 >= 0.5)) return false;
        if (c.kind == "FUSE" && c.ratingA != a->ratingA) return false;
        if (c.kind == "CP" && a->ratingV != c.ratingV) return false;
        if (c.kind == "LED") {
            if (a->ledHex != c.ledHex) return false;
            const bool p9OpticalStage = labId == "lab9_led_fuse_protection" &&
                a->ratedPowerW == kP9LedLearningRatingW &&
                (a->ledOnCurrentA == 0.0 || a->ledOnCurrentA == kP9LedOnCurrentA);
            if (a->ratedPowerW != c.ratedPowerW && !p9OpticalStage) return false;
        }
        if (c.kind == "R" && c.id == "RL" && c.ratedPowerW != a->ratedPowerW) return false;
        const bool reversible = c.kind == "R" || c.kind == "C" || c.kind == "SW" || c.kind == "FUSE";
        for (int flip = 0; flip <= int(reversible); ++flip) {
            auto next = nets;
            if (tie(next, c.a, flip ? a->b : a->a) && tie(next, c.b, flip ? a->a : a->b) &&
                tie(next, c.c, a->c) && self(self, i + 1, next)) return true;
        }
        return false;
    };
    return match(match, 0, anchors);
}

// One live observation of Fig. 1. It does not certify a captured worksheet or chronology.
struct TecP9LedObservation {
    double cursorPct = 0.;
    double onCurrentA = 0.;
    double ratedPowerW = 0.;
    double gdm1Volts = 0.;      // between the two board contacts, not a failed LED's internal junction
    double gdm2Amps = 0.;       // actual panel, rounded by the auxiliary instrument
    double gdm2RawAmps = 0.;    // shunt reading used for the KCL validation
    double ledAmps = 0.;
    double ledPowerW = 0.;
    bool emitting = false;
    bool ledOpen = false;
};

static std::optional<TecP9LedObservation> observeP9Led(const std::string& id,
                                                      const LabBenchState& st,
                                                      const LabBenchOutput& out) {
    if (!out.ok || !out.dc.ok || !out.dc.converged || !out.dmmConnected || !out.dmm2Connected ||
        out.jackMismatch || out.dmmMain.overload || out.dmm2Main.overload ||
        !st.dmm2.installed || st.dmm2.probeR.empty() || st.dmm2.probeB.empty() ||
        !matchesGuide(id, st, true)) return std::nullopt;
    const auto* led = findCompById(st, "LED_BLUE");
    const auto* pin = findDiagById(out, "LED_BLUE");
    const auto* pot = findCompById(st, "P1");
    if (!led || !pin || !pot || !std::isfinite(pot->potPos) || pot->potPos < 0. || pot->potPos > 1. ||
        !BenchComp::validLedOnCurrent(led->ledOnCurrentA) ||
        !std::isfinite(pin->ledLight) || !std::isfinite(pin->thermal.powerW) ||
        !std::isfinite(out.dmmMain.value) || !std::isfinite(out.dmm2Main.value) ||
        !std::isfinite(out.dmm2RawA) ||
        pin->openBranch != (led->failure == "led_burned"))
        return std::nullopt;

    const auto vProbe = out.dc.currents.find("DMM_RIN");
    const auto inSeries = out.dc.currents.find("DMM_AUX_BURDEN");
    if (vProbe == out.dc.currents.end() || inSeries == out.dc.currents.end() ||
        !std::isfinite(vProbe->second) || !std::isfinite(inSeries->second)) return std::nullopt;
    const double ledA = pin->openBranch ? 0. : pin->currentA;
    // The voltmeter bypasses a tiny current even when the LED branch is open.
    // Verify the raw currents, not the three-decimal milliamp display.
    const double branchA = ledA + vProbe->second;
    const double allowed = 1.e-8 + 1.e-4 * std::abs(inSeries->second);
    if (!std::isfinite(branchA) || out.dmm2RawA < 0. ||
        std::abs(out.dmm2RawA - branchA) > allowed ||
        std::abs(out.dmm2RawA - inSeries->second) > allowed) return std::nullopt;
    return TecP9LedObservation{.cursorPct=pot->potPos*100., .onCurrentA=led->ledOnCurrentA,
        .ratedPowerW=led->ratedPowerW, .gdm1Volts=out.dmmMain.value, .gdm2Amps=out.dmm2Main.value,
        .gdm2RawAmps=out.dmm2RawA, .ledAmps=ledA, .ledPowerW=pin->thermal.powerW,
        .emitting=pin->ledLight>0., .ledOpen=pin->openBranch};
}

// P3: express each passive current from the upper bus to the return.
// Swapping a resistor changes the raw sign, not the bus orientation.
std::optional<double> p3BusCurrent(const lab::LabBenchState& st, const lab::LabBenchOutput& out,
                                   std::string_view id) {
    const auto* c=findCompById(st,id);
    const auto* d=findDiagById(out,id);
    if (!c || !d || d->openBranch || !std::isfinite(d->currentA)) return std::nullopt;
    const lab::BoardNets nets(st);
    const auto hi=nets.node("PSU_POS"), lo=nets.node("PSU_NEG");
    if (hi==lo) return std::nullopt;
    if (nets.node(c->a)==hi && nets.node(c->b)==lo) return d->currentA;
    if (nets.node(c->a)==lo && nets.node(c->b)==hi) return -d->currentA;
    return std::nullopt;
}

std::optional<double> extractMetric(std::string_view labId, const std::string& metricId,
                                    const lab::LabBenchState& st,
                                    const lab::LabBenchOutput& out,
                                    const std::optional<std::expected<Lm3914Result, std::string>>& lmRes) {
    // 1. DMM metrics
    if (metricId.starts_with("dmm.")) {
        const auto& d = st.dmm;
        if (!out.dmmConnected || out.dmmMain.overload || out.jackMismatch ||
            d.probeR.empty() || d.probeB.empty() || d.rel) return std::nullopt;
        if (metricId == "dmm.dcv_v" && d.mode == "DCV" && !d.lowJack) return out.dmmMain.value;
        if (metricId == "dmm.acv_v" && d.mode == "ACV" && !d.lowJack) return out.dmmMain.value;
        if (metricId == "dmm.dci_ma" && d.mode == "DCI" && d.lowJack && !d.fuseOpen)
            return out.dmmMain.value * 1000.0;
        if (metricId == "dmm.aci_ma" && d.mode == "ACI" && d.lowJack && !d.fuseOpen)
            return out.dmmMain.value * 1000.0;
        if (metricId == "dmm.single_error_pct" || metricId == "dmm.single_burden_pct") {
            const auto* r = findCompById(st, "R1");
            if (!r || d.mode != "DCI" || !d.lowJack || d.fuseOpen || d.hold ||
                !(r->actual > 0.) || !std::isfinite(r->actual)) return std::nullopt;
            const auto i = out.dc.currents.find("DMM_BURDEN");
            if (i == out.dc.currents.end() || !(i->second > 0.)) return std::nullopt;
            if (metricId == "dmm.single_error_pct")
                return 100. * (out.dmmMain.value / i->second - 1.);
            // No elegir el shunt del sello desde el rótulo AUTO. Confrontar la
            // corriente de rama no redondeada con R1, V en bornes y dicho rótulo.
            if (!(out.psuVout > 0.) || !(out.dmmMain.shuntOhms > 0.)) return std::nullopt;
            return 100. * (i->second * (r->actual + out.dmmMain.shuntOhms) / out.psuVout - 1.);
        }
        if (metricId == "dmm.r2_error_ohm" && d.mode == "OHM" && !d.lowJack) {
            const auto* p = findCompById(st, "P1");
            const auto* sw = findCompById(st, "S1");
            if (!p || !sw || sw->param2 >= 0.5 || !std::isfinite(p->potPos) ||
                p->potPos < 0.0 || p->potPos > 1.0) return std::nullopt;
            // Guía 9, Fig. 1: x=0 corresponde al cursor abajo. El óhmetro
            // ve el tramo superior en serie con el inferior en paralelo con R3.
            const double lower = 1000.0 * p->potPos;
            const double req = 1000.0 - lower + lower * 100.0 / (lower + 100.0);
            return out.dmmMain.value - req;
        }
        return std::nullopt;
    }

    if (metricId == "p1.balance_counts") {
        const auto* r = findDiagById(out, "R1");
        const auto& d = st.dmm;
        if (!r || r->openBranch || !out.psuCh1Connected || !out.dmmConnected ||
            out.jackMismatch || out.dmmMain.overload || d.mode != "DCI" || !d.lowJack ||
            d.fuseOpen || d.hold || d.rel || !out.dc.ok || !out.dc.converged ||
            !out.tr.ok || !out.tr.final.converged) return std::nullopt;
        const double source = out.psuIout, meter = out.dmmMain.value;
        const double load = std::fabs(r->currentA); // R1 orientation is arbitrary, meter polarity is not.
        const double range = out.dmmMain.fullScale;
        if (!std::isfinite(source) || !std::isfinite(meter) || !std::isfinite(load) ||
            (range != .05 && range != .5)) return std::nullopt;
        const double resolution = range / 50000.; // GDM 50/500 mA: 1/10 uA per count
        return std::max({std::fabs(source-meter), std::fabs(source-load),
                         std::fabs(meter-load)}) / resolution;
    }
    // 2. PSU metrics
    if (metricId == "psu.ch1_v") {
        if (!out.psuConnected && !out.psuCh1Connected && out.psuVout == 0.0) return std::nullopt;
        return out.psuVout;
    }
    if (metricId == "psu.ch2_v") {
        if (!out.psuCh2Connected && out.psuCh2Vout == 0.0) return std::nullopt;
        return out.psuCh2Vout;
    }
    if (metricId == "psu.ch1_i_ma") {
        return out.psuIout * 1000.0;
    }

    // 3. Divider loading error (Lab 2)
    if (metricId == "div.load_err_pct") {
        if (out.hasDivisor && std::isfinite(out.divLoadErrPct)) {
            return out.divLoadErrPct;
        }
        const auto* r1c = findCompById(st, "R1");
        const auto* r2c = findCompById(st, "R2");
        if (!r1c || !r2c) return std::nullopt;
        const double r1 = r1c->actual > 0.0 ? r1c->actual : r1c->nominal;
        const double r2 = r2c->actual > 0.0 ? r2c->actual : r2c->nominal;
        const double vin = (out.psuVout > 0.0) ? out.psuVout : st.psu.voltage;
        if (r1 + r2 <= 0.0 || vin <= 0.0) return std::nullopt;
        const double vNoLoad = vin * r2 / (r1 + r2);
        double vMeas = kQuietNaN;
        if (const auto* d2 = findDiagById(out, "R2")) {
            vMeas = std::fabs(d2->voltageV);
        } else if (out.dmmConnected && !out.dmmMain.overload) {
            vMeas = std::fabs(out.dmmMain.value);
        }
        if (!std::isfinite(vMeas)) return std::nullopt;
        return (vNoLoad - vMeas) / vNoLoad * 100.0;
    }

    // 4. Kirchhoff sums (Lab 3)
    if (metricId == "kvl.R1_R2_R3_sum_v") {
        const auto* d1 = findDiagById(out, "R1");
        const auto* d2 = findDiagById(out, "R2");
        const auto* d3 = findDiagById(out, "R3");
        if (!d1 || !d2 || !d3) return std::nullopt;
        return d1->voltageV + d2->voltageV + d3->voltageV;
    }
    if (metricId == "kcl.R1_R2_R3_sum_ma" || metricId == "kcl.source_error_ua") {
        const auto i1=p3BusCurrent(st,out,"R1"), i2=p3BusCurrent(st,out,"R2"),
                   i3=p3BusCurrent(st,out,"R3");
        if (!i1 || !i2 || !i3) return std::nullopt;
        const double loads=*i1+*i2+*i3;
        if (metricId=="kcl.R1_R2_R3_sum_ma") return loads*1000.;
        // The DC voltmeter is a fourth branch. Compare the unrounded source
        // current with the three resistor currents AND the stamped input load.
        const auto probe=out.dc.currents.find("DMM_RIN");
        if (!out.dc.ok || !out.dc.converged || !out.tr.ok || !out.tr.final.ok ||
            !out.tr.final.converged || !out.psuCh1Connected || !out.dmmConnected ||
            out.jackMismatch || out.dmmMain.overload || probe==out.dc.currents.end() ||
            st.dmm.mode!="DCV" || st.dmm.lowJack || probe->second<0.) return std::nullopt;
        return std::abs(out.psuIout-loads-probe->second)*1.e6;
    }

    // 5. Component diagnostics: comp.<ID>.<field>
    if (metricId.rfind("comp.", 0) == 0) {
        const std::size_t dot2 = metricId.find('.', 5);
        if (dot2 == std::string::npos || dot2 <= 5 || dot2 + 1 >= metricId.size()) {
            return std::nullopt;
        }
        const std::string compId = metricId.substr(5, dot2 - 5);
        const std::string field = metricId.substr(dot2 + 1);
        const auto* diag = findDiagById(out, compId);
        const auto* comp = findCompById(st, compId);

        if (field == "abs_v") {
            if (!diag || diag->openBranch) return std::nullopt;
            return std::fabs(diag->voltageV);
        }
        if (field == "v") {
            if (!diag || diag->openBranch) return std::nullopt;
            return diag->voltageV;
        }
        if (field == "i_ma") {
            if (!diag || diag->openBranch) return std::nullopt;
            if (labId=="lab3_kcl_parallel") {
                const auto current=p3BusCurrent(st,out,compId);
                if (!current) return std::nullopt;
                return *current*1000.;
            }
            return diag->currentA * 1000.0;
        }
        if (field == "power_mw") {
            if (!diag || diag->openBranch) return std::nullopt;
            const double pw = diag->thermal.powerW > 0.0
                                  ? diag->thermal.powerW
                                  : std::fabs(diag->voltageV * diag->currentA);
            return pw * 1000.0;
        }
        if (field == "power_safe") {
            if (!diag || !comp) return std::nullopt;
            const double pw = diag->thermal.powerW > 0.0
                                  ? diag->thermal.powerW
                                  : std::fabs(diag->voltageV * diag->currentA);
            // The learner first checks LED emission at 100 mW nominal.
            // The legacy 10 mW snapshot keeps its original, stricter limit.
            const double limit = comp->ratedPowerW;
            const bool safe = comp->failure.empty() && !diag->openBranch &&
                              !diag->thermal.damaged && pw > 1e-5 && pw < limit &&
                              std::fabs(diag->voltageV * diag->currentA) < limit;
            return safe ? 1.0 : 0.0;
        }
        if (field == "intact") {
            if (!comp || !diag) return std::nullopt;
            return (comp->failure.empty() && !diag->openBranch && !diag->thermal.damaged) ? 1.0 : 0.0;
        }
        return std::nullopt;
    }

    // 6. Oscilloscope metrics
    const auto& sc = st.scope;
    const bool ch1 = sc.ch1On && out.ch1Connected && sc.probe1 != "off" &&
                     !sc.tip1.empty() && !sc.gnd1.empty() && sc.coupling1 != 2;
    const bool ch2 = sc.ch2On && out.ch2Connected && sc.probe2 != "off" &&
                     !sc.tip2.empty() && !sc.gnd2.empty() && sc.coupling2 != 2;
    if ((metricId.starts_with("scope.ch1_") && !ch1) ||
        (metricId.starts_with("scope.ch2_") && !ch2)) return std::nullopt;
    if (metricId == "scope.ch1_vpp") {
        return out.ch1Connected ? std::optional<double>(out.ch1Acq.stats.vpp) : std::nullopt;
    }
    if (metricId == "scope.ch1_mean") {
        return out.ch1Connected ? std::optional<double>(out.ch1Acq.stats.mean) : std::nullopt;
    }
    if (metricId == "scope.ch1_rms") {
        return out.ch1Connected ? std::optional<double>(out.ch1Acq.stats.rms) : std::nullopt;
    }
    if (metricId == "scope.ch1_vmax") {
        return out.ch1Connected ? std::optional<double>(out.ch1Acq.stats.vmax) : std::nullopt;
    }
    if (metricId == "scope.ch1_vmin") {
        return out.ch1Connected ? std::optional<double>(out.ch1Acq.stats.vmin) : std::nullopt;
    }
    if (metricId == "scope.ch1_freq_hz") {
        return (out.ch1Connected && out.ch1Acq.stats.freq > 0.0)
                   ? std::optional<double>(out.ch1Acq.stats.freq)
                   : std::nullopt;
    }
    if (metricId == "scope.ch1_rise_time_us") {
        return (out.ch1Connected && out.ch1Acq.stats.riseTime > 0.0)
                   ? std::optional<double>(out.ch1Acq.stats.riseTime * 1e6)
                   : std::nullopt;
    }
    if (metricId == "scope.ch2_vpp") {
        return out.ch2Connected ? std::optional<double>(out.ch2Acq.stats.vpp) : std::nullopt;
    }
    if (metricId == "scope.ch2_mean") {
        return out.ch2Connected ? std::optional<double>(out.ch2Acq.stats.mean) : std::nullopt;
    }
    if (metricId == "scope.ch2_rms") {
        return out.ch2Connected ? std::optional<double>(out.ch2Acq.stats.rms) : std::nullopt;
    }
    if (metricId == "scope.ch2_vmax_ma_1k" || metricId == "scope.ch2_vmin_ma_1k") {
        if (!out.ch2Connected) return std::nullopt;
        double rKOhm = 1.0;
        if (const auto* r1 = findCompById(st, "R1")) {
            const double val = r1->actual > 0.0 ? r1->actual : r1->nominal;
            if (val > 0.0) rKOhm = val / 1000.0;
        }
        const double v = (metricId == "scope.ch2_vmax_ma_1k") ? out.ch2Acq.stats.vmax
                                                              : out.ch2Acq.stats.vmin;
        return v / rKOhm;
    }
    if (metricId == "scope.ratio_ch2_ch1") {
        if (!ch1 || !ch2 || out.ch1Acq.stats.vpp <= 1e-6) {
            return std::nullopt;
        }
        return out.ch2Acq.stats.vpp / out.ch1Acq.stats.vpp;
    }
    if (metricId == "scope.divider_error_vpp") {
        const auto* p = findCompById(st, "R2");
        if (!ch1 || !ch2 || !p || !std::isfinite(p->potPos) ||
            p->potPos < 0 || p->potPos > 1) return std::nullopt;
        // Midpoint of the two equal resistors is the reference, not GEN_GND.
        return out.ch2Acq.stats.vpp - std::fabs(2 * p->potPos - 1) * out.ch1Acq.stats.vpp;
    }
    if (metricId == "scope.phase_abs_deg") {
        if (!ch1 || !ch2 || !out.phaseValid) return std::nullopt;
        return std::fabs(std::remainder(out.phase21Deg, 360.));
    }
    if (metricId == "scope.p7_divider_error_vpp") {
        const auto* p = findCompById(st, "P1");
        if (!ch1 || !ch2 || !p || !std::isfinite(p->potPos)) return std::nullopt;
        return out.ch2Acq.stats.vpp - std::fabs(2. * p->potPos - 1.) * out.ch1Acq.stats.vpp;
    }
    if (metricId == "scope.p7_xy_polarity") {
        if (!ch1 || !ch2 || !sc.xyMode || !sc.invert2 || sc.invert1 ||
            !sc.earthIsolated || out.xyPoints.size() < 64) return std::nullopt;
        bool blocking = false, conducting = false;
        for (const auto& [x,y] : out.xyPoints) {
            if (!std::isfinite(x) || !std::isfinite(y) || x > .15 || y < -.95) return 0.;
            blocking |= std::fabs(x) < .10 && y > 9.8 && y < 10.2;
            conducting |= x > -9.2 && x < -8.5 && y > -.87 && y < -.50;
        }
        return blocking && conducting ? 1. : 0.;
    }
    if (metricId == "scope.phase21_deg") {
        if (!ch1 || !ch2 || !out.phaseValid) return std::nullopt;
        return out.phase21Deg;
    }
    if (metricId == "scope.math_vpp") {
        // This target is in volts; do not award it for V², FFT or a stale trace.
        if (!ch1 || !ch2 || (sc.mathMode!=1 && sc.mathMode!=2) ||
            sc.mathA!=1 || sc.mathB!=2 || out.mathSamples.size()<2 ||
            !out.dc.ok || !out.dc.converged || !out.tr.ok ||
            !out.tr.final.ok || !out.tr.final.converged ||
            out.ch1Acq.aliased || out.ch2Acq.aliased || out.ch1Acq.clipped || out.ch2Acq.clipped ||
            sc.fftOn || sc.xyMode || sc.ch1CurrentProbe || sc.ch2CurrentProbe)
            return std::nullopt;
        // Do not substitute a previous acquisition's statistics. A valid
        // flat trace really measures 0 Vpp; an absent trace has no value.
        const auto& y=out.mathSamples;
        const auto& a=out.ch1Acq.samples;
        const auto& b=out.ch2Acq.samples;
        if (y.size()!=a.size() || y.size()!=b.size()) return std::nullopt;
        for (std::size_t i=0; i<y.size(); ++i) {
            const double v=sc.mathMode==1 ? a[i]-b[i] : a[i]+b[i];
            if (!std::isfinite(v) || !std::isfinite(y[i]) ||
                std::abs(v-y[i])>1.e-9*std::max(1.,std::abs(v))) return std::nullopt;
        }
        const auto [lo,hi]=std::minmax_element(y.begin(),y.end());
        return *hi-*lo;
    }
    if (metricId == "scope.xy_active") {
        const bool active = sc.xyMode && sc.earthIsolated && ch1 && ch2 && !sc.invert1 &&
                            (st.tecLabId != "lab7_xy_diode" || sc.invert2);
        return active ? 1.0 : 0.0;
    }

    // 7. LM3914 Proyecto 1 metrics
    if (metricId.rfind("lm3914.", 0) == 0) {
        if (!lmRes || !lmRes->has_value()) return std::nullopt;
        const Lm3914Result& r = lmRes->value();
        if (metricId == "lm3914.supply_valid") return r.supplyValid ? 1.0 : 0.0;
        if (!r.supplyValid) return std::nullopt; // Fuera del dominio de regulación del modelo.
        if (metricId == "lm3914.vref_v") return r.referenceVoltage;
        if (metricId == "lm3914.led_current_ma") return r.ledCurrentAmps * 1000.0;
        const bool litValid = (labId == "proyecto1_portatil_5v")
            ? (out.psuCh2Vout >= 0.0 && out.psuCh2Vout <= 5.55)
            : (std::abs(out.psuCh2Vout - 5.5) <= .05);
        if (metricId == "lm3914.lit_count" && litValid)
            return static_cast<double>(r.litCount);
        if (metricId == "lm3914.thermal_safe") return r.power.thermalSafe ? 1.0 : 0.0;
        return std::nullopt;
    }

    return std::nullopt;
}

std::vector<TecLabInfo> buildCatalog() {
    return {
        // 1. Lab 1
        TecLabInfo{
            .id = "lab1_ohm_dci",
            .labNumber = 1,
            .title = "Lab 1: Medición DCV, Resistencia y DCI (Ley de Ohm)",
            .pdfSource = "Instructivos/Laboratorio_1.pdf",
            .objectives = "Familiarizarse con el protoboard, la fuente GW Instek GPE-2323 y el "
                          "multímetro GDM-8341 para medir tensión DC, resistencia y corriente DCI "
                          "en serie verificando la Ley de Ohm y el efecto de la resistencia shunt.",
            .procedureSteps = {
                "Configurar la fuente GPE-2323 CH1 en 6.0 V con límite de corriente de 0.5 A.",
                "Montar R1 = 220 Ω en tiras eléctricas distintas del protoboard (H:4:6 a H:4:11).",
                "Abrir la rama positiva e insertar el multímetro GDM-8341 en modo DCI (borne mA, "
                "shunt 1 Ω) en serie entre H:1:1 y H:1:6.",
                "Registrar I = 6 V / (220 Ω + 1 Ω) ≈ 27.15 mA y V_R1 ≈ 5.973 V; repetir barrido "
                "de 2 V a 12 V para comprobar linealidad."
            },
            .targets = {
                {"dmm.dci_ma", "Corriente DCI en serie (con shunt 1 Ω)", 27.1493, 2.0, 0.2, "mA"},
                {"comp.R1.abs_v", "Magnitud de la tensión en R1 (220 Ω)", 5.9729, 2.0, 0.05, "V"},
                {"psu.ch1_v", "Tensión de salida PSU CH1", 6.0, 1.0, 0.05, "V"},
                {"guide.wiring", "Fig. 3: una carga y amperímetro en serie en la rama positiva", 1., 0., 0., "bool"},
                {"p1.balance_counts", "Diferencia máxima de corriente entre CH1, GDM y R1", 0., 0., 1., "cuentas"}
            }
        },

        // Guía 2, página 2: un circuito con dos posiciones del multímetro.
        TecLabInfo{
            .id = "lab2_single_dci",
            .labNumber = 2,
            .title = "Lab 2 · Fig. 1 · Corriente en serie",
            .pdfSource = "Instructivos/Laboratorio_2.pdf",
            .objectives = "Contrastar I = 10 V / R con lo indicado por el DMM y su carga en serie.",
            .procedureSteps = {
                "Iniciar con R1 = 1 kΩ. El generador de funciones no interviene; GPE CH1 = 10 V.",
                "Conectar el borne mA al positivo y COM a R1. El otro extremo vuelve al negativo.",
                "Repetir con 2; 3; 4,7; 5,1; 10; 20; 33; 47; 200 y 1000 kΩ. Registrar I en mA.",
                "Separar la caída en el shunt del error de lectura. Una discrepancia de AUTO no es un fallo del estudiante."
            },
            .targets = {
                {"guide.wiring", "Fig. 1: circuito y amperímetro en serie", 1., 0., 0., "bool"},
                {"psu.ch1_v", "Tensión de salida", 10., 0., .005, "V"},
                {"dmm.single_error_pct", "Indicación frente a la corriente de la rama", 0., 0., .1, "%"},
                {"dmm.single_burden_pct", "Coherencia del shunt informado con V e I", 0., 0., .002, "%"}
            }
        },
        TecLabInfo{
            .id = "lab2_single_dcv",
            .labNumber = 2,
            .title = "Lab 2 · Fig. 2 · Tensión en paralelo",
            .pdfSource = "Instructivos/Laboratorio_2.pdf",
            .objectives = "Cambiar únicamente la conexión del medidor en el circuito de la Fig. 1.",
            .procedureSteps = {
                "Con la salida virtual apagada, sustituir el DMM en serie por W3; conservar la misma R1.",
                "Poner DCV, borne V en R1 superior, COM en retorno. Reactivar GPE CH1 a 10 V.",
                "Medir la tensión en V para cada una de las once resistencias de la Fig. 1."
            },
            .targets = {
                {"guide.wiring", "Fig. 2: voltímetro en paralelo con R1", 1., 0., 0., "bool"},
                {"psu.ch1_v", "Tensión de salida", 10., 0., .005, "V"},
                {"dmm.dcv_v", "Tensión en R1", 10., 0., .005, "V"}
            }
        },

        // 2. Lab 2
        TecLabInfo{
            .id = "lab2_resistors_loading",
            .labNumber = 2,
            .title = "Lab 2 · Complemento: código de colores, tolerancias y carga del DMM",
            .pdfSource = "Instructivos/Laboratorio_2.pdf",
            .objectives = "Identificar resistencias por código de colores, evaluar tolerancias y "
                          "cuantificar el efecto de carga de la impedancia de entrada de 10 MΩ "
                          "del multímetro GDM-8341 sobre un divisor resistivo de alta impedancia.",
            .procedureSteps = {
                "Configurar PSU CH1 en 10.0 V y armar un divisor de tensión con R1 = 1 MΩ y R2 = 1 MΩ.",
                "Calcular la tensión ideal sin carga en R2: V_ideal = 5.000 V.",
                "Conectar el multímetro GDM-8341 en modo DCV (Rin = 10 MΩ) en paralelo a R2.",
                "Confirmar V_R2 = 10 × (1 MΩ || 10 MΩ) / (1 MΩ + 1 MΩ || 10 MΩ) = 4.7619 V y "
                "verificar el error por carga del 4.76%."
            },
            .targets = {
                {"dmm.dcv_v", "Tensión medida por DMM en R2 (Rin = 10 MΩ)", 4.7619, 1.5, 0.03, "V"},
                {"comp.R2.v", "Tensión nodal V_R2 bajo carga del DMM", 4.7619, 1.5, 0.03, "V"},
                {"div.load_err_pct", "Error por efecto de carga del DMM", 4.7619, 5.0, 0.25, "%"}
            }
        },

        // 3. Lab 3 Parte A
        TecLabInfo{
            .id = "lab3_kvl_kcl_series",
            .labNumber = 3,
            .title = "Lab 3 (Parte A): LKV en circuito serie",
            .pdfSource = "Instructivos/Laboratorio_3.pdf",
            .objectives = "Armar un circuito serie de tres resistores en protoboard y comprobar "
                          "experimentalmente la Ley de Tensiones de Kirchhoff (LKV) y la unicidad "
                          "de la corriente de malla.",
            .procedureSteps = {
                "Configurar PSU CH1 en 10.0 V y conectar R1 = 1 kΩ, R2 = 2.2 kΩ y R3 = 5 kΩ en serie.",
                "Verificar resistencia equivalente R_tot = 8.2 kΩ y corriente I = 1.2195 mA.",
                "Medir VR1 = 1.2195 V, VR2 = 2.6829 V y VR3 = 6.0976 V con el GDM-8341 en DCV.",
                "Comprobar que VR1 + VR2 + VR3 = 10.000 V (LKV)."
            },
            .targets = {
                {"comp.R1.i_ma", "Corriente de malla serie I", 1.2195, 2.0, 0.03, "mA"},
                {"comp.R1.v", "Tensión VR1 (1 kΩ)", 1.2195, 2.0, 0.03, "V"},
                {"comp.R2.v", "Tensión VR2 (2.2 kΩ)", 2.6829, 2.0, 0.05, "V"},
                {"comp.R3.v", "Tensión VR3 (5 kΩ)", 6.0976, 2.0, 0.08, "V"},
                {"kvl.R1_R2_R3_sum_v", "Suma LKV (VR1 + VR2 + VR3)", 10.0, 1.0, 0.05, "V"}
            }
        },

        // 4. Lab 3 Parte B
        TecLabInfo{
            .id = "lab3_kcl_parallel",
            .labNumber = 3,
            .title = "Lab 3 (Parte B): LKC en circuito paralelo",
            .pdfSource = "Instructivos/Laboratorio_3.pdf",
            .objectives = "Montar un circuito paralelo de tres ramas resistivas y comprobar "
                          "la Ley de Corrientes de Kirchhoff (LKC) y la igualdad de tensión nodal.",
            .procedureSteps = {
                "Configurar PSU CH1 en 10.0 V entre el bus superior y el bus de retorno.",
                "Conectar R1 = 1 kΩ, R2 = 2.2 kΩ y R3 = 5 kΩ en paralelo entre los mismos nodos.",
                "Medir las corrientes de rama: I1 = 10.000 mA, I2 = 4.545 mA e I3 = 2.000 mA.",
                "Comparar la suma ideal I1 + I2 + I3 = 16.545 mA con la lectura cargada. "
                "En el montaje, I_CH1 = I1 + I2 + I3 + I_voltímetro."
            },
            .targets = {
                {"comp.R1.i_ma", "Corriente rama I1 (1 kΩ)", 10.0, 2.0, 0.1, "mA"},
                {"comp.R2.i_ma", "Corriente rama I2 (2.2 kΩ)", 4.5455, 2.0, 0.08, "mA"},
                {"comp.R3.i_ma", "Corriente rama I3 (5 kΩ)", 2.0, 2.0, 0.05, "mA"},
                {"kcl.R1_R2_R3_sum_ma", "Suma de las tres cargas (I1 + I2 + I3)", 16.5455, 2.0, 0.15, "mA"},
                {"guide.wiring", "Tres resistencias y voltímetro en paralelo sobre CH1", 1., 0., 0., "bool"},
                // Numerical KCL floor (1 nA, as in gpeDcFeasible), not a meter
                // accuracy or a change to any of the four guide tolerances.
                {"kcl.source_error_ua", "Residuo numérico LKC: CH1 menos las tres cargas y el voltímetro",
                 0., 0., .001, "µA"}
            }
        },

        // 5. Lab 3 Fig. 7
        TecLabInfo{
            .id = "lab3_fault_ammeter",
            .labNumber = 3,
            .title = "Lab 3 (Fig. 7): Falla por amperímetro en paralelo",
            .pdfSource = "Instructivos/Laboratorio_3.pdf",
            .objectives = "Analizar la perturbación eléctrica al conectar erróneamente un amperímetro "
                          "(shunt de 1 Ω) en paralelo con un resistor de un circuito serie, "
                          "diagnosticando el cortocircuito parcial y el aumento de corriente.",
            .procedureSteps = {
                "Partir del circuito serie de Lab 3 Parte A (10 V, R1 = 1 kΩ, R2 = 2.2 kΩ, R3 = 5 kΩ).",
                "Conectar el GDM-8341 en modo DCI (borne mA, shunt 1 Ω) en paralelo sobre R1.",
                "Observar que el shunt cortocircuita R1 (VR1 ≈ 1.4 mV) y la corriente aumenta de "
                "1.2195 mA a ≈ 1.389 mA.",
                "Comparar con la conexión correcta en serie y evaluar el riesgo para el fusible mA."
            },
            .targets = {
                {"dmm.dci_ma", "Corriente medida por amperímetro en paralelo a R1", 1.3873, 2.5, 0.05, "mA"},
                {"comp.R1.v", "Tensión colapsada en R1 cortocircuitado por shunt", 0.0014, 25.0, 0.02, "V"},
                {"comp.R3.v", "Tensión elevada en R3 por cortocircuito de R1", 6.9435, 2.0, 0.1, "V"}
            }
        },

        // 6. Lab 4 Fig. 1
        TecLabInfo{
            .id = "lab4_wheatstone",
            .labNumber = 4,
            .title = "Lab 4 (Fig. 1): Puente de Wheatstone",
            .pdfSource = "Instructivos/Laboratorio_4.pdf",
            .objectives = "Armar y balancear un puente de Wheatstone ajustando un potenciómetro R4 "
                          "en configuración de reóstato hasta anular la diferencia de potencial V_AB.",
            .procedureSteps = {
                "Alimentar el puente con PSU CH1 = 10.0 V entre nodos superior e inferior.",
                "Montar R1 = 1 kΩ, R2 = 510 Ω (rama izquierda) y R3 = 1 kΩ, R4 = potenciómetro 1 kΩ "
                "(reóstato en 510 Ω, potPos = 0.51) en la rama derecha, con RL = 1 kΩ entre A y B.",
                "Conectar el GDM-8341 en modo DCV entre los nodos A y B para comprobar equilibrio V_AB ≈ 0 V.",
                "Verificar VR1 = VR3 = 6.6225 V y VR2 = VR4 = 3.3775 V."
            },
            .targets = {
                {"dmm.dcv_v", "Tensión de desbalance del puente V_AB", 0.0, 0.0, 0.05, "V"},
                {"comp.R1.v", "Tensión en R1 (1 kΩ)", 6.6225, 2.0, 0.05, "V"},
                {"comp.R2.v", "Tensión en R2 (510 Ω)", 3.3775, 2.0, 0.05, "V"},
                {"comp.RL.v", "Tensión en carga puente RL", 0.0, 0.0, 0.05, "V"}
            }
        },

        // 7. Lab 4 Fig. 2
        TecLabInfo{
            .id = "lab4_superposition",
            .labNumber = 4,
            .title = "Lab 4 (Fig. 2): Teorema de Superposición (2 Fuentes)",
            .pdfSource = "Instructivos/Laboratorio_4.pdf",
            .objectives = "Comprobar el teorema de superposición y el análisis nodal en un circuito "
                          "lineal excitado por dos fuentes DC independientes (GPE-2323 CH1 y CH2).",
            .procedureSteps = {
                "Configurar GPE-2323 en modo Independiente: CH1 = 5.0 V (Vin1) y CH2 = 10.0 V (Vin2), "
                "uniendo PSU_CH1_NEG y PSU_CH2_NEG en el nodo de referencia común.",
                "Montar R1 = 1 kΩ (CH1+ a Nodo A), R2 = 2.2 kΩ (Nodo A a GND), R3 = 5 kΩ (Nodo A a "
                "Nodo B) y R4 = 1 kΩ (Nodo B a CH2+).",
                "Medir las tensiones nodales V_A = 4.1121 V y V_B = 9.0187 V y los voltajes VR1..VR4.",
                "Verificar corrientes de rama Ia = 0.8879 mA, Ib = 1.8692 mA e Ic = -0.9813 mA "
                "cumpliendo Ia = Ib + Ic."
            },
            .targets = {
                {"comp.R1.v", "Tensión VR1 (superposición)", 0.8879, 2.0, 0.03, "V"},
                {"comp.R2.v", "Tensión VR2 = V_A (superposición)", 4.1121, 2.0, 0.05, "V"},
                {"comp.R3.v", "Tensión VR3 = V_A - V_B", -4.9065, 2.0, 0.06, "V"},
                {"comp.R4.v", "Tensión VR4 = V_B - Vin2", -0.9813, 2.0, 0.03, "V"},
                {"comp.R1.i_ma", "Corriente Ia (rama R1)", 0.8879, 2.0, 0.03, "mA"},
                {"comp.R2.i_ma", "Corriente Ib (rama R2)", 1.8692, 2.0, 0.04, "mA"},
                {"comp.R4.i_ma", "Corriente Ic (rama R3/R4)", -0.9813, 2.0, 0.03, "mA"}
            }
        },

        // 8. Lab 5
        TecLabInfo{
            .id = "lab5_ac_kvl_kcl",
            .labNumber = 5,
            .title = "Lab 5: Circuitos AC Senoidales (LKV/LKC y RMS)",
            .pdfSource = "Instructivos/Laboratorio_5.pdf",
            .objectives = "Utilizar el generador de señales Hantek HDG3000B para excitar una red "
                          "resistiva serie-paralelo con señal senoidal de 1 kHz, midiendo valores "
                          "RMS verdaderos y considerando la impedancia de salida de 50 Ω.",
            .procedureSteps = {
                "Configurar Hantek CH1 en onda senoidal de 1 kHz, 11.3137 Vpp (4.000 Vrms Hi-Z).",
                "Montar R1 = 1 kΩ en serie con el paralelo R2 = 1 kΩ || R3 = 2.2 kΩ (R_par = 687.5 Ω).",
                "Medir con GDM-8341 en modo ACV y osciloscopio GDS-1202B (sondas 10x) la tensión de "
                "entrada (3.885 Vrms debido a Rs = 50 Ω) y la tensión en R2||R3 (1.583 Vrms).",
                "Comprobar relación de divisor AC y conservación de LKV/LKC en régimen senoidal."
            },
            .targets = {
                {"scope.ch1_rms", "Tensión RMS de entrada (con Rs = 50 Ω del generador)", 3.8849, 3.5, 0.12, "Vrms"},
                {"dmm.acv_v", "Tensión RMS en nodo paralelo R2||R3 (DMM ACV)", 1.5827, 3.0, 0.06, "Vrms"},
                {"scope.ch2_rms", "Tensión RMS en R2||R3 (Osciloscopio CH2)", 1.5827, 4.0, 0.08, "Vrms"},
                {"scope.ch1_freq_hz", "Frecuencia de excitación senoidal", 1000.0, 2.0, 20.0, "Hz"}
            }
        },

        // 9. Lab 6
        TecLabInfo{
            .id = "lab6_scope_dc_ac_tr",
            .labNumber = 6,
            .title = "Lab 6: Osciloscopio GDS-1202B (Acoplamiento DC/AC y Tiempo de Subida)",
            .pdfSource = "Instructivos/Laboratorio_6.pdf",
            .objectives = "Dominar controles de acoplamiento DC/AC, base de tiempo, disparo y "
                          "cursores del osciloscopio digital GDS-1202B para caracterizar amplitud, "
                          "offset DC, frecuencia y tiempo de subida 10%–90%.",
            .procedureSteps = {
                "Configurar Hantek CH1 con onda triangular de 1 kHz, 4.0 Vpp y offset DC de +2.0 V.",
                "Conectar mediante BNC directo (1x, 14 pF) al canal CH1 del GDS-1202B en acoplamiento DC.",
                "Ajustar base de tiempo en 200 µs/div, escala vertical 1.0 V/div (offset -2 div) y "
                "activar cursores para medir Vpp = 4.0 V, media = +2.0 V y tr(10%–90%) = 400 µs.",
                "Alternar a acoplamiento AC para verificar la remoción del componente DC de +2.0 V."
            },
            .targets = {
                {"scope.ch1_vpp", "Amplitud pico-pico CH1 (onda triangular)", 4.0, 4.0, 0.15, "Vpp"},
                {"scope.ch1_mean", "Valor medio / offset DC CH1 (acoplamiento DC)", 2.0, 4.0, 0.1, "V"},
                {"scope.ch1_rise_time_us", "Tiempo de subida 10%-90% tr (0.8 * T/2)", 400.0, 5.0, 20.0, "us"},
                {"scope.ch1_freq_hz", "Frecuencia medida en CH1", 1000.0, 2.0, 20.0, "Hz"}
            }
        },

        TecLabInfo{
            .id = "lab7_divider_400",
            .labNumber = 7,
            .title = "Lab 7A · Fig. 1 · 400 mVpp en fase",
            .pdfSource = "Instructivos/Laboratorio_7.pdf",
            .objectives = "Ajustar el cursor de 1 kΩ respecto al punto medio de dos resistencias de 2 kΩ.",
            .procedureSteps = {
                "La guía cita osciloscopio y generador Agilent; se modelan GDS y Hantek. Salida senoidal 1 kHz, 0 V de offset.",
                "Ambas referencias virtuales en M, aisladas del retorno L. CH1 entre U y M y CH2 entre cursor y M.",
                "Primero apagar CH2. Usar DC y 0,5 ms/div para medir el periodo. Meta CH1: 10 Vpp medidos.",
                "Con 20 Vpp en Hi-Z y 50 Ω internos sobre 800 Ω, CH1 se limita a unos 9,41 Vpp. No inflar la consigna.",
                "Reactivar CH2, DC, 50 mV/div. Mover P1 hacia U desde el centro sin invertir la traza."
            },
            .targets = {
                {"guide.wiring", "Fig. 1: punto medio, cursor y referencias", 1., 0., 0., "bool"},
                {"scope.ch1_vpp", "CH1 solicitado por la guía", 10., 0., .10, "Vpp"},
                {"scope.ch2_vpp", "CH2 ajustado con P1", .4, 0., .015, "Vpp"},
                {"scope.ch1_freq_hz", "Frecuencia de la señal", 1000., 0., 10., "Hz"},
                {"scope.phase_abs_deg", "Desfase absoluto CH2 respecto a CH1", 0., 0., 2., "deg"},
                {"scope.p7_divider_error_vpp", "CH2 − |2x−1| × CH1", 0., 0., .015, "Vpp"}
            }
        },
        TecLabInfo{
            .id = "lab7_divider_800",
            .labNumber = 7,
            .title = "Lab 7A · Fig. 1 · 800 mVpp en contrafase",
            .pdfSource = "Instructivos/Laboratorio_7.pdf",
            .objectives = "Ajustar el cursor de 1 kΩ respecto al punto medio de dos resistencias de 2 kΩ.",
            .procedureSteps = {
                "La guía cita osciloscopio y generador Agilent; se modelan GDS y Hantek. Salida senoidal 1 kHz, 0 V de offset.",
                "Ambas referencias virtuales en M, aisladas del retorno L. CH1 entre U y M y CH2 entre cursor y M.",
                "Primero apagar CH2. Usar DC y 0,5 ms/div para medir el periodo. Meta CH1: 10 Vpp medidos.",
                "Con 20 Vpp en Hi-Z y 50 Ω internos sobre 800 Ω, CH1 se limita a unos 9,41 Vpp. No inflar la consigna.",
                "Reactivar CH2, DC, 100 mV/div. Mover P1 hacia L desde el centro sin invertir la traza."
            },
            .targets = {
                {"guide.wiring", "Fig. 1: punto medio, cursor y referencias", 1., 0., 0., "bool"},
                {"scope.ch1_vpp", "CH1 solicitado por la guía", 10., 0., .10, "Vpp"},
                {"scope.ch2_vpp", "CH2 ajustado con P1", .8, 0., .015, "Vpp"},
                {"scope.ch1_freq_hz", "Frecuencia de la señal", 1000., 0., 10., "Hz"},
                {"scope.phase_abs_deg", "Desfase absoluto CH2 respecto a CH1", 180., 0., 2., "deg"},
                {"scope.p7_divider_error_vpp", "CH2 − |2x−1| × CH1", 0., 0., .015, "Vpp"}
            }
        },
        TecLabInfo{
            .id = "lab7_xy_guide",
            .labNumber = 7,
            .title = "Lab 7B · Fig. 2 · XY con R1 arriba y ánodo abajo",
            .pdfSource = "Instructivos/Laboratorio_7.pdf",
            .objectives = "Reconocer la curva con el orden y las polaridades de la figura, sin permutar los ejes.",
            .procedureSteps = {
                "GDS y Hantek en lugar de Agilent. Senoidal de 100 Hz y 20 Vpp nominales en Hi-Z, no en carga.",
                "R1 = 1 kΩ de U a M. D1 de silicio: ánodo a L, cátodo a M. El 1N4148 es representativo.",
                "Referencias virtuales de ambas sondas en M, aisladas de L. CH1 U−M y CH2 L−M.",
                "Invertir solo CH2 y activar XY: X = −I_D × R1; Y = −V_D. Las dos coordenadas son tensiones."
            },
            .targets = {
                {"guide.wiring", "Fig. 2: R1 arriba, D1 abajo y retorno en M", 1., 0., 0., "bool"},
                {"scope.xy_active", "XY aislado y CH2 invertido", 1., 0., 0., "bool"},
                {"scope.p7_xy_polarity", "Pares X/Y en conducción y bloqueo", 1., 0., 0., "bool"},
                {"scope.ch1_freq_hz", "Frecuencia de excitación", 100., 0., 1., "Hz"}
            }
        },

        // 10. Lab 7 Parte B
        TecLabInfo{
            .id = "lab7_xy_diode",
            .labNumber = 7,
            .title = "Lab 7 · Complemento: trazador I–V convencional en modo XY",
            .pdfSource = "Instructivos/Laboratorio_7.pdf",
            .objectives = "Utilizar el modo XY, inversión de canal y aislamiento de referencia del "
                          "osciloscopio GDS-1202B para trazar la curva característica corriente-tensión "
                          "(I–V) de un diodo 1N4148 en polarización directa e inversa.",
            .procedureSteps = {
                "Configurar Hantek CH1 en onda senoidal de 100 Hz, 20 Vpp (0 V offset).",
                "Montar D1 (1N4148) en serie con R1 = 1 kΩ y activar aislamiento de tierra "
                "(transformador de aislamiento / sonda diferencial) para referenciar el osciloscopio "
                "en el punto medio D1–R1.",
                "Conectar CH1 sobre D1 (eje X = V_D) y CH2 sobre R1 con inversión activa "
                "(eje Y = V_R1 = I_D × 1 kΩ), habilitando el modo XY.",
                "Observar la rodilla directa V_D ≈ 0.65–0.75 V, corriente pico I_D ≈ 8.85 mA y "
                "bloqueo en polarización inversa (I_D ≈ 0 mA)."
            },
            .targets = {
                {"scope.ch1_vmax", "Tensión directa de rodilla del diodo V_D(max)", 0.70, 20.0, 0.15, "V"},
                {"scope.ch2_vmax_ma_1k", "Corriente directa pico I_D(max) = V_R1(max)/1k", 8.857, 8.0, 0.6, "mA"},
                {"scope.ch2_vmin_ma_1k", "Corriente inversa de bloqueo I_D(min)", 0.0, 0.0, 0.25, "mA"},
                {"scope.xy_active", "Modo XY y aislamiento de tierra activos", 1.0, 0.0, 0.01, "bool"}
            }
        },

        // 11. Lab 8
        TecLabInfo{
            .id = "lab8_rc_math",
            .labNumber = 8,
            .title = "Lab 8A (Fig. 1): RC a 10 kHz, CH1 − CH2",
            .pdfSource = "Instructivos/Laboratorio_8.pdf",
            .objectives = "Medir la respuesta en amplitud y desfase de un circuito RC serie a 10 kHz "
                          "y emplear la función matemática CH1 − CH2 del GDS-1202B para determinar "
                          "la tensión en el resistor sin generar lazos de tierra.",
            .procedureSteps = {
                "Guía 8, pp. 2, 4 y 6. Monte Rm = 1 kΩ en serie con C1 = 10 nF. Use un seno a 10 kHz. "
                "El objetivo en CH1 es 10 V pico (20 Vpp), no 10 Vpp. El generador entrega algo menos bajo carga.",
                "Conectar sondas 10x del GDS-1202B con ambas pinzas de tierra en GEN_GND: CH1 en "
                "la entrada del circuito y CH2 en el nodo del capacitor (V_C).",
                "Centre ambos canales en GND y vuelva a CA. Seleccione 5 V/div, 20 µs/div y Math = CH1 − CH2 para medir V_Rm.",
                "Mida dos ciclos (T = 100 µs cada uno), Vpp de ambos canales y frecuencia de CH1. "
                "Compare con la razón ideal |Vc/Vin| = 0,8467 y la fase −32,14°.",
                "Paso 4.6: active los cursores y elija Y: MATH. Coloque Y1 en el mínimo y Y2 en el máximo. "
                "Compare la diferencia en voltios con Vpp de Math. Guarde PNG y CSV; la estadística no prueba la posición de las líneas."
            },
            .targets = {
                {"guide.wiring", "Fig. 1: sondas, tierras, escalas, CA y resta CH1 − CH2", 1.0, 0.0, 0.0, "bool"},
                {"scope.ch1_vpp", "Entrada: 10 V pico con tolerancia por carga", 20.0, 2.5, 0.0, "Vpp"},
                {"scope.ratio_ch2_ch1", "Razón de amplitud |Vc / Vin| a 10 kHz", 0.8467, 3.5, 0.03, "V/V"},
                {"scope.phase21_deg", "Desfase φ(Vc − Vin)", -32.14, 8.0, 3.0, "deg"},
                {"scope.math_vpp", "Amplitud Math CH1−CH2 = V_Rm", 10.64, 5.0, 0.25, "Vpp"},
                {"scope.ch1_freq_hz", "Frecuencia de excitación RC", 10000.0, 2.0, 200.0, "Hz"}
            }
        },

        TecLabInfo{
            .id = "lab8_rc_math_b",
            .labNumber = 8,
            .title = "Lab 8B (Fig. 2): referencia central y CH1 + CH2 invertido",
            .pdfSource = "Instructivos/Laboratorio_8.pdf",
            .objectives = "Reconstruir la tensión de entrada como V_Rm + V_C con una referencia común en la unión RC.",
            .procedureSteps = {
                "Guía 8, pp. 2 y 5–7. Use el aislamiento virtual entre instrumentos. No desconecte tierra de protección.",
                "Referencia de ambas sondas en la unión Rm-C. Punta CH1 en la entrada y CH2 en el retorno del generador.",
                "A 10 kHz, ajuste el generador para leer 10 Vpp en CH1 (no en la entrada). Ambos canales en CA, "
                "5 V/div y dos ciclos como mínimo. Invierta solamente CH2 y sume CH1 + CH2.",
                "Compare con |Xc| = 1591,55 Ω. Para 10 Vpp en Rm se esperan 15,92 Vpp en C y 18,80 Vpp de entrada. Guarde PNG y CSV."
            },
            .targets = {
                {"guide.wiring", "Fig. 2: referencia RC, aislamiento virtual, CA, inversión CH2 y suma", 1.0, 0.0, 0.0, "bool"},
                {"scope.ch1_vpp", "Tensión en Rm", 10.0, 3.0, 0.0, "Vpp"},
                {"scope.ch2_vpp", "Tensión en C después de invertir CH2", 15.9155, 3.0, 0.0, "Vpp"},
                {"scope.phase21_deg", "Desfase de Vc respecto a Vr", -90.0, 0.0, 3.0, "deg"},
                {"scope.math_vpp", "Math: tensión de entrada reconstruida", 18.7964, 3.0, 0.0, "Vpp"},
                {"scope.ch1_freq_hz", "Frecuencia de excitación RC", 10000.0, 2.0, 0.0, "Hz"}
            }
        },

        TecLabInfo{
            .id = "lab9_pot_resistance",
            .labNumber = 9,
            .title = "Lab 9A (Fig. 1): barrido de resistencia, S1 abierto",
            .pdfSource = "Instructivos/Laboratorio_9.pdf",
            .objectives = "Obtener la tabla 2 con el óhmetro y explicar por qué la resistencia mínima no es cero.",
            .procedureSteps = {
                "Guía 9, pp. 2 y 5. Deje S1 abierto. Mida en Ω entre la salida de R1 y el retorno, no en el cursor.",
                "Mueva el cursor de R2 (P1) de 0 a 100 % en pasos de 10 %. Anote las once lecturas por separado.",
                "Si x es la fracción desde el retorno, R = 1000(1−x) + (1000x ∥ 100) Ω. "
                "Los extremos ideales son 1000 Ω y 90,91 Ω. La rúbrica evalúa solo el punto visible."
            },
            .targets = {
                {"guide.wiring", "S1 abierto; R3 entre cursor y retorno; óhmetro en los extremos de R2", 1.0, 0.0, 0.0, "bool"},
                {"dmm.r2_error_ohm", "Lectura menos resistencia ideal de esta posición", 0.0, 0.0, 0.12, "Ω"}
            }
        },

        // 12. Lab 9
        TecLabInfo{
            .id = "lab9_led_fuse_protection",
            .labNumber = 9,
            .title = "Lab 9 (Fig. 1): LED azul y fusible (evaluación parcial)",
            .pdfSource = "Instructivos/Laboratorio_9.pdf",
            .objectives = "Distinguir que un LED deje de emitir luz porque su corriente bajó del umbral "
                          "y que su rama quede abierta por daño al superar el límite de potencia.",
            .procedureSteps = {
                "Guía 9, pp. 2, 5–6. Use 12 V, F1 de 1 A y S1 cerrado para medir tensión. C1 = 10 µF entre el bus y el retorno.",
                "Después de R1 (1 kΩ), conecte en paralelo R2 (P1 de 1 kΩ), C2 de 1 µF y LED azul. "
                "R3 de 100 Ω va del cursor a tierra, no en serie con el LED.",
                "La plantilla histórica abre con el cursor al 70 % y potencia nominal de 10 mW. "
                "Para ensayar primero los incisos 5.7–5.10, use el LED sano con potencia nominal de 100 mW antes de mover el cursor.",
                "5.8: deje el voltímetro en paralelo y mida la corriente con un segundo instrumento en serie con la rama del LED. "
                "Si el GDM 2 está bien instalado, la evaluación adjunta una lectura simultánea de ambos equipos. "
                "Todavía debe anotar las mediciones de las tablas 3 y 4.",
                "5.9–5.10: ajuste el encendido a 4 mA. Con 100 mW nominales, baje el porcentaje de P1 hasta que "
                "el LED encienda. Luego suba un punto porcentual por vez y deténgase en el primer apagado. "
                "Que no emita luz no implica corriente cero. Registre las lecturas de la guía.",
                "5.11: conserve el punto registrado y cambie solo la potencia nominal a 10 mW; observe si se abre la rama. "
                "Si ya movió el cursor más allá del primer apagado, la potencia del LED puede haber bajado de 10 mW."
            },
            .targets = {
                {"guide.wiring", "Fig. 1: S1 cerrado, R3 al cursor, LED y C2 en paralelo", 1.0, 0.0, 0.0, "bool"},
                {"dmm.dcv_v", "Lectura DCV en paralelo con el LED del modelo", 2.9, 10.0, 0.0, "V"},
                {"comp.LED_BLUE.v", "Tensión directa en LED azul (operación segura)", 2.9, 10.0, 0.0, "V"},
                {"comp.LED_BLUE.power_safe", "LED azul sin daño y por debajo de su potencia nominal", 1.0, 0.0, 0.01, "bool"},
                {"comp.F1.intact", "Fusible F1 (1 A) intacto", 1.0, 0.0, 0.01, "bool"},
                {"psu.ch1_v", "Tensión de bus PSU CH1", 12.0, 2.0, 0.1, "V"}
            }
        },

        TecLabInfo{
            .id = "lab9_scope_divider",
            .labNumber = 9,
            .title = "Lab 9B (Fig. 2a): divisor y cursor con referencia central",
            .pdfSource = "Instructivos/Laboratorio_9.pdf",
            .objectives = "Observar cómo el cursor pasa por cero al invertir la fase respecto al nodo central.",
            .procedureSteps = {
                "Guía 9, pp. 2, 8 y 10. Seno de 10 V pico a 100 Hz. Conecte R3 y R1, ambas de 1 kΩ, en serie. "
                "R2 de 10 kΩ queda en paralelo con la serie completa. Use aislamiento virtual frente al generador.",
                "Conecte ambos retornos en la unión R3-R1, CH1 arriba y CH2 al cursor; 1 ms/div, disparo Normal y CH2 a 2 V/div.",
                "Parta del 55 % de la figura, suba a 100 % y vuelva a 0 %. Registre pico CH1, RMS CH2 y período CH1. "
                "Un ciclo ocupa toda la pantalla; si no hay dos cruces equivalentes use cursores o amplíe temporalmente la ventana."
            },
            .targets = {
                {"guide.wiring", "Fig. 2a: dos referencias centrales, CH2 al cursor y disparo Normal", 1.0, 0.0, 0.0, "bool"},
                {"scope.ch1_vpp", "CH1 entre la entrada superior y el punto medio", 10.0, 5.0, 0.0, "Vpp"},
                {"scope.divider_error_vpp", "CH2 menos |2x−1| por CH1, donde x es la posición del cursor", 0.0, 0.0, 0.25, "Vpp"}
            }
        },
        TecLabInfo{
            .id = "lab9_scope_diode_xy",
            .labNumber = 9,
            .title = "Lab 9B (Fig. 2b): diodo 1N4001G y XY",
            .pdfSource = "Instructivos/Laboratorio_9.pdf",
            .objectives = "Distinguir el circuito con diodo del divisor simple e interpretar XY con el canal B invertido.",
            .procedureSteps = {
                "Guía 9, pp. 2, 8 y 10. Conserve el divisor R3-R1, el seno de 10 V pico y 100 Hz y la referencia central virtualmente aislada.",
                "D2: ánodo al retorno de la fuente, cátodo al extremo inferior de R2 de 10 kΩ. CH1 al cursor y CH2 al retorno.",
                "La plantilla abre el estado final del §5.19. Para repetir el barrido, quite la inversión de CH2, "
                "avance de 0 a 100 % en XY, capture, invierta CH2 y vuelva a 0 %. Capture de nuevo."
            },
            .targets = {
                {"guide.wiring", "Fig. 2b: orientación D2, CH1 al cursor, CH2 invertido al retorno", 1.0, 0.0, 0.0, "bool"},
                {"scope.xy_active", "XY con referencia virtual aislada", 1.0, 0.0, 0.0, "bool"},
                {"scope.ch2_vpp", "CH2 entre retorno y punto medio", 10.0, 5.0, 0.0, "Vpp"}
            }
        },

        // Lab 10
        TecLabInfo{
            .id = "lab10_bridge_rectifier",
            .labNumber = 10,
            .title = "Lab 10: Rectificador Puente Onda Completa (4× 1N4004 + 1500 µF)",
            .pdfSource = "Instructivos/Laboratorio_10.pdf",
            .objectives = "Montar y analizar un rectificador puente de onda completa tipo Graetz con "
                          "cuatro diodos 1N4004 y filtro capacitivo electrolítico de 1500 µF/25 V, "
                          "evaluando la tensión DC rectificada y el rizado en la carga RL.",
            .procedureSteps = {
                "Configurar Hantek CH1 en onda senoidal de 60 Hz y 20 Vpp (10 Vp).",
                "Armar el puente de Graetz con 4 diodos 1N4004 (D1: AC+→DC+, D2: AC−→DC+, "
                "D3: DC−→AC+, D4: DC−→AC−) y conectar C_FLT = 1500 µF / 25 V en paralelo con RL = 1 kΩ.",
                "Conectar osciloscopio aislado (earthIsolated = true): CH1 en AC+/AC−, CH2 en DC+/DC− "
                "(5 ms/div) y GDM-8341 en DCV sobre RL.",
                "Guía 10, pp. 4 y 6: mida con acople CC. Compare la tensión con el caso de 5 kΩ. "
                "El límite de rizado corresponde a la lectura de pantalla, no a la precisión del capacitor."
            },
            .targets = {
                {"guide.wiring", "Puente polarizado, filtro 1500 µF/25 V, RL 1 kΩ/½ W y sondas en CC", 1.0, 0.0, 0.0, "bool"},
                {"scope.ch2_mean", "Tensión DC rectificada y filtrada en RL (CH2 mean)", 7.05, 6.0, 0.40, "V"},
                {"scope.ch2_vpp", "Rizado pico-pico en carga (1500 µF, < 0.30 Vpp)", 0.05, 0.0, 0.25, "Vpp"},
                {"dmm.dcv_v", "Lectura DMM DCV en RL", 7.05, 6.0, 0.40, "V"},
                {"scope.ch1_freq_hz", "Frecuencia de línea AC", 60.0, 3.0, 2.0, "Hz"}
            }
        },

        TecLabInfo{
            .id = "lab10_bridge_rectifier_5k",
            .labNumber = 10,
            .title = "Lab 10 (Fig. 1): segunda carga de 5 kΩ",
            .pdfSource = "Instructivos/Laboratorio_10.pdf",
            .objectives = "Comparar tensión continua y rizado del puente de onda completa al aumentar RL de 1 a 5 kΩ.",
            .procedureSteps = {
                "Guía 10, pp. 1, 4 y 6. Conserve los cuatro 1N4004 y el capacitor de 1500 µF/25 V. "
                "La foto de polaridad no sustituye la especificación del §4.6. Cambie solo RL a 5 kΩ, ½ W.",
                "Con seno de 10 V pico sin carga y 60 Hz, mida Vg en CH1 y VL en CH2 con acople CC y entradas diferenciales virtuales. "
                "Mida VL en paralelo con el multímetro en DCV.",
                "Para cada corriente abra su rama e inserte el amperímetro en serie: Ig en CA, Ic e IL en CC. "
                "La rúbrica comprueba tensión y cableado, no estas tres mediciones ni el régimen permanente."
            },
            .targets = {
                {"guide.wiring", "Puente polarizado, filtro 1500 µF/25 V, RL 5 kΩ/½ W y sondas en CC", 1.0, 0.0, 0.0, "bool"},
                {"scope.ch2_mean", "Valor medio en RL, modelo con generador de 50 Ω", 7.90, 5.0, 0.0, "V"},
                {"scope.ch2_vpp", "Rizado observado en pantalla con resolución limitada", 0.15, 0.0, 0.15, "Vpp"},
                {"dmm.dcv_v", "Lectura DCV en RL", 7.90, 5.0, 0.0, "V"},
                {"scope.ch1_freq_hz", "Frecuencia del generador", 60.0, 3.0, 2.0, "Hz"}
            }
        },

        // Proyecto 1: LM3914
        TecLabInfo{
            .id = "proyecto1_lm3914",
            .labNumber = 11,
            .title = "Proyecto 1: Voltímetro Óptico 0–10 V con LM3914",
            .pdfSource = "Proyectos_Proyecto_1    I PRIMER SEMESTRE 2026.pdf",
            .objectives = "Diseñar, dimensionar y verificar el voltímetro lumínico de 10 LEDs "
                          "(1 V/LED, escala 0–10 V) basado en el CI TI LM3914 PDIP-18 con protección "
                          "de entrada de 39 kΩ, capacitor de desacoplo de 10 µF y verificación térmica.",
            .procedureSteps = {
                "Configurar GPE-2323 en modo Independiente: CH1 = 12.0 V (V+ ≥ Vref + 1.5 V) y "
                "CH2 = 5.5 V (señal de prueba Vin) con tierra común.",
                "Montar C_DEC = 10 µF/25 V en V+, R_PROT = 39 kΩ en serie hacia pin 5 (SIG), "
                "divisor de referencia R1 = 1.21 kΩ y R2 = 8.47 kΩ (Vref = 10.00 V, I_LED ≈ 10.33 mA) "
                "y CI U1 LM3914 en modo Barra (pin 9 a V+).",
                "Evaluar el punto de operación DC del LM3914 con solveLm3914DcOperatingPoint.",
                "Comprobar 5 LEDs encendidos para Vin = 5.5 V, alimentación válida y disipación "
                "térmica PDIP-18 dentro del rango seguro (Tj < 100 °C)."
            },
            .targets = {
                {"lm3914.vref_v", "Tensión de referencia Vref (RHI)", 10.0, 2.0, 0.1, "V"},
                {"lm3914.led_current_ma", "Corriente regulada por LED (12.5 / R1)", 10.3306, 3.0, 0.3, "mA"},
                {"lm3914.lit_count", "Cantidad de LEDs encendidos (Vin = 5.5 V, Barra)", 5.0, 0.0, 0.01, "LEDs"},
                {"lm3914.supply_valid", "Alimentación V+ suficiente (V+ >= Vref + 1.5 V)", 1.0, 0.0, 0.01, "bool"},
                {"lm3914.thermal_safe", "Disipación térmica PDIP-18 segura (Tj < 100 °C)", 1.0, 0.0, 0.01, "bool"}
            }
        },
        TecLabInfo{
            .id = "proyecto1_portatil_5v",
            .labNumber = 11,
            .title = "Proyecto 1 Portátil (III.1–5): Voltímetro 0–5 V (1 V/LED) con Batería",
            .pdfSource = "Proyectos_Proyecto_1    I PRIMER SEMESTRE 2026.pdf",
            .objectives = "Verificar el montaje portátil del voltímetro lumínico (1 V/LED en el rango "
                          "0–5 V) alimentado con batería independiente (sin CH1 conectado) y barra LED LM3914.",
            .procedureSteps = {
                "Desconectar CH1 y sustituirlo por una batería portátil BATT1 de 12 V (Rint = 0.25 Ω, 2 A) en V+ y GND.",
                "Conectar C_DEC = 10 µF/25 V, R_PROT = 39 kΩ, R1 = 1.21 kΩ y R2 = 8.47 kΩ (1.0 V/LED exacto).",
                "Aplicar la señal portátil Vin en el rango 0–5 V (p. ej. 3.5 V → 3 LEDs encendidos) y medir con GDM en DCV.",
                "Comprobar alimentación válida por batería, 1 V/LED en 0–5 V y disipación térmica segura PDIP-18."
            },
            .targets = {
                {"lm3914.vref_v", "Tensión de referencia Vref (RHI, 1 V/LED)", 10.0, 2.0, 0.1, "V"},
                {"lm3914.led_current_ma", "Corriente regulada por LED (12.5 / R1)", 10.3306, 3.0, 0.3, "mA"},
                {"lm3914.lit_count", "LEDs encendidos a Vin = 3.5 V (1 V/LED portátil)", 3.0, 0.0, 0.01, "LEDs"},
                {"lm3914.supply_valid", "Batería portátil suficiente (V+ >= Vref + 1.5 V)", 1.0, 0.0, 0.01, "bool"},
                {"lm3914.thermal_safe", "Disipación térmica PDIP-18 segura (Tj < 100 °C)", 1.0, 0.0, 0.01, "bool"}
            }
        }
    };
}

} // namespace

const std::vector<TecLabInfo>& tecLabsCatalog() {
    static const std::vector<TecLabInfo> kCatalog = buildCatalog();
    return kCatalog;
}

std::optional<TecLabInfo> findTecLab(const std::string& labId) {
    for (const auto& info : tecLabsCatalog()) {
        if (info.id == labId) return info;
    }
    return std::nullopt;
}

std::expected<lab::LabBenchState, std::string> makeTecLabBench(const std::string& labId) {
    // 1. Lab 1: Ley de Ohm y DCI en serie
    if (labId == "lab1_ohm_dci") {
        auto st = makeCleanBaseBench(labId);
        st.psu.on = true;
        st.psu.ch1On = true;
        st.psu.voltage = 6.0;
        st.psu.ilimit = 0.5;

        auto r1 = makeComp("R1", "R", "H:4:6", "H:4:11", 220.0, 0.0, "R1");
        r1.ratedPowerW = 0.5;
        st.comps.push_back(std::move(r1));

        st.wires.push_back(makeWire("W1", "PSU_POS", "H:0:1", 0));
        st.wires.push_back(makeWire("W2", "PSU_NEG", "H:0:11", 1));

        st.dmm.mode = "DCI";
        st.dmm.lowJack = true;
        st.dmm.probeR = "H:1:1";
        st.dmm.probeB = "H:1:6";
        return st;
    }

    if (singleP2(labId)) {
        auto st = makeCleanBaseBench(labId);
        st.psu.on = st.psu.ch1On = true;
        st.psu.voltage = 10.;
        st.comps.push_back(makeComp("R1", "R", "H:4:6", "H:4:11", 1000.));
        st.wires.push_back(makeWire("W1", "PSU_POS", "H:0:1", 0));
        st.wires.push_back(makeWire("W2", "PSU_NEG", "H:0:11", 1));
        if (labId == "lab2_single_dci") {
            st.dmm.mode = "DCI";
            st.dmm.lowJack = true;
            st.dmm.probeR = "H:1:1";
            st.dmm.probeB = "H:1:6";
        } else {
            st.wires.push_back(makeWire("W3", "H:2:1", "H:2:6", 0));
            st.dmm.probeR = "H:1:6";
            st.dmm.probeB = "H:1:11";
        }
        return st;
    }

    // 2. Lab 2: Código de colores, tolerancias y carga del DMM (10 MOhm)
    if (labId == "lab2_resistors_loading") {
        auto st = makeCleanBaseBench(labId, 0);
        st.psu.on = true;
        st.psu.ch1On = true;
        st.psu.voltage = 10.0;
        st.psu.ilimit = 0.5;

        st.comps.push_back(makeComp("R1", "R", "H:4:1", "H:4:6", 1.0e6, 0.0, "R1"));
        st.comps.push_back(makeComp("R2", "R", "H:3:6", "H:3:11", 1.0e6, 0.0, "R2"));

        st.wires.push_back(makeWire("W1", "PSU_POS", "H:0:1", 0));
        st.wires.push_back(makeWire("W2", "PSU_NEG", "H:0:11", 1));

        st.dmm.mode = "DCV";
        st.dmm.lowJack = false;
        st.dmm.probeR = "H:1:6";
        st.dmm.probeB = "H:1:11";
        return st;
    }

    // 3. Lab 3 Parte A: LKV en circuito serie
    if (labId == "lab3_kvl_kcl_series") {
        auto st = makeCleanBaseBench(labId);
        st.psu.on = true;
        st.psu.ch1On = true;
        st.psu.voltage = 10.0;
        st.psu.ilimit = 0.5;

        st.comps.push_back(makeComp("R1", "R", "H:4:1", "H:4:6", 1000.0, 0.0, "R1"));
        st.comps.push_back(makeComp("R2", "R", "H:3:6", "H:3:11", 2200.0, 0.0, "R2"));
        st.comps.push_back(makeComp("R3", "R", "H:4:11", "H:4:16", 5000.0, 0.0, "R3"));

        st.wires.push_back(makeWire("W1", "PSU_POS", "H:0:1", 0));
        st.wires.push_back(makeWire("W2", "PSU_NEG", "H:0:16", 1));

        st.dmm.mode = "DCV";
        st.dmm.lowJack = false;
        st.dmm.probeR = "H:1:11";
        st.dmm.probeB = "H:1:16";
        return st;
    }

    // 4. Lab 3 Parte B: LKC en circuito paralelo
    if (labId == "lab3_kcl_parallel") {
        auto st = makeCleanBaseBench(labId);
        st.psu.on = true;
        st.psu.ch1On = true;
        st.psu.voltage = 10.0;
        st.psu.ilimit = 0.5;

        st.comps.push_back(makeComp("R1", "R", "H:2:1", "H:2:11", 1000.0, 0.0, "R1"));
        st.comps.push_back(makeComp("R2", "R", "H:3:1", "H:3:11", 2200.0, 0.0, "R2"));
        st.comps.push_back(makeComp("R3", "R", "H:4:1", "H:4:11", 5000.0, 0.0, "R3"));

        st.wires.push_back(makeWire("W1", "PSU_POS", "H:0:1", 0));
        st.wires.push_back(makeWire("W2", "PSU_NEG", "H:0:11", 1));

        st.dmm.mode = "DCV";
        st.dmm.lowJack = false;
        st.dmm.probeR = "H:1:1";
        st.dmm.probeB = "H:1:11";
        return st;
    }

    // 5. Lab 3 Fig. 7: Falla por amperímetro en paralelo a R1
    if (labId == "lab3_fault_ammeter") {
        auto st = makeCleanBaseBench(labId);
        st.psu.on = true;
        st.psu.ch1On = true;
        st.psu.voltage = 10.0;
        st.psu.ilimit = 0.5;

        st.comps.push_back(makeComp("R1", "R", "H:4:1", "H:4:6", 1000.0, 0.0, "R1"));
        st.comps.push_back(makeComp("R2", "R", "H:3:6", "H:3:11", 2200.0, 0.0, "R2"));
        st.comps.push_back(makeComp("R3", "R", "H:4:11", "H:4:16", 5000.0, 0.0, "R3"));

        st.wires.push_back(makeWire("W1", "PSU_POS", "H:0:1", 0));
        st.wires.push_back(makeWire("W2", "PSU_NEG", "H:0:16", 1));

        st.dmm.mode = "DCI";
        st.dmm.lowJack = true;
        st.dmm.probeR = "H:1:1";
        st.dmm.probeB = "H:1:6";
        return st;
    }

    if (singleP2(labId)) {
        auto st = makeCleanBaseBench(labId);
        st.psu.on = st.psu.ch1On = true;
        st.psu.voltage = 10.;
        st.comps.push_back(makeComp("R1", "R", "H:4:6", "H:4:11", 1000.));
        st.wires.push_back(makeWire("W1", "PSU_POS", "H:0:1", 0));
        st.wires.push_back(makeWire("W2", "PSU_NEG", "H:0:11", 1));
        if (labId == "lab2_single_dci") {
            st.dmm.mode = "DCI";
            st.dmm.lowJack = true;
            st.dmm.probeR = "H:1:1";
            st.dmm.probeB = "H:1:6";
        } else {
            st.wires.push_back(makeWire("W3", "H:2:1", "H:2:6", 0));
            st.dmm.probeR = "H:1:6";
            st.dmm.probeB = "H:1:11";
        }
        return st;
    }

    // 6. Lab 4 Fig. 1: Puente de Wheatstone
    if (labId == "lab4_wheatstone") {
        auto st = makeCleanBaseBench(labId);
        st.psu.on = true;
        st.psu.ch1On = true;
        st.psu.voltage = 10.0;
        st.psu.ilimit = 0.5;

        // S11L: R1.b, DMM rojo, R2.a y RL.a en 0, 1, 2 y 3. Dejar libre
        // la columna 4 bajo el resistor transversal, sin alterar ninguna red.
        st.comps.push_back(makeComp("R1", "R", "H:4:1", "H:0:11", 1000.0, 0.0, "R1"));
        st.comps.push_back(makeComp("R2", "R", "H:2:11", "H:3:21", 510.0, 0.0, "R2"));
        st.comps.push_back(makeComp("R3", "R", "H:6:1", "H:6:11", 1000.0, 0.0, "R3"));

        // El cuerpo de Ø14,4 mm queda al lado de COM, no en su trayectoria.
        // Mantener el cursor separado de la patilla b al entrar en la carcasa.
        auto r4 = makeComp("R4", "POT", "H:7:11", "H:5:25", 1000.0, 0.0, "R4");
        r4.c = "H:7:21";
        r4.potPos = 0.51;
        st.comps.push_back(std::move(r4));

        st.comps.push_back(makeComp("RL", "R", "H:3:11", "H:5:11", 1000.0, 0.0, "RL"));

        st.wires.push_back(makeWire("W1", "PSU_POS", "H:0:1", 0));
        st.wires.push_back(makeWire("W2", "H:1:1", "H:5:1", 0));
        st.wires.push_back(makeWire("W3", "PSU_NEG", "H:0:21", 1));
        // Retornos al borde de S21R: W5 sigue uniendo b y c a masa.
        st.wires.push_back(makeWire("W4", "H:1:21", "H:9:21", 1));
        st.wires.push_back(makeWire("W5", "H:7:25", "H:8:21", 2));

        st.dmm.mode = "DCV";
        st.dmm.lowJack = false;
        st.dmm.probeR = "H:1:11";
        st.dmm.probeB = "H:9:11";
        return st;
    }

    // 7. Lab 4 Fig. 2: Superposición (2 fuentes independientes)
    if (labId == "lab4_superposition") {
        auto st = makeCleanBaseBench(labId);
        st.psu.on = true;
        st.psu.mode = 0; // Independent
        st.psu.ch1On = true;
        st.psu.voltage = 5.0;
        st.psu.ilimit = 0.5;
        st.psu.ch2On = true;
        st.psu.ch2Voltage = 10.0;
        st.psu.ch2Ilimit = 0.5;

        // S11L: R1.b, DMM rojo, R2.a y R3.a en 0, 1, 2 y 3. Dejar libre
        // la columna 4 bajo el resistor transversal, sin alterar ninguna red.
        st.comps.push_back(makeComp("R1", "R", "H:4:1", "H:0:11", 1000.0, 0.0, "R1"));
        st.comps.push_back(makeComp("R2", "R", "H:2:11", "H:3:21", 2200.0, 0.0, "R2"));
        st.comps.push_back(makeComp("R3", "R", "H:3:11", "H:5:11", 5000.0, 0.0, "R3"));
        st.comps.push_back(makeComp("R4", "R", "H:6:11", "H:6:1", 1000.0, 0.0, "R4"));

        st.wires.push_back(makeWire("W1", "PSU_CH1_POS", "H:0:1", 0));
        st.wires.push_back(makeWire("W2", "PSU_CH1_NEG", "H:0:21", 1));
        // Separar las entradas de CH2 para despejar las dos fundas junto a la placa.
        st.wires.push_back(makeWire("W3", "PSU_CH2_POS", "H:5:1", 2));
        st.wires.push_back(makeWire("W4", "PSU_CH2_NEG", "H:9:21", 1));
        st.wires.push_back(makeWire("W5", "H:1:21", "H:5:21", 1)); // referencia común

        st.dmm.mode = "DCV";
        st.dmm.lowJack = false;
        st.dmm.probeR = "H:1:11";
        st.dmm.probeB = "H:2:21";
        return st;
    }

    // 8. Lab 5: Circuitos AC senoidales (LKV/LKC y RMS)
    if (labId == "lab5_ac_kvl_kcl") {
        auto st = makeCleanBaseBench(labId);
        st.genPower = true;
        st.gen.on = true;
        st.gen.wave = "sine";
        st.gen.freq = 1000.0;
        st.gen.vpp = 11.3137085; // 4.000 Vrms, 5.6569 Vp
        st.gen.offset = 0.0;
        st.gen.load50 = false;

        st.comps.push_back(makeComp("R1", "R", "H:4:1", "H:4:11", 1000.0, 0.0, "R1"));
        st.comps.push_back(makeComp("R2", "R", "H:3:11", "H:3:21", 1000.0, 0.0, "R2"));
        st.comps.push_back(makeComp("R3", "R", "H:2:11", "H:2:21", 2200.0, 0.0, "R3"));

        st.wires.push_back(makeWire("W1", "GEN_OUT", "H:0:1", 0));
        st.wires.push_back(makeWire("W2", "GEN_GND", "H:0:21", 1));

        st.dmm.mode = "ACV";
        st.dmm.lowJack = false;
        st.dmm.probeR = "H:1:11";
        st.dmm.probeB = "H:1:21";

        st.scope.ch1On = true;
        st.scope.ch2On = true;
        st.scope.probe1 = "10x";
        st.scope.screenAttn1 = 10;
        st.scope.probe2 = "10x";
        st.scope.screenAttn2 = 10;
        st.scope.vdiv1 = 2.0;
        st.scope.vdiv2 = 1.0;
        st.scope.sdiv = 0.0005;
        st.scope.trigLevel = 0.0;
        st.scope.trigSource = 1;
        st.scope.tip1 = "H:1:1";
        st.scope.gnd1 = "H:4:21";
        st.scope.tip2 = "H:0:11";
        st.scope.gnd2 = "H:4:21";
        return st;
    }

    // 9. Lab 6: Osciloscopio GDS-1202B (DC/AC coupling y tiempo de subida)
    if (labId == "lab6_scope_dc_ac_tr") {
        auto st = makeCleanBaseBench(labId);
        st.genPower = true;
        st.gen.on = true;
        st.gen.wave = "triangle";
        st.gen.freq = 1000.0;
        st.gen.vpp = 4.0;
        st.gen.offset = 2.0;
        st.gen.load50 = false;

        // Resistor de referencia de alta impedancia (100 kOhm -> caída <0.05% con Rs=50 Ohm)
        st.comps.push_back(makeComp("R_REF", "R", "H:4:1", "H:4:11", 100000.0, 0.0, "R_REF"));

        st.wires.push_back(makeWire("W1", "GEN_OUT", "H:0:1", 0));
        st.wires.push_back(makeWire("W2", "GEN_GND", "H:0:11", 1));

        st.scope.ch1On = true;
        st.scope.ch2On = false;
        st.scope.probe1 = "bnc";
        st.scope.screenAttn1 = 1;
        st.scope.vdiv1 = 1.0;
        st.scope.offset1Div = -2.0; // centra la triangular 0..4 V en [-2, +2] div sin recorte
        st.scope.sdiv = 200e-6;
        st.scope.coupling1 = 0; // DC
        st.scope.trigLevel = 2.0;
        st.scope.trigSource = 1;
        st.scope.cursorsOn = true;
        st.scope.cx1Div = -1.0;
        st.scope.cx2Div = 1.0; // 2 div * 200 us/div = 400 us
        st.scope.cy1Div = 0.0;
        st.scope.cy2Div = 4.0;
        st.scope.tip1 = "H:1:1";
        st.scope.gnd1 = "H:1:11";

        st.dmm.mode = "DCV";
        st.dmm.lowJack = false;
        st.dmm.probeR = "H:2:1";
        st.dmm.probeB = "H:2:11";
        return st;
    }

    if (dividerP7(labId) || labId == "lab7_xy_guide") {
        auto st = makeCleanBaseBench(labId);
        const bool xy = labId == "lab7_xy_guide";
        const bool anti = labId == "lab7_divider_800";
        st.genPower = st.gen.on = true;
        st.gen.freq = xy ? 100. : 1000.;
        st.gen.vpp = 20.; // Valor nominal Hi-Z del instrumento, no la tensión de carga.
        st.wires.push_back(makeWire("W1", "GEN_OUT", "H:0:1", 0));
        st.wires.push_back(makeWire("W2", "GEN_GND", "H:0:21", 1));
        st.comps.push_back(makeComp("R1", "R", "H:4:1", "H:4:11", xy ? 1000. : 2000.));
        if (xy) {
            auto d1 = makeComp("D1", "D", "H:3:21", "H:3:11", 0.);
            d1.subtype = "1N4148"; // Representante, no número de parte prescrito.
            st.comps.push_back(std::move(d1));
        } else {
            st.comps.push_back(makeComp("R2", "R", "H:3:11", "H:3:21", 2000.));
            auto p1 = makeComp("P1", "POT", "H:7:3", "H:7:1", 1000.);
            p1.c = "H:7:2";
            p1.potPos = anti ? .4575 : .52125; // x desde L; CH2/CH1 = 2x − 1.
            st.comps.push_back(std::move(p1));
            st.wires.push_back(makeWire("W3", "H:3:1", "H:5:1", 0));
            st.wires.push_back(makeWire("W4", "H:4:21", "H:5:21", 1));
            st.wires.push_back(makeWire("W5", "H:8:21", "H:8:3", 1));
        }
        auto& sc = st.scope;
        sc.earthIsolated = true;
        sc.xyMode = sc.invert2 = xy;
        sc.highResAcq = true;
        sc.acqMode = 3;
        sc.ch1On = sc.ch2On = true;
        sc.probe1 = sc.probe2 = "10x";
        sc.screenAttn1 = sc.screenAttn2 = 10;
        sc.vdiv1 = xy ? 5. : 2.;
        sc.vdiv2 = xy ? 5. : (anti ? .1 : .05);
        sc.sdiv = xy ? .002 : .0002;
        sc.tip1 = "H:1:1";
        sc.tip2 = xy ? "H:1:21" : "H:9:2";
        sc.gnd1 = "H:1:11";
        sc.gnd2 = "H:2:11";
        return st;
    }

    // 10. Lab 7 Parte B: Trazador de curva I-V de diodo en modo XY
    if (labId == "lab7_xy_diode") {
        auto st = makeCleanBaseBench(labId);
        st.genPower = true;
        st.gen.on = true;
        st.gen.wave = "sine";
        st.gen.freq = 100.0;
        st.gen.vpp = 20.0;
        st.gen.offset = 0.0;
        st.gen.load50 = false;

        auto d1 = makeComp("D1", "D", "H:4:1", "H:4:11", 0.0, 0.0, "D1");
        d1.subtype = "1N4148";
        st.comps.push_back(std::move(d1));
        st.comps.push_back(makeComp("R1", "R", "H:3:11", "H:3:21", 1000.0, 0.0, "R1"));

        st.wires.push_back(makeWire("W1", "GEN_OUT", "H:0:1", 0));
        st.wires.push_back(makeWire("W2", "GEN_GND", "H:0:21", 1));

        st.scope.earthIsolated = true;
        st.scope.xyMode = true;
        st.scope.highResAcq = true;
        st.scope.acqMode = 3; // HighRes
        st.scope.ch1On = true;
        st.scope.ch2On = true;
        st.scope.probe1 = "10x";
        st.scope.screenAttn1 = 10;
        st.scope.probe2 = "10x";
        st.scope.screenAttn2 = 10;
        st.scope.vdiv1 = 5.0;
        st.scope.vdiv2 = 5.0;
        st.scope.sdiv = 0.002;
        st.scope.invert2 = true; // CH2 = -(V(S21L) - V(S11L)) = +V_R1 = I_D * 1 kOhm
        st.scope.trigLevel = 0.0;
        st.scope.trigSource = 1;
        st.scope.tip1 = "H:1:1";
        st.scope.gnd1 = "H:1:11";
        st.scope.tip2 = "H:1:21";
        st.scope.gnd2 = "H:2:11";

        st.dmm.mode = "DCV";
        st.dmm.lowJack = false;
        st.dmm.probeR = "H:2:1";
        st.dmm.probeB = "H:0:11";
        return st;
    }

    // Guía 8, figuras 1 y 2. CH1 mide Vin en A, pero mide VR en B.
    if (labId == "lab8_rc_math" || labId == "lab8_rc_math_b") {
        const bool partB = labId == "lab8_rc_math_b";
        auto st = makeCleanBaseBench(labId);
        st.genPower = true;
        st.gen.on = true;
        st.gen.wave = "sine";
        st.gen.freq = 10000.0;
        // Compensación de los 50 Ω del generador en B. En A se conserva
        // el límite de 20 Vpp en alta impedancia, sin falsificar la lectura.
        const double xc = 1.0 / (2.0 * std::acos(-1.0) * st.gen.freq * 10e-9);
        st.gen.vpp = partB ? 10.0 * std::hypot(1050.05, xc) / 1000.0 : 20.0;
        st.gen.offset = 0.0;
        st.gen.load50 = false;

        st.comps.push_back(makeComp("Rm", "R", "H:4:1", "H:4:6", 1000.0, 0.0, "Rm"));
        auto c1 = makeComp("C1", "C", "H:3:6", "H:3:11", 10e-9, 0.0, "C1");
        c1.esr = 0.05;
        st.comps.push_back(std::move(c1));

        st.wires.push_back(makeWire("W1", "GEN_OUT", "H:0:1", 0));
        st.wires.push_back(makeWire("W2", "GEN_GND", "H:0:11", 1));

        st.scope.ch1On = true;
        st.scope.ch2On = true;
        st.scope.probe1 = "10x";
        st.scope.screenAttn1 = 10;
        st.scope.probe2 = "10x";
        st.scope.screenAttn2 = 10;
        st.scope.vdiv1 = 5.0;
        st.scope.vdiv2 = 5.0;
        st.scope.coupling1 = 1;
        st.scope.coupling2 = 1;
        st.scope.mathVdiv = 5.0;
        st.scope.sdiv = 20e-6;
        st.scope.highResAcq = true;
        st.scope.acqMode = 3;
        st.scope.mathMode = partB ? 2 : 1;
        st.scope.mathA = 1;
        st.scope.mathB = 2;
        st.scope.earthIsolated = partB;
        st.scope.invert2 = partB;
        st.scope.trigLevel = 0.0;
        st.scope.trigSource = 1;
        st.scope.tip1 = "H:1:1";
        st.scope.gnd1 = partB ? "H:0:6" : "H:1:11";
        st.scope.tip2 = partB ? "H:1:11" : "H:1:6";
        st.scope.gnd2 = partB ? "H:1:6" : "H:2:11";
        // No queda un multímetro conectado en paralelo: la guía pide solo las sondas.
        return st;
    }

    // Guía 9, figura 1: la misma placa para las tablas 2 y 3, no dos topologías.
    if (labId == "lab9_led_fuse_protection" || labId == "lab9_pot_resistance") {
        const bool ohms = labId == "lab9_pot_resistance";
        auto st = makeCleanBaseBench(labId);
        st.psu.on = true;
        st.psu.ch1On = true;
        st.psu.voltage = 12.0;
        st.psu.ilimit = 0.5;

        auto f1 = makeComp("F1", "FUSE", "H:2:1", "H:2:6", 0.05, 0.0, "F1");
        f1.ratingA = 1.0;
        st.comps.push_back(std::move(f1));

        auto s1 = makeComp("S1", "SW", "H:3:6", "H:3:11", 0.01, 0.0, "S1");
        s1.param2 = ohms ? 0.0 : 1.0;
        st.comps.push_back(std::move(s1));

        auto c1 = makeComp("C1", "C", "H:1:11", "H:5:11", 10e-6, 0.0, "C1");
        c1.esr = 0.2;
        c1.ratingV = 25.0;
        st.comps.push_back(std::move(c1));

        // Same S17L net, leaving the offset leads of C2 clear.
        st.comps.push_back(makeComp("R1", "R", "H:4:11", "H:1:17", 1000.0, 0.0, "R1"));

        // R2 de la figura conserva el identificador P1 de proyectos anteriores.
        // A = retorno, B = salida de R1, C = cursor. No es un divisor en serie con el LED.
        auto p1 = makeComp("P1", "POT", "H:0:19", "H:0:17", 1000.0, 0.0, "R2");
        p1.c = "H:0:18";
        p1.potPos = ohms ? 0.0 : 0.7;
        st.comps.push_back(std::move(p1));

        auto c2 = makeComp("C2", "CP", "H:3:17", "H:3:19", 1e-6, 0.0, "C2");
        c2.ratingV = 25.0;
        c2.esr = 0.5;
        st.comps.push_back(std::move(c2));

        st.comps.push_back(makeComp("R3", "R", "H:1:18", "H:1:24", 100.0, 0.0, "R3"));

        // Leave room for the LED flange and keep the angled V needle out of W3.
        auto led = makeComp("LED_BLUE", "LED", "H:5:23", "H:5:24", 3.0, 0.0, "LED_BLUE");
        led.ledHex = "#2979FF";
        led.ratedPowerW = kP9LedDamageRatingW; // preserves legacy Fig. 1 templates
        led.ratingA = 0.020;
        st.comps.push_back(std::move(led));

        st.wires.push_back(makeWire("W1", "PSU_POS", "H:0:1", 0));
        st.wires.push_back(makeWire("W2", "PSU_NEG", "H:9:11", 1));
        st.wires.push_back(makeWire("W3", "H:8:11", "H:8:24", 1));
        st.wires.push_back(makeWire("W4", "H:3:24", "H:7:24", 1));
        st.wires.push_back(makeWire("W5", "H:2:19", "H:2:24", 1));
        st.wires.push_back(makeWire("W6", "H:2:17", "H:7:23", 0));

        st.dmm.mode = ohms ? "OHM" : "DCV";
        st.dmm.lowJack = false;
        st.dmm.probeR = "H:9:23";
        st.dmm.probeB = "H:9:24";
        return st;
    }

    // Guía 9, Fig. 2a y 2b: A+ y B+ cambian de nodo al insertar D2.
    if (labId == "lab9_scope_divider" || labId == "lab9_scope_diode_xy") {
        const bool diode = labId == "lab9_scope_diode_xy";
        auto st = makeCleanBaseBench(labId);
        st.genPower = st.gen.on = true;
        st.gen.freq = 100.0;
        st.gen.vpp = 20.0;
        st.comps.push_back(makeComp("R3", "R", "H:1:8", "H:2:14", 1000.0));
        st.comps.push_back(makeComp("R1", "R", "H:3:14", "H:3:20", 1000.0));
        auto pot = makeComp("R2", "POT", "H:8:10", "H:8:8", 10000.0);
        pot.c = "H:8:9";
        pot.potPos = diode ? 0.0 : 0.55;
        st.comps.push_back(std::move(pot));
        st.wires.push_back(makeWire("W1", "GEN_OUT", "H:0:8", 0));
        st.wires.push_back(makeWire("W2", "GEN_GND", "H:0:20", 1));
        st.wires.push_back(makeWire("W3", "H:4:8", "H:5:8", 0));
        st.wires.push_back(makeWire("W4", "H:4:20", "H:5:20", 1));
        if (diode) {
            auto d2 = makeComp("D2", "D", "H:8:20", "H:5:10", 0.0);
            d2.subtype = "1N4001G";
            st.comps.push_back(std::move(d2));
        } else {
            st.wires.push_back(makeWire("W5", "H:8:20", "H:5:10", 1));
        }
        auto& sc = st.scope;
        sc.ch1On = sc.ch2On = sc.earthIsolated = true;
        sc.probe1 = sc.probe2 = "10x";
        sc.screenAttn1 = sc.screenAttn2 = 10;
        sc.vdiv1 = sc.vdiv2 = 2.0;
        sc.sdiv = 0.001;
        sc.trigMode = 1;
        sc.xyMode = sc.invert2 = diode;
        sc.tip1 = diode ? "H:7:9" : "H:2:8";
        sc.tip2 = diode ? "H:2:20" : "H:7:9";
        sc.gnd1 = "H:0:14";
        sc.gnd2 = "H:4:14";
        return st;
    }

    // Guía 10, §§4.6–4.8 y 5.5. Solo cambia RL; ambas resistencias son de ½ W.
    if (labId == "lab10_bridge_rectifier" || labId == "lab10_bridge_rectifier_5k") {
        auto st = makeCleanBaseBench(labId);
        st.genPower = true;
        st.gen.on = true;
        st.gen.wave = "sine";
        st.gen.freq = 60.0;
        st.gen.vpp = 20.0; // 10 Vp
        st.gen.offset = 0.0;
        st.gen.load50 = false;

        // Nodos del puente de Graetz:
        //   AC+ = S1L, AC- = S11L, DC+ = S1R (puenteado a S6R), DC- = S21R (puenteado a S26R)
        auto mkDiode = [](const char* id, const char* a, const char* b) {
            auto d = makeComp(id, "D", a, b, 0.0, 0.0, id);
            d.subtype = "1N4004";
            return d;
        };
        st.comps.push_back(mkDiode("D1", "H:4:1", "H:5:1"));    // AC+ -> DC+
        st.comps.push_back(mkDiode("D2", "H:4:11", "H:6:1"));   // AC- -> DC+
        st.comps.push_back(mkDiode("D3", "H:5:21", "H:3:1"));   // DC- -> AC+
        st.comps.push_back(mkDiode("D4", "H:6:21", "H:3:11"));  // DC- -> AC-

        auto cFlt = makeComp("C_FLT", "CP", "H:7:1", "H:7:21", 1500e-6, 0.0, "C_FLT");
        cFlt.ratingV = 25.0;
        cFlt.esr = 0.15;
        st.comps.push_back(std::move(cFlt));

        const double load = labId == "lab10_bridge_rectifier_5k" ? 5000.0 : 1000.0;
        auto rl = makeComp("RL", "R", "H:8:1", "H:8:21", load, 0.0, "RL");
        rl.ratedPowerW = 0.5;
        st.comps.push_back(std::move(rl));

        st.wires.push_back(makeWire("W1", "GEN_OUT", "H:0:1", 0));
        st.wires.push_back(makeWire("W2", "GEN_GND", "H:0:11", 1));
        st.wires.push_back(makeWire("W3", "H:9:1", "H:9:6", 0));   // extensión DC+ a S6R
        st.wires.push_back(makeWire("W4", "H:9:21", "H:9:26", 1)); // extensión DC- a S26R

        st.scope.earthIsolated = true;
        st.scope.ch1On = true;
        st.scope.ch2On = true;
        st.scope.probe1 = "10x";
        st.scope.screenAttn1 = 10;
        st.scope.probe2 = "10x";
        st.scope.screenAttn2 = 10;
        st.scope.vdiv1 = 5.0;
        st.scope.vdiv2 = 2.0;
        st.scope.offset2Div = -2.0; // evita recorte con V_DC ~ 8 V
        st.scope.sdiv = 0.005;
        st.scope.trigLevel = 0.0;
        st.scope.trigSource = 1;
        st.scope.tip1 = "H:1:1";
        st.scope.gnd1 = "H:1:11";
        st.scope.tip2 = "H:5:6";
        st.scope.gnd2 = "H:5:26";

        st.dmm.mode = "DCV";
        st.dmm.lowJack = false;
        st.dmm.probeR = "H:6:6";
        st.dmm.probeB = "H:6:26";
        return st;
    }

    // 14. Proyecto 1: Voltímetro Óptico 0-10 V (banco dual) y Portátil 0-5 V (1 V/LED con batería)
    if (labId == "proyecto1_lm3914" || labId == "proyecto1_portatil_5v") {
        const bool portable = (labId == "proyecto1_portatil_5v");
        auto st = makeCleanBaseBench(labId);
        st.psu.on = true;
        st.psu.mode = 0; // Independent
        st.psu.ch1On = !portable;
        st.psu.voltage = 12.0; // V+
        st.psu.ilimit = 0.5;
        st.psu.ch2On = true;
        st.psu.ch2Voltage = portable ? 3.5 : 5.5; // Vin (3.5 V -> 3 LEDs @ 1 V/LED en modo portátil 0-5 V)
        st.psu.ch2Ilimit = 0.5;

        auto cDec = makeComp("C_DEC", "CP", "H:1:1", "H:1:31", 10e-6, 0.0, "C_DEC");
        cDec.ratingV = 25.0;
        cDec.esr = 0.2;
        st.comps.push_back(std::move(cDec));

        st.comps.push_back(makeComp("R_PROT", "R", "H:4:6", "H:4:11", 39000.0, 0.0, "R_PROT"));
        st.comps.push_back(makeComp("R1", "R", "H:4:16", "H:4:21", 1210.0, 0.0, "R1"));
        st.comps.push_back(makeComp("R2", "R", "H:3:21", "H:3:31", 8470.0, 0.0, "R2"));

        auto u1 = makeComp("U1", "LM3914", "H:2:11", "H:2:31", 10.0, 0.0, "U1");
        u1.subtype = "LM3914";
        u1.param2 = 1.0; // 1.0 = modo Barra, 0.0 = modo Punto
        u1.c = "H:2:1";  // V+ / MODE
        u1.d = "H:2:16"; // REF_OUT / RHI
        u1.e = "H:2:21"; // REF_ADJ
        st.comps.push_back(std::move(u1));

        if (portable) {
            auto batt = makeComp("BATT1", "BATTERY", "H:0:1", "H:0:31", 12.0, 0.0, "BATT1");
            batt.param2 = 0.25;
            batt.ratingA = 2.0;
            st.comps.push_back(std::move(batt));
        } else {
            st.wires.push_back(makeWire("W1", "PSU_CH1_POS", "H:0:1", 0));
            st.wires.push_back(makeWire("W2", "PSU_CH1_NEG", "H:0:31", 1));
        }
        st.wires.push_back(makeWire("W3", "PSU_CH2_POS", "H:0:6", 2));
        st.wires.push_back(makeWire("W4", "PSU_CH2_NEG", "H:5:31", 1));
        st.wires.push_back(makeWire("W5", "H:4:31", "H:6:31", 1)); // tierra común

        st.dmm.mode = "DCV";
        st.dmm.lowJack = false;
        st.dmm.probeR = "H:1:6";
        st.dmm.probeB = "H:7:31";
        return st;
    }

    return std::unexpected("Unknown EL-2110 lab ID: '" + labId + "'.");
}

TecLabEvaluation evaluateTecLab(const std::string& labId,
                                const lab::LabBenchState& st,
                                const lab::LabBenchOutput& out) {
    TecLabEvaluation ev;
    ev.labId = labId;

    const auto infoOpt = findTecLab(labId);
    if (!infoOpt) {
        ev.passed = false;
        ev.summary = "Práctica EL-2110 no encontrada: " + labId;
        return ev;
    }
    const TecLabInfo& info = *infoOpt;
    ev.title = info.title;
    ev.totalCount = static_cast<int>(info.targets.size());

    std::optional<std::expected<Lm3914Result, std::string>> lmRes;
    if (labId == "proyecto1_lm3914" || labId == "proyecto1_portatil_5v") {
        lmRes = solveProyecto1Lm3914(st, out);
    }

    ev.checks.reserve(info.targets.size());
    for (const auto& target : info.targets) {
        TecLabCheckResult chk;
        chk.metricId = target.metricId;
        chk.label = target.label;
        chk.expected = target.expectedValue;
        chk.unit = target.unit;

        const auto measuredOpt = target.metricId == "guide.wiring"
            ? std::optional<double>(matchesGuide(labId, st) ? 1.0 : 0.0)
            : extractMetric(labId, target.metricId, st, out, lmRes);
        if (!out.ok || !measuredOpt.has_value() || !std::isfinite(*measuredOpt)) {
            chk.measured = kQuietNaN;
            chk.errorPct = kQuietNaN;
            chk.passed = false;
        } else {
            chk.measured = *measuredOpt;
            const double absErr = std::fabs(chk.measured - target.expectedValue);
            const double relAllowed = std::fabs(target.expectedValue) * (target.tolerancePct / 100.0);
            const double allowed = std::max({target.absTolerance, relAllowed, 1e-9});
            if (std::fabs(target.expectedValue) > 1e-9) {
                chk.errorPct = (absErr / std::fabs(target.expectedValue)) * 100.0;
            } else {
                chk.errorPct = (absErr == 0.0) ? 0.0 : (absErr / allowed) * 100.0;
            }
            chk.passed = (absErr <= allowed + 1e-12);
        }

        if (chk.passed) {
            ++ev.passedCount;
        }
        ev.checks.push_back(std::move(chk));
    }

    ev.passed = out.ok && (ev.totalCount > 0) && (ev.passedCount == ev.totalCount);

    std::ostringstream sum;
    sum.imbue(std::locale::classic());
    if (!out.ok) {
        sum << info.title << " — FALLÓ: la simulación no reportó convergencia válida (out.ok = false).";
    } else if (ev.passed) {
        sum << info.title << " — APROBADO (" << ev.passedCount << "/" << ev.totalCount
            << " criterios dentro de tolerancia).";
    } else {
        sum << info.title << " — NO APROBADO (" << ev.passedCount << "/" << ev.totalCount
            << " criterios aprobados). Fallos:";
        bool first = true;
        for (const auto& c : ev.checks) {
            if (!c.passed) {
                sum << (first ? " " : "; ") << c.metricId << " (esperado "
                    << formatFixed(c.expected, 4) << " " << c.unit << ", medido "
                    << formatFixed(c.measured, 4) << " " << c.unit << ")";
                first = false;
            }
        }
        sum << ".";
    }
    if (labId == "lab1_ohm_dci")
        sum << " Se evalúa solo el punto 6 V / 220 Ω, no el barrido ni la guía completa.";
    if (labId == "lab9_led_fuse_protection") {
        sum << " Se evalúa el estado actual del montaje, no la secuencia completa ni las tablas.";
        const auto observation = observeP9Led(labId, st, out);
        if (observation) {
            const auto& p = *observation;
            sum << " Lecturas simultáneas simuladas: GDM 1 " << formatFixed(p.gdm1Volts, 4)
                << " V entre contactos; GDM 2 " << formatFixed(p.gdm2Amps*1000., 3)
                << " mA en la rama; cursor " << formatFixed(p.cursorPct, 1) << " %, umbral de encendido "
                << formatFixed(p.onCurrentA*1000., 1) << " mA, potencia nominal "
                << formatFixed(p.ratedPowerW*1000., 1) << " mW.";
            if (p.ledOpen)
                sum << " LED abierto por el fallo simulado observado. La rama del voltímetro aún conduce "
                    << formatFixed(p.gdm2RawAmps*1.e6, 3) << " µA (antes de redondear).";
            else
                sum << (p.emitting ? " LED encendido." : " LED apagado, rama no abierta.")
                    << " Corriente del LED: " << formatFixed(p.ledAmps*1000., 3)
                    << " mA; potencia estimada " << formatFixed(p.ledPowerW*1000., 3) << " mW.";
        }
        const auto* led = findCompById(st, "LED_BLUE");
        const auto* diag = findDiagById(out, "LED_BLUE");
        if (out.ok && led && diag && led->ratedPowerW == kP9LedLearningRatingW &&
            led->ledOnCurrentA == kP9LedOnCurrentA && !diag->openBranch &&
            std::isfinite(diag->currentA) && diag->currentA > 0.0 && diag->ledLight == 0.0)
            sum << " Apagado óptico: todavía circulan " << formatFixed(diag->currentA * 1000.0, 3)
                << " mA por el LED; el indicador de luz no mide continuidad.";
    }
    if ((labId == "proyecto1_lm3914" || labId == "proyecto1_portatil_5v") && lmRes) {
        if (lmRes->has_value()) {
            const auto& r = lmRes->value();
            if (!r.supplyValid) sum << " [LM3914: alimentación insuficiente para regular.]";
            else sum << " [LM3914, macromodelo: Vref=" << formatFixed(r.referenceVoltage, 2)
                     << " V, LEDs=" << r.litCount << "/10, Tj="
                     << formatFixed(r.power.estimatedJunctionCelsius, 1) << " C; CH2="
                     << formatFixed(out.psuCh2Vout, 3) << " V]";
        } else {
            sum << " [LM3914 error: " << lmRes->error() << "]";
        }
    }
    if (out.ok && ev.passedCount + 1 == ev.totalCount) {
        for (const auto& c : ev.checks) {
            if (c.passed) continue;
            if (dividerP7(labId) && c.metricId == "scope.ch1_vpp" &&
                std::fabs(c.measured - (10. * 800. / 850.)) < .05)
                sum << " Límite del Hantek modelado frente a la guía que cita Agilent: "
                       "20 Vpp en vacío, 18,82 Vpp sobre la carga y aproximadamente 9,41 Vpp en CH1.";
            if (singleP2(labId) && c.metricId == "dmm.single_burden_pct")
                sum << " Revise el shunt del modelo y el que informa el multímetro antes de atribuir el fallo al montaje.";
        }
    }
    ev.summary = sum.str();
    return ev;
}

std::string tecLabsCatalogToJson() {
    const auto& catalog = tecLabsCatalog();
    std::ostringstream os;
    os.imbue(std::locale::classic());

    os << "{";
    os << "\"course\":\"EL-2110 Laboratorio de Circuitos Electricos\",";
    os << "\"count\":" << catalog.size() << ",";
    os << "\"labs\":[";
    for (std::size_t i = 0; i < catalog.size(); ++i) {
        const auto& lab = catalog[i];
        if (i > 0) os << ",";
        os << "{";
        os << "\"id\":" << jsonEscape(lab.id) << ",";
        os << "\"labNumber\":" << lab.labNumber << ",";
        os << "\"title\":" << jsonEscape(lab.title) << ",";
        os << "\"pdfSource\":" << jsonEscape(lab.pdfSource) << ",";
        os << "\"objectives\":" << jsonEscape(lab.objectives) << ",";

        os << "\"procedureSteps\":[";
        for (std::size_t s = 0; s < lab.procedureSteps.size(); ++s) {
            if (s > 0) os << ",";
            os << jsonEscape(lab.procedureSteps[s]);
        }
        os << "],";

        os << "\"targets\":[";
        for (std::size_t t = 0; t < lab.targets.size(); ++t) {
            const auto& tgt = lab.targets[t];
            if (t > 0) os << ",";
            os << "{";
            os << "\"metricId\":" << jsonEscape(tgt.metricId) << ",";
            os << "\"label\":" << jsonEscape(tgt.label) << ",";
            os << "\"expectedValue\":" << formatJsonNum(tgt.expectedValue) << ",";
            os << "\"tolerancePct\":" << formatJsonNum(tgt.tolerancePct) << ",";
            os << "\"absTolerance\":" << formatJsonNum(tgt.absTolerance) << ",";
            os << "\"unit\":" << jsonEscape(tgt.unit);
            os << "}";
        }
        os << "]";
        os << "}";
    }
    os << "]";
    os << "}";
    return os.str();
}

std::string tecLabEvaluationToJson(const TecLabEvaluation& ev) {
    std::ostringstream os;
    os.imbue(std::locale::classic());

    os << "{";
    os << "\"labId\":" << jsonEscape(ev.labId) << ",";
    os << "\"title\":" << jsonEscape(ev.title) << ",";
    os << "\"passed\":" << (ev.passed ? "true" : "false") << ",";
    os << "\"passedCount\":" << ev.passedCount << ",";
    os << "\"totalCount\":" << ev.totalCount << ",";
    os << "\"summary\":" << jsonEscape(ev.summary) << ",";
    if (ev.vtc) {
        const auto& sweep = *ev.vtc;
        os << "\"vtc\":{\"acquired\":" << (sweep.acquired ? "true" : "false")
           << ",\"requestedSamples\":" << sweep.requestedSamples
           << ",\"elapsedMs\":" << formatJsonNum(sweep.elapsedMs)
           << ",\"backend\":" << jsonEscape(sweep.backend)
           << ",\"input\":\"GPE CH2\",\"output\":\"GDM DCV\",\"units\":\"V\""
           << ",\"reason\":" << jsonEscape(sweep.reason)
           << ",\"samples\":[";
        for (std::size_t i = 0; i < sweep.samples.size(); ++i) {
            if (i > 0) os << ",";
            const auto& sample = sweep.samples[i];
            os << "{\"vinV\":" << formatJsonNum(sample.vinV)
               << ",\"voutV\":" << formatJsonNum(sample.voutV)
               << ",\"gdmRangeV\":" << formatJsonNum(sample.gdmRangeV)
               << ",\"gdmInputOhms\":" << formatJsonNum(sample.gdmInputOhms) << "}";
        }
        os << "],\"margins\":";
        if (const auto& m = sweep.margins) {
            os << "{\"vilV\":" << formatJsonNum(m->vLowInV)
               << ",\"vihV\":" << formatJsonNum(m->vHighInV)
               << ",\"vohV\":" << formatJsonNum(m->vHighOutV)
               << ",\"volV\":" << formatJsonNum(m->vLowOutV)
               << ",\"nmlV\":" << formatJsonNum(m->lowMarginV)
               << ",\"nmhV\":" << formatJsonNum(m->highMarginV) << "}";
        } else {
            os << "null";
        }
        os << "},";
    }
    if (ev.powerFactor) {
        const auto& r = *ev.powerFactor;
        const auto writePower = [&](const std::optional<TecAcLoadPower>& data) {
            if (!data) {
                os << "null";
                return;
            }
            os << "{\"vRms\":" << formatJsonNum(data->vRms)
               << ",\"iRms\":" << formatJsonNum(data->iRms)
               << ",\"pW\":" << formatJsonNum(data->pW)
               << ",\"qVar\":" << formatJsonNum(data->qVar)
               << ",\"sVA\":" << formatJsonNum(data->sVA)
               << ",\"pf\":" << formatJsonNum(data->pf)
               << ",\"sampleRateHz\":" << formatJsonNum(data->sampleRateHz)
               << ",\"cycles\":" << data->cycles << "}";
        };
        os << "\"powerFactor\":{\"voltage\":\"GDS CH2 ADC\",\"current\":\"(GDS CH1 ADC - GDS CH2 ADC) / shuntOhms\""
           << ",\"meteringPoint\":\"load terminals, includes CH2 probe burden\""
           << ",\"reactiveConvention\":\"fundamental Q, positive inductive\""
           << ",\"shuntOhms\":" << formatJsonNum(r.shuntOhms)
           << ",\"frequencyHz\":" << formatJsonNum(r.frequencyHz)
           << ",\"elapsedMs\":" << formatJsonNum(r.elapsedMs)
           << ",\"backend\":" << jsonEscape(r.backend)
           << ",\"reason\":" << jsonEscape(r.reason)
           << ",\"before\":";
        writePower(r.before);
        os << ",\"after\":";
        writePower(r.after);
        os << "},";
    }
    if (ev.filterResponse) {
        const auto& r = *ev.filterResponse;
        const auto point = [&](const TecFilterPoint& m) {
            os << "{\"frequencyHz\":" << formatJsonNum(m.frequencyHz)
               << ",\"gain\":" << formatJsonNum(m.gain)
               << ",\"phaseDeg\":" << formatJsonNum(m.phaseDeg) << "}";
        };
        os << "\"filterResponse\":{\"reference\":\"CH2 / CH1\",\"scopeAcquisition\":\"GDS ADC fundamental, two periods\""
           << ",\"scopeBackend\":" << jsonEscape(r.scopeBackend)
           << ",\"acBackend\":" << jsonEscape(r.acBackend)
           << ",\"elapsedMs\":" << formatJsonNum(r.elapsedMs)
           << ",\"reason\":" << jsonEscape(r.reason)
           << ",\"scopeStopband\":";
        if (r.scopeStopband) point(*r.scopeStopband); else os << "null";
        os << ",\"scopePassband\":";
        if (r.scopePassband) point(*r.scopePassband); else os << "null";
        if (r.scopeUpperPassband) {
            os << ",\"scopeUpperPassband\":";
            point(*r.scopeUpperPassband);
        }
        os << ",\"ac\":[";
        for (std::size_t i = 0; i < r.ac.size(); ++i) {
            if (i > 0) os << ",";
            point(r.ac[i]);
        }
        os << "]},";
    }
    os << "\"checks\":[";
    for (std::size_t i = 0; i < ev.checks.size(); ++i) {
        const auto& c = ev.checks[i];
        if (i > 0) os << ",";
        os << "{";
        os << "\"metricId\":" << jsonEscape(c.metricId) << ",";
        os << "\"label\":" << jsonEscape(c.label) << ",";
        os << "\"expected\":" << formatJsonNum(c.expected) << ",";
        os << "\"measured\":" << formatJsonNum(c.measured) << ",";
        os << "\"errorPct\":" << formatJsonNum(c.errorPct) << ",";
        os << "\"passed\":" << (c.passed ? "true" : "false") << ",";
        os << "\"unit\":" << jsonEscape(c.unit);
        os << "}";
    }
    os << "]";
    os << "}";
    return os.str();
}

} // namespace lab::electronics
