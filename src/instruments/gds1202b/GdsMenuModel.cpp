#include "GdsMenuModel.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <sstream>
#include <variant>

namespace gds1202b {

namespace {

// Minimal zero-dependency C++23 JSON parser (supports full RFC 8259 subset used by menu_atlas.json)
struct JsonVal;
using JsonArr = std::vector<JsonVal>;
using JsonObj = std::map<std::string, JsonVal>;
struct JsonVal {
    std::variant<std::nullptr_t, bool, double, std::string, JsonArr, JsonObj> v = nullptr;
    bool isObj() const { return std::holds_alternative<JsonObj>(v); }
    bool isArr() const { return std::holds_alternative<JsonArr>(v); }
    bool isStr() const { return std::holds_alternative<std::string>(v); }
    bool isBool() const { return std::holds_alternative<bool>(v); }
    bool isNum() const { return std::holds_alternative<double>(v); }
    const JsonObj& obj() const { return std::get<JsonObj>(v); }
    const JsonArr& arr() const { return std::get<JsonArr>(v); }
    std::string str(const std::string& def = "") const { return isStr() ? std::get<std::string>(v) : def; }
    bool boolean(bool def = false) const { return isBool() ? std::get<bool>(v) : def; }
    double num(double def = 0.0) const { return isNum() ? std::get<double>(v) : def; }
    const JsonVal* field(const std::string& k) const {
        if (!isObj()) return nullptr;
        auto it = obj().find(k);
        return (it == obj().end()) ? nullptr : &it->second;
    }
};

struct JsonParser {
    std::string_view s;
    size_t i = 0;

    void ws() {
        while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) ++i;
    }
    bool parse(JsonVal& out) {
        ws();
        if (i >= s.size()) return false;
        char c = s[i];
        if (c == '{') return parseObj(out);
        if (c == '[') return parseArr(out);
        if (c == '"') { std::string st; if (!parseStr(st)) return false; out.v = std::move(st); return true; }
        if (c == 't' && s.substr(i, 4) == "true") { i += 4; out.v = true; return true; }
        if (c == 'f' && s.substr(i, 5) == "false") { i += 5; out.v = false; return true; }
        if (c == 'n' && s.substr(i, 4) == "null") { i += 4; out.v = nullptr; return true; }
        if (c == '-' || std::isdigit(static_cast<unsigned char>(c))) return parseNum(out);
        return false;
    }
    bool parseStr(std::string& out) {
        if (i >= s.size() || s[i] != '"') return false;
        ++i;
        out.clear();
        while (i < s.size()) {
            char c = s[i++];
            if (c == '"') return true;
            if (c == '\\') {
                if (i >= s.size()) return false;
                char e = s[i++];
                switch (e) {
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/': out.push_back('/'); break;
                case 'b': out.push_back('\b'); break;
                case 'f': out.push_back('\f'); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                case 'u': {
                    if (i + 4 > s.size()) return false;
                    unsigned code = 0;
                    for (int k = 0; k < 4; ++k) {
                        char h = s[i++];
                        code <<= 4;
                        if (h >= '0' && h <= '9') code |= static_cast<unsigned>(h - '0');
                        else if (h >= 'a' && h <= 'f') code |= static_cast<unsigned>(h - 'a' + 10);
                        else if (h >= 'A' && h <= 'F') code |= static_cast<unsigned>(h - 'A' + 10);
                    }
                    if (code < 0x80) out.push_back(static_cast<char>(code));
                    else if (code < 0x800) {
                        out.push_back(static_cast<char>(0xC0 | (code >> 6)));
                        out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
                    } else {
                        out.push_back(static_cast<char>(0xE0 | (code >> 12)));
                        out.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3F)));
                        out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
                    }
                    break;
                }
                default: out.push_back(e); break;
                }
            } else {
                out.push_back(c);
            }
        }
        return false;
    }
    bool parseNum(JsonVal& out) {
        size_t start = i;
        if (s[i] == '-') ++i;
        while (i < s.size() && (std::isdigit(static_cast<unsigned char>(s[i])) || s[i] == '.' || s[i] == 'e' || s[i] == 'E' || s[i] == '+' || s[i] == '-')) {
            if ((s[i] == '+' || s[i] == '-') && i > start && s[i - 1] != 'e' && s[i - 1] != 'E') break;
            ++i;
        }
        try {
            out.v = std::stod(std::string(s.substr(start, i - start)));
            return true;
        } catch (...) {
            return false;
        }
    }
    bool parseArr(JsonVal& out) {
        ++i; // '['
        JsonArr arr;
        ws();
        if (i < s.size() && s[i] == ']') { ++i; out.v = std::move(arr); return true; }
        while (i < s.size()) {
            JsonVal el;
            if (!parse(el)) return false;
            arr.push_back(std::move(el));
            ws();
            if (i < s.size() && s[i] == ',') { ++i; continue; }
            if (i < s.size() && s[i] == ']') { ++i; out.v = std::move(arr); return true; }
            return false;
        }
        return false;
    }
    bool parseObj(JsonVal& out) {
        ++i; // '{'
        JsonObj obj;
        ws();
        if (i < s.size() && s[i] == '}') { ++i; out.v = std::move(obj); return true; }
        while (i < s.size()) {
            ws();
            std::string key;
            if (!parseStr(key)) return false;
            ws();
            if (i >= s.size() || s[i] != ':') return false;
            ++i;
            JsonVal val;
            if (!parse(val)) return false;
            obj.emplace(std::move(key), std::move(val));
            ws();
            if (i < s.size() && s[i] == ',') { ++i; continue; }
            if (i < s.size() && s[i] == '}') { ++i; out.v = std::move(obj); return true; }
            return false;
        }
        return false;
    }
};

void parseScpiPairMap(const JsonVal* jv, std::map<std::string, std::pair<std::string, std::string>>& out) {
    if (!jv || !jv->isObj()) return;
    for (const auto& [k, v] : jv->obj()) {
        if (v.isArr() && v.arr().size() >= 2) {
            out[k] = {v.arr()[0].str(), v.arr()[1].str()};
        }
    }
}

std::string toLower(std::string_view sv) {
    std::string out(sv);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

} // namespace

GdsMenuModel::GdsMenuModel() : m_scpi(m_settings) {}

std::string GdsMenuModel::canonicalKey(std::string_view token) {
    auto k = toLower(token);
    if (k == "gds_sk_1" || k == "gds_sk_f1" || k == "gds_sk_coupling" || k == "f1") return "f1";
    if (k == "gds_sk_2" || k == "gds_sk_f2" || k == "gds_sk_fft" || k == "f2") return "f2";
    if (k == "gds_sk_3" || k == "gds_sk_f3" || k == "gds_sk_invert" || k == "f3") return "f3";
    if (k == "gds_sk_4" || k == "gds_sk_f4" || k == "gds_sk_bwlimit" || k == "f4") return "f4";
    if (k == "gds_sk_5" || k == "gds_sk_f5" || k == "f5") return "f5";
    if (k == "gds_sk_6" || k == "gds_sk_f6" || k == "f6") return "f6";
    if (k == "gds_sk_7" || k == "gds_sk_f7" || k == "gds_sk_probe" || k == "f7") return "f7";
    if (k == "gds_side_1" || k == "side1") return "side1";
    if (k == "gds_side_2" || k == "side2") return "side2";
    if (k == "gds_side_3" || k == "side3") return "side3";
    if (k == "gds_side_4" || k == "side4") return "side4";
    if (k == "gds_side_5" || k == "side5") return "side5";
    if (k == "gds_btn_menu_off" || k == "menu_off") return "menu_off";
    if (k == "gds_btn_select" || k == "select") return "select";
    if (k == "gds_btn_option" || k == "option") return "option";
    if (k == "gds_btn_hardcopy" || k == "hardcopy" || k == "print") return "hardcopy";
    if (k == "gds_btn_measure" || k == "measure") return "measure";
    if (k == "gds_btn_cursor" || k == "cursor" || k == "cursors") return "cursor";
    if (k == "gds_btn_app" || k == "gds_btn_fft" || k == "app") return "app";
    if (k == "gds_btn_acquire" || k == "acquire") return "acquire";
    if (k == "gds_btn_autoset" || k == "autoset") return "autoset";
    if (k == "gds_btn_single" || k == "single") return "single";
    if (k == "gds_btn_runstop" || k == "runstop" || k == "run_stop") return "runstop";
    if (k == "gds_btn_default" || k == "default") return "default";
    if (k == "gds_btn_display" || k == "display") return "display";
    if (k == "gds_btn_help" || k == "help") return "help";
    if (k == "gds_btn_save_recall" || k == "gds_btn_save" || k == "save_recall" || k == "save") return "save_recall";
    if (k == "gds_btn_utility" || k == "utility") return "utility";
    if (k == "gds_btn_zoom" || k == "zoom") return "zoom";
    if (k == "gds_btn_play_pause" || k == "play_pause") return "play_pause";
    if (k == "gds_btn_search" || k == "search") return "search";
    if (k == "gds_btn_search_left" || k == "gds_btn_h_left" || k == "search_left" || k == "h_left") return "search_left";
    if (k == "gds_btn_search_right" || k == "gds_btn_h_right" || k == "search_right" || k == "h_right") return "search_right";
    if (k == "gds_btn_set_clear" || k == "set_clear") return "set_clear";
    if (k == "gds_btn_trig_menu" || k == "gds_btn_trig_slope" || k == "trigger" || k == "trig" || k == "trig_menu") return "trigger";
    if (k == "gds_btn_trig_50" || k == "trig_50" || k == "50%") return "trig_50";
    if (k == "gds_btn_trig_force" || k == "trig_force" || k == "force_trig" || k == "force") return "trig_force";
    if (k == "gds_btn_ch1" || k == "ch1") return "ch1";
    if (k == "gds_btn_ch2" || k == "ch2") return "ch2";
    if (k == "gds_btn_math" || k == "math") return "math";
    if (k == "gds_btn_ref" || k == "ref") return "ref";
    if (k == "gds_btn_bus" || k == "bus") return "bus";
    if (k == "gds_btn_power" || k == "power") return "power";
    return k;
}

std::string GdsMenuModel::canonicalEncoder(std::string_view token) {
    auto k = toLower(token);
    if (k == "gds_knob_variable" || k == "var" || k == "variable") return "var";
    if (k == "gds_knob_hpos" || k == "hpos") return "hpos";
    if (k == "gds_knob_sdiv" || k == "gds_knob_timebase" || k == "sdiv" || k == "timebase") return "sdiv";
    if (k == "gds_knob_trig" || k == "gds_knob_trig_lvl" || k == "trig" || k == "trigger") return "trig";
    if (k == "gds_knob_vpos1" || k == "gds_knob_ch1_pos" || k == "vpos1") return "vpos1";
    if (k == "gds_knob_vpos2" || k == "gds_knob_ch2_pos" || k == "vpos2") return "vpos2";
    if (k == "gds_knob_ch1_vdiv" || k == "vdiv1") return "vdiv1";
    if (k == "gds_knob_ch2_vdiv" || k == "vdiv2") return "vdiv2";
    return k;
}

