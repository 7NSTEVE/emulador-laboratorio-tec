#pragma once
// GDM-834X Rev. D pp. 62, 72-75: SHIFT + MX/MN opens MATH (MX+B, 1/X, REF%).
// Computes displayed mathematical transformations from the live SI measurement
// without modifying the circuit stamp, input impedance, or shunt resistance.
#include "GdmReferencePanel.h"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <string>

namespace lab {

class GdmMathPanel {
public:
    enum class Mode { MxPlusB, Inverse, Percent };
    enum class Stage { Idle, SelectMode, EditParam1, EditParam2, Active };

    bool open() const { return stage_ != Stage::Idle; }
    bool active() const { return stage_ == Stage::Active; }
    bool selecting() const { return stage_ == Stage::SelectMode; }
    bool editing() const { return stage_ == Stage::EditParam1 || stage_ == Stage::EditParam2; }
    Stage stage() const { return stage_; }
    Mode mode() const { return mode_; }
    double factorM() const { return m_; }
    double offsetB() const { return b_; }
    double refPercent() const { return ref_; }
    int selected() const { return index_; } // 0..4 digits, 5 decimal point
    int decimalAfter() const { return 5 - places_; }
    const DmmReading& draft() const { return draft_; }

    static bool supportedMode(std::string_view mode) {
        return gdmRecordMode(mode) || mode == "DCACV" || mode == "DCACI";
    }

    static const char* modeLabel(Mode m) {
        switch (m) {
        case Mode::MxPlusB: return "MX+B";
        case Mode::Inverse: return "1/X";
        case Mode::Percent: return "PERC";
        }
        return "MATH";
    }

    const char* auxWord() const {
        if (stage_ == Stage::SelectMode) return modeLabel(mode_);
        if (stage_ == Stage::EditParam1) return mode_ == Mode::Percent ? "REF" : "M";
        if (stage_ == Stage::EditParam2) return "B";
        if (stage_ == Stage::Active) return modeLabel(mode_);
        return "";
    }

    bool begin(const DmmState& d, const DmmReading& live, bool connected) {
        if (!supportedMode(d.mode) || d.hold || d.rel || d.minMaxActive || !d.secondary.empty())
            return false;
        if (!connected) return false;
        mode_ = Mode::MxPlusB;
        stage_ = Stage::SelectMode;
        modeName_ = d.mode;
        seed_ = live;
        return true;
    }

    void stepMode(int dir) {
        if (stage_ != Stage::SelectMode || !dir) return;
        const int cur = static_cast<int>(mode_);
        mode_ = static_cast<Mode>((cur + (dir > 0 ? 1 : 2)) % 3);
    }

    bool enter(const DmmState& d, const DmmReading& live, bool connected) {
        if (stage_ == Stage::Idle || !connected || d.mode != modeName_) return false;
        if (stage_ == Stage::SelectMode) {
            if (mode_ == Mode::Inverse) {
                stage_ = Stage::Active;
                return true;
            }
            if (mode_ == Mode::MxPlusB) {
                startNumberEdit(m_, "");
                stage_ = Stage::EditParam1;
                return true;
            }
            // Percent: seed Ref from live value if nonzero, else current ref_
            const double seedRef = (std::isfinite(live.value) && std::fabs(live.value) > 1e-12) ? live.value : ref_;
            startNumberEdit(seedRef, "");
            stage_ = Stage::EditParam1;
            return true;
        }
        if (stage_ == Stage::EditParam1) {
            const double v = draftValue();
            if (!std::isfinite(v)) return false;
            if (mode_ == Mode::MxPlusB) {
                m_ = v;
                startNumberEdit(b_, "");
                stage_ = Stage::EditParam2;
                return true;
            }
            // Percent Ref cannot be zero
            if (std::fabs(v) <= 1e-15) return false;
            ref_ = v;
            stage_ = Stage::Active;
            return true;
        }
        if (stage_ == Stage::EditParam2) {
            const double v = draftValue();
            if (!std::isfinite(v)) return false;
            b_ = v;
            stage_ = Stage::Active;
            return true;
        }
        return false;
    }

    void setDirect(const DmmState& d, Mode m, double factorM, double offsetB, double refVal) {
        mode_ = m;
        m_ = std::isfinite(factorM) ? factorM : 1.0;
        b_ = std::isfinite(offsetB) ? offsetB : 0.0;
        ref_ = (std::isfinite(refVal) && std::fabs(refVal) > 1e-15) ? refVal : 1.0;
        modeName_ = d.mode;
        stage_ = Stage::Active;
    }

    void move(int dir) {
        if (!editing() || !dir) return;
        index_ = (index_ + (dir > 0 ? 1 : 5)) % 6;
    }

