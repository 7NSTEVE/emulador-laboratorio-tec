#pragma once
// kicad_exporter — Real KiCad 10 (.kicad_sch S-expression) exporter and
// pure C++23 live 2D SVG schematic renderer for the TEC EL-2110 Electronics Lab Emulator.
// Pure C++23 STL (zero Qt dependencies); depends only on lab_circuit.h data structures.

#include "lab_circuit.h"

#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <utility>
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
                                      const std::string& title = "EL-2110 Bench");

struct KiCadFootprintOption {
    std::string kind;
    std::string footprint;
    std::string pinMapNote;
};

// Catalog of verified local KiCad 10 footprints whose pad numbers match bench symbol pins 1-to-1.
std::vector<KiCadFootprintOption> supportedKiCadFootprints();
std::vector<std::string> supportedKiCadFootprintsForKind(const std::string& kind);
std::string supportedKiCadFootprintsToJson();

// Catalog of verified standard SMD footprints (R_0805, C_0805, SOT-23, SOIC-8).
std::vector<KiCadFootprintOption> supportedSmdFootprints();

// Detect differential pairs (*_P/*_N, *_DP/*_DN, *+/*-) from a list of net names.
std::vector<std::pair<std::string, std::string>> detectDifferentialPairs(
    const std::vector<std::string>& netNames);

// Opt-in instance footprints. Keys are exact, unique, nonempty BenchComp::id values,
// not generated KiCad references. Only verified local KiCad 10 pad-matched footprints
// from supportedKiCadFootprints() are accepted. No package or rating is inferred.
// Throws std::invalid_argument for an unknown or incompatible mapping.
std::string exportBenchKiCadSchematicWithFootprints(
    const lab::LabBenchState& st, const std::string& title,
    const std::map<std::string, std::string>& footprints);

// Export a DRC-clean 2-layer or 4-layer KiCad 10 PCB (.kicad_pcb S-expression) with Edge.Cuts
// outline, board-local THT footprints matching every bench component/source pinout (0 DRC warnings
// under --severity-all), netlist declarations, stackup, and collision-free Manhattan routing with
// vias (F.Cu/B.Cu for 2 layers; F.Cu/In1.Cu/In2.Cu/B.Cu for 4 layers).
std::string exportBenchKiCadPcb(
    const lab::LabBenchState& st,
    const std::string& title = "EL-2110 PCB",
    const std::map<std::string, std::string>& footprints = {},
    int copperLayers = 2);

// Export a DRC-clean 6-layer or 8-layer KiCad 10 PCB using multilayer A* routing,
// controlled-impedance differential-pair routing (e.g. 90 Ohm USB / 100 Ohm LVDS) with
// serpentine length-matching, optional GND/PWR copper zones with stitching vias, and FR-4 / RO4350B stackups.
std::string exportControlledImpedanceKiCadPcb(
    int copperLayers,
    double targetZdiffOhms = 90.0,
    double pairSpacingMm = 0.18,
    const std::string& title = "Controlled Impedance Multilayer PCB",
    bool includeCopperZones = true,
    bool useRogers4350B = false);

