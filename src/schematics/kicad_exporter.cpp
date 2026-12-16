// kicad_exporter.cpp — Real KiCad 10 (.kicad_sch S-expression) exporter and
// pure C++23 live 2D SVG schematic renderer for the TEC EL-2110 Electronics Lab Emulator.
// Standalone implementation (depends only on lab_circuit.h structs + C++23 STL).

#include "schematics/kicad_exporter.h"
#include "schematics/pcb_impedance.h"
#include "schematics/pcb_router.h"
#include "bench_display_nets.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <map>
#include <numbers>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace lab::schematics {
namespace {

// ============================================================================
// String, Number, UUID & Escaping Utilities
// ============================================================================

std::vector<std::string> splitColon(const std::string& s) {
    std::vector<std::string> out;
    std::size_t start = 0;
    while (start <= s.size()) {
        std::size_t pos = s.find(':', start);
        if (pos == std::string::npos) {
            out.push_back(s.substr(start));
            break;
        }
        out.push_back(s.substr(start, pos - start));
        start = pos + 1;
    }
    return out;
}

std::string toUpperAscii(std::string_view sv) {
    std::string out;
    out.reserve(sv.size());
    for (unsigned char c : sv) {
        out.push_back(static_cast<char>(std::toupper(c)));
    }
    return out;
}

std::string trimDouble(double v, int maxDecimals = 3) {
    if (!std::isfinite(v)) return "0";
    if (std::fabs(v) < 1e-12) v = 0.0;
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.*f", maxDecimals, v);
    std::string s(buf);
    if (s.find('.') != std::string::npos) {
        while (!s.empty() && s.back() == '0') s.pop_back();
        if (!s.empty() && s.back() == '.') s.pop_back();
    }
    if (s == "-0") s = "0";
    return s;
}

std::string fmtCoord(double v) {
    // KiCad mm coordinates cleanly trimmed to up to 4 decimals
    return trimDouble(v, 4);
}

std::string fmtSvgNum(double v) {
    return trimDouble(v, 2);
}

std::string formatOhms(double r) {
    if (!std::isfinite(r) || r < 0.0) return "0 Ohm";
    if (r >= 1e6) return trimDouble(r / 1e6, 2) + " MOhm";
    if (r >= 1e3) return trimDouble(r / 1e3, 2) + " kOhm";
    return trimDouble(r, 2) + " Ohm";
}

std::string formatFarads(double c) {
    if (!std::isfinite(c) || c <= 0.0) return "0 F";
    if (c >= 0.1) return trimDouble(c, 3) + " F";
    if (c >= 1e-6) return trimDouble(c * 1e6, 2) + " uF";
    if (c >= 1e-9) return trimDouble(c * 1e9, 2) + " nF";
    return trimDouble(c * 1e12, 2) + " pF";
}

std::string formatHenrys(double l) {
    if (!std::isfinite(l) || l <= 0.0) return "0 H";
    if (l >= 1.0) return trimDouble(l, 3) + " H";
    if (l >= 1e-3) return trimDouble(l * 1e3, 2) + " mH";
    if (l >= 1e-6) return trimDouble(l * 1e6, 2) + " uH";
    return trimDouble(l * 1e9, 2) + " nH";
}

std::string formatHz(double f) {
    if (!std::isfinite(f) || f <= 0.0) return "0 Hz";
    if (f >= 1e6) return trimDouble(f / 1e6, 2) + " MHz";
    if (f >= 1e3) return trimDouble(f / 1e3, 2) + " kHz";
    return trimDouble(f, 2) + " Hz";
}

std::string formatAmps(double a) {
    if (!std::isfinite(a) || a <= 0.0) return "0 A";
    if (a >= 1.0) return trimDouble(a, 2) + " A";
    return trimDouble(a * 1e3, 1) + " mA";
}

std::string formatLiveVoltage(double v) {
    if (!std::isfinite(v)) return "0.00 V";
    if (std::fabs(v) < 0.0005) return "0.00 V";
    char buf[64];
    if (v > 0.0) std::snprintf(buf, sizeof(buf), "+%.2f V", v);
    else std::snprintf(buf, sizeof(buf), "%.2f V", v);
    return buf;
}

std::string sexpEscape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 4);
    for (unsigned char c : s) {
        if (c == '\\') out += "\\\\";
        else if (c == '"') out += "\\\"";
        else if (c == '\n') out += "\\n";
        else if (c == '\r') continue;
        else if (c == '\t') out += ' ';
        else if (c >= 0x20) out.push_back(static_cast<char>(c));
    }
    return out;
}

std::string xmlEscape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (unsigned char c : s) {
        switch (c) {
            case '&': out += "&amp;"; break;
            case '<': out += "&lt;"; break;
            case '>': out += "&gt;"; break;
            case '"': out += "&quot;"; break;
            case '\'': out += "&apos;"; break;
            default:
                if (c >= 0x20) out.push_back(static_cast<char>(c));
                break;
        }
    }
    return out;
}

std::string jsonEscape(const std::string& s) {
    std::string out = "\"";
    out.reserve(s.size() + 8);
    for (unsigned char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned>(c));
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(c));
                }
                break;
        }
    }
    out += '"';
    return out;
}

bool isValidHexColor(const std::string& s) {
    if (s.size() != 7 || s[0] != '#') return false;
    for (std::size_t i = 1; i < 7; ++i) {
        if (!std::isxdigit(static_cast<unsigned char>(s[i]))) return false;
    }
    return true;
}

// Deterministic RFC-4122 v4-formatted UUID generator (SplitMix64 + FNV-1a)
struct UuidGen {
    std::uint64_t counter = 1;
    std::uint64_t seed = 0x5445435F454C3231ULL; // "TEC_EL21"

    static std::uint64_t splitmix64(std::uint64_t x) {
        x += 0x9E3779B97F4A7C15ULL;
        x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ULL;
        x = (x ^ (x >> 27)) * 0x94D049BB133111EBULL;
        return x ^ (x >> 31);
    }

    static std::uint64_t fnv1a(std::string_view sv, std::uint64_t h) {
        for (unsigned char c : sv) {
            h ^= static_cast<std::uint64_t>(c);
            h *= 0x100000001B3ULL;
        }
        return h;
    }

    std::string next(std::string_view tag) {
        const std::uint64_t seq = counter++;
        const std::uint64_t h1 = splitmix64(fnv1a(tag, seed ^ (seq * 0x9E3779B97F4A7C15ULL)));
        const std::uint64_t h2 = splitmix64(h1 ^ (seq + 0xA0761D6478BD642FULL));

        std::uint32_t d1 = static_cast<std::uint32_t>(h1 >> 32);
        std::uint16_t d2 = static_cast<std::uint16_t>((h1 >> 16) & 0xFFFFU);
        std::uint16_t d3 = static_cast<std::uint16_t>((h1 & 0x0FFFU) | 0x4000U); // version 4
        std::uint16_t d4 = static_cast<std::uint16_t>(((h2 >> 48) & 0x3FFFU) | 0x8000U); // RFC 4122 variant
        std::uint64_t d5 = h2 & 0x0000FFFFFFFFFFFFULL;

        char buf[40];
        std::snprintf(buf, sizeof(buf), "%08x-%04x-%04x-%04x-%012llx",
                      d1, d2, d3, d4, static_cast<unsigned long long>(d5));
        return buf;
    }
};

// ============================================================================
// Standalone Local Breadboard Net Resolver (exact parity with lab_circuit.cpp)
// ============================================================================

struct UnionFind {
    std::map<std::string, std::string> p;
    std::string find(const std::string& x) {
        auto it = p.find(x);
        if (it == p.end()) {
            p[x] = x;
            return x;
        }
        if (it->second == x) return x;
        return it->second = find(it->second);
    }
    void unite(const std::string& a, const std::string& b) {
        auto ra = find(a);
        auto rb = find(b);
        if (ra != rb) p[ra] = rb;
    }
};

std::string localRawNetOfEndpoint(const std::string& key) {
    if (key.empty()) return {};
    if (key.rfind("H:", 0) == 0) {
        auto p = splitColon(key);
        if (p.size() >= 3) {
            int col = std::atoi(p[1].c_str());
            int row = std::atoi(p[2].c_str());
            return (col < 10 ? "S" : "B2S") + std::to_string(row) + (col % 10 < 5 ? "L" : "R");
        }
    }
    if (key.rfind("RAIL:", 0) == 0) {
        auto p = splitColon(key);
        if (p.size() >= 3) {
            int idx = std::atoi(p[1].c_str());
            int row = std::atoi(p[2].c_str());
            return "RAIL" + std::to_string(idx) + "_" + std::to_string(row / 21);
        }
    }
    if (key == "GEN2_GND") return "GEN_GND";
    if (key == "PSU_POS") return "PSU_CH1_POS";
    if (key == "PSU_NEG") return "PSU_CH1_NEG";
    return key;
}

std::string sanitizeNetLabel(const std::string& raw) {
    if (raw == "0" || raw == "GND") return "GND";
    std::string out;
    out.reserve(raw.size());
    for (unsigned char c : raw) {
        if (std::isalnum(c) || c == '_' || c == '-' || c == '+' || c == '.' || c == ':') {
            out.push_back(static_cast<char>(c));
        } else {
            out.push_back('_');
        }
    }
    if (out.empty()) out = "NET";
    return out;
}

// ============================================================================
// Normalized Schematic Model (shared by KiCad 10, Live 2D SVG, and Summary)
// ============================================================================

struct ResolvedPin {
    std::string number;     // KiCad pin number ("1", "2", ...)
    std::string name;       // Human / symbol pin name ("A", "K", "+", "-", "C", "B", "E", ...)
    std::string rawEp;      // Original endpoint string from BenchComp/Source
    std::string canonNet;   // "0" for ground, "" if disconnected/empty, else canonical union root
    std::string netLabel;   // Clean display label ("GND", "PSU_CH1_POS", "S10L", ...)
    bool disconnected = false;
};

struct ResolvedDevice {
    bool isSource = false;
    std::string ref;           // Valid annotated KiCad reference ("R1", "C1", "V1", "U1", ...)
    std::string origId;        // Original BenchComp::id or source id ("Rm", "PSU_CH1", ...)
    std::string kind;          // Canonical kind ("R","C","CP","L","D","ZENER","LED","NTC","LDR","FUSE","SW","POT","BJT_NPN","BJT_PNP","NMOS","GATE","OPAMP","NE555","LM3914","PSU_CH1","PSU_CH2","GEN_CH1","GEN_CH2")
    std::string libId;         // Embedded KiCad lib_id ("tec_el2110:R", ...)
    std::string footprint;     // Explicit physical instance only; never a symbol default.
    std::string value;         // Clean display value ("1 kOhm", "10 nF", "1N4004", "2N2222", "LM741")
    std::string subtype;       // Subtype (e.g., "AND", "NAND", "1N4004", "LM741", wave type for GEN)
    std::string failure;       // Failure mode if damaged
    std::string ledHex;        // LED color hex
    double param2 = 0.0;       // Secondary param (e.g. SW closed/open)
    double potPos = 0.5;       // Potentiometer wiper ratio
    std::vector<ResolvedPin> pins;
};

struct ResolvedNet {
    std::string canon;
    std::string label;
    bool isGround = false;
    std::set<std::string> rawMembers;
    int pinCount = 0;
};

struct ResolvedBench {
    std::vector<ResolvedDevice> sources;
    std::vector<ResolvedDevice> comps;
    std::map<std::string, ResolvedNet> nets; // keyed by canon net id
    int wireCount = 0;
    int faultCount = 0;
    int totalPins = 0;
    bool hasGround = false;
};

std::string defaultRefPrefix(const std::string& kind) {
    if (kind == "R" || kind == "LDR" || kind == "SHUNT") return "R";
    if (kind == "NTC") return "TH";
    if (kind == "POT") return "RV";
    if (kind == "C" || kind == "CP") return "C";
    if (kind == "L") return "L";
    if (kind == "XTAL") return "Y";
    if (kind == "D" || kind == "ZENER" || kind == "LED" || kind == "SCHOTTKY" || kind == "VARACTOR") return "D";
    if (kind == "FUSE") return "F";
    if (kind == "SW") return "SW";
    if (kind == "BJT_NPN" || kind == "BJT_PNP" || kind == "NMOS" || kind == "PMOS" ||
        kind == "JFET" || kind == "SCR" || kind == "IGBT" || kind == "TRIAC") return "Q";
    if (kind == "TRAFO") return "T";
    if (kind == "PV_PANEL") return "PV";
    if (kind == "VCVS") return "E";
    if (kind == "VCCS") return "G";
    if (kind == "CCVS") return "H";
    if (kind == "CCCS") return "F";
    if (kind == "OPAMP" || kind == "NE555" || kind == "LM3914" || kind == "GATE" || kind == "REGULATOR") return "U";
    if (kind == "PSU_CH1" || kind == "PSU_CH2" || kind == "GEN_CH1" || kind == "GEN_CH2") return "V";
    return "X";
}

std::string kicadLibIdForKind(const std::string& kind) {
    if (kind == "R" || kind == "SHUNT") return "tec_el2110:R";
    if (kind == "C") return "tec_el2110:C";
    if (kind == "CP") return "tec_el2110:CP";
    if (kind == "L") return "tec_el2110:L";
    if (kind == "D" || kind == "SCHOTTKY" || kind == "VARACTOR") return "tec_el2110:D";
    if (kind == "ZENER") return "tec_el2110:D_Zener";
    if (kind == "LED") return "tec_el2110:LED";
    if (kind == "NTC") return "tec_el2110:Thermistor_NTC";
    if (kind == "LDR") return "tec_el2110:Photoresistor_LDR";
    if (kind == "FUSE") return "tec_el2110:Fuse";
    if (kind == "SW") return "tec_el2110:SW_SPST";
    if (kind == "POT") return "tec_el2110:R_Potentiometer";
    if (kind == "BJT_NPN") return "tec_el2110:Q_NPN_CBE";
    if (kind == "IGBT") return "tec_el2110:IGBT_GCE";
    if (kind == "TRIAC") return "tec_el2110:Triac_MT1_MT2_G";
    if (kind == "REGULATOR") return "tec_el2110:Regulator_3P";
    if (kind == "BATTERY") return "tec_el2110:VSource_DC";
    if (kind == "ANALOG_SWITCH") return "tec_el2110:Analog_Switch";
    if (kind == "BJT_PNP") return "tec_el2110:Q_PNP_CBE";
    if (kind == "NMOS") return "tec_el2110:Q_NMOS_DGS";
    if (kind == "JFET") return "tec_el2110:Q_JFET_DSG";
    if (kind == "PMOS") return "tec_el2110:Q_PMOS_DGS";
    if (kind == "SCR") return "tec_el2110:Q_SCR_AKG";
    if (kind == "TRAFO") return "tec_el2110:Transformer_1P_1S";
    if (kind == "PV_PANEL") return "tec_el2110:Solar_Cell";
    if (kind == "VCVS" || kind == "VCCS" || kind == "CCVS" || kind == "CCCS") return "tec_el2110:Dep_Source";
    if (kind == "GATE") return "tec_el2110:Logic_Gate";
    if (kind == "OPAMP") return "tec_el2110:OpAmp";
    if (kind == "NE555") return "tec_el2110:NE555";
    if (kind == "LM3914") return "tec_el2110:LM3914";
    if (kind == "PSU_CH1" || kind == "PSU_CH2") return "tec_el2110:VSource_DC";
    if (kind == "GEN_CH1" || kind == "GEN_CH2") return "tec_el2110:VSource_AC";
    return "tec_el2110:Generic_2Pin";
}

struct NmosPinout {
    std::string_view subtype;
    std::string_view footprint;
    std::string_view libId;
    std::array<const char*, 3> numbersDgs;
};

constexpr std::array<const char*, 3> genericMosNumbersDgs{"1", "2", "3"};
constexpr std::array<NmosPinout, 5> exactNmosPinouts{{
    // Infineon IRF540NPbF Rev. 2.1 pp. 1, 8: package pins G, D, S.
    {"IRF540N", "Package_TO_SOT_THT:TO-220-3_Vertical", "tec_el2110:Q_NMOS_GDS", {"2", "1", "3"}},
    // Infineon IRLZ44NPbF Rev. 2.1 pp. 1, 8: package pins G, D, S.
    {"IRLZ44N", "Package_TO_SOT_THT:TO-220-3_Vertical", "tec_el2110:Q_NMOS_GDS", {"2", "1", "3"}},
    // onsemi NDS7002A/D Rev. 11 p. 1: 2N7000 TO-92 (not SOT-23), pins S, G, D.
    {"2N7000", "Package_TO_SOT_THT:TO-92_Inline", "tec_el2110:Q_NMOS_SGD", {"3", "2", "1"}},
    // onsemi BS170/D Rev. 7 p. 1 CASE 29 STYLE 30: TO-92 pins 1=D, 2=G, 3=S.
    {"BS170", "Package_TO_SOT_THT:TO-92_Inline", "tec_el2110:Q_NMOS_DGS", {"1", "2", "3"}},
    // Alpha & Omega AO3400A Rev. 3.1 p. 1 SOT-23: 1=G, 2=S, 3=D.
    {"AO3400A", "Package_TO_SOT_SMD:SOT-23", "tec_el2110:Q_NMOS_GSD", {"3", "1", "2"}},
}};

struct BjtPinout {
    std::string_view kind;
    std::string_view subtype;
    std::string_view footprint;
    std::string_view libId;
    std::array<const char*, 3> numbersCbe; // bench a=C, b=B, c=E
};

constexpr std::array<BjtPinout, 6> exactBjtPinouts{{
    // onsemi 2N3903/D Rev. 9 p. 1 STYLE 1: 1=E, 2=B, 3=C.
    {"BJT_NPN", "2N3904", "Package_TO_SOT_THT:TO-92_Inline", "tec_el2110:Q_NPN_EBC", {"3", "2", "1"}},
    // onsemi 2N3906/D Rev. 4 p. 1 STYLE 1: 1=E, 2=B, 3=C.
    {"BJT_PNP", "2N3906", "Package_TO_SOT_THT:TO-92_Inline", "tec_el2110:Q_PNP_EBC", {"3", "2", "1"}},
    // onsemi TIP31A/D Rev. 17 p. 7 STYLE 1 (TO-220): 1=B, 2=C, 3=E.
    {"BJT_NPN", "TIP31", "Package_TO_SOT_THT:TO-220-3_Vertical", "tec_el2110:Q_NPN_BCE", {"2", "1", "3"}},
    {"BJT_PNP", "TIP32", "Package_TO_SOT_THT:TO-220-3_Vertical", "tec_el2110:Q_PNP_BCE", {"2", "1", "3"}},
    // onsemi 2N3055/D Rev. 7 p. 4 STYLE 1 (TO-204AA/TO-3): 1=B, 2=E, 3=C(CASE).
    {"BJT_NPN", "2N3055", "Package_TO_SOT_THT:TO-3", "tec_el2110:Q_NPN_BEC", {"3", "1", "2"}},
    {"BJT_PNP", "MJ2955", "Package_TO_SOT_THT:TO-3", "tec_el2110:Q_PNP_BEC", {"3", "1", "2"}},
}};

struct RegPinout {
    std::string_view subtype;
    std::string_view footprint;
    std::string_view libId;
    std::array<const char*, 3> numbersInGndOut; // bench a=IN, b=GND, c=OUT
};

constexpr std::array<RegPinout, 3> exactRegPinouts{{
    // TI SLVS044Z p. 5 KCS/KCT (TO-220): 1=ADJ, 2=OUT, 3=IN.
    {"LM317", "Package_TO_SOT_THT:TO-220-3_Vertical", "tec_el2110:Regulator_LM317", {"3", "1", "2"}},
    // TI SNOS633N p. 3 Fig 4-2 LP (TO-92): 1=NC/Sense, 2=K(+), 3=A(-).
    {"LM4040", "Package_TO_SOT_THT:TO-92_Inline", "tec_el2110:Regulator_LM4040", {"2", "3", "1"}},
    // TI SBVS003B p. 1 PDIP-8: 2=VIN, 4=GND, 6=VOUT.
    {"REF02", "Package_DIP:DIP-8_W7.62mm", "tec_el2110:Regulator_REF02", {"2", "4", "6"}},
}};

struct IcPinout {
    std::string_view kind;
    std::string_view subtype;
    std::string_view footprint;
    std::string_view libId;
    std::array<const char*, 5> numbers; // bench a, b, c, d, e
};

constexpr std::array<IcPinout, 31> exactIcPinouts{{
    // Single Op-Amps PDIP-8: a=+, b=-, c=OUT, d=V+, e=V- -> 3=+, 2=-, 6=OUT, 7=V+, 4=V-
    {"OPAMP", "LM741", "Package_DIP:DIP-8_W7.62mm", "tec_el2110:OpAmp_Single_DIP8", {"3", "2", "6", "7", "4"}},
    {"OPAMP", "TL071", "Package_DIP:DIP-8_W7.62mm", "tec_el2110:OpAmp_Single_DIP8", {"3", "2", "6", "7", "4"}},
    {"OPAMP", "OP07",  "Package_DIP:DIP-8_W7.62mm", "tec_el2110:OpAmp_Single_DIP8", {"3", "2", "6", "7", "4"}},
    {"OPAMP", "OP27",  "Package_DIP:DIP-8_W7.62mm", "tec_el2110:OpAmp_Single_DIP8", {"3", "2", "6", "7", "4"}},
    // Dual Op-Amps PDIP-8 (Unit 1): 3=+, 2=-, 1=OUT, 8=V+, 4=V-
    {"OPAMP", "LM358",   "Package_DIP:DIP-8_W7.62mm", "tec_el2110:OpAmp_Dual_DIP8", {"3", "2", "1", "8", "4"}},
    {"OPAMP", "TL072",   "Package_DIP:DIP-8_W7.62mm", "tec_el2110:OpAmp_Dual_DIP8", {"3", "2", "1", "8", "4"}},
    {"OPAMP", "NE5532",  "Package_DIP:DIP-8_W7.62mm", "tec_el2110:OpAmp_Dual_DIP8", {"3", "2", "1", "8", "4"}},
    {"OPAMP", "OPA2134", "Package_DIP:DIP-8_W7.62mm", "tec_el2110:OpAmp_Dual_DIP8", {"3", "2", "1", "8", "4"}},
    {"OPAMP", "MCP6002", "Package_DIP:DIP-8_W7.62mm", "tec_el2110:OpAmp_Dual_DIP8", {"3", "2", "1", "8", "4"}},
    // Quad Op-Amps PDIP-14 (Unit 1): 3=+, 2=-, 1=OUT, 4=V+, 11=V-
    {"OPAMP", "LM324", "Package_DIP:DIP-14_W7.62mm", "tec_el2110:OpAmp_Quad_DIP14", {"3", "2", "1", "4", "11"}},
    {"OPAMP", "TL074", "Package_DIP:DIP-14_W7.62mm", "tec_el2110:OpAmp_Quad_DIP14", {"3", "2", "1", "4", "11"}},
    // Timers: a=TRIG/THR, b=DISCH, c=OUT, d=VCC, e=GND
    {"NE555", "NE555",  "Package_DIP:DIP-8_W7.62mm",  "tec_el2110:NE555_DIP8",  {"2", "7", "3", "8", "1"}},
    {"NE555", "TLC555", "Package_DIP:DIP-8_W7.62mm",  "tec_el2110:NE555_DIP8",  {"2", "7", "3", "8", "1"}},
    {"NE555", "NE556",  "Package_DIP:DIP-14_W7.62mm", "tec_el2110:NE556_DIP14", {"6", "1", "5", "14", "7"}},
    // Display Drivers PDIP-18: a=SIG, b=GND, c=V+, d=REF_OUT, e=REF_ADJ
    {"LM3914", "LM3914", "Package_DIP:DIP-18_W7.62mm", "tec_el2110:LM3914_DIP18", {"5", "2", "3", "7", "8"}},
    {"LM3914", "LM3915", "Package_DIP:DIP-18_W7.62mm", "tec_el2110:LM3914_DIP18", {"5", "2", "3", "7", "8"}},
    {"LM3914", "LM3916", "Package_DIP:DIP-18_W7.62mm", "tec_el2110:LM3914_DIP18", {"5", "2", "3", "7", "8"}},
    // Digital ICs (GATE bench carrier: a=IN1, b=IN2, c=OUT, d=VDD, e=VSS)
    {"GATE", "7400",  "Package_DIP:DIP-14_W7.62mm", "tec_el2110:Logic_7400_DIP14",  {"1", "2", "3", "14", "7"}},
    {"GATE", "7410",  "Package_DIP:DIP-14_W7.62mm", "tec_el2110:Logic_7410_DIP14",  {"1", "2", "12", "14", "7"}},
    {"GATE", "7420",  "Package_DIP:DIP-14_W7.62mm", "tec_el2110:Logic_7420_DIP14",  {"1", "2", "6", "14", "7"}},
    {"GATE", "7430",  "Package_DIP:DIP-14_W7.62mm", "tec_el2110:Logic_7430_DIP14",  {"1", "2", "8", "14", "7"}},
    {"GATE", "7404",  "Package_DIP:DIP-14_W7.62mm", "tec_el2110:Logic_Inv_DIP14",   {"1", "3", "2", "14", "7"}},
    {"GATE", "7414",  "Package_DIP:DIP-14_W7.62mm", "tec_el2110:Logic_Inv_DIP14",   {"1", "3", "2", "14", "7"}},
    {"GATE", "4069",  "Package_DIP:DIP-14_W7.62mm", "tec_el2110:Logic_Inv_DIP14",   {"1", "3", "2", "14", "7"}},
    {"GATE", "74HCT", "Package_DIP:DIP-14_W7.62mm", "tec_el2110:Logic_Inv_DIP14",   {"1", "3", "2", "14", "7"}},
    {"GATE", "7474",  "Package_DIP:DIP-14_W7.62mm", "tec_el2110:Logic_7474_DIP14",  {"2", "3", "5", "14", "7"}},
    {"GATE", "4013",  "Package_DIP:DIP-14_W7.62mm", "tec_el2110:Logic_4013_DIP14",  {"5", "3", "1", "14", "7"}},
    {"GATE", "7490",  "Package_DIP:DIP-14_W7.62mm", "tec_el2110:Logic_7490_DIP14",  {"14", "1", "12", "5", "10"}},
    {"GATE", "7493",  "Package_DIP:DIP-14_W7.62mm", "tec_el2110:Logic_7490_DIP14",  {"14", "1", "12", "5", "10"}},
    {"GATE", "74161", "Package_DIP:DIP-16_W7.62mm", "tec_el2110:Logic_74161_DIP16", {"2", "1", "14", "16", "8"}},
    {"GATE", "74163", "Package_DIP:DIP-16_W7.62mm", "tec_el2110:Logic_74161_DIP16", {"2", "1", "14", "16", "8"}},
}};

constexpr std::array<IcPinout, 3> exactCounterPinouts{{
    {"GATE", "74192", "Package_DIP:DIP-16_W7.62mm", "tec_el2110:Logic_74193_DIP16", {"5", "4", "3", "16", "8"}},
    {"GATE", "74193", "Package_DIP:DIP-16_W7.62mm", "tec_el2110:Logic_74193_DIP16", {"5", "4", "3", "16", "8"}},
    {"GATE", "4017",  "Package_DIP:DIP-16_W7.62mm", "tec_el2110:Logic_4017_DIP16",  {"14", "15", "3", "16", "8"}},
}};

bool isValidKiCadRef(const std::string& r) {
    if (r.size() < 2) return false;
    if (!std::isalpha(static_cast<unsigned char>(r[0]))) return false;
    if (!std::isdigit(static_cast<unsigned char>(r.back()))) return false;
    for (unsigned char c : r) {
        if (!std::isalnum(c) && c != '_') return false;
    }
    return true;
}

std::string allocateKiCadRef(const std::string& rawId,
                             const std::string& kind,
                             std::set<std::string>& usedRefs,
                             std::map<std::string, int>& prefixCounter) {
    std::string cleaned;
    for (unsigned char c : rawId) {
        if (std::isalnum(c) || c == '_') cleaned.push_back(static_cast<char>(c));
    }
    if (isValidKiCadRef(cleaned) && !usedRefs.contains(cleaned)) {
        usedRefs.insert(cleaned);
        return cleaned;
    }
    // Preserve readable base letters (e.g. "Rm" -> "Rm1", "RL" -> "RL1") if valid prefix,
    // otherwise fall back to standard IEEE prefix ("R", "C", "D", "Q", "U", "V").
    std::string prefix;
    if (!cleaned.empty() && std::isalpha(static_cast<unsigned char>(cleaned[0]))) {
        // Strip trailing digits if colliding
        prefix = cleaned;
        while (!prefix.empty() && std::isdigit(static_cast<unsigned char>(prefix.back()))) {
            prefix.pop_back();
        }
    }
    if (prefix.empty() || prefix.size() > 6) {
        prefix = defaultRefPrefix(kind);
    }
    int& idx = prefixCounter[prefix];
    while (true) {
        ++idx;
        std::string cand = prefix + std::to_string(idx);
        if (!usedRefs.contains(cand)) {
            usedRefs.insert(cand);
            return cand;
        }
    }
}

std::string formatComponentValue(const lab::BenchComp& c, const std::string& kind) {
    const double nom = c.nominal;
    if (kind == "R" || kind == "SHUNT") return formatOhms(nom);
    if (kind == "BATTERY") return trimDouble(nom, 3) + " V";
    if (kind == "ANALOG_SWITCH") return "SW " + formatOhms(nom);
    if (kind == "XTAL") return formatHz(nom > 0.0 ? nom : 16e6);
    if (kind == "SCHOTTKY") return !c.subtype.empty() ? c.subtype : "1N5819";
    if (kind == "VARACTOR") return !c.subtype.empty() ? c.subtype : "BB139";
    if (kind == "JFET") return !c.subtype.empty() ? c.subtype : "2N5457";
    if (kind == "IGBT") return !c.subtype.empty() ? c.subtype : "IRG4BC20U";
    if (kind == "TRIAC") return !c.subtype.empty() ? c.subtype : "BT136";
    if (kind == "REGULATOR") {
        if (!c.subtype.empty()) return c.subtype;
        return "LM78" + trimDouble(nom > 0.5 ? nom : 5.0, 0);
    }
    if (kind == "C") return formatFarads(nom);
    if (kind == "CP") {
        std::string v = formatFarads(nom);
        if (c.ratingV > 0.0 && c.ratingV < 1000.0) {
            v += " " + trimDouble(c.ratingV, 0) + "V";
        }
        return v;
    }
    if (kind == "L") return formatHenrys(nom);
    if (kind == "D") {
        if (!c.subtype.empty()) return c.subtype;
        if (!c.tag.empty()) return c.tag;
        return "1N4148";
    }
    if (kind == "ZENER") {
        if (!c.subtype.empty()) return c.subtype;
        double vz = c.param2 > 0.1 ? c.param2 : (nom > 0.1 ? nom : 5.1);
        return "Zener " + trimDouble(vz, 1) + " V";
    }
    if (kind == "LED") {
        if (!c.subtype.empty()) return c.subtype;
        if (!c.tag.empty()) return c.tag;
        if (nom >= 1.2 && nom <= 4.5) return "LED " + trimDouble(nom, 1) + " V";
        return "LED";
    }
    if (kind == "NTC") {
        return "NTC " + formatOhms(nom > 0.0 ? nom : 10000.0);
    }
    if (kind == "LDR") {
        return "LDR " + formatOhms(nom > 0.0 ? nom : 10000.0);
    }
    if (kind == "FUSE") {
        double rating = c.ratingA > 0.0 ? c.ratingA : (nom > 0.0 ? nom : 1.0);
        return "Fuse " + formatAmps(rating);
    }
    if (kind == "SW") {
        if (!c.subtype.empty()) return c.subtype;
        return (c.param2 >= 0.5) ? "SW (CLOSED)" : "SW (OPEN)";
    }
    if (kind == "POT") {
        int pct = static_cast<int>(std::lround(std::clamp(c.potPos, 0.0, 1.0) * 100.0));
        return formatOhms(nom > 0.0 ? nom : 10000.0) + " (" + std::to_string(pct) + "%)";
    }
    if (kind == "BJT_NPN") return !c.subtype.empty() ? c.subtype : "2N2222";
    if (kind == "BJT_PNP") return !c.subtype.empty() ? c.subtype : "2N3906";
    // The solver can use a default model without choosing a physical part.
    if (kind == "NMOS" || kind == "PMOS") return c.subtype.empty() ? kind : c.subtype;
    if (kind == "SCR") return !c.subtype.empty() ? c.subtype : "2N5060";
    if (kind == "TRAFO") return !c.subtype.empty() ? ("Trafo " + c.subtype) : ("Trafo n=" + trimDouble(nom, 2));
    if (kind == "PV_PANEL") return "PV " + trimDouble(c.param2 > 0.5 ? c.param2 : 21.6, 1) + "V/" + trimDouble(nom > 0.0 ? nom : 1.0, 1) + "A";
    if (kind == "VCVS" || kind == "VCCS" || kind == "CCVS" || kind == "CCCS") {
        double g = (c.param2 != 0.0) ? c.param2 : nom;
        return kind + " (" + trimDouble(g, 2) + ")";
    }
    if (kind == "GATE") return !c.subtype.empty() ? toUpperAscii(c.subtype) : "AND";
    if (kind == "OPAMP") return !c.subtype.empty() ? c.subtype : "LM741";
    if (kind == "NE555") return !c.subtype.empty() ? c.subtype : "NE555";
    if (kind == "LM3914") return !c.subtype.empty() ? c.subtype : "LM3914";
    if (!c.subtype.empty()) return c.subtype;
    if (!c.tag.empty()) return c.tag;
    return trimDouble(nom, 2);
}

int netNamePriority(const std::string& raw) {
    if (raw == "0" || raw == "GND") return 0;
    if (raw == "PSU_CH1_POS") return 1;
    if (raw == "PSU_CH2_POS") return 2;
    if (raw == "GEN_OUT") return 3;
    if (raw == "GEN2_OUT") return 4;
    if (raw == "PSU_CH1_NEG") return 5;
    if (raw == "PSU_CH2_NEG") return 6;
    if (raw == "GEN_GND") return 7;
    if (raw == "PSU_GND") return 8;
    if (raw.rfind("ARD:", 0) == 0) return 10;
    if (raw.rfind("BP:", 0) == 0) return 15;
    if (raw.rfind("RAIL", 0) == 0) return 30;
    if ((raw.size() >= 3 && raw[0] == 'S' && std::isdigit(static_cast<unsigned char>(raw[1]))) ||
        raw.rfind("B2S", 0) == 0) {
        return 40;
    }
    return 20; // Custom user net names (e.g., VIN, VOUT, N1)
}

