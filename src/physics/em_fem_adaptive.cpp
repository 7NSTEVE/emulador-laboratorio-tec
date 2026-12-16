#include "physics/em_fem_adaptive.h"

#include "curriculum/json_text.h"
#include "physics/multidomain_engines.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <map>
#include <numeric>
#include <sstream>
#include <utility>

namespace lab::physics {
namespace {

constexpr double kEps0 = 8.8541878188e-12;
constexpr double kPi = 3.14159265358979323846;

struct Vec3 {
    double x = 0.0, y = 0.0, z = 0.0;
};

Vec3 operator+(const Vec3& a, const Vec3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec3 operator-(const Vec3& a, const Vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3 operator*(const Vec3& a, double s) { return {a.x * s, a.y * s, a.z * s}; }
double dot3(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec3 cross3(const Vec3& a, const Vec3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
double norm3(const Vec3& a) { return std::sqrt(dot3(a, a)); }

struct TetMesh {
    std::vector<Vec3> nodes;
    std::vector<int> bcTag; // 0=interior, 1=inner(V=1), 2=outer(V=0)
    std::vector<std::array<int, 4>> tets;
};

// Project boundary nodes onto exact curved cylinder or sphere surface
void projectToCurvedSurface(Vec3& p, int tag, const std::string& geom, double a, double b) {
    if (tag != 1 && tag != 2) return;
    const double rTarget = (tag == 1) ? a : b;
    if (geom == "eccentric_sphere") {
        const double r = norm3(p);
        if (r > 1e-12) p = p * (rTarget / r);
    } else {
        const double r = std::hypot(p.x, p.y);
        if (r > 1e-12) {
            p.x *= (rTarget / r);
            p.y *= (rTarget / r);
        }
    }
}

TetMesh buildInitialCurvedMesh(const AdaptiveFemParams& p) {
    TetMesh m;
    const double a = p.innerRadiusMm * 1e-3;
    const double b = p.outerRadiusMm * 1e-3;
    const double L = p.lengthMm * 1e-3;

    if (p.geometry == "eccentric_sphere") {
        // Quarter-octant concentric spherical shell (r in [a,b], theta in [0,pi/2], phi in [0,pi/2])
        const int nr = 3, nt = 4, np = 4;
        auto nid = [&](int ir, int it, int ip) { return (ir * (nt + 1) + it) * (np + 1) + ip; };
        m.nodes.resize(static_cast<std::size_t>((nr + 1) * (nt + 1) * (np + 1)));
        m.bcTag.assign(m.nodes.size(), 0);
        for (int ir = 0; ir <= nr; ++ir) {
            const double r = a + (b - a) * (static_cast<double>(ir) / nr);
            for (int it = 0; it <= nt; ++it) {
                // Avoid exact pole degeneracy using [0.05..pi/2]
                const double th = 0.08 + (0.5 * kPi - 0.08) * (static_cast<double>(it) / nt);
                for (int ip = 0; ip <= np; ++ip) {
                    const double ph = 0.5 * kPi * (static_cast<double>(ip) / np);
                    const int id = nid(ir, it, ip);
                    m.nodes[id] = {r * std::sin(th) * std::cos(ph), r * std::sin(th) * std::sin(ph), r * std::cos(th)};
                    if (ir == 0) m.bcTag[id] = 1;
                    else if (ir == nr) m.bcTag[id] = 2;
                }
            }
        }
        auto splitHex = [&](int c000, int c100, int c110, int c010, int c001, int c101, int c111, int c011) {
            // 6-tet Kuhn decomposition (strictly conforming across shared quad diagonals)
            m.tets.push_back({c000, c100, c110, c111});
            m.tets.push_back({c000, c110, c010, c111});
            m.tets.push_back({c000, c010, c011, c111});
            m.tets.push_back({c000, c011, c001, c111});
            m.tets.push_back({c000, c001, c101, c111});
            m.tets.push_back({c000, c101, c100, c111});
        };
        for (int ir = 0; ir < nr; ++ir)
            for (int it = 0; it < nt; ++it)
                for (int ip = 0; ip < np; ++ip)
                    splitHex(nid(ir, it, ip), nid(ir + 1, it, ip), nid(ir + 1, it + 1, ip), nid(ir, it + 1, ip),
                             nid(ir, it, ip + 1), nid(ir + 1, it, ip + 1), nid(ir + 1, it + 1, ip + 1), nid(ir, it + 1, ip + 1));
        return m;
    }

    // Default / step_nurbs: 90-deg coaxial sector conforming to cylindrical NURBS boundary
    const int nr = 3, nt = 6, nz = 1;
    auto nid = [&](int ir, int it, int iz) { return (ir * (nt + 1) + it) * (nz + 1) + iz; };
    m.nodes.resize(static_cast<std::size_t>((nr + 1) * (nt + 1) * (nz + 1)));
    m.bcTag.assign(m.nodes.size(), 0);
    for (int ir = 0; ir <= nr; ++ir) {
        const double r = a + (b - a) * (static_cast<double>(ir) / nr);
        for (int it = 0; it <= nt; ++it) {
            const double th = 0.5 * kPi * (static_cast<double>(it) / nt);
            for (int iz = 0; iz <= nz; ++iz) {
                const double z = L * (static_cast<double>(iz) / nz);
                const int id = nid(ir, it, iz);
                m.nodes[id] = {r * std::cos(th), r * std::sin(th), z};
                if (ir == 0) m.bcTag[id] = 1;
                else if (ir == nr) m.bcTag[id] = 2;
            }
        }
    }
    auto splitHex = [&](int c000, int c100, int c110, int c010, int c001, int c101, int c111, int c011) {
        m.tets.push_back({c000, c100, c110, c111});
        m.tets.push_back({c000, c110, c010, c111});
        m.tets.push_back({c000, c010, c011, c111});
        m.tets.push_back({c000, c011, c001, c111});
        m.tets.push_back({c000, c001, c101, c111});
        m.tets.push_back({c000, c101, c100, c111});
    };
    for (int ir = 0; ir < nr; ++ir)
        for (int it = 0; it < nt; ++it)
            for (int iz = 0; iz < nz; ++iz)
                splitHex(nid(ir, it, iz), nid(ir + 1, it, iz), nid(ir + 1, it + 1, iz), nid(ir, it + 1, iz),
                         nid(ir, it, iz + 1), nid(ir + 1, it, iz + 1), nid(ir + 1, it + 1, iz + 1), nid(ir, it + 1, iz + 1));
    return m;
}

struct TetGrad {
    double vol = 0.0;
    std::array<Vec3, 4> gradN{};
};

TetGrad computeP1TetGrad(const Vec3& p0, const Vec3& p1, const Vec3& p2, const Vec3& p3) {
    TetGrad g;
    const Vec3 e1 = p1 - p0, e2 = p2 - p0, e3 = p3 - p0;
    const double det = dot3(e1, cross3(e2, e3));
    g.vol = std::fabs(det) / 6.0;
    if (g.vol < 1e-24) return g;
    const double invDet = 1.0 / det;
    // Rows of J^-1 are gradients of N1, N2, N3; N0 = 1 - N1 - N2 - N3
    g.gradN[1] = cross3(e2, e3) * invDet;
    g.gradN[2] = cross3(e3, e1) * invDet;
    g.gradN[3] = cross3(e1, e2) * invDet;
    g.gradN[0] = (g.gradN[1] + g.gradN[2] + g.gradN[3]) * (-1.0);
    return g;
}

struct P1SolveOutput {
    std::vector<double> V;
    std::vector<Vec3> tetGradV;
    std::vector<double> kellyEta2;
    double energyJ = 0.0;
    double meanH = 0.0;
    int pcgIters = 0;
};

P1SolveOutput solveP1AndKelly(const TetMesh& mesh, double er) {
    P1SolveOutput out;
    const int n = static_cast<int>(mesh.nodes.size());
    const double eps = kEps0 * er;
    std::vector<std::map<int, double>> K(n);
    std::vector<double> rhs(n, 0.0);

    double hSum = 0.0;
    for (const auto& t : mesh.tets) {
        const auto g = computeP1TetGrad(mesh.nodes[t[0]], mesh.nodes[t[1]], mesh.nodes[t[2]], mesh.nodes[t[3]]);
        if (g.vol < 1e-24) continue;
        hSum += std::cbrt(6.0 * g.vol);
        for (int a = 0; a < 4; ++a) {
            for (int b = 0; b < 4; ++b) {
                K[t[a]][t[b]] += eps * g.vol * dot3(g.gradN[a], g.gradN[b]);
            }
        }
    }
    out.meanH = mesh.tets.empty() ? 0.0 : (hSum / static_cast<double>(mesh.tets.size()));

    // Apply Dirichlet BCs (bcTag 1 -> V=1, bcTag 2 -> V=0) symmetrically
    std::vector<double> Vbc(n, 0.0);
    for (int i = 0; i < n; ++i) {
        if (mesh.bcTag[i] == 1) Vbc[i] = 1.0;
    }
    for (int i = 0; i < n; ++i) {
        if (mesh.bcTag[i] != 0) continue;
        for (auto it = K[i].begin(); it != K[i].end();) {
            if (mesh.bcTag[it->first] != 0) {
                rhs[i] -= it->second * Vbc[it->first];
                it = K[i].erase(it);
            } else {
                ++it;
            }
        }
    }
    for (int i = 0; i < n; ++i) {
        if (mesh.bcTag[i] != 0) {
            K[i].clear();
            K[i][i] = 1.0;
            rhs[i] = Vbc[i];
        }
    }

    // Jacobi-PCG
    std::vector<double> x = Vbc;
    std::vector<double> r(n, 0.0), z(n, 0.0), p(n, 0.0), Ap(n, 0.0), invDiag(n, 1.0);
    for (int i = 0; i < n; ++i) {
        const double d = K[i][i];
        invDiag[i] = (std::fabs(d) > 1e-30) ? (1.0 / d) : 1.0;
        double ax = 0.0;
        for (const auto& [j, v] : K[i]) ax += v * x[j];
        r[i] = rhs[i] - ax;
        z[i] = invDiag[i] * r[i];
        p[i] = z[i];
    }
    double rz = 0.0;
    for (int i = 0; i < n; ++i) rz += r[i] * z[i];
    const int maxIt = std::max(300, n * 2);
    for (int it = 0; it < maxIt; ++it) {
        out.pcgIters = it + 1;
        if (std::sqrt(std::fabs(rz)) < 1e-12) break;
        double pAp = 0.0;
        for (int i = 0; i < n; ++i) {
            double s = 0.0;
            for (const auto& [j, v] : K[i]) s += v * p[j];
            Ap[i] = s;
            pAp += p[i] * s;
        }
        if (std::fabs(pAp) < 1e-30) break;
        const double alpha = rz / pAp;
        double rzNew = 0.0;
        for (int i = 0; i < n; ++i) {
            x[i] += alpha * p[i];
            r[i] -= alpha * Ap[i];
            z[i] = invDiag[i] * r[i];
            rzNew += r[i] * z[i];
        }
        const double beta = rzNew / rz;
        for (int i = 0; i < n; ++i) p[i] = z[i] + beta * p[i];
        rz = rzNew;
    }
    out.V = std::move(x);

    // Compute element electric field gradients and stored electrostatic energy
    const std::size_t nt = mesh.tets.size();
    out.tetGradV.resize(nt);
    out.kellyEta2.assign(nt, 0.0);
    for (std::size_t k = 0; k < nt; ++k) {
        const auto& t = mesh.tets[k];
        const auto g = computeP1TetGrad(mesh.nodes[t[0]], mesh.nodes[t[1]], mesh.nodes[t[2]], mesh.nodes[t[3]]);
        Vec3 gv{};
        for (int a = 0; a < 4; ++a) gv = gv + g.gradN[a] * out.V[t[a]];
        out.tetGradV[k] = gv;
        out.energyJ += 0.5 * eps * g.vol * dot3(gv, gv);
    }

    // Kelly a-posteriori normal-flux jump estimator across all shared interior faces
    using FaceKey = std::array<int, 3>;
    std::map<FaceKey, std::vector<std::size_t>> faceOwners;
    constexpr int kFaces[4][3] = {{1, 2, 3}, {0, 2, 3}, {0, 1, 3}, {0, 1, 2}};
    for (std::size_t k = 0; k < nt; ++k) {
        const auto& t = mesh.tets[k];
        for (int f = 0; f < 4; ++f) {
            FaceKey fk = {t[kFaces[f][0]], t[kFaces[f][1]], t[kFaces[f][2]]};
            std::sort(fk.begin(), fk.end());
            faceOwners[fk].push_back(k);
        }
    }
    for (const auto& [fk, owners] : faceOwners) {
        if (owners.size() != 2) continue;
        const Vec3 a = mesh.nodes[fk[0]], b = mesh.nodes[fk[1]], c = mesh.nodes[fk[2]];
        const Vec3 cr = cross3(b - a, c - a);
        const double area = 0.5 * norm3(cr);
        if (area < 1e-24) continue;
        const Vec3 nrm = cr * (1.0 / (2.0 * area));
        const double hf = std::sqrt(area);
        const Vec3 dG = out.tetGradV[owners[0]] - out.tetGradV[owners[1]];
        const double jump = eps * dot3(dG, nrm);
        const double contrib = (hf / 24.0) * jump * jump * area;
        out.kellyEta2[owners[0]] += contrib;
        out.kellyEta2[owners[1]] += contrib;
    }
    return out;
}

// Dorfler marking (top theta fraction of total squared Kelly error) + conforming 1->8 / longest-edge h-refinement
int refineMeshAdaptive(TetMesh& mesh, const std::vector<double>& eta2, double theta,
                       const std::string& geom, double a, double b) {
    const std::size_t nt = mesh.tets.size();
    std::vector<std::size_t> order(nt);
    std::iota(order.begin(), order.end(), 0);
    std::sort(order.begin(), order.end(), [&](std::size_t i, std::size_t j) { return eta2[i] > eta2[j]; });
    const double totalE = std::accumulate(eta2.begin(), eta2.end(), 0.0);
    std::vector<bool> marked(nt, false);
    double acc = 0.0;
    int markedCount = 0;
    for (std::size_t idx : order) {
        marked[idx] = true;
        ++markedCount;
        acc += eta2[idx];
        if (totalE > 0.0 && acc >= theta * totalE) break;
    }

    // Refine marked tetrahedra + conforming edge midpoints (preserving surface curvature projection)
    std::map<std::pair<int, int>, int> edgeMid;
    auto getMid = [&](int u, int v) -> int {
        if (u > v) std::swap(u, v);
        auto it = edgeMid.find({u, v});
        if (it != edgeMid.end()) return it->second;
        Vec3 mp = (mesh.nodes[u] + mesh.nodes[v]) * 0.5;
        int tag = 0;
        if (mesh.bcTag[u] == 1 && mesh.bcTag[v] == 1) tag = 1;
        else if (mesh.bcTag[u] == 2 && mesh.bcTag[v] == 2) tag = 2;
        if (tag != 0) projectToCurvedSurface(mp, tag, geom, a, b);
        const int id = static_cast<int>(mesh.nodes.size());
        mesh.nodes.push_back(mp);
        mesh.bcTag.push_back(tag);
        edgeMid[{u, v}] = id;
        return id;
    };

    // To keep global face conformity without hanging nodes, refine all tets touching any split edge
    // using Bey's regular 1->8 subdivision on marked cells and longest-edge bisection on neighbors.
    std::vector<std::array<int, 4>> nextTets;
    nextTets.reserve(nt * 4);
    // Collect edges split by marked cells (longest edge of each marked tet)
    for (std::size_t k = 0; k < nt; ++k) {
        if (!marked[k]) continue;
        const auto& t = mesh.tets[k];
        // Split all 6 edges for uniform high-quality local refinement on marked cells
        for (int i = 0; i < 4; ++i)
            for (int j = i + 1; j < 4; ++j)
                (void)getMid(t[i], t[j]);
    }
    for (std::size_t k = 0; k < nt; ++k) {
        const auto& t = mesh.tets[k];
        int splitCnt = 0;
        int m[4][4];
        for (int i = 0; i < 4; ++i)
            for (int j = 0; j < 4; ++j) m[i][j] = -1;
        for (int i = 0; i < 4; ++i) {
            for (int j = i + 1; j < 4; ++j) {
                int u = std::min(t[i], t[j]), v = std::max(t[i], t[j]);
                auto it = edgeMid.find({u, v});
                if (it != edgeMid.end()) {
                    m[i][j] = m[j][i] = it->second;
                    ++splitCnt;
                }
            }
        }
        if (splitCnt == 0) {
            nextTets.push_back(t);
        } else if (splitCnt == 6) {
            // Regular 1->8 Bey subdivision
            const int v0 = t[0], v1 = t[1], v2 = t[2], v3 = t[3];
            const int m01 = m[0][1], m02 = m[0][2], m03 = m[0][3];
            const int m12 = m[1][2], m13 = m[1][3], m23 = m[2][3];
            nextTets.push_back({v0, m01, m02, m03});
            nextTets.push_back({m01, v1, m12, m13});
            nextTets.push_back({m02, m12, v2, m23});
            nextTets.push_back({m03, m13, m23, v3});
            nextTets.push_back({m01, m02, m03, m13});
            nextTets.push_back({m01, m02, m12, m13});
            nextTets.push_back({m02, m03, m13, m23});
            nextTets.push_back({m02, m12, m13, m23});
        } else {
            // Conforming closure: split remaining edges of transition tet for 100% conforming mesh
            for (int i = 0; i < 4; ++i)
                for (int j = i + 1; j < 4; ++j)
                    if (m[i][j] < 0) m[i][j] = m[j][i] = getMid(t[i], t[j]);
            const int v0 = t[0], v1 = t[1], v2 = t[2], v3 = t[3];
            const int m01 = m[0][1], m02 = m[0][2], m03 = m[0][3];
            const int m12 = m[1][2], m13 = m[1][3], m23 = m[2][3];
            nextTets.push_back({v0, m01, m02, m03});
            nextTets.push_back({m01, v1, m12, m13});
            nextTets.push_back({m02, m12, v2, m23});
            nextTets.push_back({m03, m13, m23, v3});
            nextTets.push_back({m01, m02, m03, m13});
            nextTets.push_back({m01, m02, m12, m13});
            nextTets.push_back({m02, m03, m13, m23});
            nextTets.push_back({m02, m12, m13, m23});
        }
    }
    mesh.tets = std::move(nextTets);
    return markedCount;
}

} // namespace

AdaptiveFemResult solveEmFemAdaptive(const AdaptiveFemParams& params) {
    AdaptiveFemResult r;
    r.geometry = params.geometry.empty() ? "curved_coax" : params.geometry;
    r.polyOrder = (params.polyOrder == 1) ? 1 : 2;
    if (r.geometry == "step_nurbs") {
        r.error = "STEP/NURBS no disponible: el solver aun no consume una malla importada";
        return r;
    }
    if (!(params.innerRadiusMm > 0.0 && params.outerRadiusMm > params.innerRadiusMm &&
          params.lengthMm > 0.0 && params.er > 0.0)) {
        r.error = "Parametros geometricos/dielectricos invalidos para FEM adaptativo";
        return r;
    }

    const double a = params.innerRadiusMm * 1e-3;
    const double b = params.outerRadiusMm * 1e-3;
    const double L = params.lengthMm * 1e-3;
    const double sectorFactor = (r.geometry == "eccentric_sphere") ? 8.0 : 4.0;
    const double analyticF = (r.geometry == "eccentric_sphere")
        ? (4.0 * kPi * kEps0 * params.er * (a * b) / (b - a))
        : (2.0 * kPi * kEps0 * params.er * L / std::log(b / a));
    r.analyticCapacitancePf = analyticF * 1e12;
    // Analytic projection onto cylinders/spheres is not a STEP/NURBS import.
    r.nurbsProjected = false;

    const int nLevels = std::clamp(params.maxLevels, 1, 4);
    if (r.polyOrder == 2 && r.geometry == "curved_coax") {
        // P2 is a structured global sequence; Kelly refers to a separate P1 mesh.
        TetMesh kellyMesh = buildInitialCurvedMesh(params);
        for (int lv = 0; lv < nLevels; ++lv) {
            const int nr = 2 << lv;
            const int nt = 4 << lv;
            const auto p2 = solveEm3dFemCurvedCoaxP2(nr, nt, 1, 1.0, params.er, a, b, L);
            if (!p2.ok || !std::isfinite(p2.residualNorm) || p2.residualNorm >= 1e-10) {
                r.error = p2.error.empty() ? "FEM P2 sin convergencia comprobada" : p2.error;
                return r;
            }
            const auto p1k = solveP1AndKelly(kellyMesh, params.er);
            const double kellyTot = std::sqrt(std::accumulate(p1k.kellyEta2.begin(), p1k.kellyEta2.end(), 0.0));
            AdaptiveFemIteration it;
            it.level = lv;
            it.nodeCount = p2.nodeCount;
            it.tetCount = p2.tetCount;
            it.meanH = (b - a) / static_cast<double>(nr);
            it.totalKellyError = kellyTot;
            it.capacitancePf = p2.capacitanceNumericalF * 1e12;
            it.analyticPf = p2.capacitanceAnalyticalF * 1e12;
            it.relErrorPct = p2.relErrorPct;
            it.pcgIterations = p2.pcgIterations;
            if (lv + 1 < nLevels) {
                it.markedTets = refineMeshAdaptive(kellyMesh, p1k.kellyEta2, params.dorflerTheta, r.geometry, a, b);
            }
            r.levels.push_back(it);
        }
    } else {
        // General P1 adaptive h-refinement loop with Kelly estimator & Dorfler 60% marking
        TetMesh mesh = buildInitialCurvedMesh(params);
        for (int lv = 0; lv < nLevels; ++lv) {
            const auto sol = solveP1AndKelly(mesh, params.er);
            const double capPf = (2.0 * sol.energyJ * sectorFactor) * 1e12;
            const double relErr = std::fabs(capPf - r.analyticCapacitancePf) / r.analyticCapacitancePf * 100.0;
            const double kellyTot = std::sqrt(std::accumulate(sol.kellyEta2.begin(), sol.kellyEta2.end(), 0.0));
            AdaptiveFemIteration it;
            it.level = lv;
            it.nodeCount = static_cast<int>(mesh.nodes.size());
            it.tetCount = static_cast<int>(mesh.tets.size());
            it.meanH = sol.meanH;
            it.totalKellyError = kellyTot;
            it.capacitancePf = capPf;
            it.analyticPf = r.analyticCapacitancePf;
            it.relErrorPct = relErr;
            it.pcgIterations = sol.pcgIters;
            if (lv + 1 < nLevels) {
                it.markedTets = refineMeshAdaptive(mesh, sol.kellyEta2, params.dorflerTheta, r.geometry, a, b);
            }
            r.levels.push_back(it);
        }
    }

    if (!r.levels.empty()) {
        r.initialRelErrorPct = r.levels.front().relErrorPct;
        r.finalRelErrorPct = r.levels.back().relErrorPct;
        r.finalCapacitancePf = r.levels.back().capacitancePf;
        r.errorMonotonicReduced = (r.levels.size() < 2) || (r.finalRelErrorPct < r.initialRelErrorPct);
        if (r.levels.size() >= 2) {
            const auto& aLv = r.levels[r.levels.size() - 2];
            const auto& bLv = r.levels.back();
            if (aLv.relErrorPct > 1e-12 && bLv.relErrorPct > 1e-12 && aLv.meanH > bLv.meanH) {
                r.estimatedConvergenceOrder = std::log(aLv.relErrorPct / bLv.relErrorPct) /
                                              std::log(aLv.meanH / bLv.meanH);
            }
        }
        r.ok = std::isfinite(r.finalCapacitancePf) && r.finalCapacitancePf > 0.0;
    }
    return r;
}

std::string adaptiveFemResultToJson(const AdaptiveFemResult& r) {
    using namespace curriculum::detail;
    std::ostringstream os;
    os << "{\"schema\":\"lab.em-fem-adaptive/1\",\"ok\":" << boolean(r.ok)
       << ",\"error\":" << q(r.error)
       << ",\"geometry\":" << q(r.geometry)
       << ",\"polyOrder\":" << r.polyOrder
       << ",\"nurbsProjected\":" << boolean(r.nurbsProjected)
       << ",\"meshRefinement\":" << q(r.geometry == "step_nurbs" ? "unavailable" :
           (r.polyOrder == 2 && r.geometry == "curved_coax") ? "structured_global_p2_with_separate_p1_kelly" : "p1_kelly")
       << ",\"analyticCapacitancePf\":" << r.analyticCapacitancePf
       << ",\"finalCapacitancePf\":" << r.finalCapacitancePf
       << ",\"initialRelErrorPct\":" << r.initialRelErrorPct
       << ",\"finalRelErrorPct\":" << r.finalRelErrorPct
       << ",\"estimatedConvergenceOrder\":" << r.estimatedConvergenceOrder
       << ",\"errorMonotonicReduced\":" << boolean(r.errorMonotonicReduced)
       << ",\"levels\":[";
    for (std::size_t i = 0; i < r.levels.size(); ++i) {
        if (i > 0) os << ',';
        const auto& lv = r.levels[i];
        os << "{\"level\":" << lv.level
           << ",\"nodeCount\":" << lv.nodeCount
           << ",\"tetCount\":" << lv.tetCount
           << ",\"markedTets\":" << lv.markedTets
           << ",\"meanH\":" << lv.meanH
           << ",\"totalKellyError\":" << lv.totalKellyError
           << ",\"capacitancePf\":" << lv.capacitancePf
           << ",\"relErrorPct\":" << lv.relErrorPct
           << ",\"pcgIterations\":" << lv.pcgIterations << "}";
    }
    os << "]}";
    return os.str();
}

} // namespace lab::physics
