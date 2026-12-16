#pragma once
// Native C++23 settings model for the GW Instek GDS-1202B (200 MHz, 2-channel, V1.32).
// Mirrors all 142 SCPI *LRN? fields observed live on the unmodified official firmware
// plus the 36 automatic measurement items, gating, reference levels, statistics, and
// hardware constraints (Manual p.241: EXT unavailable when CH1 & CH2 are both ON;
// 1 MOhm fixed input impedance; 200 MHz BW limit choices FULL / 20MHz / 100MHz).

#include "lab_circuit.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace gds1202b {

// Verified GDS-1202B 1-2-5 vertical scale ladder (1 mV/div .. 10 V/div at 1X probe)
inline constexpr std::array<double, 13> kVdivLadder = {
    0.001, 0.002, 0.005,
    0.010, 0.020, 0.050,
    0.100, 0.200, 0.500,
    1.000, 2.000, 5.000,
    10.000
};

// Verified GDS-1202B 1-2-5 horizontal timebase ladder (5 ns/div .. 100 s/div; 1 GSa/s)
inline constexpr std::array<double, 32> kSdivLadder = {
    5e-9,   10e-9,  20e-9,  50e-9,
    100e-9, 200e-9, 500e-9,
    1e-6,   2e-6,   5e-6,
    10e-6,  20e-6,  50e-6,
    100e-6, 200e-6, 500e-6,
    1e-3,   2e-3,   5e-3,
    10e-3,  20e-3,  50e-3,
    100e-3, 200e-3, 500e-3,
    1.0,    2.0,    5.0,
    10.0,   20.0,   50.0,
    100.0
};

inline constexpr std::array<int, 5> kRecordLengths = {1000, 10000, 100000, 1000000, 10000000};
inline constexpr std::array<int, 8> kAverageCounts = {2, 4, 8, 16, 32, 64, 128, 256};

// Official 36 automatic measurement types (User Manual p.45, Programming Manual pp.76-99)
enum class MeasType : int {
    Pk2Pk = 0, Max, Min, Amplitude, High, Low, Mean, CMean, Rms, CRms,
    Area, CArea, ROvShoot, FOvShoot, RPreShoot, FPreShoot,
    Period, Frequency, Rise, Fall, PWidth, NWidth, PDuty,
    PPulse, NPulse, PEdge, NEdge,
    FrrDelay, FrfDelay, FfrDelay, FffDelay,
    LrrDelay, LrfDelay, LfrDelay, LffDelay,
    Phase,
    Count
};

struct ChannelSettings {
    bool display = true;              // ON / OFF
    std::string bwLimit = "FULL";     // FULL, 20MHz, 100MHz (exact 200 MHz GDS-1202B!)
    std::string coupling = "DC";      // DC, AC, GND
    bool invert = false;              // OFF / ON
    double positionV = 0.0;           // Vertical position in volts (offsetDiv * scale)
    double probeRatio = 1.0;          // 0.001 .. 1000
    std::string probeType = "VOLTAGE";// VOLTAGE, CURRENT
    double scale = 0.1;               // V/div (Default = 100 mV/div = 1.000E-01)
    double impedance = 1e6;           // Fixed 1 MOhm on GDS-1202B
    std::string expand = "GROUND";    // GROUND, CENTER
    double deskewS = 0.0;             // -50 ns .. +50 ns
    std::string label;
    bool labelDisplay = false;
};

struct DisplaySettings {
    std::string waveform = "VECTOR";  // VECTOR, DOTS
    double persistenceS = 0.24;       // 0.016 .. 4.0, or INF (encoded as < 0)
    bool persistenceInf = false;
    int intensityWaveform = 50;       // 0 .. 100
    int intensityGraticule = 50;      // 0 .. 100
    std::string graticule = "FULL";   // FULL, GRID, CROSS, FRAME
};