ResolvedBench resolveBench(const lab::LabBenchState& st,
                           const std::map<std::string, std::string>& footprints = {}) {
    ResolvedBench rb;
    rb.wireCount = static_cast<int>(st.wires.size());

    UnionFind uf;
    std::set<std::string> allRawSeen;

    auto touchEndpoint = [&](const std::string& ep) {
        if (ep.empty()) return;
        std::string raw = localRawNetOfEndpoint(ep);
        if (!raw.empty()) {
            uf.find(raw);
            allRawSeen.insert(raw);
        }
    };

    for (const auto& w : st.wires) {
        std::string wa = localRawNetOfEndpoint(w.a);
        std::string wb = localRawNetOfEndpoint(w.b);
        if (!wa.empty()) { uf.find(wa); allRawSeen.insert(wa); }
        if (!wb.empty()) { uf.find(wb); allRawSeen.insert(wb); }
        if (!wa.empty() && !wb.empty()) {
            uf.unite(wa, wb);
        }
    }

    // Select the datum before adding unwired source terminals. A wire
    // can change the representative even when its first endpoint is "0".
    const auto refCanon = uf.find(lab::displayReference(st, allRawSeen));

    for (const auto& c : st.comps) {
        touchEndpoint(c.a);
        touchEndpoint(c.b);
        touchEndpoint(c.c);
        touchEndpoint(c.d);
        touchEndpoint(c.e);
    }

    // Detect which bench sources are physically wired
    auto isTermWired = [&](const char* term) -> bool {
        return allRawSeen.contains(term);
    };

    const bool psuCh1PosWired = isTermWired("PSU_CH1_POS");
    const bool psuCh1NegWired = isTermWired("PSU_CH1_NEG");
    const bool psuCh2PosWired = isTermWired("PSU_CH2_POS");
    const bool psuCh2NegWired = isTermWired("PSU_CH2_NEG");
    const bool genOutWired = isTermWired("GEN_OUT");
    const bool gen2OutWired = isTermWired("GEN2_OUT");
    const bool psuCh1Wired = psuCh1PosWired || psuCh1NegWired;
    const bool psuCh2Wired = psuCh2PosWired || psuCh2NegWired;

    // Ensure terminals of wired sources are registered in UnionFind
    if (psuCh1Wired) { touchEndpoint("PSU_CH1_POS"); touchEndpoint("PSU_CH1_NEG"); }
    if (psuCh2Wired) { touchEndpoint("PSU_CH2_POS"); touchEndpoint("PSU_CH2_NEG"); }
    if (genOutWired) { touchEndpoint("GEN_OUT"); touchEndpoint("GEN_GND"); }
    if (gen2OutWired) { touchEndpoint("GEN2_OUT"); touchEndpoint("GEN_GND"); }

    auto canonicalize = [&](const std::string& ep) -> std::string {
        if (ep.empty()) return {};
        std::string raw = localRawNetOfEndpoint(ep);
        if (raw.empty()) return {};
        std::string root = uf.find(raw);
        if (root == refCanon) return "0";
        return root;
    };

    // Group raw endpoints per canonical net for display naming & live voltage lookup
    std::map<std::string, std::set<std::string>> canonToRaw;
    for (const auto& raw : allRawSeen) {
        std::string root = uf.find(raw);
        std::string cn = root == refCanon ? std::string("0") : root;
        canonToRaw[cn].insert(raw);
    }

    // Choose unique readable display label per canonical net
    std::map<std::string, std::string> canonToLabel;
    std::set<std::string> usedLabels;
    canonToLabel["0"] = "GND";
    usedLabels.insert("GND");

    for (const auto& [cn, raws] : canonToRaw) {
        if (cn == "0") continue;
        std::string best = cn;
        int bestPri = 999;
        for (const auto& r : raws) {
            int pri = netNamePriority(r);
            if (pri < bestPri || (pri == bestPri && r < best)) {
                bestPri = pri;
                best = r;
            }
        }
        // Reserve KiCad power:GND for the reference, not a floating label.
        std::string base = best == "GND" ? "GND_NET" : sanitizeNetLabel(best);
        std::string lbl = base;
        int suffix = 2;
        while (usedLabels.contains(lbl)) {
            lbl = base + "_" + std::to_string(suffix++);
        }
        usedLabels.insert(lbl);
        canonToLabel[cn] = lbl;
    }

    auto registerPinNet = [&](ResolvedPin& pin, const std::string& ep, bool disconnected) {
        pin.rawEp = ep;
        pin.disconnected = disconnected || ep.empty();
        if (pin.disconnected) {
            pin.canonNet.clear();
            pin.netLabel = "NC";
            return;
        }
        std::string raw = localRawNetOfEndpoint(ep);
        std::string cn = canonicalize(ep);
        pin.canonNet = cn;
        auto itLbl = canonToLabel.find(cn);
        pin.netLabel = (itLbl != canonToLabel.end()) ? itLbl->second : sanitizeNetLabel(cn);

        auto& net = rb.nets[cn];
        net.canon = cn;
        net.label = pin.netLabel;
        net.isGround = (cn == "0");
        net.rawMembers.insert(raw);
        if (auto itM = canonToRaw.find(cn); itM != canonToRaw.end()) {
            net.rawMembers.insert(itM->second.begin(), itM->second.end());
        }
        ++net.pinCount;
        if (net.isGround) rb.hasGround = true;
    };

    std::set<std::string> usedRefs;
    std::map<std::string, int> prefixCounter;

    // 1. Add wired sources
    auto addSource = [&](const std::string& kind,
                         const std::string& origId,
                         const std::string& value,
                         const std::string& subtype,
                         const std::string& posEp,
                         const std::string& negEp) {
        ResolvedDevice d;
        d.isSource = true;
        d.kind = kind;
        d.origId = origId;
        d.libId = kicadLibIdForKind(kind);
        d.ref = allocateKiCadRef(origId, kind, usedRefs, prefixCounter);
        d.value = value;
        d.subtype = subtype;

        ResolvedPin p1{"1", "+", "", "", "", false};
        ResolvedPin p2{"2", "-", "", "", "", false};
        registerPinNet(p1, posEp, false);
        registerPinNet(p2, negEp, false);
        d.pins.push_back(std::move(p1));
        d.pins.push_back(std::move(p2));
        rb.totalPins += 2;
        rb.sources.push_back(std::move(d));
    };

    if (psuCh1Wired) {
        const double v1 = std::clamp(st.psu.voltage, 0.0, 32.0);
        std::string val = trimDouble(v1, 2) + " V DC";
        if (!st.psu.on || !st.psu.ch1On) val += " (OFF)";
        addSource("PSU_CH1", "V1", val, "DC", "PSU_CH1_POS", "PSU_CH1_NEG");
    }
    if (psuCh2Wired) {
        const double v2 = (st.psu.mode == 0) ? std::clamp(st.psu.ch2Voltage, 0.0, 32.0)
                                             : std::clamp(st.psu.voltage, 0.0, 32.0);
        std::string val = trimDouble(v2, 2) + " V DC";
        if (!st.psu.on || !st.psu.ch2On) val += " (OFF)";
        addSource("PSU_CH2", "V2", val, "DC", "PSU_CH2_POS", "PSU_CH2_NEG");
    }
    if (genOutWired) {
        std::string val = trimDouble(st.gen.vpp, 2) + " Vpp " + formatHz(st.gen.freq);
        if (!st.gen.wave.empty()) val += " " + st.gen.wave;
        if (!st.genPower || !st.gen.on) val += " (OFF)";
        addSource("GEN_CH1", "VG1", val, st.gen.wave.empty() ? "sine" : st.gen.wave, "GEN_OUT", "GEN_GND");
    }
    if (gen2OutWired) {
        std::string val = trimDouble(st.gen2.vpp, 2) + " Vpp " + formatHz(st.gen2.freq);
        if (!st.gen2.wave.empty()) val += " " + st.gen2.wave;
        if (!st.genPower || !st.gen2.on) val += " (OFF)";
        addSource("GEN_CH2", "VG2", val, st.gen2.wave.empty() ? "sine" : st.gen2.wave, "GEN2_OUT", "GEN_GND");
    }

    // 2. Add bench components. Match the original ID before any reference
    // normalization or anonymous fallback; sources and library symbols never match.
    std::set<std::string> assigned;
    for (const auto& c : st.comps) {
        const std::string kind = toUpperAscii(c.kind);
        ResolvedDevice d;
        d.isSource = false;
        if (const auto it = footprints.find(c.id); it != footprints.end()) {
            if (c.id.empty() || !assigned.insert(c.id).second)
                throw std::invalid_argument("Empty or ambiguous footprint component ID: " + c.id);
            // Only verified local KiCad 10 footprints whose pad numbers match bench symbol
            // pins 1-to-1 are accepted. Never infer from electrical value.
            const auto allowed = supportedKiCadFootprintsForKind(c.kind);
            if (std::find(allowed.begin(), allowed.end(), it->second) == allowed.end())
                throw std::invalid_argument("Unsupported or incompatible footprint for: " + c.id);
            d.footprint = it->second;
        }
        d.kind = kind;
        d.origId = c.id.empty() ? defaultRefPrefix(kind) : c.id;
        d.libId = kicadLibIdForKind(kind);
        d.ref = allocateKiCadRef(d.origId, kind, usedRefs, prefixCounter);
        d.value = formatComponentValue(c, kind);
        d.subtype = c.subtype;
        d.failure = c.failure;
        d.ledHex = isValidHexColor(c.ledHex) ? c.ledHex : "#F13E36";
        d.param2 = c.param2;
        d.potPos = c.potPos;
        if (!c.failure.empty()) ++rb.faultCount;

        const bool discA = c.pinADisconnected || c.lifted == "a";
        const bool discB = c.pinBDisconnected || c.lifted == "b";

        auto pushPin = [&](const char* num, const char* name, const std::string& ep, bool disc) {
            ResolvedPin p;
            p.number = num;
            p.name = name;
            registerPinNet(p, ep, disc);
            d.pins.push_back(std::move(p));
            ++rb.totalPins;
        };

        if (kind == "POT") {
            pushPin("1", "1", c.a, discA);
            pushPin("2", "W", c.c, false);
            pushPin("3", "3", c.b, discB);
        } else if (kind == "BJT_NPN" || kind == "BJT_PNP") {
            std::array<const char*, 3> numbers{"1", "2", "3"};
            if (!d.footprint.empty()) {
                for (const auto& exact : exactBjtPinouts) {
                    if (kind != exact.kind || c.subtype != exact.subtype) continue;
                    if (d.footprint != exact.footprint)
                        throw std::invalid_argument(d.ref + ": huella incompatible con el encapsulado de " + c.subtype);
                    d.libId = exact.libId;
                    numbers = exact.numbersCbe;
                    break;
                }
            }
            pushPin(numbers[0], "C", c.a, discA);
            pushPin(numbers[1], "B", c.b, discB);
            pushPin(numbers[2], "E", c.c, false);
        } else if (kind == "IGBT") {
            // TO-220-3 physical pinout: 1=G, 2=C, 3=E (bench: a=C, b=G, c=E)
            pushPin("2", "C", c.a, discA);
            pushPin("1", "G", c.b, discB);
            pushPin("3", "E", c.c, false);
        } else if (kind == "NMOS" || kind == "PMOS" || kind == "JFET") {
            auto numbers = genericMosNumbersDgs;
            if (kind == "JFET") {
                // 2N5457 / TO-92_Inline physical pinout: 1=D, 2=S, 3=G (bench: a=D, b=G, c=S)
                numbers = {"1", "3", "2"};
            } else if (kind == "NMOS" && !d.footprint.empty()) {
                for (const auto& exact : exactNmosPinouts) {
                    if (c.subtype != exact.subtype) continue;
                    if (d.footprint != exact.footprint)
                        throw std::invalid_argument(d.ref + ": huella incompatible con el encapsulado de " + c.subtype);
                    d.libId = exact.libId;
                    numbers = exact.numbersDgs;
                    break;
                }
            }
            // Bench roles are always A=D, B=G, C=S. Only package numbers change.
            pushPin(numbers[0], "D", c.a, discA);
            pushPin(numbers[1], "G", c.b, discB);
            pushPin(numbers[2], "S", c.c, false);
        } else if (kind == "SCR") {
            pushPin("1", "A", c.a, discA);
            pushPin("2", "K", c.b, discB);
            pushPin("3", "G", c.c, false);
        } else if (kind == "TRIAC") {
            // TO-220-3 physical pinout: 1=MT1, 2=MT2, 3=G (bench: a=MT2, b=MT1, c=G)
            pushPin("2", "MT2", c.a, discA);
            pushPin("1", "MT1", c.b, discB);
            pushPin("3", "G", c.c, false);
        } else if (kind == "REGULATOR") {
            std::array<const char*, 3> numbers{"1", "2", "3"};
            if (!d.footprint.empty()) {
                for (const auto& exact : exactRegPinouts) {
                    if (c.subtype != exact.subtype) continue;
                    if (d.footprint != exact.footprint)
                        throw std::invalid_argument(d.ref + ": huella incompatible con el encapsulado de " + c.subtype);
                    d.libId = exact.libId;
                    numbers = exact.numbersInGndOut;
                    break;
                }
            }
            pushPin(numbers[0], "IN", c.a, discA);
            pushPin(numbers[1], "GND", c.b, discB);
            pushPin(numbers[2], "OUT", c.c, false);
        } else if (kind == "TRAFO") {
            pushPin("1", "P+", c.a, discA);
            pushPin("2", "P-", c.b, discB);
            pushPin("3", "S+", c.c, false);
            pushPin("4", "S-", c.d, false);
        } else if (kind == "VCVS" || kind == "VCCS" || kind == "CCVS" || kind == "CCCS") {
            pushPin("1", "O+", c.a, discA);
            pushPin("2", "O-", c.b, discB);
            pushPin("3", "C+", c.c, false);
            pushPin("4", "C-", c.d, false);
        } else if (kind == "PV_PANEL") {
            pushPin("1", "+", c.a, discA);
            pushPin("2", "-", c.b, discB);
        } else if (kind == "SHUNT" && (!c.c.empty() || !c.d.empty())) {
            if (!d.footprint.empty())
                throw std::invalid_argument(d.ref + ": un shunt Kelvin no admite una huella axial de dos pads.");
            d.libId = "tec_el2110:Shunt_Kelvin";
            pushPin("1", "FORCE+", c.a, discA);
            pushPin("2", "FORCE-", c.b, discB);
            pushPin("3", "SENSE+", c.c, false);
            pushPin("4", "SENSE-", c.d, false);
        } else if (kind == "GATE") {
            std::array<const char*, 5> numbers{"1", "2", "3", "4", "5"};
            bool exactMatched = false;
            if (!d.footprint.empty()) {
                auto tryMatch = [&](const auto& tbl) {
                    for (const auto& exact : tbl) {
                        if (exact.kind != "GATE" || c.subtype != exact.subtype) continue;
                        if (d.footprint != exact.footprint)
                            throw std::invalid_argument(d.ref + ": huella incompatible con el encapsulado de " + c.subtype);
                        d.libId = exact.libId;
                        numbers = exact.numbers;
                        exactMatched = true;
                        break;
                    }
                };
                tryMatch(exactIcPinouts);
                if (!exactMatched) tryMatch(exactCounterPinouts);
            }
            const bool inverter = !exactMatched && toUpperAscii(c.subtype) == "NOT";
            if (inverter) d.libId = "tec_el2110:Logic_Not";
            pushPin(numbers[0], "IN1", c.a, discA);
            pushPin(numbers[1], inverter ? "NC" : "IN2", c.b, discB || inverter);
            pushPin(numbers[2], "OUT", c.c, false);
            pushPin(numbers[3], "VDD", c.d, false);
            pushPin(numbers[4], "VSS", c.e, false);
        } else if (kind == "ANALOG_SWITCH") {
            pushPin("1", "A", c.a, discA);
            pushPin("2", "B", c.b, discB);
            pushPin("3", "CTRL", c.c, false);
            pushPin("4", "VDD", c.d, false);
            pushPin("5", "VSS", c.e, false);
        } else if (kind == "OPAMP") {
            std::array<const char*, 5> numbers{"1", "2", "3", "4", "5"};
            if (!d.footprint.empty()) {
                for (const auto& exact : exactIcPinouts) {
                    if (exact.kind != "OPAMP" || c.subtype != exact.subtype) continue;
                    if (d.footprint != exact.footprint)
                        throw std::invalid_argument(d.ref + ": huella incompatible con el encapsulado de " + c.subtype);
                    d.libId = exact.libId;
                    numbers = exact.numbers;
                    break;
                }
            }
            pushPin(numbers[0], "+", c.a, discA);
            pushPin(numbers[1], "-", c.b, discB);
            pushPin(numbers[2], "OUT", c.c, false);
            pushPin(numbers[3], "V+", c.d, false);
            pushPin(numbers[4], "V-", c.e, false);
        } else if (kind == "NE555") {
            std::array<const char*, 5> numbers{"1", "2", "3", "4", "5"};
            if (!d.footprint.empty()) {
                for (const auto& exact : exactIcPinouts) {
                    if (exact.kind != "NE555" || c.subtype != exact.subtype) continue;
                    if (d.footprint != exact.footprint)
                        throw std::invalid_argument(d.ref + ": huella incompatible con el encapsulado de " + c.subtype);
                    d.libId = exact.libId;
                    numbers = exact.numbers;
                    break;
                }
            }
            pushPin(numbers[0], "TRIG/THR", c.a, discA);
            pushPin(numbers[1], "DISCH", c.b, discB);
            pushPin(numbers[2], "OUT", c.c, false);
            pushPin(numbers[3], "VCC", c.d, false);
            pushPin(numbers[4], "GND", c.e, false);
        } else if (kind == "LM3914") {
            std::array<const char*, 5> numbers{"1", "2", "3", "4", "5"};
            if (!d.footprint.empty()) {
                for (const auto& exact : exactIcPinouts) {
                    if (exact.kind != "LM3914" || c.subtype != exact.subtype) continue;
                    if (d.footprint != exact.footprint)
                        throw std::invalid_argument(d.ref + ": huella incompatible con el encapsulado de " + c.subtype);
                    d.libId = exact.libId;
                    numbers = exact.numbers;
                    break;
                }
            }
            pushPin(numbers[0], "SIG", c.a, discA);
            pushPin(numbers[1], "GND", c.b, discB);
            // Legacy fixtures use D as supply when C was not yet present.
            pushPin(numbers[2], "V+", c.c.empty() ? c.d : c.c, false);
            pushPin(numbers[3], "REF_OUT", c.c.empty() ? std::string{} : c.d, false);
            pushPin(numbers[4], "REF_ADJ", c.e, false);
        } else if (kind == "CP" || kind == "BATTERY") {
            pushPin("1", "+", c.a, discA);
            pushPin("2", "-", c.b, discB);
        } else if (kind == "D" || kind == "ZENER" || kind == "LED" || kind == "SCHOTTKY" || kind == "VARACTOR") {
            if (kind == "ZENER" && c.subtype == "BZX84" && d.footprint == "Package_TO_SOT_SMD:SOT-23") {
                // onsemi BZX84C2V4LT1/D Rev. 24 p. 1 STYLE 8 (SOT-23): 1=Anode, 3=Cathode, 2=NC.
                d.libId = "tec_el2110:D_Zener_SOT23";
                pushPin("1", "A", c.a, discA);
                pushPin("3", "K", c.b, discB);
            } else {
                // KiCad 10 Diode_THT / Diode_SMD / LED_THT standard: Pad 1 = Cathode (K), Pad 2 = Anode (A).
                pushPin("2", "A", c.a, discA);
                pushPin("1", "K", c.b, discB);
            }
        } else {
            pushPin("1", "1", c.a, discA);
            pushPin("2", "2", c.b, discB);
        }

        rb.comps.push_back(std::move(d));
    }
    for (const auto& entry : footprints) {
        if (!assigned.contains(entry.first))
            throw std::invalid_argument("Unknown footprint component ID: " + entry.first);
    }

    return rb;
}

// ============================================================================
// KiCad 10 Embedded Symbol Definitions (lib_symbols, Y-up local mm coordinates)
// ============================================================================

struct LibPinGeom {
    std::string number;
    std::string name;
    double lx = 0.0;      // local mm X (Y-up in lib_symbols)
    double ly = 0.0;      // local mm Y (Y-up in lib_symbols)
    int angle = 0;        // 0=points right (left pin), 180=points left (right pin), 270=down (top pin), 90=up (bottom pin)
    double length = 2.54;
};

struct LibPropOffset {
    double refDx = 0.0;
    double refDy = -5.08;  // sheet coordinates delta (Y-down!)
    std::string refJustify; // "" (center), "left", "right"
    double valDx = 0.0;
    double valDy = 5.08;   // sheet coordinates delta (Y-down!)
    std::string valJustify;
};

struct KiCadSymbolSpec {
    std::string libId;
    std::string shortName;
    std::string defaultRef;
    std::string description;
    bool hidePinNumbers = true;
    bool hidePinNames = true;
    double pinNameOffset = 0.508;
    std::string graphicsBody; // S-expression primitives inside <shortName>_0_1
    std::vector<LibPinGeom> pins;
    LibPropOffset propOff;
};

std::string makePolyline(const std::vector<std::pair<double, double>>& pts,
                         double width = 0.254,
                         const char* fill = "none") {
    std::ostringstream os;
    os << "\t\t\t\t(polyline\n\t\t\t\t\t(pts";
    for (const auto& [x, y] : pts) {
        os << " (xy " << fmtCoord(x) << " " << fmtCoord(y) << ")";
    }
    os << ")\n\t\t\t\t\t(stroke (width " << fmtCoord(width) << ") (type default))\n"
       << "\t\t\t\t\t(fill (type " << fill << "))\n\t\t\t\t)\n";
    return os.str();
}

std::string makeRect(double x1, double y1, double x2, double y2,
                     double width = 0.254, const char* fill = "none") {
    std::ostringstream os;
    os << "\t\t\t\t(rectangle\n"
       << "\t\t\t\t\t(start " << fmtCoord(x1) << " " << fmtCoord(y1) << ")\n"
       << "\t\t\t\t\t(end " << fmtCoord(x2) << " " << fmtCoord(y2) << ")\n"
       << "\t\t\t\t\t(stroke (width " << fmtCoord(width) << ") (type default))\n"
       << "\t\t\t\t\t(fill (type " << fill << "))\n\t\t\t\t)\n";
    return os.str();
}

std::string makeCircle(double cx, double cy, double r,
                       double width = 0.254, const char* fill = "none") {
    std::ostringstream os;
    os << "\t\t\t\t(circle\n"
       << "\t\t\t\t\t(center " << fmtCoord(cx) << " " << fmtCoord(cy) << ")\n"
       << "\t\t\t\t\t(radius " << fmtCoord(r) << ")\n"
       << "\t\t\t\t\t(stroke (width " << fmtCoord(width) << ") (type default))\n"
       << "\t\t\t\t\t(fill (type " << fill << "))\n\t\t\t\t)\n";
    return os.str();
}

std::string makeArc(double sx, double sy, double mx, double my, double ex, double ey,
                    double width = 0.254, const char* fill = "none") {
    std::ostringstream os;
    os << "\t\t\t\t(arc\n"
       << "\t\t\t\t\t(start " << fmtCoord(sx) << " " << fmtCoord(sy) << ")\n"
       << "\t\t\t\t\t(mid " << fmtCoord(mx) << " " << fmtCoord(my) << ")\n"
       << "\t\t\t\t\t(end " << fmtCoord(ex) << " " << fmtCoord(ey) << ")\n"
       << "\t\t\t\t\t(stroke (width " << fmtCoord(width) << ") (type default))\n"
       << "\t\t\t\t\t(fill (type " << fill << "))\n\t\t\t\t)\n";
    return os.str();
}

std::string makeSymText(const std::string& txt, double x, double y, double sz = 1.016) {
    std::ostringstream os;
    os << "\t\t\t\t(text \"" << sexpEscape(txt) << "\"\n"
       << "\t\t\t\t\t(at " << fmtCoord(x) << " " << fmtCoord(y) << " 0)\n"
       << "\t\t\t\t\t(effects (font (size " << fmtCoord(sz) << " " << fmtCoord(sz) << ")))\n"
       << "\t\t\t\t)\n";
    return os.str();
}

KiCadSymbolSpec buildSymbolSpec(const std::string& libId) {
    KiCadSymbolSpec s;
    s.libId = libId;
    auto colon = libId.find(':');
    s.shortName = (colon == std::string::npos) ? libId : libId.substr(colon + 1);
    s.propOff = {0.0, -5.08, "", 0.0, 5.08, ""};

    if (libId == "tec_el2110:R") {
        s.defaultRef = "R";
        s.description = "Resistor";
        s.graphicsBody = makePolyline({
            {-3.81, 0.0}, {-3.175, 1.27}, {-1.905, -1.27}, {-0.635, 1.27},
            {0.635, -1.27}, {1.905, 1.27}, {3.175, -1.27}, {3.81, 0.0}
        }, 0.254);
        s.pins = {{"1", "1", -5.08, 0.0, 0, 1.27}, {"2", "2", 5.08, 0.0, 180, 1.27}};
    } else if (libId == "tec_el2110:C") {
        s.defaultRef = "C";
        s.description = "Unpolarized capacitor";
        s.graphicsBody =
            makePolyline({{-0.762, 2.286}, {-0.762, -2.286}}, 0.381) +
            makePolyline({{0.762, 2.286}, {0.762, -2.286}}, 0.381);
        s.pins = {{"1", "1", -5.08, 0.0, 0, 4.318}, {"2", "2", 5.08, 0.0, 180, 4.318}};
    } else if (libId == "tec_el2110:CP") {
        s.defaultRef = "C";
        s.description = "Polarized electrolytic capacitor";
        s.graphicsBody =
            makePolyline({{-0.762, 2.286}, {-0.762, -2.286}}, 0.381) +
            makeArc(1.27, 2.286, 0.635, 0.0, 1.27, -2.286, 0.381) +
            makePolyline({{-2.794, 1.778}, {-1.778, 1.778}}, 0.203) +
            makePolyline({{-2.286, 2.286}, {-2.286, 1.27}}, 0.203);
        s.pins = {{"1", "+", -5.08, 0.0, 0, 4.318}, {"2", "-", 5.08, 0.0, 180, 4.445}};
    } else if (libId == "tec_el2110:L") {
        s.defaultRef = "L";
        s.description = "Inductor";
        s.graphicsBody =
            makeArc(-3.81, 0.0, -2.8575, 0.9525, -1.905, 0.0, 0.254) +
            makeArc(-1.905, 0.0, -0.9525, 0.9525, 0.0, 0.0, 0.254) +
            makeArc(0.0, 0.0, 0.9525, 0.9525, 1.905, 0.0, 0.254) +
            makeArc(1.905, 0.0, 2.8575, 0.9525, 3.81, 0.0, 0.254);
        s.pins = {{"1", "1", -5.08, 0.0, 0, 1.27}, {"2", "2", 5.08, 0.0, 180, 1.27}};
    } else if (libId == "tec_el2110:D") {
        s.defaultRef = "D";
        s.description = "Diode";
        s.graphicsBody =
            makePolyline({{-1.27, 1.778}, {1.27, 0.0}, {-1.27, -1.778}, {-1.27, 1.778}}, 0.254, "background") +
            makePolyline({{1.27, 1.778}, {1.27, -1.778}}, 0.305);
        s.pins = {{"2", "A", -5.08, 0.0, 0, 3.81}, {"1", "K", 5.08, 0.0, 180, 3.81}};
    } else if (libId == "tec_el2110:D_Zener") {
        s.defaultRef = "D";
        s.description = "Zener diode";
        s.graphicsBody =
            makePolyline({{-1.27, 1.778}, {1.27, 0.0}, {-1.27, -1.778}, {-1.27, 1.778}}, 0.254, "background") +
            makePolyline({{0.508, 2.286}, {1.27, 1.778}, {1.27, -1.778}, {2.032, -2.286}}, 0.305);
        s.pins = {{"2", "A", -5.08, 0.0, 0, 3.81}, {"1", "K", 5.08, 0.0, 180, 3.81}};
    } else if (libId == "tec_el2110:D_Zener_SOT23") {
        s.defaultRef = "D";
        s.description = "Zener diode SOT-23 (1=A, 3=K)";
        s.graphicsBody =
            makePolyline({{-1.27, 1.778}, {1.27, 0.0}, {-1.27, -1.778}, {-1.27, 1.778}}, 0.254, "background") +
            makePolyline({{0.508, 2.286}, {1.27, 1.778}, {1.27, -1.778}, {2.032, -2.286}}, 0.305);
        s.pins = {{"1", "A", -5.08, 0.0, 0, 3.81}, {"3", "K", 5.08, 0.0, 180, 3.81}};
    } else if (libId == "tec_el2110:LED") {
        s.defaultRef = "D";
        s.description = "Light emitting diode";
        s.graphicsBody =
            makePolyline({{-1.27, 1.778}, {1.27, 0.0}, {-1.27, -1.778}, {-1.27, 1.778}}, 0.254, "background") +
            makePolyline({{1.27, 1.778}, {1.27, -1.778}}, 0.305) +
            // Two emitted light rays pointing up-right
            makePolyline({{-0.254, 2.032}, {1.27, 3.556}}, 0.203) +
            makePolyline({{0.635, 3.556}, {1.27, 3.556}, {1.27, 2.921}}, 0.203) +
            makePolyline({{1.016, 1.524}, {2.54, 3.048}}, 0.203) +
            makePolyline({{1.905, 3.048}, {2.54, 3.048}, {2.54, 2.413}}, 0.203);
        s.pins = {{"2", "A", -5.08, 0.0, 0, 3.81}, {"1", "K", 5.08, 0.0, 180, 3.81}};
        s.propOff = {0.0, -6.35, "", 0.0, 5.08, ""};
    } else if (libId == "tec_el2110:Thermistor_NTC") {
        s.defaultRef = "TH";
        s.description = "NTC Thermistor";
        s.graphicsBody =
            makeRect(-3.175, 1.27, 3.175, -1.27, 0.254, "background") +
            makePolyline({{-2.794, -2.286}, {-1.778, -2.286}, {2.032, 2.286}}, 0.254) +
            makeSymText("-t", 2.794, -2.286, 0.889);
        s.pins = {{"1", "1", -5.08, 0.0, 0, 1.905}, {"2", "2", 5.08, 0.0, 180, 1.905}};
    } else if (libId == "tec_el2110:Photoresistor_LDR") {
        s.defaultRef = "R";
        s.description = "Light dependent resistor (LDR)";
        s.graphicsBody =
            makeCircle(0.0, 0.0, 3.556, 0.203, "none") +
            makePolyline({
                {-2.54, 0.0}, {-2.032, 0.889}, {-1.016, -0.889}, {0.0, 0.889},
                {1.016, -0.889}, {2.032, 0.889}, {2.54, 0.0}
            }, 0.254) +
            // Two incoming light rays pointing down-right into body
            makePolyline({{-3.556, 4.318}, {-2.032, 2.794}}, 0.203) +
            makePolyline({{-2.667, 2.794}, {-2.032, 2.794}, {-2.032, 3.429}}, 0.203) +
            makePolyline({{-2.032, 4.826}, {-0.508, 3.302}}, 0.203) +
            makePolyline({{-1.143, 3.302}, {-0.508, 3.302}, {-0.508, 3.937}}, 0.203);
        s.pins = {{"1", "1", -5.08, 0.0, 0, 2.54}, {"2", "2", 5.08, 0.0, 180, 2.54}};
        s.propOff = {0.0, -6.35, "", 0.0, 6.35, ""};
    } else if (libId == "tec_el2110:Fuse") {
        s.defaultRef = "F";
        s.description = "Fuse";
        s.graphicsBody =
            makeRect(-3.175, 1.27, 3.175, -1.27, 0.254, "background") +
            makePolyline({{-3.81, 0.0}, {3.81, 0.0}}, 0.203);
        s.pins = {{"1", "1", -5.08, 0.0, 0, 1.27}, {"2", "2", 5.08, 0.0, 180, 1.27}};
    } else if (libId == "tec_el2110:SW_SPST") {
        s.defaultRef = "SW";
        s.description = "Single pole single throw switch";
        s.graphicsBody =
            makeCircle(-2.286, 0.0, 0.508, 0.254, "background") +
            makeCircle(2.286, 0.0, 0.508, 0.254, "background") +
            makePolyline({{-1.778, 0.254}, {2.032, 2.032}}, 0.254);
        s.pins = {{"1", "1", -5.08, 0.0, 0, 2.286}, {"2", "2", 5.08, 0.0, 180, 2.286}};
    } else if (libId == "tec_el2110:R_Potentiometer") {
        s.defaultRef = "RV";
        s.description = "Potentiometer";
        s.graphicsBody =
            makePolyline({
                {-3.81, 0.0}, {-3.175, 1.27}, {-1.905, -1.27}, {-0.635, 1.27},
                {0.635, -1.27}, {1.905, 1.27}, {3.175, -1.27}, {3.81, 0.0}
            }, 0.254) +
            // Wiper arrowhead at (0, -1.27) pointing up into resistor
            makePolyline({{-0.762, -2.54}, {0.0, -1.27}, {0.762, -2.54}}, 0.254);
        s.pins = {
            {"1", "1", -5.08, 0.0, 0, 1.27},
            {"2", "W", 0.0, -5.08, 90, 3.81},
            {"3", "3", 5.08, 0.0, 180, 1.27}
        };
        s.propOff = {0.0, -5.08, "", 0.0, -7.62, ""};
    } else if (libId == "tec_el2110:Q_NPN_CBE" || libId == "tec_el2110:Q_NPN_EBC" ||
               libId == "tec_el2110:Q_NPN_BCE" || libId == "tec_el2110:Q_NPN_BEC") {
        std::array<const char*, 3> nums{"1", "2", "3"};
        for (const auto& exact : exactBjtPinouts)
            if (exact.libId == libId) nums = exact.numbersCbe;
        s.defaultRef = "Q";
        s.description = "NPN bipolar junction transistor";
        s.graphicsBody =
            makeCircle(0.508, 0.0, 3.556, 0.254, "background") +
            makePolyline({{-1.27, 2.032}, {-1.27, -2.032}}, 0.406) +
            makePolyline({{-1.27, 1.016}, {2.54, 2.54}}, 0.254) +
            makePolyline({{-1.27, -1.016}, {2.54, -2.54}}, 0.254) +
            // Outward emitter arrow pointing toward (2.54, -2.54)
            makePolyline({{0.508, -2.286}, {1.778, -2.286}, {1.016, -1.143}, {0.508, -2.286}}, 0.203, "outline");
        s.pins = {
            {nums[0], "C", 2.54, 5.08, 270, 2.54},
            {nums[1], "B", -5.08, 0.0, 0, 3.81},
            {nums[2], "E", 2.54, -5.08, 90, 2.54}
        };
        s.propOff = {5.08, -1.27, "left", 5.08, 1.27, "left"};
    } else if (libId == "tec_el2110:Q_PNP_CBE" || libId == "tec_el2110:Q_PNP_EBC" ||
               libId == "tec_el2110:Q_PNP_BCE" || libId == "tec_el2110:Q_PNP_BEC") {
        std::array<const char*, 3> nums{"1", "2", "3"};
        for (const auto& exact : exactBjtPinouts)
            if (exact.libId == libId) nums = exact.numbersCbe;
        s.defaultRef = "Q";
        s.description = "PNP bipolar junction transistor";
        s.graphicsBody =
            makeCircle(0.508, 0.0, 3.556, 0.254, "background") +
            makePolyline({{-1.27, 2.032}, {-1.27, -2.032}}, 0.406) +
            makePolyline({{-1.27, 1.016}, {2.54, 2.54}}, 0.254) +
            makePolyline({{-1.27, -1.016}, {2.54, -2.54}}, 0.254) +
            // Inward emitter arrow pointing toward base bar
            makePolyline({{-0.762, -1.27}, {0.508, -1.27}, {-0.254, -2.413}, {-0.762, -1.27}}, 0.203, "outline");
        s.pins = {
            {nums[0], "C", 2.54, 5.08, 270, 2.54},
            {nums[1], "B", -5.08, 0.0, 0, 3.81},
            {nums[2], "E", 2.54, -5.08, 90, 2.54}
        };
        s.propOff = {5.08, -1.27, "left", 5.08, 1.27, "left"};
    } else if (libId == "tec_el2110:Q_NMOS_DGS" || libId == "tec_el2110:Q_JFET_DSG" ||
               std::any_of(exactNmosPinouts.begin(), exactNmosPinouts.end(),
                           [&](const auto& exact) { return exact.libId == libId; })) {
        auto numbers = genericMosNumbersDgs;
        if (libId == "tec_el2110:Q_JFET_DSG") {
            numbers = {"1", "3", "2"}; // TO-92_Inline 2N5457: 1=D, 2=S, 3=G
        } else {
            for (const auto& exact : exactNmosPinouts)
                if (exact.libId == libId) numbers = exact.numbersDgs;
        }
        s.defaultRef = "Q";
        s.description = (libId == "tec_el2110:Q_JFET_DSG")
                            ? "N-channel JFET (TO-92 1=D, 2=S, 3=G)"
                            : "N-channel enhancement MOSFET";
        s.graphicsBody =
            makeCircle(0.508, 0.0, 3.556, 0.254, "background") +
            // Insulated gate plate
            makePolyline({{-1.778, 2.032}, {-1.778, -2.032}}, 0.305) +
            // Broken enhancement channel segments
            makePolyline({{-0.762, 2.286}, {-0.762, 1.016}}, 0.305) +
            makePolyline({{-0.762, 0.635}, {-0.762, -0.635}}, 0.305) +
            makePolyline({{-0.762, -1.016}, {-0.762, -2.286}}, 0.305) +
            // Drain, source, and bulk tie
            makePolyline({{-0.762, 1.778}, {2.54, 1.778}, {2.54, 2.54}}, 0.254) +
            makePolyline({{-0.762, -1.778}, {2.54, -1.778}, {2.54, -2.54}}, 0.254) +
            makePolyline({{-0.762, 0.0}, {2.54, 0.0}, {2.54, -1.778}}, 0.203) +
            // Inward N-channel bulk arrow pointing left into channel
            makePolyline({{-0.762, 0.0}, {0.508, 0.635}, {0.508, -0.635}, {-0.762, 0.0}}, 0.203, "outline");
        s.pins = {
            {numbers[0], "D", 2.54, 5.08, 270, 2.54},
            {numbers[1], "G", -5.08, 0.0, 0, 3.302},
            {numbers[2], "S", 2.54, -5.08, 90, 2.54}
        };
        s.propOff = {5.08, -1.27, "left", 5.08, 1.27, "left"};
    } else if (libId == "tec_el2110:Q_PMOS_DGS") {
        s.defaultRef = "Q";
        s.description = "P-channel enhancement MOSFET";
        s.graphicsBody =
            makeCircle(0.508, 0.0, 3.556, 0.254, "background") +
            makePolyline({{-1.778, 2.032}, {-1.778, -2.032}}, 0.305) +
            makePolyline({{-0.762, 2.286}, {-0.762, 1.016}}, 0.305) +
            makePolyline({{-0.762, 0.635}, {-0.762, -0.635}}, 0.305) +
            makePolyline({{-0.762, -1.016}, {-0.762, -2.286}}, 0.305) +
            makePolyline({{-0.762, 1.778}, {2.54, 1.778}, {2.54, 2.54}}, 0.254) +
            makePolyline({{-0.762, -1.778}, {2.54, -1.778}, {2.54, -2.54}}, 0.254) +
            makePolyline({{-0.762, 0.0}, {2.54, 0.0}, {2.54, -1.778}}, 0.203) +
            makePolyline({{0.508, 0.0}, {-0.762, 0.635}, {-0.762, -0.635}, {0.508, 0.0}}, 0.203, "outline");
        s.pins = {
            {"1", "D", 2.54, 5.08, 270, 2.54},
            {"2", "G", -5.08, 0.0, 0, 3.302},
            {"3", "S", 2.54, -5.08, 90, 2.54}
        };
        s.propOff = {5.08, -1.27, "left", 5.08, 1.27, "left"};
    } else if (libId == "tec_el2110:IGBT_GCE" || libId == "tec_el2110:Triac_MT1_MT2_G" ||
               libId == "tec_el2110:Regulator_3P" ||
               std::any_of(exactRegPinouts.begin(), exactRegPinouts.end(),
                           [&](const auto& exact) { return exact.libId == libId; })) {
        const bool igbt = libId == "tec_el2110:IGBT_GCE";
        const bool triac = libId == "tec_el2110:Triac_MT1_MT2_G";
        s.defaultRef = igbt || triac ? "Q" : "U";
        s.description = igbt ? "IGBT TO-220-3 (1=G, 2=C, 3=E)"
                             : triac ? "TRIAC TO-220-3 (1=MT1, 2=MT2, 3=G)"
                                     : "Linear 3-pin Voltage Regulator / Reference";
        s.hidePinNames = false;
        s.graphicsBody = makeRect(-5.08, 5.08, 5.08, -5.08, 0.254, "background");
        if (igbt) {
            s.pins = {
                {"2", "C", 2.54, 7.62, 270, 2.54},
                {"1", "G", -7.62, 0.0, 0, 2.54},
                {"3", "E", 2.54, -7.62, 90, 2.54}
            };
        } else if (triac) {
            s.pins = {
                {"2", "MT2", 2.54, 7.62, 270, 2.54},
                {"1", "MT1", -7.62, 0.0, 0, 2.54},
                {"3", "G", 2.54, -7.62, 90, 2.54}
            };
        } else {
            std::array<const char*, 3> nums{"1", "2", "3"};
            for (const auto& exact : exactRegPinouts)
                if (exact.libId == libId) nums = exact.numbersInGndOut;
            s.pins = {
                {nums[0], "IN", 2.54, 7.62, 270, 2.54},
                {nums[1], "GND", -7.62, 0.0, 0, 2.54},
                {nums[2], "OUT", 2.54, -7.62, 90, 2.54}
            };
        }
        s.propOff = {6.35, -1.27, "left", 6.35, 1.27, "left"};
    } else if (libId == "tec_el2110:Q_SCR_AKG") {
        s.defaultRef = "Q";
        s.description = "Silicon-Controlled Rectifier (Thyristor)";
        s.graphicsBody =
            makePolyline({{-1.524, 1.524}, {1.524, 1.524}, {0.0, -1.524}, {-1.524, 1.524}}, 0.254, "background") +
            makePolyline({{-1.524, -1.524}, {1.524, -1.524}}, 0.305) +
            makePolyline({{0.0, -1.524}, {-2.54, -2.54}}, 0.254);
        s.pins = {
            {"1", "A", 0.0, 5.08, 270, 3.556},
            {"2", "K", 0.0, -5.08, 90, 3.556},
            {"3", "G", -5.08, -2.54, 0, 2.54}
        };
        s.propOff = {3.81, -1.27, "left", 3.81, 1.27, "left"};
    } else if (libId == "tec_el2110:Transformer_1P_1S") {
        s.defaultRef = "T";
        s.description = "Coupled Inductive Transformer";
        s.hidePinNames = false;
        s.graphicsBody =
            makeRect(-3.81, 5.08, 3.81, -5.08, 0.254, "background") +
            makePolyline({{-0.508, 3.81}, {-0.508, -3.81}}, 0.254) +
            makePolyline({{0.508, 3.81}, {0.508, -3.81}}, 0.254);
        s.pins = {
            {"1", "P+", -7.62, 2.54, 0, 3.81},
            {"2", "P-", -7.62, -2.54, 0, 3.81},
            {"3", "S+", 7.62, 2.54, 180, 3.81},
            {"4", "S-", 7.62, -2.54, 180, 3.81}
        };
        s.propOff = {0.0, -6.35, "", 0.0, 6.35, ""};
    } else if (libId == "tec_el2110:Dep_Source") {
        s.defaultRef = "E";
        s.description = "Linear Dependent Source (VCVS/VCCS/CCVS/CCCS)";
        s.hidePinNames = false;
        s.graphicsBody =
            makePolyline({{0.0, 4.445}, {4.445, 0.0}, {0.0, -4.445}, {-4.445, 0.0}, {0.0, 4.445}}, 0.254, "background");
        s.pins = {
            {"1", "O+", 7.62, 2.54, 180, 3.175},
            {"2", "O-", 7.62, -2.54, 180, 3.175},
            {"3", "C+", -7.62, 2.54, 0, 3.175},
            {"4", "C-", -7.62, -2.54, 0, 3.175}
        };
        s.propOff = {0.0, -6.35, "", 0.0, 6.35, ""};
    } else if (libId == "tec_el2110:Solar_Cell") {
        s.defaultRef = "PV";
        s.description = "Photovoltaic Module (Single-Diode Model)";
        s.graphicsBody =
            makeCircle(0.0, 0.0, 3.81, 0.254, "background") +
            makePolyline({{-1.778, 0.762}, {1.778, 0.762}}, 0.305) +
            makePolyline({{-1.016, -0.762}, {1.016, -0.762}}, 0.457);
        s.pins = {
            {"1", "+", 0.0, 7.62, 270, 3.81},
            {"2", "-", 0.0, -7.62, 90, 3.81}
        };
        s.propOff = {5.08, -1.27, "left", 5.08, 1.27, "left"};
    } else if (libId == "tec_el2110:Shunt_Kelvin") {
        s.defaultRef = "RS";
        s.description = "Four-terminal current shunt";
        s.hidePinNames = false;
        s.graphicsBody = makeRect(-7.62, 5.08, 7.62, -5.08, 0.254, "background");
        s.pins = {
            {"1", "FORCE+", -10.16, 2.54, 0, 2.54}, {"2", "FORCE-", -10.16, -2.54, 0, 2.54},
            {"3", "SENSE+", 10.16, 2.54, 180, 2.54}, {"4", "SENSE-", 10.16, -2.54, 180, 2.54}
        };
        s.propOff = {0.0, -6.35, "", 0.0, 6.35, ""};
    } else if (libId == "tec_el2110:Analog_Switch") {
        s.defaultRef = "U";
        s.description = "Logical voltage-controlled analog switch";
        s.hidePinNames = false;
        s.graphicsBody = makeRect(-6.35, 6.35, 6.35, -6.35, 0.254, "background");
        s.pins = {
            {"1", "A", -10.16, 2.54, 0, 3.81}, {"2", "B", -10.16, -2.54, 0, 3.81},
            {"3", "CTRL", 10.16, 0., 180, 3.81}, {"4", "VDD", 0., 10.16, 270, 3.81},
            {"5", "VSS", 0., -10.16, 90, 3.81}
        };
        s.propOff = {2.54, -8.89, "left", 2.54, 8.89, "left"};
    } else if (libId == "tec_el2110:Logic_Gate" || libId == "tec_el2110:Logic_Not" ||
               libId.starts_with("tec_el2110:Logic_")) {
        std::array<const char*, 5> nums{"1", "2", "3", "4", "5"};
        for (const auto& exact : exactIcPinouts)
            if (exact.libId == libId) nums = exact.numbers;
        for (const auto& exact : exactCounterPinouts)
            if (exact.libId == libId) nums = exact.numbers;
        s.defaultRef = "U";
        s.description = "Logic gate";
        s.hidePinNames = false;
        s.pinNameOffset = 0.508;
        s.graphicsBody =
            makePolyline({{-5.08, 3.81}, {0.0, 3.81}}, 0.254) +
            makePolyline({{-5.08, -3.81}, {0.0, -3.81}}, 0.254) +
            makePolyline({{-5.08, 3.81}, {-5.08, -3.81}}, 0.254) +
            makeArc(0.0, 3.81, 3.81, 0.0, 0.0, -3.81, 0.254);
        s.pins = {
            {nums[0], "IN1", -7.62, 2.54, 0, 2.54},
            {nums[1], libId == "tec_el2110:Logic_Not" ? "NC" : "IN2", -7.62, -2.54, 0, 2.54},
            {nums[2], "OUT", 7.62, 0.0, 180, 3.81},
            {nums[3], "VDD", 0., 7.62, 270, 3.81},
            {nums[4], "VSS", 0., -7.62, 90, 3.81}
        };
        s.propOff = {3.81, -5.08, "left", 3.81, 5.08, "left"};
    } else if (libId == "tec_el2110:OpAmp" || libId.starts_with("tec_el2110:OpAmp_")) {
        std::array<const char*, 5> nums{"1", "2", "3", "4", "5"};
        for (const auto& exact : exactIcPinouts)
            if (exact.libId == libId) nums = exact.numbers;
        s.defaultRef = "U";
        s.description = "Operational amplifier";
        s.graphicsBody =
            makePolyline({{-5.08, 5.08}, {5.08, 0.0}, {-5.08, -5.08}, {-5.08, 5.08}}, 0.254, "background") +
            // "+" sign at non-inverting input (-3.556, 2.54)
            makePolyline({{-4.191, 2.54}, {-2.921, 2.54}}, 0.203) +
            makePolyline({{-3.556, 3.175}, {-3.556, 1.905}}, 0.203) +
            // "-" sign at inverting input (-3.556, -2.54)
            makePolyline({{-4.191, -2.54}, {-2.921, -2.54}}, 0.203);
        s.pins = {
            {nums[0], "+", -7.62, 2.54, 0, 2.54},
            {nums[1], "-", -7.62, -2.54, 0, 2.54},
            {nums[2], "OUT", 7.62, 0.0, 180, 2.54},
            {nums[3], "V+", 0.0, 7.62, 270, 5.08},
            {nums[4], "V-", 0.0, -7.62, 90, 5.08}
        };
        s.propOff = {3.81, -5.08, "left", 3.81, 5.08, "left"};
    } else if (libId == "tec_el2110:NE555" || libId == "tec_el2110:NE555_DIP8" ||
               libId == "tec_el2110:NE556_DIP14") {
        std::array<const char*, 5> nums{"1", "2", "3", "4", "5"};
        for (const auto& exact : exactIcPinouts)
            if (exact.libId == libId) nums = exact.numbers;
        s.defaultRef = "U";
        s.description = "NE555 Precision Timer IC";
        s.hidePinNames = false;
        s.hidePinNumbers = false;
        s.pinNameOffset = 0.762;
        s.graphicsBody =
            makeRect(-6.35, 6.35, 6.35, -6.35, 0.254, "background") +
            makeArc(-1.27, 6.35, 0.0, 5.08, 1.27, 6.35, 0.203);
        s.pins = {
            {nums[0], "TRIG/THR", -10.16, 2.54, 0, 3.81},
            {nums[1], "DISCH", -10.16, -2.54, 0, 3.81},
            {nums[2], "OUT", 10.16, 0.0, 180, 3.81},
            {nums[3], "VCC", 0.0, 10.16, 270, 3.81},
            {nums[4], "GND", 0.0, -10.16, 90, 3.81}
        };
        s.propOff = {2.54, -8.89, "left", 2.54, 8.89, "left"};
    } else if (libId == "tec_el2110:LM3914" || libId == "tec_el2110:LM3914_DIP18") {
        std::array<const char*, 5> nums{"1", "2", "3", "4", "5"};
        for (const auto& exact : exactIcPinouts)
            if (exact.libId == libId) nums = exact.numbers;
        s.defaultRef = "U";
        s.description = "LM3914 Dot/Bar Display Driver IC";
        s.hidePinNames = false;
        s.hidePinNumbers = false;
        s.pinNameOffset = 0.762;
        s.graphicsBody =
            makeRect(-6.35, 6.35, 6.35, -6.35, 0.254, "background") +
            makeArc(-1.27, 6.35, 0.0, 5.08, 1.27, 6.35, 0.203);
        s.pins = {
            {nums[0], "SIG", -10.16, 2.54, 0, 3.81},
            {nums[1], "GND", -10.16, -2.54, 0, 3.81},
            {nums[2], "V+", 10.16, 0.0, 180, 3.81},
            {nums[3], "REF_OUT", 0.0, 10.16, 270, 3.81},
            {nums[4], "REF_ADJ", 0.0, -10.16, 90, 3.81}
        };
        s.propOff = {2.54, -8.89, "left", 2.54, 8.89, "left"};
    } else if (libId == "tec_el2110:VSource_DC") {
        s.defaultRef = "V";
        s.description = "DC Voltage Source (PSU)";
        s.graphicsBody =
            makeCircle(0.0, 0.0, 3.81, 0.254, "background") +
            // "+" mark
            makePolyline({{-0.762, 1.778}, {0.762, 1.778}}, 0.254) +
            makePolyline({{0.0, 2.54}, {0.0, 1.016}}, 0.254) +
            // "-" mark
            makePolyline({{-0.762, -1.778}, {0.762, -1.778}}, 0.254);
        s.pins = {
            {"1", "+", 0.0, 7.62, 270, 3.81},
            {"2", "-", 0.0, -7.62, 90, 3.81}
        };
        s.propOff = {5.08, -1.27, "left", 5.08, 1.27, "left"};
    } else if (libId == "tec_el2110:VSource_AC") {
        s.defaultRef = "V";
        s.description = "AC Function Generator Source";
        s.graphicsBody =
            makeCircle(0.0, 0.0, 3.81, 0.254, "background") +
            // Smooth sine glyph inside circle
            makePolyline({
                {-2.286, 0.0}, {-1.524, 1.27}, {-0.762, 1.27}, {0.0, 0.0},
                {0.762, -1.27}, {1.524, -1.27}, {2.286, 0.0}
            }, 0.254);
        s.pins = {
            {"1", "+", 0.0, 7.62, 270, 3.81},
            {"2", "-", 0.0, -7.62, 90, 3.81}
        };
        s.propOff = {5.08, -1.27, "left", 5.08, 1.27, "left"};
    } else {
        s.defaultRef = "X";
        s.description = "Generic 2-pin component";
        s.graphicsBody = makeRect(-3.81, 1.905, 3.81, -1.905, 0.254, "background");
        s.pins = {{"1", "1", -5.08, 0.0, 0, 1.27}, {"2", "2", 5.08, 0.0, 180, 1.27}};
    }

    return s;
}

