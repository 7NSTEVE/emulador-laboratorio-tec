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
#include <complex>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace lab {

struct SourceDesc {
    enum class Type { Dc, Step, Sine, Square, Triangle, Ramp, Noise, Pulse, Arb, Harmonic };
    enum class ModMode {
        None = 0, AM, FM, PM, FSK, PWM,
        DSBAM, ASK, PSK, BPSK, QPSK, FSK3, FSK4, OSK
    };
    Type type = Type::Dc;
    double value = 0.0;   // Dc
    double v0 = 0.0, v1 = 0.0, t0 = 0.0;  // Step
    double vpp = 0.0, freq = 1000.0, offset = 0.0, phaseDeg = 0.0, duty = 0.5; // ondas
    int seed = 1;         // Noise (determinista)
    double rippleVrms = 0.0; // rizado opcional no ideal (p. ej. 2 mVrms GPE-2323)
    // Modulación, barrido, ráfaga, simetría, flancos, Arb y armónicos (Hantek HDG3000B)
    ModMode modMode = ModMode::None;
    std::string modShape = "sine"; // "sine", "square", "ramp", "noise"
    double modFreqHz = 100.0;      // frecuencia moduladora o tasa FSK/ASK/PSK (Hz)
    double modDepthPct = 50.0;     // profundidad AM / DSB-AM (%) [0..120]
    double fmDevHz = 100.0;        // desviación FM (Hz)
    double pmDevDeg = 90.0;        // desviación PM / PSK / BPSK (deg)
    double fskHopFreqHz = 2000.0;  // frecuencia de salto FSK (Hz)
    double fskHop2FreqHz = 3000.0; // 3FSK / 4FSK segundo salto (Hz)
    double fskHop3FreqHz = 4000.0; // 4FSK tercer salto (Hz)
    double askAmpVpp = 1.0;        // amplitud estado bajo ASK (Vpp)
    double oskTimeS = 0.005;       // tiempo de oscilación OSK (s, defecto 5 ms a 100 Hz)
    double pwmDevDuty = 0.2;       // desviación ciclo útil PWM [0..0.49]
    double rampSymmetry = 1.0;     // simetría de rampa [0.0..1.0]; 1.0 conserva diente de sierra clásico
    double leadEdgeS = 0.0;        // flanco ascendente Pulse (s)
    double trailEdgeS = 0.0;       // flanco descendente Pulse (s)
    bool sweepOn = false;
    bool sweepLog = false;
    double sweepStartHz = 100.0;
    double sweepStopHz = 1000.0;
    double sweepTimeS = 0.01;
    double sweepRetTimeS = 0.0;
    double sweepHoldTimeS = 0.0;
    bool burstOn = false;
    int burstCycles = 3;
    double burstPeriodS = 0.01;
    double burstPhaseDeg = 0.0;
    std::string burstMode = "TRIG"; // "TRIG" (N-Cycle), "INF" (Infinite), "GAT" (Gated)
    bool gatePolarityPos = true;
    std::string trigSource = "INT"; // "INT", "EXT", "MAN", "BUS"
    int manualTrigSeq = 0;          // contador de disparos manuales [Trigger] / *TRG
    std::string arbPreset = "sinc"; // "sinc","expfall","exprise","ecg","gauss","haversine","lorentz","dualtone"
    int harmonicOrder = 3;          // orden armónico 2..16
    std::string harmonicType = "ALL"; // "ALL", "EVEN", "ODD"
    double harmonicAmpRatio = 0.3;  // relación de amplitud armónica 0..1
    double harmonicPhaseDeg = 0.0;  // fase armónica 0..360
};

