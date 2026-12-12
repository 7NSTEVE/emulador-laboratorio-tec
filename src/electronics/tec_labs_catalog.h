#pragma once
// tec_labs_catalog — catálogo oficial y evaluador de rúbricas para los 10
// laboratorios del curso TEC EL-2110 (Laboratorio de Circuitos Eléctricos /
// Mediciones Eléctricas) más el Proyecto 1 (Voltímetro Óptico LM3914 0–10 V).
// Implementado en C++23 STL puro (sin Qt ni llamadas a makePresetBench) para
// compilar de forma autónoma junto con electronics/lm3914.cpp o enlazado a labengine.

#include "lab_circuit.h"
#include "electronics/lm3914.h"

#include <expected>
#include <optional>
#include <string>
#include <vector>

#if __cplusplus <= 202002L || !defined(__cpp_lib_expected) || __cpp_lib_expected < 202202L
#error "tec_labs_catalog requires C++23 with std::expected; on MSVC also use /Zc:__cplusplus"
#endif

namespace lab::electronics {

struct TecLabTarget {
    std::string metricId;
    std::string label;
    double expectedValue = 0.0;
    double tolerancePct = 5.0;
    double absTolerance = 0.0;
    std::string unit;
};

struct TecLabInfo {
    std::string id;
    int labNumber = 0;
    std::string title;
    std::string pdfSource;
    std::string objectives;
    std::vector<std::string> procedureSteps;
    std::vector<TecLabTarget> targets;
};

struct TecLabCheckResult {
    std::string metricId;
    std::string label;
    double expected = 0.0;
    double measured = 0.0;
    double errorPct = 0.0;
    bool passed = false;
    std::string unit;
};

struct TecLabEvaluation {
    std::string labId;
    std::string title;
    bool passed = false;
    int passedCount = 0;
    int totalCount = 0;
    std::vector<TecLabCheckResult> checks;
    std::string summary;
};

const std::vector<TecLabInfo>& tecLabsCatalog();
std::optional<TecLabInfo> findTecLab(const std::string& labId);
std::expected<lab::LabBenchState, std::string> makeTecLabBench(const std::string& labId);
TecLabEvaluation evaluateTecLab(const std::string& labId,
                                const lab::LabBenchState& st,
                                const lab::LabBenchOutput& out);
std::string tecLabsCatalogToJson();
std::string tecLabEvaluationToJson(const TecLabEvaluation& ev);

} // namespace lab::electronics