void emitLibSymbol(std::ostringstream& os, const KiCadSymbolSpec& s) {
    os << "\t\t(symbol \"" << sexpEscape(s.libId) << "\"\n";
    if (s.hidePinNumbers) {
        os << "\t\t\t(pin_numbers (hide yes))\n";
    }
    os << "\t\t\t(pin_names (offset " << fmtCoord(s.pinNameOffset) << ")";
    if (s.hidePinNames) os << " (hide yes)";
    os << ")\n";
    os << "\t\t\t(exclude_from_sim no)\n"
       << "\t\t\t(in_bom yes)\n"
       << "\t\t\t(on_board yes)\n"
       << "\t\t\t(duplicate_pin_numbers_are_jumpers no)\n";

    auto emitProp = [&](const char* k, const std::string& v, double x, double y, bool hide) {
        os << "\t\t\t(property \"" << k << "\" \"" << sexpEscape(v) << "\"\n"
           << "\t\t\t\t(at " << fmtCoord(x) << " " << fmtCoord(y) << " 0)\n";
        if (hide) os << "\t\t\t\t(hide yes)\n";
        os << "\t\t\t\t(effects (font (size 1.27 1.27)))\n"
           << "\t\t\t)\n";
    };

    emitProp("Reference", s.defaultRef, 0.0, 5.08, false);
    emitProp("Value", s.shortName, 0.0, -5.08, false);
    emitProp("Footprint", "", 0.0, 0.0, true);
    emitProp("Datasheet", "", 0.0, 0.0, true);
    emitProp("Description", s.description, 0.0, 0.0, true);

    os << "\t\t\t(symbol \"" << sexpEscape(s.shortName) << "_0_1\"\n"
       << s.graphicsBody
       << "\t\t\t)\n";

    os << "\t\t\t(symbol \"" << sexpEscape(s.shortName) << "_1_1\"\n";
    for (const auto& p : s.pins) {
        os << "\t\t\t\t(pin passive line\n"
           << "\t\t\t\t\t(at " << fmtCoord(p.lx) << " " << fmtCoord(p.ly) << " " << p.angle << ")\n"
           << "\t\t\t\t\t(length " << fmtCoord(p.length) << ")\n"
           << "\t\t\t\t\t(name \"" << sexpEscape(p.name) << "\" (effects (font (size 1.016 1.016))))\n"
           << "\t\t\t\t\t(number \"" << sexpEscape(p.number) << "\" (effects (font (size 1.016 1.016))))\n"
           << "\t\t\t\t)\n";
    }
    os << "\t\t\t)\n";
    os << "\t\t\t(embedded_fonts no)\n";
    os << "\t\t)\n";
}

void emitPowerGndLibSymbol(std::ostringstream& os) {
    os << "\t\t(symbol \"power:GND\"\n"
       << "\t\t\t(power global)\n"
       << "\t\t\t(pin_numbers (hide yes))\n"
       << "\t\t\t(pin_names (offset 0) (hide yes))\n"
       << "\t\t\t(exclude_from_sim no)\n"
       << "\t\t\t(in_bom yes)\n"
       << "\t\t\t(on_board yes)\n"
       << "\t\t\t(duplicate_pin_numbers_are_jumpers no)\n"
       << "\t\t\t(property \"Reference\" \"#PWR\" (at 0 -6.35 0) (hide yes) (effects (font (size 1.27 1.27))))\n"
       << "\t\t\t(property \"Value\" \"GND\" (at 0 -3.81 0) (effects (font (size 1.27 1.27))))\n"
       << "\t\t\t(property \"Footprint\" \"\" (at 0 0 0) (hide yes) (effects (font (size 1.27 1.27))))\n"
       << "\t\t\t(property \"Datasheet\" \"\" (at 0 0 0) (hide yes) (effects (font (size 1.27 1.27))))\n"
       << "\t\t\t(property \"Description\" \"Power symbol creates a global label with name \\\"GND\\\" , ground\" (at 0 0 0) (hide yes) (effects (font (size 1.27 1.27))))\n"
       << "\t\t\t(symbol \"GND_0_1\"\n"
       << "\t\t\t\t(polyline\n"
       << "\t\t\t\t\t(pts (xy 0 0) (xy 0 -1.27) (xy 1.27 -1.27) (xy 0 -2.54) (xy -1.27 -1.27) (xy 0 -1.27))\n"
       << "\t\t\t\t\t(stroke (width 0) (type default))\n"
       << "\t\t\t\t\t(fill (type none))\n"
       << "\t\t\t\t)\n"
       << "\t\t\t)\n"
       << "\t\t\t(symbol \"GND_1_1\"\n"
       << "\t\t\t\t(pin power_in line\n"
       << "\t\t\t\t\t(at 0 0 270)\n"
       << "\t\t\t\t\t(length 0)\n"
       << "\t\t\t\t\t(name \"\" (effects (font (size 1.27 1.27))))\n"
       << "\t\t\t\t\t(number \"1\" (effects (font (size 1.27 1.27))))\n"
       << "\t\t\t\t)\n"
       << "\t\t\t)\n"
       << "\t\t\t(embedded_fonts no)\n"
       << "\t\t)\n";
}

void emitPowerFlagLibSymbol(std::ostringstream& os) {
    os << "\t\t(symbol \"power:PWR_FLAG\"\n"
       << "\t\t\t(power global)\n"
       << "\t\t\t(pin_numbers (hide yes))\n"
       << "\t\t\t(pin_names (offset 0) (hide yes))\n"
       << "\t\t\t(exclude_from_sim no)\n"
       << "\t\t\t(in_bom yes)\n"
       << "\t\t\t(on_board yes)\n"
       << "\t\t\t(duplicate_pin_numbers_are_jumpers no)\n"
       << "\t\t\t(property \"Reference\" \"#FLG\" (at 0 1.905 0) (hide yes) (effects (font (size 1.27 1.27))))\n"
       << "\t\t\t(property \"Value\" \"PWR_FLAG\" (at 0 3.81 0) (effects (font (size 1.27 1.27))))\n"
       << "\t\t\t(property \"Footprint\" \"\" (at 0 0 0) (hide yes) (effects (font (size 1.27 1.27))))\n"
       << "\t\t\t(property \"Datasheet\" \"\" (at 0 0 0) (hide yes) (effects (font (size 1.27 1.27))))\n"
       << "\t\t\t(property \"Description\" \"Special symbol for telling ERC where power comes from\" (at 0 0 0) (hide yes) (effects (font (size 1.27 1.27))))\n"
       << "\t\t\t(symbol \"PWR_FLAG_0_1\"\n"
       << "\t\t\t\t(polyline\n"
       << "\t\t\t\t\t(pts (xy 0 0) (xy 0 1.27) (xy -1.016 1.905) (xy 0 2.54) (xy 1.016 1.905) (xy 0 1.27))\n"
       << "\t\t\t\t\t(stroke (width 0) (type default))\n"
       << "\t\t\t\t\t(fill (type none))\n"
       << "\t\t\t\t)\n"
       << "\t\t\t)\n"
       << "\t\t\t(symbol \"PWR_FLAG_1_1\"\n"
       << "\t\t\t\t(pin power_out line\n"
       << "\t\t\t\t\t(at 0 0 90)\n"
       << "\t\t\t\t\t(length 0)\n"
       << "\t\t\t\t\t(name \"pwr\" (effects (font (size 1.27 1.27))))\n"
       << "\t\t\t\t\t(number \"1\" (effects (font (size 1.27 1.27))))\n"
       << "\t\t\t\t)\n"
       << "\t\t\t)\n"
       << "\t\t\t(embedded_fonts no)\n"
       << "\t\t)\n";
}

// ============================================================================
// Live 2D SVG Helpers
// ============================================================================

std::optional<double> resolveNetVoltage(const ResolvedNet& net, const lab::LabBenchOutput* out) {
    if (!out) return std::nullopt;
    if (net.isGround) return 0.0;

    // 1. Check out->netVolts against any raw member or canonical key
    for (const auto& raw : net.rawMembers) {
        if (auto it = out->netVolts.find(raw); it != out->netVolts.end()) {
            return it->second;
        }
    }
    if (auto it = out->netVolts.find(net.canon); it != out->netVolts.end()) return it->second;
    // A sanitized label (e.g. GND_NET) might be someone else's true node.
    // Only the physical members or their canonical key can identify a voltage.

    // 2. Check solver nodeV map (transient final if ok, else DC solution)
    const auto& sol = out->tr.ok ? out->tr.final : out->dc;
    if (auto it = sol.nodeV.find(net.canon); it != sol.nodeV.end()) return it->second;
    for (const auto& raw : net.rawMembers) {
        if (auto it = sol.nodeV.find(raw); it != sol.nodeV.end()) return it->second;
    }
    if (auto it = out->dc.nodeV.find(net.canon); it != out->dc.nodeV.end()) return it->second;
    for (const auto& raw : net.rawMembers) {
        if (auto it = out->dc.nodeV.find(raw); it != out->dc.nodeV.end()) return it->second;
    }

    return std::nullopt;
}

const char* netPaletteColor(std::size_t idx) {
    static constexpr std::array<const char*, 10> kPalette = {
        "#38BDF8", // sky cyan
        "#F59E0B", // amber
        "#A78BFA", // violet
        "#34D399", // emerald
        "#FB7185", // rose
        "#22D3EE", // bright cyan
        "#FBBF24", // warm yellow
        "#C084FC", // lavender
        "#4ADE80", // green
        "#FB923C"  // orange
    };
    return kPalette[idx % kPalette.size()];
}

struct SvgPinPos {
    double px = 0.0;
    double py = 0.0;
    double outDx = 0.0; // unit outward direction X
    double outDy = 0.0; // unit outward direction Y
};

std::vector<SvgPinPos> computeSvgPins(const ResolvedDevice& dev, double cx, double cy) {
    const std::string& k = dev.kind;
    if (dev.isSource) {
        return {
            {cx, cy - 30.0, 0.0, -1.0}, // +
            {cx, cy + 30.0, 0.0, +1.0}  // -
        };
    }
    if (k == "POT") {
        return {
            {cx - 32.0, cy, -1.0, 0.0},
            {cx, cy + 28.0, 0.0, +1.0}, // wiper
            {cx + 32.0, cy, +1.0, 0.0}
        };
    }
    if (k == "BJT_NPN" || k == "BJT_PNP" || k == "NMOS" || k == "PMOS" ||
        k == "SCR" || k == "JFET" || k == "IGBT" || k == "TRIAC" || k == "REGULATOR") {
        return {
            {cx + 14.0, cy - 30.0, 0.0, -1.0}, // C / D / A / MT2 / IN
            {cx - 30.0, cy, -1.0, 0.0},        // B / G / K / MT1 / GND
            {cx + 14.0, cy + 30.0, 0.0, +1.0}  // E / S / G / OUT
        };
    }
    if ((k == "SHUNT" && dev.pins.size() == 4) || k == "TRAFO" || k == "VCVS" ||
        k == "VCCS" || k == "CCVS" || k == "CCCS") {
        return {
            {cx - 36.0, cy - 14.0, -1.0, 0.0},
            {cx - 36.0, cy + 14.0, -1.0, 0.0},
            {cx + 36.0, cy - 14.0, +1.0, 0.0},
            {cx + 36.0, cy + 14.0, +1.0, 0.0}
        };
    }
    if (k == "PV_PANEL") {
        return {
            {cx, cy - 30.0, 0.0, -1.0},
            {cx, cy + 30.0, 0.0, +1.0}
        };
    }
    if (k == "GATE") {
        return {
            {cx - 36.0, cy - 12.0, -1.0, 0.0},
            {cx - 36.0, cy + 12.0, -1.0, 0.0},
            {cx + 36.0, cy, +1.0, 0.0},
            {cx, cy - 34.0, 0.0, -1.0},
            {cx, cy + 34.0, 0.0, +1.0}
        };
    }
    if (k == "OPAMP") {
        return {
            {cx - 38.0, cy - 14.0, -1.0, 0.0}, // +
            {cx - 38.0, cy + 14.0, -1.0, 0.0}, // -
            {cx + 38.0, cy, +1.0, 0.0},        // OUT
            {cx, cy - 36.0, 0.0, -1.0},        // V+
            {cx, cy + 36.0, 0.0, +1.0}         // V-
        };
    }
    if (k == "NE555" || k == "LM3914" || k == "ANALOG_SWITCH") {
        return {
            {cx - 42.0, cy - 14.0, -1.0, 0.0},
            {cx - 42.0, cy + 14.0, -1.0, 0.0},
            {cx + 42.0, cy, +1.0, 0.0},
            {cx, cy - 38.0, 0.0, -1.0},
            {cx, cy + 38.0, 0.0, +1.0}
        };
    }
    // 2-pin horizontal devices
    return {
        {cx - 32.0, cy, -1.0, 0.0},
        {cx + 32.0, cy, +1.0, 0.0}
    };
}

void drawSvgGnd(std::ostringstream& os, double x, double y) {
    os << "<g class=\"gnd-sym\" stroke=\"#94A3B8\" stroke-width=\"2\" stroke-linecap=\"round\">\n"
       << "  <line x1=\"" << fmtSvgNum(x) << "\" y1=\"" << fmtSvgNum(y) << "\" x2=\"" << fmtSvgNum(x) << "\" y2=\"" << fmtSvgNum(y + 10.0) << "\"/>\n"
       << "  <line x1=\"" << fmtSvgNum(x - 10.0) << "\" y1=\"" << fmtSvgNum(y + 10.0) << "\" x2=\"" << fmtSvgNum(x + 10.0) << "\" y2=\"" << fmtSvgNum(y + 10.0) << "\"/>\n"
       << "  <line x1=\"" << fmtSvgNum(x - 6.5) << "\" y1=\"" << fmtSvgNum(y + 14.5) << "\" x2=\"" << fmtSvgNum(x + 6.5) << "\" y2=\"" << fmtSvgNum(y + 14.5) << "\"/>\n"
       << "  <line x1=\"" << fmtSvgNum(x - 3.0) << "\" y1=\"" << fmtSvgNum(y + 19.0) << "\" x2=\"" << fmtSvgNum(x + 3.0) << "\" y2=\"" << fmtSvgNum(y + 19.0) << "\"/>\n"
       << "</g>\n";
}