std::string GdsMenuModel::canonicalKnobPush(std::string_view token) {
    auto k = toLower(token);
    if (k == "gds_push_vpos1" || k == "vpos1_push" || k == "gds_knob_vpos1" || k == "vpos1") return "vpos1";
    if (k == "gds_push_vpos2" || k == "vpos2_push" || k == "gds_knob_vpos2" || k == "vpos2") return "vpos2";
    if (k == "gds_push_hpos" || k == "hpos_push" || k == "gds_knob_hpos" || k == "hpos") return "hpos";
    if (k == "gds_push_trig" || k == "trig_push" || k == "gds_knob_trig" || k == "trig") return "trig";
    if (k == "gds_knob_variable" || k == "var" || k == "variable" || k == "select") return "var";
    return k;
}

bool GdsMenuModel::loadAtlasFile(const std::string& jsonPath, std::string* outError) {
    std::ifstream ifs(jsonPath, std::ios::binary);
    if (!ifs) {
        if (outError) *outError = "Cannot open atlas file: " + jsonPath;
        return false;
    }
    std::ostringstream oss;
    oss << ifs.rdbuf();
    return loadAtlasFromJson(oss.str(), outError);
}

bool GdsMenuModel::loadAtlasFromJson(std::string_view jsonText, std::string* outError) {
    JsonParser p{jsonText, 0};
    JsonVal root;
    if (!p.parse(root) || !root.isObj()) {
        if (outError) *outError = "Invalid JSON in menu_atlas.json";
        return false;
    }
    m_roots.clear();
    m_nodes.clear();
    m_nodeOrder.clear();

    if (const auto* rObj = root.field("roots"); rObj && rObj->isObj()) {
        for (const auto& [rName, rVal] : rObj->obj()) {
            if (const auto* rid = rVal.field("root_node_id")) {
                m_roots[rName] = rid->str();
            }
        }
    }

    const auto* nArr = root.field("nodes");
    if (!nArr || !nArr->isArr()) {
        if (outError) *outError = "Missing 'nodes' array in menu_atlas.json";
        return false;
    }

    for (const auto& jn : nArr->arr()) {
        if (!jn.isObj()) continue;
        MenuNode node;
        if (auto* f = jn.field("id")) node.id = f->str();
        if (node.id.empty()) continue;
        if (auto* f = jn.field("root")) node.root = f->str();
        if (auto* f = jn.field("node_role")) node.nodeRole = f->str();
        if (auto* f = jn.field("path"); f && f->isArr()) {
            for (const auto& el : f->arr()) node.path.push_back(el.str());
        }
        if (auto* f = jn.field("bottom_open")) node.bottomOpen = f->boolean();
        if (auto* f = jn.field("side_open")) node.sideOpen = f->boolean();
        if (auto* f = jn.field("bottom_hash")) node.bottomHash = f->str();
        if (auto* f = jn.field("side_hash")) node.sideHash = f->str();
        if (auto* f = jn.field("menu_hash")) node.menuHash = f->str();
        if (auto* f = jn.field("side_header")) node.sideHeader = f->str();

        auto readSlots = [](const JsonVal* arr, std::vector<MenuSlotView>& dst) {
            if (!arr || !arr->isArr()) return;
            for (const auto& js : arr->arr()) {
                MenuSlotView sl;
                if (auto* f = js.field("slot")) sl.slot = static_cast<int>(f->num());
                if (auto* f = js.field("key")) sl.key = f->str();
                if (auto* f = js.field("label")) sl.label = f->str();
                if (auto* f = js.field("active")) sl.active = f->boolean();
                dst.push_back(std::move(sl));
            }
        };
        readSlots(jn.field("bottom_slots"), node.bottomSlots);
        readSlots(jn.field("side_slots"), node.sideSlots);

        if (auto* sd = jn.field("scpi_diff_from_default"); sd && sd->isObj()) {
            for (const auto& [k, v] : sd->obj()) node.scpiDiffFromDefault[k] = v.str();
        }
        if (auto* ea = jn.field("edges"); ea && ea->isArr()) {
            for (const auto& je : ea->arr()) {
                MenuEdge e;
                if (auto* f = je.field("action")) e.action = f->str();
                if (auto* f = je.field("slot_label")) e.slotLabel = f->str();
                if (auto* f = je.field("to")) e.to = f->str();
                if (auto* f = je.field("kind")) e.kind = f->str();
                parseScpiPairMap(je.field("scpi_changes"), e.scpiChanges);
                parseScpiPairMap(je.field("variable_cw"), e.variableCw);
                parseScpiPairMap(je.field("variable_ccw"), e.variableCcw);
                node.edges.push_back(std::move(e));
            }
        }
        if (auto* ic = jn.field("inline_cycles"); ic && ic->isObj()) {
            for (const auto& [act, stepsVal] : ic->obj()) {
                if (!stepsVal.isArr()) continue;
                std::vector<InlineCycleStep> steps;
                for (const auto& js : stepsVal.arr()) {
                    InlineCycleStep st;
                    if (auto* f = js.field("step")) st.step = static_cast<int>(f->num());
                    if (auto* f = js.field("slot_label")) st.slotLabel = f->str();
                    parseScpiPairMap(js.field("scpi_changes_from_parent"), st.scpiChangesFromParent);
                    steps.push_back(std::move(st));
                }
                // Trim trailing wrap-around duplicate (when crawler took 1 extra click after returning to parent)
                if (steps.size() >= 2 && steps.back().scpiChangesFromParent == steps.front().scpiChangesFromParent &&
                    !steps.front().scpiChangesFromParent.empty()) {
                    steps.pop_back();
                }
                node.inlineCycles[act] = std::move(steps);
            }
        }
        if (auto* vp = jn.field("variable_probe"); vp && vp->isObj()) {
            parseScpiPairMap(vp->field("cw_scpi_changes"), node.variableCw);
            parseScpiPairMap(vp->field("ccw_scpi_changes"), node.variableCcw);
        }

        m_nodeOrder.push_back(node.id);
        m_nodes.emplace(node.id, std::move(node));
    }
    return !m_nodes.empty();
}

size_t GdsMenuModel::edgeCount() const {
    size_t n = 0;
    for (const auto& [id, node] : m_nodes) n += node.edges.size();
    return n;
}

std::vector<std::string> GdsMenuModel::rootNames() const {
    std::vector<std::string> out;
    out.reserve(m_roots.size());
    for (const auto& [k, _] : m_roots) out.push_back(k);
    std::sort(out.begin(), out.end());
    return out;
}

const MenuNode* GdsMenuModel::findNode(const std::string& id) const {
    auto it = m_nodes.find(id);
    return (it == m_nodes.end()) ? nullptr : &it->second;
}

const MenuNode* GdsMenuModel::currentNode() const {
    return findNode(m_currentNodeId);
}

bool GdsMenuModel::isSideMenuOpen() const {
    const auto* n = currentNode();
    return n && n->sideOpen;
}

std::string GdsMenuModel::language() const {
    return isSpanish() ? "SPANISH" : "ENGLISH";
}

bool GdsMenuModel::isSpanish() const {
    std::string u = m_settings.utility.language;
    for (char& c : u) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return u == "SPANISH" || u == "ES" || u == "ESP" || u == "ESPANOL" || u == "ESPAÑOL";
}

void GdsMenuModel::setLanguage(std::string_view lang) {
    std::string u(lang);
    for (char& c : u) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    if (u == "SPANISH" || u == "ES" || u == "ESP" || u == "ESPANOL" || u == "ESPAÑOL") {
        m_settings.utility.language = "SPANISH";
    } else {
        m_settings.utility.language = "ENGLISH";
    }
}

std::string GdsMenuModel::translateUiLabel(std::string_view text, bool spanish) {
    std::string out(text);
    if (!spanish || out.empty()) return out;
    auto replaceAll = [](std::string& s, std::string_view from, std::string_view to) {
        size_t pos = 0;
        while ((pos = s.find(from, pos)) != std::string::npos) {
            s.replace(pos, from.size(), to);
            pos += to.size();
        }
    };
    static constexpr std::pair<std::string_view, std::string_view> kDict[] = {
        {"Not supported for this model!", "¡No soportado en este modelo!"},
        {"Protected action", "Acción protegida"},
        {"File Utilities", "Util. Archivo"},
        {"Save To Image", "Guardar Imagen"},
        {"Save/Recall", "Guardar/Cargar"},
        {"System Info", "Info Sistema"},
        {"Self Cal", "Autocalib."},
        {"Erase Memory", "Borrar Mem."},
        {"Erase Disk", "Borrar Disco"},
        {"USB Device Port", "Puerto USB"},
        {"Function Module", "Módulo Func."},
        {"Probe Comp.", "Comp. Sonda"},
        {"Set to Defaults", "Valores Fábrica"},
        {"Setto Defaults", "Valores Fábrica"},
        {"Add Measurement", "Añadir Medida"},
        {"Remove Measurement", "Quitar Medida"},
        {"Display All", "Mostrar Todo"},
        {"Reference Levels", "Niveles Ref."},
        {"Event Table", "Tabla Eventos"},
        {"Define Inputs", "Definir Entradas"},
        {"Edit Labels", "Editar Etiquetas"},
        {"Edit Label", "Editar Etiqueta"},
        {"Go Back", "Volver"},
        {"Ink Saver", "Ahorro Tinta"},
        {"File Format", "Formato Arch."},
        {"Language", "Idioma"},
        {"Systems", "Sistema"},
        {"System", "Sistema"},
        {"Hardcopy", "Copia Pant."},
        {"Function", "Función"},
        {"Assign", "Asignar"},
        {"Computer", "Computadora"},
        {"Printer", "Impresora"},
        {"Frequency", "Frecuencia"},
        {"Coupling", "Acoplamiento"},
        {"Impedance", "Impedancia"},
        {"Invert", "Invertir"},
        {"Bandwidth", "Ancho Banda"},
        {"Expand", "Expandir"},
        {"By Ground", "Por Tierra"},
        {"By Center", "Por Centro"},
        {"Position", "Posición"},
        {"Voltage", "Voltaje"},
        {"Current", "Corriente"},
        {"Probe", "Sonda"},
        {"Source", "Fuente"},
        {"Trigger", "Disparo"},
        {"Slope", "Flanco"},
        {"Rising", "Subida"},
        {"Falling", "Bajada"},
        {"Holdoff", "Retención"},
        {"Normal", "Normal"},
        {"Mode", "Modo"},
        {"Type", "Tipo"},
        {"Edge", "Flanco"},
        {"Delay", "Retardo"},
        {"Pulse", "Pulso"},
        {"Measure", "Medida"},
        {"Gating", "Compuerta"},
        {"Screen", "Pantalla"},
        {"Statistics", "Estadísticas"},
        {"High-Low", "Alto-Bajo"},
        {"Acquire", "Adquisición"},
        {"Sample", "Muestra"},
        {"Average", "Promedio"},
        {"Peak Detect", "Det. Picos"},
        {"Record Length", "Long. Registro"},
        {"Display", "Pantalla"},
        {"Vectors", "Vectores"},
        {"Dots", "Puntos"},
        {"Persistence", "Persistencia"},
        {"Intensity", "Intensidad"},
        {"Graticule", "Retícula"},
        {"Threshold", "Umbral"},
        {"Configure", "Configurar"},
        {"Format", "Formato"},
        {"Label", "Etiqueta"},
        {"Return", "Volver"},
        {"Recall", "Cargar"},
        {"Save", "Guardar"},
        {"Help", "Ayuda"},
        {"Print", "Imprimir"},
        {"English", "Español"},
        {"more 1 of 3", "más 1 de 3"},
        {"more 2 of 3", "más 2 de 3"},
        {"more 3 of 3", "más 3 de 3"},
        {"Page 1", "Página 1"},
        {"Page 2", "Página 2"},
        {"Uninstall", "Desinstalar"},
    };
    for (const auto& [en, es] : kDict) {
        replaceAll(out, en, es);
    }
    return out;
}

