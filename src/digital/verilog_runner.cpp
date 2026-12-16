#include "digital/verilog_runner.h"
#include "curriculum/json_text.h"
#include "curriculum/sha256.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <limits>
#include <memory>
#include <queue>
#include <set>
#include <sstream>
#include <stdexcept>
#include <chrono>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace lab::digital {
namespace {

std::uint64_t widthMask(unsigned w) {
    if (w == 0) return 0;
    if (w >= 64) return ~std::uint64_t{0};
    return (std::uint64_t{1} << w) - 1u;
}

std::string trim(std::string s) {
    auto sp = [](unsigned char c) { return c <= ' '; };
    while (!s.empty() && sp(static_cast<unsigned char>(s.front()))) s.erase(s.begin());
    while (!s.empty() && sp(static_cast<unsigned char>(s.back()))) s.pop_back();
    return s;
}

std::string readTextFile(const std::filesystem::path& p) {
    std::ifstream ifs(p, std::ios::binary);
    if (!ifs) return {};
    std::ostringstream os;
    os << ifs.rdbuf();
    return os.str();
}

// Preprocesador: resuelve `timescale y `include recursivamente (profundidad máx. 8)
std::string preprocessVerilog(const std::string& src,
                              const std::filesystem::path& baseDir,
                              const std::map<std::string, std::string>& includeMap,
                              std::string& timescaleOut,
                              int depth = 0) {
    if (depth > 8) return {};
    std::ostringstream out;
    std::istringstream iss(src);
    std::string line;
    bool inBlockComment = false;
    while (std::getline(iss, line)) {
        // Quitar comentarios // y /* ... */ preservando strings
        std::string clean;
        bool inStr = false;
        for (std::size_t i = 0; i < line.size(); ++i) {
            if (inBlockComment) {
                if (i + 1 < line.size() && line[i] == '*' && line[i + 1] == '/') {
                    inBlockComment = false;
                    ++i;
                }
                continue;
            }
            if (line[i] == '"' && (i == 0 || line[i - 1] != '\\')) inStr = !inStr;
            if (!inStr && i + 1 < line.size() && line[i] == '/' && line[i + 1] == '/') break;
            if (!inStr && i + 1 < line.size() && line[i] == '/' && line[i + 1] == '*') {
                inBlockComment = true;
                ++i;
                continue;
            }
            clean.push_back(line[i]);
        }
        std::string tr = trim(clean);
        if (tr.rfind("`timescale", 0) == 0) {
            std::string rest = trim(tr.substr(10));
            auto slash = rest.find('/');
            timescaleOut = trim(slash == std::string::npos ? rest : rest.substr(0, slash));
            continue;
        }
        if (tr.rfind("`include", 0) == 0) {
            auto q1 = tr.find('"');
            auto q2 = (q1 != std::string::npos) ? tr.find('"', q1 + 1) : std::string::npos;
            if (q1 != std::string::npos && q2 != std::string::npos && q2 > q1 + 1) {
                const std::string incName = tr.substr(q1 + 1, q2 - q1 - 1);
                std::string incSrc;
                if (auto it = includeMap.find(incName); it != includeMap.end()) {
                    incSrc = it->second;
                } else if (!baseDir.empty()) {
                    std::filesystem::path p = baseDir / incName;
                    if (std::filesystem::exists(p)) incSrc = readTextFile(p);
                }
                if (!incSrc.empty()) {
                    out << preprocessVerilog(incSrc, baseDir, includeMap, timescaleOut, depth + 1) << "\n";
                }
            }
            continue;
        }
        if (!tr.empty() && tr[0] == '`') continue; // otras directivas ignoradas
        out << clean << "\n";
    }
    return out.str();
}

// ============================================================================
// Lexer Verilog
// ============================================================================

enum class VTokKind {
    Eof, Ident, SysIdent, Number, StringLit,
    LParen, RParen, LBracket, RBracket, LBrace, RBrace,
    Semi, Comma, Dot, Colon, Hash, At, Question,
    Assign, NonBlock, Eq, Neq, Lt, Le, Gt, Ge,
    AndAnd, OrOr, Bang, Tilde, Amp, Pipe, Caret,
    Plus, Minus, Star, Slash, Percent, Shl, Shr
};

struct VTok {
    VTokKind kind = VTokKind::Eof;
    std::string text;
    std::uint64_t num = 0;
    unsigned width = 32;
};

bool parseVerilogNumber(const std::string& tok, std::uint64_t& valOut, unsigned& widthOut) {
    auto tick = tok.find('\'');
    if (tick == std::string::npos) {
        std::string digits;
        for (char c : tok) if (c != '_') digits.push_back(c);
        try {
            valOut = std::stoull(digits, nullptr, 10);
            widthOut = 32;
            return true;
        } catch (...) {
            return false;
        }
    }
    widthOut = 32;
    if (tick > 0) {
        try { widthOut = static_cast<unsigned>(std::stoul(tok.substr(0, tick))); }
        catch (...) { widthOut = 32; }
    }
    if (tick + 1 >= tok.size()) return false;
    std::size_t idx = tick + 1;
    if (tok[idx] == 's' || tok[idx] == 'S') ++idx;
    if (idx >= tok.size()) return false;
    const char baseCh = static_cast<char>(std::tolower(static_cast<unsigned char>(tok[idx++])));
    int base = 10;
    if (baseCh == 'b') base = 2;
    else if (baseCh == 'o') base = 8;
    else if (baseCh == 'd') base = 10;
    else if (baseCh == 'h') base = 16;
    else return false;
    std::uint64_t v = 0;
    for (; idx < tok.size(); ++idx) {
        char c = tok[idx];
        if (c == '_') continue;
        int d = 0;
        if (c >= '0' && c <= '9') d = c - '0';
        else if (c >= 'a' && c <= 'f') d = 10 + (c - 'a');
        else if (c >= 'A' && c <= 'F') d = 10 + (c - 'A');
        else if (c == 'x' || c == 'X' || c == 'z' || c == 'Z') d = 0;
        else return false;
        v = v * static_cast<std::uint64_t>(base) + static_cast<std::uint64_t>(d);
    }
    valOut = v & widthMask(widthOut);
    return true;
}

std::vector<VTok> tokenizeVerilog(const std::string& src) {
    std::vector<VTok> out;
    std::size_t i = 0, n = src.size();
    while (i < n) {
        while (i < n && static_cast<unsigned char>(src[i]) <= ' ') ++i;
        if (i >= n) break;
        char c = src[i];
        if (c == '"') {
            std::string s;
            ++i;
            while (i < n && src[i] != '"') {
                if (src[i] == '\\' && i + 1 < n) {
                    ++i;
                    if (src[i] == 'n') s.push_back('\n');
                    else if (src[i] == 't') s.push_back('\t');
                    else s.push_back(src[i]);
                } else s.push_back(src[i]);
                ++i;
            }
            if (i < n && src[i] == '"') ++i;
            out.push_back({VTokKind::StringLit, s, 0, 0});
            continue;
        }
        if (c == '$') {
            std::size_t st = i++;
            while (i < n && (std::isalnum(static_cast<unsigned char>(src[i])) || src[i] == '_')) ++i;
            out.push_back({VTokKind::SysIdent, src.substr(st, i - st), 0, 0});
            continue;
        }
        if (std::isdigit(static_cast<unsigned char>(c)) || c == '\'') {
            std::size_t st = i;
            while (i < n && (std::isalnum(static_cast<unsigned char>(src[i])) || src[i] == '\'' || src[i] == '_')) ++i;
            std::string s = src.substr(st, i - st);
            std::uint64_t v = 0; unsigned w = 32;
            parseVerilogNumber(s, v, w);
            out.push_back({VTokKind::Number, s, v, w});
            continue;
        }
        if (std::isalpha(static_cast<unsigned char>(c)) || c == '_') {
            std::size_t st = i;
            while (i < n && (std::isalnum(static_cast<unsigned char>(src[i])) || src[i] == '_')) ++i;
            out.push_back({VTokKind::Ident, src.substr(st, i - st), 0, 0});
            continue;
        }
        auto two = [&](const char* sym, VTokKind k) -> bool {
            if (i + 1 < n && src[i] == sym[0] && src[i + 1] == sym[1]) {
                out.push_back({k, sym, 0, 0});
                i += 2;
                return true;
            }
            return false;
        };
        if (two("<=", VTokKind::Le)) continue;
        if (two(">=", VTokKind::Ge)) continue;
        if (two("==", VTokKind::Eq)) continue;
        if (two("!=", VTokKind::Neq)) continue;
        if (two("&&", VTokKind::AndAnd)) continue;
        if (two("||", VTokKind::OrOr)) continue;
        if (two("<<", VTokKind::Shl)) continue;
        if (two(">>", VTokKind::Shr)) continue;
        // === y !== tratados como == y !=
        if (i + 2 < n && src[i] == '=' && src[i + 1] == '=' && src[i + 2] == '=') {
            out.push_back({VTokKind::Eq, "===", 0, 0}); i += 3; continue;
        }
        if (i + 2 < n && src[i] == '!' && src[i + 1] == '=' && src[i + 2] == '=') {
            out.push_back({VTokKind::Neq, "!==", 0, 0}); i += 3; continue;
        }
        VTokKind k = VTokKind::Eof;
        switch (c) {
            case '(': k = VTokKind::LParen; break;
            case ')': k = VTokKind::RParen; break;
            case '[': k = VTokKind::LBracket; break;
            case ']': k = VTokKind::RBracket; break;
            case '{': k = VTokKind::LBrace; break;
            case '}': k = VTokKind::RBrace; break;
            case ';': k = VTokKind::Semi; break;
            case ',': k = VTokKind::Comma; break;
            case '.': k = VTokKind::Dot; break;
            case ':': k = VTokKind::Colon; break;
            case '#': k = VTokKind::Hash; break;
            case '@': k = VTokKind::At; break;
            case '?': k = VTokKind::Question; break;
            case '=': k = VTokKind::Assign; break;
            case '<': k = VTokKind::Lt; break;
            case '>': k = VTokKind::Gt; break;
            case '!': k = VTokKind::Bang; break;
            case '~': k = VTokKind::Tilde; break;
            case '&': k = VTokKind::Amp; break;
            case '|': k = VTokKind::Pipe; break;
            case '^': k = VTokKind::Caret; break;
            case '+': k = VTokKind::Plus; break;
            case '-': k = VTokKind::Minus; break;
            case '*': k = VTokKind::Star; break;
            case '/': k = VTokKind::Slash; break;
            case '%': k = VTokKind::Percent; break;
            default: ++i; continue;
        }
        out.push_back({k, std::string(1, c), 0, 0});
        ++i;
    }
    out.push_back({VTokKind::Eof, "", 0, 0});
    return out;
}

// ============================================================================
// AST Verilog
// ============================================================================

struct VExpr {
    enum class Kind { Num, Var, Index, Slice, Concat, Unary, Binary, Ternary, Str, Time } kind = Kind::Num;
    std::uint64_t num = 0;
    unsigned width = 32;
    std::string name;
    VTokKind op = VTokKind::Eof;
    std::unique_ptr<VExpr> a, b, c;
    std::vector<std::unique_ptr<VExpr>> parts;
};

struct VStmt {
    enum class Kind { Empty, Block, Assign, Delay, If, Repeat, While, Case, SysCall } kind = Kind::Empty;
    bool nonBlocking = false;
    std::string lhs;
    std::unique_ptr<VExpr> lhsIdx;
    std::unique_ptr<VExpr> expr;
    std::uint64_t delay = 0;
    std::unique_ptr<VStmt> thenStmt, elseStmt;
    std::vector<std::unique_ptr<VStmt>> stmts;
    std::vector<std::pair<std::unique_ptr<VExpr>, std::unique_ptr<VStmt>>> caseItems;
    std::unique_ptr<VStmt> defaultStmt;
    std::string sysName;
    std::vector<std::unique_ptr<VExpr>> sysArgs;
};

struct VSignalDecl {
    std::string name;
    std::string dir; // "input" | "output" | ""
    std::string kind = "wire"; // "wire" | "reg"
    unsigned hi = 0, lo = 0;
    unsigned width() const { return (hi >= lo) ? (hi - lo + 1) : (lo - hi + 1); }
};

struct VAlwaysBlock {
    bool isClockDelay = false;
    std::uint64_t clockDelay = 0;
    bool isComb = false;
    std::vector<std::pair<std::string, bool>> edges; // (signal, isPosedge)
    std::unique_ptr<VStmt> body;
};

struct VAssign {
    std::string lhs;
    std::unique_ptr<VExpr> rhs;
};

struct VInst {
    std::string moduleType;
    std::string instName;
    std::vector<std::pair<std::string, std::string>> portMap; // (portName, parentSig)
};

struct VModule {
    std::string name;
    std::vector<std::string> portOrder;
    std::vector<VSignalDecl> decls;
    std::vector<VAssign> assigns;
    std::vector<VAlwaysBlock> alwaysBlocks;
    std::vector<std::unique_ptr<VStmt>> initials;
    std::vector<VInst> instances;
    std::vector<std::pair<std::string, std::uint64_t>> params;
};

class VParser {
public:
    explicit VParser(const std::vector<VTok>& t) : toks_(t) {}

