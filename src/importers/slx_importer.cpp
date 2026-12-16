#include "importers/slx_importer.h"

#include "curriculum/sha256.h"
#include "importers/xml_pull.h"
#include "importers/zip_inflate.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <fstream>
#include <functional>
#include <iomanip>
#include <limits>
#include <map>
#include <queue>
#include <regex>
#include <set>
#include <sstream>
#include <stdexcept>

namespace lab::importers {

namespace {

using lab::control::Matrix;
using lab::control::StateSpace;
using lab::control::TransferFunction;

std::string trim(std::string_view sv) {
    std::size_t a = 0;
    while (a < sv.size() && std::isspace(static_cast<unsigned char>(sv[a]))) ++a;
    std::size_t b = sv.size();
    while (b > a && std::isspace(static_cast<unsigned char>(sv[b - 1]))) --b;
    return std::string(sv.substr(a, b - a));
}

std::string jsonEscape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default: out += c; break;
        }
    }
    return out;
}

bool parseDoubleStrict(const std::string& s, double& out) {
    const std::string t = trim(s);
    if (t.empty()) return false;
    try {
        std::size_t pos = 0;
        out = std::stod(t, &pos);
        while (pos < t.size() && std::isspace(static_cast<unsigned char>(t[pos]))) ++pos;
        return pos == t.size() && std::isfinite(out);
    } catch (...) {
        return false;
    }
}

bool isIdentifier(const std::string& s) {
    if (s.empty()) return false;
    const unsigned char c0 = static_cast<unsigned char>(s[0]);
    if (!(std::isalpha(c0) || c0 == '_')) return false;
    for (std::size_t i = 1; i < s.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        if (!(std::isalnum(c) || c == '_')) return false;
    }
    return true;
}

// Evalúa una expresión matricial/escalar de Simulink:
// ejemplos: "[0;0;1]", "-[406.3 135.3 15.81]", "[1,1,1]", "A", "-K", "x_0", "1.5"
struct MatrixEvalResult {
    bool ok = false;
    Matrix value;
    std::vector<std::string> missingSymbols;
    std::string error;
};

MatrixEvalResult evalSlxMatrixExpr(const std::string& rawExpr, const WorkspaceMap& ws) {
    MatrixEvalResult res;
    std::string s = trim(rawExpr);
    if (s.empty()) {
        res.ok = true;
        res.value = Matrix(1, 1, 1.0);
        return res;
    }

    // Quitar paréntesis externos balanceados
    while (s.size() >= 2 && s.front() == '(' && s.back() == ')') {
        int depth = 0;
        bool wrapsAll = true;
        for (std::size_t i = 0; i < s.size(); ++i) {
            if (s[i] == '(') ++depth;
            else if (s[i] == ')') --depth;
            if (depth == 0 && i + 1 < s.size()) { wrapsAll = false; break; }
        }
        if (!wrapsAll) break;
        s = trim(s.substr(1, s.size() - 2));
    }

    // Signo unario inicial (+/-)
    double sign = 1.0;
    while (!s.empty() && (s.front() == '-' || s.front() == '+')) {
        if (s.front() == '-') sign = -sign;
        s = trim(s.substr(1));
    }

    // Escalar numérico
    double scalar = 0.0;
    if (parseDoubleStrict(s, scalar)) {
        res.ok = true;
        res.value = Matrix(1, 1, sign * scalar);
        return res;
    }

    // Identificador de workspace (ej. A, B, C, K, L, x_0, xh_0)
    if (isIdentifier(s)) {
        const auto it = ws.find(s);
        if (it == ws.end()) {
            res.missingSymbols.push_back(s);
            res.error = "Variable de workspace no definida: " + s;
            return res;
        }
        res.ok = true;
        res.value = (sign < 0.0) ? lab::control::matScale(it->second, -1.0) : it->second;
        return res;
    }

    // Literal matricial MATLAB [...]
    if (s.size() >= 2 && s.front() == '[' && s.back() == ']') {
        const std::string body = trim(s.substr(1, s.size() - 2));
        if (body.empty()) {
            res.ok = true;
            res.value = Matrix(1, 1, 0.0);
            return res;
        }
        std::vector<std::vector<double>> rows;
        std::size_t start = 0;
        while (start <= body.size()) {
            std::size_t semi = body.find(';', start);
            const std::string rowStr = trim(body.substr(start, semi == std::string::npos ? std::string::npos : semi - start));
            if (!rowStr.empty()) {
                std::vector<double> row;
                std::size_t i = 0;
                while (i < rowStr.size()) {
                    while (i < rowStr.size() && (std::isspace(static_cast<unsigned char>(rowStr[i])) || rowStr[i] == ',')) ++i;
                    if (i >= rowStr.size()) break;
                    std::size_t j = i;
                    while (j < rowStr.size() && !std::isspace(static_cast<unsigned char>(rowStr[j])) && rowStr[j] != ',') ++j;
                    const std::string tok = rowStr.substr(i, j - i);
                    double v = 0.0;
                    if (parseDoubleStrict(tok, v)) {
                        row.push_back(sign * v);
                    } else if (isIdentifier(tok)) {
                        const auto it = ws.find(tok);
                        if (it == ws.end() || it->second.data.empty()) {
                            res.missingSymbols.push_back(tok);
                        } else {
                            row.push_back(sign * it->second.data[0]);
                        }
                    } else {
                        // Soporte para "-var" dentro de literal
                        if (tok.size() > 1 && tok[0] == '-' && isIdentifier(tok.substr(1))) {
                            const std::string sym = tok.substr(1);
                            const auto it = ws.find(sym);
                            if (it == ws.end() || it->second.data.empty()) res.missingSymbols.push_back(sym);
                            else row.push_back(-sign * it->second.data[0]);
                        } else {
                            res.error = "Token matricial no reconocido: " + tok;
                            return res;
                        }
                    }
                    i = j;
                }
                if (!row.empty()) rows.push_back(std::move(row));
            }
            if (semi == std::string::npos) break;
            start = semi + 1;
        }

        if (!res.missingSymbols.empty()) {
            res.error = "Faltan variables de workspace en matriz";
            return res;
        }
        if (rows.empty()) {
            res.error = "Matriz vacia";
            return res;
        }
        const std::size_t cols = rows.front().size();
        for (const auto& r : rows) {
            if (r.size() != cols) {
                res.error = "Filas con distinto numero de columnas en matriz Simulink";
                return res;
            }
        }
        res.ok = true;
        res.value = Matrix::fromRows(rows);
        return res;
    }

    // Fallback: intentar buscar identificadores simples en expresiones tipo "2*K"
    std::string tok;
    for (char c : s) {
        if (std::isalnum(static_cast<unsigned char>(c)) || c == '_') {
            tok.push_back(c);
        } else {
            if (isIdentifier(tok) && tok != "e" && tok != "E") res.missingSymbols.push_back(tok);
            tok.clear();
        }
    }
    if (isIdentifier(tok) && tok != "e" && tok != "E") res.missingSymbols.push_back(tok);
    res.error = "Expresion Simulink no evaluable directamente: " + rawExpr;
    return res;
}

namespace {
constexpr std::size_t kEmbeddedWorkspaceLimit = 64u * 1024u;

bool parseLiteralAssignments(const std::string& input, WorkspaceMap& result) {
    if (input.empty() || input.size() > kEmbeddedWorkspaceLimit) return false;
    static const std::regex assignment(R"(^([A-Za-z][A-Za-z0-9_]{0,62})[\t ]*=[\t ]*(.+);[\t ]*$)");
    static const std::regex number(R"([+-]?(?:[0-9]+(?:\.[0-9]*)?|\.[0-9]+)(?:[eE][+-]?[0-9]+)?)");
    const WorkspaceMap empty;
    WorkspaceMap values;
    std::istringstream lines(input);
    std::string raw;
    while (std::getline(lines, raw)) {
        const auto line=trim(raw);
        if (line.empty()) continue;
        std::smatch match;
        if (values.size() >= 256 || !std::regex_match(line, match, assignment)) return false;
        const std::string value=trim(match[2].str());
        if (value.empty() || value.size() > 8192) return false;
        if (value.front()=='[' && value.back()==']') {
            const auto interior=std::string_view(value).substr(1,value.size()-2);
            std::size_t start=0;
            for (;;) {
                const auto end=interior.find(';',start);
                const auto row=trim(interior.substr(start,end==std::string_view::npos ? end : end-start));
                if (row.empty() || row.front()==',' || row.back()==',') return false;
                bool needsValue=true;
                std::size_t at=0;
                while (at<row.size()) {
                    const auto c=static_cast<unsigned char>(row[at]);
                    if (std::isspace(c)) { ++at; continue; }
                    if (c==',') {
                        if (needsValue) return false;
                        needsValue=true;
                        ++at;
                        continue;
                    }
                    std::size_t j=at+1;
                    while (j<row.size() && !std::isspace(static_cast<unsigned char>(row[j])) && row[j]!=',') ++j;
                    if (!std::regex_match(row.begin()+at,row.begin()+j,number)) return false;
                    needsValue=false;
                    at=j;
                }
                if (needsValue) return false;
                if (end==std::string_view::npos) break;
                start=end+1;
            }
        } else if (!std::regex_match(value,number)) {
            return false; // no expressions, calls, external files or callbacks
        }
        auto parsed=evalSlxMatrixExpr(value,empty);
        if (!parsed.ok || parsed.value.data.size()>2048 ||
            !values.emplace(match[1].str(),std::move(parsed.value)).second) return false;
    }
    if (values.empty()) return false;
    result=std::move(values); // atomic: a single unsupported statement discards all literals
    return true;
}

std::string readEmbeddedWorkspace(const std::string& xml, WorkspaceMap& values) {
    XmlPull pull(xml);
    XmlTag tag;
    std::vector<std::string> tags;
    std::string source, code, key;
    std::set<std::string> captured;
    bool workspace=false;
    while (pull.next(tag)) {
        if (tag.closing) {
            if (!key.empty() && tags.size()==4 && tag.name=="P") {
                if (key=="WSDataSource") source=trim(tag.text);
                else code=tag.text;
                key.clear();
            }
            tags.pop_back();
            continue;
        }
        if (!key.empty()) return "unsupported_embedded_workspace";
        if (tags==std::vector<std::string>{"ModelInformation","Model"} && tag.name=="ModelWorkspace") {
            if (workspace || tag.selfClosing) return "unsupported_embedded_workspace";
            workspace=true;
        }
        if (tags==std::vector<std::string>{"ModelInformation","Model","ModelWorkspace"} && tag.name=="P") {
            const auto name=tag.attr("Name");
            if (name=="WSDataSource" || name=="WSMATLABCode") {
                if (tag.selfClosing || !captured.insert(name).second) return "unsupported_embedded_workspace";
                key=name;
            }
        }
        if (!tag.selfClosing) tags.push_back(tag.name);
    }
    if (!workspace) return "none";
    if (source!="MATLAB Code" || !parseLiteralAssignments(code,values)) return "unsupported_embedded_workspace";
    return "embedded_model_workspace_literals";
}

WorkspaceMap mergedWorkspace(const WorkspaceMap& embedded,const WorkspaceMap& overrides) {
    WorkspaceMap values=embedded;
    for (const auto& [key,value] : overrides) values.insert_or_assign(key,value);
    return values;
}

std::string effectiveWorkspaceSource(const SlxModel& model,const WorkspaceMap& overrides) {
    if (overrides.empty()) return model.workspaceSource;
    return model.embeddedWorkspace.empty() ? "explicit_workspace_override"
                                          : "embedded_literals_with_explicit_override";
}
} // namespace

