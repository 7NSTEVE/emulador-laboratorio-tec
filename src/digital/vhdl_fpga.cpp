#include "digital/vhdl_fpga.h"

#include "curriculum/json_text.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <set>
#include <sstream>

namespace lab::digital {
namespace {

std::string toLowerCopy(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string trimCopy(const std::string& s) {
    std::size_t a = 0;
    while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    std::size_t b = s.size();
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

bool isIdentChar(char c) {
    return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_';
}

std::size_t findKeyword(const std::string& s, const std::string& kw, std::size_t from = 0) {
    if (kw.empty()) return std::string::npos;
    std::size_t pos = from;
    while (pos < s.size()) {
        pos = s.find(kw, pos);
        if (pos == std::string::npos) return std::string::npos;
        const bool leftOk = (pos == 0) || !isIdentChar(s[pos - 1]);
        const bool rightOk = (pos + kw.size() >= s.size()) || !isIdentChar(s[pos + kw.size()]);
        if (leftOk && rightOk) return pos;
        pos += 1;
    }
    return std::string::npos;
}

std::string nextWordAfter(const std::string& s, std::size_t pos, std::size_t* wordEndOut = nullptr) {
    std::size_t i = pos;
    while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) ++i;
    const std::size_t start = i;
    while (i < s.size() && isIdentChar(s[i])) ++i;
    if (wordEndOut) *wordEndOut = i;
    return s.substr(start, i - start);
}

std::size_t findEndPair(const std::string& s, const std::string& secondKw, std::size_t from = 0, std::size_t* pairEndOut = nullptr) {
    std::size_t scan = from;
    while (scan < s.size()) {
        const auto ep = findKeyword(s, "end", scan);
        if (ep == std::string::npos) return std::string::npos;
        std::size_t wEnd = ep + 3;
        const std::string w = nextWordAfter(s, ep + 3, &wEnd);
        if (w == secondKw) {
            if (pairEndOut) *pairEndOut = wEnd;
            return ep;
        }
        scan = ep + 3;
    }
    return std::string::npos;
}

bool safeIntInRange(double v, std::int64_t lo, std::int64_t hi, std::int64_t& out) {
    if (!std::isfinite(v)) return false;
    if (v < static_cast<double>(lo) - 0.5 || v > static_cast<double>(hi) + 0.5) return false;
    const std::int64_t r = static_cast<std::int64_t>(std::llround(v));
    if (r < lo || r > hi) return false;
    out = r;
    return true;
}

// IEEE 1164 4-state logic operators
Logic stdNot(Logic a) {
    if (a == Logic::Zero) return Logic::One;
    if (a == Logic::One) return Logic::Zero;
    return Logic::X;
}
Logic stdAnd(Logic a, Logic b) {
    if (a == Logic::Zero || b == Logic::Zero) return Logic::Zero;
    if (a == Logic::One && b == Logic::One) return Logic::One;
    return Logic::X;
}
Logic stdOr(Logic a, Logic b) {
    if (a == Logic::One || b == Logic::One) return Logic::One;
    if (a == Logic::Zero && b == Logic::Zero) return Logic::Zero;
    return Logic::X;
}
Logic stdXor(Logic a, Logic b) {
    if ((a == Logic::Zero || a == Logic::One) && (b == Logic::Zero || b == Logic::One)) {
        return (a != b) ? Logic::One : Logic::Zero;
    }
    return Logic::X;
}

// Recursive-descent parser for VHDL std_logic boolean expressions + when..else
struct VhdlExprParser {
    std::vector<std::string> toks;
    std::size_t pos = 0;
    const std::map<std::string, Logic>& env;
    std::string error;

    std::string peek() const { return pos < toks.size() ? toks[pos] : ""; }
    std::string next() { return pos < toks.size() ? toks[pos++] : ""; }

    Logic parseFull() {
        Logic v = parseCond();
        if (error.empty() && pos < toks.size()) {
            error = "Token inesperado en expresion VHDL: " + toks[pos];
            return Logic::X;
        }
        return v;
    }

    Logic parseCond() {
        Logic v = parseOr();
        if (!error.empty()) return Logic::X;
        if (peek() == "when") {
            next();
            Logic cond = parseOr();
            if (!error.empty()) return Logic::X;
            if (next() != "else") { error = "Se esperaba 'else' en expresion VHDL when..else"; return Logic::X; }
            Logic alt = parseCond();
            if (!error.empty()) return Logic::X;
            if (cond == Logic::One) return v;
            if (cond == Logic::Zero) return alt;
            return (v == alt) ? v : Logic::X;
        }
        return v;
    }

    Logic parseOr() {
        Logic lhs = parseXor();
        while (error.empty() && (peek() == "or" || peek() == "nor")) {
            const std::string op = next();
            Logic rhs = parseXor();
            lhs = stdOr(lhs, rhs);
            if (op == "nor") lhs = stdNot(lhs);
        }
        return lhs;
    }

    Logic parseXor() {
        Logic lhs = parseAnd();
        while (error.empty() && (peek() == "xor" || peek() == "xnor")) {
            const std::string op = next();
            Logic rhs = parseAnd();
            lhs = stdXor(lhs, rhs);
            if (op == "xnor") lhs = stdNot(lhs);
        }
        return lhs;
    }

    Logic parseAnd() {
        Logic lhs = parseCmp();
        while (error.empty() && (peek() == "and" || peek() == "nand")) {
            const std::string op = next();
            Logic rhs = parseCmp();
            lhs = stdAnd(lhs, rhs);
            if (op == "nand") lhs = stdNot(lhs);
        }
        return lhs;
    }

    Logic parseCmp() {
        Logic lhs = parseUnary();
        if (error.empty() && (peek() == "=" || peek() == "/=")) {
            const std::string op = next();
            Logic rhs = parseUnary();
            if (!error.empty()) return Logic::X;
            const bool known = (lhs == Logic::Zero || lhs == Logic::One) && (rhs == Logic::Zero || rhs == Logic::One);
            if (!known) return Logic::X;
            const bool eq = (lhs == rhs);
            return (op == "=") ? (eq ? Logic::One : Logic::Zero) : (eq ? Logic::Zero : Logic::One);
        }
        return lhs;
    }

    Logic parseUnary() {
        if (peek() == "not") {
            next();
            return stdNot(parseUnary());
        }
        if (peek() == "(") {
            next();
            Logic v = parseCond();
            if (next() != ")") { error = "Parentesis sin cerrar en expresion VHDL"; return Logic::X; }
            return v;
        }
        const std::string t = next();
        if (t.empty()) { error = "Expresion VHDL incompleta"; return Logic::X; }
        if (t == "'0'") return Logic::Zero;
        if (t == "'1'") return Logic::One;
        if (t == "'x'" || t == "'u'") return Logic::X;
        if (t == "'z'") return Logic::Z;
        auto it = env.find(t);
        if (it == env.end()) {
            error = "Senal VHDL no declarada: " + t;
            return Logic::X;
        }
        return it->second;
    }
};

std::vector<std::string> tokenizeVhdlExpr(const std::string& expr) {
    std::vector<std::string> out;
    std::size_t i = 0;
    while (i < expr.size()) {
        if (std::isspace(static_cast<unsigned char>(expr[i]))) { ++i; continue; }
        if (expr[i] == '\'' && i + 2 < expr.size() && expr[i + 2] == '\'') {
            std::string lit = "'";
            lit.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(expr[i + 1]))));
            lit.push_back('\'');
            out.push_back(lit);
            i += 3;
            continue;
        }
        if (expr[i] == '(' || expr[i] == ')' || expr[i] == '=') {
            out.push_back(std::string(1, expr[i]));
            ++i;
            continue;
        }
        if (expr[i] == '/' && i + 1 < expr.size() && expr[i + 1] == '=') {
            out.push_back("/=");
            i += 2;
            continue;
        }
        if (std::isalnum(static_cast<unsigned char>(expr[i])) || expr[i] == '_') {
            std::size_t j = i;
            while (j < expr.size() && (std::isalnum(static_cast<unsigned char>(expr[j])) || expr[j] == '_')) ++j;
            out.push_back(toLowerCopy(expr.substr(i, j - i)));
            i = j;
            continue;
        }
        out.push_back(std::string(1, expr[i]));
        ++i;
    }
    return out;
}

