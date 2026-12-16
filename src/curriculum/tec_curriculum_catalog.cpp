#include "curriculum/tec_curriculum_catalog.h"
#include "bench_display_nets.h"
#include "breadboard_verify.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cmath>
#include <complex>
#include <cstdio>
#include <limits>
#include <map>
#include <numbers>
#include <set>
#include <sstream>

namespace lab::curriculum {

namespace {

std::string jsonEsc(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (unsigned char c : s) {
        switch (c) {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned>(c));
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(c));
                }
        }
    }
    return out;
}

std::string toLowerAscii(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// Helper para crear un LabBenchState limpio de partida para prácticas adicionales
lab::LabBenchState emptyBench(const std::string& expId) {
    lab::LabBenchState st;
    st.presetId = 5; // mesa limpia
    st.tecLabId = expId;
    st.solverBackend = "mna";
    st.psu.on = true;
    st.psu.ch1On = true;
    st.psu.ch2On = false;
    st.psu.voltage = 10.0;
    st.psu.ilimit = 1.0;
    st.gen.on = false;
    st.genPower = true;
    st.scope.run = true;
    st.scope.ch1On = true;
    st.scope.ch2On = false;
    st.scope.probe1 = "10x";
    st.scope.screenAttn1 = 10;
    st.scope.probe2 = "off";
    st.scope.screenAttn2 = 10;
    st.dmm.mode = "DCV";
    return st;
}

lab::BenchComp mkComp(const std::string& id, const std::string& kind,
                      const std::string& a, const std::string& b,
                      double nominal, const std::string& subtype = "",
                      double param2 = 0.0,
                      const std::string& c = "", const std::string& d = "", const std::string& e = "") {
    lab::BenchComp comp;
    comp.id = id;
    comp.kind = kind;
    comp.a = a;
    comp.b = b;
    comp.c = c;
    comp.d = d;
    comp.e = e;
    comp.nominal = nominal;
    comp.actual = nominal;
    comp.tolPct = 0.0;
    comp.subtype = subtype;
    comp.param2 = param2;
    comp.ratedPowerW = 1.0;
    comp.ratingV = 50.0;
    return comp;
}

lab::BenchWire mkWire(const std::string& id, const std::string& a, const std::string& b, int color = 0) {
    lab::BenchWire w;
    w.id = id;
    w.a = a;
    w.b = b;
    w.color = color;
    return w;
}

double extractMetric(const std::string& metricId, const lab::LabBenchState& st, const lab::LabBenchOutput& out) {
    // A missing measurement is not 0. In particular, a disconnected channel
    // must not pass a deeply attenuated filter or a low logic output.
    constexpr double absent = std::numeric_limits<double>::quiet_NaN();
    if (!out.ok || !out.dc.ok) return absent;
    if (metricId == "dmm_v" || metricId == "dmm_i_ma") {
        const bool current = metricId == "dmm_i_ma";
        if (!out.dmmConnected || out.dmmMain.overload || out.jackMismatch ||
            st.dmm.hold || st.dmm.rel || st.dmm.mode != (current ? "DCI" : "DCV") ||
            (current && st.dmm.fuseOpen)) return absent;
    }
    if ((metricId == "psu_v" || metricId == "psu_i_ma") &&
        (!st.psu.on || !st.psu.ch1On || !out.psuCh1Connected)) return absent;
    const bool both = metricId == "vout_div_vin" || metricId == "phase21_deg";
    if ((both || metricId.starts_with("ch1_")) &&
        (!st.scope.ch1On || !out.ch1Connected || st.scope.probe1 == "off" ||
         out.ch1Acq.aliased || out.ch1Acq.samples.empty())) return absent;
    if ((both || metricId.starts_with("ch2_")) &&
        (!st.scope.ch2On || !out.ch2Connected || st.scope.probe2 == "off" ||
         out.ch2Acq.aliased || out.ch2Acq.samples.empty())) return absent;
    if (metricId == "dmm_v") return out.dmmMain.value;
    if (metricId == "dmm_i_ma") return out.dmmMain.value * 1e3;
    if (metricId == "psu_v") return out.psuVout;
    if (metricId == "psu_i_ma") return out.psuIout * 1e3;
    if (metricId == "ch1_dc") return out.ch1DisplayedDc;
    if (metricId == "ch1_vpp") return out.ch1Acq.stats.vpp;
    if (metricId == "ch1_rms") return out.ch1Acq.stats.rms;
    if (metricId == "ch1_freq") return out.ch1Acq.stats.freq > 0 ? out.ch1Acq.stats.freq : absent;
    if (metricId == "ch2_dc") return out.ch2DisplayedDc;
    if (metricId == "ch2_vpp") return out.ch2Acq.stats.vpp;
    if (metricId == "ch2_rms") return out.ch2Acq.stats.rms;
    if (metricId == "phase21_deg") {
        const double a = out.ch1Acq.stats.vpp, b = out.ch2Acq.stats.vpp;
        return std::isfinite(a) && std::isfinite(b) && a > 1e-6 && b > 1e-6
            ? out.phase21Deg : absent;
    }
    if (metricId == "ch1_vmax") return out.ch1Acq.stats.vmax;
    if (metricId == "ch1_vmin") return out.ch1Acq.stats.vmin;
    if (metricId == "ch1_mean") return out.ch1Acq.stats.mean;
    if (metricId == "vout_div_vin") {
        const double vin = out.ch1Acq.stats.vpp;
        if (!std::isfinite(vin) || vin <= 1e-6 || out.ch2Acq.stats.vpp < 0) return absent;
        return out.ch2Acq.stats.vpp / vin;
    }
    if (metricId == "power_load_mw") {
        for (const auto& cd : out.compDiags) {
            if (cd.id == "RL" || cd.id == "R_LOAD") {
                return std::abs(cd.thermal.powerW) * 1e3;
            }
        }
        return absent;
    }
    if (metricId.rfind("comp_v:", 0) == 0) {
        const std::string cid = metricId.substr(7);
        for (const auto& cd : out.compDiags) {
            if (cd.id == cid) return cd.voltageV;
        }
        return absent;
    }
    if (metricId.rfind("comp_i_ma:", 0) == 0) {
        const std::string cid = metricId.substr(10);
        for (const auto& cd : out.compDiags) {
            if (cd.id == cid) return cd.currentA * 1e3;
        }
        return absent;
    }
    return absent;
}

using Measurements = std::map<std::string, double>;

std::string mux4Hole(int column, int row) {
    return "H:" + std::to_string(column) + ":" + std::to_string(row);
}

std::string mux4Throw(int input, bool high) {
    return mux4Hole(2 + input % 2, (high ? 55 : 58) + input / 2);
}

std::string cmosRowKey(int row, int inputs) {
    std::string key = "cmos_v:";
    for (int i = inputs - 1; i >= 0; --i) key.push_back(row & (1 << i) ? '1' : '0');
    return key;
}

// Exercise the actual jumpers on a copy of the student's circuit. Keep the
// transistors, load, wire faults, meter, current limit and solver selection.
// The row currently plugged in uses its live DMM reading, not a recalculation.
Measurements cmosTable(const LabBenchState& st, const LabBenchOutput& live, int inputCount = 2,
                       bool outputInverter = false, const std::string& thirdHigh = "H:0:19") {
    const auto dcv = [](const LabBenchState& state, const LabBenchOutput& result) {
        if (!result.dc.converged || !result.psuCh1Connected || result.psuCC ||
            !(result.psuVout >= 4.8 && result.psuVout <= 5.2))
            return std::numeric_limits<double>::quiet_NaN();
        return extractMetric("dmm_v", state, result);
    };
    const double present = dcv(st, live);
    if (!std::isfinite(present) || !st.psu.on || !st.psu.ch1On) return {};
    const auto hasChip = [&](const std::string& id) {
        const auto it = std::find_if(st.comps.begin(), st.comps.end(),
                                    [&](const auto& c) { return c.id == id; });
        return it != st.comps.end() && it->kind == (id[1] == 'P' ? "PMOS" : "NMOS") &&
               !it->c.empty() && !it->pinADisconnected && !it->pinBDisconnected &&
               it->lifted.empty() && it->failure.empty();
    };
    if (inputCount == 6) {
        for (int i = 0; i < 8; ++i)
            if (!hasChip("MP" + std::to_string(i)) || !hasChip("MN" + std::to_string(i))) return {};
    } else {
        const std::array<const char*, 8> chips{"MP1", "MP2", "MN1", "MN2", "MP3", "MN3", "MP4", "MN4"};
        for (int chip = 0; chip < inputCount * 2 + (outputInverter ? 2 : 0); ++chip)
            if (!hasChip(chips[chip])) return {};
    }
    auto trial = st;
    // Dedicated free holes (B4/B21 for A, C4/C21 for B). Wire direction and
    // assigned names do not matter, so a manually replugged input is accepted.
    std::array<std::string, 6> low{"H:1:20", "H:2:20", "H:4:20"};
    std::array<std::string, 6> high{"H:1:3", "H:2:3", thirdHigh};
    std::array<std::string, 6> gate{"H:0:2", "H:0:6", "H:0:18"};
    if (inputCount == 6) {
        for (int i = 0; i < inputCount; ++i) {
            low[i] = mux4Throw(i, false);
            high[i] = mux4Throw(i, true);
            gate[i] = mux4Hole(2, 49 + i);
        }
    }
    std::array<std::string*, 6> selector{};
    const auto bit = [inputCount](int i) { return 1 << (inputCount - 1 - i); };
    int active = 0;
    for (auto& w : trial.wires) {
        for (int i = 0; i < inputCount; ++i) {
            auto* terminal = w.a == gate[i] ? &w.b : w.b == gate[i] ? &w.a : nullptr;
            if (!terminal) continue;
            if (selector[i] || (*terminal != low[i] && *terminal != high[i])) return {};
            selector[i] = terminal;
            if (*terminal == high[i]) active |= bit(i);
        }
    }
    for (int i = 0; i < inputCount; ++i) if (!selector[i]) return {};
    Measurements result;
    for (int row = 0; row < (1 << inputCount); ++row) {
        for (int i = 0; i < inputCount; ++i) {
            const bool value = (row & bit(i)) != 0;
            *selector[i] = value ? high[i] : low[i];
        }
        result[cmosRowKey(row, inputCount)] = row == active ? present : dcv(trial, solveBench(trial));
    }
    return result;
}

std::string cmosVtcSetupError(const LabBenchState& st) {
    if (!st.psu.on || !st.psu.ch1On || !st.psu.ch2On || st.psu.mode != 0 ||
        !std::isfinite(st.psu.voltage) || std::abs(st.psu.voltage - 5.0) > .05 || st.psu.rippleVrms != 0.0)
        return "Encienda ambos canales del GPE en modo independiente, con CH1 a 5 V sin rizado.";
    if ((st.genPower && (st.gen.on || st.gen2.on)) || !st.externalPinVoltages.empty() ||
        !st.externalPinResistances.empty())
        return "Para la curva DC deje sólo el GPE como fuente del montaje.";
    if (st.comps.size() != 3 || st.wires.size() > 64)
        return "Revise que el montaje tenga un PMOS, un NMOS y una resistencia de carga.";
    if (st.dmm.mode != "DCV" || st.dmm.lowJack || st.dmm.hold || st.dmm.rel ||
        !std::isfinite(st.dmm.manualFullScale) || st.dmm.manualFullScale < 0.0)
        return "Use el GDM en DCV por la entrada de tensión, sin HOLD ni REL.";

    const BenchComp* p = nullptr;
    const BenchComp* n = nullptr;
    const BenchComp* r = nullptr;
    std::set<std::string> ids, sockets;
    const auto hole = [](const std::string& key) {
        bool rail = false;
        int col = 0, row = 0;
        return breadboard::verify_detail::decode(key, rail, col, row);
    };
    const auto reserve = [&](const std::string& key) { return hole(key) && sockets.insert(key).second; };
    for (const auto& c : st.comps) {
        auto** role = c.kind == "PMOS" ? &p : c.kind == "NMOS" ? &n : c.kind == "R" ? &r : nullptr;
        if (!role || *role || c.id.empty() || !ids.insert(c.id).second ||
            c.pinADisconnected || c.pinBDisconnected || !c.lifted.empty() || !c.failure.empty() ||
            !std::isfinite(c.actual) || !std::isfinite(c.nominal) || !std::isfinite(c.param2) ||
            !c.d.empty() || !c.e.empty() || !reserve(c.a) || !reserve(c.b) ||
            (c.kind == "R" ? !c.c.empty() : !reserve(c.c)))
            return "Revise las patillas, los agujeros ocupados y el estado de los dos MOSFET y de la carga.";
        *role = &c;
    }
    if (!p || !n || !r || (r->actual <= 0.0 && r->nominal <= 0.0))
        return "Falta una parte del inversor cargado.";

    constexpr std::array<const char*, 4> posts{"PSU_CH1_POS", "PSU_CH1_NEG", "PSU_CH2_POS", "PSU_CH2_NEG"};
    const auto wireEnd = [&](const std::string& ep) {
        const auto key = rawNetOfEndpoint(ep);
        if (std::find(posts.begin(), posts.end(), key) != posts.end())
            return sockets.insert(key).second;
        return reserve(ep);
    };
    for (const auto& w : st.wires)
        if (!wireEnd(w.a) || !wireEnd(w.b))
            return "Hay un extremo de cable ocupado o fuera de la protoboard y los bornes GPE.";
    for (const auto* post : posts)
        if (!sockets.contains(post)) return "Conecte los cuatro bornes del GPE; las dos masas deben unirse.";
    if (!reserve(st.dmm.probeR) || !reserve(st.dmm.probeB))
        return "Conecte las dos puntas del GDM en agujeros libres de la protoboard.";

    const BoardNets board(st);
    const auto root = [&](const std::string& ep) { return board.root(rawNetOfEndpoint(ep)); };
    const auto vdd = root(posts[0]), common = root(posts[1]), vin = root(posts[2]), vout = root(p->a);
    const std::set<std::string> roots{vdd, common, vin, vout};
    if (roots.size() != 4 || root(posts[3]) != common || root(p->c) != vdd ||
        root(n->c) != common || root(p->b) != vin || root(n->b) != vin || root(n->a) != vout ||
        root(st.dmm.probeR) != vout || root(st.dmm.probeB) != common ||
        !((root(r->a) == vout && root(r->b) == common) || (root(r->b) == vout && root(r->a) == common)))
        return "Separe VDD, entrada, salida y masa: CH2 a ambas puertas y el GDM entre drenadores y masa.";
    for (const auto& w : st.wires)
        if (!roots.contains(root(w.a))) return "Hay un puente fuera de las cuatro redes del inversor.";

    const auto scopePair = [&](const auto& probe, const auto& tip, const auto& gnd, bool clamp) {
        if (probe == "off" || (tip.empty() && gnd.empty())) return true;
        return !clamp && reserve(tip) && reserve(gnd) && roots.contains(root(tip)) && root(gnd) == common;
    };
    if (!scopePair(st.scope.probe1, st.scope.tip1, st.scope.gnd1, st.scope.ch1CurrentProbe) ||
        !scopePair(st.scope.probe2, st.scope.tip2, st.scope.gnd2, st.scope.ch2CurrentProbe))
        return "Si usa una punta GDS, conéctela en contactos libres y con su retorno a la masa común.";
    return {};
}

electronics::TecVtcSweep measureCmosVtc(const LabBenchState& st, const LabBenchOutput& live) {
    using Clock = std::chrono::steady_clock;
    constexpr int intervals = 40;
    constexpr double maxVin = 5.0;
    electronics::TecVtcSweep sweep;
    sweep.requestedSamples = intervals + 1;
    const auto start = Clock::now();
    const auto done = [&](std::string reason = {}) {
        sweep.reason = std::move(reason);
        sweep.elapsedMs = std::chrono::duration<double, std::milli>(Clock::now()-start).count();
        return sweep;
    };
    const auto setupError = cmosVtcSetupError(st);
    if (!setupError.empty()) return done(setupError);
    const auto usable = [&](const LabBenchOutput& point) {
        return point.ok && point.dc.ok && point.dc.converged && point.psuCh1Connected && point.psuCh2Connected &&
               !point.psuCC && !point.psuCh2CC && std::abs(point.psuVout - maxVin) <= .08 &&
               !point.solverCheck.fallbackUsed && !point.solverCheck.active.empty() &&
               std::isfinite(point.psuCh2Vout) &&
               std::isfinite(extractMetric("dmm_v", st, point)) &&
               std::isfinite(point.dmmMain.fullScale) && point.dmmMain.fullScale > 0.0 &&
               std::isfinite(point.dmmMain.inputOhms) && point.dmmMain.inputOhms > 0.0;
    };
    if (!usable(live))
        return done("La lectura DC actual no es válida. Revise el GDM, el límite de corriente y el motor.");
    auto trial = st;
    std::vector<numerics::VtcSample> curve;
    std::vector<electronics::TecVtcSample> records;
    curve.reserve(sweep.requestedSamples);
    records.reserve(sweep.requestedSamples);
    for (int i = 0; i <= intervals; ++i) {
        trial.psu.ch2Voltage = maxVin * i / intervals;
        const auto out = solveBench(trial);
        if (!usable(out) || out.solverCheck.active != live.solverCheck.active ||
            std::abs(out.psuCh2Vout - trial.psu.ch2Voltage) > .005)
            return done("Lectura inválida en el punto " + std::to_string(i+1) + " de " +
                        std::to_string(sweep.requestedSamples) +
                        ": revise rango del GDM, corriente del GPE y convergencia.");
        const double vout = extractMetric("dmm_v", trial, out);
        curve.push_back({out.psuCh2Vout, vout});
        records.push_back({out.psuCh2Vout, vout, out.dmmMain.fullScale, out.dmmMain.inputOhms});
    }
    sweep.backend = live.solverCheck.active;
    sweep.samples = std::move(records);
    sweep.acquired = true;
    sweep.margins = numerics::measuredVtcMargins(curve);
    if (!sweep.margins) return done("La curva no tiene dos cruces únicos de pendiente −1 y márgenes positivos.");
    return done();
}

struct PowerFactorSetup {
    double shuntOhms = 0.0;
    std::optional<std::size_t> capacitor;
};

std::expected<PowerFactorSetup, std::string> powerFactorSetup(const LabBenchState& st) {
    if (st.psu.on || !st.genPower || !st.gen.on || st.gen2.on || st.gen.wave != "sine" ||
        st.gen.load50 || !std::isfinite(st.gen.freq) || !std::isfinite(st.gen.vpp) ||
        !std::isfinite(st.gen.offset) || !std::isfinite(st.gen.phaseDeg) ||
        std::abs(st.gen.freq - 60.0) > .05 || std::abs(st.gen.vpp - 10.0) > .25 ||
        std::abs(st.gen.offset) > .01 || !st.externalPinVoltages.empty() || !st.externalPinResistances.empty())
        return std::unexpected("Use sólo Hantek CH1: seno de 10 Vpp a 60 Hz, nivel High-Z y sin offset.");

    const auto& sc = st.scope;
    const auto probeScale = [](const auto& probe) {
        return probe == "10x" ? 10 : (probe == "1x" || probe == "bnc") ? 1 : 0;
    };
    if (!sc.run || acVoltageProbeError(sc, 1) || acVoltageProbeError(sc, 2) ||
        sc.screenAttn1 != probeScale(sc.probe1) || sc.screenAttn2 != probeScale(sc.probe2) ||
        sc.coupling1 != 0 || sc.coupling2 != 0 || sc.invert1 || sc.invert2 ||
        !std::isfinite(sc.sdiv) || sc.sdiv <= 0.0 ||
        !std::isfinite(sc.vdiv1) || !std::isfinite(sc.vdiv2) || sc.vdiv1 <= 0.0 || sc.vdiv2 <= 0.0)
        return std::unexpected("Use el GDS en RUN con ambas sondas de tensión en DC, atenuación correcta y sin invertir.");
    if (!st.dmm.probeR.empty() || !st.dmm.probeB.empty() || st.comps.size() < 3 ||
        st.comps.size() > 4 || st.wires.size() > 64)
        return std::unexpected("Use únicamente el shunt, la rama RL y su capacitor paralelo, sin el multímetro conectado.");

    std::set<std::string> sockets, ids;
    const auto hole = [&](const std::string& ep) {
        bool rail = false;
        int col = 0, row = 0;
        return breadboard::verify_detail::decode(ep, rail, col, row) && sockets.insert(ep).second;
    };
    const auto wireEnd = [&](const std::string& ep) {
        const auto key = rawNetOfEndpoint(ep);
        return key == "GEN_OUT" || key == "GEN_GND" ? sockets.insert(key).second : hole(ep);
    };
    for (const auto& w : st.wires)
        if (!wireEnd(w.a) || !wireEnd(w.b))
            return std::unexpected("Hay un cable en un contacto ocupado o fuera de la protoboard y del Hantek.");
    if (!sockets.contains("GEN_OUT") || !sockets.contains("GEN_GND") ||
        !hole(sc.tip1) || !hole(sc.gnd1) || !hole(sc.tip2) || !hole(sc.gnd2))
        return std::unexpected("Conecte ambos cables Hantek y las dos sondas GDS en agujeros libres.");

    const BoardNets board(st);
    const auto node = [&](const auto& ep) { return board.root(rawNetOfEndpoint(ep)); };
    const auto source = node("GEN_OUT"), common = node("GEN_GND"), load = node(sc.tip2);
    if (source == common || load == common || load == source || node(sc.tip1) != source ||
        node(sc.gnd1) != common || node(sc.gnd2) != common)
        return std::unexpected("Mida CH1 antes del shunt y CH2 sobre la carga, con ambos retornos al común del Hantek.");

    const auto joins = [&](const BenchComp& c, const auto& a, const auto& b) {
        const auto x = node(c.a), y = node(c.b);
        return (x == a && y == b) || (x == b && y == a);
    };
    const auto value = [](const BenchComp& c) { return c.actual > 0.0 ? c.actual : c.nominal; };
    PowerFactorSetup ret;
    const BenchComp* resistance = nullptr;
    const BenchComp* inductance = nullptr;
    const auto badLoad = [] {
        return std::unexpected<std::string>("Separe shunt, carga y común; R y L deben ir en serie y el C en paralelo sobre ambos.");
    };
    for (std::size_t i = 0; i < st.comps.size(); ++i) {
        const auto& c = st.comps[i];
        if (c.id.empty() || !ids.insert(c.id).second || !hole(c.a) || !hole(c.b) ||
            !c.c.empty() || !c.d.empty() || !c.e.empty() || !c.lifted.empty() ||
            c.pinADisconnected || c.pinBDisconnected || !c.failure.empty() ||
            !std::isfinite(c.nominal) || !std::isfinite(c.actual) || value(c) <= 0.0)
            return std::unexpected("Revise patillas, valores y estado del shunt y la carga.");
        if (c.kind == "R" && joins(c, source, load) && ret.shuntOhms == 0.0) ret.shuntOhms = value(c);
        else if (c.kind == "R" && !resistance) resistance = &c;
        else if (c.kind == "L" && !inductance) inductance = &c;
        else if (c.kind == "C" && !ret.capacitor && joins(c, load, common) &&
                 std::isfinite(c.esr) && c.esr >= 0.0) ret.capacitor = i;
        else return badLoad();
    }
    if (ret.shuntOhms < 1e-3 || !resistance || !inductance) return badLoad();
    const auto resA = node(resistance->a);
    const auto mid = resA == load || resA == common ? node(resistance->b) : resA;
    const std::set<std::string> nets{source, common, load, mid};
    const bool seriesRL = (joins(*resistance, load, mid) && joins(*inductance, mid, common)) ||
                          (joins(*inductance, load, mid) && joins(*resistance, mid, common));
    if (nets.size() != 4 || !seriesRL)
        return badLoad();
    for (const auto& w : st.wires)
        if (!nets.contains(node(w.a))) return badLoad();
    return ret;
}

// Compute load power from two whole periods of the simultaneous CH1/CH2
// records *after* the GDS ADC. The source frequency is known; use the same
// integration window on both traces. Rounding independently to an integer
// number of samples would perturb the small Q of a compensated load.
std::optional<electronics::TecAcLoadPower> powerFromScope(
    const LabBenchOutput& out, double frequency, double shunt) {
    const auto& a = out.ch1Acq;
    const auto& b = out.ch2Acq;
    const auto count = a.samples.size();
    if (!out.ok || !out.dc.ok || !out.dc.converged || !out.tr.ok ||
        !out.tr.final.ok || !out.tr.final.converged || !out.ch1Connected || !out.ch2Connected ||
        out.solverCheck.fallbackUsed || out.solverCheck.active.empty() || a.clipped || b.clipped ||
        a.aliased || b.aliased || count != b.samples.size() || count < 3 ||
        !std::isfinite(a.dt) || a.dt <= 0.0 || a.dt != b.dt) return std::nullopt;
    const double period = 1.0 / (a.dt * frequency); // samples per source period
    const double end = static_cast<double>(count - 1);
    if (period < 32.0 || 2.0 * period > end) return std::nullopt;

    struct Moments {
        double vv = 0.0, ii = 0.0, p = 0.0, q = 0.0;
    };
    const auto onePeriod = [&](double start, double finish) -> std::optional<Moments> {
        Moments m;
        double vc = 0.0, vs = 0.0, ic = 0.0, is = 0.0;
        for (auto j = static_cast<std::size_t>(std::max(0.0, start)); j + 1 < count && j < finish; ++j) {
            const double left = std::max(0.0, start - j);
            const double right = std::min(1.0, finish - j);
            const double v0 = std::lerp(b.samples[j], b.samples[j+1], left);
            const double v1 = std::lerp(b.samples[j], b.samples[j+1], right);
            const double i0 = (std::lerp(a.samples[j], a.samples[j+1], left) - v0) / shunt;
            const double i1 = (std::lerp(a.samples[j], a.samples[j+1], right) - v1) / shunt;
            if (!std::isfinite(v0) || !std::isfinite(v1) || !std::isfinite(i0) || !std::isfinite(i1))
                return std::nullopt;
            const double weight = (right-left) / (6.0 * period);
            m.vv += 2.0*weight*(v0*v0 + v0*v1 + v1*v1);
            m.ii += 2.0*weight*(i0*i0 + i0*i1 + i1*i1);
            m.p += weight*(2.0*v0*i0 + v0*i1 + v1*i0 + 2.0*v1*i1);
            // Fundamental quadrature, not sqrt(S^2-P^2), which loses the
            // sign and mistakes ADC noise/harmonics for reactive current.
            const double phase = 2.0 * std::numbers::pi * (j + .5*(left+right) - start) / period;
            const double v = 3.0*weight*(v0+v1), i = 3.0*weight*(i0+i1);
            vc += v*std::cos(phase); vs += v*std::sin(phase);
            ic += i*std::cos(phase); is += i*std::sin(phase);
        }
        m.q = 2.0 * (vc*is - vs*ic); // positive when current lags voltage
        return m;
    };
    const auto first = onePeriod(end - 2.0*period, end - period);
    const auto last = onePeriod(end - period, end);
    if (!first || !last || std::abs(first->p - last->p) > .0015 || std::abs(first->q - last->q) > .0015)
        return std::nullopt;
    const double vrms = std::sqrt(.5*(first->vv + last->vv));
    const double irms = std::sqrt(.5*(first->ii + last->ii));
    const double apparent = vrms*irms;
    const double active = .5*(first->p + last->p), reactive = .5*(first->q + last->q);
    if (!std::isfinite(apparent) || !std::isfinite(active) || !std::isfinite(reactive) ||
        !(apparent > 1e-6) || !(active > 0.0) || active > apparent*(1.0 + 1e-12))
        return std::nullopt;
    return electronics::TecAcLoadPower{vrms, irms, active, reactive, apparent, active/apparent, 1.0/a.dt, 2};
}

electronics::TecPowerFactorComparison measurePowerFactor(const LabBenchState& st, const LabBenchOutput& live) {
    using Clock = std::chrono::steady_clock;
    electronics::TecPowerFactorComparison result;
    const auto start = Clock::now();
    const auto done = [&](std::string reason = {}) {
        result.reason = std::move(reason);
        result.elapsedMs = std::chrono::duration<double, std::milli>(Clock::now()-start).count();
        return result;
    };
    const auto setup = powerFactorSetup(st);
    if (!setup) return done(setup.error());
    result.shuntOhms = setup->shuntOhms;
    result.frequencyHz = st.gen.freq;
    const auto acquired = powerFromScope(live, st.gen.freq, setup->shuntOhms);
    if (!acquired)
        return done("Faltan dos períodos estables y simultáneos del GDS. Revise ambas trazas, el recorte y la base de tiempo.");
    result.backend = live.solverCheck.active;
    if (!setup->capacitor) {
        result.before = acquired; // real live uncompensated case; there is no corrected measurement
        return done("Falta el capacitor de compensación. Se midió sólo el montaje RL sin compensar.");
    }
    result.after = acquired;
    auto trial = st;
    trial.comps.erase(trial.comps.begin() + static_cast<std::ptrdiff_t>(*setup->capacitor));
    const auto baseline = solveBench(trial);
    if (baseline.solverCheck.active != result.backend)
        return done("La referencia sin el capacitor no se obtuvo con el mismo motor.");
    result.before = powerFromScope(baseline, st.gen.freq, setup->shuntOhms);
    if (!result.before) return done("No se pudo medir la referencia sin el capacitor con las mismas sondas.");
    return done();
}

bool hasChebyshevWiring(const LabBenchState& st) {
    const auto& s = st.scope;
    const auto attn = [](const std::string& p) { return p == "10x" ? 10 : (p == "1x" || p == "bnc") ? 1 : 0; };
    const auto near = [](double a, double b, double tol) { return std::isfinite(a) && std::abs(a-b) <= tol; };
    if (!st.psu.on || !st.psu.ch1On || !st.psu.ch2On || st.psu.mode != 0 || st.psu.rippleVrms != 0.0 ||
        !near(st.psu.voltage,12.,.1) || !near(st.psu.ch2Voltage,12.,.1) || st.transistorLevelIcs ||
        !st.genPower || !st.gen.on || st.gen2.on || st.gen.load50 || st.gen.wave != "sine" ||
        !near(st.gen.freq,1e4,1.) || !near(st.gen.vpp,2.,.1) || !near(st.gen.offset,0.,.005) ||
        !std::isfinite(st.gen.phaseDeg) || !st.externalPinVoltages.empty() || !st.externalPinResistances.empty() ||
        !s.run || acVoltageProbeError(s,1) || acVoltageProbeError(s,2) ||
        s.screenAttn1 != attn(s.probe1) || s.screenAttn2 != attn(s.probe2) ||
        s.coupling1 != 0 || s.coupling2 != 0 || s.invert1 || s.invert2 ||
        !st.dmm.probeR.empty() || !st.dmm.probeB.empty() || st.comps.size() != 7 || st.wires.size() > 64)
        return false;
    const BoardNets board(st);
    const auto net = [&](const std::string& ep) { return board.root(rawNetOfEndpoint(ep)); };
    constexpr std::array<const char*,6> posts{"GEN_OUT","GEN_GND","PSU_CH1_POS","PSU_CH1_NEG","PSU_CH2_POS","PSU_CH2_NEG"};
    std::set<std::string> sockets, ids;
    const auto hole = [&](const std::string& ep) {
        bool rail=false; int col=0,row=0;
        return breadboard::verify_detail::decode(ep,rail,col,row) && sockets.insert(ep).second;
    };
    const auto end = [&](const std::string& ep) {
        const auto key = rawNetOfEndpoint(ep);
        return std::find(posts.begin(),posts.end(),key) != posts.end() ? sockets.insert(key).second : hole(ep);
    };
    for (const auto& w : st.wires) if (!end(w.a) || !end(w.b)) return false;
    for (const auto* post : posts) if (!sockets.contains(post)) return false;
    if (!hole(s.tip1) || !hole(s.tip2) || !hole(s.gnd1) || !hole(s.gnd2)) return false;
    std::vector<const BenchComp*> cs, rs;
    const BenchComp* u = nullptr;
    for(const auto& c : st.comps) {
        if (c.id.empty() || !ids.insert(c.id).second || !hole(c.a) || !hole(c.b) ||
            c.pinADisconnected || c.pinBDisconnected || !c.lifted.empty() || !c.failure.empty() ||
            !std::isfinite(c.nominal) || !std::isfinite(c.actual) || !std::isfinite(c.param2))
            return false;
        if (c.kind == "OPAMP" && c.subtype == "LM741" && !u && hole(c.c) && hole(c.d) && hole(c.e)) u = &c;
        else if ((c.kind == "C" || c.kind == "R") && c.c.empty() && c.d.empty() && c.e.empty() &&
                 (c.actual > 0.0 || c.nominal > 0.0)) {
            if (c.kind == "C" && (!std::isfinite(c.esr) || c.esr < 0.0)) return false;
            (c.kind == "R" ? rs : cs).push_back(&c);
        } else return false;
    }
    if (!u || rs.size()!=4 || cs.size()!=2) return false;

    const auto input=net(posts[0]), common=net(posts[1]), vp=net(posts[2]), vm=net(posts[5]);
    const auto plus=net(u->a), minus=net(u->b), output=net(u->c);
    if (net(u->d)!=vp || net(u->e)!=vm || net(posts[3])!=common || net(posts[4])!=common ||
        net(s.tip1)!=input || net(s.tip2)!=output || net(s.gnd1)!=common || net(s.gnd2)!=common) return false;
    const auto hasInput = [&](const BenchComp* c) { return net(c->a)==input || net(c->b)==input; };
    if (!hasInput(cs[0])) std::swap(cs[0],cs[1]);
    if (!hasInput(cs[0])) return false;
    const auto mid = net(cs[0]->a)==input ? net(cs[0]->b) : net(cs[0]->a);
    const auto joins = [&](const BenchComp* c,const std::string& a,const std::string& b) {
        const auto na=net(c->a), nb=net(c->b);
        return (na==a && nb==b) || (nb==a && na==b);
    };
    const std::set<std::string> nets{input,common,vp,vm,plus,minus,output,mid};
    if(nets.size()!=8 || !joins(cs[1],mid,plus)) return false;
    for (const auto& w : st.wires) if (!nets.contains(net(w.a))) return false;
    for (const auto& [a,b] : {std::pair{mid,output}, {plus,common}, {output,minus}, {minus,common}})
        if (std::count_if(rs.begin(),rs.end(),[&](const BenchComp* c){ return joins(c,a,b); })!=1) return false;
    return true;
}

std::optional<electronics::TecFilterPoint> filterScopePoint(
    const LabBenchOutput& out, double hz, double minimumOutput = .001) {
    const auto& a = out.ch1Acq;
    const auto& b = out.ch2Acq;
    const auto count = a.samples.size();
    if (!out.ok || !out.dc.ok || !out.dc.converged || !out.tr.ok ||
        !out.tr.final.ok || !out.tr.final.converged || !out.ch1Connected || !out.ch2Connected ||
        !out.psuCh1Connected || !out.psuCh2Connected || out.psuCC || out.psuCh2CC ||
        !std::isfinite(out.psuVout) || !std::isfinite(out.psuCh2Vout) ||
        std::abs(out.psuVout-12.)>.15 || std::abs(out.psuCh2Vout-12.)>.15 ||
        out.solverCheck.fallbackUsed || out.solverCheck.active.empty() || a.clipped || b.clipped ||
        a.aliased || b.aliased || count != b.samples.size() || count < 3 ||
        !std::isfinite(a.dt) || a.dt <= 0.0 || a.dt != b.dt) return std::nullopt;
    const double period = 1.0/(hz*a.dt), finish = static_cast<double>(count-1);
    const double start = finish - 2.0*period;
    if (period < 32.0 || !(start >= 0.0)) return std::nullopt;
    std::complex<double> input{}, output{};
    for (auto j=static_cast<std::size_t>(start);j+1<count;++j) {
        const double left=std::max(0.0,start-j), mid=.5*(left+1.);
        const auto w=std::polar((1.-left)/period, -2.*std::numbers::pi*(j+mid-start)/period);
        input += std::lerp(a.samples[j],a.samples[j+1],mid)*w;
        output += std::lerp(b.samples[j],b.samples[j+1],mid)*w;
    }
    if (!std::isfinite(std::abs(input)) || !std::isfinite(std::abs(output)) ||
        std::abs(input)<.25 || std::abs(output)<minimumOutput) return std::nullopt;
    const auto h = output/input;
    return electronics::TecFilterPoint{hz,std::abs(h),std::arg(h)*180./std::numbers::pi};
}

Measurements measureChebyshev(const LabBenchState& st, const LabBenchOutput& live, electronics::TecFilterResponse& r) {
    using Clock = std::chrono::steady_clock;
    const auto start = Clock::now();
    const auto done = [&](Measurements m, std::string reason = {}) {
        r.elapsedMs = std::chrono::duration<double,std::milli>(Clock::now()-start).count();
        r.reason = std::move(reason);
        return m;
    };
    if (!live.ok || !live.dc.ok || !live.dc.converged || !live.tr.ok ||
        !live.tr.final.ok || !live.tr.final.converged || live.solverCheck.fallbackUsed ||
        live.solverCheck.active.empty())
        return done({}, "Solución DC o transitoria inválida, o motor sustituido. No se califica con una nueva simulación.");
    if (!hasChebyshevWiring(st))
        return done({}, "Revise el Sallen-Key con LM741 y sus dos rieles ±12 V, las patillas libres y las sondas al común.");
    r.scopePassband = filterScopePoint(live,st.gen.freq);
    if (!r.scopePassband)
        return done({}, "El GDS requiere dos períodos simultáneos sin recorte en ambas trazas a 10 kHz.");
    r.scopeBackend = live.solverCheck.active;
    auto trial = st;
    trial.gen.freq = 250.0;
    trial.scope.sdiv = .002; // five periods; keep the actual probes and circuit
    trial.scope.vdiv2 = .05; // about 92 mVpp: use an ADC range that can resolve it
    trial.scope.offset1Div=trial.scope.offset2Div=trial.scope.hPosDiv=0.0;
    const auto low = solveBench(trial);
    if (low.solverCheck.active != r.scopeBackend)
        return done({}, "No se pudo medir la banda rechazada con el mismo motor.");
    r.scopeStopband = filterScopePoint(low,trial.gen.freq);
    if (!r.scopeStopband)
        return done({}, "La captura de banda rechazada no tiene dos períodos útiles.");
    Measurements m{{"filter_ac:scope_low",r.scopeStopband->gain},{"filter_ac:scope_low_phase",r.scopeStopband->phaseDeg},
                   {"filter_ac:scope_high",r.scopePassband->gain},{"filter_ac:scope_high_phase",r.scopePassband->phaseDeg}};
    const bool spice = r.scopeBackend.starts_with("ngspice");
    BenchAcProvenance inSource, outSource;
    const auto in=solveBenchAC(st,200.,20000.,120,st.scope.tip1,spice,&inSource);
    const auto out=solveBenchAC(st,200.,20000.,120,st.scope.tip2,spice,&outSource);
    const std::string requested = spice ? "ngspice" : "mna_ac";
    if (!in.ok || !out.ok || inSource.backend != requested || outSource.backend != requested ||
        !inSource.fallbackReason.empty() || !outSource.fallbackReason.empty() ||
        inSource.sourceId!="GEN_V" || outSource.sourceId!=inSource.sourceId ||
        outSource.referenceNode!=inSource.referenceNode || outSource.outputEndpoint==inSource.outputEndpoint ||
        in.points.size()<240 || in.points.size()!=out.points.size())
        return done(std::move(m), "No se obtuvo el barrido válido de ambas sondas con el mismo motor, sin sustitución.");
    std::vector<electronics::TecFilterPoint> points;
    points.reserve(in.points.size());
    for (std::size_t i=0; i<in.points.size(); ++i) {
        const auto& a=in.points[i]; const auto& b=out.points[i];
        if (!std::isfinite(a.freqHz) || a.freqHz != b.freqHz || std::abs(a.gain)<1.e-10 ||
            (i>0 && a.freqHz<=points.back().frequencyHz)) return done(std::move(m),"Malla AC inconsistente.");
        const auto h=b.gain/a.gain;
        const auto g=std::abs(h), phase=std::arg(h)*180./std::numbers::pi;
        if (!std::isfinite(g) || !std::isfinite(phase)) return done(std::move(m),"Muestra AC inválida.");
        points.push_back({a.freqHz,g,phase});
    }
    r.acBackend=requested;
    r.ac=std::move(points);
    const auto peak=std::max_element(r.ac.begin(),r.ac.end(),[](const auto& a,const auto& b){return a.gain<b.gain;});
    const auto high=std::lower_bound(r.ac.begin(),r.ac.end(),15000.,[](const auto& p,double hz){return p.frequencyHz<hz;});
    if (high==r.ac.begin() || high==r.ac.end())
        return done(std::move(m),"Falta la referencia de banda pasante a 15 kHz.");
    const auto& prev=*(high-1);
    const double pass=std::lerp(prev.gain,high->gain,std::log(15000./prev.frequencyHz)/
                                                   std::log(high->frequencyHz/prev.frequencyHz));
    m["filter_ac:plateau"]=pass;
    if (peak==r.ac.begin() || peak+1==r.ac.end() || peak->frequencyHz>=15000. || !(pass>0.0))
        return done(std::move(m),"No se encontró un pico de rizado interior en la banda pasante.");
    m["filter_ac:peak"]=peak->frequencyHz;
    m["filter_ac:ripple"]=20.*std::log10(peak->gain/pass);
    const double cut=peak->gain/std::numbers::sqrt2;
    for (auto i=r.ac.begin()+1;i<=peak;++i) {
        const auto& prev=*(i-1);
        if (prev.gain<cut && i->gain>=cut) {
            m["filter_ac:fc"]=std::exp(std::lerp(std::log(prev.frequencyHz),std::log(i->frequencyHz),
                                                   (cut-prev.gain)/(i->gain-prev.gain)));
            return done(std::move(m));
        }
    }
    return done(std::move(m),"No se encontró el cruce ascendente de −3 dB respecto al pico.");
}

bool hasActiveNotchWiring(const LabBenchState& st) {
    const auto& s=st.scope;
    const auto near=[](double x,double v,double t){return std::isfinite(x) && std::abs(x-v)<=t;};
    if(!st.psu.on || !st.psu.ch1On || !st.psu.ch2On || st.psu.mode!=0 || st.psu.rippleVrms!=0. ||
       !near(st.psu.voltage,12.,.1) || !near(st.psu.ch2Voltage,12.,.1) || st.transistorLevelIcs ||
       !st.genPower || !st.gen.on || st.gen2.on || st.gen.wave!="sine" || st.gen.load50 ||
       !near(st.gen.freq,1000.,1.) || !near(st.gen.vpp,2.,.1) || !near(st.gen.offset,0.,.005) ||
       !std::isfinite(st.gen.phaseDeg) || !st.externalPinVoltages.empty() || !st.externalPinResistances.empty() ||
       !s.run || acVoltageProbeError(s,1) || acVoltageProbeError(s,2) ||
       s.probe1!="10x" || s.probe2!="10x" || s.screenAttn1!=10 || s.screenAttn2!=10 ||
       s.coupling1!=0 || s.coupling2!=0 || s.invert1 || s.invert2 ||
       !st.dmm.probeR.empty() || !st.dmm.probeB.empty() || st.comps.size()!=12 || st.wires.size()>64)
        return false;
    constexpr std::array<const char*,6> posts{"GEN_OUT","GEN_GND","PSU_CH1_POS","PSU_CH1_NEG","PSU_CH2_POS","PSU_CH2_NEG"};
    std::set<std::string> holes,ids;
    const auto hole=[&](const std::string& ep){
        bool rail=false;int col=0,row=0;
        return breadboard::verify_detail::decode(ep,rail,col,row) && holes.insert(ep).second;
    };
    const auto wireEnd=[&](const auto& ep){
        const auto raw=rawNetOfEndpoint(ep);
        return std::find(posts.begin(),posts.end(),raw)!=posts.end() ? holes.insert(raw).second : hole(ep);
    };
    for(const auto& w:st.wires) if(!wireEnd(w.a)||!wireEnd(w.b)) return false;
    for(const auto* p:posts) if(!holes.contains(p)) return false;
    if(!hole(s.tip1)||!hole(s.tip2)||!hole(s.gnd1)||!hole(s.gnd2)) return false;
    std::vector<const BenchComp*> ops,cs,rs;
    for(const auto& c:st.comps) {
        if(c.id.empty() || !ids.insert(c.id).second || !hole(c.a) || !hole(c.b) ||
           c.pinADisconnected || c.pinBDisconnected || !c.lifted.empty() || !c.failure.empty() ||
           !std::isfinite(c.nominal) || !std::isfinite(c.actual) || !std::isfinite(c.param2)) return false;
        if(c.kind=="OPAMP" && c.subtype=="LM741" && hole(c.c) && hole(c.d) && hole(c.e)) ops.push_back(&c);
        else if((c.kind=="C" || c.kind=="R") && c.c.empty() && c.d.empty() && c.e.empty() &&
                (c.actual>0. || c.nominal>0.)) {
            if(c.kind=="C" && (!std::isfinite(c.esr) || c.esr<0.)) return false;
            (c.kind=="C"? cs:rs).push_back(&c);
        } else return false;
    }
    if(ops.size()!=2 || cs.size()!=3 || rs.size()!=7) return false;
    const BoardNets board(st);
    const auto net=[&](const std::string& ep){return board.root(rawNetOfEndpoint(ep));};
    const auto input=net(posts[0]), common=net(posts[1]), vp=net(posts[2]), vm=net(posts[5]);
    if(net(posts[3])!=common || net(posts[4])!=common || net(s.tip1)!=input ||
       net(s.gnd1)!=common || net(s.gnd2)!=common) return false;
    if(net(ops[0]->a)==common) std::swap(ops[0],ops[1]); // U2 noninverting input is grounded
    const auto* u1=ops[0];
    const auto* u2=ops[1];
    const auto twin=net(u1->a), inv1=net(u1->b), pivot=net(u1->c), inv2=net(u2->b), output=net(u2->c);
    if(net(u2->a)!=common || net(s.tip2)!=output ||
       net(u1->d)!=vp || net(u2->d)!=vp || net(u1->e)!=vm || net(u2->e)!=vm) return false;
    const auto incident=[&](const BenchComp* c,const std::string& a){return net(c->a)==a || net(c->b)==a;};
    const auto other=[&](const BenchComp* c,const std::string& a){return net(c->a)==a ? net(c->b):net(c->a);};
    const auto ci=std::find_if(cs.begin(),cs.end(),[&](auto c){return incident(c,input);});
    const auto cf=std::find_if(cs.begin(),cs.end(),[&](auto c){return incident(c,pivot);});
    if(ci==cs.end() || cf==cs.end() || ci==cf) return false;
    const auto midC=other(*ci,input), midR=other(*cf,pivot);
    const auto joins=[&](const BenchComp* c,const std::string& a,const std::string& b){
        return incident(c,a) && other(c,a)==b;
    };
    if(std::count_if(cs.begin(),cs.end(),[&](auto c){return joins(c,midC,twin);})!=1) return false;
    const std::set<std::string> nets{input,common,vp,vm,twin,inv1,pivot,inv2,output,midC,midR};
    if(nets.size()!=11) return false;
    for(const auto& w:st.wires) if(!nets.contains(net(w.a))) return false;
    for(const auto& [a,b]:{std::pair{input,midR},{midR,twin},{midC,common},{pivot,inv1},
                           {inv1,common},{pivot,inv2},{output,inv2}})
        if(std::count_if(rs.begin(),rs.end(),[&](auto c){return joins(c,a,b);})!=1) return false;
    return true;
}

Measurements measureActiveNotch(const LabBenchState& st, const LabBenchOutput& live, electronics::TecFilterResponse& r) {
    using Clock=std::chrono::steady_clock;
    const auto start=Clock::now();
    const auto done=[&](Measurements m,std::string why={}) {
        r.elapsedMs=std::chrono::duration<double,std::milli>(Clock::now()-start).count();
        r.reason=std::move(why);
        return m;
    };
    if(!hasActiveNotchWiring(st))
        return done({},"Revise las 11 redes del Notch activo, las dos alimentaciones de ±12 V y las sondas 10×.");
    r.scopeStopband=filterScopePoint(live,st.gen.freq,0.0);
    if(!r.scopeStopband)
        return done({},"Falta una captura válida del GDS en la muesca: revise recorte, punto de operación y motor.");
    // At an AC zero the ADC may not resolve any fundamental above its noise.
    // A grade here uses an upper bound, not a numerical phase or deep-AC dB claim.
    r.scopeStopband->phaseDeg=std::numeric_limits<double>::quiet_NaN();
    r.scopeBackend=live.solverCheck.active;
    auto trial=st;
    trial.scope.vdiv2=.5;
    trial.scope.offset1Div=trial.scope.offset2Div=trial.scope.hPosDiv=0.;
    trial.scope.trigLevel=0.;
    const auto lobe=[&](double hz)->std::optional<electronics::TecFilterPoint>{
        trial.gen.freq=hz;
        trial.scope.sdiv=.5/hz;
        const auto out=solveBench(trial);
        return out.solverCheck.active==r.scopeBackend ? filterScopePoint(out,hz) : std::nullopt;
    };
    r.scopePassband=lobe(250.);
    r.scopeUpperPassband=lobe(4000.);
    if(!r.scopePassband || !r.scopeUpperPassband)
        return done({},"No se capturaron ambos flancos del Notch con el mismo motor y sin recorte.");
    Measurements m{{"filter_ac:notch_adc",r.scopeStopband->gain},{"filter_ac:notch_adc_lo",r.scopePassband->gain},
                   {"filter_ac:notch_adc_lo_phase",r.scopePassband->phaseDeg},
                   {"filter_ac:notch_adc_hi",r.scopeUpperPassband->gain},
                   {"filter_ac:notch_adc_hi_phase",r.scopeUpperPassband->phaseDeg}};
    const bool spice=r.scopeBackend.starts_with("ngspice");
    BenchAcProvenance inSource,outSource;
    const auto in=solveBenchAC(st,100.,10000.,120,st.scope.tip1,spice,&inSource);
    const auto out=solveBenchAC(st,100.,10000.,120,st.scope.tip2,spice,&outSource);
    const std::string wanted=spice?"ngspice":"mna_ac";
    if(!in.ok || !out.ok || inSource.backend!=wanted || outSource.backend!=wanted ||
       !inSource.fallbackReason.empty() || !outSource.fallbackReason.empty() ||
       inSource.sourceId!="GEN_V" || inSource.sourceId!=outSource.sourceId ||
       inSource.referenceNode!=outSource.referenceNode || inSource.outputEndpoint==outSource.outputEndpoint ||
       in.points.size()<240 || in.points.size()!=out.points.size())
        return done(std::move(m),"No se obtuvo la curva AC de ambos canales sin sustitución del motor.");
    std::vector<electronics::TecFilterPoint> samples;
    samples.reserve(in.points.size());
    for(std::size_t i=0;i<in.points.size();++i) {
        const auto& a=in.points[i];const auto& b=out.points[i];
        if(!std::isfinite(a.freqHz) || a.freqHz!=b.freqHz || std::abs(a.gain)<1.e-10 ||
           (i>0 && a.freqHz<=samples.back().frequencyHz))
            return done(std::move(m),"Malla de frecuencias inválida en el Notch.");
        const auto h=b.gain/a.gain;
        const auto g=std::abs(h),phase=std::arg(h)*180./std::numbers::pi;
        if(!std::isfinite(g)||!std::isfinite(phase))
            return done(std::move(m),"Muestra de frecuencia inválida en el Notch.");
        samples.push_back({a.freqHz,g,phase});
    }
    r.ac=std::move(samples);
    r.acBackend=wanted;
    const auto dip=std::min_element(r.ac.begin(),r.ac.end(),[](const auto& a,const auto& b){return a.gain<b.gain;});
    if(dip==r.ac.begin() || dip+1==r.ac.end())
        return done(std::move(m),"No hay una muesca interior.");
    m["filter_ac:notch_f0"]=dip->frequencyHz;
    m["filter_ac:notch_residual"]=dip->gain;
    const double halfPower=std::sqrt(r.ac.front().gain*r.ac.back().gain)/std::numbers::sqrt2;
    const auto crossing=[&](const auto& a,const auto& b) {
        return std::exp(std::lerp(std::log(a.frequencyHz),std::log(b.frequencyHz),
                                 (halfPower-a.gain)/(b.gain-a.gain)));
    };
    double lo=0.,hi=0.;
    for(auto j=dip;j!=r.ac.begin();--j)
        if((j-1)->gain>=halfPower && j->gain<halfPower) {lo=crossing(*(j-1),*j);break;}
    for(auto j=dip+1;j!=r.ac.end();++j)
        if((j-1)->gain<halfPower && j->gain>=halfPower) {hi=crossing(*(j-1),*j);break;}
    if(!(hi>lo && lo>0.))
        return done(std::move(m),"Faltan los dos cruces de media potencia alrededor de la muesca.");
    m["filter_ac:notch_lo"]=lo;
    m["filter_ac:notch_hi"]=hi;
    m["filter_ac:notch_q"]=dip->frequencyHz/(hi-lo);
    return done(std::move(m));
}

Measurements lessonMeasurements(const std::string& id, const LabBenchState& st, const LabBenchOutput& out,
                                electronics::TecLabEvaluation& ev) {
    if (id == "electiva_vlsi_cmos_inverter") {
        auto& vtc = ev.vtc;
        vtc = measureCmosVtc(st, out);
        if (!vtc->acquired || !vtc->margins) return {};
        const auto& m = *vtc->margins;
        return {
            {"cmos_v:vtc_y0", vtc->samples.front().voutV}, {"cmos_v:vtc_y5", vtc->samples.back().voutV},
            {"cmos_v:vtc_vil", m.vLowInV}, {"cmos_v:vtc_vih", m.vHighInV},
            {"cmos_v:vtc_voh", m.vHighOutV}, {"cmos_v:vtc_vol", m.vLowOutV},
            {"cmos_v:vtc_nml", m.lowMarginV}, {"cmos_v:vtc_nmh", m.highMarginV}
        };
    }
    if (id == "ca_power_factor_correction") {
        ev.powerFactor = measurePowerFactor(st, out);
        const auto& data = *ev.powerFactor;
        Measurements measurements;
        if (const auto& b = data.before) {
            measurements["pf:before_p"] = b->pW * 1e3;
            measurements["pf:before_q"] = b->qVar * 1e3;
            measurements["pf:before_s"] = b->sVA * 1e3;
            measurements["pf:before_factor"] = b->pf;
        }
        if (const auto& a = data.after) {
            measurements["pf:after_p"] = a->pW * 1e3;
            measurements["pf:after_q"] = a->qVar * 1e3;
            measurements["pf:after_s"] = a->sVA * 1e3;
            measurements["pf:after_factor"] = a->pf;
            measurements["pf:after_vpp"] = extractMetric("ch2_vpp", st, out);
            if (data.before) measurements["pf:gain"] = a->pf - data.before->pf;
        }
        return measurements;
    }
    if (id == "analog_cia_chebyshev_hp")
        return measureChebyshev(st,out,ev.filterResponse.emplace());
    if (id == "analog_cia_notch_krc")
        return measureActiveNotch(st,out,ev.filterResponse.emplace());
    if (!out.ok || !out.dc.ok || !out.dc.converged) return {};
    if (id == "electiva_vlsi_cmos_nand" || id == "electiva_vlsi_cmos_nor")
        return cmosTable(st, out);
    if (id == "electiva_vlsi_cmos_nand3")
        return cmosTable(st, out, 3);
    if (id == "electiva_vlsi_cmos_or3")
        return cmosTable(st, out, 3, true, "H:0:27");
    if (id == "electiva_vlsi_cmos_aoi21")
        return cmosTable(st, out, 3, false, "H:0:27");
    if (id == "electiva_vlsi_cmos_mux4")
        return cmosTable(st, out, 6);
    if (id == "ca_rlc_parallel_bode" || id == "ca_rlc_resonance_bode") {
        if (!st.genPower || !st.gen.on || !out.tr.ok || out.ch1Acq.clipped || out.ch2Acq.clipped ||
            !std::isfinite(extractMetric("vout_div_vin", st, out))) return {};
        const auto ac = solveBenchAC(st, 100.0, 100000.0, 96, st.scope.tip2, st.solverBackend == "ngspice");
        if (!ac.ok || !(ac.resonanceHz > 0.0 && ac.qualityFactorQ > 0.0)) return {};
        return {{"bode_peak_hz", ac.resonanceHz}, {"bode_q", ac.qualityFactorQ}};
    }
    return {};
}

} // namespace

