// lm3914_tests — pruebas unitarias, de rutas negativas, JSON RFC 8259 y SPICE
// para el modelo C++23 del Voltimetro Luminico LM3914 (TEC EL-2110 Proyecto 1).

#include "electronics/lm3914.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <limits>
#include <string>
#include <string_view>
#include <vector>

using namespace lab::electronics;

namespace {

int gPass = 0;
int gFail = 0;

void check(const char* name, bool cond, const std::string& detail = "") {
    if (cond) {
        ++gPass;
        std::printf("  ok   %s%s%s\n", name, detail.empty() ? "" : " -> ", detail.c_str());
    } else {
        ++gFail;
        std::printf("  FAIL %s%s%s\n", name, detail.empty() ? "" : " -> ", detail.c_str());
    }
}

bool approx(double a, double b, double tol) {
    return std::isfinite(a) && std::isfinite(b) && std::fabs(a - b) <= tol;
}

std::string fmtVal(double v, int digits = 6) {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.*f", digits, v);
    return buf;
}

std::vector<int> litLedIndices(const Lm3914Result& res) {
    std::vector<int> out;
    for (const auto& led : res.ledStates) {
        if (led.on) out.push_back(led.index);
    }
    return out;
}

bool hasWarningContaining(const Lm3914Result& res, std::string_view needle) {
    return std::any_of(res.warnings.begin(), res.warnings.end(), [needle](const std::string& w) {
        return w.find(needle) != std::string::npos;
    });
}

// Strict RFC 8259 JSON syntax validator (no external libraries)
class StrictJsonValidator {
public:
    explicit StrictJsonValidator(std::string_view input) : s_(input) {}

    bool validate() {
        skipWs();
        if (!parseValue(0)) return false;
        skipWs();
        return pos_ == s_.size();
    }

    std::size_t errorPos() const noexcept { return pos_; }

private:
    std::string_view s_;
    std::size_t pos_ = 0;

    void skipWs() {
        while (pos_ < s_.size()) {
            const char c = s_[pos_];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') ++pos_;
            else break;
        }
    }

    bool consumeLiteral(std::string_view lit) {
        if (s_.substr(pos_, lit.size()) == lit) {
            pos_ += lit.size();
            return true;
        }
        return false;
    }

    bool parseValue(int depth) {
        if (depth > 64 || pos_ >= s_.size()) return false;
        const char c = s_[pos_];
        if (c == '{') return parseObject(depth + 1);
        if (c == '[') return parseArray(depth + 1);
        if (c == '"') return parseString();
        if (c == 't') return consumeLiteral("true");
        if (c == 'f') return consumeLiteral("false");
        if (c == 'n') return consumeLiteral("null");
        if (c == '-' || (c >= '0' && c <= '9')) return parseNumber();
        return false;
    }

    bool parseObject(int depth) {
        if (pos_ >= s_.size() || s_[pos_] != '{') return false;
        ++pos_;
        skipWs();
        if (pos_ < s_.size() && s_[pos_] == '}') {
            ++pos_;
            return true;
        }
        while (true) {
            skipWs();
            if (!parseString()) return false;
            skipWs();
            if (pos_ >= s_.size() || s_[pos_] != ':') return false;
            ++pos_;
            skipWs();
            if (!parseValue(depth)) return false;
            skipWs();
            if (pos_ >= s_.size()) return false;
            if (s_[pos_] == '}') {
                ++pos_;
                return true;
            }
            if (s_[pos_] != ',') return false;
            ++pos_;
        }
    }

    bool parseArray(int depth) {
        if (pos_ >= s_.size() || s_[pos_] != '[') return false;
        ++pos_;
        skipWs();
        if (pos_ < s_.size() && s_[pos_] == ']') {
            ++pos_;
            return true;
        }
        while (true) {
            skipWs();
            if (!parseValue(depth)) return false;
            skipWs();
            if (pos_ >= s_.size()) return false;
            if (s_[pos_] == ']') {
                ++pos_;
                return true;
            }
            if (s_[pos_] != ',') return false;
            ++pos_;
        }
    }

    bool parseString() {
        if (pos_ >= s_.size() || s_[pos_] != '"') return false;
        ++pos_;
        while (pos_ < s_.size()) {
            const unsigned char c = static_cast<unsigned char>(s_[pos_]);
            if (c == '"') {
                ++pos_;
                return true;
            }
            if (c < 0x20) return false;
            if (c == '\\') {
                ++pos_;
                if (pos_ >= s_.size()) return false;
                const char esc = s_[pos_++];
                if (esc == '"' || esc == '\\' || esc == '/' || esc == 'b' ||
                    esc == 'f' || esc == 'n' || esc == 'r' || esc == 't') {
                    continue;
                }
                if (esc == 'u') {
                    for (int i = 0; i < 4; ++i) {
                        if (pos_ >= s_.size() ||
                            !std::isxdigit(static_cast<unsigned char>(s_[pos_++]))) {
                            return false;
                        }
                    }
                    continue;
                }
                return false;
            }
            ++pos_;
        }
        return false;
    }

