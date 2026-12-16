#include "physics/em_fem_adaptive.h"
#include "physics/multidomain_engines.h"

#include <cmath>
#include <iostream>
#include <numbers>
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

    // 1. P2 analytic coaxial global refinement; Kelly is a separate P1 diagnostic.
    {
        AdaptiveFemParams p;
        p.geometry = "curved_coax";
        p.innerRadiusMm = 1.0;
        p.outerRadiusMm = 3.0;
        p.lengthMm = 10.0;
        p.er = 2.25;
        p.polyOrder = 2;
        p.maxLevels = 3;
        const auto r = solveEmFemAdaptive(p);
        const auto js = adaptiveFemResultToJson(r);
        check(r.ok && !r.nurbsProjected && r.levels.size() == 3 && r.errorMonotonicReduced,
              "Curved coaxial P2 structured sequence reduces endpoint error without STEP/NURBS",
              "err0=" + std::to_string(r.initialRelErrorPct) + "% -> err2=" + std::to_string(r.finalRelErrorPct) +
              "% p=" + std::to_string(r.estimatedConvergenceOrder));
        const double exactPf = 2 * std::numbers::pi * 8.8541878128e-12 * 2.25 * .01 / std::log(3.) * 1e12;
        check(r.finalRelErrorPct < 0.05 && std::abs(r.analyticCapacitancePf - exactPf) < 1e-9 &&
              js.find("\"meshRefinement\":\"structured_global_p2_with_separate_p1_kelly\"") != std::string::npos,
              "Curved coaxial P2 matches analytic capacitance in pF (<0.05% final error)",
              "C=" + std::to_string(r.finalCapacitancePf) + " pF (analytic=" + std::to_string(r.analyticCapacitancePf) + " pF)");
        const auto coarse = solveEm3dFemCurvedCoaxP2(2, 4, 1, 1.0, 2.25, .001, .003, .01);
        check(!r.levels.empty() && coarse.ok && std::isfinite(coarse.residualNorm) &&
              coarse.residualNorm < 1e-10 && std::abs(r.levels[0].capacitancePf -
                coarse.capacitanceNumericalF * 1e12) < 1e-12 &&
              r.levels[0].totalKellyError > 0.0 && r.levels[0].markedTets > 0,
              "P2 result matches the residual-checked native solve; Kelly marks the separate P1 mesh");
    }

    // 2. Curved coaxial P1 adaptive h-refinement (Kelly + Dorfler 60% + Bey conforming closure)
    {
        AdaptiveFemParams p;
        p.geometry = "curved_coax";
        p.polyOrder = 1;
        p.maxLevels = 2;
        const auto r = solveEmFemAdaptive(p);
        check(r.ok && r.levels.size() == 2 && r.errorMonotonicReduced &&
              r.levels[1].tetCount > r.levels[0].tetCount && r.finalRelErrorPct < 5.0,
              "P1 adaptive h-refinement with Kelly/Dorfler increases mesh density and cuts error",
              "tets=" + std::to_string(r.levels[0].tetCount) + "->" + std::to_string(r.levels[1].tetCount) +
              " err=" + std::to_string(r.initialRelErrorPct) + "%->" + std::to_string(r.finalRelErrorPct) + "%");
    }

    // 3. Spherical shell curved geometry adaptive P1
    {
        AdaptiveFemParams p;
        p.geometry = "eccentric_sphere";
        p.innerRadiusMm = 2.0;
        p.outerRadiusMm = 5.0;
        p.er = 1.0;
        p.polyOrder = 1;
        p.maxLevels = 2;
        const auto r = solveEmFemAdaptive(p);
        check(r.ok && r.levels.size() == 2 && r.finalCapacitancePf > 0.0 && r.finalRelErrorPct < 10.0,
              "Curved spherical shell conforms to spherical boundary and tracks analytic capacitance",
              "C=" + std::to_string(r.finalCapacitancePf) + " pF vs analytic=" + std::to_string(r.analyticCapacitancePf) + " pF");
    }

    // 4. Negative test: invalid radii rejected cleanly
    {
        AdaptiveFemParams bad;
        bad.innerRadiusMm = 5.0;
        bad.outerRadiusMm = 2.0;
        const auto rBad = solveEmFemAdaptive(bad);
        check(!rBad.ok && !rBad.error.empty(), "Invalid inner>=outer radius rejected cleanly");
        AdaptiveFemParams step;
        step.geometry = "step_nurbs";
        const auto missing = solveEmFemAdaptive(step);
        check(!missing.ok && !missing.nurbsProjected && missing.levels.empty() &&
              missing.error.find("malla importada") != std::string::npos,
              "STEP without a consumed mesh is explicitly unsupported, never analytic coax fallback");
    }

    std::cout << "EM_FEM_ADAPTIVE_TESTS: pass=" << g_pass << " fail=" << g_fail << "\n";
    return g_fail == 0 ? 0 : 1;
}