    bool parseAll(std::vector<VModule>& mods, std::string& err) {
        while (!is(VTokKind::Eof)) {
            if (isIdent("module")) {
                VModule m;
                if (!parseModule(m, err)) return false;
                mods.push_back(std::move(m));
            } else {
                advance();
            }
        }
        if (mods.empty()) {
            err = "No se encontro ninguna declaracion 'module' en el archivo Verilog";
            return false;
        }
        return true;
    }

private:
    const std::vector<VTok>& toks_;
    std::size_t pos_ = 0;

    const VTok& peek(std::size_t off = 0) const {
        return toks_[std::min(pos_ + off, toks_.size() - 1)];
    }
    const VTok& advance() {
        const VTok& t = peek();
        if (pos_ + 1 < toks_.size()) ++pos_;
        return t;
    }
    bool is(VTokKind k) const { return peek().kind == k; }
    bool isIdent(const char* s) const { return peek().kind == VTokKind::Ident && peek().text == s; }
    bool match(VTokKind k) { if (is(k)) { advance(); return true; } return false; }

    bool parseRange(unsigned& hi, unsigned& lo) {
        hi = 0; lo = 0;
        if (!match(VTokKind::LBracket)) return true;
        hi = static_cast<unsigned>(advance().num);
        match(VTokKind::Colon);
        lo = static_cast<unsigned>(advance().num);
        match(VTokKind::RBracket);
        return true;
    }

    bool parseModule(VModule& m, std::string& err) {
        advance(); // module
        if (!is(VTokKind::Ident)) { err = "Se esperaba nombre de modulo"; return false; }
        m.name = advance().text;
        // Parámetros opcionales #(...)
        if (match(VTokKind::Hash) && match(VTokKind::LParen)) {
            int depth = 1;
            while (!is(VTokKind::Eof) && depth > 0) {
                if (is(VTokKind::LParen)) ++depth;
                else if (is(VTokKind::RParen)) --depth;
                advance();
            }
        }
        if (match(VTokKind::LParen)) {
            while (!is(VTokKind::Eof) && !is(VTokKind::RParen)) {
                if (isIdent("input") || isIdent("output") || isIdent("inout")) {
                    std::string dir = advance().text;
                    std::string kind = "wire";
                    if (isIdent("wire") || isIdent("reg")) kind = advance().text;
                    unsigned hi = 0, lo = 0;
                    parseRange(hi, lo);
                    if (is(VTokKind::Ident)) {
                        std::string nm = advance().text;
                        m.portOrder.push_back(nm);
                        m.decls.push_back({nm, dir, kind, hi, lo});
                    }
                } else if (is(VTokKind::Ident)) {
                    m.portOrder.push_back(advance().text);
                } else {
                    advance();
                }
                match(VTokKind::Comma);
            }
            match(VTokKind::RParen);
        }
        match(VTokKind::Semi);

        while (!is(VTokKind::Eof) && !isIdent("endmodule")) {
            if (isIdent("input") || isIdent("output") || isIdent("inout") || isIdent("wire") || isIdent("reg")) {
                std::string dir;
                std::string kind = "wire";
                if (isIdent("input") || isIdent("output") || isIdent("inout")) dir = advance().text;
                if (isIdent("wire") || isIdent("reg")) kind = advance().text;
                if (isIdent("signed")) advance();
                unsigned hi = 0, lo = 0;
                parseRange(hi, lo);
                while (is(VTokKind::Ident)) {
                    std::string nm = advance().text;
                    // Actualizar decl existente si ya venía en lista de puertos
                    bool updated = false;
                    for (auto& d : m.decls) {
                        if (d.name == nm) {
                            if (!dir.empty()) d.dir = dir;
                            d.kind = kind; d.hi = hi; d.lo = lo;
                            updated = true; break;
                        }
                    }
                    if (!updated) m.decls.push_back({nm, dir, kind, hi, lo});
                    if (match(VTokKind::Assign)) {
                        // Inicialización inline reg x = 0; ignorar rhs o descartar
                        parseExpr();
                    }
                    if (!match(VTokKind::Comma)) break;
                }
                match(VTokKind::Semi);
            } else if (isIdent("assign")) {
                advance();
                if (!is(VTokKind::Ident)) { err = "Se esperaba senal en assign"; return false; }
                std::string lhs = advance().text;
                match(VTokKind::Assign);
                auto rhs = parseExpr();
                match(VTokKind::Semi);
                m.assigns.push_back({lhs, std::move(rhs)});
            } else if (isIdent("initial")) {
                advance();
                m.initials.push_back(parseStmt());
            } else if (isIdent("always")) {
                advance();
                VAlwaysBlock ab;
                if (match(VTokKind::Hash)) {
                    ab.isClockDelay = true;
                    ab.clockDelay = advance().num;
                    ab.body = parseStmt();
                } else if (match(VTokKind::At)) {
                    if (match(VTokKind::LParen)) {
                        if (match(VTokKind::Star)) {
                            ab.isComb = true;
                        } else {
                            while (!is(VTokKind::Eof) && !is(VTokKind::RParen)) {
                                if (isIdent("posedge")) {
                                    advance();
                                    if (is(VTokKind::Ident)) ab.edges.push_back({advance().text, true});
                                } else if (isIdent("negedge")) {
                                    advance();
                                    if (is(VTokKind::Ident)) ab.edges.push_back({advance().text, false});
                                } else if (isIdent("or") || is(VTokKind::Comma)) {
                                    advance();
                                } else {
                                    ab.isComb = true;
                                    advance();
                                }
                            }
                        }
                        match(VTokKind::RParen);
                    } else if (match(VTokKind::Star)) {
                        ab.isComb = true;
                    }
                    ab.body = parseStmt();
                } else {
                    ab.isComb = true;
                    ab.body = parseStmt();
                }
                m.alwaysBlocks.push_back(std::move(ab));
            } else if (isIdent("parameter") || isIdent("localparam")) {
                advance();
                if (isIdent("integer") || isIdent("reg") || isIdent("wire")) advance();
                if (isIdent("signed")) advance();
                unsigned hi = 0, lo = 0;
                parseRange(hi, lo);
                while (!is(VTokKind::Eof) && !is(VTokKind::Semi)) {
                    if (is(VTokKind::Ident)) {
                        std::string pName = advance().text;
                        if (match(VTokKind::Assign)) {
                            std::uint64_t val = 0;
                            if (is(VTokKind::Number)) val = advance().num;
                            else if (is(VTokKind::Ident)) {
                                const std::string refNm = advance().text;
                                for (const auto& [k, pv] : m.params) if (k == refNm) { val = pv; break; }
                            }
                            bool found = false;
                            for (auto& [k, pv] : m.params) if (k == pName) { pv = val; found = true; break; }
                            if (!found) m.params.emplace_back(pName, val);
                        }
                    } else {
                        advance();
                    }
                    match(VTokKind::Comma);
                }
                match(VTokKind::Semi);
            } else if (isIdent("integer")) {
                advance();
                while (is(VTokKind::Ident)) {
                    std::string nm = advance().text;
                    m.decls.push_back({nm, "", "reg", 31, 0});
                    if (match(VTokKind::Assign)) parseExpr();
                    if (!match(VTokKind::Comma)) break;
                }
                match(VTokKind::Semi);
            } else if (is(VTokKind::Ident) && peek(1).kind == VTokKind::Ident && peek(2).kind == VTokKind::LParen) {
                // Instanciación de módulo: ModType instName (.port(sig), ...);
                VInst inst;
                inst.moduleType = advance().text;
                inst.instName = advance().text;
                match(VTokKind::LParen);
                int positionalIdx = 0;
                while (!is(VTokKind::Eof) && !is(VTokKind::RParen)) {
                    if (match(VTokKind::Dot)) {
                        std::string portNm = advance().text;
                        match(VTokKind::LParen);
                        std::string sigNm = is(VTokKind::Ident) ? advance().text : "";
                        while (!is(VTokKind::Eof) && !is(VTokKind::RParen)) advance();
                        match(VTokKind::RParen);
                        inst.portMap.push_back({portNm, sigNm});
                    } else if (is(VTokKind::Ident)) {
                        inst.portMap.push_back({"#" + std::to_string(positionalIdx++), advance().text});
                    } else {
                        advance();
                    }
                    match(VTokKind::Comma);
                }
                match(VTokKind::RParen);
                match(VTokKind::Semi);
                m.instances.push_back(std::move(inst));
            } else {
                advance();
            }
        }
        if (isIdent("endmodule")) advance();
        return true;
    }

