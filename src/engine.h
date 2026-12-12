#pragma once
// Motor eléctrico del emulador de laboratorio del TEC (ver ELECTRICAL_ENGINE.md).
//  - Análisis nodal modificado (MNA), eliminación gaussiana con pivoteo parcial.
//  - DC: capacitores abiertos, inductores conductancia 1e5 S, diodos Newton-Raphson.
//  - Transitorio: backward-Euler para C y L, fuentes variables por paso.
//  - Fuentes con límite (CV/CC): re-solución como fuente de corriente al limitar.
//  - Gmin=1e-12 S a tierra por nodo (como SPICE) para nodos flotantes.
//  - Cadena metrológica: adquisición ADC 8-bit/acoplamiento/BW (GDS-1202B),
//    FFT, cuantización 50,000 cuentas/shunt real (GDM-8341) y red térmica.
// Convención: corriente de elemento fluye a -> b. En una fuente de voltaje, la
// corriente "entregada" al circuito por el terminal a es -branch (variable MNA).
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace lab {

struct SourceDesc {
    enum class Type { Dc, Step, Sine, Square, Triangle, Ramp, Noise, Pulse };
    Type type = Type::Dc;
    double value = 0.0;   // Dc
    double v0 = 0.0, v1 = 0.0, t0 = 0.0;  // Step
    double vpp = 0.0, freq = 1000.0, offset = 0.0, phaseDeg = 0.0, duty = 0.5; // ondas
    int seed = 1;         // Noise (determinista)
    double rippleVrms = 0.0; // rizado opcional no ideal (p. ej. 2 mVrms GPE-2323)
};

struct Element {
    std::string id;
    enum class Kind {
        Resistor, Capacitor, Inductor, Diode, VSource, ISource,
        Zener, BjtNpn, BjtPnp, Nmos, OpAmp, Ne555, LogicGate
    } kind;
    std::string a, b;
    double R = 0.0, C = 0.0, L = 0.0;       // por kind
    double Is = 2.52e-9, n = 1.752;         // diodo (1N4148 por defecto)
    double I = 0.0;                          // ISource
    SourceDesc source;                       // VSource
    std::optional<double> ilimit;            // límite CV/CC si existe
    double v0 = 0.0, i0 = 0.0;               // condición inicial C / L
    // Extensiones Fases 3-5 (terminales adicionales y parámetros no ideales)
    std::string c, d, e;                     // 3er/4to/5to nodo (C/B/E, D/G/S, +/-/Out/Vcc/Vee)
    double Vz = 5.1, Rz = 10.0;              // Zener: tensión de ruptura y resistencia dinámica
    double betaF = 150.0, betaR = 2.0;       // BJT Ebers-Moll (2N2222 / 2N3906)
    double vth = 2.0, kp = 0.2, lambda = 0.02; // NMOS Shichman-Hodges (2N7000)
    double gain = 1e5, rin = 2e6, rout = 75.0, vDrop = 1.5; // OpAmp (LM741 / TL081)
    std::string subtype;                     // p.ej. "1N4004","1N4733A","2N2222","2N7000","LM741","AND","NAND"
};

struct Solution {
    bool ok = false;
    bool converged = true;
    int iterations = 0;
    double residualNorm = 0.0;
    std::map<std::string, double> nodeV;      // incluye "0" = 0
    std::map<std::string, double> branch;     // corriente MNA de fuentes de voltaje
    std::map<std::string, double> currents;   // corriente a->b por elemento (post-cálculo)
    std::vector<std::string> limited;         // fuentes en modo CC
    std::map<std::string, double> diodeV;     // última estimación NR (para transitorio)
    double V(const std::string& node) const {
        auto it = nodeV.find(node);
        return it == nodeV.end() ? 0.0 : it->second;
    }
};

struct TransientResult {
    bool ok = false;
    std::string error;
    double dt = 0.0, tEnd = 0.0;
    int steps = 0;
    std::map<std::string, std::vector<double>> traces;     // voltaje de nodo
    std::map<std::string, std::vector<double>> srcTraces;  // corriente entregada por fuente
    std::map<std::string, std::vector<double>> elemTraces; // corriente a->b de elementos pedidos
    std::vector<std::string> limited;
    Solution final;
};

struct TraceStats {
    double mean = 0, rms = 0, rmsAc = 0, vpp = 0, vmin = 0, vmax = 0, freq = 0, period = 0, duty = 0;
    double riseTime = 0.0;  // 10%-90% flanco ascendente (s)
    double fallTime = 0.0;  // 90%-10% flanco descendente (s)
    double amplitude = 0.0; // amplitud base-cima (V)
};

enum class ScopeCoupling { DC = 0, AC = 1, GND = 2 };
enum class TrigSlope { Rising = 0, Falling = 1 };
enum class TrigMode { Auto = 0, Normal = 1 };
enum class ScopeAcqMode { Sample = 0, PeakDetect = 1, Average = 2, HighRes = 3 };

struct ScopeAcqConfig {
    double voltsPerDiv = 2.0;
    ScopeCoupling coupling = ScopeCoupling::DC;
    bool bwLimit20MHz = false;
    double probeScale = 1.0;    // screenAttn / probePhysAttn
    double noiseSigmaDiv = 0.0; // 0 = sin ruido sintético; típico GDS ~0.012 div
    std::uint32_t seed = 1;
    bool invert = false;
    double offsetDiv = 0.0;
    double trigLevel = 0.0;     // en unidades de entrada (antes de escala de sonda en pantalla) o mostradas si trigOnDisplay
    TrigSlope trigSlope = TrigSlope::Rising;
    TrigMode trigMode = TrigMode::Auto;
    double expectedSignalMaxFreqHz = 0.0; // para detección explícita de aliasing (< f_s / 2)
    ScopeAcqMode acqMode = ScopeAcqMode::Sample;
};

struct ScopeAcqResult {
    std::vector<double> samples;
    TraceStats stats;
    bool clipped = false;
    double dt = 0.0;
    double sampleRateHz = 0.0;
    double nyquistHz = 0.0;
    size_t recordLength = 0;
    bool triggered = false;
    size_t trigIndex = 0;
    bool aliased = false;
};

struct FFTResult {
    std::vector<double> freqs;
    std::vector<double> magDb;
    double peakFreq = 0.0;
    double peakDb = -120.0;
};

enum class DmmMode { DCV, ACV, DCI, ACI, OHM, CONT, DIODE, CAP, FREQ, DBM, DCACV };

struct DmmReading {
    double value = 0.0;
    bool overload = false;
    std::string formatted;     // ej. "3.3333", "4.7440", "OL"
    std::string unit;          // ej. "V", "mV", "mA", "A", "kΩ", "Hz"
    std::string rangeLabel;    // ej. "5 V", "50 mA", "AUTO"
    double fullScale = 0.0;
    double shuntOhms = 0.0;    // para DCI/ACI según rango GDM-8341
    double inputOhms = 1e7;    // impedancia de entrada para DCV/ACV
    bool continuityBeep = false;
};

struct ThermalResult {
    double powerW = 0.0;
    double tempC = 25.0;
    bool hot = false;
    bool damaged = false;
};

double sourceValue(const Element& el, double t);
Solution solveDC(const std::vector<Element>& elements);
TransientResult solveTransient(const std::vector<Element>& elements, double tEnd, int steps,
                               const std::vector<std::string>& watchNodes = {},
                               const std::vector<std::string>& watchElements = {});
TraceStats analyzeTrace(const std::vector<double>& y, double dt);

// Cadena metrológica GDS-1202B y GDM-8341
ScopeAcqResult acquireScopeChannel(const std::vector<double>& rawTrace, double dt, const ScopeAcqConfig& cfg);
FFTResult computeFFT(const std::vector<double>& y, double dt);
double dmmShuntOhms(double rangeFullScaleA);
double dmmInputOhms(double rangeFullScaleV);
DmmReading measureDmm(double rawValue, DmmMode mode, double manualFullScale = 0.0);
DmmReading measureDmmDbm(double rmsVolts, double refOhms = 600.0);
ThermalResult computeThermal(double voltageV, double currentA, double ratedPowerW, double rThetaJA = 220.0, double ambientC = 25.0);

inline constexpr double kVt = 0.025852; // voltaje térmico ~300 K

} // namespace lab
