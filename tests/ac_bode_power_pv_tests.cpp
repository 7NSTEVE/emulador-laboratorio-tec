#include "curriculum/tec_curriculum_catalog.h"
#include "engine.h"
#include "lab_circuit.h"
#include "ngspice_backend.h"
#include "numerics/cmos_vtc.h"
#include "schematics/kicad_exporter.h"
#include "spice_netlist.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdlib>
#include <iostream>
#include <set>
#include <string>
#include <vector>

namespace {

int gPassed = 0;
int gFailed = 0;

void check(bool cond, const std::string& msg) {
    if (cond) {
        ++gPassed;
    } else {
        ++gFailed;
        std::cerr << "[FAIL] " << msg << "\n";
    }
}

void checkNear(double actual, double expected, double tol, const std::string& msg) {
    const double diff = std::fabs(actual - expected);
    if (std::isfinite(actual) && diff <= tol) {
        ++gPassed;
    } else {
        ++gFailed;
        std::cerr << "[FAIL] " << msg << " | actual=" << actual
                  << " expected=" << expected << " tol=" << tol << "\n";
    }
}

double maxRelDiffVsNgspice(const lab::AcSweepResult& mna, const lab::AcSweepResult& ng,
                           const std::vector<lab::Element>& elements, const std::string& output = "out") {
    if (!mna.ok || !ng.ok || mna.points.empty() || ng.points.empty()) return 100.0;
    double maxRelPct = 0.0;
    double previousHz = 0.0;
    for (const auto& pNg : ng.points) {
        if (!std::isfinite(pNg.freqHz) || pNg.freqHz <= previousHz) return 100.0;
        previousHz = pNg.freqHz;
        // Match the sweep grids before comparing gains; never skip invalid points.
        double bestDist = 1e30;
        const lab::AcSweepPoint* best = nullptr;
        for (const auto& pM : mna.points) {
            double d = std::fabs(std::log10(pM.freqHz) - std::log10(pNg.freqHz));
            if (d < bestDist) {
                bestDist = d;
                best = &pM;
            }
        }
        if (!best || bestDist > 0.02) return 100.0;
        auto reference = best->gain;
        if (bestDist > 1.e-9) {
            // On fractional decades MNA and .ac dec round the step count differently.
            // Evaluate MNA at the real spice frequency, not a nearby resonance.
            const auto exact = lab::solveAC(elements, "V1", output, pNg.freqHz, pNg.freqHz * 1.000001, 1);
            if (!exact.ok || exact.points.empty()) return 100.0;
            reference = exact.points.front().gain;
        }
        const double magM = std::abs(reference);
        const double magN = std::abs(pNg.gain);
        if (!std::isfinite(magM) || !std::isfinite(magN)) return 100.0;
        const double scale = std::max({magM, magN, 1e-3});
        const double relPct = (std::abs(reference - pNg.gain) / scale) * 100.0;
        maxRelPct = std::max(maxRelPct, relPct);
    }
    return maxRelPct;
}

} // namespace

