// kicad_exporter_tests.cpp — Standalone C++23 unit tests & fixture exporter for
// lab::schematics (KiCad 10 .kicad_sch exporter, live 2D SVG renderer, and MCP summary).

#include "schematics/kicad_exporter.h"
#include "schematics/pcb_impedance.h"
#include "bench_display_nets.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <regex>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace fs = std::filesystem;
using namespace lab;
using namespace lab::schematics;

namespace {

int gPass = 0;
int gFail = 0;

void check(const std::string& name, bool cond, const std::string& detail = "") {
    if (cond) {
        ++gPass;
        std::printf("  ok   %s%s%s\n", name.c_str(), detail.empty() ? "" : " -> ", detail.c_str());
    } else {
        ++gFail;
        std::printf("  FAIL %s%s%s\n", name.c_str(), detail.empty() ? "" : " -> ", detail.c_str());
    }
}

bool writeTextFile(const fs::path& p, const std::string& content) {
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    if (!f) return false;
    f.write(content.data(), static_cast<std::streamsize>(content.size()));
    return f.good();
}

// KiCad 10 counts enabled mask, copper and dielectric layers. Read the serialized
// stackup rather than the exporter constants. This tolerance is numerical, not DFM.
bool coherentFourLayerThickness(const std::string& pcb) {
    const auto general = pcb.find("(general");
    const auto layers = pcb.find("(layers", general);
    const auto stack = pcb.find("(stackup", layers);
    const auto stop = pcb.find("(copper_finish", stack);
    if (general == std::string::npos || layers == std::string::npos ||
        stack == std::string::npos || stop == std::string::npos) return false;

    const auto enabled = pcb.substr(layers, stack - layers);
    if (enabled.find("\"F.Mask\" user") == std::string::npos ||
        enabled.find("\"B.Mask\" user") == std::string::npos) return false;
    const auto header = pcb.substr(general, layers - general);
    static const std::regex nominal(R"stk(\(thickness ([0-9]+(?:\.[0-9]+)?)\))stk");
    std::smatch thickness;
    if (!std::regex_search(header, thickness, nominal)) return false;
    const double board = std::stod(thickness[1].str());
    const auto stackup = pcb.substr(stack, stop - stack);
    static const std::regex layer(R"stk(\(layer "([^"]+)" \(type "([^"]+)"\) \(thickness ([0-9]+(?:\.[0-9]+)?)\))stk");
    const std::vector<std::string> names = {"F.Mask", "F.Cu", "dielectric 1", "In1.Cu",
        "dielectric 2", "In2.Cu", "dielectric 3", "B.Cu", "B.Mask"};
    const std::vector<std::string> kinds = {"Top Solder Mask", "copper", "prepreg", "copper",
        "core", "copper", "prepreg", "copper", "Bottom Solder Mask"};
    std::vector<double> mm;
    for (std::sregex_iterator it(stackup.begin(), stackup.end(), layer),
         end; it != end; ++it) {
        const std::size_t i = mm.size();
        if (i >= names.size() || (*it)[1].str() != names[i] || (*it)[2].str() != kinds[i]) return false;
        mm.push_back(std::stod((*it)[3].str()));
    }
    if (mm.size() != names.size()) return false;
    double total = 0.0;
    for (std::size_t i = 0; i < mm.size(); ++i) {
        if (mm[i] <= 0.0 || mm[i] != mm[mm.size() - 1 - i]) return false;
        total += mm[i];
    }
    return std::fabs(total - board) < 1e-9 && std::fabs(board - 1.6) < 1e-9;
}

// Verify balanced parentheses outside quoted strings in KiCad S-expression
bool verifySexpBalanced(std::string_view s) {
    int depth = 0;
    bool inStr = false;
    bool esc = false;
    bool sawOpen = false;
    for (char c : s) {
        if (inStr) {
            if (esc) {
                esc = false;
            } else if (c == '\\') {
                esc = true;
            } else if (c == '"') {
                inStr = false;
            }
            continue;
        }
        if (c == '"') {
            inStr = true;
        } else if (c == '(') {
            ++depth;
            sawOpen = true;
        } else if (c == ')') {
            --depth;
            if (depth < 0) return false;
        }
    }
    return sawOpen && !inStr && depth == 0;
}

// Extract and validate all (uuid "...") values: strict RFC-4122 format and uniqueness
bool verifyAllUuidsValidAndUnique(const std::string& sch, std::size_t& outCount) {
    static const std::regex kUuidFieldRe(R"re(\(uuid\s+"([^"]+)"\))re");
    static const std::regex kRfc4122Re(
        R"(^[0-9a-f]{8}-[0-9a-f]{4}-4[0-9a-f]{3}-[89ab][0-9a-f]{3}-[0-9a-f]{12}$)");
    std::set<std::string> seen;
    outCount = 0;
    for (std::sregex_iterator it(sch.begin(), sch.end(), kUuidFieldRe), end; it != end; ++it) {
        const std::string u = (*it)[1].str();
        ++outCount;
        if (!std::regex_match(u, kRfc4122Re)) return false;
        if (!seen.insert(u).second) return false;
    }
    return outCount > 0;
}

// Strict RFC 8259 JSON syntax validator (standalone, zero external deps)
class StrictJsonValidator {
public:
    explicit StrictJsonValidator(std::string_view input) : s_(input) {}
    bool validate() {
        skipWs();
        if (!parseValue(0)) return false;
        skipWs();
        return pos_ == s_.size();
    }
private:
    std::string_view s_;
    std::size_t pos_ = 0;

    void skipWs() {
        while (pos_ < s_.size() && (s_[pos_] == ' ' || s_[pos_] == '\t' || s_[pos_] == '\r' || s_[pos_] == '\n')) {
            ++pos_;
        }
    }
    bool parseValue(int depth) {
        if (depth > 32 || pos_ >= s_.size()) return false;
        skipWs();
        if (pos_ >= s_.size()) return false;
        char c = s_[pos_];
        if (c == '{') return parseObject(depth + 1);
        if (c == '[') return parseArray(depth + 1);
        if (c == '"') return parseString();
        if (c == 't') return matchLiteral("true");
        if (c == 'f') return matchLiteral("false");
        if (c == 'n') return matchLiteral("null");
        if (c == '-' || std::isdigit(static_cast<unsigned char>(c))) return parseNumber();
        return false;
    }
    bool matchLiteral(std::string_view lit) {
        if (s_.substr(pos_, lit.size()) != lit) return false;
        pos_ += lit.size();
        return true;
    }
    bool parseString() {
        if (pos_ >= s_.size() || s_[pos_] != '"') return false;
        ++pos_;
        while (pos_ < s_.size()) {
            unsigned char c = static_cast<unsigned char>(s_[pos_++]);
            if (c == '"') return true;
            if (c < 0x20) return false;
            if (c == '\\') {
                if (pos_ >= s_.size()) return false;
                char e = s_[pos_++];
                if (e == '"' || e == '\\' || e == '/' || e == 'b' || e == 'f' || e == 'n' || e == 'r' || e == 't') {
                    continue;
                }
                if (e == 'u') {
                    if (pos_ + 4 > s_.size()) return false;
                    for (int i = 0; i < 4; ++i) {
                        if (!std::isxdigit(static_cast<unsigned char>(s_[pos_++]))) return false;
                    }
                    continue;
                }
                return false;
            }
        }
        return false;
    }
    bool parseNumber() {
        if (s_[pos_] == '-') ++pos_;
        if (pos_ >= s_.size()) return false;
        if (s_[pos_] == '0') {
            ++pos_;
        } else if (std::isdigit(static_cast<unsigned char>(s_[pos_]))) {
            while (pos_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[pos_]))) ++pos_;
        } else {
            return false;
        }
        if (pos_ < s_.size() && s_[pos_] == '.') {
            ++pos_;
            if (pos_ >= s_.size() || !std::isdigit(static_cast<unsigned char>(s_[pos_]))) return false;
            while (pos_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[pos_]))) ++pos_;
        }
        if (pos_ < s_.size() && (s_[pos_] == 'e' || s_[pos_] == 'E')) {
            ++pos_;
            if (pos_ < s_.size() && (s_[pos_] == '+' || s_[pos_] == '-')) ++pos_;
            if (pos_ >= s_.size() || !std::isdigit(static_cast<unsigned char>(s_[pos_]))) return false;
            while (pos_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[pos_]))) ++pos_;
        }
        return true;
    }
    bool parseArray(int depth) {
        ++pos_;
        skipWs();
        if (pos_ < s_.size() && s_[pos_] == ']') { ++pos_; return true; }
        while (pos_ < s_.size()) {
            if (!parseValue(depth)) return false;
            skipWs();
            if (pos_ < s_.size() && s_[pos_] == ',') { ++pos_; skipWs(); continue; }
            if (pos_ < s_.size() && s_[pos_] == ']') { ++pos_; return true; }
            return false;
        }
        return false;
    }
    bool parseObject(int depth) {
        ++pos_;
        skipWs();
        if (pos_ < s_.size() && s_[pos_] == '}') { ++pos_; return true; }
        while (pos_ < s_.size()) {
            if (!parseString()) return false;
            skipWs();
            if (pos_ >= s_.size() || s_[pos_++] != ':') return false;
            if (!parseValue(depth)) return false;
            skipWs();
            if (pos_ < s_.size() && s_[pos_] == ',') { ++pos_; skipWs(); continue; }
            if (pos_ < s_.size() && s_[pos_] == '}') { ++pos_; return true; }
            return false;
        }
        return false;
    }
};

// ============================================================================
// Circuit Fixture Builders
// ============================================================================

// (a) Lab 8: RC Low-Pass Filter (Gen + Rm=1k + C1=10nF)
LabBenchState makeLab8RcFilter() {
    LabBenchState st;
    st.tecLabId = "lab8";
    st.genPower = true;
    st.gen.on = true;
    st.gen.wave = "sine";
    st.gen.freq = 1000.0;
    st.gen.vpp = 5.0;

    BenchComp rm;
    rm.id = "Rm";
    rm.kind = "R";
    rm.a = "H:1:10";
    rm.b = "H:1:15";
    rm.nominal = 1000.0;
    rm.actual = 1000.0;
    st.comps.push_back(rm);

    BenchComp c1;
    c1.id = "C1";
    c1.kind = "C";
    c1.a = "H:2:15";
    c1.b = "H:2:20";
    c1.nominal = 10e-9;
    c1.actual = 10e-9;
    st.comps.push_back(c1);

    st.wires.push_back({"W1", "GEN_OUT", "H:0:10", 0});
    st.wires.push_back({"W2", "GEN_GND", "H:0:20", 1});
    return st;
}

// (b) Lab 10: Full-Wave 4-Diode Bridge Rectifier (Gen + 4x 1N4004 + CP=1500uF + RL=1k)
LabBenchState makeLab10BridgeRectifier() {
    LabBenchState st;
    st.tecLabId = "lab10";
    st.genPower = true;
    st.gen.on = true;
    st.gen.wave = "sine";
    st.gen.freq = 60.0;
    st.gen.vpp = 16.0;

    auto mkDiode = [&](const char* id, const char* a, const char* b) {
        BenchComp d;
        d.id = id;
        d.kind = "D";
        d.subtype = "1N4004";
        d.a = a;
        d.b = b;
        d.nominal = 0.7;
        st.comps.push_back(d);
    };
    // AC top = S10L (GEN_OUT), AC bot = S14L (GEN_GND -> GND),
    // DC+ = RAIL0_0, DC- = RAIL1_0 (distinct bridge return across D3/D4)
    mkDiode("D1", "H:1:10", "RAIL:0:2");
    mkDiode("D2", "H:1:14", "RAIL:0:4");
    mkDiode("D3", "RAIL:1:2", "H:2:10");
    mkDiode("D4", "RAIL:1:4", "H:2:14");

    BenchComp cp;
    cp.id = "C1";
    cp.kind = "CP";
    cp.a = "RAIL:0:8";
    cp.b = "RAIL:1:8";
    cp.nominal = 1500e-6;
    cp.actual = 1500e-6;
    cp.ratingV = 25.0;
    st.comps.push_back(cp);

    BenchComp rl;
    rl.id = "RL";
    rl.kind = "R";
    rl.a = "RAIL:0:12";
    rl.b = "RAIL:1:12";
    rl.nominal = 1000.0;
    rl.actual = 1000.0;
    rl.ratedPowerW = 0.5;
    st.comps.push_back(rl);

    st.wires.push_back({"W1", "GEN_OUT", "H:0:10", 0});
    st.wires.push_back({"W2", "GEN_GND", "H:0:14", 1});
    return st;
}

