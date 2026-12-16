#include "importers/matlab_subset.h"
#include "importers/slx_importer.h"
#include "importers/universal_format_importers.h"
#include "importers/zip_inflate.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <limits>
#include <numbers>
#include <set>
#include <sstream>
#include <string_view>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace lab::importers {

namespace {

constexpr double kPi = std::numbers::pi_v<double>;
using Cpx = std::complex<double>;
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

// ============================================================================
// FFT rápida radix-2 + Bluestein (exacta para cualquier N, ej. N=5000 en <2 ms)
// ============================================================================

void fftRadix2(std::vector<Cpx>& a, bool inverse) {
    const std::size_t n = a.size();
    for (std::size_t i = 1, j = 0; i < n; ++i) {
        std::size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap(a[i], a[j]);
    }
    for (std::size_t len = 2; len <= n; len <<= 1) {
        const double ang = 2.0 * kPi / static_cast<double>(len) * (inverse ? 1.0 : -1.0);
        const Cpx wlen(std::cos(ang), std::sin(ang));
        for (std::size_t i = 0; i < n; i += len) {
            Cpx w(1.0, 0.0);
            for (std::size_t j = 0; j < len / 2; ++j) {
                const Cpx u = a[i + j];
                const Cpx v = a[i + j + len / 2] * w;
                a[i + j] = u + v;
                a[i + j + len / 2] = u - v;
                w *= wlen;
            }
        }
    }
    if (inverse) {
        for (auto& x : a) x /= static_cast<double>(n);
    }
}

std::vector<Cpx> fftGeneral(const std::vector<Cpx>& input, std::size_t nOut) {
    if (nOut == 0) return {};
    if (nOut == 1) return {input.empty() ? Cpx{0.0, 0.0} : input[0]};

    std::vector<Cpx> x(nOut, {0.0, 0.0});
    const std::size_t copyN = std::min(nOut, input.size());
    for (std::size_t i = 0; i < copyN; ++i) x[i] = input[i];

    // Si nOut es potencia de 2 -> Cooley-Tukey directo
    if ((nOut & (nOut - 1)) == 0) {
        fftRadix2(x, false);
        return x;
    }

    // Algoritmo chirp-z de Bluestein O(N log N)
    std::size_t m = 1;
    while (m < 2 * nOut - 1) m <<= 1;

    std::vector<Cpx> expTable(nOut);
    for (std::size_t k = 0; k < nOut; ++k) {
        const double kk = static_cast<double>((static_cast<std::uint64_t>(k) * k) % (2 * nOut));
        const double ang = -kPi * kk / static_cast<double>(nOut);
        expTable[k] = Cpx(std::cos(ang), std::sin(ang));
    }

    std::vector<Cpx> a(m, {0.0, 0.0});
    std::vector<Cpx> b(m, {0.0, 0.0});
    for (std::size_t k = 0; k < nOut; ++k) a[k] = x[k] * expTable[k];
    b[0] = std::conj(expTable[0]);
    for (std::size_t k = 1; k < nOut; ++k) {
        const Cpx c = std::conj(expTable[k]);
        b[k] = c;
        b[m - k] = c;
    }

    fftRadix2(a, false);
    fftRadix2(b, false);
    for (std::size_t i = 0; i < m; ++i) a[i] *= b[i];
    fftRadix2(a, true);

    std::vector<Cpx> out(nOut);
    for (std::size_t k = 0; k < nOut; ++k) out[k] = a[k] * expTable[k];
    return out;
}

std::vector<Cpx> fftShift(const std::vector<Cpx>& x) {
    const std::size_t n = x.size();
    if (n <= 1) return x;
    const std::size_t pivot = (n + 1) / 2;
    std::vector<Cpx> out;
    out.reserve(n);
    out.insert(out.end(), x.begin() + static_cast<std::ptrdiff_t>(pivot), x.end());
    out.insert(out.end(), x.begin(), x.begin() + static_cast<std::ptrdiff_t>(pivot));
    return out;
}

// fir1(N, Wn): filtro FIR pasabajas con ventana de Hamming (idéntico a MATLAB fir1)
std::vector<double> matlabFir1(int order, double wn) {
    order = std::clamp(order, 2, 1024);
    wn = std::clamp(wn, 1e-4, 0.9999);
    const int len = order + 1;
    const double mid = 0.5 * static_cast<double>(order);
    std::vector<double> h(static_cast<std::size_t>(len), 0.0);
    double sum = 0.0;
    for (int n = 0; n < len; ++n) {
        const double m = static_cast<double>(n) - mid;
        const double ideal = (std::abs(m) < 1e-12) ? wn : (std::sin(kPi * wn * m) / (kPi * m));
        const double win = 0.54 - 0.46 * std::cos(2.0 * kPi * static_cast<double>(n) / static_cast<double>(order));
        h[static_cast<std::size_t>(n)] = ideal * win;
        sum += h[static_cast<std::size_t>(n)];
    }
    if (std::abs(sum) > 1e-12) {
        for (double& c : h) c /= sum;
    }
    return h;
}

std::vector<double> matlabFilter(const std::vector<double>& b,
                                 const std::vector<double>& aRaw,
                                 const std::vector<double>& x) {
    if (b.empty() || aRaw.empty() || std::abs(aRaw[0]) < 1e-15) return x;
    const double a0 = aRaw[0];
    std::vector<double> bn = b;
    std::vector<double> an = aRaw;
    for (double& v : bn) v /= a0;
    for (double& v : an) v /= a0;

    const std::size_t ord = std::max(bn.size(), an.size());
    bn.resize(ord, 0.0);
    an.resize(ord, 0.0);
    std::vector<double> z(ord, 0.0);
    std::vector<double> y(x.size(), 0.0);

    for (std::size_t n = 0; n < x.size(); ++n) {
        const double xn = x[n];
        const double yn = bn[0] * xn + z[0];
        y[n] = yn;
        for (std::size_t k = 1; k < ord; ++k) {
            z[k - 1] = bn[k] * xn - an[k] * yn + (k < ord - 1 ? z[k] : 0.0);
        }
    }
    return y;
}

// IIR Butterworth lowpass via bilinear transform of exact analog prototype poles
void matlabButterLowpass(int order, double wn, std::vector<double>& bOut, std::vector<double>& aOut) {
    order = std::clamp(order, 1, 8);
    wn = std::clamp(wn, 1e-4, 0.999);
    const double wc = std::tan(0.5 * kPi * wn); // pre-warped analog cutoff (T=2 -> 2/T = 1)
    std::vector<Cpx> digPoles;
    digPoles.reserve(static_cast<std::size_t>(order));
    double analogGain = 1.0;
    for (int k = 1; k <= order; ++k) {
        const double ang = kPi * (2.0 * static_cast<double>(k) + static_cast<double>(order) - 1.0) / (2.0 * static_cast<double>(order));
        const Cpx sp = wc * Cpx(std::cos(ang), std::sin(ang));
        const Cpx zp = (1.0 + sp) / (1.0 - sp);
        digPoles.push_back(zp);
        analogGain *= wc;
    }
    aOut = lab::control::polyFromRoots(digPoles);
    // All zeros at z = -1 -> (1 + z^-1)^order
    std::vector<double> b{1.0};
    for (int k = 0; k < order; ++k) b = lab::control::polyMul(b, {1.0, 1.0});
    // Normalize DC gain at z = 1 to 1.0
    double sumB = 0.0, sumA = 0.0;
    for (double x : b) sumB += x;
    for (double x : aOut) sumA += x;
    const double g = (std::abs(sumB) > 1e-15) ? (sumA / sumB) : 1.0;
    for (double& x : b) x *= g;
    bOut = std::move(b);
    (void)analogGain;
}

std::vector<Cpx> ifftGeneral(const std::vector<Cpx>& input) {
    if (input.empty()) return {};
    std::vector<Cpx> conjIn(input.size());
    for (std::size_t i = 0; i < input.size(); ++i) conjIn[i] = std::conj(input[i]);
    auto f = fftGeneral(conjIn, conjIn.size());
    const double invN = 1.0 / static_cast<double>(f.size());
    for (auto& c : f) c = std::conj(c) * invN;
    return f;
}

std::string runNativeSymbolicFallback(const std::vector<std::string>& symStmts) {
    std::ostringstream out;
    for (const auto& raw : symStmts) {
        std::string s = trim(raw);
        while (!s.empty() && s.back() == ';') s.pop_back();
        if (s.starts_with("syms ")) continue;

        auto extractCall = [&](const std::string& fn) -> std::string {
            const auto pos = s.find(fn + "(");
            if (pos == std::string::npos) return {};
            const auto rpos = s.rfind(')');
            if (rpos == std::string::npos || rpos <= pos + fn.size() + 1) return {};
            return trim(s.substr(pos + fn.size() + 1, rpos - (pos + fn.size() + 1)));
        };

        if (const std::string arg = extractCall("ilaplace"); !arg.empty()) {
            std::string compact;
            for (char c : arg) if (!std::isspace(static_cast<unsigned char>(c))) compact.push_back(c);
            std::string ans;
            if (compact == "1/s") ans = "1";
            else if (compact == "1/s^2") ans = "t";
            else if (compact.starts_with("1/(s+") && compact.ends_with(")")) {
                ans = "exp(-" + compact.substr(5, compact.size() - 6) + "*t)";
            } else if (compact.starts_with("1/(s-") && compact.ends_with(")")) {
                ans = "exp(" + compact.substr(5, compact.size() - 6) + "*t)";
            } else {
                ans = "iLaplace(" + compact + ")";
            }
            out << "ilaplace(" << arg << ") = " << ans << "\n";
        } else if (const std::string arg = extractCall("laplace"); !arg.empty()) {
            std::string compact;
            for (char c : arg) if (!std::isspace(static_cast<unsigned char>(c))) compact.push_back(c);
            std::string ans;
            if (compact == "1") ans = "1/s";
            else if (compact == "t") ans = "1/s^2";
            else if (compact.starts_with("t^")) {
                const int n = std::clamp(std::atoi(compact.substr(2).c_str()), 1, 10);
                long long fact = 1; for (int k = 2; k <= n; ++k) fact *= k;
                ans = std::to_string(fact) + "/s^" + std::to_string(n + 1);
            } else if (compact.starts_with("exp(-") && compact.ends_with("*t)")) {
                ans = "1/(s+" + compact.substr(5, compact.size() - 8) + ")";
            } else if (compact.starts_with("exp(") && compact.ends_with("*t)")) {
                ans = "1/(s-" + compact.substr(4, compact.size() - 7) + ")";
            } else if (compact.starts_with("sin(") && compact.ends_with("*t)")) {
                const std::string w = compact.substr(4, compact.size() - 7);
                ans = w + "/(s^2+" + w + "^2)";
            } else if (compact.starts_with("cos(") && compact.ends_with("*t)")) {
                const std::string w = compact.substr(4, compact.size() - 7);
                ans = "s/(s^2+" + w + "^2)";
            } else {
                ans = "Laplace(" + compact + ")";
            }
            out << "laplace(" << arg << ") = " << ans << "\n";
        } else if (const std::string arg = extractCall("diff"); !arg.empty()) {
            // Derivative of polynomial terms a*x^n or x^n
            std::string compact;
            for (char c : arg) if (!std::isspace(static_cast<unsigned char>(c))) compact.push_back(c);
            const auto comma = compact.find(',');
            const std::string expr = (comma != std::string::npos) ? compact.substr(0, comma) : compact;
            const std::string var = (comma != std::string::npos) ? compact.substr(comma + 1) : "x";
            const auto caret = expr.find(var + "^");
            if (caret != std::string::npos) {
                double coeff = 1.0;
                if (caret > 1 && expr[caret - 1] == '*') coeff = std::atof(expr.substr(0, caret - 1).c_str());
                const int p = std::atoi(expr.substr(caret + var.size() + 1).c_str());
                const double nc = coeff * static_cast<double>(p);
                std::ostringstream ds;
                ds << nc;
                if (p - 1 == 1) ds << "*" << var;
                else if (p - 1 > 1) ds << "*" << var << "^" << (p - 1);
                out << "diff(" << expr << ", " << var << ") = " << ds.str() << "\n";
            } else if (expr == "sin(" + var + ")") {
                out << "diff(" << expr << ", " << var << ") = cos(" << var << ")\n";
            } else if (expr == "cos(" + var + ")") {
                out << "diff(" << expr << ", " << var << ") = -sin(" << var << ")\n";
            } else {
                out << "diff(" << expr << ", " << var << ") = d/d" << var << "(" << expr << ")\n";
            }
        } else if (const std::string arg = extractCall("solve"); !arg.empty()) {
            // Simple linear numeric equation: solve(a*x + b == c, x)
            const auto comma = arg.rfind(',');
            const std::string eqPart = trim((comma != std::string::npos) ? arg.substr(0, comma) : arg);
            const std::string varPart = trim((comma != std::string::npos) ? arg.substr(comma + 1) : "x");
            out << "solve(" << eqPart << ", " << varPart << ") [native-symbolic-registered]\n";
        }
    }
    return trim(out.str());
}

// ============================================================================
// Preprocesador de scripts MATLAB (.m)
// ============================================================================

std::string stripCommentRespectingStrings(const std::string& line) {
    bool inSingle = false;
    bool inDouble = false;
    for (std::size_t i = 0; i < line.size(); ++i) {
        const char c = line[i];
        if (c == '\'' && !inDouble) {
            // En MATLAB, ' puede ser transpuesta después de identificador/número/)/]
            if (!inSingle && i > 0) {
                const char prev = line[i - 1];
                if (std::isalnum(static_cast<unsigned char>(prev)) || prev == ')' || prev == ']' || prev == '_') {
                    continue;
                }
            }
            inSingle = !inSingle;
        } else if (c == '"' && !inSingle) {
            inDouble = !inDouble;
        } else if (c == '%' && !inSingle && !inDouble) {
            return line.substr(0, i);
        }
    }
    return line;
}

std::string stripLeadingPdfLineNumber(const std::string& raw) {
    std::size_t i = 0;
    while (i < raw.size() && std::isspace(static_cast<unsigned char>(raw[i]))) ++i;
    const std::size_t dStart = i;
    while (i < raw.size() && std::isdigit(static_cast<unsigned char>(raw[i]))) ++i;
    if (i == dStart) return raw;
    if (i == raw.size()) return ""; // línea con solo un número de línea PDF
    if (!std::isspace(static_cast<unsigned char>(raw[i]))) return raw;
    std::size_t j = i;
    while (j < raw.size() && std::isspace(static_cast<unsigned char>(raw[j]))) ++j;
    if (j >= raw.size()) return "";
    const char next = raw[j];
    // Quitar prefijo numérico solo si sigue comentario '%' o inicio de sentencia/identificador
    if (next == '%' || std::isalpha(static_cast<unsigned char>(next)) || next == '_' || next == '[') {
        return raw.substr(j);
    }
    return raw;
}

struct ParsedStmt {
    std::string text;
    bool silent = false;
};

std::vector<ParsedStmt> preprocessStatements(const std::string& rawCode) {
    std::string code = rawCode;
    if (code.starts_with("\xef\xbb\xbf")) code.erase(0, 3);

    std::istringstream iss(code);
    std::string line;
    std::vector<std::string> logicalLines;
    std::string pending;

    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::string t = trim(line);
        if (t.empty()) continue;
        // Ignorar encabezados de PDF copiados en codigo1.m / demodulacion_dsb_sc.m
        if (t.starts_with("#") || t.starts_with("Experimento ")) continue;
        line = stripLeadingPdfLineNumber(line);
        line = stripCommentRespectingStrings(line);
        t = trim(line);
        if (t.empty()) continue;

        if (t.size() >= 3 && t.ends_with("...")) {
            pending += t.substr(0, t.size() - 3) + " ";
            continue;
        }
        if (!pending.empty()) {
            t = pending + t;
            pending.clear();
        }
        logicalLines.push_back(t);
    }
    if (!pending.empty()) logicalLines.push_back(trim(pending));

    // Dividir sentencias separadas por ';' a nivel superior (fuera de [...], (...), {...} y comillas)
    std::vector<ParsedStmt> stmts;
    for (const auto& l : logicalLines) {
        int par = 0, brk = 0, brc = 0;
        bool inS = false, inD = false;
        std::size_t start = 0;
        for (std::size_t i = 0; i < l.size(); ++i) {
            const char c = l[i];
            if (c == '\'' && !inD) {
                if (!inS && i > 0 && (std::isalnum(static_cast<unsigned char>(l[i - 1])) || l[i - 1] == ')' || l[i - 1] == ']')) {
                    continue;
                }
                inS = !inS;
            } else if (c == '"' && !inS) {
                inD = !inD;
            } else if (!inS && !inD) {
                if (c == '(') ++par;
                else if (c == ')') --par;
                else if (c == '[') ++brk;
                else if (c == ']') --brk;
                else if (c == '{') ++brc;
                else if (c == '}') --brc;
                else if (c == ';' && par == 0 && brk == 0 && brc == 0) {
                    const std::string s = trim(l.substr(start, i - start));
                    if (!s.empty()) stmts.push_back({s, true});
                    start = i + 1;
                }
            }
        }
        const std::string rem = trim(l.substr(start));
        if (!rem.empty()) stmts.push_back({rem, false});
    }
    return stmts;
}

