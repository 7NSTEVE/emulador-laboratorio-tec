#include "physics/quantum_tcad.h"

#include "curriculum/json_text.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <sstream>

namespace lab::physics {
namespace {

constexpr double kQ = 1.602176634e-19;
constexpr double kHbar = 1.054571817e-34;
constexpr double kKb = 1.380649e-23;
constexpr double kM0 = 9.1093837015e-31;
constexpr double kEps0 = 8.8541878188e-12;
constexpr double kPi = 3.14159265358979323846;

// Count eigenvalues strictly below lambda for symmetric tridiagonal (diag d, off-diag e)
// using Sturm sequence recurrence.
int sturmCountBelow(const std::vector<double>& d, double offDiag, double lambda) {
    int count = 0;
    const double e2 = offDiag * offDiag;
    double q = d[0] - lambda;
    if (q < 0.0) ++count;
    for (std::size_t i = 1; i < d.size(); ++i) {
        if (std::fabs(q) < 1e-30) q = (q >= 0.0 ? 1e-30 : -1e-30);
        q = (d[i] - lambda) - e2 / q;
        if (q < 0.0) ++count;
    }
    return count;
}

// Compute k-th smallest eigenvalue (0-based) via Sturm bisection
double tridiagEigenvalueSturm(const std::vector<double>& d, double offDiag, int k) {
    double lo = std::numeric_limits<double>::infinity();
    double hi = -std::numeric_limits<double>::infinity();
    const double aOff = std::fabs(offDiag);
    for (double v : d) {
        lo = std::min(lo, v - 2.0 * aOff);
        hi = std::max(hi, v + 2.0 * aOff);
    }
    lo -= 1.0;
    hi += 1.0;
    for (int it = 0; it < 72; ++it) {
        const double mid = 0.5 * (lo + hi);
        if (sturmCountBelow(d, offDiag, mid) <= k) lo = mid;
        else hi = mid;
        if (hi - lo < 1e-12 * std::max(1.0, std::fabs(mid))) break;
    }
    return 0.5 * (lo + hi);
}

// Thomas algorithm for symmetric tridiagonal system (diag - shift, offDiag) * x = rhs
void solveTridiag(const std::vector<double>& d, double offDiag, double shift,
                  const std::vector<double>& rhs, std::vector<double>& x) {
    const std::size_t n = d.size();
    std::vector<double> c(n, 0.0), b(n, 0.0);
    double denom = d[0] - shift;
    if (std::fabs(denom) < 1e-14) denom = 1e-14;
    c[0] = offDiag / denom;
    b[0] = rhs[0] / denom;
    for (std::size_t i = 1; i < n; ++i) {
        denom = (d[i] - shift) - offDiag * c[i - 1];
        if (std::fabs(denom) < 1e-14) denom = (denom >= 0.0 ? 1e-14 : -1e-14);
        c[i] = (i + 1 < n) ? (offDiag / denom) : 0.0;
        b[i] = (rhs[i] - offDiag * b[i - 1]) / denom;
    }
    x.resize(n);
    x[n - 1] = b[n - 1];
    for (int i = static_cast<int>(n) - 2; i >= 0; --i) {
        x[i] = b[i] - c[i] * x[i + 1];
    }
}

// Inverse iteration for eigenvector corresponding to eigenvalue lam
std::vector<double> tridiagEigenvector(const std::vector<double>& d, double offDiag, double lam) {
    const std::size_t n = d.size();
    std::vector<double> v(n, 0.0), nxt(n, 0.0);
    for (std::size_t i = 0; i < n; ++i) {
        v[i] = std::sin(kPi * static_cast<double>(i + 1) / static_cast<double>(n + 1)) + 0.01 * ((i % 2) ? 1.0 : -1.0);
    }
    const double shift = lam + 1e-9;
    for (int it = 0; it < 6; ++it) {
        solveTridiag(d, offDiag, shift, v, nxt);
        double nrm = 0.0;
        for (double val : nxt) nrm += val * val;
        nrm = std::sqrt(std::max(1e-30, nrm));
        for (std::size_t i = 0; i < n; ++i) v[i] = nxt[i] / nrm;
    }
    return v;
}

// Solve 1D Poisson across channel [0, Tsi] with symmetric double-gate / GAA boundary condition V(0)=V(Tsi)=Vs
void solvePoisson1D(const std::vector<double>& rhoCm3, double dz, double epsSi, double vSurf,
                    std::vector<double>& phi) {
    const std::size_t n = rhoCm3.size();
    // -d2phi/dz2 = rho / epsSi -> tridiagonal diag = 2, off = -1
    std::vector<double> d(n, 2.0), rhs(n, 0.0);
    const double coeff = dz * dz / epsSi;
    for (std::size_t i = 0; i < n; ++i) {
        rhs[i] = coeff * rhoCm3[i];
    }
    rhs[0] += vSurf;
    rhs[n - 1] += vSurf;
    solveTridiag(d, -1.0, 0.0, rhs, phi);
}

struct NodeSpec {
    double defaultLgNm = 12.0;
    double defaultTsiNm = 5.0;
    double defaultEotNm = 0.8;
    double defaultVddV = 0.70;
    double lambdaNatScale = 1.0; // GAAFET has tighter electrostatics than FinFET
};

NodeSpec resolveNodeSpec(const std::string& node, const std::string& arch) {
    NodeSpec s;
    if (node == "7nm") { s.defaultLgNm = 18.0; s.defaultTsiNm = 6.5; s.defaultEotNm = 0.95; s.defaultVddV = 0.75; }
    else if (node == "5nm") { s.defaultLgNm = 15.0; s.defaultTsiNm = 5.5; s.defaultEotNm = 0.85; s.defaultVddV = 0.72; }
    else if (node == "2nm") { s.defaultLgNm = 10.0; s.defaultTsiNm = 4.2; s.defaultEotNm = 0.65; s.defaultVddV = 0.65; }
    else { s.defaultLgNm = 12.0; s.defaultTsiNm = 5.0; s.defaultEotNm = 0.75; s.defaultVddV = 0.70; }
    s.lambdaNatScale = (arch == "gaafet") ? 0.78 : 1.0;
    return s;
}

double fermiLog1pExp(double x) {
    if (x > 35.0) return x;
    if (x < -35.0) return std::exp(x);
    return std::log1p(std::exp(x));
}

} // namespace

QuantumTcadResult simulateQuantumTcad(const QuantumTcadParams& params) {
    QuantumTcadResult r;
    r.node = params.node.empty() ? "3nm" : params.node;
    r.architecture = params.architecture.empty() ? "gaafet" : params.architecture;
    r.channelMaterial = params.channelMaterial.empty() ? "Si" : params.channelMaterial;
    if (r.architecture != "finfet" && r.architecture != "gaafet") {
        r.error = "Arquitectura TCAD invalida (use finfet o gaafet): " + r.architecture;
        return r;
    }
    if (params.tempK < 50.0 || params.tempK > 600.0 || params.eotNm < 0.3 || params.eotNm > 5.0) {
        r.error = "Temperatura o EOT fuera de rango fisico";
        return r;
    }

    const auto spec = resolveNodeSpec(r.node, r.architecture);
    r.gateLengthNm = params.gateLengthNm > 0.0 ? params.gateLengthNm : spec.defaultLgNm;
    r.channelThicknessNm = params.channelThicknessNm > 0.0 ? params.channelThicknessNm : spec.defaultTsiNm;
    r.eotNm = params.eotNm > 0.0 ? params.eotNm : spec.defaultEotNm;

    const int N = std::clamp(params.gridPoints, 24, 128);
    const int nSub = std::clamp(params.numSubbands, 2, 6);
    const double tSi = r.channelThicknessNm * 1e-9;
    const double dz = tSi / static_cast<double>(N + 1);
    const double epsSi = (r.channelMaterial == "SiGe" ? 12.6 : 11.7) * kEps0;
    const double epsOx = 3.9 * kEps0; // EOT referenced to SiO2
    const double cox = epsOx / (r.eotNm * 1e-9);
    const double mEffZ = (r.channelMaterial == "SiGe" ? 0.85 : 0.916) * kM0; // longitudinal mass (Delta2 valley)
    const double mDos = (r.channelMaterial == "SiGe" ? 0.17 : 0.19) * kM0;   // DOS transverse mass
    const double gValley = 2.0; // lowest 2-fold degenerate valley
    const double kT = kKb * params.tempK;
    const double kTev = kT / kQ;
    const double tHopEv = (kHbar * kHbar) / (2.0 * mEffZ * dz * dz) / kQ; // kinetic hopping in eV
    const double dos2D = gValley * mDos * kT / (kPi * kHbar * kHbar);     // 1/m^2 per ln(1+exp)
    const double Na = params.acceptorDopingCm3 * 1e6;                     // m^-3

    r.zGridNm.resize(N);
    for (int i = 0; i < N; ++i) r.zGridNm[i] = (i + 1) * dz * 1e9;

    // Self-consistent 1D Schrodinger-Poisson at strong inversion (Vgs = Vdd)
    const double vdd = params.vddV > 0.2 ? params.vddV : spec.defaultVddV;
    const double vFb = 0.08;
    const double vSurfTarget = std::max(0.1, vdd - vFb);

    std::vector<double> phi(N, vSurfTarget * 0.85);
    std::vector<double> nConc(N, 0.0);
    std::vector<double> subE(nSub, 0.0);
    std::vector<std::vector<double>> psi(nSub);

    const double efEv = 0.0; // Fermi reference at source
    const double ecBulkEv = 0.56; // Si midgap -> Ec offset (eV)

    for (int it = 0; it < 40; ++it) {
        r.spIterations = it + 1;
        std::vector<double> diag(N, 0.0);
        for (int i = 0; i < N; ++i) {
            const double uEv = ecBulkEv - phi[i];
            diag[i] = 2.0 * tHopEv + uEv;
        }
        std::fill(nConc.begin(), nConc.end(), 0.0);
        for (int k = 0; k < nSub; ++k) {
            subE[k] = tridiagEigenvalueSturm(diag, -tHopEv, k);
            psi[k] = tridiagEigenvector(diag, -tHopEv, subE[k]);
            const double occ = dos2D * fermiLog1pExp((efEv - subE[k]) / kTev);
            for (int i = 0; i < N; ++i) {
                nConc[i] += occ * (psi[k][i] * psi[k][i]) / dz;
            }
        }
        // Surface potential from gate charge balance: Qinv/2 per gate
        double nSheet = 0.0;
        for (int i = 0; i < N; ++i) nSheet += nConc[i] * dz;
        const double vOxDrop = (0.5 * kQ * (nSheet + Na * tSi)) / cox;
        const double vSurf = std::clamp(vSurfTarget - vOxDrop, 0.02, vSurfTarget);

        std::vector<double> rho(N, 0.0);
        for (int i = 0; i < N; ++i) rho[i] = -kQ * (nConc[i] + Na);
        std::vector<double> phiNew;
        solvePoisson1D(rho, dz, epsSi, vSurf, phiNew);

        double maxDiff = 0.0;
        const double mix = 0.30;
        for (int i = 0; i < N; ++i) {
            const double d = phiNew[i] - phi[i];
            maxDiff = std::max(maxDiff, std::fabs(d));
            phi[i] += mix * d;
        }
        if (maxDiff < 1e-4) {
            r.spConverged = true;
            break;
        }
    }

    r.subbandEnergiesEv = subE;
    r.groundSubbandEv = subE[0];
    r.secondSubbandEv = (nSub >= 2) ? subE[1] : subE[0];
    r.chargeDensityM3 = nConc;

    // Quantum charge centroid <z> measured from nearest gate oxide interface (half-channel)
    double numZ = 0.0, denZ = 0.0;
    for (int i = 0; i < N / 2; ++i) {
        numZ += r.zGridNm[i] * nConc[i];
        denZ += nConc[i];
    }
    r.quantumCentroidNm = (denZ > 0.0) ? (numZ / denZ) : (0.25 * r.channelThicknessNm);

    // Bohm quantum potential (Density-Gradient) peak: Q_Bohm = -(hbar^2 / (6 m*)) * (d2 sqrt(n) / dz2) / sqrt(n)
    double bohmPeak = 0.0;
    for (int i = 1; i + 1 < N; ++i) {
        const double s0 = std::sqrt(std::max(1.0, nConc[i - 1]));
        const double s1 = std::sqrt(std::max(1.0, nConc[i]));
        const double s2 = std::sqrt(std::max(1.0, nConc[i + 1]));
        const double lap = (s0 - 2.0 * s1 + s2) / (dz * dz);
        const double qbEv = std::fabs(-(kHbar * kHbar / (6.0 * mEffZ)) * (lap / std::max(1.0, s1)) / kQ);
        if (std::isfinite(qbEv)) bohmPeak = std::max(bohmPeak, qbEv);
    }
    r.bohmPotentialPeakEv = std::min(bohmPeak, 2.0);

    // Quantum confinement threshold shift: DeltaVth = E0_conf / q (analytic square-well + SP correction)
    const double eConfWellEv = (kHbar * kHbar * kPi * kPi) / (2.0 * mEffZ * tSi * tSi) / kQ;
    r.quantumDeltaVthMv = eConfWellEv * 1000.0 + (r.quantumCentroidNm * 1e-9 * kQ * 1e16 / epsSi) * 1000.0;

    // Compact top-of-barrier Landauer-inspired model, not a NEGF solver.
    // Natural electrostatic scaling length lambda = sqrt((epsSi / (2*epsOx)) * tSi * eot) * archScale
    const double lambdaNm = std::sqrt((11.7 / (2.0 * 3.9)) * r.channelThicknessNm * r.eotNm) * spec.lambdaNatScale;
    const double sceFactor = std::exp(-r.gateLengthNm / (2.0 * std::max(0.5, lambdaNm)));
    const double idealityN = 1.0 + 1.8 * sceFactor;
    const double diblVperV = 0.025 + 0.55 * sceFactor;
    const double vth0 = 0.24 + 0.001 * r.quantumDeltaVthMv;
    // Quasi-ballistic transmission coefficient T_bal = lambda_mfp / (lambda_mfp + L_eff)
    const double mfpNm = (r.channelMaterial == "SiGe") ? 24.0 : 18.0;
    const double tBallistic = mfpNm / (mfpNm + 0.35 * r.gateLengthNm);
    // Thermal injection velocity v_inj ~ sqrt(2 kT / (pi m_c)) ~ 1.2e5 m/s
    const double vInj = std::sqrt(2.0 * kT / (kPi * mDos));
    // Quantum ballistic sheet current prefactor (A/m = uA/um)
    const double cEff = 1.0 / (1.0 / cox + (r.quantumCentroidNm * 1e-9) / epsSi);
    const double nGates = (r.architecture == "gaafet") ? 2.4 : 2.0; // GAA wraps all 4 sides

    auto evalNegfCurrentUAperUm = [&](double vgs, double vds) -> double {
        // Top-of-the-barrier potential U_top shifted by gate control & DIBL
        const double vthEff = vth0 - diblVperV * vds;
        const double etaS = (vgs - vthEff) / (idealityN * kTev);
        const double etaD = (vgs - vthEff - vds) / (idealityN * kTev);
        // Landauer integral over thermal modes: I = (2q/h) * M_modes * T_bal * kT * [ln(1+e^etaS) - ln(1+e^etaD)]
        // Matched to charge-sheet C_eff * v_inj at strong inversion for quantitative uA/um accuracy
        const double qTop = nGates * cEff * idealityN * kTev * fermiLog1pExp(etaS);
        const double qRev = nGates * cEff * idealityN * kTev * fermiLog1pExp(etaD);
        const double idAm = tBallistic * vInj * std::max(0.0, qTop - qRev);
        return idAm; // 1 A/m == 1 uA/um!
    };

    const double vdsLow = 0.05;
    const double vdsHigh = vdd;
    for (int i = 0; i <= 14; ++i) {
        const double vg = vdd * (static_cast<double>(i) / 14.0);
        r.idVgsLowVds.push_back({vg, vdsLow, evalNegfCurrentUAperUm(vg, vdsLow)});
        r.idVgsHighVds.push_back({vg, vdsHigh, evalNegfCurrentUAperUm(vg, vdsHigh)});
    }
    for (double vg : {0.35, 0.55, vdd}) {
        for (int i = 0; i <= 8; ++i) {
            const double vd = vdd * (static_cast<double>(i) / 8.0);
            r.idVdsFamily.push_back({vg, vd, evalNegfCurrentUAperUm(vg, vd)});
        }
    }

    // Extract Vth (constant-current criterion I = 1.0 uA/um), SS (mV/dec), DIBL (mV/V), Ion/Ioff
    auto findVth = [&](double vds) -> double {
        double lo = -0.2, hi = 1.0;
        for (int it = 0; it < 48; ++it) {
            const double mid = 0.5 * (lo + hi);
            if (evalNegfCurrentUAperUm(mid, vds) < 1.0) lo = mid;
            else hi = mid;
        }
        return 0.5 * (lo + hi);
    };
    const double vthLow = findVth(vdsLow);
    const double vthHigh = findVth(vdsHigh);
    r.vthV = vthHigh;
    r.diblMvPerV = (vthLow - vthHigh) / std::max(1e-6, vdsHigh - vdsLow) * 1000.0;

    const double iSub1 = std::max(1e-18, evalNegfCurrentUAperUm(0.05, vdsHigh));
    const double iSub2 = std::max(1e-18, evalNegfCurrentUAperUm(0.15, vdsHigh));
    r.subthresholdSwingMvDec = (100.0) / std::max(1e-9, std::log10(iSub2 / iSub1));

    r.iOnUAperUm = evalNegfCurrentUAperUm(vdd, vdsHigh);
    r.iOffNAperUm = evalNegfCurrentUAperUm(0.0, vdsHigh) * 1e3; // uA/um -> nA/um
    r.onOffRatio = (r.iOffNAperUm > 1e-12) ? (r.iOnUAperUm * 1e3 / r.iOffNAperUm) : 1e9;
    r.ok = r.spConverged && std::isfinite(r.vthV) && r.subthresholdSwingMvDec >= 59.0 && r.iOnUAperUm > 10.0;
    return r;
}

std::string quantumTcadResultToJson(const QuantumTcadResult& r) {
    using namespace curriculum::detail;
    std::ostringstream os;
    os << "{\"schema\":\"lab.quantum-tcad/1\",\"ok\":" << boolean(r.ok)
       << ",\"transportModel\":\"compact_landauer_top_of_barrier\",\"negfSolved\":false"
       << ",\"error\":" << q(r.error)
       << ",\"node\":" << q(r.node)
       << ",\"architecture\":" << q(r.architecture)
       << ",\"channelMaterial\":" << q(r.channelMaterial)
       << ",\"gateLengthNm\":" << r.gateLengthNm
       << ",\"channelThicknessNm\":" << r.channelThicknessNm
       << ",\"eotNm\":" << r.eotNm
       << ",\"spIterations\":" << r.spIterations
       << ",\"spConverged\":" << boolean(r.spConverged)
       << ",\"groundSubbandEv\":" << r.groundSubbandEv
       << ",\"secondSubbandEv\":" << r.secondSubbandEv
       << ",\"quantumCentroidNm\":" << r.quantumCentroidNm
       << ",\"quantumDeltaVthMv\":" << r.quantumDeltaVthMv
       << ",\"bohmPotentialPeakEv\":" << r.bohmPotentialPeakEv
       << ",\"vthV\":" << r.vthV
       << ",\"subthresholdSwingMvDec\":" << r.subthresholdSwingMvDec
       << ",\"diblMvPerV\":" << r.diblMvPerV
       << ",\"iOnUAperUm\":" << r.iOnUAperUm
       << ",\"iOffNAperUm\":" << r.iOffNAperUm
       << ",\"onOffRatio\":" << r.onOffRatio
       << ",\"idVgsPoints\":" << r.idVgsHighVds.size()
       << ",\"idVdsPoints\":" << r.idVdsFamily.size() << "}";
    return os.str();
}

} // namespace lab::physics
