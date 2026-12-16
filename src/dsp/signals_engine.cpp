#include "dsp/signals_engine.h"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <numbers>
#include <numeric>
#include <random>
#include <sstream>

namespace lab::dsp {

namespace {

constexpr double kPi = std::numbers::pi_v<double>;
using Cpx = std::complex<double>;

std::string jsonEscape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default: out += c; break;
        }
    }
    return out;
}

std::string fmtNum(double v) {
    if (!std::isfinite(v)) return "0";
    std::ostringstream oss;
    oss << std::setprecision(8) << v;
    return oss.str();
}

std::string vecToJson(const std::vector<double>& v, std::size_t maxPoints = 0) {
    std::ostringstream oss;
    oss << '[';
    if (!v.empty()) {
        const std::size_t step = (maxPoints > 0 && v.size() > maxPoints)
                                     ? std::max<std::size_t>(1, v.size() / maxPoints)
                                     : 1;
        bool first = true;
        for (std::size_t i = 0; i < v.size(); i += step) {
            if (!first) oss << ',';
            first = false;
            oss << fmtNum(v[i]);
        }
    }
    oss << ']';
    return oss.str();
}

void fftRadix2InPlace(std::vector<Cpx>& a, bool inverse) {
    const std::size_t n = a.size();
    for (std::size_t i = 1, j = 0; i < n; ++i) {
        std::size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap(a[i], a[j]);
    }
    for (std::size_t len = 2; len <= n; len <<= 1) {
        const double ang = 2.0 * kPi / static_cast<double>(len) * (inverse ? 1.0 : -1.0);
        const Cpx wlen(std::cos(ang), std::sin(ang));
        for (std::size_t i = 0; i < n; i += len) {
            Cpx w(1.0, 0.0);
            for (std::size_t j = 0; j < len / 2; ++j) {
                const Cpx u = a[i + j];
                const Cpx v = a[i + j + len / 2] * w;
                a[i + j] = u + v;
                a[i + j + len / 2] = u - v;
                w *= wlen;
            }
        }
    }
    if (inverse) {
        for (auto& c : a) c /= static_cast<double>(n);
    }
}

std::vector<Cpx> fftCore(const std::vector<Cpx>& input, bool inverse) {
    const std::size_t n = input.size();
    if (n <= 1) return input;
    if ((n & (n - 1)) == 0) {
        auto out = input;
        fftRadix2InPlace(out, inverse);
        return out;
    }
    // Bluestein chirp-z O(N log N)
    std::size_t m = 1;
    while (m < 2 * n - 1) m <<= 1;

    const double sign = inverse ? 1.0 : -1.0;
    std::vector<Cpx> chirp(n);
    for (std::size_t k = 0; k < n; ++k) {
        const double kk = static_cast<double>((static_cast<std::uint64_t>(k) * k) % (2 * n));
        const double ang = sign * kPi * kk / static_cast<double>(n);
        chirp[k] = Cpx(std::cos(ang), std::sin(ang));
    }

    std::vector<Cpx> a(m, {0.0, 0.0});
    std::vector<Cpx> b(m, {0.0, 0.0});
    for (std::size_t k = 0; k < n; ++k) a[k] = input[k] * chirp[k];
    b[0] = std::conj(chirp[0]);
    for (std::size_t k = 1; k < n; ++k) {
        const Cpx c = std::conj(chirp[k]);
        b[k] = c;
        b[m - k] = c;
    }

    fftRadix2InPlace(a, false);
    fftRadix2InPlace(b, false);
    for (std::size_t i = 0; i < m; ++i) a[i] *= b[i];
    fftRadix2InPlace(a, true);

    std::vector<Cpx> out(n);
    for (std::size_t k = 0; k < n; ++k) {
        out[k] = a[k] * chirp[k];
        if (inverse) out[k] /= static_cast<double>(n);
    }
    return out;
}

// Mismos coeficientes para prod (1 - r_k z^-1) y prod (s - r_k).
std::vector<double> polynomialFromRoots(const std::vector<Cpx>& roots) {
    std::vector<Cpx> c = {{1.0, 0.0}};
    for (const auto& r : roots) {
        std::vector<Cpx> next(c.size() + 1, {0.0, 0.0});
        for (std::size_t i = 0; i < c.size(); ++i) {
            next[i] += c[i];
            next[i + 1] -= c[i] * r;
        }
        c = std::move(next);
    }
    std::vector<double> out(c.size(), 0.0);
    for (std::size_t i = 0; i < c.size(); ++i) out[i] = c[i].real();
    return out;
}

double normalizedCorrelation(const std::vector<double>& a,
                             const std::vector<double>& b,
                             std::size_t startIdx,
                             std::size_t endIdx,
                             int lagB = 0) {
    if (a.empty() || b.empty() || endIdx <= startIdx) return 0.0;
    double meanA = 0.0, meanB = 0.0;
    std::size_t count = 0;
    for (std::size_t i = startIdx; i < endIdx && i < a.size(); ++i) {
        const int j = static_cast<int>(i) + lagB;
        if (j < 0 || j >= static_cast<int>(b.size())) continue;
        meanA += a[i];
        meanB += b[static_cast<std::size_t>(j)];
        ++count;
    }
    if (count < 4) return 0.0;
    meanA /= static_cast<double>(count);
    meanB /= static_cast<double>(count);

    double num = 0.0, da = 0.0, db = 0.0;
    for (std::size_t i = startIdx; i < endIdx && i < a.size(); ++i) {
        const int j = static_cast<int>(i) + lagB;
        if (j < 0 || j >= static_cast<int>(b.size())) continue;
        const double xa = a[i] - meanA;
        const double xb = b[static_cast<std::size_t>(j)] - meanB;
        num += xa * xb;
        da += xa * xa;
        db += xb * xb;
    }
    const double den = std::sqrt(da * db);
    return (den > 1e-15) ? (num / den) : 0.0;
}

// El prototipo continuo usa wc = 2π fc. Solo la transformación a z requiere
// predeformar wc; reutilizarla al evaluar H(jω) desplazaría el corte físico.
std::vector<Cpx> lowpassPoles(int order, double wc, double rippleDb) {
    const double eps = std::sqrt(std::expm1(std::numbers::ln10 * rippleDb / 10.0));
    const double v0 = rippleDb > 0.0 ? std::asinh(1.0 / eps) / order : 0.0;
    const double sh = rippleDb > 0.0 ? std::sinh(v0) : 1.0;
    const double ch = rippleDb > 0.0 ? std::cosh(v0) : 1.0;
    std::vector<Cpx> poles;
    poles.reserve(static_cast<std::size_t>(order));
    for (int k = 1; k <= order; ++k) {
        const double theta = kPi * (2.0 * k - 1.0) / (2.0 * order);
        poles.emplace_back(-wc * sh * std::sin(theta), wc * ch * std::cos(theta));
    }
    return poles;
}

double lowpassGain(int order, double rippleDb) {
    return order % 2 == 0 ? std::pow(10.0, -rippleDb / 20.0) : 1.0;
}

DigitalFilter bilinearFromAnalogPoles(const std::vector<Cpx>& analogPoles,
                                      double dcGain,
                                      double fs,
                                      const std::string& kind) {
    DigitalFilter f;
    f.kind = kind;
    f.fs = fs;
    const double twoFs = 2.0 * fs;
    std::vector<Cpx> zPoles;
    std::vector<Cpx> zZeros;
    zPoles.reserve(analogPoles.size());
    zZeros.reserve(analogPoles.size());
    for (const auto& p : analogPoles) {
        zPoles.push_back((twoFs + p) / (twoFs - p));
        zZeros.emplace_back(-1.0, 0.0);
    }
    f.a = polynomialFromRoots(zPoles);
    f.b = polynomialFromRoots(zZeros);

    double sumB = 0.0, sumA = 0.0;
    for (double v : f.b) sumB += v;
    for (double v : f.a) sumA += v;
    if (std::abs(sumB) > 1e-15) {
        const double scale = dcGain * (sumA / sumB);
        for (double& v : f.b) v *= scale;
    }
    f.ok = true;
    return f;
}