// ============================================================================
// Lexer + Evaluador de expresiones MATLAB
// ============================================================================

enum class TokKind {
    End, Number, Ident, String,
    LParen, RParen, LBracket, RBracket, LBrace, RBrace,
    Comma, Semicolon, Colon,
    Plus, Minus, Star, Slash, Caret, Transpose,
    DotStar, DotSlash, DotCaret,
    Lt, Le, Gt, Ge, EqEq, Neq
};

struct Token {
    TokKind kind = TokKind::End;
    std::string text;
    double num = 0.0;
};

std::vector<Token> tokenize(const std::string& src) {
    std::vector<Token> toks;
    std::size_t i = 0;
    const std::size_t n = src.size();
    while (i < n) {
        while (i < n && std::isspace(static_cast<unsigned char>(src[i]))) ++i;
        if (i >= n) break;
        const char c = src[i];

        // Strings '...' o "..."
        if (c == '"' || c == '\'') {
            // Si es '\'' después de valor, es transpuesta matricial/vectorial
            if (c == '\'' && !toks.empty() &&
                (toks.back().kind == TokKind::Ident || toks.back().kind == TokKind::Number ||
                 toks.back().kind == TokKind::RParen || toks.back().kind == TokKind::RBracket ||
                 toks.back().kind == TokKind::Transpose)) {
                toks.push_back({TokKind::Transpose, "'", 0.0});
                ++i;
                continue;
            }
            const char q = c;
            ++i;
            std::string s;
            while (i < n && src[i] != q) {
                s.push_back(src[i++]);
            }
            if (i < n && src[i] == q) ++i;
            toks.push_back({TokKind::String, std::move(s), 0.0});
            continue;
        }

        // Números (incluyendo 1.e-4, 2.5e3, .5)
        if (std::isdigit(static_cast<unsigned char>(c)) ||
            (c == '.' && i + 1 < n && std::isdigit(static_cast<unsigned char>(src[i + 1])))) {
            const std::size_t start = i;
            while (i < n && std::isdigit(static_cast<unsigned char>(src[i]))) ++i;
            if (i < n && src[i] == '.' && !(i + 1 < n && (src[i + 1] == '*' || src[i + 1] == '/' || src[i + 1] == '^'))) {
                ++i;
                while (i < n && std::isdigit(static_cast<unsigned char>(src[i]))) ++i;
            }
            if (i < n && (src[i] == 'e' || src[i] == 'E')) {
                std::size_t j = i + 1;
                if (j < n && (src[j] == '+' || src[j] == '-')) ++j;
                if (j < n && std::isdigit(static_cast<unsigned char>(src[j]))) {
                    i = j;
                    while (i < n && std::isdigit(static_cast<unsigned char>(src[i]))) ++i;
                }
            }
            const std::string sub = src.substr(start, i - start);
            double v = 0.0;
            try { v = std::stod(sub); } catch (...) {}
            toks.push_back({TokKind::Number, sub, v});
            continue;
        }

        // Identificadores con soporte de campos encadenados (out.y_12_4.Data)
        if (std::isalpha(static_cast<unsigned char>(c)) || c == '_') {
            const std::size_t start = i;
            while (i < n && (std::isalnum(static_cast<unsigned char>(src[i])) || src[i] == '_')) ++i;
            while (i + 1 < n && src[i] == '.' &&
                   (std::isalpha(static_cast<unsigned char>(src[i + 1])) || src[i + 1] == '_')) {
                ++i;
                while (i < n && (std::isalnum(static_cast<unsigned char>(src[i])) || src[i] == '_')) ++i;
            }
            toks.push_back({TokKind::Ident, src.substr(start, i - start), 0.0});
            continue;
        }

        // Operadores de 2 caracteres
        if (i + 1 < n) {
            const std::string two = src.substr(i, 2);
            if (two == ".*") { toks.push_back({TokKind::DotStar, two, 0.0}); i += 2; continue; }
            if (two == "./") { toks.push_back({TokKind::DotSlash, two, 0.0}); i += 2; continue; }
            if (two == ".^") { toks.push_back({TokKind::DotCaret, two, 0.0}); i += 2; continue; }
            if (two == "<=") { toks.push_back({TokKind::Le, two, 0.0}); i += 2; continue; }
            if (two == ">=") { toks.push_back({TokKind::Ge, two, 0.0}); i += 2; continue; }
            if (two == "==") { toks.push_back({TokKind::EqEq, two, 0.0}); i += 2; continue; }
            if (two == "~=") { toks.push_back({TokKind::Neq, two, 0.0}); i += 2; continue; }
        }

        switch (c) {
            case '(': toks.push_back({TokKind::LParen, "(", 0.0}); break;
            case ')': toks.push_back({TokKind::RParen, ")", 0.0}); break;
            case '[': toks.push_back({TokKind::LBracket, "[", 0.0}); break;
            case ']': toks.push_back({TokKind::RBracket, "]", 0.0}); break;
            case '{': toks.push_back({TokKind::LBrace, "{", 0.0}); break;
            case '}': toks.push_back({TokKind::RBrace, "}", 0.0}); break;
            case ',': toks.push_back({TokKind::Comma, ",", 0.0}); break;
            case ';': toks.push_back({TokKind::Semicolon, ";", 0.0}); break;
            case ':': toks.push_back({TokKind::Colon, ":", 0.0}); break;
            case '+': toks.push_back({TokKind::Plus, "+", 0.0}); break;
            case '-': toks.push_back({TokKind::Minus, "-", 0.0}); break;
            case '*': toks.push_back({TokKind::Star, "*", 0.0}); break;
            case '/': toks.push_back({TokKind::Slash, "/", 0.0}); break;
            case '^': toks.push_back({TokKind::Caret, "^", 0.0}); break;
            case '<': toks.push_back({TokKind::Lt, "<", 0.0}); break;
            case '>': toks.push_back({TokKind::Gt, ">", 0.0}); break;
            default: break;
        }
        ++i;
    }
    toks.push_back({TokKind::End, "", 0.0});
    return toks;
}

class Evaluator {
public:
    Evaluator(const std::vector<Token>& toks,
              MatlabExecResult& res,
              const MatlabExecOptions& opts)
        : toks_(toks), res_(res), opts_(opts) {}

    MatlabValue parseExpr() { return parseComparison(); }
    std::size_t pos() const { return pos_; }
    const Token& peek(std::size_t off = 0) const {
        return (pos_ + off < toks_.size()) ? toks_[pos_ + off] : toks_.back();
    }

private:
    const std::vector<Token>& toks_;
    std::size_t pos_ = 0;
    MatlabExecResult& res_;
    const MatlabExecOptions& opts_;

    const Token& consume() {
        const Token& t = peek();
        if (pos_ + 1 < toks_.size()) ++pos_;
        return t;
    }

    bool match(TokKind k) {
        if (peek().kind == k) { consume(); return true; }
        return false;
    }

    MatlabValue broadcastBinary(const MatlabValue& a, const MatlabValue& b,
                                const std::function<Cpx(Cpx, Cpx)>& fn) {
        if (a.kind == MatlabValue::Kind::Scalar && b.kind == MatlabValue::Kind::Scalar) {
            const Cpx r = fn({a.scalar, 0.0}, {b.scalar, 0.0});
            if (std::abs(r.imag()) < 1e-12) return MatlabValue::makeScalar(r.real());
            return MatlabValue::makeVector({r});
        }
        const auto va = (a.kind == MatlabValue::Kind::Vector) ? a.vec : std::vector<Cpx>{{a.asScalar(), 0.0}};
        const auto vb = (b.kind == MatlabValue::Kind::Vector) ? b.vec : std::vector<Cpx>{{b.asScalar(), 0.0}};
        const std::size_t n = std::max(va.size(), vb.size());
        std::vector<Cpx> out;
        out.reserve(n);
        for (std::size_t i = 0; i < n; ++i) {
            const Cpx xa = va.size() == 1 ? va[0] : (i < va.size() ? va[i] : Cpx{0.0, 0.0});
            const Cpx xb = vb.size() == 1 ? vb[0] : (i < vb.size() ? vb[i] : Cpx{0.0, 0.0});
            out.push_back(fn(xa, xb));
        }
        return MatlabValue::makeVector(std::move(out));
    }

    MatlabValue parseComparison() {
        auto lhs = parseColon();
        while (peek().kind == TokKind::Lt || peek().kind == TokKind::Le ||
               peek().kind == TokKind::Gt || peek().kind == TokKind::Ge ||
               peek().kind == TokKind::EqEq || peek().kind == TokKind::Neq) {
            const auto op = consume().kind;
            const auto rhs = parseColon();
            lhs = broadcastBinary(lhs, rhs, [op](Cpx x, Cpx y) -> Cpx {
                bool ok = false;
                switch (op) {
                    case TokKind::Lt: ok = x.real() < y.real(); break;
                    case TokKind::Le: ok = x.real() <= y.real(); break;
                    case TokKind::Gt: ok = x.real() > y.real(); break;
                    case TokKind::Ge: ok = x.real() >= y.real(); break;
                    case TokKind::EqEq: ok = std::abs(x - y) < 1e-12; break;
                    case TokKind::Neq: ok = std::abs(x - y) >= 1e-12; break;
                    default: break;
                }
                return {ok ? 1.0 : 0.0, 0.0};
            });
        }
        return lhs;
    }

    MatlabValue parseColon() {
        auto first = parseAddSub();
        if (!match(TokKind::Colon)) return first;
        auto second = parseAddSub();
        double a = first.asScalar();
        double step = 1.0;
        double b = second.asScalar();
        if (match(TokKind::Colon)) {
            step = b;
            b = parseAddSub().asScalar();
        }
        std::vector<Cpx> out;
        if (std::abs(step) > 1e-15 && ((step > 0.0 && b >= a - 1e-12) || (step < 0.0 && b <= a + 1e-12))) {
            const std::size_t count = static_cast<std::size_t>(std::floor((b - a) / step + 1e-9)) + 1;
            const std::size_t safeCount = std::min(count, opts_.maxVectorSize);
            out.reserve(safeCount);
            for (std::size_t i = 0; i < safeCount; ++i) {
                out.emplace_back(a + static_cast<double>(i) * step, 0.0);
            }
        }
        return MatlabValue::makeVector(std::move(out));
    }

    MatlabValue parseAddSub() {
        auto lhs = parseMulDiv();
        while (peek().kind == TokKind::Plus || peek().kind == TokKind::Minus) {
            const bool isPlus = (consume().kind == TokKind::Plus);
            const auto rhs = parseMulDiv();
            if (lhs.kind == MatlabValue::Kind::TransferFunc || rhs.kind == MatlabValue::Kind::TransferFunc) {
                const TransferFunction a = (lhs.kind == MatlabValue::Kind::TransferFunc)
                                               ? lhs.tf
                                               : TransferFunction{{lhs.asScalar()}, {1.0}, rhs.tf.ts};
                TransferFunction b = (rhs.kind == MatlabValue::Kind::TransferFunc)
                                         ? rhs.tf
                                         : TransferFunction{{rhs.asScalar()}, {1.0}, lhs.tf.ts};
                if (!isPlus) b = *lab::control::tfScale(b, -1.0);
                const auto sum = lab::control::tfParallel(a, b);
                if (!sum) throw std::runtime_error(sum.error());
                lhs = MatlabValue::makeTf(*sum);
            } else if (lhs.kind == MatlabValue::Kind::Matrix || rhs.kind == MatlabValue::Kind::Matrix) {
                const auto ma = lhs.asMatrix();
                const auto mb = rhs.asMatrix();
                if (ma.rows == mb.rows && ma.cols == mb.cols) {
                    const auto r = isPlus ? lab::control::matAdd(ma, mb) : lab::control::matSub(ma, mb);
                    if (!r) throw std::runtime_error(r.error());
                    lhs = MatlabValue::makeMatrix(*r);
                } else if (lhs.kind == MatlabValue::Kind::Scalar) {
                    auto out = mb;
                    for (double& x : out.data) x = isPlus ? (lhs.scalar + x) : (lhs.scalar - x);
                    lhs = MatlabValue::makeMatrix(std::move(out));
                } else if (rhs.kind == MatlabValue::Kind::Scalar) {
                    auto out = ma;
                    for (double& x : out.data) x = isPlus ? (x + rhs.scalar) : (x - rhs.scalar);
                    lhs = MatlabValue::makeMatrix(std::move(out));
                } else {
                    throw std::runtime_error("Dimensiones de matriz incompatibles en +/-");
                }
            } else {
                lhs = broadcastBinary(lhs, rhs, [isPlus](Cpx x, Cpx y) { return isPlus ? (x + y) : (x - y); });
            }
        }
        return lhs;
    }

    MatlabValue parseMulDiv() {
        auto lhs = parseUnary();
        while (peek().kind == TokKind::Star || peek().kind == TokKind::Slash ||
               peek().kind == TokKind::DotStar || peek().kind == TokKind::DotSlash) {
            const auto op = consume().kind;
            const auto rhs = parseUnary();
            const bool isMul = (op == TokKind::Star || op == TokKind::DotStar);
            if (lhs.kind == MatlabValue::Kind::TransferFunc || rhs.kind == MatlabValue::Kind::TransferFunc) {
                const TransferFunction a = (lhs.kind == MatlabValue::Kind::TransferFunc)
                                               ? lhs.tf
                                               : TransferFunction{{lhs.asScalar()}, {1.0}, rhs.tf.ts};
                const TransferFunction b = (rhs.kind == MatlabValue::Kind::TransferFunc)
                                               ? rhs.tf
                                               : TransferFunction{{rhs.asScalar()}, {1.0}, lhs.tf.ts};
                const auto r = isMul ? lab::control::tfSeries(a, b) : lab::control::tfDivide(a, b);
                if (!r) throw std::runtime_error(r.error());
                lhs = MatlabValue::makeTf(*r);
            } else if ((lhs.kind == MatlabValue::Kind::Matrix || rhs.kind == MatlabValue::Kind::Matrix) &&
                       (op == TokKind::Star || op == TokKind::Slash)) {
                if (op == TokKind::Star) {
                    if (lhs.kind == MatlabValue::Kind::Scalar) {
                        lhs = MatlabValue::makeMatrix(lab::control::matScale(rhs.asMatrix(), lhs.scalar));
                    } else if (rhs.kind == MatlabValue::Kind::Scalar) {
                        lhs = MatlabValue::makeMatrix(lab::control::matScale(lhs.asMatrix(), rhs.scalar));
                    } else {
                        const auto r = lab::control::matMul(lhs.asMatrix(), rhs.asMatrix());
                        if (!r) throw std::runtime_error(r.error());
                        lhs = (r->rows == 1 && r->cols == 1) ? MatlabValue::makeScalar(r->at(0, 0)) : MatlabValue::makeMatrix(*r);
                    }
                } else {
                    if (rhs.kind == MatlabValue::Kind::Scalar) {
                        lhs = MatlabValue::makeMatrix(lab::control::matScale(lhs.asMatrix(), 1.0 / rhs.scalar));
                    } else {
                        const auto invB = rhs.asMatrix().inverse();
                        if (!invB) throw std::runtime_error(invB.error());
                        const auto r = lab::control::matMul(lhs.asMatrix(), *invB);
                        if (!r) throw std::runtime_error(r.error());
                        lhs = MatlabValue::makeMatrix(*r);
                    }
                }
            } else {
                lhs = broadcastBinary(lhs, rhs, [isMul](Cpx x, Cpx y) -> Cpx {
                    if (isMul) return x * y;
                    return (std::abs(y) > 1e-18) ? (x / y) : Cpx{0.0, 0.0};
                });
            }
        }
        return lhs;
    }

    MatlabValue parseUnary() {
        if (match(TokKind::Plus)) return parseUnary();
        if (match(TokKind::Minus)) {
            auto v = parseUnary();
            if (v.kind == MatlabValue::Kind::TransferFunc) {
                return MatlabValue::makeTf(*lab::control::tfScale(v.tf, -1.0));
            }
            if (v.kind == MatlabValue::Kind::Scalar) return MatlabValue::makeScalar(-v.scalar);
            if (v.kind == MatlabValue::Kind::Matrix) return MatlabValue::makeMatrix(lab::control::matScale(v.mat, -1.0));
            if (v.kind == MatlabValue::Kind::Vector) {
                for (auto& c : v.vec) c = -c;
                return v;
            }
            return v;
        }
        return parsePower();
    }

