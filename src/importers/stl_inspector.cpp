#include "importers/stl_inspector.h"

#include "curriculum/sha256.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <limits>
#include <map>
#include <queue>
#include <set>
#include <sstream>
#include <tuple>
#include <unordered_map>
#include <vector>

namespace lab::importers {

namespace {

std::string jsonEscape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (char c : s) {
        if (c == '"') out += "\\\"";
        else if (c == '\\') out += "\\\\";
        else if (static_cast<unsigned char>(c) >= 32) out += c;
    }
    return out;
}

std::uint32_t readLe32(const std::uint8_t* p) {
    return static_cast<std::uint32_t>(p[0]) |
           (static_cast<std::uint32_t>(p[1]) << 8) |
           (static_cast<std::uint32_t>(p[2]) << 16) |
           (static_cast<std::uint32_t>(p[3]) << 24);
}

void writeLe32(std::vector<std::uint8_t>& out, std::uint32_t v) {
    out.push_back(static_cast<std::uint8_t>(v & 0xFFu));
    out.push_back(static_cast<std::uint8_t>((v >> 8) & 0xFFu));
    out.push_back(static_cast<std::uint8_t>((v >> 16) & 0xFFu));
    out.push_back(static_cast<std::uint8_t>((v >> 24) & 0xFFu));
}

float readLeFloat(const std::uint8_t* p) {
    const std::uint32_t u = readLe32(p);
    float f = 0.0f;
    std::memcpy(&f, &u, sizeof(float));
    return f;
}

void writeLeFloat(std::vector<std::uint8_t>& out, float f) {
    std::uint32_t u = 0;
    std::memcpy(&u, &f, sizeof(float));
    writeLe32(out, u);
}

using Vec3 = std::array<double, 3>;

Vec3 sub3(const Vec3& a, const Vec3& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
Vec3 add3(const Vec3& a, const Vec3& b) { return {a[0] + b[0], a[1] + b[1], a[2] + b[2]}; }
Vec3 scale3(const Vec3& a, double s) { return {a[0] * s, a[1] * s, a[2] * s}; }
double dot3(const Vec3& a, const Vec3& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
Vec3 cross3(const Vec3& a, const Vec3& b) {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}
double norm3(const Vec3& a) { return std::sqrt(dot3(a, a)); }
Vec3 unit3(const Vec3& a) {
    const double n = norm3(a);
    return (n > 1e-15) ? scale3(a, 1.0 / n) : Vec3{0.0, 0.0, 0.0};
}

struct QuantKey {
    std::int64_t x = 0, y = 0, z = 0;
    bool operator==(const QuantKey& o) const = default;
};

struct QuantKeyHash {
    std::size_t operator()(const QuantKey& k) const noexcept {
        std::size_t h = static_cast<std::size_t>(k.x) * 73856093ULL;
        h ^= static_cast<std::size_t>(k.y) * 19349663ULL;
        h ^= static_cast<std::size_t>(k.z) * 83492791ULL;
        return h;
    }
};

QuantKey quantizeVert(const Vec3& v, double invTol = 1e5) {
    return {
        static_cast<std::int64_t>(std::llround(v[0] * invTol)),
        static_cast<std::int64_t>(std::llround(v[1] * invTol)),
        static_cast<std::int64_t>(std::llround(v[2] * invTol)),
    };
}

std::uint64_t edgeKey(std::uint32_t a, std::uint32_t b) {
    if (a > b) std::swap(a, b);
    return (static_cast<std::uint64_t>(a) << 32) | static_cast<std::uint64_t>(b);
}

struct ParsedMesh {
    bool ok = false;
    std::string error;
    std::string format;
    std::string headerText;
    std::vector<Vec3> verts;
    std::vector<std::array<std::uint32_t, 3>> tris;
};

ParsedMesh parseStlToIndexedMesh(std::span<const std::uint8_t> data, double weldInvTol = 1e5) {
    ParsedMesh pm;
    if (data.size() < 15) {
        pm.error = "Archivo STL vacio o demasiado pequeno";
        return pm;
    }

    std::unordered_map<QuantKey, std::uint32_t, QuantKeyHash> vmap;
    auto intern = [&](const Vec3& v) -> std::uint32_t {
        const QuantKey k = quantizeVert(v, weldInvTol);
        auto it = vmap.find(k);
        if (it != vmap.end()) return it->second;
        const std::uint32_t idx = static_cast<std::uint32_t>(pm.verts.size());
        pm.verts.push_back(v);
        vmap.emplace(k, idx);
        return idx;
    };

    if (data.size() >= 84) {
        const std::uint32_t triCount = readLe32(data.data() + 80);
        const std::uint64_t expectedSize = 84ULL + 50ULL * static_cast<std::uint64_t>(triCount);
        if (triCount > 0 && expectedSize == data.size()) {
            pm.format = "binary";
            std::string hdr(reinterpret_cast<const char*>(data.data()), 80);
            const auto nul = hdr.find('\0');
            if (nul != std::string::npos) hdr.resize(nul);
            pm.headerText = hdr;
            pm.tris.reserve(triCount);
            vmap.reserve(triCount);

            for (std::uint32_t i = 0; i < triCount; ++i) {
                const std::uint8_t* rec = data.data() + 84 + static_cast<std::size_t>(i) * 50;
                const Vec3 v0{readLeFloat(rec + 12), readLeFloat(rec + 16), readLeFloat(rec + 20)};
                const Vec3 v1{readLeFloat(rec + 24), readLeFloat(rec + 28), readLeFloat(rec + 32)};
                const Vec3 v2{readLeFloat(rec + 36), readLeFloat(rec + 40), readLeFloat(rec + 44)};
                for (const auto& v : {v0, v1, v2}) {
                    for (double c : v) {
                        if (!std::isfinite(c)) {
                            pm.error = "Coordenada no finita en STL binario";
                            return pm;
                        }
                    }
                }
                pm.tris.push_back({intern(v0), intern(v1), intern(v2)});
            }
            pm.ok = true;
            return pm;
        }
    }

    std::string text(reinterpret_cast<const char*>(data.data()), data.size());
    std::istringstream iss(text);
    std::string line;
    bool sawSolid = false;
    bool sawEndSolid = false;
    std::vector<Vec3> triVerts;

    while (std::getline(iss, line)) {
        std::istringstream ls(line);
        std::string kw;
        if (!(ls >> kw)) continue;
        std::string lower = kw;
        for (char& c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (lower == "solid" && !sawSolid) {
            sawSolid = true;
            std::string rest;
            std::getline(ls, rest);
            pm.headerText = rest;
        } else if (lower == "vertex") {
            double x = 0.0, y = 0.0, z = 0.0;
            if (!(ls >> x >> y >> z) || !std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z)) {
                pm.error = "Vertice malformado en STL ASCII";
                return pm;
            }
            triVerts.push_back({x, y, z});
            if (triVerts.size() == 3) {
                pm.tris.push_back({intern(triVerts[0]), intern(triVerts[1]), intern(triVerts[2])});
                triVerts.clear();
            }
        } else if (lower == "endsolid") {
            sawEndSolid = true;
        }
    }

    if (!sawSolid || !sawEndSolid || pm.tris.empty() || !triVerts.empty()) {
        pm.error = "STL invalido, truncado o corrupto";
        return pm;
    }
    pm.format = "ascii";
    pm.ok = true;
    return pm;
}

void computeTopologyMetrics(const ParsedMesh& pm, StlMetrics& m) {
    Vec3 bmin{std::numeric_limits<double>::infinity(),
              std::numeric_limits<double>::infinity(),
              std::numeric_limits<double>::infinity()};
    Vec3 bmax{-std::numeric_limits<double>::infinity(),
              -std::numeric_limits<double>::infinity(),
              -std::numeric_limits<double>::infinity()};
    double area = 0.0;
    double signedVol = 0.0;

    std::unordered_map<std::uint64_t, std::uint32_t> edgeCount;
    std::unordered_map<std::uint64_t, int> edgeOrientationBalance;
    edgeCount.reserve(pm.tris.size() * 2);
    edgeOrientationBalance.reserve(pm.tris.size() * 2);
    std::set<std::array<std::uint32_t, 3>> seenTris;
    std::uint32_t degen = 0;
    std::uint32_t dups = 0;

    for (const auto& t : pm.tris) {
        const Vec3& v0 = pm.verts[t[0]];
        const Vec3& v1 = pm.verts[t[1]];
        const Vec3& v2 = pm.verts[t[2]];
        for (const auto& v : {v0, v1, v2}) {
            for (int a = 0; a < 3; ++a) {
                bmin[static_cast<std::size_t>(a)] = std::min(bmin[static_cast<std::size_t>(a)], v[static_cast<std::size_t>(a)]);
                bmax[static_cast<std::size_t>(a)] = std::max(bmax[static_cast<std::size_t>(a)], v[static_cast<std::size_t>(a)]);
            }
        }
        const Vec3 cr = cross3(sub3(v1, v0), sub3(v2, v0));
        const double triArea = 0.5 * norm3(cr);
        area += triArea;
        signedVol += dot3(v0, cross3(v1, v2)) / 6.0;

        if (t[0] == t[1] || t[1] == t[2] || t[2] == t[0] || triArea < 1e-12) {
            ++degen;
            continue;
        }
        std::array<std::uint32_t, 3> sortedT = t;
        std::sort(sortedT.begin(), sortedT.end());
        if (!seenTris.insert(sortedT).second) {
            ++dups;
        }
        const std::array<std::pair<std::uint32_t, std::uint32_t>, 3> halfEdges = {
            std::pair{t[0], t[1]}, std::pair{t[1], t[2]}, std::pair{t[2], t[0]}
        };
        for (const auto& [ea, eb] : halfEdges) {
            const std::uint64_t ek = edgeKey(ea, eb);
            ++edgeCount[ek];
            edgeOrientationBalance[ek] += (ea < eb ? 1 : -1);
        }
    }

    std::uint32_t boundary = 0;
    std::uint32_t nonManifold = 0;
    std::uint32_t inconsistent = 0;
    std::map<std::uint32_t, std::vector<std::uint32_t>> nmAdj;
    for (const auto& [ek, cnt] : edgeCount) {
        if (cnt == 1) ++boundary;
        else if (cnt > 2) {
            ++nonManifold;
            const std::uint32_t u = static_cast<std::uint32_t>(ek >> 32);
            const std::uint32_t v = static_cast<std::uint32_t>(ek & 0xFFFFFFFFu);
            nmAdj[u].push_back(v);
            nmAdj[v].push_back(u);
        }
        if (cnt >= 2 && edgeOrientationBalance[ek] != 0) ++inconsistent;
    }

    // Count connected components (loops/chains) in the non-manifold edge subgraph
    std::uint32_t nmLoops = 0;
    std::set<std::uint32_t> nmVis;
    for (const auto& [startV, _] : nmAdj) {
        if (nmVis.contains(startV)) continue;
        ++nmLoops;
        std::queue<std::uint32_t> q;
        q.push(startV);
        nmVis.insert(startV);
        while (!q.empty()) {
            const std::uint32_t u = q.front();
            q.pop();
            for (std::uint32_t nb : nmAdj[u]) {
                if (nmVis.insert(nb).second) q.push(nb);
            }
        }
    }

    m.triangleCount = static_cast<std::uint32_t>(pm.tris.size());
    m.uniqueVertexCount = static_cast<std::uint32_t>(pm.verts.size());
    m.uniqueEdgeCount = static_cast<std::uint32_t>(edgeCount.size());
    m.degenerateFaceCount = degen;
    m.duplicateFaceCount = dups;
    m.boundaryEdgeCount = boundary;
    m.nonManifoldEdgeCount = nonManifold;
    m.inconsistentEdgeCount = inconsistent;
    m.nonManifoldLoopCount = nmLoops;
    m.isWatertightManifold = (m.triangleCount > 0 && degen == 0 && dups == 0 && boundary == 0 && nonManifold == 0);
    m.isClosedManifold = (m.isWatertightManifold && inconsistent == 0);
    m.bboxMinMm = bmin;
    m.bboxMaxMm = bmax;
    for (int a = 0; a < 3; ++a) m.sizeMm[static_cast<std::size_t>(a)] = bmax[static_cast<std::size_t>(a)] - bmin[static_cast<std::size_t>(a)];
    m.surfaceAreaMm2 = area;
    m.volumeMm3 = std::abs(signedVol);
}

std::vector<std::uint8_t> serializeBinaryStl(const std::vector<Vec3>& verts,
                                             const std::vector<std::array<std::uint32_t, 3>>& tris,
                                             const std::string& header) {
    std::vector<std::uint8_t> out;
    out.reserve(84 + tris.size() * 50);
    std::string h = header;
    if (h.size() > 80) h.resize(80);
    out.insert(out.end(), h.begin(), h.end());
    out.insert(out.end(), 80 - h.size(), 0u);
    writeLe32(out, static_cast<std::uint32_t>(tris.size()));
    for (const auto& t : tris) {
        const Vec3& v0 = verts[t[0]];
        const Vec3& v1 = verts[t[1]];
        const Vec3& v2 = verts[t[2]];
        const Vec3 n = unit3(cross3(sub3(v1, v0), sub3(v2, v0)));
        for (int a = 0; a < 3; ++a) writeLeFloat(out, static_cast<float>(n[static_cast<std::size_t>(a)]));
        for (const Vec3& v : {v0, v1, v2}) {
            for (int a = 0; a < 3; ++a) writeLeFloat(out, static_cast<float>(v[static_cast<std::size_t>(a)]));
        }
        out.push_back(0u);
        out.push_back(0u);
    }
    return out;
}

} // namespace

StlMetrics inspectStlBytes(std::span<const std::uint8_t> data, const std::string& label) {
    StlMetrics m;
    m.sourcePath = label;
    m.sha256 = lab::curriculum::Sha256::hashBytes(data);

    ParsedMesh pm = parseStlToIndexedMesh(data, 1e5);
    if (!pm.ok) {
        m.error = pm.error;
        return m;
    }
    m.format = pm.format;
    m.headerText = pm.headerText;
    computeTopologyMetrics(pm, m);
    m.ok = true;
    return m;
}

StlMetrics inspectStlFile(const std::filesystem::path& path) {
    StlMetrics m;
    auto u8 = path.u8string();
    m.sourcePath.assign(reinterpret_cast<const char*>(u8.data()), u8.size());
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f) {
        m.error = "No se pudo abrir archivo .stl: " + m.sourcePath;
        return m;
    }
    const auto sz = f.tellg();
    if (sz <= 0 || sz > (128LL << 20)) {
        m.error = "Tamano invalido de archivo .stl";
        return m;
    }
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(sz));
    f.seekg(0);
    f.read(reinterpret_cast<char*>(bytes.data()), sz);
    return inspectStlBytes(bytes, m.sourcePath);
}