double qFunc(double x) {
    return 0.5 * std::erfc(x / std::numbers::sqrt2);
}

double theoreticalBer(DigitalModScheme scheme, double ebN0Lin) {
    switch (scheme) {
        case DigitalModScheme::BPSK:
        case DigitalModScheme::QPSK:
            return 0.5 * std::erfc(std::sqrt(ebN0Lin));
        case DigitalModScheme::FSK:
            return 0.5 * std::erfc(std::sqrt(0.5 * ebN0Lin));
        case DigitalModScheme::ASK:
            return qFunc(std::sqrt(ebN0Lin)); // OOK antipodal/unipolar coherente (E_b = A^2/2 => d/2sigma = sqrt(Eb/N0))
    }
    return 0.5;
}

// Interpolación Nyquist de la coordenada recibida, no una segunda secuencia
// de bits aleatorios. Cada T coincide exactamente con el detector y conserva
// el ruido de la constelación. Entre símbolos se usa coseno alzado (β=1/2).
void buildDecisionEye(DigitalModResult& r, DigitalModScheme scheme) {
    constexpr int samplesPerSymbol = 16;
    constexpr int radius = 8;
    constexpr int traceCount = 24;
    constexpr int traceLength = 2 * samplesPerSymbol + 1;
    r.eyeStartSymbol = radius;
    r.eyeRolloff = 0.5;
    r.eyeQuantity = scheme == DigitalModScheme::FSK ? "Q-I" : "I";
    r.eyeThreshold = scheme == DigitalModScheme::ASK ? std::numbers::sqrt2 / 2.0 : 0.0;
    r.eyeTraces.assign(traceCount, std::vector<double>(traceLength));
    for (int i = 0; i < traceLength; ++i) {
        const double t = static_cast<double>(i) / samplesPerSymbol;
        r.eyeTime.push_back(t);
        for (int k = -radius; k <= radius + 2; ++k) {
            const double u = t - k;
            if (std::abs(u) > radius) continue;
            // Los ceros en ±1 incluyen el límite del cociente 0/0 para β=1/2.
            if (i % samplesPerSymbol == 0 && u != 0.0) continue;
            const double tap = u == 0.0 ? 1.0 :
                std::sin(kPi * u) / (kPi * u) * std::cos(kPi * r.eyeRolloff * u) / (1.0 - u * u);
            for (int j = 0; j < traceCount; ++j) {
                const auto index = static_cast<std::size_t>(r.eyeStartSymbol + j + k);
                const double observed = scheme == DigitalModScheme::FSK
                    ? r.constellationQ[index] - r.constellationI[index] : r.constellationI[index];
                r.eyeTraces[j][i] += tap * observed;
            }
        }
    }
}

} // namespace

// ============================================================================
// Síntesis, Convolución, Correlación y FFT
// ============================================================================

std::vector<double> timeAxis(double fs, int nSamples, bool centered) {
    if (fs <= 0.0 || nSamples <= 0) return {};
    const double ts = 1.0 / fs;
    std::vector<double> t(static_cast<std::size_t>(nSamples));
    const double t0 = centered ? (-0.5 * ts * static_cast<double>(nSamples - 1)) : 0.0;
    for (int i = 0; i < nSamples; ++i) t[static_cast<std::size_t>(i)] = t0 + static_cast<double>(i) * ts;
    return t;
}

std::vector<double> genRect(const std::vector<double>& t, double width, double center) {
    std::vector<double> y(t.size(), 0.0);
    const double half = 0.5 * std::max(1e-12, width);
    for (std::size_t i = 0; i < t.size(); ++i) {
        y[i] = (std::abs(t[i] - center) < half) ? 1.0 : 0.0;
    }
    return y;
}

std::vector<double> genTri(const std::vector<double>& t, double halfWidth, double center) {
    std::vector<double> y(t.size(), 0.0);
    const double hw = std::max(1e-12, halfWidth);
    for (std::size_t i = 0; i < t.size(); ++i) {
        const double u = std::abs(t[i] - center) / hw;
        y[i] = (u < 1.0) ? (1.0 - u) : 0.0;
    }
    return y;
}

std::vector<double> genSinc(const std::vector<double>& t, double scale) {
    std::vector<double> y(t.size(), 0.0);
    for (std::size_t i = 0; i < t.size(); ++i) {
        const double u = t[i] * scale;
        y[i] = (std::abs(u) < 1e-12) ? 1.0 : (std::sin(kPi * u) / (kPi * u));
    }
    return y;
}

std::vector<double> genStep(const std::vector<double>& t, double t0) {
    std::vector<double> y(t.size(), 0.0);
    for (std::size_t i = 0; i < t.size(); ++i) y[i] = (t[i] >= t0) ? 1.0 : 0.0;
    return y;
}

std::vector<double> genTripleSinc(const std::vector<double>& t, double Ta) {
    std::vector<double> y(t.size(), 0.0);
    const double invTa = 2.0 / std::max(1e-12, Ta);
    auto sc = [](double u) { return std::abs(u) < 1e-12 ? 1.0 : std::sin(kPi * u) / (kPi * u); };
    for (std::size_t i = 0; i < t.size(); ++i) {
        const double u = t[i] * invTa;
        y[i] = 2.0 * sc(u) + sc(u - 1.0) + sc(u + 1.0);
    }
    return y;
}

std::vector<double> genPulse(const std::vector<double>& t, double freqHz, double duty) {
    std::vector<double> y(t.size(), 0.0);
    const double d = std::clamp(duty, 0.0, 1.0);
    for (std::size_t i = 0; i < t.size(); ++i) {
        double phase = std::fmod(t[i] * freqHz, 1.0);
        if (phase < 0.0) phase += 1.0;
        y[i] = (phase < d) ? 1.0 : 0.0;
    }
    return y;
}

std::vector<double> genChirp(const std::vector<double>& t, double f0Hz, double f1Hz) {
    std::vector<double> y(t.size(), 0.0);
    if (t.size() < 2) return y;
    const double t0 = t.front();
    const double dur = std::max(1e-12, t.back() - t0);
    const double k = (f1Hz - f0Hz) / dur;
    for (std::size_t i = 0; i < t.size(); ++i) {
        const double dt = t[i] - t0;
        y[i] = std::cos(2.0 * kPi * (f0Hz * dt + 0.5 * k * dt * dt));
    }
    return y;
}

std::vector<double> genMultitone(const std::vector<double>& t,
                                 const std::vector<double>& freqsHz,
                                 const std::vector<double>& amps) {
    std::vector<double> y(t.size(), 0.0);
    const std::size_t m = std::min(freqsHz.size(), amps.size());
    for (std::size_t i = 0; i < t.size(); ++i) {
        double acc = 0.0;
        for (std::size_t k = 0; k < m; ++k) acc += amps[k] * std::cos(2.0 * kPi * freqsHz[k] * t[i]);
        y[i] = acc;
    }
    return y;
}

std::vector<double> convolve(const std::vector<double>& x, const std::vector<double>& h) {
    if (x.empty() || h.empty()) return {};
    std::vector<double> y(x.size() + h.size() - 1, 0.0);
    for (std::size_t i = 0; i < x.size(); ++i) {
        for (std::size_t j = 0; j < h.size(); ++j) y[i + j] += x[i] * h[j];
    }
    return y;
}

std::vector<double> correlate(const std::vector<double>& x, const std::vector<double>& y) {
    if (x.empty() || y.empty()) return {};
    std::vector<double> yRev(y.rbegin(), y.rend());
    return convolve(x, yRev);
}

