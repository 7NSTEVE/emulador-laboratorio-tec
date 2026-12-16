#pragma once
// GDM-834X Rev. D, pp. 67–68. The number typed into REL# is not
// committed until Enter. A saved SI value never changes the input range,
// impedance or full-scale shunt selected by the live acquisition.
#include "GdmPeakPanel.h"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <string>
#include <string_view>
#include <system_error>

namespace lab {

inline double gdmUnitScale(std::string_view u) {
    if (u=="V" || u=="A" || u=="Ω" || u=="Hz" || u=="F" || u=="s") return 1.;
    if (u=="mV" || u=="mA" || u=="ms") return .001;
    if (u=="uA" || u=="uF" || u=="us") return 1.e-6;
    if (u=="nF") return 1.e-9;
    if (u=="kΩ" || u=="kHz") return 1000.;
    if (u=="MΩ") return 1.e6;
    return 0.;
}

inline bool gdmSetValue(DmmReading& r, double value) {
    const double factor=gdmUnitScale(r.unit);
    if (!(factor>0.) || !std::isfinite(value)) return false;
    const auto decimal=r.formatted.find('.');
    const int places=decimal==std::string::npos ? 0 : int(r.formatted.size()-decimal-1);
    if (places>5) return false;
    const double grid=std::pow(10.,places);
    const double shown=std::round(value/factor*grid)/grid;
    if (!std::isfinite(shown)) return false;
    char b[40];
    const auto [end,error]=std::to_chars(b,b+sizeof(b),shown==0. ? 0. : shown,
                                         std::chars_format::fixed,places);
    if (error!=std::errc{}) return false;
    const auto digits=std::count_if(b,end,[](char c){return c>='0' && c<='9';});
    if (digits>5) return false;
    r.formatted.assign(b,end);
    r.value=shown==0. ? 0. : shown*factor;
    return true;
}

// The offset is applied after the physical measurement. Negative ΔR,
// ΔC and Δt are legal differences, not illegal physical components.
// Never reinterpret a missing frequency as a real 0 Hz measurement.
inline DmmReading gdmRelativeDelta(const DmmState& d, const DmmReading& raw, bool connected) {
    if (!d.rel || !gdmRecordMode(d.mode) || !gdmRecordSample(raw,connected)) return raw;
    auto result=raw;
    const double delta=raw.value-d.relRef;
    const bool counter=d.mode=="FREQ" || d.mode=="PERIOD";
    const bool current=d.mode=="DCI" || d.mode=="ACI";
    const double maxCount=(current && raw.fullScale==10.) ? 1.20 : 1.02;
    if ((!counter && raw.fullScale>0. && std::abs(delta)>maxCount*raw.fullScale) ||
        !gdmSetValue(result,delta)) {
        result.value=0.;
        result.overload=true;
        result.formatted="OL";
    }
    return result;
}

class GdmReferencePanel {
public:
    bool editing() const { return editing_; }
    bool showing() const { return showing_; }
    int selected() const { return index_; } // [0..4] digits; 5 decimal point
    int decimalAfter() const { return 5-places_; }
    const DmmReading& ref() const { return ref_; }
    const DmmReading& draft() const { return draft_; }

    bool capture(DmmState& d, const DmmReading& raw, bool connected) {
        if (d.rel || !allowed(d,raw,connected)) return false;
        ref_=raw;
        d.rel=true;
        d.relRef=raw.value;
        editing_=showing_=false;
        return true;
    }
    bool begin(const DmmState& d, const DmmReading& live, bool connected) {
        if (editing_ || !connected || !gdmRecordMode(d.mode) || d.minMaxActive ||
            d.hold || !d.secondary.empty()) return false;
        const auto& base=d.rel ? ref_ : live;
        if (!allowed(d,base,connected)) return false;
        const auto dot=base.formatted.find('.');
        int places=dot==std::string::npos ? 0 : int(base.formatted.size()-dot-1);
        std::string digits;
        for (char c : base.formatted) {
            if (c>='0' && c<='9') digits+=c;
            else if (c!='.' && c!='-') return false;
        }
        if (digits.empty() || digits.size()>5 || places>4) return false;
        digits_=std::string(5-digits.size(),'0')+digits;
        negative_=base.value<0.;
        places_=places;
        draft_=base;
        index_=0;
        showing_=false;
        editing_=true;
        update();
        return true;
    }
    void move(int step) {
        if (editing_) index_=(index_+(step>0 ? 1 : 5))%6;
    }
    void change(int step) {
        if (!editing_ || !step) return;
        if (index_==5) places_=(places_+(step>0 ? 4 : 1))%5;
        else {
            char& c=digits_[std::size_t(index_)];
            c=char('0'+(int(c-'0')+(step>0 ? 1 : 9))%10);
        }
        update();
    }
    void toggleSign() {
        if (!editing_) return;
        negative_=!negative_;
        update();
    }
    bool commit(DmmState& d, bool connected) {
        if (!editing_ || !allowed(d,draft_,connected)) return false;
        ref_=draft_;
        d.rel=true;
        d.relRef=draft_.value;
        cancel();
        return true;
    }
    void cancel() { editing_=false; showing_=false; draft_={}; }
    void show(bool enabled) { showing_=enabled && !editing_ && !ref_.formatted.empty(); }
    void reset(DmmState& d) { *this={}; d.rel=false; d.relRef=0.; }
    // For serialized states without the original display scale, format
    // the saved SI reference on the live scale when that representation fits.
    void restore(const DmmState& d,const DmmReading& live,bool connected) {
        if (!d.rel || !ref_.formatted.empty() || !allowed(d,live,connected)) return;
        auto copy=live;
        if (gdmSetValue(copy,d.relRef)) ref_=copy;
    }
    const DmmReading& display(const DmmReading& live,bool connected) const {
        if (!connected) return live;
        if (editing_) return draft_;
        return showing_ ? ref_ : live;
    }

private:
    static bool allowed(const DmmState& d, const DmmReading& r,bool connected) {
        return !d.minMaxActive && !d.hold && d.secondary.empty() &&
               gdmRecordMode(d.mode) && gdmRecordSample(r,connected) && gdmUnitScale(r.unit)>0.;
    }
    void update() {
        int n=0;
        for (char c : digits_) n=n*10+int(c-'0');
        draft_.value=(negative_ ? -n : n)*gdmUnitScale(draft_.unit)/std::pow(10.,places_);
        draft_.formatted=digits_;
        if (places_>0) draft_.formatted.insert(std::size_t(5-places_),".");
        if (negative_ && n!=0) draft_.formatted.insert(0,"-");
    }
    bool editing_=false, showing_=false, negative_=false;
    int index_=0, places_=0;
    std::string digits_;
    DmmReading ref_, draft_;
};

} // namespace lab
