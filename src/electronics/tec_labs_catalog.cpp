#include "electronics/tec_labs_catalog.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iomanip>
#include <limits>
#include <locale>
#include <optional>
#include <sstream>
#include <string_view>

namespace lab::electronics {
namespace {

constexpr double kQuietNaN = std::numeric_limits<double>::quiet_NaN();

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

std::string formatJsonNum(double value) {
    if (!std::isfinite(value)) return "null";
    if (std::fabs(value) == 0.0) return "0";
    std::ostringstream os;
    os.imbue(std::locale::classic());
    os << std::setprecision(10) << value;
    return os.str();
}

std::string formatFixed(double value, int decimals) {
    if (!std::isfinite(value)) return "N/A";
    std::ostringstream os;
    os.imbue(std::locale::classic());
    os << std::fixed << std::setprecision(decimals) << value;
    return os.str();
}

lab::LabBenchState makeCleanBaseBench(const std::string& labId, int presetId = -1) {
    lab::LabBenchState st;
    st.presetId = presetId;
    st.opMode = 1; // Aprendizaje
    st.solverBackend = "mna";
    st.tecLabId = labId;
    st.sensorC = 25.0;
    st.lightLux = 500.0;

    st.psu.on = false;
    st.psu.ch1On = false;
    st.psu.ch2On = false;
    st.psu.mode = 0; // Independent
    st.psu.voltage = 0.0;
    st.psu.ilimit = 0.5;
    st.psu.ch2Voltage = 0.0;
    st.psu.ch2Ilimit = 0.5;
    st.psu.rippleVrms = 0.0;

    st.genPower = false;
    st.gen.on = false;
    st.gen.wave = "sine";
    st.gen.freq = 1000.0;
    st.gen.vpp = 5.0;
    st.gen.offset = 0.0;
    st.gen.phaseDeg = 0.0;
    st.gen.duty = 0.5;
    st.gen.load50 = false;

    st.gen2.on = false;
    st.gen2.wave = "sine";
    st.gen2.freq = 1000.0;
    st.gen2.vpp = 5.0;
    st.gen2.offset = 0.0;
    st.gen2.phaseDeg = 0.0;
    st.gen2.duty = 0.5;
    st.gen2.load50 = false;

    st.scope.run = true;
    st.scope.singleArmed = false;
    st.scope.ch1On = false;
    st.scope.ch2On = false;
    st.scope.probe1 = "off";
    st.scope.probe2 = "off";
    st.scope.screenAttn1 = 1;
    st.scope.screenAttn2 = 1;
    st.scope.vdiv1 = 2.0;
    st.scope.vdiv2 = 2.0;
    st.scope.sdiv = 0.001;
    st.scope.trigLevel = 0.0;
    st.scope.trigSlope = 0;
    st.scope.trigMode = 0;
    st.scope.trigSource = 1;
    st.scope.coupling1 = 0;
    st.scope.coupling2 = 0;
    st.scope.bwLimit = false;
    st.scope.invert1 = false;
    st.scope.invert2 = false;
    st.scope.offset1Div = 0.0;
    st.scope.offset2Div = 0.0;
    st.scope.hPosDiv = 0.0;
    st.scope.highResAcq = false;
    st.scope.acqMode = 0;
    st.scope.xyMode = false;
    st.scope.measureMenu = false;
    st.scope.fftOn = false;
    st.scope.mathMode = 0;
    st.scope.mathA = 1;
    st.scope.mathB = 2;
    st.scope.mathVdiv = 1.0;
    st.scope.mathY = 0.0;
    st.scope.earthIsolated = false;
    st.scope.cursorsOn = false;
    st.scope.tip1.clear();
    st.scope.gnd1.clear();
    st.scope.tip2.clear();
    st.scope.gnd2.clear();

    st.dmm.mode = "DCV";
    st.dmm.manualFullScale = 0.0;
    st.dmm.hold = false;
    st.dmm.lowJack = false;
    st.dmm.fuseOpen = false;
    st.dmm.secondary.clear();
    st.dmm.rel = false;
    st.dmm.relRef = 0.0;
    st.dmm.probeR.clear();
    st.dmm.probeB.clear();

    return st;
}

lab::BenchComp makeComp(std::string id,
                        std::string kind,
                        std::string a,
                        std::string b,
                        double nominal,
                        double tolPct = 0.0,
                        std::string tag = "") {
    lab::BenchComp c;
    c.id = std::move(id);
    c.kind = std::move(kind);
    c.a = std::move(a);
    c.b = std::move(b);
    c.nominal = nominal;
    c.tolPct = tolPct;
    c.actual = (c.kind == "D") ? 0.0 : nominal;
    c.tag = tag.empty() ? c.id : std::move(tag);
    return c;
}

lab::BenchWire makeWire(std::string id, std::string a, std::string b, int color) {
    lab::BenchWire w;
    w.id = std::move(id);
    w.a = std::move(a);
    w.b = std::move(b);
    w.color = color;
    return w;
}

const lab::BenchComp* findCompById(const lab::LabBenchState& st, std::string_view id) {
    for (const auto& c : st.comps) {
        if (c.id == id || c.tag == id) return &c;
    }
    return nullptr;
}

const lab::CompDiag* findDiagById(const lab::LabBenchOutput& out, std::string_view id) {
    for (const auto& d : out.compDiags) {
        if (d.id == id) return &d;
    }
    return nullptr;
}

std::expected<Lm3914Result, std::string> solveProyecto1Lm3914(const lab::LabBenchState& st,
                                                              const lab::LabBenchOutput& out) {
    Lm3914Config cfg = kDefaultConfig;
    cfg.scaleMode = ScaleMode::Project10V;
    cfg.displayMode = DisplayMode::Bar;
    cfg.r1Ohms = 1210.0;
    cfg.r2Ohms = 8470.0;
    cfg.capacitorMicrofarads = 10.0;
    cfg.inputSeriesResistanceOhms = 39000.0;
    cfg.ambientCelsius = st.sensorC;

    if (const auto* r1 = findCompById(st, "R1")) {
        const double v = r1->actual > 0.0 ? r1->actual : r1->nominal;
        if (v > 0.0) cfg.r1Ohms = v;
    }
    if (const auto* r2 = findCompById(st, "R2")) {
        const double v = r2->actual > 0.0 ? r2->actual : r2->nominal;
        if (v > 0.0) cfg.r2Ohms = v;
    }
    if (const auto* rProt = findCompById(st, "R_PROT")) {
        const double v = rProt->actual > 0.0 ? rProt->actual : rProt->nominal;
        if (v >= 0.0) cfg.inputSeriesResistanceOhms = v;
    }
    if (const auto* cDec = findCompById(st, "C_DEC")) {
        const double v = cDec->actual > 0.0 ? cDec->actual : cDec->nominal;
        if (v > 0.0) cfg.capacitorMicrofarads = v * 1e6;
    }
    if (const auto* u1 = findCompById(st, "U1")) {
        cfg.displayMode = (u1->param2 >= 0.5) ? DisplayMode::Bar : DisplayMode::Dot;
        if (std::fabs(u1->nominal - 10.0) < 0.5) {
            cfg.scaleMode = ScaleMode::Project10V;
        } else if (std::fabs(u1->nominal - 5.0) < 0.1) {
            cfg.scaleMode = ScaleMode::Calibrated5V;
        } else {
            cfg.scaleMode = ScaleMode::Ti5V21;
        }
    }

    if (out.psuCh1Connected || out.psuVout > 0.0) {
        cfg.supplyVoltage = out.psuVout;
    } else {
        cfg.supplyVoltage = (st.psu.on && st.psu.ch1On) ? st.psu.voltage : 0.0;
    }

    if (out.dmmConnected && !out.dmmMain.overload && st.dmm.mode == "DCV") {
        cfg.inputVoltage = out.dmmMain.value;
    } else if (out.psuCh2Connected || out.psuCh2Vout > 0.0) {
        cfg.inputVoltage = out.psuCh2Vout;
    } else {
        cfg.inputVoltage = (st.psu.on && st.psu.ch2On) ? st.psu.ch2Voltage : 0.0;
    }

    return solveLm3914DcOperatingPoint(cfg);
}

std::optional<double> extractMetric(const std::string& metricId,
                                    const lab::LabBenchState& st,
                                    const lab::LabBenchOutput& out,
                                    const std::optional<std::expected<Lm3914Result, std::string>>& lmRes) {
    // 1. DMM metrics
    if (metricId == "dmm.dcv_v" || metricId == "dmm.acv_v") {
        if (!out.dmmConnected || out.dmmMain.overload) return std::nullopt;
        return out.dmmMain.value;
    }
    if (metricId == "dmm.dci_ma" || metricId == "dmm.aci_ma") {
        if (!out.dmmConnected || out.dmmMain.overload) return std::nullopt;
        return out.dmmMain.value * 1000.0;
    }

    // 2. PSU metrics
    if (metricId == "psu.ch1_v") {
        if (!out.psuConnected && !out.psuCh1Connected && out.psuVout == 0.0) return std::nullopt;
        return out.psuVout;
    }
    if (metricId == "psu.ch2_v") {
        if (!out.psuCh2Connected && out.psuCh2Vout == 0.0) return std::nullopt;
        return out.psuCh2Vout;
    }
    if (metricId == "psu.ch1_i_ma") {
        return out.psuIout * 1000.0;
    }

    // 3. Divider loading error (Lab 2)
    if (metricId == "div.load_err_pct") {
        if (out.hasDivisor && std::isfinite(out.divLoadErrPct)) {
            return out.divLoadErrPct;
        }
        const auto* r1c = findCompById(st, "R1");
        const auto* r2c = findCompById(st, "R2");
        if (!r1c || !r2c) return std::nullopt;
        const double r1 = r1c->actual > 0.0 ? r1c->actual : r1c->nominal;
        const double r2 = r2c->actual > 0.0 ? r2c->actual : r2c->nominal;
        const double vin = (out.psuVout > 0.0) ? out.psuVout : st.psu.voltage;
        if (r1 + r2 <= 0.0 || vin <= 0.0) return std::nullopt;
        const double vNoLoad = vin * r2 / (r1 + r2);
        double vMeas = kQuietNaN;
        if (const auto* d2 = findDiagById(out, "R2")) {
            vMeas = std::fabs(d2->voltageV);
        } else if (out.dmmConnected && !out.dmmMain.overload) {
            vMeas = std::fabs(out.dmmMain.value);
        }
        if (!std::isfinite(vMeas)) return std::nullopt;
        return (vNoLoad - vMeas) / vNoLoad * 100.0;
    }

    // 4. Kirchhoff sums (Lab 3)
    if (metricId == "kvl.R1_R2_R3_sum_v") {
        const auto* d1 = findDiagById(out, "R1");
        const auto* d2 = findDiagById(out, "R2");
        const auto* d3 = findDiagById(out, "R3");
        if (!d1 || !d2 || !d3) return std::nullopt;
        return d1->voltageV + d2->voltageV + d3->voltageV;
    }
    if (metricId == "kcl.R1_R2_R3_sum_ma") {
        const auto* d1 = findDiagById(out, "R1");
        const auto* d2 = findDiagById(out, "R2");
        const auto* d3 = findDiagById(out, "R3");
        if (!d1 || !d2 || !d3) return std::nullopt;
        return (d1->currentA + d2->currentA + d3->currentA) * 1000.0;
    }

    // 5. Component diagnostics: comp.<ID>.<field>
    if (metricId.rfind("comp.", 0) == 0) {
        const std::size_t dot2 = metricId.find('.', 5);
        if (dot2 == std::string::npos || dot2 <= 5 || dot2 + 1 >= metricId.size()) {
            return std::nullopt;
        }
        const std::string compId = metricId.substr(5, dot2 - 5);
        const std::string field = metricId.substr(dot2 + 1);
        const auto* diag = findDiagById(out, compId);
        const auto* comp = findCompById(st, compId);

        if (field == "v") {
            if (!diag || diag->openBranch) return std::nullopt;
            return diag->voltageV;
        }
        if (field == "i_ma") {
            if (!diag || diag->openBranch) return std::nullopt;
            return diag->currentA * 1000.0;
        }
        if (field == "power_mw") {
            if (!diag || diag->openBranch) return std::nullopt;
            const double pw = diag->thermal.powerW > 0.0
                                  ? diag->thermal.powerW
                                  : std::fabs(diag->voltageV * diag->currentA);
            return pw * 1000.0;
        }
        if (field == "power_safe") {
            if (!diag || !comp) return std::nullopt;
            const double pw = diag->thermal.powerW > 0.0
                                  ? diag->thermal.powerW
                                  : std::fabs(diag->voltageV * diag->currentA);
            const bool safe = comp->failure.empty() && !diag->openBranch &&
                              !diag->thermal.damaged && pw > 1e-5 && pw < comp->ratedPowerW;
            return safe ? 1.0 : 0.0;
        }
        if (field == "intact") {
            if (!comp) return std::nullopt;
            const bool openBranch = diag ? diag->openBranch : false;
            return (comp->failure.empty() && !openBranch) ? 1.0 : 0.0;
        }
        return std::nullopt;
    }

    // 6. Oscilloscope metrics
    if (metricId == "scope.ch1_vpp") {
        return out.ch1Connected ? std::optional<double>(out.ch1Acq.stats.vpp) : std::nullopt;
    }
    if (metricId == "scope.ch1_mean") {
        return out.ch1Connected ? std::optional<double>(out.ch1Acq.stats.mean) : std::nullopt;
    }
    if (metricId == "scope.ch1_rms") {
        return out.ch1Connected ? std::optional<double>(out.ch1Acq.stats.rms) : std::nullopt;
    }
    if (metricId == "scope.ch1_vmax") {
        return out.ch1Connected ? std::optional<double>(out.ch1Acq.stats.vmax) : std::nullopt;
    }
    if (metricId == "scope.ch1_vmin") {
        return out.ch1Connected ? std::optional<double>(out.ch1Acq.stats.vmin) : std::nullopt;
    }
    if (metricId == "scope.ch1_freq_hz") {
        return (out.ch1Connected && out.ch1Acq.stats.freq > 0.0)
                   ? std::optional<double>(out.ch1Acq.stats.freq)
                   : std::nullopt;
    }
    if (metricId == "scope.ch1_rise_time_us") {
        return (out.ch1Connected && out.ch1Acq.stats.riseTime > 0.0)
                   ? std::optional<double>(out.ch1Acq.stats.riseTime * 1e6)
                   : std::nullopt;
    }
    if (metricId == "scope.ch2_vpp") {
        return out.ch2Connected ? std::optional<double>(out.ch2Acq.stats.vpp) : std::nullopt;
    }
    if (metricId == "scope.ch2_mean") {
        return out.ch2Connected ? std::optional<double>(out.ch2Acq.stats.mean) : std::nullopt;
    }
    if (metricId == "scope.ch2_rms") {
        return out.ch2Connected ? std::optional<double>(out.ch2Acq.stats.rms) : std::nullopt;
    }
    if (metricId == "scope.ch2_vmax_ma_1k" || metricId == "scope.ch2_vmin_ma_1k") {
        if (!out.ch2Connected) return std::nullopt;
        double rKOhm = 1.0;
        if (const auto* r1 = findCompById(st, "R1")) {
            const double val = r1->actual > 0.0 ? r1->actual : r1->nominal;
            if (val > 0.0) rKOhm = val / 1000.0;
        }
        const double v = (metricId == "scope.ch2_vmax_ma_1k") ? out.ch2Acq.stats.vmax
                                                              : out.ch2Acq.stats.vmin;
        return v / rKOhm;
    }
    if (metricId == "scope.ratio_ch2_ch1") {
        if (!out.ch1Connected || !out.ch2Connected || out.ch1Acq.stats.vpp <= 1e-6) {
            return std::nullopt;
        }
        return out.ch2Acq.stats.vpp / out.ch1Acq.stats.vpp;
    }
    if (metricId == "scope.phase21_deg") {
        if (!out.phaseValid) return std::nullopt;
        return out.phase21Deg;
    }
    if (metricId == "scope.math_vpp") {
        if (out.mathStats.vpp > 0.0) return out.mathStats.vpp;
        if (out.mathAcq.stats.vpp > 0.0) return out.mathAcq.stats.vpp;
        if (!out.mathSamples.empty()) return out.mathStats.vpp;
        return std::nullopt;
    }
    if (metricId == "scope.xy_active") {
        const bool active = st.scope.xyMode && st.scope.earthIsolated &&
                            out.ch1Connected && out.ch2Connected;
        return active ? 1.0 : 0.0;
    }

    // 7. LM3914 Proyecto 1 metrics
    if (metricId.rfind("lm3914.", 0) == 0) {
        if (!lmRes || !lmRes->has_value()) return std::nullopt;
        const Lm3914Result& r = lmRes->value();
        if (metricId == "lm3914.vref_v") return r.referenceVoltage;
        if (metricId == "lm3914.led_current_ma") return r.ledCurrentAmps * 1000.0;
        if (metricId == "lm3914.lit_count") return static_cast<double>(r.litCount);
        if (metricId == "lm3914.supply_valid") return r.supplyValid ? 1.0 : 0.0;
        if (metricId == "lm3914.thermal_safe") return r.power.thermalSafe ? 1.0 : 0.0;
        return std::nullopt;
    }

    return std::nullopt;
}

std::vector<TecLabInfo> buildCatalog() {
    return {
        // 1. Lab 1
        TecLabInfo{
            .id = "lab1_ohm_dci",
            .labNumber = 1,
            .title = "Lab 1: Medición DCV, Resistencia y DCI (Ley de Ohm)",
            .pdfSource = "Instructivos/Laboratorio_1.pdf",
            .objectives = "Familiarizarse con el protoboard, la fuente GW Instek GPE-2323 y el "
                          "multímetro GDM-8341 para medir tensión DC, resistencia y corriente DCI "
                          "en serie verificando la Ley de Ohm y el efecto de la resistencia shunt.",
            .procedureSteps = {
                "Configurar la fuente GPE-2323 CH1 en 6.0 V con límite de corriente de 0.5 A.",
                "Montar R1 = 220 Ω en tiras eléctricas distintas del protoboard (H:4:6 a H:4:11).",
                "Abrir la rama positiva e insertar el multímetro GDM-8341 en modo DCI (borne mA, "
                "shunt 1 Ω) en serie entre H:1:1 y H:1:6.",
                "Registrar I = 6 V / (220 Ω + 1 Ω) ≈ 27.15 mA y V_R1 ≈ 5.973 V; repetir barrido "
                "de 2 V a 12 V para comprobar linealidad."
            },
            .targets = {
                {"dmm.dci_ma", "Corriente DCI en serie (con shunt 1 Ω)", 27.1493, 2.0, 0.2, "mA"},
                {"comp.R1.v", "Tensión en R1 (220 Ω)", 5.9729, 2.0, 0.05, "V"},
                {"psu.ch1_v", "Tensión de salida PSU CH1", 6.0, 1.0, 0.05, "V"}
            }
        },

        // 2. Lab 2
        TecLabInfo{
            .id = "lab2_resistors_loading",
            .labNumber = 2,
            .title = "Lab 2: Código de colores, tolerancias y carga del DMM",
            .pdfSource = "Instructivos/Laboratorio_2.pdf",
            .objectives = "Identificar resistencias por código de colores, evaluar tolerancias y "
                          "cuantificar el efecto de carga de la impedancia de entrada de 10 MΩ "
                          "del multímetro GDM-8341 sobre un divisor resistivo de alta impedancia.",
            .procedureSteps = {
                "Configurar PSU CH1 en 10.0 V y armar un divisor de tensión con R1 = 1 MΩ y R2 = 1 MΩ.",
                "Calcular la tensión ideal sin carga en R2: V_ideal = 5.000 V.",
                "Conectar el multímetro GDM-8341 en modo DCV (Rin = 10 MΩ) en paralelo a R2.",
                "Confirmar V_R2 = 10 × (1 MΩ || 10 MΩ) / (1 MΩ + 1 MΩ || 10 MΩ) = 4.7619 V y "
                "verificar el error por carga del 4.76%."
            },
            .targets = {
                {"dmm.dcv_v", "Tensión medida por DMM en R2 (Rin = 10 MΩ)", 4.7619, 1.5, 0.03, "V"},
                {"comp.R2.v", "Tensión nodal V_R2 bajo carga del DMM", 4.7619, 1.5, 0.03, "V"},
                {"div.load_err_pct", "Error por efecto de carga del DMM", 4.7619, 5.0, 0.25, "%"}
            }
        },

        // 3. Lab 3 Parte A
        TecLabInfo{
            .id = "lab3_kvl_kcl_series",
            .labNumber = 3,
            .title = "Lab 3 (Parte A): LKV en circuito serie",
            .pdfSource = "Instructivos/Laboratorio_3.pdf",
            .objectives = "Armar un circuito serie de tres resistores en protoboard y comprobar "
                          "experimentalmente la Ley de Tensiones de Kirchhoff (LKV) y la unicidad "
                          "de la corriente de malla.",
            .procedureSteps = {
                "Configurar PSU CH1 en 10.0 V y conectar R1 = 1 kΩ, R2 = 2.2 kΩ y R3 = 5 kΩ en serie.",
                "Verificar resistencia equivalente R_tot = 8.2 kΩ y corriente I = 1.2195 mA.",
                "Medir VR1 = 1.2195 V, VR2 = 2.6829 V y VR3 = 6.0976 V con el GDM-8341 en DCV.",
                "Comprobar que VR1 + VR2 + VR3 = 10.000 V (LKV)."
            },
            .targets = {
                {"comp.R1.i_ma", "Corriente de malla serie I", 1.2195, 2.0, 0.03, "mA"},
                {"comp.R1.v", "Tensión VR1 (1 kΩ)", 1.2195, 2.0, 0.03, "V"},
                {"comp.R2.v", "Tensión VR2 (2.2 kΩ)", 2.6829, 2.0, 0.05, "V"},
                {"comp.R3.v", "Tensión VR3 (5 kΩ)", 6.0976, 2.0, 0.08, "V"},
                {"kvl.R1_R2_R3_sum_v", "Suma LKV (VR1 + VR2 + VR3)", 10.0, 1.0, 0.05, "V"}
            }
        },

        // 4. Lab 3 Parte B
        TecLabInfo{
            .id = "lab3_kcl_parallel",
            .labNumber = 3,
            .title = "Lab 3 (Parte B): LKC en circuito paralelo",
            .pdfSource = "Instructivos/Laboratorio_3.pdf",
            .objectives = "Montar un circuito paralelo de tres ramas resistivas y comprobar "
                          "la Ley de Corrientes de Kirchhoff (LKC) y la igualdad de tensión nodal.",
            .procedureSteps = {
                "Configurar PSU CH1 en 10.0 V entre el bus superior y el bus de retorno.",
                "Conectar R1 = 1 kΩ, R2 = 2.2 kΩ y R3 = 5 kΩ en paralelo entre los mismos nodos.",
                "Medir las corrientes de rama: I1 = 10.000 mA, I2 = 4.545 mA e I3 = 2.000 mA.",
                "Verificar que la corriente total cumple LKC: I_tot = I1 + I2 + I3 = 16.545 mA."
            },
            .targets = {
                {"comp.R1.i_ma", "Corriente rama I1 (1 kΩ)", 10.0, 2.0, 0.1, "mA"},
                {"comp.R2.i_ma", "Corriente rama I2 (2.2 kΩ)", 4.5455, 2.0, 0.08, "mA"},
                {"comp.R3.i_ma", "Corriente rama I3 (5 kΩ)", 2.0, 2.0, 0.05, "mA"},
                {"kcl.R1_R2_R3_sum_ma", "Corriente total LKC (I1 + I2 + I3)", 16.5455, 2.0, 0.15, "mA"}
            }
        },

        // 5. Lab 3 Fig. 7
        TecLabInfo{
            .id = "lab3_fault_ammeter",
            .labNumber = 3,
            .title = "Lab 3 (Fig. 7): Falla por amperímetro en paralelo",
            .pdfSource = "Instructivos/Laboratorio_3.pdf",
            .objectives = "Analizar la perturbación eléctrica al conectar erróneamente un amperímetro "
                          "(shunt de 1 Ω) en paralelo con un resistor de un circuito serie, "
                          "diagnosticando el cortocircuito parcial y el aumento de corriente.",
            .procedureSteps = {
                "Partir del circuito serie de Lab 3 Parte A (10 V, R1 = 1 kΩ, R2 = 2.2 kΩ, R3 = 5 kΩ).",
                "Conectar el GDM-8341 en modo DCI (borne mA, shunt 1 Ω) en paralelo sobre R1.",
                "Observar que el shunt cortocircuita R1 (VR1 ≈ 1.4 mV) y la corriente aumenta de "
                "1.2195 mA a ≈ 1.389 mA.",
                "Comparar con la conexión correcta en serie y evaluar el riesgo para el fusible mA."
            },
            .targets = {
                {"dmm.dci_ma", "Corriente medida por amperímetro en paralelo a R1", 1.3873, 2.5, 0.05, "mA"},
                {"comp.R1.v", "Tensión colapsada en R1 cortocircuitado por shunt", 0.0014, 25.0, 0.02, "V"},
                {"comp.R3.v", "Tensión elevada en R3 por cortocircuito de R1", 6.9435, 2.0, 0.1, "V"}
            }
        },

        // 6. Lab 4 Fig. 1
        TecLabInfo{
            .id = "lab4_wheatstone",
            .labNumber = 4,
            .title = "Lab 4 (Fig. 1): Puente de Wheatstone",
            .pdfSource = "Instructivos/Laboratorio_4.pdf",
            .objectives = "Armar y balancear un puente de Wheatstone ajustando un potenciómetro R4 "
                          "en configuración de reóstato hasta anular la diferencia de potencial V_AB.",
            .procedureSteps = {
                "Alimentar el puente con PSU CH1 = 10.0 V entre nodos superior e inferior.",
                "Montar R1 = 1 kΩ, R2 = 510 Ω (rama izquierda) y R3 = 1 kΩ, R4 = potenciómetro 1 kΩ "
                "(reóstato en 510 Ω, potPos = 0.51) en la rama derecha, con RL = 1 kΩ entre A y B.",
                "Conectar el GDM-8341 en modo DCV entre los nodos A y B para comprobar equilibrio V_AB ≈ 0 V.",
                "Verificar VR1 = VR3 = 6.6225 V y VR2 = VR4 = 3.3775 V."
            },
            .targets = {
                {"dmm.dcv_v", "Tensión de desbalance del puente V_AB", 0.0, 0.0, 0.05, "V"},
                {"comp.R1.v", "Tensión en R1 (1 kΩ)", 6.6225, 2.0, 0.05, "V"},
                {"comp.R2.v", "Tensión en R2 (510 Ω)", 3.3775, 2.0, 0.05, "V"},
                {"comp.RL.v", "Tensión en carga puente RL", 0.0, 0.0, 0.05, "V"}
            }
        },

        // 7. Lab 4 Fig. 2
        TecLabInfo{
            .id = "lab4_superposition",
            .labNumber = 4,
            .title = "Lab 4 (Fig. 2): Teorema de Superposición (2 Fuentes)",
            .pdfSource = "Instructivos/Laboratorio_4.pdf",
            .objectives = "Comprobar el teorema de superposición y el análisis nodal en un circuito "
                          "lineal excitado por dos fuentes DC independientes (GPE-2323 CH1 y CH2).",
            .procedureSteps = {
                "Configurar GPE-2323 en modo Independiente: CH1 = 5.0 V (Vin1) y CH2 = 10.0 V (Vin2), "
                "uniendo PSU_CH1_NEG y PSU_CH2_NEG en el nodo de referencia común.",
                "Montar R1 = 1 kΩ (CH1+ a Nodo A), R2 = 2.2 kΩ (Nodo A a GND), R3 = 5 kΩ (Nodo A a "
                "Nodo B) y R4 = 1 kΩ (Nodo B a CH2+).",
                "Medir las tensiones nodales V_A = 4.1121 V y V_B = 9.0187 V y los voltajes VR1..VR4.",
                "Verificar corrientes de rama Ia = 0.8879 mA, Ib = 1.8692 mA e Ic = -0.9813 mA "
                "cumpliendo Ia = Ib + Ic."
            },
            .targets = {
                {"comp.R1.v", "Tensión VR1 (superposición)", 0.8879, 2.0, 0.03, "V"},
                {"comp.R2.v", "Tensión VR2 = V_A (superposición)", 4.1121, 2.0, 0.05, "V"},
                {"comp.R3.v", "Tensión VR3 = V_A - V_B", -4.9065, 2.0, 0.06, "V"},
                {"comp.R4.v", "Tensión VR4 = V_B - Vin2", -0.9813, 2.0, 0.03, "V"},
                {"comp.R1.i_ma", "Corriente Ia (rama R1)", 0.8879, 2.0, 0.03, "mA"},
                {"comp.R2.i_ma", "Corriente Ib (rama R2)", 1.8692, 2.0, 0.04, "mA"},
                {"comp.R4.i_ma", "Corriente Ic (rama R3/R4)", -0.9813, 2.0, 0.03, "mA"}
            }
        },

        // 8. Lab 5
        TecLabInfo{
            .id = "lab5_ac_kvl_kcl",
            .labNumber = 5,
            .title = "Lab 5: Circuitos AC Senoidales (LKV/LKC y RMS)",
            .pdfSource = "Instructivos/Laboratorio_5.pdf",
            .objectives = "Utilizar el generador de señales Hantek HDG3000B para excitar una red "
                          "resistiva serie-paralelo con señal senoidal de 1 kHz, midiendo valores "
                          "RMS verdaderos y considerando la impedancia de salida de 50 Ω.",
            .procedureSteps = {
                "Configurar Hantek CH1 en onda senoidal de 1 kHz, 11.3137 Vpp (4.000 Vrms Hi-Z).",
                "Montar R1 = 1 kΩ en serie con el paralelo R2 = 1 kΩ || R3 = 2.2 kΩ (R_par = 687.5 Ω).",
                "Medir con GDM-8341 en modo ACV y osciloscopio GDS-1202B (sondas 10x) la tensión de "
                "entrada (3.885 Vrms debido a Rs = 50 Ω) y la tensión en R2||R3 (1.583 Vrms).",
                "Comprobar relación de divisor AC y conservación de LKV/LKC en régimen senoidal."
            },
            .targets = {
                {"scope.ch1_rms", "Tensión RMS de entrada (con Rs = 50 Ω del generador)", 3.8849, 3.5, 0.12, "Vrms"},
                {"dmm.acv_v", "Tensión RMS en nodo paralelo R2||R3 (DMM ACV)", 1.5827, 3.0, 0.06, "Vrms"},
                {"scope.ch2_rms", "Tensión RMS en R2||R3 (Osciloscopio CH2)", 1.5827, 4.0, 0.08, "Vrms"},
                {"scope.ch1_freq_hz", "Frecuencia de excitación senoidal", 1000.0, 2.0, 20.0, "Hz"}
            }
        },

        // 9. Lab 6
        TecLabInfo{
            .id = "lab6_scope_dc_ac_tr",
            .labNumber = 6,
            .title = "Lab 6: Osciloscopio GDS-1202B (Acoplamiento DC/AC y Tiempo de Subida)",
            .pdfSource = "Instructivos/Laboratorio_6.pdf",
            .objectives = "Dominar controles de acoplamiento DC/AC, base de tiempo, disparo y "
                          "cursores del osciloscopio digital GDS-1202B para caracterizar amplitud, "
                          "offset DC, frecuencia y tiempo de subida 10%–90%.",
            .procedureSteps = {
                "Configurar Hantek CH1 con onda triangular de 1 kHz, 4.0 Vpp y offset DC de +2.0 V.",
                "Conectar mediante BNC directo (1x, 14 pF) al canal CH1 del GDS-1202B en acoplamiento DC.",
                "Ajustar base de tiempo en 200 µs/div, escala vertical 1.0 V/div (offset -2 div) y "
                "activar cursores para medir Vpp = 4.0 V, media = +2.0 V y tr(10%–90%) = 400 µs.",
                "Alternar a acoplamiento AC para verificar la remoción del componente DC de +2.0 V."
            },
            .targets = {
                {"scope.ch1_vpp", "Amplitud pico-pico CH1 (onda triangular)", 4.0, 4.0, 0.15, "Vpp"},
                {"scope.ch1_mean", "Valor medio / offset DC CH1 (acoplamiento DC)", 2.0, 4.0, 0.1, "V"},
                {"scope.ch1_rise_time_us", "Tiempo de subida 10%-90% tr (0.8 * T/2)", 400.0, 5.0, 20.0, "us"},
                {"scope.ch1_freq_hz", "Frecuencia medida en CH1", 1000.0, 2.0, 20.0, "Hz"}
            }
        },

        // 10. Lab 7 Parte B
        TecLabInfo{
            .id = "lab7_xy_diode",
            .labNumber = 7,
            .title = "Lab 7 (Parte B): Trazador de Curva I–V de Diodo en Modo XY",
            .pdfSource = "Instructivos/Laboratorio_7.pdf",
            .objectives = "Utilizar el modo XY, inversión de canal y aislamiento de referencia del "
                          "osciloscopio GDS-1202B para trazar la curva característica corriente-tensión "
                          "(I–V) de un diodo 1N4148 en polarización directa e inversa.",
            .procedureSteps = {
                "Configurar Hantek CH1 en onda senoidal de 100 Hz, 20 Vpp (0 V offset).",
                "Montar D1 (1N4148) en serie con R1 = 1 kΩ y activar aislamiento de tierra "
                "(transformador de aislamiento / sonda diferencial) para referenciar el osciloscopio "
                "en el punto medio D1–R1.",
                "Conectar CH1 sobre D1 (eje X = V_D) y CH2 sobre R1 con inversión activa "
                "(eje Y = V_R1 = I_D × 1 kΩ), habilitando el modo XY.",
                "Observar la rodilla directa V_D ≈ 0.65–0.75 V, corriente pico I_D ≈ 8.85 mA y "
                "bloqueo en polarización inversa (I_D ≈ 0 mA)."
            },
            .targets = {
                {"scope.ch1_vmax", "Tensión directa de rodilla del diodo V_D(max)", 0.70, 20.0, 0.15, "V"},
                {"scope.ch2_vmax_ma_1k", "Corriente directa pico I_D(max) = V_R1(max)/1k", 8.857, 8.0, 0.6, "mA"},
                {"scope.ch2_vmin_ma_1k", "Corriente inversa de bloqueo I_D(min)", 0.0, 0.0, 0.25, "mA"},
                {"scope.xy_active", "Modo XY y aislamiento de tierra activos", 1.0, 0.0, 0.01, "bool"}
            }
        },

        // 11. Lab 8
        TecLabInfo{
            .id = "lab8_rc_math",
            .labNumber = 8,
            .title = "Lab 8: Circuito RC 10 kHz, Math CH1-CH2 y Fase",
            .pdfSource = "Instructivos/Laboratorio_8.pdf",
            .objectives = "Medir la respuesta en amplitud y desfase de un circuito RC serie a 10 kHz "
                          "y emplear la función matemática CH1 − CH2 del GDS-1202B para determinar "
                          "la tensión en el resistor sin generar lazos de tierra.",
            .procedureSteps = {
                "Configurar Hantek CH1 en seno de 10 kHz, 10 Vpp y montar Rm = 1 kΩ en serie con "
                "C1 = 10 nF (esr = 0.05 Ω).",
                "Conectar sondas 10x del GDS-1202B con ambas pinzas de tierra en GEN_GND: CH1 en "
                "la entrada del circuito y CH2 en el nodo del capacitor (V_C).",
                "Ajustar base de tiempo a 20 µs/div y activar Math = CH1 − CH2 para obtener V_Rm.",
                "Verificar |Xc| = 1591.55 Ω, razón |Vc/Vin| = 0.8467, desfase φ(Vc − Vin) ≈ −32.14° "
                "y Math Vpp ≈ 5.25–5.32 V."
            },
            .targets = {
                {"scope.ratio_ch2_ch1", "Razón de amplitud |Vc / Vin| a 10 kHz", 0.8467, 3.5, 0.03, "V/V"},
                {"scope.phase21_deg", "Desfase φ(Vc − Vin)", -32.14, 8.0, 3.0, "deg"},
                {"scope.math_vpp", "Amplitud Math CH1−CH2 = V_Rm", 5.245, 5.0, 0.25, "Vpp"},
                {"scope.ch1_freq_hz", "Frecuencia de excitación RC", 10000.0, 2.0, 200.0, "Hz"}
            }
        },

        // 12. Lab 9
        TecLabInfo{
            .id = "lab9_led_fuse_protection",
            .labNumber = 9,
            .title = "Lab 9 (Fig. 1): Fusible 1A, Interruptor, Potenciómetro 3-Terminales y LED Azul (10 mW)",
            .pdfSource = "Instructivos/Laboratorio_9.pdf",
            .objectives = "Interpretar y simular un circuito con protección por fusible de 1 A, "
                          "interruptor S1, filtro capacitivo y divisor con potenciómetro de "
                          "3 terminales para polarizar un LED azul respetando su límite térmico de 10 mW.",
            .procedureSteps = {
                "Alimentar con PSU CH1 = 12.0 V a través del fusible F1 (1 A) y el interruptor S1 cerrado.",
                "Conectar C1 = 10 µF en el bus regulado, R1 = 1 kΩ hacia el potenciómetro P1 = 1 kΩ "
                "(3 terminales, cursor en potPos = 0.5), C2 = 1 µF electrolítico (25 V), R3 = 100 Ω "
                "y LED azul (Vf = 3.0 V, límite 10 mW / 20 mA).",
                "Verificar que en posición segura (potPos = 0.5) el LED enciende con P < 10 mW y "
                "F1 permanece intacto.",
                "Como prueba diagnóstica opcional, subir potPos a 0.99 o puentear R1 para observar "
                "la superación del límite de 10 mW."
            },
            .targets = {
                {"comp.LED_BLUE.v", "Tensión directa en LED azul (operación segura)", 2.77, 15.0, 0.45, "V"},
                {"comp.LED_BLUE.power_safe", "Potencia del LED azul segura (0 < P < 10 mW)", 1.0, 0.0, 0.01, "bool"},
                {"comp.F1.intact", "Fusible F1 (1 A) intacto", 1.0, 0.0, 0.01, "bool"},
                {"psu.ch1_v", "Tensión de bus PSU CH1", 12.0, 2.0, 0.1, "V"}
            }
        },

        // 13. Lab 10
        TecLabInfo{
            .id = "lab10_bridge_rectifier",
            .labNumber = 10,
            .title = "Lab 10: Rectificador Puente Onda Completa (4× 1N4004 + 1500 µF)",
            .pdfSource = "Instructivos/Laboratorio_10.pdf",
            .objectives = "Montar y analizar un rectificador puente de onda completa tipo Graetz con "
                          "cuatro diodos 1N4004 y filtro capacitivo electrolítico de 1500 µF/25 V, "
                          "evaluando la tensión DC rectificada y el rizado en la carga RL.",
            .procedureSteps = {
                "Configurar Hantek CH1 en onda senoidal de 60 Hz y 20 Vpp (10 Vp).",
                "Armar el puente de Graetz con 4 diodos 1N4004 (D1: AC+→DC+, D2: AC−→DC+, "
                "D3: DC−→AC+, D4: DC−→AC−) y conectar C_FLT = 1500 µF / 25 V en paralelo con RL = 1 kΩ.",
                "Conectar osciloscopio aislado (earthIsolated = true): CH1 en AC+/AC−, CH2 en DC+/DC− "
                "(5 ms/div) y GDM-8341 en DCV sobre RL.",
                "Verificar tensión DC en RL ~7.05 V (verificado en ngspice-47 = 7.050 V descontando 2·Vf y pulsos de recarga en Rs = 50 Ω del Hantek) "
                "y rizado pico-pico inferior a 0.30 Vpp."
            },
            .targets = {
                {"scope.ch2_mean", "Tensión DC rectificada y filtrada en RL (CH2 mean)", 7.05, 6.0, 0.40, "V"},
                {"scope.ch2_vpp", "Rizado pico-pico en carga (1500 µF, < 0.30 Vpp)", 0.05, 0.0, 0.25, "Vpp"},
                {"dmm.dcv_v", "Lectura DMM DCV en RL", 7.05, 6.0, 0.40, "V"},
                {"scope.ch1_freq_hz", "Frecuencia de línea AC", 60.0, 3.0, 2.0, "Hz"}
            }
        },

        // 14. Proyecto 1: LM3914
        TecLabInfo{
            .id = "proyecto1_lm3914",
            .labNumber = 11,
            .title = "Proyecto 1: Voltímetro Óptico 0–10 V con LM3914",
            .pdfSource = "Proyectos_Proyecto_1    I PRIMER SEMESTRE 2026.pdf",
            .objectives = "Diseñar, dimensionar y verificar el voltímetro lumínico de 10 LEDs "
                          "(1 V/LED, escala 0–10 V) basado en el CI TI LM3914 PDIP-18 con protección "
                          "de entrada de 39 kΩ, capacitor de desacoplo de 10 µF y verificación térmica.",
            .procedureSteps = {
                "Configurar GPE-2323 en modo Independiente: CH1 = 12.0 V (V+ ≥ Vref + 1.5 V) y "
                "CH2 = 5.5 V (señal de prueba Vin) con tierra común.",
                "Montar C_DEC = 10 µF/25 V en V+, R_PROT = 39 kΩ en serie hacia pin 5 (SIG), "
                "divisor de referencia R1 = 1.21 kΩ y R2 = 8.47 kΩ (Vref = 10.00 V, I_LED ≈ 10.33 mA) "
                "y CI U1 LM3914 en modo Barra (pin 9 a V+).",
                "Evaluar el punto de operación DC del LM3914 con solveLm3914DcOperatingPoint.",
                "Comprobar 5 LEDs encendidos para Vin = 5.5 V, alimentación válida y disipación "
                "térmica PDIP-18 dentro del rango seguro (Tj < 100 °C)."
            },
            .targets = {
                {"lm3914.vref_v", "Tensión de referencia Vref (RHI)", 10.0, 2.0, 0.1, "V"},
                {"lm3914.led_current_ma", "Corriente regulada por LED (12.5 / R1)", 10.3306, 3.0, 0.3, "mA"},
                {"lm3914.lit_count", "Cantidad de LEDs encendidos (Vin = 5.5 V, Barra)", 5.0, 0.0, 0.01, "LEDs"},
                {"lm3914.supply_valid", "Alimentación V+ suficiente (V+ >= Vref + 1.5 V)", 1.0, 0.0, 0.01, "bool"},
                {"lm3914.thermal_safe", "Disipación térmica PDIP-18 segura (Tj < 100 °C)", 1.0, 0.0, 0.01, "bool"}
            }
        }
    };
}

} // namespace

const std::vector<TecLabInfo>& tecLabsCatalog() {
    static const std::vector<TecLabInfo> kCatalog = buildCatalog();
    return kCatalog;
}

std::optional<TecLabInfo> findTecLab(const std::string& labId) {
    for (const auto& info : tecLabsCatalog()) {
        if (info.id == labId) return info;
    }
    return std::nullopt;
}

std::expected<lab::LabBenchState, std::string> makeTecLabBench(const std::string& labId) {
    // 1. Lab 1: Ley de Ohm y DCI en serie
    if (labId == "lab1_ohm_dci") {
        auto st = makeCleanBaseBench(labId);
        st.psu.on = true;
        st.psu.ch1On = true;
        st.psu.voltage = 6.0;
        st.psu.ilimit = 0.5;

        auto r1 = makeComp("R1", "R", "H:4:6", "H:4:11", 220.0, 0.0, "R1");
        r1.ratedPowerW = 0.5;
        st.comps.push_back(std::move(r1));

        st.wires.push_back(makeWire("W1", "PSU_POS", "H:0:1", 0));
        st.wires.push_back(makeWire("W2", "PSU_NEG", "H:0:11", 1));

        st.dmm.mode = "DCI";
        st.dmm.lowJack = true;
        st.dmm.probeR = "H:1:1";
        st.dmm.probeB = "H:1:6";
        return st;
    }

    // 2. Lab 2: Código de colores, tolerancias y carga del DMM (10 MOhm)
    if (labId == "lab2_resistors_loading") {
        auto st = makeCleanBaseBench(labId, 0);
        st.psu.on = true;
        st.psu.ch1On = true;
        st.psu.voltage = 10.0;
        st.psu.ilimit = 0.5;

        st.comps.push_back(makeComp("R1", "R", "H:4:1", "H:4:6", 1.0e6, 0.0, "R1"));
        st.comps.push_back(makeComp("R2", "R", "H:3:6", "H:3:11", 1.0e6, 0.0, "R2"));

        st.wires.push_back(makeWire("W1", "PSU_POS", "H:0:1", 0));
        st.wires.push_back(makeWire("W2", "PSU_NEG", "H:0:11", 1));

        st.dmm.mode = "DCV";
        st.dmm.lowJack = false;
        st.dmm.probeR = "H:1:6";
        st.dmm.probeB = "H:1:11";
        return st;
    }

    // 3. Lab 3 Parte A: LKV en circuito serie
    if (labId == "lab3_kvl_kcl_series") {
        auto st = makeCleanBaseBench(labId);
        st.psu.on = true;
        st.psu.ch1On = true;
        st.psu.voltage = 10.0;
        st.psu.ilimit = 0.5;

        st.comps.push_back(makeComp("R1", "R", "H:4:1", "H:4:6", 1000.0, 0.0, "R1"));
        st.comps.push_back(makeComp("R2", "R", "H:3:6", "H:3:11", 2200.0, 0.0, "R2"));
        st.comps.push_back(makeComp("R3", "R", "H:4:11", "H:4:16", 5000.0, 0.0, "R3"));

        st.wires.push_back(makeWire("W1", "PSU_POS", "H:0:1", 0));
        st.wires.push_back(makeWire("W2", "PSU_NEG", "H:0:16", 1));

        st.dmm.mode = "DCV";
        st.dmm.lowJack = false;
        st.dmm.probeR = "H:1:11";
        st.dmm.probeB = "H:1:16";
        return st;
    }

    // 4. Lab 3 Parte B: LKC en circuito paralelo
    if (labId == "lab3_kcl_parallel") {
        auto st = makeCleanBaseBench(labId);
        st.psu.on = true;
        st.psu.ch1On = true;
        st.psu.voltage = 10.0;
        st.psu.ilimit = 0.5;

        st.comps.push_back(makeComp("R1", "R", "H:2:1", "H:2:11", 1000.0, 0.0, "R1"));
        st.comps.push_back(makeComp("R2", "R", "H:3:1", "H:3:11", 2200.0, 0.0, "R2"));
        st.comps.push_back(makeComp("R3", "R", "H:4:1", "H:4:11", 5000.0, 0.0, "R3"));

        st.wires.push_back(makeWire("W1", "PSU_POS", "H:0:1", 0));
        st.wires.push_back(makeWire("W2", "PSU_NEG", "H:0:11", 1));

        st.dmm.mode = "DCV";
        st.dmm.lowJack = false;
        st.dmm.probeR = "H:1:1";
        st.dmm.probeB = "H:1:11";
        return st;
    }

    // 5. Lab 3 Fig. 7: Falla por amperímetro en paralelo a R1
    if (labId == "lab3_fault_ammeter") {
        auto st = makeCleanBaseBench(labId);
        st.psu.on = true;
        st.psu.ch1On = true;
        st.psu.voltage = 10.0;
        st.psu.ilimit = 0.5;

        st.comps.push_back(makeComp("R1", "R", "H:4:1", "H:4:6", 1000.0, 0.0, "R1"));
        st.comps.push_back(makeComp("R2", "R", "H:3:6", "H:3:11", 2200.0, 0.0, "R2"));
        st.comps.push_back(makeComp("R3", "R", "H:4:11", "H:4:16", 5000.0, 0.0, "R3"));

        st.wires.push_back(makeWire("W1", "PSU_POS", "H:0:1", 0));
        st.wires.push_back(makeWire("W2", "PSU_NEG", "H:0:16", 1));

        st.dmm.mode = "DCI";
        st.dmm.lowJack = true;
        st.dmm.probeR = "H:1:1";
        st.dmm.probeB = "H:1:6";
        return st;
    }

    // 6. Lab 4 Fig. 1: Puente de Wheatstone
    if (labId == "lab4_wheatstone") {
        auto st = makeCleanBaseBench(labId);
        st.psu.on = true;
        st.psu.ch1On = true;
        st.psu.voltage = 10.0;
        st.psu.ilimit = 0.5;

        st.comps.push_back(makeComp("R1", "R", "H:4:1", "H:4:11", 1000.0, 0.0, "R1"));
        st.comps.push_back(makeComp("R2", "R", "H:3:11", "H:3:21", 510.0, 0.0, "R2"));
        st.comps.push_back(makeComp("R3", "R", "H:6:1", "H:6:11", 1000.0, 0.0, "R3"));

        auto r4 = makeComp("R4", "POT", "H:8:11", "H:8:25", 1000.0, 0.0, "R4");
        r4.c = "H:8:21"; // wiper a GND; W5 une b (S25R) con c (S21R) en modo reóstato
        r4.potPos = 0.51;
        st.comps.push_back(std::move(r4));

        st.comps.push_back(makeComp("RL", "R", "H:2:11", "H:5:11", 1000.0, 0.0, "RL"));

        st.wires.push_back(makeWire("W1", "PSU_POS", "H:0:1", 0));
        st.wires.push_back(makeWire("W2", "H:1:1", "H:5:1", 0));
        st.wires.push_back(makeWire("W3", "PSU_NEG", "H:0:21", 1));
        st.wires.push_back(makeWire("W4", "H:1:21", "H:5:21", 1));
        st.wires.push_back(makeWire("W5", "H:7:25", "H:7:21", 2)); // reóstato b -> c

        st.dmm.mode = "DCV";
        st.dmm.lowJack = false;
        st.dmm.probeR = "H:1:11";
        st.dmm.probeB = "H:9:11";
        return st;
    }

    // 7. Lab 4 Fig. 2: Superposición (2 fuentes independientes)
    if (labId == "lab4_superposition") {
        auto st = makeCleanBaseBench(labId);
        st.psu.on = true;
        st.psu.mode = 0; // Independent
        st.psu.ch1On = true;
        st.psu.voltage = 5.0;
        st.psu.ilimit = 0.5;
        st.psu.ch2On = true;
        st.psu.ch2Voltage = 10.0;
        st.psu.ch2Ilimit = 0.5;

        st.comps.push_back(makeComp("R1", "R", "H:4:1", "H:4:11", 1000.0, 0.0, "R1"));
        st.comps.push_back(makeComp("R2", "R", "H:3:11", "H:3:21", 2200.0, 0.0, "R2"));
        st.comps.push_back(makeComp("R3", "R", "H:2:11", "H:5:11", 5000.0, 0.0, "R3"));
        st.comps.push_back(makeComp("R4", "R", "H:6:11", "H:6:1", 1000.0, 0.0, "R4"));

        st.wires.push_back(makeWire("W1", "PSU_CH1_POS", "H:0:1", 0));
        st.wires.push_back(makeWire("W2", "PSU_CH1_NEG", "H:0:21", 1));
        st.wires.push_back(makeWire("W3", "PSU_CH2_POS", "H:9:1", 2));
        st.wires.push_back(makeWire("W4", "PSU_CH2_NEG", "H:9:21", 1));
        st.wires.push_back(makeWire("W5", "H:1:21", "H:5:21", 1)); // referencia común

        st.dmm.mode = "DCV";
        st.dmm.lowJack = false;
        st.dmm.probeR = "H:1:11";
        st.dmm.probeB = "H:2:21";
        return st;
    }

    // 8. Lab 5: Circuitos AC senoidales (LKV/LKC y RMS)
    if (labId == "lab5_ac_kvl_kcl") {
        auto st = makeCleanBaseBench(labId);
        st.genPower = true;
        st.gen.on = true;
        st.gen.wave = "sine";
        st.gen.freq = 1000.0;
        st.gen.vpp = 11.3137085; // 4.000 Vrms, 5.6569 Vp
        st.gen.offset = 0.0;
        st.gen.load50 = false;

        st.comps.push_back(makeComp("R1", "R", "H:4:1", "H:4:11", 1000.0, 0.0, "R1"));
        st.comps.push_back(makeComp("R2", "R", "H:3:11", "H:3:21", 1000.0, 0.0, "R2"));
        st.comps.push_back(makeComp("R3", "R", "H:2:11", "H:2:21", 2200.0, 0.0, "R3"));

        st.wires.push_back(makeWire("W1", "GEN_OUT", "H:0:1", 0));
        st.wires.push_back(makeWire("W2", "GEN_GND", "H:0:21", 1));

        st.dmm.mode = "ACV";
        st.dmm.lowJack = false;
        st.dmm.probeR = "H:1:11";
        st.dmm.probeB = "H:1:21";

        st.scope.ch1On = true;
        st.scope.ch2On = true;
        st.scope.probe1 = "10x";
        st.scope.screenAttn1 = 10;
        st.scope.probe2 = "10x";
        st.scope.screenAttn2 = 10;
        st.scope.vdiv1 = 2.0;
        st.scope.vdiv2 = 1.0;
        st.scope.sdiv = 0.0005;
        st.scope.trigLevel = 0.0;
        st.scope.trigSource = 1;
        st.scope.tip1 = "H:1:1";
        st.scope.gnd1 = "H:4:21";
        st.scope.tip2 = "H:0:11";
        st.scope.gnd2 = "H:4:21";
        return st;
    }

    // 9. Lab 6: Osciloscopio GDS-1202B (DC/AC coupling y tiempo de subida)
    if (labId == "lab6_scope_dc_ac_tr") {
        auto st = makeCleanBaseBench(labId);
        st.genPower = true;
        st.gen.on = true;
        st.gen.wave = "triangle";
        st.gen.freq = 1000.0;
        st.gen.vpp = 4.0;
        st.gen.offset = 2.0;
        st.gen.load50 = false;

        // Resistor de referencia de alta impedancia (100 kOhm -> caída <0.05% con Rs=50 Ohm)
        st.comps.push_back(makeComp("R_REF", "R", "H:4:1", "H:4:11", 100000.0, 0.0, "R_REF"));

        st.wires.push_back(makeWire("W1", "GEN_OUT", "H:0:1", 0));
        st.wires.push_back(makeWire("W2", "GEN_GND", "H:0:11", 1));

        st.scope.ch1On = true;
        st.scope.ch2On = false;
        st.scope.probe1 = "bnc";
        st.scope.screenAttn1 = 1;
        st.scope.vdiv1 = 1.0;
        st.scope.offset1Div = -2.0; // centra la triangular 0..4 V en [-2, +2] div sin recorte
        st.scope.sdiv = 200e-6;
        st.scope.coupling1 = 0; // DC
        st.scope.trigLevel = 2.0;
        st.scope.trigSource = 1;
        st.scope.cursorsOn = true;
        st.scope.cx1Div = -1.0;
        st.scope.cx2Div = 1.0; // 2 div * 200 us/div = 400 us
        st.scope.cy1Div = 0.0;
        st.scope.cy2Div = 4.0;
        st.scope.tip1 = "H:1:1";
        st.scope.gnd1 = "H:1:11";

        st.dmm.mode = "DCV";
        st.dmm.lowJack = false;
        st.dmm.probeR = "H:2:1";
        st.dmm.probeB = "H:2:11";
        return st;
    }

    // 10. Lab 7 Parte B: Trazador de curva I-V de diodo en modo XY
    if (labId == "lab7_xy_diode") {
        auto st = makeCleanBaseBench(labId);
        st.genPower = true;
        st.gen.on = true;
        st.gen.wave = "sine";
        st.gen.freq = 100.0;
        st.gen.vpp = 20.0;
        st.gen.offset = 0.0;
        st.gen.load50 = false;

        auto d1 = makeComp("D1", "D", "H:4:1", "H:4:11", 0.0, 0.0, "D1");
        d1.subtype = "1N4148";
        st.comps.push_back(std::move(d1));
        st.comps.push_back(makeComp("R1", "R", "H:3:11", "H:3:21", 1000.0, 0.0, "R1"));

        st.wires.push_back(makeWire("W1", "GEN_OUT", "H:0:1", 0));
        st.wires.push_back(makeWire("W2", "GEN_GND", "H:0:21", 1));

        st.scope.earthIsolated = true;
        st.scope.xyMode = true;
        st.scope.highResAcq = true;
        st.scope.acqMode = 3; // HighRes
        st.scope.ch1On = true;
        st.scope.ch2On = true;
        st.scope.probe1 = "10x";
        st.scope.screenAttn1 = 10;
        st.scope.probe2 = "10x";
        st.scope.screenAttn2 = 10;
        st.scope.vdiv1 = 5.0;
        st.scope.vdiv2 = 5.0;
        st.scope.sdiv = 0.002;
        st.scope.invert2 = true; // CH2 = -(V(S21L) - V(S11L)) = +V_R1 = I_D * 1 kOhm
        st.scope.trigLevel = 0.0;
        st.scope.trigSource = 1;
        st.scope.tip1 = "H:1:1";
        st.scope.gnd1 = "H:1:11";
        st.scope.tip2 = "H:1:21";
        st.scope.gnd2 = "H:2:11";

        st.dmm.mode = "DCV";
        st.dmm.lowJack = false;
        st.dmm.probeR = "H:2:1";
        st.dmm.probeB = "H:0:11";
        return st;
    }

    // 11. Lab 8: Circuito RC 10 kHz, Math CH1-CH2 y fase
    if (labId == "lab8_rc_math") {
        auto st = makeCleanBaseBench(labId);
        st.genPower = true;
        st.gen.on = true;
        st.gen.wave = "sine";
        st.gen.freq = 10000.0;
        st.gen.vpp = 10.0;
        st.gen.offset = 0.0;
        st.gen.load50 = false;

        st.comps.push_back(makeComp("Rm", "R", "H:4:1", "H:4:6", 1000.0, 0.0, "Rm"));
        auto c1 = makeComp("C1", "C", "H:3:6", "H:3:11", 10e-9, 0.0, "C1");
        c1.esr = 0.05;
        st.comps.push_back(std::move(c1));

        st.wires.push_back(makeWire("W1", "GEN_OUT", "H:0:1", 0));
        st.wires.push_back(makeWire("W2", "GEN_GND", "H:0:11", 1));

        st.scope.ch1On = true;
        st.scope.ch2On = true;
        st.scope.probe1 = "10x";
        st.scope.screenAttn1 = 10;
        st.scope.probe2 = "10x";
        st.scope.screenAttn2 = 10;
        st.scope.vdiv1 = 2.0;
        st.scope.vdiv2 = 2.0;
        st.scope.mathVdiv = 2.0;
        st.scope.sdiv = 20e-6;
        st.scope.highResAcq = true;
        st.scope.acqMode = 3;
        st.scope.mathMode = 1; // CH1 - CH2 = V_Rm
        st.scope.mathA = 1;
        st.scope.mathB = 2;
        st.scope.earthIsolated = false;
        st.scope.trigLevel = 0.0;
        st.scope.trigSource = 1;
        st.scope.tip1 = "H:1:1";
        st.scope.gnd1 = "H:1:11";
        st.scope.tip2 = "H:1:6";
        st.scope.gnd2 = "H:2:11";

        st.dmm.mode = "ACV";
        st.dmm.lowJack = false;
        st.dmm.probeR = "H:2:6";
        st.dmm.probeB = "H:4:11";
        return st;
    }

    // 12. Lab 9 Fig. 1: Fusible 1A, interruptor, potenciómetro 3-terminales y LED azul (10 mW)
    if (labId == "lab9_led_fuse_protection") {
        auto st = makeCleanBaseBench(labId);
        st.psu.on = true;
        st.psu.ch1On = true;
        st.psu.voltage = 12.0;
        st.psu.ilimit = 0.5;

        auto f1 = makeComp("F1", "FUSE", "H:2:1", "H:2:6", 0.05, 0.0, "F1");
        f1.ratingA = 1.0;
        st.comps.push_back(std::move(f1));

        auto s1 = makeComp("S1", "SW", "H:3:6", "H:3:11", 0.01, 0.0, "S1");
        s1.param2 = 1.0; // cerrado
        st.comps.push_back(std::move(s1));

        auto c1 = makeComp("C1", "C", "H:1:11", "H:1:36", 10e-6, 0.0, "C1");
        c1.esr = 0.2;
        c1.ratingV = 25.0;
        st.comps.push_back(std::move(c1));

        st.comps.push_back(makeComp("R1", "R", "H:4:11", "H:4:16", 1000.0, 0.0, "R1"));

        // P1: a=GND (S36L), b=V_top (S16L), c=wiper (S21L).
        // R(a..c)=R*potPos y R(c..b)=R*(1-potPos): subir potPos de 0.5 a 0.99 sube V_wiper
        // de 3.0 V (seguro, P_LED < 10 mW) a 5.94 V (sobrecarga > 10 mW).
        auto p1 = makeComp("P1", "POT", "H:2:36", "H:2:16", 1000.0, 0.0, "P1");
        p1.c = "H:2:21";
        p1.potPos = 0.5;
        st.comps.push_back(std::move(p1));

        auto c2 = makeComp("C2", "CP", "H:3:21", "H:3:36", 1e-6, 0.0, "C2");
        c2.ratingV = 25.0;
        c2.esr = 0.5;
        st.comps.push_back(std::move(c2));

        st.comps.push_back(makeComp("R3", "R", "H:4:21", "H:4:26", 100.0, 0.0, "R3"));

        auto led = makeComp("LED_BLUE", "LED", "H:3:26", "H:4:36", 3.0, 0.0, "LED_BLUE");
        led.ledHex = "#2979FF";
        led.ratedPowerW = 0.010;
        led.ratingA = 0.020;
        st.comps.push_back(std::move(led));

        st.wires.push_back(makeWire("W1", "PSU_POS", "H:0:1", 0));
        st.wires.push_back(makeWire("W2", "PSU_NEG", "H:5:36", 1));
        st.wires.push_back(makeWire("W3", "H:6:36", "H:0:36", 1)); // puente bus GND izq-der

        st.dmm.mode = "DCV";
        st.dmm.lowJack = false;
        st.dmm.probeR = "H:1:26";
        st.dmm.probeB = "H:7:36";
        return st;
    }

    // 13. Lab 10: Rectificador puente onda completa (4x 1N4004 + 1500 uF)
    if (labId == "lab10_bridge_rectifier") {
        auto st = makeCleanBaseBench(labId);
        st.genPower = true;
        st.gen.on = true;
        st.gen.wave = "sine";
        st.gen.freq = 60.0;
        st.gen.vpp = 20.0; // 10 Vp
        st.gen.offset = 0.0;
        st.gen.load50 = false;

        // Nodos del puente de Graetz:
        //   AC+ = S1L, AC- = S11L, DC+ = S1R (puenteado a S6R), DC- = S21R (puenteado a S26R)
        auto mkDiode = [](const char* id, const char* a, const char* b) {
            auto d = makeComp(id, "D", a, b, 0.0, 0.0, id);
            d.subtype = "1N4004";
            return d;
        };
        st.comps.push_back(mkDiode("D1", "H:4:1", "H:5:1"));    // AC+ -> DC+
        st.comps.push_back(mkDiode("D2", "H:4:11", "H:6:1"));   // AC- -> DC+
        st.comps.push_back(mkDiode("D3", "H:5:21", "H:3:1"));   // DC- -> AC+
        st.comps.push_back(mkDiode("D4", "H:6:21", "H:3:11"));  // DC- -> AC-

        auto cFlt = makeComp("C_FLT", "CP", "H:7:1", "H:7:21", 1500e-6, 0.0, "C_FLT");
        cFlt.ratingV = 25.0;
        cFlt.esr = 0.15;
        st.comps.push_back(std::move(cFlt));

        auto rl = makeComp("RL", "R", "H:8:1", "H:8:21", 1000.0, 0.0, "RL");
        rl.ratedPowerW = 0.5;
        st.comps.push_back(std::move(rl));

        st.wires.push_back(makeWire("W1", "GEN_OUT", "H:0:1", 0));
        st.wires.push_back(makeWire("W2", "GEN_GND", "H:0:11", 1));
        st.wires.push_back(makeWire("W3", "H:9:1", "H:9:6", 0));   // extensión DC+ a S6R
        st.wires.push_back(makeWire("W4", "H:9:21", "H:9:26", 1)); // extensión DC- a S26R

        st.scope.earthIsolated = true;
        st.scope.ch1On = true;
        st.scope.ch2On = true;
        st.scope.probe1 = "10x";
        st.scope.screenAttn1 = 10;
        st.scope.probe2 = "10x";
        st.scope.screenAttn2 = 10;
        st.scope.vdiv1 = 5.0;
        st.scope.vdiv2 = 2.0;
        st.scope.offset2Div = -2.0; // evita recorte con V_DC ~ 8 V
        st.scope.sdiv = 0.005;
        st.scope.trigLevel = 0.0;
        st.scope.trigSource = 1;
        st.scope.tip1 = "H:1:1";
        st.scope.gnd1 = "H:1:11";
        st.scope.tip2 = "H:5:6";
        st.scope.gnd2 = "H:5:26";

        st.dmm.mode = "DCV";
        st.dmm.lowJack = false;
        st.dmm.probeR = "H:6:6";
        st.dmm.probeB = "H:6:26";
        return st;
    }

    // 14. Proyecto 1: Voltímetro Óptico 0-10 V con LM3914
    if (labId == "proyecto1_lm3914") {
        auto st = makeCleanBaseBench(labId);
        st.psu.on = true;
        st.psu.mode = 0; // Independent
        st.psu.ch1On = true;
        st.psu.voltage = 12.0; // V+
        st.psu.ilimit = 0.5;
        st.psu.ch2On = true;
        st.psu.ch2Voltage = 5.5; // Vin
        st.psu.ch2Ilimit = 0.5;

        auto cDec = makeComp("C_DEC", "CP", "H:1:1", "H:1:31", 10e-6, 0.0, "C_DEC");
        cDec.ratingV = 25.0;
        cDec.esr = 0.2;
        st.comps.push_back(std::move(cDec));

        st.comps.push_back(makeComp("R_PROT", "R", "H:4:6", "H:4:11", 39000.0, 0.0, "R_PROT"));
        st.comps.push_back(makeComp("R1", "R", "H:4:16", "H:4:21", 1210.0, 0.0, "R1"));
        st.comps.push_back(makeComp("R2", "R", "H:3:21", "H:3:31", 8470.0, 0.0, "R2"));

        auto u1 = makeComp("U1", "LM3914", "H:2:11", "H:2:31", 10.0, 0.0, "U1");
        u1.subtype = "LM3914";
        u1.param2 = 1.0; // 1.0 = modo Barra, 0.0 = modo Punto
        u1.c = "H:2:1";  // V+ / MODE
        u1.d = "H:2:16"; // REF_OUT / RHI
        u1.e = "H:2:21"; // REF_ADJ
        st.comps.push_back(std::move(u1));

        st.wires.push_back(makeWire("W1", "PSU_CH1_POS", "H:0:1", 0));
        st.wires.push_back(makeWire("W2", "PSU_CH1_NEG", "H:0:31", 1));
        st.wires.push_back(makeWire("W3", "PSU_CH2_POS", "H:0:6", 2));
        st.wires.push_back(makeWire("W4", "PSU_CH2_NEG", "H:5:31", 1));
        st.wires.push_back(makeWire("W5", "H:4:31", "H:6:31", 1)); // tierra común CH1/CH2

        st.dmm.mode = "DCV";
        st.dmm.lowJack = false;
        st.dmm.probeR = "H:1:6";
        st.dmm.probeB = "H:7:31";
        return st;
    }

    return std::unexpected("Unknown TEC EL-2110 lab ID: '" + labId + "'.");
}

TecLabEvaluation evaluateTecLab(const std::string& labId,
                                const lab::LabBenchState& st,
                                const lab::LabBenchOutput& out) {
    TecLabEvaluation ev;
    ev.labId = labId;

    const auto infoOpt = findTecLab(labId);
    if (!infoOpt) {
        ev.passed = false;
        ev.summary = "Laboratorio TEC EL-2110 no encontrado: " + labId;
        return ev;
    }
    const TecLabInfo& info = *infoOpt;
    ev.title = info.title;
    ev.totalCount = static_cast<int>(info.targets.size());

    std::optional<std::expected<Lm3914Result, std::string>> lmRes;
    if (labId == "proyecto1_lm3914") {
        lmRes = solveProyecto1Lm3914(st, out);
    }

    ev.checks.reserve(info.targets.size());
    for (const auto& target : info.targets) {
        TecLabCheckResult chk;
        chk.metricId = target.metricId;
        chk.label = target.label;
        chk.expected = target.expectedValue;
        chk.unit = target.unit;

        const auto measuredOpt = extractMetric(target.metricId, st, out, lmRes);
        if (!out.ok || !measuredOpt.has_value() || !std::isfinite(*measuredOpt)) {
            chk.measured = kQuietNaN;
            chk.errorPct = kQuietNaN;
            chk.passed = false;
        } else {
            chk.measured = *measuredOpt;
            const double absErr = std::fabs(chk.measured - target.expectedValue);
            const double relAllowed = std::fabs(target.expectedValue) * (target.tolerancePct / 100.0);
            const double allowed = std::max({target.absTolerance, relAllowed, 1e-9});
            if (std::fabs(target.expectedValue) > 1e-9) {
                chk.errorPct = (absErr / std::fabs(target.expectedValue)) * 100.0;
            } else {
                chk.errorPct = (absErr == 0.0) ? 0.0 : (absErr / allowed) * 100.0;
            }
            chk.passed = (absErr <= allowed + 1e-12);
        }

        if (chk.passed) {
            ++ev.passedCount;
        }
        ev.checks.push_back(std::move(chk));
    }

    ev.passed = out.ok && (ev.totalCount > 0) && (ev.passedCount == ev.totalCount);

    std::ostringstream sum;
    sum.imbue(std::locale::classic());
    if (!out.ok) {
        sum << info.title << " — FALLÓ: la simulación no reportó convergencia válida (out.ok = false).";
    } else if (ev.passed) {
        sum << info.title << " — APROBADO (" << ev.passedCount << "/" << ev.totalCount
            << " criterios dentro de tolerancia).";
    } else {
        sum << info.title << " — NO APROBADO (" << ev.passedCount << "/" << ev.totalCount
            << " criterios aprobados). Fallos:";
        bool first = true;
        for (const auto& c : ev.checks) {
            if (!c.passed) {
                sum << (first ? " " : "; ") << c.metricId << " (esperado "
                    << formatFixed(c.expected, 4) << " " << c.unit << ", medido "
                    << formatFixed(c.measured, 4) << " " << c.unit << ")";
                first = false;
            }
        }
        sum << ".";
    }
    if (labId == "proyecto1_lm3914" && lmRes) {
        if (lmRes->has_value()) {
            const auto& r = lmRes->value();
            sum << " [LM3914: Vref=" << formatFixed(r.referenceVoltage, 2)
                << " V, LEDs=" << r.litCount << "/10, Tj="
                << formatFixed(r.power.estimatedJunctionCelsius, 1) << " C]";
        } else {
            sum << " [LM3914 error: " << lmRes->error() << "]";
        }
    }
    ev.summary = sum.str();
    return ev;
}

std::string tecLabsCatalogToJson() {
    const auto& catalog = tecLabsCatalog();
    std::ostringstream os;
    os.imbue(std::locale::classic());

    os << "{";
    os << "\"course\":\"TEC EL-2110 Laboratorio de Circuitos Electricos\",";
    os << "\"count\":" << catalog.size() << ",";
    os << "\"labs\":[";
    for (std::size_t i = 0; i < catalog.size(); ++i) {
        const auto& lab = catalog[i];
        if (i > 0) os << ",";
        os << "{";
        os << "\"id\":" << jsonEscape(lab.id) << ",";
        os << "\"labNumber\":" << lab.labNumber << ",";
        os << "\"title\":" << jsonEscape(lab.title) << ",";
        os << "\"pdfSource\":" << jsonEscape(lab.pdfSource) << ",";
        os << "\"objectives\":" << jsonEscape(lab.objectives) << ",";

        os << "\"procedureSteps\":[";
        for (std::size_t s = 0; s < lab.procedureSteps.size(); ++s) {
            if (s > 0) os << ",";
            os << jsonEscape(lab.procedureSteps[s]);
        }
        os << "],";

        os << "\"targets\":[";
        for (std::size_t t = 0; t < lab.targets.size(); ++t) {
            const auto& tgt = lab.targets[t];
            if (t > 0) os << ",";
            os << "{";
            os << "\"metricId\":" << jsonEscape(tgt.metricId) << ",";
            os << "\"label\":" << jsonEscape(tgt.label) << ",";
            os << "\"expectedValue\":" << formatJsonNum(tgt.expectedValue) << ",";
            os << "\"tolerancePct\":" << formatJsonNum(tgt.tolerancePct) << ",";
            os << "\"absTolerance\":" << formatJsonNum(tgt.absTolerance) << ",";
            os << "\"unit\":" << jsonEscape(tgt.unit);
            os << "}";
        }
        os << "]";
        os << "}";
    }
    os << "]";
    os << "}";
    return os.str();
}

std::string tecLabEvaluationToJson(const TecLabEvaluation& ev) {
    std::ostringstream os;
    os.imbue(std::locale::classic());

    os << "{";
    os << "\"labId\":" << jsonEscape(ev.labId) << ",";
    os << "\"title\":" << jsonEscape(ev.title) << ",";
    os << "\"passed\":" << (ev.passed ? "true" : "false") << ",";
    os << "\"passedCount\":" << ev.passedCount << ",";
    os << "\"totalCount\":" << ev.totalCount << ",";
    os << "\"summary\":" << jsonEscape(ev.summary) << ",";
    os << "\"checks\":[";
    for (std::size_t i = 0; i < ev.checks.size(); ++i) {
        const auto& c = ev.checks[i];
        if (i > 0) os << ",";
        os << "{";
        os << "\"metricId\":" << jsonEscape(c.metricId) << ",";
        os << "\"label\":" << jsonEscape(c.label) << ",";
        os << "\"expected\":" << formatJsonNum(c.expected) << ",";
        os << "\"measured\":" << formatJsonNum(c.measured) << ",";
        os << "\"errorPct\":" << formatJsonNum(c.errorPct) << ",";
        os << "\"passed\":" << (c.passed ? "true" : "false") << ",";
        os << "\"unit\":" << jsonEscape(c.unit);
        os << "}";
    }
    os << "]";
    os << "}";
    return os.str();
}

} // namespace lab::electronics