std::vector<Cpx> fft(const std::vector<Cpx>& x) { return fftCore(x, false); }
std::vector<Cpx> ifft(const std::vector<Cpx>& X) { return fftCore(X, true); }

std::vector<double> windowWeights(WindowKind kind, std::size_t n) {
    if (n == 0) return {};
    if (n == 1) return {1.0};
    std::vector<double> w(n, 1.0);
    const double den = static_cast<double>(n - 1);
    for (std::size_t i = 0; i < n; ++i) {
        const double x = static_cast<double>(i) / den;
        switch (kind) {
            case WindowKind::Rectangular: w[i] = 1.0; break;
            case WindowKind::Hann: w[i] = 0.5 * (1.0 - std::cos(2.0 * kPi * x)); break;
            case WindowKind::Hamming: w[i] = 0.54 - 0.46 * std::cos(2.0 * kPi * x); break;
            case WindowKind::Blackman:
                w[i] = 0.42 - 0.5 * std::cos(2.0 * kPi * x) + 0.08 * std::cos(4.0 * kPi * x);
                break;
        }
    }
    return w;
}

SpectrumResult computeSpectrum(const std::vector<double>& x,
                               double fs,
                               WindowKind win,
                               bool zeroPadPow2) {
    SpectrumResult res;
    if (x.size() < 4 || fs <= 0.0 || !std::isfinite(fs) ||
        !std::all_of(x.begin(), x.end(), [](double v) { return std::isfinite(v); })) {
        res.error = "Entrada invalida para espectro FFT";
        return res;
    }

    const std::size_t n = x.size();
    const auto w = windowWeights(win, n);
    double sumW = 0.0, sumW2 = 0.0;
    for (double wi : w) { sumW += wi; sumW2 += wi * wi; }
    if (sumW <= 1e-12) sumW = static_cast<double>(n);
    if (sumW2 <= 1e-12) sumW2 = static_cast<double>(n);

    std::size_t nfft = n;
    if (zeroPadPow2) {
        nfft = 1;
        while (nfft < n) nfft <<= 1;
    }

    std::vector<Cpx> buf(nfft, {0.0, 0.0});
    for (std::size_t i = 0; i < n; ++i) buf[i] = {x[i] * w[i], 0.0};
    const auto X = fft(buf);

    const std::size_t half = nfft / 2 + 1;
    res.fs = fs;
    res.fftSize = nfft;
    res.freqHz.reserve(half);
    res.magLinear.reserve(half);
    res.magDb.reserve(half);
    res.psdLinearHz.reserve(half);
    res.psdDbHz.reserve(half);

    double bestMag = -1.0;
    for (std::size_t k = 0; k < half; ++k) {
        const double f = static_cast<double>(k) * fs / static_cast<double>(nfft);
        const double rawMag = std::abs(X[k]);
        const double onesidedScale = (k == 0 || (nfft % 2 == 0 && k == half - 1)) ? 1.0 : 2.0;
        const double amp = rawMag * onesidedScale / sumW;
        const double psdLin = (rawMag * rawMag * onesidedScale) / (fs * sumW2);
        if (!std::isfinite(f) || !std::isfinite(amp) || !std::isfinite(psdLin)) {
            SpectrumResult bad;
            bad.error = "Espectro fuera de rango numerico";
            return bad;
        }
        const double db = 20.0 * std::log10(std::max(1e-15, amp));
        const double psdDb = 10.0 * std::log10(std::max(1e-18, psdLin));

        res.freqHz.push_back(f);
        res.magLinear.push_back(amp);
        res.magDb.push_back(db);
        res.psdLinearHz.push_back(psdLin);
        res.psdDbHz.push_back(psdDb);

        if (k > 0 && amp > bestMag) {
            bestMag = amp;
            res.peakFreqHz = f;
            res.peakMagLinear = amp;
            res.peakDb = db;
        }
    }
    res.ok = true;
    return res;
}

// ============================================================================
// Diseño de filtros analógicos y digitales
// ============================================================================

DigitalFilter designButterworthLowpass(int order, double cutoffHz, double fs) {
    DigitalFilter f;
    if (order < 1 || order > 10 || !std::isfinite(fs) || !std::isfinite(cutoffHz) ||
        fs <= 0.0 || cutoffHz <= 0.0 || cutoffHz >= 0.499 * fs) {
        f.error = "Parametros invalidos para filtro Butterworth";
        return f;
    }
    const double wc = 2.0 * fs * std::tan(kPi * cutoffHz / fs);
    return bilinearFromAnalogPoles(lowpassPoles(order, wc, 0.0), 1.0, fs, "butterworth_lp");
}

DigitalFilter designChebyshev1Lowpass(int order, double rippleDb, double cutoffHz, double fs) {
    DigitalFilter f;
    if (order < 1 || order > 10 || !std::isfinite(fs) || !std::isfinite(cutoffHz) ||
        !std::isfinite(rippleDb) || rippleDb <= 0.0 || rippleDb > 20.0 ||
        fs <= 0.0 || cutoffHz <= 0.0 || cutoffHz >= 0.499 * fs) {
        f.error = "Parametros invalidos para filtro Chebyshev Tipo I";
        return f;
    }
    const double wc = 2.0 * fs * std::tan(kPi * cutoffHz / fs);
    return bilinearFromAnalogPoles(lowpassPoles(order, wc, rippleDb),
                                   lowpassGain(order, rippleDb), fs, "chebyshev1_lp");
}

DigitalFilter designNotchFilter(double notchHz, double qFactor, double fs) {
    DigitalFilter f;
    if (!std::isfinite(fs) || !std::isfinite(notchHz) || !std::isfinite(qFactor) ||
        fs <= 0.0 || notchHz <= 0.0 || notchHz >= 0.499 * fs || qFactor <= 0.1) {
        f.error = "Parametros invalidos para filtro Notch";
        return f;
    }
    const double w0 = 2.0 * kPi * notchHz / fs;
    const double alpha = std::sin(w0) / (2.0 * qFactor);
    const double cw0 = std::cos(w0);
    const double a0 = 1.0 + alpha;
    f.kind = "notch";
    f.fs = fs;
    f.b = {1.0 / a0, -2.0 * cw0 / a0, 1.0 / a0};
    f.a = {1.0, -2.0 * cw0 / a0, (1.0 - alpha) / a0};
    f.ok = true;
    return f;
}

DigitalFilter designFirLowpass(int order, double cutoffHz, double fs) {
    DigitalFilter f;
    if (order < 2 || order > 512 || !std::isfinite(fs) || !std::isfinite(cutoffHz) ||
        fs <= 0.0 || cutoffHz <= 0.0 || cutoffHz >= 0.499 * fs) {
        f.error = "Parametros invalidos para filtro FIR";
        return f;
    }
    const double wn = 2.0 * cutoffHz / fs; // frecuencia normalizada Nyquist [0..1]
    const int len = order + 1;
    const double mid = 0.5 * static_cast<double>(order);
    f.b.assign(static_cast<std::size_t>(len), 0.0);
    double sum = 0.0;
    for (int n = 0; n < len; ++n) {
        const double m = static_cast<double>(n) - mid;
        const double ideal = (std::abs(m) < 1e-12) ? wn : (std::sin(kPi * wn * m) / (kPi * m));
        const double win = 0.54 - 0.46 * std::cos(2.0 * kPi * static_cast<double>(n) / static_cast<double>(order));
        f.b[static_cast<std::size_t>(n)] = ideal * win;
        sum += f.b[static_cast<std::size_t>(n)];
    }
    if (std::abs(sum) > 1e-15) {
        for (double& c : f.b) c /= sum;
    }
    f.a = {1.0};
    f.fs = fs;
    f.kind = "fir_lp";
    f.ok = true;
    return f;
}

