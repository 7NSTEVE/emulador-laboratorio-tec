#pragma once
// Master Catalog Database, IEC 60063 E-Series Parametric Synthesizer,
// Physical Materials / IPC-2221 / Microstrip Physics, 14 Fault Modes + Functional
// Repair Workbench Engine, and Transistor-Level IC Expansion (Plan v4).
// Pure C++23 STL (zero Qt dependencies).

#include "engine.h"

#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace lab::catalog {

struct MaterialSpec {
    std::string id;
    std::string name;
    std::string family;
    double resistivityOhmM = 1.68e-8;
    double tempCoeffPerK = 0.00393;
    double thermalConductivityWmK = 401.0;
    double relativePermittivity = 1.0;
    double relativePermeability = 1.0;
    double dielectricStrengthVmm = 0.0;
    double specificHeatJkgK = 385.0;
    double ctePpmK = 16.5;
    double meltingPointC = 1084.6;
    double densityKgM3 = 8960.0;
    std::string provenance;
    bool hasManufacturerTds = false;
    std::string tdsDocumentId;
    std::string tdsSha256;
};

struct CatalogEntrySummary {
    std::string id;
    std::string name;
    std::string family;
    std::string category;
    std::vector<std::string> manufacturers;
    std::vector<std::string> labIds;
    std::vector<std::string> plan809Courses;
    std::string package3d;
    std::string footprintPcb;
    std::string schematicSymbol;
    std::vector<std::string> pinout;
    std::vector<std::string> faultModes;
    std::string datasheetRef;
    std::string implementationStatus;
    // Presence flags for the family, not proof of parity for any commercial device.
    std::map<std::string, bool> layers;
    bool referenceParityVerified = false;
    std::vector<std::string> verifiedReferences;
    std::string referenceObservations;
    int verifiedLayersCount = 0;
    int totalLayersCount = 13;
    std::vector<std::string> limitationSummaries;
};

struct LaboratorySummary {
    std::string id;
    std::string name;
    std::string domain;
    std::string engineStatus;
    std::vector<std::string> courses;
    std::vector<std::string> engines;
};

struct Plan809CourseSummary {
    std::string code;
    std::string name;
    std::vector<std::string> labs;
    std::vector<std::string> families;
    std::vector<std::string> verifiedTests;
};

struct PassiveSynthRequest {
    std::string kind = "R";        // "R", "C", "L"
    double requestedValue = 1000.0; // Ohm, F, or H
    std::string eSeries = "E24";   // "E3","E6","E12","E24","E48","E96","E192"
    double tolerancePct = 1.0;     // 0.01 .. 20.0
    double ratedPowerW = 0.25;     // resistor power rating (W)
    double appliedVoltageV = 0.0;  // optional DC voltage for thermal stress test
    double ambientTempC = 25.0;
    std::string package = "Axial_0207";
};

struct PassiveSynthResult {
    bool ok = false;
    std::string error;
    std::string kind;
    std::string eSeries;
    double requestedValue = 0.0;
    double snappedValue = 0.0;
    double snapErrorPct = 0.0;
    double minBound = 0.0;
    double maxBound = 0.0;
    double tolerancePct = 0.0;
    double ratedPowerW = 0.25;
    double rThetaJA_KW = 180.0;
    double tMaxC = 155.0;
    double tcrPpmK = 50.0;
    double esrOhms = 0.0;
    double eslH = 0.0;
    double cpF = 0.0;
    std::string colorCode;
    std::string smdCode;
    std::string eia96Code;
    // Thermal stress evaluation
    double appliedVoltageV = 0.0;
    double dissipatedPowerW = 0.0;
    double powerRatioPct = 0.0;
    double steadyTempC = 25.0;
    double hotValue = 0.0;
    bool overheated = false;
    bool failedOpen = false;
};

struct TracePhysicsRequest {
    std::string conductorMaterialId = "mat_copper";
    std::string substrateMaterialId = "mat_fr4";
    double lengthM = 0.1;
    double widthMm = 0.5;
    double thicknessUm = 35.0; // 1 oz Cu = 35 um
    double substrateHeightMm = 1.6;
    double tempC = 25.0;
    double freqHz = 1e6;
    double tempRiseC = 10.0;
    double currentArms = 0.0;
};

struct TracePhysicsResult {
    bool ok = false;
    std::string error;
    double dcResistanceOhms = 0.0;
    double skinDepthM = 0.0;
    double acResistanceOhms = 0.0;
    double ipc2221AmpacityA = 0.0;
    double microstripZ0Ohms = 0.0;
    double effectiveEr = 1.0;
    double propagationDelayNs = 0.0;
    double inductancePerMH = 0.0;
    double capacitancePerMF = 0.0;
    double thermalResistanceKW = 0.0; // axial conduction through the metal, not board-to-ambient
    double dcLossW = 0.0;
    double acLossW = 0.0;
};