std::string benchKindToString(BenchKind k) {
    switch (k) {
        case BenchKind::BreadboardCircuit:       return "BreadboardCircuit";
        case BenchKind::AcBodeBench:             return "AcBodeBench";
        case BenchKind::DigitalLogicBench:       return "DigitalLogicBench";
        case BenchKind::ArduinoBench:            return "ArduinoBench";
        case BenchKind::RiscvBench:              return "RiscvBench";
        case BenchKind::ControlSystemBench:      return "ControlSystemBench";
        case BenchKind::SignalsCommsBench:       return "SignalsCommsBench";
        case BenchKind::EmSmithBench:            return "EmSmithBench";
        case BenchKind::VerilogVcdBench:         return "VerilogVcdBench";
        case BenchKind::BiomedicalAds1115Bench:  return "BiomedicalAds1115Bench";
    }
    return "BreadboardCircuit";
}

std::string sourceOriginToString(SourceOrigin o) {
    return o == SourceOrigin::TecDriveDerived ? "tec_drive_derived" : "curated_builtin";
}

const std::vector<TecAreaInfo>& tecAreasCatalog() {
    static const std::vector<TecAreaInfo> kAreas = {
        {
            "01", "01 Circuitos",
            "Análisis de circuitos en corriente continua, corriente alterna y laboratorio de mediciones eléctricas.",
            {"EL-2110 Laboratorio de Circuitos Eléctricos", "EL-2113 Corriente Continua", "EL-4201 Corriente Alterna"}
        },
        {
            "02", "02 Electrónica Analógica",
            "Dispositivos semiconductores, circuitos discretos, integrados analógicos, potencia y taller analógico.",
            {"EL-2207 Elementos Activos", "EL-3212 Circuitos Discretos", "Circuitos Integrados Analógicos",
             "Procesamiento Electrónico de Potencia", "EL-3217 Taller de Diseño Analógico"}
        },
        {
            "03", "03 Sistemas Digitales",
            "Diseño lógico combinacional/secuencial, Arduino, arquitectura RISC-V y sistemas digitales.",
            {"Diseño Lógico", "Diseño de Sistemas Digitales", "Arquitectura de Computadoras", "Taller de Diseño Digital"}
        },
        {
            "04", "04 Señales y Comunicaciones",
            "Análisis de señales y sistemas, modulaciones analógicas/digitales y teoría electromagnética 1D.",
            {"Señales y Sistemas", "Comunicaciones Eléctricas I", "Comunicaciones Eléctricas II",
             "Teoría Electromagnética I", "Teoría Electromagnética II"}
        },
        {
            "05", "05 Control",
            "Modelado LTI continuo/discreto, espacio de estados, Simulink .slx, lugar de raíces y PID.",
            {"EL-4419 Análisis y Control de Sistemas Lineales", "Control Automático", "EL-5409 Laboratorio de Control Automático"}
        },
        {
            "06", "06 Electivas",
            "Sistemas fotovoltaicos, diseño CMOS/VLSI y verificación funcional Verilog/VCD.",
            {"EL-5854 Sistemas Fotovoltaicos", "EL-5807 VLSI", "Verificación Funcional de Circuitos Integrados"}
        },
        {
            "07", "07 Cursos de Servicio",
            "Área reservada para cursos de servicio (carpeta local vacía en copia actual; plantillas curated_builtin disponibles).",
            {"Cursos de Servicio (Electrotecnia / Fundamentos)"}
        },
        {
            "08", "08 Software",
            "Matriz de compatibilidad de formatos de herramientas de laboratorio y módulos equivalentes del emulador.",
            {"Compatibilidad de Formatos y Herramientas"}
        },
        {
            "09", "09 Aportes de la Comunidad",
            "Proyectos comunitarios de instrumentación biomédica (ADS1115 PPG/BPM) y modelos 3D STL.",
            {"Instrumentación Biomédica PPG/BPM", "Modelos 3D STL"}
        }
    };
    return kAreas;
}