std::string stripVhdlComments(const std::string& src) {
    std::istringstream iss(src);
    std::ostringstream out;
    std::string line;
    while (std::getline(iss, line)) {
        const auto pos = line.find("--");
        if (pos != std::string::npos) line.erase(pos);
        out << line << '\n';
    }
    return out.str();
}

} // namespace

VhdlSimResult runVhdlSource(const std::string& source,
                            const std::vector<std::map<std::string, Logic>>& stimulusVectors) {
    VhdlSimResult res;
    if (trimCopy(source).empty()) {
        res.error = "Fuente VHDL vacia";
        return res;
    }
    const std::string clean = stripVhdlComments(source);
    const std::string low = toLowerCopy(clean);

    // 1. Parse entity <name> is port ( ... );
    const auto entPos = findKeyword(low, "entity");
    const auto isPos = (entPos != std::string::npos) ? findKeyword(low, "is", entPos + 6) : std::string::npos;
    if (entPos == std::string::npos || isPos == std::string::npos) {
        res.error = "No se encontro declaracion 'entity <nombre> is' en VHDL";
        return res;
    }
    res.entityName = trimCopy(clean.substr(entPos + 6, isPos - (entPos + 6)));

    const auto portKw = findKeyword(low, "port", isPos + 2);
    const auto portOpen = (portKw != std::string::npos) ? low.find('(', portKw + 4) : std::string::npos;
    if (portKw == std::string::npos || portOpen == std::string::npos) {
        res.error = "No se encontro lista 'port (...)' en entidad VHDL";
        return res;
    }
    int depth = 0;
    std::size_t portClose = std::string::npos;
    for (std::size_t i = portOpen; i < low.size(); ++i) {
        if (low[i] == '(') ++depth;
        else if (low[i] == ')') { --depth; if (depth == 0) { portClose = i; break; } }
    }
    if (portClose == std::string::npos) {
        res.error = "Parentesis sin cerrar en lista port VHDL";
        return res;
    }

    std::set<std::string> declaredSignals;
    const std::string portBody = low.substr(portOpen + 1, portClose - portOpen - 1);
    std::istringstream pss(portBody);
    std::string decl;
    while (std::getline(pss, decl, ';')) {
        decl = trimCopy(decl);
        if (decl.empty()) continue;
        const auto colon = decl.find(':');
        if (colon == std::string::npos) {
            res.error = "Declaracion de puerto VHDL invalida: " + decl;
            return res;
        }
        const std::string namesPart = decl.substr(0, colon);
        const std::string dirAndType = trimCopy(decl.substr(colon + 1));
        const bool isOut = (dirAndType.rfind("out", 0) == 0);
        const bool isIn = (dirAndType.rfind("in", 0) == 0 && !isOut);
        if (!isIn && !isOut) {
            res.error = "Direccion de puerto VHDL no soportada (use in/out): " + dirAndType;
            return res;
        }
        std::istringstream nss(namesPart);
        std::string pname;
        while (std::getline(nss, pname, ',')) {
            pname = trimCopy(pname);
            if (pname.empty()) continue;
            declaredSignals.insert(pname);
            if (isIn) res.inputPorts.push_back(pname);
            else res.outputPorts.push_back(pname);
        }
    }

    // 2. Parse architecture <arch> of <entity> is ... begin ... end
    const auto archPos = findKeyword(low, "architecture", portClose + 1);
    const auto ofPos = (archPos != std::string::npos) ? findKeyword(low, "of", archPos + 12) : std::string::npos;
    const auto archIsPos = (ofPos != std::string::npos) ? findKeyword(low, "is", ofPos + 2) : std::string::npos;
    const auto beginPos = (archIsPos != std::string::npos) ? findKeyword(low, "begin", archIsPos + 2) : std::string::npos;
    if (archPos == std::string::npos || ofPos == std::string::npos || archIsPos == std::string::npos || beginPos == std::string::npos) {
        res.error = "No se encontro bloque 'architecture ... of ... is ... begin' en VHDL";
        return res;
    }
    res.archName = trimCopy(clean.substr(archPos + 12, ofPos - (archPos + 12)));
    const std::string declSection = low.substr(archIsPos + 2, beginPos - (archIsPos + 2));
    {
        std::istringstream dss(declSection);
        std::string stmt;
        while (std::getline(dss, stmt, ';')) {
            stmt = trimCopy(stmt);
            if (stmt.rfind("signal ", 0) == 0) {
                const auto colon = stmt.find(':');
                if (colon != std::string::npos) {
                    std::istringstream nss(stmt.substr(7, colon - 7));
                    std::string sname;
                    while (std::getline(nss, sname, ',')) {
                        sname = trimCopy(sname);
                        if (!sname.empty()) declaredSignals.insert(sname);
                    }
                }
            }
        }
    }

    // Find explicit architecture 'end' keyword (strict word boundaries, skipping 'end process' / 'end if')
    std::size_t bodyEnd = std::string::npos;
    for (std::size_t scan = beginPos + 5; scan < low.size(); ) {
        const auto ep = findKeyword(low, "end", scan);
        if (ep == std::string::npos) break;
        const std::string nextW = nextWordAfter(low, ep + 3);
        if (nextW != "process" && nextW != "if") {
            bodyEnd = ep;
            break;
        }
        scan = ep + 3;
    }
    if (bodyEnd == std::string::npos) {
        res.error = "Bloque architecture sin 'end' en VHDL";
        return res;
    }
    const std::string archBody = low.substr(beginPos + 5, bodyEnd - (beginPos + 5));

    struct AssignStmt { std::string lhs; std::string rhs; bool clocked = false; std::string clkName; };
    std::vector<AssignStmt> assigns;

    // Extract optional clocked process(clk) blocks + concurrent assignments
    std::size_t cursor = 0;
    while (cursor < archBody.size()) {
        const auto procPos = findKeyword(archBody, "process", cursor);
        const std::string before = (procPos == std::string::npos)
            ? archBody.substr(cursor)
            : archBody.substr(cursor, procPos - cursor);
        {
            std::istringstream bss(before);
            std::string st;
            while (std::getline(bss, st, ';')) {
                st = trimCopy(st);
                if (st.empty()) continue;
                const auto arrow = st.find("<=");
                if (arrow == std::string::npos) {
                    res.error = "Sentencia concurrente VHDL invalida: " + st;
                    return res;
                }
                const std::string lhs = trimCopy(st.substr(0, arrow));
                const std::string rhs = trimCopy(st.substr(arrow + 2));
                if (!declaredSignals.count(lhs)) {
                    res.error = "Destino VHDL no declarado: " + lhs;
                    return res;
                }
                assigns.push_back({lhs, rhs, false, ""});
            }
        }
        if (procPos == std::string::npos) break;
        std::size_t endProcStop = 0;
        const auto endProc = findEndPair(archBody, "process", procPos + 7, &endProcStop);
        if (endProc == std::string::npos) {
            res.error = "Bloque process sin 'end process' en VHDL";
            return res;
        }
        const std::string pBlock = archBody.substr(procPos, endProc - procPos);
        const auto pBegin = findKeyword(pBlock, "begin");
        if (pBegin == std::string::npos) {
            res.error = "Bloque process sin 'begin' en VHDL";
            return res;
        }
        const auto pOpen = pBlock.find('(');
        const auto pClose = (pOpen != std::string::npos && pOpen < pBegin) ? pBlock.find(')', pOpen) : std::string::npos;
        std::string clkName = "clk";
        if (pOpen != std::string::npos && pClose != std::string::npos && pClose < pBegin) {
            clkName = trimCopy(pBlock.substr(pOpen + 1, pClose - pOpen - 1));
            const auto comma = clkName.find(',');
            if (comma != std::string::npos) clkName = trimCopy(clkName.substr(0, comma));
        }
        const auto risePos = findKeyword(pBlock, "rising_edge", pBegin + 5);
        std::size_t bodyStart = pBegin + 5;
        std::size_t bodyStop = pBlock.size();
        if (risePos != std::string::npos) {
            const auto thenPos = findKeyword(pBlock, "then", risePos + 11);
            if (thenPos == std::string::npos) {
                res.error = "Bloque 'if rising_edge' sin 'then' en VHDL";
                return res;
            }
            std::size_t endIfStop = 0;
            const auto endIfPos = findEndPair(pBlock, "if", thenPos + 4, &endIfStop);
            if (endIfPos == std::string::npos) {
                res.error = "Bloque 'if rising_edge' sin 'end if' en VHDL";
                return res;
            }
            const auto afterEndIfSemi = pBlock.find(';', endIfStop);
            if (afterEndIfSemi != std::string::npos) {
                const std::string trailing = trimCopy(pBlock.substr(afterEndIfSemi + 1));
                if (!trailing.empty()) {
                    res.error = "Sentencia inesperada tras 'end if' en process VHDL: " + trailing;
                    return res;
                }
            }
            bodyStart = thenPos + 4;
            bodyStop = endIfPos;
        }
        {
            std::istringstream pss2(pBlock.substr(bodyStart, bodyStop - bodyStart));
            std::string st;
            while (std::getline(pss2, st, ';')) {
                st = trimCopy(st);
                if (st.empty()) continue;
                const auto arrow = st.find("<=");
                if (arrow == std::string::npos) {
                    res.error = "Sentencia invalida en process VHDL: " + st;
                    return res;
                }
                const std::string lhs = trimCopy(st.substr(0, arrow));
                const std::string rhs = trimCopy(st.substr(arrow + 2));
                if (!declaredSignals.count(lhs)) {
                    res.error = "Destino en process VHDL no declarado: " + lhs;
                    return res;
                }
                assigns.push_back({lhs, rhs, risePos != std::string::npos, clkName});
            }
        }
        const auto afterSemi = archBody.find(';', endProcStop);
        cursor = (afterSemi == std::string::npos) ? archBody.size() : (afterSemi + 1);
    }

    if (assigns.empty()) {
        res.error = "Arquitectura VHDL sin asignaciones ejecutables";
        return res;
    }

    // 3. Validate all RHS expressions statically (even when stimulusVectors is empty)
    std::map<std::string, Logic> state;
    for (const auto& s : declaredSignals) state[s] = Logic::Zero;
    for (const auto& a : assigns) {
        if (a.clocked && !declaredSignals.count(a.clkName)) {
            res.error = "Reloj VHDL no declarado: " + a.clkName;
            return res;
        }
        VhdlExprParser checkParser{tokenizeVhdlExpr(a.rhs), 0, state, ""};
        (void)checkParser.parseFull();
        if (!checkParser.error.empty()) {
            res.error = checkParser.error;
            return res;
        }
    }

    // 4. Evaluate all stimulus vectors with delta-cycle convergence
    std::map<std::string, Logic> prevClk;

    const auto& vecs = stimulusVectors;
    for (const auto& stim : vecs) {
        for (const auto& [k, v] : stim) {
            state[toLowerCopy(k)] = v;
        }
        // Clocked assignments evaluate against previous snapshot on rising_edge(clk)
        std::map<std::string, Logic> nextClocked;
        for (const auto& a : assigns) {
            if (!a.clocked) continue;
            const Logic curClk = state.count(a.clkName) ? state[a.clkName] : Logic::Zero;
            const Logic oldClk = prevClk.count(a.clkName) ? prevClk[a.clkName] : Logic::Zero;
            if (oldClk == Logic::Zero && curClk == Logic::One) {
                VhdlExprParser parser{tokenizeVhdlExpr(a.rhs), 0, state, ""};
                const Logic val = parser.parseFull();
                if (!parser.error.empty()) { res.error = parser.error; return res; }
                nextClocked[a.lhs] = val;
            }
        }
        for (const auto& [k, v] : nextClocked) state[k] = v;
        for (const auto& a : assigns) {
            if (a.clocked) prevClk[a.clkName] = state[a.clkName];
        }

        // Concurrent delta-cycle convergence
        for (int delta = 0; delta < 16; ++delta) {
            bool changed = false;
            for (const auto& a : assigns) {
                if (a.clocked) continue;
                VhdlExprParser parser{tokenizeVhdlExpr(a.rhs), 0, state, ""};
                const Logic val = parser.parseFull();
                if (!parser.error.empty()) { res.error = parser.error; return res; }
                if (state[a.lhs] != val) {
                    state[a.lhs] = val;
                    changed = true;
                }
            }
            if (!changed) break;
        }
        res.history.push_back(state);
        ++res.cyclesEvaluated;
    }

    res.finalSignals = state;
    res.ok = true;
    return res;
}

