#include "importers/universal_format_importers.h"

#include "curriculum/json_text.h"
#include "curriculum/sha256.h"
#include "importers/compressed_detail.h"
#include "importers/ms14_importer.h"
#include "importers/zip_inflate.h"
#include "spice_netlist.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <iomanip>
#include <limits>
#include <map>
#include <numbers>
#include <set>
#include <sstream>

namespace lab::importers {
namespace {

std::string trim(std::string_view sv) {
    std::size_t a = 0;
    while (a < sv.size() && std::isspace(static_cast<unsigned char>(sv[a]))) ++a;
    std::size_t b = sv.size();
    while (b > a && std::isspace(static_cast<unsigned char>(sv[b - 1]))) --b;
    return std::string(sv.substr(a, b - a));
}

std::string toUpper(std::string s) {
    for (char& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return s;
}

std::string toLower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::vector<std::string> splitWs(const std::string& line) {
    std::vector<std::string> out;
    std::istringstream iss(line);
    std::string tok;
    while (iss >> tok) out.push_back(tok);
    return out;
}

double parseSpiceNumber(std::string_view raw, bool& ok) {
    ok = false;
    std::string s = trim(raw);
    if (s.empty()) return 0.0;
    // Eliminar unidades comunes de KiCad/SPICE (Ohm, F, H, V, A, Hz)
    auto low = toLower(s);
    if (auto si = parseSI(s)) {
        ok = true;
        return *si;
    }
    try {
        std::size_t idx = 0;
        double v = std::stod(s, &idx);
        if (idx == 0) return 0.0;
        std::string suf = toLower(trim(s.substr(idx)));
        double mult = 1.0;
        if (suf.rfind("meg", 0) == 0) mult = 1e6;
        else if (suf.rfind("mohm", 0) == 0) mult = (s[idx] == 'M') ? 1e6 : 1e-3;
        else if (suf.rfind("k", 0) == 0) mult = 1e3;
        else if (suf.rfind("m", 0) == 0) mult = 1e-3;
        else if (suf.rfind("u", 0) == 0 || suf.rfind("\xC2\xB5", 0) == 0) mult = 1e-6;
        else if (suf.rfind("n", 0) == 0) mult = 1e-9;
        else if (suf.rfind("p", 0) == 0) mult = 1e-12;
        else if (suf.rfind("f", 0) == 0) mult = 1e-15;
        else if (suf.rfind("g", 0) == 0) mult = 1e9;
        ok = std::isfinite(v * mult);
        return v * mult;
    } catch (...) {
        return 0.0;
    }
}

std::string normNode(const std::string& n) {
    const std::string u = toUpper(n);
    if (u == "0" || u == "GND" || u == "VSS" || u == "EARTH" || u == "COM") return "0";
    return n;
}


// The native device has three terminals and Level-1 VTO/KP/LAMBDA only.
struct MosLevel1 {
    bool pmos = false;
    bool supported = false;
    double vth = 0.0;
    double kp = 0.0;
    double lambda = 0.0;
};

bool readFlatNumericParams(std::string_view input, std::map<std::string, double>& out) {
    std::string words(input);
    for (char& c : words) {
        if (c == '(' || c == ')' || c == ',' || c == '=') c = ' ';
    }
    auto tok = splitWs(words);
    if (tok.size() % 2 != 0) return false;
    for (std::size_t i = 0; i < tok.size(); i += 2) {
        bool ok = false;
        const double v = parseSpiceNumber(tok[i + 1], ok);
        if (!ok || !std::isfinite(v) || !out.emplace(toUpper(tok[i]), v).second) return false;
    }
    return true;
}

std::map<std::string, MosLevel1> readMosDeclarations(const std::vector<std::string>& lines) {
    std::map<std::string, MosLevel1> result;
    for (const auto& line : lines) {
        const auto t = splitWs(line);
        if (t.size() < 3 || toUpper(t[0]) != ".MODEL") continue;
        std::size_t at = 0;
        for (int i = 0; i < 2; ++i) {
            at = line.find_first_of(" \t", at);
            if (at == std::string::npos) break;
            at = line.find_first_not_of(" \t", at);
            if (at == std::string::npos) break;
        }
        if (at == std::string::npos) continue;
        const auto end = line.find_first_of(" \t(", at);
        const auto kind = toUpper(line.substr(at, end == std::string::npos ? end : end - at));
        MosLevel1 m;
        m.pmos = kind == "PMOS";
        std::map<std::string, double> args;
        if ((kind == "NMOS" || m.pmos) &&
            readFlatNumericParams(end == std::string::npos ? std::string_view{} :
                                  std::string_view(line).substr(end), args)) {
            const bool known = std::all_of(args.begin(), args.end(), [](const auto& kv) {
                return kv.first == "LEVEL" || kv.first == "VTO" || kv.first == "KP" || kv.first == "LAMBDA";
            });
            const auto vto = args.find("VTO");
            const auto kp = args.find("KP");
            m.lambda = args.contains("LAMBDA") ? args.at("LAMBDA") : 0.0;
            if (known && (!args.contains("LEVEL") || args.at("LEVEL") == 1.0) &&
                vto != args.end() && kp != args.end() && kp->second > 0.0 &&
                (m.pmos ? vto->second < 0.0 : vto->second > 0.0) && m.lambda >= 0.0) {
                m.supported = true;
                m.vth = std::fabs(vto->second);
                m.kp = kp->second;
            }
        }
        const auto [it, inserted] = result.emplace(toUpper(t[1]), m);
        if (!inserted) it->second.supported = false;
    }
    return result;
}

struct SpiceGenericModel {
    std::string type; // D, NPN, PNP, NJF
    std::map<std::string, double> params;
};

std::map<std::string, SpiceGenericModel> readGenericModels(const std::vector<std::string>& lines) {
    std::map<std::string, SpiceGenericModel> out;
    for (const auto& line : lines) {
        const auto t = splitWs(line);
        if (t.size() < 3 || toUpper(t[0]) != ".MODEL") continue;
        std::size_t at = 0;
        for (int i = 0; i < 2; ++i) {
            at = line.find_first_of(" \t", at);
            if (at == std::string::npos) break;
            at = line.find_first_not_of(" \t", at);
            if (at == std::string::npos) break;
        }
        if (at == std::string::npos) continue;
        const auto end = line.find_first_of(" \t(", at);
        const auto kind = toUpper(line.substr(at, end == std::string::npos ? end : end - at));
        if (kind == "D" || kind == "NPN" || kind == "PNP" || kind == "NJF" || kind == "PJF") {
            SpiceGenericModel gm;
            gm.type = kind;
            if (end != std::string::npos) {
                readFlatNumericParams(std::string_view(line).substr(end), gm.params);
            }
            out[toUpper(t[1])] = std::move(gm);
        }
    }
    return out;
}

// Evaluador aritmético acotado para expresiones .param {R1*2 + 1k}
double evalSimpleSpiceExpr(std::string_view expr, const std::map<std::string, double>& params, bool& ok) {
    ok = false;
    std::string s = trim(expr);
    if (s.empty()) return 0.0;
    if (s.front() == '{' && s.back() == '}' && s.size() >= 2) {
        s = trim(s.substr(1, s.size() - 2));
    }
    std::size_t pos = 0;
    bool valid = true;
    auto skip = [&]() {
        while (pos < s.size() && std::isspace(static_cast<unsigned char>(s[pos]))) ++pos;
    };
    auto parseAdd = [&](auto& selfAdd) -> double {
        auto parseMul = [&](auto& selfMul) -> double {
            auto parseUnary = [&](auto& selfUnary) -> double {
                skip();
                if (pos >= s.size()) { valid = false; return 0.0; }
                if (s[pos] == '+') { ++pos; return selfUnary(selfUnary); }
                if (s[pos] == '-') { ++pos; return -selfUnary(selfUnary); }
                if (s[pos] == '(') {
                    ++pos;
                    double v = selfAdd(selfAdd);
                    skip();
                    if (pos < s.size() && s[pos] == ')') ++pos;
                    else valid = false;
                    return v;
                }
                const std::size_t st = pos;
                while (pos < s.size() && !std::isspace(static_cast<unsigned char>(s[pos])) &&
                       s[pos] != '+' && s[pos] != '-' && s[pos] != '*' && s[pos] != '/' &&
                       s[pos] != '(' && s[pos] != ')') {
                    // Preserve scientific notation sign (e.g. 1e-3)
                    if ((s[pos] == 'e' || s[pos] == 'E') && pos + 1 < s.size() &&
                        (s[pos + 1] == '+' || s[pos + 1] == '-')) {
                        pos += 2;
                        continue;
                    }
                    ++pos;
                }
                std::string tok = s.substr(st, pos - st);
                if (tok.empty()) { valid = false; return 0.0; }
                if (auto it = params.find(toUpper(tok)); it != params.end()) return it->second;
                bool numOk = false;
                double nv = parseSpiceNumber(tok, numOk);
                if (!numOk) { valid = false; return 0.0; }
                return nv;
            };
            double lhs = parseUnary(parseUnary);
            while (valid) {
                skip();
                if (pos >= s.size() || (s[pos] != '*' && s[pos] != '/')) break;
                char op = s[pos++];
                double rhs = parseUnary(parseUnary);
                if (op == '*') lhs *= rhs;
                else {
                    if (std::fabs(rhs) < 1e-30) { valid = false; return 0.0; }
                    lhs /= rhs;
                }
            }
            return lhs;
        };
        double lhs = parseMul(parseMul);
        while (valid) {
            skip();
            if (pos >= s.size() || (s[pos] != '+' && s[pos] != '-')) break;
            char op = s[pos++];
            double rhs = parseMul(parseMul);
            lhs = (op == '+') ? (lhs + rhs) : (lhs - rhs);
        }
        return lhs;
    };
    const double val = parseAdd(parseAdd);
    skip();
    ok = valid && pos == s.size() && std::isfinite(val);
    return ok ? val : 0.0;
}

std::string substituteSpiceParams(const std::string& line, const std::map<std::string, double>& params) {
    if (line.find('{') == std::string::npos) return line;
    std::string out;
    out.reserve(line.size() + 16);
    std::size_t i = 0;
    while (i < line.size()) {
        if (line[i] == '{') {
            auto close = line.find('}', i + 1);
            if (close != std::string::npos) {
                bool ok = false;
                const double v = evalSimpleSpiceExpr(line.substr(i + 1, close - i - 1), params, ok);
                if (ok) {
                    std::ostringstream oss;
                    oss << std::setprecision(12) << v;
                    out += oss.str();
                    i = close + 1;
                    continue;
                }
            }
        }
        out.push_back(line[i++]);
    }
    return out;
}

struct SpiceSubcktDef {
    std::string name;
    std::vector<std::string> ports;
    std::map<std::string, double> defaultParams;
    std::vector<std::string> bodyLines;
};

void parseParamAssignments(const std::vector<std::string>& toks, std::size_t startIdx,
                           std::map<std::string, double>& params) {
    for (std::size_t i = startIdx; i < toks.size(); ++i) {
        std::string item = toks[i];
        if (toUpper(item) == "PARAMS:") continue;
        auto eq = item.find('=');
        if (eq == std::string::npos && i + 2 < toks.size() && toks[i + 1] == "=") {
            item = toks[i] + "=" + toks[i + 2];
            eq = toks[i].size();
            i += 2;
        }
        if (eq != std::string::npos && eq > 0 && eq + 1 < item.size()) {
            const std::string key = toUpper(item.substr(0, eq));
            bool ok = false;
            const double val = evalSimpleSpiceExpr(item.substr(eq + 1), params, ok);
            if (ok) params[key] = val;
        }
    }
}

void expandSpiceSubckts(const std::vector<std::string>& lines,
                        const std::map<std::string, SpiceSubcktDef>& subckts,
                        const std::map<std::string, double>& parentParams,
                        const std::string& prefix,
                        const std::map<std::string, std::string>& nodeMap,
                        int depth,
                        std::set<std::string>& activeStack,
                        std::vector<std::string>& outLines,
                        std::vector<std::string>& warnings) {
    constexpr std::size_t kMaxExpandedLines = 65536u;
    if (depth > 16) {
        warnings.push_back("Limite de recursion .subckt alcanzado (profundidad > 16) en " + prefix);
        return;
    }
    if (outLines.size() >= kMaxExpandedLines) {
        warnings.push_back("Limite maximo de expansion .subckt alcanzado (65536 lineas) en " + prefix);
        return;
    }
    auto mapNode = [&](const std::string& raw) -> std::string {
        if (raw == "0") return "0";
        // A formal VSS/COM pin can be wired to a non-reference rail.
        if (auto it = nodeMap.find(toUpper(raw)); it != nodeMap.end()) return it->second;
        if (prefix.empty() || normNode(raw) == "0") return raw;
        return prefix + ":" + raw;
    };

    for (const auto& rawLine : lines) {
        if (outLines.size() >= kMaxExpandedLines) {
            warnings.push_back("Expansion .subckt truncada al limite de 65536 lineas");
            return;
        }
        const std::string line = substituteSpiceParams(rawLine, parentParams);
        if (line.empty()) continue;
        if (line[0] == '.') {
            outLines.push_back(line);
            continue;
        }
        auto toks = splitWs(line);
        if (toks.empty()) continue;
        const char ch0 = static_cast<char>(std::toupper(static_cast<unsigned char>(toks[0][0])));
        if (ch0 == 'X' && toks.size() >= 3) {
            // Find subcircuit name token (last token before any key=val or PARAMS:)
            std::size_t paramStart = toks.size();
            for (std::size_t i = 2; i < toks.size(); ++i) {
                if (toUpper(toks[i]) == "PARAMS:" || toks[i].find('=') != std::string::npos) {
                    paramStart = i;
                    break;
                }
            }
            if (paramStart >= 3) {
                const std::string subName = toUpper(toks[paramStart - 1]);
                if (auto sit = subckts.find(subName); sit != subckts.end()) {
                    if (activeStack.contains(subName)) {
                        warnings.push_back("Ciclo de recursion detectado en .subckt " + subName + " (instancia " + toks[0] + ")");
                        continue;
                    }
                    const auto& def = sit->second;
                    const std::size_t nActual = paramStart - 2;
                    if (nActual == def.ports.size()) {
                        std::map<std::string, std::string> childNodes;
                        for (std::size_t k = 0; k < def.ports.size(); ++k) {
                            childNodes[toUpper(def.ports[k])] = mapNode(toks[1 + k]);
                        }
                        auto childParams = parentParams;
                        for (const auto& [pk, pv] : def.defaultParams) childParams[pk] = pv;
                        parseParamAssignments(toks, paramStart, childParams);
                        const std::string childPrefix = prefix.empty() ? toks[0] : (prefix + "_" + toks[0]);
                        activeStack.insert(subName);
                        expandSpiceSubckts(def.bodyLines, subckts, childParams, childPrefix,
                                           childNodes, depth + 1, activeStack, outLines, warnings);
                        activeStack.erase(subName);
                        continue;
                    }
                    warnings.push_back("Numero de puertos incompatible en instancia " + toks[0] + " de .subckt " + def.name);
                }
            }
            outLines.push_back(line);
            continue;
        }

        if (prefix.empty()) {
            outLines.push_back(line);
            continue;
        }

        // Rewrite element ID and terminal nodes inside expanded subcircuit
        std::size_t nTerm = 2;
        if (ch0 == 'Q' || ch0 == 'J') nTerm = 3;
        else if (ch0 == 'E' || ch0 == 'G' || ch0 == 'M') {
            nTerm = (ch0 == 'M' && toks.size() == 5) ? 3 : 4;
        }
        std::ostringstream rewritten;
        rewritten << toks[0][0] << prefix << "_" << toks[0].substr(1);
        for (std::size_t k = 1; k < toks.size(); ++k) {
            rewritten << ' ';
            if (k <= nTerm) rewritten << mapNode(toks[k]);
            else rewritten << toks[k];
        }
        outLines.push_back(rewritten.str());
    }
}

// ============================================================================
// 1. SPICE Netlist Importer & Exporter
// ============================================================================

} // namespace

CircuitImportResult importSpiceNetlistText(const std::string& text, const std::string& label) {
    CircuitImportResult res;
    res.sourceFormat = "spice";
    res.sha256 = curriculum::Sha256::hashString(text);
    if (!label.empty()) res.metadata["source"] = label;

    std::istringstream iss(text);
    std::string rawLine;
    std::vector<std::string> logicalLines;
    std::map<std::string, std::string> wireLabels;
    bool invalidLabels = false;
    bool firstLine = true;
    while (std::getline(iss, rawLine)) {
        if (!rawLine.empty() && rawLine.back() == '\r') rawLine.pop_back();
        if (firstLine) {
            firstLine = false;
            res.metadata["title"] = trim(rawLine);
            if (!rawLine.empty() && rawLine[0] == '*') continue;
            // Si la primera línea parece un elemento real (empieza con R/C/L/V/I/D/Q/M/E/G/H/F), procesarla
            auto toks = splitWs(rawLine);
            if (toks.size() < 4 || rawLine[0] == '.') {
                if (!rawLine.empty() && rawLine[0] == '.') logicalLines.push_back(trim(rawLine));
                continue;
            }
        }
        if (rawLine.starts_with(spiceNodeCard)) {
            const auto split = rawLine.find(' ', spiceNodeCard.size());
            if (split == std::string::npos) { invalidLabels = true; continue; }
            const auto wire = rawLine.substr(spiceNodeCard.size(), split - spiceNodeCard.size());
            const auto raw = rawLine.substr(split + 1);
            // Accept only labels which produce exactly the transport token on
            // export. No comment may introduce an electrical reference.
            if (raw.empty() || raw == "0" || raw == wire ||
                raw.find_first_of("\r\n\0", 0, 3) != std::string::npos ||
                spiceSanitizeNode(raw) != wire)
                invalidLabels = true;
            else
                wireLabels.emplace(wire, raw);
            continue;
        }
        std::string t = trim(rawLine);
        if (t.empty() || t[0] == '*') continue;
        // Quitar comentario inline ';'
        if (auto semi = t.find(';'); semi != std::string::npos) t = trim(t.substr(0, semi));
        if (t.empty()) continue;
        if (t[0] == '+' && !logicalLines.empty()) {
            logicalLines.back() += " " + trim(t.substr(1));
        } else {
            logicalLines.push_back(std::move(t));
        }
    }

    // Pre-pass: extract .param and .subckt/.ends definitions, then flatten X instances
    std::map<std::string, double> globalParams;
    std::map<std::string, SpiceSubcktDef> subckts;
    std::vector<std::string> topLines;
    bool inSubckt = false;
    SpiceSubcktDef curSubckt;
    for (const auto& line : logicalLines) {
        auto toks = splitWs(line);
        if (toks.empty()) continue;
        const std::string head = toUpper(toks[0]);
        if (head == ".SUBCKT" && toks.size() >= 3 && !inSubckt) {
            inSubckt = true;
            curSubckt = {};
            curSubckt.name = toUpper(toks[1]);
            for (std::size_t i = 2; i < toks.size(); ++i) {
                if (toUpper(toks[i]) == "PARAMS:" || toks[i].find('=') != std::string::npos) {
                    parseParamAssignments(toks, i, curSubckt.defaultParams);
                    break;
                }
                curSubckt.ports.push_back(toks[i]);
            }
            res.directives.push_back(line);
            continue;
        }
        if (head == ".ENDS" && inSubckt) {
            subckts[curSubckt.name] = std::move(curSubckt);
            inSubckt = false;
            res.directives.push_back(line);
            continue;
        }
        if (inSubckt) {
            if (head == ".PARAM") parseParamAssignments(toks, 1, curSubckt.defaultParams);
            else curSubckt.bodyLines.push_back(line);
            continue;
        }
        if (head == ".PARAM") {
            parseParamAssignments(toks, 1, globalParams);
            res.directives.push_back(line);
            continue;
        }
        topLines.push_back(line);
    }

    std::vector<std::string> flatLines;
    std::set<std::string> activeSubckts;
    expandSpiceSubckts(topLines, subckts, globalParams, {}, {}, 0, activeSubckts, flatLines, res.warnings);
    if (!subckts.empty()) res.metadata["subckt_count"] = std::to_string(subckts.size());
    if (!globalParams.empty()) res.metadata["param_count"] = std::to_string(globalParams.size());

    const auto mosModels = readMosDeclarations(flatLines);
    const auto genericModels = readGenericModels(flatLines);
    std::size_t mosDefaults = 0;
    std::set<std::string> netSet;
    std::set<std::string> groundAliases;
    for (const auto& line : flatLines) {
        if (line[0] == '.') {
            res.directives.push_back(line);
            continue;
        }
        auto toks = splitWs(line);
        if (toks.size() < 3) {
            res.unsupportedLines.push_back(line);
            continue;
        }
        const std::string id = toks[0];
        const char kind = static_cast<char>(std::toupper(static_cast<unsigned char>(id[0])));
        lab::Element el;
        el.id = id;
        bool parsed = false;

        if ((kind == 'R' || kind == 'C' || kind == 'L') && toks.size() >= 4) {
            el.a = normNode(toks[1]);
            el.b = normNode(toks[2]);
            bool valOk = false;
            double v = parseSpiceNumber(toks[3], valOk);
            if (!valOk) v = evalSimpleSpiceExpr(toks[3], globalParams, valOk);
            if (valOk) {
                if (kind == 'R') { el.kind = lab::Element::Kind::Resistor; el.R = std::max(1e-9, v); }
                else if (kind == 'C') { el.kind = lab::Element::Kind::Capacitor; el.C = std::max(1e-18, v); }
                else { el.kind = lab::Element::Kind::Inductor; el.L = std::max(1e-15, v); }
                parsed = true;
            }
        } else if ((kind == 'V' || kind == 'I') && toks.size() >= 4) {
            el.kind = (kind == 'V') ? lab::Element::Kind::VSource : lab::Element::Kind::ISource;
            el.a = normNode(toks[1]);
            el.b = normNode(toks[2]);
            std::string rest;
            for (std::size_t i = 3; i < toks.size(); ++i) {
                if (i > 3) rest += " ";
                rest += toks[i];
            }
            const std::string upRest = toUpper(rest);
            if (upRest.find("SIN") != std::string::npos) {
                el.source.type = lab::SourceDesc::Type::Sine;
                auto lp = rest.find('(');
                auto rp = rest.find(')', lp == std::string::npos ? 0 : lp);
                if (lp != std::string::npos && rp != std::string::npos && rp > lp + 1) {
                    auto args = splitWs(rest.substr(lp + 1, rp - lp - 1));
                    bool ok0 = false, ok1 = false, ok2 = false;
                    if (args.size() >= 3) {
                        double off = parseSpiceNumber(args[0], ok0);
                        double amp = parseSpiceNumber(args[1], ok1);
                        double frq = parseSpiceNumber(args[2], ok2);
                        if (ok0 && ok1 && ok2) {
                            el.source.offset = off;
                            el.source.vpp = 2.0 * amp;
                            el.source.freq = frq;
                            el.source.value = off;
                            if (kind == 'I') el.I = off;
                            parsed = true;
                        }
                    }
                }
            }
            if (!parsed) {
                // Buscar valor DC o AC
                for (std::size_t i = 3; i < toks.size(); ++i) {
                    std::string tu = toUpper(toks[i]);
                    if (tu == "DC" && i + 1 < toks.size()) {
                        bool okV = false;
                        double v = parseSpiceNumber(toks[i + 1], okV);
                        if (okV) { el.source.value = v; el.source.offset = v; if (kind == 'I') el.I = v; parsed = true; }
                    } else if (tu == "AC" && i + 1 < toks.size()) {
                        bool okV = false;
                        double v = parseSpiceNumber(toks[i + 1], okV);
                        if (okV) {
                            el.source.type = lab::SourceDesc::Type::Sine;
                            el.source.offset = el.source.value;
                            el.source.vpp = 2.0 * v;
                            parsed = true;
                        }
                    } else if (!parsed) {
                        bool okV = false;
                        double v = parseSpiceNumber(toks[i], okV);
                        if (okV) { el.source.value = v; el.source.offset = v; if (kind == 'I') el.I = v; parsed = true; }
                    }
                }
            }
        } else if (kind == 'D' && toks.size() >= 4) {
            el.kind = lab::Element::Kind::Diode;
            el.a = normNode(toks[1]);
            el.b = normNode(toks[2]);
            const std::string mod = toUpper(toks[3]);
            if (mod.find("ZENER") != std::string::npos || mod.find("1N47") != std::string::npos) {
                el.kind = lab::Element::Kind::Zener;
            } else if (mod.find("LED") != std::string::npos) {
                el.kind = lab::Element::Kind::Diode;
                el.subtype = "LED";
                el.Is = 1e-18;
                el.n = 2.0;
            }
            if (auto mit = genericModels.find(mod); mit != genericModels.end() && mit->second.type == "D") {
                if (auto it = mit->second.params.find("IS"); it != mit->second.params.end() && it->second > 0.0) el.Is = it->second;
                if (auto it = mit->second.params.find("N"); it != mit->second.params.end() && it->second > 0.0) el.n = it->second;
                if (auto it = mit->second.params.find("BV"); it != mit->second.params.end() && it->second > 0.0) {
                    el.kind = lab::Element::Kind::Zener;
                    el.Vz = it->second;
                }
            }
            parsed = true;
        } else if (kind == 'Q' && toks.size() >= 5) {
            const std::string mod = toUpper(toks[4]);
            bool isPnp = (mod.find("PNP") != std::string::npos || mod.find("3906") != std::string::npos);
            if (auto mit = genericModels.find(mod); mit != genericModels.end()) {
                if (mit->second.type == "PNP") isPnp = true;
                else if (mit->second.type == "NPN") isPnp = false;
                if (auto it = mit->second.params.find("IS"); it != mit->second.params.end() && it->second > 0.0) el.Is = it->second;
                if (auto it = mit->second.params.find("BF"); it != mit->second.params.end() && it->second > 0.0) el.betaF = it->second;
                if (auto it = mit->second.params.find("BR"); it != mit->second.params.end() && it->second > 0.0) el.betaR = it->second;
            }
            el.kind = isPnp ? lab::Element::Kind::BjtPnp : lab::Element::Kind::BjtNpn;
            el.a = normNode(toks[1]); // C
            el.b = normNode(toks[2]); // B
            el.c = normNode(toks[3]); // E
            parsed = true;
        } else if (kind == 'J' && toks.size() >= 5) {
            const std::string mod = toUpper(toks[4]);
            el.kind = lab::Element::Kind::JfetN;
            el.a = normNode(toks[1]); // D
            el.b = normNode(toks[2]); // G
            el.c = normNode(toks[3]); // S
            if (auto mit = genericModels.find(mod); mit != genericModels.end() && mit->second.type == "NJF") {
                if (auto it = mit->second.params.find("VTO"); it != mit->second.params.end()) el.vth = std::fabs(it->second);
                if (auto it = mit->second.params.find("BETA"); it != mit->second.params.end() && it->second > 0.0) el.kp = it->second;
                if (auto it = mit->second.params.find("LAMBDA"); it != mit->second.params.end() && it->second >= 0.0) el.lambda = it->second;
            }
            parsed = true;
        } else if (kind == 'M' && toks.size() >= 5) {
            const bool three = mosModels.contains(toUpper(toks[4])) || toks.size() == 5;
            const std::size_t modelAt = three ? 4 : 5;
            const std::string name = toUpper(toks[modelAt]);
            const auto def = mosModels.find(name);
            el.a = normNode(toks[1]); // drain
            el.b = normNode(toks[2]); // gate
            el.c = normNode(toks[3]); // source
            const bool tiedBody = three || toUpper(normNode(toks[4])) == toUpper(el.c);
            std::string instance;
            for (std::size_t i = modelAt + 1; i < toks.size(); ++i) {
                if (!instance.empty()) instance += " ";
                instance += toks[i];
            }
            std::map<std::string, double> sizing;
            const bool sized = readFlatNumericParams(instance, sizing) &&
                (sizing.empty() || (sizing.size() == 2 && sizing.contains("W") &&
                  sizing.contains("L") && sizing.at("W") > 0.0 && sizing.at("L") > 0.0));
            const double ratio = sized && !sizing.empty() ? sizing.at("W") / sizing.at("L") : 1.0;
            if (def != mosModels.end() && def->second.supported && tiedBody && sized &&
                std::isfinite(def->second.kp * ratio) && def->second.kp * ratio > 0.0) {
                const auto& m = def->second;
                el.kind = m.pmos ? lab::Element::Kind::Pmos : lab::Element::Kind::Nmos;
                el.vth = m.vth;
                el.kp = m.kp * ratio;
                el.lambda = m.lambda;
                parsed = true;
            } else if (def == mosModels.end() && tiedBody && instance.empty()) {
                // Preserve the legacy generic preview. Mark explicitly that it is not model fidelity.
                el.kind = (name.find("PMOS") != std::string::npos || name.find("VP") != std::string::npos)
                              ? lab::Element::Kind::Pmos : lab::Element::Kind::Nmos;
                ++mosDefaults;
                parsed = true;
            }
        } else if ((kind == 'E' || kind == 'G') && toks.size() >= 6) {
            el.kind = (kind == 'E') ? lab::Element::Kind::Vcvs : lab::Element::Kind::Vccs;
            el.a = normNode(toks[1]);
            el.b = normNode(toks[2]);
            el.c = normNode(toks[3]);
            el.d = normNode(toks[4]);
            bool okG = false;
            double g = parseSpiceNumber(toks[5], okG);
            if (okG) { el.gain = g; parsed = true; }
        }

        if (parsed) {
            const std::size_t pins = !el.d.empty() ? 4 : !el.c.empty() ? 3 : 2;
            for (std::size_t k = 1; k <= pins && k < toks.size(); ++k)
                if (toks[k] != "0" && normNode(toks[k]) == "0") groundAliases.insert(toks[k]);
            if (!el.a.empty()) netSet.insert(el.a);
            if (!el.b.empty()) netSet.insert(el.b);
            if (!el.c.empty()) netSet.insert(el.c);
            if (!el.d.empty()) netSet.insert(el.d);
            res.elements.push_back(std::move(el));
        } else {
            res.unsupportedLines.push_back(line);
        }
    }

    if (!groundAliases.empty()) {
        std::string names;
        for (const auto& alias : groundAliases) names += (names.empty() ? "" : ", ") + alias;
        res.metadata["spice_ground_aliases"] = names;
        res.warnings.push_back("SPICE: alias de referencia interpretados como nodo 0: " + names);
    }
    if (!wireLabels.empty() && !invalidLabels) {
        std::set<std::string> restored;
        const auto original = [&](const std::string& wire) -> const std::string& {
            const auto it = wireLabels.find(wire);
            return it == wireLabels.end() ? wire : it->second;
        };
        for (const auto& net : netSet) restored.insert(original(net));
        // Apply the map atomically or not at all. An edited deck may already
        // contain a raw name matching one of the restored labels.
        if (restored.size() != netSet.size()) invalidLabels = true;
        else {
            for (auto& el : res.elements)
                for (auto* node : {&el.a, &el.b, &el.c, &el.d, &el.e}) *node = original(*node);
            netSet.swap(restored);
            res.metadata["spice_node_encoding"] = "TEC-NODE-1";
        }
    }
    if (invalidLabels) res.warnings.push_back("SPICE: mapa de etiquetas invalido o ambiguo; se conservan los nodos del archivo.");
    if (mosDefaults) res.metadata["spice_mos_generic_without_model"] = std::to_string(mosDefaults);
    res.nets.assign(netSet.begin(), netSet.end());
    res.ok = !res.elements.empty();
    if (!res.ok) res.error = "No se encontraron elementos SPICE validos";
    return res;
}

CircuitImportResult importSpiceNetlistFile(const std::filesystem::path& path) {
    try {
        auto bytes = detail::readBounded(path, 16u << 20);
        std::string txt(bytes.begin(), bytes.end());
        return importSpiceNetlistText(txt, path.filename().string());
    } catch (const std::exception& ex) {
        CircuitImportResult r;
        r.sourceFormat = "spice";
        r.error = ex.what();
        return r;
    }
}

std::string exportElementsToSpiceNetlist(const std::vector<lab::Element>& elements,
                                         const std::string& title) {
    std::ostringstream os;
    os << "* " << title << "\n" << std::setprecision(10);
    const auto nodeNames = spiceNodeNames(elements, os, true);
    std::size_t mosSerial = 0;
    // SPICE reads the first letter as device class. Internal names such
    // as U1_R5 must not be interpreted as distributed RC lines (U).
    std::set<std::string> usedNames;
    for (const auto& el : elements) {
        const auto instance = [&](char prefix) {
            std::string base = el.id;
            if (base.empty() || std::toupper(static_cast<unsigned char>(base.front())) != prefix)
                base = std::string(1, prefix) + "_" + base;
            std::string name = base;
            for (std::size_t i = 2; !usedNames.insert(toUpper(name)).second; ++i)
                name = base + "_" + std::to_string(i);
            return name;
        };
        switch (el.kind) {
            case lab::Element::Kind::Resistor:
                os << instance('R') << " " << nodeNames.at(el.a) << " " << nodeNames.at(el.b) << " " << el.R << "\n";
                break;
            case lab::Element::Kind::Capacitor:
                os << instance('C') << " " << nodeNames.at(el.a) << " " << nodeNames.at(el.b) << " " << el.C << "\n";
                break;
            case lab::Element::Kind::Inductor:
                os << instance('L') << " " << nodeNames.at(el.a) << " " << nodeNames.at(el.b) << " " << el.L << "\n";
                break;
            case lab::Element::Kind::VSource:
                if (el.source.type == lab::SourceDesc::Type::Sine) {
                    os << instance('V') << " " << nodeNames.at(el.a) << " " << nodeNames.at(el.b) << " DC " << el.source.offset
                       << " AC " << (el.source.vpp * 0.5)
                       << " SIN(" << el.source.offset << " " << (el.source.vpp * 0.5) << " " << el.source.freq << ")\n";
                } else {
                    os << instance('V') << " " << nodeNames.at(el.a) << " " << nodeNames.at(el.b) << " DC " << el.source.value << "\n";
                }
                break;
            case lab::Element::Kind::ISource:
                os << instance('I') << " " << nodeNames.at(el.a) << " " << nodeNames.at(el.b) << " DC " << el.I << "\n";
                break;
            case lab::Element::Kind::Diode: {
                if (!std::isfinite(el.Is) || el.Is <= 0.0 || !std::isfinite(el.n) || el.n <= 0.0) {
                    os << "* Unsupported diode parameters: " << el.id << "\n";
                    break;
                }
                const std::string model = "TEC_D_" + std::to_string(++mosSerial);
                os << instance('D') << " " << nodeNames.at(el.a) << " " << nodeNames.at(el.b) << " " << model << "\n"
                   << ".model " << model << " D (IS=" << el.Is << " N=" << el.n << ")\n";
                break;
            }
            case lab::Element::Kind::Zener: {
                const std::string model = "TEC_DZ_" + std::to_string(++mosSerial);
                os << instance('D') << " " << nodeNames.at(el.a) << " " << nodeNames.at(el.b) << " " << model << "\n"
                   << ".model " << model << " D (IS=" << std::max(1e-18, el.Is) << " N=" << std::max(0.5, el.n)
                   << " BV=" << std::max(1.5, el.Vz) << " IBV=1e-3)\n";
                break;
            }
            case lab::Element::Kind::SchottkyDiode: {
                const std::string model = "TEC_DSCH_" + std::to_string(++mosSerial);
                const bool isDef = std::fabs(el.Is - 2.52e-9) < 1e-13 && std::fabs(el.n - 1.752) < 1e-6;
                os << instance('D') << " " << nodeNames.at(el.a) << " " << nodeNames.at(el.b) << " " << model << "\n"
                   << ".model " << model << " D (IS=" << (isDef ? 2.0e-5 : std::max(1e-15, el.Is))
                   << " N=" << (isDef ? 1.08 : std::max(0.5, el.n)) << ")\n";
                break;
            }
            case lab::Element::Kind::Nmos:
            case lab::Element::Kind::Pmos: {
                if (el.a.empty() || el.b.empty() || el.c.empty() || !std::isfinite(el.vth) ||
                    !std::isfinite(el.kp) || !std::isfinite(el.lambda) || el.vth <= 0.0 ||
                    el.kp <= 0.0 || el.lambda < 0.0) {
                    os << "* Unsupported MOS Level 1 parameters: " << el.id << "\n";
                    break;
                }
                const bool pmos = el.kind == lab::Element::Kind::Pmos;
                const std::string model = "TEC_MOS_" + std::to_string(++mosSerial);
                const std::string id = instance('M');
                os << id << " " << nodeNames.at(el.a) << " " << nodeNames.at(el.b) << " " << nodeNames.at(el.c) << " " << nodeNames.at(el.c)
                   << " " << model << " W=1u L=1u\n";
                os << std::setprecision(std::numeric_limits<double>::max_digits10)
                   << ".model " << model << (pmos ? " PMOS" : " NMOS")
                   << " (LEVEL=1 VTO=" << (pmos ? -el.vth : el.vth) << " KP=" << el.kp
                   << " LAMBDA=" << el.lambda << ")\n" << std::setprecision(10);
                break;
            }
            case lab::Element::Kind::BjtNpn:
            case lab::Element::Kind::BjtPnp: {
                const bool pnp = el.kind == lab::Element::Kind::BjtPnp;
                const std::string model = "TEC_BJT_" + std::to_string(++mosSerial);
                const std::string id = instance('Q');
                os << id << " " << nodeNames.at(el.a) << " " << nodeNames.at(el.b) << " " << nodeNames.at(el.c) << " " << model << "\n";
                os << ".model " << model << (pnp ? " PNP" : " NPN")
                   << " (IS=" << ((el.Is > 0.0 && el.Is < 1e-11) ? el.Is : 1e-14)
                   << " BF=" << std::max(5.0, el.betaF) << " BR=" << std::max(0.5, el.betaR) << ")\n";
                break;
            }
            case lab::Element::Kind::JfetN: {
                const std::string model = "TEC_JFET_" + std::to_string(++mosSerial);
                const std::string id = instance('J');
                os << id << " " << nodeNames.at(el.a) << " " << nodeNames.at(el.b) << " " << nodeNames.at(el.c) << " " << model << "\n";
                os << ".model " << model << " NJF (VTO=" << (-std::max(0.1, std::fabs(el.vth)))
                   << " BETA=" << std::max(1e-7, el.kp) << " LAMBDA=" << std::max(0.0, el.lambda) << ")\n";
                break;
            }
            case lab::Element::Kind::Vcvs:
                os << instance('E') << " " << nodeNames.at(el.a) << " " << nodeNames.at(el.b) << " " << nodeNames.at(el.c) << " " << nodeNames.at(el.d) << " " << el.gain << "\n";
                break;
            case lab::Element::Kind::Vccs:
                os << instance('G') << " " << nodeNames.at(el.a) << " " << nodeNames.at(el.b) << " " << nodeNames.at(el.c) << " " << nodeNames.at(el.d) << " " << el.gain << "\n";
                break;
            default:
                os << "* Unsupported element export: " << el.id << "\n";
                break;
        }
    }
    os << ".end\n";
    return os.str();
}

// ============================================================================
// 2. LTspice .asc Schematic Importer
// ============================================================================

namespace {

struct GridPt {
    int x = 0;
    int y = 0;
    auto operator<=>(const GridPt&) const = default;
};

GridPt rotateLtspice(int dx, int dy, const std::string& orient) {
    int rx = dx, ry = dy;
    if (orient == "R90") { rx = -dy; ry = dx; }
    else if (orient == "R180") { rx = -dx; ry = -dy; }
    else if (orient == "R270") { rx = dy; ry = -dx; }
    else if (orient == "M0") { rx = -dx; ry = dy; }
    else if (orient == "M90") { rx = -dy; ry = -dx; }
    else if (orient == "M180") { rx = dx; ry = -dy; }
    else if (orient == "M270") { rx = dy; ry = dx; }
    return {rx, ry};
}

} // namespace

CircuitImportResult importLtspiceAscText(const std::string& text, const std::string& label) {
    CircuitImportResult res;
    res.sourceFormat = "ltspice_asc";
    res.sha256 = curriculum::Sha256::hashString(text);
    if (!label.empty()) res.metadata["source"] = label;

    struct AscWire { GridPt p1, p2; };
    struct AscFlag { GridPt pt; std::string name; };
    struct AscSym {
        std::string type;
        GridPt pos;
        std::string orient = "R0";
        std::string instName;
        std::string value;
    };

    std::vector<AscWire> wires;
    std::vector<AscFlag> flags;
    std::vector<AscSym> syms;
    std::istringstream iss(text);
    std::string line;
    bool hasVersion = false;

    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        auto toks = splitWs(line);
        if (toks.empty()) continue;
        if (toks[0] == "Version" && toks.size() >= 2) {
            hasVersion = true;
            res.metadata["ltspice_version"] = toks[1];
        } else if (toks[0] == "WIRE" && toks.size() >= 5) {
            wires.push_back({{std::stoi(toks[1]), std::stoi(toks[2])},
                             {std::stoi(toks[3]), std::stoi(toks[4])}});
        } else if (toks[0] == "FLAG" && toks.size() >= 4) {
            flags.push_back({{std::stoi(toks[1]), std::stoi(toks[2])}, toks[3]});
        } else if (toks[0] == "SYMBOL" && toks.size() >= 5) {
            AscSym s;
            s.type = toLower(toks[1]);
            s.pos = {std::stoi(toks[2]), std::stoi(toks[3])};
            s.orient = toks[4];
            syms.push_back(std::move(s));
        } else if (toks[0] == "SYMATTR" && toks.size() >= 3 && !syms.empty()) {
            const std::string key = toks[1];
            std::string val = line.substr(line.find(key) + key.size());
            val = trim(val);
            if (key == "InstName") syms.back().instName = val;
            else if (key == "Value") syms.back().value = val;
        } else if (toks[0] == "TEXT" && line.find('!') != std::string::npos) {
            res.directives.push_back(trim(line.substr(line.find('!') + 1)));
        }
    }

