// kicad_exporter.cpp — Real KiCad 10 (.kicad_sch S-expression) exporter and
// pure C++23 live 2D SVG schematic renderer for the TEC EL-2110 Electronics Lab Emulator.
// Standalone implementation (depends only on lab_circuit.h structs + C++23 STL).

#include "schematics/kicad_exporter.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <iomanip>
#include <map>
#include <optional>
#include <set>
#include <sstream>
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
    if (kind == "R" || kind == "LDR") return "R";
    if (kind == "NTC") return "TH";
    if (kind == "POT") return "RV";
    if (kind == "C" || kind == "CP") return "C";
    if (kind == "L") return "L";
    if (kind == "D" || kind == "ZENER" || kind == "LED") return "D";
    if (kind == "FUSE") return "F";
    if (kind == "SW") return "SW";
    if (kind == "BJT_NPN" || kind == "BJT_PNP" || kind == "NMOS") return "Q";
    if (kind == "OPAMP" || kind == "NE555" || kind == "LM3914" || kind == "GATE") return "U";
    if (kind == "PSU_CH1" || kind == "PSU_CH2" || kind == "GEN_CH1" || kind == "GEN_CH2") return "V";
    return "X";
}

std::string kicadLibIdForKind(const std::string& kind) {
    if (kind == "R") return "tec_el2110:R";
    if (kind == "C") return "tec_el2110:C";
    if (kind == "CP") return "tec_el2110:CP";
    if (kind == "L") return "tec_el2110:L";
    if (kind == "D") return "tec_el2110:D";
    if (kind == "ZENER") return "tec_el2110:D_Zener";
    if (kind == "LED") return "tec_el2110:LED";
    if (kind == "NTC") return "tec_el2110:Thermistor_NTC";
    if (kind == "LDR") return "tec_el2110:Photoresistor_LDR";
    if (kind == "FUSE") return "tec_el2110:Fuse";
    if (kind == "SW") return "tec_el2110:SW_SPST";
    if (kind == "POT") return "tec_el2110:R_Potentiometer";
    if (kind == "BJT_NPN") return "tec_el2110:Q_NPN_CBE";
    if (kind == "BJT_PNP") return "tec_el2110:Q_PNP_CBE";
    if (kind == "NMOS") return "tec_el2110:Q_NMOS_DGS";
    if (kind == "GATE") return "tec_el2110:Logic_Gate";
    if (kind == "OPAMP") return "tec_el2110:OpAmp";
    if (kind == "NE555") return "tec_el2110:NE555";
    if (kind == "LM3914") return "tec_el2110:LM3914";
    if (kind == "PSU_CH1" || kind == "PSU_CH2") return "tec_el2110:VSource_DC";
    if (kind == "GEN_CH1" || kind == "GEN_CH2") return "tec_el2110:VSource_AC";
    return "tec_el2110:Generic_2Pin";
}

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
    if (kind == "R") return formatOhms(nom);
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
    if (kind == "NMOS") return !c.subtype.empty() ? c.subtype : "2N7000";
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