// One solid round conductor, no assumed return geometry or nearby conductors.
struct RoundWireRequest {
    std::string conductorMaterialId = "mat_copper";
    double lengthM = 1.0;
    double diameterMm = 1.0;
    double tempC = 20.0;
    double freqHz = 60.0;
    double currentArms = 1.0;
};

struct RoundWireResult {
    bool ok = false;
    std::string error;
    double dcResistanceOhms = 0.0;
    double acResistanceOhms = 0.0;
    double internalReactanceOhms = 0.0;
    double internalInductanceH = 0.0;
    double skinDepthM = 0.0;  // zero at DC means not applicable; JSON null
    double voltageDropRmsV = 0.0;
    double dcLossW = 0.0;
    double acLossW = 0.0;
    double thermalResistanceKW = 0.0;
};

struct FaultSimulationResult {
    bool ok = false;
    std::string error;
    std::string faultId;
    std::string repairTool;
    double nominalVoutV = 0.0;
    double faultedVoutV = 0.0;
    double repairedVoutV = 0.0;
    double nominalCurrentA = 0.0;
    double faultedCurrentA = 0.0;
    double repairedCurrentA = 0.0;
    double peakTempC = 25.0;
    bool faultDetectedElectrically = false;
    bool repairRestoredNominal = false;
    std::string diagnosticSummary;
    std::string measurement;
    std::vector<std::string> requiredActions;
    std::vector<std::string> appliedActions;
    bool temperatureModeled = false;
};

struct TransistorExpansionResult {
    bool ok = false;
    std::string error;
    std::string icId;
    std::string description;
    int transistorCount = 0;
    int resistorCount = 0;
    std::vector<lab::Element> elements;
    std::string spiceNetlist;
    bool dcSolved = false;
    bool dcConverged = false;
    bool spiceComplete = false;
    double sampleOutputV = 0.0;
};

class MasterCatalogDb {
public:
    bool load(const std::filesystem::path& catalogDir = {});
    bool loaded() const { return loaded_; }
    std::string lastError() const { return error_; }
    std::filesystem::path catalogDir() const { return dir_; }

    const std::vector<CatalogEntrySummary>& entries() const { return entries_; }
    const std::vector<MaterialSpec>& materials() const { return materials_; }
    const std::vector<LaboratorySummary>& laboratories() const { return labs_; }
    const std::vector<Plan809CourseSummary>& courses() const { return courses_; }
    const std::map<std::string, std::string>& fileSha256() const { return sha256_; }

    std::vector<CatalogEntrySummary> search(const std::string& query = {},
                                            const std::string& labId = {},
                                            const std::string& courseCode = {},
                                            const std::string& status = {}) const;
    std::optional<MaterialSpec> findMaterial(const std::string& id) const;

    std::string summaryToJson() const;
    std::string searchToJson(const std::string& query = {},
                             const std::string& labId = {},
                             const std::string& courseCode = {},
                             const std::string& status = {}) const;
    std::string plan809ToJson() const;

    static std::optional<std::filesystem::path> discoverCatalogDir();

private:
    bool loadChecked(const std::filesystem::path& catalogDir);
    std::vector<std::string> eSeries_;
    bool loaded_ = false;
    std::string error_;
    std::filesystem::path dir_;
    std::string rawCatalogJson_;
    std::string rawPlan809Json_;
    std::string rawFaultsJson_;
    std::vector<CatalogEntrySummary> entries_;
    std::vector<MaterialSpec> materials_;
    std::vector<LaboratorySummary> labs_;
    std::vector<Plan809CourseSummary> courses_;
    std::map<std::string, std::string> sha256_;
    int faultModeCount_ = 0;
    int workbenchToolCount_ = 0;
    int softwareRefCount_ = 0;
};

// Pure parametric / physical engines
// Class estimates for the teaching bench, not manufacturer derating curves.
struct ResistorProfile {
    double thetaKW;
    double limitC;
    double eslH;
    double cpF;
};
ResistorProfile resistorProfile(double watts);
std::vector<double> eSeriesBaseValues(const std::string& seriesName);
PassiveSynthResult synthesizePassive(const PassiveSynthRequest& req);
std::string passiveSynthToJson(const PassiveSynthResult& r);

TracePhysicsResult computeTraceAndWirePhysics(const MasterCatalogDb& db, const TracePhysicsRequest& req);
std::string tracePhysicsToJson(const TracePhysicsResult& r);
RoundWireResult computeRoundWire(const MasterCatalogDb& db, const RoundWireRequest& req);
std::string roundWireToJson(const RoundWireResult& r);

FaultSimulationResult simulateFaultAndRepair(const std::string& faultId);
FaultSimulationResult simulateFaultAndRepair(const std::string& faultId, const std::vector<std::string>& actions);
std::string faultSimulationToJson(const FaultSimulationResult& r);

TransistorExpansionResult expandIcToTransistors(const std::string& icId);
std::string transistorExpansionToJson(const TransistorExpansionResult& r);

} // namespace lab::catalog