    if (!hasVersion && wires.empty() && syms.empty()) {
        res.error = "Archivo .asc LTspice invalido";
        return res;
    }

    // Union-Find geométrico sobre puntos conectados por cables (incluyendo uniones en T)
    std::map<GridPt, GridPt> parent;
    auto ensurePt = [&](GridPt p) { parent.try_emplace(p, p); };
    auto findPt = [&](GridPt p) {
        ensurePt(p);
        while (parent[p] != p) {
            parent[p] = parent[parent[p]];
            p = parent[p];
        }
        return p;
    };
    auto unitePt = [&](GridPt a, GridPt b) {
        a = findPt(a); b = findPt(b);
        if (a != b) parent[std::max(a, b)] = std::min(a, b);
    };

    for (const auto& w : wires) unitePt(w.p1, w.p2);
    for (const auto& f : flags) ensurePt(f.pt);

    auto pinOffsetFor = [](const std::string& t) -> std::vector<GridPt> {
        // Offsets estándar de pines en librería base LTspice
        if (t == "res" || t == "ind") return {{16, 16}, {16, 96}};
        if (t == "cap" || t == "polcap") return {{16, 0}, {16, 64}};
        if (t == "voltage" || t == "current") return {{0, 16}, {0, 96}};
        if (t == "diode" || t == "zener" || t == "led") return {{16, 0}, {16, 64}};
        return {{16, 16}, {16, 96}};
    };

    // Unir puntos que caen exactamente sobre un segmento de cable (uniones en T)
    auto connectOnWireSegments = [&](GridPt p) {
        ensurePt(p);
        for (const auto& w : wires) {
            if (w.p1.x == w.p2.x && p.x == w.p1.x &&
                p.y >= std::min(w.p1.y, w.p2.y) && p.y <= std::max(w.p1.y, w.p2.y)) {
                unitePt(p, w.p1);
            } else if (w.p1.y == w.p2.y && p.y == w.p1.y &&
                       p.x >= std::min(w.p1.x, w.p2.x) && p.x <= std::max(w.p1.x, w.p2.x)) {
                unitePt(p, w.p1);
            }
        }
    };

