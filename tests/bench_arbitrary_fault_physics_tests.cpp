#include "lab_circuit.h"

#include <cmath>
#include <cstdio>
#include <iostream>
#include <string>

namespace {

int gPass = 0;
int gFail = 0;

void check(bool cond, const char* msg) {
    if (cond) {
        ++gPass;
    } else {
        ++gFail;
        std::cerr << "[FAIL] " << msg << "\n";
    }
}

} // namespace

int main() {
    using namespace lab;

    // 1. Resistor divider (R1=100 Ohm, R2=100 Ohm, 10V) -> cold solder (+47 Ohm), solder bridge (0.08 Ohm), burned (open)
    LabBenchState st = makePresetBench(0);
    st.comps[0].nominal = st.comps[0].actual = 100.0;
    st.comps[1].nominal = st.comps[1].actual = 100.0;
    st.psu.voltage = 10.0;
    st.psu.ilimit = 1.0;
    st.dmm.probeR.clear();
    st.dmm.probeB.clear();
    st.scope.probe1 = "off";

    const auto base = solveBench(st);
    check(base.ok && std::fabs(base.nodeMidVoltage - 5.0) < 0.02, "Healthy 100/100 divider Vmid ~5.0V");

    // Cold solder on R1 adds +47 Ohm -> Vmid = 10 * 100 / (147 + 100) = 4.0486 V
    st.comps[0].failure = "fault_cold_solder";
    const auto cold = solveBench(st);
    check(cold.ok && std::fabs(cold.nodeMidVoltage - 4.0486) < 0.05,
          "fault_cold_solder adds +47 Ohm contact resistance -> Vmid ~4.05V");

    // Solder bridge on R1 shorts R1 (0.08 Ohm) -> Vmid ~ 9.99V
    st.comps[0].failure = "fault_solder_bridge";
    const auto bridge = solveBench(st);
    check(bridge.ok && bridge.nodeMidVoltage > 9.8,
          "fault_solder_bridge shorts R1 (0.08 Ohm) -> Vmid ~10.0V");

    // Burned resistor on R1 -> open circuit -> Vmid ~ 0V
    st.comps[0].failure = "fault_resistor_burned";
    const auto burned = solveBench(st);
    check(burned.ok && std::fabs(burned.nodeMidVoltage) < 0.02,
          "fault_resistor_burned opens R1 -> Vmid ~0.0V");

    // ESD leakage (2.2 kOhm parallel across R2)
    st.comps[0].failure.clear();
    st.comps[1].failure = "fault_esd_damage";
    const auto esd = solveBench(st);
    // R2 || 2200 = 95.65 Ohm -> Vmid = 10 * 95.65 / 195.65 = 4.889 V
    check(esd.ok && esd.nodeMidVoltage < base.nodeMidVoltage - 0.05 && esd.nodeMidVoltage > 4.7,
          "fault_esd_damage adds 2.2 kOhm leakage path");

    // 2. Capacitor leakage & high-ESR fault on RC divider (1k + 1uF to GND, DC 10V)
    LabBenchState capSt = makePresetBench(0);
    capSt.comps[0].nominal = capSt.comps[0].actual = 1000.0;
    capSt.comps[1].kind = "C";
    capSt.comps[1].nominal = capSt.comps[1].actual = 1e-6;
    capSt.comps[1].esr = 0.2;
    capSt.psu.voltage = 10.0;
    capSt.dmm.probeR.clear();
    capSt.dmm.probeB.clear();
    capSt.scope.probe1 = "off";

    const auto capHealthy = solveBench(capSt);
    check(capHealthy.ok && capHealthy.nodeMidVoltage > 9.8,
          "Healthy capacitor blocks DC -> Vmid ~10.0V");

    capSt.comps[1].failure = "fault_capacitor_damaged";
    const auto capFault = solveBench(capSt);
    // 500 Ohm parallel leakage with 1000 Ohm top resistor -> Vmid = 10 * 500 / 1500 = 3.333 V
    check(capFault.ok && std::fabs(capFault.nodeMidVoltage - 3.333) < 0.08,
          "fault_capacitor_damaged 500 Ohm leakage pulls DC node to ~3.33V");

    // JSON persistence roundtrip preserves arbitrary fault string
    const std::string json = benchStateToJson(capSt);
    const auto restored = parseBenchStateJson(json);
    check(restored.has_value() && restored->comps[1].failure == "fault_capacitor_damaged",
          "JSON save/load preserves fault_capacitor_damaged");

    // Repair restores healthy capacitor behavior
    check(repairComponent(capSt, capSt.comps[1].id), "repairComponent clears arbitrary fault");
    const auto capRepaired = solveBench(capSt);
    check(capRepaired.ok && std::fabs(capRepaired.nodeMidVoltage - capHealthy.nodeMidVoltage) < 1e-3,
          "Repaired capacitor restores exact DC blocking voltage");

    // Individual/bulk actions share the Real-mode interlock. Neither can
    // consume an explicit resoldering job; both meters have their own rules.
    for (int source = 0; source < 3; ++source) {
        auto trial = st;
        trial.opMode = 0;
        trial.psu.on = source == 0;
        trial.genPower = true;
        trial.gen.on = source == 1;
        trial.gen2.on = source == 2;
        trial.comps[0].failure = "fault_cold_solder";
        trial.comps[1].failure = "fault_resistor_burned";
        const auto before = benchStateToJson(trial);
        check(!canRepairBoardFaults(trial) && !repairComponent(trial, trial.comps[1].id)
              && repairAllFaults(trial) == 0 && benchStateToJson(trial) == before,
              "Real: no board repair while PSU / GEN1 / GEN2 active");
        trial.dmm.fuseOpen = true;
        trial.dmm2.installed = trial.dmm2.fuseOpen = true;
        trial.dmm2.probeR = "H:0:1";
        check(repairAllFaults(trial) == 1 && !trial.dmm.fuseOpen && trial.dmm2.fuseOpen
              && trial.comps[1].failure == "fault_resistor_burned",
              "Only detached primary meter can be repaired on live bench");
        trial.dmm2.probeR.clear();
        trial.psu.on = trial.genPower = false;
        check(canRepairBoardFaults(trial) && repairAllFaults(trial) == 2
              && !trial.dmm2.fuseOpen && trial.comps[1].failure.empty()
              && !repairComponent(trial, trial.comps[0].id)
              && trial.comps[0].failure == "fault_cold_solder" && repairAllFaults(trial) == 0,
              "Detached second meter and board repair preserve explicit cold joint");
    }

    // 3. AC Sweep reflects capacitor leakage fault cleanly on Preset 1 (RC 10k / 100uF, probing C1 output tip1)
    LabBenchState acSt = makePresetBench(1);
    const auto acHealthy = solveBenchAC(acSt, 0.01, 100.0, 10, acSt.scope.tip1);
    check(acHealthy.ok && !acHealthy.points.empty(), "Healthy RC AC sweep ok");
    for (auto& c : acSt.comps) {
        if (c.kind == "C" || c.kind == "CP") c.failure = "fault_capacitor_damaged";
    }
    const auto acLeaky = solveBenchAC(acSt, 0.01, 100.0, 10, acSt.scope.tip1);
    check(acLeaky.ok && !acLeaky.points.empty(), "Faulted RC AC sweep ok");
    check(acLeaky.points.front().magDb < acHealthy.points.front().magDb - 10.0,
          "Leaky 500 Ohm capacitor drops 10k RC passband gain by > 10 dB in AC sweep");

    std::printf("PASS bench_arbitrary_fault_physics_tests: %d/%d checks\n", gPass, gPass + gFail);
    return gFail == 0 ? 0 : 1;
}
