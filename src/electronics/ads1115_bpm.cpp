#include "electronics/ads1115_bpm.h"

#include "dsp/signals_engine.h"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <numbers>
#include <random>
#include <sstream>

namespace lab::electronics {

namespace {

constexpr double kPi = std::numbers::pi_v<double>;

std::string jsonEscape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (char c : s) {
        if (c == '"') out += "\\\"";
        else if (c == '\\') out += "\\\\";
        else out += c;
    }
    return out;
}

std::string fmtNum(double v) {
    if (!std::isfinite(v)) return "0";
    std::ostringstream oss;
    oss << std::setprecision(6) << v;
    return oss.str();
}

std::string vecToJson(const std::vector<double>& v, std::size_t maxPoints = 320) {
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

} // namespace

double ads1115FullScaleVolts(Ads1115Pga pga) {
    switch (pga) {
        case Ads1115Pga::Fs6_144V: return 6.144;
        case Ads1115Pga::Fs4_096V: return 4.096;
        case Ads1115Pga::Fs2_048V: return 2.048;
        case Ads1115Pga::Fs1_024V: return 1.024;
        case Ads1115Pga::Fs0_512V: return 0.512;
        case Ads1115Pga::Fs0_256V: return 0.256;
    }
    return 4.096;
}

double ads1115LsbVolts(Ads1115Pga pga) {
    return ads1115FullScaleVolts(pga) / 32768.0;
}

std::int16_t ads1115Quantize(double volts, Ads1115Pga pga) {
    const double lsb = ads1115LsbVolts(pga);
    const long long q = std::llround(volts / lsb);
    return static_cast<std::int16_t>(std::clamp<long long>(q, -32768, 32767));
}

double ads1115Dequantize(std::int16_t rawCount, Ads1115Pga pga) {
    return static_cast<double>(rawCount) * ads1115LsbVolts(pga);
}

PpgAnalysisResult simulateAndAnalyzePpg(const PpgSynthParams& synth, const Ads1115Config& cfg) {
    PpgAnalysisResult empty;
    if (synth.targetBpm < 30.0 || synth.targetBpm > 220.0 || synth.durationS < 2.0 || cfg.sps < 32.0) {
        empty.error = "Parametros invalidos para simulacion PPG/ADS1115";
        return empty;
    }

    const int n = std::clamp(static_cast<int>(std::llround(cfg.sps * synth.durationS)), 128, 30000);
    const double periodS = 60.0 / synth.targetBpm;

    std::mt19937 rng(synth.seed);
    std::normal_distribution<double> noise(0.0, synth.noiseStdV);

    std::vector<std::int16_t> counts(static_cast<std::size_t>(n));
    for (int i = 0; i < n; ++i) {
        const double t = static_cast<double>(i) / cfg.sps;
        const double phase = std::fmod(t, periodS) / periodS; // [0..1)
        // Onda PPG de doble lóbulo: pico sistólico en phase=0.22 + muesca/onda dicrótica en phase=0.48
        const double sys = std::exp(-0.5 * std::pow((phase - 0.22) / 0.065, 2.0));
        const double dic = 0.38 * std::exp(-0.5 * std::pow((phase - 0.48) / 0.095, 2.0));
        const double hum = synth.hum60HzAmpV * std::sin(2.0 * kPi * 60.0 * t);
        const double v = synth.dcOffsetV + synth.pulseAmpV * (sys + dic) + hum + noise(rng);
        counts[static_cast<std::size_t>(i)] = ads1115Quantize(v, cfg.pga);
    }

    return analyzePpgSamples(counts, cfg);
}

PpgAnalysisResult analyzePpgSamples(const std::vector<std::int16_t>& rawCounts, const Ads1115Config& cfg) {
    PpgAnalysisResult res;
    res.adcConfig = cfg;
    res.educationalSynthetic = true;
    res.notice = "Modelo educativo de adquisicion ADS1115/PPG; la estimacion de presion es puramente demostrativa.";

    if (rawCounts.size() < 64 || cfg.sps < 32.0 || cfg.channel < 0 || cfg.channel > 3) {
        res.error = "Muestras o configuracion ADS1115 invalidas";
        return res;
    }

    const std::size_t n = rawCounts.size();
    res.rawCounts = rawCounts;
    res.timeS.resize(n);
    res.rawVolts.resize(n);
    double meanV = 0.0;
    for (std::size_t i = 0; i < n; ++i) {
        res.timeS[i] = static_cast<double>(i) / cfg.sps;
        res.rawVolts[i] = ads1115Dequantize(rawCounts[i], cfg.pga);
        meanV += res.rawVolts[i];
    }
    meanV /= static_cast<double>(n);

    // 1. Remover línea base DC
    std::vector<double> ac(n);
    for (std::size_t i = 0; i < n; ++i) ac[i] = res.rawVolts[i] - meanV;

    // 2. Filtro Notch 60 Hz (si 60 Hz < Nyquist)
    if (cfg.sps > 130.0) {
        const auto notch = lab::dsp::designNotchFilter(60.0, 20.0, cfg.sps);
        if (notch.ok) ac = lab::dsp::applyFilter(notch, ac);
    }

    // 3. Pasabajas Butterworth 4to orden a 5.0 Hz para eliminar ruido de alta frecuencia
    const double lpCut = std::min(5.0, 0.4 * cfg.sps);
    const auto lpf = lab::dsp::designButterworthLowpass(4, lpCut, cfg.sps);
    res.filteredVolts = lpf.ok ? lab::dsp::applyFilter(lpf, ac) : ac;

    // 4. Detección de picos sistólicos (descartando transitorio inicial de 0.6 s)
    const std::size_t skip = std::min<std::size_t>(n / 4, static_cast<std::size_t>(0.6 * cfg.sps));
    double minV = res.filteredVolts[skip], maxV = res.filteredVolts[skip];
    for (std::size_t i = skip; i < n; ++i) {
        minV = std::min(minV, res.filteredVolts[i]);
        maxV = std::max(maxV, res.filteredVolts[i]);
    }
    const double threshold = minV + 0.58 * (maxV - minV);
    const int refractory = std::max(1, static_cast<int>(std::llround(0.27 * cfg.sps)));

    int lastPeak = -refractory;
    for (std::size_t i = std::max<std::size_t>(skip + 1, 1); i + 1 < n; ++i) {
        const double v = res.filteredVolts[i];
        if (v > threshold && v >= res.filteredVolts[i - 1] && v > res.filteredVolts[i + 1]) {
            if (static_cast<int>(i) - lastPeak >= refractory) {
                res.peakIndices.push_back(static_cast<int>(i));
                lastPeak = static_cast<int>(i);
            } else if (!res.peakIndices.empty() && v > res.filteredVolts[static_cast<std::size_t>(res.peakIndices.back())]) {
                res.peakIndices.back() = static_cast<int>(i);
                lastPeak = static_cast<int>(i);
            }
        }
    }

    if (res.peakIndices.size() < 2) {
        res.error = "No se detectaron suficientes latidos cardiacos en la ventana";
        return res;
    }

    std::vector<double> rrMs;
    rrMs.reserve(res.peakIndices.size() - 1);
    double sumRr = 0.0;
    for (std::size_t i = 1; i < res.peakIndices.size(); ++i) {
        const double dtMs = static_cast<double>(res.peakIndices[i] - res.peakIndices[i - 1]) * 1000.0 / cfg.sps;
        rrMs.push_back(dtMs);
        sumRr += dtMs;
    }
    res.meanRrMs = sumRr / static_cast<double>(rrMs.size());
    res.estimatedBpm = 60000.0 / std::max(1.0, res.meanRrMs);

    if (rrMs.size() >= 2) {
        double sq = 0.0;
        for (std::size_t i = 1; i < rrMs.size(); ++i) {
            const double d = rrMs[i] - rrMs[i - 1];
            sq += d * d;
        }
        res.hrvRmssdMs = std::sqrt(sq / static_cast<double>(rrMs.size() - 1));
    }

    // Relación educativa demostrativa (basada en FC y amplitud AC del pulso PPG)
    const double acSpan = maxV - minV;
    res.systolicMmHg = std::clamp(95.0 + 0.32 * res.estimatedBpm + 18.0 * acSpan, 85.0, 180.0);
    res.diastolicMmHg = std::clamp(58.0 + 0.20 * res.estimatedBpm + 8.0 * acSpan, 50.0, 115.0);
    res.ok = true;
    return res;
}

std::string ppgAnalysisToJson(const PpgAnalysisResult& r) {
    std::ostringstream oss;
    oss << "{\"ok\":" << (r.ok ? "true" : "false")
        << ",\"error\":\"" << jsonEscape(r.error) << "\""
        << ",\"educationalSynthetic\":" << (r.educationalSynthetic ? "true" : "false")
        << ",\"notice\":\"" << jsonEscape(r.notice) << "\""
        << ",\"i2cAddress\":" << static_cast<int>(r.adcConfig.i2cAddress)
        << ",\"channel\":" << r.adcConfig.channel
        << ",\"fullScaleV\":" << fmtNum(ads1115FullScaleVolts(r.adcConfig.pga))
        << ",\"lsbUv\":" << fmtNum(ads1115LsbVolts(r.adcConfig.pga) * 1e6)
        << ",\"sps\":" << fmtNum(r.adcConfig.sps)
        << ",\"peakCount\":" << r.peakIndices.size()
        << ",\"estimatedBpm\":" << fmtNum(r.estimatedBpm)
        << ",\"meanRrMs\":" << fmtNum(r.meanRrMs)
        << ",\"hrvRmssdMs\":" << fmtNum(r.hrvRmssdMs)
        << ",\"systolicMmHg\":" << fmtNum(r.systolicMmHg)
        << ",\"diastolicMmHg\":" << fmtNum(r.diastolicMmHg)
        << ",\"timeS\":" << vecToJson(r.timeS, 320)
        << ",\"filteredVolts\":" << vecToJson(r.filteredVolts, 320) << '}';
    return oss.str();
}

} // namespace lab::electronics