int explicitPort(std::string_view token) {
    int port = 0;
    const auto end = token.data() + token.size();
    const auto [last, ec] = std::from_chars(token.data(), end, port);
    if (ec != std::errc{} || last != end || port < 1)
        throw std::invalid_argument("Puerto SLX no entero positivo");
    return port;
}

bool parseEndpoint(const std::string& raw, std::string_view marker, std::string& sidOut, int& portOut) {
    const std::string s = trim(raw);
    if (s.empty()) return false; // Unattached wire: no terminal to connect.
    const std::size_t hash = s.find('#');
    if (hash == std::string::npos || hash == 0 || !std::string_view(s).substr(hash).starts_with(marker))
        throw std::invalid_argument("Extremo SLX sin SID o con direccion de puerto invalida");
    sidOut = s.substr(0, hash);
    portOut = explicitPort(std::string_view(s).substr(hash + marker.size()));
    return true;
}

struct ParsedSystem {
    std::string systemName;
    std::vector<SlxBlock> blocks;
    std::vector<SlxLine> lines;
};

ParsedSystem parseSystemXml(const std::string& systemName, const std::string& xml) {
    ParsedSystem sys;
    sys.systemName = systemName;
    XmlPull pull(xml);
    XmlTag tag;

    int depth = 0;
    bool inBlock = false;
    int blockDepth = 0;
    SlxBlock curBlock;

    bool inLine = false;
    int lineDepth = 0;
    std::string lineSrc;
    std::vector<std::string> lineDsts;

    bool inP = false;
    std::string curPName;

    while (pull.next(tag)) {
        if (tag.closing) {
            if (inP && tag.name == "P") {
                const std::string val = trim(tag.text);
                if (inBlock && !curPName.empty()) {
                    // Conservar propiedades directas de Block e InstanceData sin sobreescribir propiedades ya fijadas
                    if (curBlock.params.find(curPName) == curBlock.params.end()) {
                        curBlock.params[curPName] = val;
                    }
                } else if (inLine) {
                    if (curPName == "Src") {
                        if (!lineSrc.empty()) throw std::invalid_argument("Multiples origenes en una linea SLX");
                        lineSrc = val;
                    }
                    else if (curPName == "Dst") lineDsts.push_back(val);
                }
                inP = false;
                curPName.clear();
            }
            if (inBlock && tag.name == "Block" && depth == blockDepth) {
                sys.blocks.push_back(std::move(curBlock));
                curBlock = {};
                inBlock = false;
            }
            if (inLine && tag.name == "Line" && depth == lineDepth) {
                std::string srcSid;
                int srcPort = 1;
                if (parseEndpoint(lineSrc, "#out:", srcSid, srcPort)) {
                    for (const auto& d : lineDsts) {
                        std::string dstSid;
                        int dstPort = 1;
                        if (parseEndpoint(d, "#in:", dstSid, dstPort)) {
                            SlxLine ln;
                            ln.systemName = systemName;
                            ln.srcBlock = srcSid;
                            ln.srcPort = srcPort;
                            ln.dstBlock = dstSid;
                            ln.dstPort = dstPort;
                            sys.lines.push_back(std::move(ln));
                        }
                    }
                }
                lineSrc.clear();
                lineDsts.clear();
                inLine = false;
            }
            --depth;
            continue;
        }

        const int myDepth = depth + 1;
        if (!tag.selfClosing) ++depth;

        if (!inBlock && !inLine && tag.name == "Block") {
            inBlock = !tag.selfClosing;
            blockDepth = myDepth;
            curBlock = {};
            curBlock.systemName = systemName;
            curBlock.blockType = tag.attr("BlockType");
            curBlock.name = tag.attr("Name");
            curBlock.sid = tag.attr("SID");
            curBlock.scopedId = curBlock.sid;
            if (tag.selfClosing) {
                sys.blocks.push_back(std::move(curBlock));
                curBlock = {};
            }
            continue;
        }
        if (!inBlock && !inLine && tag.name == "Line") {
            inLine = !tag.selfClosing;
            lineDepth = myDepth;
            lineSrc.clear();
            lineDsts.clear();
            continue;
        }
        if (inBlock && tag.name == "System") {
            const std::string ref = tag.attr("Ref");
            if (!ref.empty()) curBlock.systemRef = ref;
            continue;
        }
        if ((inBlock || inLine) && tag.name == "P" && !tag.selfClosing) {
            inP = true;
            curPName = tag.attr("Name");
        }
    }

    return sys;
}

double parseStopTimeFromConfig(const std::string& xml) {
    try {
        XmlPull pull(xml);
        XmlTag tag;
        bool inStop = false;
        while (pull.next(tag)) {
            if (!tag.closing && !tag.selfClosing && tag.name == "P" && tag.attr("Name") == "StopTime") {
                inStop = true;
            } else if (tag.closing && tag.name == "P" && inStop) {
                double val = 10.0;
                // No reinterpretar, por ejemplo, un pulso de 2 ms como 50 ms.
                return parseDoubleStrict(tag.text, val) && val > 0.0 ? val : 0.0;
            }
        }
    } catch (...) {
    }
    return 10.0;
}

int parsePortIndex(const SlxBlock& blk) {
    const auto it = blk.params.find("Port");
    if (it == blk.params.end()) return 1;
    return explicitPort(trim(it->second));
}

