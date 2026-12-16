#include "control/plc_runtime.h"
#include "curriculum/json_text.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <charconv>
#include <limits>
#include <memory>
#include <sstream>

namespace lab::control {

namespace {

std::string toUpper(std::string s) {
    for (char& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return s;
}

// ============================================================================
// IEC 61131-3 Structured Text Lexer & Recursive-Descent Parser
// ============================================================================

enum class StTokKind {
    Eof, Ident, Number, TimeLit,
    Assign, Semi, Colon, Comma, Dot, LParen, RParen,
    Eq, Neq, Lt, Le, Gt, Ge,
    Plus, Minus, Star, Slash
};

struct StTok {
    StTokKind kind = StTokKind::Eof;
    std::string text;
    std::string upper;
    double num = 0.0;
};

std::string stripStComments(const std::string& src) {
    std::string out;
    out.reserve(src.size());
    std::size_t i = 0, n = src.size();
    while (i < n) {
        if (i + 1 < n && src[i] == '/' && src[i + 1] == '/') {
            while (i < n && src[i] != '\n') ++i;
            continue;
        }
        if (i + 1 < n && src[i] == '(' && src[i + 1] == '*') {
            i += 2;
            while (i + 1 < n && !(src[i] == '*' && src[i + 1] == ')')) ++i;
            if (i + 1 < n) i += 2;
            continue;
        }
        out.push_back(src[i++]);
    }
    return out;
}

bool parseStNumber(const std::string& token, double& value, std::string& err) {
    const char* end = token.data() + token.size();
    const auto result = std::from_chars(token.data(), end, value, std::chars_format::fixed);
    if (result.ec == std::errc{} && result.ptr == end && std::isfinite(value)) return true;
    err = "Literal numerico ST mal formado o fuera de rango";
    return false;
}

bool tokenizeSt(const std::string& src, std::vector<StTok>& out, std::string& err) {
    const std::string clean = stripStComments(src);
    std::size_t i = 0, n = clean.size();
    while (i < n) {
        while (i < n && static_cast<unsigned char>(clean[i]) <= ' ') ++i;
        if (i >= n) break;
        const char c = clean[i];

        // IEC 61131-3 time literal: T#500ms, T#2s, TIME#100ms
        if ((c == 'T' || c == 't') &&
            ((i + 1 < n && clean[i + 1] == '#') ||
             (i + 4 < n && toUpper(clean.substr(i, 5)) == "TIME#"))) {
            const std::size_t hashPos = clean.find('#', i);
            i = hashPos + 1;
            const std::size_t numStart = i;
            while (i < n && (std::isdigit(static_cast<unsigned char>(clean[i])) || clean[i] == '.')) ++i;
            if (i == numStart) { err = "Literal de tiempo IEC 61131-3 vacio tras T#"; return false; }
            double val = 0.0;
            if (!parseStNumber(clean.substr(numStart, i - numStart), val, err)) return false;
            const std::size_t unitStart = i;
            while (i < n && std::isalpha(static_cast<unsigned char>(clean[i]))) ++i;
            const std::string unit = toUpper(clean.substr(unitStart, i - unitStart));
            double ms = val;
            if (unit == "S") ms = val * 1000.0;
            else if (unit == "M") ms = val * 60000.0;
            else if (unit == "MS" || unit.empty()) ms = val;
            else if (unit == "US") ms = val * 0.001;
            else { err = "Unidad de tiempo desconocida en literal T#: " + unit; return false; }
            if (!std::isfinite(ms)) { err = "Tiempo ST fuera de rango"; return false; }
            out.push_back({StTokKind::TimeLit, "T#" + std::to_string(ms) + "ms", "TIME", ms});
            continue;
        }

        // IEC direct I/O address: %IX0.0, %QX0.1, %MW0, %MD2
        if (c == '%') {
            const std::size_t st = i++;
            while (i < n && (std::isalnum(static_cast<unsigned char>(clean[i])) || clean[i] == '.' || clean[i] == '_')) ++i;
            const std::string tok = clean.substr(st, i - st);
            out.push_back({StTokKind::Ident, tok, toUpper(tok), 0.0});
            continue;
        }

        if (std::isdigit(static_cast<unsigned char>(c))) {
            const std::size_t st = i;
            while (i < n && (std::isdigit(static_cast<unsigned char>(clean[i])) || clean[i] == '.')) ++i;
            const std::string tok = clean.substr(st, i - st);
            double val = 0.0;
            if (!parseStNumber(tok, val, err)) return false;
            out.push_back({StTokKind::Number, tok, tok, val});
            continue;
        }

        if (std::isalpha(static_cast<unsigned char>(c)) || c == '_') {
            const std::size_t st = i;
            while (i < n && (std::isalnum(static_cast<unsigned char>(clean[i])) || clean[i] == '_')) ++i;
            const std::string tok = clean.substr(st, i - st);
            out.push_back({StTokKind::Ident, tok, toUpper(tok), 0.0});
            continue;
        }

        if (i + 1 < n) {
            const std::string two = clean.substr(i, 2);
            if (two == ":=") { out.push_back({StTokKind::Assign, two, two, 0.0}); i += 2; continue; }
            if (two == "<>") { out.push_back({StTokKind::Neq, two, two, 0.0}); i += 2; continue; }
            if (two == "<=") { out.push_back({StTokKind::Le, two, two, 0.0}); i += 2; continue; }
            if (two == ">=") { out.push_back({StTokKind::Ge, two, two, 0.0}); i += 2; continue; }
        }

        StTokKind k = StTokKind::Eof;
        switch (c) {
            case ';': k = StTokKind::Semi; break;
            case ':': k = StTokKind::Colon; break;
            case ',': k = StTokKind::Comma; break;
            case '.': k = StTokKind::Dot; break;
            case '(': k = StTokKind::LParen; break;
            case ')': k = StTokKind::RParen; break;
            case '=': k = StTokKind::Eq; break;
            case '<': k = StTokKind::Lt; break;
            case '>': k = StTokKind::Gt; break;
            case '+': k = StTokKind::Plus; break;
            case '-': k = StTokKind::Minus; break;
            case '*': k = StTokKind::Star; break;
            case '/': k = StTokKind::Slash; break;
            default:
                err = std::string("Caracter no valido en codigo ST: '") + c + "'";
                return false;
        }
        out.push_back({k, std::string(1, c), std::string(1, c), 0.0});
        ++i;
    }
    out.push_back({StTokKind::Eof, "", "", 0.0});
    return true;
}

struct StExpr {
    enum class Kind { Num, Var, Unary, Binary };
    Kind kind = Kind::Num;
    double num = 0.0;
    std::string var;
    std::string op;
    std::unique_ptr<StExpr> a, b;
};

struct StStmt {
    enum class Kind { Assign, If, While, FbCall };
    Kind kind = Kind::Assign;
    std::string lhs;
    std::unique_ptr<StExpr> expr;
    // IF / ELSIF / ELSE
    struct Branch {
        std::unique_ptr<StExpr> cond;
        std::vector<std::unique_ptr<StStmt>> body;
    };
    std::vector<Branch> branches;
    std::vector<std::unique_ptr<StStmt>> elseBody;
    // FB call: fbName(arg1 := expr1, ...)
    std::string fbType; // "TON" | "TOF" | "TP" | "CTU" | "CTD" | "R_TRIG" | "F_TRIG" | "SR" | "RS"
    std::string fbInst;
    std::vector<std::pair<std::string, std::unique_ptr<StExpr>>> fbArgs;
};

class StParser {
public:
    explicit StParser(const std::vector<StTok>& toks) : toks_(toks) {}

    bool parseProgram(std::map<std::string, std::string>& fbTypesOut,
                      std::map<std::string, double>& initVarsOut,
                      std::vector<std::unique_ptr<StStmt>>& stmtsOut,
                      std::string& err) {
        while (!is(StTokKind::Eof)) {
            if (isKw("PROGRAM") || isKw("FUNCTION_BLOCK")) {
                advance();
                if (is(StTokKind::Ident)) advance();
                continue;
            }
            if (isKw("END_PROGRAM") || isKw("END_FUNCTION_BLOCK")) {
                advance();
                continue;
            }
            if (isKw("VAR") || isKw("VAR_INPUT") || isKw("VAR_OUTPUT") || isKw("VAR_GLOBAL")) {
                advance();
                while (!is(StTokKind::Eof) && !isKw("END_VAR")) {
                    if (!is(StTokKind::Ident)) { err = "Se esperaba nombre de variable en bloque VAR"; return false; }
                    const std::string vName = advance().text;
                    if (!match(StTokKind::Colon)) { err = "Se esperaba ':' tras " + vName; return false; }
                    if (!is(StTokKind::Ident)) { err = "Se esperaba tipo para " + vName; return false; }
                    const std::string tName = advance().upper;
                    if (tName == "TON" || tName == "TOF" || tName == "TP" ||
                        tName == "CTU" || tName == "CTD" ||
                        tName == "R_TRIG" || tName == "F_TRIG" ||
                        tName == "SR" || tName == "RS") {
                        fbTypesOut[vName] = tName;
                    } else {
                        double initV = 0.0;
                        if (match(StTokKind::Assign)) {
                            auto e = parseExpr(err);
                            if (!e) return false;
                            if (e->kind == StExpr::Kind::Num) initV = e->num;
                        }
                        initVarsOut[vName] = initV;
                    }
                    if (!match(StTokKind::Semi)) { err = "Falta ';' en declaracion de " + vName; return false; }
                }
                if (!isKw("END_VAR")) { err = "Bloque VAR sin END_VAR"; return false; }
                advance();
                continue;
            }
            auto st = parseStmt(fbTypesOut, err);
            if (!st) return false;
            stmtsOut.push_back(std::move(st));
        }
        return true;
    }

private:
    const std::vector<StTok>& toks_;
    std::size_t pos_ = 0;

    const StTok& peek(std::size_t off = 0) const {
        return toks_[std::min(pos_ + off, toks_.size() - 1)];
    }
    const StTok& advance() {
        const StTok& t = peek();
        if (pos_ + 1 < toks_.size()) ++pos_;
        return t;
    }
    bool is(StTokKind k) const { return peek().kind == k; }
    bool isKw(const char* kw) const { return peek().kind == StTokKind::Ident && peek().upper == kw; }
    bool match(StTokKind k) { if (is(k)) { advance(); return true; } return false; }

    std::string parseVarName() {
        std::string nm = advance().text;
        while (match(StTokKind::Dot)) {
            if (is(StTokKind::Ident)) nm += "." + advance().text;
        }
        return nm;
    }

    std::unique_ptr<StStmt> parseStmt(const std::map<std::string, std::string>& fbTypes, std::string& err) {
        if (isKw("IF")) {
            advance();
            auto s = std::make_unique<StStmt>();
            s->kind = StStmt::Kind::If;
            StStmt::Branch b;
            b.cond = parseExpr(err);
            if (!b.cond) return nullptr;
            if (!isKw("THEN")) { err = "Se esperaba THEN tras IF"; return nullptr; }
            advance();
            while (!is(StTokKind::Eof) && !isKw("ELSIF") && !isKw("ELSE") && !isKw("END_IF")) {
                auto ch = parseStmt(fbTypes, err);
                if (!ch) return nullptr;
                b.body.push_back(std::move(ch));
            }
            s->branches.push_back(std::move(b));
            while (isKw("ELSIF")) {
                advance();
                StStmt::Branch eb;
                eb.cond = parseExpr(err);
                if (!eb.cond) return nullptr;
                if (!isKw("THEN")) { err = "Se esperaba THEN tras ELSIF"; return nullptr; }
                advance();
                while (!is(StTokKind::Eof) && !isKw("ELSIF") && !isKw("ELSE") && !isKw("END_IF")) {
                    auto ch = parseStmt(fbTypes, err);
                    if (!ch) return nullptr;
                    eb.body.push_back(std::move(ch));
                }
                s->branches.push_back(std::move(eb));
            }
            if (isKw("ELSE")) {
                advance();
                while (!is(StTokKind::Eof) && !isKw("END_IF")) {
                    auto ch = parseStmt(fbTypes, err);
                    if (!ch) return nullptr;
                    s->elseBody.push_back(std::move(ch));
                }
            }
            if (!isKw("END_IF")) { err = "Sentencia IF sin END_IF"; return nullptr; }
            advance();
            match(StTokKind::Semi);
            return s;
        }

        if (isKw("WHILE")) {
            advance();
            auto s = std::make_unique<StStmt>();
            s->kind = StStmt::Kind::While;
            StStmt::Branch b;
            b.cond = parseExpr(err);
            if (!b.cond) return nullptr;
            if (!isKw("DO")) { err = "Se esperaba DO tras WHILE"; return nullptr; }
            advance();
            while (!is(StTokKind::Eof) && !isKw("END_WHILE")) {
                auto ch = parseStmt(fbTypes, err);
                if (!ch) return nullptr;
                b.body.push_back(std::move(ch));
            }
            if (!isKw("END_WHILE")) { err = "Sentencia WHILE sin END_WHILE"; return nullptr; }
            advance();
            match(StTokKind::Semi);
            s->branches.push_back(std::move(b));
            return s;
        }

        if (!is(StTokKind::Ident)) {
            err = "Sentencia ST inesperada cerca de '" + peek().text + "'";
            return nullptr;
        }

        // Check if Function Block call: instName(IN := ..., PT := ...)
        if (peek(1).kind == StTokKind::LParen) {
            const std::string inst = advance().text;
            advance(); // '('
            auto s = std::make_unique<StStmt>();
            s->kind = StStmt::Kind::FbCall;
            s->fbInst = inst;
            auto it = fbTypes.find(inst);
            if (it != fbTypes.end()) {
                s->fbType = it->second;
            } else {
                const std::string up = toUpper(inst);
                if (up.rfind("TON", 0) == 0) s->fbType = "TON";
                else if (up.rfind("TOF", 0) == 0) s->fbType = "TOF";
                else if (up.rfind("TP", 0) == 0) s->fbType = "TP";
                else if (up.rfind("CTU", 0) == 0) s->fbType = "CTU";
                else if (up.rfind("CTD", 0) == 0) s->fbType = "CTD";
                else if (up.rfind("R_TRIG", 0) == 0) s->fbType = "R_TRIG";
                else if (up.rfind("F_TRIG", 0) == 0) s->fbType = "F_TRIG";
                else if (up.rfind("SR", 0) == 0) s->fbType = "SR";
                else if (up.rfind("RS", 0) == 0) s->fbType = "RS";
                else {
                    err = "Bloque funcional desconocido '" + inst + "' (declare su tipo en VAR)";
                    return nullptr;
                }
            }
            while (!is(StTokKind::Eof) && !is(StTokKind::RParen)) {
                if (!is(StTokKind::Ident)) { err = "Se esperaba nombre de parametro en llamada a " + inst; return nullptr; }
                const std::string argName = advance().upper;
                if (!match(StTokKind::Assign)) { err = "Se esperaba ':=' tras parametro " + argName; return nullptr; }
                auto argExpr = parseExpr(err);
                if (!argExpr) return nullptr;
                s->fbArgs.push_back({argName, std::move(argExpr)});
                if (!match(StTokKind::Comma)) break;
            }
            if (!match(StTokKind::RParen)) { err = "Falta ')' en llamada a " + inst; return nullptr; }
            match(StTokKind::Semi);
            return s;
        }

        // Assignment: lhs := expr;
        auto s = std::make_unique<StStmt>();
        s->kind = StStmt::Kind::Assign;
        s->lhs = parseVarName();
        if (!match(StTokKind::Assign)) {
            err = "Se esperaba ':=' tras '" + s->lhs + "'";
            return nullptr;
        }
        s->expr = parseExpr(err);
        if (!s->expr) return nullptr;
        if (!match(StTokKind::Semi)) {
            err = "Falta ';' tras asignacion a '" + s->lhs + "'";
            return nullptr;
        }
        return s;
    }

    std::unique_ptr<StExpr> parseExpr(std::string& err) { return parseOr(err); }
    std::unique_ptr<StExpr> parseOr(std::string& err) {
        auto l = parseXor(err); if (!l) return nullptr;
        while (isKw("OR")) {
            advance();
            auto r = parseXor(err); if (!r) return nullptr;
            auto n = std::make_unique<StExpr>(); n->kind = StExpr::Kind::Binary; n->op = "OR"; n->a = std::move(l); n->b = std::move(r); l = std::move(n);
        }
        return l;
    }
    std::unique_ptr<StExpr> parseXor(std::string& err) {
        auto l = parseAnd(err); if (!l) return nullptr;
        while (isKw("XOR")) {
            advance();
            auto r = parseAnd(err); if (!r) return nullptr;
            auto n = std::make_unique<StExpr>(); n->kind = StExpr::Kind::Binary; n->op = "XOR"; n->a = std::move(l); n->b = std::move(r); l = std::move(n);
        }
        return l;
    }
    std::unique_ptr<StExpr> parseAnd(std::string& err) {
        auto l = parseCmp(err); if (!l) return nullptr;
        while (isKw("AND")) {
            advance();
            auto r = parseCmp(err); if (!r) return nullptr;
            auto n = std::make_unique<StExpr>(); n->kind = StExpr::Kind::Binary; n->op = "AND"; n->a = std::move(l); n->b = std::move(r); l = std::move(n);
        }
        return l;
    }
    std::unique_ptr<StExpr> parseCmp(std::string& err) {
        auto l = parseAdd(err); if (!l) return nullptr;
        while (is(StTokKind::Eq) || is(StTokKind::Neq) || is(StTokKind::Lt) || is(StTokKind::Le) || is(StTokKind::Gt) || is(StTokKind::Ge)) {
            const std::string op = advance().text;
            auto r = parseAdd(err); if (!r) return nullptr;
            auto n = std::make_unique<StExpr>(); n->kind = StExpr::Kind::Binary; n->op = op; n->a = std::move(l); n->b = std::move(r); l = std::move(n);
        }
        return l;
    }
    std::unique_ptr<StExpr> parseAdd(std::string& err) {
        auto l = parseMul(err); if (!l) return nullptr;
        while (is(StTokKind::Plus) || is(StTokKind::Minus)) {
            const std::string op = advance().text;
            auto r = parseMul(err); if (!r) return nullptr;
            auto n = std::make_unique<StExpr>(); n->kind = StExpr::Kind::Binary; n->op = op; n->a = std::move(l); n->b = std::move(r); l = std::move(n);
        }
        return l;
    }
    std::unique_ptr<StExpr> parseMul(std::string& err) {
        auto l = parseUnary(err); if (!l) return nullptr;
        while (is(StTokKind::Star) || is(StTokKind::Slash) || isKw("MOD")) {
            const std::string op = advance().upper;
            auto r = parseUnary(err); if (!r) return nullptr;
            auto n = std::make_unique<StExpr>(); n->kind = StExpr::Kind::Binary; n->op = op; n->a = std::move(l); n->b = std::move(r); l = std::move(n);
        }
        return l;
    }
    std::unique_ptr<StExpr> parseUnary(std::string& err) {
        if (isKw("NOT") || is(StTokKind::Minus) || is(StTokKind::Plus)) {
            const std::string op = advance().upper;
            auto sub = parseUnary(err); if (!sub) return nullptr;
            auto n = std::make_unique<StExpr>(); n->kind = StExpr::Kind::Unary; n->op = op; n->a = std::move(sub);
            return n;
        }
        return parsePrimary(err);
    }
    std::unique_ptr<StExpr> parsePrimary(std::string& err) {
        if (is(StTokKind::Number) || is(StTokKind::TimeLit)) {
            auto e = std::make_unique<StExpr>();
            e->kind = StExpr::Kind::Num;
            e->num = advance().num;
            return e;
        }
        if (isKw("TRUE")) { advance(); auto e = std::make_unique<StExpr>(); e->kind = StExpr::Kind::Num; e->num = 1.0; return e; }
        if (isKw("FALSE")) { advance(); auto e = std::make_unique<StExpr>(); e->kind = StExpr::Kind::Num; e->num = 0.0; return e; }
        if (match(StTokKind::LParen)) {
            auto inner = parseExpr(err);
            if (!inner) return nullptr;
            if (!match(StTokKind::RParen)) { err = "Falta ')' en expresion ST"; return nullptr; }
            return inner;
        }
        if (is(StTokKind::Ident)) {
            auto e = std::make_unique<StExpr>();
            e->kind = StExpr::Kind::Var;
            e->var = parseVarName();
            return e;
        }
        err = "Expresion ST inesperada cerca de '" + peek().text + "'";
        return nullptr;
    }
};

} // namespace

void PlcRuntime::reset() {
    vars_.clear();
    timers_.clear();
    counters_.clear();
    triggers_.clear();
    latches_.clear();
    ladderEdgeState_.clear();
}

void PlcRuntime::setVar(const std::string& name, double val) { vars_[name] = val; }

double PlcRuntime::getVar(const std::string& name) const {
    if (auto it = vars_.find(name); it != vars_.end()) return it->second;
    // Check dot-notation FB outputs: T1.Q, T1.ET, C1.Q, C1.CV, Trig1.Q, Latch1.Q
    const auto dot = name.rfind('.');
    if (dot != std::string::npos) {
        const std::string base = name.substr(0, dot);
        const std::string field = toUpper(name.substr(dot + 1));
        if (auto tit = timers_.find(base); tit != timers_.end()) {
            if (field == "Q") return tit->second.q ? 1.0 : 0.0;
            if (field == "ET") return tit->second.etMs;
            if (field == "PT") return tit->second.ptMs;
        }
        if (auto cit = counters_.find(base); cit != counters_.end()) {
            if (field == "Q") return cit->second.q ? 1.0 : 0.0;
            if (field == "CV") return static_cast<double>(cit->second.cv);
            if (field == "PV") return static_cast<double>(cit->second.pv);
        }
        if (auto grit = triggers_.find(base); grit != triggers_.end()) {
            if (field == "Q") return grit->second.q ? 1.0 : 0.0;
        }
        if (auto lit = latches_.find(base); lit != latches_.end()) {
            if (field == "Q" || field == "Q1") return lit->second.q ? 1.0 : 0.0;
        }
    }
    return 0.0;
}

bool PlcRuntime::getBool(const std::string& name) const { return std::fabs(getVar(name)) > 1e-12; }

void PlcRuntime::updateTon(const std::string& name, bool inVal, double ptMs, double dtMs) {
    auto& t = timers_[name];
    t.ptMs = std::max(0.0, ptMs);
    if (!inVal) {
        t.etMs = 0.0;
        t.q = false;
    } else {
        // The triggering scan marks t=0, not a completed scan interval.
        t.etMs = t.prevIn ? std::min(t.ptMs, t.etMs + dtMs) : 0.0;
        t.q = (t.etMs >= t.ptMs - 1e-9);
    }
    t.prevIn = inVal;
    vars_[name + ".Q"] = t.q ? 1.0 : 0.0;
    vars_[name + ".ET"] = t.etMs;
}

void PlcRuntime::updateTof(const std::string& name, bool inVal, double ptMs, double dtMs) {
    auto& t = timers_[name];
    t.ptMs = std::max(0.0, ptMs);
    if (inVal) {
        t.etMs = 0.0;
        t.q = true;
    } else if (t.q) {
        t.etMs = t.prevIn ? 0.0 : std::min(t.ptMs, t.etMs + dtMs);
        if (t.etMs >= t.ptMs - 1e-9) t.q = false;
    }
    t.prevIn = inVal;
    vars_[name + ".Q"] = t.q ? 1.0 : 0.0;
    vars_[name + ".ET"] = t.etMs;
}

void PlcRuntime::updateTp(const std::string& name, bool inVal, double ptMs, double dtMs) {
    auto& t = timers_[name];
    t.ptMs = std::max(0.0, ptMs);
    if (inVal && !t.prevIn && !t.q) {
        t.q = t.ptMs > 0.0;
        t.etMs = 0.0;
    } else if (t.q) {
        t.etMs = std::min(t.ptMs, t.etMs + dtMs);
        if (t.etMs >= t.ptMs - 1e-9) t.q = false;
    } else if (!inVal) {
        t.etMs = 0.0;
    }
    t.prevIn = inVal;
    vars_[name + ".Q"] = t.q ? 1.0 : 0.0;
    vars_[name + ".ET"] = t.etMs;
}

void PlcRuntime::updateCtu(const std::string& name, bool cuVal, bool resetVal, int pv) {
    auto& c = counters_[name];
    c.pv = pv;
    if (resetVal) {
        c.cv = 0;
    } else if (cuVal && !c.prevClk && c.cv < std::numeric_limits<int>::max()) {
        ++c.cv;
    }
    c.prevClk = cuVal;
    c.q = (c.cv >= c.pv);
    vars_[name + ".Q"] = c.q ? 1.0 : 0.0;
    vars_[name + ".CV"] = static_cast<double>(c.cv);
}

void PlcRuntime::updateCtd(const std::string& name, bool cdVal, bool loadVal, int pv) {
    auto& c = counters_[name];
    c.pv = pv;
    if (loadVal) {
        c.cv = pv;
    } else if (cdVal && !c.prevClk && c.cv > std::numeric_limits<int>::min()) {
        --c.cv;
    }
    c.prevClk = cdVal;
    c.q = (c.cv <= 0);
    vars_[name + ".Q"] = c.q ? 1.0 : 0.0;
    vars_[name + ".CV"] = static_cast<double>(c.cv);
}

bool PlcRuntime::updateRTrig(const std::string& name, bool clk) {
    auto& tr = triggers_[name];
    tr.q = clk && !tr.prevClk;
    tr.prevClk = clk;
    vars_[name + ".Q"] = tr.q ? 1.0 : 0.0;
    return tr.q;
}

bool PlcRuntime::updateFTrig(const std::string& name, bool clk) {
    auto& tr = triggers_[name];
    tr.q = !clk && tr.prevClk;
    tr.prevClk = clk;
    vars_[name + ".Q"] = tr.q ? 1.0 : 0.0;
    return tr.q;
}

bool PlcRuntime::updateSr(const std::string& name, bool set1, bool reset) {
    auto& l = latches_[name];
    l.q = set1 || (!reset && l.q); // Set dominant
    vars_[name + ".Q1"] = l.q ? 1.0 : 0.0;
    vars_[name + ".Q"] = l.q ? 1.0 : 0.0;
    return l.q;
}

bool PlcRuntime::updateRs(const std::string& name, bool set, bool reset1) {
    auto& l = latches_[name];
    l.q = !reset1 && (set || l.q); // Reset dominant
    vars_[name + ".Q1"] = l.q ? 1.0 : 0.0;
    vars_[name + ".Q"] = l.q ? 1.0 : 0.0;
    return l.q;
}

PlcRunResult PlcRuntime::runStructuredText(const std::string& stProgram,
                                           int numScans,
                                           double cycleTimeMs,
                                           const std::vector<PlcInputEvent>& inputSchedule) {
    PlcRunResult res;
    res.language = "ST";
    res.cycleTimeMs = cycleTimeMs;
    if (numScans <= 0 || numScans > 100000 || !std::isfinite(cycleTimeMs * numScans) || cycleTimeMs <= 0.0) {
        res.error = "Parametros de escaneo PLC invalidos";
        return res;
    }

    std::vector<StTok> toks;
    if (!tokenizeSt(stProgram, toks, res.error)) return res;

    std::map<std::string, std::string> fbTypes;
    std::map<std::string, double> initVars;
    std::vector<std::unique_ptr<StStmt>> stmts;
    StParser parser(toks);
    if (!parser.parseProgram(fbTypes, initVars, stmts, res.error)) return res;
    if (stmts.empty()) {
        res.error = "Programa ST sin sentencias ejecutables";
        return res;
    }

    for (const auto& [k, v] : initVars) {
        if (!vars_.count(k)) vars_[k] = v;
    }

    auto evalExpr = [&](auto& self, const StExpr* e) -> double {
        if (!e) return 0.0;
        if (e->kind == StExpr::Kind::Num) return e->num;
        if (e->kind == StExpr::Kind::Var) return getVar(e->var);
        if (e->kind == StExpr::Kind::Unary) {
            const double v = self(self, e->a.get());
            if (e->op == "NOT") return (std::fabs(v) <= 1e-12) ? 1.0 : 0.0;
            if (e->op == "-") return -v;
            return v;
        }
        const double l = self(self, e->a.get());
        const double r = self(self, e->b.get());
        if (e->op == "AND") return (std::fabs(l) > 1e-12 && std::fabs(r) > 1e-12) ? 1.0 : 0.0;
        if (e->op == "OR")  return (std::fabs(l) > 1e-12 || std::fabs(r) > 1e-12) ? 1.0 : 0.0;
        if (e->op == "XOR") return ((std::fabs(l) > 1e-12) != (std::fabs(r) > 1e-12)) ? 1.0 : 0.0;
        if (e->op == "=")   return (std::fabs(l - r) <= 1e-9) ? 1.0 : 0.0;
        if (e->op == "<>")  return (std::fabs(l - r) > 1e-9) ? 1.0 : 0.0;
        if (e->op == "<")   return (l < r) ? 1.0 : 0.0;
        if (e->op == "<=")  return (l <= r) ? 1.0 : 0.0;
        if (e->op == ">")   return (l > r) ? 1.0 : 0.0;
        if (e->op == ">=")  return (l >= r) ? 1.0 : 0.0;
        if (e->op == "+")   return l + r;
        if (e->op == "-")   return l - r;
        if (e->op == "*")   return l * r;
        if (e->op == "/" || e->op == "MOD") {
            if (r == 0.0) { res.error = "Division por cero en ST"; return 0.0; }
            return e->op == "/" ? (l / r) : std::fmod(l, r);
        }
        return 0.0;
    };

    int remainingLoops = 0;
    auto execList = [&](auto& self, const std::vector<std::unique_ptr<StStmt>>& list) -> void {
        for (const auto& sp : list) {
            if (!res.error.empty()) return;
            const StStmt& s = *sp;
            if (s.kind == StStmt::Kind::Assign) {
                const double value = evalExpr(evalExpr, s.expr.get());
                if (!res.error.empty()) return;
                if (!std::isfinite(value)) { res.error = "Resultado ST no finito"; return; }
                vars_[s.lhs] = value;
            } else if (s.kind == StStmt::Kind::If) {
                bool taken = false;
                for (const auto& br : s.branches) {
                    if (std::fabs(evalExpr(evalExpr, br.cond.get())) > 1e-12) {
                        self(self, br.body);
                        taken = true;
                        break;
                    }
                }
                if (!taken && !s.elseBody.empty()) self(self, s.elseBody);
            } else if (s.kind == StStmt::Kind::While) {
                while (res.error.empty() && std::fabs(evalExpr(evalExpr, s.branches[0].cond.get())) > 1e-12) {
                    if (--remainingLoops < 0) { res.error = "Limite de iteraciones ST por escaneo excedido"; return; }
                    self(self, s.branches[0].body);
                }
            } else if (s.kind == StStmt::Kind::FbCall) {
                std::map<std::string, double> args;
                for (const auto& [k, ex] : s.fbArgs) args[k] = evalExpr(evalExpr, ex.get());
                if (!res.error.empty()) return;
                if (std::any_of(args.begin(), args.end(), [](const auto& a){ return !std::isfinite(a.second); }) ||
                    args["PT"] < 0 || std::fabs(args["PV"]) > std::numeric_limits<int>::max()) {
                    res.error = "Parametro de bloque PLC fuera de rango";
                    return;
                }
                const bool inB = std::fabs(args["IN"]) > 1e-12;
                if (s.fbType == "TON") updateTon(s.fbInst, inB, args["PT"], cycleTimeMs);
                else if (s.fbType == "TOF") updateTof(s.fbInst, inB, args["PT"], cycleTimeMs);
                else if (s.fbType == "TP") updateTp(s.fbInst, inB, args["PT"], cycleTimeMs);
                else if (s.fbType == "CTU") updateCtu(s.fbInst, std::fabs(args["CU"]) > 1e-12, std::fabs(args["R"]) > 1e-12, static_cast<int>(std::lround(args["PV"])));
                else if (s.fbType == "CTD") updateCtd(s.fbInst, std::fabs(args["CD"]) > 1e-12, std::fabs(args["LD"]) > 1e-12, static_cast<int>(std::lround(args["PV"])));
                else if (s.fbType == "R_TRIG") updateRTrig(s.fbInst, std::fabs(args["CLK"]) > 1e-12);
                else if (s.fbType == "F_TRIG") updateFTrig(s.fbInst, std::fabs(args["CLK"]) > 1e-12);
                else if (s.fbType == "SR") updateSr(s.fbInst, std::fabs(args["SET1"]) > 1e-12, std::fabs(args["RESET"]) > 1e-12);
                else if (s.fbType == "RS") updateRs(s.fbInst, std::fabs(args["SET"]) > 1e-12, std::fabs(args["RESET1"]) > 1e-12);
            }
        }
    };

    for (int scan = 0; scan < numScans; ++scan) {
        // 1. Apply scheduled external field inputs for this scan
        for (const auto& ev : inputSchedule) {
            if (ev.atScan == scan) vars_[ev.tag] = ev.value;
        }
        // 2. Execute IEC 61131-3 ST program scan
        remainingLoops = 1000;
        execList(execList, stmts);
        if (!res.error.empty()) {
            res.scansExecuted = scan;
            res.totalTimeMs = scan * cycleTimeMs;
            return res;
        }
        // 3. Record trace (decimated if very long)
        if (numScans <= 200 || scan == numScans - 1 || (scan % std::max(1, numScans / 100) == 0)) {
            res.trace.push_back({scan, static_cast<double>(scan + 1) * cycleTimeMs, vars_});
        }
    }

    res.ok = true;
    res.scansExecuted = numScans;
    res.totalTimeMs = static_cast<double>(numScans) * cycleTimeMs;
    res.finalVars = vars_;
    res.timers = timers_;
    res.counters = counters_;
    return res;
}

PlcRunResult PlcRuntime::runLadder(const std::vector<LadderRung>& rungs,
                                   int numScans,
                                   double cycleTimeMs,
                                   const std::vector<PlcInputEvent>& inputSchedule) {
    PlcRunResult res;
    res.language = "LD";
    res.cycleTimeMs = cycleTimeMs;
    if (rungs.empty() || numScans <= 0 || numScans > 100000 || !std::isfinite(cycleTimeMs * numScans) || cycleTimeMs <= 0.0) {
        res.error = "Red Ladder vacia o parametros de escaneo invalidos";
        return res;
    }

    for (const auto& rung : rungs) {
        const bool counter = rung.coilKind == LadderRung::CoilKind::CounterUp ||
                             rung.coilKind == LadderRung::CoilKind::CounterDown;
        if (!std::isfinite(rung.presetMsOrPv) || rung.presetMsOrPv < 0.0 ||
            (counter && rung.presetMsOrPv > std::numeric_limits<int>::max())) {
            res.error = "Preseleccion Ladder fuera de rango";
            return res;
        }
    }
    for (int scan = 0; scan < numScans; ++scan) {
        for (const auto& ev : inputSchedule) {
            if (ev.atScan == scan) vars_[ev.tag] = ev.value;
        }
        for (std::size_t ri = 0; ri < rungs.size(); ++ri) {
            const auto& rung = rungs[ri];
            bool rungPower = false;
            // Evaluate every contact on every scan, even in a non-conducting
            // branch. Otherwise a previously masked edge could fire one scan late.
            for (std::size_t bi = 0; bi < rung.branches.size(); ++bi) {
                const auto& br = rung.branches[bi];
                bool branchPower = !br.contacts.empty();
                for (std::size_t ci = 0; ci < br.contacts.size(); ++ci) {
                    const auto& c = br.contacts[ci];
                    const bool cur = getBool(c.tag);
                    bool prev = false;
                    if (c.kind == LadderContact::Kind::RisingEdge || c.kind == LadderContact::Kind::FallingEdge) {
                        const auto key = std::to_string(ri) + ":" + std::to_string(bi) + ":" + std::to_string(ci) + ":" + c.tag;
                        auto& last = ladderEdgeState_[key];
                        prev = last;
                        last = cur;
                    }
                    bool cond = false;
                    switch (c.kind) {
                        case LadderContact::Kind::NO: cond = cur; break;
                        case LadderContact::Kind::NC: cond = !cur; break;
                        case LadderContact::Kind::RisingEdge: cond = cur && !prev; break;
                        case LadderContact::Kind::FallingEdge: cond = !cur && prev; break;
                    }
                    branchPower = branchPower && cond;
                }
                rungPower = rungPower || branchPower;
            }

            switch (rung.coilKind) {
                case LadderRung::CoilKind::Output:
                    vars_[rung.targetTag] = rungPower ? 1.0 : 0.0;
                    break;
                case LadderRung::CoilKind::Set:
                    if (rungPower) vars_[rung.targetTag] = 1.0;
                    break;
                case LadderRung::CoilKind::Reset:
                    if (rungPower) vars_[rung.targetTag] = 0.0;
                    break;
                case LadderRung::CoilKind::TimerOn:
                    updateTon(rung.targetTag, rungPower, rung.presetMsOrPv, cycleTimeMs);
                    break;
                case LadderRung::CoilKind::TimerOff:
                    updateTof(rung.targetTag, rungPower, rung.presetMsOrPv, cycleTimeMs);
                    break;
                case LadderRung::CoilKind::Pulse:
                    updateTp(rung.targetTag, rungPower, rung.presetMsOrPv, cycleTimeMs);
                    break;
                case LadderRung::CoilKind::CounterUp:
                    updateCtu(rung.targetTag, rungPower, !rung.resetTag.empty() && getBool(rung.resetTag),
                              static_cast<int>(std::lround(rung.presetMsOrPv)));
                    break;
                case LadderRung::CoilKind::CounterDown:
                    updateCtd(rung.targetTag, rungPower, !rung.loadTag.empty() && getBool(rung.loadTag),
                              static_cast<int>(std::lround(rung.presetMsOrPv)));
                    break;
                case LadderRung::CoilKind::RisingTrigger:
                    updateRTrig(rung.targetTag, rungPower);
                    break;
                case LadderRung::CoilKind::FallingTrigger:
                    updateFTrig(rung.targetTag, rungPower);
                    break;
                case LadderRung::CoilKind::Sr:
                    updateSr(rung.targetTag, rungPower, !rung.resetTag.empty() && getBool(rung.resetTag));
                    break;
                case LadderRung::CoilKind::Rs:
                    updateRs(rung.targetTag, rungPower, !rung.resetTag.empty() && getBool(rung.resetTag));
                    break;
            }
        }

        if (numScans <= 200 || scan == numScans - 1 || (scan % std::max(1, numScans / 100) == 0)) {
            res.trace.push_back({scan, static_cast<double>(scan + 1) * cycleTimeMs, vars_});
        }
    }

    res.ok = true;
    res.scansExecuted = numScans;
    res.totalTimeMs = static_cast<double>(numScans) * cycleTimeMs;
    res.finalVars = vars_;
    res.timers = timers_;
    res.counters = counters_;
    return res;
}

PlcRunResult PlcRuntime::runPresetScenario(const std::string& scenarioName, int numScans, double cycleTimeMs) {
    PlcRuntime plc;
    if (scenarioName == "motor_starter") {
        // IEC 61131-3 ST: 3-wire Star-Delta Motor Starter with E-Stop NC interlock & TON transition
        const std::string st = R"(
VAR
    T_STAR : TON;
    MOTOR_MAIN : BOOL := FALSE;
    MOTOR_STAR : BOOL := FALSE;
    MOTOR_DELTA : BOOL := FALSE;
END_VAR
(* Latching seal-in with fail-safe NC E-Stop and Overload protection *)
MOTOR_MAIN := (START_PB OR MOTOR_MAIN) AND E_STOP_NC AND (NOT OVERLOAD_TRIP);
T_STAR(IN := MOTOR_MAIN, PT := T#200ms);
MOTOR_STAR := MOTOR_MAIN AND (NOT T_STAR.Q);
MOTOR_DELTA := MOTOR_MAIN AND T_STAR.Q;
)";
        std::vector<PlcInputEvent> evs = {
            {0, "E_STOP_NC", 1.0}, {0, "OVERLOAD_TRIP", 0.0}, {0, "START_PB", 0.0},
            {2, "START_PB", 1.0},   // press START at t=20ms
            {5, "START_PB", 0.0},   // release START at t=50ms -> seal-in keeps MOTOR_MAIN=1
            // At t=220ms (scan 22), T_STAR.Q=1 -> MOTOR_STAR=0, MOTOR_DELTA=1
        };
        return plc.runStructuredText(st, numScans ? numScans : 35, cycleTimeMs == 0.0 ? 10.0 : cycleTimeMs, evs);
    }

    if (scenarioName == "tank_level") {
        // Hysteresis tank filling pump with low/high level sensors + dry-run interlock
        const std::string st = R"(
VAR
    LEVEL_PCT : REAL := 20.0;
    PUMP_ON : BOOL := FALSE;
    ALARM_HIGH : BOOL := FALSE;
END_VAR
IF LEVEL_PCT <= 30.0 THEN
    PUMP_ON := TRUE;
ELSIF LEVEL_PCT >= 80.0 THEN
    PUMP_ON := FALSE;
END_IF;
IF PUMP_ON THEN
    LEVEL_PCT := LEVEL_PCT + 5.0;
ELSE
    LEVEL_PCT := LEVEL_PCT - 2.0;
END_IF;
ALARM_HIGH := LEVEL_PCT > 90.0;
)";
        return plc.runStructuredText(st, numScans ? numScans : 25, cycleTimeMs == 0.0 ? 100.0 : cycleTimeMs, {});
    }

