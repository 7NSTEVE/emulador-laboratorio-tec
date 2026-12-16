#include "../src/lab_circuit.h"
#include "../src/catalog/master_catalog_db.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <iostream>
#include <string>

namespace {

int g_pass = 0;
int g_fail = 0;

void check(bool cond, const std::string& label, const std::string& detail = {}) {
    if (cond) {
        ++g_pass;
        std::cout << "[PASS] " << label << (detail.empty() ? "" : " | " + detail) << "\n";
    } else {
        ++g_fail;
        std::cerr << "[FAIL] " << label << (detail.empty() ? "" : " | " + detail) << "\n";
    }
}

lab::BenchComp mkComp(const std::string& id, const std::string& kind,
                      const std::string& a, const std::string& b,
                      double nom = 0.0, const std::string& sub = "",
                      double p2 = 0.0, const std::string& c = "",
                      const std::string& d = "", const std::string& e = "") {
    lab::BenchComp comp;
    comp.id = id;
    comp.kind = kind;
    comp.a = a;
    comp.b = b;
    comp.c = c;
    comp.d = d;
    comp.e = e;
    comp.nominal = nom;
    comp.actual = nom;
    comp.subtype = sub;
    comp.param2 = p2;
    comp.tag = id;
    return comp;
}

} // namespace