void flattenSystemRecursive(const std::string& sysName,
                            const std::string& prefix,
                            const std::map<std::string, ParsedSystem>& systems,
                            std::vector<SlxBlock>& outBlocks,
                            std::vector<SlxLine>& outLines,
                            int recursionDepth = 0) {
    if (recursionDepth > 8) return;
    const auto sysIt = systems.find(sysName);
    if (sysIt == systems.end()) return;
    const auto& sys = sysIt->second;

    auto makeScoped = [&](const std::string& sid) {
        return prefix.empty() ? sid : (prefix + "/" + sid);
    };

    // Mapas para subsistemas encontrados en este nivel:
    // subScopedId -> (inportPort -> childInportScopedId, outportPort -> childOutportScopedId)
    struct SubPorts {
        std::map<int, std::string> inports;
        std::map<int, std::string> outports;
    };
    std::map<std::string, SubPorts> subPortsMap;
    std::set<std::string> expandedSubs;

    std::vector<SlxBlock> childBlocks;
    std::vector<SlxLine> childLines;

    for (const auto& blk : sys.blocks) {
        SlxBlock copy = blk;
        copy.scopedId = makeScoped(blk.sid);
        if (blk.blockType == "SubSystem" && !blk.systemRef.empty() && systems.contains(blk.systemRef)) {
            expandedSubs.insert(copy.scopedId);
            std::vector<SlxBlock> subBlks;
            std::vector<SlxLine> subLns;
            flattenSystemRecursive(blk.systemRef, copy.scopedId, systems, subBlks, subLns, recursionDepth + 1);
            SubPorts sp;
            for (const auto& sb : subBlks) {
                if (sb.blockType == "Inport" && sb.systemName == blk.systemRef) {
                    if (!sp.inports.emplace(parsePortIndex(sb), sb.scopedId).second)
                        throw std::invalid_argument("Inport SLX duplicado en " + copy.scopedId);
                } else if (sb.blockType == "Outport" && sb.systemName == blk.systemRef) {
                    if (!sp.outports.emplace(parsePortIndex(sb), sb.scopedId).second)
                        throw std::invalid_argument("Outport SLX duplicado en " + copy.scopedId);
                } else {
                    childBlocks.push_back(sb);
                }
            }
            subPortsMap[copy.scopedId] = std::move(sp);
            for (const auto& sl : subLns) childLines.push_back(sl);
        } else {
            outBlocks.push_back(std::move(copy));
        }
    }

    // Recopilar líneas locales con scopedId
    std::vector<SlxLine> localLines;
    localLines.reserve(sys.lines.size());
    for (const auto& ln : sys.lines) {
        SlxLine copy = ln;
        copy.srcBlock = makeScoped(ln.srcBlock);
        copy.dstBlock = makeScoped(ln.dstBlock);
        localLines.push_back(std::move(copy));
    }

    // Cablear fronteras de cada SubSystem expandido:
    // 1) parent line (src -> sub#in:p) + child line (inport_p#out:1 -> childDst) => (src -> childDst)
    // 2) child line (childSrc -> outport_p#in:1) + parent line (sub#out:p -> dst) => (childSrc -> dst)
    std::set<std::string> bridgePortIds;
    for (const auto& [subId, sp] : subPortsMap) {
        for (const auto& [_, id] : sp.inports) bridgePortIds.insert(id);
        for (const auto& [_, id] : sp.outports) bridgePortIds.insert(id);
    }

    // Añadir bloques hijos (ya sin Inport/Outport de frontera)
    for (auto& cb : childBlocks) outBlocks.push_back(std::move(cb));

    // Mantener líneas internas de subsistemas que no tocan Inport/Outport de frontera
    for (const auto& cl : childLines) {
        if (!bridgePortIds.contains(cl.srcBlock) && !bridgePortIds.contains(cl.dstBlock)) {
            outLines.push_back(cl);
        }
    }

    // Conectar entradas y salidas de subsistemas
    for (const auto& pl : localLines) {
        const bool srcIsSub = expandedSubs.contains(pl.srcBlock);
        const bool dstIsSub = expandedSubs.contains(pl.dstBlock);

        if (!srcIsSub && !dstIsSub) {
            outLines.push_back(pl);
            continue;
        }

        // Resolver fuente real (si srcIsSub, buscar drivers de su Outport)
        std::vector<std::pair<std::string, int>> resolvedSrcs;
        if (srcIsSub) {
            const auto& sp = subPortsMap.at(pl.srcBlock);
            const auto opIt = sp.outports.find(pl.srcPort);
            if (opIt == sp.outports.end())
                throw std::invalid_argument("Outport SLX inexistente en " + pl.srcBlock);
            for (const auto& cl : childLines) {
                if (cl.dstBlock == opIt->second)
                    resolvedSrcs.emplace_back(cl.srcBlock, cl.srcPort);
            }
        } else {
            resolvedSrcs.emplace_back(pl.srcBlock, pl.srcPort);
        }

        // Resolver destinos reales (si dstIsSub, buscar receptores de su Inport)
        std::vector<std::pair<std::string, int>> resolvedDsts;
        if (dstIsSub) {
            const auto& sp = subPortsMap.at(pl.dstBlock);
            const auto ipIt = sp.inports.find(pl.dstPort);
            if (ipIt == sp.inports.end())
                throw std::invalid_argument("Inport SLX inexistente en " + pl.dstBlock);
            for (const auto& cl : childLines) {
                if (cl.srcBlock == ipIt->second)
                    resolvedDsts.emplace_back(cl.dstBlock, cl.dstPort);
            }
        } else {
            resolvedDsts.emplace_back(pl.dstBlock, pl.dstPort);
        }

        for (const auto& [rs, rp] : resolvedSrcs) {
            for (const auto& [rd, rdp] : resolvedDsts) {
                SlxLine wired;
                wired.systemName = sysName;
                wired.srcBlock = rs;
                wired.srcPort = rp;
                wired.dstBlock = rd;
                wired.dstPort = rdp;
                outLines.push_back(std::move(wired));
            }
        }
    }
}

std::vector<char> parseSumSigns(const std::string& rawInputs) {
    std::vector<char> signs;
    for (char c : rawInputs) {
        if (c == '+' || c == '-') signs.push_back(c);
    }
    if (signs.empty()) return {'+', '+'};
    return signs;
}

void collectMissingVars(const SlxModel& model, const WorkspaceMap& ws, std::vector<std::string>& outMissing) {
    std::set<std::string> uniq;
    for (const auto& blk : model.flatBlocks) {
        if (blk.blockType == "Gain") {
            const auto it = blk.params.find("Gain");
            if (it != blk.params.end()) {
                const auto ev = evalSlxMatrixExpr(it->second, ws);
                for (const auto& sym : ev.missingSymbols) uniq.insert(sym);
            }
        } else if (blk.blockType == "Integrator") {
            const auto it = blk.params.find("InitialCondition");
            if (it != blk.params.end()) {
                const auto ev = evalSlxMatrixExpr(it->second, ws);
                for (const auto& sym : ev.missingSymbols) uniq.insert(sym);
            }
        } else if (blk.blockType == "TransferFcn") {
            for (const char* key : {"Numerator", "Denominator"}) {
                const auto it = blk.params.find(key);
                if (it != blk.params.end()) {
                    const auto ev = evalSlxMatrixExpr(it->second, ws);
                    for (const auto& sym : ev.missingSymbols) uniq.insert(sym);
                }
            }
        } else if (blk.blockType == "Constant") {
            const auto it = blk.params.find("Value");
            if (it != blk.params.end()) {
                const auto ev = evalSlxMatrixExpr(it->second, ws);
                for (const auto& sym : ev.missingSymbols) uniq.insert(sym);
            }
        }
    }
    outMissing.assign(uniq.begin(), uniq.end());
}

} // namespace

SlxModel parseSlxBytes(std::span<const std::uint8_t> data,
                       const std::string& label,
                       const WorkspaceMap& workspaceVars) {
    SlxModel model;
    model.sourcePath = label;
    model.sha256 = lab::curriculum::Sha256::hashBytes(data);

    const auto zip = openZipBytes(data);
    if (!zip.ok) {
        model.error = "No se pudo abrir el contenedor ZIP .slx: " + zip.error;
        model.status = "error";
        return model;
    }

    if (!zip.has("simulink/systems/system_root.xml")) {
        model.error = "El archivo .slx no contiene simulink/systems/system_root.xml";
        model.status = "error";
        return model;
    }

    if (zip.has("simulink/configSet0.xml")) {
        const auto cfg = zip.readText("simulink/configSet0.xml");
        if (cfg) model.stopTime = parseStopTimeFromConfig(*cfg);
    }

    if (zip.has("simulink/blockdiagram.xml")) {
        const auto modelXml=zip.readText("simulink/blockdiagram.xml",2u << 20);
        try {
            model.workspaceSource=modelXml ? readEmbeddedWorkspace(*modelXml,model.embeddedWorkspace)
                                           : "unsupported_embedded_workspace";
        } catch (const std::exception&) {
            model.embeddedWorkspace.clear();
            model.workspaceSource="unsupported_embedded_workspace";
        }
        if (model.workspaceSource=="unsupported_embedded_workspace") {
            model.warnings.push_back("Workspace incrustado no interpretado: solo se admiten literales numericos, sin ejecutar MATLAB");
        }
    }

    model.packageEntries = zip.names();
    for (const auto& entry : zip.entries) {
        if (entry.name.ends_with(".rels")) {
            if (auto relTxt = zip.readText(entry.name, 2u << 20)) {
                try {
                    XmlPull rp(*relTxt);
                    XmlTag rt;
                    while (rp.next(rt)) {
                        if (!rt.closing && rt.name == "Relationship") {
                            SlxRelationship rel;
                            rel.sourceRels = entry.name;
                            rel.id = rt.attr("Id");
                            rel.type = rt.attr("Type");
                            rel.target = rt.attr("Target");
                            if (!rel.target.empty()) model.relationships.push_back(std::move(rel));
                        }
                    }
                } catch (...) {
                }
            }
        } else if (entry.name.ends_with(".json")) {
            model.jsonMetadataFiles.push_back(entry.name);
        } else if (!model.hasThumbnailPng && entry.name.ends_with(".png")) {
            if (auto png = zip.readEntry(entry.name, 4u << 20); png && png->size() >= 24 &&
                (*png)[0] == 0x89 && (*png)[1] == 'P' && (*png)[2] == 'N' && (*png)[3] == 'G') {
                model.hasThumbnailPng = true;
                model.thumbnailWidth = (static_cast<std::uint32_t>((*png)[16]) << 24) |
                                       (static_cast<std::uint32_t>((*png)[17]) << 16) |
                                       (static_cast<std::uint32_t>((*png)[18]) << 8) |
                                       static_cast<std::uint32_t>((*png)[19]);
                model.thumbnailHeight = (static_cast<std::uint32_t>((*png)[20]) << 24) |
                                        (static_cast<std::uint32_t>((*png)[21]) << 16) |
                                        (static_cast<std::uint32_t>((*png)[22]) << 8) |
                                        static_cast<std::uint32_t>((*png)[23]);
            }
        }
    }

    std::map<std::string, ParsedSystem> systems;
    for (const auto& entry : zip.entries) {
        if (entry.name.starts_with("simulink/systems/") && entry.name.ends_with(".xml")) {
            model.systemFiles.push_back(entry.name);
            const auto xmlExp = zip.readText(entry.name);
            if (!xmlExp) {
                model.warnings.push_back("No se pudo descomprimir " + entry.name + ": " + xmlExp.error());
                continue;
            }
            const std::size_t slash = entry.name.rfind('/');
            const std::size_t dot = entry.name.rfind('.');
            const std::string sysName = entry.name.substr(slash + 1, dot - slash - 1);
            try {
                auto parsed = parseSystemXml(sysName, *xmlExp);
                for (const auto& b : parsed.blocks) model.rawBlocks.push_back(b);
                systems[sysName] = std::move(parsed);
            } catch (const std::exception& ex) {
                model.error = "Error XML en " + entry.name + ": " + ex.what();
                model.status = "error";
                return model;
            }
        }
    }
    std::sort(model.systemFiles.begin(), model.systemFiles.end());

    try {
        flattenSystemRecursive("system_root", "", systems, model.flatBlocks, model.flatLines);
    } catch (const std::invalid_argument& ex) {
        model.flatBlocks.clear();
        model.flatLines.clear();
        model.error = ex.what();
        return model;
    }

    collectMissingVars(model, mergedWorkspace(model.embeddedWorkspace,workspaceVars), model.missingVariables);
    model.ok = true;
    model.status = model.missingVariables.empty() ? "ready" : "missing_workspace_variables";
    return model;
}

