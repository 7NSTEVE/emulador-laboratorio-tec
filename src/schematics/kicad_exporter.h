#pragma once
// kicad_exporter — Real KiCad 10 (.kicad_sch S-expression) exporter and
// pure C++23 live 2D SVG schematic renderer for the TEC EL-2110 Electronics Lab Emulator.
// Pure C++23 STL (zero Qt dependencies); depends only on lab_circuit.h data structures.

#include "lab_circuit.h"

#include <string>
#include <vector>

namespace lab::schematics {

struct SchematicSummary {
    int componentCount = 0;      // Number of bench components (BenchComp)
    int sourceCount = 0;         // Number of wired bench sources (PSU_CH1/2, GEN_CH1/2)
    int netCount = 0;            // Number of distinct electrical nets (including GND if present)
    int pinCount = 0;            // Total electrical pins across components and sources
    int wireCount = 0;           // Number of physical breadboard jumper wires
    int faultCount = 0;          // Number of components with latched failure state
    bool hasGround = false;      // True if reference ground net ("0" / "GND") is present
    std::vector<std::string> netNames;
    std::vector<std::string> componentRefs;
    std::string jsonSummary;     // Strict RFC 8259 JSON summary for MCP tools
};

// Export a self-contained KiCad 10 S-expression schematic (.kicad_sch) with embedded
// lib_symbols, orthogonal wires, net labels, power:GND + PWR_FLAG, deterministic UUIDs,
// and KiCad 10 symbol instances. Compatible with `kicad-cli sch export svg` and `sch erc`.
std::string exportBenchKiCadSchematic(const lab::LabBenchState& st,
                                      const std::string& title = "TEC EL-2110 Bench");

// Export a crisp, standalone 2D IEEE/IEC vector SVG schematic (960x560 viewBox)
// with zero external process latency, orthogonal net routing, colored node badges,
// optional live node voltage annotations from LabBenchOutput, and fault highlights.
std::string exportBenchSchematicSvg(const lab::LabBenchState& st,
                                    const lab::LabBenchOutput* out = nullptr,
                                    const std::string& title = "TEC EL-2110 Schematic");

// Compute topology counts, net list, reference list, and RFC 8259 JSON summary for MCP tools.
SchematicSummary summarizeBenchSchematic(const lab::LabBenchState& st);

} // namespace lab::schematics
