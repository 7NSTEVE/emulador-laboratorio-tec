#include "project/universal_project_ir.h"

#include "curriculum/json_text.h"
#include "curriculum/sha256.h"
#include "digital/vcd_parser.h"
#include "digital/verilog_runner.h"
#include "importers/compressed_detail.h"
#include "importers/f3d_importer.h"
#include "importers/ggb_importer.h"
#include "importers/matlab_subset.h"
#include "importers/ms14_importer.h"
#include "importers/pdsprj_importer.h"
#include "importers/slx_importer.h"
#include "importers/stl_inspector.h"
#include "importers/universal_format_importers.h"
#include "importers/zip_inflate.h"
#include "mcu/riscv_cpu.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iomanip>
#include <limits>
#include <locale>
#include <optional>
#include <set>
#include <sstream>

namespace lab::project {
namespace {

std::string toLower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string hexBytes(std::span<const std::uint8_t> data, std::size_t maxLen = 16) {
    static constexpr char kHex[] = "0123456789abcdef";
    const std::size_t n = std::min(data.size(), maxLen);
    std::string out;
    out.reserve(n * 2);
    for (std::size_t i = 0; i < n; ++i) {
        out.push_back(kHex[(data[i] >> 4) & 0xF]);
        out.push_back(kHex[data[i] & 0xF]);
    }
    return out;
}

void setLevelsUpTo(CompatibilityLevelReport& rep, int maxLvl,
                   std::initializer_list<int> extra = {}) {
    rep.levels.fill(false);
    // Inspection alone does not run an independent, versioned vendor oracle.
    for (int i = 1; i <= maxLvl && i <= 8; ++i) rep.levels[static_cast<std::size_t>(i - 1)] = true;
    for (int k : extra) {
        if (k >= 1 && k <= 8) rep.levels[static_cast<std::size_t>(k - 1)] = true;
    }
    int highest = 0;
    for (int i = 0; i < 9; ++i) {
        if (!rep.levels[static_cast<std::size_t>(i)]) break;
        highest = i + 1;
    }
    rep.highestVerifiedLevel = highest;
}

// Parser JSON ligero dedicado para round-trip de UniversalProject (sin dependencias Qt)
class MiniJson {
public:
    enum class Kind { Null, Bool, Number, String, Array, Object };
    Kind kind = Kind::Null;
    bool bval = false;
    double nval = 0.0;
    std::string sval;
    std::vector<MiniJson> arr;
    std::map<std::string, MiniJson> obj;

    const MiniJson* get(const std::string& k) const {
        if (kind != Kind::Object) return nullptr;
        auto it = obj.find(k);
        return (it == obj.end()) ? nullptr : &it->second;
    }
    std::string str(const std::string& k, const std::string& def = {}) const {
        auto* v = get(k);
        return (v && v->kind == Kind::String) ? v->sval : def;
    }
    double num(const std::string& k, double def = 0.0) const {
        auto* v = get(k);
        return (v && v->kind == Kind::Number) ? v->nval : def;
    }
    std::optional<std::uint64_t> u64(const std::string& k) const {
        const auto* v = get(k);
        if (!v) return std::uint64_t{0};
        if (v->kind != Kind::Number) return std::nullopt;
        std::uint64_t n = 0;
        const auto* first = v->sval.data();
        const auto* last = first + v->sval.size();
        const auto r = std::from_chars(first, last, n);
        if (r.ec != std::errc{} || r.ptr != last) return std::nullopt;
        return n;
    }
    bool flag(const std::string& k, bool def = false) const {
        auto* v = get(k);
        return (v && v->kind == Kind::Bool) ? v->bval : def;
    }
};

class MiniJsonParser {
public:
    explicit MiniJsonParser(std::string_view s) : s_(s) {}
    std::expected<MiniJson, std::string> parse() {
        skip();
        auto r = parseVal();
        if (!r) return r;
        skip();
        if (pos_ != s_.size()) return std::unexpected("Trailing characters in JSON");
        return r;
    }
private:
    std::string_view s_;
    std::size_t pos_ = 0;

    void skip() {
        while (pos_ < s_.size() && std::isspace(static_cast<unsigned char>(s_[pos_]))) ++pos_;
    }

    std::expected<std::string, std::string> parseStr() {
        if (pos_ >= s_.size() || s_[pos_] != '"') return std::unexpected("Expected '\"'");
        ++pos_;
        std::string out;
        while (pos_ < s_.size()) {
            char c = s_[pos_++];
            if (c == '"') return out;
            if (c == '\\') {
                if (pos_ >= s_.size()) return std::unexpected("Unterminated escape");
                char e = s_[pos_++];
                switch (e) {
                    case '"': out.push_back('"'); break;
                    case '\\': out.push_back('\\'); break;
                    case '/': out.push_back('/'); break;
                    case 'n': out.push_back('\n'); break;
                    case 'r': out.push_back('\r'); break;
                    case 't': out.push_back('\t'); break;
                    case 'b': out.push_back('\b'); break;
                    case 'f': out.push_back('\f'); break;
                    case 'u': {
                        if (pos_ + 4 > s_.size()) return std::unexpected("Bad \\u escape");
                        unsigned code = 0;
                        for (int i = 0; i < 4; ++i) {
                            char h = s_[pos_++];
                            code <<= 4;
                            if (h >= '0' && h <= '9') code |= static_cast<unsigned>(h - '0');
                            else if (h >= 'a' && h <= 'f') code |= static_cast<unsigned>(10 + h - 'a');
                            else if (h >= 'A' && h <= 'F') code |= static_cast<unsigned>(10 + h - 'A');
                        }
                        if (code < 0x80) out.push_back(static_cast<char>(code));
                        else out.push_back('?');
                        break;
                    }
                    default: out.push_back(e); break;
                }
            } else {
                out.push_back(c);
            }
        }
        return std::unexpected("Unterminated string");
    }

    std::expected<MiniJson, std::string> parseVal() {
        skip();
        if (pos_ >= s_.size()) return std::unexpected("Unexpected EOF");
        char c = s_[pos_];
        if (c == '"') {
            auto st = parseStr();
            if (!st) return std::unexpected(st.error());
            MiniJson j; j.kind = MiniJson::Kind::String; j.sval = std::move(*st);
            return j;
        }
        if (c == '{') {
            ++pos_;
            MiniJson j; j.kind = MiniJson::Kind::Object;
            skip();
            if (pos_ < s_.size() && s_[pos_] == '}') { ++pos_; return j; }
            while (pos_ < s_.size()) {
                skip();
                auto k = parseStr();
                if (!k) return std::unexpected(k.error());
                skip();
                if (pos_ >= s_.size() || s_[pos_] != ':') return std::unexpected("Expected ':'");
                ++pos_;
                auto v = parseVal();
                if (!v) return std::unexpected(v.error());
                j.obj[std::move(*k)] = std::move(*v);
                skip();
                if (pos_ < s_.size() && s_[pos_] == ',') { ++pos_; continue; }
                if (pos_ < s_.size() && s_[pos_] == '}') { ++pos_; return j; }
                return std::unexpected("Expected ',' or '}'");
            }
            return std::unexpected("Unterminated object");
        }
        if (c == '[') {
            ++pos_;
            MiniJson j; j.kind = MiniJson::Kind::Array;
            skip();
            if (pos_ < s_.size() && s_[pos_] == ']') { ++pos_; return j; }
            while (pos_ < s_.size()) {
                auto v = parseVal();
                if (!v) return std::unexpected(v.error());
                j.arr.push_back(std::move(*v));
                skip();
                if (pos_ < s_.size() && s_[pos_] == ',') { ++pos_; continue; }
                if (pos_ < s_.size() && s_[pos_] == ']') { ++pos_; return j; }
                return std::unexpected("Expected ',' or ']'");
            }
            return std::unexpected("Unterminated array");
        }
        if (s_.substr(pos_, 4) == "true") { pos_ += 4; MiniJson j; j.kind = MiniJson::Kind::Bool; j.bval = true; return j; }
        if (s_.substr(pos_, 5) == "false") { pos_ += 5; MiniJson j; j.kind = MiniJson::Kind::Bool; j.bval = false; return j; }
        if (s_.substr(pos_, 4) == "null") { pos_ += 4; return MiniJson{}; }
        if (c == '-' || std::isdigit(static_cast<unsigned char>(c))) {
            std::size_t st = pos_;
            if (s_[pos_] == '-') ++pos_;
            while (pos_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[pos_]))) ++pos_;
            if (pos_ < s_.size() && s_[pos_] == '.') {
                ++pos_;
                while (pos_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[pos_]))) ++pos_;
            }
            if (pos_ < s_.size() && (s_[pos_] == 'e' || s_[pos_] == 'E')) {
                ++pos_;
                if (pos_ < s_.size() && (s_[pos_] == '+' || s_[pos_] == '-')) ++pos_;
                while (pos_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[pos_]))) ++pos_;
            }
            MiniJson j; j.kind = MiniJson::Kind::Number;
            j.sval = std::string(s_.substr(st, pos_ - st));
            const char* first = j.sval.data();
            const char* last = first + j.sval.size();
            const auto r = std::from_chars(first, last, j.nval, std::chars_format::general);
            if (r.ec != std::errc{} || r.ptr != last || !std::isfinite(j.nval))
                return std::unexpected("Invalid number");
            return j;
        }
        return std::unexpected("Unexpected token in JSON");
    }
};

} // namespace