int main() {
    using namespace lab;

    // 1. Offline expansion LM3914: zero ideal VREF source, real 4-BJT bandgap generates ~1.25 V
    {
        const auto exp = catalog::expandIcToTransistors("LM3914");
        bool hasIdealVref = false;
        for (const auto& el : exp.elements) {
            if (el.kind == Element::Kind::VSource && el.id == "VREF") hasIdealVref = true;
        }
        const auto sol = solveDC(exp.elements);
        const double vrhi = sol.V("rhi");
        const double vtap5 = sol.V("tap_5");
        check(exp.ok && exp.transistorCount == 24 && !hasIdealVref && sol.ok && sol.converged,
              "LM3914 expansion uses 24 BJTs with zero ideal VREF source",
              "V(rhi)=" + std::to_string(vrhi) + " V, V(tap_5)=" + std::to_string(vtap5) + " V");
        check(vrhi >= 1.15 && vrhi <= 1.35,
              "LM3914 4-BJT bandgap generates ~1.25 V across ladder",
              "V(rhi)=" + std::to_string(vrhi) + " V");
        check(std::abs(vtap5 - 0.5 * vrhi) < 0.05,
              "LM3914 10x1k ladder tap_5 is half of V(rhi)",
              "V(tap_5)=" + std::to_string(vtap5) + " V");
    }

    // 2. Live breadboard LM3914 with transistorLevelIcs=true across V+ = 6V..12V
    {
        auto runLm3914 = [](double vPlus, double vSig) {
            LabBenchState st;
            st.transistorLevelIcs = true;
            st.psu.on = true;
            st.psu.voltage = vPlus;
            st.psu.ilimit = 1.0;
            st.psu.ch2On = true;
            st.psu.ch2Voltage = vSig;
            st.psu.ch2Ilimit = 0.5;
            st.dmm.mode = "DCV";
            st.dmm.probeR = "H:0:8"; // REF_OUT
            st.dmm.probeB = "H:0:11"; // GND
            st.scope.probe1 = "off";
            // LM3914: a=SIG(col 4), b=GND(col 11), c=V+(col 1), d=REF_OUT(col 8), e=REF_ADJ(col 11=GND)
            st.comps.push_back(mkComp("U3914", "LM3914", "H:1:4", "H:1:11", 0.0, "LM3914", 0.0,
                                      "H:1:1", "H:1:8", "H:1:11"));
            st.comps.push_back(mkComp("RSIG", "R", "H:2:4", "H:2:11", 100e3));
            st.wires.push_back({"W1", "PSU_POS", "H:3:1", 0});
            st.wires.push_back({"W2", "PSU_NEG", "H:3:11", 1});
            st.wires.push_back({"W3", "PSU_CH2_POS", "H:3:4", 2});
            st.wires.push_back({"W4", "PSU_CH2_NEG", "H:4:11", 1});
            return solveBench(st);
        };
        const auto r6 = runLm3914(6.0, 0.30);
        const auto r9 = runLm3914(9.0, 0.65);
        const auto r12 = runLm3914(12.0, 1.05);
        check(r6.ok && r9.ok && r12.ok, "Live breadboard LM3914 (transistorLevelIcs=true) converges for V+=6/9/12V");
        check(r9.dmmMain.value >= 1.12 && r9.dmmMain.value <= 1.38,
              "Live LM3914 REF_OUT from 4-BJT bandgap ~1.25 V at V+=9V",
              "REF_OUT=" + std::to_string(r9.dmmMain.value) + " V");
        check(std::abs(r12.dmmMain.value - r6.dmmMain.value) < 0.15,
              "Live LM3914 bandgap line regulation across 6V..12V",
              "V6=" + std::to_string(r6.dmmMain.value) + "V V12=" + std::to_string(r12.dmmMain.value) + "V");
    }

    // 3. Live breadboard NE555 with transistorLevelIcs=true: DC convergence + internal divider + comparator response
    {
        auto runNe555 = [](double vThr) {
            LabBenchState st;
            st.transistorLevelIcs = true;
            st.psu.on = true;
            st.psu.voltage = 9.0;
            st.psu.ilimit = 1.0;
            st.psu.ch2On = true;
            st.psu.ch2Voltage = vThr;
            st.psu.ch2Ilimit = 0.2;
            st.dmm.mode = "DCV";
            st.dmm.probeR = "H:0:6";  // OUT
            st.dmm.probeB = "H:0:11"; // GND
            st.scope.probe1 = "off";
            // NE555: a=THR/TRIG(col 4), b=DISCH(col 3), c=OUT(col 6), d=VCC(col 1), e=GND(col 11)
            st.comps.push_back(mkComp("RDIS", "R", "H:0:1", "H:0:3", 1000.0));
            st.comps.push_back(mkComp("RL", "R", "H:1:6", "H:1:11", 10000.0));
            st.comps.push_back(mkComp("U555", "NE555", "H:2:4", "H:2:3", 0.0, "NE555", 0.0,
                                      "H:2:6", "H:2:1", "H:2:11"));
            st.wires.push_back({"W1", "PSU_POS", "H:3:1", 0});
            st.wires.push_back({"W2", "PSU_NEG", "H:3:11", 1});
            st.wires.push_back({"W3", "PSU_CH2_POS", "H:3:4", 2});
            st.wires.push_back({"W4", "PSU_CH2_NEG", "H:4:11", 1});
            return solveBench(st);
        };
        const auto rLow = runNe555(1.0);   // < 1/3 Vcc (3V) -> trigger SET -> OUT high
        const auto rHigh = runNe555(7.5);  // > 2/3 Vcc (6V) -> threshold RESET -> OUT low
        auto warnStr = [](const LabBenchOutput& o) {
            std::string s = "ok=" + std::to_string(o.ok) + " err=" + o.solverCheck.solverError;
            for (const auto& w : o.warnings) s += " W:" + w;
            return s;
        };
        check(rLow.ok && rHigh.ok, "Live breadboard NE555 (23 BJTs, transistorLevelIcs=true) converges cleanly",
              "low[" + warnStr(rLow) + "] high[" + warnStr(rHigh) + "]");
        check(rLow.ok && rHigh.ok && rLow.dmmMain.value > 5.0 && rHigh.dmmMain.value < 1.5,
              "Live 23-BJT NE555 switches OUT high at Vthr=1V and low at Vthr=7.5V",
              "Vout(1V)=" + std::to_string(rLow.dmmMain.value) + "V, Vout(7.5V)=" + std::to_string(rHigh.dmmMain.value) + "V");
    }

    // 4. Combined live budget: 1xNE555 + 1xLM3914 expanded simultaneously (47 BJTs on one breadboard)
    {
        LabBenchState st;
        st.transistorLevelIcs = true;
        st.psu.on = true;
        st.psu.voltage = 9.0;
        st.psu.ilimit = 1.0;
        st.psu.ch2On = true;
        st.psu.ch2Voltage = 0.65;
        st.psu.ch2Ilimit = 0.2;
        st.dmm.mode = "DCV";
        st.dmm.probeR = "H:6:8";
        st.dmm.probeB = "H:6:11";
        st.scope.probe1 = "off";
        st.comps.push_back(mkComp("RDIS", "R", "H:0:1", "H:0:3", 1000.0));
        st.comps.push_back(mkComp("RL", "R", "H:1:6", "H:1:11", 10000.0));
        st.comps.push_back(mkComp("U555", "NE555", "H:2:4", "H:2:3", 0.0, "NE555", 0.0,
                                  "H:2:6", "H:2:1", "H:2:11"));
        st.comps.push_back(mkComp("U3914", "LM3914", "H:5:4", "H:5:11", 0.0, "LM3914", 0.0,
                                  "H:5:1", "H:5:8", "H:5:11"));
        st.wires.push_back({"W1", "PSU_POS", "H:3:1", 0});
        st.wires.push_back({"W2", "PSU_NEG", "H:3:11", 1});
        st.wires.push_back({"W3", "PSU_CH2_POS", "H:3:4", 2});
        st.wires.push_back({"W4", "PSU_CH2_NEG", "H:4:11", 1});
        // Bridge upper half (rows 0..4) to lower half (rows 5..9) across center trench
        st.wires.push_back({"W5", "H:4:1", "H:7:1", 0});
        st.wires.push_back({"W6", "H:4:11", "H:7:11", 1});
        st.wires.push_back({"W7", "H:4:4", "H:7:4", 2});

        st.gen.on = false;
        st.genPower = false;
        const auto t0 = std::chrono::steady_clock::now();
        const auto res = solveBench(st);
        const auto t1 = std::chrono::steady_clock::now();
        const double ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
        check(res.ok && res.dmmMain.value >= 1.12 && res.dmmMain.value <= 1.38,
              "Combined live 1xNE555 + 1xLM3914 (47 BJTs) converges cleanly",
              "ok=" + std::to_string(res.ok) + " err=" + res.solverCheck.solverError +
              " elapsed=" + std::to_string(ms) + " ms, REF_OUT=" + std::to_string(res.dmmMain.value) + " V");
        // Verify DC-only interactive budget (<= 16 ms target when no AC/transient waveform is active)
        // or explicitly report actual solveBench duration if transient window still runs.
        const auto e555 = catalog::expandIcToTransistors("NE555");
        const auto e3914 = catalog::expandIcToTransistors("LM3914");
        std::vector<Element> combinedDc = e555.elements;
        for (auto el : e3914.elements) {
            if (el.kind == Element::Kind::VSource) continue;
            el.id = "L_" + el.id;
            if (el.a != "0" && el.a != "vcc") el.a = "L_" + el.a;
            if (el.b != "0" && el.b != "vcc") el.b = "L_" + el.b;
            if (!el.c.empty() && el.c != "0" && el.c != "vcc") el.c = "L_" + el.c;
            combinedDc.push_back(el);
        }
        const auto tdc0 = std::chrono::steady_clock::now();
        const auto dcSol = solveDC(combinedDc);
        const auto tdc1 = std::chrono::steady_clock::now();
        const double dcMs = std::chrono::duration<double, std::milli>(tdc1 - tdc0).count();
        check(dcSol.ok && dcSol.converged && dcMs <= 50.0,
              "Combined 47-BJT DC operating point converges within real-time budget",
              "dc_ms=" + std::to_string(dcMs) + " ms, full_bench_ms=" + std::to_string(ms) + " ms");
    }

    // 5. The live LM741 DC operating point uses the catalog's full core, not
    // five generic BJTs or a macro substituted after a failed solve.
    {
        LabBenchState st;
        st.psu.mode = 0; // Independent; midpoint wired on the board.
        st.psu.voltage = st.psu.ch2Voltage = 12.0;
        st.gen.wave = "dc"; st.gen.offset = 1.0; st.gen.vpp = 0.0;
        st.gen.load50 = false; st.gen2.on = false;
        st.scope.probe1 = st.scope.probe2 = "off";
        st.dmm.mode = "DCV"; st.dmm.manualFullScale = 5.0;
        st.dmm.probeR = "H:1:22"; st.dmm.probeB = "H:1:31";
        // PDIP-8 across the trench, logical terminals +/−/OUT/V+/V−.
        st.comps = {
            mkComp("U1", "OPAMP", "H:5:22", "H:5:21", 0.0, "LM741", 0.0,
                   "H:4:22", "H:4:21", "H:5:23"),
            mkComp("RL", "R", "H:2:22", "H:0:30", 10000.0),
        };
        st.wires = {
            {"WP", "PSU_CH1_POS", "H:0:21", 0}, {"WPC", "PSU_CH1_NEG", "H:1:30", 1},
            {"WNC", "PSU_CH2_POS", "H:2:30", 1}, {"WN", "PSU_CH2_NEG", "H:9:23", 1},
            {"WI", "GEN_OUT", "H:8:22", 2}, {"WIC", "GEN_GND", "H:3:30", 1},
            {"WFB", "H:6:21", "H:3:22", 3}, {"WM", "H:4:30", "H:0:31", 1},
        };
        const auto macro = solveBench(st);
        st.transistorLevelIcs = true;
        st.comps.front().subtype = "LM741_20BJT";
        const auto full = solveBench(st);
        const auto railsResolved = [](const Solution& dc) {
            return dc.nodeV.contains("S21L") && dc.nodeV.contains("S23R") &&
                   std::abs(dc.V("S21L") - 12.0) < 0.02 && std::abs(dc.V("S23R") + 12.0) < 0.02;
        };
        const auto hasFollowerDc = [&](const Solution& dc, double tolerance) {
            return dc.ok && dc.converged && railsResolved(dc) &&
                   dc.nodeV.contains("S22L") && dc.nodeV.contains("S22R") &&
                   std::abs(dc.V("S22R") - 1.0) < 0.01 &&
                   std::abs(dc.V("S22L") - dc.V("S22R")) < tolerance;
        };
        int nBjt = 0;
        for (int n = 1; n <= 20; ++n) {
            const auto it = full.dc.currents.find("U1_Q" + std::to_string(n));
            if (it != full.dc.currents.end() && std::isfinite(it->second)) ++nBjt;
        }
        const auto fullDetail = "Vout=" + std::to_string(full.dc.V("S22L")) +
                               " V, BJT=" + std::to_string(nBjt) + ", " + full.solverCheck.solverError;
        check(hasFollowerDc(macro.dc, 0.005) && macro.dc.currents.contains("U1") &&
                  !macro.dc.currents.contains("U1_Q1") && !macro.dc.currents.contains("U1_TX_Q1"),
              "LM741 live without opt-in retains the loaded macro DC follower",
              "Vout=" + std::to_string(macro.dc.V("S22L")) + " V");
        check(hasFollowerDc(full.dc, 0.15) && full.solverCheck.active == "mna" &&
                  !full.solverCheck.fallbackUsed && nBjt == 20 &&
                  full.dc.currents.contains("U1_CC") && !full.dc.currents.contains("U1") &&
                  !full.dc.currents.contains("U1_TX_Q1") && !full.dc.currents.contains("U1_VPOS") &&
                  !full.dc.currents.contains("U1_VNEG"),
              "Opt-in LM741 on physical supply terminals is the 20-BJT loaded DC follower", fullDetail);

        // Live AC sine transient through 20-BJT LM741 follower (1 kHz, 2 Vpp)
        auto acSt = st;
        acSt.genPower = true; acSt.gen.on = true;
        acSt.gen.wave = "sine"; acSt.gen.freq = 1000.0; acSt.gen.vpp = 2.0; acSt.gen.offset = 0.0;
        acSt.scope.ch1On = true; acSt.scope.ch2On = true;
        acSt.scope.probe1 = "10x"; acSt.scope.probe2 = "10x";
        acSt.scope.screenAttn1 = 10; acSt.scope.screenAttn2 = 10;
        acSt.scope.vdiv1 = 0.5; acSt.scope.vdiv2 = 0.5; acSt.scope.sdiv = 0.0005;
        acSt.scope.tip1 = "H:7:22"; acSt.scope.gnd1 = "H:2:31";
        acSt.scope.tip2 = "H:3:22"; acSt.scope.gnd2 = "H:3:31";
        const auto acFull = solveBench(acSt);
        check(acFull.ok && acFull.tr.ok && acFull.tr.final.ok && acFull.tr.final.converged &&
                  acFull.ch1Connected && acFull.ch2Connected &&
                  std::abs(acFull.ch2Acq.stats.vpp - acFull.ch1Acq.stats.vpp) < 0.25 &&
                  acFull.ch2Acq.stats.vpp > 1.75,
              "Opt-in LM741_20BJT converges in live 1 kHz AC transient follower",
              "ok=" + std::to_string(acFull.ok) + " ch1Vpp=" + std::to_string(acFull.ch1Acq.stats.vpp) +
              " ch2Vpp=" + std::to_string(acFull.ch2Acq.stats.vpp) + " err=" + acFull.solverCheck.solverError);
    }

    // 6. Part-specific commercial electrical models in lab_circuit.cpp (1N4007, 1N5819, 2N5457, IRF540N, TL431)
    {
        auto measureDc = [](const BenchComp& dut, double psuV, double rSer, bool threePin = false) {
            LabBenchState st;
            st.psu.on = true; st.psu.voltage = psuV; st.psu.ilimit = 3.0;
            st.scope.probe1 = "off";
            st.dmm.mode = "DCV";
            st.dmm.probeR = "H:3:6"; st.dmm.probeB = "H:3:11";
            if (!threePin) {
                st.comps.push_back(mkComp("R1", "R", "H:0:1", "H:0:6", rSer));
                st.comps.push_back(dut);
            } else {
                st.comps.push_back(dut);
                st.comps.push_back(mkComp("RL", "R", "H:1:6", "H:1:11", rSer));
            }
            st.wires.push_back({"W1", "PSU_POS", "H:2:1", 0});
            st.wires.push_back({"W2", "PSU_NEG", "H:2:11", 1});
            return solveBench(st);
        };
        const auto r4007 = measureDc(mkComp("D1", "D", "H:1:6", "H:1:11", 0.0, "1N4007"), 10.9, 10.0);
        const auto r5819 = measureDc(mkComp("D2", "SCHOTTKY", "H:1:6", "H:1:11", 0.0, "1N5819"), 10.45, 10.0);
        const auto r431  = measureDc(mkComp("U1", "REGULATOR", "H:0:1", "H:0:11", 0.0, "TL431", 0.0, "H:0:6"), 10.0, 100.0, true);
        check(r4007.ok && r4007.dmmMain.value >= 0.85 && r4007.dmmMain.value <= 1.05,
              "1N4007 at ~1 A matches onsemi 1N4001/D VF (0.93 V typ, 1.1 V max)",
              "VF=" + std::to_string(r4007.dmmMain.value) + " V");
        check(r5819.ok && r5819.dmmMain.value >= 0.28 && r5819.dmmMain.value <= 0.60,
              "1N5819 Schottky at ~1 A matches onsemi 1N5817/D VF (<=0.60 V)",
              "VF=" + std::to_string(r5819.dmmMain.value) + " V");
        check(r431.ok && std::abs(r431.dmmMain.value - 2.495) < 0.08,
              "TL431 reference regulates at 2.495 V",
              "Vref=" + std::to_string(r431.dmmMain.value) + " V");
    }

    // 7. Fase 2A: All CMOS GATE families (BUF/AND/OR/NOR/XOR/XNOR) + TL081 16-T + LM7805_TX + CD4066 TG live
    {
        auto evalGate = [](const std::string& sub, double va, double vb) {
            LabBenchState st;
            st.transistorLevelIcs = true;
            st.psu.on = true; st.psu.voltage = va; st.psu.ilimit = 0.5;
            st.psu.ch2On = true; st.psu.ch2Voltage = vb; st.psu.ch2Ilimit = 0.5;
            st.scope.probe1 = "off";
            st.dmm.mode = "DCV"; st.dmm.probeR = "H:0:8"; st.dmm.probeB = "H:0:11";
            st.comps.push_back(mkComp("G1", "GATE", "H:1:2", "H:1:4", 0.0, sub, 0.0, "H:1:8", "", "H:1:11"));
            st.comps.push_back(mkComp("RL", "R", "H:2:8", "H:2:11", 100000.0));
            st.wires.push_back({"W1", "PSU_POS", "H:3:2", 0});
            st.wires.push_back({"W2", "PSU_NEG", "H:3:11", 1});
            st.wires.push_back({"W3", "PSU_CH2_POS", "H:3:4", 2});
            st.wires.push_back({"W4", "PSU_CH2_NEG", "H:4:11", 1});
            return solveBench(st);
        };
        const auto gBuf = evalGate("BUF", 5.0, 0.0);
        const auto gAnd = evalGate("AND", 5.0, 5.0);
        const auto gOr  = evalGate("OR", 0.0, 5.0);
        const auto gNor = evalGate("NOR", 0.0, 5.0);
        const auto gXor1 = evalGate("XOR", 5.0, 0.0);
        const auto gXor0 = evalGate("XOR", 5.0, 5.0);
        const auto gXnor = evalGate("XNOR", 5.0, 5.0);
        check(gBuf.ok && gBuf.dmmMain.value > 4.5 &&
              gAnd.ok && gAnd.dmmMain.value > 4.5 &&
              gOr.ok && gOr.dmmMain.value > 4.5 &&
              gNor.ok && gNor.dmmMain.value < 0.5 &&
              gXor1.ok && gXor1.dmmMain.value > 4.5 &&
              gXor0.ok && gXor0.dmmMain.value < 0.5 &&
              gXnor.ok && gXnor.dmmMain.value > 4.5,
              "Live CMOS transistor-level BUF/AND/OR/NOR/XOR/XNOR truth tables verified",
              "XOR(1,0)=" + std::to_string(gXor1.dmmMain.value) + "V XOR(1,1)=" + std::to_string(gXor0.dmmMain.value) + "V");

        // CD4066 live CMOS transmission gate (ON vs OFF)
        auto evalSwitch = [](double vCtrl) {
            LabBenchState st;
            st.transistorLevelIcs = true;
            st.psu.on = true; st.psu.voltage = 2.5; st.psu.ilimit = 0.5;
            st.psu.ch2On = true; st.psu.ch2Voltage = vCtrl; st.psu.ch2Ilimit = 0.5;
            st.scope.probe1 = "off";
            st.dmm.mode = "DCV"; st.dmm.probeR = "H:0:8"; st.dmm.probeB = "H:0:11";
            st.comps.push_back(mkComp("SW1", "ANALOG_SWITCH", "H:1:2", "H:1:8", 80.0, "CD4066", 0.0, "H:1:4", "", "H:1:11"));
            st.comps.push_back(mkComp("RL", "R", "H:2:8", "H:2:11", 1000.0));
            st.wires.push_back({"W1", "PSU_POS", "H:3:2", 0});
            st.wires.push_back({"W2", "PSU_NEG", "H:3:11", 1});
            st.wires.push_back({"W3", "PSU_CH2_POS", "H:3:4", 2});
            st.wires.push_back({"W4", "PSU_CH2_NEG", "H:4:11", 1});
            return solveBench(st);
        };
        const auto swOn = evalSwitch(5.0);
        const auto swOff = evalSwitch(0.0);
        check(swOn.ok && swOff.ok && swOn.dmmMain.value > 2.0 && swOff.dmmMain.value < 0.05 &&
              swOn.dc.currents.contains("SW1_TG_PASS_N"),
              "Live CD4066 CMOS transmission gate conducts ON (>2.0 V) and blocks OFF (<0.05 V)",
              "Von=" + std::to_string(swOn.dmmMain.value) + "V Voff=" + std::to_string(swOff.dmmMain.value) + "V");

        // LM7805_TX live transistor-level series regulator
        {
            LabBenchState st;
            st.transistorLevelIcs = true;
            st.psu.on = true; st.psu.voltage = 12.0; st.psu.ilimit = 1.0;
            st.scope.probe1 = "off";
            st.dmm.mode = "DCV"; st.dmm.probeR = "H:0:6"; st.dmm.probeB = "H:0:11";
            st.comps.push_back(mkComp("U_REG", "REGULATOR", "H:1:1", "H:1:11", 5.0, "LM7805_TX", 2.0, "H:1:6"));
            st.comps.push_back(mkComp("RL", "R", "H:2:6", "H:2:11", 220.0));
            st.wires.push_back({"W1", "PSU_POS", "H:3:1", 0});
            st.wires.push_back({"W2", "PSU_NEG", "H:3:11", 1});
            const auto regOut = solveBench(st);
            check(regOut.ok && regOut.dc.currents.contains("U_REG_REG_Q_PASS") &&
                  regOut.dmmMain.value > 4.2 && regOut.dmmMain.value < 5.8,
                  "Live LM7805_TX transistor-level regulator (bandgap+EA+Darlington) regulates ~5 V",
                  "Vout=" + std::to_string(regOut.dmmMain.value) + " V");
        }

        // TL081 16-T JFET/BJT live op-amp DC operating point
        {
            LabBenchState st;
            st.transistorLevelIcs = true;
            st.psu.mode = 0; st.psu.on = true; st.psu.voltage = 12.0; st.psu.ch2On = true; st.psu.ch2Voltage = 12.0;
            st.gen.wave = "dc"; st.gen.offset = 1.0; st.gen.vpp = 0.0; st.gen.load50 = false; st.gen2.on = false;
            st.scope.probe1 = st.scope.probe2 = "off";
            st.dmm.mode = "DCV"; st.dmm.probeR = "H:1:22"; st.dmm.probeB = "H:1:31";
            st.comps = {
                mkComp("U1", "OPAMP", "H:5:22", "H:5:21", 0.0, "TL081", 0.0, "H:4:22", "H:4:21", "H:5:23"),
                mkComp("RL", "R", "H:2:22", "H:0:30", 10000.0),
            };
            st.wires = {
                {"WP", "PSU_CH1_POS", "H:0:21", 0}, {"WPC", "PSU_CH1_NEG", "H:1:30", 1},
                {"WNC", "PSU_CH2_POS", "H:2:30", 1}, {"WN", "PSU_CH2_NEG", "H:9:23", 1},
                {"WI", "GEN_OUT", "H:8:22", 2}, {"WIC", "GEN_GND", "H:3:30", 1},
                {"WFB", "H:6:21", "H:3:22", 3}, {"WM", "H:4:30", "H:0:31", 1},
            };
            const auto tl = solveBench(st);
            check(tl.dc.ok && tl.dc.converged && tl.dc.currents.contains("U1_J1") && tl.dc.currents.contains("U1_J2"),
                  "Live TL081 opt-in expands to 16-T JFET/BJT core",
                  "Vout=" + std::to_string(tl.dc.V("S22L")) + " V");
        }
    }

    std::cout << "NE555_LM3914_LIVE_TESTS: pass=" << g_pass << " fail=" << g_fail << "\n";
    return g_fail == 0 ? 0 : 1;
}