std::optional<TecAreaInfo> findTecArea(const std::string& areaCode) {
    for (const auto& a : tecAreasCatalog()) {
        if (a.code == areaCode) return a;
    }
    return std::nullopt;
}

const std::vector<CurriculumExperiment>& tecCurriculumCatalog() {
    static const std::vector<CurriculumExperiment> kCatalog = [] {
        std::vector<CurriculumExperiment> out;

        // 1. Envolver al 100 % las 14 prácticas oficiales existentes de EL-2110
        for (const auto& lab : lab::electronics::tecLabsCatalog()) {
            CurriculumExperiment ex;
            ex.id = lab.id;
            ex.areaCode = "01";
            ex.areaName = "01 Circuitos";
            ex.courseCode = "EL-2110";
            ex.courseName = "EL-2110 Laboratorio de Circuitos Eléctricos";
            ex.title = lab.title;
            ex.benchKind = BenchKind::BreadboardCircuit;
            ex.sourceOrigin = SourceOrigin::TecDriveDerived;
            ex.objectives = lab.objectives;
            ex.procedureSteps = lab.procedureSteps;
            if (!lab.pdfSource.empty()) ex.relatedDriveFiles.push_back(lab.pdfSource);
            ex.rubricTargets = lab.targets;
            ex.legacyTecLabId = lab.id;
            out.push_back(std::move(ex));
        }

        // 2. Área 01 — Corriente Continua (EL-2113) y Corriente Alterna (EL-4201)
        out.push_back({
            "cc_thevenin_maxpower", "01", "01 Circuitos", "EL-2113", "EL-2113 Corriente Continua",
            "CC: Equivalente de Thevenin y Máxima Transferencia de Potencia",
            BenchKind::BreadboardCircuit, SourceOrigin::TecDriveDerived,
            "Verificar Vth, Rth y máxima transferencia de potencia cuando RL = Rth en un puente/divisor con carga.",
            {"Alimentar el circuito con 12 V DC.", "Medir tensión en RL = Rth = 1 kΩ.", "Comprobar V_RL = Vth/2 = 3.0 V y P_max = 9.0 mW."},
            {"01 Circuitos/Corriente Continua"},
            {
                {"dmm_v", "Tensión en carga RL (Vth/2)", 3.0, 2.0, 0.05, "V"},
                {"power_load_mw", "Potencia máxima en RL", 9.0, 3.0, 0.2, "mW"}
            }, ""
        });
        out.push_back({
            "cc_dependent_vcvs", "01", "01 Circuitos", "EL-2113", "EL-2113 Corriente Continua",
            "CC: Red con Fuente Dependiente VCVS (Ganancia controlada por tensión)",
            BenchKind::BreadboardCircuit, SourceOrigin::TecDriveDerived,
            "Analizar un circuito nodal con fuente dependiente controlada por tensión (VCVS, ganancia Av = 4 V/V).",
            {"Aplicar 2.0 V en divisor R1=1 kΩ, R2=1 kΩ (Vctrl = 1.0 V).", "Verificar salida VCVS de 4.0 V sobre RL = 1 kΩ."},
            {"01 Circuitos/Corriente Continua"},
            {
                {"dmm_v", "Tensión de salida VCVS", 4.0, 2.0, 0.05, "V"},
                {"comp_v:R2", "Tensión de control Vctrl", 1.0, 2.0, 0.02, "V"}
            }, ""
        });
        out.push_back({
            "cc_superposition", "01", "01 Circuitos", "EL-2113", "EL-2113 Corriente Continua",
            "CC (EL-2113): Principio de Superposición con Dos Fuentes DC (CH1 + CH2)",
            BenchKind::BreadboardCircuit, SourceOrigin::TecDriveDerived,
            "Verificar que la tensión nodal en una red lineal es igual a la suma de contribuciones individuales de CH1 (10 V) y CH2 (6 V).",
            {"Conectar CH1=10 V por R1=1 kΩ y CH2=6 V por R2=1 kΩ al nodo común sobre RL=1 kΩ.", "Comprobar V_node = (10 + 6)/3 = 5.333 V."},
            {"01 Circuitos/Corriente Continua"},
            {
                {"dmm_v", "Tensión nodal por superposición", 5.333, 2.5, 0.08, "V"}
            }, ""
        });
        out.push_back({
            "ca_rlc_resonance_bode", "01", "01 Circuitos", "EL-4201", "EL-4201 Corriente Alterna",
            "CA (EL-4201): Resonancia Serie RLC y Diagrama de Bode AC",
            BenchKind::AcBodeBench, SourceOrigin::TecDriveDerived,
            "Determinar frecuencia de resonancia f0, factor de calidad Q y respuesta en magnitud/fase de un filtro RLC serie.",
            {"Generar señal senoidal de 4 Vpp a f0 ≈ 1.5915 kHz (R=100 Ω, L=10 mH, C=1 µF).", "Ejecutar barrido AC/Bode 100 Hz–100 kHz.", "Confirmar ganancia máxima y fase ~0° en f0."},
            {"01 Circuitos/Corriente Alterna"},
            {
                {"ch2_vpp", "Amplitud en R en resonancia", 2.66, 12.0, 0.25, "Vpp"},
                {"bode_peak_hz", "Bode: frecuencia del pico interior", 1591.55, 1.5, 0.0, "Hz"},
                {"bode_q", "Bode: Q con 100 Ω de carga y 50 Ω del generador", 0.667, 3.0, 0.0, "1"}
            }, ""
        });
        out.push_back({
            "ca_rlc_parallel_bode", "01", "01 Circuitos", "EL-4201", "EL-4201 Corriente Alterna",
            "CA (EL-4201): Resonancia paralela RLC y factor de calidad con carga",
            BenchKind::AcBodeBench, SourceOrigin::CuratedBuiltin,
            "Distinguir la resonancia de impedancia de un tanque paralelo del máximo de corriente en una rama serie.",
            {"Aplicar 4 Vpp a 1591.55 Hz a través de 470 Ω al paralelo de L=10 mH, C=1 µF y RL=1 kΩ.",
             "Comparar CH1 (entrada) y CH2 (tanque), ambas con sonda 10×. Barrer de 100 Hz a 100 kHz.",
             "Medir el pico y los dos cruces de media potencia. Q≈[1 kΩ ‖ (470 Ω + 50 Ω)]·√(C/L)≈3.42 antes de pérdidas."},
            {},
            {
                {"ch2_vpp", "CH2 en resonancia, con 50 Ω del generador", 2.63, 12.0, 0.0, "Vpp"},
                {"bode_peak_hz", "Bode: frecuencia del pico interior", 1591.55, 1.5, 0.0, "Hz"},
                {"bode_q", "Bode: Q cargado a media potencia", 3.42, 3.0, 0.0, "1"}
            }, ""
        });
        out.push_back({
            "ca_transformer_stepdown", "01", "01 Circuitos", "EL-4201", "EL-4201 Corriente Alterna",
            "CA (EL-4201): Transformador Acoplado Inductivamente (Relación 2:1)",
            BenchKind::AcBodeBench, SourceOrigin::TecDriveDerived,
            "Verificar relación de transformación V2/V1 = N2/N1 = 0.5 en un transformador lineal acoplado a 1 kHz.",
            {"Excitación primaria senoidal 10 Vpp a 1 kHz.", "Medir primario (CH1) y secundario cargado (CH2)."},
            {"01 Circuitos/Corriente Alterna"},
            {
                {"vout_div_vin", "Relación V2/V1", 0.5, 10.0, 0.05, "V/V"}
            }, ""
        });

        out.push_back({
            "ca_power_factor_correction", "01", "01 Circuitos", "EL-2114", "EL-2114 Circuitos Eléctricos en Corriente Alterna",
            "CA (EL-2114): Corrección de factor de potencia en carga inductiva RL + C",
            BenchKind::AcBodeBench, SourceOrigin::TecDriveDerived,
            "Práctica de banco derivada de la Unidad 2, no reproducción de sus valores. Medir P, Q, S y FP de la carga RL con las sondas conectadas, antes y después del capacitor paralelo.",
            {"Hantek CH1: seno de 10 Vpp High-Z a 60 Hz, con los 50 Ω internos.",
             "Conectar CH1 del GDS antes del shunt de 20 Ω, CH2 en la carga RL, y ambos retornos al común. Usar 5 ms/div y sondas de tensión con su atenuación correcta.",
             "Con la carga RL de 100 Ω y 100 mH, medir P, Q y S en el plano de carga; I=(CH1−CH2)/Rshunt.",
             "Conectar C=8.8 µF en paralelo sobre la carga y ejecutar la rúbrica. Compara la lectura con la misma conexión sin C, en una copia que no altera el banco.",
             "Comprobar que Q inductiva disminuya hacia cero y FP=P/S aumente hacia uno; una amplitud casi igual no demuestra corrección."},
            {"01 Circuitos/Circuitos Eléctricos en Corriente Alterna/Programa 2022.pdf",
             "01 Circuitos/Circuitos Eléctricos en Corriente Alterna/Prácticas/unidad-2.pdf"},
            {
                // Steady-state loaded phasor references; tolerances also admit the simulated ADC step/noise.
                {"pf:before_p", "Sin C: potencia activa", 41.225, 0.0, 2.0, "mW"},
                {"pf:before_q", "Sin C: potencia reactiva fundamental (inductiva)", 15.541, 0.0, 2.0, "mvar"},
                {"pf:before_s", "Sin C: potencia aparente", 44.057, 0.0, 2.0, "mVA"},
                {"pf:before_factor", "Sin C: factor de potencia", .93572, 0.0, .015, "P/S"},
                {"pf:after_p", "Con C: potencia activa", 42.074, 0.0, 2.0, "mW"},
                {"pf:after_q", "Con C: potencia reactiva fundamental", 0.0, 0.0, 2.0, "mvar"},
                {"pf:after_s", "Con C: potencia aparente", 42.074, 0.0, 2.0, "mVA"},
                {"pf:after_factor", "Con C: factor de potencia", 1.0, 0.0, .015, "P/S"},
                {"pf:gain", "Mejora del factor de potencia", .06428, 0.0, .020, "P/S"},
                {"pf:after_vpp", "Con C: amplitud senoidal sobre la carga", 6.199, 0.0, .35, "Vpp"}
            }, ""
        });
        // 3. Área 02 — Electrónica Analógica (EL-2207, EL-3212, Integrados, Potencia, EL-3217)
        out.push_back({
            "analog_diode_clipper", "02", "02 Electrónica Analógica", "EL-2207", "EL-2207 Elementos Activos",
            "EL-2207: Recortador Positivo con Diodo 1N4148 y Tensión de Sesgo",
            BenchKind::BreadboardCircuit, SourceOrigin::TecDriveDerived,
            "Comprobar el recorte de picos positivos de una señal senoidal a V_bias + V_D ≈ 2.7 V.",
            {"Aplicar 8 Vpp @ 1 kHz a través de R1=1 kΩ con diodo 1N4148 a V_bias=2.0 V.", "Verificar Vmax ≈ 2.7 V y Vmin ≈ -4.0 V en CH1."},
            {"02 Electrónica Analógica/Elementos Activos"},
            {
                {"ch1_vmax", "Nivel de recorte superior (Vbias + Vd)", 2.7, 15.0, 0.35, "V"}
            }, ""
        });
        out.push_back({
            "analog_mosfet_bias", "02", "02 Electrónica Analógica", "EL-2207", "EL-2207 Elementos Activos",
            "EL-2207: Polarización y Punto de Operación de MOSFET Canal N (2N7000)",
            BenchKind::BreadboardCircuit, SourceOrigin::TecDriveDerived,
            "Establecer polarización en saturación para un 2N7000 con Vgs ~ 3.25 V > Vth = 2.0 V.",
            {"Alimentar VDD = 10 V con Rd = 50 Ω y divisor de compuerta Vg ~ 3.25 V.", "Comprobar Id = 0.5*kp*(Vgs-Vth)^2 ≈ 100 mA y Vd ≈ 5.0 V."},
            {"02 Electrónica Analógica/Elementos Activos"},
            {
                {"dmm_v", "Tensión de drenaje VD en saturación", 4.9, 15.0, 0.7, "V"}
            }, ""
        });
        out.push_back({
            "analog_zener_regulator", "02", "02 Electrónica Analógica", "EL-2207", "EL-2207 Elementos Activos",
            "EL-2207: Regulador de Tensión con Diodo Zener 1N4733A (5.1 V)",
            BenchKind::BreadboardCircuit, SourceOrigin::TecDriveDerived,
            "Comprobar la regulación Zener frente a variaciones de carga y tensión de entrada.",
            {"Aplicar 12 V DC con Rs = 220 Ω, Zener 1N4733A y carga RL = 1 kΩ.", "Medir V_out ≈ 5.1–5.3 V en DMM."},
            {"02 Electrónica Analógica/Elementos Activos"},
            {
                {"dmm_v", "Tensión regulada Zener", 5.2, 6.0, 0.35, "V"}
            }, ""
        });
        out.push_back({
            "analog_bjt_ce_amp", "02", "02 Electrónica Analógica", "EL-3212", "EL-3212 Circuitos Discretos",
            "EL-3212: Amplificador BJT Emisor Común (2N2222) — Punto Q y Ganancia AC",
            BenchKind::AcBodeBench, SourceOrigin::TecDriveDerived,
            "Establecer el punto de operación Q en región activa y verificar amplificación inversora en banda media.",
            {"Polarizar 2N2222 con Vcc = 12 V, R1 = 47 kΩ, R2 = 10 kΩ, Rc = 2.2 kΩ, Re = 470 Ω.", "Verificar Vce en región activa (3–8 V)."},
            {"02 Electrónica Analógica/Circuitos Discretos"},
            {
                {"dmm_v", "Tensión colector VC (región activa)", 6.5, 45.0, 2.5, "V"}
            }, ""
        });
        out.push_back({
            "analog_diff_pair", "02", "02 Electrónica Analógica", "EL-3212", "EL-3212 Circuitos Discretos",
            "EL-3212: Par Diferencial BJT Simétrico (2N2222) — Polarización de Cola",
            BenchKind::BreadboardCircuit, SourceOrigin::TecDriveDerived,
            "Verificar reparto simétrico de corriente en un par diferencial con bases a potencial común y resistencia de cola Re.",
            {"Alimentar VCC = 12 V con Rc1 = Rc2 = 2.2 kΩ, Re = 2.2 kΩ y Vb = 4.0 V.", "Comprobar VC1 ≈ VC2 ≈ 10.3 V en equilibrio simétrico."},
            {"02 Electrónica Analógica/Circuitos Discretos"},
            {
                {"dmm_v", "Tensión de colector VC1 en equilibrio", 10.3, 12.0, 1.0, "V"}
            }, ""
        });
        out.push_back({
            "analog_class_ab_stage", "02", "02 Electrónica Analógica", "EL-3212", "EL-3212 Circuitos Discretos",
            "EL-3212: Etapa de Salida Complementaria Clase AB (NPN/PNP + Diodos de Sesgo)",
            BenchKind::BreadboardCircuit, SourceOrigin::TecDriveDerived,
            "Eliminar distorsión por cruce polarizando una etapa seguidora push-pull con dos diodos 1N4148.",
            {"Alimentar riel VCC = 12 V con sesgo central de 6 V sobre RL = 1 kΩ.", "Comprobar punto de reposo de salida Vout ≈ 6.0 V."},
            {"02 Electrónica Analógica/Circuitos Discretos"},
            {
                {"dmm_v", "Tensión de salida en reposo V_out", 6.0, 10.0, 0.5, "V"}
            }, ""
        });
        out.push_back({
            "analog_cia_lpf_1st", "02", "02 Electrónica Analógica", "CIA", "Circuitos Integrados Analógicos",
            "Integrados Analógicos: Filtro Pasabajas Activo de Primer Orden (Pasabajas_PrimerOrden.ms14)",
            BenchKind::AcBodeBench, SourceOrigin::TecDriveDerived,
            "Verificar la frecuencia de corte -3 dB y atenuación de -20 dB/década de un filtro pasabajas RC/OpAmp.",
            {"Cargar topología de primer orden (R=10 kΩ, C=15.9 nF, fc ≈ 1.0 kHz).", "Ejecutar barrido AC/Bode 10 Hz–100 kHz."},
            {"02 Electrónica Analógica/Circuitos Integrados Analógicos/Simulaciones/Pasabajas_PrimerOrden.ms14"},
            {
                {"vout_div_vin", "Ganancia en fc = 1 kHz (-3 dB ≈ 0.707)", 0.707, 10.0, 0.08, "V/V"}
            }, ""
        });
        out.push_back({
            "analog_cia_chebyshev_hp", "02", "02 Electrónica Analógica", "EL-3216", "EL-3216 Circuitos Integrados Analógicos",
            "EL-3216: Filtro pasa-altas activo Sallen–Key, etapa Chebyshev",
            BenchKind::AcBodeBench, SourceOrigin::TecDriveDerived,
            "Medir rechazo, fase, corte y rizado de una etapa didáctica de segundo orden. El circuito no reproduce la cascada del original Multisim.",
            {"Cablear LM741 con ±12 V desde dos canales independientes del GPE unidos al común. Es un modelo educativo de ganancia finita y límites de salida, no de ancho de banda de un LM741 físico.",
             "Usar Hantek High-Z, seno 2 Vpp a 10 kHz. Poner CH1 del GDS en VIN y CH2 en VOUT, con ambos retornos al común y atenuación de sonda correcta.",
             "Ejecutar la rúbrica: compara la captura ADC real a 10 kHz con una copia a 250 Hz y un barrido 200 Hz–20 kHz. No cambia el montaje.",
             "Medir el rizado del pico a 15 kHz y el corte de −3 dB respecto al pico, no respecto a la ganancia a 15 kHz."},
            {"02 Electrónica Analógica/Circuitos Integrados Analógicos/Programa.pdf",
             "02 Electrónica Analógica/Circuitos Integrados Analógicos/Presentaciones/Lec_13.pdf",
             "02 Electrónica Analógica/Circuitos Integrados Analógicos/Simulaciones/Filtro_PasaAltas_Chebyshev.ms14"},
            {
                {"filter_ac:scope_low", "Ganancia del GDS a 250 Hz", .045814, 0.0, .0045, "V/V"},
                {"filter_ac:scope_low_phase", "Adelanto del GDS a 250 Hz", 169.44, 0.0, 4.0, "°"},
                {"filter_ac:scope_high", "Ganancia del GDS a 10 kHz", 1.8571, 0.0, .055, "V/V"},
                {"filter_ac:scope_high_phase", "Adelanto del GDS a 10 kHz", 10.71, 0.0, 2.5, "°"},
                {"filter_ac:peak", "Frecuencia del pico del barrido", 2772., 0.0, 85., "Hz"},
                {"filter_ac:fc", "Corte −3 dB respecto al pico", 1410., 0.0, 45., "Hz"},
                {"filter_ac:ripple", "Rizado del pico a 15 kHz", .468, 0.0, .11, "dB"},
                {"filter_ac:plateau", "Ganancia del barrido a 15 kHz", 1.849, 0.0, .045, "V/V"}
            }, ""
        });
        out.push_back({
            "analog_cia_notch_krc", "02", "02 Electrónica Analógica", "EL-3216", "EL-3216 Circuitos Integrados Analógicos",
            "EL-3216: Filtro Notch KRC activo de dos etapas",
            BenchKind::AcBodeBench, SourceOrigin::TecDriveDerived,
            "Variante de banco de la topología activa de Respuesta Notch KRC.ms14: 1 kHz con Q≈1 frente a unos 60 Hz y Q ideal ≈16.7 del original. No reproduce sus amplificadores virtuales ni garantiza un LM741 físico.",
            {"Conectar los dos amplificadores a ±12 V con los canales independientes del GPE unidos al común. La derivación de 2C retorna a la salida de U1; la de R/2 retorna a masa.",
             "Hantek: seno 2 Vpp High-Z a 1 kHz. GDS: CH1 en VIN y CH2 en VOUT, ambas sondas 10× al común. Usar CH2 a 50 mV/div en la muesca y 500 mV/div en las bandas pasantes.",
             "La evaluación conserva el banco. Adquiere el centro y las dos bandas pasantes a 250 Hz y 4 kHz; el ADC sólo limita el residuo, sin atribuirle la profundidad obtenida en pequeña señal.",
             "En el barrido AC de 100 Hz a 10 kHz medir ambos cruces de −3 dB respecto a la media geométrica de las dos bandas y calcular Q=f0/(fH−fL)."},
            {"02 Electrónica Analógica/Circuitos Integrados Analógicos/Presentaciones/Lec_13.pdf",
             "02 Electrónica Analógica/Circuitos Integrados Analógicos/Simulaciones/Respuesta Notch KRC.ms14"},
            {
                {"filter_ac:notch_adc", "Cota de ganancia residual del ADC en 1 kHz", 0., 0., .075, "V/V"},
                {"filter_ac:notch_adc_lo", "Ganancia del GDS a 250 Hz", 1.449, 0., .080, "V/V"},
                {"filter_ac:notch_adc_lo_phase", "Fase del GDS a 250 Hz", 165.07, 0., 4., "°"},
                {"filter_ac:notch_adc_hi", "Ganancia del GDS a 4 kHz", 1.449, 0., .080, "V/V"},
                {"filter_ac:notch_adc_hi_phase", "Fase del GDS a 4 kHz", -165.07, 0., 4., "°"},
                {"filter_ac:notch_f0", "Frecuencia de la muesca en AC", 1000., 0., 15., "Hz"},
                {"filter_ac:notch_residual", "Residuo AC de pequeña señal, no lectura del ADC", 0., 0., .0015, "V/V"},
                {"filter_ac:notch_lo", "Límite inferior de media potencia", 620.82, 0., 55., "Hz"},
                {"filter_ac:notch_hi", "Límite superior de media potencia", 1610.91, 0., 110., "Hz"},
                {"filter_ac:notch_q", "Q a partir del ancho de muesca", 1.010, 0., .10, "f0/(fH−fL)"}
            }, ""
        });
        out.push_back({
            "analog_cia_ne555_astable", "02", "02 Electrónica Analógica", "CIA", "Circuitos Integrados Analógicos",
            "Integrados Analógicos: Oscilador Astable NE555 Asimétrico (1-2019-555.ms14)",
            BenchKind::BreadboardCircuit, SourceOrigin::TecDriveDerived,
            "Verificar oscilación cuadrada del temporizador NE555 con ciclo de trabajo asimétrico.",
            {"Polarizar NE555 a 9 V con Ra = 10 kΩ, Rb = 4.7 kΩ, C = 100 nF.", "Observar salida en CH1 del GDS-1202B."},
            {"02 Electrónica Analógica/Circuitos Integrados Analógicos/Simulaciones/1-2019-555.ms14",
             "02 Electrónica Analógica/Circuitos Integrados Analógicos/Simulaciones/Generador onda cuadrada asimetrica (Astable).ms14"},
            {
                {"ch1_vpp", "Amplitud de onda cuadrada NE555", 7.5, 35.0, 2.5, "Vpp"}
            }, ""
        });
        out.push_back({
            "analog_cia_tri_square_gen", "02", "02 Electrónica Analógica", "CIA", "Circuitos Integrados Analógicos",
            "Integrados Analógicos: Integrador Triangular con OpAmp excitado por Onda Cuadrada",
            BenchKind::BreadboardCircuit, SourceOrigin::TecDriveDerived,
            "Convertir una onda cuadrada de 1 kHz en una onda triangular mediante integrador activo con OpAmp y resistencia de estabilización DC.",
            {"Excitación cuadrada 4 Vpp @ 1 kHz, R=10 kΩ, C=22 nF, Rf=220 kΩ.", "Observar la forma triangular en CH2 del osciloscopio."},
            {"02 Electrónica Analógica/Circuitos Integrados Analógicos/Simulaciones/Generador de onda triangular y cuadrada.ms14"},
            {
                {"ch2_vpp", "Amplitud de onda triangular en salida", 4.0, 45.0, 1.8, "Vpp"}
            }, ""
        });
        out.push_back({
            "analog_power_buck_dc", "02", "02 Electrónica Analógica", "PEP", "Procesamiento Electrónico de Potencia",
            "Potencia: Convertidor Reductor Buck DC-DC (Filtro LC de Salida, D = 50 %)",
            BenchKind::BreadboardCircuit, SourceOrigin::TecDriveDerived,
            "Verificar la relación de conversión V_out ≈ D · V_in = 4.76 V en un convertidor Buck con entrada pulsada 0–10 V al 50 % (incluyendo Rs=50 Ω del generador).",
            {"Excitación PWM 0–10 V (10 Vpp, offset +5 V) a 20 kHz, D=0.5, L=5 mH, C=10 µF, RL=1 kΩ.", "CH1 con acoplamiento DC, sonda y escala 10×, 2 V/div y 500 µs/div. Verificar en RL ≈ 4.76 V tras estabilizarse; la media de toda la pantalla incluye el arranque."},
            {"02 Electrónica Analógica/Procesamiento Electrónico de Potencia"},
            {
                {"ch1_mean", "Tensión DC filtrada de salida Buck", 4.76, 15.0, 0.7, "V"}
            }, ""
        });
        out.push_back({
            "analog_power_boost_dc", "02", "02 Electrónica Analógica", "PEP", "Procesamiento Electrónico de Potencia",
            "Potencia: Convertidor Elevador Boost DC-DC (Inductor + MOSFET Conmutado + Diodo)",
            BenchKind::BreadboardCircuit, SourceOrigin::TecDriveDerived,
            "Observar la elevación de tensión V_out > V_in en un convertidor Boost con fuente de 5 V y conmutación de compuerta.",
            {"Alimentar 5 V DC por L=1 mH hacia MOSFET conmutado a 10 kHz y diodo 1N4148 hacia C=10 µF || RL=220 Ω.", "Comprobar tensión elevada V_out > 5.5 V."},
            {"02 Electrónica Analógica/Procesamiento Electrónico de Potencia"},
            {
                {"ch1_vmax", "Tensión elevada en condensador de salida Boost", 8.0, 50.0, 3.0, "V"}
            }, ""
        });
        out.push_back({
            "analog_power_scr_rectifier", "02", "02 Electrónica Analógica", "PEP", "Procesamiento Electrónico de Potencia",
            "Potencia: Rectificador Controlado con Tiristor SCR y Carga Resistiva",
            BenchKind::BreadboardCircuit, SourceOrigin::TecDriveDerived,
            "Evaluar conducción controlada y potencia entregada a la carga mediante un SCR con disparo de compuerta.",
            {"Aplicar alimentación DC/pulsada a través de SCR hacia RL = 100 Ω.", "Verificar disparo y corriente de mantenimiento en la carga."},
            {"02 Electrónica Analógica/Procesamiento Electrónico de Potencia"},
            {
                {"dmm_v", "Tensión DC sobre carga RL con SCR en conducción", 10.8, 12.0, 1.2, "V"}
            }, ""
        });
        out.push_back({
            "analog_taller_stage_cond", "02", "02 Electrónica Analógica", "EL-3217", "EL-3217 Taller de Diseño Analógico",
            "EL-3217: Acondicionador Analógico No-Inversor con OpAmp (LM741 / TL081)",
            BenchKind::AcBodeBench, SourceOrigin::TecDriveDerived,
            "Diseñar una etapa acondicionadora no inversora de ganancia Av = 1 + Rf/R1 = 3.0 V/V.",
            {"Conectar OpAmp con R1 = 10 kΩ y Rf = 20 kΩ, entrada DC 2.0 V.", "Verificar salida de 6.0 V en DMM."},
            {"02 Electrónica Analógica/Taller de Diseño Analógico"},
            {
                {"dmm_v", "Tensión amplificada (Av = 3)", 6.0, 5.0, 0.25, "V"}
            }, ""
        });

        // 4. Área 03 — Sistemas Digitales (Diseño Lógico, DSD, Arquitectura)
        out.push_back({
            "digital_gray_counter", "03", "03 Sistemas Digitales", "DL", "Diseño Lógico",
            "Diseño Lógico: Contador Gray de 3 bits y Máquina de Estados (CONTADOR GRAY.pdsprj)",
            BenchKind::DigitalLogicBench, SourceOrigin::TecDriveDerived,
            "Simular secuencia de código Gray de 3 bits (000→001→011→010→110→111→101→100) verificando 1 bit de cambio por ciclo.",
            {"Ejecutar 8 flancos de reloj en el motor digital secuencial.", "Inspeccionar tabla de estados y archivo .vcd exportado."},
            {"03 Sistemas Digitales/Diseño Lógico/Exámenes/P2/CONTADOR GRAY.pdsprj",
             "03 Sistemas Digitales/Diseño Lógico/Exámenes/P2/Copia de Maquina de estados con minimos flipflops.pdsprj"},
            {}, ""
        });
        out.push_back({
            "digital_multiplier_fsm", "03", "03 Sistemas Digitales", "DL", "Diseño Lógico",
            "Diseño Lógico P3: Multiplicador Binario con Datapath y Unidad de Control FSM/ROM",
            BenchKind::DigitalLogicBench, SourceOrigin::TecDriveDerived,
            "Verificar sumador completo, registros de desplazamiento con Load/Reset y control por FSM/ROM.",
            {"Cargar operandos en registros de 5 bits.", "Ejecutar pasos de reloj de la unidad de control y exportar trazas VCD."},
            {"03 Sistemas Digitales/Diseño Lógico/Proyectos/P3/Archivos Multisin/Circuito Multiplicador_Completo.ms14"},
            {}, ""
        });
        out.push_back({
            "digital_arduino_i2c_servos", "03", "03 Sistemas Digitales", "DL", "Diseño Lógico",
            "Diseño Lógico P2: Arduino Uno + LCD I2C 0x27 + 4 Servos + Motor L298N (Codigo.ino)",
            BenchKind::ArduinoBench, SourceOrigin::TecDriveDerived,
            "Ejecutar control de servos y puente H con estado en pantalla LCD 16x2 por bus I2C (dirección 0x27).",
            {"Abrir panel Digital / MCU -> Arduino Uno.", "Seleccionar sketch de control I2C + servos + L298N.", "Verificar lectura de entradas, ángulos de servos y texto LCD."},
            {"03 Sistemas Digitales/Diseño Lógico/Proyectos/P2/Arduino/Codigo/Codigo.ino",
             "03 Sistemas Digitales/Diseño Lógico/Proyectos/P2/Codigo/control_de_motores_2p_dl1.ino"},
            {}, ""
        });
        out.push_back({
            "digital_riscv_fib_fact", "03", "03 Sistemas Digitales", "DSD", "Diseño de Sistemas Digitales",
            "DSD / Arquitectura: CPU RISC-V RV32IM — Fibonacci, Factorial y Pipeline de 5 Etapas",
            BenchKind::RiscvBench, SourceOrigin::TecDriveDerived,
            "Ensamblar y depurar código RISC-V RV32IM paso a paso inspeccionando registros x0–x31 y riesgos RAW/Load-Use.",
            {"Abrir panel Digital / MCU -> RISC-V.", "Cargar fibonacci.asm o factorial.asm.", "Ejecutar paso a paso o hasta ecall y revisar registros a0/t0 y pipeline."},
            {"03 Sistemas Digitales/Diseño de Sistemas Digitales/Prácticas/Practice With RISC V/fibonacci.asm",
             "03 Sistemas Digitales/Diseño de Sistemas Digitales/Prácticas/Practice With RISC V/factorial.asm"},
            {}, ""
        });

        // 5. Área 04 — Señales y Comunicaciones (Señales, Comms I/II, EM I/II)
        out.push_back({
            "signals_am_dsbsc_modem", "04", "04 Señales y Comunicaciones", "CE-I", "Comunicaciones Eléctricas I",
            "Comunicaciones I: Modulación y Demodulación Coherente AM-DSB-SC (demodulacion_dsb_sc.m)",
            BenchKind::SignalsCommsBench, SourceOrigin::TecDriveDerived,
            "Analizar señal mensaje, portadora, espectro FFT/PSD de doble banda lateral sin portadora y recuperación coherente con filtro pasabajas.",
            {"Abrir panel Análisis -> Señales & EM.", "Ejecutar banco AM-DSB-SC y comparar espectro con demodulacion_dsb_sc.m."},
            {"04 Señales y Comunicaciones/Comunicaciones Eléctricas I/Prácticas/Experimentos/demodulacion_dsb_sc.m",
             "04 Señales y Comunicaciones/Comunicaciones Eléctricas I/Prácticas/Experimentos/codigo2.m"},
            {}, ""
        });
        out.push_back({
            "signals_digital_qpsk_ber", "04", "04 Señales y Comunicaciones", "CE-II", "Comunicaciones Eléctricas II",
            "Comunicaciones II: Modulación Digital QPSK/BPSK, Constelación y Curva BER en AWGN",
            BenchKind::SignalsCommsBench, SourceOrigin::CuratedBuiltin,
            "Evaluar constelación I/Q, diagrama de ojo y tasa de error de bit (BER) frente a Eb/N0.",
            {"Seleccionar modulación QPSK/BPSK y relación Eb/N0 en dB.", "Inspeccionar constelación y BER."},
            {"04 Señales y Comunicaciones/Comunicaciones Eléctricas II"},
            {}, ""
        });
        out.push_back({
            "em_smith_transmission_line", "04", "04 Señales y Comunicaciones", "EM-I", "Teoría Electromagnética I",
            "Electromagnetismo I/II: Línea de Transmisión, Carta de Smith, Γ, VSWR y Stub Simple",
            BenchKind::EmSmithBench, SourceOrigin::TecDriveDerived,
            "Calcular impedancia de entrada Zin(l), coeficiente de reflexión Γ, VSWR, acoplamiento λ/4 y stub de adaptación.",
            {"Definir Z0 = 50 Ω, carga ZL = 100 + j50 Ω y longitud eléctrica l/λ.", "Visualizar punto en Carta de Smith y solución de stub."},
            {"04 Señales y Comunicaciones/Teoría Electromagnética I/Simulaciones/P1.21.ggb",
             "04 Señales y Comunicaciones/Teoría Electromagnética I/Simulaciones/P2.17.ggb"},
            {}, ""
        });

        // 6. Área 05 — Control (EL-4419, Control Automático, EL-5409)
        out.push_back({
            "control_lti_pid_rlocus", "05", "05 Control", "EL-4419", "EL-4419 Análisis y Control de Sistemas Lineales",
            "EL-4419: Respuesta Escalón, Bode (GM/PM), Nyquist, Lugar de Raíces y Sintonía PID",
            BenchKind::ControlSystemBench, SourceOrigin::TecDriveDerived,
            "Evaluar desempeño transitorio (tr, ts, Mp%, ess) y estabilidad en lazo cerrado con controlador PID.",
            {"Abrir panel Análisis -> Control.", "Seleccionar planta (Motor DC / Masa-Resorte / TRMS 33-942).", "Ajustar Kp/Ki/Kd y analizar Escalón, Bode, Nyquist y rlocus."},
            {"05 Control/Control Automático/Simulaciones/Scripts HUGOD/EJ_9_3.m"},
            {}, ""
        });
        out.push_back({
            "control_slx_state_space", "05", "05 Control", "EL-5409", "EL-5409 Laboratorio de Control Automático",
            "Control Automático / EL-5409: Espacio de Estados (.slx) y Planta TRMS 33-942",
            BenchKind::ControlSystemBench, SourceOrigin::TecDriveDerived,
            "Importar modelos .slx de espacio de estados, verificar controlabilidad/observabilidad y simular mediante RK4.",
            {"Importar ej_12_1.slx o p_12_4_simulink.slx desde Archivos.", "Simular respuesta y consultar stepinfo."},
            {"05 Control/Control Automático/Simulaciones/Espacio de Estados/ej_12_1.slx",
             "05 Control/Control Automático/Simulaciones/Espacio de Estados/p_12_4_simulink.slx"},
            {}, ""
        });

        // 7. Área 06 — Electivas (EL-5854 FV, EL-5807 VLSI, Verificación Funcional)
        out.push_back({
            "electiva_pv_iv_mpp", "06", "06 Electivas", "EL-5854", "EL-5854 Sistemas Fotovoltaicos",
            "EL-5854: Celda / Panel Fotovoltaico — Curvas I-V, P-V y Punto de Máxima Potencia (MPP)",
            BenchKind::BreadboardCircuit, SourceOrigin::TecDriveDerived,
            "Caracterizar Voc, Isc y potencia máxima MPP de un módulo fotovoltaico bajo variación de irradiancia G (W/m²) y temperatura T (°C).",
            {"Establecer irradiancia G = 1000 W/m² y T = 25 °C.", "Medir tensión y potencia en carga RL cercana a Vmpp."},
            {"06 Electivas/Sistemas Fotovoltaicos"},
            {
                {"dmm_v", "Tensión de operación del módulo FV", 16.5, 25.0, 4.0, "V"}
            }, ""
        });
        out.push_back({
            "electiva_vlsi_cmos_inverter", "06", "06 Electivas", "EL-5807", "EL-5807 VLSI",
            "EL-5807 VLSI: Inversor CMOS (PMOS + NMOS) — Niveles Lógicos y Curva VTC",
            BenchKind::BreadboardCircuit, SourceOrigin::TecDriveDerived,
            "Medir la curva DC y los márgenes de ruido de un inversor CMOS didáctico con carga e instrumentos reales del banco.",
            {"Alimente VDD con CH1 del GPE a 5 V. Use CH2 en modo independiente para la entrada, con ambas masas unidas.",
             "Conecte el GDM entre los dos drenadores unidos y la masa; use DCV, rango AUTO o 5 V.",
             "Evalúe la rúbrica para barrer CH2 de 0 a 5 V en 41 puntos sin cambiar el ajuste ni el cableado actual.",
             "VIL y VIH son los dos cruces de pendiente −1. Lea VOH y VOL allí, no en los extremos; calcule NML y NMH."},
            {"06 Electivas/VLSI"},
            {
                {"cmos_v:vtc_y0", "Salida medida cuando Vin = 0 V", 5.000, 0.0, 0.05, "V"},
                {"cmos_v:vtc_y5", "Salida medida cuando Vin = 5 V", 0.000, 0.0, 0.05, "V"},
                {"cmos_v:vtc_vil", "VIL: primer cruce de pendiente −1", 2.358, 0.0, 0.05, "V"},
                {"cmos_v:vtc_vih", "VIH: segundo cruce de pendiente −1", 3.064, 0.0, 0.05, "V"},
                {"cmos_v:vtc_voh", "VOH en VIL", 4.651, 0.0, 0.05, "V"},
                {"cmos_v:vtc_vol", "VOL en VIH", 0.282, 0.0, 0.05, "V"},
                {"cmos_v:vtc_nml", "NML = VIL − VOL", 2.075, 0.0, 0.05, "V"},
                {"cmos_v:vtc_nmh", "NMH = VOH − VIH", 1.586, 0.0, 0.05, "V"}
            }, ""
        });
        out.push_back({
            "electiva_vlsi_cmos_nand", "06", "06 Electivas", "EL-5807", "EL-5807 VLSI",
            "EL-5807 VLSI: Compuerta NAND2 CMOS (2 PMOS Paralelo + 2 NMOS Serie)",
            BenchKind::BreadboardCircuit, SourceOrigin::TecDriveDerived,
            "Verificar los cuatro estados de una NAND de cuatro MOSFET con carga de 100 kΩ y multímetro.",
            {"Usar VDD=5 V. A (A3): B4=1, B21=0. B (A7): C4=1, C21=0.",
             "Medir con GDM en DCV. Al evaluar se conserva la lectura actual y se ensayan las otras tres posiciones en una copia del montaje."},
            {"06 Electivas/VLSI"},
            {
                {"cmos_v:00", "NAND (0,0) → 1", 5.0, 0.0, 0.2, "V"},
                {"cmos_v:01", "NAND (0,1) → 1", 5.0, 0.0, 0.2, "V"},
                {"cmos_v:10", "NAND (1,0) → 1", 5.0, 0.0, 0.2, "V"},
                {"cmos_v:11", "NAND (1,1) → 0", 0.0, 0.0, 0.2, "V"}
            }, ""
        });
        out.push_back({
            "electiva_vlsi_cmos_nand3", "06", "06 Electivas", "EL-5807", "EL-5807 VLSI",
            "EL-5807 Tarea 1, 3(a): NAND de tres entradas a nivel transistor",
            BenchKind::BreadboardCircuit, SourceOrigin::TecDriveDerived,
            "Comprobar la tabla DC de la NAND3: tres PMOS en paralelo, tres NMOS en serie y carga de 100 kΩ.",
            {"Alimente VDD a 5 V. Los tres cables de entrada parten de A3, A7 y A19.",
             "A: B4=1/B21=0; B: C4=1/C21=0; C: A20=1/E21=0.",
             "Con GDM en DCV evalúe las ocho posiciones sin modificar el banco activo. No incluye layout del punto 4."},
            {"06 Electivas/VLSI/Tareas y Prácticas/Tarea_1.pdf"},
            {
                {"cmos_v:000","NAND3 000 → 1",5.,0.,.2,"V"},
                {"cmos_v:001","NAND3 001 → 1",5.,0.,.2,"V"},
                {"cmos_v:010","NAND3 010 → 1",5.,0.,.2,"V"},
                {"cmos_v:011","NAND3 011 → 1",5.,0.,.2,"V"},
                {"cmos_v:100","NAND3 100 → 1",5.,0.,.2,"V"},
                {"cmos_v:101","NAND3 101 → 1",5.,0.,.2,"V"},
                {"cmos_v:110","NAND3 110 → 1",5.,0.,.2,"V"},
                {"cmos_v:111","NAND3 111 → 0",0.,0.,.2,"V"}
            }, ""
        });
        out.push_back({
            "electiva_vlsi_cmos_or3", "06", "06 Electivas", "EL-5807", "EL-5807 VLSI",
            "EL-5807 Tarea 1, 3(b): OR de tres entradas a nivel transistor",
            BenchKind::BreadboardCircuit, SourceOrigin::TecDriveDerived,
            "Construir NOR3 con seis MOSFET y conectar su salida al inversor de dos MOSFET para obtener OR3.",
            {"Alimente VDD a 5 V; las entradas parten de A3, A7 y A19.",
             "A: B4=1/B21=0; B: C4=1/C21=0; C: A28=1/E21=0.",
             "Con GDM en DCV evalúe las ocho posiciones en una copia; no se verifica layout del punto 4."},
            {"06 Electivas/VLSI/Tareas y Prácticas/Tarea_1.pdf"},
            {
                {"cmos_v:000","OR3 000 → 0",0.,0.,.2,"V"},
                {"cmos_v:001","OR3 001 → 1",5.,0.,.2,"V"},
                {"cmos_v:010","OR3 010 → 1",5.,0.,.2,"V"},
                {"cmos_v:011","OR3 011 → 1",5.,0.,.2,"V"},
                {"cmos_v:100","OR3 100 → 1",5.,0.,.2,"V"},
                {"cmos_v:101","OR3 101 → 1",5.,0.,.2,"V"},
                {"cmos_v:110","OR3 110 → 1",5.,0.,.2,"V"},
                {"cmos_v:111","OR3 111 → 1",5.,0.,.2,"V"}
            }, ""
        });
        out.push_back({
            "electiva_vlsi_cmos_aoi21", "06", "06 Electivas", "EL-5807", "EL-5807 VLSI",
            "EL-5807 Tarea 1, 3(d): AOI 2-1 a nivel transistor",
            BenchKind::BreadboardCircuit, SourceOrigin::TecDriveDerived,
            "AOI: Y = NO((A Y B) O C). La expresión de la tarea especifica la red que descarga la salida; AOI incluye la inversión.",
            {"Alimente VDD a 5 V; las entradas parten de A3, A7 y A19.",
             "A: B4=1/B21=0; B: C4=1/C21=0; C: A28=1/E21=0.",
             "Mida Y con GDM DCV. La prueba usa seis MOSFET y no verifica el layout del punto 4."},
            {"06 Electivas/VLSI/Tareas y Prácticas/Tarea_1.pdf"},
            {
                {"cmos_v:000","AOI21 000 → 1",5.,0.,.2,"V"},
                {"cmos_v:001","AOI21 001 → 0",0.,0.,.2,"V"},
                {"cmos_v:010","AOI21 010 → 1",5.,0.,.2,"V"},
                {"cmos_v:011","AOI21 011 → 0",0.,0.,.2,"V"},
                {"cmos_v:100","AOI21 100 → 1",5.,0.,.2,"V"},
                {"cmos_v:101","AOI21 101 → 0",0.,0.,.2,"V"},
                {"cmos_v:110","AOI21 110 → 0",0.,0.,.2,"V"},
                {"cmos_v:111","AOI21 111 → 0",0.,0.,.2,"V"}
            }, ""
        });
        std::vector<lab::electronics::TecLabTarget> muxTargets;
        for (int row = 0; row < 64; ++row) {
            const int channel = ((row & 1) << 1) | ((row >> 1) & 1);
            const bool high = (row & (1 << (5 - channel))) != 0;
            auto key = cmosRowKey(row, 6);
            muxTargets.push_back({key, "MUX4 " + key.substr(7) + " → D" + std::to_string(channel),
                                  high ? 5. : 0., 0., .2, "V"});
        }
        out.push_back({
            "electiva_vlsi_cmos_mux4", "06", "06 Electivas", "EL-5807", "EL-5807 VLSI",
            "EL-5807 Tarea 1, 3(c): multiplexor 4:1 a nivel transistor",
            BenchKind::BreadboardCircuit, SourceOrigin::TecDriveDerived,
            "MUX4 estático: seis compuertas de transmisión CMOS y dos inversores. Modelo didáctico D/G/S bidireccional, no verifica transistores discretos ni layout.",
            {"Alimente a 5 V. D0..D3, S0, S1 parten de C50 a C55, respectivamente.",
             "Para elegir 1 use C56/D56, C57/D57, C58/D58 en ese orden; para 0 use C59/D59, C60/D60, C61/D61.",
             "La rúbrica usa orden D0,D1,D2,D3,S0,S1 y mide el GDM DCV entre C62 y C63 para las 64 combinaciones sin cambiar el banco activo."},
            {"06 Electivas/VLSI/Tareas y Prácticas/Tarea_1.pdf"}, std::move(muxTargets), ""
        });
        out.push_back({
            "electiva_vlsi_cmos_nor", "06", "06 Electivas", "EL-5807", "EL-5807 VLSI",
            "EL-5807 VLSI: Compuerta NOR2 CMOS (2 PMOS en serie + 2 NMOS en paralelo)",
            BenchKind::BreadboardCircuit, SourceOrigin::CuratedBuiltin,
            "Comparar la NOR con la NAND intercambiando conexiones en serie y en paralelo, sin sustituir los MOSFET por lógica ideal.",
            {"Usar VDD=5 V. A (A3): B4=1, B21=0. B (A7): C4=1, C21=0.",
             "Medir con GDM en DCV. Al evaluar se conserva la lectura actual y se ensayan las otras tres posiciones en una copia del montaje."},
            {},
            {
                {"cmos_v:00", "NOR (0,0) → 1", 5.0, 0.0, 0.2, "V"},
                {"cmos_v:01", "NOR (0,1) → 0", 0.0, 0.0, 0.2, "V"},
                {"cmos_v:10", "NOR (1,0) → 0", 0.0, 0.0, 0.2, "V"},
                {"cmos_v:11", "NOR (1,1) → 0", 0.0, 0.0, 0.2, "V"}
            }, ""
        });
        out.push_back({
            "electiva_verif_verilog_mult32", "06", "06 Electivas", "VFCI", "Verificación Funcional de Circuitos Integrados",
            "Verificación Funcional: Simulación Verilog RTL (suma.v / multiplier.v) y Visor VCD",
            BenchKind::VerilogVcdBench, SourceOrigin::TecDriveDerived,
            "Simular módulos Verilog combinacionales y secuenciales (multiplicador 32×32 bits) y auditar formas de onda IEEE 1364 VCD.",
            {"Abrir panel Digital / MCU -> HDL / VCD.", "Cargar testbench.v o multiplier_tb.v y pulsar Simular.", "Inspeccionar product[63:0] y señal done."},
            {"06 Electivas/Verificación Funcional de Circuitos Integrados/Videos/S1/testbench.v",
             "06 Electivas/Verificación Funcional de Circuitos Integrados/Videos/S1/Multiplicador_32/multiplier_tb.v"},
            {}, ""
        });

        // 8. Área 07 — Cursos de Servicio (3 plantillas explícitas curated_builtin)
        out.push_back({
            "servicio_ley_ohm_potencia", "07", "07 Cursos de Servicio", "SERV-01", "Cursos de Servicio (Electrotecnia / Fundamentos)",
            "Cursos de Servicio [curated_builtin]: Ley de Ohm y Disipación de Potencia DC",
            BenchKind::BreadboardCircuit, SourceOrigin::CuratedBuiltin,
            "Verificar proporcionalidad I = V/R y potencia P = V·I en un circuito resistivo básico.",
            {"Aplicar 10 V sobre R1 = 1 kΩ.", "Confirmar V = 10 V e I = 10 mA."},
            {},
            {
                {"dmm_v", "Tensión sobre R1", 10.0, 2.0, 0.1, "V"},
                {"psu_i_ma", "Corriente de fuente", 10.0, 3.0, 0.3, "mA"}
            }, ""
        });
        out.push_back({
            "servicio_divisor_resistivo", "07", "07 Cursos de Servicio", "SERV-02", "Cursos de Servicio (Electrotecnia / Fundamentos)",
            "Cursos de Servicio [curated_builtin]: Divisor de Tensión Resistivo 2:1",
            BenchKind::BreadboardCircuit, SourceOrigin::CuratedBuiltin,
            "Aplicar la regla del divisor resistivo con R1 = 2 kΩ y R2 = 1 kΩ a 9 V DC.",
            {"Medir Vout sobre R2 = 1 kΩ.", "Comprobar Vout = 9 × 1/(2+1) = 3.0 V."},
            {},
            {
                {"dmm_v", "Tensión de salida V_R2", 3.0, 2.0, 0.05, "V"}
            }, ""
        });
        out.push_back({
            "servicio_rc_filtro_basico", "07", "07 Cursos de Servicio", "SERV-03", "Cursos de Servicio (Electrotecnia / Fundamentos)",
            "Cursos de Servicio [curated_builtin]: Respuesta Transitoria y Frecuencial RC Básica",
            BenchKind::AcBodeBench, SourceOrigin::CuratedBuiltin,
            "Determinar la constante de tiempo τ = R·C y la frecuencia de corte fc = 1/(2πRC).",
            {"Configurar R = 1 kΩ, C = 1 µF (fc ≈ 159.15 Hz).", "Ejecutar barrido AC/Bode."},
            {},
            {
                {"vout_div_vin", "Ganancia en fc = 159 Hz", 0.707, 12.0, 0.08, "V/V"}
            }, ""
        });

        // 9. Área 09 — Aportes de la Comunidad (ADS1115 PPG/BPM + STL)
        out.push_back({
            "comunidad_ads1115_ppg_bpm", "09", "09 Aportes de la Comunidad", "COM-01", "Instrumentación Biomédica PPG/BPM",
            "Comunidad: Sensor PPG/BPM y Presión con ADC I2C ADS1115 (16 bits)",
            BenchKind::BiomedicalAds1115Bench, SourceOrigin::TecDriveDerived,
            "Adquirir señal fotopletismográfica (PPG) cuantizada por ADS1115, filtrar ruido de 60 Hz y estimar frecuencia cardíaca (BPM).",
            {"Abrir panel Análisis -> Señales & EM -> Monitor Biomédico ADS1115.", "Configurar frecuencia cardíaca sintética y ganancia PGA.", "Verificar detección de picos BPM y presión estimada."},
            {"09 Aportes de la Comunidad/BPMYPRESIONSTEVENYFABRICIO.7z"},
            {}, ""
        });

        return out;
    }();
    return kCatalog;
}