    for (const auto& f : flags) connectOnWireSegments(f.pt);
    for (const auto& w : wires) {
        connectOnWireSegments(w.p1);
        connectOnWireSegments(w.p2);
    }

    std::vector<std::vector<GridPt>> symPins(syms.size());
    for (std::size_t i = 0; i < syms.size(); ++i) {
        for (auto off : pinOffsetFor(syms[i].type)) {
            auto rot = rotateLtspice(off.x, off.y, syms[i].orient);
            GridPt wp{syms[i].pos.x + rot.x, syms[i].pos.y + rot.y};
            connectOnWireSegments(wp);
            symPins[i].push_back(wp);
        }
    }

    // Nombrar redes desde FLAG (0 = tierra)
    std::map<GridPt, std::string> rootNames;
    for (const auto& f : flags) {
        rootNames[findPt(f.pt)] = normNode(f.name);
    }
    int anonNet = 1;
    auto netFor = [&](GridPt p) {
        GridPt r = findPt(p);
        auto it = rootNames.find(r);
        if (it != rootNames.end()) return it->second;
        std::string nm = "N" + std::to_string(anonNet++);
        rootNames[r] = nm;
        return nm;
    };

    std::set<std::string> nets;
    for (std::size_t i = 0; i < syms.size(); ++i) {
        const auto& s = syms[i];
        if (symPins[i].size() < 2) continue;
        lab::Element el;
        el.id = s.instName.empty() ? ("X" + std::to_string(i + 1)) : s.instName;
        el.a = netFor(symPins[i][0]);
        el.b = netFor(symPins[i][1]);
        bool okV = false;
        double v = parseSpiceNumber(s.value, okV);
        bool mapped = false;
        if (s.type == "res" && okV) { el.kind = lab::Element::Kind::Resistor; el.R = std::max(1e-9, v); mapped = true; }
        else if ((s.type == "cap" || s.type == "polcap") && okV) { el.kind = lab::Element::Kind::Capacitor; el.C = std::max(1e-18, v); mapped = true; }
        else if (s.type == "ind" && okV) { el.kind = lab::Element::Kind::Inductor; el.L = std::max(1e-15, v); mapped = true; }
        else if (s.type == "voltage") {
            el.kind = lab::Element::Kind::VSource;
            const std::string up = toUpper(s.value);
            if (up.find("SINE") != std::string::npos) {
                el.source.type = lab::SourceDesc::Type::Sine;
                auto lp = s.value.find('(');
                auto rp = s.value.find(')');
                if (lp != std::string::npos && rp != std::string::npos && rp > lp + 1) {
                    auto args = splitWs(s.value.substr(lp + 1, rp - lp - 1));
                    bool o0 = false, o1 = false, o2 = false;
                    if (args.size() >= 3) {
                        el.source.offset = parseSpiceNumber(args[0], o0);
                        el.source.vpp = 2.0 * parseSpiceNumber(args[1], o1);
                        el.source.freq = parseSpiceNumber(args[2], o2);
                        mapped = o0 && o1 && o2;
                    }
                }
            } else if (okV) {
                el.source.value = v;
                mapped = true;
            }
        } else if (s.type == "current" && okV) {
            el.kind = lab::Element::Kind::ISource;
            el.I = v;
            el.source.value = v;
            mapped = true;
        } else if (s.type == "diode" || s.type == "zener" || s.type == "led") {
            el.kind = (s.type == "zener") ? lab::Element::Kind::Zener
                                          : lab::Element::Kind::Diode;
            if (s.type == "led") {
                el.subtype = "LED";
                el.Is = 1e-18;
                el.n = 2.0;
            }
            mapped = true;
        }

        if (mapped) {
            nets.insert(el.a);
            nets.insert(el.b);
            res.elements.push_back(std::move(el));
        } else {
            res.unsupportedLines.push_back(s.type + ":" + el.id + "=" + s.value);
        }
    }

    res.nets.assign(nets.begin(), nets.end());
    res.metadata["wire_count"] = std::to_string(wires.size());
    res.metadata["flag_count"] = std::to_string(flags.size());
    res.metadata["symbol_count"] = std::to_string(syms.size());
    res.ok = !res.elements.empty();
    if (!res.ok) res.error = "No se encontraron componentes traducibles en .asc";
    return res;
}

CircuitImportResult importLtspiceAscFile(const std::filesystem::path& path) {
    try {
        auto bytes = detail::readBounded(path, 16u << 20);
        return importLtspiceAscText(std::string(bytes.begin(), bytes.end()), path.filename().string());
    } catch (const std::exception& ex) {
        CircuitImportResult r;
        r.sourceFormat = "ltspice_asc";
        r.error = ex.what();
        return r;
    }
}

// ============================================================================
// 3. KiCad .kicad_sch S-Expression Importer (Round-Trip L8 con kicad_exporter)
// ============================================================================

namespace {

struct SExp {
    bool isList = false;
    std::string atom;
    std::vector<SExp> items;

    const SExp* findChild(std::string_view head) const {
        for (const auto& ch : items) {
            if (ch.isList && !ch.items.empty() && !ch.items[0].isList && ch.items[0].atom == head) {
                return &ch;
            }
        }
        return nullptr;
    }
};

SExp parseSExp(std::string_view src) {
    std::size_t pos = 0;
    auto skip = [&]() {
        while (pos < src.size() && std::isspace(static_cast<unsigned char>(src[pos]))) ++pos;
    };
    auto parseOne = [&](auto& self) -> SExp {
        skip();
        SExp node;
        if (pos >= src.size()) return node;
        if (src[pos] == '(') {
            node.isList = true;
            ++pos;
            while (pos < src.size()) {
                skip();
                if (pos >= src.size() || src[pos] == ')') {
                    if (pos < src.size()) ++pos;
                    break;
                }
                node.items.push_back(self(self));
            }
            return node;
        }
        if (src[pos] == '"') {
            ++pos;
            std::string s;
            while (pos < src.size() && src[pos] != '"') {
                if (src[pos] == '\\' && pos + 1 < src.size()) {
                    ++pos;
                    s.push_back(src[pos++]);
                } else {
                    s.push_back(src[pos++]);
                }
            }
            if (pos < src.size() && src[pos] == '"') ++pos;
            node.atom = std::move(s);
            return node;
        }
        std::size_t st = pos;
        while (pos < src.size() && !std::isspace(static_cast<unsigned char>(src[pos])) &&
               src[pos] != '(' && src[pos] != ')') {
            ++pos;
        }
        node.atom = std::string(src.substr(st, pos - st));
        return node;
    };
    return parseOne(parseOne);
}

struct KiPt {
    std::int64_t x = 0; // Nanometres: preserve sub-grid gaps after symbol rotation.
    std::int64_t y = 0;
    auto operator<=>(const KiPt&) const = default;
};

KiPt toKiPt(double x, double y) {
    return {std::llround(x * 1'000'000.0), std::llround(y * 1'000'000.0)};
}

} // namespace

CircuitImportResult importKicadSchText(const std::string& text, const std::string& label) {
    CircuitImportResult res;
    res.sourceFormat = "kicad_sch";
    res.sha256 = curriculum::Sha256::hashString(text);
    if (!label.empty()) res.metadata["source"] = label;

    const SExp root = parseSExp(text);
    if (!root.isList || root.items.empty() || root.items[0].atom != "kicad_sch") {
        res.error = "Archivo .kicad_sch invalido (falta cabecera kicad_sch)";
        return res;
    }
    if (auto* ver = root.findChild("version"); ver && ver->items.size() >= 2) {
        res.metadata["kicad_version"] = ver->items[1].atom;
    }

    // 1. Extraer posiciones locales de pines desde (lib_symbols (symbol ...))
    struct LibPin { std::string num; double x = 0.0; double y = 0.0; };
    std::map<std::string, std::vector<LibPin>> libPins;
    if (auto* libs = root.findChild("lib_symbols")) {
        for (const auto& sym : libs->items) {
            if (!sym.isList || sym.items.size() < 2 || sym.items[0].atom != "symbol") continue;
            const std::string libId = sym.items[1].atom;
            auto collectPins = [&](auto& self, const SExp& node) -> void {
                if (!node.isList || node.items.empty()) return;
                if (node.items[0].atom == "pin") {
                    LibPin lp;
                    if (auto* at = node.findChild("at"); at && at->items.size() >= 3) {
                        lp.x = std::atof(at->items[1].atom.c_str());
                        lp.y = std::atof(at->items[2].atom.c_str());
                    }
                    if (auto* nm = node.findChild("number"); nm && nm->items.size() >= 2) {
                        lp.num = nm->items[1].atom;
                    }
                    libPins[libId].push_back(std::move(lp));
                    return;
                }
                for (const auto& ch : node.items) {
                    if (ch.isList) self(self, ch);
                }
            };
            collectPins(collectPins, sym);
        }
    }

    // 2. Extraer cables, etiquetas y símbolos instanciados
    std::vector<std::pair<KiPt, KiPt>> wires;
    std::vector<std::pair<KiPt, std::string>> labels;
    struct KiSymInst {
        std::string libId, ref, val;
        double x = 0.0, y = 0.0, angleDeg = 0.0;
    };
    std::vector<KiSymInst> insts;

    for (const auto& item : root.items) {
        if (!item.isList || item.items.empty()) continue;
        const std::string& head = item.items[0].atom;
        if (head == "wire") {
            if (auto* pts = item.findChild("pts"); pts && pts->items.size() >= 3) {
                std::vector<KiPt> poly;
                for (std::size_t i = 1; i < pts->items.size(); ++i) {
                    const auto& xy = pts->items[i];
                    if (xy.isList && xy.items.size() >= 3 && xy.items[0].atom == "xy") {
                        poly.push_back(toKiPt(std::atof(xy.items[1].atom.c_str()),
                                              std::atof(xy.items[2].atom.c_str())));
                    }
                }
                for (std::size_t i = 1; i < poly.size(); ++i) wires.emplace_back(poly[i - 1], poly[i]);
            }
        } else if (head == "label" || head == "global_label" || head == "hierarchical_label") {
            if (item.items.size() >= 2) {
                if (auto* at = item.findChild("at"); at && at->items.size() >= 3) {
                    labels.emplace_back(toKiPt(std::atof(at->items[1].atom.c_str()),
                                               std::atof(at->items[2].atom.c_str())),
                                        item.items[1].atom);
                }
            }
        } else if (head == "symbol") {
            KiSymInst si;
            if (auto* lid = item.findChild("lib_id"); lid && lid->items.size() >= 2) si.libId = lid->items[1].atom;
            if (auto* at = item.findChild("at"); at && at->items.size() >= 3) {
                si.x = std::atof(at->items[1].atom.c_str());
                si.y = std::atof(at->items[2].atom.c_str());
                if (at->items.size() >= 4) si.angleDeg = std::atof(at->items[3].atom.c_str());
            }
            for (const auto& ch : item.items) {
                if (ch.isList && ch.items.size() >= 3 && ch.items[0].atom == "property") {
                    if (ch.items[1].atom == "Reference") si.ref = ch.items[2].atom;
                    else if (ch.items[1].atom == "Value") si.val = ch.items[2].atom;
                }
            }
            if (!si.libId.empty()) insts.push_back(std::move(si));
        }
    }

    // Union-Find sobre coordenadas KiCad
    std::map<KiPt, KiPt> parent;
    auto ensure = [&](KiPt p) { parent.try_emplace(p, p); };
    auto findR = [&](KiPt p) {
        ensure(p);
        while (parent[p] != p) { parent[p] = parent[parent[p]]; p = parent[p]; }
        return p;
    };
    auto unite = [&](KiPt a, KiPt b) {
        a = findR(a); b = findR(b);
        if (a != b) parent[std::max(a, b)] = std::min(a, b);
    };
    auto snapWire = [&](KiPt p) {
        ensure(p);
        for (const auto& [a, b] : wires) {
            if (a.x == b.x && p.x == a.x &&
                p.y >= std::min(a.y, b.y) && p.y <= std::max(a.y, b.y)) {
                unite(p, a);
            } else if (a.y == b.y && p.y == a.y &&
                       p.x >= std::min(a.x, b.x) && p.x <= std::max(a.x, b.x)) {
                unite(p, a);
            }
        }
    };

    for (const auto& [a, b] : wires) unite(a, b);
    for (const auto& [a, b] : wires) { snapWire(a); snapWire(b); }

    std::map<KiPt, std::string> rootNames;
    std::map<std::string, KiPt> labelFirst;
    for (const auto& [pt, nm] : labels) {
        snapWire(pt);
        const std::string nn = normNode(nm);
        auto [it, ins] = labelFirst.emplace(nn, pt);
        if (!ins) unite(it->second, pt);
    }

    // Transformar pines locales de símbolos KiCad (eje Y de símbolo es +arriba, en hoja es +abajo)
    auto pinWorldPos = [](const KiSymInst& si, const LibPin& lp) -> KiPt {
        const double rad = si.angleDeg * std::numbers::pi / 180.0;
        const double ca = std::cos(rad), sa = std::sin(rad);
        const double rx = lp.x * ca - lp.y * sa;
        const double ry = lp.x * sa + lp.y * ca;
        return toKiPt(si.x + rx, si.y - ry);
    };

    // Power GND symbols también nombran la red "0"
    for (const auto& si : insts) {
        const std::string lidUp = toUpper(si.libId);
        if (lidUp.find("POWER:GND") != std::string::npos || toUpper(si.val) == "GND") {
            auto it = libPins.find(si.libId);
            if (it != libPins.end() && !it->second.empty()) {
                KiPt gp = pinWorldPos(si, it->second[0]);
                snapWire(gp);
                auto [lit, ins] = labelFirst.emplace("0", gp);
                if (!ins) unite(lit->second, gp);
            } else {
                KiPt gp = toKiPt(si.x, si.y);
                snapWire(gp);
                auto [lit, ins] = labelFirst.emplace("0", gp);
                if (!ins) unite(lit->second, gp);
            }
        }
    }

    for (const auto& [nm, pt] : labelFirst) {
        rootNames[findR(pt)] = nm;
    }
    int anon = 1;
    auto netFor = [&](KiPt p) {
        snapWire(p);
        KiPt r = findR(p);
        auto it = rootNames.find(r);
        if (it != rootNames.end()) return it->second;
        std::string nm = "N" + std::to_string(anon++);
        rootNames[r] = nm;
        return nm;
    };

    std::set<std::string> netSet;
    for (const auto& si : insts) {
        const std::string lidUp = toUpper(si.libId);
        if (lidUp.find("POWER:") == 0 || lidUp.find("PWR_FLAG") != std::string::npos) continue;
        auto pit = libPins.find(si.libId);
        if (pit == libPins.end() || pit->second.size() < 2) {
            res.unsupportedLines.push_back(si.ref + ":" + si.libId);
            continue;
        }
        // Ordenar pines por número ("1", "2", "3"...)
        auto pins = pit->second;
        std::sort(pins.begin(), pins.end(), [](const LibPin& a, const LibPin& b) {
            return std::atoi(a.num.c_str()) < std::atoi(b.num.c_str());
        });

        lab::Element el;
        el.id = si.ref;
        el.a = netFor(pinWorldPos(si, pins[0]));
        el.b = netFor(pinWorldPos(si, pins[1]));
        bool okV = false;
        double v = parseSpiceNumber(si.val, okV);
        bool mapped = false;

        if ((lidUp.find(":R") != std::string::npos || (!si.ref.empty() && si.ref[0] == 'R')) && okV) {
            el.kind = lab::Element::Kind::Resistor; el.R = std::max(1e-9, v); mapped = true;
        } else if ((lidUp.find(":C") != std::string::npos || (!si.ref.empty() && si.ref[0] == 'C')) && okV) {
            el.kind = lab::Element::Kind::Capacitor; el.C = std::max(1e-18, v); mapped = true;
        } else if ((lidUp.find(":L") != std::string::npos || (!si.ref.empty() && si.ref[0] == 'L')) && okV) {
            el.kind = lab::Element::Kind::Inductor; el.L = std::max(1e-15, v); mapped = true;
        } else if (lidUp.find("VSOURCE") != std::string::npos || lidUp.find("PSU") != std::string::npos ||
                   (!si.ref.empty() && si.ref[0] == 'V')) {
            el.kind = lab::Element::Kind::VSource;
            el.source.value = okV ? v : 0.0;
            mapped = okV;
        } else if (lidUp.find(":D") != std::string::npos || (!si.ref.empty() && si.ref[0] == 'D')) {
            el.kind = (lidUp.find("ZENER") != std::string::npos) ? lab::Element::Kind::Zener
                                                                 : lab::Element::Kind::Diode;
            if (lidUp.find("LED") != std::string::npos) {
                el.subtype = "LED";
                el.Is = 1e-18;
                el.n = 2.0;
            }
            mapped = true;
        }

        if (mapped) {
            netSet.insert(el.a);
            netSet.insert(el.b);
            res.elements.push_back(std::move(el));
        } else {
            res.unsupportedLines.push_back(si.ref + ":" + si.libId + "=" + si.val);
        }
    }

    res.nets.assign(netSet.begin(), netSet.end());
    res.metadata["wire_count"] = std::to_string(wires.size());
    res.metadata["label_count"] = std::to_string(labels.size());
    res.metadata["symbol_count"] = std::to_string(insts.size());
    res.ok = !res.elements.empty();
    if (!res.ok) res.error = "No se encontraron componentes electricos traducibles en .kicad_sch";
    return res;
}

CircuitImportResult importKicadSchFile(const std::filesystem::path& path) {
    try {
        auto isGlobalPowerNet = [](const std::string& net) -> bool {
            if (net.empty() || net == "0") return true;
            const std::string up = toUpper(net);
            return up == "GND" || up == "AGND" || up == "DGND" || up == "PGND" ||
                   up == "VCC" || up == "VDD" || up == "VSS" || up == "VEE" ||
                   up.rfind("+3", 0) == 0 || up.rfind("+5", 0) == 0 ||
                   up.rfind("+12", 0) == 0 || up.rfind("-12", 0) == 0 ||
                   up.rfind("+15", 0) == 0 || up.rfind("-15", 0) == 0;
        };
        auto findAtPos = [](const SExp& node, double& ox, double& oy) -> bool {
            for (const auto& it : node.items) {
                if (it.isList && it.items.size() >= 3 && it.items[0].atom == "at") {
                    ox = std::atof(it.items[1].atom.c_str());
                    oy = std::atof(it.items[2].atom.c_str());
                    return true;
                }
            }
            return false;
        };
        std::set<std::string> activeStack;
        std::function<CircuitImportResult(const std::filesystem::path&, int, const std::string&)> loadSheet =
            [&](const std::filesystem::path& sp, int depth, const std::string& prefix) -> CircuitImportResult {
                const std::string key = std::filesystem::weakly_canonical(sp).string();
                auto bytes = detail::readBounded(sp, 16u << 20);
                const std::string text(bytes.begin(), bytes.end());
                auto r = importKicadSchText(text, sp.filename().string());
                if (depth >= 8 || !activeStack.insert(key).second) return r;
                struct StackGuard {
                    std::set<std::string>& s;
                    std::string k;
                    ~StackGuard() { s.erase(k); }
                } stackGuard{activeStack, key};

                // Resolve hierarchical child sheets: (sheet ... (property "Sheetfile" ...) (pin "Name" ... (at x y)))
                const SExp root = parseSExp(text);
                int childSheets = 0;
                int sheetIndex = 0;
                if (root.isList && !root.items.empty()) {
                    // Build parent label/wire coordinate map so sheet pins bind to parent net names
                    std::map<std::pair<long long, long long>, std::string> parentLabelByPt;
                    std::vector<std::pair<std::pair<long long, long long>, std::pair<long long, long long>>> parentWires;
                    auto qPt = [](double x, double y) -> std::pair<long long, long long> {
                        return {static_cast<long long>(std::llround(x * 100.0)),
                                static_cast<long long>(std::llround(y * 100.0))};
                    };
                    for (const auto& node : root.items) {
                        if (!node.isList || node.items.size() < 2) continue;
                        const std::string& tag = node.items[0].atom;
                        if (tag == "label" || tag == "global_label" || tag == "hierarchical_label") {
                            double lx = 0, ly = 0;
                            if (findAtPos(node, lx, ly)) {
                                std::string nm = node.items[1].atom;
                                if (toUpper(nm) == "GND") nm = "0";
                                parentLabelByPt[qPt(lx, ly)] = nm;
                            }
                        } else if (tag == "wire") {
                            for (const auto& sub : node.items) {
                                if (sub.isList && sub.items.size() >= 3 && sub.items[0].atom == "pts") {
                                    std::vector<std::pair<long long, long long>> pts;
                                    for (std::size_t pi = 1; pi < sub.items.size(); ++pi) {
                                        if (sub.items[pi].isList && sub.items[pi].items.size() >= 3 &&
                                            sub.items[pi].items[0].atom == "xy") {
                                            pts.push_back(qPt(std::atof(sub.items[pi].items[1].atom.c_str()),
                                                              std::atof(sub.items[pi].items[2].atom.c_str())));
                                        }
                                    }
                                    for (std::size_t pi = 1; pi < pts.size(); ++pi) {
                                        parentWires.emplace_back(pts[pi - 1], pts[pi]);
                                    }
                                }
                            }
                        }
                    }
                    auto resolveParentNetAt = [&](double px, double py, const std::string& fallbackPinName) -> std::string {
                        const auto start = qPt(px, py);
                        if (auto it = parentLabelByPt.find(start); it != parentLabelByPt.end()) return it->second;
                        // BFS over parent wires from sheet pin point to find a touching label
                        std::set<std::pair<long long, long long>> seen{start};
                        std::vector<std::pair<long long, long long>> queue{start};
                        for (std::size_t qi = 0; qi < queue.size(); ++qi) {
                            const auto cur = queue[qi];
                            if (auto it = parentLabelByPt.find(cur); it != parentLabelByPt.end()) return it->second;
                            for (const auto& [a, b] : parentWires) {
                                if (a == cur && seen.insert(b).second) queue.push_back(b);
                                else if (b == cur && seen.insert(a).second) queue.push_back(a);
                            }
                        }
                        return fallbackPinName;
                    };

                    std::set<std::string> netSet(r.nets.begin(), r.nets.end());
                    for (const auto& ch : root.items) {
                        if (!ch.isList || ch.items.empty() || ch.items[0].atom != "sheet") continue;
                        std::string sheetName, sheetFile;
                        std::map<std::string, std::string> pinBindings; // child hierarchical_label -> parent net
                        for (const auto& prop : ch.items) {
                            if (prop.isList && prop.items.size() >= 3 && prop.items[0].atom == "property") {
                                if (prop.items[1].atom == "Sheetname") sheetName = prop.items[2].atom;
                                else if (prop.items[1].atom == "Sheetfile") sheetFile = prop.items[2].atom;
                            } else if (prop.isList && prop.items.size() >= 2 && prop.items[0].atom == "pin") {
                                const std::string pinName = prop.items[1].atom;
                                double px = 0, py = 0;
                                if (findAtPos(prop, px, py)) {
                                    pinBindings[pinName] = resolveParentNetAt(px, py, pinName);
                                } else {
                                    pinBindings[pinName] = pinName;
                                }
                            }
                        }
                        if (sheetFile.empty()) continue;
                        const auto childPath = sp.parent_path() / std::filesystem::u8path(sheetFile);
                        std::error_code ec;
                        if (!std::filesystem::is_regular_file(childPath, ec)) {
                            r.warnings.push_back("Hoja jerarquica no encontrada: " + sheetFile);
                            continue;
                        }
                        ++sheetIndex;
                        const std::string childPrefix = prefix + (sheetName.empty() ? ("S" + std::to_string(sheetIndex)) : sheetName) + "_";
                        auto sub = loadSheet(childPath, depth + 1, childPrefix);
                        if (sub.ok) {
                            ++childSheets;
                            auto mapChildNet = [&](const std::string& net) -> std::string {
                                if (net.empty()) return net;
                                if (auto pit = pinBindings.find(net); pit != pinBindings.end()) return pit->second;
                                if (isGlobalPowerNet(net)) return net;
                                return childPrefix + net;
                            };
                            for (auto& el : sub.elements) {
                                el.id = childPrefix + el.id;
                                el.a = mapChildNet(el.a);
                                el.b = mapChildNet(el.b);
                                if (!el.c.empty()) el.c = mapChildNet(el.c);
                                if (!el.d.empty()) el.d = mapChildNet(el.d);
                                if (!el.e.empty()) el.e = mapChildNet(el.e);
                                netSet.insert(el.a);
                                netSet.insert(el.b);
                                if (!el.c.empty()) netSet.insert(el.c);
                                r.elements.push_back(std::move(el));
                            }
                            for (const auto& n : sub.nets) netSet.insert(mapChildNet(n));
                        }
                    }
                    r.nets.assign(netSet.begin(), netSet.end());
                }
                if (childSheets > 0) {
                    r.metadata["hierarchical_sheets"] = std::to_string(childSheets);
                    r.ok = !r.elements.empty();
                    if (r.ok) r.error.clear();
                }
                return r;
            };
        return loadSheet(path, 0, "");
    } catch (const std::exception& ex) {
        CircuitImportResult r;
        r.sourceFormat = "kicad_sch";
        r.error = ex.what();
        return r;
    }
}

// ============================================================================
// 4. Touchstone RF (.s1p / .s2p / .snp)
// ============================================================================

TouchstoneData importTouchstoneText(const std::string& text, int portHint) {
    TouchstoneData ts;
    ts.sha256 = curriculum::Sha256::hashString(text);
    ts.nPorts = (portHint >= 1 && portHint <= 16) ? portHint : 1;

    double freqMult = 1e9;
    std::vector<double> numericTokens;
    std::istringstream iss(text);
    std::string line;
    bool sawOption = false;
    bool explicitPorts = (portHint >= 1 && portHint <= 16);

    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (auto bang = line.find('!'); bang != std::string::npos) {
            std::string cmt = trim(line.substr(bang + 1));
            if (!cmt.empty()) ts.comments.push_back(cmt);
            line = line.substr(0, bang);
        }
        line = trim(line);
        if (line.empty()) continue;
        // Touchstone 2.0 bracketed metadata keywords ([Version], [Number of Ports], [Reference], etc.)
        if (line[0] == '[') {
            const std::string up = toUpper(line);
            if (up.rfind("[NUMBER OF PORTS]", 0) == 0) {
                const int np = std::atoi(trim(line.substr(17)).c_str());
                if (np >= 1 && np <= 16) {
                    ts.nPorts = np;
                    explicitPorts = true;
                }
            } else if (up.rfind("[REFERENCE]", 0) == 0) {
                auto rtoks = splitWs(line.substr(11));
                if (!rtoks.empty()) {
                    const double r0 = std::atof(rtoks[0].c_str());
                    if (r0 > 0.0) ts.z0 = r0;
                }
            }
            continue;
        }
        if (line[0] == '#') {
            sawOption = true;
            auto toks = splitWs(toUpper(line.substr(1)));
            for (std::size_t i = 0; i < toks.size(); ++i) {
                const auto& t = toks[i];
                if (t == "HZ") { ts.freqUnit = "HZ"; freqMult = 1.0; }
                else if (t == "KHZ") { ts.freqUnit = "KHZ"; freqMult = 1e3; }
                else if (t == "MHZ") { ts.freqUnit = "MHZ"; freqMult = 1e6; }
                else if (t == "GHZ") { ts.freqUnit = "GHZ"; freqMult = 1e9; }
                else if (t == "RI" || t == "MA" || t == "DB") { ts.dataFormat = t; }
                else if (t == "R" && i + 1 < toks.size()) {
                    ts.z0 = std::atof(toks[++i].c_str());
                }
            }
            continue;
        }
        auto toks = splitWs(line);
        if (!explicitPorts && numericTokens.empty()) {
            if (toks.size() == 3) ts.nPorts = 1;
            else if (toks.size() == 9) ts.nPorts = 2;
            else if (toks.size() == 7) ts.nPorts = 3; // Touchstone 3-port row 1: freq + 3 pairs
        }
        for (const auto& t : toks) {
            try { numericTokens.push_back(std::stod(t)); } catch (...) {}
        }
    }

