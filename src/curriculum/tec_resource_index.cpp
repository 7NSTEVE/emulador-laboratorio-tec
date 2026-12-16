#include "curriculum/tec_resource_index.h"
#include "curriculum/sha256.h"
#include "curriculum/tec_curriculum_catalog.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <chrono>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <set>
#include <sstream>
#include <string_view>

namespace lab::curriculum {

namespace {

std::string pathToUtf8(const std::filesystem::path& p) {
    auto u8 = p.u8string();
    return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
}

std::filesystem::path utf8ToPath(const std::string& s) {
    return std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(s.data()), s.size()));
}

std::string toLowerAscii(std::string s) {
    for (char& c : s) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return s;
}

std::string jsonEsc(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (unsigned char c : s) {
        switch (c) {
            case '"':  out += "\\\""; break;
            case '\\': out += "\\\\"; break;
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
        }
    }
    return out;
}

std::string currentUtcIso8601() {
    const auto now = std::chrono::system_clock::now();
    const std::time_t tt = std::chrono::system_clock::to_time_t(now);
    std::tm gmt{};
#ifdef _WIN32
    gmtime_s(&gmt, &tt);
#else
    gmtime_r(&tt, &gmt);
#endif
    char buf[32];
    std::strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", &gmt);
    return buf;
}

std::vector<std::string> parseCsvLine(const std::string& line) {
    std::vector<std::string> fields;
    std::string cur;
    bool inQuotes = false;
    for (std::size_t i = 0; i < line.size(); ++i) {
        const char c = line[i];
        if (inQuotes) {
            if (c == '"') {
                if (i + 1 < line.size() && line[i + 1] == '"') {
                    cur.push_back('"');
                    ++i;
                } else {
                    inQuotes = false;
                }
            } else {
                cur.push_back(c);
            }
        } else {
            if (c == '"') {
                inQuotes = true;
            } else if (c == ',') {
                fields.push_back(std::move(cur));
                cur.clear();
            } else if (c == '\r') {
                // ignore CR
            } else {
                cur.push_back(c);
            }
        }
    }
    if (inQuotes) return {};
    fields.push_back(std::move(cur));
    return fields;
}

template<class T>
bool decimal(std::string_view s, T& n) {
    if (s.empty()) return false;
    const auto parsed = std::from_chars(s.data(), s.data() + s.size(), n);
    return parsed.ec == std::errc{} && parsed.ptr == s.data() + s.size();
}

// Sólo se cotejan los contadores raíz de resumen.json, nunca rutas ni datos de
// "fuentes". No aceptar coincidencias dentro de una cadena o de un subobjeto.
struct SummaryReader {
    std::string_view in;
    std::map<std::string_view, std::uint64_t> counts;

    void ws() { in.remove_prefix(std::min(in.size(), in.find_first_not_of(" \r\n\t"))); }
    bool take(std::string_view token) {
        ws();
        if (!in.starts_with(token)) return false;
        in.remove_prefix(token.size());
        return true;
    }
    bool string(std::string_view& result) {
        if (!take("\"")) return false;
        const auto start = in;
        while (!in.empty()) {
            const unsigned char ch = in.front();
            in.remove_prefix(1);
            if (ch < 32) return false;
            if (ch == '"') {
                result = start.substr(0, start.size() - in.size() - 1);
                return true;
            }
            if (ch == '\\') {
                if (in.empty()) return false;
                const char escape = in.front();
                in.remove_prefix(1);
                if (escape == 'u') {
                    if (in.size() < 4 || in.substr(0, 4).find_first_not_of("0123456789aAbBcCdDeEfF") != std::string_view::npos)
                        return false;
                    in.remove_prefix(4);
                } else if (std::string_view("\"\\/bfnrt").find(escape) == std::string_view::npos) return false;
            }
        }
        return false;
    }
    bool digits() {
        const auto n = std::min(in.size(), in.find_first_not_of("0123456789"));
        in.remove_prefix(n);
        return n != 0;
    }
    bool value(int depth) {
        if (depth > 32) return false;
        if (take("{")) {
            if (take("}")) return true;
            do {
                std::string_view key;
                if (!string(key) || !take(":")) return false;
                ws();
                const auto tail = in;
                if (!value(depth + 1)) return false;
                if (depth == 0 && (key == "registros_validos" || key == "archivos" || key == "carpetas" ||
                                   key == "cola_total" || key == "bytes_declarados")) {
                    std::uint64_t n{};
                    if (!decimal(tail.substr(0, tail.size() - in.size()), n) || !counts.emplace(key,n).second)
                        return false;
                }
            } while (take(","));
            return take("}");
        }
        if (take("[")) {
            if (take("]")) return true;
            do { if (!value(depth + 1)) return false; } while (take(","));
            return take("]");
        }
        if (take("true") || take("false") || take("null")) return true;
        std::string_view ignored;
        if (in.starts_with('"')) return string(ignored);
        if (in.starts_with('-')) in.remove_prefix(1);
        if (in.starts_with('0')) in.remove_prefix(1);
        else if (!digits()) return false;
        if (in.starts_with('.')) {
            in.remove_prefix(1);
            if (!digits()) return false;
        }
        if (in.starts_with('e') || in.starts_with('E')) {
            in.remove_prefix(1);
            if (in.starts_with('+') || in.starts_with('-')) in.remove_prefix(1);
            if (!digits()) return false;
        }
        return true;
    }
};