std::optional<CurriculumExperiment> findCurriculumExperiment(const std::string& expId) {
    for (const auto& e : tecCurriculumCatalog()) {
        if (e.id == expId) return e;
    }
    return std::nullopt;
}

std::vector<CurriculumExperiment> listCurriculumByArea(const std::string& areaCode) {
    std::vector<CurriculumExperiment> out;
    for (const auto& e : tecCurriculumCatalog()) {
        if (areaCode.empty() || e.areaCode == areaCode) out.push_back(e);
    }
    return out;
}

std::vector<CurriculumExperiment> listCurriculumByCourse(const std::string& courseQuery) {
    const std::string q = toLowerAscii(courseQuery);
    std::vector<CurriculumExperiment> out;
    for (const auto& e : tecCurriculumCatalog()) {
        if (q.empty() ||
            toLowerAscii(e.courseCode).find(q) != std::string::npos ||
            toLowerAscii(e.courseName).find(q) != std::string::npos) {
            out.push_back(e);
        }
    }
    return out;
}

std::expected<lab::LabBenchState, std::string> makeCurriculumBench(const std::string& expId) {
    auto info = findCurriculumExperiment(expId);
    if (!info) {
        return std::unexpected("Experimento curricular desconocido: " + expId);
    }
    if (!info->legacyTecLabId.empty()) {
        return lab::electronics::makeTecLabBench(info->legacyTecLabId);
    }

    auto st = emptyBench(expId);

    if (expId == "cc_thevenin_maxpower") {
        // Fuente 12 V -> R1=2k (row 1..6) -> R2=2k (row 6..12) y RL=1k (row 6..12) => V_RL = 3.0 V, P = 9 mW
        st.psu.voltage = 12.0;
        st.comps.push_back(mkComp("R1", "R", "H:4:1", "H:4:6", 2000.0));
        st.comps.push_back(mkComp("R2", "R", "H:3:6", "H:3:12", 2000.0));
        st.comps.push_back(mkComp("RL", "R", "H:2:6", "H:2:12", 1000.0));
        st.wires.push_back(mkWire("W1", "PSU_POS", "H:0:1", 0));
        st.wires.push_back(mkWire("W2", "PSU_NEG", "H:0:12", 1));
        st.dmm.probeR = "H:1:6";
        st.dmm.probeB = "H:1:12";
        st.scope.tip1 = "H:0:6";
        st.scope.gnd1 = "H:4:12";
        return st;
    }

    if (expId == "cc_dependent_vcvs") {
        // 2 V -> R1=1k (row 1..6) -> R2=1k (row 6..12) => Vctrl = 1.0 V; VCVS Av=4 -> row 20..12, RL=1k => Vout = 4.0 V
        st.psu.voltage = 2.0;
        st.comps.push_back(mkComp("R1", "R", "H:4:1", "H:4:6", 1000.0));
        st.comps.push_back(mkComp("R2", "R", "H:3:6", "H:3:12", 1000.0));
        st.comps.push_back(mkComp("E1", "VCVS", "H:4:20", "H:4:12", 4.0, "VCVS", 4.0, "H:2:6", "H:2:12"));
        st.comps.push_back(mkComp("RL", "R", "H:3:20", "H:3:26", 1000.0));
        st.wires.push_back(mkWire("W1", "PSU_POS", "H:0:1", 0));
        st.wires.push_back(mkWire("W2", "PSU_NEG", "H:0:12", 1));
        st.wires.push_back(mkWire("W3", "H:1:12", "H:0:26", 1));
        st.dmm.probeR = "H:1:20";
        st.dmm.probeB = "H:1:26";
        st.scope.tip1 = "H:0:20";
        st.scope.gnd1 = "H:2:26";
        return st;
    }

    if (expId == "ca_rlc_resonance_bode") {
        // Generador 4 Vpp @ f0=1591.55 Hz -> L=10mH (row 1..6) -> C=1uF (row 6..12) -> RL=100 (row 12..18)
        st.psu.on = false;
        st.gen.on = true;
        st.gen.wave = "sine";
        st.gen.vpp = 4.0;
        st.gen.freq = 1591.55;
        st.comps.push_back(mkComp("L1", "L", "H:4:1", "H:4:6", 10e-3));
        st.comps.push_back(mkComp("C1", "C", "H:3:6", "H:3:12", 1e-6));
        st.comps.push_back(mkComp("RL", "R", "H:4:12", "H:4:18", 100.0));
        st.wires.push_back(mkWire("W1", "GEN_OUT", "H:0:1", 2));
        st.wires.push_back(mkWire("W2", "GEN_GND", "H:0:18", 1));
        st.scope.ch1On = true;
        st.scope.ch2On = true;
        st.scope.probe1 = "10x";
        st.scope.probe2 = "10x";
        st.scope.sdiv = 200e-6;
        st.scope.vdiv1 = 1.0;
        st.scope.vdiv2 = 1.0;
        st.scope.tip1 = "H:1:1";
        st.scope.gnd1 = "H:1:18";
        st.scope.tip2 = "H:1:12";
        st.scope.gnd2 = "H:2:18";
        return st;
    }

    if (expId == "ca_rlc_parallel_bode") {
        st.psu.on = false;
        st.gen.on = true;
        st.gen.vpp = 4.0;
        st.gen.freq = 1591.55;
        st.comps = {
            mkComp("R1", "R", "H:4:1", "H:4:6", 470.0),
            mkComp("L1", "L", "H:3:6", "H:3:11", 10e-3),
            mkComp("C1", "C", "H:2:6", "H:2:11", 1e-6),
            mkComp("RL", "R", "H:1:6", "H:1:11", 1000.0)
        };
        // A sixth return contact needs a second strip; do not double-book a hole.
        st.wires = {mkWire("W1", "GEN_OUT", "H:0:1", 2), mkWire("W2", "GEN_GND", "H:0:11", 1),
                    mkWire("W3", "H:4:11", "H:4:16", 1)};
        st.scope.ch2On = true;
        st.scope.probe2 = "10x";
        st.scope.sdiv = 500e-6;
        st.scope.vdiv1 = st.scope.vdiv2 = 1.0;
        st.scope.tip1 = "H:1:1"; st.scope.gnd1 = "H:1:16";
        st.scope.tip2 = "H:0:6"; st.scope.gnd2 = "H:2:16";
        return st;
    }

    if (expId == "ca_transformer_stepdown") {
        // Transformador 2:1 (n = 0.5) excitado por generador 10 Vpp @ 1 kHz, carga secundaria RL=1k
        st.psu.on = false;
        st.gen.on = true;
        st.gen.wave = "sine";
        st.gen.vpp = 10.0;
        st.gen.freq = 1000.0;
        st.comps.push_back(mkComp("T1", "TRAFO", "H:4:1", "H:4:12", 0.5, "2:1", 0.995, "H:4:20", "H:4:28"));
        st.comps.push_back(mkComp("RL", "R", "H:3:20", "H:3:28", 1000.0));
        st.wires.push_back(mkWire("W1", "GEN_OUT", "H:0:1", 2));
        st.wires.push_back(mkWire("W2", "GEN_GND", "H:0:12", 1));
        st.wires.push_back(mkWire("W3", "H:1:12", "H:0:28", 1));
        st.scope.ch1On = true;
        st.scope.ch2On = true;
        st.scope.probe1 = "10x";
        st.scope.probe2 = "10x";
        st.scope.sdiv = 250e-6;
        st.scope.vdiv1 = 2.0;
        st.scope.vdiv2 = 2.0;
        st.scope.tip1 = "H:1:1";
        st.scope.gnd1 = "H:2:12";
        st.scope.tip2 = "H:1:20";
        st.scope.gnd2 = "H:1:28";
        return st;
    }

    if (expId == "analog_zener_regulator") {
        st.psu.voltage = 12.0;
        st.comps.push_back(mkComp("Rs", "R", "H:4:1", "H:4:8", 220.0));
        st.comps.push_back(mkComp("DZ1", "ZENER", "H:3:16", "H:3:8", 5.1, "1N4733A", 5.1));
        st.comps.push_back(mkComp("RL", "R", "H:2:8", "H:2:16", 1000.0));
        st.wires.push_back(mkWire("W1", "PSU_POS", "H:0:1", 0));
        st.wires.push_back(mkWire("W2", "PSU_NEG", "H:0:16", 1));
        st.dmm.probeR = "H:1:8";
        st.dmm.probeB = "H:1:16";
        st.scope.tip1 = "H:0:8";
        st.scope.gnd1 = "H:4:16";
        return st;
    }

    if (expId == "analog_bjt_ce_amp") {
        st.psu.voltage = 12.0;
        st.comps.push_back(mkComp("R1", "R", "H:4:1", "H:4:6", 47000.0));
        st.comps.push_back(mkComp("R2", "R", "H:3:6", "H:3:22", 10000.0));
        st.comps.push_back(mkComp("Rc", "R", "H:3:1", "H:4:12", 2200.0));
        st.comps.push_back(mkComp("Re", "R", "H:4:16", "H:4:22", 470.0));
        st.comps.push_back(mkComp("Q1", "BJT_NPN", "H:3:12", "H:2:6", 150.0, "2N2222", 150.0, "H:3:16"));
        st.wires.push_back(mkWire("W1", "PSU_POS", "H:0:1", 0));
        st.wires.push_back(mkWire("W2", "PSU_NEG", "H:0:22", 1));
        st.dmm.probeR = "H:1:12";
        st.dmm.probeB = "H:1:22";
        st.scope.tip1 = "H:0:12";
        st.scope.gnd1 = "H:2:22";
        return st;
    }

    if (expId == "analog_cia_lpf_1st") {
        // Filtro pasabajas 1er orden R=10k, C=15.915nF -> fc = 1000 Hz
        st.psu.on = false;
        st.gen.on = true;
        st.gen.wave = "sine";
        st.gen.vpp = 4.0;
        st.gen.freq = 1000.0;
        st.comps.push_back(mkComp("R1", "R", "H:4:1", "H:4:8", 10000.0));
        st.comps.push_back(mkComp("C1", "C", "H:3:8", "H:3:16", 15.915e-9));
        st.wires.push_back(mkWire("W1", "GEN_OUT", "H:0:1", 2));
        st.wires.push_back(mkWire("W2", "GEN_GND", "H:0:16", 1));
        st.scope.ch1On = true;
        st.scope.ch2On = true;
        st.scope.probe1 = "10x";
        st.scope.probe2 = "10x";
        st.scope.sdiv = 250e-6;
        st.scope.vdiv1 = 1.0;
        st.scope.vdiv2 = 1.0;
        st.scope.tip1 = "H:1:1";
        st.scope.gnd1 = "H:1:16";
        st.scope.tip2 = "H:1:8";
        st.scope.gnd2 = "H:2:16";
        return st;
    }

    if (expId == "analog_cia_chebyshev_hp") {
        // Two equal CR sections in a Sallen–Key HP. K=1+8422/10000.
        // DIP across the gap: LM741 +IN pin3, -IN pin2, OUT pin6, V+ pin7, V- pin4.
        st.psu.on = st.psu.ch1On = st.psu.ch2On = true;
        st.psu.mode = 0;
        st.psu.voltage = st.psu.ch2Voltage = 12.0;
        st.gen.on = true;
        st.gen.wave = "sine";
        st.gen.vpp = 2.0;
        st.gen.freq = 10000.0;
        st.comps.push_back(mkComp("C1", "C", "H:4:1", "H:4:6", 10e-9));
        st.comps.push_back(mkComp("C2", "C", "H:3:6", "H:3:11", 10e-9));
        st.comps.push_back(mkComp("R1", "R", "H:2:6", "H:2:15", 10000.0));
        st.comps.push_back(mkComp("R2", "R", "H:2:11", "H:2:17", 10000.0));
        st.comps.push_back(mkComp("Rf", "R", "H:3:15", "H:3:20", 8422.0));
        st.comps.push_back(mkComp("Rg", "R", "H:1:20", "H:3:27", 10000.0));
        st.comps.push_back(mkComp("U1", "OPAMP", "H:5:32", "H:5:31", 1e5, "LM741", 1e5,
                                  "H:4:32", "H:4:31", "H:5:33"));
        st.wires.push_back(mkWire("W1", "GEN_OUT", "H:0:1", 2));
        st.wires.push_back(mkWire("W2", "GEN_GND", "H:0:22", 1));
        st.wires.push_back(mkWire("W3", "PSU_CH1_POS", "H:0:31", 0));
        st.wires.push_back(mkWire("W4", "PSU_CH1_NEG", "H:0:27", 1));
        st.wires.push_back(mkWire("W5", "PSU_CH2_POS", "H:1:27", 0));
        st.wires.push_back(mkWire("W6", "PSU_CH2_NEG", "H:9:33", 1));
        st.wires.push_back(mkWire("W7", "H:2:27", "H:4:22", 1));
        st.wires.push_back(mkWire("W8", "H:0:11", "H:9:32"));
        st.wires.push_back(mkWire("W9", "H:9:31", "H:0:20"));
        st.wires.push_back(mkWire("W10", "H:0:15", "H:2:32"));
        st.wires.push_back(mkWire("W11", "H:1:17", "H:3:22"));
        st.scope.ch1On = true;
        st.scope.ch2On = true;
        st.scope.probe1 = "10x";
        st.scope.probe2 = "10x";
        st.scope.sdiv = 25e-6;
        st.scope.vdiv1 = 1.0;
        st.scope.vdiv2 = 1.0;
        st.scope.tip1 = "H:1:1";
        st.scope.gnd1 = "H:1:22";
        st.scope.tip2 = "H:1:32";
        st.scope.gnd2 = "H:2:22";
        return st;
    }

    if (expId == "analog_cia_notch_krc") {
        // Corpus-derived topology: 2C bootstraps to U1 output, R/2 returns
        // to common. Scale R/C to ~1 kHz and keep K1=1.5, K2=-1, Q≈1.
        st.psu.on = st.psu.ch1On = st.psu.ch2On = true;
        st.psu.mode = 0;
        st.psu.voltage = st.psu.ch2Voltage = 12.0;
        st.gen.on = true;
        st.gen.wave = "sine";
        st.gen.vpp = 2.0;
        st.gen.freq = 1000.0;
        st.comps.push_back(mkComp("R1", "R", "H:4:1", "H:4:6", 10000.0));
        st.comps.push_back(mkComp("R2", "R", "H:3:6", "H:3:11", 10000.0));
        st.comps.push_back(mkComp("C1", "C", "H:3:1", "H:3:9", 15.915e-9));
        st.comps.push_back(mkComp("C2", "C", "H:2:9", "H:2:11", 15.915e-9));
        st.comps.push_back(mkComp("C3", "C", "H:2:6", "H:3:15", 31.83e-9));
        st.comps.push_back(mkComp("R3", "R", "H:4:9", "H:4:22", 5000.0));
        st.comps.push_back(mkComp("Rf1", "R", "H:3:18", "H:3:23", 5000.0));
        st.comps.push_back(mkComp("Rg1", "R", "H:2:23", "H:3:27", 10000.0));
        st.comps.push_back(mkComp("Ri2", "R", "H:2:18", "H:2:25", 100000.0));
        st.comps.push_back(mkComp("Rf2", "R", "H:3:25", "H:3:28", 100000.0));
        st.comps.push_back(mkComp("U1", "OPAMP", "H:5:32", "H:5:31", 1e5, "LM741", 1e5,
                                  "H:4:32", "H:4:31", "H:5:33"));
        st.comps.push_back(mkComp("U2", "OPAMP", "H:5:42", "H:5:41", 1e5, "LM741", 1e5,
                                  "H:4:42", "H:4:41", "H:5:43"));
        st.wires.push_back(mkWire("W1", "GEN_OUT", "H:0:1", 2));
        st.wires.push_back(mkWire("W2", "GEN_GND", "H:0:22", 1));
        st.wires.push_back(mkWire("W3", "PSU_CH1_POS", "H:0:31", 0));
        st.wires.push_back(mkWire("W4", "PSU_CH1_NEG", "H:0:27", 1));
        st.wires.push_back(mkWire("W5", "PSU_CH2_POS", "H:1:27", 0));
        st.wires.push_back(mkWire("W6", "PSU_CH2_NEG", "H:9:33", 1));
        st.wires.push_back(mkWire("W7", "H:2:27", "H:2:22", 1));
        st.wires.push_back(mkWire("W8", "H:0:11", "H:9:32", 2));
        st.wires.push_back(mkWire("W9", "H:0:23", "H:9:31", 2));
        st.wires.push_back(mkWire("W10", "H:0:18", "H:0:32", 0));
        st.wires.push_back(mkWire("W11", "H:0:15", "H:2:32", 0));
        st.wires.push_back(mkWire("W12", "H:1:31", "H:0:41", 0));
        st.wires.push_back(mkWire("W13", "H:8:33", "H:9:43", 1));
        st.wires.push_back(mkWire("W14", "H:3:22", "H:9:42", 1));
        st.wires.push_back(mkWire("W15", "H:0:25", "H:9:41", 2));
        st.wires.push_back(mkWire("W16", "H:0:28", "H:2:42", 0));
        st.scope.ch1On = true;
        st.scope.ch2On = true;
        st.scope.probe1 = "10x";
        st.scope.probe2 = "10x";
        st.scope.sdiv = .0005;
        st.scope.hPosDiv = -2.0; // later frame excludes most of the turn-on ringing
        st.scope.vdiv1 = .5;
        st.scope.vdiv2 = .05;
        st.scope.tip1 = "H:1:1";
        st.scope.gnd1 = "H:1:22";
        st.scope.tip2 = "H:1:42";
        st.scope.gnd2 = "H:4:27";
        return st;
    }

    if (expId == "analog_cia_ne555_astable") {
        st.psu.voltage = 9.0;
        st.comps.push_back(mkComp("U1", "NE555", "H:4:6", "H:4:10", 1000.0, "NE555", 0.65, "H:4:16", "H:4:1", "H:4:22"));
        st.comps.push_back(mkComp("Ra", "R", "H:3:1", "H:3:10", 10000.0));
        st.comps.push_back(mkComp("Rb", "R", "H:2:10", "H:3:6", 4700.0));
        st.comps.push_back(mkComp("Ct", "C", "H:2:6", "H:3:22", 100e-9));
        st.comps.push_back(mkComp("RL", "R", "H:3:16", "H:2:22", 1000.0));
        st.wires.push_back(mkWire("W1", "PSU_POS", "H:0:1", 0));
        st.wires.push_back(mkWire("W2", "PSU_NEG", "H:0:22", 1));
        st.scope.ch1On = true;
        st.scope.probe1 = "10x";
        st.scope.sdiv = 500e-6;
        st.scope.vdiv1 = 2.0;
        st.scope.tip1 = "H:1:16";
        st.scope.gnd1 = "H:1:22";
        st.dmm.probeR = "H:0:16";
        st.dmm.probeB = "H:1:22";
        return st;
    }

    if (expId == "cc_superposition") {
        // CH1=10V por R1=1k + CH2=6V por R2=1k hacia nodo común (row 8) con RL=1k a GND (row 16) => V=5.333 V
        st.psu.voltage = 10.0;
        st.psu.ch2On = true;
        st.psu.ch2Voltage = 6.0;
        st.comps.push_back(mkComp("R1", "R", "H:4:1", "H:4:8", 1000.0));
        st.comps.push_back(mkComp("R2", "R", "H:4:22", "H:3:8", 1000.0));
        st.comps.push_back(mkComp("RL", "R", "H:2:8", "H:2:16", 1000.0));
        st.wires.push_back(mkWire("W1", "PSU_POS", "H:0:1", 0));
        st.wires.push_back(mkWire("W2", "PSU_NEG", "H:0:16", 1));
        st.wires.push_back(mkWire("W3", "PSU_CH2_POS", "H:0:22", 2));
        st.wires.push_back(mkWire("W4", "PSU_CH2_NEG", "H:1:16", 1));
        st.dmm.probeR = "H:1:8";
        st.dmm.probeB = "H:3:16";
        st.scope.tip1 = "H:0:8";
        st.scope.gnd1 = "H:4:16";
        return st;
    }

    if (expId == "ca_power_factor_correction") {
        // 10 Vpp @ 60 Hz -> Rs=50 (gen) -> shunt 20 Ω -> (100 Ω + 100 mH) || 8.8 µF.
        // CH1/CH2 sample across the shunt with both returns on the load common.
        st.psu.on = false;
        st.gen.on = true;
        st.gen.wave = "sine";
        st.gen.vpp = 10.0;
        st.gen.freq = 60.0;
        st.comps.push_back(mkComp("Rline", "R", "H:4:1", "H:4:6", 20.0));
        st.comps.push_back(mkComp("Rload", "R", "H:3:6", "H:3:12", 100.0));
        // Rload.b and Lload.a must share the row clip, not the same hole.
        st.comps.push_back(mkComp("Lload", "L", "H:0:12", "H:3:18", 0.1));
        st.comps.push_back(mkComp("Ccomp", "C", "H:2:6", "H:2:18", 8.8e-6));
        st.wires.push_back(mkWire("W1", "GEN_OUT", "H:0:1", 2));
        st.wires.push_back(mkWire("W2", "GEN_GND", "H:0:18", 1));
        st.scope.ch1On = true; st.scope.ch2On = true;
        st.scope.probe1 = "10x"; st.scope.probe2 = "10x";
        st.scope.sdiv = 5e-3; st.scope.vdiv1 = 2.0; st.scope.vdiv2 = 2.0;
        st.scope.tip1 = "H:1:1"; st.scope.gnd1 = "H:1:18";
        st.scope.tip2 = "H:1:6"; st.scope.gnd2 = "H:4:18";
        return st;
    }

    if (expId == "analog_diode_clipper") {
        // 8 Vpp @ 1 kHz -> R1=1k (row 1..8) -> D1 1N4148 (row 8 -> row 14) -> PSU Vbias=2.0 V (row 14 -> row 20)
        st.psu.on = true; st.psu.voltage = 2.0;
        st.gen.on = true; st.gen.wave = "sine"; st.gen.vpp = 8.0; st.gen.freq = 1000.0;
        st.comps.push_back(mkComp("R1", "R", "H:4:1", "H:4:8", 1000.0));
        st.comps.push_back(mkComp("D1", "D", "H:3:8", "H:3:14", 0.7, "1N4148"));
        st.comps.push_back(mkComp("RL", "R", "H:2:8", "H:2:20", 100000.0));
        st.wires.push_back(mkWire("W1", "GEN_OUT", "H:0:1", 2));
        st.wires.push_back(mkWire("W2", "GEN_GND", "H:0:20", 1));
        st.wires.push_back(mkWire("W3", "PSU_POS", "H:0:14", 0));
        st.wires.push_back(mkWire("W4", "PSU_NEG", "H:1:20", 1));
        st.scope.ch1On = true; st.scope.probe1 = "10x";
        st.scope.sdiv = 250e-6; st.scope.vdiv1 = 2.0;
        st.scope.tip1 = "H:1:8"; st.scope.gnd1 = "H:3:20";
        return st;
    }

    if (expId == "analog_mosfet_bias") {
        // VDD=10V (row 1), R1=62.4k (row 1..6), R2=30k (row 6..18) => Vg~3.25V; Rd=50 (row 1..12), NMOS 2N7000 (D=12, G=6, S=18)
        st.psu.voltage = 10.0;
        st.comps.push_back(mkComp("R1", "R", "H:4:1", "H:4:6", 62400.0));
        st.comps.push_back(mkComp("R2", "R", "H:3:6", "H:3:18", 30000.0));
        st.comps.push_back(mkComp("Rd", "R", "H:3:1", "H:4:12", 50.0));
        st.comps.push_back(mkComp("M1", "NMOS", "H:3:12", "H:2:6", 2.0, "2N7000", 2.0, "H:4:18"));
        st.wires.push_back(mkWire("W1", "PSU_POS", "H:0:1", 0));
        st.wires.push_back(mkWire("W2", "PSU_NEG", "H:0:18", 1));
        st.dmm.probeR = "H:1:12"; st.dmm.probeB = "H:1:18";
        st.scope.tip1 = "H:0:12"; st.scope.gnd1 = "H:2:18";
        return st;
    }

    if (expId == "analog_diff_pair") {
        // VCC=12V (row 1), Vb=4V (CH2, row 6), Rc1=2.2k (1..10), Rc2=2.2k (1..14), Q1(C=10,B=6,E=18), Q2(C=14,B=6,E=18), Re=2.2k(18..24)
        st.psu.voltage = 12.0; st.psu.ch2On = true; st.psu.ch2Voltage = 4.0;
        st.comps.push_back(mkComp("Rc1", "R", "H:4:1", "H:4:10", 2200.0));
        st.comps.push_back(mkComp("Rc2", "R", "H:3:1", "H:4:14", 2200.0));
        st.comps.push_back(mkComp("Q1", "BJT_NPN", "H:3:10", "H:4:6", 150.0, "2N2222", 150.0, "H:4:18"));
        st.comps.push_back(mkComp("Q2", "BJT_NPN", "H:3:14", "H:3:6", 150.0, "2N2222", 150.0, "H:3:18"));
        st.comps.push_back(mkComp("Re", "R", "H:2:18", "H:2:24", 2200.0));
        st.wires.push_back(mkWire("W1", "PSU_POS", "H:0:1", 0));
        st.wires.push_back(mkWire("W2", "PSU_NEG", "H:0:24", 1));
        st.wires.push_back(mkWire("W3", "PSU_CH2_POS", "H:0:6", 2));
        st.wires.push_back(mkWire("W4", "PSU_CH2_NEG", "H:1:24", 1));
        st.dmm.probeR = "H:1:10"; st.dmm.probeB = "H:3:24";
        st.scope.tip1 = "H:0:10"; st.scope.gnd1 = "H:4:24";
        return st;
    }

    if (expId == "analog_class_ab_stage") {
        // VCC=12V (row 1), Rb1=4.7k (1..6), D1 (6..10), D2 (10..14), Rb2=4.7k (14..22), Qn(C=1,B=6,E=18), Qp(C=22,B=14,E=18), RL=1k(18..22)
        st.psu.voltage = 12.0;
        st.comps.push_back(mkComp("Rb1", "R", "H:4:1", "H:4:6", 4700.0));
        st.comps.push_back(mkComp("D1", "D", "H:3:6", "H:3:10", 0.7, "1N4148"));
        st.comps.push_back(mkComp("D2", "D", "H:3:10", "H:3:14", 0.7, "1N4148"));
        st.comps.push_back(mkComp("Rb2", "R", "H:4:14", "H:4:22", 4700.0));
        st.comps.push_back(mkComp("Qn", "BJT_NPN", "H:3:1", "H:2:6", 150.0, "2N2222", 150.0, "H:4:18"));
        st.comps.push_back(mkComp("Qp", "BJT_PNP", "H:3:22", "H:2:14", 150.0, "2N3906", 150.0, "H:3:18"));
        st.comps.push_back(mkComp("RL", "R", "H:2:18", "H:2:22", 1000.0));
        st.wires.push_back(mkWire("W1", "PSU_POS", "H:0:1", 0));
        st.wires.push_back(mkWire("W2", "PSU_NEG", "H:0:22", 1));
        st.dmm.probeR = "H:1:18"; st.dmm.probeB = "H:1:22";
        st.scope.tip1 = "H:0:18"; st.scope.gnd1 = "H:1:22";
        return st;
    }

    if (expId == "analog_cia_tri_square_gen") {
        // Integrador inversor OpAmp con entrada cuadrada 4 Vpp @ 1 kHz, R=10k, C=22nF, Rf=220k, +/-12V (CH1=12V, CH2=12V en serie / dual)
        st.psu.on = false;
        st.gen.on = true; st.gen.wave = "square"; st.gen.vpp = 4.0; st.gen.freq = 1000.0;
        st.comps.push_back(mkComp("R1", "R", "H:4:1", "H:4:8", 10000.0));
        st.comps.push_back(mkComp("C1", "C", "H:3:8", "H:3:14", 22e-9));
        st.comps.push_back(mkComp("Rf", "R", "H:2:8", "H:2:14", 220000.0));
        st.comps.push_back(mkComp("U1", "OPAMP", "H:4:20", "H:1:8", 1e5, "TL081", 1e5, "H:4:14"));
        st.comps.push_back(mkComp("RL", "R", "H:1:14", "H:3:20", 10000.0));
        st.wires.push_back(mkWire("W1", "GEN_OUT", "H:0:1", 2));
        st.wires.push_back(mkWire("W2", "GEN_GND", "H:0:20", 1));
        st.scope.ch1On = true; st.scope.ch2On = true;
        st.scope.probe1 = "10x"; st.scope.probe2 = "10x";
        st.scope.sdiv = 250e-6; st.scope.vdiv1 = 2.0; st.scope.vdiv2 = 2.0;
        st.scope.tip1 = "H:1:1"; st.scope.gnd1 = "H:1:20";
        st.scope.tip2 = "H:0:14"; st.scope.gnd2 = "H:2:20";
        return st;
    }

    if (expId == "analog_power_buck_dc") {
        // Buck DC-DC: PWM 0..10V (vpp=10, offset=5, 20 kHz, D=0.5) -> L=5mH (1..8) -> C=10uF || RL=1k (8..16)
        st.psu.on = false;
        st.gen.on = true; st.gen.wave = "square"; st.gen.vpp = 10.0; st.gen.offset = 5.0; st.gen.freq = 20000.0; st.gen.duty = 0.5;
        st.comps.push_back(mkComp("L1", "L", "H:4:1", "H:4:8", 5e-3));
        st.comps.push_back(mkComp("C1", "C", "H:3:8", "H:3:16", 10e-6));
        st.comps.push_back(mkComp("RL", "R", "H:2:8", "H:2:16", 1000.0));
        st.wires.push_back(mkWire("W1", "GEN_OUT", "H:0:1", 2));
        st.wires.push_back(mkWire("W2", "GEN_GND", "H:0:16", 1));
        st.scope.ch1On = true; st.scope.probe1 = "10x";
        // 5 ms/div gave 1.20 samples per PWM cycle. Capture 100 cycles
        // at ~11.8 points/cycle; the LC output settles inside the record.
        st.scope.sdiv = 500e-6; st.scope.vdiv1 = 2.0;
        st.scope.tip1 = "H:1:8"; st.scope.gnd1 = "H:1:16";
        st.dmm.probeR = "H:0:8"; st.dmm.probeB = "H:4:16";
        return st;
    }

    if (expId == "analog_power_boost_dc") {
        // Boost DC-DC: Vin=5V (row 1) -> L=1mH (1..8) -> M1 NMOS (D=8, G=12 con PWM 0..8V @ 10kHz, S=20) y D1 (8..16) -> C=10uF || RL=220 (16..20)
        st.psu.on = true; st.psu.voltage = 5.0;
        st.gen.on = true; st.gen.wave = "square"; st.gen.vpp = 8.0; st.gen.offset = 4.0; st.gen.freq = 10000.0; st.gen.duty = 0.5;
        st.comps.push_back(mkComp("L1", "L", "H:4:1", "H:4:8", 1e-3));
        st.comps.push_back(mkComp("M1", "NMOS", "H:3:8", "H:4:12", 2.0, "2N7000", 2.0, "H:4:20"));
        st.comps.push_back(mkComp("D1", "D", "H:2:8", "H:4:16", 0.7, "1N4148"));
        st.comps.push_back(mkComp("C1", "C", "H:3:16", "H:3:20", 10e-6));
        st.comps.push_back(mkComp("RL", "R", "H:2:16", "H:2:20", 220.0));
        st.wires.push_back(mkWire("W1", "PSU_POS", "H:0:1", 0));
        st.wires.push_back(mkWire("W2", "PSU_NEG", "H:0:20", 1));
        st.wires.push_back(mkWire("W3", "GEN_OUT", "H:0:12", 2));
        st.wires.push_back(mkWire("W4", "GEN_GND", "H:1:20", 1));
        st.scope.ch1On = true; st.scope.probe1 = "10x";
        st.scope.sdiv = 200e-6; st.scope.vdiv1 = 2.0;
        st.scope.tip1 = "H:1:16"; st.scope.gnd1 = "H:1:20";
        return st;
    }

    if (expId == "electiva_vlsi_cmos_mux4") {
        st.psu.voltage = 5.;
        std::map<std::string, std::vector<int>> nets;
        int row = 1;
        const auto mos = [&](const std::string& id, bool pmos, const char* d, const char* g, const char* s) {
            const int base = row;
            nets[d].push_back(row++);
            nets[g].push_back(row++);
            nets[s].push_back(row++);
            st.comps.push_back(mkComp(id, pmos ? "PMOS" : "NMOS", mux4Hole(4, base),
                                      mux4Hole(4, base + 1), 1.2, pmos ? "BS250" : "2N7000",
                                      pmos ? .2 : 1.2, mux4Hole(4, base + 2)));
        };
        // Complementary pass devices, not a digital or ideal switch element.
        // Low/high selector inputs gate the pair with opposite polarities.
        const auto tg = [&](int i, const char* d, const char* s, const char* n, const char* p) {
            const auto suffix = std::to_string(i);
            mos("MP" + suffix, true, d, p, s);
            mos("MN" + suffix, false, d, n, s);
        };
        tg(0, "X0", "D0", "nS0", "S0");
        tg(1, "X0", "D1", "S0", "nS0");
        tg(2, "X1", "D2", "nS0", "S0");
        tg(3, "X1", "D3", "S0", "nS0");
        tg(4, "Y", "X0", "nS1", "S1");
        tg(5, "Y", "X1", "S1", "nS1");
        mos("MP6", true, "nS0", "S0", "VDD");
        mos("MN6", false, "nS0", "S0", "0");
        mos("MP7", true, "nS1", "S1", "VDD");
        mos("MN7", false, "nS1", "S1", "0");
        const std::array<const char*, 6> inputs{"D0", "D1", "D2", "D3", "S0", "S1"};
        for (int i = 0; i < 6; ++i) {
            nets[inputs[i]].push_back(49 + i);
            st.wires.push_back(mkWire("SEL" + std::to_string(i), mux4Hole(2, 49 + i), mux4Throw(i, false), 2));
        }
        nets["VDD"].insert(nets["VDD"].end(), {55,56,57});
        nets["0"].insert(nets["0"].end(), {58,59,60,62});
        nets["Y"].push_back(61);
        for (const auto& [name, rows] : nets)
            for (std::size_t i = 1; i < rows.size(); ++i)
                st.wires.push_back(mkWire("MX_" + name + "_" + std::to_string(i),
                                          mux4Hole(0, rows[i - 1]), mux4Hole(1, rows[i]), 4));
        st.wires.push_back(mkWire("MX_VDD_feed", "PSU_POS", mux4Hole(4,55), 0));
        st.wires.push_back(mkWire("MX_GND_feed", "PSU_NEG", mux4Hole(4,58), 1));
        st.comps.push_back(mkComp("RL", "R", mux4Hole(3,61), mux4Hole(3,62), 100000.));
        st.dmm.probeR = mux4Hole(2,61); st.dmm.probeB = mux4Hole(2,62);
        st.scope.ch1On = false; st.scope.probe1 = "off";
        return st;
    }

    if (expId == "electiva_vlsi_cmos_aoi21") {
        st.psu.voltage = 5.;
        st.comps = {
            mkComp("MP1", "PMOS", "H:4:1", "H:4:2", 1.2, "BS250", .2, "H:4:3"),
            mkComp("MP2", "PMOS", "H:4:5", "H:4:6", 1.2, "BS250", .2, "H:4:7"),
            mkComp("MP3", "PMOS", "H:4:17", "H:4:18", 1.2, "BS250", .2, "H:4:19"),
            mkComp("MN1", "NMOS", "H:4:9", "H:4:10", 1.2, "2N7000", 1.2, "H:4:11"),
            mkComp("MN2", "NMOS", "H:4:13", "H:4:14", 1.2, "2N7000", 1.2, "H:4:15"),
            mkComp("MN3", "NMOS", "H:4:22", "H:4:23", 1.2, "2N7000", 1.2, "H:4:24"),
            mkComp("RL", "R", "H:2:9", "H:2:15", 100000.)
        };
        st.wires = {
            mkWire("W1", "PSU_POS", "H:0:3", 0), mkWire("W2", "PSU_NEG", "H:0:20", 1),
            mkWire("W3", "H:1:20", "H:0:2", 2), mkWire("W4", "H:2:20", "H:0:6", 3),
            mkWire("W5", "H:4:20", "H:0:18", 5),
            mkWire("W6", "H:3:2", "H:3:10", 2), mkWire("W7", "H:3:6", "H:3:14", 3),
            mkWire("W8", "H:3:18", "H:3:23", 5),
            mkWire("W9", "H:3:3", "H:3:7", 0), mkWire("W10", "H:3:1", "H:3:5", 4),
            mkWire("W11", "H:0:1", "H:3:19", 4), mkWire("W12", "H:3:17", "H:0:9", 4),
            mkWire("W13", "H:3:11", "H:3:13", 4), mkWire("W14", "H:3:20", "H:3:15", 1),
            mkWire("W15", "H:0:15", "H:3:24", 1),
            mkWire("W16_C_pull_down", "H:2:17", "H:3:22", 4),
            mkWire("W17", "H:1:7", "H:2:27", 0)
        };
        st.dmm.probeR = "H:1:9"; st.dmm.probeB = "H:1:15";
        st.scope.ch1On = false; st.scope.probe1 = "off";
        return st;
    }

    if (expId == "electiva_vlsi_cmos_or3") {
        st.psu.voltage = 5.0;
        st.comps = {
            mkComp("MP1", "PMOS", "H:4:1", "H:4:2", 1.2, "BS250", .2, "H:4:3"),
            mkComp("MP2", "PMOS", "H:4:5", "H:4:6", 1.2, "BS250", .2, "H:4:7"),
            mkComp("MP3", "PMOS", "H:4:17", "H:4:18", 1.2, "BS250", .2, "H:4:19"),
            mkComp("MN1", "NMOS", "H:4:9", "H:4:10", 1.2, "2N7000", 1.2, "H:4:11"),
            mkComp("MN2", "NMOS", "H:4:13", "H:4:14", 1.2, "2N7000", 1.2, "H:4:15"),
            mkComp("MN3", "NMOS", "H:4:22", "H:4:23", 1.2, "2N7000", 1.2, "H:4:24"),
            mkComp("MP4", "PMOS", "H:4:31", "H:4:32", 1.2, "BS250", .2, "H:4:33"),
            mkComp("MN4", "NMOS", "H:4:39", "H:4:38", 1.2, "2N7000", 1.2, "H:4:37"),
            mkComp("RL", "R", "H:2:31", "H:2:37", 100000.0)
        };
        st.wires = {
            mkWire("W1", "PSU_POS", "H:0:3", 0), mkWire("W2", "PSU_NEG", "H:0:20", 1),
            mkWire("W3", "H:1:20", "H:0:2", 2), mkWire("W4", "H:2:20", "H:0:6", 3),
            mkWire("W5", "H:4:20", "H:0:18", 5),
            mkWire("W6", "H:3:2", "H:3:10", 2), mkWire("W7", "H:3:6", "H:3:14", 3),
            mkWire("W8", "H:3:18", "H:3:23", 5),
            mkWire("W9", "H:3:1", "H:3:7", 4), mkWire("W10", "H:3:5", "H:3:19", 4),
            mkWire("W11", "H:3:17", "H:0:9", 4), mkWire("W12", "H:1:9", "H:3:13", 4),
            mkWire("W13", "H:2:9", "H:3:22", 4), mkWire("W14", "H:3:20", "H:3:24", 1),
            mkWire("W15", "H:0:24", "H:3:11", 1), mkWire("W16", "H:1:24", "H:3:15", 1),
            mkWire("W17", "H:2:24", "H:3:37", 1), mkWire("W18", "H:3:3", "H:3:33", 0),
            mkWire("W19", "H:2:33", "H:2:27", 0),
            mkWire("W20_NOR_to_inverter", "H:3:9", "H:3:32", 4),
            mkWire("W21", "H:2:32", "H:3:38", 4), mkWire("W22", "H:3:31", "H:3:39", 4)
        };
        st.dmm.probeR = "H:0:31"; st.dmm.probeB = "H:1:37";
        st.scope.ch1On = false; st.scope.probe1 = "off";
        return st;
    }

    if (expId == "electiva_vlsi_cmos_nand" || expId == "electiva_vlsi_cmos_nor" ||
        expId == "electiva_vlsi_cmos_nand3") {
        // Three adjacent rows per D/G/S package. Connect the series or parallel
        // branches with jumpers, never by stretching a transistor across the board.
        const bool nand3 = expId == "electiva_vlsi_cmos_nand3";
        const bool nand = expId != "electiva_vlsi_cmos_nor";
        st.psu.voltage = 5.0;
        st.comps = {
            mkComp("MP1", "PMOS", "H:4:1",  "H:4:2",  1.2, "BS250",  0.2, "H:4:3"),
            mkComp("MP2", "PMOS", "H:4:5",  "H:4:6",  1.2, "BS250",  0.2, "H:4:7"),
            mkComp("MN1", "NMOS", "H:4:9",  "H:4:10", 1.2, "2N7000", 1.2, "H:4:11"),
            mkComp("MN2", "NMOS", "H:4:13", "H:4:14", 1.2, "2N7000", 1.2, "H:4:15"),
            mkComp("RL", "R", "H:2:9", "H:2:15", 100000.0)
        };
        st.wires = {
            mkWire("W1", "PSU_POS", "H:0:3", 0), mkWire("W2", "PSU_NEG", "H:0:20", 1),
            mkWire("W3", nand ? "H:1:3" : "H:1:20", "H:0:2", 2),
            mkWire("W4", nand ? "H:2:3" : "H:2:20", "H:0:6", 3),
            mkWire("W5", "H:3:2", "H:3:10", 2), mkWire("W6", "H:3:6", "H:3:14", 3),
            mkWire("W7", "H:3:20", "H:3:15", 1), mkWire("W8", "H:3:5", "H:3:9", 4)
        };
        if (nand) {
            st.wires.push_back(mkWire("W9", "H:3:1", "H:2:5", 4));
            st.wires.push_back(mkWire("W10", "H:3:3", "H:3:7", 0));
            st.wires.push_back(mkWire("W11", "H:3:11", "H:3:13", 4));
        } else {
            st.wires.push_back(mkWire("W9", "H:3:1", "H:3:7", 4));
            st.wires.push_back(mkWire("W10", "H:0:9", "H:3:13", 4));
            st.wires.push_back(mkWire("W11", "H:3:11", "H:0:15", 1));
        }
        if (nand3) {
            st.comps.push_back(mkComp("MP3", "PMOS", "H:4:17", "H:4:18", 1.2, "BS250", 0.2, "H:4:19"));
            st.comps.push_back(mkComp("MN3", "NMOS", "H:4:22", "H:4:23", 1.2, "2N7000", 1.2, "H:4:24"));
            // Move only MN2's source off the ground strip; RL and COM retain ground.
            st.wires[6] = mkWire("W7", "H:3:20", "H:3:24", 1);
            st.wires.push_back(mkWire("W12", "H:3:15", "H:3:22", 4));
            st.comps[4].b = "H:2:24";  // ground for RL, independent of the MN2/MN3 junction
            st.wires.push_back(mkWire("W13", "H:3:17", "H:0:9", 4));
            st.wires.push_back(mkWire("W14", "H:3:19", "H:1:7", 0));
            st.wires.push_back(mkWire("W15", "H:3:18", "H:3:23", 5));
            st.wires.push_back(mkWire("W16", "H:0:18", "H:4:20", 5));
        }
        st.dmm.probeR = "H:1:9"; st.dmm.probeB = nand3 ? "H:1:24" : "H:1:15";
        st.scope.ch1On = false; st.scope.probe1 = "off";
        return st;
    }

    if (expId == "analog_power_scr_rectifier") {
        // 12 V DC -> SCR (anodo=row 1, catodo=row 14, gate=row 8 polarizada via Rg=2.2k) -> RL=100 Ohm -> GND
        st.psu.voltage = 12.0;
        st.comps.push_back(mkComp("Q_SCR", "SCR", "H:4:1", "H:4:14", 0.0005, "2N5060", 0.005, "H:4:8"));
        st.comps.push_back(mkComp("Rg", "R", "H:3:1", "H:3:8", 2200.0));
        st.comps.push_back(mkComp("RL", "R", "H:3:14", "H:3:20", 100.0));
        st.wires.push_back(mkWire("W1", "PSU_POS", "H:0:1", 0));
        st.wires.push_back(mkWire("W2", "PSU_NEG", "H:0:20", 1));
        st.dmm.probeR = "H:1:14";
        st.dmm.probeB = "H:1:20";
        st.scope.tip1 = "H:0:14";
        st.scope.gnd1 = "H:2:20";
        return st;
    }

    if (expId == "analog_taller_stage_cond") {
        // OpAmp no inversor: Vin=2 V en + (row 1), Rf=20k (Out row 14 -> - row 8), R1=10k (- row 8 -> GND row 20) => Vout = 6.0 V
        st.psu.voltage = 2.0;
        st.psu.ch2On = true;
        st.psu.ch2Voltage = 12.0;
        st.comps.push_back(mkComp("U1", "OPAMP", "H:4:1", "H:4:8", 1e5, "LM741", 1e5, "H:4:14", "H:4:26", "H:4:20"));
        st.comps.push_back(mkComp("R1", "R", "H:3:8", "H:3:20", 10000.0));
        st.comps.push_back(mkComp("Rf", "R", "H:3:14", "H:2:8", 20000.0));
        st.comps.push_back(mkComp("RL", "R", "H:2:14", "H:2:20", 10000.0));
        st.wires.push_back(mkWire("W1", "PSU_POS", "H:0:1", 0));
        st.wires.push_back(mkWire("W2", "PSU_NEG", "H:0:20", 1));
        st.wires.push_back(mkWire("W3", "PSU_CH2_POS", "H:0:26", 0));
        st.wires.push_back(mkWire("W4", "PSU_CH2_NEG", "H:1:20", 1));
        st.dmm.probeR = "H:1:14";
        st.dmm.probeB = "H:1:20";
        st.scope.tip1 = "H:0:14";
        st.scope.gnd1 = "H:0:20";
        return st;
    }

    if (expId == "electiva_pv_iv_mpp") {
        // 36 celdas, RL equivalente de 20 ohmios: repartir la disipación
        // entre dos resistencias de 40 ohmios evita abrir una rama por calor.
        st.psu.on = false;
        st.comps.push_back(mkComp("PV1", "PV_PANEL", "H:4:4", "H:4:12", 1.0, "36CELL", 21.6));
        auto pvRl = mkComp("RL", "R", "H:3:4", "H:3:12", 40.0);
        auto pvRl2 = mkComp("RL2", "R", "H:2:4", "H:1:13", 40.0);
        pvRl.ratedPowerW = pvRl2.ratedPowerW = 25.0;
        st.comps.push_back(std::move(pvRl));
        st.comps.push_back(std::move(pvRl2));
        st.wires.push_back(mkWire("W1", "PSU_NEG", "H:0:12", 1));
        // Extend the negative strip: RL2 and scope COM each need their own hole.
        st.wires.push_back(mkWire("W2", "H:2:12", "H:0:13", 1));
        st.dmm.probeR = "H:1:4";
        st.dmm.probeB = "H:1:12";
        st.scope.tip1 = "H:0:4";
        st.scope.gnd1 = "H:2:13";
        return st;
    }

    if (expId == "electiva_vlsi_cmos_inverter") {
        // Adjacent terminals. A/B/C are electrically D/G/S; the 2N7000
        // sits in S/G/D order along the strip. W7 extends the common return
        // so the GDM COM has its own hole, separate from both supply leads.
        st.psu.voltage = 5.0;
        st.psu.ch2On = true;
        st.psu.ch2Voltage = 0.0;
        st.comps = {
            mkComp("MP1", "PMOS", "H:4:1", "H:4:2", 1.2, "BS250", 0.2, "H:4:3"),
            mkComp("MN1", "NMOS", "H:4:9", "H:4:8", 1.2, "2N7000", 1.2, "H:4:7"),
            mkComp("RL", "R", "H:1:1", "H:1:7", 100000.0)
        };
        st.wires = {
            mkWire("W1", "PSU_CH1_POS", "H:0:3", 0), mkWire("W2", "PSU_CH1_NEG", "H:0:7", 1),
            mkWire("W3", "PSU_CH2_POS", "H:0:2", 2), mkWire("W4", "PSU_CH2_NEG", "H:2:7", 1),
            mkWire("W5", "H:3:1", "H:3:9", 4), mkWire("W6", "H:3:2", "H:3:8", 2),
            mkWire("W7", "H:3:7", "H:3:14", 1)
        };
        st.dmm.probeR = "H:0:1";
        st.dmm.probeB = "H:2:14";
        st.scope.ch1On = false; st.scope.probe1 = "off";
        return st;
    }

    if (expId == "servicio_ley_ohm_potencia") {
        st.psu.voltage = 10.0;
        st.comps.push_back(mkComp("R1", "R", "H:4:1", "H:4:10", 1000.0));
        st.wires.push_back(mkWire("W1", "PSU_POS", "H:0:1", 0));
        st.wires.push_back(mkWire("W2", "PSU_NEG", "H:0:10", 1));
        st.dmm.probeR = "H:1:1";
        st.dmm.probeB = "H:1:10";
        st.scope.tip1 = "H:2:1";
        st.scope.gnd1 = "H:2:10";
        return st;
    }

    if (expId == "servicio_divisor_resistivo") {
        st.psu.voltage = 9.0;
        st.comps.push_back(mkComp("R1", "R", "H:4:1", "H:4:8", 2000.0));
        st.comps.push_back(mkComp("R2", "R", "H:3:8", "H:3:16", 1000.0));
        st.wires.push_back(mkWire("W1", "PSU_POS", "H:0:1", 0));
        st.wires.push_back(mkWire("W2", "PSU_NEG", "H:0:16", 1));
        st.dmm.probeR = "H:1:8";
        st.dmm.probeB = "H:1:16";
        st.scope.tip1 = "H:0:8";
        st.scope.gnd1 = "H:2:16";
        return st;
    }

    if (expId == "servicio_rc_filtro_basico") {
        st.psu.on = false;
        st.gen.on = true;
        st.gen.wave = "sine";
        st.gen.vpp = 4.0;
        st.gen.freq = 159.15;
        st.comps.push_back(mkComp("R1", "R", "H:4:1", "H:4:8", 1000.0));
        st.comps.push_back(mkComp("C1", "C", "H:3:8", "H:3:16", 1e-6));
        st.wires.push_back(mkWire("W1", "GEN_OUT", "H:0:1", 2));
        st.wires.push_back(mkWire("W2", "GEN_GND", "H:0:16", 1));
        st.scope.ch1On = true;
        st.scope.ch2On = true;
        st.scope.probe1 = "10x";
        st.scope.probe2 = "10x";
        st.scope.sdiv = 2e-3;
        st.scope.vdiv1 = 1.0;
        st.scope.vdiv2 = 1.0;
        st.scope.tip1 = "H:1:1";
        st.scope.gnd1 = "H:1:16";
        st.scope.tip2 = "H:1:8";
        st.scope.gnd2 = "H:2:16";
        return st;
    }

    if (expId == "digital_arduino_i2c_servos") {
        // Diseño Lógico P2 (Codigo.ino): Arduino UNO acoplado a 4 servos (D3,D5,D6,D9),
        // puente H L298N (ENA=D10, IN1=D7, IN2=D2) y bus I2C LCD 0x27 (A4/A5 con pull-ups 4.7k).
        st.psu.on = false;
        st.comps.push_back(mkComp("R_SDA", "R", "H:4:2", "H:4:8", 4700.0));
        st.comps.push_back(mkComp("R_SCL", "R", "H:3:2", "H:3:12", 4700.0));
        st.comps.push_back(mkComp("R_ENA", "R", "H:4:18", "H:4:22", 330.0));
        auto ledEna = mkComp("LED_ENA", "LED", "H:3:22", "H:3:30", 2.0, "GREEN");
        ledEna.ledHex = "#22C55E";
        st.comps.push_back(std::move(ledEna));
        st.comps.push_back(mkComp("R_IN1", "R", "H:4:24", "H:4:28", 330.0));
        auto ledIn1 = mkComp("LED_IN1", "LED", "H:3:28", "H:2:30", 2.0, "AMBER");
        ledIn1.ledHex = "#F59E0B";
        st.comps.push_back(std::move(ledIn1));
        st.wires.push_back(mkWire("W_5V",  "ARD:5V",  "H:0:2",  0));
        st.wires.push_back(mkWire("W_GND", "ARD:GND", "H:0:30", 1));
        st.wires.push_back(mkWire("W_SDA", "ARD:A4",  "H:0:8",  4));
        st.wires.push_back(mkWire("W_SCL", "ARD:A5",  "H:0:12", 5));
        st.wires.push_back(mkWire("W_ENA", "ARD:D10", "H:0:18", 2));
        st.wires.push_back(mkWire("W_IN1", "ARD:D7",  "H:0:24", 3));
        st.dmm.mode = "DCV";
        st.dmm.probeR = "H:1:18";
        st.dmm.probeB = "H:1:30";
        st.scope.ch1On = true;
        st.scope.probe1 = "10x";
        st.scope.vdiv1 = 2.0;
        st.scope.sdiv = 1e-3;
        st.scope.tip1 = "H:2:18";
        st.scope.gnd1 = "H:4:30";
        return st;
    }

    if (expId == "digital_gray_counter") {
        // Diseño Lógico Examen P2: Contador Gray de 3 bits (Q2, Q1, Q0) cableado con 3 LEDs + resistores 330 Ohm
        // LabBridge excita Q0 en H:4:10. Enviar Q0 a la entrada del XOR con B=0;
        // la salida debe tener su propia red para que no compitan dos drivers de 50 Ω.
        st.psu.on = true;
        st.psu.ch1On = true;
        st.psu.voltage = 5.0;
        st.psu.ilimit = 0.5;
        st.comps.push_back(mkComp("U_GRAY", "GATE", "H:4:4", "H:4:6", 5.0, "XOR", 0.0, "H:4:12", "H:4:1", "H:4:30"));
        st.comps.push_back(mkComp("R_Q0", "R", "H:3:12", "H:3:14", 330.0));
        auto ledQ0 = mkComp("LED_Q0", "LED", "H:2:14", "H:2:30", 2.0, "GREEN");
        ledQ0.ledHex = "#22C55E";
        st.comps.push_back(std::move(ledQ0));
        st.comps.push_back(mkComp("R_Q1", "R", "H:3:16", "H:3:20", 330.0));
        auto ledQ1 = mkComp("LED_Q1", "LED", "H:2:20", "H:1:30", 2.0, "AMBER");
        ledQ1.ledHex = "#F59E0B";
        st.comps.push_back(std::move(ledQ1));
        st.comps.push_back(mkComp("R_Q2", "R", "H:3:22", "H:3:26", 330.0));
        auto ledQ2 = mkComp("LED_Q2", "LED", "H:2:26", "H:0:30", 2.0, "BLUE");
        ledQ2.ledHex = "#38BDF8";
        st.comps.push_back(std::move(ledQ2));
        st.wires.push_back(mkWire("W_VCC", "PSU_POS", "H:0:1",  0));
        st.wires.push_back(mkWire("W_GND", "PSU_NEG", "H:9:30", 1));
        st.wires.push_back(mkWire("W_RETURN", "H:5:30", "H:3:30", 1));
        st.wires.push_back(mkWire("W_Q0", "H:4:10", "H:1:4", 2));
        st.wires.push_back(mkWire("W_LOW", "H:6:30", "H:1:6", 1));
        st.dmm.mode = "DCV";
        st.dmm.probeR = "H:1:12";
        st.dmm.probeB = "H:7:30";
        st.scope.ch1On = true;
        st.scope.probe1 = "10x";
        st.scope.vdiv1 = 2.0;
        st.scope.sdiv = 1e-3;
        st.scope.tip1 = "H:0:12";
        st.scope.gnd1 = "H:8:30";
        return st;
    }

    // Bancos especializados (RISC-V, Control, Señales, EM, Verilog, Biomédico)
    // devuelven mesa limpia etiquetada lista para abrir su panel correspondiente.
    return st;
}

