// kicad_exporter_tests.cpp — Standalone C++23 unit tests & fixture exporter for
// lab::schematics (KiCad 10 .kicad_sch exporter, live 2D SVG renderer, and MCP summary).

#include "schematics/kicad_exporter.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <fstream>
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

    std::printf("\nSummary: %d passed, %d failed\n", gPass, gFail);
    return gFail == 0 ? 0 : 1;
}