int main() {
    using namespace lab;
    const auto ngInfo = probeNgspice();
    std::cout << "[INFO] ngspice available=" << (ngInfo.available ? "yes" : "no")
              << " version=" << ngInfo.version << "\n";

    {
        LabBenchState st;
        BenchComp r, c;
        r.id = "R1"; r.kind = "R"; r.a = "H:1:2"; r.b = "H:1:8"; r.nominal = r.actual = 50.0;
        c.id = "C1"; c.kind = "C"; c.a = "H:2:8"; c.b = "H:2:14"; c.nominal = c.actual = 100e-12;
        c.esr = 0.001;
        st.comps = {r, c};
        const auto run = [](const LabBenchState& s) {
            return solveBenchVnaPassive50(s, "H:0:2", "H:0:8", "H:0:14", 10e6, 50e6);
        };
        const auto before = benchStateToJson(st);
        const auto shuntP2 = run(st);
        check(before == benchStateToJson(st), "VNA leaves the original bench untouched");
        st.comps[1].a = "H:2:2";
        const auto shuntP1 = run(st);
        bool sameTransmission = shuntP2.ok && shuntP1.ok &&
                                shuntP2.points.size() == 22 && shuntP1.points.size() == 22;
        bool first = sameTransmission, second = sameTransmission;
        double separation = 0.0;
        if (sameTransmission) {
            for (size_t i = 0; i < 22; ++i) {
                const auto& a = shuntP2.points[i];
                const auto& b = shuntP1.points[i];
                const auto t = 100.0 / std::complex<double>(0.001, -1.0 / (2.0 * std::acos(-1.0) * a.freqHz * 100e-12));
                const auto den = 3.0 + t;
                first &= std::abs(a.s11 - 1.0 / den) < 1e-6;
                second &= std::abs(b.s11 - (1.0 - t) / den) < 1e-6;
                sameTransmission &= a.freqHz == b.freqHz &&
                    std::abs(a.s21 - 2.0 / den) < 1e-6 && std::abs(b.s21 - 2.0 / den) < 1e-6;
                separation = std::max(separation, std::abs(a.s11 - b.s11));
            }
        }
        check(first && second && sameTransmission && separation > 0.7,
              "VNA physical terminal move changes S11, not S21, against ABCD over 22 points");
        st.wires.push_back({"short", "H:3:2", "H:3:14", 0});
        check(!run(st).ok, "VNA rejects a selected input tied to COM");
    }

    // =========================================================================
    // Lab9 capability pilot only: two simultaneous meter input loads in one
    // 5 s voltage acquisition. Not the full guided LED bench or a GUI clock.
    {
        constexpr double duration = 5.0, cap = 1e-3, rin = 10e6, r = 1000.0, rs = 0.05;
        constexpr int steps = 10000;
        constexpr double dt = duration / steps;
        Element v; v.id = "STEP"; v.kind = Element::Kind::VSource; v.a = "src"; v.b = "0";
        v.source.type = SourceDesc::Type::Step; v.source.v0 = 0.0; v.source.v1 = 5.0;
        // Sample zero is genuinely unenergized; the first right-endpoint
        // receives 5 V and advances the capacitor by exactly one time step.
        v.source.t0 = dt / 2.0;
        const auto resistor = [](const char* id, const char* a, const char* b, double value) {
            Element e; e.id = id; e.kind = Element::Kind::Resistor; e.a = a; e.b = b; e.R = value;
            return e;
        };
        Element c; c.id = "C"; c.kind = Element::Kind::Capacitor; c.a = "cap"; c.b = "0"; c.C = cap; c.v0 = 0.;
        const auto run = [&](bool meter2) {
            std::vector<Element> elements{v, resistor("RS", "src", "in", rs), resistor("R", "in", "cap", r),
                                          c, resistor("DMM1_RIN", "cap", "0", rin)};
            if (meter2) elements.push_back(resistor("DMM2_RIN", "in", "cap", rin));
            return solveTransient(elements, duration, steps, {"in", "cap"});
        };
        const auto both = run(true);
        const auto single = run(false);
        const auto compare = [&](const TransientResult& tr, bool meter2) {
            if (!tr.ok || !tr.final.ok || !tr.final.converged || tr.steps != steps ||
                tr.tEnd != duration || !tr.traces.contains("in") || !tr.traces.contains("cap")) return false;
            const auto& input = tr.traces.at("in");
            const auto& vc = tr.traces.at("cap");
            if (input.size() != steps + 1 || vc.size() != steps + 1 ||
                std::abs(input[0]) > 1e-12 || std::abs(vc[0]) > 1e-12) return false;
            const double rp = meter2 ? 1.0 / (1.0 / r + 1.0 / rin) : r;
            const double rpath = rs + rp;
            const double tau = cap / (1.0 / rin + 1.0 / rpath);
            const double limit = 5.0 * rin / (rin + rpath);
            for (const int i : {200, 2000, steps}) {
                const double t = i * dt;
                const double exact = -limit * std::expm1(-t / tau);
                const double discrete = -limit * std::expm1(-i * std::log1p(dt / tau));
                const double vr = input[i] - vc[i];
                if (!(std::abs(vc[i] - discrete) < 1e-7 && std::abs(vc[i] - exact) < .00055 &&
                      std::abs(vr - (5.0 - exact) * rp / rpath) < .00055 &&
                      std::abs((5.0 - input[i]) / rs - vr / rp) < 1e-8)) return false;
            }
            return true;
        };
        const bool bothValid = compare(both, true), singleValid = compare(single, false);
        check(bothValid && singleValid, "Lab9 pilot: two physical 10 MOhm loads match analytic 5 s RC trajectory");
        check(bothValid && singleValid &&
                  both.traces.at("cap")[2000] - single.traces.at("cap")[2000] > 0.0001,
              "Lab9 pilot: removing only DMM2 has a measurable raw effect on DMM1");
    }

    // 1. AC Bode: RC LPF 1er orden (R=10k, C=15.915494nF => fc = 1000 Hz)
    // =========================================================================
    {
        Element vs; vs.id = "V1"; vs.kind = Element::Kind::VSource; vs.a = "in"; vs.b = "0";
        vs.source.type = SourceDesc::Type::Dc; vs.source.value = 0.0;
        Element r; r.id = "R1"; r.kind = Element::Kind::Resistor; r.a = "in"; r.b = "out"; r.R = 10000.0;
        Element c; c.id = "C1"; c.kind = Element::Kind::Capacitor; c.a = "out"; c.b = "0"; c.C = 15.9154943e-9;
        std::vector<Element> els = {vs, r, c};

        auto ac = solveAC(els, "V1", "out", 10.0, 100000.0, 40);
        check(ac.ok, "RC LPF solveAC ok");
        checkNear(ac.cutoffMinus3DbHz, 1000.0, 15.0, "RC LPF fc = 1000 Hz");
        checkNear(ac.points.front().magDb, 0.0, 0.05, "RC LPF passband 0 dB at 10 Hz");
        checkNear(ac.points.back().magDb, -40.0, 0.2, "RC LPF -40 dB at 100*fc");
        // Verificar punto en 1 kHz exacto: mag = -3.0103 dB, fase = -45 deg
        auto ac1k = solveAC(els, "V1", "out", 1000.0, 1000.001, 1);
        check(ac1k.ok && !ac1k.points.empty(), "RC LPF exact 1 kHz");
        checkNear(ac1k.points[0].magDb, -3.0103, 0.02, "RC LPF mag at fc = -3.01 dB");
        checkNear(ac1k.points[0].phaseDeg, -45.0, 0.1, "RC LPF phase at fc = -45 deg");

        if (ngInfo.available) {
            auto ng = solveACNgspice(els, "V1", "out", 10.0, 100000.0, 40);
            check(ng.ok, "RC LPF solveACNgspice ok");
            checkNear(ng.cutoffMinus3DbHz, 1000.0, 15.0, "RC LPF ngspice fc = 1000 Hz");
            check(ng.points.size() == ac.points.size(), "RC LPF ngspice complete sweep");
            if (!ng.points.empty()) {
                checkNear(ng.points.front().freqHz, 10.0, 1e-6, "RC LPF ngspice start 10 Hz");
                checkNear(ng.points.back().freqHz, 100000.0, 1e-3, "RC LPF ngspice end 100 kHz");
            }
            double errPct = maxRelDiffVsNgspice(ac, ng, els);
            check(errPct < 0.5, "RC LPF MNA vs ngspice < 0.5% (got " + std::to_string(errPct) + "%)");
        }
    }

    // =========================================================================
    // 2. AC Bode: RL HPF (L=10mH, R=62.8318 Ohm => fc = 1000 Hz)
    // =========================================================================
    {
        Element vs; vs.id = "V1"; vs.kind = Element::Kind::VSource; vs.a = "in"; vs.b = "0";
        Element r; r.id = "R1"; r.kind = Element::Kind::Resistor; r.a = "in"; r.b = "out"; r.R = 62.831853;
        Element l; l.id = "L1"; l.kind = Element::Kind::Inductor; l.a = "out"; l.b = "0"; l.L = 10e-3;
        std::vector<Element> els = {vs, r, l};

        auto ac = solveAC(els, "V1", "out", 10.0, 100000.0, 40);
        check(ac.ok, "RL HPF solveAC ok");
        checkNear(ac.cutoffMinus3DbHz, 1000.0, 15.0, "RL HPF fc = 1000 Hz");
        if (ngInfo.available) {
            auto ng = solveACNgspice(els, "V1", "out", 10.0, 100000.0, 40);
            check(ng.ok, "RL HPF ngspice ok");
            double errPct = maxRelDiffVsNgspice(ac, ng, els);
            check(errPct < 0.5, "RL HPF MNA vs ngspice < 0.5% (got " + std::to_string(errPct) + "%)");
        }
    }

    // =========================================================================
    // 3. AC Bode: Resonancia Serie RLC (L=10mH, C=1uF, R=20 Ohm => f0=1591.55 Hz, Q=5.0)
    // =========================================================================
    {
        Element vs; vs.id = "V1"; vs.kind = Element::Kind::VSource; vs.a = "in"; vs.b = "0";
        Element l; l.id = "L1"; l.kind = Element::Kind::Inductor; l.a = "in"; l.b = "n1"; l.L = 10e-3;
        Element c; c.id = "C1"; c.kind = Element::Kind::Capacitor; c.a = "n1"; c.b = "out"; c.C = 1e-6;
        Element r; r.id = "R1"; r.kind = Element::Kind::Resistor; r.a = "out"; r.b = "0"; r.R = 20.0;
        std::vector<Element> els = {vs, l, c, r};

        auto ac = solveAC(els, "V1", "out", 100.0, 20000.0, 80);
        check(ac.ok, "RLC resonance solveAC ok");
        checkNear(ac.resonanceHz, 1591.55, 25.0, "RLC f0 = 1591.55 Hz");
        checkNear(ac.qualityFactorQ, 5.0, 0.2, "RLC Q = 5.0");
        if (ngInfo.available) {
            auto ng = solveACNgspice(els, "V1", "out", 100.0, 20000.0, 80);
            check(ng.ok, "RLC ngspice ok");
            double errPct = maxRelDiffVsNgspice(ac, ng, els);
            check(errPct < 0.5, "RLC MNA vs ngspice < 0.5% (got " + std::to_string(errPct) + "%)");
        }
    }

    // =========================================================================
    // 4. AC Bode: Filtro Notch Twin-T (f_notch = 1000 Hz)
    // =========================================================================
    {
        Element vs; vs.id = "V1"; vs.kind = Element::Kind::VSource; vs.a = "in"; vs.b = "0";
        Element r1; r1.id = "R1"; r1.kind = Element::Kind::Resistor; r1.a = "in"; r1.b = "n1"; r1.R = 10000.0;
        Element r2; r2.id = "R2"; r2.kind = Element::Kind::Resistor; r2.a = "n1"; r2.b = "out"; r2.R = 10000.0;
        Element c3; c3.id = "C3"; c3.kind = Element::Kind::Capacitor; c3.a = "n1"; c3.b = "0"; c3.C = 31.8309886e-9;
        Element c1; c1.id = "C1"; c1.kind = Element::Kind::Capacitor; c1.a = "in"; c1.b = "n2"; c1.C = 15.9154943e-9;
        Element c2; c2.id = "C2"; c2.kind = Element::Kind::Capacitor; c2.a = "n2"; c2.b = "out"; c2.C = 15.9154943e-9;
        Element r3; r3.id = "R3"; r3.kind = Element::Kind::Resistor; r3.a = "n2"; r3.b = "0"; r3.R = 5000.0;
        std::vector<Element> els = {vs, r1, r2, c3, c1, c2, r3};

        auto ac = solveAC(els, "V1", "out", 100.0, 10000.0, 50);
        check(ac.ok, "Twin-T Notch solveAC ok");
        double minDb = 0.0, fMin = 0.0;
        for (const auto& p : ac.points) {
            if (p.magDb < minDb) { minDb = p.magDb; fMin = p.freqHz; }
        }
        check(minDb < -35.0, "Twin-T Notch depth < -35 dB (got " + std::to_string(minDb) + " dB)");
        checkNear(fMin, 1000.0, 30.0, "Twin-T f_notch = 1000 Hz");
        if (ngInfo.available) {
            auto ng = solveACNgspice(els, "V1", "out", 100.0, 10000.0, 50);
            check(ng.ok, "Twin-T ngspice ok");
            double errPct = maxRelDiffVsNgspice(ac, ng, els);
            check(errPct < 0.5, "Twin-T MNA vs ngspice < 0.5% (got " + std::to_string(errPct) + "%)");
        }
    }

    // =========================================================================
    // 5. Fuentes Dependientes: VCVS, VCCS, CCVS, CCCS + ngspice crosscheck
    // =========================================================================
    {
        // VCVS: Vin=2V -> R1=1k, R2=1k => Vc=1V; E1(Av=4) -> Vout=4V
        Element v1; v1.id = "V1"; v1.kind = Element::Kind::VSource; v1.a = "in"; v1.b = "0"; v1.source.value = 2.0;
        Element r1; r1.id = "R1"; r1.kind = Element::Kind::Resistor; r1.a = "in"; r1.b = "vc"; r1.R = 1000.0;
        Element r2; r2.id = "R2"; r2.kind = Element::Kind::Resistor; r2.a = "vc"; r2.b = "0"; r2.R = 1000.0;
        Element e1; e1.id = "E1"; e1.kind = Element::Kind::Vcvs; e1.a = "out"; e1.b = "0"; e1.c = "vc"; e1.d = "0"; e1.gain = 4.0;
        Element rl; rl.id = "RL"; rl.kind = Element::Kind::Resistor; rl.a = "out"; rl.b = "0"; rl.R = 1000.0;
        std::vector<Element> els = {v1, r1, r2, e1, rl};
        auto dc = solveDC(els);
        check(dc.ok, "VCVS DC ok");
        checkNear(dc.V("out"), 4.0, 1e-4, "VCVS Vout = 4.0 V");
        if (ngInfo.available) {
            auto ng = solveDCNgspice(els);
            check(ng.ok, "VCVS ngspice DC ok");
            checkNear(dc.V("out"), ng.V("out"), 1e-3, "VCVS MNA vs ngspice");
        }
    }
    {
        // VCCS: Vin=2V -> G1(gm=0.01 S) -> I=20mA from 0->out (a=0, b=out) into RL=200 Ohm => Vout = +4.0 V
        Element v1; v1.id = "V1"; v1.kind = Element::Kind::VSource; v1.a = "in"; v1.b = "0"; v1.source.value = 2.0;
        Element g1; g1.id = "G1"; g1.kind = Element::Kind::Vccs; g1.a = "0"; g1.b = "out"; g1.c = "in"; g1.d = "0"; g1.gain = 0.01;
        Element rl; rl.id = "RL"; rl.kind = Element::Kind::Resistor; rl.a = "out"; rl.b = "0"; rl.R = 200.0;
        std::vector<Element> els = {v1, g1, rl};
        auto dc = solveDC(els);
        check(dc.ok, "VCCS DC ok");
        checkNear(dc.V("out"), 4.0, 1e-4, "VCCS Vout = 4.0 V");
        if (ngInfo.available) {
            auto ng = solveDCNgspice(els);
            check(ng.ok, "VCCS ngspice DC ok");
            checkNear(dc.V("out"), ng.V("out"), 1e-3, "VCCS MNA vs ngspice");
        }
    }
    {
        // CCVS (4-pin sense): Vin=5V -> R1=1k (in->s1) -> sense(s1->0), I_sense=5mA; H1(Rm=1000 Ohm) => Vout=5.0 V
        Element v1; v1.id = "V1"; v1.kind = Element::Kind::VSource; v1.a = "in"; v1.b = "0"; v1.source.value = 5.0;
        Element r1; r1.id = "R1"; r1.kind = Element::Kind::Resistor; r1.a = "in"; r1.b = "s1"; r1.R = 1000.0;
        Element h1; h1.id = "H1"; h1.kind = Element::Kind::Ccvs; h1.a = "out"; h1.b = "0"; h1.c = "s1"; h1.d = "0"; h1.gain = 1000.0;
        Element rl; rl.id = "RL"; rl.kind = Element::Kind::Resistor; rl.a = "out"; rl.b = "0"; rl.R = 500.0;
        std::vector<Element> els = {v1, r1, h1, rl};
        auto dc = solveDC(els);
        check(dc.ok, "CCVS DC ok");
        checkNear(dc.V("out"), 5.0, 1e-4, "CCVS Vout = 5.0 V");
        if (ngInfo.available) {
            auto ng = solveDCNgspice(els);
            check(ng.ok, "CCVS ngspice DC ok");
            checkNear(dc.V("out"), ng.V("out"), 1e-3, "CCVS MNA vs ngspice");
        }
    }
    {
        // CCCS (4-pin sense): I_sense=2mA (2V/1k), beta=5 => I_out=10mA into RL=300 Ohm => Vout=3.0 V
        Element v1; v1.id = "V1"; v1.kind = Element::Kind::VSource; v1.a = "in"; v1.b = "0"; v1.source.value = 2.0;
        Element r1; r1.id = "R1"; r1.kind = Element::Kind::Resistor; r1.a = "in"; r1.b = "s1"; r1.R = 1000.0;
        Element f1; f1.id = "F1"; f1.kind = Element::Kind::Cccs; f1.a = "0"; f1.b = "out"; f1.c = "s1"; f1.d = "0"; f1.gain = 5.0;
        Element rl; rl.id = "RL"; rl.kind = Element::Kind::Resistor; rl.a = "out"; rl.b = "0"; rl.R = 300.0;
        std::vector<Element> els = {v1, r1, f1, rl};
        auto dc = solveDC(els);
        check(dc.ok, "CCCS DC ok");
        checkNear(dc.V("out"), 3.0, 1e-4, "CCCS Vout = 3.0 V");
        if (ngInfo.available) {
            auto ng = solveDCNgspice(els);
            check(ng.ok, "CCCS ngspice DC ok");
            checkNear(dc.V("out"), ng.V("out"), 1e-3, "CCCS MNA vs ngspice");
        }
    }

    // =========================================================================
    // 6. Transformador acoplado 2:1 (n=0.5, k=0.995, L1=2H, L2=0.5H) AC + ngspice
    // =========================================================================
    {
        Element v1; v1.id = "V1"; v1.kind = Element::Kind::VSource; v1.a = "in"; v1.b = "0";
        v1.source.type = SourceDesc::Type::Sine; v1.source.vpp = 10.0; v1.source.freq = 1000.0;
        Element t1; t1.id = "T1"; t1.kind = Element::Kind::Transformer;
        t1.a = "in"; t1.b = "0"; t1.c = "sec"; t1.d = "0";
        t1.L = 2.0; t1.turnsRatio = 0.5; t1.L2 = 0.5; t1.kCoupling = 0.995; t1.rWinding = 0.2;
        Element rl; rl.id = "RL"; rl.kind = Element::Kind::Resistor; rl.a = "sec"; rl.b = "0"; rl.R = 1000.0;
        std::vector<Element> els = {v1, t1, rl};

        auto ac = solveAC(els, "V1", "sec", 100.0, 10000.0, 20);
        check(ac.ok, "Transformer AC ok");
        auto ac1k = solveAC(els, "V1", "sec", 1000.0, 1000.001, 1);
        check(ac1k.ok && !ac1k.points.empty(), "Transformer AC 1 kHz ok");
        checkNear(std::abs(ac1k.points[0].gain), 0.495, 0.015, "Transformer 2:1 gain ~ 0.495");

        auto tr = solveTransient(els, 3e-3, 1200, {"in", "sec"});
        check(tr.ok, "Transformer transient ok");
        auto stIn = analyzeTrace(tr.traces["in"], tr.dt);
        auto stSec = analyzeTrace(tr.traces["sec"], tr.dt);
        checkNear(stSec.vpp / std::max(1e-9, stIn.vpp), 0.495, 0.04, "Transformer transient V2/V1 ~ 0.495");

        if (ngInfo.available) {
            auto ng = solveACNgspice(els, "V1", "sec", 100.0, 10000.0, 20);
            check(ng.ok, "Transformer ngspice AC ok");
            double errPct = maxRelDiffVsNgspice(ac, ng, els, "sec");
            check(errPct < 0.5, "Transformer MNA vs ngspice < 0.5% (got " + std::to_string(errPct) + "%)");
        }
    }

    // =========================================================================
    // 7. PMOS + Inversor CMOS VTC (márgenes de ruido NM_H / NM_L) + ngspice
    // =========================================================================
    {
        auto evalCmos = [&](double vin) -> double {
            Element vdd; vdd.id = "VDD"; vdd.kind = Element::Kind::VSource; vdd.a = "vdd"; vdd.b = "0"; vdd.source.value = 5.0;
            Element vi; vi.id = "VIN"; vi.kind = Element::Kind::VSource; vi.a = "in"; vi.b = "0"; vi.source.value = vin;
            Element mp; mp.id = "MP1"; mp.kind = Element::Kind::Pmos; mp.a = "out"; mp.b = "in"; mp.c = "vdd"; mp.vth = 1.2; mp.kp = 0.2; mp.lambda = 0.02;
            Element mn; mn.id = "MN1"; mn.kind = Element::Kind::Nmos; mn.a = "out"; mn.b = "in"; mn.c = "0"; mn.vth = 1.2; mn.kp = 0.2; mn.lambda = 0.02;
            Element rl; rl.id = "RL"; rl.kind = Element::Kind::Resistor; rl.a = "out"; rl.b = "0"; rl.R = 1e6;
            auto s = solveDC({vdd, vi, mp, mn, rl});
            check(s.ok, "CMOS VTC DC ok at Vin=" + std::to_string(vin));
            return s.V("out");
        };
        const double voh = evalCmos(0.0);
        const double vmid = evalCmos(2.5);
        const double vol = evalCmos(5.0);
        checkNear(voh, 5.0, 0.05, "CMOS V_OH = 5.0 V");
        checkNear(vmid, 2.5, 0.15, "CMOS V_M = 2.5 V (simétrico)");
        checkNear(vol, 0.0, 0.05, "CMOS V_OL = 0.0 V");

        // Crosscheck CMOS inverter at Vin=1.8V (both conducting / transition) against ngspice
        if (ngInfo.available) {
            Element vdd; vdd.id = "VDD"; vdd.kind = Element::Kind::VSource; vdd.a = "vdd"; vdd.b = "0"; vdd.source.value = 5.0;
            Element vi; vi.id = "VIN"; vi.kind = Element::Kind::VSource; vi.a = "in"; vi.b = "0"; vi.source.value = 2.5;
            Element mp; mp.id = "MP1"; mp.kind = Element::Kind::Pmos; mp.a = "out"; mp.b = "in"; mp.c = "vdd"; mp.vth = 1.2; mp.kp = 0.2; mp.lambda = 0.02;
            Element mn; mn.id = "MN1"; mn.kind = Element::Kind::Nmos; mn.a = "out"; mn.b = "in"; mn.c = "0"; mn.vth = 1.2; mn.kp = 0.2; mn.lambda = 0.02;
            Element rl; rl.id = "RL"; rl.kind = Element::Kind::Resistor; rl.a = "out"; rl.b = "0"; rl.R = 1e6;
            std::vector<Element> els = {vdd, vi, mp, mn, rl};
            auto mna = solveDC(els);
            auto ng = solveDCNgspice(els);
            check(ng.ok, "CMOS ngspice DC ok");
            checkNear(mna.V("out"), ng.V("out"), 0.02, "CMOS MNA vs ngspice at Vin=2.5V");
        }
    }

    // =========================================================================
    // 8. Tiristor SCR: bloqueo sin disparo (negativo), disparo y enclavamiento
    // =========================================================================
    {
        // 8a. Negativo: compuerta sin corriente -> SCR permanece en bloqueo (V_K ~ 0 V)
        Element vs; vs.id = "V1"; vs.kind = Element::Kind::VSource; vs.a = "vcc"; vs.b = "0"; vs.source.value = 12.0;
        Element scr; scr.id = "Q1"; scr.kind = Element::Kind::Scr; scr.a = "vcc"; scr.b = "k"; scr.c = "g";
        scr.iGateTrig = 1e-3; scr.iHold = 5e-3;
        Element rg; rg.id = "Rg"; rg.kind = Element::Kind::Resistor; rg.a = "g"; rg.b = "0"; rg.R = 10000.0;
        Element rl; rl.id = "RL"; rl.kind = Element::Kind::Resistor; rl.a = "k"; rl.b = "0"; rl.R = 100.0;
        auto sOff = solveDC({vs, scr, rg, rl});
        check(sOff.ok, "SCR OFF DC ok");
        check(sOff.V("k") < 0.05, "SCR sin disparo bloquea (V_K < 0.05 V)");

        // 8b. Con corriente de compuerta I_G > I_GT -> dispara y conduce (~11 V en RL)
        Element rgOn; rgOn.id = "Rg"; rgOn.kind = Element::Kind::Resistor; rgOn.a = "vcc"; rgOn.b = "g"; rgOn.R = 2200.0;
        auto sOn = solveDC({vs, scr, rgOn, rl});
        check(sOn.ok, "SCR ON DC ok");
        check(sOn.V("k") > 10.0 && sOn.V("k") < 11.6, "SCR disparado conduce (V_K ~ 11 V, got " + std::to_string(sOn.V("k")) + ")");

        // 8c. Transitorio: pulso breve de compuerta enclava SCR hasta que la fuente cae a 0
        Element vg; vg.id = "VG"; vg.kind = Element::Kind::VSource; vg.a = "g_src"; vg.b = "0";
        vg.source.type = SourceDesc::Type::Pulse; vg.source.vpp = 5.0; vg.source.offset = 2.5;
        vg.source.freq = 200.0; vg.source.duty = 0.2;
        Element rgP; rgP.id = "Rg"; rgP.kind = Element::Kind::Resistor; rgP.a = "g_src"; rgP.b = "g"; rgP.R = 500.0;
        auto tr = solveTransient({vs, vg, scr, rgP, rl}, 4e-3, 400, {"k", "g_src"});
        check(tr.ok, "SCR transient latching ok");
        // Al final (t=4ms), pulso de gate ya cayó a 0 V (duty=0.2 de 5ms = 1ms), pero SCR debe seguir enclavado!
        check(tr.traces["g_src"].back() < 0.5, "SCR gate pulse returned to 0 V");
        check(tr.traces["k"].back() > 10.0, "SCR remains latched ON after gate pulse ends");
    }

    // =========================================================================
    // 9. Panel Fotovoltaico (PV): curva I-V / P-V, irradiancia, temperatura y ngspice
    // =========================================================================
    {
        Element pv; pv.id = "PV1"; pv.kind = Element::Kind::PvCell;
        pv.a = "p"; pv.b = "0"; pv.iPhoto = 1.0; pv.cellsSeries = 36.0;
        pv.irradianceWm2 = 1000.0; pv.tempC = 25.0; pv.rSeries = 0.35; pv.rShunt = 200.0;

        auto c1000 = sweepPvCurve(pv, 80);
        check(c1000.ok, "PV sweep 1000 W/m2 ok");
        checkNear(c1000.vocV, 21.45, 0.5, "PV Voc ~ 21.45 V");
        checkNear(c1000.iscA, 1.0, 0.02, "PV Isc ~ 1.0 A");
        check(c1000.pmppW > 14.0 && c1000.pmppW < 20.0, "PV Pmpp in realistic range (14-20 W)");
        check(c1000.fillFactor > 0.65 && c1000.fillFactor < 0.88, "PV Fill Factor in [0.65, 0.88]");

        // Irradiancia 500 W/m2 -> Isc ~ 0.5 A, Pmpp ~ mitad
        Element pv500 = pv; pv500.irradianceWm2 = 500.0;
        auto c500 = sweepPvCurve(pv500, 60);
        check(c500.ok, "PV sweep 500 W/m2 ok");
        checkNear(c500.iscA, 0.50, 0.02, "PV Isc scales linearly with G");
        check(c500.pmppW < c1000.pmppW * 0.55 && c500.pmppW > c1000.pmppW * 0.40, "PV Pmpp scales with G");

        // Temperatura 55 C -> Voc disminuye ~2.0-2.5 V respecto a 25 C
        Element pvHot = pv; pvHot.tempC = 55.0;
        auto cHot = sweepPvCurve(pvHot, 60);
        check(cHot.ok, "PV sweep 55 C ok");
        check(cHot.vocV < c1000.vocV - 1.5 && cHot.vocV > c1000.vocV - 3.5, "PV Voc drops with temperature (+30 C)");

        // Crosscheck PV + carga RL=20 Ohm contra ngspice-47
        if (ngInfo.available) {
            Element rl; rl.id = "RL"; rl.kind = Element::Kind::Resistor; rl.a = "p"; rl.b = "0"; rl.R = 20.0;
            auto mna = solveDC({pv, rl});
            auto ng = solveDCNgspice({pv, rl});
            check(mna.ok && ng.ok, "PV MNA + ngspice DC ok");
            double relPct = std::fabs(mna.V("p") - ng.V("p")) / std::max(1.0, std::fabs(ng.V("p"))) * 100.0;
            check(relPct < 0.5, "PV MNA vs ngspice < 0.5% (got " + std::to_string(relPct) + "%)");
        }
    }

    // =========================================================================
    // 10. Todas las prácticas nuevas de Fase 1 en tecCurriculumCatalog()
    // =========================================================================
    {
        const std::vector<std::string> fase1Ids = {
            "cc_thevenin_maxpower", "cc_dependent_vcvs", "cc_superposition",
            "ca_rlc_resonance_bode", "ca_rlc_parallel_bode", "ca_transformer_stepdown", "ca_power_factor_correction",
            "analog_diode_clipper", "analog_zener_regulator", "analog_mosfet_bias",
            "analog_bjt_ce_amp", "analog_diff_pair", "analog_class_ab_stage",
            "analog_cia_lpf_1st", "analog_cia_chebyshev_hp", "analog_cia_notch_krc",
            "analog_cia_tri_square_gen", "analog_cia_ne555_astable",
            "analog_power_buck_dc", "analog_power_boost_dc", "analog_power_scr_rectifier",
            "analog_taller_stage_cond",
            "electiva_pv_iv_mpp", "electiva_vlsi_cmos_inverter", "electiva_vlsi_cmos_nand", "electiva_vlsi_cmos_nor",
            "servicio_ley_ohm_potencia", "servicio_divisor_resistivo", "servicio_rc_filtro_basico"
        };
        check(fase1Ids.size() >= 29, "Al menos 29 prácticas curriculares verificadas en Fase 1");
        const auto uniqueHoles = [](const LabBenchState& st) {
            std::set<std::string> holes;
            auto occupy = [&](const auto& ep) { return !ep.starts_with("H:") || holes.insert(ep).second; };
            for (const auto& c : st.comps)
                for (const auto* p : {&c.a, &c.b, &c.c, &c.d, &c.e}) if (!occupy(*p)) return false;
            for (const auto& w : st.wires) if (!occupy(w.a) || !occupy(w.b)) return false;
            for (const auto* p : {&st.dmm.probeR, &st.dmm.probeB, &st.scope.tip1, &st.scope.gnd1,
                                  &st.scope.tip2, &st.scope.gnd2}) if (!occupy(*p)) return false;
            return true;
        };
        for (const auto& id : fase1Ids) {
            auto stExp = lab::curriculum::makeCurriculumBench(id);
            check(stExp.has_value(), "makeCurriculumBench(" + id + ") ok");
            if (!stExp) continue;
            auto out = solveBench(*stExp);
            check(out.ok && out.dc.ok, "solveBench(" + id + ") ok");
            auto ev = lab::curriculum::evaluateCurriculumExperiment(id, *stExp, out);
            check(ev.passed, "Rubrica PASS para " + id + " (" + ev.summary + ")");
            if (!ev.passed)
                for (const auto& row : ev.checks)
                    std::cerr << "[DETAIL] " << id << " " << row.metricId << " expected="
                              << row.expected << " measured=" << row.measured << "\n";
            if (id == "electiva_pv_iv_mpp") {
                // Independent terminal KCL for this fixture. BenchComp's 0.20
                // ohm ESR differs from the 0.35 ohm curve fixture above.
                // 36 cells at 25 C/1000 W/m2, 1 A photocurrent, GDM 50 V +
                // 10x GDS loads. The branch temperature does not feed back here.
                const auto expectedTerminalV = [](double loadS) {
                    constexpr double rs = .20, rsh = 200.0;
                    constexpr double nVt = 36.0 * 1.25 * 8.617333262e-5 * 298.15;
                    const double i0 = 1.0 / std::expm1(21.6 / nVt);
                    const double g = loadS + 1.0 / 11.1e6 + 1.0 / 10.0e6;
                    double lo = 0.0, hi = 21.6;
                    for (int i = 0; i < 64; ++i) {
                        const double v = .5 * (lo + hi), current = v * g, junction = v + current * rs;
                        const double residual = 1.0 - i0 * std::expm1(junction / nVt) - junction / rsh - current;
                        if (residual > 0.0) lo = v;
                        else hi = v;
                    }
                    return .5 * (lo + hi);
                };
                const auto checkDcv = [](const auto& result, double expectedV, const std::string& label) {
                    const auto counts = [](double v) { return std::round(v / .001) * .001; };
                    check(result.dmmConnected && !result.dmmMain.overload && result.dmmMain.fullScale == 50.0,
                          label + " rango GDM de 50 V");
                    checkNear(result.dmmRawV, expectedV, .03, label + " tensión terminal sin cuantizar");
                    checkNear(result.dmmMain.value, counts(expectedV), .03, label + " lectura DCV");
                    checkNear(result.dmmMain.value, counts(result.dmmRawV), 1e-9, label + " resolución GDM de 1 mV");
                };
                const double expectedLoadedV = expectedTerminalV(2.0 / 40.0);
                // Plan 809 advances the bench and latches faults, unlike a snapshot.
                auto live = *stExp;
                const auto loaded = advanceBench(live);
                const auto rated = curriculum::evaluateCurriculumExperiment(id, live, loaded);
                check(uniqueHoles(live) && loaded.ok && loaded.dc.ok && loaded.dc.converged &&
                      loaded.dmmConnected && rated.passed && rated.passedCount == 1,
                      "FV 20 ohm: contactos distintos y criterio de carga tras avance térmico");
                checkDcv(loaded, expectedLoadedV, "FV 20 ohm (punto de carga, no MPP ni Voc)");
                const auto resistor = [](auto& bench, const std::string& name) {
                    return std::find_if(bench.comps.begin(), bench.comps.end(), [&](const auto& c) { return c.id == name; });
                };
                const auto diagnostic = [](const auto& solved, const std::string& name) {
                    return std::find_if(solved.compDiags.begin(), solved.compDiags.end(),
                                        [&](const auto& d) { return d.id == name; });
                };
                for (const std::string loadId : {"RL", "RL2"}) {
                    const auto c = resistor(live, loadId);
                    const auto d = diagnostic(loaded, loadId);
                    check(c != live.comps.end() && d != loaded.compDiags.end() &&
                          c->nominal == 40.0 && c->actual == 40.0 && c->ratedPowerW == 25.0 &&
                          c->failure.empty() && !d->openBranch && d->thermal.tempC < 275.0,
                          "FV " + loadId + " sigue conectada, 40 ohmios/25 W y sin daño");
                    if (d != loaded.compDiags.end()) {
                        checkNear(d->currentA, expectedLoadedV / 40.0, .003, "FV " + loadId + " corriente compartida");
                        checkNear(d->thermal.powerW, expectedLoadedV * expectedLoadedV / 40.0, .08,
                                  "FV " + loadId + " disipación compartida");
                    }
                }

                // Same electrical load, former single thermal branch. Its
                // snapshot voltage is good; the settled circuit must reject Voc.
                auto fragile = *stExp;
                std::erase_if(fragile.comps, [](const auto& c) { return c.id == "RL2"; });
                const auto only = resistor(fragile, "RL");
                check(only != fragile.comps.end(), "FV control: rama RL única presente");
                if (only != fragile.comps.end()) {
                    only->nominal = only->actual = 20.0;
                    const auto before = solveBench(fragile);
                    const auto hot = diagnostic(before, "RL");
                    check(before.ok && hot != before.compDiags.end() &&
                          hot->thermal.powerW < 25.0 && hot->thermal.tempC > 275.0,
                          "FV control: 20 ohmios pasan potencia nominal pero exceden temperatura");
                    const auto after = advanceBench(fragile);
                    const auto open = diagnostic(after, "RL");
                    const auto invalid = curriculum::evaluateCurriculumExperiment(id, fragile, after);
                    check(only->failure == "burned" && open != after.compDiags.end() && open->openBranch &&
                          !invalid.passed && invalid.passedCount == 0,
                          "FV control: carga abierta por temperatura no acredita el punto de carga");
                    checkDcv(after, expectedTerminalV(0.0), "FV control: circuito abierto");
                }
            }
            if (id == "ca_rlc_parallel_bode") {
                check(uniqueHoles(*stExp), "RLC paralelo: sin solapamiento de terminales");
                // Independent two-node reduction: load CH1 and CH2 separately, and
                // keep the generator resistance and the capacitor's 0.2 ohm ESR.
                for (bool spice : {false, true}) {
                    if (spice && !ngInfo.available) continue;
                    BenchAcProvenance origin;
                    const auto sweep = solveBenchAC(*stExp, 100., 100000., 96, "", spice, &origin);
                    check(sweep.ok && origin.backend == (spice ? "ngspice" : "mna_ac") &&
                          origin.fallbackReason.empty() && sweep.points.size() >= 288,
                          "RLC paralelo: barrido sin sustitución del motor " + origin.backend);
                    double worst = 0.;
                    for (const auto& p : sweep.points) {
                        const std::complex<double> s{0., 2. * std::acos(-1.) * p.freqHz};
                        const auto probe = 1.e-7 + s * 10.e-12;
                        const auto tank = 1. / (probe + 1.e-3 + 1. / (s * .01) + 1. / (.2 + 1. / (s * 1.e-6)));
                        const auto load = 1. / (probe + 1. / (470. + tank));
                        const auto expected = load / (50. + load) * tank / (470. + tank);
                        const auto error = std::abs(p.gain / expected - 1.);
                        if (!std::isfinite(error)) { worst = 1.; break; }
                        worst = std::max(worst, error);
                    }
                    check(worst < .005, "RLC paralelo: magnitud y fase frente a solución compleja, error < 0.5 %");
                    std::cout << "[RLC paralelo] solver=" << origin.backend << " points=" << sweep.points.size()
                              << " max_rel_pct=" << 100. * worst << " peak_Hz=" << sweep.resonanceHz
                              << " Q=" << sweep.qualityFactorQ << '\n';
                }
                auto altered = *stExp;
                for (auto& c : altered.comps) if (c.kind == "C") c.nominal = c.actual = 4.e-6;
                altered.gen.freq /= 2.;
                auto detuned = curriculum::evaluateCurriculumExperiment(id, altered, solveBench(altered));
                check(!detuned.passed && detuned.checks.size() == 3 && !detuned.checks[1].passed &&
                      !detuned.checks[2].passed, "RLC paralelo: misma amplitud aparente no sustituye f0 ni Q");
                auto bad = out; bad.ch2Connected = false;
                check(curriculum::evaluateCurriculumExperiment(id, *stExp, bad).passedCount == 0,
                      "RLC paralelo: canal desconectado no se evalúa");
            }
            if (id == "electiva_vlsi_cmos_nand" || id == "electiva_vlsi_cmos_nor") {
                const bool nand = id == "electiva_vlsi_cmos_nand";
                check(ev.checks.size() == 4 && ev.passedCount == 4, id + ": cuatro lecturas del GDM");
                for (int row = 0; row < 4; ++row) {
                    auto trial = *stExp;
                    for (auto& w : trial.wires) {
                        if (w.id == "W3") w.a = row & 2 ? "H:1:3" : "H:1:20";
                        if (w.id == "W4") w.a = row & 1 ? "H:2:3" : "H:2:20";
                        std::swap(w.a, w.b);
                    }
                    const auto before = benchStateToJson(trial);
                    const auto reading = solveBench(trial);
                    const auto table = curriculum::evaluateCurriculumExperiment(id, trial, reading);
                    check(uniqueHoles(trial) && before == benchStateToJson(trial) && table.passed,
                          id + ": entradas libres e inmutables, cables invertidos, fila " + std::to_string(row));
                    const bool high = nand ? row != 3 : row == 0;
                    checkNear(reading.dmmMain.value, high ? 5. : 0., .2, id + ": DMM fila " + std::to_string(row));
                    if (ev.checks.size() == 4)
                        checkNear(ev.checks[row].measured, reading.dmmMain.value, .005,
                                  id + ": lectura ensayada concuerda con montaje manual");
                }
                auto bad = *stExp;
                bad.comps.front().lifted = "a";
                check(!curriculum::evaluateCurriculumExperiment(id, bad, solveBench(bad)).passed,
                      id + ": no se aprueba con una patilla al aire");
                bad = *stExp;
                std::erase_if(bad.wires, [](const auto& w) { return w.id == "W3"; });
                check(!curriculum::evaluateCurriculumExperiment(id, bad, solveBench(bad)).passed,
                      id + ": la entrada flotante no se corrige para otorgar puntaje");
                auto invalid = out;
                invalid.dmmMain.overload = true;
                check(curriculum::evaluateCurriculumExperiment(id, *stExp, invalid).passedCount == 0,
                      id + ": un multímetro en sobrecarga no equivale a nivel bajo");
            }
            if (id == "analog_power_buck_dc") {
                const auto& acq = out.ch1Acq;
                check(out.ok && out.tr.ok && out.ch1Connected && !acq.aliased && !acq.clipped &&
                      stExp->scope.sdiv == 500e-6 && acq.sampleRateHz > 10. * stExp->gen.freq &&
                      acq.samples.size() >= 1000 &&
                      ev.checks.size() == 1 && ev.checks.front().metricId == "ch1_mean" &&
                      ev.checks.front().measured == acq.stats.mean,
                      "Buck: valid CH1 mean and resolved 20 kHz PWM");
                // The full-screen mean includes startup. In steady state the
                // inductor drop averages to zero and the capacitor draws no DC.
                const auto begin = acq.samples.size()/2;
                double sum = 0.;
                for (std::size_t i = begin; i < acq.samples.size(); ++i) sum += acq.samples[i];
                const double target = 10. * 0.5 * 1000. / (1000. + 50.);
                const double settled = acq.samples.size() > begin
                    ? sum / static_cast<double>(acq.samples.size() - begin) : std::nan("");
                checkNear(settled, target, .08, "Buck: settled LC mean agrees with D Vin RL/(RL+Rs)");
                auto under = *stExp;
                under.scope.sdiv = 5e-3;
                const auto aliased = solveBench(under);
                const auto bad = lab::curriculum::evaluateCurriculumExperiment(id,under,aliased);
                check(aliased.ok && aliased.ch1Connected && aliased.ch1Acq.aliased &&
                      !bad.passed && bad.checks.size()==1 && std::isnan(bad.checks.front().measured),
                      "Buck: 5 ms/div aliases PWM; apparent DC mean must not earn credit");
                std::cout << "[Buck] fs_Hz=" << acq.sampleRateHz << " mean_V=" << acq.stats.mean
                          << " settled_V=" << settled << " ideal_V=" << target
                          << " alias_5ms=" << aliased.ch1Acq.aliased << " pass_5ms=" << bad.passed << '\n';
            }
            // Verificar exportación KiCad 10 + SVG + SPICE sin errores
            std::string kicad = lab::schematics::exportBenchKiCadSchematic(*stExp, id);
            std::string svg = lab::schematics::exportBenchSchematicSvg(*stExp, &out, id);
            std::string spice = exportBenchSpiceNetlist(*stExp);
            check(kicad.find("(kicad_sch") != std::string::npos, "KiCad export ok: " + id);
            check(svg.find("<svg") != std::string::npos, "SVG export ok: " + id);
            check(spice.find(".end") != std::string::npos, "SPICE export ok: " + id);
        }
        // Verificar solveBenchAC() directamente en el banco ca_rlc_resonance_bode
        auto rlcBench = lab::curriculum::makeCurriculumBench("ca_rlc_resonance_bode");
        check(rlcBench.has_value(), "RLC bench available");
        if (rlcBench) {
            BenchAcProvenance from;
            auto ac = solveBenchAC(*rlcBench, 100.0, 20000.0, 40, "", false, &from);
            check(from.backend == "mna_ac" && from.fallbackReason.empty() &&
                  from.sourceId == "GEN_V" && from.outputEndpoint == rlcBench->scope.tip2 &&
                  !from.referenceNode.empty(), "Bode auto: CH2, source and actual MNA backend");
            check(ac.ok, "solveBenchAC(ca_rlc_resonance_bode) ok");
            checkNear(ac.resonanceHz, 1591.55, 40.0, "solveBenchAC RLC f0 ~ 1591.55 Hz");
        }
    }

    // =========================================================================
    // With AC 1 A, gain is a signed output transimpedance; Zin is a
    // differential port property and must NOT flip when the source reverses.
    for (bool floating : {false, true}) {
        for (bool reverse : {false, true}) {
            Element testI; testI.id = "I1"; testI.kind = Element::Kind::ISource;
            testI.a = floating ? "GND" : "0"; testI.b = "sense";
            Element r; r.id = "R1"; r.kind = Element::Kind::Resistor;
            r.a = "sense"; r.b = "0"; r.R = floating ? 780. : 1000.;
            Element c; c.id = "C1"; c.kind = Element::Kind::Capacitor;
            c.a = testI.a; c.b = testI.b; c.C = 1. / (2. * std::acos(-1.) * 1.e6);
            if (reverse) std::swap(testI.a, testI.b);
            std::vector<Element> circuit{testI, r, c};
            if (floating) {
                auto ret = r; ret.id = "R2"; ret.a = "GND"; ret.R = 220.;
                circuit.push_back(ret);
            }
            for (bool spice : {false, true}) {
                if (spice && !ngInfo.available) continue;
                const auto sweep = [&](const auto& els, const std::string& src, const std::string& node) {
                    return spice ? solveACNgspice(els, src, node, 100., 10000., 10)
                                 : solveAC(els, src, node, 100., 10000., 10);
                };
                const auto ac = sweep(circuit, "I1", "sense");
                const std::string desc = std::string(spice ? "ngspice " : "MNA ") +
                    (floating ? "differential" : "grounded") + (reverse ? " reverse" : " forward");
                const double scale = (reverse ? -1. : 1.) * r.R / 1000.;
                check(ac.ok && ac.points.size() == 21 &&
                      std::all_of(ac.points.begin(), ac.points.end(), [&](const AcSweepPoint& p) {
                          const auto zin = 1000. / std::complex<double>(1., p.freqHz / 1000.);
                          return std::abs(p.inputImpedance / zin - 1.) < 1.e-6 &&
                                 std::abs(p.gain / zin - scale) < 1.e-6;
                      }), "I1 AC complex gain and Zin over two decades: " + desc);
                if (!floating && !reverse) {
                    const auto ground = sweep(circuit, "I1", "0");
                    check(ground.ok && !ground.points.empty() && std::abs(ground.points[0].gain) < 1.e-12 &&
                          std::abs(ground.points[0].inputImpedance) > 900.,
                          "Zero output is not a missing input port: " + desc);
                    check(!sweep(circuit, "R1", "sense").ok, "No AC drive from a resistor: " + desc);
                    auto duplicate = circuit;
                    duplicate.push_back(testI);
                    check(!sweep(duplicate, "I1", "sense").ok, "No ambiguous AC drive: " + desc);
                }
            }
        }
    }

    // Source stage inversion is the derivative of its *loaded* DC operating
    // point. Include the GPE channel resistance in the load line and compare
    // against an independent bisection, not a second call to the engine.
    struct MosCase {
        std::string type;
        double gate, explicitVth, nominalVth, vth, kp, lambda;
        std::string card;
    };
    for (const auto& m : std::vector<MosCase>{
            {"2N7000", 2.50, 2., 1.9, 2., .12, .02, "2 kp=0.12 lambda=0.02"}, // saturation, override
            {"2N7000", 3.25, 0., 2., 2., .12, .02, "2 kp=0.12 lambda=0.02"},  // triode, nominal
            {"", 2.60, 0., 0., 2.1, .12, .02, "2.1 kp=0.12 lambda=0.02"},     // default 2N7000
            {"IRF540", 3.06, 0., 0., 3., 8., .01, "3 kp=8 lambda=0.01"},
            {"IRF540N", 3.22, 0., 0., 3., 8., .01, "3 kp=8 lambda=0.01"}}) {
        constexpr double r = 220. + .05;
        const auto drain = [&](double vg) {
            const double ov = std::max(0., vg - m.vth);
            double lo = 0., hi = 12.;
            for (int i = 0; i < 64; ++i) {
                const double vd = .5 * (lo + hi);
                const double t = std::min(ov, vd);
                const double id = m.kp * (ov*t - .5*t*t) * (1. + m.lambda*vd);
                if (id > (12. - vd) / r) hi = vd;
                else lo = vd;
            }
            return .5 * (lo + hi);
        };
        const double d = drain(m.gate), ov = m.gate - m.vth, t = std::min(ov, d);
        const double gm = m.kp * t * (1. + m.lambda * d);
        const double gds = m.kp * (std::max(0., ov-d) * (1. + m.lambda*d)
                                 + m.lambda * (ov*t - .5*t*t));
        const double av = -gm / (gds + 1. / r);
        constexpr double h = 1.e-5;
        const double fd = (drain(m.gate + h) - drain(m.gate - h)) / (2.*h);
        const auto label = (m.type.empty() ? "default" : m.type) + " Vg=" + std::to_string(m.gate);
        check(std::abs(fd/av - 1.) < 1.e-7, "Jacobian vs derivative: " + label);

        LabBenchState st;
        st.presetId = 5;
        st.psu.ch2On = false; st.psu.voltage = 12.;
        st.gen.wave = "sine"; st.gen.vpp = .02; st.gen.offset = m.gate; st.gen.freq = 1000.;
        st.scope.ch1On = st.scope.ch2On = false; st.scope.probe1 = st.scope.probe2 = "off";
        BenchComp fet; fet.id = "M1"; fet.kind = "NMOS"; fet.subtype = m.type;
        fet.a = "H:4:6"; fet.b = "H:4:7"; fet.c = "H:4:8";
        fet.actual = fet.nominal = m.nominalVth; fet.param2 = m.explicitVth;
        BenchComp load; load.id = "RD"; load.kind = "R"; load.a = "H:4:1"; load.b = "H:3:6";
        load.nominal = load.actual = 220.; load.ratedPowerW = 1.;
        st.comps = {fet, load};
        st.wires = {{"W1","PSU_POS","H:0:1"}, {"W2","PSU_NEG","H:0:8"},
                    {"W3","GEN_OUT","H:0:7"}, {"W4","GEN_GND","H:1:8"}};
        const auto deck = exportBenchSpiceNetlist(st);
        check(deck.find(".model m_m1 nmos(level=1 vto=" + m.card + ")") != std::string::npos &&
              deck.find(".options tnom=26.85\n.temp 26.85\n") != std::string::npos,
              "MOS export keeps subtype parameters at their nominal 300 K: " + label);
        for (bool spice : {false, true}) {
            if (spice && !ngInfo.available) continue;
            st.solverBackend = spice ? "ngspice" : "mna";
            const auto operatingPoint = [&] (double vg) {
                auto copy = st;
                copy.gen.offset = vg;
                const auto op = solveBench(copy);
                if (!op.dc.ok || !op.dc.converged || op.solverCheck.fallbackUsed ||
                    op.solverCheck.requested != st.solverBackend || !op.dc.nodeV.contains("S6L"))
                    return std::nan("");
                return op.dc.V("S6L");
            };
            const auto id = st.solverBackend + " " + label;
            const double vd = operatingPoint(m.gate);
            checkNear(vd, d, 1.e-3, "Loaded common-source operating point: " + id);
            constexpr double delta = 1.e-4;
            const double dcSlope = (operatingPoint(m.gate+delta)-operatingPoint(m.gate-delta))/(2.*delta);
            check(std::abs(dcSlope / av - 1.) < .005, "Bench DC derivative: " + id);
            BenchAcProvenance origin;
            const auto ac = solveBenchAC(st, 100., 10000., 10, fet.a, spice, &origin);
            double err = 0.;
            for (const auto& point : ac.points) {
                const double e = std::abs(point.gain/av-1.);
                err = !std::isfinite(e) ? 1. : std::max(err,e);
            }
            check(ac.ok && ac.points.size() == 21 && origin.backend == (spice ? "ngspice" : "mna_ac") &&
                  origin.fallbackReason.empty() && err < .005,
                  "Loaded common-source AC matches derivative without fallback: " + id);
            std::cout << "[MOS OP/AC] " << id << " Vd=" << vd << " DC_slope=" << dcSlope
                      << " expected_gain=" << av << " max_rel_pct=" << 100.*err << '\n';
        }
    }

    {
        using lab::numerics::VtcSample;
        using lab::numerics::measuredVtcMargins;
        const std::vector<VtcSample> uneven{{0.,5.}, {.5,4.95}, {1.5,4.35}, {2.5,1.85}, {3.5,.55}, {5.,.25}};
        const auto u = measuredVtcMargins(uneven);
        check(u.has_value(), "VTC nonuniform input grid has two unity-slope crossings");
        if (u) {
            const double vil = 23./19., vih = 147./44.;
            const double voh = 4.95 - .6*(vil-.5), vol = 1.85 - 1.3*(vih-2.5);
            checkNear(u->vLowInV, vil, 1.e-12, "VTC first crossing uses actual input midpoints");
            checkNear(u->vHighInV, vih, 1.e-12, "VTC second crossing uses actual input midpoints");
            checkNear(u->vHighOutV, voh, 1.e-12, "VTC VOH evaluated at VIL, not high rail");
            checkNear(u->vLowOutV, vol, 1.e-12, "VTC VOL evaluated at VIH, not low rail");
            checkNear(u->lowMarginV, vil-vol, 1.e-12, "VTC NML = VIL - VOL");
            checkNear(u->highMarginV, voh-vih, 1.e-12, "VTC NMH = VOH - VIH");
        }
        const auto exact = measuredVtcMargins(std::vector<VtcSample>{{0,4.8},{1,4.7},{2,3.7},{3,1.7},{4,.7},{5,.6}});
        check(exact && std::abs(exact->vLowInV-1.5)<1.e-12 && std::abs(exact->vHighInV-3.5)<1.e-12 &&
              std::abs(exact->lowMarginV-.3)<1.e-12 && std::abs(exact->highMarginV-.7)<1.e-12,
              "VTC isolated exact slope -1 at both crossings");
        const auto plateau = measuredVtcMargins(std::vector<VtcSample>{{0,4.8},{1,4.7},{2,3.7},{3,2.7},{4,.7},{5,.6}});
        check(!plateau, "VTC unity-slope plateau does not define a unique threshold");
        auto invalid = uneven;
        invalid[2].vinV = invalid[1].vinV;
        check(!measuredVtcMargins(invalid), "VTC duplicate input is invalid");
        invalid = uneven;
        invalid[2].outV = std::nan("");
        check(!measuredVtcMargins(invalid), "VTC disconnected sample is not ground");
        invalid = uneven;
        invalid[3].outV = invalid[2].outV + .05;
        check(!measuredVtcMargins(invalid), "VTC increasing glitch is invalid");
        invalid = uneven;
        for (auto& p : invalid) p.outV = 4.9999;
        check(!measuredVtcMargins(invalid), "VTC constant high reading cannot pass");
        check(!measuredVtcMargins(std::vector<VtcSample>{{0,5.},{1,4.9},{2,2.9},{3,2.8},{4,.8},{5,.7}}),
              "VTC four crossings cannot be reduced to an arbitrary first pair");
    }

    // 11. Pruebas negativas (frecuencia inválida, nodo inexistente, sobrecorriente/daño térmico)
    // =========================================================================
    {
        Element vs; vs.id = "V1"; vs.kind = Element::Kind::VSource; vs.a = "in"; vs.b = "0";
        Element r; r.id = "R1"; r.kind = Element::Kind::Resistor; r.a = "in"; r.b = "0"; r.R = 1000.0;
        std::vector<Element> els = {vs, r};

        auto negFreq0 = solveAC(els, "V1", "in", 0.0, 1000.0, 10);
        check(!negFreq0.ok && !negFreq0.error.empty(), "Neg: fStartHz=0 rechazado");

        auto negFreqInv = solveAC(els, "V1", "in", 5000.0, 100.0, 10);
        check(!negFreqInv.ok && !negFreqInv.error.empty(), "Neg: fStopHz <= fStartHz rechazado");

        auto negNode = solveAC(els, "V1", "nodo_inexistente", 10.0, 1000.0, 10);
        check(!negNode.ok && !negNode.error.empty(), "Neg: nodo de salida inexistente rechazado");

        auto negSrc = solveAC(els, "V_NO_EXISTE", "in", 10.0, 1000.0, 10);
        check(!negSrc.ok && !negSrc.error.empty(), "Neg: fuente de entrada inexistente rechazada");

        // Daño térmico real en resistor de 0.25 W con 12 V sobre 10 Ohm (14.4 W)
        LabBenchState hot;
        hot.presetId = 5; hot.psu.on = true; hot.psu.ch1On = true; hot.psu.voltage = 12.0; hot.psu.ilimit = 3.0;
        BenchComp rHot; rHot.id = "R_HOT"; rHot.kind = "R"; rHot.a = "H:4:1"; rHot.b = "H:4:8";
        rHot.nominal = 10.0; rHot.actual = 10.0; rHot.ratedPowerW = 0.25;
        hot.comps.push_back(rHot);
        hot.wires.push_back({"W1", "PSU_POS", "H:0:1", 0});
        hot.wires.push_back({"W2", "PSU_NEG", "H:0:8", 1});
        auto outBurn = advanceBench(hot);
        check(outBurn.ok, "Thermal overload advanceBench ok");
        check(hot.comps[0].failure == "burned", "Thermal overload latches failure=burned");
    }

    // =========================================================================
    // 12. Cotejo MNA vs ngspice-47 para semiconductores de potencia (Schottky, IGBT, TRIAC Q1/Q3)
    // =========================================================================
    if (ngInfo.available) {
        // 12a. SchottkyDiode DC forward drop vs ngspice-47
        {
            Element v; v.id = "V1"; v.kind = Element::Kind::VSource; v.a = "in"; v.b = "0";
            v.source.type = SourceDesc::Type::Dc; v.source.value = 5.0;
            Element r; r.id = "R1"; r.kind = Element::Kind::Resistor; r.a = "in"; r.b = "out"; r.R = 100.0;
            Element d; d.id = "D1"; d.kind = Element::Kind::SchottkyDiode; d.a = "out"; d.b = "0";
            std::vector<Element> els = {v, r, d};
            auto mna = solveDC(els);
            std::string ngErr;
            auto ng = solveDCNgspice(els, &ngErr);
            check(mna.ok && ng.ok, "Schottky DC MNA & ngspice ok (" + ngErr + ")");
            if (mna.ok && ng.ok) {
                const double vm = mna.nodeV.at("out");
                const double vn = ng.nodeV.at("out");
                checkNear(vm, vn, 0.01, "Schottky Vf MNA vs ngspice-47 (<10 mV)");
                check(vm > 0.12 && vm < 0.35, "Schottky Vf en rango fisico 0.12-0.35 V");
            }
        }
        // 12b. IGBT conduction & blocking DC vs ngspice-47
        {
            auto runIgbt = [&](double vGate) {
                Element vc; vc.id = "VC"; vc.kind = Element::Kind::VSource; vc.a = "vcc"; vc.b = "0";
                vc.source.type = SourceDesc::Type::Dc; vc.source.value = 12.0;
                Element vg; vg.id = "VG"; vg.kind = Element::Kind::VSource; vg.a = "gate"; vg.b = "0";
                vg.source.type = SourceDesc::Type::Dc; vg.source.value = vGate;
                Element rl; rl.id = "RL"; rl.kind = Element::Kind::Resistor; rl.a = "vcc"; rl.b = "col"; rl.R = 5.0;
                Element q; q.id = "Q1"; q.kind = Element::Kind::Igbt; q.a = "col"; q.b = "gate"; q.c = "0";
                q.vth = 4.0; q.kp = 0.5; q.vDrop = 1.2;
                std::vector<Element> els = {vc, vg, rl, q};
                auto mna = solveDC(els);
                std::string ngErr;
                auto ng = solveDCNgspice(els, &ngErr);
                return std::tuple{mna, ng, ngErr};
            };
            auto [mOn, nOn, eOn] = runIgbt(12.0);
            check(mOn.ok && nOn.ok, "IGBT ON MNA & ngspice ok (" + eOn + ")");
            if (mOn.ok && nOn.ok) {
                checkNear(mOn.nodeV.at("col"), nOn.nodeV.at("col"), 0.05, "IGBT ON Vce_sat MNA vs ngspice-47");
                check(mOn.nodeV.at("col") > 0.6 && mOn.nodeV.at("col") < 1.8, "IGBT ON Vce_sat fisico");
            }
            auto [mOff, nOff, eOff] = runIgbt(0.0);
            check(mOff.ok && nOff.ok, "IGBT OFF MNA & ngspice ok (" + eOff + ")");
            if (mOff.ok && nOff.ok) {
                checkNear(mOff.nodeV.at("col"), nOff.nodeV.at("col"), 0.05, "IGBT OFF blocking MNA vs ngspice-47");
                check(mOff.nodeV.at("col") > 11.9, "IGBT OFF bloquea 12 V");
            }
            // Active-region IGBT (Vce = 10 V > 2.25 V, lambda = 0.02): verifies no softplus clipping & Early parity
            {
                Element vc; vc.id = "VC"; vc.kind = Element::Kind::VSource; vc.a = "col"; vc.b = "0";
                vc.source.type = SourceDesc::Type::Dc; vc.source.value = 10.0;
                Element vg; vg.id = "VG"; vg.kind = Element::Kind::VSource; vg.a = "gate"; vg.b = "0";
                vg.source.type = SourceDesc::Type::Dc; vg.source.value = 6.0;
                Element rs; rs.id = "RS"; rs.kind = Element::Kind::Resistor; rs.a = "col"; rs.b = "colq"; rs.R = 0.1;
                Element q; q.id = "Q1"; q.kind = Element::Kind::Igbt; q.a = "colq"; q.b = "gate"; q.c = "0";
                q.vth = 4.0; q.kp = 1.0; q.vDrop = 1.2; q.lambda = 0.02;
                std::vector<Element> els = {vc, vg, rs, q};
                auto mAct = solveDC(els);
                std::string ngErr;
                auto nAct = solveDCNgspice(els, &ngErr);
                check(mAct.ok && nAct.ok, "IGBT active region (Vce~10V, lambda=0.02) MNA & ngspice ok (" + ngErr + ")");
                if (mAct.ok && nAct.ok) {
                    const double im = (mAct.nodeV.at("col") - mAct.nodeV.at("colq")) / 0.1;
                    const double in = (nAct.nodeV.at("col") - nAct.nodeV.at("colq")) / 0.1;
                    checkNear(im, in, 0.005, "IGBT active-region Ic MNA vs ngspice-47 (<5 mA)");
                    check(im > 2.2 && im < 2.5, "IGBT active-region Ic incluye efecto Early (expected ~2.39 A)");
                }
            }
            // Inductive switching transient: IGBT PWM turn-off clamped by freewheeling Schottky diode
            {
                Element vc; vc.id = "VC"; vc.kind = Element::Kind::VSource; vc.a = "vcc"; vc.b = "0";
                vc.source.type = SourceDesc::Type::Dc; vc.source.value = 12.0;
                Element rl; rl.id = "RL"; rl.kind = Element::Kind::Resistor; rl.a = "vcc"; rl.b = "mid"; rl.R = 10.0;
                Element l1; l1.id = "L1"; l1.kind = Element::Kind::Inductor; l1.a = "mid"; l1.b = "col"; l1.L = 2e-3;
                Element dsch; dsch.id = "DFW"; dsch.kind = Element::Kind::SchottkyDiode; dsch.a = "col"; dsch.b = "vcc";
                Element vg; vg.id = "VG"; vg.kind = Element::Kind::VSource; vg.a = "gate"; vg.b = "0";
                vg.source.type = SourceDesc::Type::Step; vg.source.v0 = 12.0; vg.source.v1 = 0.0; vg.source.t0 = 0.001;
                Element q; q.id = "Q1"; q.kind = Element::Kind::Igbt; q.a = "col"; q.b = "gate"; q.c = "0";
                q.vth = 4.0; q.kp = 1.0; q.vDrop = 1.2;
                std::vector<Element> els = {vc, rl, l1, dsch, vg, q};
                auto mTr = solveTransient(els, 0.002, 200, {"col"});
                std::string ngErr;
                auto nTr = solveTransientNgspice(els, 0.002, 200, {"col"}, &ngErr);
                check(mTr.ok && nTr.ok && mTr.traces.count("col") && nTr.traces.count("col"),
                      "IGBT + freewheeling Schottky inductive turn-off MNA & ngspice ok (" + ngErr + ")");
                if (mTr.ok && nTr.ok && mTr.traces.count("col") && nTr.traces.count("col")) {
                    // During ON (t=0.8ms -> idx 80): Vcol saturated (<2 V); right after turn-off (idx 105): clamped at Vcc + Vf_schottky (~12.2-12.5 V)
                    const double vOnM = mTr.traces.at("col")[80], vOnN = nTr.traces.at("col")[80];
                    const double vClM = mTr.traces.at("col")[105], vClN = nTr.traces.at("col")[105];
                    check(vOnM < 2.0 && vOnN < 2.0, "IGBT inductivo ON saturado (<2 V)");
                    check(vClM > 12.1 && vClM < 13.0 && vClN > 12.1 && vClN < 13.0,
                          "Schottky de rueda libre limita pico inductivo a Vcc+Vf en MNA y ngspice-47");
                }
            }
        }
        // 12c. TRIAC Quadrant I (+12 V, +5 V gate pulse) & Quadrant III (-12 V, -5 V gate pulse) transient vs ngspice-47
        {
            auto runTriacQuad = [&](double vMain, double vGatePulse, const std::string& label) {
                Element vm; vm.id = "VM"; vm.kind = Element::Kind::VSource; vm.a = "src"; vm.b = "0";
                vm.source.type = SourceDesc::Type::Dc; vm.source.value = vMain;
                Element rl; rl.id = "RL"; rl.kind = Element::Kind::Resistor; rl.a = "src"; rl.b = "mt2"; rl.R = 100.0;
                Element vg1; vg1.id = "VG1"; vg1.kind = Element::Kind::VSource; vg1.a = "gmid"; vg1.b = "0";
                vg1.source.type = SourceDesc::Type::Step;
                vg1.source.v0 = 0.0; vg1.source.v1 = vGatePulse; vg1.source.t0 = 0.0005;
                Element vg2; vg2.id = "VG2"; vg2.kind = Element::Kind::VSource; vg2.a = "gsrc"; vg2.b = "gmid";
                vg2.source.type = SourceDesc::Type::Step;
                vg2.source.v0 = 0.0; vg2.source.v1 = -vGatePulse; vg2.source.t0 = 0.0010;
                Element rg; rg.id = "RG"; rg.kind = Element::Kind::Resistor; rg.a = "gsrc"; rg.b = "gate"; rg.R = 100.0;
                Element tr; tr.id = "TR1"; tr.kind = Element::Kind::Triac; tr.a = "mt2"; tr.b = "0"; tr.c = "gate";
                tr.iGateTrig = 0.005; tr.iHold = 0.01;
                std::vector<Element> els = {vm, rl, vg1, vg2, rg, tr};
                auto mna = solveTransient(els, 0.003, 300, {"mt2"});
                std::string ngErr;
                auto ng = solveTransientNgspice(els, 0.003, 300, {"mt2"}, &ngErr);
                check(mna.ok && ng.ok && mna.traces.count("mt2") && ng.traces.count("mt2"),
                      "TRIAC " + label + " transient MNA & ngspice ok (" + ngErr + ")");
                if (mna.ok && ng.ok && mna.traces.count("mt2") && ng.traces.count("mt2")) {
                    // Before trigger (t=0.2ms -> idx 20): strict blocking (|V_mt2| > 11.9 V, zero OFF leakage!)
                    const double vPreM = std::fabs(mna.traces.at("mt2")[20]);
                    const double vPreN = std::fabs(ng.traces.at("mt2")[20]);
                    check(vPreM > 11.9 && vPreN > 11.9, "TRIAC " + label + " bloquea sin fuga antes del disparo");
                    // After gate pulse ends (t=2.5ms -> idx 250): latched ON (|V_mt2| < 2.2 V)
                    const double vPostM = std::fabs(mna.traces.at("mt2")[250]);
                    const double vPostN = std::fabs(ng.traces.at("mt2")[250]);
                    check(vPostM < 2.2 && vPostN < 2.2, "TRIAC " + label + " queda enclavado ON tras fin de pulso en MNA y ngspice-47");
                }
            };
            runTriacQuad(12.0, 5.0, "Q1(+/+)");
            runTriacQuad(-12.0, -5.0, "Q3(-/-)");

            // 12d. 60 Hz AC TRIAC phase-angle dimming (90 deg firing -> latches -> zero-crossing commutation!)
            {
                Element vm; vm.id = "VAC"; vm.kind = Element::Kind::VSource; vm.a = "src"; vm.b = "0";
                vm.source.type = SourceDesc::Type::Sine; vm.source.vpp = 40.0; vm.source.freq = 60.0; vm.source.offset = 0.0;
                Element rl; rl.id = "RL"; rl.kind = Element::Kind::Resistor; rl.a = "src"; rl.b = "mt2"; rl.R = 100.0;
                // Gate pulse at t=4.167 ms (90 deg), width 0.5 ms
                Element vg1; vg1.id = "VG1"; vg1.kind = Element::Kind::VSource; vg1.a = "g1"; vg1.b = "0";
                vg1.source.type = SourceDesc::Type::Step; vg1.source.v0 = 0.0; vg1.source.v1 = 5.0; vg1.source.t0 = 0.004167;
                Element vg2; vg2.id = "VG2"; vg2.kind = Element::Kind::VSource; vg2.a = "gsrc"; vg2.b = "g1";
                vg2.source.type = SourceDesc::Type::Step; vg2.source.v0 = 0.0; vg2.source.v1 = -5.0; vg2.source.t0 = 0.004667;
                Element rg; rg.id = "RG"; rg.kind = Element::Kind::Resistor; rg.a = "gsrc"; rg.b = "gate"; rg.R = 100.0;
                Element tr; tr.id = "TR1"; tr.kind = Element::Kind::Triac; tr.a = "mt2"; tr.b = "0"; tr.c = "gate";
                tr.iGateTrig = 0.005; tr.iHold = 0.01;
                std::vector<Element> els = {vm, rl, vg1, vg2, rg, tr};
                auto mna = solveTransient(els, 0.014, 280, {"src", "mt2"});
                std::string ngErr;
                auto ng = solveTransientNgspice(els, 0.014, 280, {"src", "mt2"}, &ngErr);
                check(mna.ok && ng.ok && mna.traces.count("mt2") && ng.traces.count("mt2"),
                      "TRIAC 60Hz AC dimmer MNA & ngspice ok (" + ngErr + ")");
                if (mna.ok && ng.ok && mna.traces.count("mt2") && ng.traces.count("mt2")) {
                    // idx 40 (t=2.0ms, 43 deg): blocking -> Vmt2 ~ Vsrc > 12 V
                    // idx 120 (t=6.0ms, 130 deg): latched ON -> Vmt2 < 2.2 V while Vsrc > 14 V
                    // idx 220 (t=11.0ms, 238 deg): commutated OFF after 180 deg zero crossing -> Vmt2 ~ Vsrc < -14 V
                    const bool preBlockM = std::fabs(mna.traces.at("mt2")[40] - mna.traces.at("src")[40]) < 0.2;
                    const bool preBlockN = std::fabs(ng.traces.at("mt2")[40] - ng.traces.at("src")[40]) < 0.2;
                    const bool onLatchM = mna.traces.at("mt2")[120] < 2.2 && mna.traces.at("mt2")[120] > 0.5;
                    const bool onLatchN = ng.traces.at("mt2")[120] < 2.2 && ng.traces.at("mt2")[120] > 0.5;
                    const bool commOffM = std::fabs(mna.traces.at("mt2")[220] - mna.traces.at("src")[220]) < 0.2;
                    const bool commOffN = std::fabs(ng.traces.at("mt2")[220] - ng.traces.at("src")[220]) < 0.2;
                    check(preBlockM && preBlockN, "TRIAC 60Hz AC bloquea antes de 90 deg en MNA y ngspice-47");
                    check(onLatchM && onLatchN, "TRIAC 60Hz AC conduce enclavado a 130 deg tras pulso en MNA y ngspice-47");
                    check(commOffM && commOffN, "TRIAC 60Hz AC conmuta OFF tras cruce por cero (238 deg) en MNA y ngspice-47");
                }
            }
        }
    }

    // AC output selection and provenance on the same benches consumed by the 3D UI.
    {
        auto divider = makePresetBench(0);
        divider.genPower = divider.gen.on = true; // on, but no cable from GEN_OUT
        BenchAcProvenance from;
        const auto dmm = solveBenchAC(divider, 10., 1e4, 10, divider.dmm.probeR, false, &from);
        check(dmm.ok && from.sourceId == "PSU_CH1_V" && from.outputEndpoint == divider.dmm.probeR &&
              !dmm.points.empty() && dmm.points.front().magDb > -12.,
              "Bode: unwired generator cannot mask wired PSU at the GDM probe");
        const auto rc = makePresetBench(10);
        const auto ch1 = solveBenchAC(rc, 10., 1e6, 20, rc.scope.tip1, false, &from);
        const auto ch2 = solveBenchAC(rc, 10., 1e6, 20, rc.scope.tip2, false, &from);
        check(ch1.ok && ch2.ok && !ch1.points.empty() && !ch2.points.empty() &&
              ch1.points.back().magDb - ch2.points.back().magDb > 25.,
              "Bode: RC CH1 input and CH2 output differ at 1 MHz");
        auto clamp = rc;
        clamp.scope.ch2CurrentProbe = true;
        clamp.dmm.probeR.clear();
        clamp.dmm.probeB.clear();
        const auto voltageOnly = solveBenchAC(clamp, 10., 1e6, 20, "", false, &from);
        check(voltageOnly.ok && from.outputEndpoint == rc.scope.tip1 && !voltageOnly.points.empty() &&
              !ch1.points.empty() && std::abs(voltageOnly.points.back().magDb - ch1.points.back().magDb) < 1e-7,
              "Bode auto: CH2 current clamp cannot stand for voltage, CH1 used instead");
        clamp.scope.ch1CurrentProbe = true;
        const auto noVoltage = solveBenchAC(clamp, 10., 1e6, 20, "", false, &from);
        check(!noVoltage.ok && noVoltage.error.find("pinza") != std::string::npos &&
              noVoltage.points.empty() && from.backend.empty(),
              "Bode auto: both clamps leave no voltage trace, not a component fallback");
        auto hidden = rc;
        hidden.scope.ch2On = false;
        const auto ch1Only = solveBenchAC(hidden, 10., 1e6, 20, "", false, &from);
        check(ch1Only.ok && from.outputEndpoint == rc.scope.tip1 && !ch1Only.points.empty() &&
              !ch1.points.empty() && std::abs(ch1Only.points.back().magDb - ch1.points.back().magDb) < 1e-7,
              "Bode auto: hidden CH2 remains a load, but only CH1 is selected");
        hidden.scope.ch1On = false;
        const auto bothHidden = solveBenchAC(hidden, 10., 1e6, 20, "", false, &from);
        check(!bothHidden.ok && bothHidden.error.find("apagado") != std::string::npos &&
              bothHidden.points.empty() && from.backend.empty(),
              "Bode auto: no hidden channel can serve as an output");
        hidden.scope.ch1On = true;
        hidden.scope.probe1 = "off";
        const auto unplugged = solveBenchAC(hidden, 10., 1e6, 20, "", false, &from);
        check(!unplugged.ok && unplugged.error.find("desactivada") != std::string::npos &&
              unplugged.points.empty() && from.backend.empty(),
              "Bode auto: disabled probe, despite stored tip and active channel");
        hidden.scope.probe1 = "1x";
        hidden.scope.coupling1 = 2;
        const auto grounded = solveBenchAC(hidden, 10., 1e6, 20, "", false, &from);
        check(!grounded.ok && grounded.error.find("GND") != std::string::npos &&
              grounded.points.empty() && from.backend.empty(),
              "Bode auto: GND must not show the live input");
        const auto gdmOnly = solveBenchAC(divider, 10., 1e4, 10, "", false, &from);
        check(gdmOnly.ok && from.outputEndpoint == divider.dmm.probeR && !dmm.points.empty() &&
              !gdmOnly.points.empty() && std::abs(gdmOnly.points.front().magDb - dmm.points.front().magDb) < 1e-7,
              "Bode auto: red GDM node, not the deactivated CH1 tip");
        const auto absent = solveBenchAC(rc, 10., 1e6, 20, "NONEXISTENT_OUTPUT", false, &from);
        check(!absent.ok && from.backend.empty() && from.fallbackReason.empty(),
              "Bode: failed run cannot keep the previous backend");
        if (ngInfo.available) {
            const auto ng = solveBenchAC(rc, 10., 1e6, 20, rc.scope.tip2, true, &from);
            check(ng.ok && from.backend == "ngspice" && from.fallbackReason.empty(),
                  "Bode: successful ngspice sweep reports ngspice");
        }
#ifdef _WIN32
        // Local to this test process; the loader re-reads its documented override.
        // Run last so all other ngspice tests still use the installed solver.
        const auto* env = std::getenv("LAB_NGSPICE_DLL");
        const std::string saved = env ? env : "";
        const int disabled = _putenv_s("LAB_NGSPICE_DLL", "__ac_bode_missing_solver__/not_found.dll");
        const auto fallback = solveBenchAC(rc, 10., 1e6, 20, rc.scope.tip2, true, &from);
        const int restored = _putenv_s("LAB_NGSPICE_DLL", saved.c_str());
        check(disabled == 0 && restored == 0 && fallback.ok && from.backend == "mna_ac" &&
              from.fallbackReason.find("not_found.dll") != std::string::npos &&
              fallback.points.size() == ch2.points.size() && !fallback.points.empty() &&
              std::abs(fallback.points.back().magDb - ch2.points.back().magDb) < 1e-9,
              "Bode: missing ngspice reports MNA, reason and actual MNA samples");
#endif
    }

    std::cout << "[SUMMARY] ac_bode_power_pv_tests: " << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