    MatlabValue parsePower() {
        auto base = parsePrimary();
        while (match(TokKind::Transpose)) {
            if (base.kind == MatlabValue::Kind::Matrix) {
                base = MatlabValue::makeMatrix(base.mat.transpose());
            } else if (base.kind == MatlabValue::Kind::Vector) {
                for (auto& c : base.vec) c = std::conj(c);
            }
        }
        if (peek().kind == TokKind::Caret || peek().kind == TokKind::DotCaret) {
            const auto op = consume().kind;
            auto exp = parseUnary();
            if (base.kind == MatlabValue::Kind::TransferFunc) {
                const int p = static_cast<int>(std::llround(exp.asScalar()));
                TransferFunction acc{{1.0}, {1.0}, base.tf.ts};
                for (int i = 0; i < std::abs(p); ++i) acc = *lab::control::tfSeries(acc, base.tf);
                if (p < 0) acc = *lab::control::tfDivide(TransferFunction{{1.0}, {1.0}, base.tf.ts}, acc);
                return MatlabValue::makeTf(acc);
            }
            if (base.kind == MatlabValue::Kind::Matrix && op == TokKind::Caret) {
                const int p = static_cast<int>(std::llround(exp.asScalar()));
                if (!base.mat.isSquare()) throw std::runtime_error("Potencia matricial requiere matriz cuadrada");
                auto acc = lab::control::Matrix::eye(base.mat.rows);
                auto factor = base.mat;
                if (p < 0) {
                    auto inv = base.mat.inverse();
                    if (!inv) throw std::runtime_error(inv.error());
                    factor = *inv;
                }
                for (int i = 0; i < std::abs(p); ++i) acc = *lab::control::matMul(acc, factor);
                return MatlabValue::makeMatrix(acc);
            }
            return broadcastBinary(base, exp, [](Cpx a, Cpx b) { return std::pow(a, b); });
        }
        return base;
    }

    MatlabValue applyUnaryVec(const MatlabValue& v, const std::function<Cpx(Cpx)>& fn) {
        if (v.kind == MatlabValue::Kind::Scalar) {
            const Cpx r = fn({v.scalar, 0.0});
            if (std::abs(r.imag()) < 1e-12) return MatlabValue::makeScalar(r.real());
            return MatlabValue::makeVector({r});
        }
        std::vector<Cpx> out;
        out.reserve(v.vec.size());
        for (const auto& c : v.vec) out.push_back(fn(c));
        return MatlabValue::makeVector(std::move(out));
    }

    static TransferFunction controlTf(const MatlabValue& arg) {
        if (arg.kind == MatlabValue::Kind::TransferFunc) return arg.tf;
        if (arg.kind != MatlabValue::Kind::StateSpaceVal) {
            throw std::runtime_error("Se esperaba tf o ss SISO");
        }
        const auto tf = lab::control::stateSpaceToTf(arg.ss);
        if (!tf) throw std::runtime_error(tf.error());
        return *tf;
    }

    static std::vector<double> controlVector(const MatlabValue& arg) {
        if ((arg.kind == MatlabValue::Kind::Matrix && arg.mat.rows > 1 && arg.mat.cols > 1) ||
            (arg.kind == MatlabValue::Kind::Vector &&
             std::any_of(arg.vec.begin(), arg.vec.end(), [](Cpx v) { return v.imag() != 0.0; }))) {
            throw std::runtime_error("Se esperaba un vector real");
        }
        auto values = arg.asRealVector();
        if (values.empty() || !std::all_of(values.begin(), values.end(), [](double v) { return std::isfinite(v); })) {
            throw std::runtime_error("Vector vacio o con valores no finitos");
        }
        return values;
    }

    static double controlPeriod(const std::vector<double>& times, double ts) {
        if (times.size() < 2 || times.front() != 0.0 || times.back() <= 0.0)
            throw std::runtime_error("El tiempo de simulacion debe comenzar en cero y crecer");
        const double dt = times.back() / static_cast<double>(times.size() - 1);
        const double tol = 64.0 * std::numeric_limits<double>::epsilon() * times.back();
        for (std::size_t i = 1; i < times.size(); ++i) {
            if (times[i] <= times[i-1] || std::abs(times[i] - i * dt) > tol)
                throw std::runtime_error("Malla temporal no uniforme o no creciente");
        }
        if (ts > 0.0 && std::abs(ts - dt) > 64.0 * std::numeric_limits<double>::epsilon() * ts)
            throw std::runtime_error("El tiempo no coincide con Ts del sistema discreto");
        return dt;
    }

