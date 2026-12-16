#pragma once
// ads1115_bpm — Modelo del ADC I2C de 16 bits ADS1115 (PGA ±6.144..±0.256 V, 4 canales, 8..860 SPS)
// + generador PPG sintético educativo + filtro notch 60 Hz + detector de picos BPM y presión educativa
// inspirado en 09 Aportes de la Comunidad / BPMYPRESIONSTEVENYFABRICIO.

#include <cstdint>
#include <string>
#include <vector>

namespace lab::electronics {

enum class Ads1115Pga {
    Fs6_144V, // 2/3x (LSB = 187.5 uV)
    Fs4_096V, // 1x   (LSB = 125.0 uV)
    Fs2_048V, // 2x   (LSB = 62.5 uV)
    Fs1_024V, // 4x   (LSB = 31.25 uV)
    Fs0_512V, // 8x   (LSB = 15.625 uV)
    Fs0_256V  // 16x  (LSB = 7.8125 uV)
};

struct Ads1115Config {
    std::uint8_t i2cAddress = 0x48; // 0x48..0x4B
    int channel = 0;                // AIN0..AIN3
    Ads1115Pga pga = Ads1115Pga::Fs4_096V;
    double sps = 250.0;             // tasas estándar: 8, 16, 32, 64, 128, 250, 475, 860
};

double ads1115FullScaleVolts(Ads1115Pga pga);
double ads1115LsbVolts(Ads1115Pga pga);
std::int16_t ads1115Quantize(double volts, Ads1115Pga pga);
double ads1115Dequantize(std::int16_t rawCount, Ads1115Pga pga);

struct PpgSynthParams {
    double targetBpm = 72.0;    // 45..180 BPM
    double durationS = 8.0;     // duración de captura [s]
    double dcOffsetV = 1.65;    // polarización típica fotodiodo/TIA [V]
    double pulseAmpV = 0.25;    // amplitud pico PPG [V]
    double hum60HzAmpV = 0.06;  // interferencia de red 60 Hz [V]
    double noiseStdV = 0.008;   // ruido blanco aditivo [V]
    std::uint32_t seed = 1337u;
};

struct PpgAnalysisResult {
    bool ok = false;
    std::string error;
    bool educationalSynthetic = true;
    std::string notice;
    Ads1115Config adcConfig;
    std::vector<double> timeS;
    std::vector<std::int16_t> rawCounts;
    std::vector<double> rawVolts;
    std::vector<double> filteredVolts;
    std::vector<int> peakIndices;
    double estimatedBpm = 0.0;
    double meanRrMs = 0.0;
    double hrvRmssdMs = 0.0;
    double systolicMmHg = 0.0;
    double diastolicMmHg = 0.0;
};

PpgAnalysisResult simulateAndAnalyzePpg(const PpgSynthParams& synth,
                                        const Ads1115Config& cfg = {});

PpgAnalysisResult analyzePpgSamples(const std::vector<std::int16_t>& rawCounts,
                                    const Ads1115Config& cfg = {});

std::string ppgAnalysisToJson(const PpgAnalysisResult& r);

} // namespace lab::electronics
