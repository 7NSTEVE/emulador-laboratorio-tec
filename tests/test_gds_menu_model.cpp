// Native C++23 unit & negative test suite for the GDS-1202B core
// (GdsSettings, GdsMeasurements36, GdsScpi, GdsMenuModel + data/gds1202b/menu_atlas.json).
#include "instruments/gds1202b/GdsMeasurements36.h"
#include "instruments/gds1202b/GdsMenuModel.h"
#include "instruments/gds1202b/GdsScpi.h"
#include "instruments/gds1202b/GdsSettings.h"

#include <cmath>
#include <filesystem>
#include <iostream>
#include <numbers>
#include <limits>
#include <string>
#include <vector>

namespace {

int g_pass = 0;
int g_fail = 0;

void check(bool cond, const std::string& label) {
    if (cond) {
        ++g_pass;
    } else {
        ++g_fail;
        std::cerr << "FAIL: " << label << "\n";
    }
}

void checkNear(double actual, double expected, double tolRel, double tolAbs, const std::string& label) {
    double err = std::abs(actual - expected);
    double limit = std::max(tolAbs, std::abs(expected) * tolRel);
    if (std::isfinite(actual) && err <= limit) {
        ++g_pass;
    } else {
        ++g_fail;
        std::cerr << "FAIL: " << label << " (actual=" << actual << ", expected=" << expected << ", limit=" << limit << ")\n";
    }
}

std::string findAtlasPath() {
    namespace fs = std::filesystem;
    for (const auto& cand : {
             fs::path("data/gds1202b/menu_atlas.json"),
             fs::path("../data/gds1202b/menu_atlas.json"),
             fs::path("../../data/gds1202b/menu_atlas.json"),
         }) {
        if (fs::exists(cand)) return cand.string();
    }
    return "";
}

} // namespace

