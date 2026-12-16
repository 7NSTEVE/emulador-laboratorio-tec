#include "importers/ggb_importer.h"

#include "curriculum/sha256.h"
#include "importers/xml_pull.h"
#include "importers/zip_inflate.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <numbers>
#include <sstream>

namespace lab::importers {
namespace {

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

std::string trimAscii(std::string_view sv) {
    std::size_t a = 0;
    while (a < sv.size() && std::isspace(static_cast<unsigned char>(sv[a]))) ++a;
    std::size_t b = sv.size();
    while (b > a && std::isspace(static_cast<unsigned char>(sv[b - 1]))) --b;
    return std::string(sv.substr(a, b - a));
}

bool parseDoubleOpt(const std::string& s, double& out) {
    if (s.empty()) return false;
    try {
        std::size_t pos = 0;
        const double value = std::stod(s, &pos);
        while (pos < s.size() && std::isspace(static_cast<unsigned char>(s[pos]))) ++pos;
        if (pos != s.size() || !std::isfinite(value)) return false;
        out = value;
        return true;
    } catch (...) {
        return false;
    }
}

std::uint32_t readBe32(const std::uint8_t* p) {
    return (static_cast<std::uint32_t>(p[0]) << 24) |
           (static_cast<std::uint32_t>(p[1]) << 16) |
           (static_cast<std::uint32_t>(p[2]) << 8) |
           static_cast<std::uint32_t>(p[3]);
}

std::vector<std::string> scanJsCallbacks(const std::string& js) {
    std::vector<std::string> out;
    std::size_t pos = 0;
    while ((pos = js.find("function", pos)) != std::string::npos) {
        pos += 8;
        while (pos < js.size() && std::isspace(static_cast<unsigned char>(js[pos]))) ++pos;
        std::size_t start = pos;
        while (pos < js.size() && (std::isalnum(static_cast<unsigned char>(js[pos])) || js[pos] == '_')) ++pos;
        if (pos > start) out.push_back(js.substr(start, pos - start));
    }
    return out;
}

// Evaluador matemático seguro (descenso recursivo, sin eval de sistema)
class GgbMathExpr {
public:
    GgbMathExpr(std::string_view src, const std::map<std::string, double>& vars,
                const std::map<std::string, std::string>* fns = nullptr, int depth = 0)
        : s_(src), vars_(vars), fns_(fns), depth_(depth) {}

    bool eval(double& out) {
        pos_ = 0;
        ok_ = true;
        out = parseComparison();
        skipWs();
        if (pos_ != s_.size()) ok_ = false;
        return ok_ && std::isfinite(out);
    }

private:
    std::string_view s_;
    const std::map<std::string, double>& vars_;
    const std::map<std::string, std::string>* fns_ = nullptr;
    int depth_ = 0;
    std::size_t pos_ = 0;
    bool ok_ = true;

    void skipWs() {
        while (pos_ < s_.size() && std::isspace(static_cast<unsigned char>(s_[pos_]))) ++pos_;
    }

    bool match(std::string_view tok) {
        skipWs();
        if (s_.substr(pos_, tok.size()) == tok) {
            pos_ += tok.size();
            return true;
        }
        return false;
    }

    double parseComparison() {
        double lhs = parseAddSub();
        skipWs();
        if (match(">=")) return (lhs >= parseAddSub()) ? 1.0 : 0.0;
        if (match("<=")) return (lhs <= parseAddSub()) ? 1.0 : 0.0;
        if (match(">")) return (lhs > parseAddSub()) ? 1.0 : 0.0;
        if (match("<")) return (lhs < parseAddSub()) ? 1.0 : 0.0;
        return lhs;
    }

    double parseAddSub() {
        double v = parseMulDiv();
        while (ok_) {
            skipWs();
            if (match("+")) v += parseMulDiv();
            else if (match("-")) v -= parseMulDiv();
            else break;
        }
        return v;
    }

