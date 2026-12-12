#include "electronics/lm3914.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iomanip>
#include <limits>
#include <locale>
#include <sstream>
#include <utility>

namespace lab::electronics {
namespace {

double clamp01(double value) noexcept {
    return std::min(1.0, std::max(0.0, value));
}

double interpolate(double x, double x0, double y0, double x1, double y1) noexcept {
    if (x <= x0) return y0;
    if (x >= x1) return y1;
    const double ratio = (x - x0) / (x1 - x0);
    return y0 + ratio * (y1 - y0);
}

std::expected<void, std::string> validatePositiveResistance(double value, std::string_view label) {
    if (!std::isfinite(value) || value <= 0.0) {
        return std::unexpected(std::string(label) + " must be finite and positive.");
    }
    return {};
}

std::expected<void, std::string> validateConfig(const Lm3914Config& config) {
    if (auto ok = validatePositiveResistance(config.r1Ohms, "R1"); !ok) {
        return ok;
    }
    if (auto ok = validatePositiveResistance(config.r2Ohms, "R2"); !ok) {
        return ok;
    }
    if (config.displayMode != DisplayMode::Bar && config.displayMode != DisplayMode::Dot) {
        return std::unexpected("Display mode must be 'bar' or 'dot'.");
    }
    if (config.scaleMode != ScaleMode::Ti5V21 &&
        config.scaleMode != ScaleMode::Calibrated5V &&
        config.scaleMode != ScaleMode::Project10V) {
        return std::unexpected("Scale mode must be 'ti-5v21', 'calibrated-5v', or 'project-10v'.");
    }
    if (!std::isfinite(config.inputVoltage) || config.inputVoltage < -100.0 || config.inputVoltage > 100.0) {
        return std::unexpected(
            "Input voltage must be finite and within the simulated -100 V to 100 V range.");
    }
    if (!std::isfinite(config.supplyVoltage) ||
        config.supplyVoltage < 0.0 ||
        config.supplyVoltage > kDatasheetLimits.absoluteSupplyMaxVolts) {
        return std::unexpected(
            "Supply voltage must be finite and below the absolute 25 V limit.");
    }
    if (!std::isfinite(config.capacitorMicrofarads) || config.capacitorMicrofarads <= 0.0) {
        return std::unexpected("Capacitor must be finite and positive.");
    }
    if (!std::isfinite(config.sourceResistanceOhms) || config.sourceResistanceOhms < 0.0) {
        return std::unexpected("Source resistance must be finite and non-negative.");
    }
    if (!std::isfinite(config.inputSeriesResistanceOhms) || config.inputSeriesResistanceOhms < 0.0) {
        return std::unexpected("Input series resistance must be finite and non-negative.");
    }
    if (!std::isfinite(config.ledForwardVoltage) || config.ledForwardVoltage <= 0.0) {
        return std::unexpected("LED forward voltage must be finite and positive.");
    }
    if (!std::isfinite(config.ambientCelsius) ||
        config.ambientCelsius < -40.0 ||
        config.ambientCelsius > 85.0) {
        return std::unexpected(
            "Ambient temperature must be finite and realistic for this educational model.");
    }
    return {};
}

bool includesAll(const std::map<std::string, std::vector<std::string>>& nodes,
                 const std::string& key,
                 std::initializer_list<std::string_view> expected) {
    const auto it = nodes.find(key);
    if (it == nodes.end()) return false;
    const auto& values = it->second;
    for (std::string_view item : expected) {
        if (std::find(values.begin(), values.end(), item) == values.end()) {
            return false;
        }
    }
    return true;
}

std::string formatFixed(double value, int decimals) {
    std::ostringstream os;
    os.imbue(std::locale::classic());
    os << std::fixed << std::setprecision(decimals) << value;
    return os.str();
}

std::string formatSpiceNum(double value) {
    if (!std::isfinite(value)) return "0";
    if (std::fabs(value) == 0.0) return "0";
    std::ostringstream os;
    os.imbue(std::locale::classic());
    os << std::setprecision(12) << value;
    return os.str();
}

std::string formatJsonNum(double value) {
    if (!std::isfinite(value)) return "null";
    if (std::fabs(value) == 0.0) return "0";
    std::ostringstream os;
    os.imbue(std::locale::classic());
    os << std::setprecision(12) << value;
    return os.str();
}

std::string jsonEscape(std::string_view text) {
    std::string out;
    out.reserve(text.size() + 2);
    out.push_back('"');
    for (unsigned char ch : text) {
        switch (ch) {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (ch < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned int>(ch));
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(ch));
                }
                break;
        }
    }
    out.push_back('"');
    return out;
}

PowerResult solvePower(const Lm3914Config& config,
                       int litCount,
                       double ledCurrentAmps,
                       double outputDriverVoltage) {
    const double standbyCurrent = interpolate(
        config.supplyVoltage,
        5.0,
        kDatasheetLimits.standbyCurrentAt5VMaxAmps,
        20.0,
        kDatasheetLimits.standbyCurrentAt20VMaxAmps);

    const double ledDriverPowerWatts =
        static_cast<double>(litCount) * ledCurrentAmps * outputDriverVoltage;
    const double standbyPowerWatts = config.supplyVoltage * standbyCurrent;
    const double totalChipPowerWatts = ledDriverPowerWatts + standbyPowerWatts;
    const double estimatedJunctionCelsius =
        config.ambientCelsius + totalChipPowerWatts * kDatasheetLimits.pdipThermalResistanceCPerW;

    return PowerResult{
        .outputDriverVoltage = outputDriverVoltage,
        .ledDriverPowerWatts = ledDriverPowerWatts,
        .standbyPowerWatts = standbyPowerWatts,
        .totalChipPowerWatts = totalChipPowerWatts,
        .maxPackagePowerWatts = kDatasheetLimits.pdipMaxPowerWatts,
        .thermalResistanceCPerW = kDatasheetLimits.pdipThermalResistanceCPerW,
        .estimatedJunctionCelsius = estimatedJunctionCelsius,
        .thermalSafe =
            totalChipPowerWatts <= kDatasheetLimits.pdipMaxPowerWatts &&
            estimatedJunctionCelsius < kDatasheetLimits.maxJunctionCelsius
    };
}

