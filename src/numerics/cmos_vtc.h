#pragma once

#include <algorithm>
#include <cmath>
#include <numeric>
#include <optional>
#include <span>
#include <vector>

namespace lab::numerics {

struct VtcSample {
    double vinV;
    double outV;
};

struct VtcMargins {
    double vLowInV;      // VIL: first slope crossing, -dVout/dVin goes above 1
    double vHighInV;     // VIH: last crossing, -dVout/dVin falls below 1
    double vHighOutV;    // VOH = Vout(VIL), not the Vin=0 rail reading
    double vLowOutV;     // VOL = Vout(VIH), not the Vin=VDD rail reading
    double lowMarginV;   // NML
    double highMarginV;  // NMH
};

// The caller establishes measurement provenance and range. This helper only
// accepts complete, ordered numerical observations. It estimates the two
// unity-gain slopes by interpolating adjacent secants at their midpoints.
inline std::optional<VtcMargins> measuredVtcMargins(std::span<const VtcSample> pts) {
    if (pts.size() < 6 || pts.size() > 4097) return std::nullopt;
    struct Slope { double vin, unity; };
    std::vector<Slope> s;
    s.reserve(pts.size() - 1);
    constexpr double eps = 1.e-9;
    for (std::size_t i = 0; i < pts.size(); ++i) {
        if (!std::isfinite(pts[i].vinV) || !std::isfinite(pts[i].outV)) return std::nullopt;
        if (i == 0) continue;
        const double dx = pts[i].vinV - pts[i-1].vinV;
        const double dy = pts[i].outV - pts[i-1].outV;
        if (!std::isfinite(dx) || !std::isfinite(dy) || dx <= eps || dy > eps)
            return std::nullopt;
        const double unity = 1. + dy / dx;
        if (!std::isfinite(unity)) return std::nullopt;
        s.push_back({std::midpoint(pts[i-1].vinV, pts[i].vinV), unity});
    }
    const auto sign = [](double u) { return u > eps ? 1 : u < -eps ? -1 : 0; };
    if (sign(s.front().unity) != 1 || sign(s.back().unity) != 1) return std::nullopt;
    std::vector<double> crossing;
    for (std::size_t i = 1, prev = 0; i < s.size(); ++i) {
        const int a = sign(s[prev].unity), b = sign(s[i].unity);
        if (b == 0) continue;
        if (a != b) {
            if (crossing.size() == 2 || i - prev > 2) return std::nullopt;
            const double x = i - prev == 2 ? s[i-1].vin
                : std::lerp(s[prev].vin, s[i].vin, s[prev].unity / (s[prev].unity - s[i].unity));
            if (!std::isfinite(x)) return std::nullopt;
            crossing.push_back(x);
        } else if (i - prev > 1) {
            // A tangency or plateau at slope -1 does not select two unique
            // logic thresholds. Fail rather than rounding it into a crossing.
            return std::nullopt;
        }
        prev = i;
    }
    if (crossing.size() != 2 || !(crossing[0] < crossing[1])) return std::nullopt;
    const auto outputAt = [&](double x) {
        const auto b = std::upper_bound(pts.begin(), pts.end(), x,
            [](double at, const VtcSample& p) { return at < p.vinV; });
        const auto a = b - 1;      // Two crossings are strictly within the span.
        return std::lerp(a->outV, b->outV, (x - a->vinV) / (b->vinV - a->vinV));
    };
    const double voh = outputAt(crossing[0]), vol = outputAt(crossing[1]);
    const double nml = crossing[0] - vol, nmh = voh - crossing[1];
    if (!std::isfinite(nml) || !std::isfinite(nmh) || !(nml > 0. && nmh > 0.))
        return std::nullopt;
    return VtcMargins{crossing[0], crossing[1], voh, vol, nml, nmh};
}

} // namespace lab::numerics
