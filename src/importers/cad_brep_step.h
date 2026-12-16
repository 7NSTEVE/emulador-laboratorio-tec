#pragma once
// Native Parametric CAD B-Rep Kernel:
// - Parametric electronics enclosure & extruded fin heatsink generator
// - Genuine ISO 10303-21 STEP AP214 B-Rep serializer & independent topological parser/validator
// - Watertight binary STL generator cross-checked with stl_inspector
// - Physical mass, PCB clearance, and natural-convection/radiation thermal resistance R_theta_sa
// Pure C++23 STL (zero Qt dependencies).

#include "importers/f3d_importer.h"
#include "importers/stl_inspector.h"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace lab::importers {

struct ParametricCadParams {
    std::string mode = "enclosure";      // "enclosure" | "heatsink"
    std::string material = "ABS";        // "ABS" | "PLA" | "Aluminum_6061" | "Copper" | "FR4" | "Steel_304"
    double widthMm = 100.0;              // X outer dimension (mm)
    double depthMm = 70.0;               // Y outer dimension (mm)
    double heightMm = 35.0;              // Z outer dimension (mm)
    double wallThicknessMm = 2.5;        // Enclosure wall / heatsink base thickness (mm)
    // Enclosure PCB fit check
    double pcbWidthMm = 80.0;
    double pcbDepthMm = 50.0;
    double pcbMaxCompHeightMm = 18.0;
    double standoffHeightMm = 5.0;
    // Heatsink fin & thermal parameters
    int finCount = 8;
    double finThicknessMm = 2.0;
    double powerDissipationW = 10.0;
    double ambientTempC = 25.0;
    double emissivity = 0.85;            // Anodized aluminum ~0.85, bare Al ~0.10
};

struct StepInspectionResult {
    bool ok = false;
    std::string error;
    std::string schema;
    int manifoldSolids = 0;
    int closedShells = 0;
    int advancedFaces = 0;
    int edgeCurves = 0;
    int vertexPoints = 0;
    int cartesianPoints = 0;
    int eulerCharacteristic = 0;         // V - E + F (must equal 2 * closedShells for genus-0 boxes)
    bool eulerValid = false;
    std::array<double, 3> bboxMinMm{0.0, 0.0, 0.0};
    std::array<double, 3> bboxMaxMm{0.0, 0.0, 0.0};
};

struct ParametricCadResult {
    bool ok = false;
    std::string error;
    std::string mode;
    std::string material;
    double densityKgM3 = 1040.0;
    double volumeMm3 = 0.0;
    double surfaceAreaMm2 = 0.0;
    double massGrams = 0.0;
    // Enclosure metrics
    double innerWidthMm = 0.0;
    double innerDepthMm = 0.0;
    double innerHeightMm = 0.0;
    bool pcbFits = true;
    // Heatsink thermal metrics
    double finEfficiency = 1.0;
    double hConvWm2K = 0.0;
    double rThetaSaCW = 0.0;
    double heatsinkTempC = 25.0;
    // Artifacts & independent verifications
    std::string stepText;
    std::vector<std::uint8_t> stlBytes;
    StepInspectionResult stepCheck;
    StlMetrics stlCheck;
};

ParametricCadResult generateParametricCadModel(const ParametricCadParams& params);
StepInspectionResult inspectStepText(const std::string& stepText);
// Export decoded Fusion 360 ASM BinaryFile4 (.smb/.smbh) B-Rep solid extents & entity inventory to ISO 10303-21 STEP AP214
std::string exportF3dSmbToStepAp214(const F3dDocument& doc, const std::string& modelName = "f3d_smb_brep");
std::string parametricCadToJson(const ParametricCadResult& r, bool includeStepSnippet = false);
std::string stepInspectionToJson(const StepInspectionResult& r);

} // namespace lab::importers