    double parseMulDiv() {
        double v = parsePower();
        while (ok_) {
            skipWs();
            if (match("*")) v *= parsePower();
            else if (match("/")) {
                double d = parsePower();
                if (std::fabs(d) < 1e-15) { ok_ = false; return 0.0; }
                v /= d;
            } else break;
        }
        return v;
    }

    double parsePower() {
        double base = parseUnary();
        skipWs();
        if (match("^")) {
            double expv = parsePower();
            return std::pow(base, expv);
        }
        return base;
    }

    double parseUnary() {
        skipWs();
        if (match("+")) return parseUnary();
        if (match("-")) return -parseUnary();
        return parsePrimary();
    }

    double parsePrimary() {
        skipWs();
        if (pos_ >= s_.size()) { ok_ = false; return 0.0; }
        if (s_[pos_] == '(') {
            ++pos_;
            double v = parseComparison();
            if (!match(")")) ok_ = false;
            return v;
        }
        if (std::isdigit(static_cast<unsigned char>(s_[pos_])) || s_[pos_] == '.') {
            std::size_t st = pos_;
            while (pos_ < s_.size() &&
                   (std::isdigit(static_cast<unsigned char>(s_[pos_])) || s_[pos_] == '.')) ++pos_;
            if (pos_ < s_.size() && (s_[pos_] == 'e' || s_[pos_] == 'E')) {
                ++pos_;
                if (pos_ < s_.size() && (s_[pos_] == '+' || s_[pos_] == '-')) ++pos_;
                while (pos_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[pos_]))) ++pos_;
            }
            double val = 0.0;
            if (!parseDoubleOpt(std::string(s_.substr(st, pos_ - st)), val)) ok_ = false;
            return val;
        }
        if (std::isalpha(static_cast<unsigned char>(s_[pos_])) || s_[pos_] == '_') {
            std::size_t st = pos_;
            while (pos_ < s_.size() &&
                   (std::isalnum(static_cast<unsigned char>(s_[pos_])) || s_[pos_] == '_')) ++pos_;
            const std::string id(s_.substr(st, pos_ - st));
            skipWs();
            if (pos_ < s_.size() && s_[pos_] == '(') {
                ++pos_;
                double arg = parseComparison();
                if (!match(")")) ok_ = false;
                if (id == "sin") return std::sin(arg);
                if (id == "cos") return std::cos(arg);
                if (id == "tan") return std::tan(arg);
                if (id == "sqrt") { if (arg < 0.0) { ok_ = false; return 0.0; } return std::sqrt(arg); }
                if (id == "abs") return std::fabs(arg);
                if (id == "exp") return std::exp(arg);
                if (id == "ln" || id == "log") { if (arg <= 0.0) { ok_ = false; return 0.0; } return std::log(arg); }
                if (id == "log10") { if (arg <= 0.0) { ok_ = false; return 0.0; } return std::log10(arg); }
                if (id == "asin") return std::asin(arg);
                if (id == "acos") return std::acos(arg);
                if (id == "atan") return std::atan(arg);
                if (fns_ && depth_ < 8) {
                    if (auto fit = fns_->find(id); fit != fns_->end()) {
                        std::map<std::string, double> callVars = vars_;
                        callVars["x"] = arg;
                        double fval = 0.0;
                        if (GgbMathExpr(fit->second, callVars, fns_, depth_ + 1).eval(fval)) {
                            return fval;
                        }
                    }
                }
                ok_ = false;
                return 0.0;
            }
            if (id == "pi" || id == "PI") return std::numbers::pi;
            if (id == "e") return std::numbers::e;
            auto it = vars_.find(id);
            if (it != vars_.end()) return it->second;
            ok_ = false;
            return 0.0;
        }
        ok_ = false;
        return 0.0;
    }
};

// Algunas construcciones almacenan el rango en radianes como "(2 * pi)".
// Aceptar solo expresiones constantes cortas, nunca macros ni callbacks.
bool parseSliderNumber(const std::string& src, double& out) {
    if (src.empty() || src.size() > 128) return false;
    const std::map<std::string, double> constants;
    double value = 0.0;
    if (!GgbMathExpr(src, constants).eval(value)) return false;
    out = value;
    return true;
}

