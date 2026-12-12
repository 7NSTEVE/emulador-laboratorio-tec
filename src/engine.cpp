#include "engine.h"
#include <algorithm>
#include <cmath>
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
};

Solution solveLinear(const std::vector<Element>& elements, double t, const LinSolveOpts& opts) {
    Solution sol;
    Index ix;
    ix.nodes["0"] = 0;
    auto ensure = [&](const std::string& nm) {
        const std::string k = nm.empty() ? "0" : nm;
        if (!ix.nodes.count(k)) ix.nodes[k] = static_cast<int>(ix.nodes.size());
    };
    for (const auto& e : elements) { ensure(e.a); ensure(e.b); if (e.kind == Element::Kind::VSource) ix.vsrc.push_back(&e); }
    const int n = ix.n();
    const int N = n + static_cast<int>(ix.vsrc.size());

    std::map<std::string, double> diodeV;
    for (const auto& e : elements)
        if (e.kind == Element::Kind::Diode)
            diodeV[e.id] = (opts.diodeGuess && opts.diodeGuess->count(e.id)) ? opts.diodeGuess->at(e.id) : 0.0;

    const bool hasDiode = !diodeV.empty();
    const int maxIter = opts.dc ? 100 : 50;
    std::vector<double> x;
    bool converged = !hasDiode;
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
                    double Vd = std::max(-5.0, std::min(diodeV[e.id], e.n >= 3.0 ? 5.0 : 2.0));
                    const double arg = std::max(-100.0, std::min(100.0, Vd / nVt));
                    const double Id = e.Is * (std::exp(arg) - 1.0);
                    const double Gd = std::max(e.Is * std::exp(arg) / nVt, 1e-12);
                    stampG(e.a, e.b, Gd);
                    stampI(e.a, e.b, Id - Gd * Vd); // I(a->b) = Gd*(Va-Vb) + Ieq
                    break;
                }
            }
        }
        if (!gaussSolve(M, x)) { sol.ok = false; return sol; }
        if (!hasDiode) break;
        // Newton-Raphson sobre los diodos: paso amortiguado a 0.5 V por iteración.
        double maxDelta = 0.0;
        for (const auto& e : elements) {
            if (e.kind != Element::Kind::Diode) continue;
            const double vnew = x[ix.idx(e.a)] - x[ix.idx(e.b)];
            double step = vnew - diodeV[e.id];
            maxDelta = std::max(maxDelta, std::fabs(step));
            step = std::max(-0.5, std::min(0.5, step));
            diodeV[e.id] += step;
        }
        if (maxDelta < 1e-9) { converged = true; break; }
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
Solution solveWithLimits(const std::vector<Element>& elements, double t, const LinSolveOpts& opts) {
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
                    Element is;
                    is.id = e.id; is.kind = Element::Kind::ISource; is.a = e.a; is.b = e.b;
                    is.I = -(*e.ilimit) * (supplied >= 0 ? 1.0 : -1.0); // entregar |Ilim| por `a`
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
            case Element::Kind::ISource: out[e.id] = e.I; break;
            case Element::Kind::VSource: out[e.id] = -(sol.branch.count(e.id) ? sol.branch.at(e.id) : 0.0); break;
        }
    }
    return out;
}

} // namespace