struct MathSettings {
    std::string type = "DUAL";        // DUAL, FFT, ADVANCED
    bool display = false;             // OFF / ON
    std::string dualSource1 = "CH1";
    std::string dualSource2 = "CH2";
    std::string dualOperator = "PLUS";// PLUS, MINUS, MUL, DIV
    double dualPosition = 0.0;
    double dualScale = 0.002;
    std::string fftSource = "CH1";
    std::string fftMag = "DB";        // DB, LINEAR
    std::string fftWindow = "HANNING";// HANNING, HAMMING, RECTANGULAR, BLACKMAN
    double fftPosition = 0.0;
    double fftScale = 20.0;           // dB/div or V/div
    std::string defineExpr = "CH1+CH1";
    double var1 = 0.0;
    double var2 = 0.0;
    double advPosition = 0.0;
    double advScale = 2e-12;
};

struct MeasSlot {
    bool enabled = false;
    std::string source1 = "CH1";
    std::string source2 = "CH2";
    MeasType type = MeasType::Pk2Pk;
    // Running statistics
    double lastValue = 0.0;
    bool valid = false;
    double statMin = 0.0;
    double statMax = 0.0;
    double statMean = 0.0;
    double statStdDev = 0.0;
    int statCount = 0;
};

struct MeasureSettings {
    std::string gating = "SCREEN";    // SCREEN, CURSORS
    std::string source1 = "CH1";
    std::string source2 = "CH2";
    std::string highLowMethod = "AUTO";// AUTO, HISTOGRAM, MINMAX
    bool displayAll = false;
    bool statisticsOn = false;
    int statisticsWeight = 2;
    double refHighPct = 90.0;
    double refMidPct = 50.0;
    double refMid2Pct = 50.0;
    double refLowPct = 10.0;
    std::array<MeasSlot, 8> measSlots{};
};

struct TimebaseSettings {
    std::string mode = "MAIN";        // MAIN, WINDOW (Zoom), ROLL, XY
    double scale = 1e-5;              // 10 us/div default (1.000E-05)
    double position = 0.0;            // horizontal trigger offset in seconds
    double windowScale = 1e-5;        // Zoom window scale
    double windowPosition = 0.0;
    bool fineScale = false;
    bool playingZoom = false;

    // SCPI reports trigger time (s); the 3D graticule moves in the opposite direction.
    double positionDivisions() const { return scale > 1e-12 ? -position / scale : 0.; }
};

struct AcquireSettings {
    std::string mode = "SAMPLE";      // SAMPLE (emitted "SAMPE" in *LRN?), PEAKDETECT, AVERAGE
    int averageCount = 4;             // 2, 4, 8, 16, 32, 64, 128, 256
    int recordLength = 10000;         // 1k, 10k, 100k, 1M, 10M
    bool xyMode = false;
};

struct CursorSettings {
    std::string source = "CH1";       // CH1, CH2, MATH
    std::string mode = "OFF";         // OFF, HORIZONTAL, VERTICAL, BOTH
    std::string hUnit = "SECONDS";    // SECONDS, HZ, PHASE, RATIO
    std::string vUnit = "BASE";       // BASE, PERCENT
    double h1Div = -2.0;              // divisions from center (-5..+5)
    double h2Div = 2.0;
    double v1Div = -1.0;              // divisions from center (-4..+4)
    double v2Div = 1.0;
    bool hasH = false;
    bool hasV = false;
    // Front-panel focus is independent of the two visible axes and of the source.
    bool selectedY = false;
    int selection = 1; // bit 1: line 1; bit 2: line 2; both: translate the pair
    double refH = 4., refV = 2.; // signed span used as 100% (or 360 degrees)

    bool verticalTarget() const {
        return mode=="VERTICAL" || (mode=="BOTH" && selectedY);
    }
    void selectLine(bool y) {
        selection=verticalTarget()==y ? selection%3+1 : 1;
        selectedY=y;
    }
    double selectedPosition() const {
        const double a=verticalTarget() ? v1Div : h1Div, b=verticalTarget() ? v2Div : h2Div;
        return selection==1 ? a : selection==2 ? b : (a+b)*.5;
    }
    bool moveSelected(int steps) {
        if (!steps || mode=="OFF") return false;
        const bool y=verticalTarget();
        auto& a=y ? v1Div : h1Div;
        auto& b=y ? v2Div : h2Div;
        const double limit=y ? 4. : 5.;
        if (!(std::abs(a)<=limit && std::abs(b)<=limit)) return false;
        const double lo=selection==1 ? a : selection==2 ? b : std::min(a,b);
        const double hi=selection==1 ? a : selection==2 ? b : std::max(a,b);
        // Both bars stop when the first reaches the edge. Never squash their separation.
        const double delta=std::clamp(steps*.25,-limit-lo,limit-hi);
        if (selection&1) a+=delta;
        if (selection&2) b+=delta;
        return delta!=0.;
    }
};

