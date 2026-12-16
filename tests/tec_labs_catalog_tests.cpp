// tec_labs_catalog_tests — pruebas unitarias, de topología de protoboard,
// evaluación de rúbricas (éxito/fallo), integración LM3914 y JSON RFC 8259
// para los 10 laboratorios TEC EL-2110 + Proyecto 1.

#include "electronics/tec_labs_catalog.h"
#include "bench_display_nets.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <set>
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

std::vector<std::string> splitColon(const std::string& s) {
    std::vector<std::string> out;
    std::size_t start = 0;
    while (start <= s.size()) {
        const std::size_t pos = s.find(':', start);
        if (pos == std::string::npos) {
            out.push_back(s.substr(start));
            break;
        }
        out.push_back(s.substr(start, pos - start));
        start = pos + 1;
    }
    return out;
}

bool isValidBreadboardEndpoint(const std::string& ep) {
    if (ep.empty()) return true;
    if (ep.rfind("H:", 0) == 0) {
        const auto parts = splitColon(ep);
        if (parts.size() != 3) return false;
        char* endCol = nullptr;
        char* endRow = nullptr;
        const long col = std::strtol(parts[1].c_str(), &endCol, 10);
        const long row = std::strtol(parts[2].c_str(), &endRow, 10);
        if (*endCol != '\0' || *endRow != '\0') return false;
        return col >= 0 && col <= 19 && row >= 0 && row <= 62;
    }
    if (ep == "PSU_POS" || ep == "PSU_NEG" ||
        ep == "PSU_CH1_POS" || ep == "PSU_CH1_NEG" ||
        ep == "PSU_CH2_POS" || ep == "PSU_CH2_NEG" ||
        ep == "PSU_GND" || ep == "GEN_OUT" || ep == "GEN_GND" ||
        ep == "GEN2_OUT" || ep == "GEN2_GND") {
        return true;
    }
    return false;
}