std::string compareSummary(const std::filesystem::path& file, const std::vector<TecResourceEntry>& inventory) {
    std::error_code ec;
    if (!std::filesystem::exists(file, ec)) return "not_available";
    const auto length = std::filesystem::file_size(file, ec);
    if (ec || length == 0 || length > 1024 * 1024) return "invalid";
    std::ifstream stream(file, std::ios::binary);
    std::string bytes(static_cast<std::size_t>(length), '\0');
    if (!stream.read(bytes.data(), static_cast<std::streamsize>(length))) return "invalid";
    SummaryReader reader{bytes, {}};
    reader.take("\xef\xbb\xbf");
    if (!reader.value(0)) return "invalid";
    reader.ws();
    const auto& counts = reader.counts;
    if (!reader.in.empty() || !counts.contains("registros_validos") || !counts.contains("archivos") ||
        !counts.contains("carpetas") || !counts.contains("cola_total")) return "invalid";
    std::uint64_t folders = 0, queued = 0, declared = 0;
    for (const auto& row : inventory) {
        if (row.isFolder) ++folders; else declared += row.sizeBytes;
        if (row.inTechnicalQueue) ++queued;
    }
    return counts.at("registros_validos") == inventory.size() && counts.at("carpetas") == folders &&
           counts.at("archivos") == inventory.size() - folders && counts.at("cola_total") == queued &&
           (!counts.contains("bytes_declarados") || counts.at("bytes_declarados") == declared)
               ? "consistent" : "mismatch";
}

std::string pathKey(std::string path) {
    std::replace(path.begin(), path.end(), '\\', '/');
    return toLowerAscii(TecResourceIndex::normalizeSpanishNfc(path));
}

std::string courseKey(const std::string& text) {
    const auto first = text.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return {};
    auto key = TecResourceIndex::normalizeSpanishNfc(
        text.substr(first, text.find_last_not_of(" \t\r\n") - first + 1));
    // Normalización de mayúsculas españolas conservando los acentos (NFC).
    for (std::size_t i = 0; i + 1 < key.size(); ++i) {
        if (static_cast<unsigned char>(key[i]) != 0xc3) continue;
        switch (static_cast<unsigned char>(key[i + 1])) {
            case 0x81: case 0x89: case 0x8d: case 0x91: case 0x93: case 0x9a: case 0x9c:
                key[i + 1] = static_cast<char>(static_cast<unsigned char>(key[i + 1]) + 0x20);
                break;
            default: break;
        }
    }
    return toLowerAscii(std::move(key));
}

struct AuditedDriveCourse {
    const char* area;
    const char* code;
    const char* joinedCode;
    const char* folder;
    const char* shortTitle;
    const char* alias;
};

const AuditedDriveCourse* auditedDriveCourse(const std::string& selector) {
    // Plan 809 y encabezados de los cronogramas: el nombre histórico de un PDF
    // en Corriente Alterna contiene EL-4201, pero la asignatura es EL-2114.
    static constexpr AuditedDriveCourse known[] = {
        {"01", "el-2113", "el2113", "circuitos eléctricos en corriente continua", "corriente continua", ""},
        {"01", "el-2114", "el2114", "circuitos eléctricos en corriente alterna", "corriente alterna", ""},
        {"02", "el-4201", "el4201", "procesamiento electrónico de potencia", "procesamiento electrónico de potencia", "pep"},
    };
    if (selector.empty()) return nullptr;
    for (const auto& item : known) {
        if (selector == item.code || selector == item.joinedCode || selector == item.folder ||
            selector == item.shortTitle || selector == item.alias ||
            selector == std::string(item.code) + " " + item.folder ||
            selector == std::string(item.code) + " " + item.shortTitle) return &item;
    }
    return nullptr;
}

std::map<std::string, std::set<std::string>> courseAliasesByArea(
    const std::string& area, const std::string& selector, const AuditedDriveCourse* audited) {
    std::map<std::string, std::set<std::string>> aliases;
    if (selector.empty() || selector.starts_with("recurso-")) return aliases;
    if (audited) {
        if (area.empty() || area == audited->area) {
            auto& exact = aliases[audited->area];
            for (const auto* key : {audited->code, audited->joinedCode, audited->folder, audited->shortTitle, audited->alias}) {
                if (*key) exact.insert(key);
            }
            exact.insert(std::string(audited->code) + " " + audited->folder);
            exact.insert(std::string(audited->code) + " " + audited->shortTitle);
        }
        return aliases;
    }
    for (const auto& lesson : tecCurriculumCatalog()) {
        if (!area.empty() && lesson.areaCode != area) continue;
        const auto code = courseKey(lesson.courseCode);
        // No inferir equivalencias de un rótulo anterior que contradiga el inventario académico.
        if (auditedDriveCourse(code)) continue;
        const auto name = courseKey(lesson.courseName);
        const auto shortName = !code.empty() && name.starts_with(code + " ")
                                   ? name.substr(code.size() + 1) : name;
        auto joinedCode = code;
        joinedCode.erase(std::remove(joinedCode.begin(), joinedCode.end(), '-'), joinedCode.end());
        if (selector != code && selector != joinedCode && selector != name &&
            selector != shortName) continue;
        auto& names = aliases[lesson.areaCode];
        for (const auto* key : {&code, &name, &shortName}) {
            if (!key->empty()) names.insert(*key);
        }
    }
    return aliases;
}

bool safeRelative(const std::string& path) {
    if (path.empty() || path.front() == '/' || path.front() == '\\' || path.find(':') != std::string::npos ||
        path.find('\0') != std::string::npos) return false;
    const auto key = "/" + pathKey(path) + "/";
    return key.find("/../") == std::string::npos && key.find("/./") == std::string::npos;
}