    if (!sawOption && numericTokens.empty()) {
        ts.error = "Archivo Touchstone vacio o sin cabecera de opciones";
        return ts;
    }

    const std::size_t valsPerRow = 1u + 2u * static_cast<std::size_t>(ts.nPorts * ts.nPorts);
    auto pairToComplex = [&](double a, double b) -> std::complex<double> {
        if (ts.dataFormat == "RI") return {a, b};
        const double rad = b * std::numbers::pi / 180.0;
        const double mag = (ts.dataFormat == "DB") ? std::pow(10.0, a / 20.0) : a;
        return {mag * std::cos(rad), mag * std::sin(rad)};
    };

    for (std::size_t i = 0; i + valsPerRow <= numericTokens.size(); i += valsPerRow) {
        TouchstonePoint pt;
        pt.freqHz = numericTokens[i] * freqMult;
        const int n2 = ts.nPorts * ts.nPorts;
        pt.sMatrix.reserve(static_cast<std::size_t>(n2));
        for (int k = 0; k < n2; ++k) {
            pt.sMatrix.push_back(pairToComplex(numericTokens[i + 1 + 2u * k], numericTokens[i + 2 + 2u * k]));
        }
        // En Touchstone 2-puertos, el orden oficial es S11, S21, S12, S22; en N!=2 es fila-mayor (S21 en índice N)
        const std::complex<double> s11 = pt.sMatrix[0];
        pt.s11Mag = std::abs(s11);
        pt.vswr = (pt.s11Mag >= 0.999999) ? 1e6 : (1.0 + pt.s11Mag) / (1.0 - pt.s11Mag);
        pt.returnLossDb = (pt.s11Mag < 1e-12) ? 240.0 : -20.0 * std::log10(pt.s11Mag);
        if (ts.nPorts >= 2) {
            const std::size_t s21Idx = (ts.nPorts == 2) ? 1u : static_cast<std::size_t>(ts.nPorts);
            if (s21Idx < pt.sMatrix.size()) {
                const double s21Mag = std::abs(pt.sMatrix[s21Idx]);
                pt.insertionLossDb = (s21Mag < 1e-12) ? 240.0 : -20.0 * std::log10(s21Mag);
            }
        }
        const std::complex<double> denom = std::complex<double>(1.0, 0.0) - s11;
        pt.zIn = (std::abs(denom) < 1e-12) ? std::complex<double>(1e9, 0.0)
                                           : ts.z0 * (std::complex<double>(1.0, 0.0) + s11) / denom;
        ts.points.push_back(std::move(pt));
    }

    ts.ok = !ts.points.empty();
    if (!ts.ok) ts.error = "Sin puntos de frecuencia validos en archivo Touchstone";
    return ts;
}

TouchstoneData importTouchstoneFile(const std::filesystem::path& path) {
    try {
        int hint = 0;
        const std::string ext = toLower(path.extension().string());
        if (ext.size() >= 4 && ext[0] == '.' && ext[1] == 's' && ext.back() == 'p') {
            const std::string numPart = ext.substr(2, ext.size() - 3);
            bool allDig = !numPart.empty() && std::all_of(numPart.begin(), numPart.end(), [](unsigned char ch) {
                return std::isdigit(ch) != 0;
            });
            if (allDig) hint = std::atoi(numPart.c_str());
        }
        auto bytes = detail::readBounded(path, 16u << 20);
        return importTouchstoneText(std::string(bytes.begin(), bytes.end()), hint);
    } catch (const std::exception& ex) {
        TouchstoneData ts;
        ts.error = ex.what();
        return ts;
    }
}

TouchstonePoint interpolateTouchstone(const TouchstoneData& ts, double freqHz, bool* okOut) {
    if (okOut) *okOut = false;
    TouchstonePoint out;
    if (!ts.ok || ts.points.empty() || !std::isfinite(freqHz)) return out;
    if (ts.points.size() == 1 || freqHz <= ts.points.front().freqHz) {
        out = ts.points.front();
        out.freqHz = freqHz;
        if (okOut) *okOut = true;
        return out;
    }
    if (freqHz >= ts.points.back().freqHz) {
        out = ts.points.back();
        out.freqHz = freqHz;
        if (okOut) *okOut = true;
        return out;
    }
    std::size_t hi = 1;
    while (hi < ts.points.size() && ts.points[hi].freqHz < freqHz) ++hi;
    if (hi >= ts.points.size()) hi = ts.points.size() - 1;
    const auto& p0 = ts.points[hi - 1];
    const auto& p1 = ts.points[hi];
    const double df = p1.freqHz - p0.freqHz;
    const double alpha = (std::fabs(df) > 1e-18) ? std::clamp((freqHz - p0.freqHz) / df, 0.0, 1.0) : 0.0;
    const std::size_t n = std::min(p0.sMatrix.size(), p1.sMatrix.size());
    out.freqHz = freqHz;
    out.sMatrix.resize(n);
    for (std::size_t i = 0; i < n; ++i) {
        out.sMatrix[i] = p0.sMatrix[i] * (1.0 - alpha) + p1.sMatrix[i] * alpha;
    }
    if (!out.sMatrix.empty()) {
        const auto s11 = out.sMatrix[0];
        out.s11Mag = std::abs(s11);
        out.vswr = (out.s11Mag >= 0.999999) ? 1e6 : (1.0 + out.s11Mag) / (1.0 - out.s11Mag);
        out.returnLossDb = (out.s11Mag < 1e-12) ? 240.0 : -20.0 * std::log10(out.s11Mag);
        if (ts.nPorts >= 2) {
            const std::size_t s21Idx = (ts.nPorts == 2) ? 1u : static_cast<std::size_t>(ts.nPorts);
            if (s21Idx < out.sMatrix.size()) {
                const double s21Mag = std::abs(out.sMatrix[s21Idx]);
                out.insertionLossDb = (s21Mag < 1e-12) ? 240.0 : -20.0 * std::log10(s21Mag);
            }
        }
        const std::complex<double> denom = std::complex<double>(1.0, 0.0) - s11;
        out.zIn = (std::abs(denom) < 1e-12) ? std::complex<double>(1e9, 0.0)
                                            : ts.z0 * (std::complex<double>(1.0, 0.0) + s11) / denom;
    }
    if (okOut) *okOut = true;
    return out;
}

std::string exportTouchstoneText(const TouchstoneData& ts) {
    std::ostringstream os;
    os << "! Exported by Emulador de Electronica (Plan v3)\n";
    os << "# HZ S RI R " << std::setprecision(8) << ts.z0 << "\n";
    os << std::setprecision(10);
    for (const auto& pt : ts.points) {
        os << pt.freqHz;
        for (const auto& s : pt.sMatrix) {
            os << " " << s.real() << " " << s.imag();
        }
        os << "\n";
    }
    return os.str();
}

std::string touchstoneToJson(const TouchstoneData& ts) {
    using namespace curriculum::detail;
    std::ostringstream os;
    os << "{\"ok\":" << boolean(ts.ok)
       << ",\"error\":" << q(ts.error)
       << ",\"sha256\":" << q(ts.sha256)
       << ",\"nPorts\":" << ts.nPorts
       << ",\"z0\":" << ts.z0
       << ",\"freqUnit\":" << q(ts.freqUnit)
       << ",\"dataFormat\":" << q(ts.dataFormat)
       << ",\"pointCount\":" << ts.points.size()
       << ",\"points\":[";
    for (std::size_t i = 0; i < ts.points.size(); ++i) {
        if (i > 0) os << ',';
        const auto& p = ts.points[i];
        os << "{\"freqHz\":" << std::setprecision(10) << p.freqHz
           << ",\"s11Mag\":" << p.s11Mag
           << ",\"vswr\":" << p.vswr
           << ",\"returnLossDb\":" << p.returnLossDb
           << ",\"insertionLossDb\":" << p.insertionLossDb
           << ",\"zInRe\":" << p.zIn.real()
           << ",\"zInIm\":" << p.zIn.imag() << "}";
    }
    os << "]}";
    return os.str();
}

// ============================================================================
// 5. Analizador de Código Multi-Archivo, 7z/ZIP/JAR y Cabeceras Binarias/Docs
// ============================================================================

CodeModuleInfo analyzeCodeModuleText(const std::string& text, const std::string& pathHint) {
    CodeModuleInfo info;
    info.path = pathHint;
    const std::string low = toLower(pathHint);
    if (low.ends_with(".py")) info.language = "python";
    else if (low.ends_with(".c")) info.language = "c";
    else if (low.ends_with(".cpp") || low.ends_with(".cc")) info.language = "cpp";
    else if (low.ends_with(".h") || low.ends_with(".hpp")) info.language = "header";
    else if (low.ends_with(".asm") || low.ends_with(".s")) info.language = "asm";
    else if (low.ends_with(".pde") || low.ends_with(".ino")) info.language = "arduino";
    else if (low.ends_with(".sh")) info.language = "shell";
    else if (low.find("makefile") != std::string::npos) info.language = "makefile";
    else info.language = "text";

    std::set<std::string> imports, symbols, hw;
    std::istringstream iss(text);
    std::string line;
    while (std::getline(iss, line)) {
        ++info.lineCount;
        std::string t = trim(line);
        if (t.empty()) continue;

        if (info.language == "python") {
            if (t.rfind("import ", 0) == 0 || t.rfind("from ", 0) == 0) {
                imports.insert(t);
            } else if (t.rfind("def ", 0) == 0 || t.rfind("class ", 0) == 0) {
                auto end = t.find_first_of("(:");
                if (end != std::string::npos) symbols.insert(trim(t.substr(0, end)));
            }
            if (t.find("MAX30102") != std::string::npos || t.find("0x57") != std::string::npos) hw.insert("I2C:0x57(MAX30102)");
            if (t.find("ADS1115") != std::string::npos || t.find("0x48") != std::string::npos || t.find("a_mmhg") != std::string::npos) hw.insert("I2C:0x48(ADS1115)");
            if (t.find("smbus") != std::string::npos) hw.insert("I2C:smbus2");
            if (t.find("RPi.GPIO") != std::string::npos) hw.insert("GPIO:RPi.GPIO");
            if (t.find("paho.mqtt") != std::string::npos || t.find("ModuloMQTT") != std::string::npos) hw.insert("NET:MQTT");
            if (t.find("pyairtable") != std::string::npos || t.find("airtable_db") != std::string::npos) hw.insert("DB:Airtable");
            if (t.find("pygame") != std::string::npos) hw.insert("UI:Pygame");
            if (t.find("gi.repository") != std::string::npos || t.find("Gtk") != std::string::npos) hw.insert("UI:GTK3");
        } else if (info.language == "c" || info.language == "cpp" || info.language == "header" || info.language == "arduino") {
            if (t.rfind("#include", 0) == 0) imports.insert(t);
        } else if (info.language == "makefile") {
            auto col = t.find(':');
            if (col != std::string::npos && t[0] != '#' && t[0] != '\t' && t.find('=') == std::string::npos) {
                symbols.insert("target:" + trim(t.substr(0, col)));
            }
        }
    }
    info.imports.assign(imports.begin(), imports.end());
    info.symbols.assign(symbols.begin(), symbols.end());
    info.hardwareSignals.assign(hw.begin(), hw.end());
    return info;
}

namespace {

std::filesystem::path find7zBin() {
    static const std::vector<std::filesystem::path> kCands = {
        "D:/DevTools/7-Zip-24.08/7z.exe",
        "C:/Program Files/7-Zip/7z.exe",
        "C:/Program Files (x86)/7-Zip/7z.exe"
    };
    std::error_code ec;
    for (const auto& p : kCands) if (std::filesystem::is_regular_file(p, ec)) return p;
    return {};
}

std::string run7zReadOnlyText(const std::filesystem::path& sz,
                              const std::wstring& argsW,
                              std::size_t maxBytes) {
    std::string out;
#ifdef _WIN32
    const std::wstring cmd = L"\"\"" + sz.wstring() + L"\" " + argsW + L" 2>nul\"";
    FILE* pipe = _wpopen(cmd.c_str(), L"rb");
    if (!pipe) return out;
    char buf[4096];
    std::size_t n = 0;
    while ((n = std::fread(buf, 1, sizeof(buf), pipe)) > 0) {
        if (out.size() + n > maxBytes) break;
        out.append(buf, n);
    }
    (void)_pclose(pipe);
#else
    (void)sz; (void)argsW; (void)maxBytes;
#endif
    return out;
}

} // namespace

ArchiveInspectionResult inspect7zArchiveReadOnly(const std::filesystem::path& path) {
    ArchiveInspectionResult res;
    res.archiveType = "7z";
    try {
        auto bytes = detail::readBounded(path, 128u << 20);
        res.sha256 = curriculum::Sha256::hashBytes(bytes);
        if (bytes.size() < 6 || bytes[0] != '7' || bytes[1] != 'z' || bytes[2] != 0xBC || bytes[3] != 0xAF) {
            res.error = "Cabecera 7z invalida";
            return res;
        }
        const auto sz = find7zBin();
        if (sz.empty()) {
            res.ok = true;
            res.warnings.push_back("7z.exe no disponible localmente; solo se valido cabecera 7z y SHA-256.");
            return res;
        }
        const std::wstring qPath = L"\"" + path.wstring() + L"\"";
        const std::string slt = run7zReadOnlyText(sz, L"l -slt -bd " + qPath, 4u << 20);
        std::istringstream iss(slt);
        std::string line;
        bool inEntries = false;
        std::string curPath;
        bool curIsFolder = false;
        auto flushEntry = [&]() {
            if (!curPath.empty() && !curIsFolder) {
                std::replace(curPath.begin(), curPath.end(), '\\', '/');
                res.entries.push_back(curPath);
                std::string ext = toLower(std::filesystem::path(curPath).extension().string());
                res.extensionCounts[ext.empty() ? "(sin_ext)" : ext]++;
            }
            curPath.clear();
            curIsFolder = false;
        };
        while (std::getline(iss, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line == "----------") { inEntries = true; continue; }
            if (!inEntries) continue;
            if (line.empty()) { flushEntry(); continue; }
            if (line.rfind("Path = ", 0) == 0) curPath = line.substr(7);
            else if (line.rfind("Folder = +", 0) == 0 || line.rfind("Attributes = D", 0) == 0) curIsFolder = true;
        }
        flushEntry();

        // Analizar estáticamente (solo lectura, sin ejecutar) los módulos .py internos
        std::set<std::string> uiSet, i2cSet, depSet;
        for (const auto& entry : res.entries) {
            if (toLower(entry).ends_with(".py") && res.codeModules.size() < 32) {
                std::wstring mW;
                bool safe = true;
                for (unsigned char c : entry) {
                    if (c == '"' || c == '&' || c == '|' || c == ';') { safe = false; break; }
                    mW.push_back(static_cast<wchar_t>(c));
                }
                if (!safe) continue;
                const std::string src = run7zReadOnlyText(sz, L"e -so -bd " + qPath + L" \"" + mW + L"\"", 512u << 10);
                if (!src.empty()) {
                    auto mod = analyzeCodeModuleText(src, entry);
                    for (const auto& hw : mod.hardwareSignals) {
                        if (hw.find("MAX30102") != std::string::npos) { res.biomedicalArch.hasMax30102 = true; i2cSet.insert("0x57"); }
                        if (hw.find("ADS1115") != std::string::npos) { res.biomedicalArch.hasAds1115 = true; i2cSet.insert("0x48"); }
                        if (hw.find("GPIO") != std::string::npos) res.biomedicalArch.hasRpiGpio = true;
                        if (hw.find("MQTT") != std::string::npos) res.biomedicalArch.hasMqtt = true;
                        if (hw.find("Airtable") != std::string::npos) res.biomedicalArch.hasAirtable = true;
                        if (hw.rfind("UI:", 0) == 0) uiSet.insert(hw.substr(3));
                    }
                    for (const auto& imp : mod.imports) {
                        if (imp.find("mqtt_modulo") != std::string::npos || imp.find("airtable_db") != std::string::npos ||
                            imp.find("subir_medicion") != std::string::npos || imp.find("config") != std::string::npos) {
                            depSet.insert(entry + " -> " + imp);
                        }
                    }
                    res.codeModules.push_back(std::move(mod));
                }
            }
        }
        res.biomedicalArch.detected = res.biomedicalArch.hasMax30102 || res.biomedicalArch.hasAds1115;
        res.biomedicalArch.uiFrameworks.assign(uiSet.begin(), uiSet.end());
        res.biomedicalArch.i2cAddresses.assign(i2cSet.begin(), i2cSet.end());
        res.biomedicalArch.internalModuleDeps.assign(depSet.begin(), depSet.end());
        res.ok = true;
    } catch (const std::exception& ex) {
        res.error = ex.what();
    }
    return res;
}