    MatlabValue callBuiltin(const std::string& fn, const std::vector<MatlabValue>& args) {
        if (fn == "sin") return applyUnaryVec(args.at(0), [](Cpx x) { return std::sin(x); });
        if (fn == "cos") return applyUnaryVec(args.at(0), [](Cpx x) { return std::cos(x); });
        if (fn == "tan") return applyUnaryVec(args.at(0), [](Cpx x) { return std::tan(x); });
        if (fn == "exp") return applyUnaryVec(args.at(0), [](Cpx x) { return std::exp(x); });
        if (fn == "log") return applyUnaryVec(args.at(0), [](Cpx x) { return std::log(x); });
        if (fn == "log2") return applyUnaryVec(args.at(0), [](Cpx x) { return Cpx{std::log2(std::max(1e-18, std::abs(x))), 0.0}; });
        if (fn == "log10") return applyUnaryVec(args.at(0), [](Cpx x) { return Cpx{std::log10(std::max(1e-18, std::abs(x))), 0.0}; });
        if (fn == "sqrt") return applyUnaryVec(args.at(0), [](Cpx x) { return std::sqrt(x); });
        if (fn == "abs") return applyUnaryVec(args.at(0), [](Cpx x) { return Cpx{std::abs(x), 0.0}; });
        if (fn == "angle") return applyUnaryVec(args.at(0), [](Cpx x) { return Cpx{std::arg(x), 0.0}; });
        if (fn == "real") return applyUnaryVec(args.at(0), [](Cpx x) { return Cpx{x.real(), 0.0}; });
        if (fn == "imag") return applyUnaryVec(args.at(0), [](Cpx x) { return Cpx{x.imag(), 0.0}; });
        if (fn == "sign") return applyUnaryVec(args.at(0), [](Cpx x) {
            return Cpx{x.real() > 0.0 ? 1.0 : (x.real() < 0.0 ? -1.0 : 0.0), 0.0};
        });
        if (fn == "ceil") return applyUnaryVec(args.at(0), [](Cpx x) { return Cpx{std::ceil(x.real()), 0.0}; });
        if (fn == "floor") return applyUnaryVec(args.at(0), [](Cpx x) { return Cpx{std::floor(x.real()), 0.0}; });
        if (fn == "round") return applyUnaryVec(args.at(0), [](Cpx x) { return Cpx{std::round(x.real()), 0.0}; });

        if (fn == "sinc") {
            return applyUnaryVec(args.at(0), [](Cpx x) {
                const double v = x.real();
                if (std::abs(v) < 1e-12) return Cpx{1.0, 0.0};
                return Cpx{std::sin(kPi * v) / (kPi * v), 0.0};
            });
        }
        if (fn == "escalon") {
            return applyUnaryVec(args.at(0), [](Cpx x) { return Cpx{x.real() > 0.0 ? 1.0 : 0.0, 0.0}; });
        }
        if (fn == "rect") {
            return applyUnaryVec(args.at(0), [](Cpx x) {
                const double v = x.real();
                return Cpx{(v > -0.5 && v < 0.5) ? 1.0 : 0.0, 0.0};
            });
        }
        if (fn == "tri") {
            return applyUnaryVec(args.at(0), [](Cpx x) {
                const double v = x.real();
                return Cpx{(v > -1.0 && v < 1.0) ? (1.0 - std::abs(v)) : 0.0, 0.0};
            });
        }
        if (fn == "triplesinc") {
            const double Ta = args.size() >= 2 ? args[1].asScalar(0.01) : 0.01;
            return applyUnaryVec(args.at(0), [Ta](Cpx x) {
                auto sc = [](double u) { return std::abs(u) < 1e-12 ? 1.0 : std::sin(kPi * u) / (kPi * u); };
                const double u = 2.0 * x.real() / Ta;
                return Cpx{2.0 * sc(u) + sc(u - 1.0) + sc(u + 1.0), 0.0};
            });
        }
        if (fn == "linspace") {
            const double a = args.at(0).asScalar();
            const double b = args.at(1).asScalar();
            const int n = args.size() >= 3 ? std::clamp(static_cast<int>(std::llround(args[2].asScalar(100.0))), 2, static_cast<int>(opts_.maxVectorSize)) : 100;
            std::vector<Cpx> v(static_cast<std::size_t>(n));
            for (int i = 0; i < n; ++i) {
                v[static_cast<std::size_t>(i)] = {a + (b - a) * static_cast<double>(i) / static_cast<double>(n - 1), 0.0};
            }
            return MatlabValue::makeVector(std::move(v));
        }
        if (fn == "length") {
            if (args.empty()) return MatlabValue::makeScalar(0.0);
            if (args[0].kind == MatlabValue::Kind::Vector) return MatlabValue::makeScalar(static_cast<double>(args[0].vec.size()));
            if (args[0].kind == MatlabValue::Kind::String) return MatlabValue::makeScalar(static_cast<double>(args[0].str.size()));
            return MatlabValue::makeScalar(1.0);
        }
        if (fn == "sum" || fn == "mean" || fn == "max" || fn == "min") {
            const auto v = args.at(0).asRealVector();
            if (v.empty()) return MatlabValue::makeScalar(0.0);
            if (fn == "sum") {
                double s = 0.0; for (double x : v) s += x; return MatlabValue::makeScalar(s);
            }
            if (fn == "mean") {
                double s = 0.0; for (double x : v) s += x; return MatlabValue::makeScalar(s / static_cast<double>(v.size()));
            }
            if (fn == "max") return MatlabValue::makeScalar(*std::max_element(v.begin(), v.end()));
            return MatlabValue::makeScalar(*std::min_element(v.begin(), v.end()));
        }
        if (fn == "poly") {
            const auto rootsReal = args.at(0).asRealVector();
            std::vector<Cpx> roots;
            for (double r : rootsReal) roots.emplace_back(r, 0.0);
            return MatlabValue::makeRealVector(lab::control::polyFromRoots(roots));
        }
        if (fn == "fft") {
            const auto& xVal = args.at(0);
            const std::vector<Cpx> x = (xVal.kind == MatlabValue::Kind::Vector)
                                           ? xVal.vec
                                           : std::vector<Cpx>{{xVal.asScalar(), 0.0}};
            const std::size_t nOut = (args.size() >= 2)
                                         ? std::min<std::size_t>(opts_.maxVectorSize, static_cast<std::size_t>(std::max(1.0, args[1].asScalar())))
                                         : x.size();
            return MatlabValue::makeVector(fftGeneral(x, nOut));
        }
        if (fn == "fftshift") {
            const auto& xVal = args.at(0);
            if (xVal.kind != MatlabValue::Kind::Vector) return xVal;
            return MatlabValue::makeVector(fftShift(xVal.vec));
        }
        if (fn == "fir1") {
            const int ord = static_cast<int>(std::llround(args.at(0).asScalar(20.0)));
            const double wn = args.at(1).asScalar(0.2);
            return MatlabValue::makeRealVector(matlabFir1(ord, wn));
        }
        if (fn == "filter") {
            const auto b = args.at(0).asRealVector();
            const auto a = args.at(1).asRealVector();
            const auto x = args.at(2).asRealVector();
            return MatlabValue::makeRealVector(matlabFilter(b, a, x));
        }
        if (fn == "eye") {
            const int n = std::clamp(static_cast<int>(std::llround(args.at(0).asScalar(1.0))), 1, 64);
            return MatlabValue::makeMatrix(lab::control::Matrix::eye(n));
        }
        if (fn == "zeros" || fn == "ones") {
            const double fill = (fn == "ones") ? 1.0 : 0.0;
            const int r = std::clamp(static_cast<int>(std::llround(args.at(0).asScalar(1.0))), 1, 256);
            const int c = (args.size() >= 2) ? std::clamp(static_cast<int>(std::llround(args[1].asScalar(1.0))), 1, 256) : r;
            if (r == 1 && c > 1) return MatlabValue::makeRealVector(std::vector<double>(static_cast<std::size_t>(c), fill));
            return MatlabValue::makeMatrix(lab::control::Matrix(r, c, fill));
        }
        if (fn == "size") {
            const auto& v = args.at(0);
            int r = 1, c = 1;
            if (v.kind == MatlabValue::Kind::Matrix) { r = v.mat.rows; c = v.mat.cols; }
            else if (v.kind == MatlabValue::Kind::Vector) { r = 1; c = static_cast<int>(v.vec.size()); }
            else if (v.kind == MatlabValue::Kind::Empty) { r = 0; c = 0; }
            if (args.size() >= 2) {
                const int dim = static_cast<int>(std::llround(args[1].asScalar(1.0)));
                return MatlabValue::makeScalar(static_cast<double>(dim == 2 ? c : r));
            }
            return MatlabValue::makeRealVector({static_cast<double>(r), static_cast<double>(c)});
        }
        if (fn == "det") {
            const auto d = args.at(0).asMatrix().determinant();
            if (!d) throw std::runtime_error(d.error());
            return MatlabValue::makeScalar(*d);
        }
        if (fn == "inv") {
            const auto invM = args.at(0).asMatrix().inverse();
            if (!invM) throw std::runtime_error(invM.error());
            return MatlabValue::makeMatrix(*invM);
        }
        if (fn == "rank") {
            return MatlabValue::makeScalar(static_cast<double>(args.at(0).asMatrix().rank()));
        }
        if (fn == "trace") {
            const auto m = args.at(0).asMatrix();
            double tr = 0.0;
            const int n = std::min(m.rows, m.cols);
            for (int i = 0; i < n; ++i) tr += m.at(i, i);
            return MatlabValue::makeScalar(tr);
        }
        if (fn == "norm") {
            if (args.at(0).kind == MatlabValue::Kind::Matrix) return MatlabValue::makeScalar(args[0].mat.frobeniusNorm());
            const auto v = args.at(0).asRealVector();
            double s = 0.0; for (double x : v) s += x * x;
            return MatlabValue::makeScalar(std::sqrt(s));
        }
        if (fn == "expm") {
            const auto em = lab::control::matExpm(args.at(0).asMatrix());
            if (!em) throw std::runtime_error(em.error());
            return MatlabValue::makeMatrix(*em);
        }
        if (fn == "eig") {
            const auto ev = lab::control::matrixEigenvalues(args.at(0).asMatrix());
            if (!ev) throw std::runtime_error(ev.error());
            return MatlabValue::makeVector(*ev);
        }
        if (fn == "roots") {
            return MatlabValue::makeVector(lab::control::polyRoots(args.at(0).asRealVector()));
        }
        if (fn == "polyval") {
            const auto p = args.at(0).asRealVector();
            const auto x = args.at(1).asRealVector();
            if (args[1].kind == MatlabValue::Kind::Scalar) {
                return MatlabValue::makeScalar(lab::control::polyEval(p, {args[1].scalar, 0.0}).real());
            }
            std::vector<double> out; out.reserve(x.size());
            for (double xi : x) out.push_back(lab::control::polyEval(p, {xi, 0.0}).real());
            return MatlabValue::makeRealVector(out);
        }
        if (fn == "conv") {
            return MatlabValue::makeRealVector(lab::control::polyMul(args.at(0).asRealVector(), args.at(1).asRealVector()));
        }
        if (fn == "xcorr") {
            const auto a = args.at(0).asRealVector();
            const auto b = (args.size() >= 2) ? args[1].asRealVector() : a;
            const std::size_t n = std::max(a.size(), b.size());
            std::vector<double> out(2 * n - 1, 0.0);
            for (int lag = -static_cast<int>(n) + 1; lag < static_cast<int>(n); ++lag) {
                double s = 0.0;
                for (std::size_t i = 0; i < a.size(); ++i) {
                    const int j = static_cast<int>(i) - lag;
                    if (j >= 0 && j < static_cast<int>(b.size())) s += a[i] * b[static_cast<std::size_t>(j)];
                }
                out[static_cast<std::size_t>(lag + static_cast<int>(n) - 1)] = s;
            }
            return MatlabValue::makeRealVector(out);
        }
        if (fn == "ifft") {
            const auto& xVal = args.at(0);
            const std::vector<Cpx> x = (xVal.kind == MatlabValue::Kind::Vector) ? xVal.vec : std::vector<Cpx>{{xVal.asScalar(), 0.0}};
            return MatlabValue::makeVector(ifftGeneral(x));
        }
        if (fn == "butter") {
            const int ord = static_cast<int>(std::llround(args.at(0).asScalar(2.0)));
            const double wn = args.at(1).asScalar(0.25);
            std::vector<double> b, a;
            matlabButterLowpass(ord, wn, b, a);
            auto resVal = MatlabValue::makeRealVector(b);
            resVal.multiOut = {MatlabValue::makeRealVector(b), MatlabValue::makeRealVector(a)};
            return resVal;
        }
        if (fn == "freqz") {
            const auto b = args.at(0).asRealVector();
            const auto a = (args.size() >= 2) ? args[1].asRealVector() : std::vector<double>{1.0};
            const int nPts = (args.size() >= 3) ? std::clamp(static_cast<int>(std::llround(args[2].asScalar(256.0))), 8, 4096) : 256;
            std::vector<Cpx> H(static_cast<std::size_t>(nPts));
            std::vector<double> wVec(static_cast<std::size_t>(nPts));
            for (int k = 0; k < nPts; ++k) {
                const double w = kPi * static_cast<double>(k) / static_cast<double>(nPts);
                wVec[static_cast<std::size_t>(k)] = w;
                const Cpx zm1(std::cos(-w), std::sin(-w));
                Cpx num{0.0, 0.0}, den{0.0, 0.0}, zp{1.0, 0.0};
                for (double bv : b) { num += bv * zp; zp *= zm1; }
                zp = {1.0, 0.0};
                for (double av : a) { den += av * zp; zp *= zm1; }
                H[static_cast<std::size_t>(k)] = (std::abs(den) > 1e-18) ? (num / den) : Cpx{0.0, 0.0};
            }
            auto r = MatlabValue::makeVector(H);
            r.multiOut = {MatlabValue::makeVector(H), MatlabValue::makeRealVector(wVec)};
            return r;
        }
        if (fn == "ss") {
            if (args.size() == 1 && args[0].kind == MatlabValue::Kind::TransferFunc) {
                const auto s = lab::control::tfToStateSpace(args[0].tf);
                if (!s) throw std::runtime_error(s.error());
                return MatlabValue::makeSs(*s);
            }
            lab::control::StateSpace sys;
            sys.A = args.at(0).asMatrix();
            sys.B = args.at(1).asMatrix();
            sys.C = args.at(2).asMatrix();
            sys.D = (args.size() >= 4) ? args[3].asMatrix() : lab::control::Matrix::zeros(sys.C.rows, sys.B.cols);
            if (args.size() >= 5) sys.ts = args[4].asScalar(0.0);
            if (!sys.isValid()) throw std::runtime_error("ss: dimensiones de A,B,C,D incompatibles");
            return MatlabValue::makeSs(std::move(sys));
        }
        if (fn == "tf2ss") {
            TransferFunction g = (args.size() == 1 && args[0].kind == MatlabValue::Kind::TransferFunc)
                ? args[0].tf : TransferFunction{args.at(0).asRealVector(), args.at(1).asRealVector(), 0.0};
            const auto s = lab::control::tfToStateSpace(g);
            if (!s) throw std::runtime_error(s.error());
            auto r = MatlabValue::makeMatrix(s->A);
            r.multiOut = {MatlabValue::makeMatrix(s->A), MatlabValue::makeMatrix(s->B),
                          MatlabValue::makeMatrix(s->C), MatlabValue::makeMatrix(s->D)};
            return r;
        }
        if (fn == "ss2tf") {
            lab::control::StateSpace sys;
            if (args.size() == 1 && args[0].kind == MatlabValue::Kind::StateSpaceVal) {
                sys = args[0].ss;
            } else {
                sys.A = args.at(0).asMatrix();
                sys.B = args.at(1).asMatrix();
                sys.C = args.at(2).asMatrix();
                sys.D = (args.size() >= 4) ? args[3].asMatrix() : lab::control::Matrix::zeros(sys.C.rows, sys.B.cols);
            }
            const auto g = lab::control::stateSpaceToTf(sys);
            if (!g) throw std::runtime_error(g.error());
            auto r = MatlabValue::makeRealVector(g->num);
            r.multiOut = {MatlabValue::makeRealVector(g->num), MatlabValue::makeRealVector(g->den)};
            return r;
        }
        if (fn == "ctrb") {
            const auto m = lab::control::controllabilityMatrix(args.at(0).asMatrix(), args.at(1).asMatrix());
            if (!m) throw std::runtime_error(m.error());
            return MatlabValue::makeMatrix(*m);
        }
        if (fn == "obsv") {
            const auto m = lab::control::observabilityMatrix(args.at(0).asMatrix(), args.at(1).asMatrix());
            if (!m) throw std::runtime_error(m.error());
            return MatlabValue::makeMatrix(*m);
        }
        if (fn == "acker" || fn == "place") {
            const auto A = args.at(0).asMatrix();
            const auto B = args.at(1).asMatrix();
            std::vector<Cpx> poles;
            if (args.at(2).kind == MatlabValue::Kind::Vector) poles = args[2].vec;
            else { for (double v : args[2].asRealVector()) poles.emplace_back(v, 0.0); }
            const auto K = lab::control::placePolesAckermann(A, B, poles);
            if (!K) throw std::runtime_error(K.error());
            return MatlabValue::makeMatrix(*K);
        }
        if (fn == "impulse") {
            const auto g = controlTf(args.at(0));
            const auto sim = lab::control::simulateImpulse(g);
            if (!sim.ok) throw std::runtime_error(sim.error);
            MatlabPlot p; p.kind = "plot"; p.title = "impulse(" + g.toString() + ")"; p.x = sim.t; p.y = sim.y;
            res_.plots.push_back(std::move(p));
            return MatlabValue::makeRealVector(sim.y);
        }
        if (fn == "nyquist") {
            const auto g = controlTf(args.at(0));
            const auto nyq = lab::control::computeNyquist(g);
            if (!nyq.ok) throw std::runtime_error(nyq.error);
            MatlabPlot p; p.kind = "plot"; p.title = "nyquist(" + g.toString() + ")"; p.x = nyq.real; p.y = nyq.imag;
            res_.plots.push_back(std::move(p));
            return MatlabValue::makeScalar(nyq.minDistToNegOne);
        }
        if (fn == "margin") {
            const auto g = controlTf(args.at(0));
            const auto b = lab::control::computeControlBode(g);
            if (!b.ok) throw std::runtime_error(b.error);
            const double gmLin = b.hasGainMargin ? std::pow(10.0, b.gainMarginDb / 20.0) : 1e9;
            auto r = MatlabValue::makeScalar(gmLin);
            r.multiOut = {MatlabValue::makeScalar(gmLin), MatlabValue::makeScalar(b.phaseMarginDeg),
                          MatlabValue::makeScalar(b.phaseCrossoverRadS), MatlabValue::makeScalar(b.gainCrossoverRadS)};
            return r;
        }
        if (fn == "pole") {
            const auto g = controlTf(args.at(0));
            return MatlabValue::makeVector(lab::control::computePolesZeros(g).poles);
        }
        if (fn == "zero") {
            const auto g = controlTf(args.at(0));
            return MatlabValue::makeVector(lab::control::computePolesZeros(g).zeros);
        }
        if (fn == "dcgain") {
            const auto g = controlTf(args.at(0));
            const Cpx pt = g.isDiscrete() ? Cpx{1.0, 0.0} : Cpx{0.0, 0.0};
            return MatlabValue::makeScalar(g.eval(pt).real());
        }
        if (fn == "series") {
            const auto r = lab::control::tfSeries(args.at(0).tf, args.at(1).tf);
            if (!r) throw std::runtime_error(r.error());
            return MatlabValue::makeTf(*r);
        }
        if (fn == "parallel") {
            const auto r = lab::control::tfParallel(args.at(0).tf, args.at(1).tf);
            if (!r) throw std::runtime_error(r.error());
            return MatlabValue::makeTf(*r);
        }
        if (fn == "lsim") {
            if (args.size() != 3 && args.size() != 4) throw std::runtime_error("lsim(sys,u,t[,x0])");
            lab::control::StateSpace sys;
            if (args.at(0).kind == MatlabValue::Kind::StateSpaceVal) sys = args[0].ss;
            else {
                const auto s = lab::control::tfToStateSpace(args[0].tf);
                if (!s) throw std::runtime_error(s.error());
                sys = *s;
            }
            if (sys.inputDim() != 1 || sys.outputDim() != 1) throw std::runtime_error("lsim requiere sistema SISO");
            const auto uVec = controlVector(args[1]);
            const auto tVec = controlVector(args[2]);
            if (tVec.size() != uVec.size()) throw std::runtime_error("lsim requiere igual longitud en u y t");
            const double dt = controlPeriod(tVec, sys.ts);
            if (sys.ts < 0.0) sys.ts = dt;
            const auto x0 = args.size() == 4 ? controlVector(args[3]) : std::vector<double>{};
            // Interpolación lineal entre muestras continuas; G(z) solo consume sus ticks.
            auto uFn = [&](double t) -> std::vector<double> {
                const double pos = std::clamp(t / dt, 0.0, static_cast<double>(uVec.size() - 1));
                if (sys.ts > 0.0) return {uVec[static_cast<std::size_t>(std::round(pos))]};
                const auto i = std::min(static_cast<std::size_t>(pos), uVec.size() - 2);
                return {std::lerp(uVec[i], uVec[i + 1], pos - static_cast<double>(i))};
            };
            const auto sim = lab::control::simulateStateSpaceRK4(sys, tVec.back(), dt, uFn, x0);
            if (!sim.ok) throw std::runtime_error(sim.error);
            if (sim.t.size() != tVec.size()) throw std::runtime_error("lsim no pudo preservar la malla temporal");
            MatlabPlot p; p.kind = "plot"; p.title = "lsim"; p.x = tVec; p.y = sim.y;
            res_.plots.push_back(std::move(p));
            auto result = MatlabValue::makeRealVector(sim.y);
            result.multiOut = {MatlabValue::makeRealVector(sim.y), MatlabValue::makeRealVector(tVec)};
            return result;
        }

        if (fn == "tf") {
            if (args.size() == 1 && args[0].kind == MatlabValue::Kind::StateSpaceVal) {
                const auto g = lab::control::stateSpaceToTf(args[0].ss);
                if (!g) throw std::runtime_error(g.error());
                return MatlabValue::makeTf(*g);
            }
            if (args.size() == 1 && args[0].kind == MatlabValue::Kind::String) {
                if (args[0].str == "z") return MatlabValue::makeTf(lab::control::tfVariableZ(1.0));
                return MatlabValue::makeTf(lab::control::tfVariableS());
            }
            const auto num = args.at(0).asRealVector();
            const auto den = args.at(1).asRealVector();
            double ts = 0.0;
            if (args.size() >= 3) {
                ts = (args[2].kind == MatlabValue::Kind::Empty || (args[2].kind == MatlabValue::Kind::Vector && args[2].vec.empty()))
                         ? -1.0
                         : args[2].asScalar(0.0);
            }
            TransferFunction g{num, den, ts};
            if (!g.isValid()) throw std::runtime_error("tf: denominador invalido");
            return MatlabValue::makeTf(g.normalized());
        }
        if (fn == "feedback") {
            const TransferFunction g = args.at(0).tf;
            TransferFunction h{{1.0}, {1.0}, g.ts};
            if (args.size() >= 2) {
                h = (args[1].kind == MatlabValue::Kind::TransferFunc)
                        ? args[1].tf
                        : TransferFunction{{args[1].asScalar(1.0)}, {1.0}, g.ts};
            }
            const double sgn = (args.size() >= 3) ? args[2].asScalar(-1.0) : -1.0;
            const auto r = lab::control::tfFeedback(g, h, sgn);
            if (!r) throw std::runtime_error(r.error());
            return MatlabValue::makeTf(*r);
        }
        if (fn == "c2d") {
            const double ts = args.at(1).asScalar(0.1);
            const std::string method = (args.size() >= 3 && args[2].kind == MatlabValue::Kind::String) ? args[2].str : "zoh";
            const auto r = (method == "tustin") ? lab::control::c2dTustin(args.at(0).tf, ts)
                                                : lab::control::c2dZOH(args.at(0).tf, ts);
            if (!r) throw std::runtime_error(r.error());
            return MatlabValue::makeTf(*r);
        }
        if (fn == "step") {
            if (args.empty() || args.size() > 2) throw std::runtime_error("step(sys[,t])");
            auto g = controlTf(args[0]);
            lab::control::TimeResponse sim;
            if (args.size() == 1) {
                sim = lab::control::simulateStep(g);
            } else {
                const auto times = controlVector(args[1]);
                if (times.size() == 1) {
                    if (times[0] <= 0.0) throw std::runtime_error("step requiere horizonte positivo");
                    sim = lab::control::simulateStep(g, times[0]);
                } else {
                    const double dt = controlPeriod(times, g.ts);
                    if (g.ts < 0.0) g.ts = dt;
                    const auto ss = lab::control::tfToStateSpace(g);
                    if (!ss) throw std::runtime_error(ss.error());
                    sim = lab::control::simulateStateSpaceRK4(*ss, times.back(), dt, {});
                    if (sim.ok && sim.t.size() != times.size()) throw std::runtime_error("step no pudo preservar la malla temporal");
                    if (sim.ok) sim.t = times;
                }
            }
            if (!sim.ok) throw std::runtime_error(sim.error);
            MatlabPlot p;
            p.kind = "step";
            p.title = "step(" + g.toString() + ")";
            p.x = sim.t;
            p.y = sim.y;
            p.stepInfo = sim.info;
            res_.plots.push_back(std::move(p));
            auto result = MatlabValue::makeRealVector(sim.y);
            result.multiOut = {MatlabValue::makeRealVector(sim.y), MatlabValue::makeRealVector(sim.t)};
            return result;
        }
        if (fn == "stepinfo") {
            if (args.size() == 1 && (args[0].kind == MatlabValue::Kind::TransferFunc ||
                                     args[0].kind == MatlabValue::Kind::StateSpaceVal)) {
                const auto sim = lab::control::simulateStep(controlTf(args[0]));
                if (!sim.ok) throw std::runtime_error(sim.error);
                return MatlabValue::makeStepInfo(sim.info);
            }
            const auto y = controlVector(args.at(0));
            std::vector<double> t;
            if (args.size() >= 2) {
                t = controlVector(args[1]);
            } else {
                t.resize(y.size());
                for (std::size_t i = 0; i < y.size(); ++i) t[i] = static_cast<double>(i);
            }
            if (t.size() != y.size() || y.size() < 2 || std::adjacent_find(t.begin(), t.end(), std::greater_equal<double>{}) != t.end())
                throw std::runtime_error("stepinfo requiere y, t de igual longitud con tiempo creciente");
            return MatlabValue::makeStepInfo(lab::control::computeStepInfo(t, y, y.back()));
        }
        if (fn == "bode") {
            const auto b = lab::control::computeControlBode(controlTf(args.at(0)));
            if (!b.ok) throw std::runtime_error(b.error);
            MatlabPlot p;
            p.kind = "bode";
            p.title = "bode(" + args[0].tf.toString() + ")";
            p.x = b.freqRadS;
            p.y = b.magDb;
            p.bode = b;
            res_.plots.push_back(std::move(p));
            return MatlabValue::makeRealVector(b.magDb);
        }
        if (fn == "rlocus") {
            const auto rl = lab::control::computeRootLocus(controlTf(args.at(0)));
            if (!rl.ok) throw std::runtime_error(rl.error);
            MatlabPlot p;
            p.kind = "rlocus";
            p.title = "rlocus(" + args[0].tf.toString() + ")";
            p.rlocus = rl;
            res_.plots.push_back(std::move(p));
            return MatlabValue::makeScalar(static_cast<double>(rl.branches.size()));
        }
        if (fn == "rlocfind") {
            // Modo no interactivo determinista: devuelve K=1.0 (para [K, p] = rlocfind(Gz))
            res_.warnings.push_back("rlocfind ejecutado en modo determinista no interactivo (K=1.0)");
            return MatlabValue::makeScalar(1.0);
        }
        if (fn == "plot" || fn == "stem") {
            if (args.size() >= 2) {
                MatlabPlot p;
                p.kind = fn;
                p.x = args[0].asRealVector();
                p.y = args[1].asRealVector();
                res_.plots.push_back(std::move(p));
            }
            return MatlabValue::makeScalar(1.0);
        }
        if (fn == "disp") {
            if (!args.empty()) {
                const auto& v = args[0];
                if (v.kind == MatlabValue::Kind::String) res_.stdoutLines.push_back(v.str);
                else if (v.kind == MatlabValue::Kind::Scalar) res_.stdoutLines.push_back(std::to_string(v.scalar));
                else if (v.kind == MatlabValue::Kind::TransferFunc) res_.stdoutLines.push_back(v.tf.toString());
                else if (v.kind == MatlabValue::Kind::StepInfoVal) res_.stdoutLines.push_back(lab::control::stepInfoToJson(v.stepInfo));
                else if (v.kind == MatlabValue::Kind::Vector) {
                    std::ostringstream oss;
                    oss << "[vector len=" << v.vec.size() << "]";
                    res_.stdoutLines.push_back(oss.str());
                }
            }
            return MatlabValue{};
        }
        if (fn == "fprintf") {
            if (!args.empty() && args[0].kind == MatlabValue::Kind::String) {
                res_.stdoutLines.push_back(args[0].str);
            }
            return MatlabValue{};
        }
        if (fn == "title" && !args.empty() && !res_.plots.empty() && args[0].kind == MatlabValue::Kind::String) {
            res_.plots.back().title = args[0].str;
            return MatlabValue{};
        }
        // Funciones gráficas inocuas (no-op)
        static const std::set<std::string> kNoOps = {
            "figure", "subplot", "set", "gcf", "gca", "axis", "xlim", "ylim",
            "xlabel", "ylabel", "legend", "grid", "hold", "zgrid", "clf", "pretty"
        };
        if (kNoOps.contains(fn)) return MatlabValue{};

        throw std::runtime_error("Funcion MATLAB no soportada en el subconjunto seguro: " + fn);
    }