std::string GdsMenuModel::sideHeader() const {
    const auto* n = currentNode();
    if (!n) return "";
    return translateUiLabel(n->sideHeader, isSpanish());
}

std::vector<MenuSlotView> GdsMenuModel::bottomSlots() const {
    const auto* n = currentNode();
    if (!n) return {};
    auto slots = n->bottomSlots;
    applyDynamicCycleLabel(slots);
    const bool es = isSpanish();
    if (n->root=="cursor") {
        const auto& c=m_settings.cursor;
        for (auto& cell : slots) {
            const int i=cell.slot;
            cell.active=(i==1 && c.hasH && !c.verticalTarget()) || (i==2 && c.hasV && c.verticalTarget());
            const char* selected=c.selection==1 ? " 1" : c.selection==2 ? " 2" : " 1+2";
            cell.label.clear();
            if ((i==1 && c.hasH) || (i==2 && c.hasV))
                cell.label=std::string(i==1 ? "H Cursor" : "V Cursor")+(cell.active ? selected : "");
            if (i==3 && c.hasH)
                cell.label=std::string(es ? "Unidad H: " : "H Unit: ")+
                    (c.hUnit=="RATIO" ? "%" : c.hUnit=="PHASE" ? "°" : c.hUnit=="HZ" ? "Hz" : "s");
            if (i==4 && c.hasH && (c.hUnit=="RATIO" || c.hUnit=="PHASE"))
                cell.label=c.hUnit=="RATIO" ? "H = 100%" : "H = 360°";
            if (i==5 && c.hasV)
                cell.label=std::string(es ? "Unidad V: " : "V Unit: ")+(c.vUnit=="PERCENT" ? "%" : "Base");
            if (i==6 && c.hasV && c.vUnit=="PERCENT") cell.label="V = 100%";
        }
        return slots;
    }
    if (n->root == "acquire") {
        auto fmtLen = [](int len) -> std::string {
            if (len >= 1000000) return std::to_string(len / 1000000) + "M";
            if (len >= 1000) return std::to_string(len / 1000) + "k";
            return std::to_string(len);
        };
        std::string modeTxt = (m_settings.acquire.mode == "PEAKDETECT") ? "Peak Detect"
            : (m_settings.acquire.mode == "AVERAGE") ? ("Average " + std::to_string(m_settings.acquire.averageCount))
            : (m_settings.acquire.mode == "HIGHRES") ? "High Res" : "Sample";
        std::vector<MenuSlotView> out = {
            {1, "f1", "Mode\n" + modeTxt, n->id == "acquire_001"},
            {2, "f2", "Reset H Pos\nto 0s", false},
            {3, "f3", std::string("XY\n") + (m_settings.acquire.xyMode ? "Triggered XY" : "OFF (YT)"), n->id == "acquire_002"},
            {4, "f4", "", false},
            {5, "f5", "Record Length\n" + fmtLen(m_settings.acquire.recordLength), n->id == "acquire_003"},
            {6, "f6", "", false},
            {7, "f7", std::string("Expand\n") + (m_settings.ch[0].expand == "CENTER" ? "By Center" : "By Ground"), false},
        };
        if (es) for (auto& sl : out) sl.label = translateUiLabel(sl.label, true);
        return out;
    }
    if (n->root == "display") {
        std::string persTxt = m_settings.display.persistenceInf ? "Infinite"
            : (m_settings.display.persistenceS <= 0.001 ? "OFF"
            : (std::to_string(int(std::llround(m_settings.display.persistenceS * 1000.0))) + " ms"));
        std::string gratTxt = (m_settings.display.graticule == "GRID") ? "Grid"
            : (m_settings.display.graticule == "CROSS") ? "Cross Hair"
            : (m_settings.display.graticule == "FRAME") ? "Frame" : "Full";
        std::vector<MenuSlotView> out = {
            {1, "f1", std::string("Display\n") + (m_settings.display.waveform == "DOTS" ? "Dots" : "Vectors"), false},
            {2, "f2", "Persistence\n" + persTxt, n->id == "display_001"},
            {3, "f3", "Intensity\n" + std::to_string(m_settings.display.intensityWaveform) + "%", n->id == "display_002"},
            {4, "f4", "", false},
            {5, "f5", "Graticule\n" + gratTxt, n->id == "display_003"},
            {6, "f6", "", false},
            {7, "f7", "", false},
        };
        if (es) for (auto& sl : out) sl.label = translateUiLabel(sl.label, true);
        return out;
    }
    if (n->root == "zoom") {
        auto fmtS = [](double s) -> std::string {
            char b[32];
            if (std::abs(s) >= 1.0) std::snprintf(b, sizeof(b), "%.2fs", s);
            else if (std::abs(s) >= 1e-3) std::snprintf(b, sizeof(b), "%.2fms", s * 1e3);
            else if (std::abs(s) >= 1e-6) std::snprintf(b, sizeof(b), "%.1fus", s * 1e6);
            else std::snprintf(b, sizeof(b), "%.0fns", s * 1e9);
            return b;
        };
        std::vector<MenuSlotView> out = {
            {1, "f1", "Zoom Pos\n" + fmtS(m_settings.timebase.windowPosition), true},
            {2, "f2", "Zoom Time/Div\n" + fmtS(m_settings.timebase.windowScale), false},
            {3, "f3", std::string("Zoom Step\n") + (m_settings.timebase.fineScale ? "Fine" : "Coarse"), false},
            {4, "f4", "Reset Zoom\n& H Pos 0s", false},
            {5, "f5", std::string("Play/Pause\n") + (m_settings.timebase.playingZoom ? "Playing" : "Paused"), m_settings.timebase.playingZoom},
            {6, "f6", "", false},
            {7, "f7", "", false},
        };
        if (es) for (auto& sl : out) sl.label = translateUiLabel(sl.label, true);
        return out;
    }
    if (n->root == "ref") {
        std::vector<MenuSlotView> out;
        for (int i = 0; i < 4; ++i) {
            out.push_back({i + 1, "f" + std::to_string(i + 1),
                           "R" + std::to_string(i + 1) + "\n" + (m_settings.ref[size_t(i)].display ? "ON" : "OFF"),
                           m_settings.activeRefSlot == i});
        }
        out.push_back({5, "f5", "Save CH1\nto R" + std::to_string(m_settings.activeRefSlot + 1), false});
        out.push_back({6, "f6", "", false});
        out.push_back({7, "f7", "", false});
        if (es) for (auto& sl : out) sl.label = translateUiLabel(sl.label, true);
        return out;
    }
    if (n->root == "bus") {
        std::vector<MenuSlotView> out = {
            {1, "f1", "Bus B1\n" + m_settings.bus.type, n->id == "bus_001"},
            {2, "f2", "Define\nInputs", n->id == "bus_002"},
            {3, "f3", "Threshold\n" + std::to_string(int(std::llround(m_settings.bus.threshold1V * 100.0)) / 100.0).substr(0, 4) + "V", n->id == "bus_003"},
            {4, "f4", "Configure\n" + std::to_string(m_settings.bus.baudRate), n->id == "bus_004"},
            {5, "f5", std::string("Bus Display\n") + (m_settings.bus.display ? "ON" : "OFF"), n->id == "bus_005"},
            {6, "f6", std::string("Event Table\n") + (m_settings.bus.eventTable ? "ON" : "OFF"), n->id == "bus_006"},
            {7, "f7", "Edit Labels", n->id == "bus_007"},
        };
        if (es) for (auto& sl : out) sl.label = translateUiLabel(sl.label, true);
        return out;
    }
    if (n->root == "save_recall") {
        std::vector<MenuSlotView> out = {
            {1, "f1", "Save Image\n(" + m_settings.hardcopy.saveFormat + ")", n->id == "save_recall_001"},
            {2, "f2", "Save Wfm\nCH" + std::to_string(m_settings.saveSource), n->id == "save_recall_002"},
            {3, "f3", "Save Setup\nS" + std::to_string(m_settings.saveSlot), n->id == "save_recall_003"},
            {4, "f4", "Recall Wfm\nR" + std::to_string(m_settings.activeRefSlot + 1), n->id == "save_recall_004"},
            {5, "f5", "Recall Setup\nS" + std::to_string(m_settings.saveSlot), n->id == "save_recall_005"},
            {6, "f6", "Edit File\nLabel", n->id == "save_recall_006"},
            {7, "f7", "", false},
        };
        if (es) for (auto& sl : out) sl.label = translateUiLabel(sl.label, true);
        return out;
    }
    if (n->root == "utility") {
        char pcBuf[32];
        std::snprintf(pcBuf, sizeof(pcBuf), "%.0fkHz", m_settings.utility.probeCompFreqHz / 1000.0);
        std::vector<MenuSlotView> out = {
            {1, "f1", es ? "Idioma\nEspañol" : "Language\nEnglish", n->id == "utility_001"},
            {2, "f2", "System", n->id == "utility_002" || n->id == "utility_006" || n->id == "utility_008"},
            {3, "f3", "", false},
            {4, "f4", "Hardcopy\n" + m_settings.hardcopy.mode, n->id == "utility_003"},
            {5, "f5", "File Utilities", false},
            {6, "f6", "I/O\n" + m_settings.utility.usbDevicePort, n->id == "utility_004" || n->id == "utility_007"},
            {7, "f7", std::string("Probe Comp.\n") + pcBuf, n->id == "utility_005"},
        };
        if (es) for (auto& sl : out) sl.label = translateUiLabel(sl.label, true);
        return out;
    }
    if (n->root == "app") {
        std::vector<MenuSlotView> out = {
            {1, "f1", "APP\n" + m_settings.app.activeApp, true},
            {2, "f2", "DVM\nCH" + std::to_string(m_settings.app.dvmSource), m_settings.app.activeApp == "DVM"},
            {3, "f3", "Go-NoGo\n±" + std::to_string(int(m_settings.app.goNoGoTolPct)) + "%", m_settings.app.activeApp == "GONOGO"},
            {4, "f4", "Filter\n" + m_settings.app.filterType, m_settings.app.activeApp == "FILTER"},
            {5, "f5", std::string("DataLog\n") + (m_settings.app.dataLogOn ? "RUN" : "OFF"), m_settings.app.activeApp == "DATALOG"},
            {6, "f6", "", false},
            {7, "f7", "APP Off", false},
        };
        if (es) for (auto& sl : out) sl.label = translateUiLabel(sl.label, true);
        return out;
    }
    if ((n->id == "utility_000" || n->root == "utility") && !slots.empty() && slots[0].slot == 1) {
        slots[0].label = es ? "Idioma\nEspañol" : "Language\nEnglish";
    }
    if (es) {
        for (auto& sl : slots) sl.label = translateUiLabel(sl.label, true);
    }
    return slots;
}