std::string vhdlSimResultToJson(const VhdlSimResult& r) {
    using namespace curriculum::detail;
    auto logicStr = [](Logic l) -> const char* {
        switch (l) {
        case Logic::Zero: return "0";
        case Logic::One: return "1";
        case Logic::Z: return "Z";
        default: return "X";
        }
    };
    std::ostringstream os;
    os << "{\"schema\":\"tec.vhdl-sim/1.0\",\"ok\":" << boolean(r.ok)
       << ",\"error\":" << q(r.error)
       << ",\"entityName\":" << q(r.entityName)
       << ",\"archName\":" << q(r.archName)
       << ",\"cyclesEvaluated\":" << r.cyclesEvaluated
       << ",\"finalSignals\":{";
    bool first = true;
    for (const auto& [k, v] : r.finalSignals) {
        if (!first) os << ',';
        first = false;
        os << q(k) << ':' << q(logicStr(v));
    }
    os << "}}";
    return os.str();
}

// ============================================================================
// FPGA / CPLD Targets (incl. Digilent Nexys 4 DDR) & BOM Concrete Digital ICs
// ============================================================================

FpgaTargetResult runVhdlFpgaOrBomIc(const std::string& mode,
                                    double p1,
                                    double p2,
                                    const std::string& vhdlOrPinSpec) {
    FpgaTargetResult res;
    res.mode = mode;
    res.referenceParityVerified = false;
    if (!std::isfinite(p1) || !std::isfinite(p2)) {
        res.error = "Parametro no finito";
        return res;
    }

    // 1. Direct VHDL simulation mode
    if (mode == "vhdl_eval") {
        res.vendor = "IEEE-1076";
        res.device = "VHDL-4State";
        const std::string src = vhdlOrPinSpec.empty()
            ? "entity full_adder is port(a, b, cin : in std_logic; s, cout : out std_logic); end full_adder;\n"
              "architecture rtl of full_adder is begin\n"
              "  s <= a xor b xor cin;\n"
              "  cout <= (a and b) or (cin and (a xor b));\n"
              "end rtl;"
            : vhdlOrPinSpec;
        std::int64_t p1Int = 0, p2Int = 0;
        if (!safeIntInRange(p1, -1000000LL, 1000000LL, p1Int) || !safeIntInRange(p2, -1000000LL, 1000000LL, p2Int)) {
            res.error = "Parametros de estimulo vhdl_eval fuera de rango";
            return res;
        }
        const int aBit = static_cast<int>(p1Int & 1LL);
        const int bBit = static_cast<int>(p2Int & 1LL);
        const int cBit = static_cast<int>((p1Int >> 1) & 1LL);
        std::vector<std::map<std::string, Logic>> stim = {{
            {"a", aBit ? Logic::One : Logic::Zero},
            {"b", bBit ? Logic::One : Logic::Zero},
            {"cin", cBit ? Logic::One : Logic::Zero},
        }};
        const auto sim = runVhdlSource(src, stim);
        if (!sim.ok) { res.error = sim.error; return res; }
        res.ok = true;
        res.metrics["cyclesEvaluated"] = static_cast<double>(sim.cyclesEvaluated);
        for (const auto& [k, v] : sim.finalSignals) {
            res.metrics["sig_" + k] = (v == Logic::One) ? 1.0 : (v == Logic::Zero ? 0.0 : -1.0);
        }
        res.summary = "VHDL IEEE 1076/1164 4-state entity '" + sim.entityName + "' evaluated";
        return res;
    }

    // 2. Digilent Nexys 4 DDR (Xilinx Artix-7 XC7A100T-1CSG324C) — TEC BOM §4.2/§8.4/§9
    if (mode == "nexys4ddr" || mode == "artix7" || mode == "spartan7" || mode == "zynq7020" ||
        mode == "cyclone_iv" || mode == "max10" || mode == "arria10" ||
        mode == "ice40_hx8k" || mode == "ecp5_85f" ||
        mode == "cpld_xc9572xl" || mode == "cpld_max2" || mode == "cpld_atf1504") {
        struct TargetSpec {
            const char* vendor;
            const char* device;
            double lutsOrMacrocells;
            double ffs;
            double bramKb;
            double dsps;
            double tCoNs;
            double tLutNs;
            double tRouteNs;
            double tSuNs;
            double refClkMHz;
        };
        const std::map<std::string, TargetSpec> targets = {
            {"nexys4ddr",     {"AMD/Xilinx",   "XC7A100T-1CSG324C (Nexys 4 DDR)", 63400, 126800, 4860, 240, 0.45, 0.12, 0.55, 0.15, 100.0}},
            {"artix7",        {"AMD/Xilinx",   "XC7A35T-1CPG236C",                20800,  41600, 1800,  90, 0.45, 0.12, 0.55, 0.15, 100.0}},
            {"spartan7",      {"AMD/Xilinx",   "XC7S50-1CSGA324C",                32600,  65200, 2700, 120, 0.48, 0.13, 0.58, 0.16, 100.0}},
            {"zynq7020",      {"AMD/Xilinx",   "XC7Z020-1CLG400C",                53200, 106400, 4900, 220, 0.43, 0.11, 0.52, 0.14, 125.0}},
            {"cyclone_iv",    {"Intel/Altera", "EP4CE22F17C6N (DE0-Nano)",        22320,  22320,  594,  66, 0.52, 0.18, 0.65, 0.22,  50.0}},
            {"max10",         {"Intel/Altera", "10M50DAF484C7G (DE10-Lite)",      49760,  49760, 1638, 144, 0.55, 0.19, 0.68, 0.24,  50.0}},
            {"arria10",       {"Intel/Altera", "10AX027H4F34E3SG",               101620, 406480, 15000, 830, 0.35, 0.09, 0.40, 0.11, 200.0}},
            {"ice40_hx8k",    {"Lattice",      "ICE40HX8K-CT256",                  7680,   7680,  128,   0, 0.72, 0.44, 1.15, 0.30,  12.0}},
            {"ecp5_85f",      {"Lattice",      "LFE5U-85F-6BG381C",               83640,  83640, 3744, 156, 0.48, 0.20, 0.62, 0.20,  50.0}},
            {"cpld_xc9572xl", {"AMD/Xilinx",   "XC9572XL-10VQG44C",                  72,     72,    0,   0, 3.50, 2.20, 1.80, 2.50,  50.0}},
            {"cpld_max2",     {"Intel/Altera", "EPM240T100C5N",                     240,    240,    0,   0, 2.80, 1.90, 1.40, 1.80,  50.0}},
            {"cpld_atf1504",  {"Microchip",    "ATF1504AS-10JU44",                   64,     64,    0,   0, 4.00, 2.50, 2.00, 2.80,  40.0}},
        };
        const auto& t = targets.at(mode);
        res.vendor = t.vendor;
        res.device = t.device;

        // Validate optional XDC pin constraint syntax on Nexys 4 DDR (reject duplicate/invalid pins)
        if (!vhdlOrPinSpec.empty()) {
            static const std::set<std::string> kNexysPins = {
                "E3", "J15", "L16", "M13", "R15", "R17", "T18", "U18", "R13", "T8", "U8", "R16", "T13", "H6", "U12", "U11", "V10",
                "H17", "K15", "J13", "N14", "R18", "V17", "U17", "U16", "V16", "T15", "U14", "T16", "V15", "V14", "V12", "V11",
                "T10", "R10", "K16", "K13", "P15", "T11", "L18", "H15"
            };
            std::set<std::string> usedPins;
            std::istringstream iss(vhdlOrPinSpec);
            std::string tok;
            while (std::getline(iss, tok, ',')) {
                tok = trimCopy(tok);
                if (tok.empty()) continue;
                if (mode == "nexys4ddr" && !kNexysPins.count(tok)) {
                    res.error = "Pin XDC invalido para Nexys 4 DDR (XC7A100T): " + tok;
                    return res;
                }
                if (!usedPins.insert(tok).second) {
                    res.error = "Pin XDC duplicado en restricciones FPGA: " + tok;
                    return res;
                }
            }
        }

        if (p1 < 0.0 || p2 < 0.0) {
            res.error = "Parametros negativos no permitidos para FPGA/CPLD";
            return res;
        }
        std::int64_t p2Int = 0;
        if (!safeIntInRange(p2, 0LL, 32LL, p2Int)) {
            res.error = "Niveles logicos FPGA/CPLD fuera de rango [0..32]";
            return res;
        }
        const int logicLevels = (p2Int > 0) ? static_cast<int>(p2Int) : 5;

        int usedLuts = 24;
        std::uint16_t sw16 = 0;
        if (mode == "nexys4ddr") {
            std::int64_t swInt = 0;
            if (!safeIntInRange(p1, 0LL, 65535LL, swInt)) {
                res.error = "Estado de interruptores Nexys 4 DDR fuera de rango 16 bits [0..65535]";
                return res;
            }
            sw16 = static_cast<std::uint16_t>(swInt);
            usedLuts = 24; // 16-switch -> 8+8-bit adder -> 16-LED demo design LUT footprint
        } else {
            std::int64_t lutInt = 0;
            if (!safeIntInRange(p1, 0LL, 10000000LL, lutInt)) {
                res.error = "Cantidad de LUTs/macroceldas fuera de rango";
                return res;
            }
            usedLuts = (lutInt > 0) ? static_cast<int>(lutInt) : 24;
            if (usedLuts > static_cast<int>(t.lutsOrMacrocells)) {
                res.error = "Diseno excede recursos disponibles en " + std::string(t.device);
                return res;
            }
        }
        const double utilPct = 100.0 * static_cast<double>(usedLuts) / t.lutsOrMacrocells;
        const double tPathNs = t.tCoNs + static_cast<double>(logicLevels) * (t.tLutNs + t.tRouteNs) + t.tSuNs;
        const double tClkNs = 1000.0 / t.refClkMHz;
        const double setupSlackNs = tClkNs - tPathNs;
        const double fMaxMHz = 1000.0 / tPathNs;

        // Nexys 4 DDR interactive 16-switch -> 16-LED + 8-bit adder demo when mode == "nexys4ddr"
        const std::uint8_t opA = static_cast<std::uint8_t>(sw16 & 0xFFu);
        const std::uint8_t opB = static_cast<std::uint8_t>((sw16 >> 8) & 0xFFu);
        const std::uint16_t ledOut = static_cast<std::uint16_t>(opA + opB);

        res.ok = true;
        res.metrics = {
            {"lutsAvailable", t.lutsOrMacrocells},
            {"lutsUsed", static_cast<double>(usedLuts)},
            {"utilizationPct", utilPct},
            {"ffsAvailable", t.ffs},
            {"bramKb", t.bramKb},
            {"dspSlices", t.dsps},
            {"logicLevels", static_cast<double>(logicLevels)},
            {"criticalPathNs", tPathNs},
            {"refClockMHz", t.refClkMHz},
            {"setupSlackNs", setupSlackNs},
            {"timingMet", setupSlackNs >= 0.0 ? 1.0 : 0.0},
            {"fMaxMHz", fMaxMHz}
        };
        if (mode == "nexys4ddr") {
            res.metrics["switches16"] = static_cast<double>(sw16);
            res.metrics["leds16Sum"] = static_cast<double>(ledOut);
            res.metrics["clkPinE3MHz"] = 100.0;
        }
        res.summary = std::string(t.vendor) + " " + t.device + " resource/STA timing model (no proprietary bitstream)";
        return res;
    }

    // 3. BOM Concrete Digital ICs (docs/BOM-Recursos-Drive-TEC.md §8.1 / §10.1 / §10.4)
    if (mode == "74ls384n") {
        // Real TI SN74LS384N: 8x1 two's-complement serial Booth multiplier (PDIP-16).
        // NOTE from BOM §8.1/§10.4: course doc mislabels 74LS384N as D flip-flop (74LS74/74LS374 are D FFs).
        res.vendor = "Texas Instruments";
        res.device = "SN74LS384N (8x1 Booth Serial Multiplier)";
        std::int64_t xRaw = 0, yRaw = 0;
        if (!safeIntInRange(p1, -128LL, 127LL, xRaw) || !safeIntInRange(p2, -128LL, 127LL, yRaw)) {
            res.error = "Operandos 74LS384N fuera de rango complemento a dos 8 bits [-128, 127]";
            return res;
        }
        const std::int8_t x = static_cast<std::int8_t>(xRaw);
        const std::int8_t y = static_cast<std::int8_t>(yRaw);
        // Bit-serial Booth multiplication over 16 clock pulses (sign-extended Y stream)
        std::int32_t acc = 0;
        int yPrev = 0;
        for (int bit = 0; bit < 16; ++bit) {
            const int yBit = (bit < 8) ? ((static_cast<std::uint8_t>(y) >> bit) & 1)
                                       : ((y < 0) ? 1 : 0);
            if (yBit == 1 && yPrev == 0) acc -= (static_cast<std::int32_t>(x) << bit);
            else if (yBit == 0 && yPrev == 1) acc += (static_cast<std::int32_t>(x) << bit);
            yPrev = yBit;
        }
        const std::int16_t prod16 = static_cast<std::int16_t>(acc & 0xFFFF);
        const int exact = static_cast<int>(x) * static_cast<int>(y);
        res.ok = (static_cast<int>(prod16) == exact);
        res.metrics = {
            {"operandX", static_cast<double>(x)},
            {"operandY", static_cast<double>(y)},
            {"product16", static_cast<double>(prod16)},
            {"exactProduct", static_cast<double>(exact)},
            {"clockCycles", 16.0},
            {"pinsDip", 16.0},
            {"isBoothMultiplierNotDff", 1.0}
        };
        res.summary = "SN74LS384N bit-serial 8x1 two's-complement Booth multiplier (BOM note: D-FF is 74LS74/74LS374)";
        return res;
    }

    if (mode == "cd40192b") {
        // Presettable Synchronous BCD Decade Up/Down Counter (BOM §8.1/§10.2)
        res.vendor = "Texas Instruments";
        res.device = "CD40192B (BCD Up/Down Counter)";
        std::int64_t preset = 0, steps = 0;
        if (!safeIntInRange(p1, 0LL, 9LL, preset)) {
            res.error = "Valor de precarga CD40192B fuera de rango BCD [0..9]";
            return res;
        }
        if (!safeIntInRange(p2, -1000000000LL, 1000000000LL, steps)) {
            res.error = "Pulsos CD40192B fuera de rango [-1e9, 1e9]";
            return res;
        }
        std::int64_t q = preset;
        std::int64_t carryPulses = 0, borrowPulses = 0;
        if (steps > 0) {
            const std::int64_t tot = preset + steps;
            carryPulses = tot / 10LL;
            q = tot % 10LL;
        } else if (steps < 0) {
            const std::int64_t d = -steps;
            if (d <= preset) {
                q = preset - d;
            } else {
                const std::int64_t rem = d - preset;
                borrowPulses = (rem + 9LL) / 10LL;
                q = (10LL - (rem % 10LL)) % 10LL;
            }
        }
        res.ok = true;
        res.metrics = {
            {"presetBcd", static_cast<double>(preset)},
            {"stepsApplied", static_cast<double>(steps)},
            {"qBcd", static_cast<double>(q)},
            {"carryOutPulses", static_cast<double>(carryPulses)},
            {"borrowOutPulses", static_cast<double>(borrowPulses)},
            {"pinsDip", 16.0}
        };
        res.summary = "CD40192B synchronous BCD decade up/down counter with TCU/TCD pulses";
        return res;
    }

    if (mode == "74ls194a") {
        // 4-Bit Bidirectional Universal Shift Register (BOM §8.1/§10.2)
        res.vendor = "Texas Instruments";
        res.device = "SN74LS194A (4-bit Universal Shift Register)";
        std::int64_t loadVal = 0, sMode = 0;
        if (!safeIntInRange(p1, 0LL, 15LL, loadVal)) {
            res.error = "Dato paralelo 74LS194A fuera de rango 4 bits [0..15]";
            return res;
        }
        if (!safeIntInRange(p2, 0LL, 3LL, sMode)) {
            res.error = "Modo S1:S0 74LS194A fuera de rango [0..3]";
            return res;
        }
        int q = static_cast<int>(loadVal);
        if (sMode == 1) q = (q >> 1) & 0x0F;        // shift right (SR=0)
        else if (sMode == 2) q = (q << 1) & 0x0F;   // shift left (SL=0)
        // sMode == 0 (hold) or 3 (load) preserves loadVal
        res.ok = true;
        res.metrics = {
            {"inputNibble", static_cast<double>(loadVal)},
            {"modeS1S0", static_cast<double>(sMode)},
            {"qOutNibble", static_cast<double>(q)},
            {"pinsDip", 16.0}
        };
        res.summary = "74LS194A 4-bit bidirectional universal shift register";
        return res;
    }

    if (mode == "2181as") {
        // 2181AS 0.28" 1-digit Common-Cathode Red 7-Segment LED Display (BOM §8.5/§10.1/§10.4)
        res.vendor = "XLITX/Toplight";
        res.device = "2181AS (0.28in Common-Cathode Red 7-Seg, 8-pin)";
        std::int64_t digit = 0;
        if (!safeIntInRange(p1, 0LL, 15LL, digit)) {
            res.error = "Digito 2181AS fuera de rango hexadecimal [0..15]";
            return res;
        }
        if (p2 < 0.0) {
            res.error = "Resistencia limitadora 2181AS no puede ser negativa";
            return res;
        }
        const double rLimit = (p2 > 0.0) ? p2 : 330.0;
        static constexpr std::array<std::uint8_t, 16> kSegMask = {
            0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07,
            0x7F, 0x6F, 0x77, 0x7C, 0x39, 0x5E, 0x79, 0x71
        }; // bit0=a .. bit6=g
        const std::uint8_t mask = kSegMask[static_cast<std::size_t>(digit)];
        int activeSegs = 0;
        for (int b = 0; b < 7; ++b) if ((mask >> b) & 1u) ++activeSegs;
        constexpr double vcc = 5.0;
        constexpr double vfRed = 1.85;
        const double iSegMa = std::max(0.0, (vcc - vfRed) / rLimit * 1e3);
        const double iTotalMa = iSegMa * static_cast<double>(activeSegs);
        const double pTotalMw = vfRed * iTotalMa;
        res.ok = true;
        res.metrics = {
            {"digit", static_cast<double>(digit)},
            {"segmentMask7", static_cast<double>(mask)},
            {"activeSegments", static_cast<double>(activeSegs)},
            {"vfRedV", vfRed},
            {"rLimitOhm", rLimit},
            {"segmentCurrentMa", iSegMa},
            {"totalCathodeCurrentMa", iTotalMa},
            {"ledPowerMw", pTotalMw},
            {"overcurrentWarning", iSegMa > 20.0 ? 1.0 : 0.0},
            {"pins", 8.0}
        };
        res.summary = "2181AS 0.28in common-cathode red 7-segment display electrical & decode model";
        return res;
    }

    res.error = "Modo VHDL/FPGA/IC desconocido: " + mode;
    return res;
}

std::string fpgaTargetResultToJson(const FpgaTargetResult& r) {
    using namespace curriculum::detail;
    std::ostringstream os;
    os << "{\"schema\":\"tec.vhdl-fpga/1.0\",\"ok\":" << boolean(r.ok)
       << ",\"error\":" << q(r.error)
       << ",\"mode\":" << q(r.mode)
       << ",\"vendor\":" << q(r.vendor)
       << ",\"device\":" << q(r.device)
       << ",\"referenceParityVerified\":" << boolean(r.referenceParityVerified)
       << ",\"summary\":" << q(r.summary)
       << ",\"metrics\":{";
    bool first = true;
    for (const auto& [k, v] : r.metrics) {
        if (!first) os << ',';
        first = false;
        os << q(k) << ':' << num(v);
    }
    os << "}}";
    return os.str();
}

} // namespace lab::digital