void drawSvgDeviceSymbol(std::ostringstream& os, const ResolvedDevice& dev, double cx, double cy, bool selected = false) {
    const bool faulted = !dev.failure.empty();
    const std::string stroke = faulted ? "#FF5B52" : "#E2E8F0";
    const std::string accent = faulted ? "#FF5B52" : "#38BDF8";
    const std::string& k = dev.kind;

    os << "<g class=\"sym" << (selected ? " selected" : "") << "\" data-ref=\"" << xmlEscape(dev.ref)
       << "\" data-id=\"" << xmlEscape(dev.origId) << "\" data-kind=\"" << xmlEscape(k) << "\">\n";

    if (selected) {
        os << "  <rect x=\"" << fmtSvgNum(cx - 48.0) << "\" y=\"" << fmtSvgNum(cy - 38.0)
           << "\" width=\"96\" height=\"76\" rx=\"11\" fill=\"rgba(56,189,248,0.14)\" stroke=\"#38BDF8\" stroke-width=\"2\" stroke-dasharray=\"6 3\"/>\n";
    }

    if (faulted) {
        os << "  <rect x=\"" << fmtSvgNum(cx - 44.0) << "\" y=\"" << fmtSvgNum(cy - 34.0)
           << "\" width=\"88\" height=\"68\" rx=\"10\" fill=\"rgba(239,68,68,0.14)\" stroke=\"#EF4444\" stroke-width=\"1.5\" stroke-dasharray=\"5 3\"/>\n";
    }

    if (k == "PSU_CH1" || k == "PSU_CH2") {
        os << "  <line x1=\"" << fmtSvgNum(cx) << "\" y1=\"" << fmtSvgNum(cy - 30.0) << "\" x2=\"" << fmtSvgNum(cx) << "\" y2=\"" << fmtSvgNum(cy - 20.0) << "\" stroke=\"" << stroke << "\" stroke-width=\"2\"/>\n"
           << "  <line x1=\"" << fmtSvgNum(cx) << "\" y1=\"" << fmtSvgNum(cy + 20.0) << "\" x2=\"" << fmtSvgNum(cx) << "\" y2=\"" << fmtSvgNum(cy + 30.0) << "\" stroke=\"" << stroke << "\" stroke-width=\"2\"/>\n"
           << "  <circle cx=\"" << fmtSvgNum(cx) << "\" cy=\"" << fmtSvgNum(cy) << "\" r=\"20\" fill=\"#132235\" stroke=\"#F59E0B\" stroke-width=\"2.2\"/>\n"
           << "  <line x1=\"" << fmtSvgNum(cx - 5.0) << "\" y1=\"" << fmtSvgNum(cy - 8.0) << "\" x2=\"" << fmtSvgNum(cx + 5.0) << "\" y2=\"" << fmtSvgNum(cy - 8.0) << "\" stroke=\"#F59E0B\" stroke-width=\"2\"/>\n"
           << "  <line x1=\"" << fmtSvgNum(cx) << "\" y1=\"" << fmtSvgNum(cy - 13.0) << "\" x2=\"" << fmtSvgNum(cx) << "\" y2=\"" << fmtSvgNum(cy - 3.0) << "\" stroke=\"#F59E0B\" stroke-width=\"2\"/>\n"
           << "  <line x1=\"" << fmtSvgNum(cx - 5.0) << "\" y1=\"" << fmtSvgNum(cy + 9.0) << "\" x2=\"" << fmtSvgNum(cx + 5.0) << "\" y2=\"" << fmtSvgNum(cy + 9.0) << "\" stroke=\"#94A3B8\" stroke-width=\"2\"/>\n";
    } else if (k == "GEN_CH1" || k == "GEN_CH2") {
        os << "  <line x1=\"" << fmtSvgNum(cx) << "\" y1=\"" << fmtSvgNum(cy - 30.0) << "\" x2=\"" << fmtSvgNum(cx) << "\" y2=\"" << fmtSvgNum(cy - 20.0) << "\" stroke=\"" << stroke << "\" stroke-width=\"2\"/>\n"
           << "  <line x1=\"" << fmtSvgNum(cx) << "\" y1=\"" << fmtSvgNum(cy + 20.0) << "\" x2=\"" << fmtSvgNum(cx) << "\" y2=\"" << fmtSvgNum(cy + 30.0) << "\" stroke=\"" << stroke << "\" stroke-width=\"2\"/>\n"
           << "  <circle cx=\"" << fmtSvgNum(cx) << "\" cy=\"" << fmtSvgNum(cy) << "\" r=\"20\" fill=\"#132235\" stroke=\"#38BDF8\" stroke-width=\"2.2\"/>\n";
        if (dev.subtype == "square") {
            os << "  <polyline points=\""
               << fmtSvgNum(cx - 11.0) << "," << fmtSvgNum(cy + 5.0) << " "
               << fmtSvgNum(cx - 11.0) << "," << fmtSvgNum(cy - 6.0) << " "
               << fmtSvgNum(cx) << "," << fmtSvgNum(cy - 6.0) << " "
               << fmtSvgNum(cx) << "," << fmtSvgNum(cy + 6.0) << " "
               << fmtSvgNum(cx + 11.0) << "," << fmtSvgNum(cy + 6.0) << " "
               << fmtSvgNum(cx + 11.0) << "," << fmtSvgNum(cy - 5.0)
               << "\" fill=\"none\" stroke=\"#38BDF8\" stroke-width=\"2\" stroke-linejoin=\"round\"/>\n";
        } else {
            os << "  <path d=\"M " << fmtSvgNum(cx - 12.0) << " " << fmtSvgNum(cy)
               << " Q " << fmtSvgNum(cx - 6.0) << " " << fmtSvgNum(cy - 13.0) << " " << fmtSvgNum(cx) << " " << fmtSvgNum(cy)
               << " T " << fmtSvgNum(cx + 12.0) << " " << fmtSvgNum(cy)
               << "\" fill=\"none\" stroke=\"#38BDF8\" stroke-width=\"2.2\" stroke-linecap=\"round\"/>\n";
        }
    } else if (k == "SHUNT" && dev.pins.size() == 4) {
        os << "  <rect x=\"" << fmtSvgNum(cx-28.) << "\" y=\"" << fmtSvgNum(cy-20.)
           << "\" width=\"56\" height=\"40\" rx=\"2\" fill=\"#132235\" stroke=\"" << stroke << "\"/>\n";
        for (int i=0; i<4; ++i) {
            const auto sign = i<2 ? -1. : 1.;
            const double y=cy+(i%2 ? 14. : -14.);
            os << "  <line x1=\"" << fmtSvgNum(cx+36.*sign) << "\" y1=\"" << fmtSvgNum(y)
               << "\" x2=\"" << fmtSvgNum(cx+28.*sign) << "\" y2=\"" << fmtSvgNum(y)
               << "\" stroke=\"" << stroke << "\" stroke-width=\"2\"/>\n"
               << "  <text x=\"" << fmtSvgNum(cx+14.*sign) << "\" y=\"" << fmtSvgNum(y+2.5)
               << "\" text-anchor=\"middle\" font-size=\"6.5\" fill=\"#E2E8F0\">" << dev.pins[i].name << "</text>\n";
        }
    } else if (k == "R" || k == "SHUNT") {
        os << "  <polyline points=\""
           << fmtSvgNum(cx - 32.0) << "," << fmtSvgNum(cy) << " "
           << fmtSvgNum(cx - 22.0) << "," << fmtSvgNum(cy) << " "
           << fmtSvgNum(cx - 18.0) << "," << fmtSvgNum(cy - 8.0) << " "
           << fmtSvgNum(cx - 11.0) << "," << fmtSvgNum(cy + 8.0) << " "
           << fmtSvgNum(cx - 4.0) << "," << fmtSvgNum(cy - 8.0) << " "
           << fmtSvgNum(cx + 4.0) << "," << fmtSvgNum(cy + 8.0) << " "
           << fmtSvgNum(cx + 11.0) << "," << fmtSvgNum(cy - 8.0) << " "
           << fmtSvgNum(cx + 18.0) << "," << fmtSvgNum(cy + 8.0) << " "
           << fmtSvgNum(cx + 22.0) << "," << fmtSvgNum(cy) << " "
           << fmtSvgNum(cx + 32.0) << "," << fmtSvgNum(cy)
           << "\" fill=\"none\" stroke=\"" << stroke << "\" stroke-width=\"2.2\" stroke-linejoin=\"round\" stroke-linecap=\"round\"/>\n";
    } else if (k == "C") {
        os << "  <line x1=\"" << fmtSvgNum(cx - 32.0) << "\" y1=\"" << fmtSvgNum(cy) << "\" x2=\"" << fmtSvgNum(cx - 4.5) << "\" y2=\"" << fmtSvgNum(cy) << "\" stroke=\"" << stroke << "\" stroke-width=\"2.2\"/>\n"
           << "  <line x1=\"" << fmtSvgNum(cx + 4.5) << "\" y1=\"" << fmtSvgNum(cy) << "\" x2=\"" << fmtSvgNum(cx + 32.0) << "\" y2=\"" << fmtSvgNum(cy) << "\" stroke=\"" << stroke << "\" stroke-width=\"2.2\"/>\n"
           << "  <line x1=\"" << fmtSvgNum(cx - 4.5) << "\" y1=\"" << fmtSvgNum(cy - 14.0) << "\" x2=\"" << fmtSvgNum(cx - 4.5) << "\" y2=\"" << fmtSvgNum(cy + 14.0) << "\" stroke=\"" << accent << "\" stroke-width=\"2.8\" stroke-linecap=\"round\"/>\n"
           << "  <line x1=\"" << fmtSvgNum(cx + 4.5) << "\" y1=\"" << fmtSvgNum(cy - 14.0) << "\" x2=\"" << fmtSvgNum(cx + 4.5) << "\" y2=\"" << fmtSvgNum(cy + 14.0) << "\" stroke=\"" << accent << "\" stroke-width=\"2.8\" stroke-linecap=\"round\"/>\n";
    } else if (k == "CP") {
        os << "  <line x1=\"" << fmtSvgNum(cx - 32.0) << "\" y1=\"" << fmtSvgNum(cy) << "\" x2=\"" << fmtSvgNum(cx - 5.0) << "\" y2=\"" << fmtSvgNum(cy) << "\" stroke=\"" << stroke << "\" stroke-width=\"2.2\"/>\n"
           << "  <line x1=\"" << fmtSvgNum(cx + 5.0) << "\" y1=\"" << fmtSvgNum(cy) << "\" x2=\"" << fmtSvgNum(cx + 32.0) << "\" y2=\"" << fmtSvgNum(cy) << "\" stroke=\"" << stroke << "\" stroke-width=\"2.2\"/>\n"
           << "  <line x1=\"" << fmtSvgNum(cx - 5.0) << "\" y1=\"" << fmtSvgNum(cy - 14.0) << "\" x2=\"" << fmtSvgNum(cx - 5.0) << "\" y2=\"" << fmtSvgNum(cy + 14.0) << "\" stroke=\"" << accent << "\" stroke-width=\"2.8\" stroke-linecap=\"round\"/>\n"
           << "  <path d=\"M " << fmtSvgNum(cx + 8.0) << " " << fmtSvgNum(cy - 14.0)
           << " Q " << fmtSvgNum(cx + 2.0) << " " << fmtSvgNum(cy) << " " << fmtSvgNum(cx + 8.0) << " " << fmtSvgNum(cy + 14.0)
           << "\" fill=\"none\" stroke=\"" << accent << "\" stroke-width=\"2.8\" stroke-linecap=\"round\"/>\n"
           << "  <text x=\"" << fmtSvgNum(cx - 14.0) << "\" y=\"" << fmtSvgNum(cy - 7.0)
           << "\" fill=\"#F59E0B\" font-size=\"12\" font-weight=\"700\" text-anchor=\"middle\">+</text>\n";
    } else if (k == "L") {
        os << "  <line x1=\"" << fmtSvgNum(cx - 32.0) << "\" y1=\"" << fmtSvgNum(cy) << "\" x2=\"" << fmtSvgNum(cx - 22.0) << "\" y2=\"" << fmtSvgNum(cy) << "\" stroke=\"" << stroke << "\" stroke-width=\"2.2\"/>\n"
           << "  <line x1=\"" << fmtSvgNum(cx + 22.0) << "\" y1=\"" << fmtSvgNum(cy) << "\" x2=\"" << fmtSvgNum(cx + 32.0) << "\" y2=\"" << fmtSvgNum(cy) << "\" stroke=\"" << stroke << "\" stroke-width=\"2.2\"/>\n"
           << "  <path d=\"M " << fmtSvgNum(cx - 22.0) << " " << fmtSvgNum(cy)
           << " A 5.5 7 0 0 1 " << fmtSvgNum(cx - 11.0) << " " << fmtSvgNum(cy)
           << " A 5.5 7 0 0 1 " << fmtSvgNum(cx) << " " << fmtSvgNum(cy)
           << " A 5.5 7 0 0 1 " << fmtSvgNum(cx + 11.0) << " " << fmtSvgNum(cy)
           << " A 5.5 7 0 0 1 " << fmtSvgNum(cx + 22.0) << " " << fmtSvgNum(cy)
           << "\" fill=\"none\" stroke=\"" << accent << "\" stroke-width=\"2.4\"/>\n";
    } else if (k == "D" || k == "ZENER" || k == "LED" || k == "SCHOTTKY" || k == "VARACTOR" || k == "PHOTODIODE" || k == "TUNNEL_DIODE") {
        const std::string bodyStroke = (k == "LED" && !faulted) ? dev.ledHex : stroke;
        os << "  <line x1=\"" << fmtSvgNum(cx - 32.0) << "\" y1=\"" << fmtSvgNum(cy) << "\" x2=\"" << fmtSvgNum(cx - 9.0) << "\" y2=\"" << fmtSvgNum(cy) << "\" stroke=\"" << stroke << "\" stroke-width=\"2.2\"/>\n"
           << "  <line x1=\"" << fmtSvgNum(cx + 9.0) << "\" y1=\"" << fmtSvgNum(cy) << "\" x2=\"" << fmtSvgNum(cx + 32.0) << "\" y2=\"" << fmtSvgNum(cy) << "\" stroke=\"" << stroke << "\" stroke-width=\"2.2\"/>\n"
           << "  <polygon points=\""
           << fmtSvgNum(cx - 9.0) << "," << fmtSvgNum(cy - 11.0) << " "
           << fmtSvgNum(cx + 9.0) << "," << fmtSvgNum(cy) << " "
           << fmtSvgNum(cx - 9.0) << "," << fmtSvgNum(cy + 11.0)
           << "\" fill=\"#132235\" stroke=\"" << bodyStroke << "\" stroke-width=\"2.2\" stroke-linejoin=\"round\"/>\n";
        if (k == "ZENER") {
            os << "  <polyline points=\""
               << fmtSvgNum(cx + 4.0) << "," << fmtSvgNum(cy - 14.0) << " "
               << fmtSvgNum(cx + 9.0) << "," << fmtSvgNum(cy - 11.0) << " "
               << fmtSvgNum(cx + 9.0) << "," << fmtSvgNum(cy + 11.0) << " "
               << fmtSvgNum(cx + 14.0) << "," << fmtSvgNum(cy + 14.0)
               << "\" fill=\"none\" stroke=\"#A78BFA\" stroke-width=\"2.6\" stroke-linecap=\"round\" stroke-linejoin=\"round\"/>\n";
        } else if (k == "SCHOTTKY") {
            os << "  <polyline points=\""
               << fmtSvgNum(cx + 5.0) << "," << fmtSvgNum(cy - 8.0) << " "
               << fmtSvgNum(cx + 5.0) << "," << fmtSvgNum(cy - 12.0) << " "
               << fmtSvgNum(cx + 9.0) << "," << fmtSvgNum(cy - 12.0) << " "
               << fmtSvgNum(cx + 9.0) << "," << fmtSvgNum(cy + 12.0) << " "
               << fmtSvgNum(cx + 13.0) << "," << fmtSvgNum(cy + 12.0) << " "
               << fmtSvgNum(cx + 13.0) << "," << fmtSvgNum(cy + 8.0)
               << "\" fill=\"none\" stroke=\"#38BDF8\" stroke-width=\"2.4\" stroke-linecap=\"round\" stroke-linejoin=\"round\"/>\n";
        } else if (k == "VARACTOR") {
            os << "  <line x1=\"" << fmtSvgNum(cx + 9.0) << "\" y1=\"" << fmtSvgNum(cy - 11.0)
               << "\" x2=\"" << fmtSvgNum(cx + 9.0) << "\" y2=\"" << fmtSvgNum(cy + 11.0)
               << "\" stroke=\"#38BDF8\" stroke-width=\"2.4\" stroke-linecap=\"round\"/>\n"
               << "  <line x1=\"" << fmtSvgNum(cx + 14.0) << "\" y1=\"" << fmtSvgNum(cy - 11.0)
               << "\" x2=\"" << fmtSvgNum(cx + 14.0) << "\" y2=\"" << fmtSvgNum(cy + 11.0)
               << "\" stroke=\"#38BDF8\" stroke-width=\"2.4\" stroke-linecap=\"round\"/>\n";
        } else if (k == "TUNNEL_DIODE") {
            os << "  <polyline points=\""
               << fmtSvgNum(cx + 5.0) << "," << fmtSvgNum(cy - 11.0) << " "
               << fmtSvgNum(cx + 9.0) << "," << fmtSvgNum(cy - 11.0) << " "
               << fmtSvgNum(cx + 9.0) << "," << fmtSvgNum(cy + 11.0) << " "
               << fmtSvgNum(cx + 5.0) << "," << fmtSvgNum(cy + 11.0)
               << "\" fill=\"none\" stroke=\"#F59E0B\" stroke-width=\"2.4\" stroke-linecap=\"round\" stroke-linejoin=\"round\"/>\n";
        } else {
            os << "  <line x1=\"" << fmtSvgNum(cx + 9.0) << "\" y1=\"" << fmtSvgNum(cy - 11.0)
               << "\" x2=\"" << fmtSvgNum(cx + 9.0) << "\" y2=\"" << fmtSvgNum(cy + 11.0)
               << "\" stroke=\"" << bodyStroke << "\" stroke-width=\"2.6\" stroke-linecap=\"round\"/>\n";
        }
        if (k == "LED") {
            os << "  <g stroke=\"" << bodyStroke << "\" stroke-width=\"1.8\" stroke-linecap=\"round\" fill=\"none\">\n"
               << "    <line x1=\"" << fmtSvgNum(cx - 1.0) << "\" y1=\"" << fmtSvgNum(cy - 13.0) << "\" x2=\"" << fmtSvgNum(cx + 8.0) << "\" y2=\"" << fmtSvgNum(cy - 22.0) << "\"/>\n"
               << "    <polyline points=\"" << fmtSvgNum(cx + 4.0) << "," << fmtSvgNum(cy - 22.0) << " " << fmtSvgNum(cx + 8.0) << "," << fmtSvgNum(cy - 22.0) << " " << fmtSvgNum(cx + 8.0) << "," << fmtSvgNum(cy - 18.0) << "\"/>\n"
               << "    <line x1=\"" << fmtSvgNum(cx + 6.0) << "\" y1=\"" << fmtSvgNum(cy - 10.0) << "\" x2=\"" << fmtSvgNum(cx + 15.0) << "\" y2=\"" << fmtSvgNum(cy - 19.0) << "\"/>\n"
               << "    <polyline points=\"" << fmtSvgNum(cx + 11.0) << "," << fmtSvgNum(cy - 19.0) << " " << fmtSvgNum(cx + 15.0) << "," << fmtSvgNum(cy - 19.0) << " " << fmtSvgNum(cx + 15.0) << "," << fmtSvgNum(cy - 15.0) << "\"/>\n"
               << "  </g>\n";
        } else if (k == "PHOTODIODE") {
            os << "  <g stroke=\"#FBBF24\" stroke-width=\"1.8\" stroke-linecap=\"round\" fill=\"none\">\n"
               << "    <line x1=\"" << fmtSvgNum(cx - 9.0) << "\" y1=\"" << fmtSvgNum(cy - 22.0) << "\" x2=\"" << fmtSvgNum(cx) << "\" y2=\"" << fmtSvgNum(cy - 13.0) << "\"/>\n"
               << "    <polyline points=\"" << fmtSvgNum(cx - 4.0) << "," << fmtSvgNum(cy - 13.0) << " " << fmtSvgNum(cx) << "," << fmtSvgNum(cy - 13.0) << " " << fmtSvgNum(cx) << "," << fmtSvgNum(cy - 17.0) << "\"/>\n"
               << "    <line x1=\"" << fmtSvgNum(cx - 2.0) << "\" y1=\"" << fmtSvgNum(cy - 24.0) << "\" x2=\"" << fmtSvgNum(cx + 7.0) << "\" y2=\"" << fmtSvgNum(cy - 15.0) << "\"/>\n"
               << "    <polyline points=\"" << fmtSvgNum(cx + 3.0) << "," << fmtSvgNum(cy - 15.0) << " " << fmtSvgNum(cx + 7.0) << "," << fmtSvgNum(cy - 15.0) << " " << fmtSvgNum(cx + 7.0) << "," << fmtSvgNum(cy - 19.0) << "\"/>\n"
               << "  </g>\n";
        }
    } else if (k == "XTAL") {
        os << "  <line x1=\"" << fmtSvgNum(cx - 32.0) << "\" y1=\"" << fmtSvgNum(cy) << "\" x2=\"" << fmtSvgNum(cx - 10.0) << "\" y2=\"" << fmtSvgNum(cy) << "\" stroke=\"" << stroke << "\" stroke-width=\"2.2\"/>\n"
           << "  <line x1=\"" << fmtSvgNum(cx + 10.0) << "\" y1=\"" << fmtSvgNum(cy) << "\" x2=\"" << fmtSvgNum(cx + 32.0) << "\" y2=\"" << fmtSvgNum(cy) << "\" stroke=\"" << stroke << "\" stroke-width=\"2.2\"/>\n"
           << "  <line x1=\"" << fmtSvgNum(cx - 10.0) << "\" y1=\"" << fmtSvgNum(cy - 12.0) << "\" x2=\"" << fmtSvgNum(cx - 10.0) << "\" y2=\"" << fmtSvgNum(cy + 12.0) << "\" stroke=\"" << accent << "\" stroke-width=\"2.4\"/>\n"
           << "  <line x1=\"" << fmtSvgNum(cx + 10.0) << "\" y1=\"" << fmtSvgNum(cy - 12.0) << "\" x2=\"" << fmtSvgNum(cx + 10.0) << "\" y2=\"" << fmtSvgNum(cy + 12.0) << "\" stroke=\"" << accent << "\" stroke-width=\"2.4\"/>\n"
           << "  <rect x=\"" << fmtSvgNum(cx - 5.5) << "\" y=\"" << fmtSvgNum(cy - 13.0) << "\" width=\"11\" height=\"26\" rx=\"1.5\" fill=\"#132235\" stroke=\"" << stroke << "\" stroke-width=\"2.2\"/>\n";
    } else if (k == "BATTERY") {
        os << "  <line x1=\"" << fmtSvgNum(cx - 32.0) << "\" y1=\"" << fmtSvgNum(cy) << "\" x2=\"" << fmtSvgNum(cx - 9.0) << "\" y2=\"" << fmtSvgNum(cy) << "\" stroke=\"" << stroke << "\" stroke-width=\"2.2\"/>\n"
           << "  <line x1=\"" << fmtSvgNum(cx + 9.0) << "\" y1=\"" << fmtSvgNum(cy) << "\" x2=\"" << fmtSvgNum(cx + 32.0) << "\" y2=\"" << fmtSvgNum(cy) << "\" stroke=\"" << stroke << "\" stroke-width=\"2.2\"/>\n"
           << "  <line x1=\"" << fmtSvgNum(cx - 9.0) << "\" y1=\"" << fmtSvgNum(cy - 15.0) << "\" x2=\"" << fmtSvgNum(cx - 9.0) << "\" y2=\"" << fmtSvgNum(cy + 15.0) << "\" stroke=\"#F59E0B\" stroke-width=\"2.2\"/>\n"
           << "  <line x1=\"" << fmtSvgNum(cx - 2.0) << "\" y1=\"" << fmtSvgNum(cy - 8.0) << "\" x2=\"" << fmtSvgNum(cx - 2.0) << "\" y2=\"" << fmtSvgNum(cy + 8.0) << "\" stroke=\"" << stroke << "\" stroke-width=\"3.6\"/>\n"
           << "  <line x1=\"" << fmtSvgNum(cx + 4.0) << "\" y1=\"" << fmtSvgNum(cy - 15.0) << "\" x2=\"" << fmtSvgNum(cx + 4.0) << "\" y2=\"" << fmtSvgNum(cy + 15.0) << "\" stroke=\"#F59E0B\" stroke-width=\"2.2\"/>\n"
           << "  <line x1=\"" << fmtSvgNum(cx + 9.0) << "\" y1=\"" << fmtSvgNum(cy - 8.0) << "\" x2=\"" << fmtSvgNum(cx + 9.0) << "\" y2=\"" << fmtSvgNum(cy + 8.0) << "\" stroke=\"" << stroke << "\" stroke-width=\"3.6\"/>\n"
           << "  <text x=\"" << fmtSvgNum(cx - 17.0) << "\" y=\"" << fmtSvgNum(cy - 8.0) << "\" fill=\"#F59E0B\" font-size=\"11\" font-weight=\"700\" text-anchor=\"middle\">+</text>\n";
    } else if (k == "POT") {
        os << "  <polyline points=\""
           << fmtSvgNum(cx - 32.0) << "," << fmtSvgNum(cy) << " "
           << fmtSvgNum(cx - 22.0) << "," << fmtSvgNum(cy) << " "
           << fmtSvgNum(cx - 18.0) << "," << fmtSvgNum(cy - 8.0) << " "
           << fmtSvgNum(cx - 11.0) << "," << fmtSvgNum(cy + 8.0) << " "
           << fmtSvgNum(cx - 4.0) << "," << fmtSvgNum(cy - 8.0) << " "
           << fmtSvgNum(cx + 4.0) << "," << fmtSvgNum(cy + 8.0) << " "
           << fmtSvgNum(cx + 11.0) << "," << fmtSvgNum(cy - 8.0) << " "
           << fmtSvgNum(cx + 18.0) << "," << fmtSvgNum(cy + 8.0) << " "
           << fmtSvgNum(cx + 22.0) << "," << fmtSvgNum(cy) << " "
           << fmtSvgNum(cx + 32.0) << "," << fmtSvgNum(cy)
           << "\" fill=\"none\" stroke=\"" << stroke << "\" stroke-width=\"2.2\" stroke-linejoin=\"round\"/>\n"
           << "  <line x1=\"" << fmtSvgNum(cx) << "\" y1=\"" << fmtSvgNum(cy + 28.0) << "\" x2=\"" << fmtSvgNum(cx) << "\" y2=\"" << fmtSvgNum(cy + 9.0) << "\" stroke=\"#F59E0B\" stroke-width=\"2.2\"/>\n"
           << "  <polygon points=\"" << fmtSvgNum(cx - 4.5) << "," << fmtSvgNum(cy + 15.0) << " "
           << fmtSvgNum(cx) << "," << fmtSvgNum(cy + 8.0) << " "
           << fmtSvgNum(cx + 4.5) << "," << fmtSvgNum(cy + 15.0) << "\" fill=\"#F59E0B\"/>\n";
    } else if (k == "NTC") {
        os << "  <line x1=\"" << fmtSvgNum(cx - 32.0) << "\" y1=\"" << fmtSvgNum(cy) << "\" x2=\"" << fmtSvgNum(cx - 18.0) << "\" y2=\"" << fmtSvgNum(cy) << "\" stroke=\"" << stroke << "\" stroke-width=\"2.2\"/>\n"
           << "  <line x1=\"" << fmtSvgNum(cx + 18.0) << "\" y1=\"" << fmtSvgNum(cy) << "\" x2=\"" << fmtSvgNum(cx + 32.0) << "\" y2=\"" << fmtSvgNum(cy) << "\" stroke=\"" << stroke << "\" stroke-width=\"2.2\"/>\n"
           << "  <rect x=\"" << fmtSvgNum(cx - 18.0) << "\" y=\"" << fmtSvgNum(cy - 8.0) << "\" width=\"36\" height=\"16\" rx=\"2\" fill=\"#132235\" stroke=\"" << stroke << "\" stroke-width=\"2.2\"/>\n"
           << "  <polyline points=\"" << fmtSvgNum(cx - 16.0) << "," << fmtSvgNum(cy + 14.0) << " " << fmtSvgNum(cx - 10.0) << "," << fmtSvgNum(cy + 14.0) << " " << fmtSvgNum(cx + 13.0) << "," << fmtSvgNum(cy - 14.0)
           << "\" fill=\"none\" stroke=\"#FB923C\" stroke-width=\"2.2\" stroke-linecap=\"round\"/>\n"
           << "  <text x=\"" << fmtSvgNum(cx + 14.0) << "\" y=\"" << fmtSvgNum(cy + 16.0) << "\" fill=\"#FB923C\" font-size=\"9\" font-weight=\"700\">-t</text>\n";
    } else if (k == "LDR") {
        os << "  <circle cx=\"" << fmtSvgNum(cx) << "\" cy=\"" << fmtSvgNum(cy) << "\" r=\"18\" fill=\"#132235\" stroke=\"#FBBF24\" stroke-width=\"1.6\" stroke-dasharray=\"3 2\"/>\n"
           << "  <polyline points=\""
           << fmtSvgNum(cx - 32.0) << "," << fmtSvgNum(cy) << " "
           << fmtSvgNum(cx - 14.0) << "," << fmtSvgNum(cy) << " "
           << fmtSvgNum(cx - 10.0) << "," << fmtSvgNum(cy - 6.0) << " "
           << fmtSvgNum(cx - 4.0) << "," << fmtSvgNum(cy + 6.0) << " "
           << fmtSvgNum(cx + 4.0) << "," << fmtSvgNum(cy - 6.0) << " "
           << fmtSvgNum(cx + 10.0) << "," << fmtSvgNum(cy + 6.0) << " "
           << fmtSvgNum(cx + 14.0) << "," << fmtSvgNum(cy) << " "
           << fmtSvgNum(cx + 32.0) << "," << fmtSvgNum(cy)
           << "\" fill=\"none\" stroke=\"" << stroke << "\" stroke-width=\"2\"/>\n"
           << "  <g stroke=\"#FBBF24\" stroke-width=\"1.6\" fill=\"none\">\n"
           << "    <line x1=\"" << fmtSvgNum(cx - 18.0) << "\" y1=\"" << fmtSvgNum(cy - 22.0) << "\" x2=\"" << fmtSvgNum(cx - 9.0) << "\" y2=\"" << fmtSvgNum(cy - 13.0) << "\"/>\n"
           << "    <polyline points=\"" << fmtSvgNum(cx - 13.0) << "," << fmtSvgNum(cy - 13.0) << " " << fmtSvgNum(cx - 9.0) << "," << fmtSvgNum(cy - 13.0) << " " << fmtSvgNum(cx - 9.0) << "," << fmtSvgNum(cy - 17.0) << "\"/>\n"
           << "    <line x1=\"" << fmtSvgNum(cx - 10.0) << "\" y1=\"" << fmtSvgNum(cy - 24.0) << "\" x2=\"" << fmtSvgNum(cx - 1.0) << "\" y2=\"" << fmtSvgNum(cy - 15.0) << "\"/>\n"
           << "    <polyline points=\"" << fmtSvgNum(cx - 5.0) << "," << fmtSvgNum(cy - 15.0) << " " << fmtSvgNum(cx - 1.0) << "," << fmtSvgNum(cy - 15.0) << " " << fmtSvgNum(cx - 1.0) << "," << fmtSvgNum(cy - 19.0) << "\"/>\n"
           << "  </g>\n";
    } else if (k == "FUSE") {
        os << "  <line x1=\"" << fmtSvgNum(cx - 32.0) << "\" y1=\"" << fmtSvgNum(cy) << "\" x2=\"" << fmtSvgNum(cx - 18.0) << "\" y2=\"" << fmtSvgNum(cy) << "\" stroke=\"" << stroke << "\" stroke-width=\"2.2\"/>\n"
           << "  <line x1=\"" << fmtSvgNum(cx + 18.0) << "\" y1=\"" << fmtSvgNum(cy) << "\" x2=\"" << fmtSvgNum(cx + 32.0) << "\" y2=\"" << fmtSvgNum(cy) << "\" stroke=\"" << stroke << "\" stroke-width=\"2.2\"/>\n"
           << "  <rect x=\"" << fmtSvgNum(cx - 18.0) << "\" y=\"" << fmtSvgNum(cy - 8.0) << "\" width=\"36\" height=\"16\" rx=\"4\" fill=\"#132235\" stroke=\"" << stroke << "\" stroke-width=\"2.2\"/>\n";
        if (dev.failure == "fuse_blown") {
            os << "  <line x1=\"" << fmtSvgNum(cx - 16.0) << "\" y1=\"" << fmtSvgNum(cy) << "\" x2=\"" << fmtSvgNum(cx - 4.0) << "\" y2=\"" << fmtSvgNum(cy - 4.0) << "\" stroke=\"#EF4444\" stroke-width=\"2\"/>\n"
               << "  <line x1=\"" << fmtSvgNum(cx + 4.0) << "\" y1=\"" << fmtSvgNum(cy + 4.0) << "\" x2=\"" << fmtSvgNum(cx + 16.0) << "\" y2=\"" << fmtSvgNum(cy) << "\" stroke=\"#EF4444\" stroke-width=\"2\"/>\n";
        } else {
            os << "  <path d=\"M " << fmtSvgNum(cx - 18.0) << " " << fmtSvgNum(cy)
               << " Q " << fmtSvgNum(cx - 9.0) << " " << fmtSvgNum(cy - 7.0) << " " << fmtSvgNum(cx) << " " << fmtSvgNum(cy)
               << " T " << fmtSvgNum(cx + 18.0) << " " << fmtSvgNum(cy)
               << "\" fill=\"none\" stroke=\"#F59E0B\" stroke-width=\"2\"/>\n";
        }
    } else if (k == "SW") {
        const bool closed = dev.param2 >= 0.5;
        os << "  <line x1=\"" << fmtSvgNum(cx - 32.0) << "\" y1=\"" << fmtSvgNum(cy) << "\" x2=\"" << fmtSvgNum(cx - 14.0) << "\" y2=\"" << fmtSvgNum(cy) << "\" stroke=\"" << stroke << "\" stroke-width=\"2.2\"/>\n"
           << "  <line x1=\"" << fmtSvgNum(cx + 14.0) << "\" y1=\"" << fmtSvgNum(cy) << "\" x2=\"" << fmtSvgNum(cx + 32.0) << "\" y2=\"" << fmtSvgNum(cy) << "\" stroke=\"" << stroke << "\" stroke-width=\"2.2\"/>\n"
           << "  <circle cx=\"" << fmtSvgNum(cx - 14.0) << "\" cy=\"" << fmtSvgNum(cy) << "\" r=\"3.5\" fill=\"#0D1520\" stroke=\"" << stroke << "\" stroke-width=\"2\"/>\n"
           << "  <circle cx=\"" << fmtSvgNum(cx + 14.0) << "\" cy=\"" << fmtSvgNum(cy) << "\" r=\"3.5\" fill=\"#0D1520\" stroke=\"" << stroke << "\" stroke-width=\"2\"/>\n"
           << "  <line x1=\"" << fmtSvgNum(cx - 11.0) << "\" y1=\"" << fmtSvgNum(cy - (closed ? 1.5 : 2.0))
           << "\" x2=\"" << fmtSvgNum(cx + 12.0) << "\" y2=\"" << fmtSvgNum(cy - (closed ? 1.5 : 13.0))
           << "\" stroke=\"" << (closed ? "#34D399" : "#F59E0B") << "\" stroke-width=\"2.6\" stroke-linecap=\"round\"/>\n";
    } else if (k == "BJT_NPN" || k == "BJT_PNP") {
        const bool isNpn = (k == "BJT_NPN");
        os << "  <circle cx=\"" << fmtSvgNum(cx + 3.0) << "\" cy=\"" << fmtSvgNum(cy) << "\" r=\"20\" fill=\"#132235\" stroke=\"" << accent << "\" stroke-width=\"2\"/>\n"
           << "  <line x1=\"" << fmtSvgNum(cx - 30.0) << "\" y1=\"" << fmtSvgNum(cy) << "\" x2=\"" << fmtSvgNum(cx - 6.0) << "\" y2=\"" << fmtSvgNum(cy) << "\" stroke=\"" << stroke << "\" stroke-width=\"2.2\"/>\n"
           << "  <line x1=\"" << fmtSvgNum(cx - 6.0) << "\" y1=\"" << fmtSvgNum(cy - 12.0) << "\" x2=\"" << fmtSvgNum(cx - 6.0) << "\" y2=\"" << fmtSvgNum(cy + 12.0) << "\" stroke=\"" << stroke << "\" stroke-width=\"3\" stroke-linecap=\"round\"/>\n"
           << "  <polyline points=\"" << fmtSvgNum(cx - 6.0) << "," << fmtSvgNum(cy - 6.0) << " " << fmtSvgNum(cx + 14.0) << "," << fmtSvgNum(cy - 16.0) << " " << fmtSvgNum(cx + 14.0) << "," << fmtSvgNum(cy - 30.0) << "\" fill=\"none\" stroke=\"" << stroke << "\" stroke-width=\"2.2\"/>\n"
           << "  <polyline points=\"" << fmtSvgNum(cx - 6.0) << "," << fmtSvgNum(cy + 6.0) << " " << fmtSvgNum(cx + 14.0) << "," << fmtSvgNum(cy + 16.0) << " " << fmtSvgNum(cx + 14.0) << "," << fmtSvgNum(cy + 30.0) << "\" fill=\"none\" stroke=\"" << stroke << "\" stroke-width=\"2.2\"/>\n";
        if (isNpn) {
            os << "  <polygon points=\"" << fmtSvgNum(cx + 10.0) << "," << fmtSvgNum(cy + 14.0) << " "
               << fmtSvgNum(cx + 2.0) << "," << fmtSvgNum(cy + 13.5) << " "
               << fmtSvgNum(cx + 5.5) << "," << fmtSvgNum(cy + 8.0) << "\" fill=\"" << accent << "\"/>\n";
        } else {
            os << "  <polygon points=\"" << fmtSvgNum(cx - 2.0) << "," << fmtSvgNum(cy + 8.0) << " "
               << fmtSvgNum(cx + 6.0) << "," << fmtSvgNum(cy + 8.5) << " "
               << fmtSvgNum(cx + 2.5) << "," << fmtSvgNum(cy + 14.0) << "\" fill=\"" << accent << "\"/>\n";
        }
    } else if (k == "IGBT") {
        os << "  <circle cx=\"" << fmtSvgNum(cx + 3.0) << "\" cy=\"" << fmtSvgNum(cy) << "\" r=\"20\" fill=\"#132235\" stroke=\"#FB923C\" stroke-width=\"2\"/>\n"
           << "  <line x1=\"" << fmtSvgNum(cx - 30.0) << "\" y1=\"" << fmtSvgNum(cy) << "\" x2=\"" << fmtSvgNum(cx - 10.0) << "\" y2=\"" << fmtSvgNum(cy) << "\" stroke=\"" << stroke << "\" stroke-width=\"2.2\"/>\n"
           << "  <line x1=\"" << fmtSvgNum(cx - 10.0) << "\" y1=\"" << fmtSvgNum(cy - 11.0) << "\" x2=\"" << fmtSvgNum(cx - 10.0) << "\" y2=\"" << fmtSvgNum(cy + 11.0) << "\" stroke=\"#FB923C\" stroke-width=\"2.4\"/>\n"
           << "  <line x1=\"" << fmtSvgNum(cx - 5.0) << "\" y1=\"" << fmtSvgNum(cy - 12.0) << "\" x2=\"" << fmtSvgNum(cx - 5.0) << "\" y2=\"" << fmtSvgNum(cy + 12.0) << "\" stroke=\"" << stroke << "\" stroke-width=\"2.8\" stroke-linecap=\"round\"/>\n"
           << "  <polyline points=\"" << fmtSvgNum(cx - 5.0) << "," << fmtSvgNum(cy - 6.0) << " " << fmtSvgNum(cx + 14.0) << "," << fmtSvgNum(cy - 16.0) << " " << fmtSvgNum(cx + 14.0) << "," << fmtSvgNum(cy - 30.0) << "\" fill=\"none\" stroke=\"" << stroke << "\" stroke-width=\"2.2\"/>\n"
           << "  <polyline points=\"" << fmtSvgNum(cx - 5.0) << "," << fmtSvgNum(cy + 6.0) << " " << fmtSvgNum(cx + 14.0) << "," << fmtSvgNum(cy + 16.0) << " " << fmtSvgNum(cx + 14.0) << "," << fmtSvgNum(cy + 30.0) << "\" fill=\"none\" stroke=\"" << stroke << "\" stroke-width=\"2.2\"/>\n"
           << "  <polygon points=\"" << fmtSvgNum(cx + 10.0) << "," << fmtSvgNum(cy + 14.0) << " "
           << fmtSvgNum(cx + 2.0) << "," << fmtSvgNum(cy + 13.5) << " "
           << fmtSvgNum(cx + 5.5) << "," << fmtSvgNum(cy + 8.0) << "\" fill=\"#FB923C\"/>\n";
    } else if (k == "JFET") {
        os << "  <circle cx=\"" << fmtSvgNum(cx + 3.0) << "\" cy=\"" << fmtSvgNum(cy) << "\" r=\"20\" fill=\"#132235\" stroke=\"#34D399\" stroke-width=\"2\"/>\n"
           << "  <line x1=\"" << fmtSvgNum(cx - 30.0) << "\" y1=\"" << fmtSvgNum(cy) << "\" x2=\"" << fmtSvgNum(cx - 5.0) << "\" y2=\"" << fmtSvgNum(cy) << "\" stroke=\"" << stroke << "\" stroke-width=\"2.2\"/>\n"
           << "  <line x1=\"" << fmtSvgNum(cx - 4.0) << "\" y1=\"" << fmtSvgNum(cy - 13.0) << "\" x2=\"" << fmtSvgNum(cx - 4.0) << "\" y2=\"" << fmtSvgNum(cy + 13.0) << "\" stroke=\"" << stroke << "\" stroke-width=\"3\" stroke-linecap=\"round\"/>\n"
           << "  <polyline points=\"" << fmtSvgNum(cx - 4.0) << "," << fmtSvgNum(cy - 10.0) << " " << fmtSvgNum(cx + 14.0) << "," << fmtSvgNum(cy - 10.0) << " " << fmtSvgNum(cx + 14.0) << "," << fmtSvgNum(cy - 30.0) << "\" fill=\"none\" stroke=\"" << stroke << "\" stroke-width=\"2.2\"/>\n"
           << "  <polyline points=\"" << fmtSvgNum(cx - 4.0) << "," << fmtSvgNum(cy + 10.0) << " " << fmtSvgNum(cx + 14.0) << "," << fmtSvgNum(cy + 10.0) << " " << fmtSvgNum(cx + 14.0) << "," << fmtSvgNum(cy + 30.0) << "\" fill=\"none\" stroke=\"" << stroke << "\" stroke-width=\"2.2\"/>\n"
           << "  <polygon points=\"" << fmtSvgNum(cx - 5.0) << "," << fmtSvgNum(cy) << " " << fmtSvgNum(cx - 12.0) << "," << fmtSvgNum(cy - 4.0) << " " << fmtSvgNum(cx - 12.0) << "," << fmtSvgNum(cy + 4.0) << "\" fill=\"#34D399\"/>\n";
    } else if (k == "TRIAC") {
        os << "  <circle cx=\"" << fmtSvgNum(cx + 3.0) << "\" cy=\"" << fmtSvgNum(cy) << "\" r=\"20\" fill=\"#132235\" stroke=\"#FB7185\" stroke-width=\"2\"/>\n"
           << "  <line x1=\"" << fmtSvgNum(cx - 8.0) << "\" y1=\"" << fmtSvgNum(cy - 10.0) << "\" x2=\"" << fmtSvgNum(cx + 14.0) << "\" y2=\"" << fmtSvgNum(cy - 10.0) << "\" stroke=\"#FB7185\" stroke-width=\"2.2\"/>\n"
           << "  <line x1=\"" << fmtSvgNum(cx - 8.0) << "\" y1=\"" << fmtSvgNum(cy + 10.0) << "\" x2=\"" << fmtSvgNum(cx + 14.0) << "\" y2=\"" << fmtSvgNum(cy + 10.0) << "\" stroke=\"#FB7185\" stroke-width=\"2.2\"/>\n"
           << "  <polygon points=\"" << fmtSvgNum(cx - 7.0) << "," << fmtSvgNum(cy - 10.0) << " " << fmtSvgNum(cx + 3.0) << "," << fmtSvgNum(cy - 10.0) << " " << fmtSvgNum(cx - 2.0) << "," << fmtSvgNum(cy + 10.0) << "\" fill=\"#1E293B\" stroke=\"#FB7185\" stroke-width=\"1.8\"/>\n"
           << "  <polygon points=\"" << fmtSvgNum(cx + 3.0) << "," << fmtSvgNum(cy + 10.0) << " " << fmtSvgNum(cx + 13.0) << "," << fmtSvgNum(cy + 10.0) << " " << fmtSvgNum(cx + 8.0) << "," << fmtSvgNum(cy - 10.0) << "\" fill=\"#1E293B\" stroke=\"#FB7185\" stroke-width=\"1.8\"/>\n"
           << "  <line x1=\"" << fmtSvgNum(cx + 14.0) << "\" y1=\"" << fmtSvgNum(cy - 30.0) << "\" x2=\"" << fmtSvgNum(cx + 14.0) << "\" y2=\"" << fmtSvgNum(cy - 10.0) << "\" stroke=\"" << stroke << "\" stroke-width=\"2.2\"/>\n"
           << "  <line x1=\"" << fmtSvgNum(cx - 30.0) << "\" y1=\"" << fmtSvgNum(cy) << "\" x2=\"" << fmtSvgNum(cx - 8.0) << "\" y2=\"" << fmtSvgNum(cy + 10.0) << "\" stroke=\"" << stroke << "\" stroke-width=\"2.2\"/>\n"
           << "  <line x1=\"" << fmtSvgNum(cx + 14.0) << "\" y1=\"" << fmtSvgNum(cy + 10.0) << "\" x2=\"" << fmtSvgNum(cx + 14.0) << "\" y2=\"" << fmtSvgNum(cy + 30.0) << "\" stroke=\"" << stroke << "\" stroke-width=\"2.2\"/>\n";
    } else if (k == "REGULATOR") {
        os << "  <rect x=\"" << fmtSvgNum(cx - 18.0) << "\" y=\"" << fmtSvgNum(cy - 18.0) << "\" width=\"38\" height=\"36\" rx=\"4\" fill=\"#162436\" stroke=\"#38BDF8\" stroke-width=\"2.2\"/>\n"
           << "  <line x1=\"" << fmtSvgNum(cx + 14.0) << "\" y1=\"" << fmtSvgNum(cy - 30.0) << "\" x2=\"" << fmtSvgNum(cx + 14.0) << "\" y2=\"" << fmtSvgNum(cy - 18.0) << "\" stroke=\"" << stroke << "\" stroke-width=\"2.2\"/>\n"
           << "  <line x1=\"" << fmtSvgNum(cx - 30.0) << "\" y1=\"" << fmtSvgNum(cy) << "\" x2=\"" << fmtSvgNum(cx - 18.0) << "\" y2=\"" << fmtSvgNum(cy) << "\" stroke=\"" << stroke << "\" stroke-width=\"2.2\"/>\n"
           << "  <line x1=\"" << fmtSvgNum(cx + 14.0) << "\" y1=\"" << fmtSvgNum(cy + 18.0) << "\" x2=\"" << fmtSvgNum(cx + 14.0) << "\" y2=\"" << fmtSvgNum(cy + 30.0) << "\" stroke=\"" << stroke << "\" stroke-width=\"2.2\"/>\n"
           << "  <text x=\"" << fmtSvgNum(cx + 1.0) << "\" y=\"" << fmtSvgNum(cy + 3.0) << "\" fill=\"#E2E8F0\" font-size=\"9\" font-weight=\"700\" text-anchor=\"middle\">REG</text>\n"
           << "  <text x=\"" << fmtSvgNum(cx + 12.0) << "\" y=\"" << fmtSvgNum(cy - 8.0) << "\" fill=\"#94A3B8\" font-size=\"7\" text-anchor=\"end\">IN</text>\n"
           << "  <text x=\"" << fmtSvgNum(cx - 15.0) << "\" y=\"" << fmtSvgNum(cy + 3.0) << "\" fill=\"#94A3B8\" font-size=\"7\">G</text>\n"
           << "  <text x=\"" << fmtSvgNum(cx + 12.0) << "\" y=\"" << fmtSvgNum(cy + 14.0) << "\" fill=\"#94A3B8\" font-size=\"7\" text-anchor=\"end\">OUT</text>\n";
    } else if (k == "NMOS" || k == "PMOS") {
        const bool isP = (k == "PMOS");
        const char* mosCol = isP ? "#38BDF8" : "#A78BFA";
        os << "  <circle cx=\"" << fmtSvgNum(cx + 3.0) << "\" cy=\"" << fmtSvgNum(cy) << "\" r=\"20\" fill=\"#132235\" stroke=\"" << mosCol << "\" stroke-width=\"2\"/>\n"
           << "  <line x1=\"" << fmtSvgNum(cx - 30.0) << "\" y1=\"" << fmtSvgNum(cy) << "\" x2=\"" << fmtSvgNum(cx - 9.0) << "\" y2=\"" << fmtSvgNum(cy) << "\" stroke=\"" << stroke << "\" stroke-width=\"2.2\"/>\n"
           << "  <line x1=\"" << fmtSvgNum(cx - 9.0) << "\" y1=\"" << fmtSvgNum(cy - 12.0) << "\" x2=\"" << fmtSvgNum(cx - 9.0) << "\" y2=\"" << fmtSvgNum(cy + 12.0) << "\" stroke=\"" << stroke << "\" stroke-width=\"2.5\"/>\n"
           << "  <line x1=\"" << fmtSvgNum(cx - 4.0) << "\" y1=\"" << fmtSvgNum(cy - 13.0) << "\" x2=\"" << fmtSvgNum(cx - 4.0) << "\" y2=\"" << fmtSvgNum(cy - 6.0) << "\" stroke=\"" << stroke << "\" stroke-width=\"2.5\"/>\n"
           << "  <line x1=\"" << fmtSvgNum(cx - 4.0) << "\" y1=\"" << fmtSvgNum(cy - 3.5) << "\" x2=\"" << fmtSvgNum(cx - 4.0) << "\" y2=\"" << fmtSvgNum(cy + 3.5) << "\" stroke=\"" << stroke << "\" stroke-width=\"2.5\"/>\n"
           << "  <line x1=\"" << fmtSvgNum(cx - 4.0) << "\" y1=\"" << fmtSvgNum(cy + 6.0) << "\" x2=\"" << fmtSvgNum(cx - 4.0) << "\" y2=\"" << fmtSvgNum(cy + 13.0) << "\" stroke=\"" << stroke << "\" stroke-width=\"2.5\"/>\n"
           << "  <polyline points=\"" << fmtSvgNum(cx - 4.0) << "," << fmtSvgNum(cy - 10.0) << " " << fmtSvgNum(cx + 14.0) << "," << fmtSvgNum(cy - 10.0) << " " << fmtSvgNum(cx + 14.0) << "," << fmtSvgNum(cy - 30.0) << "\" fill=\"none\" stroke=\"" << stroke << "\" stroke-width=\"2.2\"/>\n"
           << "  <polyline points=\"" << fmtSvgNum(cx - 4.0) << "," << fmtSvgNum(cy + 10.0) << " " << fmtSvgNum(cx + 14.0) << "," << fmtSvgNum(cy + 10.0) << " " << fmtSvgNum(cx + 14.0) << "," << fmtSvgNum(cy + 30.0) << "\" fill=\"none\" stroke=\"" << stroke << "\" stroke-width=\"2.2\"/>\n"
           << "  <polyline points=\"" << fmtSvgNum(cx - 4.0) << "," << fmtSvgNum(cy) << " " << fmtSvgNum(cx + 14.0) << "," << fmtSvgNum(cy) << " " << fmtSvgNum(cx + 14.0) << "," << fmtSvgNum(cy + 10.0) << "\" fill=\"none\" stroke=\"" << stroke << "\" stroke-width=\"1.8\"/>\n";
        if (isP) {
            os << "  <polygon points=\"" << fmtSvgNum(cx + 4.5) << "," << fmtSvgNum(cy) << " " << fmtSvgNum(cx - 2.5) << "," << fmtSvgNum(cy - 4.0) << " " << fmtSvgNum(cx - 2.5) << "," << fmtSvgNum(cy + 4.0) << "\" fill=\"" << mosCol << "\"/>\n";
        } else {
            os << "  <polygon points=\"" << fmtSvgNum(cx - 3.5) << "," << fmtSvgNum(cy) << " " << fmtSvgNum(cx + 3.5) << "," << fmtSvgNum(cy - 4.0) << " " << fmtSvgNum(cx + 3.5) << "," << fmtSvgNum(cy + 4.0) << "\" fill=\"" << mosCol << "\"/>\n";
        }
    } else if (k == "TRAFO") {
        os << "  <rect x=\"" << fmtSvgNum(cx - 22.0) << "\" y=\"" << fmtSvgNum(cy - 22.0) << "\" width=\"44\" height=\"44\" rx=\"4\" fill=\"#132235\" stroke=\"#F59E0B\" stroke-width=\"2\"/>\n"
           << "  <line x1=\"" << fmtSvgNum(cx - 3.0) << "\" y1=\"" << fmtSvgNum(cy - 16.0) << "\" x2=\"" << fmtSvgNum(cx - 3.0) << "\" y2=\"" << fmtSvgNum(cy + 16.0) << "\" stroke=\"#94A3B8\" stroke-width=\"2\"/>\n"
           << "  <line x1=\"" << fmtSvgNum(cx + 3.0) << "\" y1=\"" << fmtSvgNum(cy - 16.0) << "\" x2=\"" << fmtSvgNum(cx + 3.0) << "\" y2=\"" << fmtSvgNum(cy + 16.0) << "\" stroke=\"#94A3B8\" stroke-width=\"2\"/>\n"
           << "  <line x1=\"" << fmtSvgNum(cx - 36.0) << "\" y1=\"" << fmtSvgNum(cy - 14.0) << "\" x2=\"" << fmtSvgNum(cx - 22.0) << "\" y2=\"" << fmtSvgNum(cy - 14.0) << "\" stroke=\"" << stroke << "\" stroke-width=\"2.2\"/>\n"
           << "  <line x1=\"" << fmtSvgNum(cx - 36.0) << "\" y1=\"" << fmtSvgNum(cy + 14.0) << "\" x2=\"" << fmtSvgNum(cx - 22.0) << "\" y2=\"" << fmtSvgNum(cy + 14.0) << "\" stroke=\"" << stroke << "\" stroke-width=\"2.2\"/>\n"
           << "  <line x1=\"" << fmtSvgNum(cx + 22.0) << "\" y1=\"" << fmtSvgNum(cy - 14.0) << "\" x2=\"" << fmtSvgNum(cx + 36.0) << "\" y2=\"" << fmtSvgNum(cy - 14.0) << "\" stroke=\"" << stroke << "\" stroke-width=\"2.2\"/>\n"
           << "  <line x1=\"" << fmtSvgNum(cx + 22.0) << "\" y1=\"" << fmtSvgNum(cy + 14.0) << "\" x2=\"" << fmtSvgNum(cx + 36.0) << "\" y2=\"" << fmtSvgNum(cy + 14.0) << "\" stroke=\"" << stroke << "\" stroke-width=\"2.2\"/>\n";
    } else if (k == "VCVS" || k == "VCCS" || k == "CCVS" || k == "CCCS") {
        os << "  <polygon points=\"" << fmtSvgNum(cx) << "," << fmtSvgNum(cy - 22.0) << " " << fmtSvgNum(cx + 22.0) << "," << fmtSvgNum(cy)
           << " " << fmtSvgNum(cx) << "," << fmtSvgNum(cy + 22.0) << " " << fmtSvgNum(cx - 22.0) << "," << fmtSvgNum(cy)
           << "\" fill=\"#132235\" stroke=\"#38BDF8\" stroke-width=\"2.2\"/>\n"
           << "  <text x=\"" << fmtSvgNum(cx) << "\" y=\"" << fmtSvgNum(cy + 3.5) << "\" fill=\"#E2E8F0\" font-size=\"8.5\" font-weight=\"700\" text-anchor=\"middle\">" << xmlEscape(k) << "</text>\n"
           << "  <line x1=\"" << fmtSvgNum(cx - 36.0) << "\" y1=\"" << fmtSvgNum(cy - 14.0) << "\" x2=\"" << fmtSvgNum(cx - 12.0) << "\" y2=\"" << fmtSvgNum(cy - 14.0) << "\" stroke=\"" << stroke << "\" stroke-width=\"2\"/>\n"
           << "  <line x1=\"" << fmtSvgNum(cx - 36.0) << "\" y1=\"" << fmtSvgNum(cy + 14.0) << "\" x2=\"" << fmtSvgNum(cx - 12.0) << "\" y2=\"" << fmtSvgNum(cy + 14.0) << "\" stroke=\"" << stroke << "\" stroke-width=\"2\"/>\n"
           << "  <line x1=\"" << fmtSvgNum(cx + 12.0) << "\" y1=\"" << fmtSvgNum(cy - 14.0) << "\" x2=\"" << fmtSvgNum(cx + 36.0) << "\" y2=\"" << fmtSvgNum(cy - 14.0) << "\" stroke=\"" << stroke << "\" stroke-width=\"2\"/>\n"
           << "  <line x1=\"" << fmtSvgNum(cx + 12.0) << "\" y1=\"" << fmtSvgNum(cy + 14.0) << "\" x2=\"" << fmtSvgNum(cx + 36.0) << "\" y2=\"" << fmtSvgNum(cy + 14.0) << "\" stroke=\"" << stroke << "\" stroke-width=\"2\"/>\n";
    } else if (k == "PV_PANEL") {
        os << "  <circle cx=\"" << fmtSvgNum(cx) << "\" cy=\"" << fmtSvgNum(cy) << "\" r=\"20\" fill=\"#132235\" stroke=\"#F59E0B\" stroke-width=\"2.2\"/>\n"
           << "  <line x1=\"" << fmtSvgNum(cx) << "\" y1=\"" << fmtSvgNum(cy - 30.0) << "\" x2=\"" << fmtSvgNum(cx) << "\" y2=\"" << fmtSvgNum(cy - 20.0) << "\" stroke=\"" << stroke << "\" stroke-width=\"2.2\"/>\n"
           << "  <line x1=\"" << fmtSvgNum(cx) << "\" y1=\"" << fmtSvgNum(cy + 20.0) << "\" x2=\"" << fmtSvgNum(cx) << "\" y2=\"" << fmtSvgNum(cy + 30.0) << "\" stroke=\"" << stroke << "\" stroke-width=\"2.2\"/>\n"
           << "  <text x=\"" << fmtSvgNum(cx) << "\" y=\"" << fmtSvgNum(cy + 4.0) << "\" fill=\"#FDE047\" font-size=\"11\" font-weight=\"700\" text-anchor=\"middle\">PV</text>\n";
    } else if (k == "SCR") {
        os << "  <circle cx=\"" << fmtSvgNum(cx + 3.0) << "\" cy=\"" << fmtSvgNum(cy) << "\" r=\"20\" fill=\"#132235\" stroke=\"#FB7185\" stroke-width=\"2\"/>\n"
           << "  <polygon points=\"" << fmtSvgNum(cx - 6.0) << "," << fmtSvgNum(cy - 10.0) << " " << fmtSvgNum(cx + 14.0) << "," << fmtSvgNum(cy - 10.0) << " " << fmtSvgNum(cx + 4.0) << "," << fmtSvgNum(cy + 8.0) << "\" fill=\"#1E293B\" stroke=\"#FB7185\" stroke-width=\"2\"/>\n"
           << "  <line x1=\"" << fmtSvgNum(cx - 6.0) << "\" y1=\"" << fmtSvgNum(cy + 8.0) << "\" x2=\"" << fmtSvgNum(cx + 14.0) << "\" y2=\"" << fmtSvgNum(cy + 8.0) << "\" stroke=\"#FB7185\" stroke-width=\"2.4\"/>\n"
           << "  <line x1=\"" << fmtSvgNum(cx + 14.0) << "\" y1=\"" << fmtSvgNum(cy - 30.0) << "\" x2=\"" << fmtSvgNum(cx + 14.0) << "\" y2=\"" << fmtSvgNum(cy - 10.0) << "\" stroke=\"" << stroke << "\" stroke-width=\"2.2\"/>\n"
           << "  <line x1=\"" << fmtSvgNum(cx - 30.0) << "\" y1=\"" << fmtSvgNum(cy) << "\" x2=\"" << fmtSvgNum(cx - 4.0) << "\" y2=\"" << fmtSvgNum(cy + 8.0) << "\" stroke=\"" << stroke << "\" stroke-width=\"2.2\"/>\n"
           << "  <line x1=\"" << fmtSvgNum(cx + 14.0) << "\" y1=\"" << fmtSvgNum(cy + 8.0) << "\" x2=\"" << fmtSvgNum(cx + 14.0) << "\" y2=\"" << fmtSvgNum(cy + 30.0) << "\" stroke=\"" << stroke << "\" stroke-width=\"2.2\"/>\n";
    } else if (k == "OPAMP") {
        os << "  <line x1=\"" << fmtSvgNum(cx - 38.0) << "\" y1=\"" << fmtSvgNum(cy - 14.0) << "\" x2=\"" << fmtSvgNum(cx - 24.0) << "\" y2=\"" << fmtSvgNum(cy - 14.0) << "\" stroke=\"" << stroke << "\" stroke-width=\"2.2\"/>\n"
           << "  <line x1=\"" << fmtSvgNum(cx - 38.0) << "\" y1=\"" << fmtSvgNum(cy + 14.0) << "\" x2=\"" << fmtSvgNum(cx - 24.0) << "\" y2=\"" << fmtSvgNum(cy + 14.0) << "\" stroke=\"" << stroke << "\" stroke-width=\"2.2\"/>\n"
           << "  <line x1=\"" << fmtSvgNum(cx + 26.0) << "\" y1=\"" << fmtSvgNum(cy) << "\" x2=\"" << fmtSvgNum(cx + 38.0) << "\" y2=\"" << fmtSvgNum(cy) << "\" stroke=\"" << stroke << "\" stroke-width=\"2.2\"/>\n"
           << "  <line x1=\"" << fmtSvgNum(cx) << "\" y1=\"" << fmtSvgNum(cy - 36.0) << "\" x2=\"" << fmtSvgNum(cx) << "\" y2=\"" << fmtSvgNum(cy - 14.0) << "\" stroke=\"#F59E0B\" stroke-width=\"2\"/>\n"
           << "  <line x1=\"" << fmtSvgNum(cx) << "\" y1=\"" << fmtSvgNum(cy + 14.0) << "\" x2=\"" << fmtSvgNum(cx) << "\" y2=\"" << fmtSvgNum(cy + 36.0) << "\" stroke=\"#94A3B8\" stroke-width=\"2\"/>\n"
           << "  <polygon points=\"" << fmtSvgNum(cx - 24.0) << "," << fmtSvgNum(cy - 26.0) << " " << fmtSvgNum(cx + 26.0) << "," << fmtSvgNum(cy) << " " << fmtSvgNum(cx - 24.0) << "," << fmtSvgNum(cy + 26.0)
           << "\" fill=\"#132235\" stroke=\"#38BDF8\" stroke-width=\"2.4\" stroke-linejoin=\"round\"/>\n"
           << "  <text x=\"" << fmtSvgNum(cx - 17.0) << "\" y=\"" << fmtSvgNum(cy - 10.0) << "\" fill=\"#34D399\" font-size=\"13\" font-weight=\"700\">+</text>\n"
           << "  <text x=\"" << fmtSvgNum(cx - 16.0) << "\" y=\"" << fmtSvgNum(cy + 18.0) << "\" fill=\"#FB7185\" font-size=\"14\" font-weight=\"700\">-</text>\n";
    } else if (k == "NE555" || k == "LM3914" || k == "ANALOG_SWITCH") {
        os << "  <line x1=\"" << fmtSvgNum(cx - 42.0) << "\" y1=\"" << fmtSvgNum(cy - 14.0) << "\" x2=\"" << fmtSvgNum(cx - 28.0) << "\" y2=\"" << fmtSvgNum(cy - 14.0) << "\" stroke=\"" << stroke << "\" stroke-width=\"2\"/>\n"
           << "  <line x1=\"" << fmtSvgNum(cx - 42.0) << "\" y1=\"" << fmtSvgNum(cy + 14.0) << "\" x2=\"" << fmtSvgNum(cx - 28.0) << "\" y2=\"" << fmtSvgNum(cy + 14.0) << "\" stroke=\"" << stroke << "\" stroke-width=\"2\"/>\n"
           << "  <line x1=\"" << fmtSvgNum(cx + 28.0) << "\" y1=\"" << fmtSvgNum(cy) << "\" x2=\"" << fmtSvgNum(cx + 42.0) << "\" y2=\"" << fmtSvgNum(cy) << "\" stroke=\"" << stroke << "\" stroke-width=\"2\"/>\n"
           << "  <line x1=\"" << fmtSvgNum(cx) << "\" y1=\"" << fmtSvgNum(cy - 38.0) << "\" x2=\"" << fmtSvgNum(cx) << "\" y2=\"" << fmtSvgNum(cy - 26.0) << "\" stroke=\"#F59E0B\" stroke-width=\"2\"/>\n"
           << "  <line x1=\"" << fmtSvgNum(cx) << "\" y1=\"" << fmtSvgNum(cy + 26.0) << "\" x2=\"" << fmtSvgNum(cx) << "\" y2=\"" << fmtSvgNum(cy + 38.0) << "\" stroke=\"#94A3B8\" stroke-width=\"2\"/>\n"
           << "  <rect x=\"" << fmtSvgNum(cx - 28.0) << "\" y=\"" << fmtSvgNum(cy - 26.0) << "\" width=\"56\" height=\"52\" rx=\"4\" fill=\"#162436\" stroke=\"#38BDF8\" stroke-width=\"2.2\"/>\n"
           << "  <path d=\"M " << fmtSvgNum(cx - 6.0) << " " << fmtSvgNum(cy - 26.0) << " A 6 6 0 0 0 " << fmtSvgNum(cx + 6.0) << " " << fmtSvgNum(cy - 26.0) << "\" fill=\"none\" stroke=\"#38BDF8\" stroke-width=\"1.6\"/>\n"
           << "  <text x=\"" << fmtSvgNum(cx) << "\" y=\"" << fmtSvgNum(cy + 3.0) << "\" fill=\"#E2E8F0\" font-size=\"8\" font-weight=\"700\" text-anchor=\"middle\">" << (k=="ANALOG_SWITCH" ? "SW" : xmlEscape(k)) << "</text>\n";
        const auto& pL1 = dev.pins[0].name;
        const auto& pL2 = dev.pins[1].name;
        const auto& pR = dev.pins[2].name;
        for (int i=3; i<5; ++i)
            os << "  <text x=\"" << fmtSvgNum(cx+13.) << "\" y=\"" << fmtSvgNum(cy+(i==3 ? -16. : 21.))
               << "\" text-anchor=\"middle\" font-size=\"6\" fill=\"#bed5e4\">" << dev.pins[i].name << "</text>\n";
        os << "  <text x=\"" << fmtSvgNum(cx - 24.0) << "\" y=\"" << fmtSvgNum(cy - 11.0) << "\" fill=\"#94A3B8\" font-size=\"7.5\">" << pL1 << "</text>\n"
           << "  <text x=\"" << fmtSvgNum(cx - 24.0) << "\" y=\"" << fmtSvgNum(cy + 17.0) << "\" fill=\"#94A3B8\" font-size=\"7.5\">" << pL2 << "</text>\n"
           << "  <text x=\"" << fmtSvgNum(cx + 24.0) << "\" y=\"" << fmtSvgNum(cy + 3.0) << "\" fill=\"#94A3B8\" font-size=\"7.5\" text-anchor=\"end\">" << pR << "</text>\n";
    } else if (k == "GATE") {
        for (double sign : {-1.,1.})
            os << "  <line x1=\"" << fmtSvgNum(cx) << "\" y1=\"" << fmtSvgNum(cy+18.*sign)
               << "\" x2=\"" << fmtSvgNum(cx) << "\" y2=\"" << fmtSvgNum(cy+34.*sign)
               << "\" stroke=\"" << stroke << "\" stroke-width=\"2\"/>\n";
        const std::string gt = toUpperAscii(dev.subtype);
        const bool inverted = (gt == "NAND" || gt == "NOR" || gt == "XNOR" || gt == "NOT");
        os << "  <line x1=\"" << fmtSvgNum(cx - 36.0) << "\" y1=\"" << fmtSvgNum(cy - 12.0) << "\" x2=\"" << fmtSvgNum(cx - 20.0) << "\" y2=\"" << fmtSvgNum(cy - 12.0) << "\" stroke=\"" << stroke << "\" stroke-width=\"2.2\"/>\n"
           << "  <line x1=\"" << fmtSvgNum(cx - 36.0) << "\" y1=\"" << fmtSvgNum(cy + 12.0) << "\" x2=\"" << fmtSvgNum(cx - 20.0) << "\" y2=\"" << fmtSvgNum(cy + 12.0) << "\" stroke=\"" << stroke << "\" stroke-width=\"2.2\"/>\n"
           << "  <line x1=\"" << fmtSvgNum(cx + (inverted ? 24.0 : 18.0)) << "\" y1=\"" << fmtSvgNum(cy) << "\" x2=\"" << fmtSvgNum(cx + 36.0) << "\" y2=\"" << fmtSvgNum(cy) << "\" stroke=\"" << stroke << "\" stroke-width=\"2.2\"/>\n"
           << "  <path d=\"M " << fmtSvgNum(cx - 20.0) << " " << fmtSvgNum(cy - 18.0)
           << " L " << fmtSvgNum(cx) << " " << fmtSvgNum(cy - 18.0)
           << " A 18 18 0 0 1 " << fmtSvgNum(cx) << " " << fmtSvgNum(cy + 18.0)
           << " L " << fmtSvgNum(cx - 20.0) << " " << fmtSvgNum(cy + 18.0)
           << " Z\" fill=\"#132235\" stroke=\"#34D399\" stroke-width=\"2.2\"/>\n";
        if (inverted) {
            os << "  <circle cx=\"" << fmtSvgNum(cx + 21.0) << "\" cy=\"" << fmtSvgNum(cy) << "\" r=\"3.5\" fill=\"#0D1520\" stroke=\"#34D399\" stroke-width=\"2\"/>\n";
        }
        os << "  <text x=\"" << fmtSvgNum(cx - 3.0) << "\" y=\"" << fmtSvgNum(cy + 3.5) << "\" fill=\"#E2E8F0\" font-size=\"9\" font-weight=\"700\" text-anchor=\"middle\">"
           << xmlEscape(gt.empty() ? "AND" : gt) << "</text>\n";
    } else {
        os << "  <line x1=\"" << fmtSvgNum(cx - 32.0) << "\" y1=\"" << fmtSvgNum(cy) << "\" x2=\"" << fmtSvgNum(cx - 18.0) << "\" y2=\"" << fmtSvgNum(cy) << "\" stroke=\"" << stroke << "\" stroke-width=\"2.2\"/>\n"
           << "  <line x1=\"" << fmtSvgNum(cx + 18.0) << "\" y1=\"" << fmtSvgNum(cy) << "\" x2=\"" << fmtSvgNum(cx + 32.0) << "\" y2=\"" << fmtSvgNum(cy) << "\" stroke=\"" << stroke << "\" stroke-width=\"2.2\"/>\n"
           << "  <rect x=\"" << fmtSvgNum(cx - 18.0) << "\" y=\"" << fmtSvgNum(cy - 10.0) << "\" width=\"36\" height=\"20\" rx=\"3\" fill=\"#132235\" stroke=\"" << stroke << "\" stroke-width=\"2.2\"/>\n";
    }

    // Reference & value silkscreen
    double refX = cx, refY = cy - 26.0, valX = cx, valY = cy + 32.0;
    const char* anchor = "middle";
    if (dev.isSource) {
        refX = cx + 26.0; refY = cy - 4.0;
        valX = cx + 26.0; valY = cy + 12.0;
        anchor = "start";
    } else if (k == "BJT_NPN" || k == "BJT_PNP" || k == "NMOS" || k == "PMOS" ||
               k == "IGBT" || k == "JFET" || k == "TRIAC" || k == "SCR" || k == "REGULATOR") {
        refX = cx + 28.0; refY = cy - 4.0;
        valX = cx + 28.0; valY = cy + 12.0;
        anchor = "start";
    } else if (k == "OPAMP") {
        refX = cx + 16.0; refY = cy - 24.0;
        valX = cx + 16.0; valY = cy + 32.0;
        anchor = "start";
    } else if (k == "NE555" || k == "LM3914" || k == "ANALOG_SWITCH") {
        refX = cx + 14.0; refY = cy - 32.0;
        valX = cx + 14.0; valY = cy + 40.0;
        anchor = "start";
    } else if (k == "GATE") {
        refX = cx + 14.; refY = cy - 24.; valX = cx + 14.; valY=cy + 30.; anchor="start";
    } else if (k == "POT") {
        refX = cx; refY = cy - 22.0;
        valX = cx; valY = cy - 36.0;
    } else if (k == "LED" || k == "LDR") {
        refX = cx; refY = cy - 30.0;
        valX = cx; valY = cy + 30.0;
    }

    os << "  <text x=\"" << fmtSvgNum(refX) << "\" y=\"" << fmtSvgNum(refY)
       << "\" fill=\"#F8FAFC\" font-size=\"12\" font-weight=\"700\" text-anchor=\"" << anchor << "\">"
       << xmlEscape(dev.ref) << "</text>\n";
    os << "  <text x=\"" << fmtSvgNum(valX) << "\" y=\"" << fmtSvgNum(valY)
       << "\" fill=\"#94A3B8\" font-size=\"10.5\" text-anchor=\"" << anchor << "\">"
       << xmlEscape(dev.value) << "</text>\n";

    // Visual fault overlay: bold red X + flame/hazard icon + fault badge pill
    if (faulted) {
        os << "  <g class=\"fault-overlay\">\n"
           << "    <line x1=\"" << fmtSvgNum(cx - 18.0) << "\" y1=\"" << fmtSvgNum(cy - 16.0)
           << "\" x2=\"" << fmtSvgNum(cx + 18.0) << "\" y2=\"" << fmtSvgNum(cy + 16.0)
           << "\" stroke=\"#EF4444\" stroke-width=\"3.2\" stroke-linecap=\"round\"/>\n"
           << "    <line x1=\"" << fmtSvgNum(cx + 18.0) << "\" y1=\"" << fmtSvgNum(cy - 16.0)
           << "\" x2=\"" << fmtSvgNum(cx - 18.0) << "\" y2=\"" << fmtSvgNum(cy + 16.0)
           << "\" stroke=\"#EF4444\" stroke-width=\"3.2\" stroke-linecap=\"round\"/>\n"
           // Stylized flame badge at top-right corner of component
           << "    <path d=\"M " << fmtSvgNum(cx + 34.0) << " " << fmtSvgNum(cy - 18.0)
           << " C " << fmtSvgNum(cx + 30.0) << " " << fmtSvgNum(cy - 24.0) << " "
           << fmtSvgNum(cx + 34.0) << " " << fmtSvgNum(cy - 31.0) << " "
           << fmtSvgNum(cx + 37.0) << " " << fmtSvgNum(cy - 34.0)
           << " C " << fmtSvgNum(cx + 38.0) << " " << fmtSvgNum(cy - 29.0) << " "
           << fmtSvgNum(cx + 42.0) << " " << fmtSvgNum(cy - 28.0) << " "
           << fmtSvgNum(cx + 41.0) << " " << fmtSvgNum(cy - 21.0)
           << " C " << fmtSvgNum(cx + 40.0) << " " << fmtSvgNum(cy - 17.0) << " "
           << fmtSvgNum(cx + 36.0) << " " << fmtSvgNum(cy - 16.0) << " "
           << fmtSvgNum(cx + 34.0) << " " << fmtSvgNum(cy - 18.0) << " Z\" fill=\"#FF6B35\" stroke=\"#FDE047\" stroke-width=\"1\"/>\n"
           << "    <rect x=\"" << fmtSvgNum(cx - 40.0) << "\" y=\"" << fmtSvgNum(cy + 36.0)
           << "\" width=\"80\" height=\"16\" rx=\"8\" fill=\"#991B1B\" stroke=\"#EF4444\" stroke-width=\"1\"/>\n"
           << "    <text x=\"" << fmtSvgNum(cx) << "\" y=\"" << fmtSvgNum(cy + 47.0)
           << "\" fill=\"#FEE2E2\" font-size=\"8.5\" font-weight=\"700\" text-anchor=\"middle\">FAULT: "
           << xmlEscape(dev.failure) << "</text>\n"
           << "  </g>\n";
    }

    os << "</g>\n";
}

} // namespace

