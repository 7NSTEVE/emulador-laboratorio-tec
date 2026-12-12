// tec_labs_catalog_tests — pruebas unitarias, de topología de protoboard,
// evaluación de rúbricas (éxito/fallo), integración LM3914 y JSON RFC 8259
// para los 10 laboratorios TEC EL-2110 + Proyecto 1.

#include "electronics/tec_labs_catalog.h"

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

lab::LabBenchOutput makeExpectedOutputFor(const std::string& labId) {
    lab::LabBenchOutput out;
    out.ok = true;

    if (labId == "lab1_ohm_dci") {
        out.psuConnected = out.psuCh1Connected = true;
        out.psuVout = 5.9986;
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
        out.psuVout = 10.0;
        out.compDiags.push_back(mkDiag("R1", 10.0, 10.0 / 1000.0));
        out.compDiags.push_back(mkDiag("R2", 10.0, 10.0 / 2200.0));
        out.compDiags.push_back(mkDiag("R3", 10.0, 10.0 / 5000.0));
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
        out.ch1Acq.stats.vpp = 9.858;
        out.ch1Acq.stats.freq = 10000.0;
        out.ch2Acq.stats.vpp = 8.347;
        out.phaseValid = true;
        out.phase21Deg = -32.14;
        out.mathStats.vpp = 5.245;
    } else if (labId == "lab9_led_fuse_protection") {
        out.psuConnected = out.psuCh1Connected = true;
        out.psuVout = 12.0;
        out.compDiags.push_back(mkDiag("F1", 0.0005, 0.01));
        out.compDiags.push_back(mkDiag("LED_BLUE", 2.77, 0.00050)); // 1.385 mW < 10 mW
    } else if (labId == "lab10_bridge_rectifier") {
        out.ch1Connected = true;
        out.ch2Connected = true;
        out.ch1Acq.stats.freq = 60.0;
        out.ch2Acq.stats.mean = 7.05;
        out.ch2Acq.stats.vpp = 0.06;
        out.dmmConnected = true;
        out.dmmMain.value = 7.05;
    } else if (labId == "proyecto1_lm3914") {
        out.psuConnected = out.psuCh1Connected = out.psuCh2Connected = true;
        out.psuVout = 12.0;
        out.psuCh2Vout = 5.5;
        out.dmmConnected = true;
        out.dmmMain.value = 5.5;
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
    } else if (labId == "lab8_rc_math") {
        out.phase21Deg = -60.0; // wrong phase
        out.mathStats.vpp = 2.0; // wrong math Vpp
    } else if (labId == "lab9_led_fuse_protection") {
        out.compDiags[1] = mkDiag("LED_BLUE", 3.0, 0.005, true); // 15 mW > 10 mW rating!
    } else if (labId == "lab10_bridge_rectifier") {
        out.ch2Acq.stats.mean = 4.0; // half-wave/collapsed DC
        out.ch2Acq.stats.vpp = 2.5;  // excessive ripple > 0.30 Vpp
    } else if (labId == "proyecto1_lm3914") {
        out.psuVout = 8.0; // below 11.5 V minimum supply
        out.dmmMain.value = 2.5; // only 2 LEDs lit instead of 5
    }
    return out;
}

} // namespace