    MatlabValue parsePrimary() {
        const Token& t = peek();
        if (t.kind == TokKind::Number) {
            consume();
            return MatlabValue::makeScalar(t.num);
        }
        if (t.kind == TokKind::String) {
            consume();
            return MatlabValue::makeString(t.text);
        }
        if (match(TokKind::LParen)) {
            auto v = parseExpr();
            match(TokKind::RParen);
            return v;
        }
        if (match(TokKind::LBrace)) {
            // Celda de texto {'t [s]'} usada en xlabel/title -> devolver primer elemento
            MatlabValue first;
            if (peek().kind != TokKind::RBrace) {
                first = parseExpr();
                while (match(TokKind::Comma)) (void)parseExpr();
            }
            match(TokKind::RBrace);
            return first;
        }
        if (match(TokKind::LBracket)) {
            if (match(TokKind::RBracket)) return MatlabValue{}; // []
            std::vector<std::vector<Cpx>> rows;
            std::vector<Cpx> curRow;
            bool sawSemicolon = false;
            while (peek().kind != TokKind::RBracket && peek().kind != TokKind::End) {
                auto item = parseExpr();
                if (item.kind == MatlabValue::Kind::Vector) {
                    curRow.insert(curRow.end(), item.vec.begin(), item.vec.end());
                } else if (item.kind == MatlabValue::Kind::Matrix) {
                    for (double v : item.mat.data) curRow.emplace_back(v, 0.0);
                } else if (item.kind == MatlabValue::Kind::Scalar) {
                    curRow.emplace_back(item.scalar, 0.0);
                }
                if (match(TokKind::Semicolon)) {
                    sawSemicolon = true;
                    if (!curRow.empty()) { rows.push_back(std::move(curRow)); curRow.clear(); }
                } else {
                    match(TokKind::Comma);
                }
            }
            if (!curRow.empty()) rows.push_back(std::move(curRow));
            match(TokKind::RBracket);
            if (sawSemicolon && rows.size() >= 2) {
                const std::size_t cols = rows.front().size();
                bool rect = cols >= 1;
                for (const auto& r : rows) if (r.size() != cols) rect = false;
                if (rect) {
                    lab::control::Matrix m(static_cast<int>(rows.size()), static_cast<int>(cols), 0.0);
                    for (std::size_t r = 0; r < rows.size(); ++r)
                        for (std::size_t c = 0; c < cols; ++c)
                            m.at(static_cast<int>(r), static_cast<int>(c)) = rows[r][c].real();
                    return MatlabValue::makeMatrix(std::move(m));
                }
            }
            std::vector<Cpx> flat;
            for (const auto& r : rows) flat.insert(flat.end(), r.begin(), r.end());
            return MatlabValue::makeVector(std::move(flat));
        }
        if (t.kind == TokKind::Ident) {
            const std::string name = consume().text;
            if (match(TokKind::LParen)) {
                std::vector<MatlabValue> args;
                if (peek().kind != TokKind::RParen) {
                    args.push_back(parseExpr());
                    while (match(TokKind::Comma)) args.push_back(parseExpr());
                }
                match(TokKind::RParen);
                // Indexación de vector o matriz existente var(idx) / var(r, c)
                const auto wsIt = res_.workspace.find(name);
                if (wsIt != res_.workspace.end()) {
                    if (wsIt->second.kind == MatlabValue::Kind::Vector && args.size() == 1) {
                        const int idx = static_cast<int>(std::llround(args[0].asScalar())) - 1;
                        if (idx >= 0 && idx < static_cast<int>(wsIt->second.vec.size())) {
                            return MatlabValue::makeScalar(wsIt->second.vec[static_cast<std::size_t>(idx)].real());
                        }
                    } else if (wsIt->second.kind == MatlabValue::Kind::Matrix && args.size() == 2) {
                        const int r = static_cast<int>(std::llround(args[0].asScalar())) - 1;
                        const int c = static_cast<int>(std::llround(args[1].asScalar())) - 1;
                        if (r >= 0 && r < wsIt->second.mat.rows && c >= 0 && c < wsIt->second.mat.cols) {
                            return MatlabValue::makeScalar(wsIt->second.mat.at(r, c));
                        }
                    }
                }
                return callBuiltin(name, args);
            }
            if (name == "pi") return MatlabValue::makeScalar(kPi);
            if (name == "i" || name == "j") return MatlabValue::makeVector({Cpx{0.0, 1.0}});
            if (const auto it = res_.workspace.find(name); it != res_.workspace.end()) {
                return it->second;
            }
            // Comandos sin paréntesis comunes
            static const std::set<std::string> kCmdNoOp = {
                "clc", "clear", "close", "clf", "figure", "hold", "grid", "zgrid", "datacursormode", "gcf", "gca", "end"
            };
            if (kCmdNoOp.contains(name)) return MatlabValue{};
            throw std::runtime_error("Variable no definida: " + name);
        }
        throw std::runtime_error("Token inesperado en expresion MATLAB: '" + t.text + "'");
    }
};

bool containsSymbolicKeyword(const std::string& stmt) {
    static const std::vector<std::string> kSymKeys = {
        "syms ", "syms\t", "solve(", "ztrans(", "iztrans(", "siztrans(", "laplace(", "ilaplace(", "partfrac("
    };
    for (const auto& kw : kSymKeys) {
        if (stmt.find(kw) != std::string::npos) return true;
    }
    return false;
}

bool isSafeSympyExpr(const std::string& s) {
    if (s.empty() || s.find("__") != std::string::npos || s.find("**") != std::string::npos) return false;
    for (char c : s) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) continue;
        if (std::string_view(" \t_+-*/^()=.,'").find(c) != std::string_view::npos) continue;
        return false;
    }
    return true;
}

// Puente SymPy opt-in acotado: solo se activa cuando options.enableSympyBridge == true
void tryRunSympyBridge(MatlabExecResult& res, const MatlabExecOptions& opts) {
#ifdef _WIN32
    std::filesystem::path pyExe = opts.sympyPythonPath;
    if (pyExe.empty()) {
        pyExe = std::filesystem::path(u8"D:\\DevTools\\MathEnv_Stable\\Scripts\\python.exe");
    }
    std::error_code ec;
    if (!std::filesystem::is_regular_file(pyExe, ec)) {
        res.warnings.push_back("Puente SymPy no disponible en el host; declaraciones simbolicas registradas sin ejecucion.");
        return;
    }

    // No convertir las sentencias del archivo en código Python. El hijo ejecuta
    // un adaptador fijo, y recibe por stdin únicamente datos del subconjunto.
    constexpr std::size_t kMaxStatements = 64, kMaxStatement = 1024, kMaxPayload = 4096;
    if (res.symbolicStatements.size() > kMaxStatements) {
        res.warnings.push_back("Puente SymPy: demasiadas sentencias del subconjunto simbolico.");
        return;
    }
    std::string payload;
    for (const auto& stmt : res.symbolicStatements) {
        if (stmt.size() > kMaxStatement || payload.size() + stmt.size() + 1 > kMaxPayload ||
            !isSafeSympyExpr(stmt)) {
            res.warnings.push_back("Puente SymPy: sentencia fuera del subconjunto o del limite de entrada.");
            return;
        }
        payload += stmt;
        payload += '\n';
    }
    if (payload.empty()) return;

    constexpr std::string_view adapter = R"PY(
import ast, re, sys
from decimal import Decimal
try:
    import sympy as sp
except ImportError:
    sys.exit(3)

# El texto recibido solo es dato. Interpretar nodos aritmeticos permitidos,
# sin ejecutar expresiones ni pasar cadenas del archivo a SymPy.
def need(ok):
    if not ok:
        raise ValueError

def name(value):
    need(re.fullmatch(r'[A-Za-z][A-Za-z_0-9]{0,47}', value) and '__' not in value)
    return value

t = sp.Symbol('t', positive=True)
s, n, z = sp.symbols('s n z')
env = {'t': t, 's': s, 'n': n, 'z': z}
terms = []
used_series = False
source = ''

def bounded(x):
    need(isinstance(x, sp.Basic) and sp.count_ops(x) <= 256)
    need(not x.has(sp.oo, -sp.oo, sp.zoo, sp.nan))
    for num in x.atoms(sp.Rational):
        need(int(num.p).bit_length() <= 512 and int(num.q).bit_length() <= 512)
    return x

def forward(expr, var):
    # Z unilateral de n^j * exp(c*n+d) por derivacion de la geometrica.
    w = sp.Dummy('w')
    terms_z = []
    for term in sp.Add.make_args(bounded(sp.expand(expr.rewrite(sp.exp)))):
        coeff, dep = term.as_independent(n, as_Add=False)
        exponent = sp.Integer(0)
        degree = 0
        for factor in sp.Mul.make_args(dep):
            if factor == 1:
                continue
            if factor.func == sp.exp:
                exponent += factor.args[0]
            else:
                base, k = factor.as_base_exp()
                need(base == n and k.is_Integer and 0 <= k <= 8)
                degree += int(k)
        c = sp.diff(exponent, n)
        need(not c.has(n) and degree <= 8)
        series = 1 / (1 - w)
        for _ in range(degree):
            series = sp.cancel(w * sp.diff(series, w))
        terms_z.append(coeff * sp.exp(exponent.subs(n, 0)) * series.subs(w, sp.exp(c) / var))
    return sum(terms_z, sp.Integer(0))

def inverse(expr, var, k):
    # Sucesiones causales k>=0: parte polinomica y polos lineales en q=z^-1.
    q = sp.Dummy('q')
    output = sp.Integer(0)
    for term in sp.Add.make_args(sp.apart(expr.subs(var, 1/q), q)):
        a, b = term.as_numer_denom()
        if not b.has(q):
            for (power,), coef in sp.Poly(a, q).terms():
                output += coef / b * sp.KroneckerDelta(k, power)
        else:
            scale, dependent = b.as_independent(q, as_Add=False)
            factor, order = dependent.as_base_exp()
            poly = sp.Poly(factor, q)
            need(order.is_Integer and 1 <= order <= 12 and
                 poly.degree() == 1 and not a.has(q) and poly.nth(0) != 0)
            output += (a / (scale * poly.nth(0)**order) *
                       sp.binomial(k + order - 1, order - 1) *
                       (-poly.nth(1) / poly.nth(0))**k)
    return output

def expression(node):
    global used_series
    if isinstance(node, ast.Name):
        return env[name(node.id)]
    if isinstance(node, ast.Constant):
        if node.value in ('t', 'Order'):
            return t if node.value == 't' else 'Order'
        literal = ast.get_source_segment(source, node)
        need(type(node.value) in (int, float) and literal and len(literal) <= 48 and
             re.fullmatch(r'(?:[0-9]+(?:\.[0-9]*)?|\.[0-9]+)(?:[eE][+-]?[0-9]{1,3})?', literal))
        num, den = Decimal(literal).as_integer_ratio()
        need(abs(num) <= 1000000000 * den)
        return bounded(sp.Rational(num, den))
    if isinstance(node, ast.UnaryOp) and isinstance(node.op, (ast.USub, ast.UAdd)):
        x = expression(node.operand)
        need(isinstance(x, sp.Expr))
        return -x if isinstance(node.op, ast.USub) else x
    if isinstance(node, ast.BinOp):
        a, b = expression(node.left), expression(node.right)
        need(isinstance(a, sp.Expr) and isinstance(b, sp.Expr))
        if isinstance(node.op, ast.Add): return bounded(a+b)
        if isinstance(node.op, ast.Sub): return bounded(a-b)
        if isinstance(node.op, ast.Mult): return bounded(a*b)
        if isinstance(node.op, ast.Div): return bounded(a/b)
        if isinstance(node.op, ast.Pow):
            if isinstance(node.right, ast.BinOp) and isinstance(node.right.op, ast.Pow):
                # Exigir parentesis en potencias encadenadas: no heredar
                # silenciosamente la asociatividad del parser de Python.
                separator = source[node.left.end_col_offset:node.right.col_offset]
                need('(' in separator.partition('**')[2])
            need(b.is_Integer and abs(b) <= 12)
            return bounded(a**b)
    if isinstance(node, ast.Compare) and len(node.ops) == 1 and isinstance(node.ops[0], ast.Eq):
        return sp.Eq(expression(node.left), expression(node.comparators[0]))
    need(isinstance(node, ast.Call) and isinstance(node.func, ast.Name) and not node.keywords)
    fn = node.func.id
    args = [expression(x) for x in node.args]
    need(1 <= len(args) <= 4)
    x = args[0]
    if fn == 'solve' and len(args) == 2:
        need(isinstance(args[1], sp.Symbol) and isinstance(x, sp.Equality))
        p = sp.Poly(sp.together(x.lhs - x.rhs).as_numer_denom()[0], args[1])
        need(p.degree() == 1)
        answer = sp.cancel(-p.nth(0)/p.nth(1))
        need(sp.cancel((x.lhs-x.rhs).subs(args[1], answer)) == 0)
        return bounded(answer)
    need(isinstance(x, sp.Expr))
    if fn == 'ztrans':
        need(len(args) == 1 or (len(args) == 2 and args[1] == z) or
             (len(args) == 3 and args[1] == n and args[2] == z))
        return bounded(forward(x, z))
    if fn == 'iztrans':
        need(len(args) <= 3 and (len(args) < 3 or args[1] == z) and
             (len(args) == 1 or isinstance(args[-1], sp.Symbol)))
        return bounded(inverse(x, z, n if len(args) == 1 else args[-1]))
    if fn == 'series' and len(args) == 4 and args[1] == z and args[2] == 'Order':
        need(x.is_rational_function(z) and isinstance(args[3], sp.Integer) and 0 < args[3] <= 16)
        used_series = True
        return bounded(x.series(z, sp.oo, int(args[3])).removeO())
    if fn == 'subs' and len(args) == 3 and isinstance(args[1], sp.Symbol) and isinstance(args[2], sp.Expr):
        return bounded(x.subs(args[1], args[2]))
    need(len(args) == 1)
    if fn == 'exp': return bounded(sp.exp(x))
    if fn == 'cos': return bounded(sp.cos(x))
    if fn == 'sin': return bounded(sp.sin(x))
    if fn == 'simplify': return bounded(sp.simplify(x))
    if fn == 'partfrac': return bounded(sp.apart(x, z))
    if fn == 'laplace':
        value = sp.laplace_transform(x, t, s, noconds=True)
        need(not value.has(sp.LaplaceTransform))
        return bounded(value)
    if fn == 'ilaplace':
        # Limitar a racionales estrictamente propias: no omitir impulsos en t=0.
        numerator, denominator = sp.cancel(x).as_numer_denom()
        need(sp.Poly(numerator, s).degree() < sp.Poly(denominator, s).degree())
        value = sp.inverse_laplace_transform(x, s, t)
        need(not value.has(sp.InverseLaplaceTransform, sp.DiracDelta))
        return bounded(value)
    raise ValueError

line_no = 0
try:
    data = sys.stdin.buffer.read(4097)
    need(0 < len(data) <= 4096)
    for line_no, line in enumerate(data.decode('ascii').splitlines(), 1):
        need(line_no <= 64 and len(line) <= 1024)
        if line.startswith(('syms ', 'syms\t')):
            names = line.split()[1:]
            need(0 < len(names) <= 32)
            for entry in names:
                key = name(entry)
                need(key not in env or isinstance(env[key], sp.Symbol))
                env.setdefault(key, sp.Symbol(key))
            continue
        source = line.replace('^', '**')
        body = ast.parse(source).body
        need(len(body) == 1 and isinstance(body[0], ast.Assign))
        stmt = body[0]
        need(len(stmt.targets) == 1 and isinstance(stmt.targets[0], ast.Name))
        need(sum(1 for _ in ast.walk(stmt)) <= 250)
        key = name(stmt.targets[0].id)
        need(key not in ('s', 't', 'n', 'z'))
        value = bounded(expression(stmt.value))
        env[key] = value
        if isinstance(stmt.value, ast.Call):
            terms.append(key + ' = ' + str(value))
    need(terms)
    result = '\n'.join(terms)
    need(len(result) <= 16384)
    print('SYMPY_DATA_RESULT 1')
    if used_series:
        print('series: expansion truncada en 1/z alrededor de infinito.')
    print(result)
except Exception:
    print(f'LIMITED_SUBSET line {line_no}')
    sys.exit(2)
)PY";
    static_assert(std::all_of(adapter.begin(), adapter.end(), [](char c) {
        return c > 0 && c < 127 && c != '"';
    }));

    // El escritor de entrada y los lectores/salidas del padre nunca se
    // heredan. La lista explícita evita heredar otros handles del laboratorio.
    struct LocalHandle {
        HANDLE value{};
        LocalHandle() = default;
        LocalHandle(const LocalHandle&) = delete;
        LocalHandle& operator=(const LocalHandle&) = delete;
        ~LocalHandle() { close(); }
        void close() {
            if (value) CloseHandle(value);
            value = nullptr;
        }
    } outRead, outWrite, inRead, inWrite, process, thread;
    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    if (!CreatePipe(&outRead.value, &outWrite.value, &sa, 65536) ||
        !CreatePipe(&inRead.value, &inWrite.value, &sa, 8192) ||
        !SetHandleInformation(outRead.value, HANDLE_FLAG_INHERIT, 0) ||
        !SetHandleInformation(inWrite.value, HANDLE_FLAG_INHERIT, 0)) {
        res.warnings.push_back("Puente SymPy: no se pudieron crear los canales privados.");
        return;
    }
    SIZE_T attrsSize = 0;
    (void)InitializeProcThreadAttributeList(nullptr, 1, 0, &attrsSize);
    if (attrsSize == 0) {
        res.warnings.push_back("Puente SymPy: no se pudo configurar el proceso aislado.");
        return;
    }
    std::vector<unsigned char> attrStorage(attrsSize);
    auto attrs = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attrStorage.data());
    if (!InitializeProcThreadAttributeList(attrs, 1, 0, &attrsSize)) {
        res.warnings.push_back("Puente SymPy: no se pudo configurar el proceso aislado.");
        return;
    }
    HANDLE inherited[]{inRead.value, outWrite.value};
    if (!UpdateProcThreadAttribute(attrs, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                                   inherited, sizeof(inherited), nullptr, nullptr)) {
        DeleteProcThreadAttributeList(attrs);
        res.warnings.push_back("Puente SymPy: no se pudo limitar la herencia del proceso.");
        return;
    }

    STARTUPINFOEXW si{};
    si.StartupInfo.cb = sizeof(si);
    si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    si.StartupInfo.hStdOutput = outWrite.value;
    si.StartupInfo.hStdError = outWrite.value;
    si.StartupInfo.hStdInput = inRead.value;
    si.lpAttributeList = attrs;

    const std::wstring wPy = pyExe.wstring();
    std::wstring cmdLine = L"\"" + wPy + L"\" -I -B -c \"";
    cmdLine.append(adapter.begin(), adapter.end());
    cmdLine.push_back(L'"');
    PROCESS_INFORMATION pi{};
    const BOOL created = CreateProcessW(
        wPy.c_str(), cmdLine.data(), nullptr, nullptr, TRUE,
        CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT, nullptr, nullptr, &si.StartupInfo, &pi);
    DeleteProcThreadAttributeList(attrs);
    outWrite.close();
    inRead.close();

    if (!created) {
        res.warnings.push_back("Puente SymPy: no se pudo iniciar el interprete configurado.");
        return;
    }
    process.value = pi.hProcess;
    thread.value = pi.hThread;

    const auto size = static_cast<DWORD>(payload.size());
    DWORD written = 0;
    const bool sent = WriteFile(inWrite.value, payload.data(), size, &written, nullptr) && written == size;
    inWrite.close();
    if (!sent) {
        TerminateProcess(process.value, 1);
        res.warnings.push_back("Puente SymPy: entrada incompleta.");
        return;
    }

    const DWORD waitRes = WaitForSingleObject(
        process.value, static_cast<DWORD>(std::clamp(opts.sympyTimeoutMs, 1000, 60000)));
    if (waitRes != WAIT_OBJECT_0) {
        TerminateProcess(process.value, 1);
        res.warnings.push_back(waitRes == WAIT_TIMEOUT
            ? "Puente SymPy alcanzo el limite de tiempo."
            : "Puente SymPy: fallo la espera del interprete.");
        return;
    }
    // Consultar los bytes disponibles después de la salida: nunca esperar EOF
    // de un canal si queda algún escritor abierto.
    std::string out;
    char buf[1024];
    DWORD available = 0;
    while (PeekNamedPipe(outRead.value, nullptr, 0, nullptr, &available, nullptr) && available > 0) {
        DWORD read = 0;
        if (!ReadFile(outRead.value, buf, std::min(available, static_cast<DWORD>(sizeof(buf))),
                      &read, nullptr) || read == 0 || out.size() + read > 32768) {
            res.warnings.push_back("Puente SymPy: salida incompleta o fuera del limite.");
            return;
        }
        out.append(buf, read);
    }
    out.erase(std::remove(out.begin(), out.end(), '\r'), out.end());
    out = trim(out);
    DWORD exitCode = 1;
    constexpr std::string_view resultPrefix = "SYMPY_DATA_RESULT 1\n";
    if (GetExitCodeProcess(process.value, &exitCode) && exitCode == 0 &&
        out.starts_with(resultPrefix) && out.size() > resultPrefix.size()) {
        res.sympyAvailable = true;
        res.sympyOutput = out.substr(resultPrefix.size());
    } else if (exitCode == 3) {
        res.warnings.push_back("Puente SymPy no disponible: el interprete no tiene SymPy.");
    } else {
        constexpr std::string_view prefix = "LIMITED_SUBSET line ";
        if (out.starts_with(prefix) && out.size() > prefix.size() && out.size() <= prefix.size() + 2 &&
            std::all_of(out.begin() + prefix.size(), out.end(), [](char c) { return c >= '0' && c <= '9'; })) {
            res.warnings.push_back("Puente SymPy: expresion fuera del subconjunto en sentencia " +
                                   out.substr(prefix.size()) + ".");
        } else {
            res.warnings.push_back("Puente SymPy: no produjo un resultado verificable.");
        }
    }