lab::electronics::TecLabEvaluation evaluateCurriculumExperiment(
    const std::string& expId,
    const lab::LabBenchState& st,
    const lab::LabBenchOutput& out) {
    auto info = findCurriculumExperiment(expId);
    if (!info) {
        lab::electronics::TecLabEvaluation ev;
        ev.labId = expId;
        ev.summary = "Experimento desconocido: " + expId;
        return ev;
    }
    if (!info->legacyTecLabId.empty()) {
        return lab::electronics::evaluateTecLab(info->legacyTecLabId, st, out);
    }

    lab::electronics::TecLabEvaluation ev;
    ev.labId = info->id;
    ev.title = info->title;
    ev.totalCount = static_cast<int>(info->rubricTargets.size());
    if (ev.totalCount == 0) {
        ev.summary = "Sin rúbrica de banco. Verifique la práctica en su panel especializado.";
        return ev;
    }
    const auto additional = lessonMeasurements(expId, st, out, ev);
    for (const auto& t : info->rubricTargets) {
        lab::electronics::TecLabCheckResult cr;
        cr.metricId = t.metricId;
        cr.label = t.label;
        cr.expected = t.expectedValue;
        cr.unit = t.unit;
        const auto extra = additional.find(t.metricId);
        cr.measured = extra != additional.end() ? extra->second : extractMetric(t.metricId, st, out);
        const double absErr = std::abs(cr.measured - cr.expected);
        const double denom = std::max(std::abs(cr.expected), 1e-9);
        cr.errorPct = (absErr / denom) * 100.0;
        const bool okPct = cr.errorPct <= t.tolerancePct;
        const bool okAbs = (t.absTolerance > 0.0) && (absErr <= t.absTolerance);
        cr.passed = std::isfinite(cr.measured) && (okPct || okAbs);
        if (cr.passed) ev.passedCount++;
        ev.checks.push_back(std::move(cr));
    }
    ev.passed = out.ok && ev.passedCount == ev.totalCount;
    std::ostringstream os;
    os << ev.passedCount << "/" << ev.totalCount << " criterios aprobados ("
       << (ev.passed ? "PASS" : "REVISAR") << ")";
    if (ev.vtc && !ev.vtc->reason.empty()) os << ". " << ev.vtc->reason;
    if (ev.powerFactor && !ev.powerFactor->reason.empty()) os << ". " << ev.powerFactor->reason;
    if (ev.filterResponse && !ev.filterResponse->reason.empty()) os << ". " << ev.filterResponse->reason;
    ev.summary = os.str();
    return ev;
}