    std::unique_ptr<VStmt> parseStmt() {
        auto s = std::make_unique<VStmt>();
        if (match(VTokKind::Semi)) return s;
        if (isIdent("begin")) {
            advance();
            if (match(VTokKind::Colon) && is(VTokKind::Ident)) advance();
            s->kind = VStmt::Kind::Block;
            while (!is(VTokKind::Eof) && !isIdent("end")) {
                s->stmts.push_back(parseStmt());
            }
            if (isIdent("end")) advance();
            return s;
        }
        if (match(VTokKind::Hash)) {
            s->kind = VStmt::Kind::Delay;
            s->delay = advance().num;
            if (!match(VTokKind::Semi) && !isIdent("end") && !is(VTokKind::Eof)) {
                s->thenStmt = parseStmt();
            }
            return s;
        }
        if (isIdent("if")) {
            advance();
            s->kind = VStmt::Kind::If;
            match(VTokKind::LParen);
            s->expr = parseExpr();
            match(VTokKind::RParen);
            s->thenStmt = parseStmt();
            if (isIdent("else")) {
                advance();
                s->elseStmt = parseStmt();
            }
            return s;
        }
        if (isIdent("repeat")) {
            advance();
            s->kind = VStmt::Kind::Repeat;
            match(VTokKind::LParen);
            s->expr = parseExpr();
            match(VTokKind::RParen);
            s->thenStmt = parseStmt();
            return s;
        }
        if (isIdent("while")) {
            advance();
            s->kind = VStmt::Kind::While;
            match(VTokKind::LParen);
            s->expr = parseExpr();
            match(VTokKind::RParen);
            s->thenStmt = parseStmt();
            return s;
        }
        if (isIdent("for")) {
            advance();
            s->kind = VStmt::Kind::Block;
            match(VTokKind::LParen);
            auto initSt = parseStmt();
            auto condExpr = parseExpr();
            match(VTokKind::Semi);
            auto stepSt = parseStmt();
            match(VTokKind::RParen);
            auto bodySt = parseStmt();
            auto loopBody = std::make_unique<VStmt>();
            loopBody->kind = VStmt::Kind::Block;
            loopBody->stmts.push_back(std::move(bodySt));
            loopBody->stmts.push_back(std::move(stepSt));
            auto wh = std::make_unique<VStmt>();
            wh->kind = VStmt::Kind::While;
            wh->expr = std::move(condExpr);
            wh->thenStmt = std::move(loopBody);
            s->stmts.push_back(std::move(initSt));
            s->stmts.push_back(std::move(wh));
            return s;
        }
        if (isIdent("case")) {
            advance();
            s->kind = VStmt::Kind::Case;
            match(VTokKind::LParen);
            s->expr = parseExpr();
            match(VTokKind::RParen);
            while (!is(VTokKind::Eof) && !isIdent("endcase")) {
                if (isIdent("default")) {
                    advance();
                    match(VTokKind::Colon);
                    s->defaultStmt = parseStmt();
                } else {
                    auto pat = parseExpr();
                    match(VTokKind::Colon);
                    auto body = parseStmt();
                    s->caseItems.push_back({std::move(pat), std::move(body)});
                }
            }
            if (isIdent("endcase")) advance();
            return s;
        }
        if (is(VTokKind::SysIdent)) {
            s->kind = VStmt::Kind::SysCall;
            s->sysName = advance().text;
            if (match(VTokKind::LParen)) {
                while (!is(VTokKind::Eof) && !is(VTokKind::RParen)) {
                    s->sysArgs.push_back(parseExpr());
                    if (!match(VTokKind::Comma)) break;
                }
                match(VTokKind::RParen);
            }
            match(VTokKind::Semi);
            return s;
        }
        if (is(VTokKind::Ident)) {
            s->kind = VStmt::Kind::Assign;
            s->lhs = advance().text;
            if (match(VTokKind::LBracket)) {
                s->lhsIdx = parseExpr();
                match(VTokKind::RBracket);
            }
            if (match(VTokKind::Le)) s->nonBlocking = true;
            else match(VTokKind::Assign);
            s->expr = parseExpr();
            match(VTokKind::Semi);
            return s;
        }
        advance();
        return s;
    }

    std::unique_ptr<VExpr> parseExpr() { return parseTernary(); }
    std::unique_ptr<VExpr> parseTernary() {
        auto c = parseLogOr();
        if (match(VTokKind::Question)) {
            auto t = std::make_unique<VExpr>();
            t->kind = VExpr::Kind::Ternary;
            t->a = std::move(c);
            t->b = parseExpr();
            match(VTokKind::Colon);
            t->c = parseExpr();
            return t;
        }
        return c;
    }
    std::unique_ptr<VExpr> parseLogOr() {
        auto l = parseLogAnd();
        while (match(VTokKind::OrOr)) {
            auto n = std::make_unique<VExpr>();
            n->kind = VExpr::Kind::Binary; n->op = VTokKind::OrOr; n->a = std::move(l); n->b = parseLogAnd(); l = std::move(n);
        }
        return l;
    }
    std::unique_ptr<VExpr> parseLogAnd() {
        auto l = parseBitOr();
        while (match(VTokKind::AndAnd)) {
            auto n = std::make_unique<VExpr>();
            n->kind = VExpr::Kind::Binary; n->op = VTokKind::AndAnd; n->a = std::move(l); n->b = parseBitOr(); l = std::move(n);
        }
        return l;
    }
    std::unique_ptr<VExpr> parseBitOr() {
        auto l = parseBitXor();
        while (match(VTokKind::Pipe)) {
            auto n = std::make_unique<VExpr>();
            n->kind = VExpr::Kind::Binary; n->op = VTokKind::Pipe; n->a = std::move(l); n->b = parseBitXor(); l = std::move(n);
        }
        return l;
    }
    std::unique_ptr<VExpr> parseBitXor() {
        auto l = parseBitAnd();
        while (match(VTokKind::Caret)) {
            auto n = std::make_unique<VExpr>();
            n->kind = VExpr::Kind::Binary; n->op = VTokKind::Caret; n->a = std::move(l); n->b = parseBitAnd(); l = std::move(n);
        }
        return l;
    }
    std::unique_ptr<VExpr> parseBitAnd() {
        auto l = parseEq();
        while (match(VTokKind::Amp)) {
            auto n = std::make_unique<VExpr>();
            n->kind = VExpr::Kind::Binary; n->op = VTokKind::Amp; n->a = std::move(l); n->b = parseEq(); l = std::move(n);
        }
        return l;
    }
    std::unique_ptr<VExpr> parseEq() {
        auto l = parseRel();
        while (is(VTokKind::Eq) || is(VTokKind::Neq)) {
            auto op = advance().kind;
            auto n = std::make_unique<VExpr>();
            n->kind = VExpr::Kind::Binary; n->op = op; n->a = std::move(l); n->b = parseRel(); l = std::move(n);
        }
        return l;
    }
    std::unique_ptr<VExpr> parseRel() {
        auto l = parseShift();
        while (is(VTokKind::Lt) || is(VTokKind::Le) || is(VTokKind::Gt) || is(VTokKind::Ge)) {
            auto op = advance().kind;
            auto n = std::make_unique<VExpr>();
            n->kind = VExpr::Kind::Binary; n->op = op; n->a = std::move(l); n->b = parseShift(); l = std::move(n);
        }
        return l;
    }
    std::unique_ptr<VExpr> parseShift() {
        auto l = parseAdd();
        while (is(VTokKind::Shl) || is(VTokKind::Shr)) {
            auto op = advance().kind;
            auto n = std::make_unique<VExpr>();
            n->kind = VExpr::Kind::Binary; n->op = op; n->a = std::move(l); n->b = parseAdd(); l = std::move(n);
        }
        return l;
    }
    std::unique_ptr<VExpr> parseAdd() {
        auto l = parseMul();
        while (is(VTokKind::Plus) || is(VTokKind::Minus)) {
            auto op = advance().kind;
            auto n = std::make_unique<VExpr>();
            n->kind = VExpr::Kind::Binary; n->op = op; n->a = std::move(l); n->b = parseMul(); l = std::move(n);
        }
        return l;
    }
    std::unique_ptr<VExpr> parseMul() {
        auto l = parseUnary();
        while (is(VTokKind::Star) || is(VTokKind::Slash) || is(VTokKind::Percent)) {
            auto op = advance().kind;
            auto n = std::make_unique<VExpr>();
            n->kind = VExpr::Kind::Binary; n->op = op; n->a = std::move(l); n->b = parseUnary(); l = std::move(n);
        }
        return l;
    }
    std::unique_ptr<VExpr> parseUnary() {
        if (is(VTokKind::Tilde) || is(VTokKind::Bang) || is(VTokKind::Minus) || is(VTokKind::Plus)) {
            auto op = advance().kind;
            auto n = std::make_unique<VExpr>();
            n->kind = VExpr::Kind::Unary; n->op = op; n->a = parseUnary();
            return n;
        }
        return parsePrimary();
    }
    std::unique_ptr<VExpr> parsePrimary() {
        auto e = std::make_unique<VExpr>();
        if (is(VTokKind::Number)) {
            const VTok t = advance();
            e->kind = VExpr::Kind::Num; e->num = t.num; e->width = t.width;
            return e;
        }
        if (is(VTokKind::StringLit)) {
            e->kind = VExpr::Kind::Str; e->name = advance().text;
            return e;
        }
        if (is(VTokKind::SysIdent)) {
            const std::string sn = advance().text;
            e->kind = (sn == "$time") ? VExpr::Kind::Time : VExpr::Kind::Num;
            e->name = sn;
            return e;
        }
        if (match(VTokKind::LParen)) {
            auto inner = parseExpr();
            match(VTokKind::RParen);
            return inner;
        }
        if (match(VTokKind::LBrace)) {
            e->kind = VExpr::Kind::Concat;
            while (!is(VTokKind::Eof) && !is(VTokKind::RBrace)) {
                e->parts.push_back(parseExpr());
                if (!match(VTokKind::Comma)) break;
            }
            match(VTokKind::RBrace);
            return e;
        }
        if (is(VTokKind::Ident)) {
            std::string nm = advance().text;
            if (match(VTokKind::LBracket)) {
                auto i1 = parseExpr();
                if (match(VTokKind::Colon)) {
                    auto i2 = parseExpr();
                    match(VTokKind::RBracket);
                    e->kind = VExpr::Kind::Slice; e->name = nm; e->a = std::move(i1); e->b = std::move(i2);
                } else {
                    match(VTokKind::RBracket);
                    e->kind = VExpr::Kind::Index; e->name = nm; e->a = std::move(i1);
                }
                return e;
            }
            e->kind = VExpr::Kind::Var; e->name = nm;
            return e;
        }
        advance();
        return e;
    }
};

// ============================================================================
// Runtime de Simulación Event-Driven con Instanciación Jerárquica y NBA <=
// ============================================================================

struct SigState {
    std::uint64_t val = 0;
    std::uint64_t prevVal = 0;
    unsigned width = 1;
    std::string kind = "wire";
    VcdSignal wave;
};

struct InstRuntime {
    std::string prefix; // "" para top, "uut." para instancia
    const VModule* mod = nullptr;
    std::map<std::string, std::string> portAlias; // local port -> global signal key
};

class VerilogSimulator {
public:
    VerilogSimResult run(const std::vector<VModule>& mods, const std::string& timescale, std::uint64_t maxSimTime) {
        VerilogSimResult res;
        res.timescale = timescale.empty() ? "1ns" : timescale;
        for (const auto& m : mods) modMap_[m.name] = &m;

        // Elegir módulo top (el que no es instanciado por ningún otro, o el último)
        std::set<std::string> instantiated;
        for (const auto& m : mods) {
            for (const auto& inst : m.instances) instantiated.insert(inst.moduleType);
        }
        const VModule* top = &mods.back();
        for (const auto& m : mods) {
            if (!instantiated.contains(m.name)) top = &m;
        }
        res.topModule = top->name;

        instantiate("", top, {});
        recordAllVcd(0);

        // Registrar generadores de reloj (always #delay ...)
        struct ClockGen {
            std::size_t instIdx = 0;
            const VAlwaysBlock* blk = nullptr;
            std::uint64_t nextTime = 0;
        };
        std::vector<ClockGen> clocks;
        for (std::size_t ii = 0; ii < insts_.size(); ++ii) {
            for (const auto& ab : insts_[ii].mod->alwaysBlocks) {
                if (ab.isClockDelay && ab.clockDelay > 0) {
                    clocks.push_back({ii, &ab, ab.clockDelay});
                }
            }
        }

        // Ejecutar initial blocks con paso temporal explícito (coroutina por lista plana de pasos)
        struct InitThread {
            std::size_t instIdx = 0;
            std::vector<const VStmt*> queue;
            std::uint64_t wakeTime = 0;
            bool done = false;
        };
        std::vector<InitThread> threads;
        auto flattenStmt = [&](auto& self, const VStmt* st, std::vector<const VStmt*>& out) -> void {
            if (!st) return;
            if (st->kind == VStmt::Kind::Block) {
                for (const auto& ch : st->stmts) self(self, ch.get(), out);
            } else {
                out.push_back(st);
            }
        };
        for (std::size_t ii = 0; ii < insts_.size(); ++ii) {
            for (const auto& ini : insts_[ii].mod->initials) {
                InitThread th;
                th.instIdx = ii;
                flattenStmt(flattenStmt, ini.get(), th.queue);
                threads.push_back(std::move(th));
            }
        }

        // Estado de monitor ($monitor)
        bool hasMonitor = false;
        std::size_t monitorInst = 0;
        const VStmt* monitorStmt = nullptr;

        auto evalCombAndAssigns = [&]() {
            for (int iter = 0; iter < 16; ++iter) {
                bool changed = false;
                for (std::size_t ii = 0; ii < insts_.size(); ++ii) {
                    const auto& inst = insts_[ii];
                    for (const auto& a : inst.mod->assigns) {
                        std::string k = resolveKey(ii, a.lhs);
                        auto& s = sigs_[k];
                        std::uint64_t nv = evalExpr(ii, a.rhs.get()).first & widthMask(s.width);
                        if (nv != s.val) { s.val = nv; changed = true; }
                    }
                    for (const auto& ab : inst.mod->alwaysBlocks) {
                        if (ab.isComb && ab.body) {
                            std::vector<std::pair<std::string, std::uint64_t>> nbas;
                            execProcStmt(ii, ab.body.get(), nbas, res, hasMonitor, monitorInst, monitorStmt);
                            for (const auto& [k, v] : nbas) {
                                auto& s = sigs_[k];
                                std::uint64_t nv = v & widthMask(s.width);
                                if (nv != s.val) { s.val = nv; changed = true; }
                            }
                        }
                    }
                }
                if (!changed) break;
            }
        };

        auto triggerEdgesAndCommit = [&]() {
            // Evaluar todos los bloques always @(posedge/negedge ...) que hayan tenido flanco
            std::vector<std::pair<std::string, std::uint64_t>> allNbas;
            for (std::size_t ii = 0; ii < insts_.size(); ++ii) {
                for (const auto& ab : insts_[ii].mod->alwaysBlocks) {
                    if (ab.isClockDelay || ab.isComb || !ab.body) continue;
                    bool triggered = false;
                    for (const auto& [sigNm, isPos] : ab.edges) {
                        const std::string k = resolveKey(ii, sigNm);
                        const auto& s = sigs_[k];
                        const bool prevBit = (s.prevVal & 1u) != 0;
                        const bool curBit = (s.val & 1u) != 0;
                        if (isPos && !prevBit && curBit) triggered = true;
                        if (!isPos && prevBit && !curBit) triggered = true;
                    }
                    if (triggered) {
                        execProcStmt(ii, ab.body.get(), allNbas, res, hasMonitor, monitorInst, monitorStmt);
                    }
                }
            }
            // Commit auténtico IEEE 1364 NBA (en orden de aparición: el último gana)
            for (const auto& [k, v] : allNbas) {
                auto& s = sigs_[k];
                s.val = v & widthMask(s.width);
            }
            evalCombAndAssigns();
        };

        auto snapshotPrev = [&]() {
            for (auto& [_, s] : sigs_) s.prevVal = s.val;
        };

        auto stepThreadAtTime = [&](InitThread& th, std::uint64_t t) {
            std::vector<std::pair<std::string, std::uint64_t>> nbas;
            int guard = 0;
            while (!th.queue.empty() && !finished_ && guard++ < 50000) {
                const VStmt* st = th.queue.front();
                th.queue.erase(th.queue.begin());
                if (!st) continue;
                if (st->kind == VStmt::Kind::Delay) {
                    th.wakeTime = t + st->delay;
                    if (st->thenStmt) {
                        std::vector<const VStmt*> sub;
                        flattenStmt(flattenStmt, st->thenStmt.get(), sub);
                        th.queue.insert(th.queue.begin(), sub.begin(), sub.end());
                    }
                    break;
                }
                if (st->kind == VStmt::Kind::Repeat) {
                    const std::uint64_t cnt = std::min<std::uint64_t>(evalExpr(th.instIdx, st->expr.get()).first, 2000);
                    if (cnt > 0 && st->thenStmt) {
                        std::vector<const VStmt*> bodyFlat;
                        flattenStmt(flattenStmt, st->thenStmt.get(), bodyFlat);
                        std::vector<const VStmt*> expanded;
                        expanded.reserve(bodyFlat.size() * static_cast<std::size_t>(cnt));
                        for (std::uint64_t r = 0; r < cnt; ++r) {
                            expanded.insert(expanded.end(), bodyFlat.begin(), bodyFlat.end());
                        }
                        th.queue.insert(th.queue.begin(), expanded.begin(), expanded.end());
                    }
                    continue;
                }
                if (st->kind == VStmt::Kind::While) {
                    if (evalExpr(th.instIdx, st->expr.get()).first != 0 && st->thenStmt) {
                        std::vector<const VStmt*> sub;
                        flattenStmt(flattenStmt, st->thenStmt.get(), sub);
                        sub.push_back(st);
                        th.queue.insert(th.queue.begin(), sub.begin(), sub.end());
                    }
                    continue;
                }
                if (st->kind == VStmt::Kind::If) {
                    const bool cond = evalExpr(th.instIdx, st->expr.get()).first != 0;
                    const VStmt* chosen = cond ? st->thenStmt.get() : st->elseStmt.get();
                    if (chosen) {
                        std::vector<const VStmt*> sub;
                        flattenStmt(flattenStmt, chosen, sub);
                        th.queue.insert(th.queue.begin(), sub.begin(), sub.end());
                    }
                    continue;
                }
                execProcStmt(th.instIdx, st, nbas, res, hasMonitor, monitorInst, monitorStmt);
            }
            for (const auto& [k, v] : nbas) {
                auto& s = sigs_[k];
                s.val = v & widthMask(s.width);
            }
            if (th.queue.empty()) th.done = true;
        };

        // Bucle principal de tiempo discreto
        now_ = 0;
        std::size_t eventGuard = 0;
        while (!finished_ && now_ <= maxSimTime && eventGuard++ < 200000) {
            snapshotPrev();
            bool anyAction = false;
            for (auto& cg : clocks) {
                if (cg.nextTime == now_) {
                    std::vector<std::pair<std::string, std::uint64_t>> nbas;
                    execProcStmt(cg.instIdx, cg.blk->body.get(), nbas, res, hasMonitor, monitorInst, monitorStmt);
                    for (const auto& [k, v] : nbas) {
                        auto& s = sigs_[k];
                        s.val = v & widthMask(s.width);
                    }
                    cg.nextTime += cg.blk->clockDelay;
                    anyAction = true;
                }
            }
            for (auto& th : threads) {
                if (!th.done && th.wakeTime == now_) {
                    stepThreadAtTime(th, now_);
                    anyAction = true;
                }
            }
            if (anyAction) {
                evalCombAndAssigns();
                triggerEdgesAndCommit();
                recordAllVcd(now_);
                if (hasMonitor && monitorStmt) {
                    formatAndLog(monitorInst, monitorStmt, res);
                }
            }
            if (finished_) break;

            // Calcular próximo instante de evento
            std::uint64_t nextT = maxSimTime + 1;
            bool anyPendingThread = false;
            for (const auto& th : threads) {
                if (!th.done) {
                    anyPendingThread = true;
                    nextT = std::min(nextT, th.wakeTime);
                }
            }
            if (!anyPendingThread) break;
            for (const auto& cg : clocks) {
                nextT = std::min(nextT, cg.nextTime);
            }
            if (nextT <= now_) nextT = now_ + 1;
            if (nextT > maxSimTime) break;
            now_ = nextT;
        }

        res.endTime = now_;
        res.finished = finished_;
        for (const auto& [k, s] : sigs_) {
            res.finalSignals[k] = s.val;
            res.signalWidths[k] = s.width;
            res.trace.channels.push_back(s.wave);
        }
        res.trace.timescale = res.timescale;
        res.trace.endTime = now_;
        res.vcdText = res.trace.serialize();
        res.ok = true;
        return res;
    }

private:
    std::map<std::string, const VModule*> modMap_;
    std::vector<InstRuntime> insts_;
    std::map<std::string, SigState> sigs_;
    std::uint64_t now_ = 0;
    bool finished_ = false;