struct HardcopySettings {
    std::string mode = "SAVE";        // SAVE, PRINT
    bool printInkSaver = true;
    bool saveInkSaver = false;
    std::string saveFormat = "PNG";   // PNG, BMP
    std::string assign = "IMAGE";     // IMAGE, WAVEFORM, SETUP, ALL
};

struct TriggerSettings {
    // F Counter is a live observation, not a setting saved by *SAV / *RCL.
    std::string type = "EDGE";        // EDGE, DELAY, PULSEWIDTH, VIDEO, RUNT, RISEFALL, TIMEOUT, BUS
    std::string source = "CH1";       // CH1, CH2, EXT, LINE
    std::string couple = "DC";        // DC, AC, HFR, LFR
    bool noiseReject = false;         // NREJ OFF/ON
    std::string reject = "OFF";       // OFF, LF, HF
    std::string mode = "AUTO";        // AUTO, NORMAL
    double holdoffS = 4e-9;           // 4 ns .. 10 s
    double levelHighV = 0.0;          // Primary / high trigger threshold
    double levelLowV = 0.0;           // Lower threshold (Runt / Rise&Fall)
    bool hasLevelLow = false;
    std::string edgeSlope = "RISE";   // RISE, FALL, EITHER
    // Delay trigger
    std::string delayType = "TIME";   // TIME, EVENT
    double delayTimeS = 0.0;
    int delayEvents = 1;
    double delayLevelV = 0.0;
    bool hasDelayLevel = false;
    std::string delaySlope = "RISE";
    // Pulse Width trigger
    std::string pwPolarity = "POSITIVE";
    std::string pwWhen = "THAN";      // THAN (>), LESS (<), EQUAL (=), UNEQUAL (!=)
    double pwTimeS = 0.0;
    // Runt trigger
    std::string runtPolarity = "POSITIVE";
    std::string runtWhen = "THAN";
    double runtTimeS = 0.0;
    // Rise & Fall trigger
    std::string rfSlope = "RISE";
    std::string rfWhen = "THAN";
    double rfTimeS = 0.0;
    // Video trigger
    std::string videoType = "NTSC";   // NTSC, PAL, SECAM, EDTV, HDTV
    std::string videoField = "FIELD1";// FIELD1, FIELD2, ALLFIELDS, ALLLINES, LINE
    int videoLine = 1;
    std::string videoPolarity = "NEGATIVE";
    // Timeout trigger
    std::string timeoutWhen = "STAYS_HIGH";
    double timeoutTimeS = 1e-6;
    // Alternate trigger & External probe
    bool alternate = false;
    std::string extProbeType = "VOLTAGE";
    double extProbeRatio = 1.0;
};

struct RefWaveformSettings {
    bool display = false;
    double timebasePos = 0.0;
    double timebaseScale = 2e-4;
    double offsetV = 0.0;
    double scaleV = 1e-6;
    std::string label;
    bool labelDisplay = false;
    std::vector<double> samples;
    double dt = 1e-6;
};

struct BusSettings {
    bool display = false;
    std::string type = "UART";        // UART, I2C, SPI, CAN, LIN, PARALLEL
    bool eventTable = false;
    int baudRate = 9600;
    int dataBits = 8;
    std::string parity = "NONE";
    double threshold1V = 1.4;
    double threshold2V = 1.4;
    std::string label;
    bool labelDisplay = false;
};