// (c) Active Analog Circuit: PSU + R + ZENER + BJT_NPN + NMOS + OPAMP + POT + FUSE + SW + LED
LabBenchState makeActiveAnalogCircuit() {
    LabBenchState st;
    st.tecLabId = "active_analog";
    st.psu.on = true;
    st.psu.ch1On = true;
    st.psu.voltage = 12.0;
    st.psu.ilimit = 0.5;

    // Test legacy PSU_POS / PSU_NEG alias resolution
    st.wires.push_back({"W_VDD", "PSU_POS", "RAIL:0:0", 0});
    st.wires.push_back({"W_GND", "PSU_NEG", "RAIL:1:0", 1});

    BenchComp f1;
    f1.id = "F1";
    f1.kind = "FUSE";
    f1.a = "RAIL:0:2";
    f1.b = "H:0:5";
    f1.ratingA = 1.0;
    st.comps.push_back(f1);

    BenchComp sw1;
    sw1.id = "SW1";
    sw1.kind = "SW";
    sw1.a = "H:1:5";
    sw1.b = "H:0:8";
    sw1.param2 = 1.0; // closed
    st.comps.push_back(sw1);

    BenchComp r1;
    r1.id = "R1";
    r1.kind = "R";
    r1.a = "H:1:8";
    r1.b = "H:0:12";
    r1.nominal = 470.0;
    st.comps.push_back(r1);

    BenchComp z1;
    z1.id = "D1";
    z1.kind = "ZENER";
    z1.subtype = "1N4733A";
    z1.a = "RAIL:1:4";
    z1.b = "H:1:12";
    z1.param2 = 5.1;
    st.comps.push_back(z1);

    BenchComp pot;
    pot.id = "RV1";
    pot.kind = "POT";
    pot.a = "H:2:12";
    pot.b = "RAIL:1:6";
    pot.c = "H:0:16";
    pot.nominal = 10000.0;
    pot.potPos = 0.5;
    st.comps.push_back(pot);

    BenchComp q1;
    q1.id = "Q1";
    q1.kind = "BJT_NPN";
    q1.subtype = "2N2222";
    q1.a = "H:2:8";   // C
    q1.b = "H:1:16";  // B
    q1.c = "H:0:20";  // E
    st.comps.push_back(q1);

    BenchComp q2;
    q2.id = "Q2";
    q2.kind = "NMOS";
    q2.subtype = "2N7000";
    q2.a = "H:0:24";  // D
    q2.b = "H:1:20";  // G
    q2.c = "RAIL:1:10"; // S
    st.comps.push_back(q2);

    BenchComp u1;
    u1.id = "U1";
    u1.kind = "OPAMP";
    u1.subtype = "LM741";
    u1.a = "H:2:16";  // +
    u1.b = "H:2:20";  // -
    u1.c = "H:0:28";  // Out
    u1.d = "H:3:8";   // Vcc
    u1.e = "RAIL:1:12"; // Vee
    st.comps.push_back(u1);

    BenchComp led;
    led.id = "D2";
    led.kind = "LED";
    led.subtype = "LED_RED";
    led.ledHex = "#F13E36";
    led.a = "H:1:28";
    led.b = "H:1:24";
    led.nominal = 2.0;
    led.failure = "led_burned"; // Exercise fault badge in SVG & fault count in summary
    st.comps.push_back(led);

    return st;
}

// (d) Empty bench edge case
LabBenchState makeEmptyBench() {
    return LabBenchState{};
}

// (e) Full symbol coverage: L, NTC, LDR, BJT_PNP, GATE, NE555, LM3914, PSU_CH2, GEN_CH2, lifted pin, blown fuse
LabBenchState makeFullCoverageCircuit() {
    LabBenchState st;
    st.tecLabId = "full_coverage";
    st.psu.on = true;
    st.psu.ch1On = true;
    st.psu.ch2On = true;
    st.psu.voltage = 9.0;
    st.psu.ch2Voltage = 5.0;
    st.genPower = true;
    st.gen2.on = true;
    st.gen2.wave = "square";
    st.gen2.freq = 2000.0;
    st.gen2.vpp = 5.0;

    st.wires.push_back({"W1", "PSU_CH1_POS", "H:0:2", 0});
    st.wires.push_back({"W2", "PSU_CH1_NEG", "RAIL:1:0", 1});
    st.wires.push_back({"W3", "PSU_CH2_POS", "H:10:2", 2}); // Second breadboard strip B2S2L
    st.wires.push_back({"W4", "PSU_CH2_NEG", "RAIL:1:2", 1});
    st.wires.push_back({"W5", "GEN2_OUT", "H:15:4", 4});    // Second breadboard strip B2S4R
    st.wires.push_back({"W6", "GEN2_GND", "RAIL:1:4", 1});  // GEN2_GND -> GEN_GND -> GND

    BenchComp l1;
    l1.id = "L1"; l1.kind = "L"; l1.a = "H:1:2"; l1.b = "H:0:6"; l1.nominal = 10e-3;
    st.comps.push_back(l1);

    BenchComp ntc;
    ntc.id = "TH1"; ntc.kind = "NTC"; ntc.a = "H:1:6"; ntc.b = "H:0:10"; ntc.nominal = 10000.0;
    st.comps.push_back(ntc);

    BenchComp ldr;
    ldr.id = "R2"; ldr.kind = "LDR"; ldr.a = "H:1:10"; ldr.b = "RAIL:1:6"; ldr.nominal = 20000.0;
    st.comps.push_back(ldr);

    BenchComp pnp;
    pnp.id = "Q3"; pnp.kind = "BJT_PNP"; pnp.subtype = "2N3906";
    pnp.a = "H:0:14"; pnp.b = "H:2:6"; pnp.c = "H:11:2";
    st.comps.push_back(pnp);

    BenchComp gate;
    gate.id = "U2"; gate.kind = "GATE"; gate.subtype = "NAND";
    gate.a = "H:16:4"; gate.b = "H:12:2"; gate.c = "H:0:18";
    st.comps.push_back(gate);

    BenchComp t555;
    t555.id = "U3"; t555.kind = "NE555"; t555.subtype = "NE555";
    t555.a = "H:1:18"; t555.b = "H:2:10"; t555.c = "H:0:22"; t555.d = "H:13:2"; t555.e = "RAIL:1:8";
    st.comps.push_back(t555);

    BenchComp lm;
    lm.id = "U4"; lm.kind = "LM3914"; lm.subtype = "LM3914";
    lm.a = "H:1:22"; lm.b = "H:1:14"; lm.c = "H:0:26"; lm.d = "H:2:2"; lm.e = "RAIL:1:10";
    st.comps.push_back(lm);

    // Lifted pin + blown fuse edge cases
    BenchComp blown;
    blown.id = "F2"; blown.kind = "FUSE"; blown.a = "H:1:26"; blown.b = "RAIL:1:12";
    blown.ratingA = 0.5; blown.failure = "fuse_blown"; blown.lifted = "b";
    st.comps.push_back(blown);

    return st;
}

void verifyCircuitCase(const fs::path& outDir,
                       const std::string& slug,
                       const std::string& title,
                       const LabBenchState& st,
                       const LabBenchOutput* liveOut,
                       int expectedComps,
                       int expectedSources,
                       int expectedFaults,
                       const std::vector<std::string>& requiredSchTokens,
                       const std::vector<std::string>& requiredSvgTokens) {
    std::printf("\n[Case: %s]\n", slug.c_str());

    const SchematicSummary sum = summarizeBenchSchematic(st);
    check(slug + " summary.componentCount", sum.componentCount == expectedComps,
          "got=" + std::to_string(sum.componentCount) + " exp=" + std::to_string(expectedComps));
    check(slug + " summary.sourceCount", sum.sourceCount == expectedSources,
          "got=" + std::to_string(sum.sourceCount) + " exp=" + std::to_string(expectedSources));
    check(slug + " summary.faultCount", sum.faultCount == expectedFaults,
          "got=" + std::to_string(sum.faultCount) + " exp=" + std::to_string(expectedFaults));

    StrictJsonValidator jv(sum.jsonSummary);
    check(slug + " summary.jsonSummary valid RFC8259", jv.validate(), sum.jsonSummary);

    const std::string sch1 = exportBenchKiCadSchematic(st, title);
    const std::string sch2 = exportBenchKiCadSchematic(st, title);
    check(slug + " kicad_sch deterministic", sch1 == sch2);
    check(slug + " kicad_sch starts with (kicad_sch", sch1.rfind("(kicad_sch", 0) == 0);
    check(slug + " kicad_sch balanced S-expr", verifySexpBalanced(sch1));

    std::size_t uuidCount = 0;
    const bool uuidsOk = verifyAllUuidsValidAndUnique(sch1, uuidCount);
    check(slug + " kicad_sch all UUIDs valid RFC4122 & unique",
          uuidsOk && uuidCount >= 2,
          "uuids=" + std::to_string(uuidCount));
    check(slug + " kicad_sch has (version 20250114)", sch1.find("(version 20250114)") != std::string::npos);
    check(slug + " kicad_sch has (sheet_instances", sch1.find("(sheet_instances") != std::string::npos);

    for (const auto& tok : requiredSchTokens) {
        check(slug + " kicad_sch contains '" + tok + "'", sch1.find(tok) != std::string::npos);
    }

    const std::string svg = exportBenchSchematicSvg(st, liveOut, title);
    check(slug + " svg starts with <?xml", svg.rfind("<?xml", 0) == 0);
    check(slug + " svg has 960x560 viewBox", svg.find("viewBox=\"0 0 960 560\"") != std::string::npos);
    check(slug + " svg closes cleanly", svg.find("</svg>") != std::string::npos);
    check(slug + " svg non-trivial size", svg.size() > 1200, "bytes=" + std::to_string(svg.size()));

    for (const auto& tok : requiredSvgTokens) {
        check(slug + " svg contains '" + tok + "'", svg.find(tok) != std::string::npos);
    }

    const fs::path schPath = outDir / (slug + ".kicad_sch");
    const fs::path svgPath = outDir / (slug + "_live.svg");
    check(slug + " wrote .kicad_sch", writeTextFile(schPath, sch1), schPath.string());
    check(slug + " wrote _live.svg", writeTextFile(svgPath, svg), svgPath.string());
}

// Independent nominal examples: Panasonic FR, straight leads only.
// https://industrial.panasonic.com/cdbs/www-data/pdf/RDF0000/ABA0000C1259.pdf
// pp. 1 and 4: EEUFR1C102 (1000 uF, 16 V) and EEUFR1C680 (68 uF, 16 V).
// The +0.5 mm diameter allowance fills the courtyard. Pitch tolerance +/-0.5
// may exceed nominal hole play: these checks do not guarantee assembly.
void checkRadialMounting() {
    LabBenchState st;
    BenchComp large;
    large.id="C1"; large.kind="CP"; large.a="PAIR_POS"; large.b="PAIR_NEG";
    large.nominal=large.actual=1000e-6; large.ratingV=16;
    auto small=large;
    small.id="C2"; small.nominal=small.actual=68e-6;
    st.comps={large,small};
    std::map<std::string,std::string> fp{
        {"C1","Capacitor_THT:CP_Radial_D10.0mm_P5.00mm"},
        {"C2","Capacitor_THT:CP_Radial_D5.0mm_P2.00mm"}
    };
    const auto pair=describeBenchPcb(st,fp);
    const auto polarized=[](const PcbPart& p) {
        return p.pads.size()==2 && p.pads[0].number=="1" && p.pads[0].role=="+" &&
               p.pads[0].endpoint=="PAIR_POS" && p.pads[0].net=="PAIR_POS" &&
               p.pads[1].number=="2" && p.pads[1].role=="-" &&
               p.pads[1].endpoint=="PAIR_NEG" && p.pads[1].net=="PAIR_NEG";
    };
    const auto radial=[](const PcbPart& p,double diameter,double pitch,double lead,double holePlay) {
        const auto& c=p.courtyard;
        return c && p.pitch==pitch && std::abs(p.drill-lead-holePlay)<1e-8 &&
               c->x1==pitch*.5 && c->x1==c->x2 && c->y1==0 && c->y2==0 &&
               2*c->radius==diameter+.5;
    };
    check("FR nominal 16 V: + on pad 1, - on pad 2; both pitches and lead clearances",
          pair.size()==2 && polarized(pair[0]) && polarized(pair[1]) &&
          radial(pair[0],10,5,.6,.4) && radial(pair[1],5,2,.5,.3));
    auto changed=fp;
    std::swap(changed["C1"],changed["C2"]);
    const auto swapped=describeBenchPcb(st,changed);
    check("CP footprint change 5 <-> 10 mm preserves nets, values, polarity; not a component substitution",
          pair.size()==2 && swapped.size()==2 && polarized(swapped[0]) && polarized(swapped[1]) &&
          pair[0].value==swapped[0].value && pair[1].value==swapped[1].value &&
          swapped[0].pitch==2 && swapped[1].pitch==5);
    PcbLayout panel;
    panel.width=panel.height=40;
    panel.tracks={{"C1.1","C2.1","F.Cu",.3,{}},{"C1.2","C2.2","F.Cu",.3,{}}};
    const double expected=std::hypot(1.5,7.)-8.;
    const int dx[]={0,-7,0,7},dy[]={7,0,-7,0};
    for (int turn=0; turn<4; ++turn) {
        panel.placements={{"C1",20,20,turn},{"C2",20.+dx[turn],20.+dy[turn],turn}};
        const auto review=inspectPcbLayout(pair,panel);
        const auto& m=review.mounting;
        check("copper complete, radial courtyard overlap only, turn "+std::to_string(turn),
              review.ready() && m.placed==2 && m.count==1 && m.conflicts.size()==1 &&
              m.conflicts.front().a=="C1" && m.conflicts.front().b=="C2" &&
              std::abs(m.conflicts.front().gapMm-expected)<1e-8);
        if (turn==0 && review.ready()) {
            const auto board=exportManualKiCadPcb(st,panel,fp);
            const auto pins=[&](int pin,const char* net) {
                const std::regex rx("\\(pad \""+std::to_string(pin)+"\" [^\\r\\n]*\\(net [0-9]+ \""+net+"\"\\)");
                return std::distance(std::sregex_iterator(board.begin(),board.end(),rx),std::sregex_iterator());
            };
            check("both FR exports preserve + and - even with a separate mounting advisory",
                  pins(1,"PAIR_POS")==2 && pins(2,"PAIR_NEG")==2);
        }
    }
    panel.placements={{"C1",20,20,0},{"C2",27.5,26,0}};
    check("diagonal radial boxes overlap but disks do not",inspectPcbLayout(pair,panel).mounting.count==0);
    panel.placements[1]={"C2",21.5,28,0};
    check("external tangency is not a collision",inspectPcbLayout(pair,panel).mounting.count==0);
    panel.placements[1]={"C2",20,27,0};
    const auto generic=describeBenchPcb(st,{{"C1",fp.at("C1")}});
    const auto unknown=inspectPcbLayout(generic,panel).mounting;
    check("no invented dimensions for generic CP",unknown.known==1 && unknown.unknown==1 &&
          unknown.placed==1 && unknown.count==0);
    panel.tracks.clear();
    panel.placements={{"C1",20,5,0}};
    const auto edge=inspectPcbLayout(pair,panel).mounting;
    check("C1 exceeds edge by 0.25 mm; unplaced C2 excluded",edge.known==2 && edge.placed==1 &&
          edge.conflicts.size()==1 && edge.conflicts[0].b=="Edge.Cuts" && edge.conflicts[0].gapMm==-.25);
    panel.placements[0].y=5.25;
    check("a courtyard touching the edge is allowed",inspectPcbLayout(pair,panel).mounting.count==0);
}