std::vector<std::string> buildWarnings(const Lm3914Config& config,
                                       double referenceVoltage,
                                       double minimumSupplyVoltage,
                                       int litCount,
                                       const InputProtectionResult& inputProtection,
                                       const PowerResult& power,
                                       const std::vector<ConnectionCheck>& connectionChecks) {
    std::vector<std::string> warnings;

    if (config.scaleMode == ScaleMode::Ti5V21) {
        warnings.emplace_back(
            "Con R1=1.21k y R2=3.83k, la referencia calculada es 5.21 V; no es exactamente 5.00 V.");
    }

    if (config.scaleMode != ScaleMode::Project10V) {
        warnings.emplace_back(
            "En escala 0-5 V con 10 LEDs, cada LED representa cerca de 0.5 V, no 1 V.");
    }

    if (inputProtection.displayOverrange) {
        warnings.emplace_back(
            "Vin esta fuera del rango mostrado: el display se satura en " +
            formatFixed(referenceVoltage, 2) + " V.");
    }

    if (inputProtection.inputOverrangeVolts) {
        warnings.emplace_back(
            "Vin supera ±35 V; la proteccion de pin 5 deja de ser una condicion normal de operacion.");
    }

    if (!inputProtection.pin5CurrentSafe) {
        warnings.emplace_back(
            "Corriente estimada del pin 5 supera ±3 mA; riesgo de dano si el montaje real no limita corriente.");
    }

    if (config.supplyVoltage < minimumSupplyVoltage) {
        warnings.emplace_back(
            "V+ insuficiente: para RHI=" + formatFixed(referenceVoltage, 2) +
            " V se requiere al menos " + formatFixed(minimumSupplyVoltage, 2) + " V.");
    }

    if (config.supplyVoltage > kDatasheetLimits.operatingSupplyMaxVolts) {
        warnings.emplace_back("V+ supera el maximo operativo de 20 V del modelo usado.");
    }

    if (config.capacitorMicrofarads != 10.0) {
        warnings.emplace_back(
            "El proyecto actual exige capacitor de 10 uF; cambiarlo altera la simulacion solicitada.");
    }

    if (litCount >= 8 && config.displayMode == DisplayMode::Bar) {
        warnings.emplace_back(
            "Modo barra con muchos LEDs aumenta disipacion y caida del riel VLED; revisar temperatura y alimentacion real.");
    }

    if (!power.thermalSafe) {
        warnings.emplace_back(
            "Disipacion estimada peligrosa: Pchip=" + formatFixed(power.totalChipPowerWatts, 2) +
            " W, Tj=" + formatFixed(power.estimatedJunctionCelsius, 0) + " C.");
    }

    const bool anyCheckFailed = std::any_of(
        connectionChecks.begin(),
        connectionChecks.end(),
        [](const ConnectionCheck& check) { return !check.ok; });
    if (anyCheckFailed) {
        warnings.emplace_back(
            "La netlist logica tiene conexiones criticas incompletas; la escena 3D no debe usarse como guia de montaje.");
    }

    return warnings;
}

} // namespace

std::string_view toString(DisplayMode mode) noexcept {
    switch (mode) {
        case DisplayMode::Bar: return "bar";
        case DisplayMode::Dot: return "dot";
    }
    return "unknown";
}

std::string_view toString(ScaleMode mode) noexcept {
    switch (mode) {
        case ScaleMode::Ti5V21:       return "ti-5v21";
        case ScaleMode::Calibrated5V: return "calibrated-5v";
        case ScaleMode::Project10V:   return "project-10v";
    }
    return "unknown";
}

std::expected<DisplayMode, std::string> parseDisplayMode(std::string_view text) {
    if (text == "bar") return DisplayMode::Bar;
    if (text == "dot") return DisplayMode::Dot;
    return std::unexpected("Unknown display mode: '" + std::string(text) + "'. Expected 'bar' or 'dot'.");
}

std::expected<ScaleMode, std::string> parseScaleMode(std::string_view text) {
    if (text == "ti-5v21") return ScaleMode::Ti5V21;
    if (text == "calibrated-5v") return ScaleMode::Calibrated5V;
    if (text == "project-10v") return ScaleMode::Project10V;
    return std::unexpected(
        "Unknown scale mode: '" + std::string(text) +
        "'. Expected 'ti-5v21', 'calibrated-5v', or 'project-10v'.");
}

std::expected<double, std::string> requiredR2ForReference(double referenceVoltage, double r1Ohms) {
    if (!std::isfinite(referenceVoltage) ||
        referenceVoltage <= kDatasheetLimits.internalReferenceNominalVolts) {
        return std::unexpected("Reference voltage must be finite and greater than 1.25 V.");
    }
    if (auto ok = validatePositiveResistance(r1Ohms, "R1"); !ok) {
        return std::unexpected(ok.error());
    }
    return r1Ohms * (referenceVoltage / kDatasheetLimits.internalReferenceNominalVolts - 1.0);
}

std::expected<double, std::string> referenceVoltageFromDivider(double r1Ohms, double r2Ohms) {
    if (auto ok = validatePositiveResistance(r1Ohms, "R1"); !ok) {
        return std::unexpected(ok.error());
    }
    if (auto ok = validatePositiveResistance(r2Ohms, "R2"); !ok) {
        return std::unexpected(ok.error());
    }
    return kDatasheetLimits.internalReferenceNominalVolts * (1.0 + r2Ohms / r1Ohms);
}

std::expected<double, std::string> ledCurrentFromR1(double r1Ohms) {
    if (auto ok = validatePositiveResistance(r1Ohms, "R1"); !ok) {
        return std::unexpected(ok.error());
    }
    return 12.5 / r1Ohms;
}