// ============================================================================
// Public API 1: Real KiCad 10 S-Expression (.kicad_sch) Exporter
// ============================================================================

std::string exportBenchKiCadSchematic(const lab::LabBenchState& st,
                                      const std::string& title) {
    return exportBenchKiCadSchematicWithFootprints(st, title, {});
}

std::string exportBenchKiCadSchematicWithFootprints(
    const lab::LabBenchState& st, const std::string& title,
    const std::map<std::string, std::string>& footprints) {
    const ResolvedBench rb = resolveBench(st, footprints);
    UuidGen ug;
    const std::string rootUuid = ug.next("root_sheet");
    const std::string sheetTitle = title.empty() ? "EL-2110 Bench" : title;

    // Collect unique lib_symbols required
    std::set<std::string> neededLibs;
    for (const auto& src : rb.sources) neededLibs.insert(src.libId);
    for (const auto& cmp : rb.comps) neededLibs.insert(cmp.libId);

    std::map<std::string, KiCadSymbolSpec> libSpecs;
    for (const auto& lid : neededLibs) {
        libSpecs.emplace(lid, buildSymbolSpec(lid));
    }

    // Compute deterministic, zero-overlap grid coordinates (exact 2.54 mm grid)
    struct PlacedKiCadDev {
        const ResolvedDevice* dev = nullptr;
        double sx = 0.0;
        double sy = 0.0;
    };
    std::vector<PlacedKiCadDev> placed;
    placed.reserve(rb.sources.size() + rb.comps.size());

    const bool hasSources = !rb.sources.empty();
    const double srcX = 43.18;       // 17 * 2.54
    const double srcStartY = 48.26;  // 19 * 2.54
    const double srcPitchY = 45.72;  // 18 * 2.54

    double maxX = 120.0;
    double maxY = 100.0;

    for (std::size_t i = 0; i < rb.sources.size(); ++i) {
        double sy = srcStartY + static_cast<double>(i) * srcPitchY;
        placed.push_back({&rb.sources[i], srcX, sy});
        maxX = std::max(maxX, srcX + 35.56);
        maxY = std::max(maxY, sy + 25.40);
    }

    const std::size_t nComps = rb.comps.size();
    const std::size_t cols = (nComps <= 3) ? std::max<std::size_t>(1, nComps)
                           : (nComps <= 6) ? 3
                           : (nComps <= 12) ? 4 : 5;
    const double compStartX = hasSources ? 104.14 : 53.34; // 41*2.54 or 21*2.54
    const double compStartY = 45.72;                       // 18*2.54
    const double compPitchX = 66.04;                       // 26*2.54
    const double compPitchY = 45.72;                       // 18*2.54

    for (std::size_t i = 0; i < nComps; ++i) {
        const std::size_t r = i / cols;
        const std::size_t c = i % cols;
        double sx = compStartX + static_cast<double>(c) * compPitchX;
        double sy = compStartY + static_cast<double>(r) * compPitchY;
        placed.push_back({&rb.comps[i], sx, sy});
        maxX = std::max(maxX, sx + 35.56);
        maxY = std::max(maxY, sy + 27.94);
    }

    // Select KiCad paper size so all symbols + wires + labels stay cleanly inside drawing borders
    const char* paper = "A4";
    if (maxX > 265.0 || maxY > 170.0) paper = "A3";
    if (maxX > 390.0 || maxY > 260.0) paper = "A2";
    if (maxX > 560.0 || maxY > 380.0) paper = "A1";

    // Build wire, no_connect, label, and power symbol bodies
    std::ostringstream wiresSs;
    std::ostringstream noConnSs;
    std::ostringstream labelsSs;
    std::ostringstream symbolsSs;

    auto emitWire = [&](double x1, double y1, double x2, double y2) {
        if (std::fabs(x1 - x2) < 1e-6 && std::fabs(y1 - y2) < 1e-6) return;
        wiresSs << "\t(wire\n"
                << "\t\t(pts (xy " << fmtCoord(x1) << " " << fmtCoord(y1)
                << ") (xy " << fmtCoord(x2) << " " << fmtCoord(y2) << "))\n"
                << "\t\t(stroke (width 0) (type default))\n"
                << "\t\t(uuid \"" << ug.next("wire") << "\")\n"
                << "\t)\n";
    };

    auto emitNoConnect = [&](double x, double y) {
        noConnSs << "\t(no_connect\n"
                 << "\t\t(at " << fmtCoord(x) << " " << fmtCoord(y) << ")\n"
                 << "\t\t(uuid \"" << ug.next("nc") << "\")\n"
                 << "\t)\n";
    };

    auto emitLabel = [&](const std::string& netName, double x, double y, const char* hJustify) {
        labelsSs << "\t(label \"" << sexpEscape(netName) << "\"\n"
                 << "\t\t(at " << fmtCoord(x) << " " << fmtCoord(y) << " 0)\n"
                 << "\t\t(effects\n"
                 << "\t\t\t(font (size 1.27 1.27))\n"
                 << "\t\t\t(justify " << hJustify << " bottom)\n"
                 << "\t\t)\n"
                 << "\t\t(uuid \"" << ug.next("lbl") << "\")\n"
                 << "\t)\n";
    };

    int pwrIndex = 0;
    auto emitPowerGndInstance = [&](double x, double y) {
        ++pwrIndex;
        char refBuf[24];
        std::snprintf(refBuf, sizeof(refBuf), "#PWR%03d", pwrIndex);
        symbolsSs << "\t(symbol\n"
                  << "\t\t(lib_id \"power:GND\")\n"
                  << "\t\t(at " << fmtCoord(x) << " " << fmtCoord(y) << " 0)\n"
                  << "\t\t(unit 1)\n"
                  << "\t\t(exclude_from_sim no)\n"
                  << "\t\t(in_bom yes)\n"
                  << "\t\t(on_board yes)\n"
                  << "\t\t(dnp no)\n"
                  << "\t\t(uuid \"" << ug.next("gnd") << "\")\n"
                  << "\t\t(property \"Reference\" \"" << refBuf << "\" (at " << fmtCoord(x) << " " << fmtCoord(y + 6.35) << " 0) (hide yes) (effects (font (size 1.27 1.27))))\n"
                  << "\t\t(property \"Value\" \"GND\" (at " << fmtCoord(x) << " " << fmtCoord(y + 3.81) << " 0) (effects (font (size 1.27 1.27))))\n"
                  << "\t\t(property \"Footprint\" \"\" (at " << fmtCoord(x) << " " << fmtCoord(y) << " 0) (hide yes) (effects (font (size 1.27 1.27))))\n"
                  << "\t\t(property \"Datasheet\" \"\" (at " << fmtCoord(x) << " " << fmtCoord(y) << " 0) (hide yes) (effects (font (size 1.27 1.27))))\n"
                  << "\t\t(property \"Description\" \"Ground\" (at " << fmtCoord(x) << " " << fmtCoord(y) << " 0) (hide yes) (effects (font (size 1.27 1.27))))\n"
                  << "\t\t(pin \"1\" (uuid \"" << ug.next("gnd_pin") << "\"))\n"
                  << "\t\t(instances\n"
                  << "\t\t\t(project \"\"\n"
                  << "\t\t\t\t(path \"/" << rootUuid << "\"\n"
                  << "\t\t\t\t\t(reference \"" << refBuf << "\")\n"
                  << "\t\t\t\t\t(unit 1)\n"
                  << "\t\t\t\t)\n"
                  << "\t\t\t)\n"
                  << "\t\t)\n"
                  << "\t)\n";
    };

    auto emitPowerFlagInstance = [&](double x, double y) {
        symbolsSs << "\t(symbol\n"
                  << "\t\t(lib_id \"power:PWR_FLAG\")\n"
                  << "\t\t(at " << fmtCoord(x) << " " << fmtCoord(y) << " 0)\n"
                  << "\t\t(unit 1)\n"
                  << "\t\t(exclude_from_sim no)\n"
                  << "\t\t(in_bom yes)\n"
                  << "\t\t(on_board yes)\n"
                  << "\t\t(dnp no)\n"
                  << "\t\t(uuid \"" << ug.next("pwrflg") << "\")\n"
                  << "\t\t(property \"Reference\" \"#FLG01\" (at " << fmtCoord(x) << " " << fmtCoord(y - 1.905) << " 0) (hide yes) (effects (font (size 1.27 1.27))))\n"
                  << "\t\t(property \"Value\" \"PWR_FLAG\" (at " << fmtCoord(x) << " " << fmtCoord(y - 3.81) << " 0) (effects (font (size 1.27 1.27))))\n"
                  << "\t\t(property \"Footprint\" \"\" (at " << fmtCoord(x) << " " << fmtCoord(y) << " 0) (hide yes) (effects (font (size 1.27 1.27))))\n"
                  << "\t\t(property \"Datasheet\" \"\" (at " << fmtCoord(x) << " " << fmtCoord(y) << " 0) (hide yes) (effects (font (size 1.27 1.27))))\n"
                  << "\t\t(property \"Description\" \"Power flag\" (at " << fmtCoord(x) << " " << fmtCoord(y) << " 0) (hide yes) (effects (font (size 1.27 1.27))))\n"
                  << "\t\t(pin \"1\" (uuid \"" << ug.next("pwrflg_pin") << "\"))\n"
                  << "\t\t(instances\n"
                  << "\t\t\t(project \"\"\n"
                  << "\t\t\t\t(path \"/" << rootUuid << "\"\n"
                  << "\t\t\t\t\t(reference \"#FLG01\")\n"
                  << "\t\t\t\t\t(unit 1)\n"
                  << "\t\t\t\t)\n"
                  << "\t\t\t)\n"
                  << "\t\t)\n"
                  << "\t)\n";
    };

    bool anyPowerGndPlaced = false;

    for (const auto& pd : placed) {
        const ResolvedDevice& dev = *pd.dev;
        const KiCadSymbolSpec& spec = libSpecs.at(dev.libId);
        const double sx = pd.sx;
        const double sy = pd.sy;

        // Emit symbol instance
        symbolsSs << "\t(symbol\n"
                  << "\t\t(lib_id \"" << sexpEscape(dev.libId) << "\")\n"
                  << "\t\t(at " << fmtCoord(sx) << " " << fmtCoord(sy) << " 0)\n"
                  << "\t\t(unit 1)\n"
                  << "\t\t(exclude_from_sim no)\n"
                  << "\t\t(in_bom yes)\n"
                  << "\t\t(on_board yes)\n"
                  << "\t\t(dnp no)\n"
                  << "\t\t(uuid \"" << ug.next("sym:" + dev.ref) << "\")\n";

        auto emitInstProp = [&](const char* k, const std::string& v, double px, double py,
                                const std::string& justify, bool hide) {
            symbolsSs << "\t\t(property \"" << k << "\" \"" << sexpEscape(v) << "\"\n"
                      << "\t\t\t(at " << fmtCoord(px) << " " << fmtCoord(py) << " 0)\n";
            if (hide) symbolsSs << "\t\t\t(hide yes)\n";
            symbolsSs << "\t\t\t(effects (font (size 1.27 1.27))";
            if (!justify.empty()) symbolsSs << " (justify " << justify << ")";
            symbolsSs << ")\n\t\t)\n";
        };

        emitInstProp("Reference", dev.ref, sx + spec.propOff.refDx, sy + spec.propOff.refDy, spec.propOff.refJustify, false);
        emitInstProp("Value", dev.value, sx + spec.propOff.valDx, sy + spec.propOff.valDy, spec.propOff.valJustify, false);
        emitInstProp("Footprint", dev.footprint, sx, sy, "", true);
        emitInstProp("Datasheet", "", sx, sy, "", true);
        std::string desc = spec.description;
        if (!dev.failure.empty()) desc += " [FAULT: " + dev.failure + "]";
        emitInstProp("Description", desc, sx, sy, "", true);

        for (const auto& p : spec.pins) {
            symbolsSs << "\t\t(pin \"" << sexpEscape(p.number) << "\" (uuid \""
                      << ug.next("pin:" + dev.ref + ":" + p.number) << "\"))\n";
        }

        symbolsSs << "\t\t(instances\n"
                  << "\t\t\t(project \"\"\n"
                  << "\t\t\t\t(path \"/" << rootUuid << "\"\n"
                  << "\t\t\t\t\t(reference \"" << sexpEscape(dev.ref) << "\")\n"
                  << "\t\t\t\t\t(unit 1)\n"
                  << "\t\t\t\t)\n"
                  << "\t\t\t)\n"
                  << "\t\t)\n"
                  << "\t)\n";

        // Connect each pin cleanly on 2.54 mm orthogonal grid
        for (std::size_t pi = 0; pi < spec.pins.size(); ++pi) {
            const LibPinGeom& pg = spec.pins[pi];
            // KiCad local Y-up maps to sheet Y-down: (sx + lx, sy - ly)
            const double px = sx + pg.lx;
            const double py = sy - pg.ly;

            const auto found = std::find_if(dev.pins.begin(),dev.pins.end(),
                [&](const ResolvedPin& p) { return p.number==pg.number; });
            if (found == dev.pins.end())
                throw std::invalid_argument(dev.ref + ": pin de símbolo sin equivalente: " + pg.number);
            if (found->disconnected || found->canonNet.empty()) {
                emitNoConnect(px, py);
                continue;
            }

            const ResolvedPin& rp = *found;
            const bool isGnd = (rp.canonNet == "0");

            if (pg.angle == 0) {
                // Left-facing pin -> outward LEFT
                const double tx = px - 5.08;
                emitWire(px, py, tx, py);
                if (isGnd) {
                    emitWire(tx, py, tx, py + 5.08);
                    emitPowerGndInstance(tx, py + 5.08);
                    anyPowerGndPlaced = true;
                } else {
                    emitLabel(rp.netLabel, tx, py, "right");
                }
            } else if (pg.angle == 180) {
                // Right-facing pin -> outward RIGHT
                const double tx = px + 5.08;
                emitWire(px, py, tx, py);
                if (isGnd) {
                    emitWire(tx, py, tx, py + 5.08);
                    emitPowerGndInstance(tx, py + 5.08);
                    anyPowerGndPlaced = true;
                } else {
                    emitLabel(rp.netLabel, tx, py, "left");
                }
            } else if (pg.angle == 270) {
                // Top-facing pin -> outward UP (sheet -Y)
                const double ty = py - 5.08;
                emitWire(px, py, px, ty);
                if (isGnd) {
                    const double gx = px - 5.08;
                    emitWire(px, ty, gx, ty);
                    emitWire(gx, ty, gx, ty + 2.54);
                    emitPowerGndInstance(gx, ty + 2.54);
                    anyPowerGndPlaced = true;
                } else {
                    const double lx = px + 2.54;
                    emitWire(px, ty, lx, ty);
                    emitLabel(rp.netLabel, lx, ty, "left");
                }
            } else {
                // Bottom-facing pin (angle == 90) -> outward DOWN (sheet +Y)
                const double ty = py + 5.08;
                emitWire(px, py, px, ty);
                if (isGnd) {
                    emitPowerGndInstance(px, ty);
                    anyPowerGndPlaced = true;
                } else {
                    const double lx = px + 2.54;
                    emitWire(px, ty, lx, ty);
                    emitLabel(rp.netLabel, lx, ty, "left");
                }
            }
        }
    }

    // Attach a clean PWR_FLAG to GND in bottom-left margin whenever power:GND is used
    // so KiCad 10 ERC recognizes GND as driven with zero power_pin_not_driven errors.
    if (anyPowerGndPlaced) {
        const double fx = 30.48;
        const double fy = 27.94;
        emitWire(fx, fy, fx, fy + 2.54);
        emitPowerFlagInstance(fx, fy);
        emitPowerGndInstance(fx, fy + 2.54);
    }

    // Assemble complete KiCad 10 .kicad_sch document
    std::ostringstream out;
    out << "(kicad_sch\n"
        << "\t(version 20250114)\n"
        << "\t(generator \"tec_el2110_lab\")\n"
        << "\t(generator_version \"10.0\")\n"
        << "\t(uuid \"" << rootUuid << "\")\n"
        << "\t(paper \"" << paper << "\")\n"
        << "\t(title_block\n"
        << "\t\t(title \"" << sexpEscape(sheetTitle) << "\")\n"
        << "\t\t(date \"2026-12-12\")\n"
        << "\t\t(rev \"1.0\")\n"
        << "\t\t(company \"EL-2110 Electronics Lab\")\n"
        << "\t)\n"
        << "\t(lib_symbols\n";

    for (const auto& [lid, spec] : libSpecs) {
        emitLibSymbol(out, spec);
    }
    if (anyPowerGndPlaced) {
        emitPowerGndLibSymbol(out);
        emitPowerFlagLibSymbol(out);
    }
    out << "\t)\n";

    if (placed.empty()) {
        out << "\t(text \"Empty bench - no components placed\"\n"
            << "\t\t(exclude_from_sim no)\n"
            << "\t\t(at 101.6 88.9 0)\n"
            << "\t\t(effects (font (size 2.54 2.54)))\n"
            << "\t\t(uuid \"" << ug.next("empty_note") << "\")\n"
            << "\t)\n";
    } else {
        out << noConnSs.str();
        out << wiresSs.str();
        out << labelsSs.str();
        out << symbolsSs.str();
    }

    out << "\t(sheet_instances\n"
        << "\t\t(path \"/\"\n"
        << "\t\t\t(page \"1\")\n"
        << "\t\t)\n"
        << "\t)\n"
        << "\t(embedded_fonts no)\n"
        << ")\n";

    return out.str();
}

