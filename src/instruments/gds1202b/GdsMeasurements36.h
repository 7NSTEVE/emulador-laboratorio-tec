#pragma once
// Complete C++23 computation of all 36 official GW Instek GDS-1202B Automatic Measurement items
// (User Manual pp. 45-58; Programming Manual pp. 76-100).
// Supports Gating (SCREEN / CURSORS), High-Low Method (AUTO / HISTOGRAM / MINMAX),
// and Reference Levels (HIGH 90%, MID 50%, MID2 50%, LOW 10%).

#include "GdsSettings.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace gds1202b {

struct MeasDescriptor {
    MeasType type;
    const char* uiName;
    const char* scpiName;
    const char* category; // "Voltage", "Time", "Delay"
    const char* unit;
};

inline constexpr std::array<MeasDescriptor, static_cast<size_t>(MeasType::Count)> kMeasTable = {{
    // 16 V/I Measurements
    {MeasType::Pk2Pk,     "Pk-Pk",     "PK2PK",     "Voltage", "V"},
    {MeasType::Max,       "Max",       "MAX",       "Voltage", "V"},
    {MeasType::Min,       "Min",       "MIN",       "Voltage", "V"},
    {MeasType::Amplitude, "Amplitude", "AMPLITUDE", "Voltage", "V"},
    {MeasType::High,      "High",      "HIGH",      "Voltage", "V"},
    {MeasType::Low,       "Low",       "LOW",       "Voltage", "V"},
    {MeasType::Mean,      "Mean",      "MEAN",      "Voltage", "V"},
    {MeasType::CMean,     "Cycle Mean","CMEAN",     "Voltage", "V"},
    {MeasType::Rms,       "RMS",       "RMS",       "Voltage", "V"},
    {MeasType::CRms,      "Cycle RMS", "CRMS",      "Voltage", "V"},
    {MeasType::Area,      "Area",      "AREA",      "Voltage", "Vs"},
    {MeasType::CArea,     "Cycle Area","CAREA",     "Voltage", "Vs"},
    {MeasType::ROvShoot,  "ROVShoot",  "ROVSHOOT",  "Voltage", "%"},
    {MeasType::FOvShoot,  "FOVShoot",  "FOVSHOOT",  "Voltage", "%"},
    {MeasType::RPreShoot, "RPREShoot", "RPRESHOOT", "Voltage", "%"},
    {MeasType::FPreShoot, "FPREShoot", "FPRESHOOT", "Voltage", "%"},
    // 11 Time Measurements
    {MeasType::Period,    "Period",    "PERIOD",    "Time",    "s"},
    {MeasType::Frequency, "Frequency", "FREQUENCY", "Time",    "Hz"},
    {MeasType::Rise,      "RiseTime",  "RISE",      "Time",    "s"},
    {MeasType::Fall,      "FallTime",  "FALL",      "Time",    "s"},
    {MeasType::PWidth,    "+Width",    "PWIDTH",    "Time",    "s"},
    {MeasType::NWidth,    "-Width",    "NWIDTH",    "Time",    "s"},
    {MeasType::PDuty,     "Dutycycle", "PDUTY",     "Time",    "%"},
    {MeasType::PPulse,    "+Pulses",   "PPULSE",    "Time",    ""},
    {MeasType::NPulse,    "-Pulses",   "NPULSE",    "Time",    ""},
    {MeasType::PEdge,     "+Edges",    "PEDGE",     "Time",    ""},
    {MeasType::NEdge,     "-Edges",    "NEDGE",     "Time",    ""},
    // 9 Delay / Phase Measurements
    {MeasType::FrrDelay,  "FRR",       "FRRDELAY",  "Delay",   "s"},
    {MeasType::FrfDelay,  "FRF",       "FRFDELAY",  "Delay",   "s"},
    {MeasType::FfrDelay,  "FFR",       "FFRDELAY",  "Delay",   "s"},
    {MeasType::FffDelay,  "FFF",       "FFFDELAY",  "Delay",   "s"},
    {MeasType::LrrDelay,  "LRR",       "LRRDELAY",  "Delay",   "s"},
    {MeasType::LrfDelay,  "LRF",       "LRFDELAY",  "Delay",   "s"},
    {MeasType::LfrDelay,  "LFR",       "LFRDELAY",  "Delay",   "s"},
    {MeasType::LffDelay,  "LFF",       "LFFDELAY",  "Delay",   "s"},
    {MeasType::Phase,     "Phase",     "PHASE",     "Delay",   "deg"},
}};