std::expected<ResolvedScale, std::string> resolveScale(ScaleMode mode,
                                                       double r1Ohms,
                                                       double r2Ohms) {
    if (mode == ScaleMode::Ti5V21) {
        auto ref = referenceVoltageFromDivider(r1Ohms, r2Ohms);
        if (!ref) return std::unexpected(ref.error());
        return ResolvedScale{
            .effectiveR2Ohms = r2Ohms,
            .referenceVoltage = *ref,
            .scaleLabel = "TI nominal 0-5 V, calculado 5.21 V",
            .voltsPerLed = *ref / 10.0
        };
    }

    if (mode == ScaleMode::Calibrated5V) {
        constexpr double kReferenceVoltage = 5.0;
        auto effR2 = requiredR2ForReference(kReferenceVoltage, r1Ohms);
        if (!effR2) return std::unexpected(effR2.error());
        return ResolvedScale{
            .effectiveR2Ohms = *effR2,
            .referenceVoltage = kReferenceVoltage,
            .scaleLabel = "Calibrado 0-5.00 V",
            .voltsPerLed = 0.5
        };
    }

    if (mode == ScaleMode::Project10V) {
        constexpr double kReferenceVoltage = 10.0;
        auto effR2 = requiredR2ForReference(kReferenceVoltage, r1Ohms);
        if (!effR2) return std::unexpected(effR2.error());
        return ResolvedScale{
            .effectiveR2Ohms = *effR2,
            .referenceVoltage = kReferenceVoltage,
            .scaleLabel = "Proyecto 0-10.00 V, 1 V por LED",
            .voltsPerLed = 1.0
        };
    }

    return std::unexpected("Scale mode must be 'ti-5v21', 'calibrated-5v', or 'project-10v'.");
}

std::expected<std::array<double, 10>, std::string> computeThresholds(double referenceVoltage) {
    if (!std::isfinite(referenceVoltage) || referenceVoltage <= 0.0) {
        return std::unexpected("Reference voltage must be finite and positive.");
    }
    std::array<double, 10> thresholds{};
    for (std::size_t index = 0; index < thresholds.size(); ++index) {
        thresholds[index] = (static_cast<double>(index + 1) / 10.0) * referenceVoltage;
    }
    return thresholds;
}

InputProtectionResult solveInputProtection(double inputVoltage,
                                           double referenceVoltage,
                                           double inputSeriesResistanceOhms) {
    const double absInput = std::fabs(inputVoltage);
    const bool overNoDamageLimit = absInput > kDatasheetLimits.pin5NoDamageVolts;
    double inputPinCurrentAmps = kDatasheetLimits.inputBiasCurrentMaxAmps;

    if (overNoDamageLimit) {
        inputPinCurrentAmps =
            inputSeriesResistanceOhms > 0.0
                ? (absInput - kDatasheetLimits.pin5NoDamageVolts) / inputSeriesResistanceOhms
                : std::numeric_limits<double>::infinity();
    }

    return InputProtectionResult{
        .inputPinCurrentAmps = inputPinCurrentAmps,
        .pin5CurrentLimitAmps = kDatasheetLimits.pin5CurrentLimitAmps,
        .pin5CurrentSafe =
            std::isfinite(inputPinCurrentAmps) &&
            inputPinCurrentAmps <= kDatasheetLimits.pin5CurrentLimitAmps,
        .inputOverrangeVolts = overNoDamageLimit,
        .displayOverrange = inputVoltage > referenceVoltage || inputVoltage < 0.0
    };
}

std::expected<ReferenceEnvelope, std::string> computeReferenceEnvelope(double r1Ohms,
                                                                       double r2Ohms) {
    auto nominal = referenceVoltageFromDivider(r1Ohms, r2Ohms);
    if (!nominal) return std::unexpected(nominal.error());

    const double ratio = 1.0 + r2Ohms / r1Ohms;
    return ReferenceEnvelope{
        .nominalVoltage = *nominal,
        .lowVoltageEstimate = kDatasheetLimits.internalReferenceMinVolts * ratio,
        .highVoltageEstimate =
            kDatasheetLimits.internalReferenceMaxVolts * ratio +
            kDatasheetLimits.adjustPinCurrentMaxAmps * r2Ohms,
        .adjustPinErrorTypicalVolts = kDatasheetLimits.adjustPinCurrentTypicalAmps * r2Ohms,
        .adjustPinErrorMaxVolts = kDatasheetLimits.adjustPinCurrentMaxAmps * r2Ohms,
        .internalReferenceMinVolts = kDatasheetLimits.internalReferenceMinVolts,
        .internalReferenceTypVolts = kDatasheetLimits.internalReferenceTypVolts,
        .internalReferenceMaxVolts = kDatasheetLimits.internalReferenceMaxVolts,
        .dividerAccuracyMaxPercent = kDatasheetLimits.dividerAccuracyMaxPercent
    };
}

std::map<std::string, std::vector<std::string>> buildReferenceNetlist(const Lm3914Config& config) {
    std::map<std::string, std::vector<std::string>> nodes;
    nodes["GND"] = {
        "battery.-", "probe.black", "lm3914.pin2", "lm3914.pin4", "r2.bottom", "capacitor10uF.-"
    };
    if (config.displayMode == DisplayMode::Bar) {
        nodes["VCC"] = {"battery.+", "lm3914.pin3", "lm3914.pin9"};
        nodes["MODE"] = {"lm3914.pin9", "lm3914.pin3"};
    } else {
        nodes["VCC"] = {"battery.+", "lm3914.pin3"};
        nodes["MODE"] = {"lm3914.pin9.open"};
    }
    nodes["VLED"] = {"battery.+", "led.anode.bus", "capacitor10uF.+"};
    nodes["SIGNAL"] = {
        "probe.red", "inputProtection39k.input", "inputProtection39k.output", "lm3914.pin5"
    };
    nodes["REF_OUT_RHI"] = {"lm3914.pin7", "lm3914.pin6", "r1.top"};
    nodes["REF_ADJ"] = {"lm3914.pin8", "r1.bottom", "r2.top"};

    for (std::size_t index = 0; index < kLedOutputPinByIndex.size(); ++index) {
        const int pin = kLedOutputPinByIndex[index];
        const std::string ledIdx = std::to_string(index + 1);
        nodes["LED" + ledIdx + "_CATHODE"] = {
            "lm3914.pin" + std::to_string(pin),
            "led" + ledIdx + ".cathode"
        };
    }

    return nodes;
}