const std::array<std::pair<const char*, const char*>, 9>& canonicalAreaNames() {
    static const std::array<std::pair<const char*, const char*>, 9> kAreas = {{
        {"01", "01 Circuitos"},
        {"02", "02 Electrónica Analógica"},
        {"03", "03 Sistemas Digitales"},
        {"04", "04 Señales y Comunicaciones"},
        {"05", "05 Control"},
        {"06", "06 Electivas"},
        {"07", "07 Cursos de Servicio"},
        {"08", "08 Software"},
        {"09", "09 Aportes de la Comunidad"},
    }};
    return kAreas;
}

bool isTechnicalExtension(const std::string& extLower) {
    static const std::set<std::string> kTech = {
        ".ms14", ".pdsprj", ".slx", ".m", ".v", ".vcd", ".asm",
        ".ino", ".pde", ".c", ".cpp", ".h", ".ggb", ".stl", ".f3d", ".7z"
    };
    return kTech.count(extLower) > 0;
}

std::string classifyTool(const std::string& extLower) {
    if (extLower == ".ms14") return "Multisim 14";
    if (extLower == ".pdsprj") return "Proteus 8";
    if (extLower == ".slx") return "Simulink";
    if (extLower == ".m") return "MATLAB";
    if (extLower == ".v" || extLower == ".vcd") return "Verilog / VCD";
    if (extLower == ".asm") return "RISC-V RV32IM";
    if (extLower == ".ino" || extLower == ".pde") return "Arduino";
    if (extLower == ".ggb") return "GeoGebra";
    if (extLower == ".stl" || extLower == ".f3d") return "CAD / 3D";
    if (extLower == ".c" || extLower == ".cpp" || extLower == ".h") return "C / C++";
    return "";
}

std::string classifyType(const std::string& extLower) {
    if (extLower == ".ms14" || extLower == ".pdsprj") return "circuito";
    if (extLower == ".slx" || extLower == ".m" || extLower == ".ggb") return "modelo_simulacion";
    if (extLower == ".v" || extLower == ".vcd") return "hdl";
    if (extLower == ".asm" || extLower == ".ino" || extLower == ".pde" ||
        extLower == ".c" || extLower == ".cpp" || extLower == ".h") return "codigo";
    if (extLower == ".stl" || extLower == ".f3d") return "modelo_3d";
    if (extLower == ".pdf" || extLower == ".docx" || extLower == ".doc") return "documento";
    if (extLower == ".7z" || extLower == ".zip") return "contenedor";
    return "archivo";
}

} // namespace

std::string TecResourceIndex::normalizeSpanishNfc(const std::string& utf8) {
    // Reemplaza combinaciones NFD comunes en español (letra ASCII + acento/tilde combinante UTF-8)
    // U+0301 = CC 81 (acute), U+0303 = CC 83 (tilde), U+0308 = CC 88 (diaeresis)
    std::string out;
    out.reserve(utf8.size());
    for (std::size_t i = 0; i < utf8.size(); ++i) {
        if (i + 2 < utf8.size() &&
            static_cast<unsigned char>(utf8[i + 1]) == 0xCCu) {
            const unsigned char comb = static_cast<unsigned char>(utf8[i + 2]);
            const char base = utf8[i];
            const char* rep = nullptr;
            if (comb == 0x81u) {
                switch (base) {
                    case 'a': rep = "\xC3\xA1"; break;
                    case 'e': rep = "\xC3\xA9"; break;
                    case 'i': rep = "\xC3\xAD"; break;
                    case 'o': rep = "\xC3\xB3"; break;
                    case 'u': rep = "\xC3\xBA"; break;
                    case 'A': rep = "\xC3\x81"; break;
                    case 'E': rep = "\xC3\x89"; break;
                    case 'I': rep = "\xC3\x8D"; break;
                    case 'O': rep = "\xC3\x93"; break;
                    case 'U': rep = "\xC3\x9A"; break;
                    default: break;
                }
            } else if (comb == 0x83u) {
                if (base == 'n') rep = "\xC3\xB1";
                else if (base == 'N') rep = "\xC3\x91";
            } else if (comb == 0x88u) {
                if (base == 'u') rep = "\xC3\xBC";
                else if (base == 'U') rep = "\xC3\x9C";
            }
            if (rep) {
                out += rep;
                i += 2;
                continue;
            }
        }
        out.push_back(utf8[i]);
    }
    return out;
}

std::string TecResourceIndex::sanitizeDisplayName(const std::string& text) {
    // Enmascara secuencias de 8 a 10 dígitos consecutivos (p. ej. carnés estudiantiles TEC 202xxxxxxx).
    std::string out;
    out.reserve(text.size());
    std::size_t i = 0;
    while (i < text.size()) {
        if (std::isdigit(static_cast<unsigned char>(text[i]))) {
            std::size_t j = i;
            while (j < text.size() && std::isdigit(static_cast<unsigned char>(text[j]))) {
                ++j;
            }
            const std::size_t len = j - i;
            if (len >= 8 && len <= 11) {
                out += "[ID]";
            } else {
                out.append(text, i, len);
            }
            i = j;
        } else {
            out.push_back(text[i]);
            ++i;
        }
    }
    return out;
}

std::string TecResourceIndex::publicResourceName(const std::string& rutaNfc) {
    if (rutaNfc.empty()) return {};
    const std::string key = pathKey(rutaNfc);
    std::string alias = "recurso-" + Sha256::hashString(key).substr(0, 20);
    const auto pos = key.find_last_of('.');
    if (pos != std::string::npos) {
        const std::string ext = key.substr(pos);
        if (isTechnicalExtension(ext) || classifyType(ext) != "archivo" || ext == ".pptx" || ext == ".xlsx")
            alias += ext;
    }
    return alias;
}

