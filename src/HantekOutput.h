#pragma once
#include <cmath>
#include <limits>
#include <string_view>

namespace lab::hdg3000b {

// HDG3000B Data Manual, p.5 (2024-08-20): amplitudes stated in 50 ohm.
// A HighZ reading is twice the equivalent matched-load reading. This
// check does NOT insert a terminator or modify the network's 50-ohm Rs.
enum class Limit { inside, outside, unspecified };

inline Limit envelope(std::string_view wave, double hz, double pp, double dc, bool ref50) {
    const double s = ref50 ? 1. : .5;
    const double d = s * dc;
    constexpr double eps = 32. * std::numeric_limits<double>::epsilon();
    if (wave == "dc") {
        if (!std::isfinite(dc)) return Limit::outside;
        return (d < -5. - eps || d > 5. + eps) ? Limit::outside : Limit::inside;
    }
    if (!std::isfinite(hz) || hz <= 0. || !std::isfinite(pp) || pp <= 0. || !std::isfinite(dc))
        return Limit::outside;
    if (hz > 10.e6 || (wave!="sine" && wave!="triangle" && wave!="ramp" && wave!="square"))
        return Limit::unspecified; // Not an approval of other modes/bands.
    const double a = s * pp;
    if (a < .001-eps || a > 10.+eps || d-a*.5 < -5.-eps || d+a*.5 > 5.+eps)
        return Limit::outside;
    return Limit::inside;
}

template<class Channel>
inline bool outside(const Channel& g) {
    return envelope(g.wave,g.freq,g.vpp,g.offset,g.load50)==Limit::outside;
}

template<class Channel>
inline bool allowDbm(const Channel& g) {
    // User Manual §5.2.3; scope of this implementation: zero-DC sine only.
    return g.load50 && g.wave=="sine" && g.offset==0. && g.freq>0. && g.freq<=10.e6;
}

inline double sineVppFromDbm(double dbm) {
    // 8 * R * (1 mW * 10^(dBm/10)) = Vpp². Do not treat dBm as a Vpp multiplier.
    return std::sqrt(.4 * std::pow(10.,dbm/10.));
}

} // namespace lab::hdg3000b
