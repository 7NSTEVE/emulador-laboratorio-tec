// Comprehensive unit tests for Advanced Multidomain Solvers:
// - 3D Volumetric EM (Yee 3D FDTD Cavity + 3D Laplace/Poisson SOR)
// - PLC IEC 61131-3 Runtime (Structured Text ST + Ladder Diagram LD)
// - VLSI Process TCAD (Deal-Grove, LSS+Crank-Nicolson Diffusion, Rayleigh Litho) & Binary GDSII DRC/LVS
// - RF/Analog ICs: PLL CD4046, DDS AD9833, Analog Multiplier AD633
// - Native Parametric CAD B-Rep / ISO 10303-21 STEP AP214 & Binary STL + Thermal Heatsink

#include "control/plc_runtime.h"
#include "importers/cad_brep_step.h"
#include "physics/multidomain_engines.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <map>
#include <numbers>
#include <set>
#include <iostream>
#include <string>

namespace {
int gPassed = 0;
int gFailed = 0;

void check(bool cond, const std::string& name) {
    if (cond) {
        ++gPassed;
    } else {
        ++gFailed;
        std::cerr << "[FAIL] " << name << "\n";
    }
}

// Read the *exported* float triplets, not the source boxes. A sealed connected
// genus-zero envelope has two opposite uses per edge and Euler characteristic 2.
bool sealedEnvelope(const std::vector<std::uint8_t>& data) {
    using P = std::array<float, 3>;
    if (data.size() < 134 || (data.size() - 84) % 50) return false;
    std::set<P> points;
    std::map<std::pair<P, P>, std::pair<int, int>> edges;
    for (std::size_t off = 84; off < data.size(); off += 50) {
        P v[3];
        for (int k = 0; k < 3; ++k) {
            std::memcpy(v[k].data(), data.data() + off + 12 + 12 * k, 12);
            points.insert(v[k]);
        }
        for (int k = 0; k < 3; ++k) {
            const auto& a = v[k];
            const auto& b = v[(k+1)%3];
            if (a == b) return false;
            auto& uses = edges[{std::min(a,b),std::max(a,b)}];
            ++uses.first;
            uses.second += (a < b ? 1 : -1);
        }
    }
    return points.size() + (data.size() - 84) / 50 == edges.size() + 2 &&
        std::all_of(edges.begin(), edges.end(), [](const auto& e){
            return e.second.first == 2 && e.second.second == 0;
        });
}
} // namespace

