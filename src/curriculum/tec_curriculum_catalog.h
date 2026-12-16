#pragma once
// tec_curriculum_catalog — Taxonomía oficial de las 9 áreas de Ingeniería Electrónica
// del TEC San Carlos y catálogo unificado de prácticas verificables.
// Envuelve al 100 % las 14 prácticas existentes de tec_labs_catalog (EL-2110) sin
// alterar su API ni sus pruebas.
#include "electronics/tec_labs_catalog.h"
#include "lab_circuit.h"

#include <expected>
#include <optional>
#include <string>
#include <vector>

namespace lab::curriculum {

enum class BenchKind {
    BreadboardCircuit,
    AcBodeBench,
    DigitalLogicBench,
    ArduinoBench,
    RiscvBench,
    ControlSystemBench,
    SignalsCommsBench,
    EmSmithBench,
    VerilogVcdBench,
    BiomedicalAds1115Bench
};

enum class SourceOrigin {
    TecDriveDerived,
    CuratedBuiltin
};

struct TecAreaInfo {
    std::string code;         // "01".."09"
    std::string name;         // "01 Circuitos", ...
    std::string description;
    std::vector<std::string> courses;
};

struct CurriculumExperiment {
    std::string id;
    std::string areaCode;     // "01".."09"
    std::string areaName;
    std::string courseCode;   // p. ej. "EL-2110", "EL-4201", "EL-2207", ...
    std::string courseName;
    std::string title;
    BenchKind benchKind = BenchKind::BreadboardCircuit;
    SourceOrigin sourceOrigin = SourceOrigin::CuratedBuiltin;
    std::string objectives;
    std::vector<std::string> procedureSteps;
    std::vector<std::string> relatedDriveFiles;
    std::vector<lab::electronics::TecLabTarget> rubricTargets;
    std::string legacyTecLabId; // no vacío si envuelve una práctica de tec_labs_catalog
};

std::string benchKindToString(BenchKind k);
std::string sourceOriginToString(SourceOrigin o);

const std::vector<TecAreaInfo>& tecAreasCatalog();
std::optional<TecAreaInfo> findTecArea(const std::string& areaCode);

const std::vector<CurriculumExperiment>& tecCurriculumCatalog();
std::optional<CurriculumExperiment> findCurriculumExperiment(const std::string& expId);
std::vector<CurriculumExperiment> listCurriculumByArea(const std::string& areaCode);
std::vector<CurriculumExperiment> listCurriculumByCourse(const std::string& courseQuery);

// Construye un banco eléctrico real para prácticas de tipo BreadboardCircuit / AcBodeBench.
std::expected<lab::LabBenchState, std::string> makeCurriculumBench(const std::string& expId);

// Evalúa la rúbrica de una práctica sobre el estado y salida del banco eléctrico.
lab::electronics::TecLabEvaluation evaluateCurriculumExperiment(
    const std::string& expId,
    const lab::LabBenchState& st,
    const lab::LabBenchOutput& out);

std::string tecAreasToJson();
std::string tecCurriculumToJson(const std::string& areaCodeFilter = {});
// Compatibility envelope for the CLI's --tec-course view.
std::string tecCurriculumCourseToJson(const std::string& courseQuery, const std::string& areaCodeFilter = {});
// Stick diagram in pedagogical grid units. Checks logical D/G/S net
// equivalence with the given NAND3 bench, not fabrication geometry or LVS.
std::string nand3StickDiagramToJson(const lab::LabBenchState& state);
std::string or3StickDiagramToJson(const lab::LabBenchState& state);
std::string aoi21StickDiagramToJson(const lab::LabBenchState& state);

} // namespace lab::curriculum