    void instantiate(const std::string& prefix,
                     const VModule* mod,
                     const std::map<std::string, std::string>& portBindings) {
        InstRuntime rt;
        rt.prefix = prefix;
        rt.mod = mod;
        rt.portAlias = portBindings;
        const std::size_t myIdx = insts_.size();
        insts_.push_back(std::move(rt));

        for (const auto& d : mod->decls) {
            if (insts_[myIdx].portAlias.count(d.name)) continue;
            const std::string key = prefix + d.name;
            SigState st;
            st.width = std::clamp(d.width(), 1u, 64u);
            st.kind = d.kind;
            st.wave.name = key;
            st.wave.width = st.width;
            st.wave.type = d.kind;
            sigs_[key] = std::move(st);
        }
        for (const auto& sub : mod->instances) {
            auto it = modMap_.find(sub.moduleType);
            if (it == modMap_.end()) continue;
            const VModule* childMod = it->second;
            std::map<std::string, std::string> childBind;
            for (const auto& [pNm, parentSig] : sub.portMap) {
                std::string resolvedPort = pNm;
                if (!pNm.empty() && pNm[0] == '#') {
                    const std::size_t idx = static_cast<std::size_t>(std::stoul(pNm.substr(1)));
                    if (idx < childMod->portOrder.size()) resolvedPort = childMod->portOrder[idx];
                }
                childBind[resolvedPort] = resolveKey(myIdx, parentSig);
            }
            instantiate(prefix + sub.instName + ".", childMod, childBind);
        }
    }

    std::string resolveKey(std::size_t instIdx, const std::string& local) const {
        const auto& rt = insts_[instIdx];
        if (auto it = rt.portAlias.find(local); it != rt.portAlias.end()) return it->second;
        return rt.prefix + local;
    }

    void recordAllVcd(std::uint64_t t) {
        for (auto& [_, s] : sigs_) {
            s.wave.record(t, binary(s.val, s.width));
        }
    }

    std::pair<std::uint64_t, unsigned> evalExpr(std::size_t instIdx, const VExpr* e) const {
        if (!e) return {0, 1};
        switch (e->kind) {
            case VExpr::Kind::Num: return {e->num & widthMask(e->width), e->width};
            case VExpr::Kind::Time: return {now_, 64};
            case VExpr::Kind::Str: return {0, 1};
            case VExpr::Kind::Var: {
                auto it = sigs_.find(resolveKey(instIdx, e->name));
                if (it != sigs_.end()) return {it->second.val, it->second.width};
                for (const auto& [k, pv] : insts_[instIdx].mod->params) {
                    if (k == e->name) return {pv, 32u};
                }
                return {0u, 1u};
            }
            case VExpr::Kind::Index: {
                auto it = sigs_.find(resolveKey(instIdx, e->name));
                if (it == sigs_.end()) return {0, 1};
                const unsigned idx = static_cast<unsigned>(evalExpr(instIdx, e->a.get()).first);
                return {(idx < 64) ? ((it->second.val >> idx) & 1u) : 0u, 1u};
            }
            case VExpr::Kind::Slice: {
                auto it = sigs_.find(resolveKey(instIdx, e->name));
                if (it == sigs_.end()) return {0, 1};
                const unsigned hi = static_cast<unsigned>(evalExpr(instIdx, e->a.get()).first);
                const unsigned lo = static_cast<unsigned>(evalExpr(instIdx, e->b.get()).first);
                const unsigned w = (hi >= lo) ? (hi - lo + 1) : 1;
                return {(lo < 64) ? ((it->second.val >> lo) & widthMask(w)) : 0u, w};
            }
            case VExpr::Kind::Concat: {
                std::uint64_t acc = 0;
                unsigned totW = 0;
                for (const auto& p : e->parts) {
                    auto [v, w] = evalExpr(instIdx, p.get());
                    if (w >= 64) acc = v;
                    else acc = (acc << w) | (v & widthMask(w));
                    totW += w;
                }
                return {acc & widthMask(std::min(totW, 64u)), std::min(totW, 64u)};
            }
            case VExpr::Kind::Unary: {
                auto [v, w] = evalExpr(instIdx, e->a.get());
                if (e->op == VTokKind::Tilde) return {(~v) & widthMask(w), w};
                if (e->op == VTokKind::Bang) return {v == 0 ? 1u : 0u, 1u};
                if (e->op == VTokKind::Minus) return {(0u - v) & widthMask(w), w};
                return {v, w};
            }
            case VExpr::Kind::Ternary: {
                auto [c, _] = evalExpr(instIdx, e->a.get());
                return c ? evalExpr(instIdx, e->b.get()) : evalExpr(instIdx, e->c.get());
            }
            case VExpr::Kind::Binary: {
                auto [l, lw] = evalExpr(instIdx, e->a.get());
                auto [r, rw] = evalExpr(instIdx, e->b.get());
                const unsigned w = std::max(lw, rw);
                switch (e->op) {
                    case VTokKind::Plus:    return {l + r, std::min(w + 1, 64u)};
                    case VTokKind::Minus:   return {l - r, w};
                    case VTokKind::Star:    return {l * r, std::min(lw + rw, 64u)};
                    case VTokKind::Slash:   return {r ? (l / r) : 0u, w};
                    case VTokKind::Percent: return {r ? (l % r) : 0u, w};
                    case VTokKind::Shl:     return {r < 64 ? (l << r) : 0u, 64u};
                    case VTokKind::Shr:     return {r < 64 ? (l >> r) : 0u, lw};
                    case VTokKind::Amp:     return {l & r, w};
                    case VTokKind::Pipe:    return {l | r, w};
                    case VTokKind::Caret:   return {l ^ r, w};
                    case VTokKind::Eq:      return {l == r ? 1u : 0u, 1u};
                    case VTokKind::Neq:     return {l != r ? 1u : 0u, 1u};
                    case VTokKind::Lt:      return {l < r ? 1u : 0u, 1u};
                    case VTokKind::Le:      return {l <= r ? 1u : 0u, 1u};
                    case VTokKind::Gt:      return {l > r ? 1u : 0u, 1u};
                    case VTokKind::Ge:      return {l >= r ? 1u : 0u, 1u};
                    case VTokKind::AndAnd:  return {(l && r) ? 1u : 0u, 1u};
                    case VTokKind::OrOr:    return {(l || r) ? 1u : 0u, 1u};
                    default:                return {0, 1};
                }
            }
        }
        return {0, 1};
    }