std::vector<MenuSlotView> GdsMenuModel::sideSlots() const {
    const auto* n = currentNode();
    if (!n) return {};
    const bool es = isSpanish();
    auto tr = [&](std::vector<MenuSlotView> v) {
        if (es) for (auto& sl : v) sl.label = translateUiLabel(sl.label, true);
        return v;
    };
    if (n->id == "utility_001") {
        // Explicit bilingual selector on Utility -> Language (English default, optional Spanish)
        return {
            MenuSlotView{1, "side1", "English", !es},
            MenuSlotView{2, "side2", "Español", es},
        };
    }
    if (n->id == "acquire_001") {
        return tr({
            {1, "side1", "Sample", m_settings.acquire.mode == "SAMPLE"},
            {2, "side2", "Peak Detect", m_settings.acquire.mode == "PEAKDETECT"},
            {3, "side3", "Average\n" + std::to_string(m_settings.acquire.averageCount), m_settings.acquire.mode == "AVERAGE"},
            {4, "side4", "High Res", m_settings.acquire.mode == "HIGHRES"},
            {5, "side5", "", false},
        });
    }
    if (n->id == "acquire_002") {
        return tr({
            {1, "side1", "OFF (YT)", !m_settings.acquire.xyMode},
            {2, "side2", "Triggered XY", m_settings.acquire.xyMode},
        });
    }
    if (n->id == "acquire_003") {
        const int rl = m_settings.acquire.recordLength;
        return tr({
            {1, "side1", "1k points", rl == 1000},
            {2, "side2", "10k points", rl == 10000},
            {3, "side3", "100k points", rl == 100000},
            {4, "side4", "1M points", rl == 1000000},
            {5, "side5", "10M points", rl == 10000000},
        });
    }
    if (n->id == "display_001") {
        std::string pt = m_settings.display.persistenceInf ? "Infinite"
            : (m_settings.display.persistenceS <= 0.001 ? "OFF"
            : (std::to_string(int(std::llround(m_settings.display.persistenceS * 1000.0))) + " ms"));
        return tr({
            {1, "side1", "Time\n" + pt, true},
            {2, "side2", "Clear\nPersistence", false},
        });
    }
    if (n->id == "display_002") {
        return tr({
            {1, "side1", "Waveform\n" + std::to_string(m_settings.display.intensityWaveform) + "%", m_lastSideAction != "side2"},
            {2, "side2", "Graticule\n" + std::to_string(m_settings.display.intensityGraticule) + "%", m_lastSideAction == "side2"},
            {3, "side3", "Backlight\n80%", false},
            {4, "side4", "Auto-Dim\nOFF", false},
            {5, "side5", "Default\n50%", false},
        });
    }
    if (n->id == "display_003") {
        const auto& g = m_settings.display.graticule;
        return tr({
            {1, "side1", "Full", g == "FULL"},
            {2, "side2", "Grid", g == "GRID"},
            {3, "side3", "Cross Hair", g == "CROSS"},
            {4, "side4", "Frame", g == "FRAME"},
        });
    }
    if (n->id == "utility_002") {
        return tr({
            {1, "side1", "System Info", m_settings.utility.systemInfoOpen},
            {2, "side2", "SPC", m_settings.utility.spcDone},
            {3, "side3", "Erase Memory", false},
            {4, "side4", "Erase Disk", false},
            {5, "side5", "more 1 of 3", false},
        });
    }
    if (n->id == "utility_003") {
        return tr({
            {1, "side1", "Function\n" + m_settings.hardcopy.mode, false},
            {2, "side2", std::string("Ink Saver\n") + (m_settings.hardcopy.saveInkSaver ? "ON" : "OFF"), false},
            {3, "side3", "File Format\n" + m_settings.hardcopy.saveFormat, false},
            {4, "side4", "Assign\n" + m_settings.hardcopy.assign, false},
        });
    }
    if (n->id == "utility_004" || n->id == "utility_007") {
        return tr({
            {1, "side1", "Computer", m_settings.utility.usbDevicePort == "COMPUTER"},
            {2, "side2", "Printer", m_settings.utility.usbDevicePort == "PRINTER"},
            {5, "side5", "Go Back", false},
        });
    }
    if (n->id == "utility_005") {
        char fBuf[32], dBuf[32];
        std::snprintf(fBuf, sizeof(fBuf), "%.0f kHz", m_settings.utility.probeCompFreqHz / 1000.0);
        std::snprintf(dBuf, sizeof(dBuf), "%.0f%%", m_settings.utility.probeCompDutyPct);
        return tr({
            {1, "side1", std::string("Frequency\n") + fBuf, m_lastSideAction != "side2"},
            {2, "side2", std::string("Duty Cycle\n") + dBuf, m_lastSideAction == "side2"},
            {3, "side3", "Set to Defaults", false},
        });
    }
    if (n->id == "bus_001") {
        return tr({
            {1, "side1", "Bus Type\n" + m_settings.bus.type, true},
            {2, "side2", std::string("Display\n") + (m_settings.bus.display ? "ON" : "OFF"), m_settings.bus.display},
            {4, "side4", "Source\nCH1/CH2", false},
        });
    }
    if (n->id == "bus_003") {
        char tb[24];
        std::snprintf(tb, sizeof(tb), "%.2f V", m_settings.bus.threshold1V);
        return tr({
            {1, "side1", "Select Tx", false},
            {2, "side2", std::string("Threshold\n") + tb, true},
            {3, "side3", "Preset TTL\n1.40 V", false},
        });
    }
    if (n->id == "bus_004") {
        return tr({
            {1, "side1", "Baud Rate\n" + std::to_string(m_settings.bus.baudRate), true},
            {2, "side2", "Data Bits\n" + std::to_string(m_settings.bus.dataBits), false},
            {3, "side3", "Parity\n" + m_settings.bus.parity, false},
        });
    }
    if (n->id == "bus_006") {
        return tr({
            {1, "side1", std::string("Event Table\n") + (m_settings.bus.eventTable ? "ON" : "OFF"), m_settings.bus.eventTable},
            {2, "side2", "Save Table", false},
        });
    }
    if (n->id == "save_recall_001") {
        return tr({
            {1, "side1", "Format\n" + m_settings.hardcopy.saveFormat, false},
            {2, "side2", std::string("Ink Saver\n") + (m_settings.hardcopy.saveInkSaver ? "ON" : "OFF"), false},
            {4, "side4", "Save Now", false},
        });
    }
    if (n->id == "save_recall_002") {
        return tr({
            {1, "side1", "From CH" + std::to_string(m_settings.saveSource), false},
            {2, "side2", "To R" + std::to_string(m_settings.activeRefSlot + 1), false},
            {4, "side4", "Save Now", false},
        });
    }
    if (n->id == "save_recall_003" || n->id == "save_recall_005") {
        return tr({
            {1, "side1", "Setup Slot\nS" + std::to_string(m_settings.saveSlot), true},
            {2, "side2", "Next Slot", false},
            {4, "side4", n->id == "save_recall_003" ? "Save Now" : "Recall Now", false},
        });
    }
    if (n->id == "save_recall_004") {
        return tr({
            {1, "side1", "From R" + std::to_string(m_settings.activeRefSlot + 1), true},
            {4, "side4", "Recall Now", false},
        });
    }
    if (n->id == "ref_001" || n->id == "ref_005") {
        const auto& rf = m_settings.ref[size_t(std::clamp(m_settings.activeRefSlot, 0, 3))];
        return tr({
            {1, "side1", std::string("R") + std::to_string(m_settings.activeRefSlot + 1) + (rf.display ? " ON" : " OFF"), rf.display},
            {2, "side2", "Capture\nCH1", false},
            {3, "side3", "Capture\nCH2", false},
            {4, "side4", "Ref Details", m_settings.refDetailsOpen},
            {5, "side5", "Clear Ref", false},
        });
    }
    if (n->id == "app_001") {
        return tr({
            {1, "side1", "DVM", m_settings.app.activeApp == "DVM"},
            {2, "side2", "Go-NoGo", m_settings.app.activeApp == "GONOGO"},
            {3, "side3", "Digital Filter", m_settings.app.activeApp == "FILTER"},
            {4, "side4", "DataLog", m_settings.app.activeApp == "DATALOG"},
            {5, "side5", "APP Off", m_settings.app.activeApp == "NONE"},
        });
    }
    auto slots = n->sideSlots;
    if (es) {
        for (auto& sl : slots) sl.label = translateUiLabel(sl.label, true);
    }
    return slots;
}

void GdsMenuModel::applyDynamicCycleLabel(std::vector<MenuSlotView>& slots) const {
    const auto* n = currentNode();
    if (!n) return;
    for (auto& sl : slots) {
        auto itC = n->inlineCycles.find(sl.key);
        if (itC == n->inlineCycles.end() || itC->second.empty()) continue;
        std::string ck = n->id + "|" + sl.key;
        auto itPos = m_cyclePos.find(ck);
        if (itPos != m_cyclePos.end() && itPos->second > 0) {
            int idx = (itPos->second - 1) % static_cast<int>(itC->second.size());
            if (!itC->second[static_cast<size_t>(idx)].slotLabel.empty()) {
                sl.label = itC->second[static_cast<size_t>(idx)].slotLabel;
            }
        }
    }
}

void GdsMenuModel::applyScpiPairs(const std::map<std::string, std::pair<std::string, std::string>>& changes, bool useNewVal) {
    for (const auto& [k, pair] : changes) {
        const std::string& targetVal = useNewVal ? pair.second : pair.first;
        m_scpi.applyAtlasKeyValue(k, targetVal);
    }
    auto warn = m_settings.enforceConstraints();
    if (!warn.empty()) m_popupMessage = warn;
}

void GdsMenuModel::resetDefault() {
    m_settings.resetDefault();
    m_currentNodeId.clear();
    m_currentRoot.clear();
    m_lastSideAction.clear();
    m_cyclePos.clear();
    m_popupMessage.clear();
}

void GdsMenuModel::closeMenu() {
    m_currentNodeId.clear();
    m_currentRoot.clear();
    m_lastSideAction.clear();
    m_settings.helpOpen = false;
}

ScpiResult GdsMenuModel::executeScpi(std::string_view cmd) {
    auto res = m_scpi.execute(cmd);
    if (res.mutated) {
        std::string u(cmd);
        for (char& c : u) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        if (u.find("*RST") != std::string::npos) {
            m_currentNodeId.clear();
            m_currentRoot.clear();
            m_cyclePos.clear();
            m_popupMessage.clear();
        }
    }
    return res;
}

