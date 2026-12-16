// qa_panel_instruments_tests — Rescate nativo C++23 de aserciones QA P1 de paneles e instrumentos:
// - GW Instek GDM-8341: mismo nodo (same-net), carga 10 MOhm, REL, OHM/CONT/DIODE/ACV/FREQ, JSON HOLD/REL
// - GW Instek GPE-2323: modos Independiente/Serie/Paralelo, límite CV/CC y recuperación
// - Hantek HDG3000B: impedancia de salida 50 Ohm, convención load50 vs Hi-Z, apagado, formas de onda
// - GW Instek GDS-1202B: modo XY (elipse Lissajous RC), pendiente/fuente de trigger, AC/GND coupling, modos adquisición
// - Disipación térmica AC real (RMS, no solo DC medio)

#include "lab_circuit.h"
#include "lab_3d/GdmLevelPanel.h"
#include "GdmPeakPanel.h"
#include "GdmReferencePanel.h"
#include "GdmComparePanel.h"
#include "GdmHoldPanel.h"
#include <limits>

#include <algorithm>
#include <cmath>
#include <complex>
#include <iostream>
#include <string>
#include <sstream>
#include "HantekOutput.h"

namespace {

int gPassed = 0;
int gFailed = 0;

void check(bool cond, const std::string& msg) {
    if (cond) {
        ++gPassed;
    } else {
        ++gFailed;
        std::cerr << "[FAIL] " << msg << "\n";
    }
}

bool near(double a, double b, double tol) {
    return std::isfinite(a) && std::isfinite(b) && std::fabs(a - b) <= tol;
}

} // namespace