ArchiveInspectionResult inspectZipOrJarReadOnly(std::span<const std::uint8_t> data,
                                                const std::string& fileNameHint) {
    ArchiveInspectionResult res;
    const std::string ext = toLower(std::filesystem::path(fileNameHint).extension().string());
    if (ext == ".jar") res.archiveType = "jar";
    else if (ext == ".docx" || ext == ".pptx" || ext == ".xlsx") res.archiveType = "ooxml";
    else res.archiveType = "zip";
    res.sha256 = curriculum::Sha256::hashBytes(data);

    const auto zip = openZipBytes(data, 16384);
    if (!zip.ok) {
        res.error = zip.error;
        return res;
    }
    int slides = 0, sheets = 0;
    for (const auto& e : zip.entries) {
        if (e.name.ends_with("/")) continue;
        res.entries.push_back(e.name);
        std::string mExt = toLower(std::filesystem::path(e.name).extension().string());
        res.extensionCounts[mExt.empty() ? "(sin_ext)" : mExt]++;
        if (e.name.rfind("ppt/slides/slide", 0) == 0 && mExt == ".xml") ++slides;
        if (e.name.rfind("xl/worksheets/sheet", 0) == 0 && mExt == ".xml") ++sheets;
    }
    if (res.archiveType == "jar" && zip.has("META-INF/MANIFEST.MF")) {
        if (auto mf = zip.readText("META-INF/MANIFEST.MF", 64u << 10)) {
            std::istringstream iss(*mf);
            std::string l;
            while (std::getline(iss, l)) {
                auto col = l.find(':');
                if (col != std::string::npos) {
                    const std::string k = trim(l.substr(0, col));
                    const std::string v = trim(l.substr(col + 1));
                    if (k == "Main-Class" || k == "Manifest-Version") res.metadata[k] = v;
                }
            }
        }
    }
    if (slides > 0) res.metadata["pptx_slides"] = std::to_string(slides);
    if (sheets > 0) res.metadata["xlsx_worksheets"] = std::to_string(sheets);
    if (zip.has("word/document.xml")) res.metadata["docx_document_xml"] = "present";
    res.ok = true;
    return res;
}

BinaryDocumentMeta inspectBinaryOrDocumentHeader(std::span<const std::uint8_t> data,
                                                 const std::string& fileNameHint) {
    BinaryDocumentMeta m;
    if (data.empty()) return m;

    // ELF32 / ELF64
    if (data.size() >= 20 && data[0] == 0x7F && data[1] == 'E' && data[2] == 'L' && data[3] == 'F') {
        const std::uint8_t cls = data[4];
        const std::uint8_t endian = data[5];
        const std::uint16_t eType = static_cast<std::uint16_t>(data[16] | (data[17] << 8));
        const std::uint16_t eMach = static_cast<std::uint16_t>(data[18] | (data[19] << 8));
        m.detectedType = (cls == 2) ? "elf64" : "elf32";
        m.fields["elf_class"] = (cls == 2) ? "ELF64" : "ELF32";
        m.fields["endian"] = (endian == 1) ? "little" : "big";
        m.fields["e_type"] = (eType == 2) ? "ET_EXEC" : (eType == 3 ? "ET_DYN" : std::to_string(eType));
        m.fields["e_machine"] = (eMach == 62) ? "x86-64" : (eMach == 243 ? "RISC-V" : (eMach == 40 ? "ARM" : std::to_string(eMach)));
        m.ok = true;
        return m;
    }

    // Icarus Verilog VVP script disfrazado de .exe (ej. suma_tb.exe)
    if (data.size() >= 16 && data[0] == '#' && data[1] == '!') {
        std::string head(reinterpret_cast<const char*>(data.data()), std::min<std::size_t>(data.size(), 160));
        if (head.find("vvp") != std::string::npos || head.find(":ivl_version") != std::string::npos) {
            m.detectedType = "iverilog_vvp";
            m.fields["shebang"] = trim(head.substr(0, head.find('\n')));
            m.ok = true;
            return m;
        }
    }

    // Win32 PE
    if (data.size() >= 64 && data[0] == 'M' && data[1] == 'Z') {
        m.detectedType = "pe_win32";
        m.ok = true;
        return m;
    }

    // PDF
    if (data.size() >= 8 && std::memcmp(data.data(), "%PDF-", 5) == 0) {
        m.detectedType = "pdf";
        m.fields["pdf_version"] = std::string(reinterpret_cast<const char*>(data.data() + 5), 3);
        // Conteo rápido aproximado de objetos /Type /Page (sin /Pages)
        std::string_view sv(reinterpret_cast<const char*>(data.data()), data.size());
        int pages = 0;
        std::size_t p = 0;
        while ((p = sv.find("/Type", p)) != std::string_view::npos) {
            p += 5;
            while (p < sv.size() && std::isspace(static_cast<unsigned char>(sv[p]))) ++p;
            if (sv.substr(p, 5) == "/Page" && (p + 5 >= sv.size() || !std::isalpha(static_cast<unsigned char>(sv[p + 5])))) {
                ++pages;
            }
        }
        if (pages > 0) m.fields["estimated_pages"] = std::to_string(pages);
        m.ok = true;
        return m;
    }

    // PNG
    if (data.size() >= 24 && data[0] == 0x89 && data[1] == 'P' && data[2] == 'N' && data[3] == 'G') {
        m.detectedType = "png";
        const std::uint32_t w = (static_cast<std::uint32_t>(data[16]) << 24) | (static_cast<std::uint32_t>(data[17]) << 16) |
                                (static_cast<std::uint32_t>(data[18]) << 8) | data[19];
        const std::uint32_t h = (static_cast<std::uint32_t>(data[20]) << 24) | (static_cast<std::uint32_t>(data[21]) << 16) |
                                (static_cast<std::uint32_t>(data[22]) << 8) | data[23];
        m.fields["width"] = std::to_string(w);
        m.fields["height"] = std::to_string(h);
        m.ok = true;
        return m;
    }

    // BMP
    if (data.size() >= 26 && data[0] == 'B' && data[1] == 'M') {
        m.detectedType = "bmp";
        const std::int32_t w = static_cast<std::int32_t>(data[18] | (data[19] << 8) | (data[20] << 16) | (data[21] << 24));
        const std::int32_t h = static_cast<std::int32_t>(data[22] | (data[23] << 8) | (data[24] << 16) | (data[25] << 24));
        m.fields["width"] = std::to_string(std::abs(w));
        m.fields["height"] = std::to_string(std::abs(h));
        m.ok = true;
        return m;
    }

    // JPEG / JFIF
    if (data.size() >= 4 && data[0] == 0xFF && data[1] == 0xD8 && data[2] == 0xFF) {
        m.detectedType = "jpeg";
        m.ok = true;
        return m;
    }

    // GIF
    if (data.size() >= 10 && (std::memcmp(data.data(), "GIF87a", 6) == 0 || std::memcmp(data.data(), "GIF89a", 6) == 0)) {
        m.detectedType = "gif";
        m.fields["width"] = std::to_string(static_cast<std::uint16_t>(data[6] | (data[7] << 8)));
        m.fields["height"] = std::to_string(static_cast<std::uint16_t>(data[8] | (data[9] << 8)));
        m.ok = true;
        return m;
    }

    // MP4 (ftyp)
    if (data.size() >= 12 && std::memcmp(data.data() + 4, "ftyp", 4) == 0) {
        m.detectedType = "mp4";
        m.fields["brand"] = std::string(reinterpret_cast<const char*>(data.data() + 8), 4);
        m.ok = true;
        return m;
    }

    // MP3 (ID3 or MPEG frame sync)
    if (data.size() >= 3 && (std::memcmp(data.data(), "ID3", 3) == 0 || (data[0] == 0xFF && (data[1] & 0xE0) == 0xE0))) {
        m.detectedType = "mp3";
        m.ok = true;
        return m;
    }

    // macOS .DS_Store (Bud1)
    if (data.size() >= 8 && data[4] == 'B' && data[5] == 'u' && data[6] == 'd' && data[7] == '1') {
        m.detectedType = "ds_store";
        m.ok = true;
        return m;
    }

    (void)fileNameHint;
    m.detectedType = "unknown";
    return m;
}

// ============================================================================
// 6. LTspice .raw (ASCII/Binario) y .asy (Símbolos)
// ============================================================================

LtspiceRawData importLtspiceRawBytes(std::span<const std::uint8_t> data) {
    LtspiceRawData out;
    if (data.size() < 16) {
        out.error = "Archivo LTspice .raw demasiado corto";
        return out;
    }

    // Detect UTF-16LE header (common in LTspice XVII / 24) vs UTF-8/ASCII
    bool utf16 = (data.size() >= 6 && data[1] == 0 && data[3] == 0 && data[5] == 0);
    if (!utf16 && data.size() >= 2 && data[0] == 0xFF && data[1] == 0xFE) utf16 = true;

    std::string headerAscii;
    std::size_t payloadOffset = 0;
    bool isBinary = false;
    bool isValues = false;

    if (utf16) {
        std::size_t i = (data.size() >= 2 && data[0] == 0xFF && data[1] == 0xFE) ? 2u : 0u;
        std::string curLine;
        while (i + 1 < data.size()) {
            const char c = static_cast<char>(data[i]);
            i += 2;
            if (c == '\r') continue;
            if (c == '\n') {
                headerAscii += curLine + "\n";
                const std::string t = trim(curLine);
                if (t == "Binary:") { isBinary = true; payloadOffset = i; break; }
                if (t == "Values:") { isValues = true; payloadOffset = i; break; }
                curLine.clear();
            } else {
                curLine.push_back(c);
            }
        }
    } else {
        std::size_t i = 0;
        std::string curLine;
        while (i < data.size()) {
            const char c = static_cast<char>(data[i++]);
            if (c == '\r') continue;
            if (c == '\n') {
                headerAscii += curLine + "\n";
                const std::string t = trim(curLine);
                if (t == "Binary:") { isBinary = true; payloadOffset = i; break; }
                if (t == "Values:") { isValues = true; payloadOffset = i; break; }
                curLine.clear();
            } else {
                curLine.push_back(c);
            }
        }
    }

    if (!isBinary && !isValues) {
        out.error = "Archivo LTspice .raw sin seccion Binary: ni Values:";
        return out;
    }

    out.isBinary = isBinary;
    std::size_t nVars = 0, nPoints = 0;
    bool inVars = false;
    std::istringstream hiss(headerAscii);
    std::string line;
    while (std::getline(hiss, line)) {
        const std::string t = trim(line);
        if (t.empty()) continue;
        if (t.rfind("Title:", 0) == 0) { out.title = trim(t.substr(6)); inVars = false; }
        else if (t.rfind("Plotname:", 0) == 0) { out.plotName = trim(t.substr(9)); inVars = false; }
        else if (t.rfind("Flags:", 0) == 0) {
            const std::string fl = toLower(t.substr(6));
            out.isComplex = (fl.find("complex") != std::string::npos);
            out.isDoublePrecision = (fl.find("double") != std::string::npos);
            inVars = false;
        } else if (t.rfind("No. Variables:", 0) == 0) {
            nVars = static_cast<std::size_t>(std::max(0, std::atoi(t.substr(14).c_str())));
            inVars = false;
        } else if (t.rfind("No. Points:", 0) == 0) {
            nPoints = static_cast<std::size_t>(std::max(0, std::atoi(t.substr(11).c_str())));
            inVars = false;
        } else if (t == "Variables:") {
            inVars = true;
        } else if (t == "Binary:" || t == "Values:") {
            inVars = false;
        } else if (inVars) {
            auto toks = splitWs(t);
            if (toks.size() >= 3) {
                out.varNames.push_back(toks[1]);
                out.varUnits.push_back(toks[2]);
            }
        }
    }

    if (nVars == 0) nVars = out.varNames.size();
    constexpr std::size_t kMaxRawVars = 4096u;
    constexpr std::size_t kMaxRawPoints = 2'000'000u;
    constexpr std::size_t kMaxRawSamples = 8'000'000u;
    if (nVars == 0 || nPoints == 0 || nVars > kMaxRawVars || nPoints > kMaxRawPoints ||
        nVars > kMaxRawSamples / nPoints) {
        out.error = "Cabecera LTspice .raw sin variables/puntos validos o excede limite de muestras";
        return out;
    }
    if (out.varNames.size() > nVars) {
        out.varNames.resize(nVars);
        out.varUnits.resize(nVars);
    } else if (out.varNames.size() < nVars) {
        while (out.varNames.size() < nVars) {
            out.varNames.push_back("var_" + std::to_string(out.varNames.size()));
            out.varUnits.push_back("unknown");
        }
    }

    if (isBinary) {
        const std::size_t bytesPerPoint = out.isComplex
            ? (nVars * 16u)
            : (8u + (nVars - 1u) * (out.isDoublePrecision ? 8u : 4u));
        const std::size_t avail = (payloadOffset <= data.size()) ? (data.size() - payloadOffset) : 0u;
        if (bytesPerPoint == 0u || nPoints > avail / bytesPerPoint) {
            out.error = "Flujo binario .raw truncado o cabecera excede tamano real del archivo";
            return out;
        }
    }

    out.realTraces.assign(nVars, {});
    for (auto& tr : out.realTraces) tr.reserve(nPoints);
    if (out.isComplex) {
        out.imagTraces.assign(nVars, {});
        for (auto& tr : out.imagTraces) tr.reserve(nPoints);
    }

    if (isBinary) {
        std::size_t pos = payloadOffset;
        auto readF64 = [&](double& v) -> bool {
            if (pos + 8 > data.size()) return false;
            std::memcpy(&v, data.data() + pos, 8);
            pos += 8;
            return true;
        };
        auto readF32 = [&](double& v) -> bool {
            if (pos + 4 > data.size()) return false;
            float f = 0.0f;
            std::memcpy(&f, data.data() + pos, 4);
            pos += 4;
            v = static_cast<double>(f);
            return true;
        };
        for (std::size_t p = 0; p < nPoints; ++p) {
            for (std::size_t v = 0; v < nVars; ++v) {
                if (out.isComplex) {
                    double re = 0.0, im = 0.0;
                    if (!readF64(re) || !readF64(im)) {
                        out.error = "Flujo binario .raw truncado (complejo)";
                        return out;
                    }
                    out.realTraces[v].push_back(re);
                    out.imagTraces[v].push_back(im);
                } else {
                    double val = 0.0;
                    const bool useDouble = (v == 0) || out.isDoublePrecision;
                    if (!(useDouble ? readF64(val) : readF32(val))) {
                        out.error = "Flujo binario .raw truncado";
                        return out;
                    }
                    out.realTraces[v].push_back(val);
                }
            }
        }
    } else {
        std::string body;
        if (utf16) {
            for (std::size_t i = payloadOffset; i + 1 < data.size(); i += 2) {
                body.push_back(static_cast<char>(data[i]));
            }
        } else {
            body.assign(reinterpret_cast<const char*>(data.data() + payloadOffset), data.size() - payloadOffset);
        }
        std::istringstream bss(body);
        std::string bl;
        std::size_t curVar = 0;
        while (std::getline(bss, bl)) {
            std::string t = trim(bl);
            if (t.empty()) continue;
            auto toks = splitWs(t);
            if (toks.empty()) continue;
            // Point line starts with "<pointIdx>\t<val0>" or just "<val_k>"
            std::string valTok = (curVar == 0 && toks.size() >= 2) ? toks[1] : toks[0];
            if (out.isComplex) {
                auto comma = valTok.find(',');
                double re = 0.0, im = 0.0;
                if (comma != std::string::npos) {
                    re = std::atof(valTok.substr(0, comma).c_str());
                    im = std::atof(valTok.substr(comma + 1).c_str());
                } else {
                    re = std::atof(valTok.c_str());
                }
                out.realTraces[curVar].push_back(re);
                out.imagTraces[curVar].push_back(im);
            } else {
                out.realTraces[curVar].push_back(std::atof(valTok.c_str()));
            }
            curVar = (curVar + 1) % nVars;
        }
        if (curVar != 0) {
            out.error = "Flujo ASCII .raw truncado en mitad de punto";
            return out;
        }
    }

    out.ok = !out.realTraces.empty() && !out.realTraces[0].empty();
    if (!out.ok) out.error = "No se decodificaron muestras de .raw";
    return out;
}

LtspiceRawData importLtspiceRawFile(const std::filesystem::path& path) {
    try {
        auto bytes = detail::readBounded(path, 64u << 20);
        return importLtspiceRawBytes(bytes);
    } catch (const std::exception& ex) {
        LtspiceRawData r;
        r.error = ex.what();
        return r;
    }
}

std::string ltspiceRawToJson(const LtspiceRawData& raw) {
    using namespace curriculum::detail;
    std::ostringstream os;
    const std::size_t pts = raw.realTraces.empty() ? 0 : raw.realTraces[0].size();
    os << "{\"ok\":" << boolean(raw.ok)
       << ",\"error\":" << q(raw.error)
       << ",\"title\":" << q(raw.title)
       << ",\"plotName\":" << q(raw.plotName)
       << ",\"isBinary\":" << boolean(raw.isBinary)
       << ",\"isComplex\":" << boolean(raw.isComplex)
       << ",\"variableCount\":" << raw.varNames.size()
       << ",\"pointCount\":" << pts
       << ",\"variables\":" << array(raw.varNames, q) << "}";
    return os.str();
}

LtspiceAsySymbol importLtspiceAsyText(const std::string& text) {
    LtspiceAsySymbol sym;
    std::istringstream iss(text);
    std::string line;
    bool hasVersion = false;
    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        auto toks = splitWs(line);
        if (toks.empty()) continue;
        if (toks[0] == "Version" && toks.size() >= 2) {
            hasVersion = true;
        } else if (toks[0] == "SymbolType" && toks.size() >= 2) {
            sym.symbolType = toks[1];
        } else if (toks[0] == "SYMATTR" && toks.size() >= 3) {
            const std::string key = toks[1];
            const auto pos = line.find(key);
            sym.attributes[key] = trim(line.substr(pos + key.size()));
        } else if (toks[0] == "PIN" && toks.size() >= 3) {
            LtspiceAsyPin pin;
            pin.x = std::atoi(toks[1].c_str());
            pin.y = std::atoi(toks[2].c_str());
            sym.pins.push_back(std::move(pin));
        } else if (toks[0] == "PINATTR" && toks.size() >= 3 && !sym.pins.empty()) {
            if (toks[1] == "PinName") sym.pins.back().name = toks[2];
            else if (toks[1] == "SpiceOrder") sym.pins.back().spiceOrder = std::atoi(toks[2].c_str());
        }
    }
    sym.ok = hasVersion || !sym.pins.empty() || !sym.symbolType.empty();
    if (!sym.ok) sym.error = "Archivo LTspice .asy invalido";
    return sym;
}

std::string ltspiceAsyToJson(const LtspiceAsySymbol& sym) {
    using namespace curriculum::detail;
    std::ostringstream os;
    os << "{\"ok\":" << boolean(sym.ok)
       << ",\"error\":" << q(sym.error)
       << ",\"symbolType\":" << q(sym.symbolType)
       << ",\"pinCount\":" << sym.pins.size()
       << ",\"pins\":[";
    for (std::size_t i = 0; i < sym.pins.size(); ++i) {
        if (i > 0) os << ',';
        const auto& p = sym.pins[i];
        os << "{\"name\":" << q(p.name) << ",\"spiceOrder\":" << p.spiceOrder
           << ",\"x\":" << p.x << ",\"y\":" << p.y << "}";
    }
    os << "],\"attributes\":{";
    bool first = true;
    for (const auto& [k, v] : sym.attributes) {
        if (!first) os << ',';
        first = false;
        os << q(k) << ":" << q(v);
    }
    os << "}}";
    return os.str();
}

// ============================================================================
// 7. Inspectores nativos C++23: Gerber RS-274X, Excellon, VHDL, EAGLE, Qucs, OBJ/PLY
// ============================================================================

