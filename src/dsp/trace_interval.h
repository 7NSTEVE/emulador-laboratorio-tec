#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <span>

namespace lab::dsp {

enum class IntervalError { None, Record, Bounds, SampleCount, NonFinite };

struct IntervalStats {
    IntervalError error = IntervalError::Record;
    std::size_t sampleCount = 0;
    double mean = 0., rms = 0., rmsAc = 0.;
};

// Integrate the continuous piecewise-linear reconstruction on [start,end].
// Two passes about a local baseline prevent cancellation from a large offset.
inline IntervalStats sampleInterval(std::span<const double> samples,
                                    double dt, double start, double end) {
    if (samples.size()<3 || !(dt>0.) || !std::isfinite(dt)) return {};
    const auto last=samples.size()-1;
    const double duration=double(last)*dt;
    if (!std::isfinite(duration) || !std::isfinite(start) || !std::isfinite(end) ||
        !(0.<=start && start<end && end<=duration)) return {IntervalError::Bounds};
    const double s=start/dt,e=end/dt;
    const auto slack=8.*std::numeric_limits<double>::epsilon()*std::max(1.,e);
    const double firstInside=std::ceil(s-slack),lastInside=std::floor(e+slack);
    if (lastInside-firstInside<2.) return {IntervalError::SampleCount};
    const auto first=std::min(static_cast<std::size_t>(std::floor(s)),last-1);
    const auto stop=std::min(static_cast<std::size_t>(std::ceil(e)),last);
    const double base=samples[first];
    const double width=e-s;
    if (!(width>0.) || !std::isfinite(base)) return {IntervalError::NonFinite};
    const auto integrate=[&](bool centered, double mean) {
        // Neumaier summation for the signed mean; also useful for the energy.
        double sum=0., correction=0.;
        for (auto i=first;i<stop;++i) {
            const double t=static_cast<double>(i);
            const double x=std::max(s,t), y=std::min(e,t+1.);
            if (y<=x) continue;
            const double a=samples[i]-base,b=samples[i+1]-base;
            const double u=std::lerp(a,b,x-t)-mean,v=std::lerp(a,b,y-t)-mean;
            const double m=.5*u+.5*v;
            const double d=.5*v-.5*u;
            const double term=((y-x)/width)*(centered ? m*m+d*d/3. : m);
            if (!std::isfinite(term)) return std::numeric_limits<double>::quiet_NaN();
            const double next=sum+term;
            correction+= std::abs(sum)>=std::abs(term) ? (sum-next)+term : (term-next)+sum;
            sum=next;
        }
        return sum+correction;
    };
    const double shifted=integrate(false,0.);
    const double mean=base+shifted;
    const double energy=integrate(true,shifted);
    const double rmsAc=std::sqrt(energy);
    const double rms=std::hypot(mean,rmsAc);
    if (!std::isfinite(mean) || !std::isfinite(rmsAc) || !std::isfinite(rms))
        return {IntervalError::NonFinite};
    return {IntervalError::None,static_cast<std::size_t>(lastInside-firstInside+1.),mean,rms,rmsAc};
}
} // namespace lab::dsp