inline const MeasDescriptor& measDescriptor(MeasType t) {
    int idx = std::clamp(static_cast<int>(t), 0, static_cast<int>(MeasType::Count) - 1);
    return kMeasTable[static_cast<size_t>(idx)];
}

inline std::optional<MeasType> parseMeasType(std::string_view token) {
    std::string u;
    u.reserve(token.size());
    for (char c : token) {
        if (c >= 'a' && c <= 'z') u.push_back(static_cast<char>(c - 'a' + 'A'));
        else if (c != ' ' && c != '-' && c != '_') u.push_back(c);
    }
    if (u == "PK2PK" || u == "PKPK" || u == "VPP") return MeasType::Pk2Pk;
    if (u == "MAX" || u == "MAXIMUM" || u == "VMAX") return MeasType::Max;
    if (u == "MIN" || u == "MINIMUM" || u == "VMIN") return MeasType::Min;
    if (u == "AMPLITUDE" || u == "AMP" || u == "AMPL") return MeasType::Amplitude;
    if (u == "HIGH" || u == "VHI") return MeasType::High;
    if (u == "LOW" || u == "VLO") return MeasType::Low;
    if (u == "MEAN" || u == "AVERAGE" || u == "VAVG") return MeasType::Mean;
    if (u == "CMEAN" || u == "CYCLEMEAN") return MeasType::CMean;
    if (u == "RMS" || u == "VRMS") return MeasType::Rms;
    if (u == "CRMS" || u == "CYCLERMS") return MeasType::CRms;
    if (u == "AREA" || u == "ARE") return MeasType::Area;
    if (u == "CAREA" || u == "CAR" || u == "CYCLEAREA") return MeasType::CArea;
    if (u == "ROVSHOOT" || u == "ROVS" || u == "ROVERSHOOT") return MeasType::ROvShoot;
    if (u == "FOVSHOOT" || u == "FOVS" || u == "FOVERSHOOT") return MeasType::FOvShoot;
    if (u == "RPRESHOOT" || u == "RPRE" || u == "RPRES") return MeasType::RPreShoot;
    if (u == "FPRESHOOT" || u == "FPRE" || u == "FPRES") return MeasType::FPreShoot;
    if (u == "PERIOD" || u == "PER") return MeasType::Period;
    if (u == "FREQUENCY" || u == "FREQ") return MeasType::Frequency;
    if (u == "RISE" || u == "RISETIME" || u == "RIS") return MeasType::Rise;
    if (u == "FALL" || u == "FALLTIME") return MeasType::Fall;
    if (u == "PWIDTH" || u == "PWID" || u == "+WIDTH") return MeasType::PWidth;
    if (u == "NWIDTH" || u == "NWID" || u == "-WIDTH") return MeasType::NWidth;
    if (u == "PDUTY" || u == "PDUT" || u == "DUTY" || u == "DUTYCYCLE") return MeasType::PDuty;
    if (u == "PPULSE" || u == "+PULSES" || u == "PPULSES") return MeasType::PPulse;
    if (u == "NPULSE" || u == "-PULSES" || u == "NPULSES") return MeasType::NPulse;
    if (u == "PEDGE" || u == "+EDGES" || u == "PEDGES") return MeasType::PEdge;
    if (u == "NEDGE" || u == "-EDGES" || u == "NEDGES") return MeasType::NEdge;
    if (u == "FRR" || u == "FRRDELAY" || u == "FRRD") return MeasType::FrrDelay;
    if (u == "FRF" || u == "FRFDELAY" || u == "FRFD") return MeasType::FrfDelay;
    if (u == "FFR" || u == "FFRDELAY" || u == "FFRD") return MeasType::FfrDelay;
    if (u == "FFF" || u == "FFFDELAY" || u == "FFFD") return MeasType::FffDelay;
    if (u == "LRR" || u == "LRRDELAY" || u == "LRRD") return MeasType::LrrDelay;
    if (u == "LRF" || u == "LRFDELAY" || u == "LRFD") return MeasType::LrfDelay;
    if (u == "LFR" || u == "LFRDELAY" || u == "LFRD") return MeasType::LfrDelay;
    if (u == "LFF" || u == "LFFDELAY" || u == "LFFD") return MeasType::LffDelay;
    if (u == "PHASE" || u == "PHA") return MeasType::Phase;
    return std::nullopt;
}

