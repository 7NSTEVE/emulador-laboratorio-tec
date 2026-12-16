#pragma once
// signals_engine — Motor DSP y Comunicaciones I/II en C++23 STL puro:
// síntesis de señales, convolución, correlación, FFT/PSD (radix-2 + Bluestein),
// filtros analógicos/digitales (Butterworth, Chebyshev I, Notch, FIR), AM-DSB-LC/SC, FM/PM,
// y modulación digital (ASK, FSK, BPSK, QPSK) con constelación, ojo y curva BER/AWGN.

#include <complex>
#include <cstdint>
#include <expected>
#include <string>
#include <vector>

namespace lab::dsp {

enum class WindowKind { Rectangular, Hann, Hamming, Blackman };
enum class DigitalModScheme { ASK, FSK, BPSK, QPSK };

std::vector<double> timeAxis(double fs, int nSamples, bool centered = false);
std::vector<double> genRect(const std::vector<double>& t, double width = 1.0, double center = 0.0);
std::vector<double> genTri(const std::vector<double>& t, double halfWidth = 1.0, double center = 0.0);
std::vector<double> genSinc(const std::vector<double>& t, double scale = 1.0);
std::vector<double> genStep(const std::vector<double>& t, double t0 = 0.0);
std::vector<double> genTripleSinc(const std::vector<double>& t, double Ta = 0.01);
std::vector<double> genPulse(const std::vector<double>& t, double freqHz, double duty = 0.5);
std::vector<double> genChirp(const std::vector<double>& t, double f0Hz, double f1Hz);
std::vector<double> genMultitone(const std::vector<double>& t,
                                 const std::vector<double>& freqsHz,
                                 const std::vector<double>& amps);

std::vector<double> convolve(const std::vector<double>& x, const std::vector<double>& h);
std::vector<double> correlate(const std::vector<double>& x, const std::vector<double>& y);

std::vector<std::complex<double>> fft(const std::vector<std::complex<double>>& x);
std::vector<std::complex<double>> ifft(const std::vector<std::complex<double>>& X);
std::vector<double> windowWeights(WindowKind kind, std::size_t n);

struct SpectrumResult {
    bool ok = false;
    std::string error;
    double fs = 0.0;
    std::size_t fftSize = 0;
    std::vector<double> freqHz;    // [0 .. fs/2]
    std::vector<double> magLinear; // amplitud escalada single-sided
    std::vector<double> magDb;
    std::vector<double> psdLinearHz; // unidades de entrada²/Hz (sin piso logarítmico)
    std::vector<double> psdDbHz;   // dB/Hz (Welch/periodograma de 1 segmento)
    double peakFreqHz = 0.0;
    double peakMagLinear = 0.0;
    double peakDb = -120.0;
};

SpectrumResult computeSpectrum(const std::vector<double>& x,
                               double fs,
                               WindowKind win = WindowKind::Hann,
                               bool zeroPadPow2 = false);

struct DigitalFilter {
    bool ok = false;
    std::string error;
    std::string kind;
    double fs = 0.0;
    std::vector<double> b;
    std::vector<double> a;
};

DigitalFilter designButterworthLowpass(int order, double cutoffHz, double fs);
DigitalFilter designChebyshev1Lowpass(int order, double rippleDb, double cutoffHz, double fs);
DigitalFilter designNotchFilter(double notchHz, double qFactor, double fs);
DigitalFilter designFirLowpass(int order, double cutoffHz, double fs);

std::vector<double> applyFilter(const DigitalFilter& filt, const std::vector<double>& x);

struct FilterResponseResult {
    bool ok = false;
    std::string error;
    std::vector<double> freqHz;
    std::vector<double> magDb;
    std::vector<double> phaseDeg;
};

FilterResponseResult computeFilterResponse(const DigitalFilter& filt, int points = 256);

// Compara H(s) y H(z) sobre la misma malla en Hz. Coeficientes en potencias
// descendentes de s (rad/s) para H(s) y ascendentes de z^-1 para H(z).
struct FilterPair {
    bool ok = false;
    std::string error;
    std::string mode;
    int order = 0;
    double cutoffHz = 0.0;
    double rippleDb = 0.0;
    double qFactor = 0.0;
    std::vector<double> analogB;
    std::vector<double> analogA;
    DigitalFilter digital;
    FilterResponseResult analogResponse;
    FilterResponseResult digitalResponse;
};

// Cero elige el valor predeterminado. LP: orden, rizado dB (Chebyshev), fc.
// Notch: f0, Q, fs. Las dos ramas se diseñan para el mismo corte físico.
FilterPair designFilterPair(const std::string& mode, double p1 = 0, double p2 = 0, double p3 = 0);
std::string filterPairToJson(const FilterPair& pair);

struct AmSimResult {
    bool ok = false;
    std::string error;
    std::string mode; // "DSB-LC" o "DSB-SC"
    double fs = 0.0;
    double fcHz = 0.0;
    double lpfCutoffHz = 0.0;
    std::vector<double> t;
    std::vector<double> message;
    std::vector<double> modulated;
    std::vector<double> demodulated;
    SpectrumResult specMessage;
    SpectrumResult specModulated;
    SpectrumResult specDemodulated;
    double recoveryCorrelation = 0.0; // correlación normalizada entre mensaje y señal demodulada
};

AmSimResult simulateAmDsbLc(double fs = 10000.0,
                            double durationS = 0.1,
                            double fmHz = 50.0,
                            double fcHz = 500.0,
                            double modIndex = 0.7);

AmSimResult simulateAmDsbSc(double fs = 10000.0,
                            int nSamples = 5000,
                            double fcHz = 300.0,
                            double lpfCutoffHz = 150.0,
                            double phaseErrorRad = 0.0);

// Referencia literal del ejercicio TEC (fir1 normaliza a Nyquist, no a Fs).
AmSimResult simulateAmDsbScTec();

struct FmPmSimResult {
    bool ok = false;
    std::string error;
    bool isPm = false;
    double fs = 0.0;
    double fcHz = 0.0;
    double beta = 0.0;
    std::vector<double> t;
    std::vector<double> message;
    std::vector<double> modulated;
    std::vector<double> demodulated;
    SpectrumResult specModulated;
    double recoveryCorrelation = 0.0;
};

FmPmSimResult simulateFmPm(double fs = 20000.0,
                           double durationS = 0.05,
                           double fmHz = 100.0,
                           double fcHz = 1500.0,
                           double beta = 3.0,
                           bool isPm = false);

struct DigitalModResult {
    bool ok = false;
    std::string error;
    std::string schemeName;
    double ebN0Db = 8.0;
    int numBits = 0;
    int bitErrors = 0;
    double berSimulated = 0.0;
    double berTheoretical = 0.0;
    std::vector<double> constellationI;
    std::vector<double> constellationQ;
    std::vector<double> eyeTime;
    std::vector<std::vector<double>> eyeTraces;
    std::string eyeQuantity; // coordenada de decisión de la misma realización AWGN
    double eyeThreshold = 0.0;
    int eyeStartSymbol = 0;
    double eyeRolloff = 0.0;
    std::vector<double> ebN0CurveDb;
    std::vector<double> berCurveSim;
    std::vector<double> berCurveTheory;
};

DigitalModResult simulateDigitalMod(DigitalModScheme scheme,
                                    double ebN0Db = 8.0,
                                    int numBits = 4000,
                                    std::uint32_t seed = 42u);

struct InfoTheoryResult {
    bool ok = false;
    std::string error;
    double entropyXBits = 0.0;
    double maxEntropyBits = 0.0;
    double efficiency = 0.0;
    double redundancy = 0.0;
    double entropyYBits = 0.0;
    double jointEntropyBits = 0.0;
    double conditionalYGivenXBits = 0.0;
    double conditionalXGivenYBits = 0.0;
    double mutualInfoBits = 0.0;
    double shannonCapacityBps = 0.0;
};

InfoTheoryResult analyzeInformationTheory(const std::vector<double>& probs,
                                          const std::vector<std::vector<double>>& jointProbs = {},
                                          double bandwidthHz = 0.0,
                                          double snrLinear = 0.0);

struct Hamming74Result {
    bool ok = false;
    std::string error;
    std::vector<int> dataIn;
    std::vector<int> codeword;
    std::vector<int> received;
    int syndrome = 0;
    int correctedBit1Based = 0;
    std::vector<int> decoded;
    bool matchInput = false;
};

Hamming74Result simulateHamming74(const std::vector<int>& dataBits4, int flipBitPos1Based = 0);

struct ConvEncodeResult {
    bool ok = false;
    std::string error;
    int constraintK = 3;
    std::vector<int> generators;
    std::vector<int> inputBits;
    std::vector<int> outputBits;
};

ConvEncodeResult encodeConvolutional(const std::vector<int>& inputBits,
                                     const std::vector<int>& generatorsMask = {0b111, 0b101},
                                     int constraintK = 3);

struct LinkBudgetResult {
    bool ok = false;
    std::string error;
    double fsplDb = 0.0;
    double rxPowerDbm = 0.0;
    double noiseFloorDbm = 0.0;
    double snrDb = 0.0;
    double shannonCapacityBps = 0.0;
};

LinkBudgetResult computeFriisLinkBudget(double txPowerDbm,
                                        double txGainDbi,
                                        double rxGainDbi,
                                        double freqHz,
                                        double distanceM,
                                        double noiseFigureDb = 5.0,
                                        double bandwidthHz = 1e6);

std::string infoTheoryToJson(const InfoTheoryResult& r);
std::string hamming74ToJson(const Hamming74Result& r);
std::string convEncodeToJson(const ConvEncodeResult& r);
std::string linkBudgetToJson(const LinkBudgetResult& r);

std::string spectrumToJson(const SpectrumResult& s);
std::string amSimToJson(const AmSimResult& s);
std::string fmPmSimToJson(const FmPmSimResult& s);
std::string digitalModToJson(const DigitalModResult& d);

} // namespace lab::dsp
