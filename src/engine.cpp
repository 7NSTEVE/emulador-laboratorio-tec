#include "engine.h"
#include "numerics/semiconductors.h"
#include "numerics/waveform_stats.h"
#include <algorithm>
#include <cmath>
#include <complex>
#include <limits>
#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

namespace lab {
namespace {

constexpr double kGmin = 1e-12;

struct Matrix {
    int n = 0;
    std::vector<std::vector<double>> a;
    std::vector<double> b;
    explicit Matrix(int n_) : n(n_), a(n_, std::vector<double>(n_, 0.0)), b(n_, 0.0) {}
};

// Partial pivoting, forward elimination and back substitution. Eliminating
// above a pS common-mode pivot can destroy the differential voltage across
// a floating junction. Keep the original matrix intact for residual checks.
bool gaussSolve(Matrix& m, std::vector<double>& x) {
    const int N = m.n;
    std::vector<std::vector<double>> M(N, std::vector<double>(N + 1, 0.0));
    for (int i = 0; i < N; ++i) {
        // Vector assignment would shrink the augmented row to N, leaving the
        // right-hand side outside its size even if capacity happened to suffice.
        std::copy_n(m.a[i].begin(), N, M[i].begin());
        M[i][N] = m.b[i];
    }
    for (int col = 0; col < N; ++col) {
        int piv = col;
        double best = std::fabs(M[col][col]);
        for (int r = col + 1; r < N; ++r)
            if (std::fabs(M[r][col]) > best) { best = std::fabs(M[r][col]); piv = r; }
        if (best < 1e-300 || !std::isfinite(best)) return false;
        if (piv != col) std::swap(M[col], M[piv]);
        const double d = M[col][col];
        for (int r = col + 1; r < N; ++r) {
            const double f = M[r][col] / d;
            if (f == 0.0) continue;
            for (int c = col; c <= N; ++c) M[r][c] -= f * M[col][c];
        }
    }
    x.assign(N, 0.0);
    for (int i = N - 1; i >= 0; --i) {
        double rhs = M[i][N];
        for (int j = i + 1; j < N; ++j) rhs -= M[i][j] * x[j];
        x[i] = rhs / M[i][i];
        if (!std::isfinite(x[i])) return false;
    }
    return true;
}

struct CMatrix {
    int n = 0;
    std::vector<std::vector<std::complex<double>>> a;
    std::vector<std::complex<double>> b;
    explicit CMatrix(int n_) : n(n_), a(n_, std::vector<std::complex<double>>(n_, {0.0, 0.0})), b(n_, {0.0, 0.0}) {}
};

bool gaussSolveComplex(CMatrix& m, std::vector<std::complex<double>>& x) {
    const int N = m.n;
    std::vector<std::vector<std::complex<double>>> M(N, std::vector<std::complex<double>>(N + 1, {0.0, 0.0}));
    for (int i = 0; i < N; ++i) {
        for (int c = 0; c < N; ++c) M[i][c] = m.a[i][c];
        M[i][N] = m.b[i];
    }
    for (int col = 0; col < N; ++col) {
        int piv = col;
        double best = std::abs(M[col][col]);
        for (int r = col + 1; r < N; ++r) {
            double v = std::abs(M[r][col]);
            if (v > best) { best = v; piv = r; }
        }
        if (best < 1e-300 || !std::isfinite(best)) return false;
        if (piv != col) std::swap(M[col], M[piv]);
        const std::complex<double> d = M[col][col];
        for (int r = 0; r < N; ++r) {
            if (r == col) continue;
            const std::complex<double> f = M[r][col] / d;
            if (std::abs(f) == 0.0) continue;
            for (int c = col; c <= N; ++c) M[r][c] -= f * M[col][c];
        }
    }
    x.assign(N, {0.0, 0.0});
    for (int i = 0; i < N; ++i) x[i] = M[i][N] / M[i][i];
    return true;
}

struct Index {
    std::map<std::string, int> nodes; // "0" -> 0
    std::vector<const Element*> vsrc;
    std::map<std::string, int> vsrcBranch;      // VSource id -> MNA col
    std::map<std::string, int> extraBranch;     // Vcvs / Ccvs out -> MNA col
    std::map<std::string, int> senseBranch;     // Ccvs / Cccs port sense -> MNA col
    std::map<std::string, int> trafoPriBranch;  // Transformer primary I1 -> MNA col
    std::map<std::string, int> trafoSecBranch;  // Transformer secondary I2 -> MNA col
    int totalVars = 0;
    int n() const { return static_cast<int>(nodes.size()); }
    int idx(const std::string& name) const {
        auto it = nodes.find(name.empty() ? "0" : name);
        return it == nodes.end() ? 0 : it->second;
    }
};

struct LinSolveOpts {
    bool dc = false;
    double dt = 0.0;
    const std::map<std::string, double>* capState = nullptr;
    const std::map<std::string, double>* indState = nullptr;
    const std::map<std::string, double>* diodeGuess = nullptr;
    const std::map<std::string, bool>* ne555State = nullptr;
    const std::map<std::string, std::pair<double, double>>* trafoState = nullptr;
    const std::map<std::string, bool>* scrState = nullptr;
};

double trafoL1(const Element& e) {
    return (e.L > 1e-12) ? e.L : 2.0;
}

double trafoL2(const Element& e) {
    if (e.L2 > 1e-12) return e.L2;
    const double n = (e.turnsRatio > 1e-6) ? e.turnsRatio : 0.5;
    return trafoL1(e) * n * n;
}

double trafoM(const Element& e) {
    const double k = std::clamp(e.kCoupling, 0.0, 0.9995);
    return k * std::sqrt(trafoL1(e) * trafoL2(e));
}

double junctionCapacitance(const Element& e, double vd) {
    const double c0 = std::max(1e-15, e.cjo);
    const double vj = std::max(0.2, e.vj);
    const double mj = std::clamp(e.mj, 0.1, 0.95);
    const double vEff = std::min(vd, 0.5 * vj);
    const double ratio = std::max(0.05, 1.0 - vEff / vj);
    return c0 / std::pow(ratio, mj);
}

std::pair<double, double> evalTunnelDiode(const Element& e, double vd) {
    const double ip = std::max(1e-6, e.tunnelIp);
    const double vp = std::max(1e-3, e.tunnelVp);
    const double iv = std::max(1e-7, e.tunnelIv);
    const double vv = std::max(vp * 2.0, e.tunnelVv);
    const double nVt = std::max(0.5, e.n) * kVt;
    const double isD = std::max(1e-12, e.Is);
    constexpr double kA2 = 3.0;
    if (vd < 0.0) {
        const double gBack = (ip * std::exp(1.0)) / vp + (iv * kA2 * std::exp(-kA2 * vv)) + isD / nVt;
        return {gBack * vd, gBack};
    }
    const double u = std::clamp(vd / vp, 0.0, 60.0);
    const double expT = std::exp(1.0 - u);
    const double iTun = ip * u * expT;
    const double gTun = (ip / vp) * (1.0 - u) * expT;

    const double expEx = std::exp(std::clamp(kA2 * (vd - vv), -40.0, 20.0));
    const double expEx0 = std::exp(-kA2 * vv);
    const double iEx = iv * (expEx - expEx0);
    const double gEx = iv * kA2 * expEx;

    const double argD = std::clamp(vd / nVt, -80.0, 38.0);
    const double expD = std::exp(argD);
    const double iTh = isD * (expD - 1.0);
    const double gTh = (isD / nVt) * expD;

    return {iTun + iEx + iTh, gTun + gEx + gTh};
}

double softMinSmooth(double a, double b, double k = 0.04) {
    const double m = std::min(a, b);
    const double ea = std::exp(std::clamp(-(a - m) / k, -60.0, 0.0));
    const double eb = std::exp(std::clamp(-(b - m) / k, -60.0, 0.0));
    return m - k * std::log(ea + eb);
}

double softMinDerivB(double a, double b, double k = 0.04) {
    const double d = std::clamp((b - a) / k, -60.0, 60.0);
    return 1.0 / (1.0 + std::exp(d));
}

struct RegulatorEval {
    double vOutRel = 0.0;
    double dVoutDvin = 0.0;
    double iQ = 0.0;
    double gQ = 0.0;
};

RegulatorEval evalRegulator(const Element& e, double vin) {
    RegulatorEval r;
    const double vDrop = std::max(0.05, e.vDrop);
    const double vReg = std::max(0.5, e.vReg);
    constexpr double kS = 0.04;
    // Smooth C^inf available headroom above dropout: avail = softplus(vin - vDrop, kS)
    const double z = (vin - vDrop) / kS;
    double avail = 0.0, dAvail = 0.0;
    if (z > 30.0) {
        avail = vin - vDrop;
        dAvail = 1.0;
    } else if (z < -30.0) {
        avail = 0.0;
        dAvail = 0.0;
    } else {
        const double ez = std::exp(z);
        avail = kS * std::log1p(ez);
        dAvail = ez / (1.0 + ez);
    }
    r.vOutRel = std::max(0.0, softMinSmooth(vReg, avail, kS));
    r.dVoutDvin = softMinDerivB(vReg, avail, kS) * dAvail;
    // Passive C^1 quiescent current: I_q(0)=0, I_q'(0)=0, saturating smoothly to 5 mA
    if (vin > 0.0) {
        constexpr double kIqMax = 0.005;
        constexpr double kVk = 1.0;
        const double v2 = vin * vin;
        const double den = v2 + kVk * kVk;
        r.iQ = kIqMax * (v2 / den);
        r.gQ = kIqMax * (2.0 * vin * kVk * kVk) / (den * den);
    }
    return r;
}

std::pair<double, double> effectiveSchottkyParams(const Element& e) {
    const bool isDefaultSi = (std::fabs(e.Is - 2.52e-9) < 1e-13 && std::fabs(e.n - 1.752) < 1e-6);
    const double isEff = isDefaultSi ? 2.0e-5 : std::max(1e-15, e.Is);
    const double nEff = isDefaultSi ? 1.08 : std::max(0.5, e.n);
    return {isEff, nEff};
}

struct IgbtEval {
    double ic = 0.0;
    double gm = 0.0;
    double gce = 0.0;
};

IgbtEval evalIgbt(const Element& e, double vge, double vce) {
    IgbtEval out;
    const double vth = std::max(0.5, e.vth);
    const double kp = std::max(1e-4, e.kp);
    const double vKnee = std::clamp(e.vDrop > 0.0 ? e.vDrop : 1.2, 0.3, 3.0);
    if (vge <= vth || vce <= 0.0) return out;
    const double vov = vge - vth;
    const double imos = 0.5 * kp * vov * vov;
    const double dimos = kp * vov;
    // Physical bipolar emitter PN junction turn-on (~0.75 V) via C^inf softplus
    constexpr double kVon = 0.75;
    constexpr double kDv = 0.05;
    const double z = (vce - kVon) / kDv;
    double vEff = 0.0, dvEff = 0.0;
    if (z > 30.0) {
        vEff = vce - kVon;
        dvEff = 1.0;
    } else if (z < -30.0) {
        vEff = kDv * std::exp(z);
        dvEff = std::exp(z);
    } else {
        const double ez = std::exp(z);
        vEff = kDv * std::log1p(ez);
        dvEff = ez / (1.0 + ez);
    }
    const double uTanh = std::clamp(vEff / vKnee, 0.0, 25.0);
    const double th = std::tanh(uTanh);
    const double dth = ((1.0 - th * th) / vKnee) * dvEff;
    const double lam = std::max(0.0, e.lambda);
    const double early = 1.0 + lam * vce;
    const double f = th * early;
    const double df = dth * early + th * lam;
    out.ic = imos * f;
    out.gm = dimos * f;
    out.gce = std::max(imos * df, 0.0);
    return out;
}

Solution solveLinear(const std::vector<Element>& elements, double t, const LinSolveOpts& opts,
                     bool retryBjtPn = false) {
    Solution sol;
    Index ix;
    ix.nodes["0"] = 0;
    auto ensure = [&](const std::string& nm) {
        const std::string k = nm.empty() ? "0" : nm;
        if (!ix.nodes.count(k)) ix.nodes[k] = static_cast<int>(ix.nodes.size());
    };
    for (const auto& e : elements) {
        ensure(e.a); ensure(e.b);
        if (!e.c.empty()) ensure(e.c);
        if (!e.d.empty()) ensure(e.d);
        if (!e.e.empty()) ensure(e.e);
        if (e.kind == Element::Kind::VSource) ix.vsrc.push_back(&e);
        else if (e.kind == Element::Kind::PvCell) ensure(e.id + "_PVINT");
        else if (e.kind == Element::Kind::Photodiode) ensure(e.id + "_PDINT");
        else if (e.kind == Element::Kind::Scr) {
            ensure(e.id + "_SCRG");
            ensure(e.id + "_SCRA");
        } else if (e.kind == Element::Kind::Triac) {
            ensure(e.id + "_TRG");
            ensure(e.id + "_TRA");
        }
    }
    const int n = ix.n();
    int nextCol = n;
    for (const auto* vs : ix.vsrc) {
        ix.vsrcBranch[vs->id] = nextCol++;
    }
    for (const auto& e : elements) {
        if (e.kind == Element::Kind::Vcvs) {
            ix.extraBranch[e.id] = nextCol++;
        } else if (e.kind == Element::Kind::Ccvs) {
            ix.extraBranch[e.id] = nextCol++;
            if (!e.c.empty() || !e.d.empty()) ix.senseBranch[e.id] = nextCol++;
        } else if (e.kind == Element::Kind::Cccs) {
            if (!e.c.empty() || !e.d.empty()) ix.senseBranch[e.id] = nextCol++;
        } else if (e.kind == Element::Kind::Transformer) {
            ix.trafoPriBranch[e.id] = nextCol++;
            ix.trafoSecBranch[e.id] = nextCol++;
        }
    }
    ix.totalVars = nextCol;
    const int N = ix.totalVars;

    std::map<std::string, double> diodeV;
    std::map<std::string, std::pair<double, double>> bjtV;   // {Vbe, Vbc}
    std::map<std::string, std::pair<double, double>> nmosV;  // {Vgs, Vds}
    std::map<std::string, std::pair<double, double>> pmosV;  // {Vsg, Vsd}
    std::map<std::string, std::pair<double, double>> jfetV;  // {Vgs, Vds}
    std::map<std::string, std::pair<double, double>> igbtV;  // {Vge, Vce}
    std::map<std::string, double> opampDiffV;                // V+ - V-
    std::map<std::string, std::pair<double, double>> gateV;  // {Va, Vb}
    std::map<std::string, double> swCtrlV;                   // AnalogSwitch Vctrl
    std::map<std::string, double> regVinV;                   // Regulator Vin-Vgnd
    std::map<std::string, double> regVoutV;                  // Regulator Vout-Vgnd
    std::map<std::string, bool> scrLatched;
    std::map<std::string, double> scrGateV;
    std::map<std::string, double> scrAnodeV;
    bool hasNonlin = false;
    for (const auto& e : elements) {
        if (e.kind == Element::Kind::Diode || e.kind == Element::Kind::Zener ||
            e.kind == Element::Kind::Varactor || e.kind == Element::Kind::Photodiode ||
            e.kind == Element::Kind::TunnelDiode || e.kind == Element::Kind::SchottkyDiode) {
            diodeV[e.id] = (opts.diodeGuess && opts.diodeGuess->count(e.id)) ? opts.diodeGuess->at(e.id) : 0.0;
            hasNonlin = true;
        } else if (e.kind == Element::Kind::PvCell) {
            diodeV[e.id] = (opts.diodeGuess && opts.diodeGuess->count(e.id))
                ? opts.diodeGuess->at(e.id)
                : (0.55 * std::max(1.0, e.cellsSeries));
            hasNonlin = true;
        } else if (e.kind == Element::Kind::BjtNpn || e.kind == Element::Kind::BjtPnp) {
            bjtV[e.id] = {0.6, 0.0};
            hasNonlin = true;
        } else if (e.kind == Element::Kind::Nmos) {
            nmosV[e.id] = {e.vth, 1.0};
            hasNonlin = true;
        } else if (e.kind == Element::Kind::Pmos) {
            pmosV[e.id] = {std::fabs(e.vth), 1.0};
            hasNonlin = true;
        } else if (e.kind == Element::Kind::JfetN) {
            jfetV[e.id] = {0.0, 2.0};
            hasNonlin = true;
        } else if (e.kind == Element::Kind::AnalogSwitch) {
            swCtrlV[e.id] = 0.0;
            hasNonlin = true;
        } else if (e.kind == Element::Kind::Regulator) {
            regVinV[e.id] = 0.0;
            regVoutV[e.id] = 0.0;
            hasNonlin = true;
        } else if (e.kind == Element::Kind::OpAmp) {
            opampDiffV[e.id] = 0.0;
            hasNonlin = true;
        } else if (e.kind == Element::Kind::LogicGate) {
            gateV[e.id] = {0.0, 0.0};
            hasNonlin = true;
        } else if (e.kind == Element::Kind::Ne555) {
            hasNonlin = true;
        } else if (e.kind == Element::Kind::Scr || e.kind == Element::Kind::Triac) {
            scrLatched[e.id] = (opts.scrState && opts.scrState->count(e.id)) ? opts.scrState->at(e.id) : false;
            scrGateV[e.id] = 0.0;
            const std::string traKey = e.id + "_TRA";
            if (e.kind == Element::Kind::Triac && scrLatched[e.id] && opts.diodeGuess && opts.diodeGuess->count(traKey)) {
                scrAnodeV[e.id] = opts.diodeGuess->at(traKey);
            } else {
                scrAnodeV[e.id] = scrLatched[e.id] ? 0.75 : 0.0;
            }
            hasNonlin = true;
        } else if (e.kind == Element::Kind::Igbt) {
            igbtV[e.id] = {e.vth, 2.0};
            hasNonlin = true;
        }
    }

    const int maxIter = opts.dc ? 150 : 60;
    std::vector<double> x(N, 0.0);
    bool converged = !hasNonlin;
    int iter = 0;
    for (; iter < maxIter; ++iter) {
        Matrix M(N);
        M.a[0][0] = 1.0; // nodo de referencia fijado a 0
        for (int i = 1; i < n; ++i) M.a[i][i] += kGmin;
        auto stampG = [&](const std::string& a, const std::string& b, double G) {
            const int ia = ix.idx(a), ib = ix.idx(b);
            // A jumper can already have been contracted to a single net.
            // Its incidence vector is exactly zero. Adding and subtracting a
            // large G four times in the same cell would destroy pS leakage.
            if (ia == ib && std::isfinite(G)) return;
            if (ia) M.a[ia][ia] += G;
            if (ib) M.a[ib][ib] += G;
            if (ia && ib) { M.a[ia][ib] -= G; M.a[ib][ia] -= G; }
        };
        auto stampI = [&](const std::string& a, const std::string& b, double I) {
            const int ia = ix.idx(a), ib = ix.idx(b);
            if (ia == ib && std::isfinite(I)) return;
            if (ia) M.b[ia] -= I;
            if (ib) M.b[ib] += I;
        };
        auto stampEntry = [&](int row, int col, double val) {
            if (row > 0 && col > 0) M.a[row][col] += val;
        };
        auto stampRhs = [&](int row, double val) {
            if (row > 0) M.b[row] += val;
        };
        for (const auto& e : elements) {
            switch (e.kind) {
                case Element::Kind::Resistor: stampG(e.a, e.b, 1.0 / e.R); break;
                case Element::Kind::Capacitor: {
                    if (opts.dc) break;
                    const double G = e.C / opts.dt;
                    const double vprev = (opts.capState && opts.capState->count(e.id)) ? opts.capState->at(e.id) : 0.0;
                    stampG(e.a, e.b, G);
                    stampI(e.a, e.b, -G * vprev); // I(a->b) = G*(Va-Vb) - G*Vprev
                    break;
                }
                case Element::Kind::Inductor: {
                    if (opts.dc) { stampG(e.a, e.b, 1e5); break; }
                    const double G = opts.dt / e.L;
                    const double iprev = (opts.indState && opts.indState->count(e.id)) ? opts.indState->at(e.id) : 0.0;
                    stampG(e.a, e.b, G);
                    stampI(e.a, e.b, iprev); // I(a->b) = G*(Va-Vb) + Iprev
                    break;
                }
                case Element::Kind::ISource: stampI(e.a, e.b, e.I); break;
                case Element::Kind::VSource: {
                    int k = n;
                    for (size_t j = 0; j < ix.vsrc.size(); ++j) if (ix.vsrc[j] == &e) { k = n + static_cast<int>(j); break; }
                    const int ia = ix.idx(e.a), ib = ix.idx(e.b);
                    if (ia) { M.a[ia][k] += 1.0; M.a[k][ia] += 1.0; }
                    if (ib) { M.a[ib][k] -= 1.0; M.a[k][ib] -= 1.0; }
                    M.b[k] = sourceValue(e, t);
                    break;
                }
                case Element::Kind::Diode: {
                    const double nVt = e.n * kVt;
                    const double vdMax = std::max(5.0, e.n * 2.5);
                    double Vd = std::clamp(diodeV[e.id], -100.0, vdMax);
                    const double arg = std::clamp(Vd / nVt, -100.0, 100.0);
                    const double Id = e.Is * (std::exp(arg) - 1.0);
                    const double Gd = std::max(e.Is * std::exp(arg) / nVt, 1e-12);
                    stampG(e.a, e.b, Gd);
                    stampI(e.a, e.b, Id - Gd * Vd); // I(a->b) = Gd*(Va-Vb) + Ieq
                    break;
                }
                case Element::Kind::Zener: {
                    const double nVt = e.n * kVt;
                    const double vz = std::max(1.5, e.Vz);
                    const double nzVt = 2.0 * kVt;
                    const double ibv = 1e-3;
                    double Vd = std::clamp(diodeV[e.id], -(vz + 3.0), 2.0);
                    const double argF = std::clamp(Vd / nVt, -80.0, 45.0);
                    const double argR = std::clamp((-Vd - vz) / nzVt, -80.0, 40.0);
                    const double idF = e.Is * (std::exp(argF) - 1.0);
                    const double gdF = e.Is * std::exp(argF) / nVt;
                    const double idR = -ibv * std::exp(argR);
                    const double gdR = (ibv / nzVt) * std::exp(argR);
                    const double Id = idF + idR;
                    const double Gd = std::max(gdF + gdR, 1e-12);
                    stampG(e.a, e.b, Gd);
                    stampI(e.a, e.b, Id - Gd * Vd);
                    break;
                }
                case Element::Kind::BjtNpn:
                case Element::Kind::BjtPnp: {
                    const double pol = (e.kind == Element::Kind::BjtNpn) ? 1.0 : -1.0;
                    const double isB = (e.Is > 0.0 && e.Is < 1e-11) ? e.Is : 1e-14;
                    const double bF = std::max(5.0, e.betaF);
                    const double bR = std::max(0.5, e.betaR);
                    auto [vbe0, vbc0] = bjtV[e.id];
                    vbe0 = std::clamp(vbe0, -5.0, 1.2);
                    vbc0 = std::clamp(vbc0, -5.0, 1.2);
                    const double eF = std::exp(std::clamp(vbe0 / kVt, -80.0, 38.0));
                    const double eR = std::exp(std::clamp(vbc0 / kVt, -80.0, 38.0));
                    const double iF = isB * (eF - 1.0);
                    const double iR = isB * (eR - 1.0);
                    const double gF = std::max(isB * eF / kVt, 1e-12);
                    const double gR = std::max(isB * eR / kVt, 1e-12);
                    const double ic0 = pol * (iF - iR * (1.0 + 1.0 / bR));
                    const double ib0 = pol * (iF / bF + iR / bR);
                    const double ie0 = pol * (-iF * (1.0 + 1.0 / bF) + iR);
                    const int iC = ix.idx(e.a), iB = ix.idx(e.b), iE = ix.idx(e.c);
                    // Exact 3x3 Ebers-Moll Jacobian
                    const double jCC = gR * (1.0 + 1.0 / bR);
                    const double jCB = gF - gR * (1.0 + 1.0 / bR);
                    const double jCE = -gF;
                    const double jBC = -gR / bR;
                    const double jBB = gF / bF + gR / bR;
                    const double jBE = -gF / bF;
                    const double jEC = -gR;
                    const double jEB = -gF * (1.0 + 1.0 / bF) + gR;
                    const double jEE = gF * (1.0 + 1.0 / bF);
                    stampEntry(iC, iC, jCC); stampEntry(iC, iB, jCB); stampEntry(iC, iE, jCE);
                    stampEntry(iB, iC, jBC); stampEntry(iB, iB, jBB); stampEntry(iB, iE, jBE);
                    stampEntry(iE, iC, jEC); stampEntry(iE, iB, jEB); stampEntry(iE, iE, jEE);
                    // Equivalent current offsets: Ieq_k = Ik0 - (dIk/dVbe * vbe0 + dIk/dVbc * vbc0)
                    const double ieqC = ic0 - pol * (gF * vbe0 - gR * (1.0 + 1.0 / bR) * vbc0);
                    const double ieqB = ib0 - pol * ((gF / bF) * vbe0 + (gR / bR) * vbc0);
                    const double ieqE = ie0 - pol * (-gF * (1.0 + 1.0 / bF) * vbe0 + gR * vbc0);
                    stampRhs(iC, -ieqC);
                    stampRhs(iB, -ieqB);
                    stampRhs(iE, -ieqE);
                    stampG(e.b, e.c, 1e-11);
                    stampG(e.b, e.a, 1e-11);
                    break;
                }
                case Element::Kind::Nmos: {
                    auto [vgs0, vds0] = nmosV[e.id];
                    const bool rev = (vds0 < 0.0);
                    const std::string& nD = rev ? e.c : e.a;
                    const std::string& nS = rev ? e.a : e.c;
                    const double vgs = rev ? (vgs0 - vds0) : vgs0;
                    const double vds = std::fabs(vds0);
                    double id = 0.0, gm = 0.0, gds = 0.0;
                    if (vgs > e.vth) {
                        const double vov = vgs - e.vth;
                        if (vds < vov) {
                            id = e.kp * (vov * vds - 0.5 * vds * vds) * (1.0 + e.lambda * vds);
                            gm = e.kp * vds * (1.0 + e.lambda * vds);
                            gds = e.kp * (vov - vds) * (1.0 + e.lambda * vds)
                                + e.kp * (vov * vds - 0.5 * vds * vds) * e.lambda;
                        } else {
                            id = 0.5 * e.kp * vov * vov * (1.0 + e.lambda * vds);
                            gm = e.kp * vov * (1.0 + e.lambda * vds);
                            gds = 0.5 * e.kp * vov * vov * e.lambda;
                        }
                    }
                    const int iD = ix.idx(nD), iG = ix.idx(e.b), iS = ix.idx(nS);
                    stampEntry(iD, iD, gds); stampEntry(iD, iG, gm); stampEntry(iD, iS, -(gds + gm));
                    stampEntry(iS, iD, -gds); stampEntry(iS, iG, -gm); stampEntry(iS, iS, gds + gm);
                    const double ieq = id - gm * vgs - gds * vds;
                    stampRhs(iD, -ieq);
                    stampRhs(iS, ieq);
                    stampG(nD, nS, 1e-11);
                    stampG(e.b, nS, 1e-11);
                    break;
                }
                case Element::Kind::OpAmp: {
                    const double rIn = std::max(1e3, e.rin);
                    const double rOut = std::max(1.0, e.rout);
                    stampG(e.a, e.b, 1.0 / rIn);
                    const double vcc = e.d.empty() ? 15.0 : (iter > 0 ? x[ix.idx(e.d)] : 15.0);
                    const double vee = e.e.empty() ? -15.0 : (iter > 0 ? x[ix.idx(e.e)] : -15.0);
                    const double vHi = vcc - e.vDrop;
                    const double vLo = vee + e.vDrop;
                    const double vMid = 0.5 * (vHi + vLo);
                    const double vSpan = std::max(0.05, 0.5 * (vHi - vLo));
                    const double vDiff0 = opampDiffV[e.id];
                    const double u = std::clamp(e.gain * vDiff0 / vSpan, -30.0, 30.0);
                    const double th = std::tanh(u);
                    const double vTgt0 = vMid + vSpan * th;
                    const double avEff = e.gain * std::max(1e-6, 1.0 - th * th);
                    const int iP = ix.idx(e.a), iN = ix.idx(e.b), iO = ix.idx(e.c);
                    const double gOut = 1.0 / rOut;
                    stampEntry(iO, iO, gOut);
                    stampEntry(iO, iP, -avEff * gOut);
                    stampEntry(iO, iN, avEff * gOut);
                    stampRhs(iO, (vTgt0 - avEff * vDiff0) * gOut);
                    break;
                }
                case Element::Kind::LogicGate: {
                    stampG(e.a, e.e.empty() ? "0" : e.e, 1e-7);
                    if (!e.b.empty() && e.subtype != "NOT") stampG(e.b, e.e.empty() ? "0" : e.e, 1e-7);
                    const double vHi = e.d.empty() ? 5.0 : (iter > 0 ? x[ix.idx(e.d)] : 5.0);
                    const double vLo = e.e.empty() ? 0.0 : (iter > 0 ? x[ix.idx(e.e)] : 0.0);
                    const double vThr = 0.5 * (vHi + vLo);
                    auto [va0, vb0] = gateV[e.id];
                    constexpr double kSlope = 0.15;
                    auto sig = [&](double v) { return 0.5 * (1.0 + std::tanh(std::clamp((v - vThr) / kSlope, -20.0, 20.0))); };
                    auto dsig = [&](double v) {
                        double t = std::tanh(std::clamp((v - vThr) / kSlope, -20.0, 20.0));
                        return 0.5 * (1.0 - t * t) / kSlope;
                    };
                    const double sA = sig(va0), sB = sig(vb0);
                    const double dsA = dsig(va0), dsB = dsig(vb0);
                    double y = 0.0, dyA = 0.0, dyB = 0.0;
                    if (e.subtype == "NOT") { y = 1.0 - sA; dyA = -dsA; }
                    else if (e.subtype == "OR") { y = 1.0 - (1.0 - sA) * (1.0 - sB); dyA = dsA * (1.0 - sB); dyB = dsB * (1.0 - sA); }
                    else if (e.subtype == "NAND") { y = 1.0 - sA * sB; dyA = -dsA * sB; dyB = -sA * dsB; }
                    else if (e.subtype == "XOR") { y = sA * (1.0 - sB) + (1.0 - sA) * sB; dyA = dsA * (1.0 - 2.0 * sB); dyB = dsB * (1.0 - 2.0 * sA); }
                    else { y = sA * sB; dyA = dsA * sB; dyB = sA * dsB; } // AND default
                    const double span = vHi - vLo;
                    const double vTgt0 = vLo + span * y;
                    const double gOut = 1.0 / 50.0;
                    const int iA = ix.idx(e.a), iB = ix.idx(e.b), iO = ix.idx(e.c);
                    stampEntry(iO, iO, gOut);
                    stampEntry(iO, iA, -span * dyA * gOut);
                    if (e.subtype != "NOT") stampEntry(iO, iB, -span * dyB * gOut);
                    stampRhs(iO, (vTgt0 - span * (dyA * va0 + (e.subtype != "NOT" ? dyB * vb0 : 0.0))) * gOut);
                    break;
                }
                case Element::Kind::Ne555: {
                    const std::string nGnd = e.e.empty() ? "0" : e.e;
                    const bool outHigh = (opts.ne555State && opts.ne555State->count(e.id)) ? opts.ne555State->at(e.id) : true;
                    const double vcc = e.d.empty() ? 5.0 : (iter > 0 ? x[ix.idx(e.d)] : 5.0);
                    const double vgnd = e.e.empty() ? 0.0 : (iter > 0 ? x[ix.idx(e.e)] : 0.0);
                    // Pin a = TRIG/THR (high Z), Pin b = DISCH (open-collector to GND when low), Pin c = OUT
                    stampG(e.a, nGnd, 1e-7);
                    stampG(e.b, nGnd, outHigh ? 1e-8 : (1.0 / 15.0));
                    const double vOutTgt = outHigh ? std::max(vgnd, vcc - 1.2) : (vgnd + 0.15);
                    const double gOut = 1.0 / 50.0;
                    const int iO = ix.idx(e.c);
                    stampEntry(iO, iO, gOut);
                    stampRhs(iO, vOutTgt * gOut);
                    break;
                }
                case Element::Kind::Pmos: {
                    // a = Drain (D), b = Gate (G), c = Source (S); Shichman-Hodges canal P
                    const double vtp = std::fabs(e.vth);
                    auto [vsg0, vsd0] = pmosV[e.id];
                    const bool rev = (vsd0 < 0.0);
                    const std::string& nS = rev ? e.a : e.c;
                    const std::string& nD = rev ? e.c : e.a;
                    const double vsg = rev ? (vsg0 - vsd0) : vsg0;
                    const double vsd = std::fabs(vsd0);
                    double isd = 0.0, gm = 0.0, gds = 0.0;
                    if (vsg > vtp) {
                        const double vov = vsg - vtp;
                        if (vsd < vov) {
                            isd = e.kp * (vov * vsd - 0.5 * vsd * vsd) * (1.0 + e.lambda * vsd);
                            gm = e.kp * vsd * (1.0 + e.lambda * vsd);
                            gds = e.kp * (vov - vsd) * (1.0 + e.lambda * vsd)
                                + e.kp * (vov * vsd - 0.5 * vsd * vsd) * e.lambda;
                        } else {
                            isd = 0.5 * e.kp * vov * vov * (1.0 + e.lambda * vsd);
                            gm = e.kp * vov * (1.0 + e.lambda * vsd);
                            gds = 0.5 * e.kp * vov * vov * e.lambda;
                        }
                    }
                    const int iS = ix.idx(nS), iG = ix.idx(e.b), iD = ix.idx(nD);
                    // I_leaving_S = +isd = (gm+gds)*Vs - gm*Vg - gds*Vd + ieq
                    stampEntry(iS, iS, gds + gm); stampEntry(iS, iG, -gm); stampEntry(iS, iD, -gds);
                    stampEntry(iD, iS, -(gds + gm)); stampEntry(iD, iG, gm); stampEntry(iD, iD, gds);
                    const double ieq = isd - gm * vsg - gds * vsd;
                    stampRhs(iS, -ieq);
                    stampRhs(iD, ieq);
                    stampG(nS, nD, 1e-11);
                    stampG(e.b, nS, 1e-11);
                    break;
                }
                case Element::Kind::Vcvs: {
                    const int k = ix.extraBranch.at(e.id);
                    const int ia = ix.idx(e.a), ib = ix.idx(e.b), ic = ix.idx(e.c), idn = ix.idx(e.d);
                    if (ia) { M.a[ia][k] += 1.0; M.a[k][ia] += 1.0; }
                    if (ib) { M.a[ib][k] -= 1.0; M.a[k][ib] -= 1.0; }
                    if (ic) M.a[k][ic] -= e.gain;
                    if (idn) M.a[k][idn] += e.gain;
                    M.b[k] = 0.0;
                    break;
                }
                case Element::Kind::Vccs: {
                    const int ia = ix.idx(e.a), ib = ix.idx(e.b), ic = ix.idx(e.c), idn = ix.idx(e.d);
                    stampEntry(ia, ic, e.gain); stampEntry(ia, idn, -e.gain);
                    stampEntry(ib, ic, -e.gain); stampEntry(ib, idn, e.gain);
                    break;
                }
                case Element::Kind::Ccvs: {
                    const int kOut = ix.extraBranch.at(e.id);
                    const int ia = ix.idx(e.a), ib = ix.idx(e.b);
                    if (ia) { M.a[ia][kOut] += 1.0; M.a[kOut][ia] += 1.0; }
                    if (ib) { M.a[ib][kOut] -= 1.0; M.a[kOut][ib] -= 1.0; }
                    int kCtrl = -1;
                    if (ix.senseBranch.count(e.id)) {
                        kCtrl = ix.senseBranch.at(e.id);
                        const int ic = ix.idx(e.c), idn = ix.idx(e.d);
                        if (ic) { M.a[ic][kCtrl] += 1.0; M.a[kCtrl][ic] += 1.0; }
                        if (idn) { M.a[idn][kCtrl] -= 1.0; M.a[kCtrl][idn] -= 1.0; }
                        M.b[kCtrl] = 0.0;
                    } else if (!e.ctrlId.empty() && ix.vsrcBranch.count(e.ctrlId)) {
                        kCtrl = ix.vsrcBranch.at(e.ctrlId);
                    }
                    if (kCtrl >= 0) M.a[kOut][kCtrl] -= e.gain;
                    M.b[kOut] = 0.0;
                    break;
                }
                case Element::Kind::Cccs: {
                    const int ia = ix.idx(e.a), ib = ix.idx(e.b);
                    int kCtrl = -1;
                    if (ix.senseBranch.count(e.id)) {
                        kCtrl = ix.senseBranch.at(e.id);
                        const int ic = ix.idx(e.c), idn = ix.idx(e.d);
                        if (ic) { M.a[ic][kCtrl] += 1.0; M.a[kCtrl][ic] += 1.0; }
                        if (idn) { M.a[idn][kCtrl] -= 1.0; M.a[kCtrl][idn] -= 1.0; }
                        M.b[kCtrl] = 0.0;
                    } else if (!e.ctrlId.empty() && ix.vsrcBranch.count(e.ctrlId)) {
                        kCtrl = ix.vsrcBranch.at(e.ctrlId);
                    }
                    if (kCtrl >= 0) {
                        if (ia) M.a[ia][kCtrl] += e.gain;
                        if (ib) M.a[ib][kCtrl] -= e.gain;
                    }
                    break;
                }
                case Element::Kind::Transformer: {
                    const int k1 = ix.trafoPriBranch.at(e.id);
                    const int k2 = ix.trafoSecBranch.at(e.id);
                    const int ia = ix.idx(e.a), ib = ix.idx(e.b), ic = ix.idx(e.c), idn = ix.idx(e.d);
                    const double rw = std::max(1e-3, e.rWinding);
                    if (ia) { M.a[ia][k1] += 1.0; M.a[k1][ia] += 1.0; }
                    if (ib) { M.a[ib][k1] -= 1.0; M.a[k1][ib] -= 1.0; }
                    if (ic) { M.a[ic][k2] += 1.0; M.a[k2][ic] += 1.0; }
                    if (idn) { M.a[idn][k2] -= 1.0; M.a[k2][idn] -= 1.0; }
                    if (opts.dc || opts.dt <= 0.0) {
                        M.a[k1][k1] -= rw;
                        M.a[k2][k2] -= rw;
                        M.b[k1] = 0.0;
                        M.b[k2] = 0.0;
                    } else {
                        const double L1v = trafoL1(e);
                        const double L2v = trafoL2(e);
                        const double Mv = trafoM(e);
                        const double g1 = L1v / opts.dt;
                        const double g2 = L2v / opts.dt;
                        const double gm = Mv / opts.dt;
                        double i1p = 0.0, i2p = 0.0;
                        if (opts.trafoState && opts.trafoState->count(e.id)) {
                            i1p = opts.trafoState->at(e.id).first;
                            i2p = opts.trafoState->at(e.id).second;
                        }
                        M.a[k1][k1] -= (rw + g1);
                        M.a[k1][k2] -= gm;
                        M.a[k2][k1] -= gm;
                        M.a[k2][k2] -= (rw + g2);
                        M.b[k1] = -(g1 * i1p + gm * i2p);
                        M.b[k2] = -(gm * i1p + g2 * i2p);
                    }
                    break;
                }
                case Element::Kind::Scr: {
                    // a = Anode (A), b = Cathode (K), c = Gate (G)
                    const std::string gInt = e.id + "_SCRG";
                    const std::string aInt = e.id + "_SCRA";
                    // Unión Gate-Cathode (resistencia de compuerta 20 Ohm + diodo)
                    if (!e.c.empty()) {
                        stampG(e.c, gInt, 1.0 / 20.0);
                    } else {
                        stampG(gInt, e.b, 1e-4);
                    }
                    {
                        const double nVtG = 1.8 * kVt;
                        const double vG = std::clamp(scrGateV[e.id], -20.0, 2.5);
                        const double argG = std::clamp(vG / nVtG, -80.0, 45.0);
                        const double isG = 1e-11;
                        const double iDg = isG * (std::exp(argG) - 1.0);
                        const double gDg = std::max(isG * std::exp(argG) / nVtG, 1e-9);
                        stampG(gInt, e.b, gDg + 1e-5);
                        stampI(gInt, e.b, iDg - gDg * vG);
                    }
                    // Canal Anode-Cathode: bloqueo 10 MOhm (OFF) o diodo + Ron 0.5 Ohm (ON)
                    stampG(e.a, e.b, 1e-7);
                    if (scrLatched[e.id]) {
                        stampG(e.a, aInt, 1.0 / 0.5);
                        const double nVtA = 1.5 * kVt;
                        const double vA = std::clamp(scrAnodeV[e.id], -20.0, 2.5);
                        const double argA = std::clamp(vA / nVtA, -80.0, 45.0);
                        const double isA = 1e-12;
                        const double iDa = isA * (std::exp(argA) - 1.0);
                        const double gDa = std::max(isA * std::exp(argA) / nVtA, 1e-9);
                        stampG(aInt, e.b, gDa);
                        stampI(aInt, e.b, iDa - gDa * vA);
                    } else {
                        stampG(e.a, aInt, 1.0); // fija nodo interno sin conducción
                    }
                    break;
                }
                case Element::Kind::PvCell: {
                    // Modelo de un diodo con irradiancia G y temperatura T
                    const PvModelParams pm = computePvModelParams(e);
                    const std::string pInt = e.id + "_PVINT";
                    stampG(pInt, e.a, 1.0 / pm.rSeriesOhm);
                    stampG(pInt, e.b, 1.0 / pm.rShuntOhm);
                    stampI(e.b, pInt, pm.iPhotoA); // fotocorriente empuja b -> pInt
                    const double nVt = pm.nTotal * pm.vtV;
                    const double vdMax = std::max(5.0, 0.9 * std::max(1.0, e.cellsSeries));
                    const double Vd = std::clamp(diodeV[e.id], -vdMax, vdMax);
                    const double arg = std::clamp(Vd / nVt, -80.0, 50.0);
                    const double Id = pm.i0A * (std::exp(arg) - 1.0);
                    const double Gd = std::max(pm.i0A * std::exp(arg) / nVt, 1e-12);
                    stampG(pInt, e.b, Gd);
                    stampI(pInt, e.b, Id - Gd * Vd);
                    break;
                }
                case Element::Kind::JfetN: {
                    // a = Drain (D), b = Gate (G), c = Source (S); SPICE NJF Level-1 Shichman-Hodges
                    const double vp = -std::max(0.1, std::fabs(e.vth));
                    const double beta = std::max(1e-7, e.kp);
                    auto [vgs0, vds0] = jfetV[e.id];
                    const bool rev = (vds0 < 0.0);
                    const std::string& nD = rev ? e.c : e.a;
                    const std::string& nS = rev ? e.a : e.c;
                    const double vgs = rev ? (vgs0 - vds0) : vgs0;
                    const double vds = std::fabs(vds0);
                    double id = 0.0, gm = 0.0, gds = 0.0;
                    if (vgs > vp) {
                        const double vov = vgs - vp;
                        if (vds < vov) {
                            id = beta * (2.0 * vov * vds - vds * vds) * (1.0 + e.lambda * vds);
                            gm = 2.0 * beta * vds * (1.0 + e.lambda * vds);
                            gds = 2.0 * beta * (vov - vds) * (1.0 + e.lambda * vds)
                                + beta * (2.0 * vov * vds - vds * vds) * e.lambda;
                        } else {
                            id = beta * vov * vov * (1.0 + e.lambda * vds);
                            gm = 2.0 * beta * vov * (1.0 + e.lambda * vds);
                            gds = beta * vov * vov * e.lambda;
                        }
                    }
                    const int iD = ix.idx(nD), iG = ix.idx(e.b), iS = ix.idx(nS);
                    stampEntry(iD, iD, gds); stampEntry(iD, iG, gm); stampEntry(iD, iS, -(gds + gm));
                    stampEntry(iS, iD, -gds); stampEntry(iS, iG, -gm); stampEntry(iS, iS, gds + gm);
                    const double ieq = id - gm * vgs - gds * vds;
                    stampRhs(iD, -ieq);
                    stampRhs(iS, ieq);
                    stampG(nD, nS, 1e-11);
                    // Uniones PN de compuerta (GS y GD)
                    const double isG = 1e-14;
                    const double vgsCl = std::clamp(vgs0, -40.0, 1.0);
                    const double vgdCl = std::clamp(vgs0 - vds0, -40.0, 1.0);
                    const double iGs = isG * (std::exp(std::clamp(vgsCl / kVt, -80.0, 38.0)) - 1.0);
                    const double gGs = std::max(isG * std::exp(std::clamp(vgsCl / kVt, -80.0, 38.0)) / kVt, 1e-12);
                    const double iGd = isG * (std::exp(std::clamp(vgdCl / kVt, -80.0, 38.0)) - 1.0);
                    const double gGd = std::max(isG * std::exp(std::clamp(vgdCl / kVt, -80.0, 38.0)) / kVt, 1e-12);
                    stampG(e.b, e.c, gGs); stampI(e.b, e.c, iGs - gGs * vgsCl);
                    stampG(e.b, e.a, gGd); stampI(e.b, e.a, iGd - gGd * vgdCl);
                    break;
                }
                case Element::Kind::Varactor: {
                    const double nVt = std::max(0.5, e.n) * kVt;
                    const double vd = std::clamp(diodeV[e.id], -100.0, 2.0);
                    const double arg = std::clamp(vd / nVt, -80.0, 45.0);
                    const double id = e.Is * (std::exp(arg) - 1.0);
                    const double gd = std::max(e.Is * std::exp(arg) / nVt, 1e-12);
                    stampG(e.a, e.b, gd);
                    stampI(e.a, e.b, id - gd * vd);
                    if (!opts.dc && opts.dt > 0.0) {
                        const double cj = junctionCapacitance(e, vd);
                        const double gc = cj / opts.dt;
                        const double vprev = (opts.capState && opts.capState->count(e.id)) ? opts.capState->at(e.id) : 0.0;
                        stampG(e.a, e.b, gc);
                        stampI(e.a, e.b, -gc * vprev);
                    }
                    break;
                }
                case Element::Kind::Photodiode: {
                    const std::string pInt = e.id + "_PDINT";
                    const double rs = std::max(0.1, e.rSeries > 0.0 ? e.rSeries : 5.0);
                    const double rsh = std::max(100.0, e.rShunt > 200.0 ? e.rShunt : 1e8);
                    const double iPh = std::max(0.0, e.responsivityAW * e.opticalPowerW);
                    stampG(pInt, e.a, 1.0 / rs);
                    stampG(pInt, e.b, 1.0 / rsh);
                    stampI(e.b, pInt, iPh);
                    const double nVt = std::max(0.5, e.n) * kVt;
                    const double vd = std::clamp(diodeV[e.id], -60.0, 2.0);
                    const double arg = std::clamp(vd / nVt, -80.0, 45.0);
                    const double id = e.Is * (std::exp(arg) - 1.0);
                    const double gd = std::max(e.Is * std::exp(arg) / nVt, 1e-12);
                    stampG(pInt, e.b, gd);
                    stampI(pInt, e.b, id - gd * vd);
                    if (!opts.dc && opts.dt > 0.0) {
                        const double cj = junctionCapacitance(e, vd);
                        const double gc = cj / opts.dt;
                        const double vprev = (opts.capState && opts.capState->count(e.id)) ? opts.capState->at(e.id) : 0.0;
                        stampG(pInt, e.b, gc);
                        stampI(pInt, e.b, -gc * vprev);
                    }
                    break;
                }
                case Element::Kind::TunnelDiode: {
                    const double vd = std::clamp(diodeV[e.id], -2.0, 2.0);
                    auto [id, gd] = evalTunnelDiode(e, vd);
                    stampG(e.a, e.b, gd);
                    stampI(e.a, e.b, id - gd * vd);
                    break;
                }
                case Element::Kind::AnalogSwitch: {
                    const double vdd = e.d.empty() ? 5.0 : (iter > 0 ? x[ix.idx(e.d)] : 5.0);
                    const double vss = e.e.empty() ? 0.0 : (iter > 0 ? x[ix.idx(e.e)] : 0.0);
                    const double vThr = 0.5 * (vdd + vss);
                    const double vc = swCtrlV[e.id];
                    const double s = 0.5 * (1.0 + std::tanh(std::clamp((vc - vThr) / 0.15, -20.0, 20.0)));
                    const double gSw = s / std::max(1.0, e.rOn) + (1.0 - s) / std::max(1e3, e.rOff);
                    stampG(e.a, e.b, gSw);
                    stampG(e.c, e.e.empty() ? "0" : e.e, 1e-8);
                    if (!opts.dc && opts.dt > 0.0 && e.C > 0.0) {
                        const double gc = e.C / opts.dt;
                        const double vprev = (opts.capState && opts.capState->count(e.id)) ? opts.capState->at(e.id) : 0.0;
                        stampG(e.a, e.b, gc);
                        stampI(e.a, e.b, -gc * vprev);
                    }
                    break;
                }
                case Element::Kind::Regulator: {
                    const double vin0 = regVinV[e.id];
                    const double vout0 = regVoutV[e.id];
                    const auto reg = evalRegulator(e, vin0);
                    const double rOut = std::max(0.01, (e.rout > 0.0 && e.rout < 5.0) ? e.rout : 0.02);
                    const double gOut = 1.0 / rOut;
                    // Strictly passive C^1 series-pass element: sources current IN->OUT only when Vout < Vgnd + vOutRel
                    const double vErr0 = reg.vOutRel - vout0;
                    double iPass0 = 0.0, gEff = 0.0;
                    if (vErr0 > 0.0) {
                        constexpr double kE = 0.002;
                        const double den = vErr0 + kE;
                        iPass0 = gOut * (vErr0 * vErr0) / den;
                        const double s = (vErr0 * vErr0 + 2.0 * kE * vErr0) / (den * den);
                        gEff = gOut * s;
                    }
                    const int iIn = ix.idx(e.a), iGnd = ix.idx(e.b), iOut = ix.idx(e.c);
                    const double iEq = iPass0 - gEff * (reg.dVoutDvin * vin0 + vErr0 - reg.vOutRel);
                    stampEntry(iOut, iOut, gEff);
                    stampEntry(iOut, iGnd, -gEff * (1.0 - reg.dVoutDvin));
                    stampEntry(iOut, iIn, -gEff * reg.dVoutDvin);
                    stampRhs(iOut, iEq);
                    stampEntry(iIn, iOut, -gEff);
                    stampEntry(iIn, iGnd, gEff * (1.0 - reg.dVoutDvin));
                    stampEntry(iIn, iIn, gEff * reg.dVoutDvin);
                    stampRhs(iIn, -iEq);
                    stampG(e.c, e.b, 2e-4); // 5 kOhm internal feedback divider OUT->GND
                    stampG(e.a, e.b, 1e-4 + reg.gQ);
                    stampI(e.a, e.b, reg.iQ - reg.gQ * vin0);
                    break;
                }
                case Element::Kind::SchottkyDiode: {
                    const auto [isEff, nEff] = effectiveSchottkyParams(e);
                    const double nVt = nEff * kVt;
                    const double vd = std::clamp(diodeV[e.id], -80.0, 2.5);
                    const double arg = std::clamp(vd / nVt, -80.0, 45.0);
                    const double id = isEff * (std::exp(arg) - 1.0);
                    const double gd = std::max(isEff * std::exp(arg) / nVt, 1e-12);
                    stampG(e.a, e.b, gd);
                    stampI(e.a, e.b, id - gd * vd);
                    break;
                }
                case Element::Kind::Igbt: {
                    // a = Collector (C), b = Gate (G), c = Emitter (E)
                    const auto [vge0, vce0] = igbtV[e.id];
                    const auto ig = evalIgbt(e, vge0, vce0);
                    const int iC = ix.idx(e.a), iG = ix.idx(e.b), iE = ix.idx(e.c);
                    stampEntry(iC, iC, ig.gce); stampEntry(iC, iG, ig.gm); stampEntry(iC, iE, -(ig.gce + ig.gm));
                    stampEntry(iE, iC, -ig.gce); stampEntry(iE, iG, -ig.gm); stampEntry(iE, iE, ig.gce + ig.gm);
                    const double ieq = ig.ic - ig.gm * vge0 - ig.gce * vce0;
                    stampRhs(iC, -ieq);
                    stampRhs(iE, ieq);
                    stampG(e.a, e.c, 1e-11); // passive C-E leakage (zero offset when OFF)
                    stampG(e.b, e.c, 1e-11); // insulated MOS gate
                    break;
                }
                case Element::Kind::Triac: {
                    // a = MT2, b = MT1, c = Gate (G) — bidirectional quadrants I & III latching thyristor
                    const std::string gInt = e.id + "_TRG";
                    const std::string aInt = e.id + "_TRA";
                    if (!e.c.empty()) {
                        stampG(e.c, gInt, 1.0 / 20.0);
                    } else {
                        stampG(gInt, e.b, 1e-4);
                    }
                    // Bidirectional gate-MT1 junction (anti-parallel diodes)
                    {
                        const double nVtG = 1.8 * kVt;
                        const double vG = std::clamp(scrGateV[e.id], -15.0, 15.0);
                        const double isG = 1e-11;
                        const double ePos = std::exp(std::clamp(vG / nVtG, -80.0, 40.0));
                        const double eNeg = std::exp(std::clamp(-vG / nVtG, -80.0, 40.0));
                        const double iDg = isG * (ePos - eNeg);
                        const double gDg = std::max(isG * (ePos + eNeg) / nVtG, 1e-9);
                        stampG(gInt, e.b, gDg + 1e-5);
                        stampI(gInt, e.b, iDg - gDg * vG);
                    }
                    // Main bidirectional MT2-MT1 channel
                    stampG(e.a, e.b, 1e-7);
                    if (scrLatched[e.id]) {
                        const double rOn = std::max(0.05, e.rOn > 0.0 && e.rOn < 10.0 ? e.rOn : 0.5);
                        stampG(e.a, aInt, 1.0 / rOn);
                        const double nVtA = 1.6 * kVt;
                        const double vA = std::clamp(scrAnodeV[e.id], -10.0, 10.0);
                        const double isA = 1e-12;
                        const double ePos = std::exp(std::clamp(vA / nVtA, -80.0, 40.0));
                        const double eNeg = std::exp(std::clamp(-vA / nVtA, -80.0, 40.0));
                        const double iDa = isA * (ePos - eNeg);
                        const double gDa = std::max(isA * (ePos + eNeg) / nVtA, 1e-9);
                        stampG(aInt, e.b, gDa);
                        stampI(aInt, e.b, iDa - gDa * vA);
                    } else {
                        stampG(e.a, aInt, 1.0);
                    }
                    break;
                }
            }
        }
        if (!gaussSolve(M, x)) {
            sol.ok = sol.converged = false;
            sol.iterations = iter + 1;
            return sol;
        }
        if (retryBjtPn && !std::all_of(x.begin(), x.end(), [](double v){ return std::isfinite(v); })) {
            sol.ok = sol.converged = false;
            sol.iterations = iter + 1;
            return sol;
        }
        // Calcular residuo escalado infinito rho = ||Ax-b|| / (||A||*||x|| + ||b||)
        {
            double maxRes = 0.0, maxA = 0.0, maxX = 0.0, maxB = 0.0;
            for (int r = 0; r < N; ++r) {
                double ax = 0.0, rowSum = 0.0;
                for (int c = 0; c < N; ++c) {
                    ax += M.a[r][c] * x[c];
                    rowSum += std::fabs(M.a[r][c]);
                }
                maxRes = std::max(maxRes, std::fabs(ax - M.b[r]));
                maxA = std::max(maxA, rowSum);
                maxX = std::max(maxX, std::fabs(x[r]));
                maxB = std::max(maxB, std::fabs(M.b[r]));
            }
            const double denom = maxA * maxX + maxB;
            sol.residualNorm = denom > 1e-30 ? (maxRes / denom) : maxRes;
            if (!std::isfinite(denom) || !std::isfinite(sol.residualNorm)) {
                sol.ok = sol.converged = false;
                sol.iterations = iter + 1;
                return sol;
            }
        }
        if (!hasNonlin) break;
        // Newton-Raphson amortiguado con limitación PN logarítmica (Vcrit)
        double maxDelta = 0.0;
        for (const auto& e : elements) {
            if (e.kind == Element::Kind::Diode) {
                const double vnew = x[ix.idx(e.a)] - x[ix.idx(e.b)];
                const double vold = diodeV[e.id];
                const double delta = std::fabs(vnew - vold);
                const double nVt = e.n * kVt;
                const double vcrit = numerics::criticalJunctionVoltage(e.Is, nVt);
                double vnext = numerics::limitJunctionVoltage(vnew, vold, nVt, vcrit);
                vnext = std::clamp(vnext, vold - 2.0, vold + 2.0);
                // An isolated, charged bridge can jitter in common mode when all
                // four junctions are off (C/dt versus pS leakage). In that case
                // check the actual PN current AND the residual of its stamped
                // tangent. Never accept a clipped step or a poor linear solve.
                bool currentSettled = false;
                if (!opts.dc && iter >= 7 && delta >= 1e-8 && delta <= std::min(1e-3, .02 * nVt) &&
                    vnext == vnew && std::max(vold, vnew) <= .1 &&
                    std::min(vold, vnew) >= -100. && nVt > 0. && e.Is > 0. &&
                    sol.residualNorm <= 1e-12) {
                    const double a = std::exp(std::clamp(vold / nVt, -100., 100.));
                    const double b = std::exp(std::clamp(vnew / nVt, -100., 100.));
                    const double dI = e.Is * (b - a);
                    const double g = std::max(e.Is * a / nVt, 1e-12);
                    currentSettled = std::fabs(dI) <= 1e-13 &&
                                     std::fabs(dI - g * (vnew - vold)) <= 1e-15;
                }
                if (!currentSettled) maxDelta = std::max(maxDelta, delta);
                diodeV[e.id] = vnext;
            } else if (e.kind == Element::Kind::Zener) {
                const double vnew = x[ix.idx(e.a)] - x[ix.idx(e.b)];
                double step = vnew - diodeV[e.id];
                maxDelta = std::max(maxDelta, std::fabs(step));
                step = std::clamp(step, -0.45, 0.45);
                diodeV[e.id] += step;
            } else if (e.kind == Element::Kind::BjtNpn || e.kind == Element::Kind::BjtPnp) {
                const double pol = (e.kind == Element::Kind::BjtNpn) ? 1.0 : -1.0;
                const double vbeNew = pol * (x[ix.idx(e.b)] - x[ix.idx(e.c)]);
                const double vbcNew = pol * (x[ix.idx(e.b)] - x[ix.idx(e.a)]);
                const double vbeOld = bjtV[e.id].first;
                const double vbcOld = bjtV[e.id].second;
                double d1 = vbeNew - vbeOld;
                double d2 = vbcNew - vbcOld;
                maxDelta = std::max({maxDelta, std::fabs(d1), std::fabs(d2)});
                if (retryBjtPn) {
                    // Match the effective saturation current used by the BJT stamp.
                    // Limit only the next guess, never the raw residual above.
                    const double isB = (e.Is > 0.0 && e.Is < 1e-11) ? e.Is : 1e-14;
                    const double vcrit = numerics::criticalJunctionVoltage(isB, kVt);
                    const auto next = [vcrit](double v, double old) {
                        const double limited = numerics::limitJunctionVoltage(v, old, kVt, vcrit);
                        return std::clamp(limited, old - 2.0, old + 2.0);
                    };
                    bjtV[e.id] = {next(vbeNew, vbeOld), next(vbcNew, vbcOld)};
                    continue;
                }
                const double minStep1 = (iter >= 12 && vbeNew < -1.5 && vbeOld < -1.5) ? -2.0 : -0.25;
                const double minStep2 = (iter >= 12 && vbcNew < -1.5 && vbcOld < -1.5) ? -2.0 : -0.25;
                bjtV[e.id].first += std::clamp(d1, minStep1, 0.25);
                bjtV[e.id].second += std::clamp(d2, minStep2, 0.25);
            } else if (e.kind == Element::Kind::Nmos) {
                const double vgsNew = x[ix.idx(e.b)] - x[ix.idx(e.c)];
                const double vdsNew = x[ix.idx(e.a)] - x[ix.idx(e.c)];
                double d1 = vgsNew - nmosV[e.id].first;
                double d2 = vdsNew - nmosV[e.id].second;
                maxDelta = std::max({maxDelta, std::fabs(d1), std::fabs(d2)});
                nmosV[e.id].first += std::clamp(d1, -0.6, 0.6);
                nmosV[e.id].second += std::clamp(d2, -1.0, 1.0);
            } else if (e.kind == Element::Kind::OpAmp) {
                const double vdOld = opampDiffV[e.id];
                const double vdNew = x[ix.idx(e.a)] - x[ix.idx(e.b)];
                double step = vdNew - vdOld;
                maxDelta = std::max(maxDelta, std::fabs(step));
                if (vdOld * vdNew < 0.0 && std::fabs(vdOld) > 1e-4) {
                    // Evitar oscilación rail-a-rail cuando el paso cruza la zona lineal estrecha
                    opampDiffV[e.id] = 0.0;
                } else {
                    if (std::fabs(step) > 0.2) step *= 0.5;
                    opampDiffV[e.id] += step;
                }
            } else if (e.kind == Element::Kind::Pmos) {
                const double vsgNew = x[ix.idx(e.c)] - x[ix.idx(e.b)];
                const double vsdNew = x[ix.idx(e.c)] - x[ix.idx(e.a)];
                double d1 = vsgNew - pmosV[e.id].first;
                double d2 = vsdNew - pmosV[e.id].second;
                maxDelta = std::max({maxDelta, std::fabs(d1), std::fabs(d2)});
                pmosV[e.id].first += std::clamp(d1, -0.6, 0.6);
                pmosV[e.id].second += std::clamp(d2, -1.0, 1.0);
            } else if (e.kind == Element::Kind::PvCell) {
                const PvModelParams pm = computePvModelParams(e);
                const std::string pInt = e.id + "_PVINT";
                const double vnew = x[ix.idx(pInt)] - x[ix.idx(e.b)];
                const double vold = diodeV[e.id];
                maxDelta = std::max(maxDelta, std::fabs(vnew - vold));
                const double nVt = pm.nTotal * pm.vtV;
                const double vcrit = numerics::criticalJunctionVoltage(std::max(1e-18, pm.i0A), nVt);
                double vnext = numerics::limitJunctionVoltage(vnew, vold, nVt, vcrit);
                vnext = std::clamp(vnext, vold - 3.0, vold + 3.0);
                diodeV[e.id] = vnext;
            } else if (e.kind == Element::Kind::Scr) {
                const std::string gInt = e.id + "_SCRG";
                const std::string aInt = e.id + "_SCRA";
                const double vgNew = x[ix.idx(gInt)] - x[ix.idx(e.b)];
                const double dvg = vgNew - scrGateV[e.id];
                maxDelta = std::max(maxDelta, std::fabs(dvg));
                scrGateV[e.id] += std::clamp(dvg, -0.3, 0.3);

                const double vak = x[ix.idx(e.a)] - x[ix.idx(e.b)];
                const double iGate = e.c.empty() ? 0.0 : ((x[ix.idx(e.c)] - x[ix.idx(gInt)]) / 20.0);
                const double iGt = std::max(1e-6, e.iGateTrig);
                const double iH = std::max(1e-6, e.iHold);

                if (scrLatched[e.id]) {
                    const double vaNew = x[ix.idx(aInt)] - x[ix.idx(e.b)];
                    const double dva = vaNew - scrAnodeV[e.id];
                    maxDelta = std::max(maxDelta, std::fabs(dva));
                    scrAnodeV[e.id] += std::clamp(dva, -0.3, 0.3);
                    const double iAk = (x[ix.idx(e.a)] - x[ix.idx(aInt)]) / 0.5;
                    if (vak < -0.05 || (iter >= 3 && iAk < iH && iGate < iGt)) {
                        scrLatched[e.id] = false;
                        scrAnodeV[e.id] = 0.0;
                        maxDelta = std::max(maxDelta, 1.0);
                    }
                } else {
                    if (vak > 0.75 && (iGate >= iGt || vak > 400.0)) {
                        scrLatched[e.id] = true;
                        scrAnodeV[e.id] = 0.75;
                        maxDelta = std::max(maxDelta, 1.0);
                    }
                }
            } else if (e.kind == Element::Kind::LogicGate) {
                const double vaNew = x[ix.idx(e.a)], vbNew = x[ix.idx(e.b)];
                double d1 = vaNew - gateV[e.id].first;
                double d2 = vbNew - gateV[e.id].second;
                maxDelta = std::max({maxDelta, std::fabs(d1), std::fabs(d2)});
                const double damp = (iter >= 8) ? 0.5 : 1.0;
                gateV[e.id].first += std::clamp(d1 * damp, -0.8, 0.8);
                gateV[e.id].second += std::clamp(d2 * damp, -0.8, 0.8);
            } else if (e.kind == Element::Kind::JfetN) {
                const double vgsNew = x[ix.idx(e.b)] - x[ix.idx(e.c)];
                const double vdsNew = x[ix.idx(e.a)] - x[ix.idx(e.c)];
                double d1 = vgsNew - jfetV[e.id].first;
                double d2 = vdsNew - jfetV[e.id].second;
                maxDelta = std::max({maxDelta, std::fabs(d1), std::fabs(d2)});
                jfetV[e.id].first += std::clamp(d1, -0.35, 0.35);
                jfetV[e.id].second += std::clamp(d2, -1.0, 1.0);
            } else if (e.kind == Element::Kind::Varactor) {
                const double vnew = x[ix.idx(e.a)] - x[ix.idx(e.b)];
                const double vold = diodeV[e.id];
                maxDelta = std::max(maxDelta, std::fabs(vnew - vold));
                const double nVt = std::max(0.5, e.n) * kVt;
                const double vcrit = numerics::criticalJunctionVoltage(e.Is, nVt);
                double vnext = numerics::limitJunctionVoltage(vnew, vold, nVt, vcrit);
                diodeV[e.id] = std::clamp(vnext, vold - 2.0, vold + 2.0);
            } else if (e.kind == Element::Kind::Photodiode) {
                const std::string pInt = e.id + "_PDINT";
                const double vnew = x[ix.idx(pInt)] - x[ix.idx(e.b)];
                const double vold = diodeV[e.id];
                maxDelta = std::max(maxDelta, std::fabs(vnew - vold));
                const double nVt = std::max(0.5, e.n) * kVt;
                const double vcrit = numerics::criticalJunctionVoltage(e.Is, nVt);
                double vnext = numerics::limitJunctionVoltage(vnew, vold, nVt, vcrit);
                diodeV[e.id] = std::clamp(vnext, vold - 2.0, vold + 2.0);
            } else if (e.kind == Element::Kind::TunnelDiode) {
                const double vnew = x[ix.idx(e.a)] - x[ix.idx(e.b)];
                const double dv = vnew - diodeV[e.id];
                maxDelta = std::max(maxDelta, std::fabs(dv));
                diodeV[e.id] += std::clamp(dv, -0.04, 0.04);
            } else if (e.kind == Element::Kind::AnalogSwitch) {
                const double vcNew = x[ix.idx(e.c)];
                const double dv = vcNew - swCtrlV[e.id];
                maxDelta = std::max(maxDelta, std::fabs(dv));
                swCtrlV[e.id] += std::clamp(dv, -0.8, 0.8);
            } else if (e.kind == Element::Kind::Regulator) {
                const double vinNew = x[ix.idx(e.a)] - x[ix.idx(e.b)];
                const double voutNew = x[ix.idx(e.c)] - x[ix.idx(e.b)];
                const double dvIn = vinNew - regVinV[e.id];
                const double dvOut = voutNew - regVoutV[e.id];
                maxDelta = std::max({maxDelta, std::fabs(dvIn), std::fabs(dvOut)});
                regVinV[e.id] += std::clamp(dvIn, -3.0, 3.0);
                regVoutV[e.id] += std::clamp(dvOut, -3.0, 3.0);
            } else if (e.kind == Element::Kind::SchottkyDiode) {
                const auto [isEff, nEff] = effectiveSchottkyParams(e);
                const double vnew = x[ix.idx(e.a)] - x[ix.idx(e.b)];
                const double vold = diodeV[e.id];
                maxDelta = std::max(maxDelta, std::fabs(vnew - vold));
                const double nVt = nEff * kVt;
                const double vcrit = numerics::criticalJunctionVoltage(isEff, nVt);
                double vnext = numerics::limitJunctionVoltage(vnew, vold, nVt, vcrit);
                diodeV[e.id] = std::clamp(vnext, vold - 1.5, vold + 1.5);
            } else if (e.kind == Element::Kind::Igbt) {
                const double vgeNew = x[ix.idx(e.b)] - x[ix.idx(e.c)];
                const double vceNew = x[ix.idx(e.a)] - x[ix.idx(e.c)];
                const double d1 = vgeNew - igbtV[e.id].first;
                const double d2 = vceNew - igbtV[e.id].second;
                maxDelta = std::max({maxDelta, std::fabs(d1), std::fabs(d2)});
                igbtV[e.id].first += std::clamp(d1, -0.6, 0.6);
                igbtV[e.id].second += std::clamp(d2, -0.8, 0.8);
            } else if (e.kind == Element::Kind::Triac) {
                const std::string gInt = e.id + "_TRG";
                const std::string aInt = e.id + "_TRA";
                const double vgNew = x[ix.idx(gInt)] - x[ix.idx(e.b)];
                const double dvg = vgNew - scrGateV[e.id];
                maxDelta = std::max(maxDelta, std::fabs(dvg));
                scrGateV[e.id] += std::clamp(dvg, -0.35, 0.35);

                const double vmt = x[ix.idx(e.a)] - x[ix.idx(e.b)];
                const double iGate = e.c.empty() ? 0.0 : ((x[ix.idx(e.c)] - x[ix.idx(gInt)]) / 20.0);
                const double iGt = std::max(1e-6, e.iGateTrig);
                const double iH = std::max(1e-6, e.iHold);
                const double rOn = std::max(0.05, e.rOn > 0.0 && e.rOn < 10.0 ? e.rOn : 0.5);

                if (scrLatched[e.id]) {
                    const double vaNew = x[ix.idx(aInt)] - x[ix.idx(e.b)];
                    const double dva = vaNew - scrAnodeV[e.id];
                    maxDelta = std::max(maxDelta, std::fabs(dva));
                    scrAnodeV[e.id] += std::clamp(dva, -0.35, 0.35);
                    const double iMt = (x[ix.idx(e.a)] - x[ix.idx(aInt)]) / rOn;
                    // Commutate OFF on zero-crossing (coarse-step polarity flip) or when converged |iMt| < iHold
                    const std::string traKey = e.id + "_TRA";
                    const double prevPol = (opts.diodeGuess && opts.diodeGuess->count(traKey)) ? opts.diodeGuess->at(traKey) : 0.0;
                    const bool crossedZero = (prevPol * vmt < -1e-4) && (std::fabs(iGate) < iGt);
                    if (crossedZero || (iter >= 6 && std::fabs(dva) < 1e-3 && std::fabs(iMt) < iH && std::fabs(iGate) < iGt)) {
                        scrLatched[e.id] = false;
                        scrAnodeV[e.id] = 0.0;
                        maxDelta = std::max(maxDelta, 1.0);
                    }
                } else {
                    if (std::fabs(vmt) > 0.9 && (std::fabs(iGate) >= iGt || std::fabs(vmt) > 400.0)) {
                        scrLatched[e.id] = true;
                        scrAnodeV[e.id] = (vmt >= 0.0) ? 0.85 : -0.85;
                        maxDelta = std::max(maxDelta, 1.0);
                    }
                }
            }
        }
        if (maxDelta < 1e-8 && iter >= 1) { converged = true; break; }
        converged = false;
    }
    // Only after an exhausted Newton pass containing BJTs: one cold restart
    // using SPICE pnjlim limiting (helps high reverse-Vbc single-supply stages
    // in both DC and transient initial/step passes without perturbing converged solves).
    if (!converged && !bjtV.empty() && !retryBjtPn) {
        auto retry = solveLinear(elements, t, opts, true);
        if (retry.ok && retry.converged && std::isfinite(retry.residualNorm)) {
            retry.iterations += iter; // first pass exhausted its loop
            return retry;
        }
    }
    sol.ok = true;
    sol.converged = converged;
    sol.iterations = std::min(iter + 1, maxIter);
    sol.diodeV = diodeV;
    for (const auto& e : elements) {
        if (e.kind == Element::Kind::Triac) {
            sol.diodeV[e.id + "_TRA"] = scrLatched[e.id] ? scrAnodeV[e.id] : 0.0;
        }
    }
    sol.scrLatched = scrLatched;
    for (const auto& [name, i] : ix.nodes) sol.nodeV[name] = x[i];
    for (size_t j = 0; j < ix.vsrc.size(); ++j) sol.branch[ix.vsrc[j]->id] = x[n + static_cast<int>(j)];
    for (const auto& [id, col] : ix.extraBranch) sol.branch[id] = x[col];
    for (const auto& [id, col] : ix.senseBranch) sol.branch[id + "_SENSE"] = x[col];
    for (const auto& [id, col] : ix.trafoPriBranch) sol.branch[id + "_P"] = x[col];
    for (const auto& [id, col] : ix.trafoSecBranch) sol.branch[id + "_S"] = x[col];
    return sol;
}

// CV/CC: re-resuelve sustituyendo la fuente limitada por una fuente de corriente.
Solution solveWithLimits(const std::vector<Element>& elements, double t, const LinSolveOpts& opts,
                         std::map<std::string, double>& limitedSignedCurrents, int& pass) {
    std::vector<Element> els = elements;
    // Recuerdan los Element* de vsrc dentro de solveLinear corresponden a `els`;
    // al sustituir, reconstruimos el vector y volvemos a resolver.
    // A current limit chosen from an unconverged CV iterate is not a valid
    // operating point, even if the subsequent CC solve happens to converge.
    pass = 0;
    Solution sol = solveLinear(els, t, opts);
    if (!sol.ok || !sol.converged) return sol;
    std::vector<std::string> limitedAll;
    for (int round = 0; round < 4; ++round) {
        bool changed = false;
        std::vector<Element> next;
        next.reserve(els.size());
        for (auto e : els) {
            bool alreadyLimited = std::find(limitedAll.begin(), limitedAll.end(), e.id) != limitedAll.end();
            if (e.kind == Element::Kind::VSource && e.ilimit && !alreadyLimited) {
                const double supplied = -(sol.branch.count(e.id) ? sol.branch.at(e.id) : 0.0);
                if (std::fabs(supplied) > *e.ilimit) {
                    const double signedLim = std::copysign(*e.ilimit, supplied);
                    Element is;
                    is.id = e.id; is.kind = Element::Kind::ISource; is.a = e.a; is.b = e.b;
                    is.I = -signedLim; // entregar signedLim por `a` (preserva signo si actua como sumidero)
                    limitedSignedCurrents[e.id] = signedLim;
                    next.push_back(is);
                    limitedAll.push_back(e.id);
                    changed = true;
                    continue;
                }
            }
            next.push_back(e);
        }
        if (!changed) break;
        els = next;
        ++pass;
        sol = solveLinear(els, t, opts);
        if (!sol.ok || !sol.converged) break;
    }
    sol.limited = limitedAll;
    return sol;
}

std::map<std::string, double> elementCurrents(const std::vector<Element>& elements, const Solution& sol,
                                              const std::map<std::string, double>* capV,
                                              const std::map<std::string, double>* indI, double dt) {
    std::map<std::string, double> out;
    for (const auto& e : elements) {
        const double va = sol.V(e.a), vb = sol.V(e.b);
        switch (e.kind) {
            case Element::Kind::Resistor: out[e.id] = (va - vb) / e.R; break;
            case Element::Kind::Capacitor: {
                const double vp = (capV && capV->count(e.id)) ? capV->at(e.id) : 0.0;
                out[e.id] = dt > 0 ? e.C * ((va - vb) - vp) / dt : 0.0;
                break;
            }
            case Element::Kind::Inductor: {
                const double ip = (indI && indI->count(e.id)) ? indI->at(e.id) : 0.0;
                out[e.id] = dt > 0 ? ip + (dt / e.L) * (va - vb) : (va - vb) * 1e5;
                break;
            }
            case Element::Kind::Diode: {
                const double arg = std::max(-100.0, std::min(100.0, (va - vb) / (e.n * kVt)));
                out[e.id] = e.Is * (std::exp(arg) - 1.0);
                break;
            }
            case Element::Kind::Zener: {
                const double vd = va - vb;
                const double vz = std::max(1.5, e.Vz);
                const double argF = std::clamp(vd / (e.n * kVt), -80.0, 45.0);
                const double argR = std::clamp((-vd - vz) / (2.0 * kVt), -80.0, 40.0);
                out[e.id] = e.Is * (std::exp(argF) - 1.0) - 1e-3 * std::exp(argR);
                break;
            }
            case Element::Kind::BjtNpn:
            case Element::Kind::BjtPnp: {
                const double pol = (e.kind == Element::Kind::BjtNpn) ? 1.0 : -1.0;
                const double isB = (e.Is > 0.0 && e.Is < 1e-11) ? e.Is : 1e-14;
                const double vc = sol.V(e.a), vb2 = sol.V(e.b), ve = sol.V(e.c);
                const double vbe = pol * (vb2 - ve), vbc = pol * (vb2 - vc);
                const double iF = isB * (std::exp(std::clamp(vbe / kVt, -80.0, 38.0)) - 1.0);
                const double iR = isB * (std::exp(std::clamp(vbc / kVt, -80.0, 38.0)) - 1.0);
                out[e.id] = pol * (iF - iR * (1.0 + 1.0 / std::max(0.5, e.betaR))); // I_C
                break;
            }
            case Element::Kind::Nmos: {
                const double vd = sol.V(e.a), vg = sol.V(e.b), vs = sol.V(e.c);
                const double vgs = vg - vs, vds = vd - vs;
                if (vds >= 0.0 && vgs > e.vth) {
                    const double vov = vgs - e.vth;
                    out[e.id] = (vds < vov)
                        ? e.kp * (vov * vds - 0.5 * vds * vds) * (1.0 + e.lambda * vds)
                        : 0.5 * e.kp * vov * vov * (1.0 + e.lambda * vds);
                } else {
                    out[e.id] = 0.0;
                }
                break;
            }
            case Element::Kind::Pmos: {
                const double vd = sol.V(e.a), vg = sol.V(e.b), vs = sol.V(e.c);
                const double vtp = std::fabs(e.vth);
                const double vsg = vs - vg, vsd = vs - vd;
                if (vsd >= 0.0 && vsg > vtp) {
                    const double vov = vsg - vtp;
                    const double isd = (vsd < vov)
                        ? e.kp * (vov * vsd - 0.5 * vsd * vsd) * (1.0 + e.lambda * vsd)
                        : 0.5 * e.kp * vov * vov * (1.0 + e.lambda * vsd);
                    out[e.id] = -isd; // flujo a(D)->c(S) es -I_SD
                } else {
                    out[e.id] = 0.0;
                }
                break;
            }
            case Element::Kind::Vcvs:
            case Element::Kind::Ccvs:
                out[e.id] = -(sol.branch.count(e.id) ? sol.branch.at(e.id) : 0.0);
                break;
            case Element::Kind::Vccs:
                out[e.id] = e.gain * (sol.V(e.c) - sol.V(e.d));
                break;
            case Element::Kind::Cccs: {
                double ictrl = 0.0;
                if (sol.branch.count(e.id + "_SENSE")) ictrl = sol.branch.at(e.id + "_SENSE");
                else if (!e.ctrlId.empty() && sol.branch.count(e.ctrlId)) ictrl = sol.branch.at(e.ctrlId);
                out[e.id] = e.gain * ictrl;
                break;
            }
            case Element::Kind::Transformer:
                out[e.id] = sol.branch.count(e.id + "_P") ? sol.branch.at(e.id + "_P") : 0.0;
                break;
            case Element::Kind::Scr: {
                const std::string aInt = e.id + "_SCRA";
                const bool on = sol.scrLatched.count(e.id) && sol.scrLatched.at(e.id);
                out[e.id] = on ? ((sol.V(e.a) - sol.V(aInt)) / 0.5) : ((va - vb) * 1e-7);
                break;
            }
            case Element::Kind::PvCell: {
                const PvModelParams pm = computePvModelParams(e);
                const std::string pInt = e.id + "_PVINT";
                // Corriente entregada al circuito exterior por el terminal positivo a: (V_int - V_a)/Rs
                out[e.id] = (sol.V(pInt) - va) / pm.rSeriesOhm;
                break;
            }
            case Element::Kind::OpAmp: {
                const double vp = sol.V(e.a), vn = sol.V(e.b), vo = sol.V(e.c);
                const double vcc = e.d.empty() ? 15.0 : sol.V(e.d);
                const double vee = e.e.empty() ? -15.0 : sol.V(e.e);
                const double vMid = 0.5 * ((vcc - e.vDrop) + (vee + e.vDrop));
                const double vSpan = std::max(0.05, 0.5 * ((vcc - e.vDrop) - (vee + e.vDrop)));
                const double vTgt = vMid + vSpan * std::tanh(std::clamp(e.gain * (vp - vn) / vSpan, -30.0, 30.0));
                out[e.id] = (vTgt - vo) / std::max(1.0, e.rout);
                break;
            }
            case Element::Kind::LogicGate:
            case Element::Kind::Ne555:
                out[e.id] = 0.0;
                break;
            case Element::Kind::ISource: out[e.id] = e.I; break;
            case Element::Kind::VSource: out[e.id] = -(sol.branch.count(e.id) ? sol.branch.at(e.id) : 0.0); break;
            case Element::Kind::JfetN: {
                const double vp = -std::max(0.1, std::fabs(e.vth));
                const double beta = std::max(1e-7, e.kp);
                const double vgs = sol.V(e.b) - sol.V(e.c);
                const double vds = sol.V(e.a) - sol.V(e.c);
                if (vds >= 0.0 && vgs > vp) {
                    const double vov = vgs - vp;
                    out[e.id] = (vds < vov)
                        ? beta * (2.0 * vov * vds - vds * vds) * (1.0 + e.lambda * vds)
                        : beta * vov * vov * (1.0 + e.lambda * vds);
                } else {
                    out[e.id] = 0.0;
                }
                break;
            }
            case Element::Kind::Varactor: {
                const double vd = va - vb;
                const double arg = std::clamp(vd / (std::max(0.5, e.n) * kVt), -80.0, 45.0);
                double cur = e.Is * (std::exp(arg) - 1.0);
                if (dt > 0.0) {
                    const double vp = (capV && capV->count(e.id)) ? capV->at(e.id) : 0.0;
                    cur += junctionCapacitance(e, vd) * (vd - vp) / dt;
                }
                out[e.id] = cur;
                break;
            }
            case Element::Kind::Photodiode: {
                const std::string pInt = e.id + "_PDINT";
                const double rs = std::max(0.1, e.rSeries > 0.0 ? e.rSeries : 5.0);
                out[e.id] = (va - sol.V(pInt)) / rs;
                break;
            }
            case Element::Kind::TunnelDiode: {
                out[e.id] = evalTunnelDiode(e, va - vb).first;
                break;
            }
            case Element::Kind::AnalogSwitch: {
                const double vdd = e.d.empty() ? 5.0 : sol.V(e.d);
                const double vss = e.e.empty() ? 0.0 : sol.V(e.e);
                const double s = 0.5 * (1.0 + std::tanh(std::clamp((sol.V(e.c) - 0.5 * (vdd + vss)) / 0.15, -20.0, 20.0)));
                const double gSw = s / std::max(1.0, e.rOn) + (1.0 - s) / std::max(1e3, e.rOff);
                out[e.id] = gSw * (va - vb);
                break;
            }
            case Element::Kind::Regulator: {
                const double vin = sol.V(e.a) - sol.V(e.b);
                const double vout = sol.V(e.c) - sol.V(e.b);
                const auto reg = evalRegulator(e, vin);
                const double rOut = std::max(0.01, (e.rout > 0.0 && e.rout < 5.0) ? e.rout : 0.02);
                const double vErr = reg.vOutRel - vout;
                const double iPass = (vErr > 0.0) ? ((vErr * vErr) / ((vErr + 0.002) * rOut)) : 0.0;
                out[e.id] = iPass - vout * 2e-4;
                break;
            }
            case Element::Kind::SchottkyDiode: {
                const auto [isEff, nEff] = effectiveSchottkyParams(e);
                const double arg = std::clamp((va - vb) / (nEff * kVt), -80.0, 45.0);
                out[e.id] = isEff * (std::exp(arg) - 1.0);
                break;
            }
            case Element::Kind::Igbt: {
                const double vge = sol.V(e.b) - sol.V(e.c);
                const double vce = sol.V(e.a) - sol.V(e.c);
                out[e.id] = evalIgbt(e, vge, vce).ic;
                break;
            }
            case Element::Kind::Triac: {
                const std::string aInt = e.id + "_TRA";
                const bool on = sol.scrLatched.count(e.id) && sol.scrLatched.at(e.id);
                const double rOn = std::max(0.05, e.rOn > 0.0 && e.rOn < 10.0 ? e.rOn : 0.5);
                out[e.id] = on ? ((sol.V(e.a) - sol.V(aInt)) / rOn) : ((va - vb) * 1e-7);
                break;
            }
        }
    }
    return out;
}

} // namespace

double sourceValue(const Element& el, double t) {
    const SourceDesc& s = el.source;
    const double rip = (s.rippleVrms > 0.0 && t > 0.0)
        ? (s.rippleVrms * 1.41421356237 * std::sin(2.0 * M_PI * 120.0 * t))
        : 0.0;
    switch (s.type) {
        case SourceDesc::Type::Dc: return s.value + rip;
        case SourceDesc::Type::Step: return (t >= s.t0 ? s.v1 : s.v0) + rip;
        case SourceDesc::Type::Sine: case SourceDesc::Type::Square: case SourceDesc::Type::Pulse:
        case SourceDesc::Type::Triangle: case SourceDesc::Type::Ramp: case SourceDesc::Type::Noise:
        case SourceDesc::Type::Arb: case SourceDesc::Type::Harmonic: {
            const bool hasAdvanced = (s.modMode != SourceDesc::ModMode::None) || s.sweepOn || s.burstOn;
            double tEff = t;
            double phaseOffsetDeg = s.phaseDeg;
            if (hasAdvanced && s.burstOn) {
                if (s.trigSource == "MAN" && s.manualTrigSeq <= 0) {
                    return s.offset;
                }
                phaseOffsetDeg += s.burstPhaseDeg;
                if (s.burstMode == "GAT") {
                    const double period = std::max(1e-9, s.burstPeriodS);
                    const double tIn = std::fmod(std::max(0.0, t), period);
                    const bool gateHigh = tIn < 0.5 * period;
                    if (gateHigh != s.gatePolarityPos) return s.offset;
                    tEff = tIn;
                } else if (s.burstMode != "INF") {
                    const double period = std::max(1e-9, s.burstPeriodS);
                    const double tPos = std::max(0.0, t);
                    const double tInPeriod = std::fmod(tPos, period);
                    const double activeDur = static_cast<double>(std::max(1, s.burstCycles)) / std::max(1e-9, s.freq);
                    if (tInPeriod >= activeDur) return s.offset;
                    tEff = tInPeriod;
                }
            }
            double cycles = s.freq * tEff;
            double amp = s.vpp / 2.0;
            double duty = s.duty;
            if (hasAdvanced && s.sweepOn) {
                if (s.trigSource == "MAN" && s.manualTrigSeq <= 0) {
                    cycles = std::max(1e-3, s.sweepStartHz) * tEff;
                } else {
                    const double swT = std::max(1e-9, s.sweepTimeS);
                    const double retT = std::max(0.0, s.sweepRetTimeS);
                    const double holdT = std::max(0.0, s.sweepHoldTimeS);
                    const double totalT = swT + holdT + retT;
                    const double tMod = std::fmod(std::max(0.0, tEff), totalT);
                    const double f0 = std::max(1e-3, s.sweepStartHz);
                    const double f1 = std::max(1e-3, s.sweepStopHz);
                    if (tMod <= swT) {
                        if (s.sweepLog && std::fabs(f1 - f0) > 1e-12) {
                            const double k = std::log(f1 / f0) / swT;
                            cycles = f0 * (std::exp(k * tMod) - 1.0) / k;
                        } else {
                            cycles = f0 * tMod + 0.5 * ((f1 - f0) / swT) * tMod * tMod;
                        }
                    } else if (tMod <= swT + holdT) {
                        cycles = f1 * (tMod - swT);
                    } else {
                        const double tr = tMod - swT - holdT;
                        cycles = f1 * tr + 0.5 * ((f0 - f1) / std::max(1e-9, retT)) * tr * tr;
                    }
                }
            } else if (hasAdvanced && s.modMode != SourceDesc::ModMode::None) {
                const double fm = std::max(1e-3, s.modFreqHz);
                const double modFrac = std::fmod(std::max(0.0, fm * tEff), 1.0);
                const double modPhase = 2.0 * M_PI * fm * tEff;
                double modWave = std::sin(modPhase);
                if (s.modShape == "square") modWave = (modFrac < 0.5) ? 1.0 : -1.0;
                else if (s.modShape == "ramp") modWave = -1.0 + 2.0 * modFrac;
                else if (s.modShape == "noise") {
                    const long long nn = static_cast<long long>(std::floor(fm * tEff * 31.0)) + s.seed * 73LL;
                    const double h = std::sin(static_cast<double>(nn) * 127.1 + 19.3) * 43758.5453;
                    modWave = 2.0 * ((h - std::floor(h)) - 0.5);
                }
                const long long symIdx = static_cast<long long>(std::floor(std::max(0.0, tEff * fm)));
                switch (s.modMode) {
                    case SourceDesc::ModMode::AM: {
                        const double m = std::clamp(s.modDepthPct / 100.0, 0.0, 1.2);
                        amp = amp * (1.0 + m * modWave) / (1.0 + m);
                        break;
                    }
                    case SourceDesc::ModMode::DSBAM: {
                        const double m = std::clamp(s.modDepthPct / 100.0, 0.0, 1.2);
                        amp = amp * std::clamp(m, 0.0, 1.0) * modWave;
                        break;
                    }
                    case SourceDesc::ModMode::FM: {
                        const double beta = s.fmDevHz / (2.0 * M_PI * fm);
                        cycles = s.freq * tEff + beta * (1.0 - std::cos(modPhase));
                        break;
                    }
                    case SourceDesc::ModMode::PM: {
                        cycles = s.freq * tEff + (s.pmDevDeg / 360.0) * modWave;
                        break;
                    }
                    case SourceDesc::ModMode::ASK: {
                        amp = (modFrac < 0.5) ? (s.vpp / 2.0) : (std::max(0.0, s.askAmpVpp) / 2.0);
                        break;
                    }
                    case SourceDesc::ModMode::FSK: {
                        const double tPos = std::max(0.0, tEff);
                        const double x = tPos * fm;
                        const double n = std::floor(x);
                        const double tail = x - n;
                        const double hopSec = std::clamp((0.5 * n + std::max(0.0, tail - 0.5)) / fm, 0.0, tPos);
                        cycles = s.fskHopFreqHz * hopSec + s.freq * (tPos - hopSec);
                        break;
                    }
                    case SourceDesc::ModMode::FSK3: {
                        const int slot = static_cast<int>(symIdx % 3);
                        const double fCur = (slot == 0) ? s.freq : (slot == 1 ? s.fskHopFreqHz : s.fskHop2FreqHz);
                        cycles = fCur * tEff;
                        break;
                    }
                    case SourceDesc::ModMode::FSK4: {
                        const int slot = static_cast<int>(symIdx % 4);
                        const double fCur = (slot == 0) ? s.freq : (slot == 1 ? s.fskHopFreqHz : (slot == 2 ? s.fskHop2FreqHz : s.fskHop3FreqHz));
                        cycles = fCur * tEff;
                        break;
                    }
                    case SourceDesc::ModMode::PSK:
                    case SourceDesc::ModMode::BPSK: {
                        if (modFrac >= 0.5) phaseOffsetDeg += s.pmDevDeg;
                        break;
                    }
                    case SourceDesc::ModMode::QPSK: {
                        static constexpr double kQpskPhases[4] = {45.0, 135.0, 225.0, 315.0};
                        phaseOffsetDeg += kQpskPhases[symIdx & 3];
                        break;
                    }
                    case SourceDesc::ModMode::OSK: {
                        const double tSym = std::fmod(std::max(0.0, tEff), 1.0 / fm);
                        if (tSym > std::max(1e-9, s.oskTimeS)) return s.offset;
                        break;
                    }
                    case SourceDesc::ModMode::PWM: {
                        duty = std::clamp(s.duty + s.pwmDevDuty * modWave, 0.01, 0.99);
                        break;
                    }
                    case SourceDesc::ModMode::None:
                        break;
                }
            }
            double frac = cycles + phaseOffsetDeg / 360.0;
            frac -= std::floor(frac);
            if (s.type == SourceDesc::Type::Sine) return s.offset + amp * std::sin(2 * M_PI * frac);
            if (s.type == SourceDesc::Type::Square) {
                const double d = std::clamp(duty, 0.01, 0.99);
                return s.offset + (frac < d ? amp : -amp);
            }
            if (s.type == SourceDesc::Type::Pulse) {
                const double d = std::clamp(duty, 0.001, 0.999);
                const double periodS = 1.0 / std::max(1e-6, s.freq);
                const double leadF = std::clamp(s.leadEdgeS / periodS, 0.0, d * 0.45);
                const double trailF = std::clamp(s.trailEdgeS / periodS, 0.0, (1.0 - d) * 0.45);
                if (leadF > 1e-9 && frac < leadF)
                    return s.offset - amp + 2.0 * amp * (frac / leadF);
                if (frac < d) return s.offset + amp;
                if (trailF > 1e-9 && frac < d + trailF)
                    return s.offset + amp - 2.0 * amp * ((frac - d) / trailF);
                return s.offset - amp;
            }
            if (s.type == SourceDesc::Type::Triangle) {
                const double d = duty <= 0.0 || duty >= 1.0 ? 0.5 : duty;
                return s.offset + (frac < d ? -amp + 2 * amp * (frac / d) : amp - 2 * amp * ((frac - d) / (1 - d)));
            }
            if (s.type == SourceDesc::Type::Ramp) {
                const double sym = std::clamp(s.rampSymmetry, 0.0, 1.0);
                if (sym >= 0.999) return s.offset - amp + 2.0 * amp * frac;
                if (sym <= 0.001) return s.offset + amp - 2.0 * amp * frac;
                return s.offset + (frac < sym ? (-amp + 2.0 * amp * (frac / sym))
                                              : (amp - 2.0 * amp * ((frac - sym) / (1.0 - sym))));
            }
            if (s.type == SourceDesc::Type::Harmonic) {
                double y = std::sin(2.0 * M_PI * frac);
                const int ord = std::clamp(s.harmonicOrder, 2, 16);
                const double phRad = s.harmonicPhaseDeg * M_PI / 180.0;
                double norm = 1.0;
                for (int k = 2; k <= ord; ++k) {
                    const bool include = (s.harmonicType == "EVEN") ? (k % 2 == 0)
                                       : (s.harmonicType == "ODD")  ? (k % 2 == 1) : true;
                    if (!include) continue;
                    const double ak = std::clamp(s.harmonicAmpRatio, 0.0, 1.0) / static_cast<double>(k - 1);
                    y += ak * std::sin(2.0 * M_PI * k * frac + phRad);
                    norm += ak;
                }
                return s.offset + amp * (y / std::max(1.0, norm));
            }
            if (s.type == SourceDesc::Type::Arb) {
                double y = 0.0;
                if (s.arbPreset == "expfall") {
                    y = 2.0 * std::exp(-5.0 * frac) - 1.0;
                } else if (s.arbPreset == "exprise") {
                    y = 1.0 - 2.0 * std::exp(-5.0 * frac);
                } else if (s.arbPreset == "gauss") {
                    const double u = (frac - 0.5) * 6.0;
                    y = 2.0 * std::exp(-0.5 * u * u) - 1.0;
                } else if (s.arbPreset == "haversine") {
                    y = -std::cos(2.0 * M_PI * frac);
                } else if (s.arbPreset == "lorentz") {
                    const double u = (frac - 0.5) * 8.0;
                    y = 2.0 / (1.0 + u * u) - 1.0;
                } else if (s.arbPreset == "dualtone") {
                    y = 0.5 * (std::sin(2.0 * M_PI * frac) + std::sin(6.0 * M_PI * frac));
                } else if (s.arbPreset == "ecg") {
                    // Synthetic P-QRS-T cardiac complex over [0,1)
                    auto g = [&](double c, double w, double a) {
                        const double u = (frac - c) / w;
                        return a * std::exp(-0.5 * u * u);
                    };
                    y = g(0.20, 0.035, 0.18) + g(0.37, 0.012, -0.15) + g(0.40, 0.014, 1.0)
                        + g(0.43, 0.013, -0.28) + g(0.66, 0.055, 0.30);
                } else { // "sinc"
                    const double x = (frac - 0.5) * 12.0 * M_PI;
                    y = (std::fabs(x) < 1e-6) ? 1.0 : (std::sin(x) / x);
                }
                return s.offset + amp * std::clamp(y, -1.0, 1.0);
            }
            const long long nn = static_cast<long long>(std::floor(s.freq * tEff * 97.0)) + s.seed * 131LL;
            const double h = std::sin(static_cast<double>(nn) * 127.1 + s.seed * 311.7) * 43758.5453;
            return s.offset + amp * 2.0 * ((h - std::floor(h)) - 0.5);
        }
    }
    return 0.0;
}

Solution solveDC(const std::vector<Element>& elements) {
    LinSolveOpts opts; opts.dc = true;
    std::map<std::string, double> limSigned;
    int pass = 0;
    Solution sol = solveWithLimits(elements, 0.0, opts, limSigned, pass);
    if (!sol.ok || !sol.converged) {
        sol.ok = false;
        return sol;
    }
    sol.currents = elementCurrents(elements, sol, nullptr, nullptr, 0.0);
    for (const auto& [id, current] : limSigned) sol.currents[id] = current;
    if (!std::all_of(sol.currents.begin(), sol.currents.end(),
                     [](const auto& entry) { return std::isfinite(entry.second); }))
        sol.ok = sol.converged = false;
    return sol;
}

static TransientResult solveTransientCore(const std::vector<Element>& elements, double tEnd, int steps,
                                          const std::vector<std::string>& watchNodes,
                                          const std::vector<std::string>& watchElements,
                                          SourceDesc* driven, const double* samples) {
    const auto failure = [](const std::string& reason) {
        // Never expose a padded prefix or a provisional state as an acquisition.
        TransientResult failed;
        failed.error = reason;
        failed.final.converged = false;
        return failed;
    };
    if (steps <= 0 || steps == (std::numeric_limits<int>::max)() ||
        !std::isfinite(tEnd) || !(tEnd / steps > 0.0))
        return failure("MNA: malla temporal invalida");
    TransientResult tr;
    tr.tEnd = tEnd; tr.steps = steps; tr.dt = tEnd / steps;
    for (const auto& w : watchNodes) tr.traces[w].assign(steps + 1, 0.0);
    for (const auto& id : watchElements) tr.elemTraces[id].assign(steps + 1, 0.0);
    for (const auto& e : elements)
        if (e.kind == Element::Kind::VSource || e.kind == Element::Kind::ISource)
            tr.srcTraces[e.id].assign(steps + 1, 0.0);

    std::map<std::string, double> capV, indI, diodeGuess;
    std::map<std::string, bool> ne555High;
    std::map<std::string, std::pair<double, double>> trafoI;
    std::map<std::string, bool> scrState;
    for (const auto& e : elements) {
        if (e.kind == Element::Kind::Capacitor || e.kind == Element::Kind::Varactor ||
            e.kind == Element::Kind::Photodiode || e.kind == Element::Kind::AnalogSwitch) capV[e.id] = e.v0;
        if (e.kind == Element::Kind::Inductor) indI[e.id] = e.i0;
        if (e.kind == Element::Kind::Ne555) ne555High[e.id] = true;
        if (e.kind == Element::Kind::Transformer) trafoI[e.id] = {0.0, 0.0};
        if (e.kind == Element::Kind::Scr || e.kind == Element::Kind::Triac) scrState[e.id] = false;
    }
    LinSolveOpts opts;
    opts.dt = tr.dt;
    opts.capState = &capV;
    opts.indState = &indI;
    opts.diodeGuess = &diodeGuess;
    opts.ne555State = &ne555High;
    opts.trafoState = &trafoI;
    opts.scrState = &scrState;
    std::map<std::string, double> limSigned;
    for (int s = 0; s <= steps; ++s) {
        const double t = s * tr.dt;
        // Freeze one drive value for all Newton/limiting retries at this instant.
        if (driven) driven->value = samples[s];
        limSigned.clear();
        int pass = 0;
        Solution sol = solveWithLimits(elements, t, opts, limSigned, pass);
        const auto reject = [&](const char* why) {
            return failure("MNA k=" + std::to_string(s) + " pass=" + std::to_string(pass) +
                           " " + why + " t=" + std::to_string(t) + " s");
        };
        if (!sol.ok) return reject("matriz singular o no finita");
        if (!sol.converged) return reject("Newton sin convergencia");
        for (const auto& id : sol.limited)
            if (std::find(tr.limited.begin(), tr.limited.end(), id) == tr.limited.end()) tr.limited.push_back(id);
        diodeGuess = sol.diodeV;
        for (const auto& [sid, latched] : sol.scrLatched) scrState[sid] = latched;
        for (const auto& w : watchNodes) tr.traces[w][s] = sol.V(w);
        for (const auto& e : elements) {
            if (e.kind == Element::Kind::VSource)
                tr.srcTraces[e.id][s] = limSigned.contains(e.id) ? limSigned.at(e.id) : -sol.branch.at(e.id);
            else if (e.kind == Element::Kind::ISource)
                tr.srcTraces[e.id][s] = e.I;
        }
        if (!watchElements.empty()) {
            auto cur = elementCurrents(elements, sol, &capV, &indI, tr.dt);
            for (const auto& [id, current] : limSigned) cur[id] = current;
            for (const auto& id : watchElements) {
                if (!cur.contains(id) || !std::isfinite(cur.at(id))) return reject("corriente no disponible");
                tr.elemTraces[id][s] = cur.at(id);
            }
        }
        for (const auto& e : elements) {
            if (e.kind == Element::Kind::Capacitor || e.kind == Element::Kind::Varactor ||
                e.kind == Element::Kind::AnalogSwitch) capV[e.id] = sol.V(e.a) - sol.V(e.b);
            if (e.kind == Element::Kind::Photodiode) capV[e.id] = sol.V(e.id + "_PDINT") - sol.V(e.b);
            if (e.kind == Element::Kind::Inductor) indI[e.id] += (tr.dt / e.L) * (sol.V(e.a) - sol.V(e.b));
            if (e.kind == Element::Kind::Transformer) {
                double i1 = sol.branch.count(e.id + "_P") ? sol.branch.at(e.id + "_P") : 0.0;
                double i2 = sol.branch.count(e.id + "_S") ? sol.branch.at(e.id + "_S") : 0.0;
                trafoI[e.id] = {i1, i2};
            }
            if (e.kind == Element::Kind::Ne555) {
                const double vcc = e.d.empty() ? 5.0 : sol.V(e.d);
                const double vgnd = e.e.empty() ? 0.0 : sol.V(e.e);
                const double va = sol.V(e.a);
                if (va >= vgnd + (vcc - vgnd) * (2.0 / 3.0)) ne555High[e.id] = false;
                else if (va <= vgnd + (vcc - vgnd) * (1.0 / 3.0)) ne555High[e.id] = true;
            }
        }
        if (s == steps) tr.final = std::move(sol);
    }
    tr.ok = true;
    return tr;
}

TransientResult solveTransient(const std::vector<Element>& elements, double tEnd, int steps,
                               const std::vector<std::string>& watchNodes,
                               const std::vector<std::string>& watchElements) {
    return solveTransientCore(elements, tEnd, steps, watchNodes, watchElements, nullptr, nullptr);
}

TransientResult detail::solveTransientVoltageSamples(std::vector<Element> elements, double tEnd,
    const std::vector<std::string>& watchNodes, const std::string& voltageSource,
    const std::vector<double>& samples) {
    TransientResult error;
    error.error = "MNA drive: invalid voltage samples or ambiguous source";
    if (!(tEnd > 0.) || !std::isfinite(tEnd) || samples.size() < 2 || samples.size() > 8193 ||
        !std::all_of(samples.begin(), samples.end(), [](double v) { return std::isfinite(v); }))
        return error;
    SourceDesc* selected = nullptr;
    for (auto& e : elements) {
        if (e.id != voltageSource) continue;
        if (selected || e.kind != Element::Kind::VSource || e.ilimit) return error;
        selected = &e.source;
    }
    if (!selected) return error;
    *selected = SourceDesc{}; // Only this private graph uses per-step DC samples.
    return solveTransientCore(elements, tEnd, static_cast<int>(samples.size() - 1),
                              watchNodes, {}, selected, samples.data());
}

PvModelParams computePvModelParams(const Element& pv) {
    PvModelParams p;
    const double G = std::max(0.0, pv.irradianceWm2);
    const double Tc = std::clamp(pv.tempC, -40.0, 125.0);
    const double Tk = Tc + 273.15;
    const double Tref = 298.15;
    const double Ns = std::max(1.0, pv.cellsSeries);
    constexpr double kBoltzEv = 8.617333262e-5;
    constexpr double nCell = 1.25;
    constexpr double Eg = 1.12;
    const double vt = kBoltzEv * Tk;
    const double vtRef = kBoltzEv * Tref;
    const double nTot = Ns * nCell;
    const double iPhotoRef = std::max(1e-6, pv.iPhoto);
    const double vocRef = 0.60 * Ns;
    const double i0Ref = iPhotoRef / std::max(1.0, std::expm1(vocRef / (nTot * vtRef)));
    const double i0 = i0Ref * std::pow(Tk / Tref, 3.0)
                    * std::exp((Eg / (nCell * kBoltzEv)) * (1.0 / Tref - 1.0 / Tk));
    p.iPhotoA = iPhotoRef * (G / 1000.0) * std::max(0.0, 1.0 + 0.0005 * (Tk - Tref));
    p.i0A = std::max(1e-18, i0);
    p.nTotal = nTot;
    p.vtV = vt;
    p.rSeriesOhm = std::max(1e-3, pv.rSeries);
    p.rShuntOhm = std::max(1.0, pv.rShunt);
    return p;
}

void computeAcSweepMetrics(AcSweepResult& res) {
    const size_t n = res.points.size();
    if (n < 2) return;

    double maxDb = -1e9;
    size_t maxIdx = 0;
    for (size_t i = 0; i < n; ++i) {
        if (res.points[i].magDb > maxDb) {
            maxDb = res.points[i].magDb;
            maxIdx = i;
        }
    }
    if (maxIdx > 0 && maxIdx + 1 < n) {
        res.resonanceHz = res.points[maxIdx].freqHz;
    }

    const double targetDb = maxDb - 3.0103;
    auto interpCrossHz = [&](size_t i0, size_t i1) -> double {
        const double db0 = res.points[i0].magDb;
        const double db1 = res.points[i1].magDb;
        const double den = (db1 - db0);
        const double alpha = (std::fabs(den) > 1e-12) ? std::clamp((targetDb - db0) / den, 0.0, 1.0) : 0.5;
        const double lf0 = std::log10(std::max(1e-12, res.points[i0].freqHz));
        const double lf1 = std::log10(std::max(1e-12, res.points[i1].freqHz));
        return std::pow(10.0, lf0 + alpha * (lf1 - lf0));
    };

    double fLow = 0.0, fHigh = 0.0;
    for (size_t i = maxIdx; i > 0; --i) {
        if (res.points[i].magDb >= targetDb && res.points[i - 1].magDb < targetDb) {
            fLow = interpCrossHz(i - 1, i);
            break;
        }
    }
    for (size_t i = maxIdx; i + 1 < n; ++i) {
        if (res.points[i].magDb >= targetDb && res.points[i + 1].magDb < targetDb) {
            fHigh = interpCrossHz(i, i + 1);
            break;
        }
    }

    if (fLow > 0.0 && fHigh > 0.0 && res.resonanceHz > 0.0) {
        res.cutoffMinus3DbHz = fHigh;
        res.qualityFactorQ = res.resonanceHz / std::max(1e-12, fHigh - fLow);
    } else if (fHigh > 0.0) {
        res.cutoffMinus3DbHz = fHigh;
    } else if (fLow > 0.0) {
        res.cutoffMinus3DbHz = fLow;
    }

    // Unwrap phase para márgenes de fase y ganancia (si aplica lazo abierto)
    std::vector<double> unwrapPhase(n, 0.0);
    unwrapPhase[0] = res.points[0].phaseDeg;
    for (size_t i = 1; i < n; ++i) {
        double dp = res.points[i].phaseDeg - res.points[i - 1].phaseDeg;
        while (dp > 180.0) dp -= 360.0;
        while (dp < -180.0) dp += 360.0;
        unwrapPhase[i] = unwrapPhase[i - 1] + dp;
    }
    for (size_t i = 0; i + 1 < n; ++i) {
        const double m0 = res.points[i].magDb, m1 = res.points[i + 1].magDb;
        if ((m0 >= 0.0 && m1 < 0.0) || (m0 <= 0.0 && m1 > 0.0)) {
            const double alpha = (std::fabs(m1 - m0) > 1e-12) ? ((0.0 - m0) / (m1 - m0)) : 0.5;
            const double phGc = unwrapPhase[i] + alpha * (unwrapPhase[i + 1] - unwrapPhase[i]);
            res.phaseMarginDeg = 180.0 + phGc;
            break;
        }
    }
    for (size_t i = 0; i + 1 < n; ++i) {
        const double p0 = unwrapPhase[i], p1 = unwrapPhase[i + 1];
        if ((p0 >= -180.0 && p1 < -180.0) || (p0 <= -180.0 && p1 > -180.0)) {
            const double alpha = (std::fabs(p1 - p0) > 1e-12) ? ((-180.0 - p0) / (p1 - p0)) : 0.5;
            const double mPc = res.points[i].magDb + alpha * (res.points[i + 1].magDb - res.points[i].magDb);
            res.gainMarginDb = -mPc;
            break;
        }
    }
}

AcSweepResult solveAC(const std::vector<Element>& elements,
                      const std::string& inputSourceId,
                      const std::string& outputNode,
                      double fStartHz, double fStopHz, int pointsPerDecade) {
    AcSweepResult res;
    if (!std::isfinite(fStartHz) || !std::isfinite(fStopHz) ||
        fStartHz <= 0.0 || fStopHz <= fStartHz || pointsPerDecade <= 0) {
        res.ok = false;
        res.error = "Rango de frecuencia AC invalido (fStartHz > 0, fStopHz > fStartHz, pointsPerDecade > 0)";
        return res;
    }
    if (elements.empty()) {
        res.ok = false;
        res.error = "Circuito vacio para analisis AC";
        return res;
    }

    const Element* inputEl = nullptr;
    for (const auto& e : elements) {
        if (e.id == inputSourceId &&
            (e.kind == Element::Kind::VSource || e.kind == Element::Kind::ISource)) {
            if (inputEl) {
                res.error = "Fuente de excitacion AC ambigua: " + inputSourceId;
                return res;
            }
            inputEl = &e;
        }
    }
    if (!inputEl) {
        res.ok = false;
        res.error = "Fuente de excitacion AC no encontrada: " + inputSourceId;
        return res;
    }

    // 1. Punto de operación DC para linealización de pequeña señal
    const Solution dc = solveDC(elements);
    if (!dc.ok || !dc.converged) {
        res.ok = false;
        res.error = "No se pudo resolver punto de operacion DC previo a AC";
        return res;
    }

    // 2. Indexación MNA compleja
    Index ix;
    ix.nodes["0"] = 0;
    auto ensure = [&](const std::string& nm) {
        const std::string k = nm.empty() ? "0" : nm;
        if (!ix.nodes.count(k)) ix.nodes[k] = static_cast<int>(ix.nodes.size());
    };
    for (const auto& e : elements) {
        ensure(e.a); ensure(e.b);
        if (!e.c.empty()) ensure(e.c);
        if (!e.d.empty()) ensure(e.d);
        if (!e.e.empty()) ensure(e.e);
        if (e.kind == Element::Kind::VSource) ix.vsrc.push_back(&e);
        else if (e.kind == Element::Kind::PvCell) ensure(e.id + "_PVINT");
        else if (e.kind == Element::Kind::Photodiode) ensure(e.id + "_PDINT");
        else if (e.kind == Element::Kind::Scr) {
            ensure(e.id + "_SCRG");
            ensure(e.id + "_SCRA");
        } else if (e.kind == Element::Kind::Triac) {
            ensure(e.id + "_TRG");
            ensure(e.id + "_TRA");
        }
    }
    if (outputNode.empty() || !ix.nodes.count(outputNode)) {
        res.ok = false;
        res.error = "Nodo de salida AC inexistente: " + outputNode;
        return res;
    }

    const int n = ix.n();
    int nextCol = n;
    for (const auto* vs : ix.vsrc) ix.vsrcBranch[vs->id] = nextCol++;
    std::map<std::string, int> indBranch;
    for (const auto& e : elements) {
        if (e.kind == Element::Kind::Inductor) {
            indBranch[e.id] = nextCol++;
        } else if (e.kind == Element::Kind::Vcvs) {
            ix.extraBranch[e.id] = nextCol++;
        } else if (e.kind == Element::Kind::Ccvs) {
            ix.extraBranch[e.id] = nextCol++;
            if (!e.c.empty() || !e.d.empty()) ix.senseBranch[e.id] = nextCol++;
        } else if (e.kind == Element::Kind::Cccs) {
            if (!e.c.empty() || !e.d.empty()) ix.senseBranch[e.id] = nextCol++;
        } else if (e.kind == Element::Kind::Transformer) {
            ix.trafoPriBranch[e.id] = nextCol++;
            ix.trafoSecBranch[e.id] = nextCol++;
        }
    }
    const int N = nextCol;
    const int outIdx = ix.idx(outputNode);

    const double decades = std::log10(fStopHz / fStartHz);
    const int nSteps = std::clamp(static_cast<int>(std::ceil(decades * pointsPerDecade)), 1, 5000);
    res.points.reserve(static_cast<size_t>(nSteps + 1));

    for (int step = 0; step <= nSteps; ++step) {
        const double frac = static_cast<double>(step) / static_cast<double>(nSteps);
        const double fHz = fStartHz * std::pow(fStopHz / fStartHz, frac);
        const double w = 2.0 * M_PI * fHz;

        CMatrix M(N);
        M.a[0][0] = {1.0, 0.0};
        for (int i = 1; i < n; ++i) M.a[i][i] += std::complex<double>(kGmin, 0.0);

        auto stampY = [&](const std::string& a, const std::string& b, std::complex<double> Y) {
            const int ia = ix.idx(a), ib = ix.idx(b);
            if (ia) M.a[ia][ia] += Y;
            if (ib) M.a[ib][ib] += Y;
            if (ia && ib) { M.a[ia][ib] -= Y; M.a[ib][ia] -= Y; }
        };
        auto stampC = [&](int row, int col, std::complex<double> val) {
            if (row > 0 && col > 0) M.a[row][col] += val;
        };

        for (const auto& e : elements) {
            switch (e.kind) {
                case Element::Kind::Resistor:
                    stampY(e.a, e.b, {1.0 / std::max(1e-9, e.R), 0.0});
                    break;
                case Element::Kind::Capacitor:
                    stampY(e.a, e.b, {0.0, w * e.C});
                    break;
                case Element::Kind::Inductor: {
                    const int k = indBranch.at(e.id);
                    const int ia = ix.idx(e.a), ib = ix.idx(e.b);
                    if (ia) { M.a[ia][k] += 1.0; M.a[k][ia] += 1.0; }
                    if (ib) { M.a[ib][k] -= 1.0; M.a[k][ib] -= 1.0; }
                    M.a[k][k] -= std::complex<double>(1e-9, w * e.L);
                    break;
                }
                case Element::Kind::VSource: {
                    const int k = ix.vsrcBranch.at(e.id);
                    const int ia = ix.idx(e.a), ib = ix.idx(e.b);
                    if (ia) { M.a[ia][k] += 1.0; M.a[k][ia] += 1.0; }
                    if (ib) { M.a[ib][k] -= 1.0; M.a[k][ib] -= 1.0; }
                    M.b[k] = (e.id == inputSourceId) ? std::complex<double>(1.0, 0.0) : std::complex<double>(0.0, 0.0);
                    break;
                }
                case Element::Kind::ISource: {
                    if (e.id == inputSourceId) {
                        const int ia = ix.idx(e.a), ib = ix.idx(e.b);
                        if (ia) M.b[ia] -= std::complex<double>(1.0, 0.0);
                        if (ib) M.b[ib] += std::complex<double>(1.0, 0.0);
                    }
                    break;
                }
                case Element::Kind::Diode: {
                    const double nVt = e.n * kVt;
                    const double vd = std::clamp(dc.V(e.a) - dc.V(e.b), -100.0, std::max(5.0, e.n * 2.5));
                    const double gd = std::max(e.Is * std::exp(std::clamp(vd / nVt, -100.0, 100.0)) / nVt, 1e-12);
                    stampY(e.a, e.b, {gd, 0.0});
                    break;
                }
                case Element::Kind::Zener: {
                    const double nVt = e.n * kVt;
                    const double vz = std::max(1.5, e.Vz);
                    const double vd = std::clamp(dc.V(e.a) - dc.V(e.b), -(vz + 3.0), 2.0);
                    const double gdF = e.Is * std::exp(std::clamp(vd / nVt, -80.0, 45.0)) / nVt;
                    const double gdR = (1e-3 / (2.0 * kVt)) * std::exp(std::clamp((-vd - vz) / (2.0 * kVt), -80.0, 40.0));
                    stampY(e.a, e.b, {std::max(gdF + gdR, 1e-12), 0.0});
                    break;
                }
                case Element::Kind::BjtNpn:
                case Element::Kind::BjtPnp: {
                    const double pol = (e.kind == Element::Kind::BjtNpn) ? 1.0 : -1.0;
                    const double isB = (e.Is > 0.0 && e.Is < 1e-11) ? e.Is : 1e-14;
                    const double bF = std::max(5.0, e.betaF), bR = std::max(0.5, e.betaR);
                    const double vbe = std::clamp(pol * (dc.V(e.b) - dc.V(e.c)), -5.0, 1.2);
                    const double vbc = std::clamp(pol * (dc.V(e.b) - dc.V(e.a)), -5.0, 1.2);
                    const double gF = std::max(isB * std::exp(std::clamp(vbe / kVt, -80.0, 38.0)) / kVt, 1e-12);
                    const double gR = std::max(isB * std::exp(std::clamp(vbc / kVt, -80.0, 38.0)) / kVt, 1e-12);
                    const int iC = ix.idx(e.a), iB = ix.idx(e.b), iE = ix.idx(e.c);
                    stampC(iC, iC, gR * (1.0 + 1.0 / bR)); stampC(iC, iB, gF - gR * (1.0 + 1.0 / bR)); stampC(iC, iE, -gF);
                    stampC(iB, iC, -gR / bR); stampC(iB, iB, gF / bF + gR / bR); stampC(iB, iE, -gF / bF);
                    stampC(iE, iC, -gR); stampC(iE, iB, -gF * (1.0 + 1.0 / bF) + gR); stampC(iE, iE, gF * (1.0 + 1.0 / bF));
                    stampY(e.b, e.c, {1e-11, 0.0});
                    stampY(e.b, e.a, {1e-11, 0.0});
                    break;
                }
                case Element::Kind::Nmos: {
                    const double vgs0 = dc.V(e.b) - dc.V(e.c);
                    const double vds0 = dc.V(e.a) - dc.V(e.c);
                    const bool rev = (vds0 < 0.0);
                    const std::string& nD = rev ? e.c : e.a;
                    const std::string& nS = rev ? e.a : e.c;
                    const double vgs = rev ? (vgs0 - vds0) : vgs0;
                    const double vds = std::fabs(vds0);
                    double gm = 0.0, gds = 1e-11;
                    if (vgs > e.vth) {
                        const double vov = vgs - e.vth;
                        if (vds < vov) {
                            gm = e.kp * vds * (1.0 + e.lambda * vds);
                            gds = e.kp * (vov - vds) * (1.0 + e.lambda * vds)
                                + e.kp * (vov * vds - 0.5 * vds * vds) * e.lambda + 1e-11;
                        } else {
                            gm = e.kp * vov * (1.0 + e.lambda * vds);
                            gds = 0.5 * e.kp * vov * vov * e.lambda + 1e-11;
                        }
                    }
                    const int iD = ix.idx(nD), iG = ix.idx(e.b), iS = ix.idx(nS);
                    stampC(iD, iD, gds); stampC(iD, iG, gm); stampC(iD, iS, -(gds + gm));
                    stampC(iS, iD, -gds); stampC(iS, iG, -gm); stampC(iS, iS, gds + gm);
                    stampY(e.b, nS, {1e-11, 0.0});
                    break;
                }
                case Element::Kind::Pmos: {
                    const double vtp = std::fabs(e.vth);
                    const double vsg0 = dc.V(e.c) - dc.V(e.b);
                    const double vsd0 = dc.V(e.c) - dc.V(e.a);
                    const bool rev = (vsd0 < 0.0);
                    const std::string& nS = rev ? e.a : e.c;
                    const std::string& nD = rev ? e.c : e.a;
                    const double vsg = rev ? (vsg0 - vsd0) : vsg0;
                    const double vsd = std::fabs(vsd0);
                    double gm = 0.0, gds = 1e-11;
                    if (vsg > vtp) {
                        const double vov = vsg - vtp;
                        if (vsd < vov) {
                            gm = e.kp * vsd * (1.0 + e.lambda * vsd);
                            gds = e.kp * (vov - vsd) * (1.0 + e.lambda * vsd)
                                + e.kp * (vov * vsd - 0.5 * vsd * vsd) * e.lambda + 1e-11;
                        } else {
                            gm = e.kp * vov * (1.0 + e.lambda * vsd);
                            gds = 0.5 * e.kp * vov * vov * e.lambda + 1e-11;
                        }
                    }
                    const int iS = ix.idx(nS), iG = ix.idx(e.b), iD = ix.idx(nD);
                    stampC(iS, iS, gds + gm); stampC(iS, iG, -gm); stampC(iS, iD, -gds);
                    stampC(iD, iS, -(gds + gm)); stampC(iD, iG, gm); stampC(iD, iD, gds);
                    stampY(e.b, nS, {1e-11, 0.0});
                    break;
                }
                case Element::Kind::OpAmp: {
                    const double rIn = std::max(1e3, e.rin);
                    const double rOut = std::max(1.0, e.rout);
                    stampY(e.a, e.b, {1.0 / rIn, 0.0});
                    const double vcc = e.d.empty() ? 15.0 : dc.V(e.d);
                    const double vee = e.e.empty() ? -15.0 : dc.V(e.e);
                    const double vSpan = std::max(0.05, 0.5 * ((vcc - e.vDrop) - (vee + e.vDrop)));
                    const double vDiff = dc.V(e.a) - dc.V(e.b);
                    const double th = std::tanh(std::clamp(e.gain * vDiff / vSpan, -30.0, 30.0));
                    const double avEff = e.gain * std::max(1e-6, 1.0 - th * th);
                    const double gOut = 1.0 / rOut;
                    const int iP = ix.idx(e.a), iN = ix.idx(e.b), iO = ix.idx(e.c);
                    stampC(iO, iO, gOut);
                    stampC(iO, iP, -avEff * gOut);
                    stampC(iO, iN, avEff * gOut);
                    break;
                }
                case Element::Kind::Vcvs: {
                    const int k = ix.extraBranch.at(e.id);
                    const int ia = ix.idx(e.a), ib = ix.idx(e.b), ic = ix.idx(e.c), idn = ix.idx(e.d);
                    if (ia) { M.a[ia][k] += 1.0; M.a[k][ia] += 1.0; }
                    if (ib) { M.a[ib][k] -= 1.0; M.a[k][ib] -= 1.0; }
                    if (ic) M.a[k][ic] -= e.gain;
                    if (idn) M.a[k][idn] += e.gain;
                    break;
                }
                case Element::Kind::Vccs: {
                    const int ia = ix.idx(e.a), ib = ix.idx(e.b), ic = ix.idx(e.c), idn = ix.idx(e.d);
                    stampC(ia, ic, e.gain); stampC(ia, idn, -e.gain);
                    stampC(ib, ic, -e.gain); stampC(ib, idn, e.gain);
                    break;
                }
                case Element::Kind::Ccvs: {
                    const int kOut = ix.extraBranch.at(e.id);
                    const int ia = ix.idx(e.a), ib = ix.idx(e.b);
                    if (ia) { M.a[ia][kOut] += 1.0; M.a[kOut][ia] += 1.0; }
                    if (ib) { M.a[ib][kOut] -= 1.0; M.a[kOut][ib] -= 1.0; }
                    int kCtrl = -1;
                    if (ix.senseBranch.count(e.id)) {
                        kCtrl = ix.senseBranch.at(e.id);
                        const int ic = ix.idx(e.c), idn = ix.idx(e.d);
                        if (ic) { M.a[ic][kCtrl] += 1.0; M.a[kCtrl][ic] += 1.0; }
                        if (idn) { M.a[idn][kCtrl] -= 1.0; M.a[kCtrl][idn] -= 1.0; }
                    } else if (!e.ctrlId.empty() && ix.vsrcBranch.count(e.ctrlId)) {
                        kCtrl = ix.vsrcBranch.at(e.ctrlId);
                    }
                    if (kCtrl >= 0) M.a[kOut][kCtrl] -= e.gain;
                    break;
                }
                case Element::Kind::Cccs: {
                    const int ia = ix.idx(e.a), ib = ix.idx(e.b);
                    int kCtrl = -1;
                    if (ix.senseBranch.count(e.id)) {
                        kCtrl = ix.senseBranch.at(e.id);
                        const int ic = ix.idx(e.c), idn = ix.idx(e.d);
                        if (ic) { M.a[ic][kCtrl] += 1.0; M.a[kCtrl][ic] += 1.0; }
                        if (idn) { M.a[idn][kCtrl] -= 1.0; M.a[kCtrl][idn] -= 1.0; }
                    } else if (!e.ctrlId.empty() && ix.vsrcBranch.count(e.ctrlId)) {
                        kCtrl = ix.vsrcBranch.at(e.ctrlId);
                    }
                    if (kCtrl >= 0) {
                        if (ia) M.a[ia][kCtrl] += e.gain;
                        if (ib) M.a[ib][kCtrl] -= e.gain;
                    }
                    break;
                }
                case Element::Kind::Transformer: {
                    const int k1 = ix.trafoPriBranch.at(e.id);
                    const int k2 = ix.trafoSecBranch.at(e.id);
                    const int ia = ix.idx(e.a), ib = ix.idx(e.b), ic = ix.idx(e.c), idn = ix.idx(e.d);
                    const double rw = std::max(1e-3, e.rWinding);
                    if (ia) { M.a[ia][k1] += 1.0; M.a[k1][ia] += 1.0; }
                    if (ib) { M.a[ib][k1] -= 1.0; M.a[k1][ib] -= 1.0; }
                    if (ic) { M.a[ic][k2] += 1.0; M.a[k2][ic] += 1.0; }
                    if (idn) { M.a[idn][k2] -= 1.0; M.a[k2][idn] -= 1.0; }
                    M.a[k1][k1] -= std::complex<double>(rw, w * trafoL1(e));
                    M.a[k1][k2] -= std::complex<double>(0.0, w * trafoM(e));
                    M.a[k2][k1] -= std::complex<double>(0.0, w * trafoM(e));
                    M.a[k2][k2] -= std::complex<double>(rw, w * trafoL2(e));
                    break;
                }
                case Element::Kind::Scr: {
                    const std::string gInt = e.id + "_SCRG";
                    const std::string aInt = e.id + "_SCRA";
                    stampY(e.c.empty() ? gInt : e.c, gInt, {1.0 / 20.0, 0.0});
                    stampY(gInt, e.b, {1e-4, 0.0});
                    stampY(e.a, e.b, {1e-7, 0.0});
                    if (dc.scrLatched.count(e.id) && dc.scrLatched.at(e.id)) {
                        stampY(e.a, aInt, {1.0 / 0.5, 0.0});
                        const double va = std::clamp(dc.V(aInt) - dc.V(e.b), -20.0, 2.5);
                        const double gd = std::max(1e-12 * std::exp(std::clamp(va / (1.5 * kVt), -80.0, 45.0)) / (1.5 * kVt), 1e-6);
                        stampY(aInt, e.b, {gd, 0.0});
                    } else {
                        stampY(e.a, aInt, {1.0, 0.0});
                    }
                    break;
                }
                case Element::Kind::PvCell: {
                    const PvModelParams pm = computePvModelParams(e);
                    const std::string pInt = e.id + "_PVINT";
                    stampY(pInt, e.a, {1.0 / pm.rSeriesOhm, 0.0});
                    stampY(pInt, e.b, {1.0 / pm.rShuntOhm, 0.0});
                    const double nVt = pm.nTotal * pm.vtV;
                    const double vd = dc.V(pInt) - dc.V(e.b);
                    const double gd = std::max(pm.i0A * std::exp(std::clamp(vd / nVt, -80.0, 50.0)) / nVt, 1e-12);
                    stampY(pInt, e.b, {gd, 0.0});
                    break;
                }
                case Element::Kind::LogicGate:
                case Element::Kind::Ne555:
                    stampY(e.a, e.e.empty() ? "0" : e.e, {1e-7, 0.0});
                    stampY(e.c, e.e.empty() ? "0" : e.e, {1.0 / 50.0, 0.0});
                    break;
                case Element::Kind::JfetN: {
                    const double vp = -std::max(0.1, std::fabs(e.vth));
                    const double beta = std::max(1e-7, e.kp);
                    const double vgs0 = dc.V(e.b) - dc.V(e.c);
                    const double vds0 = dc.V(e.a) - dc.V(e.c);
                    const bool rev = (vds0 < 0.0);
                    const std::string& nD = rev ? e.c : e.a;
                    const std::string& nS = rev ? e.a : e.c;
                    const double vgs = rev ? (vgs0 - vds0) : vgs0;
                    const double vds = std::fabs(vds0);
                    double gm = 0.0, gds = 1e-11;
                    if (vgs > vp) {
                        const double vov = vgs - vp;
                        if (vds < vov) {
                            gm = 2.0 * beta * vds * (1.0 + e.lambda * vds);
                            gds = 2.0 * beta * (vov - vds) * (1.0 + e.lambda * vds)
                                + beta * (2.0 * vov * vds - vds * vds) * e.lambda + 1e-11;
                        } else {
                            gm = 2.0 * beta * vov * (1.0 + e.lambda * vds);
                            gds = beta * vov * vov * e.lambda + 1e-11;
                        }
                    }
                    const int iD = ix.idx(nD), iG = ix.idx(e.b), iS = ix.idx(nS);
                    stampC(iD, iD, gds); stampC(iD, iG, gm); stampC(iD, iS, -(gds + gm));
                    stampC(iS, iD, -gds); stampC(iS, iG, -gm); stampC(iS, iS, gds + gm);
                    stampY(e.b, e.c, {1e-11, 0.0});
                    stampY(e.b, e.a, {1e-11, 0.0});
                    break;
                }
                case Element::Kind::Varactor: {
                    const double nVt = std::max(0.5, e.n) * kVt;
                    const double vd = std::clamp(dc.V(e.a) - dc.V(e.b), -100.0, 2.0);
                    const double gd = std::max(e.Is * std::exp(std::clamp(vd / nVt, -80.0, 45.0)) / nVt, 1e-12);
                    const double cj = junctionCapacitance(e, vd);
                    stampY(e.a, e.b, {gd, w * cj});
                    break;
                }
                case Element::Kind::Photodiode: {
                    const std::string pInt = e.id + "_PDINT";
                    const double rs = std::max(0.1, e.rSeries > 0.0 ? e.rSeries : 5.0);
                    const double rsh = std::max(100.0, e.rShunt > 200.0 ? e.rShunt : 1e8);
                    const double nVt = std::max(0.5, e.n) * kVt;
                    const double vd = std::clamp(dc.V(pInt) - dc.V(e.b), -60.0, 2.0);
                    const double gd = std::max(e.Is * std::exp(std::clamp(vd / nVt, -80.0, 45.0)) / nVt, 1e-12);
                    const double cj = junctionCapacitance(e, vd);
                    stampY(pInt, e.a, {1.0 / rs, 0.0});
                    stampY(pInt, e.b, {1.0 / rsh + gd, w * cj});
                    break;
                }
                case Element::Kind::TunnelDiode: {
                    const double vd = std::clamp(dc.V(e.a) - dc.V(e.b), -2.0, 2.0);
                    const double gd = evalTunnelDiode(e, vd).second;
                    stampY(e.a, e.b, {gd, w * std::max(0.0, e.cjo)});
                    break;
                }
                case Element::Kind::AnalogSwitch: {
                    const double vdd = e.d.empty() ? 5.0 : dc.V(e.d);
                    const double vss = e.e.empty() ? 0.0 : dc.V(e.e);
                    const double s = 0.5 * (1.0 + std::tanh(std::clamp((dc.V(e.c) - 0.5 * (vdd + vss)) / 0.15, -20.0, 20.0)));
                    const double gSw = s / std::max(1.0, e.rOn) + (1.0 - s) / std::max(1e3, e.rOff);
                    stampY(e.a, e.b, {gSw, w * std::max(0.0, e.C)});
                    stampY(e.c, e.e.empty() ? "0" : e.e, {1e-8, 0.0});
                    break;
                }
                case Element::Kind::Regulator: {
                    const double vin = dc.V(e.a) - dc.V(e.b);
                    const auto reg = evalRegulator(e, vin);
                    const double rOut = std::max(0.01, (e.rout > 0.0 && e.rout < 5.0) ? e.rout : 0.02);
                    const double gOut = 1.0 / rOut;
                    const int iIn = ix.idx(e.a), iGnd = ix.idx(e.b), iOut = ix.idx(e.c);
                    stampC(iOut, iOut, gOut);
                    stampC(iOut, iGnd, -gOut * (1.0 - reg.dVoutDvin));
                    stampC(iOut, iIn, -gOut * reg.dVoutDvin);
                    stampC(iIn, iOut, -gOut);
                    stampC(iIn, iGnd, gOut * (1.0 - reg.dVoutDvin));
                    stampC(iIn, iIn, gOut * reg.dVoutDvin);
                    stampY(e.a, e.b, {1e-4 + reg.gQ, 0.0});
                    break;
                }
                case Element::Kind::SchottkyDiode: {
                    const auto [isEff, nEff] = effectiveSchottkyParams(e);
                    const double nVt = nEff * kVt;
                    const double vd = std::clamp(dc.V(e.a) - dc.V(e.b), -80.0, 2.5);
                    const double gd = std::max(isEff * std::exp(std::clamp(vd / nVt, -80.0, 45.0)) / nVt, 1e-12);
                    stampY(e.a, e.b, {gd, 0.0});
                    break;
                }
                case Element::Kind::Igbt: {
                    const auto ig = evalIgbt(e, dc.V(e.b) - dc.V(e.c), dc.V(e.a) - dc.V(e.c));
                    const int iC = ix.idx(e.a), iG = ix.idx(e.b), iE = ix.idx(e.c);
                    stampC(iC, iC, ig.gce); stampC(iC, iG, ig.gm); stampC(iC, iE, -(ig.gce + ig.gm));
                    stampC(iE, iC, -ig.gce); stampC(iE, iG, -ig.gm); stampC(iE, iE, ig.gce + ig.gm);
                    stampY(e.a, e.c, {1e-11, 0.0});
                    stampY(e.b, e.c, {1e-11, 0.0});
                    break;
                }
                case Element::Kind::Triac: {
                    const std::string gInt = e.id + "_TRG";
                    const std::string aInt = e.id + "_TRA";
                    stampY(e.c.empty() ? gInt : e.c, gInt, {1.0 / 20.0, 0.0});
                    stampY(gInt, e.b, {1e-4, 0.0});
                    stampY(e.a, e.b, {1e-7, 0.0});
                    if (dc.scrLatched.count(e.id) && dc.scrLatched.at(e.id)) {
                        const double rOn = std::max(0.05, e.rOn > 0.0 && e.rOn < 10.0 ? e.rOn : 0.5);
                        stampY(e.a, aInt, {1.0 / rOn, 0.0});
                        const double vA = std::clamp(dc.V(aInt) - dc.V(e.b), -10.0, 10.0);
                        const double nVtA = 1.6 * kVt;
                        const double gd = std::max(1e-12 * (std::exp(std::clamp(vA / nVtA, -80.0, 40.0)) +
                                                            std::exp(std::clamp(-vA / nVtA, -80.0, 40.0))) / nVtA, 1e-6);
                        stampY(aInt, e.b, {gd, 0.0});
                    } else {
                        stampY(e.a, aInt, {1.0, 0.0});
                    }
                    break;
                }
            }
        }

        std::vector<std::complex<double>> x;
        if (!gaussSolveComplex(M, x)) {
            res.ok = false;
            res.error = "Matriz MNA compleja singular en f=" + std::to_string(fHz) + " Hz";
            return res;
        }

        AcSweepPoint pt;
        pt.freqHz = fHz;
        pt.gain = x[outIdx];
        pt.magDb = 20.0 * std::log10(std::max(1e-15, std::abs(pt.gain)));
        pt.phaseDeg = std::atan2(pt.gain.imag(), pt.gain.real()) * (180.0 / M_PI);
        if (inputEl->kind == Element::Kind::VSource) {
            const int k = ix.vsrcBranch.at(inputEl->id);
            const std::complex<double> iIn = -x[k];
            pt.inputImpedance = (std::abs(iIn) > 1e-15) ? (std::complex<double>(1.0, 0.0) / iIn)
                                                        : std::complex<double>(1e12, 0.0);
        } else {
            // The +1 A source goes a -> b, i.e. the network receives it at b.
            // Keep gain as the signed output transimpedance, not the port drop.
            pt.inputImpedance = x[ix.idx(inputEl->b)] - x[ix.idx(inputEl->a)];
        }
        res.points.push_back(pt);
    }

    computeAcSweepMetrics(res);
    res.ok = true;
    return res;
}

PvCurveResult sweepPvCurve(const Element& pv, int numPoints) {
    PvCurveResult res;
    res.irradianceWm2 = pv.irradianceWm2;
    res.tempC = pv.tempC;
    const int nPts = std::clamp(numPoints, 10, 400);

    // 1. Medir Voc (circuito abierto con carga muy alta)
    Element pvCopy = pv;
    pvCopy.id = "PV_SWEEP";
    pvCopy.a = "PV_P";
    pvCopy.b = "0";
    {
        Element rOpen;
        rOpen.id = "R_OPEN"; rOpen.kind = Element::Kind::Resistor;
        rOpen.a = "PV_P"; rOpen.b = "0"; rOpen.R = 1e6;
        Solution sOc = solveDC({pvCopy, rOpen});
        if (!sOc.ok) return res;
        res.vocV = std::max(0.0, sOc.V("PV_P"));
    }
    // 2. Medir Isc (cortocircuito con fuente 0 V)
    {
        Element vSc;
        vSc.id = "V_SC"; vSc.kind = Element::Kind::VSource;
        vSc.a = "PV_P"; vSc.b = "0"; vSc.source.type = SourceDesc::Type::Dc; vSc.source.value = 0.0;
        Solution sSc = solveDC({pvCopy, vSc});
        if (!sSc.ok) return res;
        res.iscA = std::max(0.0, sSc.currents.count("PV_SWEEP") ? sSc.currents.at("PV_SWEEP") : 0.0);
    }

    res.points.reserve(static_cast<size_t>(nPts + 1));
    for (int i = 0; i <= nPts; ++i) {
        const double v = res.vocV * (static_cast<double>(i) / static_cast<double>(nPts));
        Element vLoad;
        vLoad.id = "V_LOAD"; vLoad.kind = Element::Kind::VSource;
        vLoad.a = "PV_P"; vLoad.b = "0";
        vLoad.source.type = SourceDesc::Type::Dc; vLoad.source.value = v;
        Solution s = solveDC({pvCopy, vLoad});
        double cur = s.ok && s.currents.count("PV_SWEEP") ? std::max(0.0, s.currents.at("PV_SWEEP")) : 0.0;
        double pwr = v * cur;
        res.points.push_back({v, cur, pwr});
        if (pwr > res.pmppW) {
            res.pmppW = pwr;
            res.vmppV = v;
            res.imppA = cur;
        }
    }
    res.fillFactor = (res.vocV * res.iscA > 1e-12) ? (res.pmppW / (res.vocV * res.iscA)) : 0.0;
    res.ok = true;
    return res;
}

std::vector<Element> expandCircuitToTransistorLevel(const std::vector<Element>& elements) {
    std::vector<Element> out;
    out.reserve(elements.size() * 4);
    auto addR = [&](const std::string& id, const std::string& a, const std::string& b, double r) {
        auto& el = out.emplace_back(); el.id = id; el.kind = Element::Kind::Resistor; el.a = a; el.b = b; el.R = r;
    };
    auto addC = [&](const std::string& id, const std::string& a, const std::string& b, double c) {
        auto& el = out.emplace_back(); el.id = id; el.kind = Element::Kind::Capacitor; el.a = a; el.b = b; el.C = c;
    };
    auto addNpn = [&](const std::string& id, const std::string& c, const std::string& b, const std::string& em, double bf = 200.0) {
        auto& el = out.emplace_back(); el.id = id; el.kind = Element::Kind::BjtNpn; el.a = c; el.b = b; el.c = em; el.betaF = bf; el.betaR = 2.0;
    };
    auto addPnp = [&](const std::string& id, const std::string& c, const std::string& b, const std::string& em, double bf = 80.0) {
        auto& el = out.emplace_back(); el.id = id; el.kind = Element::Kind::BjtPnp; el.a = c; el.b = b; el.c = em; el.betaF = bf; el.betaR = 2.0;
    };
    auto addJfet = [&](const std::string& id, const std::string& d, const std::string& g, const std::string& s) {
        auto& el = out.emplace_back(); el.id = id; el.kind = Element::Kind::JfetN; el.a = d; el.b = g; el.c = s; el.vth = -2.0; el.kp = 1.0e-3; el.lambda = 0.01;
    };
    auto addNmos = [&](const std::string& id, const std::string& d, const std::string& g, const std::string& s, double kp = 0.05) {
        auto& el = out.emplace_back(); el.id = id; el.kind = Element::Kind::Nmos; el.a = d; el.b = g; el.c = s; el.vth = 1.0; el.kp = kp;
    };
    auto addPmos = [&](const std::string& id, const std::string& d, const std::string& g, const std::string& s, double kp = 0.05) {
        auto& el = out.emplace_back(); el.id = id; el.kind = Element::Kind::Pmos; el.a = d; el.b = g; el.c = s; el.vth = 1.0; el.kp = kp;
    };
    auto addV = [&](const std::string& id, const std::string& a, const std::string& b, double v) {
        auto& vs = out.emplace_back(); vs.id = id; vs.kind = Element::Kind::VSource; vs.a = a; vs.b = b; vs.source.value = v;
    };

    for (const auto& e : elements) {
        if (e.kind == Element::Kind::OpAmp) {
            const std::string p = e.id + "_";
            const std::string inp = e.a, inm = e.b, vout = e.c;
            const std::string vcc = e.d.empty() ? (p + "VCC") : e.d;
            const std::string vee = e.e.empty() ? (p + "VEE") : e.e;
            if (e.d.empty()) addV(p + "VPOS", vcc, "0", 15.0);
            if (e.e.empty()) addV(p + "VNEG", vee, "0", -15.0);
            const bool isJfetOp = (e.subtype == "TL081" || e.subtype == "TL072" || e.subtype == "TL082");
            if (isJfetOp) {
                // TL081: par diferencial JFET + espejo activo + ganancia BJT + clase AB (16 transistores)
                addJfet(p + "J1", p + "d1", inp, p + "tail");
                addJfet(p + "J2", p + "d2", inm, p + "tail");
                addR(p + "RD1", vcc, p + "d1", 4700.0);
                addR(p + "RD2", vcc, p + "d2", 4700.0);
                addNpn(p + "Q1", p + "tail", p + "bref", p + "e1", 150.0);
                addR(p + "RE1", p + "e1", vee, 220.0);
                addNpn(p + "Q2", p + "bref", p + "bref", vee, 150.0);
                addR(p + "RREF", vcc, p + "bref", 24000.0);
                addPnp(p + "Q3", p + "c3", p + "d1", p + "e3", 100.0);
                addPnp(p + "Q4", p + "gnode", p + "d2", p + "e4", 100.0);
                addR(p + "RE3", vcc, p + "e3", 470.0);
                addR(p + "RE4", vcc, p + "e4", 470.0);
                addNpn(p + "Q5", p + "c3", p + "c3", vee, 150.0);
                addNpn(p + "Q6", p + "gnode", p + "c3", vee, 150.0);
                addNpn(p + "Q7", vcc, p + "gnode", p + "b8", 150.0);
                addNpn(p + "Q8", p + "ab_lo", p + "b8", p + "e8", 150.0);
                addR(p + "RE8", p + "e8", vee, 220.0);
                addPnp(p + "Q9", p + "ab_hi", p + "bref_p", vcc, 100.0);
                addPnp(p + "Q10", p + "bref_p", p + "bref_p", vcc, 100.0);
                addR(p + "RREFP", p + "bref_p", vee, 24000.0);
                addNpn(p + "Q11", p + "ab_hi", p + "ab_mid", p + "ab_lo", 150.0);
                addR(p + "RAB1", p + "ab_hi", p + "ab_mid", 7500.0);
                addR(p + "RAB2", p + "ab_mid", p + "ab_lo", 4700.0);
                addNpn(p + "Q12", vcc, p + "ab_hi", p + "e12", 150.0);
                addPnp(p + "Q13", vee, p + "ab_lo", p + "e13", 100.0);
                addNpn(p + "Q14", p + "ab_hi", p + "e12", vout, 100.0);
                addR(p + "RO1", p + "e12", vout, 25.0);
                addR(p + "RO2", vout, p + "e13", 25.0);
                addC(p + "CC", p + "ab_hi", p + "gnode", 18e-12);
            } else {
                // LM741: topologia clasica Fairchild uA741 de 20 BJTs + Cc=30 pF
                // Rama de polarizacion Q11, R5 (39k), Q12, Widlar Q10, lazo espejo Q8/Q9 y carga Q13
                addNpn(p + "Q11", p + "b11", p + "b11", vee);
                addPnp(p + "Q12", p + "b12", p + "b12", vcc);
                addR(p + "R5", p + "b12", p + "b11", 39000.0);
                addNpn(p + "Q10", p + "c10", p + "b11", p + "e10");
                addR(p + "R4", p + "e10", vee, 5000.0);
                addPnp(p + "Q8", p + "q8b", p + "q8b", vcc);
                addPnp(p + "Q9", p + "c10", p + "q8b", vcc);
                // Etapa diferencial NPN-PNP cascode Q1-Q4 + carga espejo activa Q5-Q7
                addNpn(p + "Q1", p + "q8b", inp, p + "e1");
                addNpn(p + "Q2", p + "q8b", inm, p + "e2");
                addPnp(p + "Q3", p + "c3", p + "c10", p + "e1");
                addPnp(p + "Q4", p + "c4", p + "c10", p + "e2");
                addNpn(p + "Q5", p + "c3", p + "b56", p + "e5");
                addNpn(p + "Q6", p + "c4", p + "b56", p + "e6");
                addR(p + "R1", p + "e5", vee, 1000.0);
                addR(p + "R2", p + "e6", vee, 1000.0);
                addNpn(p + "Q7", vcc, p + "c3", p + "b56");
                addR(p + "R3", p + "b56", vee, 50000.0);
                addPnp(p + "Q13", p + "ab_hi", p + "b12", vcc);
                addNpn(p + "Q16", vcc, p + "c4", p + "b17");
                addR(p + "R9", p + "b17", vee, 50000.0);
                addNpn(p + "Q17", p + "ab_lo", p + "b17", p + "e17");
                addR(p + "R8", p + "e17", vee, 100.0);
                addNpn(p + "Q18", p + "ab_hi", p + "b18", p + "e18");
                addNpn(p + "Q19", p + "ab_hi", p + "e18", p + "ab_lo");
                addR(p + "R10", p + "ab_hi", p + "b18", 7500.0);
                addR(p + "R11", p + "b18", p + "ab_lo", 4500.0);
                addR(p + "R12", p + "e18", p + "ab_lo", 40000.0);
                addNpn(p + "Q14", vcc, p + "ab_hi", p + "e14");
                addPnp(p + "Q20", vee, p + "ab_lo", p + "e20");
                addNpn(p + "Q15", p + "ab_hi", p + "e14", vout);
                addR(p + "R6", p + "e14", vout, 25.0);
                addR(p + "R7", vout, p + "e20", 25.0);
                addC(p + "CC", p + "ab_hi", p + "c4", 30e-12);
            }
        } else if (e.kind == Element::Kind::LogicGate &&
                   (e.subtype == "NOT" || e.subtype == "BUF" || e.subtype == "NAND" ||
                    e.subtype == "AND" || e.subtype == "NOR" || e.subtype == "OR" ||
                    e.subtype == "XOR" || e.subtype == "XNOR")) {
            const std::string p = e.id + "_";
            const std::string vdd = e.d.empty() ? (p + "VDD") : e.d;
            const std::string vss = e.e.empty() ? "0" : e.e;
            if (e.d.empty()) addV(p + "VDDV", vdd, vss, 5.0);
            auto addInv = [&](const std::string& tag, const std::string& inN, const std::string& outN) {
                addPmos(p + tag + "MP", outN, inN, vdd);
                addNmos(p + tag + "MN", outN, inN, vss);
            };
            auto addNand = [&](const std::string& tag, const std::string& inA, const std::string& inB, const std::string& outN) {
                const std::string mid = p + tag + "mid";
                addPmos(p + tag + "MP1", outN, inA, vdd);
                addPmos(p + tag + "MP2", outN, inB, vdd);
                addNmos(p + tag + "MN1", outN, inA, mid);
                addNmos(p + tag + "MN2", mid, inB, vss);
            };
            auto addNor = [&](const std::string& tag, const std::string& inA, const std::string& inB, const std::string& outN) {
                const std::string mid = p + tag + "pmid";
                addPmos(p + tag + "MP1", mid, inA, vdd);
                addPmos(p + tag + "MP2", outN, inB, mid);
                addNmos(p + tag + "MN1", outN, inA, vss);
                addNmos(p + tag + "MN2", outN, inB, vss);
            };
            if (e.subtype == "NOT") {
                addInv("INV_", e.a, e.c);
            } else if (e.subtype == "BUF") {
                addInv("I1_", e.a, p + "an");
                addInv("I2_", p + "an", e.c);
            } else if (e.subtype == "NAND") {
                addNand("N1_", e.a, e.b, e.c);
            } else if (e.subtype == "AND") {
                addNand("N1_", e.a, e.b, p + "nand_o");
                addInv("I1_", p + "nand_o", e.c);
            } else if (e.subtype == "NOR") {
                addNor("R1_", e.a, e.b, e.c);
            } else if (e.subtype == "OR") {
                addNor("R1_", e.a, e.b, p + "nor_o");
                addInv("I1_", p + "nor_o", e.c);
            } else if (e.subtype == "XOR" || e.subtype == "XNOR") {
                // Full static complementary CMOS XOR/XNOR (12/14 MOSFETs):
                // A_n = NOT A, B_n = NOT B, XOR = OR(AND(A,B_n), AND(A_n,B)) via 2-level NAND-NAND.
                addInv("IA_", e.a, p + "an");
                addInv("IB_", e.b, p + "bn");
                addNand("XA_", e.a, p + "bn", p + "t1");
                addNand("XB_", p + "an", e.b, p + "t2");
                if (e.subtype == "XOR") {
                    addNand("XO_", p + "t1", p + "t2", e.c);
                } else {
                    addNand("XO_", p + "t1", p + "t2", p + "xor_o");
                    addInv("IX_", p + "xor_o", e.c);
                }
            }
        } else if (e.kind == Element::Kind::AnalogSwitch) {
            // CD4066 complementary CMOS transmission gate (PMOS + NMOS + control inverter):
            // exhibits real voltage-dependent R_ON(V) when CTRL=HIGH and >100 MOhm when CTRL=LOW.
            const std::string p = e.id + "_TG_";
            const std::string vdd = e.d.empty() ? (p + "VDD") : e.d;
            const std::string vss = e.e.empty() ? "0" : e.e;
            if (e.d.empty()) addV(p + "VDDV", vdd, vss, 5.0);
            const std::string ctrlN = p + "CTRLN";
            addPmos(p + "INV_P", ctrlN, e.c, vdd);
            addNmos(p + "INV_N", ctrlN, e.c, vss);
            // Scale kp so Ron = 1/(kp*(Vgs-Vth)) ~ e.rOn at Vdd=5V (Vgs-Vth ~ 3.5..4V)
            const double targetRon = std::clamp(e.rOn > 1.0 ? e.rOn : 80.0, 5.0, 2000.0);
            const double kpTg = 1.0 / (targetRon * 3.5);
            addNmos(p + "PASS_N", e.a, e.c, e.b, kpTg);
            addPmos(p + "PASS_P", e.a, ctrlN, e.b, kpTg);
            addR(p + "LEAK", e.a, e.b, 2e8);
        } else if (e.kind == Element::Kind::Regulator) {
            // Transistor-level series linear regulator (LM78xx): Vbe-multiplier bandgap reference
            // + BJT differential error amplifier + Darlington pass stage (Q_DRV + Q_PASS).
            const std::string p = e.id + "_REG_";
            const std::string vin = e.a, gnd = e.b, vout = e.c;
            const double vTarget = std::clamp(e.vReg > 1.25 ? e.vReg : 5.0, 1.5, 24.0);
            // Bias mirror + shunt Vbe-multiplier bandgap (~1.25 V across p+"vref"..gnd)
            addR(p + "RSTART", vin, p + "vref", 4700.0);
            addNpn(p + "Q_BG", p + "vref", p + "bg_b", gnd, 150.0);
            addR(p + "R_BG1", p + "vref", p + "bg_b", 9200.0);
            addR(p + "R_BG2", p + "bg_b", gnd, 10000.0);
            // Feedback resistor divider scaling Vout down to ~1.25 V at p+"vfb"
            const double rBot = 10000.0;
            const double rTop = std::max(1000.0, rBot * (vTarget / 1.25 - 1.0));
            addR(p + "RFB_T", vout, p + "vfb", rTop);
            addR(p + "RFB_B", p + "vfb", gnd, rBot);
            // Error amplifier (NPN diff pair Q_EA1/Q_EA2) driving Darlington pass stage (Q_DRV + Q_PASS)
            addNpn(p + "Q_EA1", p + "ea_c1", p + "vref", p + "ea_tail", 180.0);
            addNpn(p + "Q_EA2", p + "ea_c2", p + "vfb", p + "ea_tail", 180.0);
            addR(p + "R_EATAIL", p + "ea_tail", gnd, 470.0);
            addR(p + "R_EAC1", vin, p + "ea_c1", 12000.0);
            addR(p + "R_EAC2", vin, p + "ea_c2", 12000.0);
            addNpn(p + "Q_DRV", vin, p + "ea_c2", p + "pass_b", 120.0);
            addNpn(p + "Q_PASS", vin, p + "pass_b", vout, 80.0);
            addR(p + "R_BLEED", p + "pass_b", vout, 2200.0);
            addR(p + "R_MINLOAD", vout, gnd, 100000.0);
        } else if (e.kind == Element::Kind::Ne555) {
            const std::string p = e.id + "_";
            const std::string thr = e.a, disch = e.b, vout = e.c;
            const std::string vcc = e.d.empty() ? (p + "VCC") : e.d;
            const std::string gnd = e.e.empty() ? "0" : e.e;
            if (e.d.empty()) addV(p + "VCCV", vcc, "0", 9.0);
            addR(p + "R_TOP", vcc, p + "v23", 5000.0);
            addR(p + "R_MID", p + "v23", p + "v13", 5000.0);
            addR(p + "R_BOT", p + "v13", gnd, 5000.0);
            addNpn(p + "Q1", vcc, thr, p + "e1");
            addR(p + "R_E1", p + "e1", gnd, 100000.0);
            addNpn(p + "Q2", p + "c2", p + "e1", p + "tail_th");
            addNpn(p + "Q3", p + "c3", p + "e4", p + "tail_th");
            addNpn(p + "Q4", vcc, p + "v23", p + "e4");
            addR(p + "R_E4", p + "e4", gnd, 100000.0);
            addR(p + "R_C2", vcc, p + "c2", 6800.0);
            addR(p + "R_C3", vcc, p + "c3", 6800.0);
            addR(p + "R_TH", p + "tail_th", gnd, 10000.0);
            addPnp(p + "Q7", p + "b7", p + "b7", vcc);
            addR(p + "R_B7", p + "b7", gnd, 47000.0);
            addPnp(p + "Q8", p + "b5", p + "c2", vcc);
            addR(p + "R_B5", p + "b5", gnd, 4700.0);
            addNpn(p + "Q5", p + "b5", p + "b5", gnd);
            addNpn(p + "Q6", p + "c6", p + "b5", gnd);
            addR(p + "R_C6", vcc, p + "c6", 6800.0);
            addPnp(p + "Q9", p + "c9", p + "b7", vcc);
            addPnp(p + "Q10", gnd, thr, p + "e10");
            addR(p + "R_E10", vcc, p + "e10", 100000.0);
            addPnp(p + "Q11", p + "c11", p + "e10", p + "c9");
            addPnp(p + "Q12", p + "c12", p + "e13", p + "c9");
            addPnp(p + "Q13", gnd, p + "v13", p + "e13");
            addR(p + "R_E13", vcc, p + "e13", 100000.0);
            addR(p + "R_C11", p + "c11", gnd, 10000.0);
            addR(p + "R_C12", p + "c12", gnd, 10000.0);
            addNpn(p + "Q14", p + "ff_q", p + "b5", gnd);
            addNpn(p + "Q15", p + "ff_qn", p + "ff_q", gnd);
            addNpn(p + "Q16", p + "ff_qn", p + "c11", gnd);
            addPnp(p + "Q17", p + "ff_q", p + "b7", vcc);
            addPnp(p + "Q18", p + "ff_qn", p + "b7", vcc);
            addR(p + "R_FF1", vcc, p + "ff_q", 47000.0);
            addR(p + "R_FF2", vcc, p + "ff_qn", 47000.0);
            addNpn(p + "Q19", p + "drv", p + "ff_qn", p + "e19");
            addNpn(p + "Q20", vcc, p + "drv", p + "b21");
            addNpn(p + "Q21", vcc, p + "b21", vout);
            addNpn(p + "Q22", vout, p + "e19", gnd);
            addNpn(p + "Q23", disch, p + "e19", gnd);
            addR(p + "R_DRV", vcc, p + "drv", 15000.0);
            addR(p + "R_E19", p + "e19", gnd, 1500.0);
            addR(p + "R_B21", p + "b21", vout, 220.0);
        } else {
            out.push_back(e);
        }
    }
    return out;
}

TraceStats analyzeTrace(const std::vector<double>& y, double dt) {
    return numerics::waveformStats(y, dt);
}

ScopeAcqResult acquireScopeChannel(const std::vector<double>& rawTrace, double dt, const ScopeAcqConfig& cfg) {
    ScopeAcqResult res;
    const size_t n = rawTrace.size();
    if (n == 0) return res;
    res.dt = dt > 0.0 ? dt : 1e-6;
    res.sampleRateHz = 1.0 / res.dt;
    res.nyquistHz = 0.5 * res.sampleRateHz;
    res.recordLength = n;
    if (cfg.expectedSignalMaxFreqHz > 0.0 && cfg.expectedSignalMaxFreqHz >= res.nyquistHz) {
        res.aliased = true;
    }
    res.samples.resize(n, 0.0);

    if (cfg.coupling == ScopeCoupling::GND) {
        res.stats = analyzeTrace(res.samples, res.dt);
        return res;
    }

    double mean = 0.0;
    for (double v : rawTrace) mean += v * cfg.probeScale;
    mean /= static_cast<double>(n);

    // Copiar con escala de sonda, inversión, acoplamiento AC/DC
    for (size_t i = 0; i < n; ++i) {
        double v = rawTrace[i] * cfg.probeScale;
        if (cfg.coupling == ScopeCoupling::AC) v -= mean;
        if (cfg.invert) v = -v;
        res.samples[i] = v;
    }

    // Filtro RC pasa-bajas de 1 polo del front-end analógico (20 MHz, 100 MHz o 200 MHz FULL)
    const double fc = (cfg.bwLimitHz > 0.0) ? cfg.bwLimitHz : (cfg.bwLimit20MHz ? 20e6 : 0.0);
    if (fc > 0.0 && dt > 0.0) {
        const double rc = 1.0 / (2.0 * M_PI * fc);
        const double alpha = dt / (rc + dt);
        for (size_t i = 1; i < n; ++i)
            res.samples[i] = res.samples[i - 1] + alpha * (res.samples[i] - res.samples[i - 1]);
    }

    // Detectar cruce real de disparo sobre la traza acondicionada (con acoplamiento, holdoff, slope Either y tipo)
    {
        std::vector<double> trigSig = res.samples;
        if (cfg.trigCoupling == 1 || cfg.trigCoupling == 3) { // AC or LF Reject
            double mTrig = 0.0;
            for (double v : trigSig) mTrig += v;
            mTrig /= static_cast<double>(n);
            for (double& v : trigSig) v -= mTrig;
        }
        if (cfg.trigCoupling == 2 && dt > 0.0) { // HF Reject (~50 kHz LPF)
            const double rc = 1.0 / (2.0 * M_PI * 50e3);
            const double a = dt / (rc + dt);
            for (size_t i = 1; i < n; ++i) trigSig[i] = trigSig[i - 1] + a * (trigSig[i] - trigSig[i - 1]);
        }
        const double hyst = (cfg.trigCoupling == 4) ? std::max(0.15 * (cfg.voltsPerDiv > 0 ? cfg.voltsPerDiv : 1.0), 1e-4) : 0.0;
        const size_t holdoffSamples = (cfg.trigHoldoffS > 0.0 && dt > 0.0)
            ? std::min(n > 2 ? n - 2 : size_t(0), static_cast<size_t>(std::llround(cfg.trigHoldoffS / dt))) : size_t(0);
        const size_t startIdx = std::max(size_t(1), holdoffSamples);
        for (size_t i = startIdx; i < n; ++i) {
            const bool rise = (trigSig[i - 1] < cfg.trigLevel - hyst && trigSig[i] >= cfg.trigLevel + hyst);
            const bool fall = (trigSig[i - 1] > cfg.trigLevel + hyst && trigSig[i] <= cfg.trigLevel - hyst);
            const bool crossed = (cfg.trigSlope == TrigSlope::Rising) ? rise
                               : (cfg.trigSlope == TrigSlope::Falling) ? fall
                               : (rise || fall);
            if (!crossed) continue;
            if (cfg.trigType == 1 && cfg.trigPulseWidthS > 0.0 && dt > 0.0) { // PulseWidth > threshold
                size_t j = i + 1;
                while (j < n && ((rise && trigSig[j] >= cfg.trigLevel) || (fall && trigSig[j] <= cfg.trigLevel))) ++j;
                if (static_cast<double>(j - i) * dt < cfg.trigPulseWidthS) continue;
            }
            res.triggered = true;
            res.trigIndex = i;
            break;
        }
    }

    // Ruido determinista de front-end + cuantización ADC 8 bits (256 niveles en 8 div, rango +-4.2 div)
    const double vdiv = cfg.voltsPerDiv > 0 ? cfg.voltsPerDiv : 1.0;
    const double lsb = (cfg.acqMode == ScopeAcqMode::HighRes) ? ((8.0 * vdiv) / 1024.0) : ((8.0 * vdiv) / 256.0);
    const double clipLim = 4.2 * vdiv;
    const double vShift = cfg.offsetDiv * vdiv;
    double effNoise = cfg.noiseSigmaDiv;
    if (cfg.acqMode == ScopeAcqMode::Average) {
        const double avgN = static_cast<double>(std::clamp(cfg.averageCount, 2, 256));
        effNoise *= 0.25 * std::sqrt(4.0 / avgN);
    } else if (cfg.acqMode == ScopeAcqMode::HighRes) {
        effNoise *= 0.35;
    } else if (cfg.acqMode == ScopeAcqMode::PeakDetect) {
        // PeakDetect retains local extrema envelopes (slightly elevated peak envelope when noisy)
        effNoise *= 1.35;
    }
    for (size_t i = 0; i < n; ++i) {
        double v = res.samples[i] + vShift;
        if (effNoise > 0.0) {
            std::uint64_t h = static_cast<std::uint64_t>(i + 1) * 6364136223846793005ULL + cfg.seed * 1442695040888963407ULL;
            h ^= h >> 33; h *= 0xff51afd7ed558ccdULL; h ^= h >> 33;
            double u1 = ((h & 0xffffff) + 1.0) / 16777217.0;
            double u2 = (((h >> 24) & 0xffffff) + 1.0) / 16777217.0;
            double gauss = std::sqrt(-2.0 * std::log(u1)) * std::cos(2.0 * M_PI * u2);
            v += gauss * effNoise * vdiv;
        }
        if (v > clipLim) { v = clipLim; res.clipped = true; }
        else if (v < -clipLim) { v = -clipLim; res.clipped = true; }
        v = std::round(v / lsb) * lsb;
        res.samples[i] = v - vShift;
    }

    if (dt > 0.0 && n >= 4) {
        size_t skip = n > 100 ? n / 100 : 0;
        std::vector<double> trimmed(res.samples.begin() + static_cast<std::ptrdiff_t>(skip), res.samples.end());
        res.stats = analyzeTrace(trimmed, dt);
        // El cruce de la media no distingue ruido en CC de una onda periódica.
        // Umbral del simulador: medio paso ADC y 3 sigma del ruido configurado.
        const double usableRms = std::hypot(0.5 * lsb, 3.0 * std::max(0.0, cfg.noiseSigmaDiv) * vdiv);
        if (res.stats.rmsAc <= usableRms) {
            res.stats.freq = 0.0;
            res.stats.period = 0.0;
        }
    }
    return res;
}

FFTResult computeFFT(const std::vector<double>& y, double dt, FftWindow win) {
    FFTResult out;
    const size_t n = y.size();
    if (n < 4 || dt <= 0.0) return out;
    // Radix-2 Cooley-Tukey FFT O(N log N) hasta 16,384 puntos
    size_t N = 1;
    while (N * 2 <= n && N < 16384) N *= 2;
    double mean = 0.0;
    for (size_t i = 0; i < N; ++i) mean += y[i];
    mean /= static_cast<double>(N);

    std::vector<std::complex<double>> buf(N);
    double coherentGain = 0.0;
    for (size_t i = 0; i < N; ++i) {
        const double frac = static_cast<double>(i) / static_cast<double>(N - 1);
        double w = 1.0;
        if (win == FftWindow::Hanning) {
            w = 0.5 * (1.0 - std::cos(2.0 * M_PI * frac));
        } else if (win == FftWindow::Hamming) {
            w = 0.54 - 0.46 * std::cos(2.0 * M_PI * frac);
        } else if (win == FftWindow::Blackman) {
            w = 0.42 - 0.5 * std::cos(2.0 * M_PI * frac) + 0.08 * std::cos(4.0 * M_PI * frac);
        }
        coherentGain += w;
        buf[i] = std::complex<double>((y[i] - mean) * w, 0.0);
    }
    const double normDen = (win == FftWindow::Hanning) ? (static_cast<double>(N) * 0.5)
                                                        : std::max(1.0, coherentGain);
    // Reordenamiento bit-reversal
    for (size_t i = 1, j = 0; i < N; ++i) {
        size_t bit = N >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap(buf[i], buf[j]);
    }
    // Mariposas iterativas Radix-2
    for (size_t len = 2; len <= N; len <<= 1) {
        const double ang = -2.0 * M_PI / static_cast<double>(len);
        const std::complex<double> wlen(std::cos(ang), std::sin(ang));
        for (size_t i = 0; i < N; i += len) {
            std::complex<double> w(1.0, 0.0);
            const size_t halfLen = len >> 1;
            for (size_t j = 0; j < halfLen; ++j) {
                const auto u = buf[i + j];
                const auto v = buf[i + j + halfLen] * w;
                buf[i + j] = u + v;
                buf[i + j + halfLen] = u - v;
                w *= wlen;
            }
        }
    }

    const size_t half = N / 2;
    out.freqs.resize(half + 1);
    out.magDb.resize(half + 1);
    out.magLinear.resize(half + 1);
    for (size_t k = 0; k <= half; ++k) {
        const double mag = (2.0 * std::abs(buf[k])) / normDen;
        const double db = 20.0 * std::log10(std::max(mag, 1e-6));
        out.freqs[k] = static_cast<double>(k) / (static_cast<double>(N) * dt);
        out.magDb[k] = db;
        out.magLinear[k] = mag / std::sqrt(2.0); // Vrms
        if (k > 0 && db > out.peakDb) {
            out.peakDb = db;
            out.peakFreq = out.freqs[k];
        }
    }
    return out;
}

double dmmShuntOhms(double rangeFullScaleA) {
    // Ficha oficial GW Instek GDM-8341 (manual Rev. D p. 151):
    //   500 uA / 5 mA -> 100 Ohm; 50 mA / 500 mA -> 1 Ohm; 5 A / 10 A -> 0.01 Ohm
    if (rangeFullScaleA <= 0.0055) return 100.0;
    if (rangeFullScaleA <= 0.55) return 1.0;
    return 0.01;
}

double dmmInputOhms(double rangeFullScaleV, bool highInputZ) {
    // Ficha oficial GDM-8341 (pp. 80, 151): 500 mV y 5 V = 10 MOhm o >10 GOhm (INPUT R);
    // 50 V = 11.1 MOhm, 500 V = 10.1 MOhm, 1000 V = 10 MOhm
    if (rangeFullScaleV <= 5.5) return highInputZ ? 10.0e9 : 10.0e6;
    if (rangeFullScaleV <= 55.0) return 11.1e6;
    if (rangeFullScaleV <= 550.0) return 10.1e6;
    return 10.0e6;
}

DmmReading measureDmm(double rawValue, DmmMode mode, double manualFullScale, double contThresholdOhms) {
    DmmReading r;
    struct RangeSpec { double fs; double res; const char* unit; double scale; int dec; const char* label; };
    const bool acLimit750 = (mode == DmmMode::ACV || mode == DmmMode::DCACV);
    const RangeSpec vRanges[] = {
        {0.5,    1e-5, "mV", 1000.0, 2, "500 mV"},
        {5.0,    1e-4, "V",  1.0,    4, "5 V"},
        {50.0,   1e-3, "V",  1.0,    3, "50 V"},
        {500.0,  1e-2, "V",  1.0,    2, "500 V"},
        {acLimit750 ? 750.0 : 1000.0, 1e-1, "V", 1.0, 1, acLimit750 ? "750 V" : "1000 V"},
    };
    static const RangeSpec iRanges[] = {
        {0.0005, 1e-8, "uA", 1e6,    2, "500 uA"},
        {0.005,  1e-7, "mA", 1000.0, 4, "5 mA"},
        {0.05,   1e-6, "mA", 1000.0, 3, "50 mA"},
        {0.5,    1e-5, "mA", 1000.0, 2, "500 mA"},
        {5.0,    1e-4, "A",  1.0,    4, "5 A"},
        {10.0,   1e-3, "A",  1.0,    3, "10 A"},
    };
    static const RangeSpec rRanges[] = {
        {500.0,  1e-2, "Ω",  1.0,  2, "500 Ω"},
        {5e3,    1e-1, "kΩ", 1e-3, 4, "5 kΩ"},
        {50e3,   1.0,  "kΩ", 1e-3, 3, "50 kΩ"},
        {500e3,  10.0, "kΩ", 1e-3, 2, "500 kΩ"},
        {5e6,    100.0,"MΩ", 1e-6, 4, "5 MΩ"},
        {50e6,   1e3,  "MΩ", 1e-6, 3, "50 MΩ"},
    };

    // GDM-834X manual pp.34, 39, 44, 154. Numerical envelopes, not safe input ratings.
    const auto limit = [mode](double fs) {
        return fs * (((mode == DmmMode::DCI || mode == DmmMode::ACI || mode == DmmMode::DCACI) && fs == 10.) ? 1.20 : 1.02);
    };
    static const RangeSpec cRanges[] = {
        {5e-9,   1e-12, "nF", 1e9, 3, "5 nF"},
        {50e-9,  1e-11, "nF", 1e9, 2, "50 nF"},
        {500e-9, 1e-10, "nF", 1e9, 1, "500 nF"},
        {5e-6,   1e-9,  "uF", 1e6, 3, "5 uF"},
        {50e-6,  1e-8,  "uF", 1e6, 2, "50 uF"},
    };
    auto pick = [&](const RangeSpec* list, size_t cnt, double val) -> const RangeSpec* {
        double av = std::fabs(val);
        if (manualFullScale > 0.0) {
            for (size_t i = 0; i < cnt; ++i)
                if (std::fabs(list[i].fs - manualFullScale) <= list[i].fs * 0.25) return &list[i];
            return &list[cnt - 1];
        }
        for (size_t i = 0; i < cnt; ++i) {
            double lim = limit(list[i].fs);
            if (av <= lim) return &list[i];
        }
        return nullptr;
    };

    const RangeSpec* spec = nullptr;
    if (mode == DmmMode::DCV || mode == DmmMode::ACV || mode == DmmMode::DIODE || mode == DmmMode::DCACV) {
        spec = pick(vRanges, 5, rawValue);
        r.inputOhms = (mode == DmmMode::ACV || mode == DmmMode::DCACV) ? 1.e6 : (spec ? dmmInputOhms(spec->fs) : 10.0e6);
    } else if (mode == DmmMode::DBM) {
        return measureDmmDbm(rawValue, 600.0);
    } else if (mode == DmmMode::DCI || mode == DmmMode::ACI || mode == DmmMode::DCACI) {
        spec = pick(iRanges, 6, rawValue);
        r.shuntOhms = spec ? dmmShuntOhms(spec->fs) : 0.01;
    } else if (mode == DmmMode::OHM || mode == DmmMode::CONT) {
        if (rawValue < 0.0 || !std::isfinite(rawValue)) spec = nullptr;
        else if (mode == DmmMode::CONT) {
            // GW GDM-834X, pp.49,145,153. Fixed 5000 ohm range; configurable PASS beep threshold (0-1000 Ohm).
            static constexpr RangeSpec continuity{5000.,.1,"Ω",1.,1,"5000 Ω"};
            spec = &continuity;
        } else spec = pick(rRanges, 6, rawValue);
    } else if (mode == DmmMode::FREQ) {
        r.fullScale = 1e6; r.unit = "Hz"; r.rangeLabel = "AUTO";
        if (!std::isfinite(rawValue) || rawValue < 10. || rawValue > 1e6) {
            r.formatted = "----"; return r;
        }
        r.value = rawValue;
        const bool kilo = rawValue >= 1000.;
        if (kilo) r.unit = "kHz";
        const double display = kilo ? rawValue / 1000. : rawValue;
        char buf[64];
        std::snprintf(buf,sizeof(buf),"%.*f", display >= 1000. ? 1 : display >= 100. ? 2 : display >= 10. ? 3 : 4, display);
        r.formatted = buf;
        return r;
    } else if (mode == DmmMode::CAP) {
        if (!std::isfinite(rawValue) || rawValue <= 0.) { r.formatted = "----"; return r; }
        spec = pick(cRanges, 5, rawValue);
    }

    if (!spec || !std::isfinite(rawValue) || std::fabs(rawValue) > limit(spec->fs)) {
        r.overload = true;
        r.formatted = "OL";
        r.unit = spec ? spec->unit : "";
        r.rangeLabel = spec ? spec->label : "OL";
        r.fullScale = spec ? spec->fs : 0.0;
        return r;
    }

    double q = std::round(rawValue / spec->res) * spec->res;
    if (std::fabs(q) < spec->res * 0.5) q = 0.0;
    // GDM-834X pp.49,153: PASS below configured threshold (default 10 ohms), resolution 0.1 ohm.
    const double thr = std::clamp(contThresholdOhms, 0.0, 1000.0);
    if (mode == DmmMode::CONT) r.continuityBeep = q < thr;
    r.value = q;
    r.fullScale = spec->fs;
    r.unit = spec->unit;
    r.rangeLabel = manualFullScale > 0.0 ? spec->label : std::string("AUTO");
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.*f", spec->dec, q * spec->scale);
    r.formatted = buf;
    return r;
}

DmmReading measureDmmDbm(double rmsVolts, double refOhms) {
    DmmReading r;
    const double R = std::clamp(refOhms, 50.0, 10000.0);
    r.unit = "dBm";
    r.rangeLabel = std::to_string(static_cast<int>(std::llround(R))) + " Ω";
    r.inputOhms = 1.0e6;
    if (!std::isfinite(rmsVolts) || rmsVolts <= 1e-9) {
        r.value = -99.99;
        r.formatted = "----";
        return r;
    }
    const double pMilliW = (rmsVolts * rmsVolts) / R * 1000.0;
    const double dbm = 10.0 * std::log10(std::max(pMilliW, 1e-12));
    r.value = std::round(dbm * 100.0) / 100.0;
    char buf[48];
    std::snprintf(buf, sizeof(buf), "%.2f", r.value);
    r.formatted = buf;
    return r;
}

ThermalResult computeThermal(double voltageV, double currentA, double ratedPowerW, double rThetaJA, double ambientC) {
    ThermalResult th;
    th.powerW = std::fabs(voltageV * currentA);
    th.tempC = ambientC + th.powerW * rThetaJA;
    th.hot = th.powerW > ratedPowerW * 0.6 || th.tempC > 85.0;
    th.damaged = th.powerW > ratedPowerW || th.tempC > 150.0;
    return th;
}

} // namespace lab
