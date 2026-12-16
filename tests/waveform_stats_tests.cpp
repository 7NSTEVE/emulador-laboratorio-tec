#include "engine.h"
#include <cmath>
#include <cstdio>
#include <limits>
#include <numbers>
#include <vector>

int main() {
    int checks = 0, failed = 0;
    auto near = [&](const char* name, double got, double expected, double tolerance) {
        ++checks;
        const bool pass = std::isfinite(got) && std::abs(got - expected) <= tolerance;
        if (!pass) ++failed;
        std::printf("%s %s: got %.12g, expected %.12g +/- %.3g\n",
                    pass ? "OK" : "FAIL", name, got, expected, tolerance);
    };
    // Analytic reference: rectangular duty p, 0/5 V, period 100 us.
    // The sampled step is linearly interpolated over dt, not a claim of
    // resolving a physical edge shorter than a sample interval.
    constexpr double dt = 1.e-6;
    for (int high : {1, 5, 10, 25, 50, 90, 95, 99}) {
        std::vector<double> pulse;
        for (int i = 0; i < 1000; ++i) pulse.push_back(i % 100 < high ? 5. : 0.);
        const auto st = lab::analyzeTrace(pulse, dt);
        const double p = high / 100.;
        std::printf("Pulse duty = %d%%\n", high);
        near("frequency / Hz", st.freq, 1.e4, 1.e-7);
        near("period / s", st.period, 100. * dt, 1.e-15);
        near("duty", st.duty, p, 1.e-12);
        near("10-90% / s", st.riseTime, .8 * dt, 1.e-15);
        near("90-10% / s", st.fallTime, .8 * dt, 1.e-15);
        near("mean / V", st.mean, 5. * p, 1.e-12);
        near("RMS / V", st.rms, 5. * std::sqrt(p), 1.e-11);
        near("RMS AC / V", st.rmsAc, 5. * std::sqrt(p * (1. - p)), 1.e-11);
    }
    // A partial edge must not be paired with a later, independent pulse.
    const auto rebound = lab::analyzeTrace({0., .4, .2, 0., 0., 1., .7, 1., 0., 0.}, dt);
    near("aborted rise", rebound.riseTime, .8 * dt, 1.e-15);
    near("aborted fall", rebound.fallTime, .8 * dt, 1.e-15);
    near("single pulse has no period", rebound.freq, 0., 0.);
    // Independently derived sinusoid: rise from -0.8 to +0.8 of peak.
    std::vector<double> sine;
    for (int i = 0; i < 4000; ++i)
        sine.push_back(3. + 2. * std::sin(2. * std::numbers::pi * i / 1000.));
    auto a = lab::analyzeTrace(sine, dt);
    const double rise = std::asin(.8) / (std::numbers::pi * 1000.);
    near("sine frequency", a.freq, 1000., 1.e-6);
    near("sine rise", a.riseTime, rise, 1.e-8);
    near("sine fall", a.fallTime, rise, 1.e-8);
    near("sine RMS", a.rms, std::sqrt(11.), 1.e-11);
    near("sine RMS AC", a.rmsAc, std::sqrt(2.), 1.e-11);
    const auto triangle = lab::analyzeTrace({0., 1., 2., 3., 4., 3., 2., 1., 0.}, dt);
    near("triangular ramp rise", triangle.riseTime, 3.2 * dt, 1.e-15);
    near("triangular ramp fall", triangle.fallTime, 3.2 * dt, 1.e-15);
    for (double peak : {1.e-200, 1.e200}) {
        const auto scaled = lab::analyzeTrace({-peak, peak, -peak, peak}, dt);
        near("scaled RMS / peak", scaled.rms / peak, 1., 1.e-12);
        near("scaled AC / peak", scaled.rmsAc / peak, 1., 1.e-12);
    }
    const auto dc = lab::analyzeTrace(std::vector<double>(10000, .1), dt);
    near("constant ripple", dc.rmsAc, 0., 0.);
    near("constant duty", dc.duty, 0., 0.);
    near("constant frequency", dc.freq, 0., 0.);
    const auto empty = lab::analyzeTrace({}, dt);
    near("empty record", empty.rms, 0., 0.);
    const auto invalid = lab::analyzeTrace({1., std::numeric_limits<double>::quiet_NaN(), 2.}, dt);
    near("non-finite input", invalid.rms, 0., 0.);
    near("invalid dt", lab::analyzeTrace(sine, -dt).freq, 0., 0.);
    // Through the actual ADC and 1% trim, not only the standalone statistic.
    std::vector<double> adcInput(2000, -1.);
    for (int i = 0; i < 2000; ++i) if (i % 100 < 5) adcInput[i] = 1.;
    lab::ScopeAcqConfig cfg;
    cfg.voltsPerDiv = 1.;
    cfg.noiseSigmaDiv = 0.;
    const auto adc = lab::acquireScopeChannel(adcInput, dt, cfg);
    near("5% ADC pulse, Hz", adc.stats.freq, 1.e4, 1.e-6);
    near("5% ADC rise", adc.stats.riseTime, .8 * dt, 1.e-15);
    near("5% ADC fall", adc.stats.fallTime, .8 * dt, 1.e-15);
    std::printf("Waveform statistics: %d/%d passed\n", checks - failed, checks);
    return failed ? 1 : 0;
}