SniffResult sniffFileMagic(std::span<const std::uint8_t> head, const std::string& fileNameHint) {
    const std::string base = toLower(std::filesystem::path(fileNameHint).filename().string());
    const std::string ext = toLower(std::filesystem::path(fileNameHint).extension().string());

    // 1. Inspección de cabeceras mágicas (tiene prioridad sobre extensiones engañosas como suma_tb.exe)
    if (head.size() >= 4 && head[0] == 0x7F && head[1] == 'E' && head[2] == 'L' && head[3] == 'F') {
        return {"elf_binary", "binary_executable", "P1", (head.size() > 4 && head[4] == 2) ? "ELF64" : "ELF32"};
    }
    if (head.size() >= 16 && head[0] == '#' && head[1] == '!') {
        std::string h(reinterpret_cast<const char*>(head.data()), std::min<std::size_t>(head.size(), 120));
        if (h.find("vvp") != std::string::npos || h.find(":ivl_version") != std::string::npos) {
            return {"iverilog_vvp", "hdl_simulation", "P0", "Icarus Verilog VVP script"};
        }
    }
    if (head.size() >= 6 && head[0] == '7' && head[1] == 'z' && head[2] == 0xBC && head[3] == 0xAF) {
        return {"archive_7z", "archive_container", "P1", "7-Zip container"};
    }
    if (head.size() >= 5 && std::memcmp(head.data(), "%PDF-", 5) == 0) {
        return {"pdf_document", "academic_document", "P2", "PDF"};
    }
    if (head.size() >= 8 && head[4] == 'B' && head[5] == 'u' && head[6] == 'd' && head[7] == '1') {
        return {"macos_ds_store", "os_metadata", "P2", "macOS Finder metadata"};
    }

    // 2. Formatos de ingeniería por extensión + validación de firma
    if (ext == ".ms14" || ext == ".ms13" || ext == ".ms12" || ext == ".ms11" || ext == ".ms10")
        return {"multisim_ms14", "circuit_simulation", "P0", "NI Multisim"};
    if (ext == ".pdsprj") return {"proteus_pdsprj", "circuit_simulation", "P0", "Proteus Design Suite"};
    if (ext == ".slx") return {"simulink_slx", "control_simulation", "P0", "Simulink Model Package"};
    if (ext == ".m") return {"matlab_script", "math_control", "P0", "MATLAB/Octave script"};
    if (ext == ".mat") return {"matlab_mat", "math_control", "P0", "MATLAB Level-5 MAT binary"};
    if (ext == ".asv") return {"matlab_autosave", "math_control", "P2", "MATLAB autosave"};
    if (ext == ".ggb") return {"geogebra_ggb", "math_dynamic", "P1", "GeoGebra dynamic construction"};
    if (ext == ".f3d" || ext == ".f3z") return {"fusion360_f3d", "cad_3d", "P1", "Fusion 360 CAD archive"};
    if (ext == ".stl") return {"mesh_stl", "cad_3d", "P1", "STL 3D mesh"};
    if (ext == ".obj") return {"mesh_obj", "cad_3d", "P1", "Wavefront OBJ 3D mesh"};
    if (ext == ".ply") return {"mesh_ply", "cad_3d", "P1", "Polygon PLY 3D mesh"};
    if (ext == ".kicad_sch") return {"kicad_sch", "circuit_simulation", "P1", "KiCad S-Expression schematic"};
    if (ext == ".kicad_pcb") return {"kicad_pcb", "pcb_layout", "P1", "KiCad S-Expression PCB"};
    if (ext == ".asc") return {"ltspice_asc", "circuit_simulation", "P1", "LTspice schematic"};
    if (ext == ".raw") return {"ltspice_raw", "circuit_simulation", "P1", "LTspice RAW waveform"};
    if (ext == ".asy") return {"ltspice_asy", "circuit_simulation", "P1", "LTspice symbol"};
    if (ext == ".cir" || ext == ".sp" || ext == ".spi" || ext == ".net")
        return {"spice_netlist", "circuit_simulation", "P1", "SPICE netlist"};
    if (ext == ".gbr" || ext == ".gtl" || ext == ".gbl" || ext == ".gts" || ext == ".gbs" || ext == ".gko")
        return {"gerber_rs274x", "pcb_fabrication", "P2", "Gerber RS-274X artwork"};
    if (ext == ".drl" || ext == ".xln")
        return {"excellon_drill", "pcb_fabrication", "P2", "Excellon NC drill"};
    if (ext == ".vhd" || ext == ".vhdl")
        return {"vhdl_hdl", "digital_hdl", "P2", "VHDL hardware description"};
    if (ext == ".brd" || ext == ".sch") {
        std::string h(reinterpret_cast<const char*>(head.data()), std::min<std::size_t>(head.size(), 128));
        if (h.find("<Qucs Schematic") != std::string::npos)
            return {"qucs_sch", "circuit_simulation", "P2", "Qucs/Qucs-S schematic"};
        if (h.find("<eagle") != std::string::npos || h.find("<?xml") != std::string::npos)
            return {"eagle_xml", "pcb_layout", "P2", "EAGLE XML schematic/board"};
    }
    if (ext.size() >= 4 && ext[0] == '.' && ext[1] == 's' && ext.back() == 'p') {
        const std::string mid = ext.substr(2, ext.size() - 3);
        const bool numeric = !mid.empty() && std::all_of(mid.begin(), mid.end(), [](unsigned char ch) {
            return std::isdigit(ch) != 0;
        });
        if (numeric || mid == "n")
            return {"rf_touchstone", "rf_em", "P1", "Touchstone S-parameters"};
    }
    if (ext == ".v" || ext == ".sv") return {"verilog_hdl", "digital_hdl", "P0", "Verilog HDL"};
    if (ext == ".vcd") return {"waveform_vcd", "digital_hdl", "P0", "IEEE 1364 VCD"};
    if (ext == ".ino" || ext == ".pde") return {"arduino_sketch", "mcu_firmware", "P0", "Arduino/Processing sketch"};
    if (ext == ".hex") return {"intel_hex", "mcu_firmware", "P0", "Intel HEX firmware"};
    if (ext == ".asm" || ext == ".s") return {"riscv_assembly", "mcu_firmware", "P0", "Assembly source"};
    if (ext == ".c") return {"source_c", "programming", "P0", "C source"};
    if (ext == ".cpp" || ext == ".cc") return {"source_cpp", "programming", "P0", "C++ source"};
    if (ext == ".h" || ext == ".hpp") return {"source_header", "programming", "P0", "C/C++ header"};
    if (ext == ".py") return {"source_python", "programming", "P1", "Python source"};
    if (ext == ".jar") return {"java_jar", "archive_container", "P2", "Java JAR archive"};
    if (ext == ".zip") return {"archive_zip", "archive_container", "P2", "ZIP archive"};
    if (ext == ".docx") return {"ooxml_docx", "academic_document", "P2", "Microsoft Word OOXML"};
    if (ext == ".pptx") return {"ooxml_pptx", "academic_document", "P2", "Microsoft PowerPoint OOXML"};
    if (ext == ".xlsx") return {"ooxml_xlsx", "academic_document", "P2", "Microsoft Excel OOXML"};
    if (ext == ".pdf") return {"pdf_document", "academic_document", "P2", "PDF document"};
    if (ext == ".png") return {"image_png", "multimedia", "P2", "PNG image"};
    if (ext == ".jpg" || ext == ".jpeg" || ext == ".jfif") return {"image_jpeg", "multimedia", "P2", "JPEG image"};
    if (ext == ".bmp") return {"image_bmp", "multimedia", "P2", "BMP image"};
    if (ext == ".gif") return {"image_gif", "multimedia", "P2", "GIF image"};
    if (ext == ".mp4") return {"video_mp4", "multimedia", "P2", "MP4 video"};
    if (ext == ".mp3") return {"audio_mp3", "multimedia", "P2", "MP3 audio"};
    if (ext == ".txt") return {"text_plain", "academic_document", "P2", "Plain text"};
    if (ext == ".md") return {"text_markdown", "academic_document", "P2", "Markdown"};
    if (ext == ".json") return {"config_json", "config_data", "P2", "JSON data"};
    if (ext == ".properties") return {"config_properties", "config_data", "P2", "Properties config"};
    if (ext == ".sh") return {"shell_script", "programming", "P2", "Shell script"};
    if (ext == ".exe") return {"pe_executable", "binary_executable", "P2", "Executable binary"};
    if (ext == ".ds_store" || base == ".ds_store") return {"macos_ds_store", "os_metadata", "P2", "macOS Finder metadata"};
    if (base == "makefile") return {"build_makefile", "programming", "P0", "GNU Makefile"};
    if (base == "compile_command") return {"build_recipe", "programming", "P1", "Build command recipe"};
    if (base == "code_complete") return {"disassembly_listing", "mcu_firmware", "P1", "RISC-V disassembly listing"};

    if (head.size() >= 2 && head[0] == 'M' && head[1] == 'Z') return {"pe_executable", "binary_executable", "P2", "PE binary"};
    if (head.size() >= 4 && head[0] == 'P' && head[1] == 'K' && head[2] == 3 && head[3] == 4) {
        return {"archive_zip", "archive_container", "P2", "ZIP container"};
    }
    return {"generic_data", "other", "P2", "Unclassified data"};
}