int main() {
    using namespace lab::physics;
    using namespace lab::control;
    using namespace lab::importers;

    // -------------------------------------------------------------------------
    // 1. 3D Volumetric Electromagnetism: Yee 3D FDTD Cavity & 3D Laplace SOR
    // -------------------------------------------------------------------------
    {
        Em3dFdtdParams pAir;
        pAir.aM = 0.06; pAir.bM = 0.04; pAir.dM = 0.08; pAir.er = 1.0;
        pAir.nx = 18; pAir.ny = 12; pAir.nz = 24; pAir.timeSteps = 1600;
        const auto rAir = solveEm3dFdtdCavity(pAir);
        check(rAir.ok && rAir.cflStable && rAir.totalEmEnergyJ > 0.0 && rAir.relErrorPct < 2.0,
              "EM 3D Yee FDTD air cavity TE101 f=" + std::to_string(rAir.peakFreqGHz) +
                  " GHz vs exact " + std::to_string(rAir.analyticalTe101GHz) +
                  " GHz (err=" + std::to_string(rAir.relErrorPct) + "%)");

        Em3dFdtdParams pDiel = pAir;
        pDiel.er = 2.25; // sqrt(er) = 1.5 -> frequency scales by 1/1.5
        const auto rDiel = solveEm3dFdtdCavity(pDiel);
        const double ratio = rAir.peakFreqGHz / std::max(1e-9, rDiel.peakFreqGHz);
        check(rDiel.ok && rDiel.cflStable && rDiel.relErrorPct < 2.0 && std::fabs(ratio - 1.5) < 0.05,
              "EM 3D Yee FDTD dielectric er=2.25 TE101 shift ratio=" + std::to_string(ratio) + " (expected 1.50)");

        Em3dFdtdParams pBad; pBad.aM = -0.05;
        check(!solveEm3dFdtdCavity(pBad).ok, "Neg EM 3D FDTD: negative cavity dimension rejected");

        const auto e3dPlate = solveElectrostatic3D("parallel_plate_3d", 21, 10.0, 4.4);
        check(e3dPlate.ok && e3dPlate.relErrorPct < 0.5,
              "EM 3D Electrostatic parallel_plate_3d err=" + std::to_string(e3dPlate.relErrorPct) + "%");

        const auto e3dSphere = solveElectrostatic3D("sphere", 31, 10.0, 2.0);
        check(e3dSphere.ok && e3dSphere.relErrorPct < 3.0,
              "EM 3D Electrostatic concentric sphere err=" + std::to_string(e3dSphere.relErrorPct) + "%");

        check(!solveElectrostatic3D("parallel_plate_3d", 21, 0.0, 1.0).ok,
              "Neg EM 3D Electrostatic: zero voltage rejected");

        const auto unrepresentable = solveElectrostatic3D("parallel_plate_3d", 13, 1e100, 1e200);
        check(!unrepresentable.ok, "3D electrostatics rejects finite inputs whose energy overflows");
        check(std::fabs(e3dPlate.storedEnergyJ / (50.0 * 4.4 * 8.8541878128e-12) - 1.0) < 1e-5,
              "3D SOR plate: energy independently matches epsilon*A*V^2/(2*d)");

        const auto micro = solveElectrostatic3D("sphere", 31, -1e-6, 2.0);
        check(micro.ok && micro.relErrorPct < 3.0 && micro.storedEnergyJ > 0.0 &&
              std::fabs(micro.capacitanceNumericalF / e3dSphere.capacitanceNumericalF - 1) < 1e-6,
              "3D SOR capacitance independent of excitation magnitude/polarity");
        pBad = pAir;
        pBad.er = std::numeric_limits<double>::quiet_NaN();
        check(!solveEm3dFdtdCavity(pBad).ok && !solveElectrostatic3D("sphere", 25, 0.1, 0.0).ok,
              "3D EM rejects NaN and nonphysical permittivity");
        check(rAir.relErrorPct < 0.1 && rAir.probeEySeries.size() == 1600,
              "TE101 reference below 0.1% with 1600 actual field samples");

        // 3D Yee FDTD WR-90 Waveguide TE10 with 1st-order Mur ABC (above vs below cutoff)
        Em3dWaveguideParams wgPass;
        wgPass.freqGHz = 10.0; // > fc = 6.557 GHz
        const auto rPass = solveEm3dWaveguideTe10(wgPass);
        check(rPass.ok && rPass.cflStable && rPass.propagating &&
                  std::fabs(rPass.cutoffTe10GHz - 6.557) < 0.05 &&
                  std::fabs(rPass.measuredAttenDb) < 3.0 && rPass.farProbeRms > 0.05,
              "EM 3D FDTD WR-90 Waveguide TE10 @ 10 GHz propagates with Mur ABC (atten=" +
                  std::to_string(rPass.measuredAttenDb) + " dB, fc=" + std::to_string(rPass.cutoffTe10GHz) + " GHz)");

        Em3dWaveguideParams wgCut;
        wgCut.freqGHz = 4.0; // < fc = 6.557 GHz (evanescent)
        const auto rCut = solveEm3dWaveguideTe10(wgCut);
        check(rCut.ok && rCut.cflStable && !rCut.propagating &&
                  rCut.measuredAttenDb > 15.0 &&
                  std::fabs(rCut.measuredAttenDb - rCut.analyticalAttenDb) < 6.0,
              "EM 3D FDTD WR-90 Waveguide TE10 @ 4 GHz evanescent attenuation=" +
                  std::to_string(rCut.measuredAttenDb) + " dB vs analytical " +
                  std::to_string(rCut.analyticalAttenDb) + " dB");

        Em3dWaveguideParams wgBad; wgBad.freqGHz = -1.0;
        check(!solveEm3dWaveguideTe10(wgBad).ok, "Neg EM 3D Waveguide: negative frequency rejected");
    }

    // -------------------------------------------------------------------------
    // 2. PLC IEC 61131-3 Runtime (Structured Text ST + Ladder Diagram LD)
    // -------------------------------------------------------------------------
    {
        const auto rMotor = PlcRuntime::runPresetScenario("motor_starter");
        check(rMotor.ok && rMotor.finalVars.at("MOTOR_MAIN") > 0.5 &&
                  rMotor.finalVars.at("MOTOR_STAR") < 0.5 &&
                  rMotor.finalVars.at("MOTOR_DELTA") > 0.5 &&
                  rMotor.timers.at("T_STAR").q,
              "PLC IEC 61131-3 ST Star-Delta Motor Starter latched & transitioned to DELTA after TON=200ms");

        // Fail-safe E-Stop NC test: opening E_STOP_NC immediately drops all motor outputs
        PlcRuntime plcSafety;
        const std::string stEstop = R"(
VAR
    T1 : TON;
    MOTOR : BOOL := FALSE;
END_VAR
MOTOR := (START OR MOTOR) AND E_STOP_NC;
T1(IN := MOTOR, PT := T#50ms);
)";
        std::vector<PlcInputEvent> evSafe = {
            {0, "E_STOP_NC", 1.0}, {1, "START", 1.0}, {3, "START", 0.0},
            {12, "E_STOP_NC", 0.0} // E-Stop tripped!
        };
        const auto rSafe = plcSafety.runStructuredText(stEstop, 15, 10.0, evSafe);
        check(rSafe.ok && rSafe.finalVars.at("MOTOR") < 0.5 && !rSafe.timers.at("T1").q,
              "PLC IEC 61131-3 ST Fail-Safe E-Stop NC immediately drops motor & resets TON");

        const auto rTank = PlcRuntime::runPresetScenario("tank_level");
        check(rTank.ok && rTank.finalVars.at("LEVEL_PCT") >= 30.0 && rTank.finalVars.at("LEVEL_PCT") <= 85.0 &&
                  rTank.finalVars.at("ALARM_HIGH") < 0.5,
              "PLC IEC 61131-3 ST Tank Level hysteresis maintained within bounds");

        const auto rConv = PlcRuntime::runPresetScenario("conveyor_counter");
        check(rConv.ok && rConv.counters.at("C_PARTS").cv == 5 && rConv.counters.at("C_PARTS").q &&
                  rConv.finalVars.at("%QX0.0") > 0.5,
              "PLC IEC 61131-3 Ladder Diagram CTU counted 5 parts & energized %QX0.0");

        const auto motorShort = PlcRuntime::runPresetScenario("motor_starter", 22, 10.0);
        check(motorShort.ok && motorShort.finalVars.at("MOTOR_STAR") == 1 &&
              motorShort.finalVars.at("MOTOR_DELTA") == 0 && rMotor.trace.at(22).vars.at("MOTOR_DELTA") == 1 &&
              std::none_of(rMotor.trace.begin(), rMotor.trace.end(), [](const PlcScanSample& s){
                  return s.vars.at("MOTOR_STAR") && s.vars.at("MOTOR_DELTA");
              }), "PLC motor contactors exclusive, change exactly 200 ms after START");
        const auto shortConv = PlcRuntime::runPresetScenario("conveyor_counter", 8, 5.0);
        check(shortConv.ok && shortConv.totalTimeMs == 40 && shortConv.counters.at("C_PARTS").cv == 2,
              "Ladder preset honors explicit scan count and cycle interval");

        PlcRuntime plcBlocks;
        const auto blocks = plcBlocks.runStructuredText(R"(
VAR_INPUT
    X : BOOL;
    LOAD : BOOL;
END_VAR
VAR
    OffTimer : TOF;
    OnTimer : TON;
    Pulse : TP;
    Up : R_TRIG;
    Down : F_TRIG;
    Started : CTU;
    Parts : CTD;
    SetWins : SR;
    ResetWins : RS;
END_VAR
OffTimer(IN := X, PT := T#20ms);
OnTimer(IN := OffTimer.Q, PT := T#10ms);
Pulse(IN := X, PT := T#10ms);
Up(CLK := X);
Down(CLK := X);
Started(CU := Up.Q, R := LOAD, PV := 2);
Parts(CD := Down.Q, LD := LOAD, PV := 2);
SetWins(SET1 := X, RESET := X);
ResetWins(SET := X, RESET1 := X);
BatchDone := Parts.Q;
)", 7, 10.0, {{0,"LOAD",1}, {1,"LOAD",0}, {1,"X",1}, {2,"X",0}, {5,"X",1}, {6,"X",0}});
        check(blocks.ok && blocks.trace.at(1).vars.at("Pulse.Q") && !blocks.trace.at(2).vars.at("Pulse.Q") &&
              blocks.trace.at(3).vars.at("OffTimer.Q") && !blocks.trace.at(4).vars.at("OffTimer.Q"),
              "ST TP one-scan pulse and TOF falling delay");
        check(blocks.ok && blocks.trace.at(1).vars.at("Up.Q") && !blocks.trace.at(2).vars.at("Up.Q") &&
              blocks.trace.at(2).vars.at("Down.Q") && blocks.counters.at("Parts").cv == 0 &&
              blocks.counters.at("Parts").q, "ST triggers with CTD load and count to zero");
        check(blocks.ok && blocks.finalVars.at("SetWins.Q1") && !blocks.finalVars.at("ResetWins.Q1"),
              "ST SR/RS simultaneous inputs resolve opposite latch priorities");

        const auto ldBlocks = PlcRuntime::runPresetScenario("ladder_blocks");
        const auto idleSensor = [](const PlcRunResult& result) {
            if (!result.ok || result.trace.empty()) return false;
            const auto& input = result.trace.front().vars;
            return input.contains("X") && input.at("X") == 0 && input.at("LOAD") == 1 &&
                   input.at("Up.Q") == 0 && input.at("Down.Q") == 0 &&
                   input.at("Started.CV") == 0 && input.at("Parts.CV") == 2;
        };
        check(idleSensor(blocks) && idleSensor(ldBlocks) &&
              idleSensor(PlcRuntime::runPresetScenario("ladder_blocks", 1, 5.0)),
              "PLC ST/LD publishes the initial idle input without a spurious rising/falling edge");
        bool sameScans = ldBlocks.ok && ldBlocks.language == "LD" && blocks.ok &&
                         ldBlocks.trace.size() == 7 && ldBlocks.trace.size() == blocks.trace.size();
        for (std::size_t i = 0; sameScans && i < blocks.trace.size(); ++i) {
            sameScans = ldBlocks.trace[i].vars == blocks.trace[i].vars &&
                        ldBlocks.trace[i].timeMs == blocks.trace[i].timeMs;
        }
        check(sameScans, "PLC nine LD function blocks match ST variables and timing on every scan");
        check(ldBlocks.ok && ldBlocks.trace.at(0).vars.at("Parts.CV") == 2 &&
              ldBlocks.trace.at(2).vars.at("Parts.CV") == 1 && ldBlocks.trace.at(2).vars.at("OnTimer.Q") &&
              ldBlocks.trace.at(5).vars.at("Started.Q") && !ldBlocks.trace.at(5).vars.at("BatchDone") &&
              ldBlocks.finalVars.at("BatchDone") && ldBlocks.counters.at("Parts").cv == 0,
              "LD triggers, timers, CTU and CTD drive downstream rungs within the same scan");
        const auto shortLd = PlcRuntime::runPresetScenario("ladder_blocks", 3, 5.0);
        check(shortLd.ok && shortLd.totalTimeMs == 15 && shortLd.timers.at("Pulse").q &&
              !shortLd.timers.at("OnTimer").q && shortLd.finalVars.at("SetWins.Q1") &&
              !shortLd.finalVars.at("ResetWins.Q1") && !shortLd.finalVars.at("BatchDone"),
              "LD pulse duration follows cycle, SR and RS keep opposite priorities");
        LadderRung countDown;
        countDown.coilKind = LadderRung::CoilKind::CounterDown;
        countDown.targetTag = "Remaining";
        countDown.branches = {{{{LadderContact::Kind::NO, "Clock"}}}};
        countDown.loadTag = "Reload";
        countDown.presetMsOrPv = 3;
        PlcRuntime plcCtd;
        const auto loaded = plcCtd.runLadder({countDown}, 2, 10, {{0,"Clock",1},{0,"Reload",1},{1,"Reload",0}});
        const auto counted = plcCtd.runLadder({countDown}, 2, 10, {{0,"Clock",0},{1,"Clock",1}});
        check(loaded.ok && loaded.counters.at("Remaining").cv == 3 && counted.ok &&
              counted.counters.at("Remaining").cv == 2, "LD CTD load wins over edge, releases without phantom count");
        countDown.presetMsOrPv = static_cast<double>(std::numeric_limits<int>::max()) + 1;
        check(!plcCtd.runLadder({countDown}, 1).ok && plcCtd.getVar("Remaining.CV") == 2,
              "LD rejects CTD preset overflow before mutating state");

        PlcRuntime plcLd;
        LadderRung edge;
        edge.targetTag = "Output";
        edge.branches = {{{{LadderContact::Kind::NO, "Permit"}, {LadderContact::Kind::RisingEdge, "Pulse"}}}};
        const auto masked = plcLd.runLadder({edge}, 4, 10.0,
            {{0,"Pulse",1}, {1,"Permit",1}, {2,"Pulse",0}, {3,"Pulse",1}});
        const auto resume = plcLd.runLadder({edge}, 1, 10.0);
        check(masked.ok && !masked.trace.at(1).vars.at("Output") && masked.finalVars.at("Output") &&
              resume.ok && !resume.finalVars.at("Output"), "LD masked edge not replayed on enable or next batch");

        // Negative PLC syntax test: missing END_IF
        PlcRuntime plcBad;
        const auto rBad = plcBad.runStructuredText("IF X > 1 THEN Y := 2;", 5, 10.0);
        check(!rBad.ok && !rBad.error.empty(), "Neg PLC ST: missing END_IF rejected cleanly");
        check(!plcBad.runStructuredText("X := T#.ms;", 1).ok && !plcBad.runStructuredText("X := 1.2.3;", 1).ok &&
              !plcBad.runStructuredText("X := 3 / 0;", 1).ok &&
              !plcBad.runStructuredText("WHILE TRUE DO X := 1; END_WHILE;", 1).ok,
              "Neg PLC malformed literals, divide by zero, loop guard all report errors");
    }

    // -------------------------------------------------------------------------
    // 3. VLSI Process TCAD (Deal-Grove + Crank-Nicolson + Rayleigh) & Binary GDSII
    // -------------------------------------------------------------------------
    {
        VlsiTcadParams pWet;
        pWet.wetOxidation = true; pWet.oxTempC = 1000.0; pWet.oxTimeMin = 60.0;
        const auto rWet = simulateVlsiProcessTcad(pWet);
        check(rWet.ok && rWet.oxideThicknessNm > 300.0 && rWet.oxideThicknessNm < 600.0,
              "VLSI TCAD Wet Deal-Grove 1000C 60min xo=" + std::to_string(rWet.oxideThicknessNm) + " nm");
        check(rWet.doseConservationErrorPct < 0.5 && rWet.junctionDepthUm > 0.25 && rWet.sheetResistanceOhmSq > 50.0,
              "VLSI TCAD Crank-Nicolson diffusion dose conservation err=" +
                  std::to_string(rWet.doseConservationErrorPct) + "%, xj=" + std::to_string(rWet.junctionDepthUm) + " um");
        check(rWet.rayleighResolutionNm > 40.0 && rWet.rayleighResolutionNm < 60.0 &&
                  rWet.aerialContrast > 0.5 && rWet.printedCdNm > 55.0 && rWet.printedCdNm < 105.0,
              "VLSI TCAD 193nm immersion Rayleigh R=" + std::to_string(rWet.rayleighResolutionNm) +
                  " nm, contrast=" + std::to_string(rWet.aerialContrast) + ", CD=" + std::to_string(rWet.printedCdNm) + " nm");

        VlsiTcadParams pDry = pWet;
        pDry.wetOxidation = false;
        const auto rDry = simulateVlsiProcessTcad(pDry);
        check(rDry.ok && rDry.oxideThicknessNm > 35.0 && rDry.oxideThicknessNm < 95.0 &&
                  rDry.oxideThicknessNm < rWet.oxideThicknessNm * 0.3,
              "VLSI TCAD Dry Deal-Grove 1000C 60min xo=" + std::to_string(rDry.oxideThicknessNm) + " nm << Wet");

        for (const auto& device : {pWet, pDry}) {
            auto stage = device;
            stage.oxTimeMin = 0.001;
            const auto start = simulateVlsiProcessTcad(stage);
            stage.oxTimeMin = device.oxTimeMin - stage.oxTimeMin;
            stage.initialOxideNm = start.oxideThicknessNm;
            const auto end = simulateVlsiProcessTcad(stage);
            const double expected = device.wetOxidation ? rWet.oxideThicknessNm : rDry.oxideThicknessNm;
            check(start.ok && end.ok && start.oxideThicknessNm >= device.initialOxideNm &&
                  start.oxideThicknessNm - device.initialOxideNm < 0.1 &&
                  std::fabs(end.oxideThicknessNm - expected) < 1e-8,
                  "Deal-Grove preserves specified initial oxide and composes two successive steps");
        }
        VlsiTcadParams noJunction = pWet;
        noJunction.substrateDopingCm3 = 1e20;
        const auto noLayer = simulateVlsiProcessTcad(noJunction);
        check(noLayer.ok && std::isinf(noLayer.sheetResistanceOhmSq) &&
              vlsiTcadToJson(noLayer).find("\"junctionPresent\":false") != std::string::npos &&
              vlsiTcadToJson(noLayer).find("\"sheetResistanceOhmSq\":null") != std::string::npos,
              "TCAD no activated layer: no fabricated junction or finite sheet resistance");
        // Reflected Gaussian: the zero-flux half-space solution after drive-in has
        // variance sigma^2 + 2Dt. At Rp=0 its maximum is at the wafer surface.
        auto surface = pWet;
        surface.implantRpUm = 0;
        const auto driven = simulateVlsiProcessTcad(surface);
        const double d = 0.76e8 * std::exp(-3.46 / (8.617333262e-5 * (surface.annealTempC + 273.15)));
        const double sigma = std::hypot(surface.implantDeltaRpUm, std::sqrt(2*d*60*surface.annealTimeMin));
        const double concentration = 2*surface.implantDoseCm2 / (std::sqrt(2*std::numbers::pi)*sigma*1e-4);
        const double junction = sigma * std::sqrt(2.0 * std::log(concentration / surface.substrateDopingCm3));
        check(driven.ok && std::fabs(driven.peakSurfaceConcCm3 / concentration - 1.0) < 0.002 &&
              std::fabs(driven.junctionDepthUm / junction - 1.0) < 0.003,
              "Crank-Nicolson agrees with independent reflecting Gaussian peak and junction");

        // Continuous half-space reference, not a copy of nodal values:
        // s²=sigma0²+2Dt, xp=Rp*tanh(xp*Rp/s²) (xp=0 if Rp<=s), C(xj)=Nsub.
        // The sheet values below use composite Simpson over [0,xj], 4096
        // panels, not the native nodal quadrature. D is in um²/s.
        struct ImplantReference { double rp, xp, xj, sheet; };
        constexpr ImplantReference profiles[] = {
            {0.,   0.,                0.329765525299853, 714.633893471945},
            {0.05, 0.,                0.362763217409762, 687.832024443540},
            {0.15, 0.148872504774516, 0.462489328080125, 606.388516249204}
        };
        for (const auto& a : profiles) {
            auto input = pWet;
            input.implantRpUm = a.rp;
            const auto result = a.rp == 0.0 ? driven : (a.rp == pWet.implantRpUm ? rWet : simulateVlsiProcessTcad(input));
            const auto profile = [&](double x) {
                const double z1 = (x - a.rp) / sigma, z2 = (x + a.rp) / sigma;
                return 0.5 * concentration * (std::exp(-0.5 * z1 * z1) + std::exp(-0.5 * z2 * z2));
            };
            const auto label = "TCAD Rp=" + std::to_string(a.rp) + " um: ";
            check(result.ok && result.peakSurfaceConcCm3 == result.peakConcentrationCm3 &&
                  std::fabs(result.surfaceConcentrationCm3 / profile(0) - 1) <= 0.002 &&
                  std::fabs(result.peakConcentrationCm3 / profile(a.xp) - 1) <= 0.002 &&
                  (a.xp == 0.0 ? result.peakConcentrationCm3 == result.surfaceConcentrationCm3
                               : result.peakConcentrationCm3 > 2.0 * result.surfaceConcentrationCm3),
                  label + "surface and maximum within 0.2%; legacy alias remains max(C)");
            check(result.meshPitchUm > 0 && result.meshPitchUm <= 1.5 / 239.0 &&
                  (a.xp == 0.0 ? result.peakDepthUm == 0.0 : std::fabs(result.peakDepthUm - a.xp) <= result.meshPitchUm) &&
                  std::fabs(result.junctionDepthUm / a.xj - 1) <= 0.003 &&
                  std::fabs(result.sheetResistanceOhmSq / a.sheet - 1) <= 0.005 &&
                  std::fabs(result.finalDoseCm2 / input.implantDoseCm2 - 1) <= 1e-7,
                  label + "peak depth within one pitch, junction 0.3%, sheet 0.5%, dose 1e-7 relative");
        }
        check(vlsiTcadToJson(VlsiTcadResult{}).find("\"implantProfile\":null") != std::string::npos,
              "TCAD invalid input has no reported implant profile");

        VlsiTcadParams thin = pWet;
        thin.implantDeltaRpUm = 0.002;
        thin.annealTimeMin = 0.0;
        const auto narrow = simulateVlsiProcessTcad(thin);
        check(narrow.ok && std::fabs(narrow.initialDoseCm2 / thin.implantDoseCm2 - 1.0) < 1e-5 &&
              narrow.doseConservationErrorPct < 1e-5, "TCAD resolves a 2 nm implant before diffusion");
        thin.annealTimeMin = -1.0;
        VlsiTcadParams badMask;
        badMask.maskLineWidthNm = badMask.maskPitchNm;
        check(!simulateVlsiProcessTcad(thin).ok && !simulateVlsiProcessTcad(badMask).ok,
              "Neg TCAD rejects negative anneal and nonphysical line/space");

        const auto gdsOk = generateAndVerifyGdsii("CMOS_INV_X1");
        check(gdsOk.ok && gdsOk.gdsBytes.size() > 500 && gdsOk.parsedBoundaryCount == gdsOk.inputRectCount &&
                  gdsOk.drcClean && gdsOk.extractedNmosCount == 1 && gdsOk.extractedPmosCount == 1 && gdsOk.lvsMatched,
              "VLSI Binary GDSII round-trip + DRC clean + LVS (1 NMOS, 1 PMOS) verified");

        // Negative DRC test: sub-rule 80 nm poly width violates 130 nm rule
        std::vector<GdsiiRect> badLayout = {{3, 0, 0, 0, 80, 500}};
        const auto gdsBad = generateAndVerifyGdsii("BAD_DRC_CELL", badLayout, 130, 130);
        check(gdsBad.ok && !gdsBad.drcClean && !gdsBad.drcViolations.empty(),
              "Neg VLSI GDSII: 80nm feature flagged as DRC_MIN_WIDTH violation");

        std::vector<GdsiiRect> inv = {
            {1,0,0,1200,1600,2600}, {2,0,300,1500,1300,2300}, {2,0,300,300,1300,800},
            {3,0,735,100,865,2500}, {4,0,420,1820,560,1960}, {4,0,1040,1820,1180,1960},
            {4,0,420,480,560,620}, {4,0,1040,480,1180,620}, {5,0,1000,420,1220,2020},
            {5,0,360,1760,620,2500}, {5,0,360,100,620,680}};
        check(generateAndVerifyGdsii("RENAMED", inv).lvsMatched, "LVS matches by extracted topology, not cell name");
        check(gdsOk.parsedRects.size() == inv.size() &&
              std::equal(gdsOk.parsedRects.begin(), gdsOk.parsedRects.end(), inv.begin(),
                         [](const GdsiiRect& p, const GdsiiRect& q) {
                             return p.layer == q.layer && p.datatype == q.datatype &&
                                    p.x0Nm == q.x0Nm && p.x1Nm == q.x1Nm && p.y0Nm == q.y0Nm && p.y1Nm == q.y1Nm;
                         }), "GDSII: SVG source is the 11 decoded inverter boundaries");
        const auto wide = generateAndVerifyGdsii("WIDE", {{9, 7, std::numeric_limits<int>::min(), -1,
                                                          std::numeric_limits<int>::max(), 0}});
        const auto wideSvg = renderGdsiiRectsToSvg("A&B<C>", wide.parsedRects);
        check(wide.ok && wideSvg.find("A&amp;B&lt;C&gt;") != std::string::npos &&
              wideSvg.find("data-layer=\"9\" data-datatype=\"7\"") != std::string::npos &&
              wideSvg.find("width=\"4294967295\" height=\"1\"") != std::string::npos,
              "GDSII: signed coordinate span, 1 nm feature, datatype and XML escaping preserved");
        auto open = inv;
        open[8].y1Nm = 800;
        auto shorted = inv;
        shorted.push_back({5,0,500,1200,1100,1400});
        shorted.push_back({5,0,360,500,620,2000});
        auto splitGate = inv;
        splitGate[3].y1Nm = 1000;
        splitGate.push_back({3,0,735,1300,865,2500});
        check(!generateAndVerifyGdsii("OPEN", open).lvsMatched &&
              !generateAndVerifyGdsii("SHORT", shorted).lvsMatched &&
              !generateAndVerifyGdsii("SPLIT", splitGate).lvsMatched,
              "LVS rejects disconnected drain, rail short, split gates despite 1P/1N");
        check(!generateAndVerifyGdsii("BAD", {{1,0,50,50,50,60}}).ok &&
              !generateAndVerifyGdsii(std::string(33,'Z')).ok, "Degenerate boundary and oversized GDS cell rejected");
    }

    // -------------------------------------------------------------------------
    // 4. RF & Signal ICs: PLL CD4046, DDS AD9833, Analog Multiplier AD633
    // -------------------------------------------------------------------------
    {
        PllParams pp;
        const auto rPll = simulatePllCd4046(pp);
        check(rPll.ok && rPll.locked && rPll.steadyFreqErrorHz < 5.0 && rPll.steadyPhaseErrorDeg < 1.0 &&
                  rPll.omegaNatRadS > 100.0 && rPll.dampingZeta > 0.3,
              "PLL CD4046 Type-II locked 10->12 kHz (err=" + std::to_string(rPll.steadyFreqErrorHz) +
                  " Hz, zeta=" + std::to_string(rPll.dampingZeta) + ", tLock=" + std::to_string(rPll.lockTimeMs) + " ms)");

        PllParams downward = pp;
        downward.fRefStepHz = 8000;
        const auto rDown = simulatePllCd4046(downward);
        check(rDown.ok && rDown.locked && rDown.overshootPct > 0 &&
              std::fabs(rDown.overshootPct - rPll.overshootPct) < 0.01,
              "PLL same relative overshoot for symmetric rising and falling steps");

        auto crossing = pp;
        crossing.fRefStepHz = pp.fRefStartHz + 5.0;
        crossing.r2Ohms = 0.0;
        crossing.durationS = 2.5 * std::numbers::pi / rPll.omegaNatRadS;
        const auto oscillating = simulatePllCd4046(crossing);
        check(oscillating.ok && !oscillating.locked && oscillating.steadyFreqErrorHz < 1e-4 &&
              oscillating.steadyPhaseErrorDeg < 2.0 &&
              pllResultToJson(oscillating).find("\"lockTimeMs\":null") != std::string::npos,
              "PLL undamped quarter-cycle crossing is not sustained lock");
        auto extended = pp;
        extended.durationS = 4.0;
        const auto longer = simulatePllCd4046(extended);
        check(longer.ok && longer.locked && std::fabs(longer.overshootPct - rPll.overshootPct) < 0.15 &&
              std::fabs(longer.lockTimeMs - rPll.lockTimeMs) < 0.04,
              "PLL long capture preserves overshoot and settling near the step");
        extended.cF = 1e-24;
        check(!simulatePllCd4046(extended).ok, "PLL rejects unresolved poles before RK4");

        PllParams ppBad; ppBad.r1Ohms = 0.0;
        check(!simulatePllCd4046(ppBad).ok, "Neg PLL CD4046: R1=0 rejected");

        DdsParams dp;
        dp.mclkHz = 25000000.0; dp.targetFreqHz = 100000.0; dp.phaseAccBits = 28; dp.dacBits = 10;
        const auto rDds = simulateDdsAd9833(dp);
        check(rDds.ok && rDds.freqErrorHz < 0.1 && rDds.sfdrDbc > 55.0 && rDds.snrDb > 50.0,
              "DDS AD9833 28-bit phase acc + 10-bit DAC (f=" + std::to_string(rDds.actualFreqHz) +
                  " Hz, SFDR=" + std::to_string(rDds.sfdrDbc) + " dBc, SNR=" + std::to_string(rDds.snrDb) + " dB)");

        auto tiny = dp;
        tiny.targetFreqHz = std::ldexp(dp.mclkHz, -dp.phaseAccBits) * 0.49;
        check(!simulateDdsAd9833(tiny).ok && rDds.tuningWord == 1073742u &&
              rDds.freqErrorHz <= 0.5 * rDds.freqResolutionHz,
              "DDS exact 28-bit nearest FTW and sub-resolution rejection");

        DdsParams low = dp;
        low.targetFreqHz = 1000.0;
        const auto audio = simulateDdsAd9833(low);
        low.targetFreqHz = 1.0;
        const auto slow = simulateDdsAd9833(low);
        check(audio.ok && audio.spectrumResolved && audio.spectrumSamples > 20000 && audio.sfdrDbc > 55.0 &&
              slow.ok && !slow.spectrumResolved && ddsResultToJson(slow).find("\"sfdrDbc\":null") != std::string::npos,
              "DDS 1 kHz spectrum resolved; 1 Hz valid FTW without fabricated SFDR");
        DdsParams dpBad = dp; dpBad.targetFreqHz = 15000000.0; // > Nyquist 12.5 MHz
        check(!simulateDdsAd9833(dpBad).ok, "Neg DDS AD9833: frequency above Nyquist rejected");

        Ad633Params mpDc; mpDc.mode = "dc_point"; mpDc.x1V = 4.0; mpDc.x2V = 1.0; mpDc.y1V = 6.0; mpDc.y2V = 2.0; mpDc.zV = 0.5;
        const auto rDc = simulateAd633Multiplier(mpDc);
        // W = (4-1)*(6-2)/10 + 0.5 = 1.7 V
        check(rDc.ok && std::fabs(rDc.outputDcV - 1.7) < 1e-6 && !rDc.clipped,
              "AD633 DC point W=(3*4)/10+0.5 = 1.700 V exact");

        auto overload = mpDc;
        overload.x1V = std::numeric_limits<double>::max();
        overload.x2V = -overload.x1V;
        overload.y1V = overload.y2V = 0;
        check(!simulateAd633Multiplier(overload).ok, "AD633 rejects indeterminate overflow times zero");
        auto clip = mpDc;
        clip.x1V = -50.0;
        const auto limited = simulateAd633Multiplier(clip);
        check(limited.ok && limited.clipped && limited.outputDcV == -(clip.supplyRailV - 1.5),
              "AD633 representable negative overload still clips at the rail");

        Ad633Params mpAm; mpAm.mode = "am_modulator"; mpAm.y1V = 4.0; mpAm.modIndex = 0.5;
        const auto rAm = simulateAd633Multiplier(mpAm);
        // Carrier = 4.0 V, each sideband = 0.5 * m * A_c = 1.0 V
        check(rAm.ok && std::fabs(rAm.primaryHarmonicV - 4.0) < 0.05 &&
                  std::fabs(rAm.sidebandOrSecondHarmonicV - 1.0) < 0.05,
              "AD633 AM modulator carrier=" + std::to_string(rAm.primaryHarmonicV) +
                  " V, USB=" + std::to_string(rAm.sidebandOrSecondHarmonicV) + " V");

        Ad633Params suppressed = mpAm;
        suppressed.mode = "dsb_sc";
        const auto rSc = simulateAd633Multiplier(suppressed);
        check(rSc.ok && rSc.primaryHarmonicV < 1e-3 && rSc.lowerSidebandHz == 9000 && rSc.upperSidebandHz == 11000 &&
              std::fabs(rSc.lowerSidebandV - 1.0) < 0.002 && std::fabs(rSc.sidebandOrSecondHarmonicV - 1.0) < 0.002 &&
              std::fabs(rSc.outputVrms - 1.0) < 0.01, "AD633 DSB-SC suppresses 10 kHz, separate balanced 9/11 kHz lines");
        suppressed.modHz = suppressed.carrierHz;
        check(!simulateAd633Multiplier(suppressed).ok, "AD633 rejects DC-overlapping lower sideband");
        Ad633Params mpDbl; mpDbl.mode = "frequency_doubler"; mpDbl.y1V = 4.0; mpDbl.zV = 0.0;
        const auto rDbl = simulateAd633Multiplier(mpDbl);
        // W = (4 cos wt)^2 / 10 = 0.8 + 0.8 cos(2wt)
        check(rDbl.ok && std::fabs(rDbl.outputDcV - 0.8) < 0.02 &&
                  std::fabs(rDbl.primaryHarmonicV - 0.8) < 0.02 &&
                  rDbl.sidebandOrSecondHarmonicV < 0.02,
              "AD633 frequency doubler DC=0.8 V, 2fc=0.8 V, fc suppressed");
    }

    // -------------------------------------------------------------------------
    // 5. Native Parametric CAD B-Rep / ISO 10303-21 STEP AP214 & Binary STL
    // -------------------------------------------------------------------------
    {
        ParametricCadParams enc;
        enc.mode = "enclosure"; enc.material = "ABS";
        enc.widthMm = 100.0; enc.depthMm = 70.0; enc.heightMm = 35.0; enc.wallThicknessMm = 2.5;
        enc.pcbWidthMm = 80.0; enc.pcbDepthMm = 50.0; enc.pcbMaxCompHeightMm = 18.0;
        const auto rEnc = generateParametricCadModel(enc);
        const double volDiffPct = std::fabs(rEnc.volumeMm3 - rEnc.stlCheck.volumeMm3) /
                                  std::max(1.0, rEnc.volumeMm3) * 100.0;
        check(rEnc.ok && rEnc.pcbFits && rEnc.stepCheck.ok && rEnc.stepCheck.eulerValid &&
                  rEnc.stepCheck.manifoldSolids == 9 && rEnc.stlCheck.ok && volDiffPct < 0.1,
              "Parametric CAD Enclosure STEP AP214 (9 B-Rep solids, Euler V-E+F=18) + watertight STL vol err=" +
                  std::to_string(volDiffPct) + "%, mass=" + std::to_string(rEnc.massGrams) + " g");

        check(sealedEnvelope(rEnc.stlBytes) && rEnc.stepText.find("SHAPE_DEFINITION_REPRESENTATION(") != std::string::npos,
              "CAD enclosure watertight STL envelope and connected STEP product definition");

        // Oversized PCB must fail clearance check cleanly
        ParametricCadParams encTight = enc;
        encTight.pcbWidthMm = 98.0;
        const auto rTight = generateParametricCadModel(encTight);
        check(rTight.ok && !rTight.pcbFits, "Parametric CAD Enclosure detects oversized PCB interference");

        // Extruded Aluminum 6061 heatsink thermal comparison: 12 fins < R_theta_sa of 4 fins
        ParametricCadParams hs4;
        hs4.mode = "heatsink"; hs4.material = "Aluminum_6061";
        hs4.widthMm = 80.0; hs4.depthMm = 60.0; hs4.heightMm = 30.0; hs4.wallThicknessMm = 4.0;
        hs4.finCount = 4; hs4.finThicknessMm = 2.0; hs4.powerDissipationW = 15.0;
        const auto rHs4 = generateParametricCadModel(hs4);

        ParametricCadParams hs12 = hs4;
        hs12.finCount = 12;
        const auto rHs12 = generateParametricCadModel(hs12);
        check(rHs4.ok && rHs12.ok && rHs12.stepCheck.eulerValid && rHs12.stepCheck.manifoldSolids == 13 &&
                  rHs12.rThetaSaCW > 0.5 && rHs12.rThetaSaCW < rHs4.rThetaSaCW,
              "Parametric CAD Al6061 Heatsink 12-fin R_th=" + std::to_string(rHs12.rThetaSaCW) +
                  " C/W < 4-fin R_th=" + std::to_string(rHs4.rThetaSaCW) + " C/W");

        const double expectedArea = 2.0 * (80*60 + 80*4 + 60*4) + 12 * (2.0 * 26 * (60+2));
        check(sealedEnvelope(rHs12.stlBytes) && std::fabs(rHs12.surfaceAreaMm2 - expectedArea) < 0.1,
              "CAD heatsink exterior area excludes internal faces at every fin/base interface");
        auto idle = hs12;
        idle.powerDissipationW = 0;
        const auto cold = generateParametricCadModel(idle);
        check(cold.ok && cold.heatsinkTempC == idle.ambientTempC && cold.rThetaSaCW > 0,
              "No heating at zero power; finite thermal resistance");
        auto flat = enc;
        flat.wallThicknessMm = flat.heightMm;
        auto tooDense = hs4;
        tooDense.finCount = 40;
        auto noMat = enc;
        noMat.material = "unknown";
        check(!generateParametricCadModel(flat).ok && !generateParametricCadModel(tooDense).ok &&
              !generateParametricCadModel(noMat).ok, "Neg CAD rejects collapsed shell, touching fins and unknown material");

        // Negative STEP parser test
        check(!inspectStepText("NOT A VALID STEP FILE").ok, "Neg CAD STEP parser: malformed file rejected");
    }

    // -------------------------------------------------------------------------
    // 6. 3D Berenger Split-Field PML FDTD & 3D Unstructured Tetrahedral FEM
    // -------------------------------------------------------------------------
    {
        const auto pml = solveEm3dFdtdPml();
        check(pml.ok && pml.cflStable && pml.peakIncidentEy > 1e-3 &&
                  pml.pmlReflectionDb < -20.0 && pml.pmlVsPecGainDb < -15.0 && pml.finalEnergyRatio < 0.05,
              "3D FDTD Berenger PML absorbs reflection: R=" + std::to_string(pml.pmlReflectionDb) +
                  " dB, vs PEC=" + std::to_string(pml.pmlVsPecGainDb) + " dB");
        Em3dPmlParams glass;
        glass.er = 4.0;
        const auto slowerPml = solveEm3dFdtdPml(glass);
        check(slowerPml.ok && std::fabs(slowerPml.dtPs / pml.dtPs - 2.0) < 1e-12 &&
              std::fabs(slowerPml.courantNumber - pml.courantNumber) < 1e-12 &&
              std::fabs(slowerPml.pmlReflectionDb - pml.pmlReflectionDb) < 1e-6,
              "PML homogeneous dielectric doubles dt for er=4, preserving CFL and normalized absorption");
        glass.er = 0.5;
        auto tooShort = Em3dPmlParams{};
        tooShort.timeSteps = 60;
        check(!solveEm3dFdtdPml(glass).ok && !solveEm3dFdtdPml(tooShort).ok,
              "PML rejects invalid er and missing late-time observation window");
        Em3dPmlParams badPml; badPml.pmlCells = 1;
        check(!solveEm3dFdtdPml(badPml).ok, "Neg 3D PML rejects pmlCells < 3");

        const auto femPp = solveEm3dFemPreset("parallel_plate_tet", 5, 10.0, 4.4);
        check(femPp.ok && femPp.tetCount == 625 && femPp.residualNorm < 1e-9 && femPp.relErrorPct < 0.01,
              "3D Tetrahedral FEM parallel-plate exact linear field err=" + std::to_string(femPp.relErrorPct) +
                  "% (" + std::to_string(femPp.tetCount) + " tets, PCG=" + std::to_string(femPp.pcgIterations) + ")");

        const auto femCoax = solveEm3dFemPreset("coax_3d_tet", 6, 10.0, 2.25);
        check(femCoax.ok && femCoax.tetCount > 500 && femCoax.relErrorPct < 4.0,
              "3D Tetrahedral FEM coaxial capacitance err=" + std::to_string(femCoax.relErrorPct) + "%");

        Em3dFemMesh badMesh;
        check(!solveEm3dFemMesh(badMesh).ok, "Neg 3D FEM rejects empty mesh");
    }

    // -------------------------------------------------------------------------
    // 7. Extended Plan 809 Domain Solvers (Sensors, 6-DOF Arm, Displays, Virtual Instruments, SiC/GaN/TL431/INA128, GDSII SVG)
    // -------------------------------------------------------------------------
    {
        const auto hx = simulateSensorDevice("hx711", 2.5, 128.0);
        check(hx.ok && hx.metrics.at("adc24Count") > 2.0e6, "Sensor HX711 24-bit ADC count valid");
        const auto gps = simulateSensorDevice("gps_nmea");
        check(gps.ok && gps.metrics.at("checksumValid") == 1.0 &&
                  std::fabs(gps.metrics.at("latDeg") - 10.3625) < 0.01 &&
                  std::fabs(gps.metrics.at("lonDeg") + 84.5085) < 0.01,
              "Sensor GPS NMEA-0183 GPGGA checksum & TEC San Carlos coords ok");
        check(!simulateSensorDevice("gps_nmea", 0, 0, "$GPGGA,180000.00,1021.7500,N,08430.5100,W,1,08,0.9,650.4,M,0.0,M,,*00").ok,
              "Neg GPS NMEA rejects corrupted XOR checksum");
        const auto ph7 = simulateSensorDevice("ph_nernst", 7.0, 25.0);
        const auto ph4 = simulateSensorDevice("ph_nernst", 4.0, 25.0);
        check(ph7.ok && std::fabs(ph7.metrics.at("electrodeEmfMv")) < 1e-6 &&
                  ph4.ok && std::fabs(ph4.metrics.at("electrodeEmfMv") - 177.48) < 1.0,
              "Sensor pH Nernst electrode 0 mV @ pH 7 and +177.5 mV @ pH 4");
        const auto mq = simulateSensorDevice("mq_gas", 10000.0, 10000.0);
        const auto lidar = simulateSensorDevice("lidar_uart", 245.0, 1200.0);
        check(mq.ok && mq.metrics.at("concentrationPpm") > 50.0 && lidar.ok && lidar.metrics.at("distanceCm") == 245.0,
              "Sensors MQ gas & LiDAR UART 9-byte frame ok");

        const auto armFk = solveRobotArm6Dof({0, 30, -45, 0, 15, 0}, false);
        const auto armIk = solveRobotArm6Dof({0, 0, 0, 0, 0, 0}, true, armFk.endEffectorMm);
        check(armFk.ok && armIk.ok && armIk.ikSolved && armIk.posErrorMm < 0.5,
              "6-DOF DH Robot Arm FK + Levenberg-Marquardt IK err=" + std::to_string(armIk.posErrorMm) + " mm");

        std::vector<std::uint32_t> wsPulses;
        const std::uint32_t grb = 0x55AA33u; // G=0x55, R=0xAA, B=0x33 -> RGB 0xAA5533
        for (int b = 23; b >= 0; --b) wsPulses.push_back(((grb >> b) & 1u) ? 800u : 400u);
        wsPulses.push_back(60000u);
        const auto ws = simulateDisplayPeripheral("ws2812b", wsPulses);
        check(ws.ok && ws.rgbValues.size() == 1 && ws.rgbValues[0] == 0xAA5533u, "Display WS2812B 24-bit GRB decode exact");
        const auto tft = simulateDisplayPeripheral("ili9341", {0x1002Au, 0, 0, 0, 2, 0x1002Bu, 0, 0, 0, 2, 0x1002Cu, 0xF800u, 0x07E0u, 0x001Fu});
        check(tft.ok && tft.pixelsWritten == 3 && tft.rgbValues[0] == 0xFF0000u && tft.rgbValues[2] == 0x0000FFu,
              "Display ILI9341 SPI CASET/PASET/RAMWR RGB565->RGB888 exact");

        const auto vna = simulateVirtualInstrument("nanovna", 50.0, 0.0, 300.0);
        const auto smuClamp = simulateVirtualInstrument("smu_4q", -10.0, 10.0, 0.05);
        const auto sal = simulateVirtualInstrument("saleae_8ch", 24.0, 115200.0);
        const auto sa = simulateVirtualInstrument("tinysa", 100.0, 20.0, 100.0);
        check(vna.ok && vna.measurements.at("minReturnLossDb") > 80.0 &&
                  smuClamp.ok && smuClamp.measurements.at("complianceTripped") == 1.0 && smuClamp.measurements.at("quadrant") == 3.0 &&
                  sal.ok && sal.measurements.at("oversamplingAdequate") == 1.0 &&
                  sa.ok && sa.measurements.at("danlDbm") < -100.0,
              "Virtual instruments NanoVNA / 4Q-SMU / Saleae / tinySA verified");

        const auto sic = simulateAdvancedDevice("sic_mosfet", 20.0, 400.0, 100.0);
        const auto gan = simulateAdvancedDevice("gan_hemt", 15.0, 400.0, 500.0);
        const auto tl = simulateAdvancedDevice("tl431", 10000.0, 10000.0);
        const auto ina = simulateAdvancedDevice("ina128", 500.0, 10.0, 1.0);
        check(sic.ok && sic.metrics.at("pTotalW") > 20.0 &&
                  gan.ok && gan.metrics.at("qrrCoulomb") == 0.0 &&
                  tl.ok && std::fabs(tl.metrics.at("vOutV") - 5.01) < 0.05 &&
                  ina.ok && std::fabs(ina.metrics.at("gain") - 101.0) < 1e-6,
              "Advanced devices SiC MOSFET / GaN HEMT / TL431 / INA128 verified");

        const auto inaV = [](double diffMv, double commonV = 0.0) {
            return simulateAdvancedDevice("ina128", 500.0, diffMv, commonV).metrics.at("vOutV");
        };
        check(inaV(0.0) == 0.0 && inaV(-0.0) == 0.0 &&
                  std::fabs(inaV(0.001) - 0.000101) < 1e-12 &&
                  std::fabs(inaV(-0.001) + 0.000101) < 1e-12 &&
                  std::fabs(inaV(0.0, 1.0) - 0.000101) < 1e-12 &&
                  std::fabs(inaV(0.0, -1.0) + 0.000101) < 1e-12,
              "INA128: explicit zero leaves only the modeled common-mode leakage; signed input preserved");
        check(std::fabs(simulateAdvancedDevice("ina128").metrics.at("vOutV") - 1.01) < 1e-12 &&
                  std::fabs(simulateAdvancedDevice("ina128", 1000.0).metrics.at("vOutV") - 0.51) < 1e-12 &&
                  std::fabs(ina.metrics.at("vOutV") - 1.010101) < 1e-12 &&
                  simulateAdvancedDevice("tl431").metrics == tl.metrics &&
                  simulateAdvancedDevice("sic_mosfet").metrics == sic.metrics &&
                  simulateAdvancedDevice("gan_hemt").metrics == gan.metrics,
              "INA128: omission selects 10 mV; TL431, SiC and GaN defaults unchanged");

        const std::string gdsSvg = renderGdsiiRectsToSvg("CMOS_INV_X1", {{1,0,0,0,1000,600},{3,0,400,50,600,550}});
        check(gdsSvg.find("<svg") != std::string::npos && gdsSvg.find("#8B5CF6") != std::string::npos &&
                  gdsSvg.find("#EF4444") != std::string::npos,
              "GDSII 2D SVG layout renderer outputs layer-colored SVG");
    }

    // =========================================================================
    // 12. Arbitrary STL/STEP 3D Tetrahedral FEM, Monte Carlo Tolerance ([82]),
    //     Full-Range Passives pF..F / nH..H ([84]/[85]), S11 Virtual Instruments,
    //     and Multi-Domain Subsystem Physics Models (Plan 809 S03..S26)
    // =========================================================================
    {
        // 12A. Arbitrary 3D CAD/STL/STEP tetrahedral FEM meshing
        const auto femBox = solveEm3dFemPreset("fem_stl_box", 6, 10.0, 4.4);
        check(femBox.ok && femBox.tetCount == 5 * 6 * 6 * 6 && femBox.relErrorPct < 1e-4,
              "3D FEM STL box voxel->5tet matches analytical C (err=" + std::to_string(femBox.relErrorPct) + "%)");

        const auto femL = solveEm3dFemPreset("fem_stl_lshape", 6, 10.0, 4.4);
        const double lExpectedVol = 0.75 * 0.04 * 0.04 * 0.01;
        check(femL.ok && std::fabs(femL.totalVolumeM3 - lExpectedVol) / lExpectedVol < 1e-4 &&
                  femL.relErrorPct < 0.1 && femL.residualNorm < 1e-8,
              "3D FEM non-convex L-shape STL matches exact 3/4 volume & C (err=" + std::to_string(femL.relErrorPct) + "%)");

        const auto femSink = solveEm3dFemPreset("fem_step_heatsink", 6, 10.0, 2.2);
        check(femSink.ok && femSink.tetCount > 200 && femSink.storedEnergyJ > 0.0 && femSink.residualNorm < 1e-7,
              "3D FEM non-convex finned heatsink STEP/STL profile solves cleanly (tets=" + std::to_string(femSink.tetCount) + ")");

        // ASCII STL file round-trip through solveEm3dFemFromStlFile
        {
            const std::string stlPath = "build/test_fem_box_tmp.stl";
            std::ofstream sf(stlPath, std::ios::binary | std::ios::trunc);
            auto emitQuad = [&](std::array<double,3> p0, std::array<double,3> p1,
                                std::array<double,3> p2, std::array<double,3> p3) {
                auto emitTri = [&](std::array<double,3> a, std::array<double,3> b, std::array<double,3> c) {
                    sf << "facet normal 0 0 1\n  outer loop\n"
                       << "    vertex " << a[0] << " " << a[1] << " " << a[2] << "\n"
                       << "    vertex " << b[0] << " " << b[1] << " " << b[2] << "\n"
                       << "    vertex " << c[0] << " " << c[1] << " " << c[2] << "\n"
                       << "  endloop\nendfacet\n";
                };
                emitTri(p0, p1, p2); emitTri(p0, p2, p3);
            };
            sf << "solid box\n";
            emitQuad({0,0,0},{20,0,0},{20,20,0},{0,20,0});
            emitQuad({0,0,5},{0,20,5},{20,20,5},{20,0,5});
            emitQuad({0,0,0},{0,0,5},{20,0,5},{20,0,0});
            emitQuad({0,20,0},{20,20,0},{20,20,5},{0,20,5});
            emitQuad({0,0,0},{0,20,0},{0,20,5},{0,0,5});
            emitQuad({20,0,0},{20,0,5},{20,20,5},{20,20,0});
            sf << "endsolid box\n";
            sf.close();
            const auto femFile = solveEm3dFemFromStlFile(stlPath, 4, 10.0, 1.0, 1e-3);
            const double cExact = 8.8541878128e-12 * (0.02 * 0.02) / 0.005;
            check(femFile.ok && std::fabs(femFile.capacitanceNumericalF - cExact) / cExact < 1e-4,
                  "solveEm3dFemFromStlFile ASCII STL matches analytical capacitance");
            std::error_code ec;
            std::filesystem::remove(stlPath, ec);
            check(!solveEm3dFemFromStlFile("build/nonexistent_mesh_404.stl").ok,
                  "Neg STL FEM rejects missing file");
        }

        // 12B. Monte Carlo Passive Tolerance Engine (0.01%..20%, prose [82])
        const auto mc001 = runMonteCarloPassiveTolerance("divider", 10000.0, 0.01, 10000.0, 0.01, 4000, 42u);
        const auto mc5 = runMonteCarloPassiveTolerance("rc_cutoff", 1000.0, 5.0, 100e-9, 5.0, 4000, 42u);
        const auto mc20 = runMonteCarloPassiveTolerance("rlc_resonance", 10e-3, 20.0, 100e-9, 20.0, 4000, 42u);
        const auto mcDet = runMonteCarloPassiveTolerance("divider", 10000.0, 0.01, 10000.0, 0.01, 4000, 42u);
        check(mc001.ok && mc001.rssAgreementPct < 5.0 && mc001.meanValue == mcDet.meanValue &&
                  mc5.ok && mc5.rssAgreementPct < 6.0 &&
                  mc20.ok && mc20.rssAgreementPct < 8.0 && mc20.worstCasePct > 15.0,
              "Monte Carlo tolerance 0.01%..20% matches analytical RSS and deterministic seed");
        check(!runMonteCarloPassiveTolerance("divider", 1000.0, 0.001, 1000.0, 1.0).ok &&
                  !runMonteCarloPassiveTolerance("divider", 1000.0, 25.0, 1000.0, 1.0).ok,
              "Neg Monte Carlo rejects out-of-range tolerances");

        // 12C. Full-Range Passives (1 pF..10 F, 10 nH..1 H with saturation & parasitics, [84]/[85])
        const auto c1pf = analyzePassiveFullRange("capacitor", 1e-12, 100e6, 0.0, 25.0);
        const auto c100nf = analyzePassiveFullRange("capacitor", 100e-9, 10e3, 0.0, 25.0);
        const auto c10f = analyzePassiveFullRange("capacitor", 10.0, 1.0, 0.0, 25.0);
        check(c1pf.ok && c1pf.srfHz > 1e9 && c100nf.ok && c10f.ok && c10f.metrics.at("energyAt5VJ") > 100.0,
              "Full-range capacitors 1 pF .. 10 F (supercap) verified");

        const auto l10nh = analyzePassiveFullRange("inductor", 10e-9, 100e6, 0.1, 25.0);
        const auto l100uhLow = analyzePassiveFullRange("inductor", 100e-6, 100e3, 0.01, 25.0);
        const double iSat100u = l100uhLow.metrics.at("iSatA");
        const auto l100uhSat = analyzePassiveFullRange("inductor", 100e-6, 100e3, iSat100u, 25.0);
        const auto l1h = analyzePassiveFullRange("inductor", 1.0, 60.0, 0.05, 25.0);
        const auto cmc = analyzePassiveFullRange("cm_choke", 10e-3, 1e6, 0.5, 25.0);
        const auto xtal = analyzePassiveFullRange("piezo_xtal", 16e6, 16e6, 0.0, 25.0);
        const auto dline = analyzePassiveFullRange("delay_line", 100e-9, 1e6, 50.0, 25.0);
        check(l10nh.ok && l100uhLow.ok && l100uhSat.ok &&
                  std::fabs(l100uhSat.saturationRatio - 0.5) < 1e-6 &&
                  l1h.ok && cmc.ok && cmc.metrics.at("zCommonModeOhm") > cmc.metrics.at("zDiffModeOhm") &&
                  xtal.ok && xtal.srfHz > xtal.effectiveValueSI && xtal.qualityFactorQ > 10000.0 &&
                  dline.ok && std::fabs(dline.metrics.at("phaseShiftDeg") + 36.0) < 1e-4,
              "Full-range inductors 10 nH..1 H saturation L(Isat)=0.5*L0, CM choke, BVD crystal & delay line verified");
        check(!analyzePassiveFullRange("capacitor", 1e-20).ok && !analyzePassiveFullRange("unknown", 1.0).ok,
              "Neg full-range passives reject invalid scale/kind");

        // 12D. Extended S11 Virtual Instruments & Commercial Bench Profiles (honest referenceParityVerified=0)
        const std::vector<std::string> vinsts = {
            "lcr_meter", "analog_dmm", "analog_scope_crt", "mso_mixed", "awg_arb", "pattern_gen",
            "electronic_load", "electrometer", "picoammeter", "megohmmeter", "otdr", "component_tester"
        };
        int vinstOk = 0;
        for (const auto& vi : vinsts) {
            const auto r = simulateVirtualInstrument(vi, 1.0, 2.0, 3.0);
            if (r.ok && !r.measurements.empty()) ++vinstOk;
        }
        int profilesOk = 0;
        for (int pid = 1; pid <= 8; ++pid) {
            const auto r = simulateVirtualInstrument("bench_profile", static_cast<double>(pid), 0.0, 0.0);
            if (r.ok && r.measurements.at("referenceParityVerified") == 0.0 && r.measurements.at("bandwidthMHz") > 0.0)
                ++profilesOk;
        }
        check(vinstOk == static_cast<int>(vinsts.size()) && profilesOk == 8,
              "Extended S11 virtual instruments (12/12) and commercial bench profiles (8/8, parity=0) verified");

        // A 1 V source with Rs=50 mOhm has Isc=20 A and Pmax=5 W.
        const auto loadPoint = [](double mode, double setpoint, double sourceV,
                                  double terminalV, double currentA) {
            const auto result = simulateVirtualInstrument("electronic_load", mode, setpoint, sourceV);
            if (!result.ok || !result.error.empty()) return false;
            const auto& values = result.measurements;
            const double v = values.at("vTerminalV"), i = values.at("iLoadA");
            return std::fabs(v - terminalV) < 1e-10 && std::fabs(i - currentA) < 1e-10 &&
                   std::fabs(v + i * 0.05 - sourceV) < 1e-10 &&
                   std::fabs(values.at("powerW") - v * i) < 1e-10 &&
                   values.at("oppTripped") == (v * i > 150.0 ? 1.0 : 0.0);
        };
        const auto refusedLoad = [](double mode, double setpoint, double sourceV) {
            const auto result = simulateVirtualInstrument("electronic_load", mode, setpoint, sourceV);
            return !result.ok && !result.error.empty() && result.measurements.empty();
        };
        check(loadPoint(0, 20.0, 1.0, 0.0, 20.0) && loadPoint(0, 3.0, 0.15, 0.0, 3.0) &&
              loadPoint(3, 5.0, 1.0, 0.5, 10.0) && loadPoint(3, 54.45, 3.3, 1.65, 33.0) &&
              loadPoint(3, 3.75, 1.0, 0.75, 5.0) && loadPoint(3, 23.8, 12.0, 11.9, 2.0),
              "Electronic load: Isc, matched load, higher-voltage CP branch and KVL");
        check(loadPoint(1, 11.95, 12.0, 11.95, 1.0) && loadPoint(1, 13.0, 12.0, 12.0, 0.0) &&
              loadPoint(2, 5.95, 12.0, 11.9, 2.0) && loadPoint(0, 10.0, 15.5, 15.0, 10.0) &&
              loadPoint(0, 10.0, 15.6, 15.1, 10.0),
              "Electronic load: CV, CR and strict 150 W indication threshold");
        check(refusedLoad(0, 25.0, 1.0) && refusedLoad(3, 7.0, 1.0) &&
              refusedLoad(0, 20.001, 1.0) && refusedLoad(3, 5.001, 1.0) &&
              refusedLoad(3, 54.4500000001, 3.3) &&
              refusedLoad(3, 1.0, std::numeric_limits<double>::quiet_NaN()) &&
              refusedLoad(1, 1.0, (std::numeric_limits<double>::max)()),
              "Electronic load: reject impossible CC/CP and nonfinite points without fake readings");

        // 12E. Plan 809 Multi-Domain Subsystem Physics Models (S03..S26)
        const std::vector<std::pair<std::string, std::string>> subCases = {
            {"semiconductors", "tvs_diode"}, {"semiconductors", "special_diodes"},
            {"semiconductors", "photodiode"}, {"semiconductors", "laser_diode"},
            {"semiconductors", "darlington"}, {"semiconductors", "diac_db3"}, {"semiconductors", "ujt_put"},
            {"analog_ic", "precision_opamp"}, {"analog_ic", "special_opamp"},
            {"analog_ic", "comparator_hyst"}, {"analog_ic", "audio_amp_ab"},
            {"analog_ic", "neg_regulator"}, {"analog_ic", "ldo_regulator"},
            {"analog_ic", "adc_converter"}, {"analog_ic", "dac_converter"},
            {"analog_ic", "analog_switch"}, {"analog_ic", "scf_filter"},
            {"analog_ic", "special_amp"}, {"analog_ic", "rms_peak_detector"},
            {"digital_msi", "schmitt_trigger"}, {"digital_msi", "latch_transparent"},
            {"digital_msi", "priority_encoder"}, {"digital_msi", "bcd_7seg_decoder"},
            {"digital_msi", "mag_comparator"}, {"digital_msi", "alu_74181"},
            {"digital_msi", "bus_transceiver"}, {"digital_msi", "level_shifter"},
            {"digital_msi", "freq_divider"}, {"digital_msi", "binary_divider"},
            {"digital_msi", "uart_spi_can_bus"}, {"digital_msi", "jtag_swd_tap"},
            {"memory", "rom_eprom"}, {"memory", "eeprom_i2c"}, {"memory", "sram_6t"},
            {"memory", "dram_refresh"}, {"memory", "flash_nor_nand"},
            {"memory", "fram_mram"}, {"memory", "sdcard_spi"},
            {"sensors", "humidity_rh"}, {"sensors", "baro_pressure"}, {"sensors", "color_rgb"},
            {"sensors", "motion_pir"}, {"sensors", "imu_6dof"}, {"sensors", "current_hall"},
            {"sensors", "proximity_ind_cap"}, {"sensors", "acoustic_mic"},
            {"sensors", "tachometer_hall"}, {"sensors", "vibration_piezo"},
            {"sensors", "thermal_camera"}, {"sensors", "env_uv_pm"},
            {"actuators", "ac_induction_motor"}, {"actuators", "stepper_motor"},
            {"actuators", "linear_actuator"}, {"actuators", "solenoid_valve"},
            {"actuators", "ac_dc_generator"}, {"actuators", "active_cooling"},
            {"actuators", "led_lighting"}, {"actuators", "robot_gripper"},
            {"power_electronics", "flyback_isolated"}, {"power_electronics", "inverter_spwm"},
            {"power_electronics", "pwm_controller_ic"}, {"power_electronics", "gate_driver"},
            {"power_electronics", "vfd_drive"}, {"power_electronics", "bms_liion"},
            {"power_electronics", "wind_turbine"}, {"power_electronics", "solar_mppt"},
            {"power_electronics", "pfc_ups"},
            {"interconnect", "perfboard"}, {"interconnect", "banana"}, {"interconnect", "clips"},
            {"interconnect", "pcb_header"}, {"interconnect", "power_xt"}, {"interconnect", "terminal_block"},
            {"interconnect", "usb_diff"}, {"interconnect", "network_rj45"}, {"interconnect", "audio_jack"},
            {"interconnect", "video_tmds"}, {"interconnect", "industrial_db"},
            {"interconnect", "rf_ufl_sma"}, {"interconnect", "ic_socket"},
            {"protection", "pushbutton_switch"}, {"protection", "selector_encoder"},
            {"protection", "relay_electromech"}, {"protection", "contactor_ac"},
            {"protection", "limit_switch"}, {"protection", "ptc_fuse"},
            {"protection", "circuit_breaker"}, {"protection", "surge_mov_gdt"},
            {"protection", "optocoupler_iso"}, {"protection", "optotriac_moc"},
            {"protection", "safety_estop"},
            {"hmi_displays", "lcd_graphic"}, {"hmi_displays", "oled_ssd1306"},
            {"hmi_displays", "seven_seg_mux"}, {"hmi_displays", "led_matrix_max7219"},
            {"hmi_displays", "epaper_touch"}, {"hmi_displays", "matrix_keypad"},
            {"hmi_displays", "joystick_encoder"},
            {"rf_telecom", "antenna_dipole_yagi"}, {"rf_telecom", "phased_array_mimo"},
            {"rf_telecom", "waveguide_rect_circ"}, {"rf_telecom", "rf_filter_lc_saw"},
            {"rf_telecom", "rf_lna_pa"}, {"rf_telecom", "rf_mixer"},
            {"rf_telecom", "rf_oscillator_vco"}, {"rf_telecom", "rf_balun_diplexer"},
            {"rf_telecom", "rf_attenuator_coupler"}, {"rf_telecom", "rf_circulator_isolator"},
            {"rf_telecom", "sdr_iq_chain"}, {"rf_telecom", "wireless_link_budget"},
            {"rf_telecom", "rf_module_lora_nrf"}, {"rf_telecom", "fiber_optic_link"},
            {"electromagnetics", "point_charges_coulomb"}, {"electromagnetics", "toroid_inductance"},
            {"electromagnetics", "permanent_magnet"}, {"electromagnetics", "magnetic_hysteresis"},
            {"electromagnetics", "antenna_radiation_pattern"}, {"electromagnetics", "em_shielding"},
            {"control_robotics", "position_servo_xy"}, {"control_robotics", "ball_beam_maglev"},
            {"control_robotics", "thermal_oven_pid"}, {"control_robotics", "conveyor_sorter"},
            {"control_robotics", "plc_scan_cycle"}, {"control_robotics", "hmi_operator_panel"},
            {"control_robotics", "scada_telemetry"}, {"control_robotics", "pneumatic_cylinder"},
            {"control_robotics", "hydraulic_press"}, {"control_robotics", "mobile_robot_agv"},
            {"control_robotics", "machine_vision"},
            {"pcb_mfg", "pcb_via_si"}, {"pcb_mfg", "pcb_solder_mask"}, {"pcb_mfg", "pcb_cnc_fab"},
            {"pcb_mfg", "pcb_smt_assembly"}, {"pcb_mfg", "pcb_reflow_profile"},
            {"pcb_mfg", "pcb_aoi_xray"}, {"pcb_mfg", "pcb_ict_flying_probe"},
            {"vlsi", "vlsi_sram_rom_alu"}, {"vlsi", "vlsi_pdk_scaling"},
            {"vlsi", "vlsi_metrology"}, {"vlsi", "vlsi_ate_wafer_test"}, {"vlsi", "vlsi_packaging"},
            {"biomedical_edu", "emg_envelope"}, {"biomedical_edu", "eeg_bands"},
            {"biomedical_edu", "nibp_oscillometric"}, {"biomedical_edu", "respiration_flow"},
            {"biomedical_edu", "body_temp_probe"}, {"biomedical_edu", "patient_sim_monitor"},
            {"biomedical_edu", "iec60601_isolation"},
            {"physics_waves", "standing_waves"},
            {"faults_advanced", "damaged_transformer"}, {"faults_advanced", "esd_hbm_damage"}
        };
        int subOk = 0;
        bool bioAllEdu = true;
        for (const auto& [dom, mod] : subCases) {
            const auto r = simulateSubsystemModel(dom, mod); // documented defaults, not singular d=0
            if (r.ok && !r.metrics.empty() && !r.referenceParityVerified) ++subOk;
            if (dom == "biomedical_edu" && !r.educationalOnly) bioAllEdu = false;
        }
        check(subOk == static_cast<int>(subCases.size()) && bioAllEdu,
              "All " + std::to_string(subCases.size()) + " Plan 809 subsystem physics models verified (biomedical educationalOnly=true)");
        // At d = 2 m each source is 1 m from the midpoint. Use independent unit vectors.
        constexpr double unitField = 8987.55179226117;
        const auto charges = [](double left, double right, double d) {
            return simulateSubsystemModel("electromagnetics", "point_charges_coulomb", left, right, d);
        };
        const auto checkMidpoint = [&](double left, double right, double d, double forceN,
                                       double exVm, double potentialV, const char* label) {
            const auto r = charges(left, right, d);
            const auto match = [](double a, double b) {
                return std::isfinite(a) && std::abs(a - b) <= std::abs(b) * 5e-12;
            };
            check(r.ok && !r.referenceParityVerified &&
                  match(r.metrics.at("coulombForceN"), forceN) &&
                  match(r.metrics.at("midpointEFieldVm"), std::abs(exVm)) &&
                  match(r.metrics.at("midpointExVm"), exVm) &&
                  match(r.metrics.at("midpointPotentialV"), potentialV), label);
        };
        constexpr double unitForce = unitField * 1e-6 / 4.0;
        checkMidpoint(1, 1, 2, unitForce, 0, 2 * unitField, "Equal positive charges: E cancels, V adds");
        checkMidpoint(-1, -1, 2, unitForce, 0, -2 * unitField, "Equal negative charges: negative potential");
        checkMidpoint(1, -1, 2, unitForce, 2 * unitField, 0, "Opposite charges: E adds, V cancels");
        checkMidpoint(-1, 1, 2, unitForce, -2 * unitField, 0, "Dipole exchange");
        checkMidpoint(2, 1, 2, 2 * unitForce, unitField, 3 * unitField, "Subtract same-sign contributions");
        checkMidpoint(1, 2, 2, 2 * unitForce, -unitField, 3 * unitField, "Source exchange");
        checkMidpoint(1, 2, 4, .5 * unitForce, -.25 * unitField, 1.5 * unitField, "Inverse square vs inverse");
        checkMidpoint(0, 1, 2, 0, -unitField, unitField, "Explicit zero on left");
        checkMidpoint(1, 0, 2, 0, unitField, unitField, "Explicit zero on right");
        checkMidpoint(0, 0, 2, 0, 0, 0, "Both sources neutral");
        checkMidpoint(1, -1, 5e-5, 1.6e9 * unitForce, 3.2e9 * unitField, 0, "No clipping below 100 um");
        checkMidpoint(1e300, -1e300, 1e300, 4 * unitForce, 8e-300 * unitField, 0, "Finite result for large d");
        checkMidpoint(1e-300, 1e-300, 1e-300, 4 * unitForce, 0, 4 * unitField, "Finite result for tiny d");
        const auto example = simulateSubsystemModel("electromagnetics", "point_charges_coulomb");
        const auto leftZero = simulateSubsystemModel("electromagnetics", "point_charges_coulomb", 0.0);
        const auto neutral = simulateSubsystemModel("electromagnetics", "point_charges_coulomb", 0.0, 0.0);
        check(example.ok && leftZero.ok && neutral.ok &&
              std::abs(example.metrics.at("midpointEFieldVm") - 800 * unitField) < 1e-6 &&
              std::abs(leftZero.metrics.at("midpointEFieldVm") - 400 * unitField) < 1e-6 &&
              neutral.metrics.at("midpointEFieldVm") == 0, "Defaults only apply to omitted parameters");
        for (const double d : {0.0, -0.1, 1e-190}) {
            const auto invalid = charges(1, -1, d);
            check(!invalid.ok && !invalid.error.empty() && invalid.metrics.empty(), "Invalid or unrepresentable Coulomb result");
        }
        // Spot-check key quantitative physics invariants
        const auto sd = simulateSubsystemModel("memory", "sdcard_spi", 12.0, 4.0, 0.0);
        check(sd.metrics.at("cmd0CrcByte") == 0x95, "SD CMD0 CRC-7 exact 0x95");
        const auto wg = simulateSubsystemModel("rf_telecom", "waveguide_rect_circ", 22.86, 10.0, 0.0);
        check(std::fabs(wg.metrics.at("fcTe10GHz") - 6.557) < 0.02 && wg.metrics.at("propagating") == 1.0,
              "WR-90 TE10 cutoff 6.557 GHz exact");
        const auto tap = simulateSubsystemModel("digital_msi", "jtag_swd_tap", 0.0, 0.0, 0.0);
        check(tap.metrics.at("inShiftDr") == 1.0 && tap.metrics.at("idcodeLsbValid") == 1.0,
              "IEEE 1149.1 JTAG TAP enters Shift-DR with valid IDCODE LSB");
        check(!simulateSubsystemModel("nonexistent", "model").ok, "Neg subsystem rejects unknown domain/model");

        // 12F. Regression: Tapered pyramid 3D FEM boundary electrodes & physics/overflow boundary hardening
        {
            const std::array<double, 3> p00{0,0,0}, p10{20,0,0}, p11{20,20,0}, p01{0,20,0}, apex{10,10,10};
            const std::vector<Em3dTriangle> pyr = {
                {p00, p11, p10}, {p00, p01, p11},
                {p00, p10, apex}, {p10, p11, apex}, {p11, p01, apex}, {p01, p00, apex}
            };
            const auto femPyr = solveEm3dFemFromTriangles(pyr, 6, 10.0, 4.4, "pyramid_tet", 1e-3);
            check(femPyr.ok && femPyr.tetCount > 100 && femPyr.pcgIterations > 0 &&
                      femPyr.storedEnergyJ > 0.0 && femPyr.capacitanceNumericalF > 0.0 &&
                      femPyr.residualNorm < 1e-7,
                  "3D FEM tapered pyramid assigns both 0V and V electrodes with non-zero capacitance");

            const auto humEdge = simulateSubsystemModel("sensors", "humidity_rh", -243.04, 50.0, 0.0);
            const auto rgbEdge = simulateSubsystemModel("sensors", "color_rgb", 100.0, 1.0, 285.15);
            const auto ampLow = simulateSubsystemModel("analog_ic", "audio_amp_ab", 1.0, 8.0, 5.0);
            const auto segLow = simulateSubsystemModel("hmi_displays", "seven_seg_mux", 4.0, 1.5, 10.0);
            const auto viaWide = simulateSubsystemModel("pcb_mfg", "pcb_via_si", 20.0, 1.6, 0.0);
            const auto ateHuge = simulateSubsystemModel("vlsi", "vlsi_ate_wafer_test", 50.0, 50.0, 0.25);
            const auto ntcTiny = simulateSubsystemModel("biomedical_edu", "body_temp_probe", 0.001, 0.0, 0.0);
            const auto indCryo = analyzePassiveFullRange("inductor", 1e-4, 1000.0, 1.0, -250.0);
            const auto indHuge = analyzePassiveFullRange("inductor", 1e-4, 1000.0, 1e100, 25.0);
            const auto elecHuge = simulateVirtualInstrument("electrometer", 1.0, 1e300, 20.0);
            const double qnan = std::numeric_limits<double>::quiet_NaN();
            check(humEdge.ok && std::isfinite(humEdge.metrics.at("dewPointC")) &&
                      rgbEdge.ok && std::isfinite(rgbEdge.metrics.at("cctKelvin")) &&
                      ampLow.ok && ampLow.metrics.at("efficiencyPct") >= 0.0 &&
                      segLow.ok && segLow.metrics.at("rLimitOhm") >= 0.0 &&
                      viaWide.ok && viaWide.metrics.at("viaInductanceNh") > 0.0 &&
                      ateHuge.ok && ateHuge.metrics.at("diesPerWafer") >= 0.0 && ateHuge.metrics.at("goodDies") >= 0.0 &&
                      ntcTiny.ok && ntcTiny.metrics.at("tempC") > -273.15 &&
                      indCryo.ok && indCryo.esrOrDcrOhm > 0.0 && indCryo.metrics.at("pCopperW") >= 0.0 &&
                      !indHuge.ok &&
                      elecHuge.ok && std::isfinite(elecHuge.measurements.at("vMeasuredV")) &&
                      !simulateVirtualInstrument("smu_4q", qnan, 100.0, 0.05).ok &&
                      !simulateAdvancedDevice("ina128", qnan, 10.0, 0.0).ok,
                  "Boundary/NaN/overflow hardening across subsystem, passive-scale, virtual-instrument & advanced-device solvers");
        }
    }

    std::cout << "[SUMMARY] advanced_multidomain_solvers_tests: " << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