int main() {
    using namespace gds1202b;

    // P8: different trace scales must not silently use CH1. No GUI, DLL or lab files needed.
    {
        const auto old=lab::parseBenchStateJson(R"({"scope":{"cursors_on":true,"math_mode":1}})");
        check(old && old->scope.cursorSource=="CH1" && old->scope.cursorMode=="BOTH",
              "Old state: CH1 and both cursor pairs even with Math on");
        const auto camel=lab::parseBenchStateJson(R"({"scope":{"cursorSource":"CH2"}})");
        check(camel && camel->scope.cursorSource=="CH2","Cursor import alias");
        for (const auto* invalid : {R"({"scope":{"cursor_source":3}})",
              R"({"scope":{"cursor_source":"INVALID"}})",R"({"scope":{"cursor_mode":"Z"}})",
              R"({"scope":{"cursor_source":"CH1","cursorSource":"CH2"}})",
              R"({"scope":{"math_mode":5}})",R"({"scope":{"math_mode":2.5}})",
              R"({"scope":{"math_vdiv":0}})",R"({"scope":{"cy2_div":4.01}})",
              R"({"scope":{"cy1_div":"3"}})",R"({"scope":{"vdiv2":-2}})"})
            check(!lab::parseBenchStateJson(invalid),"Reject malformed cursor or Math state");
        const auto mathDiv = lab::parseBenchStateJson(R"({"scope":{"math_mode":4}})");
        check(mathDiv && mathDiv->scope.mathMode == 4, "Math mode 4 (CH1 / CH2 division) parses cleanly");
        lab::LabBenchState st{};
        auto& sc=st.scope;
        sc.ch1On=sc.ch2On=sc.cursorsOn=true;
        sc.vdiv1=5.; sc.vdiv2=1.; sc.mathVdiv=2.;
        sc.sdiv=20e-6; sc.cx1Div=-2.; sc.cx2Div=3.;
        sc.mathMode=1; sc.cy1Div=-1.; sc.cy2Div=1.;
        lab::LabBenchOutput out{};
        out.ch1Connected=out.ch2Connected=true;
        out.ch1Acq.samples={-3.,3.}; out.ch2Acq.samples={-1.,1.};
        out.ch1Acq.dt=out.ch2Acq.dt=out.dt=1e-7;
        out.mathSamples={-2.,2.};
        for (const auto* id : {"CH1","CH2","MATH"}) {
            sc.cursorSource=id;
            lab::evaluateScopeCursors(sc,out);
            const double expected=sc.cursorSource=="CH1"?10.:(sc.cursorSource=="CH2"?2.:4.);
            check(out.cursorYValid && !out.cursorSquared && out.cursorDeltaV==expected,
                  std::string("Independent divisions: ")+id);
            checkNear(out.cursorDeltaT,100e-6,0.,1e-14,"5 div = 100 us independent of source");
            checkNear(out.cursorFreqHz,10000.,0.,1e-8,"Reciprocal = 10 kHz");
        }
        sc.cursorSource="MATH"; sc.cursorMode="VERTICAL"; sc.run=false;
        sc.mathY=.5; sc.cy1Div=3.13671875; sc.cy2Div=-2.13671875;
        lab::evaluateScopeCursors(sc,out);
        check(out.cursorDeltaV==-10.546875 && out.cursorYValid && !out.cursorTimeValid,
              "P8A: preserve sign with translated trace and no H pair");
        const auto saved=lab::parseBenchStateJson(lab::benchStateToJson(st));
        check(saved && saved->scope.cursorSource=="MATH" && saved->scope.cursorMode=="VERTICAL" &&
              saved->scope.cy1Div==sc.cy1Div && saved->scope.mathY==.5,"Cursor state roundtrip");
        sc.mathMode=2; sc.mathVdiv=10.; sc.mathY=-.5;
        sc.cy1Div=-1.44140625; sc.cy2Div=.44140625;
        lab::evaluateScopeCursors(sc,out);
        check(out.cursorDeltaV==18.828125,"P8B sum does not use CH1 scale");
        sc.mathMode=3; sc.cy1Div=-1.; sc.cy2Div=1.;
        out.mathSamples={3.,3.};
        lab::evaluateScopeCursors(sc,out);
        const auto payload=lab::benchOutputToJson(st,out);
        check(out.cursorSquared && out.cursorDeltaY==20. && out.cursorDeltaV==0. &&
              payload.find("\"cursor_unit\": \"V2\"")!=std::string::npos &&
              payload.find("\"cursor_dv\": null")!=std::string::npos,"Product is not volts");
        check(lab::scopeOutputToCsv(st,out).find(",math_V2\n")!=std::string::npos,
              "Voltage-only consumers can reject CSV products");
        sc.mathMode=0;
        lab::evaluateScopeMath(sc,out);
        check(!out.cursorYValid && !out.cursorSquared && out.cursorStatus=="math_off" &&
              out.mathSamples.empty() && out.mathAcq.samples.empty(),"STOP Math OFF clears stale readout");
        sc.mathMode=1; sc.cursorSource="CH2"; sc.cursorMode="BOTH"; sc.cx1Div=sc.cx2Div;
        lab::evaluateScopeCursors(sc,out);
        check(out.cursorTimeValid && !out.cursorFreqValid,"Coincident lines are not zero Hz");
        sc.ch2CurrentProbe=true;
        lab::evaluateScopeCursors(sc,out);
        check(!out.cursorYValid && out.cursorStatus=="unsupported_probe_unit","Do not label amperes as volts");
        sc.ch2CurrentProbe=false; sc.ch2On=false;
        lab::evaluateScopeCursors(sc,out);
        check(out.cursorStatus=="channel_off" && !out.cursorYValid,"Hidden source has no voltage");
        sc.ch2On=true; out.ch2Connected=false;
        lab::evaluateScopeCursors(sc,out);
        check(out.cursorStatus=="no_trace" && !out.cursorYValid,"Disconnected CH2 cannot fall back to CH1");
        sc.xyMode=true;
        check(!lab::cursorAxis(sc),"Reject XY units");
        sc.xyMode=false; sc.fftOn=true;
        check(!lab::cursorAxis(sc),"Reject FFT units");
        sc.fftOn=false; sc.vdiv2=std::numeric_limits<double>::infinity();
        check(!lab::cursorAxis(sc),"Reject non-finite scale");
    }
    {
        GdsSettings settings;
        settings.ch[0].scale=5.; settings.ch[1].scale=1.;
        settings.ch[1].display=true; settings.math.display=true;
        settings.math.dualOperator="MINUS"; settings.math.dualScale=2.;
        settings.math.dualPosition=1.; // +0.5 divisions
        const std::vector<double> samples={-1.,1.};
        GdsScpi scpi(settings,[&]() {
            ScpiTraceView tv;
            tv.ch1=samples; tv.ch2=samples; tv.math=samples;
            tv.dt1=tv.dt2=tv.dtMath=1e-7;
            return tv;
        });
        auto run=[&](const char* str){return scpi.execute(str);};
        auto eq=[&](const char* str,double value) {
            auto r=run(str); return r.ok && !r.reply.empty() && std::stod(r.reply)==value;
        };
        settings.timebase.scale=20.e-6;
        check(!run(":CURS:HDEL?").ok && run(":CURS:MOD H").ok &&
              run(":CURS:H1P -40us").ok && run(":CURSor:H2Position 0.045 ms").ok &&
              eq(":CURS:H1P?",-40.e-6) && eq(":CURS:H2P?",45.e-6) &&
              eq(":CURSor:HDELta?",85.e-6) && !run(":CURS:VDEL?").ok,
              "Horizontal pair: seconds, dimensions and visibility");
        check(!run(":CURS:H1P 3V").ok && !run(":CURS:H2P 1e-6junk").ok &&
              !run(":CURS:H1P nan").ok && !run(":CURS:H1P 0x1us").ok && !run(":CURS:H2P 101us").ok &&
              eq(":CURS:HDEL?",85.e-6),"No bad H cursor command may move either line");
        settings.ch[1].display=false;
        check(run(":CURS:SOUR CH2").ok && !run(":CURS:HDEL?").ok &&
              run(":CURS:SOUR CH1").ok && eq(":CURS:HDEL?",85.e-6),
              "Horizontal cursors cannot reuse a hidden trace");
        settings.ch[1].display=true;
        settings.timebase.scale=std::numeric_limits<double>::infinity();
        check(!run(":CURS:H1P 0").ok && !run(":CURS:H2P?").ok && !run(":CURS:HDEL?").ok,
              "Invalid timebase cannot set or report a time");
        settings.timebase.scale=20.e-6;
        check(run(":CURS:H1P 100000ns").ok && run(":CURS:H2P -0.0001").ok &&
              eq(":CURS:HDEL?",-2.e-4) && run(":CURS:H1P -100us").ok &&
              eq(":CURS:HDEL?",0.) && run(":CURS:MOD V").ok && !run(":CURS:HDEL?").ok,
              "Signed endpoints, coincidence and vertical-only mode");
        check(run(":CURS:MOD V").ok && run(":CURS:SOUR MATH").ok &&
              run(":CURS:V1P -2").ok && run(":CURS:V2P 2").ok &&
              settings.cursor.v1Div==-.5 && settings.cursor.v2Div==1.5 &&
              eq(":CURS:VDEL?",4.) && eq(":CURS:V1P?",-2.) && eq(":CURS:V2P?",2.),
              "SCPI uses Math scale and offset in both directions");
        check(run("*LRN?").reply.find(";V1Position -2.000E+00;V2Position 2.000E+00;")!=std::string::npos,
              "LRN follows selected source and zero");
        lab::ScopeState adapted{};
        settings.applyToScopeState(adapted);
        GdsSettings back; back.syncFromScopeState(adapted);
        check(adapted.cursorSource=="MATH" && back.cursor.source=="MATH" &&
              back.cursor.mode=="VERTICAL" && back.cursor.hasV && !back.cursor.hasH,
              "Bidirectional adapter preserves source and axes");
        check(run(":CURS:SOUR CH2").ok && eq(":CURS:V1P?",-.5) &&
              eq(":CURS:V2P?",1.5) && eq(":CURS:VDEL?",2.),"CH2 endpoint difference equals VDEL");
        check(!run(":CURS:SOUR EXT").ok && settings.cursor.source=="CH2" &&
              !run(":CURS:V1P 7").ok && !run(":CURS:V1P 2Hz").ok &&
              settings.cursor.v1Div==-.5,"Invalid changes preserve selection and position");
        settings.math.dualOperator="MUL";
        check(run(":CURS:SOUR MATH").ok && !run(":CURS:V1P 2V").ok &&
              run(":CURS:V1P -2V2").ok && eq(":CURS:VDEL?",4.),"Squared units only for product");
        settings.math.display=false;
        check(run(":CURS:MOD HV").ok && !run(":CURS:VDEL?").ok &&
              !run(":CURS:HDEL?").ok,"Math OFF is not CH1");
        settings.math.display=true; scpi.setTraceProvider({});
        check(!run(":CURS:VDEL?").ok && !run(":CURS:HDEL?").ok,"No trace is not zero");
    }

    // 1. GdsSettings defaults & GDS-1202B hardware constraints
    {
        GdsSettings s;
        check(s.model == "GDS-1202B", "model is GDS-1202B");
        check(s.ch[0].display && !s.ch[1].display, "default CH1 ON, CH2 OFF");
        checkNear(s.ch[0].scale, 0.1, 1e-9, 1e-12, "default CH1 scale 100mV/div");
        checkNear(s.timebase.scale, 1e-5, 1e-9, 1e-12, "default timebase 10us/div");
        check(s.isExtTriggerAllowed(), "EXT allowed when only CH1 is ON");
        s.ch[1].display = true;
        check(!s.isExtTriggerAllowed(), "EXT disallowed when CH1 and CH2 are both ON (Manual p.241)");
        s.trigger.source = "EXT";
        auto warn = s.enforceConstraints();
        check(!warn.empty() && s.trigger.source == "CH1", "enforceConstraints reverts EXT to CH1 when CH1+CH2 ON");

        // Adapter round-trip with lab::ScopeState
        lab::ScopeState sc{};
        s.applyToScopeState(sc);
        check(sc.ch1On && sc.ch2On, "applyToScopeState preserves ch1/ch2");
        checkNear(sc.vdiv1, 0.1, 1e-9, 1e-12, "applyToScopeState vdiv1");
        GdsSettings s2;
        s2.syncFromScopeState(sc);
        check(s2.ch[0].display && s2.ch[1].display, "syncFromScopeState round-trip ch1/ch2");
    }

    // 2. Native GdsScpi short & long grammar + *IDN? + *LRN? + negative tests
    {
        GdsMenuModel model;
        auto rIdn = model.executeScpi("*IDN?");
        check(rIdn.ok && rIdn.reply.find("GW,GDS-1202B") == 0, "*IDN? returns GW,GDS-1202B identity");

        auto rLrn = model.executeScpi("*LRN?");
        check(rLrn.ok && rLrn.reply.size() > 2000, "*LRN? emits full setup string");
        check(rLrn.reply.find(":CHANnel CH1:DISPlay ON;") != std::string::npos, "*LRN? contains CH1 block");
        check(rLrn.reply.find(":CHANnel CH2:DISPlay OFF;") != std::string::npos, "*LRN? contains CH2 block");
        check(rLrn.reply.find(":CHANnel CH3:") == std::string::npos, "*LRN? omits CH3 on 2-ch GDS-1202B");
        check(rLrn.reply.find(":ACQuire:MODe SAMPE;") != std::string::npos, "*LRN? matches firmware SAMPE spelling");

        // Short & long forms
        check(model.executeScpi(":CHAN1:SCAL 2.0").ok, "short :CHAN1:SCAL write");
        check(model.executeScpi(":CHANNEL1:SCALE?").reply == "2.000E+00", "long :CHANNEL1:SCALE? read");
        check(model.executeScpi(":CHAN1:COUP AC").ok && model.executeScpi(":CHAN1:COUP?").reply == "AC", "CH1 coupling AC");
        check(model.executeScpi(":CHAN1:BWL 100MHz").ok && model.executeScpi(":CHAN1:BWL?").reply == "1.000E+08", "CH1 BWLimit 100MHz -> 1.000E+08 (verified live V1.32)");
        check(model.executeScpi(":TIM:SCAL 5e-9").ok && model.settings().timebase.scale == 5e-9, "5ns/div timebase supported");
        check(model.executeScpi(":ACQ:MOD?").reply == "SAMPLE", ":ACQ:MOD? returns SAMPLE");

        // *SAV / *RCL / *RST
        check(model.executeScpi("*SAV 1").ok, "*SAV 1");
        check(model.executeScpi("*RST").ok && model.executeScpi(":CHAN1:SCAL?").reply == "1.000E-01", "*RST resets CH1 scale");
        check(model.executeScpi("*RCL 1").ok && model.executeScpi(":CHAN1:SCAL?").reply == "2.000E+00", "*RCL 1 restores saved setup");

        // Negative SCPI tests
        check(!model.executeScpi(":CHAN3:DISP ON").ok, "negative: CH3 rejected on GDS-1202B");
        check(!model.executeScpi(":CHAN4:SCAL 1.0").ok, "negative: CH4 rejected on GDS-1202B");
        check(!model.executeScpi(":CHAN1:BWL 200MHz").ok, "negative: 200MHz BWLimit rejected on 200MHz GDS-1202B");
        model.executeScpi(":CHAN1:DISP ON;:CHAN2:DISP ON");
        check(!model.executeScpi(":TRIG:SOUR EXT").ok, "negative: EXT trigger rejected when CH1 & CH2 both ON");
        check(!model.executeScpi(":BOGUS:CMD 123").ok, "negative: unknown SCPI command returns error");
        check(model.executeScpi("*ESR?").reply != "0", "negative: *ESR? sets command error bit");
    }

    {
        GdsMenuModel model;
        auto& settings=model.settings();
        auto run=[&](std::string_view cmd){return model.executeScpi(cmd);};
        settings.ch[1].display=true;
        settings.math.display=true;
        settings.math.dualOperator="MUL";
        constexpr double dt=1.e-5;
        std::vector<double> wave(128);
        for (std::size_t i=0;i<wave.size();++i) wave[i]=(i%8<4) ? 1. : 0.;
        // Deliberately keep the same provider alive across OFF/FFT.
        ScpiTraceView view{wave,dt,wave,dt,wave,dt};
        model.setTraceProvider([&]{return view;});
        check(run(":MEAS:SOUR1 MATH").ok && run(":MEAS:PK2PK?").reply=="1.000E+00" &&
              run(":MATH:DISP OFF").ok && run(":MEAS:PK2PK?").reply=="?" &&
              run(":MATH:DISP ON").ok && run(":MATH:TYP FFT").ok && run(":MEAS:PK2PK?").reply=="?",
              "Math OFF and FFT never return a stale product as a measurement");
    }

    // F Counter watches the ungated trigger source, never Measure's source.
    {
        using Status=TriggerCounterStatus;
        constexpr double dt=1.e-5;
        std::vector<double> a(3000),b(a.size());
        for (std::size_t i=0;i<a.size();++i) {
            a[i]=std::sin(2.*std::numbers::pi*(double(i)-.25)/1000.);
            b[i]=(i%100>=20 && i%100<80) ? 1. : -1.;
        }
        GdsMenuModel model;
        auto& s=model.settings();
        auto run=[&](std::string_view cmd){ return model.executeScpi(cmd); };
        auto query=[&](){ return run(":TRIG:FREQ?").reply; };
        check(query()=="infmHz","F Counter has no frequency before first acquisition");
        ScpiTraceView view{a,dt,b,dt,{},0.};
        model.setTraceProvider([&]{ return view; });
        check(run(":CHAN2:DISP ON").ok && run(":MEAS:SOUR1 CH2").ok &&
              run(":TRIG:SOUR CH1").ok,"Separate Measurement and F Counter sources");
        check(query()=="1.00000E+02" && run(":TRIGger:FREQuency?").reply==query() &&
              std::abs(std::stod(run(":MEASure:FREQuency?").reply)-1000.)<1.,
              "Trigger counts 100 Hz on CH1 while Measure counts 1 kHz on CH2");
        check(run("*LRN?").reply.find(":TRIGger:FREQuency "+query()+";")!=std::string::npos,
              "LRN and trigger frequency share the same live observation");
        check(!run(":TRIG:FREQ 500").ok && query()=="1.00000E+02","A command cannot overwrite the counter");
        s.cursor.mode="H"; s.cursor.h1Div=0.; s.cursor.h2Div=.02; s.measure.gating="CURSORS";
        check(query()=="1.00000E+02","Measure cursor gate cannot clip F Counter");
        check(run(":TRIG:EDGE:SLOP FALL").ok && query()=="1.00000E+02" &&
              run(":TRIG:EDGE:SLOP EITHER").ok && query()=="1.00000E+02",
              "Falling and either slopes count full cycles, not twice the frequency");
        check(run(":TRIG:SOUR CH2").ok && query()=="1.00000E+03" &&
              run(":TRIG:LEV 3").ok && query()=="infmHz","Source follows CH2 and unreachable trigger has no reading");
        check(run(":TRIG:LEV 0").ok && run(":CHAN2:COUP GND").ok &&
              query()=="infmHz","Grounded channel cannot report residual frequency");
        check(run(":CHAN2:COUP DC").ok && run(":CHAN2:DISP OFF").ok &&
              query()=="infmHz","Disabled channel cannot report residual frequency");
        check(run(":TRIG:SOUR EXT").ok && query()=="infmHz" &&
              run(":TRIG:SOUR LINE").ok && query()=="infmHz","No CH1 substitution for unobserved trigger sources");
        lab::ScopeState scope;
        s.applyToScopeState(scope);
        s.syncFromScopeState(scope);
        check(s.trigger.source=="LINE" && query()=="infmHz","Scope sync does not replace LINE with CH1");
        check(run(":TRIG:SOUR CH1").ok && run("*SAV 1").ok,"Save trigger settings");
        view.ch1=std::span<const double>(a).first(700);
        check(run("*RCL 1").ok && query()=="infmHz","Setup recall cannot restore stale frequency from a previous acquisition");
        view.triggerCounter=countTriggerEdges(a,dt,0.,false);
        check(query()=="1.00000E+02" && formatTriggerCounter(model.scpi().triggerCounter())=="100.000 Hz",
              "Pre-window F Counter survives a short display waveform");
        view.ch1=a;
        view.triggerCounter=TriggerCounterReading{};
        check(query()=="infmHz" && formatTriggerCounter(model.scpi().triggerCounter())=="--",
              "Explicit loss of the live input overrides a valid frozen waveform");
        view.triggerCounter=TriggerCounterReading{Status::Valid,std::numeric_limits<double>::infinity()};
        check(query()=="infmHz","Malformed non-finite counter cannot reach SCPI");
        view.triggerCounter.reset();
        view.dt1=0.;
        check(query()=="infmHz","Invalid sample spacing is not a frequency");
        view.dt1=dt;
        a.back()=std::numeric_limits<double>::quiet_NaN();
        check(query()=="infmHz","An invalid sample after valid edges still rejects the acquisition");

        // 10 samples per period: an exact ratio makes endpoint tests deterministic.
        std::vector<double> square(35);
        for (std::size_t i=0;i<square.size();++i) square[i]=i%10<5 ? -1. : 1.;
        auto count=[&](double hz){ return countTriggerEdges(square,.1/hz,0.,false); };
        check(count(2.).valid() && count(2.e8).valid() &&
              formatTriggerCounter(count(2.))=="2.00000 Hz" && formatTriggerCounter(count(2.e8))=="200.000 MHz",
              "GDS-1202B count includes both endpoints, with six LCD digits");
        check(count(1.99).status==Status::BelowRange && formatTriggerCounter(count(1.99))=="<2 Hz" &&
              count(2.01e8).status==Status::AboveRange && formatTriggerCounter(count(2.01e8))==">200 MHz",
              "Out-of-band times are not clamped to a false valid measurement");
        check(formatTriggerCounter(count(999.9999))=="1.00000 kHz","Rounding carries to the next SI prefix");
        check(!countTriggerEdges(square,.001,1.5,false).valid() &&
              countTriggerEdges(square,.001,1.5,false,2.).valid(),"The comparator uses actual probe scaling");
        for (double& v:square) v+=4.;
        check(!countTriggerEdges(square,.001,0.,false).valid() &&
              countTriggerEdges(square,.001,0.,false,1.,true).valid(),"Trigger on a DC offset requires the right coupling");
        check(!countTriggerEdges(square,.001,4.,false,1.,false,.026).valid() &&
              !countTriggerEdges(square,.001,4.,false,1.,false,1.e6).valid(),
              "Startup crossings before settling are not counted");
        const double alternating[]={-1.,1.,-1.,1.,-1.,1.};
        check(countTriggerEdges(alternating,.001,0.,false).status==Status::Aliased,
              "No valid counter at the Nyquist limit");
    }

    // 3. All 36 Automatic Measurements across 6 distinct waveforms (sine, square, triangle, pulse, Lab 8 RC, Lab 10 rectifier)
    {
        constexpr int N = 2000;
        constexpr double fs = 1e6; // 1 MSa/s -> 2 ms window
        constexpr double dt = 1.0 / fs;
        constexpr double f0 = 10000.0; // 10 kHz -> 20 cycles

        std::vector<double> sine1(N), sine2(N), sq(N), tri(N), pulse(N), rcOut(N), rect(N);
        for (int i = 0; i < N; ++i) {
            double t = i * dt;
            double ph = 2.0 * std::numbers::pi * f0 * t;
            sine1[i] = 5.0 * std::sin(ph);                             // 10 Vpp, 3.5355 Vrms, 10 kHz
            sine2[i] = 5.0 * std::sin(ph - std::numbers::pi / 2.0);    // 90 deg lagging -> +25 us delay
            double frac = static_cast<double>(i % 100) / 100.0;        // exact 100 samples/cycle = 100 us period
            sq[i] = (frac < 0.5) ? 4.0 : 0.0;                          // 4 Vpp, 50% duty, Mean=2V
            tri[i] = (frac < 0.5) ? (-2.0 + 8.0 * frac) : (6.0 - 8.0 * frac);
            pulse[i] = (frac < 0.25) ? 5.0 : 0.0;                      // exact 25% duty, +Width = 25 us
            rcOut[i] = 3.5355 * std::sin(ph - std::numbers::pi / 4.0); // RC 45 deg lag
            rect[i] = std::abs(5.0 * std::sin(ph));                    // Full-wave rectifier (20 kHz ripple)
        }

        MeasureSettings ms;
        CursorSettings cs;
        // Verify all 36 items return finite values on dual-channel sine1/sine2
        int valid36 = 0;
        for (int m = 0; m < static_cast<int>(MeasType::Count); ++m) {
            auto val = computeMeasurement36(static_cast<MeasType>(m), sine1, dt, sine2, dt, ms, cs);
            if (val.has_value() && std::isfinite(*val)) ++valid36;
        }
        check(valid36 == 36, "all 36 measurement items compute finite values on dual-channel sine");

        // Spot-check analytical accuracy across all 6 waveforms
        checkNear(*computeMeasurement36(MeasType::Pk2Pk, sine1, dt, sine2, dt, ms, cs), 10.0, 0.005, 0.01, "sine Pk-Pk = 10V");
        checkNear(*computeMeasurement36(MeasType::ROvShoot, sine1, dt, sine2, dt, ms, cs), 0.0, 0.01, 0.1, "clean sine ROVShoot = 0%");
        checkNear(*computeMeasurement36(MeasType::ROvShoot, sq, dt, {}, 0.0, ms, cs), 0.0, 0.01, 0.1, "clean square ROVShoot = 0%");
        checkNear(*computeMeasurement36(MeasType::FPreShoot, sq, dt, {}, 0.0, ms, cs), 0.0, 0.01, 0.1, "clean square FPreShoot = 0%");
        checkNear(*computeMeasurement36(MeasType::Rms, sine1, dt, sine2, dt, ms, cs), 5.0 / std::sqrt(2.0), 0.005, 0.01, "sine RMS = 3.536V");
        checkNear(*computeMeasurement36(MeasType::Frequency, sine1, dt, sine2, dt, ms, cs), 10000.0, 0.005, 1.0, "sine Freq = 10kHz");
        checkNear(*computeMeasurement36(MeasType::Phase, sine1, dt, sine2, dt, ms, cs), 90.0, 0.02, 1.0, "sine1->sine2 Phase = 90 deg");
        checkNear(*computeMeasurement36(MeasType::FrrDelay, sine1, dt, sine2, dt, ms, cs), 25e-6, 0.02, 1e-6, "sine1->sine2 FRR = 25us");
        checkNear(*computeMeasurement36(MeasType::Mean, sq, dt, {}, 0.0, ms, cs), 2.0, 0.01, 0.02, "square Mean = 2V");
        checkNear(*computeMeasurement36(MeasType::PDuty, pulse, dt, {}, 0.0, ms, cs), 25.0, 0.03, 0.5, "pulse Duty = 25%");
        checkNear(*computeMeasurement36(MeasType::PWidth, pulse, dt, {}, 0.0, ms, cs), 25e-6, 0.03, 1e-6, "pulse +Width = 25us");
        checkNear(*computeMeasurement36(MeasType::Pk2Pk, tri, dt, {}, 0.0, ms, cs), 4.0, 0.02, 0.05, "triangle Pk-Pk = 4V");
        checkNear(*computeMeasurement36(MeasType::Phase, sine1, dt, rcOut, dt, ms, cs), 45.0, 0.03, 1.5, "Lab8 RC Phase = 45 deg");
        checkNear(*computeMeasurement36(MeasType::Mean, rect, dt, {}, 0.0, ms, cs), 10.0 / std::numbers::pi, 0.02, 0.05, "Lab10 rectifier Mean = 2Vp/pi");

        // Verify SCPI :MEASure:*? queries through GdsMenuModel
        GdsMenuModel model;
        model.setTraceProvider([&]() {
            return ScpiTraceView{sine1, dt, sine2, dt, {}, 0.0};
        });
        auto qPk = model.executeScpi(":MEASure:PK2PK?");
        check(qPk.ok && std::abs(std::stod(qPk.reply) - 10.0) < 0.05, "SCPI :MEASure:PK2PK? returns ~10V");
        auto qPh = model.executeScpi(":MEASure:PHAse?");
        check(qPh.ok && std::abs(std::stod(qPh.reply) - 90.0) < 2.0, "SCPI :MEASure:PHAse? returns ~90deg");
    }

    // 3b. The edge-delay floor is in divisions, not volts. It follows each
    // physical trace when source order changes, including numbered slots.
    {
        std::vector<double> small(200), large(200);
        for (size_t i = 0; i < small.size(); ++i) {
            const size_t j = i % 100;
            small[i] = (j >= 20 && j < 70) ? 0.05 : -0.05;  // 0.1 Vpp
            large[i] = (j >= 45 && j < 95) ? 0.50 : -0.50;  // 1.0 Vpp, +25 us
        }
        GdsMenuModel model;
        model.setTraceProvider([&]() {
            return ScpiTraceView{small, 1e-6, large, 1e-6, {}, 0.0};
        });
        for (const char* cmd : {":CHAN2:DISP ON", ":MEASure:SOURce1 CH1",
                                ":MEASure:SOURce2 CH2", ":MEASure:MEAS1:TYPE FRRDelay",
                                ":MEASure:MEAS1:SOURce1 CH2", ":MEASure:MEAS1:SOURce2 CH1",
                                ":CHAN1:SCAL 1.0", ":CHAN2:SCAL 1.0"}) {
            check(model.executeScpi(cmd).ok, std::string("FRR setup ") + cmd);
        }
        auto expectDelay = [&](bool visible, const std::string& why) {
            const auto direct = model.executeScpi(":MEASure:FRRDelay?");
            const auto slot = model.executeScpi(":MEASure:MEAS1:VALue?");
            check(direct.ok && direct.reply == (visible ? "2.500E-05" : "?"), "FRR direct: " + why);
            check(slot.ok && slot.reply == (visible ? "-2.500E-05" : "?"), "FRR slot reversed: " + why);
        };
        expectDelay(false, "CH1 below 0.20 div");
        check(model.executeScpi(":CHAN1:SCAL 500mV").ok, "CH1 scale from mV/div");
        expectDelay(true, "CH1 exactly at 0.20 div");
        check(model.executeScpi(":CHAN1:SCAL 0.2").ok, "CH1 scale in V/div");
        expectDelay(true, "both above 0.20 div");
        check(model.executeScpi(":CHAN2:SCAL 10").ok, "CH2 scale in V/div");
        expectDelay(false, "CH2 below 0.20 div");
        // Trace selection and the 0.20-division acceptance floor are
        // independent. Neither a slot nor a direct query may borrow CH1.
        model.setTraceProvider([&] {
            return ScpiTraceView{large, 1e-6, large, 1e-6, small, 1e-6};
        });
        for (const char* cmd : {":CHAN2:SCAL 1", ":MATH:DISP ON", ":MATH:DUAL:OPER MUL",
                                ":MEAS:SOUR1 MATH", ":MEAS:MEAS1:SOUR2 MATH",
                                ":MATH:DUAL:SCAL 1"})
            check(model.executeScpi(cmd).ok,std::string("FRR Math setup ") + cmd);
        expectDelay(false, "product below 0.20 div");
        check(model.executeScpi(":MATH:DUAL:SCAL 0.5").ok,"Change only the product scale");
        expectDelay(true, "product exactly at 0.20 div");
        check(model.executeScpi(":MATH:DISP OFF").ok,"Hide the product");
        expectDelay(false, "hidden product is not a measurement");
    }

    // 4. Front-panel key & knob behavior + negative unsupported keys + atlas loading
    {
        GdsMenuModel model;
        // Negative front-panel keys verified on live GDS-1202B V1.32
        for (const char* unsup : {"GDS_BTN_OPTION", "GDS_BTN_SEARCH", "GDS_BTN_SEARCH_LEFT", "GDS_BTN_SEARCH_RIGHT", "GDS_BTN_SET_CLEAR"}) {
            auto fb = model.pressKey(unsup);
            check(fb.handled && !fb.supportedOn1202B && fb.popupMessage == "Not supported for this model!",
                  std::string("negative unsupported key: ") + unsup);
        }

        // Knob turns + Push-to-Zero
        model.turnEncoder("hpos", 4);
        checkNear(model.settings().timebase.position, -4e-7, 1e-6, 1e-12, "HPos +4 steps = -400ns");
        model.pushKnob("hpos");
        checkNear(model.settings().timebase.position, 0.0, 1e-6, 1e-12, "HPos push-to-zero = 0s");

        // Prior recorded app trace: at 10 us/div, four clockwise detents give -400 ns.
        for (int i=0; i<4; ++i) model.turnEncoder("hpos", 1);
        checkNear(model.settings().timebase.positionDivisions(), .04, 1e-9, 1e-12, "HPos four individual detents");
        model.turnEncoder("hpos", -4);
        checkNear(model.settings().timebase.position, 0., 0., 1e-12, "HPos reverse cancels the four detents");
        model.turnEncoder("hpos", -4);
        check(model.executeScpi(":TIM:POS?").reply=="4.000E-07", "HPos -4 detents = +400 ns in SCPI");
        check(model.executeScpi(":TIM:SCAL 10\xC2\xB5s").ok &&
              model.executeScpi(":TIM:POS -0.4us").ok &&
              model.executeScpi(":TIMebase:POSition?").reply=="-4.000E-07" &&
              model.executeScpi(":TIM:POS -0.0000004 s").ok &&
              model.executeScpi(":TIM:POS?").reply=="-4.000E-07" &&
              std::abs(model.settings().timebase.positionDivisions()-.04)<1.e-12,
              "Horizontal position: time units normalized to seconds and graticule divisions");
        check(!model.executeScpi(":TIM:POS 10mV").ok && !model.executeScpi(":TIM:SCAL 10usjunk").ok &&
              std::abs(model.settings().timebase.positionDivisions()-.04)<1.e-12,
              "Horizontal position and scale: reject wrong units without changing the offset");
        model.pushKnob("hpos");

        model.turnEncoder("vpos1", 5);
        check(std::abs(model.settings().ch[0].positionV) > 1e-6, "VPos1 moved");
        model.pushKnob("vpos1");
        checkNear(model.settings().ch[0].positionV, 0.0, 1e-6, 1e-12, "VPos1 push-to-zero = 0V");

        model.turnEncoder("trig", 5);
        check(std::abs(model.settings().trigger.levelHighV) > 1e-6, "Trig moved");
        model.pushKnob("trig");
        checkNear(model.settings().trigger.levelHighV, 0.0, 1e-6, 1e-12, "Trig push-to-zero = 0V");

        // Help toggle trap check (KEY 24 does NOT exit Help while Help is ON!)
        model.pressKey("help");
        check(model.settings().helpOpen, "Help ON");
        model.pressKey("default");
        check(model.settings().helpOpen, "Default inside Help keeps Help open (matches live firmware)");
        model.pressKey("help");
        check(!model.settings().helpOpen, "Second Help toggles Help OFF");

        // Load derived menu_atlas.json if present and validate structure + walk every root!
        const std::string atlasPath = findAtlasPath();
        if (!atlasPath.empty()) {
            std::string err;
            bool loaded = model.loadAtlasFile(atlasPath, &err);
            check(loaded, "loadAtlasFile(" + atlasPath + "): " + err);
            check(model.rootCount() >= 10, "atlas has >= 10 roots");
            check(model.nodeCount() >= 20, "atlas has >= 20 nodes");
            check(model.edgeCount() >= 50, "atlas has >= 50 edges");

            // Cursor key and VARIABLE are front-panel gestures (User Manual, pp. 59–64).
            model.resetDefault();
            auto& c=model.settings().cursor;
            auto key=[&](const char* id){return model.pressKey(id).handled;};
            auto turn=[&](int n){return model.turnEncoder("GDS_KNOB_VARIABLE",n).settingsChanged;};
            check(key("GDS_BTN_CURSOR") && model.currentRoot()=="cursor" &&
                  model.executeScpi(":CURS:MOD?").reply=="H" && c.hasH && !c.hasV &&
                  c.selection==1 && turn(1) && c.h1Div==-1.75 && c.h2Div==2.,
                  "H: turn first line without disturbing second");
            check(key("GDS_BTN_SELECT") && c.selection==2 && turn(1) &&
                  c.h1Div==-1.75 && c.h2Div==2.25 && key("GDS_SK_F1") && c.selection==3 &&
                  turn(100) && c.h1Div==1. && c.h2Div==5. && !turn(1) &&
                  turn(-100) && c.h1Div==-5. && c.h2Div==-1.,
                  "H: Select and F1 cycle, pair stops at either edge without shrinking");
            check(key("f3") && c.hUnit=="HZ" && key("f3") && c.hUnit=="RATIO" &&
                  key("f4") && c.refH==4. && key("f3") && c.hUnit=="PHASE" &&
                  key("f3") && c.hUnit=="SECONDS" && c.h1Div==-5. && c.h2Div==-1.,
                  "Unit changes never write atlas readings back into the cursor positions");
            check(key("cursor") && model.executeScpi(":CURS:MOD?").reply=="HV" &&
                  c.hasH && c.hasV && c.verticalTarget() && c.selection==1 &&
                  turn(1) && c.v1Div==-.75 && c.v2Div==1. && c.h1Div==-5. && c.h2Div==-1.,
                  "Second press adds V without losing H");
            check(key("GDS_SK_F2") && c.selection==2 && turn(-1) &&
                  c.v1Div==-.75 && c.v2Div==.75 && key("select") && c.selection==3 &&
                  turn(100) && c.v2Div==4. && c.v1Div==2.5 &&
                  key("f5") && c.vUnit=="PERCENT" && key("f6") && c.refV==1.5,
                  "V: F2, SELECT, bounded translation and ratio reference");
            check(key("f2") && turn(6) && c.v1Div==c.v2Div && key("f6") && c.refV==1.5 &&
                  key("f1") && !c.verticalTarget() && key("f2") && c.verticalTarget() &&
                  key("cursor") && !model.isMenuOpen() && model.executeScpi(":CURS:MOD?").reply=="OFF",
                  "Coincident lines retain the last valid span, then the front key closes both pairs");

            // Test CH1 inline cycle & Bandwidth submenu driven purely by atlas!
            model.resetDefault();
            auto fbCh1 = model.pressKey("GDS_BTN_CH1");
            check(fbCh1.handled && model.currentRoot() == "ch1" && !model.bottomSlots().empty(), "atlas CH1 root opens");
            model.pressKey("f1");
            check(model.settings().ch[0].coupling == "AC", "atlas CH1 F1 cycles DC -> AC");
            model.pressKey("f1");
            check(model.settings().ch[0].coupling == "GND", "atlas CH1 F1 cycles AC -> GND");
            model.pressKey("f1");
            check(model.settings().ch[0].coupling == "DC", "atlas CH1 F1 wraps GND -> DC");

            // Walk every root cleanly
            for (const auto& r : model.rootNames()) {
                model.resetDefault();
                auto fbr = model.pressKey(r);
                check(fbr.handled && model.currentRoot() == r, "atlas opens root: " + r);
            }

            // Bilingual menu language check: English default (TEC bench) + optional Spanish via Utility->Language and :SYST:LANG
            model.resetDefault();
            check(model.language() == "ENGLISH" && !model.isSpanish(), "default menu language is ENGLISH");
            model.pressKey("utility");
            model.pressKey("f1"); // Language side menu
            check(model.sideSlots().size() == 2 && model.sideSlots()[0].label == "English" && model.sideSlots()[1].label == "Español",
                  "Utility->Language offers English & Español side slots");
            model.pressKey("side2"); // Switch to Spanish
            check(model.language() == "SPANISH" && model.isSpanish(), "Utility->Language Side2 switches to SPANISH");
            check(model.executeScpi(":SYST:LANG?").reply == "SPANISH", "SCPI :SYST:LANG? reports SPANISH");
            check(model.sideHeader() == "Idioma", "Spanish side header translates Language -> Idioma");
            auto fbEsUnsup = model.pressKey("GDS_BTN_SEARCH");
            check(fbEsUnsup.popupMessage == "¡No soportado en este modelo!", "Spanish popup translates unsupported warning");
            model.executeScpi(":SYST:LANG ENGLISH");
            check(model.language() == "ENGLISH" && !model.isSpanish(), "SCPI :SYST:LANG ENGLISH restores English");

            // Exhaustive 100% atlas edge walk (Gate G4: all 83 nodes, 439 edges, 40 inline steps)
            const auto walk = model.verifyAllAtlasEdges();
            check(walk.totalRoots == 15, "atlas walk: 15/15 roots");
            check(walk.reachableNodes == walk.totalNodes && walk.totalNodes >= 80,
                  "atlas walk: all nodes reachable (" + std::to_string(walk.reachableNodes) + "/" + std::to_string(walk.totalNodes) + ")");
            check(walk.matchedEdges == walk.totalEdges && walk.totalEdges >= 400,
                  "atlas walk: 100% edges matched (" + std::to_string(walk.matchedEdges) + "/" + std::to_string(walk.totalEdges) + ")");
            check(walk.divergences.empty(),
                  "atlas walk: 0 divergences (got " + std::to_string(walk.divergences.size()) + ")");
            if (!walk.divergences.empty()) {
                for (size_t i = 0; i < std::min<size_t>(10, walk.divergences.size()); ++i) {
                    std::cerr << "  DIVERGENCE: " << walk.divergences[i] << "\n";
                }
            }
        } else {
            std::cout << "NOTE: data/gds1202b/menu_atlas.json not yet generated; atlas assertions skipped.\n";
        }
    }

    // Gate: GDS-1202B V1.32 8-bit vertical-swing delay floor (< 0.20 div -> "?" on FRR..LFF)
    {
        const double fs = 50000.0;
        const int n = 1000;
        std::vector<double> ch1(n), ch2Small(n), ch2Full(n);
        for (int i = 0; i < n; ++i) {
            const double t = static_cast<double>(i) / fs;
            // Start slightly negative so CH1 has a clean rising crossing at ~0.4 ms before CH2 (~1.2 ms)
            ch1[i] = 5.0 * std::sin(2.0 * 3.141592653589793 * 200.0 * t - 0.5);
            // 0.18 Vpp ripple on 2.0 V/div (< 0.40 V floor, mirrors lab10_bridge_rectifier)
            ch2Small[i] = 7.0 + 0.09 * std::sin(2.0 * 3.141592653589793 * 400.0 * t);
            // Full-scale 4.0 Vpp lagging CH1 by 1.0 rad (~0.796 ms) on 2.0 V/div (> 0.40 V floor)
            ch2Full[i] = 2.0 * std::sin(2.0 * 3.141592653589793 * 200.0 * t - 1.5);
        }
        MeasureSettings mset;
        CursorSettings cset;
        const auto mRipple = computeMeasurement36(MeasType::FrrDelay, ch1, 1.0 / fs, ch2Small, 1.0 / fs, mset, cset, 2.0, 2.0);
        const auto mRippleLff = computeMeasurement36(MeasType::LffDelay, ch1, 1.0 / fs, ch2Small, 1.0 / fs, mset, cset, 2.0, 2.0);
        const auto mRipplePhase = computeMeasurement36(MeasType::Phase, ch1, 1.0 / fs, ch2Small, 1.0 / fs, mset, cset, 2.0, 2.0);
        const auto mFull = computeMeasurement36(MeasType::FrrDelay, ch1, 1.0 / fs, ch2Full, 1.0 / fs, mset, cset, 2.0, 2.0);
        const auto mFullPhase = computeMeasurement36(MeasType::Phase, ch1, 1.0 / fs, ch2Full, 1.0 / fs, mset, cset, 2.0, 2.0);
        check(!mRipple.has_value() && !mRippleLff.has_value() && !mRipplePhase.has_value(),
              "GDS-1202B V1.32 sub-0.20-div ripple returns nullopt (?) for FRR, LFF, and Phase");
        check(mFull.has_value() && std::isfinite(*mFull) && std::abs(*mFull - (1.0 / (2.0 * 3.141592653589793 * 200.0))) < 5e-5,
              "GDS-1202B full-scale CH2 signal returns exact positive FRR delay (~0.796 ms)");
        check(mFullPhase.has_value() && std::isfinite(*mFullPhase) && std::abs(*mFullPhase - (180.0 / 3.141592653589793)) < 2.0,
              "GDS-1202B full-scale CH2 signal returns exact positive Phase (~+57.3 deg for 1.0 rad lag)");
    }

    // 5. P1 Electronic & Acquisition Fidelity (BW 20/100/200 MHz, 1x vs 10x loading, AC/DC/GND, Invert, Clip, Aliasing, Noise/Acq)
    {
        // 5a. Analog front-end 1-pole rolloff: 20 MHz vs 100 MHz vs 200 MHz (FULL) on a 50 MHz sine @ 2 GSa/s
        constexpr int N = 2000;
        constexpr double dt = 0.5e-9; // 2 GSa/s
        constexpr double f50 = 50e6;  // 50 MHz test signal
        std::vector<double> sig50(N);
        for (int i = 0; i < N; ++i) {
            sig50[i] = 2.0 * std::sin(2.0 * std::numbers::pi * f50 * (i * dt));
        }
        auto runBw = [&](double fcHz) {
            lab::ScopeAcqConfig cfg;
            cfg.voltsPerDiv = 1.0;
            cfg.bwLimitHz = fcHz;
            cfg.noiseSigmaDiv = 0.0;
            return lab::acquireScopeChannel(sig50, dt, cfg);
        };
        const auto r20 = runBw(20e6);
        const auto r100 = runBw(100e6);
        const auto r200 = runBw(200e6);
        // Expected 1-pole gain at 50 MHz: 1 / sqrt(1 + (50/fc)^2): ~0.371 @20MHz, ~0.894 @100MHz, ~0.970 @200MHz
        check(r20.stats.vpp < r100.stats.vpp && r100.stats.vpp < r200.stats.vpp,
              "P1 BW rolloff monotonic: 20MHz < 100MHz < 200MHz FULL at 50 MHz");
        check(r20.stats.vpp > 1.2 && r20.stats.vpp < 1.85, "P1 20MHz BWLimit attenuates 50MHz sine (~0.37x)");
        check(r100.stats.vpp > 3.2 && r100.stats.vpp < 3.8, "P1 100MHz BWLimit attenuates 50MHz sine (~0.89x)");
        check(r200.stats.vpp > 3.7 && r200.stats.vpp <= 4.05, "P1 200MHz FULL passes 50MHz sine (~0.97x)");

        // Verify GdsSettings <-> ScopeState preserves per-channel 20MHz / 100MHz / FULL
        GdsSettings gs;
        gs.ch[0].bwLimit = "100MHz";
        gs.ch[1].bwLimit = "20MHz";
        lab::ScopeState scBw{};
        gs.applyToScopeState(scBw);
        checkNear(scBw.bwLimit1Hz, 100e6, 1e-6, 1.0, "P1 applyToScopeState CH1 100MHz");
        checkNear(scBw.bwLimit2Hz, 20e6, 1e-6, 1.0, "P1 applyToScopeState CH2 20MHz");
        GdsSettings gsBack;
        gsBack.syncFromScopeState(scBw);
        check(gsBack.ch[0].bwLimit == "100MHz" && gsBack.ch[1].bwLimit == "20MHz",
              "P1 syncFromScopeState roundtrip CH1 100MHz & CH2 20MHz");

        // 5b. Coupling (DC / AC / GND), vertical inversion, 8-bit clipping (+-4.2 div), Nyquist aliasing
        std::vector<double> dcPlusAc(500);
        for (int i = 0; i < 500; ++i) {
            dcPlusAc[i] = 5.0 + 1.0 * std::sin(2.0 * std::numbers::pi * 1000.0 * (i * 1e-5));
        }
        lab::ScopeAcqConfig cfgDc; cfgDc.voltsPerDiv = 2.0; cfgDc.coupling = lab::ScopeCoupling::DC;
        lab::ScopeAcqConfig cfgAc = cfgDc; cfgAc.coupling = lab::ScopeCoupling::AC;
        lab::ScopeAcqConfig cfgGnd = cfgDc; cfgGnd.coupling = lab::ScopeCoupling::GND;
        lab::ScopeAcqConfig cfgInv = cfgAc; cfgInv.invert = true;
        const auto aDc = lab::acquireScopeChannel(dcPlusAc, 1e-5, cfgDc);
        const auto aAc = lab::acquireScopeChannel(dcPlusAc, 1e-5, cfgAc);
        const auto aGnd = lab::acquireScopeChannel(dcPlusAc, 1e-5, cfgGnd);
        const auto aInv = lab::acquireScopeChannel(dcPlusAc, 1e-5, cfgInv);
        checkNear(aDc.stats.mean, 5.0, 0.02, 0.1, "P1 DC coupling preserves +5V offset");
        check(std::abs(aAc.stats.mean) < 0.08 && std::abs(aAc.stats.vpp - 2.0) < 0.15, "P1 AC coupling blocks +5V DC and keeps 2Vpp AC");
        check(aGnd.stats.vpp == 0.0 && aGnd.stats.mean == 0.0, "P1 GND coupling zeroes trace");
        check(aInv.samples[10] * aAc.samples[10] <= 0.0 && std::abs(aInv.samples[10] + aAc.samples[10]) < 0.1, "P1 Invert negates waveform");

        // Clipping (> +-4.2 div) & Nyquist aliasing
        lab::ScopeAcqConfig cfgClip; cfgClip.voltsPerDiv = 0.5; cfgClip.expectedSignalMaxFreqHz = 60e3; // > fs/2 (50kHz)
        const auto aClip = lab::acquireScopeChannel(dcPlusAc, 1e-5, cfgClip);
        check(aClip.clipped && aClip.aliased, "P1 Clipping (>4.2 div) and Nyquist aliasing (f >= fs/2) flagged");

        // Acquisition modes: Average & HighRes reduce front-end noise vs Sample; HighRes quantizes to 10-bit (1024 levels)
        std::vector<double> flat0(1000, 0.0);
        lab::ScopeAcqConfig cfgN; cfgN.voltsPerDiv = 1.0; cfgN.noiseSigmaDiv = 0.02; cfgN.seed = 42;
        auto cfgAvg = cfgN; cfgAvg.acqMode = lab::ScopeAcqMode::Average;
        auto cfgHr = cfgN; cfgHr.acqMode = lab::ScopeAcqMode::HighRes;
        const auto aSamp = lab::acquireScopeChannel(flat0, 1e-6, cfgN);
        const auto aAvg = lab::acquireScopeChannel(flat0, 1e-6, cfgAvg);
        const auto aHr = lab::acquireScopeChannel(flat0, 1e-6, cfgHr);
        check(aAvg.stats.rmsAc < aSamp.stats.rmsAc * 0.5 && aHr.stats.rmsAc < aSamp.stats.rmsAc * 0.6,
              "P1 Average and HighRes reduce front-end noise vs Sample");

        // 5c. Physical circuit probe impedance loading: 1 MOhm (1x) vs 10 MOhm (10x) on a 1 MOhm source!
        lab::LabBenchState bench;
        bench.psu.on = true; bench.psu.voltage = 10.0; bench.psu.ilimit = 0.5;
        // Build 10 V -> 1 MOhm series resistor -> node H:4:10; ground on H:4:20
        lab::BenchComp rSrc; rSrc.id = "R_SRC"; rSrc.kind = "R"; rSrc.nominal = 1.0e6; rSrc.actual = 1.0e6; rSrc.a = "H:4:1"; rSrc.b = "H:4:10";
        bench.comps.push_back(rSrc);
        bench.wires.push_back({"W1", "PSU_POS", "H:4:1", 0});
        bench.wires.push_back({"W2", "PSU_NEG", "H:4:20", 1});
        bench.scope.ch1On = true; bench.scope.vdiv1 = 5.0; bench.scope.sdiv = 0.001;
        bench.scope.tip1 = "H:4:10"; bench.scope.gnd1 = "H:4:20";
        bench.scope.probe1 = "1x"; bench.scope.screenAttn1 = 1;
        const auto out1x = lab::solveBench(bench);
        bench.scope.probe1 = "10x"; bench.scope.screenAttn1 = 10;
        const auto out10x = lab::solveBench(bench);
        // 10V through 1M into 1M probe = 5.00 V; through 1M into 10M probe = 10*(10/11) = 9.09 V!
        checkNear(out1x.ch1Dc, 5.0, 0.02, 0.1, "P1 1x probe (1 MOhm) loads 1 MOhm source to 5.0 V");
        checkNear(out10x.ch1Dc, 10.0 * 10.0 / 11.0, 0.02, 0.1, "P1 10x probe (10 MOhm) loads 1 MOhm source to 9.09 V");
    }

    std::cout << "test_gds_menu_model: passed=" << g_pass << ", failed=" << g_fail << "\n";
    return (g_fail == 0) ? 0 : 1;
}
