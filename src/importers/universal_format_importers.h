#pragma once
// universal_format_importers — Importadores/exportadores nativos C++23 Plan v3:
// - SPICE (.cir/.sp/.spi/.net) -> Element[] + MNA/ngspice + round-trip
// - LTspice (.asc) -> topología geométrica de cables/símbolos -> Element[]
// - KiCad (.kicad_sch) -> S-expression -> Element[] (round-trip L8 con kicad_exporter)
// - Touchstone RF (.s1p/.s2p/.snp) -> matriz S(f), VSWR, RL, IL, Z_in + exportación
// - Analizador multi-archivo Python/C/C++/Makefile/ELF/VVP/JAR/OOXML/PDF/Imagen/7z (solo lectura)

#include "engine.h"
#include "lab_circuit.h"

#include <complex>
#include <cstdint>
#include <filesystem>
#include <map>
#include <span>
#include <string>
#include <vector>

namespace lab::importers {

// ============================================================================
// 1. SPICE / LTspice / KiCad Circuit Import Result
// ============================================================================

struct CircuitImportResult {
    bool ok = false;
    std::string error;
    std::string sourceFormat; // "spice" | "ltspice_asc" | "kicad_sch"
    std::string sha256;
    std::vector<lab::Element> elements;
    std::vector<std::string> nets;
    std::vector<std::string> directives;
    std::vector<std::string> unsupportedLines;
    std::vector<std::string> warnings;
    std::map<std::string, std::string> metadata;
};

CircuitImportResult importSpiceNetlistText(const std::string& text, const std::string& label = {});
CircuitImportResult importSpiceNetlistFile(const std::filesystem::path& path);
std::string exportElementsToSpiceNetlist(const std::vector<lab::Element>& elements,
                                         const std::string& title = "Universal Netlist");

CircuitImportResult importLtspiceAscText(const std::string& text, const std::string& label = {});
CircuitImportResult importLtspiceAscFile(const std::filesystem::path& path);

CircuitImportResult importKicadSchText(const std::string& text, const std::string& label = {});
CircuitImportResult importKicadSchFile(const std::filesystem::path& path);

// ============================================================================
// 2. Touchstone RF (.s1p / .s2p / .s3p / .s4p / .snp)
// ============================================================================

struct TouchstonePoint {
    double freqHz = 0.0;
    std::vector<std::complex<double>> sMatrix; // row-major nPorts x nPorts
    double s11Mag = 0.0;
    double vswr = 1.0;
    double returnLossDb = 0.0;
    double insertionLossDb = 0.0;
    std::complex<double> zIn{50.0, 0.0};
};

struct TouchstoneData {
    bool ok = false;
    std::string error;
    std::string sha256;
    int nPorts = 1;
    double z0 = 50.0;
    std::string freqUnit = "GHZ";
    std::string dataFormat = "MA"; // RI | MA | DB
    std::vector<TouchstonePoint> points;
    std::vector<std::string> comments;
};

TouchstoneData importTouchstoneText(const std::string& text, int portHint = 0);
TouchstoneData importTouchstoneFile(const std::filesystem::path& path);
TouchstonePoint interpolateTouchstone(const TouchstoneData& ts, double freqHz, bool* okOut = nullptr);
std::string exportTouchstoneText(const TouchstoneData& ts);
std::string touchstoneToJson(const TouchstoneData& ts);

// ============================================================================
// 2B. LTspice .raw (ASCII/Binario) y .asy (Símbolos) + Inspectores EDA/PCB/HDL/Mallas
// ============================================================================

struct LtspiceRawData {
    bool ok = false;
    std::string error;
    std::string title;
    std::string plotName;
    bool isBinary = false;
    bool isComplex = false;
    bool isDoublePrecision = false;
    std::vector<std::string> varNames;
    std::vector<std::string> varUnits;
    std::vector<std::vector<double>> realTraces; // [varIndex][pointIndex]
    std::vector<std::vector<double>> imagTraces; // populated if isComplex
};

LtspiceRawData importLtspiceRawBytes(std::span<const std::uint8_t> data);
LtspiceRawData importLtspiceRawFile(const std::filesystem::path& path);
std::string ltspiceRawToJson(const LtspiceRawData& raw);

struct LtspiceAsyPin {
    int x = 0;
    int y = 0;
    std::string name;
    int spiceOrder = 0;
};

struct LtspiceAsySymbol {
    bool ok = false;
    std::string error;
    std::string symbolType;
    std::map<std::string, std::string> attributes;
    std::vector<LtspiceAsyPin> pins;
};

LtspiceAsySymbol importLtspiceAsyText(const std::string& text);
std::string ltspiceAsyToJson(const LtspiceAsySymbol& sym);

struct EdaInspectionReport {
    bool ok = false;
    std::string error;
    std::string format; // "gerber_rs274x" | "excellon_drill" | "vhdl" | "eagle_xml" | "qucs_sch" | "mesh_obj" | "mesh_ply"
    std::map<std::string, std::string> metadata;
    std::vector<std::string> entities;
    std::vector<std::string> warnings;
};

EdaInspectionReport inspectGerberRs274xText(const std::string& text);
EdaInspectionReport inspectExcellonDrillText(const std::string& text);
EdaInspectionReport inspectVhdlText(const std::string& text);
EdaInspectionReport inspectEagleXmlText(const std::string& text);
EdaInspectionReport inspectQucsSchematicText(const std::string& text);
EdaInspectionReport inspectObjOrPlyMeshText(const std::string& text, const std::string& formatHint = {});
EdaInspectionReport inspectAltiumPrjOrSchBytes(std::span<const std::uint8_t> data, const std::string& extHint = {});
EdaInspectionReport inspectOrcadOpjText(const std::string& text);
EdaInspectionReport inspectGnuRadioGrcText(const std::string& text);
EdaInspectionReport inspectNiTdmsBytes(std::span<const std::uint8_t> data);
EdaInspectionReport inspectScopeWfmBytes(std::span<const std::uint8_t> data);
EdaInspectionReport inspectGmshMshText(const std::string& text);
EdaInspectionReport inspect3mfBytes(std::span<const std::uint8_t> data);
EdaInspectionReport inspectIgesText(const std::string& text);
EdaInspectionReport inspectFbxAsciiText(const std::string& text);
EdaInspectionReport inspectLefDefText(const std::string& text, const std::string& extHint = {});
struct Hdf5Dataset {
    std::string name;
    std::string dtype; // "float64", "float32", "int32", "uint32", "int16", "uint8", ...
    std::vector<std::uint64_t> dims;
    std::vector<double> values; // Extracted numeric values (bounded for safety)
};

struct Hdf5ReadResult {
    bool ok = false;
    bool isMatV73 = false;
    int superblockVersion = -1;
    std::string error;
    std::vector<Hdf5Dataset> datasets;
};

Hdf5ReadResult readHdf5DatasetsBytes(std::span<const std::uint8_t> data);
std::string hdf5ReadResultToJson(const Hdf5ReadResult& res);

CircuitImportResult importEagleSchToCircuit(const std::string& text, const std::string& label = {});
CircuitImportResult importQucsSchToCircuit(const std::string& text, const std::string& label = {});

EdaInspectionReport inspectHdf5OrMat73Bytes(std::span<const std::uint8_t> data);
EdaInspectionReport extractMlxCodeBytes(std::span<const std::uint8_t> data, std::string* extractedCodeOut = nullptr);
EdaInspectionReport inspectEdaOrMeshFile(const std::filesystem::path& path);
std::string edaInspectionToJson(const EdaInspectionReport& rep);

// ============================================================================
// 3. Analizador de Proyectos Multi-Archivo Python / C / C++ / Makefile / Binarios
// ============================================================================

struct CodeModuleInfo {
    std::string path;
    std::string language; // python | c | cpp | header | asm | arduino_pde | makefile | shell
    std::size_t lineCount = 0;
    std::vector<std::string> imports;
    std::vector<std::string> symbols; // def / class / funciones / targets Makefile
    std::vector<std::string> hardwareSignals; // ej. I2C:0x57(MAX30102), I2C:0x48(ADS1115), GPIO, MQTT, Airtable, GTK, Pygame
};

struct BiomedicalArchSummary {
    bool detected = false;
    bool hasMax30102 = false;
    bool hasAds1115 = false;
    bool hasRpiGpio = false;
    bool hasMqtt = false;
    bool hasAirtable = false;
    std::vector<std::string> uiFrameworks;
    std::vector<std::string> i2cAddresses;
    std::vector<std::string> internalModuleDeps;
};

struct ArchiveInspectionResult {
    bool ok = false;
    std::string error;
    std::string archiveType; // "7z" | "zip" | "jar" | "ooxml"
    std::string sha256;
    std::vector<std::string> entries;
    std::map<std::string, int> extensionCounts;
    std::vector<CodeModuleInfo> codeModules;
    BiomedicalArchSummary biomedicalArch;
    std::map<std::string, std::string> metadata;
    std::vector<std::string> warnings;
};

CodeModuleInfo analyzeCodeModuleText(const std::string& text, const std::string& pathHint);

ArchiveInspectionResult inspect7zArchiveReadOnly(const std::filesystem::path& path);
ArchiveInspectionResult inspectZipOrJarReadOnly(std::span<const std::uint8_t> data,
                                                const std::string& fileNameHint);

// Decodificador de cabeceras binarias/documentos/imágenes en solo lectura (sin ejecutar)
struct BinaryDocumentMeta {
    bool ok = false;
    std::string detectedType; // elf64 | elf32 | pe_win32 | iverilog_vvp | pdf | png | bmp | jpeg | gif | mp4 | mp3 | ds_store | ooxml | unknown
    std::map<std::string, std::string> fields;
};

BinaryDocumentMeta inspectBinaryOrDocumentHeader(std::span<const std::uint8_t> data,
                                                 const std::string& fileNameHint);

} // namespace lab::importers