std::string tecAreasToJson() {
    std::ostringstream os;
    const auto& areas = tecAreasCatalog();
    os << "{\"count\":" << areas.size() << ",\"areas\":[";
    for (std::size_t i = 0; i < areas.size(); ++i) {
        if (i) os << ",";
        const auto& a = areas[i];
        os << "{"
           << "\"code\":\"" << jsonEsc(a.code) << "\","
           << "\"name\":\"" << jsonEsc(a.name) << "\","
           << "\"description\":\"" << jsonEsc(a.description) << "\","
           << "\"courses\":[";
        for (std::size_t j = 0; j < a.courses.size(); ++j) {
            if (j) os << ",";
            os << "\"" << jsonEsc(a.courses[j]) << "\"";
        }
        os << "]}";
    }
    os << "]}";
    return os.str();
}

namespace {

// Ordered diffusion regions alternate on the P bus; the three N regions
// form a series chain. The gates at x=1,3,5 split both rows. Neither crossing
// poly with metal nor drawing a text label creates a contact.
constexpr std::array<const char*, 4> nand3P{"VDD", "Y", "VDD", "Y"};
constexpr std::array<const char*, 4> nand3N{"Y", "N1", "N2", "VSS"};
constexpr std::array<const char*, 3> nand3G{"A", "B", "C"};

bool nand3MatchesStick(const LabBenchState& state) {
    auto circuit = state;
    // Open only the three deliberately configurable stimulus wires before
    // comparing partitions. A hard short or a second wire remains visible.
    const std::array<std::string, 3> gate{"H:0:2", "H:0:6", "H:0:18"};
    const std::array<std::string, 3> lo{"H:1:20", "H:2:20", "H:4:20"};
    const std::array<std::string, 3> hi{"H:1:3", "H:2:3", "H:0:19"};
    for (std::size_t i = 0; i < gate.size(); ++i) {
        const auto original = circuit.wires.size();
        std::erase_if(circuit.wires, [&](const BenchWire& w) {
            if (w.a == gate[i]) return w.b == lo[i] || w.b == hi[i];
            if (w.b == gate[i]) return w.a == lo[i] || w.a == hi[i];
            return false;
        });
        if (circuit.wires.size() + 1 != original) return false;
    }
    const BoardNets nets(circuit);
    std::map<std::string, std::string> roles;
    std::map<std::string, std::string> reverse;
    const auto bind = [&](const char* role, const std::string& ep) {
        if (ep.empty()) return false;
        const auto actual = nets.node(ep);
        if (roles.contains(role)) return roles.at(role) == actual;
        if (reverse.contains(actual)) return false;
        roles.emplace(role, actual);
        reverse.emplace(actual, role);
        return true;
    };
    if (!bind("VDD", "PSU_POS") || !bind("VSS", "PSU_NEG") ||
        !bind("Y", circuit.dmm.probeR) || !bind("VSS", circuit.dmm.probeB)) return false;
    if (circuit.comps.size() != 7) return false;
    for (std::size_t i = 0; i < 3; ++i) {
        const auto suffix = std::to_string(i + 1);
        for (bool pmos : {true, false}) {
            const auto id = std::string(pmos ? "MP" : "MN") + suffix;
            const auto it = std::find_if(circuit.comps.begin(), circuit.comps.end(),
                                         [&](const BenchComp& c) { return c.id == id; });
            if (it == circuit.comps.end() || it->kind != (pmos ? "PMOS" : "NMOS") ||
                it->pinADisconnected || it->pinBDisconnected || !it->lifted.empty() ||
                !it->failure.empty()) return false;
            const auto& track = pmos ? nand3P : nand3N;
            // For the symmetric classroom MOS model, the represented
            // diffusion endpoints can be traversed in either direction.
            const bool leftIsDrain = !pmos || i % 2 == 1;
            if (!bind(nand3G[i], it->b) ||
                !bind(track[i], leftIsDrain ? it->a : it->c) ||
                !bind(track[i+1], leftIsDrain ? it->c : it->a)) return false;
        }
    }
    return roles.size() == 8;
}

struct StickDeviceNets {
    const char* id;
    const char* drain;
    const char* gate;
    const char* source;
};

constexpr std::array<StickDeviceNets, 8> or3StickNets{{
    {"MP1","P1","A","VDD"}, {"MP2","P2","B","P1"}, {"MP3","X","C","P2"},
    {"MN1","X","A","VSS"}, {"MN2","X","B","VSS"}, {"MN3","X","C","VSS"},
    {"MP4","Y","X","VDD"}, {"MN4","Y","X","VSS"}
}};
constexpr std::array<StickDeviceNets, 6> aoi21StickNets{{
    {"MP1","P1","A","VDD"}, {"MP2","P1","B","VDD"}, {"MP3","Y","C","P1"},
    {"MN1","Y","A","N1"}, {"MN2","N1","B","VSS"}, {"MN3","Y","C","VSS"}
}};

template <std::size_t N>
bool extraStickMatches(const LabBenchState& state, const std::array<StickDeviceNets, N>& expected) {
    auto circuit = state;
    const std::array<std::string, 3> gate{"H:0:2", "H:0:6", "H:0:18"};
    const std::array<std::string, 3> lo{"H:1:20", "H:2:20", "H:4:20"};
    const std::array<std::string, 3> hi{"H:1:3", "H:2:3", "H:0:27"};
    for (std::size_t i = 0; i < gate.size(); ++i) {
        if (std::erase_if(circuit.wires, [&](const BenchWire& w) {
            if (w.a == gate[i]) return w.b == lo[i] || w.b == hi[i];
            if (w.b == gate[i]) return w.a == lo[i] || w.a == hi[i];
            return false;
        }) != 1) return false;
    }
    if (circuit.comps.size() != N + 1) return false;
    const BoardNets nets(circuit);
    std::map<std::string, std::string> byRole;
    std::set<std::string> occupied;
    const auto bind = [&](const char* role, const std::string& ep) {
        if (ep.empty()) return false;
        const auto actual = nets.node(ep);
        if (byRole.contains(role)) return byRole.at(role) == actual;
        if (!occupied.insert(actual).second) return false;
        byRole.emplace(role, actual);
        return true;
    };
    if (!bind("VDD", "PSU_POS") || !bind("VSS", "PSU_NEG") ||
        !bind("Y", circuit.dmm.probeR) || !bind("VSS", circuit.dmm.probeB)) return false;
    for (const auto& p : expected) {
        const auto it = std::find_if(circuit.comps.begin(), circuit.comps.end(),
                                     [&](const BenchComp& c) { return c.id == p.id; });
        if (it == circuit.comps.end() || it->kind != (p.id[1] == 'P' ? "PMOS" : "NMOS") ||
            it->pinADisconnected || it->pinBDisconnected || !it->lifted.empty() ||
            !it->failure.empty() || !bind(p.drain, it->a) || !bind(p.gate, it->b) ||
            !bind(p.source, it->c)) return false;
    }
    return true;
}

} // namespace

