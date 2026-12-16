#pragma once
#include "lab_circuit.h"
#include "digital/digital_engine.h"
#include <filesystem>
#include <optional>
#include <span>
#include <string_view>

namespace lab::importers {
struct MsPin {
    std::string id, component, name;
    std::vector<std::string> nodes; // raw CiID, not local display names
};
struct MsNode {
    std::string id, name, circuit, net;
    std::vector<std::string> ports;
};
struct MsImportOptions {
    bool includeIncompleteDrafts = false;
    bool tieOpenInputsLow = false;
};
using Ms14ImportOptions = MsImportOptions;
struct MsComponent {
    std::string id, ref, family, part, circuit, model, displayValue;
    std::vector<std::string> ports, parameters;
    std::optional<double> x, y, valueSI;
    std::string mapping; // destination, or explicit reason for unsupported
    bool draftIncomplete = false;
    std::vector<std::string> missingPins;
};
struct ImportReport {
    bool ok{};
    std::string error, sha256;
    std::size_t xmlBytes{}, gateCount{};
    std::map<std::string,MsComponent> components;
    std::map<std::string,MsPin> pins;
    std::map<std::string,MsNode> nodes;
    std::vector<std::string> mapped, unsupported; // IDs indexing components
    std::vector<std::string> draftPreserved;      // incomplete draft IDs preserved when includeIncompleteDrafts=true
    std::vector<std::string> warnings;
    LabBenchState bench;
    digital::DigitalCircuit digital;
    std::string spice;
    std::string kicadSch;
};
std::optional<double> parseSI(std::string_view token);
ImportReport importMs14(const std::filesystem::path& path);
ImportReport importMs14(const std::filesystem::path& path, const Ms14ImportOptions& opts);
ImportReport importMs14Bytes(std::span<const std::uint8_t> input);
ImportReport importMs14Bytes(std::span<const std::uint8_t> input, const Ms14ImportOptions& opts);
// Native .ms14 writer (PKWARE DCL MSMCompressedElectronicsWorkbenchXML container).
// Note: verified by roundtrip through importMs14Bytes() (INFERRED; NI Multisim not installed locally).
std::vector<std::uint8_t> exportMs14Bytes(const LabBenchState& st,
                                          const std::string& title = "Lab Bench");
std::string ms14Json(const std::filesystem::path& path);
}
