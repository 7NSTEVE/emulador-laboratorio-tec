#include "physics/quantum_tcad.h"

#include <cmath>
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
} // namespace

int main() {
    using namespace lab::physics;

    // 1. 3nm archetype: 1D Schrodinger-Poisson + compact Landauer top-of-barrier.
    {
        QuantumTcadParams p;
        p.node = "3nm";
        p.architecture = "gaafet";
        p.channelMaterial = "Si";
        p.channelThicknessNm = 5.0;
        p.gateLengthNm = 12.0;
        p.eotNm = 0.75;
        p.vddV = 0.70;
        const auto r = simulateQuantumTcad(p);
        const auto js = quantumTcadResultToJson(r);
        check(r.ok && r.spConverged && r.subbandEnergiesEv.size() == 4,
              "3nm GAAFET self-consistent Schrodinger-Poisson converges",
              "iters=" + std::to_string(r.spIterations) + " E0=" + std::to_string(r.groundSubbandEv) +
              "eV E1=" + std::to_string(r.secondSubbandEv) + "eV");
        check(r.secondSubbandEv > r.groundSubbandEv + 0.01 &&
              r.quantumCentroidNm > 0.3 && r.quantumCentroidNm < 2.5 &&
              r.quantumDeltaVthMv > 10.0 && r.bohmPotentialPeakEv > 0.0,
              "Quantum confinement shifts E1>E0, centroid <z> in (0.3..2.5nm), dVth>10mV",
              "<z>=" + std::to_string(r.quantumCentroidNm) + "nm dVth=" + std::to_string(r.quantumDeltaVthMv) + "mV");
        check(r.subthresholdSwingMvDec >= 60.0 && r.subthresholdSwingMvDec <= 95.0 &&
              r.diblMvPerV > 10.0 && r.diblMvPerV < 180.0 &&
              r.onOffRatio > 1e3 && r.iOnUAperUm > 50.0 &&
              js.find("\"schema\":\"lab.quantum-tcad/1\"") != std::string::npos &&
              js.find("\"transportModel\":\"compact_landauer_top_of_barrier\"") != std::string::npos &&
              js.find("\"negfSolved\":false") != std::string::npos,
              "3nm GAAFET compact Landauer model reports SS, DIBL, Ion/Ioff without claiming NEGF",
              "Vth=" + std::to_string(r.vthV) + "V SS=" + std::to_string(r.subthresholdSwingMvDec) +
              "mV/dec DIBL=" + std::to_string(r.diblMvPerV) + "mV/V Ion=" + std::to_string(r.iOnUAperUm) + "uA/um");
    }

    // 2. Compact-model trend: GAAFET parameters lower SS and DIBL at the same Lg.
    {
        QuantumTcadParams fin; fin.node = "5nm"; fin.architecture = "finfet"; fin.gateLengthNm = 12.0; fin.channelThicknessNm = 5.5; fin.eotNm = 0.85;
        QuantumTcadParams gaa = fin; gaa.architecture = "gaafet";
        const auto rFin = simulateQuantumTcad(fin);
        const auto rGaa = simulateQuantumTcad(gaa);
        check(rFin.ok && rGaa.ok && rGaa.subthresholdSwingMvDec < rFin.subthresholdSwingMvDec &&
              rGaa.diblMvPerV < rFin.diblMvPerV,
              "GAAFET wrap-around gate suppresses SS and DIBL compared to FinFET at identical Lg",
              "SS_gaa=" + std::to_string(rGaa.subthresholdSwingMvDec) + " < SS_fin=" + std::to_string(rFin.subthresholdSwingMvDec));
    }

    // 3. Sub-7nm nodes 7nm -> 2nm: thinner channel raises quantum confinement shift
    {
        QuantumTcadParams n7; n7.node = "7nm"; n7.architecture = "finfet"; n7.channelThicknessNm = 6.5; n7.gateLengthNm = 18.0; n7.eotNm = 0.95;
        QuantumTcadParams n2; n2.node = "2nm"; n2.architecture = "gaafet"; n2.channelThicknessNm = 4.2; n2.gateLengthNm = 10.0; n2.eotNm = 0.65;
        const auto r7 = simulateQuantumTcad(n7);
        const auto r2 = simulateQuantumTcad(n2);
        check(r7.ok && r2.ok && r2.quantumDeltaVthMv > r7.quantumDeltaVthMv,
              "2nm thinner nanosheet exhibits larger quantum confinement dVth than 7nm fin",
              "dVth_2nm=" + std::to_string(r2.quantumDeltaVthMv) + "mV > dVth_7nm=" + std::to_string(r7.quantumDeltaVthMv) + "mV");
    }

    // 4. Negative tests
    {
        QuantumTcadParams bad;
        bad.architecture = "bjt_invalid";
        check(!simulateQuantumTcad(bad).ok, "Invalid quantum TCAD architecture rejected");
        QuantumTcadParams badEot;
        badEot.eotNm = 0.01;
        check(!simulateQuantumTcad(badEot).ok, "Out-of-range EOT rejected");
    }

    std::cout << "QUANTUM_TCAD_TESTS: pass=" << g_pass << " fail=" << g_fail << "\n";
    return g_fail == 0 ? 0 : 1;
}
