#pragma once
// em_fem_adaptive — Mallado FEM 3D conforme a fronteras curvas NURBS/analiticas,
// elementos tetraedricos P1/P2, estimador de error a posteriori de Kelly (salto de
// flujo normal) y refinamiento adaptativo h (seleccion de Dorfler al 60 %).

#include <array>
#include <cstddef>
#include <string>
#include <vector>

namespace lab::physics {

struct AdaptiveFemIteration {
    int level = 0;
    int nodeCount = 0;
    int tetCount = 0;
    int markedTets = 0;
    double meanH = 0.0;
    double totalKellyError = 0.0;
    double capacitancePf = 0.0;
    double analyticPf = 0.0;
    double relErrorPct = 0.0;
    int pcgIterations = 0;
};

struct AdaptiveFemParams {
    std::string geometry = "curved_coax"; // "curved_coax" | "eccentric_sphere" | "step_nurbs"
    std::string stepPath;                 // optional .step/.igs file for OCP NURBS bridge
    double innerRadiusMm = 1.0;
    double outerRadiusMm = 3.0;
    double lengthMm = 10.0;
    double er = 2.25;
    int polyOrder = 2;                    // 1 = P1 (4-node tet), 2 = P2 (10-node curved tet)
    int maxLevels = 3;
    double dorflerTheta = 0.60;
};

struct AdaptiveFemResult {
    bool ok = false;
    std::string error;
    std::string geometry;
    int polyOrder = 2;
    double analyticCapacitancePf = 0.0;
    double finalCapacitancePf = 0.0;
    double initialRelErrorPct = 0.0;
    double finalRelErrorPct = 0.0;
    double estimatedConvergenceOrder = 0.0; // empirical O(h^p)
    bool nurbsProjected = false;
    bool errorMonotonicReduced = false;
    std::vector<AdaptiveFemIteration> levels;
};

AdaptiveFemResult solveEmFemAdaptive(const AdaptiveFemParams& params = {});
std::string adaptiveFemResultToJson(const AdaptiveFemResult& r);

} // namespace lab::physics
