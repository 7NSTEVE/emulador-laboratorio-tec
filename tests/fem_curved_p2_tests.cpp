#include "physics/multidomain_engines.h"

#include <cmath>
#include <cstdio>
#include <iostream>
#include <limits>
#include <numbers>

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
    using namespace lab::physics;

    // 1. Compare curved quadratic P2 (T10) against linear P1 (T4) on coaxial cylinder
    const auto p1 = solveEm3dFemPreset("coax_3d_tet", 4, 10.0, 4.4);
    const auto p2 = solveEm3dFemCurvedCoaxP2(4, 16, 2, 10.0, 4.4, 0.002, 0.006, 0.02);

    check(p1.ok, "P1 coaxial FEM baseline solved");
    check(p2.ok, "P2 curved coaxial FEM solved");
    check(p2.nodeCount > p1.nodeCount, "P2 curved mesh includes mid-edge quadratic nodes");
    check(p2.nodeCount == 1312 && p2.tetCount == 640, "P2 shares curved midside nodes on default mesh");
    check(std::isfinite(p2.residualNorm) && p2.residualNorm > 0.0 && p2.residualNorm < 1e-10 &&
          p2.pcgIterations > 0, "P2 reports finite final true residual < 1e-10");

    // Curved volume must match exact annular cylinder volume pi*(rOut^2 - rIn^2)*len within 0.2%
    const double exactVol = std::numbers::pi * (0.006 * 0.006 - 0.002 * 0.002) * 0.02;
    const double p1VolErrPct = std::fabs(p1.totalVolumeM3 - exactVol) / exactVol * 100.0;
    const double p2VolErrPct = std::fabs(p2.totalVolumeM3 - exactVol) / exactVol * 100.0;
    check(p2VolErrPct < 0.15, "P2 curved boundary volume error < 0.15% vs exact cylinder");
    check(p2VolErrPct < p1VolErrPct, "P2 curved boundary volume strictly beats P1 chordal volume");

    // Capacitance accuracy vs exact 2*pi*eps0*er*L / ln(rOut/rIn)
    check(p2.relErrorPct < 0.25, "P2 curved coaxial capacitance error < 0.25%");
    check(p2.relErrorPct < p1.relErrorPct * 0.25, "P2 capacitance error beats P1 by > 4x on same mesh");

    // 2. Verify mesh refinement convergence (nr=3,nTheta=12 -> nr=5,nTheta=20)
    const auto p2Coarse = solveEm3dFemCurvedCoaxP2(3, 12, 2, 10.0, 2.25, 0.0015, 0.005, 0.025);
    const auto p2Fine   = solveEm3dFemCurvedCoaxP2(5, 20, 2, 10.0, 2.25, 0.0015, 0.005, 0.025);
    check(p2Coarse.ok && p2Fine.ok, "P2 coarse & fine PTFE coaxial meshes solved");
    check(p2Fine.relErrorPct < p2Coarse.relErrorPct, "P2 error decreases strictly under mesh refinement");
    check(p2Fine.relErrorPct < 0.05, "P2 fine mesh achieves < 0.05% capacitance error");

    // 3. Preset dispatch + negative input rejection
    const auto p2Preset = solveEm3dFemPreset("coax_3d_tet_p2", 6, 10.0, 4.4);
    check(p2Preset.ok && p2Preset.relErrorPct < 0.5, "solveEm3dFemPreset('coax_3d_tet_p2') works");

    const auto bad = solveEm3dFemCurvedCoaxP2(4, 16, 2, 10.0, 4.4, 0.006, 0.002, 0.02);
    check(!bad.ok && !bad.error.empty(), "Inverted coaxial radii rIn >= rOut rejected");
    const auto broken = solveEm3dFemCurvedCoaxP2(4, 16, 2, 10.0, std::numeric_limits<double>::max());
    check(!broken.ok && !broken.error.empty(), "P2 cannot report convergence after nonfinite PCG arithmetic");

    std::printf("PASS fem_curved_p2_tests: %d/%d checks (P1 err=%.4f%% volErr=%.4f%%; P2 err=%.5f%% volErr=%.5f%%; P2 fine err=%.5f%%)\n",
                gPass, gPass + gFail,
                p1.relErrorPct, p1VolErrPct, p2.relErrorPct, p2VolErrPct, p2Fine.relErrorPct);
    return gFail == 0 ? 0 : 1;
}
