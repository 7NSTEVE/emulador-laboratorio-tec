#pragma once
// tec_labs_catalog — catálogo oficial y evaluador de rúbricas para los 10
// laboratorios del curso TEC EL-2110 (Laboratorio de Circuitos Eléctricos /
// Mediciones Eléctricas) más el Proyecto 1 (Voltímetro Óptico LM3914 0–10 V).
// Implementado en C++23 STL puro (sin Qt ni llamadas a makePresetBench) para
// compilar de forma autónoma junto con electronics/lm3914.cpp o enlazado a labengine.

#include "lab_circuit.h"
#include "electronics/lm3914.h"
#include "numerics/cmos_vtc.h"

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

struct TecVtcSample {
    double vinV = 0.0;       // GPE CH2 at the common gate net
    double voutV = 0.0;      // GDM DCV reading at the joined drains
    double gdmRangeV = 0.0;
    double gdmInputOhms = 0.0;
};

struct TecVtcSweep {
    bool acquired = false;  // every requested sample exists, not a rubric verdict
    int requestedSamples = 0;
    double elapsedMs = 0.0;
    std::string backend;
    std::string reason;
    std::vector<TecVtcSample> samples;
    std::optional<lab::numerics::VtcMargins> margins;
};

struct TecAcLoadPower {
    double vRms = 0.0;
    double iRms = 0.0;
    double pW = 0.0;
    double qVar = 0.0;  // signed, 60 Hz fundamental; positive is inductive
    double sVA = 0.0;   // total RMS, including ADC noise and distortion
    double pf = 0.0;    // pW/sVA, not displacement cos(phi)
    double sampleRateHz = 0.0;
    int cycles = 0;
};

struct TecPowerFactorComparison {
    double shuntOhms = 0.0;
    double frequencyHz = 0.0;
    double elapsedMs = 0.0;
    std::string backend;
    std::string reason;
    std::optional<TecAcLoadPower> before;
    std::optional<TecAcLoadPower> after;
};

struct TecFilterPoint {
    double frequencyHz = 0.0;
    double gain = 0.0;
    double phaseDeg = 0.0;
};

struct TecFilterResponse {
    std::string scopeBackend;
    std::string acBackend;
    std::string reason;
    double elapsedMs = 0.0;
    std::optional<TecFilterPoint> scopeStopband;
    std::optional<TecFilterPoint> scopePassband;
    std::optional<TecFilterPoint> scopeUpperPassband;
    std::vector<TecFilterPoint> ac;
};

struct TecLabEvaluation {
    std::string labId;
    std::string title;
    bool passed = false;
    int passedCount = 0;
    int totalCount = 0;
    std::vector<TecLabCheckResult> checks;
    std::string summary;
    std::optional<TecVtcSweep> vtc;
    std::optional<TecPowerFactorComparison> powerFactor;
    std::optional<TecFilterResponse> filterResponse;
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