UniversalProject inspectBytesToUniversalProject(std::span<const std::uint8_t> data,
                                                const std::string& fileNameHint,
                                                const std::filesystem::path& sourcePathHint) {
    UniversalProject p;
    p.projectName = std::filesystem::path(fileNameHint).filename().string();
    if (!sourcePathHint.empty()) {
        auto u8 = sourcePathHint.u8string();
        p.sourcePath.assign(reinterpret_cast<const char*>(u8.data()), u8.size());
    } else {
        p.sourcePath = fileNameHint;
    }
    p.sourceExtension = toLower(std::filesystem::path(fileNameHint).extension().string());
    p.rootSizeBytes = data.size();
    p.rootSha256 = curriculum::Sha256::hashBytes(data);
    p.magicHex = hexBytes(data, 16);

    const auto sniff = sniffFileMagic(data, fileNameHint);
    p.detectedFormat = sniff.formatId;
    p.category = sniff.category;
    p.priority = sniff.priority;
    p.metadata["sniff_detail"] = sniff.detail;

    // 1. Multisim .ms14
    if (p.detectedFormat == "multisim_ms14") {
        const auto ms = importers::importMs14Bytes(data);
        p.ok = ms.ok;
        p.error = ms.error;
        p.formatVersion = "Schema67/14.0";
        p.metadata["xml_bytes"] = std::to_string(ms.xmlBytes);
        p.metadata["mapped_count"] = std::to_string(ms.mapped.size());
        p.metadata["unsupported_count"] = std::to_string(ms.unsupported.size());
        // Port order is significant (e.g. R1 can be stored as 2,1). Keep raw CiIDs
        // even when several source nodes share the same electrical name, e.g. 0.
        struct Incidence {
            std::size_t owners = 0;
            std::vector<std::string> nodes;
        };
        std::map<std::string, Incidence> links;
        for (const auto& [cid, comp] : ms.components)
            for (const auto& pid : comp.ports) ++links[pid].owners;
        for (const auto& [nid, node] : ms.nodes)
            for (const auto& pid : node.ports) links[pid].nodes.push_back(nid);
        std::size_t connected = 0, open = 0, unresolved = 0;
        const std::set<std::string> mapped(ms.mapped.begin(), ms.mapped.end());
        for (const auto& [cid, comp] : ms.components) {
            std::vector<std::string> pins;
            std::map<std::string, std::string> attrs{{"ms14_id", cid}, {"circuit", comp.circuit}};
            for (const auto& pid : comp.ports) {
                const auto key = "pin." + std::to_string(pins.size()) + ".";
                attrs[key + "ci_id"] = pid;
                const auto it = ms.pins.find(pid);
                const auto& link = links.at(pid);
                std::string name = pid, net;
                if (it != ms.pins.end() && it->second.component == cid && link.owners == 1) {
                    const auto& pin = it->second;
                    if (!pin.name.empty()) name = pin.name;
                    attrs[key + "name"] = pin.name;
                    if (pin.nodes.empty() && link.nodes.empty()) {
                        net = "NC";
                        ++open;
                    } else if (pin.nodes.size() == 1 && pin.nodes == link.nodes) {
                        attrs[key + "ci_node"] = pin.nodes.front();
                        net = ms.nodes.at(pin.nodes.front()).net;
                        ++connected;
                    } else {
                        // Preserve broken edges without connecting the pin by guesswork.
                        attrs[key + "source_nodes"] = curriculum::detail::array(pin.nodes, curriculum::detail::q);
                        attrs[key + "reverse_nodes"] = curriculum::detail::array(link.nodes, curriculum::detail::q);
                    }
                }
                if (net.empty()) { net = "UNRESOLVED"; ++unresolved; }
                attrs[key + "net"] = net;
                pins.push_back(name + "=" + net);
            }
            if (mapped.contains(cid)) {
                EditableElement el;
                el.id = comp.ref.empty() ? cid : comp.ref;
                el.domain = "circuit";
                el.kind = comp.family;
                if (comp.valueSI) { el.value = *comp.valueSI; el.hasNumericValue = true; }
                el.pins = std::move(pins);
                el.params = std::move(attrs);
                el.params["part"] = comp.part;
                el.params["display_value"] = comp.displayValue;
                el.params["mapping"] = comp.mapping;
                p.elements.push_back(std::move(el));
            } else {
                PreservedUnsupportedElement u;
                u.sourceId = comp.ref.empty() ? cid : comp.ref;
                u.sourceType = comp.family + "/" + comp.part;
                u.reason = comp.mapping;
                u.rawAttributes = std::move(attrs);
                u.rawAttributes["display_value"] = comp.displayValue;
                p.unsupportedElements.push_back(std::move(u));
            }
        }
        for (const auto& [nid, nd] : ms.nodes) p.nets.push_back(nd.net.empty() ? nd.name : nd.net);
        p.warnings = ms.warnings;
        p.metadata["ms14_reciprocal_ports"] = std::to_string(connected);
        p.metadata["ms14_open_ports"] = std::to_string(open);
        p.metadata["ms14_unresolved_ports"] = std::to_string(unresolved);
        if (unresolved) p.warnings.push_back("MS14: puertos ambiguos conservados sin crear conexiones.");
        if (!ms.ok) { setLevelsUpTo(p.compatibility, 1); return p; }
        setLevelsUpTo(p.compatibility, connected && !unresolved ? 3 : 2, {7,8});
        p.compatibility.evidence.push_back("PKWARE BLAST XML + CiPort/CiNode; exportacion y relectura del IR, no simulacion del proyecto completo.");
        p.compatibility.gaps.push_back("L9: paridad completa Multisim en subcircuitos/instrumentos virtuales no mapeados (" +
                                       std::to_string(ms.unsupported.size()) + " componentes preservados sin perdida)");
        return p;
    }

    // 2. Proteus .pdsprj (decodificación binaria real ROOT.CDB + ROOT.DSN + DigitalCircuit)
    if (p.detectedFormat == "proteus_pdsprj") {
        const auto pd = importers::importPdsprjBytes(data, p.projectName);
        p.ok = pd.ok;
        p.error = pd.error;
        p.formatVersion = pd.release + "/" + pd.fileVer;
        p.metadata["binary_decoded"] = pd.binaryDecoded ? "true" : "false";
        p.metadata["cdb_profile"] = pd.cdbProfile;
        p.metadata["sheet_name"] = pd.sheetName;
        p.metadata["part_count"] = std::to_string(pd.parts.size());
        p.metadata["instance_count"] = std::to_string(pd.instances.size());
        p.metadata["wire_count"] = std::to_string(pd.wires.size());
        p.metadata["bad_endpoint_count"] = std::to_string(pd.badEndpointCount);
        p.metadata["decoded_digital_simulated"] = pd.decodedDigitalSimulated ? "true" : "false";
        p.metadata["provenance"] = pd.twinProvenance;
        if (pd.binaryDecoded) {
            p.metadata["connectivity"] = "dsn_explicit_junctions";
            p.metadata["explicit_net_count"] = std::to_string(pd.explicitNets.size());
            p.metadata["candidate_net_count"] = std::to_string(pd.candidateNets.size());
            p.metadata["unassigned_pin_count"] = std::to_string(pd.unassignedPinCount);
            // Retain the label hypothesis separately, including nets without terminals.
            for (const auto& [offset, wire] : pd.wires) {
                p.metadata["pds_candidate." + wire.explicitNet] = wire.mergedNet;
                if (!wire.label.empty()) p.metadata["pds_wire_label." + std::to_string(offset)] = wire.label;
            }
        }
        p.metadata["pds_member_identity_complete"] = pd.memberIdentityComplete ? "true" : "false";
        p.metadata["pds_member_payloads"] = "original_container_required";
        for (const auto& member : pd.archiveMembers) {
            EmbeddedEntry e;
            e.path = member.path;
            e.sizeBytes = member.sizeBytes;
            e.compressedBytes = member.compressedBytes;
            e.compressionMethod = member.compressionMethod;
            e.sha256 = member.sha256;
            e.role = member.path == "PROJECT.XML" ? "project_metadata"
                   : member.path == "SCRIPTS/PWRRAILS.DAT" ? "power_rail_metadata"
                   : (member.path == "ROOT.CDB" || member.path == "ROOT.DSN") ? "schematic_binary"
                   : member.path.ends_with('/') ? "directory" : "opaque_member";
            // Even a framed DSN still contains bytes beyond our decoded
            // projection. Its hash references the original, not a substitute.
            e.opaque = e.sha256.empty() || e.role == "opaque_member" || e.role == "schematic_binary";
            p.entries.push_back(std::move(e));
        }
        for (const auto& scr : pd.scripts) {
            const auto target = "SCRIPTS/" + scr;
            const auto member = std::find_if(pd.archiveMembers.begin(), pd.archiveMembers.end(),
                                            [&](const auto& m) { return m.path == target; });
            const bool verified = member != pd.archiveMembers.end() && !member->sha256.empty();
            p.dependencies.push_back({"PROJECT.XML", target, "proteus_script", verified,
                                      verified ? "bytes_present_not_executed" :
                                      member != pd.archiveMembers.end() ? "member_unverified" : "member_missing"});
        }
        for (const auto& [oid, inst] : pd.instances) {
            std::map<std::string, std::string> attrs{{"pds_oid", std::to_string(oid)}};
            if (pd.binaryDecoded) {
                for (std::size_t i = 0; i < inst.pins.size(); ++i) {
                    const auto key = "pin." + std::to_string(i) + ".";
                    const auto& pin = inst.pins[i];
                    attrs[key + "name"] = pin.name;
                    attrs[key + "pad"] = pin.pad;
                    attrs[key + "wire_offset"] = std::to_string(pin.wireOffset);
                    attrs[key + "net"] = pin.wireOffset ? pin.netName : "NC";
                }
            }
            if (inst.mappedToDigital) {
                EditableElement el;
                el.id = inst.ref.empty() ? ("INST_" + std::to_string(oid)) : inst.ref;
                el.domain = "digital";
                el.kind = inst.model;
                for (const auto& pin : inst.pins) {
                    el.pins.push_back(pin.name + "=" + (pin.netName.empty() ? "NC" : pin.netName));
                }
                el.params = std::move(attrs);
                el.params["mapping"] = inst.mappingNote;
                p.elements.push_back(std::move(el));
            } else {
                PreservedUnsupportedElement u;
                u.sourceId = inst.ref;
                u.sourceType = inst.model;
                u.reason = inst.mappingNote;
                u.rawAttributes = std::move(attrs);
                p.unsupportedElements.push_back(std::move(u));
            }
        }
        for (const auto& ng : pd.explicitNets) p.nets.push_back(ng.name);
        p.warnings = pd.warnings;
        if (!pd.ok) {
            setLevelsUpTo(p.compatibility, 1);
            p.compatibility.gaps.emplace_back("Proyecto no interpretable: " + pd.error);
        } else if (!pd.memberIdentityComplete) {
            setLevelsUpTo(p.compatibility, 1, {7, 8});
            p.compatibility.gaps.emplace_back("N2: falta verificar SHA-256 de uno o más miembros; solo se recorrió el IR JSON.");
        } else if (pd.binaryDecoded && pd.decodedDigitalSimulated) {
            setLevelsUpTo(p.compatibility, 3, {5, 7, 8});
            p.compatibility.evidence.push_back("DigitalCircuit parcial: solo uniones explicitas CDB/DSN; enlaces por etiqueta sin confirmar, no equivalencia VSM.");
            p.compatibility.gaps.push_back("L9: paridad completa contra Proteus VSM en modelos analogicos/MCU no presente en el corpus");
        } else {
            setLevelsUpTo(p.compatibility, 2, {7, 8});
            p.compatibility.gaps.push_back("Perfil binario distinto de CDB7/813-830; preservado a nivel de contenedor");
        }
        return p;
    }

    // 3. Simulink .slx (paquete completo con .rels/.json/.png)
    if (p.detectedFormat == "simulink_slx") {
        const auto m = importers::parseSlxBytes(data, p.sourcePath);
        p.ok = m.ok;
        p.error = m.error;
        p.formatVersion = "SLX/OPC";
        p.metadata["status"] = m.status;
        p.metadata["stop_time"] = std::to_string(m.stopTime);
        p.metadata["system_count"] = std::to_string(m.systemFiles.size());
        p.metadata["flat_block_count"] = std::to_string(m.flatBlocks.size());
        p.metadata["relationship_count"] = std::to_string(m.relationships.size());
        p.metadata["missing_workspace_count"] = std::to_string(m.missingVariables.size());
        const auto zip = importers::openZipBytes(data);
        for (const auto& ze : zip.entries) {
            EmbeddedEntry e;
            e.path = ze.name;
            e.sizeBytes = ze.uncompressedSize;
            e.compressedBytes = ze.compressedSize;
            e.compressionMethod = ze.method;
            e.role = ze.name.ends_with(".rels") ? "opc_relationship"
                   : ze.name.ends_with(".json") ? "simulink_metadata"
                   : ze.name.ends_with(".png")  ? "thumbnail"
                                                : "simulink_xml";
            p.entries.push_back(std::move(e));
        }
        for (const auto& rel : m.relationships) {
            p.dependencies.push_back({rel.sourceRels, rel.target, "slx_relationship", true, rel.type});
        }
        for (const auto& mv : m.missingVariables) {
            p.dependencies.push_back({p.projectName, mv, "slx_workspace_var", false, "Variable requerida en workspace"});
        }
        std::map<std::string, std::size_t> blockSlots;
        for (const auto& b : m.flatBlocks) {
            const auto [slot, unique] = blockSlots.emplace(b.scopedId, p.elements.size());
            if (!unique) slot->second = std::numeric_limits<std::size_t>::max();
            EditableElement el;
            el.id = b.scopedId;
            el.domain = "control";
            el.kind = b.blockType;
            el.params = b.params;
            el.params["name"] = b.name;
            p.elements.push_back(std::move(el));
        }
        // A signal is a scoped output port, not a separate net for each branch.
        // Preserve ambiguous endpoints as unresolved links, never as active pins.
        std::map<std::pair<std::string, int>, std::size_t> drivers;
        for (const auto& l : m.flatLines) ++drivers[{l.dstBlock, l.dstPort}];
        std::set<std::string> signalsSeen;
        std::size_t unresolved = 0;
        for (const auto& l : m.flatLines) {
            const auto src = blockSlots.find(l.srcBlock), dst = blockSlots.find(l.dstBlock);
            const auto out = "out:" + std::to_string(l.srcPort);
            const auto in = "in:" + std::to_string(l.dstPort);
            const auto signal = l.srcBlock + "#" + out;
            const bool resolved = src != blockSlots.end() && dst != blockSlots.end() &&
                src->second < p.elements.size() && dst->second < p.elements.size() &&
                l.srcPort > 0 && l.dstPort > 0 && drivers.at({l.dstBlock, l.dstPort}) == 1;
            p.dependencies.push_back({signal, l.dstBlock + "#" + in, "slx_signal", resolved, l.systemName});
            if (!resolved) { ++unresolved; continue; }
            if (signalsSeen.insert(signal).second) {
                p.nets.push_back(signal);
                p.elements[src->second].pins.push_back(out + "=" + signal);
            }
            p.elements[dst->second].pins.push_back(in + "=" + signal);
        }
        p.metadata["flat_line_count"] = std::to_string(m.flatLines.size());
        p.metadata["unresolved_flat_lines"] = std::to_string(unresolved);
        if (!m.ok) {
            setLevelsUpTo(p.compatibility, zip.ok ? 2 : 1);
            p.compatibility.gaps.push_back(m.error);
        } else if (m.status == "ready") {
            const auto sim = importers::simulateSlxModel(m);
            p.simulationSummaryJson = importers::slxSimulationToJson(sim);
            p.metadata["simulation_status"] = sim.status;
            if (sim.ok) {
                setLevelsUpTo(p.compatibility, 3, {5, 7, 8});
                p.compatibility.evidence.push_back("Paquete OPC y simulacion numerica local; no es una comparacion contra Simulink");
            } else {
                setLevelsUpTo(p.compatibility, 3, {7, 8});
                p.compatibility.gaps.push_back(sim.error);
            }
        } else {
            setLevelsUpTo(p.compatibility, 4, {6, 7, 8});
            p.compatibility.gaps.push_back("Requiere variables de workspace del usuario antes de simular (" +
                                           std::to_string(m.missingVariables.size()) + " faltantes)");
        }
        p.warnings = m.warnings;
        return p;
    }

    // 4. Fusion 360 .f3d
    if (p.detectedFormat == "fusion360_f3d") {
        const auto f3 = importers::inspectF3dBytes(data, p.sourcePath, sourcePathHint);
        p.ok = f3.ok;
        p.error = f3.error;
        p.formatVersion = f3.formatVersion;
        p.metadata["doc_type"] = f3.docType;
        p.metadata["description"] = f3.description;
        p.metadata["brep_count"] = std::to_string(f3.brepFiles.size());
        p.metadata["material_count"] = std::to_string(f3.materialFiles.size());
        p.metadata["mesh_stream_count"] = std::to_string(f3.meshStreamFiles.size());
        p.metadata["zstd_decoded"] = f3.zstdMembersDecoded ? "true" : "false";
        if (f3.hasPreviewPng) {
            p.metadata["preview_dimensions"] = std::to_string(f3.previewWidth) + "x" + std::to_string(f3.previewHeight);
        }
        for (const auto& fe : f3.entries) {
            EmbeddedEntry e;
            e.path = fe.path;
            e.sizeBytes = fe.uncompressedSize;
            e.compressedBytes = fe.compressedSize;
            e.compressionMethod = fe.compressionMethod;
            e.role = fe.assetKind;
            e.opaque = (fe.assetKind == "brep" || fe.assetKind == "ogs_mesh" || fe.assetKind == "design_stream");
            p.entries.push_back(std::move(e));
        }
        for (const auto& bf : f3.brepFiles) {
            PreservedUnsupportedElement u;
            u.sourceId = bf;
            u.sourceType = "autodesk_asm_brep";
            u.reason = "Kernel parametrico ASM B-Rep preservado sin perdida en contenedor";
            p.unsupportedElements.push_back(std::move(u));
        }
        p.warnings = f3.warnings;
        setLevelsUpTo(p.compatibility, 2, {7, 8});
        p.compatibility.evidence.push_back("Directorio ZIP/Zstd completo (30 miembros), Manifest.dat, miniatura PNG e inventario B-Rep/OGS/Protein preservados");
        p.compatibility.gaps.push_back("L3-L5/L9: reconstruccion parametrica de historial B-Rep Autodesk ASM (.smb/.smbh)");
        return p;
    }

    // 5. GeoGebra .ggb (dinámico + JS preservado)
    if (p.detectedFormat == "geogebra_ggb") {
        const auto g = importers::parseGgbBytes(data, p.sourcePath);
        p.ok = g.ok;
        p.error = g.error;
        p.formatVersion = g.format + "/" + g.version;
        p.metadata["has_javascript"] = g.javascriptSource.empty() ? "false" : "true";
        p.metadata["js_callback_count"] = std::to_string(g.jsCallbacks.size());
        p.metadata["has_thumbnail"] = g.hasThumbnail ? "true" : "false";
        const auto zip = importers::openZipBytes(data);
        for (const auto& ze : zip.entries) {
            EmbeddedEntry e;
            e.path = ze.name;
            e.sizeBytes = ze.uncompressedSize;
            e.compressedBytes = ze.compressedSize;
            e.compressionMethod = ze.method;
            e.role = ze.name.ends_with(".js") ? "geogebra_javascript"
                   : ze.name.ends_with(".png") ? "thumbnail" : "geogebra_xml";
            if (ze.name == "geogebra_javascript.js") e.textPreview = g.javascriptSource.substr(0, 256);
            p.entries.push_back(std::move(e));
        }
        for (const auto& el : g.elements) {
            EditableElement ee;
            ee.id = el.label;
            ee.domain = "math";
            ee.kind = el.type;
            ee.value = el.value;
            ee.hasNumericValue = el.hasValue;
            if (el.isSlider) {
                ee.params["slider_min"] = std::to_string(el.sliderMin);
                ee.params["slider_max"] = std::to_string(el.sliderMax);
            }
            p.elements.push_back(std::move(ee));
        }
        const auto ev = importers::evaluateGgbDocument(g);
        p.simulationSummaryJson = importers::ggbEvalResultToJson(ev);
        setLevelsUpTo(p.compatibility, 5, {7, 8});
        p.compatibility.evidence.push_back("XML 2D/3D + geogebra_javascript.js preservado + evaluador dinamico de deslizadores, curvas f(x), derivadas y puntos 2D/3D");
        p.compatibility.gaps.push_back("L6/L9: ejecucion de comandos CAS avanzados y callbacks JS arbitrarios interactivos");
        return p;
    }

    // 6. SPICE / LTspice / KiCad .kicad_sch
    if (p.detectedFormat == "spice_netlist" || p.detectedFormat == "ltspice_asc" || p.detectedFormat == "kicad_sch") {
        const std::string txt(data.begin(), data.end());
        const auto c = (p.detectedFormat == "spice_netlist") ? importers::importSpiceNetlistText(txt, p.projectName)
                     : (p.detectedFormat == "ltspice_asc")   ? importers::importLtspiceAscText(txt, p.projectName)
                                                             : importers::importKicadSchText(txt, p.projectName);
        p.ok = c.ok;
        p.error = c.error;
        p.metadata = c.metadata;
        p.nets = c.nets;
        p.warnings = c.warnings;
        for (const auto& el : c.elements) {
            EditableElement ee;
            ee.id = el.id;
            ee.domain = "circuit";
            ee.pins = {el.a, el.b};
            if (!el.c.empty() || !el.d.empty() || !el.e.empty()) ee.pins.push_back(el.c);
            if (!el.d.empty() || !el.e.empty()) ee.pins.push_back(el.d);
            if (!el.e.empty()) ee.pins.push_back(el.e);
            if (el.kind == Element::Kind::Resistor) { ee.kind = "R"; ee.value = el.R; ee.hasNumericValue = true; ee.unit = "Ohm"; }
            else if (el.kind == Element::Kind::Capacitor) { ee.kind = "C"; ee.value = el.C; ee.hasNumericValue = true; ee.unit = "F"; }
            else if (el.kind == Element::Kind::Inductor) { ee.kind = "L"; ee.value = el.L; ee.hasNumericValue = true; ee.unit = "H"; }
            else if (el.kind == Element::Kind::VSource) { ee.kind = "V"; ee.value = el.source.value; ee.hasNumericValue = true; ee.unit = "V"; }
            else if (el.kind == Element::Kind::ISource) { ee.kind = "I"; ee.value = el.I; ee.hasNumericValue = true; ee.unit = "A"; }
            else { ee.kind = "ACTIVE"; }
            p.elements.push_back(std::move(ee));
        }
        for (const auto& u : c.unsupportedLines) {
            p.unsupportedElements.push_back({u, p.detectedFormat, "Elemento o directiva preservada sin traduccion directa", {}});
        }
        const auto dc = lab::solveDC(c.elements);
        const bool solved = c.ok && dc.ok && dc.converged &&
            std::all_of(dc.nodeV.begin(), dc.nodeV.end(), [](const auto& kv) { return std::isfinite(kv.second); });
        p.metadata["dc_solved"] = solved ? "true" : "false";
        if (solved) {
            std::string summary = "{\"dc_node_volts\":{";
            bool first = true;
            for (const auto& [name, volts] : dc.nodeV) {
                if (!first) summary += ',';
                first = false;
                summary += curriculum::detail::q(name) + ":" + curriculum::detail::num(volts);
            }
            p.simulationSummaryJson = summary + "}}";
        }
        if (!c.unsupportedLines.empty()) p.warnings.push_back("DC solo representa los elementos traducidos; no certifica el circuito completo.");
        setLevelsUpTo(p.compatibility, p.detectedFormat == "spice_netlist" ? 9 : 8);
        p.compatibility.evidence.push_back("Importacion topologica -> MNA DC/AC + exportacion SPICE + round-trip verificable");
        return p;
    }

    // 7. Touchstone RF (.s1p/.s2p/.sNp)
    if (p.detectedFormat == "rf_touchstone") {
        const std::string txt(data.begin(), data.end());
        int hint = 0;
        if (p.sourceExtension.size() >= 4 && p.sourceExtension[0] == '.' &&
            p.sourceExtension[1] == 's' && p.sourceExtension.back() == 'p') {
            const std::string mid = p.sourceExtension.substr(2, p.sourceExtension.size() - 3);
            if (!mid.empty() && std::all_of(mid.begin(), mid.end(), [](unsigned char ch) { return std::isdigit(ch) != 0; })) {
                hint = std::atoi(mid.c_str());
            }
        }
        const auto ts = importers::importTouchstoneText(txt, hint);
        p.ok = ts.ok;
        p.error = ts.error;
        p.metadata["ports"] = std::to_string(ts.nPorts);
        p.metadata["z0"] = std::to_string(ts.z0);
        p.metadata["points"] = std::to_string(ts.points.size());
        p.simulationSummaryJson = importers::touchstoneToJson(ts);
        setLevelsUpTo(p.compatibility, 8);
        p.compatibility.evidence.push_back("Lectura/calculo S11/S21/VSWR/RL/IL/Zin + interpolacion + exportacion Touchstone N-puertos");
        return p;
    }

    // 7B. MATLAB .mat binario Level 5, LTspice .raw/.asy y formatos EDA/PCB/HDL/OBJ/PLY
    if (p.detectedFormat == "matlab_mat") {
        const auto mf = importers::readMatV5Bytes(data);
        p.ok = mf.ok;
        p.error = mf.error;
        p.formatVersion = "MAT-v5";
        p.metadata["array_count"] = std::to_string(mf.arrays.size());
        p.metadata["compressed"] = mf.hadCompressedElements ? "true" : "false";
        p.metadata["endian"] = mf.bigEndian ? "big" : "little";
        p.simulationSummaryJson = importers::matV5ToJson(mf);
        p.warnings = mf.warnings;
        setLevelsUpTo(p.compatibility, 5, {7, 8});
        p.compatibility.evidence.push_back("Lector/escritor nativo C++23 MAT Level 5 (sin comprimir y zlib miCOMPRESSED)");
        return p;
    }
    if (p.detectedFormat == "ltspice_raw") {
        const auto raw = importers::importLtspiceRawBytes(data);
        p.ok = raw.ok;
        p.error = raw.error;
        p.metadata["is_binary"] = raw.isBinary ? "true" : "false";
        p.metadata["is_complex"] = raw.isComplex ? "true" : "false";
        p.metadata["variables"] = std::to_string(raw.varNames.size());
        p.metadata["points"] = std::to_string(raw.realTraces.empty() ? 0 : raw.realTraces[0].size());
        p.simulationSummaryJson = importers::ltspiceRawToJson(raw);
        setLevelsUpTo(p.compatibility, 3, {7, 8});
        return p;
    }
    if (p.detectedFormat == "ltspice_asy") {
        const auto sym = importers::importLtspiceAsyText(std::string(data.begin(), data.end()));
        p.ok = sym.ok;
        p.error = sym.error;
        p.metadata["symbol_type"] = sym.symbolType;
        p.metadata["pin_count"] = std::to_string(sym.pins.size());
        p.simulationSummaryJson = importers::ltspiceAsyToJson(sym);
        setLevelsUpTo(p.compatibility, 2, {7, 8});
        return p;
    }
    if (p.detectedFormat == "gerber_rs274x" || p.detectedFormat == "excellon_drill" ||
        p.detectedFormat == "vhdl_hdl" || p.detectedFormat == "eagle_xml" ||
        p.detectedFormat == "qucs_sch" || p.detectedFormat == "mesh_obj" || p.detectedFormat == "mesh_ply") {
        const std::string txt(data.begin(), data.end());
        const auto rep = (p.detectedFormat == "gerber_rs274x")  ? importers::inspectGerberRs274xText(txt)
                       : (p.detectedFormat == "excellon_drill") ? importers::inspectExcellonDrillText(txt)
                       : (p.detectedFormat == "vhdl_hdl")       ? importers::inspectVhdlText(txt)
                       : (p.detectedFormat == "eagle_xml")      ? importers::inspectEagleXmlText(txt)
                       : (p.detectedFormat == "qucs_sch")       ? importers::inspectQucsSchematicText(txt)
                                                                : importers::inspectObjOrPlyMeshText(txt, p.sourceExtension);
        p.ok = rep.ok;
        p.error = rep.error;
        p.metadata.insert(rep.metadata.begin(), rep.metadata.end());
        p.simulationSummaryJson = importers::edaInspectionToJson(rep);
        p.warnings = rep.warnings;
        setLevelsUpTo(p.compatibility, 2, {7, 8});
        return p;
    }

    // 8. STL 3D
    if (p.detectedFormat == "mesh_stl") {
        const auto s = importers::inspectStlBytes(data, p.projectName);
        p.ok = s.ok;
        p.error = s.error;
        p.formatVersion = s.format;
        p.metadata["triangles"] = std::to_string(s.triangleCount);
        p.metadata["surface_area_mm2"] = std::to_string(s.surfaceAreaMm2);
        p.metadata["volume_mm3"] = std::to_string(s.volumeMm3);
        setLevelsUpTo(p.compatibility, 3, {7, 8});
        return p;
    }

    // 9. Verilog / VCD / RISC-V / MATLAB
    if (p.detectedFormat == "verilog_hdl") {
        const std::string txt(data.begin(), data.end());
        std::filesystem::path baseDir = sourcePathHint.empty() ? std::filesystem::path{} : sourcePathHint.parent_path();
        const auto vr = digital::runVerilogSource(txt, baseDir);
        p.ok = vr.ok;
        p.error = vr.error;
        p.simulationSummaryJson = digital::verilogResultToJson(vr);
        // Detectar `include como dependencias explícitas
        std::istringstream iss(txt);
        std::string l;
        while (std::getline(iss, l)) {
            auto inc = l.find("`include");
            if (inc != std::string::npos) {
                auto q1 = l.find('"', inc);
                auto q2 = (q1 != std::string::npos) ? l.find('"', q1 + 1) : std::string::npos;
                if (q1 != std::string::npos && q2 != std::string::npos && q2 > q1 + 1) {
                    const std::string target = l.substr(q1 + 1, q2 - q1 - 1);
                    std::error_code ec;
                    bool resolved = !baseDir.empty() && std::filesystem::is_regular_file(baseDir / target, ec);
                    p.dependencies.push_back({p.projectName, target, "verilog_include", resolved, ""});
                }
            }
        }
        setLevelsUpTo(p.compatibility, 9);
        p.compatibility.evidence.push_back("Simulador RTL nativo C++23 + cotejo independiente Icarus Verilog 13.0 y VCD");
        return p;
    }
    if (p.detectedFormat == "waveform_vcd") {
        try {
            const auto tr = digital::parseVcd(std::string(data.begin(), data.end()));
            p.ok = true;
            p.metadata["timescale"] = tr.timescale;
            p.metadata["end_time"] = std::to_string(tr.endTime);
            p.metadata["channels"] = std::to_string(tr.channels.size());
            setLevelsUpTo(p.compatibility, 9);
        } catch (const std::exception& ex) {
            p.error = ex.what();
        }
        return p;
    }
    if (p.detectedFormat == "matlab_script") {
        const auto r = importers::executeMatlabCode(std::string(data.begin(), data.end()), {}, p.projectName);
        p.ok = true;
        p.metadata["exec_ok"] = r.ok ? "true" : "false";
        p.metadata["is_symbolic"] = r.isSymbolic ? "true" : "false";
        p.metadata["plot_count"] = std::to_string(r.plots.size());
        setLevelsUpTo(p.compatibility, r.ok ? 5 : 3, {7, 8});
        return p;
    }
    if (p.detectedFormat == "riscv_assembly") {
        mcu::RiscvCpu cpu;
        std::string err;
        const bool assembled = cpu.assemble(std::string(data.begin(), data.end()), err);
        p.ok = true;
        p.metadata["assembled"] = assembled ? "true" : "false";
        if (!assembled) p.warnings.push_back(err);
        setLevelsUpTo(p.compatibility, assembled ? 5 : 2, {7, 8});
        return p;
    }

    // 10. Archivos 7z (incluyendo arquitectura Python biomédica en solo lectura)
    if (p.detectedFormat == "archive_7z" && !sourcePathHint.empty()) {
        const auto a = importers::inspect7zArchiveReadOnly(sourcePathHint);
        p.ok = a.ok;
        p.error = a.error;
        for (const auto& en : a.entries) {
            EmbeddedEntry e; e.path = en; e.role = "archive_member"; p.entries.push_back(std::move(e));
        }
        for (const auto& cm : a.codeModules) {
            for (const auto& imp : cm.imports) {
                p.dependencies.push_back({cm.path, imp, "python_import", true, ""});
            }
        }
        if (a.biomedicalArch.detected) {
            p.metadata["biomedical_max30102"] = a.biomedicalArch.hasMax30102 ? "true" : "false";
            p.metadata["biomedical_ads1115"] = a.biomedicalArch.hasAds1115 ? "true" : "false";
            p.metadata["biomedical_gpio"] = a.biomedicalArch.hasRpiGpio ? "true" : "false";
            p.metadata["biomedical_mqtt"] = a.biomedicalArch.hasMqtt ? "true" : "false";
            p.metadata["biomedical_airtable"] = a.biomedicalArch.hasAirtable ? "true" : "false";
            p.metadata["python_modules"] = std::to_string(a.codeModules.size());
        }
        p.warnings = a.warnings;
        setLevelsUpTo(p.compatibility, 2, {6, 7, 8});
        p.compatibility.evidence.push_back("Listado 7z + analisis estatico AST/imports/I2C/GPIO/MQTT/UI sin ejecutar codigo externo");
        return p;
    }

    // 11. Contenedores ZIP / JAR / OOXML (.docx/.pptx/.xlsx)
    if (p.detectedFormat == "archive_zip" || p.detectedFormat == "java_jar" ||
        p.detectedFormat == "ooxml_docx" || p.detectedFormat == "ooxml_pptx" || p.detectedFormat == "ooxml_xlsx") {
        const auto a = importers::inspectZipOrJarReadOnly(data, p.projectName);
        p.ok = a.ok;
        p.error = a.error;
        p.metadata.insert(a.metadata.begin(), a.metadata.end());
        p.metadata["member_count"] = std::to_string(a.entries.size());
        for (const auto& en : a.entries) {
            EmbeddedEntry e; e.path = en; e.role = a.archiveType + "_member"; p.entries.push_back(std::move(e));
        }
        setLevelsUpTo(p.compatibility, 2, {7, 8});
        return p;
    }

    // 12. Código fuente / Makefiles / Arduino .ino & .pde
    if (p.detectedFormat == "source_c" || p.detectedFormat == "source_cpp" || p.detectedFormat == "source_header" ||
        p.detectedFormat == "source_python" || p.detectedFormat == "arduino_sketch" ||
        p.detectedFormat == "build_makefile" || p.detectedFormat == "shell_script") {
        const auto cm = importers::analyzeCodeModuleText(std::string(data.begin(), data.end()), p.projectName);
        p.ok = true;
        p.metadata["language"] = cm.language;
        p.metadata["lines"] = std::to_string(cm.lineCount);
        p.metadata["import_count"] = std::to_string(cm.imports.size());
        p.metadata["symbol_count"] = std::to_string(cm.symbols.size());
        for (const auto& imp : cm.imports) {
            p.dependencies.push_back({p.projectName, imp, cm.language + "_dep", true, ""});
        }
        setLevelsUpTo(p.compatibility, p.detectedFormat == "arduino_sketch" ? 9 : 3, {7, 8});
        return p;
    }

    // 13. Binarios (ELF64, VVP, PE), PDF, multimedia, metadatos
    const auto bm = importers::inspectBinaryOrDocumentHeader(data, p.projectName);
    p.ok = true;
    p.metadata["header_type"] = bm.detectedType;
    for (const auto& [k, v] : bm.fields) p.metadata[k] = v;
    setLevelsUpTo(p.compatibility, 1, {7, 8});
    return p;
}