std::vector<std::string> splitTopLevelCommas(std::string_view s) {
    std::vector<std::string> parts;
    int depth = 0;
    std::size_t start = 0;
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '(' || s[i] == '[') ++depth;
        else if (s[i] == ')' || s[i] == ']') --depth;
        else if (s[i] == ',' && depth == 0) {
            parts.push_back(trimAscii(s.substr(start, i - start)));
            start = i + 1;
        }
    }
    parts.push_back(trimAscii(s.substr(start)));
    return parts;
}

} // namespace

GgbDocument parseGgbBytes(std::span<const std::uint8_t> data, const std::string& label) {
    GgbDocument doc;
    doc.sourcePath = label;
    doc.sha256 = lab::curriculum::Sha256::hashBytes(data);

    const auto zip = openZipBytes(data);
    if (!zip.ok) {
        doc.error = "No se pudo abrir archivo .ggb como ZIP: " + zip.error;
        return doc;
    }
    doc.archiveEntries = zip.names();

    if (zip.has("geogebra_javascript.js")) {
        if (auto js = zip.readText("geogebra_javascript.js", 2u << 20)) {
            doc.javascriptSource = *js;
            doc.jsCallbacks = scanJsCallbacks(*js);
        }
    }

    if (!zip.has("geogebra.xml")) {
        doc.error = "El archivo .ggb no contiene geogebra.xml";
        return doc;
    }
    const auto xmlExp = zip.readText("geogebra.xml");
    if (!xmlExp) {
        doc.error = "Error descomprimiendo geogebra.xml: " + xmlExp.error();
        return doc;
    }

    try {
        XmlPull pull(*xmlExp);
        XmlTag tag;
        bool inConstruction = false;
        bool inElement = false;
        GgbElement curElem;
        bool inCommand = false;
        GgbCommand curCmd;

        while (pull.next(tag)) {
            if (tag.closing) {
                if (tag.name == "construction") inConstruction = false;
                else if (tag.name == "element" && inElement) {
                    doc.elements.push_back(std::move(curElem));
                    curElem = {};
                    inElement = false;
                } else if (tag.name == "command" && inCommand) {
                    doc.commands.push_back(std::move(curCmd));
                    curCmd = {};
                    inCommand = false;
                }
                continue;
            }

            if (tag.name == "geogebra") {
                doc.format = tag.attr("format");
                doc.version = tag.attr("version");
                continue;
            }
            if (tag.name == "construction" && !tag.selfClosing) {
                inConstruction = true;
                continue;
            }
            if (!inConstruction) continue;

            if (tag.name == "element") {
                curElem = {};
                curElem.type = tag.attr("type");
                curElem.label = tag.attr("label");
                if (tag.selfClosing) {
                    doc.elements.push_back(std::move(curElem));
                    curElem = {};
                } else {
                    inElement = true;
                }
                continue;
            }
            if (inElement) {
                if (tag.name == "value") {
                    double v = 0.0;
                    if (parseDoubleOpt(tag.attr("val"), v)) {
                        curElem.hasValue = true;
                        curElem.value = v;
                    }
                } else if (tag.name == "coords") {
                    double x = 0.0, y = 0.0, z = 0.0;
                    if (parseDoubleOpt(tag.attr("x"), x) && parseDoubleOpt(tag.attr("y"), y)) {
                        curElem.hasCoords = true;
                        curElem.x = x;
                        curElem.y = y;
                        (void)parseDoubleOpt(tag.attr("z"), z);
                        curElem.z = z;
                    }
                } else if (tag.name == "slider") {
                    curElem.isSlider = parseSliderNumber(tag.attr("min"), curElem.sliderMin) &&
                                       parseSliderNumber(tag.attr("max"), curElem.sliderMax) &&
                                       curElem.sliderMin <= curElem.sliderMax;
                    double step = 0.0;
                    if (parseSliderNumber(tag.attr("increment"), step) && step > 0.0)
                        curElem.sliderStep = step;
                }
                continue;
            }

            if (tag.name == "expression") {
                GgbExpression ex;
                ex.label = tag.attr("label");
                ex.exp = tag.attr("exp");
                if (!ex.label.empty() || !ex.exp.empty()) doc.expressions.push_back(std::move(ex));
                continue;
            }
            if (tag.name == "command") {
                curCmd = {};
                curCmd.name = tag.attr("name");
                if (tag.selfClosing) {
                    doc.commands.push_back(std::move(curCmd));
                    curCmd = {};
                } else {
                    inCommand = true;
                }
                continue;
            }
            if (inCommand) {
                if (tag.name == "input") {
                    std::ostringstream oss;
                    for (const auto& [k, v] : tag.attrs) {
                        if (!oss.str().empty()) oss << ", ";
                        oss << v;
                    }
                    curCmd.inputSummary = oss.str();
                } else if (tag.name == "output") {
                    std::ostringstream oss;
                    for (const auto& [k, v] : tag.attrs) {
                        if (!oss.str().empty()) oss << ", ";
                        oss << v;
                    }
                    curCmd.outputSummary = oss.str();
                }
            }
        }
    } catch (const std::exception& ex) {
        doc.error = std::string("Error parseando geogebra.xml: ") + ex.what();
        return doc;
    }

    if (zip.has("geogebra_thumbnail.png")) {
        const auto pngExp = zip.readEntry("geogebra_thumbnail.png");
        if (pngExp && pngExp->size() >= 24) {
            static constexpr std::uint8_t kPngSig[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
            bool sigOk = true;
            for (int i = 0; i < 8; ++i) if ((*pngExp)[static_cast<std::size_t>(i)] != kPngSig[i]) sigOk = false;
            if (sigOk) {
                doc.hasThumbnail = true;
                doc.thumbnailWidth = readBe32(pngExp->data() + 16);
                doc.thumbnailHeight = readBe32(pngExp->data() + 20);
                doc.thumbnailPng = *pngExp;
            }
        }
    }

    doc.ok = true;
    return doc;
}

GgbDocument parseGgbFile(const std::filesystem::path& path) {
    GgbDocument doc;
    auto u8 = path.u8string();
    doc.sourcePath.assign(reinterpret_cast<const char*>(u8.data()), u8.size());
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f) {
        doc.error = "No se pudo abrir archivo .ggb: " + doc.sourcePath;
        return doc;
    }
    const auto sz = f.tellg();
    if (sz <= 0 || sz > (64LL << 20)) {
        doc.error = "Tamano invalido de archivo .ggb";
        return doc;
    }
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(sz));
    f.seekg(0);
    f.read(reinterpret_cast<char*>(bytes.data()), sz);
    return parseGgbBytes(bytes, doc.sourcePath);
}

