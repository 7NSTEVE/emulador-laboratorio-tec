#pragma once
// stl_inspector — Lector de geometría y metadatos STL binario/ASCII en C++23 STL puro:
// conteo de triángulos, caja delimitadora (mm), área superficial (mm²), volumen (mm³) y SHA-256.

#include <array>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

namespace lab::importers {

struct StlMetrics {
    bool ok = false;
    std::string error;
    std::string sourcePath;
    std::string sha256;
    std::string format; // "binary" o "ascii"
    std::string headerText;
    std::uint32_t triangleCount = 0;
    std::uint32_t uniqueVertexCount = 0;
    std::uint32_t uniqueEdgeCount = 0;
    std::uint32_t degenerateFaceCount = 0;
    std::uint32_t duplicateFaceCount = 0;
    std::uint32_t boundaryEdgeCount = 0;
    std::uint32_t nonManifoldEdgeCount = 0;
    std::uint32_t inconsistentEdgeCount = 0;
    std::uint32_t nonManifoldLoopCount = 0;
    bool isWatertightManifold = false;
    bool isClosedManifold = false;
    std::array<double, 3> bboxMinMm{0.0, 0.0, 0.0};
    std::array<double, 3> bboxMaxMm{0.0, 0.0, 0.0};
    std::array<double, 3> sizeMm{0.0, 0.0, 0.0};
    double surfaceAreaMm2 = 0.0;
    double volumeMm3 = 0.0;
};

struct StlRepairReport {
    bool ok = false;
    std::string error;
    std::string inputPath;
    std::string outputPath;
    StlMetrics before;
    StlMetrics after;
    std::uint32_t removedDegenerates = 0;
    std::uint32_t removedDuplicates = 0;
    std::uint32_t splitVertices = 0;
    std::uint32_t holesFilled = 0;
    std::uint32_t addedTriangles = 0;
};

StlMetrics inspectStlBytes(std::span<const std::uint8_t> data, const std::string& label = {});
StlMetrics inspectStlFile(const std::filesystem::path& path);
std::string stlMetricsToJson(const StlMetrics& m);

struct StlRepairOptions {
    bool separateLoops = true;
    double epsilonMm = 1e-4;
    bool enforceOutwardOrientation = true;
};

StlRepairReport repairNonManifoldStl(std::span<const std::uint8_t> data,
                                     std::vector<std::uint8_t>& outBinaryStl,
                                     const StlRepairOptions& opts,
                                     const std::string& label = {});
StlRepairReport repairStlBytes(std::span<const std::uint8_t> data,
                               std::vector<std::uint8_t>& outBinaryStl,
                               const std::string& label = {});
StlRepairReport repairStlFile(const std::filesystem::path& inputPath,
                              const std::filesystem::path& outputPath);
std::string stlRepairReportToJson(const StlRepairReport& r);

} // namespace lab::importers
