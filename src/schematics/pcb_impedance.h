#pragma once
// pcb_impedance — Closed-form IPC-2141 / Hammerstad-Jensen / Wadell transmission-line
// impedance solver for single-ended & edge-coupled differential microstrip and stripline
// traces, plus standard 2/4/6/8-layer FR-4 1.600 mm stackup presets.
// Pure C++23 STL (zero Qt dependencies).

#include <string>
#include <vector>

namespace lab::schematics {

struct StackupLayer {
    std::string name;     // "F.Mask", "F.Cu", "dielectric 1", "In1.Cu", ...
    std::string type;     // "copper" | "prepreg" | "core" | "Top Solder Mask" | "Bottom Solder Mask"
    double thicknessMm = 0.035;
    std::string material; // "FR4" for dielectrics
    double er = 4.4;
    double lossTangent = 0.02;
};

struct PcbStackup {
    int copperLayers = 2; // 2, 4, 6, or 8
    double totalThicknessMm = 1.6;
    std::vector<StackupLayer> layers;
    std::vector<std::string> copperLayerNames;
};

struct TraceImpedanceResult {
    bool ok = false;
    std::string topology; // "microstrip" | "stripline" | "diff_microstrip" | "diff_stripline"
    double z0Ohms = 0.0;
    double zOddOhms = 0.0;
    double zEvenOhms = 0.0;
    double zDiffOhms = 0.0;
    double erEff = 1.0;
    double propDelayPsPerMm = 0.0;
    double traceWidthMm = 0.0;
    double spacingMm = 0.0;
    double dielectricHeightMm = 0.0;
};

struct PcbNetClass {
    std::string name = "Default";
    double trackWidthMm = 0.25;
    double clearanceMm = 0.20;
    double viaSizeMm = 0.80;
    double viaDrillMm = 0.40;
    double diffPairWidthMm = 0.20;
    double diffPairGapMm = 0.18;
    double targetZ0Ohms = 50.0;
    double targetZdiffOhms = 90.0;
};

// Standard 1.600 mm FR-4 (er=4.4, tanD=0.02 matching data/catalog/materials_v4.json) stackups.
PcbStackup standardFr4Stackup(int copperLayers, double er = 4.4, double lossTangent = 0.02);

// High-frequency Rogers RO4350B (er=3.48, tanD=0.0037) symmetric 2/4/6/8-layer stackups.
PcbStackup standardRogers4350BStackup(int copperLayers);

// Unified controlled-impedance geometry solver (microstrip/stripline, SE/diff, FR-4/RO4350B).
TraceImpedanceResult computeControlledImpedanceGeometry(
    int copperLayers,
    bool differential,
    bool stripline,
    double targetOhms,
    double pairGapMm = 0.18,
    bool rogers4350B = false);

// Single-ended microstrip (Hammerstad-Jensen with finite copper thickness correction).
TraceImpedanceResult calcMicrostripImpedance(double widthMm, double heightMm,
                                             double copperThicknessMm = 0.035, double er = 4.4);

// Single-ended symmetric or asymmetric stripline (Wadell / IPC-2141).
// totalDielectricBMm is the distance between upper and lower reference planes (h1 + h2 + t).
TraceImpedanceResult calcStriplineImpedance(double widthMm, double totalDielectricBMm,
                                            double copperThicknessMm = 0.035, double er = 4.4);

// Edge-coupled microstrip differential pair (Hammerstad-Jensen + IPC-2141/Kirschning coupling).
TraceImpedanceResult calcDiffMicrostripImpedance(double widthMm, double spacingMm, double heightMm,
                                                 double copperThicknessMm = 0.035, double er = 4.4);

// Edge-coupled symmetric stripline differential pair (Wadell / IPC-2141 coupling).
TraceImpedanceResult calcDiffStriplineImpedance(double widthMm, double spacingMm, double totalDielectricBMm,
                                                double copperThicknessMm = 0.035, double er = 4.4);

// Inverse width solvers (monotone bisection to <= 1e-4 Ohm residual).
double solveMicrostripWidthMm(double targetZ0Ohms, double heightMm,
                              double copperThicknessMm = 0.035, double er = 4.4);

double solveStriplineWidthMm(double targetZ0Ohms, double totalDielectricBMm,
                             double copperThicknessMm = 0.035, double er = 4.4);

double solveDiffMicrostripWidthMm(double targetZdiffOhms, double spacingMm, double heightMm,
                                  double copperThicknessMm = 0.035, double er = 4.4);

double solveDiffStriplineWidthMm(double targetZdiffOhms, double spacingMm, double totalDielectricBMm,
                                 double copperThicknessMm = 0.035, double er = 4.4);

} // namespace lab::schematics
