#pragma once
// universal_project_ir — Representación intermedia universal sin pérdida (Plan v3)
// Preserva estructura completa, archivos embebidos, dependencias, metadatos,
// elementos editables y registros no soportados con trazabilidad SHA-256 y nivel L1–L9.

#include <array>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <map>
#include <span>
#include <string>
#include <vector>

namespace lab::project {

inline constexpr const char* kUniversalProjectSchema = "tec.universal-project/3.0";

struct EmbeddedEntry {
    std::string path;
    std::uint64_t sizeBytes = 0;
    std::uint64_t compressedBytes = 0;
    std::uint16_t compressionMethod = 0;
    std::string sha256;
    std::string detectedFormat;
    std::string role;
    bool opaque = false;
    std::string textPreview;
    bool operator==(const EmbeddedEntry&) const = default;
};

struct ProjectDependency {
    std::string source;
    std::string target;
    std::string kind;
    bool resolved = false;
    std::string detail;
    bool operator==(const ProjectDependency&) const = default;
};

struct EditableElement {
    std::string id;
    std::string domain; // circuit | digital | control | math | rf | cad | mcu
    std::string kind;
    double value = 0.0;
    bool hasNumericValue = false;
    std::string unit;
    std::vector<std::string> pins;
    std::map<std::string, std::string> params;
    bool operator==(const EditableElement&) const = default;
};

struct PreservedUnsupportedElement {
    std::string sourceId;
    std::string sourceType;
    std::string reason;
    std::map<std::string, std::string> rawAttributes;
    bool operator==(const PreservedUnsupportedElement&) const = default;
};

struct CompatibilityLevelReport {
    int highestVerifiedLevel = 0; // 0..9
    // [0]=L1 Reconocimiento, [1]=L2 Desempaquetado, [2]=L3 Importación,
    // [3]=L4 Edición, [4]=L5 Simulación, [5]=L6 Proyecto integral,
    // [6]=L7 Exportación, [7]=L8 Round-trip, [8]=L9 Paridad funcional
    std::array<bool, 9> levels{};
    std::vector<std::string> evidence;
    std::vector<std::string> gaps;
    bool operator==(const CompatibilityLevelReport&) const = default;
};

struct RoundTripLossReport {
    bool ok = false;
    bool losslessStructure = false;
    int entriesBefore = 0;
    int entriesAfter = 0;
    int dependenciesBefore = 0;
    int dependenciesAfter = 0;
    int elementsBefore = 0;
    int elementsAfter = 0;
    int unsupportedBefore = 0;
    int unsupportedAfter = 0;
    int editsApplied = 0;
    bool editPreserved = false;
    std::vector<std::string> losses;
};

struct UniversalProject {
    std::string schema = kUniversalProjectSchema;
    bool ok = false;
    std::string error;
    std::string projectName;
    std::string sourcePath;
    std::string sourceExtension;
    std::string detectedFormat;
    std::string formatVersion;
    std::string category;
    std::string priority = "P1";
    std::string rootSha256;
    std::uint64_t rootSizeBytes = 0;
    std::string magicHex;

    CompatibilityLevelReport compatibility;
    std::vector<EmbeddedEntry> entries;
    std::vector<ProjectDependency> dependencies;
    std::vector<EditableElement> elements;
    std::vector<std::string> nets;
    std::vector<PreservedUnsupportedElement> unsupportedElements;
    std::map<std::string, std::string> metadata;
    std::vector<std::string> warnings;
    std::string simulationSummaryJson;
    bool operator==(const UniversalProject&) const = default;
};

// Identificación por bytes mágicos + extensión/nombre (sin ejecutar nada)
struct SniffResult {
    std::string formatId;
    std::string category;
    std::string priority;
    std::string detail;
};

SniffResult sniffFileMagic(std::span<const std::uint8_t> head,
                           const std::string& fileNameHint);

UniversalProject inspectBytesToUniversalProject(std::span<const std::uint8_t> data,
                                                const std::string& fileNameHint,
                                                const std::filesystem::path& sourcePathHint = {});

UniversalProject inspectPathToUniversalProject(const std::filesystem::path& path);

bool editUniversalProjectElement(UniversalProject& proj,
                                 const std::string& elementId,
                                 double newValue,
                                 std::string& errOut);

std::string universalProjectToJson(const UniversalProject& proj);

std::expected<UniversalProject, std::string> universalProjectFromJson(const std::string& jsonText);

RoundTripLossReport verifyUniversalProjectRoundTrip(const UniversalProject& original,
                                                    const std::string& editElementId = {},
                                                    double editNewValue = 0.0);

std::string roundTripReportToJson(const RoundTripLossReport& rep);

} // namespace lab::project
