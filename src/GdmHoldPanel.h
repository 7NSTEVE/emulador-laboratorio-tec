#pragma once
// GDM-834X Rev. D pp. 62, 69, 132. HOLD is a percentage of the retained
// reading, not a stability timer, range percentage or AutoHold function.
#include "GdmPeakPanel.h"
#include <algorithm>
#include <array>
#include <limits>

namespace lab {

inline bool gdmHoldMode(std::string_view mode) {
    // Temperature is only supported by the 8342.
    return gdmRecordMode(mode) && mode!="CAP";
}

inline bool gdmCanHold(const DmmState& d) {
    return gdmHoldMode(d.mode) && !d.rel && !d.minMaxActive && d.secondary.empty();
}

inline double gdmStepHoldPct(double pct, bool up) {
    // Use the four exact settings on both arrows. Repeated multiplication
    // by 0.1 can produce a value rejected by the JSON importer's whitelist.
    constexpr std::array thresholds{.01,.1,1.,10.};
    const auto it=std::find(thresholds.begin(),thresholds.end(),pct);
    const int current=it==thresholds.end() ? 2 : int(it-thresholds.begin());
    return thresholds[std::clamp(current+(up ? 1 : -1),0,3)];
}

inline bool gdmHoldChanged(double stored, double live, double pct) {
    // Use the quantized reading in SI. The manual says "exceeds", so exact
    // threshold equality (1.1 - 1.0 rounds above 0.1) must not trigger.
    const double a=std::abs(stored);
    const double limit=a*(pct/100.);
    const double roundoff=4.*std::numeric_limits<double>::epsilon()*std::max(a,std::abs(live));
    return std::abs(live-stored)>limit+roundoff;
}

inline bool gdmRetainSample(DmmReading& stored, bool ready, const DmmState& d,
                            const DmmReading& live, bool connected) {
    // Invalid, OL and missing counter readings immediately expose the live
    // indication. Reconnect starts a new comparison, not the stale HOLD.
    if (!d.hold || !gdmCanHold(d) || !gdmRecordSample(live,connected)) return false;
    if (!ready || !gdmRecordSample(stored,true) || gdmHoldChanged(stored.value,live.value,d.holdPct))
        stored=live;
    return true;
}

} // namespace lab