UniversalProject inspectPathToUniversalProject(const std::filesystem::path& path) {
    try {
        auto bytes = importers::detail::readBounded(path, 128u << 20);
        auto u8fn = path.filename().u8string();
        std::string fn(reinterpret_cast<const char*>(u8fn.data()), u8fn.size());
        return inspectBytesToUniversalProject(bytes, fn, path);
    } catch (const std::exception& ex) {
        UniversalProject p;
        p.error = ex.what();
        return p;
    }
}

bool editUniversalProjectElement(UniversalProject& proj,
                                 const std::string& elementId,
                                 double newValue,
                                 std::string& errOut) {
    if (!std::isfinite(newValue)) {
        errOut = "Valor numerico invalido";
        return false;
    }
    EditableElement* found = nullptr;
    for (auto& el : proj.elements) {
        if (el.id != elementId) continue;
        if (found) {
            errOut = "Identificador ambiguo: " + elementId;
            return false;
        }
        found = &el;
    }
    if (!found || !found->hasNumericValue) {
        errOut = "No hay un valor numerico editable: " + elementId;
        return false;
    }
    if (found->value != newValue) {
        found->value = newValue;
        if (proj.metadata.contains("dc_solved")) proj.metadata["dc_solved"] = "false";
        if (!proj.simulationSummaryJson.empty()) {
            proj.simulationSummaryJson.clear();
            proj.warnings.push_back("La edicion neutral requiere repetir la simulacion.");
        }
    }
    return true;
}

