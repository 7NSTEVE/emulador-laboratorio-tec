#include "dsp/trace_interval.h"
#include <array>
#include <iostream>
#include <numbers>
#include <vector>

int main() {
    using lab::dsp::sampleInterval;
    using E=lab::dsp::IntervalError;
    int failures=0;
    const auto check=[&](bool ok,const char* name) {
        if (!ok) ++failures;
        std::cout << (ok ? "PASS " : "FAIL ") << name << '\n';
    };
    const auto close=[](double a,double b,double tol) { return std::abs(a-b)<=tol; };
    const std::array<double,7> ramp{0.,1.,2.,3.,4.,5.,6.};
    const auto fractional=sampleInterval(ramp,1.,.5,4.5);
    check(fractional.error==E::None && fractional.sampleCount==4 &&
          close(fractional.mean,2.5,1.e-14) && close(fractional.rms,std::sqrt(6.25+4./3.),1.e-14) &&
          close(fractional.rmsAc,std::sqrt(4./3.),1.e-14),"fractional linear ramp");
    auto offset=ramp;
    for (auto& x:offset) x+=1.e12;
    const auto huge=sampleInterval(offset,1.,.5,4.5);
    check(huge.error==E::None && huge.mean==1.e12+2.5 &&
          close(huge.rmsAc,std::sqrt(4./3.),1.e-14),"large offset leaves nonzero AC RMS");
    const double pi=std::numbers::pi;
    constexpr int steps=4096;
    std::vector<double> sine(steps+1);
    for (int i=0;i<=steps;++i) sine[i]=1.+2.*std::sin(2.*pi*i/steps);
    const auto quarter=sampleInterval(sine,1./steps,0.,.25);
    check(quarter.error==E::None && quarter.sampleCount==1025 &&
          close(quarter.mean,1.+4./pi,5.e-7) && close(quarter.rms,std::sqrt(3.+8./pi),5.e-7) &&
          close(quarter.rmsAc,std::sqrt(2.-16./(pi*pi)),5.e-7),"quarter sine with nonzero mean");
    check(sampleInterval(ramp,1.,-1.,4.).error==E::Bounds,"negative start");
    check(sampleInterval(ramp,1.,1.,6.1).error==E::Bounds,"past end");
    check(sampleInterval(ramp,1.,3.,3.).error==E::Bounds,"zero interval");
    check(sampleInterval(ramp,1.,3.,2.).error==E::Bounds,"inverted interval");
    check(sampleInterval(ramp,1.,.5,2.5).error==E::SampleCount,"too few original samples");
    offset[2]=std::numeric_limits<double>::quiet_NaN();
    check(sampleInterval(offset,1.,.5,4.5).error==E::NonFinite,"nonfinite bracketing sample");
    check(sampleInterval(ramp,0.,0.,2.).error==E::Record,"missing sample period");
    return failures ? 1 : 0;
}