namespace detail {

struct EdgeList {
    std::vector<double> rising;
    std::vector<double> falling;
};

inline void computeHighLow(
    std::span<const double> s,
    const std::string& method,
    double& outMin,
    double& outMax,
    double& outLow,
    double& outHigh)
{
    auto [mnIt, mxIt] = std::minmax_element(s.begin(), s.end());
    outMin = *mnIt;
    outMax = *mxIt;
    const double span = outMax - outMin;
    if (span <= 1e-12 || method == "MINMAX") {
        outLow = outMin;
        outHigh = outMax;
        return;
    }
    // 64-bin bimodal histogram for High/Low (IEEE 181 / GW Instek User Manual p.54)
    // Use actual mean of samples in peak bins so clean plateaus/waves report exact High=Max, Low=Min (0% overshoot)
    constexpr int kBins = 64;
    std::array<int, kBins> hist{};
    std::array<double, kBins> binSum{};
    for (double v : s) {
        int b = static_cast<int>(std::floor((v - outMin) / span * kBins));
        b = std::clamp(b, 0, kBins - 1);
        hist[static_cast<size_t>(b)]++;
        binSum[static_cast<size_t>(b)] += v;
    }
    constexpr int kHalf = kBins / 2;
    int lowBin = 0, lowPeak = -1;
    for (int b = 0; b < kHalf; ++b) {
        if (hist[static_cast<size_t>(b)] > lowPeak) {
            lowPeak = hist[static_cast<size_t>(b)];
            lowBin = b;
        }
    }
    int highBin = kHalf, highPeak = -1;
    for (int b = kHalf; b < kBins; ++b) {
        if (hist[static_cast<size_t>(b)] >= highPeak) {
            highPeak = hist[static_cast<size_t>(b)];
            highBin = b;
        }
    }
    // In AUTO mode, only accept histogram peaks if they represent genuine flat plateaus (>= 12% of samples each;
    // a pure sine reaches ~8.0% in a 1/64 end bin, so AUTO uses Min-Max for sines/triangles just like GDS-1202B V1.32)
    const int minPlateau = std::max(2, static_cast<int>(s.size() * 0.12));
    if (method == "HISTOGRAM" || (lowPeak >= minPlateau && highPeak >= minPlateau)) {
        outLow = (hist[static_cast<size_t>(lowBin)] > 0)
            ? (binSum[static_cast<size_t>(lowBin)] / static_cast<double>(hist[static_cast<size_t>(lowBin)]))
            : outMin;
        outHigh = (hist[static_cast<size_t>(highBin)] > 0)
            ? (binSum[static_cast<size_t>(highBin)] / static_cast<double>(hist[static_cast<size_t>(highBin)]))
            : outMax;
        if (outHigh <= outLow) {
            outLow = outMin;
            outHigh = outMax;
        }
    } else {
        outLow = outMin;
        outHigh = outMax;
    }
}

inline EdgeList findCrossings(std::span<const double> s, double dt, double mid, double hyst) {
    EdgeList el;
    if (s.size() < 2 || dt <= 0.0) return el;
    // Match GW Instek GDS-1202B V1.32 edge arming:
    // classify initial side strictly by s[0] > mid without injecting a synthetic t=0 falling half-edge.
    int state = (s[0] > mid) ? 1 : -1;

    for (size_t i = 1; i < s.size(); ++i) {
        double a = s[i - 1], b = s[i];
        if (state == -1 && b >= mid + hyst) {
            // Walk back to exact mid crossing
            size_t j = i;
            while (j > 1 && s[j - 1] > mid) --j;
            double v0 = s[j - 1], v1 = s[j];
            double frac = (v1 != v0) ? std::clamp((mid - v0) / (v1 - v0), 0.0, 1.0) : 0.5;
            el.rising.push_back((static_cast<double>(j - 1) + frac) * dt);
            state = 1;
        } else if (state == 1 && b <= mid - hyst) {
            size_t j = i;
            while (j > 1 && s[j - 1] < mid) --j;
            double v0 = s[j - 1], v1 = s[j];
            double frac = (v1 != v0) ? std::clamp((mid - v0) / (v1 - v0), 0.0, 1.0) : 0.5;
            el.falling.push_back((static_cast<double>(j - 1) + frac) * dt);
            state = -1;
        }
    }
    return el;
}

inline std::span<const double> applyGating(
    std::span<const double> s,
    const MeasureSettings& mset,
    const CursorSettings& cset)
{
    if (mset.gating != "CURSORS" || cset.mode == "OFF" || s.size() < 4) return s;
    double d0 = std::min(cset.h1Div, cset.h2Div);
    double d1 = std::max(cset.h1Div, cset.h2Div);
    // Screen spans -5..+5 divisions (10 horizontal divisions)
    size_t i0 = static_cast<size_t>(std::clamp((d0 + 5.0) / 10.0, 0.0, 1.0) * (s.size() - 1));
    size_t i1 = static_cast<size_t>(std::clamp((d1 + 5.0) / 10.0, 0.0, 1.0) * (s.size() - 1));
    if (i1 <= i0 + 1) return s;
    return s.subspan(i0, i1 - i0 + 1);
}

inline std::pair<size_t, size_t> firstCycleIndices(std::span<const double> s, double dt, const EdgeList& el) {
    if (el.rising.size() >= 2) {
        size_t i0 = static_cast<size_t>(std::clamp(std::llround(el.rising[0] / dt), 0LL, static_cast<long long>(s.size() - 1)));
        size_t i1 = static_cast<size_t>(std::clamp(std::llround(el.rising[1] / dt), 0LL, static_cast<long long>(s.size() - 1)));
        if (i1 > i0 + 1) return {i0, i1};
    }
    if (el.falling.size() >= 2) {
        size_t i0 = static_cast<size_t>(std::clamp(std::llround(el.falling[0] / dt), 0LL, static_cast<long long>(s.size() - 1)));
        size_t i1 = static_cast<size_t>(std::clamp(std::llround(el.falling[1] / dt), 0LL, static_cast<long long>(s.size() - 1)));
        if (i1 > i0 + 1) return {i0, i1};
    }
    return {0, 0};
}

} // namespace detail

