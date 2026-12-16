#include "physics/multidomain_engines.h"
#include "curriculum/json_text.h"
#include "engine.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <numbers>
#include <initializer_list>
#include <limits>
#include <locale>
#include <numeric>
#include <sstream>
#include <vector>

namespace lab::physics {
namespace {

constexpr double kEps0 = 8.8541878128e-12;
constexpr double kMu0 = 4.0 * std::numbers::pi * 1e-7;
constexpr double kC0 = 299792458.0;
constexpr double kBoltzEv = 8.617333262e-5; // eV/K

bool allFinite(std::initializer_list<double> values) {
    return std::all_of(values.begin(), values.end(), [](double x) { return std::isfinite(x); });
}

void fftInPlace(std::vector<std::complex<double>>& a) {
    const std::size_t n = a.size();
    for (std::size_t i = 1, j = 0; i < n; ++i) {
        std::size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap(a[i], a[j]);
    }
    for (std::size_t len = 2; len <= n; len <<= 1) {
        const double ang = -2.0 * std::numbers::pi / static_cast<double>(len);
        const std::complex<double> wlen(std::cos(ang), std::sin(ang));
        for (std::size_t i = 0; i < n; i += len) {
            std::complex<double> w(1.0, 0.0);
            for (std::size_t j = 0; j < len / 2; ++j) {
                const auto u = a[i + j];
                const auto v = a[i + j + len / 2] * w;
                a[i + j] = u + v;
                a[i + j + len / 2] = u - v;
                w *= wlen;
            }
        }
    }
}

// Encode IEEE double into 8-byte IBM System/360 floating point (GDSII REAL8 standard)
void appendGdsReal8(std::vector<std::uint8_t>& out, double val) {
    if (val == 0.0) {
        for (int i = 0; i < 8; ++i) out.push_back(0);
        return;
    }
    const bool neg = val < 0.0;
    double m = std::fabs(val);
    int exp16 = 0;
    while (m >= 1.0) { m /= 16.0; ++exp16; }
    while (m < 1.0 / 16.0) { m *= 16.0; --exp16; }
    const std::uint8_t b0 = static_cast<std::uint8_t>((neg ? 0x80u : 0x00u) | static_cast<unsigned>(exp16 + 64));
    out.push_back(b0);
    for (int i = 0; i < 7; ++i) {
        m *= 256.0;
        const int byteVal = std::clamp(static_cast<int>(std::floor(m)), 0, 255);
        m -= static_cast<double>(byteVal);
        out.push_back(static_cast<std::uint8_t>(byteVal));
    }
}

void appendBe16(std::vector<std::uint8_t>& out, std::uint16_t v) {
    out.push_back(static_cast<std::uint8_t>((v >> 8) & 0xFFu));
    out.push_back(static_cast<std::uint8_t>(v & 0xFFu));
}

void appendBe32(std::vector<std::uint8_t>& out, std::int32_t v) {
    const std::uint32_t u = static_cast<std::uint32_t>(v);
    out.push_back(static_cast<std::uint8_t>((u >> 24) & 0xFFu));
    out.push_back(static_cast<std::uint8_t>((u >> 16) & 0xFFu));
    out.push_back(static_cast<std::uint8_t>((u >> 8) & 0xFFu));
    out.push_back(static_cast<std::uint8_t>(u & 0xFFu));
}

void appendGdsRecord(std::vector<std::uint8_t>& out, std::uint16_t recType, const std::vector<std::uint8_t>& payload = {}) {
    const std::uint16_t totalLen = static_cast<std::uint16_t>(4u + payload.size());
    appendBe16(out, totalLen);
    appendBe16(out, recType);
    out.insert(out.end(), payload.begin(), payload.end());
}

void appendGdsStrRecord(std::vector<std::uint8_t>& out, std::uint16_t recType, std::string s) {
    if ((s.size() & 1u) != 0) s.push_back('\0'); // GDSII ASCII records must have even length
    std::vector<std::uint8_t> pay(s.begin(), s.end());
    appendGdsRecord(out, recType, pay);
}

std::uint16_t readBe16(const std::vector<std::uint8_t>& b, std::size_t off) {
    return static_cast<std::uint16_t>((static_cast<std::uint16_t>(b[off]) << 8) | b[off + 1]);
}

std::int32_t readBe32(const std::vector<std::uint8_t>& b, std::size_t off) {
    return static_cast<std::int32_t>(
        (static_cast<std::uint32_t>(b[off]) << 24) |
        (static_cast<std::uint32_t>(b[off + 1]) << 16) |
        (static_cast<std::uint32_t>(b[off + 2]) << 8) |
        static_cast<std::uint32_t>(b[off + 3]));
}

} // namespace

// ============================================================================
// 8. 3D Volumetric Electromagnetism (Yee 3D FDTD Cavity + 3D Laplace SOR)
// ============================================================================

Em3dFdtdResult solveEm3dFdtdCavity(const Em3dFdtdParams& p) {
    Em3dFdtdResult res;
    if (!allFinite({p.aM, p.bM, p.dM, p.er}) || p.aM <= 0.0 || p.bM <= 0.0 || p.dM <= 0.0 || p.er < 1.0 ||
        p.nx < 6 || p.ny < 6 || p.nz < 6 || p.nx > 48 || p.ny > 48 || p.nz > 48 ||
        p.timeSteps < 256 || p.timeSteps > 8192) {
        res.error = "Parametros 3D FDTD fuera de rango valido";
        return res;
    }

    const int nx = p.nx, ny = p.ny, nz = p.nz;
    res.nx = nx; res.ny = ny; res.nz = nz;
    res.timeSteps = p.timeSteps;

    const double dx = p.aM / static_cast<double>(nx);
    const double dy = p.bM / static_cast<double>(ny);
    const double dz = p.dM / static_cast<double>(nz);
    const double cMed = kC0 / std::sqrt(p.er);
    const double invDtMax = cMed * std::sqrt(1.0 / (dx * dx) + 1.0 / (dy * dy) + 1.0 / (dz * dz));
    const double dt = 0.92 / invDtMax;
    if (!std::isfinite(dt * 1e12) || dt <= 0.0) {
        res.error = "Paso temporal FDTD no representable";
        return res;
    }
    res.dtPs = dt * 1e12;
    res.courantNumber = dt * invDtMax;
    res.cflStable = res.courantNumber < 1.0;

    const double cH = dt / kMu0;
    const double cE = dt / (kEps0 * p.er);

    // 3D Yee staggered field grids padded to (nx+1)*(ny+1)*(nz+1)
    const int sx = nx + 1, sy = ny + 1, sz = nz + 1;
    const std::size_t gridSz = static_cast<std::size_t>(sx * sy * sz);
    std::vector<double> Ex(gridSz, 0.0), Ey(gridSz, 0.0), Ez(gridSz, 0.0);
    std::vector<double> Hx(gridSz, 0.0), Hy(gridSz, 0.0), Hz(gridSz, 0.0);
    auto id = [&](int i, int j, int k) -> std::size_t {
        return static_cast<std::size_t>((i * sy + j) * sz + k);
    };

    // Broadband Gaussian soft-source placed at cavity center (TE101 antinode; avoids even modes)
    const int srcI = nx / 2, srcJ = ny / 2, srcK = nz / 2;
    const int prbI = std::clamp(nx / 2 + 1, 1, nx - 1);
    const int prbJ = ny / 2;
    const int prbK = std::clamp(nz / 2 + 1, 1, nz - 1);

    // Pulse width tuned strictly from grid spacing (~10 cells) — zero circularity with analytical f101
    const double tau = 14.0 * dt;
    const double t0 = 4.5 * tau;

    res.probeEySeries.reserve(static_cast<std::size_t>(p.timeSteps));
    bool diverged = false;

    for (int n = 0; n < p.timeSteps; ++n) {
        // 1. Update H^{n+1/2} = H^{n-1/2} - (dt/mu0) * curl(E^n)
        for (int i = 0; i <= nx; ++i) {
            for (int j = 0; j < ny; ++j) {
                for (int k = 0; k < nz; ++k) {
                    const double dEz_dy = (Ez[id(i, j + 1, k)] - Ez[id(i, j, k)]) / dy;
                    const double dEy_dz = (Ey[id(i, j, k + 1)] - Ey[id(i, j, k)]) / dz;
                    Hx[id(i, j, k)] -= cH * (dEz_dy - dEy_dz);
                }
            }
        }
        for (int i = 0; i < nx; ++i) {
            for (int j = 0; j <= ny; ++j) {
                for (int k = 0; k < nz; ++k) {
                    const double dEx_dz = (Ex[id(i, j, k + 1)] - Ex[id(i, j, k)]) / dz;
                    const double dEz_dx = (Ez[id(i + 1, j, k)] - Ez[id(i, j, k)]) / dx;
                    Hy[id(i, j, k)] -= cH * (dEx_dz - dEz_dx);
                }
            }
        }
        for (int i = 0; i < nx; ++i) {
            for (int j = 0; j < ny; ++j) {
                for (int k = 0; k <= nz; ++k) {
                    const double dEy_dx = (Ey[id(i + 1, j, k)] - Ey[id(i, j, k)]) / dx;
                    const double dEx_dy = (Ex[id(i, j + 1, k)] - Ex[id(i, j, k)]) / dy;
                    Hz[id(i, j, k)] -= cH * (dEy_dx - dEx_dy);
                }
            }
        }

        // 2. Update interior E^{n+1} = E^n + (dt/eps) * curl(H^{n+1/2}); PEC boundary tangential E stays 0
        for (int i = 0; i < nx; ++i) {
            for (int j = 1; j < ny; ++j) {
                for (int k = 1; k < nz; ++k) {
                    const double dHz_dy = (Hz[id(i, j, k)] - Hz[id(i, j - 1, k)]) / dy;
                    const double dHy_dz = (Hy[id(i, j, k)] - Hy[id(i, j, k - 1)]) / dz;
                    Ex[id(i, j, k)] += cE * (dHz_dy - dHy_dz);
                }
            }
        }
        for (int i = 1; i < nx; ++i) {
            for (int j = 0; j < ny; ++j) {
                for (int k = 1; k < nz; ++k) {
                    const double dHx_dz = (Hx[id(i, j, k)] - Hx[id(i, j, k - 1)]) / dz;
                    const double dHz_dx = (Hz[id(i, j, k)] - Hz[id(i - 1, j, k)]) / dx;
                    Ey[id(i, j, k)] += cE * (dHx_dz - dHz_dx);
                }
            }
        }
        for (int i = 1; i < nx; ++i) {
            for (int j = 1; j < ny; ++j) {
                for (int k = 0; k < nz; ++k) {
                    const double dHy_dx = (Hy[id(i, j, k)] - Hy[id(i - 1, j, k)]) / dx;
                    const double dHx_dy = (Hx[id(i, j, k)] - Hx[id(i, j - 1, k)]) / dy;
                    Ez[id(i, j, k)] += cE * (dHy_dx - dHx_dy);
                }
            }
        }

        // 3. Soft Gaussian pulse injection along Y (uniform column in y excites pure TE_{m0p} modes cleanly)
        const double t = static_cast<double>(n) * dt;
        const double u = (t - t0) / tau;
        if (std::fabs(u) < 6.0) {
            const double pulse = std::exp(-0.5 * u * u);
            for (int j = 0; j < ny; ++j) {
                Ey[id(srcI, j, srcK)] += pulse;
            }
        }

        const double vPrb = Ey[id(prbI, prbJ, prbK)];
        if (!std::isfinite(vPrb) || std::fabs(vPrb) > 1e12) {
            diverged = true;
            break;
        }
        res.probeEySeries.push_back(vPrb);
    }

    if (diverged) {
        res.error = "Divergencia numerica CFL en 3D FDTD";
        res.cflStable = false;
        return res;
    }

    // Compute total stored 3D EM energy at final step
    double eEnergy = 0.0, hEnergy = 0.0;
    const double dV = dx * dy * dz;
    for (std::size_t q = 0; q < gridSz; ++q) {
        eEnergy += 0.5 * kEps0 * p.er * (Ex[q] * Ex[q] + Ey[q] * Ey[q] + Ez[q] * Ez[q]) * dV;
        hEnergy += 0.5 * kMu0 * (Hx[q] * Hx[q] + Hy[q] * Hy[q] + Hz[q] * Hz[q]) * dV;
    }
    res.totalEmEnergyJ = eEnergy + hEnergy;

    // Blind zero-padded radix-2 FFT on steady cavity ring-down (after source decays)
    std::size_t nFft = 8192;
    while (nFft < res.probeEySeries.size() * 4u) nFft <<= 1;
    std::vector<std::complex<double>> buf(nFft, {0.0, 0.0});
    const std::size_t startIdx = std::min<std::size_t>(res.probeEySeries.size() / 8u, 120u);
    const std::size_t Nwin = res.probeEySeries.size() - startIdx;
    double meanVal = 0.0;
    for (std::size_t k = 0; k < Nwin; ++k) meanVal += res.probeEySeries[startIdx + k];
    meanVal /= static_cast<double>(std::max<std::size_t>(1, Nwin));
    for (std::size_t k = 0; k < Nwin; ++k) {
        const double w = 0.5 * (1.0 - std::cos(2.0 * std::numbers::pi * static_cast<double>(k) / static_cast<double>(Nwin - 1)));
        buf[k] = {(res.probeEySeries[startIdx + k] - meanVal) * w, 0.0};
    }
    fftInPlace(buf);

    // Find lowest prominent resonance peak blindly (threshold >= 25% of global max magnitude)
    const std::size_t maxBin = nFft / 4;
    double globalMax = 0.0;
    for (std::size_t k = 2; k < maxBin; ++k) {
        globalMax = std::max(globalMax, std::abs(buf[k]));
    }
    std::size_t peakBin = 0;
    for (std::size_t k = 3; k + 1 < maxBin; ++k) {
        const double mPrev = std::abs(buf[k - 1]);
        const double mCur = std::abs(buf[k]);
        const double mNext = std::abs(buf[k + 1]);
        if (mCur > mPrev && mCur >= mNext && mCur >= 0.25 * globalMax) {
            peakBin = k;
            break;
        }
    }
    if (!peakBin || !std::isfinite(res.totalEmEnergyJ) || res.totalEmEnergyJ <= 0.0) {
        res.error = "Sin resonancia FDTD resoluble: revise la malla y el intervalo de observacion";
        return res;
    }
    // Parabolic interpolation around peakBin
    double frac = 0.0;
    if (peakBin > 1 && peakBin + 1 < maxBin) {
        const double y0 = std::abs(buf[peakBin - 1]);
        const double y1 = std::abs(buf[peakBin]);
        const double y2 = std::abs(buf[peakBin + 1]);
        const double denom = (y0 - 2.0 * y1 + y2);
        if (std::fabs(denom) > 1e-18) frac = 0.5 * (y0 - y2) / denom;
    }
    const double dfHz = 1.0 / (static_cast<double>(nFft) * dt);
    const double fPeakHz = (static_cast<double>(peakBin) + frac) * dfHz;
    res.peakFreqGHz = fPeakHz * 1e-9;

    // Independent analytical TE101 cavity resonance for comparison
    const double f101Hz = (cMed * 0.5) * std::sqrt(1.0 / (p.aM * p.aM) + 1.0 / (p.dM * p.dM));
    res.analyticalTe101GHz = f101Hz * 1e-9;
    res.relErrorPct = std::fabs(res.peakFreqGHz - res.analyticalTe101GHz) / std::max(1e-12, res.analyticalTe101GHz) * 100.0;
    res.ok = true;
    return res;
}

std::string em3dFdtdToJson(const Em3dFdtdResult& r) {
    using namespace curriculum::detail;
    std::ostringstream os;
    os << "{\"schema\":\"tec.em3d-fdtd/1.0\",\"ok\":" << boolean(r.ok)
       << ",\"error\":" << q(r.error)
       << ",\"grid\":[" << r.nx << "," << r.ny << "," << r.nz << "]"
       << ",\"timeSteps\":" << r.timeSteps
       << ",\"dtPs\":" << num(r.dtPs)
       << ",\"courantNumber\":" << num(r.courantNumber)
       << ",\"cflStable\":" << boolean(r.cflStable)
       << ",\"peakFreqGHz\":" << num(r.peakFreqGHz)
       << ",\"analyticalTe101GHz\":" << num(r.analyticalTe101GHz)
       << ",\"relErrorPct\":" << num(r.relErrorPct)
       << ",\"totalEmEnergyJ\":" << num(r.totalEmEnergyJ) << "}";
    return os.str();
}

Em3dWaveguideResult solveEm3dWaveguideTe10(const Em3dWaveguideParams& p) {
    Em3dWaveguideResult res;
    if (!allFinite({p.aM, p.bM, p.lengthM, p.freqGHz, p.er}) ||
        p.aM <= 0.0 || p.bM <= 0.0 || p.lengthM <= 0.0 || p.freqGHz <= 0.0 || p.er < 1.0 ||
        p.nx < 6 || p.ny < 4 || p.nz < 24 || p.nx > 40 || p.ny > 32 || p.nz > 120 ||
        p.timeSteps < 200 || p.timeSteps > 6000) {
        res.error = "Parametros de guia de onda 3D FDTD fuera de rango valido";
        return res;
    }

    const int nx = p.nx, ny = p.ny, nz = p.nz;
    const double dx = p.aM / static_cast<double>(nx);
    const double dy = p.bM / static_cast<double>(ny);
    const double dz = p.lengthM / static_cast<double>(nz);
    const double cMed = kC0 / std::sqrt(p.er);
    const double invDtMax = cMed * std::sqrt(1.0 / (dx * dx) + 1.0 / (dy * dy) + 1.0 / (dz * dz));
    const double dt = 0.90 / invDtMax;
    if (!std::isfinite(dt * 1e12) || dt <= 0.0 || p.freqGHz * 1e9 * dt >= 0.5) {
        res.error = "Paso temporal de guia FDTD invalido o frecuencia fuera de Nyquist";
        return res;
    }

    res.freqGHz = p.freqGHz;
    res.dtPs = dt * 1e12;
    res.courantNumber = dt * invDtMax;
    res.cflStable = res.courantNumber < 1.0;

    const double fHz = p.freqGHz * 1e9;
    const double fcHz = cMed / (2.0 * p.aM);
    res.cutoffTe10GHz = fcHz * 1e-9;
    res.propagating = fHz > fcHz;

    const double k0 = 2.0 * std::numbers::pi * fHz / cMed;
    const double kc = std::numbers::pi / p.aM;
    const double etaMed = std::sqrt(kMu0 / (kEps0 * p.er));
    if (res.propagating) {
        const double beta = std::sqrt(std::max(1e-18, k0 * k0 - kc * kc));
        res.guidedWavelengthMm = (2.0 * std::numbers::pi / beta) * 1e3;
        res.waveImpedanceOhm = etaMed / std::sqrt(std::max(1e-9, 1.0 - (fcHz / fHz) * (fcHz / fHz)));
    }

    // 1st-order Mur ABC velocity tuned to guided phase velocity (clamped strictly below dz/dt for stability)
    double vMur = cMed;
    if (res.propagating) {
        const double vpGuided = cMed / std::sqrt(std::max(0.15, 1.0 - (fcHz / fHz) * (fcHz / fHz)));
        vMur = std::min(vpGuided, 0.92 * dz / dt);
    }
    const double cMur = (vMur * dt - dz) / (vMur * dt + dz);
    res.murBoundaryReflectionCoeff = std::fabs(cMur);

    const double cH = dt / kMu0;
    const double cE = dt / (kEps0 * p.er);
    const int sx = nx + 1, sy = ny + 1, sz = nz + 1;
    const std::size_t gridSz = static_cast<std::size_t>(sx * sy * sz);
    std::vector<double> Ex(gridSz, 0.0), Ey(gridSz, 0.0), Ez(gridSz, 0.0);
    std::vector<double> Hx(gridSz, 0.0), Hy(gridSz, 0.0), Hz(gridSz, 0.0);
    auto id = [&](int i, int j, int k) -> std::size_t {
        return static_cast<std::size_t>((i * sy + j) * sz + k);
    };

    const std::size_t sliceSz = static_cast<std::size_t>(sx * sy);
    std::vector<double> eyPrev0(sliceSz, 0.0), eyPrev1(sliceSz, 0.0);
    std::vector<double> eyPrevNm1(sliceSz, 0.0), eyPrevN(sliceSz, 0.0);
    std::vector<double> exPrev0(sliceSz, 0.0), exPrev1(sliceSz, 0.0);
    std::vector<double> exPrevNm1(sliceSz, 0.0), exPrevN(sliceSz, 0.0);
    auto sid = [&](int i, int j) -> std::size_t {
        return static_cast<std::size_t>(i * sy + j);
    };

    const int kSrc = 4;
    const int kNear = nz / 3;
    const int kFar = (2 * nz) / 3;
    const double probeDistM = static_cast<double>(kFar - kNear) * dz;
    if (!res.propagating) {
        const double alpha = std::sqrt(std::max(0.0, kc * kc - k0 * k0));
        res.analyticalAttenDb = 20.0 * std::log10(std::exp(alpha * probeDistM));
    } else {
        res.analyticalAttenDb = 0.0;
    }

    const int iMid = nx / 2;
    const int jMid = ny / 2;
    // Smooth raised-cosine ramp (>= 3 RF periods) prevents broadband turn-on transients above fc
    const int rampSteps = std::clamp(static_cast<int>(std::ceil(3.0 / (fHz * dt))), 120, p.timeSteps / 2);
    const int measStart = std::max(rampSteps + 120, (p.timeSteps * 70) / 100);
    double nearSq = 0.0, farSq = 0.0;
    int measCount = 0;
    bool diverged = false;

    for (int n = 0; n < p.timeSteps; ++n) {
        for (int i = 0; i <= nx; ++i) {
            for (int j = 0; j < ny; ++j) {
                for (int k = 0; k < nz; ++k) {
                    const double dEz_dy = (Ez[id(i, j + 1, k)] - Ez[id(i, j, k)]) / dy;
                    const double dEy_dz = (Ey[id(i, j, k + 1)] - Ey[id(i, j, k)]) / dz;
                    Hx[id(i, j, k)] -= cH * (dEz_dy - dEy_dz);
                }
            }
        }
        for (int i = 0; i < nx; ++i) {
            for (int j = 0; j <= ny; ++j) {
                for (int k = 0; k < nz; ++k) {
                    const double dEx_dz = (Ex[id(i, j, k + 1)] - Ex[id(i, j, k)]) / dz;
                    const double dEz_dx = (Ez[id(i + 1, j, k)] - Ez[id(i, j, k)]) / dx;
                    Hy[id(i, j, k)] -= cH * (dEx_dz - dEz_dx);
                }
            }
        }
        for (int i = 0; i < nx; ++i) {
            for (int j = 0; j < ny; ++j) {
                for (int k = 0; k <= nz; ++k) {
                    const double dEy_dx = (Ey[id(i + 1, j, k)] - Ey[id(i, j, k)]) / dx;
                    const double dEx_dy = (Ex[id(i, j + 1, k)] - Ex[id(i, j, k)]) / dy;
                    Hz[id(i, j, k)] -= cH * (dEy_dx - dEx_dy);
                }
            }
        }

        for (int i = 0; i <= nx; ++i) {
            for (int j = 0; j <= ny; ++j) {
                const std::size_t q = sid(i, j);
                eyPrev0[q] = Ey[id(i, j, 0)];
                eyPrev1[q] = Ey[id(i, j, 1)];
                eyPrevNm1[q] = Ey[id(i, j, nz - 1)];
                eyPrevN[q] = Ey[id(i, j, nz)];
                exPrev0[q] = Ex[id(i, j, 0)];
                exPrev1[q] = Ex[id(i, j, 1)];
                exPrevNm1[q] = Ex[id(i, j, nz - 1)];
                exPrevN[q] = Ex[id(i, j, nz)];
            }
        }

        for (int i = 0; i < nx; ++i) {
            for (int j = 1; j < ny; ++j) {
                for (int k = 1; k < nz; ++k) {
                    const double dHz_dy = (Hz[id(i, j, k)] - Hz[id(i, j - 1, k)]) / dy;
                    const double dHy_dz = (Hy[id(i, j, k)] - Hy[id(i, j, k - 1)]) / dz;
                    Ex[id(i, j, k)] += cE * (dHz_dy - dHy_dz);
                }
            }
        }
        for (int i = 1; i < nx; ++i) {
            for (int j = 0; j < ny; ++j) {
                for (int k = 1; k < nz; ++k) {
                    const double dHx_dz = (Hx[id(i, j, k)] - Hx[id(i, j, k - 1)]) / dz;
                    const double dHz_dx = (Hz[id(i, j, k)] - Hz[id(i - 1, j, k)]) / dx;
                    Ey[id(i, j, k)] += cE * (dHx_dz - dHz_dx);
                }
            }
        }
        for (int i = 1; i < nx; ++i) {
            for (int j = 1; j < ny; ++j) {
                for (int k = 0; k < nz; ++k) {
                    const double dHy_dx = (Hy[id(i, j, k)] - Hy[id(i - 1, j, k)]) / dx;
                    const double dHx_dy = (Hx[id(i, j, k)] - Hx[id(i, j - 1, k)]) / dy;
                    Ez[id(i, j, k)] += cE * (dHy_dx - dHx_dy);
                }
            }
        }

        const double t = static_cast<double>(n) * dt;
        const double ramp = (n < rampSteps)
            ? 0.5 * (1.0 - std::cos(std::numbers::pi * static_cast<double>(n) / static_cast<double>(rampSteps)))
            : 1.0;
        const double drive = ramp * std::sin(2.0 * std::numbers::pi * fHz * t);
        for (int i = 1; i < nx; ++i) {
            const double modeProfile = std::sin(std::numbers::pi * static_cast<double>(i) / static_cast<double>(nx));
            for (int j = 0; j < ny; ++j) {
                Ey[id(i, j, kSrc)] += drive * modeProfile;
            }
        }

        // 1st-order Mur ABC at Z=0 and Z=nz waveguide ports
        for (int i = 1; i < nx; ++i) {
            for (int j = 0; j < ny; ++j) {
                const std::size_t q = sid(i, j);
                Ey[id(i, j, 0)] = eyPrev1[q] + cMur * (Ey[id(i, j, 1)] - eyPrev0[q]);
                Ey[id(i, j, nz)] = eyPrevNm1[q] + cMur * (Ey[id(i, j, nz - 1)] - eyPrevN[q]);
            }
        }
        for (int i = 0; i < nx; ++i) {
            for (int j = 1; j < ny; ++j) {
                const std::size_t q = sid(i, j);
                Ex[id(i, j, 0)] = exPrev1[q] + cMur * (Ex[id(i, j, 1)] - exPrev0[q]);
                Ex[id(i, j, nz)] = exPrevNm1[q] + cMur * (Ex[id(i, j, nz - 1)] - exPrevN[q]);
            }
        }

        const double vNear = Ey[id(iMid, jMid, kNear)];
        const double vFar = Ey[id(iMid, jMid, kFar)];
        if (!std::isfinite(vNear) || !std::isfinite(vFar) || std::fabs(vNear) > 1e12) {
            diverged = true;
            break;
        }
        if (n >= measStart) {
            nearSq += vNear * vNear;
            farSq += vFar * vFar;
            ++measCount;
        }
    }

    if (diverged || measCount == 0) {
        res.error = "Divergencia numerica en guia de onda 3D FDTD con Mur ABC";
        res.cflStable = false;
        return res;
    }

    res.nearProbeRms = std::sqrt(nearSq / static_cast<double>(measCount));
    res.farProbeRms = std::sqrt(farSq / static_cast<double>(measCount));
    const double ratio = res.farProbeRms / std::max(1e-18, res.nearProbeRms);
    res.measuredAttenDb = -20.0 * std::log10(std::max(1e-12, ratio));
    res.ok = true;
    return res;
}

std::string em3dWaveguideToJson(const Em3dWaveguideResult& r) {
    using namespace curriculum::detail;
    std::ostringstream os;
    os << "{\"schema\":\"tec.em3d-waveguide/1.0\",\"ok\":" << boolean(r.ok)
       << ",\"error\":" << q(r.error)
       << ",\"freqGHz\":" << num(r.freqGHz)
       << ",\"cutoffTe10GHz\":" << num(r.cutoffTe10GHz)
       << ",\"propagating\":" << boolean(r.propagating)
       << ",\"cflStable\":" << boolean(r.cflStable)
       << ",\"courantNumber\":" << num(r.courantNumber)
       << ",\"dtPs\":" << num(r.dtPs)
       << ",\"guidedWavelengthMm\":" << num(r.guidedWavelengthMm)
       << ",\"waveImpedanceOhm\":" << num(r.waveImpedanceOhm)
       << ",\"analyticalAttenDb\":" << num(r.analyticalAttenDb)
       << ",\"measuredAttenDb\":" << num(r.measuredAttenDb)
       << ",\"nearProbeRms\":" << num(r.nearProbeRms)
       << ",\"farProbeRms\":" << num(r.farProbeRms) << "}";
    return os.str();
}

Em3dElectrostaticResult solveElectrostatic3D(const std::string& mode, int gridN, double voltageV, double er) {
    Em3dElectrostaticResult res;
    res.mode = mode;
    const int N = std::clamp(gridN, 13, 41);
    res.n = N;
    if (!allFinite({er, voltageV, voltageV * voltageV}) || er < 1.0 || std::fabs(voltageV) < 1e-9) {
        res.error = "Se requiere voltaje finito no nulo y permitividad relativa >= 1";
        return res;
    }
    const double epsR = er;
    // A fixed absolute residual prematurely accepts low-voltage fields.
    const double tolerance = std::fabs(voltageV) * 1e-9;

    const std::size_t total = static_cast<std::size_t>(N * N * N);
    std::vector<double> phi(total, 0.0);
    std::vector<std::uint8_t> fixed(total, 0u);
    auto idx = [&](int x, int y, int z) -> std::size_t {
        return static_cast<std::size_t>((z * N + y) * N + x);
    };

    if (mode == "parallel_plate_3d") {
        const double h = 1.0 / static_cast<double>(N - 1);
        for (int y = 0; y < N; ++y) {
            for (int x = 0; x < N; ++x) {
                phi[idx(x, y, 0)] = 0.0; fixed[idx(x, y, 0)] = 1;
                phi[idx(x, y, N - 1)] = voltageV; fixed[idx(x, y, N - 1)] = 1;
            }
        }
        for (int z = 1; z < N - 1; ++z)
            for (int y = 0; y < N; ++y)
                for (int x = 0; x < N; ++x) phi[idx(x, y, z)] = 0.5 * voltageV;

        const double omega = 1.75;
        double maxRes = std::numeric_limits<double>::infinity();
        int iter = 0;
        for (; iter < 1500 && maxRes > tolerance; ++iter) {
            maxRes = 0.0;
            for (int color = 0; color < 2; ++color) {
                for (int z = 1; z < N - 1; ++z) {
                    for (int y = 0; y < N; ++y) {
                        const int ym = std::max(0, y - 1), yp = std::min(N - 1, y + 1);
                        for (int x = 0; x < N; ++x) {
                            if (((x + y + z) & 1) != color) continue;
                            const int xm = std::max(0, x - 1), xp = std::min(N - 1, x + 1);
                            const double avg = (phi[idx(xm, y, z)] + phi[idx(xp, y, z)] +
                                                phi[idx(x, ym, z)] + phi[idx(x, yp, z)] +
                                                phi[idx(x, y, z - 1)] + phi[idx(x, y, z + 1)]) / 6.0;
                            const double diff = avg - phi[idx(x, y, z)];
                            phi[idx(x, y, z)] += omega * diff;
                            maxRes = std::max(maxRes, std::fabs(diff));
                        }
                    }
                }
            }
        }
        res.iterations = iter;
        res.maxResidual = maxRes;

        if (maxRes > tolerance) { res.error = "SOR sin convergencia en placas"; return res; }
        double energy = 0.0;
        const double dV = h * h * h;
        for (int z = 0; z < N - 1; ++z) {
            for (int y = 0; y < N - 1; ++y) {
                for (int x = 0; x < N - 1; ++x) {
                    const double ex = -(phi[idx(x + 1, y, z)] - phi[idx(x, y, z)]) / h;
                    const double ey = -(phi[idx(x, y + 1, z)] - phi[idx(x, y, z)]) / h;
                    const double ez = -(phi[idx(x, y, z + 1)] - phi[idx(x, y, z)]) / h;
                    energy += 0.5 * kEps0 * epsR * (ex * ex + ey * ey + ez * ez) * dV;
                }
            }
        }
        res.storedEnergyJ = energy;
        res.capacitanceNumericalF = 2.0 * energy / (voltageV * voltageV);
        res.capacitanceAnalyticalF = kEps0 * epsR * 1.0; // Unit 1m x 1m x 1m cube
        res.relErrorPct = std::fabs(res.capacitanceNumericalF - res.capacitanceAnalyticalF) / res.capacitanceAnalyticalF * 100.0;
        if (!allFinite({res.storedEnergyJ, res.capacitanceNumericalF, res.capacitanceAnalyticalF, res.relErrorPct}) ||
            res.storedEnergyJ <= 0.0 || res.capacitanceNumericalF <= 0.0) {
            res.error = "Energia o capacitancia SOR fuera del rango representable";
            return res;
        }
        res.ok = true;
        return res;
    }

    if (mode == "sphere") {
        // Concentric spherical capacitor on [-1, 1]^3: inner r <= a=0.30 at V, outer r >= b=0.85 at 0
        const double a = 0.30, b = 0.85;
        const double h = 2.0 / static_cast<double>(N - 1);
        for (int z = 0; z < N; ++z) {
            const double pz = -1.0 + z * h;
            for (int y = 0; y < N; ++y) {
                const double py = -1.0 + y * h;
                for (int x = 0; x < N; ++x) {
                    const double px = -1.0 + x * h;
                    const double r = std::sqrt(px * px + py * py + pz * pz);
                    if (r <= a) { phi[idx(x, y, z)] = voltageV; fixed[idx(x, y, z)] = 1; }
                    else if (r >= b) { phi[idx(x, y, z)] = 0.0; fixed[idx(x, y, z)] = 1; }
                    else { phi[idx(x, y, z)] = 0.5 * voltageV; }
                }
            }
        }
        auto segDist3 = [&](double x0, double y0, double z0, double dx, double dy, double dz, double& bndV) -> double {
            const double x1 = x0 + dx, y1 = y0 + dy, z1 = z0 + dz;
            const double r1 = std::sqrt(x1 * x1 + y1 * y1 + z1 * z1);
            if (r1 > a && r1 < b) return 1.0;
            const double targetR = (r1 <= a) ? a : b;
            bndV = (r1 <= a) ? voltageV : 0.0;
            const double qa = dx * dx + dy * dy + dz * dz;
            const double qb = 2.0 * (x0 * dx + y0 * dy + z0 * dz);
            const double qc = x0 * x0 + y0 * y0 + z0 * z0 - targetR * targetR;
            const double disc = std::max(0.0, qb * qb - 4.0 * qa * qc);
            const double t1 = (-qb - std::sqrt(disc)) / (2.0 * qa);
            const double t2 = (-qb + std::sqrt(disc)) / (2.0 * qa);
            double t = 1.0;
            if (t1 >= 0.0 && t1 <= 1.0) t = t1;
            else if (t2 >= 0.0 && t2 <= 1.0) t = t2;
            return std::clamp(t, 0.08, 1.0);
        };
        const double omega = 1.72;
        double maxRes = std::numeric_limits<double>::infinity();
        int iter = 0;
        for (; iter < 1200 && maxRes > tolerance; ++iter) {
            maxRes = 0.0;
            for (int color = 0; color < 2; ++color) {
                for (int z = 1; z < N - 1; ++z) {
                    const double pz = -1.0 + z * h;
                    for (int y = 1; y < N - 1; ++y) {
                        const double py = -1.0 + y * h;
                        for (int x = 1; x < N - 1; ++x) {
                            if (fixed[idx(x, y, z)] || ((x + y + z) & 1) != color) continue;
                            const double px = -1.0 + x * h;
                            double vXm = phi[idx(x - 1, y, z)], vXp = phi[idx(x + 1, y, z)];
                            double vYm = phi[idx(x, y - 1, z)], vYp = phi[idx(x, y + 1, z)];
                            double vZm = phi[idx(x, y, z - 1)], vZp = phi[idx(x, y, z + 1)];
                            const double hXm = fixed[idx(x - 1, y, z)] ? segDist3(px, py, pz, -h, 0, 0, vXm) : 1.0;
                            const double hXp = fixed[idx(x + 1, y, z)] ? segDist3(px, py, pz,  h, 0, 0, vXp) : 1.0;
                            const double hYm = fixed[idx(x, y - 1, z)] ? segDist3(px, py, pz, 0, -h, 0, vYm) : 1.0;
                            const double hYp = fixed[idx(x, y + 1, z)] ? segDist3(px, py, pz, 0,  h, 0, vYp) : 1.0;
                            const double hZm = fixed[idx(x, y, z - 1)] ? segDist3(px, py, pz, 0, 0, -h, vZm) : 1.0;
                            const double hZp = fixed[idx(x, y, z + 1)] ? segDist3(px, py, pz, 0, 0,  h, vZp) : 1.0;
                            const double wXm = 2.0 / (hXm * (hXm + hXp)), wXp = 2.0 / (hXp * (hXm + hXp));
                            const double wYm = 2.0 / (hYm * (hYm + hYp)), wYp = 2.0 / (hYp * (hYm + hYp));
                            const double wZm = 2.0 / (hZm * (hZm + hZp)), wZp = 2.0 / (hZp * (hZm + hZp));
                            const double nv = (wXm * vXm + wXp * vXp + wYm * vYm + wYp * vYp + wZm * vZm + wZp * vZp) /
                                              (wXm + wXp + wYm + wYp + wZm + wZp);
                            const double diff = nv - phi[idx(x, y, z)];
                            phi[idx(x, y, z)] += omega * diff;
                            maxRes = std::max(maxRes, std::fabs(diff));
                        }
                    }
                }
            }
        }
        res.iterations = iter;
        res.maxResidual = maxRes;

        if (maxRes > tolerance) { res.error = "SOR sin convergencia en esferas"; return res; }
        auto samplePhi = [&](double x, double y, double z) -> double {
            const double gx = (x + 1.0) / h, gy = (y + 1.0) / h, gz = (z + 1.0) / h;
            const int ix = std::clamp(static_cast<int>(std::floor(gx)), 0, N - 2);
            const int iy = std::clamp(static_cast<int>(std::floor(gy)), 0, N - 2);
            const int iz = std::clamp(static_cast<int>(std::floor(gz)), 0, N - 2);
            const double tx = gx - ix, ty = gy - iy, tz = gz - iz;
            double v = 0.0;
            for (int dz = 0; dz <= 1; ++dz)
                for (int dy = 0; dy <= 1; ++dy)
                    for (int dx = 0; dx <= 1; ++dx)
                        v += (dx ? tx : 1.0 - tx) * (dy ? ty : 1.0 - ty) * (dz ? tz : 1.0 - tz) *
                             phi[idx(ix + dx, iy + dy, iz + dz)];
            return v;
        };

        // Gauss's law spherical surface flux on r_mid = sqrt(a*b) using 600-point Fibonacci sphere
        const double rMid = std::sqrt(a * b);
        const double dr = h;
        constexpr int kPts = 600;
        const double golden = std::numbers::pi * (3.0 - std::sqrt(5.0));
        double flux = 0.0;
        const double dArea = 4.0 * std::numbers::pi * rMid * rMid / static_cast<double>(kPts);
        for (int k = 0; k < kPts; ++k) {
            const double ny = 1.0 - (static_cast<double>(k) + 0.5) * 2.0 / static_cast<double>(kPts);
            const double rad = std::sqrt(std::max(0.0, 1.0 - ny * ny));
            const double theta = golden * static_cast<double>(k);
            const double nx = std::cos(theta) * rad;
            const double nz = std::sin(theta) * rad;
            const double erField = -(samplePhi((rMid + 0.5 * dr) * nx, (rMid + 0.5 * dr) * ny, (rMid + 0.5 * dr) * nz) -
                                     samplePhi((rMid - 0.5 * dr) * nx, (rMid - 0.5 * dr) * ny, (rMid - 0.5 * dr) * nz)) / dr;
            flux += erField * dArea;
        }
        const double qTot = kEps0 * epsR * flux;
        res.storedEnergyJ = 0.5 * qTot * voltageV;
        res.capacitanceNumericalF = qTot / voltageV;
        res.capacitanceAnalyticalF = 4.0 * std::numbers::pi * kEps0 * epsR * (a * b) / (b - a);
        res.relErrorPct = std::fabs(res.capacitanceNumericalF - res.capacitanceAnalyticalF) / res.capacitanceAnalyticalF * 100.0;
        if (!allFinite({res.storedEnergyJ, res.capacitanceNumericalF, res.capacitanceAnalyticalF, res.relErrorPct}) ||
            res.storedEnergyJ <= 0.0 || res.capacitanceNumericalF <= 0.0) {
            res.error = "Energia o capacitancia SOR fuera del rango representable";
            return res;
        }
        res.ok = true;
        return res;
    }

    res.error = "Modo electrostatico 3D desconocido (use parallel_plate_3d o sphere)";
    return res;
}

std::string em3dElectrostaticToJson(const Em3dElectrostaticResult& r) {
    using namespace curriculum::detail;
    std::ostringstream os;
    os << "{\"schema\":\"tec.em3d-electrostatic/1.0\",\"ok\":" << boolean(r.ok)
       << ",\"error\":" << q(r.error)
       << ",\"mode\":" << q(r.mode)
       << ",\"n\":" << r.n
       << ",\"iterations\":" << r.iterations
       << ",\"maxResidual\":" << num(r.maxResidual)
       << ",\"storedEnergyJ\":" << num(r.storedEnergyJ)
       << ",\"capacitanceNumericalF\":" << num(r.capacitanceNumericalF)
       << ",\"capacitanceAnalyticalF\":" << num(r.capacitanceAnalyticalF)
       << ",\"relErrorPct\":" << num(r.relErrorPct) << "}";
    return os.str();
}

// ============================================================================
// 9. VLSI Process TCAD (Deal-Grove + Crank-Nicolson Diffusion + Rayleigh) & GDSII
// ============================================================================

VlsiTcadResult simulateVlsiProcessTcad(const VlsiTcadParams& p) {
    VlsiTcadResult res;
    if (!allFinite({p.oxTempC, p.oxTimeMin, p.initialOxideNm, p.implantDoseCm2, p.implantRpUm, p.implantDeltaRpUm,
                    p.substrateDopingCm3, p.annealTempC, p.annealTimeMin, p.wavelengthNm, p.numericalAperture,
                    p.k1Factor, p.k2Factor, p.maskPitchNm, p.maskLineWidthNm}) ||
        p.oxTempC < 600.0 || p.oxTempC > 1300.0 || p.oxTimeMin <= 0.0 || p.initialOxideNm < 0.0 ||
        p.implantDoseCm2 <= 0.0 || p.implantRpUm < 0.0 || p.implantDeltaRpUm <= 0.0 || p.substrateDopingCm3 <= 0.0 ||
        p.annealTempC <= -273.15 || p.annealTempC > 1300.0 || p.annealTimeMin < 0.0 ||
        p.wavelengthNm <= 0.0 || p.numericalAperture <= 0.0 || p.k1Factor <= 0.0 || p.k2Factor <= 0.0 ||
        p.maskLineWidthNm <= 0.0 || p.maskLineWidthNm >= p.maskPitchNm) {
        res.error = "Parametros VLSI TCAD fuera de rango fisico";
        return res;
    }

    // 1. Deal-Grove thermal oxidation on Si(100)
    const double tOxK = p.oxTempC + 273.15;
    const double B = p.wetOxidation
        ? 386.0 * std::exp(-0.78 / (kBoltzEv * tOxK))
        : 772.0 * std::exp(-1.23 / (kBoltzEv * tOxK));
    const double BoverA = p.wetOxidation
        ? 1.63e8 * std::exp(-2.05 / (kBoltzEv * tOxK))
        : 6.23e6 * std::exp(-2.00 / (kBoltzEv * tOxK));
    const double A = B / std::max(1e-18, BoverA);
    // Solve (xf - xi)(xf + xi + A) = B t for the specified initial
    // film in both ambients. Do not silently add an empirical 25 nm dry film.
    // Rationalize the positive increment to avoid cancellation for short times.
    const double xiUm = p.initialOxideNm * 1e-3;
    const double bt = B * (p.oxTimeMin / 60.0);
    const double linear = 2.0 * xiUm + A;
    const double xoUm = xiUm + 2.0 * bt / (std::hypot(linear, 2.0 * std::sqrt(bt)) + linear);
    res.oxideThicknessNm = xoUm * 1000.0;
    res.dealGroveLinearUmHr = BoverA;
    res.dealGroveParabolicUm2Hr = B;

    // 2. Ion Implantation (LSS Gaussian) + 1D Crank-Nicolson Fick Diffusion (Neumann zero-flux)
    // Boron in silicon, D0=0.76 cm²/s, Ea=3.46 eV. Enlarge the domain to
    // keep the far reflecting boundary outside the annealed implant profile.
    const double tAnnK = p.annealTempC + 273.15;
    const double D_um2s = 0.76 * std::exp(-3.46 / (kBoltzEv * tAnnK)) * 1e8;
    const double totalSec = p.annealTimeMin * 60.0;
    const double spread = std::hypot(p.implantDeltaRpUm, std::sqrt(2.0 * D_um2s * totalSec));
    const double domainUm = std::max({1.5, p.implantRpUm + 10.0 * p.implantDeltaRpUm + 0.8,
                                       p.implantRpUm + 8.0 * spread});
    const double gridSize = std::ceil(3.0 * domainUm / p.implantDeltaRpUm) + 1.0;
    if (!std::isfinite(gridSize) || gridSize > 4096) {
        res.error = "Resolucion insuficiente para el perfil de implantacion solicitado";
        return res;
    }
    const int M = std::max(240, static_cast<int>(gridSize));
    const double dxUm = domainUm / static_cast<double>(M - 1);
    const double dxCm = dxUm * 1e-4;
    std::vector<double> C(M, 0.0);
    const double rp = p.implantRpUm;
    const double drp = p.implantDeltaRpUm;
    const double peak = p.implantDoseCm2 / (std::sqrt(2.0 * std::numbers::pi) * (drp * 1e-4));
    for (int i = 0; i < M; ++i) {
        const double x = static_cast<double>(i) * dxUm;
        // Reflect tail across x=0 surface to maintain total implanted dose inside wafer
        const double z1 = (x - rp) / drp;
        const double z2 = (x + rp) / drp;
        C[i] = peak * (std::exp(-0.5 * z1 * z1) + std::exp(-0.5 * z2 * z2));
    }
    auto integrateDose = [&]() {
        double sum = 0.5 * (C[0] + C[M - 1]);
        for (int i = 1; i < M - 1; ++i) sum += C[i];
        return sum * dxCm;
    };
    res.initialDoseCm2 = integrateDose();

    // Bound the Crank-Nicolson RHS weights (alpha <= 1/2); otherwise a
    // large thermal budget can introduce nonphysical negative concentrations.
    const double steps = std::ceil(D_um2s * totalSec / (dxUm * dxUm));
    if (!std::isfinite(steps) || steps * M > 5000000.0) {
        res.error = "Difusion fuera del presupuesto de resolucion TCAD";
        return res;
    }
    const int kSteps = std::max(120, static_cast<int>(steps));
    const double dtS = totalSec / static_cast<double>(kSteps);
    const double alpha = 0.5 * D_um2s * dtS / (dxUm * dxUm);

    // Tridiagonal matrix for Crank-Nicolson with exact Neumann reflection at i=0 and i=M-1
    std::vector<double> sub(M, -alpha), diag(M, 1.0 + 2.0 * alpha), sup(M, -alpha), rhs(M, 0.0);
    sub[0] = 0.0; sup[0] = -2.0 * alpha;
    sub[M - 1] = -2.0 * alpha; sup[M - 1] = 0.0;

    std::vector<double> cPrime(M, 0.0), dPrime(M, 0.0);
    for (int step = 0; step < kSteps; ++step) {
        rhs[0] = (1.0 - 2.0 * alpha) * C[0] + 2.0 * alpha * C[1];
        for (int i = 1; i < M - 1; ++i) {
            rhs[i] = alpha * C[i - 1] + (1.0 - 2.0 * alpha) * C[i] + alpha * C[i + 1];
        }
        rhs[M - 1] = 2.0 * alpha * C[M - 2] + (1.0 - 2.0 * alpha) * C[M - 1];

        // Thomas algorithm
        cPrime[0] = sup[0] / diag[0];
        dPrime[0] = rhs[0] / diag[0];
        for (int i = 1; i < M; ++i) {
            const double denom = diag[i] - sub[i] * cPrime[i - 1];
            cPrime[i] = sup[i] / denom;
            dPrime[i] = (rhs[i] - sub[i] * dPrime[i - 1]) / denom;
        }
        C[M - 1] = dPrime[M - 1];
        for (int i = M - 2; i >= 0; --i) {
            C[i] = dPrime[i] - cPrime[i] * C[i + 1];
        }
    }

    res.finalDoseCm2 = integrateDose();
    res.doseConservationErrorPct = std::fabs(res.finalDoseCm2 - res.initialDoseCm2) / std::max(1.0, res.initialDoseCm2) * 100.0;
    const auto peakNode = std::max_element(C.cbegin(), C.cend());
    res.surfaceConcentrationCm3 = C.front();
    res.peakConcentrationCm3 = *peakNode;
    res.peakSurfaceConcCm3 = res.peakConcentrationCm3; // legacy maximum, not C(0)
    res.peakDepthUm = static_cast<double>(peakNode - C.cbegin()) * dxUm;
    res.meshPitchUm = dxUm;

    // Junction depth x_j where C(x) crosses substrateDopingCm3
    double xj = 0.0;
    double sigmaSheet = 0.0;
    constexpr double qElem = 1.602176634e-19;
    for (int i = 0; i < M; ++i) {
        if (C[i] > p.substrateDopingCm3) {
            // Caughey-Thomas mobility approximation for boron in Si
            const double mu = 44.9 + 425.6 / (1.0 + std::pow(C[i] / 2.23e17, 0.719));
            // Integrate the excess conductivity on the same nodal grid as dose.
            const double weight = (i == 0 || i == M - 1) ? 0.5 : 1.0;
            sigmaSheet += weight * qElem * mu * (C[i] - p.substrateDopingCm3) * dxCm;
            if (i + 1 < M && C[i + 1] <= p.substrateDopingCm3) {
                const double frac = (std::log(C[i]) - std::log(p.substrateDopingCm3)) /
                                    std::max(1e-12, std::log(C[i]) - std::log(std::max(1.0, C[i + 1])));
                xj = (static_cast<double>(i) + std::clamp(frac, 0.0, 1.0)) * dxUm;
            }
        }
    }
    res.junctionDepthUm = xj;
    if (!std::isfinite(sigmaSheet) || (sigmaSheet > 0.0 && (xj == 0.0 || !std::isfinite(1.0 / sigmaSheet)))) {
        res.error = "La union o la conductancia de hoja no se resuelve en esta malla";
        return res;
    }
    // Absence of a conductive implanted layer is an open circuit, not 1 Gohm.
    res.sheetResistanceOhmSq = sigmaSheet > 0.0 ? 1.0 / sigmaSheet : std::numeric_limits<double>::infinity();

    // 3. Rayleigh Optical Lithography + 1D Fourier Pupil Aerial Image
    res.rayleighResolutionNm = p.k1Factor * p.wavelengthNm / p.numericalAperture;
    res.depthOfFocusNm = p.k2Factor * p.wavelengthNm / (p.numericalAperture * p.numericalAperture);

    // Periodic binary chrome-on-glass line/space mask Fourier harmonics passed through circular pupil f_c = NA / lambda
    const double pitch = p.maskPitchNm;
    const double lw = p.maskLineWidthNm;
    const double duty = lw / pitch;
    const double fCutoff = p.numericalAperture / p.wavelengthNm; // cycles/nm
    constexpr int kSamp = 256;
    // Squaring the coherent amplitude doubles the spatial bandwidth.
    if (!std::isfinite(fCutoff * pitch) || fCutoff * pitch >= kSamp / 4) {
        res.error = "Muestreo insuficiente para los ordenes de difraccion";
        return res;
    }
    std::vector<double> aerial(kSamp, 0.0);
    double iMin = 1e9, iMax = -1e9;
    for (int s = 0; s < kSamp; ++s) {
        const double x = (static_cast<double>(s) / static_cast<double>(kSamp) - 0.5) * pitch;
        // Coherent amplitude sum of diffraction orders |m / pitch| <= fCutoff
        double amp = 1.0 - duty; // 0th order clear transmission
        const int maxOrder = static_cast<int>(std::floor(fCutoff * pitch));
        for (int m = 1; m <= maxOrder; ++m) {
            const double cm = -2.0 * std::sin(std::numbers::pi * static_cast<double>(m) * duty) /
                              (std::numbers::pi * static_cast<double>(m));
            // Partial coherence attenuation (sigma=0.6) near pupil edge
            const double fNorm = (static_cast<double>(m) / pitch) / fCutoff;
            const double mtf = std::max(0.0, 1.0 - 0.35 * fNorm * fNorm);
            amp += cm * mtf * std::cos(2.0 * std::numbers::pi * static_cast<double>(m) * x / pitch);
        }
        const double I = amp * amp;
        aerial[s] = I;
        iMin = std::min(iMin, I);
        iMax = std::max(iMax, I);
    }
    res.aerialContrast = (iMax + iMin > 1e-12) ? ((iMax - iMin) / (iMax + iMin)) : 0.0;
    const double iThresh = 0.5 * (iMax + iMin);
    int darkCount = 0;
    for (double I : aerial) if (I < iThresh) ++darkCount;
    res.printedCdNm = pitch * static_cast<double>(darkCount) / static_cast<double>(kSamp);
    if (!allFinite({res.oxideThicknessNm, res.initialDoseCm2, res.finalDoseCm2, res.peakConcentrationCm3,
                    res.surfaceConcentrationCm3, res.peakDepthUm, res.meshPitchUm,
                    res.junctionDepthUm, res.rayleighResolutionNm, res.depthOfFocusNm, res.printedCdNm})) {
        res.error = "Resultado TCAD fuera de rango numerico";
        return res;
    }
    res.ok = true;
    return res;
}

std::string vlsiTcadToJson(const VlsiTcadResult& r) {
    using namespace curriculum::detail;
    std::ostringstream os;
    os << "{\"schema\":\"tec.vlsi-tcad/1.0\",\"ok\":" << boolean(r.ok)
       << ",\"error\":" << q(r.error)
       << ",\"oxideThicknessNm\":" << num(r.oxideThicknessNm)
       << ",\"dealGroveLinearUmHr\":" << num(r.dealGroveLinearUmHr)
       << ",\"dealGroveParabolicUm2Hr\":" << num(r.dealGroveParabolicUm2Hr)
       << ",\"initialDoseCm2\":" << num(r.initialDoseCm2)
       << ",\"finalDoseCm2\":" << num(r.finalDoseCm2)
       << ",\"doseConservationErrorPct\":" << num(r.doseConservationErrorPct)
       << ",\"junctionPresent\":" << boolean(r.ok && r.junctionDepthUm > 0.0)
       << ",\"junctionDepthUm\":" << (r.junctionDepthUm > 0.0 ? num(r.junctionDepthUm) : "null")
       << ",\"peakSurfaceConcCm3\":" << num(r.peakSurfaceConcCm3)
       << ",\"implantProfile\":";
    if (r.ok) {
        os << "{\"surfaceConcentrationCm3\":" << num(r.surfaceConcentrationCm3)
           << ",\"peakConcentrationCm3\":" << num(r.peakConcentrationCm3)
           << ",\"peakDepthUm\":" << num(r.peakDepthUm)
           << ",\"meshPitchUm\":" << num(r.meshPitchUm) << "}";
    } else {
        os << "null";
    }
    os
       << ",\"sheetResistanceOhmSq\":" << num(r.sheetResistanceOhmSq)
       << ",\"rayleighResolutionNm\":" << num(r.rayleighResolutionNm)
       << ",\"depthOfFocusNm\":" << num(r.depthOfFocusNm)
       << ",\"aerialContrast\":" << num(r.aerialContrast)
       << ",\"printedCdNm\":" << num(r.printedCdNm) << "}";
    return os.str();
}

GdsiiResult generateAndVerifyGdsii(const std::string& cellName,
                                   const std::vector<GdsiiRect>& customRects,
                                   int minWidthNm,
                                   int minSpacingNm) {
    GdsiiResult res;
    if (cellName.empty()) {
        res.error = gdsiiEmptyCellError;
        return res;
    }
    res.cellName = cellName;

    if (minWidthNm <= 0 || minSpacingNm < 0 || res.cellName.size() > 32 ||
        res.cellName.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_$?") != std::string::npos) {
        res.error = "Nombre de celda GDSII o reglas geometricas no validas";
        return res;
    }

    // Default standard-cell CMOS inverter layout (130 nm PDK rules, coordinates in nm)
    // Layer 1=NWELL, 2=ACTIVE, 3=POLY, 4=CONTACT, 5=METAL1
    std::vector<GdsiiRect> rects = customRects;
    if (rects.empty()) {
        rects = {
            {1, 0, 0, 1200, 1600, 2600},     // NWELL for PMOS
            {2, 0, 300, 1500, 1300, 2300},   // PMOS ACTIVE (W=800nm)
            {2, 0, 300, 300, 1300, 800},     // NMOS ACTIVE (W=500nm)
            {3, 0, 735, 100, 865, 2500},     // Shared POLY gate (L=130nm, crosses PMOS + NMOS)
            {4, 0, 420, 1820, 560, 1960},    // PMOS source contact
            {4, 0, 1040, 1820, 1180, 1960},  // PMOS drain contact
            {4, 0, 420, 480, 560, 620},      // NMOS source contact
            {4, 0, 1040, 480, 1180, 620},    // NMOS drain contact
            {5, 0, 1000, 420, 1220, 2020},   // METAL1 output strap joining PMOS+NMOS drains
            {5, 0, 360, 1760, 620, 2500},    // METAL1 VDD rail strap
            {5, 0, 360, 100, 620, 680}       // METAL1 GND rail strap
        };
    }
    for (const auto& rc : rects) {
        if (rc.x0Nm >= rc.x1Nm || rc.y0Nm >= rc.y1Nm || rc.layer < 0 || rc.layer > 65535 ||
            rc.datatype < 0 || rc.datatype > 65535) {
            res.error = "Rectangulo GDSII degenerado o atributo no representable";
            return res;
        }
    }
    res.inputRectCount = static_cast<int>(rects.size());

    // 1. Serialize to genuine Calma GDSII Stream Format v6.0 binary bytes
    std::vector<std::uint8_t> gds;
    appendGdsRecord(gds, 0x0002, {0x02, 0x58}); // HEADER version 600 (6.0)
    std::vector<std::uint8_t> bgnDates;
    for (int stamp = 0; stamp < 2; ++stamp)
        for (int value : {126, 12, 13, 0, 0, 0}) appendBe16(bgnDates, static_cast<std::uint16_t>(value));
    appendGdsRecord(gds, 0x0102, bgnDates); // BGNLIB
    appendGdsStrRecord(gds, 0x0206, "TEC_PDK_130"); // LIBNAME
    std::vector<std::uint8_t> unitsPay;
    appendGdsReal8(unitsPay, 1e-3); // 1 db unit = 0.001 um (1 nm)
    appendGdsReal8(unitsPay, 1e-9); // 1 db unit = 1e-9 m (1 nm)
    appendGdsRecord(gds, 0x0305, unitsPay); // UNITS
    appendGdsRecord(gds, 0x0502, bgnDates); // BGNSTR
    appendGdsStrRecord(gds, 0x0606, res.cellName); // STRNAME

    for (const auto& rc : rects) {
        appendGdsRecord(gds, 0x0800); // BOUNDARY
        std::vector<std::uint8_t> layPay;
        appendBe16(layPay, static_cast<std::uint16_t>(rc.layer));
        appendGdsRecord(gds, 0x0D02, layPay); // LAYER
        std::vector<std::uint8_t> dtPay;
        appendBe16(dtPay, static_cast<std::uint16_t>(rc.datatype));
        appendGdsRecord(gds, 0x0E02, dtPay); // DATATYPE
        // 5-point closed boundary polygon (x0,y0)->(x1,y0)->(x1,y1)->(x0,y1)->(x0,y0)
        std::vector<std::uint8_t> xyPay;
        const int pts[5][2] = {
            {rc.x0Nm, rc.y0Nm}, {rc.x1Nm, rc.y0Nm}, {rc.x1Nm, rc.y1Nm}, {rc.x0Nm, rc.y1Nm}, {rc.x0Nm, rc.y0Nm}
        };
        for (int p = 0; p < 5; ++p) {
            appendBe32(xyPay, pts[p][0]);
            appendBe32(xyPay, pts[p][1]);
        }
        appendGdsRecord(gds, 0x1003, xyPay); // XY
        appendGdsRecord(gds, 0x1100); // ENDEL
    }

    appendGdsRecord(gds, 0x0700); // ENDSTR
    appendGdsRecord(gds, 0x0400); // ENDLIB
    res.gdsBytes = gds;

    // 2. Independently parse binary GDSII stream back into geometric boundaries
    std::vector<GdsiiRect> parsed;
    std::size_t off = 0;
    bool inBoundary = false;
    GdsiiRect cur{};
    bool sawHeader = false, sawEndLib = false;
    while (off + 4 <= gds.size()) {
        const std::uint16_t len = readBe16(gds, off);
        const std::uint16_t type = readBe16(gds, off + 2);
        if (len < 4 || off + len > gds.size()) {
            res.error = "Registro GDSII corrupto";
            return res;
        }
        if (type == 0x0002) sawHeader = len == 6 && readBe16(gds, off + 4) == 600;
        else if (type == 0x0400) sawEndLib = true;
        else if (type == 0x0800) { inBoundary = true; cur = {}; }
        else if (inBoundary && type == 0x0D02 && len >= 6) cur.layer = readBe16(gds, off + 4);
        else if (inBoundary && type == 0x0E02 && len >= 6) cur.datatype = readBe16(gds, off + 4);
        else if (inBoundary && type == 0x1003 && len >= 4 + 40) {
            if (len != 44 || readBe32(gds, off + 4) != readBe32(gds, off + 36) ||
                readBe32(gds, off + 8) != readBe32(gds, off + 40)) {
                res.error = "Contorno GDSII no cerrado";
                return res;
            }
            int xmin = std::numeric_limits<int>::max(), ymin = xmin;
            int xmax = std::numeric_limits<int>::min(), ymax = xmax;
            const std::size_t nPts = (len - 4u) / 8u;
            for (std::size_t p = 0; p < nPts; ++p) {
                const int px = readBe32(gds, off + 4 + p * 8);
                const int py = readBe32(gds, off + 4 + p * 8 + 4);
                xmin = std::min(xmin, px); xmax = std::max(xmax, px);
                ymin = std::min(ymin, py); ymax = std::max(ymax, py);
            }
            cur.x0Nm = xmin; cur.y0Nm = ymin; cur.x1Nm = xmax; cur.y1Nm = ymax;
        } else if (type == 0x1100 && inBoundary) {
            parsed.push_back(cur);
            inBoundary = false;
        }
        off += len;
    }

    if (!sawHeader || !sawEndLib || off != gds.size() || inBoundary ||
        !std::equal(parsed.begin(), parsed.end(), rects.begin(), rects.end(), [](const GdsiiRect& a, const GdsiiRect& b) {
            return a.layer == b.layer && a.datatype == b.datatype &&
                   a.x0Nm == b.x0Nm && a.y0Nm == b.y0Nm && a.x1Nm == b.x1Nm && a.y1Nm == b.y1Nm;
        })) {
        res.error = "Validacion de round-trip binario GDSII fallida";
        return res;
    }
    res.parsedBoundaryCount = static_cast<int>(parsed.size());

    // 3. Geometric DRC check (min width & same-layer min spacing)
    for (std::size_t i = 0; i < parsed.size(); ++i) {
        const auto& a = parsed[i];
        const auto w = std::int64_t{a.x1Nm} - a.x0Nm;
        const auto h = std::int64_t{a.y1Nm} - a.y0Nm;
        if (w < minWidthNm || h < minWidthNm) {
            res.drcViolations.push_back("DRC_MIN_WIDTH: layer " + std::to_string(a.layer) +
                                        " (" + std::to_string(w) + "x" + std::to_string(h) + " nm < " + std::to_string(minWidthNm) + " nm)");
        }
        for (std::size_t j = i + 1; j < parsed.size(); ++j) {
            const auto& b = parsed[j];
            if (a.layer != b.layer) continue;
            const auto dx = std::max<std::int64_t>({0, std::int64_t{a.x0Nm} - b.x1Nm, std::int64_t{b.x0Nm} - a.x1Nm});
            const auto dy = std::max<std::int64_t>({0, std::int64_t{a.y0Nm} - b.y1Nm, std::int64_t{b.y0Nm} - a.y1Nm});
            const double gap = std::hypot(static_cast<double>(dx), static_cast<double>(dy));
            if (gap > 0 && gap < minSpacingNm) {
                res.drcViolations.push_back("DRC_MIN_SPACING: layer " + std::to_string(a.layer) +
                                            " gap=" + std::to_string(gap) + " nm < " + std::to_string(minSpacingNm) + " nm");
            }
        }
    }
    res.drcClean = res.drcViolations.empty();

    // 4. LVS Device Extraction: POLY (3) intersecting ACTIVE (2) -> PMOS if inside NWELL (1), else NMOS
    auto intersects = [](const GdsiiRect& a, const GdsiiRect& b) {
        return a.x0Nm < b.x1Nm && a.x1Nm > b.x0Nm && a.y0Nm < b.y1Nm && a.y1Nm > b.y0Nm;
    };
    // Small reference inverter only: one active rectangle per transistor and
    // one gate crossing it all the way. Extract nets, not just device counts.
    const auto contains = [](const GdsiiRect& a, const GdsiiRect& b) {
        return a.x0Nm <= b.x0Nm && a.x1Nm >= b.x1Nm && a.y0Nm <= b.y0Nm && a.y1Nm >= b.y1Nm;
    };
    const std::size_t n = parsed.size();
    std::vector<std::size_t> net(n + 4); // plus the four diffusion terminals
    std::iota(net.begin(), net.end(), std::size_t{0});
    const auto representative = [&](std::size_t i) {
        while (net[i] != i) { net[i] = net[net[i]]; i = net[i]; }
        return i;
    };
    const auto connect = [&](std::size_t i, std::size_t j) { net[representative(i)] = representative(j); };
    std::array<GdsiiRect, 4> diffusion{};
    std::array<std::size_t, 2> gate{n, n};
    bool topologyOk = true;
    int activeCount = 0;
    for (std::size_t i = 0; i < n; ++i) {
        const auto& poly = parsed[i];
        if (poly.layer == 2) ++activeCount;
        if (poly.layer != 3 && poly.layer != 5) continue;
        for (std::size_t j = 0; j < i; ++j) {
            const auto& other = parsed[j];
            if (poly.layer != other.layer) continue;
            const auto x0 = std::max(poly.x0Nm, other.x0Nm), x1 = std::min(poly.x1Nm, other.x1Nm);
            const auto y0 = std::max(poly.y0Nm, other.y0Nm), y1 = std::min(poly.y1Nm, other.y1Nm);
            if (x0 <= x1 && y0 <= y1 && (x0 < x1 || y0 < y1)) connect(i, j);
        }
        if (poly.layer != 3) continue;
        for (const auto& act : parsed) {
            if (act.layer != 2 || !intersects(poly, act)) continue;
            bool inNwell = false;
            for (const auto& nw : parsed) {
                if (nw.layer != 1 || !intersects(act, nw)) continue;
                if (!contains(nw, act)) topologyOk = false;
                inNwell = true;
            }
            if (inNwell) ++res.extractedPmosCount;
            else ++res.extractedNmosCount;
            const std::size_t device = inNwell ? 1 : 0;
            gate[device] = i;
            auto& left = diffusion[2 * device];
            auto& right = diffusion[2 * device + 1];
            left = right = act;
            if (poly.y0Nm <= act.y0Nm && poly.y1Nm >= act.y1Nm &&
                poly.x0Nm > act.x0Nm && poly.x1Nm < act.x1Nm) {
                left.x1Nm = poly.x0Nm;
                right.x0Nm = poly.x1Nm;
            } else if (poly.x0Nm <= act.x0Nm && poly.x1Nm >= act.x1Nm &&
                       poly.y0Nm > act.y0Nm && poly.y1Nm < act.y1Nm) {
                left.y1Nm = poly.y0Nm;
                right.y0Nm = poly.y1Nm;
            } else topologyOk = false;
        }
    }
    if (topologyOk && activeCount == 2 && res.extractedNmosCount == 1 && res.extractedPmosCount == 1) {
        std::array<bool, 4> contacted{};
        for (std::size_t i = 0; i < n; ++i) {
            const auto& cut = parsed[i];
            if (cut.layer != 4) continue;
            bool metal = false;
            int landings = 0;
            for (std::size_t j = 0; j < n; ++j) {
                if (parsed[j].layer != 5 && parsed[j].layer != 3) continue;
                if (!intersects(parsed[j], cut)) continue;
                if (!contains(parsed[j], cut)) topologyOk = false;
                connect(i, j);
                if (parsed[j].layer == 5) metal = true;
                else ++landings;
            }
            for (std::size_t t = 0; t < diffusion.size(); ++t) {
                if (!contains(diffusion[t], cut)) continue;
                connect(i, n + t);
                contacted[t] = true;
                ++landings;
            }
            if (!metal || landings != 1) topologyOk = false;
        }
        const auto input = representative(gate[0]);
        topologyOk &= input == representative(gate[1]);
        int commonNets = 0;
        for (std::size_t t = 0; t < diffusion.size(); ++t) {
            const auto node = representative(n + t);
            if (!contacted[t] || node == input || node == representative(n + (t ^ 1u))) topologyOk = false;
            if (t < 2) for (std::size_t u = 2; u < 4; ++u) commonNets += node == representative(n + u);
        }
        // Source/drain direction is interchangeable; the devices must share
        // exactly one diffusion net (OUT), with distinct rails and common IN.
        res.lvsMatched = topologyOk && commonNets == 1;
    }
    res.parsedRects = std::move(parsed);
    res.ok = true;
    return res;
}

std::string gdsiiResultToJson(const GdsiiResult& r) {
    using namespace curriculum::detail;
    std::ostringstream os;
    os << "{\"schema\":\"tec.vlsi-gdsii/1.0\",\"ok\":" << boolean(r.ok)
       << ",\"error\":" << q(r.error)
       << ",\"cellName\":" << q(r.cellName)
       << ",\"gdsBytes\":" << r.gdsBytes.size()
       << ",\"inputRectCount\":" << r.inputRectCount
       << ",\"parsedBoundaryCount\":" << r.parsedBoundaryCount
       << ",\"extractedNmosCount\":" << r.extractedNmosCount
       << ",\"extractedPmosCount\":" << r.extractedPmosCount
       << ",\"drcClean\":" << boolean(r.drcClean)
       << ",\"lvsReference\":\"CMOS_INV_RECT_1P1N_M1\""
       << ",\"lvsMatched\":" << boolean(r.lvsMatched)
       << ",\"drcViolations\":[";
    for (std::size_t i = 0; i < r.drcViolations.size(); ++i) {
        if (i > 0) os << ",";
        os << q(r.drcViolations[i]);
    }
    os << "]}";
    return os.str();
}

// ============================================================================
// 10. Analog RF & Signal ICs: PLL CD4046, DDS AD9833, Analog Multiplier AD633
// ============================================================================

PllResult simulatePllCd4046(const PllParams& p) {
    PllResult res;
    if (!allFinite({p.fRefStartHz, p.fRefStepHz, p.fVcoFreeHz, p.r1Ohms, p.r2Ohms, p.cF,
                    p.kVcoHzPerV, p.kPhaseVPerRad, p.durationS}) || p.r2Ohms < 0.0 || p.fVcoFreeHz <= 0.0 ||
        p.fRefStartHz <= 0.0 || p.fRefStepHz <= 0.0 || p.kVcoHzPerV <= 0.0 ||
        p.kPhaseVPerRad <= 0.0 || p.dividerN <= 0 || p.r1Ohms <= 0.0 || p.cF <= 0.0 || p.durationS <= 0.0) {
        res.error = "Parametros de PLL CD4046 invalidos";
        return res;
    }

    const double tau1 = p.r1Ohms * p.cF;
    const double tau2 = p.r2Ohms * p.cF;
    const double kvRadPerVs = 2.0 * std::numbers::pi * p.kVcoHzPerV;
    const double N = static_cast<double>(p.dividerN);
    res.omegaNatRadS = std::sqrt((p.kPhaseVPerRad * kvRadPerVs) / (N * tau1));
    res.dampingZeta = 0.5 * res.omegaNatRadS * tau2;
    res.targetFreqHz = p.fRefStepHz * N;

    // RK4 phase-domain simulation of Type-II PFD + active PI loop filter + VCO
    // State: thetaE (rad), vInt (V)
    double thetaE = 0.0;
    double vInt = (p.fRefStartHz * N - p.fVcoFreeHz) / p.kVcoHzPerV;
    const double fStepDelta = p.fRefStepHz - p.fRefStartHz;
    // The fastest pole is bounded by max(1,2*zeta)*omega_n. A fixed
    // 4000-step window becomes unstable for stiff loops or long records.
    const double poleBound = res.omegaNatRadS * std::max(1.0, 2.0 * res.dampingZeta);
    const double requiredSteps = std::ceil(p.durationS * poleBound * 10.0);
    if (!allFinite({tau1, tau2, kvRadPerVs, res.omegaNatRadS, res.dampingZeta,
                    res.targetFreqHz, vInt, requiredSteps}) || tau1 <= 0.0 || res.omegaNatRadS <= 0.0 ||
        requiredSteps > 2000000.0 || p.durationS / 4000.0 == 0.0) {
        res.error = "Ventana o polos del PLL fuera del presupuesto de integracion";
        return res;
    }
    const int kSteps = std::max(4000, static_cast<int>(requiredSteps));
    const double dt = p.durationS / static_cast<double>(kSteps);

    auto deriv = [&](double th, double vi) -> std::pair<double, double> {
        const double pdOut = p.kPhaseVPerRad * std::clamp(th, -2.0 * std::numbers::pi, 2.0 * std::numbers::pi);
        const double vCtrl = vi + (p.r2Ohms / p.r1Ohms) * pdOut;
        const double fVco = std::max(1.0, p.fVcoFreeHz + p.kVcoHzPerV * vCtrl);
        const double dTh = 2.0 * std::numbers::pi * (p.fRefStepHz - fVco / N);
        const double dVi = pdOut / tau1;
        return {dTh, dVi};
    };

    // Measure overshoot in the direction of the step (not the initial offset on a falling step).
    const double stepDirection = (fStepDelta < 0.0) ? -1.0 : 1.0;
    double peakBeyondTarget = 0.0;
    double lastUnsettledS = 0.0;
    const double tolHz = std::max(1.0, 0.02 * std::fabs(fStepDelta * N));
    double finalF = p.fRefStartHz * N;

    for (int s = 0; s < kSteps; ++s) {
        const auto [k1t, k1v] = deriv(thetaE, vInt);
        const auto [k2t, k2v] = deriv(thetaE + 0.5 * dt * k1t, vInt + 0.5 * dt * k1v);
        const auto [k3t, k3v] = deriv(thetaE + 0.5 * dt * k2t, vInt + 0.5 * dt * k2v);
        const auto [k4t, k4v] = deriv(thetaE + dt * k3t, vInt + dt * k3v);
        thetaE += (dt / 6.0) * (k1t + 2.0 * k2t + 2.0 * k3t + k4t);
        vInt += (dt / 6.0) * (k1v + 2.0 * k2v + 2.0 * k3v + k4v);

        const double pdOut = p.kPhaseVPerRad * std::clamp(thetaE, -2.0 * std::numbers::pi, 2.0 * std::numbers::pi);
        const double vCtrl = vInt + (p.r2Ohms / p.r1Ohms) * pdOut;
        finalF = std::max(1.0, p.fVcoFreeHz + p.kVcoHzPerV * vCtrl);
        if (!allFinite({thetaE, vInt, finalF})) {
            res.error = "Integracion del PLL fuera de rango numerico";
            return res;
        }
        peakBeyondTarget = std::max(peakBeyondTarget, stepDirection * (finalF - res.targetFreqHz));
        if (std::fabs(finalF - res.targetFreqHz) > tolHz || std::fabs(thetaE) >= std::numbers::pi / 90.0) {
            lastUnsettledS = static_cast<double>(s + 1) * dt;
        }
    }

    res.finalFreqHz = finalF;
    res.steadyFreqErrorHz = std::fabs(finalF - res.targetFreqHz);
    res.steadyPhaseErrorDeg = std::fabs(thetaE) * 180.0 / std::numbers::pi;
    res.overshootPct = (std::fabs(fStepDelta * N) > 1e-6)
        ? (peakBeyondTarget / std::fabs(fStepDelta * N) * 100.0) : 0.0;
    // A single in-band crossing (e.g. an undamped loop at a quarter
    // period) is not lock. Require one natural period of sustained settling.
    const double firstSettledS = lastUnsettledS > 0.0 ? lastUnsettledS + dt : 0.0;
    const double holdS = 2.0 * std::numbers::pi / res.omegaNatRadS;
    res.locked = res.steadyFreqErrorHz <= tolHz && res.steadyPhaseErrorDeg < 2.0 &&
                 (fStepDelta == 0.0 || p.durationS - firstSettledS >= holdS);
    res.lockTimeMs = res.locked ? firstSettledS * 1000.0 : 0.0;
    if (!allFinite({res.steadyPhaseErrorDeg, res.steadyFreqErrorHz, res.overshootPct, res.lockTimeMs})) {
        res.error = "Resultado PLL fuera de rango numerico";
        return res;
    }
    res.ok = true;
    return res;
}

std::string pllResultToJson(const PllResult& r) {
    using namespace curriculum::detail;
    std::ostringstream os;
    os << "{\"schema\":\"tec.pll-cd4046/1.0\",\"ok\":" << boolean(r.ok)
       << ",\"error\":" << q(r.error)
       << ",\"omegaNatRadS\":" << num(r.omegaNatRadS)
       << ",\"dampingZeta\":" << num(r.dampingZeta)
       << ",\"targetFreqHz\":" << num(r.targetFreqHz)
       << ",\"finalFreqHz\":" << num(r.finalFreqHz)
       << ",\"steadyFreqErrorHz\":" << num(r.steadyFreqErrorHz)
       << ",\"steadyPhaseErrorDeg\":" << num(r.steadyPhaseErrorDeg)
       << ",\"overshootPct\":" << num(r.overshootPct)
       << ",\"lockTimeMs\":" << (r.locked ? num(r.lockTimeMs) : "null")
       << ",\"locked\":" << boolean(r.locked) << "}";
    return os.str();
}

DdsResult simulateDdsAd9833(const DdsParams& p) {
    DdsResult res;
    if (!allFinite({p.mclkHz, p.targetFreqHz}) || p.mclkHz <= 0.0 || p.targetFreqHz <= 0.0 || p.targetFreqHz >= 0.45 * p.mclkHz ||
        p.phaseAccBits < 8 || p.phaseAccBits > 32 || p.dacBits < 4 || p.dacBits > 16) {
        res.error = "Parametros DDS AD9833 fuera de rango Nyquist o bits invalidos";
        return res;
    }

    const double twoPowN = std::ldexp(1.0, p.phaseAccBits);
    const std::uint64_t mask = (p.phaseAccBits == 32) ? 0xFFFFFFFFull : ((1ull << p.phaseAccBits) - 1ull);
    const std::uint32_t ftw = static_cast<std::uint32_t>(std::llround((p.targetFreqHz / p.mclkHz) * twoPowN));
    if (ftw == 0) {
        res.error = "Frecuencia menor que medio paso del acumulador DDS";
        return res;
    }
    res.tuningWord = ftw;
    res.freqResolutionHz = p.mclkHz / twoPowN;
    res.actualFreqHz = static_cast<double>(ftw) * res.freqResolutionHz;
    res.freqErrorHz = std::fabs(res.actualFreqHz - p.targetFreqHz);

    // Bit-accurate DDS accumulator (phase truncated to 12-bit LUT, quantized to dacBits DAC)
    std::size_t nFft = 2048;
    while (nFft < static_cast<std::size_t>(std::clamp(p.fftSamples, 256, 8192))) nFft <<= 1;
    // Keep the Blackman-Harris main lobe clear of DC and Nyquist. A valid tuning
    // word can still yield too few cycles for a bounded spectral measurement.
    const double binsPerSample = static_cast<double>(ftw) / twoPowN;
    const double edgeDistance = std::min(binsPerSample, 0.5 - binsPerSample);
    while (nFft < 262144 && nFft * edgeDistance < 10.0) nFft <<= 1;
    if (nFft * edgeDistance < 10.0) {
        res.ok = true;
        return res;
    }
    res.spectrumSamples = static_cast<int>(nFft);
    res.spectrumResolved = true;
    const int lutBits = std::min(12, p.phaseAccBits);
    const int phaseShift = p.phaseAccBits - lutBits;
    const double lutScale = 2.0 * std::numbers::pi / static_cast<double>(1u << lutBits);
    const double dacHalf = static_cast<double>((1u << (p.dacBits - 1)) - 1u);

    std::vector<std::complex<double>> buf(nFft, {0.0, 0.0});
    std::uint64_t phase = 0;
    for (std::size_t n = 0; n < nFft; ++n) {
        const std::uint32_t lutIdx = static_cast<std::uint32_t>(phase >> phaseShift);
        const double ideal = std::sin(static_cast<double>(lutIdx) * lutScale);
        const double quant = std::round(ideal * dacHalf) / dacHalf;
        // 4-term Blackman-Harris window (-92 dB sidelobes) isolates true 10-bit DAC SFDR/SNR
        const double x = 2.0 * std::numbers::pi * static_cast<double>(n) / static_cast<double>(nFft - 1);
        const double win = 0.35875 - 0.48829 * std::cos(x) + 0.14128 * std::cos(2.0 * x) - 0.01168 * std::cos(3.0 * x);
        buf[n] = {quant * win, 0.0};
        phase = (phase + ftw) & mask;
    }
    fftInPlace(buf);

    // Measure fundamental, largest spur (SFDR), and noise floor (SNR)
    std::size_t fundBin = 1;
    double fundMag = 0.0;
    for (std::size_t k = 2; k < nFft / 2; ++k) {
        const double m = std::abs(buf[k]);
        if (m > fundMag) { fundMag = m; fundBin = k; }
    }
    double maxSpur = 1e-12;
    double noisePow = 0.0;
    double harmonicPow = 0.0;
    double fundPow = 0.0;
    // Integrate harmonics 2..10 separately, folding aliases at Nyquist.
    std::vector<bool> harmonic(nFft / 2, false);
    for (int h = 2; h <= 10; ++h) {
        const double folded = std::fabs(std::remainder(h * binsPerSample, 1.0)) * nFft;
        if (folded < 5.0 || std::fabs(folded - static_cast<double>(fundBin)) <= 10.0) continue;
        const std::size_t center = static_cast<std::size_t>(std::llround(folded));
        for (std::size_t k = center - 5; k <= center + 5 && k < harmonic.size(); ++k) harmonic[k] = true;
    }
    for (std::size_t k = 5; k < nFft / 2; ++k) {
        const double m = std::abs(buf[k]);
        const std::size_t dist = (k > fundBin) ? (k - fundBin) : (fundBin - k);
        if (dist <= 5) {
            fundPow += m * m;
        } else {
            maxSpur = std::max(maxSpur, m);
            if (harmonic[k]) harmonicPow += m * m;
            else noisePow += m * m;
        }
    }
    res.sfdrDbc = 20.0 * std::log10(std::max(1e-12, fundMag) / maxSpur);
    res.snrDb = 10.0 * std::log10(std::max(1e-18, fundPow) / std::max(1e-18, noisePow));
    res.thdPct = std::sqrt(std::max(0.0, harmonicPow) / std::max(1e-18, fundPow)) * 100.0;
    res.ok = true;
    return res;
}

std::string ddsResultToJson(const DdsResult& r) {
    using namespace curriculum::detail;
    std::ostringstream os;
    os << "{\"schema\":\"tec.dds-ad9833/1.0\",\"ok\":" << boolean(r.ok)
       << ",\"error\":" << q(r.error)
       << ",\"tuningWord\":" << r.tuningWord
       << ",\"actualFreqHz\":" << num(r.actualFreqHz)
       << ",\"freqResolutionHz\":" << num(r.freqResolutionHz)
       << ",\"freqErrorHz\":" << num(r.freqErrorHz)
       << ",\"spectrumResolved\":" << boolean(r.spectrumResolved)
       << ",\"spectrumSamples\":" << r.spectrumSamples
       << ",\"sfdrDbc\":" << (r.spectrumResolved ? num(r.sfdrDbc) : "null")
       << ",\"snrDb\":" << (r.spectrumResolved ? num(r.snrDb) : "null")
       << ",\"thdPct\":" << (r.spectrumResolved ? num(r.thdPct) : "null") << "}";
    return os.str();
}

Ad633Result simulateAd633Multiplier(const Ad633Params& p) {
    Ad633Result res;
    res.mode = p.mode;
    if (!allFinite({p.supplyRailV, p.x1V, p.x2V, p.y1V, p.y2V, p.zV, p.carrierHz, p.modHz, p.modIndex})
        || p.supplyRailV <= 1.5) {
        res.error = "Entradas o alimentacion del AD633 no validas";
        return res;
    }
    const double vSat = p.supplyRailV - 1.5;

    bool representable = true;
    auto evalAd633 = [&](double x1, double x2, double y1, double y2, double z, bool& clipped) -> double {
        const double raw = ((x1 - x2) * (y1 - y2)) / 10.0 + z;
        if (!std::isfinite(raw)) { representable = false; return 0.0; }
        if (std::fabs(raw) > vSat) clipped = true;
        return std::clamp(raw, -vSat, vSat);
    };

    if (p.mode == "dc_point") {
        const double w = evalAd633(p.x1V, p.x2V, p.y1V, p.y2V, p.zV, res.clipped);
        if (!representable) { res.error = "Producto del AD633 fuera de rango numerico"; return res; }
        res.outputDcV = w;
        res.outputVrms = std::fabs(w);
        res.outputVpp = 0.0;
        res.ok = true;
        return res;
    }

    const bool modulated = p.mode == "am_modulator" || p.mode == "dsb_sc";
    if (modulated || p.mode == "frequency_doubler") {
        if (p.carrierHz <= 0.0 || (modulated && (p.modHz <= 0.0 || p.modHz >= p.carrierHz || p.modIndex < 0.0))) {
            res.error = "Frecuencias o indice AD633 invalidos: se requiere 0 < fm < fc";
            return res;
        }
        const double fs = p.carrierHz * 20.0;
        // Observe ten cycles of the closest line (USB/carrier spacing or LSB/DC)
        // and an integral number of carrier cycles; reject unresolved sidebands.
        const double cycles = modulated ?
            std::ceil(10.0 * p.carrierHz / std::min(p.modHz, p.carrierHz - p.modHz)) : 128.0;
        if (!std::isfinite(fs) || cycles > 10000) {
            res.error = "Ventana insuficiente para resolver bandas AD633";
            return res;
        }
        const std::size_t N = 20u * static_cast<std::size_t>(std::max(128.0, cycles));
        std::vector<double> w(N, 0.0);
        double sum = 0.0, sum2 = 0.0;
        double vmin = std::numeric_limits<double>::infinity(), vmax = -vmin;
        for (std::size_t n = 0; n < N; ++n) {
            const double carrierPhase = 2.0 * std::numbers::pi * static_cast<double>(n) / 20.0;
            const double vc = p.y1V * std::cos(carrierPhase);
            double out = 0.0;
            if (modulated) {
                // Z=carrier for conventional AM; Z=0 for a balanced (DSB-SC) modulator.
                const double vm = 10.0 * p.modIndex * std::cos(carrierPhase * (p.modHz / p.carrierHz));
                out = evalAd633(vm, 0.0, vc, 0.0, p.mode == "dsb_sc" ? 0.0 : vc, res.clipped);
            } else {
                // Frequency doubler: X = Y = A*cos(wc*t) -> W = A^2/(20) * (1 + cos(2*wc*t))
                out = evalAd633(vc, 0.0, vc, 0.0, p.zV, res.clipped);
            }
            w[n] = out;
            sum += out;
            sum2 += out * out;
            vmin = std::min(vmin, out);
            vmax = std::max(vmax, out);
        }
        if (!representable || !allFinite({sum, sum2, vmax - vmin})) {
            res.error = "Salida del AD633 fuera de rango numerico";
            return res;
        }
        res.outputDcV = sum / static_cast<double>(N);
        res.outputVrms = std::sqrt(sum2 / static_cast<double>(N));
        res.outputVpp = vmax - vmin;

        // Hann-windowed coherent DFT amplitude estimator (eliminates non-integer period leakage)
        auto dftAmp = [&](double fTarget) -> double {
            double re = 0.0, im = 0.0, winSum = 0.0;
            for (std::size_t n = 0; n < N; ++n) {
                const double win = 0.5 * (1.0 - std::cos(2.0 * std::numbers::pi * static_cast<double>(n) / static_cast<double>(N - 1)));
                const double ang = 2.0 * std::numbers::pi * (fTarget / fs) * static_cast<double>(n);
                re += w[n] * win * std::cos(ang);
                im -= w[n] * win * std::sin(ang);
                winSum += win;
            }
            return 2.0 * std::hypot(re, im) / std::max(1e-12, winSum);
        };
        if (modulated) {
            res.primaryHarmonicHz = p.carrierHz;
            res.primaryHarmonicV = dftAmp(p.carrierHz);
            res.lowerSidebandHz = p.carrierHz - p.modHz;
            res.upperSidebandHz = p.carrierHz + p.modHz;
            res.lowerSidebandV = dftAmp(res.lowerSidebandHz);
            res.sidebandOrSecondHarmonicV = dftAmp(res.upperSidebandHz);
        } else {
            res.primaryHarmonicHz = 2.0 * p.carrierHz;
            res.primaryHarmonicV = dftAmp(2.0 * p.carrierHz);
            res.sidebandOrSecondHarmonicV = dftAmp(p.carrierHz);
        }
        res.ok = true;
        return res;
    }

    res.error = "Modo AD633 desconocido (use am_modulator, dsb_sc, frequency_doubler o dc_point)";
    return res;
}

std::string ad633ResultToJson(const Ad633Result& r) {
    using namespace curriculum::detail;
    std::ostringstream os;
    os << "{\"schema\":\"tec.ad633-multiplier/1.0\",\"ok\":" << boolean(r.ok)
       << ",\"error\":" << q(r.error)
       << ",\"mode\":" << q(r.mode)
       << ",\"outputDcV\":" << num(r.outputDcV)
       << ",\"outputVrms\":" << num(r.outputVrms)
       << ",\"outputVpp\":" << num(r.outputVpp)
       << ",\"primaryHarmonicHz\":" << num(r.primaryHarmonicHz)
       << ",\"primaryHarmonicV\":" << num(r.primaryHarmonicV)
       << ",\"sidebandOrSecondHarmonicV\":" << num(r.sidebandOrSecondHarmonicV)
       << ",\"lowerSidebandHz\":" << num(r.lowerSidebandHz)
       << ",\"lowerSidebandV\":" << num(r.lowerSidebandV)
       << ",\"upperSidebandHz\":" << num(r.upperSidebandHz)
       << ",\"clipped\":" << boolean(r.clipped) << "}";
    return os.str();
}

// ============================================================================
// 8C. 3D Berenger Split-Field PML Absorbing Boundary FDTD
// ============================================================================

Em3dPmlResult solveEm3dFdtdPml(const Em3dPmlParams& p) {
    Em3dPmlResult res;
    if (!allFinite({p.cellMm, p.r0Target, p.er}) || p.er < 1.0 || p.cellMm <= 0.0 || p.r0Target <= 0.0 || p.r0Target >= 1.0 ||
        p.nx < 14 || p.ny < 14 || p.nz < 14 || p.nx > 36 || p.ny > 36 || p.nz > 36 ||
        p.pmlCells < 3 || p.pmlCells > 15 || p.pmlCells * 2 + 4 >= std::min({p.nx, p.ny, p.nz}) ||
        p.timeSteps < 90 || p.timeSteps > 600) {
        res.error = "Parametros 3D FDTD PML fuera de rango valido";
        return res;
    }

    const int nx = p.nx, ny = p.ny, nz = p.nz, npml = p.pmlCells;
    const double ds = p.cellMm * 1e-3;
    const double eps = kEps0 * p.er;
    const double speed = kC0 / std::sqrt(p.er);
    const double dt = 0.90 * ds / (speed * std::sqrt(3.0));
    if (ds <= 0.0 || dt <= 0.0 || !allFinite({dt * 1e12, dt / ds / eps, dt / ds / kMu0})) {
        res.error = "Paso temporal PML fuera de rango";
        return res;
    }
    res.nx = nx; res.ny = ny; res.nz = nz; res.pmlCells = npml; res.er = p.er;
    res.dtPs = dt * 1e12;
    res.courantNumber = speed * (dt / ds) * std::sqrt(3.0);
    res.cflStable = res.courantNumber < 1.0;

    // Cubic grading. The matched electric and magnetic loss exponents are
    // identical: sigma_max*dt/eps = sigma*_max*dt/mu = -2*c*dt*log(R0)/d.
    const double decay = -2.0 * speed * (dt / ds) * std::log(p.r0Target) / npml;
    auto runDomain = [&](bool enablePml, double& peakEyOut, double& lateRmsOut, double& finalRatioOut) -> bool {
        // Coefficients depend on a single staggered coordinate, not time.
        auto axis = [&](int n, bool magnetic) {
            std::vector<std::pair<double, double>> table(static_cast<std::size_t>(n + 1));
            const double gain = dt / ds / (magnetic ? kMu0 : eps);
            for (int i = 0; i <= n; ++i) {
                const double position = i + (magnetic ? 0.5 : 0.0);
                const double depth = std::max(0.0, 1.0 - std::min(position, n - position) / npml);
                const double loss = enablePml ? decay * depth * depth * depth : 0.0;
                table[static_cast<std::size_t>(i)] = {
                    std::exp(-loss), loss > 0.0 ? gain * (-std::expm1(-loss) / loss) : gain};
            }
            return table;
        };
        const auto sxE = axis(nx, false), syE = axis(ny, false), szE = axis(nz, false);
        const auto sxH = axis(nx, true), syH = axis(ny, true), szH = axis(nz, true);
        const std::size_t sx = static_cast<std::size_t>(nx + 1);
        const std::size_t sy = static_cast<std::size_t>(ny + 1);
        const std::size_t sz = static_cast<std::size_t>(nz + 1);
        const std::size_t gSz = sx * sy * sz;
        auto id = [&](int i, int j, int k) -> std::size_t {
            return (static_cast<std::size_t>(i) * sy + static_cast<std::size_t>(j)) * sz + static_cast<std::size_t>(k);
        };

        std::vector<double> Exy(gSz, 0.0), Exz(gSz, 0.0), Eyx(gSz, 0.0), Eyz(gSz, 0.0), Ezx(gSz, 0.0), Ezy(gSz, 0.0);
        std::vector<double> Hxy(gSz, 0.0), Hxz(gSz, 0.0), Hyx(gSz, 0.0), Hyz(gSz, 0.0), Hzx(gSz, 0.0), Hzy(gSz, 0.0);

        const int cx = nx / 2, cy = ny / 2, cz = nz / 2;
        const int px = cx + 2, py = cy, pz = cz;
        const double tau = 4.5 * dt;
        const double t0 = 18.0 * dt;
        const int lateStart = std::max(75, p.timeSteps * 2 / 3);
        double peakEy = 0.0, peakEnergy = 0.0, lastEnergy = 0.0, lateSq = 0.0;
        int lateN = 0;

        for (int n = 0; n < p.timeSteps; ++n) {
            // 1. Update split H fields
            for (int i = 0; i <= nx; ++i) {
                const auto [bhx, chx] = sxH[static_cast<std::size_t>(i)];
                for (int j = 0; j < ny; ++j) {
                    const auto [bhy, chy] = syH[static_cast<std::size_t>(j)];
                    for (int k = 0; k < nz; ++k) {
                        const auto [bhz, chz] = szH[static_cast<std::size_t>(k)];
                        const std::size_t q = id(i, j, k);
                        const double Ez_jp1 = Ezx[id(i, j + 1, k)] + Ezy[id(i, j + 1, k)];
                        const double Ez_0 = Ezx[q] + Ezy[q];
                        const double Ey_kp1 = Eyx[id(i, j, k + 1)] + Eyz[id(i, j, k + 1)];
                        const double Ey_0 = Eyx[q] + Eyz[q];
                        Hxy[q] = bhy * Hxy[q] - chy * (Ez_jp1 - Ez_0);
                        Hxz[q] = bhz * Hxz[q] + chz * (Ey_kp1 - Ey_0);
                        (void)bhx; (void)chx;
                    }
                }
            }
            for (int i = 0; i < nx; ++i) {
                const auto [bhx, chx] = sxH[static_cast<std::size_t>(i)];
                for (int j = 0; j <= ny; ++j) {
                    for (int k = 0; k < nz; ++k) {
                        const auto [bhz, chz] = szH[static_cast<std::size_t>(k)];
                        const std::size_t q = id(i, j, k);
                        const double Ex_kp1 = Exy[id(i, j, k + 1)] + Exz[id(i, j, k + 1)];
                        const double Ex_0 = Exy[q] + Exz[q];
                        const double Ez_ip1 = Ezx[id(i + 1, j, k)] + Ezy[id(i + 1, j, k)];
                        const double Ez_0 = Ezx[q] + Ezy[q];
                        Hyz[q] = bhz * Hyz[q] - chz * (Ex_kp1 - Ex_0);
                        Hyx[q] = bhx * Hyx[q] + chx * (Ez_ip1 - Ez_0);
                    }
                }
            }
            for (int i = 0; i < nx; ++i) {
                const auto [bhx, chx] = sxH[static_cast<std::size_t>(i)];
                for (int j = 0; j < ny; ++j) {
                    const auto [bhy, chy] = syH[static_cast<std::size_t>(j)];
                    for (int k = 0; k <= nz; ++k) {
                        const std::size_t q = id(i, j, k);
                        const double Ey_ip1 = Eyx[id(i + 1, j, k)] + Eyz[id(i + 1, j, k)];
                        const double Ey_0 = Eyx[q] + Eyz[q];
                        const double Ex_jp1 = Exy[id(i, j + 1, k)] + Exz[id(i, j + 1, k)];
                        const double Ex_0 = Exy[q] + Exz[q];
                        Hzx[q] = bhx * Hzx[q] - chx * (Ey_ip1 - Ey_0);
                        Hzy[q] = bhy * Hzy[q] + chy * (Ex_jp1 - Ex_0);
                    }
                }
            }

            // 2. Update split E fields (outermost face remains PEC backing behind PML)
            for (int i = 0; i < nx; ++i) {
                for (int j = 1; j < ny; ++j) {
                    const auto [bey, cey] = syE[static_cast<std::size_t>(j)];
                    for (int k = 1; k < nz; ++k) {
                        const auto [bez, cez] = szE[static_cast<std::size_t>(k)];
                        const std::size_t q = id(i, j, k);
                        const double Hz_0 = Hzx[q] + Hzy[q];
                        const double Hz_jm1 = Hzx[id(i, j - 1, k)] + Hzy[id(i, j - 1, k)];
                        const double Hy_0 = Hyx[q] + Hyz[q];
                        const double Hy_km1 = Hyx[id(i, j, k - 1)] + Hyz[id(i, j, k - 1)];
                        Exy[q] = bey * Exy[q] + cey * (Hz_0 - Hz_jm1);
                        Exz[q] = bez * Exz[q] - cez * (Hy_0 - Hy_km1);
                    }
                }
            }
            for (int i = 1; i < nx; ++i) {
                const auto [bex, cex] = sxE[static_cast<std::size_t>(i)];
                for (int j = 0; j < ny; ++j) {
                    for (int k = 1; k < nz; ++k) {
                        const auto [bez, cez] = szE[static_cast<std::size_t>(k)];
                        const std::size_t q = id(i, j, k);
                        const double Hx_0 = Hxy[q] + Hxz[q];
                        const double Hx_km1 = Hxy[id(i, j, k - 1)] + Hxz[id(i, j, k - 1)];
                        const double Hz_0 = Hzx[q] + Hzy[q];
                        const double Hz_im1 = Hzx[id(i - 1, j, k)] + Hzy[id(i - 1, j, k)];
                        Eyz[q] = bez * Eyz[q] + cez * (Hx_0 - Hx_km1);
                        Eyx[q] = bex * Eyx[q] - cex * (Hz_0 - Hz_im1);
                    }
                }
            }
            for (int i = 1; i < nx; ++i) {
                const auto [bex, cex] = sxE[static_cast<std::size_t>(i)];
                for (int j = 1; j < ny; ++j) {
                    const auto [bey, cey] = syE[static_cast<std::size_t>(j)];
                    for (int k = 0; k < nz; ++k) {
                        const std::size_t q = id(i, j, k);
                        const double Hy_0 = Hyx[q] + Hyz[q];
                        const double Hy_im1 = Hyx[id(i - 1, j, k)] + Hyz[id(i - 1, j, k)];
                        const double Hx_0 = Hxy[q] + Hxz[q];
                        const double Hx_jm1 = Hxy[id(i, j - 1, k)] + Hxz[id(i, j - 1, k)];
                        Ezx[q] = bex * Ezx[q] + cex * (Hy_0 - Hy_im1);
                        Ezy[q] = bey * Ezy[q] - cey * (Hx_0 - Hx_jm1);
                    }
                }
            }

            // 3. Zero-DC-mean differentiated Gaussian dipole excitation at center (zero static charge residue)
            const double t = static_cast<double>(n) * dt;
            const double u = (t - t0) / tau;
            if (std::fabs(u) < 5.5) {
                const double src = -u * std::exp(-0.5 * u * u);
                const std::size_t qs = id(cx, cy, cz);
                Eyx[qs] += 0.5 * src;
                Eyz[qs] += 0.5 * src;
            }

            const std::size_t qp = id(px, py, pz);
            const double eyP = Eyx[qp] + Eyz[qp];
            if (!std::isfinite(eyP) || std::fabs(eyP) > 1e12) return false;
            peakEy = std::max(peakEy, std::fabs(eyP));
            if (n >= lateStart) {
                lateSq += eyP * eyP;
                ++lateN;
            }
            if (n == 35 || n == p.timeSteps - 1) {
                double eSum = 0.0;
                for (int i = npml; i < nx - npml; ++i) {
                    for (int j = npml; j < ny - npml; ++j) {
                        for (int k = npml; k < nz - npml; ++k) {
                            const std::size_t q = id(i, j, k);
                            const double ex = Exy[q] + Exz[q];
                            const double ey = Eyx[q] + Eyz[q];
                            const double ez = Ezx[q] + Ezy[q];
                            eSum += ex * ex + ey * ey + ez * ez;
                        }
                    }
                }
                if (n == 35) peakEnergy = std::max(1e-30, eSum);
                else lastEnergy = eSum;
            }
        }
        peakEyOut = peakEy;
        lateRmsOut = std::sqrt(lateSq / static_cast<double>(std::max(1, lateN)));
        finalRatioOut = lastEnergy / std::max(1e-30, peakEnergy);
        return true;
    };

    double peakPml = 0.0, latePml = 0.0, ratioPml = 0.0;
    double peakPec = 0.0, latePec = 0.0, ratioPec = 0.0;
    if (!runDomain(true, peakPml, latePml, ratioPml) || !runDomain(false, peakPec, latePec, ratioPec)) {
        res.error = "Divergencia numerica en 3D FDTD PML";
        res.cflStable = false;
        return res;
    }

    res.peakIncidentEy = peakPml;
    res.latePmlRmsEy = latePml;
    res.latePecRmsEy = latePec;
    res.pmlReflectionDb = 20.0 * std::log10(std::max(1e-12, latePml / std::max(1e-15, peakPml)));
    res.pmlVsPecGainDb = 20.0 * std::log10(std::max(1e-12, latePml / std::max(1e-15, latePec)));
    res.finalEnergyRatio = ratioPml;
    res.ok = true;
    return res;
}

std::string em3dPmlToJson(const Em3dPmlResult& r) {
    using namespace curriculum::detail;
    std::ostringstream os;
    os << "{\"schema\":\"tec.em3d-pml/1.0\",\"ok\":" << boolean(r.ok)
       << ",\"error\":" << q(r.error)
       << ",\"grid\":[" << r.nx << "," << r.ny << "," << r.nz << "]"
       << ",\"pmlCells\":" << r.pmlCells
       << ",\"er\":" << num(r.er)
       << ",\"dtPs\":" << num(r.dtPs)
       << ",\"courantNumber\":" << num(r.courantNumber)
       << ",\"cflStable\":" << boolean(r.cflStable)
       << ",\"peakIncidentEy\":" << num(r.peakIncidentEy)
       << ",\"latePmlRmsEy\":" << num(r.latePmlRmsEy)
       << ",\"latePecRmsEy\":" << num(r.latePecRmsEy)
       << ",\"pmlReflectionDb\":" << num(r.pmlReflectionDb)
       << ",\"pmlVsPecGainDb\":" << num(r.pmlVsPecGainDb)
       << ",\"finalEnergyRatio\":" << num(r.finalEnergyRatio) << "}";
    return os.str();
}

// ============================================================================
// 8D. 3D Unstructured Tetrahedral FEM Electrostatic Solver (Linear P1 + PCG)
// ============================================================================

Em3dFemResult solveEm3dFemMesh(const Em3dFemMesh& mesh, const std::string& modeLabel) {
    Em3dFemResult res;
    res.mode = modeLabel;
    const int nNodes = static_cast<int>(mesh.nodes.size());
    const int nTets = static_cast<int>(mesh.tets.size());
    res.nodeCount = nNodes;
    res.tetCount = nTets;
    if (nNodes < 4 || nTets < 1 || mesh.dirichletV.size() < 2 || nNodes > 25000) {
        res.error = "Malla FEM 3D tetraedrica invalida (minimo 4 nodos, 1 tetraedro y 2 condiciones Dirichlet)";
        return res;
    }

    // Sparse symmetric stiffness assembly via per-row maps
    std::vector<std::map<int, double>> K(static_cast<std::size_t>(nNodes));
    double totalVol = 0.0;
    for (const auto& t : mesh.tets) {
        const std::array<int, 4> idx = {t.n0, t.n1, t.n2, t.n3};
        for (int v : idx) {
            if (v < 0 || v >= nNodes) {
                res.error = "Indice de nodo fuera de rango en tetraedro FEM";
                return res;
            }
        }
        if (!std::isfinite(t.er) || t.er < 1.0) {
            res.error = "Permitividad relativa invalida en tetraedro FEM";
            return res;
        }
        const auto& p0 = mesh.nodes[static_cast<std::size_t>(idx[0])];
        const auto& p1 = mesh.nodes[static_cast<std::size_t>(idx[1])];
        const auto& p2 = mesh.nodes[static_cast<std::size_t>(idx[2])];
        const auto& p3 = mesh.nodes[static_cast<std::size_t>(idx[3])];

        // Edge matrix E = [p1-p0, p2-p0, p3-p0] (columns), det = 6*signedVol
        const double e00 = p1.x - p0.x, e01 = p2.x - p0.x, e02 = p3.x - p0.x;
        const double e10 = p1.y - p0.y, e11 = p2.y - p0.y, e12 = p3.y - p0.y;
        const double e20 = p1.z - p0.z, e21 = p2.z - p0.z, e22 = p3.z - p0.z;
        const double det = e00 * (e11 * e22 - e12 * e21)
                         - e01 * (e10 * e22 - e12 * e20)
                         + e02 * (e10 * e21 - e11 * e20);
        const double vol = std::fabs(det) / 6.0;
        if (vol <= 1e-24) continue; // skip degenerate sliver
        totalVol += vol;

        // Inverse of E^T gives gradients of N1, N2, N3; grad(N0) = -(grad N1 + grad N2 + grad N3)
        const double invDet = 1.0 / det;
        std::array<std::array<double, 3>, 4> gradN{};
        // Rows of E^{-1} are grad(N1), grad(N2), grad(N3)
        gradN[1] = {
            (e11 * e22 - e12 * e21) * invDet,
            -(e01 * e22 - e02 * e21) * invDet,
            (e01 * e12 - e02 * e11) * invDet
        };
        gradN[2] = {
            -(e10 * e22 - e12 * e20) * invDet,
            (e00 * e22 - e02 * e20) * invDet,
            -(e00 * e12 - e02 * e10) * invDet
        };
        gradN[3] = {
            (e10 * e21 - e11 * e20) * invDet,
            -(e00 * e21 - e01 * e20) * invDet,
            (e00 * e11 - e01 * e10) * invDet
        };
        gradN[0] = {
            -(gradN[1][0] + gradN[2][0] + gradN[3][0]),
            -(gradN[1][1] + gradN[2][1] + gradN[3][1]),
            -(gradN[1][2] + gradN[2][2] + gradN[3][2])
        };

        const double scale = kEps0 * t.er * vol;
        for (int a = 0; a < 4; ++a) {
            for (int b = 0; b < 4; ++b) {
                const double dot = gradN[a][0] * gradN[b][0] + gradN[a][1] * gradN[b][1] + gradN[a][2] * gradN[b][2];
                K[static_cast<std::size_t>(idx[a])][idx[b]] += scale * dot;
            }
        }
    }
    if (totalVol <= 1e-24) {
        res.error = "Volumen total nulo en malla tetraedrica FEM";
        return res;
    }
    res.totalVolumeM3 = totalVol;

    // Map free (non-Dirichlet) degrees of freedom and build RHS from Dirichlet potentials
    std::vector<int> freeIdx(static_cast<std::size_t>(nNodes), -1);
    std::vector<int> freeNodes;
    double vMin = std::numeric_limits<double>::infinity();
    double vMax = -std::numeric_limits<double>::infinity();
    for (const auto& [ni, vv] : mesh.dirichletV) {
        if (ni < 0 || ni >= nNodes || !std::isfinite(vv)) {
            res.error = "Condicion Dirichlet invalida en malla FEM 3D";
            return res;
        }
        vMin = std::min(vMin, vv);
        vMax = std::max(vMax, vv);
    }
    for (int i = 0; i < nNodes; ++i) {
        if (!mesh.dirichletV.contains(i)) {
            freeIdx[static_cast<std::size_t>(i)] = static_cast<int>(freeNodes.size());
            freeNodes.push_back(i);
        }
    }

    std::vector<double> V(static_cast<std::size_t>(nNodes), 0.5 * (vMin + vMax));
    for (const auto& [ni, vv] : mesh.dirichletV) V[static_cast<std::size_t>(ni)] = vv;

    const int nFree = static_cast<int>(freeNodes.size());
    if (nFree > 0) {
        // Compress free stiffness matrix to CSR + Jacobi preconditioner
        std::vector<int> rowPtr(static_cast<std::size_t>(nFree + 1), 0);
        std::vector<int> colIdx;
        std::vector<double> vals;
        std::vector<double> diagInv(static_cast<std::size_t>(nFree), 1.0);
        std::vector<double> rhs(static_cast<std::size_t>(nFree), 0.0);

        for (int f = 0; f < nFree; ++f) {
            const int g = freeNodes[static_cast<std::size_t>(f)];
            rowPtr[static_cast<std::size_t>(f)] = static_cast<int>(colIdx.size());
            for (const auto& [colG, kval] : K[static_cast<std::size_t>(g)]) {
                auto dIt = mesh.dirichletV.find(colG);
                if (dIt != mesh.dirichletV.end()) {
                    rhs[static_cast<std::size_t>(f)] -= kval * dIt->second;
                } else {
                    const int colF = freeIdx[static_cast<std::size_t>(colG)];
                    colIdx.push_back(colF);
                    vals.push_back(kval);
                    if (colF == f && std::fabs(kval) > 1e-30) {
                        diagInv[static_cast<std::size_t>(f)] = 1.0 / kval;
                    }
                }
            }
        }
        rowPtr[static_cast<std::size_t>(nFree)] = static_cast<int>(colIdx.size());

        auto matVec = [&](const std::vector<double>& x, std::vector<double>& y) {
            for (int f = 0; f < nFree; ++f) {
                double s = 0.0;
                for (int p = rowPtr[static_cast<std::size_t>(f)]; p < rowPtr[static_cast<std::size_t>(f + 1)]; ++p) {
                    s += vals[static_cast<std::size_t>(p)] * x[static_cast<std::size_t>(colIdx[static_cast<std::size_t>(p)])];
                }
                y[static_cast<std::size_t>(f)] = s;
            }
        };

        std::vector<double> x(static_cast<std::size_t>(nFree), 0.5 * (vMin + vMax));
        std::vector<double> r(static_cast<std::size_t>(nFree), 0.0), z(static_cast<std::size_t>(nFree), 0.0);
        std::vector<double> pDir(static_cast<std::size_t>(nFree), 0.0), Ap(static_cast<std::size_t>(nFree), 0.0);

        matVec(x, Ap);
        double rz = 0.0, rhsNorm = 0.0;
        for (int f = 0; f < nFree; ++f) {
            r[static_cast<std::size_t>(f)] = rhs[static_cast<std::size_t>(f)] - Ap[static_cast<std::size_t>(f)];
            z[static_cast<std::size_t>(f)] = diagInv[static_cast<std::size_t>(f)] * r[static_cast<std::size_t>(f)];
            pDir[static_cast<std::size_t>(f)] = z[static_cast<std::size_t>(f)];
            rz += r[static_cast<std::size_t>(f)] * z[static_cast<std::size_t>(f)];
            rhsNorm += rhs[static_cast<std::size_t>(f)] * rhs[static_cast<std::size_t>(f)];
        }
        rhsNorm = std::max(1e-30, std::sqrt(rhsNorm));

        const int maxIter = std::min(4000, std::max(200, nFree * 4));
        double relRes = 1.0;
        int it = 0;
        for (; it < maxIter; ++it) {
            double rNorm = 0.0;
            for (double rv : r) rNorm += rv * rv;
            relRes = std::sqrt(rNorm) / rhsNorm;
            if (relRes < 1e-10) break;
            matVec(pDir, Ap);
            double pAp = 0.0;
            for (int f = 0; f < nFree; ++f) pAp += pDir[static_cast<std::size_t>(f)] * Ap[static_cast<std::size_t>(f)];
            if (pAp <= 1e-40) break;
            const double alpha = rz / pAp;
            double rzNew = 0.0;
            for (int f = 0; f < nFree; ++f) {
                x[static_cast<std::size_t>(f)] += alpha * pDir[static_cast<std::size_t>(f)];
                r[static_cast<std::size_t>(f)] -= alpha * Ap[static_cast<std::size_t>(f)];
                z[static_cast<std::size_t>(f)] = diagInv[static_cast<std::size_t>(f)] * r[static_cast<std::size_t>(f)];
                rzNew += r[static_cast<std::size_t>(f)] * z[static_cast<std::size_t>(f)];
            }
            const double beta = rzNew / std::max(1e-40, rz);
            for (int f = 0; f < nFree; ++f) {
                pDir[static_cast<std::size_t>(f)] = z[static_cast<std::size_t>(f)] + beta * pDir[static_cast<std::size_t>(f)];
            }
            rz = rzNew;
        }
        res.pcgIterations = it;
        res.residualNorm = relRes;
        for (int f = 0; f < nFree; ++f) {
            V[static_cast<std::size_t>(freeNodes[static_cast<std::size_t>(f)])] = x[static_cast<std::size_t>(f)];
        }
    }

    // Stored electrostatic energy W = 0.5 * V^T * K * V
    double energy = 0.0;
    for (int i = 0; i < nNodes; ++i) {
        double kv = 0.0;
        for (const auto& [j, kval] : K[static_cast<std::size_t>(i)]) {
            kv += kval * V[static_cast<std::size_t>(j)];
        }
        energy += 0.5 * V[static_cast<std::size_t>(i)] * kv;
    }
    res.storedEnergyJ = energy;
    const double dV = vMax - vMin;
    res.capacitanceNumericalF = (dV > 1e-12) ? (2.0 * energy / (dV * dV)) : 0.0;
    res.maxPotentialV = *std::max_element(V.begin(), V.end());
    res.minPotentialV = *std::min_element(V.begin(), V.end());
    res.nodePotentialsV = std::move(V);
    res.ok = std::isfinite(res.storedEnergyJ) && res.storedEnergyJ >= 0.0;
    return res;
}

Em3dFemResult solveEm3dFemPreset(const std::string& preset, int divN, double voltageV, double er) {
    Em3dFemResult res;
    if (!allFinite({voltageV, er}) || std::fabs(voltageV) < 1e-9 || er < 1.0) {
        res.error = "Parametros invalidos para FEM 3D tetraedrico";
        return res;
    }
    const int n = std::clamp(divN, 3, 14);
    Em3dFemMesh mesh;

    // Helper: split hexahedron (c000..c111) into 5 conformal tetrahedra
    auto addHex5Tets = [&](int v000, int v100, int v010, int v110,
                           int v001, int v101, int v011, int v111, bool parity, double tetEr) {
        if (!parity) {
            mesh.tets.push_back({v000, v100, v110, v101, tetEr});
            mesh.tets.push_back({v000, v110, v010, v011, tetEr});
            mesh.tets.push_back({v000, v001, v101, v011, tetEr});
            mesh.tets.push_back({v111, v110, v101, v011, tetEr});
            mesh.tets.push_back({v000, v110, v101, v011, tetEr});
        } else {
            mesh.tets.push_back({v100, v110, v010, v111, tetEr});
            mesh.tets.push_back({v000, v100, v010, v001, tetEr});
            mesh.tets.push_back({v001, v101, v100, v111, tetEr});
            mesh.tets.push_back({v001, v011, v010, v111, tetEr});
            mesh.tets.push_back({v100, v010, v001, v111, tetEr});
        }
    };

    if (preset == "parallel_plate_tet") {
        // 40 mm x 40 mm plates separated by 10 mm along Z, subdivided into 5*n^3 tetrahedra
        const double lx = 0.04, ly = 0.04, lz = 0.01;
        auto nid = [&](int i, int j, int k) { return (i * (n + 1) + j) * (n + 1) + k; };
        mesh.nodes.resize(static_cast<std::size_t>((n + 1) * (n + 1) * (n + 1)));
        for (int i = 0; i <= n; ++i) {
            for (int j = 0; j <= n; ++j) {
                for (int k = 0; k <= n; ++k) {
                    const int idx = nid(i, j, k);
                    mesh.nodes[static_cast<std::size_t>(idx)] = {
                        lx * static_cast<double>(i) / n,
                        ly * static_cast<double>(j) / n,
                        lz * static_cast<double>(k) / n
                    };
                    if (k == 0) mesh.dirichletV[idx] = 0.0;
                    else if (k == n) mesh.dirichletV[idx] = voltageV;
                }
            }
        }
        for (int i = 0; i < n; ++i) {
            for (int j = 0; j < n; ++j) {
                for (int k = 0; k < n; ++k) {
                    addHex5Tets(nid(i, j, k), nid(i + 1, j, k), nid(i, j + 1, k), nid(i + 1, j + 1, k),
                                nid(i, j, k + 1), nid(i + 1, j, k + 1), nid(i, j + 1, k + 1), nid(i + 1, j + 1, k + 1),
                                ((i + j + k) & 1) != 0, er);
                }
            }
        }
        res = solveEm3dFemMesh(mesh, preset);
        res.capacitanceAnalyticalF = kEps0 * er * (lx * ly) / lz;
        res.relErrorPct = std::fabs(res.capacitanceNumericalF - res.capacitanceAnalyticalF) /
                          std::max(1e-30, res.capacitanceAnalyticalF) * 100.0;
        return res;
    }

    if (preset == "coax_3d_tet") {
        // Cylindrical coaxial cable section: r_in = 2 mm, r_out = 6 mm, length L = 20 mm
        const double rIn = 0.002, rOut = 0.006, len = 0.02;
        const int nr = std::max(4, n);
        const int nTheta = std::max(16, n * 4);
        const int nz = std::max(2, n / 2);
        auto nid = [&](int ir, int it, int iz) {
            const int itMod = ((it % nTheta) + nTheta) % nTheta;
            return (ir * nTheta + itMod) * (nz + 1) + iz;
        };
        mesh.nodes.resize(static_cast<std::size_t>((nr + 1) * nTheta * (nz + 1)));
        for (int ir = 0; ir <= nr; ++ir) {
            // Geometric radial grading improves accuracy near inner conductor
            const double r = rIn * std::pow(rOut / rIn, static_cast<double>(ir) / nr);
            for (int it = 0; it < nTheta; ++it) {
                const double th = 2.0 * std::numbers::pi * static_cast<double>(it) / nTheta;
                for (int iz = 0; iz <= nz; ++iz) {
                    const int idx = nid(ir, it, iz);
                    mesh.nodes[static_cast<std::size_t>(idx)] = {r * std::cos(th), r * std::sin(th), len * static_cast<double>(iz) / nz};
                    if (ir == 0) mesh.dirichletV[idx] = voltageV;
                    else if (ir == nr) mesh.dirichletV[idx] = 0.0;
                }
            }
        }
        for (int ir = 0; ir < nr; ++ir) {
            for (int it = 0; it < nTheta; ++it) {
                for (int iz = 0; iz < nz; ++iz) {
                    addHex5Tets(nid(ir, it, iz), nid(ir + 1, it, iz), nid(ir, it + 1, iz), nid(ir + 1, it + 1, iz),
                                nid(ir, it, iz + 1), nid(ir + 1, it, iz + 1), nid(ir, it + 1, iz + 1), nid(ir + 1, it + 1, iz + 1),
                                ((ir + it + iz) & 1) != 0, er);
                }
            }
        }
        res = solveEm3dFemMesh(mesh, preset);
        res.capacitanceAnalyticalF = (2.0 * std::numbers::pi * kEps0 * er * len) / std::log(rOut / rIn);
        res.relErrorPct = std::fabs(res.capacitanceNumericalF - res.capacitanceAnalyticalF) /
                          std::max(1e-30, res.capacitanceAnalyticalF) * 100.0;
        return res;
    }

    auto makeBoxTris = [](double x0, double x1, double y0, double y1, double z0, double z1,
                          std::vector<Em3dTriangle>& out) {
        auto addQuad = [&](std::array<double, 3> p0, std::array<double, 3> p1,
                           std::array<double, 3> p2, std::array<double, 3> p3) {
            out.push_back({p0, p1, p2});
            out.push_back({p0, p2, p3});
        };
        addQuad({x0, y0, z0}, {x1, y0, z0}, {x1, y1, z0}, {x0, y1, z0});
        addQuad({x0, y0, z1}, {x0, y1, z1}, {x1, y1, z1}, {x1, y0, z1});
        addQuad({x0, y0, z0}, {x0, y0, z1}, {x1, y0, z1}, {x1, y0, z0});
        addQuad({x0, y1, z0}, {x1, y1, z0}, {x1, y1, z1}, {x0, y1, z1});
        addQuad({x0, y0, z0}, {x0, y1, z0}, {x0, y1, z1}, {x0, y0, z1});
        addQuad({x1, y0, z0}, {x1, y0, z1}, {x1, y1, z1}, {x1, y1, z0});
    };

    if (preset == "fem_stl_box") {
        // 40 mm x 40 mm x 10 mm solid box triangulated as 12 STL facets
        std::vector<Em3dTriangle> tris;
        makeBoxTris(0.0, 40.0, 0.0, 40.0, 0.0, 10.0, tris);
        res = solveEm3dFemFromTriangles(tris, n, voltageV, er, preset, 1e-3);
        res.capacitanceAnalyticalF = kEps0 * er * (0.04 * 0.04) / 0.01;
        res.relErrorPct = std::fabs(res.capacitanceNumericalF - res.capacitanceAnalyticalF) /
                          std::max(1e-30, res.capacitanceAnalyticalF) * 100.0;
        return res;
    }

    if (preset == "fem_stl_lshape") {
        // Closed non-convex L-bracket prism (40x40x10 mm minus 20x20x10 mm quadrant, 3/4 cross-section area)
        std::vector<Em3dTriangle> tris;
        // 2D L-polygon vertices in mm (CCW): (0,0)->(40,0)->(40,20)->(20,20)->(20,40)->(0,40)
        const std::array<std::array<double, 2>, 6> poly = {{
            {0.0, 0.0}, {40.0, 0.0}, {40.0, 20.0}, {20.0, 20.0}, {20.0, 40.0}, {0.0, 40.0}
        }};
        // Top & bottom caps decomposed into 4 triangles (fan from convex corner (0,0) splits cleanly into 2 quads)
        auto addCap = [&](double z, bool flip) {
            auto tri = [&](std::array<double, 2> a, std::array<double, 2> b, std::array<double, 2> c) {
                if (!flip) tris.push_back({{a[0], a[1], z}, {b[0], b[1], z}, {c[0], c[1], z}});
                else tris.push_back({{a[0], a[1], z}, {c[0], c[1], z}, {b[0], b[1], z}});
            };
            tri(poly[0], poly[1], poly[2]);
            tri(poly[0], poly[2], poly[3]);
            tri(poly[0], poly[3], poly[4]);
            tri(poly[0], poly[4], poly[5]);
        };
        addCap(0.0, true);
        addCap(10.0, false);
        for (std::size_t i = 0; i < poly.size(); ++i) {
            const auto& a = poly[i];
            const auto& b = poly[(i + 1) % poly.size()];
            tris.push_back({{a[0], a[1], 0.0}, {b[0], b[1], 0.0}, {b[0], b[1], 10.0}});
            tris.push_back({{a[0], a[1], 0.0}, {b[0], b[1], 10.0}, {a[0], a[1], 10.0}});
        }
        const int nEven = (n % 2 == 0) ? n : std::min(12, n + 1);
        res = solveEm3dFemFromTriangles(tris, nEven, voltageV, er, preset, 1e-3);
        // Exact analytical 1D uniform-field capacitance for uniform Z-extrusion of L-area = 0.75 * 40*40 mm^2
        res.capacitanceAnalyticalF = kEps0 * er * (0.75 * 0.04 * 0.04) / 0.01;
        res.relErrorPct = std::fabs(res.capacitanceNumericalF - res.capacitanceAnalyticalF) /
                          std::max(1e-30, res.capacitanceAnalyticalF) * 100.0;
        return res;
    }

    if (preset == "fem_step_heatsink") {
        // Non-convex extruded heatsink profile (base plate + 3 vertical fins) triangulated as manifold solid
        std::vector<Em3dTriangle> tris;
        // 2D XZ silhouette (extruded along Y in [0, 30] mm): base z in [0,4], 3 fins z in [4,16]
        const std::vector<std::array<double, 2>> profile = {
            {0.0, 0.0}, {36.0, 0.0}, {36.0, 16.0}, {30.0, 16.0}, {30.0, 4.0},
            {21.0, 4.0}, {21.0, 16.0}, {15.0, 16.0}, {15.0, 4.0},
            {6.0, 4.0}, {6.0, 16.0}, {0.0, 16.0}
        };
        auto addRectY = [&](double x0, double x1, double z0, double z1, double y, bool flip) {
            std::array<double, 3> p0{x0, y, z0}, p1{x1, y, z0}, p2{x1, y, z1}, p3{x0, y, z1};
            if (!flip) { tris.push_back({p0, p1, p2}); tris.push_back({p0, p2, p3}); }
            else { tris.push_back({p0, p2, p1}); tris.push_back({p0, p3, p2}); }
        };
        for (int side = 0; side < 2; ++side) {
            const double y = (side == 0) ? 0.0 : 30.0;
            const bool flip = (side == 0);
            addRectY(0.0, 36.0, 0.0, 4.0, y, flip);
            addRectY(0.0, 6.0, 4.0, 16.0, y, flip);
            addRectY(15.0, 21.0, 4.0, 16.0, y, flip);
            addRectY(30.0, 36.0, 4.0, 16.0, y, flip);
        }
        for (std::size_t i = 0; i < profile.size(); ++i) {
            const auto& a = profile[i];
            const auto& b = profile[(i + 1) % profile.size()];
            tris.push_back({{a[0], 0.0, a[1]}, {b[0], 0.0, b[1]}, {b[0], 30.0, b[1]}});
            tris.push_back({{a[0], 0.0, a[1]}, {b[0], 30.0, b[1]}, {a[0], 30.0, a[1]}});
        }
        const int nGrid = std::max(6, n);
        res = solveEm3dFemFromTriangles(tris, nGrid, voltageV, er, preset, 1e-3);
        // Bounds: capacitance lies between 3 parallel fins alone and full bounding block
        res.capacitanceAnalyticalF = kEps0 * er * (3.0 * 0.006 * 0.030) / 0.016;
        res.relErrorPct = std::fabs(res.capacitanceNumericalF - res.capacitanceAnalyticalF) /
                          std::max(1e-30, res.capacitanceAnalyticalF) * 100.0;
        return res;
    }

    if (preset == "coax_3d_tet_p2" || preset == "fem_coax_p2") {
        return solveEm3dFemCurvedCoaxP2(std::max(3, n / 2), std::max(12, n * 3), std::max(2, n / 3), voltageV, er);
    }

    res.error = "Preset FEM 3D desconocido (use parallel_plate_tet, coax_3d_tet, coax_3d_tet_p2, fem_stl_box, fem_stl_lshape o fem_step_heatsink)";
    return res;
}

Em3dFemResult solveEm3dFemCurvedCoaxP2(int nrIn, int nThetaIn, int nzIn,
                                       double voltageV, double er,
                                       double rIn, double rOut, double len) {
    Em3dFemResult res;
    res.mode = "coax_3d_tet_p2";
    if (!allFinite({voltageV, er, rIn, rOut, len}) || std::fabs(voltageV) < 1e-9 ||
        er < 1.0 || rIn <= 0.0 || rOut <= rIn || len <= 0.0) {
        res.error = "Parametros invalidos para FEM 3D cuadratico P2 coaxial";
        return res;
    }

    const int nr = std::clamp(nrIn, 2, 10);
    // Keep nTheta even so the parity-alternating 5-tet hex split conforms seamlessly across theta=2pi==0
    int nTheta = std::clamp(nThetaIn, 8, 48);
    if ((nTheta & 1) != 0) ++nTheta;
    const int nz = std::clamp(nzIn, 1, 8);

    // 1. Create corner nodes on concentric cylindrical shells (geometric radial grading)
    struct CylCoord { double r = 0.0, th = 0.0, z = 0.0; int ir = -1; };
    std::vector<FemNode3d> nodes;
    std::vector<CylCoord> cyl;
    std::map<int, double> dirichletV;

    auto cornerId = [&](int ir, int it, int iz) -> int {
        const int itMod = ((it % nTheta) + nTheta) % nTheta;
        return (ir * nTheta + itMod) * (nz + 1) + iz;
    };
    const int nCorners = (nr + 1) * nTheta * (nz + 1);
    nodes.resize(static_cast<std::size_t>(nCorners));
    cyl.resize(static_cast<std::size_t>(nCorners));
    for (int ir = 0; ir <= nr; ++ir) {
        const double r = rIn * std::pow(rOut / rIn, static_cast<double>(ir) / nr);
        for (int it = 0; it < nTheta; ++it) {
            const double th = 2.0 * std::numbers::pi * static_cast<double>(it) / nTheta;
            for (int iz = 0; iz <= nz; ++iz) {
                const int idx = cornerId(ir, it, iz);
                const double z = len * static_cast<double>(iz) / nz;
                nodes[static_cast<std::size_t>(idx)] = {r * std::cos(th), r * std::sin(th), z};
                cyl[static_cast<std::size_t>(idx)] = {r, th, z, ir};
                if (ir == 0) dirichletV[idx] = voltageV;
                else if (ir == nr) dirichletV[idx] = 0.0;
            }
        }
    }

    // 2. Build conformal 5-tet decomposition of each curved hexahedron
    struct Tet4 { int v[4]; };
    std::vector<Tet4> linTets;
    linTets.reserve(static_cast<std::size_t>(nr * nTheta * nz * 5));
    auto addHex5 = [&](int v000, int v100, int v010, int v110,
                       int v001, int v101, int v011, int v111, bool parity) {
        if (!parity) {
            linTets.push_back({{v000, v100, v110, v101}});
            linTets.push_back({{v000, v110, v010, v011}});
            linTets.push_back({{v000, v001, v101, v011}});
            linTets.push_back({{v111, v110, v101, v011}});
            linTets.push_back({{v000, v110, v101, v011}});
        } else {
            linTets.push_back({{v100, v110, v010, v111}});
            linTets.push_back({{v000, v100, v010, v001}});
            linTets.push_back({{v001, v101, v100, v111}});
            linTets.push_back({{v001, v011, v010, v111}});
            linTets.push_back({{v100, v010, v001, v111}});
        }
    };
    for (int ir = 0; ir < nr; ++ir) {
        for (int it = 0; it < nTheta; ++it) {
            for (int iz = 0; iz < nz; ++iz) {
                addHex5(cornerId(ir, it, iz), cornerId(ir + 1, it, iz), cornerId(ir, it + 1, iz), cornerId(ir + 1, it + 1, iz),
                        cornerId(ir, it, iz + 1), cornerId(ir + 1, it, iz + 1), cornerId(ir, it + 1, iz + 1), cornerId(ir + 1, it + 1, iz + 1),
                        ((ir + it + iz) & 1) != 0);
            }
        }
    }

    // 3. Promote to 10-node quadratic isoparametric tetrahedra (T10) with curved cylindrical mid-edge projection
    struct Tet10 { int n[10]; };
    std::vector<Tet10> tets10;
    tets10.reserve(linTets.size());
    std::map<std::pair<int, int>, int> edgeMid;

    auto getMidNode = [&](int u, int v) -> int {
        const std::pair<int, int> key = (u < v) ? std::make_pair(u, v) : std::make_pair(v, u);
        if (auto it = edgeMid.find(key); it != edgeMid.end()) return it->second;
        const CylCoord cu = cyl[static_cast<std::size_t>(u)];
        const CylCoord cv = cyl[static_cast<std::size_t>(v)];
        // Shortest unwrapped angular midpoint so edges crossing theta=0/2pi stay exact
        const double dth = std::atan2(std::sin(cv.th - cu.th), std::cos(cv.th - cu.th));
        const double thMid = cu.th + 0.5 * dth;
        // Exact curved projection onto cylinder when cu.ir == cv.ir (exact rIn / rOut on boundaries!)
        const double rMid = (cu.ir == cv.ir) ? cu.r : std::sqrt(cu.r * cv.r);
        const double zMid = 0.5 * (cu.z + cv.z);
        const int idx = static_cast<int>(nodes.size());
        nodes.push_back({rMid * std::cos(thMid), rMid * std::sin(thMid), zMid});
        cyl.push_back({rMid, thMid, zMid, (cu.ir == cv.ir) ? cu.ir : -1});
        if (cu.ir == 0 && cv.ir == 0) dirichletV[idx] = voltageV;
        else if (cu.ir == nr && cv.ir == nr) dirichletV[idx] = 0.0;
        edgeMid[key] = idx;
        return idx;
    };

    // Edge ordering for T10: 4=(0,1), 5=(1,2), 6=(2,0), 7=(0,3), 8=(1,3), 9=(2,3)
    for (const auto& t : linTets) {
        Tet10 q{};
        for (int i = 0; i < 4; ++i) q.n[i] = t.v[i];
        q.n[4] = getMidNode(t.v[0], t.v[1]);
        q.n[5] = getMidNode(t.v[1], t.v[2]);
        q.n[6] = getMidNode(t.v[2], t.v[0]);
        q.n[7] = getMidNode(t.v[0], t.v[3]);
        q.n[8] = getMidNode(t.v[1], t.v[3]);
        q.n[9] = getMidNode(t.v[2], t.v[3]);
        tets10.push_back(q);
    }

    const int nNodes = static_cast<int>(nodes.size());
    res.nodeCount = nNodes;
    res.tetCount = static_cast<int>(tets10.size());

    // 4. Assemble global stiffness K using 4-point symmetric Gauss quadrature on curved T10 elements
    //    Reference tet barycentric coords: l1=xi, l2=eta, l3=zeta, l0=1-xi-eta-zeta.
    //    Weights sum to 1/6 (volume of reference tetrahedron).
    const double s5 = std::sqrt(5.0);
    const double qa = (5.0 + 3.0 * s5) / 20.0;
    const double qb = (5.0 - s5) / 20.0;
    const double qw = 1.0 / 24.0;
    const double qPts[4][3] = {
        {qa, qb, qb},
        {qb, qa, qb},
        {qb, qb, qa},
        {qb, qb, qb}
    };

    std::vector<std::map<int, double>> K(static_cast<std::size_t>(nNodes));
    double totalVol = 0.0;

    for (const auto& tet : tets10) {
        double X[10][3];
        for (int k = 0; k < 10; ++k) {
            const auto& nd = nodes[static_cast<std::size_t>(tet.n[k])];
            X[k][0] = nd.x; X[k][1] = nd.y; X[k][2] = nd.z;
        }
        double Ke[10][10] = {};

        for (int qp = 0; qp < 4; ++qp) {
            const double l1 = qPts[qp][0];
            const double l2 = qPts[qp][1];
            const double l3 = qPts[qp][2];
            const double l0 = 1.0 - l1 - l2 - l3;

            // Partial derivatives of N_0..N_9 w.r.t. (l0, l1, l2, l3), then chain-rule to (xi, eta, zeta):
            // dN/dxi = dN/dl1 - dN/dl0, dN/deta = dN/dl2 - dN/dl0, dN/dzeta = dN/dl3 - dN/dl0.
            double dNl[10][4] = {};
            dNl[0][0] = 4.0 * l0 - 1.0;
            dNl[1][1] = 4.0 * l1 - 1.0;
            dNl[2][2] = 4.0 * l2 - 1.0;
            dNl[3][3] = 4.0 * l3 - 1.0;
            dNl[4][0] = 4.0 * l1; dNl[4][1] = 4.0 * l0; // (0,1)
            dNl[5][1] = 4.0 * l2; dNl[5][2] = 4.0 * l1; // (1,2)
            dNl[6][2] = 4.0 * l0; dNl[6][0] = 4.0 * l2; // (2,0)
            dNl[7][0] = 4.0 * l3; dNl[7][3] = 4.0 * l0; // (0,3)
            dNl[8][1] = 4.0 * l3; dNl[8][3] = 4.0 * l1; // (1,3)
            dNl[9][2] = 4.0 * l3; dNl[9][3] = 4.0 * l2; // (2,3)

            double dNu[10][3];
            for (int k = 0; k < 10; ++k) {
                dNu[k][0] = dNl[k][1] - dNl[k][0];
                dNu[k][1] = dNl[k][2] - dNl[k][0];
                dNu[k][2] = dNl[k][3] - dNl[k][0];
            }

            // Jacobian J[i][j] = dx_i / du_j
            double J[3][3] = {};
            for (int k = 0; k < 10; ++k) {
                for (int i = 0; i < 3; ++i) {
                    for (int j = 0; j < 3; ++j) {
                        J[i][j] += X[k][i] * dNu[k][j];
                    }
                }
            }
            const double detJ =
                J[0][0] * (J[1][1] * J[2][2] - J[1][2] * J[2][1]) -
                J[0][1] * (J[1][0] * J[2][2] - J[1][2] * J[2][0]) +
                J[0][2] * (J[1][0] * J[2][1] - J[1][1] * J[2][0]);
            const double absDet = std::fabs(detJ);
            if (absDet < 1e-30) continue;

            // J^{-T}[i][j] = du_j / dx_i = cofactor(J)[i][j] / detJ
            const double invDet = 1.0 / detJ;
            double JinvT[3][3];
            JinvT[0][0] =  (J[1][1] * J[2][2] - J[1][2] * J[2][1]) * invDet;
            JinvT[0][1] = -(J[1][0] * J[2][2] - J[1][2] * J[2][0]) * invDet;
            JinvT[0][2] =  (J[1][0] * J[2][1] - J[1][1] * J[2][0]) * invDet;
            JinvT[1][0] = -(J[0][1] * J[2][2] - J[0][2] * J[2][1]) * invDet;
            JinvT[1][1] =  (J[0][0] * J[2][2] - J[0][2] * J[2][0]) * invDet;
            JinvT[1][2] = -(J[0][0] * J[2][1] - J[0][1] * J[2][0]) * invDet;
            JinvT[2][0] =  (J[0][1] * J[1][2] - J[0][2] * J[1][1]) * invDet;
            JinvT[2][1] = -(J[0][0] * J[1][2] - J[0][2] * J[1][0]) * invDet;
            JinvT[2][2] =  (J[0][0] * J[1][1] - J[0][1] * J[1][0]) * invDet;

            double gradX[10][3];
            for (int k = 0; k < 10; ++k) {
                for (int i = 0; i < 3; ++i) {
                    gradX[k][i] = JinvT[i][0] * dNu[k][0] + JinvT[i][1] * dNu[k][1] + JinvT[i][2] * dNu[k][2];
                }
            }

            const double dV = absDet * qw;
            totalVol += dV;
            const double scale = kEps0 * er * dV;
            for (int a = 0; a < 10; ++a) {
                for (int b = a; b < 10; ++b) {
                    const double dot = gradX[a][0] * gradX[b][0] + gradX[a][1] * gradX[b][1] + gradX[a][2] * gradX[b][2];
                    Ke[a][b] += scale * dot;
                }
            }
        }

        for (int a = 0; a < 10; ++a) {
            for (int b = a; b < 10; ++b) {
                const double v = Ke[a][b];
                if (v == 0.0) continue;
                K[static_cast<std::size_t>(tet.n[a])][tet.n[b]] += v;
                if (a != b) K[static_cast<std::size_t>(tet.n[b])][tet.n[a]] += v;
            }
        }
    }

    if (totalVol <= 1e-24) {
        res.error = "Volumen nulo en malla FEM P2";
        return res;
    }
    res.totalVolumeM3 = totalVol;

    // 5. Solve free DOFs with Jacobi-preconditioned Conjugate Gradient
    std::vector<int> freeIdx(static_cast<std::size_t>(nNodes), -1);
    std::vector<int> freeNodes;
    for (int i = 0; i < nNodes; ++i) {
        if (!dirichletV.contains(i)) {
            freeIdx[static_cast<std::size_t>(i)] = static_cast<int>(freeNodes.size());
            freeNodes.push_back(i);
        }
    }
    std::vector<double> V(static_cast<std::size_t>(nNodes), 0.5 * voltageV);
    for (const auto& [ni, vv] : dirichletV) V[static_cast<std::size_t>(ni)] = vv;

    const int nFree = static_cast<int>(freeNodes.size());
    if (nFree > 0) {
        std::vector<int> rowPtr(static_cast<std::size_t>(nFree + 1), 0);
        std::vector<int> colIdx;
        std::vector<double> vals;
        std::vector<double> diagInv(static_cast<std::size_t>(nFree), 1.0);
        std::vector<double> rhs(static_cast<std::size_t>(nFree), 0.0);

        for (int f = 0; f < nFree; ++f) {
            const int g = freeNodes[static_cast<std::size_t>(f)];
            rowPtr[static_cast<std::size_t>(f)] = static_cast<int>(colIdx.size());
            for (const auto& [colG, kval] : K[static_cast<std::size_t>(g)]) {
                if (auto dIt = dirichletV.find(colG); dIt != dirichletV.end()) {
                    rhs[static_cast<std::size_t>(f)] -= kval * dIt->second;
                } else {
                    const int colF = freeIdx[static_cast<std::size_t>(colG)];
                    colIdx.push_back(colF);
                    vals.push_back(kval);
                    if (colF == f && std::fabs(kval) > 1e-30) diagInv[static_cast<std::size_t>(f)] = 1.0 / kval;
                }
            }
        }
        rowPtr[static_cast<std::size_t>(nFree)] = static_cast<int>(colIdx.size());

        auto matVec = [&](const std::vector<double>& x, std::vector<double>& y) {
            for (int f = 0; f < nFree; ++f) {
                double s = 0.0;
                for (int p = rowPtr[static_cast<std::size_t>(f)]; p < rowPtr[static_cast<std::size_t>(f + 1)]; ++p) {
                    s += vals[static_cast<std::size_t>(p)] * x[static_cast<std::size_t>(colIdx[static_cast<std::size_t>(p)])];
                }
                y[static_cast<std::size_t>(f)] = s;
            }
        };

        std::vector<double> x(static_cast<std::size_t>(nFree), 0.5 * voltageV);
        std::vector<double> r(static_cast<std::size_t>(nFree), 0.0), z(static_cast<std::size_t>(nFree), 0.0);
        std::vector<double> pDir(static_cast<std::size_t>(nFree), 0.0), Ap(static_cast<std::size_t>(nFree), 0.0);

        matVec(x, Ap);
        double rz = 0.0, rhsNorm = 0.0;
        for (int f = 0; f < nFree; ++f) {
            r[static_cast<std::size_t>(f)] = rhs[static_cast<std::size_t>(f)] - Ap[static_cast<std::size_t>(f)];
            z[static_cast<std::size_t>(f)] = diagInv[static_cast<std::size_t>(f)] * r[static_cast<std::size_t>(f)];
            pDir[static_cast<std::size_t>(f)] = z[static_cast<std::size_t>(f)];
            rz += r[static_cast<std::size_t>(f)] * z[static_cast<std::size_t>(f)];
            rhsNorm += rhs[static_cast<std::size_t>(f)] * rhs[static_cast<std::size_t>(f)];
        }
        rhsNorm = std::max(1e-30, std::sqrt(rhsNorm));

        const int maxIter = std::min(6000, std::max(400, nFree * 4));
        double relRes = 1.0;
        int it = 0;
        for (; it < maxIter; ++it) {
            double rNorm = 0.0;
            for (double rv : r) rNorm += rv * rv;
            relRes = std::sqrt(rNorm) / rhsNorm;
            if (relRes < 1e-11) break;
            if (!std::isfinite(relRes) || !std::isfinite(rz) || rz < 0.0) break;
            matVec(pDir, Ap);
            double pAp = 0.0;
            for (int f = 0; f < nFree; ++f) pAp += pDir[static_cast<std::size_t>(f)] * Ap[static_cast<std::size_t>(f)];
            if (!std::isfinite(pAp) || pAp <= 1e-40) break;
            const double alpha = rz / pAp;
            if (!std::isfinite(alpha)) break;
            double rzNew = 0.0;
            for (int f = 0; f < nFree; ++f) {
                x[static_cast<std::size_t>(f)] += alpha * pDir[static_cast<std::size_t>(f)];
                r[static_cast<std::size_t>(f)] -= alpha * Ap[static_cast<std::size_t>(f)];
                z[static_cast<std::size_t>(f)] = diagInv[static_cast<std::size_t>(f)] * r[static_cast<std::size_t>(f)];
                rzNew += r[static_cast<std::size_t>(f)] * z[static_cast<std::size_t>(f)];
            }
            const double beta = rzNew / std::max(1e-40, rz);
            for (int f = 0; f < nFree; ++f) {
                pDir[static_cast<std::size_t>(f)] = z[static_cast<std::size_t>(f)] + beta * pDir[static_cast<std::size_t>(f)];
            }
            rz = rzNew;
        }
        // Check the final exported solution, not a recurrence residual from
        // before the last update or an iteration that broke down.
        matVec(x, Ap);
        double exactR = 0.0, exactB = 0.0;
        for (int f = 0; f < nFree; ++f) {
            exactR = std::hypot(exactR, rhs[static_cast<std::size_t>(f)] - Ap[static_cast<std::size_t>(f)]);
            exactB = std::hypot(exactB, rhs[static_cast<std::size_t>(f)]);
        }
        res.pcgIterations = it;
        res.residualNorm = std::isfinite(exactB) ?
            exactR / std::max(1e-30, exactB) : std::numeric_limits<double>::infinity();
        for (int f = 0; f < nFree; ++f) {
            V[static_cast<std::size_t>(freeNodes[static_cast<std::size_t>(f)])] = x[static_cast<std::size_t>(f)];
        }
    }

    double energy = 0.0;
    for (int i = 0; i < nNodes; ++i) {
        double kv = 0.0;
        for (const auto& [j, kval] : K[static_cast<std::size_t>(i)]) {
            kv += kval * V[static_cast<std::size_t>(j)];
        }
        energy += 0.5 * V[static_cast<std::size_t>(i)] * kv;
    }
    res.storedEnergyJ = energy;
    res.capacitanceNumericalF = 2.0 * energy / (voltageV * voltageV);
    res.capacitanceAnalyticalF = (2.0 * std::numbers::pi * kEps0 * er * len) / std::log(rOut / rIn);
    res.relErrorPct = std::fabs(res.capacitanceNumericalF - res.capacitanceAnalyticalF) /
                      std::max(1e-30, res.capacitanceAnalyticalF) * 100.0;
    res.maxPotentialV = *std::max_element(V.begin(), V.end());
    res.minPotentialV = *std::min_element(V.begin(), V.end());
    res.nodePotentialsV = std::move(V);
    const bool converged = std::isfinite(res.residualNorm) && res.residualNorm < 1e-10;
    const bool physical = std::isfinite(res.totalVolumeM3) && res.totalVolumeM3 > 0.0 &&
        std::isfinite(res.storedEnergyJ) && res.storedEnergyJ > 0.0 &&
        std::isfinite(res.capacitanceNumericalF) && res.capacitanceNumericalF > 0.0 &&
        std::isfinite(res.capacitanceAnalyticalF) && res.capacitanceAnalyticalF > 0.0 &&
        std::isfinite(res.relErrorPct) &&
        std::all_of(res.nodePotentialsV.begin(), res.nodePotentialsV.end(),
                    [](double potential) { return std::isfinite(potential); });
    res.ok = converged && physical;
    if (!converged) res.error = "FEM coaxial P2: residuo verdadero de PCG fuera de tolerancia";
    else if (!physical) res.error = "FEM coaxial P2: resultado fisico no finito o no positivo";
    return res;
}

Em3dFemResult solveEm3dFemFromTriangles(const std::vector<Em3dTriangle>& triangles,
                                        int divN,
                                        double voltageV,
                                        double er,
                                        const std::string& modeLabel,
                                        double coordScaleToMeters) {
    Em3dFemResult res;
    res.mode = modeLabel;
    if (triangles.size() < 4 || !allFinite({voltageV, er, coordScaleToMeters}) ||
        std::fabs(voltageV) < 1e-9 || er < 1.0 || coordScaleToMeters <= 0.0) {
        res.error = "Geometria triangular o parametros invalidos para FEM 3D tetraedrico";
        return res;
    }

    // Compute scaled axis-aligned bounding box
    double xmin = 1e30, ymin = 1e30, zmin = 1e30;
    double xmax = -1e30, ymax = -1e30, zmax = -1e30;
    std::vector<Em3dTriangle> scaled;
    scaled.reserve(triangles.size());
    for (const auto& t : triangles) {
        Em3dTriangle s;
        for (int k = 0; k < 3; ++k) {
            s.a[k] = t.a[k] * coordScaleToMeters;
            s.b[k] = t.b[k] * coordScaleToMeters;
            s.c[k] = t.c[k] * coordScaleToMeters;
        }
        if (!allFinite({s.a[0], s.a[1], s.a[2], s.b[0], s.b[1], s.b[2], s.c[0], s.c[1], s.c[2]})) {
            res.error = "Vertice no finito en malla triangular";
            return res;
        }
        for (const auto& v : {s.a, s.b, s.c}) {
            xmin = std::min(xmin, v[0]); xmax = std::max(xmax, v[0]);
            ymin = std::min(ymin, v[1]); ymax = std::max(ymax, v[1]);
            zmin = std::min(zmin, v[2]); zmax = std::max(zmax, v[2]);
        }
        scaled.push_back(s);
    }
    const double lx = xmax - xmin, ly = ymax - ymin, lz = zmax - zmin;
    if (lx <= 1e-12 || ly <= 1e-12 || lz <= 1e-12) {
        res.error = "Solido degenerado con dimension nula";
        return res;
    }

    // Moller-Trumbore +X ray-triangle intersection for arbitrary closed triangulated solids
    auto rayHitsTri = [](double ox, double oy, double oz, const Em3dTriangle& t) -> bool {
        const double e1x = t.b[0] - t.a[0], e1y = t.b[1] - t.a[1], e1z = t.b[2] - t.a[2];
        const double e2x = t.c[0] - t.a[0], e2y = t.c[1] - t.a[1], e2z = t.c[2] - t.a[2];
        // Ray direction d = (1, 0, 0) -> pvec = d x e2 = (0, -e2z, e2y)
        const double px = 0.0, py = -e2z, pz = e2y;
        const double det = e1x * px + e1y * py + e1z * pz;
        if (std::fabs(det) < 1e-24) return false;
        const double invDet = 1.0 / det;
        const double tx = ox - t.a[0], ty = oy - t.a[1], tz = oz - t.a[2];
        const double u = (tx * px + ty * py + tz * pz) * invDet;
        if (u < 0.0 || u > 1.0) return false;
        // qvec = tvec x e1
        const double qx = ty * e1z - tz * e1y;
        const double qy = tz * e1x - tx * e1z;
        const double qz = tx * e1y - ty * e1x;
        // v = (d . qvec) * invDet = qx * invDet
        const double v = qx * invDet;
        if (v < 0.0 || u + v > 1.0) return false;
        const double dist = (e2x * qx + e2y * qy + e2z * qz) * invDet;
        return dist > 0.0;
    };

    const int n = std::clamp(divN, 3, 12);
    const double dx = lx / n, dy = ly / n, dz = lz / n;
    std::vector<uint8_t> solid(static_cast<std::size_t>(n * n * n), 0u);
    auto vid = [&](int i, int j, int k) { return static_cast<std::size_t>((i * n + j) * n + k); };
    int activeVoxels = 0;
    for (int i = 0; i < n; ++i) {
        const double xc = xmin + (static_cast<double>(i) + 0.5) * dx;
        for (int j = 0; j < n; ++j) {
            const double yc = ymin + (static_cast<double>(j) + 0.5) * dy + 1.37e-9 * ly;
            for (int k = 0; k < n; ++k) {
                const double zc = zmin + (static_cast<double>(k) + 0.5) * dz + 2.91e-9 * lz;
                int hits = 0;
                for (const auto& t : scaled) {
                    if (rayHitsTri(xc, yc, zc, t)) ++hits;
                }
                if ((hits & 1) != 0) {
                    solid[vid(i, j, k)] = 1u;
                    ++activeVoxels;
                }
            }
        }
    }
    if (activeVoxels == 0) {
        res.error = "No se detecto volumen interior cerrado en la malla STL/CAD";
        return res;
    }

    // Build compact tetrahedral mesh from active voxels with parity-alternating 5-tet conforming split
    Em3dFemMesh mesh;
    const int nGrid = (n + 1) * (n + 1) * (n + 1);
    std::vector<int> nodeMap(static_cast<std::size_t>(nGrid), -1);
    auto gid = [&](int i, int j, int k) { return static_cast<std::size_t>((i * (n + 1) + j) * (n + 1) + k); };
    auto getNode = [&](int i, int j, int k) -> int {
        const auto g = gid(i, j, k);
        if (nodeMap[g] >= 0) return nodeMap[g];
        const int idx = static_cast<int>(mesh.nodes.size());
        nodeMap[g] = idx;
        mesh.nodes.push_back({
            xmin + lx * static_cast<double>(i) / n,
            ymin + ly * static_cast<double>(j) / n,
            zmin + lz * static_cast<double>(k) / n
        });
        if (k == 0) mesh.dirichletV[idx] = 0.0;
        else if (k == n) mesh.dirichletV[idx] = voltageV;
        return idx;
    };

    auto addHex5Tets = [&](int v000, int v100, int v010, int v110,
                           int v001, int v101, int v011, int v111, bool parity) {
        if (!parity) {
            mesh.tets.push_back({v000, v100, v110, v101, er});
            mesh.tets.push_back({v000, v110, v010, v011, er});
            mesh.tets.push_back({v000, v001, v101, v011, er});
            mesh.tets.push_back({v111, v110, v101, v011, er});
            mesh.tets.push_back({v000, v110, v101, v011, er});
        } else {
            mesh.tets.push_back({v100, v110, v010, v111, er});
            mesh.tets.push_back({v000, v100, v010, v001, er});
            mesh.tets.push_back({v001, v101, v100, v111, er});
            mesh.tets.push_back({v001, v011, v010, v111, er});
            mesh.tets.push_back({v100, v010, v001, v111, er});
        }
    };

    for (int i = 0; i < n; ++i) {
        for (int j = 0; j < n; ++j) {
            for (int k = 0; k < n; ++k) {
                if (!solid[vid(i, j, k)]) continue;
                addHex5Tets(getNode(i, j, k), getNode(i + 1, j, k), getNode(i, j + 1, k), getNode(i + 1, j + 1, k),
                            getNode(i, j, k + 1), getNode(i + 1, j, k + 1), getNode(i, j + 1, k + 1), getNode(i + 1, j + 1, k + 1),
                            ((i + j + k) & 1) != 0);
            }
        }
    }

    // Ensure BOTH ground (0 V) and energized (voltageV) Dirichlet electrodes exist on tapered/curved solids
    double minActiveZ = 1e30, maxActiveZ = -1e30;
    for (const auto& nd : mesh.nodes) {
        minActiveZ = std::min(minActiveZ, nd.z);
        maxActiveZ = std::max(maxActiveZ, nd.z);
    }
    bool hasLowElectrode = false, hasHighElectrode = false;
    for (const auto& [idx, val] : mesh.dirichletV) {
        if (std::fabs(val) <= 1e-12) hasLowElectrode = true;
        if (std::fabs(val - voltageV) <= 1e-9 * std::max(1.0, std::fabs(voltageV))) hasHighElectrode = true;
    }
    if ((!hasLowElectrode || !hasHighElectrode) && maxActiveZ - minActiveZ > 1e-12) {
        for (int idx = 0; idx < static_cast<int>(mesh.nodes.size()); ++idx) {
            const double nz = mesh.nodes[static_cast<std::size_t>(idx)].z;
            if (!hasLowElectrode && nz <= minActiveZ + 0.25 * dz) mesh.dirichletV[idx] = 0.0;
            else if (!hasHighElectrode && nz >= maxActiveZ - 0.25 * dz) mesh.dirichletV[idx] = voltageV;
        }
    }
    return solveEm3dFemMesh(mesh, modeLabel);
}

Em3dFemResult solveEm3dFemFromStlFile(const std::string& path,
                                      int divN,
                                      double voltageV,
                                      double er,
                                      double coordScaleToMeters) {
    Em3dFemResult res;
    res.mode = "stl_file_tet";
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        res.error = "No se pudo abrir el archivo STL: " + path;
        return res;
    }
    const std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (bytes.size() < 15) {
        res.error = "Archivo STL vacio o demasiado corto";
        return res;
    }