SlxModel parseSlxFile(const std::filesystem::path& path, const WorkspaceMap& workspaceVars) {
    SlxModel model;
    auto u8 = path.u8string();
    model.sourcePath.assign(reinterpret_cast<const char*>(u8.data()), u8.size());

    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f) {
        model.error = "No se pudo abrir archivo .slx: " + model.sourcePath;
        model.status = "error";
        return model;
    }
    const auto sz = f.tellg();
    if (sz <= 0 || sz > (64LL << 20)) {
        model.error = "Tamano invalido de archivo .slx";
        model.status = "error";
        return model;
    }
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(sz));
    f.seekg(0);
    f.read(reinterpret_cast<char*>(bytes.data()), sz);
    return parseSlxBytes(bytes, model.sourcePath, workspaceVars);
}

SlxSimulationResult simulateSlxModel(const SlxModel& model,
                                     const WorkspaceMap& workspaceVars,
                                     double tEndOverride,
                                     double dtOverride) {
    SlxSimulationResult sim;
    sim.workspaceSource=effectiveWorkspaceSource(model,workspaceVars);
    sim.warnings=model.warnings;
    const WorkspaceMap effective=mergedWorkspace(model.embeddedWorkspace,workspaceVars);
    if (!model.ok) {
        sim.error = model.error.empty() ? "Modelo .slx invalido" : model.error;
        sim.status = "error";
        return sim;
    }

    const double stopTime = tEndOverride == 0.0 ? model.stopTime : tEndOverride;
    const double dt = dtOverride == 0.0 ? std::clamp(stopTime / 500.0, 0.001, 0.05) : dtOverride;
    const auto grid = lab::control::responseTimes(stopTime, dt, 10000);
    if (!grid) {
        sim.status = "invalid_time_grid";
        sim.error = grid.error();
        return sim;
    }

    collectMissingVars(model, effective, sim.missingVariables);
    if (!sim.missingVariables.empty()) {
        sim.status = "missing_workspace_variables";
        sim.error = "Faltan variables de workspace para simular el modelo .slx";
        return sim;
    }

    // Indexar bloques planos
    const int nb = static_cast<int>(model.flatBlocks.size());
    std::map<std::string, int> idToIdx;
    for (int i = 0; i < nb; ++i) {
        const auto& id = model.flatBlocks[static_cast<std::size_t>(i)].scopedId;
        if (id.empty() || !idToIdx.emplace(id, i).second) {
            sim.status = "invalid_connectivity";
            sim.error = "Identificador de bloque ausente o duplicado: " + id;
            return sim;
        }
    }

    struct CompiledBlock {
        int idx = 0;
        std::string scopedId;
        std::string type;
        std::string name;
        // Entradas: port (1-based) -> srcBlockIdx
        std::map<int, int> inDrivers;
        // Parámetros compilados
        Matrix gainMat;
        bool matrixMul = false;
        std::vector<char> sumSigns;
        double stepTime = 1.0;
        double stepBefore = 0.0;
        double stepAfter = 1.0;
        double rampSlope = 1.0;
        double rampStart = 0.0;
        double rampX0 = 0.0;
        Matrix constVal;
        Matrix initCond;
        bool hasExplicitInit = false;
        StateSpace tfSs;
        bool hasTf = false;
        std::string toWsName;
        // Bloques no lineales (Saturation, DeadZone, Switch, Relay, Product)
        double satLow = -1e30, satHigh = 1e30;
        double dzLow = -0.5, dzHigh = 0.5;
        double swThreshold = 0.0;
        double relayOnIn = 0.5, relayOffIn = -0.5, relayOnOut = 1.0, relayOffOut = 0.0;
        std::string prodOps = "**";
        // Estado en vector plano
        int stateOffset = -1;
        int stateDim = 0;
        int outDim = 1;
    };

    std::vector<CompiledBlock> blocks(static_cast<std::size_t>(nb));
    double maxGainNorm = 1.0;

    for (int i = 0; i < nb; ++i) {
        const auto& b = model.flatBlocks[static_cast<std::size_t>(i)];
        auto& cb = blocks[static_cast<std::size_t>(i)];
        cb.idx = i;
        cb.scopedId = b.scopedId;
        cb.type = b.blockType;
        cb.name = b.name;

        if (b.blockType == "Gain") {
            const auto gIt = b.params.find("Gain");
            const std::string gExpr = (gIt != b.params.end()) ? gIt->second : "1";
            const auto ev = evalSlxMatrixExpr(gExpr, effective);
            if (!ev.ok) {
                sim.error = "Error en Gain '" + b.name + "': " + ev.error;
                sim.status = "error";
                return sim;
            }
            cb.gainMat = ev.value;
            const auto mIt = b.params.find("Multiplication");
            cb.matrixMul = (mIt != b.params.end() && mIt->second.find("Matrix") != std::string::npos);
            maxGainNorm = std::max(maxGainNorm, cb.gainMat.normInf());
            if (cb.matrixMul) cb.outDim = cb.gainMat.rows;
        } else if (b.blockType == "Sum") {
            const auto it = b.params.find("Inputs");
            cb.sumSigns = parseSumSigns(it != b.params.end() ? it->second : "|++");
        } else if (b.blockType == "Step") {
            double v = 0.0;
            if (auto it = b.params.find("Time"); it != b.params.end() && parseDoubleStrict(it->second, v)) cb.stepTime = v;
            if (auto it = b.params.find("Before"); it != b.params.end() && parseDoubleStrict(it->second, v)) cb.stepBefore = v;
            if (auto it = b.params.find("After"); it != b.params.end() && parseDoubleStrict(it->second, v)) cb.stepAfter = v;
        } else if (b.blockType == "Reference") {
            double v = 0.0;
            if (auto it = b.params.find("slope"); it != b.params.end() && parseDoubleStrict(it->second, v)) cb.rampSlope = v;
            if (auto it = b.params.find("start"); it != b.params.end() && parseDoubleStrict(it->second, v)) cb.rampStart = v;
            if (auto it = b.params.find("InitialOutput"); it != b.params.end() && parseDoubleStrict(it->second, v))
                cb.rampX0 = v;
            else if (auto old = b.params.find("X0"); old != b.params.end() && parseDoubleStrict(old->second, v))
                cb.rampX0 = v;
        } else if (b.blockType == "Constant") {
            const auto it = b.params.find("Value");
            const auto ev = evalSlxMatrixExpr(it != b.params.end() ? it->second : "1", effective);
            if (!ev.ok) { sim.error = ev.error; return sim; }
            cb.constVal = ev.value;
            cb.outDim = std::max(1, static_cast<int>(cb.constVal.data.size()));
        } else if (b.blockType == "Integrator") {
            const auto it = b.params.find("InitialCondition");
            if (it != b.params.end() && !trim(it->second).empty()) {
                const auto ev = evalSlxMatrixExpr(it->second, effective);
                if (!ev.ok) { sim.error = ev.error; return sim; }
                cb.initCond = ev.value;
                cb.hasExplicitInit = true;
                cb.outDim = std::max(1, static_cast<int>(cb.initCond.data.size()));
            }
        } else if (b.blockType == "TransferFcn") {
            std::vector<double> num = {1.0};
            std::vector<double> den = {1.0, 1.0};
            if (auto it = b.params.find("Numerator"); it != b.params.end()) {
                const auto ev = evalSlxMatrixExpr(it->second, effective);
                if (!ev.ok || ev.value.data.empty() || trim(it->second).empty() ||
                    (ev.value.rows > 1 && ev.value.cols > 1)) {
                    sim.error = "Numerador invalido en TransferFcn '" + b.name + "'";
                    return sim;
                }
                num = ev.value.data;
            }
            if (auto it = b.params.find("Denominator"); it != b.params.end()) {
                const auto ev = evalSlxMatrixExpr(it->second, effective);
                if (!ev.ok || ev.value.data.empty() || trim(it->second).empty() ||
                    (ev.value.rows > 1 && ev.value.cols > 1)) {
                    sim.error = "Denominador invalido en TransferFcn '" + b.name + "'";
                    return sim;
                }
                den = ev.value.data;
            }
            const auto ssExp = lab::control::tfToStateSpace(TransferFunction{num, den, 0.0});
            if (!ssExp) {
                sim.error = "Error en TransferFcn '" + b.name + "': " + ssExp.error();
                return sim;
            }
            cb.tfSs = *ssExp;
            cb.hasTf = true;
            cb.outDim = 1;
            if (cb.tfSs.stateDim() > 0) maxGainNorm = std::max(maxGainNorm, cb.tfSs.A.normInf());
        } else if (b.blockType == "ToWorkspace") {
            const auto it = b.params.find("VariableName");
            cb.toWsName = (it != b.params.end() && !it->second.empty()) ? it->second : b.name;
        } else if (b.blockType == "Saturation") {
            double v = 0.0;
            if (auto it = b.params.find("LowerLimit"); it != b.params.end() && parseDoubleStrict(it->second, v)) cb.satLow = v;
            if (auto it = b.params.find("UpperLimit"); it != b.params.end() && parseDoubleStrict(it->second, v)) cb.satHigh = v;
            if (cb.satLow > cb.satHigh) {
                sim.error = "Limites invertidos en Saturation '" + b.name + "'";
                return sim;
            }
        } else if (b.blockType == "DeadZone") {
            double v = 0.0;
            if (auto it = b.params.find("LowerValue"); it != b.params.end() && parseDoubleStrict(it->second, v)) cb.dzLow = v;
            if (auto it = b.params.find("UpperValue"); it != b.params.end() && parseDoubleStrict(it->second, v)) cb.dzHigh = v;
        } else if (b.blockType == "Switch") {
            double v = 0.0;
            if (auto it = b.params.find("Threshold"); it != b.params.end() && parseDoubleStrict(it->second, v)) cb.swThreshold = v;
        } else if (b.blockType == "Relay") {
            double v = 0.0;
            if (auto it = b.params.find("OnSwitchValue"); it != b.params.end() && parseDoubleStrict(it->second, v)) cb.relayOnIn = v;
            if (auto it = b.params.find("OffSwitchValue"); it != b.params.end() && parseDoubleStrict(it->second, v)) cb.relayOffIn = v;
            if (auto it = b.params.find("OnOutputValue"); it != b.params.end() && parseDoubleStrict(it->second, v)) cb.relayOnOut = v;
            if (auto it = b.params.find("OffOutputValue"); it != b.params.end() && parseDoubleStrict(it->second, v)) cb.relayOffOut = v;
        } else if (b.blockType == "Product") {
            if (auto it = b.params.find("Inputs"); it != b.params.end() && !it->second.empty()) {
                cb.prodOps = it->second;
            }
        }
    }

    // Registrar líneas
    for (const auto& ln : model.flatLines) {
        const auto sIt = idToIdx.find(ln.srcBlock);
        const auto dIt = idToIdx.find(ln.dstBlock);
        if (sIt == idToIdx.end() || dIt == idToIdx.end() || ln.srcPort < 1 || ln.dstPort < 1 ||
            !blocks[static_cast<std::size_t>(dIt->second)].inDrivers.emplace(ln.dstPort, sIt->second).second) {
            sim.status = "invalid_connectivity";
            sim.error = "Extremo invalido o varios origenes en " + ln.dstBlock + "#in:" + std::to_string(ln.dstPort);
            return sim;
        }
        if (ln.srcPort != 1) {
            sim.status = "unsupported_source_port";
            sim.error = "El simulador local no distingue multiples salidas de " + ln.srcBlock;
            return sim;
        }
    }

    // Propagación de dimensiones en punto fijo (para Inferir estado de Integrator / Sum / Mux)
    for (int pass = 0; pass < 12; ++pass) {
        bool changed = false;
        for (auto& cb : blocks) {
            int inferred = cb.outDim;
            if (cb.type == "Gain" && cb.matrixMul) {
                inferred = cb.gainMat.rows;
                // Si el driver es un Integrator sin dimensión conocida, propagar gainMat.cols hacia atrás
                if (auto it = cb.inDrivers.find(1); it != cb.inDrivers.end()) {
                    auto& drv = blocks[static_cast<std::size_t>(it->second)];
                    if (drv.type == "Integrator" && drv.outDim < cb.gainMat.cols) {
                        drv.outDim = cb.gainMat.cols;
                        changed = true;
                    }
                }
            } else if (cb.type == "Sum" || cb.type == "Integrator" || cb.type == "Gain") {
                for (const auto& [_, srcIdx] : cb.inDrivers) {
                    inferred = std::max(inferred, blocks[static_cast<std::size_t>(srcIdx)].outDim);
                }
            } else if (cb.type == "Mux") {
                int total = 0;
                for (const auto& [_, srcIdx] : cb.inDrivers) {
                    total += blocks[static_cast<std::size_t>(srcIdx)].outDim;
                }
                if (total > 0) inferred = total;
            }
            if (inferred != cb.outDim) {
                cb.outDim = inferred;
                changed = true;
            }
        }
        if (!changed) break;
    }

    // Asignar offsets en vector de estado global
    int totalStates = 0;
    std::vector<double> x0;
    for (auto& cb : blocks) {
        if (cb.type == "Integrator") {
            cb.stateOffset = totalStates;
            cb.stateDim = std::max(1, cb.outDim);
            totalStates += cb.stateDim;
            for (int k = 0; k < cb.stateDim; ++k) {
                double ic = 0.0;
                if (cb.hasExplicitInit && !cb.initCond.data.empty()) {
                    ic = (k < static_cast<int>(cb.initCond.data.size()))
                             ? cb.initCond.data[static_cast<std::size_t>(k)]
                             : cb.initCond.data[0];
                }
                x0.push_back(ic);
            }
        } else if (cb.type == "TransferFcn" && cb.hasTf) {
            cb.stateOffset = totalStates;
            cb.stateDim = cb.tfSs.stateDim();
            totalStates += cb.stateDim;
            for (int k = 0; k < cb.stateDim; ++k) x0.push_back(0.0);
        }
    }

    // Ordenamiento topológico de bloques algebraicos (Integrator y TransferFcn estrictamente propio rompen ciclos)
    auto breaksLoop = [](const CompiledBlock& cb) {
        if (cb.type == "Integrator") return true;
        if (cb.type == "TransferFcn" && cb.hasTf && std::abs(cb.tfSs.D.at(0, 0)) < 1e-12) return true;
        return false;
    };

    std::vector<int> indeg(static_cast<std::size_t>(nb), 0);
    std::vector<std::vector<int>> adj(static_cast<std::size_t>(nb));
    for (int i = 0; i < nb; ++i) {
        const auto& cb = blocks[static_cast<std::size_t>(i)];
        if (breaksLoop(cb)) continue;
        std::set<int> uniqueDeps;
        for (const auto& [_, srcIdx] : cb.inDrivers) {
            if (!breaksLoop(blocks[static_cast<std::size_t>(srcIdx)])) {
                uniqueDeps.insert(srcIdx);
            }
        }
        for (int dep : uniqueDeps) {
            adj[static_cast<std::size_t>(dep)].push_back(i);
            ++indeg[static_cast<std::size_t>(i)];
        }
    }

    std::queue<int> q;
    for (int i = 0; i < nb; ++i) {
        if (!breaksLoop(blocks[static_cast<std::size_t>(i)]) && indeg[static_cast<std::size_t>(i)] == 0) {
            q.push(i);
        }
    }
    std::vector<int> evalOrder;
    evalOrder.reserve(static_cast<std::size_t>(nb));
    while (!q.empty()) {
        const int u = q.front();
        q.pop();
        evalOrder.push_back(u);
        for (int v : adj[static_cast<std::size_t>(u)]) {
            if (--indeg[static_cast<std::size_t>(v)] == 0) q.push(v);
        }
    }
    // Un ciclo sin estado exige resolver ecuaciones simultáneas. Añadir los
    // bloques al final usaría salidas de otra etapa de RK4 como retardos falsos.
    for (int i = 0; i < nb; ++i) {
        if (!breaksLoop(blocks[static_cast<std::size_t>(i)]) && indeg[static_cast<std::size_t>(i)] > 0) {
            sim.status = "algebraic_loop";
            sim.error = "Grafo algebraico no ordenable en " + blocks[static_cast<std::size_t>(i)].name;
            return sim;
        }
    }

    // Evaluador de salidas de todos los bloques dado (t, X)
    std::vector<std::vector<double>> blockOut(static_cast<std::size_t>(nb));
    auto evaluateGraph = [&](double t, const std::vector<double>& X) {
        // 1. Salidas de bloques con estado (sin feedthrough directo)
        for (int i = 0; i < nb; ++i) {
            const auto& cb = blocks[static_cast<std::size_t>(i)];
            if (cb.type == "Integrator") {
                blockOut[static_cast<std::size_t>(i)].assign(
                    X.begin() + cb.stateOffset,
                    X.begin() + cb.stateOffset + cb.stateDim);
            } else if (cb.type == "TransferFcn" && cb.hasTf && std::abs(cb.tfSs.D.at(0, 0)) < 1e-12) {
                double y = 0.0;
                for (int k = 0; k < cb.stateDim; ++k) {
                    y += cb.tfSs.C.at(0, k) * X[static_cast<std::size_t>(cb.stateOffset + k)];
                }
                blockOut[static_cast<std::size_t>(i)] = {y};
            }
        }

        // 2. Bloques algebraicos en orden topológico
        for (int idx : evalOrder) {
            const auto& cb = blocks[static_cast<std::size_t>(idx)];
            auto& out = blockOut[static_cast<std::size_t>(idx)];

            if (cb.type == "Step") {
                out = {(t >= cb.stepTime) ? cb.stepAfter : cb.stepBefore};
            } else if (cb.type == "Clock") {
                out = {t};
            } else if (cb.type == "Reference") {
                const double val = (t >= cb.rampStart) ? (cb.rampX0 + cb.rampSlope * (t - cb.rampStart)) : cb.rampX0;
                out = {val};
            } else if (cb.type == "Constant") {
                out = cb.constVal.data.empty() ? std::vector<double>{0.0} : cb.constVal.data;
            } else if (cb.type == "Gain") {
                std::vector<double> in = {0.0};
                if (auto it = cb.inDrivers.find(1); it != cb.inDrivers.end() && !blockOut[static_cast<std::size_t>(it->second)].empty()) {
                    in = blockOut[static_cast<std::size_t>(it->second)];
                }
                if (cb.matrixMul) {
                    out.assign(static_cast<std::size_t>(cb.gainMat.rows), 0.0);
                    for (int r = 0; r < cb.gainMat.rows; ++r) {
                        double s = 0.0;
                        for (int c = 0; c < cb.gainMat.cols; ++c) {
                            const double uVal = (c < static_cast<int>(in.size())) ? in[static_cast<std::size_t>(c)] : in[0];
                            s += cb.gainMat.at(r, c) * uVal;
                        }
                        out[static_cast<std::size_t>(r)] = s;
                    }
                } else {
                    const double k = cb.gainMat.data.empty() ? 1.0 : cb.gainMat.data[0];
                    out.resize(in.size());
                    for (std::size_t j = 0; j < in.size(); ++j) out[j] = k * in[j];
                }
            } else if (cb.type == "Sum") {
                int dim = 1;
                for (const auto& [_, srcIdx] : cb.inDrivers) {
                    dim = std::max(dim, static_cast<int>(blockOut[static_cast<std::size_t>(srcIdx)].size()));
                }
                out.assign(static_cast<std::size_t>(dim), 0.0);
                for (const auto& [port, srcIdx] : cb.inDrivers) {
                    const double sgn = (port >= 1 && port <= static_cast<int>(cb.sumSigns.size()) &&
                                        cb.sumSigns[static_cast<std::size_t>(port - 1)] == '-')
                                           ? -1.0
                                           : 1.0;
                    const auto& in = blockOut[static_cast<std::size_t>(srcIdx)];
                    for (int j = 0; j < dim; ++j) {
                        const double v = (j < static_cast<int>(in.size())) ? in[static_cast<std::size_t>(j)]
                                                                           : (in.empty() ? 0.0 : in[0]);
                        out[static_cast<std::size_t>(j)] += sgn * v;
                    }
                }
            } else if (cb.type == "Mux") {
                out.clear();
                for (const auto& [_, srcIdx] : cb.inDrivers) {
                    const auto& in = blockOut[static_cast<std::size_t>(srcIdx)];
                    out.insert(out.end(), in.begin(), in.end());
                }
                if (out.empty()) out.push_back(0.0);
            } else if (cb.type == "TransferFcn" && cb.hasTf) {
                double u = 0.0;
                if (auto it = cb.inDrivers.find(1); it != cb.inDrivers.end() && !blockOut[static_cast<std::size_t>(it->second)].empty()) {
                    u = blockOut[static_cast<std::size_t>(it->second)][0];
                }
                double y = cb.tfSs.D.at(0, 0) * u;
                for (int k = 0; k < cb.stateDim; ++k) {
                    y += cb.tfSs.C.at(0, k) * X[static_cast<std::size_t>(cb.stateOffset + k)];
                }
                out = {y};
            } else if (cb.type == "Saturation") {
                std::vector<double> in = {0.0};
                if (auto it = cb.inDrivers.find(1); it != cb.inDrivers.end() && !blockOut[static_cast<std::size_t>(it->second)].empty())
                    in = blockOut[static_cast<std::size_t>(it->second)];
                out.resize(in.size());
                for (std::size_t j = 0; j < in.size(); ++j) out[j] = std::clamp(in[j], cb.satLow, cb.satHigh);
            } else if (cb.type == "DeadZone") {
                std::vector<double> in = {0.0};
                if (auto it = cb.inDrivers.find(1); it != cb.inDrivers.end() && !blockOut[static_cast<std::size_t>(it->second)].empty())
                    in = blockOut[static_cast<std::size_t>(it->second)];
                out.resize(in.size());
                for (std::size_t j = 0; j < in.size(); ++j) {
                    if (in[j] > cb.dzHigh) out[j] = in[j] - cb.dzHigh;
                    else if (in[j] < cb.dzLow) out[j] = in[j] - cb.dzLow;
                    else out[j] = 0.0;
                }
            } else if (cb.type == "Abs") {
                std::vector<double> in = {0.0};
                if (auto it = cb.inDrivers.find(1); it != cb.inDrivers.end() && !blockOut[static_cast<std::size_t>(it->second)].empty())
                    in = blockOut[static_cast<std::size_t>(it->second)];
                out.resize(in.size());
                for (std::size_t j = 0; j < in.size(); ++j) out[j] = std::fabs(in[j]);
            } else if (cb.type == "Product") {
                double prod = 1.0;
                int pi = 0;
                for (const auto& [port, srcIdx] : cb.inDrivers) {
                    const auto& in = blockOut[static_cast<std::size_t>(srcIdx)];
                    const double val = in.empty() ? 0.0 : in[0];
                    const char op = (pi < static_cast<int>(cb.prodOps.size()) && (cb.prodOps[static_cast<std::size_t>(pi)] == '*' || cb.prodOps[static_cast<std::size_t>(pi)] == '/'))
                        ? cb.prodOps[static_cast<std::size_t>(pi)] : '*';
                    if (op == '/') prod /= (std::fabs(val) < 1e-12 ? (val < 0 ? -1e-12 : 1e-12) : val);
                    else prod *= val;
                    ++pi;
                }
                out = {prod};
            } else if (cb.type == "Switch") {
                double cond = 0.0;
                if (auto it = cb.inDrivers.find(2); it != cb.inDrivers.end() && !blockOut[static_cast<std::size_t>(it->second)].empty())
                    cond = blockOut[static_cast<std::size_t>(it->second)][0];
                const int selPort = (cond >= cb.swThreshold) ? 1 : 3;
                if (auto it = cb.inDrivers.find(selPort); it != cb.inDrivers.end() && !blockOut[static_cast<std::size_t>(it->second)].empty())
                    out = blockOut[static_cast<std::size_t>(it->second)];
                else out = {0.0};
            } else if (cb.type == "Relay") {
                double u = 0.0;
                if (auto it = cb.inDrivers.find(1); it != cb.inDrivers.end() && !blockOut[static_cast<std::size_t>(it->second)].empty())
                    u = blockOut[static_cast<std::size_t>(it->second)][0];
                const double mid = 0.5 * (cb.relayOnIn + cb.relayOffIn);
                out = {(u >= mid) ? cb.relayOnOut : cb.relayOffOut};
            } else if (cb.type == "Scope" || cb.type == "ToWorkspace") {
                if (auto it = cb.inDrivers.find(1); it != cb.inDrivers.end()) {
                    out = blockOut[static_cast<std::size_t>(it->second)];
                }
            }
        }
    };

    auto computeDerivatives = [&](double t, const std::vector<double>& X) {
        evaluateGraph(t, X);
        std::vector<double> dX(static_cast<std::size_t>(totalStates), 0.0);
        for (const auto& cb : blocks) {
            if (cb.type == "Integrator" && cb.stateDim > 0) {
                std::vector<double> in(static_cast<std::size_t>(cb.stateDim), 0.0);
                if (auto it = cb.inDrivers.find(1); it != cb.inDrivers.end()) {
                    const auto& drv = blockOut[static_cast<std::size_t>(it->second)];
                    for (int k = 0; k < cb.stateDim; ++k) {
                        in[static_cast<std::size_t>(k)] = (k < static_cast<int>(drv.size()))
                                                              ? drv[static_cast<std::size_t>(k)]
                                                              : (drv.empty() ? 0.0 : drv[0]);
                    }
                }
                for (int k = 0; k < cb.stateDim; ++k) dX[static_cast<std::size_t>(cb.stateOffset + k)] = in[static_cast<std::size_t>(k)];
            } else if (cb.type == "TransferFcn" && cb.hasTf && cb.stateDim > 0) {
                double u = 0.0;
                if (auto it = cb.inDrivers.find(1); it != cb.inDrivers.end() && !blockOut[static_cast<std::size_t>(it->second)].empty()) {
                    u = blockOut[static_cast<std::size_t>(it->second)][0];
                }
                for (int r = 0; r < cb.stateDim; ++r) {
                    double s = cb.tfSs.B.at(r, 0) * u;
                    for (int c = 0; c < cb.stateDim; ++c) {
                        s += cb.tfSs.A.at(r, c) * X[static_cast<std::size_t>(cb.stateOffset + c)];
                    }
                    dX[static_cast<std::size_t>(cb.stateOffset + r)] = s;
                }
            }
        }
        return dX;
    };

    // Estimar escala espectral segura (raíz cúbica para ganancias altas de 3er orden como L=[353;20490;750000])
    const double spectralEst = std::max({20.0, std::pow(maxGainNorm, 1.0 / 3.0) * 6.0, std::min(maxGainNorm, 400.0)});
    const int subSteps = static_cast<int>(std::clamp(std::ceil(spectralEst * std::min(dt, stopTime) / 0.15), 4.0, 80.0));

    sim.stopTime = stopTime;
    sim.dt = dt;
    sim.time.reserve(grid->size());

    // Seleccionar bloques de observación (ToWorkspace + Scope)
    std::vector<int> sinks;
    for (int i = 0; i < nb; ++i) {
        if (blocks[static_cast<std::size_t>(i)].type == "ToWorkspace" ||
            blocks[static_cast<std::size_t>(i)].type == "Scope") {
            sinks.push_back(i);
        }
    }

    // Recopilar instantes de discontinuidad (Step / Reference) para partir subpasos RK4 exactamente en el evento
    std::vector<double> eventTimes;
    for (const auto& cb : blocks) {
        if (cb.type == "Step") eventTimes.push_back(cb.stepTime);
        else if (cb.type == "Reference") eventTimes.push_back(cb.rampStart);
    }
    std::sort(eventTimes.begin(), eventTimes.end());
    eventTimes.erase(std::unique(eventTimes.begin(), eventTimes.end()), eventTimes.end());

    auto rk4Segment = [&](double tA, double tB, std::vector<double>& state) {
        const double segLen = tB - tA;
        if (segLen <= 0.0) return;
        const int nSeg = std::max(1, static_cast<int>(std::ceil(subSteps * (segLen / std::min(dt, stopTime)))));
        const double hs = segLen / static_cast<double>(nSeg);
        std::vector<double> tmp(static_cast<std::size_t>(totalStates));
        for (int sub = 0; sub < nSeg; ++sub) {
            const double ts = tA + sub * hs;
            const auto k1 = computeDerivatives(ts, state);
            for (int j = 0; j < totalStates; ++j) tmp[static_cast<std::size_t>(j)] = state[static_cast<std::size_t>(j)] + 0.5 * hs * k1[static_cast<std::size_t>(j)];
            const auto k2 = computeDerivatives(ts + 0.5 * hs, tmp);
            for (int j = 0; j < totalStates; ++j) tmp[static_cast<std::size_t>(j)] = state[static_cast<std::size_t>(j)] + 0.5 * hs * k2[static_cast<std::size_t>(j)];
            const auto k3 = computeDerivatives(ts + 0.5 * hs, tmp);
            for (int j = 0; j < totalStates; ++j) tmp[static_cast<std::size_t>(j)] = state[static_cast<std::size_t>(j)] + hs * k3[static_cast<std::size_t>(j)];
            // El evento en tB cambia la salida en tB, no el área acumulada antes.
            const double right = sub + 1 == nSeg ? tB : ts + hs;
            const auto k4 = computeDerivatives(std::nextafter(right, ts), tmp);
            for (int j = 0; j < totalStates; ++j) {
                state[static_cast<std::size_t>(j)] += (hs / 6.0) * (k1[static_cast<std::size_t>(j)] +
                                                                    2.0 * k2[static_cast<std::size_t>(j)] +
                                                                    2.0 * k3[static_cast<std::size_t>(j)] +
                                                                    k4[static_cast<std::size_t>(j)]);
            }
        }
    };

    auto captureValues = [&](const std::string& key, const std::vector<double>& vals,
                             bool keepScalarAlias, bool& diverged) {
        const auto record = [&](const std::string& label, double value) {
            if (!std::isfinite(value) || std::abs(value) > 1e12) diverged = true;
            sim.signals[label].push_back(value);
        };
        if (keepScalarAlias || vals.size()==1) record(key, vals.empty() ? 0.0 : vals.front());
        if (vals.size()>1) {
            for (std::size_t c=0;c<vals.size();++c) record(key+"["+std::to_string(c)+"]",vals[c]);
        }
    };
    std::vector<double> X = x0;
    bool divergedAny = false;
    for (std::size_t step = 0; step < grid->size(); ++step) {
        const double tk = (*grid)[step];
        evaluateGraph(tk, X);
        sim.time.push_back(tk);

        bool diverged = !std::all_of(X.begin(), X.end(), [](double value) { return std::isfinite(value); });
        for (int sIdx : sinks) {
            const auto& cb = blocks[static_cast<std::size_t>(sIdx)];
            const std::string key = (cb.type == "ToWorkspace" && !cb.toWsName.empty()) ? cb.toWsName : cb.name;
            const auto& vals = blockOut[static_cast<std::size_t>(sIdx)];
            captureValues(key, vals, true, diverged);
            if (cb.type=="Scope") {
                std::size_t budget=64; // avoid unbounded additional scope channels
                for (const auto& [port, driver] : cb.inDrivers) {
                    if (port<=1) continue;
                    const auto& extra=blockOut[static_cast<std::size_t>(driver)];
                    if (extra.empty() || extra.size()>budget) {
                        if (step==0) sim.warnings.push_back("Puerto Scope omitido por limite de canales: "+cb.name);
                        continue;
                    }
                    budget-=extra.size();
                    captureValues(key+":p"+std::to_string(port), extra, false, diverged);
                }
            }
        }
        if (diverged) {
            sim.warnings.push_back("Divergencia numerica detectada en t=" + std::to_string(tk));
            divergedAny=true;
            break;
        }
        if (step + 1 == grid->size()) break;

        const double tNext = (*grid)[step + 1];
        double segStart = tk;
        for (double tEv : eventTimes) {
            if (tEv > segStart && tEv < tNext) {
                rk4Segment(segStart, tEv, X);
                segStart = tEv;
            }
        }
        rk4Segment(segStart, tNext, X);
    }

    // Elegir señal primaria (preferir ToWorkspace distinto de "t", luego Scope)
    if (sim.signals.contains("y_12_4")) {
        sim.primarySignalName = "y_12_4";
    } else {
        for (int sIdx : sinks) {
            const auto& cb = blocks[static_cast<std::size_t>(sIdx)];
            if (cb.type == "ToWorkspace" && cb.toWsName != "t" && sim.signals.contains(cb.toWsName)) {
                sim.primarySignalName = cb.toWsName;
                break;
            }
        }
        if (sim.primarySignalName.empty()) {
            for (int sIdx : sinks) {
                const auto& cb = blocks[static_cast<std::size_t>(sIdx)];
                if (cb.type == "Scope" && sim.signals.contains(cb.name)) {
                    sim.primarySignalName = cb.name;
                    break;
                }
            }
        }
    }

    if (divergedAny) {
        sim.status="numeric_divergence";
        sim.error="Integracion numerica divergente; no se certifica la traza";
        return sim;
    }
    for (const auto& [key, values] : sim.signals) {
        if (values.size() != sim.time.size()) {
            sim.status = "invalid_trace";
            sim.error = "Nombre de canal duplicado o traza incompleta: " + key;
            return sim;
        }
    }
    if (!sim.primarySignalName.empty()) {
        const auto& y = sim.signals.at(sim.primarySignalName);
        sim.stepInfo = lab::control::computeStepInfo(sim.time, y, y.empty() ? 1.0 : y.back());
    }

    sim.ok = true;
    sim.status = "simulated";
    return sim;
}