#else
    (void)opts;
    res.warnings.push_back("Puente SymPy no disponible en esta plataforma.");
#endif
}

} // namespace

std::vector<double> MatlabValue::asRealVector() const {
    if (kind == Kind::Scalar) return {scalar};
    if (kind == Kind::Matrix) return mat.data;
    if (kind == Kind::Vector) {
        std::vector<double> out;
        out.reserve(vec.size());
        for (const auto& c : vec) out.push_back(c.real());
        return out;
    }
    return {};
}

lab::control::Matrix MatlabValue::asMatrix() const {
    if (kind == Kind::Matrix) return mat;
    if (kind == Kind::Scalar) return lab::control::Matrix(1, 1, scalar);
    if (kind == Kind::Vector) return lab::control::Matrix::rowVector(asRealVector());
    return {};
}

double MatlabValue::asScalar(double fallback) const {
    if (kind == Kind::Scalar) return scalar;
    if (kind == Kind::Matrix && !mat.data.empty()) return mat.data[0];
    if (kind == Kind::Vector && !vec.empty()) return vec[0].real();
    return fallback;
}

MatlabExecResult executeMatlabCode(const std::string& code,
                                   const MatlabExecOptions& options,
                                   const std::string& label) {
    MatlabExecResult res;
    res.sourcePath = label;
    res.workspace = options.initialWorkspace;

    const auto stmts = preprocessStatements(code);
    if (stmts.empty()) {
        res.ok = true;
        return res;
    }

    // Detectar archivos de definición de función auxiliar (tri.m, rect.m, escalon.m, triplesinc.m)
    if (stmts.front().text.starts_with("function ")) {
        res.isFunctionFile = true;
        res.ok = true;
        res.stdoutLines.push_back("Definicion de funcion registrada: " + stmts.front().text);
        return res;
    }

    // Detectar modo simbólico (syms / solve / ztrans / iztrans / ilaplace / partfrac)
    for (const auto& st : stmts) {
        if (containsSymbolicKeyword(st.text)) {
            res.isSymbolic = true;
            break;
        }
    }
    if (res.isSymbolic) {
        for (const auto& st : stmts) {
            if (st.text != "clear" && st.text != "clear all" && st.text != "clearvars" &&
                st.text != "close" && st.text != "close all" && st.text != "clc" &&
                !st.text.starts_with("disp(") && !st.text.starts_with("pretty(")) {
                res.symbolicStatements.push_back(st.text);
            }
        }
        res.nativeSymbolicOutput = runNativeSymbolicFallback(res.symbolicStatements);
        if (!res.nativeSymbolicOutput.empty()) {
            res.stdoutLines.push_back(res.nativeSymbolicOutput);
        }
        if (options.enableSympyBridge) {
            tryRunSympyBridge(res, options);
        }
        res.ok = true;
        return res;
    }

    // Ejecución numérica/control segura en proceso (con soporte for / if / elseif / else / end)
    auto findMatchingEnd = [&](std::size_t startIdx) -> std::size_t {
        int depth = 0;
        for (std::size_t k = startIdx; k < stmts.size(); ++k) {
            const std::string& t = stmts[k].text;
            if (t.starts_with("for ") || t.starts_with("if ") || t.starts_with("while ")) ++depth;
            else if (t == "end") {
                --depth;
                if (depth == 0) return k;
            }
        }
        return stmts.size();
    };

    auto execRange = [&](auto& self, std::size_t beginIdx, std::size_t endIdx) -> bool {
        for (std::size_t idx = beginIdx; idx < endIdx; ++idx) {
            const auto& st = stmts[idx];
            const std::string s = st.text;
            if (s == "end" || s == "else" || s.starts_with("elseif ")) continue;

            // Control de flujo: for var = expr ... end
            if (s.starts_with("for ")) {
                const std::size_t blkEnd = findMatchingEnd(idx);
                if (blkEnd >= endIdx) {
                    res.error = "Bloque 'for' sin 'end' correspondiente";
                    res.ok = false;
                    return false;
                }
                const auto eq = s.find('=');
                if (eq == std::string::npos) {
                    res.error = "Sintaxis invalida en bucle 'for': " + s;
                    res.ok = false;
                    return false;
                }
                const std::string loopVar = trim(s.substr(4, eq - 4));
                const std::string iterExpr = trim(s.substr(eq + 1));
                try {
                    const auto toks = tokenize(iterExpr);
                    Evaluator ev(toks, res, options);
                    const auto vals = ev.parseExpr().asRealVector();
                    const std::size_t maxIter = std::min<std::size_t>(vals.size(), 10000u);
                    for (std::size_t it = 0; it < maxIter; ++it) {
                        res.workspace[loopVar] = MatlabValue::makeScalar(vals[it]);
                        if (!self(self, idx + 1, blkEnd)) return false;
                    }
                } catch (const std::exception& ex) {
                    res.error = "Error en bucle 'for': " + std::string(ex.what());
                    res.ok = false;
                    return false;
                }
                idx = blkEnd;
                continue;
            }

            // Control de flujo: while cond ... end (con límite seguro de 10 000 iteraciones)
            if (s.starts_with("while ")) {
                const std::size_t blkEnd = findMatchingEnd(idx);
                if (blkEnd >= endIdx) {
                    res.error = "Bloque 'while' sin 'end' correspondiente";
                    res.ok = false;
                    return false;
                }
                const std::string condExpr = trim(s.substr(6));
                try {
                    constexpr std::size_t kMaxWhileIter = 10000u;
                    for (std::size_t iter = 0; iter < kMaxWhileIter; ++iter) {
                        const auto toks = tokenize(condExpr);
                        Evaluator ev(toks, res, options);
                        if (!(std::fabs(ev.parseExpr().asScalar()) > 1e-12)) break;
                        if (!self(self, idx + 1, blkEnd)) return false;
                    }
                } catch (const std::exception& ex) {
                    res.error = "Error en bucle 'while': " + std::string(ex.what());
                    res.ok = false;
                    return false;
                }
                idx = blkEnd;
                continue;
            }

            // Control de flujo: if cond ... elseif cond ... else ... end
            if (s.starts_with("if ")) {
                const std::size_t blkEnd = findMatchingEnd(idx);
                if (blkEnd >= endIdx) {
                    res.error = "Bloque 'if' sin 'end' correspondiente";
                    res.ok = false;
                    return false;
                }
                // Recolectar ramas al nivel de anidamiento actual
                struct IfBranch { std::string cond; std::size_t bStart; std::size_t bEnd; bool isElse = false; };
                std::vector<IfBranch> branches;
                branches.push_back({trim(s.substr(3)), idx + 1, blkEnd, false});
                int depth = 0;
                for (std::size_t k = idx + 1; k < blkEnd; ++k) {
                    const std::string& t = stmts[k].text;
                    if (t.starts_with("for ") || t.starts_with("if ") || t.starts_with("while ")) ++depth;
                    else if (t == "end") --depth;
                    else if (depth == 0 && (t.starts_with("elseif ") || t == "else")) {
                        branches.back().bEnd = k;
                        if (t == "else") branches.push_back({"", k + 1, blkEnd, true});
                        else branches.push_back({trim(t.substr(7)), k + 1, blkEnd, false});
                    }
                }
                try {
                    for (const auto& br : branches) {
                        bool take = br.isElse;
                        if (!take) {
                            const auto toks = tokenize(br.cond);
                            Evaluator ev(toks, res, options);
                            take = std::fabs(ev.parseExpr().asScalar()) > 1e-12;
                        }
                        if (take) {
                            if (!self(self, br.bStart, br.bEnd)) return false;
                            break;
                        }
                    }
                } catch (const std::exception& ex) {
                    res.error = "Error en condicion 'if': " + std::string(ex.what());
                    res.ok = false;
                    return false;
                }
                idx = blkEnd;
                continue;
            }

            // Comando load('archivo.mat') o load archivo.mat -> inyecta variables al workspace
            if (s.starts_with("load(") || s.starts_with("load ")) {
                std::string arg;
                if (s.starts_with("load(")) {
                    const auto rp = s.rfind(')');
                    if (rp != std::string::npos && rp > 5) arg = trim(s.substr(5, rp - 5));
                } else {
                    arg = trim(s.substr(5));
                }
                if (arg.size() >= 2 && ((arg.front() == '\'' && arg.back() == '\'') ||
                                        (arg.front() == '"' && arg.back() == '"'))) {
                    arg = arg.substr(1, arg.size() - 2);
                }
                if (!arg.empty()) {
                    std::filesystem::path matP = std::filesystem::u8path(arg);
                    std::error_code ec;
                    if (matP.is_relative() && !res.sourcePath.empty()) {
                        const auto cand = std::filesystem::u8path(res.sourcePath).parent_path() / matP;
                        if (std::filesystem::is_regular_file(cand, ec)) matP = cand;
                    }
                    if (!std::filesystem::is_regular_file(matP, ec) && matP.extension().empty()) {
                        auto withExt = matP; withExt += ".mat";
                        if (std::filesystem::is_regular_file(withExt, ec)) matP = withExt;
                    }
                    const auto mf = readMatV5File(matP);
                    if (mf.ok) {
                        for (const auto& [vname, arr] : mf.arrays) {
                            if (arr.rows == 1 && arr.cols == 1 && !arr.realData.empty()) {
                                res.workspace[vname] = MatlabValue::makeScalar(arr.realData[0]);
                            } else if (!arr.realData.empty()) {
                                res.workspace[vname] = MatlabValue::makeRealVector(arr.realData);
                            }
                        }
                        continue;
                    }
                }
            }

            // Comandos de limpieza o formato de figura sin paréntesis
            if (s == "clc" || s == "clear" || s == "clear all" || s == "close all" || s == "close" ||
                s == "clf" || s == "figure" || s == "hold on" || s == "hold off" ||
                s == "grid on" || s == "grid off" || s == "zgrid" || s == "datacursormode on" ||
                s.starts_with("clear ") || s.starts_with("close ") || s.starts_with("hold ") ||
                s.starts_with("grid ") || s.starts_with("datacursormode ")) {
                continue;
            }

            try {
                // Detectar asignación múltiple: [K, p] = rlocfind(Gz), [b, a] = butter(4, 0.2), [Gm, Pm, Wcg, Wcp] = margin(G)
                if (s.starts_with("[")) {
                    const auto rb = s.find(']');
                    const auto eq = (rb != std::string::npos) ? s.find('=', rb + 1) : std::string::npos;
                    if (rb != std::string::npos && eq != std::string::npos &&
                        (eq + 1 >= s.size() || s[eq + 1] != '=')) {
                        const std::string lhsList = s.substr(1, rb - 1);
                        const std::string rhsStr = trim(s.substr(eq + 1));
                        const auto toks = tokenize(rhsStr);
                        Evaluator ev(toks, res, options);
                        const auto val = ev.parseExpr();

                        std::vector<std::string> names;
                        std::istringstream iss(lhsList);
                        std::string item;
                        while (std::getline(iss, item, ',')) {
                            std::istringstream ws(item);
                            std::string tok;
                            while (ws >> tok) names.push_back(tok);
                        }
                        if (!val.multiOut.empty()) {
                            for (std::size_t mi = 0; mi < names.size() && mi < val.multiOut.size(); ++mi) {
                                res.workspace[names[mi]] = val.multiOut[mi];
                            }
                        } else {
                            if (!names.empty()) res.workspace[names[0]] = val;
                            for (std::size_t mi = 1; mi < names.size(); ++mi) {
                                res.workspace[names[mi]] = MatlabValue::makeScalar(0.0);
                            }
                        }
                        continue;
                    }
                }

                // Detectar asignación simple: var = expr (cuidando '==', '<=', '>=', '~=')
                std::size_t assignPos = std::string::npos;
                {
                    int par = 0, brk = 0;
                    bool inS = false, inD = false;
                    for (std::size_t i = 0; i < s.size(); ++i) {
                        const char c = s[i];
                        if (c == '\'' && !inD) inS = !inS;
                        else if (c == '"' && !inS) inD = !inD;
                        else if (!inS && !inD) {
                            if (c == '(') ++par;
                            else if (c == ')') --par;
                            else if (c == '[') ++brk;
                            else if (c == ']') --brk;
                            else if (c == '=' && par == 0 && brk == 0) {
                                const char prev = (i > 0) ? s[i - 1] : '\0';
                                const char next = (i + 1 < s.size()) ? s[i + 1] : '\0';
                                if (prev != '=' && prev != '<' && prev != '>' && prev != '~' && next != '=') {
                                    assignPos = i;
                                    break;
                                }
                            }
                        }
                    }
                }

                if (assignPos != std::string::npos) {
                    const std::string varName = trim(s.substr(0, assignPos));
                    const std::string rhsStr = trim(s.substr(assignPos + 1));
                    const auto toks = tokenize(rhsStr);
                    Evaluator ev(toks, res, options);
                    const auto val = ev.parseExpr();
                    res.workspace[varName] = val;
                    if (!st.silent) {
                        if (val.kind == MatlabValue::Kind::Scalar) {
                            res.stdoutLines.push_back(varName + " = " + std::to_string(val.scalar));
                        } else if (val.kind == MatlabValue::Kind::TransferFunc) {
                            res.stdoutLines.push_back(varName + " = " + val.tf.toString());
                        } else if (val.kind == MatlabValue::Kind::StepInfoVal) {
                            res.stdoutLines.push_back(varName + " = " + lab::control::stepInfoToJson(val.stepInfo));
                        }
                    }
                } else {
                    const auto toks = tokenize(s);
                    Evaluator ev(toks, res, options);
                    const auto val = ev.parseExpr();
                    res.workspace["ans"] = val;
                }
            } catch (const std::exception& ex) {
                res.error = "Error en sentencia '" + s + "': " + ex.what();
                res.ok = false;
                return false;
            }
        }
        return true;
    };

    if (!execRange(execRange, 0, stmts.size())) return res;

    res.ok = true;
    return res;
}

