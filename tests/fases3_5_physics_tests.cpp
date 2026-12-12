// fases3_5_physics_tests.cpp — Verificación matemática y contra ngspice-47
// de Fases 3-5: instrumentos avanzados, daño persistente, componentes activos/no lineales
// (Zener, BJT NPN/PNP, NMOS, OpAmp + saturación, NE555, compuertas lógicas, POT 3-pin,
// LDR, FUSE, SW y acoplamiento eléctrico con pines Arduino).
#include "engine.h"
#include "lab_circuit.h"
#include "ngspice_backend.h"
#include "spice_netlist.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

using namespace lab;

namespace {

int g_pass = 0;
int g_fail = 0;

void check(const char* name, bool ok, const std::string& detail = "") {
    if (ok) {
        ++g_pass;
        std::printf("  ok   %s%s%s\n", name, detail.empty() ? "" : " | ", detail.c_str());
    } else {
        ++g_fail;
        std::printf("  FAIL %s%s%s\n", name, detail.empty() ? "" : " | ", detail.c_str());
    }
}

std::string fnum(double v, int d = 4) {
    char b[64];
    std::snprintf(b, sizeof(b), "%.*f", d, v);
    return b;
}

} // namespace

int main() {
    const auto ngi = probeNgspice();
    std::printf("=== Fases 3-5 Physics & Instrument Verification (ngspice=%s) ===\n",
                ngi.available ? ngi.version.c_str() : "unavailable");
    check("ngspice-47 disponible para cotejo activo", ngi.available, ngi.version);

    // 1. Zener 5.1 V regulator: 12 V -> 470 Ohm -> Zener 5.1V || 1 kOhm
    {
        std::vector<Element> els;
        Element vs; vs.id = "V1"; vs.kind = Element::Kind::VSource; vs.a = "vin"; vs.b = "0";
        vs.source.type = SourceDesc::Type::Dc; vs.source.value = 12.0;
        Element rs; rs.id = "Rs"; rs.kind = Element::Kind::Resistor; rs.a = "vin"; rs.b = "vz"; rs.R = 470.0;
        Element dz; dz.id = "DZ1"; dz.kind = Element::Kind::Zener; dz.a = "0"; dz.b = "vz"; dz.Vz = 5.1;
        Element rl; rl.id = "RL"; rl.kind = Element::Kind::Resistor; rl.a = "vz"; rl.b = "0"; rl.R = 1000.0;
        els = {vs, rs, dz, rl};

        Solution mna = solveDC(els);
        check("Zener 5.1V MNA converge", mna.ok && mna.converged, "Vz=" + fnum(mna.V("vz")));
        check("Zener regula cerca de 5.1V (5.05..5.35V)", mna.V("vz") > 5.05 && mna.V("vz") < 5.35, fnum(mna.V("vz")));
        if (ngi.available) {
            std::string err;
            Solution ng = solveDCNgspice(els, &err);
            double diff = std::fabs(mna.V("vz") - ng.V("vz"));
            check("Zener MNA vs ngspice-47 < 0.08 V", ng.ok && diff < 0.08,
                  "mna=" + fnum(mna.V("vz")) + " ng=" + fnum(ng.V("vz")) + " err=" + err);
        }
    }

    // 2. BJT NPN (2N2222, beta=150) common-emitter DC bias
    {
        std::vector<Element> els;
        Element vcc; vcc.id = "VCC"; vcc.kind = Element::Kind::VSource; vcc.a = "vcc"; vcc.b = "0";
        vcc.source.type = SourceDesc::Type::Dc; vcc.source.value = 12.0;
        Element r1; r1.id = "R1"; r1.kind = Element::Kind::Resistor; r1.a = "vcc"; r1.b = "vb"; r1.R = 47000.0;
        Element r2; r2.id = "R2"; r2.kind = Element::Kind::Resistor; r2.a = "vb"; r2.b = "0"; r2.R = 10000.0;
        Element rc; rc.id = "Rc"; rc.kind = Element::Kind::Resistor; rc.a = "vcc"; rc.b = "vc"; rc.R = 1000.0;
        Element re; re.id = "Re"; re.kind = Element::Kind::Resistor; re.a = "ve"; re.b = "0"; re.R = 470.0;
        Element q1; q1.id = "Q1"; q1.kind = Element::Kind::BjtNpn; q1.a = "vc"; q1.b = "vb"; q1.c = "ve";
        q1.Is = 1e-14; q1.betaF = 150.0; q1.betaR = 2.0;
        els = {vcc, r1, r2, rc, re, q1};

        Solution mna = solveDC(els);
        const double vbe = mna.V("vb") - mna.V("ve");
        const double ic = mna.currents["Q1"];
        check("BJT NPN 2N2222 MNA converge", mna.ok && mna.converged, "Vc=" + fnum(mna.V("vc")) + " Vbe=" + fnum(vbe));
        check("BJT NPN Vbe ~ 0.60..0.75 V", vbe > 0.60 && vbe < 0.75, fnum(vbe));
        check("BJT NPN Ic activa ~ 2..4 mA", ic > 0.002 && ic < 0.004, "Ic=" + fnum(ic * 1e3) + "mA");
        if (ngi.available) {
            std::string err;
            Solution ng = solveDCNgspice(els, &err);
            double diffVc = std::fabs(mna.V("vc") - ng.V("vc"));
            double diffVe = std::fabs(mna.V("ve") - ng.V("ve"));
            check("BJT NPN MNA vs ngspice-47 < 0.03 V", ng.ok && diffVc < 0.03 && diffVe < 0.03,
                  "Vc mna=" + fnum(mna.V("vc")) + " ng=" + fnum(ng.V("vc")));
        }
    }

    // 3. BJT PNP (2N3906, beta=150) DC bias
    {
        std::vector<Element> els;
        Element vcc; vcc.id = "VCC"; vcc.kind = Element::Kind::VSource; vcc.a = "vcc"; vcc.b = "0";
        vcc.source.type = SourceDesc::Type::Dc; vcc.source.value = 12.0;
        Element r1; r1.id = "R1"; r1.kind = Element::Kind::Resistor; r1.a = "vcc"; r1.b = "vb"; r1.R = 10000.0;
        Element r2; r2.id = "R2"; r2.kind = Element::Kind::Resistor; r2.a = "vb"; r2.b = "0"; r2.R = 47000.0;
        Element re; re.id = "Re"; re.kind = Element::Kind::Resistor; re.a = "vcc"; re.b = "ve"; re.R = 470.0;
        Element rc; rc.id = "Rc"; rc.kind = Element::Kind::Resistor; rc.a = "vc"; rc.b = "0"; rc.R = 1000.0;
        Element q2; q2.id = "Q2"; q2.kind = Element::Kind::BjtPnp; q2.a = "vc"; q2.b = "vb"; q2.c = "ve";
        q2.Is = 1e-14; q2.betaF = 150.0; q2.betaR = 2.0;
        els = {vcc, r1, r2, re, rc, q2};

        Solution mna = solveDC(els);
        const double veb = mna.V("ve") - mna.V("vb");
        check("BJT PNP 2N3906 MNA converge y Veb ~ 0.60..0.75 V",
              mna.ok && mna.converged && veb > 0.60 && veb < 0.75, "Veb=" + fnum(veb));
        if (ngi.available) {
            std::string err;
            Solution ng = solveDCNgspice(els, &err);
            double diffVc = std::fabs(mna.V("vc") - ng.V("vc"));
            check("BJT PNP MNA vs ngspice-47 < 0.03 V", ng.ok && diffVc < 0.03,
                  "Vc mna=" + fnum(mna.V("vc")) + " ng=" + fnum(ng.V("vc")));
        }
    }

    // 4. NMOS (2N7000, Vth=2.0 V, Kp=0.2, lambda=0.02) in saturation
    {
        std::vector<Element> els;
        Element vdd; vdd.id = "VDD"; vdd.kind = Element::Kind::VSource; vdd.a = "vdd"; vdd.b = "0";
        vdd.source.type = SourceDesc::Type::Dc; vdd.source.value = 10.0;
        Element vgs; vgs.id = "VGS"; vgs.kind = Element::Kind::VSource; vgs.a = "vg"; vgs.b = "0";
        vgs.source.type = SourceDesc::Type::Dc; vgs.source.value = 3.5;
        Element rd; rd.id = "Rd"; rd.kind = Element::Kind::Resistor; rd.a = "vdd"; rd.b = "vd"; rd.R = 20.0;
        Element m1; m1.id = "M1"; m1.kind = Element::Kind::Nmos; m1.a = "vd"; m1.b = "vg"; m1.c = "0";
        m1.vth = 2.0; m1.kp = 0.2; m1.lambda = 0.02;
        els = {vdd, vgs, rd, m1};

        Solution mna = solveDC(els);
        const double idMna = mna.currents["M1"];
        const double vd = mna.V("vd");
        const double idAnalytic = 0.5 * 0.2 * (3.5 - 2.0) * (3.5 - 2.0) * (1.0 + 0.02 * vd);
        check("NMOS 2N7000 saturacion vs formula analitica",
              mna.ok && mna.converged && std::fabs(idMna - idAnalytic) < 1e-4,
              "Id=" + fnum(idMna) + "A Vd=" + fnum(vd) + "V");
        if (ngi.available) {
            std::string err;
            Solution ng = solveDCNgspice(els, &err);
            double diffVd = std::fabs(mna.V("vd") - ng.V("vd"));
            check("NMOS 2N7000 MNA vs ngspice-47 < 0.02 V", ng.ok && diffVd < 0.02,
                  "Vd mna=" + fnum(mna.V("vd")) + " ng=" + fnum(ng.V("vd")));
        }
    }

    // 5. OpAmp LM741: Inverting gain -2 AND Rail Saturation
    {
        auto buildInvAmp = [](double vinVal) {
            std::vector<Element> els;
            Element vin; vin.id = "VIN"; vin.kind = Element::Kind::VSource; vin.a = "vin"; vin.b = "0";
            vin.source.type = SourceDesc::Type::Dc; vin.source.value = vinVal;
            Element vcc; vcc.id = "VCC"; vcc.kind = Element::Kind::VSource; vcc.a = "vcc"; vcc.b = "0";
            vcc.source.type = SourceDesc::Type::Dc; vcc.source.value = 12.0;
            Element vee; vee.id = "VEE"; vee.kind = Element::Kind::VSource; vee.a = "vee"; vee.b = "0";
            vee.source.type = SourceDesc::Type::Dc; vee.source.value = -12.0;
            Element rin; rin.id = "Rin"; rin.kind = Element::Kind::Resistor; rin.a = "vin"; rin.b = "vn"; rin.R = 10000.0;
            Element rf; rf.id = "Rf"; rf.kind = Element::Kind::Resistor; rf.a = "vn"; rf.b = "vout"; rf.R = 20000.0;
            Element rl; rl.id = "RL"; rl.kind = Element::Kind::Resistor; rl.a = "vout"; rl.b = "0"; rl.R = 10000.0;
            Element oa; oa.id = "U1"; oa.kind = Element::Kind::OpAmp;
            oa.a = "0"; oa.b = "vn"; oa.c = "vout"; oa.d = "vcc"; oa.e = "vee";
            oa.gain = 1e5; oa.vDrop = 1.5;
            els = {vin, vcc, vee, rin, rf, rl, oa};
            return els;
        };
        auto linEls = buildInvAmp(2.0);
        Solution mnaLin = solveDC(linEls);
        check("OpAmp inversor G=-2 (Vin=2V -> Vout=-4.000V)",
              mnaLin.ok && std::fabs(mnaLin.V("vout") - (-4.0)) < 0.01, "Vout=" + fnum(mnaLin.V("vout")));
        if (ngi.available) {
            std::string err;
            Solution ngLin = solveDCNgspice(linEls, &err);
            check("OpAmp inversor MNA vs ngspice-47 < 0.01 V",
                  ngLin.ok && std::fabs(mnaLin.V("vout") - ngLin.V("vout")) < 0.01,
                  "mna=" + fnum(mnaLin.V("vout")) + " ng=" + fnum(ngLin.V("vout")));
        }
        auto satEls = buildInvAmp(8.0); // ideal -16V, debe saturar en -(12 - 1.5) = -10.5 V
        Solution mnaSat = solveDC(satEls);
        check("OpAmp saturacion de riel (-10.5V +/- 0.15V)",
              mnaSat.ok && std::fabs(mnaSat.V("vout") - (-10.5)) < 0.15, "Vout=" + fnum(mnaSat.V("vout")));
    }

    // 6. NE555 Astable Multivibrator: Vcc=9V, Ra=10k, Rb=10k, C=100nF -> f ~ 480.9 Hz, duty ~ 66.7%
    {
        std::vector<Element> els;
        Element vcc; vcc.id = "VCC"; vcc.kind = Element::Kind::VSource; vcc.a = "vcc"; vcc.b = "0";
        vcc.source.type = SourceDesc::Type::Dc; vcc.source.value = 9.0;
        Element ra; ra.id = "Ra"; ra.kind = Element::Kind::Resistor; ra.a = "vcc"; ra.b = "disch"; ra.R = 10000.0;
        Element rb; rb.id = "Rb"; rb.kind = Element::Kind::Resistor; rb.a = "disch"; rb.b = "vc"; rb.R = 10000.0;
        Element cap; cap.id = "C1"; cap.kind = Element::Kind::Capacitor; cap.a = "vc"; cap.b = "0"; cap.C = 100e-9;
        Element u555; u555.id = "U555"; u555.kind = Element::Kind::Ne555;
        u555.a = "vc"; u555.b = "disch"; u555.c = "vout"; u555.d = "vcc"; u555.e = "0";
        els = {vcc, ra, rb, cap, u555};

        TransientResult tr = solveTransient(els, 0.012, 2400, {"vout", "vc"});
        check("NE555 transitorio ok", tr.ok);
        const auto& yOut = tr.traces["vout"];
        // Discard first startup cycle (t < 3ms)
        std::vector<double> steady(yOut.begin() + 600, yOut.end());
        TraceStats st555 = analyzeTrace(steady, tr.dt);
        check("NE555 oscila cerca de 481 Hz (440..520 Hz)",
              st555.freq > 440.0 && st555.freq < 520.0 && st555.vpp > 6.5,
              "f=" + fnum(st555.freq, 1) + "Hz duty=" + fnum(st555.duty * 100.0, 1) + "%");
        check("NE555 duty cycle ~ 66.7% (60..73%)", st555.duty > 0.60 && st555.duty < 0.73,
              fnum(st555.duty * 100.0, 1) + "%");
    }

    // 7. Logic Gates (AND, NAND, XOR, NOT) at 5V CMOS
    {
        auto testGate = [&](const char* type, double va, double vb, bool expectHigh) {
            std::vector<Element> els;
            Element ea; ea.id = "VA"; ea.kind = Element::Kind::VSource; ea.a = "a"; ea.b = "0"; ea.source.type = SourceDesc::Type::Dc; ea.source.value = va;
            Element eb; eb.id = "VB"; eb.kind = Element::Kind::VSource; eb.a = "b"; eb.b = "0"; eb.source.type = SourceDesc::Type::Dc; eb.source.value = vb;
            Element g; g.id = "G1"; g.kind = Element::Kind::LogicGate; g.a = "a"; g.b = "b"; g.c = "y"; g.subtype = type;
            els = {ea, eb, g};
            Solution s = solveDC(els);
            const double vy = s.V("y");
            bool ok = s.ok && (expectHigh ? vy > 4.5 : vy < 0.5);
            check((std::string("Compuerta ") + type + "(" + fnum(va,0) + "," + fnum(vb,0) + ")").c_str(), ok, "Vo=" + fnum(vy));
        };
        testGate("AND", 5.0, 5.0, true);
        testGate("AND", 5.0, 0.0, false);
        testGate("NAND", 5.0, 5.0, false);
        testGate("XOR", 5.0, 0.0, true);
        testGate("XOR", 5.0, 5.0, false);
        testGate("NOT", 5.0, 0.0, false);
    }

    // 8. Persistent Component Damage (Resistor burnout, Lab 9 10mW LED burnout, 1A Fuse blown) + Recovery
    {
        // 8a. Resistor thermal burnout: 12V across 100 Ohm -> P = 1.44 W >> 0.25 W rated -> latches "burned"
        LabBenchState st = makePresetBench(12);
        st.psu.on = true; st.psu.voltage = 12.0; st.psu.ilimit = 2.0;
        BenchComp r; r.id = "R_OVL"; r.kind = "R"; r.a = "H:4:1"; r.b = "H:4:6";
        r.nominal = 100.0; r.actual = 100.0; r.tolPct = 0.0; r.ratedPowerW = 0.25;
        st.comps.push_back(r);
        st.wires.push_back({"W1", "PSU_POS", "H:0:1", 0});
        st.wires.push_back({"W2", "PSU_NEG", "H:0:6", 1});
        auto out = advanceBench(st);
        check("Resistencia sobrecargada (1.44W > 0.25W) se quema persistentemente",
              st.comps[0].failure == "burned" && out.compDiags[0].openBranch, st.comps[0].failure);
        // Survives JSON roundtrip
        auto parsed = parseBenchStateJson(benchStateToJson(st));
        check("Dano 'burned' sobrevive serializacion JSON", parsed && parsed->comps[0].failure == "burned");
        st.psu.on = false;
        check("repairComponent repara resistencia quemada", repairComponent(st, "R_OVL") && st.comps[0].failure.empty());

        // 8b. Lab 9 1A Fuse blown: 12V / 5 Ohm = 2.4 A > 1.0 A
        LabBenchState sf = makePresetBench(12);
        sf.psu.on = true; sf.psu.voltage = 12.0; sf.psu.ilimit = 3.0;
        BenchComp fu; fu.id = "F1"; fu.kind = "FUSE"; fu.a = "H:4:1"; fu.b = "H:4:6"; fu.ratingA = 1.0;
        BenchComp rl; rl.id = "RL"; rl.kind = "R"; rl.a = "H:4:6"; rl.b = "H:4:11"; rl.nominal = 5.0; rl.actual = 5.0; rl.ratedPowerW = 50.0;
        sf.comps = {fu, rl};
        sf.wires = {{"W1", "PSU_POS", "H:0:1", 0}, {"W2", "PSU_NEG", "H:0:11", 1}};
        auto outF = advanceBench(sf);
        check("Fusible 1A se funde a 2.4A ('fuse_blown')", sf.comps[0].failure == "fuse_blown" && outF.compDiags[0].openBranch);

        // 8c. Lab 9 Blue LED 10 mW burnout: 12V -> 200 Ohm -> Blue LED (3.0V, 10mW rating) -> I~44mA, P~135mW >> 10mW
        LabBenchState sl = makePresetBench(12);
        sl.psu.on = true; sl.psu.voltage = 12.0; sl.psu.ilimit = 0.5;
        BenchComp rlim; rlim.id = "R1"; rlim.kind = "R"; rlim.a = "H:4:1"; rlim.b = "H:4:6"; rlim.nominal = 200.0; rlim.actual = 200.0; rlim.ratedPowerW = 5.0;
        BenchComp led; led.id = "U1"; led.kind = "LED"; led.a = "H:4:6"; led.b = "H:4:11"; led.nominal = 3.0; led.actual = 3.0; led.ratedPowerW = 0.010; led.ratingA = 0.020;
        sl.comps = {rlim, led};
        sl.wires = {{"W1", "PSU_POS", "H:0:1", 0}, {"W2", "PSU_NEG", "H:0:11", 1}};
        auto outL = advanceBench(sl);
        check("LED Azul 10mW Lab 9 se quema por sobrepotencia ('led_burned')",
              sl.comps[1].failure == "led_burned" && outL.compDiags[1].openBranch);
    }

    // 9. Fase 3 Deep Instrument Fidelity (XY mode, Math CH1*CH2, Triangle Rise Time, DMM dBm & DC+AC, POT 3-pin, LDR, Arduino coupling)
    {
        // 9a. Triangle 10%-90% rise time (Lab 6B: 1 kHz symmetric triangle -> tr = 0.8 * 500 us = 400 us)
        LabBenchState st = makePresetBench(12);
        st.gen.on = true; st.gen.wave = "triangle"; st.gen.freq = 1000.0; st.gen.vpp = 4.0; st.gen.offset = 2.0;
        BenchComp r; r.id = "R1"; r.kind = "R"; r.a = "H:4:1"; r.b = "H:4:6"; r.nominal = 10000.0; r.actual = 10000.0;
        st.comps.push_back(r);
        st.wires = {{"W1", "GEN_OUT", "H:0:1", 0}, {"W2", "GEN_GND", "H:0:6", 1}};
        st.scope.probe1 = "bnc"; st.scope.tip1 = "H:4:1"; st.scope.gnd1 = "H:4:6";
        st.scope.vdiv1 = 1.0; st.scope.sdiv = 200e-6;
        auto out = solveBench(st);
        check("GDS-1202B riseTime 10%-90% triangular 1kHz (~400 us +/- 25 us)",
              std::fabs(out.ch1Acq.stats.riseTime - 400e-6) < 25e-6,
              "tr=" + fnum(out.ch1Acq.stats.riseTime * 1e6, 1) + "us");

        // 9b. DMM dBm & DC+AC
        auto dbm0 = measureDmmDbm(std::sqrt(0.6), 600.0); // 1 mW in 600 Ohm = 0.00 dBm
        check("GDM-8341 dBm 0.7746Vrms/600Ohm = 0.00 dBm", std::fabs(dbm0.value - 0.0) < 0.02, dbm0.formatted + " " + dbm0.unit);
        auto dbm1 = measureDmmDbm(1.0, 600.0); // +2.22 dBm
        check("GDM-8341 dBm 1.000Vrms/600Ohm = +2.22 dBm", std::fabs(dbm1.value - 2.22) < 0.02, dbm1.formatted + " " + dbm1.unit);

        st.dmm.mode = "DCACV"; st.dmm.probeR = "H:4:1"; st.dmm.probeB = "H:4:6";
        auto outDcAc = solveBench(st);
        // Triangle 4Vpp around +2V: Vdc=2V, VrmsAc = 2/sqrt(3) = 1.1547V -> hypot = sqrt(4 + 4/3) = 2.3094 V
        check("GDM-8341 DC+AC verdadero (~2.30 V)", std::fabs(outDcAc.dmmMain.value - 2.30) < 0.12,
              outDcAc.dmmMain.formatted + " " + outDcAc.dmmMain.unit);

        // 9c. GDS-1202B XY Mode + Math CH1*CH2
        LabBenchState sxy = makePresetBench(14);
        sxy.scope.xyMode = true;
        sxy.scope.mathMode = 3; // CH1 * CH2
        auto outXy = solveBench(sxy);
        check("GDS-1202B Modo XY genera pares (X,Y)", outXy.xyPoints.size() >= 100, "pts=" + std::to_string(outXy.xyPoints.size()));
        check("GDS-1202B Math CH1*CH2 calculado", !outXy.mathSamples.empty() && outXy.mathStats.vpp > 1.0,
              "vpp=" + fnum(outXy.mathStats.vpp));

        // 9d. 3-terminal POT + LDR + Switch + Arduino Pin Electrical Coupling
        LabBenchState sp = makePresetBench(12);
        sp.psu.on = true; sp.psu.voltage = 10.0; sp.psu.ilimit = 0.5;
        BenchComp pot; pot.id = "P1"; pot.kind = "POT"; pot.a = "H:4:1"; pot.b = "H:4:11"; pot.c = "H:4:6";
        pot.nominal = 10000.0; pot.actual = 10000.0; pot.potPos = 0.25; // wiper at 25% from a -> Vwiper = 7.5V
        sp.comps.push_back(pot);
        sp.wires = {{"W1", "PSU_POS", "H:0:1", 0}, {"W2", "PSU_NEG", "H:0:11", 1}, {"W3", "H:0:6", "ARD:A0", 2}};
        sp.externalPinVoltages["ARD:A0"] = 0.0;
        sp.externalPinResistances["ARD:A0"] = 1e7; // High-Z analog input
        auto outP = solveBench(sp);
        check("POT 3-terminales divisor exacto (7.5V) acoplado a ARD:A0",
              std::fabs(outP.externalPinMeasuredV["ARD:A0"] - 7.5) < 0.05,
              "V(ARD:A0)=" + fnum(outP.externalPinMeasuredV["ARD:A0"]));

        // LDR lux sweep
        const double rDark = ldrResistance(10000.0, 10.0);
        const double rBright = ldrResistance(10000.0, 1000.0);
        check("LDR cae monotonicamente con luz (10 lux -> 1000 lux)", rDark > 9000.0 && rBright < 500.0,
              "10lux=" + fnum(rDark, 0) + " 1000lux=" + fnum(rBright, 0));
    }

    std::printf("\nResumen fases3_5_physics_tests: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