StlRepairReport repairStlBytes(std::span<const std::uint8_t> data,
                               std::vector<std::uint8_t>& outBinaryStl,
                               const std::string& label) {
    StlRepairOptions opts;
    opts.separateLoops = true;
    opts.epsilonMm = 2.5e-4;
    opts.enforceOutwardOrientation = true;
    return repairNonManifoldStl(data, outBinaryStl, opts, label);
}

StlRepairReport repairNonManifoldStl(std::span<const std::uint8_t> data,
                                     std::vector<std::uint8_t>& outBinaryStl,
                                     const StlRepairOptions& opts,
                                     const std::string& label) {
    StlRepairReport rep;
    rep.inputPath = label;
    rep.before = inspectStlBytes(data, label);
    if (!rep.before.ok) {
        rep.error = rep.before.error;
        return rep;
    }

    ParsedMesh pm = parseStlToIndexedMesh(data, 1e5);
    if (!pm.ok) {
        rep.error = pm.error;
        return rep;
    }

    // Pass 1: Remove degenerate and exact duplicate triangles
    std::vector<std::array<std::uint32_t, 3>> cleanTris;
    cleanTris.reserve(pm.tris.size());
    std::set<std::array<std::uint32_t, 3>> seen;
    for (const auto& t : pm.tris) {
        const double area = 0.5 * norm3(cross3(sub3(pm.verts[t[1]], pm.verts[t[0]]),
                                               sub3(pm.verts[t[2]], pm.verts[t[0]])));
        if (t[0] == t[1] || t[1] == t[2] || t[2] == t[0] || area < 1e-12) {
            ++rep.removedDegenerates;
            continue;
        }
        std::array<std::uint32_t, 3> key = t;
        std::sort(key.begin(), key.end());
        if (!seen.insert(key).second) {
            ++rep.removedDuplicates;
            continue;
        }
        cleanTris.push_back(t);
    }
    pm.tris = std::move(cleanTris);

    // Pass 2: Split non-manifold pinch edges via local face-fan umbrella clustering.
    // For every vertex touching a non-manifold edge (incidence > 2), cluster its incident faces
    // into edge-connected manifold umbrellas (pairing faces across non-manifold edges by cyclic
    // angular order + opposite half-edges), then split each secondary umbrella onto a displaced copy.
    for (int iter = 0; opts.separateLoops && iter < 4; ++iter) {
        std::unordered_map<std::uint64_t, std::vector<std::uint32_t>> edgeFaces;
        edgeFaces.reserve(pm.tris.size() * 2);
        for (std::uint32_t fi = 0; fi < pm.tris.size(); ++fi) {
            const auto& t = pm.tris[fi];
            edgeFaces[edgeKey(t[0], t[1])].push_back(fi);
            edgeFaces[edgeKey(t[1], t[2])].push_back(fi);
            edgeFaces[edgeKey(t[2], t[0])].push_back(fi);
        }

        std::set<std::uint64_t> nmEdges;
        std::set<std::uint32_t> nmVerts;
        for (const auto& [ek, flist] : edgeFaces) {
            if (flist.size() > 2) {
                nmEdges.insert(ek);
                nmVerts.insert(static_cast<std::uint32_t>(ek >> 32));
                nmVerts.insert(static_cast<std::uint32_t>(ek & 0xFFFFFFFFu));
            }
        }
        if (nmEdges.empty()) break;

        // For each non-manifold edge (u, v), pair its incident faces into manifold pairs by
        // sorting cyclically around axis (v - u); when two faces are coplanar (equal angle),
        // break ties using their outward normal sign around the axis so touching shells never tangle.
        std::map<std::uint64_t, std::vector<std::pair<std::uint32_t, std::uint32_t>>> nmPairs;
        for (std::uint64_t ek : nmEdges) {
            const std::uint32_t u = static_cast<std::uint32_t>(ek >> 32);
            const std::uint32_t v = static_cast<std::uint32_t>(ek & 0xFFFFFFFFu);
            const Vec3 axis = unit3(sub3(pm.verts[v], pm.verts[u]));
            const Vec3 tmp = (std::abs(axis[0]) < 0.8) ? Vec3{1.0, 0.0, 0.0} : Vec3{0.0, 1.0, 0.0};
            const Vec3 b1 = unit3(cross3(axis, tmp));
            const Vec3 b2 = cross3(axis, b1);

            struct FanFace {
                std::uint32_t fi = 0;
                double angle = 0.0;
                bool forward = true;
            };
            std::vector<FanFace> ring;
            for (std::uint32_t fi : edgeFaces[ek]) {
                const auto& t = pm.tris[fi];
                std::uint32_t w = t[0];
                bool fwd = false;
                for (int k = 0; k < 3; ++k) {
                    const std::uint32_t a = t[static_cast<std::size_t>(k)];
                    const std::uint32_t b = t[static_cast<std::size_t>((k + 1) % 3)];
                    if (a == u && b == v) { fwd = true; w = t[static_cast<std::size_t>((k + 2) % 3)]; break; }
                    if (a == v && b == u) { fwd = false; w = t[static_cast<std::size_t>((k + 2) % 3)]; break; }
                }
                const Vec3 d = sub3(pm.verts[w], pm.verts[u]);
                const double ang = std::atan2(dot3(d, b2), dot3(d, b1));
                ring.push_back({fi, ang, fwd});
            }
            // Pair each forward face (u->v) with the closest backward face (v->u) in cyclic solid-wedge order
            std::vector<FanFace> fwds, bwds;
            for (const auto& rf : ring) {
                if (rf.forward) fwds.push_back(rf);
                else bwds.push_back(rf);
            }
            auto& pairs = nmPairs[ek];
            if (fwds.size() == bwds.size() && fwds.size() == 2) {
                constexpr double kTwoPi = 6.28318530717958647692;
                auto wedge = [&](double aFrom, double aTo) {
                    double d = aTo - aFrom;
                    while (d < 0.0) d += kTwoPi;
                    while (d >= kTwoPi) d -= kTwoPi;
                    return d;
                };
                // For outward CCW faces, n = axis x d points +CCW for forward (u->v), so outside air is +CCW
                // of forward and solid interior spans +CCW from backward (v->u) to forward (u->v).
                const double cost0 = wedge(bwds[0].angle, fwds[0].angle) + wedge(bwds[1].angle, fwds[1].angle);
                const double cost1 = wedge(bwds[1].angle, fwds[0].angle) + wedge(bwds[0].angle, fwds[1].angle);
                if (cost0 <= cost1) {
                    pairs.emplace_back(fwds[0].fi, bwds[0].fi);
                    pairs.emplace_back(fwds[1].fi, bwds[1].fi);
                } else {
                    pairs.emplace_back(fwds[0].fi, bwds[1].fi);
                    pairs.emplace_back(fwds[1].fi, bwds[0].fi);
                }
            } else {
                std::sort(ring.begin(), ring.end(), [](const FanFace& a, const FanFace& b) {
                    if (std::abs(a.angle - b.angle) > 1e-6) return a.angle < b.angle;
                    return a.forward < b.forward;
                });
                int bestShift = 0;
                if (ring.size() >= 4 && (ring.size() % 2 == 0)) {
                    auto scoreShift = [&](int sh) {
                        int opp = 0;
                        for (std::size_t i = 0; i < ring.size(); i += 2) {
                            const auto& a = ring[(i + static_cast<std::size_t>(sh)) % ring.size()];
                            const auto& b = ring[(i + 1 + static_cast<std::size_t>(sh)) % ring.size()];
                            if (a.forward != b.forward) ++opp;
                        }
                        return opp;
                    };
                    if (scoreShift(1) > scoreShift(0)) bestShift = 1;
                }
                for (std::size_t i = 0; i + 1 < ring.size(); i += 2) {
                    const auto& a = ring[(i + static_cast<std::size_t>(bestShift)) % ring.size()];
                    const auto& b = ring[(i + 1 + static_cast<std::size_t>(bestShift)) % ring.size()];
                    pairs.emplace_back(a.fi, b.fi);
                }
            }
        }

        // Build vertex -> incident faces list only for non-manifold vertices
        std::unordered_map<std::uint32_t, std::vector<std::uint32_t>> vertFaces;
        for (std::uint32_t fi = 0; fi < pm.tris.size(); ++fi) {
            const auto& t = pm.tris[fi];
            for (int k = 0; k < 3; ++k) {
                const std::uint32_t v = t[static_cast<std::size_t>(k)];
                if (nmVerts.contains(v)) vertFaces[v].push_back(fi);
            }
        }

        bool anySplit = false;
        for (std::uint32_t v : nmVerts) {
            const auto& inc = vertFaces[v];
            if (inc.size() < 3) continue;
            std::unordered_map<std::uint32_t, std::size_t> f2idx;
            for (std::size_t i = 0; i < inc.size(); ++i) f2idx[inc[i]] = i;

            std::vector<std::vector<std::size_t>> adj(inc.size());
            for (std::size_t i = 0; i < inc.size(); ++i) {
                const auto& t = pm.tris[inc[i]];
                for (int k = 0; k < 3; ++k) {
                    const std::uint32_t a = t[static_cast<std::size_t>(k)];
                    const std::uint32_t b = t[static_cast<std::size_t>((k + 1) % 3)];
                    if (a != v && b != v) continue;
                    const std::uint64_t ek = edgeKey(a, b);
                    const auto& ef = edgeFaces[ek];
                    if (ef.size() == 2) {
                        const std::uint32_t other = (ef[0] == inc[i]) ? ef[1] : ef[0];
                        auto it = f2idx.find(other);
                        if (it != f2idx.end()) adj[i].push_back(it->second);
                    } else if (nmPairs.contains(ek)) {
                        for (const auto& [fa, fb] : nmPairs[ek]) {
                            if (fa == inc[i] && f2idx.contains(fb)) adj[i].push_back(f2idx[fb]);
                            else if (fb == inc[i] && f2idx.contains(fa)) adj[i].push_back(f2idx[fa]);
                        }
                    }
                }
            }

            std::vector<int> comp(inc.size(), -1);
            int nComps = 0;
            for (std::size_t i = 0; i < inc.size(); ++i) {
                if (comp[i] >= 0) continue;
                std::queue<std::size_t> q;
                q.push(i);
                comp[i] = nComps;
                while (!q.empty()) {
                    const std::size_t u = q.front();
                    q.pop();
                    for (std::size_t nb : adj[u]) {
                        if (comp[nb] < 0) {
                            comp[nb] = nComps;
                            q.push(nb);
                        }
                    }
                }
                ++nComps;
            }
            if (nComps <= 1) continue;

            const Vec3 basePos = pm.verts[v];
            for (int c = 1; c < nComps; ++c) {
                Vec3 centroidDir{0.0, 0.0, 0.0};
                Vec3 avgNorm{0.0, 0.0, 0.0};
                for (std::size_t i = 0; i < inc.size(); ++i) {
                    if (comp[i] != c) continue;
                    const auto& t = pm.tris[inc[i]];
                    const Vec3 triCenter = scale3(add3(add3(pm.verts[t[0]], pm.verts[t[1]]), pm.verts[t[2]]), 1.0 / 3.0);
                    centroidDir = add3(centroidDir, sub3(triCenter, basePos));
                    avgNorm = add3(avgNorm, unit3(cross3(sub3(pm.verts[t[1]], pm.verts[t[0]]),
                                                         sub3(pm.verts[t[2]], pm.verts[t[0]]))));
                }
                Vec3 dir = unit3(centroidDir);
                if (norm3(dir) < 0.5) dir = unit3(avgNorm);
                if (norm3(dir) < 0.5) dir = {0.0, 0.0, 1.0};
                const double eps = std::max(0.0, opts.epsilonMm);
                const Vec3 shifted = add3(basePos, scale3(dir, eps * static_cast<double>(c)));
                const std::uint32_t newVid = static_cast<std::uint32_t>(pm.verts.size());
                pm.verts.push_back(shifted);
                for (std::size_t i = 0; i < inc.size(); ++i) {
                    if (comp[i] != c) continue;
                    auto& t = pm.tris[inc[i]];
                    for (int k = 0; k < 3; ++k) {
                        if (t[static_cast<std::size_t>(k)] == v) t[static_cast<std::size_t>(k)] = newVid;
                    }
                }
                ++rep.splitVertices;
                anySplit = true;
            }
        }
        if (!anySplit) break;
    }

    // Pass 3: Close simple open boundary loops (for meshes with missing faces / planar holes)
    {
        std::unordered_map<std::uint64_t, std::uint32_t> eCnt;
        std::map<std::uint32_t, std::vector<std::uint32_t>> bNext;
        for (const auto& t : pm.tris) {
            ++eCnt[edgeKey(t[0], t[1])];
            ++eCnt[edgeKey(t[1], t[2])];
            ++eCnt[edgeKey(t[2], t[0])];
        }
        for (const auto& t : pm.tris) {
            for (int k = 0; k < 3; ++k) {
                const std::uint32_t a = t[static_cast<std::size_t>(k)];
                const std::uint32_t b = t[static_cast<std::size_t>((k + 1) % 3)];
                if (eCnt[edgeKey(a, b)] == 1) {
                    // Boundary half-edge to close runs in reverse direction: b -> a
                    bNext[b].push_back(a);
                }
            }
        }
        std::set<std::pair<std::uint32_t, std::uint32_t>> used;
        for (const auto& [startV, nexts] : bNext) {
            for (std::uint32_t nb : nexts) {
                if (used.contains({startV, nb})) continue;
                std::vector<std::uint32_t> loop;
                std::uint32_t cur = startV;
                std::uint32_t nxt = nb;
                bool closed = false;
                for (int step = 0; step < 512; ++step) {
                    used.insert({cur, nxt});
                    loop.push_back(cur);
                    if (nxt == startV) { closed = true; break; }
                    auto it = bNext.find(nxt);
                    if (it == bNext.end() || it->second.empty()) break;
                    std::uint32_t pick = std::numeric_limits<std::uint32_t>::max();
                    for (std::uint32_t cand : it->second) {
                        if (!used.contains({nxt, cand})) { pick = cand; break; }
                    }
                    if (pick == std::numeric_limits<std::uint32_t>::max()) break;
                    cur = nxt;
                    nxt = pick;
                }
                if (closed && loop.size() >= 3) {
                    if (loop.size() == 3) {
                        std::array<std::uint32_t, 3> cand{loop[0], loop[1], loop[2]};
                        std::array<std::uint32_t, 3> sortedCand = cand;
                        std::sort(sortedCand.begin(), sortedCand.end());
                        bool exists = false;
                        for (const auto& t : pm.tris) {
                            auto st = t;
                            std::sort(st.begin(), st.end());
                            if (st == sortedCand) { exists = true; break; }
                        }
                        if (!exists) {
                            pm.tris.push_back(cand);
                            ++rep.addedTriangles;
                            ++rep.holesFilled;
                        }
                    } else {
                        Vec3 c{0.0, 0.0, 0.0};
                        for (std::uint32_t vid : loop) c = add3(c, pm.verts[vid]);
                        c = scale3(c, 1.0 / static_cast<double>(loop.size()));
                        const std::uint32_t cid = static_cast<std::uint32_t>(pm.verts.size());
                        pm.verts.push_back(c);
                        for (std::size_t i = 0; i < loop.size(); ++i) {
                            pm.tris.push_back({loop[i], loop[(i + 1) % loop.size()], cid});
                            ++rep.addedTriangles;
                        }
                        ++rep.holesFilled;
                    }
                }
            }
        }
    }

    // Pass 4: Enforce coherent outward orientation (positive algebraic volume per closed shell)
    if (opts.enforceOutwardOrientation && !pm.tris.empty()) {
        double signedVol = 0.0;
        for (const auto& t : pm.tris) {
            signedVol += dot3(pm.verts[t[0]], cross3(pm.verts[t[1]], pm.verts[t[2]])) / 6.0;
        }
        if (signedVol < 0.0) {
            for (auto& t : pm.tris) std::swap(t[1], t[2]);
        }
    }

    outBinaryStl = serializeBinaryStl(pm.verts, pm.tris, "Repaired Binary STL (Manifold C++23)");
    rep.after = inspectStlBytes(outBinaryStl, label.empty() ? "repaired.stl" : label);
    rep.ok = rep.after.ok;
    if (!rep.ok) rep.error = rep.after.error;
    return rep;
}