EdaInspectionReport inspectGerberRs274xText(const std::string& text) {
    EdaInspectionReport r;
    r.format = "gerber_rs274x";
    std::string units = "mm";
    int intDigits = 4, decDigits = 6;
    int apertures = 0, draws = 0, moves = 0, flashes = 0;
    double curX = 0.0, curY = 0.0;
    double minX = 1e30, maxX = -1e30, minY = 1e30, maxY = -1e30;
    bool hasCoords = false, hasEnd = false, hasHeader = false;
    const auto parseCoord = [&](std::string_view numStr, int dec) -> double {
        const double raw = std::atof(std::string(numStr).c_str());
        return raw / std::pow(10.0, static_cast<double>(dec));
    };

    std::istringstream iss(text);
    std::string line;
    while (std::getline(iss, line)) {
        std::string t = trim(line);
        if (t.empty()) continue;
        if (t.find("%MOMM") != std::string::npos) { units = "mm"; hasHeader = true; }
        else if (t.find("%MOIN") != std::string::npos) { units = "inch"; hasHeader = true; }
        else if (t.find("%FS") != std::string::npos) {
            hasHeader = true;
            auto xp = t.find('X');
            if (xp != std::string::npos && xp + 2 < t.size() &&
                std::isdigit(static_cast<unsigned char>(t[xp + 1])) &&
                std::isdigit(static_cast<unsigned char>(t[xp + 2]))) {
                intDigits = t[xp + 1] - '0';
                decDigits = t[xp + 2] - '0';
            }
        } else if (t.find("%ADD") != std::string::npos) {
            ++apertures;
            hasHeader = true;
            r.entities.push_back(t);
        } else if (t == "M02*" || t == "M00*") {
            hasEnd = true;
        } else if (t[0] != '%' && t.find("G04") != 0) {
            auto extractAxis = [&](char axis, double& outVal) -> bool {
                auto p = t.find(axis);
                if (p == std::string::npos) return false;
                std::size_t e = p + 1;
                if (e < t.size() && (t[e] == '+' || t[e] == '-')) ++e;
                std::size_t dStart = e;
                while (e < t.size() && std::isdigit(static_cast<unsigned char>(t[e]))) ++e;
                if (e == dStart) return false;
                outVal = parseCoord(std::string_view(t).substr(p + 1, e - (p + 1)), decDigits);
                return true;
            };
            bool moved = extractAxis('X', curX) | extractAxis('Y', curY);
            if (moved) {
                hasCoords = true;
                minX = std::min(minX, curX); maxX = std::max(maxX, curX);
                minY = std::min(minY, curY); maxY = std::max(maxY, curY);
            }
            if (t.find("D01*") != std::string::npos) ++draws;
            else if (t.find("D02*") != std::string::npos) ++moves;
            else if (t.find("D03*") != std::string::npos) ++flashes;
        }
    }

    r.metadata["units"] = units;
    r.metadata["format_spec"] = std::to_string(intDigits) + "." + std::to_string(decDigits);
    r.metadata["aperture_count"] = std::to_string(apertures);
    r.metadata["draw_count"] = std::to_string(draws);
    r.metadata["move_count"] = std::to_string(moves);
    r.metadata["flash_count"] = std::to_string(flashes);
    r.metadata["has_m02_eof"] = hasEnd ? "true" : "false";
    if (hasCoords) {
        r.metadata["bbox_width"] = std::to_string(maxX - minX);
        r.metadata["bbox_height"] = std::to_string(maxY - minY);
    }
    r.ok = hasHeader || hasEnd || (draws + flashes > 0);
    if (!r.ok) r.error = "Archivo Gerber RS-274X invalido";
    return r;
}

EdaInspectionReport inspectExcellonDrillText(const std::string& text) {
    EdaInspectionReport r;
    r.format = "excellon_drill";
    std::string units = "mm";
    int tools = 0, holes = 0;
    bool hasHeader = false;
    double minX = 1e30, maxX = -1e30, minY = 1e30, maxY = -1e30;
    bool hasCoords = false;

    std::istringstream iss(text);
    std::string line;
    while (std::getline(iss, line)) {
        std::string t = trim(line);
        if (t.empty() || t[0] == ';') continue;
        const std::string up = toUpper(t);
        if (up == "M48" || up == "FMAT,2" || up == "%") { hasHeader = true; continue; }
        if (up.rfind("METRIC", 0) == 0) { units = "mm"; hasHeader = true; continue; }
        if (up.rfind("INCH", 0) == 0) { units = "inch"; hasHeader = true; continue; }
        if (up[0] == 'T' && up.find('C') != std::string::npos) {
            ++tools;
            r.entities.push_back(t);
            continue;
        }
        if (up[0] == 'X' || up[0] == 'Y') {
            auto parseVal = [&](char axis, double& outVal) -> bool {
                auto p = up.find(axis);
                if (p == std::string::npos) return false;
                char* endp = nullptr;
                double v = std::strtod(up.c_str() + p + 1, &endp);
                if (endp == up.c_str() + p + 1) return false;
                outVal = v;
                return true;
            };
            double x = 0.0, y = 0.0;
            bool hx = parseVal('X', x), hy = parseVal('Y', y);
            if (hx || hy) {
                ++holes;
                hasCoords = true;
                if (hx) { minX = std::min(minX, x); maxX = std::max(maxX, x); }
                if (hy) { minY = std::min(minY, y); maxY = std::max(maxY, y); }
            }
        }
    }
    r.metadata["units"] = units;
    r.metadata["tool_count"] = std::to_string(tools);
    r.metadata["hole_count"] = std::to_string(holes);
    if (hasCoords) {
        r.metadata["bbox_width"] = std::to_string(maxX - minX);
        r.metadata["bbox_height"] = std::to_string(maxY - minY);
    }
    r.ok = hasHeader || (tools > 0 && holes > 0);
    if (!r.ok) r.error = "Archivo Excellon .drl invalido";
    return r;
}

EdaInspectionReport inspectVhdlText(const std::string& text) {
    EdaInspectionReport r;
    r.format = "vhdl";
    int entities = 0, archs = 0, signals = 0, processes = 0, ports = 0;
    bool inPort = false;
    std::istringstream iss(text);
    std::string line;
    while (std::getline(iss, line)) {
        if (auto cmt = line.find("--"); cmt != std::string::npos) line.resize(cmt);
        std::string t = trim(line);
        if (t.empty()) continue;
        auto toks = splitWs(t);
        if (toks.empty()) continue;
        const std::string kw = toLower(toks[0]);
        if (kw == "entity" && toks.size() >= 3 && toLower(toks[2]) == "is") {
            ++entities;
            r.entities.push_back("entity:" + toks[1]);
        } else if (kw == "architecture" && toks.size() >= 4 && toLower(toks[2]) == "of") {
            ++archs;
            r.entities.push_back("arch:" + toks[1] + "@" + toks[3]);
        } else if (kw == "signal") {
            ++signals;
        } else if (kw == "process" || toLower(t).find("process(") != std::string::npos || toLower(t).find("process (") != std::string::npos) {
            ++processes;
        }
        const std::string low = toLower(t);
        if (low.rfind("port", 0) == 0 && low.find('(') != std::string::npos) inPort = true;
        if (inPort && t.find(':') != std::string::npos) {
            if (low.find(" in ") != std::string::npos || low.find(" out ") != std::string::npos ||
                low.find(" inout ") != std::string::npos || low.find(":in ") != std::string::npos ||
                low.find(":out ") != std::string::npos) {
                ++ports;
            }
        }
        if (inPort && t.find(");") != std::string::npos) inPort = false;
    }
    r.metadata["entity_count"] = std::to_string(entities);
    r.metadata["architecture_count"] = std::to_string(archs);
    r.metadata["port_count"] = std::to_string(ports);
    r.metadata["signal_count"] = std::to_string(signals);
    r.metadata["process_count"] = std::to_string(processes);
    r.ok = (entities > 0 || archs > 0);
    if (!r.ok) r.error = "Archivo VHDL sin entity ni architecture";
    return r;
}

EdaInspectionReport inspectEagleXmlText(const std::string& text) {
    EdaInspectionReport r;
    r.format = "eagle_xml";
    if (text.find("<eagle") == std::string::npos) {
        r.error = "Archivo EAGLE XML invalido (falta etiqueta <eagle)";
        return r;
    }
    auto countTag = [&](const std::string& tag) {
        int n = 0;
        std::size_t pos = 0;
        while ((pos = text.find(tag, pos)) != std::string::npos) { ++n; pos += tag.size(); }
        return n;
    };
    const int parts = countTag("<part ");
    const int elements = countTag("<element ");
    const int nets = countTag("<net ");
    const int signals = countTag("<signal ");
    const int layers = countTag("<layer ");
    const bool isBoard = (text.find("<board>") != std::string::npos || elements > 0 || signals > 0);
    const bool isSch = (text.find("<schematic>") != std::string::npos || parts > 0 || nets > 0);
    r.metadata["eagle_kind"] = isBoard ? "board" : (isSch ? "schematic" : "library");
    r.metadata["part_count"] = std::to_string(parts);
    r.metadata["element_count"] = std::to_string(elements);
    r.metadata["net_count"] = std::to_string(nets);
    r.metadata["signal_count"] = std::to_string(signals);
    r.metadata["layer_count"] = std::to_string(layers);
    // Extract part/element names (bounded to first 64)
    auto extractNames = [&](const std::string& tag) {
        std::size_t pos = 0;
        while ((pos = text.find(tag, pos)) != std::string::npos && r.entities.size() < 64) {
            auto np = text.find("name=\"", pos);
            if (np == std::string::npos) break;
            auto endq = text.find('"', np + 6);
            if (endq == std::string::npos) break;
            r.entities.push_back(text.substr(np + 6, endq - (np + 6)));
            pos = endq + 1;
        }
    };
    extractNames("<part ");
    extractNames("<element ");
    r.ok = isBoard || isSch || layers > 0;
    return r;
}

EdaInspectionReport inspectQucsSchematicText(const std::string& text) {
    EdaInspectionReport r;
    r.format = "qucs_sch";
    if (text.find("<Qucs Schematic") == std::string::npos) {
        r.error = "Archivo Qucs/Qucs-S invalido (falta cabecera <Qucs Schematic)";
        return r;
    }
    bool inComp = false, inWire = false;
    int comps = 0, wires = 0;
    std::istringstream iss(text);
    std::string line;
    while (std::getline(iss, line)) {
        std::string t = trim(line);
        if (t == "<Components>") { inComp = true; continue; }
        if (t == "</Components>") { inComp = false; continue; }
        if (t == "<Wires>") { inWire = true; continue; }
        if (t == "</Wires>") { inWire = false; continue; }
        if (inComp && t.starts_with("<")) {
            ++comps;
            auto toks = splitWs(t.substr(1));
            if (toks.size() >= 2 && r.entities.size() < 64) r.entities.push_back(toks[0] + ":" + toks[1]);
        } else if (inWire && t.starts_with("<")) {
            ++wires;
        }
    }
    r.metadata["component_count"] = std::to_string(comps);
    r.metadata["wire_count"] = std::to_string(wires);
    r.ok = (comps > 0 || wires > 0);
    if (!r.ok) r.error = "Esquema Qucs sin componentes ni cables";
    return r;
}

EdaInspectionReport inspectObjOrPlyMeshText(const std::string& text, const std::string& formatHint) {
    EdaInspectionReport r;
    const std::string lowHint = toLower(formatHint);
    const bool isPly = (lowHint == "ply" || lowHint == ".ply" || text.rfind("ply", 0) == 0);
    r.format = isPly ? "mesh_ply" : "mesh_obj";

    struct V3 { double x, y, z; };
    std::vector<V3> verts;
    std::vector<std::array<int, 3>> tris;

    std::istringstream iss(text);
    std::string line;
    if (isPly) {
        bool inHeader = true;
        int declVerts = 0, declFaces = 0, parsedFaces = 0;
        bool asciiOk = false;
        while (std::getline(iss, line)) {
            std::string t = trim(line);
            if (t.empty()) continue;
            if (inHeader) {
                auto toks = splitWs(t);
                if (toks.size() >= 2 && toks[0] == "format" && toks[1] == "ascii") asciiOk = true;
                else if (toks.size() >= 3 && toks[0] == "element" && toks[1] == "vertex")
                    declVerts = std::clamp(std::atoi(toks[2].c_str()), 0, 2'000'000);
                else if (toks.size() >= 3 && toks[0] == "element" && toks[1] == "face")
                    declFaces = std::clamp(std::atoi(toks[2].c_str()), 0, 2'000'000);
                else if (t == "end_header") inHeader = false;
                continue;
            }
            if (!asciiOk) {
                r.error = "Solo se soporta PLY ASCII en el inspector textual";
                return r;
            }
            auto toks = splitWs(t);
            if (static_cast<int>(verts.size()) < declVerts && toks.size() >= 3) {
                verts.push_back({std::atof(toks[0].c_str()), std::atof(toks[1].c_str()), std::atof(toks[2].c_str())});
            } else if (parsedFaces < declFaces && toks.size() >= 4) {
                ++parsedFaces;
                const int nv = std::atoi(toks[0].c_str());
                if (nv >= 3 && static_cast<int>(toks.size()) >= nv + 1) {
                    const int i0 = std::atoi(toks[1].c_str());
                    for (int k = 1; k + 1 < nv; ++k) {
                        tris.push_back({i0, std::atoi(toks[1 + k].c_str()), std::atoi(toks[2 + k].c_str())});
                    }
                }
            }
        }
    } else {
        while (std::getline(iss, line)) {
            std::string t = trim(line);
            if (t.empty() || t[0] == '#') continue;
            auto toks = splitWs(t);
            if (toks.empty()) continue;
            if (toks[0] == "v" && toks.size() >= 4) {
                verts.push_back({std::atof(toks[1].c_str()), std::atof(toks[2].c_str()), std::atof(toks[3].c_str())});
            } else if (toks[0] == "f" && toks.size() >= 4) {
                auto parseIdx = [&](const std::string& tok) -> int {
                    int idx = std::atoi(tok.c_str());
                    if (idx < 0) idx = static_cast<int>(verts.size()) + idx;
                    else idx -= 1;
                    return idx;
                };
                const int i0 = parseIdx(toks[1]);
                for (std::size_t k = 2; k + 1 < toks.size(); ++k) {
                    tris.push_back({i0, parseIdx(toks[k]), parseIdx(toks[k + 1])});
                }
            } else if ((toks[0] == "o" || toks[0] == "g") && toks.size() >= 2) {
                r.entities.push_back(toks[1]);
            }
        }
    }

    if (verts.empty() || tris.empty()) {
        r.error = "Malla 3D sin vertices o triangulos validos";
        return r;
    }

    double minX = 1e30, maxX = -1e30, minY = 1e30, maxY = -1e30, minZ = 1e30, maxZ = -1e30;
    for (const auto& v : verts) {
        minX = std::min(minX, v.x); maxX = std::max(maxX, v.x);
        minY = std::min(minY, v.y); maxY = std::max(maxY, v.y);
        minZ = std::min(minZ, v.z); maxZ = std::max(maxZ, v.z);
    }
    double signedVol6 = 0.0, area = 0.0;
    std::map<std::pair<int, int>, int> edgeUse;
    for (const auto& t : tris) {
        if (t[0] < 0 || t[1] < 0 || t[2] < 0 ||
            t[0] >= static_cast<int>(verts.size()) ||
            t[1] >= static_cast<int>(verts.size()) ||
            t[2] >= static_cast<int>(verts.size())) continue;
        const auto addEdge = [&](int u, int v) {
            if (u != v) edgeUse[{std::min(u, v), std::max(u, v)}]++;
        };
        addEdge(t[0], t[1]); addEdge(t[1], t[2]); addEdge(t[2], t[0]);
        const auto& a = verts[static_cast<std::size_t>(t[0])];
        const auto& b = verts[static_cast<std::size_t>(t[1])];
        const auto& c = verts[static_cast<std::size_t>(t[2])];
        const double ux = b.x - a.x, uy = b.y - a.y, uz = b.z - a.z;
        const double vx = c.x - a.x, vy = c.y - a.y, vz = c.z - a.z;
        const double cx = uy * vz - uz * vy;
        const double cy = uz * vx - ux * vz;
        const double cz = ux * vy - uy * vx;
        area += 0.5 * std::sqrt(cx * cx + cy * cy + cz * cz);
        signedVol6 += a.x * (b.y * c.z - b.z * c.y) -
                      a.y * (b.x * c.z - b.z * c.x) +
                      a.z * (b.x * c.y - b.y * c.x);
    }
    int boundaryEdges = 0, nonManifoldEdges = 0;
    for (const auto& [_, cnt] : edgeUse) {
        if (cnt == 1) ++boundaryEdges;
        else if (cnt > 2) ++nonManifoldEdges;
    }
    const bool watertight = !edgeUse.empty() && boundaryEdges == 0 && nonManifoldEdges == 0;
    r.metadata["vertex_count"] = std::to_string(verts.size());
    r.metadata["triangle_count"] = std::to_string(tris.size());
    r.metadata["bbox_x"] = std::to_string(maxX - minX);
    r.metadata["bbox_y"] = std::to_string(maxY - minY);
    r.metadata["bbox_z"] = std::to_string(maxZ - minZ);
    r.metadata["surface_area"] = std::to_string(area);
    r.metadata["boundary_edges"] = std::to_string(boundaryEdges);
    r.metadata["non_manifold_edges"] = std::to_string(nonManifoldEdges);
    r.metadata["is_watertight"] = watertight ? "true" : "false";
    if (watertight) {
        r.metadata["volume"] = std::to_string(std::fabs(signedVol6) / 6.0);
    } else {
        r.warnings.push_back("Malla abierta o no manifold: volumen geometrico no certificado");
    }
    r.ok = true;
    return r;
}

EdaInspectionReport inspectAltiumPrjOrSchBytes(std::span<const std::uint8_t> data, const std::string& extHint) {
    EdaInspectionReport r;
    const std::string ext = toLower(extHint);
    const bool isOle2 = data.size() >= 8 &&
                        data[0] == 0xD0 && data[1] == 0xCF && data[2] == 0x11 && data[3] == 0xE0 &&
                        data[4] == 0xA1 && data[5] == 0xB1 && data[6] == 0x1A && data[7] == 0xE1;
    if (ext == ".prjpcb" || (!isOle2 && std::string_view(reinterpret_cast<const char*>(data.data()), data.size()).find("[Design]") != std::string_view::npos)) {
        r.format = "altium_prjpcb";
        const std::string text(reinterpret_cast<const char*>(data.data()), data.size());
        std::istringstream iss(text);
        std::string line;
        int docCount = 0;
        while (std::getline(iss, line)) {
            line = trim(line);
            if (line.rfind("DocumentPath=", 0) == 0) {
                r.entities.push_back(trim(line.substr(13)));
                ++docCount;
            } else if (line.rfind("Version=", 0) == 0) {
                r.metadata["version"] = trim(line.substr(8));
            }
        }
        r.metadata["document_count"] = std::to_string(docCount);
        r.ok = docCount > 0 || text.find("[Design]") != std::string::npos;
        if (!r.ok) r.error = "Archivo Altium .PrjPCB invalido";
        return r;
    }
    r.format = (ext == ".pcbdoc") ? "altium_pcbdoc" : "altium_schdoc";
    if (!isOle2) {
        r.error = "Cabecera OLE2 CFB ausente en archivo Altium binario";
        return r;
    }
    r.metadata["ole2_cfb"] = "true";
    r.metadata["size_bytes"] = std::to_string(data.size());
    // Scan ASCII pipe-delimited Altium schematic records: |RECORD=1|LIBREFERENCE=...|
    const std::string raw(reinterpret_cast<const char*>(data.data()), data.size());
    int recCount = 0, wireCount = 0, compCount = 0;
    std::size_t pos = 0;
    while ((pos = raw.find("|RECORD=", pos)) != std::string::npos) {
        ++recCount;
        const std::size_t end = raw.find('\0', pos);
        const std::string seg = raw.substr(pos, (end == std::string::npos ? raw.size() : std::min(end, pos + 512)) - pos);
        const int rType = std::atoi(seg.c_str() + 8);
        if (rType == 1) {
            ++compCount;
            if (auto lp = seg.find("|LIBREFERENCE="); lp != std::string::npos) {
                const auto le = seg.find('|', lp + 14);
                const std::string libRef = seg.substr(lp + 14, le == std::string::npos ? 32 : le - (lp + 14));
                if (!libRef.empty() && r.entities.size() < 256) r.entities.push_back("COMP:" + libRef);
            }
        } else if (rType == 27) {
            ++wireCount;
        }
        pos += 8;
    }
    r.metadata["record_count"] = std::to_string(recCount);
    r.metadata["component_count"] = std::to_string(compCount);
    r.metadata["wire_count"] = std::to_string(wireCount);
    r.ok = true;
    return r;
}

EdaInspectionReport inspectOrcadOpjText(const std::string& text) {
    EdaInspectionReport r;
    r.format = "orcad_opj";
    if (text.find("(ExpressProject") == std::string::npos && text.find("OrCAD") == std::string::npos &&
        text.find("Design Resources") == std::string::npos) {
        r.error = "Texto OrCAD .opj no reconocido";
        return r;
    }
    std::istringstream iss(text);
    std::string line;
    int dsnCount = 0, libCount = 0;
    while (std::getline(iss, line)) {
        const std::string low = toLower(line);
        if (low.find(".dsn") != std::string::npos) { ++dsnCount; r.entities.push_back(trim(line)); }
        else if (low.find(".olb") != std::string::npos) { ++libCount; }
    }
    r.metadata["dsn_references"] = std::to_string(dsnCount);
    r.metadata["olb_libraries"] = std::to_string(libCount);
    r.ok = true;
    return r;
}

EdaInspectionReport inspectGnuRadioGrcText(const std::string& text) {
    EdaInspectionReport r;
    r.format = "gnuradio_grc";
    if (text.find("blocks:") == std::string::npos && text.find("<flow_graph>") == std::string::npos) {
        r.error = "Archivo GNU Radio .grc invalido";
        return r;
    }
    std::istringstream iss(text);
    std::string line;
    int blocks = 0, conns = 0;
    bool inConns = false;
    while (std::getline(iss, line)) {
        const std::string t = trim(line);
        if (t == "connections:") { inConns = true; continue; }
        if (t.rfind("- name:", 0) == 0) {
            inConns = false;
            ++blocks;
            r.entities.push_back(trim(t.substr(7)));
        } else if (inConns && t.rfind("- [", 0) == 0) {
            ++conns;
        }
    }
    r.metadata["block_count"] = std::to_string(blocks);
    r.metadata["connection_count"] = std::to_string(conns);
    r.ok = blocks > 0;
    if (!r.ok) r.error = "GNU Radio .grc sin bloques";
    return r;
}

