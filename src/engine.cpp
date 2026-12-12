#include "engine.h"
#include "numerics/semiconductors.h"
#include <algorithm>
#include <cmath>
#include <complex>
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

// Gauss-Jordan con pivoteo parcial. Devuelve false si es singular.
bool gaussSolve(Matrix& m, std::vector<double>& x) {
    const int N = m.n;
    std::vector<std::vector<double>> M(N, std::vector<double>(N + 1, 0.0));
    for (int i = 0; i < N; ++i) { M[i] = m.a[i]; M[i][N] = m.b[i]; }
    for (int col = 0; col < N; ++col) {
        int piv = col;
        double best = std::fabs(M[col][col]);
        for (int r = col + 1; r < N; ++r)
            if (std::fabs(M[r][col]) > best) { best = std::fabs(M[r][col]); piv = r; }
        if (best < 1e-300) return false;
        if (piv != col) std::swap(M[col], M[piv]);
        const double d = M[col][col];
        for (int r = 0; r < N; ++r) {
            if (r == col) continue;
            const double f = M[r][col] / d;
            if (f == 0.0) continue;
            for (int c = col; c <= N; ++c) M[r][c] -= f * M[col][c];
        }
    }
    x.assign(N, 0.0);
    for (int i = 0; i < N; ++i) x[i] = M[i][N] / M[i][i];
    return true;
}

struct Index {
    std::map<std::string, int> nodes; // "0" -> 0
    std::vector<const Element*> vsrc;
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
};