double sourceValue(const Element& el, double t) {
    const SourceDesc& s = el.source;
    switch (s.type) {
        case SourceDesc::Type::Dc: return s.value;
        case SourceDesc::Type::Step: return t >= s.t0 ? s.v1 : s.v0;
        case SourceDesc::Type::Sine: case SourceDesc::Type::Square:
        case SourceDesc::Type::Triangle: case SourceDesc::Type::Ramp: case SourceDesc::Type::Noise: {
            double frac = s.freq * t + s.phaseDeg / 360.0;
            frac -= std::floor(frac);
            const double amp = s.vpp / 2.0;
            if (s.type == SourceDesc::Type::Sine) return s.offset + amp * std::sin(2 * M_PI * frac);
            if (s.type == SourceDesc::Type::Square) return s.offset + (frac < s.duty ? amp : -amp);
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
    Solution sol = solveWithLimits(elements, 0.0, opts);
    if (!sol.ok) return sol;
    sol.currents = elementCurrents(elements, sol, nullptr, nullptr, 0.0);
    for (const auto& id : sol.limited) {
        for (const auto& e : elements)
            if (e.id == id && e.ilimit) sol.currents[id] = *e.ilimit;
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
    for (const auto& e : elements) {
        if (e.kind == Element::Kind::Capacitor) capV[e.id] = e.v0;
        if (e.kind == Element::Kind::Inductor) indI[e.id] = e.i0;
    }
    LinSolveOpts opts; opts.dt = tr.dt; opts.capState = &capV; opts.indState = &indI; opts.diodeGuess = &diodeGuess;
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
    st.duty = static_cast<double>(hi) / static_cast<double>(n);
    std::vector<double> crossings;
    for (size_t i = 1; i < n; ++i) {
        if (y[i - 1] < st.mean && y[i] >= st.mean) {
            const double denom = (y[i] - y[i - 1]) == 0.0 ? 1e-300 : (y[i] - y[i - 1]);
            crossings.push_back((static_cast<double>(i - 1) + (st.mean - y[i - 1]) / denom) * dt);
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
    const double lsb = (8.0 * vdiv) / 256.0;
    const double clipLim = 4.2 * vdiv;
    const double vShift = cfg.offsetDiv * vdiv;
    for (size_t i = 0; i < n; ++i) {
        double v = res.samples[i] + vShift;
        if (cfg.noiseSigmaDiv > 0.0) {
            std::uint64_t h = static_cast<std::uint64_t>(i + 1) * 6364136223846793005ULL + cfg.seed * 1442695040888963407ULL;
            h ^= h >> 33; h *= 0xff51afd7ed558ccdULL; h ^= h >> 33;
            double u1 = ((h & 0xffffff) + 1.0) / 16777217.0;
            double u2 = (((h >> 24) & 0xffffff) + 1.0) / 16777217.0;
            double gauss = std::sqrt(-2.0 * std::log(u1)) * std::cos(2.0 * M_PI * u2);
            v += gauss * cfg.noiseSigmaDiv * vdiv;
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
    // Potencia de 2 <= n (o hasta n completo con DFT directa para tamaños típicos <= 1024)
    size_t N = 1;
    while (N * 2 <= n && N < 1024) N *= 2;
    double mean = 0.0;
    for (size_t i = 0; i < N; ++i) mean += y[i];
    mean /= static_cast<double>(N);

    const size_t half = N / 2;
    out.freqs.resize(half + 1);
    out.magDb.resize(half + 1);
    for (size_t k = 0; k <= half; ++k) {
        double re = 0.0, im = 0.0;
        for (size_t i = 0; i < N; ++i) {
            // Ventana Hann para reducir fuga espectral
            double w = 0.5 * (1.0 - std::cos(2.0 * M_PI * i / static_cast<double>(N - 1)));
            double val = (y[i] - mean) * w;
            double ang = -2.0 * M_PI * static_cast<double>(k * i) / static_cast<double>(N);
            re += val * std::cos(ang);
            im += val * std::sin(ang);
        }
        double mag = (2.0 * std::hypot(re, im)) / (static_cast<double>(N) * 0.5);
        double db = 20.0 * std::log10(std::max(mag, 1e-6));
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
    if (mode == DmmMode::DCV || mode == DmmMode::ACV || mode == DmmMode::DIODE) {
        spec = pick(vRanges, 5, rawValue);
        r.inputOhms = mode == DmmMode::ACV ? 1.e6 : (spec ? dmmInputOhms(spec->fs) : 10.0e6);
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

ThermalResult computeThermal(double voltageV, double currentA, double ratedPowerW, double rThetaJA, double ambientC) {
    ThermalResult th;
    th.powerW = std::fabs(voltageV * currentA);
    th.tempC = ambientC + th.powerW * rThetaJA;
    th.hot = th.powerW > ratedPowerW * 0.6 || th.tempC > 85.0;
    th.damaged = th.powerW > ratedPowerW || th.tempC > 150.0;
    return th;
}

} // namespace lab