MatlabExecResult executeMatlabFile(const std::filesystem::path& path,
                                   const MatlabExecOptions& options) {
    MatlabExecResult res;
    auto u8 = path.u8string();
    res.sourcePath.assign(reinterpret_cast<const char*>(u8.data()), u8.size());
    std::ifstream f(path, std::ios::binary);
    if (!f) {
        res.error = "No se pudo abrir archivo MATLAB: " + res.sourcePath;
        return res;
    }
    std::string ext = path.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    std::string code;
    if (ext == ".mlx") {
        const std::vector<std::uint8_t> raw((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        const auto rep = extractMlxCodeBytes(raw, &code);
        if (!rep.ok || code.empty()) {
            res.error = rep.error.empty() ? "No se pudo extraer codigo MATLAB de .mlx" : rep.error;
            return res;
        }
    } else {
        std::ostringstream ss;
        ss << f.rdbuf();
        code = ss.str();
    }

    MatlabExecOptions effOpts = options;
    std::string autoLoadedSlxName;
    if (effOpts.autoLoadSiblingSlx && code.find("out.") != std::string::npos) {
        std::error_code ec;
        const auto dir = path.parent_path();
        const auto stem = path.stem();
        const std::vector<std::filesystem::path> cands = {
            dir / (stem.wstring() + L"_simulink.slx"),
            dir / (stem.wstring() + L".slx")
        };
        for (const auto& cand : cands) {
            if (!std::filesystem::is_regular_file(cand, ec)) continue;
            const auto slxModel = parseSlxFile(cand);
            if (!slxModel.ok || slxModel.status != "ready") continue;
            const auto sim = simulateSlxModel(slxModel);
            if (!sim.ok || sim.time.empty()) continue;
            effOpts.initialWorkspace.try_emplace("out.tout", MatlabValue::makeRealVector(sim.time));
            for (const auto& [sigName, sigVec] : sim.signals) {
                effOpts.initialWorkspace.try_emplace("out." + sigName + ".Data", MatlabValue::makeRealVector(sigVec));
                effOpts.initialWorkspace.try_emplace("out." + sigName + ".Time", MatlabValue::makeRealVector(sim.time));
            }
            auto cu8 = cand.filename().u8string();
            autoLoadedSlxName.assign(reinterpret_cast<const char*>(cu8.data()), cu8.size());
            break;
        }
    }

    res = executeMatlabCode(code, effOpts, res.sourcePath);
    if (!autoLoadedSlxName.empty()) {
        res.stdoutLines.insert(res.stdoutLines.begin(),
                               "Simulink sibling auto-simulado en out.*: " + autoLoadedSlxName);
    }
    return res;
}

std::string matlabResultToJson(const MatlabExecResult& res) {
    std::ostringstream oss;
    oss << "{\"ok\":" << (res.ok ? "true" : "false")
        << ",\"error\":\"" << jsonEscape(res.error) << "\""
        << ",\"sourcePath\":\"" << jsonEscape(res.sourcePath) << "\""
        << ",\"isSymbolic\":" << (res.isSymbolic ? "true" : "false")
        << ",\"isFunctionFile\":" << (res.isFunctionFile ? "true" : "false")
        << ",\"sympyAvailable\":" << (res.sympyAvailable ? "true" : "false")
        << ",\"sympyOutput\":\"" << jsonEscape(res.sympyOutput) << "\""
        << ",\"nativeSymbolicOutput\":\"" << jsonEscape(res.nativeSymbolicOutput) << "\""
        << ",\"workspaceKeys\":[";
    bool first = true;
    for (const auto& [k, _] : res.workspace) {
        if (!first) oss << ',';
        first = false;
        oss << "\"" << jsonEscape(k) << "\"";
    }
    oss << "],\"plotCount\":" << res.plots.size()
        << ",\"plots\":[";
    for (std::size_t i = 0; i < res.plots.size(); ++i) {
        if (i > 0) oss << ',';
        const auto& p = res.plots[i];
        oss << "{\"kind\":\"" << jsonEscape(p.kind) << "\""
            << ",\"title\":\"" << jsonEscape(p.title) << "\""
            << ",\"pointCount\":" << p.y.size();
        if (p.kind == "step") oss << ",\"stepInfo\":" << lab::control::stepInfoToJson(p.stepInfo);
        if (p.kind == "bode") oss << ",\"bode\":" << lab::control::controlBodeToJson(p.bode);
        if (p.kind == "rlocus") oss << ",\"rlocus\":" << lab::control::rootLocusToJson(p.rlocus);
        oss << '}';
    }
    oss << "],\"stdout\":[";
    for (std::size_t i = 0; i < res.stdoutLines.size(); ++i) {
        if (i > 0) oss << ',';
        oss << "\"" << jsonEscape(res.stdoutLines[i]) << "\"";
    }
    oss << "],\"warnings\":[";
    for (std::size_t i = 0; i < res.warnings.size(); ++i) {
        if (i > 0) oss << ',';
        oss << "\"" << jsonEscape(res.warnings[i]) << "\"";
    }
    oss << "]}";
    return oss.str();
}

// ============================================================================
// Lector y escritor nativo C++23 de archivos binarios MATLAB Level 5 (.mat)
// ============================================================================

namespace {

constexpr std::uint32_t kMiInt8       = 1;
constexpr std::uint32_t kMiUint8      = 2;
constexpr std::uint32_t kMiInt16      = 3;
constexpr std::uint32_t kMiUint16     = 4;
constexpr std::uint32_t kMiInt32      = 5;
constexpr std::uint32_t kMiUint32     = 6;
constexpr std::uint32_t kMiSingle     = 7;
constexpr std::uint32_t kMiDouble     = 9;
constexpr std::uint32_t kMiInt64      = 12;
constexpr std::uint32_t kMiUint64     = 13;
constexpr std::uint32_t kMiMatrix     = 14;
constexpr std::uint32_t kMiCompressed = 15;
constexpr std::uint32_t kMiUtf8       = 16;

constexpr std::uint8_t kMxDoubleClass = 6;

std::uint16_t readU16Mat(const std::uint8_t* p, bool be) {
    return be ? static_cast<std::uint16_t>((static_cast<std::uint16_t>(p[0]) << 8) | p[1])
              : static_cast<std::uint16_t>(p[0] | (static_cast<std::uint16_t>(p[1]) << 8));
}

std::uint32_t readU32Mat(const std::uint8_t* p, bool be) {
    if (be) {
        return (static_cast<std::uint32_t>(p[0]) << 24) |
               (static_cast<std::uint32_t>(p[1]) << 16) |
               (static_cast<std::uint32_t>(p[2]) << 8) |
               static_cast<std::uint32_t>(p[3]);
    }
    return static_cast<std::uint32_t>(p[0]) |
           (static_cast<std::uint32_t>(p[1]) << 8) |
           (static_cast<std::uint32_t>(p[2]) << 16) |
           (static_cast<std::uint32_t>(p[3]) << 24);
}

std::uint64_t readU64Mat(const std::uint8_t* p, bool be) {
    if (be) {
        return (static_cast<std::uint64_t>(readU32Mat(p, true)) << 32) |
               static_cast<std::uint64_t>(readU32Mat(p + 4, true));
    }
    return static_cast<std::uint64_t>(readU32Mat(p, false)) |
           (static_cast<std::uint64_t>(readU32Mat(p + 4, false)) << 32);
}

float readF32Mat(const std::uint8_t* p, bool be) {
    const std::uint32_t bits = readU32Mat(p, be);
    float v = 0.0f;
    std::memcpy(&v, &bits, sizeof(v));
    return v;
}

double readF64Mat(const std::uint8_t* p, bool be) {
    const std::uint64_t bits = readU64Mat(p, be);
    double v = 0.0;
    std::memcpy(&v, &bits, sizeof(v));
    return v;
}

std::uint32_t computeAdler32(std::span<const std::uint8_t> data) {
    constexpr std::uint32_t kMod = 65521u;
    std::uint32_t s1 = 1u, s2 = 0u;
    for (std::uint8_t b : data) {
        s1 = (s1 + b) % kMod;
        s2 = (s2 + s1) % kMod;
    }
    return (s2 << 16) | s1;
}

bool readMatTag(std::span<const std::uint8_t> buf, std::size_t& pos, bool be,
                std::uint32_t& dataType, std::span<const std::uint8_t>& payload,
                std::size_t& nextPos) {
    if (pos + 8 > buf.size()) return false;
    const std::uint32_t w0 = readU32Mat(buf.data() + pos, be);
    const std::uint32_t upper = (w0 >> 16) & 0xFFFFu;
    if (upper != 0u) {
        // Small Data Element (4-byte tag + up to 4 bytes payload, padded to 8 bytes total)
        dataType = w0 & 0xFFFFu;
        const std::size_t nBytes = upper;
        if (nBytes > 4 || pos + 4 + nBytes > buf.size()) return false;
        payload = buf.subspan(pos + 4, nBytes);
        nextPos = pos + 8;
        return true;
    }
    dataType = w0;
    const std::size_t nBytes = readU32Mat(buf.data() + pos + 4, be);
    if (pos + 8 + nBytes > buf.size()) return false;
    payload = buf.subspan(pos + 8, nBytes);
    // Per MathWorks MAT-File Level 5 spec, miCOMPRESSED (15) is NOT padded to 8-byte boundaries.
    const std::size_t advance = (dataType == kMiCompressed) ? nBytes : ((nBytes + 7u) & ~std::size_t{7u});
    nextPos = std::min(buf.size(), pos + 8 + advance);
    return true;
}

bool decodeNumericSubElement(std::uint32_t dt, std::span<const std::uint8_t> pay, bool be,
                             std::size_t count, std::vector<double>& outColMajor) {
    outColMajor.clear();
    outColMajor.reserve(count);
    auto need = [&](std::size_t elemSize) { return count * elemSize <= pay.size(); };
    switch (dt) {
        case kMiInt8:
            if (!need(1)) return false;
            for (std::size_t i = 0; i < count; ++i)
                outColMajor.push_back(static_cast<double>(static_cast<std::int8_t>(pay[i])));
            return true;
        case kMiUint8:
            if (!need(1)) return false;
            for (std::size_t i = 0; i < count; ++i)
                outColMajor.push_back(static_cast<double>(pay[i]));
            return true;
        case kMiInt16:
            if (!need(2)) return false;
            for (std::size_t i = 0; i < count; ++i)
                outColMajor.push_back(static_cast<double>(static_cast<std::int16_t>(readU16Mat(pay.data() + 2 * i, be))));
            return true;
        case kMiUint16:
            if (!need(2)) return false;
            for (std::size_t i = 0; i < count; ++i)
                outColMajor.push_back(static_cast<double>(readU16Mat(pay.data() + 2 * i, be)));
            return true;
        case kMiInt32:
            if (!need(4)) return false;
            for (std::size_t i = 0; i < count; ++i)
                outColMajor.push_back(static_cast<double>(static_cast<std::int32_t>(readU32Mat(pay.data() + 4 * i, be))));
            return true;
        case kMiUint32:
            if (!need(4)) return false;
            for (std::size_t i = 0; i < count; ++i)
                outColMajor.push_back(static_cast<double>(readU32Mat(pay.data() + 4 * i, be)));
            return true;
        case kMiSingle:
            if (!need(4)) return false;
            for (std::size_t i = 0; i < count; ++i)
                outColMajor.push_back(static_cast<double>(readF32Mat(pay.data() + 4 * i, be)));
            return true;
        case kMiDouble:
            if (!need(8)) return false;
            for (std::size_t i = 0; i < count; ++i)
                outColMajor.push_back(readF64Mat(pay.data() + 8 * i, be));
            return true;
        case kMiInt64:
            if (!need(8)) return false;
            for (std::size_t i = 0; i < count; ++i)
                outColMajor.push_back(static_cast<double>(static_cast<std::int64_t>(readU64Mat(pay.data() + 8 * i, be))));
            return true;
        case kMiUint64:
            if (!need(8)) return false;
            for (std::size_t i = 0; i < count; ++i)
                outColMajor.push_back(static_cast<double>(readU64Mat(pay.data() + 8 * i, be)));
            return true;
        default:
            return false;
    }
}

void parseMatMatrixPayload(std::span<const std::uint8_t> pay, bool be, MatV5File& out) {
    std::size_t pos = 0;
    std::uint32_t dt = 0;
    std::span<const std::uint8_t> sub;
    std::size_t next = 0;

    // 1. Array Flags (miUINT32, 8 bytes)
    if (!readMatTag(pay, pos, be, dt, sub, next) || dt != kMiUint32 || sub.size() < 8) {
        out.warnings.push_back("miMATRIX omitida: Array Flags invalidos");
        return;
    }
    pos = next;
    const std::uint32_t flags0 = readU32Mat(sub.data(), be);
    const std::uint8_t mxClass = static_cast<std::uint8_t>(flags0 & 0xFFu);
    const bool isComplex = (flags0 & 0x0800u) != 0u;

    // 2. Dimensions Array (miINT32)
    if (!readMatTag(pay, pos, be, dt, sub, next) || dt != kMiInt32 || sub.size() < 8) {
        out.warnings.push_back("miMATRIX omitida: Dimensions Array invalidos");
        return;
    }
    pos = next;
    const std::size_t ndims = sub.size() / 4;
    std::vector<std::size_t> dims;
    dims.reserve(ndims);
    for (std::size_t i = 0; i < ndims; ++i) {
        const std::int32_t d = static_cast<std::int32_t>(readU32Mat(sub.data() + 4 * i, be));
        if (d < 0) {
            out.warnings.push_back("miMATRIX omitida: dimension negativa");
            return;
        }
        dims.push_back(static_cast<std::size_t>(d));
    }

    // 3. Array Name (miINT8 / miUINT8 / miUTF8)
    if (!readMatTag(pay, pos, be, dt, sub, next) ||
        (dt != kMiInt8 && dt != kMiUint8 && dt != kMiUtf8)) {
        out.warnings.push_back("miMATRIX omitida: Array Name invalido");
        return;
    }
    pos = next;
    std::string name(reinterpret_cast<const char*>(sub.data()), sub.size());
    while (!name.empty() && name.back() == '\0') name.pop_back();
    if (name.empty()) name = "var_" + std::to_string(out.arrays.size() + 1);

    // Numeric classes 6..15 (double, single, int8..uint64)
    if (mxClass < 6 || mxClass > 15) {
        out.warnings.push_back("Variable .mat no numerica omitida: " + name + " (class=" + std::to_string(mxClass) + ")");
        return;
    }

    constexpr std::size_t kMaxMatElems = 4'000'000u;
    const std::size_t rows = dims.empty() ? 0 : dims[0];
    std::size_t cols = dims.size() >= 2 ? dims[1] : 1;
    bool dimOverflow = (rows > kMaxMatElems) || (cols > kMaxMatElems);
    for (std::size_t d = 2; d < dims.size() && !dimOverflow; ++d) {
        if (dims[d] == 0) {
            cols = 0;
        } else if (cols > kMaxMatElems / dims[d]) {
            dimOverflow = true;
        } else {
            cols *= dims[d];
        }
    }
    if (!dimOverflow && rows > 0 && cols > kMaxMatElems / rows) {
        dimOverflow = true;
    }
    if (dimOverflow) {
        out.warnings.push_back("Variable .mat excede limite de elementos o desborda dimensiones: " + name);
        return;
    }
    const std::size_t totalElems = rows * cols;

    MatV5Array arr;
    arr.name = name;
    arr.rows = rows;
    arr.cols = cols;
    arr.isComplex = isComplex;

    // 4. Real part (column-major in MAT v5 -> convert to row-major)
    if (totalElems > 0) {
        if (!readMatTag(pay, pos, be, dt, sub, next)) {
            out.warnings.push_back("miMATRIX truncada en parte real: " + name);
            return;
        }
        pos = next;
        std::vector<double> colReal;
        if (!decodeNumericSubElement(dt, sub, be, totalElems, colReal)) {
            out.warnings.push_back("Tipo de datos numerico no soportado en parte real: " + name);
            return;
        }
        arr.realData.resize(totalElems);
        for (std::size_t c = 0; c < cols; ++c) {
            for (std::size_t r = 0; r < rows; ++r) {
                arr.realData[r * cols + c] = colReal[c * rows + r];
            }
        }
        if (isComplex) {
            if (!readMatTag(pay, pos, be, dt, sub, next)) {
                out.warnings.push_back("miMATRIX truncada en parte imaginaria: " + name);
                return;
            }
            pos = next;
            std::vector<double> colImag;
            if (!decodeNumericSubElement(dt, sub, be, totalElems, colImag)) {
                out.warnings.push_back("Tipo de datos numerico no soportado en parte imaginaria: " + name);
                return;
            }
            arr.imagData.resize(totalElems);
            for (std::size_t c = 0; c < cols; ++c) {
                for (std::size_t r = 0; r < rows; ++r) {
                    arr.imagData[r * cols + c] = colImag[c * rows + r];
                }
            }
        }
    }

    out.arrays[arr.name] = std::move(arr);
}

void pushU16LE(std::vector<std::uint8_t>& out, std::uint16_t v) {
    out.push_back(static_cast<std::uint8_t>(v & 0xFFu));
    out.push_back(static_cast<std::uint8_t>((v >> 8) & 0xFFu));
}

void pushU32LE(std::vector<std::uint8_t>& out, std::uint32_t v) {
    out.push_back(static_cast<std::uint8_t>(v & 0xFFu));
    out.push_back(static_cast<std::uint8_t>((v >> 8) & 0xFFu));
    out.push_back(static_cast<std::uint8_t>((v >> 16) & 0xFFu));
    out.push_back(static_cast<std::uint8_t>((v >> 24) & 0xFFu));
}

void pushF64LE(std::vector<std::uint8_t>& out, double v) {
    std::uint64_t bits = 0;
    std::memcpy(&bits, &v, sizeof(bits));
    for (int i = 0; i < 8; ++i) {
        out.push_back(static_cast<std::uint8_t>((bits >> (8 * i)) & 0xFFu));
    }
}

void padTo8(std::vector<std::uint8_t>& out) {
    while ((out.size() & 7u) != 0u) out.push_back(0u);
}

} // namespace

MatV5File readMatV5Bytes(std::span<const std::uint8_t> data) {
    MatV5File mf;
    if (data.size() < 128) {
        mf.error = "Archivo .mat demasiado corto (<128 bytes de cabecera Level 5)";
        return mf;
    }
    if (data[0] == 0 && data[1] == 0 && data[2] == 0 && data[3] == 0) {
        mf.error = "Cabecera .mat Level 4 (legacy) detectada; se requiere MAT Level 5";
        return mf;
    }
    if (data[126] == 'I' && data[127] == 'M') {
        mf.bigEndian = false;
    } else if (data[126] == 'M' && data[127] == 'I') {
        mf.bigEndian = true;
    } else {
        mf.error = "Indicador de endianness MAT Level 5 invalido (se esperaba IM o MI)";
        return mf;
    }
    mf.version = readU16Mat(data.data() + 124, mf.bigEndian);
    mf.headerText.assign(reinterpret_cast<const char*>(data.data()), 116);
    while (!mf.headerText.empty() && (mf.headerText.back() == ' ' || mf.headerText.back() == '\0')) {
        mf.headerText.pop_back();
    }
    const bool hasHdf5Sig = data.size() >= 520 &&
        data[512] == 0x89u && data[513] == 'H' && data[514] == 'D' && data[515] == 'F' &&
        data[516] == '\r' && data[517] == '\n' && data[518] == 0x1Au && data[519] == '\n';
    if (mf.version == 0x0200u || hasHdf5Sig) {
        const auto h5 = readHdf5DatasetsBytes(data);
        if (h5.ok && !h5.datasets.empty()) {
            for (const auto& ds : h5.datasets) {
                if (ds.name.empty() || ds.values.empty()) continue;
                MatV5Array arr;
                arr.name = ds.name;
                if (ds.dims.size() >= 2) {
                    arr.rows = static_cast<std::size_t>(ds.dims[0]);
                    arr.cols = static_cast<std::size_t>(ds.dims[1]);
                } else {
                    arr.rows = 1;
                    arr.cols = ds.values.size();
                }
                arr.realData = ds.values;
                mf.arrays[arr.name] = std::move(arr);
            }
            if (!mf.arrays.empty()) {
                mf.ok = true;
                return mf;
            }
        }
        mf.error = "Archivo .mat v7.3 (HDF5) detectado sin datasets legibles por el lector HDF5 nativo";
        return mf;
    }
    if (mf.version != 0x0100u) {
        mf.error = "Version de cabecera MAT Level 5 no soportada: " + std::to_string(mf.version);
        return mf;
    }

    std::size_t pos = 128;
    while (pos + 8 <= data.size()) {
        std::uint32_t dt = 0;
        std::span<const std::uint8_t> pay;
        std::size_t next = 0;
        if (!readMatTag(data, pos, mf.bigEndian, dt, pay, next)) {
            mf.error = "Etiqueta MAT v5 truncada o corrupta en offset " + std::to_string(pos);
            return mf;
        }
        pos = next;
        if (dt == kMiMatrix) {
            parseMatMatrixPayload(pay, mf.bigEndian, mf);
        } else if (dt == kMiCompressed) {
            mf.hadCompressedElements = true;
            if (pay.size() < 6) {
                mf.error = "Elemento miCOMPRESSED demasiado corto";
                return mf;
            }
            const std::uint8_t cmf = pay[0];
            const std::uint8_t flg = pay[1];
            if ((cmf & 0x0Fu) != 8u || (((static_cast<unsigned>(cmf) << 8) | flg) % 31u) != 0u) {
                mf.error = "Cabecera zlib invalida en miCOMPRESSED";
                return mf;
            }
            if ((flg & 0x20u) != 0u) {
                mf.error = "Flujo zlib con diccionario predefinido (FDICT) no soportado en miCOMPRESSED";
                mf.warnings.push_back(mf.error);
                return mf;
            }
            constexpr std::size_t hdrLen = 2u;
            if (pay.size() <= hdrLen + 4u) {
                mf.error = "Flujo zlib truncado en miCOMPRESSED";
                return mf;
            }
            const std::uint32_t expectedAdler = readU32Mat(pay.data() + pay.size() - 4u, true);
            const auto rawDeflate = pay.subspan(hdrLen, pay.size() - hdrLen - 4u);
            auto inflated = deflateInflate(rawDeflate, 32u << 20);
            if (!inflated) {
                mf.error = "Fallo al descomprimir miCOMPRESSED: " + inflated.error();
                return mf;
            }
            const std::uint32_t actualAdler = computeAdler32(*inflated);
            if (actualAdler != expectedAdler) {
                mf.error = "Checksum Adler-32 invalido en miCOMPRESSED";
                return mf;
            }
            std::size_t ipos = 0;
            std::uint32_t idt = 0;
            std::span<const std::uint8_t> ipay;
            std::size_t inext = 0;
            if (readMatTag(*inflated, ipos, mf.bigEndian, idt, ipay, inext) && idt == kMiMatrix) {
                parseMatMatrixPayload(ipay, mf.bigEndian, mf);
            } else {
                mf.warnings.push_back("Elemento miCOMPRESSED sin miMATRIX interno valido");
            }
        } else {
            mf.warnings.push_back("Elemento MAT superior omitido (dataType=" + std::to_string(dt) + ")");
        }
    }
    if (pos < data.size()) {
        mf.warnings.push_back("Bytes finales incompletos ignorados al final de .mat (" +
                              std::to_string(data.size() - pos) + " B)");
    }

    mf.ok = true;
    return mf;
}

MatV5File readMatV5File(const std::filesystem::path& path) {
    MatV5File mf;
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) {
        auto u8 = path.u8string();
        mf.error = "No se pudo abrir archivo .mat: " + std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
        return mf;
    }
    ifs.seekg(0, std::ios::end);
    const auto sz = ifs.tellg();
    if (sz < 0 || static_cast<std::size_t>(sz) > (64u << 20)) {
        mf.error = "Tamano de archivo .mat fuera de limites (max 64 MB)";
        return mf;
    }
    ifs.seekg(0, std::ios::beg);
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(sz));
    if (!bytes.empty()) {
        ifs.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    }
    return readMatV5Bytes(bytes);
}