std::vector<double> applyFilter(const DigitalFilter& filt, const std::vector<double>& x) {
    if (!filt.ok || filt.b.empty() || filt.a.empty() || std::abs(filt.a[0]) < 1e-15) return x;
    const double a0 = filt.a[0];
    std::vector<double> b = filt.b;
    std::vector<double> a = filt.a;
    for (double& v : b) v /= a0;
    for (double& v : a) v /= a0;

    const std::size_t ord = std::max(b.size(), a.size());
    b.resize(ord, 0.0);
    a.resize(ord, 0.0);
    std::vector<double> z(ord, 0.0);
    std::vector<double> y(x.size(), 0.0);

    for (std::size_t n = 0; n < x.size(); ++n) {
        const double xn = x[n];
        const double yn = b[0] * xn + z[0];
        y[n] = yn;
        for (std::size_t k = 1; k < ord; ++k) {
            z[k - 1] = b[k] * xn - a[k] * yn + (k < ord - 1 ? z[k] : 0.0);
        }
    }
    return y;
}

FilterResponseResult computeFilterResponse(const DigitalFilter& filt, int points) {
    FilterResponseResult r;
    if (!filt.ok || filt.fs <= 0.0 || points < 4) {
        r.error = "Filtro invalido";
        return r;
    }
    const int pts = std::clamp(points, 8, 2048);
    r.freqHz.reserve(static_cast<std::size_t>(pts));
    r.magDb.reserve(static_cast<std::size_t>(pts));
    r.phaseDeg.reserve(static_cast<std::size_t>(pts));

    for (int i = 0; i < pts; ++i) {
        const double f = (0.5 * filt.fs) * static_cast<double>(i) / static_cast<double>(pts - 1);
        const double w = 2.0 * kPi * f / filt.fs;
        const Cpx zInv(std::cos(w), -std::sin(w));
        Cpx num{0.0, 0.0}, den{0.0, 0.0}, powZ{1.0, 0.0};
        for (double bk : filt.b) { num += bk * powZ; powZ *= zInv; }
        powZ = {1.0, 0.0};
        for (double ak : filt.a) { den += ak * powZ; powZ *= zInv; }
        const Cpx H = num / den;
        if (!std::isfinite(std::abs(H))) {
            r.error = "Respuesta digital no finita";
            return r;
        }
        r.freqHz.push_back(f);
        r.magDb.push_back(20.0 * std::log10(std::max(1e-15, std::abs(H))));
        r.phaseDeg.push_back(std::arg(H) * 180.0 / kPi);
    }
    r.ok = true;
    return r;
}

FilterPair designFilterPair(const std::string& mode, double p1, double p2, double p3) {
    FilterPair pair;
    pair.mode = mode;
    if (!std::isfinite(p1) || !std::isfinite(p2) || !std::isfinite(p3) || p1 < 0 || p2 < 0 || p3 < 0) {
        pair.error = "Parametros de filtro invalidos";
        return pair;
    }
    if (mode == "notch") {
        pair.order = 2;
        pair.cutoffHz = p1 > 0 ? p1 : 60.0;
        pair.qFactor = p2 > 0 ? p2 : 20.0;
        pair.digital = designNotchFilter(pair.cutoffHz, pair.qFactor, p3 > 0 ? p3 : 1000.0);
        const double w0 = 2.0 * kPi * pair.cutoffHz;
        pair.analogB = {1.0, 0.0, w0 * w0};
        pair.analogA = {1.0, w0 / pair.qFactor, w0 * w0};
    } else if (mode == "butterworth" || mode == "chebyshev1" || mode == "chebyshev") {
        if (p1 > 10 || std::floor(p1) != p1) {
            pair.error = "El orden debe ser un entero entre 1 y 10";
            return pair;
        }
        pair.order = p1 > 0 ? static_cast<int>(p1) : 4;
        pair.cutoffHz = p3 > 0 ? p3 : 1000.0;
        const double fs = std::max(pair.cutoffHz * 4.0, 10000.0);
        if (mode == "butterworth") {
            pair.digital = designButterworthLowpass(pair.order, pair.cutoffHz, fs);
        } else {
            pair.rippleDb = p2 > 0 ? p2 : 1.0;
            pair.digital = designChebyshev1Lowpass(pair.order, pair.rippleDb, pair.cutoffHz, fs);
        }
        if (pair.digital.ok) {
            pair.analogA = polynomialFromRoots(lowpassPoles(pair.order, 2.0 * kPi * pair.cutoffHz, pair.rippleDb));
            pair.analogB = {pair.analogA.back() * lowpassGain(pair.order, pair.rippleDb)};
        }
    } else {
        pair.error = "Familia de filtro desconocida";
        return pair;
    }
    if (!pair.digital.ok) {
        pair.error = pair.digital.error;
        return pair;
    }
    pair.digitalResponse = computeFilterResponse(pair.digital, 501);
    if (!pair.digitalResponse.ok) {
        pair.error = pair.digitalResponse.error;
        return pair;
    }
    auto& analog = pair.analogResponse;
    analog.freqHz = pair.digitalResponse.freqHz;
    for (const double hz : analog.freqHz) {
        const Cpx s(0.0, 2 * kPi * hz);
        Cpx num{}, den{};
        for (double b : pair.analogB) num = num * s + b;
        for (double a : pair.analogA) den = den * s + a;
        const Cpx h = num / den;
        if (!std::isfinite(std::abs(h))) {
            pair.error = "Respuesta analogica no finita";
            return pair;
        }
        analog.magDb.push_back(20.0 * std::log10(std::max(1e-15, std::abs(h))));
        analog.phaseDeg.push_back(std::arg(h) * 180.0 / kPi);
    }
    analog.ok = pair.ok = true;
    return pair;
}

std::string filterPairToJson(const FilterPair& p) {
    std::ostringstream out;
    out << "{\"mode\":\"" << jsonEscape(p.mode) << "\",\"ok\":" << (p.ok ? "true" : "false")
        << ",\"error\":\"" << jsonEscape(p.error) << "\"";
    if (p.ok) {
        out << ",\"kind\":\"" << jsonEscape(p.digital.kind) << "\",\"order\":" << p.order
            << ",\"rippleDb\":" << fmtNum(p.rippleDb) << ",\"qFactor\":" << fmtNum(p.qFactor)
            << ",\"cutoffHz\":" << fmtNum(p.cutoffHz) << ",\"fs\":" << fmtNum(p.digital.fs)
            << ",\"bCount\":" << p.digital.b.size() << ",\"aCount\":" << p.digital.a.size()
            << ",\"responsePoints\":" << p.digitalResponse.freqHz.size()
            << ",\"freqHz\":" << vecToJson(p.digitalResponse.freqHz);
        auto branch = [&](const char* name, const char* domain, const auto& b, const auto& a,
                          const FilterResponseResult& r) {
            out << ",\"" << name << "\":{\"domain\":\"" << domain << "\",\"b\":" << vecToJson(b)
                << ",\"a\":" << vecToJson(a) << ",\"magDb\":" << vecToJson(r.magDb)
                << ",\"phaseDeg\":" << vecToJson(r.phaseDeg) << '}';
        };
        branch("analog", "s", p.analogB, p.analogA, p.analogResponse);
        branch("digital", "z^-1", p.digital.b, p.digital.a, p.digitalResponse);
    }
    out << '}';
    return out.str();
}

// ============================================================================
// Comunicaciones I y II: AM-DSB-LC, AM-DSB-SC, FM/PM, ASK/FSK/BPSK/QPSK
// ============================================================================

