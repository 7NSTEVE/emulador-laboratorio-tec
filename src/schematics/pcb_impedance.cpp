#include "schematics/pcb_impedance.h"

#include <algorithm>
#include <cmath>

namespace lab::schematics {
namespace {

constexpr double kC0MmPerPs = 0.299792458; // speed of light in mm/ps
constexpr double kPi = 3.14159265358979323846;

double microstripEffectiveWidth(double w, double h, double t) {
    if (t <= 0.0 || w <= 0.0 || h <= 0.0) return w;
    // Hammerstad-Jensen finite conductor thickness correction
    const double dw = (t / kPi) * std::log(1.0 + (4.0 * std::exp(1.0)) /
                      ((t / h) * std::pow(1.0 / std::tanh(std::sqrt(6.517 * w / h)), 2.0)));
    return w + 0.5 * dw * (1.0 + 1.0 / std::cosh(std::sqrt(4.4 - 1.0)));
}

} // namespace

PcbStackup standardFr4Stackup(int copperLayers, double er, double lossTangent) {
    PcbStackup s;
    if (copperLayers >= 8) s.copperLayers = 8;
    else if (copperLayers >= 6) s.copperLayers = 6;
    else if (copperLayers >= 4) s.copperLayers = 4;
    else s.copperLayers = 2;

    s.layers.push_back({"F.Mask", "Top Solder Mask", 0.01, "", 3.5, 0.02});

    if (s.copperLayers == 2) {
        s.copperLayerNames = {"F.Cu", "B.Cu"};
        // 2 masks (0.02) + 2 Cu (0.07) + 1.51 core = 1.600 mm
        s.layers.push_back({"F.Cu", "copper", 0.035, "", er, lossTangent});
        s.layers.push_back({"dielectric 1", "core", 1.51, "FR4", er, lossTangent});
        s.layers.push_back({"B.Cu", "copper", 0.035, "", er, lossTangent});
    } else if (s.copperLayers == 4) {
        s.copperLayerNames = {"F.Cu", "In1.Cu", "In2.Cu", "B.Cu"};
        // 2 masks (0.02) + 4 Cu (0.14) + 2x0.21 prepreg + 1.02 core = 1.600 mm
        s.layers.push_back({"F.Cu", "copper", 0.035, "", er, lossTangent});
        s.layers.push_back({"dielectric 1", "prepreg", 0.21, "FR4", er, lossTangent});
        s.layers.push_back({"In1.Cu", "copper", 0.035, "", er, lossTangent});
        s.layers.push_back({"dielectric 2", "core", 1.02, "FR4", er, lossTangent});
        s.layers.push_back({"In2.Cu", "copper", 0.035, "", er, lossTangent});
        s.layers.push_back({"dielectric 3", "prepreg", 0.21, "FR4", er, lossTangent});
        s.layers.push_back({"B.Cu", "copper", 0.035, "", er, lossTangent});
    } else if (s.copperLayers == 6) {
        s.copperLayerNames = {"F.Cu", "In1.Cu", "In2.Cu", "In3.Cu", "In4.Cu", "B.Cu"};
        // 2 masks (0.02) + 6 Cu (0.21) + 2x0.15 prepreg + 2x0.30 core + 0.47 core = 1.600 mm
        s.layers.push_back({"F.Cu", "copper", 0.035, "", er, lossTangent});
        s.layers.push_back({"dielectric 1", "prepreg", 0.15, "FR4", er, lossTangent});
        s.layers.push_back({"In1.Cu", "copper", 0.035, "", er, lossTangent});
        s.layers.push_back({"dielectric 2", "core", 0.30, "FR4", er, lossTangent});
        s.layers.push_back({"In2.Cu", "copper", 0.035, "", er, lossTangent});
        s.layers.push_back({"dielectric 3", "prepreg", 0.47, "FR4", er, lossTangent});
        s.layers.push_back({"In3.Cu", "copper", 0.035, "", er, lossTangent});
        s.layers.push_back({"dielectric 4", "core", 0.30, "FR4", er, lossTangent});
        s.layers.push_back({"In4.Cu", "copper", 0.035, "", er, lossTangent});
        s.layers.push_back({"dielectric 5", "prepreg", 0.15, "FR4", er, lossTangent});
        s.layers.push_back({"B.Cu", "copper", 0.035, "", er, lossTangent});
    } else {
        s.copperLayerNames = {"F.Cu", "In1.Cu", "In2.Cu", "In3.Cu", "In4.Cu", "In5.Cu", "In6.Cu", "B.Cu"};
        // 2 masks (0.02) + 8 Cu (0.28) + 2x0.12 prepreg + 4x0.20 core/prepreg + 0.26 core = 1.600 mm
        s.layers.push_back({"F.Cu", "copper", 0.035, "", er, lossTangent});
        s.layers.push_back({"dielectric 1", "prepreg", 0.12, "FR4", er, lossTangent});
        s.layers.push_back({"In1.Cu", "copper", 0.035, "", er, lossTangent});
        s.layers.push_back({"dielectric 2", "core", 0.20, "FR4", er, lossTangent});
        s.layers.push_back({"In2.Cu", "copper", 0.035, "", er, lossTangent});
        s.layers.push_back({"dielectric 3", "prepreg", 0.20, "FR4", er, lossTangent});
        s.layers.push_back({"In3.Cu", "copper", 0.035, "", er, lossTangent});
        s.layers.push_back({"dielectric 4", "core", 0.26, "FR4", er, lossTangent});
        s.layers.push_back({"In4.Cu", "copper", 0.035, "", er, lossTangent});
        s.layers.push_back({"dielectric 5", "prepreg", 0.20, "FR4", er, lossTangent});
        s.layers.push_back({"In5.Cu", "copper", 0.035, "", er, lossTangent});
        s.layers.push_back({"dielectric 6", "core", 0.20, "FR4", er, lossTangent});
        s.layers.push_back({"In6.Cu", "copper", 0.035, "", er, lossTangent});
        s.layers.push_back({"dielectric 7", "prepreg", 0.12, "FR4", er, lossTangent});
        s.layers.push_back({"B.Cu", "copper", 0.035, "", er, lossTangent});
    }

    s.layers.push_back({"B.Mask", "Bottom Solder Mask", 0.01, "", 3.5, 0.02});
    double sum = 0.0;
    for (const auto& l : s.layers) sum += l.thicknessMm;
    s.totalThicknessMm = sum;
    return s;
}

PcbStackup standardRogers4350BStackup(int copperLayers) {
    PcbStackup s = standardFr4Stackup(copperLayers, 3.48, 0.0037);
    for (auto& l : s.layers) {
        if (!l.material.empty()) l.material = "RO4350B";
    }
    return s;
}

TraceImpedanceResult computeControlledImpedanceGeometry(
    int copperLayers, bool differential, bool stripline,
    double targetOhms, double pairGapMm, bool rogers4350B) {
    const PcbStackup st = rogers4350B ? standardRogers4350BStackup(copperLayers)
                                      : standardFr4Stackup(copperLayers, 4.5, 0.02);
    const double er = rogers4350B ? 3.48 : 4.5;
    double hOuter = 0.21;
    double bInner = 0.635;
    if (st.copperLayers <= 2) { hOuter = 1.51; bInner = 1.51; }
    else if (st.copperLayers == 4) { hOuter = 0.21; bInner = 1.02; }
    else if (st.copperLayers == 6) { hOuter = 0.15; bInner = 0.635; }
    else { hOuter = 0.12; bInner = 0.435; }

    if (differential) {
        if (stripline) {
            const double w = solveDiffStriplineWidthMm(targetOhms, pairGapMm, bInner, 0.035, er);
            return calcDiffStriplineImpedance(w, pairGapMm, bInner, 0.035, er);
        }
        const double w = solveDiffMicrostripWidthMm(targetOhms, pairGapMm, hOuter, 0.035, er);
        return calcDiffMicrostripImpedance(w, pairGapMm, hOuter, 0.035, er);
    }
    if (stripline) {
        const double w = solveStriplineWidthMm(targetOhms, bInner, 0.035, er);
        return calcStriplineImpedance(w, bInner, 0.035, er);
    }
    const double w = solveMicrostripWidthMm(targetOhms, hOuter, 0.035, er);
    return calcMicrostripImpedance(w, hOuter, 0.035, er);
}

TraceImpedanceResult calcMicrostripImpedance(double widthMm, double heightMm,
                                             double copperThicknessMm, double er) {
    TraceImpedanceResult r;
    r.topology = "microstrip";
    if (widthMm <= 0.0 || heightMm <= 0.0 || er < 1.0) return r;

    const double we = microstripEffectiveWidth(widthMm, heightMm, copperThicknessMm);
    const double u = we / heightMm;

    // Hammerstad & Jensen (1980) accurate within < 0.2% across 0.05 <= u <= 20
    const double a = 1.0 + (1.0 / 49.0) * std::log((std::pow(u, 4.0) + std::pow(u / 52.0, 2.0)) /
                                                   (std::pow(u, 4.0) + 0.432))
                         + (1.0 / 18.7) * std::log(1.0 + std::pow(u / 18.1, 3.0));
    const double b = 0.564 * std::pow((er - 0.9) / (er + 3.0), 0.053);
    const double erEff = 0.5 * (er + 1.0) + 0.5 * (er - 1.0) * std::pow(1.0 + 10.0 / u, -a * b);

    const double fu = 6.0 + (2.0 * kPi - 6.0) * std::exp(-std::pow(30.666 / u, 0.7528));
    const double z0Air = (376.730313668 / (2.0 * kPi)) * std::log(fu / u + std::sqrt(1.0 + 4.0 / (u * u)));
    const double z0 = z0Air / std::sqrt(erEff);

    r.ok = std::isfinite(z0) && z0 > 0.0;
    r.z0Ohms = z0;
    r.zOddOhms = z0;
    r.zEvenOhms = z0;
    r.zDiffOhms = 2.0 * z0;
    r.erEff = erEff;
    r.propDelayPsPerMm = std::sqrt(erEff) / kC0MmPerPs;
    r.traceWidthMm = widthMm;
    r.dielectricHeightMm = heightMm;
    return r;
}

TraceImpedanceResult calcStriplineImpedance(double widthMm, double totalDielectricBMm,
                                            double copperThicknessMm, double er) {
    TraceImpedanceResult r;
    r.topology = "stripline";
    if (widthMm <= 0.0 || totalDielectricBMm <= copperThicknessMm || er < 1.0) return r;

    // Wadell / Cohn / IPC-2141 symmetric stripline formula
    const double b = totalDielectricBMm;
    const double t = std::max(0.0, copperThicknessMm);
    const double x = t / b;
    const double m = 2.0 / (1.0 + (2.0 / 3.0) * (x / (1.0 - x)));
    const double cfTerm = (0.67 * widthMm + 0.8 * t);
    // Use Cohn's exact-asymptotic strip impedance (smooth across narrow and wide traces)
    const double ratio = widthMm / (b - t);
    double z0 = 0.0;
    if (ratio < 0.35) {
        const double de = 0.5 * widthMm * (1.0 + (t / (kPi * widthMm)) * (1.0 + std::log(4.0 * kPi * widthMm / std::max(t, 1e-6))) +
                                           0.551 * std::pow(t / widthMm, 2.0));
        z0 = (60.0 / std::sqrt(er)) * std::log(4.0 * b / (kPi * de));
    } else {
        const double cf = (2.0 / kPi) * std::log(1.0 / (1.0 - x) + 1.0) -
                          (x / kPi) * std::log(1.0 / std::pow(1.0 - x, 2.0) - 1.0);
        z0 = (94.15 / std::sqrt(er)) / (widthMm / (b * (1.0 - x)) + cf);
    }
    (void)m;
    (void)cfTerm;

    r.ok = std::isfinite(z0) && z0 > 0.0;
    r.z0Ohms = z0;
    r.zOddOhms = z0;
    r.zEvenOhms = z0;
    r.zDiffOhms = 2.0 * z0;
    r.erEff = er;
    r.propDelayPsPerMm = std::sqrt(er) / kC0MmPerPs;
    r.traceWidthMm = widthMm;
    r.dielectricHeightMm = b;
    return r;
}

TraceImpedanceResult calcDiffMicrostripImpedance(double widthMm, double spacingMm, double heightMm,
                                                 double copperThicknessMm, double er) {
    TraceImpedanceResult r = calcMicrostripImpedance(widthMm, heightMm, copperThicknessMm, er);
    r.topology = "diff_microstrip";
    if (!r.ok || spacingMm <= 0.0) { r.ok = false; return r; }

    // IPC-2141 / Kirschning edge-coupled microstrip differential coupling factor
    const double kCouple = 0.48 * std::exp(-0.96 * (spacingMm / heightMm));
    r.zOddOhms = r.z0Ohms * (1.0 - kCouple);
    r.zEvenOhms = r.z0Ohms * (1.0 + kCouple);
    r.zDiffOhms = 2.0 * r.zOddOhms;
    r.spacingMm = spacingMm;
    return r;
}

TraceImpedanceResult calcDiffStriplineImpedance(double widthMm, double spacingMm, double totalDielectricBMm,
                                                double copperThicknessMm, double er) {
    TraceImpedanceResult r = calcStriplineImpedance(widthMm, totalDielectricBMm, copperThicknessMm, er);
    r.topology = "diff_stripline";
    if (!r.ok || spacingMm <= 0.0) { r.ok = false; return r; }

    // IPC-2141 symmetric edge-coupled stripline coupling factor
    const double kCouple = 0.347 * std::exp(-2.9 * (spacingMm / totalDielectricBMm));
    r.zOddOhms = r.z0Ohms * (1.0 - kCouple);
    r.zEvenOhms = r.z0Ohms * (1.0 + kCouple);
    r.zDiffOhms = 2.0 * r.zOddOhms;
    r.spacingMm = spacingMm;
    return r;
}

namespace {
template <typename EvalFn>
double bisectWidth(double targetOhms, double loMm, double hiMm, EvalFn&& evalFn) {
    // Impedance decreases monotonically as trace width increases
    double lo = loMm;
    double hi = hiMm;
    for (int i = 0; i < 64; ++i) {
        const double mid = 0.5 * (lo + hi);
        const double z = evalFn(mid);
        if (z > targetOhms) lo = mid;
        else hi = mid;
        if (std::abs(z - targetOhms) < 1e-4) return mid;
    }
    return 0.5 * (lo + hi);
}
} // namespace

double solveMicrostripWidthMm(double targetZ0Ohms, double heightMm, double copperThicknessMm, double er) {
    return bisectWidth(targetZ0Ohms, 0.02, heightMm * 25.0, [&](double w) {
        return calcMicrostripImpedance(w, heightMm, copperThicknessMm, er).z0Ohms;
    });
}

double solveStriplineWidthMm(double targetZ0Ohms, double totalDielectricBMm, double copperThicknessMm, double er) {
    return bisectWidth(targetZ0Ohms, 0.02, totalDielectricBMm * 15.0, [&](double w) {
        return calcStriplineImpedance(w, totalDielectricBMm, copperThicknessMm, er).z0Ohms;
    });
}

double solveDiffMicrostripWidthMm(double targetZdiffOhms, double spacingMm, double heightMm,
                                  double copperThicknessMm, double er) {
    return bisectWidth(targetZdiffOhms, 0.02, heightMm * 25.0, [&](double w) {
        return calcDiffMicrostripImpedance(w, spacingMm, heightMm, copperThicknessMm, er).zDiffOhms;
    });
}

double solveDiffStriplineWidthMm(double targetZdiffOhms, double spacingMm, double totalDielectricBMm,
                                 double copperThicknessMm, double er) {
    return bisectWidth(targetZdiffOhms, 0.02, totalDielectricBMm * 15.0, [&](double w) {
        return calcDiffStriplineImpedance(w, spacingMm, totalDielectricBMm, copperThicknessMm, er).zDiffOhms;
    });
}

} // namespace lab::schematics