    if (scenarioName == "conveyor_counter") {
        // Ladder Diagram: part sensor pulses counted by CTU (PV=5) -> triggers BOX_FULL diverter
        std::vector<LadderRung> rungs;
        LadderRung r1;
        r1.branches = { {{ {LadderContact::Kind::NO, "%IX0.0"} }} };
        r1.coilKind = LadderRung::CoilKind::CounterUp;
        r1.targetTag = "C_PARTS";
        r1.presetMsOrPv = 5.0;
        r1.resetTag = "%IX0.1";
        rungs.push_back(r1);

        LadderRung r2;
        r2.branches = { {{ {LadderContact::Kind::NO, "C_PARTS.Q"} }} };
        r2.coilKind = LadderRung::CoilKind::Output;
        r2.targetTag = "%QX0.0";
        rungs.push_back(r2);

        std::vector<PlcInputEvent> evs;
        for (int p = 0; p < 5; ++p) {
            evs.push_back({p * 4 + 1, "%IX0.0", 1.0});
            evs.push_back({p * 4 + 2, "%IX0.0", 0.0});
        }
        return plc.runLadder(rungs, numScans ? numScans : 25, cycleTimeMs == 0.0 ? 20.0 : cycleTimeMs, evs);
    }

    if (scenarioName == "ladder_blocks") {
        // Two sensor pulses. LOAD preloads a batch; each rising edge starts a
        // part and each falling edge completes it. Downstream rungs see FB
        // outputs from this very scan, not from the preceding scan.
        using Coil = LadderRung::CoilKind;
        std::vector<LadderRung> rungs;
        auto add = [&](Coil kind, const char* tag, const char* input, double preset = 0.0,
                       const char* reset = "", const char* load = "") {
            LadderRung rung;
            rung.branches = {{{{LadderContact::Kind::NO, input}}}};
            rung.coilKind = kind;
            rung.targetTag = tag;
            rung.presetMsOrPv = preset;
            rung.resetTag = reset;
            rung.loadTag = load;
            rungs.push_back(rung);
        };
        add(Coil::TimerOff, "OffTimer", "X", 20);
        add(Coil::TimerOn, "OnTimer", "OffTimer.Q", 10);
        add(Coil::Pulse, "Pulse", "X", 10);
        add(Coil::RisingTrigger, "Up", "X");
        add(Coil::FallingTrigger, "Down", "X");
        add(Coil::CounterUp, "Started", "Up.Q", 2, "LOAD");
        add(Coil::CounterDown, "Parts", "Down.Q", 2, "", "LOAD");
        // Drive both inputs together to expose the two priorities.
        add(Coil::Sr, "SetWins", "X", 0, "X");
        add(Coil::Rs, "ResetWins", "X", 0, "X");
        add(Coil::Output, "BatchDone", "Parts.Q");
        // Sample both inputs at power-up; X is an idle sensor, not a missing
        // tag. Its first rising edge occurs on scan 1, after LOAD on scan 0.
        return plc.runLadder(rungs, numScans ? numScans : 7, cycleTimeMs == 0.0 ? 10.0 : cycleTimeMs,
                             {{0,"LOAD",1}, {0,"X",0}, {1,"LOAD",0}, {1,"X",1},
                              {2,"X",0}, {5,"X",1}, {6,"X",0}});
    }