StlRepairReport repairStlFile(const std::filesystem::path& inputPath,
                              const std::filesystem::path& outputPath) {
    StlRepairReport rep;
    auto inU8 = inputPath.u8string();
    auto outU8 = outputPath.u8string();
    rep.inputPath.assign(reinterpret_cast<const char*>(inU8.data()), inU8.size());
    rep.outputPath.assign(reinterpret_cast<const char*>(outU8.data()), outU8.size());

    std::error_code ec;
    if (std::filesystem::weakly_canonical(inputPath, ec) == std::filesystem::weakly_canonical(outputPath, ec)) {
        rep.error = "La ruta de salida no puede sobrescribir el STL original";
        return rep;
    }
    std::ifstream f(inputPath, std::ios::binary | std::ios::ate);
    if (!f) {
        rep.error = "No se pudo abrir archivo STL de entrada: " + rep.inputPath;
        return rep;
    }
    const auto sz = f.tellg();
    if (sz <= 0 || sz > (128LL << 20)) {
        rep.error = "Tamano invalido de STL de entrada";
        return rep;
    }
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(sz));
    f.seekg(0);
    f.read(reinterpret_cast<char*>(bytes.data()), sz);

    std::vector<std::uint8_t> outBytes;
    rep = repairStlBytes(bytes, outBytes, rep.inputPath);
    rep.outputPath.assign(reinterpret_cast<const char*>(outU8.data()), outU8.size());
    if (!rep.ok) return rep;

    if (outputPath.has_parent_path()) {
        std::filesystem::create_directories(outputPath.parent_path(), ec);
    }
    std::ofstream of(outputPath, std::ios::binary | std::ios::trunc);
    if (!of) {
        rep.ok = false;
        rep.error = "No se pudo escribir STL reparado: " + rep.outputPath;
        return rep;
    }
    of.write(reinterpret_cast<const char*>(outBytes.data()), static_cast<std::streamsize>(outBytes.size()));
    of.close();
    rep.after.sourcePath = rep.outputPath;
    return rep;
}