Solution solveLinear(const std::vector<Element>& elements, double t, const LinSolveOpts& opts) {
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
    }
    const int n = ix.n();
    const int N = n + static_cast<int>(ix.vsrc.size());

    std::map<std::string, double> diodeV;
    std::map<std::string, std::pair<double, double>> bjtV;   // {Vbe, Vbc}
    std::map<std::string, std::pair<double, double>> nmosV;  // {Vgs, Vds}
    std::map<std::string, double> opampDiffV;                // V+ - V-
    std::map<std::string, std::pair<double, double>> gateV;  // {Va, Vb}
    bool hasNonlin = false;
    for (const auto& e : elements) {
        if (e.kind == Element::Kind::Diode || e.kind == Element::Kind::Zener) {
            diodeV[e.id] = (opts.diodeGuess && opts.diodeGuess->count(e.id)) ? opts.diodeGuess->at(e.id) : 0.0;
            hasNonlin = true;
        } else if (e.kind == Element::Kind::BjtNpn || e.kind == Element::Kind::BjtPnp) {
            bjtV[e.id] = {0.6, 0.0};
            hasNonlin = true;
        } else if (e.kind == Element::Kind::Nmos) {
            nmosV[e.id] = {e.vth, 1.0};
            hasNonlin = true;
        } else if (e.kind == Element::Kind::OpAmp) {
            opampDiffV[e.id] = 0.0;
            hasNonlin = true;
        } else if (e.kind == Element::Kind::LogicGate) {
            gateV[e.id] = {0.0, 0.0};
            hasNonlin = true;
        } else if (e.kind == Element::Kind::Ne555) {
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
            if (ia) M.a[ia][ia] += G;
            if (ib) M.a[ib][ib] += G;
            if (ia && ib) { M.a[ia][ib] -= G; M.a[ib][ia] -= G; }
        };
        auto stampI = [&](const std::string& a, const std::string& b, double I) {
            const int ia = ix.idx(a), ib = ix.idx(b);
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
                    double id = 0.0, gm = 0.0, gds = 1e-11;
                    if (vgs > e.vth) {
                        const double vov = vgs - e.vth;
                        if (vds < vov) {
                            id = e.kp * (vov * vds - 0.5 * vds * vds) * (1.0 + e.lambda * vds);
                            gm = e.kp * vds * (1.0 + e.lambda * vds);
                            gds = e.kp * (vov - vds) * (1.0 + e.lambda * vds)
                                + e.kp * (vov * vds - 0.5 * vds * vds) * e.lambda + 1e-11;
                        } else {
                            id = 0.5 * e.kp * vov * vov * (1.0 + e.lambda * vds);
                            gm = e.kp * vov * (1.0 + e.lambda * vds);
                            gds = 0.5 * e.kp * vov * vov * e.lambda + 1e-11;
                        }
                    }
                    const int iD = ix.idx(nD), iG = ix.idx(e.b), iS = ix.idx(nS);
                    stampEntry(iD, iD, gds); stampEntry(iD, iG, gm); stampEntry(iD, iS, -(gds + gm));
                    stampEntry(iS, iD, -gds); stampEntry(iS, iG, -gm); stampEntry(iS, iS, gds + gm);
                    const double ieq = id - gm * vgs - gds * vds;
                    stampRhs(iD, -ieq);
                    stampRhs(iS, ieq);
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
            }
        }
        if (!gaussSolve(M, x)) { sol.ok = false; return sol; }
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
        }
        if (!hasNonlin) break;
        // Newton-Raphson amortiguado con limitación PN logarítmica (Vcrit)
        double maxDelta = 0.0;
        for (const auto& e : elements) {
            if (e.kind == Element::Kind::Diode) {
                const double vnew = x[ix.idx(e.a)] - x[ix.idx(e.b)];
                const double vold = diodeV[e.id];
                maxDelta = std::max(maxDelta, std::fabs(vnew - vold));
                const double nVt = e.n * kVt;
                const double vcrit = numerics::criticalJunctionVoltage(e.Is, nVt);
                double vnext = numerics::limitJunctionVoltage(vnew, vold, nVt, vcrit);
                vnext = std::clamp(vnext, vold - 2.0, vold + 2.0);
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
                double d1 = vbeNew - bjtV[e.id].first;
                double d2 = vbcNew - bjtV[e.id].second;
                maxDelta = std::max({maxDelta, std::fabs(d1), std::fabs(d2)});
                bjtV[e.id].first += std::clamp(d1, -0.25, 0.25);
                bjtV[e.id].second += std::clamp(d2, -0.25, 0.25);
            } else if (e.kind == Element::Kind::Nmos) {
                const double vgsNew = x[ix.idx(e.b)] - x[ix.idx(e.c)];
                const double vdsNew = x[ix.idx(e.a)] - x[ix.idx(e.c)];
                double d1 = vgsNew - nmosV[e.id].first;
                double d2 = vdsNew - nmosV[e.id].second;
                maxDelta = std::max({maxDelta, std::fabs(d1), std::fabs(d2)});
                nmosV[e.id].first += std::clamp(d1, -0.6, 0.6);
                nmosV[e.id].second += std::clamp(d2, -1.0, 1.0);
            } else if (e.kind == Element::Kind::OpAmp) {
                const double vdNew = x[ix.idx(e.a)] - x[ix.idx(e.b)];
                double step = vdNew - opampDiffV[e.id];
                maxDelta = std::max(maxDelta, std::fabs(step));
                if (std::fabs(step) > 0.2) step *= 0.5;
                opampDiffV[e.id] += step;
            } else if (e.kind == Element::Kind::LogicGate) {
                const double vaNew = x[ix.idx(e.a)], vbNew = x[ix.idx(e.b)];
                double d1 = vaNew - gateV[e.id].first;
                double d2 = vbNew - gateV[e.id].second;
                maxDelta = std::max({maxDelta, std::fabs(d1), std::fabs(d2)});
                gateV[e.id].first += std::clamp(d1, -0.8, 0.8);
                gateV[e.id].second += std::clamp(d2, -0.8, 0.8);
            }
        }
        if (maxDelta < 1e-8 && iter >= 1) { converged = true; break; }
        converged = false;
    }
    sol.ok = true;
    sol.converged = converged;
    sol.iterations = iter + 1;
    sol.diodeV = diodeV;
    for (const auto& [name, i] : ix.nodes) sol.nodeV[name] = x[i];
    for (size_t j = 0; j < ix.vsrc.size(); ++j) sol.branch[ix.vsrc[j]->id] = x[n + static_cast<int>(j)];
    return sol;
}