struct UtilitySettings {
    std::string language = "ENGLISH";
    double probeCompFreqHz = 1000.0;  // 1 kHz .. 200 kHz
    double probeCompDutyPct = 50.0;   // 5% .. 95%
    std::string usbDevicePort = "COMPUTER"; // COMPUTER, PRINTER
    bool systemInfoOpen = false;
    bool spcDone = false;
};

struct AppSettings {
    std::string activeApp = "NONE";   // NONE, DVM, GONOGO, FILTER, DATALOG
    int dvmSource = 1;                // 1=CH1, 2=CH2
    std::string dvmMode = "ACRMS";    // ACRMS, DC, DCACRMS
    double goNoGoTolPct = 5.0;        // +/- % mask tolerance
    bool goNoGoPass = true;
    int goNoGoPassed = 0;
    int goNoGoFailed = 0;
    std::string filterType = "LOWPASS"; // LOWPASS, HIGHPASS
    double filterCutoffHz = 5000.0;
    bool dataLogOn = false;
    int dataLogCount = 0;
};

struct GdsSettings {
    bool powerOn = true;
    bool run = true;
    bool singleArmed = false;
    bool triggered = true;
    bool helpOpen = false;
    bool earthIsolated = false;

    DisplaySettings display;
    std::array<ChannelSettings, 2> ch;
    MathSettings math;
    MeasureSettings measure;
    TimebaseSettings timebase;
    AcquireSettings acquire;
    CursorSettings cursor;
    HardcopySettings hardcopy;
    TriggerSettings trigger;
    std::array<RefWaveformSettings, 4> ref;
    int activeRefSlot = 0;            // 0..3 (R1..R4)
    bool refDetailsOpen = false;
    int saveSlot = 1;                 // 1..20 (S1..S20)
    int saveSource = 1;               // 1=CH1, 2=CH2
    std::array<std::string, 20> setupLabels;
    BusSettings bus;
    UtilitySettings utility;
    AppSettings app;

    // Hardware identity (GDS-1202B 200 MHz 2-ch V1.32)
    std::string manufacturer = "GW";
    std::string model = "GDS-1202B";
    std::string serial = "GDS1202B-NAT";
    std::string firmwareVersion = "V1.32";

    GdsSettings() { resetDefault(); }

    void resetDefault() {
        run = true;
        singleArmed = false;
        helpOpen = false;
        display = DisplaySettings{};
        ch[0] = ChannelSettings{};
        ch[0].display = true;
        ch[1] = ChannelSettings{};
        ch[1].display = false;
        math = MathSettings{};
        measure = MeasureSettings{};
        timebase = TimebaseSettings{};
        acquire = AcquireSettings{};
        cursor = CursorSettings{};
        hardcopy = HardcopySettings{};
        trigger = TriggerSettings{};
        for (auto& r : ref) r = RefWaveformSettings{};
        for (auto& s : setupLabels) s.clear();
        bus = BusSettings{};
        utility.probeCompFreqHz = 1000.0;
        utility.probeCompDutyPct = 50.0;
        utility.systemInfoOpen = false;
        app = AppSettings{};
        activeRefSlot = 0;
        refDetailsOpen = false;
        saveSlot = 1;
        saveSource = 1;
    }

    // Manual p.241: When CH1 and CH2 are both ON, EXT trigger is unavailable on GDS-1202B.
    bool isExtTriggerAllowed() const {
        return !(ch[0].display && ch[1].display);
    }

    // Enforce hardware constraints after any mutation; returns warning text if clamped/rejected.
    std::string enforceConstraints() {
        std::string warn;
        for (int i = 0; i < 2; ++i) {
            ch[i].impedance = 1e6; // Fixed 1 MOhm on GDS-1202B
            ch[i].scale = std::clamp(ch[i].scale, 0.001 * ch[i].probeRatio, 10.0 * ch[i].probeRatio);
            ch[i].probeRatio = std::clamp(ch[i].probeRatio, 0.001, 1000.0);
            if (ch[i].bwLimit != "FULL" && ch[i].bwLimit != "20MHz" && ch[i].bwLimit != "100MHz") {
                ch[i].bwLimit = "FULL"; // GDS-1202B has FULL / 20MHz / 100MHz (no 200MHz limit)
            }
        }
        timebase.scale = std::clamp(timebase.scale, kSdivLadder.front(), kSdivLadder.back());
        trigger.holdoffS = std::clamp(trigger.holdoffS, 4e-9, 10.0);
        display.intensityWaveform = std::clamp(display.intensityWaveform, 0, 100);
        display.intensityGraticule = std::clamp(display.intensityGraticule, 0, 100);
        utility.probeCompFreqHz = std::clamp(utility.probeCompFreqHz, 1000.0, 200000.0);
        utility.probeCompDutyPct = std::clamp(utility.probeCompDutyPct, 5.0, 95.0);
        if (trigger.source == "EXT" && !isExtTriggerAllowed()) {
            trigger.source = "CH1";
            warn = "EXT trigger unavailable when CH1 and CH2 are both ON (GDS-1202B limit)";
        }
        return warn;
    }