ActionFeedback GdsMenuModel::pressKey(std::string_view keyToken) {
    ActionFeedback fb;
    const std::string key = canonicalKey(keyToken);
    m_popupMessage.clear();

    if (key == "power") {
        m_settings.powerOn = !m_settings.powerOn;
        if (!m_settings.powerOn) closeMenu();
        fb.handled = true;
        fb.settingsChanged = true;
        fb.statusMessage = m_settings.powerOn ? "GDS-1202B Power ON" : "GDS-1202B Power OFF";
        return fb;
    }
    if (!m_settings.powerOn) {
        fb.handled = true;
        fb.statusMessage = "GDS-1202B apagado";
        return fb;
    }

    // Verified GDS-1202B unsupported keys (Phase 1 live sweep + Manual p.18)
    if (key == "option" || key == "search" || key == "search_left" || key == "search_right" || key == "set_clear") {
        fb.handled = true;
        fb.supportedOn1202B = false;
        m_popupMessage = translateUiLabel("Not supported for this model!", isSpanish());
        fb.popupMessage = m_popupMessage;
        fb.statusMessage = m_popupMessage;
        fb.currentNodeId = m_currentNodeId;
        return fb;
    }

    // Help mode toggle (verified Phase 1: KEY 34 toggles Help; KEY 24 does NOT exit Help while active)
    if (key == "help") {
        m_settings.helpOpen = !m_settings.helpOpen;
        if (m_settings.helpOpen) {
            auto it = m_roots.find("help");
            m_currentNodeId = (it != m_roots.end()) ? it->second : "help_000";
            m_currentRoot = "help";
        } else {
            m_currentNodeId.clear();
            m_currentRoot.clear();
        }
        fb.handled = true;
        fb.menuChanged = true;
        fb.currentNodeId = m_currentNodeId;
        fb.statusMessage = m_settings.helpOpen ? "Help System ON" : "Help System OFF";
        return fb;
    }
    if (m_settings.helpOpen) {
        // Inside Help mode, pressing another panel key shows its help topic (and Menu Off exits Help)
        if (key == "menu_off") {
            closeMenu();
            fb.handled = true;
            fb.menuChanged = true;
            fb.statusMessage = "Help System OFF";
            return fb;
        }
        fb.handled = true;
        fb.currentNodeId = m_currentNodeId;
        fb.statusMessage = "Help topic: " + key;
        return fb;
    }

    // Direct non-menu action keys
    if (key == "default") {
        resetDefault();
        fb.handled = true;
        fb.menuChanged = true;
        fb.settingsChanged = true;
        fb.statusMessage = "Default setup restored";
        return fb;
    }
    if (key == "menu_off") {
        fb.handled = true;
        fb.menuChanged = isMenuOpen();
        closeMenu();
        fb.statusMessage = "Menu Off";
        return fb;
    }
    if (key == "runstop") {
        m_settings.run = !m_settings.run;
        m_settings.singleArmed = false;
        fb.handled = true;
        fb.settingsChanged = true;
        fb.currentNodeId = m_currentNodeId;
        fb.statusMessage = m_settings.run ? "Run" : "Stop";
        return fb;
    }
    if (key == "single") {
        m_settings.run = true;
        m_settings.singleArmed = true;
        fb.handled = true;
        fb.settingsChanged = true;
        fb.currentNodeId = m_currentNodeId;
        fb.statusMessage = "Single armed";
        return fb;
    }
    if (key == "autoset") {
        fb.handled = true;
        fb.requestedAutoset = true;
        fb.settingsChanged = true;
        fb.currentNodeId = m_currentNodeId;
        fb.statusMessage = "Autoset";
        return fb;
    }
    if (key == "trig_50") {
        fb.handled = true;
        fb.requestedTrig50 = true;
        fb.settingsChanged = true;
        fb.currentNodeId = m_currentNodeId;
        fb.statusMessage = "Trigger Level set to 50%";
        return fb;
    }
    if (key == "trig_force") {
        fb.handled = true;
        fb.requestedForceTrig = true;
        fb.settingsChanged = true;
        fb.currentNodeId = m_currentNodeId;
        fb.statusMessage = "Force Trigger";
        return fb;
    }
    if (key == "hardcopy") {
        fb.handled = true;
        fb.requestedHardcopy = true;
        fb.currentNodeId = m_currentNodeId;
        fb.statusMessage = "Hardcopy (" + m_settings.hardcopy.mode + " " + m_settings.hardcopy.assign + ")";
        return fb;
    }
    if (key == "play_pause") {
        m_settings.timebase.playingZoom = !m_settings.timebase.playingZoom;
        if (m_settings.timebase.playingZoom) {
            m_settings.timebase.mode = "WINDOW";
            if (auto it = m_roots.find("zoom"); it != m_roots.end()) {
                m_currentNodeId = it->second;
                m_currentRoot = "zoom";
                fb.menuChanged = true;
            }
        }
        fb.handled = true;
        fb.settingsChanged = true;
        fb.currentNodeId = m_currentNodeId;
        fb.statusMessage = m_settings.timebase.playingZoom ? "Zoom Play" : "Zoom Pause";
        return fb;
    }
    // GDS-1000B User Manual pp. 59–64. The atlas only sampled the H menu:
    // its F3 snapshots contain displayed Hz/%/degrees, not new positions in seconds.
    if (m_currentRoot=="cursor" && (key=="select" || key=="f1" || key=="f2" ||
                                   key=="f3" || key=="f4" || key=="f5" || key=="f6")) {
        auto& c=m_settings.cursor;
        fb.handled=true;
        fb.currentNodeId=m_currentNodeId;
        if (key=="select" || key=="f1" || key=="f2") {
            const bool y=key=="select" ? c.verticalTarget() : key=="f2";
            if (y ? !c.hasV : !c.hasH) return fb;
            c.selectLine(y);
        } else if (key=="f3" && c.hasH) {
            c.hUnit=c.hUnit=="SECONDS" ? "HZ" : c.hUnit=="HZ" ? "RATIO" :
                    c.hUnit=="RATIO" ? "PHASE" : "SECONDS";
        } else if (key=="f5" && c.hasV) {
            c.vUnit=c.vUnit=="BASE" ? "PERCENT" : "BASE";
        } else if ((key=="f4" && c.hasH && (c.hUnit=="RATIO" || c.hUnit=="PHASE")) ||
                   (key=="f6" && c.hasV && c.vUnit=="PERCENT")) {
            const double span=key=="f4" ? c.h2Div-c.h1Div : c.v2Div-c.v1Div;
            if (!std::isfinite(span) || span==0.) {
                fb.statusMessage="Coincident cursor references";
                return fb;
            }
            (key=="f4" ? c.refH : c.refV)=span;
        } else return fb;
        fb.menuChanged=true;
        fb.statusMessage=c.verticalTarget() ? "V Cursor" : "H Cursor";
        return fb;
    }
    if (key == "select") {
        fb.handled = true;
        fb.currentNodeId = m_currentNodeId;
        fb.statusMessage = "Select";
        return fb;
    }

    // Function-key root openers (ch1, ch2, trigger, measure, cursor, math, acquire, display, zoom, utility, save_recall, ref, bus, app)
    if (auto itRoot = m_roots.find(key); itRoot != m_roots.end()) {
        // Real GDS-1202B behavior:
        // - Pressing CH1/CH2 when OFF turns it ON and opens its menu; pressing again while its menu is already open turns it OFF!
        if (key == "ch1") {
            if (!m_settings.ch[0].display) {
                m_settings.ch[0].display = true;
                m_settings.enforceConstraints();
                m_currentNodeId = itRoot->second;
                m_currentRoot = key;
                fb.settingsChanged = true;
            } else if (m_currentRoot == "ch1") {
                m_settings.ch[0].display = false;
                closeMenu();
                fb.settingsChanged = true;
            } else {
                m_currentNodeId = itRoot->second;
                m_currentRoot = key;
            }
        } else if (key == "ch2") {
            if (!m_settings.ch[1].display) {
                m_settings.ch[1].display = true;
                m_settings.enforceConstraints();
                m_currentNodeId = itRoot->second;
                m_currentRoot = key;
                fb.settingsChanged = true;
            } else if (m_currentRoot == "ch2") {
                m_settings.ch[1].display = false;
                closeMenu();
                fb.settingsChanged = true;
            } else {
                m_currentNodeId = itRoot->second;
                m_currentRoot = key;
            }
        } else if (key == "zoom") {
            if (m_settings.timebase.mode == "WINDOW") {
                m_settings.timebase.mode = "MAIN";
                closeMenu();
            } else {
                m_settings.timebase.mode = "WINDOW";
                m_settings.timebase.windowScale = std::max(kSdivLadder.front(), m_settings.timebase.scale * 0.2);
                m_currentNodeId = itRoot->second;
                m_currentRoot = key;
            }
            fb.settingsChanged = true;
        } else if (key == "cursor") {
            auto& c=m_settings.cursor;
            if (m_currentRoot=="cursor" && c.mode!="OFF" && c.mode!="HORIZONTAL") {
                c.mode="OFF";
                c.hasH=c.hasV=c.selectedY=false;
                closeMenu();
            } else {
                if (c.mode=="OFF") c.mode="HORIZONTAL";
                else if (m_currentRoot=="cursor") c.mode="BOTH";
                c.hasH=c.mode!="VERTICAL";
                c.hasV=c.mode!="HORIZONTAL";
                c.selectedY=c.hasV;
                m_currentNodeId=itRoot->second;
                m_currentRoot=key;
            }
            c.selection=1;
            fb.settingsChanged=true;
        } else {
            // Standard function keys toggle closed if pressed again on the same root!
            if (m_currentRoot == key) {
                closeMenu();
            } else {
                m_currentNodeId = itRoot->second;
                m_currentRoot = key;
                // Apply root node's scpi_diff_from_default if any (e.g. math display or cursor)
                if (const auto* rn = currentNode()) {
                    for (const auto& [sk, sv] : rn->scpiDiffFromDefault) {
                        if (m_scpi.applyAtlasKeyValue(sk, sv)) fb.settingsChanged = true;
                    }
                }
            }
        }
        m_lastSideAction.clear();
        fb.handled = true;
        fb.menuChanged = true;
        fb.currentNodeId = m_currentNodeId;
        fb.popupMessage = m_popupMessage;
        fb.statusMessage = m_currentNodeId.empty() ? (key + " closed") : (key + " -> " + m_currentNodeId);
        return fb;
    }

    // Softkey transitions inside an open atlas node (f1..f7, side1..side5)
    const MenuNode* node = currentNode();
    if (!node) {
        fb.handled = false;
        fb.statusMessage = "No open menu for " + key;
        return fb;
    }

    // If we're on a side_menu node and user presses a bottom softkey (f1..f7), find the parent bottom_menu node!
    const MenuNode* dispatchNode = node;
    if (key.starts_with("f") && node->nodeRole == "side_menu") {
        // Walk up path to find the nearest bottom_menu ancestor (or root)
        if (auto itRoot = m_roots.find(node->root); itRoot != m_roots.end()) {
            // Check if current node itself has an edge for f_i first
            bool hasOwn = false;
            for (const auto& e : node->edges) if (e.action == key) { hasOwn = true; break; }
            if (!hasOwn) {
                if (const auto* parent = findNode(itRoot->second)) {
                    dispatchNode = parent;
                }
            }
        }
    }

    // Interactive Utility -> Language selector (utility_001): Side1 = English, Side2 = Español
    if (node->id == "utility_001" && (key == "side1" || key == "side2")) {
        setLanguage(key == "side2" ? "SPANISH" : "ENGLISH");
        m_lastSideAction = key;
        fb.handled = true;
        fb.menuChanged = true;
        fb.settingsChanged = true;
        fb.currentNodeId = m_currentNodeId;
        fb.statusMessage = isSpanish() ? "Idioma GDS-1202B -> Español" : "GDS-1202B Language -> English";
        return fb;
    }

    // Semantic panel actions on nodes where menu_atlas.json had noop edges (preserving exact edge.to graph for verifyAllAtlasEdges!)
    auto applySemanticAction = [&](const std::string& nid, const std::string& k) -> std::string {
        // Acquire
        if (nid == "acquire_001") {
            if (k == "side1") { m_settings.acquire.mode = "SAMPLE"; return "Acquire: Sample"; }
            if (k == "side2") { m_settings.acquire.mode = "PEAKDETECT"; return "Acquire: Peak Detect"; }
            if (k == "side3") {
                if (m_settings.acquire.mode == "AVERAGE") {
                    auto it = std::find(kAverageCounts.begin(), kAverageCounts.end(), m_settings.acquire.averageCount);
                    size_t idx = (it != kAverageCounts.end()) ? (size_t(it - kAverageCounts.begin()) + 1) % kAverageCounts.size() : 1;
                    m_settings.acquire.averageCount = kAverageCounts[idx];
                }
                m_settings.acquire.mode = "AVERAGE";
                return "Acquire: Average " + std::to_string(m_settings.acquire.averageCount);
            }
            if (k == "side4") { m_settings.acquire.mode = "HIGHRES"; return "Acquire: High Res"; }
        }
        if (nid == "acquire_002") {
            if (k == "side1") { m_settings.acquire.xyMode = false; m_settings.timebase.mode = "MAIN"; return "XY: OFF (YT)"; }
            if (k == "side2") { m_settings.acquire.xyMode = true; m_settings.timebase.mode = "XY"; return "XY: Triggered XY"; }
        }
        if (nid == "acquire_003" && k.starts_with("side")) {
            int s = k.back() - '1';
            if (s >= 0 && s < int(kRecordLengths.size())) {
                m_settings.acquire.recordLength = kRecordLengths[size_t(s)];
                return "Record Length: " + std::to_string(m_settings.acquire.recordLength);
            }
        }
        if (nid.starts_with("acquire_") && k == "f2") {
            m_settings.timebase.position = 0.0;
            return "Horizontal Position = 0s";
        }
        if (nid.starts_with("acquire_") && k == "f7") {
            const std::string nextExp = (m_settings.ch[0].expand == "CENTER") ? "GROUND" : "CENTER";
            m_settings.ch[0].expand = m_settings.ch[1].expand = nextExp;
            return "Expand: " + nextExp;
        }
        // Display
        if (nid.starts_with("display_") && k == "f1") {
            m_settings.display.waveform = (m_settings.display.waveform == "DOTS") ? "VECTOR" : "DOTS";
            return "Display: " + m_settings.display.waveform;
        }
        if (nid == "display_001") {
            if (k == "side1") {
                if (m_settings.display.persistenceInf) { m_settings.display.persistenceInf = false; m_settings.display.persistenceS = 0.0; }
                else if (m_settings.display.persistenceS <= 0.001) m_settings.display.persistenceS = 0.24;
                else if (m_settings.display.persistenceS < 1.0) m_settings.display.persistenceS = 1.0;
                else if (m_settings.display.persistenceS < 4.0) m_settings.display.persistenceS = 4.0;
                else m_settings.display.persistenceInf = true;
                return "Persistence updated";
            }
            if (k == "side2") { m_settings.display.persistenceInf = false; m_settings.display.persistenceS = 0.0; return "Persistence cleared"; }
        }
        if (nid == "display_002") {
            if (k == "side1") { m_settings.display.intensityWaveform = (m_settings.display.intensityWaveform >= 100) ? 20 : m_settings.display.intensityWaveform + 10; return "Waveform Intensity " + std::to_string(m_settings.display.intensityWaveform) + "%"; }
            if (k == "side2") { m_settings.display.intensityGraticule = (m_settings.display.intensityGraticule >= 100) ? 20 : m_settings.display.intensityGraticule + 10; return "Graticule Intensity " + std::to_string(m_settings.display.intensityGraticule) + "%"; }
            if (k == "side5") { m_settings.display.intensityWaveform = 50; m_settings.display.intensityGraticule = 50; return "Intensity Default 50%"; }
        }
        if (nid == "display_003") {
            if (k == "side1") { m_settings.display.graticule = "FULL"; return "Graticule: Full"; }
            if (k == "side2") { m_settings.display.graticule = "GRID"; return "Graticule: Grid"; }
            if (k == "side3") { m_settings.display.graticule = "CROSS"; return "Graticule: Cross Hair"; }
            if (k == "side4") { m_settings.display.graticule = "FRAME"; return "Graticule: Frame"; }
        }
        // Zoom
        if (nid == "zoom_000") {
            if (k == "f3") { m_settings.timebase.fineScale = !m_settings.timebase.fineScale; return m_settings.timebase.fineScale ? "Zoom Step: Fine" : "Zoom Step: Coarse"; }
            if (k == "f4") { m_settings.timebase.position = 0.0; m_settings.timebase.windowPosition = 0.0; return "Zoom & H Pos reset to 0s"; }
            if (k == "f5") { m_settings.timebase.playingZoom = !m_settings.timebase.playingZoom; return m_settings.timebase.playingZoom ? "Zoom Play" : "Zoom Pause"; }
        }
        // Ref R1..R4
        if (nid.starts_with("ref_")) {
            if (k == "f1" || k == "f2" || k == "f3" || k == "f4") {
                int slot = k.back() - '1';
                if (m_settings.activeRefSlot == slot) m_settings.ref[size_t(slot)].display = !m_settings.ref[size_t(slot)].display;
                else { m_settings.activeRefSlot = slot; m_settings.ref[size_t(slot)].display = true; }
                return "Ref R" + std::to_string(slot + 1) + (m_settings.ref[size_t(slot)].display ? " ON" : " OFF");
            }
            if ((nid == "ref_001" || nid == "ref_005") && k == "side1") {
                auto& rf = m_settings.ref[size_t(std::clamp(m_settings.activeRefSlot, 0, 3))];
                rf.display = !rf.display;
                return "Ref R" + std::to_string(m_settings.activeRefSlot + 1) + (rf.display ? " ON" : " OFF");
            }
            if ((nid == "ref_001" || nid == "ref_005") && k == "side4") {
                m_settings.refDetailsOpen = !m_settings.refDetailsOpen;
                return m_settings.refDetailsOpen ? "Ref Details ON" : "Ref Details OFF";
            }
            if ((nid == "ref_001" || nid == "ref_005") && k == "side5") {
                auto& rf = m_settings.ref[size_t(std::clamp(m_settings.activeRefSlot, 0, 3))];
                rf.display = false; rf.samples.clear();
                return "Ref R" + std::to_string(m_settings.activeRefSlot + 1) + " cleared";
            }
        }
        // Bus
        if (nid == "bus_001") {
            if (k == "side1") {
                static constexpr const char* kBusTypes[] = {"UART", "I2C", "SPI", "CAN", "LIN"};
                size_t cur = 0;
                for (size_t i = 0; i < 5; ++i) if (m_settings.bus.type == kBusTypes[i]) cur = i;
                m_settings.bus.type = kBusTypes[(cur + 1) % 5];
                m_settings.bus.display = true;
                return "Bus Type: " + m_settings.bus.type;
            }
            if (k == "side2") { m_settings.bus.display = !m_settings.bus.display; return m_settings.bus.display ? "Bus Display ON" : "Bus Display OFF"; }
        }
        if (nid == "bus_003" && k == "side3") { m_settings.bus.threshold1V = 1.4; m_settings.bus.threshold2V = 1.4; return "Bus Threshold: TTL 1.40 V"; }
        if (nid == "bus_004") {
            if (k == "side1") {
                static constexpr int kBauds[] = {9600, 19200, 38400, 57600, 115200};
                size_t cur = 0;
                for (size_t i = 0; i < 5; ++i) if (m_settings.bus.baudRate == kBauds[i]) cur = i;
                m_settings.bus.baudRate = kBauds[(cur + 1) % 5];
                return "UART Baud: " + std::to_string(m_settings.bus.baudRate);
            }
            if (k == "side2") { m_settings.bus.dataBits = (m_settings.bus.dataBits == 8) ? 7 : 8; return "UART Bits: " + std::to_string(m_settings.bus.dataBits); }
            if (k == "side3") {
                m_settings.bus.parity = (m_settings.bus.parity == "NONE") ? "EVEN" : (m_settings.bus.parity == "EVEN" ? "ODD" : "NONE");
                return "UART Parity: " + m_settings.bus.parity;
            }
        }
        if (nid == "bus_006" && k == "side1") {
            m_settings.bus.eventTable = !m_settings.bus.eventTable;
            if (m_settings.bus.eventTable) m_settings.bus.display = true;
            return m_settings.bus.eventTable ? "Bus Event Table ON" : "Bus Event Table OFF";
        }
        // Save/Recall S1..S20
        if (nid == "save_recall_001") {
            if (k == "side1") { m_settings.hardcopy.saveFormat = (m_settings.hardcopy.saveFormat == "PNG") ? "BMP" : "PNG"; return "Image Format: " + m_settings.hardcopy.saveFormat; }
            if (k == "side2") { m_settings.hardcopy.saveInkSaver = !m_settings.hardcopy.saveInkSaver; return m_settings.hardcopy.saveInkSaver ? "Ink Saver ON" : "Ink Saver OFF"; }
            if (k == "side4") { fb.requestedHardcopy = true; return "Save Image requested"; }
        }
        if (nid == "save_recall_002") {
            if (k == "side1") { m_settings.saveSource = (m_settings.saveSource == 1) ? 2 : 1; return "Save Wfm Source: CH" + std::to_string(m_settings.saveSource); }
            if (k == "side2") { m_settings.activeRefSlot = (m_settings.activeRefSlot + 1) % 4; return "Target Ref: R" + std::to_string(m_settings.activeRefSlot + 1); }
        }
        if (nid == "save_recall_003" || nid == "save_recall_005") {
            if (k == "side1" || k == "side2") {
                m_settings.saveSlot = (m_settings.saveSlot % 20) + 1;
                return "Setup Slot: S" + std::to_string(m_settings.saveSlot);
            }
            if (k == "side4") {
                const std::string cmd = (nid == "save_recall_003" ? "*SAV " : "*RCL ") + std::to_string(m_settings.saveSlot);
                m_scpi.execute(cmd);
                return (nid == "save_recall_003" ? "Saved Setup S" : "Recalled Setup S") + std::to_string(m_settings.saveSlot);
            }
        }
        // Utility
        if (nid == "utility_002") {
            if (k == "side1") { m_settings.utility.systemInfoOpen = !m_settings.utility.systemInfoOpen; return m_settings.utility.systemInfoOpen ? "System Info ON" : "System Info OFF"; }
            if (k == "side2") { m_settings.utility.spcDone = true; return "Signal Path Compensation OK"; }
        }
        if (nid == "utility_003") {
            if (k == "side1") { m_settings.hardcopy.mode = (m_settings.hardcopy.mode == "SAVE") ? "PRINT" : "SAVE"; return "Hardcopy Mode: " + m_settings.hardcopy.mode; }
            if (k == "side2") { m_settings.hardcopy.saveInkSaver = !m_settings.hardcopy.saveInkSaver; return m_settings.hardcopy.saveInkSaver ? "Ink Saver ON" : "Ink Saver OFF"; }
            if (k == "side3") { m_settings.hardcopy.saveFormat = (m_settings.hardcopy.saveFormat == "PNG") ? "BMP" : "PNG"; return "Hardcopy Format: " + m_settings.hardcopy.saveFormat; }
            if (k == "side4") {
                m_settings.hardcopy.assign = (m_settings.hardcopy.assign == "IMAGE") ? "WAVEFORM"
                    : (m_settings.hardcopy.assign == "WAVEFORM" ? "SETUP" : (m_settings.hardcopy.assign == "SETUP" ? "ALL" : "IMAGE"));
                return "Hardcopy Assign: " + m_settings.hardcopy.assign;
            }
        }
        if (nid == "utility_004" || nid == "utility_007") {
            if (k == "side1") { m_settings.utility.usbDevicePort = "COMPUTER"; return "USB Port: Computer"; }
            if (k == "side2") { m_settings.utility.usbDevicePort = "PRINTER"; return "USB Port: Printer"; }
        }
        if (nid == "utility_005") {
            if (k == "side1") {
                static constexpr double kPcFreqs[] = {1000.0, 2000.0, 5000.0, 10000.0, 50000.0, 100000.0, 200000.0};
                size_t cur = 0;
                for (size_t i = 0; i < 7; ++i) if (std::abs(m_settings.utility.probeCompFreqHz - kPcFreqs[i]) < 50.0) cur = i;
                m_settings.utility.probeCompFreqHz = kPcFreqs[(cur + 1) % 7];
                return "Probe Comp Freq: " + std::to_string(int(m_settings.utility.probeCompFreqHz / 1000.0)) + " kHz";
            }
            if (k == "side2") {
                static constexpr double kPcDuties[] = {50.0, 25.0, 75.0, 10.0, 90.0};
                size_t cur = 0;
                for (size_t i = 0; i < 5; ++i) if (std::abs(m_settings.utility.probeCompDutyPct - kPcDuties[i]) < 1.0) cur = i;
                m_settings.utility.probeCompDutyPct = kPcDuties[(cur + 1) % 5];
                return "Probe Comp Duty: " + std::to_string(int(m_settings.utility.probeCompDutyPct)) + "%";
            }
            if (k == "side3") { m_settings.utility.probeCompFreqHz = 1000.0; m_settings.utility.probeCompDutyPct = 50.0; return "Probe Comp Default (1 kHz 50%)"; }
        }
        // APP (DVM, Go-NoGo, Digital Filter, DataLog)
        if (nid.starts_with("app_")) {
            if (k == "f2" || (nid == "app_001" && k == "side1")) {
                if (m_settings.app.activeApp == "DVM") m_settings.app.dvmSource = (m_settings.app.dvmSource == 1) ? 2 : 1;
                m_settings.app.activeApp = "DVM";
                return "APP: DVM (CH" + std::to_string(m_settings.app.dvmSource) + ")";
            }
            if (k == "f3" || (nid == "app_001" && k == "side2")) {
                if (m_settings.app.activeApp == "GONOGO") m_settings.app.goNoGoTolPct = (m_settings.app.goNoGoTolPct >= 20.0) ? 5.0 : m_settings.app.goNoGoTolPct + 5.0;
                m_settings.app.activeApp = "GONOGO";
                return "APP: Go-NoGo (±" + std::to_string(int(m_settings.app.goNoGoTolPct)) + "%)";
            }
            if (k == "f4" || (nid == "app_001" && k == "side3")) {
                if (m_settings.app.activeApp == "FILTER") m_settings.app.filterType = (m_settings.app.filterType == "LOWPASS") ? "HIGHPASS" : "LOWPASS";
                m_settings.app.activeApp = "FILTER";
                return "APP: Digital Filter (" + m_settings.app.filterType + ")";
            }
            if (k == "f5" || (nid == "app_001" && k == "side4")) {
                m_settings.app.activeApp = "DATALOG";
                m_settings.app.dataLogOn = !m_settings.app.dataLogOn;
                return m_settings.app.dataLogOn ? "APP: DataLog RUN" : "APP: DataLog PAUSE";
            }
            if (k == "f7" || (nid == "app_001" && k == "side5")) {
                m_settings.app.activeApp = "NONE";
                m_settings.app.dataLogOn = false;
                return "APP: OFF";
            }
        }
        return {};
    };

    for (const auto& edge : dispatchNode->edges) {
        if (edge.action != key) continue;
        fb.handled = true;

        if (edge.kind == "modal_guarded") {
            m_popupMessage = "Protected action (" + edge.slotLabel + ")";
            fb.popupMessage = m_popupMessage;
            fb.currentNodeId = m_currentNodeId;
            fb.statusMessage = m_popupMessage;
            return fb;
        }
        if (edge.kind == "noop") {
            const std::string sem = applySemanticAction(dispatchNode->id, key);
            if (!sem.empty()) {
                if (key.starts_with("side")) m_lastSideAction = key;
                fb.settingsChanged = true;
                fb.menuChanged = true;
                fb.statusMessage = sem;
            } else {
                fb.statusMessage = key + " (no change)";
            }
            fb.currentNodeId = m_currentNodeId;
            return fb;
        }
        if (edge.kind == "close" || edge.to == "CLOSED") {
            applyScpiPairs(edge.scpiChanges, true);
            closeMenu();
            fb.menuChanged = true;
            fb.settingsChanged = !edge.scpiChanges.empty();
            fb.statusMessage = key + " closed menu";
            return fb;
        }
        if (edge.kind == "inline_cycle") {
            auto itC = dispatchNode->inlineCycles.find(key);
            if (itC != dispatchNode->inlineCycles.end() && !itC->second.empty()) {
                std::string ck = dispatchNode->id + "|" + key;
                int nSteps = static_cast<int>(itC->second.size());
                int nextPos = (m_cyclePos[ck] + 1) % nSteps;
                m_cyclePos[ck] = nextPos;
                if (nextPos == 0 || itC->second[static_cast<size_t>(nextPos - 1)].scpiChangesFromParent.empty()) {
                    // Wrapped back to parent default value (stored as .first in step 1!)
                    applyScpiPairs(itC->second[0].scpiChangesFromParent, false);
                } else {
                    const auto& st = itC->second[static_cast<size_t>(nextPos - 1)];
                    applyScpiPairs(st.scpiChangesFromParent, true);
                }
                fb.settingsChanged = true;
                fb.menuChanged = true;
            } else if (!edge.scpiChanges.empty()) {
                applyScpiPairs(edge.scpiChanges, true);
                fb.settingsChanged = true;
            }
            m_currentNodeId = dispatchNode->id;
            fb.currentNodeId = m_currentNodeId;
            fb.popupMessage = m_popupMessage;
            fb.statusMessage = key + " cycled";
            return fb;
        }

        // open_submenu, menu_switch, submenu_page, side_select
        if (!edge.scpiChanges.empty()) {
            applyScpiPairs(edge.scpiChanges, true);
            fb.settingsChanged = true;
        }
        if (const std::string sem = applySemanticAction(dispatchNode->id, key); !sem.empty()) {
            fb.settingsChanged = true;
            fb.statusMessage = sem;
        }
        if (key.starts_with("side")) {
            m_lastSideAction = key;
        } else {
            m_lastSideAction.clear();
        }
        if (!edge.to.empty() && edge.to != "CAPPED" && findNode(edge.to)) {
            if (edge.to != m_currentNodeId) {
                m_currentNodeId = edge.to;
                fb.menuChanged = true;
            }
        }
        fb.currentNodeId = m_currentNodeId;
        fb.popupMessage = m_popupMessage;
        if (fb.statusMessage.empty()) fb.statusMessage = key + " -> " + m_currentNodeId;
        return fb;
    }

    // Handle direct semantic softkeys that don't have an edge in menu_atlas.json (e.g. APP F2..F7, Ref F5, Zoom F5)
    if (const std::string sem = applySemanticAction(dispatchNode->id, key); !sem.empty()) {
        fb.handled = true;
        fb.settingsChanged = true;
        fb.menuChanged = true;
        fb.currentNodeId = m_currentNodeId;
        fb.statusMessage = sem;
        return fb;
    }

    fb.currentNodeId = m_currentNodeId;
    fb.statusMessage = "Unmapped softkey " + key + " in " + m_currentNodeId;
    return fb;
}