    bool parseNumber() {
        if (pos_ < s_.size() && s_[pos_] == '-') ++pos_;
        if (pos_ >= s_.size()) return false;
        if (s_[pos_] == '0') {
            ++pos_;
        } else if (s_[pos_] >= '1' && s_[pos_] <= '9') {
            while (pos_ < s_.size() && s_[pos_] >= '0' && s_[pos_] <= '9') ++pos_;
        } else {
            return false;
        }
        if (pos_ < s_.size() && s_[pos_] == '.') {
            ++pos_;
            if (pos_ >= s_.size() || !(s_[pos_] >= '0' && s_[pos_] <= '9')) return false;
            while (pos_ < s_.size() && s_[pos_] >= '0' && s_[pos_] <= '9') ++pos_;
        }
        if (pos_ < s_.size() && (s_[pos_] == 'e' || s_[pos_] == 'E')) {
            ++pos_;
            if (pos_ < s_.size() && (s_[pos_] == '+' || s_[pos_] == '-')) ++pos_;
            if (pos_ >= s_.size() || !(s_[pos_] >= '0' && s_[pos_] <= '9')) return false;
            while (pos_ < s_.size() && s_[pos_] >= '0' && s_[pos_] <= '9') ++pos_;
        }
        return true;
    }
};

int exportSpiceScenario(std::string_view scenario, const std::string& outPath) {
    Lm3914Config cfg = kDefaultConfig;
    if (scenario == "ti-5v21-bar") {
        cfg.scaleMode = ScaleMode::Ti5V21;
        cfg.displayMode = DisplayMode::Bar;
        cfg.inputVoltage = 2.65;
        cfg.supplyVoltage = 9.0;
    } else if (scenario == "calibrated-5v-dot") {
        cfg.scaleMode = ScaleMode::Calibrated5V;
        cfg.displayMode = DisplayMode::Dot;
        cfg.inputVoltage = 2.75;
        cfg.supplyVoltage = 9.0;
    } else if (scenario == "project-10v-bar") {
        cfg.scaleMode = ScaleMode::Project10V;
        cfg.displayMode = DisplayMode::Bar;
        cfg.inputVoltage = 5.5;
        cfg.supplyVoltage = 12.0;
    } else if (scenario == "pin5-overvoltage-50v") {
        cfg.scaleMode = ScaleMode::Project10V;
        cfg.displayMode = DisplayMode::Bar;
        cfg.inputVoltage = 50.0;
        cfg.supplyVoltage = 12.0;
        cfg.inputSeriesResistanceOhms = 39000.0;
    } else {
        std::fprintf(stderr, "Unknown scenario: %.*s\n",
                     static_cast<int>(scenario.size()), scenario.data());
        return 2;
    }

    const std::string spice = exportLm3914SpiceSubcircuit(cfg);
    std::ofstream out(outPath, std::ios::binary);
    if (!out) {
        std::fprintf(stderr, "Failed to open output file: %s\n", outPath.c_str());
        return 3;
    }
    out << spice;
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    if (argc == 4 && std::string_view(argv[1]) == "--export-spice") {
        return exportSpiceScenario(argv[2], argv[3]);
    }
    if (argc != 1) {
        std::fprintf(stderr, "usage: lm3914_tests [--export-spice <scenario> <out.cir>]\n");
        return 2;
    }

    std::printf("CXX_MODE __cplusplus=%ld __cpp_lib_expected=%ld",
                long(__cplusplus), long(__cpp_lib_expected));
#ifdef _MSVC_LANG
    std::printf(" _MSVC_LANG=%ld _MSC_VER=%d", long(_MSVC_LANG), int(_MSC_VER));
#endif
    std::printf("\n");

    std::printf("== 1. Pinout 18-pin PDIP y conversiones de enum ==\n");
    {
        check("pinout tiene 18 pines exactos", kLm3914Pinout.size() == 18);
        bool seqOk = true;
        for (std::size_t i = 0; i < kLm3914Pinout.size(); ++i) {
            if (kLm3914Pinout[i].pin != static_cast<int>(i + 1)) seqOk = false;
        }
        check("pines numerados 1..18 en orden", seqOk);
        check("pin 1=LED1, 2=V-, 3=V+, 4=RLO, 5=SIG, 6=RHI, 7=REF OUT, 8=REF ADJ, 9=MODE",
              kLm3914Pinout[0].name == "LED1" &&
              kLm3914Pinout[1].name == "V-" &&
              kLm3914Pinout[2].name == "V+" &&
              kLm3914Pinout[3].name == "RLO" &&
              kLm3914Pinout[4].name == "SIG" &&
              kLm3914Pinout[5].name == "RHI" &&
              kLm3914Pinout[6].name == "REF OUT" &&
              kLm3914Pinout[7].name == "REF ADJ" &&
              kLm3914Pinout[8].name == "MODE");
        check("pines 10..18 son LED10..LED2",
              kLm3914Pinout[9].name == "LED10" &&
              kLm3914Pinout[10].name == "LED9" &&
              kLm3914Pinout[11].name == "LED8" &&
              kLm3914Pinout[12].name == "LED7" &&
              kLm3914Pinout[13].name == "LED6" &&
              kLm3914Pinout[14].name == "LED5" &&
              kLm3914Pinout[15].name == "LED4" &&
              kLm3914Pinout[16].name == "LED3" &&
              kLm3914Pinout[17].name == "LED2");
        const std::array<int, 10> expectedLedPins = {1, 18, 17, 16, 15, 14, 13, 12, 11, 10};
        check("kLedOutputPinByIndex = [1,18,17,16,15,14,13,12,11,10]",
              kLedOutputPinByIndex == expectedLedPins);

        auto dmBar = parseDisplayMode("bar");
        auto dmDot = parseDisplayMode("dot");
        auto dmBad = parseDisplayMode("graph");
        check("parseDisplayMode valido e invalido",
              dmBar && *dmBar == DisplayMode::Bar && toString(*dmBar) == "bar" &&
              dmDot && *dmDot == DisplayMode::Dot && toString(*dmDot) == "dot" &&
              !dmBad && !dmBad.error().empty());

        auto smTi = parseScaleMode("ti-5v21");
        auto smCal = parseScaleMode("calibrated-5v");
        auto smProj = parseScaleMode("project-10v");
        auto smBad = parseScaleMode("20v");
        check("parseScaleMode valido e invalido",
              smTi && *smTi == ScaleMode::Ti5V21 && toString(*smTi) == "ti-5v21" &&
              smCal && *smCal == ScaleMode::Calibrated5V && toString(*smCal) == "calibrated-5v" &&
              smProj && *smProj == ScaleMode::Project10V && toString(*smProj) == "project-10v" &&
              !smBad && !smBad.error().empty());
    }

    std::printf("== 2. Escala TI 5.21 V (R1=1210, R2=3830) ==\n");
    {
        auto vref = referenceVoltageFromDivider(1210.0, 3830.0);
        auto iled = ledCurrentFromR1(1210.0);
        check("Vref = 1.25*(1 + 3830/1210) = 5.206612 V",
              vref && approx(*vref, 5.206611570247934, 1e-6),
              vref ? fmtVal(*vref, 6) + " V" : vref.error());
        check("I_LED = 12.5/1210 = 10.3306 mA",
              iled && approx(*iled, 0.010330578512396695, 1e-7),
              iled ? fmtVal(*iled * 1000.0, 4) + " mA" : iled.error());

        Lm3914Config cfg = kDefaultConfig;
        auto defRes = solveLm3914DcOperatingPoint(cfg);
        check("DEFAULT_CONFIG resuelve correctamente", defRes.has_value());
        if (defRes) {
            check("solverType == datasheet_macro_dc_solver",
                  defRes->solverType == "datasheet_macro_dc_solver");
            check("capacitorFarads == 10e-6 F", approx(defRes->capacitorFarads, 10e-6, 1e-12));
            check("railTimeConstantSeconds == 8e-6 s",
                  approx(defRes->railTimeConstantSeconds, 8e-6, 1e-12));
            check("referenceEnvelope.adjustPinErrorTypicalVolts == 0.28725 V",
                  approx(defRes->referenceEnvelope.adjustPinErrorTypicalVolts, 0.28725, 1e-6),
                  fmtVal(defRes->referenceEnvelope.adjustPinErrorTypicalVolts, 5));
            check("referenceEnvelope.highVoltageEstimate > nominalVoltage > lowVoltageEstimate",
                  defRes->referenceEnvelope.highVoltageEstimate > defRes->referenceEnvelope.nominalVoltage &&
                  defRes->referenceEnvelope.nominalVoltage > defRes->referenceEnvelope.lowVoltageEstimate);
            check("referenceEnvelope.dividerAccuracyMaxPercent == 2",
                  approx(defRes->referenceEnvelope.dividerAccuracyMaxPercent, 2.0, 1e-12));
            check("LED1 outputPin == 1 y LED10 outputPin == 10",
                  defRes->ledStates[0].outputPin == 1 && defRes->ledStates[9].outputPin == 10);
            check("warnings TI 5.21 V y 0.5 V/LED presentes",
                  hasWarningContaining(*defRes, "5.21 V") &&
                  hasWarningContaining(*defRes, "cerca de 0.5 V"));
        }

        cfg.inputVoltage = 2.65;
        cfg.displayMode = DisplayMode::Bar;
        auto barRes = computeLm3914(cfg);
        check("TI 5.21 V Vin=2.65 V BAR -> litCount == 5, LEDs 1..5",
              barRes && barRes->litCount == 5 && barRes->activeLed == 5 &&
              litLedIndices(*barRes) == std::vector<int>({1, 2, 3, 4, 5}));
        if (barRes) {
            const double expectedDroop = 5.0 * (12.5 / 1210.0) * 0.8;
            check("steadyStateRailDroopVolts == I_load * R_src",
                  approx(barRes->steadyStateRailDroopVolts, expectedDroop, 1e-9),
                  fmtVal(barRes->steadyStateRailDroopVolts, 6) + " V");
        }

        cfg.displayMode = DisplayMode::Dot;
        auto dotRes = computeLm3914(cfg);
        check("TI 5.21 V Vin=2.65 V DOT -> litCount == 1, activeLed == 5, solo LED 5",
              dotRes && dotRes->litCount == 1 && dotRes->activeLed == 5 &&
              litLedIndices(*dotRes) == std::vector<int>({5}));
    }

    std::printf("== 3. Escala calibrada 5.00 V (0.5 V/LED) ==\n");
    {
        Lm3914Config cfg = kDefaultConfig;
        cfg.scaleMode = ScaleMode::Calibrated5V;
        cfg.inputVoltage = 2.50;
        cfg.displayMode = DisplayMode::Bar;

        auto barRes = solveLm3914DcOperatingPoint(cfg);
        check("calibrated-5v BAR: Vref=5.000 V, effectiveR2=3630 Ohm, 0.5 V/LED",
              barRes && approx(barRes->referenceVoltage, 5.0, 1e-9) &&
              approx(barRes->effectiveR2Ohms, 3630.0, 1e-9) &&
              approx(barRes->voltsPerLed, 0.5, 1e-9));
        check("calibrated-5v Vin=2.50 V BAR -> litCount == 5, activeLed == 5",
              barRes && barRes->litCount == 5 && barRes->activeLed == 5 &&
              litLedIndices(*barRes) == std::vector<int>({1, 2, 3, 4, 5}));
        if (barRes) {
            check("LED 5 exactamente en umbral tiene brightness=0.72, LED 4 saturado brightness=1.0",
                  approx(barRes->ledStates[4].brightness, 0.72, 1e-9) &&
                  approx(barRes->ledStates[3].brightness, 1.0, 1e-9) &&
                  approx(barRes->ledStates[5].brightness, 0.0, 1e-9));
        }

        cfg.displayMode = DisplayMode::Dot;
        auto dotRes = solveLm3914DcOperatingPoint(cfg);
        check("calibrated-5v Vin=2.50 V DOT -> litCount == 1, activeLed == 5, solo LED 5",
              dotRes && dotRes->litCount == 1 && dotRes->activeLed == 5 &&
              litLedIndices(*dotRes) == std::vector<int>({5}));
    }

    std::printf("== 4. Escala Proyecto 10.00 V (1 V/LED) y tabla de verdad ==\n");
    {
        Lm3914Config cfg = kDefaultConfig;
        cfg.scaleMode = ScaleMode::Project10V;
        cfg.supplyVoltage = 12.0;
        cfg.inputVoltage = 5.1;

        auto ok12 = solveLm3914DcOperatingPoint(cfg);
        check("project-10v V+=12 V -> effectiveR2=8470 Ohm, Vref=10.000 V, supplyValid=true (12>=11.5)",
              ok12 && approx(ok12->effectiveR2Ohms, 8470.0, 1e-9) &&
              approx(ok12->referenceVoltage, 10.0, 1e-9) &&
              approx(ok12->voltsPerLed, 1.0, 1e-9) &&
              approx(ok12->minimumSupplyVoltage, 11.5, 1e-9) &&
              ok12->supplyValid && ok12->litCount == 5);

        cfg.supplyVoltage = 9.0;
        cfg.inputVoltage = 9.1;
        auto low9 = solveLm3914DcOperatingPoint(cfg);
        check("project-10v V+=9 V -> supplyValid=false con warning V+ insuficiente",
              low9 && !low9->supplyValid && approx(low9->minimumSupplyVoltage, 11.5, 1e-9) &&
              hasWarningContaining(*low9, "V+ insuficiente"));

        // Tabla de verdad completa 0-10 V (16 casos de lm3914.test.ts)
        struct TruthRow {
            double vin;
            DisplayMode mode;
            std::vector<int> expectedLit;
        };
        const std::vector<TruthRow> table = {
            {0.0,  DisplayMode::Dot, {}},
            {0.99, DisplayMode::Dot, {}},
            {1.0,  DisplayMode::Dot, {1}},
            {2.0,  DisplayMode::Dot, {2}},
            {5.5,  DisplayMode::Dot, {5}},
            {9.99, DisplayMode::Dot, {9}},
            {10.0, DisplayMode::Dot, {10}},
            {11.0, DisplayMode::Dot, {10}},
            {0.0,  DisplayMode::Bar, {}},
            {0.99, DisplayMode::Bar, {}},
            {1.0,  DisplayMode::Bar, {1}},
            {2.0,  DisplayMode::Bar, {1, 2}},
            {5.5,  DisplayMode::Bar, {1, 2, 3, 4, 5}},
            {9.99, DisplayMode::Bar, {1, 2, 3, 4, 5, 6, 7, 8, 9}},
            {10.0, DisplayMode::Bar, {1, 2, 3, 4, 5, 6, 7, 8, 9, 10}},
            {11.0, DisplayMode::Bar, {1, 2, 3, 4, 5, 6, 7, 8, 9, 10}}
        };
        bool truthAllOk = true;
        for (const auto& row : table) {
            Lm3914Config tc = kDefaultConfig;
            tc.scaleMode = ScaleMode::Project10V;
            tc.supplyVoltage = 12.0;
            tc.inputVoltage = row.vin;
            tc.displayMode = row.mode;
            auto tr = solveLm3914DcOperatingPoint(tc);
            if (!tr || litLedIndices(*tr) != row.expectedLit) {
                truthAllOk = false;
                break;
            }
        }
        check("tabla de verdad 0-10 V (16 casos dot y bar)", truthAllOk);

        cfg.supplyVoltage = 12.0;
        cfg.inputVoltage = 11.0;
        auto overRes = solveLm3914DcOperatingPoint(cfg);
        check("overrange a 11 V en escala 10 V activa displayOverrange y warning",
              overRes && overRes->inputProtection.displayOverrange &&
              hasWarningContaining(*overRes, "display se satura"));

        cfg.inputVoltage = -2.0;
        auto negRes = solveLm3914DcOperatingPoint(cfg);
        check("entrada negativa -2 V -> 0 LEDs, activeLed=0, displayOverrange=true",
              negRes && negRes->litCount == 0 && negRes->activeLed == 0 &&
              negRes->inputProtection.displayOverrange);
    }

    std::printf("== 5. Proteccion Pin 5 (+-35 V, +-3 mA, 39 kOhm) ==\n");
    {
        const auto p50_39k = solveInputProtection(50.0, 10.0, 39000.0);
        check("Vin=50 V con 39 kOhm -> I_pin5=(50-35)/39000=0.3846 mA <= 3 mA (safe)",
              approx(p50_39k.inputPinCurrentAmps, 15.0 / 39000.0, 1e-9) &&
              p50_39k.inputOverrangeVolts && p50_39k.pin5CurrentSafe,
              fmtVal(p50_39k.inputPinCurrentAmps * 1000.0, 4) + " mA");

        const auto pNeg50_39k = solveInputProtection(-50.0, 10.0, 39000.0);
        check("Vin=-50 V con 39 kOhm -> I_pin5=0.3846 mA (safe), overrange volts & display",
              approx(pNeg50_39k.inputPinCurrentAmps, 15.0 / 39000.0, 1e-9) &&
              pNeg50_39k.inputOverrangeVolts && pNeg50_39k.displayOverrange &&
              pNeg50_39k.pin5CurrentSafe);

        const auto p100_39k = solveInputProtection(100.0, 10.0, kDatasheetLimits.pin5SeriesProtectionOhms);
        check("Vin=100 V con 39 kOhm -> I_pin5=65/39000=1.6667 mA (safe)",
              approx(p100_39k.inputPinCurrentAmps, 65.0 / 39000.0, 1e-9) &&
              p100_39k.pin5CurrentSafe);

        const auto p50_1k = solveInputProtection(50.0, 10.0, 1000.0);
        check("Vin=50 V con R_in=1 kOhm -> I_pin5=15 mA > 3 mA (pin5CurrentSafe=false)",
              approx(p50_1k.inputPinCurrentAmps, 0.015, 1e-9) && !p50_1k.pin5CurrentSafe,
              fmtVal(p50_1k.inputPinCurrentAmps * 1000.0, 2) + " mA");

        const auto p100_0 = solveInputProtection(100.0, 10.0, 0.0);
        check("Vin=100 V con R_in=0 Ohm -> I_pin5=+inf (pin5CurrentSafe=false)",
              std::isinf(p100_0.inputPinCurrentAmps) && p100_0.inputPinCurrentAmps > 0.0 &&
              !p100_0.pin5CurrentSafe);

        const auto p35_0 = solveInputProtection(35.0, 10.0, 0.0);
        check("Vin=35 V limite exacto -> bias 100 nA, no overrange volts, safe",
              approx(p35_0.inputPinCurrentAmps, 100e-9, 1e-12) &&
              !p35_0.inputOverrangeVolts && p35_0.pin5CurrentSafe);

        Lm3914Config unsafeCfg = kDefaultConfig;
        unsafeCfg.inputVoltage = 50.0;
        unsafeCfg.inputSeriesResistanceOhms = 1000.0;
        auto unsafeRes = solveLm3914DcOperatingPoint(unsafeCfg);
        check("solver completo con Vin=50 V, R_in=1 kOhm emite warnings de +-35 V y +-3 mA",
              unsafeRes && !unsafeRes->inputProtection.pin5CurrentSafe &&
              hasWarningContaining(*unsafeRes, "supera ±35 V") &&
              hasWarningContaining(*unsafeRes, "supera ±3 mA"));
    }

    std::printf("== 6. Modelo termico PDIP (Pmax=1.365 W, RthetaJA=55 C/W, Tjmax=100 C) ==\n");
    {
        Lm3914Config hot20 = kDefaultConfig;
        hot20.scaleMode = ScaleMode::Project10V;
        hot20.displayMode = DisplayMode::Bar;
        hot20.inputVoltage = 10.0;
        hot20.supplyVoltage = 20.0;
        auto res20 = solveLm3914DcOperatingPoint(hot20);
        check("10 LEDs BAR a V+=20 V -> P_chip > 1.365 W, Tj > 100 C, thermalSafe=false",
              res20 && res20->litCount == 10 &&
              res20->power.totalChipPowerWatts > 1.365 &&
              res20->power.estimatedJunctionCelsius > 100.0 &&
              !res20->power.thermalSafe &&
              hasWarningContaining(*res20, "Disipacion estimada peligrosa") &&
              hasWarningContaining(*res20, "Modo barra con muchos LEDs"),
              res20 ? ("P=" + fmtVal(res20->power.totalChipPowerWatts, 3) + " W, Tj=" +
                       fmtVal(res20->power.estimatedJunctionCelsius, 1) + " C") : "");

        Lm3914Config hot18 = hot20;
        hot18.supplyVoltage = 18.0;
        auto res18 = solveLm3914DcOperatingPoint(hot18);
        check("10 LEDs BAR a V+=18 V -> thermalSafe=false",
              res18 && res18->litCount == 10 && !res18->power.thermalSafe);

        // Standby current interpolation checks (0 LEDs lit -> totalChipPower == standbyPower)
        Lm3914Config stbyCfg = kDefaultConfig;
        stbyCfg.inputVoltage = 0.0;
        stbyCfg.supplyVoltage = 5.0;
        auto stby5 = solveLm3914DcOperatingPoint(stbyCfg);
        stbyCfg.supplyVoltage = 12.5;
        auto stby125 = solveLm3914DcOperatingPoint(stbyCfg);
        stbyCfg.supplyVoltage = 20.0;
        auto stby20 = solveLm3914DcOperatingPoint(stbyCfg);
        stbyCfg.supplyVoltage = 24.0;
        auto stby24 = solveLm3914DcOperatingPoint(stbyCfg);
        check("corriente standby interpolada: 4.2mA@5V, 6.7mA@12.5V, 9.2mA@20V, clamp@24V + warning >20V",
              stby5 && approx(stby5->power.standbyPowerWatts, 5.0 * 4.2e-3, 1e-9) &&
              stby125 && approx(stby125->power.standbyPowerWatts, 12.5 * 6.7e-3, 1e-9) &&
              stby20 && approx(stby20->power.standbyPowerWatts, 20.0 * 9.2e-3, 1e-9) &&
              stby24 && approx(stby24->power.standbyPowerWatts, 24.0 * 9.2e-3, 1e-9) &&
              hasWarningContaining(*stby24, "maximo operativo de 20 V"));

        Lm3914Config coolDot = kDefaultConfig;
        coolDot.scaleMode = ScaleMode::Project10V;
        coolDot.displayMode = DisplayMode::Dot;
        coolDot.inputVoltage = 10.0;
        coolDot.supplyVoltage = 12.0;
        auto resCool = solveLm3914DcOperatingPoint(coolDot);
        check("1 LED DOT a V+=12 V -> thermalSafe=true",
              resCool && resCool->litCount == 1 && resCool->power.thermalSafe);
    }

    std::printf("== 7. Verificador de netlist logica (6 checks) ==\n");
    {
        auto barRes = solveLm3914DcOperatingPoint(kDefaultConfig);
        bool allBarOk = barRes && barRes->connectionChecks.size() == 6 &&
            std::all_of(barRes->connectionChecks.begin(), barRes->connectionChecks.end(),
                        [](const ConnectionCheck& c) { return c.ok; });
        check("BAR default pasa 6/6 connectionChecks", allBarOk);

        Lm3914Config dotCfg = kDefaultConfig;
        dotCfg.displayMode = DisplayMode::Dot;
        auto dotRes = solveLm3914DcOperatingPoint(dotCfg);
        bool allDotOk = dotRes && dotRes->connectionChecks.size() == 6 &&
            std::all_of(dotRes->connectionChecks.begin(), dotRes->connectionChecks.end(),
                        [](const ConnectionCheck& c) { return c.ok; });
        check("DOT default pasa 6/6 connectionChecks y MODE es open",
              allDotOk && dotRes->netlistNodes.at("MODE") == std::vector<std::string>({"lm3914.pin9.open"}));

        Lm3914Config wrongCap = kDefaultConfig;
        wrongCap.capacitorMicrofarads = 22.0;
        auto capRes = solveLm3914DcOperatingPoint(wrongCap);
        bool capCheckFailed = false;
        if (capRes) {
            for (const auto& c : capRes->connectionChecks) {
                if (c.id == "capacitor-10uf") capCheckFailed = !c.ok;
            }
        }
        check("capacitor != 10 uF falla check capacitor-10uf y genera warnings",
              capRes && capCheckFailed &&
              hasWarningContaining(*capRes, "exige capacitor de 10 uF") &&
              hasWarningContaining(*capRes, "conexiones criticas incompletas"));

        // Negative netlist mutation test
        auto brokenNodes = buildReferenceNetlist(kDefaultConfig);
        brokenNodes["SIGNAL"] = {"probe.red"};
        brokenNodes["LED1_CATHODE"] = {"led1.cathode"};
        auto brokenChecks = verifyReferenceNetlist(brokenNodes, kDefaultConfig);
        bool sigFailed = false;
        bool ledFailed = false;
        for (const auto& c : brokenChecks) {
            if (c.id == "signal-pin5") sigFailed = !c.ok;
            if (c.id == "led-pinout") ledFailed = !c.ok;
        }
        check("netlist mutada detecta fallos en signal-pin5 y led-pinout", sigFailed && ledFailed);
    }

    std::printf("== 8. Rechazo seguro via std::expected ante entradas invalidas ==\n");
    {
        const double qnan = std::numeric_limits<double>::quiet_NaN();
        const double inf = std::numeric_limits<double>::infinity();

        auto expectReject = [](const char* label, Lm3914Config bad) {
            auto r = solveLm3914DcOperatingPoint(bad);
            check(label, !r.has_value() && !r.error().empty(), r ? "unexpected success" : r.error());
        };

        { auto c = kDefaultConfig; c.r1Ohms = 0.0; expectReject("rechaza R1=0", c); }
        { auto c = kDefaultConfig; c.r1Ohms = qnan; expectReject("rechaza R1=NaN", c); }
        { auto c = kDefaultConfig; c.r2Ohms = -100.0; expectReject("rechaza R2<0", c); }
        { auto c = kDefaultConfig; c.r2Ohms = inf; expectReject("rechaza R2=+inf", c); }
        { auto c = kDefaultConfig; c.inputVoltage = 101.0; expectReject("rechaza Vin>100 V", c); }
        { auto c = kDefaultConfig; c.inputVoltage = -101.0; expectReject("rechaza Vin<-100 V", c); }
        { auto c = kDefaultConfig; c.inputVoltage = qnan; expectReject("rechaza Vin=NaN", c); }
        { auto c = kDefaultConfig; c.supplyVoltage = -0.1; expectReject("rechaza V+<0 V", c); }
        { auto c = kDefaultConfig; c.supplyVoltage = 25.1; expectReject("rechaza V+>25 V", c); }
        { auto c = kDefaultConfig; c.capacitorMicrofarads = 0.0; expectReject("rechaza C=0 uF", c); }
        { auto c = kDefaultConfig; c.sourceResistanceOhms = -0.5; expectReject("rechaza R_src<0", c); }
        { auto c = kDefaultConfig; c.inputSeriesResistanceOhms = -1.0; expectReject("rechaza R_in<0", c); }
        { auto c = kDefaultConfig; c.ledForwardVoltage = 0.0; expectReject("rechaza Vf=0", c); }
        { auto c = kDefaultConfig; c.ambientCelsius = -45.0; expectReject("rechaza Tamb<-40 C", c); }
        { auto c = kDefaultConfig; c.ambientCelsius = 90.0; expectReject("rechaza Tamb>85 C", c); }
        { auto c = kDefaultConfig; c.displayMode = static_cast<DisplayMode>(99); expectReject("rechaza DisplayMode invalido", c); }
        { auto c = kDefaultConfig; c.scaleMode = static_cast<ScaleMode>(99); expectReject("rechaza ScaleMode invalido", c); }

        auto badReqR2 = requiredR2ForReference(1.25, 1210.0);
        auto badThresh = computeThresholds(0.0);
        check("requiredR2ForReference(1.25) y computeThresholds(0) devuelven std::unexpected",
              !badReqR2 && !badThresh);
    }

    std::printf("== 9. Serializacion JSON (lm3914ToJson) ==\n");
    {
        auto defRes = solveLm3914DcOperatingPoint(kDefaultConfig);
        if (defRes) {
            const std::string json = lm3914ToJson(kDefaultConfig, *defRes);
            StrictJsonValidator validator(json);
            const bool valid = validator.validate();
            check("lm3914ToJson produce JSON RFC 8259 valido (default TI 5.21 V)", valid);
            check("JSON contiene secciones clave para MCP/UI",
                  json.find("\"appVersion\"") != std::string::npos &&
                  json.find("\"config\"") != std::string::npos &&
                  json.find("\"result\"") != std::string::npos &&
                  json.find("\"referenceEnvelope\"") != std::string::npos &&
                  json.find("\"thresholds\"") != std::string::npos &&
                  json.find("\"ledStates\"") != std::string::npos &&
                  json.find("\"inputProtection\"") != std::string::npos &&
                  json.find("\"power\"") != std::string::npos &&
                  json.find("\"pinout\"") != std::string::npos &&
                  json.find("\"netlistNodes\"") != std::string::npos &&
                  json.find("\"connectionChecks\"") != std::string::npos &&
                  json.find("\"warnings\"") != std::string::npos);
        }

        // Edge case: non-finite inputPinCurrentAmps (+inf when Vin=50V, R_in=0) must emit null in JSON
        Lm3914Config infCfg = kDefaultConfig;
        infCfg.inputVoltage = 50.0;
        infCfg.inputSeriesResistanceOhms = 0.0;
        auto infRes = solveLm3914DcOperatingPoint(infCfg);
        if (infRes) {
            const std::string jsonInf = lm3914ToJson(infCfg, *infRes);
            StrictJsonValidator validator(jsonInf);
            check("lm3914ToJson serializa +inf como null y mantiene JSON RFC 8259 valido",
                  validator.validate() &&
                  jsonInf.find("\"inputPinCurrentAmps\":null") != std::string::npos);
        }
    }

    std::printf("== 10. Exportacion SPICE ngspice-47 (exportLm3914SpiceSubcircuit) ==\n");
    {
        const std::string spiceBar = exportLm3914SpiceSubcircuit(kDefaultConfig);
        check("SPICE contiene .subckt lm3914_macro, .ends, .op y .end",
              spiceBar.find(".subckt lm3914_macro") != std::string::npos &&
              spiceBar.find(".ends lm3914_macro") != std::string::npos &&
              spiceBar.find("\n.op\n") != std::string::npos &&
              spiceBar.find("\n.end\n") != std::string::npos);
        check("SPICE modela divisor Vref (v_ref_bg, r_1, r_2), escalera 10x1k, 39k, 10uF y 10 sinks",
              spiceBar.find("v_ref_bg") != std::string::npos &&
              spiceBar.find("r_1 ref_out ref_adj 1210") != std::string::npos &&
              spiceBar.find("r_2 ref_adj 0 3830") != std::string::npos &&
              spiceBar.find("r_lad10 p6_rhi tap9") != std::string::npos &&
              spiceBar.find("r_lad1  tap1   p4_rlo") != std::string::npos &&
              spiceBar.find("r_in_prot vin_src sig 39000") != std::string::npos &&
              spiceBar.find("c_dec vled 0 10u") != std::string::npos &&
              spiceBar.find("b_sink1 ") != std::string::npos &&
              spiceBar.find("b_sink10 ") != std::string::npos &&
              spiceBar.find("v_mode_tie vplus mode_pin dc 0") != std::string::npos);

        Lm3914Config dotCfg = kDefaultConfig;
        dotCfg.displayMode = DisplayMode::Dot;
        dotCfg.scaleMode = ScaleMode::Calibrated5V;
        const std::string spiceDot = exportLm3914SpiceSubcircuit(dotCfg);
        check("SPICE en modo DOT deja pin 9 abierto y usa R2_eff=3630",
              spiceDot.find("v_mode_tie") == std::string::npos &&
              spiceDot.find("r_2 ref_adj 0 3630") != std::string::npos);

        Lm3914Config badCfg = kDefaultConfig;
        badCfg.r1Ohms = -5.0;
        const std::string spiceErr = exportLm3914SpiceSubcircuit(badCfg);
        check("exportLm3914SpiceSubcircuit maneja config invalida sin lanzar excepciones",
              spiceErr.rfind("* LM3914 SPICE Export Error:", 0) == 0);
    }

    std::printf("\nResumen lm3914_tests: %d passed, %d failed (total %d)\n",
                gPass, gFail, gPass + gFail);
    return gFail == 0 ? 0 : 1;
}
