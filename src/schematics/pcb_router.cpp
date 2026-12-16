#include "schematics/pcb_router.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <queue>
#include <tuple>
#include <unordered_map>

namespace lab::schematics {
namespace {

struct GridNode {
    int x = 0, y = 0, l = 0;
};

int encodeCell(int x, int y, int l, int nx, int ny) {
    return (l * ny + y) * nx + x;
}

double segLen(const RoutedSegment& s) {
    return std::hypot(s.x2 - s.x1, s.y2 - s.y1);
}

} // namespace

MultilayerRouteResult routeMultilayerAStar(
    double boardWidthMm, double boardHeightMm, double gridPitchMm,
    const std::vector<std::string>& copperLayerNames,
    const std::vector<RouterObstacle>& obstacles,
    const std::vector<RouterNetRequest>& requests,
    double viaCost) {
    MultilayerRouteResult res;
    res.copperLayers = static_cast<int>(copperLayerNames.size());
    if (copperLayerNames.empty() || boardWidthMm <= 0.0 || boardHeightMm <= 0.0 || gridPitchMm <= 0.0) {
        res.error = "Parametros de enrutamiento invalidos";
        return res;
    }

    const int nL = static_cast<int>(copperLayerNames.size());
    const int nx = std::clamp(static_cast<int>(std::ceil(boardWidthMm / gridPitchMm)) + 1, 4, 300);
    const int ny = std::clamp(static_cast<int>(std::ceil(boardHeightMm / gridPitchMm)) + 1, 4, 300);
    const int totalCells = nx * ny * nL;

    // cellOwner[idx] = 0 free, >0 net index (1-based), -1 permanent obstacle
    std::vector<int> cellOwner(static_cast<std::size_t>(totalCells), 0);
    std::unordered_map<std::string, int> netIdMap;
    int nextNetId = 1;
    auto getNetId = [&](const std::string& nm) -> int {
        auto it = netIdMap.find(nm);
        if (it != netIdMap.end()) return it->second;
        return netIdMap[nm] = nextNetId++;
    };

    auto toGx = [&](double xMm) { return std::clamp(static_cast<int>(std::llround(xMm / gridPitchMm)), 0, nx - 1); };
    auto toGy = [&](double yMm) { return std::clamp(static_cast<int>(std::llround(yMm / gridPitchMm)), 0, ny - 1); };

    // Rasterize keepout obstacles
    for (const auto& obs : obstacles) {
        const int gx0 = toGx(std::min(obs.x1, obs.x2));
        const int gx1 = toGx(std::max(obs.x1, obs.x2));
        const int gy0 = toGy(std::min(obs.y1, obs.y2));
        const int gy1 = toGy(std::max(obs.y1, obs.y2));
        const int mark = obs.ownerNet.empty() ? -1 : getNetId(obs.ownerNet);
        const int lStart = (obs.layerIndex < 0) ? 0 : std::clamp(obs.layerIndex, 0, nL - 1);
        const int lEnd = (obs.layerIndex < 0) ? (nL - 1) : lStart;
        for (int l = lStart; l <= lEnd; ++l) {
            for (int y = gy0; y <= gy1; ++y) {
                for (int x = gx0; x <= gx1; ++x) {
                    cellOwner[static_cast<std::size_t>(encodeCell(x, y, l, nx, ny))] = mark;
                }
            }
        }
    }

    std::vector<double> gScore(static_cast<std::size_t>(totalCells));
    std::vector<int> parent(static_cast<std::size_t>(totalCells));

    for (const auto& req : requests) {
        const int myId = getNetId(req.netName);
        const int sx = toGx(req.x1), sy = toGy(req.y1);
        const int ex = toGx(req.x2), ey = toGy(req.y2);
        const int sl = std::clamp(req.startLayer, 0, nL - 1);
        const int el = std::clamp(req.endLayer, 0, nL - 1);
        const int startIdx = encodeCell(sx, sy, sl, nx, ny);
        const int goalIdx = encodeCell(ex, ey, el, nx, ny);

        std::fill(gScore.begin(), gScore.end(), std::numeric_limits<double>::infinity());
        std::fill(parent.begin(), parent.end(), -1);

        using QItem = std::pair<double, int>;
        std::priority_queue<QItem, std::vector<QItem>, std::greater<QItem>> pq;
        gScore[static_cast<std::size_t>(startIdx)] = 0.0;
        const double h0 = static_cast<double>(std::abs(ex - sx) + std::abs(ey - sy)) +
                          (sl == el ? 0.0 : viaCost);
        pq.emplace(h0, startIdx);

        bool found = false;
        while (!pq.empty()) {
            const auto [f, cur] = pq.top();
            pq.pop();
            if (cur == goalIdx) { found = true; break; }
            const double curG = gScore[static_cast<std::size_t>(cur)];
            const int l = cur / (nx * ny);
            const int rem = cur % (nx * ny);
            const int y = rem / nx;
            const int x = rem % nx;
            const double curH = static_cast<double>(std::abs(ex - x) + std::abs(ey - y)) +
                                (l == el ? 0.0 : viaCost);
            if (f > curG + curH + 1e-6) continue;

            // Preferred orthogonal direction by layer parity (even = horizontal, odd = vertical)
            const bool preferHoriz = (l % 2 == 0);
            constexpr int dx[4] = {1, -1, 0, 0};
            constexpr int dy[4] = {0, 0, 1, -1};
            for (int d = 0; d < 4; ++d) {
                const int nx2 = x + dx[d];
                const int ny2 = y + dy[d];
                if (nx2 < 0 || nx2 >= nx || ny2 < 0 || ny2 >= ny) continue;
                const int nxt = encodeCell(nx2, ny2, l, nx, ny);
                const int occ = cellOwner[static_cast<std::size_t>(nxt)];
                if (nxt != goalIdx && occ != 0 && occ != myId) continue;
                const bool isHoriz = (dx[d] != 0);
                const double stepCost = (isHoriz == preferHoriz) ? 1.0 : 1.15;
                const double ng = curG + stepCost;
                if (ng < gScore[static_cast<std::size_t>(nxt)]) {
                    gScore[static_cast<std::size_t>(nxt)] = ng;
                    parent[static_cast<std::size_t>(nxt)] = cur;
                    const double h = static_cast<double>(std::abs(ex - nx2) + std::abs(ey - ny2)) +
                                     (l == el ? 0.0 : viaCost);
                    pq.emplace(ng + h, nxt);
                }
            }

            // Via transitions to any other copper layer (through-hole via checks stack clearance)
            for (int nl = 0; nl < nL; ++nl) {
                if (nl == l) continue;
                bool viaBlocked = false;
                for (int cl = 0; cl < nL; ++cl) {
                    const int cidx = encodeCell(x, y, cl, nx, ny);
                    const int occ = cellOwner[static_cast<std::size_t>(cidx)];
                    if (cidx != startIdx && cidx != goalIdx && occ != 0 && occ != myId) {
                        viaBlocked = true;
                        break;
                    }
                }
                if (viaBlocked) continue;
                const int nxt = encodeCell(x, y, nl, nx, ny);
                const double ng = curG + viaCost;
                if (ng < gScore[static_cast<std::size_t>(nxt)]) {
                    gScore[static_cast<std::size_t>(nxt)] = ng;
                    parent[static_cast<std::size_t>(nxt)] = cur;
                    const double h = static_cast<double>(std::abs(ex - x) + std::abs(ey - y)) +
                                     (nl == el ? 0.0 : viaCost);
                    pq.emplace(ng + h, nxt);
                }
            }
        }

        if (!found) {
            ++res.failedNets;
            continue;
        }
        ++res.routedNets;

        // Reconstruct path
        std::vector<GridNode> path;
        for (int c = goalIdx; c >= 0; c = parent[static_cast<std::size_t>(c)]) {
            const int l = c / (nx * ny);
            const int rem = c % (nx * ny);
            path.push_back({rem % nx, rem / nx, l});
            cellOwner[static_cast<std::size_t>(c)] = myId;
        }
        std::reverse(path.begin(), path.end());

        // Collapse collinear segments and emit vias on layer changes
        std::size_t segStart = 0;
        for (std::size_t i = 1; i < path.size(); ++i) {
            const auto& prev = path[i - 1];
            const auto& cur = path[i];
            if (cur.l != prev.l) {
                if (i - 1 > segStart) {
                    const auto& a = path[segStart];
                    res.segments.push_back({a.x * gridPitchMm, a.y * gridPitchMm,
                                            prev.x * gridPitchMm, prev.y * gridPitchMm,
                                            copperLayerNames[static_cast<std::size_t>(a.l)],
                                            req.traceWidthMm, req.netName});
                }
                // Reserve full stack for via barrel
                for (int cl = 0; cl < nL; ++cl) {
                    cellOwner[static_cast<std::size_t>(encodeCell(cur.x, cur.y, cl, nx, ny))] = myId;
                }
                res.vias.push_back({cur.x * gridPitchMm, cur.y * gridPitchMm, 0.8, 0.4, req.netName});
                segStart = i;
            } else if (i + 1 < path.size()) {
                const auto& nxt = path[i + 1];
                const int dx1 = cur.x - prev.x, dy1 = cur.y - prev.y;
                const int dx2 = nxt.x - cur.x, dy2 = nxt.y - cur.y;
                if (nxt.l == cur.l && dx1 == dx2 && dy1 == dy2) continue;
                const auto& a = path[segStart];
                res.segments.push_back({a.x * gridPitchMm, a.y * gridPitchMm,
                                        cur.x * gridPitchMm, cur.y * gridPitchMm,
                                        copperLayerNames[static_cast<std::size_t>(a.l)],
                                        req.traceWidthMm, req.netName});
                segStart = i;
            } else {
                const auto& a = path[segStart];
                res.segments.push_back({a.x * gridPitchMm, a.y * gridPitchMm,
                                        cur.x * gridPitchMm, cur.y * gridPitchMm,
                                        copperLayerNames[static_cast<std::size_t>(a.l)],
                                        req.traceWidthMm, req.netName});
            }
        }
    }

    res.ok = (res.failedNets == 0 && res.routedNets == static_cast<int>(requests.size()));
    if (!res.ok) res.error = "Algunas redes no pudieron ser enrutadas sin colision";
    return res;
}

DiffPairRouteResult routeDifferentialPair(const DiffPairRequest& req) {
    DiffPairRouteResult res;
    if (req.traceWidthMm <= 0.0 || req.spacingMm <= 0.0 || req.maxSkewMm <= 0.0) {
        res.error = "Parametros de par diferencial invalidos";
        return res;
    }

    const double pitch = req.traceWidthMm + req.spacingMm;
    // Construct coupled parallel centerline run between start midpoint and end midpoint
    const double sMx = 0.5 * (req.startPx + req.startNx);
    const double sMy = 0.5 * (req.startPy + req.startNy);
    const double eMx = 0.5 * (req.endPx + req.endNx);
    const double eMy = 0.5 * (req.endPy + req.endNy);

    // Coupled trunk runs horizontally from (trunkX0, trunkY) to (trunkX1, trunkY)
    const double dirX = (eMx >= sMx) ? 1.0 : -1.0;
    const double trunkX0 = sMx + dirX * std::max(1.5 * pitch, 1.0);
    const double trunkX1 = eMx - dirX * std::max(1.5 * pitch, 1.0);
    const double trunkY = 0.5 * (sMy + eMy);

    const double pTrunkY = trunkY - 0.5 * pitch;
    const double nTrunkY = trunkY + 0.5 * pitch;

    auto buildLeg = [&](double sx, double sy, double ex, double ey, double ty,
                        const std::string& net, std::vector<RoutedSegment>& outSegs) -> double {
        outSegs.clear();
        auto add = [&](double x1, double y1, double x2, double y2) {
            if (std::hypot(x2 - x1, y2 - y1) > 1e-6) {
                outSegs.push_back({x1, y1, x2, y2, req.layer, req.traceWidthMm, net});
            }
        };
        add(sx, sy, trunkX0, sy);
        add(trunkX0, sy, trunkX0, ty);
        add(trunkX0, ty, trunkX1, ty);
        add(trunkX1, ty, trunkX1, ey);
        add(trunkX1, ey, ex, ey);
        double total = 0.0;
        for (const auto& s : outSegs) total += segLen(s);
        return total;
    };

    std::vector<RoutedSegment> segP, segN;
    double lenP = buildLeg(req.startPx, req.startPy, req.endPx, req.endPy, pTrunkY, req.netPos, segP);
    double lenN = buildLeg(req.startNx, req.startNy, req.endNx, req.endNy, nTrunkY, req.netNeg, segN);

    // If |lenP - lenN| > maxSkewMm, insert serpentine trombone meanders on the shorter leg's trunk!
    double diff = std::abs(lenP - lenN);
    if (diff > req.maxSkewMm && std::abs(trunkX1 - trunkX0) > 2.0 * pitch) {
        const bool padPos = (lenP < lenN);
        auto& targetSegs = padPos ? segP : segN;
        const double ty = padPos ? pTrunkY : nTrunkY;
        const double outwardSign = padPos ? -1.0 : 1.0; // meander away from partner trace so clearance never shrinks!
        const std::string& net = padPos ? req.netPos : req.netNeg;

        // Replace the horizontal trunk segment (y1==ty && y2==ty) with serpentine bumps adding `diff` mm
        const double span = std::abs(trunkX1 - trunkX0);
        const double stepX = std::max(2.0 * pitch, 0.8);
        const int maxBumps = std::max(1, static_cast<int>(std::floor((span - stepX) / (2.0 * stepX))));
        // Each bump of amplitude A adds exactly 2*A mm of path length
        int bumps = std::clamp(static_cast<int>(std::ceil(diff / (4.0 * pitch))), 1, maxBumps);
        const double amp = diff / (2.0 * static_cast<double>(bumps));

        std::vector<RoutedSegment> rebuilt;
        for (const auto& s : targetSegs) {
            if (std::abs(s.y1 - ty) < 1e-6 && std::abs(s.y2 - ty) < 1e-6 && std::abs(s.x2 - s.x1) > 1.5 * pitch) {
                double cx = s.x1;
                const double sgn = (s.x2 >= s.x1) ? 1.0 : -1.0;
                const double margin = 0.5 * (std::abs(s.x2 - s.x1) - static_cast<double>(bumps) * 2.0 * stepX);
                const double lead = std::max(0.25 * stepX, margin);
                const double nx0 = cx + sgn * lead;
                rebuilt.push_back({cx, ty, nx0, ty, req.layer, req.traceWidthMm, net});
                cx = nx0;
                for (int b = 0; b < bumps; ++b) {
                    const double yOut = ty + outwardSign * amp;
                    rebuilt.push_back({cx, ty, cx, yOut, req.layer, req.traceWidthMm, net});
                    rebuilt.push_back({cx, yOut, cx + sgn * stepX, yOut, req.layer, req.traceWidthMm, net});
                    rebuilt.push_back({cx + sgn * stepX, yOut, cx + sgn * stepX, ty, req.layer, req.traceWidthMm, net});
                    cx += sgn * stepX;
                    if (b + 1 < bumps) {
                        rebuilt.push_back({cx, ty, cx + sgn * stepX, ty, req.layer, req.traceWidthMm, net});
                        cx += sgn * stepX;
                    }
                }
                if (std::abs(s.x2 - cx) > 1e-6) {
                    rebuilt.push_back({cx, ty, s.x2, ty, req.layer, req.traceWidthMm, net});
                }
                res.meanderBumps = bumps;
            } else {
                rebuilt.push_back(s);
            }
        }
        targetSegs = std::move(rebuilt);
        lenP = 0.0; for (const auto& s : segP) lenP += segLen(s);
        lenN = 0.0; for (const auto& s : segN) lenN += segLen(s);
    }

    res.segments.reserve(segP.size() + segN.size());
    res.segments.insert(res.segments.end(), segP.begin(), segP.end());
    res.segments.insert(res.segments.end(), segN.begin(), segN.end());
    res.lengthPosMm = lenP;
    res.lengthNegMm = lenN;
    res.skewMm = std::abs(lenP - lenN);
    res.ok = (res.skewMm <= req.maxSkewMm + 1e-4);
    if (!res.ok) res.error = "Skew residual excede la tolerancia solicitada";
    return res;
}

} // namespace lab::schematics