// CV/CC: re-resuelve sustituyendo la fuente limitada por una fuente de corriente.
Solution solveWithLimits(const std::vector<Element>& elements, double t, const LinSolveOpts& opts,
                         std::map<std::string, double>* limitedSignedCurrents = nullptr) {
    std::vector<Element> els = elements;
    // Recuerdan los Element* de vsrc dentro de solveLinear corresponden a `els`;
    // al sustituir, reconstruimos el vector y volvemos a resolver.
    Solution sol = solveLinear(els, t, opts);
    if (!sol.ok) return sol;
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
                    if (limitedSignedCurrents) (*limitedSignedCurrents)[e.id] = signedLim;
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
        sol = solveLinear(els, t, opts);
        if (!sol.ok) break;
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
        case SourceDesc::Type::Triangle: case SourceDesc::Type::Ramp: case SourceDesc::Type::Noise: {
            double frac = s.freq * t + s.phaseDeg / 360.0;
            frac -= std::floor(frac);
            const double amp = s.vpp / 2.0;
            if (s.type == SourceDesc::Type::Sine) return s.offset + amp * std::sin(2 * M_PI * frac);
            if (s.type == SourceDesc::Type::Square || s.type == SourceDesc::Type::Pulse) {
                const double d = std::clamp(s.duty, 0.01, 0.99);
                return s.offset + (frac < d ? amp : -amp);
            }
            if (s.type == SourceDesc::Type::Triangle) {
                const double d = s.duty <= 0.0 || s.duty >= 1.0 ? 0.5 : s.duty;
                return s.offset + (frac < d ? -amp + 2 * amp * (frac / d) : amp - 2 * amp * ((frac - d) / (1 - d)));
            }
            if (s.type == SourceDesc::Type::Ramp) return s.offset - amp + 2 * amp * frac;
            const long long nn = static_cast<long long>(std::floor(s.freq * t * 97.0)) + s.seed * 131LL;
            const double h = std::sin(static_cast<double>(nn) * 127.1 + s.seed * 311.7) * 43758.5453;
            return s.offset + amp * 2.0 * ((h - std::floor(h)) - 0.5);
        }
    }
    return 0.0;
}

Solution solveDC(const std::vector<Element>& elements) {
    LinSolveOpts opts; opts.dc = true;
    std::map<std::string, double> limSigned;
    Solution sol = solveWithLimits(elements, 0.0, opts, &limSigned);
    if (!sol.ok) return sol;
    sol.currents = elementCurrents(elements, sol, nullptr, nullptr, 0.0);
    for (const auto& id : sol.limited) {
        if (limSigned.count(id)) {
            sol.currents[id] = limSigned.at(id);
        } else {
            for (const auto& e : elements)
                if (e.id == id && e.ilimit) sol.currents[id] = *e.ilimit;
        }
    }
    return sol;
}

TransientResult solveTransient(const std::vector<Element>& elements, double tEnd, int steps,
                               const std::vector<std::string>& watchNodes,
                               const std::vector<std::string>& watchElements) {
    TransientResult tr;
    tr.tEnd = tEnd; tr.steps = steps; tr.dt = steps > 0 ? tEnd / steps : 0.0;
    for (const auto& w : watchNodes) tr.traces[w].assign(steps + 1, 0.0);
    for (const auto& id : watchElements) tr.elemTraces[id].assign(steps + 1, 0.0);
    for (const auto& e : elements)
        if (e.kind == Element::Kind::VSource || e.kind == Element::Kind::ISource)
            tr.srcTraces[e.id].assign(steps + 1, 0.0);

    std::map<std::string, double> capV, indI, diodeGuess;
    std::map<std::string, bool> ne555High;
    for (const auto& e : elements) {
        if (e.kind == Element::Kind::Capacitor) capV[e.id] = e.v0;
        if (e.kind == Element::Kind::Inductor) indI[e.id] = e.i0;
        if (e.kind == Element::Kind::Ne555) ne555High[e.id] = true;
    }
    LinSolveOpts opts; opts.dt = tr.dt; opts.capState = &capV; opts.indState = &indI; opts.diodeGuess = &diodeGuess; opts.ne555State = &ne555High;
    Solution last;
    for (int s = 0; s <= steps; ++s) {
        const double t = s * tr.dt;
        Solution sol = solveWithLimits(elements, t, opts);
        if (!sol.ok) { tr.ok = false; tr.error = "matriz singular en t=" + std::to_string(t); return tr; }
        last = sol;
        for (const auto& id : sol.limited)
            if (std::find(tr.limited.begin(), tr.limited.end(), id) == tr.limited.end()) tr.limited.push_back(id);
        diodeGuess = sol.diodeV;
        for (const auto& w : watchNodes) tr.traces[w][s] = sol.V(w);
        for (const auto& e : elements) {
            if (e.kind == Element::Kind::VSource)
                tr.srcTraces[e.id][s] = -(sol.branch.count(e.id) ? sol.branch.at(e.id) : 0.0);
            else if (e.kind == Element::Kind::ISource)
                tr.srcTraces[e.id][s] = e.I;
        }
        if (!watchElements.empty()) {
            auto cur = elementCurrents(elements, sol, &capV, &indI, tr.dt);
            for (const auto& id : watchElements) tr.elemTraces[id][s] = cur.count(id) ? cur.at(id) : 0.0;
        }
        for (const auto& e : elements) {
            if (e.kind == Element::Kind::Capacitor) capV[e.id] = sol.V(e.a) - sol.V(e.b);
            if (e.kind == Element::Kind::Inductor) indI[e.id] += (tr.dt / e.L) * (sol.V(e.a) - sol.V(e.b));
            if (e.kind == Element::Kind::Ne555) {
                const double vcc = e.d.empty() ? 5.0 : sol.V(e.d);
                const double vgnd = e.e.empty() ? 0.0 : sol.V(e.e);
                const double va = sol.V(e.a);
                if (va >= vgnd + (vcc - vgnd) * (2.0 / 3.0)) ne555High[e.id] = false;
                else if (va <= vgnd + (vcc - vgnd) * (1.0 / 3.0)) ne555High[e.id] = true;
            }
        }
    }
    tr.ok = true;
    tr.final = last;
    return tr;
}