AmSimResult simulateAmDsbLc(double fs, double durationS, double fmHz, double fcHz, double modIndex) {
    AmSimResult res;
    res.mode = "DSB-LC";
    res.fs = fs;
    res.fcHz = fcHz;
    if (fs <= 2.5 * fcHz || durationS <= 0.0 || fmHz <= 0.0 || fcHz <= fmHz) {
        res.error = "Parametros invalidos para AM-DSB-LC (verifique fs > 2.5*fc > fm)";
        return res;
    }
    const int n = std::clamp(static_cast<int>(std::llround(fs * durationS)), 64, 50000);
    res.t = timeAxis(fs, n, false);
    res.message.resize(static_cast<std::size_t>(n));
    res.modulated.resize(static_cast<std::size_t>(n));
    std::vector<double> rectEnv(static_cast<std::size_t>(n));

    for (int i = 0; i < n; ++i) {
        const double m = std::cos(2.0 * kPi * fmHz * res.t[static_cast<std::size_t>(i)]);
        const double c = std::cos(2.0 * kPi * fcHz * res.t[static_cast<std::size_t>(i)]);
        const double s = (1.0 + modIndex * m) * c;
        res.message[static_cast<std::size_t>(i)] = m;
        res.modulated[static_cast<std::size_t>(i)] = s;
        rectEnv[static_cast<std::size_t>(i)] = std::abs(s) * (kPi * 0.5);
    }

    res.lpfCutoffHz = std::min(0.45 * fcHz, 3.0 * fmHz);
    const auto lpf = designButterworthLowpass(4, res.lpfCutoffHz, fs);
    auto env = applyFilter(lpf, rectEnv);
    // Quitar componente DC y escalar por modIndex
    double dc = 0.0;
    const std::size_t skip = static_cast<std::size_t>(n / 5);
    for (std::size_t i = skip; i < env.size(); ++i) dc += env[i];
    dc /= static_cast<double>(env.size() - skip);
    res.demodulated.resize(env.size());
    const double invMu = (std::abs(modIndex) > 1e-6) ? (1.0 / modIndex) : 1.0;
    for (std::size_t i = 0; i < env.size(); ++i) res.demodulated[i] = (env[i] - dc) * invMu;

    res.specMessage = computeSpectrum(res.message, fs, WindowKind::Hann);
    res.specModulated = computeSpectrum(res.modulated, fs, WindowKind::Hann);
    res.specDemodulated = computeSpectrum(res.demodulated, fs, WindowKind::Hann);

    // Buscar mejor retardo de grupo del filtro IIR para correlación real
    double bestCorr = -1.0;
    for (int lag = 0; lag <= std::min(n / 10, 80); ++lag) {
        bestCorr = std::max(bestCorr, normalizedCorrelation(res.message, res.demodulated, skip, env.size() - skip, lag));
    }
    res.recoveryCorrelation = bestCorr;
    res.ok = true;
    return res;
}

AmSimResult simulateAmDsbSc(double fs, int nSamples, double fcHz, double lpfCutoffHz, double phaseErrorRad) {
    AmSimResult res;
    res.mode = "DSB-SC";
    res.fs = fs;
    res.fcHz = fcHz;
    res.lpfCutoffHz = lpfCutoffHz;
    if (!std::isfinite(fs) || !std::isfinite(fcHz) || !std::isfinite(phaseErrorRad) ||
        !std::isfinite(lpfCutoffHz) || fs <= 2.5 * fcHz || nSamples < 64 ||
        lpfCutoffHz <= 0.0 || lpfCutoffHz >= fcHz) {
        res.error = "Parametros invalidos para AM-DSB-SC";
        return res;
    }

    res.t = timeAxis(fs, nSamples, true);
    res.message.resize(static_cast<std::size_t>(nSamples));
    res.modulated.resize(static_cast<std::size_t>(nSamples));
    std::vector<double> mixed(static_cast<std::size_t>(nSamples));

    // Mensaje bipolar triangular igual a demodulacion_dsb_sc.m:
    // m(t) = tri((t + 0.01)/0.01) - tri((t - 0.01)/0.01)
    auto triFn = [](double u) { return (u > -1.0 && u < 1.0) ? (1.0 - std::abs(u)) : 0.0; };
    for (int i = 0; i < nSamples; ++i) {
        const double ti = res.t[static_cast<std::size_t>(i)];
        const double m = triFn((ti + 0.01) / 0.01) - triFn((ti - 0.01) / 0.01);
        const double c = std::cos(2.0 * kPi * fcHz * ti);
        const double lo = 2.0 * std::cos(2.0 * kPi * fcHz * ti + phaseErrorRad);
        res.message[static_cast<std::size_t>(i)] = m;
        res.modulated[static_cast<std::size_t>(i)] = m * c;
        mixed[static_cast<std::size_t>(i)] = (m * c) * lo;
    }

    constexpr int firOrder = 40;
    const auto lpf = designFirLowpass(firOrder, lpfCutoffHz, fs);
    res.demodulated = applyFilter(lpf, mixed);

    res.specMessage = computeSpectrum(res.message, fs, WindowKind::Rectangular);
    res.specModulated = computeSpectrum(res.modulated, fs, WindowKind::Rectangular);
    res.specDemodulated = computeSpectrum(res.demodulated, fs, WindowKind::Rectangular);

    // El filtro FIR lineal tiene retardo de grupo exacto = firOrder / 2 muestras
    res.recoveryCorrelation = normalizedCorrelation(
        res.message, res.demodulated, 0, static_cast<std::size_t>(nSamples), firOrder / 2);
    res.ok = true;
    return res;
}

AmSimResult simulateAmDsbScTec() {
    // demodulacion_dsb_sc.m, líneas 14–54: W=150; h=fir1(40,W*Ts).
    // Wn=0.015 × Nyquist = 75 Hz; el modo genérico conserva el corte de 150 Hz.
    constexpr double fs = 10000.0;
    constexpr double wn = 150.0 / fs;
    return simulateAmDsbSc(fs, 5000, 300.0, wn * (fs / 2.0), 0.0);
}

FmPmSimResult simulateFmPm(double fs, double durationS, double fmHz, double fcHz, double beta, bool isPm) {
    FmPmSimResult res;
    res.isPm = isPm;
    res.fs = fs;
    res.fcHz = fcHz;
    res.beta = beta;
    if (fs <= 4.0 * fcHz || durationS <= 0.0 || fmHz <= 0.0 || beta <= 0.0) {
        res.error = "Parametros invalidos para FM/PM";
        return res;
    }
    const int n = std::clamp(static_cast<int>(std::llround(fs * durationS)), 128, 50000);
    res.t = timeAxis(fs, n, false);
    res.message.resize(static_cast<std::size_t>(n));
    res.modulated.resize(static_cast<std::size_t>(n));

    for (int i = 0; i < n; ++i) {
        const double ti = res.t[static_cast<std::size_t>(i)];
        const double m = std::cos(2.0 * kPi * fmHz * ti);
        res.message[static_cast<std::size_t>(i)] = m;
        const double phaseDev = isPm ? (beta * m) : (beta * std::sin(2.0 * kPi * fmHz * ti));
        res.modulated[static_cast<std::size_t>(i)] = std::cos(2.0 * kPi * fcHz * ti + phaseDev);
    }

    // Demodulación analítica vía transformada de Hilbert por FFT
    std::vector<Cpx> specIn(static_cast<std::size_t>(n));
    for (int i = 0; i < n; ++i) specIn[static_cast<std::size_t>(i)] = {res.modulated[static_cast<std::size_t>(i)], 0.0};
    auto S = fft(specIn);
    for (int k = 1; k < (n + 1) / 2; ++k) S[static_cast<std::size_t>(k)] *= 2.0;
    for (int k = n / 2 + 1; k < n; ++k) S[static_cast<std::size_t>(k)] = {0.0, 0.0};
    const auto analytic = ifft(S);

    std::vector<double> phaseDev(static_cast<std::size_t>(n), 0.0);
    double prevPh = std::arg(analytic[0]);
    double unwrap = prevPh;
    for (int i = 0; i < n; ++i) {
        const double ph = std::arg(analytic[static_cast<std::size_t>(i)]);
        if (i > 0) {
            double dp = ph - prevPh;
            while (dp > kPi) dp -= 2.0 * kPi;
            while (dp < -kPi) dp += 2.0 * kPi;
            unwrap += dp;
            prevPh = ph;
        }
        phaseDev[static_cast<std::size_t>(i)] = unwrap - 2.0 * kPi * fcHz * res.t[static_cast<std::size_t>(i)];
    }

    res.demodulated.resize(static_cast<std::size_t>(n), 0.0);
    if (isPm) {
        for (int i = 0; i < n; ++i) res.demodulated[static_cast<std::size_t>(i)] = phaseDev[static_cast<std::size_t>(i)] / beta;
    } else {
        const double deltaF = beta * fmHz;
        const double scale = fs / (2.0 * kPi * std::max(1e-9, deltaF));
        for (int i = 1; i < n; ++i) {
            res.demodulated[static_cast<std::size_t>(i)] =
                (phaseDev[static_cast<std::size_t>(i)] - phaseDev[static_cast<std::size_t>(i - 1)]) * scale;
        }
        if (n > 1) res.demodulated[0] = res.demodulated[1];
    }

    res.specModulated = computeSpectrum(res.modulated, fs, WindowKind::Hann);
    const std::size_t margin = static_cast<std::size_t>(n / 10);
    res.recoveryCorrelation = normalizedCorrelation(res.message, res.demodulated, margin, static_cast<std::size_t>(n) - margin, 0);
    res.ok = true;
    return res;
}