std::optional<std::filesystem::path> TecResourceIndex::discoverDriveRoot(
    const std::filesystem::path& startDir) {
#ifdef _WIN32
    // getenv() usa la página ANSI de la máquina, no necesariamente UTF-8.
    if (const wchar_t* env = _wgetenv(L"LAB_TEC_RESOURCES_DIR"); env && *env) {
        const std::filesystem::path p(env);
#else
    if (const char* env = std::getenv("LAB_TEC_RESOURCES_DIR"); env && *env) {
        std::filesystem::path p = utf8ToPath(env);
#endif
        std::error_code ec;
        if (std::filesystem::exists(p, ec) && std::filesystem::is_directory(p, ec)) {
            return p;
        }
    }
    std::error_code ec;
    std::filesystem::path cur = std::filesystem::weakly_canonical(startDir, ec);
    if (ec) cur = startDir;
    for (int depth = 0; depth < 6; ++depth) {
        std::filesystem::path cand = cur / utf8ToPath("Recursos Drive TEC");
        if (std::filesystem::exists(cand, ec) && std::filesystem::is_directory(cand, ec)) {
            return cand;
        }
        if (!cur.has_parent_path() || cur.parent_path() == cur) break;
        cur = cur.parent_path();
    }
    return std::nullopt;
}

bool TecResourceIndex::load(const std::filesystem::path& driveRoot) {
    entries_.clear();
    copyRoot_.clear();
    catalogDir_.clear();
    summary_ = TecResourceIndexSummary{};
    driveRoot_ = driveRoot;
    std::error_code ec;
    if (!driveRoot.empty()) {
        const auto absolute = std::filesystem::absolute(driveRoot, ec);
        if (!ec) driveRoot_ = absolute;
    }
    summary_.driveRootPath = pathToUtf8(driveRoot_);

    if (!std::filesystem::exists(driveRoot_, ec) || !std::filesystem::is_directory(driveRoot_, ec)) {
        summary_.available = false;
        summary_.loadNotes = "Directorio de biblioteca local no encontrado.";
        rebuildAreaStats();
        return false;
    }

    // Buscar subcarpeta de copia local ("Tec San Carlos (copia parcial)" o raíz directa)
    const std::filesystem::path defaultCopy = driveRoot_ / utf8ToPath("Tec San Carlos (copia parcial)");
    if (std::filesystem::exists(defaultCopy, ec) && std::filesystem::is_directory(defaultCopy, ec)) {
        copyRoot_ = defaultCopy;
    } else {
        copyRoot_ = driveRoot_;
    }
    summary_.copyRootPath = pathToUtf8(copyRoot_);

    const std::filesystem::path catDir = driveRoot_ / utf8ToPath("_catalogo-claude");
    if (std::filesystem::exists(catDir / "inventario.csv", ec)) {
        catalogDir_ = catDir;
        summary_.catalogDirPath = pathToUtf8(catalogDir_);
        summary_.loadedFromCatalogCsv = loadFromCatalogCsv(catalogDir_);
        if (!summary_.loadedFromCatalogCsv) entries_.clear();
    }

    // Un CSV es una instantánea, no un permiso para abrir un archivo desaparecido.
    summary_.available = scanLocalCopy();
    if (!summary_.loadedFromCatalogCsv)
        summary_.loadNotes = "Escaneo directo en solo lectura (inventario ausente o no válido).";
    if (!summary_.available) summary_.loadNotes = "No se pudo leer la biblioteca completa.";
    rebuildAreaStats();
    return summary_.available;
}

bool TecResourceIndex::rescan() {
    if (driveRoot_.empty()) {
        if (auto found = discoverDriveRoot()) {
            driveRoot_ = *found;
        } else {
            return false;
        }
    }
    const auto root = driveRoot_;
    return load(root);
}

std::optional<std::filesystem::path> TecResourceIndex::resolveOnDisk(const std::string& relPath) const {
    namespace fs = std::filesystem;
    if (!summary_.available || copyRoot_.empty() || !safeRelative(relPath)) return std::nullopt;
    const std::string key = pathKey(relPath);
    const bool alias = key.starts_with("recurso-") && key.find('/') == std::string::npos;
    std::error_code ec;
    const auto root = fs::canonical(copyRoot_, ec);
    if (ec) return std::nullopt;
    auto checked = [&](const fs::path& path) -> std::optional<fs::path> {
        const auto real = fs::canonical(path, ec);
        if (ec || !fs::is_regular_file(real, ec)) return std::nullopt;
        const auto rel = real.lexically_relative(root);
        if (rel.empty() || *rel.begin() == "..") return std::nullopt;
        return real;
    };
    // Usar la ruta física reconciliada (también en NFD o exportaciones de Drive).
    for (const auto& e : entries_) {
        if (e.isFolder || !e.existsOnDisk) continue;
        if ((alias && publicResourceName(e.rutaNfc) == key) || pathKey(e.rutaNfc) == key ||
            (!e.rutaOriginal.empty() && pathKey(e.rutaOriginal) == key))
            return checked(utf8ToPath(e.resolvedDiskPath));
    }
    if (alias) return std::nullopt;
    std::string path = relPath;
    std::replace(path.begin(), path.end(), '\\', '/');
    return checked(copyRoot_ / utf8ToPath(path));
}

bool TecResourceIndex::loadFromCatalogCsv(const std::filesystem::path& catalogDir) {
    auto readHeader = [](std::ifstream& f) {
        std::map<std::string, std::size_t> columns;
        std::string line;
        if (std::getline(f, line)) {
            if (line.starts_with("\xef\xbb\xbf")) line.erase(0, 3);
            for (const auto& name : parseCsvLine(line)) {
                if (!columns.emplace(name, columns.size()).second) {
                    columns.clear();
                    break;
                }
            }
        }
        return columns;
    };

    // Orden de columnas variable. Nunca asignar puntajes a partir de una cola truncada.
    std::map<int, int> queueScores;
    if (std::ifstream qf(catalogDir / "cola_validacion.csv", std::ios::binary); qf) {
        const auto fields = readHeader(qf);
        bool valid = fields.contains("linea") && fields.contains("puntaje");
        std::string line;
        while (valid && std::getline(qf, line)) {
            if (line.empty() || line == "\r") continue;
            auto row = parseCsvLine(line);
            int id = 0, score = 0;
            valid = row.size() == fields.size() && decimal(row[fields.at("linea")], id) && id > 0 &&
                    decimal(row[fields.at("puntaje")], score) && queueScores.emplace(id, score).second;
        }
        summary_.validationQueueStatus = valid && !qf.bad() ? "consistent" : "invalid";
    }

    std::ifstream f(catalogDir / "inventario.csv", std::ios::binary);
    if (!f) return false;
    const auto fields = readHeader(f);
    if (!fields.contains("linea") || !fields.contains("es_carpeta") ||
        (!fields.contains("ruta_nfc") && !fields.contains("ruta_original"))) return false;

    std::set<int> seen;
    int queueSize = 0;
    std::string line;
    entries_.reserve(2200);
    while (std::getline(f, line)) {
        if (line.empty() || line == "\r") continue;
        const auto row = parseCsvLine(line);
        if (row.size() != fields.size()) return false;
        auto col = [&](const char* name) -> std::string {
            const auto it = fields.find(name);
            return it == fields.end() ? std::string{} : row[it->second];
        };
        TecResourceEntry e;
        if (!decimal(col("linea"), e.lineNumber) || e.lineNumber < 1 || !seen.insert(e.lineNumber).second)
            return false;
        e.rutaOriginal = col("ruta_original");
        e.rutaNfc = normalizeSpanishNfc(col("ruta_nfc"));
        if (e.rutaNfc.empty()) e.rutaNfc = normalizeSpanishNfc(e.rutaOriginal);
        std::replace(e.rutaNfc.begin(), e.rutaNfc.end(), '\\', '/');
        if (!safeRelative(e.rutaNfc) || (!e.rutaOriginal.empty() && !safeRelative(e.rutaOriginal))) return false;
        e.nombreNfc = normalizeSpanishNfc(col("nombre_nfc"));
        if (e.nombreNfc.empty()) e.nombreNfc = pathToUtf8(utf8ToPath(e.rutaNfc).filename());
        e.extension = toLowerAscii(col("extension"));
        const auto size = col("tamano_bytes");
        if (!size.empty() && !decimal(size, e.sizeBytes)) return false;
        e.areaName = normalizeSpanishNfc(col("area"));
        e.areaCode = col("area_codigo");
        if (e.areaCode.empty()) e.areaCode = e.rutaNfc.substr(0, 2);
        e.curso = normalizeSpanishNfc(col("curso"));
        e.seccion = normalizeSpanishNfc(col("seccion"));
        e.tipo = col("tipo");
        e.herramienta = col("herramienta");
        e.estadoCopia = col("estado_copia");
        e.estadoCatalogo = col("estado_catalogo");
        if (col("es_carpeta") != "0" && col("es_carpeta") != "1") return false;
        e.isFolder = col("es_carpeta") == "1";
        e.inTechnicalQueue = !e.isFolder && col("en_cola") == "1";
        e.sha256Catalog = toLowerAscii(col("sha256_local"));
        if (e.sha256Catalog.size() != 64 || e.sha256Catalog.find_first_not_of("0123456789abcdef") != std::string::npos)
            e.sha256Catalog.clear();
        if (e.inTechnicalQueue) {
            ++queueSize;
            const auto q = queueScores.find(e.lineNumber);
            if (q != queueScores.end()) e.queueScore = q->second;
            else if (summary_.validationQueueStatus == "consistent") summary_.validationQueueStatus = "mismatch";
        }
        entries_.push_back(std::move(e));
    }
    if (f.bad() || entries_.empty()) return false;
    if (summary_.validationQueueStatus == "consistent" && queueScores.size() != static_cast<std::size_t>(queueSize))
        summary_.validationQueueStatus = "mismatch";
    if (summary_.validationQueueStatus != "consistent")
        for (auto& e : entries_) e.queueScore = 0;

    // Cotejar la instantánea antes de incorporar archivos que sólo existen localmente.
    summary_.catalogSummaryStatus = compareSummary(catalogDir / "resumen.json", entries_);
    summary_.loadNotes = "inventario.csv; cola_validacion.csv: " + summary_.validationQueueStatus +
                         "; resumen.json: " + summary_.catalogSummaryStatus + ".";
    return true;
}

bool TecResourceIndex::scanLocalCopy() {
    namespace fs = std::filesystem;
    std::map<std::string, std::size_t> csv;
    int lineNo = 0;
    for (std::size_t i = 0; i < entries_.size(); ++i) {
        const auto& e = entries_[i];
        lineNo = std::max(lineNo, e.lineNumber);
        csv.emplace(pathKey(e.rutaNfc), i);
    }

    // Una sola pasada de metadatos. No se abren 1.700 archivos al desplegar el panel.
    // Las rutas devueltas a QML proceden del disco y nunca directamente del CSV.
    std::error_code ec;
    const fs::path root = fs::canonical(copyRoot_, ec);
    if (ec) return false;
    fs::recursive_directory_iterator it(root, ec), end;
    for (; !ec && it != end; it.increment(ec)) {
        const auto& de = *it;
        const auto raw = de.path().lexically_relative(root);
        std::string rel = pathToUtf8(raw);
        std::replace(rel.begin(), rel.end(), '\\', '/');
        if (rel.starts_with("_") || de.is_symlink(ec)) {
            it.disable_recursion_pending();
            continue;
        }
        const bool folder = de.is_directory(ec);
        if (ec) return false;
        if (folder) {
            const auto real = fs::canonical(de.path(), ec);
            if (ec) return false;
            if (real != de.path()) {
                it.disable_recursion_pending();
                continue;
            }
        } else if (!de.is_regular_file(ec)) {
            continue;
        }
        const std::string nfc = normalizeSpanishNfc(rel);
        const std::string key = pathKey(nfc);
        const auto slash = nfc.find('/');
        const auto top = nfc.substr(0, slash);
        const std::string area = top.size() >= 2 && top[0] == '0' && top[1] >= '1' && top[1] <= '9'
                                     ? top.substr(0, 2) : std::string{};
        if (summary_.loadedFromCatalogCsv && area.empty()) {
            if (folder) it.disable_recursion_pending();
            continue;
        }
        auto pos = csv.find(key);
        bool exported = false;
        if (!folder && pos == csv.end() && key.ends_with(".docx")) {
            // Google Docs aparece sin extensión y con un tamaño nominal en Drive.
            // Sólo vincular su exportación si coincide con la huella del inventario.
            const auto original = csv.find(key.substr(0, key.size() - 5));
            if (original != csv.end()) {
                const auto& src = entries_[original->second];
                if (src.tipo == "documento_google_nativo" && !src.sha256Catalog.empty()) {
                    auto hash = sha256File(de.path());
                    if (hash && *hash == src.sha256Catalog) { pos = original; exported = true; }
                }
            }
        }
        if (folder && (summary_.loadedFromCatalogCsv || pos != csv.end())) continue;
        const auto bytes = folder ? 0 : de.file_size(ec);
        if (ec) return false;
        if (pos != csv.end()) {
            auto& entry = entries_[pos->second];
            if (entry.isFolder || entry.existsOnDisk) continue;
            if (exported) {
                entry.rutaNfc = nfc;
                entry.nombreNfc = normalizeSpanishNfc(pathToUtf8(de.path().filename()));
            }
            if (entry.estadoCopia != "verificada" || entry.sha256Catalog.empty())
                entry.estadoCopia = "local_scan";
            else if (!exported && entry.sizeBytes != bytes)
                entry.estadoCopia = "modificada";
            entry.sizeBytes = bytes;
            entry.extension = toLowerAscii(pathToUtf8(de.path().extension()));
            entry.resolvedDiskPath = pathToUtf8(de.path());
            entry.existsOnDisk = true;
            continue;
        }

        TecResourceEntry e;
        e.lineNumber = ++lineNo;
        e.rutaOriginal = rel;
        e.rutaNfc = nfc;
        e.nombreNfc = normalizeSpanishNfc(pathToUtf8(de.path().filename()));
        e.isFolder = folder;
        e.areaCode = area;
        if (!area.empty()) e.areaName = top;
        if (slash != std::string::npos) {
            const auto second = nfc.find('/', slash + 1);
            if (second != std::string::npos) {
                e.curso = nfc.substr(slash + 1, second - slash - 1);
                const auto third = nfc.find('/', second + 1);
                if (third != std::string::npos) e.seccion = nfc.substr(second + 1, third - second - 1);
            }
        }
        if (area == "07" && e.curso.empty()) e.curso = "Cursos de Servicio";
        if (!folder) {
            e.extension = toLowerAscii(pathToUtf8(de.path().extension()));
            e.sizeBytes = bytes;
            e.tipo = classifyType(e.extension);
            e.herramienta = classifyTool(e.extension);
            e.estadoCopia = "local_scan";
            e.estadoCatalogo = "fuente_inventariada";
            e.resolvedDiskPath = pathToUtf8(de.path());
            e.existsOnDisk = true;
            e.inTechnicalQueue = area != "08" && isTechnicalExtension(e.extension);
        } else {
            e.tipo = "carpeta";
            e.estadoCopia = "sin_cotejo";
            e.estadoCatalogo = "fuente_inventariada";
        }
        entries_.push_back(std::move(e));
    }
    for (auto& e : entries_)
        if (!e.isFolder && !e.existsOnDisk) e.estadoCopia = "ausente";
    return !ec;
}

void TecResourceIndex::rebuildAreaStats() {
    summary_.areas.clear();
    summary_.technicalExtensions.clear();
    summary_.totalEntries = static_cast<int>(entries_.size());
    summary_.totalFiles = 0;
    summary_.totalFolders = 0;
    summary_.technicalQueueCount = 0;
    summary_.verifiedLocalCopies = 0;
    summary_.localFileCount = 0;
    summary_.missingCopies = 0;

    for (const auto& [code, name] : canonicalAreaNames()) {
        TecAreaStats st;
        st.areaCode = code;
        st.areaName = name;
        summary_.areas[code] = std::move(st);
    }

    std::map<std::string, std::set<std::string>> coursesByArea;
    for (const auto& e : entries_) {
        if (e.isFolder) {
            summary_.totalFolders++;
        } else {
            summary_.totalFiles++;
            if (e.existsOnDisk) {
                summary_.localFileCount++;
                if (e.estadoCopia == "verificada") summary_.verifiedLocalCopies++;
            } else {
                summary_.missingCopies++;
            }
        }
        if (e.inTechnicalQueue) {
            summary_.technicalQueueCount++;
            if (!e.extension.empty()) {
                summary_.technicalExtensions[e.extension]++;
            }
        }
        auto it = summary_.areas.find(e.areaCode);
        if (it != summary_.areas.end()) {
            it->second.totalEntries++;
            if (!e.isFolder) {
                it->second.fileCount++;
                if (e.existsOnDisk) {
                    it->second.localFileCount++;
                }
                if (!e.extension.empty()) {
                    it->second.byExtension[e.extension]++;
                }
            }
            if (e.inTechnicalQueue) {
                it->second.technicalQueueCount++;
            }
            if (!e.curso.empty()) {
                coursesByArea[e.areaCode].insert(e.curso);
            }
        }
    }
    for (auto& [code, st] : summary_.areas) {
        if (auto cit = coursesByArea.find(code); cit != coursesByArea.end()) {
            st.courses.assign(cit->second.begin(), cit->second.end());
        }
    }
}

std::vector<TecResourceEntry> TecResourceIndex::query(const std::string& areaCode,
                                                      const std::string& course,
                                                      const std::string& extension,
                                                      const std::string& search,
                                                      bool technicalOnly,
                                                      std::size_t maxResults) const {
    std::vector<TecResourceEntry> out;
    if (!summary_.available || maxResults == 0) return out;
    auto area = courseKey(areaCode), selectedCourse = courseKey(course), extLow = courseKey(extension);
    if (area == "all") area.clear();
    if (selectedCourse == "all") selectedCourse.clear();
    if (!extLow.empty() && extLow.front() != '.') extLow.insert(extLow.begin(), '.');
    const auto searchLow = courseKey(search);
    const auto* audited = auditedDriveCourse(selectedCourse);
    const auto aliases = courseAliasesByArea(area, selectedCourse, audited);
    const bool courseIsAlias = selectedCourse.starts_with("recurso-");
    out.reserve(std::min<std::size_t>(maxResults, 256));
    for (const auto& e : entries_) {
        if (e.isFolder) continue;
        if (!area.empty() && e.areaCode != area) continue;
        if (technicalOnly && (e.areaCode == "08" || (!e.inTechnicalQueue && !isTechnicalExtension(e.extension)))) continue;
        if (!extLow.empty() && e.extension != extLow) continue;
        if (!selectedCourse.empty()) {
            if (courseIsAlias) {
                if (e.curso.empty() || publicResourceName(e.curso) != selectedCourse) continue;
            } else {
                const auto entryCourse = courseKey(e.curso);
                const auto inArea = aliases.find(e.areaCode);
                if ((audited || selectedCourse != entryCourse) &&
                    (inArea == aliases.end() || !inArea->second.contains(entryCourse))) continue;
            }
        }
        if (!searchLow.empty()) {
            const auto hay = courseKey(e.rutaNfc + " " + e.curso + " " + e.herramienta);
            if (hay.find(searchLow) == std::string::npos &&
                !(searchLow.starts_with("recurso-") && publicResourceName(e.rutaNfc) == searchLow)) continue;
        }
        out.push_back(e);
        if (out.size() >= maxResults) break;
    }
    return out;
}

std::expected<TecFileProvenance, std::string> TecResourceIndex::computeProvenance(
    const std::string& relOrAbsPath) const {
    std::filesystem::path target;
    std::error_code ec;
    const std::filesystem::path asDirect = utf8ToPath(relOrAbsPath);
    if (asDirect.is_absolute() && std::filesystem::is_regular_file(asDirect, ec)) {
        target = asDirect;
    } else if (auto resolved = resolveOnDisk(relOrAbsPath)) {
        target = *resolved;
    } else {
        return std::unexpected("Archivo no encontrado en disco: " + relOrAbsPath);
    }

    const auto bytes = std::filesystem::file_size(target, ec);
    if (ec) return std::unexpected("No se pudo comprobar el tamaño del archivo.");
    const auto modified = std::filesystem::last_write_time(target, ec);
    if (ec) return std::unexpected("No se pudo comprobar la fecha del archivo.");
    auto hashRes = sha256File(target);
    if (!hashRes) {
        return std::unexpected(hashRes.error());
    }

    TecFileProvenance prov;
    prov.resolvedPath = pathToUtf8(target);
    if (std::filesystem::file_size(target, ec) != bytes || ec ||
        std::filesystem::last_write_time(target, ec) != modified || ec)
        return std::unexpected("El archivo cambió durante la lectura; repita la importación.");
    prov.bytes = bytes;
    prov.sha256 = *hashRes;
    prov.timestampUtc = currentUtcIso8601();
    prov.existsOnDisk = true;

    if (!copyRoot_.empty()) {
        const auto rel = std::filesystem::relative(target, copyRoot_, ec);
        if (!ec && !rel.empty() && *rel.begin() != "..") {
            std::string r = pathToUtf8(rel);
            std::replace(r.begin(), r.end(), '\\', '/');
            prov.rutaNfc = normalizeSpanishNfc(r);
        }
    }
    if (prov.rutaNfc.empty()) {
        // Archivo local elegido fuera del corpus: sin ruta de usuario ni curso inventado.
        prov.rutaNfc = normalizeSpanishNfc(pathToUtf8(target.filename()));
        return prov;
    }

    const std::string keyLow = toLowerAscii(prov.rutaNfc);
    for (const auto& e : entries_) {
        if (!e.isFolder && toLowerAscii(e.rutaNfc) == keyLow) {
            prov.areaCode = e.areaCode;
            prov.curso = e.curso;
            prov.seccion = e.seccion;
            if (!e.sha256Catalog.empty()) prov.catalogHashMatch = e.sha256Catalog == prov.sha256;
            break;
        }
    }
    if (prov.areaCode.empty() && prov.rutaNfc.size() >= 2 &&
        std::isdigit(static_cast<unsigned char>(prov.rutaNfc[0])) &&
        std::isdigit(static_cast<unsigned char>(prov.rutaNfc[1]))) {
        prov.areaCode = prov.rutaNfc.substr(0, 2);
    }
    return prov;
}

std::string TecResourceIndex::summaryToJson(bool sanitizeNames) const {
    std::ostringstream os;
    os << "{"
       << "\"available\":" << (summary_.available ? "true" : "false") << ","
       << "\"loadedFromCatalogCsv\":" << (summary_.loadedFromCatalogCsv ? "true" : "false") << ","
       << "\"driveRootPath\":\"" << (sanitizeNames ? "" : jsonEsc(summary_.driveRootPath)) << "\","
       << "\"copyRootPath\":\"" << (sanitizeNames ? "" : jsonEsc(summary_.copyRootPath)) << "\","
       << "\"catalogSummaryStatus\":\"" << summary_.catalogSummaryStatus << "\","
       << "\"validationQueueStatus\":\"" << summary_.validationQueueStatus << "\","
       << "\"totalEntries\":" << summary_.totalEntries << ","
       << "\"totalFiles\":" << summary_.totalFiles << ","
       << "\"totalFolders\":" << summary_.totalFolders << ","
       << "\"technicalQueueCount\":" << summary_.technicalQueueCount << ","
       << "\"verifiedLocalCopies\":" << summary_.verifiedLocalCopies << ","
       << "\"localFileCount\":" << summary_.localFileCount << ","
       << "\"missingCopies\":" << summary_.missingCopies << ","
       << "\"loadNotes\":\"" << jsonEsc(summary_.loadNotes) << "\","
       << "\"areas\":[";
    bool firstArea = true;
    for (const auto& [code, st] : summary_.areas) {
        if (!firstArea) os << ",";
        firstArea = false;
        os << "{"
           << "\"areaCode\":\"" << jsonEsc(st.areaCode) << "\","
           << "\"areaName\":\"" << jsonEsc(st.areaName) << "\","
           << "\"totalEntries\":" << st.totalEntries << ","
           << "\"fileCount\":" << st.fileCount << ","
           << "\"localFileCount\":" << st.localFileCount << ","
           << "\"technicalQueueCount\":" << st.technicalQueueCount << ","
           << "\"courses\":[";
        for (std::size_t i = 0; i < st.courses.size(); ++i) {
            if (i) os << ",";
            os << "\"" << jsonEsc(sanitizeNames ? publicResourceName(st.courses[i]) : st.courses[i]) << "\"";
        }
        os << "]}";
    }
    os << "],\"softwareCompat\":" << softwareCompatArrayToJson() << "}";
    return os.str();
}

std::string TecResourceIndex::queryToJson(const std::string& areaCode,
                                          const std::string& course,
                                          const std::string& extension,
                                          const std::string& search,
                                          bool technicalOnly,
                                          bool sanitizeNames,
                                          std::size_t maxResults) const {
    const auto items = query(areaCode, course, extension, search, technicalOnly, maxResults);
    std::ostringstream os;
    os << "{\"count\":" << items.size() << ",\"entries\":[";
    for (std::size_t i = 0; i < items.size(); ++i) {
        if (i) os << ",";
        const auto& e = items[i];
        const std::string dispName = sanitizeNames ? publicResourceName(e.rutaNfc) : e.nombreNfc;
        const std::string dispPath = sanitizeNames ? dispName : e.rutaNfc;
        const auto area = summary_.areas.find(e.areaCode);
        const std::string displayArea = !sanitizeNames ? e.areaName :
                                        area == summary_.areas.end() ? "" : area->second.areaName;
        os << "{"
           << "\"areaCode\":\"" << jsonEsc(area == summary_.areas.end() ? "" : e.areaCode) << "\","
           << "\"areaName\":\"" << jsonEsc(displayArea) << "\","
           << "\"curso\":\"" << jsonEsc(sanitizeNames ? publicResourceName(e.curso) : e.curso) << "\","
           << "\"seccion\":\"" << jsonEsc(sanitizeNames ? publicResourceName(e.seccion) : e.seccion) << "\","
           << "\"name\":\"" << jsonEsc(dispName) << "\","
           << "\"rutaNfc\":\"" << jsonEsc(dispPath) << "\","
           << "\"extension\":\"" << jsonEsc(e.extension) << "\","
           << "\"sizeBytes\":" << e.sizeBytes << ","
           << "\"tipo\":\"" << jsonEsc(e.tipo) << "\","
           << "\"herramienta\":\"" << jsonEsc(e.herramienta) << "\","
           << "\"estadoCopia\":\"" << jsonEsc(e.estadoCopia) << "\","
           << "\"existsOnDisk\":" << (e.existsOnDisk ? "true" : "false") << ","
           << "\"queueScore\":" << e.queueScore << ","
           << "\"inTechnicalQueue\":" << (e.inTechnicalQueue ? "true" : "false") << ","
           << "\"sha256Catalog\":\"" << jsonEsc(e.sha256Catalog) << "\""
           << "}";
    }
    os << "]}";
    return os.str();
}

} // namespace lab::curriculum
