#pragma once
// GDM-834X Rev. D, p. 66. Record the actual display reading, including its
// original unit and range. A later autorange must not rescale a saved value.
#include "lab_circuit.h"
#include <cmath>
#include <string_view>

namespace lab {

inline bool gdmRecordMode(std::string_view mode) {
    return mode=="DCV" || mode=="ACV" || mode=="DCI" || mode=="ACI" ||
           mode=="OHM" || mode=="CAP" || mode=="FREQ" || mode=="PERIOD";
}

inline bool gdmRecordSample(const DmmReading& r, bool connected) {
    // Below sensitivity the counter reports dashes with .value=0. That is
    // NOT a valid minimum; an actual 0.0000 V sample is.
    return connected && !r.overload && std::isfinite(r.value) &&
           !r.unit.empty() && r.formatted.find_first_of("0123456789") != std::string::npos;
}

inline void gdmUpdateExtrema(DmmState& d, const DmmReading& reading, bool connected) {
    if (!d.minMaxActive || !gdmRecordMode(d.mode) || !gdmRecordSample(reading,connected)) return;
    if (reading.value<d.minVal) d.minVal=reading.value;
    if (reading.value>d.maxVal) d.maxVal=reading.value;
}

class GdmPeakPanel {
public:
    bool minimum() const { return minimum_; }
    bool showing() const { return showing_; }
    bool recorded() const { return captured_; }

    // First press starts MAX, the next selects MIN without clearing either.
    // The subsequent short presses alternate; two seconds exits.
    bool press(DmmState& d, const DmmReading& reading, bool connected) {
        if (d.minMaxActive) {
            minimum_=!minimum_;
            showing_=false;
            return true;
        }
        if (!gdmRecordMode(d.mode) || d.hold || d.rel || !d.secondary.empty() ||
            !gdmRecordSample(reading,connected)) return false;
        reset(d);
        d.minMaxActive=true;
        gdmUpdateExtrema(d,reading,connected);
        observe(d,reading,connected);
        return true;
    }
    void observe(const DmmState& d, const DmmReading& r, bool connected) {
        if (!d.minMaxActive || !gdmRecordMode(d.mode)) {
            if (captured_ || showing_ || minimum_) clearPanel();
            return;
        }
        if (!gdmRecordSample(r,connected)) return;
        if (!captured_ || r.value<low_.value) low_=r;
        if (!captured_ || r.value>high_.value) high_=r;
        captured_=true;
    }
    void show(bool yes) { showing_=yes && captured_; }

    const DmmReading& display(const DmmReading& live, bool connected) const {
        // Never mask overload, an open probe or a counter without input.
        if (!showing_ || !captured_ || !gdmRecordSample(live,connected)) return live;
        return minimum_ ? low_ : high_;
    }

    void clearPanel() {
        captured_=false;
        minimum_=false;
        showing_=false;
        low_={};
        high_={};
    }
    void reset(DmmState& d) {
        clearPanel();
        d.minMaxActive=false;
        d.minVal=1e30;
        d.maxVal=-1e30;
    }

private:
    bool minimum_=false, showing_=false, captured_=false;
    DmmReading low_, high_;
};

} // namespace lab