DigitalModResult simulateDigitalMod(DigitalModScheme scheme,
                                    double ebN0Db,
                                    int numBits,
                                    std::uint32_t seed) {
    DigitalModResult res;
    switch (scheme) {
        case DigitalModScheme::ASK: res.schemeName = "ASK"; break;
        case DigitalModScheme::FSK: res.schemeName = "FSK"; break;
        case DigitalModScheme::BPSK: res.schemeName = "BPSK"; break;
        case DigitalModScheme::QPSK: res.schemeName = "QPSK"; break;
    }
    if (res.schemeName.empty() || !std::isfinite(ebN0Db) ||
        !std::isfinite(2.0 * std::pow(10.0, ebN0Db / 10.0)) || std::pow(10.0, ebN0Db / 10.0) <= 0.0) {
        res.error = "Esquema o Eb/N0 invalido";
        return res;
    }
    res.ebN0Db = ebN0Db;
    res.numBits = std::clamp(numBits, 200, 100000);
    if (scheme == DigitalModScheme::QPSK && (res.numBits % 2 != 0)) ++res.numBits;

    auto runOnce = [&](double snrDb, int bitsCount, std::uint32_t s,
                       std::vector<double>* outI, std::vector<double>* outQ,
                       int* outErrs) -> double {
        std::mt19937 rng(s);
        std::uniform_int_distribution<int> bitDist(0, 1);
        std::normal_distribution<double> normDist(0.0, 1.0);
        const double ebN0 = std::pow(10.0, snrDb / 10.0);
        int errs = 0;

        if (scheme == DigitalModScheme::BPSK) {
            const double sigma = 1.0 / std::sqrt(2.0 * ebN0);
            for (int i = 0; i < bitsCount; ++i) {
                const int b = bitDist(rng);
                const double sym = b ? 1.0 : -1.0;
                const double rxI = sym + sigma * normDist(rng);
                const double rxQ = sigma * normDist(rng);
                if (outI && outI->size() < 400) { outI->push_back(rxI); outQ->push_back(rxQ); }
                if ((rxI >= 0.0 ? 1 : 0) != b) ++errs;
            }
        } else if (scheme == DigitalModScheme::QPSK) {
            // Gray QPSK: E_b = 1/2 por rama I/Q => sigma = 1 / sqrt(2 * Eb/N0) con s_I, s_Q in {-1/sqrt(2), +1/sqrt(2)} -> espera:
            // Con s_I = +-1, s_Q = +-1, E_s = 2, E_b = E_s/2 = 1 => N0 = 1/EbN0 => sigma = sqrt(N0/2) = 1/sqrt(2*EbN0).
            const double sigma = 1.0 / std::sqrt(2.0 * ebN0);
            for (int i = 0; i < bitsCount; i += 2) {
                const int b0 = bitDist(rng);
                const int b1 = bitDist(rng);
                const double sI = b0 ? 1.0 : -1.0;
                const double sQ = b1 ? 1.0 : -1.0;
                const double rxI = sI + sigma * normDist(rng);
                const double rxQ = sQ + sigma * normDist(rng);
                if (outI && outI->size() < 400) { outI->push_back(rxI); outQ->push_back(rxQ); }
                if ((rxI >= 0.0 ? 1 : 0) != b0) ++errs;
                if ((rxQ >= 0.0 ? 1 : 0) != b1) ++errs;
            }
        } else if (scheme == DigitalModScheme::FSK) {
            // BFSK coherente ortogonal en espacio 2D: s0=(1,0), s1=(0,1), E_b = 1 => sigma = 1/sqrt(2*EbN0)
            const double sigma = 1.0 / std::sqrt(2.0 * ebN0);
            for (int i = 0; i < bitsCount; ++i) {
                const int b = bitDist(rng);
                const double rx0 = (b == 0 ? 1.0 : 0.0) + sigma * normDist(rng);
                const double rx1 = (b == 1 ? 1.0 : 0.0) + sigma * normDist(rng);
                if (outI && outI->size() < 400) { outI->push_back(rx0); outQ->push_back(rx1); }
                if ((rx1 > rx0 ? 1 : 0) != b) ++errs;
            }
        } else {
            // ASK/OOK coherente: s0 = 0, s1 = sqrt(2), E_b = (0 + 2)/2 = 1 => sigma = 1/sqrt(2*EbN0), umbral = sqrt(2)/2
            const double A = std::numbers::sqrt2;
            const double sigma = 1.0 / std::sqrt(2.0 * ebN0);
            for (int i = 0; i < bitsCount; ++i) {
                const int b = bitDist(rng);
                const double rxI = (b ? A : 0.0) + sigma * normDist(rng);
                const double rxQ = sigma * normDist(rng);
                if (outI && outI->size() < 400) { outI->push_back(rxI); outQ->push_back(rxQ); }
                if ((rxI >= 0.5 * A ? 1 : 0) != b) ++errs;
            }
        }
        if (outErrs) *outErrs = errs;
        return static_cast<double>(errs) / static_cast<double>(bitsCount);
    };

    res.berSimulated = runOnce(ebN0Db, res.numBits, seed, &res.constellationI, &res.constellationQ, &res.bitErrors);
    res.berTheoretical = theoreticalBer(scheme, std::pow(10.0, ebN0Db / 10.0));

    // Curva BER vs Eb/N0 (0..12 dB)
    for (double snr = 0.0; snr <= 12.01; snr += 1.5) {
        res.ebN0CurveDb.push_back(snr);
        res.berCurveSim.push_back(runOnce(snr, 6000, seed + static_cast<std::uint32_t>(snr * 10), nullptr, nullptr, nullptr));
        res.berCurveTheory.push_back(theoreticalBer(scheme, std::pow(10.0, snr / 10.0)));
    }

    buildDecisionEye(res, scheme);

    res.ok = true;
    return res;
}

// ============================================================================
// Serialización JSON
// ============================================================================