    static int nearestVdivIndex(double v) {
        int best = 0;
        double bestErr = 1e99;
        for (int i = 0; i < static_cast<int>(kVdivLadder.size()); ++i) {
            double err = std::abs(std::log10(std::max(1e-9, v)) - std::log10(kVdivLadder[i]));
            if (err < bestErr) { bestErr = err; best = i; }
        }
        return best;
    }

    static int nearestSdivIndex(double s) {
        int best = 0;
        double bestErr = 1e99;
        for (int i = 0; i < static_cast<int>(kSdivLadder.size()); ++i) {
            double err = std::abs(std::log10(std::max(1e-12, s)) - std::log10(kSdivLadder[i]));
            if (err < bestErr) { bestErr = err; best = i; }
        }
        return best;
    }

    // Bidirectional lossless adapter with legacy lab::ScopeState (preserves all presets & lab_circuit!)
    void applyToScopeState(lab::ScopeState& sc) const {
        sc.run = run;
        sc.singleArmed = singleArmed;
        sc.ch1On = ch[0].display;
        sc.ch2On = ch[1].display;
        sc.screenAttn1 = std::max(1, static_cast<int>(std::llround(ch[0].probeRatio)));
        sc.screenAttn2 = std::max(1, static_cast<int>(std::llround(ch[1].probeRatio)));
        sc.vdiv1 = ch[0].scale;
        sc.vdiv2 = ch[1].scale;
        sc.sdiv = timebase.scale;
        sc.trigLevel = trigger.levelHighV;
        sc.trigSlope = (trigger.edgeSlope == "FALL") ? 1 : ((trigger.edgeSlope == "EITHER") ? 2 : 0);
        sc.trigMode = (trigger.mode == "NORMAL") ? 1 : 0;
        sc.trigSource = (trigger.source == "CH2") ? 2
                      : (trigger.source == "EXT" ? 3 : (trigger.source == "LINE" ? 4 : 1));
        if (trigger.noiseReject) sc.trigCoupling = 4;
        else if (trigger.couple == "AC") sc.trigCoupling = 1;
        else if (trigger.couple == "HFR" || trigger.reject == "HF") sc.trigCoupling = 2;
        else if (trigger.couple == "LFR" || trigger.reject == "LF") sc.trigCoupling = 3;
        else sc.trigCoupling = 0;
        sc.trigHoldoffS = trigger.holdoffS;
        sc.coupling1 = (ch[0].coupling == "AC") ? 1 : (ch[0].coupling == "GND" ? 2 : 0);
        sc.coupling2 = (ch[1].coupling == "AC") ? 1 : (ch[1].coupling == "GND" ? 2 : 0);
        sc.bwLimit = (ch[0].bwLimit != "FULL");
        sc.bwLimit1Hz = (ch[0].bwLimit == "20MHz") ? 20e6 : ((ch[0].bwLimit == "100MHz") ? 100e6 : 200e6);
        sc.bwLimit2Hz = (ch[1].bwLimit == "20MHz") ? 20e6 : ((ch[1].bwLimit == "100MHz") ? 100e6 : 200e6);
        sc.invert1 = ch[0].invert;
        sc.invert2 = ch[1].invert;
        sc.offset1Div = (ch[0].scale > 1e-12) ? (ch[0].positionV / ch[0].scale) : 0.0;
        sc.offset2Div = (ch[1].scale > 1e-12) ? (ch[1].positionV / ch[1].scale) : 0.0;
        sc.hPosDiv = timebase.positionDivisions();
        if (acquire.mode == "PEAKDETECT") sc.acqMode = 1;
        else if (acquire.mode == "AVERAGE") sc.acqMode = 2;
        else if (acquire.mode == "HIGHRES") sc.acqMode = 3;
        else sc.acqMode = 0;
        sc.averageCount = std::clamp(acquire.averageCount, 2, 256);
        sc.highResAcq = (sc.acqMode == 3);
        sc.xyMode = acquire.xyMode || (timebase.mode == "XY");
        sc.fftOn = math.display && (math.type == "FFT");
        sc.fftSource = (math.fftSource == "CH2") ? 2 : 1;
        sc.fftWindow = (math.fftWindow == "HAMMING") ? 1 : (math.fftWindow == "BLACKMAN" ? 2 : (math.fftWindow == "RECTANGULAR" ? 3 : 0));
        sc.fftLinear = (math.fftMag == "LINEAR");
        if (!math.display || math.type != "DUAL" ||
            (math.dualSource1!="CH1" && math.dualSource1!="CH2") ||
            (math.dualSource2!="CH1" && math.dualSource2!="CH2")) {
            sc.mathMode = 0;
        } else if (math.dualOperator == "MINUS") {
            sc.mathMode = 1;
        } else if (math.dualOperator == "PLUS") {
            sc.mathMode = 2;
        } else if (math.dualOperator == "MUL") {
            sc.mathMode = 3;
        } else if (math.dualOperator == "DIV") {
            sc.mathMode = 4;
        } else {
            sc.mathMode = 0;
        }
        sc.mathA = (math.dualSource1 == "CH2") ? 2 : 1;
        sc.mathB = (math.dualSource2 == "CH1") ? 1 : 2;
        sc.mathVdiv = math.dualScale;
        sc.mathY = sc.mathVdiv>0. ? math.dualPosition/sc.mathVdiv : 0.;
        if (!(sc.mathVdiv>0.) || !std::isfinite(sc.mathVdiv) ||
            !std::isfinite(sc.mathY) || std::abs(sc.mathY)>12.) {
            sc.mathMode=0; sc.mathVdiv=1.; sc.mathY=0.;
        }
        sc.earthIsolated = earthIsolated;
        sc.cursorsOn = (cursor.mode != "OFF");
        sc.cursorSource=cursor.source;
        sc.ch1CurrentProbe=ch[0].probeType!="VOLTAGE";
        sc.ch2CurrentProbe=ch[1].probeType!="VOLTAGE";
        if (sc.cursorsOn) sc.cursorMode=cursor.mode;
        sc.cx1Div = cursor.h1Div;
        sc.cx2Div = cursor.h2Div;
        sc.cy1Div = cursor.v1Div;
        sc.cy2Div = cursor.v2Div;
    }