TraceStats analyzeTrace(const std::vector<double>& y, double dt) {
    TraceStats st;
    const size_t n = y.size();
    if (n == 0 || dt <= 0) return st;
    double mn = y[0], mx = y[0], sum = 0;
    for (double v : y) { sum += v; mn = std::min(mn, v); mx = std::max(mx, v); }
    st.mean = sum / static_cast<double>(n);
    double var = 0;
    size_t hi = 0;
    for (double v : y) { var += (v - st.mean) * (v - st.mean); if (v > st.mean) ++hi; }
    st.rmsAc = std::sqrt(var / static_cast<double>(n));
    st.rms = std::sqrt(st.rmsAc * st.rmsAc + st.mean * st.mean);
    st.vpp = mx - mn; st.vmin = mn; st.vmax = mx;
    st.amplitude = st.vpp;
    st.duty = static_cast<double>(hi) / static_cast<double>(n);
    // 10%-90% rise time y 90%-10% fall time (TEC Lab 6 Parte B y mediciones GDS-1202B)
    if (st.vpp > 1e-6 && n >= 8) {
        const double v10 = mn + 0.1 * st.vpp;
        const double v90 = mn + 0.9 * st.vpp;
        double t10 = -1.0, t90 = -1.0;
        for (size_t i = 1; i < n; ++i) {
            if (t10 < 0.0 && y[i - 1] <= v10 && y[i] > v10) {
                const double den = std::max(1e-30, y[i] - y[i - 1]);
                t10 = (static_cast<double>(i - 1) + (v10 - y[i - 1]) / den) * dt;
            } else if (t10 >= 0.0 && y[i - 1] < v90 && y[i] >= v90) {
                const double den = std::max(1e-30, y[i] - y[i - 1]);
                t90 = (static_cast<double>(i - 1) + (v90 - y[i - 1]) / den) * dt;
                if (t90 > t10) { st.riseTime = t90 - t10; break; }
            }
        }
        double f90 = -1.0, f10 = -1.0;
        for (size_t i = 1; i < n; ++i) {
            if (f90 < 0.0 && y[i - 1] >= v90 && y[i] < v90) {
                const double den = std::max(1e-30, y[i - 1] - y[i]);
                f90 = (static_cast<double>(i - 1) + (y[i - 1] - v90) / den) * dt;
            } else if (f90 >= 0.0 && y[i - 1] > v10 && y[i] <= v10) {
                const double den = std::max(1e-30, y[i - 1] - y[i]);
                f10 = (static_cast<double>(i - 1) + (y[i - 1] - v10) / den) * dt;
                if (f10 > f90) { st.fallTime = f10 - f90; break; }
            }
        }
    }
    std::vector<double> crossings;
    // Histéresis Schmitt del 10 % de Vpp para rechazar ruido ADC sobre rampas lentas / triangulares (Lab 6)
    const double hyst = 0.10 * st.vpp;
    bool armedLow = (y[0] < st.mean - hyst);
    for (size_t i = 1; i < n; ++i) {
        if (y[i - 1] < st.mean - hyst) armedLow = true;
        if (armedLow && y[i - 1] < st.mean && y[i] >= st.mean) {
            const double denom = (y[i] - y[i - 1]) == 0.0 ? 1e-300 : (y[i] - y[i - 1]);
            crossings.push_back((static_cast<double>(i - 1) + (st.mean - y[i - 1]) / denom) * dt);
            armedLow = false;
        }
    }
    if (crossings.size() >= 2) {
        st.period = (crossings.back() - crossings.front()) / static_cast<double>(crossings.size() - 1);
        st.freq = st.period > 0 ? 1.0 / st.period : 0.0;
    }
    return st;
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

    // Filtro RC pasa-bajas de 1 polo si BW Limit 20 MHz activo
    if (cfg.bwLimit20MHz && dt > 0.0) {
        const double fc = 20e6;
        const double rc = 1.0 / (2.0 * M_PI * fc);
        const double alpha = dt / (rc + dt);
        for (size_t i = 1; i < n; ++i)
            res.samples[i] = res.samples[i - 1] + alpha * (res.samples[i] - res.samples[i - 1]);
    }

    // Detectar cruce real de disparo sobre la traza acondicionada
    for (size_t i = 1; i < n; ++i) {
        const bool crossed = (cfg.trigSlope == TrigSlope::Rising)
            ? (res.samples[i - 1] < cfg.trigLevel && res.samples[i] >= cfg.trigLevel)
            : (res.samples[i - 1] > cfg.trigLevel && res.samples[i] <= cfg.trigLevel);
        if (crossed) {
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
    if (cfg.acqMode == ScopeAcqMode::Average) effNoise *= 0.25;
    else if (cfg.acqMode == ScopeAcqMode::HighRes) effNoise *= 0.35;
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

FFTResult computeFFT(const std::vector<double>& y, double dt) {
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
    for (size_t i = 0; i < N; ++i) {
        const double w = 0.5 * (1.0 - std::cos(2.0 * M_PI * static_cast<double>(i) / static_cast<double>(N - 1)));
        buf[i] = std::complex<double>((y[i] - mean) * w, 0.0);
    }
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
    for (size_t k = 0; k <= half; ++k) {
        const double mag = (2.0 * std::abs(buf[k])) / (static_cast<double>(N) * 0.5);
        const double db = 20.0 * std::log10(std::max(mag, 1e-6));
        out.freqs[k] = static_cast<double>(k) / (static_cast<double>(N) * dt);
        out.magDb[k] = db;
        if (k > 0 && db > out.peakDb) {
            out.peakDb = db;
            out.peakFreq = out.freqs[k];
        }
    }
    return out;
}

double dmmShuntOhms(double rangeFullScaleA) {
    // Ficha oficial GW Instek GDM-8341:
    //   500 uA / 5 mA -> 100 Ohm; 50 mA / 500 mA -> 1 Ohm; 5 A / 10 A -> 0.05 Ohm (aprox.)
    if (rangeFullScaleA <= 0.0055) return 100.0;
    if (rangeFullScaleA <= 0.55) return 1.0;
    return 0.05;
}

double dmmInputOhms(double rangeFullScaleV) {
    // Ficha oficial GDM-8341: 500 mV y 5 V = 10 MOhm, 50 V = 11.1 MOhm, 500 V = 10.1 MOhm, 1000 V = 10 MOhm
    if (rangeFullScaleV <= 5.5) return 10.0e6;
    if (rangeFullScaleV <= 55.0) return 11.1e6;
    if (rangeFullScaleV <= 550.0) return 10.1e6;
    return 10.0e6;
}

DmmReading measureDmm(double rawValue, DmmMode mode, double manualFullScale) {
    DmmReading r;
    struct RangeSpec { double fs; double res; const char* unit; double scale; int dec; const char* label; };
    const RangeSpec vRanges[] = {
        {0.5,    1e-5, "mV", 1000.0, 2, "500 mV"},
        {5.0,    1e-4, "V",  1.0,    4, "5 V"},
        {50.0,   1e-3, "V",  1.0,    3, "50 V"},
        {500.0,  1e-2, "V",  1.0,    2, "500 V"},
        {mode == DmmMode::ACV ? 750.0 : 1000.0, 1e-1, "V", 1.0, 1, mode == DmmMode::ACV ? "750 V" : "1000 V"},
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
        return fs * (((mode == DmmMode::DCI || mode == DmmMode::ACI) && fs == 10.) ? 1.20 : 1.02);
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
    } else if (mode == DmmMode::DCI || mode == DmmMode::ACI) {
        spec = pick(iRanges, 6, rawValue);
        r.shuntOhms = spec ? dmmShuntOhms(spec->fs) : 0.05;
    } else if (mode == DmmMode::OHM || mode == DmmMode::CONT) {
        if (rawValue < 0.0 || !std::isfinite(rawValue)) spec = nullptr;
        else if (mode == DmmMode::CONT) {
            // GW GDM-834X, pp.49,145,153. Fixed 5000 ohm range; default PASS beep flag only.
            static constexpr RangeSpec continuity{5000.,.1,"Ω",1.,1,"5000 Ω"};
            spec = &continuity;
            r.continuityBeep = rawValue < 10.;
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
