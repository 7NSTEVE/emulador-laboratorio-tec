#pragma once
#include "../engine.h"
#include <algorithm>
#include <cmath>
#include <numeric>

namespace lab::numerics {

// Start and finish are handled independently: one ADC interval may include
// both threshold crossings. A pulse that returns to its starting band without
// crossing the second level is discarded, not combined with the next edge.
struct TimedEdge {
    double startSample = -1.;
    double duration = 0.;

    // Each call uses the ascending convention; negate falling edges.
    void observe(double a, double b, double lo, double hi,
                 std::size_t sample, double dt) noexcept {
        if (duration > 0.) return;
        if (b <= lo) {
            startSample = -1.;
            return;
        }
        if (b <= a) return;
        const auto crossing = [&](double level) {
            return static_cast<double>(sample - 1) + (level - a) / (b - a);
        };
        if (a <= lo) startSample = crossing(lo);
        if (startSample >= 0. && a < hi && b >= hi) {
            duration = (crossing(hi) - startSample) * dt;
        }
    }
};

// Statistics of the supplied record, not of the generator settings. RMS is
// a population statistic. Duty retains its historical meaning (fraction
// of samples above the record mean, including any partial cycles).
[[nodiscard]] inline TraceStats waveformStats(const std::vector<double>& y, double dt) {
    TraceStats st;
    if (y.empty() || !std::isfinite(dt) || dt <= 0.) return st;
    double mn = y.front(), mx = mn;
    for (double v : y) {
        if (!std::isfinite(v)) return {};
        mn = std::min(mn, v);
        mx = std::max(mx, v);
    }
    st.vmin = mn;
    st.vmax = mx;
    st.vpp = st.amplitude = mx - mn;
    if (!std::isfinite(st.vpp)) return {};
    if (mn == mx) {
        st.mean = mn;
        st.rms = std::abs(mn);
        return st;
    }

    // Center first so a large DC bias cannot swamp the small AC component.
    // Normalize before squaring, keeping both large and tiny traces in range.
    const double mid = std::midpoint(mn, mx);
    const double n = static_cast<double>(y.size());
    double centeredSum = 0., correction = 0.;
    for (double v : y) {
        const double term = (v - mid) / st.vpp - correction;
        const double next = centeredSum + term;
        correction = (next - centeredSum) - term;
        centeredSum = next;
    }
    const double center = centeredSum / n;
    st.mean = std::fma(center, st.vpp, mid);
    double squares = 0.;
    std::size_t high = 0;
    for (double v : y) {
        const double ac = (v - mid) / st.vpp - center;
        squares += ac * ac;
        if (v > st.mean) ++high;
    }
    st.rmsAc = st.vpp * std::sqrt(squares / n);
    st.rms = std::hypot(st.rmsAc, st.mean);
    st.duty = static_cast<double>(high) / n;

    const double hyst = 0.10 * st.vpp;
    const double lo = mn + hyst, hi = mx - hyst;
    const bool measureEdges = st.vpp > 1.e-6 && y.size() >= 8 && hi > lo;
    TimedEdge up, down;
    // Preserve the mean crossing for ordinary waveforms. At <=10% or >=90%
    // duty it can be too near a rail for a 10% Vpp Schmitt rearm. Use the
    // half-amplitude crossing only when a hysteresis band reaches a rail.
    const double level = (st.mean <= lo || st.mean >= hi) ? mid : st.mean;
    bool armed = false;
    std::size_t crossings = 0;
    double first = 0., last = 0., candidate = -1.;
    for (std::size_t i = 1; i < y.size(); ++i) {
        const double a = y[i - 1], b = y[i];
        if (measureEdges) {
            up.observe(a, b, lo, hi, i, dt);
            down.observe(-a, -b, -hi, -lo, i, dt);
        }
        if (a < level - hyst) armed = true;
        // Timestamp the crossing at the central threshold; confirm it only
        // after the signal reaches the upper Schmitt band. A small rebound
        // can cross the mean without qualifying as a complete rising edge.
        if (b < level) candidate = -1.;
        if (armed && a < level && b >= level) {
            candidate = static_cast<double>(i - 1) + (level - a) / (b - a);
        }
        // A record may end on the final rising crossing (no later sample
        // exists to verify the upper band). Accept that single censored
        // endpoint only after a prior full transition; never reuse an older
        // unconfirmed bump, even if it remains above the midpoint.
        const bool lastSampleCross = i + 1 == y.size() && crossings > 0 &&
                                     a < level && b >= level;
        if (armed && candidate >= 0. && (b >= level + hyst || lastSampleCross)) {
            last = candidate;
            if (crossings++ == 0) first = last;
            armed = false;
            candidate = -1.;
        }
    }
    st.riseTime = up.duration;
    st.fallTime = down.duration;
    if (crossings >= 2) {
        const double period = (last - first) / static_cast<double>(crossings - 1) * dt;
        if (period > 0. && std::isfinite(period) && std::isfinite(1. / period)) {
            st.period = period;
            st.freq = 1. / period;
        }
    }
    return st;
}

} // namespace lab::numerics