bool parseSlxMatrixLiteral(const std::string& expr,
                           lab::control::Matrix& out,
                           std::string* err) {
    WorkspaceMap empty;
    const auto ev = evalSlxMatrixExpr(expr, empty);
    if (!ev.ok) {
        if (err) *err = ev.error;
        return false;
    }
    out = ev.value;
    return true;
}

std::string slxModelToJson(const SlxModel& model) {
    std::ostringstream oss;
    oss << "{\"ok\":" << (model.ok ? "true" : "false")
        << ",\"status\":\"" << jsonEscape(model.status) << "\""
        << ",\"error\":\"" << jsonEscape(model.error) << "\""
        << ",\"sourcePath\":\"" << jsonEscape(model.sourcePath) << "\""
        << ",\"sha256\":\"" << jsonEscape(model.sha256) << "\""
        << ",\"workspaceSource\":\"" << jsonEscape(model.workspaceSource) << "\""
        << ",\"embeddedWorkspaceVariableCount\":" << model.embeddedWorkspace.size()
        << ",\"stopTime\":" << std::setprecision(8) << model.stopTime
        << ",\"packageEntryCount\":" << model.packageEntries.size()
        << ",\"relationshipCount\":" << model.relationships.size()
        << ",\"jsonMetadataCount\":" << model.jsonMetadataFiles.size()
        << ",\"hasThumbnailPng\":" << (model.hasThumbnailPng ? "true" : "false")
        << ",\"systemCount\":" << model.systemFiles.size()
        << ",\"rawBlockCount\":" << model.rawBlocks.size()
        << ",\"flatBlockCount\":" << model.flatBlocks.size()
        << ",\"flatLineCount\":" << model.flatLines.size()
        << ",\"missingVariables\":[";
    for (std::size_t i = 0; i < model.missingVariables.size(); ++i) {
        if (i > 0) oss << ',';
        oss << "\"" << jsonEscape(model.missingVariables[i]) << "\"";
    }
    oss << "],\"blocks\":[";
    for (std::size_t i = 0; i < model.flatBlocks.size(); ++i) {
        if (i > 0) oss << ',';
        const auto& b = model.flatBlocks[i];
        oss << "{\"id\":\"" << jsonEscape(b.scopedId) << "\""
            << ",\"type\":\"" << jsonEscape(b.blockType) << "\""
            << ",\"name\":\"" << jsonEscape(b.name) << "\"}";
    }
    oss << "]}";
    return oss.str();
}

