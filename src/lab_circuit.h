#pragma once
// lab_circuit — modelo unificado de mesa de laboratorio del TEC (C++23 STL puro).
// Comparte topología de protoboard, presets de prácticas, cadena metrológica de
// instrumentos (GDS-1202B, GDM-8341, Hantek HDG3000B serie, GW Instek GPE-2323)
// y diagnósticos térmicos entre lab_cli, lab_3d (Qt Quick 3D) y el servidor MCP.
#include "engine.h"
#include "instruments/gds1202b/GdsTriggerCounter.h"
#include <expected>
#include <cmath>
#include <string_view>

#if __cplusplus <= 202002L || !defined(__cpp_lib_expected) || __cpp_lib_expected < 202202L
#error "labengine requires C++23 with std::expected; on MSVC also use /Zc:__cplusplus"
#endif
#include <map>
#include <string>
#include <vector>

namespace lab {

struct BenchComp {
    std::string id;
    std::string kind;   // "R","C","CP","L","D","ZENER","LED","POT","NTC","LDR","FUSE","SW","BJT_NPN","BJT_PNP","NMOS","PMOS","OPAMP","NE555","LM3914","GATE","VCVS","VCCS","CCVS","CCCS","TRAFO","SCR","PV_PANEL"
    std::string a, b;   // "H:c:r" | "RAIL:idx:row" | "BP:0..2" | "ARD:D0..A5" | terminal
    double nominal = 1000.0;
    double tolPct = 1.0;
    double actual = 1000.0;
    double esr = 0.2;
    double potPos = 0.5; // 0..1 para POT
    std::string tag;
    std::string lifted;   // "a" / "b": retained physical position, no electrical contact
    bool pinADisconnected = false;
    bool pinBDisconnected = false;
    std::string failure;  // latched persistent damage: "reverse"|"overvoltage"|"burned"|"led_burned"|"fuse_blown"
    double ratingV = 10.;
    std::string ledHex = "#F13E36";
    // Extensiones Fases 4-5 (multi-terminal, ratings térmicos/corriente y submodelos reales)
    std::string c, d, e;        // 3er/4to/5to terminal (wiper POT, C/B/E, D/G/S, +/-/Out/Vcc/Vee)
    double ratedPowerW = 0.25;  // potencia nominal térmica (W); 0.01 W para LED Lab 9, 0.5 W para RL Lab 10
    double ratingA = 1.0;       // corriente máxima nominal (A); p. ej. 1.0 A fusible Lab 9, 0.03 A LED
    double param2 = 0.0;        // Vz, betaF, Vth, SW cerrado=1/abierto=0, Av, o fondo de escala A (R/GALVANOMETER)
    std::string subtype;        // p. ej. "1N4004","1N4733A","2N2222","2N3906","2N7000","LM741","NE555","AND","NAND"
    // Optical threshold only, independent of the diode I-V and damage ratings.
    // Zero keeps the legacy continuous brightness law.
    double ledOnCurrentA = 0.0;
    static bool validLedOnCurrent(double a) { return std::isfinite(a) && a >= 0.0 && a <= 1.0; }
};

struct BenchWire {
    std::string id;
    std::string a, b;
    int color = 0; // 0 rojo, 1 negro, 2 amarillo, 3 verde, 4 azul
    std::string bendGuide{}; // optional board coordinate for the sleeve, never a third terminal
};

struct PsuState {
    // GPE-2323 manual pp.45-46: 3.200 A is LCD full scale, not the supply rating.
    // Retain the simulator's 10 mA minimum until the solver models true zero limit.
    static constexpr double ratedA = 3.0;
    static constexpr double limitA(double a) {
        return !(a >= .01) ? .01 : (a > ratedA ? ratedA : a);
    }
    bool on = true;              // Interruptor principal OUTPUT (GW Instek GPE-2323)
    bool ch1On = true;           // Salida canal 1 activa
    bool ch2On = true;           // Salida canal 2 activa
    int mode = 0;                // 0 = Independent, 1 = Series (CH1+..CH2-), 2 = Parallel (CH1+||CH2+)
    double voltage = 10.0;       // CH1 Set V [0..32.0 V]
    double ilimit = 0.5;         // CH1 Set I [0.01..3.0 A]
    double ch2Voltage = 5.0;     // CH2 Set V [0..32.0 V]
    double ch2Ilimit = 0.5;      // CH2 Set I [0.01..3.0 A]
    double rippleVrms = 0.0;     // rizado no ideal opcional (p. ej. 0.002 Vrms GPE-2323)
};

struct GenState {
    bool on = true;
    std::string wave = "sine"; // sine, square, triangle, ramp, pulse, noise
    double freq = 1000.0;
    double vpp = 5.0;
    double offset = 0.0;
    double phaseDeg = 0.0;
    double duty = 0.5;
    bool load50 = false;
    // Modulación, barrido, ráfaga, disparo, simetría, flancos, Arb y armónicos (Hantek HDG3000B)
    std::string modMode = "none"; // "none","am","dsbam","fm","pm","ask","fsk","3fsk","4fsk","psk","bpsk","qpsk","osk","pwm"
    std::string modShape = "sine"; // "sine","square","ramp","noise"
    double modFreqHz = 100.0;
    double modDepthPct = 50.0;
    double fmDevHz = 100.0;
    double pmDevDeg = 90.0;
    double fskHopFreqHz = 2000.0;
    double fskHop2FreqHz = 3000.0;
    double fskHop3FreqHz = 4000.0;
    double askAmpVpp = 1.0;
    double oskTimeS = 0.005;
    double pwmDevDuty = 0.2;
    double rampSymmetry = 1.0; // [0..1]; 1.0 preserva diente de sierra por defecto
    double leadEdgeS = 0.0;
    double trailEdgeS = 0.0;
    bool sweepOn = false;
    bool sweepLog = false;
    double sweepStartHz = 100.0;
    double sweepStopHz = 1000.0;
    double sweepTimeS = 0.01;
    double sweepRetTimeS = 0.0;
    double sweepHoldTimeS = 0.0;
    double sweepMarkHz = 500.0;
    bool burstOn = false;
    int burstCycles = 3;
    double burstPeriodS = 0.01;
    double burstPhaseDeg = 0.0;
    std::string burstMode = "TRIG"; // "TRIG" | "INF" | "GAT"
    bool gatePolarityPos = true;
    std::string trigSource = "INT"; // "INT", "EXT", "BUS", "MAN"
    int manualTrigSeq = 0;
    std::string arbPreset = "sinc"; // "sinc","expfall","exprise","ecg","gauss","haversine","lorentz","dualtone"
    int harmonicOrder = 3;
    std::string harmonicType = "ALL"; // "ALL","EVEN","ODD"
    double harmonicAmpRatio = 0.3;
    double harmonicPhaseDeg = 0.0;
    bool syncOut = false;
};

struct ScopeState {
    bool run = true;
    bool singleArmed = false;
    bool ch1On = true;
    bool ch2On = false;
    std::string probe1 = "off"; // "off", "bnc" (14pF), "1x" (46pF), "10x" (10pF)
    std::string probe2 = "off";
    int screenAttn1 = 1;
    int screenAttn2 = 1;
    double vdiv1 = 2.0;
    double vdiv2 = 2.0;
    double sdiv = 0.001;
    double trigLevel = 0.0;
    int trigSlope = 0;  // 0 = Rising, 1 = Falling, 2 = Either
    int trigMode = 0;   // 0 = Auto, 1 = Normal
    int trigSource = 1; // 1 = CH1, 2 = CH2, 3 = EXT, 4 = LINE
    int trigCoupling = 0; // 0 = DC, 1 = AC, 2 = HFRej, 3 = LFRej, 4 = NoiseRej
    double trigHoldoffS = 0.0; // 4 ns .. 10 s
    int trigType = 0;   // 0 = Edge, 1 = PulseWidth, 2 = Video, 3 = Delay, 4 = Runt, 5 = Timeout
    double trigPulseWidthS = 1e-4;
    int coupling1 = 0;  // 0 DC, 1 AC, 2 GND
    int coupling2 = 0;
    bool bwLimit = false;
    double bwLimit1Hz = 200e6; // GDS-1202B CH1 analog BW: 20e6, 100e6, 200e6 (FULL)
    double bwLimit2Hz = 200e6; // GDS-1202B CH2 analog BW: 20e6, 100e6, 200e6 (FULL)
    bool invert1 = false;
    bool invert2 = false;
    double offset1Div = 0.0;
    double offset2Div = 0.0;
    double hPosDiv = 0.0;
    bool highResAcq = false;
    int acqMode = 0; // 0=Sample, 1=PeakDetect, 2=Average, 3=HighRes
    int averageCount = 4; // 2..256 en modo Average
    bool xyMode = false; // Modo XY (Lissajous / curva I-V de diodo Lab 7B y Lab 9)
    bool measureMenu = false;
    bool fftOn = false;
    int fftSource = 1;  // 1 = CH1, 2 = CH2
    int fftWindow = 0;  // 0=Hanning, 1=Hamming, 2=Blackman, 3=Rectangular
    bool fftLinear = false; // false=dB, true=Vrms
    int mathMode = 0; // 0 off, 1 CH1-CH2, 2 CH1+CH2, 3 CH1*CH2, 4 CH1/CH2 (after each channel ADC)
    int mathA = 1, mathB = 2;
    double mathVdiv = 1., mathY = 0.;
    bool earthIsolated = false; // Modelo transformador de aislamiento / sonda diferencial (NUNCA desconectar PE física)
    bool cursorsOn = false;
    double cx1Div = -2.0;
    double cx2Div = 2.0;
    double cy1Div = -1.0;
    double cy2Div = 1.0;
    std::string tip1, gnd1;
    std::string tip2, gnd2;
    // Old documents displayed both line pairs, using CH1 even with Math ON.
    std::string cursorSource = "CH1"; // CH1, CH2, MATH; independent of trigSource
    std::string cursorMode = "BOTH"; // axes to restore when cursorsOn is true
    bool ch1CurrentProbe = false, ch2CurrentProbe = false;
    // Customizable trace display colors (EL-2110 Lab 9 §5.15; defaults match GDS-1202B)
    std::string ch1ColorHex = "#ffe050";
    std::string ch2ColorHex = "#62d3ff";
    std::string mathColorHex = "#ff91cf";
};

inline bool isCursorSource(std::string_view id) {
    return id=="CH1" || id=="CH2" || id=="MATH";
}
inline bool isCursorMode(std::string_view mode) {
    return mode=="BOTH" || mode=="HORIZONTAL" || mode=="VERTICAL";
}
inline bool cursorHasX(const ScopeState& s) {
    return s.cursorsOn && (s.cursorMode=="HORIZONTAL" || s.cursorMode=="BOTH");
}
inline bool cursorHasY(const ScopeState& s) {
    return s.cursorsOn && (s.cursorMode=="VERTICAL" || s.cursorMode=="BOTH");
}

// Display positions are grid divisions; physical coordinates are relative
// to this trace's zero. A common offset cancels in a signed difference.
struct CursorAxis {
    double scale=0., zeroDiv=0.;
    bool squared=false;
    const char* error="unsupported_axis";
    explicit operator bool() const { return error==nullptr; }
    double value(double div) const { return (div-zeroDiv)*scale; }
    double position(double valueY) const { return valueY/scale+zeroDiv; }
    double delta(double first, double second) const { return (second-first)*scale; }
};

inline CursorAxis cursorAxis(const ScopeState& s) {
    auto invalid=[](const char* why){return CursorAxis{0.,0.,false,why};};
    if (s.xyMode || s.fftOn) return invalid("unsupported_domain");
    if (!isCursorSource(s.cursorSource)) return invalid("invalid_source");
    const bool isMath=s.cursorSource=="MATH";
    const bool first=s.cursorSource=="CH1";
    if (isMath && (s.mathMode<1 || s.mathMode>4)) return invalid("math_off");
    if (isMath && ((s.mathA!=1 && s.mathA!=2) || (s.mathB!=1 && s.mathB!=2)))
        return invalid("invalid_math_inputs");
    // evaluateScopeMath requires both displayed input channels.
    if (((first || isMath) && !s.ch1On) || ((!first || isMath) && !s.ch2On))
        return invalid("channel_off");
    if (((first || isMath) && s.ch1CurrentProbe) || ((!first || isMath) && s.ch2CurrentProbe))
        return invalid("unsupported_probe_unit");
    const double scale=isMath?s.mathVdiv:(first?s.vdiv1:s.vdiv2);
    const double origin=isMath?s.mathY:(first?s.offset1Div:s.offset2Div);
    if (!(scale>0.) || !std::isfinite(scale) || !std::isfinite(origin) ||
        !std::isfinite((std::abs(origin)+8.)*scale)) return invalid("invalid_scale");
    return {scale,origin,isMath && s.mathMode==3,nullptr};
}

struct DmmState {
    std::string mode = "DCV"; // DCV, ACV, DCI, ACI, OHM, CONT, DIODE, CAP, FREQ
    double manualFullScale = 0.0; // 0 = AUTO
    bool hold = false;
    double holdPct = 1.0;
    // Physical input is independent of the measurement selected on the panel.
    bool lowJack = false;        // Borne 0.5 A (mA/uA, fusible T0.5A)
    bool highJack = false;       // Borne 10 A / MAX 12 A (shunt 0.01 Ohm, fusible 12 A)
    bool fuseOpen = false;       // Fusible 0.5 A abierto
    bool fuse12AOpen = false;    // Fusible 12 A abierto
    std::string secondary;       // Lectura dual 2ND (mismo borne)
    bool rel = false;
    double relRef = 0.0;
    bool minMaxActive = false;
    double minVal = 1e30;
    double maxVal = -1e30;
    double dbmRefOhms = 600.0;   // referencia dBm GDM-8341 (2..8000 Ohm, defecto 600 Ohm)
    char detRate = 'M';          // SENSe:DETector:RATE: 'S' (Slow), 'M' (Medium), 'F' (Fast)
    bool highInputZ = false;     // MENU -> MEAS -> INPUT R: >10 GOhm en 500 mV y 5 V DCV
    double contThresholdOhms = 10.0; // MENU -> MEAS -> CONT: 1..1000 Ohm (defecto 10 Ohm)
    std::string freqInJack = "VOLT"; // MENU -> MEAS -> INJACK: "VOLT" | "500mA" | "10A"
    bool trigExt = false;        // SHIFT + TRIG (INT/EXT): disparo manual/externo
    int vfdLight = 5;            // MENU -> SYSTEM -> LIGHT: 1..5 brillo VFD
    std::string beepMode = "PASS"; // MENU -> SYSTEM -> BEEP: "PASS" | "FAIL" | "OFF"
    std::string scpiLang = "NORM"; // MENU -> SYSTEM -> LANG: "NORM" | "COMP"
    int usbBaud = 115200;        // MENU -> I/O -> USB
    bool remoteMode = false;     // RMT activo vía SCPI; 2ND/LOCAL vuelve a modo local
    std::string probeR;
    std::string probeB;
};

// Optional second instrument for experiments that require a separate series ammeter.
// This is an independent DCI-only 50 mA / 1 Ω instrument, not the primary GDM's 2ND display.
struct Dmm2State {
    bool installed = false;
    bool fuseOpen = false;
    std::string probeR;
    std::string probeB;
};

struct LabBenchState {
    int presetId = 0;
    double sensorC = 25.; // common imposed bead temperature, no thermal feedback
    double lightLux = 500.; // iluminación ambiente para LDR (lux)
    double irradianceWm2 = 1000.; // irradiancia solar para PV_PANEL (W/m^2)
    int opMode = 1; // 0 Real, 1 Aprendizaje, 2 Diagnóstico
    std::string solverBackend = "mna"; // "mna" | "ngspice" | "crosscheck"
    bool transistorLevelIcs = false;   // opt-in: expand OPAMP (20-BJT/16-T), GATE (CMOS), NE555 (23-BJT), LM3914 (24-BJT), REGULATOR & ANALOG_SWITCH to transistor netlist in MNA
    std::string tecLabId; // p. ej. "lab1".."lab10", "proyecto1_lm3914"
    std::vector<BenchComp> comps;
    std::vector<BenchWire> wires;
    PsuState psu;
    GenState gen;
    GenState gen2 = []{ GenState g; g.on = false; return g; }();
    bool genPower = true;
    bool genCounterOn = false;       // HDG3000B Utility -> Counter (0.1 Hz .. 80 MHz)
    double genCounterGateS = 0.1;
    bool genCounterAcCoupling = true;
    bool genCounterHfReject = false;
    bool genClockExt = false;        // Utility -> System -> Clock Src (Int / Ext 10 MHz)
    bool genStartupLast = false;     // Utility -> System -> Startup (Default / Last)
    int genBrightness = 5;           // Utility -> System -> Intensity (1..5)
    ScopeState scope;
    DmmState dmm;
    Dmm2State dmm2;
    // Acoplamiento eléctrico directo con pines del Arduino Uno virtual ("ARD:D0".."ARD:A5","ARD:5V","ARD:GND")
    std::map<std::string, double> externalPinVoltages;
    std::map<std::string, double> externalPinResistances;
};

struct CompDiag {
    std::string id;
    double voltageV = 0.0;
    double currentA = 0.0;
    ThermalResult thermal;
    bool reverseCap = false;
    bool openBranch = false;
    double ledLight = 0.;
    double sensorOhms = 0.;
};

struct SolverCheckInfo {
    std::string requested = "mna";
    std::string active = "mna";
    bool ngspiceAvailable = false;
    bool fallbackUsed = false;
    std::string ngspiceVersion;
    std::string ngspiceDllPath;
    std::string solverError;
    bool crosscheckRan = false;
    double maxAbsDiffV = 0.0;
    double rmsDiffV = 0.0;
    double maxRelPct = 0.0;
    bool within1Pct = true;
};

struct LabBenchOutput {
    bool ok = false;
    SolverCheckInfo solverCheck;
    Solution dc;
    TransientResult tr;
    // PSU GW Instek GPE-2323 (Dual 0-32V / 3A)
    bool psuConnected = false;
    bool psuCh1Connected = false;
    bool psuCh2Connected = false;
    bool psuCC = false;
    bool psuCh2CC = false;
    double psuVout = 0.0;
    double psuIout = 0.0;
    double psuCh2Vout = 0.0;
    double psuCh2Iout = 0.0;
    double psuSeriesVout = 0.0;
    // DMM GDM-8341
    bool dmmConnected = false;
    bool jackMismatch = false;
    bool sharedGround = false;
    double shuntRms = 0.;
    DmmReading dmmMain;
    DmmReading dmmSub;
    double dmmRawV = 0.0;
    bool dmm2Connected = false;
    DmmReading dmm2Main{.formatted="----", .unit="mA", .rangeLabel="50 mA", .fullScale=.05, .shuntOhms=1.};
    double dmm2RawA = 0.0;      // signed DC current in the auxiliary shunt, before display rounding
    double dmm2ShuntRms = 0.0;  // max of |I_DC| and transient RMS for the educational fuse
    // Scope GDS-1202B (H01 + H07: separación estricta nodo vs entrada vs pantalla)
    ScopeAcqResult ch1Acq;
    ScopeAcqResult ch2Acq;
    FFTResult ch1Fft;
    // Simultaneous inputs before conditioning, for independent numerical QA only.
    std::vector<double> physical1, physical2;
    std::vector<double> mathSamples;
    TraceStats mathStats;
    ScopeAcqResult mathAcq;
    bool phaseValid = false;
    double phase21Deg = 0.;
    bool ch1Connected = false;
    bool ch2Connected = false;
    double ch1InputDc = 0.0;
    double ch2InputDc = 0.0;
    double ch1DisplayedDc = 0.0;
    double ch2DisplayedDc = 0.0;
    double ch1Dc = 0.0;
    double ch2Dc = 0.0;
    double nodeMidVoltage = 0.0;
    std::string nodeMidLabel;
    double dt = 0.0;
    double cursorDeltaT = 0.0;
    double cursorFreqHz = 0.0;
    double cursorDeltaV = 0.0; // legacy: only valid when cursorYValid && !cursorSquared
    double cursorDeltaY = 0.0; // typed scalar: V or V^2
    bool cursorTimeValid=false, cursorFreqValid=false, cursorYValid=false, cursorSquared=false;
    std::string cursorStatus = "off";
    // Gen Hantek
    std::vector<double> genPreview, genPreview2;
    bool genCounterValid = false;
    double genCounterHz = 0.0;
    double genCounterPeriodS = 0.0;
    double genCounterDutyPct = 50.0;
    bool triggerCrossed = false; // real raw crossing, before ADC noise or auto-trigger
    // Divisor telemetry (cuando aplica R1/R2)
    bool hasDivisor = false;
    double divNoLoadV = 0.0;
    double divLoadErrPct = 0.0;
    // Diagnósticos
    std::map<std::string, double> netVolts;
    std::vector<CompDiag> compDiags;
    std::vector<std::string> warnings;
    // Modo XY y retorno eléctrico hacia pines externos (Arduino Uno)
    std::vector<std::pair<double, double>> xyPoints;
    std::map<std::string, double> externalPinMeasuredV;
    std::map<std::string, double> externalPinMeasuredI;
    gds1202b::TriggerCounterReading triggerCounter; // GDS F Counter, separado de MEASURE
};

std::string rawNetOfEndpoint(const std::string& key);
std::string endpointLabel(const std::string& key);
LabBenchState makePresetBench(int presetId);
double ntcResistance(double r25, double celsius);
double ldrResistance(double rAt10Lux, double lux);
void evaluateScopeMath(const ScopeState& sc, LabBenchOutput& out);
void evaluateScopeCursors(const ScopeState& sc, LabBenchOutput& out);
LabBenchOutput solveBench(const LabBenchState& st); // pure snapshot without latching faults
LabBenchOutput advanceBench(LabBenchState& st); // settle latched classroom faults, then re-solve
bool validDmm2Endpoint(std::string_view endpoint); // canonical breadboard contact; empty means unplugged
bool dmm2ElementIdReserved(std::string_view id);   // shared with SPICE name normalization
bool canReplaceDmm2Fuse(const LabBenchState& st);
bool replaceDmm2Fuse(LabBenchState& st);
// A simulated AC voltage trace must not silently use a current clamp,
// a grounded input or a hidden channel. This only selects a measurement;
// disabling display does not remove the probe load from the circuit.
inline const char* acVoltageProbeError(const ScopeState& s, int channel) {
    if (channel != 1 && channel != 2) return "Canal de tensión desconocido.";
    const bool first = channel == 1;
    if ((first ? s.tip1 : s.tip2).empty()) return "La punta elegida está desconectada. Conéctela o elija otra salida.";
    if (first ? s.ch1CurrentProbe : s.ch2CurrentProbe) return "Elija una punta de tensión, no una pinza de corriente.";
    if (!(first ? s.ch1On : s.ch2On)) return "El canal está apagado. Actívelo o elija otra salida.";
    if ((first ? s.probe1 : s.probe2) == "off") return "La sonda está desactivada. Conecte una punta de tensión.";
    if ((first ? s.coupling1 : s.coupling2) == 2) return "Acoplamiento GND. Elija DC o AC para medir tensión.";
    return nullptr;
}

// Describes the solver that actually produced the samples. A requested
// ngspice sweep can fall back to MNA; failed runs have no successful backend.
struct BenchAcProvenance {
    std::string backend;
    std::string fallbackReason;
    std::string sourceId;
    std::string outputEndpoint;
    std::string referenceNode;
};
AcSweepResult solveBenchAC(const LabBenchState& st,
                           double fStartHz = 10.0,
                           double fStopHz = 1e6,
                           int pointsPerDecade = 20,
                           const std::string& outputEndpoint = "",
                           bool useNgspice = false,
                           BenchAcProvenance* provenance = nullptr);
struct BenchVnaPoint { double freqHz; std::complex<double> s11, s21; };
struct BenchVnaSweep {
    static constexpr const char* model = "bench.vna.passive50/1";
    bool ok = false;
    std::string error;
    std::vector<BenchVnaPoint> points;
};
BenchVnaSweep solveBenchVnaPassive50(const LabBenchState& st,
                                   const std::string& port1, const std::string& port2,
                                   const std::string& common, double startHz, double stopHz);
// A single loose end prevents a reading, but is not a fully detached meter.
bool dmmProbesDetached(const LabBenchState& st);
bool canReplaceVirtualFuse(const LabBenchState& st);
bool replaceVirtualFuse(LabBenchState& st);
bool replaceVirtualCap(LabBenchState& st, const std::string& id);
// Meter fuses have independent probe interlocks; this guard is only for board parts.
bool canRepairBoardFaults(const LabBenchState& st);
bool repairComponent(LabBenchState& st, const std::string& id);
int repairAllFaults(LabBenchState& st);
std::string benchOutputToJson(const LabBenchState& st, const LabBenchOutput& out);
// Parse into a new state. A failure never mutates the running experiment.
[[nodiscard]] std::expected<LabBenchState, std::string> parseBenchStateJson(const std::string& jsonText);
// Compatibility entry point for existing C++ clients.
bool loadBenchStateFromJson(const std::string& jsonText, LabBenchState& outState, std::string& err);
std::string benchStateToJson(const LabBenchState& st);
std::string exportBenchSpiceNetlist(const LabBenchState& st);
enum class ScopeCsvKind { Display, Synchronous };
std::string scopeOutputToCsv(const LabBenchState& st, const LabBenchOutput& out,
                             ScopeCsvKind kind=ScopeCsvKind::Display);

} // namespace lab