std::vector<std::uint8_t> writeMatV5Bytes(const std::map<std::string, MatV5Array>& arrays,
                                         const std::string& description) {
    std::vector<std::uint8_t> out;
    out.reserve(128 + arrays.size() * 128);

    // 128-byte MAT Level 5 header
    std::string desc = description.empty() ? "MATLAB 5.0 MAT-file, Platform: Lab-EL2110 C++23" : description;
    if (desc.size() > 116) desc.resize(116);
    out.insert(out.end(), desc.begin(), desc.end());
    while (out.size() < 116) out.push_back(static_cast<std::uint8_t>(' '));
    for (int i = 0; i < 8; ++i) out.push_back(0u); // subsystem offset
    pushU16LE(out, 0x0100u);                        // version 1.0
    out.push_back(static_cast<std::uint8_t>('I'));  // little-endian indicator
    out.push_back(static_cast<std::uint8_t>('M'));

    for (const auto& [key, arr] : arrays) {
        const std::string varName = arr.name.empty() ? key : arr.name;
        const std::size_t rows = arr.rows;
        const std::size_t cols = arr.cols;
        const std::size_t count = rows * cols;
        const bool cpx = arr.isComplex && arr.imagData.size() >= count;

        std::vector<std::uint8_t> matBody;
        // 1. Array Flags (miUINT32, 8 bytes)
        pushU32LE(matBody, kMiUint32);
        pushU32LE(matBody, 8u);
        pushU32LE(matBody, static_cast<std::uint32_t>(kMxDoubleClass) | (cpx ? 0x0800u : 0u));
        pushU32LE(matBody, 0u);

        // 2. Dimensions Array (miINT32, 8 bytes)
        pushU32LE(matBody, kMiInt32);
        pushU32LE(matBody, 8u);
        pushU32LE(matBody, static_cast<std::uint32_t>(rows));
        pushU32LE(matBody, static_cast<std::uint32_t>(cols));

        // 3. Array Name (miINT8, padded to 8 bytes)
        pushU32LE(matBody, kMiInt8);
        pushU32LE(matBody, static_cast<std::uint32_t>(varName.size()));
        matBody.insert(matBody.end(), varName.begin(), varName.end());
        padTo8(matBody);

        // 4. Real Part (miDOUBLE, column-major)
        pushU32LE(matBody, kMiDouble);
        pushU32LE(matBody, static_cast<std::uint32_t>(count * 8u));
        for (std::size_t c = 0; c < cols; ++c) {
            for (std::size_t r = 0; r < rows; ++r) {
                const std::size_t idx = r * cols + c;
                pushF64LE(matBody, idx < arr.realData.size() ? arr.realData[idx] : 0.0);
            }
        }
        padTo8(matBody);

        // 5. Imaginary Part (miDOUBLE, column-major, if complex)
        if (cpx) {
            pushU32LE(matBody, kMiDouble);
            pushU32LE(matBody, static_cast<std::uint32_t>(count * 8u));
            for (std::size_t c = 0; c < cols; ++c) {
                for (std::size_t r = 0; r < rows; ++r) {
                    const std::size_t idx = r * cols + c;
                    pushF64LE(matBody, idx < arr.imagData.size() ? arr.imagData[idx] : 0.0);
                }
            }
            padTo8(matBody);
        }

        // Top-level miMATRIX tag + body
        pushU32LE(out, kMiMatrix);
        pushU32LE(out, static_cast<std::uint32_t>(matBody.size()));
        out.insert(out.end(), matBody.begin(), matBody.end());
        padTo8(out);
    }

    return out;
}

bool writeMatV5File(const std::filesystem::path& path,
                    const std::map<std::string, MatV5Array>& arrays,
                    std::string* errOut) {
    const auto bytes = writeMatV5Bytes(arrays);
    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    if (!ofs) {
        if (errOut) *errOut = "No se pudo escribir archivo .mat";
        return false;
    }
    ofs.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    if (!ofs) {
        if (errOut) *errOut = "Error de escritura en archivo .mat";
        return false;
    }
    return true;
}

std::string matV5ToJson(const MatV5File& mf) {
    std::ostringstream oss;
    oss << "{\"ok\":" << (mf.ok ? "true" : "false")
        << ",\"error\":\"" << jsonEscape(mf.error) << "\""
        << ",\"headerText\":\"" << jsonEscape(mf.headerText) << "\""
        << ",\"version\":" << mf.version
        << ",\"bigEndian\":" << (mf.bigEndian ? "true" : "false")
        << ",\"hadCompressedElements\":" << (mf.hadCompressedElements ? "true" : "false")
        << ",\"arrayCount\":" << mf.arrays.size()
        << ",\"arrays\":{";
    bool first = true;
    for (const auto& [name, arr] : mf.arrays) {
        if (!first) oss << ',';
        first = false;
        oss << "\"" << jsonEscape(name) << "\":{"
            << "\"rows\":" << arr.rows
            << ",\"cols\":" << arr.cols
            << ",\"isComplex\":" << (arr.isComplex ? "true" : "false")
            << ",\"realPreview\":[";
        const std::size_t lim = std::min<std::size_t>(arr.realData.size(), 16u);
        oss << std::setprecision(10);
        for (std::size_t i = 0; i < lim; ++i) {
            if (i > 0) oss << ',';
            if (std::isfinite(arr.realData[i])) oss << arr.realData[i];
            else oss << "null";
        }
        oss << "]}";
    }
    oss << "},\"warnings\":[";
    for (std::size_t i = 0; i < mf.warnings.size(); ++i) {
        if (i > 0) oss << ',';
        oss << "\"" << jsonEscape(mf.warnings[i]) << "\"";
    }
    oss << "]}";
    return oss.str();
}

} // namespace lab::importers