    void formatAndLog(std::size_t instIdx, const VStmt* st, VerilogSimResult& res) const {
        if (!st || st->sysArgs.empty()) return;
        std::string fmt = st->sysArgs[0]->name;
        std::ostringstream out;
        std::size_t argIdx = 1;
        for (std::size_t i = 0; i < fmt.size(); ++i) {
            if (fmt[i] == '%' && i + 1 < fmt.size()) {
                ++i;
                while (i < fmt.size() && std::isdigit(static_cast<unsigned char>(fmt[i]))) ++i;
                if (i >= fmt.size()) break;
                char spec = static_cast<char>(std::tolower(static_cast<unsigned char>(fmt[i])));
                if (argIdx < st->sysArgs.size()) {
                    auto [v, w] = evalExpr(instIdx, st->sysArgs[argIdx++].get());
                    if (spec == 'b') out << binary(v, std::min(w, 64u));
                    else if (spec == 'h' || spec == 'x') {
                        char buf[32]; std::snprintf(buf, sizeof(buf), "%llx", static_cast<unsigned long long>(v));
                        out << buf;
                    } else {
                        out << v;
                    }
                }
            } else {
                out << fmt[i];
            }
        }
        if (res.consoleLog.size() < 16384) {
            res.consoleLog += out.str();
            res.consoleLog.push_back('\n');
        }
    }

    void execProcStmt(std::size_t instIdx,
                      const VStmt* st,
                      std::vector<std::pair<std::string, std::uint64_t>>& nbas,
                      VerilogSimResult& res,
                      bool& hasMonitor,
                      std::size_t& monitorInst,
                      const VStmt*& monitorStmt) {
        if (!st || finished_) return;
        switch (st->kind) {
            case VStmt::Kind::Empty:
            case VStmt::Kind::Delay:
            case VStmt::Kind::Repeat:
                return;
            case VStmt::Kind::While: {
                int iter = 0;
                while (iter++ < 4096 && !finished_ && evalExpr(instIdx, st->expr.get()).first != 0) {
                    execProcStmt(instIdx, st->thenStmt.get(), nbas, res, hasMonitor, monitorInst, monitorStmt);
                }
                return;
            }
            case VStmt::Kind::Block:
                for (const auto& ch : st->stmts) {
                    execProcStmt(instIdx, ch.get(), nbas, res, hasMonitor, monitorInst, monitorStmt);
                    if (finished_) return;
                }
                return;
            case VStmt::Kind::If: {
                const bool cond = evalExpr(instIdx, st->expr.get()).first != 0;
                if (cond) execProcStmt(instIdx, st->thenStmt.get(), nbas, res, hasMonitor, monitorInst, monitorStmt);
                else if (st->elseStmt) execProcStmt(instIdx, st->elseStmt.get(), nbas, res, hasMonitor, monitorInst, monitorStmt);
                return;
            }
            case VStmt::Kind::Case: {
                const std::uint64_t key = evalExpr(instIdx, st->expr.get()).first;
                bool matched = false;
                for (const auto& [pat, body] : st->caseItems) {
                    if (evalExpr(instIdx, pat.get()).first == key) {
                        execProcStmt(instIdx, body.get(), nbas, res, hasMonitor, monitorInst, monitorStmt);
                        matched = true;
                        break;
                    }
                }
                if (!matched && st->defaultStmt) {
                    execProcStmt(instIdx, st->defaultStmt.get(), nbas, res, hasMonitor, monitorInst, monitorStmt);
                }
                return;
            }
            case VStmt::Kind::Assign: {
                const std::string k = resolveKey(instIdx, st->lhs);
                auto& sig = sigs_[k];
                auto [rhsVal, _] = evalExpr(instIdx, st->expr.get());
                std::uint64_t nextVal = rhsVal & widthMask(sig.width);
                if (st->lhsIdx) {
                    const unsigned bit = static_cast<unsigned>(evalExpr(instIdx, st->lhsIdx.get()).first);
                    if (bit < 64) {
                        nextVal = (rhsVal & 1u) ? (sig.val | (std::uint64_t{1} << bit))
                                                : (sig.val & ~(std::uint64_t{1} << bit));
                    }
                }
                if (st->nonBlocking) {
                    nbas.push_back({k, nextVal});
                } else {
                    sig.val = nextVal;
                }
                return;
            }
            case VStmt::Kind::SysCall: {
                if (st->sysName == "$finish" || st->sysName == "$stop") {
                    finished_ = true;
                } else if (st->sysName == "$display" || st->sysName == "$write") {
                    formatAndLog(instIdx, st, res);
                } else if (st->sysName == "$monitor") {
                    hasMonitor = true;
                    monitorInst = instIdx;
                    monitorStmt = st;
                }
                return;
            }
        }
    }
};

} // namespace

ExternalVerilogToolchain detectIcarusVerilog() {
    ExternalVerilogToolchain tc;
    const std::vector<std::filesystem::path> dirs = {
        "D:/DevTools/msys64/ucrt64/bin",
        "D:/DevTools/iverilog/bin",
        "C:/iverilog/bin"
    };
    for (const auto& d : dirs) {
        std::error_code ec;
        auto iv = d / "iverilog.exe";
        auto vv = d / "vvp.exe";
        if (std::filesystem::is_regular_file(iv, ec) && std::filesystem::is_regular_file(vv, ec)) {
            tc.available = true;
            tc.iverilogPath = iv.string();
            tc.vvpPath = vv.string();
            return tc;
        }
    }
    return tc;
}