std::string nand3StickDiagramToJson(const LabBenchState& state) {
    std::ostringstream os;
    os << R"stick({"kind":"educational_cmos_sticks","exercise":"EL-5807 Tarea 1 §4 / §3(a)","referenceSha256":"f4d2f33e22d587e2a8b7dabfc093f673e6c0193bc4b1e059603ec4f7681ddeda","units":"abstract_grid","foundryRulesChecked":false,"lvsPerformed":false,"schematicPartitionMatches":)stick"
       << (nand3MatchesStick(state) ? "true" : "false") << R"(,"diffusion":[)";
    for (int tr = 0; tr < 2; ++tr) {
        if (tr) os << ',';
        const auto& regions = tr == 0 ? nand3P : nand3N;
        os << "{\"type\":\"" << (tr == 0 ? "p" : "n") << "\",\"y\":" << (tr == 0 ? 2 : 6)
           << ",\"regions\":[";
        for (std::size_t i = 0; i < regions.size(); ++i) {
            if (i) os << ',';
            os << "{\"x\":" << 2*i << ",\"net\":\"" << regions[i] << "\"}";
        }
        os << "]}";
    }
    os << R"(],"poly":[)";
    for (std::size_t i = 0; i < nand3G.size(); ++i) {
        if (i) os << ',';
        os << "{\"net\":\"" << nand3G[i] << "\",\"line\":[" << 2*i+1 << ",1," << 2*i+1 << ",7]}";
    }
    os << R"(],"metal1":[{"net":"VDD","lines":[[0,0,4,0],[0,0,0,2],[4,0,4,2]]},{"net":"Y","lines":[[0,4,6,4],[2,2,2,4],[6,2,6,4],[0,4,0,6]]},{"net":"VSS","lines":[[6,6,6,8]]}],"diffusionContacts":[[0,2],[2,2],[4,2],[6,2],[0,6],[6,6]]})";
    return os.str();
}