std::vector<ConnectionCheck> verifyReferenceNetlist(
    const std::map<std::string, std::vector<std::string>>& nodes,
    const Lm3914Config& config) {
    bool ledPinoutOk = true;
    for (std::size_t index = 0; index < kLedOutputPinByIndex.size(); ++index) {
        const int pin = kLedOutputPinByIndex[index];
        const std::string ledIdx = std::to_string(index + 1);
        const std::string key = "LED" + ledIdx + "_CATHODE";
        const std::string pinToken = "lm3914.pin" + std::to_string(pin);
        const std::string cathodeToken = "led" + ledIdx + ".cathode";
        if (!includesAll(nodes, key, {pinToken, cathodeToken})) {
            ledPinoutOk = false;
            break;
        }
    }

    const bool vccModeOk =
        (config.displayMode == DisplayMode::Bar)
            ? includesAll(nodes, "VCC", {"lm3914.pin3", "lm3914.pin9"})
            : includesAll(nodes, "MODE", {"lm3914.pin9.open"});

    return {
        ConnectionCheck{
            .id = "gnd-pins",
            .ok = includesAll(nodes, "GND", {"lm3914.pin2", "lm3914.pin4", "capacitor10uF.-"}),
            .evidence = "GND debe unir V-, RLO y negativo del capacitor."
        },
        ConnectionCheck{
            .id = "vcc-mode",
            .ok = vccModeOk,
            .evidence = "Pin 9 a V+ activa barra; abierto activa punto."
        },
        ConnectionCheck{
            .id = "signal-pin5",
            .ok = includesAll(nodes, "SIGNAL", {"probe.red", "lm3914.pin5"}),
            .evidence = "La punta Vin+ debe llegar al pin SIG 5."
        },
        ConnectionCheck{
            .id = "reference-divider",
            .ok = includesAll(nodes, "REF_OUT_RHI", {"lm3914.pin7", "lm3914.pin6", "r1.top"}) &&
                  includesAll(nodes, "REF_ADJ", {"lm3914.pin8", "r1.bottom", "r2.top"}),
            .evidence = "REF OUT/RHI y REF ADJ deben formar el divisor R1/R2."
        },
        ConnectionCheck{
            .id = "capacitor-10uf",
            .ok = config.capacitorMicrofarads == 10.0 &&
                  includesAll(nodes, "VLED", {"capacitor10uF.+"}) &&
                  includesAll(nodes, "GND", {"capacitor10uF.-"}),
            .evidence = "El capacitor solicitado de 10 uF debe ir entre VLED y GND con polaridad."
        },
        ConnectionCheck{
            .id = "led-pinout",
            .ok = ledPinoutOk,
            .evidence = "LED1 usa pin 1; LED2-LED10 usan pines 18..10."
        }
    };
}