EdaInspectionReport inspectNiTdmsBytes(std::span<const std::uint8_t> data) {
    EdaInspectionReport r;
    r.format = "ni_tdms";
    // NI TDMS Lead-In (28 bytes): "TDSm" (4) + ToC mask u32 + Version u32 (4712|4713) + NextSegOffset u64 + RawDataOffset u64
    if (data.size() < 28 || data[0] != 'T' || data[1] != 'D' || data[2] != 'S' || data[3] != 'm') {
        r.error = "Cabecera NI TDMS ('TDSm') ausente";
        return r;
    }
    auto rdU32 = [&](std::size_t off) -> std::uint32_t {
        return static_cast<std::uint32_t>(data[off]) | (static_cast<std::uint32_t>(data[off + 1]) << 8) |
               (static_cast<std::uint32_t>(data[off + 2]) << 16) | (static_cast<std::uint32_t>(data[off + 3]) << 24);
    };
    auto rdU64 = [&](std::size_t off) -> std::uint64_t {
        return static_cast<std::uint64_t>(rdU32(off)) | (static_cast<std::uint64_t>(rdU32(off + 4)) << 32);
    };
    const std::uint32_t toc = rdU32(4);
    const std::uint32_t ver = rdU32(8);
    const std::uint64_t nextSeg = rdU64(12);
    const std::uint64_t rawOff = rdU64(20);
    r.metadata["tdms_version"] = std::to_string(ver);
    r.metadata["toc_mask"] = std::to_string(toc);
    r.metadata["has_metadata"] = ((toc & (1u << 1)) != 0u) ? "true" : "false";
    r.metadata["has_raw_data"] = ((toc & (1u << 3)) != 0u) ? "true" : "false";
    r.metadata["next_segment_offset"] = std::to_string(nextSeg);
    r.metadata["raw_data_offset"] = std::to_string(rawOff);

    // Parse object paths from metadata section if present
    if ((toc & (1u << 1)) != 0u && data.size() >= 32) {
        std::size_t pos = 28;
        const std::uint32_t objCount = rdU32(pos); pos += 4;
        r.metadata["object_count"] = std::to_string(objCount);
        for (std::uint32_t i = 0; i < std::min<std::uint32_t>(objCount, 128u) && pos + 4 <= data.size(); ++i) {
            const std::uint32_t pLen = rdU32(pos); pos += 4;
            if (pLen > 1024 || pos + pLen > data.size()) break;
            r.entities.emplace_back(reinterpret_cast<const char*>(data.data() + pos), pLen);
            pos += pLen;
            if (pos + 8 > data.size()) break;
            const std::uint32_t rawIdx = rdU32(pos); pos += 4;
            if (rawIdx != 0xFFFFFFFFu && rawIdx != 0x00000000u && rawIdx != 0x69120000u && pos + 16 <= data.size()) {
                pos += 16; // data type + array dim + chunk values
            }
            if (pos + 4 > data.size()) break;
            const std::uint32_t propCount = rdU32(pos); pos += 4;
            if (propCount > 64) break;
            // Stop cleanly after capturing object paths when complex property payloads vary
            if (propCount > 0) break;
        }
    }
    r.ok = (ver == 4712u || ver == 4713u);
    if (!r.ok) r.error = "Version TDMS no soportada: " + std::to_string(ver);
    return r;
}

EdaInspectionReport inspectScopeWfmBytes(std::span<const std::uint8_t> data) {
    EdaInspectionReport r;
    r.format = "scope_wfm";
    if (data.size() < 16) {
        r.error = "Archivo WFM demasiado pequeno";
        return r;
    }
    const std::string hdr(reinterpret_cast<const char*>(data.data()), std::min<std::size_t>(64, data.size()));
    if (hdr.find("WFM#003") != std::string::npos || hdr.find("WFM#002") != std::string::npos ||
        hdr.find(":WFM") != std::string::npos || (data[0] == 0x0F && data[1] == 0x0F)) {
        r.metadata["vendor_family"] = "Tektronix_WFM003";
        r.metadata["size_bytes"] = std::to_string(data.size());
        r.entities.push_back("Tektronix_WFM");
        r.ok = true;
        return r;
    }
    if (data.size() >= 4 && data[0] == 0x01 && data[1] == 0xFF && data[2] == 0xFF && data[3] == 0xFF) {
        r.metadata["vendor_family"] = "Rigol_WFM";
        r.metadata["size_bytes"] = std::to_string(data.size());
        r.entities.push_back("Rigol_WFM");
        r.ok = true;
        return r;
    }
    r.error = "Firma binaria WFM (Tektronix/Rigol) no reconocida";
    return r;
}

EdaInspectionReport inspectGmshMshText(const std::string& text) {
    EdaInspectionReport r;
    r.format = "gmsh_msh";
    if (text.find("$MeshFormat") == std::string::npos || text.find("$Nodes") == std::string::npos) {
        r.error = "Archivo Gmsh .msh sin secciones $MeshFormat/$Nodes";
        return r;
    }
    std::istringstream iss(text);
    std::string line, section;
    int nodeCount = 0, elemCount = 0, tetCount = 0, triCount = 0;
    std::string version;
    while (std::getline(iss, line)) {
        const std::string t = trim(line);
        if (t.empty()) continue;
        if (t[0] == '$') {
            section = t;
            if (section == "$MeshFormat" && std::getline(iss, line)) {
                auto toks = splitWs(line);
                if (!toks.empty()) version = toks[0];
            } else if (section == "$Nodes" && std::getline(iss, line)) {
                auto toks = splitWs(line);
                if (toks.size() == 1) nodeCount = std::atoi(toks[0].c_str()); // MSH v2.2
                else if (toks.size() >= 2) nodeCount = std::atoi(toks[1].c_str()); // MSH v4.1
            } else if (section == "$Elements" && std::getline(iss, line)) {
                auto toks = splitWs(line);
                if (toks.size() == 1) {
                    elemCount = std::atoi(toks[0].c_str());
                    for (int i = 0; i < elemCount && std::getline(iss, line); ++i) {
                        auto et = splitWs(line);
                        if (et.size() >= 2) {
                            const int eType = std::atoi(et[1].c_str());
                            if (eType == 4) ++tetCount;
                            else if (eType == 2) ++triCount;
                        }
                    }
                } else if (toks.size() >= 2) {
                    elemCount = std::atoi(toks[1].c_str());
                }
            }
        }
    }
    r.metadata["msh_version"] = version;
    r.metadata["node_count"] = std::to_string(nodeCount);
    r.metadata["element_count"] = std::to_string(elemCount);
    r.metadata["tetrahedra_count"] = std::to_string(tetCount);
    r.metadata["triangle_count"] = std::to_string(triCount);
    if (tetCount > 0) r.entities.push_back("3D_TET_MESH");
    if (triCount > 0) r.entities.push_back("2D_TRI_MESH");
    r.ok = nodeCount > 0;
    if (!r.ok) r.error = "Malla Gmsh .msh sin nodos";
    return r;
}

EdaInspectionReport inspect3mfBytes(std::span<const std::uint8_t> data) {
    EdaInspectionReport r;
    r.format = "mesh_3mf";
    auto z = openZipBytes(data);
    if (!z.ok) {
        r.error = "Archivo .3mf no es un paquete ZIP valido";
        return r;
    }
    std::string modelXml;
    for (const auto& e : z.entries) {
        if (toLower(e.name).ends_with(".model")) {
            auto txt = z.readText(e.name);
            if (txt) { modelXml = *txt; r.entities.push_back(e.name); break; }
        }
    }
    if (modelXml.empty()) {
        r.error = "Paquete .3mf sin archivo .model";
        return r;
    }
    std::size_t verts = 0, tris = 0, pos = 0;
    while ((pos = modelXml.find("<vertex ", pos)) != std::string::npos) { ++verts; pos += 8; }
    pos = 0;
    while ((pos = modelXml.find("<triangle ", pos)) != std::string::npos) { ++tris; pos += 10; }
    r.metadata["vertex_count"] = std::to_string(verts);
    r.metadata["triangle_count"] = std::to_string(tris);
    r.ok = verts > 0 && tris > 0;
    if (!r.ok) r.error = "Modelo .3mf sin vertices o triangulos";
    return r;
}

EdaInspectionReport inspectIgesText(const std::string& text) {
    EdaInspectionReport r;
    r.format = "cad_iges";
    std::istringstream iss(text);
    std::string line;
    int sLines = 0, gLines = 0, dLines = 0, pLines = 0, tLines = 0;
    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.size() < 73) continue;
        const char sec = line[72];
        if (sec == 'S') ++sLines;
        else if (sec == 'G') ++gLines;
        else if (sec == 'D') ++dLines;
        else if (sec == 'P') ++pLines;
        else if (sec == 'T') ++tLines;
    }
    r.metadata["start_lines"] = std::to_string(sLines);
    r.metadata["global_lines"] = std::to_string(gLines);
    r.metadata["directory_entities"] = std::to_string(dLines / 2);
    r.metadata["parameter_lines"] = std::to_string(pLines);
    r.metadata["terminate_lines"] = std::to_string(tLines);
    r.ok = (gLines > 0 && dLines >= 2 && tLines >= 1);
    if (!r.ok) r.error = "Estructura de secciones 80-col IGES (S/G/D/P/T) invalida";
    return r;
}

EdaInspectionReport inspectFbxAsciiText(const std::string& text) {
    EdaInspectionReport r;
    r.format = "mesh_fbx";
    if (text.find("FBXHeaderExtension") == std::string::npos && text.find("Geometry:") == std::string::npos) {
        r.error = "Texto FBX ASCII no reconocido";
        return r;
    }
    std::size_t geoCount = 0, pos = 0;
    while ((pos = text.find("Geometry:", pos)) != std::string::npos) { ++geoCount; pos += 9; }
    r.metadata["geometry_count"] = std::to_string(geoCount);
    r.ok = geoCount > 0 || text.find("FBXHeaderExtension") != std::string::npos;
    return r;
}

EdaInspectionReport inspectLefDefText(const std::string& text, const std::string& extHint) {
    EdaInspectionReport r;
    const bool isDef = toLower(extHint) == ".def" || text.find("COMPONENTS ") != std::string::npos;
    r.format = isDef ? "vlsi_def" : "vlsi_lef";
    std::istringstream iss(text);
    std::string line;
    int macros = 0, layers = 0, comps = 0, nets = 0;
    while (std::getline(iss, line)) {
        const std::string t = trim(line);
        if (t.rfind("MACRO ", 0) == 0) { ++macros; r.entities.push_back("MACRO:" + trim(t.substr(6))); }
        else if (t.rfind("LAYER ", 0) == 0) { ++layers; }
        else if (t.rfind("COMPONENTS ", 0) == 0) { comps = std::atoi(t.c_str() + 11); }
        else if (t.rfind("NETS ", 0) == 0) { nets = std::atoi(t.c_str() + 5); }
    }
    r.metadata["macro_count"] = std::to_string(macros);
    r.metadata["layer_count"] = std::to_string(layers);
    r.metadata["component_count"] = std::to_string(comps);
    r.metadata["net_count"] = std::to_string(nets);
    r.ok = (macros > 0 || layers > 0 || comps > 0 || nets > 0);
    if (!r.ok) r.error = "Archivo LEF/DEF sin declaraciones MACRO/LAYER/COMPONENTS/NETS";
    return r;
}

namespace {

std::uint64_t readHdfUint(std::span<const std::uint8_t> d, std::size_t off, std::size_t nBytes) {
    if (nBytes == 0 || nBytes > 8 || off + nBytes > d.size()) return 0;
    std::uint64_t v = 0;
    for (std::size_t i = 0; i < nBytes; ++i) v |= (static_cast<std::uint64_t>(d[off + i]) << (8u * i));
    return v;
}

bool decodeHdf5NumericPayload(std::span<const std::uint8_t> payload,
                              int dtClass, std::uint32_t dtSize, bool dtSigned, bool bigEndian,
                              std::size_t maxElems, std::vector<double>& outVals, std::string& dtypeOut) {
    if (dtSize == 0 || dtSize > 8) return false;
    const std::size_t avail = payload.size() / dtSize;
    const std::size_t count = std::min(avail, std::min<std::size_t>(maxElems, 4096));
    outVals.clear();
    outVals.reserve(count);
    auto readOrdered = [&](std::size_t idx) -> std::uint64_t {
        std::uint64_t raw = 0;
        const std::size_t base = idx * dtSize;
        if (!bigEndian) {
            for (std::size_t b = 0; b < dtSize; ++b) raw |= (static_cast<std::uint64_t>(payload[base + b]) << (8u * b));
        } else {
            for (std::size_t b = 0; b < dtSize; ++b) raw = (raw << 8u) | payload[base + b];
        }
        return raw;
    };
    if (dtClass == 1) { // IEEE floating point
        if (dtSize == 8) {
            dtypeOut = "float64";
            for (std::size_t i = 0; i < count; ++i) {
                std::uint64_t bits = readOrdered(i);
                double val = 0.0;
                std::memcpy(&val, &bits, sizeof(double));
                outVals.push_back(val);
            }
            return true;
        }
        if (dtSize == 4) {
            dtypeOut = "float32";
            for (std::size_t i = 0; i < count; ++i) {
                std::uint32_t bits = static_cast<std::uint32_t>(readOrdered(i));
                float val = 0.0f;
                std::memcpy(&val, &bits, sizeof(float));
                outVals.push_back(static_cast<double>(val));
            }
            return true;
        }
        return false;
    }
    if (dtClass == 0) { // Fixed-point integer
        dtypeOut = (dtSigned ? "int" : "uint") + std::to_string(dtSize * 8);
        for (std::size_t i = 0; i < count; ++i) {
            std::uint64_t raw = readOrdered(i);
            if (!dtSigned) {
                outVals.push_back(static_cast<double>(raw));
            } else {
                const unsigned bits = dtSize * 8u;
                std::int64_t sval = 0;
                if (bits < 64 && (raw & (1ull << (bits - 1u)))) {
                    raw |= (~0ull << bits);
                }
                std::memcpy(&sval, &raw, sizeof(sval));
                outVals.push_back(static_cast<double>(sval));
            }
        }
        return true;
    }
    return false;
}

void parseHdf5OhdrV2(std::span<const std::uint8_t> data, std::size_t off, std::size_t baseAddr,
                     std::size_t szOff, std::size_t szLen,
                     const std::string& dsName, std::vector<std::pair<std::string, std::size_t>>& childLinks,
                     std::vector<Hdf5Dataset>& outDatasets, int depth = 0) {
    if (depth > 4 || off + 12 > data.size()) return;
    if (data[off] != 'O' || data[off + 1] != 'H' || data[off + 2] != 'D' || data[off + 3] != 'R') return;
    const std::uint8_t ver = data[off + 4];
    if (ver != 2) return;
    const std::uint8_t flags = data[off + 5];
    std::size_t p = off + 6;
    if (flags & 0x20u) p += 16; // access/mod/change/birth timestamps
    if (flags & 0x10u) p += 4;  // phase change values
    const std::size_t chunkSzBytes = 1u << (flags & 0x03u);
    if (p > data.size() || chunkSzBytes > data.size() - p) return;
    const std::uint64_t chunk0Sz = readHdfUint(data, p, chunkSzBytes);
    p += chunkSzBytes;
    const std::size_t chunkRem = data.size() - p;
    const std::size_t chunkEnd = p + static_cast<std::size_t>(std::min<std::uint64_t>(chunk0Sz, chunkRem));
    const bool trackOrder = (flags & 0x04u) != 0;
    auto resolveAddr = [&](std::uint64_t rawAddr, std::size_t& outOff) -> bool {
        if (rawAddr == ~0ull || baseAddr > data.size()) return false;
        if (rawAddr <= data.size() - baseAddr) {
            outOff = baseAddr + static_cast<std::size_t>(rawAddr);
            return outOff < data.size();
        }
        return false;
    };

    bool hasSpace = false, hasType = false, hasLayout = false;
    std::vector<std::uint64_t> dims;
    int dtClass = -1;
    std::uint32_t dtSize = 0;
    bool dtSigned = false, dtBigEndian = false;
    std::span<const std::uint8_t> rawPayload;

    while (p + 4 <= chunkEnd) {
        const std::uint8_t msgType = data[p];
        const std::uint16_t msgSz = static_cast<std::uint16_t>(readHdfUint(data, p + 1, 2));
        p += 4;
        if (trackOrder) {
            if (p + 2 > chunkEnd) break;
            p += 2;
        }
        if (p + msgSz > chunkEnd) break;
        const std::span<const std::uint8_t> msg = data.subspan(p, msgSz);
        p += msgSz;

        if (msgType == 0x00u) continue; // NIL
        if (msgType == 0x01u && msg.size() >= 2) { // Dataspace
            const std::uint8_t dsVer = msg[0];
            const std::uint8_t rank = msg[1];
            const std::size_t hdrSz = (dsVer == 1) ? 8u : 4u;
            dims.clear();
            if (rank == 0) {
                dims.push_back(1);
                hasSpace = true;
            } else if (hdrSz + static_cast<std::size_t>(rank) * szLen <= msg.size()) {
                for (std::uint8_t i = 0; i < rank; ++i) {
                    dims.push_back(readHdfUint(msg, hdrSz + static_cast<std::size_t>(i) * szLen, szLen));
                }
                hasSpace = true;
            }
        } else if (msgType == 0x03u && msg.size() >= 8) { // Datatype
            dtClass = static_cast<int>(msg[0] & 0x0Fu);
            const std::uint8_t bf0 = msg[1];
            dtBigEndian = (bf0 & 0x01u) != 0;
            dtSigned = (dtClass == 0) ? ((bf0 & 0x08u) != 0) : true;
            dtSize = static_cast<std::uint32_t>(readHdfUint(msg, 4, 4));
            hasType = true;
        } else if (msgType == 0x08u && msg.size() >= 2) { // Data Layout
            const std::uint8_t lyVer = msg[0];
            if ((lyVer == 3 || lyVer == 4) && msg.size() >= 4) {
                const std::uint8_t lClass = msg[1];
                if (lClass == 0) { // Compact
                    const std::uint16_t csz = static_cast<std::uint16_t>(readHdfUint(msg, 2, 2));
                    if (4u + csz <= msg.size()) {
                        rawPayload = msg.subspan(4, csz);
                        hasLayout = true;
                    }
                } else if (lClass == 1 && 2u + szOff + szLen <= msg.size()) { // Contiguous
                    const std::uint64_t addr = readHdfUint(msg, 2, szOff);
                    const std::uint64_t len = readHdfUint(msg, 2 + szOff, szLen);
                    std::size_t fileOff = 0;
                    if (resolveAddr(addr, fileOff) && len <= data.size() - fileOff) {
                        rawPayload = data.subspan(fileOff, static_cast<std::size_t>(len));
                        hasLayout = true;
                    }
                }
            }
        } else if (msgType == 0x06u && msg.size() >= 4) { // Link message
            const std::uint8_t lVer = msg[0];
            const std::uint8_t lFlags = msg[1];
            if (lVer == 1) {
                std::size_t lp = 2;
                std::uint8_t linkType = 0; // 0 = hard link
                if (lFlags & 0x08u) { if (lp >= msg.size()) continue; linkType = msg[lp++]; }
                if (lFlags & 0x04u) lp += 8; // creation order
                if (lFlags & 0x10u) lp += 1; // charset
                const std::size_t nameLenSz = 1u << (lFlags & 0x03u);
                if (lp > msg.size() || nameLenSz > msg.size() - lp) continue;
                const std::uint64_t nameLen = readHdfUint(msg, lp, nameLenSz);
                lp += nameLenSz;
                if (nameLen > msg.size() - lp || nameLen > 4096u) continue;
                const std::string lname(reinterpret_cast<const char*>(msg.data() + lp), static_cast<std::size_t>(nameLen));
                lp += static_cast<std::size_t>(nameLen);
                if (linkType == 0 && szOff <= msg.size() - lp) {
                    const std::uint64_t targetAddr = readHdfUint(msg, lp, szOff);
                    std::size_t targetOff = 0;
                    if (resolveAddr(targetAddr, targetOff)) {
                        childLinks.emplace_back(lname, targetOff);
                    }
                }
            }
        }
    }

    if (hasSpace && hasType && hasLayout && !rawPayload.empty()) {
        std::size_t totalElems = 1;
        for (auto dm : dims) {
            if (dm == 0) { totalElems = 0; break; }
            const std::size_t clamped = static_cast<std::size_t>(std::min<std::uint64_t>(dm, 4096u));
            totalElems = std::min<std::size_t>(4096u, totalElems * clamped);
        }
        Hdf5Dataset ds;
        ds.name = dsName.empty() ? ("dataset@" + std::to_string(off)) : dsName;
        ds.dims = dims;
        if (totalElems > 0 && decodeHdf5NumericPayload(rawPayload, dtClass, dtSize, dtSigned, dtBigEndian, totalElems, ds.values, ds.dtype)) {
            outDatasets.push_back(std::move(ds));
        }
    }
}

} // namespace