// Native board editor. Coordinates are millimetres from the top left of
// Edge.Cuts. A layout references pads, never arbitrary user-supplied nets:
// connectivity, pad order and pitch are derived from the same resolved bench
// as the standalone KiCad export. Footprints are educational carriers,
// not manufacturer-verified packages suitable for direct fabrication.
struct PcbPad {
    std::string number, role, net, endpoint;
    double offsetY = 0.; // local Y; e.g. the off-axis 3386P wiper
    std::optional<double> offsetX{}; // Absolute local X for non-inline rows, anchored on pad 1.
    [[nodiscard]] double localX(std::size_t i, double pitch) const {
        return offsetX.value_or(static_cast<double>(i) * pitch);
    }
};
// KiCad F.CrtYd centreline, not the physical body or a copper keepout.
// Inner box + swept radius: also represents a disk (point) or capsule (line).
struct PcbCourtyard {
    double x1, y1, x2, y2, radius;
};
struct PcbPart {
    std::string ref, id, kind, value, footprint;
    bool source = false;
    double pitch = 2.54, padWidth = 1.6, padHeight = 1.6;
    std::vector<PcbPad> pads; // physical order, starting at the anchor
    bool circularFirst = false;
    double drill = 0.85;
    double corner = .25; // KiCad pad 1 corner radius / min(width,height)
    bool libraryPads = false; // true only for exact pad/tool profiles, not body geometry
    double v1Width = 1.6, v1Height = 1.6; // compatibility with .tecpcb v1 fingerprints
    std::optional<PcbCourtyard> courtyard{}; // mm relative to pad one; unknown stays unknown
};
struct PcbPoint {
    double x = 0., y = 0.;
};
struct PcbPlacement {
    std::string ref;
    double x = 0., y = 0.;
    int turn = 0; // clockwise quarter-turns about pad one
};
struct PcbTrack {
    std::string from, to; // e.g. "R1.2", "D1.1"
    std::string layer = "F.Cu";
    double width = .3;
    std::vector<PcbPoint> bends;
};
struct PcbLayout {
    double width = 80., height = 50.;
    std::vector<PcbPlacement> placements;
    std::vector<PcbTrack> tracks;
};
struct PcbMounting {
    struct Conflict { std::string a, b; double gapMm; };
    int known = 0, unknown = 0, placed = 0;
    int count = 0; // number of overlaps; at most 64 examples exposed to UI
    std::vector<Conflict> conflicts;
    std::vector<std::string> affected;
};
// Inspection metadata only; neither changes the draft nor enters its fingerprint.
// A missing kind means that the diagnostic has no geometric target.
struct PcbIssueLocation {
    std::string kind;
    PcbPoint point{};
    int track = -1, peer = -1; // indices into the layout under review
    std::string pad, part, other;
};
struct PcbReview {
    int unplaced = 0, unrouted = 0, disconnected = 0, singletonNets = 0;
    double copperLength = 0.;
    std::vector<std::string> issues;
    std::vector<std::pair<std::string, std::string>> airwires;
    // Advisory only. Preserve export of the educational board after electrical checks.
    PcbMounting mounting;
    bool issuesTruncated = false;
    std::vector<PcbIssueLocation> locations; // same order and cap as issues
    [[nodiscard]] bool ready() const {
        return unplaced == 0 && unrouted == 0 && issues.empty();
    }
};
std::vector<PcbPart> describeBenchPcb(
    const lab::LabBenchState& st, const std::map<std::string,std::string>& footprints = {});
PcbReview inspectPcbLayout(const std::vector<PcbPart>& parts, const PcbLayout& layout);
std::string exportManualKiCadPcb(
    const lab::LabBenchState& st, const PcbLayout& layout,
    const std::map<std::string,std::string>& footprints = {},
    const std::string& title = "EL-2110 PCB",
    int copperLayers = 2);

struct GerberExportResult {
    bool ok = false;
    std::string error;
    std::vector<std::string> filesWritten;
    int apertureCount = 0;
    int drillHits = 0;
};

// Exporta paquete de manufactura RS-274X Gerber (F.Cu, B.Cu, Edge.Cuts, F.SilkS) + Excellon NC-Drill (.drl).
GerberExportResult exportPcbGerberAndDrill(
    const lab::LabBenchState& st,
    const PcbLayout* manualLayout,
    const std::map<std::string, std::string>& footprints,
    const std::filesystem::path& outDir);

// Coordinates in the final SVG viewBox. IDs are the physical bench keys,
// never auto-generated KiCad references or source aliases.
struct SchematicTarget {
    std::string id;
    double x, y, width, height;
};

// Export a crisp, standalone 2D IEEE/IEC vector SVG schematic (960x560 viewBox)
// with zero external process latency, orthogonal net routing, colored node badges,
// optional live node voltage annotations from LabBenchOutput, selection highlight, and fault overlays.
std::string exportBenchSchematicSvg(const lab::LabBenchState& st,
                                    const lab::LabBenchOutput* out = nullptr,
                                    const std::string& title = "EL-2110 Schematic",
                                    const std::string& selectedCompId = "",
                                    std::vector<SchematicTarget>* targets = nullptr);

// Compute topology counts, net list, reference list, and RFC 8259 JSON summary for MCP tools.
SchematicSummary summarizeBenchSchematic(const lab::LabBenchState& st);

} // namespace lab::schematics
