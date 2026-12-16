#include "instruments/gdm8341/GdmScpi.h"
#include "lab_circuit.h"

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

// 10 V PSU -> R1 (10 kOhm) -> mid -> R2 (10 kOhm) -> GND (nominal 5.0 V unloaded,
// loaded by GDM-8341 10 MOhm input impedance => 4.9975 V!)
static lab::LabBenchState makeDividerBench() {
    lab::LabBenchState st;
    st.presetId = 0;
    st.psu.on = true;
    st.psu.ch1On = true;
    st.psu.voltage = 10.0;
    st.psu.ilimit = 0.5;
    st.gen.on = false;

    lab::BenchComp r1;
    r1.id = "R1"; r1.kind = "R"; r1.a = "H:4:10"; r1.b = "H:4:20";
    r1.nominal = 10000.0; r1.actual = 10000.0;
    lab::BenchComp r2;
    r2.id = "R2"; r2.kind = "R"; r2.a = "H:3:20"; r2.b = "H:3:30";
    r2.nominal = 10000.0; r2.actual = 10000.0;
    st.comps = {r1, r2};

    st.wires = {
        {"W1", "PSU_CH1_POS", "H:1:10", 0},
        {"W2", "PSU_CH1_NEG", "H:1:30", 1},
    };
    st.dmm.mode = "DCV";
    st.dmm.probeR = "H:2:20";
    st.dmm.probeB = "H:2:30";
    return st;
}

