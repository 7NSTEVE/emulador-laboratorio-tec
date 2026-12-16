#pragma once
#include "lab_circuit.h"
#include <cmath>
#include <set>

namespace lab {
// Keep the display and file exporters on the same reference as solveBench.
// Only the literal "0" is an explicit datum. A label named "GND" is a
// separate node unless a real conductor joins it to that datum. Instrument
// returns are candidates only when wired, never just for having a probe.
inline const char* displayReference(const LabBenchState& s, const std::set<std::string>& wired) {
    if (wired.contains("0") || s.externalPinVoltages.contains("0") ||
        s.scope.tip1=="0" || s.scope.gnd1=="0" || s.scope.tip2=="0" || s.scope.gnd2=="0" ||
        s.dmm.probeR=="0" || s.dmm.probeB=="0") return "0";
    for (const auto& c : s.comps)
        if (c.a=="0" || c.b=="0" || c.c=="0" || c.d=="0" || c.e=="0") return "0";
    if (s.psu.mode==1 && wired.contains("PSU_CH2_NEG")) return "PSU_CH2_NEG";
    for (auto candidate : {"PSU_CH1_NEG","PSU_CH2_NEG","GEN_GND","ARD:GND"})
        if (wired.contains(candidate)) return candidate;
    return "0";
}

// Resolve only the topology needed to display the already calculated traces.
// Match the solver's wire ordering, reference and isolated board strips.
struct BoardNets {
    std::map<std::string,std::string> aliases;
    std::string ref = "0";
    std::string root(std::string key) const {
        while (aliases.count(key)) key = aliases.at(key);
        return key;
    }
    explicit BoardNets(const LabBenchState& s) {
        std::set<std::string> used;
        for (const auto& w : s.wires) {
            auto a = rawNetOfEndpoint(w.a), b = rawNetOfEndpoint(w.b);
            used.insert(a); used.insert(b);
            a=root(a); b=root(b);
            if (a!=b) aliases[a]=b;
        }
        ref=root(displayReference(s,used));
    }
    std::string node(const std::string& ep) const {
        auto n=root(rawNetOfEndpoint(ep));
        return n==ref ? std::string("0") : n;
    }
    // Total RMS (AC + DC) over the same sample window as the thermal model.
    double rms(const BenchComp& c, const LabBenchOutput& o) const {
        if (!o.tr.ok) return NAN;
        auto a=node(c.a), b=node(c.b);
        const auto& tr=o.tr.traces;
        if ((a!="0" && !tr.count(a)) || (b!="0" && !tr.count(b))) return NAN;
        if (a==b) return 0.;
        auto va=a=="0" ? nullptr : &tr.at(a), vb=b=="0" ? nullptr : &tr.at(b);
        const size_t n=va ? va->size() : vb->size();
        if (n<4 || (vb && vb->size()!=n)) return NAN;
        // Match solveBench's thermal integral: discard the first 10%, then
        // integrate V^2 by trapezoids over intervals, not right-end samples.
        const size_t first=n/10;
        const auto squareAt = [&](size_t j) {
            const double v=(va?(*va)[j]:0.)-(vb?(*vb)[j]:0.);
            return v*v;
        };
        double integral=0., previous=squareAt(first);
        for (size_t j=first+1; j<n; ++j) {
            const double current=squareAt(j);
            integral+=.5*(previous+current);
            previous=current;
        }
        return std::sqrt(integral/double(n-1-first));
    }
};

} // namespace lab