std::expected<Lm3914Result, std::string> solveLm3914DcOperatingPoint(const Lm3914Config& cfg) {
    if (auto valid = validateConfig(cfg); !valid) {
        return std::unexpected(valid.error());
    }

    auto scale = resolveScale(cfg.scaleMode, cfg.r1Ohms, cfg.r2Ohms);
    if (!scale) return std::unexpected(scale.error());

    auto thresholds = computeThresholds(scale->referenceVoltage);
    if (!thresholds) return std::unexpected(thresholds.error());

    auto ledCurrent = ledCurrentFromR1(cfg.r1Ohms);
    if (!ledCurrent) return std::unexpected(ledCurrent.error());

    auto refEnvelope = computeReferenceEnvelope(cfg.r1Ohms, scale->effectiveR2Ohms);
    if (!refEnvelope) return std::unexpected(refEnvelope.error());

    const double clampedInput = std::max(0.0, cfg.inputVoltage);
    int activeThresholdIndex = -1;
    int barLitCount = 0;
    for (std::size_t index = 0; index < thresholds->size(); ++index) {
        if (clampedInput >= (*thresholds)[index]) {
            activeThresholdIndex = static_cast<int>(index);
            ++barLitCount;
        }
    }
    const int dotLed = activeThresholdIndex >= 0 ? activeThresholdIndex : -1;
    const int litCount =
        (cfg.displayMode == DisplayMode::Bar) ? barLitCount : (dotLed >= 0 ? 1 : 0);

    const double capacitorFarads = cfg.capacitorMicrofarads * 1e-6;
    const double steadyStateLedLoadAmps = static_cast<double>(litCount) * (*ledCurrent);
    const double railTimeConstantSeconds = cfg.sourceResistanceOhms * capacitorFarads;
    const double steadyStateRailDroopVolts = steadyStateLedLoadAmps * cfg.sourceResistanceOhms;
    const double minimumSupplyVoltage =
        scale->referenceVoltage + kDatasheetLimits.outputDriverDropoutVolts;
    const bool supplyValid = cfg.supplyVoltage >= minimumSupplyVoltage;
    const double outputDriverVoltage =
        std::max(0.0, cfg.supplyVoltage - cfg.ledForwardVoltage - steadyStateRailDroopVolts);
    const double driverPowerPerLed = outputDriverVoltage * (*ledCurrent);
    const double transitionWidth = std::max(scale->referenceVoltage * 0.002, 0.005);

    std::array<LedState, 10> ledStates{};
    for (std::size_t index = 0; index < thresholds->size(); ++index) {
        const double thresholdVoltage = (*thresholds)[index];
        const bool on =
            (cfg.displayMode == DisplayMode::Bar)
                ? (clampedInput >= thresholdVoltage)
                : (static_cast<int>(index) == dotLed);
        const double distance = clampedInput - thresholdVoltage;
        const double brightness =
            on ? clamp01(0.72 + std::min(0.28, std::max(0.0, distance) / transitionWidth)) : 0.0;

        ledStates[index] = LedState{
            .index = static_cast<int>(index + 1),
            .thresholdVoltage = thresholdVoltage,
            .on = on,
            .brightness = brightness,
            .currentAmps = on ? *ledCurrent : 0.0,
            .driverPowerWatts = on ? driverPowerPerLed : 0.0,
            .outputPin = kLedOutputPinByIndex[index],
            .label = std::to_string(index + 1)
        };
    }

    const InputProtectionResult inputProtection =
        solveInputProtection(cfg.inputVoltage, scale->referenceVoltage, cfg.inputSeriesResistanceOhms);
    const PowerResult power = solvePower(cfg, litCount, *ledCurrent, outputDriverVoltage);
    auto netlistNodes = buildReferenceNetlist(cfg);
    auto connectionChecks = verifyReferenceNetlist(netlistNodes, cfg);
    auto warnings = buildWarnings(
        cfg,
        scale->referenceVoltage,
        minimumSupplyVoltage,
        litCount,
        inputProtection,
        power,
        connectionChecks);

    return Lm3914Result{
        .solverType = std::string(kSolverType),
        .effectiveR2Ohms = scale->effectiveR2Ohms,
        .referenceVoltage = scale->referenceVoltage,
        .referenceEnvelope = *refEnvelope,
        .ledCurrentAmps = *ledCurrent,
        .thresholds = *thresholds,
        .ledStates = std::move(ledStates),
        .litCount = litCount,
        .activeLed = dotLed + 1,
        .minimumSupplyVoltage = minimumSupplyVoltage,
        .supplyValid = supplyValid,
        .capacitorFarads = capacitorFarads,
        .railTimeConstantSeconds = railTimeConstantSeconds,
        .steadyStateLedLoadAmps = steadyStateLedLoadAmps,
        .steadyStateRailDroopVolts = steadyStateRailDroopVolts,
        .inputProtection = inputProtection,
        .power = power,
        .pinout = kLm3914Pinout,
        .netlistNodes = std::move(netlistNodes),
        .connectionChecks = std::move(connectionChecks),
        .warnings = std::move(warnings),
        .scaleLabel = std::move(scale->scaleLabel),
        .voltsPerLed = scale->voltsPerLed
    };
}

std::expected<Lm3914Result, std::string> computeLm3914(const Lm3914Config& cfg) {
    return solveLm3914DcOperatingPoint(cfg);
}