ActionFeedback GdsMenuModel::turnEncoder(std::string_view encoderToken, int deltaSteps) {
    ActionFeedback fb;
    if (!m_settings.powerOn || deltaSteps == 0) {
        fb.handled = true;
        return fb;
    }
    const std::string enc = canonicalEncoder(encoderToken);
    fb.handled = true;
    fb.currentNodeId = m_currentNodeId;

    auto stepVdiv = [&](ChannelSettings& ch) {
        double unscaled = ch.scale / std::max(1e-6, ch.probeRatio);
        int idx = GdsSettings::nearestVdivIndex(unscaled);
        idx = std::clamp(idx + deltaSteps, 0, static_cast<int>(kVdivLadder.size()) - 1);
        ch.scale = kVdivLadder[static_cast<size_t>(idx)] * ch.probeRatio;
        fb.settingsChanged = true;
    };

    if (enc == "vdiv1") {
        stepVdiv(m_settings.ch[0]);
        fb.statusMessage = "CH1 V/div updated";
        return fb;
    }
    if (enc == "vdiv2") {
        stepVdiv(m_settings.ch[1]);
        fb.statusMessage = "CH2 V/div updated";
        return fb;
    }
    if (enc == "sdiv") {
        int idx = GdsSettings::nearestSdivIndex(m_settings.timebase.scale);
        idx = std::clamp(idx + deltaSteps, 0, static_cast<int>(kSdivLadder.size()) - 1);
        m_settings.timebase.scale = kSdivLadder[static_cast<size_t>(idx)];
        fb.settingsChanged = true;
        fb.statusMessage = "Time/div updated";
        return fb;
    }
    if (enc == "vpos1") {
        m_settings.ch[0].positionV += deltaSteps * (0.04 * m_settings.ch[0].scale);
        fb.settingsChanged = true;
        fb.statusMessage = "CH1 Position updated";
        return fb;
    }
    if (enc == "vpos2") {
        m_settings.ch[1].positionV += deltaSteps * (0.04 * m_settings.ch[1].scale);
        fb.settingsChanged = true;
        fb.statusMessage = "CH2 Position updated";
        return fb;
    }
    if (enc == "hpos") {
        // Real GDS-1202B verified: +1 CW step moves timebase.position by -0.01 * scale (-100ns at 10us/div)
        m_settings.timebase.position -= deltaSteps * (0.01 * m_settings.timebase.scale);
        fb.settingsChanged = true;
        fb.statusMessage = "Horizontal Position updated";
        return fb;
    }
    if (enc == "trig") {
        double sc = (m_settings.trigger.source == "CH2") ? m_settings.ch[1].scale : m_settings.ch[0].scale;
        m_settings.trigger.levelHighV += deltaSteps * (0.04 * sc);
        fb.settingsChanged = true;
        fb.statusMessage = "Trigger Level updated";
        return fb;
    }
    if (enc=="var" && m_currentRoot=="cursor") {
        fb.settingsChanged=m_settings.cursor.moveSelected(deltaSteps);
        fb.statusMessage=m_settings.cursor.verticalTarget() ? "V Cursor" : "H Cursor";
        return fb;
    }
    if (enc == "var") {
        if (const auto* n = currentNode()) {
            if (n->id == "utility_001") {
                setLanguage(isSpanish() ? "ENGLISH" : "SPANISH");
                fb.menuChanged = true;
                fb.settingsChanged = true;
                fb.statusMessage = isSpanish() ? "Idioma GDS-1202B -> Español" : "GDS-1202B Language -> English";
                return fb;
            }
            // Accumulating continuous VARIABLE adjustments per active submenu
            if (n->id == "acquire_001" && m_settings.acquire.mode == "AVERAGE") {
                auto it = std::find(kAverageCounts.begin(), kAverageCounts.end(), m_settings.acquire.averageCount);
                int idx = (it != kAverageCounts.end()) ? int(it - kAverageCounts.begin()) : 1;
                idx = std::clamp(idx + deltaSteps, 0, int(kAverageCounts.size()) - 1);
                m_settings.acquire.averageCount = kAverageCounts[size_t(idx)];
                fb.menuChanged = fb.settingsChanged = true;
                fb.statusMessage = "Average: " + std::to_string(m_settings.acquire.averageCount);
                return fb;
            }
            if (n->id == "display_001") {
                static constexpr double kPers[] = {0.0, 0.016, 0.08, 0.24, 0.5, 1.0, 2.0, 4.0, -1.0};
                int cur = m_settings.display.persistenceInf ? 8 : 3;
                if (!m_settings.display.persistenceInf) {
                    double best = 1e9;
                    for (int i = 0; i < 8; ++i) {
                        double e = std::abs(m_settings.display.persistenceS - kPers[i]);
                        if (e < best) { best = e; cur = i; }
                    }
                }
                cur = std::clamp(cur + deltaSteps, 0, 8);
                m_settings.display.persistenceInf = (cur == 8);
                m_settings.display.persistenceS = (cur == 8) ? 4.0 : kPers[cur];
                fb.menuChanged = fb.settingsChanged = true;
                fb.statusMessage = m_settings.display.persistenceInf ? "Persistence: Infinite" : "Persistence updated";
                return fb;
            }
            if (n->id == "display_002") {
                if (m_lastSideAction == "side2") {
                    m_settings.display.intensityGraticule = std::clamp(m_settings.display.intensityGraticule + deltaSteps * 5, 10, 100);
                    fb.statusMessage = "Graticule Intensity: " + std::to_string(m_settings.display.intensityGraticule) + "%";
                } else {
                    m_settings.display.intensityWaveform = std::clamp(m_settings.display.intensityWaveform + deltaSteps * 5, 10, 100);
                    fb.statusMessage = "Waveform Intensity: " + std::to_string(m_settings.display.intensityWaveform) + "%";
                }
                fb.menuChanged = fb.settingsChanged = true;
                return fb;
            }
            if (n->id == "zoom_000") {
                const double step = (m_settings.timebase.fineScale ? 0.05 : 0.25) * m_settings.timebase.scale;
                m_settings.timebase.windowPosition = std::clamp(
                    m_settings.timebase.windowPosition + deltaSteps * step,
                    -4.5 * m_settings.timebase.scale, 4.5 * m_settings.timebase.scale);
                fb.menuChanged = fb.settingsChanged = true;
                fb.statusMessage = "Zoom Position adjusted";
                return fb;
            }
            if (n->id == "utility_005") {
                if (m_lastSideAction == "side2") {
                    m_settings.utility.probeCompDutyPct = std::clamp(m_settings.utility.probeCompDutyPct + deltaSteps * 5.0, 5.0, 95.0);
                    fb.statusMessage = "Probe Comp Duty: " + std::to_string(int(m_settings.utility.probeCompDutyPct)) + "%";
                } else {
                    m_settings.utility.probeCompFreqHz = std::clamp(m_settings.utility.probeCompFreqHz + deltaSteps * 1000.0, 1000.0, 200000.0);
                    fb.statusMessage = "Probe Comp Freq: " + std::to_string(int(m_settings.utility.probeCompFreqHz / 1000.0)) + " kHz";
                }
                fb.menuChanged = fb.settingsChanged = true;
                return fb;
            }
            if (n->id == "bus_003") {
                m_settings.bus.threshold1V = std::clamp(m_settings.bus.threshold1V + deltaSteps * 0.1, -5.0, 5.0);
                m_settings.bus.threshold2V = m_settings.bus.threshold1V;
                fb.menuChanged = fb.settingsChanged = true;
                fb.statusMessage = "Bus Threshold adjusted";
                return fb;
            }
            if (n->id == "save_recall_003" || n->id == "save_recall_005") {
                m_settings.saveSlot = std::clamp(m_settings.saveSlot + deltaSteps, 1, 20);
                fb.menuChanged = fb.settingsChanged = true;
                fb.statusMessage = "Setup Slot: S" + std::to_string(m_settings.saveSlot);
                return fb;
            }
            if (n->root == "app" && m_settings.app.activeApp == "GONOGO") {
                m_settings.app.goNoGoTolPct = std::clamp(m_settings.app.goNoGoTolPct + deltaSteps * 1.0, 1.0, 30.0);
                fb.menuChanged = fb.settingsChanged = true;
                fb.statusMessage = "Go-NoGo Tolerance: ±" + std::to_string(int(m_settings.app.goNoGoTolPct)) + "%";
                return fb;
            }
            if (n->root == "app" && m_settings.app.activeApp == "FILTER") {
                m_settings.app.filterCutoffHz = std::clamp(m_settings.app.filterCutoffHz * std::pow(1.25, deltaSteps), 100.0, 50e6);
                fb.menuChanged = fb.settingsChanged = true;
                fb.statusMessage = "Filter Cutoff adjusted";
                return fb;
            }
            // Apply atlas-recorded Variable knob SCPI binding if active on current side menu / selected item
            const std::map<std::string, std::pair<std::string, std::string>>* vmap = nullptr;
            if (!m_lastSideAction.empty()) {
                for (const auto& e : n->edges) {
                    if (e.action == m_lastSideAction) {
                        vmap = (deltaSteps > 0) ? &e.variableCw : &e.variableCcw;
                        break;
                    }
                }
            }
            if ((!vmap || vmap->empty())) {
                vmap = (deltaSteps > 0) ? &n->variableCw : &n->variableCcw;
            }
            if (vmap && !vmap->empty()) {
                applyScpiPairs(*vmap, true);
                fb.settingsChanged = true;
                fb.statusMessage = "Variable adjusted";
                return fb;
            }
        }
        fb.statusMessage = "Variable knob";
        return fb;
    }

    fb.handled = false;
    return fb;
}

