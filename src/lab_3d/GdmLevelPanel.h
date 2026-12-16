#pragma once
// GDM-834X user manual, pp. 17, 63–65, 9644/670.
// Front-panel conversion from the measured DCV or ACV channel. Never
// reinterpret the reference impedance as a physical circuit load.
// The solver retains SI volts; this profile is transient panel state.
#include "engine.h"
#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <string>
#include <string_view>
#include <system_error>

namespace lab3d {

class GdmLevelPanel {
public:
    enum class View { Off, RelativeDb, AbsoluteDbm, Watts };
    static constexpr std::array<int,21> resistances{
        2,4,8,16,50,75,93,110,124,125,135,150,250,300,500,600,800,900,1000,1200,8000
    };
    static constexpr bool accepts(double ohms) {
        return std::find(resistances.begin(), resistances.end(), ohms) != resistances.end();
    }
    bool active() const { return view_ != View::Off; }
    bool relative() const { return view_ == View::RelativeDb; }
    bool showingRef() const { return relative() && showRef_; }
    int ohms() const { return resistance_; }
    View view() const { return view_; }
    const lab::DmmReading& primary() const { return primary_; }
    const lab::DmmReading& secondary() const { return secondary_; }

    void clear() {
        view_ = View::Off;
        showRef_ = false;
        firstDbm_ = 0.;
        primary_ = {};
        secondary_ = {};
    }
    bool selectOhms(double value) {
        if (!accepts(value) || relative()) return false;
        resistance_ = static_cast<int>(value);
        if (view_ == View::Watts && resistance_ >= 50) view_ = View::AbsoluteDbm;
        return true;
    }
    bool step(int direction) {
        if (!active() || relative() || !direction) return false;
        auto it = std::find(resistances.begin(), resistances.end(), resistance_);
        // End-stop policy for the educational panel; wrap not asserted.
        if (direction > 0 && it != resistances.end()-1) ++it;
        else if (direction < 0 && it != resistances.begin()) --it;
        return selectOhms(*it);
    }
    void showReference(bool yes) { showRef_ = relative() && yes; }

    bool press(bool db, std::string_view mode, const lab::DmmReading& volts, bool connected) {
        if (db && relative()) { clear(); return true; }
        if (!db && view_ == View::AbsoluteDbm && resistance_ < 50) {
            view_ = View::Watts;
        } else if (!db && (view_ == View::AbsoluteDbm || view_ == View::Watts)) {
            clear();
            return true;
        } else {
            if ((mode != "ACV" && mode != "DCV") || !valid(volts, connected) ||
                (db && std::abs(volts.value) == 0.)) return false;
            clear();
            ac_ = mode == "ACV";
            view_ = db ? View::RelativeDb : View::AbsoluteDbm;
            if (db) firstDbm_ = dbm(volts.value);
        }
        refresh(mode, volts, connected);
        return true;
    }
    void refresh(std::string_view mode, const lab::DmmReading& volts, bool connected) {
        if (!active()) return;
        if (mode != (ac_ ? "ACV" : "DCV")) { clear(); return; }
        const bool watt = view_ == View::Watts;
        primary_ = volts;
        primary_.unit = relative() ? "dB" : watt ? "W" : "dBm";
        primary_.formatted = volts.overload ? "OL" : "----";
        primary_.value = 0.;
        secondary_ = {};
        if (relative()) {
            if (showRef_) {
                secondary_.unit = "dBm";
                format(secondary_, firstDbm_);
            } else secondary_ = volts;
        } else {
            secondary_.unit = "Ω";
            secondary_.value = double(resistance_);
            secondary_.formatted = std::to_string(resistance_);
        }
        if (!valid(volts, connected) || (!watt && volts.value == 0.)) return;
        const double level = watt ? volts.value*volts.value/double(resistance_) :
                                    dbm(volts.value) - (relative() ? firstDbm_ : 0.);
        format(primary_, level);
    }

private:
    View view_ = View::Off;
    int resistance_ = 600;
    bool showRef_ = false, ac_ = false;
    double firstDbm_ = 0.;
    lab::DmmReading primary_, secondary_;

    static bool valid(const lab::DmmReading& v, bool connected) {
        return connected && !v.overload && std::isfinite(v.value) &&
            (v.unit == "V" || v.unit == "mV") && !v.formatted.empty() && v.formatted != "----" &&
            v.formatted != "OL" && v.formatted != "-----";
    }
    double dbm(double volts) const {
        return 20.*std::log10(std::abs(volts)) + 10.*std::log10(1000./double(resistance_));
    }
    static void format(lab::DmmReading& r, double value) {
        // Six positions including sign; the decimal point does not consume a slot.
        // Avoid locale-dependent formatting: the segmented panel expects a dot.
        if (std::isfinite(value)) {
            for (int places=3; places>=0; --places) {
                char buffer[40];
                const auto result=std::to_chars(buffer,buffer+sizeof buffer,
                    std::abs(value) < .0005 ? 0. : value,std::chars_format::fixed,places);
                if (result.ec != std::errc{} || result.ptr-buffer > 6+(places>0)) continue;
                r.formatted.assign(buffer,result.ptr);
                r.value=value;
                return;
            }
        }
        r.value=0.;
        r.overload=true;
        r.formatted="OL";
    }
};

} // namespace lab3d
