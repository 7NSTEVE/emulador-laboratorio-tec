#include "physics/multidomain_engines.h"

#include "curriculum/json_text.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <initializer_list>
#include <limits>
#include <numbers>
#include <sstream>
#include <utility>

namespace lab::physics {
namespace {

constexpr double kEps0 = 8.8541878128e-12;
constexpr double kMu0 = 4.0 * std::numbers::pi * 1e-7;

} // namespace

// ============================================================================
// 1. 2D Electromagnetism (Red-Black SOR Laplace/Poisson & Biot-Savart/Helmholtz)
// ============================================================================

Em2dElectrostaticResult solveElectrostatic2D(const std::string& mode, int gridN, double voltageV, double er,
                                             double rhoCm3) {
    Em2dElectrostaticResult res;
    res.mode = mode;
    if (!std::isfinite(voltageV) || !std::isfinite(er) || !std::isfinite(rhoCm3)) {
        res.error = "Parametros electrostaticos no finitos";
        return res;
    }
    const bool charged = rhoCm3 != 0.0;
    if (er < 1.0 || (charged && mode != "parallel_plate")) {
        res.error = "Se requiere permitividad relativa >= 1 y la carga solo se admite entre placas";
        return res;
    }
    // Laplace is linear. Solve at unit bias so zero bias does not imply zero
    // differential capacitance and tiny bias does not trip an absolute residual.
    if (!charged && voltageV != 1.0) {
        res = solveElectrostatic2D(mode, gridN, 1.0, er, 0.0);
        if (!res.ok) return res;
        res.maxResidual *= std::abs(voltageV);
        res.maxEFieldVm *= std::abs(voltageV);
        res.storedEnergyJm = res.storedEnergyJm * voltageV * voltageV;
        for (auto& phi : res.midlinePotentialV) phi *= voltageV;
        if (!std::isfinite(res.storedEnergyJm) || !std::isfinite(res.maxEFieldVm)) {
            res.ok = false;
            res.error = "Magnitudes electrostaticas fuera de rango";
        }
        return res;
    }
    const int N = std::clamp(gridN, 25, 129);
    res.nx = N;
    res.ny = N;
    const double epsR = er;

    std::vector<double> phi(static_cast<std::size_t>(N * N), 0.0);
    std::vector<std::uint8_t> fixed(static_cast<std::size_t>(N * N), 0);
    auto idx = [&](int x, int y) -> std::size_t { return static_cast<std::size_t>(y * N + x); };

    const double h = 1.0 / static_cast<double>(N - 1);

    if (mode == "parallel_plate") {
        // Top boundary y = N-1 -> V, Bottom boundary y = 0 -> 0, Left/Right Neumann (dphi/dx = 0)
        for (int x = 0; x < N; ++x) {
            phi[idx(x, 0)] = 0.0; fixed[idx(x, 0)] = 1;
            phi[idx(x, N - 1)] = voltageV; fixed[idx(x, N - 1)] = 1;
        }
        // Constant initial guess: do not seed SOR with the exact solution.
        for (int y = 1; y < N - 1; ++y) {
            for (int x = 0; x < N; ++x) phi[idx(x, y)] = 0.5 * voltageV;
        }
        // div(eps * grad(phi)) = -rho. The same five-point stencil handles
        // signed uniform charge and the original source-free Laplace case.
        const double source = rhoCm3 / (kEps0 * epsR);
        if (!std::isfinite(source)) {
            res.error = "Densidad de carga fuera de rango";
            return res;
        }
        const double sourceStep = h * h * source;
        const double omega = 2.0 / (1.0 + std::sin(std::numbers::pi * h));
        const double tolerance = 1e-12 * std::max(std::abs(voltageV), std::abs(source));
        double maxRes = std::numeric_limits<double>::infinity();
        int iter = 0;
        for (; iter < 4000 && maxRes > tolerance; ++iter) {
            maxRes = 0.0;
            for (int color = 0; color < 2; ++color) {
                for (int y = 1; y < N - 1; ++y) {
                    for (int x = 0; x < N; ++x) {
                        if (((x + y) & 1) != color) continue;
                        const int xm = std::max(0, x - 1);
                        const int xp = std::min(N - 1, x + 1);
                        const double avg = 0.25 * (phi[idx(xm, y)] + phi[idx(xp, y)] +
                                                   phi[idx(x, y - 1)] + phi[idx(x, y + 1)] + sourceStep);
                        const double diff = avg - phi[idx(x, y)];
                        phi[idx(x, y)] += omega * diff;
                        maxRes = std::max(maxRes, std::abs(diff));
                    }
                }
            }
        }
        res.iterations = iter;
        res.maxResidual = maxRes;
        if (maxRes > tolerance) {
            res.error = "El problema de placas no convergio en 4000 iteraciones";
            return res;
        }

        // Compute E = -grad(phi) and stored energy per unit depth W_e = 0.5 * eps * int |E|^2 dA
        double energy = 0.0;
        double maxE = 0.0;
        for (int y = 0; y < N - 1; ++y) {
            for (int x = 0; x < N - 1; ++x) {
                const double ex = -0.5 * ((phi[idx(x + 1, y)] - phi[idx(x, y)]) + (phi[idx(x + 1, y + 1)] - phi[idx(x, y + 1)])) / h;
                const double ey = -0.5 * ((phi[idx(x, y + 1)] - phi[idx(x, y)]) + (phi[idx(x + 1, y + 1)] - phi[idx(x + 1, y)])) / h;
                const double e2 = ex * ex + ey * ey;
                maxE = std::max(maxE, std::sqrt(e2));
                energy += 0.5 * kEps0 * epsR * e2 * (h * h);
            }
        }
        if (!std::isfinite(energy)) {
            res.error = "Energia electrostatica fuera de rango";
            return res;
        }
        if (charged) {
            // E varies across the gap. Include both conductor faces via
            // second-order one-sided derivatives, not just cell centres.
            for (int x = 0; x < N; ++x) {
                const double bottom = (-3.0 * phi[idx(x, 0)] + 4.0 * phi[idx(x, 1)] - phi[idx(x, 2)]) / (2.0 * h);
                const double top = (3.0 * phi[idx(x, N-1)] - 4.0 * phi[idx(x, N-2)] + phi[idx(x, N-3)]) / (2.0 * h);
                maxE = std::max({maxE, std::abs(bottom), std::abs(top)});
            }
            // W includes space-charge energy even at V=0. Superposition:
            // the differential C at fixed rho is the unit bias Laplace response.
            const auto unit = solveElectrostatic2D(mode, N, 1.0, er, 0.0);
            if (!unit.ok) { res.error = unit.error; return res; }
            res.capacitanceNumericalFm = unit.capacitanceNumericalFm;
        } else {
            res.capacitanceNumericalFm = 2.0 * energy; // unit bias Laplace
        }
        res.maxEFieldVm = maxE;
        res.storedEnergyJm = energy;
        // Domain W = 1.0, d = 1.0 -> C' = eps0 * er * (W/d) = eps0 * er
        res.capacitanceAnalyticalFm = kEps0 * epsR * 1.0;
        res.relErrorPct = std::abs(res.capacitanceNumericalFm - res.capacitanceAnalyticalFm) / res.capacitanceAnalyticalFm * 100.0;
        for (int y = 0; y < N; ++y) res.midlinePotentialV.push_back(phi[idx(N / 2, y)]);
        res.ok = true;
        return res;
    }

    if (mode == "coax") {
        // Coaxial cross-section on [-1, 1] x [-1, 1]: inner r <= a=0.25 at V, outer r >= b=0.85 at 0
        // Use N >= 129 and Shortley-Weller cut-cell exact boundary weights for < 1% accuracy.
        const int Nc = std::max(N, 129);
        res.nx = Nc; res.ny = Nc;
        phi.assign(static_cast<std::size_t>(Nc * Nc), 0.0);
        fixed.assign(static_cast<std::size_t>(Nc * Nc), 0);
        auto cidx = [&](int x, int y) -> std::size_t { return static_cast<std::size_t>(y * Nc + x); };

        const double a = 0.25;
        const double b = 0.85;
        const double dh = 2.0 / static_cast<double>(Nc - 1);
        for (int y = 0; y < Nc; ++y) {
            const double py = -1.0 + y * dh;
            for (int x = 0; x < Nc; ++x) {
                const double px = -1.0 + x * dh;
                const double r = std::hypot(px, py);
                if (r <= a) { phi[cidx(x, y)] = voltageV; fixed[cidx(x, y)] = 1; }
                else if (r >= b) { phi[cidx(x, y)] = 0.0; fixed[cidx(x, y)] = 1; }
                else { phi[cidx(x, y)] = voltageV * std::log(b / r) / std::log(b / a) * 0.85; }
            }
        }
        auto segDist = [&](double x0, double y0, double dx, double dy, double& bndVal) -> double {
            // Distance fraction theta in (0, 1] from (x0,y0) toward (x0+dx, y0+dy) to circle r=a or r=b
            const double x1 = x0 + dx, y1 = y0 + dy;
            const double r1 = std::hypot(x1, y1);
            if (r1 > a && r1 < b) return 1.0;
            const double targetR = (r1 <= a) ? a : b;
            bndVal = (r1 <= a) ? voltageV : 0.0;
            // Solve |(x0,y0) + t*(dx,dy)|^2 = targetR^2 for t in [0,1]
            const double qa = dx * dx + dy * dy;
            const double qb = 2.0 * (x0 * dx + y0 * dy);
            const double qc = x0 * x0 + y0 * y0 - targetR * targetR;
            const double disc = std::max(0.0, qb * qb - 4.0 * qa * qc);
            const double t1 = (-qb - std::sqrt(disc)) / (2.0 * qa);
            const double t2 = (-qb + std::sqrt(disc)) / (2.0 * qa);
            double t = 1.0;
            if (t1 >= 0.0 && t1 <= 1.0) t = t1;
            else if (t2 >= 0.0 && t2 <= 1.0) t = t2;
            return std::clamp(t, 0.05, 1.0);
        };
        const double omega = 1.85;
        double maxRes = 1.0;
        int iter = 0;
        constexpr double tolerance = 1e-10;
        for (; iter < 4000 && maxRes > tolerance; ++iter) {
            maxRes = 0.0;
            for (int color = 0; color < 2; ++color) {
                for (int y = 1; y < Nc - 1; ++y) {
                    const double py = -1.0 + y * dh;
                    for (int x = 1; x < Nc - 1; ++x) {
                        if (fixed[cidx(x, y)] || ((x + y) & 1) != color) continue;
                        const double px = -1.0 + x * dh;
                        double vW = phi[cidx(x - 1, y)], vE = phi[cidx(x + 1, y)];
                        double vS = phi[cidx(x, y - 1)], vN = phi[cidx(x, y + 1)];
                        const double hW = fixed[cidx(x - 1, y)] ? segDist(px, py, -dh, 0.0, vW) : 1.0;
                        const double hE = fixed[cidx(x + 1, y)] ? segDist(px, py,  dh, 0.0, vE) : 1.0;
                        const double hS = fixed[cidx(x, y - 1)] ? segDist(px, py, 0.0, -dh, vS) : 1.0;
                        const double hN = fixed[cidx(x, y + 1)] ? segDist(px, py, 0.0,  dh, vN) : 1.0;
                        const double wW = 2.0 / (hW * (hW + hE));
                        const double wE = 2.0 / (hE * (hW + hE));
                        const double wS = 2.0 / (hS * (hS + hN));
                        const double wN = 2.0 / (hN * (hS + hN));
                        const double newVal = (wW * vW + wE * vE + wS * vS + wN * vN) / (wW + wE + wS + wN);
                        const double diff = newVal - phi[cidx(x, y)];
                        phi[cidx(x, y)] += omega * diff;
                        maxRes = std::max(maxRes, std::abs(diff));
                    }
                }
            }
        }
        res.iterations = iter;
        res.maxResidual = maxRes;
        if (maxRes > tolerance) {
            res.error = "La geometria coaxial no convergio en 4000 iteraciones";
            return res;
        }
        // Gauss's law flux integral on mid-radius circle r_mid = sqrt(a*b) for exact Q = eps * oint E_r dS
        const double rMid = std::sqrt(a * b);
        auto samplePhi = [&](double x, double y) -> double {
            const double gx = (x + 1.0) / dh;
            const double gy = (y + 1.0) / dh;
            const int ix = std::clamp(static_cast<int>(std::floor(gx)), 0, Nc - 2);
            const int iy = std::clamp(static_cast<int>(std::floor(gy)), 0, Nc - 2);
            const double tx = gx - ix, ty = gy - iy;
            return (1.0 - tx) * (1.0 - ty) * phi[cidx(ix, iy)] +
                   tx * (1.0 - ty) * phi[cidx(ix + 1, iy)] +
                   (1.0 - tx) * ty * phi[cidx(ix, iy + 1)] +
                   tx * ty * phi[cidx(ix + 1, iy + 1)];
        };
        constexpr int kAng = 360;
        const double dTh = 2.0 * std::numbers::pi / static_cast<double>(kAng);
        const double dr = dh;
        double flux = 0.0;
        double maxE = 0.0;
        for (int k = 0; k < kAng; ++k) {
            const double th = (static_cast<double>(k) + 0.5) * dTh;
            const double erField = -(samplePhi((rMid + 0.5 * dr) * std::cos(th), (rMid + 0.5 * dr) * std::sin(th)) -
                                     samplePhi((rMid - 0.5 * dr) * std::cos(th), (rMid - 0.5 * dr) * std::sin(th))) / dr;
            flux += erField * (rMid * dTh);
            maxE = std::max(maxE, std::abs(erField));
        }
        // The Gauss contour is not where |E| peaks. Evaluate the inner
        // conductor face on a grid-aligned radius, one-sided third order.
        const int face = Nc / 2 + static_cast<int>(std::lround(a / dh));
        const auto at = [&](int offset) { return phi[cidx(face + offset, Nc / 2)]; };
        const double surface = (-11. * at(0) + 18. * at(1) - 9. * at(2) + 2. * at(3)) / (6. * dh);
        const double qPerM = kEps0 * epsR * flux;
        res.maxEFieldVm = std::max(maxE, std::abs(surface));
        res.storedEnergyJm = 0.5 * qPerM * voltageV;
        res.capacitanceNumericalFm = qPerM; // unit bias Laplace
        res.capacitanceAnalyticalFm = (2.0 * std::numbers::pi * kEps0 * epsR) / std::log(b / a);
        res.relErrorPct = std::abs(res.capacitanceNumericalFm - res.capacitanceAnalyticalFm) / res.capacitanceAnalyticalFm * 100.0;
        for (int x = Nc / 2; x < Nc; ++x) res.midlinePotentialV.push_back(phi[cidx(x, Nc / 2)]);
        res.ok = true;
        return res;
    }

    res.error = "Modo electrostatico 2D desconocido (use parallel_plate o coax)";
    return res;
}

std::string em2dElectrostaticToJson(const Em2dElectrostaticResult& r) {
    using namespace curriculum::detail;
    std::ostringstream os;
    os << "{\"schema\":\"tec.em2d-electrostatic/4.0\",\"ok\":" << boolean(r.ok)
       << ",\"error\":" << q(r.error)
       << ",\"mode\":" << q(r.mode)
       << ",\"nx\":" << r.nx << ",\"ny\":" << r.ny
       << ",\"iterations\":" << r.iterations
       << ",\"maxResidual\":" << num(r.maxResidual)
       << ",\"maxEFieldVm\":" << num(r.maxEFieldVm)
       << ",\"storedEnergyJm\":" << num(r.storedEnergyJm)
       << ",\"capacitanceNumericalFm\":" << num(r.capacitanceNumericalFm)
       << ",\"capacitanceAnalyticalFm\":" << num(r.capacitanceAnalyticalFm)
       << ",\"relErrorPct\":" << num(r.relErrorPct) << "}";
    return os.str();
}

Em2dMagnetostaticResult solveMagnetostatic2D(const std::string& mode, double currentA, double radiusM, int turns) {
    Em2dMagnetostaticResult res;
    res.mode = mode;
    if (!std::isfinite(currentA) || !std::isfinite(radiusM) || radiusM <= 0.0 || turns <= 0) {
        res.error = "Se requieren corriente finita y radio y espiras positivos";
        return res;
    }
    const double R = radiusM;
    const int N = turns;
    const auto finish = [&] {
        const auto finite = [](double value) { return std::isfinite(value); };
        res.ok = finite(res.bCenterT) && finite(res.bAnalyticalT) && finite(res.relErrorPct) &&
                 finite(res.uniformityPct) && std::all_of(res.axisPosM.begin(), res.axisPosM.end(), finite) &&
                 std::all_of(res.axisFieldT.begin(), res.axisFieldT.end(), finite);
        if (!res.ok) res.error = "Magnitud magnetostatica fuera de rango";
    };

    auto loopBz = [&](double zObs, double zCoil) -> double {
        // Direct numerical Biot-Savart integration around the circular filament (360 segments)
        constexpr int kSegs = 360;
        const double dTheta = 2.0 * std::numbers::pi / static_cast<double>(kSegs);
        double bz = 0.0;
        const double dz = zObs - zCoil;
        for (int i = 0; i < kSegs; ++i) {
            const double th = (static_cast<double>(i) + 0.5) * dTheta;
            // dl = R dTheta (-sin th, cos th, 0); r_vec = (0,0,dz) - (R cos th, R sin th, 0)
            // (dl x r)_z = dl_x * r_y - dl_y * r_x = R^2 dTheta (sin^2 + cos^2) = R^2 dTheta
            const double rx = -R * std::cos(th);
            const double ry = -R * std::sin(th);
            const double dlx = -R * std::sin(th) * dTheta;
            const double dly = R * std::cos(th) * dTheta;
            const double r3 = std::pow(rx * rx + ry * ry + dz * dz, 1.5);
            bz += (dlx * ry - dly * rx) / r3;
        }
        return (kMu0 * static_cast<double>(N) * currentA / (4.0 * std::numbers::pi)) * bz;
    };

    if (mode == "wire") {
        // Finite straight wire Biot-Savart along z in [-L, L] with L = 500 * R at distance r = R
        constexpr int kSegs = 2000;
        const double L = 500.0 * R;
        const double dz = (2.0 * L) / static_cast<double>(kSegs);
        double bphi = 0.0;
        for (int i = 0; i < kSegs; ++i) {
            const double z = -L + (static_cast<double>(i) + 0.5) * dz;
            const double r3 = std::pow(R * R + z * z, 1.5);
            bphi += (R * dz) / r3;
        }
        res.bCenterT = (kMu0 * currentA / (4.0 * std::numbers::pi)) * bphi;
        res.bAnalyticalT = (kMu0 * currentA) / (2.0 * std::numbers::pi * R);
        res.relErrorPct = std::abs(res.bCenterT - res.bAnalyticalT) / std::max(1e-18, std::abs(res.bAnalyticalT)) * 100.0;
        finish();
        return res;
    }

    if (mode == "loop") {
        res.bCenterT = loopBz(0.0, 0.0);
        res.bAnalyticalT = (kMu0 * static_cast<double>(N) * currentA) / (2.0 * R);
        res.relErrorPct = std::abs(res.bCenterT - res.bAnalyticalT) / std::max(1e-18, std::abs(res.bAnalyticalT)) * 100.0;
        for (int i = -10; i <= 10; ++i) {
            const double z = R * 0.15 * static_cast<double>(i);
            res.axisPosM.push_back(z);
            res.axisFieldT.push_back(loopBz(z, 0.0));
        }
        finish();
        return res;
    }

    if (mode == "helmholtz") {
        // Coils at z = -R/2 and z = +R/2
        res.bCenterT = loopBz(0.0, -0.5 * R) + loopBz(0.0, 0.5 * R);
        res.bAnalyticalT = std::pow(0.8, 1.5) * kMu0 * static_cast<double>(N) * currentA / R;
        res.relErrorPct = std::abs(res.bCenterT - res.bAnalyticalT) / std::max(1e-18, std::abs(res.bAnalyticalT)) * 100.0;
        double maxDev = 0.0;
        for (int i = -10; i <= 10; ++i) {
            const double z = R * 0.02 * static_cast<double>(i); // [-0.2R, +0.2R]
            const double bz = loopBz(z, -0.5 * R) + loopBz(z, 0.5 * R);
            res.axisPosM.push_back(z);
            res.axisFieldT.push_back(bz);
            maxDev = std::max(maxDev, std::abs(bz - res.bCenterT) / std::max(1e-18, std::abs(res.bCenterT)));
        }
        res.uniformityPct = maxDev * 100.0;
        finish();
        return res;
    }

    res.error = "Modo magnetostatico desconocido (use wire, loop o helmholtz)";
    return res;
}

std::string em2dMagnetostaticToJson(const Em2dMagnetostaticResult& r) {
    using namespace curriculum::detail;
    std::ostringstream os;
    os << "{\"schema\":\"tec.em2d-magnetostatic/4.0\",\"ok\":" << boolean(r.ok)
       << ",\"error\":" << q(r.error)
       << ",\"mode\":" << q(r.mode)
       << ",\"bCenterT\":" << num(r.bCenterT)
       << ",\"bAnalyticalT\":" << num(r.bAnalyticalT)
       << ",\"relErrorPct\":" << num(r.relErrorPct)
       << ",\"uniformityPct\":" << num(r.uniformityPct) << "}";
    return os.str();
}

// ============================================================================
// 2. Coupled Electromechanical DC Machine (Electrical + Mechanical + Thermal)
// ============================================================================

namespace {
bool finiteValues(std::initializer_list<double> values) {
    return std::all_of(values.begin(), values.end(), [](double v) { return std::isfinite(v); });
}
} // namespace

DcMotorResult simulateDcMotorCoupled(const DcMotorParams& p) {
    DcMotorResult res;
    if (!finiteValues({p.vaV, p.raOhms, p.laH, p.keVsRad, p.ktNmA, p.jKgM2, p.bNmsRad,
                       p.loadTorqueNm, p.rThKW, p.cThJK, p.tAmbC, p.tMaxC, p.durationS, p.dtS}) ||
        p.raOhms <= 0.0 || p.laH <= 0.0 || p.jKgM2 <= 0.0 || p.dtS <= 0.0 || p.durationS <= 0.0 ||
        p.rThKW <= 0.0 || p.cThJK <= 0.0 || p.bNmsRad < 0.0 || p.keVsRad < 0.0 || p.ktNmA < 0.0 ||
        1.0 + 0.00393 * (p.tAmbC - 25.0) <= 0.0) {
        res.error = "Parametros de motor invalidos";
        return res;
    }
    // In coherent SI units back-EMF and torque have the same coefficient.
    // There is no other coupling or gearbox term to absorb (Kt-Ke)*i*omega.
    if (!p.lockedRotorFault &&
        std::abs(p.keVsRad - p.ktNmA) > 1e-9 * std::max(p.keVsRad, p.ktNmA)) {
        res.error = "Motor sin perdidas de conversion adicionales: Ke y Kt deben coincidir en SI";
        return res;
    }
    double ia = 0.0;
    double w = 0.0;
    double temp = p.tAmbC;
    double peakI = 0.0;
    // dtS is a maximum step, not a reason to shorten or lengthen the experiment.
    // Also resolve the winding/thermal time constants and electromechanical poles.
    const double maxRate = std::max({p.raOhms * (1.0 + 0.00393 * (p.tAmbC - 25.0)) / p.laH,
                                     1.0 / (p.rThKW * p.cThJK), p.bNmsRad / p.jKgM2,
                                     std::sqrt((p.keVsRad / p.laH) * (p.ktNmA / p.jKgM2))});
    const double n = std::ceil(p.durationS / std::min(p.dtS, 0.25 / maxRate));
    if (!std::isfinite(n) || n > 200000.0) {
        res.error = "Duracion o paso requieren mas de 200000 pasos de motor";
        return res;
    }
    const int steps = std::max(1, static_cast<int>(n));
    const double h = p.durationS / steps;
    bool crossedThermalLimit = temp >= p.tMaxC;
    res.peakTempC = temp;
    if (crossedThermalLimit) res.thermalTripTimeS = 0.0;

    auto deriv = [&](double i, double om, double T, double& di, double& dw, double& dT, double weight) {
        const double raT = p.raOhms * (1.0 + 0.00393 * (T - 25.0));
        di = (p.vaV - raT * i - p.keVsRad * om) / p.laH;
        dw = p.lockedRotorFault ? 0.0 : ((p.ktNmA * i - p.bNmsRad * om - p.loadTorqueNm) / p.jKgM2);
        const double heatLossW = (T - p.tAmbC) / p.rThKW;
        const double copperW = i * i * raT;
        dT = (copperW - heatLossW) / p.cThJK;
        // Integrate work and losses at the same four RK stages as the state.
        // A short RL pulse stores magnetic energy even with a locked shaft.
        const double dt = weight * h / 6.0;
        res.electricalEnergyJ += dt * p.vaV * i;
        res.shaftWorkJ += dt * p.loadTorqueNm * om;
        res.viscousLossJ += dt * p.bNmsRad * om * om;
        res.copperLossJ += dt * copperW;
        res.heatReleasedJ += dt * heatLossW;
    };

    for (int s = 0; s < steps; ++s) {
        double k1i, k1w, k1t, k2i, k2w, k2t, k3i, k3w, k3t, k4i, k4w, k4t;
        deriv(ia, w, temp, k1i, k1w, k1t, 1.0);
        deriv(ia + 0.5 * h * k1i, w + 0.5 * h * k1w, temp + 0.5 * h * k1t, k2i, k2w, k2t, 2.0);
        deriv(ia + 0.5 * h * k2i, w + 0.5 * h * k2w, temp + 0.5 * h * k2t, k3i, k3w, k3t, 2.0);
        deriv(ia + h * k3i, w + h * k3w, temp + h * k3t, k4i, k4w, k4t, 1.0);
        ia += (h / 6.0) * (k1i + 2.0 * k2i + 2.0 * k3i + k4i);
        w += (h / 6.0) * (k1w + 2.0 * k2w + 2.0 * k3w + k4w);
        if (p.lockedRotorFault) w = 0.0;
        const double previousTemp = temp;
        temp += (h / 6.0) * (k1t + 2.0 * k2t + 2.0 * k3t + k4t);
        if (!finiteValues({ia, w, temp}) || h * p.raOhms * (1.0 + 0.00393 * (temp - 25.0)) > p.laH) {
            res.error = "Integracion de motor inestable: reduzca el paso";
            return res;
        }
        if (!crossedThermalLimit && temp >= p.tMaxC) {
            const double fraction = (p.tMaxC - previousTemp) / (temp - previousTemp);
            res.thermalTripTimeS = (static_cast<double>(s) + fraction) * h;
            crossedThermalLimit = true;
        }
        res.peakTempC = std::max(res.peakTempC, temp);
        peakI = std::max(peakI, std::abs(ia));
    }

    const double raFinal = p.raOhms * (1.0 + 0.00393 * (temp - 25.0));
    res.steadyCurrentA = ia;
    res.steadyOmegaRadS = w;
    res.steadyRpm = w * 60.0 / (2.0 * std::numbers::pi);
    res.steadyTorqueNm = p.ktNmA * ia;
    res.steadyBackEmfV = p.keVsRad * w;
    res.peakCurrentA = peakI;
    res.finalTempC = temp;
    res.thermalTrip = crossedThermalLimit;
    res.electricalPowerW = p.vaV * ia;
    res.copperLossW = ia * ia * raFinal;
    res.mechanicalPowerW = p.ktNmA * ia * w;
    res.magneticEnergyJ = .5 * p.laH * ia * ia;
    res.kineticEnergyJ = .5 * p.jKgM2 * w * w;
    res.heatStoredJ = p.cThJK * (temp - p.tAmbC);
    res.energyBalanceResidualW = std::abs(res.electricalEnergyJ - res.copperLossJ - res.viscousLossJ -
                                           res.shaftWorkJ - res.magneticEnergyJ - res.kineticEnergyJ) / p.durationS;
    res.thermalBalanceResidualW = std::abs(res.copperLossJ - res.heatStoredJ - res.heatReleasedJ) / p.durationS;
    const double pShaft = std::max(0.0, p.loadTorqueNm * w);
    res.efficiencyPct = (res.electricalPowerW > 1e-9) ? (pShaft / res.electricalPowerW * 100.0) : 0.0;
    res.ok = finiteValues({res.steadyRpm, res.steadyTorqueNm, res.steadyBackEmfV, res.electricalPowerW,
                           res.copperLossW, res.mechanicalPowerW, res.energyBalanceResidualW, res.efficiencyPct,
                           res.thermalBalanceResidualW});
    if (!res.ok) res.error = "Magnitud de motor fuera de rango";
    return res;
}

std::string dcMotorToJson(const DcMotorResult& r) {
    using namespace curriculum::detail;
    std::ostringstream os;
    os << "{\"schema\":\"tec.dc-motor/4.0\",\"ok\":" << boolean(r.ok)
       << ",\"error\":" << q(r.error)
       << ",\"steadyCurrentA\":" << num(r.steadyCurrentA)
       << ",\"steadyOmegaRadS\":" << num(r.steadyOmegaRadS)
       << ",\"steadyRpm\":" << num(r.steadyRpm)
       << ",\"steadyTorqueNm\":" << num(r.steadyTorqueNm)
       << ",\"steadyBackEmfV\":" << num(r.steadyBackEmfV)
       << ",\"peakCurrentA\":" << num(r.peakCurrentA)
       << ",\"finalTempC\":" << num(r.finalTempC)
       << ",\"thermalTrip\":" << boolean(r.thermalTrip)
       << ",\"thermalTripTimeS\":" << (r.thermalTrip ? num(r.thermalTripTimeS) : "null")
       << ",\"peakTempC\":" << num(r.peakTempC)
       << ",\"electricalPowerW\":" << num(r.electricalPowerW)
       << ",\"copperLossW\":" << num(r.copperLossW)
       << ",\"mechanicalPowerW\":" << num(r.mechanicalPowerW)
       << ",\"energyBalanceResidualW\":" << num(r.energyBalanceResidualW)
       << ",\"electricalEnergyJ\":" << num(r.electricalEnergyJ)
       << ",\"magneticEnergyJ\":" << num(r.magneticEnergyJ)
       << ",\"kineticEnergyJ\":" << num(r.kineticEnergyJ)
       << ",\"shaftWorkJ\":" << num(r.shaftWorkJ)
       << ",\"viscousLossJ\":" << num(r.viscousLossJ)
       << ",\"copperLossJ\":" << num(r.copperLossJ)
       << ",\"heatStoredJ\":" << num(r.heatStoredJ)
       << ",\"heatReleasedJ\":" << num(r.heatReleasedJ)
       << ",\"thermalBalanceResidualW\":" << num(r.thermalBalanceResidualW)
       << ",\"efficiencyPct\":" << num(r.efficiencyPct) << "}";
    return os.str();
}

// ============================================================================
// 3. Switched-Mode Power Converters (Buck / Boost / Buck-Boost) & 3-Phase
// ============================================================================

PowerConverterResult simulatePowerConverter(const PowerConverterParams& p) {
    PowerConverterResult res;
    res.topology = p.topology;
    if (!finiteValues({p.vinV, p.duty, p.fSwHz, p.lH, p.cF, p.rLoadOhms, p.rdsOnOhms,
                       p.rLOhms, p.esrCOhms, p.vfDiodeV}) ||
        p.vinV <= 0.0 || p.duty <= 0.02 || p.duty >= 0.95 || p.fSwHz <= 0.0 ||
        p.lH <= 0.0 || p.cF <= 0.0 || p.rLoadOhms <= 0.0 || p.rdsOnOhms < 0.0 ||
        p.rLOhms < 0.0 || p.esrCOhms < 0.0 || p.vfDiodeV < 0.0) {
        res.error = "Parametros de convertidor fuera de rango";
        return res;
    }

    const bool buck = p.topology == "buck";
    const bool boost = p.topology == "boost";
    if (buck) res.voutIdealV = p.vinV * p.duty;
    else if (boost) res.voutIdealV = p.vinV / (1.0 - p.duty);
    // Preserve the v4 convention: report |Vout| for the inverting buck-boost.
    else if (p.topology == "buck_boost") res.voutIdealV = p.vinV * p.duty / (1.0 - p.duty);
    else {
        res.error = "Topologia desconocida (use buck, boost o buck_boost)";
        return res;
    }

    // Two exact PWM intervals, not an integer approximation of duty on a fixed grid.
    const double period = 1.0 / p.fSwHz;
    const double rc = p.rLoadOhms + p.esrCOhms;
    const double k = p.rLoadOhms / rc;
    const double rate = std::max({1.0 / std::sqrt(p.lH * p.cF), 1.0 / (rc * p.cF),
                                  (p.rLOhms + p.rdsOnOhms + k * p.esrCOhms) / p.lH});
    // Midpoint integration of a triangular ripple's squared current loses
    // ~1/N² of its mean square. Resolve at least 40 samples per half-period
    // for the 50% reference, including the relatively small ESR dissipation.
    const double resolution = std::max(80.0, period * rate * 10.0);
    if (!finiteValues({res.voutIdealV, period, rc, rate, resolution}) || resolution > 256.0) {
        res.error = "Escala de tiempos del convertidor fuera de rango";
        return res;
    }
    struct State { double i, v; }; // inductor current, ideal capacitor voltage
    State state{};
    State windowStart{};
    double iMin = std::numeric_limits<double>::infinity(), vMin = iMin;
    double iMax = 0.0, vMax = 0.0;
    double vSum = 0.0, iSum = 0.0, pInSum = 0.0, pOutSum = 0.0;
    constexpr int window = 20;
    int settled = 0;
    int measured = 0;
    // Require a periodic orbit before averaging. A light load can take thousands
    // of periods to settle; during startup output may draw on stored energy.
    for (int cycle = 0; cycle < 30000 && measured < window; ++cycle) {
        const State start = state;
        const bool measure = settled >= 4;
        if (measure && measured == 0) windowStart = start;
        for (const bool on : {true, false}) {
            const bool fromSource = boost || on;
            const bool toLoad = buck || !on;
            const double drive = (fromSource ? p.vinV : 0.0) - (on ? 0.0 : p.vfDiodeV);
            const double r = p.rLOhms + (on ? p.rdsOnOhms : 0.0);
            const double width = on ? p.duty : 1.0 - p.duty;
            const int count = std::max(1, static_cast<int>(std::ceil(width * resolution)));
            const double dt = period * width / count;
            auto output = [&](State x) { return k * (x.v + (toLoad ? x.i * p.esrCOhms : 0.0)); };

            // Implicit midpoint of L di/dt = drive - r*i - (toLoad ? vo : 0)
            // and C dv/dt = ((toLoad ? i*R : 0) - v)/(R + ESR).
            // Midpoint powers satisfy the discrete LC energy balance.
            auto advance = [&](double h) -> State {
                const double l = 0.5 * h / p.lH, c = 0.5 * h / p.cF;
                const double a = 1.0 + l * (r + (toLoad ? k * p.esrCOhms : 0.0));
                const double b = toLoad ? l * k : 0.0;
                const double d = toLoad ? c * k : 0.0;
                const double e = 1.0 + c / rc;
                const double det = a * e + b * d;
                const double u = state.i + l * drive;
                return {2.0 * (e * u - b * state.v) / det - state.i,
                        2.0 * (a * state.v + d * u) / det - state.v};
            };
            auto record = [&](State end, double h) {
                if (measure) {
                    const double vi = output(state), vf = output(end);
                    const double vm = 0.5 * (vi + vf), im = 0.5 * (state.i + end.i);
                    const double weight = h / (period * window);
                    iMin = std::min({iMin, state.i, end.i});
                    iMax = std::max({iMax, state.i, end.i});
                    vMin = std::min({vMin, vi, vf});
                    vMax = std::max({vMax, vi, vf});
                    vSum += weight * vm;
                    iSum += weight * im;
                    if (fromSource) pInSum += weight * p.vinV * im;
                    pOutSum += weight * vm * vm / p.rLoadOhms;
                    const double ic = (toLoad ? im : 0.0) - vm / p.rLoadOhms;
                    res.inductorCopperLossW += weight * im * im * p.rLOhms;
                    res.capacitorEsrLossW += weight * ic * ic * p.esrCOhms;
                    if (on) res.switchConductionLossW += weight * im * im * p.rdsOnOhms;
                    else res.diodeLossW += weight * p.vfDiodeV * im;
                }
                state = end;
            };
            for (int s = 0; s < count; ++s) {
                const State end = advance(dt);
                if (!finiteValues({end.i, end.v})) {
                    res.error = "Magnitudes del convertidor fuera de rango";
                    return res;
                }
                if (end.i >= 0.0) {
                    record(end, dt);
                } else {
                    // Locate zero current inside the step. In DCM only the
                    // capacitor supplies the load for the remaining interval.
                    double h = 0.0;
                    if (state.i > 0.0) {
                        double upper = dt;
                        for (int n = 0; n < 32; ++n) {
                            const double mid = 0.5 * (h + upper);
                            if (advance(mid).i > 0.0) h = mid; else upper = mid;
                        }
                        record({0.0, advance(h).v}, h);
                    }
                    const double t = 0.5 * (dt - h) / (rc * p.cF);
                    record({0.0, state.v * (1.0 - t) / (1.0 + t)}, dt - h);
                }
            }
        }
        if (!finiteValues({state.i, state.v}) || state.v < 0.0) {
            res.error = "Integracion de convertidor inestable";
            return res;
        }
        if (measure) {
            ++measured;
        } else {
            const bool periodic = std::abs(state.i - start.i) <= 1e-10 * (1.0 + state.i) &&
                                  std::abs(state.v - start.v) <= 1e-10 * (1.0 + state.v);
            settled = periodic ? settled + 1 : 0;
        }
    }
    if (measured != window || !finiteValues({vSum, iSum, pInSum, pOutSum, vMax, iMax}) ||
        pOutSum > pInSum * (1.0 + 1e-6) + 1e-12) {
        res.error = "No se verifico regimen estacionario y balance de potencia";
        return res;
    }

    // The later part of a DCM period still loses energy in the capacitor ESR.
    // Close the balance independently rather than treating Pin-Pout as loss.
    res.storedEnergyRateW = (p.lH * (state.i - windowStart.i) * (state.i + windowStart.i) +
                             p.cF * (state.v - windowStart.v) * (state.v + windowStart.v)) /
                            (2.0 * period * window);
    const double lossW = res.inductorCopperLossW + res.capacitorEsrLossW +
                         res.switchConductionLossW + res.diodeLossW;
    res.powerBalanceResidualW = std::abs(pInSum - pOutSum - lossW - res.storedEnergyRateW);
    if (!finiteValues({lossW, res.storedEnergyRateW, res.powerBalanceResidualW}) ||
        res.powerBalanceResidualW > 1e-12 + 1e-8 * std::max(pInSum, pOutSum)) {
        res.error = "No cierra el balance de potencia de carga, perdidas y almacenamiento LC";
        return res;
    }
    res.voutAvgV = vSum;
    res.voutRippleVpp = vMax - vMin;
    res.iInductorAvgA = iSum;
    res.iInductorRippleApp = iMax - iMin;
    res.ccmMode = iMin > 1e-10 * iMax;
    res.pInW = pInSum;
    res.pOutW = pOutSum;
    res.efficiencyPct = (res.pInW > 1e-12) ? std::min(100.0, res.pOutW / res.pInW * 100.0) : 0.0;
    res.ok = true;
    return res;
}

std::string powerConverterToJson(const PowerConverterResult& r) {
    using namespace curriculum::detail;
    std::ostringstream os;
    os << "{\"schema\":\"tec.power-converter/4.0\",\"ok\":" << boolean(r.ok)
       << ",\"error\":" << q(r.error)
       << ",\"topology\":" << q(r.topology)
       << ",\"voutIdealV\":" << num(r.voutIdealV)
       << ",\"voutAvgV\":" << num(r.voutAvgV)
       << ",\"voutRippleVpp\":" << num(r.voutRippleVpp)
       << ",\"iInductorAvgA\":" << num(r.iInductorAvgA)
       << ",\"iInductorRippleApp\":" << num(r.iInductorRippleApp)
       << ",\"ccmMode\":" << boolean(r.ccmMode)
       << ",\"pInW\":" << num(r.pInW)
       << ",\"pOutW\":" << num(r.pOutW)
       << ",\"switchConductionLossW\":" << num(r.switchConductionLossW)
       << ",\"inductorCopperLossW\":" << num(r.inductorCopperLossW)
       << ",\"capacitorEsrLossW\":" << num(r.capacitorEsrLossW)
       << ",\"diodeLossW\":" << num(r.diodeLossW)
       << ",\"storedEnergyRateW\":" << num(r.storedEnergyRateW)
       << ",\"powerBalanceResidualW\":" << num(r.powerBalanceResidualW)
       << ",\"efficiencyPct\":" << num(r.efficiencyPct) << "}";
    return os.str();
}

ThreePhaseResult analyzeThreePhaseNetwork(double vLineRmsV,
                                          double rA, double xA,
                                          double rB, double xB,
                                          double rC, double xC,
                                          bool deltaLoad, bool floatingNeutral) {
    ThreePhaseResult res;
    res.deltaLoad = deltaLoad;
    res.floatingNeutral = floatingNeutral;
    if (deltaLoad && floatingNeutral) {
        res.error = "El neutro flotante solo es aplicable a una estrella, no a un triangulo";
        return res;
    }
    if (!finiteValues({vLineRmsV, rA, xA, rB, xB, rC, xC}) || vLineRmsV <= 0.0 ||
        rA < 0.0 || rB < 0.0 || rC < 0.0 ||
        (rA == 0.0 && xA == 0.0) || (rB == 0.0 && xB == 0.0) || (rC == 0.0 && xC == 0.0)) {
        res.error = "Se requiere tension de linea positiva e impedancias pasivas no nulas";
        return res;
    }
    res.vLineRmsV = vLineRmsV;
    const double lineToNeutral = vLineRmsV / std::sqrt(3.0);
    res.vPhaseRmsV = floatingNeutral ? std::numeric_limits<double>::quiet_NaN()
                                    : (deltaLoad ? vLineRmsV : lineToNeutral);

    using C = std::complex<double>;
    const C zA(rA, xA), zB(rB, xB), zC(rC, xC);

    const double a120 = -2.0 * std::numbers::pi / 3.0;
    const double a240 = 2.0 * std::numbers::pi / 3.0;
    const C va = std::polar(lineToNeutral, 0.0);
    const C vb = std::polar(lineToNeutral, a120);
    const C vc = std::polar(lineToNeutral, a240);

    C ia, ib, ic, sa, sb, sc;
    // Passive impedance: S = |I_branch|² Z. Multiplying by the current
    // magnitude twice avoids squaring extreme currents first and gives exact
    // zero watts for pure reactances, even on a rotated voltage phasor.
    const auto power = [](C current, C impedance) {
        const double amps = std::abs(current);
        return (impedance * amps) * amps;
    };
    if (!deltaLoad) {
        C ua = va, ub = vb, uc = vc;
        if (floatingNeutral) {
            // KCL at the isolated star point. Scale all admittances equally and
            // compute drops by pairwise differences to avoid losing a small
            // voltage when the star point is very close to one source phase.
            const double scale = std::min({std::abs(zA), std::abs(zB), std::abs(zC)});
            const C ya = scale / zA, yb = scale / zB, yc = scale / zC;
            const C sum = ya + yb + yc;
            const double norm = std::abs(ya) + std::abs(yb) + std::abs(yc);
            if (!std::isfinite(norm) ||
                std::abs(sum) <= 128.0 * std::numeric_limits<double>::epsilon() * norm) {
                res.error = "Estrella flotante singular: la suma de admitancias se anula";
                return res;
            }
            const C shift = (va * ya + vb * yb + vc * yc) / sum;
            res.neutralShiftRealV = shift.real();
            res.neutralShiftImagV = shift.imag();
            res.neutralShiftRmsV = std::abs(shift);
            ua = ((va - vb) * yb + (va - vc) * yc) / sum;
            ub = ((vb - vc) * yc + (vb - va) * ya) / sum;
            uc = ((vc - va) * ya + (vc - vb) * yb) / sum;
        }
        res.vBranchARmsV = std::abs(ua);
        res.vBranchBRmsV = std::abs(ub);
        res.vBranchCRmsV = std::abs(uc);
        ia = ua / zA;
        ib = ub / zB;
        ic = uc / zC;
        sa = power(ia, zA);
        sb = power(ib, zB);
        sc = power(ic, zC);
        if (!floatingNeutral) res.neutralCurrentA = std::abs(ia + ib + ic);
    } else {
        const C vab = va - vb, vbc = vb - vc, vca = vc - va;
        res.vBranchARmsV = std::abs(vab);
        res.vBranchBRmsV = std::abs(vbc);
        res.vBranchCRmsV = std::abs(vca);
        const C iab = vab / zA, ibc = vbc / zB, ica = vca / zC;
        ia = iab - ica;
        ib = ibc - iab;
        ic = ica - ibc;
        sa = power(iab, zA);
        sb = power(ibc, zB);
        sc = power(ica, zC);
        res.neutralCurrentA = 0.0;
    }

    res.iLineA = std::abs(ia);
    res.iLineB = std::abs(ib);
    res.iLineC = std::abs(ic);
    const C sTot = sa + sb + sc;
    res.activePowerW = sTot.real();
    res.reactivePowerVar = sTot.imag();
    res.apparentPowerVA = std::abs(sTot);
    // Net vector factor P / |sum(Sk)|, not P / sum(|Sk|), nor an effective
    // apparent-power definition. Use the latter sum only to scale round-off.
    // Multiply each magnitude first so their unscaled sum need not fit.
    constexpr double eps = 128.0 * std::numeric_limits<double>::epsilon();
    const double cancellationFloor = eps * std::abs(sa) + eps * std::abs(sb) + eps * std::abs(sc);
    res.powerFactorDefined = res.apparentPowerVA > cancellationFloor;
    if (res.powerFactorDefined) res.powerFactor = res.activePowerW / res.apparentPowerVA;
    const double iMean = (res.iLineA + res.iLineB + res.iLineC) / 3.0;
    const double iMaxDev = std::max({std::abs(res.iLineA - iMean), std::abs(res.iLineB - iMean), std::abs(res.iLineC - iMean)});
    res.unbalancePct = (iMean > 0.0) ? (iMaxDev / iMean * 100.0) : 0.0;
    if (floatingNeutral || deltaLoad) res.kclResidualA = std::abs(ia + ib + ic);
    res.ok = finiteValues({res.iLineA, res.iLineB, res.iLineC, res.neutralCurrentA, res.activePowerW,
                           res.vBranchARmsV, res.vBranchBRmsV, res.vBranchCRmsV, res.neutralShiftRmsV, res.kclResidualA,
                           res.reactivePowerVar, res.apparentPowerVA, cancellationFloor, res.unbalancePct}) &&
             (!res.powerFactorDefined || std::isfinite(res.powerFactor));
    if (!res.ok) res.error = "Magnitud trifasica fuera de rango";
    else if (res.kclResidualA > 1e-10 * std::max({res.iLineA, res.iLineB, res.iLineC})) {
        res.ok = false;
        res.error = "El calculo trifasico no conserva la corriente de linea";
    }
    return res;
}

std::string threePhaseToJson(const ThreePhaseResult& r) {
    using namespace curriculum::detail;
    std::ostringstream os;
    os << "{\"schema\":\"tec.three-phase/4.0\",\"ok\":" << boolean(r.ok)
       << ",\"error\":" << q(r.error)
       << ",\"deltaLoad\":" << boolean(r.deltaLoad)
       << ",\"floatingNeutral\":" << boolean(r.floatingNeutral)
       << ",\"connection\":" << q(r.deltaLoad ? "delta" : (r.floatingNeutral ? "Y_floating" : "Y"))
       << ",\"vLineRmsV\":" << num(r.vLineRmsV)
       << ",\"vPhaseRmsV\":" << (r.floatingNeutral ? "null" : num(r.vPhaseRmsV))
       << ",\"vBranchARmsV\":" << num(r.vBranchARmsV)
       << ",\"vBranchBRmsV\":" << num(r.vBranchBRmsV)
       << ",\"vBranchCRmsV\":" << num(r.vBranchCRmsV)
       << ",\"neutralShiftRealV\":" << (r.deltaLoad ? "null" : num(r.neutralShiftRealV))
       << ",\"neutralShiftImagV\":" << (r.deltaLoad ? "null" : num(r.neutralShiftImagV))
       << ",\"neutralShiftRmsV\":" << (r.deltaLoad ? "null" : num(r.neutralShiftRmsV))
       << ",\"kclResidualA\":" << num(r.kclResidualA)
       << ",\"iLineA\":" << num(r.iLineA)
       << ",\"iLineB\":" << num(r.iLineB)
       << ",\"iLineC\":" << num(r.iLineC)
       << ",\"neutralCurrentA\":" << num(r.neutralCurrentA)
       << ",\"activePowerW\":" << num(r.activePowerW)
       << ",\"reactivePowerVar\":" << num(r.reactivePowerVar)
       << ",\"apparentPowerVA\":" << num(r.apparentPowerVA)
       << ",\"powerFactorDefinition\":\"P/|sum(S_branch)|\""
       << ",\"powerFactorDefined\":" << boolean(r.ok && r.powerFactorDefined)
       << ",\"powerFactor\":" << (r.ok && r.powerFactorDefined ? num(r.powerFactor) : "null")
       << ",\"unbalancePct\":" << num(r.unbalancePct) << "}";
    return os.str();
}

// ============================================================================
// 4. Microelectronics / VLSI CMOS Inverter VTC, Noise Margins, Elmore RC & DRC
// ============================================================================

VlsiCmosResult simulateVlsiCmosInverter(const VlsiCmosParams& p) {
    VlsiCmosResult res;
    if (!finiteValues({p.vddV, p.vtnV, p.vtpV, p.knUaV2, p.kpUaV2, p.wnUm, p.wpUm, p.lUm,
                       p.cLoadF, p.freqHz, p.activityAlpha, p.wireSegmentsR, p.wireSegmentsC,
                       p.metalWidthNm, p.metalSpacingNm, p.minRuleWidthNm, p.minRuleSpacingNm}) ||
        p.vtnV < 0.0 || p.vtpV < 0.0 || p.vddV <= p.vtnV + p.vtpV ||
        p.lUm <= 0.0 || p.wnUm <= 0.0 || p.wpUm <= 0.0 || p.knUaV2 <= 0.0 || p.kpUaV2 <= 0.0 ||
        p.cLoadF < 0.0 || p.freqHz < 0.0 || p.activityAlpha < 0.0 || p.activityAlpha > 1.0 ||
        p.wireSegments <= 0 || p.wireSegmentsR < 0.0 || p.wireSegmentsC < 0.0 ||
        p.metalWidthNm < 0.0 || p.metalSpacingNm < 0.0 ||
        p.minRuleWidthNm <= 0.0 || p.minRuleSpacingNm <= 0.0) {
        // No weak-inversion model: a dead band with both channels cut off
        // is not a valid voltage transfer characteristic for this solver.
        res.error = "Parametros CMOS invalidos o VDD sin solapamiento de conduccion";
        return res;
    }

    const double betaN = (p.knUaV2 * 1e-6) * (p.wnUm / p.lUm);
    const double betaP = (p.kpUaV2 * 1e-6) * (p.wpUm / p.lUm);
    if (!finiteValues({betaN, betaP, betaN * p.vddV * p.vddV, betaP * p.vddV * p.vddV}) ||
        betaN <= 0.0 || betaP <= 0.0) {
        res.error = "Transconductancia CMOS fuera de rango";
        return res;
    }
    struct Channel { double id, gm, gd; };
    const auto channel = [](double beta, double overdrive, double vd) -> Channel {
        constexpr double lambda = .04, leakage = 1e-12;
        const double v = std::clamp(overdrive, 0.0, vd);
        const double current = beta * v * (overdrive - .5 * v);
        const double modulation = 1.0 + lambda * vd;
        return {current * modulation + leakage * vd, beta * v * modulation,
                beta * std::max(0.0, overdrive - v) * modulation + lambda * current + leakage};
    };
    // Positive current mismatch means raise Vout. By implicit differentiation,
    // -dVout/dVin = (gmN+gmP)/(gdN+gdP). Solve the two unity-gain points
    // directly, without quantizing VIL and VIH to a fixed voltage grid.
    const auto evaluate = [&](double vin, double vout) {
        const auto n = channel(betaN, vin - p.vtnV, vout);
        const auto q = channel(betaP, p.vddV - vin - p.vtpV, p.vddV - vout);
        return std::pair{q.id - n.id, (n.gm + q.gm) / (n.gd + q.gd)};
    };
    const auto bisect = [](double lo, double hi, auto below) {
        for (int it = 0; it < 55; ++it) {
            const double mid = lo + .5 * (hi - lo);
            if (below(mid)) lo = mid;
            else hi = mid;
        }
        return lo + .5 * (hi - lo);
    };
    const auto output = [&](double vin) {
        return bisect(0.0, p.vddV, [&](double vo) { return evaluate(vin, vo).first > 0.0; });
    };
    const auto gain = [&](double vin) { return evaluate(vin, output(vin)).second; };
    res.vmV = bisect(0.0, p.vddV, [&](double v) { return evaluate(v, v).first > 0.0; });
    const double switchGain = evaluate(res.vmV, res.vmV).second;
    if (!std::isfinite(switchGain) || switchGain <= 1.0) {
        res.error = "Sin dos cruces de ganancia unitaria en la curva CMOS";
        return res;
    }
    res.vilV = bisect(0.0, res.vmV, [&](double v) { return gain(v) < 1.0; });
    res.vihV = bisect(res.vmV, p.vddV, [&](double v) { return gain(v) > 1.0; });
    // Worst-case valid output levels, not the ideal rail values at 0/VDD.
    res.vohV = output(res.vilV);
    res.volV = output(res.vihV);
    res.nmlV = res.vilV - res.volV;
    res.nmhV = res.vohV - res.vihV;
    res.dynamicPowerW = p.activityAlpha * p.cLoadF * p.vddV * p.vddV * p.freqHz;

    // Elmore RC ladder: use floating-point N before N+1 (no signed overflow).
    const double nSeg = p.wireSegments;
    const double tauS = p.wireSegmentsR * p.wireSegmentsC * (0.5 * nSeg * (nSeg + 1.0)) +
                        nSeg * p.wireSegmentsR * p.cLoadF;
    res.elmoreDelayPs = tauS * 1e12;
    if (!finiteValues({res.nmlV, res.nmhV, res.dynamicPowerW, res.elmoreDelayPs}) ||
        !(res.vilV < res.vmV && res.vmV < res.vihV)) {
        res.error = "Solucion de inversor CMOS fuera de rango";
        return res;
    }

    // Basic geometric DRC rule check
    if (p.metalWidthNm < p.minRuleWidthNm) {
        res.drcPassed = false;
        res.drcViolations.push_back("DRC_MIN_WIDTH: ancho metalico inferior al minimo de regla PDK");
    }
    if (p.metalSpacingNm < p.minRuleSpacingNm) {
        res.drcPassed = false;
        res.drcViolations.push_back("DRC_MIN_SPACING: espaciado metalico inferior al minimo de regla PDK");
    }
    res.ok = true;
    return res;
}

std::string vlsiCmosToJson(const VlsiCmosResult& r) {
    using namespace curriculum::detail;
    std::ostringstream os;
    os << "{\"schema\":\"tec.vlsi-cmos/4.0\",\"ok\":" << boolean(r.ok)
       << ",\"error\":" << q(r.error)
       << ",\"vmV\":" << num(r.vmV)
       << ",\"vilV\":" << num(r.vilV) << ",\"vihV\":" << num(r.vihV)
       << ",\"volV\":" << num(r.volV) << ",\"vohV\":" << num(r.vohV)
       << ",\"nmlV\":" << num(r.nmlV) << ",\"nmhV\":" << num(r.nmhV)
       << ",\"dynamicPowerW\":" << num(r.dynamicPowerW)
       << ",\"elmoreDelayPs\":" << num(r.elmoreDelayPs)
       << ",\"drcPassed\":" << boolean(r.drcPassed)
       << ",\"drcViolations\":" << array(r.drcViolations, q) << "}";
    return os.str();
}

// ============================================================================
// 5. Biomedical Educational ECG (AD8232 + Notch 60 Hz + threshold QRS)
// ============================================================================

EcgEducationalResult simulateEcgAd8232(double targetBpm, double hum60HzV, double sampleRateHz) {
    EcgEducationalResult res;
    res.educationalOnly = true;
    res.clinicallyValidated = false;
    res.disclaimer = "Simulacion biomedica exclusivamente educativa (no validada clinicamente).";
    if (!finiteValues({targetBpm, hum60HzV, sampleRateHz}) || targetBpm < 40.0 || targetBpm > 180.0 ||
        hum60HzV < 0.0 || sampleRateHz < 125.0 || sampleRateHz > 1000.0)
        return res;
    res.targetBpm = targetBpm;

    const double fs = sampleRateHz;
    const double durS = 10.0;
    const int N = static_cast<int>(durS * fs);
    const double rrS = 60.0 / res.targetBpm;

    std::vector<double> clean(static_cast<std::size_t>(N), 0.0);
    std::vector<double> noisy(static_cast<std::size_t>(N), 0.0);
    for (int i = 0; i < N; ++i) {
        const double t = static_cast<double>(i) / fs;
        const double ph = std::fmod(t, rrS);
        // Synthetic Lead-II P-QRS-T complex (mV scaled to V after AD8232 G=100)
        auto gauss = [](double x, double mu, double sig) {
            const double d = (x - mu) / sig;
            return std::exp(-0.5 * d * d);
        };
        const double ecg = 0.12 * gauss(ph, 0.12, 0.025)
                         - 0.15 * gauss(ph, 0.20, 0.008)
                         + 1.10 * gauss(ph, 0.22, 0.010)
                         - 0.25 * gauss(ph, 0.24, 0.009)
                         + 0.28 * gauss(ph, 0.42, 0.045);
        const double hum = hum60HzV * std::sin(2.0 * std::numbers::pi * 60.0 * t);
        clean[static_cast<std::size_t>(i)] = ecg;
        noisy[static_cast<std::size_t>(i)] = ecg + hum;
    }

    // 2nd-order IIR Notch filter at 60 Hz
    const double w0 = 2.0 * std::numbers::pi * 60.0 / fs;
    const double r = 0.94;
    const double b0 = 1.0, b1 = -2.0 * std::cos(w0), b2 = 1.0;
    const double a1 = -2.0 * r * std::cos(w0), a2 = r * r;
    const double gain = (1.0 + a1 + a2) / (b0 + b1 + b2);

    std::vector<double> filt(static_cast<std::size_t>(N), 0.0);
    for (int i = 2; i < N; ++i) {
        const auto u = static_cast<std::size_t>(i);
        filt[u] = gain * (b0 * noisy[u] + b1 * noisy[u - 1] + b2 * noisy[u - 2])
                  - a1 * filt[u - 1] - a2 * filt[u - 2];
    }

    // Measure SNR improvement (after 1s filter settle)
    double errNoisy = 0.0, errFilt = 0.0;
    const int settle = static_cast<int>(fs);
    for (int i = settle; i < N; ++i) {
        const auto u = static_cast<std::size_t>(i);
        errNoisy += (noisy[u] - clean[u]) * (noisy[u] - clean[u]);
        errFilt += (filt[u] - clean[u]) * (filt[u] - clean[u]);
    }
    if (!finiteValues({errFilt, errNoisy})) return res;
    res.snrImprovementDb = (errFilt > 1e-12 && errNoisy > 1e-12) ?
                           10.0 * (std::log10(errNoisy) - std::log10(errFilt)) : 0.0;

    // QRS R-peak detection with 250 ms refractory window
    const int refract = static_cast<int>(0.25 * fs);
    std::vector<int> peaks;
    for (int i = settle + 1; i < N - 1; ++i) {
        const auto u = static_cast<std::size_t>(i);
        if (filt[u] > 0.65 && filt[u] >= filt[u - 1] && filt[u] > filt[u + 1]) {
            if (peaks.empty() || (i - peaks.back()) >= refract) peaks.push_back(i);
        }
    }
    res.qrsPeaksDetected = static_cast<int>(peaks.size());
    if (peaks.size() >= 2) {
        const double meanRr = static_cast<double>(peaks.back() - peaks.front()) /
                              static_cast<double>(peaks.size() - 1) / fs;
        res.measuredBpm = 60.0 / meanRr;
        res.bpmError = std::abs(res.measuredBpm - res.targetBpm);
    }
    res.ok = peaks.size() >= 2;
    return res;
}

std::string ecgEducationalToJson(const EcgEducationalResult& r) {
    using namespace curriculum::detail;
    std::ostringstream os;
    os << "{\"schema\":\"tec.bio-ecg/4.0\",\"ok\":" << boolean(r.ok)
       << ",\"educationalOnly\":" << boolean(r.educationalOnly)
       << ",\"clinicallyValidated\":" << boolean(r.clinicallyValidated)
       << ",\"targetBpm\":" << num(r.targetBpm)
       << ",\"measuredBpm\":" << num(r.measuredBpm)
       << ",\"bpmError\":" << num(r.bpmError)
       << ",\"snrImprovementDb\":" << num(r.snrImprovementDb)
       << ",\"qrsPeaksDetected\":" << r.qrsPeaksDetected
       << ",\"disclaimer\":" << q(r.disclaimer) << "}";
    return os.str();
}

// ============================================================================
// 6. General Physics II & III Bench (SHM, Venturi, Carnot, Optics)
// ============================================================================

PhysicsBenchResult simulatePhysicsExperiment(const std::string& experiment, double p1, double p2, double p3) {
    PhysicsBenchResult r;
    r.experiment = experiment;
    if (experiment == "wire_null") {
        // An invalid exercise has no measured distances; JSON null is not a zero field.
        r.primaryMetric = r.secondaryMetric = r.tertiaryMetric = std::numeric_limits<double>::quiet_NaN();
    }
    const bool defaults = p1 == 0.0 && p2 == 0.0 && p3 == 0.0;
    auto invalid = [&](const char* message) {
        r.error = message;
        return r;
    };
    if (!finiteValues({p1, p2, p3})) return invalid("Parametros no finitos");
    if (experiment == "shm") {
        // p1 = mass (kg), p2 = k (N/m), p3 = damping c (N*s/m).
        const double m = defaults ? 1.0 : p1;
        const double k = defaults ? 16.0 : p2;
        const double c = defaults ? 0.4 : p3;
        if (m <= 0.0 || k <= 0.0 || c < 0.0) return invalid("SHM requiere m y k positivos, c no negativo");
        const double w0 = std::sqrt(k / m);
        const double zeta = c / (2.0 * m * w0);
        // RK4 for 2 seconds: resolve both the fastest pole and undamped cycles.
        const double steps = std::max(2000.0, std::ceil(100.0 * (w0 + c / m)));
        if (!finiteValues({w0, zeta, steps}) || steps > 200000.0) return invalid("Escala temporal SHM fuera de rango");
        double x = 1.0, v = 0.0;
        const double dt = 2.0 / steps;
        const double e0 = 0.5 * k * x * x + 0.5 * m * v * v;
        bool mono = true;
        double ePrev = e0;
        for (int i = 0; i < static_cast<int>(steps); ++i) {
            auto f = [&](double xx, double vv) { return (-k * xx - c * vv) / m; };
            double k1x = v, k1v = f(x, v);
            double k2x = v + 0.5 * dt * k1v, k2v = f(x + 0.5 * dt * k1x, v + 0.5 * dt * k1v);
            double k3x = v + 0.5 * dt * k2v, k3v = f(x + 0.5 * dt * k2x, v + 0.5 * dt * k2v);
            double k4x = v + dt * k3v, k4v = f(x + dt * k3x, v + dt * k3v);
            x += (dt / 6.0) * (k1x + 2.0 * k2x + 2.0 * k3x + k4x);
            v += (dt / 6.0) * (k1v + 2.0 * k2v + 2.0 * k3v + k4v);
            const double eNow = 0.5 * k * x * x + 0.5 * m * v * v;
            if (!std::isfinite(eNow)) return invalid("Energia SHM fuera de rango");
            if (eNow > ePrev + 1e-12 * e0) mono = false;
            ePrev = eNow;
        }
        r.primaryMetric = w0;
        r.secondaryMetric = zeta;
        r.tertiaryMetric = ePrev;
        r.conservationVerified = mono && (c == 0.0 ? std::abs(ePrev - e0) <= 1e-6 * e0 : ePrev < e0);
        r.summary = "SHM amortiguado: omega0 (rad/s), zeta, energia final (J)";
        r.ok = true;
        return r;
    }

    if (experiment == "venturi") {
        // p1 = v1 (m/s), p2 = d1/d2 diameter ratio, p3 = fluid density rho (kg/m^3)
        const double v1 = defaults ? 2.0 : p1;
        const double dRatio = defaults ? 2.0 : p2;
        const double rho = defaults ? 1000.0 : p3;
        if (v1 <= 0.0 || dRatio < 1.0 || rho <= 0.0) return invalid("Venturi requiere v1 y rho positivos, d1/d2 >= 1");
        const double v2 = v1 * dRatio * dRatio; // A1*v1 = A2*v2
        const double deltaP = 0.5 * rho * (v2 * v2 - v1 * v1);
        if (!finiteValues({v2, deltaP, v2 / v1})) return invalid("Magnitud de Venturi fuera de rango");
        r.primaryMetric = v2;
        r.secondaryMetric = deltaP;
        r.tertiaryMetric = v2 / v1;
        r.conservationVerified = std::abs(deltaP + 0.5 * rho * v1 * v1 - 0.5 * rho * v2 * v2) < 1e-6;
        r.summary = "Venturi/Bernoulli: v2 (m/s), caida de presion DeltaP (Pa), razon v2/v1";
        r.ok = true;
        return r;
    }

    if (experiment == "carnot") {
        // p1 = Th (K), p2 = Tc (K), p3 = Qh (J)
        const double Th = defaults ? 600.0 : p1;
        const double Tc = defaults ? 300.0 : p2;
        const double Qh = defaults ? 1000.0 : p3;
        if (Tc <= 0.0 || Th <= Tc || Qh <= 0.0) return invalid("Carnot requiere Th > Tc > 0 K y Qh positivo");
        const double eta = 1.0 - Tc / Th;
        const double W = Qh * eta;
        const double Qc = Qh * (Tc / Th);
        const double deltaS = Qh / Th - Qc / Tc;
        if (!finiteValues({W, Qc, deltaS})) return invalid("Magnitud de Carnot fuera de rango");
        r.primaryMetric = eta * 100.0;
        r.secondaryMetric = W;
        r.tertiaryMetric = Qc;
        r.conservationVerified = std::abs(Qh - (W + Qc)) <= 1e-10 * Qh && std::abs(deltaS) <= 1e-10 * (Qh / Th);
        r.summary = "Ciclo de Carnot: eficiencia (%), trabajo W (J), calor cedido Qc (J)";
        r.ok = true;
        return r;
    }

    if (experiment == "optics") {
        // p1 = theta1 deg, p2 = n2 (glass=1.5), p3 = focal length f (m) with object distance 2.5*f
        const double th1Deg = defaults ? 30.0 : p1;
        const double n2 = defaults ? 1.5 : p2;
        const double f = defaults ? 0.1 : p3;
        if (th1Deg < 0.0 || th1Deg >= 90.0 || n2 <= 0.0 || f <= 0.0)
            return invalid("Optica requiere 0 <= angulo < 90 grados, n2 y f positivos");
        const double sin2 = std::sin(th1Deg * std::numbers::pi / 180.0) / n2;
        if (sin2 > 1.0) return invalid("Reflexion interna total: no existe rayo refractado");
        const double th2Deg = std::asin(sin2) * 180.0 / std::numbers::pi;
        const double dObj = 2.5 * f;
        const double dImg = 1.0 / (1.0 / f - 1.0 / dObj);
        const double mag = -dImg / dObj;
        if (!finiteValues({dObj, dImg, mag, 1.0 / f})) return invalid("Geometria optica fuera de rango");
        r.primaryMetric = th2Deg;
        r.secondaryMetric = dImg;
        r.tertiaryMetric = mag;
        r.conservationVerified = std::abs(1.0 / dObj + 1.0 / dImg - 1.0 / f) < 1e-9;
        r.summary = "Optica Snell + lente delgada: theta2 (deg), di (m), aumento m";
        r.ok = true;
        return r;
    }

    if (experiment == "wire_null") {
        // EM-I, tutoria 8, problema 4: vacuum, ideal straight wires parallel to z.
        // The first wire is at x=0, the second at x=d. Only 0 < x < d is searched.
        // Unlike the presets above, this exercise requires three explicit SI inputs.
        if (p3 <= 0.0 || p1 == 0.0 || p2 == 0.0)
            return invalid("wire_null requiere I1 e I2 no nulas (A) y separación positiva (m)");
        if (std::signbit(p1) != std::signbit(p2))
            return invalid("Corrientes opuestas: no hay cero interior entre los dos hilos");

        // Solve I1 / x = I2 / (d - x). Scale before summing and avoid d - x cancellation.
        const double scale = std::max(std::abs(p1), std::abs(p2));
        const double a = std::abs(p1) / scale, b = std::abs(p2) / scale;
        const double d1 = p3 * (a / (a + b)), d2 = p3 * (b / (a + b));
        if (!(d1 > 0.0 && d1 < p3 && d2 > 0.0 && d2 < p3))
            return invalid("Distancias al cero interior fuera de resolución");

        // +z currents produce +By at the right of wire 1 and -By at the left of wire 2.
        constexpr double muOver2Pi = kMu0 / (2.0 * std::numbers::pi);
        const double by1 = muOver2Pi * (p1 / d1), by2 = -muOver2Pi * (p2 / d2);
        if (!std::isnormal(by1) || !std::isnormal(by2))
            return invalid("Campo magnético fuera de rango");

        // Check each ideal field independently by the existing truncated Biot-Savart
        // quadrature. Its integration bounds scale with observation distance, not
        // with the length of any physical apparatus.
        const auto left = solveMagnetostatic2D("wire", p1, d1, 1);
        const auto right = solveMagnetostatic2D("wire", p2, d2, 1);
        const double net = by1 + by2;
        if (!left.ok || !right.ok || std::abs(left.bCenterT / by1 - 1.0) > 1e-3 ||
            std::abs(-right.bCenterT / by2 - 1.0) > 1e-3 ||
            std::abs(d1 / p3 + d2 / p3 - 1.0) > 1e-12 || std::abs(net / by1) > 1e-12)
            return invalid("No se pudo verificar el equilibrio de los campos");
        r.wireNull = WireNullFields{p1, p2, p3, by1, by2, left.bCenterT, -right.bCenterT};
        r.primaryMetric = d1;
        r.secondaryMetric = d2;
        r.tertiaryMetric = net;
        r.conservationVerified = true;
        r.summary = "Referencia transversal EM-I 8.4, no guía oficial FI ni medición de hardware: "
                    "hilos ideales en el vacío, I positiva en +z, d1 y d2 (m), suma de By (T)";
        r.ok = true;
        return r;
    }

    r.error = "Experimento de fisica desconocido (use shm, venturi, carnot, optics o wire_null:I1_A:I2_A:d_m)";
    return r;
}

std::string physicsBenchToJson(const PhysicsBenchResult& r) {
    using namespace curriculum::detail;
    std::ostringstream os;
    os << "{\"schema\":\"tec.physics-bench/4.0\",\"ok\":" << boolean(r.ok)
       << ",\"error\":" << q(r.error)
       << ",\"experiment\":" << q(r.experiment)
       << ",\"primaryMetric\":" << num(r.primaryMetric)
       << ",\"secondaryMetric\":" << num(r.secondaryMetric)
       << ",\"tertiaryMetric\":" << num(r.tertiaryMetric)
       << ",\"conservationVerified\":" << boolean(r.conservationVerified)
       << ",\"summary\":" << q(r.summary);
    if (r.wireNull) {
        const auto& w = *r.wireNull;
        os << ",\"wireNull\":{\"current1A\":" << num(w.current1A)
           << ",\"current2A\":" << num(w.current2A)
           << ",\"separationM\":" << num(w.separationM)
           << ",\"distance1M\":" << num(r.primaryMetric)
           << ",\"distance2M\":" << num(r.secondaryMetric)
           << ",\"by1T\":" << num(w.by1T) << ",\"by2T\":" << num(w.by2T)
           << ",\"netByT\":" << num(r.tertiaryMetric)
           << ",\"biotSavartBy1T\":" << num(w.biotSavartBy1T)
           << ",\"biotSavartBy2T\":" << num(w.biotSavartBy2T) << "}";
    }
    os << "}";
    return os.str();
}

// ============================================================================
// 7. Digital Timing, Metastability, Bus Contention & Static-Hazard Glitches
// ============================================================================

DigitalTimingResult analyzeDigitalTiming(const std::string& logicFamily,
                                         double dataArrivalBeforeClkNs,
                                         double dataHoldAfterClkNs,
                                         const std::vector<lab::digital::Logic>& busDrivers,
                                         bool checkComplementHazard) {
    using namespace lab::digital;
    DigitalTimingResult r;
    r.logicFamily = logicFamily;
    if ((logicFamily != "74LS" && logicFamily != "74HC" && logicFamily != "CD4000") ||
        !std::isfinite(dataArrivalBeforeClkNs) || !std::isfinite(dataHoldAfterClkNs)) return r;
    if (logicFamily == "74HC") {
        r.tpLH_ns = 8.0; r.tpHL_ns = 8.0; r.tSetup_ns = 12.0; r.tHold_ns = 3.0;
    } else if (logicFamily == "CD4000") {
        r.tpLH_ns = 60.0; r.tpHL_ns = 60.0; r.tSetup_ns = 40.0; r.tHold_ns = 10.0;
    } else {
        r.logicFamily = "74LS";
        r.tpLH_ns = 9.0; r.tpHL_ns = 10.0; r.tSetup_ns = 20.0; r.tHold_ns = 5.0;
    }

    // Setup/Hold window violation -> Metastable X output
    r.setupViolation = dataArrivalBeforeClkNs < r.tSetup_ns;
    r.holdViolation = dataHoldAfterClkNs < r.tHold_ns;
    r.metastableOutput = r.setupViolation || r.holdViolation;
    // The D probe samples a high pulse; the tri-state bus is a separate experiment.
    Sequential probe;
    r.flipFlopQ = probe.sample(Logic::One, Logic::Zero, {r.metastableOutput ? Logic::X : Logic::One})[0];
    r.busContention = std::find(busDrivers.begin(), busDrivers.end(), Logic::Zero) != busDrivers.end() &&
                      std::find(busDrivers.begin(), busDrivers.end(), Logic::One) != busDrivers.end();
    r.resolvedBus = busDrivers.empty() ? Logic::Z : gate(Gate::Resolve, busDrivers);

    if (checkComplementHazard) {
        // Static-1 hazard at A OR NOT(A) on the falling input. Measure actual
        // transitions after warm-up, using transport delay, not inertial filtering.
        DigitalCircuit circuit;
        const auto rise = static_cast<std::uint64_t>(r.tpLH_ns);
        const auto fall = static_cast<std::uint64_t>(r.tpHL_ns);
        circuit.addGate("b", Gate::Not, {"a"}, rise);
        circuit.addGate("y", Gate::Or, {"a", "b"});
        circuit.drive("a", Logic::One, 0);
        const auto edge = std::max(rise, fall) + 1;
        circuit.drive("a", Logic::Zero, edge);
        circuit.run(edge - 1);
        auto previous = circuit.read("y");
        std::uint64_t lowStart = 0;
        for (std::uint64_t t = edge; t <= edge + rise + fall; ++t) {
            circuit.run(t);
            const auto output = circuit.read("y");
            if (previous == Logic::One && output == Logic::Zero) lowStart = t;
            if (lowStart && previous == Logic::Zero && output == Logic::One) {
                r.staticHazardGlitch = true;
                r.glitchWidthNs = static_cast<double>(t - lowStart);
                break;
            }
            previous = output;
        }
    }
    r.ok = true;
    return r;
}

std::string digitalTimingToJson(const DigitalTimingResult& r) {
    using namespace curriculum::detail;
    auto l4Str = [](lab::digital::Logic v) {
        if (v == lab::digital::Logic::Zero) return "0";
        if (v == lab::digital::Logic::One) return "1";
        if (v == lab::digital::Logic::Z) return "Z";
        return "X";
    };
    std::ostringstream os;
    os << "{\"schema\":\"tec.digital-timing/4.0\",\"ok\":" << boolean(r.ok)
       << ",\"logicFamily\":" << q(r.logicFamily)
       << ",\"tpLH_ns\":" << num(r.tpLH_ns) << ",\"tpHL_ns\":" << num(r.tpHL_ns)
       << ",\"tSetup_ns\":" << num(r.tSetup_ns) << ",\"tHold_ns\":" << num(r.tHold_ns)
       << ",\"setupViolation\":" << boolean(r.setupViolation)
       << ",\"holdViolation\":" << boolean(r.holdViolation)
       << ",\"metastableOutput\":" << boolean(r.metastableOutput)
       << ",\"flipFlopQ\":" << q(l4Str(r.flipFlopQ))
       << ",\"busContention\":" << boolean(r.busContention)
       << ",\"resolvedBus\":" << q(l4Str(r.resolvedBus))
       << ",\"staticHazardGlitch\":" << boolean(r.staticHazardGlitch)
       << ",\"glitchWidthNs\":" << num(r.glitchWidthNs) << "}";
    return os.str();
}

} // namespace lab::physics