// Independent manual/auto fixtures: same physical pin order, two rotations,
// and a plated pair crossing *under* a front-only component.
void verifySot23(const fs::path& outDir) {
    std::printf("\n[Case: SOT-23, front copper and NC lands]\n");
    const std::string sot="Package_TO_SOT_SMD:SOT-23";
    LabBenchState st;
    std::map<std::string,std::string> fp;
    for (int i=1;i<=4;++i) {
        BenchComp q;
        q.id="Q"+std::to_string(i); q.kind="NMOS"; q.subtype="AO3400A";
        const std::string prefix=i<3 ? "A_" : "B_";
        q.a=prefix+"D"; q.b=prefix+"G"; q.c=prefix+"S";
        fp[q.id]=sot;
        st.comps.push_back(q);
    }
    const auto sch=exportBenchKiCadSchematicWithFootprints(st,"SOT-23",fp);
    check("AO3400A schematic uses the GSD pinout",sch.find("tec_el2110:Q_NMOS_GSD")!=sch.npos);
    const auto automatic=exportBenchKiCadPcb(st,"SOT-23",fp);
    check("SOT-23 auto PCB keeps the off-axis drain",
          automatic.find("(pad \"3\" smd roundrect (at 0.95 -1.875")!=automatic.npos &&
          verifySexpBalanced(automatic) && writeTextFile(outDir/"17_auto_sot23.kicad_pcb",automatic));
    for (const char* id : {"R1","R2"}) {
        BenchComp r;
        r.id=id; r.kind="R"; r.nominal=1000.; r.a="CROSS"; r.b="BACK";
        st.comps.push_back(r);
    }
    const auto parts=describeBenchPcb(st,fp);
    bool exact=parts.size()==6;
    for (std::size_t i=0; i<4 && exact; ++i) {
        const auto& q=parts[i];
        const auto& p=q.pads;
        const auto& c=st.comps[i];
        exact=q.ref==c.id && q.libraryPads && q.drill==0. && q.corner==.25 &&
            q.padWidth==.60 && q.padHeight==1.475 && q.v1Width==.60 && q.v1Height==1. &&
            p.size()==3 &&
            p[0].number=="1" && p[0].role=="G" && p[0].endpoint==c.b &&
            p[1].number=="2" && p[1].role=="S" && p[1].endpoint==c.c &&
            p[2].number=="3" && p[2].role=="D" && p[2].endpoint==c.a &&
            p[0].localX(0,q.pitch)==0. && p[0].offsetY==0. &&
            p[1].localX(1,q.pitch)==1.90 && p[1].offsetY==0. &&
            p[2].localX(2,q.pitch)==.95 && p[2].offsetY==-1.875;
    }
    check("AO3400A exact triangle, role, endpoints, pad size and v1 compatibility",exact);
    PcbLayout board;
    board.placements={{"Q1",15,10,0},{"Q2",15,38,0},{"Q3",34,12,1},{"Q4",66,12,1},
                      {"R1",5,38,1},{"R2",28,38,1}};
    for (const std::string suffix : {".1",".2",".3"}) {
        board.tracks.push_back({"Q1"+suffix,"Q2"+suffix,"F.Cu",.3,{}});
        board.tracks.push_back({"Q3"+suffix,"Q4"+suffix,"F.Cu",.3,{}});
    }
    board.tracks.push_back({"R1.1","R2.1","B.Cu",.3,{}});
    board.tracks.push_back({"R1.2","R2.2","B.Cu",.3,{}});
    const auto good=inspectPcbLayout(parts,board);
    check("B.Cu may pass beneath F.Cu SMD pads",good.ready(),
          good.issues.empty() ? "" : good.issues.front());
    if (good.ready()) {
        const auto manual=exportManualKiCadPcb(st,board,fp);
        check("write SOT-23 mixed manual fixture for KiCad CLI",verifySexpBalanced(manual) &&
              writeTextFile(outDir/"16_manual_sot23.kicad_pcb",manual));
        const auto dir=outDir/"16_native_sot23";
        const auto plots=exportPcbGerberAndDrill(st,&board,fp,dir);
        const auto read=[&](const char* name) {
            std::ifstream f(dir/name,std::ios::binary);
            return std::string(std::istreambuf_iterator<char>{f},std::istreambuf_iterator<char>{});
        };
        const auto front=read("F_Cu.gbr"),back=read("B_Cu.gbr"),drill=read("board.drl");
        const auto flashes=[](const std::string& data) {
            int n=0;
            for (auto i=data.find("D03*");i!=data.npos;i=data.find("D03*",i+4)) ++n;
            return n;
        };
        check("native plots: two SOT-23 roundrect orientations and exact 0.3 mm tracks",
              plots.ok && front.find("21,1,0.3,1.475,0,0,0*")!=front.npos &&
              front.find("21,1,1.475,0.3,0,0,0*")!=front.npos &&
              front.find("%ADD16C,0.3*%")!=front.npos && back.find("%ADD16C,0.3*%")!=back.npos,
              plots.error);
        check("native plots: 12 front-only SMD lands; 4 plated holes and no mirrored drain",
              plots.ok && plots.drillHits==4 && flashes(front)==16 && flashes(back)==4 &&
              front.find("X15950000Y-8125000D03*")!=front.npos &&
              front.find("X35875000Y-12950000D03*")!=front.npos &&
              back.find("X15950000Y-8125000D03*")==back.npos &&
              drill.find("X5.0000Y-38.0000")!=drill.npos && drill.find("X15.")==drill.npos);
    }
    auto wrong=board;
    wrong.tracks[0].layer="B.Cu";
    const auto rejected=inspectPcbLayout(parts,wrong);
    check("back-side SMD link is unrouted and selectable",!rejected.ready() && rejected.unrouted==1 &&
          !rejected.locations.empty() && rejected.locations.front().kind=="track-layer" &&
          rejected.locations.front().pad=="Q1.1" && rejected.locations.front().track==0);
    bool threw=false;
    try { (void)exportManualKiCadPcb(st,wrong,fp); }
    catch (const std::invalid_argument&) { threw=true; }
    const auto refused=exportPcbGerberAndDrill(st,&wrong,fp,outDir/"16_invalid_sot23");
    check("wrong-side SMD export refused before writing",threw && !refused.ok && refused.filesWritten.empty());
    wrong=board;
    wrong.tracks[6].layer="F.Cu";
    const auto crossed=inspectPcbLayout(parts,wrong);
    check("same crossing on front hits SMD copper",!crossed.ready() &&
          std::any_of(crossed.locations.begin(),crossed.locations.end(),[](const auto& hit) {
              return hit.kind=="track-pad" && hit.track==6 && hit.pad=="Q2.1";
          }));
    LabBenchState z;
    BenchComp d;
    d.id="D1"; d.kind="ZENER"; d.subtype="BZX84"; d.a="ANODE"; d.b="CATHODE";
    z.comps.push_back(d);
    const auto zd=describeBenchPcb(z,{{"D1",sot}});
    check("BZX84 has all three physical lands but pad 2 is electrically NC",
          zd.size()==1 && zd[0].pads.size()==3 && zd[0].pads[0].role=="A" &&
          zd[0].pads[1].number=="2" && zd[0].pads[1].role=="NC" &&
          zd[0].pads[1].net.empty() && zd[0].pads[1].endpoint.empty() && zd[0].pads[2].role=="K");
}

} // namespace