ActionFeedback GdsMenuModel::pushKnob(std::string_view knobToken) {
    ActionFeedback fb;
    if (!m_settings.powerOn) { fb.handled = true; return fb; }
    const std::string knob = canonicalKnobPush(knobToken);
    fb.handled = true;
    fb.currentNodeId = m_currentNodeId;

    if (knob == "vpos1") {
        m_settings.ch[0].positionV = 0.0;
        fb.settingsChanged = true;
        fb.statusMessage = "CH1 Position set to 0";
        return fb;
    }
    if (knob == "vpos2") {
        m_settings.ch[1].positionV = 0.0;
        fb.settingsChanged = true;
        fb.statusMessage = "CH2 Position set to 0";
        return fb;
    }
    if (knob == "hpos") {
        m_settings.timebase.position = 0.0;
        fb.settingsChanged = true;
        fb.statusMessage = "Horizontal Position set to 0";
        return fb;
    }
    if (knob == "trig") {
        m_settings.trigger.levelHighV = 0.0;
        fb.settingsChanged = true;
        fb.statusMessage = "Trigger Level set to 0";
        return fb;
    }
    if (knob == "var") {
        return pressKey("select");
    }
    fb.handled = false;
    return fb;
}

AtlasWalkResult GdsMenuModel::verifyAllAtlasEdges() const {
    AtlasWalkResult res;
    res.totalRoots = m_roots.size();
    res.totalNodes = m_nodeOrder.size();

    GdsMenuModel scratch;
    scratch.m_roots = m_roots;
    scratch.m_nodes = m_nodes;
    scratch.m_nodeOrder = m_nodeOrder;

    for (const auto& nid : m_nodeOrder) {
        const auto* node = findNode(nid);
        if (!node) continue;

        // First verify reachability of the node from Default via its BFS key path
        scratch.resetDefault();
        for (const auto& stepKey : node->path) {
            scratch.pressKey(stepKey);
        }
        const bool reached = (scratch.currentNodeId() == node->id);
        if (reached) {
            ++res.reachableNodes;
        } else {
            res.divergences.push_back("UNREACHABLE:" + node->id + " (got '" + scratch.currentNodeId() + "')");
        }

        // Verify every outgoing edge of this node
        for (const auto& edge : node->edges) {
            ++res.totalEdges;
            scratch.resetDefault();
            for (const auto& stepKey : node->path) {
                scratch.pressKey(stepKey);
            }
            if (scratch.currentNodeId() != node->id) {
                res.divergences.push_back("PATH_FAIL:" + node->id + ":" + edge.action);
                continue;
            }
            const auto fb = scratch.pressKey(edge.action);
            bool ok = fb.handled;
            if (ok) {
                if (edge.kind == "close" || edge.to == "CLOSED") {
                    ok = !scratch.isMenuOpen();
                } else if (edge.kind == "modal_guarded") {
                    // utility_001:side1/side2 are interactive English/Spanish selectors in our bilingual core
                    if (node->id == "utility_001" && (edge.action == "side1" || edge.action == "side2")) {
                        ok = fb.settingsChanged && scratch.currentNodeId() == node->id;
                    } else {
                        ok = !fb.popupMessage.empty() && scratch.currentNodeId() == node->id;
                    }
                } else if (edge.kind == "noop" || edge.to == "CAPPED" || edge.to.empty()) {
                    ok = (scratch.currentNodeId() == node->id);
                } else if (edge.kind == "inline_cycle") {
                    ok = (scratch.currentNodeId() == node->id);
                    if (ok) {
                        auto itC = node->inlineCycles.find(edge.action);
                        if (itC != node->inlineCycles.end() && !itC->second.empty()) {
                            // Step through the remaining inline cycle steps to confirm full wrap-around
                            ++res.inlineStepsVerified;
                            for (size_t s = 1; s < itC->second.size(); ++s) {
                                auto fbc = scratch.pressKey(edge.action);
                                if (!fbc.handled || scratch.currentNodeId() != node->id) {
                                    ok = false;
                                    break;
                                }
                                ++res.inlineStepsVerified;
                            }
                        }
                    }
                } else {
                    ok = (scratch.currentNodeId() == edge.to);
                }
            }
            if (ok) {
                ++res.matchedEdges;
            } else {
                res.divergences.push_back(
                    "EDGE_MISMATCH:" + node->id + ":" + edge.action +
                    " (kind=" + edge.kind + " expected=" + edge.to + " got=" + scratch.currentNodeId() + ")");
            }
        }
    }
    return res;
}

} // namespace gds1202b