int main() {
    using namespace lab;

    // GDM-834X Rev D, pp. 62, 69, 132: retained SI value, not AutoHold.
    {
        check(gdmHoldMode("ACV") && gdmHoldMode("DCV") && gdmHoldMode("DCI") &&
              gdmHoldMode("ACI") && gdmHoldMode("FREQ") && gdmHoldMode("PERIOD") && gdmHoldMode("OHM"),
              "HOLD supports seven GDM-8341 basic measurement modes, including period");
        check(!gdmHoldMode("CONT") && !gdmHoldMode("DIODE") && !gdmHoldMode("CAP") && !gdmHoldMode("TEMP"),
              "HOLD rejects unsupported measurements");
        check(gdmStepHoldPct(10.,true)==10. && gdmStepHoldPct(10.,false)==1. &&
              gdmStepHoldPct(1.,false)==.1 && gdmStepHoldPct(.1,false)==.01 &&
              gdmStepHoldPct(.01,false)==.01 && gdmStepHoldPct(.01,true)==.1 &&
              gdmStepHoldPct(.1,true)==1. && gdmStepHoldPct(1.,true)==10.,
              "HOLD arrows select only the four serializable thresholds and saturate");
        for (const double pct : {.01,.1,1.,10.}) {
            const double p=pct/100.;
            check(!gdmHoldChanged(1.,1.+p,pct) && !gdmHoldChanged(1.,1.-p,pct) &&
                  !gdmHoldChanged(-1.,-1.+p,pct) && !gdmHoldChanged(-1.,-1.-p,pct),
                  "HOLD: equal positive/negative thresholds do not update");
            check(gdmHoldChanged(1.,1.+p+1.e-8,pct) && gdmHoldChanged(1.,1.-p-1.e-8,pct) &&
                  gdmHoldChanged(-1.,-1.+p+1.e-8,pct) && gdmHoldChanged(-1.,-1.-p-1.e-8,pct),
                  "HOLD: excursions beyond positive/negative thresholds update");
        }
        check(!gdmHoldChanged(0.,0.,1.) && gdmHoldChanged(0.,-1.e-9,1.) &&
              gdmHoldChanged(-.1,+.1,10.),"HOLD: true zero and sign crossing");
        DmmState d; d.hold=true; d.holdPct=10.;
        DmmReading latch;
        const auto mv=measureDmm(.49,DmmMode::DCV,.5);
        const auto v=measureDmm(.51,DmmMode::DCV,5.);
        const auto moved=measureDmm(.54,DmmMode::DCV,5.);
        check(mv.unit=="mV" && v.unit=="V" && gdmRetainSample(latch,false,d,mv,true) &&
              gdmRetainSample(latch,true,d,v,true) && latch.unit=="mV" && latch.value==mv.value,
              "490 mV to 0.51 V does not defeat a 10% hold by changing display prefix");
        check(gdmRetainSample(latch,true,d,moved,true) && latch.unit=="V" && latch.value==moved.value,
              "HOLD compares to 490 mV, not the ignored 0.51 V sample");
        const auto ol=measureDmm(12.,DmmMode::DCV,5.);
        auto bad=v; bad.value=std::numeric_limits<double>::quiet_NaN();
        check(!gdmRetainSample(latch,true,d,ol,true) && !gdmRetainSample(latch,true,d,v,false) &&
              !gdmRetainSample(latch,true,d,bad,true),
              "Overload, open probes and nonfinite input immediately invalidate held display");
        check(gdmRetainSample(latch,false,d,v,true) && latch.value==v.value,
              "A reconnected valid input reseeds the displayed value");
        d.mode="PERIOD";
        auto missing=v; missing.formatted="----"; missing.unit="s"; missing.value=0.;
        check(!gdmRetainSample(latch,true,d,missing,true),"Missing period is not zero seconds");
        auto bench=makePresetBench(5); bench.dmm.mode="PERIOD"; bench.dmm.hold=true;
        const auto out=advanceBench(bench);
        check(gdmRetainSample(latch,false,bench.dmm,out.dmmMain,out.dmmConnected) &&
              latch.value>0. && latch.value==out.dmmMain.value,"HOLD captures an actual period acquisition");
        d.secondary="ACV"; check(!gdmCanHold(d),"Dual reading reserves the secondary display");
        d.secondary.clear(); d.rel=true; check(!gdmCanHold(d),"HOLD and REL cannot share a reading");
        d.rel=false; d.minMaxActive=true; check(!gdmCanHold(d),"HOLD cannot overwrite peak mode");
        d.minMaxActive=false; d.hold=false;
        check(!gdmRetainSample(latch,true,d,mv,true),"HOLD off never masks a new sample");
    }

    // GDM-834X pp. 62, 70–71: COMP edits HIGH, LOW, then classifies
    // the actual SI reading without changing the measurement or the shunt.
    {
        using Compare=GdmComparePanel;
        using Result=Compare::Result;
        Compare cmp;
        DmmState d;
        const auto reading=measureDmm(3.5,DmmMode::DCV,5.);
        const auto overload=measureDmm(10.,DmmMode::DCV,5.);
        auto value=[&](double x) { return cmp.classify(d,measureDmm(x,DmmMode::DCV),true); };
        check(cmp.begin(d,reading,true) && cmp.stage()==Compare::Stage::Upper &&
              !d.hold && !d.rel && !d.minMaxActive,"Compare: HIGH editor is independent of HOLD/REL");
        check(value(3.5)==Result::Invalid && !cmp.begin(d,reading,true),
              "Compare: no verdict or nested editor before Enter");
        cmp.change(1);
        check(!cmp.enter(d,overload,true) && cmp.stage()==Compare::Stage::Upper,
              "Compare: invalid sample cannot commit the first limit");
        check(cmp.enter(d,measureDmm(.1,DmmMode::DCV),true) && cmp.high()==4.5 &&
              cmp.stage()==Compare::Stage::Lower && cmp.editor().draft().unit=="V" &&
              cmp.editor().draft().value==3.5,"Compare: LOW keeps original scale after autorange");
        cmp.change(1); cmp.change(1);
        check(!cmp.enter(d,reading,true) && cmp.stage()==Compare::Stage::Lower,
              "Compare: reject LOW above HIGH rather than silently exchanging limits");
        cmp.change(-1); cmp.change(-1); cmp.change(-1);
        check(!cmp.enter(d,reading,false) && cmp.editing(),"Compare: do not commit a disconnected edit");
        check(cmp.enter(d,reading,true) && cmp.low()==2.5 && !cmp.editing() && cmp.active(),
              "Compare: accept LOW and acquire");
        check(value(2.5)==Result::Pass && value(4.5)==Result::Pass && value(3.5)==Result::Pass,
              "Compare: both endpoints are within the accepted interval");
        check(value(2.4999)==Result::Low && value(4.5001)==Result::High,
              "Compare: one count outside each endpoint");
        check(value(.2)==Result::Low && value(10.)==Result::High && value(-.25)==Result::Low,
              "Compare: retain SI limits over autorange and through a sign change");
        auto invalid=reading; invalid.value=std::numeric_limits<double>::quiet_NaN();
        check(cmp.classify(d,overload,true)==Result::Invalid &&
              cmp.classify(d,reading,false)==Result::Invalid &&
              cmp.classify(d,invalid,true)==Result::Invalid &&
              cmp.classify(d,measureDmm(3.5,DmmMode::DCI),true)==Result::Invalid &&
              value(3.5)==Result::Pass,"Compare: no stale verdict on open, OL, NaN or wrong unit");
        d.mode="ACV";
        check(value(3.5)==Result::Invalid,"Compare: mode changes cannot reuse DC limits");
        cmp.reset(); d.mode="DCV";
        check(!cmp.active() && !cmp.enter(d,reading,true) && value(3.5)==Result::Invalid,
              "Compare: Exit resets both limits and classification");
        d.rel=true;
        check(!cmp.begin(d,reading,true),"Compare: REL interlock");
        d.rel=false; d.hold=true;
        check(!cmp.begin(d,reading,true),"Compare: HOLD interlock");
        d.hold=false; d.secondary="ACV";
        check(!cmp.begin(d,reading,true),"Compare: secondary readout interlock");
        d.secondary.clear(); d.minMaxActive=true;
        check(!cmp.begin(d,reading,true),"Compare: MAX/MIN interlock");
        d.minMaxActive=false;
        check(cmp.begin(d,reading,true),"Compare: start edit for decimal test");
        cmp.move(-1); cmp.change(1);
        check(cmp.editor().selected()==5 && cmp.editor().draft().value==35. &&
              cmp.enter(d,reading,true) && cmp.high()==35. && cmp.editor().selected()==0 &&
              cmp.editor().draft().value==3.5,"Compare: decimal edit affects only active limit");
        cmp.reset();
        const auto neg=measureDmm(-3.5,DmmMode::DCV);
        check(cmp.begin(d,neg,true) && cmp.enter(d,neg,true) && cmp.enter(d,neg,true) &&
              value(-3.5)==Result::Pass && value(-3.5001)==Result::Low && value(-3.4999)==Result::High,
              "Compare: equal negative endpoints and adjacent counts");
        cmp.reset(); d.mode="CAP";
        const auto cap=measureDmm(1.e-6,DmmMode::CAP);
        check(cmp.begin(d,cap,true) && cmp.enter(d,cap,true) && cmp.enter(d,cap,true) &&
              cmp.classify(d,cap,true)==Result::Pass,"Compare: capacitance per p.62 matrix");
        cmp.reset(); d.mode="FREQ";
        const auto hz=measureDmm(1000.,DmmMode::FREQ);
        check(cmp.begin(d,hz,true) && cmp.enter(d,hz,true) && cmp.enter(d,hz,true) &&
              cmp.classify(d,measureDmm(999.,DmmMode::FREQ),true)==Result::Low &&
              cmp.classify(d,measureDmm(1.,DmmMode::FREQ),true)==Result::Invalid,
              "Compare: kHz to Hz transitions and absent frequency");
        cmp.reset(); d.mode="DIODE";
        check(!cmp.begin(d,reading,true),"Compare: diode is not supported");
    }

    // GDM-834X pp. 67–68. Digit and decimal editing must not change the
    // electrical input or substitute the latest live reading for a reference.
    {
        GdmReferencePanel edit;
        DmmState d;
        auto raw=measureDmm(1.6413,DmmMode::DCV);
        auto other=measureDmm(1.2043,DmmMode::DCV);
        check(!edit.begin(d,raw,false) && !d.rel,"REL# rejects disconnected input");
        check(edit.capture(d,raw,true) && d.rel && near(d.relRef,1.6413,1.e-7) &&
              near(gdmRelativeDelta(d,other,true).value,-.4370,1.e-7),
              "REL returns the signed difference, not its magnitude");
        edit.show(true);
        check(edit.showing() && near(edit.display(other,true).value,1.6413,1.e-7) &&
              edit.display(other,false).formatted==other.formatted,"2ND recalls stored REL sample only while connected");
        check(edit.begin(d,other,true) && edit.editing() && edit.draft().formatted=="1.6413",
              "SHIFT+REL uses the stored reference rather than its difference");
        edit.move(-1);
        edit.change(1);
        check(edit.selected()==5 && edit.draft().formatted=="16.413" && near(d.relRef,1.6413,1.e-7),
              "Editing the decimal point is not an immediate commit");
        edit.cancel();
        check(!edit.editing() && d.rel && near(d.relRef,1.6413,1.e-7),
              "Exit cancels pending changes without clearing REL");
        edit.begin(d,other,true);
        edit.move(1); edit.change(-1);
        check(edit.draft().formatted=="1.5413" && !edit.commit(d,false) &&
              edit.commit(d,true) && near(d.relRef,1.5413,1.e-7) &&
              near(gdmRelativeDelta(d,other,true).value,-.3370,1.e-7),
              "Only connected Enter commits digits and preserves display precision");
        edit.reset(d);
        check(!d.rel && d.relRef==0. && !edit.showing(),"Leaving REL clears the reference");
        raw=measureDmm(-.125,DmmMode::DCV);
        check(edit.begin(d,raw,true) && edit.commit(d,true) && near(d.relRef,-.125,1.e-9) &&
              near(gdmRelativeDelta(d,measureDmm(.25,DmmMode::DCV),true).value,.375,1.e-9),
              "mV editing retains the DC sign and does not multiply SI units twice");
        edit.reset(d);
        d.mode="CAP";
        check(edit.capture(d,measureDmm(4.e-9,DmmMode::CAP),true) &&
              near(gdmRelativeDelta(d,measureDmm(3.e-9,DmmMode::CAP),true).value,-1.e-9,1.e-13),
              "Negative capacitance differences are allowed, not negative capacitances");
        edit.reset(d);
        d.mode="OHM";
        const auto resistance=measureDmm(1240.,DmmMode::OHM);
        check(edit.capture(d,resistance,true) &&
              near(gdmRelativeDelta(d,measureDmm(1100.,DmmMode::OHM),true).value,-140.,1.e-6),
              "Relative signed resistance is reported in SI across kOhm");
        edit.reset(d);
        d.mode="FREQ";
        const auto hz=measureDmm(1000.,DmmMode::FREQ);
        check(edit.capture(d,hz,true) && near(gdmRelativeDelta(d,measureDmm(999.,DmmMode::FREQ),true).value,-1.,1.e-8) &&
              gdmRelativeDelta(d,hz,true).value==0. &&
              gdmRelativeDelta(d,measureDmm(2.,DmmMode::FREQ),true).formatted=="----",
              "The counter may produce a sub-10 Hz delta, but not a 2 Hz acquisition");
        edit.reset(d);
        auto bench=makePresetBench(5);
        bench.dmm.mode="PERIOD";
        const auto captured=advanceBench(bench);
        const bool valid=edit.capture(bench.dmm,captured.dmmMain,captured.dmmConnected);
        const auto offset=advanceBench(bench);
        const auto parsed=parseBenchStateJson(benchStateToJson(bench));
        check(valid && parsed.has_value() && parsed->dmm.rel && near(parsed->dmm.relRef,.001,2.e-5) &&
              !offset.dmmMain.overload && near(offset.dmmMain.value,0.,2.e-6) &&
              offset.dmmMain.fullScale==captured.dmmMain.fullScale,
              "The counter input range stays in volts when relative time is serialized");
    }

    // GDM-834X p. 66. Preserve SI values and the unit captured on the
    // same sample. The live reading must remain available during recall.
    {
        GdmPeakPanel rec;
        DmmState mode;
        const auto volts=[](double v) { return measureDmm(v,DmmMode::DCV); };
        const auto small=volts(.25), high=volts(1.25), mid=volts(.75);
        auto sample=[&](const DmmReading& reading,bool connected=true) {
            gdmUpdateExtrema(mode,reading,connected);
            rec.observe(mode,reading,connected);
        };
        check(!rec.press(mode,small,false) && !mode.minMaxActive,
              "MX/MN rejects an open probe");
        mode.hold=true;
        check(!rec.press(mode,small,true) && !mode.minMaxActive,
              "MX/MN cannot replace HOLD");
        mode.hold=false; mode.rel=true;
        check(!rec.press(mode,small,true) && !mode.minMaxActive,
              "MX/MN cannot mix relative and absolute readings");
        mode.rel=false; mode.secondary="FREQ";
        check(!rec.press(mode,small,true) && !mode.minMaxActive,
              "MX/MN does not take over an active secondary function");
        mode.secondary.clear();
        mode.mode="DIODE";
        check(!rec.press(mode,small,true) && !mode.minMaxActive,
              "No diode extrema on this GDM profile");
        mode.mode="DCV";
        check(rec.press(mode,small,true) && mode.minMaxActive && !rec.minimum() &&
              !rec.showing() && rec.recorded(),"First MX/MN starts MAX");
        sample(high); sample(mid);
        check(near(rec.display(mid,true).value,.75,1.e-8) &&
              near(mode.minVal,.25,1.e-8) && near(mode.maxVal,1.25,1.e-8),
              "Capture extrema while continuing to show present voltage");
        rec.show(true);
        check(rec.showing() && !rec.minimum() && rec.display(mid,true).unit=="V" &&
              near(rec.display(mid,true).value,1.25,1.e-8),"2ND recalls the stored maximum");
        check(rec.press(mode,mid,true) && rec.minimum() && !rec.showing(),
              "Second MX/MN selects MIN without deleting samples");
        rec.show(true);
        check(rec.display(mid,true).unit=="mV" && rec.display(mid,true).formatted=="250.00" &&
              near(rec.display(mid,true).value,.25,1.e-8),"2ND recalls a minimum from another range");
        auto invalid=volts(0.);
        invalid.formatted="----";
        sample(invalid);
        sample(volts(-10.),false);
        sample(volts(2000.));
        check(near(mode.minVal,.25,1.e-8) && near(mode.maxVal,1.25,1.e-8) &&
              rec.display(invalid,true).formatted=="----" && rec.display(volts(2000.),true).overload,
              "Overload, open and no-count do not erase or mask recorded data");
        sample(volts(0.));
        check(mode.minVal==0. && rec.display(mid,true).value==0.,
              "A genuine zero voltage is an admissible minimum");
        sample(volts(-.125));
        check(near(mode.minVal,-.125,1.e-8) && near(rec.display(mid,true).value,-.125,1.e-8),
              "Record signed extrema, not absolute magnitudes");
        rec.reset(mode);
        check(!mode.minMaxActive && !rec.recorded() && !rec.showing() &&
              near(rec.display(mid,true).value,.75,1.e-8),"Reset returns live values");
        mode.mode="CAP";
        const auto capacitor=measureDmm(3.3e-9,DmmMode::CAP);
        check(rec.press(mode,capacitor,true) && rec.recorded() &&
              near(mode.maxVal,3.3e-9,1.e-14) && near(mode.minVal,3.3e-9,1.e-14),
              "Capacitance symbol on the p. 66 diagram is also a supported MX/MN function");
        rec.reset(mode);
        auto bench=makePresetBench(5);
        bench.dmm.mode="PERIOD";
        bench.dmm.minMaxActive=true;
        auto valid=advanceBench(bench);
        const double period=valid.dmmMain.value;
        bench.dmm.manualFullScale=50.;
        auto noCount=advanceBench(bench);
        check(near(period,.001,.00002) && noCount.dmmMain.formatted=="----" &&
              near(bench.dmm.minVal,period,1.e-12) && near(bench.dmm.maxVal,period,1.e-12),
              "Real counter sensitivity loss cannot become a false zero-second minimum");
    }

    // Panel sequence anchored to GDM-834X pp. 63–65. Keep the electrical
    // voltage in SI while the physical display is converted to dB, dBm or W.
    {
        using Level = lab3d::GdmLevelPanel;
        Level panel;
        auto volts = [](double v) { return measureDmm(v, DmmMode::DCV); };
        const auto zero = volts(0.), one = volts(1.), two = volts(2.);
        check(!panel.press(true,"DCV",zero,true) && !panel.active(),
              "No logarithmic reference from zero volts");
        check(!panel.press(true,"ACV",one,false) && !panel.press(false,"OHM",one,true),
              "A disconnected probe and resistance mode cannot start voltage levels");
        check(panel.press(true,"DCV",one,true) && panel.primary().unit=="dB" &&
              near(panel.primary().value,0.,1e-9) && panel.secondary().unit=="V",
              "SHIFT+OHM captures the first dBm; the second readout is the source");
        panel.refresh("DCV",two,true);
        check(near(panel.primary().value,6.020599913,1.e-7) && panel.primary().formatted=="6.021",
              "Doubling DCV gives 6.0206 dB, not absolute dBm");
        panel.showReference(true);
        panel.refresh("DCV",volts(-2.),true);
        check(near(panel.primary().value,6.020599913,1.e-7) &&
              panel.secondary().unit=="dBm" && near(panel.secondary().value,2.218487496,1.e-7),
              "2ND reveals the captured reference; DC polarity does not alter power");
        panel.refresh("DCV",zero,true);
        check(panel.primary().formatted=="----","Zero input is not zero dB");
        panel.refresh("DCV",two,false);
        check(panel.primary().formatted=="----","Disconnected input hides stale reading");
        auto over = two; over.overload=true;
        panel.refresh("DCV",over,true);
        check(panel.primary().formatted=="OL" && panel.primary().overload,"Preserve overload");
        check(panel.press(true,"DCV",two,true) && !panel.active() && !panel.showingRef(),
              "Repeated SHIFT+OHM exits dB and clears the reference indicator");
        check(panel.press(false,"ACV",one,true) && panel.primary().unit=="dBm" &&
              near(panel.primary().value,2.218487496,1.e-7) && panel.secondary().value==600.,
              "SHIFT+diode starts in dBm with 600-ohm default");
        bool every = !panel.selectOhms(49.) && panel.ohms()==600 && panel.selectOhms(2.);
        for (int r : {2,4,8,16,50,75,93,110,124,125,135,150,250,300,500,600,800,900,1000,1200,8000}) {
            panel.refresh("ACV",one,true);
            every = every && panel.ohms()==r && near(panel.primary().value,10.*std::log10(1000./r),1.e-7);
            panel.step(+1);
        }
        check(every && panel.ohms()==8000,"All 21 printed references and the upper stop");
        for (int i=0; i<24; ++i) panel.step(-1);
        check(panel.ohms()==2 && panel.selectOhms(50.) && panel.press(false,"ACV",one,true) &&
              !panel.active(),"At exactly 50 ohms repeat exits, without W");
        check(panel.selectOhms(16.) && panel.press(false,"DCV",two,true) &&
              panel.press(false,"DCV",two,true) && panel.primary().unit=="W" &&
              near(panel.primary().value,.25,1.e-9),"2 V into a virtual 16-ohm reference gives 0.25 W");
        panel.step(+1);
        panel.refresh("DCV",two,true);
        check(panel.ohms()==50 && panel.primary().unit=="dBm","W cannot survive a step to 50 ohms");
        panel.refresh("ACV",one,true);
        check(!panel.active(),"Do not retain a DC reference after an AC mode change");
        check(panel.selectOhms(8.) && panel.press(false,"DCV",two,true) &&
              panel.press(false,"DCV",two,true) && panel.press(false,"DCV",two,true) &&
              !panel.active(),"Low reference cycle dBm -> W -> exit");
        auto mv=volts(.25);
        check(mv.unit=="mV" && panel.selectOhms(600) && panel.press(false,"DCV",mv,true) &&
              near(panel.primary().value,10.*std::log10(.25*.25*1000./600.),1.e-7),
              "Millivolt formatting never scales the SI input twice");
        // Use actual generator RMS and a loaded DC divider, not dial settings.
        auto dcBench=makePresetBench(0);
        auto acBench=makePresetBench(5);
        const auto dc=advanceBench(dcBench), ac=advanceBench(acBench);
        const auto& vc=dc.dmmMain; const auto& va=ac.dmmMain;
        panel.clear();
        check(dc.dmmConnected && dcBench.dmm.mode=="DCV" && panel.selectOhms(2.) &&
              panel.press(false,"DCV",vc,true) &&
              near(panel.primary().inputOhms,vc.inputOhms,1.e-6) &&
              near(vc.inputOhms,1.e7,1.) && near(vc.value,4.7619,.002) &&
              near(panel.primary().value,10.*std::log10(vc.value*vc.value*500.),1.e-7),
              "DCV remains a 10 MOhm divider input at 2 virtual ohms");
        panel.clear();
        check(ac.dmmConnected && acBench.dmm.mode=="ACV" && panel.selectOhms(600.) &&
              panel.press(false,"ACV",va,true) && near(va.value,.707,.035) &&
              near(panel.primary().inputOhms,va.inputOhms,1.e-6) &&
              near(va.inputOhms,1.e6,1.) &&
              near(panel.primary().value,10.*std::log10(1000.*va.value*va.value/600.),1.e-7),
              "ACV uses sample RMS and keeps its own 1 MOhm input");
        panel.refresh("ACV",zero,true);
        check(panel.primary().formatted=="----" && !panel.primary().overload,
              "A zero logarithmic input has no finite level; not 0 dBm or overload");
        panel.clear();
        auto invalid=one;
        invalid.value=std::numeric_limits<double>::quiet_NaN();
        const bool nanRejected=!panel.press(true,"DCV",invalid,true);
        invalid.value=std::numeric_limits<double>::infinity();
        const bool infRejected=!panel.press(false,"ACV",invalid,true);
        invalid=one; invalid.unit="mA";
        check(nanRejected && infRejected && !panel.press(false,"DCV",invalid,true) &&
              !panel.press(false,"DCACV",one,true) && !panel.active(),
              "Reject non-finite, current, and mixed-mode inputs");
        check(panel.selectOhms(4.) && panel.press(false,"DCV",zero,true) &&
              panel.press(false,"DCV",zero,true) && panel.primary().unit=="W" &&
              panel.primary().value==0. && panel.primary().formatted=="0.000",
              "Zero watts is defined even though log of zero is not");
    }

    // =========================================================================
    // 1. GDM-8341: same-net, 10 MOhm loading, REL, OHM, CONT, DIODE, JSON HOLD
    // =========================================================================
    {
        // Compare the circuit node and the reported input separately. For
        // equal 1 MOhm R1/R2 and a parallel meter of r MOhm: Vi*r/(1+2*r).
        auto bench = makePresetBench(0);
        const auto original=benchStateToJson(bench);
        const auto low=solveBench(bench);
        check(low.ok && low.dmmMain.fullScale==5. && low.dmmMain.inputOhms==10.e6 &&
              near(low.nodeMidVoltage,100./21.,.0001) && original==benchStateToJson(bench),
              "DCV AUTO 5 V uses 10 MOhm in circuit without mutation");
        bench.psu.voltage=12.;
        const auto high=solveBench(bench);
        const double expected=12.*11.1/(1.+2.*11.1);
        check(high.ok && high.dmmConnected && high.dmmMain.fullScale==50. &&
              high.dmmMain.inputOhms==11.1e6 && high.dmmMain.rangeLabel=="AUTO" &&
              near(high.nodeMidVoltage,expected,.0001) && near(high.dmmRawV,expected,.0001) &&
              near(high.dmmMain.value,5.741,.0005) && bench.dmm.manualFullScale==0.,
              "DCV AUTO 50 V stamps the same 11.1 MOhm as the displayed range");
        // CV series with the two channels set to 6 V and no midpoint
        // tap: the 1 MOhm / 1 MOhm divider selects the 50 V meter range.
        // Read the numeric R card, not a human comment or formatted LCD.
        auto track=bench;
        track.psu.mode=1;
        track.psu.ch1On=track.psu.ch2On=true;
        track.psu.voltage=track.psu.ch2Voltage=6.;
        track.genPower=false;
        track.scope.probe1=track.scope.probe2="off";
        track.wires={{"W1","PSU_CH1_POS","H:0:1",0},{"W2","PSU_CH2_NEG","H:0:11",1}};
        const auto yoke=[](const LabBenchState& s,double desired) {
            const auto before=benchStateToJson(s);
            const auto solved=solveBench(s);
            std::istringstream deck(exportBenchSpiceNetlist(s));
            std::string line;
            int cards=0;
            double rin=0.;
            while (std::getline(deck,line)) {
                std::string id,a,b;
                std::istringstream row(line);
                if ((row>>id) && id=="r_dmm_rin") {
                    if (!(row>>a>>b>>rin) || a==b) return false;
                    ++cards;
                }
            }
            return cards==1 && solved.ok && solved.dc.converged && solved.dmmConnected &&
                std::abs(solved.dmmRawV)>5. && !solved.jackMismatch &&
                near(rin,desired,1.e-4) && near(rin,solved.dmmMain.inputOhms,1.e-4) &&
                before==benchStateToJson(s);
        };
        check(yoke(track,11.1e6),"Series CV export: AUTO > 5 V emits final 11.1 MOhm");
        track.dmm.manualFullScale=5.;
        check(yoke(track,10.e6),"Series CV export: 5 V overload retains 10 MOhm");
        track.dmm.manualFullScale=50.;
        check(yoke(track,11.1e6),"Series CV export: 50 V remains 11.1 MOhm");

        // Same load in AUTO and manual. Both temperatures are observations
        // of the converged operating point, not heat accumulated per retry.
        auto fixedRange=bench;
        fixedRange.dmm.manualFullScale=50.;
        const auto direct=solveBench(fixedRange);
        const auto saved=benchStateToJson(bench);
        const auto again=solveBench(bench);
        const auto sameThermal=[&](const LabBenchOutput& trial) {
            if (!trial.ok || high.compDiags.size()!=2 || trial.compDiags.size()!=2) return false;
            for (std::size_t k=0;k<2;++k) {
                const auto& a=high.compDiags[k].thermal;
                const auto& b=trial.compDiags[k].thermal;
                if (!near(a.powerW,b.powerW,1.e-10) || !near(a.tempC,b.tempC,1.e-6) ||
                    a.damaged!=b.damaged || a.hot!=b.hot) return false;
            }
            return true;
        };
        check(sameThermal(direct) && sameThermal(again) && saved==benchStateToJson(bench) &&
              direct.dmmMain.inputOhms==high.dmmMain.inputOhms &&
              near(direct.nodeMidVoltage,high.nodeMidVoltage,1.e-9),
              "AUTO retries match manual 50 V and never accumulate heat or change state");

        // Synthetic educational trip threshold halfway between the power
        // of R1 on the *discarded* 10 MOhm trial and the final 11.1 MOhm.
        // If any trial latches a fault, the branch will open incorrectly.
        auto latch=bench;
        latch.psu.voltage=32.;
        for (auto& c:latch.comps) c.actual=c.nominal=1.e5;
        const auto seriesPower=[](double r) {
            const double drop=32.*(r+.1)/(2.*r+.1);
            return drop*drop/1.e5;
        };
        const double trip=(seriesPower(10.)+seriesPower(11.1))*.5;
        latch.comps[0].ratedPowerW=trip/1.25;
        latch.dmm.minMaxActive=true;
        const auto latched=advanceBench(latch);
        check(latched.ok && latched.compDiags.size()==2 &&
              latched.compDiags[0].thermal.powerW<trip && seriesPower(10.)>trip &&
              latch.comps[0].failure.empty() && !latch.dmm.fuseOpen &&
              near(latch.dmm.minVal,latched.dmmMain.value,1.e-9) &&
              near(latch.dmm.maxVal,latched.dmmMain.value,1.e-9),
              "Discarded load trials cannot latch damage, a fuse or a false minimum");
        bench.dmm.rel=true;
        bench.dmm.relRef=high.dmmMain.value;
        const auto zero=solveBench(bench);
        check(zero.ok && zero.dmmMain.value==0. && zero.dmmMain.inputOhms==11.1e6 &&
              near(zero.nodeMidVoltage,expected,.0001) && zero.dmmMain.fullScale==50.,
              "Relative zero is not a physical zero or a new input range");
        bench.dmm.rel=false;
        std::swap(bench.dmm.probeR,bench.dmm.probeB);
        const auto negative=solveBench(bench);
        check(negative.ok && near(negative.dmmRawV,-expected,.0001) &&
              near(negative.nodeMidVoltage,expected,.0001) && negative.dmmMain.inputOhms==11.1e6,
              "Reversing DCV leads reverses the reading, not the input load");
        std::swap(bench.dmm.probeR,bench.dmm.probeB);
        bench.dmm.manualFullScale=5.;
        const auto manualOver=solveBench(bench);
        check(manualOver.ok && manualOver.dmmMain.overload && manualOver.dmmMain.inputOhms==10.e6 &&
              near(manualOver.nodeMidVoltage,120./21.,.0001),
              "DCV manual overload must not auto-advance the input resistor");
        bench.dmm.manualFullScale=500.;
        const auto manual500=solveBench(bench);
        check(manual500.ok && manual500.dmmMain.fullScale==500. && manual500.dmmMain.inputOhms==10.1e6 &&
              near(manual500.nodeMidVoltage,12.*10.1/21.2,.0001),
              "Manual 500 V retains its 10.1 MOhm load at low bench voltage");
        bench.dmm.manualFullScale=0.;
        bench.psu.voltage=.5;
        const auto returned=solveBench(bench);
        check(returned.ok && returned.dmmMain.fullScale==.5 && returned.dmmMain.inputOhms==10.e6 &&
              near(returned.nodeMidVoltage,5./21.,.0001),
              "DCV AUTO returns to 500 mV without retaining a previous range");
        bench.dmm.mode="ACV";
        const auto alternating=solveBench(bench);
        check(alternating.ok && alternating.dmmMain.inputOhms==1.e6 &&
              near(alternating.nodeMidVoltage,.5/3.,.0001),
              "ACV remains a separate 1 MOhm input even on a DC divider");

        auto st = makePresetBench(0); // 10V / 1M / 1M divider
        const auto loaded = advanceBench(st);
        check(loaded.ok && near(loaded.dmmMain.value, 4.7619, 0.002),
              "GDM-8341 10 MOhm input loads 1M/1M divider to 4.7619 V (got " + std::to_string(loaded.dmmMain.value) + ")");

        // Same-net probe placement: both leads on mid node -> 0.000 V and zero distortion
        auto sameNet = st;
        sameNet.dmm.probeB = sameNet.dmm.probeR;
        const auto snOut = advanceBench(sameNet);
        const auto zeroDcv=measureDmm(0.,DmmMode::DCV,sameNet.dmm.manualFullScale);
        check(snOut.ok && snOut.dmmConnected && !snOut.dmmMain.overload &&
              snOut.dmmMain.formatted==zeroDcv.formatted && snOut.dmmMain.unit==zeroDcv.unit &&
              !snOut.dc.currents.contains("DMM_RIN") &&
              std::fabs(snOut.dmmMain.value) < 1e-4 && near(snOut.nodeMidVoltage, 5.0, 0.01),
              "GDM-8341 same-net displays the zero count without loading divider mid node (mid=" +
                  std::to_string(snOut.nodeMidVoltage) + " V)");

        // REL offset subtraction
        auto relSt = st;
        relSt.dmm.rel = true;
        relSt.dmm.relRef = loaded.dmmMain.value;
        const auto relOut = advanceBench(relSt);
        check(relOut.ok && std::fabs(relOut.dmmMain.value) < 0.002,
              "GDM-8341 REL mode subtracts reference offset cleanly (val=" + std::to_string(relOut.dmmMain.value) + ")");

        // HOLD / REL / dbmRefOhms JSON persistence (valid GDM-8341 band 0.1%, invalid 0.5% clamps to 1.0%)
        relSt.dmm.hold = true;
        relSt.dmm.holdPct = 0.1;
        relSt.dmm.dbmRefOhms = 50.0;
        const auto parsed = parseBenchStateJson(benchStateToJson(relSt));
        check(parsed.has_value() && parsed->dmm.hold && near(parsed->dmm.holdPct, 0.1, 1e-6) &&
                  parsed->dmm.rel && near(parsed->dmm.dbmRefOhms, 50.0, 1e-6),
              "GDM-8341 HOLD/REL/dBm state survives JSON round-trip");
        relSt.dmm.holdPct = 0.5;
        const auto clamped = parseBenchStateJson(benchStateToJson(relSt));
        check(clamped.has_value() && near(clamped->dmm.holdPct, 1.0, 1e-6),
              "GDM-8341 invalid holdPct=0.5 sanitizes to standard 1.0% band");

        // OHM mode on isolated 1 kOhm resistor (PSU off)
        auto ohmSt = makePresetBench(0);
        ohmSt.psu.on = false;
        ohmSt.comps.clear();
        ohmSt.wires.clear();
        BenchComp r1;
        r1.id = "R1"; r1.kind = "R"; r1.a = "H:2:5"; r1.b = "H:2:10"; r1.nominal = r1.actual = 1000.0;
        ohmSt.comps.push_back(r1);
        ohmSt.dmm.mode = "OHM";
        ohmSt.dmm.probeR = "H:3:5";
        ohmSt.dmm.probeB = "H:3:10";
        const auto ohmOut = advanceBench(ohmSt);
        check(ohmOut.ok && !ohmOut.dmmMain.overload && near(ohmOut.dmmMain.value, 1000.0, 5.0),
              "GDM-8341 OHM measures isolated 1 kOhm resistor (got " + std::to_string(ohmOut.dmmMain.value) + ")");

        // DIODE test mode: forward (~0.5-0.75 V) vs reversed (OL)
        auto dioSt = ohmSt;
        dioSt.comps[0].id = "D1";
        dioSt.comps[0].kind = "D";
        dioSt.dmm.mode = "DIODE";
        const auto dFwd = advanceBench(dioSt);
        std::swap(dioSt.dmm.probeR, dioSt.dmm.probeB);
        const auto dRev = advanceBench(dioSt);
        check(dFwd.ok && !dFwd.dmmMain.overload && dFwd.dmmMain.value > 0.45 && dFwd.dmmMain.value < 0.85,
              "GDM-8341 DIODE forward drop realistic (" + std::to_string(dFwd.dmmMain.value) + " V)");
        check(dRev.ok && (dRev.dmmMain.overload || dRev.dmmMain.value > 1.8),
              "GDM-8341 DIODE reverse polarity reports OL/open");
    }

    // =========================================================================
    // 2. GPE-2323 Dual PSU: Independent, Series, Parallel, CV/CC limit & recovery
    // =========================================================================
    {
        check(near(PsuState::limitA(0.0), 0.01, 1e-9) && near(PsuState::limitA(99.0), 3.0, 1e-9),
              "GPE-2323 PsuState::limitA clamps safely to [0.01, 3.0] A");

        auto psuSt = makePresetBench(0);
        psuSt.comps.clear();
        psuSt.wires.clear();
        BenchComp rLoad;
        rLoad.id = "RL"; rLoad.kind = "R"; rLoad.a = "H:2:5"; rLoad.b = "H:2:10"; rLoad.nominal = rLoad.actual = 10.0;
        rLoad.ratedPowerW = 20.0;
        psuSt.comps.push_back(rLoad);
        psuSt.wires.push_back({"W1", "PSU_POS", "H:3:5", 0});
        psuSt.wires.push_back({"W2", "PSU_NEG", "H:3:10", 1});
        psuSt.dmm.probeR = "H:4:5";
        psuSt.dmm.probeB = "H:4:10";
        psuSt.dmm.mode = "DCV";
        psuSt.psu.on = true;
        psuSt.psu.voltage = 10.0;
        psuSt.psu.ilimit = 0.25; // 10 V / 10 Ohm = 1.0 A > 0.25 A => CC!

        const auto ccOut = advanceBench(psuSt);
        check(ccOut.ok && ccOut.psuCC && near(ccOut.psuIout, 0.25, 0.01) && near(ccOut.psuVout, 2.5, 0.1),
              "GPE-2323 enters CC mode at 0.25 A on 10 Ohm load (V=" + std::to_string(ccOut.psuVout) +
                  " V, I=" + std::to_string(ccOut.psuIout) + " A)");

        psuSt.psu.ilimit = 2.0; // Recover into CV
        const auto cvOut = advanceBench(psuSt);
        check(cvOut.ok && !cvOut.psuCC && near(cvOut.psuVout, 10.0, 0.15) && near(cvOut.psuIout, 1.0, 0.05),
              "GPE-2323 recovers to CV mode when I_limit raised to 2.0 A (V=" + std::to_string(cvOut.psuVout) + " V)");

        // Output off disables supply cleanly
        psuSt.psu.on = false;
        const auto offOut = advanceBench(psuSt);
        check(offOut.ok && std::fabs(offOut.psuVout) < 0.01 && std::fabs(offOut.dmmMain.value) < 0.01,
              "GPE-2323 OUTPUT OFF drops load voltage to 0 V");

        // Series tracking mode
        psuSt.psu.on = true;
        psuSt.psu.mode = 1; // Series
        psuSt.psu.voltage = 12.0;
        psuSt.psu.ch2Voltage = 12.0;
        const auto serOut = advanceBench(psuSt);
        check(serOut.ok && serOut.psuSeriesVout > 20.0,
              "GPE-2323 Series mode sums CH1 + CH2 tracking output (Vser=" + std::to_string(serOut.psuSeriesVout) + " V)");
    }

    // =========================================================================
    // 3. Hantek HDG3000B: 50 Ohm Z_out loading, load50 convention, waveforms, mute
    // =========================================================================
    {
        auto genSt = makePresetBench(10);
        genSt.comps.clear();
        genSt.wires.clear();
        using hdg3000b::Limit;
        using hdg3000b::envelope;
        for (const bool matched : {false,true}) {
            const double k = matched ? 1. : 2.;
            for (const double sign : {-1.,1.}) {
                check(envelope("sine",1e3,6.*k,sign*2.*k,matched)==Limit::inside &&
                      envelope("sine",1e3,6.*k,sign*2.01*k,matched)==Limit::outside,
                      "Hantek: Voff +/- Vpk, exact rail accepted, 10 mV beyond refused");
            }
            check(envelope("square",1e3,.001*k,0.,matched)==Limit::inside &&
                  envelope("sine",1e3,.00099*k,0.,matched)==Limit::outside &&
                  envelope("ramp",1e3,10.*k,0.,matched)==Limit::inside &&
                  envelope("sine",1e3,10.01*k,0.,matched)==Limit::outside,
                  "Hantek: matched 1 mVpp to 10 Vpp and equivalent HighZ");
        }
        check(envelope("noise",1e3,.1,0.,true)==Limit::unspecified &&
              envelope("sine",10.e6+.1,1.,0.,true)==Limit::unspecified &&
              envelope("sine",1e3,std::numeric_limits<double>::infinity(),0.,true)==Limit::outside &&
              envelope("sine",1e3,.1,std::numeric_limits<double>::quiet_NaN(),true)==Limit::outside,
              "Hantek: unsupported band is not calibrated and nonfinite values rejected");
        GenState tone;
        bool denied = !hdg3000b::allowDbm(tone);
        tone.load50 = true;
        const bool allowed = hdg3000b::allowDbm(tone);
        tone.offset = .1;
        denied = denied && !hdg3000b::allowDbm(tone);
        tone.offset = 0.;
        tone.wave = "square";
        check(denied && allowed && !hdg3000b::allowDbm(tone) &&
              near(hdg3000b::sineVppFromDbm(0.),.632455532,1e-8) &&
              near(hdg3000b::sineVppFromDbm(-6.),.316978639,1e-8),
              "Hantek: dBm as sine amplitude only for 50 ohm, zero DC");
        for (int mask=0; mask<5; ++mask) {
            auto dual = makePresetBench(5);
            dual.genPower = mask<4;
            dual.gen.on = !dual.genPower || (mask&1)!=0;
            dual.gen2.on = !dual.genPower || (mask&2)!=0;
            const auto before = benchStateToJson(dual);
            std::istringstream net(exportBenchSpiceNetlist(dual));
            std::string line;
            int v1=0,v2=0,r1=0,r2=0,rin=0,cin=0;
            bool values = true;
            while (std::getline(net,line)) {
                std::string id,a,b;
                std::istringstream row(line);
                if (!(row>>id>>a>>b)) continue;
                if (id=="v_gen_v") ++v1;
                else if (id=="v_gen2_v") ++v2;
                else if (id=="r_gen_rs" || id=="r_gen2_rs") {
                    double r = 0.;
                    values = values && (row>>r) && r==50. && a!=b;
                    if (id=="r_gen_rs") ++r1; else ++r2;
                } else if (id=="r_dmm_rin") ++rin;
                else if (id=="c_dmm_cin") ++cin;
            }
            check(values && v1==int(dual.genPower&&dual.gen.on) &&
                  v2==int(dual.genPower&&dual.gen2.on) && r1==v1 && r2==v2 &&
                  rin==1 && cin==1 && before==benchStateToJson(dual),
                  "Hantek: independent source/50-ohm cards plus ACV load, mask "+std::to_string(mask));
        }
        BenchComp r50;
        r50.id = "R50"; r50.kind = "R"; r50.a = "H:2:5"; r50.b = "H:2:10"; r50.nominal = r50.actual = 50.0;
        r50.ratedPowerW = 5.0;
        genSt.comps.push_back(r50);
        genSt.wires.push_back({"WG1", "GEN_OUT", "H:3:5", 2});
        genSt.wires.push_back({"WG2", "GEN_GND", "H:3:10", 1});
        genSt.scope.ch1On = true;
        genSt.scope.ch2On = false;
        genSt.scope.probe1 = "10x";
        genSt.scope.screenAttn1 = 10;
        genSt.scope.tip1 = "H:4:5";
        genSt.scope.gnd1 = "H:4:10";
        genSt.scope.vdiv1 = 1.0;
        genSt.scope.sdiv = 0.0005;
        genSt.gen.on = true;
        genSt.gen.wave = "sine";
        genSt.gen.freq = 1000.0;
        genSt.gen.vpp = 4.0;
        genSt.gen.load50 = false; // Hi-Z setting: 4 Vpp open -> 2.0 Vpp across 50 Ohm

        const auto hizOut = advanceBench(genSt);
        check(hizOut.ok && near(hizOut.ch1Acq.stats.vpp, 2.0, 0.15),
              "Hantek 50 Ohm source impedance divides 4 Vpp Hi-Z to 2.0 Vpp across 50 Ohm (got " +
                  std::to_string(hizOut.ch1Acq.stats.vpp) + " Vpp)");

        // The 1 ms/div viewport spans only one cycle at 100 Hz. The
        // independent counter still observes the input before cropping.
        auto shortView=genSt;
        shortView.gen.freq=100.;
        shortView.gen.offset=0.;
        shortView.scope.sdiv=.001;
        shortView.scope.trigSource=1;
        shortView.scope.trigLevel=0.;
        const auto counted=advanceBench(shortView);
        check(counted.ok && counted.triggerCounter.valid() &&
              near(counted.triggerCounter.frequencyHz,100.,.1) &&
              counted.ch1Acq.samples.size()*counted.dt<.0101,
              "F Counter counts 100 Hz before the 1 ms/div display crop");
        const auto measuredJson=benchOutputToJson(shortView,counted);
        check(measuredJson.find("\"trigger_counter_status\": \"valid\"")!=std::string::npos &&
              measuredJson.find("\"trigger_counter_hz\": null")==std::string::npos,
              "CLI scope JSON exposes a valid F Counter independent of channel statistics");
        shortView.scope.trigLevel=5.;
        check(!advanceBench(shortView).triggerCounter.valid(),
              "Above-peak trigger cannot count the configured Hantek frequency");
        shortView.scope.trigLevel=0.;
        shortView.scope.coupling1=2;
        check(!advanceBench(shortView).triggerCounter.valid(),"F Counter invalid when grounded");
        shortView.scope.coupling1=0;
        shortView.scope.ch1On=false;
        check(!advanceBench(shortView).triggerCounter.valid(),"F Counter invalid on a disabled channel");
        shortView.scope.ch1On=true;
        shortView.scope.probe1="off";
        check(!advanceBench(shortView).triggerCounter.valid(),"F Counter invalid on probe disconnect");
        shortView.scope.probe1="10x";
        shortView.gen.on=false;
        const auto lost=advanceBench(shortView);
        check(!lost.triggerCounter.valid() && lost.triggerCounter.frequencyHz==0.,
              "Generator OFF clears the count even if its frequency setting is unchanged");
        const auto lostJson=benchOutputToJson(shortView,lost);
        check(lostJson.find("\"trigger_counter_hz\": null")!=std::string::npos &&
              lostJson.find("\"trigger_counter_status\": \"unavailable\"")!=std::string::npos,
              "CLI scope JSON reports lost count as null, not zero or last frequency");

        genSt.gen.load50 = true; // 50 Ohm termination setting: 4 Vpp displayed = 4.0 Vpp across 50 Ohm!
        const auto l50Out = advanceBench(genSt);
        check(l50Out.ok && near(l50Out.ch1Acq.stats.vpp, 4.0, 0.25),
              "Hantek load50=true delivers 4.0 Vpp across 50 Ohm load (got " +
                  std::to_string(l50Out.ch1Acq.stats.vpp) + " Vpp)");

        // Waveform crest factors: square RMS > sine RMS > triangle RMS at identical Vpp
        genSt.gen.load50 = false;
        genSt.comps[0].nominal = genSt.comps[0].actual = 10000.0;
        genSt.gen.vpp = 4.0;
        genSt.gen.wave = "square";
        const double rmsSq = advanceBench(genSt).ch1Acq.stats.rms;
        genSt.gen.wave = "sine";
        const double rmsSin = advanceBench(genSt).ch1Acq.stats.rms;
        genSt.gen.wave = "triangle";
        const double rmsTri = advanceBench(genSt).ch1Acq.stats.rms;
        check(rmsSq > rmsSin + 0.3 && rmsSin > rmsTri + 0.15,
              "Hantek waveform RMS ordering exact: square(" + std::to_string(rmsSq) + ") > sine(" +
                  std::to_string(rmsSin) + ") > triangle(" + std::to_string(rmsTri) + ")");

        // Output off mutes signal
        genSt.gen.on = false;
        const auto mutedOut = advanceBench(genSt);
        check(mutedOut.ok && mutedOut.ch1Acq.stats.vpp < 0.15,
              "Hantek output OFF mutes waveform cleanly (vpp=" + std::to_string(mutedOut.ch1Acq.stats.vpp) + ")");
    }

    // =========================================================================
    // 4. GDS-1202B: XY mode Lissajous ellipse, Trigger slope/Normal, AC/GND coupling, Acq modes
    // =========================================================================
    {
        auto scSt = makePresetBench(10); // RC 10 kHz sine with ~32 deg phase shift between CH1 & CH2
        scSt.scope.xyMode = true;
        const auto xyOut = advanceBench(scSt);
        check(xyOut.ok && xyOut.xyPoints.size() >= 100,
              "GDS-1202B XY mode populates Lissajous point cloud (" + std::to_string(xyOut.xyPoints.size()) + " pts)");

        // Trigger slope Rising vs Falling check
        scSt.scope.xyMode = false;
        scSt.scope.trigSlope = 0; // Rising
        const auto riseOut = advanceBench(scSt);
        scSt.scope.trigSlope = 1; // Falling
        const auto fallOut = advanceBench(scSt);
        const bool riseOk = riseOut.ch1Acq.triggered && riseOut.ch1Acq.trigIndex + 1 < riseOut.ch1Acq.samples.size() &&
                            riseOut.ch1Acq.samples[riseOut.ch1Acq.trigIndex + 1] >= riseOut.ch1Acq.samples[riseOut.ch1Acq.trigIndex];
        const bool fallOk = fallOut.ch1Acq.triggered && fallOut.ch1Acq.trigIndex + 1 < fallOut.ch1Acq.samples.size() &&
                            fallOut.ch1Acq.samples[fallOut.ch1Acq.trigIndex + 1] <= fallOut.ch1Acq.samples[fallOut.ch1Acq.trigIndex];
        check(riseOk && fallOk, "GDS-1202B trigger slope distinguishes Rising vs Falling edge at trigIndex");

        // Normal trigger above signal peak does not falsely trigger
        auto normMiss = scSt;
        normMiss.scope.trigMode = 1; // Normal
        normMiss.scope.trigLevel = 25.0;
        const auto nmOut = advanceBench(normMiss);
        check(nmOut.ok && !nmOut.ch1Acq.triggered, "GDS-1202B Normal trigger above peak reports triggered=false");

        // AC coupling removes DC offset; GND coupling zeroes displayed trace
        auto cplSt = scSt;
        cplSt.gen.offset = 2.0;
        cplSt.scope.coupling1 = 0; // DC
        const auto dcCpl = advanceBench(cplSt);
        cplSt.scope.coupling1 = 1; // AC
        const auto acCpl = advanceBench(cplSt);
        cplSt.scope.coupling1 = 2; // GND
        const auto gndCpl = advanceBench(cplSt);
        check(dcCpl.ch1Acq.stats.mean > 1.5 && std::fabs(acCpl.ch1Acq.stats.mean) < 0.15 &&
                  gndCpl.ch1Acq.stats.vpp < 0.15 && std::fabs(gndCpl.ch1Acq.stats.mean) < 0.05,
              "GDS-1202B coupling modes: DC preserves +2V offset, AC removes offset, GND zeroes trace");

        // All 4 acquisition modes (Sample, PeakDetect, Average, HighRes) run cleanly
        bool allAcqOk = true;
        for (int m = 0; m <= 3; ++m) {
            auto aSt = scSt;
            aSt.scope.acqMode = m;
            auto ao = advanceBench(aSt);
            if (!ao.ok || ao.ch1Acq.samples.size() < 200) allAcqOk = false;
        }
        check(allAcqOk, "GDS-1202B all 4 acquisition modes (Sample/PeakDetect/Average/HighRes) acquire valid traces");
    }

    // =========================================================================
    // 5. Thermal AC RMS Dissipation QA (pure AC sine heats resistor via V_rms^2/R)
    // =========================================================================
    {
        auto thSt = makePresetBench(10);
        thSt.comps.clear();
        thSt.wires.clear();
        BenchComp rHot;
        rHot.id = "RHOT"; rHot.kind = "R"; rHot.a = "H:2:5"; rHot.b = "H:2:10";
        rHot.nominal = rHot.actual = 100.0;
        rHot.ratedPowerW = 0.25;
        thSt.comps.push_back(rHot);
        thSt.wires.push_back({"WT1", "GEN_OUT", "H:3:5", 2});
        thSt.wires.push_back({"WT2", "GEN_GND", "H:3:10", 1});
        thSt.scope.probe1 = "10x";
        thSt.scope.screenAttn1 = 10;
        thSt.scope.tip1 = "H:4:5";
        thSt.scope.gnd1 = "H:4:10";
        thSt.gen.on = true;
        thSt.gen.wave = "sine";
        thSt.gen.freq = 1000.0;
        thSt.gen.offset = 0.0; // Pure AC (0 V DC mean!)
        thSt.gen.vpp = 15.0;   // Across 50+100=150 Ohm -> V_R = 10 Vpp = 3.5355 Vrms -> P = 0.125 W!
        thSt.gen.load50 = false;

        const auto thOut = advanceBench(thSt);
        check(thOut.ok && !thOut.compDiags.empty() &&
                  near(thOut.compDiags[0].thermal.powerW, 0.125, 0.025) &&
                  thOut.compDiags[0].thermal.tempC > 40.0,
              "Thermal AC RMS dissipation computes P=" +
                  std::to_string(thOut.compDiags.empty() ? 0.0 : thOut.compDiags[0].thermal.powerW) +
                  " W (expected ~0.125 W) and T=" +
                  std::to_string(thOut.compDiags.empty() ? 0.0 : thOut.compDiags[0].thermal.tempC) + " C for 0V-DC pure AC");
    }

    // =========================================================================
    // 6. Rescued Historical QA (test_gdm_timebase.py): GDM separate timebase
    //    invariance across scope.sdiv + DCI/ACI shunt burden/autorange/OL/fuse
    // =========================================================================
    {
        const double sourceRms = 2.327;
        const double hz = 873.0;
        constexpr double kWirePairOhms = 2.0 * (0.2 * 0.053 + 0.005); // 2 bench wires
        const double vrmsAcvExpected = sourceRms / (1.0 + (50.0 + kWirePairOhms) / 1e6);
        const double vrmsDcvExpected = sourceRms / (1.0 + (50.0 + kWirePairOhms) / 1e7);

        auto buildGdmBench = [&](const std::string& mode, double sdiv, double fs,
                                 double rVal, bool hasR, bool reverse) {
            LabBenchState st = makePresetBench(5);
            st.comps.clear();
            st.wires.clear();
            const bool dc = (mode == "DCI");
            const bool isI = (mode == "DCI" || mode == "ACI");
            st.psu.on = dc; st.psu.ch1On = true; st.psu.ch2On = false;
            st.psu.voltage = 5.0; st.psu.ilimit = 2.0;
            st.gen.on = !dc; st.gen2.on = false;
            st.gen.freq = hz; st.gen.vpp = sourceRms * 2.0 * std::sqrt(2.0);
            st.gen.offset = hasR ? 0.0 : 0.7; st.gen.phaseDeg = 37.0; st.gen.wave = "sine"; st.gen.load50 = false;
            st.scope.sdiv = sdiv; st.scope.probe1 = "off"; st.scope.probe2 = "off"; st.scope.ch2On = false;
            st.wires.push_back({"W1", dc ? "PSU_CH1_POS" : "GEN_OUT", "H:0:1", 0});
            st.wires.push_back({"W2", dc ? "PSU_CH1_NEG" : "GEN_GND", "H:0:11", 1});
            if (hasR) {
                BenchComp r1;
                r1.id = "R1"; r1.kind = "R"; r1.a = "H:2:1"; r1.b = "H:0:6";
                r1.nominal = r1.actual = rVal; r1.tolPct = 0.0; r1.ratedPowerW = 50.0;
                st.comps.push_back(r1);
            }
            const std::string a = hasR ? "H:1:6" : "H:1:1";
            const std::string b = "H:1:11";
            st.dmm.mode = mode;
            st.dmm.lowJack = isI;
            st.dmm.fuseOpen = false;
            st.dmm.manualFullScale = fs;
            st.dmm.probeR = reverse ? b : a;
            st.dmm.probeB = reverse ? a : b;
            return st;
        };

        // 6a. Separate timebase invariance across scope.sdiv = 10us, 1ms, 10ms
        struct TbSpec { const char* mode; double expected; double tol; bool sub; };
        for (const auto& sp : std::vector<TbSpec>{
                {"ACV", vrmsAcvExpected, 5e-3, false},
                {"FREQ", hz, 1.0, false},
                {"DCV", vrmsDcvExpected, 5e-3, true}}) {
            double firstVal = 0.0;
            bool allMatch = true;
            std::string diag;
            for (const double sdiv : {10e-6, 1e-3, 10e-3}) {
                auto st = buildGdmBench(sp.mode, sdiv, 0.0, 0.0, false, false);
                const auto out = advanceBench(st);
                const auto& rd = sp.sub ? out.dmmSub : out.dmmMain;
                const double val = rd.value;
                diag += " " + std::to_string(val);
                if (!out.ok || !out.dmmConnected || rd.overload || std::fabs(val - sp.expected) > sp.tol) {
                    allMatch = false;
                }
                if (firstVal == 0.0) firstVal = val;
                else if (std::fabs(val - firstVal) > sp.tol) allMatch = false;
            }
            check(allMatch, std::string("GDM separate timebase invariant across scope sdiv 10us/1ms/10ms for ") +
                  sp.mode + " (exp=" + std::to_string(sp.expected) + ", got:" + diag + ")");
        }

        // 6b. DCI/ACI shunt burden + autorange + overload + jack mismatch + 500 mA fuse
        struct ShuntCase { const char* mode; double r; double fs; double stampedShunt; bool rev; bool ol; };
        const std::vector<ShuntCase> shuntCases = {
            {"DCI", 10000.0, 0.0,   1.0,   false, false},
            {"DCI", 1000.0,  0.0,   1.0,   true,  false},
            {"DCI", 500.0,   0.0,   1.0,   false, false},
            {"DCI", 1000.0,  0.05,  1.0,   false, false},
            {"DCI", 500.0,   0.005, 100.0, false, true},
            {"ACI", 1000.0,  0.0,   1.0,   false, false},
            {"ACI", 100.0,   0.0,   1.0,   false, false},
            {"ACI", 1000.0,  0.05,  1.0,   true,  false},
            {"ACI", 1000.0,  5.0,   1.0,   false, false},
            {"ACI", 100.0,   0.005, 100.0, false, true}
        };
        for (const auto& sc : shuntCases) {
            auto st = buildGdmBench(sc.mode, 1e-3, sc.fs, sc.r, true, sc.rev);
            const auto out = advanceBench(st);
            const std::string deck = exportBenchSpiceNetlist(st);
            const bool hasBurdenCard = deck.find("r_dmm_burden") != std::string::npos ||
                                       deck.find("R_DMM_BURDEN") != std::string::npos;
            const auto rt = parseBenchStateJson(benchStateToJson(st));
            bool okCase = out.ok && out.dmmConnected && (out.dmmMain.overload == sc.ol) &&
                          hasBurdenCard && rt.has_value() && near(rt->dmm.manualFullScale, sc.fs, 1e-12);
            if (!sc.ol) {
                double ref = (std::string(sc.mode) == "DCI")
                    ? (5.0 / (0.05 + kWirePairOhms + sc.r + sc.stampedShunt))
                    : (sourceRms / (50.0 + kWirePairOhms + sc.r + sc.stampedShunt));
                if (std::string(sc.mode) == "DCI" && sc.rev) ref = -ref;
                okCase = okCase && near(out.dmmMain.value, ref, std::max(5e-5, std::fabs(ref) * 0.015));
            }
            check(okCase, std::string("GDM burden/autorange ") + sc.mode + " R=" + std::to_string(int(sc.r)) +
                  " fs=" + std::to_string(sc.fs) + " stampedShunt=" + std::to_string(sc.stampedShunt) +
                  " (got=" + std::to_string(out.dmmMain.value) + " ol=" + std::to_string(out.dmmMain.overload) + ")");
        }
        // Jack mismatch (DCI with V jack) and 500 mA fuse trip (5 V / 5 Ohm > 0.5 A)
        {
            auto badJack = buildGdmBench("DCI", 1e-3, 0.0, 1000.0, true, false);
            badJack.dmm.lowJack = false;
            const auto bjOut = advanceBench(badJack);
            check(bjOut.ok && bjOut.jackMismatch && !bjOut.dmmConnected,
                  "GDM DCI on V/Ohm jack raises jackMismatch and blocks current reading");

            auto overI = buildGdmBench("DCI", 1e-3, 0.0, 5.0, true, false);
            const auto oiOut = advanceBench(overI);
            check(oiOut.ok && overI.dmm.fuseOpen,
                  "GDM 500 mA lowJack fuse trips cleanly on 5 V / 5 Ohm (> 0.5 A) overcurrent");
        }
    }

    // =========================================================================
    // 7. Rescued Historical QA (test_scope_refresh.py): Lab 8 SINGLE startup
    //    transient vs continuous RUN steady-state complex-impedance verification
    // =========================================================================
    {
        using C = std::complex<double>;
        constexpr double kPi = 3.14159265358979323846;
        constexpr double kWirePairOhms = 2.0 * (0.2 * 0.053 + 0.005);
        const C jw(0.0, 2.0 * kPi * 10000.0);
        const C yp = 1e-7 + jw * 1e-11; // 10x probe: 10 MOhm || 10 pF
        const C zc = C(1.0) / (yp + 1e-7 + C(1.0) / (0.05 + C(1.0) / (jw * 1e-8)));
        const C vin = (10.0 / std::sqrt(8.0)) / (1.0 + (50.0 + kWirePairOhms) * (yp + C(1.0) / (1000.0 + zc)));
        const C vr = vin * 1000.0 / (1000.0 + zc);
        const double targetCh1 = std::abs(vin);
        const double targetCh2 = std::abs(vin - vr);
        const double targetMath = std::abs(vr);

        auto makeLab8 = []() {
            auto st = makePresetBench(10); // Lab 8 RC 10 kHz (Rm=1k, C1=10nF)
            st.gen.vpp = 10.0;
            st.scope.probe1 = st.scope.probe2 = "10x";
            st.scope.screenAttn1 = st.scope.screenAttn2 = 10;
            st.scope.vdiv1 = st.scope.vdiv2 = st.scope.mathVdiv = 2.0;
            st.scope.sdiv = 20e-6;
            st.scope.mathMode = 1;
            st.dmm.mode = "DCV";
            st.dmm.probeR = "H:0:26";
            st.dmm.probeB = "H:4:34";
            return st;
        };

        auto stCont = makeLab8();
        stCont.scope.run = true;
        stCont.scope.singleArmed = false;
        stCont.scope.trigLevel = 0.0;
        const auto contOut = advanceBench(stCont);

        auto stSingle = makeLab8();
        stSingle.scope.run = true;
        stSingle.scope.singleArmed = true;
        stSingle.scope.trigLevel = 0.0;
        const auto singleOut = advanceBench(stSingle);

        auto stMiss = makeLab8();
        stMiss.scope.run = true;
        stMiss.scope.singleArmed = false;
        stMiss.scope.trigLevel = 15.0;
        const auto missOut = advanceBench(stMiss);

        check(contOut.ok && contOut.ch1Acq.triggered && singleOut.ok && singleOut.ch1Acq.triggered,
              "Lab 8 RUN and SINGLE both trigger cleanly on physical crossing");
        check(near(contOut.ch1Acq.stats.rms, targetCh1, targetCh1 * 0.015) &&
              near(contOut.ch2Acq.stats.rms, targetCh2, targetCh2 * 0.015) &&
              near(contOut.mathAcq.stats.rms, targetMath, targetMath * 0.015),
              "Lab 8 continuous RUN RMS matches loaded analog complex impedance within 1.5% (ch1=" +
                  std::to_string(contOut.ch1Acq.stats.rms) + "/" + std::to_string(targetCh1) +
                  " ch2=" + std::to_string(contOut.ch2Acq.stats.rms) + "/" + std::to_string(targetCh2) +
                  " math=" + std::to_string(contOut.mathAcq.stats.rms) + "/" + std::to_string(targetMath) + ")");
        check(singleOut.mathAcq.stats.rms < contOut.mathAcq.stats.rms * 0.97,
              "Lab 8 SINGLE captures uncharged capacitor startup transient (math_rms=" +
                  std::to_string(singleOut.mathAcq.stats.rms) + " < 0.97 * " +
                  std::to_string(contOut.mathAcq.stats.rms) + ")");
        check(!missOut.ch1Acq.triggered, "Lab 8 trigger level 15 V outside input range reports triggered=false");
    }

    std::cout << "[SUMMARY] qa_panel_instruments_tests: " << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