std::string universalProjectToJson(const UniversalProject& proj) {
    using namespace curriculum::detail;
    std::ostringstream os;
    os.imbue(std::locale::classic());
    os << "{\"schema\":" << q(proj.schema)
       << ",\"ok\":" << boolean(proj.ok)
       << ",\"error\":" << q(proj.error)
       << ",\"projectName\":" << q(proj.projectName)
       << ",\"sourcePath\":" << q(proj.sourcePath)
       << ",\"sourceExtension\":" << q(proj.sourceExtension)
       << ",\"detectedFormat\":" << q(proj.detectedFormat)
       << ",\"formatVersion\":" << q(proj.formatVersion)
       << ",\"category\":" << q(proj.category)
       << ",\"priority\":" << q(proj.priority)
       << ",\"rootSha256\":" << q(proj.rootSha256)
       << ",\"rootSizeBytes\":" << proj.rootSizeBytes
       << ",\"magicHex\":" << q(proj.magicHex)
       << ",\"compatibility\":{\"highestVerifiedLevel\":" << proj.compatibility.highestVerifiedLevel
       << ",\"levels\":[";
    for (int i = 0; i < 9; ++i) {
        if (i > 0) os << ',';
        os << boolean(proj.compatibility.levels[static_cast<std::size_t>(i)]);
    }
    os << "],\"evidence\":" << array(proj.compatibility.evidence, q)
       << ",\"gaps\":" << array(proj.compatibility.gaps, q) << "}";

    os << ",\"entries\":[";
    for (std::size_t i = 0; i < proj.entries.size(); ++i) {
        if (i > 0) os << ',';
        const auto& e = proj.entries[i];
        os << "{\"path\":" << q(e.path)
           << ",\"sizeBytes\":" << e.sizeBytes
           << ",\"compressedBytes\":" << e.compressedBytes
           << ",\"compressionMethod\":" << e.compressionMethod
           << ",\"sha256\":" << q(e.sha256)
           << ",\"detectedFormat\":" << q(e.detectedFormat)
           << ",\"role\":" << q(e.role)
           << ",\"opaque\":" << boolean(e.opaque)
           << ",\"textPreview\":" << q(e.textPreview) << "}";
    }
    os << "],\"dependencies\":[";
    for (std::size_t i = 0; i < proj.dependencies.size(); ++i) {
        if (i > 0) os << ',';
        const auto& d = proj.dependencies[i];
        os << "{\"source\":" << q(d.source)
           << ",\"target\":" << q(d.target)
           << ",\"kind\":" << q(d.kind)
           << ",\"resolved\":" << boolean(d.resolved)
           << ",\"detail\":" << q(d.detail) << "}";
    }
    os << "],\"elements\":[";
    for (std::size_t i = 0; i < proj.elements.size(); ++i) {
        if (i > 0) os << ',';
        const auto& el = proj.elements[i];
        os << "{\"id\":" << q(el.id)
           << ",\"domain\":" << q(el.domain)
           << ",\"kind\":" << q(el.kind)
           << ",\"hasNumericValue\":" << boolean(el.hasNumericValue)
           << ",\"value\":" << std::setprecision(std::numeric_limits<double>::max_digits10) << el.value
           << ",\"unit\":" << q(el.unit)
           << ",\"pins\":" << array(el.pins, q)
           << ",\"params\":{";
        bool fp = true;
        for (const auto& [pk, pv] : el.params) {
            if (!fp) os << ',';
            fp = false;
            os << q(pk) << ":" << q(pv);
        }
        os << "}}";
    }
    os << "],\"nets\":" << array(proj.nets, q)
       << ",\"unsupportedElements\":[";
    for (std::size_t i = 0; i < proj.unsupportedElements.size(); ++i) {
        if (i > 0) os << ',';
        const auto& u = proj.unsupportedElements[i];
        os << "{\"sourceId\":" << q(u.sourceId)
           << ",\"sourceType\":" << q(u.sourceType)
           << ",\"reason\":" << q(u.reason)
           << ",\"rawAttributes\":{";
        bool fa = true;
        for (const auto& [ak, av] : u.rawAttributes) {
            if (!fa) os << ',';
            fa = false;
            os << q(ak) << ":" << q(av);
        }
        os << "}}";
    }
    os << "],\"metadata\":{";
    bool fm = true;
    for (const auto& [mk, mv] : proj.metadata) {
        if (!fm) os << ',';
        fm = false;
        os << q(mk) << ":" << q(mv);
    }
    os << "},\"warnings\":" << array(proj.warnings, q)
       << ",\"simulationSummaryJson\":" << q(proj.simulationSummaryJson) << "}";
    return os.str();
}

