#pragma once
// GDS-1000B user manual pp. 25, 238, 240: the GDS-1202B F counter
// watches the trigger input, not the waveform chosen in Measure.
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <span>

namespace gds1202b {

inline constexpr double kTriggerMinHz=2.;
inline constexpr double kTriggerMaxHz=200.e6;

enum class TriggerCounterStatus { Unavailable, BelowRange, Valid, AboveRange, Aliased };

inline constexpr const char* triggerCounterStatusName(TriggerCounterStatus status) {
    switch (status) {
        case TriggerCounterStatus::Valid: return "valid";
        case TriggerCounterStatus::BelowRange: return "below_range";
        case TriggerCounterStatus::AboveRange: return "above_range";
        case TriggerCounterStatus::Aliased: return "aliased";
        default: return "unavailable";
    }
}

struct TriggerCounterReading {
    TriggerCounterStatus status=TriggerCounterStatus::Unavailable;
    double frequencyHz=0.;

    bool valid() const {
        return status==TriggerCounterStatus::Valid &&
               frequencyHz>=kTriggerMinHz && frequencyHz<=kTriggerMaxHz;
    }
};

// Count complete intervals between same-polarity level crossings on the
// uncropped input. No extra solve, FFT, synthetic cycle or generator setting.
// AC coupling removes the DC component, as in the bench trigger comparator.
inline TriggerCounterReading countTriggerEdges(std::span<const double> raw,
    double dt, double level, bool falling, double scale=1., bool removeDc=false,
    double settling=0.) {
    if (raw.size()<4 || !std::isfinite(dt) || dt<=0. || !std::isfinite(scale) ||
        scale<=0. || !std::isfinite(level) || !std::isfinite(settling) || settling<0.) return {};
    const double skip=std::ceil(settling/dt);
    if (skip>static_cast<double>(raw.size()-4)) return {};
    raw=raw.subspan(static_cast<std::size_t>(skip));

    double baseline=level;
    if (removeDc) {
        double sum=0.;
        for (const double sample: raw) sum+=sample*scale;
        baseline+=sum/static_cast<double>(raw.size());
        if (!std::isfinite(baseline)) return {};
    }
    double first=0.,last=0.;
    std::size_t edges=0;
    double prev=raw.front()*scale-baseline;
    if (!std::isfinite(prev)) return {};
    for (std::size_t i=1;i<raw.size();++i) {
        const double value=raw[i]*scale-baseline;
        if (!std::isfinite(value)) return {};
        if (falling ? (prev>0. && value<=0.) : (prev<0. && value>=0.)) {
            const double delta=value-prev;
            if (!std::isfinite(delta)) return {};
            last=static_cast<double>(i-1)+std::clamp(-prev/delta,0.,1.);
            if (edges++==0) first=last;
        }
        prev=value;
    }
    if (edges<2 || last<=first) return {};
    const double cyclesPerSample=static_cast<double>(edges-1)/(last-first);
    if (cyclesPerSample>=.5) return {TriggerCounterStatus::Aliased};
    const double hz=cyclesPerSample/dt;
    if (!std::isfinite(hz) || hz<=0.) return {};
    // Roundoff at exactly 2 Hz or 200 MHz must not exclude an endpoint.
    constexpr double eps=16.*std::numeric_limits<double>::epsilon();
    if (hz<kTriggerMinHz*(1.-eps)) return {TriggerCounterStatus::BelowRange};
    if (hz>kTriggerMaxHz*(1.+eps)) return {TriggerCounterStatus::AboveRange};
    return {TriggerCounterStatus::Valid,std::clamp(hz,kTriggerMinHz,kTriggerMaxHz)};
}

} // namespace gds1202b