std::string or3StickDiagramToJson(const LabBenchState& state) {
    std::ostringstream os;
    os << R"stick({"kind":"educational_cmos_sticks","exercise":"EL-5807 Tarea 1 §4 / §3(b)","referenceSha256":"f4d2f33e22d587e2a8b7dabfc093f673e6c0193bc4b1e059603ec4f7681ddeda","units":"abstract_grid","foundryRulesChecked":false,"lvsPerformed":false,"schematicPartitionMatches":)stick"
       << (extraStickMatches(state, or3StickNets) ? "true" : "false")
       << R"(,"diffusion":[{"type":"p","y":2,"regions":[{"x":0,"net":"VDD"},{"x":2,"net":"P1"},{"x":4,"net":"P2"},{"x":6,"net":"X"}]},{"type":"n","y":6,"regions":[{"x":0,"net":"VSS"},{"x":2,"net":"X"},{"x":4,"net":"VSS"},{"x":6,"net":"X"}]},{"type":"p","y":2,"regions":[{"x":10,"net":"VDD"},{"x":12,"net":"Y"}]},{"type":"n","y":6,"regions":[{"x":10,"net":"VSS"},{"x":12,"net":"Y"}]}],"poly":[{"net":"A","line":[1,1,1,7]},{"net":"B","line":[3,1,3,7]},{"net":"C","line":[5,1,5,7]},{"net":"X","line":[11,1,11,7]}],"metal1":[{"net":"VDD","lines":[[0,0,10,0],[0,0,0,2],[10,0,10,2]]},{"net":"VSS","lines":[[0,8,10,8],[0,6,0,8],[4,6,4,8],[10,6,10,8]]},{"net":"X","lines":[[2,4,11,4],[2,4,2,6],[6,2,6,6]]},{"net":"Y","lines":[[12,2,12,6]]}],"diffusionContacts":[[0,2],[6,2],[10,2],[12,2],[0,6],[2,6],[4,6],[6,6],[10,6],[12,6]],"polyContacts":[[11,4]]})";
    return os.str();
}

std::string aoi21StickDiagramToJson(const LabBenchState& state) {
    std::ostringstream os;
    os << R"stick({"kind":"educational_cmos_sticks","exercise":"EL-5807 Tarea 1 §4 / §3(d)","referenceSha256":"f4d2f33e22d587e2a8b7dabfc093f673e6c0193bc4b1e059603ec4f7681ddeda","units":"abstract_grid","foundryRulesChecked":false,"lvsPerformed":false,"schematicPartitionMatches":)stick"
       << (extraStickMatches(state, aoi21StickNets) ? "true" : "false")
       << R"(,"diffusion":[{"type":"p","y":2,"regions":[{"x":0,"net":"P1"},{"x":2,"net":"VDD"},{"x":4,"net":"P1"},{"x":6,"net":"Y"}]},{"type":"n","y":6,"regions":[{"x":0,"net":"Y"},{"x":2,"net":"N1"},{"x":4,"net":"VSS"},{"x":6,"net":"Y"}]}],"poly":[{"net":"A","line":[1,1,1,7]},{"net":"B","line":[3,1,3,7]},{"net":"C","line":[5,1,5,7]}],"metal1":[{"net":"P1","lines":[[0,3,4,3],[0,2,0,3],[4,2,4,3]]},{"net":"VDD","lines":[[2,0,2,2]]},{"net":"Y","lines":[[0,4,6,4],[0,4,0,6],[6,2,6,6]]},{"net":"VSS","lines":[[4,6,4,8]]}],"diffusionContacts":[[0,2],[2,2],[4,2],[6,2],[0,6],[4,6],[6,6]],"polyContacts":[]})";
    return os.str();
}

namespace {

void appendStickDiagramJson(std::ostream& os, const CurriculumExperiment& e) {
    if (e.id != "electiva_vlsi_cmos_nand3" && e.id != "electiva_vlsi_cmos_or3" &&
        e.id != "electiva_vlsi_cmos_aoi21") return;
    if (const auto bench = makeCurriculumBench(e.id)) {
        os << ",\"stickDiagram\":";
        if (e.id == "electiva_vlsi_cmos_nand3") os << nand3StickDiagramToJson(*bench);
        else if (e.id == "electiva_vlsi_cmos_or3") os << or3StickDiagramToJson(*bench);
        else os << aoi21StickDiagramToJson(*bench);
    }
}

} // namespace

std::string tecCurriculumToJson(const std::string& areaCodeFilter) {
    const auto list = listCurriculumByArea(areaCodeFilter);
    std::ostringstream os;
    os << "{\"count\":" << list.size() << ",\"experiments\":[";
    for (std::size_t i = 0; i < list.size(); ++i) {
        if (i) os << ",";
        const auto& e = list[i];
        os << "{"
           << "\"id\":\"" << jsonEsc(e.id) << "\","
           << "\"areaCode\":\"" << jsonEsc(e.areaCode) << "\","
           << "\"areaName\":\"" << jsonEsc(e.areaName) << "\","
           << "\"courseCode\":\"" << jsonEsc(e.courseCode) << "\","
           << "\"courseName\":\"" << jsonEsc(e.courseName) << "\","
           << "\"title\":\"" << jsonEsc(e.title) << "\","
           << "\"benchKind\":\"" << benchKindToString(e.benchKind) << "\","
           << "\"sourceOrigin\":\"" << sourceOriginToString(e.sourceOrigin) << "\","
           << "\"objectives\":\"" << jsonEsc(e.objectives) << "\","
           << "\"steps\":[";
        for (std::size_t j = 0; j < e.procedureSteps.size(); ++j) {
            if (j) os << ",";
            os << "\"" << jsonEsc(e.procedureSteps[j]) << "\"";
        }
        os << "],\"relatedDriveFiles\":[";
        for (std::size_t j = 0; j < e.relatedDriveFiles.size(); ++j) {
            if (j) os << ",";
            os << "\"" << jsonEsc(e.relatedDriveFiles[j]) << "\"";
        }
        os << "],\"targetCount\":" << e.rubricTargets.size();
        appendStickDiagramJson(os, e);
        os << "}";
    }
    os << "]}";
    return os.str();
}

std::string tecCurriculumCourseToJson(const std::string& courseQuery, const std::string& areaCodeFilter) {
    auto matches = listCurriculumByCourse(courseQuery);
    if (!areaCodeFilter.empty() && areaCodeFilter != "ALL") {
        std::erase_if(matches, [&](const CurriculumExperiment& e) { return e.areaCode != areaCodeFilter; });
    }
    std::ostringstream os;
    os << "{\"ok\":true,\"courseQuery\":\"" << jsonEsc(courseQuery) << "\",\"count\":" << matches.size()
       << ",\"practices\":[";
    for (std::size_t i = 0; i < matches.size(); ++i) {
        if (i) os << ',';
        const auto& e = matches[i];
        os << "{\"id\":\"" << jsonEsc(e.id) << "\",\"area\":\"" << jsonEsc(e.areaCode)
           << "\",\"courseCode\":\"" << jsonEsc(e.courseCode) << "\",\"title\":\"" << jsonEsc(e.title) << "\"";
        appendStickDiagramJson(os, e);
        os << '}';
    }
    os << "]}";
    return os.str();
}

} // namespace lab::curriculum