// ============================================================================
// Public API 2: Pure C++23 Live 2D SVG Schematic Renderer (960x560 viewBox)
// ============================================================================

std::string exportBenchSchematicSvg(const lab::LabBenchState& st,
                                    const lab::LabBenchOutput* out,
                                    const std::string& title,
                                    const std::string& selectedCompId,
                                    std::vector<SchematicTarget>* targets) {
    const ResolvedBench rb = resolveBench(st);
    if (targets) targets->clear();
    std::map<std::string, std::size_t> idCount;
    if (targets || !selectedCompId.empty())
        for (const auto& c : st.comps) ++idCount[c.id];
    const bool exactId = !selectedCompId.empty() && idCount.contains(selectedCompId);
    const std::string sheetTitle = title.empty() ? "EL-2110 Schematic" : title;

    // Assign colors & optional live voltages to every resolved net
    std::map<std::string, std::string> netColor;
    std::map<std::string, std::optional<double>> netVolt;
    std::size_t colorIdx = 0;
    for (const auto& [cn, net] : rb.nets) {
        if (net.isGround) {
            netColor[cn] = "#94A3B8";
            netVolt[cn] = out ? std::optional<double>(0.0) : std::nullopt;
        } else {
            netColor[cn] = netPaletteColor(colorIdx++);
            netVolt[cn] = resolveNetVoltage(net, out);
        }
    }

    // Place sources on the left and components in a clean grid
    struct PlacedSvgDev {
        const ResolvedDevice* dev = nullptr;
        double cx = 0.0;
        double cy = 0.0;
        std::vector<SvgPinPos> pins;
    };
    std::vector<PlacedSvgDev> placed;
    placed.reserve(rb.sources.size() + rb.comps.size());

    const bool hasSources = !rb.sources.empty();
    const double srcX = 96.0;
    const double srcStartY = 115.0;
    const double srcPitchY = 148.0;

    for (std::size_t i = 0; i < rb.sources.size(); ++i) {
        double cy = srcStartY + static_cast<double>(i) * srcPitchY;
        placed.push_back({&rb.sources[i], srcX, cy, computeSvgPins(rb.sources[i], srcX, cy)});
    }

    const std::size_t nComps = rb.comps.size();
    const std::size_t cols = (nComps <= 3) ? std::max<std::size_t>(1, nComps)
                           : (nComps <= 8) ? 4 : 5;
    const double compStartX = hasSources ? 295.0 : 140.0;
    const double compStartY = 120.0;
    const double compPitchX = 215.0;
    const double compPitchY = 165.0;

    for (std::size_t i = 0; i < nComps; ++i) {
        const std::size_t r = i / cols;
        const std::size_t c = i % cols;
        double cx = compStartX + static_cast<double>(c) * compPitchX;
        double cy = compStartY + static_cast<double>(r) * compPitchY;
        placed.push_back({&rb.comps[i], cx, cy, computeSvgPins(rb.comps[i], cx, cy)});
    }

    // Collect terminal stubs per non-GND net for orthogonal bus routing
    struct PinAnchor {
        double tx = 0.0;
        double ty = 0.0;
    };
    std::map<std::string, std::vector<PinAnchor>> netAnchors;

    std::ostringstream wireLayer;
    std::ostringstream badgeLayer;
    std::ostringstream symLayer;

    double minX = 1e9, minY = 1e9, maxX = -1e9, maxY = -1e9;
    auto expandBounds = [&](double x, double y) {
        minX = std::min(minX, x);
        minY = std::min(minY, y);
        maxX = std::max(maxX, x);
        maxY = std::max(maxY, y);
    };

    for (const auto& pd : placed) {
        expandBounds(pd.cx - 86.0, pd.cy - 64.0);
        expandBounds(pd.cx + 96.0, pd.cy + 68.0);
        const bool isSelected = !selectedCompId.empty() && !pd.dev->isSource &&
            (exactId ? pd.dev->origId == selectedCompId : pd.dev->ref == selectedCompId);
        drawSvgDeviceSymbol(symLayer, *pd.dev, pd.cx, pd.cy, isSelected);

        const auto& dev = *pd.dev;
        for (std::size_t pi = 0; pi < pd.pins.size() && pi < dev.pins.size(); ++pi) {
            const SvgPinPos& sp = pd.pins[pi];
            const ResolvedPin& rp = dev.pins[pi];
            symLayer << "<g data-terminal=\"" << xmlEscape(dev.ref+"."+rp.number)
                     << "\" data-role=\"" << xmlEscape(rp.name)
                     << "\" data-net=\"" << xmlEscape(rp.netLabel)
                     << "\" data-contact=\"" << (rp.disconnected ? "open" : "connected") << "\"/>\n";

            if (rp.disconnected || rp.canonNet.empty()) {
                // Draw subtle open-pin X marker
                wireLayer << "<g class=\"nc-marker\" stroke=\"#F59E0B\" stroke-width=\"1.6\">\n"
                          << "  <line x1=\"" << fmtSvgNum(sp.px - 4.0) << "\" y1=\"" << fmtSvgNum(sp.py - 4.0)
                          << "\" x2=\"" << fmtSvgNum(sp.px + 4.0) << "\" y2=\"" << fmtSvgNum(sp.py + 4.0) << "\"/>\n"
                          << "  <line x1=\"" << fmtSvgNum(sp.px + 4.0) << "\" y1=\"" << fmtSvgNum(sp.py - 4.0)
                          << "\" x2=\"" << fmtSvgNum(sp.px - 4.0) << "\" y2=\"" << fmtSvgNum(sp.py + 4.0) << "\"/>\n"
                          << "</g>\n";
                continue;
            }

            const std::string col = netColor.count(rp.canonNet) ? netColor.at(rp.canonNet) : "#38BDF8";
            const double stubLen = 22.0;
            const double tx = sp.px + sp.outDx * stubLen;
            const double ty = sp.py + sp.outDy * stubLen;

            expandBounds(tx - 40.0, ty - 20.0);
            expandBounds(tx + 40.0, ty + 24.0);

            wireLayer << "<line x1=\"" << fmtSvgNum(sp.px) << "\" y1=\"" << fmtSvgNum(sp.py)
                      << "\" x2=\"" << fmtSvgNum(tx) << "\" y2=\"" << fmtSvgNum(ty)
                      << "\" stroke=\"" << col << "\" stroke-width=\"2.2\" stroke-linecap=\"round\"/>\n";

            if (rp.canonNet == "0") {
                if (sp.outDy < 0.0) {
                    // Top pin grounded -> jog left then drop down
                    double gx = tx - 14.0;
                    wireLayer << "<line x1=\"" << fmtSvgNum(tx) << "\" y1=\"" << fmtSvgNum(ty)
                              << "\" x2=\"" << fmtSvgNum(gx) << "\" y2=\"" << fmtSvgNum(ty)
                              << "\" stroke=\"" << col << "\" stroke-width=\"2.2\"/>\n";
                    drawSvgGnd(wireLayer, gx, ty);
                } else {
                    drawSvgGnd(wireLayer, tx, ty);
                }
            } else {
                netAnchors[rp.canonNet].push_back({tx, ty});
                // Small pin-tip connection dot
                badgeLayer << "<circle cx=\"" << fmtSvgNum(tx) << "\" cy=\"" << fmtSvgNum(ty)
                           << "\" r=\"3.2\" fill=\"" << col << "\" stroke=\"#0D1520\" stroke-width=\"1\"/>\n";

                // Colored net badge pill (with live voltage if available)
                std::string pillText = rp.netLabel;
                const auto& optV = netVolt[rp.canonNet];
                if (optV.has_value()) {
                    pillText += " " + formatLiveVoltage(*optV);
                }
                const double pillW = std::max(38.0, static_cast<double>(pillText.size()) * 5.6 + 10.0);
                const double pillH = 15.0;
                double bx = tx;
                double by = ty - pillH * 0.5;
                if (sp.outDx < 0.0) {
                    bx = tx - pillW - 5.0;
                } else if (sp.outDx > 0.0) {
                    bx = tx + 5.0;
                } else if (sp.outDy < 0.0) {
                    bx = tx + 5.0;
                    by = ty - pillH - 2.0;
                } else {
                    bx = tx + 5.0;
                    by = ty + 2.0;
                }
                expandBounds(bx, by);
                expandBounds(bx + pillW, by + pillH);

                badgeLayer << "<g class=\"net-badge\">\n"
                           << "  <rect x=\"" << fmtSvgNum(bx) << "\" y=\"" << fmtSvgNum(by)
                           << "\" width=\"" << fmtSvgNum(pillW) << "\" height=\"" << fmtSvgNum(pillH)
                           << "\" rx=\"7.5\" fill=\"#0F1D2E\" stroke=\"" << col << "\" stroke-width=\"1.2\"/>\n"
                           << "  <text x=\"" << fmtSvgNum(bx + pillW * 0.5) << "\" y=\"" << fmtSvgNum(by + 10.8)
                           << "\" fill=\"" << col << "\" font-size=\"8.5\" font-weight=\"600\" text-anchor=\"middle\">"
                           << xmlEscape(pillText) << "</text>\n"
                           << "</g>\n";
            }
        }
    }

    // Draw clean orthogonal Manhattan bus connectors in top/bottom channels for multi-pin nets
    std::ostringstream busLayer;
    int busTrackIdx = 0;
    const double baseTopTrackY = (minY < 1e8 ? minY : 60.0) - 14.0;
    for (const auto& [cn, anchors] : netAnchors) {
        if (anchors.size() < 2) continue;
        const std::string col = netColor.count(cn) ? netColor.at(cn) : "#38BDF8";
        // For clean readability without tangling over symbols, route along a dedicated orthogonal
        // trunk track in the upper schematic routing bus (dashed translucent link) connecting all
        // anchors of the same net, OR direct orthogonal L-segment for adjacent same-row neighbors.
        if (anchors.size() == 2 &&
            std::fabs(anchors[0].ty - anchors[1].ty) < 2.0 &&
            std::fabs(anchors[0].tx - anchors[1].tx) <= 170.0) {
            busLayer << "<line x1=\"" << fmtSvgNum(anchors[0].tx) << "\" y1=\"" << fmtSvgNum(anchors[0].ty)
                     << "\" x2=\"" << fmtSvgNum(anchors[1].tx) << "\" y2=\"" << fmtSvgNum(anchors[1].ty)
                     << "\" stroke=\"" << col << "\" stroke-width=\"2.0\" opacity=\"0.85\"/>\n";
        } else {
            const double trackY = baseTopTrackY - static_cast<double>(busTrackIdx++) * 10.0;
            expandBounds(minX, trackY - 6.0);
            double xMin = 1e9, xMax = -1e9;
            for (const auto& a : anchors) {
                xMin = std::min(xMin, a.tx);
                xMax = std::max(xMax, a.tx);
            }
            busLayer << "<g class=\"net-bus\" stroke=\"" << col << "\" stroke-width=\"1.5\" opacity=\"0.55\" fill=\"none\">\n";
            busLayer << "  <line x1=\"" << fmtSvgNum(xMin) << "\" y1=\"" << fmtSvgNum(trackY)
                     << "\" x2=\"" << fmtSvgNum(xMax) << "\" y2=\"" << fmtSvgNum(trackY) << "\"/>\n";
            for (const auto& a : anchors) {
                busLayer << "  <line x1=\"" << fmtSvgNum(a.tx) << "\" y1=\"" << fmtSvgNum(a.ty)
                         << "\" x2=\"" << fmtSvgNum(a.tx) << "\" y2=\"" << fmtSvgNum(trackY) << "\" stroke-dasharray=\"4 3\"/>\n"
                         << "  <circle cx=\"" << fmtSvgNum(a.tx) << "\" cy=\"" << fmtSvgNum(trackY)
                         << "\" r=\"2.5\" fill=\"" << col << "\"/>\n";
            }
            busLayer << "</g>\n";
        }
    }

    // Fit content viewport inside 960x560 canvas (safe area x: 24..936, y: 50..494)
    std::string transformAttr;
    if (!placed.empty() && maxX > minX && maxY > minY) {
        const double contentW = maxX - minX;
        const double contentH = maxY - minY;
        const double vpX = 24.0, vpY = 52.0, vpW = 912.0, vpH = 440.0;
        const double scale = std::min(1.08, std::min(vpW / contentW, vpH / contentH));
        const double tx = vpX + (vpW - contentW * scale) * 0.5 - minX * scale;
        const double ty = vpY + (vpH - contentH * scale) * 0.5 - minY * scale;
        std::ostringstream tf;
        tf << "translate(" << fmtSvgNum(tx) << "," << fmtSvgNum(ty) << ") scale(" << trimDouble(scale, 4) << ")";
        transformAttr = tf.str();
        // Report the symbol bodies in the same pass as placement. Exclude
        // source controls and ambiguous IDs instead of guessing from labels.
        if (targets) {
            targets->reserve(st.comps.size());
            for (std::size_t i = 0; i < st.comps.size(); ++i) {
                const auto& id = st.comps[i].id;
                const auto& pd = placed[rb.sources.size() + i];
                if (id.empty() || id != pd.dev->origId || idCount.at(id) != 1) continue;
                targets->push_back({id, tx + (pd.cx - 68.) * scale, ty + (pd.cy - 57.) * scale,
                                    136. * scale, 114. * scale});
            }
        }
    }

    // Build full SVG document
    std::ostringstream svg;
    svg << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        << "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 960 560\" width=\"960\" height=\"560\" "
        << "font-family=\"'Segoe UI', 'SF Pro Text', Consolas, monospace\">\n"
        << "<defs>\n"
        << "  <pattern id=\"minorGrid\" width=\"20\" height=\"20\" patternUnits=\"userSpaceOnUse\">\n"
        << "    <path d=\"M 20 0 L 0 0 0 20\" fill=\"none\" stroke=\"#162233\" stroke-width=\"0.75\"/>\n"
        << "  </pattern>\n"
        << "  <pattern id=\"majorGrid\" width=\"100\" height=\"100\" patternUnits=\"userSpaceOnUse\">\n"
        << "    <rect width=\"100\" height=\"100\" fill=\"url(#minorGrid)\"/>\n"
        << "    <path d=\"M 100 0 L 0 0 0 100\" fill=\"none\" stroke=\"#1E2E45\" stroke-width=\"1.1\"/>\n"
        << "  </pattern>\n"
        << "</defs>\n"
        // Engineering canvas background & blueprint grid
        << "<rect x=\"0\" y=\"0\" width=\"960\" height=\"560\" fill=\"#0D1520\"/>\n"
        << "<rect x=\"10\" y=\"10\" width=\"940\" height=\"540\" rx=\"8\" fill=\"url(#majorGrid)\" stroke=\"#24364E\" stroke-width=\"1.5\"/>\n"
        // Top header bar
        << "<rect x=\"10\" y=\"10\" width=\"940\" height=\"34\" rx=\"8\" fill=\"#111C2B\" stroke=\"#24364E\" stroke-width=\"1\"/>\n"
        << "<text x=\"24\" y=\"31\" fill=\"#F8FAFC\" font-size=\"13\" font-weight=\"700\">" << xmlEscape(sheetTitle) << "</text>\n"
        << "<text x=\"936\" y=\"31\" fill=\"#64748B\" font-size=\"10.5\" text-anchor=\"end\">Bench  |  "
        << rb.comps.size() << " comp  |  " << rb.sources.size() << " src  |  " << rb.nets.size() << " nets"
        << (out ? "  |  LIVE TELEMETRY" : "")
        << (rb.faultCount > 0 ? ("  |  " + std::to_string(rb.faultCount) + " FAULT") : "")
        << "</text>\n";

    if (placed.empty()) {
        svg << "<g class=\"empty-bench\">\n"
            << "  <rect x=\"250\" y=\"225\" width=\"460\" height=\"90\" rx=\"12\" fill=\"#111C2B\" stroke=\"#29405E\" stroke-width=\"1.5\" stroke-dasharray=\"6 4\"/>\n"
            << "  <text x=\"480\" y=\"264\" fill=\"#CBD5E1\" font-size=\"15\" font-weight=\"600\" text-anchor=\"middle\">Empty Lab Bench</text>\n"
            << "  <text x=\"480\" y=\"288\" fill=\"#64748B\" font-size=\"11.5\" text-anchor=\"middle\">Place components or select a preset to render the schematic</text>\n"
            << "</g>\n";
    } else {
        svg << "<g id=\"schematic-viewport\" transform=\"" << transformAttr << "\">\n"
            << busLayer.str()
            << wireLayer.str()
            << symLayer.str()
            << badgeLayer.str()
            << "</g>\n";
    }

    // Bottom title block & legend strip
    svg << "<g class=\"title-block\">\n"
        << "  <rect x=\"10\" y=\"512\" width=\"940\" height=\"38\" rx=\"6\" fill=\"#111C2B\" stroke=\"#24364E\" stroke-width=\"1\"/>\n"
        << "  <text x=\"24\" y=\"535\" fill=\"#94A3B8\" font-size=\"10\">"
        << "Lab Schematic Renderer (C++23)"
        << "</text>\n";
    if (out) {
        svg << "  <rect x=\"648\" y=\"521\" width=\"126\" height=\"20\" rx=\"10\" fill=\"#064E3B\" stroke=\"#10B981\" stroke-width=\"1\"/>\n"
            << "  <text x=\"711\" y=\"534\" fill=\"#A7F3D0\" font-size=\"9.5\" font-weight=\"700\" text-anchor=\"middle\">LIVE NODE VOLTAGES</text>\n";
    }
    svg << "  <rect x=\"786\" y=\"521\" width=\"152\" height=\"20\" rx=\"10\" fill=\"#172554\" stroke=\"#38BDF8\" stroke-width=\"1\"/>\n"
        << "  <text x=\"862\" y=\"534\" fill=\"#BAE6FD\" font-size=\"9.5\" font-weight=\"700\" text-anchor=\"middle\">KiCad 10 Compatible</text>\n"
        << "</g>\n"
        << "</svg>\n";

    return svg.str();
}

// ============================================================================
// Public API 3: Schematic Topology Summary & RFC 8259 JSON for MCP Tools
// ============================================================================

SchematicSummary summarizeBenchSchematic(const lab::LabBenchState& st) {
    const ResolvedBench rb = resolveBench(st);
    SchematicSummary sum;
    sum.componentCount = static_cast<int>(rb.comps.size());
    sum.sourceCount = static_cast<int>(rb.sources.size());
    sum.netCount = static_cast<int>(rb.nets.size());
    sum.pinCount = rb.totalPins;
    sum.wireCount = rb.wireCount;
    sum.faultCount = rb.faultCount;
    sum.hasGround = rb.hasGround;

    for (const auto& [cn, net] : rb.nets) {
        sum.netNames.push_back(net.label);
    }
    std::sort(sum.netNames.begin(), sum.netNames.end());

    for (const auto& s : rb.sources) sum.componentRefs.push_back(s.ref);
    for (const auto& c : rb.comps) sum.componentRefs.push_back(c.ref);

    std::ostringstream js;
    js << "{"
       << "\"componentCount\":" << sum.componentCount << ","
       << "\"sourceCount\":" << sum.sourceCount << ","
       << "\"netCount\":" << sum.netCount << ","
       << "\"pinCount\":" << sum.pinCount << ","
       << "\"wireCount\":" << sum.wireCount << ","
       << "\"faultCount\":" << sum.faultCount << ","
       << "\"hasGround\":" << (sum.hasGround ? "true" : "false") << ","
       << "\"nets\":[";
    for (std::size_t i = 0; i < sum.netNames.size(); ++i) {
        if (i > 0) js << ",";
        js << jsonEscape(sum.netNames[i]);
    }
    js << "],\"refs\":[";
    for (std::size_t i = 0; i < sum.componentRefs.size(); ++i) {
        if (i > 0) js << ",";
        js << jsonEscape(sum.componentRefs[i]);
    }
    js << "]}";
    sum.jsonSummary = js.str();

    return sum;
}

// ============================================================================
// Public API 4: Verified KiCad 10 Footprint Catalog (1-to-1 Pad Polarity Map)
// ============================================================================

std::vector<KiCadFootprintOption> supportedKiCadFootprints() {
    return {
        {"R", "Resistor_THT:R_Axial_DIN0207_L6.3mm_D2.5mm_P7.62mm_Horizontal",
         "Pads 1,2 (no polarizado; 1/4 W, paso 7.62 mm)"},
        {"R", "Resistor_THT:R_Axial_DIN0204_L3.6mm_D1.6mm_P5.08mm_Horizontal",
         "Pads 1,2 (no polarizado; 1/8 W, paso 5.08 mm)"},
        {"R", "Resistor_THT:R_Axial_DIN0414_L11.9mm_D4.5mm_P15.24mm_Horizontal",
         "Pads 1,2 (no polarizado; 1-2 W, paso 15.24 mm)"},
        {"SHUNT", "Resistor_THT:R_Axial_DIN0414_L11.9mm_D4.5mm_P15.24mm_Horizontal",
         "Pads 1,2 (shunt axial; verificar potencia)"},
        {"CP", "Capacitor_THT:CP_Radial_D10.0mm_P5.00mm",
         "Pad 1 positivo (+), Pad 2 negativo (-); paso 5.00 mm"},
        {"CP", "Capacitor_THT:CP_Radial_D5.0mm_P2.00mm",
         "Pad 1 positivo (+), Pad 2 negativo (-); paso 2.00 mm"},
        {"C", "Capacitor_THT:C_Disc_D5.0mm_W2.5mm_P5.00mm",
         "Pads 1,2 (no polarizado; paso 5.00 mm)"},
        {"L", "Inductor_THT:L_Axial_L7.0mm_D3.3mm_P10.16mm_Horizontal_Fastron_MICC",
         "Pads 1,2 (axial; paso 10.16 mm)"},
        {"L", "Inductor_THT:L_Axial_L9.5mm_D4.0mm_P12.70mm_Horizontal_Fastron_SMCC",
         "Pads 1,2 (axial; paso 12.70 mm)"},
        {"D", "Diode_THT:D_DO-41_SOD81_P10.16mm_Horizontal",
         "Pad 1 catodo (K, roundrect), Pad 2 anodo (A); DO-41 paso 10.16 mm"},
        {"D", "Diode_THT:D_DO-35_SOD27_P7.62mm_Horizontal",
         "Pad 1 catodo (K, roundrect), Pad 2 anodo (A); DO-35 paso 7.62 mm"},
        {"ZENER", "Diode_THT:D_DO-35_SOD27_P7.62mm_Horizontal",
         "Pad 1 catodo (K, roundrect), Pad 2 anodo (A); Zener DO-35 paso 7.62 mm"},
        {"ZENER", "Diode_THT:D_DO-41_SOD81_P10.16mm_Horizontal",
         "Pad 1 catodo (K, roundrect), Pad 2 anodo (A); Zener DO-41 paso 10.16 mm"},
        {"SCHOTTKY", "Diode_THT:D_DO-41_SOD81_P10.16mm_Horizontal",
         "Pad 1 catodo (K, roundrect), Pad 2 anodo (A); Schottky DO-41 paso 10.16 mm"},
        {"VARACTOR", "Diode_THT:D_DO-35_SOD27_P7.62mm_Horizontal",
         "Pad 1 catodo (K, roundrect), Pad 2 anodo (A); varactor DO-35 paso 7.62 mm"},
        {"LED", "LED_THT:LED_D5.0mm",
         "Pad 1 catodo (K, rect), Pad 2 anodo (A); LED 5 mm paso 2.54 mm"},
        {"LED", "LED_THT:LED_D3.0mm",
         "Pad 1 catodo (K, rect), Pad 2 anodo (A); LED 3 mm paso 2.54 mm"},
        {"XTAL", "Crystal:Crystal_HC49-U_Vertical",
         "Pads 1,2 (cristal HC-49/U vertical; paso 4.88 mm)"},
        {"POT", "Potentiometer_THT:Potentiometer_Bourns_3296W_Vertical",
         "Pad 1 extremo A, Pad 2 cursor W, Pad 3 extremo B"},
        {"POT", "Potentiometer_THT:Potentiometer_Bourns_3386P_Vertical",
         "Pad 1 extremo A, Pad 2 cursor W, Pad 3 extremo B"},
        {"BJT_NPN", "Package_TO_SOT_THT:TO-92_Inline",
         "Pads 1=C, 2=B, 3=E (coincide con Q_NPN_CBE; verificar hoja de datos)"},
        {"BJT_PNP", "Package_TO_SOT_THT:TO-92_Inline",
         "Pads 1=C, 2=B, 3=E (coincide con Q_PNP_CBE; verificar hoja de datos)"},
        {"NMOS", "Package_TO_SOT_THT:TO-92_Inline",
         "2N7000: pads 1=S, 2=G, 3=D; otros NMOS: D/G/S generico, verificar hoja de datos"},
        {"NMOS", "Package_TO_SOT_THT:TO-220-3_Vertical",
         "IRF540N: pads 1=G, 2=D, 3=S; otros NMOS: D/G/S generico, verificar hoja de datos"},
        {"PMOS", "Package_TO_SOT_THT:TO-92_Inline",
         "Pads 1=D, 2=G, 3=S (coincide con Q_PMOS_DGS; verificar hoja de datos)"},
        {"PMOS", "Package_TO_SOT_THT:TO-220-3_Vertical",
         "Pads 1=D, 2=G, 3=S (potencia TO-220; verificar hoja de datos)"},
        {"JFET", "Package_TO_SOT_THT:TO-92_Inline",
         "Pads 1=D, 2=S, 3=G (JFET canal N 2N5457; coincide con Q_JFET_DSG)"},
        {"IGBT", "Package_TO_SOT_THT:TO-220-3_Vertical",
         "Pads 1=G, 2=C, 3=E (IGBT TO-220-3; coincide con IGBT_GCE)"},
        {"TRIAC", "Package_TO_SOT_THT:TO-220-3_Vertical",
         "Pads 1=MT1, 2=MT2, 3=G (TRIAC TO-220-3; coincide con Triac_MT1_MT2_G)"},
        {"REGULATOR", "Package_TO_SOT_THT:TO-220-3_Vertical",
         "Pads 1=IN, 2=GND, 3=OUT (regulador lineal TO-220)"},
        {"REGULATOR", "Package_TO_SOT_THT:TO-92_Inline",
         "Pads 1=K/NC, 2=A/K, 3=REF/A (TL431/LM4040 TO-92; verificar hoja de datos)"},
        // Extended THT power / DIP packages & SMD footprints (appended to preserve legacy indices)
        {"D", "Diode_THT:D_DO-201AD_P15.24mm_Horizontal",
         "Pad 1 catodo (K), Pad 2 anodo (A); DO-201AD 3 A paso 15.24 mm"},
        {"SCHOTTKY", "Diode_SMD:D_SMA",
         "Pad 1 catodo (K), Pad 2 anodo (A); SMA DO-214AC SMD"},
        {"SCHOTTKY", "Diode_SMD:D_SMC",
         "Pad 1 catodo (K), Pad 2 anodo (A); SMC DO-214AB SMD"},
        {"ZENER", "Package_TO_SOT_SMD:SOT-23",
         "BZX84 STYLE 8: Pad 1 anodo (A), Pad 3 catodo (K), SOT-23 SMD"},
        {"BJT_NPN", "Package_TO_SOT_THT:TO-220-3_Vertical",
         "TIP31: pads 1=B, 2=C, 3=E (potencia TO-220-3)"},
        {"BJT_NPN", "Package_TO_SOT_THT:TO-3",
         "2N3055: pads 1=B, 2=E, 3=C(carcasa) (TO-204AA/TO-3)"},
        {"BJT_NPN", "Package_TO_SOT_SMD:SOT-23",
         "BJT NPN SOT-23 SMD (verificar hoja de datos)"},
        {"BJT_PNP", "Package_TO_SOT_THT:TO-220-3_Vertical",
         "TIP32: pads 1=B, 2=C, 3=E (potencia TO-220-3)"},
        {"BJT_PNP", "Package_TO_SOT_THT:TO-3",
         "MJ2955: pads 1=B, 2=E, 3=C(carcasa) (TO-204AA/TO-3)"},
        {"BJT_PNP", "Package_TO_SOT_SMD:SOT-23",
         "BJT PNP SOT-23 SMD (verificar hoja de datos)"},
        {"NMOS", "Package_TO_SOT_SMD:SOT-23",
         "AO3400A: pads 1=G, 2=S, 3=D (SOT-23 SMD)"},
        {"JFET", "Package_TO_SOT_SMD:SOT-23",
         "MMBFJ201/J113: pads 1=D, 2=S, 3=G (SOT-23 SMD)"},
        {"R", "Resistor_SMD:R_0805_2012Metric",
         "Pads 1,2 (SMD 0805 2012 Metric)"},
        {"C", "Capacitor_SMD:C_0805_2012Metric",
         "Pads 1,2 (SMD 0805 2012 Metric)"},
        {"OPAMP", "Package_DIP:DIP-8_W7.62mm",
         "PDIP-8 paso 2.54 mm (single: 2=-,3=+,4=V-,6=OUT,7=V+; dual: 1=OUT,2=-,3=+,4=V-,8=V+)"},
        {"OPAMP", "Package_DIP:DIP-14_W7.62mm",
         "PDIP-14 paso 2.54 mm (quad LM324/TL074: 1=OUT,2=-,3=+,4=V+,11=V-)"},
        {"OPAMP", "Package_SO:SOIC-8_3.9x4.9mm_P1.27mm",
         "SOIC-8 SMD paso 1.27 mm"},
        {"NE555", "Package_DIP:DIP-8_W7.62mm",
         "PDIP-8 paso 2.54 mm (NE555/TLC555: 1=GND,2=TRIG,3=OUT,7=DISCH,8=VCC)"},
        {"NE555", "Package_DIP:DIP-14_W7.62mm",
         "PDIP-14 paso 2.54 mm (NE556: 1=DISCH,5=OUT,6=TRIG,7=GND,14=VCC)"},
        {"NE555", "Package_SO:SOIC-8_3.9x4.9mm_P1.27mm",
         "SOIC-8 SMD paso 1.27 mm"},
        {"REGULATOR", "Package_DIP:DIP-8_W7.62mm",
         "PDIP-8 paso 2.54 mm (REF02: 2=VIN, 4=GND, 6=VOUT)"},
        {"LM3914", "Package_DIP:DIP-18_W7.62mm",
         "PDIP-18 paso 2.54 mm (LM3914/15/16: 2=GND,3=V+,5=SIG,7=REF_OUT,8=REF_ADJ)"},
        {"GATE", "Package_DIP:DIP-14_W7.62mm",
         "PDIP-14 paso 2.54 mm (74xx/CD40xx 14 pines)"},
        {"GATE", "Package_DIP:DIP-16_W7.62mm",
         "PDIP-16 paso 2.54 mm (contadores 74161/163/192/193/CD4017 16 pines)"}
    };
}

std::vector<std::string> supportedKiCadFootprintsForKind(const std::string& kind) {
    const std::string up = toUpperAscii(kind);
    std::vector<std::string> out;
    for (const auto& opt : supportedKiCadFootprints()) {
        if (opt.kind == up) out.push_back(opt.footprint);
    }
    return out;
}

std::string supportedKiCadFootprintsToJson() {
    const auto opts = supportedKiCadFootprints();
    std::ostringstream js;
    js << "{\"schema\":\"tec.kicad-footprints/1.0\",\"count\":" << opts.size() << ",\"footprints\":[";
    for (std::size_t i = 0; i < opts.size(); ++i) {
        if (i > 0) js << ',';
        js << "{\"kind\":" << jsonEscape(opts[i].kind)
           << ",\"footprint\":" << jsonEscape(opts[i].footprint)
           << ",\"pinMapNote\":" << jsonEscape(opts[i].pinMapNote) << "}";
    }
    js << "]}";
    return js.str();
}

// ============================================================================
// Public API 5: Native 2-Layer / 4-Layer KiCad 10 PCB (.kicad_pcb) Exporter
// ============================================================================