std::string stlMetricsToJson(const StlMetrics& m) {
    std::ostringstream oss;
    oss << "{\"ok\":" << (m.ok ? "true" : "false")
        << ",\"error\":\"" << jsonEscape(m.error) << "\""
        << ",\"sourcePath\":\"" << jsonEscape(m.sourcePath) << "\""
        << ",\"sha256\":\"" << jsonEscape(m.sha256) << "\""
        << ",\"format\":\"" << jsonEscape(m.format) << "\""
        << ",\"headerText\":\"" << jsonEscape(m.headerText) << "\""
        << ",\"triangleCount\":" << m.triangleCount
        << ",\"uniqueVertexCount\":" << m.uniqueVertexCount
        << ",\"uniqueEdgeCount\":" << m.uniqueEdgeCount
        << ",\"degenerateFaceCount\":" << m.degenerateFaceCount
        << ",\"duplicateFaceCount\":" << m.duplicateFaceCount
        << ",\"boundaryEdgeCount\":" << m.boundaryEdgeCount
        << ",\"nonManifoldEdgeCount\":" << m.nonManifoldEdgeCount
        << ",\"inconsistentEdgeCount\":" << m.inconsistentEdgeCount
        << ",\"nonManifoldLoopCount\":" << m.nonManifoldLoopCount
        << ",\"isWatertightManifold\":" << (m.isWatertightManifold ? "true" : "false")
        << ",\"isClosedManifold\":" << (m.isClosedManifold ? "true" : "false")
        << ",\"bboxMinMm\":[" << std::setprecision(6) << m.bboxMinMm[0] << ',' << m.bboxMinMm[1] << ',' << m.bboxMinMm[2] << ']'
        << ",\"bboxMaxMm\":[" << m.bboxMaxMm[0] << ',' << m.bboxMaxMm[1] << ',' << m.bboxMaxMm[2] << ']'
        << ",\"sizeMm\":[" << m.sizeMm[0] << ',' << m.sizeMm[1] << ',' << m.sizeMm[2] << ']'
        << ",\"surfaceAreaMm2\":" << m.surfaceAreaMm2
        << ",\"volumeMm3\":" << m.volumeMm3 << '}';
    return oss.str();
}

std::string stlRepairReportToJson(const StlRepairReport& r) {
    std::ostringstream oss;
    oss << "{\"ok\":" << (r.ok ? "true" : "false")
        << ",\"error\":\"" << jsonEscape(r.error) << "\""
        << ",\"inputPath\":\"" << jsonEscape(r.inputPath) << "\""
        << ",\"outputPath\":\"" << jsonEscape(r.outputPath) << "\""
        << ",\"removedDegenerates\":" << r.removedDegenerates
        << ",\"removedDuplicates\":" << r.removedDuplicates
        << ",\"splitVertices\":" << r.splitVertices
        << ",\"holesFilled\":" << r.holesFilled
        << ",\"addedTriangles\":" << r.addedTriangles
        << ",\"before\":" << stlMetricsToJson(r.before)
        << ",\"after\":" << stlMetricsToJson(r.after) << '}';
    return oss.str();
}

} // namespace lab::importers