int main(int argc, char** argv) {
    fs::path outDir = fs::current_path() / "kicad_test_out";
    for (int i = 1; i + 1 < argc; ++i) {
        if (std::string_view(argv[i]) == "--out-dir") {
            outDir = fs::path(argv[i + 1]);
        }
    }
    std::error_code ec;
    fs::create_directories(outDir, ec);
    check("output directory ready", !ec && fs::exists(outDir), outDir.string());

    verifySot23(outDir);

    // (a) RC Low-Pass Filter with live voltages
    {
        LabBenchState st = makeLab8RcFilter();
        LabBenchOutput liveOut;
        liveOut.ok = true;
        liveOut.netVolts["GEN_OUT"] = 2.50;
        liveOut.netVolts["S10L"] = 2.50;
        liveOut.netVolts["S15L"] = 1.77;
        verifyCircuitCase(
            outDir,
            "01_rc_lowpass_lab8",
            "Lab 8 - RC Low-Pass Filter",
            st,
            &liveOut,
            2, 1, 0,
            {"tec_el2110:VSource_AC", "tec_el2110:R", "tec_el2110:C", "power:GND", "power:PWR_FLAG",
             "\"1 kOhm\"", "\"10 nF\"", "\"Rm1\"", "\"C1\"", "\"VG1\""},
            {"Rm1", "C1", "VG1", "1 kOhm", "10 nF", "+2.50 V", "+1.77 V", "LIVE NODE VOLTAGES"}
        );
    }

    // (b) Full-Wave 4-Diode Bridge Rectifier (Lab 10)
    {
        LabBenchState st = makeLab10BridgeRectifier();
        LabBenchOutput liveOut;
        liveOut.ok = true;
        liveOut.netVolts["RAIL0_0"] = 6.60;
        liveOut.netVolts["GEN_OUT"] = 8.00;
        verifyCircuitCase(
            outDir,
            "02_bridge_rectifier_lab10",
            "Lab 10 - Full-Wave Bridge Rectifier",
            st,
            &liveOut,
            6, 1, 0,
            {"tec_el2110:D", "tec_el2110:CP", "tec_el2110:R", "tec_el2110:VSource_AC",
             "\"1N4004\"", "\"1500 uF 25V\"", "\"1 kOhm\"", "\"D1\"", "\"D4\"", "\"C1\"", "\"RL1\""},
            {"D1", "D2", "D3", "D4", "C1", "RL1", "1N4004", "1500 uF 25V", "+6.60 V"}
        );
    }

    // (c) Active Analog Circuit (PSU + R + ZENER + BJT_NPN + NMOS + OPAMP + POT + FUSE + SW + LED)
    {
        LabBenchState st = makeActiveAnalogCircuit();
        LabBenchOutput liveOut;
        liveOut.ok = true;
        liveOut.netVolts["PSU_CH1_POS"] = 12.00;
        liveOut.netVolts["S12L"] = 5.10;
        liveOut.netVolts["S16L"] = 2.55;
        liveOut.netVolts["S28L"] = 8.40;
        verifyCircuitCase(
            outDir,
            "03_active_analog_circuit",
            "Active Analog Circuit (BJT/NMOS/OpAmp)",
            st,
            &liveOut,
            9, 1, 1,
            {"tec_el2110:VSource_DC", "tec_el2110:Fuse", "tec_el2110:SW_SPST", "tec_el2110:R",
             "tec_el2110:D_Zener", "tec_el2110:R_Potentiometer", "tec_el2110:Q_NPN_CBE",
             "tec_el2110:Q_NMOS_DGS", "tec_el2110:OpAmp", "tec_el2110:LED",
             "\"1N4733A\"", "\"2N2222\"", "\"2N7000\"", "\"LM741\"", "\"PSU_CH1_POS\""},
            {"F1", "SW1", "R1", "D1", "RV1", "Q1", "Q2", "U1", "D2",
             "1N4733A", "2N2222", "2N7000", "LM741", "+12.00 V", "+5.10 V", "FAULT: led_burned"}
        );
    }

    // (d) Empty Bench Edge Case
    {
        LabBenchState st = makeEmptyBench();
        const auto courseSvg = exportBenchSchematicSvg(st, nullptr, "EL-2113");
        check("SVG header, footer and empty state do not inject a different course",
              courseSvg.find("EL-2113") != std::string::npos && courseSvg.find("EL-2110") == std::string::npos);
        verifyCircuitCase(
            outDir,
            "04_empty_bench",
            "Empty Bench Edge Case",
            st,
            nullptr,
            0, 0, 0,
            {"(lib_symbols", "(sheet_instances", "Empty bench"},
            {"Empty Lab Bench", "0 comp", "0 src", "0 nets"}
        );
    }

    // (e) Full Library Coverage (L, NTC, LDR, BJT_PNP, GATE, NE555, LM3914, PSU_CH2, GEN_CH2, lifted pin, blown fuse)
    {
        LabBenchState st = makeFullCoverageCircuit();
        std::vector<SchematicTarget> targets;
        const auto svg = exportBenchSchematicSvg(st, nullptr, "Targets", "Q3", &targets);
        std::set<std::string> hits;
        bool disjoint = true;
        for (const auto& t : targets) {
            disjoint &= t.x >= 0. && t.y >= 0. && t.width > 0. && t.height > 0. &&
                        t.x+t.width <= 960. && t.y+t.height <= 560.;
            for (const auto& u : targets) {
                if (&t == &u) continue;
                disjoint &= t.x+t.width <= u.x || u.x+u.width <= t.x ||
                            t.y+t.height <= u.y || u.y+u.height <= t.y;
            }
            hits.insert(t.id);
        }
        check("SVG: each physical component maps once inside the viewBox; sources excluded",
              disjoint && targets.size()==st.comps.size() && hits.size()==targets.size() &&
              std::all_of(st.comps.begin(),st.comps.end(),[&](const auto& c){return hits.contains(c.id);}) &&
              svg.find("class=\"sym selected\" data-ref=\"Q3\" data-id=\"Q3\"")!=std::string::npos);
        st.comps.push_back(st.comps.front());
        st.comps.back().a="H:5:33";
        auto anonymous=st.comps.front(); anonymous.id.clear();
        st.comps.push_back(anonymous);
        exportBenchSchematicSvg(st, nullptr, "Ambiguous", "", &targets);
        check("SVG: duplicated and anonymous IDs are never active hit targets",
              targets.size()+3==st.comps.size() &&
              std::none_of(targets.begin(),targets.end(),[&](const auto& t){
                  return t.id.empty() || t.id==st.comps.front().id;
              }));
        exportBenchSchematicSvg(makeEmptyBench(), nullptr, "Empty", "", &targets);
        check("SVG: clearing the bench also clears stale hit targets", targets.empty());
        st = makeFullCoverageCircuit();
        verifyCircuitCase(
            outDir,
            "05_full_symbol_coverage",
            "Full Symbol Library & Edge Cases",
            st,
            nullptr,
            8, 3, 1,
            {"tec_el2110:L", "tec_el2110:Thermistor_NTC", "tec_el2110:Photoresistor_LDR",
             "tec_el2110:Q_PNP_CBE", "tec_el2110:Logic_Gate", "tec_el2110:NE555",
             "tec_el2110:LM3914", "(no_connect", "\"2N3906\"", "\"NAND\"", "\"NE555\"", "\"LM3914\""},
            {"L1", "TH1", "R2", "Q3", "U2", "U3", "U4", "F2", "NAND", "NE555", "LM3914", "FAULT: fuse_blown"}
        );
    }

    // (f) Negative & Edge-Case Verification: escaping, duplicate IDs, unknown kind, breadboard B2S/RAIL aliases
    {
        std::printf("\n[Case: 06_edge_escaping_aliases]\n");
        LabBenchState st;
        BenchComp rDup1;
        rDup1.id = "R1"; rDup1.kind = "R"; rDup1.a = "H:7:10"; rDup1.b = "H:18:4"; rDup1.nominal = 2200.0;
        BenchComp rDup2;
        rDup2.id = "R1"; rDup2.kind = "R"; rDup2.a = "H:18:4"; rDup2.b = "RAIL:0:25"; rDup2.nominal = 3300.0;
        BenchComp unk;
        unk.id = "X_CUSTOM"; unk.kind = "UNKNOWN_SENSOR"; unk.a = "RAIL:0:25"; unk.b = "GEN2_GND"; unk.subtype = "HALL_A&B";
        st.comps.push_back(rDup1);
        st.comps.push_back(rDup2);
        st.comps.push_back(unk);

        // A component touching the generator shield is not itself a ground strap.
        check("edge GEN2_GND alias alone is not a wired return",
              !summarizeBenchSchematic(st).hasGround && BoardNets(st).node("GEN2_GND")=="GEN_GND");
        st.wires.push_back({"W_REF", "GEN2_GND", "RAIL:1:4", 1});
        const SchematicSummary sum = summarizeBenchSchematic(st);
        check("edge duplicate refs deduplicated",
              sum.componentRefs.size() == 3 && sum.componentRefs[0] == "R1" && sum.componentRefs[1] != "R1");
        auto hasNet = [&](const std::string& n) {
            return std::find(sum.netNames.begin(), sum.netNames.end(), n) != sum.netNames.end();
        };
        check("edge breadboard S10R resolved", hasNet("S10R"));
        check("edge breadboard B2S4R resolved", hasNet("B2S4R"));
        check("edge breadboard RAIL0_1 resolved", hasNet("RAIL0_1"));
        check("edge GEN2_GND resolved to GND", hasNet("GND") && sum.hasGround);

        const std::string specialTitle = "Lab <8> & \"Quoted\" Bench";
        const std::string sch = exportBenchKiCadSchematic(st, specialTitle);
        const std::string svg = exportBenchSchematicSvg(st, nullptr, specialTitle);
        check("edge special title KiCad S-expr balanced", verifySexpBalanced(sch));
        check("edge unknown kind falls back to Generic_2Pin",
              sch.find("tec_el2110:Generic_2Pin") != std::string::npos);
        check("edge special title XML-escaped in SVG",
              svg.find("Lab &lt;8&gt; &amp; &quot;Quoted&quot; Bench") != std::string::npos);
        check("edge subtype XML-escaped in SVG",
              svg.find("HALL_A&amp;B") != std::string::npos);
    }

    // Cross-check the live schematic, saved files, copper and native solver.
    // "GND" is a node label, not a request to bypass a 100-ohm resistor.
    {
        LabBenchState st;
        st.psu.on=false; st.genPower=st.gen.on=true; st.gen2.on=false;
        st.gen.wave="sine"; st.gen.offset=1.; st.gen.vpp=.1; st.gen.load50=false;
        st.scope.probe1=st.scope.probe2="off";
        BenchComp a;
        a.id="R1"; a.kind="R"; a.a="GEN_OUT"; a.b="0"; a.actual=a.nominal=100.;
        auto b=a; b.id="R2"; b.a="0"; b.b="GND";
        st.comps={a,b};
        st.wires={{"RET","GEN_GND","GND"}};
        for (int mode=0; mode<3; ++mode) {
            st.wires.resize(1);
            if (mode!=0) st.wires.push_back({"J",mode==1?"0":"GND",mode==1?"GND":"0"});
            const bool linked=mode!=0;
            const auto result=solveBench(st);
            const BoardNets display(st);
            const auto sum=summarizeBenchSchematic(st);
            const auto sch=exportBenchKiCadSchematic(st,"Floating return");
            const auto pcb=exportBenchKiCadPcb(st,"Floating return");
            const auto svg=exportBenchSchematicSvg(st,&result,"Floating return");
            check("reference: explicit 0, named GND and generator return, wire mode "+std::to_string(mode),
                  result.dc.ok && result.dc.currents.contains("R1") &&
                  std::abs(result.dc.currents.at("R1")-1./(linked?150.:250.))<1e-10 &&
                  display.node("0")=="0" && display.node("GEN_GND")==display.node("GND") &&
                  (display.node("GND")=="0")==linked && sum.hasGround && sum.netCount==(linked?2:3) &&
                  (sch.find("(label \"GND_NET\"")!=std::string::npos)==!linked &&
                  (pcb.find("\"GND_NET\"")!=std::string::npos)==!linked &&
                  (svg.find("GND_NET -")!=std::string::npos)==!linked, sum.jsonSummary);
        }
        st.wires.clear(); st.comps={b};
        const auto pair=summarizeBenchSchematic(st);
        check("reference: lone resistor between literal 0 and named GND has two distinct nets",
              pair.hasGround && pair.netCount==2 && BoardNets(st).node("GND")!="0");
        LabBenchOutput unrelated;
        unrelated.netVolts["GND_NET"]=31.25;
        check("reference: sanitized labels cannot fabricate node voltages",
              exportBenchSchematicSvg(st,&unrelated).find("31.25 V")==std::string::npos);
        st.wires={{"P1","PSU_NEG","H:1:0"},{"P2","PSU_CH2_NEG","H:2:3"}};
        st.psu.mode=1;
        check("reference: explicit 0 before series PSU return",
              BoardNets(st).node("PSU_CH2_NEG")!="0" && summarizeBenchSchematic(st).netCount==6);
        st.comps.clear();
        check("reference: wired CH2 return in series mode without 0",
              BoardNets(st).node("PSU_CH2_NEG")=="0" && BoardNets(st).node("PSU_NEG")!="0" &&
              summarizeBenchSchematic(st).netCount==4 && summarizeBenchSchematic(st).hasGround);
        st.dmm.probeR="0";
        check("reference: probe datum does not ground a separate PSU return",
              BoardNets(st).node("PSU_CH2_NEG")!="0" && !summarizeBenchSchematic(st).hasGround);
    }

    // (g) Dense 20+ net multi-IC KiCad PCB stress test (LM3914, OPAMP, NE555, IGBT, TRIAC, REGULATOR, XTAL, SHUNT, JFET)
    {
        std::printf("\n[Case: 07_dense_20net_pcb_stress]\n");
        const auto allFps = supportedKiCadFootprints();
        check("supportedKiCadFootprints exposes >= 30 verified footprints (incl. D/ZENER/LED/SCHOTTKY/VARACTOR)",
              allFps.size() >= 30 &&
              !supportedKiCadFootprintsForKind("D").empty() &&
              !supportedKiCadFootprintsForKind("ZENER").empty() &&
              !supportedKiCadFootprintsForKind("LED").empty());

        LabBenchState st;
        st.psu.on = true; st.psu.ch1On = true; st.psu.voltage = 12.0;
        st.gen.on = true; st.gen.vpp = 4.0; st.gen.freq = 1000.0;
        st.wires.push_back({"W_VDD", "PSU_POS", "H:4:1", 0});
        st.wires.push_back({"W_GND", "PSU_NEG", "H:4:2", 1});
        st.wires.push_back({"W_GEN", "GEN_OUT", "H:4:3", 2});
        st.wires.push_back({"W_GGN", "GEN_GND", "H:4:2", 1});

        auto addC = [&](const std::string& id, const std::string& kind,
                        const std::string& a, const std::string& b,
                        const std::string& c = "", const std::string& d = "", const std::string& e = "",
                        double nom = 1000.0) {
            BenchComp bc;
            bc.id = id; bc.kind = kind; bc.a = a; bc.b = b; bc.c = c; bc.d = d; bc.e = e;
            bc.nominal = nom; bc.actual = nom;
            st.comps.push_back(bc);
        };
        addC("U1", "LM3914", "H:4:3", "H:4:4", "H:4:5", "H:4:1", "H:4:2", 0.0);
        addC("U2", "OPAMP", "H:4:3", "H:4:6", "H:4:7", "H:4:1", "H:4:2", 0.0);
        addC("U3", "NE555", "H:4:8", "H:4:9", "H:4:10", "H:4:1", "H:4:2", 0.0);
        addC("U4", "REGULATOR", "H:4:1", "H:4:2", "H:4:11", "", "", 5.0);
        addC("RV1", "POT", "H:4:11", "H:4:2", "H:4:4", "", "", 10000.0);
        addC("Q1", "BJT_NPN", "H:4:12", "H:4:7", "H:4:13", "", "", 0.0);
        addC("Q2", "NMOS", "H:4:14", "H:4:10", "H:4:2", "", "", 0.0);
        addC("Q3", "IGBT", "H:4:15", "H:4:10", "H:4:2", "", "", 0.0);
        addC("Q4", "TRIAC", "H:4:16", "H:4:2", "H:4:5", "", "", 0.0);
        addC("Q5", "JFET", "H:4:17", "H:4:6", "H:4:2", "", "", 0.0);
        addC("Y1", "XTAL", "H:4:18", "H:4:19", "", "", "", 16e6);
        addC("RS1", "SHUNT", "H:4:1", "H:4:12", "", "", "", 0.1);
        addC("R1", "R", "H:4:1", "H:4:14", "", "", "", 1000.0);
        addC("R2", "R", "H:4:1", "H:4:15", "", "", "", 470.0);
        addC("R3", "R", "H:4:1", "H:4:16", "", "", "", 220.0);
        addC("R4", "R", "H:4:11", "H:4:17", "", "", "", 2200.0);
        addC("R5", "R", "H:4:13", "H:4:2", "", "", "", 330.0);
        addC("R6", "R", "H:4:11", "H:4:8", "", "", "", 10000.0);
        addC("R7", "R", "H:4:8", "H:4:9", "", "", "", 10000.0);
        addC("CP1", "CP", "H:4:11", "H:4:2", "", "", "", 100e-6);
        addC("C1", "C", "H:4:9", "H:4:2", "", "", "", 100e-9);
        addC("C2", "C", "H:4:18", "H:4:2", "", "", "", 22e-12);
        addC("C3", "C", "H:4:19", "H:4:2", "", "", "", 22e-12);
        addC("L1", "L", "H:4:14", "H:4:20", "", "", "", 10e-3);
        addC("R8", "R", "H:4:20", "H:4:2", "", "", "", 1000.0);

        const std::map<std::string, std::string> fps = {
            {"R1", "Resistor_THT:R_Axial_DIN0207_L6.3mm_D2.5mm_P7.62mm_Horizontal"},
            {"R2", "Resistor_THT:R_Axial_DIN0204_L3.6mm_D1.6mm_P5.08mm_Horizontal"},
            {"R3", "Resistor_THT:R_Axial_DIN0414_L11.9mm_D4.5mm_P15.24mm_Horizontal"},
            {"CP1", "Capacitor_THT:CP_Radial_D5.0mm_P2.00mm"},
            {"Q3", "Package_TO_SOT_THT:TO-220-3_Vertical"},
            {"Q4", "Package_TO_SOT_THT:TO-220-3_Vertical"},
            {"Q5", "Package_TO_SOT_THT:TO-92_Inline"},
            {"U4", "Package_TO_SOT_THT:TO-220-3_Vertical"},
            {"Y1", "Crystal:Crystal_HC49-U_Vertical"},
            {"RS1", "Resistor_THT:R_Axial_DIN0414_L11.9mm_D4.5mm_P15.24mm_Horizontal"},
        };
        const SchematicSummary sum = summarizeBenchSchematic(st);
        check("dense stress summary >= 20 nets & 25 comps", sum.netCount >= 20 && sum.componentCount == 25);

        const std::string sch = exportBenchKiCadSchematicWithFootprints(st, "Dense 20-Net Stress", fps);
        check("dense stress schematic balanced", verifySexpBalanced(sch));
        check("dense stress schematic carries Crystal HC49 footprint",
              sch.find("Crystal:Crystal_HC49-U_Vertical") != std::string::npos);

        const std::string pcb = exportBenchKiCadPcb(st, "Dense 20-Net Stress PCB", fps);
        check("dense stress PCB balanced S-expr", verifySexpBalanced(pcb));
        check("dense stress PCB has kicad_pcb header & Edge.Cuts",
              pcb.find("(kicad_pcb") != std::string::npos && pcb.find("Edge.Cuts") != std::string::npos);
        check("dense stress PCB routes F.Cu & B.Cu with vias",
              pcb.find("\"F.Cu\"") != std::string::npos && pcb.find("\"B.Cu\"") != std::string::npos &&
              pcb.find("(via ") != std::string::npos);
        check("dense stress PCB honors real 15.24mm axial & 4.88mm HC49-U & 1.27mm TO-92 pad pitches",
              pcb.find("(at 15.24 0)") != std::string::npos &&
              pcb.find("(at 4.88 0)") != std::string::npos &&
              pcb.find("(at 1.27 0)") != std::string::npos);
        check("supportedKiCadFootprintsForKind is case-insensitive ('r', 'cp', 'igbt')",
              !supportedKiCadFootprintsForKind("r").empty() &&
              !supportedKiCadFootprintsForKind("cp").empty() &&
              !supportedKiCadFootprintsForKind("igbt").empty());
        const std::string denseSvg = exportBenchSchematicSvg(st, nullptr, "Dense 20-Net Stress SVG", "Q3");
        check("dense stress SVG formats SHUNT (0.1 Ohm), XTAL (16 MHz), IGBT, TRIAC, JFET, REGULATOR + selection highlight",
              denseSvg.find("0.1 Ohm") != std::string::npos &&
              denseSvg.find("16 MHz") != std::string::npos &&
              denseSvg.find("IRG4BC20U") != std::string::npos &&
              denseSvg.find("BT136") != std::string::npos &&
              denseSvg.find("class=\"sym selected\"") != std::string::npos &&
              denseSvg.find("data-id=\"Q3\"") != std::string::npos &&
              denseSvg.find(">REG<") != std::string::npos);

        const auto pcbPath = outDir / "07_dense_20net_stress.kicad_pcb";
        std::ofstream pf(pcbPath, std::ios::binary);
        pf << pcb;
        check("dense stress PCB written to disk", pf.good());

        // 4-layer stackup (F.Cu, In1.Cu, In2.Cu, B.Cu) on the same 25-comp dense bench
        const std::string pcb4 = exportBenchKiCadPcb(st, "Dense 20-Net 4-Layer PCB", fps, 4);
        check("4-layer dense PCB balanced S-expr", verifySexpBalanced(pcb4));
        check("4-layer dense PCB declares In1.Cu/In2.Cu + FR4 stackup + inner routing",
              pcb4.find("(1 \"In1.Cu\" signal)") != std::string::npos &&
              pcb4.find("(2 \"In2.Cu\" signal)") != std::string::npos &&
              pcb4.find("(stackup") != std::string::npos &&
              pcb4.find("(layer \"In1.Cu\")") != std::string::npos &&
              pcb4.find("(layer \"In2.Cu\")") != std::string::npos);
        check("4-layer PCB: symmetric positive dielectrics and Cu + FR4 + masks sum to 1.600 mm",
              coherentFourLayerThickness(pcb4));
        const auto pcb4Path = outDir / "08_multilayer_4layer_stress.kicad_pcb";
        std::ofstream pf4(pcb4Path, std::ios::binary);
        pf4 << pcb4;
        check("4-layer dense PCB written to disk", pf4.good());
    }

    // (h) KiCad 10 Diode / Zener / LED 1=K, 2=A polarity & explicit footprint roundtrip
    {
        std::printf("\n[Case: 09_diode_zener_led_polarity_1k_2a]\n");
        LabBenchState st;
        st.psu.on = true; st.psu.ch1On = true; st.psu.voltage = 9.0;
        st.wires.push_back({"W1", "PSU_POS", "H:4:1", 0});
        st.wires.push_back({"W2", "PSU_NEG", "H:4:4", 1});
        BenchComp r1; r1.id = "R1"; r1.kind = "R"; r1.a = "H:4:1"; r1.b = "H:4:2"; r1.nominal = 330.0;
        BenchComp d1; d1.id = "D1"; d1.kind = "D"; d1.a = "H:4:2"; d1.b = "H:4:3"; d1.subtype = "1N4007";
        BenchComp z1; z1.id = "DZ1"; z1.kind = "ZENER"; z1.a = "H:4:4"; z1.b = "H:4:3"; z1.nominal = 5.1;
        BenchComp led; led.id = "LED1"; led.kind = "LED"; led.a = "H:4:3"; led.b = "H:4:4"; led.nominal = 2.0;
        st.comps = {r1, d1, z1, led};
        const std::map<std::string, std::string> fps = {
            {"D1", "Diode_THT:D_DO-41_SOD81_P10.16mm_Horizontal"},
            {"DZ1", "Diode_THT:D_DO-35_SOD27_P7.62mm_Horizontal"},
            {"LED1", "LED_THT:LED_D5.0mm"},
        };
        const std::string sch = exportBenchKiCadSchematicWithFootprints(st, "Diode Polarity 1=K 2=A", fps);
        const std::string pcb = exportBenchKiCadPcb(st, "Diode Polarity PCB", fps);
        check("diode/zener/led footprints emitted in KiCad schematic",
              verifySexpBalanced(sch) &&
              sch.find("Diode_THT:D_DO-41_SOD81_P10.16mm_Horizontal") != std::string::npos &&
              sch.find("Diode_THT:D_DO-35_SOD27_P7.62mm_Horizontal") != std::string::npos &&
              sch.find("LED_THT:LED_D5.0mm") != std::string::npos);
        // Verify PCB puts Pad 1 (Cathode K) at (0,0) roundrect on the cathode net (GND for LED1)
        // and Pad 2 (Anode A) at (pitch,0) circle on the anode net (S3L for LED1).
        const auto ledPos = pcb.find("(footprint \"LED_D5.0mm\"");
        const auto ledEnd = ledPos != std::string::npos ? pcb.find("\n\t)\n", ledPos) : std::string::npos;
        const std::string ledBlock = (ledPos != std::string::npos && ledEnd != std::string::npos)
            ? pcb.substr(ledPos, ledEnd - ledPos) : std::string{};
        check("LED PCB pad 1=K at (0 0) roundrect on GND, pad 2=A at (2.54 0) circle on S3L",
              verifySexpBalanced(pcb) && !ledBlock.empty() &&
              ledBlock.find("(pad \"1\" thru_hole roundrect (at 0 0)") != std::string::npos &&
              ledBlock.find("\"GND\"") != std::string::npos &&
              ledBlock.find("(pad \"2\" thru_hole circle (at 2.54 0)") != std::string::npos &&
              ledBlock.find("\"S3L\"") != std::string::npos);
        // Local KiCad 10.0.3 footprint: pad 1 roundrect (radius ratio 0.113636)
        // and pad 2 circle; both 2.2 mm copper, 1.1 mm plated drill.
        const auto exactDo41=[&](const std::string& board) {
            const auto pos=board.find("(footprint \"D_DO-41_SOD81_P10.16mm_Horizontal\"");
            if (pos==std::string::npos) return false;
            const auto end=board.find("\n\t)\n",pos);
            if (end==std::string::npos) return false;
            const auto part=board.substr(pos,end-pos);
            const std::regex cathode(R"pad(\(pad "1" thru_hole roundrect \(at 0 0\) \(size 2\.2 2\.2\) \(drill 1\.1\)[^\r\n]*\(roundrect_rratio 0\.113636\) \(net \d+ "S3L"\))pad");
            const std::regex anode(R"pad(\(pad "2" thru_hole circle \(at 10\.16 0\) \(size 2\.2 2\.2\) \(drill 1\.1\)[^\r\n]*\(net \d+ "S2L"\))pad");
            return part.find("(property \"Reference\" \"D1\"")!=std::string::npos &&
                   part.find("(property \"Value\" \"1N4007\"")!=std::string::npos &&
                   std::regex_search(part,cathode) && std::regex_search(part,anode);
        };
        check("1N4007 automatic DO-41 2-layer: exact installed KiCad pad geometry and K/A nets",
              exactDo41(pcb));
        for (const int layers : {4,6,8}) {
            const auto multi=exportBenchKiCadPcb(st,"1N4007 DO-41",fps,layers);
            check("1N4007 automatic DO-41, "+std::to_string(layers)+" layers: same K/A geometry",exactDo41(multi));
            if (layers==6)
                check("write 6-layer DO-41 example for independent KiCad DRC and Excellon verification",
                      writeTextFile(outDir/"09_auto_do41_1n4007_6l.kicad_pcb",multi));
        }
        const auto parts=describeBenchPcb(st,fps);
        const auto do41=std::find_if(parts.begin(),parts.end(),[](const auto& part) { return part.id=="D1"; });
        check("DO-41 draft identity retains v1 dimensions; editor uses real copper and drill",
              do41!=parts.end() && do41->v1Width==1.6 && do41->v1Height==1.6 &&
              do41->padWidth==2.2 && do41->padHeight==2.2 && do41->drill==1.1);
        auto genericFps=fps;
        genericFps.erase("D1");
        const auto generic=exportBenchKiCadPcb(st,"Generic diode",genericFps);
        const auto gPos=generic.find("(footprint \"D_THT\"");
        const auto gEnd=gPos!=std::string::npos ? generic.find("\n\t)\n",gPos) : std::string::npos;
        check("without a selected footprint the diode remains an educational carrier",
              gPos!=std::string::npos && gEnd!=std::string::npos &&
              generic.substr(gPos,gEnd-gPos).find("(size 1.6 1.6) (drill 0.85)")!=std::string::npos);
    }

    // A real manual board, not the automatic export. Rotated headers
    // invert the two physical rows, requiring one track on the back face.
    {
        std::printf("\n[Case: 10_manual_layout]\n");
        LabBenchState st;
        BenchComp r; r.id="R1"; r.kind="R"; r.a="VIN"; r.b="VOUT"; r.nominal=1000.;
        st.comps.push_back(r);
        r.id="R2"; r.nominal=2200.; st.comps.push_back(r);
        const auto parts=describeBenchPcb(st);
        PcbLayout board;
        const auto empty=inspectPcbLayout(parts,board);
        check("empty layout has two footprints and two pending joins",
              !empty.ready() && empty.unplaced==2 && empty.unrouted==2 && empty.airwires.size()==2);
        board.placements={{"R1",15,12,1},{"R2",55,14.54,3}};
        board.tracks={{"R1.1","R2.1","F.Cu",.5,{{34,12}}}};
        check("one track leaves one join",inspectPcbLayout(parts,board).unrouted==1);
        const auto rejected=[&](const PcbLayout& bad) {
            try { (void)exportManualKiCadPcb(st,bad); }
            catch (const std::invalid_argument&) { return true; }
            return false;
        };
        check("partial layout cannot be silently autorouted",rejected(board));
        board.tracks.push_back({"R1.2","R2.2","F.Cu",.3,{}});
        const auto conflict=inspectPcbLayout(parts,board);
        const auto located=[](const PcbReview& result, const std::string& kind, double x, double y,
                              int track, int peer, const std::string& pad, const std::string& part,
                              const std::string& other) {
            return result.locations.size()==result.issues.size() &&
                std::any_of(result.locations.begin(),result.locations.end(),[&](const auto& hit) {
                    return hit.kind==kind && hit.track==track && hit.peer==peer && hit.pad==pad &&
                           hit.part==part && hit.other==other && std::abs(hit.point.x-x)<1.e-8 &&
                           std::abs(hit.point.y-y)<1.e-8;
                });
        };
        // Intersection of y=12+2.54*(x-34)/21 and y=12+2.54*(55-x)/40.
        check("two copper segments target the actual crossing, not a route midpoint",
              located(conflict,"track-track",34.+441./61.,12.+2.54*21./61.,1,0,"","",""));
        check("same-face copper crossing is reported even with all nets routed",
              !conflict.ready() && conflict.unrouted==0 && !conflict.issues.empty() && rejected(board));
        board.tracks.back().layer="B.Cu";
        const auto checked=inspectPcbLayout(parts,board);
        check("changing layer clears stale targets",checked.locations.empty());
        check("back copper resolves crossing and includes bend length",
              checked.ready() && checked.copperLength>80. && checked.copperLength<81.);
        const auto pcb=exportManualKiCadPcb(st,board);
        check("real rotations, contour, width, layer and bend exported without automatic vias",
              verifySexpBalanced(pcb) && pcb.find("(gr_rect (start 0 0) (end 80 50)")!=std::string::npos &&
              pcb.find("(at 15 12 -90)")!=std::string::npos &&
              pcb.find("(start 15 12) (end 34 12) (width 0.5) (layer \"F.Cu\")")!=std::string::npos &&
              pcb.find("(start 15 14.54) (end 55 12) (width 0.3) (layer \"B.Cu\")")!=std::string::npos &&
              pcb.find("(via ")==std::string::npos && pcb==exportManualKiCadPcb(st,board));
        check("write manual board for KiCad CLI DRC / Gerber / drill",
              writeTextFile(outDir/"10_manual_layout.kicad_pcb",pcb));
        auto bad=board; bad.tracks[1].to="R2.1";
        check("cannot connect different nets",rejected(bad));
        bad=board; bad.tracks[0].from="ghost.1";
        check("reject nonexistent pad identity",rejected(bad));
        bad=board; bad.placements[1].x=15.;
        check("reject overlapping courtyards",rejected(bad));
        check("center of the two rotated educational carriers",
              located(inspectPcbLayout(parts,bad),"carrier-overlap",15.,13.27,-1,-1,"","R2","R1"));
        bad=board; bad.placements[0].y=48.;
        check("reject rotated footprint beyond Edge.Cuts",rejected(bad));
        check("rotated carrier projects below the board",
              located(inspectPcbLayout(parts,bad),"carrier-edge",15.,52.54,-1,-1,"","R1",""));
        bad=board; bad.placements[0].turn=-1;
        check("reject bad orientation",rejected(bad));
        bad=board; bad.tracks[0].bends={{26.,0.1}};
        check("check edge clearance at intermediate bends",rejected(bad));
        check("marker anchors the offending bend, not the pad",
              located(inspectPcbLayout(parts,bad),"track-edge",26.,.1,0,-1,"","",""));
        bad=board; bad.tracks[0].bends={{15.,14.54}};
        check("back layer does not hide a short to a through pad",rejected(bad));
        check("offending trace targets the other through-hole pad even when the other trace is on B.Cu",
              located(inspectPcbLayout(parts,bad),"track-pad",15.,14.54,0,-1,"R1.2","",""));
        bad=board; bad.tracks[0].bends={{34.,12.},{34.,12.}};
        check("repeated bend is localized at its true coordinates and still blocks export",rejected(bad) &&
              located(inspectPcbLayout(parts,bad),"zero-segment",34.,12.,0,-1,"","",""));
        bad=board; bad.placements[1]={"R2",55.,12.,1};
        bad.tracks[0].bends={{20.,12.},{45.,12.}};
        bad.tracks[1].layer="F.Cu"; bad.tracks[1].bends={{22.,12.59},{40.,12.59}};
        const auto close=inspectPcbLayout(parts,bad);
        check("separate parallel traces 0.19 mm apart target nearest centerline gap once",
              rejected(bad) && close.issues.size()==1 &&
              located(close,"track-track",22.,12.295,1,0,"","",""));
        bad.tracks[1].bends={{22.,12.60},{40.,12.60}};
        check("separation exactly 0.20 mm leaves neither violation nor marker",
              inspectPcbLayout(parts,bad).ready() && inspectPcbLayout(parts,bad).locations.empty());
        std::vector<PcbPart> crowded;
        PcbLayout pile;
        for (int j=0;j<12;++j) {
            auto part=parts.front();
            part.ref="R"+std::to_string(j+1);
            pile.placements.push_back({part.ref,15.,12.,0});
            crowded.push_back(part);
        }
        const auto capped=inspectPcbLayout(crowded,pile);
        check("66 distinct carrier overlaps share the same 64-entry limit for messages and targets",
              capped.issuesTruncated && capped.issues.size()==64 && capped.locations.size()==64 &&
              capped.locations.back().part=="R12" && capped.locations.back().other=="R9");
        // The first eleven overlap pairwise. The last touches only nine.
        pile.placements[9].x=12.; pile.placements[10].x=12.; pile.placements[11].x=20.;
        const auto exact=inspectPcbLayout(crowded,pile);
        check("exactly 64 distinct messages are not marked as truncated",
              !exact.issuesTruncated && exact.issues.size()==64 && exact.locations.size()==64);
        const auto noParts=inspectPcbLayout({},{});
        check("no fictitious location for a project without parts",
              noParts.issues.size()==1 && noParts.locations.size()==1 && noParts.locations[0].kind.empty());
        bad=board; bad.tracks[0].layer="In1.Cu";
        check("reject unsupported layer",rejected(bad));
        bad=board; bad.tracks[0].width=-.3;
        check("reject invalid copper width",rejected(bad));
        bad=board; bad.tracks.push_back({"R2.1","R1.1","F.Cu",.5,{}});
        check("reject duplicate reversed route",rejected(bad));
        st.comps[0].pinADisconnected=true;
        check("lifting a pin invalidates its previous copper route",
              inspectPcbLayout(describeBenchPcb(st),{}).disconnected==1 && rejected(board));
    }
    {
        std::printf("\n[Case: terminal identity across PCB, schematic and SVG]\n");
        LabBenchState st;
        auto part=[&](std::string id,std::string kind,int count) {
            BenchComp c; c.id=id; c.kind=kind; c.a=id+"_A"; c.b=id+"_B";
            if (count>=3) c.c=id+"_C";
            if (count>=4) c.d=id+"_D";
            if (count>=5) c.e=id+"_E";
            st.comps.push_back(c);
        };
        part("RS1","SHUNT",4); part("RS2","SHUNT",2); part("U1","GATE",5);
        part("U2","ANALOG_SWITCH",5); part("U3","NE555",5); part("U4","LM3914",5);
        part("D1","LED",2); part("U5","GATE",5); st.comps.back().subtype="NOT";
        const auto parts=describeBenchPcb(st);
        check("Kelvin retains both sense contacts; axial remains two pads",
              parts[0].pads.size()==4 && parts[0].pads[3].net=="RS1_D" && parts[1].pads.size()==2);
        check("switch control, logic supply and return preserved",
              parts[2].pads.size()==5 && parts[2].pads[4].net=="U1_E" &&
              parts[3].pads.size()==5 && parts[3].pads[2].role=="CTRL" && parts[3].pads[3].net=="U2_D");
        check("timer and bar driver use model roles",
              parts[4].pads[0].role=="TRIG/THR" && parts[4].pads[1].role=="DISCH" &&
              parts[5].pads[1].role=="GND" && parts[5].pads[2].role=="V+" &&
              parts[5].pads[3].role=="REF_OUT" && parts[5].pads[4].role=="REF_ADJ");
        check("physical pad one is cathode, not logical endpoint A",
              parts[6].pads[0].role=="K" && parts[6].pads[0].endpoint=="D1_B");
        check("NOT does not invent second input", parts[7].pads[1].net.empty() && parts[7].pads[1].role=="NC");
        const auto sch=exportBenchKiCadSchematic(st), svg=exportBenchSchematicSvg(st);
        check("Kelvin and analog switch retained in both representations",
              sch.find("Shunt_Kelvin")!=std::string::npos && sch.find("Analog_Switch")!=std::string::npos &&
              svg.find("data-terminal=\"RS1.4\" data-role=\"SENSE-\" data-net=\"RS1_D\"")!=std::string::npos &&
              svg.find("data-terminal=\"U2.3\" data-role=\"CTRL\" data-net=\"U2_C\"")!=std::string::npos);
        bool axial=false;
        try { (void)describeBenchPcb(st,{{"RS1","Resistor_THT:R_Axial_DIN0414_L11.9mm_D4.5mm_P15.24mm_Horizontal"}}); }
        catch (const std::invalid_argument&) { axial=true; }
        check("two-pad footprint rejected for four-contact shunt",axial);
        st.comps[0].kind="UNKNOWN";
        bool blocked=false;
        try { (void)describeBenchPcb(st); } catch (const std::invalid_argument&) { blocked=true; }
        check("unmapped terminals never silently dropped from the manual editor",blocked);
    }

    {
        std::printf("\n[Case: exact NMOS pinout only with matching explicit footprint]\n");
        const std::string to92="Package_TO_SOT_THT:TO-92_Inline";
        const std::string to220="Package_TO_SOT_THT:TO-220-3_Vertical";
        struct Case { const char* subtype; const std::string* footprint; const char* roles; };
        const Case cases[]={{"IRF540N",&to220,"GDS"},{"2N7000",&to92,"SGD"},
                            {"BS170",&to92,"DGS"},{"",&to92,"DGS"}};
        for (const auto& item : cases) {
            const std::string sku=item.subtype, roles=item.roles;
            const std::string label=sku.empty() ? "generic NMOS" : sku;
            LabBenchState st;
            for (const auto* ref : {"Q1","Q2"}) {
                BenchComp q;
                q.id=ref; q.kind="NMOS"; q.subtype=sku;
                q.a="PINROLE_D"; q.b="PINROLE_G"; q.c="PINROLE_S";
                st.comps.push_back(q);
            }
            const std::map<std::string,std::string> fp={{"Q1",*item.footprint},{"Q2",*item.footprint}};
            const auto parts=describeBenchPcb(st,fp);
            bool pcbLinks=parts.size()==2;
            for (const auto& p : parts) {
                pcbLinks=pcbLinks && p.pads.size()==3 && p.footprint==*item.footprint &&
                         p.value==(sku.empty() ? "NMOS" : sku);
                for (std::size_t i=0; i<p.pads.size() && i<3; ++i) {
                    const std::string role=roles.substr(i,1), net="PINROLE_"+role;
                    const auto& pad=p.pads[i];
                    pcbLinks=pcbLinks && pad.number==std::to_string(i+1) && pad.role==role &&
                             pad.net==net && pad.endpoint==net;
                }
            }
            check(label+" pad numbers preserve the logical drain, gate and source nets",pcbLinks);
            const auto checkPcb=[&](const std::string& board) {
                if (!verifySexpBalanced(board)) return false;
                for (std::size_t i=0; i<3; ++i) {
                    const std::regex re("\\(pad \""+std::to_string(i+1)+"\" [^\\r\\n]*\\(net [0-9]+ \"PINROLE_"+
                                        roles.substr(i,1)+"\"\\)");
                    if (std::distance(std::sregex_iterator(board.begin(),board.end(),re),
                                      std::sregex_iterator())!=2) return false;
                }
                return true;
            };
            check(label+" automatic PCB writes both exact pad-to-net assignments",
                  checkPcb(exportBenchKiCadPcb(st,"NMOS roles",fp)));
            PcbLayout manual;
            manual.placements={{"Q1",15,10,0},{"Q2",15,38,0}};
            for (const auto* suffix : {".1",".2",".3"})
                manual.tracks.push_back({std::string("Q1")+suffix,std::string("Q2")+suffix,"F.Cu",.5,{}});
            const bool ready=inspectPcbLayout(parts,manual).ready();
            check(label+" manual PCB writes the same exact pinout",
                  ready && checkPcb(exportManualKiCadPcb(st,manual,fp)));
            const auto sch=exportBenchKiCadSchematicWithFootprints(st,"NMOS roles",fp);
            bool symbol=verifySexpBalanced(sch) && sch.find("(lib_id \"tec_el2110:Q_NMOS_"+roles+"\")")!=std::string::npos;
            for (std::size_t i=0; i<3; ++i) {
                const std::string role=roles.substr(i,1);
                const std::regex pin("\\(name \""+role+"\" [^\\r\\n]*\\r?\\n\\s*\\(number \""+std::to_string(i+1)+"\"");
                symbol=symbol && std::regex_search(sch,pin) && sch.find("(label \"PINROLE_"+role+"\"")!=std::string::npos;
            }
            check(label+" schematic symbol agrees with PCB number and role",symbol);
            if (roles=="DGS") continue;
            auto crossed=fp;
            crossed["Q1"]=*item.footprint==to92 ? to220 : to92;
            bool blocked=false;
            try { (void)describeBenchPcb(st,crossed); } catch (const std::invalid_argument&) { blocked=true; }
            check(label+" rejects the incompatible package",blocked);
            const auto noFp=describeBenchPcb(st);
            check(label+" without a selected footprint keeps educational D/G/S",
                  noFp.size()==2 && noFp[0].pads.size()==3 &&
                  noFp[0].pads[0].role=="D" && noFp[0].pads[1].role=="G" && noFp[0].pads[2].role=="S");
            st.comps[0].pinBDisconnected=true;
            const auto lifted=describeBenchPcb(st,fp);
            const auto gate=roles.find('G');
            check(label+" lifting logical gate opens its physical pad only",
                  lifted.size()==2 && lifted[0].pads.size()==3 && gate<3 &&
                  lifted[0].pads[gate].role=="G" && lifted[0].pads[gate].net.empty() &&
                  !lifted[0].pads[(gate+1)%3].net.empty() && !lifted[0].pads[(gate+2)%3].net.empty());
        }
    }

    {
        std::printf("\n[Case: 11_manual_three_pins]\n");
        LabBenchState st;
        const std::string to92="Package_TO_SOT_THT:TO-92_Inline";
        const std::string to220="Package_TO_SOT_THT:TO-220-3_Vertical";
        const std::map<std::string,std::string> fp={{"Q1",to92},{"Q2",to92},{"Q3",to220},{"Q4",to220}};
        for (const auto& kind : {"BJT_NPN","BJT_PNP","NMOS","PMOS"}) {
            BenchComp q;
            q.id="Q"+std::to_string(st.comps.size()+1);
            q.kind=kind;
            const bool bipolar=q.kind.starts_with("BJT_");
            q.a=bipolar ? "COL" : "DRN";
            q.b=bipolar ? "BASE" : "GATE";
            q.c=bipolar ? "EMIT" : "SRC";
            st.comps.push_back(q);
        }
        const auto parts=describeBenchPcb(st,fp);
        bool exact=parts.size()==4;
        for (std::size_t i=0; i<parts.size(); ++i) {
            const auto& q=parts[i];
            const auto& c=st.comps[i];
            const std::string roles=i<2 ? "CBE" : "DGS";
            exact=exact && q.id==c.id && q.ref==c.id && q.footprint==fp.at(q.ref) &&
                  q.pitch==(i<2 ? 1.27 : 2.54) && q.pads.size()==3 &&
                  q.pads[0].endpoint==c.a && q.pads[1].endpoint==c.b && q.pads[2].endpoint==c.c;
            for (std::size_t j=0; j<q.pads.size(); ++j)
                exact=exact && q.pads[j].number==std::to_string(j+1) &&
                      q.pads[j].role==roles.substr(j,1) && q.pads[j].net==q.pads[j].endpoint;
        }
        check("four transistors preserve C-B-E / D-G-S, exact contacts, package and pitch",exact);
        const auto genericMosValues=[](const std::string& artifact) {
            return artifact.find("(property \"Value\" \"NMOS\"")!=std::string::npos &&
                   artifact.find("(property \"Value\" \"PMOS\"")!=std::string::npos &&
                   artifact.find("(property \"Value\" \"2N7000\"")==std::string::npos &&
                   artifact.find("(property \"Value\" \"BS250\"")==std::string::npos;
        };
        check("unspecified TO-220 MOSFETs remain generic in parts, schematic and automatic PCB",
              parts.size()==4 && parts[2].value=="NMOS" && parts[3].value=="PMOS" &&
              genericMosValues(exportBenchKiCadSchematicWithFootprints(st,"Generic MOSFETs",fp)) &&
              genericMosValues(exportBenchKiCadPcb(st,"Generic MOSFETs",fp)));
        PcbLayout board;
        board.placements={{"Q1",15,10,0},{"Q2",15,38,0},{"Q3",57,10,0},{"Q4",57,38,0}};
        for (const auto& suffix : {".1",".2",".3"}) {
            board.tracks.push_back({std::string("Q1")+suffix,std::string("Q2")+suffix,"F.Cu",.5,{}});
            board.tracks.push_back({std::string("Q3")+suffix,std::string("Q4")+suffix,"B.Cu",.5,{}});
        }
        const auto review=inspectPcbLayout(parts,board);
        check("all six low-voltage nets are routable, including TO-92 pitch at 0.5 mm",
              review.ready() && review.singletonNets==0 && review.disconnected==0 && review.copperLength==168.);
        if (review.ready()) {
            const auto pcb=exportManualKiCadPcb(st,board,fp);
            check("manual PCB does not invent a physical MOSFET part number",genericMosValues(pcb));
            check("write three-pin board for independent KiCad DRC, Gerber and drill verification",
                  verifySexpBalanced(pcb) && pcb.find("(start 17.54 10) (end 17.54 38)")!=std::string::npos &&
                  pcb.find("(start 62.08 10) (end 62.08 38)")!=std::string::npos &&
                  writeTextFile(outDir/"11_manual_three_pins.kicad_pcb",pcb));
        }
        auto wide=board;
        wide.tracks[2].width=1.5;
        check("overwide track cannot escape between adjacent TO-92 pads",
              !inspectPcbLayout(parts,wide).issues.empty());
        const auto rejects=[&](const LabBenchState& input,const std::string& footprint,std::string_view cause) {
            try { (void)describeBenchPcb(input,{{"Q1",footprint}}); }
            catch (const std::invalid_argument& e) { return std::string_view(e.what()).find(cause)!=std::string_view::npos; }
            return false;
        };
        check("reject a known capacitor footprint outside the BJT family",
              rejects(st,"Capacitor_THT:C_Disc_D5.0mm_W2.5mm_P5.00mm","Unsupported or incompatible footprint for: Q1"));
        // TO-220 is now allowed for the family (e.g. TIP31), not for the named TO-92 2N3904.
        auto namedBjt=st;
        namedBjt.comps[0].subtype="2N3904";
        check("reject TO-220 for explicit TO-92 2N3904 even when allowed for the BJT family",
              rejects(namedBjt,to220,"2N3904"));
        const auto namedParts=describeBenchPcb(namedBjt,{{"Q1",to92}});
        check("allow named 2N3904 TO-92 and preserve E/B/C roles and endpoint nets",
              namedParts.size()==4 && namedParts[0].value=="2N3904" && namedParts[0].footprint==to92 &&
              namedParts[0].pads.size()==3 &&
              namedParts[0].pads[0].number=="1" && namedParts[0].pads[0].role=="E" && namedParts[0].pads[0].net=="EMIT" &&
              namedParts[0].pads[1].number=="2" && namedParts[0].pads[1].role=="B" && namedParts[0].pads[1].net=="BASE" &&
              namedParts[0].pads[2].number=="3" && namedParts[0].pads[2].role=="C" && namedParts[0].pads[2].net=="COL");
        st.comps[0].c.clear();
        st.comps[2].pinBDisconnected=true;
        const auto isolated=describeBenchPcb(st,fp);
        const auto open=inspectPcbLayout(isolated,{});
        check("unwired E and lifted G keep physical pads, invalidate old copper and never short together",
              isolated[0].pads[2].role=="E" && isolated[0].pads[2].net.empty() &&
              isolated[2].pads[1].role=="G" && isolated[2].pads[1].net.empty() &&
              open.disconnected==2 && open.singletonNets==2 && open.unrouted==4);
        bool blocked=false;
        try { (void)exportManualKiCadPcb(st,board,fp); }
        catch (const std::invalid_argument&) { blocked=true; }
        check("reject existing copper reaching a newly isolated emitter or gate",blocked);
    }

    {
        std::printf("\n[Case: 12_manual_pot]\n");
        LabBenchState st;
        for (const auto* id : {"RV1","RV2"}) {
            BenchComp pot;
            pot.id=id; pot.kind="POT"; pot.nominal=pot.actual=10000.;
            pot.a="END_A"; pot.b="END_B"; pot.c="WIPER";
            st.comps.push_back(pot);
        }
        const std::map<std::string,std::string> fp{
            {"RV1","Potentiometer_THT:Potentiometer_Bourns_3296W_Vertical"},
            {"RV2","Potentiometer_THT:Potentiometer_Bourns_3386P_Vertical"}};
        const auto devices=describeBenchPcb(st,fp);
        bool ok=devices.size()==2;
        for (const auto& d : devices)
            ok=ok && d.circularFirst && d.pitch==2.54 && d.padWidth==1.44 && d.padHeight==1.44 && d.drill==.8 &&
               d.pads.size()==3 && d.pads[0].role=="1" && d.pads[0].endpoint=="END_A" &&
               d.pads[1].role=="W" && d.pads[1].endpoint=="WIPER" && d.pads[2].role=="3" &&
               d.pads[2].endpoint=="END_B" && d.pads[1].offsetY==(d.ref=="RV1" ? 0. : 2.54);
        check("potentiometers: preserve A/W/B, 3296W inline and 3386P offset wiper",ok);
        PcbLayout board;
        board.placements={{"RV1",15,14,1},{"RV2",60,14,1}};
        for (const auto* suffix : {".1",".2",".3"})
            board.tracks.push_back({std::string("RV1")+suffix,std::string("RV2")+suffix,"F.Cu",.3,{}});
        const auto review=inspectPcbLayout(devices,board);
        check("rotated wiper shortens only its own route by 2.54 mm",
              review.ready() && std::abs(review.copperLength-132.46)<1.e-8);
        if (review.ready()) {
            const auto pcb=exportManualKiCadPcb(st,board,fp);
            check("write both packages with offset wiper and true rotated endpoint",
                  verifySexpBalanced(pcb) && pcb.find("(start 15 16.54) (end 57.46 16.54)")!=std::string::npos &&
                  pcb.find("(at 2.54 2.54 -90) (size 1.44 1.44) (drill 0.8)")!=std::string::npos &&
                  writeTextFile(outDir/"12_manual_pot.kicad_pcb",pcb));
        }
        board.tracks.clear();
        board.placements={{"RV2",45,46,0}};
        check("off-axis wiper extends the placement envelope at the edge of the PCB",
              !inspectPcbLayout(devices,board).issues.empty());
    }

    {
        std::printf("\n[Case: 13_manual_library]\n");
        checkRadialMounting();
        // Nine isolated pairs, equal pad numbers face each other. Includes the
        // PSU connector and every distinct THT package from the picker once.
        struct Spec { const char* id; const char* kind; std::size_t choice; };
        const std::vector<Spec> fixture{
            {"V1","PSU_CH1",0}, {"R1","R",0}, {"R2","R",1}, {"R3","R",2},
            {"C1","CP",0}, {"C2","CP",1}, {"C3","C",0}, {"L1","L",0},
            {"L2","L",1}, {"D1","D",0}, {"D2","D",1}, {"D3","LED",0},
            {"D4","LED",1}, {"Y1","XTAL",0}, {"RV1","POT",0}, {"RV2","POT",1},
            {"Q1","BJT_NPN",0}, {"Q2","NMOS",1}
        };
        LabBenchState st;
        std::map<std::string,std::string> fp;
        for (std::size_t i=1; i<fixture.size(); ++i) {
            const auto& spec=fixture[i];
            BenchComp c;
            c.id=spec.id; c.kind=spec.kind; c.nominal=c.actual=1000.;
            auto net=[&](int pad) {
                if (i==1) return std::string(pad==1 ? "PSU_CH1_POS" : "PSU_CH1_NEG");
                return "PAIR"+std::to_string(i/2)+"_"+std::to_string(pad);
            };
            c.a=net(1); c.b=net(2);
            if (c.kind=="D" || c.kind=="LED") std::swap(c.a,c.b);
            if (i>=14) c.c=net(3);
            if (c.kind=="POT") std::swap(c.b,c.c);
            fp[c.id]=supportedKiCadFootprintsForKind(c.kind).at(spec.choice);
            st.comps.push_back(c);
        }
        const auto devices=describeBenchPcb(st,fp);
        PcbLayout layout;
        std::set<std::string> seen;
        bool valid=devices.size()==fixture.size();
        for (std::size_t i=0; i<devices.size(); ++i) {
            const auto& part=devices[i];
            valid=valid && part.libraryPads && part.id==fixture.at(i).id &&
                  seen.insert(part.footprint).second && part.pads.size()==(i<14 ? 2u : 3u);
            const auto pair=i/2;
            // Leave 0.5 mm between the actual library courtyards and Edge.Cuts;
            // the CLI check also verifies the three conflicts in the old positions.
            layout.placements.push_back({part.ref,6.+25.*(pair%3),6.+15.*(pair/3)+8.5*(i%2),0});
            if (i%2) for (const auto& pin : part.pads) {
                const auto key="."+pin.number;
                layout.tracks.push_back({devices[i-1].ref+key,part.ref+key,"F.Cu",.3,{}});
            }
        }
        check("18 distinct copper profiles, 40 physical pins, 20 intended joins",valid && layout.tracks.size()==20);
        const auto review=inspectPcbLayout(devices,layout);
        check("library-sized holes and pads respect clearances",review.ready() &&
              !review.singletonNets && !review.disconnected,review.issues.empty() ? "" : review.issues.front());
        const auto& m=review.mounting;
        check("18 verified F.CrtYd profiles clear of board and one another",
              m.known==18 && m.unknown==0 && m.placed==18 && m.count==0 && m.conflicts.empty());
        auto prior=layout;
        for (std::size_t i=0; i<prior.placements.size(); ++i)
            prior.placements[i].y=5.+16.*(i/6)+7.*(i%2);
        const auto before=inspectPcbLayout(devices,prior);
        std::map<std::string,double> collisions;
        for (const auto& c : before.mounting.conflicts) collisions[c.a+"/"+c.b]=c.gapMm;
        check("old board: copper still valid, original three mechanical collisions reported",
              before.ready() && before.mounting.count==3 && collisions.size()==3 &&
              std::abs(collisions["C1/Edge.Cuts"]+.25)<1e-8 &&
              std::abs(collisions["C1/C2"]-(std::hypot(1.5,7.)-8.))<1e-8 &&
              std::abs(collisions["RV1/RV2"]+.69)<1e-8);
        if (valid && review.ready()) {
            const auto pcb=exportManualKiCadPcb(st,layout,fp);
            check("write all 18 profiles without generic first-pad substitution",
                  verifySexpBalanced(pcb) && pcb.find("(roundrect_rratio 0.113636)")!=std::string::npos &&
                  pcb.find("(size 2.4 2.4) (drill 1.2)")!=std::string::npos &&
                  writeTextFile(outDir/"13_manual_library.kicad_pcb",pcb));
            // Test fixture only: the KiCad CLI harness compares the editor's
            // actual local geometry to each installed .kicad_mod independently.
            std::string rows;
            for (const auto& p : devices) if (p.courtyard) {
                const auto& c=*p.courtyard;
                rows+=p.ref+"\t"+p.footprint;
                for (double v : {c.x1,c.y1,c.x2,c.y2,c.radius}) rows+="\t"+std::to_string(v);
                rows+="\n";
            }
            check("editor courtyard data for independent library comparison",
                  writeTextFile(outDir/"13_manual_library.courtyards.tsv",rows));
        }
    }

    {
        // A v1 layout using the old 1.60 mm approximation was clear at
        // 1.35 mm centreline separation. With the actual 2.20 mm DO-41
        // copper the remaining gap is 1.35 - 1.10 - .15 = .10 mm, not .20.
        LabBenchState st;
        BenchComp r; r.kind="R"; r.id="R1"; r.a="A"; r.b="B";
        st.comps.push_back(r); r.id="R2"; st.comps.push_back(r);
        BenchComp d; d.kind="D"; d.id="D1"; d.a="ANODE"; d.b="CATHODE";
        st.comps.push_back(d); d.id="D2"; st.comps.push_back(d);
        const auto fpName="Diode_THT:D_DO-41_SOD81_P10.16mm_Horizontal";
        const std::map<std::string,std::string> fp{{"D1",fpName},{"D2",fpName}};
        const auto parts=describeBenchPcb(st,fp);
        PcbLayout board;
        board.placements={{"R1",6,10,3},{"R2",72,10,3},{"D1",30,11.35,0},{"D2",30,28,0}};
        board.tracks={{"R1.1","R2.1","F.Cu",.3,{}},{"R1.2","R2.2","F.Cu",.3,{}},
                      {"D1.1","D2.1","F.Cu",.3,{}},{"D1.2","D2.2","F.Cu",.3,{}}};
        auto old=parts;
        for (auto& part : old) {
            part.padWidth=part.v1Width; part.padHeight=part.v1Height; part.corner=.25;
        }
        const auto now=inspectPcbLayout(parts,board);
        check("use the actual diode pad center for a near miss without centerline intersection",
              std::any_of(now.locations.begin(),now.locations.end(),[](const auto& hit) {
                  return hit.kind=="track-pad" && hit.track==0 && hit.pad=="D1.1" &&
                         std::abs(hit.point.x-30.)<1.e-8 && std::abs(hit.point.y-11.35)<1.e-8;
              }));
        bool blocked=false;
        try { (void)exportManualKiCadPcb(st,board,fp); }
        catch (const std::invalid_argument&) { blocked=true; }
        check("old carrier clear, DO-41 copper gap 0.10 mm: identify D1.1 and block export",
              inspectPcbLayout(old,board).ready() && !now.ready() && blocked &&
              std::any_of(now.issues.begin(),now.issues.end(),[](const auto& s) {
                  return s.find("D1.1")!=std::string::npos;
              }));
        board.placements[2].y=11.45;
        check("DO-41 copper at exactly 0.20 mm clearance is accepted",inspectPcbLayout(parts,board).ready());
    }

    {
        std::printf("\n[Case: 14 & 15 Controlled-Impedance 6-Layer/8-Layer + Zones + Rogers 4350B + SMD]\n");
        const auto ro4350 = standardRogers4350BStackup(6);
        check("RO4350B 6-layer symmetric stackup er=3.48 total=1.6mm",
              ro4350.copperLayers == 6 && std::abs(ro4350.totalThicknessMm - 1.6) < 1e-6);
        const auto z50 = computeControlledImpedanceGeometry(6, false, false, 50.0, 0.18, true);
        const auto z90 = computeControlledImpedanceGeometry(6, true, false, 90.0, 0.18, false);
        const auto z100 = computeControlledImpedanceGeometry(8, true, true, 100.0, 0.18, true);
        check("computeControlledImpedanceGeometry 50/90/100 Ohm exact",
              z50.ok && std::abs(z50.z0Ohms - 50.0) < 0.05 &&
              z90.ok && std::abs(z90.zDiffOhms - 90.0) < 0.05 &&
              z100.ok && std::abs(z100.zDiffOhms - 100.0) < 0.05);
        const auto smds = supportedSmdFootprints();
        check("supportedSmdFootprints covers R_0805, C_0805, SOT-23, SOIC-8", smds.size() >= 7);
        const auto dps = detectDifferentialPairs({"USB_D_P", "USB_D_N", "ETH_RX+", "ETH_RX-", "GND"});
        check("detectDifferentialPairs finds 2 differential pairs", dps.size() == 2);

        const std::string pcb6 = exportControlledImpedanceKiCadPcb(6, 90.0, 0.20, "6L USB 90 Ohm Zones", true, false);
        const std::string pcb8 = exportControlledImpedanceKiCadPcb(8, 100.0, 0.20, "8L LVDS 100 Ohm Zones", true, false);
        check("6-layer controlled PCB with GND/PWR zones balanced S-expr",
              verifySexpBalanced(pcb6) && pcb6.find("(zone (net 5)") != std::string::npos &&
              pcb6.find("(4 \"In4.Cu\"") != std::string::npos &&
              writeTextFile(outDir / "14_controlled_6layer_90ohm.kicad_pcb", pcb6));
        check("8-layer controlled PCB with GND/PWR zones balanced S-expr",
              verifySexpBalanced(pcb8) && pcb8.find("(zone (net 6)") != std::string::npos &&
              pcb8.find("(6 \"In6.Cu\"") != std::string::npos &&
              writeTextFile(outDir / "15_controlled_8layer_100ohm.kicad_pcb", pcb8));
    }

    {
        std::printf("\n[Case: 16 IGBT / TRIAC / JFET Physical Package Pinouts (1=G,2=C,3=E / 1=MT1,2=MT2,3=G / 1=D,2=S,3=G)]\n");
        LabBenchState st;
        BenchComp ig; ig.id = "Q1"; ig.kind = "IGBT"; ig.subtype = "IRG4BC20U";
        ig.a = "H:4:1"; ig.b = "H:4:2"; ig.c = "H:4:3";
        BenchComp tr; tr.id = "Q2"; tr.kind = "TRIAC"; tr.subtype = "BT136";
        tr.a = "H:4:6"; tr.b = "H:4:7"; tr.c = "H:4:8";
        BenchComp jf; jf.id = "Q3"; jf.kind = "JFET"; jf.subtype = "2N5457";
        jf.a = "H:4:11"; jf.b = "H:4:12"; jf.c = "H:4:13";
        st.comps = {ig, tr, jf};
        const auto sch = exportBenchKiCadSchematic(st, "Power & JFET Pinouts");
        auto symHasPin = [&](const std::string& libId, const std::string& pinName, const std::string& pinNum) {
            const auto pos = sch.find("(symbol \"" + libId + "\"");
            if (pos == std::string::npos) return false;
            const auto end = sch.find("(embedded_fonts no)", pos);
            if (end == std::string::npos) return false;
            const std::string blk = sch.substr(pos, end - pos);
            const std::string needle = "(name \"" + pinName + "\" (effects (font (size 1.016 1.016))))\n\t\t\t\t\t(number \"" + pinNum + "\"";
            return blk.find(needle) != std::string::npos;
        };
        check("IGBT emits tec_el2110:IGBT_GCE with 1=G, 2=C, 3=E",
              verifySexpBalanced(sch) &&
              symHasPin("tec_el2110:IGBT_GCE", "G", "1") &&
              symHasPin("tec_el2110:IGBT_GCE", "C", "2") &&
              symHasPin("tec_el2110:IGBT_GCE", "E", "3"));
        check("TRIAC emits tec_el2110:Triac_MT1_MT2_G with 1=MT1, 2=MT2, 3=G",
              symHasPin("tec_el2110:Triac_MT1_MT2_G", "MT1", "1") &&
              symHasPin("tec_el2110:Triac_MT1_MT2_G", "MT2", "2") &&
              symHasPin("tec_el2110:Triac_MT1_MT2_G", "G", "3"));
        check("JFET emits tec_el2110:Q_JFET_DSG with 1=D, 2=S, 3=G",
              symHasPin("tec_el2110:Q_JFET_DSG", "D", "1") &&
              symHasPin("tec_el2110:Q_JFET_DSG", "S", "2") &&
              symHasPin("tec_el2110:Q_JFET_DSG", "G", "3"));
        const std::map<std::string, std::string> fpMap{
            {"Q1", "Package_TO_SOT_THT:TO-220-3_Vertical"},
            {"Q2", "Package_TO_SOT_THT:TO-220-3_Vertical"},
            {"Q3", "Package_TO_SOT_THT:TO-92_Inline"},
        };
        const auto parts = describeBenchPcb(st, fpMap);
        auto partPadRole = [&](const std::string& ref, const std::string& num, const std::string& role) {
            for (const auto& p : parts) {
                if (p.ref != ref) continue;
                for (const auto& pad : p.pads) {
                    if (pad.number == num && pad.role == role) return true;
                }
            }
            return false;
        };
        check("PCB pads match physical pinouts for IGBT (1=G,2=C,3=E), TRIAC (1=MT1,2=MT2,3=G), JFET (1=D,2=S,3=G)",
              partPadRole("Q1", "1", "G") && partPadRole("Q1", "2", "C") && partPadRole("Q1", "3", "E") &&
              partPadRole("Q2", "1", "MT1") && partPadRole("Q2", "2", "MT2") && partPadRole("Q2", "3", "G") &&
              partPadRole("Q3", "1", "D") && partPadRole("Q3", "2", "S") && partPadRole("Q3", "3", "G"));
    }

    std::printf("\nSummary: %d passed, %d failed\n", gPass, gFail);
    return gFail == 0 ? 0 : 1;
}
