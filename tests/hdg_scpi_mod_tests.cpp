#include "instruments/hdg3000b/HdgScpi.h"
#include "lab_circuit.h"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <string>

static int g_pass = 0, g_fail = 0;

static void check(bool cond, const std::string& label) {
    if (cond) {
        ++g_pass;
    } else {
        ++g_fail;
        std::cerr << "[FAIL] " << label << "\n";
    }
}

static lab::LabBenchState makeHdgLoadBench() {
    lab::LabBenchState st;
    st.presetId = 0;
    st.psu.on = false;
    st.genPower = true;
    st.gen.on = true;
    st.gen.wave = "sine";
    st.gen.freq = 1000.0;
    st.gen.vpp = 4.0;
    st.gen.offset = 0.0;
    st.gen.load50 = false;

    lab::BenchComp r;
    r.id = "R1"; r.kind = "R"; r.a = "H:4:10"; r.b = "H:4:15";
    r.nominal = 1000.0; r.actual = 1000.0;
    st.comps.push_back(r);

    st.wires.push_back({"W1", "GEN_OUT", "H:1:10", 0});
    st.wires.push_back({"W2", "GEN_GND", "H:1:15", 1});

    st.scope.ch1On = true;
    st.scope.probe1 = "10x";
    st.scope.screenAttn1 = 10;
    st.scope.tip1 = "H:2:10";
    st.scope.gnd1 = "H:2:15";
    st.scope.sdiv = 0.002; // 20 ms span
    st.scope.vdiv1 = 1.0;
    return st;
}

