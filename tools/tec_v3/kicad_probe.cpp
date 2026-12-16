// Standalone fixture bridge for the native KiCad exporter and importer.
// From a VS x64 shell at repository root, with labengine.lib already built:
// cl /std:c++latest /Zc:__cplusplus /utf-8 /EHsc /MD /DNDEBUG /Isrc tools\tec_v3\kicad_probe.cpp build\labengine.lib /Fobuild\kicad_probe.obj /Febuild\kicad_probe.exe /link advapi32.lib crypt32.lib winhttp.lib user32.lib shell32.lib ole32.lib uuid.lib
#include "importers/universal_format_importers.h"
#include "schematics/kicad_exporter.h"
#include "curriculum/json_text.h"
#include <iostream>
#include <string>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

using lab::curriculum::detail::num;
using lab::curriculum::detail::q;

static std::string divider(bool edited) {
    auto state = lab::makePresetBench(0);
    state.dmm.probeR.clear();
    state.dmm.probeB.clear();
    state.gen.on = false;
    state.psu.voltage = 5;
    state.psu.ch1On = true;
    state.comps.at(0).nominal = state.comps.at(0).actual = 1000;
    state.comps.at(1).nominal = state.comps.at(1).actual = edited ? 1000 : 2000;
    return lab::schematics::exportBenchKiCadSchematic(state, "TEC DC topology control");
}

// Bound recursion before the legacy parser, and never silently flatten sheets.
static const char* preflight(std::string_view data) {
    unsigned depth = 0;
    bool quoted = false;
    for (std::size_t i = 0; i < data.size(); ++i) {
        const char c = data[i];
        if (quoted && c == '\\') { ++i; continue; }
        if (c == '"') { quoted = !quoted; continue; }
        if (quoted) continue;
        if (c == '(') {
            if (++depth > 48) return "depth_limit";
            const auto pos = data.find_first_not_of(" \t\r\n", i + 1);
            if (pos == data.npos) return "truncated_input";
            const auto end = data.find_first_of(" \t\r\n()", pos);
            const auto head = data.substr(pos, end - pos);
            if (head == "sheet" || head == "hierarchical_label") return "unsupported_hierarchy";
            if (head == "bus" || head == "bus_entry" || head == "mirror") return "unsupported_geometry";
        } else if (c == ')') {
            if (!depth) return "unbalanced";
            --depth;
        }
    }
    return (depth || quoted) ? "truncated_input" : nullptr;
}

// The fixture driver invokes this path for bounded synthetic data only.
static int inspect() {
    std::string text(65537, '\0');
    std::cin.read(text.data(), text.size());
    text.resize(static_cast<std::size_t>(std::cin.gcount()));
    if (text.empty() || text.size() > 65536) return 2;
    if (const auto* reason = preflight(text)) {
        std::cout << "{\"diagnostic\":" << q(reason) << "}\n";
        return 1;
    }
    const auto row = lab::importers::importKicadSchText(text);
    if (!row.ok || !row.unsupportedLines.empty()) return 2;
    std::cout << "{\"sha256\":" << q(row.sha256)
              << ",\"version\":" << q(row.metadata.at("kicad_version"))
              << ",\"wires\":" << row.metadata.at("wire_count")
              << ",\"labels\":" << row.metadata.at("label_count")
              << ",\"components\":[";
    bool comma = false;
    for (const auto& el : row.elements) {
        if (comma) std::cout << ',';
        comma = true;
        const bool resistor = el.kind == lab::Element::Kind::Resistor;
        if (!resistor && el.kind != lab::Element::Kind::VSource) return 2;
        std::cout << "{\"id\":" << q(el.id)
                  << ",\"kind\":" << q(resistor ? "R" : "V")
                  << ",\"value\":" << num(resistor ? el.R : el.source.value)
                  << ",\"pins\":[" << q(el.a) << ',' << q(el.b) << "]}";
    }
    std::cout << "]}\n";
    return 0;
}

int main(int argc, char** argv) {
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    if (argc != 2) return 2;
    try {
        const std::string mode = argv[1];
        if (mode == "inspect") return inspect();
        if (mode != "original" && mode != "edited") return 2;
        std::cout << divider(mode == "edited");
        return 0;
    } catch (const std::exception&) {
        return 2;
    }
}
