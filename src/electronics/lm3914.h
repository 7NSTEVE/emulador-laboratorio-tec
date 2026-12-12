#pragma once
// lm3914 — modelo de hoja de datos (TI LM3914 PDIP-18) para el Voltimetro Luminico
// del TEC EL-2110 Proyecto 1 en C++23 STL puro (sin Qt ni dependencias externas).
// Portado de Voltimetro-LM3914-3D/src/electronics/lm3914.ts con manejo seguro
// std::expected, serializacion JSON y exportacion de subcircuito SPICE ngspice-47.

#include <array>
#include <expected>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#if __cplusplus <= 202002L || !defined(__cpp_lib_expected) || __cpp_lib_expected < 202202L
#error "lm3914 requires C++23 with std::expected; on MSVC also use /Zc:__cplusplus"
#endif

namespace lab::electronics {

inline constexpr std::string_view kAppVersion =
    "V 0.0.0.0.1 - Simulacion 3D LM3914 con capacitor 10uF";

inline constexpr std::string_view kSolverType = "datasheet_macro_dc_solver";

enum class DisplayMode {
    Bar,
    Dot
};

enum class ScaleMode {
    Ti5V21,
    Calibrated5V,
    Project10V
};

struct DatasheetLimits {
    double pin5CurrentLimitAmps = 0.003;
    double pin5SeriesProtectionOhms = 39000.0;
    double pin5NoDamageVolts = 35.0;
    double internalReferenceMinVolts = 1.2;
    double internalReferenceTypVolts = 1.28;
    double internalReferenceMaxVolts = 1.34;
    double internalReferenceNominalVolts = 1.25;
    double adjustPinCurrentTypicalAmps = 75e-6;
    double adjustPinCurrentMaxAmps = 120e-6;
    double dividerAccuracyMaxPercent = 2.0;
    double outputDriverDropoutVolts = 1.5;
    double pdipMaxPowerWatts = 1.365;
    double pdipThermalResistanceCPerW = 55.0;
    double maxJunctionCelsius = 100.0;
    double operatingSupplyMaxVolts = 20.0;
    double absoluteSupplyMaxVolts = 25.0;
    double inputBiasCurrentMaxAmps = 100e-9;
    double standbyCurrentAt5VMaxAmps = 4.2e-3;
    double standbyCurrentAt20VMaxAmps = 9.2e-3;
    double internalDividerStepOhms = 1000.0;
};

inline constexpr DatasheetLimits kDatasheetLimits{};

struct PinoutEntry {
    int pin = 0;
    std::string_view name;
    std::string_view role;
};

inline constexpr std::array<PinoutEntry, 18> kLm3914Pinout = {{
    {1, "LED1", "Salida hundidora LED 1"},
    {2, "V-", "GND / negativo"},
    {3, "V+", "Alimentacion del integrado"},
    {4, "RLO", "Extremo bajo divisor interno"},
    {5, "SIG", "Entrada analogica"},
    {6, "RHI", "Extremo alto divisor interno"},
    {7, "REF OUT", "Salida de referencia"},
    {8, "REF ADJ", "Ajuste de referencia"},
    {9, "MODE", "Seleccion barra/punto"},
    {10, "LED10", "Salida hundidora LED 10"},
    {11, "LED9", "Salida hundidora LED 9"},
    {12, "LED8", "Salida hundidora LED 8"},
    {13, "LED7", "Salida hundidora LED 7"},
    {14, "LED6", "Salida hundidora LED 6"},
    {15, "LED5", "Salida hundidora LED 5"},
    {16, "LED4", "Salida hundidora LED 4"},
    {17, "LED3", "Salida hundidora LED 3"},
    {18, "LED2", "Salida hundidora LED 2"}
}};

inline constexpr std::array<int, 10> kLedOutputPinByIndex = {
    1, 18, 17, 16, 15, 14, 13, 12, 11, 10
};

struct Lm3914Config {
    double inputVoltage = 2.5;
    double supplyVoltage = 9.0;
    DisplayMode displayMode = DisplayMode::Bar;
    ScaleMode scaleMode = ScaleMode::Ti5V21;
    double r1Ohms = 1210.0;
    double r2Ohms = 3830.0;
    double capacitorMicrofarads = 10.0;
    double sourceResistanceOhms = 0.8;
    double inputSeriesResistanceOhms = kDatasheetLimits.pin5SeriesProtectionOhms;
    double ledForwardVoltage = 2.0;
    double ambientCelsius = 25.0;
};

inline constexpr Lm3914Config kDefaultConfig{};

struct LedState {
    int index = 0;
    double thresholdVoltage = 0.0;
    bool on = false;
    double brightness = 0.0;
    double currentAmps = 0.0;
    double driverPowerWatts = 0.0;
    int outputPin = 0;
    std::string label;
};

struct ReferenceEnvelope {
    double nominalVoltage = 0.0;
    double lowVoltageEstimate = 0.0;
    double highVoltageEstimate = 0.0;
    double adjustPinErrorTypicalVolts = 0.0;
    double adjustPinErrorMaxVolts = 0.0;
    double internalReferenceMinVolts = 0.0;
    double internalReferenceTypVolts = 0.0;
    double internalReferenceMaxVolts = 0.0;
    double dividerAccuracyMaxPercent = 0.0;
};

struct InputProtectionResult {
    double inputPinCurrentAmps = 0.0;
    double pin5CurrentLimitAmps = 0.0;
    bool pin5CurrentSafe = false;
    bool inputOverrangeVolts = false;
    bool displayOverrange = false;
};

struct PowerResult {
    double outputDriverVoltage = 0.0;
    double ledDriverPowerWatts = 0.0;
    double standbyPowerWatts = 0.0;
    double totalChipPowerWatts = 0.0;
    double maxPackagePowerWatts = 0.0;
    double thermalResistanceCPerW = 0.0;
    double estimatedJunctionCelsius = 0.0;
    bool thermalSafe = false;
};

struct ConnectionCheck {
    std::string id;
    bool ok = false;
    std::string evidence;
};

struct ResolvedScale {
    double effectiveR2Ohms = 0.0;
    double referenceVoltage = 0.0;
    std::string scaleLabel;
    double voltsPerLed = 0.0;
};

struct Lm3914Result {
    std::string solverType = std::string(kSolverType);
    double effectiveR2Ohms = 0.0;
    double referenceVoltage = 0.0;
    ReferenceEnvelope referenceEnvelope{};
    double ledCurrentAmps = 0.0;
    std::array<double, 10> thresholds{};
    std::array<LedState, 10> ledStates{};
    int litCount = 0;
    int activeLed = 0;
    double minimumSupplyVoltage = 0.0;
    bool supplyValid = false;
    double capacitorFarads = 0.0;
    double railTimeConstantSeconds = 0.0;
    double steadyStateLedLoadAmps = 0.0;
    double steadyStateRailDroopVolts = 0.0;
    InputProtectionResult inputProtection{};
    PowerResult power{};
    std::array<PinoutEntry, 18> pinout = kLm3914Pinout;
    std::map<std::string, std::vector<std::string>> netlistNodes;
    std::vector<ConnectionCheck> connectionChecks;
    std::vector<std::string> warnings;
    std::string scaleLabel;
    double voltsPerLed = 0.0;
};

// Enum string conversions
std::string_view toString(DisplayMode mode) noexcept;
std::string_view toString(ScaleMode mode) noexcept;
std::expected<DisplayMode, std::string> parseDisplayMode(std::string_view text);
std::expected<ScaleMode, std::string> parseScaleMode(std::string_view text);

// Core datasheet equations and validators
std::expected<double, std::string> requiredR2ForReference(double referenceVoltage, double r1Ohms);
std::expected<double, std::string> referenceVoltageFromDivider(double r1Ohms, double r2Ohms);
std::expected<double, std::string> ledCurrentFromR1(double r1Ohms);
std::expected<ResolvedScale, std::string> resolveScale(ScaleMode mode, double r1Ohms, double r2Ohms);
std::expected<std::array<double, 10>, std::string> computeThresholds(double referenceVoltage);
InputProtectionResult solveInputProtection(double inputVoltage,
                                           double referenceVoltage,
                                           double inputSeriesResistanceOhms);
std::expected<ReferenceEnvelope, std::string> computeReferenceEnvelope(double r1Ohms, double r2Ohms);
std::map<std::string, std::vector<std::string>> buildReferenceNetlist(const Lm3914Config& config);
std::vector<ConnectionCheck> verifyReferenceNetlist(
    const std::map<std::string, std::vector<std::string>>& nodes,
    const Lm3914Config& config);

// Main DC macro-model solver (returns unexpected error string on invalid configuration)
std::expected<Lm3914Result, std::string> solveLm3914DcOperatingPoint(const Lm3914Config& cfg);
std::expected<Lm3914Result, std::string> computeLm3914(const Lm3914Config& cfg);

// MCP / UI JSON representation (RFC 8259 compliant)
std::string lm3914ToJson(const Lm3914Config& cfg, const Lm3914Result& res);

// ngspice-47 SPICE subcircuit and testbench netlist exporter
std::string exportLm3914SpiceSubcircuit(const Lm3914Config& cfg);

} // namespace lab::electronics