    void change(int dir) {
        if (!editing() || !dir) return;
        if (index_ == 5) {
            places_ = (places_ + (dir > 0 ? 4 : 1)) % 5;
        } else {
            char& c = digits_[static_cast<std::size_t>(index_)];
            c = static_cast<char>('0' + (int(c - '0') + (dir > 0 ? 1 : 9)) % 10);
        }
        refreshDraft();
    }

    void toggleSign() {
        if (!editing()) return;
        negative_ = !negative_;
        refreshDraft();
    }

    bool compatible(const DmmState& d) const {
        return d.mode == modeName_ && !d.hold && !d.rel && !d.minMaxActive && d.secondary.empty();
    }

    DmmReading apply(const DmmState& d, const DmmReading& live, bool connected) const {
        if (stage_ == Stage::SelectMode) {
            DmmReading r = live;
            r.formatted = modeLabel(mode_);
            r.unit = "";
            return r;
        }
        if (editing()) return draft_;
        if (stage_ != Stage::Active || !connected || !compatible(d)) return live;
        if (live.overload || !std::isfinite(live.value) || live.formatted == "----" || live.formatted == "OL") {
            return live;
        }
        DmmReading out = live;
        double y = 0.0;
        if (mode_ == Mode::MxPlusB) {
            y = m_ * live.value + b_;
            out.unit = "";
        } else if (mode_ == Mode::Inverse) {
            if (std::fabs(live.value) <= 1e-15) {
                out.overload = true;
                out.value = 0.0;
                out.formatted = "OL";
                out.unit = "";
                return out;
            }
            y = 1.0 / live.value;
            out.unit = "";
        } else { // Percent
            if (std::fabs(ref_) <= 1e-15) {
                out.overload = true;
                out.value = 0.0;
                out.formatted = "OL";
                out.unit = "%";
                return out;
            }
            y = ((live.value - ref_) / ref_) * 100.0;
            out.unit = "%";
        }
        formatFiveDigits(out, y);
        return out;
    }

    void reset() {
        stage_ = Stage::Idle;
        modeName_.clear();
        index_ = 0;
        places_ = 4;
        negative_ = false;
        digits_ = "00000";
        draft_ = {};
    }

private:
    void startNumberEdit(double val, const std::string& unit) {
        if (!std::isfinite(val)) val = 0.0;
        negative_ = val < 0.0;
        const double av = std::fabs(val);
        if (av >= 10000.0) places_ = 0;
        else if (av >= 1000.0) places_ = 1;
        else if (av >= 100.0) places_ = 2;
        else if (av >= 10.0) places_ = 3;
        else places_ = 4;
        const long long scaled = std::clamp(std::llround(av * std::pow(10.0, places_)), 0LL, 99999LL);
        digits_ = std::to_string(scaled);
        if (digits_.size() < 5) digits_.insert(0, 5 - digits_.size(), '0');
        index_ = 0;
        draft_ = seed_;
        draft_.unit = unit;
        refreshDraft();
    }

    double draftValue() const {
        long long n = 0;
        for (char c : digits_) n = n * 10 + (c - '0');
        return (negative_ ? -static_cast<double>(n) : static_cast<double>(n)) / std::pow(10.0, places_);
    }

    void refreshDraft() {
        draft_.value = draftValue();
        draft_.overload = false;
        draft_.formatted = digits_;
        if (places_ > 0) draft_.formatted.insert(static_cast<std::size_t>(5 - places_), ".");
        if (negative_ && draft_.value != 0.0) draft_.formatted.insert(0, "-");
    }

    static void formatFiveDigits(DmmReading& r, double val) {
        if (!std::isfinite(val) || std::fabs(val) >= 1e6) {
            r.overload = true;
            r.value = 0.0;
            r.formatted = "OL";
            return;
        }
        const double av = std::fabs(val);
        int dec = 4;
        if (av >= 10000.0) dec = 0;
        else if (av >= 1000.0) dec = 1;
        else if (av >= 100.0) dec = 2;
        else if (av >= 10.0) dec = 3;
        char buf[48];
        const double clean = (std::fabs(val) < 0.5 * std::pow(10.0, -dec)) ? 0.0 : val;
        const auto res = std::to_chars(buf, buf + sizeof(buf), clean, std::chars_format::fixed, dec);
        if (res.ec != std::errc{}) {
            r.overload = true;
            r.value = 0.0;
            r.formatted = "OL";
            return;
        }
        r.overload = false;
        r.value = clean;
        r.formatted.assign(buf, res.ptr);
    }

    Stage stage_ = Stage::Idle;
    Mode mode_ = Mode::MxPlusB;
    double m_ = 1.0;
    double b_ = 0.0;
    double ref_ = 1.0;
    std::string modeName_;
    int index_ = 0;
    int places_ = 4;
    bool negative_ = false;
    std::string digits_ = "00000";
    DmmReading seed_{};
    DmmReading draft_{};
};

} // namespace lab