#ifdef _WIN32
bool runProcessWin32(const std::string& exePath,
                     const std::string& args,
                     const std::filesystem::path& workDir,
                     std::string& outputOut,
                     unsigned long& exitCodeOut,
                     unsigned long timeoutMs = 5000,
                     const std::string& prependPath = {}) {
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    HANDLE hRead = nullptr, hWrite = nullptr;
    if (!CreatePipe(&hRead, &hWrite, &sa, 0)) return false;
    SetHandleInformation(hRead, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOA si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdOutput = hWrite;
    si.hStdError = hWrite;
    si.hStdInput = nullptr;

    // Optional per-child environment block with prepended PATH (thread-safe, no global mutation)
    std::vector<char> envBlock;
    void* envPtr = nullptr;
    if (!prependPath.empty()) {
        if (LPCH rawEnv = GetEnvironmentStringsA()) {
            bool patchedPath = false;
            const char* p = rawEnv;
            while (*p) {
                const std::string entry(p);
                const std::size_t len = entry.size();
                if (!patchedPath && len >= 5 &&
                    std::tolower(static_cast<unsigned char>(entry[0])) == 'p' &&
                    std::tolower(static_cast<unsigned char>(entry[1])) == 'a' &&
                    std::tolower(static_cast<unsigned char>(entry[2])) == 't' &&
                    std::tolower(static_cast<unsigned char>(entry[3])) == 'h' &&
                    entry[4] == '=') {
                    const std::string updated = entry.substr(0, 5) + prependPath + ";" + entry.substr(5);
                    envBlock.insert(envBlock.end(), updated.begin(), updated.end());
                    envBlock.push_back('\0');
                    patchedPath = true;
                } else {
                    envBlock.insert(envBlock.end(), entry.begin(), entry.end());
                    envBlock.push_back('\0');
                }
                p += len + 1;
            }
            if (!patchedPath) {
                const std::string added = "PATH=" + prependPath;
                envBlock.insert(envBlock.end(), added.begin(), added.end());
                envBlock.push_back('\0');
            }
            envBlock.push_back('\0');
            FreeEnvironmentStringsA(rawEnv);
            envPtr = envBlock.data();
        }
    }

    PROCESS_INFORMATION pi{};
    std::string cmd = "\"" + exePath + "\" " + args;
    std::vector<char> cmdBuf(cmd.begin(), cmd.end());
    cmdBuf.push_back('\0');
    const std::string cwdStr = workDir.string();
    const BOOL ok = CreateProcessA(
        exePath.c_str(), cmdBuf.data(), nullptr, nullptr, TRUE,
        CREATE_NO_WINDOW, envPtr, cwdStr.empty() ? nullptr : cwdStr.c_str(), &si, &pi);
    CloseHandle(hWrite);
    if (!ok) {
        CloseHandle(hRead);
        return false;
    }

    outputOut.clear();
    char buf[1024];
    DWORD avail = 0, readBytes = 0;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    while (true) {
        while (PeekNamedPipe(hRead, nullptr, 0, nullptr, &avail, nullptr) && avail > 0) {
            if (ReadFile(hRead, buf, sizeof(buf) - 1, &readBytes, nullptr) && readBytes > 0) {
                if (outputOut.size() < 262144) outputOut.append(buf, readBytes);
            } else break;
        }
        const DWORD wr = WaitForSingleObject(pi.hProcess, 15);
        if (wr == WAIT_OBJECT_0) break;
        if (std::chrono::steady_clock::now() > deadline) {
            TerminateProcess(pi.hProcess, 124);
            WaitForSingleObject(pi.hProcess, 500);
            CloseHandle(pi.hProcess);
            CloseHandle(pi.hThread);
            CloseHandle(hRead);
            exitCodeOut = 124;
            return false;
        }
    }
    while (ReadFile(hRead, buf, sizeof(buf) - 1, &readBytes, nullptr) && readBytes > 0) {
        if (outputOut.size() < 262144) outputOut.append(buf, readBytes);
    }
    DWORD ec = 1;
    GetExitCodeProcess(pi.hProcess, &ec);
    exitCodeOut = ec;
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    CloseHandle(hRead);
    return true;
}

bool tryRunIcarusVerilog(const ExternalVerilogToolchain& tc,
                         const std::string& source,
                         const std::filesystem::path& baseDir,
                         VerilogSimResult& out) {
    if (!tc.available) return false;
    std::error_code ec;
    const auto nonce = static_cast<unsigned long long>(
        std::chrono::steady_clock::now().time_since_epoch().count());
    const auto tmpDir = std::filesystem::temp_directory_path(ec) / ("lab_iv_" + std::to_string(nonce));
    if (ec || !std::filesystem::create_directories(tmpDir, ec)) return false;
    struct DirGuard {
        std::filesystem::path p;
        ~DirGuard() { std::error_code e; std::filesystem::remove_all(p, e); }
    } guard{tmpDir};

    const auto srcPath = tmpDir / "design.v";
    const auto simBin = tmpDir / "design.vvp";
    {
        std::ofstream ofs(srcPath, std::ios::binary);
        if (!ofs) return false;
        ofs << source;
    }

    std::string compArgs = "-g2012 -o \"" + simBin.string() + "\"";
    if (!baseDir.empty() && std::filesystem::exists(baseDir, ec)) {
        compArgs += " -I \"" + baseDir.string() + "\"";
    }
    compArgs += " \"" + srcPath.string() + "\"";

    std::string compOut;
    unsigned long compRc = 1;
    if (!runProcessWin32(tc.iverilogPath, compArgs, tmpDir, compOut, compRc, 5000) || compRc != 0) {
        return false;
    }

    std::string runOut;
    unsigned long runRc = 1;
    if (!runProcessWin32(tc.vvpPath, "\"" + simBin.string() + "\"", tmpDir, runOut, runRc, 5000) || runRc != 0) {
        return false;
    }

    out = VerilogSimResult{};
    out.ok = true;
    out.backend = "iverilog_vvp";
    out.finished = true;
    out.consoleLog = runOut;
    for (const auto& entry : std::filesystem::directory_iterator(tmpDir, ec)) {
        if (entry.is_regular_file() && entry.path().extension() == ".vcd") {
            out.vcdText = readTextFile(entry.path());
            if (!out.vcdText.empty()) {
                try {
                    out.trace = parseVcd(out.vcdText);
                } catch (const std::runtime_error& e) {
                    out.ok = false;
                    out.error = e.what();
                    return true; // External execution finished, but its trace was invalid.
                }
                out.endTime = out.trace.endTime;
                if (!out.trace.timescale.empty()) out.timescale = out.trace.timescale;
                for (const auto& ch : out.trace.channels) {
                    out.signalWidths[ch.name] = std::max<unsigned>(1u, ch.width);
                    if (auto value = ch.lastUnsigned())
                        out.finalSignals[ch.name] = *value;
                    else
                        out.warnings.push_back("VCD sin valor entero final representable: " + ch.name);
                }
            }
            break;
        }
    }
    return true;
}
#endif

VerilogSimResult runVerilogSource(const std::string& source,
                                  const std::filesystem::path& baseDir,
                                  const std::map<std::string, std::string>& includeMap,
                                  std::uint64_t maxSimTime) {
    VerilogSimResult res;
    if (trim(source).empty()) {
        res.error = "Codigo fuente Verilog vacio";
        return res;
    }
    std::string timescale = "1ns";
    const std::string pre = preprocessVerilog(source, baseDir, includeMap, timescale);
    auto toks = tokenizeVerilog(pre);
    std::vector<VModule> mods;
    std::string err;
    VParser parser(toks);
    if (!parser.parseAll(mods, err)) {
#ifdef _WIN32
        // A failed parse is not, by itself, permission to start an external toolchain.
        const char* optIn = std::getenv("LAB_VERILOG_ICARUS");
        if (optIn && std::string(optIn) == "1") {
            const auto tc = detectIcarusVerilog();
            if (tc.available && tryRunIcarusVerilog(tc, source, baseDir, res))
                return res;
            res.warnings.push_back(tc.available ? "Icarus no pudo completar la simulación."
                                                : "No se encontraron iverilog y vvp.");
        } else {
            res.warnings.push_back("Solo motor nativo. Icarus es optativo (LAB_VERILOG_ICARUS=1).");
        }
#endif
        res.error = err;
        return res;
    }
    VerilogSimulator sim;
    return sim.run(mods, timescale, maxSimTime);
}

VerilogSimResult runVerilogFile(const std::filesystem::path& path, std::uint64_t maxSimTime) {
    std::string src = readTextFile(path);
    if (src.empty()) {
        VerilogSimResult r;
        r.error = "No se pudo leer archivo Verilog: " + path.filename().string();
        return r;
    }
    return runVerilogSource(src, path.parent_path(), {}, maxSimTime);
}

std::string verilogResultToJson(const VerilogSimResult& r) {
    using namespace curriculum::detail;
    std::ostringstream os;
    os << "{\"ok\":" << boolean(r.ok)
       << ",\"error\":" << q(r.error)
       << ",\"backend\":" << q(r.backend)
       << ",\"top_module\":" << q(r.topModule)
       << ",\"timescale\":" << q(r.timescale)
       << ",\"end_time\":" << r.endTime
       << ",\"finished\":" << boolean(r.finished)
       << ",\"signal_count\":" << r.finalSignals.size()
       << ",\"signals\":{";
    bool first = true;
    for (const auto& [k, v] : r.finalSignals) {
        if (!first) os << ",";
        first = false;
        os << q(k) << ":" << v;
    }
    os << "},\"console_log\":" << q(r.consoleLog)
       << ",\"vcd_bytes\":" << r.vcdText.size()
       << ",\"warnings\":" << array(r.warnings, q)
       << "}";
    return os.str();
}

FpgaSynthToolchain detectFpgaSynthToolchain() {
    FpgaSynthToolchain tc;
    std::vector<std::filesystem::path> dirs;
    if (const char* envRoot = std::getenv("OSS_CAD_SUITE_ROOT")) {
        if (*envRoot) dirs.push_back(std::filesystem::path(envRoot) / "bin");
    }
    dirs.push_back("D:\\DevTools\\oss-cad-suite\\bin");
    dirs.push_back("D:\\Lenguajes de Programación y Herramientas de Desarrollo\\oss-cad-suite\\bin");
    if (const char* pathEnv = std::getenv("PATH")) {
        std::string s(pathEnv);
        std::size_t pos = 0;
#ifdef _WIN32
        constexpr char sep = ';';
#else
        constexpr char sep = ':';
#endif
        while (pos <= s.size()) {
            auto next = s.find(sep, pos);
            if (next == std::string::npos) next = s.size();
            if (next > pos) dirs.emplace_back(s.substr(pos, next - pos));
            pos = next + 1;
        }
    }
    std::error_code ec;
    for (const auto& d : dirs) {
#ifdef _WIN32
        const auto y = d / "yosys.exe";
        const auto n = d / "nextpnr-ice40.exe";
        const auto ip = d / "icepack.exe";
        const auto iu = d / "iceunpack.exe";
#else
        const auto y = d / "yosys";
        const auto n = d / "nextpnr-ice40";
        const auto ip = d / "icepack";
        const auto iu = d / "iceunpack";
#endif
        if (std::filesystem::exists(y, ec)) {
            tc.yosysAvailable = true;
            tc.yosysPath = y.string();
            tc.binDir = d.string();
            const auto libP = d.parent_path() / "lib";
            if (std::filesystem::exists(libP, ec)) tc.libDir = libP.string();
            if (std::filesystem::exists(n, ec)) {
                tc.nextpnrAvailable = true;
                tc.nextpnrPath = n.string();
            }
            if (std::filesystem::exists(ip, ec)) {
                tc.icepackAvailable = true;
                tc.icepackPath = ip.string();
            }
            if (std::filesystem::is_regular_file(iu, ec)) {
                tc.iceunpackAvailable = true;
                tc.iceunpackPath = iu.string();
            }
            return tc;
        }
    }
    return tc;
}

namespace {

std::string detectTopModuleName(const std::string& src) {
    // Find first `module <name>` declaration outside comments
    std::string ts;
    const std::string clean = preprocessVerilog(src, {}, {}, ts);
    auto toks = tokenizeVerilog(clean);
    for (std::size_t i = 0; i + 1 < toks.size(); ++i) {
        if (toks[i].kind == VTokKind::Ident && toks[i].text == "module" &&
            toks[i + 1].kind == VTokKind::Ident) {
            return toks[i + 1].text;
        }
    }
    return {};
}

bool isSafeIdentToken(const std::string& s) {
    if (s.empty() || s.size() > 96) return false;
    for (unsigned char c : s) {
        if (!(std::isalnum(c) || c == '_' || c == '-')) return false;
    }
    return true;
}

void parseYosysCellCounts(const std::string& log, FpgaSynthesisResult& r) {
    // Parse Yosys final "Printing statistics." section lines like:
    //   "        8   SB_LUT4"
    //   "        8   SB_DFFSR"
    //   "        6   SB_CARRY"
    //   "   Number of cells:               22"
    std::size_t statPos = log.rfind("Printing statistics.");
    if (statPos == std::string::npos) statPos = 0;
    std::istringstream iss(log.substr(statPos));
    std::string line;
    int lut4 = 0, dff = 0, carry = 0, io = 0, total = 0;
    while (std::getline(iss, line)) {
        const std::string tr = trim(line);
        if (tr.rfind("Number of cells:", 0) == 0) {
            const std::string valStr = trim(tr.substr(16));
            try { total = std::stoi(valStr); } catch (...) {}
            continue;
        }
        std::istringstream ls(tr);
        int count = 0;
        std::string cellType;
        if ((ls >> count >> cellType) && count > 0) {
            if (cellType == "SB_LUT4" || cellType == "$lut") lut4 += count;
            else if (cellType.rfind("SB_DFF", 0) == 0 || cellType.rfind("$dff", 0) == 0 ||
                     cellType.rfind("$sdff", 0) == 0 || cellType.rfind("$adff", 0) == 0) dff += count;
            else if (cellType == "SB_CARRY") carry += count;
            else if (cellType == "SB_IO" || cellType == "SB_GB") io += count;
        }
    }
    r.lut4Count = lut4;
    r.dffCount = dff;
    r.carryCount = carry;
    r.ioCount = io;
    r.totalCells = (total > 0) ? total : (lut4 + dff + carry + io);
}

void parseNextpnrMetrics(const std::string& log, FpgaSynthesisResult& r) {
    // Extract the LAST "Max frequency for clock ...: <val> MHz" (post-route Fmax)
    // and SB_IO usage count.
    std::istringstream iss(log);
    std::string line;
    while (std::getline(iss, line)) {
        const auto pos = line.find("Max frequency for clock");
        if (pos != std::string::npos) {
            const auto colon = line.find(':', pos + 20);
            const auto mhz = line.find("MHz", colon == std::string::npos ? pos : colon);
            if (colon != std::string::npos && mhz != std::string::npos && mhz > colon + 1) {
                const std::string numStr = trim(line.substr(colon + 1, mhz - colon - 1));
                try {
                    const double v = std::stod(numStr);
                    if (std::isfinite(v) && v > 0.0) r.fmaxMhz = v;
                } catch (...) {}
            }
        }
        const auto ioPos = line.find("SB_IO:");
        if (ioPos != std::string::npos) {
            const auto slash = line.find('/', ioPos + 6);
            if (slash != std::string::npos) {
                const std::string numStr = trim(line.substr(ioPos + 6, slash - (ioPos + 6)));
                try {
                    const int v = std::stoi(numStr);
                    if (v >= 0) r.ioCount = v;
                } catch (...) {}
            }
        }
    }
}

} // namespace

FpgaSynthesisResult synthesizeVerilogWithYosys(
    const std::string& verilogSource, const std::string& topModule,
    const std::string& device, const std::string& package,
    bool runPlaceAndRoute, FpgaBitstreamMode bitstreamMode) {
    FpgaSynthesisResult res;
    const bool requireVerification = bitstreamMode == FpgaBitstreamMode::RequireCanonicalRoundTrip;
    const auto failVerification = [&](const std::string& reason, const char* status = "failed") {
        res.bitstreamVerificationStatus = status;
        res.bitstreamVerificationError = reason;
        res.error = reason;
    };
    if (requireVerification) {
        res.bitstreamVerificationStatus = "not_attempted";
        if (!runPlaceAndRoute || device != "up5k" || package != "sg48") {
            failVerification("El round-trip estricto requiere P&R para iCE40 UP5K/SG48");
            return res;
        }
    }
    if (trim(verilogSource).empty()) {
        res.error = "Codigo fuente Verilog vacio para sintesis FPGA";
        return res;
    }
    const std::string top = topModule.empty() ? detectTopModuleName(verilogSource) : topModule;
    if (!isSafeIdentToken(top)) {
        res.error = "No se pudo identificar un modulo top Verilog valido";
        return res;
    }
    const std::string dev = isSafeIdentToken(device) ? device : "up5k";
    const std::string pkg = isSafeIdentToken(package) ? package : "sg48";
    res.topModule = top;
    res.targetDevice = "ice40_" + dev + "_" + pkg;

    const auto tc = detectFpgaSynthToolchain();
    if (!tc.yosysAvailable) {
        res.error = "Yosys no disponible en D:\\DevTools\\oss-cad-suite\\bin ni en PATH";
        return res;
    }

    if (requireVerification && (!tc.icepackAvailable || !tc.iceunpackAvailable)) {
        failVerification("Round-trip no disponible: faltan icepack o iceunpack en la suite detectada", "unavailable");
        return res;
    }

#ifndef _WIN32
    res.error = "Invocacion nativa Yosys/nextpnr implementada para Windows x64";
    return res;
#else
    std::error_code ec;
    const auto nonce = static_cast<unsigned long long>(
        std::chrono::steady_clock::now().time_since_epoch().count());
    const auto tmpDir = std::filesystem::temp_directory_path(ec) / ("lab_fpga_" + std::to_string(nonce));
    if (ec || !std::filesystem::create_directories(tmpDir, ec)) {
        res.error = "No se pudo crear directorio temporal para sintesis FPGA";
        return res;
    }
    struct DirGuard {
        std::filesystem::path p;
        ~DirGuard() { std::error_code e; std::filesystem::remove_all(p, e); }
    } guard{tmpDir};

    const auto srcPath = tmpDir / "design.v";
    const auto jsonPath = tmpDir / "synth.json";
    const auto gatePath = tmpDir / "gate.v";
    const auto ascPath = tmpDir / "pnr.asc";
    const auto binPath = tmpDir / "bitstream.bin";
    {
        std::ofstream ofs(srcPath, std::ios::binary | std::ios::trunc);
        if (!ofs) {
            res.error = "No se pudo escribir design.v temporal";
            return res;
        }
        ofs << verilogSource;
    }

    std::string prependPath = tc.binDir;
    if (!tc.libDir.empty()) prependPath += ";" + tc.libDir;

    // Step 1: Yosys synthesis targeting Lattice iCE40 + gate-level Verilog output
    const std::string yosysScript =
        "read_verilog design.v; synth_ice40 -top " + top +
        " -json synth.json; write_verilog -noattr gate.v; stat";
    unsigned long yosysRc = 1;
    if (!runProcessWin32(tc.yosysPath, "-p \"" + yosysScript + "\"", tmpDir,
                         res.yosysLog, yosysRc, 30000, prependPath) || yosysRc != 0) {
        res.error = "Yosys fallo al sintetizar modulo '" + top + "' (rc=" + std::to_string(yosysRc) + ")";
        return res;
    }
    if (!std::filesystem::exists(jsonPath, ec)) {
        res.error = "Yosys no genero netlist synth.json";
        return res;
    }
    res.yosysOk = true;
    res.jsonNetlist = readTextFile(jsonPath);
    res.jsonNetlistBytes = res.jsonNetlist.size();
    if (std::filesystem::exists(gatePath, ec)) {
        res.gateVerilog = readTextFile(gatePath);
    }
    parseYosysCellCounts(res.yosysLog, res);

    // Step 2: Optional nextpnr-ice40 place-and-route + timing analysis (Fmax)
    if (runPlaceAndRoute) {
        if (!tc.nextpnrAvailable) {
            res.error = "nextpnr-ice40 no disponible para place-and-route";
            return res;
        }
        const std::string pnrArgs =
            "--" + dev + " --package " + pkg +
            " --json synth.json --asc pnr.asc --pcf-allow-unconstrained";
        unsigned long pnrRc = 1;
        if (!runProcessWin32(tc.nextpnrPath, pnrArgs, tmpDir,
                             res.nextpnrLog, pnrRc, 45000, prependPath) || pnrRc != 0) {
            res.error = "nextpnr-ice40 fallo en place-and-route (rc=" + std::to_string(pnrRc) + ")";
            return res;
        }
        if (!std::filesystem::exists(ascPath, ec)) {
            res.error = "nextpnr-ice40 no genero archivo .asc";
            return res;
        }
        res.placeRouteOk = true;
        res.ascBytes = static_cast<std::size_t>(std::filesystem::file_size(ascPath, ec));
        parseNextpnrMetrics(res.nextpnrLog, res);

        // Step 3: pack the local nextpnr output. Report its hash even for legacy calls.
        const auto artifactSize = [](const std::filesystem::path& path, std::uintmax_t maxBytes) {
            std::error_code statusError;
            const auto status = std::filesystem::symlink_status(path, statusError);
            if (statusError || !std::filesystem::is_regular_file(status)) return std::size_t{0};
            const auto size = std::filesystem::file_size(path, statusError);
            return !statusError && size <= maxBytes && size <= std::numeric_limits<std::size_t>::max()
                ? static_cast<std::size_t>(size) : std::size_t{0};
        };
        constexpr std::uintmax_t maxStrictBitstreamBytes = 4u * 1024u * 1024u;
        constexpr std::uintmax_t maxStrictAscBytes = 16u * 1024u * 1024u;
        std::string stageLog;
        unsigned long stageRc = 1;
        if (tc.icepackAvailable &&
            runProcessWin32(tc.icepackPath, "pnr.asc bitstream.bin", tmpDir,
                            stageLog, stageRc, 15000, prependPath) && stageRc == 0) {
            const auto bound = requireVerification ? maxStrictBitstreamBytes : std::numeric_limits<std::size_t>::max();
            res.bitstreamBytes = artifactSize(binPath, bound);
            res.bitstreamOk = res.bitstreamBytes != 0;
            if (res.bitstreamOk) {
                if (const auto hash = curriculum::sha256File(binPath)) res.bitstreamSha256 = *hash;
            }
        }

        // Step 4: opt-in verification of a canonical IceStorm bitstream, not a board test.
        if (requireVerification) {
            if (!res.bitstreamOk || res.bitstreamSha256.empty()) {
                failVerification("No se generó un bitstream regular y legible para SHA-256");
                return res;
            }
            const auto unpackedPath = tmpDir / "unpacked.asc";
            const auto repackedPath = tmpDir / "repacked.bin";
            stageRc = 1;
            // Use -u explicitly: iceunpack.exe may not match the tool's argv[0] suffix check.
            if (!runProcessWin32(tc.iceunpackPath, "-u bitstream.bin unpacked.asc", tmpDir,
                                 stageLog, stageRc, 15000, prependPath) || stageRc != 0 ||
                artifactSize(unpackedPath, maxStrictAscBytes) == 0) {
                failVerification("iceunpack no pudo reconstruir un ASC regular y acotado");
                return res;
            }
            stageRc = 1;
            if (!runProcessWin32(tc.icepackPath, "unpacked.asc repacked.bin", tmpDir,
                                 stageLog, stageRc, 15000, prependPath) || stageRc != 0) {
                failVerification("icepack falló al reempaquetar el ASC reconstruido");
                return res;
            }
            res.bitstreamRoundTripBytes = artifactSize(repackedPath, maxStrictBitstreamBytes);
            if (res.bitstreamRoundTripBytes == 0) {
                failVerification("No se generó un reempaquetado binario regular y acotado");
                return res;
            }
            if (const auto hash = curriculum::sha256File(repackedPath)) {
                res.bitstreamRoundTripSha256 = *hash;
            } else {
                failVerification("No se pudo calcular SHA-256 del bitstream reempaquetado");
                return res;
            }
            res.bitstreamRoundTripOk = res.bitstreamRoundTripBytes == res.bitstreamBytes &&
                                      res.bitstreamRoundTripSha256 == res.bitstreamSha256;
            if (!res.bitstreamRoundTripOk) {
                failVerification("El tamaño o SHA-256 cambió al desempaquetar y reempaquetar");
                return res;
            }
            res.bitstreamVerificationStatus = "verified";
        }
    }

    res.ok = res.yosysOk && (!runPlaceAndRoute || res.placeRouteOk) &&
             (!requireVerification || res.bitstreamRoundTripOk);
    return res;
#endif
}

std::string fpgaSynthesisToJson(const FpgaSynthesisResult& r) {
    using namespace curriculum::detail;
    std::ostringstream os;
    os << "{\"schema\":\"lab.fpga-synthesis/1.0\""
       << ",\"ok\":" << boolean(r.ok)
       << ",\"error\":" << q(r.error)
       << ",\"topModule\":" << q(r.topModule)
       << ",\"targetDevice\":" << q(r.targetDevice)
       << ",\"yosysOk\":" << boolean(r.yosysOk)
       << ",\"placeRouteOk\":" << boolean(r.placeRouteOk)
       << ",\"bitstreamOk\":" << boolean(r.bitstreamOk)
       << ",\"bitstreamSha256\":" << q(r.bitstreamSha256)
       << ",\"bitstreamRoundTripOk\":" << boolean(r.bitstreamRoundTripOk)
       << ",\"bitstreamRoundTripBytes\":" << r.bitstreamRoundTripBytes
       << ",\"bitstreamRoundTripSha256\":" << q(r.bitstreamRoundTripSha256)
       << ",\"bitstreamVerificationStatus\":" << q(r.bitstreamVerificationStatus)
       << ",\"bitstreamVerificationError\":" << q(r.bitstreamVerificationError)
       << ",\"bitstreamVerificationScope\":\"IceStorm canonical round-trip; no board pin validation or physical programming\""
       << ",\"lut4Count\":" << r.lut4Count
       << ",\"dffCount\":" << r.dffCount
       << ",\"carryCount\":" << r.carryCount
       << ",\"ioCount\":" << r.ioCount
       << ",\"totalCells\":" << r.totalCells
       << ",\"fmaxMhz\":" << num(r.fmaxMhz)
       << ",\"jsonNetlistBytes\":" << r.jsonNetlistBytes
       << ",\"ascBytes\":" << r.ascBytes
       << ",\"bitstreamBytes\":" << r.bitstreamBytes
       << ",\"gateVerilogBytes\":" << r.gateVerilog.size()
       << "}";
    return os.str();
}

namespace {

struct YJson {
    enum class Kind { Null, Bool, Int, Str, Arr, Obj } kind = Kind::Null;
    bool b = false;
    std::int64_t i = 0;
    std::string s;
    std::vector<YJson> arr;
    std::map<std::string, YJson> obj;
};

struct YJsonParser {
    const std::string& src;
    std::size_t pos = 0;

    void ws() {
        while (pos < src.size() && (src[pos] == ' ' || src[pos] == '\t' || src[pos] == '\r' || src[pos] == '\n')) ++pos;
    }
    bool parseStr(std::string& out) {
        ws();
        if (pos >= src.size() || src[pos] != '"') return false;
        ++pos;
        out.clear();
        while (pos < src.size()) {
            const char c = src[pos++];
            if (c == '"') return true;
            if (c == '\\' && pos < src.size()) {
                const char e = src[pos++];
                if (e == 'n') out.push_back('\n');
                else if (e == 'r') out.push_back('\r');
                else if (e == 't') out.push_back('\t');
                else out.push_back(e);
            } else {
                out.push_back(c);
            }
        }
        return false;
    }
    bool parseVal(YJson& out) {
        ws();
        if (pos >= src.size()) return false;
        const char c = src[pos];
        if (c == '"') {
            out.kind = YJson::Kind::Str;
            return parseStr(out.s);
        }
        if (c == '{') {
            ++pos;
            out.kind = YJson::Kind::Obj;
            ws();
            if (pos < src.size() && src[pos] == '}') { ++pos; return true; }
            while (pos < src.size()) {
                std::string k;
                if (!parseStr(k)) return false;
                ws();
                if (pos >= src.size() || src[pos++] != ':') return false;
                YJson v;
                if (!parseVal(v)) return false;
                out.obj[std::move(k)] = std::move(v);
                ws();
                if (pos < src.size() && src[pos] == ',') { ++pos; continue; }
                if (pos < src.size() && src[pos] == '}') { ++pos; return true; }
                return false;
            }
            return false;
        }
        if (c == '[') {
            ++pos;
            out.kind = YJson::Kind::Arr;
            ws();
            if (pos < src.size() && src[pos] == ']') { ++pos; return true; }
            while (pos < src.size()) {
                YJson v;
                if (!parseVal(v)) return false;
                out.arr.push_back(std::move(v));
                ws();
                if (pos < src.size() && src[pos] == ',') { ++pos; continue; }
                if (pos < src.size() && src[pos] == ']') { ++pos; return true; }
                return false;
            }
            return false;
        }
        if (src.compare(pos, 4, "true") == 0) { pos += 4; out.kind = YJson::Kind::Bool; out.b = true; return true; }
        if (src.compare(pos, 5, "false") == 0) { pos += 5; out.kind = YJson::Kind::Bool; out.b = false; return true; }
        if (src.compare(pos, 4, "null") == 0) { pos += 4; out.kind = YJson::Kind::Null; return true; }
        if (c == '-' || (c >= '0' && c <= '9')) {
            const std::size_t start = pos;
            if (src[pos] == '-') ++pos;
            while (pos < src.size() && ((src[pos] >= '0' && src[pos] <= '9') || src[pos] == '.' || src[pos] == 'e' || src[pos] == 'E' || src[pos] == '+' || src[pos] == '-')) ++pos;
            out.kind = YJson::Kind::Int;
            try { out.i = std::stoll(src.substr(start, pos - start)); } catch (...) { out.i = 0; }
            return true;
        }
        return false;
    }
};

struct NetBit {
    bool isConst = false;
    int constVal = 0;
    int netId = -1;
};

NetBit parseNetBit(const YJson& v) {
    NetBit nb;
    if (v.kind == YJson::Kind::Int) {
        nb.netId = static_cast<int>(v.i);
    } else if (v.kind == YJson::Kind::Str) {
        nb.isConst = true;
        nb.constVal = (v.s == "1") ? 1 : 0;
    }
    return nb;
}

std::uint32_t parseBitParam(const YJson& v) {
    if (v.kind == YJson::Kind::Int) return static_cast<std::uint32_t>(v.i);
    if (v.kind == YJson::Kind::Str) {
        std::uint32_t acc = 0;
        for (char c : v.s) {
            if (c == '0' || c == '1') acc = (acc << 1) | static_cast<std::uint32_t>(c - '0');
        }
        return acc;
    }
    return 0;
}

} // namespace

PostSynthSimResult simulateYosysJsonNetlist(
    const std::string& yosysJson,
    const std::string& topModule,
    const std::vector<std::map<std::string, std::uint64_t>>& inputCycles,
    const std::string& clockPort) {
    PostSynthSimResult res;
    if (yosysJson.empty()) {
        res.error = "Netlist JSON Yosys vacia";
        return res;
    }
    YJson root;
    YJsonParser parser{yosysJson, 0};
    if (!parser.parseVal(root) || root.kind != YJson::Kind::Obj || !root.obj.count("modules")) {
        res.error = "JSON Yosys invalido (falta objeto modules)";
        return res;
    }
    const auto& mods = root.obj.at("modules").obj;
    std::string chosen = topModule;
    if (chosen.empty() || !mods.count(chosen)) {
        if (mods.empty()) { res.error = "Sin modulos en JSON Yosys"; return res; }
        chosen = mods.begin()->first;
    }
    const auto& mod = mods.at(chosen).obj;
    if (!mod.count("ports") || !mod.count("cells")) {
        res.error = "Modulo Yosys sin ports/cells";
        return res;
    }

    struct PortSpec {
        std::string name;
        bool isInput = false;
        std::vector<NetBit> bits;
    };
    std::vector<PortSpec> ports;
    for (const auto& [pname, pval] : mod.at("ports").obj) {
        if (pval.kind != YJson::Kind::Obj || !pval.obj.count("bits")) continue;
        PortSpec ps;
        ps.name = pname;
        ps.isInput = pval.obj.count("direction") && pval.obj.at("direction").s == "input";
        for (const auto& b : pval.obj.at("bits").arr) ps.bits.push_back(parseNetBit(b));
        ports.push_back(std::move(ps));
    }

    struct CellSpec {
        std::string type;
        std::uint32_t lutInit = 0;
        std::map<std::string, std::vector<NetBit>> conn;
        int dffState = 0;
    };
    std::vector<CellSpec> cells;
    for (const auto& [cname, cval] : mod.at("cells").obj) {
        if (cval.kind != YJson::Kind::Obj || !cval.obj.count("type")) continue;
        CellSpec cs;
        cs.type = cval.obj.at("type").s;
        if (cval.obj.count("parameters") && cval.obj.at("parameters").obj.count("LUT_INIT")) {
            cs.lutInit = parseBitParam(cval.obj.at("parameters").obj.at("LUT_INIT"));
        }
        if (cval.obj.count("connections")) {
            for (const auto& [pin, arr] : cval.obj.at("connections").obj) {
                std::vector<NetBit> v;
                for (const auto& b : arr.arr) v.push_back(parseNetBit(b));
                cs.conn[pin] = std::move(v);
            }
        }
        if (cs.type == "SB_LUT4") ++res.lut4Count;
        else if (cs.type == "SB_CARRY") ++res.carryCount;
        else if (cs.type.rfind("SB_DFF", 0) == 0 || cs.type.rfind("$_DFF", 0) == 0) ++res.dffCount;
        cells.push_back(std::move(cs));
    }
    res.cellsEvaluated = static_cast<int>(cells.size());

    std::map<int, int> netVals;
    auto readPin = [&](const CellSpec& c, const char* pin, int def = 0) -> int {
        auto it = c.conn.find(pin);
        if (it == c.conn.end() || it->second.empty()) return def;
        const NetBit& nb = it->second[0];
        if (nb.isConst) return nb.constVal;
        auto nit = netVals.find(nb.netId);
        return (nit != netVals.end()) ? nit->second : def;
    };
    auto writePin = [&](const CellSpec& c, const char* pin, int val) -> bool {
        auto it = c.conn.find(pin);
        if (it == c.conn.end() || it->second.empty()) return false;
        const NetBit& nb = it->second[0];
        if (nb.isConst || nb.netId < 0) return false;
        auto nit = netVals.find(nb.netId);
        if (nit != netVals.end() && nit->second == val) return false;
        netVals[nb.netId] = val;
        return true;
    };

    auto settleComb = [&]() {
        for (int iter = 0; iter < 64; ++iter) {
            bool changed = false;
            for (const auto& c : cells) {
                if (c.type.rfind("SB_DFF", 0) == 0 || c.type.rfind("$_DFF", 0) == 0) {
                    changed |= writePin(c, "Q", c.dffState);
                } else if (c.type == "SB_LUT4") {
                    const int idx = (readPin(c, "I0") & 1) | ((readPin(c, "I1") & 1) << 1) |
                                    ((readPin(c, "I2") & 1) << 2) | ((readPin(c, "I3") & 1) << 3);
                    changed |= writePin(c, "O", static_cast<int>((c.lutInit >> idx) & 1u));
                } else if (c.type == "SB_CARRY") {
                    const int i0 = readPin(c, "I0"), i1 = readPin(c, "I1"), ci = readPin(c, "CI");
                    const int co = ((i0 & i1) | (i0 & ci) | (i1 & ci)) ? 1 : 0;
                    changed |= writePin(c, "CO", co);
                } else if (c.type == "$_NOT_") {
                    changed |= writePin(c, "Y", readPin(c, "A") ? 0 : 1);
                } else if (c.type == "$_AND_") {
                    changed |= writePin(c, "Y", (readPin(c, "A") & readPin(c, "B")) ? 1 : 0);
                } else if (c.type == "$_OR_") {
                    changed |= writePin(c, "Y", (readPin(c, "A") | readPin(c, "B")) ? 1 : 0);
                } else if (c.type == "$_XOR_") {
                    changed |= writePin(c, "Y", (readPin(c, "A") ^ readPin(c, "B")) ? 1 : 0);
                } else if (c.type == "$_MUX_") {
                    changed |= writePin(c, "Y", readPin(c, "S") ? readPin(c, "B") : readPin(c, "A"));
                } else if (c.type == "$__ICE40_CARRY_WRAPPER") {
                    const int a = readPin(c, "A"), b = readPin(c, "B"), ci = readPin(c, "CI");
                    changed |= writePin(c, "CO", ((a & b) | (a & ci) | (b & ci)) ? 1 : 0);
                }
            }
            if (!changed) break;
        }
    };

    for (const auto& cycIn : inputCycles) {
        for (const auto& ps : ports) {
            if (!ps.isInput || ps.name == clockPort) continue;
            const auto it = cycIn.find(ps.name);
            const std::uint64_t val = (it != cycIn.end()) ? it->second : 0u;
            for (std::size_t b = 0; b < ps.bits.size(); ++b) {
                if (!ps.bits[b].isConst && ps.bits[b].netId >= 0) {
                    netVals[ps.bits[b].netId] = static_cast<int>((val >> b) & 1u);
                }
            }
        }
        settleComb();

        std::vector<int> nextStates(cells.size(), 0);
        for (std::size_t ci = 0; ci < cells.size(); ++ci) {
            const auto& c = cells[ci];
            if (c.type.rfind("SB_DFF", 0) == 0 || c.type.rfind("$_DFF", 0) == 0) {
                const bool hasEn = (c.type.find('E') != std::string::npos);
                const bool en = !hasEn || (readPin(c, "E", 1) != 0);
                const bool hasR = (c.type.find('R') != std::string::npos);
                const bool hasS = (c.type.find("SS") != std::string::npos || c.type == "SB_DFFS" || c.type == "SB_DFFES");
                const bool rst = hasR && (readPin(c, "R", 0) != 0);
                const bool set = hasS && (readPin(c, "S", 0) != 0);
                int qNext = c.dffState;
                if (rst) qNext = 0;
                else if (set) qNext = 1;
                else if (en) qNext = readPin(c, "D", 0) & 1;
                nextStates[ci] = qNext;
            }
        }
        for (std::size_t ci = 0; ci < cells.size(); ++ci) {
            if (cells[ci].type.rfind("SB_DFF", 0) == 0 || cells[ci].type.rfind("$_DFF", 0) == 0) {
                cells[ci].dffState = nextStates[ci];
            }
        }
        settleComb();

        std::map<std::string, std::uint64_t> outMap;
        for (const auto& ps : ports) {
            if (ps.isInput) continue;
            std::uint64_t acc = 0;
            for (std::size_t b = 0; b < ps.bits.size(); ++b) {
                const int bitVal = ps.bits[b].isConst ? ps.bits[b].constVal
                                                      : (netVals.count(ps.bits[b].netId) ? netVals.at(ps.bits[b].netId) : 0);
                if (bitVal) acc |= (std::uint64_t{1} << b);
            }
            outMap[ps.name] = acc;
        }
        res.cycleOutputs.push_back(std::move(outMap));
    }

    res.ok = true;
    return res;
}

} // namespace lab::digital