GgbEvalResult evaluateGgbDocument(const GgbDocument& doc,
                                  const std::map<std::string, double>& sliderOverrides,
                                  double xMin,
                                  double xMax,
                                  int samples) {
    GgbEvalResult ev;
    if (!doc.ok || !std::isfinite(xMin) || !std::isfinite(xMax) || !std::isfinite(xMax - xMin)) return ev;

    // 1. Inicializar escalares desde elementos numéricos y aplicar overrides de deslizadores
    for (const auto& el : doc.elements) {
        if (el.hasValue && !el.label.empty()) ev.scalars[el.label] = el.value;
    }
    for (const auto& [k, v] : sliderOverrides) {
        const auto el = std::find_if(doc.elements.begin(), doc.elements.end(),
            [&](const GgbElement& e) { return e.label == k && e.isSlider; });
        if (el == doc.elements.end() || !std::isfinite(v) || v < el->sliderMin || v > el->sliderMax) {
            ev.warnings.push_back("Deslizador desconocido o fuera de rango: " + k);
            return ev;
        }
        ev.scalars[k] = v;
    }

    const int nPts = std::clamp(samples, 5, 401);
    std::map<std::string, std::string> fnBodies;

    // 2. Evaluar expresiones (tuplas 2D/3D, escalares y funciones f(x))
    for (const auto& ex : doc.expressions) {
        std::string raw = trimAscii(ex.exp);
        if (raw.empty()) continue;

        // Formato "g: y = rhs" o "f(x) = rhs"
        std::string fnLabel = ex.label;
        std::string rhs;
        bool isFn = false;
        if (auto eq = raw.find('='); eq != std::string::npos) {
            const std::string lhs = trimAscii(raw.substr(0, eq));
            rhs = trimAscii(raw.substr(eq + 1));
            if (lhs.find("(x)") != std::string::npos) {
                isFn = true;
                if (fnLabel.empty()) fnLabel = trimAscii(lhs.substr(0, lhs.find('(')));
            } else if (lhs == "y" || lhs.ends_with(": y") || lhs.ends_with(":y")) {
                isFn = true;
                if (fnLabel.empty()) {
                    auto col = lhs.find(':');
                    fnLabel = (col != std::string::npos) ? trimAscii(lhs.substr(0, col)) : "y";
                }
            }
        }
        if (isFn && !rhs.empty()) {
            fnBodies[fnLabel] = rhs;
            GgbEvalCurve curve;
            curve.label = fnLabel;
            curve.expression = rhs;
            for (int i = 0; i < nPts; ++i) {
                const double x = xMin + (xMax - xMin) * static_cast<double>(i) / static_cast<double>(nPts - 1);
                auto vars = ev.scalars;
                vars["x"] = x;
                double y = 0.0;
                if (GgbMathExpr(rhs, vars, &fnBodies).eval(y)) {
                    curve.xs.push_back(x);
                    curve.ys.push_back(y);
                }
            }
            if (!curve.xs.empty()) ev.curves.push_back(std::move(curve));
            continue;
        }

        // Tupla 2D/3D "(e1, e2)" o "(e1, e2, e3)"
        if (raw.size() >= 3 && raw.front() == '(' && raw.back() == ')') {
            auto parts = splitTopLevelCommas(std::string_view(raw).substr(1, raw.size() - 2));
            if (parts.size() == 2 || parts.size() == 3) {
                double cx = 0.0, cy = 0.0, cz = 0.0;
                bool ok2 = GgbMathExpr(parts[0], ev.scalars, &fnBodies).eval(cx) &&
                           GgbMathExpr(parts[1], ev.scalars, &fnBodies).eval(cy);
                bool ok3 = (parts.size() == 2) || GgbMathExpr(parts[2], ev.scalars, &fnBodies).eval(cz);
                if (ok2 && ok3) {
                    ev.points.push_back({ex.label.empty() ? raw : ex.label, parts.size() == 3, cx, cy, cz});
                    continue;
                }
            }
        }

        // Expresión escalar dependiente (no sobrescribir deslizadores explícitamente sobreescritos)
        double sv = 0.0;
        const std::string scalarExpr = (!isFn && !rhs.empty()) ? rhs : raw;
        if (!ex.label.empty() && !sliderOverrides.contains(ex.label) &&
            GgbMathExpr(scalarExpr, ev.scalars, &fnBodies).eval(sv)) {
            ev.scalars[ex.label] = sv;
        }
    }

    // 3. Evaluar derivadas declaradas en comandos Derivative(fn)
    for (const auto& cmd : doc.commands) {
        if (cmd.name == "Derivative") {
            const std::string target = trimAscii(cmd.inputSummary);
            auto it = fnBodies.find(target);
            if (it != fnBodies.end()) {
                GgbEvalCurve deriv;
                deriv.label = cmd.outputSummary.empty() ? (target + "'") : trimAscii(cmd.outputSummary);
                deriv.expression = "d/dx(" + it->second + ")";
                const double h = 1e-5;
                for (int i = 0; i < nPts; ++i) {
                    const double x = xMin + (xMax - xMin) * static_cast<double>(i) / static_cast<double>(nPts - 1);
                    auto vP = ev.scalars; vP["x"] = x + h;
                    auto vM = ev.scalars; vM["x"] = x - h;
                    double yp = 0.0, ym = 0.0;
                    if (GgbMathExpr(it->second, vP, &fnBodies).eval(yp) && GgbMathExpr(it->second, vM, &fnBodies).eval(ym)) {
                        deriv.xs.push_back(x);
                        deriv.ys.push_back((yp - ym) / (2.0 * h));
                    }
                }
                if (!deriv.xs.empty()) ev.curves.push_back(std::move(deriv));
            }
        }
    }

    // 4. Recalcular Vector(P) y Vector(P,Q) a partir de los puntos del cuadro
    // actual; no reutilizar la instantánea de coordenadas anterior al deslizador.
    std::map<std::string, GgbEvalPoint> points;
    for (const auto& pt : ev.points) points[pt.label] = pt;
    for (const auto& el : doc.elements) {
        if (!el.hasCoords || el.label.empty() || points.contains(el.label)) continue;
        const bool is3d = el.type.find("3d") != std::string::npos;
        // Coordenadas homogéneas: z=1 de puntos 2D no es altura física.
        points.emplace(el.label, GgbEvalPoint{el.label, is3d, el.x, el.y, is3d ? el.z : 0.0});
    }
    for (const auto& cmd : doc.commands) {
        if (cmd.name != "Vector" || cmd.outputSummary.empty()) continue;
        const auto names = splitTopLevelCommas(cmd.inputSummary);
        if (names.empty() || names.size() > 2 || !points.contains(names.front()) || !points.contains(names.back())) continue;
        const auto& end = points.at(names.back());
        const auto start = names.size() == 2 ? points.at(names.front()) : GgbEvalPoint{};
        const auto& label = cmd.outputSummary;
        const GgbEvalPoint v{label, start.is3d || end.is3d, end.x - start.x, end.y - start.y, end.z - start.z};
        if (std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z)) points[label] = v;
    }
    // Sumas, diferencias y negaciones simples de puntos/vectores, también con
    // subíndices (z_{1}). No interpretar como código las operaciones restantes.
    for (const auto& ex : doc.expressions) {
        if (ex.label.empty() || !points.contains(ex.label)) continue;
        std::string body = trimAscii(ex.exp);
        if (body.size() >= 2 && body.front() == '(' && body.back() == ')')
            body = trimAscii(std::string_view(body).substr(1, body.size()-2));
        const auto op = body.find_first_of("+-");
        if (op == std::string::npos) continue;
        const auto lhs = trimAscii(body.substr(0, op));
        const auto rhs = trimAscii(body.substr(op + 1));
        if ((!lhs.empty() && !points.contains(lhs)) || !points.contains(rhs)) continue;
        const auto a = lhs.empty() ? GgbEvalPoint{} : points.at(lhs);
        const auto& b = points.at(rhs);
        const double sign = body[op] == '-' ? -1.0 : 1.0;
        const GgbEvalPoint v{ex.label, a.is3d || b.is3d, a.x + sign*b.x, a.y + sign*b.y, a.z + sign*b.z};
        if (std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z)) points[ex.label] = v;
    }
    // Agregar puntos/vectores no presentes en las tuplas, en orden del documento.
    for (const auto& el : doc.elements) {
        if (!el.hasCoords || el.label.empty()) continue;
        bool already = false;
        for (const auto& pt : ev.points) {
            if (pt.label == el.label) { already = true; break; }
        }
        if (!already) ev.points.push_back(points.at(el.label));
    }

    ev.ok = true;
    return ev;
}