std::string slxSimulationToJson(const SlxSimulationResult& sim) {
    std::ostringstream oss;
    oss << "{\"ok\":" << (sim.ok ? "true" : "false")
        << ",\"status\":\"" << jsonEscape(sim.status) << "\""
        << ",\"error\":\"" << jsonEscape(sim.error) << "\""
        << ",\"workspaceSource\":\"" << jsonEscape(sim.workspaceSource) << "\""
        << ",\"stopTime\":" << std::setprecision(std::numeric_limits<double>::max_digits10) << sim.stopTime
        << ",\"dt\":" << sim.dt
        << ",\"primarySignalName\":\"" << jsonEscape(sim.primarySignalName) << "\""
        << ",\"sampleCount\":" << sim.time.size()
        << ",\"stepInfo\":" << lab::control::stepInfoToJson(sim.stepInfo)
        << ",\"time\":[";
    for (std::size_t i = 0; i < sim.time.size(); ++i) {
        if (i > 0) oss << ',';
        oss << sim.time[i];
    }
    oss << "],\"primarySignal\":[";
    if (!sim.primarySignalName.empty() && sim.signals.contains(sim.primarySignalName)) {
        const auto& y = sim.signals.at(sim.primarySignalName);
        for (std::size_t i = 0; i < y.size(); ++i) {
            if (i > 0) oss << ',';
            if (std::isfinite(y[i])) oss << y[i]; else oss << "null";
        }
    }
    oss << "],\"signalNames\":[";
    bool first = true;
    for (const auto& [k, _] : sim.signals) {
        if (!first) oss << ',';
        first = false;
        oss << "\"" << jsonEscape(k) << "\"";
    }
    oss << "],\"signals\":{";
    bool firstSeries=true;
    for (const auto& [name,values] : sim.signals) {
        if (!firstSeries) oss << ',';
        firstSeries=false;
        oss << '"' << jsonEscape(name) << "\":[";
        for (std::size_t i=0;i<values.size();++i) {
            if (i) oss << ',';
            if (std::isfinite(values[i])) oss << values[i]; else oss << "null";
        }
        oss << ']';
    }
    oss << "},\"warnings\":[";
    for (std::size_t i=0;i<sim.warnings.size();++i) {
        if (i) oss << ',';
        oss << '"' << jsonEscape(sim.warnings[i]) << '"';
    }
    oss << "],\"missingVariables\":[";
    for (std::size_t i = 0; i < sim.missingVariables.size(); ++i) {
        if (i > 0) oss << ',';
        oss << "\"" << jsonEscape(sim.missingVariables[i]) << "\"";
    }
    oss << "]}";
    return oss.str();
}

