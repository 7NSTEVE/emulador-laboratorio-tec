#pragma once
// lab_circuit — modelo unificado de mesa de laboratorio del TEC (C++17 STL puro).
// Comparte topología de protoboard, presets de prácticas, cadena metrológica de
// instrumentos (GDS-1202B, GDM-8341, Hantek HDG3000B serie, PSU provisional)
// y diagnósticos térmicos entre lab_cli, lab_3d (Qt Quick 3D) y el servidor MCP.
#include "engine.h"
#include <map>
#include <string>
#include <vector>

namespace lab {

struct BenchComp {
    std::string id;
    std::string kind;   // "R", "C", "L", "D", "POT"
    std::string a, b;   // "H:c:r" | "RAIL:idx:row" | "BP:0..2" | terminal
    double nominal = 1000.0;
    double tolPct = 1.0;
    double actual = 1000.0;
    double esr = 0.2;
    double potPos = 0.5; // 0..1 para POT
    std::string tag;
};

struct BenchWire {
    std::string id;
    std::string a, b;
    int color = 0; // 0 rojo, 1 negro, 2 amarillo, 3 verde, 4 azul
};

struct PsuState {
    bool on = true;
    double voltage = 10.0;
    double ilimit = 0.5;
    bool provisional = true; // Referencia provisional (modelo real pendiente)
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
    bool ch1On = true;
    bool ch2On = false;
    std::string probe1 = "off"; // "off", "1x", "10x"
    std::string probe2 = "off";
    int screenAttn1 = 1;
    int screenAttn2 = 1;
    double vdiv1 = 2.0;
    double vdiv2 = 2.0;
    double sdiv = 0.001;
    double trigLevel = 0.0;
    int coupling1 = 0; // 0 DC, 1 AC, 2 GND
    int coupling2 = 0;
    bool bwLimit = false;
    bool measureMenu = false;
    bool fftOn = false;
    std::string tip1, gnd1;
    std::string tip2, gnd2;
};

struct DmmState {
    std::string mode = "DCV"; // DCV, ACV, DCI, ACI, OHM, CONT, DIODE, CAP, FREQ
    double manualFullScale = 0.0; // 0 = AUTO
    bool hold = false;
    bool rel = false;
    double relRef = 0.0;
    std::string probeR;
    std::string probeB;
};

struct LabBenchState {
    int presetId = 0;
    int opMode = 1; // 0 Real, 1 Aprendizaje, 2 Diagnóstico
    std::vector<BenchComp> comps;
    std::vector<BenchWire> wires;
    PsuState psu;
    GenState gen;
    ScopeState scope;
    DmmState dmm;
};

struct CompDiag {
    std::string id;
    double voltageV = 0.0;
    double currentA = 0.0;
    ThermalResult thermal;
    bool reverseCap = false;
};

struct LabBenchOutput {
    bool ok = false;
    Solution dc;
    TransientResult tr;
    // PSU
    bool psuConnected = false;
    bool psuCC = false;
    double psuVout = 0.0;
    double psuIout = 0.0;
    // DMM GDM-8341
    bool dmmConnected = false;
    DmmReading dmmMain;
    DmmReading dmmSub;
    double dmmRawV = 0.0;
    // Scope GDS-1202B
    ScopeAcqResult ch1Acq;
    ScopeAcqResult ch2Acq;
    FFTResult ch1Fft;
    double ch1Dc = 0.0;
    double ch2Dc = 0.0;
    double dt = 0.0;
    // Gen Hantek
    std::vector<double> genPreview;
    // Divisor telemetry (cuando aplica R1/R2)
    bool hasDivisor = false;
    double divNoLoadV = 0.0;
    double divLoadErrPct = 0.0;
    // Diagnósticos
    std::map<std::string, double> netVolts;
    std::vector<CompDiag> compDiags;
    std::vector<std::string> warnings;
};

std::string rawNetOfEndpoint(const std::string& key);
std::string endpointLabel(const std::string& key);
LabBenchState makePresetBench(int presetId);
LabBenchOutput solveBench(const LabBenchState& st);
std::string benchOutputToJson(const LabBenchState& st, const LabBenchOutput& out);
bool loadBenchStateFromJson(const std::string& jsonText, LabBenchState& outState, std::string& err);
std::string benchStateToJson(const LabBenchState& st);

} // namespace lab
