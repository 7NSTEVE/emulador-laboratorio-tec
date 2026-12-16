#pragma once

#include "lab_circuit.h"

#include <algorithm>
#include <cmath>

namespace lab::physics {

// Moving-coil, centre-zero meter at the DC operating point. Its coil IS the
// existing resistive branch. No extra shunt or ideal ammeter is stamped.
// param2 stores full-scale current, not a fuse or the thermal damage limit.
inline constexpr char galvanometerSubtype[] = "GALVANOMETER";

inline bool validGalvanometer(const BenchComp& c) {
    return c.kind == "R" && c.subtype == galvanometerSubtype &&
           !c.id.empty() && !c.a.empty() && !c.b.empty() &&
           std::isfinite(c.nominal) && c.nominal >= 1e-3 &&
           std::isfinite(c.actual) && c.actual >= 1e-3 &&
           std::isfinite(c.param2) && c.param2 > 0.0;
}

struct GalvanometerDc {
    const char* status = "unavailable";
    bool readable = false;
    bool overrange = false;
    double currentA = 0.0;
    double voltageV = 0.0;
    double powerW = 0.0;
    double fraction = 0.0;
    double needle = 0.0;
};

inline GalvanometerDc readGalvanometerDc(const BenchComp& c, const Solution& dc, bool sameNet) {
    if (!validGalvanometer(c)) return {"invalid"};
    if (!c.failure.empty()) return {"failed"};
    if (c.pinADisconnected || c.pinBDisconnected || !c.lifted.empty()) return {"open"};
    if (sameNet) return {"shorted"};
    const auto i = dc.currents.find(c.id);
    if (!dc.ok || !dc.converged || i == dc.currents.end()) return {};
    // CompDiag may contain an RMS value on AC. Never turn that into a
    // positive deflection: this model reports only the signed .op current.
    const double amps = i->second;
    const double volts = amps * c.actual;
    const double watts = volts * amps;
    const double ratio = amps / c.param2;
    if (!std::isfinite(watts) || !std::isfinite(ratio)) return {};
    const bool over = std::abs(amps) > c.param2;
    return {over ? "overrange" : "ok", true, over, amps, volts, watts,
            ratio, std::clamp(ratio, -1.0, 1.0)};
}

} // namespace lab::physics