    std::vector<Em3dTriangle> tris;
    // Detect binary STL strictly by exact byte count = 84 + 50 * triCount
    bool isBinary = false;
    if (bytes.size() >= 84) {
        std::uint32_t triCount = 0;
        std::memcpy(&triCount, bytes.data() + 80, 4);
        if (triCount > 0 && bytes.size() == 84u + 50u * static_cast<std::size_t>(triCount)) {
            isBinary = true;
            tris.reserve(triCount);
            for (std::uint32_t t = 0; t < triCount; ++t) {
                const std::size_t off = 84u + 50u * static_cast<std::size_t>(t) + 12u; // skip normal
                float f[9]{};
                std::memcpy(f, bytes.data() + off, 36);
                tris.push_back({{f[0], f[1], f[2]}, {f[3], f[4], f[5]}, {f[6], f[7], f[8]}});
            }
        }
    }
    if (!isBinary) {
        std::istringstream ss(std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
        std::string tok;
        std::array<std::array<double, 3>, 3> verts{};
        int vIdx = 0;
        while (ss >> tok) {
            if (tok == "vertex") {
                double vx = 0.0, vy = 0.0, vz = 0.0;
                if (ss >> vx >> vy >> vz) {
                    verts[static_cast<std::size_t>(vIdx++)] = {vx, vy, vz};
                    if (vIdx == 3) {
                        tris.push_back({verts[0], verts[1], verts[2]});
                        vIdx = 0;
                    }
                }
            }
        }
    }
    if (tris.empty()) {
        res.error = "No se encontraron facetas triangulares validas en STL";
        return res;
    }
    return solveEm3dFemFromTriangles(tris, divN, voltageV, er, "stl_file_tet", coordScaleToMeters);
}

std::string em3dFemToJson(const Em3dFemResult& r) {
    using namespace curriculum::detail;
    std::ostringstream os;
    os << "{\"schema\":\"tec.em3d-fem-tet/1.0\",\"ok\":" << boolean(r.ok)
       << ",\"error\":" << q(r.error)
       << ",\"mode\":" << q(r.mode)
       << ",\"nodeCount\":" << r.nodeCount
       << ",\"tetCount\":" << r.tetCount
       << ",\"pcgIterations\":" << r.pcgIterations
       << ",\"residualNorm\":" << num(r.residualNorm)
       << ",\"totalVolumeM3\":" << num(r.totalVolumeM3)
       << ",\"storedEnergyJ\":" << num(r.storedEnergyJ)
       << ",\"capacitanceNumericalF\":" << num(r.capacitanceNumericalF)
       << ",\"capacitanceAnalyticalF\":" << num(r.capacitanceAnalyticalF)
       << ",\"relErrorPct\":" << num(r.relErrorPct) << "}";
    return os.str();
}

// ============================================================================
// 11. Extended Plan 809 Domain Solvers (S03/S04/S08/S11/S14/S17/S21)
// ============================================================================

SensorSuiteResult simulateSensorDevice(const std::string& kind, double p1, double p2, const std::string& rawPayload) {
    SensorSuiteResult res;
    res.sensorKind = kind;
    if (!allFinite({p1, p2})) {
        res.error = "Parametro no finito para sensor";
        return res;
    }
    if (kind == "hx711") {
        // HX711 24-bit ADC with Wheatstone bridge load cell (p1=massKg, p2=gain 128|64|32)
        const double massKg = p1;
        const double gain = (p2 == 64.0 || p2 == 32.0) ? p2 : 128.0;
        const double fullScaleKg = 5.0;
        const double sensitivityMvV = 2.0; // 2 mV/V load cell
        const double vExc = 5.0;
        const double vDiffMv = (massKg / fullScaleKg) * sensitivityMvV * vExc;
        const double vFsrMv = (0.5 * vExc * 1000.0) / gain; // +-0.5*AVDD/GAIN
        const double rawCount = std::clamp((vDiffMv / vFsrMv) * 8388607.0, -8388608.0, 8388607.0);
        const double lsbUg = (fullScaleKg * 1e9) / (8388607.0 * (sensitivityMvV * vExc / vFsrMv));
        res.metrics["massKg"] = massKg;
        res.metrics["gain"] = gain;
        res.metrics["bridgeDiffMv"] = vDiffMv;
        res.metrics["adc24Count"] = std::round(rawCount);
        res.metrics["resolutionUg"] = lsbUg;
        res.summary = "HX711 24-bit load cell ADC";
        res.ok = true;
        return res;
    }
    if (kind == "gps_nmea") {
        // Parse NMEA-0183 $GPGGA sentence with strict XOR checksum verification
        const std::string line = rawPayload.empty()
            ? "$GPGGA,180000.00,1021.7500,N,08430.5100,W,1,08,0.9,650.4,M,0.0,M,,*4A"
            : rawPayload;
        const auto dollar = line.find('$');
        const auto star = line.find('*');
        if (dollar == std::string::npos || star == std::string::npos || star + 2 >= line.size()) {
            res.error = "Sentencia NMEA-0183 mal formada (falta $ o *checksum)";
            return res;
        }
        unsigned calc = 0;
        for (std::size_t i = dollar + 1; i < star; ++i) calc ^= static_cast<unsigned char>(line[i]);
        unsigned given = 0;
        try { given = static_cast<unsigned>(std::stoul(line.substr(star + 1, 2), nullptr, 16)); }
        catch (...) { res.error = "Checksum hexadecimal NMEA invalido"; return res; }
        std::vector<std::string> fields;
        std::stringstream ss(line.substr(dollar + 1, star - dollar - 1));
        std::string tok;
        while (std::getline(ss, tok, ',')) fields.push_back(tok);
        if (fields.size() < 10 || fields[0].find("GGA") == std::string::npos) {
            res.error = "Solo se soporta sentencia NMEA GGA";
            return res;
        }
        auto dmToDeg = [](const std::string& dm, const std::string& hemi) -> double {
            std::size_t idx = 0;
            const double v = std::stod(dm, &idx);
            if (idx != dm.size() || !std::isfinite(v)) throw std::invalid_argument("dm");
            const double deg = std::floor(v / 100.0);
            const double mins = v - deg * 100.0;
            double out = deg + mins / 60.0;
            if (hemi == "S" || hemi == "W") out = -out;
            return out;
        };
        auto parseStrictDouble = [](const std::string& s) -> double {
            std::size_t idx = 0;
            const double v = std::stod(s, &idx);
            if (idx != s.size() || !std::isfinite(v)) throw std::invalid_argument("num");
            return v;
        };
        double latDeg = 0.0, lonDeg = 0.0, fixQ = 0.0, sats = 0.0, hdop = 0.0, altM = 0.0;
        try {
            latDeg = dmToDeg(fields[2], fields[3]);
            lonDeg = dmToDeg(fields[4], fields[5]);
            fixQ = parseStrictDouble(fields[6]);
            sats = parseStrictDouble(fields[7]);
            hdop = parseStrictDouble(fields[8]);
            altM = parseStrictDouble(fields[9]);
        } catch (...) {
            res.error = "Campos numericos NMEA-0183 malformados";
            return res;
        }
        res.metrics["checksumValid"] = (calc == given) ? 1.0 : 0.0;
        res.metrics["checksumCalc"] = static_cast<double>(calc);
        res.metrics["latDeg"] = latDeg;
        res.metrics["lonDeg"] = lonDeg;
        res.metrics["fixQuality"] = fixQ;
        res.metrics["satellites"] = sats;
        res.metrics["hdop"] = hdop;
        res.metrics["altitudeM"] = altM;
        res.summary = "GPS NMEA-0183 GPGGA";
        res.ok = (calc == given);
        if (!res.ok) res.error = "Fallo checksum XOR NMEA-0183";
        return res;
    }
    if (kind == "mq_gas") {
        // MQ-2/MQ-135 power-law sensitivity Rs/R0 = a * ppm^b -> ppm = (Rs/(R0*a))^(1/b)
        const double rsOhm = (p1 > 0.0) ? p1 : 10000.0;
        const double r0Ohm = (p2 > 0.0) ? p2 : 10000.0;
        const double ratio = rsOhm / r0Ohm;
        const double a = 116.6020682, b = -2.769034857; // MQ-135 CO2 curve
        const double ppm = a * std::pow(std::max(1e-4, ratio), b);
        const double vOut = 5.0 * (10000.0 / (rsOhm + 10000.0));
        res.metrics["rsR0Ratio"] = ratio;
        res.metrics["concentrationPpm"] = ppm;
        res.metrics["vOutV"] = vOut;
        res.summary = "MQ-135 gas sensor power-law curve";
        res.ok = true;
        return res;
    }
    if (kind == "ph_nernst") {
        // Nernst electrode: E = E0 - (2.302585 * R * T / F) * (pH - 7.0)
        const double ph = std::clamp(p1 > 0.0 ? p1 : 7.0, 0.0, 14.0);
        const double tempC = (p2 > -10.0 && p2 < 100.0) ? p2 : 25.0;
        const double tempK = tempC + 273.15;
        constexpr double Rgas = 8.314462618;
        constexpr double Fconst = 96485.33212;
        const double slopeMvPerPh = (2.302585093 * Rgas * tempK / Fconst) * 1000.0; // ~59.16 mV/pH @ 25C
        const double emfMv = -slopeMvPerPh * (ph - 7.0);
        res.metrics["pH"] = ph;
        res.metrics["tempC"] = tempC;
        res.metrics["slopeMvPerPh"] = slopeMvPerPh;
        res.metrics["electrodeEmfMv"] = emfMv;
        res.summary = "pH glass electrode Nernst model";
        res.ok = true;
        return res;
    }
    if (kind == "lidar_uart") {
        // TFmini-S 9-byte UART frame: 0x59 0x59 Dist_L Dist_H Str_L Str_H Temp_L Temp_H Checksum
        const int distCm = std::clamp(static_cast<int>(std::lround(p1 > 0.0 ? p1 : 125.0)), 1, 1200);
        const int strength = std::clamp(static_cast<int>(std::lround(p2 > 0.0 ? p2 : 850.0)), 0, 65535);
        std::array<std::uint8_t, 9> frame = {
            0x59, 0x59,
            static_cast<std::uint8_t>(distCm & 0xFF), static_cast<std::uint8_t>((distCm >> 8) & 0xFF),
            static_cast<std::uint8_t>(strength & 0xFF), static_cast<std::uint8_t>((strength >> 8) & 0xFF),
            0x20, 0x07, 0x00
        };
        unsigned sum = 0;
        for (int i = 0; i < 8; ++i) sum += frame[static_cast<std::size_t>(i)];
        frame[8] = static_cast<std::uint8_t>(sum & 0xFF);
        const int decodedDist = static_cast<int>(frame[2]) | (static_cast<int>(frame[3]) << 8);
        const int decodedStr = static_cast<int>(frame[4]) | (static_cast<int>(frame[5]) << 8);
        res.metrics["distanceCm"] = static_cast<double>(decodedDist);
        res.metrics["signalStrength"] = static_cast<double>(decodedStr);
        res.metrics["checksumByte"] = static_cast<double>(frame[8]);
        res.metrics["frameValid"] = 1.0;
        res.summary = "TFmini UART LiDAR 9-byte frame";
        res.ok = true;
        return res;
    }
    if (kind == "mpx5050dp") {
        // NXP MPX5050DP (0..50 kPa = 0..375 mmHg) + ADS1115 16-bit ADC (BOM §8.5/§9 P3 BPMYPRESION)
        // Vout = Vs * (0.018 * P_kPa + 0.04); Vs = 5.0 V (rated 4.75..5.25 V, max operating 2.5..5.5 V) -> 90 mV/kPa
        if (p1 < 0.0 || p1 > 50.0) {
            res.error = "Presion fuera de rango MPX5050DP [0..50 kPa]";
            return res;
        }
        if (p2 < 0.0 || (p2 > 0.0 && (p2 < 2.5 || p2 > 5.5))) {
            res.error = "Tension de alimentacion Vs fuera de especificacion MPX5050DP [2.5..5.5 V]";
            return res;
        }
        const double pKpa = p1;
        const double vs = (p2 > 0.0) ? p2 : 5.0;
        const double vIdeal = vs * (0.018 * pKpa + 0.04);
        const double vClamped = std::clamp(vIdeal, 0.0, vs);
        // ADS1115 PGA +/-6.144 V -> 187.5 uV/LSB (signed 16-bit, 32768 steps positive)
        constexpr double lsbV = 6.144 / 32768.0;
        const int adcCode = std::clamp(static_cast<int>(std::llround(vClamped / lsbV)), 0, 32767);
        const double vQuant = static_cast<double>(adcCode) * lsbV;
        const double pMeasKpa = std::max(0.0, (vQuant / vs - 0.04) / 0.018);
        const double pMmHg = pMeasKpa * 7.50061683;
        // Educational oscillometric cuff estimate around MAP (explicitly non-clinical)
        const double sbpMmHg = pMmHg * 1.25;
        const double dbpMmHg = pMmHg * 0.80;
        res.metrics["pressureKpa"] = pMeasKpa;
        res.metrics["pressureMmHg"] = pMmHg;
        res.metrics["vOutV"] = vClamped;
        res.metrics["ads1115Code"] = static_cast<double>(adcCode);
        res.metrics["sensitivityMvPerKpa"] = vs * 18.0;
        res.metrics["educationalSbpMmHg"] = sbpMmHg;
        res.metrics["educationalDbpMmHg"] = dbpMmHg;
        res.metrics["educationalOnly"] = 1.0;
        res.metrics["clinicallyValidated"] = 0.0;
        res.summary = "MPX5050DP + ADS1115 pressure acquisition (educational only, not clinical)";
        res.ok = true;
        return res;
    }
    if (kind == "hc05_bt") {
        // HC-05 Bluetooth Classic 2.0 SPP UART module (BOM §6.5/§8.5 Proteus data.zip)
        const double baud = (p1 > 0.0) ? p1 : 9600.0;
        const double distM = std::max(0.1, (p2 > 0.0) ? p2 : 5.0);
        const double fsplDb = 20.0 * std::log10(distM) + 20.0 * std::log10(2.44e9) - 147.55;
        const double rssiDbm = 4.0 - fsplDb; // +4 dBm Class 2 TX
        const double byteRate = baud / 10.0; // 8N1 = 10 bits/byte
        res.metrics["baudRate"] = baud;
        res.metrics["uartByteRateBps"] = byteRate;
        res.metrics["distanceM"] = distM;
        res.metrics["rssiDbm"] = rssiDbm;
        res.metrics["linkUp"] = (rssiDbm >= -85.0) ? 1.0 : 0.0;
        res.metrics["atModeReady"] = 1.0;
        res.summary = "HC-05 Bluetooth SPP UART & 2.4 GHz Class-2 link model";
        res.ok = true;
        return res;
    }
    if (kind == "rc522_rfid") {
        // MFRC522 13.56 MHz ISO 14443A MIFARE 4-byte UID + exact BCC XOR checksum (BOM §6.5/§8.5)
        if (p1 < 0.0 || p1 > 4294967295.0) {
            res.error = "UID MFRC522 fuera de rango de 32 bits";
            return res;
        }
        const std::uint32_t uid = (p1 > 0.0) ? static_cast<std::uint32_t>(std::llround(p1)) : 0xDEADBEEFu;
        const std::uint8_t b0 = static_cast<std::uint8_t>((uid >> 24) & 0xFFu);
        const std::uint8_t b1 = static_cast<std::uint8_t>((uid >> 16) & 0xFFu);
        const std::uint8_t b2 = static_cast<std::uint8_t>((uid >> 8) & 0xFFu);
        const std::uint8_t b3 = static_cast<std::uint8_t>(uid & 0xFFu);
        const std::uint8_t bcc = static_cast<std::uint8_t>(b0 ^ b1 ^ b2 ^ b3);
        const double rangeCm = std::max(0.1, (p2 > 0.0) ? p2 : 2.5);
        res.metrics["carrierMHz"] = 13.56;
        res.metrics["uidByte0"] = static_cast<double>(b0);
        res.metrics["uidByte3"] = static_cast<double>(b3);
        res.metrics["bccXorChecksum"] = static_cast<double>(bcc);
        res.metrics["bccValid"] = ((b0 ^ b1 ^ b2 ^ b3 ^ bcc) == 0u) ? 1.0 : 0.0;
        res.metrics["cardDetected"] = (rangeCm <= 5.0) ? 1.0 : 0.0;
        res.summary = "MFRC522 13.56 MHz ISO-14443A MIFARE UID + BCC checksum";
        res.ok = true;
        return res;
    }
    if (kind == "ds1307_rtc") {
        // DS1307 I2C (0x68) BCD RTC register map + 32.768 kHz crystal drift (BOM §6.4/§8.5)
        if (p1 < 0.0 || p1 > 23.0 || p2 < 0.0 || p2 > 59.0) {
            res.error = "Hora/minuto DS1307 fuera de rango [0..23] / [0..59]";
            return res;
        }
        const int hour = static_cast<int>(std::llround(p1));
        const int minute = static_cast<int>(std::llround(p2));
        auto toBcd = [](int v) -> int { return ((v / 10) << 4) | (v % 10); };
        const int hrBcd = toBcd(hour);
        const int minBcd = toBcd(minute);
        const double driftSecPerDay = 86400.0 * 20e-6; // typical 20 ppm 32.768 kHz crystal
        res.metrics["i2cAddr7Bit"] = 0x68;
        res.metrics["hourRegBcd"] = static_cast<double>(hrBcd);
        res.metrics["minuteRegBcd"] = static_cast<double>(minBcd);
        res.metrics["clockHaltBit"] = 0.0;
        res.metrics["xtalHz"] = 32768.0;
        res.metrics["driftSecPerDay"] = driftSecPerDay;
        res.summary = "DS1307 I2C 0x68 BCD real-time clock register model";
        res.ok = true;
        return res;
    }
    if (kind == "xbee_rf") {
        // XBee IEEE 802.15.4 API frame (0x7E, len16, frameType 0x01, checksum = 0xFF - sum) (BOM §8.5/§9 P3)
        if (p1 < 0.0 || p1 > 65535.0) {
            res.error = "Direccion destino XBee fuera de rango 16 bits [0..65535]";
            return res;
        }
        const std::uint16_t dstAddr = static_cast<std::uint16_t>(p1 > 0.0 ? std::llround(p1) : 0x1234);
        const double distM = std::max(1.0, (p2 > 0.0) ? p2 : 25.0);
        const std::array<std::uint8_t, 7> payload = {
            0x01, 0x01,
            static_cast<std::uint8_t>((dstAddr >> 8) & 0xFFu),
            static_cast<std::uint8_t>(dstAddr & 0xFFu),
            0x00, 0x54, 0x45 // "TE"
        };
        unsigned sum = 0;
        for (std::uint8_t b : payload) sum += b;
        const std::uint8_t csum = static_cast<std::uint8_t>(0xFFu - (sum & 0xFFu));
        const double fsplDb = 20.0 * std::log10(distM) + 20.0 * std::log10(2.405e9) - 147.55;
        const double rssiDbm = 0.0 - fsplDb; // 1 mW (0 dBm) S1 TX
        res.metrics["delimiter"] = 0x7E;
        res.metrics["frameLength"] = static_cast<double>(payload.size());
        res.metrics["apiChecksum"] = static_cast<double>(csum);
        res.metrics["checksumValid"] = (((sum + csum) & 0xFFu) == 0xFFu) ? 1.0 : 0.0;
        res.metrics["rssiDbm"] = rssiDbm;
        res.metrics["linkMarginDb"] = rssiDbm - (-92.0);
        res.summary = "XBee IEEE 802.15.4 API frame checksum & 2.4 GHz link budget";
        res.ok = true;
        return res;
    }
    if (kind == "flame_flex_vib") {
        // Proteus data.zip sensor trio: p1=flexDeg (0..90), p2=flameIrMwCm2 (BOM §3.4/§8.5)
        const double bendDeg = std::clamp(p1, 0.0, 120.0);
        const double irFlux = std::max(0.0, p2);
        const double rFlexOhm = 25000.0 + (75000.0 / 90.0) * bendDeg;
        const double vFlexOut = 5.0 * (rFlexOhm / (rFlexOhm + 47000.0));
        const bool flameDetected = (irFlux >= 0.5);
        res.metrics["flexAngleDeg"] = bendDeg;
        res.metrics["flexResistanceOhm"] = rFlexOhm;
        res.metrics["flexDividerV"] = vFlexOut;
        res.metrics["flameIrMwCm2"] = irFlux;
        res.metrics["flameTriggered"] = flameDetected ? 1.0 : 0.0;
        res.metrics["vibPiezoThresholdV"] = 1.2;
        res.summary = "Proteus data.zip flame / flex / vibration sensor module suite";
        res.ok = true;
        return res;
    }
    res.error = "Sensor desconocido (use hx711, gps_nmea, mq_gas, ph_nernst, lidar_uart, mpx5050dp, hc05_bt, rc522_rfid, ds1307_rtc, xbee_rf o flame_flex_vib)";
    return res;
}

std::string sensorSuiteToJson(const SensorSuiteResult& r) {
    using namespace curriculum::detail;
    std::ostringstream os;
    os << "{\"schema\":\"tec.sensor-suite/1.0\",\"ok\":" << boolean(r.ok)
       << ",\"error\":" << q(r.error) << ",\"sensorKind\":" << q(r.sensorKind)
       << ",\"summary\":" << q(r.summary) << ",\"metrics\":{";
    bool first = true;
    for (const auto& [k, v] : r.metrics) {
        if (!first) os << ',';
        first = false;
        os << q(k) << ':' << num(v);
    }
    os << "}}";
    return os.str();
}

RobotArm6DofResult solveRobotArm6Dof(const std::array<double, 6>& jointDeg, bool solveIk,
                                     const std::array<double, 3>& targetMm) {
    RobotArm6DofResult res;
    // Standard 6-DOF industrial PUMA-class DH parameters (mm, rad)
    constexpr std::array<double, 6> dMm = {160.0, 0.0, 0.0, 220.0, 0.0, 70.0};
    constexpr std::array<double, 6> aMm = {0.0, 250.0, 35.0, 0.0, 0.0, 0.0};
    constexpr std::array<double, 6> alphaRad = {
        std::numbers::pi * 0.5, 0.0, std::numbers::pi * 0.5,
        -std::numbers::pi * 0.5, std::numbers::pi * 0.5, 0.0
    };

    auto fk = [&](const std::array<double, 6>& qDeg) -> std::array<std::array<double, 4>, 4> {
        std::array<std::array<double, 4>, 4> T = {{
            {1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}
        }};
        for (int i = 0; i < 6; ++i) {
            const double th = qDeg[static_cast<std::size_t>(i)] * std::numbers::pi / 180.0;
            const double ct = std::cos(th), st = std::sin(th);
            const double ca = std::cos(alphaRad[static_cast<std::size_t>(i)]);
            const double sa = std::sin(alphaRad[static_cast<std::size_t>(i)]);
            const double ai = aMm[static_cast<std::size_t>(i)];
            const double di = dMm[static_cast<std::size_t>(i)];
            const std::array<std::array<double, 4>, 4> A = {{
                {ct, -st * ca, st * sa, ai * ct},
                {st, ct * ca, -ct * sa, ai * st},
                {0.0, sa, ca, di},
                {0.0, 0.0, 0.0, 1.0}
            }};
            std::array<std::array<double, 4>, 4> Tn{};
            for (int r = 0; r < 4; ++r) {
                for (int c = 0; c < 4; ++c) {
                    double s = 0.0;
                    for (int k = 0; k < 4; ++k) s += T[r][k] * A[k][c];
                    Tn[r][c] = s;
                }
            }
            T = Tn;
        }
        return T;
    };

    std::array<double, 6> q = jointDeg;
    res.targetMm = targetMm;
    if (solveIk) {
        // Damped Least-Squares (Levenberg-Marquardt) position IK over 6 joints
        const double epsDeg = 1e-3;
        const double lambda2 = 25.0;
        for (int it = 0; it < 120; ++it) {
            const auto Tcur = fk(q);
            const std::array<double, 3> err = {
                targetMm[0] - Tcur[0][3], targetMm[1] - Tcur[1][3], targetMm[2] - Tcur[2][3]
            };
            const double normE = std::sqrt(err[0] * err[0] + err[1] * err[1] + err[2] * err[2]);
            res.ikIterations = it;
            res.posErrorMm = normE;
            if (normE < 0.05) { res.ikSolved = true; break; }

            // 3x6 numerical Jacobian
            std::array<std::array<double, 6>, 3> J{};
            for (int j = 0; j < 6; ++j) {
                auto qp = q;
                qp[static_cast<std::size_t>(j)] += epsDeg;
                const auto Tp = fk(qp);
                J[0][static_cast<std::size_t>(j)] = (Tp[0][3] - Tcur[0][3]) / epsDeg;
                J[1][static_cast<std::size_t>(j)] = (Tp[1][3] - Tcur[1][3]) / epsDeg;
                J[2][static_cast<std::size_t>(j)] = (Tp[2][3] - Tcur[2][3]) / epsDeg;
            }
            // Solve 3x3 (J*J^T + lambda^2*I) * y = err
            double M[3][4] = {};
            for (int r = 0; r < 3; ++r) {
                for (int c = 0; c < 3; ++c) {
                    double s = (r == c) ? lambda2 : 0.0;
                    for (int j = 0; j < 6; ++j) s += J[r][j] * J[c][j];
                    M[r][c] = s;
                }
                M[r][3] = err[r];
            }
            for (int p = 0; p < 3; ++p) {
                int piv = p;
                for (int r = p + 1; r < 3; ++r) if (std::fabs(M[r][p]) > std::fabs(M[piv][p])) piv = r;
                if (piv != p) for (int c = p; c < 4; ++c) std::swap(M[p][c], M[piv][c]);
                if (std::fabs(M[p][p]) < 1e-18) break;
                for (int r = 0; r < 3; ++r) {
                    if (r == p) continue;
                    const double f = M[r][p] / M[p][p];
                    for (int c = p; c < 4; ++c) M[r][c] -= f * M[p][c];
                }
            }
            const std::array<double, 3> y = {M[0][3] / M[0][0], M[1][3] / M[1][1], M[2][3] / M[2][2]};
            for (int j = 0; j < 6; ++j) {
                const double dq = J[0][j] * y[0] + J[1][j] * y[1] + J[2][j] * y[2];
                q[static_cast<std::size_t>(j)] = std::clamp(q[static_cast<std::size_t>(j)] + std::clamp(dq, -12.0, 12.0), -175.0, 175.0);
            }
        }
    }

    res.jointDeg = q;
    res.transform = fk(q);
    res.endEffectorMm = {res.transform[0][3], res.transform[1][3], res.transform[2][3]};
    if (solveIk) {
        const double dx = targetMm[0] - res.endEffectorMm[0];
        const double dy = targetMm[1] - res.endEffectorMm[1];
        const double dz = targetMm[2] - res.endEffectorMm[2];
        res.posErrorMm = std::sqrt(dx * dx + dy * dy + dz * dz);
        res.ikSolved = res.posErrorMm < 0.5;
    }
    res.ok = true;
    return res;
}

std::string robotArm6DofToJson(const RobotArm6DofResult& r) {
    using namespace curriculum::detail;
    std::ostringstream os;
    os << "{\"schema\":\"tec.robot-6dof/1.0\",\"ok\":" << boolean(r.ok)
       << ",\"ikSolved\":" << boolean(r.ikSolved)
       << ",\"ikIterations\":" << r.ikIterations
       << ",\"posErrorMm\":" << num(r.posErrorMm)
       << ",\"endEffectorMm\":[" << num(r.endEffectorMm[0]) << "," << num(r.endEffectorMm[1]) << "," << num(r.endEffectorMm[2]) << "]"
       << ",\"jointDeg\":[" << num(r.jointDeg[0]) << "," << num(r.jointDeg[1]) << "," << num(r.jointDeg[2])
       << "," << num(r.jointDeg[3]) << "," << num(r.jointDeg[4]) << "," << num(r.jointDeg[5]) << "]}";
    return os.str();
}

DisplayPeripheralResult simulateDisplayPeripheral(const std::string& kind,
                                                  const std::vector<std::uint32_t>& commandsOrTimingsNs) {
    DisplayPeripheralResult res;
    res.kind = kind;
    if (kind == "ws2812b") {
        // WS2812B 24-bit GRB protocol decoder: T0H ~ 400ns (<600ns = 0), T1H ~ 800ns (>=600ns = 1), reset > 50000ns
        std::uint32_t shift = 0;
        int bits = 0;
        for (std::uint32_t ns : commandsOrTimingsNs) {
            if (ns >= 50000u) {
                bits = 0; shift = 0;
                continue;
            }
            const std::uint32_t bit = (ns >= 600u) ? 1u : 0u;
            shift = (shift << 1) | bit;
            if (++bits == 24) {
                const std::uint32_t g = (shift >> 16) & 0xFFu;
                const std::uint32_t r = (shift >> 8) & 0xFFu;
                const std::uint32_t b = shift & 0xFFu;
                res.rgbValues.push_back((r << 16) | (g << 8) | b);
                bits = 0; shift = 0;
            }
        }
        res.width = static_cast<int>(res.rgbValues.size());
        res.height = 1;
        res.pixelsWritten = static_cast<int>(res.rgbValues.size());
        res.summary = "WS2812B GRB pulse decoder";
        res.ok = !res.rgbValues.empty();
        if (!res.ok) res.error = "Se requieren al menos 24 pulsos de temporizacion WS2812B";
        return res;
    }
    if (kind == "ili9341") {
        // ILI9341 SPI framebuffer: tagged words (0x10000|cmd) for command, raw 16-bit RGB565 data for RAMWR (0x2C)
        res.width = 240; res.height = 320;
        int x0 = 0, x1 = 239, y0 = 0, y1 = 319;
        int cx = 0, cy = 0;
        std::uint8_t activeCmd = 0;
        std::vector<std::uint8_t> cmdArgs;
        for (std::uint32_t w : commandsOrTimingsNs) {
            if ((w & 0x10000u) != 0u) {
                activeCmd = static_cast<std::uint8_t>(w & 0xFFu);
                cmdArgs.clear();
                if (activeCmd == 0x2Cu) { cx = x0; cy = y0; }
                continue;
            }
            if (activeCmd == 0x2Au || activeCmd == 0x2Bu) {
                cmdArgs.push_back(static_cast<std::uint8_t>(w & 0xFFu));
                if (cmdArgs.size() == 4) {
                    const int s = (static_cast<int>(cmdArgs[0]) << 8) | cmdArgs[1];
                    const int e = (static_cast<int>(cmdArgs[2]) << 8) | cmdArgs[3];
                    if (activeCmd == 0x2Au) { x0 = std::clamp(s, 0, 239); x1 = std::clamp(e, x0, 239); }
                    else { y0 = std::clamp(s, 0, 319); y1 = std::clamp(e, y0, 319); }
                }
            } else if (activeCmd == 0x2Cu) {
                const std::uint16_t rgb565 = static_cast<std::uint16_t>(w & 0xFFFFu);
                const std::uint32_t r = ((rgb565 >> 11) & 0x1Fu) * 255u / 31u;
                const std::uint32_t g = ((rgb565 >> 5) & 0x3Fu) * 255u / 63u;
                const std::uint32_t b = (rgb565 & 0x1Fu) * 255u / 31u;
                res.rgbValues.push_back((r << 16) | (g << 8) | b);
                ++res.pixelsWritten;
                if (++cx > x1) { cx = x0; if (++cy > y1) cy = y0; }
            }
        }
        res.summary = "ILI9341 SPI RGB565 controller";
        res.ok = res.pixelsWritten > 0;
        if (!res.ok) res.error = "No se escribieron pixeles RAMWR (0x2C) en ILI9341";
        return res;
    }
    res.error = "Pantalla desconocida (use ws2812b o ili9341)";
    return res;
}

std::string displayPeripheralToJson(const DisplayPeripheralResult& r) {
    using namespace curriculum::detail;
    std::ostringstream os;
    os << "{\"schema\":\"tec.display-peripheral/1.0\",\"ok\":" << boolean(r.ok)
       << ",\"error\":" << q(r.error) << ",\"kind\":" << q(r.kind)
       << ",\"width\":" << r.width << ",\"height\":" << r.height
       << ",\"pixelsWritten\":" << r.pixelsWritten
       << ",\"rgbCount\":" << r.rgbValues.size()
       << ",\"summary\":" << q(r.summary) << "}";
    return os.str();
}

VirtualInstrumentResult simulateVirtualInstrument(const std::string& instrument, double p1, double p2, double p3) {
    VirtualInstrumentResult res;
    res.instrument = instrument;
    if (!allFinite({p1, p2, p3})) {
        res.error = "Parametro no finito para instrumento virtual";
        return res;
    }
    auto finalize = [&](const std::string& summary) -> VirtualInstrumentResult {
        for (const auto& [k, v] : res.measurements) {
            if (!std::isfinite(v)) {
                res.ok = false;
                res.error = "Medicion no finita fuera de rango fisico (" + k + ")";
                return res;
            }
        }
        res.summary = summary;
        res.ok = true;
        return res;
    };
    if (instrument == "nanovna") {
        // 2-port VNA sweep over series RL + shunt C load (p1=R_ohm, p2=L_nH, p3=fMaxMHz)
        const double z0 = 50.0;
        const double rLoad = std::clamp((p1 > 0.0) ? p1 : 75.0, 1e-3, 1e9);
        const double lH = std::clamp(p2 >= 0.0 ? p2 : 10.0, 0.0, 1e9) * 1e-9;
        const double fMaxHz = std::clamp(p3 > 1.0 ? p3 : 300.0, 10.0, 1500.0) * 1e6;
        double minRlDb = 1e9, maxVswr = 1.0;
        for (int k = 1; k <= 51; ++k) {
            const double f = fMaxHz * static_cast<double>(k) / 51.0;
            const std::complex<double> zl(rLoad, 2.0 * std::numbers::pi * f * lH);
            const std::complex<double> s11 = (zl - z0) / (zl + z0);
            const double mag = std::min(0.999999, std::abs(s11));
            const double rlDb = -20.0 * std::log10(std::max(1e-9, mag));
            const double vswr = (1.0 + mag) / (1.0 - mag);
            res.traceX.push_back(f * 1e-6);
            res.traceY.push_back(-rlDb);
            minRlDb = std::min(minRlDb, rlDb);
            maxVswr = std::max(maxVswr, vswr);
        }
        res.measurements["z0Ohm"] = z0;
        res.measurements["minReturnLossDb"] = minRlDb;
        res.measurements["maxVswr"] = maxVswr;
        res.measurements["points"] = static_cast<double>(res.traceX.size());
        return finalize("NanoVNA S11 sweep");
    }
    if (instrument == "smu_4q") {
        // 4-quadrant Source-Measure Unit with voltage source & compliance current clamp (p1=Vset, p2=Rload, p3=IcompA)
        const double vSet = p1;
        const double rLoad = std::max(1e-3, p2 > 0.0 ? p2 : 100.0);
        const double iComp = std::max(1e-6, p3 > 0.0 ? p3 : 0.05);
        const double iIdeal = vSet / rLoad;
        const bool clamped = std::fabs(iIdeal) > iComp;
        const double iMeas = clamped ? (iIdeal >= 0.0 ? iComp : -iComp) : iIdeal;
        const double vMeas = iMeas * rLoad;
        const int quad = (vMeas >= 0 && iMeas >= 0) ? 1 : (vMeas < 0 && iMeas >= 0) ? 2 : (vMeas < 0 && iMeas < 0) ? 3 : 4;
        res.measurements["vMeasuredV"] = vMeas;
        res.measurements["iMeasuredA"] = iMeas;
        res.measurements["powerW"] = vMeas * iMeas;
        res.measurements["complianceTripped"] = clamped ? 1.0 : 0.0;
        res.measurements["quadrant"] = static_cast<double>(quad);
        return finalize("4-Quadrant SMU sweep");
    }
    if (instrument == "saleae_8ch") {
        // 8-channel logic analyzer capture with sample rate (p1 MHz) and UART baud (p2)
        const double fsMHz = std::clamp(p1 > 0.0 ? p1 : 24.0, 1.0, 500.0);
        const double baud = std::clamp(p2 > 0.0 ? p2 : 115200.0, 300.0, 2000000.0);
        const double samplesPerBit = (fsMHz * 1e6) / baud;
        res.measurements["channels"] = 8.0;
        res.measurements["sampleRateMHz"] = fsMHz;
        res.measurements["samplesPerBit"] = samplesPerBit;
        res.measurements["oversamplingAdequate"] = (samplesPerBit >= 8.0) ? 1.0 : 0.0;
        res.summary = "Saleae 8-channel logic analyzer timing";
        res.ok = true;
        return res;
    }
    if (instrument == "tinysa") {
        // tinySA spectrum sweep with RBW selectivity (p1=fCenterMHz, p2=spanMHz, p3=rbwKHz)
        const double fCenter = (p1 > 0.0) ? p1 : 100.0;
        const double span = std::clamp(p2 > 0.0 ? p2 : 20.0, 0.1, 800.0);
        const double rbwKHz = std::clamp(p3 > 0.0 ? p3 : 100.0, 1.0, 1000.0);
        const double noiseFloorDbm = -174.0 + 10.0 * std::log10(rbwKHz * 1e3) + 12.0; // NF=12dB
        for (int k = 0; k <= 40; ++k) {
            const double f = (fCenter - 0.5 * span) + span * static_cast<double>(k) / 40.0;
            const double df = (f - fCenter) * 1e3 / rbwKHz;
            const double toneDbm = -10.0 - 12.0 * df * df;
            res.traceX.push_back(f);
            res.traceY.push_back(std::max(noiseFloorDbm, toneDbm));
        }
        res.measurements["centerMHz"] = fCenter;
        res.measurements["rbwKHz"] = rbwKHz;
        res.measurements["danlDbm"] = noiseFloorDbm;
        res.measurements["peakDbm"] = -10.0;
        res.summary = "tinySA spectrum sweep";
        res.ok = true;
        return res;
    }
    if (instrument == "lcr_meter") {
        // 4-wire Kelvin LCR bridge: p1=R_series(Ohm), p2=X_val(>0: L_uH, <0: C_nF), p3=fHz
        const double rSer = std::max(1e-4, p1 > 0.0 ? p1 : 2.0);
        const double fHz = std::clamp(p3 > 0.0 ? p3 : 1000.0, 10.0, 1e6);
        const double w = 2.0 * std::numbers::pi * fHz;
        const double xOhm = (p2 >= 0.0) ? (w * (p2 > 0.0 ? p2 : 100.0) * 1e-6)
                                        : (-1.0 / (w * std::max(1e-12, (-p2) * 1e-9)));
        const double zMag = std::hypot(rSer, xOhm);
        const double phaseDeg = std::atan2(xOhm, rSer) * 180.0 / std::numbers::pi;
        const double qFactor = std::fabs(xOhm) / rSer;
        const double dFactor = (qFactor > 1e-12) ? (1.0 / qFactor) : 0.0;
        res.measurements["freqHz"] = fHz;
        res.measurements["esrOhm"] = rSer;
        res.measurements["reactanceOhm"] = xOhm;
        res.measurements["zMagOhm"] = zMag;
        res.measurements["phaseDeg"] = phaseDeg;
        res.measurements["qualityFactorQ"] = qFactor;
        res.measurements["dissipationD"] = dFactor;
        res.summary = "4-wire LCR meter impedance bridge";
        res.ok = true;
        return res;
    }
    if (instrument == "analog_dmm") {
        // d'Arsonval analog multimeter (20 kOhm/V DC sensitivity): p1=vThevenin, p2=rSourceOhm, p3=rangeV
        const double vTh = (p1 != 0.0) ? p1 : 5.0;
        const double rSrc = std::max(0.0, p2 > 0.0 ? p2 : 10000.0);
        const double rangeV = std::max(0.1, p3 > 0.0 ? p3 : 10.0);
        const double rMeter = 20000.0 * rangeV;
        const double vLoaded = vTh * (rMeter / (rMeter + rSrc));
        const double loadingErrPct = (std::fabs(vTh) > 1e-12) ? ((vLoaded - vTh) / vTh * 100.0) : 0.0;
        const double deflectionDeg = std::clamp(std::fabs(vLoaded) / rangeV, 0.0, 1.0) * 90.0;
        res.measurements["meterInputOhm"] = rMeter;
        res.measurements["vIndicatedV"] = vLoaded;
        res.measurements["loadingErrorPct"] = loadingErrPct;
        res.measurements["needleDeflectionDeg"] = deflectionDeg;
        res.measurements["parallaxDegPerCm"] = 1.8;
        res.summary = "Analog d'Arsonval multimeter with finite Ohm/V loading";
        res.ok = true;
        return res;
    }
    if (instrument == "analog_scope_crt") {
        // Analog CRT oscilloscope: p1=vPeakV, p2=freqMHz, p3=bwMHz (20 MHz default)
        const double vPk = (p1 > 0.0) ? p1 : 2.0;
        const double fMHz = std::max(1e-6, p2 > 0.0 ? p2 : 10.0);
        const double bwMHz = std::clamp(p3 > 0.0 ? p3 : 20.0, 1.0, 500.0);
        const double atten = 1.0 / std::sqrt(1.0 + (fMHz / bwMHz) * (fMHz / bwMHz));
        const double vDisp = vPk * atten;
        const double riseNs = 350.0 / bwMHz; // 0.35 / BW
        const double tauPhosphorMs = 35.0;   // P31 medium-short persistence
        for (int k = 0; k <= 20; ++k) {
            const double tMs = 5.0 * static_cast<double>(k);
            res.traceX.push_back(tMs);
            res.traceY.push_back(std::exp(-tMs / tauPhosphorMs));
        }
        res.measurements["vDisplayedPeakV"] = vDisp;
        res.measurements["bandwidthAttenDb"] = 20.0 * std::log10(std::max(1e-9, atten));
        res.measurements["intrinsicRiseTimeNs"] = riseNs;
        res.measurements["phosphorTauMs"] = tauPhosphorMs;
        res.summary = "Analog CRT oscilloscope deflection & persistence model";
        res.ok = true;
        return res;
    }
    if (instrument == "mso_mixed") {
        // Mixed-Signal Oscilloscope (analog + 8 digital channels): p1=vLogicHi, p2=vThresh, p3=clockMHz
        const double vHi = std::max(0.5, p1 > 0.0 ? p1 : 3.3);
        const double vTh = (p2 > 0.0) ? p2 : (0.5 * vHi);
        const double fClkMHz = std::clamp(p3 > 0.0 ? p3 : 25.0, 0.1, 200.0);
        const double fsDigitalMHz = 500.0;
        const double timingResNs = 1000.0 / fsDigitalMHz;
        const double noiseMarginV = std::min(vHi - vTh, vTh);
        res.measurements["analogChannels"] = 2.0;
        res.measurements["digitalChannels"] = 8.0;
        res.measurements["thresholdV"] = vTh;
        res.measurements["noiseMarginV"] = noiseMarginV;
        res.measurements["digitalTimingResNs"] = timingResNs;
        res.measurements["samplesPerClock"] = fsDigitalMHz / fClkMHz;
        res.summary = "Mixed-Signal Oscilloscope analog+digital capture timing";
        res.ok = true;
        return res;
    }
    if (instrument == "awg_arb") {
        // Arbitrary Waveform Generator (14-bit DAC): p1=fOutKHz, p2=vppV, p3=fsMHz
        const double fOutHz = std::max(1.0, (p1 > 0.0 ? p1 : 10.0) * 1e3);
        const double vpp = std::clamp(p2 > 0.0 ? p2 : 4.0, 0.01, 20.0);
        const double fsHz = std::clamp((p3 > 0.0 ? p3 : 125.0) * 1e6, 1e5, 1e9);
        constexpr int dacBits = 14;
        const double sqnrDb = 6.02 * dacBits + 1.76;
        const double lsbMv = (vpp * 1e3) / static_cast<double>(1 << dacBits);
        for (int k = 0; k < 32; ++k) {
            const double ph = 2.0 * std::numbers::pi * static_cast<double>(k) / 32.0;
            const double y = 0.5 * vpp * (std::sin(ph) + 0.25 * std::sin(3.0 * ph));
            res.traceX.push_back(static_cast<double>(k) / (32.0 * fOutHz));
            res.traceY.push_back(y);
        }
        res.measurements["dacBits"] = static_cast<double>(dacBits);
        res.measurements["sqnrDb"] = sqnrDb;
        res.measurements["lsbMv"] = lsbMv;
        res.measurements["oversampleRatio"] = fsHz / fOutHz;
        res.measurements["vpp50OhmLoadedV"] = 0.5 * vpp;
        res.summary = "Arbitrary Waveform Generator 14-bit LUT synthesis";
        res.ok = true;
        return res;
    }
    if (instrument == "pattern_gen") {
        // Digital Pattern Generator (PRBS-7 maximal-length LFSR): p1=bitRateMbps, p2=lengthBits
        const double rateMbps = std::clamp(p1 > 0.0 ? p1 : 10.0, 0.001, 200.0);
        const int nBits = std::clamp(static_cast<int>(std::lround(p2 > 0.0 ? p2 : 127.0)), 7, 1024);
        std::uint8_t lfsr = 0x7Fu;
        int ones = 0;
        for (int i = 0; i < nBits; ++i) {
            const int bit = lfsr & 1u;
            ones += bit;
            if (i < 32) {
                res.traceX.push_back(static_cast<double>(i) * (1000.0 / rateMbps));
                res.traceY.push_back(static_cast<double>(bit));
            }
            const std::uint8_t fb = static_cast<std::uint8_t>(((lfsr >> 6) ^ (lfsr >> 5)) & 1u);
            lfsr = static_cast<std::uint8_t>(((lfsr << 1) | fb) & 0x7Fu);
        }
        res.measurements["bitRateMbps"] = rateMbps;
        res.measurements["bitPeriodNs"] = 1000.0 / rateMbps;
        res.measurements["generatedBits"] = static_cast<double>(nBits);
        res.measurements["onesCount"] = static_cast<double>(ones);
        res.measurements["zerosCount"] = static_cast<double>(nBits - ones);
        res.summary = "Digital PRBS-7 pattern generator";
        res.ok = true;
        return res;
    }
    if (instrument == "electronic_load") {
        // Programmable DC Electronic Load: p1=mode(0=CC,1=CV,2=CR,3=CP), p2=setpoint, p3=vSourceV
        if (!std::isfinite(p1) || !std::isfinite(p2) || !std::isfinite(p3)) {
            res.error = "Electronic load: finite inputs required";
            return res;
        }
        const int mode = static_cast<int>(std::lround(std::clamp(p1, 0.0, 3.0)));
        const double sp = std::max(1e-4, p2 > 0.0 ? p2 : (mode == 0 ? 2.0 : mode == 1 ? 5.0 : mode == 2 ? 10.0 : 25.0));
        const double vSrc = std::max(0.1, p3 > 0.0 ? p3 : 12.0);
        constexpr double rSrcInt = 0.05;
        constexpr double pMaxW = 150.0;
        double iLoad = 0.0, vTerm = vSrc;
        if (mode == 0) { // Constant Current
            // A passive sink cannot draw more than the source short-circuit current.
            constexpr double conductanceS = 1.0 / rSrcInt;
            if (vSrc < (std::numeric_limits<double>::max)() / conductanceS && sp > vSrc * conductanceS) {
                res.error = "CC setpoint exceeds source short-circuit current";
                return res;
            }
            iLoad = sp;
            vTerm = std::max(0.0, vSrc - iLoad * rSrcInt);
        } else if (mode == 1) { // Constant Voltage clamp
            vTerm = std::min(vSrc, sp);
            iLoad = std::max(0.0, (vSrc - vTerm) / rSrcInt);
        } else if (mode == 2) { // Constant Resistance
            iLoad = vSrc / (sp + rSrcInt);
            vTerm = iLoad * sp;
        } else { // Constant Power
            // Vt^2 - Vs*Vt + Rs*P = 0. Above Vs^2/(4*Rs), neither root is real.
            // Preserve the high-voltage branch. Normalize before squaring very large Vs.
            constexpr double factor = 4.0 * rSrcInt;
            double relativePower;
            if (vSrc < std::sqrt((std::numeric_limits<double>::max)() * factor)) {
                const double peakW = (vSrc * vSrc) / factor;
                // Decimal pairs such as (3.3 V, 54.45 W) round to opposite sides of
                // the double root. Collapse only the multiplication/division roundoff.
                if (std::fabs(sp - peakW) <= 2.0 * std::numeric_limits<double>::epsilon() * peakW) {
                    relativePower = 1.0;
                } else if (sp > peakW) {
                    res.error = "CP setpoint exceeds maximum available source power";
                    return res;
                } else {
                    relativePower = sp / peakW;
                }
            } else {
                relativePower = ((sp * factor) / vSrc) / vSrc;
            }
            vTerm = vSrc * (0.5 + 0.5 * std::sqrt(std::max(0.0, 1.0 - relativePower)));
            iLoad = sp / vTerm;
        }
        const double pDiss = vTerm * iLoad;
        if (!std::isfinite(vTerm) || !std::isfinite(iLoad) || !std::isfinite(pDiss) ||
            (mode == 3 && (iLoad == 0.0 || pDiss == 0.0))) {
            res.error = "Electronic load: operating point exceeds numeric range";
            return res;
        }
        const bool oppTripped = pDiss > pMaxW;
        const double rEquivalent = (iLoad > 1e-9) ? (vTerm / iLoad) : 1e9;
        if (!std::isfinite(rEquivalent)) {
            res.error = "Electronic load: equivalent resistance exceeds numeric range";
            return res;
        }
        res.measurements["mode"] = static_cast<double>(mode);
        res.measurements["vTerminalV"] = vTerm;
        res.measurements["iLoadA"] = iLoad;
        res.measurements["powerW"] = pDiss;
        res.measurements["rEquivalentOhm"] = rEquivalent;
        res.measurements["oppTripped"] = oppTripped ? 1.0 : 0.0;
        return finalize("Programmable DC electronic load (CC/CV/CR/CP)");
    }
    if (instrument == "electrometer") {
        // High-impedance triaxial electrometer (R_in = 2e14 Ohm): p1=vSourceV, p2=rSourceGOhm, p3=iLeakFa
        const double vSrc = (p1 != 0.0) ? p1 : 1.0;
        const double rSrcOhm = std::max(1.0, (p2 > 0.0 ? p2 : 100.0) * 1e9);
        const double iBiasA = (p3 > 0.0 ? p3 : 20.0) * 1e-15;
        constexpr double rInOhm = 2e14;
        // Overflow-safe parallel resistance and voltage divider for arbitrarily large rSrcOhm
        const double rPar = rInOhm / (1.0 + rInOhm / rSrcOhm);
        const double vMeas = (vSrc / (1.0 + rSrcOhm / rInOhm)) + iBiasA * rPar;
        res.measurements["inputResistanceOhm"] = rInOhm;
        res.measurements["inputBiasCurrentA"] = iBiasA;
        res.measurements["vMeasuredV"] = vMeas;
        res.measurements["loadingErrorPct"] = (vMeas - vSrc) / vSrc * 100.0;
        return finalize("Triaxial guard-ring electrometer model");
    }
    if (instrument == "picoammeter") {
        // Feedback transimpedance picoammeter: p1=iInputPa, p2=rFeedbackGOhm
        const double iInA = (p1 != 0.0 ? p1 : 50.0) * 1e-12;
        const double rFbOhm = std::max(1e6, (p2 > 0.0 ? p2 : 10.0) * 1e9);
        constexpr double aol = 1e6;
        const double vOut = -iInA * rFbOhm;
        const double vBurdenUv = std::fabs(vOut / aol) * 1e6;
        constexpr double kB = 1.380649e-23;
        const double iNoiseFaRtHz = std::sqrt(4.0 * kB * 298.15 / rFbOhm) * 1e15;
        res.measurements["iMeasuredPa"] = iInA * 1e12;
        res.measurements["vTiaOutV"] = vOut;
        res.measurements["burdenVoltageUv"] = vBurdenUv;
        res.measurements["johnsonNoiseFaPerRtHz"] = iNoiseFaRtHz;
        return finalize("Feedback transimpedance picoammeter");
    }
    if (instrument == "megohmmeter") {
        // Insulation resistance tester (IEEE 43): p1=testV(250|500|1000), p2=r1MinMOhm, p3=r10MinMOhm
        const double vTest = std::clamp(p1 > 0.0 ? p1 : 500.0, 50.0, 5000.0);
        const double r1m = std::max(0.01, p2 > 0.0 ? p2 : 250.0);
        const double r10m = std::max(0.01, p3 > 0.0 ? p3 : 600.0);
        const double pi = r10m / r1m;
        const double iLeakUa = vTest / r1m; // V / MOhm = uA
        res.measurements["testVoltageV"] = vTest;
        res.measurements["r1MinMOhm"] = r1m;
        res.measurements["r10MinMOhm"] = r10m;
        res.measurements["polarizationIndex"] = pi;
        res.measurements["leakageCurrentUa"] = iLeakUa;
        res.measurements["ieee43Pass"] = (pi >= 2.0 && r1m >= 100.0) ? 1.0 : 0.0;
        return finalize("Insulation resistance megohmmeter (IEEE 43 PI)");
    }
    if (instrument == "otdr") {
        // Optical Time-Domain Reflectometer (1550 nm SMF): p1=fiberKm, p2=spliceAtKm, p3=spliceLossDb
        const double lenKm = std::clamp(p1 > 0.0 ? p1 : 10.0, 0.2, 120.0);
        const double spliceKm = std::clamp(p2 > 0.0 ? p2 : 4.0, 0.1, lenKm - 0.05);
        const double spliceDb = std::clamp(p3 >= 0.0 ? p3 : 0.35, 0.0, 10.0);
        constexpr double nEff = 1.4682;
        constexpr double attenDbKm = 0.22;
        const double rttUs = (2.0 * nEff * lenKm * 1000.0 / kC0) * 1e6;
        const double totalLossDb = lenKm * attenDbKm + spliceDb;
        for (int k = 0; k <= 20; ++k) {
            const double z = lenKm * static_cast<double>(k) / 20.0;
            const double loss = z * attenDbKm + (z >= spliceKm ? spliceDb : 0.0);
            res.traceX.push_back(z);
            res.traceY.push_back(-loss);
        }
        res.measurements["fiberLengthKm"] = lenKm;
        res.measurements["roundTripUs"] = rttUs;
        res.measurements["attenDbPerKm"] = attenDbKm;
        res.measurements["spliceLossDb"] = spliceDb;
        res.measurements["totalLinkLossDb"] = totalLossDb;
        res.summary = "1550 nm single-mode fiber OTDR trace";
        res.ok = true;
        return res;
    }
    if (instrument == "component_tester") {
        // Automated 3-terminal LCR/Semiconductor identifier: p1=type(0:R,1:C,2:L,3:Diode,4:BJT,5:MOSFET), p2=primaryVal
        const int type = std::clamp(static_cast<int>(std::lround(p1)), 0, 5);
        const double val = (p2 > 0.0) ? p2 : (type == 0 ? 4700.0 : type == 1 ? 100e-6 : type == 2 ? 1e-3 : type == 3 ? 0.68 : type == 4 ? 180.0 : 2.1);
        res.measurements["detectedClass"] = static_cast<double>(type);
        res.measurements["measuredPrimary"] = val;
        res.measurements["pinCount"] = (type <= 3) ? 2.0 : 3.0;
        if (type == 1) res.measurements["esrOhm"] = 0.15 + 5e-5 / std::max(1e-9, val);
        if (type == 3) res.measurements["junctionCapPf"] = 18.0;
        if (type == 4) { res.measurements["hFE"] = val; res.measurements["vbeMv"] = 665.0; }
        if (type == 5) { res.measurements["vthV"] = val; res.measurements["cissPf"] = 420.0; }
        res.summary = "Automated 3-pin component identifier";
        res.ok = true;
        return res;
    }
    if (instrument == "bench_profile") {
        // Parametric educational bench specifications for S11 commercial instrument families
        // Explicitly marks referenceParityVerified=0 (no proprietary firmware/hardware calibration claimed)
        const int id = std::clamp(static_cast<int>(std::lround(p1 > 0.0 ? p1 : 1.0)), 1, 8);
        double bwMHz = 200.0, fsMSaS = 2000.0, adcBits = 8.0, channels = 2.0, rInOhm = 1e6, cInPf = 14.0, dmmDigits = 0.0;
        const char* name = "GW Instek GDS-1000B family";
        switch (id) {
            case 1: name = "GW Instek GDS-1000B family"; bwMHz = 200.0; fsMSaS = 1000.0; adcBits = 8.0; channels = 2.0; cInPf = 14.0; break;
            case 2: name = "Rigol DS1054Z profile"; bwMHz = 50.0; fsMSaS = 1000.0; adcBits = 8.0; channels = 4.0; cInPf = 15.0; break;
            case 3: name = "Siglent SDS1104X-E profile"; bwMHz = 100.0; fsMSaS = 1000.0; adcBits = 8.0; channels = 4.0; cInPf = 15.0; break;
            case 4: name = "Tektronix TBS/TDS profile"; bwMHz = 100.0; fsMSaS = 1000.0; adcBits = 8.0; channels = 2.0; cInPf = 13.0; break;
            case 5: name = "Keysight InfiniiVision profile"; bwMHz = 200.0; fsMSaS = 2000.0; adcBits = 8.0; channels = 4.0; cInPf = 14.0; break;
            case 6: name = "Fluke 87V / 117 DMM profile"; bwMHz = 0.02; fsMSaS = 0.004; adcBits = 16.0; channels = 1.0; rInOhm = 1e7; cInPf = 100.0; dmmDigits = 4.5; break;
            case 7: name = "Keysight 34461A 6.5-digit DMM profile"; bwMHz = 0.3; fsMSaS = 0.001; adcBits = 22.0; channels = 1.0; rInOhm = 1e7; cInPf = 100.0; dmmDigits = 6.5; break;
            case 8: name = "Analog Discovery 2/3 USB lab profile"; bwMHz = 30.0; fsMSaS = 100.0; adcBits = 14.0; channels = 2.0; rInOhm = 1e6; cInPf = 24.0; break;
        }
        res.measurements["profileId"] = static_cast<double>(id);
        res.measurements["bandwidthMHz"] = bwMHz;
        res.measurements["sampleRateMSaS"] = fsMSaS;
        res.measurements["adcBits"] = adcBits;
        res.measurements["channels"] = channels;
        res.measurements["inputResistanceOhm"] = rInOhm;
        res.measurements["inputCapacitancePf"] = cInPf;
        res.measurements["dmmDigits"] = dmmDigits;
        res.measurements["referenceParityVerified"] = 0.0;
        res.summary = std::string(name) + " (parametric educational model, not firmware parity)";
        res.ok = true;
        return res;
    }
    if (instrument == "galvanometer") {
        // Moving-coil D'Arsonval Galvanometer coupled into a real MNA Wheatstone Bridge (BOM §4.2/§9 P1/line 619).
        // p1 = Rx unknown resistance (Ohm, balanced at 1000 Ohm when R1=R2=R3=1000 Ohm)
        // p2 = Galvanometer coil resistance Rg (Ohm, default 100 Ohm)
        // p3 = Full-scale deflection current Ifs (uA, default 50 uA)
        if (p1 < 0.0 || p2 < 0.0 || p3 < 0.0) {
            res.error = "Parametros negativos no permitidos para galvanometro";
            return res;
        }
        const double rx = (p1 > 0.0) ? p1 : 1010.0;
        const double rg = (p2 > 0.0) ? p2 : 100.0;
        const double ifsUa = (p3 > 0.0) ? p3 : 50.0;
        const double ifsA = ifsUa * 1e-6;
        constexpr double vExc = 5.0;
        constexpr double r1 = 1000.0, r2 = 1000.0, r3 = 1000.0;

        // Solve exact Wheatstone bridge with real galvanometer coil loading via MNA solveDC()
        auto mkR = [](const char* id, const char* a, const char* b, double R) {
            lab::Element e; e.id = id; e.kind = lab::Element::Kind::Resistor; e.a = a; e.b = b; e.R = R; return e;
        };
        lab::Element vsrc;
        vsrc.id = "Vexc"; vsrc.kind = lab::Element::Kind::VSource; vsrc.a = "vcc"; vsrc.b = "0";
        vsrc.source.type = lab::SourceDesc::Type::Dc; vsrc.source.value = vExc;
        const std::vector<lab::Element> els = {
            vsrc,
            mkR("R1", "vcc", "va", r1),
            mkR("R2", "va", "0", r2),
            mkR("R3", "vcc", "vb", r3),
            mkR("Rx", "vb", "0", rx),
            mkR("Rg", "va", "vb", rg),
        };
        const auto sol = lab::solveDC(els);
        if (!sol.ok) {
            res.error = "Fallo solucion MNA del puente de Wheatstone con galvanometro";
            return res;
        }
        const double vBridge = sol.V("va") - sol.V("vb");
        const double igA = sol.currents.count("Rg") ? sol.currents.at("Rg") : (vBridge / rg);
        const double deflectionNorm = std::clamp(igA / ifsA, -1.0, 1.0);
        const bool pegged = std::fabs(igA) > ifsA;
        // Ayrton shunt for 10 mA full-scale ammeter & multiplier resistor for 10 V voltmeter
        const double rShunt10mA = (ifsA * rg) / std::max(1e-9, 0.010 - ifsA);
        const double rMult10V = (10.0 / ifsA) - rg;
        res.measurements["rxOhm"] = rx;
        res.measurements["rBalanceOhm"] = r3 * (r2 / r1);
        res.measurements["coilRgOhm"] = rg;
        res.measurements["ifsMicroA"] = ifsUa;
        res.measurements["galvCurrentMicroA"] = igA * 1e6;
        res.measurements["bridgeDeltaV"] = vBridge;
        res.measurements["deflectionNormalized"] = deflectionNorm;
        res.measurements["nullBalanced"] = (std::fabs(igA) < 1e-9) ? 1.0 : 0.0;
        res.measurements["peggedOverload"] = pegged ? 1.0 : 0.0;
        res.measurements["shunt10mAOhm"] = rShunt10mA;
        res.measurements["multiplier10VOhm"] = rMult10V;
        return finalize("D'Arsonval moving-coil galvanometer coupled via MNA Wheatstone bridge");
    }
    if (instrument == "aneng_sz08" || instrument == "aneng_sz02") {
        // Handheld DMMs cited explicitly in TEC BOM (§5, §8.5, §9 P1, §10.4):
        //   ANENG SZ08: 1,999 counts, 10 MOhm input, average-responding AC (1.1107 * mean|v|)
        //   ANENG SZ02: 9,999 counts, 10 MOhm input, True-RMS AC
        // p1 = source RMS/DC voltage (V), p2 = source impedance (Ohm), p3 = mode (0=DCV, 1=AC sine, 2=AC square)
        if (p2 < 0.0) {
            res.error = "Impedancia de fuente negativa no permitida para DMM";
            return res;
        }
        if (p3 < -0.5 || p3 > 2.5) {
            res.error = "Modo de medicion DMM fuera de rango [0=DCV, 1=AC seno, 2=AC cuadrada]";
            return res;
        }
        const bool isSz02 = (instrument == "aneng_sz02");
        const int maxCounts = isSz02 ? 9999 : 1999;
        const double rIn = 10e6; // 10 MOhm input impedance
        const double vSrc = p1;
        const double rSrc = p2;
        const int mode = std::clamp(static_cast<int>(std::llround(p3)), 0, 2);
        const double vLoaded = vSrc * (rIn / (rIn + rSrc));
        // For square wave of amplitude A: True RMS = A, average-responding reads (pi/(2*sqrt(2)))*A = 1.11072*A
        const double formFactorErr = (!isSz02 && mode == 2) ? (std::numbers::pi / (2.0 * std::sqrt(2.0))) : 1.0;
        const double vRaw = (mode == 0) ? vLoaded : (std::fabs(vLoaded) * formFactorErr);
        const double limitV = (mode == 0) ? 1000.0 : 750.0;
        const bool overload = (std::fabs(vRaw) > limitV);
        // Select lowest auto-range that fits
        double fullScale = isSz02 ? 9.999 : 1.999;
        if (std::fabs(vRaw) > fullScale) fullScale *= 10.0;
        if (std::fabs(vRaw) > fullScale) fullScale *= 10.0;
        if (std::fabs(vRaw) > fullScale) fullScale *= 10.0;
        const double lsb = (fullScale + (isSz02 ? 0.001 : 0.001) * (fullScale / (isSz02 ? 9.999 : 1.999))) / static_cast<double>(maxCounts + 1);
        const double vQuant = overload ? limitV : (std::round(vRaw / std::max(1e-6, lsb)) * std::max(1e-6, lsb));
        res.measurements["countsMax"] = static_cast<double>(maxCounts);
        res.measurements["trueRms"] = isSz02 ? 1.0 : 0.0;
        res.measurements["inputResistanceOhm"] = rIn;
        res.measurements["loadedVoltageV"] = vLoaded;
        res.measurements["displayedVoltageV"] = vQuant;
        res.measurements["loadingErrorPct"] = (std::fabs(vSrc) > 1e-12)
            ? (std::fabs(vLoaded - vSrc) / std::fabs(vSrc) * 100.0) : 0.0;
        res.measurements["waveFormErrorFactor"] = formFactorErr;
        res.measurements["overloadOL"] = overload ? 1.0 : 0.0;
        res.measurements["ncvSupported"] = 1.0;
        return finalize(isSz02 ? "ANENG SZ02 9999-count True-RMS handheld DMM (10 MOhm)"
                               : "ANENG SZ08 1999-count average-responding handheld DMM (10 MOhm)");
    }
    if (instrument == "wattmeter") {
        // 4-terminal electrodynamic/digital wattmeter (BOM §4.2/§9 P1):
        // p1 = Vrms (V), p2 = Irms (A), p3 = phase angle phi (deg)
        if (p1 < 0.0 || p2 < 0.0) {
            res.error = "Tension o corriente RMS negativa no permitida para vatimetro";
            return res;
        }
        const double vRms = (p1 > 0.0) ? p1 : 120.0;
        const double iRms = (p2 > 0.0) ? p2 : 2.5;
        const double phiDeg = std::clamp(p3, -90.0, 90.0);
        const double phiRad = phiDeg * std::numbers::pi / 180.0;
        constexpr double rCurrentCoil = 0.05;  // 50 mOhm series current coil
        constexpr double rVoltageCoil = 50000.0; // 50 kOhm parallel voltage coil
        const double sVa = vRms * iRms;
        const double pTrueW = sVa * std::cos(phiRad);
        const double qVar = sVa * std::sin(phiRad);
        const double pCurrCoilLossW = iRms * iRms * rCurrentCoil;
        const double pVoltCoilLossW = (vRms * vRms) / rVoltageCoil;
        const double pTotalLossW = pCurrCoilLossW + pVoltCoilLossW;
        res.measurements["vRmsV"] = vRms;
        res.measurements["iRmsA"] = iRms;
        res.measurements["phaseDeg"] = phiDeg;
        res.measurements["activePowerW"] = pTrueW;
        res.measurements["reactivePowerVar"] = qVar;
        res.measurements["apparentPowerVA"] = sVa;
        res.measurements["powerFactor"] = std::cos(phiRad);
        // Load-side voltage-coil connection measures load power + potential-coil loss (V^2/Rv)
        res.measurements["currentCoilLossW"] = pCurrCoilLossW;
        res.measurements["voltageCoilLossW"] = pVoltCoilLossW;
        res.measurements["indicatedPowerWithCoilLossW"] = pTrueW + pVoltCoilLossW;
        res.measurements["insertionLossW"] = pTotalLossW;
        return finalize("4-terminal wattmeter with current/voltage coil insertion loss");
    }
    if (instrument == "freq_counter") {
        // Reciprocal frequency counter (BOM §4.2/§9 P1):
        // p1 = input frequency (Hz), p2 = gate time (s, default 1.0 s), p3 = reference osc drift (ppm, default 2.0)
        if (p1 < 0.0 || p2 < 0.0) {
            res.error = "Frecuencia o tiempo de compuerta negativo no permitido";
            return res;
        }
        const double fIn = (p1 > 0.0) ? p1 : 10000.0;
        const double gateS = std::clamp(p2 > 0.0 ? p2 : 1.0, 0.001, 10.0);
        const double driftPpm = std::clamp(p3, -100.0, 100.0);
        constexpr double fRefHz = 10e6; // 10 MHz TCXO timebase
        const double nCycles = std::max(1.0, std::floor(fIn * gateS));
        const double nRefCounts = std::round((nCycles / fIn) * fRefHz * (1.0 + driftPpm * 1e-6));
        const double fMeasured = (nCycles * fRefHz) / std::max(1.0, nRefCounts);
        const double resolutionHz = fIn / std::max(1.0, nRefCounts);
        res.measurements["inputFreqHz"] = fIn;
        res.measurements["gateTimeS"] = gateS;
        res.measurements["measuredFreqHz"] = fMeasured;
        res.measurements["resolutionHz"] = resolutionHz;
        res.measurements["relErrorPpm"] = (fMeasured - fIn) / fIn * 1e6;
        res.measurements["timebaseMHz"] = 10.0;
        return finalize("Reciprocal frequency counter (10 MHz timebase + +/-1 count quantization)");
    }
    if (instrument == "ni_elvis") {
        // NI ELVIS II+ / Analog Discovery trainer profile (BOM §4.2/§9 P1)
        if (p1 < 0.0 || p2 < 0.0) {
            res.error = "Corriente de carga o riel negativo no permitido para NI ELVIS";
            return res;
        }
        const double loadMa = (p1 > 0.0) ? p1 : 120.0;
        const double railV = (p2 > 0.0) ? p2 : 15.0;
        const double maxRailMa = (railV > 6.0) ? 500.0 : 2000.0; // +/-15V @ 500 mA, +5V @ 2 A
        res.measurements["railV"] = railV;
        res.measurements["loadMa"] = loadMa;
        res.measurements["maxCurrentMa"] = maxRailMa;
        res.measurements["currentLimitTripped"] = (loadMa > maxRailMa) ? 1.0 : 0.0;
        res.measurements["scopeSampleRateMSaS"] = 100.0;
        res.measurements["dmmDigits"] = 5.5;
        res.measurements["dioChannels"] = 24.0;
        res.measurements["referenceParityVerified"] = 0.0;
        return finalize("NI ELVIS II+ educational instrumentation trainer profile");
    }
    res.error = "Instrumento virtual desconocido";
    return res;
}

std::string virtualInstrumentToJson(const VirtualInstrumentResult& r) {
    using namespace curriculum::detail;
    std::ostringstream os;
    os << "{\"schema\":\"tec.virtual-instrument/1.0\",\"ok\":" << boolean(r.ok)
       << ",\"error\":" << q(r.error) << ",\"instrument\":" << q(r.instrument)
       << ",\"summary\":" << q(r.summary) << ",\"measurements\":{";
    bool first = true;
    for (const auto& [k, v] : r.measurements) {
        if (!first) os << ',';
        first = false;
        os << q(k) << ':' << num(v);
    }
    os << "}}";
    return os.str();
}

AdvancedDeviceResult simulateAdvancedDevice(const std::string& device, double p1, double p2, double p3) {
    AdvancedDeviceResult res;
    res.device = device;
    if (!allFinite({p1, p2, p3})) {
        res.error = "Parametro no finito para dispositivo avanzado";
        return res;
    }
    auto finalize = [&](const std::string& summary) -> AdvancedDeviceResult {
        for (const auto& [k, v] : res.metrics) {
            if (!std::isfinite(v)) {
                res.ok = false;
                res.error = "Metrica no finita fuera de rango fisico (" + k + ")";
                return res;
            }
        }
        res.summary = summary;
        res.ok = true;
        return res;
    };
    if (device == "sic_mosfet") {
        // SiC MOSFET (e.g. C3M0065090D): Rds_on(T) + switching loss at fsw
        const double iDrainA = std::max(0.0, p1 > 0.0 ? p1 : 20.0);
        const double vBusV = std::max(1.0, p2 > 0.0 ? p2 : 400.0);
        const double fSwKHz = std::max(1.0, p3 > 0.0 ? p3 : 100.0);
        const double rdsOn25 = 0.065;
        const double rdsOn125 = rdsOn25 * 1.38; // positive tempco SiC
        const double pCond = iDrainA * iDrainA * rdsOn125 * 0.5;
        const double eSwJ = (280e-6) * (vBusV / 400.0) * (iDrainA / 20.0); // Eon+Eoff
        const double pSw = eSwJ * fSwKHz * 1e3;
        res.metrics["rdsOn125C_Ohm"] = rdsOn125;
        res.metrics["pConductionW"] = pCond;
        res.metrics["pSwitchingW"] = pSw;
        res.metrics["pTotalW"] = pCond + pSw;
        return finalize("SiC MOSFET conduction + switching loss model");
    }
    if (device == "gan_hemt") {
        // GaN HEMT (Qrr = 0, ultra-low Qg and Coss, high-frequency switching)
        const double iDrainA = std::max(0.0, p1 > 0.0 ? p1 : 15.0);
        const double vBusV = std::max(1.0, p2 > 0.0 ? p2 : 400.0);
        const double fSwKHz = std::max(1.0, p3 > 0.0 ? p3 : 500.0);
        const double rdsOn = 0.050;
        const double pCond = iDrainA * iDrainA * rdsOn * 0.5;
        const double qrrC = 0.0; // zero minority carrier reverse recovery
        const double eSwJ = 45e-6 * (vBusV / 400.0) * (iDrainA / 15.0);
        const double pSw = eSwJ * fSwKHz * 1e3;
        res.metrics["qrrCoulomb"] = qrrC;
        res.metrics["pConductionW"] = pCond;
        res.metrics["pSwitchingW"] = pSw;
        res.metrics["pTotalW"] = pCond + pSw;
        return finalize("GaN HEMT zero-Qrr switching model");
    }
    if (device == "tl431") {
        // Programmable shunt voltage reference: Vka = Vref*(1 + R1/R2) + Iref*R1
        const double r1 = std::max(1.0, p1 > 0.0 ? p1 : 10000.0);
        const double r2 = std::max(1.0, p2 > 0.0 ? p2 : 10000.0);
        const double vRef = 2.495;
        const double iRefA = 2e-6;
        const double vKa = vRef * (1.0 + r1 / r2) + iRefA * r1;
        res.metrics["vRefV"] = vRef;
        res.metrics["vOutV"] = vKa;
        res.metrics["r1Ohm"] = r1;
        res.metrics["r2Ohm"] = r2;
        return finalize("TL431 programmable shunt regulator");
    }
    if (device == "ina128") {
        // Instrumentation amplifier: G = 1 + 50k / Rg, CMRR = 120 dB (typical at G>=100)
        const double rGain = std::max(1.0, p1 > 0.0 ? p1 : 500.0);
        const double vDiffMv = p2;
        const double vCmV = p3;
        const double gain = 1.0 + 50000.0 / rGain;
        const double cmrrLinear = 1e6; // 120 dB
        const double vOutV = gain * (vDiffMv * 1e-3 + vCmV / cmrrLinear);
        res.metrics["gain"] = gain;
        res.metrics["cmrrDb"] = 120.0;
        res.metrics["vOutV"] = vOutV;
        return finalize("INA128 3-opamp instrumentation amplifier");
    }
    res.error = "Dispositivo avanzado desconocido (use sic_mosfet, gan_hemt, tl431 o ina128)";
    return res;
}

std::string advancedDeviceToJson(const AdvancedDeviceResult& r) {
    using namespace curriculum::detail;
    std::ostringstream os;
    os << "{\"schema\":\"tec.advanced-device/1.0\",\"ok\":" << boolean(r.ok)
       << ",\"error\":" << q(r.error) << ",\"device\":" << q(r.device)
       << ",\"summary\":" << q(r.summary) << ",\"metrics\":{";
    bool first = true;
    for (const auto& [k, v] : r.metrics) {
        if (!first) os << ',';
        first = false;
        os << q(k) << ':' << num(v);
    }
    os << "}}";
    return os.str();
}

std::string renderGdsiiRectsToSvg(const std::string& cellName, const std::vector<GdsiiRect>& rects,
                                  int widthPx, int heightPx) {
    const int W = std::clamp(widthPx, 160, 2048);
    const int H = std::clamp(heightPx, 120, 2048);
    int minX = 0, minY = 0, maxX = 1000, maxY = 1000;
    if (!rects.empty()) {
        minX = maxX = rects.front().x0Nm;
        minY = maxY = rects.front().y0Nm;
        for (const auto& rc : rects) {
            minX = std::min({minX, rc.x0Nm, rc.x1Nm});
            maxX = std::max({maxX, rc.x0Nm, rc.x1Nm});
            minY = std::min({minY, rc.y0Nm, rc.y1Nm});
            maxY = std::max({maxY, rc.y0Nm, rc.y1Nm});
        }
    }
    // Keep the actual integer geometry in the SVG. A single viewport transform
    // flips Y and scales both axes equally. No minimum display width can change
    // the size of a thin feature, even across the full GDS signed 32-bit range.
    const auto spanX = std::max<std::int64_t>(1, std::int64_t{maxX} - minX);
    const auto spanY = std::max<std::int64_t>(1, std::int64_t{maxY} - minY);
    const bool legend = W >= 480 && H >= 320;
    const double areaW = W - (legend ? 188 : 0);
    const double scale = std::min((areaW - 32.0) / static_cast<double>(spanX),
                                  (H - 68.0) / static_cast<double>(spanY));
    const double dx = areaW / 2.0 - (static_cast<double>(minX) + maxX) * scale / 2.0;
    const double dy = (H + 36.0) / 2.0 + (static_cast<double>(minY) + maxY) * scale / 2.0;
    auto layerColor = [](int layer) -> const char* {
        switch (layer) {
            case 1: return "#8B5CF6"; // NWELL
            case 2: return "#22C55E"; // ACTIVE
            case 3: return "#EF4444"; // POLY
            case 4: return "#F59E0B"; // CONTACT
            case 5: return "#38BDF8"; // METAL1
            default: return "#94A3B8";
        }
    };
    std::string title;
    for (const char c : cellName) {
        if (c == '&') title += "&amp;";
        else if (c == '<') title += "&lt;";
        else if (c == '>') title += "&gt;";
        else if (static_cast<unsigned char>(c) >= 32) title += c;
    }
    std::ostringstream svg;
    svg.imbue(std::locale::classic());
    svg.precision(std::numeric_limits<double>::max_digits10);
    svg << "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"" << W << "\" height=\"" << H
        << "\" viewBox=\"0 0 " << W << " " << H << "\" font-family=\"Consolas,monospace\">\n"
        << "<title>" << title << "</title>\n"
        << "<rect width=\"100%\" height=\"100%\" fill=\"#0B1220\"/>\n"
        << "<text x=\"16\" y=\"24\" fill=\"#E2E8F0\" font-size=\""
        << std::min(16.0, (W - 32.0) / (0.65 * static_cast<double>(cellName.size() + 8)))
        << "\">GDSII / " << title << "</text>\n"
        << "<path d=\"M16 36 H" << W - 16 << "\" stroke=\"#334155\"/>\n";
    if (legend) {
        const int x = W - 180;
        svg << "<g transform=\"translate(" << x << " 68)\" fill=\"#CBD5E1\" font-size=\"13\">\n"
            << "<text fill=\"#F8FAFC\">" << rects.size() << " contornos</text>\n"
            << "<text y=\"23\">" << spanX << " x " << spanY << " nm</text>\n"
            << "<text y=\"44\">1 DBU = 1 nm</text>\n";
        constexpr const char* names[] = {"", "NWELL", "ACTIVE", "POLY", "CONTACT", "METAL1"};
        int y = 84;
        for (int layer = 1; layer <= 5; ++layer) {
            const auto count = std::count_if(rects.begin(), rects.end(),
                                              [layer](const auto& rc){ return rc.layer == layer; });
            if (!count) continue;
            svg << "<circle cx=\"6\" cy=\"" << y - 4 << "\" r=\"5\" fill=\"" << layerColor(layer) << "\"/>"
                << "<text x=\"22\" y=\"" << y << "\">" << layer << "  " << names[layer] << " (" << count << ")</text>\n";
            y += 28;
        }
        svg << "</g>\n";
    }
    svg << "<g id=\"boundaries\" data-dbu-nm=\"1\" transform=\"matrix(" << scale << " 0 0 "
        << -scale << " " << dx << " " << dy << ")\">\n";
    for (const auto& rc : rects) {
        const auto rw = std::abs(std::int64_t{rc.x1Nm} - rc.x0Nm);
        const auto rh = std::abs(std::int64_t{rc.y1Nm} - rc.y0Nm);
        svg << "<rect data-layer=\"" << rc.layer << "\" data-datatype=\"" << rc.datatype
            << "\" x=\"" << std::min(rc.x0Nm, rc.x1Nm) << "\" y=\"" << std::min(rc.y0Nm, rc.y1Nm)
            << "\" width=\"" << rw << "\" height=\"" << rh
            << "\" fill=\"" << layerColor(rc.layer) << "\" fill-opacity=\"0.42\" stroke=\""
            << layerColor(rc.layer) << "\" stroke-width=\"" << std::min(1.4 / scale, 0.1 * static_cast<double>(std::min(rw, rh)))
            << "\"/>\n";
    }
    svg << "</g>\n</svg>\n";
    return svg.str();
}

} // namespace lab::physics