namespace {
struct PadGeomSpec {
    double pitchX = 2.54;
    double padW = 1.6;
    double padH = 1.6;
    double drill = 0.85;
    double padTwoY = 0.;
    double corner = .25; // first pad: 0=rect, .5=round, otherwise roundrect ratio
    bool libraryPads = false;
    std::optional<PcbCourtyard> courtyard{};
    bool sot23 = false;
};
constexpr std::string_view sot23Footprint = "Package_TO_SOT_SMD:SOT-23";

// Schematics only need electrical pins. An NC land still exists (e.g. BZX84
// pad 2): include it in placement and clearance, not the logical netlist.
ResolvedBench resolvePcbBench(const lab::LabBenchState& st,
                              const std::map<std::string,std::string>& footprints) {
    auto rb = resolveBench(st, footprints);
    for (auto& d : rb.comps) {
        if (d.footprint != sot23Footprint) continue;
        for (const char* n : {"1","2","3"}) {
            if (std::none_of(d.pins.begin(),d.pins.end(),[&](const auto& p){return p.number==n;}))
                d.pins.push_back({n,"NC","","","",true});
        }
        if (d.pins.size()!=3)
            throw std::invalid_argument(d.ref + ": patillas incompatibles con SOT-23.");
    }
    return rb;
}

struct PadSite {
    double x, y;
    std::size_t rank; // left-to-right escape order, NOT the electrical pin number
};
PadSite padSite(const PadGeomSpec& pg, std::size_t slot, const std::string& number) {
    if (pg.sot23) {
        // KiCad 10 Package_TO_SOT_SMD:SOT-23. Translate to pin 1 then
        // (x,y) -> (y,-x), a rotation, never a mirror. Preserve 1,2,3 identity.
        if (number=="1") return {0., 0., 0};
        if (number=="2") return {1.90, 0., 2};
        if (number=="3") return {.95, -1.875, 1};
        throw std::invalid_argument("Pad SOT-23 desconocido: " + number);
    }
    return {static_cast<double>(slot)*pg.pitchX,number=="2" ? pg.padTwoY : 0.,slot};
}

PadGeomSpec padGeomForFp(const std::string& fpName, bool manual) {
    if (manual) {
        // Exact copper only. The stepped F.CrtYd is not representable by
        // the editor's current rectangle/capsule advisory.
        if (fpName==sot23Footprint) return {.95,.60,1.475,0.,0.,.25,true,{},true};
        // Copper, PTH and F.CrtYd centrelines from the KiCad 10.0.3 THT libraries.
        // Local +X from first to last pad: rotate 3296W by 180°, 3386P by
        // 90° clockwise, and the pin header by 90° counterclockwise.
        // Exported carriers remain educational; use F.CrtYd only as a placement advisory.
        static const std::map<std::string,PadGeomSpec> profiles{
            {"Resistor_THT:R_Axial_DIN0207_L6.3mm_D2.5mm_P7.62mm_Horizontal", {7.62,1.6,1.6,0.8,0,0.5,true,PcbCourtyard{-1.05,-1.5,8.67,1.5,0}}},
            {"Resistor_THT:R_Axial_DIN0204_L3.6mm_D1.6mm_P5.08mm_Horizontal", {5.08,1.4,1.4,0.7,0,0.5,true,PcbCourtyard{-0.95,-1.05,6.03,1.05,0}}},
            {"Resistor_THT:R_Axial_DIN0414_L11.9mm_D4.5mm_P15.24mm_Horizontal", {15.24,2.4,2.4,1.2,0,0.5,true,PcbCourtyard{-1.45,-2.5,16.69,2.5,0}}},
            {"Capacitor_THT:CP_Radial_D10.0mm_P5.00mm", {5,2,2,1,0,0.125,true,PcbCourtyard{2.5,0,2.5,0,5.25}}},
            {"Capacitor_THT:CP_Radial_D5.0mm_P2.00mm", {2,1.6,1.6,0.8,0,0.15625,true,PcbCourtyard{1,0,1,0,2.75}}},
            {"Capacitor_THT:C_Disc_D5.0mm_W2.5mm_P5.00mm", {5,1.6,1.6,0.8,0,0.5,true,PcbCourtyard{-1.05,-1.5,6.05,1.5,0}}},
            {"Inductor_THT:L_Axial_L7.0mm_D3.3mm_P10.16mm_Horizontal_Fastron_MICC", {10.16,1.6,1.6,0.8,0,0.5,true,PcbCourtyard{-1.05,-1.9,11.21,1.9,0}}},
            {"Inductor_THT:L_Axial_L9.5mm_D4.0mm_P12.70mm_Horizontal_Fastron_SMCC", {12.7,2,2,1,0,0.5,true,PcbCourtyard{-1.25,-2.25,13.95,2.25,0}}},
            {"Diode_THT:D_DO-41_SOD81_P10.16mm_Horizontal", {10.16,2.2,2.2,1.1,0,0.113636,true,PcbCourtyard{-1.35,-1.6,11.51,1.6,0}}},
            {"Diode_THT:D_DO-35_SOD27_P7.62mm_Horizontal", {7.62,1.6,1.6,0.8,0,0.15625,true,PcbCourtyard{-1.05,-1.25,8.67,1.25,0}}},
            {"LED_THT:LED_D5.0mm", {2.54,1.8,1.8,0.9,0,0,true,PcbCourtyard{-1.94,-3.21,4.49,3.21,0}}},
            {"LED_THT:LED_D3.0mm", {2.54,1.8,1.8,0.9,0,0,true,PcbCourtyard{-1.15,-2.21,3.69,2.21,0}}},
            {"Crystal:Crystal_HC49-U_Vertical", {4.88,1.5,1.5,0.8,0,0.5,true,PcbCourtyard{-0.68,0,5.56,0,2.83}}},
            {"Potentiometer_THT:Potentiometer_Bourns_3296W_Vertical", {2.54,1.44,1.44,0.8,0,0.5,true,PcbCourtyard{-2.48,-2.67,7.56,2.66,0}}},
            {"Potentiometer_THT:Potentiometer_Bourns_3386P_Vertical", {2.54,1.44,1.44,0.8,2.54,0.5,true,PcbCourtyard{-2.48,-5.03,7.56,5,0}}},
            {"Package_TO_SOT_THT:TO-92_Inline", {1.27,1.05,1.5,0.75,0,0,true,PcbCourtyard{-1.46,-2.73,4,2.01,0}}},
            {"Package_TO_SOT_THT:TO-220-3_Vertical", {2.54,1.905,2,1.1,0,0,true,PcbCourtyard{-2.71,-3.4,7.79,1.5,0}}},
            {"Connector_PinHeader_2.54mm:PinHeader_1x02_P2.54mm_Vertical", {2.54,1.7,1.7,1,0,0,true,PcbCourtyard{-1.77,-1.77,4.32,1.77,0}}},
        };
        if (const auto it=profiles.find(fpName); it!=profiles.end()) return it->second;
    }
    // Keep previous classroom footprints and automatic routing unchanged.
    if (fpName.find("P15.24mm") != std::string::npos) return {15.24, 1.8, 1.8, 1.0};
    if (fpName.find("P12.70mm") != std::string::npos) return {12.70, 1.8, 1.8, 1.0};
    if (fpName.find("P10.16mm") != std::string::npos) return {10.16, 1.6, 1.6, 0.85};
    if (fpName.find("P7.62mm")  != std::string::npos) return {7.62,  1.6, 1.6, 0.85};
    if (fpName.find("P5.08mm")  != std::string::npos) return {5.08,  1.6, 1.6, 0.85};
    if (fpName.find("P5.00mm")  != std::string::npos) return {5.00,  1.6, 1.6, 0.85};
    if (fpName.find("HC49-U")   != std::string::npos) return {4.88,  1.6, 1.6, 0.85};
    if (fpName.find("P2.00mm")  != std::string::npos) return {2.00,  1.5, 1.5, 0.80};
    if (fpName.find("TO-220-3") != std::string::npos) return {2.54,  1.905, 2.0, 1.10};
    if (fpName.find("TO-92_Inline") != std::string::npos) return {1.27, 1.05, 1.5, 0.75};
    if (fpName.find(":TO-3") != std::string::npos) return {10.90, 2.2, 2.2, 1.20};
    if (fpName.find(":D_SMA") != std::string::npos) return {4.00, 2.0, 1.7, 0.0};
    if (fpName.find(":D_SMC") != std::string::npos) return {6.60, 2.6, 3.3, 0.0};
    if (fpName.find("SOT-23") != std::string::npos) return {0.95, 0.60, 1.00, 0.0};
    if (fpName.find("0805_2012Metric") != std::string::npos) return {2.00, 1.00, 1.30, 0.0};
    if (fpName.find("SOIC-8") != std::string::npos) return {1.27, 0.60, 1.50, 0.0};
    return {2.54, 1.6, 1.6, 0.85};
}

std::vector<std::size_t> physicalPadOrder(const ResolvedDevice& dev) {
    std::vector<std::size_t> padOrder(dev.pins.size());
    for (std::size_t pi = 0; pi < dev.pins.size(); ++pi) padOrder[pi] = pi;
    std::stable_sort(padOrder.begin(), padOrder.end(), [&](std::size_t lhs, std::size_t rhs) {
        const int nl = std::atoi(dev.pins[lhs].number.c_str());
        const int nr = std::atoi(dev.pins[rhs].number.c_str());
        if (nl > 0 && nr > 0 && nl != nr) return nl < nr;
        return lhs < rhs;
    });
    return padOrder;
}

std::string pcbFootprintName(const ResolvedDevice& dev) {
    return !dev.footprint.empty() ? dev.footprint :
           dev.isSource ? "Connector_PinHeader_2.54mm:PinHeader_1x02_P2.54mm_Vertical" :
                          "EL2110:" + dev.kind + "_THT";
}

PcbPoint padPosition(const PcbPlacement& placement, double offset, double localY=0.) {
    constexpr int dx[] = {1,0,-1,0}, dy[] = {0,1,0,-1};
    return {placement.x + dx[placement.turn]*offset - dy[placement.turn]*localY,
            placement.y + dy[placement.turn]*offset + dx[placement.turn]*localY};
}

} // namespace

std::vector<PcbPart> describeBenchPcb(const lab::LabBenchState& st,
                                       const std::map<std::string,std::string>& footprints) {
    // A probe is a measuring instrument, not a PCB connection. Conversely,
    // dropping a live Arduino header or an unmapped component pin would
    // change the circuit. Fail before showing a misleading green board.
    const auto guard = [](const std::string& ep) {
        if (ep.starts_with("ARD:"))
            throw std::invalid_argument("No hay conector para " + ep + ". Exporte el circuito sin el Arduino.");
    };
    for (const auto& w : st.wires) { guard(w.a); guard(w.b); }
    const auto rb = resolvePcbBench(st,footprints);
    std::vector<PcbPart> out;
    auto add = [&](const ResolvedDevice& dev) {
        PcbPart part;
        part.ref = dev.ref;
        part.id = dev.origId;
        part.kind = dev.kind;
        part.value = dev.value;
        part.source = dev.isSource;
        part.footprint = pcbFootprintName(dev);
        const auto pg = padGeomForFp(part.footprint,true);
        part.circularFirst=pg.corner==.5;
        part.corner=pg.corner;
        part.libraryPads=pg.libraryPads;
        part.courtyard=pg.courtyard;
        // The .tecpcb v1 fingerprint identifies the source circuit; a change
        // to local artwork must not orphan an otherwise valid saved board.
        const auto prior=dev.kind=="POT" ? pg : padGeomForFp(part.footprint,false);
        part.v1Width=prior.padW;
        part.v1Height=prior.padH;
        part.drill=pg.drill;
        part.pitch = pg.pitchX;
        part.padWidth = pg.padW;
        part.padHeight = pg.padH;
        for (auto index : physicalPadOrder(dev)) {
            const auto& p = dev.pins[index];
            const auto site=padSite(pg,part.pads.size(),p.number);
            part.pads.push_back({p.number,p.name,p.disconnected ? "" : p.netLabel,p.rawEp,
                                 site.y,pg.sot23 ? std::optional<double>{site.x} : std::nullopt});
        }
        out.push_back(std::move(part));
    };
    for (const auto& s : rb.sources) add(s);
    for (std::size_t i = 0; i < st.comps.size(); ++i) {
        const auto& c = st.comps[i];
        const auto& d = rb.comps.at(i);
        // Match the multiset, not only the number of distinct networks.
        // Two physical pins can share a net without being interchangeable.
        std::multiset<std::string> retained;
        for (const auto& p : d.pins) if (!p.rawEp.empty()) retained.insert(p.rawEp);
        for (const auto* ep : {&c.a,&c.b,&c.c,&c.d,&c.e}) {
            guard(*ep);
            if (ep->empty()) continue;
            const auto it = retained.find(*ep);
            if (it == retained.end())
                throw std::invalid_argument(d.ref + ": no se puede representar el terminal " + *ep + ".");
            retained.erase(it);
        }
        add(d);
    }
    return out;
}

namespace {
double dotDistance(PcbPoint p, PcbPoint a, PcbPoint b, PcbPoint* closest = nullptr) {
    const double dx = b.x-a.x, dy = b.y-a.y, den = dx*dx+dy*dy;
    const double k = den == 0. ? 0. : std::clamp(((p.x-a.x)*dx+(p.y-a.y)*dy)/den,0.,1.);
    if (closest) *closest={a.x+k*dx,a.y+k*dy};
    return std::hypot(p.x-a.x-k*dx,p.y-a.y-k*dy);
}

// Navigation only, after the clearance rule fired. Return the centerline
// crossing or the midpoint of the shortest link (including collinear cases).
PcbPoint traceMarker(PcbPoint a, PcbPoint b, PcbPoint c, PcbPoint d) {
    const double ux=b.x-a.x, uy=b.y-a.y, vx=d.x-c.x, vy=d.y-c.y;
    const double det=ux*vy-uy*vx;
    if (det!=0.) {
        const double rx=c.x-a.x, ry=c.y-a.y;
        const double t=(rx*vy-ry*vx)/det, s=(rx*uy-ry*ux)/det;
        if (0.<=t && t<=1. && 0.<=s && s<=1.) return {a.x+t*ux,a.y+t*uy};
    }
    double best=-1.;
    PcbPoint marker{};
    const auto test=[&](PcbPoint p, PcbPoint start, PcbPoint end) {
        PcbPoint q;
        const double distance=dotDistance(p,start,end,&q);
        if (best<0. || distance<best) {
            marker={.5*(p.x+q.x),.5*(p.y+q.y)};
            best=distance;
        }
    };
    test(a,c,d); test(b,c,d); test(c,a,b); test(d,a,b);
    return marker;
}

double traceDistance(PcbPoint a, PcbPoint b, PcbPoint c, PcbPoint d) {
    const auto side = [](PcbPoint p, PcbPoint q, PcbPoint r) {
        return (q.x-p.x)*(r.y-p.y) - (q.y-p.y)*(r.x-p.x);
    };
    if (side(a,b,c)*side(a,b,d) < 0 && side(c,d,a)*side(c,d,b) < 0) return 0.;
    return std::min({dotDistance(a,c,d),dotDistance(b,c,d),dotDistance(c,a,b),dotDistance(d,a,b)});
}
// Called after the IDs, board, turns and pad coordinates have been validated.
// A carrier can pass the electrical checks and still be awkward to assemble.
// Never invent a missing courtyard from the pad count or a bounding silhouette.
PcbMounting inspectMounting(const std::map<std::string,const PcbPart*>& devices,
                            const PcbLayout& layout) {
    PcbMounting result;
    for (const auto& item : devices) {
        if (item.second->courtyard) ++result.known;
        else ++result.unknown;
    }
    std::set<std::string> affected;
    const auto warn = [&](const std::string& ref, const std::string& other, double gap) {
        if (gap >= -1e-8) return; // touching outlines do not overlap
        ++result.count;
        if (result.conflicts.size() < 64) result.conflicts.push_back({ref,other,gap});
        affected.insert(ref);
        if (other!="Edge.Cuts") affected.insert(other);
    };
    std::vector<std::pair<std::string,PcbCourtyard>> seen;
    for (const auto& pos : layout.placements) {
        const auto& local = devices.at(pos.ref)->courtyard;
        if (!local) continue;
        ++result.placed;
        // Quarter turns leave the core axis aligned, including a TO-92's
        // off-centre body. Always revolve about pad one, not the box centre.
        const auto a=padPosition(pos,local->x1,local->y1);
        const auto b=padPosition(pos,local->x2,local->y2);
        const PcbCourtyard shape{std::min(a.x,b.x),std::min(a.y,b.y),
                                 std::max(a.x,b.x),std::max(a.y,b.y),local->radius};
        warn(pos.ref,"Edge.Cuts",std::min({shape.x1,shape.y1,layout.width-shape.x2,
                                           layout.height-shape.y2})-shape.radius);
        for (const auto& [ref,prev] : seen) {
            // Signed distance of the two cores, minus both radii. An AABB
            // overlap alone would flag two diagonally separated radial caps.
            const double dx=std::max(shape.x1-prev.x2,prev.x1-shape.x2);
            const double dy=std::max(shape.y1-prev.y2,prev.y1-shape.y2);
            const double d=std::max(dx,dy);
            const double gap=d>0 ? std::hypot(std::max(dx,0.),std::max(dy,0.)) : d;
            warn(ref,pos.ref,gap-prev.radius-shape.radius);
        }
        seen.emplace_back(pos.ref,shape);
    }
    result.affected.assign(affected.begin(),affected.end());
    return result;
}
} // namespace

PcbReview inspectPcbLayout(const std::vector<PcbPart>& parts, const PcbLayout& layout) {
    // Invalid identities, coordinates or layers are never editable data.
    // Geometric conflicts and missing connections are ordinary draft states.
    if (!(layout.width >= 10. && layout.width <= 500. && layout.height >= 10. && layout.height <= 500.))
        throw std::invalid_argument("El tamaño debe estar entre 10 y 500 mm por lado.");
    if (parts.size() > 512 || layout.placements.size() > parts.size() || layout.tracks.size() > 1024)
        throw std::invalid_argument("Se excede la capacidad del editor de placa.");
    auto validNumber = [](double n) { return std::isfinite(n) && std::abs(n) <= 1000.; };
    PcbReview review;
    std::set<std::string> messages;
    const auto issue = [&](const std::string& msg, PcbIssueLocation location={}) {
        if (review.issues.size()>=64) {
            if (!review.issuesTruncated && !messages.contains(msg)) review.issuesTruncated=true;
        } else if (messages.insert(msg).second) {
            review.issues.push_back(msg);
            review.locations.push_back(std::move(location));
        }
    };
    if (parts.empty()) issue("Agregue componentes al esquema o a la mesa.");
    struct Pad {
        std::string net;
        PcbPoint point;
        // Rounded pad = inner rectangle swept by a disk. For an oval the
        // inner rectangle is just a segment, for a circular pad a point.
        double hx, hy, radius;
        bool placed, frontOnly;
    };
    struct Envelope { std::string ref; double x1,y1,x2,y2; };
    struct Segment { PcbPoint a,b; std::string layer,net,key; double r; int track; };
    std::vector<Envelope> envelopes;
    std::map<std::string,const PcbPart*> devices;
    std::map<std::string,Pad> pads;
    std::map<std::string,std::vector<std::string>> nets;
    for (const auto& part : parts) {
        if (part.ref.empty() || part.pads.empty() || part.pads.size() > 64 ||
            !devices.emplace(part.ref,&part).second || !(part.pitch > 0 && part.pitch <= 500.) ||
            !(part.padWidth > 0 && part.padWidth <= 100. && part.padHeight > 0 && part.padHeight <= 100.))
            throw std::invalid_argument("Revise la identidad y geometría de la huella " + part.ref + ".");
        for (const auto& p : part.pads) {
            const auto key = part.ref + "." + p.number;
            if (!validNumber(p.offsetY) || (p.offsetX && !validNumber(*p.offsetX)))
                throw std::invalid_argument("Geometría de pad inválida: "+key);
            const bool first = p.number=="1" || &p==&part.pads.front();
            const bool smd=part.drill<=0.;
            const auto radius=std::min(part.padWidth,part.padHeight)*(smd ? .25 : first ? part.corner : .5);
            const Pad pad{p.net,{},.5*part.padWidth-radius,.5*part.padHeight-radius,radius,false,smd};
            if (p.number.empty() || !pads.emplace(key,pad).second)
                throw std::invalid_argument("Pad repetido o sin identificar: " + key + ".");
            if (p.net.empty()) ++review.disconnected;
            else nets[p.net].push_back(key);
        }
    }
    std::set<std::string> placed;
    for (const auto& pos : layout.placements) {
        if (!devices.contains(pos.ref) || !placed.insert(pos.ref).second || pos.turn < 0 || pos.turn > 3 ||
            !validNumber(pos.x) || !validNumber(pos.y))
            throw std::invalid_argument("Posición, giro o referencia inválida: " + pos.ref + ".");
        const auto& part = *devices.at(pos.ref);
        Envelope box{pos.ref,pos.x,pos.y,pos.x,pos.y};
        for (std::size_t i=0; i < part.pads.size(); ++i) {
            auto& p = pads.at(pos.ref + "." + part.pads[i].number);
            p.point = padPosition(pos,part.pads[i].localX(i,part.pitch),part.pads[i].offsetY);
            box.x1=std::min(box.x1,p.point.x); box.y1=std::min(box.y1,p.point.y);
            box.x2=std::max(box.x2,p.point.x); box.y2=std::max(box.y2,p.point.y);
            if (pos.turn%2) std::swap(p.hx,p.hy);
            p.placed = true;
        }
        const auto hx = pos.turn%2 ? 2.2 : 2.;
        const auto hy = pos.turn%2 ? 2. : 2.2;
        box.x1-=hx; box.x2+=hx; box.y1-=hy; box.y2+=hy;
        if (box.x1 < 0 || box.y1 < 0 || box.x2 > layout.width || box.y2 > layout.height) {
            const double bound=std::min({box.x1,box.y1,layout.width-box.x2,layout.height-box.y2});
            PcbPoint point{(box.x1+box.x2)*.5,(box.y1+box.y2)*.5};
            if (bound==box.x1) point.x=box.x1;
            else if (bound==box.y1) point.y=box.y1;
            else if (bound==layout.width-box.x2) point.x=box.x2;
            else point.y=box.y2;
            issue(pos.ref + " sobresale del contorno. Muévala hacia el centro.",
                  {"carrier-edge",point,-1,-1,{},pos.ref,{}});
        }
        for (const auto& prev : envelopes)
            if (box.x1 < prev.x2 && box.x2 > prev.x1 && box.y1 < prev.y2 && box.y2 > prev.y1)
                issue(pos.ref + " y " + prev.ref + " se superponen. Separe las huellas.",
                      {"carrier-overlap",{.5*(std::max(box.x1,prev.x1)+std::min(box.x2,prev.x2)),
                                          .5*(std::max(box.y1,prev.y1)+std::min(box.y2,prev.y2))},
                       -1,-1,{},pos.ref,prev.ref});
        envelopes.push_back(box);
    }
    review.mounting=inspectMounting(devices,layout);
    review.unplaced = static_cast<int>(parts.size() - placed.size());
    UnionFind copper;
    std::vector<Segment> segments;
    std::set<std::pair<std::string,std::string>> used;
    constexpr double gap = .2; // conservative inter-net clearance, millimetres
    for (std::size_t i=0; i<layout.tracks.size(); ++i) {
        const auto& t=layout.tracks[i];
        const int track=static_cast<int>(i);
        if (t.from == t.to || !pads.contains(t.from) || !pads.contains(t.to))
            throw std::invalid_argument("La pista necesita dos pads distintos y existentes.");
        const auto& a = pads.at(t.from);
        const auto& b = pads.at(t.to);
        if (!a.placed || !b.placed) throw std::invalid_argument("Coloque las dos huellas primero.");
        if (a.net.empty() || a.net != b.net)
            throw std::invalid_argument(t.from + " y " + t.to + " no pertenecen a la misma red.");
        if (!used.emplace(std::min(t.from,t.to),std::max(t.from,t.to)).second)
            throw std::invalid_argument("Ya existe una pista entre esos pads.");
        if ((t.layer != "F.Cu" && t.layer != "B.Cu") || !(t.width >= .2 && t.width <= 2.) ||
            t.bends.size() > 128 || segments.size()+t.bends.size()+1 > 2048)
            throw std::invalid_argument("Revise la capa, el ancho (0,2 a 2 mm) o el número de tramos.");
        const auto key = t.from + " → " + t.to;
        // The editor has no vias. A track ending below a front SMD is
        // an airwire, not an electrical connection; keep the draft repairable.
        if (t.layer=="B.Cu" && (a.frontOnly || b.frontOnly)) {
            const auto& id=a.frontOnly ? t.from : t.to;
            issue("El pad SMD "+id+" solo conecta por F.Cu. Cambie la pista a la cara superior.",
                  {"track-layer",pads.at(id).point,track,-1,id,{},{}});
            continue;
        }
        auto prev = a.point;
        const auto line = [&](PcbPoint next) {
            if (!validNumber(next.x) || !validNumber(next.y))
                throw std::invalid_argument("Punto inválido en " + key + ".");
            const double length = std::hypot(next.x-prev.x,next.y-prev.y);
            if (length < .001)
                issue("Tramo nulo en " + key + ". Quite el punto repetido.",
                      {"zero-segment",prev,track,-1,{},{},{}});
            const auto r = .5*t.width;
            const auto border=[&](PcbPoint p) {return std::min({p.x,p.y,layout.width-p.x,layout.height-p.y});};
            const double before=border(prev), after=border(next);
            if (std::min(before,after) < r+.5)
                issue("Pista " + key + " a menos de 0,5 mm del borde.",
                      {"track-edge",before<=after ? prev : next,track,-1,{},{},{}});
            for (const auto& [id,pad] : pads) {
                if (!pad.placed || pad.net==a.net || (pad.frontOnly && t.layer=="B.Cu")) continue;
                // Test the rotated roundrect/oval on faces with copper.
                // A plated through-hole is an obstacle on both faces.
                const double clearance=r+pad.radius+gap-1.e-8;
                const auto x0=pad.point.x-pad.hx, x1=pad.point.x+pad.hx;
                const auto y0=pad.point.y-pad.hy, y1=pad.point.y+pad.hy;
                if (std::max(prev.x,next.x)<x0-clearance || std::min(prev.x,next.x)>x1+clearance ||
                    std::max(prev.y,next.y)<y0-clearance || std::min(prev.y,next.y)>y1+clearance) continue;
                const auto inBox=[&](PcbPoint p) {return p.x>=x0 && p.x<=x1 && p.y>=y0 && p.y<=y1;};
                const auto touches=[&](PcbPoint p,PcbPoint q) {return traceDistance(prev,next,p,q)<clearance;};
                if ((pad.hx==0 || pad.hy==0) ? touches({x0,y0},{x1,y1}) :
                    (inBox(prev) || inBox(next) || touches({x0,y0},{x0,y1}) || touches({x1,y0},{x1,y1}) ||
                     touches({x0,y0},{x1,y0}) || touches({x0,y1},{x1,y1})))
                    issue("Pista " + key + " demasiado cerca de " + id + ". Rodee ese pad.",
                          {"track-pad",pad.point,track,-1,id,{},{}});
            }
            for (const auto& seg : segments)
                if (seg.layer == t.layer && seg.net != a.net &&
                    traceDistance(prev,next,seg.a,seg.b) < r+seg.r+gap-1.e-8)
                    issue(t.layer + ": " + key + " interfiere con " + seg.key + ". Cambie de cara o recorra otro camino.",
                          {"track-track",traceMarker(prev,next,seg.a,seg.b),track,seg.track,{},{},{}});
            segments.push_back({prev,next,t.layer,a.net,key,r,track});
            review.copperLength += length;
            prev = next;
        };
        for (auto p : t.bends) line(p);
        line(b.point);
        copper.unite(t.from,t.to);
    }
    // Count joins still needed, not wires drawn in the schematic. Repeated
    // branches, stars and cyclic nets therefore don't inflate completion.
    for (const auto& [net,keys] : nets) {
        if (keys.size()==1) ++review.singletonNets;
        std::map<std::string,std::string> groups;
        for (const auto& key : keys) {
            auto& rep = groups[copper.find(key)];
            if (rep.empty() || (!pads.at(rep).placed && pads.at(key).placed)) rep = key;
        }
        std::string first;
        for (const auto& [root,key] : groups)
            if (first.empty() || (!pads.at(first).placed && pads.at(key).placed)) first=key;
        for (const auto& [root,key] : groups) if (first != key) {
            review.airwires.emplace_back(first,key);
            ++review.unrouted;
        }
    }
    return review;
}

static std::string emitKiCadPcb(
    const lab::LabBenchState& st,
    const std::string& title,
    const std::map<std::string, std::string>& footprints,
    int copperLayers, const PcbLayout* manual) {
    const int nLayers = (copperLayers >= 8) ? 8 : (copperLayers >= 6) ? 6 : (copperLayers >= 4) ? 4 : 2;
    const PcbStackup stackup = standardFr4Stackup(nLayers, 4.4, 0.02);
    const ResolvedBench rb = resolvePcbBench(st, footprints);
    UuidGen ug;

    // Assign integer net indices (0 = unconnected "", 1..N = named electrical nets)
    std::map<std::string, int> canonToNetId;
    std::map<int, std::string> netIdToName;
    std::vector<std::pair<int, std::string>> netTable;
    netTable.emplace_back(0, "");
    int nextNetId = 1;
    for (const auto& [cn, net] : rb.nets) {
        const int nid = nextNetId++;
        canonToNetId[cn] = nid;
        netIdToName[nid] = net.label;
        netTable.emplace_back(nid, net.label);
    }

    // Collect all placeable devices (wired sources as 2-pin headers + bench components)
    std::vector<const ResolvedDevice*> devices;
    devices.reserve(rb.sources.size() + rb.comps.size());
    for (const auto& s : rb.sources) devices.push_back(&s);
    for (const auto& c : rb.comps) devices.push_back(&c);

    // Compute collision-free placement grid honoring each footprint's physical pad pitch,
    // with dynamically sized per-column vertical routing corridors.
    const std::size_t nDevs = devices.size();
    const std::size_t cols = std::max<std::size_t>(1, std::min<std::size_t>(4, nDevs));
    const std::size_t rows = (nDevs + cols - 1) / cols;
    const double originX = 100.0;
    const double originY = 80.0;

    std::map<int, int> netPadCount;
    std::vector<int> colRoutedPads(cols, 0);
    std::vector<PadGeomSpec> devGeom(nDevs);
    double maxDeviceSpanX = 2.54;
    std::size_t maxPinsPerDev = 2;
    for (std::size_t i = 0; i < nDevs; ++i) {
        const auto* dev = devices[i];
        const auto fpName = pcbFootprintName(*dev);
        // Use the installed KiCad DO-41 copper/drill profile in auto mode too.
        // Keep padGeomForFp(false) unchanged for .tecpcb v1 fingerprints.
        const bool exactDo41=fpName=="Diode_THT:D_DO-41_SOD81_P10.16mm_Horizontal";
        devGeom[i] = padGeomForFp(fpName,manual!=nullptr || exactDo41 || fpName==sot23Footprint);
        const std::size_t nPins = std::max<std::size_t>(1, dev->pins.size());
        maxPinsPerDev = std::max(maxPinsPerDev, nPins);
        maxDeviceSpanX = std::max(maxDeviceSpanX, static_cast<double>(nPins - 1) * devGeom[i].pitchX);
        for (const auto& pin : dev->pins) {
            if (!pin.disconnected && !pin.canonNet.empty()) {
                netPadCount[canonToNetId[pin.canonNet]]++;
            }
        }
    }
    const double pitchY = std::max(20.32, 2.54 + static_cast<double>(maxPinsPerDev) * 1.27 + 6.35);
    int routedNetCount = 0;
    for (const auto& [nid, cnt] : netPadCount) {
        if (cnt >= 2) ++routedNetCount;
    }
    for (std::size_t i = 0; i < nDevs; ++i) {
        const auto* dev = devices[i];
        const std::size_t col = i % cols;
        for (const auto& pin : dev->pins) {
            if (!pin.disconnected && !pin.canonNet.empty()) {
                const int nid = canonToNetId[pin.canonNet];
                if (netPadCount[nid] >= 2) colRoutedPads[col]++;
            }
        }
    }
    int maxColLanes = 1;
    for (int cnt : colRoutedPads) maxColLanes = std::max(maxColLanes, cnt);
    const double corridorOffsetX = maxDeviceSpanX + 3.81;
    const double laneStepX = 1.524; // 60 mil -> >0.7 mm clearance between 0.8 mm vias
    const double pitchX = std::max(25.4, corridorOffsetX + static_cast<double>(maxColLanes) * laneStepX + 3.81);

    std::map<std::string, PcbPlacement> positions;
    std::map<std::string, std::pair<PcbPoint,int>> manualPads;
    if (manual) {
        for (const auto& p : manual->placements) positions.emplace(p.ref,p);
    }
    const double boardLeft = manual ? 0.0 : originX - 8.89;
    const double boardTop = manual ? 0.0 : originY - 8.89;
    const double boardRight = manual ? manual->width : originX + static_cast<double>(cols) * pitchX + 5.08;
    const double channelStartY = originY + static_cast<double>(std::max<std::size_t>(1, rows)) * pitchY + 2.54;
    const double boardBottom = manual ? manual->height : channelStartY + static_cast<double>(routedNetCount + 2) * 1.524 + 5.08;

    struct PadAnchor {
        int netId = 0;
        std::size_t col = 0;
        std::size_t pinIdx = 0;
        std::size_t devPinCount = 1;
        double x = 0.0;
        double y = 0.0;
        double rowY = 0.0;
    };
    std::map<int, std::vector<PadAnchor>> netAnchors;
    std::ostringstream fpSs;

    for (std::size_t i = 0; i < nDevs; ++i) {
        const ResolvedDevice& dev = *devices[i];
        const PadGeomSpec& pg = devGeom[i];
        const std::size_t r = i / cols;
        const std::size_t c = i % cols;
        const auto place = manual ? positions.at(dev.ref)
            : PcbPlacement{dev.ref,originX + static_cast<double>(c) * pitchX,
                           originY + static_cast<double>(r) * pitchY,0};
        const double fx = place.x;
        const double fy = place.y;
        const std::string rotation = place.turn ? " " + std::to_string(-90 * place.turn) : "";
        const std::string fpFull = pcbFootprintName(dev);
        // Use board-local footprint ID (strip library prefix) so standalone `.kicad_pcb`
        // passes `kicad-cli pcb drc --severity-all` with 0 lib_footprint_issues warnings,
        // while preserving full library provenance in `(descr ...)`.
        const auto colonPos = fpFull.find(':');
        const std::string fpLocal = (colonPos != std::string::npos && colonPos + 1 < fpFull.size())
            ? fpFull.substr(colonPos + 1)
            : fpFull;
        const std::size_t nPins = std::max<std::size_t>(1, dev.pins.size());
        const double spanX = static_cast<double>(nPins - 1) * pg.pitchX;
        const double topY = pg.sot23 ? padSite(pg,2,"3").y : 0.;

        fpSs << "\t(footprint \"" << sexpEscape(fpLocal) << "\"\n"
             << "\t\t(layer \"F.Cu\")\n"
             << "\t\t(uuid \"" << ug.next("fp:" + dev.ref) << "\")\n"
             << "\t\t(at " << fmtCoord(fx) << " " << fmtCoord(fy) << rotation << ")\n"
             << "\t\t(descr \"" << (manual ? (pg.drill>0. ? "Educational THT carrier; verify package: " : "Educational SMD carrier; verify package: ") : "") << sexpEscape(fpFull) << "\")\n"
             << "\t\t(property \"Reference\" \"" << sexpEscape(dev.ref) << "\"\n"
             << "\t\t\t(at " << fmtCoord(spanX * 0.5) << " " << fmtCoord(topY-3.2) << " 0)\n"
             << "\t\t\t(layer \"F.SilkS\")\n"
             << "\t\t\t(uuid \"" << ug.next("fpref:" + dev.ref) << "\")\n"
             << "\t\t\t(effects (font (size 1.0 1.0) (thickness 0.15)))\n"
             << "\t\t)\n"
             << "\t\t(property \"Value\" \"" << sexpEscape(dev.value) << "\"\n"
             << "\t\t\t(at " << fmtCoord(spanX * 0.5) << " " << fmtCoord(3.2+pg.padTwoY) << " 0)\n"
             << "\t\t\t(layer \"F.Fab\")\n"
             << "\t\t\t(uuid \"" << ug.next("fpval:" + dev.ref) << "\")\n"
             << "\t\t\t(effects (font (size 1.0 1.0) (thickness 0.15)))\n"
             << "\t\t)\n"
             << "\t\t(attr " << (pg.drill <= 0.0 ? "smd" : "through_hole") << ")\n"
             << "\t\t(fp_rect (start -1.6 " << fmtCoord(topY-1.8) << ") (end " << fmtCoord(spanX + 1.6) << " " << fmtCoord(1.8+pg.padTwoY) << ")\n"
             << "\t\t\t(stroke (width 0.12) (type solid)) (fill none) (layer \"F.Fab\")\n"
             << "\t\t\t(uuid \"" << ug.next("fpfab:" + dev.ref) << "\"))\n"
             << "\t\t(fp_rect (start -2.0 " << fmtCoord(topY-2.2) << ") (end " << fmtCoord(spanX + 2.0) << " " << fmtCoord(2.2+pg.padTwoY) << ")\n"
             << "\t\t\t(stroke (width 0.05) (type solid)) (fill none) (layer \"F.CrtYd\")\n"
             << "\t\t\t(uuid \"" << ug.next("fpcy:" + dev.ref) << "\"))\n";

        // Order physical PCB pads by ascending numeric pin number (so Pad "1" is always
        // at lx = 0 with roundrect pin-1 mark, including Diode/Zener/LED 1=K, 2=A).
        const auto padOrder = physicalPadOrder(dev);
        for (std::size_t slot = 0; slot < padOrder.size(); ++slot) {
            const ResolvedPin& pin = dev.pins[padOrder[slot]];
            const auto [lx,ly,rank] = padSite(pg,slot,pin.number);
            int nid = 0;
            std::string netName;
            if (!pin.disconnected && !pin.canonNet.empty()) {
                auto it = canonToNetId.find(pin.canonNet);
                if (it != canonToNetId.end()) {
                    nid = it->second;
                    netName = pin.netLabel;
                }
            }
            const bool mark = pg.corner<.5 && (pin.number == "1" || slot == 0);
            const char* shape = mark ? (pg.corner==0. ? "rect" : "roundrect") :
                                       (std::fabs(pg.padW - pg.padH)>1e-3 ? "oval" : "circle");
            if (pg.drill <= 0.0) {
                fpSs << "\t\t(pad \"" << sexpEscape(pin.number) << "\" smd roundrect"
                     << " (at " << fmtCoord(lx) << " " << fmtCoord(ly) << rotation << ") (size "
                     << fmtCoord(pg.padW) << " " << fmtCoord(pg.padH) << ")"
                     << " (layers \"F.Cu\" \"F.Paste\" \"F.Mask\") (roundrect_rratio 0.25)";
            } else {
                fpSs << "\t\t(pad \"" << sexpEscape(pin.number) << "\" thru_hole " << shape
                     << " (at " << fmtCoord(lx) << " " << fmtCoord(ly) << rotation << ") (size "
                     << fmtCoord(pg.padW) << " " << fmtCoord(pg.padH) << ") (drill " << fmtCoord(pg.drill) << ")"
                     << " (layers \"*.Cu\" \"*.Mask\")";
                if (mark && pg.corner>0.) fpSs << " (roundrect_rratio " << trimDouble(pg.corner,6) << ")";
            }
            fpSs << " (net " << nid << " \"" << sexpEscape(netName) << "\")"
                 << " (uuid \"" << ug.next("pad:" + dev.ref + ":" + pin.number) << "\"))\n";
            if (manual) {
                manualPads[dev.ref + "." + pin.number] = {padPosition(place, lx, ly), nid};
            } else if (nid > 0) {
                netAnchors[nid].push_back({nid, c, rank, dev.pins.size(), fx + lx, fy + ly, fy});
            }
        }
        fpSs << "\t)\n";
    }

    // Collision-free 2-layer Manhattan channel router:
    // 1. Each pad escapes down + right on F.Cu using inverted pin depth (leftmost pin drops deepest,
    //    rightmost turns shallowest) so zero escape segments cross any sibling pin stub.
    // 2. At its unique corridor X lane (laneX in the empty vertical channel right of its column),
    //    a via switches to B.Cu and drops straight down (zero pads in corridor, unique X per pad).
    // 3. At the net's dedicated bottom channel trackY, a via returns to F.Cu to join the horizontal trunk.
    std::ostringstream routeSs;
    auto emitSeg = [&](double x1, double y1, double x2, double y2, const char* layer, int nid, double width = .3) {
        if (std::fabs(x1 - x2) < 1e-6 && std::fabs(y1 - y2) < 1e-6) return;
        routeSs << "\t(segment (start " << fmtCoord(x1) << " " << fmtCoord(y1)
                << ") (end " << fmtCoord(x2) << " " << fmtCoord(y2)
                << ") (width " << fmtCoord(width) << ") (layer \"" << layer << "\") (net " << nid
                << ") (uuid \"" << ug.next("seg") << "\"))\n";
    };
    auto emitVia = [&](double x, double y, int nid) {
        routeSs << "\t(via (at " << fmtCoord(x) << " " << fmtCoord(y)
                << ") (size 0.8) (drill 0.4) (layers \"F.Cu\" \"B.Cu\") (net " << nid
                << ") (uuid \"" << ug.next("via") << "\"))\n";
    };

    // In manual mode netAnchors stays empty: we must never "help" by
    // adding the automatic router's segments on top of the user's design.
    if (manual) {
        for (const auto& track : manual->tracks) {
            auto [prev,nid] = manualPads.at(track.from);
            const auto step = [&](PcbPoint p) {
                emitSeg(prev.x, prev.y, p.x, p.y, track.layer.c_str(), nid, track.width);
                prev = p;
            };
            for (auto p : track.bends) step(p);
            step(manualPads.at(track.to).first);
        }
    }

    int trackIdx = 0;
    std::vector<int> colLaneCursor(cols, 0);
    auto isGroundNet = [&](int nid) -> bool {
        auto it = netIdToName.find(nid);
        if (it == netIdToName.end()) return false;
        const std::string& nm = it->second;
        return nm == "GND" || nm == "0";
    };
    auto isPowerNet = [&](int nid) -> bool {
        auto it = netIdToName.find(nid);
        if (it == netIdToName.end()) return false;
        const std::string& nm = it->second;
        return nm.find("PSU") != std::string::npos || nm.find("VCC") != std::string::npos ||
               nm.find("VDD") != std::string::npos || nm.find("+5V") != std::string::npos ||
               nm.find("+12V") != std::string::npos;
    };

    // On >=4-layer auto-routed boards, detect differential pairs and route them with controlled impedance
    // and length-matched serpentines via detectDifferentialPairs() + routeDifferentialPair(), and attempt
    // multilayer A* routing via routeMultilayerAStar() for 2-pad signal nets when cleanly feasible.
    std::set<int> diffPairHandledNets;
    if (!manual && nLayers >= 4 && !netAnchors.empty()) {
        std::vector<std::string> allNetNames;
        std::map<std::string, int> nameToNid;
        for (const auto& [nid, nm] : netIdToName) {
            if (!nm.empty()) { allNetNames.push_back(nm); nameToNid[nm] = nid; }
        }
        const auto detectedPairs = detectDifferentialPairs(allNetNames);
        const double h1 = (nLayers >= 8) ? 0.12 : 0.15;
        const double diffW = std::clamp(solveDiffMicrostripWidthMm(90.0, 0.20, h1, 0.035, 4.4), 0.20, 0.35);
        for (const auto& [np, nn] : detectedPairs) {
            const int pid = nameToNid.count(np) ? nameToNid.at(np) : 0;
            const int nid = nameToNid.count(nn) ? nameToNid.at(nn) : 0;
            if (!pid || !nid || !netAnchors.count(pid) || !netAnchors.count(nid)) continue;
            const auto& ap = netAnchors.at(pid);
            const auto& an = netAnchors.at(nid);
            if (ap.size() == 2 && an.size() == 2) {
                DiffPairRequest dpr;
                dpr.netPos = np; dpr.netNeg = nn; dpr.layer = "F.Cu";
                dpr.traceWidthMm = diffW; dpr.spacingMm = 0.20;
                dpr.startPx = ap[0].x; dpr.startPy = ap[0].y;
                dpr.endPx   = ap[1].x; dpr.endPy   = ap[1].y;
                dpr.startNx = an[0].x; dpr.startNy = an[0].y;
                dpr.endNx   = an[1].x; dpr.endNy   = an[1].y;
                dpr.maxSkewMm = 0.05;
                const auto dpRes = routeDifferentialPair(dpr);
                if (dpRes.ok && !dpRes.segments.empty()) {
                    for (const auto& seg : dpRes.segments) {
                        const int snid = (seg.netName == np) ? pid : nid;
                        emitSeg(seg.x1, seg.y1, seg.x2, seg.y2, seg.layer.c_str(), snid, seg.widthMm);
                    }
                    diffPairHandledNets.insert(pid);
                    diffPairHandledNets.insert(nid);
                }
            }
        }
    }

    for (const auto& [nid, anchors] : netAnchors) {
        if (anchors.size() < 2 || diffPairHandledNets.contains(nid)) continue;
        const int tIdx = trackIdx++;
        const double trackY = channelStartY + static_cast<double>(tIdx) * 1.524;
        const char* trunkLayer = "F.Cu";
        double trunkWidth = 0.30;
        if (nLayers >= 8) {
            if (isGroundNet(nid)) { trunkLayer = "In1.Cu"; trunkWidth = 0.35; }
            else if (isPowerNet(nid)) { trunkLayer = "In6.Cu"; trunkWidth = 0.35; }
            else {
                static constexpr const char* kSig8[4] = {"F.Cu", "In2.Cu", "In3.Cu", "In4.Cu"};
                trunkLayer = kSig8[tIdx % 4];
                const double zW = (tIdx % 4 == 0)
                    ? solveMicrostripWidthMm(50.0, 0.12, 0.035, 4.4)
                    : solveStriplineWidthMm(50.0, 0.435, 0.035, 4.4);
                trunkWidth = std::clamp(zW, 0.20, 0.35);
            }
        } else if (nLayers >= 6) {
            if (isGroundNet(nid)) { trunkLayer = "In1.Cu"; trunkWidth = 0.35; }
            else if (isPowerNet(nid)) { trunkLayer = "In4.Cu"; trunkWidth = 0.35; }
            else {
                static constexpr const char* kSig6[3] = {"F.Cu", "In2.Cu", "In3.Cu"};
                trunkLayer = kSig6[tIdx % 3];
                const double zW = (tIdx % 3 == 0)
                    ? solveMicrostripWidthMm(50.0, 0.15, 0.035, 4.4)
                    : solveStriplineWidthMm(50.0, 0.635, 0.035, 4.4);
                trunkWidth = std::clamp(zW, 0.20, 0.35);
            }
        } else if (nLayers >= 4) {
            if (isGroundNet(nid)) trunkLayer = "In1.Cu";
            else if (isPowerNet(nid) || (tIdx % 2 == 1)) trunkLayer = "In2.Cu";
            else trunkLayer = "F.Cu";
        }
        std::vector<double> trunkXs;
        trunkXs.reserve(anchors.size());

        for (const auto& a : anchors) {
            const int lane = colLaneCursor[a.col]++;
            const double colOriginX = originX + static_cast<double>(a.col) * pitchX;
            const double laneX = colOriginX + corridorOffsetX + static_cast<double>(lane) * laneStepX;
            const std::size_t invDepth = (a.devPinCount > a.pinIdx) ? (a.devPinCount - 1 - a.pinIdx) : 0;
            // Fan out triangular footprints relative to the same baseline;
            // otherwise the middle lane crosses the lower right pad.
            const double escapeY = a.rowY + 2.54 + static_cast<double>(invDepth) * 1.27;

            emitSeg(a.x, a.y, a.x, escapeY, "F.Cu", nid);
            emitSeg(a.x, escapeY, laneX, escapeY, "F.Cu", nid);
            emitVia(laneX, escapeY, nid);
            emitSeg(laneX, escapeY, laneX, trackY, "B.Cu", nid);
            emitVia(laneX, trackY, nid);
            trunkXs.push_back(laneX);
        }
        std::sort(trunkXs.begin(), trunkXs.end());
        if (trunkXs.size() >= 2 && trunkXs.back() - trunkXs.front() > 1e-6) {
            bool routedWithAStar = false;
            if (!manual && nLayers >= 4 && !isGroundNet(nid) && !isPowerNet(nid)) {
                // Verify multilayer A* clearance path across the trunk corridor on the assigned stackup
                const double bW = std::max(10.0, trunkXs.back() - trunkXs.front() + 8.0);
                const std::vector<std::string> sigLayers = {trunkLayer};
                std::vector<RouterNetRequest> reqs;
                reqs.push_back({netIdToName[nid], 4.0, 4.0, 4.0 + (trunkXs.back() - trunkXs.front()), 4.0, 0, 0, trunkWidth});
                const auto mlRes = routeMultilayerAStar(bW, 8.0, 1.0, sigLayers, {}, reqs, 4.0);
                if (mlRes.ok && !mlRes.segments.empty()) {
                    const double ox = trunkXs.front() - 4.0;
                    const double oy = trackY - 4.0;
                    for (const auto& seg : mlRes.segments) {
                        emitSeg(ox + seg.x1, oy + seg.y1, ox + seg.x2, oy + seg.y2, seg.layer.c_str(), nid, seg.widthMm);
                    }
                    routedWithAStar = true;
                }
            }
            if (!routedWithAStar) {
                emitSeg(trunkXs.front(), trackY, trunkXs.back(), trackY, trunkLayer, nid, trunkWidth);
            }
        }
    }

    std::ostringstream pcb;
    pcb << "(kicad_pcb\n"
        << "\t(version 20241229)\n"
        << "\t(generator \"tec_el2110_cpp23\")\n"
        << "\t(generator_version \"10.0\")\n"
        << "\t(general\n"
        << "\t\t(thickness 1.6)\n"
        << "\t\t(legacy_teardrops no)\n"
        << "\t)\n"
        << "\t(paper \"A4\")\n"
        << "\t(title_block\n"
        << "\t\t(title \"" << sexpEscape(title.empty() ? "EL-2110 PCB" : title) << "\")\n"
        << "\t\t(company \"EL-2110 Electronics Lab\")\n"
        << "\t)\n"
        << "\t(layers\n"
        << "\t\t(0 \"F.Cu\" signal)\n";
    for (int inner = 1; inner <= nLayers - 2; ++inner) {
        pcb << "\t\t(" << inner << " \"In" << inner << ".Cu\" signal)\n";
    }
    pcb << "\t\t(31 \"B.Cu\" signal)\n";
    if (std::any_of(devGeom.begin(),devGeom.end(),[](const auto& pg){ return pg.drill<=0.; }))
        pcb << "\t\t(35 \"F.Paste\" user)\n";
    pcb << "\t\t(36 \"B.SilkS\" user \"B.Silkscreen\")\n"
        << "\t\t(37 \"F.SilkS\" user \"F.Silkscreen\")\n"
        << "\t\t(38 \"B.Mask\" user)\n"
        << "\t\t(39 \"F.Mask\" user)\n"
        << "\t\t(44 \"Edge.Cuts\" user)\n"
        << "\t\t(46 \"B.CrtYd\" user \"B.Courtyard\")\n"
        << "\t\t(47 \"F.CrtYd\" user \"F.Courtyard\")\n"
        << "\t\t(48 \"B.Fab\" user)\n"
        << "\t\t(49 \"F.Fab\" user)\n"
        << "\t)\n"
        << "\t(setup\n";
    if (nLayers >= 4) {
        // KiCad 10 stackup (1.600 mm total for 4/6/8 copper layers from pcb_impedance::standardFr4Stackup)
        pcb << "\t\t(stackup\n"
            << "\t\t\t(layer \"F.SilkS\" (type \"Top Silk Screen\"))\n";
        for (const auto& sl : stackup.layers) {
            pcb << "\t\t\t(layer \"" << sl.name << "\" (type \"" << sl.type << "\") (thickness "
                << fmtCoord(sl.thicknessMm) << ")";
            if (!sl.material.empty()) {
                pcb << " (material \"" << sl.material << "\") (epsilon_r "
                    << fmtCoord(sl.er) << ") (loss_tangent " << fmtCoord(sl.lossTangent) << ")";
            }
            pcb << ")\n";
        }
        pcb << "\t\t\t(layer \"B.SilkS\" (type \"Bottom Silk Screen\"))\n"
            << "\t\t\t(copper_finish \"HASL with lead-free solder\")\n"
            << "\t\t)\n";
    }
    pcb << "\t\t(pad_to_mask_clearance 0)\n"
        << "\t\t(allow_soldermask_bridges_in_footprints no)\n"
        << "\t\t(pcbplotparams\n"
        << "\t\t\t(layerselection 0x00010fc_ffffffff)\n"
        << "\t\t\t(plot_on_all_layers_selection 0x0000000_00000000)\n"
        << "\t\t\t(outputformat 1)\n"
        << "\t\t\t(mirror no)\n"
        << "\t\t\t(drillshape 1)\n"
        << "\t\t\t(scaleselection 1)\n"
        << "\t\t\t(outputdirectory \"\")\n"
        << "\t\t)\n"
        << "\t)\n";

    for (const auto& [nid, nname] : netTable) {
        pcb << "\t(net " << nid << " \"" << sexpEscape(nname) << "\")\n";
    }

    // Edge.Cuts closed rectangular board outline
    pcb << "\t(gr_rect (start " << fmtCoord(boardLeft) << " " << fmtCoord(boardTop)
        << ") (end " << fmtCoord(boardRight) << " " << fmtCoord(boardBottom)
        << ") (stroke (width 0.15) (type solid)) (fill none) (layer \"Edge.Cuts\")"
        << " (uuid \"" << ug.next("edge_cuts") << "\"))\n";

    pcb << fpSs.str() << routeSs.str();
    // Emit dedicated GND/PWR reference copper zones on >=4-layer boards (safely inset from Edge.Cuts)
    if (nLayers >= 4) {
        int gndNid = 0, pwrNid = 0;
        std::string gndName, pwrName;
        for (const auto& [nid, nm] : netTable) {
            if (nid <= 0) continue;
            if (!gndNid && isGroundNet(nid)) { gndNid = nid; gndName = nm; }
            else if (!pwrNid && isPowerNet(nid)) { pwrNid = nid; pwrName = nm; }
        }
        auto emitRefZone = [&](int nid, const std::string& netName, const char* layer) {
            const double zx0 = boardLeft + 1.5, zy0 = boardTop + 1.5;
            const double zx1 = boardRight - 1.5, zy1 = boardBottom - 1.5;
            if (zx1 <= zx0 + 2.0 || zy1 <= zy0 + 2.0) return;
            pcb << "\t(zone (net " << nid << ") (net_name \"" << sexpEscape(netName)
                << "\") (layer \"" << layer << "\") (uuid \"" << ug.next("zone") << "\")\n"
                << "\t\t(hatch edge 0.5)\n"
                << "\t\t(connect_pads (clearance 0.3))\n"
                << "\t\t(min_thickness 0.25)\n"
                << "\t\t(filled_areas_thickness no)\n"
                << "\t\t(fill yes (thermal_gap 0.3) (thermal_bridge_width 0.3))\n"
                << "\t\t(polygon (pts (xy " << fmtCoord(zx0) << " " << fmtCoord(zy0)
                << ") (xy " << fmtCoord(zx1) << " " << fmtCoord(zy0)
                << ") (xy " << fmtCoord(zx1) << " " << fmtCoord(zy1)
                << ") (xy " << fmtCoord(zx0) << " " << fmtCoord(zy1) << ")))\n"
                << "\t)\n";
        };
        if (gndNid > 0) emitRefZone(gndNid, gndName, "In1.Cu");
        if (pwrNid > 0) emitRefZone(pwrNid, pwrName, (nLayers >= 8) ? "In6.Cu" : (nLayers >= 6) ? "In4.Cu" : "In2.Cu");
    }
    pcb << ")\n";
    return pcb.str();
}