std::string ggbDocumentToJson(const GgbDocument& doc) {
    std::ostringstream oss;
    oss << "{\"ok\":" << (doc.ok ? "true" : "false")
        << ",\"error\":\"" << jsonEscape(doc.error) << "\""
        << ",\"sourcePath\":\"" << jsonEscape(doc.sourcePath) << "\""
        << ",\"sha256\":\"" << jsonEscape(doc.sha256) << "\""
        << ",\"format\":\"" << jsonEscape(doc.format) << "\""
        << ",\"version\":\"" << jsonEscape(doc.version) << "\""
        << ",\"archiveEntryCount\":" << doc.archiveEntries.size()
        << ",\"hasJavascript\":" << (!doc.javascriptSource.empty() ? "true" : "false")
        << ",\"jsCallbackCount\":" << doc.jsCallbacks.size()
        << ",\"hasThumbnail\":" << (doc.hasThumbnail ? "true" : "false")
        << ",\"thumbnailWidth\":" << doc.thumbnailWidth
        << ",\"thumbnailHeight\":" << doc.thumbnailHeight
        << ",\"elementCount\":" << doc.elements.size()
        << ",\"expressionCount\":" << doc.expressions.size()
        << ",\"commandCount\":" << doc.commands.size()
        << ",\"elements\":[";
    for (std::size_t i = 0; i < doc.elements.size(); ++i) {
        if (i > 0) oss << ',';
        const auto& e = doc.elements[i];
        oss << "{\"type\":\"" << jsonEscape(e.type) << "\",\"label\":\"" << jsonEscape(e.label) << "\"";
        if (e.hasValue) oss << ",\"value\":" << std::setprecision(8) << e.value;
        if (e.hasCoords) oss << ",\"coords\":[" << e.x << ',' << e.y << ',' << e.z << ']';
        if (e.isSlider) oss << ",\"slider\":[" << e.sliderMin << ',' << e.sliderMax << ',' << e.sliderStep << ']';
        oss << '}';
    }
    oss << "],\"expressions\":[";
    for (std::size_t i = 0; i < doc.expressions.size(); ++i) {
        if (i > 0) oss << ',';
        oss << "{\"label\":\"" << jsonEscape(doc.expressions[i].label)
            << "\",\"exp\":\"" << jsonEscape(doc.expressions[i].exp) << "\"}";
    }
    oss << "],\"commands\":[";
    for (std::size_t i = 0; i < doc.commands.size(); ++i) {
        if (i > 0) oss << ',';
        oss << "{\"name\":\"" << jsonEscape(doc.commands[i].name)
            << "\",\"input\":\"" << jsonEscape(doc.commands[i].inputSummary)
            << "\",\"output\":\"" << jsonEscape(doc.commands[i].outputSummary) << "\"}";
    }
    oss << "]}";
    return oss.str();
}