struct Element {
    std::string id;
    enum class Kind {
        Resistor, Capacitor, Inductor, Diode, VSource, ISource,
        Zener, BjtNpn, BjtPnp, Nmos, OpAmp, Ne555, LogicGate,
        Pmos, Vcvs, Vccs, Ccvs, Cccs, Transformer, Scr, PvCell,
        JfetN, Varactor, Photodiode, TunnelDiode, AnalogSwitch, Regulator,
        SchottkyDiode, Igbt, Triac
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
    double gain = 1e5, rin = 2e6, rout = 75.0, vDrop = 1.5; // OpAmp (LM741 / TL081) y fuentes dependientes
    std::string subtype;                     // p.ej. "1N4004","1N4733A","2N2222","2N7000","LM741","AND","NAND"
    // Extensiones Fase 1 (transformador, SCR, panel FV, fuentes dependientes)
    double kCoupling = 0.995;                // acoplamiento inductivo Transformer (0 < k < 1)
    double turnsRatio = 0.5;                 // relación N2/N1 para Transformer
    double L2 = 0.0;                         // inductancia secundaria explícita (si > 0)
    double rWinding = 0.2;                   // resistencia serie por devanado del transformador (Ohm)
    double iGateTrig = 5e-4;                 // corriente de disparo SCR I_GT (A)
    double iHold = 5e-3;                     // corriente de mantenimiento SCR I_H (A)
    double iPhoto = 1.0;                     // fotocorriente nominal Isc a 1000 W/m2, 25 C (A)
    double irradianceWm2 = 1000.0;           // irradiancia solar G (W/m2)
    double tempC = 25.0;                     // temperatura de celda FV (°C)
    double cellsSeries = 36.0;               // celdas en serie del módulo FV (Voc ~ 0.6 V * Ns)
    double rSeries = 0.35;                   // resistencia serie del módulo FV (Ohm)
    double rShunt = 200.0;                   // resistencia shunt del módulo FV / fotodiodo (Ohm)
    std::string ctrlId;                      // ID de fuente de voltaje de control (CCVS/CCCS)
    // Extensiones RF / Opto / Analógicas (Varactor, Photodiode, TunnelDiode, AnalogSwitch, Regulator)
    double cjo = 45e-12;                     // capacitancia de unión a V=0 (Varactor / Photodiode)
    double vj = 0.75;                        // potencial de contacto unión (V)
    double mj = 0.5;                         // coeficiente de gradiente unión (M)
    double responsivityAW = 0.62;            // responsividad fotodiodo BPW34 (A/W)
    double opticalPowerW = 1e-3;             // potencia óptica incidente (W)
    double tunnelIp = 4.7e-3;                // corriente pico diodo túnel Esaki (A)
    double tunnelVp = 0.065;                 // tensión pico diodo túnel (V)
    double tunnelIv = 0.6e-3;                // corriente de valle diodo túnel (A)
    double tunnelVv = 0.35;                  // tensión de valle diodo túnel (V)
    double rOn = 125.0;                      // resistencia ON interruptor analógico CD4066 (Ohm)
    double rOff = 1e9;                       // resistencia OFF interruptor analógico (Ohm)
    double vReg = 5.0;                       // tensión nominal regulador lineal LM78xx/LM317 (V)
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
    std::map<std::string, bool> scrLatched;   // estado de enclavamiento SCR (para transitorio)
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
enum class TrigSlope { Rising = 0, Falling = 1, Either = 2 };
enum class TrigMode { Auto = 0, Normal = 1 };
enum class ScopeAcqMode { Sample = 0, PeakDetect = 1, Average = 2, HighRes = 3 };
enum class FftWindow { Hanning = 0, Hamming = 1, Blackman = 2, Rectangular = 3 };

struct ScopeAcqConfig {
    double voltsPerDiv = 2.0;
    ScopeCoupling coupling = ScopeCoupling::DC;
    bool bwLimit20MHz = false;
    double bwLimitHz = 0.0;     // >0 fija fc del filtro pasa-bajas analógico (20e6, 100e6, 200e6 GDS-1202B)
    double probeScale = 1.0;    // screenAttn / probePhysAttn
    double noiseSigmaDiv = 0.0; // 0 = sin ruido sintético; típico GDS ~0.012 div
    std::uint32_t seed = 1;
    bool invert = false;
    double offsetDiv = 0.0;
    double trigLevel = 0.0;     // en unidades de entrada (antes de escala de sonda en pantalla) o mostradas si trigOnDisplay
    TrigSlope trigSlope = TrigSlope::Rising;
    TrigMode trigMode = TrigMode::Auto;
    int trigCoupling = 0;       // 0=DC, 1=AC, 2=HFRej, 3=LFRej, 4=NoiseRej
    double trigHoldoffS = 0.0;  // tiempo de holdoff de disparo (s)
    int trigType = 0;           // 0=Edge, 1=PulseWidth, 2=Video, 3=Delay, 4=Runt, 5=Timeout
    double trigPulseWidthS = 1e-4;
    double expectedSignalMaxFreqHz = 0.0; // para detección explícita de aliasing (< f_s / 2)
    ScopeAcqMode acqMode = ScopeAcqMode::Sample;
    int averageCount = 4;       // 2..256 promedios en modo Average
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
    std::vector<double> magLinear;
    double peakFreq = 0.0;
    double peakDb = -120.0;
};

enum class DmmMode { DCV, ACV, DCI, ACI, OHM, CONT, DIODE, CAP, FREQ, DBM, DCACV, DCACI };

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

struct AcSweepPoint {
    double freqHz = 0.0;
    double magDb = 0.0;
    double phaseDeg = 0.0;
    // Output voltage relative to reference, per 1 V or 1 A of excitation.
    // With a current source this is transimpedance, not dimensionless gain.
    std::complex<double> gain;
    // Conventional passive port impedance: V(a,b)/(-Ibranch) for voltage
    // excitation or V(b,a)/1 A for an independent current source a -> b.
    std::complex<double> inputImpedance;
};

struct AcSweepResult {
    bool ok = false;
    std::string error;
    std::vector<AcSweepPoint> points;
    double cutoffMinus3DbHz = 0.0;
    double resonanceHz = 0.0;
    double qualityFactorQ = 0.0;
    double gainMarginDb = 0.0;
    double phaseMarginDeg = 0.0;
};

struct PvCurvePoint {
    double voltageV = 0.0;
    double currentA = 0.0;
    double powerW = 0.0;
};

struct PvCurveResult {
    bool ok = false;
    double irradianceWm2 = 1000.0;
    double tempC = 25.0;
    double vocV = 0.0;
    double iscA = 0.0;
    double vmppV = 0.0;
    double imppA = 0.0;
    double pmppW = 0.0;
    double fillFactor = 0.0;
    std::vector<PvCurvePoint> points;
};

struct PvModelParams {
    double iPhotoA = 1.0;
    double i0A = 1e-8;
    double nTotal = 45.0; // Ns * nCell
    double vtV = 0.02569;
    double rSeriesOhm = 0.35;
    double rShuntOhm = 200.0;
};

PvModelParams computePvModelParams(const Element& pv);
void computeAcSweepMetrics(AcSweepResult& res);
double sourceValue(const Element& el, double t);
Solution solveDC(const std::vector<Element>& elements);
TransientResult solveTransient(const std::vector<Element>& elements, double tEnd, int steps,
                               const std::vector<std::string>& watchNodes = {},
                               const std::vector<std::string>& watchElements = {});
namespace detail {
// Internal MNA-only drive. No persistent Element or SPICE shape is added.
TransientResult solveTransientVoltageSamples(std::vector<Element> elements, double tEnd,
    const std::vector<std::string>& watchNodes, const std::string& voltageSource,
    const std::vector<double>& samples);
} // namespace detail
AcSweepResult solveAC(const std::vector<Element>& elements,
                      const std::string& inputSourceId,
                      const std::string& outputNode,
                      double fStartHz, double fStopHz, int pointsPerDecade = 20);
PvCurveResult sweepPvCurve(const Element& pv, int numPoints = 60);
// Expande macromodelos de circuitos integrados (OpAmp LM741/TL081, NE555, LogicGate) a nivel de transistores
std::vector<Element> expandCircuitToTransistorLevel(const std::vector<Element>& elements);
TraceStats analyzeTrace(const std::vector<double>& y, double dt);

// Cadena metrológica GDS-1202B y GDM-8341
ScopeAcqResult acquireScopeChannel(const std::vector<double>& rawTrace, double dt, const ScopeAcqConfig& cfg);
FFTResult computeFFT(const std::vector<double>& y, double dt, FftWindow win = FftWindow::Hanning);
double dmmShuntOhms(double rangeFullScaleA);
double dmmInputOhms(double rangeFullScaleV, bool highInputZ = false);
DmmReading measureDmm(double rawValue, DmmMode mode, double manualFullScale = 0.0, double contThresholdOhms = 10.0);
DmmReading measureDmmDbm(double rmsVolts, double refOhms = 600.0);
ThermalResult computeThermal(double voltageV, double currentA, double ratedPowerW, double rThetaJA = 220.0, double ambientC = 25.0);

inline constexpr double kVt = 0.025852; // voltaje térmico ~300 K

} // namespace lab