Hdf5ReadResult readHdf5DatasetsBytes(std::span<const std::uint8_t> data) {
    Hdf5ReadResult res;
    static constexpr std::uint8_t kHdf5Sig[8] = {0x89, 'H', 'D', 'F', '\r', '\n', 0x1A, '\n'};
    std::size_t sbOff = std::string::npos;
    for (std::size_t cand : {std::size_t{0}, std::size_t{512}, std::size_t{1024}, std::size_t{2048}}) {
        if (cand + 16 <= data.size() && std::equal(std::begin(kHdf5Sig), std::end(kHdf5Sig), data.begin() + cand)) {
            sbOff = cand;
            break;
        }
    }
    if (sbOff == std::string::npos) {
        res.error = "Firma binaria HDF5 (\\x89HDF\\r\\n\\x1a\\n) no encontrada";
        return res;
    }
    res.isMatV73 = (sbOff >= 512 && data.size() >= 116 &&
                    std::string_view(reinterpret_cast<const char*>(data.data()), 64).find("MATLAB 7.3") != std::string_view::npos);
    res.superblockVersion = static_cast<int>(data[sbOff + 8]);
    std::size_t szOff = 8, szLen = 8;
    std::size_t baseAddr = 0;
    std::size_t rootAddr = std::string::npos;
    if (res.superblockVersion == 0 || res.superblockVersion == 1) {
        if (sbOff + 24 <= data.size()) {
            szOff = std::clamp<std::size_t>(data[sbOff + 13], 2, 8);
            szLen = std::clamp<std::size_t>(data[sbOff + 14], 2, 8);
            const std::size_t baseField = sbOff + 24;
            if (baseField + szOff <= data.size()) {
                const std::uint64_t rawBase = readHdfUint(data, baseField, szOff);
                if (rawBase <= data.size()) baseAddr = static_cast<std::size_t>(rawBase);
            }
        }
    } else if (res.superblockVersion == 2 || res.superblockVersion == 3) {
        if (sbOff + 16 <= data.size()) {
            szOff = std::clamp<std::size_t>(data[sbOff + 9], 2, 8);
            szLen = std::clamp<std::size_t>(data[sbOff + 10], 2, 8);
            // Superblock v2/v3 layout: sig(8) + ver(1) + szOff(1) + szLen(1) + flags(1)
            // + baseAddr(szOff) + superExtAddr(szOff) + eofAddr(szOff) + rootGroupOhdrAddr(szOff)
            const std::size_t baseField = sbOff + 12;
            if (baseField + szOff <= data.size()) {
                const std::uint64_t rawBase = readHdfUint(data, baseField, szOff);
                if (rawBase <= data.size()) baseAddr = static_cast<std::size_t>(rawBase);
            }
            const std::size_t rootField = sbOff + 12 + 3 * szOff;
            if (rootField + szOff <= data.size()) {
                const std::uint64_t rawRoot = readHdfUint(data, rootField, szOff);
                if (rawRoot != ~0ull && rawRoot <= data.size() - baseAddr) {
                    rootAddr = baseAddr + static_cast<std::size_t>(rawRoot);
                }
            }
        }
    }

    std::set<std::size_t> visited;
    std::vector<std::pair<std::string, std::size_t>> queue;
    if (rootAddr != std::string::npos && rootAddr < data.size()) {
        queue.emplace_back("/", rootAddr);
    }
    for (std::size_t qi = 0; qi < queue.size() && qi < 128; ++qi) {
        const auto [name, addr] = queue[qi];
        if (!visited.insert(addr).second) continue;
        std::vector<std::pair<std::string, std::size_t>> children;
        parseHdf5OhdrV2(data, addr, baseAddr, szOff, szLen, name, children, res.datasets, 0);
        for (const auto& [cname, caddr] : children) {
            const std::string full = (name == "/" || name.empty()) ? cname : (name + "/" + cname);
            queue.emplace_back(full, caddr);
        }
    }
    // Fallback bounded scan for OHDR v2 dataset headers when superblock is v0/v1 or unlinked
    if (res.datasets.empty() && data.size() <= (16u << 20)) {
        for (std::size_t pos = sbOff + 16; pos + 16 <= data.size() && res.datasets.size() < 32; ++pos) {
            if (data[pos] == 'O' && data[pos + 1] == 'H' && data[pos + 2] == 'D' && data[pos + 3] == 'R' && data[pos + 4] == 2) {
                if (visited.insert(pos).second) {
                    std::vector<std::pair<std::string, std::size_t>> ignored;
                    parseHdf5OhdrV2(data, pos, baseAddr, szOff, szLen, "", ignored, res.datasets, 1);
                }
            }
        }
    }
    res.ok = true;
    return res;
}

std::string hdf5ReadResultToJson(const Hdf5ReadResult& res) {
    using namespace curriculum::detail;
    std::ostringstream os;
    os << "{\"schema\":\"tec.hdf5-reader/1.0\",\"ok\":" << boolean(res.ok)
       << ",\"isMatV73\":" << boolean(res.isMatV73)
       << ",\"superblockVersion\":" << res.superblockVersion
       << ",\"error\":" << q(res.error)
       << ",\"datasetCount\":" << res.datasets.size()
       << ",\"datasets\":[";
    for (std::size_t i = 0; i < res.datasets.size(); ++i) {
        if (i) os << ',';
        const auto& ds = res.datasets[i];
        os << "{\"name\":" << q(ds.name) << ",\"dtype\":" << q(ds.dtype) << ",\"dims\":[";
        for (std::size_t k = 0; k < ds.dims.size(); ++k) { if (k) os << ','; os << ds.dims[k]; }
        os << "],\"valueCount\":" << ds.values.size() << ",\"values\":[";
        const std::size_t nShow = std::min<std::size_t>(ds.values.size(), 32);
        for (std::size_t k = 0; k < nShow; ++k) { if (k) os << ','; os << num(ds.values[k]); }
        os << "]}";
    }
    os << "]}";
    return os.str();
}

CircuitImportResult importEagleSchToCircuit(const std::string& text, const std::string& label) {
    CircuitImportResult res;
    res.sourceFormat = "eagle_xml";
    res.metadata["title"] = label.empty() ? "EAGLE Schematic" : label;
    if (text.find("<eagle") == std::string::npos || text.find("<schematic") == std::string::npos) {
        res.error = "Archivo EAGLE XML sin bloque <schematic>";
        return res;
    }
    struct EaglePart { std::string name, device, value; };
    std::map<std::string, EaglePart> parts;
    auto attrVal = [](const std::string& tag, const std::string& key) -> std::string {
        const std::string pat = key + "=\"";
        auto p = tag.find(pat);
        if (p == std::string::npos) return {};
        auto e = tag.find('"', p + pat.size());
        return e == std::string::npos ? std::string{} : tag.substr(p + pat.size(), e - (p + pat.size()));
    };
    for (std::size_t p = 0; (p = text.find("<part ", p)) != std::string::npos; ) {
        auto gt = text.find('>', p);
        if (gt == std::string::npos) break;
        const std::string tag = text.substr(p, gt - p + 1);
        EaglePart ep{attrVal(tag, "name"), attrVal(tag, "deviceset"), attrVal(tag, "value")};
        if (!ep.name.empty()) parts[ep.name] = ep;
        p = gt + 1;
    }
    // Map (part, pin) -> netName from <net name="..."><segment>...<pinref part="..." pin="..."/>
    std::map<std::string, std::map<std::string, std::string>> partPins;
    for (std::size_t p = 0; (p = text.find("<net ", p)) != std::string::npos; ) {
        auto gt = text.find('>', p);
        auto endNet = text.find("</net>", gt);
        if (gt == std::string::npos || endNet == std::string::npos) break;
        std::string netName = attrVal(text.substr(p, gt - p + 1), "name");
        const std::string lowNet = toLower(netName);
        if (lowNet == "gnd" || lowNet == "0" || lowNet == "vss") netName = "0";
        const std::string body = text.substr(gt + 1, endNet - gt - 1);
        for (std::size_t q = 0; (q = body.find("<pinref ", q)) != std::string::npos; ) {
            auto qgt = body.find('>', q);
            if (qgt == std::string::npos) break;
            const std::string ptag = body.substr(q, qgt - q + 1);
            const std::string pn = attrVal(ptag, "part");
            const std::string pin = attrVal(ptag, "pin");
            if (!pn.empty() && !pin.empty() && !netName.empty()) partPins[pn][pin] = netName;
            q = qgt + 1;
        }
        p = endNet + 6;
    }
    for (const auto& [pname, ep] : parts) {
        auto itP = partPins.find(pname);
        if (itP == partPins.end() || itP->second.size() < 2) continue;
        std::vector<std::string> pNets;
        for (const auto& [pin, net] : itP->second) pNets.push_back(net);
        const char ch0 = static_cast<char>(std::toupper(static_cast<unsigned char>(pname[0])));
        bool parsedOk = false;
        const double val = parseSpiceNumber(ep.value, parsedOk);
        const bool hasVal = parsedOk && val > 0.0;
        lab::Element el;
        el.id = pname;
        el.a = pNets[0];
        el.b = pNets[1];
        if (ch0 == 'R' && hasVal) { el.kind = lab::Element::Kind::Resistor; el.R = val; res.elements.push_back(el); }
        else if (ch0 == 'C' && hasVal) { el.kind = lab::Element::Kind::Capacitor; el.C = val; res.elements.push_back(el); }
        else if (ch0 == 'L' && hasVal) { el.kind = lab::Element::Kind::Inductor; el.L = val; res.elements.push_back(el); }
        else if (ch0 == 'V' && parsedOk) {
            el.kind = lab::Element::Kind::VSource; el.source.type = lab::SourceDesc::Type::Dc; el.source.value = val;
            res.elements.push_back(el);
        } else if (ch0 == 'D') { el.kind = lab::Element::Kind::Diode; res.elements.push_back(el); }
    }
    res.ok = !res.elements.empty();
    if (!res.ok) res.error = "Esquema EAGLE XML sin elementos simulables con >=2 pines conectados";
    return res;
}

CircuitImportResult importQucsSchToCircuit(const std::string& text, const std::string& label) {
    CircuitImportResult res;
    res.sourceFormat = "qucs_sch";
    res.metadata["title"] = label.empty() ? "Qucs Schematic" : label;
    if (text.find("<Qucs Schematic") == std::string::npos) {
        res.error = "Archivo Qucs invalido (falta cabecera <Qucs Schematic)";
        return res;
    }
    // Union-Find on 2D coordinates (x,y) connected by <Wires>
    std::map<std::pair<int, int>, std::pair<int, int>> parent;
    std::function<std::pair<int, int>(std::pair<int, int>)> find = [&](std::pair<int, int> k) {
        if (!parent.count(k)) parent[k] = k;
        return parent[k] == k ? k : (parent[k] = find(parent[k]));
    };
    auto unite = [&](std::pair<int, int> a, std::pair<int, int> b) {
        auto ra = find(a), rb = find(b);
        if (ra != rb) parent[ra] = rb;
    };
    struct QComp { std::string type, name; int x = 0, y = 0, rot = 0; std::string valStr; };
    std::vector<QComp> comps;
    std::set<std::pair<int, int>> gndPts;
    bool inComp = false, inWire = false;
    std::istringstream iss(text);
    std::string line;
    while (std::getline(iss, line)) {
        std::string t = trim(line);
        if (t == "<Components>") { inComp = true; continue; }
        if (t == "</Components>") { inComp = false; continue; }
        if (t == "<Wires>") { inWire = true; continue; }
        if (t == "</Wires>") { inWire = false; continue; }
        if (inWire && t.starts_with("<")) {
            auto toks = splitWs(t.substr(1));
            if (toks.size() >= 4) {
                unite({std::atoi(toks[0].c_str()), std::atoi(toks[1].c_str())},
                      {std::atoi(toks[2].c_str()), std::atoi(toks[3].c_str())});
            }
        } else if (inComp && t.starts_with("<")) {
            // Format: <Type Name Active X Y Tx Ty Mirror Rot "Val=..." 1 ...>
            auto toks = splitWs(t.substr(1));
            if (toks.size() >= 5) {
                QComp qc;
                qc.type = toks[0]; qc.name = toks[1];
                qc.x = std::atoi(toks[3].c_str()); qc.y = std::atoi(toks[4].c_str());
                qc.rot = (toks.size() >= 9) ? std::atoi(toks[8].c_str()) : 0;
                if (auto q1 = t.find('"'); q1 != std::string::npos) {
                    if (auto q2 = t.find('"', q1 + 1); q2 != std::string::npos) {
                        std::string kv = t.substr(q1 + 1, q2 - q1 - 1);
                        if (auto eq = kv.find('='); eq != std::string::npos) kv = kv.substr(eq + 1);
                        qc.valStr = trim(kv);
                    }
                }
                if (qc.type == "GND") gndPts.insert({qc.x, qc.y});
                else comps.push_back(qc);
            }
        }
    }
    std::set<std::pair<int, int>> gndRoots;
    for (auto gp : gndPts) gndRoots.insert(find(gp));
    std::map<std::pair<int, int>, std::string> rootNames;
    int nextN = 1;
    auto nodeName = [&](std::pair<int, int> pt) -> std::string {
        auto r = find(pt);
        if (gndRoots.count(r)) return "0";
        auto it = rootNames.find(r);
        if (it == rootNames.end()) it = rootNames.emplace(r, "n" + std::to_string(nextN++)).first;
        return it->second;
    };
    for (const auto& qc : comps) {
        // Standard Qucs 2-terminal pin offsets: horizontal (+/-30, 0) when rot%2==0, vertical (0, +/-30) when rot%2==1
        const int dx = (qc.rot % 2 == 0) ? 30 : 0;
        const int dy = (qc.rot % 2 == 0) ? 0 : 30;
        std::string na = nodeName({qc.x - dx, qc.y - dy});
        std::string nb = nodeName({qc.x + dx, qc.y + dy});
        if (na == nb) continue;
        // Strip unit suffix ("Ohm", "F", "H", "V") for parseSpiceNumber
        std::string cleanVal = qc.valStr;
        for (const char* suf : {"Ohm", "ohm", "Hz", "V", "F", "H", "A"}) {
            if (cleanVal.size() > std::strlen(suf) && cleanVal.ends_with(suf)) {
                cleanVal.resize(cleanVal.size() - std::strlen(suf));
                cleanVal = trim(cleanVal);
                break;
            }
        }
        bool okNum = false;
        const double val = parseSpiceNumber(cleanVal, okNum);
        lab::Element el;
        el.id = qc.name; el.a = na; el.b = nb;
        if (qc.type == "R" && okNum && val > 0.0) { el.kind = lab::Element::Kind::Resistor; el.R = val; res.elements.push_back(el); }
        else if (qc.type == "C" && okNum && val > 0.0) { el.kind = lab::Element::Kind::Capacitor; el.C = val; res.elements.push_back(el); }
        else if (qc.type == "L" && okNum && val > 0.0) { el.kind = lab::Element::Kind::Inductor; el.L = val; res.elements.push_back(el); }
        else if (qc.type == "Vdc" && okNum) {
            el.kind = lab::Element::Kind::VSource; el.source.type = lab::SourceDesc::Type::Dc; el.source.value = val;
            res.elements.push_back(el);
        } else if (qc.type == "Diode") { el.kind = lab::Element::Kind::Diode; res.elements.push_back(el); }
    }
    res.ok = !res.elements.empty();
    if (!res.ok) res.error = "Esquema Qucs sin elementos simulables conectados";
    return res;
}

EdaInspectionReport inspectHdf5OrMat73Bytes(std::span<const std::uint8_t> data) {
    EdaInspectionReport r;
    const auto h5 = readHdf5DatasetsBytes(data);
    if (!h5.ok) {
        r.format = "hdf5";
        r.error = h5.error;
        return r;
    }
    static constexpr std::uint8_t kHdf5Sig[8] = {0x89, 'H', 'D', 'F', '\r', '\n', 0x1A, '\n'};
    std::size_t sbOff = 0;
    for (std::size_t cand : {std::size_t{0}, std::size_t{512}, std::size_t{1024}, std::size_t{2048}}) {
        if (cand + 16 <= data.size() && std::equal(std::begin(kHdf5Sig), std::end(kHdf5Sig), data.begin() + cand)) {
            sbOff = cand;
            break;
        }
    }
    const bool isMat73 = h5.isMatV73;
    r.format = isMat73 ? "matlab_mat_v73_hdf5" : "hdf5";
    const int sbVer = h5.superblockVersion;
    r.metadata["superblock_offset"] = std::to_string(sbOff);
    r.metadata["superblock_version"] = std::to_string(sbVer);
    if (sbVer == 0 || sbVer == 1) {
        if (sbOff + 24 <= data.size()) {
            r.metadata["sizeof_offsets"] = std::to_string(static_cast<int>(data[sbOff + 13]));
            r.metadata["sizeof_lengths"] = std::to_string(static_cast<int>(data[sbOff + 14]));
        }
    } else if (sbVer == 2 || sbVer == 3) {
        if (sbOff + 16 <= data.size()) {
            r.metadata["sizeof_offsets"] = std::to_string(static_cast<int>(data[sbOff + 9]));
            r.metadata["sizeof_lengths"] = std::to_string(static_cast<int>(data[sbOff + 10]));
        }
    }
    r.metadata["size_bytes"] = std::to_string(data.size());
    r.metadata["dataset_count"] = std::to_string(h5.datasets.size());
    if (isMat73) {
        std::string hdr(reinterpret_cast<const char*>(data.data()), 116);
        while (!hdr.empty() && (hdr.back() == ' ' || hdr.back() == '\0')) hdr.pop_back();
        r.metadata["matlab_header"] = hdr;
        r.entities.push_back("MAT_V73_HDF5");
    } else {
        r.entities.push_back("HDF5_SUPERBLOCK_V" + std::to_string(sbVer));
    }
    for (const auto& ds : h5.datasets) {
        std::string dimsStr;
        for (std::size_t k = 0; k < ds.dims.size(); ++k) {
            if (k) dimsStr += "x";
            dimsStr += std::to_string(ds.dims[k]);
        }
        r.entities.push_back("dataset:" + ds.name + ":" + ds.dtype + "[" + dimsStr + "]");
        if (!ds.values.empty()) {
            r.metadata["dataset_" + ds.name + "_first"] = std::to_string(ds.values.front());
            r.metadata["dataset_" + ds.name + "_count"] = std::to_string(ds.values.size());
        }
    }
    r.ok = true;
    return r;
}

EdaInspectionReport extractMlxCodeBytes(std::span<const std::uint8_t> data, std::string* extractedCodeOut) {
    EdaInspectionReport r;
    r.format = "matlab_mlx";
    auto z = openZipBytes(data);
    if (!z.ok) {
        r.error = "Archivo .mlx no es un contenedor OPC ZIP valido";
        return r;
    }
    auto docXml = z.readText("matlab/document.xml");
    if (!docXml) {
        r.error = "Paquete .mlx sin matlab/document.xml";
        return r;
    }
    // Extract <w:t ...>code</w:t> runs from code paragraphs
    std::string code;
    std::size_t pos = 0;
    int lineCount = 0;
    while ((pos = docXml->find("<w:p", pos)) != std::string::npos) {
        const auto pEnd = docXml->find("</w:p>", pos);
        if (pEnd == std::string::npos) break;
        const std::string pChunk = docXml->substr(pos, pEnd - pos);
        const bool isCode = (pChunk.find("code") != std::string::npos || pChunk.find("<w:pStyle") == std::string::npos);
        if (isCode) {
            std::string pLine;
            std::size_t tp = 0;
            while ((tp = pChunk.find("<w:t", tp)) != std::string::npos) {
                const auto gt = pChunk.find('>', tp);
                const auto te = pChunk.find("</w:t>", gt);
                if (gt == std::string::npos || te == std::string::npos) break;
                pLine += pChunk.substr(gt + 1, te - gt - 1);
                tp = te + 6;
            }
            // Unescape XML entities
            auto repl = [&](const std::string& from, const std::string& to) {
                for (std::size_t i = 0; (i = pLine.find(from, i)) != std::string::npos; i += to.size())
                    pLine.replace(i, from.size(), to);
            };
            repl("&lt;", "<"); repl("&gt;", ">"); repl("&amp;", "&"); repl("&quot;", "\""); repl("&apos;", "'");
            if (!trim(pLine).empty()) {
                code += pLine + "\n";
                ++lineCount;
            }
        }
        pos = pEnd + 6;
    }
    if (extractedCodeOut) *extractedCodeOut = code;
    r.metadata["code_lines"] = std::to_string(lineCount);
    r.metadata["code_bytes"] = std::to_string(code.size());
    r.entities.push_back("matlab/document.xml");
    r.ok = lineCount > 0;
    if (!r.ok) r.error = "No se extrajo codigo MATLAB de matlab/document.xml";
    return r;
}

EdaInspectionReport inspectEdaOrMeshFile(const std::filesystem::path& path) {
    try {
        auto bytes = detail::readBounded(path, 32u << 20);
        const std::string text(bytes.begin(), bytes.end());
        const std::string ext = toLower(path.extension().string());
        if (ext == ".gbr" || ext == ".gtl" || ext == ".gbl" || ext == ".gts" || ext == ".gbs" ||
            ext == ".gko" || ext == ".gm1" || ext == ".gto" || ext == ".gbo" || ext == ".gtp" || ext == ".gbp")
            return inspectGerberRs274xText(text);
        if (ext == ".drl" || ext == ".xln") return inspectExcellonDrillText(text);
        if (ext == ".vhd" || ext == ".vhdl") return inspectVhdlText(text);
        if (ext == ".brd") return inspectEagleXmlText(text);
        if (ext == ".sch") {
            if (text.find("<Qucs Schematic") != std::string::npos) return inspectQucsSchematicText(text);
            return inspectEagleXmlText(text);
        }
        if (ext == ".obj" || ext == ".ply") return inspectObjOrPlyMeshText(text, ext);
        if (ext == ".prjpcb" || ext == ".schdoc" || ext == ".pcbdoc") return inspectAltiumPrjOrSchBytes(bytes, ext);
        if (ext == ".opj") return inspectOrcadOpjText(text);
        if (ext == ".grc") return inspectGnuRadioGrcText(text);
        if (ext == ".tdms") return inspectNiTdmsBytes(bytes);
        if (ext == ".wfm") return inspectScopeWfmBytes(bytes);
        if (ext == ".msh") return inspectGmshMshText(text);
        if (ext == ".3mf") return inspect3mfBytes(bytes);
        if (ext == ".igs" || ext == ".iges") return inspectIgesText(text);
        if (ext == ".fbx") return inspectFbxAsciiText(text);
        if (ext == ".lef" || ext == ".def") return inspectLefDefText(text, ext);
        if (ext == ".h5" || ext == ".hdf5" || ext == ".mat") return inspectHdf5OrMat73Bytes(bytes);
        if (ext == ".mlx") return extractMlxCodeBytes(bytes);
        EdaInspectionReport r;
        r.format = "unknown";
        r.error = "Extension EDA/malla no reconocida: " + ext;
        return r;
    } catch (const std::exception& ex) {
        EdaInspectionReport r;
        r.error = ex.what();
        return r;
    }
}

std::string edaInspectionToJson(const EdaInspectionReport& rep) {
    using namespace curriculum::detail;
    std::ostringstream os;
    os << "{\"ok\":" << boolean(rep.ok)
       << ",\"error\":" << q(rep.error)
       << ",\"format\":" << q(rep.format)
       << ",\"entityCount\":" << rep.entities.size()
       << ",\"entities\":" << array(rep.entities, q)
       << ",\"metadata\":{";
    bool first = true;
    for (const auto& [k, v] : rep.metadata) {
        if (!first) os << ',';
        first = false;
        os << q(k) << ":" << q(v);
    }
    os << "},\"warnings\":" << array(rep.warnings, q) << "}";
    return os.str();
}

} // namespace lab::importers