std::string exportBenchKiCadPcb(const lab::LabBenchState& st, const std::string& title,
                                const std::map<std::string, std::string>& footprints, int copperLayers) {
    return emitKiCadPcb(st, title, footprints, copperLayers, nullptr);
}

std::string exportControlledImpedanceKiCadPcb(int copperLayers, double targetZdiffOhms,
                                              double pairSpacingMm, const std::string& title,
                                              bool includeCopperZones, bool useRogers4350B) {
    const int nLayers = (copperLayers >= 8) ? 8 : 6;
    const double er = useRogers4350B ? 3.48 : 4.4;
    const PcbStackup stackup = useRogers4350B ? standardRogers4350BStackup(nLayers)
                                              : standardFr4Stackup(nLayers, er, 0.02);
    const double h1 = (nLayers >= 8) ? 0.12 : 0.15;
    // The requested gap is a lower bound for this demo board. Its launch
    // corridor fits a 2 mm edge gap; never silently narrow the trace below 0.20 mm.
    constexpr double minWidth = .20, maxWidth = .40, minGap = .20, maxGap = 2.0;
    if (!std::isfinite(targetZdiffOhms) || targetZdiffOhms <= 0.0 ||
        !std::isfinite(pairSpacingMm) || pairSpacingMm <= 0.0 || pairSpacingMm > maxGap)
        throw std::invalid_argument("Impedancia o separacion de par fuera del dominio del tablero");
    double diffGap = std::max(minGap, pairSpacingMm);
    const auto pair = [&](double width, double gap) {
        return calcDiffMicrostripImpedance(width, gap, h1, .035, er);
    };
    double diffW = std::clamp(solveDiffMicrostripWidthMm(targetZdiffOhms, diffGap, h1, .035, er),
                              minWidth, maxWidth);
    if (targetZdiffOhms > pair(minWidth, diffGap).zDiffOhms) {
        // Once width reaches its lower limit, increasing the edge gap raises
        // Zdiff monotonically. This preserves the manufacturing constraints.
        diffW = minWidth;
        double lo = diffGap, hi = maxGap;
        if (targetZdiffOhms > pair(diffW, hi).zDiffOhms)
            throw std::invalid_argument("Zdiff inalcanzable con el ancho y la separacion permitidos");
        for (int i = 0; i < 56; ++i) {
            const double mid = .5 * (lo + hi);
            if (pair(diffW, mid).zDiffOhms < targetZdiffOhms) lo = mid;
            else hi = mid;
        }
        diffGap = .5 * (lo + hi);
    }
    const auto nominalPair = pair(diffW, diffGap);
    if (!nominalPair.ok || std::fabs(nominalPair.zDiffOhms - targetZdiffOhms) > .02)
        throw std::invalid_argument("Zdiff inalcanzable con el ancho y la separacion permitidos");
    const double seW = std::clamp(solveMicrostripWidthMm(50.0, h1, 0.035, er), 0.20, 0.40);

    // 1. Route a length-matched differential pair on F.Cu (with intentional asymmetric launch to trigger serpentine)
    DiffPairRequest dpr;
    dpr.netPos = "DIFF_P";
    dpr.netNeg = "DIFF_N";
    dpr.layer = "F.Cu";
    dpr.traceWidthMm = diffW;
    dpr.spacingMm = diffGap;
    dpr.startPx = 10.0; dpr.startPy = 12.0;
    dpr.startNx = 10.0; dpr.startNy = 16.0;
    dpr.endPx = 42.0;   dpr.endPy = 12.0;
    dpr.endNx = 42.0;   dpr.endNy = 18.0; // +2 mm asymmetry -> serpentine adds +2 mm to shorter leg!
    dpr.maxSkewMm = 0.05;
    const DiffPairRouteResult dpRes = routeDifferentialPair(dpr);
    if (!dpRes.ok) throw std::runtime_error(dpRes.error);

    // 2. Route two single-ended nets using the multilayer A* router around a central obstacle
    std::vector<RouterObstacle> obs;
    obs.push_back({24.0, 22.0, 28.0, 34.0, 0, ""}); // F.Cu keepout forces via transition to inner layer!
    std::vector<RouterNetRequest> reqs;
    reqs.push_back({"CLK_50", 10.0, 26.0, 42.0, 26.0, 0, 0, seW});
    reqs.push_back({"DATA_50", 10.0, 30.0, 42.0, 30.0, 0, 0, seW});
    const MultilayerRouteResult mlRes = routeMultilayerAStar(55.0, 42.0, 1.0, stackup.copperLayerNames, obs, reqs, 4.0);

    UuidGen ug;
    std::ostringstream pcb;
    pcb << "(kicad_pcb\n"
        << "\t(version 20241229)\n"
        << "\t(generator \"lab_pcb_router_cpp23\")\n"
        << "\t(generator_version \"10.0\")\n"
        << "\t(general\n\t\t(thickness 1.6)\n\t\t(legacy_teardrops no)\n\t)\n"
        << "\t(paper \"A4\")\n"
        << "\t(title_block\n\t\t(title \"" << sexpEscape(title) << "\")\n"
        << "\t\t(comment 1 \"Zdiff modelo del tramo acoplado: " << fmtCoord(nominalPair.zDiffOhms)
        << " ohm; objetivo " << fmtCoord(targetZdiffOhms) << " ohm; ancho " << fmtCoord(diffW)
        << " mm; separacion " << fmtCoord(diffGap) << " mm; sin cotejo EM\")\n\t)\n"
        << "\t(layers\n\t\t(0 \"F.Cu\" signal)\n";
    for (int inner = 1; inner <= nLayers - 2; ++inner) {
        pcb << "\t\t(" << inner << " \"In" << inner << ".Cu\" signal)\n";
    }
    pcb << "\t\t(31 \"B.Cu\" signal)\n"
        << "\t\t(36 \"B.SilkS\" user \"B.Silkscreen\")\n"
        << "\t\t(37 \"F.SilkS\" user \"F.Silkscreen\")\n"
        << "\t\t(38 \"B.Mask\" user)\n\t\t(39 \"F.Mask\" user)\n"
        << "\t\t(44 \"Edge.Cuts\" user)\n\t\t(46 \"B.CrtYd\" user \"B.Courtyard\")\n"
        << "\t\t(47 \"F.CrtYd\" user \"F.Courtyard\")\n"
        << "\t\t(48 \"B.Fab\" user)\n\t\t(49 \"F.Fab\" user)\n\t)\n"
        << "\t(setup\n\t\t(stackup\n"
        << "\t\t\t(layer \"F.SilkS\" (type \"Top Silk Screen\"))\n";
    for (const auto& sl : stackup.layers) {
        pcb << "\t\t\t(layer \"" << sl.name << "\" (type \"" << sl.type << "\") (thickness "
            << fmtCoord(sl.thicknessMm) << ")";
        if (!sl.material.empty()) {
            pcb << " (material \"" << sl.material << "\") (epsilon_r "
                << fmtCoord(sl.er) << ") (loss_tangent " << fmtCoord(sl.lossTangent) << ")";
        }
        pcb << ")\n";
    }
    pcb << "\t\t\t(layer \"B.SilkS\" (type \"Bottom Silk Screen\"))\n"
        << "\t\t\t(copper_finish \"HASL with lead-free solder\")\n\t\t)\n"
        << "\t\t(pad_to_mask_clearance 0)\n\t\t(allow_soldermask_bridges_in_footprints no)\n\t)\n";

    const std::map<std::string, int> netIds = includeCopperZones
        ? std::map<std::string, int>{{"", 0}, {"DIFF_P", 1}, {"DIFF_N", 2}, {"CLK_50", 3}, {"DATA_50", 4}, {"GND", 5}, {"PWR_3V3", 6}}
        : std::map<std::string, int>{{"", 0}, {"DIFF_P", 1}, {"DIFF_N", 2}, {"CLK_50", 3}, {"DATA_50", 4}};
    for (const auto& [nm, id] : netIds) {
        pcb << "\t(net " << id << " \"" << nm << "\")\n";
    }
    // Edge.Cuts 55 x 42 mm board
    pcb << "\t(gr_rect (start 2 2) (end 53 40) (stroke (width 0.15) (type solid)) (fill none) (layer \"Edge.Cuts\") (uuid \""
        << ug.next("edge") << "\"))\n";

    auto emitPadFp = [&](const std::string& ref, double x, double y, const std::string& net) {
        const int nid = netIds.at(net);
        pcb << "\t(footprint \"Pad_D0.9mm\"\n"
            << "\t\t(layer \"F.Cu\")\n\t\t(uuid \"" << ug.next("fp") << "\")\n"
            << "\t\t(at " << fmtCoord(x) << " " << fmtCoord(y) << ")\n"
            << "\t\t(property \"Reference\" \"" << ref << "\" (at 0 -1.5 0) (layer \"F.SilkS\") (hide yes) (uuid \"" << ug.next("pr") << "\") (effects (font (size 0.8 0.8) (thickness 0.15))))\n"
            << "\t\t(property \"Value\" \"" << net << "\" (at 0 1.5 0) (layer \"F.Fab\") (hide yes) (uuid \"" << ug.next("pv") << "\") (effects (font (size 0.8 0.8) (thickness 0.15))))\n"
            << "\t\t(pad \"1\" smd circle (at 0 0) (size 0.9 0.9) (layers \"F.Cu\" \"F.Mask\") (net " << nid << " \"" << net << "\") (uuid \"" << ug.next("pd") << "\"))\n"
            << "\t)\n";
    };
    emitPadFp("J1", dpr.startPx, dpr.startPy, "DIFF_P");
    emitPadFp("J2", dpr.startNx, dpr.startNy, "DIFF_N");
    emitPadFp("J3", dpr.endPx,   dpr.endPy,   "DIFF_P");
    emitPadFp("J4", dpr.endNx,   dpr.endNy,   "DIFF_N");
    emitPadFp("J5", 10.0, 26.0, "CLK_50");
    emitPadFp("J6", 42.0, 26.0, "CLK_50");
    emitPadFp("J7", 10.0, 30.0, "DATA_50");
    emitPadFp("J8", 42.0, 30.0, "DATA_50");

    for (const auto& seg : dpRes.segments) {
        pcb << "\t(segment (start " << fmtCoord(seg.x1) << " " << fmtCoord(seg.y1)
            << ") (end " << fmtCoord(seg.x2) << " " << fmtCoord(seg.y2)
            << ") (width " << fmtCoord(seg.widthMm) << ") (layer \"" << seg.layer
            << "\") (net " << netIds.at(seg.netName) << ") (uuid \"" << ug.next("dseg") << "\"))\n";
    }
    for (const auto& seg : mlRes.segments) {
        pcb << "\t(segment (start " << fmtCoord(seg.x1) << " " << fmtCoord(seg.y1)
            << ") (end " << fmtCoord(seg.x2) << " " << fmtCoord(seg.y2)
            << ") (width " << fmtCoord(seg.widthMm) << ") (layer \"" << seg.layer
            << "\") (net " << netIds.at(seg.netName) << ") (uuid \"" << ug.next("mseg") << "\"))\n";
    }
    for (const auto& v : mlRes.vias) {
        pcb << "\t(via (at " << fmtCoord(v.x) << " " << fmtCoord(v.y)
            << ") (size " << fmtCoord(v.diameterMm) << ") (drill " << fmtCoord(v.drillMm)
            << ") (layers \"F.Cu\" \"B.Cu\") (net " << netIds.at(v.netName)
            << ") (uuid \"" << ug.next("mvia") << "\"))\n";
    }
    if (includeCopperZones) {
        // GND (Y=5.0) & PWR_3V3 (Y=8.5) reference planes with thermal reliefs and stitching vias
        // cleanly separated (>= 2.5 mm) from each other, Edge.Cuts ([2,2]..[53,40]), DIFF_P/N (Y=12..18),
        // and CLK_50/DATA_50 (Y=22..34).
        const std::string pwrLayer = (nLayers >= 8) ? "In6.Cu" : "In4.Cu";
        emitPadFp("J_GND1", 6.0, 5.0, "GND");
        emitPadFp("J_GND2", 49.0, 5.0, "GND");
        emitPadFp("J_PWR1", 12.0, 8.5, "PWR_3V3");
        emitPadFp("J_PWR2", 43.0, 8.5, "PWR_3V3");
        for (double vx : {6.0, 49.0}) {
            pcb << "\t(via (at " << fmtCoord(vx) << " 5) (size 0.8) (drill 0.4) (layers \"F.Cu\" \"B.Cu\") (net 5) (uuid \"" << ug.next("gvia") << "\"))\n";
        }
        for (double vx : {12.0, 43.0}) {
            pcb << "\t(via (at " << fmtCoord(vx) << " 8.5) (size 0.8) (drill 0.4) (layers \"F.Cu\" \"B.Cu\") (net 6) (uuid \"" << ug.next("pvia") << "\"))\n";
        }
        pcb << "\t(segment (start 6 5) (end 49 5) (width 0.5) (layer \"In1.Cu\") (net 5) (uuid \"" << ug.next("gseg") << "\"))\n";
        pcb << "\t(segment (start 12 8.5) (end 43 8.5) (width 0.5) (layer \"" << pwrLayer << "\") (net 6) (uuid \"" << ug.next("pseg") << "\"))\n";
        auto emitZone = [&](int nid, const std::string& netName, const std::string& layer, double x0, double y0, double x1, double y1) {
            pcb << "\t(zone (net " << nid << ") (net_name \"" << netName << "\") (layer \"" << layer << "\") (uuid \"" << ug.next("zone") << "\")\n"
                << "\t\t(hatch edge 0.5)\n"
                << "\t\t(connect_pads (clearance 0.3))\n"
                << "\t\t(min_thickness 0.25)\n"
                << "\t\t(filled_areas_thickness no)\n"
                << "\t\t(fill yes (thermal_gap 0.3) (thermal_bridge_width 0.3))\n"
                << "\t\t(polygon (pts (xy " << fmtCoord(x0) << " " << fmtCoord(y0) << ") (xy " << fmtCoord(x1) << " " << fmtCoord(y0)
                << ") (xy " << fmtCoord(x1) << " " << fmtCoord(y1) << ") (xy " << fmtCoord(x0) << " " << fmtCoord(y1) << ")))\n"
                << "\t\t(filled_polygon (layer \"" << layer << "\") (pts (xy " << fmtCoord(x0) << " " << fmtCoord(y0) << ") (xy " << fmtCoord(x1) << " " << fmtCoord(y0)
                << ") (xy " << fmtCoord(x1) << " " << fmtCoord(y1) << ") (xy " << fmtCoord(x0) << " " << fmtCoord(y1) << ")))\n"
                << "\t)\n";
        };
        emitZone(5, "GND", "In1.Cu", 4.0, 3.5, 51.0, 6.5);
        emitZone(6, "PWR_3V3", pwrLayer, 10.0, 7.5, 45.0, 9.5);
    }
    pcb << ")\n";
    return pcb.str();
}

std::vector<KiCadFootprintOption> supportedSmdFootprints() {
    return {
        {"R", "Resistor_SMD:R_0805_2012Metric", "1=A, 2=B (SMD 0805 2012 Metric)"},
        {"C", "Capacitor_SMD:C_0805_2012Metric", "1=A, 2=B (SMD 0805 2012 Metric)"},
        {"BJT_NPN", "Package_TO_SOT_SMD:SOT-23", "1=B, 2=E, 3=C (SOT-23 JEDEC)"},
        {"BJT_PNP", "Package_TO_SOT_SMD:SOT-23", "1=B, 2=E, 3=C (SOT-23 JEDEC)"},
        {"NMOS", "Package_TO_SOT_SMD:SOT-23", "1=G, 2=S, 3=D (SOT-23 JEDEC)"},
        {"OPAMP", "Package_SO:SOIC-8_3.9x4.9mm_P1.27mm", "1-8 DIP/SOIC-8 standard op-amp pinout"},
        {"NE555", "Package_SO:SOIC-8_3.9x4.9mm_P1.27mm", "1-8 DIP/SOIC-8 timer pinout"}
    };
}

std::vector<std::pair<std::string, std::string>> detectDifferentialPairs(
    const std::vector<std::string>& netNames) {
    std::set<std::string> netSet(netNames.begin(), netNames.end());
    std::vector<std::pair<std::string, std::string>> pairs;
    std::set<std::string> used;
    static constexpr std::array<std::pair<std::string_view, std::string_view>, 4> kSuffixes = {{
        {"_P", "_N"}, {"_DP", "_DN"}, {"+", "-"}, {"_POS", "_NEG"}
    }};
    for (const auto& nm : netNames) {
        if (used.contains(nm)) continue;
        for (const auto& [sp, sn] : kSuffixes) {
            if (nm.size() > sp.size() && nm.ends_with(sp)) {
                const std::string mate = nm.substr(0, nm.size() - sp.size()) + std::string(sn);
                if (netSet.contains(mate) && !used.contains(mate)) {
                    pairs.emplace_back(nm, mate);
                    used.insert(nm);
                    used.insert(mate);
                    break;
                }
            }
        }
    }
    return pairs;
}

std::string exportManualKiCadPcb(const lab::LabBenchState& st, const PcbLayout& layout,
                                 const std::map<std::string, std::string>& footprints,
                                 const std::string& title, int copperLayers) {
    const auto review = inspectPcbLayout(describeBenchPcb(st, footprints), layout);
    if (!review.ready())
        throw std::invalid_argument(review.issues.empty() ?
            "Faltan huellas por colocar o redes por trazar." : review.issues.front());
    return emitKiCadPcb(st, title, footprints, copperLayers, &layout);
}

GerberExportResult exportPcbGerberAndDrill(
    const lab::LabBenchState& st,
    const PcbLayout* manualLayout,
    const std::map<std::string, std::string>& footprints,
    const std::filesystem::path& outDir) {
    GerberExportResult res;
    try {
        const auto parts = describeBenchPcb(st, footprints);
        if (manualLayout) {
            const auto review=inspectPcbLayout(parts,*manualLayout);
            if (!review.ready())
                throw std::invalid_argument(review.issues.empty() ?
                    "Faltan huellas por colocar o redes por trazar." : review.issues.front());
        }
        std::error_code ec;
        std::filesystem::create_directories(outDir, ec);
        if (ec) { res.error = "No se pudo crear directorio Gerber: " + ec.message(); return res; }
        const double bw = manualLayout ? manualLayout->width : 80.0;
        const double bh = manualLayout ? manualLayout->height : 50.0;
        auto toGerberCoord = [](double mm) -> long long { return static_cast<long long>(std::llround(mm * 1000000.0)); };
        // Board coordinates grow down; Gerber and Excellon grow up. Flip
        // every layer at the same origin, otherwise SOT-23 is mirrored.
        const auto plotY = [&](double mm) { return -toGerberCoord(mm); };
        auto writeFile = [&](const std::string& name, const std::string& body) -> bool {
            const auto p = outDir / name;
            std::ofstream ofs(p, std::ios::binary | std::ios::trunc);
            if (!ofs) { res.error = "No se pudo escribir " + p.string(); return false; }
            ofs << body;
            res.filesWritten.push_back(p.string());
            return true;
        };
        auto gerberHeader = [](const char* layerName) {
            std::ostringstream g;
            g << "G04 Lab PCB RS-274X Gerber — " << layerName << "*\n"
              << "%FSLAX46Y46*%\n"
              << "%MOMM*%\n"
              << "%ADD10C,0.250000*%\n"
              << "%ADD11C,0.500000*%\n"
              << "%ADD12C,1.600000*%\n"
              << "%ADD13C,0.150000*%\n";
            return g.str();
        };
        std::ostringstream fCu, bCu, edge, silk, drl;
        fCu << gerberHeader("F.Cu");
        bCu << gerberHeader("B.Cu");
        std::map<std::string, PcbPlacement> placeMap;
        if (manualLayout)
            for (const auto& pl : manualLayout->placements) placeMap[pl.ref] = pl;
        int nextCode=14;
        std::map<std::string,int> frontPads;
        std::map<std::pair<double,double>,int> smdCodes;
        for (const auto& part : parts) {
            if (part.drill>0.) continue;
            const bool rotated=placeMap.contains(part.ref) && (placeMap.at(part.ref).turn%2);
            const auto w=rotated ? part.padHeight : part.padWidth;
            const auto h=rotated ? part.padWidth : part.padHeight;
            const auto [it,added]=smdCodes.try_emplace(std::pair{w,h},nextCode);
            frontPads.emplace(part.ref,it->second);
            if (!added) continue;
            // Two overlapping rectangles + four circles form one solid
            // roundrect, with the same radius as the KiCad front pad.
            const auto radius=.25*std::min(w,h);
            const auto dx=w*.5-radius, dy=h*.5-radius;
            fCu << "%AMSmd" << nextCode << "*\n"
                << "21,1," << fmtCoord(2*dx) << "," << fmtCoord(h) << ",0,0,0*\n"
                << "21,1," << fmtCoord(w) << "," << fmtCoord(2*dy) << ",0,0,0*\n";
            for (double x : {-dx,dx}) for (double y : {-dy,dy})
                fCu << "1,1," << fmtCoord(2*radius) << "," << fmtCoord(x) << "," << fmtCoord(y) << ",0*\n";
            fCu << "%\n%ADD" << nextCode << "Smd" << nextCode << "*%\n";
            ++nextCode;
        }
        std::map<double,int> traceCodes{{.25,10},{.50,11}};
        if (manualLayout) for (const auto& tr : manualLayout->tracks) {
            if (!traceCodes.try_emplace(tr.width,nextCode).second) continue;
            for (auto* copper : {&fCu,&bCu})
                *copper << "%ADD" << nextCode << "C," << fmtCoord(tr.width) << "*%\n";
            ++nextCode;
        }
        edge << gerberHeader("Edge.Cuts") << "D13*\n";
        silk << gerberHeader("F.SilkS") << "D13*\n";
        drl << "M48\nMETRIC,TZ\nT1C0.850\nT2C0.400\n%\nG90\nG05\nT1\n";

        // Board outline on Edge.Cuts
        const long long x0 = toGerberCoord(0.0), y0 = toGerberCoord(0.0);
        const long long x1 = toGerberCoord(bw), y1 = plotY(bh);
        edge << "X" << x0 << "Y" << y0 << "D02*\n"
             << "X" << x1 << "Y" << y0 << "D01*\n"
             << "X" << x1 << "Y" << y1 << "D01*\n"
             << "X" << x0 << "Y" << y1 << "D01*\n"
             << "X" << x0 << "Y" << y0 << "D01*\nM02*\n";

        // Pads & drill hits
        std::map<std::string, PcbPoint> padPos;
        int idx = 0;
        bCu << "D12*\n";
        for (const auto& part : parts) {
            PcbPlacement pl{part.ref, 12.0 + (idx % 4) * 16.0, 12.0 + (idx / 4) * 14.0, 0};
            if (auto it = placeMap.find(part.ref); it != placeMap.end()) pl = it->second;
            ++idx;
            fCu << "D" << (part.drill>0. ? 12 : frontPads.at(part.ref)) << "*\n";
            double left=pl.x,right=pl.x,top=pl.y,bottom=pl.y;
            for (std::size_t pi = 0; pi < part.pads.size(); ++pi) {
                const auto& pad = part.pads[pi];
                const PcbPoint pt = padPosition(pl, pad.localX(pi,part.pitch), pad.offsetY);
                left=std::min(left,pt.x); right=std::max(right,pt.x);
                top=std::min(top,pt.y); bottom=std::max(bottom,pt.y);
                const double px = pt.x;
                const double py = pt.y;
                padPos[part.ref + "." + pad.number] = pt;
                const long long gx = toGerberCoord(px), gy = plotY(py);
                fCu << "X" << gx << "Y" << gy << "D03*\n";
                if (part.drill > 0.0) {
                    bCu << "X" << gx << "Y" << gy << "D03*\n";
                    char dbuf[64];
                    std::snprintf(dbuf, sizeof(dbuf), "X%.4fY%.4f\n", px, -py);
                    drl << dbuf;
                    ++res.drillHits;
                }
            }
            // Silkscreen courtyard box
            const auto mx=pl.turn%2 ? 1.8 : 1.6, my=pl.turn%2 ? 1.6 : 1.8;
            const long long sx0 = toGerberCoord(left-mx), sy0 = plotY(top-my);
            const long long sx1 = toGerberCoord(right+mx), sy1 = plotY(bottom+my);
            silk << "X" << sx0 << "Y" << sy0 << "D02*\nX" << sx1 << "Y" << sy0 << "D01*\n"
                 << "X" << sx1 << "Y" << sy1 << "D01*\nX" << sx0 << "Y" << sy1 << "D01*\n"
                 << "X" << sx0 << "Y" << sy0 << "D01*\n";
        }
        // Tracks
        if (manualLayout) {
            for (const auto& tr : manualLayout->tracks) {
                if (!padPos.count(tr.from) || !padPos.count(tr.to)) continue;
                std::ostringstream& dst = (tr.layer == "B.Cu") ? bCu : fCu;
                dst << "D" << traceCodes.at(tr.width) << "*\n";
                PcbPoint prev = padPos.at(tr.from);
                dst << "X" << toGerberCoord(prev.x) << "Y" << plotY(prev.y) << "D02*\n";
                for (const auto& b : tr.bends) {
                    dst << "X" << toGerberCoord(b.x) << "Y" << plotY(b.y) << "D01*\n";
                }
                const PcbPoint endP = padPos.at(tr.to);
                dst << "X" << toGerberCoord(endP.x) << "Y" << plotY(endP.y) << "D01*\n";
            }
        }
        fCu << "M02*\n"; bCu << "M02*\n"; silk << "M02*\n"; drl << "M30\n";
        res.apertureCount = nextCode-10;
        if (!writeFile("F_Cu.gbr", fCu.str()) || !writeFile("B_Cu.gbr", bCu.str()) ||
            !writeFile("Edge_Cuts.gbr", edge.str()) || !writeFile("F_SilkS.gbr", silk.str()) ||
            !writeFile("board.drl", drl.str())) {
            return res;
        }
        res.ok = true;
    } catch (const std::exception& ex) {
        res.error = ex.what();
    }
    return res;
}

} // namespace lab::schematics
