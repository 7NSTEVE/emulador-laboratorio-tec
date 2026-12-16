#pragma once
// pdsprj_importer — decodificador binario nativo C++23 de proyectos Proteus (.pdsprj):
// ZIP seguro + PROJECT.XML + SCRIPTS/PWRRAILS.DAT + ROOT.CDB (partes/instancias/pines)
// + ROOT.DSN (cables/etiquetas/uniones/redes) + compilación directa a DigitalCircuit.
#include "digital/digital_engine.h"

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace lab::importers {

struct PdsPin {
    std::string name;
    std::string pad;
    std::uint32_t wireOffset = 0; // 0 = no conectado
    std::string netName;
};

struct PdsPart {
    std::int32_t pid = 0;
    std::string ref;
    std::string model;
    std::string value;
    std::string package;
    std::vector<std::pair<std::string, std::string>> properties;
};

struct PdsInstance {
    std::int32_t oid = 0;
    std::int32_t partId = 0;
    std::int32_t unitIndex = 0;
    std::string ref;
    std::string model;
    std::int32_t x = 0;
    std::int32_t y = 0;
    std::uint32_t orientation = 0;
    std::vector<PdsPin> pins;
    bool mappedToDigital = false;
    std::string mappingNote;
};

struct PdsWire {
    std::uint32_t offset = 0;
    std::string label;
    std::vector<std::pair<std::int32_t, std::int32_t>> points;
    std::string explicitNet;
    std::string mergedNet;
};

struct PdsNetGroup {
    std::string name;
    std::vector<std::string> labels;
    std::vector<std::uint32_t> wireOffsets;
    std::vector<std::string> terminals; // "U1:Q", "U3:A", ...
};

struct PdsLabelLinkEvidence {
    std::string label;
    std::vector<std::uint32_t> wireOffsets;
    std::vector<std::string> explicitNetNames;
};

struct ProteusSimPolicy {
    bool mergeSameLabelNets = false;
    bool tieOpenAsyncControlsLow = false;
};

// Ejercicio independiente. No sustituye la topología ni las señales del archivo.
struct PdsTeachingReference {
    std::string id, title;
    digital::DigitalCircuit circuit;
    std::string vcd;
};

struct PdsArchiveMember {
    std::string path;
    std::uint32_t sizeBytes = 0, compressedBytes = 0;
    std::uint16_t compressionMethod = 0;
    // Empty when the member was listed but its uncompressed bytes could not
    // be verified. Never substitute a CRC or container SHA-256 for this field.
    std::string sha256;
};

struct PdsprjReport {
    bool ok = false;
    std::string error;
    std::string sha256;
    std::string fileName;
    // Metadatos extraídos directamente de PROJECT.XML / PWRRAILS.DAT / ROOT.CDB / ROOT.DSN
    std::string release;
    std::string fileVer;
    std::string createdTimestamp;
    std::string modifiedTimestamp;
    std::vector<std::string> zipEntries;
    std::vector<PdsArchiveMember> archiveMembers;
    bool memberIdentityComplete = false;
    std::vector<std::string> scripts;
    std::vector<std::string> powerRails;
    bool hasIsisHeader = false;
    std::size_t rootDsnBytes = 0;
    std::size_t rootCdbBytes = 0;
    std::vector<std::string> dsnDetectedTokens;

    // Decodificación binaria real de ROOT.CDB + ROOT.DSN (perfil Proteus 813/830)
    bool binaryDecoded = false;
    std::string cdbProfile;
    std::string sheetName;
    std::map<std::int32_t, PdsPart> parts;
    std::map<std::int32_t, PdsInstance> instances;
    std::map<std::uint32_t, PdsWire> wires;
    std::size_t junctionCount = 0;
    std::size_t assignedPinCount = 0;
    std::size_t unassignedPinCount = 0;
    std::size_t badEndpointCount = 0;
    std::vector<PdsNetGroup> explicitNets;
    std::vector<PdsNetGroup> candidateNets;
    std::vector<PdsLabelLinkEvidence> labelLinkEvidence;
    std::vector<std::string> openAsyncControls;
    bool labelMergesInferred = false;
    bool assumedByPolicy = false;
    std::size_t inferredMergedNetCount = 0;

    // Simulación directa compilada desde la netlist binaria decodificada
    bool decodedDigitalSimulated = false;
    std::size_t mappedDigitalInstances = 0;
    std::size_t unsupportedDigitalInstances = 0;
    std::vector<std::string> decodedStimulusNets;
    std::vector<std::string> decodedProbeNets;
    digital::DigitalCircuit decodedCircuit;
    std::string decodedVcd;
    std::map<std::string, std::string> decodedProbeFinalStates;

    // Campos de compatibilidad con API anterior (ahora derivados de decodificación real cuando aplica)
    bool hasDigitalTwin = false;
    std::string twinId;
    std::string twinTitle;
    std::string twinProvenance; // decoded_cdb_dsn_netlist | inferred_label_merge | metadata_only
    digital::DigitalCircuit digitalTwin;
    std::string twinVcdPreview;
    std::optional<PdsTeachingReference> teachingReference;
    std::vector<std::string> warnings;
};

struct PdsExportDevice {
    std::string ref;
    std::string model; // e.g. "LOGICSTATE", "LOGICPROBE", "74LS08", "74LS32", "74LS86", "74LS04", "4013", "74LS193"
    std::vector<std::pair<std::string, std::string>> pinNets; // (pinName, netName)
};

PdsprjReport importPdsprjBytes(std::span<const std::uint8_t> data,
                               const std::string& fileNameHint = "",
                               bool mergeCandidateLabels = false);

PdsprjReport importPdsprjBytes(std::span<const std::uint8_t> data,
                               const std::string& fileNameHint,
                               const ProteusSimPolicy& policy);

PdsprjReport importPdsprj(const std::filesystem::path& path,
                          bool mergeCandidateLabels = false);

PdsprjReport importPdsprj(const std::filesystem::path& path,
                          const ProteusSimPolicy& policy);

// Native .pdsprj ZIP + CDB7_SINGLE_ROOT + ISIS SCHEMATIC FILE writer.
// Note: verified by roundtrip through importPdsprjBytes() (INFERRED; Proteus ISIS not installed locally).
std::vector<std::uint8_t> exportPdsprjDigitalBytes(const std::vector<PdsExportDevice>& devices,
                                                   const std::string& sheetName = "Master Sheet");

std::string pdsprjJson(const std::filesystem::path& path,
                       bool mergeCandidateLabels = false);

std::string pdsprjJson(const std::filesystem::path& path,
                       const ProteusSimPolicy& policy);

} // namespace lab::importers