std::string localRawNet(const std::string& key) {
    if (key.rfind("H:", 0) == 0) {
        const auto p = splitColon(key);
        if (p.size() >= 3) {
            const int col = std::atoi(p[1].c_str());
            const int row = std::atoi(p[2].c_str());
            return (col < 10 ? "S" : "B2S") + std::to_string(row) + (col % 10 < 5 ? "L" : "R");
        }
    }
    if (key == "GEN2_GND") return "GEN_GND";
    if (key == "PSU_POS") return "PSU_CH1_POS";
    if (key == "PSU_NEG") return "PSU_CH1_NEG";
    return key;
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

lab::CompDiag mkDiag(std::string id, double v, double iA, bool damaged = false) {
    lab::CompDiag d;
    d.id = std::move(id);
    d.voltageV = v;
    d.currentA = iA;
    d.thermal.powerW = std::fabs(v * iA);
    d.thermal.tempC = 25.0 + d.thermal.powerW * 220.0;
    d.thermal.damaged = damaged;
    return d;
}

// Populate an independent pair of sinusoidal fixtures from the amplitudes
// and phase; a hard-coded cached Vpp must not stand in for a trace.
void setRcSamples(lab::LabBenchOutput& out, bool add) {
    out.dc.ok = out.tr.ok = out.tr.final.ok = true;
    const double pi = std::acos(-1.), phase = out.phase21Deg * pi / 180.;
    for (int i = 0; i < 720; ++i) {
        const double t = i * pi / 360.;
        const double a = .5 * out.ch1Acq.stats.vpp * std::sin(t);
        const double b = .5 * out.ch2Acq.stats.vpp * std::sin(t + phase);
        out.ch1Acq.samples.push_back(a);
        out.ch2Acq.samples.push_back(b);
        out.mathSamples.push_back(add ? a+b : a-b);
    }
}

lab::LabBenchOutput makeExpectedOutputFor(const std::string& labId) {
    lab::LabBenchOutput out;
    out.ok = true;

    if (labId == "lab1_ohm_dci") {
        out.psuConnected = out.psuCh1Connected = true;
        out.psuVout = 5.9986;
        out.dc.ok = out.tr.ok = out.tr.final.ok = true;
        out.psuIout = 6.0 / 221.0;
        out.dmmMain.fullScale = .05;
        out.dmmConnected = true;
        out.dmmMain.value = 6.0 / 221.0; // 27.1493 mA in Amps
        out.compDiags.push_back(mkDiag("R1", 5.97285, 6.0 / 221.0));
    } else if (labId == "lab2_resistors_loading") {
        out.psuConnected = out.psuCh1Connected = true;
        out.psuVout = 10.0;
        out.dmmConnected = true;
        out.dmmMain.value = 100.0 / 21.0; // 4.761905 V
        out.hasDivisor = true;
        out.divNoLoadV = 5.0;
        out.divLoadErrPct = 100.0 / 21.0; // 4.7619%
        out.compDiags.push_back(mkDiag("R1", 10.0 - 100.0 / 21.0, 5.2381e-6));
        out.compDiags.push_back(mkDiag("R2", 100.0 / 21.0, 4.7619e-6));
    } else if (labId == "lab3_kvl_kcl_series") {
        out.psuConnected = out.psuCh1Connected = true;
        out.psuVout = 10.0;
        const double i = 10.0 / 8200.0;
        out.compDiags.push_back(mkDiag("R1", i * 1000.0, i));
        out.compDiags.push_back(mkDiag("R2", i * 2200.0, i));
        out.compDiags.push_back(mkDiag("R3", i * 5000.0, i));
    } else if (labId == "lab3_kcl_parallel") {
        out.psuConnected = out.psuCh1Connected = true;
        const double g=1./1000.+1./2200.+1./5000.+1./11.1e6;
        const double v=10./(1.+.05*g);
        out.psuVout=v;
        out.psuIout=v*g;
        out.dc.ok=out.tr.ok=out.tr.final.ok=out.dmmConnected=true;
        out.dc.currents["DMM_RIN"]=v/11.1e6;
        out.dmmMain=lab::measureDmm(v,lab::DmmMode::DCV);
        out.compDiags.push_back(mkDiag("R1",v,v/1000.));
        out.compDiags.push_back(mkDiag("R2",v,v/2200.));
        out.compDiags.push_back(mkDiag("R3",v,v/5000.));
    } else if (labId == "lab3_fault_ammeter") {
        out.psuConnected = out.psuCh1Connected = true;
        out.psuVout = 10.0;
        out.dmmConnected = true;
        const double iTot = 10.0 / (2200.0 + 5000.0 + (1000.0 / 1001.0));
        const double iDmm = iTot * (1000.0 / 1001.0);
        out.dmmMain.value = iDmm;
        out.compDiags.push_back(mkDiag("R1", iDmm * 1.0, iTot - iDmm));
        out.compDiags.push_back(mkDiag("R2", iTot * 2200.0, iTot));
        out.compDiags.push_back(mkDiag("R3", iTot * 5000.0, iTot));
    } else if (labId == "lab4_wheatstone") {
        out.psuConnected = out.psuCh1Connected = true;
        out.psuVout = 10.0;
        out.dmmConnected = true;
        out.dmmMain.value = 0.0;
        const double vr1 = 10.0 * 1000.0 / 1510.0;
        const double vr2 = 10.0 * 510.0 / 1510.0;
        out.compDiags.push_back(mkDiag("R1", vr1, vr1 / 1000.0));
        out.compDiags.push_back(mkDiag("R2", vr2, vr2 / 510.0));
        out.compDiags.push_back(mkDiag("RL", 0.0, 0.0));
    } else if (labId == "lab4_superposition") {
        out.psuConnected = out.psuCh1Connected = out.psuCh2Connected = true;
        out.psuVout = 5.0;
        out.psuCh2Vout = 10.0;
        const double va = 440.0 / 107.0;
        const double vb = 965.0 / 107.0;
        out.compDiags.push_back(mkDiag("R1", 5.0 - va, (5.0 - va) / 1000.0));
        out.compDiags.push_back(mkDiag("R2", va, va / 2200.0));
        out.compDiags.push_back(mkDiag("R3", va - vb, (va - vb) / 5000.0));
        out.compDiags.push_back(mkDiag("R4", vb - 10.0, (vb - 10.0) / 1000.0));
    } else if (labId == "lab5_ac_kvl_kcl") {
        out.dmmConnected = true;
        out.dmmMain.value = 4.0 * 687.5 / 1737.5; // 1.582734 Vrms
        out.ch1Connected = true;
        out.ch2Connected = true;
        out.ch1Acq.stats.rms = 4.0 * 1687.5 / 1737.5; // 3.884892 Vrms
        out.ch1Acq.stats.freq = 1000.0;
        out.ch2Acq.stats.rms = 4.0 * 687.5 / 1737.5;
    } else if (labId == "lab6_scope_dc_ac_tr") {
        out.ch1Connected = true;
        out.ch1Acq.stats.vpp = 3.998;
        out.ch1Acq.stats.mean = 1.999;
        out.ch1Acq.stats.riseTime = 400e-6;
        out.ch1Acq.stats.freq = 1000.0;
    } else if (labId == "lab7_xy_diode") {
        out.ch1Connected = true;
        out.ch2Connected = true;
        out.ch1Acq.stats.vmax = 0.70;
        out.ch1Acq.stats.vmin = -10.0;
        out.ch2Acq.stats.vmax = 8.857;
        out.ch2Acq.stats.vmin = 0.0;
    } else if (labId == "lab8_rc_math") {
        out.ch1Connected = true;
        out.ch2Connected = true;
        out.ch1Acq.stats.vpp = 19.72;
        out.ch1Acq.stats.freq = 10000.0;
        out.ch2Acq.stats.vpp = 16.694;
        out.phaseValid = true;
        out.phase21Deg = -32.14;
        out.mathStats.vpp = 10.49;
        setRcSamples(out,false);
    } else if (labId == "lab8_rc_math_b") {
        out.ch1Connected = out.ch2Connected = out.phaseValid = true;
        out.ch1Acq.stats.vpp = 10.0;
        out.ch1Acq.stats.freq = 10000.0;
        out.ch2Acq.stats.vpp = 15.9155;
        out.phase21Deg = -90.0;
        out.mathStats.vpp = 18.7964;
        setRcSamples(out,true);
    } else if (labId == "lab9_pot_resistance") {
        out.dmmConnected = true;
        out.dmmMain.value = 1000.0;
    } else if (labId == "lab9_scope_divider" || labId == "lab9_scope_diode_xy") {
        out.ch1Connected = out.ch2Connected = true;
        out.ch1Acq.stats.vpp = 9.71;
        out.ch2Acq.stats.vpp = labId == "lab9_scope_divider" ? 0.971 : 9.71;
    } else if (labId == "lab9_led_fuse_protection") {
        out.psuConnected = out.psuCh1Connected = true;
        out.psuVout = 12.0;
        out.compDiags.push_back(mkDiag("F1", 0.0005, 0.01));
        out.dmmConnected = true;
        out.dmmMain.value = 2.876;
        out.compDiags.push_back(mkDiag("LED_BLUE", 2.876, 0.0017));
    } else if (labId == "lab10_bridge_rectifier" || labId == "lab10_bridge_rectifier_5k") {
        out.ch1Connected = true;
        out.ch2Connected = true;
        out.ch1Acq.stats.freq = 60.0;
        out.ch2Acq.stats.mean = labId == "lab10_bridge_rectifier" ? 7.05 : 7.90;
        out.ch2Acq.stats.vpp = 0.06;
        out.dmmConnected = true;
        out.dmmMain.value = out.ch2Acq.stats.mean;
    } else if (labId == "proyecto1_lm3914" || labId == "proyecto1_portatil_5v") {
        const auto state = makeTecLabBench(labId);
        return state ? lab::solveBench(*state) : lab::LabBenchOutput{};
    }

    return out;
}

lab::LabBenchOutput makeOutOfToleranceOutputFor(const std::string& labId) {
    lab::LabBenchOutput out = makeExpectedOutputFor(labId);
    if (labId == "lab1_ohm_dci") {
        out.dmmMain.value = 0.010; // 10 mA instead of 27.15 mA
    } else if (labId == "lab2_resistors_loading") {
        out.dmmMain.value = 5.0; // unloaded 5 V instead of 4.7619 V
        out.divLoadErrPct = 0.0;
    } else if (labId == "lab3_kvl_kcl_series") {
        out.compDiags[2].voltageV = 3.5; // breaks VR3 and KVL sum
    } else if (labId == "lab3_kcl_parallel") {
        out.compDiags[0].currentA = 0.005; // 5 mA instead of 10 mA
    } else if (labId == "lab3_fault_ammeter") {
        out.dmmMain.value = 0.0005; // 0.5 mA instead of 1.387 mA
        out.compDiags[0].voltageV = 1.22; // unshorted R1
    } else if (labId == "lab4_wheatstone") {
        out.dmmMain.value = 1.25; // severely unbalanced bridge
        out.compDiags[2].voltageV = 1.25;
    } else if (labId == "lab4_superposition") {
        out.compDiags[1].voltageV = 2.0; // wrong V_A
    } else if (labId == "lab5_ac_kvl_kcl") {
        out.dmmMain.value = 2.8; // wrong V_par_rms
    } else if (labId == "lab6_scope_dc_ac_tr") {
        out.ch1Acq.stats.mean = 0.0; // AC-coupled instead of DC +2 V
        out.ch1Acq.stats.riseTime = 100e-6; // wrong rise time
    } else if (labId == "lab7_xy_diode") {
        out.ch2Acq.stats.vmax = 1.0; // wrong peak current
        out.ch2Acq.stats.vmin = -5.0; // reverse leakage failure
    } else if (labId == "lab8_rc_math" || labId == "lab8_rc_math_b") {
        out.phase21Deg = -60.0; // wrong phase
        out.mathStats.vpp = 2.0; // wrong math Vpp
        out.mathSamples=out.ch1Acq.samples={0.,2.};
        out.ch2Acq.samples={0.,0.};
    } else if (labId == "lab9_pot_resistance") {
        out.dmmMain.value = 0.0;
    } else if (labId == "lab9_scope_divider" || labId == "lab9_scope_diode_xy") {
        out.ch2Acq.stats.vpp = 5.0;
    } else if (labId == "lab9_led_fuse_protection") {
        out.compDiags[1] = mkDiag("LED_BLUE", 3.0, 0.005, true); // 15 mW > 10 mW rating!
    } else if (labId == "lab10_bridge_rectifier" || labId == "lab10_bridge_rectifier_5k") {
        out.ch2Acq.stats.mean = 4.0; // half-wave/collapsed DC
        out.ch2Acq.stats.vpp = 2.5;  // excessive ripple > 0.30 Vpp
    } else if (labId == "proyecto1_lm3914" || labId == "proyecto1_portatil_5v") {
        auto state = makeTecLabBench(labId);
        if (!state) return {};
        state->psu.voltage = 8.;
        for (auto& c : state->comps) {
            if (c.kind == "BATTERY") { c.nominal = c.actual = 8.; }
        }
        state->psu.ch2Voltage = 2.5;
        return lab::solveBench(*state);
    }
    return out;
}

// Optional probe for ngspice_crosscheck_tests. Use the actual catalog and
// grade both full captures before reducing the traces for JSON transport.
int guide8Crosscheck(const std::string& id) {
    if (id != "lab8_rc_math" && id != "lab8_rc_math_b") return 2;
    const auto initial = makeTecLabBench(id);
    if (!initial) return 1;
    std::string pair = "[";
    for (const char* backend : {"mna", "crosscheck"}) {
        auto state = *initial;
        state.solverBackend = backend;
        const auto live = lab::advanceBench(state);
        const auto grade = evaluateTecLab(id, state, live);
        if (!live.ok || !grade.passed || live.dmmConnected || !live.phaseValid ||
            live.ch1Acq.clipped || live.ch2Acq.clipped || live.ch1Acq.aliased || live.ch2Acq.aliased) {
            std::fprintf(stderr, "%s %s: %s\n", id.c_str(), backend, grade.summary.c_str());
            return 1;
        }
        if (pair.size() > 1) pair += ',';
        pair += lab::benchOutputToJson(state, live);
    }
    std::puts((pair + "]").c_str());
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    if (argc == 3 && std::string_view(argv[1]) == "--p8-crosscheck")
        return guide8Crosscheck(argv[2]);
    std::printf("CXX_MODE __cplusplus=%ld __cpp_lib_expected=%ld",
                long(__cplusplus), long(__cpp_lib_expected));
#ifdef _MSVC_LANG
    std::printf(" _MSVC_LANG=%ld _MSC_VER=%d", long(_MSVC_LANG), int(_MSC_VER));
#endif
    std::printf("\n");

    const std::array<std::string, 24> kExpectedIds = {
        "lab1_ohm_dci",
        "lab2_single_dci", "lab2_single_dcv",
        "lab2_resistors_loading",
        "lab3_kvl_kcl_series",
        "lab3_kcl_parallel",
        "lab3_fault_ammeter",
        "lab4_wheatstone",
        "lab4_superposition",
        "lab5_ac_kvl_kcl",
        "lab6_scope_dc_ac_tr",
        "lab7_divider_400", "lab7_divider_800", "lab7_xy_guide",
        "lab7_xy_diode",
        "lab8_rc_math",
        "lab8_rc_math_b",
        "lab9_pot_resistance",
        "lab9_led_fuse_protection",
        "lab9_scope_divider",
        "lab9_scope_diode_xy",
        "lab10_bridge_rectifier",
        "lab10_bridge_rectifier_5k",
        "proyecto1_lm3914"
    };

    std::printf("== 1. Catalogo completo (Labs 1..10 + Proyecto 1) ==\n");
    {
        const auto& catalog = tecLabsCatalog();
        check("catalogo conserva los montajes previstos", catalog.size() >= kExpectedIds.size(),
              "count=" + std::to_string(catalog.size()));

        std::set<int> labNums;
        std::set<std::string> ids;
        bool allMetadataValid = true;
        for (const auto& info : catalog) {
            labNums.insert(info.labNumber);
            ids.insert(info.id);
            if (info.id.empty() || info.title.empty() || info.pdfSource.empty() ||
                info.objectives.empty() || info.procedureSteps.empty() || info.targets.empty()) {
                allMetadataValid = false;
            }
        }
        check("todos los registros tienen metadatos, procedimiento y targets completos", allMetadataValid);
        check("IDs unicos sin duplicados", ids.size() == catalog.size());

        bool allPresent = true;
        for (const auto& id : kExpectedIds) {
            if (!findTecLab(id).has_value()) {
                allPresent = false;
            }
        }
        check("14 IDs originales y 10 montajes de guias 2 y 7 a 10 en findTecLab", allPresent);

        bool covers1To11 = true;
        for (int n = 1; n <= 11; ++n) {
            if (labNums.find(n) == labNums.end()) covers1To11 = false;
        }
        check("cubre labNumber 1..10 y 11 (Proyecto 1)", covers1To11);

        check("findTecLab rechaza ID inexistente con std::nullopt",
              !findTecLab("lab99_nonexistent").has_value());
        auto badBench = makeTecLabBench("lab99_nonexistent");
        check("makeTecLabBench rechaza ID inexistente con std::unexpected",
              !badBench.has_value() && !badBench.error().empty());
    }

    std::printf("== 2. Topologia protoboard, limites de agujeros y cero cortocircuitos propios ==\n");
    {
        for (const auto& id : kExpectedIds) {
            auto stExp = makeTecLabBench(id);
            const bool created = stExp.has_value();
            check(("makeTecLabBench('" + id + "') tiene exito").c_str(), created,
                  created ? "" : stExp.error());
            if (!created) continue;

            const auto& st = *stExp;
            bool nonEmpty = !st.comps.empty() && !st.wires.empty() && st.tecLabId == id;
            bool allEndpointsValid = true;
            bool zeroCompSelfShort = true;
            bool zeroWireSelfLoop = true;

            for (const auto& c : st.comps) {
                const std::array<const std::string*, 5> pins = {&c.a, &c.b, &c.c, &c.d, &c.e};
                std::set<std::string> nets;
                int nonEmptyPins = 0;
                for (const std::string* p : pins) {
                    if (p->empty()) continue;
                    ++nonEmptyPins;
                    if (!isValidBreadboardEndpoint(*p)) allEndpointsValid = false;
                    const std::string net = localRawNet(*p);
                    if (!nets.insert(net).second) {
                        zeroCompSelfShort = false;
                    }
                }
                if (nonEmptyPins < 2) zeroCompSelfShort = false;
            }

            for (const auto& w : st.wires) {
                if (w.a.empty() || w.b.empty() ||
                    !isValidBreadboardEndpoint(w.a) || !isValidBreadboardEndpoint(w.b)) {
                    allEndpointsValid = false;
                }
                if (localRawNet(w.a) == localRawNet(w.b)) {
                    zeroWireSelfLoop = false;
                }
            }

            for (const auto* ep : {&st.dmm.probeR, &st.dmm.probeB,
                                   &st.scope.tip1, &st.scope.gnd1,
                                   &st.scope.tip2, &st.scope.gnd2}) {
                if (!isValidBreadboardEndpoint(*ep)) allEndpointsValid = false;
            }

            check(("topologia limpia sin self-shorts: " + id).c_str(),
                  nonEmpty && allEndpointsValid && zeroCompSelfShort && zeroWireSelfLoop,
                  "comps=" + std::to_string(st.comps.size()) +
                      " wires=" + std::to_string(st.wires.size()));
        }
    }

    std::printf("== 3. Verificaciones especificas de circuitos clave TEC EL-2110 ==\n");
    {
        auto p3=makeTecLabBench("lab3_kcl_parallel");
        if (p3) {
            const auto grade=[](const auto& s,const auto& out) {
                return evaluateTecLab("lab3_kcl_parallel",s,out);
            };
            const auto base=lab::solveBench(*p3);
            const bool sampled=base.dc.currents.contains("DMM_RIN");
            const double meter=sampled ? base.dc.currents.at("DMM_RIN") : 0.;
            check("P3: 10 V with 50 mOhm source and 11.1 MOhm GDM",
                  sampled && grade(*p3,base).passed &&
                  std::abs(base.psuIout-.01654498665)<1.e-8 &&
                  std::abs(meter-.90082637e-6)<1.e-10);
            auto bad=base;
            bad.psuIout=0.;
            check("P3: nominal loads cannot invent a source current", !grade(*p3,bad).passed);
            bad=base; bad.psuIout-=meter;
            check("P3: the voltmeter current cannot be ignored", !grade(*p3,bad).passed);
            bad=base; bad.dc.currents.erase("DMM_RIN");
            check("P3: absent stamp is not a zero load", !grade(*p3,bad).passed);
            bad=base; bad.tr.final.converged=false;
            check("P3: no KCL score from a failed point", !grade(*p3,bad).passed);
            bad=base;
            if (!bad.compDiags.empty()) bad.compDiags.front().currentA*=-1.;
            check("P3: stale current sign is not a physical reversal", !grade(*p3,bad).passed);
            auto reversed=*p3;
            std::swap(reversed.comps.front().a,reversed.comps.front().b);
            check("P3: resistor polarity is arbitrary", grade(reversed,lab::solveBench(reversed)).passed);
            auto extra=*p3;
            extra.wires[0].b="H:5:1"; extra.wires[1].b="H:5:11";
            extra.wires.push_back({"W3","H:6:1","H:0:1"});
            extra.wires.push_back({"W4","H:6:11","H:0:11"});
            auto r4=extra.comps.front();
            r4.id=r4.tag="R4"; r4.a="H:7:1"; r4.b="H:7:11";
            extra.comps.push_back(r4);
            const auto diverted=lab::solveBench(extra);
            const auto result=grade(extra,diverted);
            check("P3: extra 1 kOhm taps 10 mA while the original four values still pass",
                  diverted.ok && std::abs(diverted.psuIout-.02654283237)<1.e-8 &&
                  !result.passed && result.passedCount==4 && result.totalCount==6 &&
                  !grade(extra,base).passed);
        }
        // Lab 1 exact endpoints
        auto l1 = makeTecLabBench("lab1_ohm_dci");
        check("Lab 1: PSU 6V, R1=220 Ohm H:4:6->H:4:11, DMM DCI lowJack H:1:1->H:1:6",
              l1 && l1->psu.on && std::fabs(l1->psu.voltage - 6.0) < 1e-9 &&
              l1->dmm.mode == "DCI" && l1->dmm.lowJack &&
              l1->dmm.probeR == "H:1:1" && l1->dmm.probeB == "H:1:6" &&
              l1->comps[0].id == "R1" && l1->comps[0].a == "H:4:6" && l1->comps[0].b == "H:4:11");
        if (l1) {
            const auto grade = [](const lab::LabBenchState& s, const lab::LabBenchOutput& o) {
                return evaluateTecLab("lab1_ohm_dci", s, o);
            };
            const auto base = lab::solveBench(*l1);
            check("P1: actual loaded 6 V operating point", grade(*l1,base).passed &&
                  std::fabs(base.psuIout - 6./221.05) < 1.e-8);
            auto bypass = *l1;
            auto extra = bypass.comps.front();
            extra.id = extra.tag = "R2";
            extra.a = "H:3:1"; extra.b = "H:3:11"; extra.nominal = extra.actual = 330.;
            bypass.comps.push_back(extra);
            const auto parallel = lab::solveBench(bypass);
            const auto result = grade(bypass,parallel);
            check("P1: a 330 ohm bypass diverts 18 mA while the original three values pass",
                  parallel.ok && parallel.psuIout - parallel.dmmMain.value > .018 &&
                  !result.passed && result.passedCount == 3 && result.totalCount == 5 &&
                  !grade(bypass,base).passed, result.summary);
            auto flipped = *l1;
            std::swap(flipped.comps.front().a,flipped.comps.front().b);
            check("P1: resistor reversal is equivalent",grade(flipped,lab::solveBench(flipped)).passed);
            auto moved = *l1;
            moved.comps.front().a = "H:4:8";
            moved.wires.push_back({"W3","H:2:6","H:2:8",2});
            check("P1: equivalent jumper preserves grade",grade(moved,lab::solveBench(moved)).passed);
            std::swap(moved.dmm.probeR,moved.dmm.probeB);
            check("P1: probe polarity matters even with stale readings",
                  !grade(moved,lab::solveBench(moved)).passed && !grade(moved,base).passed);
            auto wrongTotal = base;
            wrongTotal.psuIout += 2.e-6;
            check("P1: current balance uses resolution, not broad percent tolerance",
                  !grade(*l1,wrongTotal).passed);
            auto highRange = *l1;
            highRange.dmm.manualFullScale = .5;
            check("P1: 500 mA selected range uses its own resolution",
                  grade(highRange,lab::solveBench(highRange)).passed);
        }

        // Lab 3 fault ammeter across R1
        auto l3f = makeTecLabBench("lab3_fault_ammeter");
        check("Lab 3 Fig. 7: DMM DCI en paralelo exacto con R1",
              l3f && l3f->dmm.mode == "DCI" && l3f->dmm.lowJack &&
              localRawNet(l3f->dmm.probeR) == localRawNet(l3f->comps[0].a) &&
              localRawNet(l3f->dmm.probeB) == localRawNet(l3f->comps[0].b));

        // Lab 4 superposition dual PSU independent
        auto l4s = makeTecLabBench("lab4_superposition");
        check("Lab 4 Fig. 2: PSU dual modo independiente CH1=5V CH2=10V con 4 resistores",
              l4s && l4s->psu.on && l4s->psu.mode == 0 && l4s->psu.ch1On && l4s->psu.ch2On &&
              std::fabs(l4s->psu.voltage - 5.0) < 1e-9 &&
              std::fabs(l4s->psu.ch2Voltage - 10.0) < 1e-9 &&
              l4s->comps.size() == 4);

        // Preserve strip S11L while leaving the crossing resistor's
        // footprint clear of the two axial bends and the red needle.
        const auto p4Mount = [](const std::string& labId, const std::string& crossId) {
            auto state = makeTecLabBench(labId);
            if (!state || state->dmm.probeR != "H:1:11") return false;
            const auto ends = [&](const std::string& id, const char* a, const char* b) {
                return std::any_of(state->comps.begin(), state->comps.end(),
                    [&](const auto& part) {
                        return part.id == id && part.kind == "R" && part.a == a && part.b == b;
                    });
            };
            if (!ends("R1", "H:4:1", "H:0:11") || !ends("R2", "H:2:11", "H:3:21")
                || !ends(crossId, "H:3:11", "H:5:11")) return false;
            const auto jumper = [&](const char* id, const char* a, const char* b, const char* dest) {
                return std::any_of(state->wires.begin(), state->wires.end(), [&](const auto& w) {
                    return w.id == id && w.a == a && w.b == b && lab::rawNetOfEndpoint(w.b) == dest;
                });
            };
            if (labId == "lab4_wheatstone") {
                const auto pot = std::find_if(state->comps.begin(), state->comps.end(),
                    [](const auto& part) { return part.id == "R4" && part.kind == "POT"; });
                if (pot == state->comps.end() || pot->a != "H:7:11" || pot->b != "H:5:25" ||
                    pot->c != "H:7:21" || state->dmm.probeB != "H:9:11" ||
                    lab::rawNetOfEndpoint(pot->a) != "S11R" || lab::rawNetOfEndpoint(pot->b) != "S25R" ||
                    lab::rawNetOfEndpoint(pot->c) != "S21R") return false;
                if (!jumper("W4", "H:1:21", "H:9:21", "S21R") ||
                    !jumper("W5", "H:7:25", "H:8:21", "S21R")) return false;
            } else if (state->dmm.probeB != "H:2:21" ||
                       !jumper("W3", "PSU_CH2_POS", "H:5:1", "S1R") ||
                       !jumper("W4", "PSU_CH2_NEG", "H:9:21", "S21R")) return false;
            std::set<std::string> occupied;
            const auto freeHole = [&](const std::string& ep) {
                return !ep.starts_with("H:") || (ep != "H:4:11" && occupied.insert(ep).second);
            };
            for (const auto& c : state->comps)
                if (!freeHole(c.a) || !freeHole(c.b) || !freeHole(c.c)) return false;
            for (const auto& w : state->wires)
                if (!freeHole(w.a) || !freeHole(w.b)) return false;
            if (!freeHole(state->dmm.probeR) || !freeHole(state->dmm.probeB)) return false;
            if (occupied.size() != (labId == "lab4_wheatstone" ? 21u : 16u)) return false;
            for (const auto* endpoint : {"H:0:11", "H:1:11", "H:2:11", "H:3:11"})
                if (lab::rawNetOfEndpoint(endpoint) != "S11L") return false;
            const auto solution = lab::solveBench(*state);
            return solution.ok && evaluateTecLab(labId, *state, solution).passed;
        };
        check("P4 Wheatstone: free crossover, unique holes, S11L and loaded balance",
              p4Mount("lab4_wheatstone", "RL"));
        check("P4 superposition: free crossover, unique holes, S11L and loaded branches",
              p4Mount("lab4_superposition", "R3"));

        // Lab 7 XY diode isolation
        auto l7 = makeTecLabBench("lab7_xy_diode");
        check("Lab 7B: 100 Hz 20 Vpp, 1N4148 + 1k, xyMode=true, invert2=true, earthIsolated=true",
              l7 && l7->gen.on && std::fabs(l7->gen.freq - 100.0) < 1e-9 &&
              std::fabs(l7->gen.vpp - 20.0) < 1e-9 &&
              l7->scope.xyMode && l7->scope.invert2 && l7->scope.earthIsolated);

        // Lab 8 RC 10 kHz Math
        auto l8 = makeTecLabBench("lab8_rc_math");
        check("Lab 8A: 10 kHz 10 V pico, Rm=1k C1=10nF, sondas 10x, mathMode=1, sdiv=20us",
              l8 && l8->gen.on && std::fabs(l8->gen.freq - 10000.0) < 1e-9 &&
              l8->gen.vpp == 20.0 && l8->scope.coupling1 == 1 && l8->scope.coupling2 == 1 &&
              l8->scope.vdiv1 == 5.0 && l8->scope.vdiv2 == 5.0 &&
              l8->scope.probe1 == "10x" && l8->scope.probe2 == "10x" &&
              l8->scope.mathMode == 1 && std::fabs(l8->scope.sdiv - 20e-6) < 1e-12);

        // Lab 9 fuse, switch, 3-terminal POT, 10 mW blue LED
        auto l9 = makeTecLabBench("lab9_led_fuse_protection");
        bool hasF1 = false, hasS1 = false, hasP1 = false, hasLed = false;
        if (l9) {
            for (const auto& c : l9->comps) {
                if (c.id == "F1" && c.kind == "FUSE" && std::fabs(c.ratingA - 1.0) < 1e-9) hasF1 = true;
                if (c.id == "S1" && c.kind == "SW" && c.param2 >= 0.5) hasS1 = true;
                if (c.id == "P1" && c.kind == "POT" && !c.c.empty() && std::fabs(c.potPos - 0.7) < 1e-9) hasP1 = true;
                if (c.id == "LED_BLUE" && c.kind == "LED" && c.ledHex == "#2979FF" &&
                    std::fabs(c.ratedPowerW - 0.010) < 1e-9 && std::fabs(c.ratingA - 0.020) < 1e-9) hasLed = true;
            }
        }
        check("Lab 9: F1(1A), S1(cerrado), P1(3-term potPos=0.7), LED_BLUE(#2979FF, 10mW)",
              hasF1 && hasS1 && hasP1 && hasLed);

        if (l9) {
            auto stage = *l9;
            const auto led = std::find_if(stage.comps.begin(), stage.comps.end(),
                [](const auto& p) { return p.id=="LED_BLUE"; });
            const auto pot = std::find_if(stage.comps.begin(), stage.comps.end(),
                [](const auto& p) { return p.id=="P1"; });
            const auto count = std::erase_if(stage.wires, [](const auto& w) { return w.id=="W6"; });
            check("P9 dual instruments start with a real branch gap",
                  led!=stage.comps.end() && pot!=stage.comps.end() && count==1u);
            if (led!=stage.comps.end() && pot!=stage.comps.end() && count==1u) {
                led->ratedPowerW=.100; led->ledOnCurrentA=.004; pot->potPos=.50;
                stage.dmm2={true,false,"H:4:17","H:8:23"}; // independent free seats on the same two nets as W6
                const auto optical = lab::solveBench(stage);
                const auto live = evaluateTecLab(stage.tecLabId, stage, optical);
                check("P9 snapshot: GDM 1 voltage, GDM 2 current and dark conducting LED, not the workbook",
                      live.passed && live.totalCount==6 && live.title.find("parcial")!=std::string::npos &&
                      std::abs(optical.dmmMain.value-2.95968)<.003 &&
                      std::abs(optical.dmm2RawA-.00395450)<3.e-5 &&
                      live.summary.find("Lecturas simultáneas simuladas: GDM 1 2.95")!=std::string::npos &&
                      live.summary.find("GDM 2 3.95")!=std::string::npos &&
                      live.summary.find("LED apagado, rama no abierta")!=std::string::npos &&
                      live.summary.find("no la secuencia completa ni las tablas")!=std::string::npos);
                const auto noSnapshot = [&](const lab::LabBenchState& candidate, bool requireFailedGrade) {
                    const auto evaluated = evaluateTecLab(stage.tecLabId, candidate, optical);
                    return (!requireFailedGrade || !evaluated.passed) &&
                           evaluated.summary.find("Lecturas simultáneas simuladas:") == std::string::npos;
                };
                auto bypass=stage;
                const auto w6=std::find_if(l9->wires.begin(),l9->wires.end(),[](const auto& w){return w.id=="W6";});
                if (w6!=l9->wires.end()) bypass.wires.push_back(*w6);
                check("P9 snapshot rejects W6 bypass despite stale valid readings", w6!=l9->wires.end() && noSnapshot(bypass,true));
                auto wrong=stage;
                wrong.dmm2.probeR="H:4:11";
                check("P9 snapshot needs both correct copper strips, not arbitrary occupied nodes", noSnapshot(wrong,true));
                std::swap(wrong.dmm2.probeR,wrong.dmm2.probeB);
                wrong.dmm2.probeB=stage.dmm2.probeR;
                check("P9 snapshot rejects exchanged current leads", noSnapshot(wrong,true));
                wrong=stage; wrong.dmm2.probeB.clear();
                check("P9 snapshot rejects one disconnected probe", noSnapshot(wrong,true));
                wrong=stage; wrong.dmm.hold=true;
                check("P9 snapshot rejects a held display from an earlier point", noSnapshot(wrong,true));
                auto inaccurate=optical; inaccurate.dmm2RawA=0.;
                check("P9 snapshot verifies the shunt current instead of printing fake zero",
                      evaluateTecLab(stage.tecLabId,stage,inaccurate).summary.find("Lecturas simultáneas simuladas:")
                      ==std::string::npos);
                led->ratedPowerW=.010;
                const auto burnt = lab::advanceBench(stage);
                const auto final = evaluateTecLab(stage.tecLabId,stage,burnt);
                check("P9 10mW damage snapshot reveals voltmeter leakage, without granting healthy credit",
                      !final.passed && final.summary.find("LED abierto por el fallo simulado observado")!=std::string::npos &&
                      final.summary.find("GDM 2 0.000 mA")!=std::string::npos &&
                      final.summary.find("µA (antes de redondear)")!=std::string::npos &&
                      burnt.dmm2RawA>3.e-7 && burnt.dmm2RawA<6.e-7 &&
                      std::abs(burnt.dmmMain.value-4.42047)<.003);
            }
        }

        // Lab 10 Graetz bridge 4x 1N4004 + 1500 uF
        auto l10 = makeTecLabBench("lab10_bridge_rectifier");
        int d1n4004Count = 0;
        bool hasCflt = false, hasRl = false;
        if (l10) {
            for (const auto& c : l10->comps) {
                if (c.kind == "D" && c.subtype == "1N4004") ++d1n4004Count;
                if (c.id == "C_FLT" && c.kind == "CP" && std::fabs(c.nominal - 1500e-6) < 1e-9 &&
                    std::fabs(c.ratingV - 25.0) < 1e-9) hasCflt = true;
                if (c.id == "RL" && c.kind == "R" && std::fabs(c.nominal - 1000.0) < 1e-9 &&
                    std::fabs(c.ratedPowerW - 0.5) < 1e-9) hasRl = true;
            }
        }
        check("Lab 10: puente Graetz 4x 1N4004, C_FLT=1500uF/25V, RL=1k/0.5W, earthIsolated=true",
              l10 && d1n4004Count == 4 && hasCflt && hasRl && l10->scope.earthIsolated &&
              std::fabs(l10->gen.freq - 60.0) < 1e-9 && std::fabs(l10->scope.sdiv - 0.005) < 1e-9);
    }

    std::printf("== 4. Evaluador de rubricas (PASS esperado y FAIL fuera de tolerancia) ==\n");
    {
        for (const auto& id : kExpectedIds) {
            auto stExp = makeTecLabBench(id);
            if (!stExp) continue;

            const bool p2 = id == "lab2_single_dci" || id == "lab2_single_dcv";
            const bool p7a = id == "lab7_divider_400" || id == "lab7_divider_800";
            if (p2 || p7a || id == "lab7_xy_guide") {
                auto roundTrip = lab::parseBenchStateJson(lab::benchStateToJson(*stExp));
                if (!roundTrip) { check("No se pudo reabrir la guia", false, id); continue; }
                auto state = *roundTrip;
                const auto real = lab::advanceBench(state);
                const auto ev = evaluateTecLab(id, state, real);
                auto checkMetric = [](const auto& e, std::string_view key) {
                    for (const auto& c : e.checks) if (c.metricId == key) return c.passed;
                    return false;
                };
                check("Montaje correcto y solver valido", real.ok && checkMetric(ev, "guide.wiring"), id);
                if (p7a) {
                    check("P7A: sin aprobar falsamente los 10 Vpp", !ev.passed &&
                          ev.passedCount + 1 == ev.totalCount && !checkMetric(ev, "scope.ch1_vpp") &&
                          std::fabs(real.ch1Acq.stats.vpp - 10. * 800. / 850.) < .05, ev.summary);
                    auto swapped = state;
                    swapped.comps.back().potPos = 1. - swapped.comps.back().potPos;
                    check("P7A: cursor al lado contrario", !checkMetric(
                        evaluateTecLab(id, swapped, real), "guide.wiring"), id);
                } else {
                    check("Lecturas del motor despues de guardar/abrir", ev.passed, ev.summary);
                }
                auto lost = state;
                lost.wires.erase(lost.wires.begin());
                check("No aceptar una lectura anterior sin la alimentacion", !checkMetric(
                    evaluateTecLab(id, lost, real), "guide.wiring"), id);
                if (p2) {
                    auto bad = state;
                    bad.dmm.lowJack = !bad.dmm.lowJack;
                    check("P2: borne equivocado", !checkMetric(evaluateTecLab(id,bad,real),"guide.wiring"), id);
                    for (const auto r : {1000.,2000.,3000.,4700.,5100.,10000.,20000.,33000.,47000.,200000.,1000000.}) {
                        auto sample = state;
                        sample.comps.front().actual = sample.comps.front().nominal = r;
                        const auto out = lab::advanceBench(sample);
                        const auto evaluation = evaluateTecLab(id, sample, out);
                        if (id == "lab2_single_dcv") {
                            check("P2 Fig. 2: tension en paralelo", evaluation.passed, evaluation.summary);
                        } else {
                            // No aceptar metadata incoherente con la resistencia que el motor estampó.
                            const auto it = out.dc.currents.find("DMM_BURDEN");
                            if (it == out.dc.currents.end()) { check("P2: falta shunt", false); continue; }
                            const double i = it->second;
                            const double label = out.dmmMain.shuntOhms;
                            const double expected = 10. / (r + .05 + label);
                            const bool physical = (label == 1. || label == 100.) &&
                                                  std::fabs(i/expected - 1.) <= 2e-5;
                            check("P2 Fig. 1: rubrica refleja coherencia fisica", out.ok &&
                                  checkMetric(evaluation, "guide.wiring") &&
                                  checkMetric(evaluation, "dmm.single_error_pct") &&
                                  evaluation.passed == physical, evaluation.summary);
                        }
                    }
                    if (id == "lab2_single_dci") {
                        for (const auto fs : {.005,.05}) {
                            auto sample = state;
                            sample.dmm.manualFullScale = fs;
                            sample.comps.front().actual = sample.comps.front().nominal = 2000.;
                            const auto out = lab::advanceBench(sample);
                            const double shunt = fs == .005 ? 100. : 1.;
                            check("P2: controles conocidos de 5 y 50 mA en 2 kOhm",
                                  out.dmmMain.shuntOhms == shunt &&
                                  std::fabs(out.shuntRms - 10. / (2000.05 + shunt)) < 6e-9 &&
                                  evaluateTecLab(id,sample,out).passed);
                            auto mismatched = out;
                            mismatched.dmmMain.shuntOhms = fs == .005 ? 1. : 100.;
                            check("P2: rechaza shunt de otro rango", !evaluateTecLab(id,sample,mismatched).passed);
                        }
                    }
                } else {
                    auto bad = state;
                    bad.scope.gnd2 = "H:2:21";
                    check("P7: no aceptar referencia en L", !checkMetric(
                        evaluateTecLab(id,bad,real),"guide.wiring"), id);
                    bad = state;
                    bad.scope.invert2 = !bad.scope.invert2;
                    check("P7: inversion erronea", !checkMetric(evaluateTecLab(id,bad,real),"guide.wiring"), id);
                    if (id == "lab7_xy_guide") {
                        bad = state;
                        std::swap(bad.comps.back().a, bad.comps.back().b);
                        check("P7B: no aceptar diodo invertido", !evaluateTecLab(id,bad,real).passed);
                        auto reversed = real;
                        for (auto& xy : reversed.xyPoints) std::swap(xy.first,xy.second);
                        check("P7B: no aceptar ejes intercambiados", !evaluateTecLab(id,state,reversed).passed);
                    }
                }
                continue;
            }
            const auto passOut = makeExpectedOutputFor(id);
            const auto evPass = evaluateTecLab(id, *stExp, passOut);
            check(("evaluateTecLab PASS: " + id).c_str(),
                  evPass.passed && evPass.totalCount > 0 && evPass.passedCount == evPass.totalCount,
                  std::to_string(evPass.passedCount) + "/" + std::to_string(evPass.totalCount));

            const auto failOut = makeOutOfToleranceOutputFor(id);
            const auto evFail = evaluateTecLab(id, *stExp, failOut);
            check(("evaluateTecLab FAIL fuera de tolerancia: " + id).c_str(),
                  !evFail.passed && evFail.passedCount < evFail.totalCount,
                  std::to_string(evFail.passedCount) + "/" + std::to_string(evFail.totalCount));
        }

        // Negative cases: non-convergent output (out.ok = false) and unknown lab ID
        auto l1 = makeTecLabBench("lab1_ohm_dci");
        if (l1) {
            auto badConv = makeExpectedOutputFor("lab1_ohm_dci");
            badConv.ok = false;
            const auto evNoConv = evaluateTecLab("lab1_ohm_dci", *l1, badConv);
            check("evaluateTecLab falla si out.ok == false",
                  !evNoConv.passed && evNoConv.passedCount == 0);
        }

        lab::LabBenchState emptySt;
        lab::LabBenchOutput emptyOut;
        emptyOut.ok = true;
        const auto evUnknown = evaluateTecLab("lab_inexistente", emptySt, emptyOut);
        check("evaluateTecLab rechaza ID desconocido con passed=false y totalCount=0",
              !evUnknown.passed && evUnknown.totalCount == 0 && !evUnknown.summary.empty());

        // Lab 9 specific: blown fuse fails evaluation even if LED metrics look normal
        auto l9 = makeTecLabBench("lab9_led_fuse_protection");
        if (l9) {
            auto l9StBlown = *l9;
            l9StBlown.comps[0].failure = "fuse_blown";
            const auto l9Out = makeExpectedOutputFor("lab9_led_fuse_protection");
            const auto evBlown = evaluateTecLab("lab9_led_fuse_protection", l9StBlown, l9Out);
            check("Lab 9: fusible F1 quemado falla comp.F1.intact", !evBlown.passed);
        }
    }

    std::printf("== 4b. Guias 8-10: guardar, abrir, resolver y evaluar sin muestras prefabricadas ==\n");
    {
        auto part = [](lab::LabBenchState& s, std::string_view id) -> lab::BenchComp& {
            for (auto& c : s.comps) if (c.id == id) return c;
            std::fprintf(stderr, "No existe la pieza %s en %s\n", std::string(id).c_str(), s.tecLabId.c_str());
            std::exit(1);
        };
        for (const auto& info : tecLabsCatalog()) {
            if (info.labNumber < 8 || info.labNumber > 10) continue;
            const auto initial = makeTecLabBench(info.id);
            if (!initial) { check("No se pudo cargar montaje", false, info.id); continue; }
            auto saved = lab::parseBenchStateJson(lab::benchStateToJson(*initial));
            if (!saved) { check("No se pudo reabrir montaje", false, info.id + ": " + saved.error()); continue; }
            auto& state = *saved;
            std::set<std::string> pins;
            bool uniqueHoles = true;
            auto occupy = [&](const std::string& ep) {
                if (ep.starts_with("H:") && !pins.insert(ep).second) uniqueHoles = false;
            };
            for (const auto& c : state.comps) { occupy(c.a); occupy(c.b); occupy(c.c); }
            for (const auto& w : state.wires) { occupy(w.a); occupy(w.b); }
            for (const auto* ep : {&state.dmm.probeR, &state.dmm.probeB, &state.scope.tip1,
                                   &state.scope.tip2, &state.scope.gnd1, &state.scope.gnd2}) occupy(*ep);
            check("Sin dos terminales en el mismo agujero", uniqueHoles, info.id);
            const auto live = lab::advanceBench(state);
            const auto ev = evaluateTecLab(info.id, state, live);
            check("Montaje real tras guardar/reabrir", state.tecLabId == info.id && live.ok && ev.passed,
                  ev.passed ? info.id : ev.summary);
            // Salida deliberadamente anterior a cada cambio: ninguna cifra vieja
            // debe validar un cable, pin, función o polaridad equivocados.
            auto fails = [&](const char* reason, const auto& edit) {
                auto altered = state;
                edit(altered);
                check(reason, !evaluateTecLab(info.id, altered, live).passed, info.id);
            };
            fails("Pin al aire", [](auto& s){ s.comps.front().pinADisconnected = true; });
            fails("Cable de entrada retirado", [](auto& s){ s.wires.erase(s.wires.begin()); });
            if (!state.dmm.probeR.empty()) {
                fails("Funcion DMM incorrecta", [](auto& s){ s.dmm.mode = "ACI"; });
                fails("Borne DMM incorrecto", [](auto& s){ s.dmm.lowJack = true; });
            }
            if (state.scope.ch1On) {
                fails("Traza desactivada", [](auto& s){ s.scope.ch2On = false; });
                fails("Retorno cruzado", [](auto& s){ s.scope.gnd2 = s.scope.tip1; });
                fails("Puntas intercambiadas", [](auto& s){ std::swap(s.scope.tip1, s.scope.tip2); });
            }
            const lab::BoardNets nets(state);
            auto node = [&](const std::string& ep) { return nets.node(ep); };
            if (info.labNumber == 8) {
                const bool b = info.id == "lab8_rc_math_b";
                const auto& sc = state.scope;
                const auto& r = part(state, "Rm");
                const auto& c = part(state, "C1");
                check("P8: nodos de ambas figuras", node(r.a) == node("GEN_OUT") && node(r.b) == node(c.a) &&
                      node(c.b) == node("GEN_GND") && node(sc.tip1) == node(r.a) &&
                      node(sc.gnd1) == node(sc.gnd2) && node(sc.gnd1) == node(b ? c.a : c.b) &&
                      node(sc.tip2) == node(b ? c.b : c.a) && sc.invert2 == b && sc.mathMode == (b ? 2 : 1), info.id);
                fails("P8: signo de Math", [](auto& s){ s.scope.mathMode = 3 - s.scope.mathMode; });
                // Inspect the metric itself: a failure of guide.wiring alone
                // must not mask a false PASS on the unchanged numeric value.
                auto checkMath = [&](const char* why, const auto& experiment, const auto& reading,
                                     bool flat=false) {
                    const auto result=evaluateTecLab(info.id, experiment, reading);
                    const auto metric=std::find_if(result.checks.begin(),result.checks.end(),
                        [](const auto& t){return t.metricId=="scope.math_vpp";});
                    check(why, !result.passed && metric!=result.checks.end() && !metric->passed &&
                          (flat ? metric->measured==0. : std::isnan(metric->measured)),info.id);
                };
                auto invalid=state;
                invalid.scope.mathMode=0;
                checkMath("P8: Math OFF no es cero",invalid,live);
                invalid=state; invalid.scope.fftOn=true;
                checkMath("P8: FFT no es amplitud temporal",invalid,live);
                invalid=state; invalid.scope.mathB=1;
                checkMath("P8: CH1 dos veces no reemplaza CH2",invalid,live);
                auto stale=live;
                stale.mathStats.vpp=stale.mathAcq.stats.vpp=99.;
                check("P8: una captura correcta manda sobre Vpp obsoleto",
                      evaluateTecLab(info.id,state,stale).passed,info.id);
                stale=live;
                stale.dc.converged=false;
                checkMath("P8: polarización DC no convergente",state,stale);
                stale=live;
                stale.tr.ok=false;
                checkMath("P8: sin transitorio válido, no puntuar el valor previo",state,stale);
                stale=live;
                stale.tr.final.converged=false;
                checkMath("P8: último paso no convergente",state,stale);
                stale=live;
                stale.ch1Acq.aliased=true;
                checkMath("P8: sin amplitud si CH1 tiene aliasing",state,stale);
                stale=live;
                stale.ch2Acq.clipped=true;
                checkMath("P8: sin amplitud si CH2 está recortado",state,stale);
                stale=live;
                stale.mathSamples.clear();
                checkMath("P8: sin muestras, no usar estadística anterior",state,stale);
                stale=live;
                if (!stale.ch1Acq.samples.empty()) stale.ch1Acq.samples.pop_back();
                checkMath("P8: CH1 incompleto invalida la traza",state,stale);
                stale=live;
                if (!stale.ch2Acq.samples.empty()) stale.ch2Acq.samples.front()+=1.;
                checkMath("P8: Math de otra captura queda fuera",state,stale);
                stale=live;
                if (!stale.mathSamples.empty()) stale.mathSamples.front()=std::nan("");
                checkMath("P8: muestra Math no finita",state,stale);
                stale=live;
                std::fill(stale.ch1Acq.samples.begin(),stale.ch1Acq.samples.end(),0.);
                std::fill(stale.ch2Acq.samples.begin(),stale.ch2Acq.samples.end(),0.);
                std::fill(stale.mathSamples.begin(),stale.mathSamples.end(),0.);
                // Deliberately leave both cached Vpp values nonzero.
                checkMath("P8: cero adquirido es 0 Vpp, no dato ausente",state,stale,true);
                // Hold the otherwise-correct number constant; the metric itself must
                // reject a different dimension, independently of guide.wiring.
                {
                    auto wrongUnit=state;
                    wrongUnit.scope.mathMode=3;
                    const auto score=evaluateTecLab(info.id,wrongUnit,live);
                    bool rejected=false;
                    for (const auto& item:score.checks)
                        if (item.metricId=="scope.math_vpp") rejected=!item.passed;
                    check("P8: un producto en V² no puntúa como Vpp",rejected,info.id);
                }
                fails("P8: inversion incorrecta", [](auto& s){ s.scope.invert2 = !s.scope.invert2; });
                fails("P8: no hay dos ciclos", [](auto& s){ s.scope.sdiv = 1e-5; });
                fails("P8: acople CC", [](auto& s){ s.scope.coupling2 = 0; });
                auto equivalent = state;
                std::swap(part(equivalent, "Rm").a, part(equivalent, "Rm").b);
                equivalent.scope.tip1 = "H:2:1";
                check("P8: invertir un resistor o reubicar la punta en la misma tira no altera la nota",
                      evaluateTecLab(info.id, equivalent, live).passed, info.id);
            } else if (info.id == "lab9_pot_resistance" || info.id == "lab9_led_fuse_protection") {
                const auto& pot = part(state, "P1");
                const auto& r3 = part(state, "R3");
                const auto& led = part(state, "LED_BLUE");
                const auto& cap = part(state, "C2");
                const auto jumperP9 = [&](const char* id, const char* a, const char* b) {
                    return std::any_of(state.wires.begin(), state.wires.end(), [&](const auto& w) {
                        return w.id == id && w.a == a && w.b == b;
                    });
                };
                check("P9 Fig. 1: 29 sockets, independent LED and V lead seats",
                      uniqueHoles && pins.size() == 29 && part(state, "R1").b == "H:1:17" &&
                      pot.a == "H:0:19" && pot.b == "H:0:17" && pot.c == "H:0:18" &&
                      cap.a == "H:3:17" && cap.b == "H:3:19" &&
                      led.a == "H:5:23" && led.b == "H:5:24" &&
                      jumperP9("W3", "H:8:11", "H:8:24") && jumperP9("W4", "H:3:24", "H:7:24") &&
                      jumperP9("W6", "H:2:17", "H:7:23") &&
                      state.dmm.probeR == "H:9:23" && state.dmm.probeB == "H:9:24" &&
                      lab::rawNetOfEndpoint(part(state, "R1").b) == "S17L" &&
                      lab::rawNetOfEndpoint(led.a) == "S23R" && lab::rawNetOfEndpoint(led.b) == "S24R" &&
                      lab::rawNetOfEndpoint("H:3:24") == "S24L" &&
                      node(state.dmm.probeR) == node(led.a) && node(state.dmm.probeB) == node(led.b), info.id);
                check("P9 Fig. 1: R3 al cursor, LED y C2 a la salida de R1",
                      node(pot.a) == node("PSU_NEG") && node(pot.a) == node(r3.b) && node(pot.c) == node(r3.a) &&
                      node(pot.b) == node(part(state, "R1").b) && node(led.a) == node(pot.b) &&
                      node(led.b) == node(pot.a) && node(cap.a) == node(led.a) && node(cap.b) == node(led.b), info.id);
                fails("P9: R3 movido a salida", [&](auto& s){ part(s, "R3").a = part(s, "P1").b; });
                fails("P9: S1 en posicion incorrecta", [&](auto& s){ auto& sw = part(s, "S1"); sw.param2 = 1.0 - sw.param2; });
                if (info.id == "lab9_pot_resistance") {
                    // Tabla 2 calculada independientemente de la funcion de la rubrica.
                    constexpr double oracle[] = {1000, 950, 866.666667, 775, 680, 583.333333,
                                                 485.714286, 387.5, 288.888889, 190, 90.909091};
                    for (int i = 0; i <= 10; ++i) {
                        part(state, "P1").potPos = double(i) / 10.0;
                        const auto out = lab::solveBench(state);
                        const auto graded = evaluateTecLab(info.id, state, out);
                        check("P9 tabla 2: DMM real y oraculo independiente",
                              out.ok && !out.dmmMain.overload && std::fabs(out.dmmMain.value - oracle[i]) < 0.12 &&
                              graded.passed, std::to_string(i*10) + "% " + std::to_string(out.dmmMain.value) + " ohm");
                    }
                } else {
                    auto hot = state;
                    part(hot, "P1").potPos = 0.5;
                    auto overload = lab::solveBench(hot);
                    check("P9: 50 % supera los 10 mW del modelo corregido",
                          overload.ok && !evaluateTecLab(info.id, hot, overload).passed);
                    fails("P9: subir la placa nominal no permite aprobar", [&](auto& s){ part(s, "LED_BLUE").ratedPowerW = 1.0; });
                    auto missing = live;
                    std::erase_if(missing.compDiags, [](const auto& d){ return d.id == "F1"; });
                    check("P9: sin diagnostico no se declara fusible sano", !evaluateTecLab(info.id, state, missing).passed);
                }
            } else if (info.labNumber == 9) {
                const bool diode = info.id == "lab9_scope_diode_xy";
                const auto& p = part(state, "R2");
                const auto& sc = state.scope;
                check("P9 Fig. 2: 19 sockets, wiper and returns clear of R2",
                      uniqueHoles && pins.size()==19 && part(state, "R3").a=="H:1:8" &&
                      p.a=="H:8:10" && p.b=="H:8:8" && p.c=="H:8:9" &&
                      sc.tip1==(diode ? "H:7:9" : "H:2:8") && sc.tip2==(diode ? "H:2:20" : "H:7:9") &&
                      sc.gnd1=="H:0:14" && sc.gnd2=="H:4:14" &&
                      (diode ? part(state,"D2").b=="H:5:10" :
                       std::any_of(state.wires.begin(),state.wires.end(),[](const auto& w) {
                           return w.id=="W5" && w.a=="H:8:20" && w.b=="H:5:10";
                       })), info.id);
                check("P9 Fig. 2: referencia en el centro y puntas segun figura",
                      p.nominal == 10000 && node(sc.gnd1) == node(part(state, "R3").b) &&
                      node(sc.gnd1) == node(part(state, "R1").a) && node(sc.gnd1) == node(sc.gnd2) &&
                      node(sc.tip1) == node(diode ? p.c : "GEN_OUT") &&
                      node(sc.tip2) == node(diode ? "GEN_GND" : p.c), info.id);
                if (diode) {
                    const auto& d = part(state, "D2");
                    check("P9 Fig. 2b: anodo abajo, catodo al potenciometro y XY real",
                          node(d.a) == node("GEN_GND") && node(d.b) == node(p.a) && d.subtype == "1N4001G" &&
                          sc.xyMode && sc.invert2 && !live.xyPoints.empty());
                    fails("P9 Fig. 2b: D2 invertido", [&](auto& s){ auto& x = part(s, "D2"); std::swap(x.a, x.b); });
                } else {
                    for (double pos : {0., .5, 1.}) {
                        part(state, "R2").potPos = pos;
                        const auto out = lab::solveBench(state);
                        check("P9 Fig. 2a: barrido de cursor", evaluateTecLab(info.id, state, out).passed,
                              std::to_string(pos) + ": " + std::to_string(out.ch2Acq.stats.vpp) + " Vpp");
                    }
                }
            } else {
                const auto& c = part(state, "C_FLT");
                const auto& rl = part(state, "RL");
                const auto& d1 = part(state, "D1");
                const auto& d2 = part(state, "D2");
                const auto& d3 = part(state, "D3");
                const auto& d4 = part(state, "D4");
                check("P10: las ocho conexiones del puente y ambas cargas",
                      node(d1.a) == node("GEN_OUT") && node(d2.a) == node("GEN_GND") &&
                      node(d1.b) == node(c.a) && node(d2.b) == node(c.a) &&
                      node(d3.a) == node(c.b) && node(d4.a) == node(c.b) &&
                      node(d3.b) == node(d1.a) && node(d4.b) == node(d2.a) &&
                      node(rl.a) == node(c.a) && node(rl.b) == node(c.b) && rl.ratedPowerW == 0.5 &&
                      rl.nominal == (info.id == "lab10_bridge_rectifier" ? 1000.0 : 5000.0), info.id);
                if (info.id == "lab10_bridge_rectifier") {
                    // CH1 is the 60 Hz source, CH2 the filtered full-wave output.
                    // An edge-delay estimate is not a sinusoidal transfer phase.
                    const auto scopeOk = [](const auto& out, bool clip1) {
                        return out.ok && out.tr.ok && out.ch1Connected && out.ch2Connected &&
                               !out.ch1Acq.aliased && !out.ch2Acq.aliased &&
                               out.ch1Acq.clipped == clip1 && !out.ch2Acq.clipped &&
                               out.ch1Acq.stats.vpp > 0. && out.ch2Acq.stats.mean > 0. &&
                               !out.phaseValid;
                    };
                    check("P10 nominal 5 V/div: sin recorte ni fase senoidal",
                          state.scope.vdiv1 == 5. && state.scope.vdiv2 == 2. &&
                          state.scope.sdiv == .005 && scopeOk(live, false), info.id);
                    auto scaled = state;
                    scaled.scope.vdiv1 = 2.;
                    const auto stress = lab::advanceBench(scaled);
                    check("P10 estres 2 V/div: recorte solo en CH1, fase invalida",
                          scopeOk(stress, true) && stress.ch1Acq.stats.vpp < live.ch1Acq.stats.vpp, info.id);
                    scaled.scope.vdiv1 = 5.;
                    check("P10 retorno 5 V/div: no conserva recorte",
                          scopeOk(lab::advanceBench(scaled), false), info.id);
                }
                for (auto id : {"D1", "D2", "D3", "D4", "C_FLT"}) {
                    fails(("P10: polaridad de " + std::string(id)).c_str(), [&](auto& s){
                        auto& x = part(s, id); std::swap(x.a, x.b);
                    });
                }
            }
        }
    }

    std::printf("== 5. Integracion Proyecto 1 con solveLm3914DcOperatingPoint ==\n");
    {
        auto p1 = makeTecLabBench("proyecto1_lm3914");
        check("Proyecto 1 bench creado correctamente", p1.has_value());
        if (p1) {
            // Direct cross-check against solveLm3914DcOperatingPoint
            Lm3914Config directCfg = kDefaultConfig;
            directCfg.scaleMode = ScaleMode::Project10V;
            directCfg.displayMode = DisplayMode::Bar;
            directCfg.supplyVoltage = 12.0;
            directCfg.inputVoltage = 5.5;
            directCfg.r1Ohms = 1210.0;
            directCfg.r2Ohms = 8470.0;
            directCfg.capacitorMicrofarads = 10.0;
            directCfg.inputSeriesResistanceOhms = 39000.0;
            auto directRes = solveLm3914DcOperatingPoint(directCfg);
            check("solveLm3914DcOperatingPoint directo para Proyecto 1 resuelve 5 LEDs, 10 Vref",
                  directRes && directRes->litCount == 5 &&
                  std::fabs(directRes->referenceVoltage - 10.0) < 1e-6 &&
                  directRes->supplyValid && directRes->power.thermalSafe);

            const auto nomOut = makeExpectedOutputFor("proyecto1_lm3914");
            const auto evNom = evaluateTecLab("proyecto1_lm3914", *p1, nomOut);
            check("evaluateTecLab('proyecto1_lm3914') coincide 5/5 con modelo LM3914",
                  evNom.passed && evNom.passedCount == 5 && evNom.totalCount == 5 &&
                  evNom.summary.find("LEDs=5/10") != std::string::npos);

            constexpr auto project = "proyecto1_lm3914";
            auto component = [](lab::LabBenchState& state, std::string_view id) -> lab::BenchComp& {
                return *std::ranges::find_if(state.comps, [&](const auto& c){ return c.id == id; });
            };
            auto rejected = [&](const auto& state, const auto& output) {
                const auto ev = evaluateTecLab(project, state, output);
                return !ev.passed && ev.passedCount == 0 && ev.totalCount == 5 &&
                       std::ranges::all_of(ev.checks, [](const auto& c){return !std::isfinite(c.measured);});
            };
            auto measured = [](const auto& ev, std::string_view id, double expected) {
                return std::ranges::any_of(ev.checks, [&](const auto& c) {
                    return c.metricId == id && std::abs(c.measured - expected) < .001;
                });
            };

            // Reutilizar expresamente una captura nominal contra montajes rotos.
            for (std::size_t k = 0; k < p1->comps.size(); ++k) {
                auto bad = *p1;
                bad.comps.erase(bad.comps.begin() + k);
                check(("LM3914: falta " + p1->comps[k].id).c_str(), rejected(bad, nomOut));
            }
            for (std::size_t k = 0; k < p1->wires.size(); ++k) {
                auto bad = *p1;
                bad.wires.erase(bad.wires.begin() + k);
                check(("LM3914: falta " + p1->wires[k].id).c_str(), rejected(bad, nomOut));
            }
            auto stale = [&](const char* message, auto mutate) {
                auto bad = *p1;
                mutate(bad);
                check(message, rejected(bad, nomOut));
            };
            stale("LM3914: retorno CH2 abierto", [](auto& s){ s.wires[3].b = "H:5:32"; });
            stale("LM3914: protección puenteada", [](auto& s){ s.wires.push_back({"X","H:2:6","H:3:11"}); });
            stale("LM3914: contacto ocupado", [](auto& s){ s.wires[0].b = "H:1:1"; });
            stale("LM3914: pad inválido no equivale a H:0:1", [](auto& s){ s.wires[0].b = "H:x:1"; });
            stale("LM3914: REF_ADJ suelto", [&](auto& s){ component(s,"U1").e = "H:2:22"; });
            stale("LM3914: CP invertido", [&](auto& s){
                auto& cp = component(s,"C_DEC"); std::swap(cp.a, cp.b);
            });
            stale("LM3914: resistencia levantada", [&](auto& s){ component(s,"R1").lifted = "a"; });
            stale("LM3914: GDM ajeno", [](auto& s){ s.dmm.probeR = "H:3:1"; });
            stale("LM3914: GDM retenido", [](auto& s){ s.dmm.hold = true; });
            stale("LM3914: CH1 apagado", [](auto& s){ s.psu.ch1On = false; });
            stale("LM3914: CH2 sin recalcular", [](auto& s){ s.psu.ch2Voltage = 2.5; });
            auto underpowered = *p1;
            underpowered.psu.ilimit = .02;
            check("LM3914: los cinco LED no caben en 20 mA",
                  rejected(underpowered, lab::solveBench(underpowered)));
            auto absent = nomOut;
            absent.dc.ok = false;
            check("LM3914: sin DC no vale consigna", rejected(*p1, absent));
            const lab::BoardNets nets(*p1);
            const auto& chip = component(*p1,"U1");
            for (const auto& ep : {chip.a,chip.b,chip.c,std::string("PSU_CH2_POS")}) {
                absent = nomOut;
                absent.dc.nodeV.erase(nets.node(ep));
                check(("LM3914: nodo DC ausente " + ep).c_str(), rejected(*p1, absent));
            }
            absent = nomOut;
            absent.dc.nodeV[nets.node(chip.a)] = 5.5;
            check("LM3914: no confundir CH2 con SIG cargado", rejected(*p1, absent));
            auto touching = *p1;
            touching.dmm.probeR = component(touching, "R_PROT").a;
            touching.dmm.probeB = component(touching, "U1").b;
            check("LM3914: una punta puede medir sobre la patilla expuesta",
                  evaluateTecLab(project, touching, lab::solveBench(touching)).passed);
            auto alternate = *p1;
            auto& r1 = component(alternate,"R1");
            std::swap(r1.a,r1.b); r1.id = r1.tag = "R81";
            check("LM3914: acepta resistor invertido y renombrado por redes",
                  evaluateTecLab(project, alternate, lab::solveBench(alternate)).passed);
            component(alternate,"R2").actual = 6050.;
            const auto mismatch = evaluateTecLab(project, alternate, lab::solveBench(alternate));
            check("LM3914: R2 real no se recalibra a 10 V",
                  !mismatch.passed && measured(mismatch, "lm3914.vref_v", 7.5));

            // El conmutador del panel sustituye CH1, no lo pone en paralelo con BATT1.
            auto portable = *p1;
            portable.psu.ch1On = false;
            portable.wires.erase(portable.wires.begin(), portable.wires.begin() + 2);
            auto& battery = portable.comps.emplace_back();
            battery.id = battery.tag = "BATT1"; battery.kind = "BATTERY";
            battery.a = "H:0:1"; battery.b = "H:0:31";
            battery.nominal = battery.actual = 12.; battery.param2 = .25; battery.ratingA = 2.;
            const auto portableOut = lab::solveBench(portable);
            check("LM3914: BATT1 medida sin CH1", evaluateTecLab(project, portable, portableOut).passed &&
                  !portableOut.psuCh1Connected && rejected(portable, nomOut));
            portable.wires.push_back({"CH1","PSU_POS","H:3:1"});
            check("LM3914: CH1 y batería no van en paralelo", rejected(portable, portableOut));
            portable.wires.pop_back();
            std::swap(battery.a, battery.b);
            check("LM3914: batería invertida con captura vieja", rejected(portable, portableOut));
            std::swap(battery.a, battery.b);
            battery.nominal = battery.actual = 9.;
            const auto low = evaluateTecLab(project, portable, lab::solveBench(portable));
            check("LM3914: 9 V insuficientes, no simular LEDs desde CH1",
                  !low.passed && measured(low, "lm3914.supply_valid", 0.) &&
                  !measured(low, "lm3914.lit_count", 5.) && rejected(portable, portableOut));

            // Con 39 kΩ y la carga de 10 MΩ, 10.0 V en CH2 aún no dan 10 V en SIG.
            auto hot = *p1;
            hot.psu.voltage = 20.;
            hot.psu.ch2Voltage = 10.5;
            const auto evHot = evaluateTecLab(project, hot, lab::solveBench(hot));
            bool thermalCheckFailed = false;
            for (const auto& c : evHot.checks) {
                if (c.metricId == "lm3914.thermal_safe" && !c.passed && c.measured == 0.0) {
                    thermalCheckFailed = true;
                }
            }
            check("Proyecto 1 detecta sobrecarga termica PDIP-18 (V+=20V, 10 LEDs Barra)",
                  !evHot.passed && thermalCheckFailed);
        }
    }

    std::printf("== 6. Serializacion JSON RFC 8259 (catalogo y evaluaciones) ==\n");
    {
        const std::string catJson = tecLabsCatalogToJson();
        StrictJsonValidator catVal(catJson);
        const bool catValid = catVal.validate();
        bool allIdsInJson = true;
        for (const auto& id : kExpectedIds) {
            if (catJson.find("\"" + id + "\"") == std::string::npos) allIdsInJson = false;
        }
        check("tecLabsCatalogToJson produce JSON RFC 8259 valido con todos los IDs",
              catValid && allIdsInJson &&
              catJson.find("\"count\":" + std::to_string(tecLabsCatalog().size()) + ",") != std::string::npos &&
              catJson.find("\"procedureSteps\"") != std::string::npos &&
              catJson.find("\"targets\"") != std::string::npos,
              catValid ? ("bytes=" + std::to_string(catJson.size()))
                       : ("errorPos=" + std::to_string(catVal.errorPos())));

        auto p1 = makeTecLabBench("proyecto1_lm3914");
        if (p1) {
            const auto evPass = evaluateTecLab("proyecto1_lm3914", *p1, makeExpectedOutputFor("proyecto1_lm3914"));
            const std::string evPassJson = tecLabEvaluationToJson(evPass);
            StrictJsonValidator evPassVal(evPassJson);
            check("tecLabEvaluationToJson (PASS) produce JSON RFC 8259 valido",
                  evPassVal.validate() &&
                  evPassJson.find("\"passed\":true") != std::string::npos &&
                  evPassJson.find("\"checks\"") != std::string::npos);

            // Evaluation with NaN (non-convergent / missing metrics) must emit null in JSON
            lab::LabBenchOutput noConvOut;
            noConvOut.ok = false;
            const auto evNaN = evaluateTecLab("proyecto1_lm3914", *p1, noConvOut);
            const std::string evNaNJson = tecLabEvaluationToJson(evNaN);
            StrictJsonValidator evNaNVal(evNaNJson);
            check("tecLabEvaluationToJson serializa NaN como null y mantiene JSON RFC 8259 valido",
                  evNaNVal.validate() &&
                  evNaNJson.find("\"passed\":false") != std::string::npos &&
                  evNaNJson.find("\"measured\":null") != std::string::npos);
        }
    }

    std::printf("\nResumen tec_labs_catalog_tests: %d passed, %d failed (total %d)\n",
                gPass, gFail, gPass + gFail);
    return gFail == 0 ? 0 : 1;
}
