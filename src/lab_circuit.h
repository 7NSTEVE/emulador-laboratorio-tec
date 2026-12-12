#pragma once
// lab_circuit — modelo unificado de mesa de laboratorio del TEC (C++23 STL puro).
// Comparte topología de protoboard, presets de prácticas, cadena metrológica de
// instrumentos (GDS-1202B, GDM-8341, Hantek HDG3000B serie, GW Instek GPE-2323)
// y diagnósticos térmicos entre lab_cli, lab_3d (Qt Quick 3D) y el servidor MCP.
#include "engine.h"
#include <expected>

#if __cplusplus <= 202002L || !defined(__cpp_lib_expected) || __cpp_lib_expected < 202202L
#error "labengine requires C++23 with std::expected; on MSVC also use /Zc:__cplusplus"
#endif
#include <map>
#include <string>
#include <vector>

namespace lab {

struct BenchComp {
    std::string id;
    std::string kind;   // "R","C","CP","L","D","ZENER","LED","POT","NTC","LDR","FUSE","SW","BJT_NPN","BJT_PNP","NMOS","OPAMP","NE555","LM3914","GATE"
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
    double param2 = 0.0;        // parámetro secundario (Vz, betaF, Vth, SW cerrado=1/abierto=0, Av)
    std::string subtype;        // p. ej. "1N4004","1N4733A","2N2222","2N3906","2N7000","LM741","NE555","AND","NAND"
};

struct BenchWire {
    std::string id;
    std::string a, b;
    int color = 0; // 0 rojo, 1 negro, 2 amarillo, 3 verde, 4 azul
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
    std::string wave = "sine"; // sine, square, triangle, ramp, noise
    double freq = 1000.0;
    double vpp = 5.0;
    double offset = 0.0;
    double phaseDeg = 0.0;
    double duty = 0.5;
    bool load50 = false;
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
    int trigSlope = 0;  // 0 = Rising, 1 = Falling
    int trigMode = 0;   // 0 = Auto, 1 = Normal
    int trigSource = 1; // 1 = CH1, 2 = CH2
    int coupling1 = 0;  // 0 DC, 1 AC, 2 GND
    int coupling2 = 0;
    bool bwLimit = false;
    bool invert1 = false;
    bool invert2 = false;
    double offset1Div = 0.0;
    double offset2Div = 0.0;
    double hPosDiv = 0.0;
    bool highResAcq = false;
    int acqMode = 0; // 0=Sample, 1=PeakDetect, 2=Average, 3=HighRes
    bool xyMode = false; // Modo XY (Lissajous / curva I-V de diodo Lab 7B y Lab 9)
    bool measureMenu = false;
    bool fftOn = false;
    int mathMode = 0; // 0 off, 1 CH1-CH2, 2 CH1+CH2, 3 CH1*CH2 (after each channel ADC)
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
};

struct DmmState {
    std::string mode = "DCV"; // DCV, ACV, DCI, ACI, OHM, CONT, DIODE, CAP, FREQ
    double manualFullScale = 0.0; // 0 = AUTO
    bool hold = false;
    double holdPct = 1.0;
    // Physical input is independent of the measurement selected on the panel.
    bool lowJack = false;
    bool fuseOpen = false;
    std::string secondary; // only simultaneous V/Hz combinations, no fabricated current jack
    bool rel = false;
    double relRef = 0.0;
    bool minMaxActive = false;
    double minVal = 1e30;
    double maxVal = -1e30;
    double dbmRefOhms = 600.0; // referencia dBm GDM-8341 (50..10000 Ohm, defecto 600 Ohm)
    std::string probeR;
    std::string probeB;
};

struct LabBenchState {
    int presetId = 0;
    double sensorC = 25.; // common imposed bead temperature, no thermal feedback
    double lightLux = 500.; // iluminación ambiente para LDR (lux)
    int opMode = 1; // 0 Real, 1 Aprendizaje, 2 Diagnóstico
    std::string solverBackend = "mna"; // "mna" | "ngspice" | "crosscheck"
    std::string tecLabId; // p. ej. "lab1".."lab10", "proyecto1_lm3914"
    std::vector<BenchComp> comps;
    std::vector<BenchWire> wires;
    PsuState psu;
    GenState gen;
    GenState gen2 = []{ GenState g; g.on = false; return g; }();
    bool genPower = true;
    ScopeState scope;
    DmmState dmm;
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
    double cursorDeltaV = 0.0;
    // Gen Hantek
    std::vector<double> genPreview, genPreview2;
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
};

std::string rawNetOfEndpoint(const std::string& key);
std::string endpointLabel(const std::string& key);
LabBenchState makePresetBench(int presetId);
double ntcResistance(double r25, double celsius);
double ldrResistance(double rAt10Lux, double lux);
void evaluateScopeMath(const ScopeState& sc, LabBenchOutput& out);
LabBenchOutput solveBench(const LabBenchState& st); // pure snapshot without latching faults
LabBenchOutput advanceBench(LabBenchState& st); // settle latched classroom faults, then re-solve
bool replaceVirtualFuse(LabBenchState& st);
bool replaceVirtualCap(LabBenchState& st, const std::string& id);
bool repairComponent(LabBenchState& st, const std::string& id);
int repairAllFaults(LabBenchState& st);
std::string benchOutputToJson(const LabBenchState& st, const LabBenchOutput& out);
// Parse into a new state. A failure never mutates the running experiment.
[[nodiscard]] std::expected<LabBenchState, std::string> parseBenchStateJson(const std::string& jsonText);
// Compatibility entry point for existing C++ clients.
bool loadBenchStateFromJson(const std::string& jsonText, LabBenchState& outState, std::string& err);
std::string benchStateToJson(const LabBenchState& st);
std::string exportBenchSpiceNetlist(const LabBenchState& st);
std::string scopeOutputToCsv(const LabBenchState& st, const LabBenchOutput& out);

} // namespace lab