std::string ggbEvalResultToJson(const GgbEvalResult& ev) {
    std::ostringstream oss;
    oss << "{\"ok\":" << (ev.ok ? "true" : "false") << ",\"scalars\":{";
    bool first = true;
    for (const auto& [k, v] : ev.scalars) {
        if (!first) oss << ',';
        first = false;
        oss << "\"" << jsonEscape(k) << "\":" << std::setprecision(8) << v;
    }
    oss << "},\"warnings\":[";
    for (std::size_t i = 0; i < ev.warnings.size(); ++i) {
        if (i > 0) oss << ',';
        oss << '"' << jsonEscape(ev.warnings[i]) << '"';
    }
    oss << "],\"points\":[";
    for (std::size_t i = 0; i < ev.points.size(); ++i) {
        if (i > 0) oss << ',';
        const auto& p = ev.points[i];
        oss << "{\"label\":\"" << jsonEscape(p.label) << "\",\"is3d\":" << (p.is3d ? "true" : "false")
            << ",\"coords\":[" << std::setprecision(8) << p.x << ',' << p.y << ',' << p.z << "]}";
    }
    oss << "],\"curves\":[";
    for (std::size_t i = 0; i < ev.curves.size(); ++i) {
        if (i > 0) oss << ',';
        const auto& c = ev.curves[i];
        oss << "{\"label\":\"" << jsonEscape(c.label) << "\",\"expression\":\"" << jsonEscape(c.expression)
            << "\",\"sampleCount\":" << c.xs.size()
            << ",\"xSampleFirst\":" << (c.xs.empty() ? 0.0 : c.xs.front())
            << ",\"ySampleFirst\":" << (c.ys.empty() ? 0.0 : c.ys.front())
            << ",\"ySampleMid\":" << (c.ys.empty() ? 0.0 : c.ys[c.ys.size() / 2]) << "}";
    }
    oss << "]}";
    return oss.str();
}

} // namespace lab::importers