SlxModel parseMdlText(const std::string& mdlText, const std::string& label, const WorkspaceMap& workspaceVars) {
    SlxModel model;
    model.sourcePath = label;
    model.sha256 = lab::curriculum::Sha256::hashBytes(
        std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>(mdlText.data()), mdlText.size()));
    if (mdlText.find("Model") == std::string::npos || mdlText.find("System") == std::string::npos) {
        model.error = "Texto .mdl invalido: falta bloque Model/System";
        model.status = "error";
        return model;
    }

    // Simple recursive brace-tree parser for legacy Simulink .mdl ASCII format
    struct MdlNode {
        std::string kind;
        std::map<std::string, std::string> kv;
        std::vector<MdlNode> children;
    };
    auto stripQuotes = [](std::string s) {
        s = trim(s);
        if (s.size() >= 2 && s.front() == '"' && s.back() == '"') s = s.substr(1, s.size() - 2);
        return s;
    };

    MdlNode root{"ROOT", {}, {}};
    std::vector<MdlNode*> stack = {&root};
    std::istringstream iss(mdlText);
    std::string rawLine;
    while (std::getline(iss, rawLine)) {
        const std::string line = trim(rawLine);
        if (line.empty() || line[0] == '#') continue;
        if (line == "}") {
            if (stack.size() > 1) stack.pop_back();
            continue;
        }
        if (line.back() == '{') {
            const std::string kind = trim(line.substr(0, line.size() - 1));
            stack.back()->children.push_back(MdlNode{kind, {}, {}});
            stack.push_back(&stack.back()->children.back());
            continue;
        }
        std::size_t sp = 0;
        while (sp < line.size() && !std::isspace(static_cast<unsigned char>(line[sp]))) ++sp;
        if (sp < line.size()) {
            const std::string key = line.substr(0, sp);
            const std::string val = stripQuotes(line.substr(sp + 1));
            stack.back()->kv[key] = val;
        }
    }

    const MdlNode* mdlNode = nullptr;
    for (const auto& ch : root.children) {
        if (ch.kind == "Model") { mdlNode = &ch; break; }
    }
    if (!mdlNode) {
        model.error = "No se encontro nodo Model en .mdl";
        model.status = "error";
        return model;
    }
    double stopT = 10.0;
    if (auto it = mdlNode->kv.find("StopTime"); it != mdlNode->kv.end() && parseDoubleStrict(it->second, stopT) && stopT > 0.0) {
        model.stopTime = stopT;
    }
    for (const auto& ch : mdlNode->children) {
        if (ch.kind == "Array" || ch.kind == "ConfigurationSet") {
            for (const auto& sub : ch.children) {
                if (auto it = sub.kv.find("StopTime"); it != sub.kv.end() && parseDoubleStrict(it->second, stopT) && stopT > 0.0)
                    model.stopTime = stopT;
            }
        }
    }

    int nextSid = 1;
    std::function<void(const MdlNode&, const std::string&)> visitSystem =
        [&](const MdlNode& sysNode, const std::string& sysName) {
            std::map<std::string, std::string> nameToScoped;
            for (const auto& ch : sysNode.children) {
                if (ch.kind != "Block") continue;
                SlxBlock blk;
                blk.sid = std::to_string(nextSid++);
                blk.systemName = sysName;
                blk.scopedId = sysName + "/" + blk.sid;
                blk.blockType = ch.kv.contains("BlockType") ? ch.kv.at("BlockType") : "";
                blk.name = ch.kv.contains("Name") ? ch.kv.at("Name") : ("Block_" + blk.sid);
                blk.params = ch.kv;
                nameToScoped[blk.name] = blk.scopedId;
                model.rawBlocks.push_back(blk);
                if (blk.blockType == "SubSystem") {
                    for (const auto& sub : ch.children) {
                        if (sub.kind == "System") visitSystem(sub, sysName + "/" + blk.name);
                    }
                } else {
                    model.flatBlocks.push_back(std::move(blk));
                }
            }
            std::function<void(const MdlNode&, const std::string&, int)> visitLine =
                [&](const MdlNode& lnNode, const std::string& srcBlk, int srcPort) {
                    const std::string curSrc = lnNode.kv.contains("SrcBlock") ? lnNode.kv.at("SrcBlock") : srcBlk;
                    int curSrcPort = srcPort;
                    if (auto it = lnNode.kv.find("SrcPort"); it != lnNode.kv.end()) curSrcPort = std::max(1, std::atoi(it->second.c_str()));
                    if (auto dstIt = lnNode.kv.find("DstBlock"); dstIt != lnNode.kv.end()) {
                        int dstPort = 1;
                        if (auto dp = lnNode.kv.find("DstPort"); dp != lnNode.kv.end()) dstPort = std::max(1, std::atoi(dp->second.c_str()));
                        if (nameToScoped.contains(curSrc) && nameToScoped.contains(dstIt->second)) {
                            model.flatLines.push_back({sysName, nameToScoped.at(curSrc), curSrcPort, nameToScoped.at(dstIt->second), dstPort});
                        }
                    }
                    for (const auto& br : lnNode.children) {
                        if (br.kind == "Branch") visitLine(br, curSrc, curSrcPort);
                    }
                };
            for (const auto& ch : sysNode.children) {
                if (ch.kind == "Line") visitLine(ch, {}, 1);
            }
        };

    for (const auto& ch : mdlNode->children) {
        if (ch.kind == "System") visitSystem(ch, "root");
    }
    if (model.flatBlocks.empty()) {
        model.error = "Modelo .mdl sin bloques simulables";
        model.status = "error";
        return model;
    }
    model.systemFiles.push_back("mdl_root");
    collectMissingVars(model, workspaceVars, model.missingVariables);
    model.workspaceSource = workspaceVars.empty() ? "none" : "external_override";
    model.status = model.missingVariables.empty() ? "ready" : "missing_workspace_variables";
    model.ok = true;
    return model;
}

SlxModel parseMdlFile(const std::filesystem::path& path, const WorkspaceMap& workspaceVars) {
    SlxModel model;
    model.sourcePath = path.string();
    std::ifstream f(path, std::ios::binary);
    if (!f) {
        model.error = "No se pudo abrir archivo .mdl";
        model.status = "error";
        return model;
    }
    std::ostringstream ss;
    ss << f.rdbuf();
    return parseMdlText(ss.str(), model.sourcePath, workspaceVars);
}

} // namespace lab::importers