ResolvedBench resolveBench(const lab::LabBenchState& st) {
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
    const bool genGndWired = isTermWired("GEN_GND");
    const bool psuCh1Wired = psuCh1PosWired || psuCh1NegWired;
    const bool psuCh2Wired = psuCh2PosWired || psuCh2NegWired;

    // Ensure terminals of wired sources are registered in UnionFind
    if (psuCh1Wired) { touchEndpoint("PSU_CH1_POS"); touchEndpoint("PSU_CH1_NEG"); }
    if (psuCh2Wired) { touchEndpoint("PSU_CH2_POS"); touchEndpoint("PSU_CH2_NEG"); }
    if (genOutWired) { touchEndpoint("GEN_OUT"); touchEndpoint("GEN_GND"); }
    if (gen2OutWired) { touchEndpoint("GEN2_OUT"); touchEndpoint("GEN_GND"); }

    // Reference ground determination (matches lab_circuit.cpp priority)
    std::string refCanon = "0";
    if (st.psu.mode == 1 && psuCh2NegWired) {
        refCanon = uf.find("PSU_CH2_NEG");
    } else if (psuCh1NegWired) {
        refCanon = uf.find("PSU_CH1_NEG");
    } else if (psuCh2NegWired) {
        refCanon = uf.find("PSU_CH2_NEG");
    } else if (genGndWired) {
        refCanon = uf.find("GEN_GND");
    } else if (allRawSeen.contains("0")) {
        refCanon = uf.find("0");
    } else if (allRawSeen.contains("GND")) {
        refCanon = uf.find("GND");
    } else if (allRawSeen.contains("ARD:GND")) {
        refCanon = uf.find("ARD:GND");
    } else if (allRawSeen.contains("PSU_GND")) {
        refCanon = uf.find("PSU_GND");
    }

    auto canonicalize = [&](const std::string& ep) -> std::string {
        if (ep.empty()) return {};
        std::string raw = localRawNetOfEndpoint(ep);
        if (raw.empty()) return {};
        std::string root = uf.find(raw);
        if (root == refCanon || root == "0" || root == "GND") return "0";
        return root;
    };

    // Group raw endpoints per canonical net for display naming & live voltage lookup
    std::map<std::string, std::set<std::string>> canonToRaw;
    for (const auto& raw : allRawSeen) {
        std::string root = uf.find(raw);
        std::string cn = (root == refCanon || root == "0" || root == "GND") ? std::string("0") : root;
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
        std::string base = sanitizeNetLabel(best);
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

    // 2. Add bench components
    for (const auto& c : st.comps) {
        const std::string kind = toUpperAscii(c.kind);
        ResolvedDevice d;
        d.isSource = false;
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
            pushPin("1", "C", c.a, discA);
            pushPin("2", "B", c.b, discB);
            pushPin("3", "E", c.c, false);
        } else if (kind == "NMOS") {
            pushPin("1", "D", c.a, discA);
            pushPin("2", "G", c.b, discB);
            pushPin("3", "S", c.c, false);
        } else if (kind == "GATE") {
            pushPin("1", "IN1", c.a, discA);
            pushPin("2", "IN2", c.b, discB);
            pushPin("3", "OUT", c.c, false);
        } else if (kind == "OPAMP") {
            pushPin("1", "+", c.a, discA);
            pushPin("2", "-", c.b, discB);
            pushPin("3", "OUT", c.c, false);
            pushPin("4", "V+", c.d, false);
            pushPin("5", "V-", c.e, false);
        } else if (kind == "NE555") {
            pushPin("1", "TRG", c.a, discA);
            pushPin("2", "THR", c.b, discB);
            pushPin("3", "OUT", c.c, false);
            pushPin("4", "VCC", c.d, false);
            pushPin("5", "GND", c.e, false);
        } else if (kind == "LM3914") {
            pushPin("1", "SIG", c.a, discA);
            pushPin("2", "REF", c.b, discB);
            pushPin("3", "LED", c.c, false);
            pushPin("4", "V+", c.d, false);
            pushPin("5", "V-", c.e, false);
        } else if (kind == "CP") {
            pushPin("1", "+", c.a, discA);
            pushPin("2", "-", c.b, discB);
        } else if (kind == "D" || kind == "ZENER" || kind == "LED") {
            pushPin("1", "A", c.a, discA);
            pushPin("2", "K", c.b, discB);
        } else {
            pushPin("1", "1", c.a, discA);
            pushPin("2", "2", c.b, discB);
        }

        rb.comps.push_back(std::move(d));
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
        s.pins = {{"1", "A", -5.08, 0.0, 0, 3.81}, {"2", "K", 5.08, 0.0, 180, 3.81}};
    } else if (libId == "tec_el2110:D_Zener") {
        s.defaultRef = "D";
        s.description = "Zener diode";
        s.graphicsBody =
            makePolyline({{-1.27, 1.778}, {1.27, 0.0}, {-1.27, -1.778}, {-1.27, 1.778}}, 0.254, "background") +
            makePolyline({{0.508, 2.286}, {1.27, 1.778}, {1.27, -1.778}, {2.032, -2.286}}, 0.305);
        s.pins = {{"1", "A", -5.08, 0.0, 0, 3.81}, {"2", "K", 5.08, 0.0, 180, 3.81}};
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
        s.pins = {{"1", "A", -5.08, 0.0, 0, 3.81}, {"2", "K", 5.08, 0.0, 180, 3.81}};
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
    } else if (libId == "tec_el2110:Q_NPN_CBE") {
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
            {"1", "C", 2.54, 5.08, 270, 2.54},
            {"2", "B", -5.08, 0.0, 0, 3.81},
            {"3", "E", 2.54, -5.08, 90, 2.54}
        };
        s.propOff = {5.08, -1.27, "left", 5.08, 1.27, "left"};
    } else if (libId == "tec_el2110:Q_PNP_CBE") {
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
            {"1", "C", 2.54, 5.08, 270, 2.54},
            {"2", "B", -5.08, 0.0, 0, 3.81},
            {"3", "E", 2.54, -5.08, 90, 2.54}
        };
        s.propOff = {5.08, -1.27, "left", 5.08, 1.27, "left"};
    } else if (libId == "tec_el2110:Q_NMOS_DGS") {
        s.defaultRef = "Q";
        s.description = "N-channel enhancement MOSFET";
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
            {"1", "D", 2.54, 5.08, 270, 2.54},
            {"2", "G", -5.08, 0.0, 0, 3.302},
            {"3", "S", 2.54, -5.08, 90, 2.54}
        };
        s.propOff = {5.08, -1.27, "left", 5.08, 1.27, "left"};
    } else if (libId == "tec_el2110:Logic_Gate") {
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
            {"1", "A", -7.62, 2.54, 0, 2.54},
            {"2", "B", -7.62, -2.54, 0, 2.54},
            {"3", "Y", 7.62, 0.0, 180, 3.81}
        };
        s.propOff = {0.0, -5.08, "", 0.0, 5.08, ""};
    } else if (libId == "tec_el2110:OpAmp") {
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
            {"1", "+", -7.62, 2.54, 0, 2.54},
            {"2", "-", -7.62, -2.54, 0, 2.54},
            {"3", "OUT", 7.62, 0.0, 180, 2.54},
            {"4", "V+", 0.0, 7.62, 270, 5.08},
            {"5", "V-", 0.0, -7.62, 90, 5.08}
        };
        s.propOff = {3.81, -5.08, "left", 3.81, 5.08, "left"};
    } else if (libId == "tec_el2110:NE555") {
        s.defaultRef = "U";
        s.description = "NE555 Precision Timer IC";
        s.hidePinNames = false;
        s.hidePinNumbers = false;
        s.pinNameOffset = 0.762;
        s.graphicsBody =
            makeRect(-6.35, 6.35, 6.35, -6.35, 0.254, "background") +
            makeArc(-1.27, 6.35, 0.0, 5.08, 1.27, 6.35, 0.203);
        s.pins = {
            {"1", "TRG", -10.16, 2.54, 0, 3.81},
            {"2", "THR", -10.16, -2.54, 0, 3.81},
            {"3", "OUT", 10.16, 0.0, 180, 3.81},
            {"4", "VCC", 0.0, 10.16, 270, 3.81},
            {"5", "GND", 0.0, -10.16, 90, 3.81}
        };
        s.propOff = {2.54, -8.89, "left", 2.54, 8.89, "left"};
    } else if (libId == "tec_el2110:LM3914") {
        s.defaultRef = "U";
        s.description = "LM3914 Dot/Bar Display Driver IC";
        s.hidePinNames = false;
        s.hidePinNumbers = false;
        s.pinNameOffset = 0.762;
        s.graphicsBody =
            makeRect(-6.35, 6.35, 6.35, -6.35, 0.254, "background") +
            makeArc(-1.27, 6.35, 0.0, 5.08, 1.27, 6.35, 0.203);
        s.pins = {
            {"1", "SIG", -10.16, 2.54, 0, 3.81},
            {"2", "REF", -10.16, -2.54, 0, 3.81},
            {"3", "LED", 10.16, 0.0, 180, 3.81},
            {"4", "V+", 0.0, 10.16, 270, 3.81},
            {"5", "V-", 0.0, -10.16, 90, 3.81}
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

    // 1. Check out->netVolts against any raw member or canonical/label key
    for (const auto& raw : net.rawMembers) {
        if (auto it = out->netVolts.find(raw); it != out->netVolts.end()) {
            return it->second;
        }
    }
    if (auto it = out->netVolts.find(net.canon); it != out->netVolts.end()) return it->second;
    if (auto it = out->netVolts.find(net.label); it != out->netVolts.end()) return it->second;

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
    if (k == "BJT_NPN" || k == "BJT_PNP" || k == "NMOS") {
        return {
            {cx + 14.0, cy - 30.0, 0.0, -1.0}, // C / D
            {cx - 30.0, cy, -1.0, 0.0},        // B / G
            {cx + 14.0, cy + 30.0, 0.0, +1.0}  // E / S
        };
    }
    if (k == "GATE") {
        return {
            {cx - 36.0, cy - 12.0, -1.0, 0.0},
            {cx - 36.0, cy + 12.0, -1.0, 0.0},
            {cx + 36.0, cy, +1.0, 0.0}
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
    if (k == "NE555" || k == "LM3914") {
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

void drawSvgDeviceSymbol(std::ostringstream& os, const ResolvedDevice& dev, double cx, double cy) {
    const bool faulted = !dev.failure.empty();
    const std::string stroke = faulted ? "#FF5B52" : "#E2E8F0";
    const std::string accent = faulted ? "#FF5B52" : "#38BDF8";
    const std::string& k = dev.kind;

    os << "<g class=\"sym\" data-ref=\"" << xmlEscape(dev.ref) << "\" data-kind=\"" << xmlEscape(k) << "\">\n";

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
    } else if (k == "R") {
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
    } else if (k == "D" || k == "ZENER" || k == "LED") {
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
        }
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
    } else if (k == "NMOS") {
        os << "  <circle cx=\"" << fmtSvgNum(cx + 3.0) << "\" cy=\"" << fmtSvgNum(cy) << "\" r=\"20\" fill=\"#132235\" stroke=\"#A78BFA\" stroke-width=\"2\"/>\n"
           << "  <line x1=\"" << fmtSvgNum(cx - 30.0) << "\" y1=\"" << fmtSvgNum(cy) << "\" x2=\"" << fmtSvgNum(cx - 9.0) << "\" y2=\"" << fmtSvgNum(cy) << "\" stroke=\"" << stroke << "\" stroke-width=\"2.2\"/>\n"
           << "  <line x1=\"" << fmtSvgNum(cx - 9.0) << "\" y1=\"" << fmtSvgNum(cy - 12.0) << "\" x2=\"" << fmtSvgNum(cx - 9.0) << "\" y2=\"" << fmtSvgNum(cy + 12.0) << "\" stroke=\"" << stroke << "\" stroke-width=\"2.5\"/>\n"
           << "  <line x1=\"" << fmtSvgNum(cx - 4.0) << "\" y1=\"" << fmtSvgNum(cy - 13.0) << "\" x2=\"" << fmtSvgNum(cx - 4.0) << "\" y2=\"" << fmtSvgNum(cy - 6.0) << "\" stroke=\"" << stroke << "\" stroke-width=\"2.5\"/>\n"
           << "  <line x1=\"" << fmtSvgNum(cx - 4.0) << "\" y1=\"" << fmtSvgNum(cy - 3.5) << "\" x2=\"" << fmtSvgNum(cx - 4.0) << "\" y2=\"" << fmtSvgNum(cy + 3.5) << "\" stroke=\"" << stroke << "\" stroke-width=\"2.5\"/>\n"
           << "  <line x1=\"" << fmtSvgNum(cx - 4.0) << "\" y1=\"" << fmtSvgNum(cy + 6.0) << "\" x2=\"" << fmtSvgNum(cx - 4.0) << "\" y2=\"" << fmtSvgNum(cy + 13.0) << "\" stroke=\"" << stroke << "\" stroke-width=\"2.5\"/>\n"
           << "  <polyline points=\"" << fmtSvgNum(cx - 4.0) << "," << fmtSvgNum(cy - 10.0) << " " << fmtSvgNum(cx + 14.0) << "," << fmtSvgNum(cy - 10.0) << " " << fmtSvgNum(cx + 14.0) << "," << fmtSvgNum(cy - 30.0) << "\" fill=\"none\" stroke=\"" << stroke << "\" stroke-width=\"2.2\"/>\n"
           << "  <polyline points=\"" << fmtSvgNum(cx - 4.0) << "," << fmtSvgNum(cy + 10.0) << " " << fmtSvgNum(cx + 14.0) << "," << fmtSvgNum(cy + 10.0) << " " << fmtSvgNum(cx + 14.0) << "," << fmtSvgNum(cy + 30.0) << "\" fill=\"none\" stroke=\"" << stroke << "\" stroke-width=\"2.2\"/>\n"
           << "  <polyline points=\"" << fmtSvgNum(cx - 4.0) << "," << fmtSvgNum(cy) << " " << fmtSvgNum(cx + 14.0) << "," << fmtSvgNum(cy) << " " << fmtSvgNum(cx + 14.0) << "," << fmtSvgNum(cy + 10.0) << "\" fill=\"none\" stroke=\"" << stroke << "\" stroke-width=\"1.8\"/>\n"
           << "  <polygon points=\"" << fmtSvgNum(cx - 3.5) << "," << fmtSvgNum(cy) << " " << fmtSvgNum(cx + 3.5) << "," << fmtSvgNum(cy - 4.0) << " " << fmtSvgNum(cx + 3.5) << "," << fmtSvgNum(cy + 4.0) << "\" fill=\"#A78BFA\"/>\n";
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
    } else if (k == "NE555" || k == "LM3914") {
        os << "  <line x1=\"" << fmtSvgNum(cx - 42.0) << "\" y1=\"" << fmtSvgNum(cy - 14.0) << "\" x2=\"" << fmtSvgNum(cx - 28.0) << "\" y2=\"" << fmtSvgNum(cy - 14.0) << "\" stroke=\"" << stroke << "\" stroke-width=\"2\"/>\n"
           << "  <line x1=\"" << fmtSvgNum(cx - 42.0) << "\" y1=\"" << fmtSvgNum(cy + 14.0) << "\" x2=\"" << fmtSvgNum(cx - 28.0) << "\" y2=\"" << fmtSvgNum(cy + 14.0) << "\" stroke=\"" << stroke << "\" stroke-width=\"2\"/>\n"
           << "  <line x1=\"" << fmtSvgNum(cx + 28.0) << "\" y1=\"" << fmtSvgNum(cy) << "\" x2=\"" << fmtSvgNum(cx + 42.0) << "\" y2=\"" << fmtSvgNum(cy) << "\" stroke=\"" << stroke << "\" stroke-width=\"2\"/>\n"
           << "  <line x1=\"" << fmtSvgNum(cx) << "\" y1=\"" << fmtSvgNum(cy - 38.0) << "\" x2=\"" << fmtSvgNum(cx) << "\" y2=\"" << fmtSvgNum(cy - 26.0) << "\" stroke=\"#F59E0B\" stroke-width=\"2\"/>\n"
           << "  <line x1=\"" << fmtSvgNum(cx) << "\" y1=\"" << fmtSvgNum(cy + 26.0) << "\" x2=\"" << fmtSvgNum(cx) << "\" y2=\"" << fmtSvgNum(cy + 38.0) << "\" stroke=\"#94A3B8\" stroke-width=\"2\"/>\n"
           << "  <rect x=\"" << fmtSvgNum(cx - 28.0) << "\" y=\"" << fmtSvgNum(cy - 26.0) << "\" width=\"56\" height=\"52\" rx=\"4\" fill=\"#162436\" stroke=\"#38BDF8\" stroke-width=\"2.2\"/>\n"
           << "  <path d=\"M " << fmtSvgNum(cx - 6.0) << " " << fmtSvgNum(cy - 26.0) << " A 6 6 0 0 0 " << fmtSvgNum(cx + 6.0) << " " << fmtSvgNum(cy - 26.0) << "\" fill=\"none\" stroke=\"#38BDF8\" stroke-width=\"1.6\"/>\n"
           << "  <text x=\"" << fmtSvgNum(cx) << "\" y=\"" << fmtSvgNum(cy + 3.0) << "\" fill=\"#E2E8F0\" font-size=\"10\" font-weight=\"700\" text-anchor=\"middle\">" << xmlEscape(k) << "</text>\n";
        const char* pL1 = (k == "NE555") ? "TRG" : "SIG";
        const char* pL2 = (k == "NE555") ? "THR" : "REF";
        const char* pR = (k == "NE555") ? "OUT" : "LED";
        os << "  <text x=\"" << fmtSvgNum(cx - 24.0) << "\" y=\"" << fmtSvgNum(cy - 11.0) << "\" fill=\"#94A3B8\" font-size=\"7.5\">" << pL1 << "</text>\n"
           << "  <text x=\"" << fmtSvgNum(cx - 24.0) << "\" y=\"" << fmtSvgNum(cy + 17.0) << "\" fill=\"#94A3B8\" font-size=\"7.5\">" << pL2 << "</text>\n"
           << "  <text x=\"" << fmtSvgNum(cx + 24.0) << "\" y=\"" << fmtSvgNum(cy + 3.0) << "\" fill=\"#94A3B8\" font-size=\"7.5\" text-anchor=\"end\">" << pR << "</text>\n";
    } else if (k == "GATE") {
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
    } else if (k == "BJT_NPN" || k == "BJT_PNP" || k == "NMOS") {
        refX = cx + 28.0; refY = cy - 4.0;
        valX = cx + 28.0; valY = cy + 12.0;
        anchor = "start";
    } else if (k == "OPAMP") {
        refX = cx + 16.0; refY = cy - 24.0;
        valX = cx + 16.0; valY = cy + 32.0;
        anchor = "start";
    } else if (k == "NE555" || k == "LM3914") {
        refX = cx + 14.0; refY = cy - 32.0;
        valX = cx + 14.0; valY = cy + 40.0;
        anchor = "start";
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
    const ResolvedBench rb = resolveBench(st);
    UuidGen ug;
    const std::string rootUuid = ug.next("root_sheet");
    const std::string sheetTitle = title.empty() ? "TEC EL-2110 Bench" : title;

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
        emitInstProp("Footprint", "", sx, sy, "", true);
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

            if (pi >= dev.pins.size() || dev.pins[pi].disconnected || dev.pins[pi].canonNet.empty()) {
                emitNoConnect(px, py);
                continue;
            }

            const ResolvedPin& rp = dev.pins[pi];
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
        << "\t\t(company \"TEC EL-2110 Electronics Lab\")\n"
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
                                    const std::string& title) {
    const ResolvedBench rb = resolveBench(st);
    const std::string sheetTitle = title.empty() ? "TEC EL-2110 Schematic" : title;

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
        drawSvgDeviceSymbol(symLayer, *pd.dev, pd.cx, pd.cy);

        const auto& dev = *pd.dev;
        for (std::size_t pi = 0; pi < pd.pins.size() && pi < dev.pins.size(); ++pi) {
            const SvgPinPos& sp = pd.pins[pi];
            const ResolvedPin& rp = dev.pins[pi];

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
        << "<text x=\"936\" y=\"31\" fill=\"#64748B\" font-size=\"10.5\" text-anchor=\"end\">TEC EL-2110  |  "
        << rb.comps.size() << " comp  |  " << rb.sources.size() << " src  |  " << rb.nets.size() << " nets"
        << (out ? "  |  LIVE TELEMETRY" : "")
        << (rb.faultCount > 0 ? ("  |  " + std::to_string(rb.faultCount) + " FAULT") : "")
        << "</text>\n";

    if (placed.empty()) {
        svg << "<g class=\"empty-bench\">\n"
            << "  <rect x=\"250\" y=\"225\" width=\"460\" height=\"90\" rx=\"12\" fill=\"#111C2B\" stroke=\"#29405E\" stroke-width=\"1.5\" stroke-dasharray=\"6 4\"/>\n"
            << "  <text x=\"480\" y=\"264\" fill=\"#CBD5E1\" font-size=\"15\" font-weight=\"600\" text-anchor=\"middle\">Empty Lab Bench</text>\n"
            << "  <text x=\"480\" y=\"288\" fill=\"#64748B\" font-size=\"11.5\" text-anchor=\"middle\">Place components or select a TEC EL-2110 preset to render schematic</text>\n"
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
        << "Instituto Tecnologico de Costa Rica (TEC) - EL-2110 Lab Schematic Renderer (C++23)"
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

} // namespace lab::schematics
