#pragma once
// ggb_importer — Importador y evaluador dinámico de archivos GeoGebra (.ggb) en C++23 STL puro.
// Preserva todos los miembros ZIP (XML 2D/3D, geogebra_javascript.js, miniatura PNG)
// y evalúa dinámicamente deslizadores, funciones f(x), derivadas, puntos y vectores 2D/3D.

#include <cstdint>
#include <filesystem>
#include <map>
#include <span>
#include <string>
#include <vector>

namespace lab::importers {

struct GgbElement {
    std::string type;
    std::string label;
    bool hasValue = false;
    double value = 0.0;
    bool hasCoords = false;
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
    bool isSlider = false;
    double sliderMin = 0.0;
    double sliderMax = 0.0;
    double sliderStep = 0.1;
};

struct GgbExpression {
    std::string label;
    std::string exp;
};

struct GgbCommand {
    std::string name;
    std::string inputSummary;
    std::string outputSummary;
};

struct GgbEvalCurve {
    std::string label;
    std::string expression;
    std::vector<double> xs;
    std::vector<double> ys;
};

struct GgbEvalPoint {
    std::string label;
    bool is3d = false;
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
};

struct GgbEvalResult {
    bool ok = false;
    std::map<std::string, double> scalars;
    std::vector<GgbEvalPoint> points;
    std::vector<GgbEvalCurve> curves;
    std::vector<std::string> warnings;
};

struct GgbDocument {
    bool ok = false;
    std::string error;
    std::string sourcePath;
    std::string sha256;
    std::string format;
    std::string version;
    std::vector<std::string> archiveEntries;
    std::string javascriptSource;
    std::vector<std::string> jsCallbacks;
    std::vector<GgbElement> elements;
    std::vector<GgbExpression> expressions;
    std::vector<GgbCommand> commands;
    bool hasThumbnail = false;
    std::uint32_t thumbnailWidth = 0;
    std::uint32_t thumbnailHeight = 0;
    std::vector<std::uint8_t> thumbnailPng;
};

GgbDocument parseGgbBytes(std::span<const std::uint8_t> data, const std::string& label = {});
GgbDocument parseGgbFile(const std::filesystem::path& path);

GgbEvalResult evaluateGgbDocument(const GgbDocument& doc,
                                  const std::map<std::string, double>& sliderOverrides = {},
                                  double xMin = -6.0,
                                  double xMax = 6.0,
                                  int samples = 61);

std::string ggbDocumentToJson(const GgbDocument& doc);
std::string ggbEvalResultToJson(const GgbEvalResult& ev);

} // namespace lab::importers