    PlcRunResult bad;
    bad.error = "Escenario PLC desconocido: " + scenarioName + " (use motor_starter, tank_level, conveyor_counter o ladder_blocks)";
    return bad;
}

std::string plcResultToJson(const PlcRunResult& r) {
    using namespace curriculum::detail;
    std::ostringstream os;
    os << "{\"schema\":\"tec.plc-iec61131/1.0\",\"ok\":" << boolean(r.ok)
       << ",\"error\":" << q(r.error)
       << ",\"language\":" << q(r.language)
       << ",\"scansExecuted\":" << r.scansExecuted
       << ",\"cycleTimeMs\":" << num(r.cycleTimeMs)
       << ",\"totalTimeMs\":" << num(r.totalTimeMs)
       << ",\"finalVars\":{";
    bool first = true;
    for (const auto& [k, v] : r.finalVars) {
        if (!first) os << ",";
        first = false;
        os << q(k) << ":" << num(v);
    }
    os << "},\"timers\":{";
    first = true;
    for (const auto& [k, t] : r.timers) {
        if (!first) os << ",";
        first = false;
        os << q(k) << ":{\"q\":" << boolean(t.q) << ",\"etMs\":" << num(t.etMs) << ",\"ptMs\":" << num(t.ptMs) << "}";
    }
    os << "},\"counters\":{";
    first = true;
    for (const auto& [k, c] : r.counters) {
        if (!first) os << ",";
        first = false;
        os << q(k) << ":{\"q\":" << boolean(c.q) << ",\"cv\":" << c.cv << ",\"pv\":" << c.pv << "}";
    }
    os << "}}";
    return os.str();
}

} // namespace lab::control
