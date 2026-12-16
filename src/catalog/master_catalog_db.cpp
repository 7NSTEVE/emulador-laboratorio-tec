#include "catalog/master_catalog_db.h"

#include "curriculum/json_text.h"
#include "curriculum/sha256.h"
#include "importers/universal_format_importers.h"
#include "physics/multidomain_engines.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <set>
#include <cmath>
#include <complex>
#include <fstream>
#include <iomanip>
#include <numbers>
#include <sstream>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace lab::catalog {
namespace {

std::string toLower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string toUpper(std::string s) {
    for (char& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return s;
}

bool readFileText(const std::filesystem::path& p, std::string& out) {
    std::ifstream ifs(p, std::ios::binary);
    if (!ifs) return false;
    std::ostringstream ss;
    ss << ifs.rdbuf();
    out = ss.str();
    return true;
}

// Minimal strict RFC 8259 JSON DOM reader (pure C++23 STL, zero external deps)
struct JVal {
    enum class Type { Null, Bool, Number, String, Array, Object } type = Type::Null;
    bool b = false;
    double n = 0.0;
    std::string s;
    std::vector<JVal> arr;
    std::map<std::string, JVal> obj;

    const JVal* get(const std::string& k) const {
        if (type != Type::Object) return nullptr;
        auto it = obj.find(k);
        return it == obj.end() ? nullptr : &it->second;
    }
    std::string str(const std::string& k, const std::string& def = {}) const {
        const auto* v = get(k);
        return (v && v->type == Type::String) ? v->s : def;
    }
    double num(const std::string& k, double def = 0.0) const {
        const auto* v = get(k);
        return (v && v->type == Type::Number) ? v->n : def;
    }
    std::vector<std::string> strArr(const std::string& k) const {
        std::vector<std::string> out;
        const auto* v = get(k);
        if (v && v->type == Type::Array) {
            for (const auto& item : v->arr) {
                if (item.type == Type::String) out.push_back(item.s);
            }
        }
        return out;
    }
};

class JParser {
public:
    explicit JParser(std::string_view src) : src_(src) {}
    bool parse(JVal& out) {
        skipWs();
        if (!parseVal(out, 0)) return false;
        skipWs();
        return pos_ == src_.size();
    }

private:
    std::string_view src_;
    std::size_t pos_ = 0;

    void skipWs() {
        while (pos_ < src_.size() && std::isspace(static_cast<unsigned char>(src_[pos_]))) ++pos_;
    }
    bool parseVal(JVal& v, int depth) {
        skipWs();
        if (depth > 32 || pos_ >= src_.size()) return false;
        const char c = src_[pos_];
        if (c == '{') return parseObj(v, depth + 1);
        if (c == '[') return parseArr(v, depth + 1);
        if (c == '"') { v.type = JVal::Type::String; return parseStr(v.s); }
        if (c == 't' && src_.substr(pos_, 4) == "true") { pos_ += 4; v.type = JVal::Type::Bool; v.b = true; return true; }
        if (c == 'f' && src_.substr(pos_, 5) == "false") { pos_ += 5; v.type = JVal::Type::Bool; v.b = false; return true; }
        if (c == 'n' && src_.substr(pos_, 4) == "null") { pos_ += 4; v.type = JVal::Type::Null; return true; }
        if (c == '-' || std::isdigit(static_cast<unsigned char>(c))) {
            std::size_t st = pos_;
            if (src_[pos_] == '-') ++pos_;
            auto digits = [&] {
                const auto start = pos_;
                while (pos_ < src_.size() && src_[pos_] >= '0' && src_[pos_] <= '9') ++pos_;
                return pos_ > start;
            };
            if (pos_ < src_.size() && src_[pos_] == '0') ++pos_;
            else if (!digits()) return false;
            if (pos_ < src_.size() && src_[pos_] == '.') {
                ++pos_;
                if (!digits()) return false;
            }
            if (pos_ < src_.size() && (src_[pos_] == 'e' || src_[pos_] == 'E')) {
                ++pos_;
                if (pos_ < src_.size() && (src_[pos_] == '+' || src_[pos_] == '-')) ++pos_;
                if (!digits()) return false;
            }
            v.type = JVal::Type::Number;
            const char* end = src_.data() + pos_;
            const auto parsed = std::from_chars(src_.data() + st, end, v.n);
            return parsed.ec == std::errc{} && parsed.ptr == end && std::isfinite(v.n);
        }
        return false;
    }
    bool parseStr(std::string& out) {
        if (pos_ >= src_.size() || src_[pos_] != '"') return false;
        ++pos_;
        out.clear();
        while (pos_ < src_.size()) {
            char c = src_[pos_++];
            if (c == '"') return true;
            if (c == '\\') {
                if (pos_ >= src_.size()) return false;
                char e = src_[pos_++];
                if (e == 'n') out.push_back('\n');
                else if (e == 'r') out.push_back('\r');
                else if (e == 't') out.push_back('\t');
                else if (e == 'b') out.push_back('\b');
                else if (e == 'f') out.push_back('\f');
                else if (e == '"' || e == '\\' || e == '/') out.push_back(e);
                else if (e == 'u') {
                    auto unit = [&]() -> int {
                        if (pos_ + 4 > src_.size()) return -1;
                        unsigned code = 0;
                        const char* end = src_.data() + pos_ + 4;
                        const auto result = std::from_chars(src_.data() + pos_, end, code, 16);
                        pos_ += 4;
                        return result.ec == std::errc{} && result.ptr == end ? static_cast<int>(code) : -1;
                    };
                    int cp = unit();
                    if (cp < 0 || (cp >= 0xdc00 && cp <= 0xdfff)) return false;
                    if (cp >= 0xd800 && cp <= 0xdbff) {
                        if (src_.substr(pos_, 2) != "\\u") return false;
                        pos_ += 2;
                        const int low = unit();
                        if (low < 0xdc00 || low > 0xdfff) return false;
                        cp = 0x10000 + 1024 * (cp - 0xd800) + low - 0xdc00;
                    }
                    if (cp <= 0x7f) out.push_back(static_cast<char>(cp));
                    else {
                        const int tail = cp <= 0x7ff ? 1 : cp <= 0xffff ? 2 : 3;
                        const int lead = tail == 1 ? 0xc0 : tail == 2 ? 0xe0 : 0xf0;
                        out.push_back(static_cast<char>(lead | (cp >> (6 * tail))));
                        for (int n = tail - 1; n >= 0; --n)
                            out.push_back(static_cast<char>(0x80 | ((cp >> (6 * n)) & 63)));
                    }
                } else return false;
            } else {
                if (static_cast<unsigned char>(c) < 32) return false;
                out.push_back(c);
            }
        }
        return false;
    }
    bool parseArr(JVal& v, int depth) {
        v.type = JVal::Type::Array;
        ++pos_;
        skipWs();
        if (pos_ < src_.size() && src_[pos_] == ']') { ++pos_; return true; }
        while (pos_ < src_.size()) {
            JVal elem;
            if (!parseVal(elem, depth)) return false;
            v.arr.push_back(std::move(elem));
            skipWs();
            if (pos_ < src_.size() && src_[pos_] == ',') { ++pos_; continue; }
            if (pos_ < src_.size() && src_[pos_] == ']') { ++pos_; return true; }
            return false;
        }
        return false;
    }
    bool parseObj(JVal& v, int depth) {
        v.type = JVal::Type::Object;
        ++pos_;
        skipWs();
        if (pos_ < src_.size() && src_[pos_] == '}') { ++pos_; return true; }
        while (pos_ < src_.size()) {
            skipWs();
            std::string key;
            if (!parseStr(key)) return false;
            skipWs();
            if (pos_ >= src_.size() || src_[pos_] != ':') return false;
            ++pos_;
            JVal val;
            if (!parseVal(val, depth)) return false;
            if (!v.obj.emplace(std::move(key), std::move(val)).second) return false;
            skipWs();
            if (pos_ < src_.size() && src_[pos_] == ',') { ++pos_; continue; }
            if (pos_ < src_.size() && src_[pos_] == '}') { ++pos_; return true; }
            return false;
        }
        return false;
    }
};

std::string colorBandName(int digit) {
    static const char* kColors[10] = {
        "Negro", "Cafe", "Rojo", "Naranja", "Amarillo",
        "Verde", "Azul", "Violeta", "Gris", "Blanco"
    };
    if (digit >= 0 && digit <= 9) return kColors[digit];
    if (digit == -1) return "Dorado";
    if (digit == -2) return "Plateado";
    if (digit == -3) return "Rosa";
    return {};
}

std::string tolBandName(double tolPct) {
    // IEC 60062:2016 + AMD1:2019, table 1. Never round a tolerance
    // to another marking. 20% is represented by absence of a band (§3.3.1).
    if (tolPct == 0.01) return "Gris(0.01%)";
    if (tolPct == 0.02) return "Amarillo(0.02%)";
    if (tolPct == 0.05) return "Naranja(0.05%)";
    if (tolPct == 0.1) return "Violeta(0.1%)";
    if (tolPct == 0.25) return "Azul(0.25%)";
    if (tolPct == 0.5) return "Verde(0.5%)";
    if (tolPct == 1.0) return "Cafe(1%)";
    if (tolPct == 2.0) return "Rojo(2%)";
    if (tolPct == 5.0) return "Dorado(5%)";
    if (tolPct == 10.0) return "Plateado(10%)";
    return {};
}

} // namespace

std::optional<std::filesystem::path> MasterCatalogDb::discoverCatalogDir() {
    namespace fs = std::filesystem;
    std::error_code ec;
    std::vector<fs::path> candidates;
    fs::path executable;
#ifdef _WIN32
    std::wstring buffer(32768, L'\0');
    const DWORD n = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
    if (n && n < buffer.size()) executable = buffer.substr(0, n);
#elif defined(__linux__)
    executable = fs::read_symlink("/proc/self/exe", ec);
#endif
    if (!executable.empty()) {
        const auto bin = executable.parent_path();
        // A configured build tests its working sources. A portable app loads
        // its own verified payload even when launched from another folder.
        if (fs::is_regular_file(bin / "CMakeCache.txt", ec))
            candidates.push_back(bin.parent_path() / "data" / "catalog");
        candidates.push_back(bin / "data" / "catalog");
    }
    auto current = fs::current_path(ec);
    for (int i = 0; i != 3 && !current.empty(); ++i, current = current.parent_path())
        candidates.push_back(current / "data" / "catalog");
    for (const auto& c : candidates) {
        if (fs::is_regular_file(c / "master_catalog_v4.json", ec)) return c;
    }
    return std::nullopt;
}

bool MasterCatalogDb::load(const std::filesystem::path& catalogDir) {
    // Neither partial input nor stale JSON from a previous load may leak into a response.
    MasterCatalogDb candidate;
    if (!candidate.loadChecked(catalogDir)) {
        *this = MasterCatalogDb{};
        error_ = std::move(candidate.error_);
        return false;
    }
    *this = std::move(candidate);
    return true;
}

bool MasterCatalogDb::loadChecked(const std::filesystem::path& catalogDir) {

    std::filesystem::path base = catalogDir;
    if (base.empty()) {
        auto disc = discoverCatalogDir();
        if (!disc) {
            error_ = "No se encontro data/catalog/master_catalog_v4.json";
            return false;
        }
        base = *disc;
    }
    dir_ = base;

    std::string matJson;
    if (!readFileText(base / "master_catalog_v4.json", rawCatalogJson_) ||
        !readFileText(base / "materials_v4.json", matJson) ||
        !readFileText(base / "plan809_traceability_v4.json", rawPlan809Json_) ||
        !readFileText(base / "fault_taxonomy_v4.json", rawFaultsJson_)) {
        error_ = "Falta uno o mas archivos JSON en " + base.string();
        return false;
    }

    sha256_["master_catalog_v4.json"] = curriculum::Sha256::hashString(rawCatalogJson_);
    sha256_["materials_v4.json"] = curriculum::Sha256::hashString(matJson);
    sha256_["plan809_traceability_v4.json"] = curriculum::Sha256::hashString(rawPlan809Json_);
    sha256_["fault_taxonomy_v4.json"] = curriculum::Sha256::hashString(rawFaultsJson_);

    JVal jCat, jMat, jPlan, jFault;
    if (!JParser(rawCatalogJson_).parse(jCat) ||
        !JParser(matJson).parse(jMat) ||
        !JParser(rawPlan809Json_).parse(jPlan) ||
        !JParser(rawFaultsJson_).parse(jFault)) {
        error_ = "Error de sintaxis JSON en base de datos v4";
        return false;
    }

    auto reject = [&](const std::string& reason) {
        error_ = "Catalogo v4: " + reason;
        return false;
    };
    auto validVersion = [](const JVal& doc, const char* schema) {
        const auto version = doc.str("version");
        return doc.str("schema") == schema && version.starts_with("4.0.") && version.size() > 4 &&
               version.find_first_not_of("0123456789", 4) == std::string::npos &&
               !doc.str("updated").empty();
    };
    if (!validVersion(jCat, "tec.catalog-db/4.0") || !validVersion(jMat, "tec.materials-db/4.0") ||
        !validVersion(jPlan, "tec.plan809-traceability/4.0") ||
        !validVersion(jFault, "tec.fault-taxonomy/4.0") || jPlan.str("planReference").empty())
        return reject("esquema o procedencia incompatible");

    auto distinctStrings = [](const JVal& row, const char* key, bool allowEmpty = false) {
        const auto* values = row.get(key);
        if (!values || values->type != JVal::Type::Array || (!allowEmpty && values->arr.empty())) return false;
        std::set<std::string> seen;
        for (const auto& value : values->arr)
            if (value.type != JVal::Type::String || value.s.empty() || !seen.insert(value.s).second) return false;
        return true;
    };
    auto collectIds = [](const JVal& doc, const char* key, const char* id, std::set<std::string>& ids) {
        const auto* rows = doc.get(key);
        if (!rows || rows->type != JVal::Type::Array || rows->arr.empty()) return false;
        for (const auto& row : rows->arr) {
            const auto value = row.str(id);
            if (value.empty() || !ids.insert(value).second) return false;
        }
        return true;
    };
    std::set<std::string> entryIds, materialIds, courseIds, labIds, faultIds, toolIds, domains;
    if (!collectIds(jCat, "entries", "id", entryIds) || !collectIds(jMat, "materials", "id", materialIds) ||
        !collectIds(jPlan, "courses", "code", courseIds) || !collectIds(jPlan, "laboratories", "id", labIds) ||
        !collectIds(jPlan, "softwareReferences", "domain", domains) ||
        !collectIds(jFault, "faultModes", "id", faultIds) || !collectIds(jFault, "workbenchTools", "id", toolIds))
        return reject("tabla ausente o identificador duplicado");
    eSeries_ = jCat.strArr("eSeriesSupported");
    if (!distinctStrings(jCat, "eSeriesSupported") || eSeries_.size() != 7 ||
        !std::ranges::all_of(eSeries_, [](const auto& series) { return !eSeriesBaseValues(series).empty(); }))
        return reject("series IEC incompatibles");
    static constexpr const char* requiredLayers[] = {
        "visual3d", "materialDims", "package", "symbol", "footprint", "pinout", "electrical",
        "physicsModel", "thermalMech", "parasitics", "faults", "datasheet", "automatedTests"
    };
    const bool legacyFlags = jCat.str("version") == "4.0.0" || jCat.str("version") == "4.0.1";

    if (const auto* arr = jCat.get("entries"); arr && arr->type == JVal::Type::Array) {
        for (const auto& it : arr->arr) {
            CatalogEntrySummary e;
            e.id = it.str("id");
            e.name = it.str("name");
            e.family = it.str("family");
            e.category = it.str("category");
            e.manufacturers = it.strArr("manufacturers");
            e.labIds = it.strArr("labIds");
            e.plan809Courses = it.strArr("plan809Courses");
            e.package3d = it.str("package3d");
            e.footprintPcb = it.str("footprintPcb");
            e.schematicSymbol = it.str("schematicSymbol");
            e.pinout = it.strArr("pinout");
            e.faultModes = it.strArr("faultModes");
            e.datasheetRef = it.str("datasheetRef");
            e.implementationStatus = it.str("implementationStatus");
            if (e.name.empty() || e.family.empty() || e.category.empty() || e.datasheetRef.empty() ||
                !distinctStrings(it, "manufacturers") || !distinctStrings(it, "pinout") ||
                !distinctStrings(it, "labIds") || !distinctStrings(it, "plan809Courses") ||
                !distinctStrings(it, "faultModes", true) ||
                !std::ranges::all_of(e.faultModes, [&](const auto& f){ return faultIds.contains(f); }))
                return reject(e.id + ": datos o referencias incompletos");
            const auto* ly = it.get("layers");
            if (!ly || ly->type != JVal::Type::Object || ly->obj.size() != std::size(requiredLayers))
                return reject(e.id + ": se requieren 13 capas");
            e.totalLayersCount = static_cast<int>(ly->obj.size());
            for (const char* name : requiredLayers) {
                const auto* flag = ly->get(name);
                if (!flag || flag->type != JVal::Type::Bool)
                    return reject(e.id + ": capa no booleana o ausente: " + name);
                e.layers.emplace(name, flag->b);
                if (flag->b) ++e.verifiedLayersCount;
            }
            const auto* parity = it.get("referenceParityVerified");
            if (const auto* vrefs = it.get("verifiedReferences"); vrefs && vrefs->type == JVal::Type::Array) {
                for (const auto& r : vrefs->arr) {
                    if (r.type == JVal::Type::String && !r.s.empty()) e.verifiedReferences.push_back(r.s);
                }
            }
            e.referenceObservations = it.str("referenceObservations");
            // A manifest declaration or file existence is not a validated per-reference receipt.
            // Do not resolve untrusted paths or certify parity until the native reader supports receipts.
            if ((!legacyFlags && !parity) || (parity && (parity->type != JVal::Type::Bool || parity->b)))
                return reject(e.id + ": paridad comercial sin evidencia por referencia");
            e.referenceParityVerified = false;
            const bool pending = e.implementationStatus == "CATALOG_SPEC_PENDING_SOLVER";
            if ((!pending && e.implementationStatus != "SIMULATED_VERIFIED" &&
                 e.implementationStatus != "PARAMETRIC_MODEL") || e.layers.at("physicsModel") == pending)
                return reject(e.id + ": modelo y estado contradictorios");
            const auto* lm = it.get("limitations");
            if (!lm || lm->type != JVal::Type::Array ||
                (lm->arr.empty() && e.implementationStatus != "SIMULATED_VERIFIED"))
                return reject(e.id + ": faltan limites del modelo");
            for (const auto& l : lm->arr) {
                if (l.str("evidence").empty() || l.str("cause").empty() || l.str("impact").empty())
                    return reject(e.id + ": limitacion sin causa, impacto o evidencia");
                e.limitationSummaries.push_back(l.str("evidence"));
            }
            entries_.push_back(std::move(e));
        }
    }

    if (const auto* arr = jMat.get("materials"); arr && arr->type == JVal::Type::Array) {
        for (const auto& it : arr->arr) {
            MaterialSpec m;
            m.id = it.str("id");
            m.name = it.str("name");
            m.family = it.str("family");
            if (m.family.empty() || m.name.empty() || it.str("provenance").empty())
                return reject(m.id + ": procedencia de material ausente");
            const auto* units = jMat.get("units");
            for (const auto* field : {"resistivityOhmM", "tempCoeffPerK", "thermalConductivityWmK",
                                      "relativePermittivity", "relativePermeability", "dielectricStrengthVmm",
                                      "specificHeatJkgK", "ctePpmK", "meltingPointC", "densityKgM3"}) {
                const auto* value = it.get(field);
                if (!value || value->type != JVal::Type::Number || !units || units->str(field).empty())
                    return reject(m.id + ": propiedad o unidad ausente: " + field);
            }
            m.resistivityOhmM = it.num("resistivityOhmM");
            m.tempCoeffPerK = it.num("tempCoeffPerK");
            m.thermalConductivityWmK = it.num("thermalConductivityWmK");
            m.relativePermittivity = it.num("relativePermittivity");
            m.relativePermeability = it.num("relativePermeability");
            m.dielectricStrengthVmm = it.num("dielectricStrengthVmm");
            m.specificHeatJkgK = it.num("specificHeatJkgK");
            m.ctePpmK = it.num("ctePpmK");
            m.meltingPointC = it.num("meltingPointC");
            m.densityKgM3 = it.num("densityKgM3");
            if (m.resistivityOhmM <= 0 || m.thermalConductivityWmK <= 0 || m.relativePermittivity <= 0 ||
                m.relativePermeability <= 0 || m.dielectricStrengthVmm < 0 || m.specificHeatJkgK <= 0 ||
                m.meltingPointC <= -273.15 || m.densityKgM3 <= 0)
                return reject(m.id + ": propiedades fuera de rango");
            m.provenance = it.str("provenance");
            if (const auto* tds = it.get("manufacturerTds"); tds && tds->type == JVal::Type::Object) {
                m.tdsDocumentId = tds->str("documentId");
                m.tdsSha256 = tds->str("sha256");
                m.hasManufacturerTds = !m.tdsDocumentId.empty() && !m.tdsSha256.empty();
            } else if (m.provenance.find("sha256=") != std::string::npos) {
                m.hasManufacturerTds = true;
            }
            materials_.push_back(std::move(m));
        }
    }

    if (const auto* arr = jPlan.get("laboratories"); arr && arr->type == JVal::Type::Array) {
        for (const auto& it : arr->arr) {
            LaboratorySummary l;
            l.id = it.str("id");
            l.name = it.str("name");
            l.domain = it.str("domain");
            l.engineStatus = it.str("engineStatus");
            l.courses = it.strArr("courses");
            l.engines = it.strArr("engines");
            if (l.name.empty() || l.domain.empty() || !distinctStrings(it, "courses") ||
                !distinctStrings(it, "engines")) return reject(l.id + ": laboratorio incompleto");
            labs_.push_back(std::move(l));
        }
    }
    if (const auto* arr = jPlan.get("courses"); arr && arr->type == JVal::Type::Array) {
        for (const auto& it : arr->arr) {
            Plan809CourseSummary c;
            c.code = it.str("code");
            c.name = it.str("name");
            c.labs = it.strArr("labs");
            c.families = it.strArr("families");
            c.verifiedTests = it.strArr("verifiedTests");
            if (c.name.empty() || !distinctStrings(it, "labs") || !distinctStrings(it, "families") ||
                !distinctStrings(it, "verifiedTests")) return reject(c.code + ": curso incompleto");
            courses_.push_back(std::move(c));
        }
    }
    if (const auto* sr = jPlan.get("softwareReferences"); sr && sr->type == JVal::Type::Array) {
        softwareRefCount_ = static_cast<int>(sr->arr.size());
    }
    if (const auto* fm = jFault.get("faultModes"); fm && fm->type == JVal::Type::Array) {
        faultModeCount_ = static_cast<int>(fm->arr.size());
    }
    if (const auto* wt = jFault.get("workbenchTools"); wt && wt->type == JVal::Type::Array) {
        workbenchToolCount_ = static_cast<int>(wt->arr.size());
    }

    using CourseLab = std::pair<std::string, std::string>;
    std::set<CourseLab> fromLabs, fromCourses, represented;
    for (const auto& lab : labs_) for (const auto& code : lab.courses) fromLabs.emplace(code, lab.id);
    for (const auto& course : courses_) for (const auto& id : course.labs) fromCourses.emplace(course.code, id);
    if (fromLabs != fromCourses) return reject("enlace curso-laboratorio no reciproco");
    for (const auto& e : entries_) {
        std::set<std::string> foundCodes, foundLabs;
        for (const auto& code : e.plan809Courses) for (const auto& id : e.labIds) {
            if (!fromCourses.contains({code, id})) continue;
            foundCodes.insert(code);
            foundLabs.insert(id);
            represented.emplace(code, id);
        }
        if (foundCodes.size() != e.plan809Courses.size() || foundLabs.size() != e.labIds.size())
            return reject(e.id + ": referencia sin pareja curso-laboratorio");
    }
    if (represented != fromCourses) return reject("pareja curso-laboratorio sin ficha");
    loaded_ = true;
    return true;
}

std::vector<CatalogEntrySummary> MasterCatalogDb::search(const std::string& query,
                                                         const std::string& labId,
                                                         const std::string& courseCode,
                                                         const std::string& status) const {
    const std::string qLow = toLower(query);
    const std::string cUp = toUpper(courseCode);
    const bool filterLab = !labId.empty() && labId != "ALL";
    const bool filterCourse = !cUp.empty() && cUp != "ALL";
    if (filterLab && filterCourse) {
        // An entry can serve several courses and labs. Their Cartesian product
        // is not the curriculum: require the pair in both Plan 809 indexes.
        const auto course = std::ranges::find(courses_, cUp, &Plan809CourseSummary::code);
        const auto lab = std::ranges::find(labs_, labId, &LaboratorySummary::id);
        if (course == courses_.end() || lab == labs_.end() ||
            std::ranges::find(course->labs, labId) == course->labs.end() ||
            std::ranges::find(lab->courses, cUp) == lab->courses.end()) return {};
    }
    std::vector<CatalogEntrySummary> out;
    for (const auto& e : entries_) {
        if (filterLab) {
            if (std::find(e.labIds.begin(), e.labIds.end(), labId) == e.labIds.end()) continue;
        }
        if (filterCourse) {
            if (std::find(e.plan809Courses.begin(), e.plan809Courses.end(), cUp) == e.plan809Courses.end()) continue;
        }
        if (!status.empty() && status != "ALL" && e.implementationStatus != status) continue;
        if (!qLow.empty()) {
            std::string hay = toLower(e.id + " " + e.name + " " + e.family + " " + e.category + " " + e.datasheetRef);
            for (const auto& id : e.labIds) hay += " " + toLower(id);
            for (const auto& code : e.plan809Courses) hay += " " + toLower(code);
            if (hay.find(qLow) == std::string::npos) continue;
        }
        out.push_back(e);
    }
    return out;
}

std::optional<MaterialSpec> MasterCatalogDb::findMaterial(const std::string& id) const {
    for (const auto& m : materials_) {
        if (m.id == id) return m;
    }
    return std::nullopt;
}

std::string MasterCatalogDb::summaryToJson() const {
    using namespace curriculum::detail;
    int simVerified = 0, paramModel = 0, pendingSolver = 0;
    for (const auto& e : entries_) {
        if (e.implementationStatus == "SIMULATED_VERIFIED") ++simVerified;
        else if (e.implementationStatus == "PARAMETRIC_MODEL") ++paramModel;
        else ++pendingSolver;
    }
    int refParityCount = 0;
    int verifiedRefsTotal = 0;
    for (const auto& e : entries_) {
        if (e.referenceParityVerified) {
            ++refParityCount;
            verifiedRefsTotal += static_cast<int>(e.verifiedReferences.size());
        }
    }
    int matsTdsCount = 0;
    for (const auto& m : materials_) {
        if (m.hasManufacturerTds) ++matsTdsCount;
    }
    std::ostringstream os;
    os << "{\"schema\":\"tec.catalog-summary/4.0\",\"ok\":" << boolean(loaded_)
       << ",\"error\":" << q(error_)
       << ",\"entryCount\":" << entries_.size()
       << ",\"simulatedVerifiedCount\":" << simVerified
       << ",\"parametricModelCount\":" << paramModel
       << ",\"pendingSolverCount\":" << pendingSolver
       << ",\"materialCount\":" << materials_.size()
       << ",\"materialsWithTdsCount\":" << matsTdsCount
       << ",\"referenceParityVerifiedCount\":" << refParityCount
       << ",\"verifiedReferencesCount\":" << verifiedRefsTotal
       << ",\"laboratoryCount\":" << labs_.size()
       << ",\"plan809CourseCount\":" << courses_.size()
       << ",\"faultModeCount\":" << faultModeCount_
       << ",\"workbenchToolCount\":" << workbenchToolCount_
       << ",\"softwareReferenceDomains\":" << softwareRefCount_
       << ",\"eSeries\":" << array(eSeries_, q)
       << ",\"fileSha256\":{";
    bool first = true;
    for (const auto& [k, v] : sha256_) {
        if (!first) os << ',';
        first = false;
        os << q(k) << ':' << q(v);
    }
    os << "}}";
    return os.str();
}

std::string MasterCatalogDb::searchToJson(const std::string& query,
                                          const std::string& labId,
                                          const std::string& courseCode,
                                          const std::string& status) const {
    using namespace curriculum::detail;
    const auto hits = search(query, labId, courseCode, status);
    std::ostringstream os;
    os << "{\"schema\":\"tec.catalog-search/4.0\",\"ok\":" << boolean(loaded_)
       << ",\"matchCount\":" << hits.size() << ",\"entries\":[";
    for (std::size_t i = 0; i < hits.size(); ++i) {
        if (i > 0) os << ',';
        const auto& e = hits[i];
        os << "{\"id\":" << q(e.id)
           << ",\"name\":" << q(e.name)
           << ",\"family\":" << q(e.family)
           << ",\"category\":" << q(e.category)
           << ",\"package3d\":" << q(e.package3d)
           << ",\"footprintPcb\":" << q(e.footprintPcb)
           << ",\"schematicSymbol\":" << q(e.schematicSymbol)
           << ",\"pinout\":" << array(e.pinout, q)
           << ",\"labIds\":" << array(e.labIds, q)
           << ",\"plan809Courses\":" << array(e.plan809Courses, q)
           << ",\"faultModes\":" << array(e.faultModes, q)
           << ",\"datasheetRef\":" << q(e.datasheetRef)
           << ",\"implementationStatus\":" << q(e.implementationStatus)
           << ",\"referenceParityVerified\":" << boolean(e.referenceParityVerified)
           << ",\"verifiedReferences\":" << (e.referenceParityVerified ? array(e.verifiedReferences, q) : "[]")
           << ",\"declaredReferences\":" << array(e.verifiedReferences, q)
           << ",\"layers\":{";
        bool firstLayer = true;
        for (const auto& [name, flag] : e.layers) {
            if (!firstLayer) os << ',';
            firstLayer = false;
            os << q(name) << ':' << boolean(flag);
        }
        os << "},\"declaredLayers\":" << e.verifiedLayersCount
           << ",\"verifiedLayers\":" << e.verifiedLayersCount
           << ",\"totalLayers\":" << e.totalLayersCount
           << ",\"limitations\":" << array(e.limitationSummaries, q) << "}";
    }
    os << "]}";
    return os.str();
}

std::string MasterCatalogDb::plan809ToJson() const {
    return rawPlan809Json_.empty() ? "{\"ok\":false,\"error\":\"No cargado\"}" : rawPlan809Json_;
}

// ============================================================================
// IEC 60063 E-Series Parametric Passive Synthesizer (E3..E192)
// ============================================================================

std::vector<double> eSeriesBaseValues(const std::string& seriesName) {
    const std::string s = toUpper(seriesName);
    if (s == "E3") return {1.0, 2.2, 4.7};
    if (s == "E6") return {1.0, 1.5, 2.2, 3.3, 4.7, 6.8};
    if (s == "E12") return {1.0, 1.2, 1.5, 1.8, 2.2, 2.7, 3.3, 3.9, 4.7, 5.6, 6.8, 8.2};
    if (s == "E24") {
        return {1.0, 1.1, 1.2, 1.3, 1.5, 1.6, 1.8, 2.0, 2.2, 2.4, 2.7, 3.0,
                3.3, 3.6, 3.9, 4.3, 4.7, 5.1, 5.6, 6.2, 6.8, 7.5, 8.2, 9.1};
    }
    int n = 24;
    if (s == "E48") n = 48;
    else if (s == "E96") n = 96;
    else if (s == "E192") n = 192;
    else return {};

    // IEC 60063 exact 3-significant-digit rounded Renard geometric series
    std::vector<double> vals;
    vals.reserve(static_cast<std::size_t>(n));
    for (int i = 0; i < n; ++i) {
        const double raw = std::pow(10.0, static_cast<double>(i) / static_cast<double>(n));
        // IEC 60063 table exception to logarithmic rounding (Vishay 28372).
        vals.push_back(n == 192 && i == 185 ? 9.20 : std::round(raw * 100.0) / 100.0);
    }
    return vals;
}

ResistorProfile resistorProfile(double watts) {
    if (watts <= .125) return {320., 155., .8e-9, .15e-12};
    if (watts <= .25) return {180., 155., 2.5e-9, .4e-12};
    if (watts <= 1.) return {95., 175., 6e-9, .6e-12};
    if (watts <= 5.) return {42., 250., 25e-9, 1.e-12};
    return {22., 275., 45e-9, 1.4e-12};
}

PassiveSynthResult synthesizePassive(const PassiveSynthRequest& req) {
    PassiveSynthResult r;
    r.kind = toUpper(req.kind);
    r.eSeries = toUpper(req.eSeries);
    r.requestedValue = req.requestedValue;
    r.tolerancePct = req.tolerancePct;
    r.ratedPowerW = req.ratedPowerW;
    r.appliedVoltageV = req.appliedVoltageV;

    if (r.kind != "R" && r.kind != "C" && r.kind != "L") {
        r.error = "Tipo pasivo invalido (use R, C o L)";
        return r;
    }
    if (!std::isfinite(req.requestedValue) || req.requestedValue < 1e-18 || req.requestedValue > 1e15 ||
        !(r.tolerancePct >= .01 && r.tolerancePct <= 20.) ||
        !(r.ratedPowerW >= .001 && r.ratedPowerW <= 1000.) ||
        !std::isfinite(req.appliedVoltageV) || !std::isfinite(req.ambientTempC) || req.ambientTempC < -273.15) {
        r.error = "Fuera del dominio: nominal 1e-18..1e15, tolerancia 0.01..20%, potencia 0.001..1000 W, temperatura o tension";
        return r;
    }

    const auto bases = eSeriesBaseValues(r.eSeries);
    if (bases.empty()) {
        r.error = "Serie desconocida: se admite E3, E6, E12, E24, E48, E96 o E192";
        return r;
    }
    const int dec = static_cast<int>(std::floor(std::log10(req.requestedValue)));
    double bestVal = req.requestedValue;
    double bestRel = 1e9;
    // Retain the actual table index and decade. Computing log10 of the
    // rounded SI value can lose a decade at the lower edge of a series.
    int exp10 = dec, sig3 = 0;
    std::size_t baseIndex = 0;
    for (int d = dec - 1; d <= dec + 1; ++d) {
        const double scale = std::pow(10.0, static_cast<double>(d));
        for (std::size_t i = 0; i < bases.size(); ++i) {
            const double cand = bases[i] * scale;
            const double rel = std::abs(cand - req.requestedValue) / req.requestedValue;
            if (rel < bestRel) {
                bestRel = rel;
                bestVal = cand;
                exp10 = d;
                sig3 = static_cast<int>(std::lround(bases[i] * 100.0));
                baseIndex = i;
            }
        }
    }
    r.snappedValue = bestVal;
    r.snapErrorPct = bestRel * 100.0;
    r.minBound = bestVal * (1.0 - r.tolerancePct / 100.0);
    r.maxBound = bestVal * (1.0 + r.tolerancePct / 100.0);

    // Decode-equivalent fixed-width marks only. Two or three significant
    // digits and a multiplier, or R as the decimal separator (e.g. 4R70).
    // A precision/scale not expressible at this width must not be rounded.
    const auto marking = [sig3](int decade, int digits) -> std::string {
        if (digits == 2 && sig3 % 10 != 0) return {};
        const int multiplier = decade - (digits - 1);
        if (multiplier > 9 || decade < -digits) return {};
        if (multiplier >= 0)
            return std::to_string(digits == 3 ? sig3 : sig3 / 10) + std::to_string(multiplier);
        std::string value = std::to_string(sig3);
        if (decade < -1) value.insert(0, static_cast<std::size_t>(-decade - 1), '0');
        if (value.find_first_not_of('0', static_cast<std::size_t>(digits)) != std::string::npos) return {};
        value.resize(static_cast<std::size_t>(digits));
        value.insert(static_cast<std::size_t>(std::max(0, decade + 1)), 1, 'R');
        return value;
    };

    if (r.kind == "R") {
        const auto profile = resistorProfile(r.ratedPowerW);
        r.rThetaJA_KW = profile.thetaKW;
        r.tMaxC = profile.limitC;
        r.eslH = profile.eslH;
        r.cpF = profile.cpF;

        r.tcrPpmK = (r.tolerancePct <= 1.0) ? 50.0 : 200.0;

        // IEC 60062 colour code and independent SMD 3/4-digit marking.
        if (r.eSeries == "E96") {
            // EIA-96: base index in the decade (01..96), then the multiplier
            // for the three-digit significand. Bourns CR-A marking table.
            const int mult = exp10 - 2;
            if (mult >= -3 && mult <= 7) {
                const auto code = baseIndex + 1;
                r.eia96Code = (code < 10 ? "0" : "") + std::to_string(code) + "ZYXABCDEFGH"[mult+3];
            }
        }
        const bool preferThree = r.tolerancePct <= 2.0 || bases.size() >= 48;
        const auto tol = tolBandName(r.tolerancePct);
        // Try the other precision only if it preserves the value exactly.
        // An empty result means no such marking, not a zero multiplier.
        for (const bool three : {preferThree, !preferThree}) {
            if (!three && sig3 % 10 != 0) continue;
            const int mult = exp10 - (three ? 2 : 1);
            if (r.smdCode.empty()) r.smdCode = marking(exp10, three ? 3 : 2);
            const auto multiplier = colorBandName(mult);
            if (!r.colorCode.empty() || multiplier.empty()) continue;
            if (r.tolerancePct == 20.0 ? three : tol.empty()) continue;
            r.colorCode = colorBandName(sig3 / 100) + "-" + colorBandName((sig3 / 10) % 10);
            if (three) r.colorCode += "-" + colorBandName(sig3 % 10);
            r.colorCode += "-" + multiplier;
            if (!tol.empty()) r.colorCode += "-" + tol;
        }

        // Thermal stress evaluation
        r.dissipatedPowerW = (req.appliedVoltageV * req.appliedVoltageV) / bestVal;
        r.powerRatioPct = (r.dissipatedPowerW / r.ratedPowerW) * 100.0;
        r.steadyTempC = req.ambientTempC + r.dissipatedPowerW * r.rThetaJA_KW;
        r.hotValue = bestVal * (1.0 + (r.tcrPpmK * 1e-6) * (r.steadyTempC - 25.0));
        if (!std::isfinite(r.dissipatedPowerW) || !std::isfinite(r.powerRatioPct) ||
            !std::isfinite(r.steadyTempC) || !std::isfinite(r.hotValue)) {
            r.error = "Estres termico de resistencia fuera del dominio numerico";
            return r;
        }
        r.overheated = (r.powerRatioPct > 100.0) || (r.steadyTempC > r.tMaxC * 0.85);
        r.failedOpen = (r.powerRatioPct > 125.0) || (r.steadyTempC > r.tMaxC);
    } else if (r.kind == "C") {
        r.tMaxC = (bestVal >= 1e-6) ? 105.0 : 125.0;
        r.esrOhms = (bestVal >= 1e-6) ? (0.04 + 0.15 / std::sqrt(bestVal * 1e6)) : 0.05;
        r.eslH = (bestVal >= 1e-6) ? 8e-9 : 1.2e-9;
        r.hotValue = bestVal;
        // IEC 60062 fixed length capacitance code: two significant figures,
        // pF as the base unit. Never turn e.g. 0.47 pF into 0 pF or
        // 1.21 nF into the code for 1.20 nF.
        r.smdCode = marking(exp10 + 12, 2);
    } else {
        r.tMaxC = 130.0;
        r.esrOhms = 0.05 + 0.15 * std::sqrt(bestVal * 1e3); // DCR
        r.cpF = 3.5e-12;
        r.hotValue = bestVal;
        r.smdCode = curriculum::detail::num(bestVal * 1e6) + "uH";
    }

    r.ok = true;
    return r;
}

std::string passiveSynthToJson(const PassiveSynthResult& r) {
    using namespace curriculum::detail;
    std::ostringstream os;
    os << "{\"schema\":\"tec.passive-synth/4.0\",\"ok\":" << boolean(r.ok)
       << ",\"error\":" << q(r.error)
       << ",\"kind\":" << q(r.kind)
       << ",\"eSeries\":" << q(r.eSeries)
       << ",\"requestedValue\":" << num(r.requestedValue)
       << ",\"snappedValue\":" << num(r.snappedValue)
       << ",\"snapErrorPct\":" << num(r.snapErrorPct)
       << ",\"minBound\":" << num(r.minBound)
       << ",\"maxBound\":" << num(r.maxBound)
       << ",\"tolerancePct\":" << num(r.tolerancePct)
       << ",\"ratedPowerW\":" << num(r.ratedPowerW)
       << ",\"rThetaJA_KW\":" << num(r.rThetaJA_KW)
       << ",\"tMaxC\":" << num(r.tMaxC)
       << ",\"tcrPpmK\":" << num(r.tcrPpmK)
       << ",\"esrOhms\":" << num(r.esrOhms)
       << ",\"eslH\":" << num(r.eslH)
       << ",\"cpF\":" << num(r.cpF)
       << ",\"colorCode\":" << q(r.colorCode)
       << ",\"smdCode\":" << q(r.smdCode)
       << ",\"eia96Code\":" << q(r.eia96Code)
       << ",\"appliedVoltageV\":" << num(r.appliedVoltageV)
       << ",\"dissipatedPowerW\":" << num(r.dissipatedPowerW)
       << ",\"powerRatioPct\":" << num(r.powerRatioPct)
       << ",\"steadyTempC\":" << num(r.steadyTempC)
       << ",\"hotValue\":" << num(r.hotValue)
       << ",\"overheated\":" << boolean(r.overheated)
       << ",\"failedOpen\":" << boolean(r.failedOpen) << "}";
    return os.str();
}

// ============================================================================
// Non-Ideal Conductor / PCB Trace / IPC-2221 / Microstrip Physics
// ============================================================================

TracePhysicsResult computeTraceAndWirePhysics(const MasterCatalogDb& db, const TracePhysicsRequest& req) {
    TracePhysicsResult out;
    const auto cond = db.findMaterial(req.conductorMaterialId);
    const auto subs = db.findMaterial(req.substrateMaterialId);
    if (!cond || !subs) {
        out.error = "Material conductor o sustrato no encontrado en materials_v4.json";
        return out;
    }
    const auto positive=[](double x){return std::isfinite(x) && x>0.;};
    if (!positive(req.lengthM) || !positive(req.widthMm) || !positive(req.thicknessUm) ||
        !positive(req.substrateHeightMm) || !positive(req.tempRiseC) || !positive(req.freqHz) ||
        !std::isfinite(req.tempC) || !std::isfinite(req.currentArms) || req.currentArms < 0. ||
        req.tempC < -273.15 || req.tempC >= cond->meltingPointC) {
        out.error = "Dimensiones, frecuencia, corriente RMS o temperatura no fisicas";
        return out;
    }
    constexpr double kMu0 = 4.0 * std::numbers::pi * 1e-7;
    constexpr double kC0 = 299792458.0;

    const double wM = req.widthMm * 1e-3;
    const double tM = req.thicknessUm * 1e-6;
    const double areaM2 = wM * tM;
    const double rhoT = cond->resistivityOhmM * (1.0 + cond->tempCoeffPerK * (req.tempC - 20.0));
    if (!positive(areaM2) || !positive(rhoT) || !positive(cond->thermalConductivityWmK) ||
        (cond->family != "conductors" && cond->family != "resistive") ||
        subs->family == "conductors" || subs->family == "resistive") {
        out.error = "Pista: material conductor, sustrato o resistividad no validos";
        return out;
    }
    out.dcResistanceOhms = rhoT * req.lengthM / areaM2;
    out.thermalResistanceKW = req.lengthM / (cond->thermalConductivityWmK * areaM2);

    const double f = req.freqHz;
    out.skinDepthM = std::sqrt(rhoT / (std::numbers::pi * f * kMu0 * std::max(1.0, cond->relativePermeability)));
    const double effThick = std::min(tM, 2.0 * out.skinDepthM);
    out.acResistanceOhms = rhoT * req.lengthM / (wM * effThick);
    out.dcLossW = req.currentArms * req.currentArms * out.dcResistanceOhms;
    out.acLossW = req.currentArms * req.currentArms * out.acResistanceOhms;

    // IPC-2221 external trace ampacity: I = 0.048 * dT^0.44 * A_mil2^0.725
    const double wMil = req.widthMm / 0.0254;
    const double tMil = (req.thicknessUm * 1e-3) / 0.0254;
    const double areaMil2 = wMil * tMil;
    // The empirical coefficient is for copper, not arbitrary resistive metals.
    if (cond->id == "mat_copper")
        out.ipc2221AmpacityA = 0.048 * std::pow(req.tempRiseC, 0.44) * std::pow(areaMil2, 0.725);

    // Hammerstad-Jensen microstrip effective permittivity & Z0
    const double u = req.widthMm / req.substrateHeightMm;
    const double er = std::max(1.0, subs->relativePermittivity);
    // Zero-thickness quasi-static fit, Hammerstad & Jensen (1980).
    const double u4 = u*u*u*u;
    const double a = 1. + std::log((u4+u*u/2704.)/(u4+.432))/49. +
                     std::log1p(std::pow(u/18.1,3.))/18.7;
    const double b = .564 * std::pow((er-.9)/(er+3.), .053);
    out.effectiveEr = .5*(er+1.) + .5*(er-1.)*std::pow(1.+10./u, -a*b);
    const double fU = 6. + (2.*std::numbers::pi-6.)*std::exp(-std::pow(30.666/u,.7528));
    out.microstripZ0Ohms = kMu0*kC0/(2.*std::numbers::pi*std::sqrt(out.effectiveEr)) *
                           std::log(fU/u + std::sqrt(1.+4./(u*u)));
    const double vp = kC0 / std::sqrt(out.effectiveEr);
    out.propagationDelayNs = (req.lengthM / vp) * 1e9;
    out.inductancePerMH = out.microstripZ0Ohms / vp;
    out.capacitancePerMF = 1.0 / (out.microstripZ0Ohms * vp);
    if (!positive(out.microstripZ0Ohms) || !positive(out.thermalResistanceKW) ||
        !positive(out.skinDepthM) || !positive(out.acResistanceOhms) ||
        !std::isfinite(out.acLossW) || !std::isfinite(out.propagationDelayNs) ||
        !std::isfinite(out.ipc2221AmpacityA)) {
        out.error = "Calculo de pista fuera del dominio numerico";
        return out;
    }
    out.ok = true;
    return out;
}

std::string tracePhysicsToJson(const TracePhysicsResult& r) {
    using namespace curriculum::detail;
    std::ostringstream os;
    os << "{\"schema\":\"tec.trace-physics/4.0\",\"ok\":" << boolean(r.ok)
       << ",\"error\":" << q(r.error)
       << ",\"dcResistanceOhms\":" << num(r.dcResistanceOhms)
       << ",\"skinDepthM\":" << num(r.skinDepthM)
       << ",\"acResistanceOhms\":" << num(r.acResistanceOhms)
       << ",\"ipc2221AmpacityA\":" << (r.ipc2221AmpacityA > 0. ? num(r.ipc2221AmpacityA) : "null")
       << ",\"thermalResistanceKW\":" << num(r.thermalResistanceKW)
       << ",\"thermalPath\":\"axial_conductor_only\""
       << ",\"dcLossW\":" << num(r.dcLossW)
       << ",\"acLossW\":" << num(r.acLossW)
       << ",\"microstripZ0Ohms\":" << num(r.microstripZ0Ohms)
       << ",\"effectiveEr\":" << num(r.effectiveEr)
       << ",\"propagationDelayNs\":" << num(r.propagationDelayNs)
       << ",\"inductancePerMH\":" << num(r.inductancePerMH)
       << ",\"capacitancePerMF\":" << num(r.capacitancePerMF) << "}";
    return os.str();
}

namespace {
// Internal impedance of a homogeneous cylindrical conductor, exp(+j omega t):
// Z/Rdc = z I0(z)/(2 I1(z)), z = (1+j) radius / skin depth. Using the
// ratio avoids overflow from the exponential common to both Bessel functions.
std::complex<double> roundWireImpedanceRatio(double x) {
    using C = std::complex<double>;
    if (x <= 64.0) {
        // NIST DLMF 10.33.1 continued fraction; z^2 = j 2 x^2.
        const C z2(0.0, 2.0 * x * x);
        C tail{};
        for (int n = 96; n >= 2; --n) tail = z2 / (2.0 * n + tail);
        return 1.0 + 0.5 * tail;
    }
    // DLMF 10.40.1 scaled large-argument series at arg(z) = pi/4.
    const C z(x, x);
    auto scaled = [z](double order) {
        C term = 1.0, sum = 1.0;
        for (int n = 1; n <= 8; ++n) {
            const double odd = 2.0 * n - 1.0;
            term *= (odd * odd - 4.0 * order * order) / (8.0 * n) / z;
            sum += term;
        }
        return sum;
    };
    return 0.5 * z * (scaled(0) / scaled(1));
}
} // namespace

RoundWireResult computeRoundWire(const MasterCatalogDb& db, const RoundWireRequest& req) {
    RoundWireResult out;
    const auto cond = db.findMaterial(req.conductorMaterialId);
    const auto positive = [](double x) { return std::isfinite(x) && x > 0.0; };
    if (!cond || (cond->family != "conductors" && cond->family != "resistive") ||
        !positive(req.lengthM) || !positive(req.diameterMm) ||
        !std::isfinite(req.tempC) || req.tempC < -273.15 || req.tempC >= cond->meltingPointC ||
        !std::isfinite(req.currentArms) || req.currentArms < 0.0 ||
        !std::isfinite(req.freqHz) || req.freqHz < 0.0) {
        out.error = "Cable: se requiere conductor solido, geometria positiva, temperatura, frecuencia y corriente validas";
        return out;
    }
    constexpr double pi = std::numbers::pi;
    const double rho = cond->resistivityOhmM * (1.0 + cond->tempCoeffPerK * (req.tempC - 20.0));
    const double mu = 4.0 * pi * 1e-7 * cond->relativePermeability;
    const double radius = req.diameterMm * 0.0005;
    const double area = pi * radius * radius;
    if (!positive(rho) || !positive(mu) || !positive(area) || !positive(cond->thermalConductivityWmK)) {
        out.error = "Cable: material o area fuera de rango";
        return out;
    }
    out.dcResistanceOhms = rho * req.lengthM / area;
    out.thermalResistanceKW = req.lengthM / (cond->thermalConductivityWmK * area);
    out.acResistanceOhms = out.dcResistanceOhms;
    out.internalInductanceH = mu * req.lengthM / (8.0 * pi);
    if (req.freqHz > 0.0) {
        out.skinDepthM = std::sqrt(rho / (pi * req.freqHz * mu));
        const double ratio = radius / out.skinDepthM;
        if (!positive(out.skinDepthM) || !positive(ratio)) {
            out.error = "Cable: profundidad pelicular fuera de rango";
            return out;
        }
        const auto z = out.dcResistanceOhms * roundWireImpedanceRatio(ratio);
        out.acResistanceOhms = z.real();
        out.internalReactanceOhms = z.imag();
        out.internalInductanceH = z.imag() / (2.0 * pi * req.freqHz);
    }
    out.dcLossW = req.currentArms * req.currentArms * out.dcResistanceOhms;
    out.acLossW = req.currentArms * req.currentArms * out.acResistanceOhms;
    out.voltageDropRmsV = req.currentArms * std::hypot(out.acResistanceOhms, out.internalReactanceOhms);
    out.ok = positive(out.dcResistanceOhms) && positive(out.acResistanceOhms) &&
             positive(out.thermalResistanceKW) && positive(out.internalInductanceH) &&
             std::isfinite(out.voltageDropRmsV) && std::isfinite(out.dcLossW) && std::isfinite(out.acLossW);
    if (!out.ok) out.error = "Cable: impedancia o potencia fuera de rango";
    return out;
}

std::string roundWireToJson(const RoundWireResult& r) {
    using namespace curriculum::detail;
    std::ostringstream os;
    os << "{\"schema\":\"tec.wire-physics/4.0\",\"ok\":" << boolean(r.ok)
       << ",\"error\":" << q(r.error)
       << ",\"scope\":\"single_solid_round_conductor_internal_impedance\""
       << ",\"dcResistanceOhms\":" << num(r.dcResistanceOhms)
       << ",\"acResistanceOhms\":" << num(r.acResistanceOhms)
       << ",\"internalReactanceOhms\":" << num(r.internalReactanceOhms)
       << ",\"internalInductanceH\":" << num(r.internalInductanceH)
       << ",\"skinDepthM\":" << (r.skinDepthM > 0.0 ? num(r.skinDepthM) : "null")
       << ",\"voltageDropRmsV\":" << num(r.voltageDropRmsV)
       << ",\"dcLossW\":" << num(r.dcLossW) << ",\"acLossW\":" << num(r.acLossW)
       << ",\"thermalPath\":\"axial_conductor_only\""
       << ",\"thermalResistanceKW\":" << num(r.thermalResistanceKW) << "}";
    return os.str();
}

// ============================================================================
// Each fixture excites one specific failure. V/I are DC unless measurement
// states RMS or back-EMF; a temperature is reported only where it is computed.
// These are isolated educational circuits, not edits to the user's open bench.
namespace {
struct Observation {
    bool ok = false;
    double voltage = 0., current = 0.;
    std::optional<double> temperature;
};

Observation measureFault(const std::string& id, const JVal& p, bool damaged, FaultSimulationResult& result) {
    using Kind = lab::Element::Kind;
    std::vector<lab::Element> circuit;
    auto add = [&](Kind kind, const char* name, const char* a, const char* b) -> lab::Element& {
        auto& e = circuit.emplace_back();
        e.kind=kind; e.id=name; e.a=a; e.b=b;
        return e;
    };
    auto resistor = [&](const char* name, const char* a, const char* b, double ohms) {
        add(Kind::Resistor,name,a,b).R=ohms;
    };
    auto dc = [&]() -> Observation {
        const auto sol = lab::solveDC(circuit);
        if (!sol.ok || !sol.converged || !sol.currents.contains("VIN")) return {};
        return {true,sol.V("out"),std::abs(sol.currents.at("VIN")),{}};
    };
    auto ac = [&](double hz, double rms) -> Observation {
        const auto sweep = lab::solveAC(circuit,"VIN","out",hz,2.*hz,4);
        if (!sweep.ok || sweep.points.empty()) return {};
        const auto& first=sweep.points.front();
        return {true,rms*std::abs(first.gain),rms/std::abs(first.inputImpedance),{}};
    };
    result.measurement = "dc_output_and_supply_current";
    if (id=="fault_motor_stalled") {
        lab::physics::DcMotorParams motor;
        motor.durationS=8.;
        motor.lockedRotorFault=damaged;
        motor.tMaxC=p.num("tempTripC");
        const auto run=lab::physics::simulateDcMotorCoupled(motor);
        result.measurement="motor_back_emf_and_armature_current_8s";
        result.diagnosticSummary="Modelo electromecanico acoplado: frenado, perdida de FEM y calentamiento del devanado";
        return {run.ok && (!damaged || run.thermalTrip),run.steadyBackEmfV,run.steadyCurrentA,run.finalTempC};
    }
    add(Kind::VSource,"VIN","in","0").source.value=10.;
    if (id=="fault_transformer_damaged") {
        circuit.front().source.value=0.;
        auto& tr=add(Kind::Transformer,"T1","in","0");
        tr.c="out"; tr.d="0"; tr.L=2.; tr.L2=.5;
        if (damaged) {
            tr.kCoupling*=p.num("couplingScale");
            tr.rWinding*=p.num("rWindingMultiplier");
        }
        resistor("RL","out","0",100.);
        result.measurement="secondary_vrms_and_primary_arms_60Hz";
        result.diagnosticSummary="Transformador lineal: perdida de acoplamiento y resistencia adicional de devanado, sin saturacion";
        return ac(60.,10.);
    }
    if (id=="fault_emi_noise") {
        circuit.front().source.value=0.;
        resistor("RCOUPLING","in","out",1000.);
        resistor("RINPUT","out","0",100000.);
        if (!damaged) add(Kind::Capacitor,"CDECOUPLE","out","0").C=1e-7;
        const auto hum=ac(60.,damaged ? p.num("hum60HzVrms") : 0.);
        const auto rf=ac(1.e6,p.num("rfNoiseVrms"));
        result.measurement="uncorrelated_hum_60Hz_and_rf_1MHz_rms";
        result.diagnosticSummary="Blindaje suprime el zumbido inducido y desacoplo RC atenua RF en entrada de alta impedancia";
        return {hum.ok && rf.ok,std::hypot(hum.voltage,rf.voltage),std::hypot(hum.current,rf.current),{}};
    }
    if (id=="fault_resistor_burned") {
        // Model overload before the latched opening, then measure in the
        // low-voltage inspection circuit, not with the overload reapplied.
        const double preOpen=100.*p.num("rScalePreOpen");
        if (!(preOpen>0.)) return {};
        const auto heated=lab::computeThermal(12.,12./preOpen,.25,resistorProfile(.25).thetaKW);
        circuit.front().source.value=5.;
        resistor("R1","in","out",damaged ? p.num("openCircuitOhms") : 100.);
        resistor("RL","out","0",100.);
        auto obs=dc();
        if (damaged) {
            obs.temperature=heated.tempC;
            obs.ok=obs.ok && heated.tempC>=p.num("tempTripC");
        }
        result.diagnosticSummary="Estres DC a 12 V antes de abrirse; continuidad en divisor a 5 V tras retirar la sobrecarga";
        return obs;
    }
    if (id=="fault_fuse_blown" || id=="fault_broken_trace" || id=="fault_cold_solder") {
        const bool fuse=id=="fault_fuse_blown", cold=id=="fault_cold_solder";
        double series=fuse ? .05 : .012;
        if (damaged) series=cold ? series+p.num("addedSeriesOhms") : p.num("openCircuitOhms");
        resistor(fuse ? "F1" : cold ? "JOINT" : "TRACE","in","out",series);
        resistor("RL","out","0",100.);
        result.diagnosticSummary=fuse ? "Continuidad de fusible ya fundido, sin integrar I2t" :
            cold ? "Resistencia de junta en serie, sin vibracion" : "Pista abierta frente a trayecto conductor puenteado";
    } else if (id=="fault_solder_bridge") {
        resistor("RBIAS","in","out",100.);
        resistor("RL","out","0",100.);
        if (damaged) resistor("SOLDER","out","0",p.num("bridgeOhms"));
        result.diagnosticSummary="Corto entre pistas de salida y retorno; verificar continuidad tras desoldar";
    } else if (id=="fault_capacitor_damaged" || id=="fault_reverse_polarity") {
        circuit.front().source.value=0.;
        resistor("RS","in","out",100.);
        const bool reverse=id=="fault_reverse_polarity";
        if (!(reverse && damaged && p.num("openAfterVenting")>0.)) {
            resistor("ESR","out","plate",.2*(damaged ? p.num("esrMultiplier") : 1.));
            add(Kind::Capacitor,"C1","plate","0").C=100e-6;
            if (damaged) resistor("RLEAK","plate","0",p.num("leakageOhms"));
        }
        result.measurement="rc_filter_vrms_arms_1kHz";
        result.diagnosticSummary=reverse ? "Electrolitico abierto despues de la inversion; transferencia AC" :
            "Filtro RC: incremento de ESR y fuga paralela, medido a 1 kHz";
        return ac(1000.,1.);
    } else if (id=="fault_battery_degraded") {
        if (damaged) circuit.front().source.value-=p.num("vocDropV");
        resistor("RINT","in","out",damaged ? p.num("rintMultiplier") : 1.);
        resistor("LOAD","out","0",10.);
        result.diagnosticSummary="Tension de circuito abierto y resistencia interna bajo carga, sin ciclo de descarga";
    } else if (id=="fault_esd_damage") {
        circuit.front().source.value=5.;
        resistor("RGATE","in","out",10000.);
        resistor("RINS","out","0",damaged ? p.num("gateLeakageOhms") : 1.e9);
        result.diagnosticSummary="Resistencia de aislamiento de puerta despues de perforarse el oxido";
    } else if (id=="fault_transistor_failed" || id=="fault_mosfet_overheat") {
        // Device off: the measurement isolates drain/collector leakage after damage.
        const bool mos=id=="fault_mosfet_overheat";
        resistor("RPULLUP","in","out",100.);
        auto& device=add(mos ? Kind::Nmos : Kind::BjtNpn,"Q1","out","0");
        device.c="0";
        if (damaged) {
            if (!mos) device.betaF*=p.num("betaScale");
            resistor("RSHORT","out","0",p.num(mos ? "shortDsOhms" : "shortCeOhms"));
        }
        result.diagnosticSummary=mos ? "Corto D-S residual con puerta a cero, sin reconstruir el transitorio termico" :
            "Corto C-E con transistor en corte y reduccion de beta";
    } else return {};
    return dc();
}

FaultSimulationResult runFault(const std::string& id, const std::vector<std::string>* requested) {
    FaultSimulationResult res;
    res.faultId=id;
    const auto dir=MasterCatalogDb::discoverCatalogDir();
    std::string json;
    JVal root;
    if (!dir || !readFileText(*dir/"fault_taxonomy_v4.json",json) || !JParser(json).parse(root) ||
        !root.get("faultModes") || root.str("schema")!="tec.fault-taxonomy/4.0") {
        res.error="Taxonomia de fallas v4 no disponible";
        return res;
    }
    const auto& modes=root.get("faultModes")->arr;
    const auto it=std::find_if(modes.begin(),modes.end(),[&](const auto& m){return m.str("id")==id;});
    if (it==modes.end() || !it->get("parameters")) {
        res.error="Modo de falla desconocido: "+id;
        return res;
    }
    const auto& p=*it->get("parameters");
    res.requiredActions=it->strArr("repairActions");
    if (res.requiredActions.empty()) { res.error="Receta de reparacion ausente"; return res; }
    for (const auto& a:res.requiredActions) {
        if (!res.repairTool.empty()) res.repairTool+=" + ";
        res.repairTool+=a;
    }
    const auto nominal=measureFault(id,p,false,res);
    const auto faulty=measureFault(id,p,true,res);
    if (!nominal.ok || !faulty.ok) { res.error="Modelo no disponible o sin convergencia: "+id; return res; }
    res.nominalVoutV=nominal.voltage; res.nominalCurrentA=nominal.current;
    res.faultedVoutV=faulty.voltage; res.faultedCurrentA=faulty.current;
    res.temperatureModeled=faulty.temperature.has_value();
    res.peakTempC=faulty.temperature.value_or(0.);
    res.faultDetectedElectrically=std::abs(faulty.voltage-nominal.voltage)>1e-3 ||
                                 std::abs(faulty.current-nominal.current)>1e-4;

    // Unlock the model's replacement/repair only after every required
    // operation in sequence. An explicitly empty list means no intervention.
    const auto& steps=requested ? *requested : res.requiredActions;
    for (const auto& step:steps) {
        const auto n=res.appliedActions.size();
        if (n>=res.requiredActions.size() || step!=res.requiredActions[n]) break;
        res.appliedActions.push_back(step);
    }
    const bool complete=res.appliedActions==res.requiredActions && steps.size()==res.requiredActions.size();
    const auto after=measureFault(id,p,!complete,res);
    res.repairedVoutV=after.voltage; res.repairedCurrentA=after.current;
    res.repairRestoredNominal=complete && after.ok && std::abs(after.voltage-nominal.voltage)<1e-6 &&
                              std::abs(after.current-nominal.current)<1e-6;
    res.ok=res.faultDetectedElectrically && res.repairRestoredNominal;
    if (!complete) res.error="Acciones de reparacion incorrectas o incompletas";
    else if (!res.ok) res.error="No se pudo detectar o revertir la averia";
    return res;
}
} // namespace

FaultSimulationResult simulateFaultAndRepair(const std::string& id) { return runFault(id,nullptr); }
FaultSimulationResult simulateFaultAndRepair(const std::string& id,const std::vector<std::string>& actions) {
    return runFault(id,&actions);
}

std::string faultSimulationToJson(const FaultSimulationResult& r) {
    using namespace curriculum::detail;
    std::ostringstream os;
    os << "{\"schema\":\"tec.fault-sim/4.0\",\"ok\":" << boolean(r.ok)
       << ",\"error\":" << q(r.error)
       << ",\"faultId\":" << q(r.faultId)
       << ",\"repairTool\":" << q(r.repairTool)
       << ",\"nominalVoutV\":" << num(r.nominalVoutV)
       << ",\"faultedVoutV\":" << num(r.faultedVoutV)
       << ",\"repairedVoutV\":" << num(r.repairedVoutV)
       << ",\"nominalCurrentA\":" << num(r.nominalCurrentA)
       << ",\"faultedCurrentA\":" << num(r.faultedCurrentA)
       << ",\"repairedCurrentA\":" << num(r.repairedCurrentA)
       << ",\"peakTempC\":" << (r.temperatureModeled ? num(r.peakTempC) : "null")
       << ",\"measurement\":" << q(r.measurement)
       << ",\"requiredActions\":" << array(r.requiredActions,q)
       << ",\"appliedActions\":" << array(r.appliedActions,q)
       << ",\"scope\":\"isolated_fixture\""
       << ",\"faultDetectedElectrically\":" << boolean(r.faultDetectedElectrically)
       << ",\"repairRestoredNominal\":" << boolean(r.repairRestoredNominal)
       << ",\"diagnosticSummary\":" << q(r.diagnosticSummary) << "}";
    return os.str();
}

// ============================================================================
// Transistor-Level IC Internal Expansion (Educational Silicon-Level View)
// ============================================================================

TransistorExpansionResult expandIcToTransistors(const std::string& icId) {
    TransistorExpansionResult out;
    out.icId = toUpper(icId);

    auto addV = [&](const std::string& id, const std::string& a, const std::string& b, double v) {
        lab::Element e; e.id = id; e.kind = lab::Element::Kind::VSource; e.a = a; e.b = b; e.source.value = v;
        out.elements.push_back(e);
    };
    auto addR = [&](const std::string& id, const std::string& a, const std::string& b, double r) {
        lab::Element e; e.id = id; e.kind = lab::Element::Kind::Resistor; e.a = a; e.b = b; e.R = r;
        out.elements.push_back(e);
        ++out.resistorCount;
    };
    auto addNpn = [&](const std::string& id, const std::string& c, const std::string& b, const std::string& em) {
        lab::Element e; e.id = id; e.kind = lab::Element::Kind::BjtNpn; e.a = c; e.b = b; e.c = em; e.betaF = 150.0;
        out.elements.push_back(e);
        ++out.transistorCount;
    };
    auto addPnp = [&](const std::string& id, const std::string& c, const std::string& b, const std::string& em) {
        lab::Element e; e.id = id; e.kind = lab::Element::Kind::BjtPnp; e.a = c; e.b = b; e.c = em; e.betaF = 100.0;
        out.elements.push_back(e);
        ++out.transistorCount;
    };
    auto addNmos = [&](const std::string& id, const std::string& d, const std::string& g, const std::string& s) {
        lab::Element e; e.id = id; e.kind = lab::Element::Kind::Nmos; e.a = d; e.b = g; e.c = s; e.vth = 1.0; e.kp = 0.05;
        out.elements.push_back(e);
        ++out.transistorCount;
    };
    auto addPmos = [&](const std::string& id, const std::string& d, const std::string& g, const std::string& s) {
        lab::Element e; e.id = id; e.kind = lab::Element::Kind::Pmos; e.a = d; e.b = g; e.c = s; e.vth = 1.0; e.kp = 0.05;
        out.elements.push_back(e);
        ++out.transistorCount;
    };

    if (out.icId == "CMOS_INV" || out.icId == "4069") {
        out.description = "Inversor CMOS complementario PMOS+NMOS (VDD=5V, Vin=5V -> Vout~0V)";
        addV("VDD", "vdd", "0", 5.0);
        addV("VIN", "in", "0", 5.0);
        addPmos("MP1", "out", "in", "vdd");
        addNmos("MN1", "out", "in", "0");
        addR("RLOAD", "out", "0", 1e6);
    } else if (out.icId == "TTL_7400" || out.icId == "7400") {
        out.description = "NAND TTL didactica: 4 BJTs, segunda union de emisor aproximada por diodo y salida totem-pole";
        addV("VCC", "vcc", "0", 5.0);
        addV("VA", "in_a", "0", 5.0);
        addV("VB", "in_b", "0", 5.0);
        addR("R1", "vcc", "b1", 4000.0);
        addR("R2", "vcc", "c2", 1600.0);
        addR("R3", "e2", "0", 1000.0);
        addR("R4", "vcc", "c4", 130.0);
        addNpn("Q1", "b2", "b1", "in_a");
        // Q1 is a multi-emitter transistor. Represent its second B-E junction
        // explicitly instead of leaving the B input connected only to a source.
        lab::Element inputB;
        inputB.id="DB"; inputB.kind=lab::Element::Kind::Diode;
        inputB.a="b1"; inputB.b="in_b"; inputB.Is=1e-14; inputB.n=1.;
        out.elements.push_back(inputB);
        addNpn("Q2", "c2", "b2", "e2");
        addNpn("Q3", "out", "e2", "0");
        addNpn("Q4", "c4", "c2", "pullup");
        auto steering=inputB;
        steering.id="DOUT"; steering.a="pullup"; steering.b="out";
        out.elements.push_back(steering);
        addR("RLOAD","out","0",10000.);
    } else if (out.icId == "LM741" || out.icId == "LM741_CORE") {
        out.description = "Nucleo completo Fairchild uA741 a 20 BJTs + Cc=30 pF en seguidor unitario (Vin=+1.0 V -> Vout~+1.0 V)";
        addV("VPOS", "vcc", "0", 12.0);
        addV("VNEG", "0", "vee", 12.0);
        addV("VIN", "inp", "0", 1.0);
        lab::Element oa;
        oa.id = "U1"; oa.kind = lab::Element::Kind::OpAmp; oa.subtype = "LM741";
        oa.a = "inp"; oa.b = "out"; oa.c = "out"; oa.d = "vcc"; oa.e = "vee";
        out.elements.push_back(oa);
        addR("RL", "out", "0", 10000.0);
        out.elements = lab::expandCircuitToTransistorLevel(out.elements);
        out.transistorCount = 0; out.resistorCount = 0;
        for (const auto& el : out.elements) {
            if (el.kind == lab::Element::Kind::BjtNpn || el.kind == lab::Element::Kind::BjtPnp ||
                el.kind == lab::Element::Kind::JfetN || el.kind == lab::Element::Kind::Nmos || el.kind == lab::Element::Kind::Pmos) ++out.transistorCount;
            if (el.kind == lab::Element::Kind::Resistor) ++out.resistorCount;
        }
    } else if (out.icId == "TL081" || out.icId == "TL072") {
        out.description = "TL081: par diferencial JFET + 14 BJTs de ganancia y salida clase AB, Cc=18 pF";
        addV("VPOS", "vcc", "0", 12.0);
        addV("VNEG", "0", "vee", 12.0);
        addV("VIN", "inp", "0", 1.0);
        lab::Element oa;
        oa.id = "U1"; oa.kind = lab::Element::Kind::OpAmp; oa.subtype = "TL081";
        oa.a = "inp"; oa.b = "out"; oa.c = "out"; oa.d = "vcc"; oa.e = "vee";
        out.elements.push_back(oa);
        addR("RL", "out", "0", 10000.0);
        out.elements = lab::expandCircuitToTransistorLevel(out.elements);
        out.transistorCount = 0; out.resistorCount = 0;
        for (const auto& el : out.elements) {
            if (el.kind == lab::Element::Kind::BjtNpn || el.kind == lab::Element::Kind::BjtPnp ||
                el.kind == lab::Element::Kind::JfetN || el.kind == lab::Element::Kind::Nmos || el.kind == lab::Element::Kind::Pmos) ++out.transistorCount;
            if (el.kind == lab::Element::Kind::Resistor) ++out.resistorCount;
        }
    } else if (out.icId == "NE555" || out.icId == "NE555_DIVIDER") {
        out.description = "Nucleo completo NE555 a 23 BJTs: divisor 5k-5k-5k (CTRL=6V, TRIG_REF=3V), comparadores, latch SR, totem-pole y descarga";
        addV("VCC", "vcc", "0", 9.0);
        addV("VTHR", "thr", "0", 4.5);
        lab::Element t555;
        t555.id = "U555"; t555.kind = lab::Element::Kind::Ne555;
        t555.a = "thr"; t555.b = "disch"; t555.c = "out"; t555.d = "vcc"; t555.e = "0";
        out.elements.push_back(t555);
        addR("R_DISCH_PU", "vcc", "disch", 1000.0);
        addR("R_LOAD", "out", "0", 10000.0);
        out.elements = lab::expandCircuitToTransistorLevel(out.elements);
        out.transistorCount = 0; out.resistorCount = 0;
        for (const auto& el : out.elements) {
            if (el.kind == lab::Element::Kind::BjtNpn || el.kind == lab::Element::Kind::BjtPnp) ++out.transistorCount;
            if (el.kind == lab::Element::Kind::Resistor) ++out.resistorCount;
        }
    } else if (out.icId == "LM3914") {
        out.description = "LM3914 a 24 BJTs: referencia bandgap activa a 4 BJTs (~1.25 V reales sin VSource ideal) + escalera 10x1 kOhm + 10 pares comparadores";
        addV("VCC", "vcc", "0", 9.0);
        addV("VSIG", "sig", "0", 0.65);
        // Referencia bandgap activa 4 BJTs (Q_BG1..Q_BG4) generando ~1.25 V en nodo rhi sin fuente ideal
        addPnp("Q_BG3", "bg_c1", "bg_c1", "vcc");
        addPnp("Q_BG4", "rhi", "bg_c1", "vcc");
        addNpn("Q_BG2", "bg_c1", "bg_c1", "bg_e2");
        addR("R_BG_E", "bg_e2", "0", 15000.0);
        addNpn("Q_BG1", "rhi", "bg_b", "0");
        addR("R_BG_TOP", "rhi", "bg_b", 9800.0);
        addR("R_BG_BOT", "bg_b", "0", 10000.0);
        // Escalera de 10 etapas 1 kOhm + 10 pares diferenciales (20 BJTs)
        std::string prev = "rhi";
        for (int k = 10; k >= 1; --k) {
            const std::string next = (k == 1) ? "0" : ("tap_" + std::to_string(k - 1));
            addR("R_LAD_" + std::to_string(k), prev, next, 1000.0);
            const std::string tapNode = prev;
            const std::string ks = std::to_string(k);
            const std::string outNode = (k == 5) ? "out" : ("led_drv_" + ks);
            addNpn("Q_CMP_A" + ks, "cmp_ca_" + ks, "sig", "cmp_tail_" + ks);
            addNpn("Q_CMP_B" + ks, outNode, tapNode, "cmp_tail_" + ks);
            addR("R_CMP_CA" + ks, "vcc", "cmp_ca_" + ks, 10000.0);
            addR("R_CMP_CB" + ks, "vcc", outNode, 10000.0);
            addR("R_CMP_TAIL" + ks, "cmp_tail_" + ks, "0", 20000.0);
            prev = next;
        }
    } else {
        out.error = "IC no soportado para expansion a transistores (use CMOS_INV, TTL_7400, LM741, TL081, NE555 o LM3914)";
        return out;
    }

    const auto sol = lab::solveDC(out.elements);
    out.dcConverged = sol.ok && sol.converged;
    out.dcSolved = out.dcConverged && sol.nodeV.contains("out") && std::isfinite(sol.V("out"));
    out.sampleOutputV = sol.V("out");
    out.spiceNetlist = lab::importers::exportElementsToSpiceNetlist(out.elements, "* Transistor expansion " + out.icId);
    if (out.icId == "TL081" || out.icId == "TL072") {
        // This particular unity-gain fixture has multiple DC roots. Start Q8
        // near the bias mirror current (~1 mA through RE8=220 ohm above
        // VEE=-12 V). A .nodeset is released by Newton; never pin the output
        // or feed a solved MNA voltage to the independent SPICE calculation.
        const auto end = out.spiceNetlist.rfind("\n.end\n");
        if (end != std::string::npos && out.spiceNetlist.find(" U1_e8 vee 220\n") != std::string::npos)
            out.spiceNetlist.insert(end, "\n* Q8 emitter bias estimate, not an output constraint\n.nodeset V(U1_e8)=-11.8");
    }
    out.spiceComplete = !out.spiceNetlist.empty() && out.spiceNetlist.find("Unsupported") == std::string::npos;
    out.ok = out.dcSolved && out.spiceComplete;
    if (!out.dcSolved) out.error="Punto de operacion DC no convergente o sin salida";
    else if (!out.spiceComplete) out.error="Expansion SPICE incompleta";
    return out;
}

std::string transistorExpansionToJson(const TransistorExpansionResult& r) {
    using namespace curriculum::detail;
    std::ostringstream os;
    os << "{\"schema\":\"tec.ic-expansion/4.0\",\"ok\":" << boolean(r.ok)
       << ",\"error\":" << q(r.error)
       << ",\"icId\":" << q(r.icId)
       << ",\"description\":" << q(r.description)
       << ",\"transistorCount\":" << r.transistorCount
       << ",\"resistorCount\":" << r.resistorCount
       << ",\"dcSolved\":" << boolean(r.dcSolved)
       << ",\"dcConverged\":" << boolean(r.dcConverged)
       << ",\"spiceComplete\":" << boolean(r.spiceComplete)
       << ",\"sampleOutputV\":" << num(r.sampleOutputV)
       << ",\"spiceNetlist\":" << q(r.spiceNetlist) << "}";
    return os.str();
}

} // namespace lab::catalog
