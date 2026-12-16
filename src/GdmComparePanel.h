#pragma once
// GDM-834X Rev. D pp. 62, 70-71: SHIFT + HOLD edits HIGH then LOW.
// Only the secondary readout is classified; COMP never stamps circuit nodes.
#include "GdmReferencePanel.h"
#include <limits>

namespace lab {

class GdmComparePanel {
public:
    enum class Stage { Idle, Upper, Lower, Acquiring };
    enum class Result { Invalid, Low, Pass, High };

    bool active() const { return stage_!=Stage::Idle; }
    bool editing() const { return stage_==Stage::Upper || stage_==Stage::Lower; }
    Stage stage() const { return stage_; }
    const GdmReferencePanel& editor() const { return editor_; }
    double high() const { return high_; }
    double low() const { return low_; }

    bool compatible(const DmmState& d) const {
        return d.mode==mode_ && !d.rel && !d.hold && !d.minMaxActive && d.secondary.empty();
    }

    bool begin(const DmmState& d,const DmmReading& sample,bool connected) {
        // The p.62 matrix includes CAP for COMP; the shorter p.70 list
        // omits it. Follow the matrix. TEMP requires the GDM-8342.
        if (active() || d.rel || !matchingUnit(d.mode,sample.unit) ||
            !editor_.begin(d,sample,connected)) return false;
        stage_=Stage::Upper;
        seed_=sample;
        mode_=d.mode;
        return true;
    }

    bool enter(const DmmState& d,const DmmReading& live,bool connected) {
        if (!editing() || !available(d,live,connected)) return false;
        const double value=editor_.draft().value;
        if (!std::isfinite(value)) return false;
        if (stage_==Stage::Upper) {
            // Both limits start from the same sample, even if the live
            // input autoranged between the two Enter presses.
            GdmReferencePanel next;
            if (!next.begin(d,seed_,true)) return false;
            high_=value;
            editor_=next;
            stage_=Stage::Lower;
        } else {
            if (below(high_,value)) return false;
            low_=value;
            editor_.cancel();
            stage_=Stage::Acquiring;
        }
        return true;
    }

    Result classify(const DmmState& d,const DmmReading& live,bool connected) const {
        if (stage_!=Stage::Acquiring || !available(d,live,connected)) return Result::Invalid;
        if (below(live.value,low_)) return Result::Low;
        if (below(high_,live.value)) return Result::High;
        return Result::Pass;
    }
    static const char* resultName(Result result) {
        switch (result) {
            case Result::Low: return "LOW";
            case Result::Pass: return "PASS";
            case Result::High: return "HIGH";
            default: return "----";
        }
    }
    void move(int direction) { if (editing() && direction) editor_.move(direction); }
    void change(int direction) { if (editing()) editor_.change(direction); }
    void toggleSign() { if (editing()) editor_.toggleSign(); }
    void reset() { *this={}; }

private:
    static bool matchingUnit(std::string_view mode,std::string_view unit) {
        if (mode=="DCV" || mode=="ACV") return unit=="V" || unit=="mV";
        if (mode=="DCI" || mode=="ACI") return unit=="A" || unit=="mA" || unit=="uA";
        if (mode=="OHM") return unit=="Ω" || unit=="kΩ" || unit=="MΩ";
        if (mode=="CAP") return unit=="nF" || unit=="uF" || unit=="F";
        if (mode=="FREQ") return unit=="Hz" || unit=="kHz";
        return mode=="PERIOD" && (unit=="s" || unit=="ms" || unit=="us");
    }
    bool available(const DmmState& d,const DmmReading& live,bool connected) const {
        return compatible(d) && matchingUnit(mode_,live.unit) && gdmRecordSample(live,connected);
    }
    static bool below(double a,double b) {
        // Reject a whole count outside the limit, but not differences
        // between equal endpoints computed as x*resolution and x/scale.
        const double tol=4.*std::numeric_limits<double>::epsilon()*std::max(std::abs(a),std::abs(b));
        return b-a>tol;
    }

    GdmReferencePanel editor_;
    DmmReading seed_;
    std::string mode_;
    double high_=0.,low_=0.;
    Stage stage_=Stage::Idle;
};

} // namespace lab