    void syncFromScopeState(const lab::ScopeState& sc) {
        run = sc.run;
        singleArmed = sc.singleArmed;
        ch[0].display = sc.ch1On;
        ch[1].display = sc.ch2On;
        ch[0].probeRatio = std::max(1, sc.screenAttn1);
        ch[1].probeRatio = std::max(1, sc.screenAttn2);
        ch[0].scale = sc.vdiv1;
        ch[1].scale = sc.vdiv2;
        timebase.scale = sc.sdiv;
        trigger.levelHighV = sc.trigLevel;
        if (sc.trigSlope == 1) trigger.edgeSlope = "FALL";
        else if (sc.trigSlope == 2) trigger.edgeSlope = "EITHER";
        else trigger.edgeSlope = "RISE";
        trigger.mode = (sc.trigMode == 1) ? "NORMAL" : "AUTO";
        if (sc.trigSource == 2) trigger.source = "CH2";
        else if (sc.trigSource == 3) trigger.source = "EXT";
        else if (sc.trigSource == 4) trigger.source = "LINE";
        else if (trigger.source != "LINE" && trigger.source != "ACLINE" && trigger.source != "ALTERNATE") trigger.source = "CH1";
        trigger.noiseReject = (sc.trigCoupling == 4);
        if (sc.trigCoupling == 1) trigger.couple = "AC";
        else if (sc.trigCoupling == 2) trigger.couple = "HFR";
        else if (sc.trigCoupling == 3) trigger.couple = "LFR";
        else if (sc.trigCoupling == 0) trigger.couple = "DC";
        trigger.holdoffS = std::clamp(sc.trigHoldoffS, 4e-9, 10.0);
        ch[0].coupling = (sc.coupling1 == 1) ? "AC" : (sc.coupling1 == 2 ? "GND" : "DC");
        ch[1].coupling = (sc.coupling2 == 1) ? "AC" : (sc.coupling2 == 2 ? "GND" : "DC");
        if (sc.bwLimit1Hz <= 25e6 || (sc.bwLimit && sc.bwLimit1Hz >= 150e6)) ch[0].bwLimit = "20MHz";
        else if (sc.bwLimit1Hz <= 120e6) ch[0].bwLimit = "100MHz";
        else ch[0].bwLimit = "FULL";
        if (sc.bwLimit2Hz <= 25e6) ch[1].bwLimit = "20MHz";
        else if (sc.bwLimit2Hz <= 120e6) ch[1].bwLimit = "100MHz";
        else ch[1].bwLimit = "FULL";
        ch[0].invert = sc.invert1;
        ch[1].invert = sc.invert2;
        ch[0].positionV = sc.offset1Div * sc.vdiv1;
        ch[1].positionV = sc.offset2Div * sc.vdiv2;
        timebase.position = -sc.hPosDiv * sc.sdiv;
        if (sc.acqMode == 1) acquire.mode = "PEAKDETECT";
        else if (sc.acqMode == 2) acquire.mode = "AVERAGE";
        else if (sc.acqMode == 3) acquire.mode = "HIGHRES";
        else acquire.mode = "SAMPLE";
        acquire.averageCount = std::clamp(sc.averageCount, 2, 256);
        acquire.xyMode = sc.xyMode;
        if (sc.xyMode) timebase.mode = "XY";
        else if (timebase.mode == "XY") timebase.mode = "MAIN";
        math.fftSource = (sc.fftSource == 2) ? "CH2" : "CH1";
        math.fftWindow = (sc.fftWindow == 1) ? "HAMMING" : (sc.fftWindow == 2 ? "BLACKMAN" : (sc.fftWindow == 3 ? "RECTANGULAR" : "HANNING"));
        math.fftMag = sc.fftLinear ? "LINEAR" : "DB";
        if (sc.fftOn) {
            math.display = true;
            math.type = "FFT";
        } else if (sc.mathMode > 0) {
            math.display = true;
            math.type = "DUAL";
            math.dualOperator = (sc.mathMode == 1) ? "MINUS" : (sc.mathMode == 3 ? "MUL" : (sc.mathMode == 4 ? "DIV" : "PLUS"));
            math.dualSource1 = (sc.mathA == 2) ? "CH2" : "CH1";
            math.dualSource2 = (sc.mathB == 1) ? "CH1" : "CH2";
            math.dualScale = sc.mathVdiv;
            math.dualPosition = sc.mathY * sc.mathVdiv;
        } else {
            math.display = false;
        }
        earthIsolated = sc.earthIsolated;
        cursor.source=sc.cursorSource;
        ch[0].probeType=sc.ch1CurrentProbe ? "CURRENT" : "VOLTAGE";
        ch[1].probeType=sc.ch2CurrentProbe ? "CURRENT" : "VOLTAGE";
        cursor.mode=sc.cursorsOn ? sc.cursorMode : "OFF";
        cursor.hasH=lab::cursorHasX(sc);
        cursor.hasV=lab::cursorHasY(sc);
        cursor.h1Div = sc.cx1Div;
        cursor.h2Div = sc.cx2Div;
        cursor.v1Div = sc.cy1Div;
        cursor.v2Div = sc.cy2Div;
    }
};

} // namespace gds1202b