std::string spectrumToJson(const SpectrumResult& s) {
    std::ostringstream oss;
    oss << "{\"ok\":" << (s.ok ? "true" : "false")
        << ",\"error\":\"" << jsonEscape(s.error) << "\""
        << ",\"fs\":" << fmtNum(s.fs)
        << ",\"fftSize\":" << s.fftSize
        << ",\"peakFreqHz\":" << fmtNum(s.peakFreqHz)
        << ",\"peakMagLinear\":" << fmtNum(s.peakMagLinear)
        << ",\"peakDb\":" << fmtNum(s.peakDb)
        << ",\"freqHz\":" << vecToJson(s.freqHz, 320)
        << ",\"magLinear\":" << vecToJson(s.magLinear, 320)
        << ",\"magDb\":" << vecToJson(s.magDb, 320)
        << ",\"psdLinearHz\":" << vecToJson(s.psdLinearHz, 320)
        << ",\"psdDbHz\":" << vecToJson(s.psdDbHz, 320) << '}';
    return oss.str();
}

std::string amSimToJson(const AmSimResult& s) {
    std::ostringstream oss;
    oss << "{\"ok\":" << (s.ok ? "true" : "false")
        << ",\"error\":\"" << jsonEscape(s.error) << "\""
        << ",\"mode\":\"" << jsonEscape(s.mode) << "\""
        << ",\"fs\":" << fmtNum(s.fs)
        << ",\"fcHz\":" << fmtNum(s.fcHz)
        << ",\"lpfCutoffHz\":" << fmtNum(s.lpfCutoffHz)
        << ",\"recoveryCorrelation\":" << fmtNum(s.recoveryCorrelation)
        << ",\"t\":" << vecToJson(s.t, 300)
        << ",\"message\":" << vecToJson(s.message, 300)
        << ",\"modulated\":" << vecToJson(s.modulated, 300)
        << ",\"demodulated\":" << vecToJson(s.demodulated, 300)
        << ",\"specModulated\":" << spectrumToJson(s.specModulated) << '}';
    return oss.str();
}

std::string fmPmSimToJson(const FmPmSimResult& s) {
    std::ostringstream oss;
    oss << "{\"ok\":" << (s.ok ? "true" : "false")
        << ",\"error\":\"" << jsonEscape(s.error) << "\""
        << ",\"mode\":\"" << (s.isPm ? "PM" : "FM") << "\""
        << ",\"fs\":" << fmtNum(s.fs)
        << ",\"fcHz\":" << fmtNum(s.fcHz)
        << ",\"beta\":" << fmtNum(s.beta)
        << ",\"recoveryCorrelation\":" << fmtNum(s.recoveryCorrelation)
        << ",\"t\":" << vecToJson(s.t, 300)
        << ",\"message\":" << vecToJson(s.message, 300)
        << ",\"modulated\":" << vecToJson(s.modulated, 300)
        << ",\"demodulated\":" << vecToJson(s.demodulated, 300)
        << ",\"specModulated\":" << spectrumToJson(s.specModulated) << '}';
    return oss.str();
}

std::string digitalModToJson(const DigitalModResult& d) {
    std::ostringstream oss;
    oss << "{\"ok\":" << (d.ok ? "true" : "false")
        << ",\"error\":\"" << jsonEscape(d.error) << "\""
        << ",\"scheme\":\"" << jsonEscape(d.schemeName) << "\""
        << ",\"ebN0Db\":" << fmtNum(d.ebN0Db)
        << ",\"numBits\":" << d.numBits
        << ",\"bitErrors\":" << d.bitErrors
        << ",\"berSimulated\":" << fmtNum(d.berSimulated)
        << ",\"berTheoretical\":" << fmtNum(d.berTheoretical)
        << ",\"constellationI\":" << vecToJson(d.constellationI)
        << ",\"constellationQ\":" << vecToJson(d.constellationQ)
        << ",\"eyeQuantity\":\"" << jsonEscape(d.eyeQuantity) << "\""
        << ",\"eyeThreshold\":" << fmtNum(d.eyeThreshold)
        << ",\"eyeStartSymbol\":" << d.eyeStartSymbol
        << ",\"eyeRolloff\":" << fmtNum(d.eyeRolloff)
        << ",\"eyeTime\":" << vecToJson(d.eyeTime)
        << ",\"eyeTraces\":[";
    for (std::size_t i = 0; i < d.eyeTraces.size(); ++i) {
        if (i) oss << ',';
        oss << vecToJson(d.eyeTraces[i]);
    }
    oss << "],\"ebN0CurveDb\":" << vecToJson(d.ebN0CurveDb)
        << ",\"berCurveSim\":" << vecToJson(d.berCurveSim)
        << ",\"berCurveTheory\":" << vecToJson(d.berCurveTheory) << '}';
    return oss.str();
}

InfoTheoryResult analyzeInformationTheory(const std::vector<double>& probs,
                                          const std::vector<std::vector<double>>& jointProbs,
                                          double bandwidthHz,
                                          double snrLinear) {
    InfoTheoryResult r;
    const auto entropyOf = [](const std::vector<double>& ps) {
        double h = 0.0;
        for (double p : ps) {
            if (p > 0.0) h -= p * std::log2(p);
        }
        return h;
    };

    if (!jointProbs.empty()) {
        std::size_t rows = jointProbs.size();
        std::size_t cols = 0;
        for (const auto& row : jointProbs) cols = std::max(cols, row.size());
        if (cols == 0) { r.error = "Matriz conjunta vacia"; return r; }
        std::vector<double> px(rows, 0.0), py(cols, 0.0), flat;
        double sum = 0.0;
        for (std::size_t i = 0; i < rows; ++i) {
            if (jointProbs[i].size() != cols) { r.error = "Matriz conjunta irregular"; return r; }
            for (std::size_t j = 0; j < cols; ++j) {
                const double p = jointProbs[i][j];
                if (!std::isfinite(p) || p < -1e-12) { r.error = "Probabilidad conjunta negativa"; return r; }
                const double cp = std::max(0.0, p);
                px[i] += cp;
                py[j] += cp;
                flat.push_back(cp);
                sum += cp;
            }
        }
        if (std::fabs(sum - 1.0) > 1e-3) { r.error = "Suma de probabilidades conjuntas != 1"; return r; }
        r.entropyXBits = entropyOf(px);
        r.entropyYBits = entropyOf(py);
        r.jointEntropyBits = entropyOf(flat);
        r.conditionalYGivenXBits = std::max(0.0, r.jointEntropyBits - r.entropyXBits);
        r.conditionalXGivenYBits = std::max(0.0, r.jointEntropyBits - r.entropyYBits);
        r.mutualInfoBits = std::max(0.0, r.entropyXBits + r.entropyYBits - r.jointEntropyBits);
        r.maxEntropyBits = (rows > 1) ? std::log2(static_cast<double>(rows)) : 0.0;
        r.efficiency = (r.maxEntropyBits > 0.0) ? (r.entropyXBits / r.maxEntropyBits) : 1.0;
        r.redundancy = std::max(0.0, 1.0 - r.efficiency);
    } else {
        if (probs.empty()) { r.error = "Vector de probabilidades vacio"; return r; }
        double sum = 0.0;
        for (double p : probs) {
            if (!std::isfinite(p) || p < -1e-12) { r.error = "Probabilidad negativa"; return r; }
            sum += std::max(0.0, p);
        }
        if (std::fabs(sum - 1.0) > 1e-3) { r.error = "Suma de probabilidades != 1"; return r; }
        r.entropyXBits = entropyOf(probs);
        r.maxEntropyBits = (probs.size() > 1) ? std::log2(static_cast<double>(probs.size())) : 0.0;
        r.efficiency = (r.maxEntropyBits > 0.0) ? (r.entropyXBits / r.maxEntropyBits) : 1.0;
        r.redundancy = std::max(0.0, 1.0 - r.efficiency);
    }
    if (bandwidthHz > 0.0 && snrLinear >= 0.0) {
        r.shannonCapacityBps = bandwidthHz * std::log2(1.0 + snrLinear);
    }
    r.ok = true;
    return r;
}