std::string lm3914ToJson(const Lm3914Config& cfg, const Lm3914Result& res) {
    std::ostringstream os;
    os.imbue(std::locale::classic());

    auto bstr = [](bool v) noexcept { return v ? "true" : "false"; };

    os << "{";
    os << "\"appVersion\":" << jsonEscape(kAppVersion) << ",";

    // Config block
    os << "\"config\":{";
    os << "\"inputVoltage\":" << formatJsonNum(cfg.inputVoltage) << ",";
    os << "\"supplyVoltage\":" << formatJsonNum(cfg.supplyVoltage) << ",";
    os << "\"displayMode\":" << jsonEscape(toString(cfg.displayMode)) << ",";
    os << "\"scaleMode\":" << jsonEscape(toString(cfg.scaleMode)) << ",";
    os << "\"r1Ohms\":" << formatJsonNum(cfg.r1Ohms) << ",";
    os << "\"r2Ohms\":" << formatJsonNum(cfg.r2Ohms) << ",";
    os << "\"capacitorMicrofarads\":" << formatJsonNum(cfg.capacitorMicrofarads) << ",";
    os << "\"sourceResistanceOhms\":" << formatJsonNum(cfg.sourceResistanceOhms) << ",";
    os << "\"inputSeriesResistanceOhms\":" << formatJsonNum(cfg.inputSeriesResistanceOhms) << ",";
    os << "\"ledForwardVoltage\":" << formatJsonNum(cfg.ledForwardVoltage) << ",";
    os << "\"ambientCelsius\":" << formatJsonNum(cfg.ambientCelsius);
    os << "},";

    // Result block
    os << "\"result\":{";
    os << "\"solverType\":" << jsonEscape(res.solverType) << ",";
    os << "\"effectiveR2Ohms\":" << formatJsonNum(res.effectiveR2Ohms) << ",";
    os << "\"referenceVoltage\":" << formatJsonNum(res.referenceVoltage) << ",";

    os << "\"referenceEnvelope\":{";
    os << "\"nominalVoltage\":" << formatJsonNum(res.referenceEnvelope.nominalVoltage) << ",";
    os << "\"lowVoltageEstimate\":" << formatJsonNum(res.referenceEnvelope.lowVoltageEstimate) << ",";
    os << "\"highVoltageEstimate\":" << formatJsonNum(res.referenceEnvelope.highVoltageEstimate) << ",";
    os << "\"adjustPinErrorTypicalVolts\":" << formatJsonNum(res.referenceEnvelope.adjustPinErrorTypicalVolts) << ",";
    os << "\"adjustPinErrorMaxVolts\":" << formatJsonNum(res.referenceEnvelope.adjustPinErrorMaxVolts) << ",";
    os << "\"internalReferenceMinVolts\":" << formatJsonNum(res.referenceEnvelope.internalReferenceMinVolts) << ",";
    os << "\"internalReferenceTypVolts\":" << formatJsonNum(res.referenceEnvelope.internalReferenceTypVolts) << ",";
    os << "\"internalReferenceMaxVolts\":" << formatJsonNum(res.referenceEnvelope.internalReferenceMaxVolts) << ",";
    os << "\"dividerAccuracyMaxPercent\":" << formatJsonNum(res.referenceEnvelope.dividerAccuracyMaxPercent);
    os << "},";

    os << "\"ledCurrentAmps\":" << formatJsonNum(res.ledCurrentAmps) << ",";

    os << "\"thresholds\":[";
    for (std::size_t i = 0; i < res.thresholds.size(); ++i) {
        if (i > 0) os << ",";
        os << formatJsonNum(res.thresholds[i]);
    }
    os << "],";

    os << "\"ledStates\":[";
    for (std::size_t i = 0; i < res.ledStates.size(); ++i) {
        const auto& led = res.ledStates[i];
        if (i > 0) os << ",";
        os << "{";
        os << "\"index\":" << led.index << ",";
        os << "\"thresholdVoltage\":" << formatJsonNum(led.thresholdVoltage) << ",";
        os << "\"on\":" << bstr(led.on) << ",";
        os << "\"brightness\":" << formatJsonNum(led.brightness) << ",";
        os << "\"currentAmps\":" << formatJsonNum(led.currentAmps) << ",";
        os << "\"driverPowerWatts\":" << formatJsonNum(led.driverPowerWatts) << ",";
        os << "\"outputPin\":" << led.outputPin << ",";
        os << "\"label\":" << jsonEscape(led.label);
        os << "}";
    }
    os << "],";

    os << "\"litCount\":" << res.litCount << ",";
    os << "\"activeLed\":" << res.activeLed << ",";
    os << "\"minimumSupplyVoltage\":" << formatJsonNum(res.minimumSupplyVoltage) << ",";
    os << "\"supplyValid\":" << bstr(res.supplyValid) << ",";
    os << "\"capacitorFarads\":" << formatJsonNum(res.capacitorFarads) << ",";
    os << "\"railTimeConstantSeconds\":" << formatJsonNum(res.railTimeConstantSeconds) << ",";
    os << "\"steadyStateLedLoadAmps\":" << formatJsonNum(res.steadyStateLedLoadAmps) << ",";
    os << "\"steadyStateRailDroopVolts\":" << formatJsonNum(res.steadyStateRailDroopVolts) << ",";

    os << "\"inputProtection\":{";
    os << "\"inputPinCurrentAmps\":" << formatJsonNum(res.inputProtection.inputPinCurrentAmps) << ",";
    os << "\"pin5CurrentLimitAmps\":" << formatJsonNum(res.inputProtection.pin5CurrentLimitAmps) << ",";
    os << "\"pin5CurrentSafe\":" << bstr(res.inputProtection.pin5CurrentSafe) << ",";
    os << "\"inputOverrangeVolts\":" << bstr(res.inputProtection.inputOverrangeVolts) << ",";
    os << "\"displayOverrange\":" << bstr(res.inputProtection.displayOverrange);
    os << "},";

    os << "\"power\":{";
    os << "\"outputDriverVoltage\":" << formatJsonNum(res.power.outputDriverVoltage) << ",";
    os << "\"ledDriverPowerWatts\":" << formatJsonNum(res.power.ledDriverPowerWatts) << ",";
    os << "\"standbyPowerWatts\":" << formatJsonNum(res.power.standbyPowerWatts) << ",";
    os << "\"totalChipPowerWatts\":" << formatJsonNum(res.power.totalChipPowerWatts) << ",";
    os << "\"maxPackagePowerWatts\":" << formatJsonNum(res.power.maxPackagePowerWatts) << ",";
    os << "\"thermalResistanceCPerW\":" << formatJsonNum(res.power.thermalResistanceCPerW) << ",";
    os << "\"estimatedJunctionCelsius\":" << formatJsonNum(res.power.estimatedJunctionCelsius) << ",";
    os << "\"thermalSafe\":" << bstr(res.power.thermalSafe);
    os << "},";

    os << "\"pinout\":[";
    for (std::size_t i = 0; i < res.pinout.size(); ++i) {
        if (i > 0) os << ",";
        os << "{";
        os << "\"pin\":" << res.pinout[i].pin << ",";
        os << "\"name\":" << jsonEscape(res.pinout[i].name) << ",";
        os << "\"role\":" << jsonEscape(res.pinout[i].role);
        os << "}";
    }
    os << "],";

    os << "\"netlistNodes\":{";
    bool firstNode = true;
    for (const auto& [nodeName, terminals] : res.netlistNodes) {
        if (!firstNode) os << ",";
        firstNode = false;
        os << jsonEscape(nodeName) << ":[";
        for (std::size_t i = 0; i < terminals.size(); ++i) {
            if (i > 0) os << ",";
            os << jsonEscape(terminals[i]);
        }
        os << "]";
    }
    os << "},";

    os << "\"connectionChecks\":[";
    for (std::size_t i = 0; i < res.connectionChecks.size(); ++i) {
        const auto& chk = res.connectionChecks[i];
        if (i > 0) os << ",";
        os << "{";
        os << "\"id\":" << jsonEscape(chk.id) << ",";
        os << "\"ok\":" << bstr(chk.ok) << ",";
        os << "\"evidence\":" << jsonEscape(chk.evidence);
        os << "}";
    }
    os << "],";

    os << "\"warnings\":[";
    for (std::size_t i = 0; i < res.warnings.size(); ++i) {
        if (i > 0) os << ",";
        os << jsonEscape(res.warnings[i]);
    }
    os << "],";

    os << "\"scaleLabel\":" << jsonEscape(res.scaleLabel) << ",";
    os << "\"voltsPerLed\":" << formatJsonNum(res.voltsPerLed);
    os << "}";

    os << "}";
    return os.str();
}