int main() {
    using namespace lab;
    using namespace lab::gdm8341;

    std::cout << "=== GW Instek GDM-8341 Full SCPI Tests ===\n";

    // 1. IEEE 488.2 + CONFigure + READ? real physical 10 MOhm measurement
    {
        auto st = makeDividerBench();
        GdmScpi scpi(st);
        auto idn = scpi.execute("*IDN?");
        check(idn.ok && idn.reply.find("GWInstek,GDM8341") != std::string::npos, "GDM *IDN? identifies GWInstek GDM8341");

        auto cfg = scpi.execute("CONFigure:VOLTage:DC 50;SENSe:DETector:RATE S");
        check(cfg.ok && st.dmm.mode == "DCV" && std::fabs(st.dmm.manualFullScale - 50.0) < 1e-6 && scpi.rate() == 'S',
              "CONFigure:VOLTage:DC 50 + RATE S");

        auto rd = scpi.execute("READ?");
        check(rd.ok && rd.measured, "READ? succeeds");
        const double vMeas = std::stod(rd.reply);
        // 10 V * (10k || 10M) / (10k + (10k || 10M)) = 4.997501 V (includes real 10 MOhm loading!)
        check(std::fabs(vMeas - 4.9975) < 0.01,
              "GDM READ? measures physically loaded divider ~4.9975 V (got " + std::to_string(vMeas) + ")");

        auto fet = scpi.execute("FETCh?");
        check(fet.ok && std::fabs(std::stod(fet.reply) - vMeas) < 1e-6, "FETCh? returns cached last measurement");
    }

    // 2. Resistance measurement on passive 4.7 kOhm resistor (PSU off)
    {
        LabBenchState st;
        st.psu.on = false;
        st.gen.on = false;
        BenchComp r;
        r.id = "R1"; r.kind = "R"; r.a = "H:4:10"; r.b = "H:4:20";
        r.nominal = 4700.0; r.actual = 4700.0;
        st.comps = {r};
        st.dmm.probeR = "H:1:10";
        st.dmm.probeB = "H:1:20";

        GdmScpi scpi(st);
        auto meas = scpi.execute("MEASure:RESistance?");
        check(meas.ok && meas.measured, "MEASure:RESistance? succeeds");
        const double ohms = std::stod(meas.reply);
        check(std::fabs(ohms - 4700.0) < 50.0,
              "MEASure:RESistance? measures 4700 Ohm (got " + std::to_string(ohms) + ")");
    }

    // 3. CALCulate functions: NULL/REL, DBM, COMP, MINMAX
    {
        auto st = makeDividerBench();
        GdmScpi scpi(st);
        check(scpi.execute("CALC:FUNC NULL;CALC:NULL:OFFS 5.0;CALC:STAT ON").ok, "CALC NULL configured");
        auto relR = scpi.execute("READ?");
        check(relR.ok && std::fabs(std::stod(relR.reply)) < 0.01, "NULL offset subtracts 5.0 V reference");

        check(scpi.execute("CALC:FUNC DBM;CALC:DBM:REF 600;CALC:STAT ON").ok, "CALC DBM 600 Ohm configured");
        auto dbmR = scpi.execute("READ?");
        // 5 V across 600 Ohm => 41.6 mW => +16.2 dBm
        const double dbm = std::stod(dbmR.reply);
        check(dbmR.ok && dbm > 15.0 && dbm < 17.5, "DBM calculation ~+16.2 dBm (got " + std::to_string(dbm) + ")");

        check(scpi.execute("CALC:FUNC COMP;CALC:LIM:LOW 4.5;CALC:LIM:UPP 5.5;CALC:STAT ON;READ?").ok, "CALC COMP run");
        check(scpi.execute("CALC:COMP:RES?").reply == "PASS", "COMP returns PASS inside [4.5, 5.5]");
        check(scpi.execute("CALC:LIM:LOW 6.0;CALC:COMP:RES?").reply == "LOW", "COMP returns LOW below 6.0");

        check(scpi.execute("CALC:FUNC MINMAX;CALC:STAT ON;READ?").ok, "CALC MINMAX run");
        auto mn = scpi.execute("CALC:AVER:MIN?");
        auto mx = scpi.execute("CALC:AVER:MAX?");
        check(mn.ok && mx.ok && std::fabs(std::stod(mn.reply) - 4.9975) < 0.02, "MINMAX records reading");
    }

    // 4. Negative tests: blown mA fuse / jack mismatch returns OL (+9.900000E+37), bad commands queue SCPI errors
    {
        auto st = makeDividerBench();
        st.dmm.lowJack = true;
        st.dmm.fuseOpen = true;
        GdmScpi scpi(st);
        auto currOl = scpi.execute("MEASure:CURRent:DC?");
        check(currOl.ok && currOl.reply.find("9.900000E+37") != std::string::npos,
              "Blown mA fuse returns IEEE SCPI overload +9.900000E+37");

        auto bad1 = scpi.execute("CONF:BOGUS");
        auto bad2 = scpi.execute("SENS:DET:RATE X");
        auto bad3 = scpi.execute("CALC:DBM:REF 0");
        check(!bad1.ok && !bad2.ok && !bad3.ok && scpi.hasErrors(), "Invalid GDM commands rejected and queued");
        check(scpi.execute("SYST:ERR?").reply.find("-113") != std::string::npos, "Error 1 is -113");
        check(scpi.execute("SYST:ERR?").reply.find("-224") != std::string::npos, "Error 2 is -224");
        check(scpi.execute("SYST:ERR?").reply.find("-222") != std::string::npos, "Error 3 is -222");
        check(scpi.execute("SYST:ERR?").reply == "+0,\"No error\"", "GDM error queue drains cleanly");
    }

    // 5. Persistence of SENSe:DETector:RATE in DmmState and bench JSON round-trip
    {
        auto st = makeDividerBench();
        GdmScpi scpi(st);
        check(scpi.execute("SENS:DET:RATE F").ok && st.dmm.detRate == 'F' && scpi.execute("SENS:DET:RATE?").reply == "F",
              "SENSe:DETector:RATE persists F in DmmState");
        const auto json = benchStateToJson(st);
        auto parsed = parseBenchStateJson(json);
        check(parsed.has_value() && parsed->dmm.detRate == 'F', "DmmState::detRate survives bench JSON round-trip");
        if (parsed) {
            GdmScpi scpi2(*parsed);
            check(scpi2.execute("SENS:DET:RATE?").reply == "F", "New GdmScpi reads persisted detRate=F from DmmState");
        }
    }

    std::cout << "GDM-8341 SCPI Tests: " << g_pass << " passed, " << g_fail << " failed.\n";
    return g_fail == 0 ? 0 : 1;
}