std::expected<UniversalProject, std::string> universalProjectFromJson(const std::string& jsonText) {
    MiniJsonParser parser(jsonText);
    auto parsed = parser.parse();
    if (!parsed) return std::unexpected(parsed.error());
    const auto& root = *parsed;
    if (root.kind != MiniJson::Kind::Object) return std::unexpected("Root JSON must be object");
    if (root.str("schema") != kUniversalProjectSchema) {
        return std::unexpected("Unsupported UniversalProject schema: " + root.str("schema"));
    }

    UniversalProject p;
    p.schema = root.str("schema");
    p.ok = root.flag("ok");
    p.error = root.str("error");
    p.projectName = root.str("projectName");
    p.sourcePath = root.str("sourcePath");
    p.sourceExtension = root.str("sourceExtension");
    p.detectedFormat = root.str("detectedFormat");
    p.formatVersion = root.str("formatVersion");
    p.category = root.str("category");
    p.priority = root.str("priority", "P1");
    p.rootSha256 = root.str("rootSha256");
    const auto rootSize = root.u64("rootSizeBytes");
    if (!rootSize) return std::unexpected("Invalid rootSizeBytes");
    p.rootSizeBytes = *rootSize;
    p.magicHex = root.str("magicHex");
    p.simulationSummaryJson = root.str("simulationSummaryJson");

    if (auto* comp = root.get("compatibility")) {
        p.compatibility.highestVerifiedLevel = static_cast<int>(comp->num("highestVerifiedLevel"));
        if (auto* lv = comp->get("levels"); lv && lv->kind == MiniJson::Kind::Array) {
            for (std::size_t i = 0; i < std::min<std::size_t>(9, lv->arr.size()); ++i) {
                p.compatibility.levels[i] = lv->arr[i].bval;
            }
        }
        if (auto* ev = comp->get("evidence"); ev && ev->kind == MiniJson::Kind::Array) {
            for (const auto& x : ev->arr) p.compatibility.evidence.push_back(x.sval);
        }
        if (auto* gp = comp->get("gaps"); gp && gp->kind == MiniJson::Kind::Array) {
            for (const auto& x : gp->arr) p.compatibility.gaps.push_back(x.sval);
        }
    }
    if (auto* ent = root.get("entries"); ent && ent->kind == MiniJson::Kind::Array) {
        for (const auto& x : ent->arr) {
            EmbeddedEntry e;
            e.path = x.str("path");
            const auto size = x.u64("sizeBytes"), compressed = x.u64("compressedBytes");
            const auto method = x.u64("compressionMethod");
            if (!size || !compressed || !method || *method > std::numeric_limits<std::uint16_t>::max())
                return std::unexpected("Invalid embedded-entry size or method");
            e.sizeBytes = *size;
            e.compressedBytes = *compressed;
            e.compressionMethod = static_cast<std::uint16_t>(*method);
            e.sha256 = x.str("sha256");
            e.detectedFormat = x.str("detectedFormat");
            e.role = x.str("role");
            e.opaque = x.flag("opaque");
            e.textPreview = x.str("textPreview");
            p.entries.push_back(std::move(e));
        }
    }
    if (auto* deps = root.get("dependencies"); deps && deps->kind == MiniJson::Kind::Array) {
        for (const auto& x : deps->arr) {
            p.dependencies.push_back({x.str("source"), x.str("target"), x.str("kind"), x.flag("resolved"), x.str("detail")});
        }
    }
    if (auto* els = root.get("elements"); els && els->kind == MiniJson::Kind::Array) {
        for (const auto& x : els->arr) {
            EditableElement el;
            el.id = x.str("id");
            el.domain = x.str("domain");
            el.kind = x.str("kind");
            el.hasNumericValue = x.flag("hasNumericValue");
            el.value = x.num("value");
            el.unit = x.str("unit");
            if (auto* ps = x.get("pins"); ps && ps->kind == MiniJson::Kind::Array) {
                for (const auto& pin : ps->arr) el.pins.push_back(pin.sval);
            }
            if (auto* pm = x.get("params"); pm && pm->kind == MiniJson::Kind::Object) {
                for (const auto& [pk, pv] : pm->obj) el.params[pk] = pv.sval;
            }
            p.elements.push_back(std::move(el));
        }
    }
    if (auto* ns = root.get("nets"); ns && ns->kind == MiniJson::Kind::Array) {
        for (const auto& n : ns->arr) p.nets.push_back(n.sval);
    }
    if (auto* us = root.get("unsupportedElements"); us && us->kind == MiniJson::Kind::Array) {
        for (const auto& x : us->arr) {
            PreservedUnsupportedElement u;
            u.sourceId = x.str("sourceId");
            u.sourceType = x.str("sourceType");
            u.reason = x.str("reason");
            if (auto* ra = x.get("rawAttributes"); ra && ra->kind == MiniJson::Kind::Object) {
                for (const auto& [ak, av] : ra->obj) u.rawAttributes[ak] = av.sval;
            }
            p.unsupportedElements.push_back(std::move(u));
        }
    }
    if (auto* md = root.get("metadata"); md && md->kind == MiniJson::Kind::Object) {
        for (const auto& [mk, mv] : md->obj) p.metadata[mk] = mv.sval;
    }
    if (auto* ws = root.get("warnings"); ws && ws->kind == MiniJson::Kind::Array) {
        for (const auto& w : ws->arr) p.warnings.push_back(w.sval);
    }
    return p;
}