int main() {
    using namespace lab;
    using namespace lab::hdg3000b;

    std::cout << "=== Hantek HDG3000B SCPI + MOD/SWEEP/BURST Tests ===\n";

    // 1. IEEE 488.2 & core SCPI commands (CH1 + CH2)
    {
        auto st = makeHdgLoadBench();
        HdgScpi scpi(st);
        auto idn = scpi.execute("*IDN?");
        check(idn.ok && idn.reply.find("Hantek,HDG3000B") != std::string::npos, "HDG *IDN? identifies Hantek HDG3000B");

        auto cfg = scpi.execute(
            "SOURce1:FUNCtion SQU;SOUR1:FREQ 2.5KHZ;SOUR1:VOLT 6VPP;SOUR1:VOLT:OFFS 0.5;"
            "SOUR1:PHAS 45;SOUR1:FUNC:SQU:DCYC 30;OUTP1:LOAD 50;OUTP1 ON");
        check(cfg.ok && cfg.mutated, "HDG compound CH1 config succeeds");
        check(st.gen.wave == "square", "CH1 waveform -> square");
        check(std::fabs(st.gen.freq - 2500.0) < 1e-6, "CH1 freq -> 2500 Hz");
        check(std::fabs(st.gen.vpp - 6.0) < 1e-6, "CH1 amplitude -> 6 Vpp");
        check(std::fabs(st.gen.offset - 0.5) < 1e-6, "CH1 offset -> 0.5 V");
        check(std::fabs(st.gen.phaseDeg - 45.0) < 1e-6, "CH1 phase -> 45 deg");
        check(std::fabs(st.gen.duty - 0.30) < 1e-6, "CH1 duty -> 30%");
        check(st.gen.load50 && st.gen.on, "CH1 load 50 Ohm & output ON");

        auto q = scpi.execute("SOUR1:FUNC?;OUTP1:LOAD?;OUTP1?");
        check(q.ok && q.reply == "SQU;50;ON", "HDG compound query returns SQU;50;ON");

        auto ch2 = scpi.execute("SOUR2:APPL:TRI 500,3.0,-0.25,90;OUTP2:LOAD INF");
        check(ch2.ok && st.gen2.on && st.gen2.wave == "triangle" && std::fabs(st.gen2.freq - 500.0) < 1e-6 &&
              std::fabs(st.gen2.vpp - 3.0) < 1e-6 && !st.gen2.load50,
              "HDG CH2 APPLy:TRI + LOAD INF");
    }

    // 2. AM modulation verified in real MNA transient solveBench()
    {
        auto st = makeHdgLoadBench();
        HdgScpi scpi(st);
        auto r = scpi.execute("SOUR1:FUNC SIN;SOUR1:FREQ 2000;SOUR1:VOLT 4.0;SOUR1:AM:DEPTh 80;SOUR1:AM:INT:FREQ 100;SOUR1:AM:STAT ON;OUTP1 ON");
        check(r.ok && st.gen.modMode == "am", "AM configured via SCPI");
        st.scope.sdiv = 0.002; // 20 ms -> 2 full 100 Hz modulating cycles
        auto out = solveBench(st);
        check(out.ok && out.ch1Acq.samples.size() > 100, "AM bench solves cleanly");
        // Verify envelope modulation: peak amplitude during +sin half vs -sin half of 100 Hz
        const auto& y = out.physical1;
        double maxPos = 0.0, maxNeg = 0.0;
        const size_t n = y.size();
        for (size_t i = 0; i < n; ++i) {
            const double t = i * out.dt;
            const double s = std::sin(2.0 * 3.14159265358979323846 * 100.0 * t);
            if (s > 0.85) maxPos = std::max(maxPos, std::fabs(y[i]));
            if (s < -0.85) maxNeg = std::max(maxNeg, std::fabs(y[i]));
        }
        const double estDepth = (maxPos - maxNeg) / std::max(1e-9, maxPos + maxNeg);
        check(maxPos > 1.5 && maxNeg < 0.5 && std::fabs(estDepth - 0.80) < 0.12,
              "AM transient envelope matches programmed 80% depth (est=" + std::to_string(estDepth) + ")");
    }

    // 3. FM, PM, FSK, PWM, Sweep (LIN & LOG), and Burst N-cycles verified in sourceValue + solveBench
    {
        auto st = makeHdgLoadBench();
        HdgScpi scpi(st);
        check(scpi.execute("SOUR1:FM:DEV 400;SOUR1:FM:INT:FREQ 100;SOUR1:FM:STAT ON").ok, "FM SCPI set");
        check(scpi.execute("SOUR1:FM:STAT?").reply == "ON", "FM query ON");
        auto outFm = solveBench(st);
        check(outFm.ok && outFm.ch1Acq.stats.vpp > 3.2, "FM bench solves cleanly with full carrier swing");

        check(scpi.execute("SOUR1:PM:DEV 120;SOUR1:PM:INT:FREQ 100;SOUR1:PM:STAT ON").ok, "PM SCPI set");
        check(st.gen.modMode == "pm", "PM mode active");

        check(scpi.execute("SOUR1:FSK:FREQ 3000;SOUR1:FSK:INT:RATE 100;SOUR1:FSK:STAT ON").ok, "FSK SCPI set");
        check(st.gen.modMode == "fsk" && std::fabs(st.gen.fskHopFreqHz - 3000.0) < 1e-6, "FSK hop=3 kHz");
        auto outFsk = solveBench(st);
        check(outFsk.ok && outFsk.ch1Acq.stats.vpp > 3.2, "FSK bench solves cleanly");

        check(scpi.execute("SOUR1:FUNC SQU;SOUR1:PWM:DEV 25;SOUR1:PWM:INT:FREQ 100;SOUR1:PWM:STAT ON").ok, "PWM SCPI set");
        check(st.gen.modMode == "pwm" && std::fabs(st.gen.pwmDevDuty - 0.25) < 1e-6, "PWM dev=25%");

        check(scpi.execute("SOUR1:FUNC SIN;SOUR1:FREQ:STAR 200;SOUR1:FREQ:STOP 2000;SOUR1:SWE:SPAC LOG;SOUR1:SWE:TIME 0.01;SOUR1:SWE:STAT ON").ok, "LOG Sweep SCPI set");
        check(st.gen.sweepOn && st.gen.sweepLog && std::fabs(st.gen.sweepStopHz - 2000.0) < 1e-6, "Sweep LOG state active");
        auto outSw = solveBench(st);
        check(outSw.ok && outSw.ch1Acq.stats.vpp > 3.0, "Log sweep solves cleanly");

        // Burst: 3 cycles at 1 kHz (3 ms active) inside 10 ms period -> silent after 3 ms
        check(scpi.execute("SOUR1:SWE:STAT OFF;SOUR1:FREQ 1000;SOUR1:VOLT 4.0;SOUR1:BURS:NCYC 3;SOUR1:BURS:INT:PER 0.01;SOUR1:BURS:MODE GAT;SOUR1:BURS:STAT ON;TRIG1:SOUR BUS").ok, "Burst SCPI set");
        check(scpi.execute("SOUR1:BURS:MODE?").reply == "GAT" && st.gen.burstMode == "GAT", "BURSt:MODE persists GAT in GenState");
        check(scpi.execute("SOUR1:BURS:MODE TRIG").ok && scpi.execute("SOUR1:BURS:MODE?").reply == "TRIG", "BURSt:MODE switches back to TRIG");
        Element el;
        el.id = "V_BURST";
        el.kind = Element::Kind::VSource;
        el.source.type = SourceDesc::Type::Sine;
        el.source.freq = 1000.0;
        el.source.vpp = 4.0;
        el.source.burstOn = true;
        el.source.burstCycles = 3;
        el.source.burstPeriodS = 0.01;
        check(std::fabs(sourceValue(el, 0.00025) - 2.0) < 1e-6, "Burst active peak during cycle 1");
        check(std::fabs(sourceValue(el, 0.0055)) < 1e-9, "Burst silent during idle gate [3 ms .. 10 ms)");
        check(std::fabs(sourceValue(el, 0.01025) - 2.0) < 1e-6, "Burst re-triggers cleanly on next period");
    }

    // 4. Negative tests: invalid header, out-of-range amplitude, invalid boolean, error queue FIFO
    {
        auto st = makeHdgLoadBench();
        HdgScpi scpi(st);
        check(scpi.execute("SYST:ERR?").reply == "0,\"No error\"", "Empty HDG error queue returns 0,No error");

        auto bad1 = scpi.execute("SOUR1:BOGUS 123");
        check(!bad1.ok && scpi.hasErrors(), "Undefined header rejected and queued");
        auto bad2 = scpi.execute("SOUR1:VOLT 999");
        check(!bad2.ok, "Out-of-range voltage 999 Vpp rejected");
        auto bad3 = scpi.execute("OUTP1 MAYBE");
        check(!bad3.ok, "Invalid boolean rejected");

        auto e1 = scpi.execute("SYST:ERR?");
        auto e2 = scpi.execute("SYST:ERR?");
        auto e3 = scpi.execute("SYST:ERR?");
        auto e4 = scpi.execute("SYST:ERR?");
        check(e1.reply.find("-113") != std::string::npos, "Error 1 is -113 Undefined header");
        check(e2.reply.find("-222") != std::string::npos, "Error 2 is -222 Data out of range");
        check(e3.reply.find("-104") != std::string::npos, "Error 3 is -104 Data type error");
        check(e4.reply == "0,\"No error\"", "Error queue drains back to 0,No error");
    }

    std::cout << "HDG SCPI + MOD/SWEEP/BURST Tests: " << g_pass << " passed, " << g_fail << " failed.\n";
    return g_fail == 0 ? 0 : 1;
}