int main() {
    std::printf("CXX_MODE __cplusplus=%ld __cpp_lib_expected=%ld",
                long(__cplusplus), long(__cpp_lib_expected));
#ifdef _MSVC_LANG
    std::printf(" _MSVC_LANG=%ld _MSC_VER=%d", long(_MSVC_LANG), int(_MSC_VER));
#endif
    std::printf("\n");

    const std::array<std::string, 14> kExpectedIds = {
        "lab1_ohm_dci",
        "lab2_resistors_loading",
        "lab3_kvl_kcl_series",
        "lab3_kcl_parallel",
        "lab3_fault_ammeter",
        "lab4_wheatstone",
        "lab4_superposition",
        "lab5_ac_kvl_kcl",
        "lab6_scope_dc_ac_tr",
        "lab7_xy_diode",
        "lab8_rc_math",
        "lab9_led_fuse_protection",
        "lab10_bridge_rectifier",
        "proyecto1_lm3914"
    };

    std::printf("== 1. Catalogo completo (14 practicas, Labs 1..10 + Proyecto 1) ==\n");
    {
        const auto& catalog = tecLabsCatalog();
        check("catalogo contiene al menos 14 practicas", catalog.size() >= 14,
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

        bool all14Present = true;
        for (const auto& id : kExpectedIds) {
            if (!findTecLab(id).has_value()) {
                all14Present = false;
            }
        }
        check("todos los 14 IDs obligatorios existen en findTecLab", all14Present);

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
        // Lab 1 exact endpoints
        auto l1 = makeTecLabBench("lab1_ohm_dci");
        check("Lab 1: PSU 6V, R1=220 Ohm H:4:6->H:4:11, DMM DCI lowJack H:1:1->H:1:6",
              l1 && l1->psu.on && std::fabs(l1->psu.voltage - 6.0) < 1e-9 &&
              l1->dmm.mode == "DCI" && l1->dmm.lowJack &&
              l1->dmm.probeR == "H:1:1" && l1->dmm.probeB == "H:1:6" &&
              l1->comps[0].id == "R1" && l1->comps[0].a == "H:4:6" && l1->comps[0].b == "H:4:11");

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

        // Lab 7 XY diode isolation
        auto l7 = makeTecLabBench("lab7_xy_diode");
        check("Lab 7B: 100 Hz 20 Vpp, 1N4148 + 1k, xyMode=true, invert2=true, earthIsolated=true",
              l7 && l7->gen.on && std::fabs(l7->gen.freq - 100.0) < 1e-9 &&
              std::fabs(l7->gen.vpp - 20.0) < 1e-9 &&
              l7->scope.xyMode && l7->scope.invert2 && l7->scope.earthIsolated);

        // Lab 8 RC 10 kHz Math
        auto l8 = makeTecLabBench("lab8_rc_math");
        check("Lab 8: 10 kHz 10 Vpp, Rm=1k C1=10nF, sondas 10x, mathMode=1, sdiv=20us",
              l8 && l8->gen.on && std::fabs(l8->gen.freq - 10000.0) < 1e-9 &&
              l8->scope.probe1 == "10x" && l8->scope.probe2 == "10x" &&
              l8->scope.mathMode == 1 && std::fabs(l8->scope.sdiv - 20e-6) < 1e-12);

        // Lab 9 fuse, switch, 3-terminal POT, 10 mW blue LED
        auto l9 = makeTecLabBench("lab9_led_fuse_protection");
        bool hasF1 = false, hasS1 = false, hasP1 = false, hasLed = false;
        if (l9) {
            for (const auto& c : l9->comps) {
                if (c.id == "F1" && c.kind == "FUSE" && std::fabs(c.ratingA - 1.0) < 1e-9) hasF1 = true;
                if (c.id == "S1" && c.kind == "SW" && c.param2 >= 0.5) hasS1 = true;
                if (c.id == "P1" && c.kind == "POT" && !c.c.empty() && std::fabs(c.potPos - 0.5) < 1e-9) hasP1 = true;
                if (c.id == "LED_BLUE" && c.kind == "LED" && c.ledHex == "#2979FF" &&
                    std::fabs(c.ratedPowerW - 0.010) < 1e-9 && std::fabs(c.ratingA - 0.020) < 1e-9) hasLed = true;
            }
        }
        check("Lab 9: F1(1A), S1(cerrado), P1(3-term potPos=0.5), LED_BLUE(#2979FF, 10mW)",
              hasF1 && hasS1 && hasP1 && hasLed);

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

            // Thermal overload test via LM3914 model: V+=20 V, Vin=10 V -> 10 LEDs Bar -> thermalSafe=false
            auto hotOut = nomOut;
            hotOut.psuVout = 20.0;
            hotOut.psuCh2Vout = 10.0;
            hotOut.dmmMain.value = 10.0;
            const auto evHot = evaluateTecLab("proyecto1_lm3914", *p1, hotOut);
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
        check("tecLabsCatalogToJson produce JSON RFC 8259 valido con los 14 IDs",
              catValid && allIdsInJson &&
              catJson.find("\"count\":14") != std::string::npos &&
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