RoundTripLossReport verifyUniversalProjectRoundTrip(const UniversalProject& original,
                                                    const std::string& editElementId,
                                                    double editNewValue) {
    RoundTripLossReport rep;
    rep.entriesBefore = static_cast<int>(original.entries.size());
    rep.dependenciesBefore = static_cast<int>(original.dependencies.size());
    rep.elementsBefore = static_cast<int>(original.elements.size());
    rep.unsupportedBefore = static_cast<int>(original.unsupportedElements.size());

    UniversalProject working = original;
    if (!editElementId.empty()) {
        std::string editErr;
        if (editUniversalProjectElement(working, editElementId, editNewValue, editErr)) {
            rep.editsApplied = 1;
        } else {
            rep.losses.push_back("Edit failed: " + editErr);
        }
    }

    const std::string exported = universalProjectToJson(working);
    auto reimported = universalProjectFromJson(exported);
    if (!reimported) {
        rep.losses.push_back("Reimport failed: " + reimported.error());
        return rep;
    }

    const auto& after = *reimported;
    rep.entriesAfter = static_cast<int>(after.entries.size());
    rep.dependenciesAfter = static_cast<int>(after.dependencies.size());
    rep.elementsAfter = static_cast<int>(after.elements.size());
    rep.unsupportedAfter = static_cast<int>(after.unsupportedElements.size());

    if (rep.entriesBefore != rep.entriesAfter) rep.losses.push_back("Entry count mismatch");
    if (rep.dependenciesBefore != rep.dependenciesAfter) rep.losses.push_back("Dependency count mismatch");
    if (rep.elementsBefore != rep.elementsAfter) rep.losses.push_back("Element count mismatch");
    if (rep.unsupportedBefore != rep.unsupportedAfter) rep.losses.push_back("Unsupported elements lost");
    if (original.rootSha256 != after.rootSha256) rep.losses.push_back("Root SHA-256 lost");
    if (original.detectedFormat != after.detectedFormat) rep.losses.push_back("Detected format lost");
    if (working.nets != after.nets) rep.losses.push_back("Net identity mismatch");
    if (!(working == after))
        rep.losses.push_back("Modeled UniversalProject fields differ after JSON reimport");

    if (rep.editsApplied > 0) {
        for (const auto& el : after.elements) {
            if (el.id == editElementId && el.hasNumericValue &&
                el.value == editNewValue) {
                rep.editPreserved = true;
                break;
            }
        }
        if (!rep.editPreserved) rep.losses.push_back("Edited value not preserved across round-trip");
    } else {
        rep.editPreserved = editElementId.empty();
    }

    rep.losslessStructure = rep.losses.empty();
    rep.ok = rep.losslessStructure;
    return rep;
}

std::string roundTripReportToJson(const RoundTripLossReport& rep) {
    using namespace curriculum::detail;
    std::ostringstream os;
    os << "{\"ok\":" << boolean(rep.ok)
       << ",\"roundTripScope\":\"modeled-universal-project-json\""
          ",\"originalFormatRewritten\":false,\"simulationRecomputed\":false"
       << ",\"losslessStructure\":" << boolean(rep.losslessStructure)
       << ",\"entriesBefore\":" << rep.entriesBefore
       << ",\"entriesAfter\":" << rep.entriesAfter
       << ",\"dependenciesBefore\":" << rep.dependenciesBefore
       << ",\"dependenciesAfter\":" << rep.dependenciesAfter
       << ",\"elementsBefore\":" << rep.elementsBefore
       << ",\"elementsAfter\":" << rep.elementsAfter
       << ",\"unsupportedBefore\":" << rep.unsupportedBefore
       << ",\"unsupportedAfter\":" << rep.unsupportedAfter
       << ",\"editsApplied\":" << rep.editsApplied
       << ",\"editPreserved\":" << boolean(rep.editPreserved)
       << ",\"losses\":" << array(rep.losses, q) << "}";
    return os.str();
}

} // namespace lab::project
