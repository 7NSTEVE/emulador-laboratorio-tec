#pragma once
// Explicit native experiment only. No new front-panel mode, persisted flag,
// SCPI command, ngspice or SPICE export path.
#include "../../lab_circuit.h"
#include <algorithm>
#include <cmath>
#include <expected>
#include <limits>
#include <string>

namespace lab::hdg3000b {

struct Out1Fsk {
    bool enabled = false;
    double rateHz = 100.;
    double hopHz = 100.;
    double keyTurn = 0.;        // [0,.5): carrier; [.5,1): hop.
    double phaseCarryTurn = 0.; // Added to the original programmed phase once.

    [[nodiscard]] bool valid() const noexcept {
        return rateHz >= .002 && rateHz <= 1.e6 && hopHz >= .1 && hopHz <= 5.e6 &&
               keyTurn >= 0. && keyTurn < 1. && phaseCarryTurn >= 0. && phaseCarryTurn < 1.;
    }

    // Pure integral in cycles from the current anchor up to t (seconds).
    // Each full key period spends half its time on each tone. The fractional
    // tail overlaps the high intervals [.5,1) and, after a wrap, [1.5,2).
    [[nodiscard]] double cycles(double carrierHz, double t) const noexcept {
        if (!(t >= 0.) || !std::isfinite(t)) return std::numeric_limits<double>::quiet_NaN();
        if (!enabled) return t * carrierHz;
        if (!valid() || !(carrierHz >= .1 && carrierHz <= 5.e6))
            return std::numeric_limits<double>::quiet_NaN();
        if (carrierHz == hopHz) return t * carrierHz;
        const double x = t * rateHz;
        const double n = std::floor(x);
        const double tail = x - n;
        const double untilHigh = std::max(0., .5 - keyTurn);
        const double untilWrap = 1. - keyTurn;
        const double high = std::max(0., std::min(tail, untilWrap) - untilHigh)
                          + std::max(0., tail - untilWrap - .5);
        const double hopSeconds = std::clamp((.5 * n + high) / rateHz, 0., t);
        return std::fma(hopHz, hopSeconds, carrierHz * (t - hopSeconds));
    }

    // For a rate change, first advance this clock with the OLD parameters.
    // No state is advanced during solver retries. Does not carry capacitor or
    // inductor states between separate bench runs.
    [[nodiscard]] std::expected<Out1Fsk,std::string>
    reanchored(double carrierHz, double seconds) const {
        if (!enabled || !valid() || !(carrierHz >= .1 && carrierHz <= 5.e6) ||
            !(seconds >= 0. && seconds <= 15.))
            return std::unexpected(std::string{"E_FSK_CLOCK"});
        Out1Fsk next = *this;
        const double phase = phaseCarryTurn + cycles(carrierHz, seconds);
        next.phaseCarryTurn = phase - std::floor(phase);
        double key = std::fma(rateHz, seconds, keyTurn);
        const double edge = .5 * std::round(2. * key);
        const double eps = 8. * std::numeric_limits<double>::epsilon() * std::max(1., key);
        if (std::abs(key - edge) <= eps) key = edge;
        next.keyTurn = key - std::floor(key);
        return next;
    }
};

// Returns untriggered t=i*dt MNA data, not a UI snapshot or a netlist.
// A disabled request uses the ordinary bench. No implicit backend fallback.
[[nodiscard]] std::expected<TransientResult,std::string>
solveOut1FskMna(const LabBenchState& state, const Out1Fsk& request = {});

} // namespace lab::hdg3000b
