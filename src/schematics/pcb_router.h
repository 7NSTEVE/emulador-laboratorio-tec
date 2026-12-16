#pragma once
// pcb_router — Multilayer (2/4/6/8 copper layers) A* grid maze router with via-cost
// optimization, obstacle avoidance, and edge-coupled differential-pair routing with
// serpentine trombone length-matching.
// Pure C++23 STL (zero Qt dependencies).

#include <string>
#include <vector>

namespace lab::schematics {

struct RoutedSegment {
    double x1 = 0.0, y1 = 0.0;
    double x2 = 0.0, y2 = 0.0;
    std::string layer;
    double widthMm = 0.25;
    std::string netName;
};

struct RoutedVia {
    double x = 0.0, y = 0.0;
    double diameterMm = 0.8;
    double drillMm = 0.4;
    std::string netName;
};

struct RouterObstacle {
    double x1 = 0.0, y1 = 0.0, x2 = 0.0, y2 = 0.0;
    int layerIndex = -1; // -1 = all layers (THT pad / keepout)
    std::string ownerNet;
};

struct RouterNetRequest {
    std::string netName;
    double x1 = 0.0, y1 = 0.0;
    double x2 = 0.0, y2 = 0.0;
    int startLayer = 0;
    int endLayer = 0;
    double traceWidthMm = 0.25;
};

struct MultilayerRouteResult {
    bool ok = false;
    std::string error;
    int copperLayers = 2;
    int routedNets = 0;
    int failedNets = 0;
    std::vector<RoutedSegment> segments;
    std::vector<RoutedVia> vias;
};

// Route multiple nets over a 2/4/6/8-layer board using A* with layer preference & via cost.
MultilayerRouteResult routeMultilayerAStar(
    double boardWidthMm, double boardHeightMm, double gridPitchMm,
    const std::vector<std::string>& copperLayerNames,
    const std::vector<RouterObstacle>& obstacles,
    const std::vector<RouterNetRequest>& requests,
    double viaCost = 6.0);

struct DiffPairRequest {
    std::string netPos;
    std::string netNeg;
    std::string layer = "F.Cu";
    double traceWidthMm = 0.20;
    double spacingMm = 0.18;
    double startPx = 0.0, startPy = 0.0;
    double startNx = 0.0, startNy = 0.0;
    double endPx = 0.0, endPy = 0.0;
    double endNx = 0.0, endNy = 0.0;
    double maxSkewMm = 0.05;
};

struct DiffPairRouteResult {
    bool ok = false;
    std::string error;
    double lengthPosMm = 0.0;
    double lengthNegMm = 0.0;
    double skewMm = 0.0;
    int meanderBumps = 0;
    std::vector<RoutedSegment> segments;
};

// Route an edge-coupled differential pair with serpentine trombone length-matching.
DiffPairRouteResult routeDifferentialPair(const DiffPairRequest& req);

} // namespace lab::schematics
