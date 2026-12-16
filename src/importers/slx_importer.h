#pragma once
// slx_importer — Importador y simulador de modelos Simulink (.slx) en C++23 STL puro.
// Descomprime el contenedor ZIP, parsea simulink/systems/system_root.xml (y subsistemas),
// reconstruye el grafo dirigido de bloques y ejecuta integración RK4 sobre el grafo topológico.

#include "control/control_engine.h"

#include <cstdint>
#include <filesystem>
#include <map>
#include <span>
#include <string>
#include <vector>

namespace lab::importers {

struct SlxBlock {
    std::string sid;
    std::string scopedId;
    std::string blockType;
    std::string name;
    std::string systemName;
    std::string systemRef;
    std::map<std::string, std::string> params;
};

struct SlxLine {
    std::string systemName;
    std::string srcBlock; // scopedId
    int srcPort = 1;
    std::string dstBlock; // scopedId
    int dstPort = 1;
};

struct SlxRelationship {
    std::string sourceRels;
    std::string id;
    std::string type;
    std::string target;
};

using WorkspaceMap = std::map<std::string, lab::control::Matrix>;

struct SlxModel {
    bool ok = false;
    std::string error;
    std::string status = "error"; // "ready", "missing_workspace_variables", "error"
    std::string sourcePath;
    std::string sha256;
    double stopTime = 10.0;
    WorkspaceMap embeddedWorkspace;
    std::string workspaceSource = "none";
    std::vector<std::string> packageEntries;
    std::vector<SlxRelationship> relationships;
    std::vector<std::string> jsonMetadataFiles;
    bool hasThumbnailPng = false;
    std::uint32_t thumbnailWidth = 0;
    std::uint32_t thumbnailHeight = 0;
    std::vector<std::string> systemFiles;
    std::vector<SlxBlock> rawBlocks;
    std::vector<SlxBlock> flatBlocks;
    std::vector<SlxLine> flatLines;
    std::vector<std::string> missingVariables;
    std::vector<std::string> warnings;
};

#ifdef signals
#pragma push_macro("signals")
#undef signals
#define LAB_SLX_RESTORE_SIGNALS_MACRO 1
#endif

struct SlxSimulationResult {
    std::string workspaceSource = "none";
    bool ok = false;
    std::string error;
    std::string status = "error";
    double stopTime = 0.0;
    double dt = 0.0;
    std::vector<double> time;
    std::map<std::string, std::vector<double>> signals;
    std::string primarySignalName;
    lab::control::StepInfo stepInfo;
    std::vector<std::string> missingVariables;
    std::vector<std::string> warnings;
};

#ifdef LAB_SLX_RESTORE_SIGNALS_MACRO
#pragma pop_macro("signals")
#undef LAB_SLX_RESTORE_SIGNALS_MACRO
#endif

SlxModel parseSlxBytes(std::span<const std::uint8_t> data,
                       const std::string& label = {},
                       const WorkspaceMap& workspaceVars = {});

SlxModel parseSlxFile(const std::filesystem::path& path,
                      const WorkspaceMap& workspaceVars = {});

// Legacy Simulink .mdl text parser (hierarchical System/Block/Line/Branch -> SlxModel -> simulateSlxModel)
SlxModel parseMdlText(const std::string& mdlText,
                      const std::string& label = {},
                      const WorkspaceMap& workspaceVars = {});

SlxModel parseMdlFile(const std::filesystem::path& path,
                      const WorkspaceMap& workspaceVars = {});

SlxSimulationResult simulateSlxModel(const SlxModel& model,
                                     const WorkspaceMap& workspaceVars = {},
                                     double tEndOverride = 0.0,
                                     double dtOverride = 0.0);

bool parseSlxMatrixLiteral(const std::string& expr,
                           lab::control::Matrix& out,
                           std::string* err = nullptr);

std::string slxModelToJson(const SlxModel& model);
std::string slxSimulationToJson(const SlxSimulationResult& sim);

} // namespace lab::importers