// Compute any of the 36 official GDS-1202B measurement items over primary (s1, dt1) and optional secondary (s2, dt2)
inline std::optional<double> computeMeasurement36(
    MeasType type,
    std::span<const double> rawS1,
    double dt1,
    std::span<const double> rawS2,
    double dt2,
    const MeasureSettings& mset,
    const CursorSettings& cset,
    double vdiv1 = 0.0,
    double vdiv2 = 0.0)
{
    if (rawS1.size() < 2 || dt1 <= 0.0) return std::nullopt;
    const auto s1 = detail::applyGating(rawS1, mset, cset);
    if (s1.size() < 2) return std::nullopt;

    double vMin = 0.0, vMax = 0.0, vLow = 0.0, vHigh = 0.0;
    detail::computeHighLow(s1, mset.highLowMethod, vMin, vMax, vLow, vHigh);
    const double vpp = vMax - vMin;
    const double vAmp = vHigh - vLow;
    const double rLow = vLow + (mset.refLowPct / 100.0) * vAmp;
    const double rMid = vLow + (mset.refMidPct / 100.0) * vAmp;
    const double rHigh = vLow + (mset.refHighPct / 100.0) * vAmp;
    const double hyst = std::max(vpp * 0.04, 1e-6);

    switch (type) {
    case MeasType::Pk2Pk:     return vpp;
    case MeasType::Max:       return vMax;
    case MeasType::Min:       return vMin;
    case MeasType::High:      return vHigh;
    case MeasType::Low:       return vLow;
    case MeasType::Amplitude: return vAmp;
    case MeasType::Mean: {
        double sum = 0.0;
        for (double v : s1) sum += v;
        return sum / static_cast<double>(s1.size());
    }
    case MeasType::Rms: {
        double sum2 = 0.0;
        for (double v : s1) sum2 += v * v;
        return std::sqrt(sum2 / static_cast<double>(s1.size()));
    }
    case MeasType::Area: {
        double a = 0.0;
        for (size_t i = 1; i < s1.size(); ++i) a += 0.5 * (s1[i - 1] + s1[i]) * dt1;
        return a;
    }
    case MeasType::ROvShoot:
        if (vAmp <= 1e-9) return std::nullopt;
        return std::max(0.0, (vMax - vHigh) / vAmp * 100.0);
    case MeasType::FOvShoot:
        if (vAmp <= 1e-9) return std::nullopt;
        return std::max(0.0, (vLow - vMin) / vAmp * 100.0);
    case MeasType::RPreShoot: {
        if (vAmp <= 1e-9) return std::nullopt;
        // Minimum excursion right before first rising transition
        auto el = detail::findCrossings(s1, dt1, rMid, hyst);
        if (el.rising.empty()) return 0.0;
        size_t idx = static_cast<size_t>(std::clamp(std::llround(el.rising[0] / dt1), 0LL, static_cast<long long>(s1.size() - 1)));
        size_t start = (idx > s1.size() / 10) ? (idx - s1.size() / 10) : 0;
        double localMin = vLow;
        for (size_t i = start; i <= idx; ++i) localMin = std::min(localMin, s1[i]);
        return std::max(0.0, (vLow - localMin) / vAmp * 100.0);
    }
    case MeasType::FPreShoot: {
        if (vAmp <= 1e-9) return std::nullopt;
        auto el = detail::findCrossings(s1, dt1, rMid, hyst);
        if (el.falling.empty()) return 0.0;
        size_t idx = static_cast<size_t>(std::clamp(std::llround(el.falling[0] / dt1), 0LL, static_cast<long long>(s1.size() - 1)));
        size_t start = (idx > s1.size() / 10) ? (idx - s1.size() / 10) : 0;
        double localMax = vHigh;
        for (size_t i = start; i <= idx; ++i) localMax = std::max(localMax, s1[i]);
        return std::max(0.0, (localMax - vHigh) / vAmp * 100.0);
    }
    default:
        break;
    }

    // Cycle & edge-based measurements
    const auto el1 = detail::findCrossings(s1, dt1, rMid, hyst);

    switch (type) {
    case MeasType::CMean: {
        auto [i0, i1] = detail::firstCycleIndices(s1, dt1, el1);
        if (i1 <= i0) return std::nullopt;
        double sum = 0.0;
        for (size_t i = i0; i < i1; ++i) sum += s1[i];
        return sum / static_cast<double>(i1 - i0);
    }
    case MeasType::CRms: {
        auto [i0, i1] = detail::firstCycleIndices(s1, dt1, el1);
        if (i1 <= i0) return std::nullopt;
        double sum2 = 0.0;
        for (size_t i = i0; i < i1; ++i) sum2 += s1[i] * s1[i];
        return std::sqrt(sum2 / static_cast<double>(i1 - i0));
    }
    case MeasType::CArea: {
        auto [i0, i1] = detail::firstCycleIndices(s1, dt1, el1);
        if (i1 <= i0 + 1) return std::nullopt;
        double a = 0.0;
        for (size_t i = i0 + 1; i < i1; ++i) a += 0.5 * (s1[i - 1] + s1[i]) * dt1;
        return a;
    }
    case MeasType::Period: {
        if (el1.rising.size() >= 2) {
            return (el1.rising.back() - el1.rising.front()) / static_cast<double>(el1.rising.size() - 1);
        }
        if (el1.falling.size() >= 2) {
            return (el1.falling.back() - el1.falling.front()) / static_cast<double>(el1.falling.size() - 1);
        }
        return std::nullopt;
    }
    case MeasType::Frequency: {
        auto per = computeMeasurement36(MeasType::Period, rawS1, dt1, rawS2, dt2, mset, cset);
        if (!per || *per <= 0.0) return std::nullopt;
        return 1.0 / (*per);
    }
    case MeasType::Rise: {
        if (vAmp <= 1e-9 || el1.rising.empty()) return std::nullopt;
        for (double tMid : el1.rising) {
            size_t idx = static_cast<size_t>(std::clamp(std::llround(tMid / dt1), 1LL, static_cast<long long>(s1.size() - 2)));
            size_t iL = idx;
            while (iL > 0 && s1[iL] > rLow) --iL;
            size_t iH = idx;
            while (iH + 1 < s1.size() && s1[iH] < rHigh) ++iH;
            if (iH > iL && s1[iL] <= rLow && s1[iH] >= rHigh) {
                double fL = (s1[iL + 1] != s1[iL]) ? std::clamp((rLow - s1[iL]) / (s1[iL + 1] - s1[iL]), 0.0, 1.0) : 0.0;
                double fH = (s1[iH] != s1[iH - 1]) ? std::clamp((rHigh - s1[iH - 1]) / (s1[iH] - s1[iH - 1]), 0.0, 1.0) : 1.0;
                double tL = (static_cast<double>(iL) + fL) * dt1;
                double tH = (static_cast<double>(iH - 1) + fH) * dt1;
                if (tH > tL) return tH - tL;
            }
        }
        return std::nullopt;
    }
    case MeasType::Fall: {
        if (vAmp <= 1e-9 || el1.falling.empty()) return std::nullopt;
        for (double tMid : el1.falling) {
            size_t idx = static_cast<size_t>(std::clamp(std::llround(tMid / dt1), 1LL, static_cast<long long>(s1.size() - 2)));
            size_t iH = idx;
            while (iH > 0 && s1[iH] < rHigh) --iH;
            size_t iL = idx;
            while (iL + 1 < s1.size() && s1[iL] > rLow) ++iL;
            if (iL > iH && s1[iH] >= rHigh && s1[iL] <= rLow) {
                double fH = (s1[iH + 1] != s1[iH]) ? std::clamp((rHigh - s1[iH]) / (s1[iH + 1] - s1[iH]), 0.0, 1.0) : 0.0;
                double fL = (s1[iL] != s1[iL - 1]) ? std::clamp((rLow - s1[iL - 1]) / (s1[iL] - s1[iL - 1]), 0.0, 1.0) : 1.0;
                double tH = (static_cast<double>(iH) + fH) * dt1;
                double tL = (static_cast<double>(iL - 1) + fL) * dt1;
                if (tL > tH) return tL - tH;
            }
        }
        return std::nullopt;
    }
    case MeasType::PWidth: {
        for (double tr : el1.rising) {
            auto it = std::upper_bound(el1.falling.begin(), el1.falling.end(), tr);
            if (it != el1.falling.end()) return *it - tr;
        }
        return std::nullopt;
    }
    case MeasType::NWidth: {
        for (double tf : el1.falling) {
            auto it = std::upper_bound(el1.rising.begin(), el1.rising.end(), tf);
            if (it != el1.rising.end()) return *it - tf;
        }
        return std::nullopt;
    }
    case MeasType::PDuty: {
        auto pw = computeMeasurement36(MeasType::PWidth, rawS1, dt1, rawS2, dt2, mset, cset);
        auto per = computeMeasurement36(MeasType::Period, rawS1, dt1, rawS2, dt2, mset, cset);
        if (!pw || !per || *per <= 0.0) return std::nullopt;
        return std::clamp((*pw / *per) * 100.0, 0.0, 100.0);
    }
    case MeasType::PPulse: {
        int cnt = 0;
        for (double tr : el1.rising) {
            auto it = std::upper_bound(el1.falling.begin(), el1.falling.end(), tr);
            if (it != el1.falling.end()) ++cnt;
        }
        return static_cast<double>(cnt);
    }
    case MeasType::NPulse: {
        int cnt = 0;
        for (double tf : el1.falling) {
            auto it = std::upper_bound(el1.rising.begin(), el1.rising.end(), tf);
            if (it != el1.rising.end()) ++cnt;
        }
        return static_cast<double>(cnt);
    }
    case MeasType::PEdge:
        return static_cast<double>(el1.rising.size());
    case MeasType::NEdge:
        return static_cast<double>(el1.falling.size());
    default:
        break;
    }

    // 9 Dual-channel Delay & Phase measurements (User Manual pp. 48-50)
    if (rawS2.size() < 2 || dt2 <= 0.0) return std::nullopt;
    const auto s2 = detail::applyGating(rawS2, mset, cset);
    if (s2.size() < 2) return std::nullopt;

    double vMin2 = 0.0, vMax2 = 0.0, vLow2 = 0.0, vHigh2 = 0.0;
    detail::computeHighLow(s2, mset.highLowMethod, vMin2, vMax2, vLow2, vHigh2);
    const double vpp2 = vMax2 - vMin2;
    const double rMid2 = vLow2 + (mset.refMid2Pct / 100.0) * (vHigh2 - vLow2);
    const double hyst2 = std::max(vpp2 * 0.04, 1e-6);
    const auto el2 = detail::findCrossings(s2, dt2, rMid2, hyst2);

    // GDS-1202B V1.32 edge-delay floor: on an 8-bit 25-code/div display, signals with
    // vertical swing < 0.20 div (< 5 ADC codes, e.g. DC-coupled 0.19 Vpp ripple @ 2 V/div)
    // yield "?" on FRR..LFF edge-to-edge delay queries.
    const bool subFloorDelay =
        (vdiv1 > 0.0 && vpp < 0.20 * vdiv1) || (vdiv2 > 0.0 && vpp2 < 0.20 * vdiv2);

    switch (type) {
    case MeasType::FrrDelay:
        if (subFloorDelay || el1.rising.empty() || el2.rising.empty()) return std::nullopt;
        return el2.rising.front() - el1.rising.front();
    case MeasType::FrfDelay:
        if (subFloorDelay || el1.rising.empty() || el2.falling.empty()) return std::nullopt;
        return el2.falling.front() - el1.rising.front();
    case MeasType::FfrDelay:
        if (subFloorDelay || el1.falling.empty() || el2.rising.empty()) return std::nullopt;
        return el2.rising.front() - el1.falling.front();
    case MeasType::FffDelay:
        if (subFloorDelay || el1.falling.empty() || el2.falling.empty()) return std::nullopt;
        return el2.falling.front() - el1.falling.front();
    case MeasType::LrrDelay:
        if (subFloorDelay || el1.rising.empty() || el2.rising.empty()) return std::nullopt;
        return el2.rising.back() - el1.rising.front();
    case MeasType::LrfDelay:
        if (subFloorDelay || el1.rising.empty() || el2.falling.empty()) return std::nullopt;
        return el2.falling.back() - el1.rising.front();
    case MeasType::LfrDelay:
        if (subFloorDelay || el1.falling.empty() || el2.rising.empty()) return std::nullopt;
        return el2.rising.back() - el1.falling.front();
    case MeasType::LffDelay:
        if (subFloorDelay || el1.falling.empty() || el2.falling.empty()) return std::nullopt;
        return el2.falling.back() - el1.falling.front();
    case MeasType::Phase: {
        // Consistent with FRR..LFF: when either channel swings below the 8-bit edge-detection floor
        // (< 0.20 div / < 5 ADC codes, e.g. DC rail with tiny ripple), phase between channels is undefined ("?").
        // Note: unmodified GDS-1202B V1.32 binary at 0x2c4948 omits the j=min(j,14) clamp that FRR..LFF apply,
        // causing an out-of-bounds read of edge_time[CH+1][0]==0.0f on flat/sub-floor CH2; native C++ returns std::nullopt.
        if (subFloorDelay) return std::nullopt;
        auto per = computeMeasurement36(MeasType::Period, rawS1, dt1, rawS2, dt2, mset, cset);
        if (!per || *per <= 0.0 || el1.rising.empty() || el2.rising.empty()) return std::nullopt;
        double d = el2.rising.front() - el1.rising.front();
        double deg = std::fmod((d / *per) * 360.0, 360.0);
        if (deg > 180.0) deg -= 360.0;
        if (deg < -180.0) deg += 360.0;
        return deg;
    }
    default:
        return std::nullopt;
    }
}

} // namespace gds1202b
