#pragma once
// Local experimental preview in an inferred .pdsprj container. The current
// writer and reader do not establish native compatibility or safe patching.
#include "importers/pdsprj_importer.h"

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace lab::importers {

struct PdsTemplateEdit {
    enum class Kind { RenameWireLabel, SetPartValue };
    Kind kind = Kind::RenameWireLabel;
    std::string target; // original wire label or part ref
    std::string value;  // new wire label or new part value
};

enum class PdsprjWriteScope { None, InferredDigitalPreview };

struct PdsprjWriteResult {
    bool ok = false;
    std::string error;
    std::vector<std::uint8_t> bytes;
    std::size_t relocatedPointers = 0;
    bool roundTripVerified = false; // Only re-read by this program, not native/N8 parity.
    std::size_t badEndpointCount = 0;
    PdsprjWriteScope scope = PdsprjWriteScope::None;
};

// Reuses the previous inferred exporter and verifies local re-read only.
PdsprjWriteResult exportPdsprjFromScratch(const std::vector<PdsExportDevice>& devices,
                                          const std::string& sheetName = "Master Sheet");

// Disabled until relocation and opaque member preservation can be validated;
// does not consume input or produce replacement bytes.
PdsprjWriteResult patchPdsprjTemplateBytes(std::span<const std::uint8_t> templatePdsprj,
                                           const std::vector<PdsTemplateEdit>& edits);

} // namespace lab::importers