std::string exportLm3914SpiceSubcircuit(const Lm3914Config& cfg) {
    auto solved = solveLm3914DcOperatingPoint(cfg);
    if (!solved) {
        return "* LM3914 SPICE Export Error: " + solved.error() + "\n";
    }

    const Lm3914Result& res = *solved;
    const double rSrcSpice = std::max(1e-6, cfg.sourceResistanceOhms);
    const double rInSpice = std::max(1e-6, cfg.inputSeriesResistanceOhms);
    const double standbyCurrent = interpolate(
        cfg.supplyVoltage,
        5.0,
        kDatasheetLimits.standbyCurrentAt5VMaxAmps,
        20.0,
        kDatasheetLimits.standbyCurrentAt20VMaxAmps);

    // Calibrate Shockley LED diode emission coefficient n for target ledForwardVoltage at I_LED
    // using physical thermal voltage Vt = k_B * T / q at cfg.ambientCelsius.
    constexpr double kBoltzmann = 1.380649e-23;
    constexpr double kElemCharge = 1.602176634e-19;
    constexpr double kLedIs = 1e-15;
    constexpr double kLedRs = 1.0;
    const double tempK = cfg.ambientCelsius + 273.15;
    const double vt = (kBoltzmann * tempK) / kElemCharge;
    const double iLed = std::max(1e-6, res.ledCurrentAmps);
    const double targetDiodeDrop = std::max(0.2, cfg.ledForwardVoltage - iLed * kLedRs);
    const double ledEmissionN = std::clamp(
        targetDiodeDrop / (vt * std::log(iLed / kLedIs)),
        1.0,
        10.0);

    std::ostringstream os;
    os.imbue(std::locale::classic());

    os << "* LM3914 Optical Voltmeter (TEC EL-2110 Proyecto 1) - ngspice-47 Netlist & Subcircuit\n";
    os << "* AppVersion: " << kAppVersion << "\n";
    os << "* Mode: " << toString(cfg.displayMode) << " | Scale: " << toString(cfg.scaleMode)
       << " (" << res.scaleLabel << ")\n";
    os << "* Expected DC: Vref=" << formatFixed(res.referenceVoltage, 6)
       << " V, R1=" << formatSpiceNum(cfg.r1Ohms)
       << " Ohm, R2_eff=" << formatSpiceNum(res.effectiveR2Ohms)
       << " Ohm, I_LED=" << formatFixed(res.ledCurrentAmps * 1000.0, 4) << " mA\n";
    os << ".options gmin=1e-12 rshunt=1e12 reltol=1e-4 abstol=1e-12 vntol=1e-6\n";
    os << ".temp " << formatSpiceNum(cfg.ambientCelsius) << "\n\n";

    // Reusable 18-pin PDIP LM3914 datasheet macro-subcircuit (pins 1..18 exact TI pinout)
    os << "* ============================================================================\n";
    os << "* Subcircuito TI LM3914 (encapsulado PDIP-18, orden exacto de pines 1..18)\n";
    os << "*  1:LED1  2:V-  3:V+  4:RLO  5:SIG  6:RHI  7:REF_OUT  8:REF_ADJ  9:MODE\n";
    os << "* 10:LED10 11:LED9 12:LED8 13:LED7 14:LED6 15:LED5 16:LED4 17:LED3 18:LED2\n";
    os << "* ============================================================================\n";
    os << ".subckt lm3914_macro p1_led1 p2_vminus p3_vplus p4_rlo p5_sig p6_rhi "
          "p7_refout p8_refadj p9_mode "
          "p10_led10 p11_led9 p12_led8 p13_led7 p14_led6 p15_led5 p16_led4 p17_led3 p18_led2\n";
    os << "+ params: i_led=" << formatSpiceNum(res.ledCurrentAmps)
       << " i_stby=" << formatSpiceNum(standbyCurrent)
       << " v_ref_bg=" << formatSpiceNum(kDatasheetLimits.internalReferenceNominalVolts)
       << " v_clamp=" << formatSpiceNum(kDatasheetLimits.pin5NoDamageVolts)
       << " r_step=" << formatSpiceNum(kDatasheetLimits.internalDividerStepOhms) << "\n";

    os << "* Referencia flotante interna de 1.25 V entre REF OUT (pin 7) y REF ADJ (pin 8)\n";
    os << "e_ref_buf n_ref_i p2_vminus p8_refadj p2_vminus 1.0\n";
    os << "v_ref_bg p7_refout n_ref_i dc {v_ref_bg}\n";
    os << "r_adj_leak p8_refadj p2_vminus 1e12\n\n";

    os << "* Escalera resistiva interna de 10 pasos x 1 kOhm (10 kOhm entre RHI pin 6 y RLO pin 4)\n";
    os << "r_lad10 p6_rhi tap9 {r_step}\n";
    os << "r_lad9  tap9   tap8 {r_step}\n";
    os << "r_lad8  tap8   tap7 {r_step}\n";
    os << "r_lad7  tap7   tap6 {r_step}\n";
    os << "r_lad6  tap6   tap5 {r_step}\n";
    os << "r_lad5  tap5   tap4 {r_step}\n";
    os << "r_lad4  tap4   tap3 {r_step}\n";
    os << "r_lad3  tap3   tap2 {r_step}\n";
    os << "r_lad2  tap2   tap1 {r_step}\n";
    os << "r_lad1  tap1   p4_rlo {r_step}\n\n";

    os << "* Proteccion de entrada Pin 5 (SIG): alta impedancia + abrazaderas +-35 V\n";
    os << "r_sig_in p5_sig p2_vminus 100Meg\n";
    os << "v_clamp_hi n_clamp_hi p2_vminus dc {v_clamp}\n";
    os << "v_clamp_lo p2_vminus n_clamp_lo dc {v_clamp}\n";
    os << "d_clamp_hi p5_sig n_clamp_hi d_lm3914_clamp\n";
    os << "d_clamp_lo n_clamp_lo p5_sig d_lm3914_clamp\n";
    os << ".model d_lm3914_clamp d(is=1e-12 n=0.1 rs=1)\n\n";

    os << "* Deteccion de pin 9 (MODE): conectado a V+ => barra (1), abierto => punto (0)\n";
    os << "r_mode_pd p9_mode p2_vminus 1Meg\n";
    os << "b_mode bar_en p2_vminus v = 0.5*(1 + tanh((v(p9_mode,p2_vminus) - (v(p3_vplus,p2_vminus) - 0.5))/0.05))\n";
    os << "r_mode_load bar_en p2_vminus 100k\n\n";

    os << "* 10 comparadores analogicos (transicion suave de 2 mV para convergencia DC/tran)\n";
    for (int k = 1; k <= 9; ++k) {
        os << "b_cmp" << k << " cmp" << k << " p2_vminus v = 0.5*(1 + tanh((v(p5_sig,p2_vminus) - v(tap"
           << k << ",p2_vminus))/0.002))\n";
        os << "r_cmp" << k << " cmp" << k << " p2_vminus 100k\n";
    }
    os << "b_cmp10 cmp10 p2_vminus v = 0.5*(1 + tanh((v(p5_sig,p2_vminus) - v(p6_rhi,p2_vminus))/0.002))\n";
    os << "r_cmp10 cmp10 p2_vminus 100k\n\n";

    os << "* 10 sumideros de corriente constante regulados (I_LED = 12.5 / R1) con logica barra/punto\n";
    static constexpr std::array<std::string_view, 10> kLedSubcktPins = {
        "p1_led1", "p18_led2", "p17_led3", "p16_led4", "p15_led5",
        "p14_led6", "p13_led7", "p12_led8", "p11_led9", "p10_led10"
    };
    for (int k = 1; k <= 10; ++k) {
        const std::string_view pinName = kLedSubcktPins[static_cast<std::size_t>(k - 1)];
        if (k < 10) {
            os << "b_sink" << k << " " << pinName << " p2_vminus i = {i_led}*v(cmp" << k
               << ",p2_vminus)*(v(bar_en,p2_vminus)+(1-v(bar_en,p2_vminus))*(1-v(cmp" << (k + 1)
               << ",p2_vminus)))*0.5*(1+tanh((v(" << pinName << ",p2_vminus)-0.4)/0.1))\n";
        } else {
            os << "b_sink10 " << pinName
               << " p2_vminus i = {i_led}*v(cmp10,p2_vminus)*0.5*(1+tanh((v(" << pinName
               << ",p2_vminus)-0.4)/0.1))\n";
        }
        os << "r_leak" << k << " " << pinName << " p2_vminus 10Meg\n";
    }
    os << "\n* Corriente de reposo del integrado (4.2 mA @ 5 V .. 9.2 mA @ 20 V)\n";
    os << "b_stby p3_vplus p2_vminus i = {i_stby}*0.5*(1+tanh((v(p3_vplus,p2_vminus)-1.5)/0.2))\n";
    os << "r_vplus_leak p3_vplus p2_vminus 10Meg\n";
    os << ".ends lm3914_macro\n\n";

    // External testbench circuit matching Lm3914Config
    os << "* ============================================================================\n";
    os << "* Circuito externo de referencia (alimentacion, desacople, divisor, proteccion, LEDs)\n";
    os << "* ============================================================================\n";
    os << "v_sup v_bat 0 dc " << formatSpiceNum(cfg.supplyVoltage) << "\n";
    os << "r_src v_bat vled " << formatSpiceNum(rSrcSpice) << "\n";
    os << "c_dec vled 0 " << formatSpiceNum(cfg.capacitorMicrofarads) << "u\n";
    os << "v_vplus_tie vled vplus dc 0\n\n";

    os << "* Entrada analogica con resistencia serie de proteccion en pin 5 (39 kOhm nominal)\n";
    os << "v_in vin_src 0 dc " << formatSpiceNum(cfg.inputVoltage) << "\n";
    os << "r_in_prot vin_src sig " << formatSpiceNum(rInSpice) << "\n\n";

    os << "* Divisor de voltaje de referencia: Vref = 1.25 * (1 + R2/R1)\n";
    os << "r_1 ref_out ref_adj " << formatSpiceNum(cfg.r1Ohms) << "\n";
    os << "r_2 ref_adj 0 " << formatSpiceNum(res.effectiveR2Ohms) << "\n";
    os << "v_rhi_tie ref_out rhi dc 0\n\n";

    if (cfg.displayMode == DisplayMode::Bar) {
        os << "* Modo BARRA: pin 9 (MODE) conectado a V+\n";
        os << "v_mode_tie vplus mode_pin dc 0\n\n";
    } else {
        os << "* Modo PUNTO: pin 9 (MODE) abierto (flotante con pull-down interno)\n\n";
    }

    os << "* Arreglo de 10 LEDs (anodos al riel VLED, catodos a pines 1 y 18..10)\n";
    os << ".model d_led_model d(is=" << formatSpiceNum(kLedIs)
       << " n=" << formatSpiceNum(ledEmissionN)
       << " rs=" << formatSpiceNum(kLedRs) << ")\n";
    for (int k = 1; k <= 10; ++k) {
        os << "d_led" << k << " vled led" << k << "_k d_led_model\n";
    }
    os << "\n* Instancia U1 (LM3914 PDIP-18)\n";
    os << "x_u1 led1_k 0 vplus 0 sig rhi ref_out ref_adj mode_pin "
          "led10_k led9_k led8_k led7_k led6_k led5_k led4_k led3_k led2_k lm3914_macro\n";
    os << "+ i_led=" << formatSpiceNum(res.ledCurrentAmps)
       << " i_stby=" << formatSpiceNum(standbyCurrent)
       << " v_ref_bg=" << formatSpiceNum(kDatasheetLimits.internalReferenceNominalVolts)
       << " v_clamp=" << formatSpiceNum(kDatasheetLimits.pin5NoDamageVolts)
       << " r_step=" << formatSpiceNum(kDatasheetLimits.internalDividerStepOhms) << "\n\n";

    os << ".op\n";
    os << ".end\n";
    return os.str();
}

} // namespace lab::electronics