Hamming74Result simulateHamming74(const std::vector<int>& dataBits4, int flipBitPos1Based) {
    Hamming74Result r;
    if (dataBits4.size() != 4) { r.error = "Hamming(7,4) requiere exactamente 4 bits"; return r; }
    for (int b : dataBits4) {
        if (b != 0 && b != 1) { r.error = "Bits deben ser 0 o 1"; return r; }
    }
    if (flipBitPos1Based < 0 || flipBitPos1Based > 7) { r.error = "Posicion de error debe estar en 0..7"; return r; }
    r.dataIn = dataBits4;
    const int d1 = dataBits4[0], d2 = dataBits4[1], d3 = dataBits4[2], d4 = dataBits4[3];
    const int p1 = d1 ^ d2 ^ d4;
    const int p2 = d1 ^ d3 ^ d4;
    const int p4 = d2 ^ d3 ^ d4;
    r.codeword = {p1, p2, d1, p4, d2, d3, d4};
    r.received = r.codeword;
    if (flipBitPos1Based >= 1 && flipBitPos1Based <= 7) {
        r.received[static_cast<std::size_t>(flipBitPos1Based - 1)] ^= 1;
    }
    const auto& rx = r.received;
    const int s1 = rx[0] ^ rx[2] ^ rx[4] ^ rx[6];
    const int s2 = rx[1] ^ rx[2] ^ rx[5] ^ rx[6];
    const int s4 = rx[3] ^ rx[4] ^ rx[5] ^ rx[6];
    r.syndrome = s1 + (s2 << 1) + (s4 << 2);
    std::vector<int> corr = rx;
    if (r.syndrome >= 1 && r.syndrome <= 7) {
        r.correctedBit1Based = r.syndrome;
        corr[static_cast<std::size_t>(r.syndrome - 1)] ^= 1;
    }
    r.decoded = {corr[2], corr[4], corr[5], corr[6]};
    r.matchInput = (r.decoded == r.dataIn);
    r.ok = true;
    return r;
}

ConvEncodeResult encodeConvolutional(const std::vector<int>& inputBits,
                                     const std::vector<int>& generatorsMask,
                                     int constraintK) {
    ConvEncodeResult r;
    if (inputBits.empty() || generatorsMask.empty() || constraintK < 2 || constraintK > 15) {
        r.error = "Parametros invalidos para codificador convolucional";
        return r;
    }
    r.constraintK = constraintK;
    r.generators = generatorsMask;
    r.inputBits = inputBits;
    int state = 0;
    const int maskK = (1 << constraintK) - 1;
    for (int bit : inputBits) {
        if (bit != 0 && bit != 1) { r.error = "Bit de entrada debe ser 0 o 1"; return r; }
        state = ((state << 1) | (bit & 1)) & maskK;
        for (int g : generatorsMask) {
            int prod = state & g;
            int parity = 0;
            while (prod) { parity ^= (prod & 1); prod >>= 1; }
            r.outputBits.push_back(parity);
        }
    }
    r.ok = true;
    return r;
}

LinkBudgetResult computeFriisLinkBudget(double txPowerDbm,
                                        double txGainDbi,
                                        double rxGainDbi,
                                        double freqHz,
                                        double distanceM,
                                        double noiseFigureDb,
                                        double bandwidthHz) {
    LinkBudgetResult r;
    if (freqHz <= 0.0 || distanceM <= 0.0 || bandwidthHz <= 0.0) {
        r.error = "Frecuencia, distancia y ancho de banda deben ser positivos";
        return r;
    }
    constexpr double kC0 = 299792458.0;
    const double lambda = kC0 / freqHz;
    const double fsplLin = std::pow(4.0 * 3.14159265358979323846 * distanceM / lambda, 2.0);
    r.fsplDb = 10.0 * std::log10(fsplLin);
    r.rxPowerDbm = txPowerDbm + txGainDbi + rxGainDbi - r.fsplDb;
    r.noiseFloorDbm = -173.977 + 10.0 * std::log10(bandwidthHz) + noiseFigureDb;
    r.snrDb = r.rxPowerDbm - r.noiseFloorDbm;
    const double snrLin = std::pow(10.0, r.snrDb / 10.0);
    r.shannonCapacityBps = bandwidthHz * std::log2(1.0 + std::max(0.0, snrLin));
    r.ok = true;
    return r;
}

std::string infoTheoryToJson(const InfoTheoryResult& r) {
    std::ostringstream oss;
    oss << "{\"ok\":" << (r.ok ? "true" : "false")
        << ",\"error\":\"" << jsonEscape(r.error) << "\""
        << ",\"entropyXBits\":" << fmtNum(r.entropyXBits)
        << ",\"maxEntropyBits\":" << fmtNum(r.maxEntropyBits)
        << ",\"efficiency\":" << fmtNum(r.efficiency)
        << ",\"redundancy\":" << fmtNum(r.redundancy)
        << ",\"entropyYBits\":" << fmtNum(r.entropyYBits)
        << ",\"jointEntropyBits\":" << fmtNum(r.jointEntropyBits)
        << ",\"conditionalYGivenXBits\":" << fmtNum(r.conditionalYGivenXBits)
        << ",\"conditionalXGivenYBits\":" << fmtNum(r.conditionalXGivenYBits)
        << ",\"mutualInfoBits\":" << fmtNum(r.mutualInfoBits)
        << ",\"shannonCapacityBps\":" << fmtNum(r.shannonCapacityBps) << '}';
    return oss.str();
}

std::string hamming74ToJson(const Hamming74Result& r) {
    const auto ivec = [](const std::vector<int>& v) {
        std::ostringstream s; s << '[';
        for (std::size_t i = 0; i < v.size(); ++i) { if (i) s << ','; s << v[i]; }
        s << ']'; return s.str();
    };
    std::ostringstream oss;
    oss << "{\"ok\":" << (r.ok ? "true" : "false")
        << ",\"error\":\"" << jsonEscape(r.error) << "\""
        << ",\"dataIn\":" << ivec(r.dataIn)
        << ",\"codeword\":" << ivec(r.codeword)
        << ",\"received\":" << ivec(r.received)
        << ",\"syndrome\":" << r.syndrome
        << ",\"correctedBit1Based\":" << r.correctedBit1Based
        << ",\"decoded\":" << ivec(r.decoded)
        << ",\"matchInput\":" << (r.matchInput ? "true" : "false") << '}';
    return oss.str();
}

std::string convEncodeToJson(const ConvEncodeResult& r) {
    const auto ivec = [](const std::vector<int>& v) {
        std::ostringstream s; s << '[';
        for (std::size_t i = 0; i < v.size(); ++i) { if (i) s << ','; s << v[i]; }
        s << ']'; return s.str();
    };
    std::ostringstream oss;
    oss << "{\"ok\":" << (r.ok ? "true" : "false")
        << ",\"error\":\"" << jsonEscape(r.error) << "\""
        << ",\"constraintK\":" << r.constraintK
        << ",\"generators\":" << ivec(r.generators)
        << ",\"inputBits\":" << ivec(r.inputBits)
        << ",\"outputBits\":" << ivec(r.outputBits) << '}';
    return oss.str();
}

std::string linkBudgetToJson(const LinkBudgetResult& r) {
    std::ostringstream oss;
    oss << "{\"ok\":" << (r.ok ? "true" : "false")
        << ",\"error\":\"" << jsonEscape(r.error) << "\""
        << ",\"fsplDb\":" << fmtNum(r.fsplDb)
        << ",\"rxPowerDbm\":" << fmtNum(r.rxPowerDbm)
        << ",\"noiseFloorDbm\":" << fmtNum(r.noiseFloorDbm)
        << ",\"snrDb\":" << fmtNum(r.snrDb)
        << ",\"shannonCapacityBps\":" << fmtNum(r.shannonCapacityBps) << '}';
    return oss.str();
}

} // namespace lab::dsp
