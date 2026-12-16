#include "importers/cad_brep_step.h"
#include "curriculum/json_text.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <iomanip>
#include <limits>
#include <locale>
#include <sstream>

namespace lab::importers {

namespace {

struct BoxSolid {
    std::string name;
    double x0, y0, z0;
    double x1, y1, z1;
    double volume() const { return std::max(0.0, x1 - x0) * std::max(0.0, y1 - y0) * std::max(0.0, z1 - z0); }
};

double materialDensityKgM3(const std::string& mat) {
    if (mat == "Aluminum_6061" || mat == "Al6061" || mat == "Aluminum") return 2700.0;
    if (mat == "Copper" || mat == "Cu") return 8960.0;
    if (mat == "PLA") return 1240.0;
    if (mat == "FR4") return 1850.0;
    if (mat == "Steel_304" || mat == "Steel") return 8000.0;
    return mat == "ABS" ? 1040.0 : 0.0;
}

double materialThermalConductivityWmK(const std::string& mat) {
    if (mat == "Copper" || mat == "Cu") return 398.0;
    if (mat == "Aluminum_6061" || mat == "Al6061" || mat == "Aluminum") return 167.0;
    if (mat == "Steel_304" || mat == "Steel") return 16.2;
    if (mat == "FR4") return 0.30;
    return 0.20; // ABS / PLA
}

// Extract the union boundary on the exact box planes. Exporting every box
// separately leaves coincident walls and T-junctions at every fin/standoff.
// A common grid makes neighbours share vertices without rounding tolerances.
std::vector<std::uint8_t> buildBinaryStl(const std::vector<BoxSolid>& boxes, const std::string& headerLabel) {
    using Point = std::array<float, 3>;
    std::vector<float> xs, ys, zs;
    for (const auto& b : boxes) {
        xs.insert(xs.end(), {static_cast<float>(b.x0), static_cast<float>(b.x1)});
        ys.insert(ys.end(), {static_cast<float>(b.y0), static_cast<float>(b.y1)});
        zs.insert(zs.end(), {static_cast<float>(b.z0), static_cast<float>(b.z1)});
    }
    for (auto* axis : {&xs, &ys, &zs}) {
        std::sort(axis->begin(), axis->end());
        axis->erase(std::unique(axis->begin(), axis->end()), axis->end());
    }
    const int nx = static_cast<int>(xs.size()) - 1, ny = static_cast<int>(ys.size()) - 1;
    const int nz = static_cast<int>(zs.size()) - 1;
    std::vector<bool> solid(static_cast<std::size_t>(nx * ny * nz));
    const auto index = [=](int x, int y, int z) { return static_cast<std::size_t>((z * ny + y) * nx + x); };
    const auto filled = [&](int x, int y, int z) -> bool {
        return x >= 0 && x < nx && y >= 0 && y < ny && z >= 0 && z < nz && solid[index(x,y,z)];
    };
    for (int k = 0; k < nz; ++k) for (int j = 0; j < ny; ++j) for (int i = 0; i < nx; ++i) {
        const double x = (static_cast<double>(xs[i]) + xs[i+1]) / 2.0;
        const double y = (static_cast<double>(ys[j]) + ys[j+1]) / 2.0;
        const double z = (static_cast<double>(zs[k]) + zs[k+1]) / 2.0;
        solid[index(i,j,k)] = std::any_of(boxes.begin(), boxes.end(), [&](const BoxSolid& b) {
            return x > b.x0 && x < b.x1 && y > b.y0 && y < b.y1 && z > b.z0 && z < b.z1;
        });
    }

    std::vector<std::uint8_t> out(84u, 0);
    std::memcpy(out.data(), headerLabel.data(), std::min<std::size_t>(79, headerLabel.size()));
    const auto triangle = [&](Point normal, Point a, Point b, Point c) {
        std::size_t off = out.size();
        out.resize(off + 50u, 0);
        for (const auto& v : {normal, a, b, c}) {
            std::memcpy(out.data() + off, v.data(), 12);
            off += 12;
        }
    };
    const auto quad = [&](Point n, Point a, Point b, Point c, Point d) {
        triangle(n, a, b, c);
        triangle(n, a, c, d);
    };

    for (int k = 0; k < nz; ++k) for (int j = 0; j < ny; ++j) for (int i = 0; i < nx; ++i) {
        if (!filled(i,j,k)) continue;
        const float x0 = xs[i], x1 = xs[i+1], y0 = ys[j], y1 = ys[j+1], z0 = zs[k], z1 = zs[k+1];
        const Point v000{x0, y0, z0}, v100{x1, y0, z0}, v110{x1, y1, z0}, v010{x0, y1, z0};
        const Point v001{x0, y0, z1}, v101{x1, y0, z1}, v111{x1, y1, z1}, v011{x0, y1, z1};
        if (!filled(i,j,k-1)) quad({0, 0,-1}, v000,v010,v110,v100);
        if (!filled(i,j,k+1)) quad({0, 0, 1}, v001,v101,v111,v011);
        if (!filled(i,j-1,k)) quad({0,-1, 0}, v000,v100,v101,v001);
        if (!filled(i,j+1,k)) quad({0, 1, 0}, v010,v011,v111,v110);
        if (!filled(i-1,j,k)) quad({-1,0, 0}, v000,v001,v011,v010);
        if (!filled(i+1,j,k)) quad({ 1,0, 0}, v100,v110,v111,v101);
    }
    const auto count = static_cast<std::uint32_t>((out.size()-84u)/50u);
    std::memcpy(out.data()+80, &count, 4);
    return out;
}

// Emit genuine ISO 10303-21 STEP AP214 B-Rep for a collection of manifold box solids
std::string buildStepAp214(const std::vector<BoxSolid>& boxes, const std::string& modelName) {
    std::ostringstream os;
    os.imbue(std::locale::classic());
    os << std::fixed << std::setprecision(9);
    os << "ISO-10303-21;\n"
       << "HEADER;\n"
       << "FILE_DESCRIPTION(('EL-2110 Native Parametric B-Rep CAD Model'),'2;1');\n"
       << "FILE_NAME('" << modelName << ".step','2026-12-13T12:00:00',('Electronics Lab Emulator'),('Electronics Lab'),'Native B-Rep Kernel 1.0','Native B-Rep Kernel','');\n"
       << "FILE_SCHEMA(('AUTOMOTIVE_DESIGN { 1 0 10303 214 1 1 1 1 }'));\n"
       << "ENDSEC;\n"
       << "DATA;\n";

    int id = 1;
    auto nextId = [&]() { return id++; };

    const int ctxApp = nextId();
    os << "#" << ctxApp << "=APPLICATION_CONTEXT('automotive design');\n";
    const int productCtx = nextId(), product = nextId(), version = nextId(), designCtx = nextId();
    const int definition = nextId(), productShape = nextId();
    os << "#" << productCtx << "=PRODUCT_CONTEXT('',#" << ctxApp << ",'mechanical');\n"
       << "#" << product << "=PRODUCT('" << modelName << "','" << modelName << "','',(#" << productCtx << "));\n"
       << "#" << version << "=PRODUCT_DEFINITION_FORMATION('1','',#" << product << ");\n"
       << "#" << designCtx << "=PRODUCT_DEFINITION_CONTEXT('part definition',#" << ctxApp << ",'design');\n"
       << "#" << definition << "=PRODUCT_DEFINITION('design','',#" << version << ",#" << designCtx << ");\n"
       << "#" << productShape << "=PRODUCT_DEFINITION_SHAPE('','',#" << definition << ");\n";
    const int angleUnit = nextId(), solidAngleUnit = nextId();
    os << "#" << angleUnit << "=(NAMED_UNIT(*)PLANE_ANGLE_UNIT()SI_UNIT($,.RADIAN.));\n"
       << "#" << solidAngleUnit << "=(NAMED_UNIT(*)SI_UNIT($,.STERADIAN.)SOLID_ANGLE_UNIT());\n";
    const int geomCtx = nextId();
    os << "#" << geomCtx << "=(LENGTH_UNIT()NAMED_UNIT(*)SI_UNIT(.MILLI.,.METRE.));\n";
    const int repCtx = nextId();
    os << "#" << repCtx << "=(GEOMETRIC_REPRESENTATION_CONTEXT(3)GLOBAL_UNIT_ASSIGNED_CONTEXT((#" << geomCtx << ",#" << angleUnit << ",#" << solidAngleUnit << "))REPRESENTATION_CONTEXT('Context3D','3D'));\n";

    std::vector<int> solidIds;
    for (const auto& bx : boxes) {
        // 8 vertices of the rectangular B-Rep solid
        const double coords[8][3] = {
            {bx.x0, bx.y0, bx.z0}, {bx.x1, bx.y0, bx.z0}, {bx.x1, bx.y1, bx.z0}, {bx.x0, bx.y1, bx.z0},
            {bx.x0, bx.y0, bx.z1}, {bx.x1, bx.y0, bx.z1}, {bx.x1, bx.y1, bx.z1}, {bx.x0, bx.y1, bx.z1}
        };
        int ptId[8]{}, vpId[8]{};
        for (int i = 0; i < 8; ++i) {
            ptId[i] = nextId();
            os << "#" << ptId[i] << "=CARTESIAN_POINT('',(" << coords[i][0] << "," << coords[i][1] << "," << coords[i][2] << "));\n";
            vpId[i] = nextId();
            os << "#" << vpId[i] << "=VERTEX_POINT('',#" << ptId[i] << ");\n";
        }

        // 12 manifold edges (V=8, E=12, F=6 => Euler V - E + F = 2)
        constexpr int edgeVerts[12][2] = {
            {0, 1}, {1, 2}, {2, 3}, {3, 0}, // bottom loop: 0..3
            {4, 5}, {5, 6}, {6, 7}, {7, 4}, // top loop:    4..7
            {0, 4}, {1, 5}, {2, 6}, {3, 7}  // verticals:   8..11
        };
        int ecId[12]{};
        for (int e = 0; e < 12; ++e) {
            const int a = edgeVerts[e][0], b = edgeVerts[e][1];
            const double dx = coords[b][0] - coords[a][0];
            const double dy = coords[b][1] - coords[a][1];
            const double dz = coords[b][2] - coords[a][2];
            const double len = std::max(1e-9, std::sqrt(dx * dx + dy * dy + dz * dz));
            const int dirId = nextId();
            os << "#" << dirId << "=DIRECTION('',(" << dx / len << "," << dy / len << "," << dz / len << "));\n";
            const int vecId = nextId();
            os << "#" << vecId << "=VECTOR('',#" << dirId << "," << len << ");\n";
            const int lineId = nextId();
            os << "#" << lineId << "=LINE('',#" << ptId[a] << ",#" << vecId << ");\n";
            ecId[e] = nextId();
            os << "#" << ecId[e] << "=EDGE_CURVE('',#" << vpId[a] << ",#" << vpId[b] << ",#" << lineId << ",.T.);\n";
        }

        // 6 faces: each face specifies (4 oriented edges: edgeIdx, sameSense), plane origin vertex, normal, refDir
        struct FaceDef {
            int edges[4];
            bool sense[4];
            int origVert;
            double n[3];
            double r[3];
        };
        const FaceDef faces[6] = {
            {{3, 2, 1, 0}, {false, false, false, false}, 0, {0, 0, -1}, {1, 0, 0}}, // -Z
            {{4, 5, 6, 7}, {true, true, true, true},     4, {0, 0,  1}, {1, 0, 0}}, // +Z
            {{0, 9, 4, 8}, {true, true, false, false},   0, {0, -1, 0}, {1, 0, 0}}, // -Y
            {{2, 11, 6, 10},{true, true, false, false},  2, {0,  1, 0}, {-1, 0, 0}},// +Y
            {{3, 8, 7, 11},{true, true, false, false},   3, {-1, 0, 0}, {0, -1, 0}},// -X
            {{1, 10, 5, 9},{true, true, false, false},   1, { 1, 0, 0}, {0,  1, 0}} // +X
        };
        int faceIds[6]{};
        for (int f = 0; f < 6; ++f) {
            int oeIds[4]{};
            for (int k = 0; k < 4; ++k) {
                oeIds[k] = nextId();
                os << "#" << oeIds[k] << "=ORIENTED_EDGE('',*,*,#" << ecId[faces[f].edges[k]]
                   << "," << (faces[f].sense[k] ? ".T." : ".F.") << ");\n";
            }
            const int loopId = nextId();
            os << "#" << loopId << "=EDGE_LOOP('',(#" << oeIds[0] << ",#" << oeIds[1] << ",#" << oeIds[2] << ",#" << oeIds[3] << "));\n";
            const int fobId = nextId();
            os << "#" << fobId << "=FACE_OUTER_BOUND('',#" << loopId << ",.T.);\n";
            const int nDirId = nextId();
            os << "#" << nDirId << "=DIRECTION('',(" << faces[f].n[0] << "," << faces[f].n[1] << "," << faces[f].n[2] << "));\n";
            const int rDirId = nextId();
            os << "#" << rDirId << "=DIRECTION('',(" << faces[f].r[0] << "," << faces[f].r[1] << "," << faces[f].r[2] << "));\n";
            const int axId = nextId();
            os << "#" << axId << "=AXIS2_PLACEMENT_3D('',#" << ptId[faces[f].origVert] << ",#" << nDirId << ",#" << rDirId << ");\n";
            const int plId = nextId();
            os << "#" << plId << "=PLANE('',#" << axId << ");\n";
            faceIds[f] = nextId();
            os << "#" << faceIds[f] << "=ADVANCED_FACE('',(#" << fobId << "),#" << plId << ",.T.);\n";
        }
        const int shellId = nextId();
        os << "#" << shellId << "=CLOSED_SHELL('" << bx.name << "_shell',(#"
           << faceIds[0] << ",#" << faceIds[1] << ",#" << faceIds[2] << ",#"
           << faceIds[3] << ",#" << faceIds[4] << ",#" << faceIds[5] << "));\n";
        const int solidId = nextId();
        os << "#" << solidId << "=MANIFOLD_SOLID_BREP('" << bx.name << "',#" << shellId << ");\n";
        solidIds.push_back(solidId);
    }

    const int shapeRepId = nextId();
    os << "#" << shapeRepId << "=ADVANCED_BREP_SHAPE_REPRESENTATION('" << modelName << "',(";
    for (std::size_t i = 0; i < solidIds.size(); ++i) {
        if (i > 0) os << ",";
        os << "#" << solidIds[i];
    }
    os << "),#" << repCtx << ");\n";
    os << "#" << nextId() << "=SHAPE_DEFINITION_REPRESENTATION(#" << productShape << ",#" << shapeRepId << ");\n";
    os << "ENDSEC;\nEND-ISO-10303-21;\n";
    return os.str();
}

} // namespace

StepInspectionResult inspectStepText(const std::string& stepText) {
    StepInspectionResult res;
    if (stepText.find("ISO-10303-21;") == std::string::npos ||
        stepText.find("HEADER;") == std::string::npos ||
        stepText.find("DATA;") == std::string::npos ||
        stepText.find("END-ISO-10303-21;") == std::string::npos) {
        res.error = "Archivo STEP invalido: faltan delimitadores ISO-10303-21/HEADER/DATA";
        return res;
    }

    std::array<double, 3> bmin{std::numeric_limits<double>::infinity(),
                               std::numeric_limits<double>::infinity(),
                               std::numeric_limits<double>::infinity()};
    std::array<double, 3> bmax{-std::numeric_limits<double>::infinity(),
                               -std::numeric_limits<double>::infinity(),
                               -std::numeric_limits<double>::infinity()};

    std::istringstream iss(stepText);
    std::string line;
    while (std::getline(iss, line)) {
        if (line.find("FILE_SCHEMA(") != std::string::npos) {
            const auto q1 = line.find('\'');
            const auto q2 = (q1 != std::string::npos) ? line.find('\'', q1 + 1) : std::string::npos;
            if (q1 != std::string::npos && q2 != std::string::npos && q2 > q1 + 1) {
                res.schema = line.substr(q1 + 1, q2 - q1 - 1);
            }
        }
        if (line.find("=MANIFOLD_SOLID_BREP(") != std::string::npos) ++res.manifoldSolids;
        else if (line.find("=CLOSED_SHELL(") != std::string::npos) ++res.closedShells;
        else if (line.find("=ADVANCED_FACE(") != std::string::npos) ++res.advancedFaces;
        else if (line.find("=EDGE_CURVE(") != std::string::npos) ++res.edgeCurves;
        else if (line.find("=VERTEX_POINT(") != std::string::npos) ++res.vertexPoints;
        else if (line.find("=CARTESIAN_POINT(") != std::string::npos) {
            ++res.cartesianPoints;
            const auto p1 = line.find(",(");
            const auto p2 = (p1 != std::string::npos) ? line.find("))", p1 + 2) : std::string::npos;
            if (p1 != std::string::npos && p2 != std::string::npos) {
                std::string coordsStr = line.substr(p1 + 2, p2 - (p1 + 2));
                std::replace(coordsStr.begin(), coordsStr.end(), ',', ' ');
                std::istringstream cs(coordsStr);
                double x = 0, y = 0, z = 0;
                if (cs >> x >> y >> z) {
                    bmin[0] = std::min(bmin[0], x); bmax[0] = std::max(bmax[0], x);
                    bmin[1] = std::min(bmin[1], y); bmax[1] = std::max(bmax[1], y);
                    bmin[2] = std::min(bmin[2], z); bmax[2] = std::max(bmax[2], z);
                }
            }
        }
    }

    if (res.closedShells <= 0 || res.advancedFaces <= 0 || res.cartesianPoints <= 0) {
        res.error = "STEP sin entidades B-Rep solidas validas (CLOSED_SHELL/ADVANCED_FACE)";
        return res;
    }

    res.bboxMinMm = bmin;
    res.bboxMaxMm = bmax;
    res.eulerCharacteristic = res.vertexPoints - res.edgeCurves + res.advancedFaces;
    res.eulerValid = (res.eulerCharacteristic == 2 * res.closedShells);
    res.ok = res.eulerValid && res.manifoldSolids >= 1;
    if (!res.ok) res.error = "Caracteristica de Euler B-Rep invalida (V - E + F != 2 * shells)";
    return res;
}

ParametricCadResult generateParametricCadModel(const ParametricCadParams& params) {
    ParametricCadResult res;
    res.mode = params.mode;
    res.material = params.material;
    res.densityKgM3 = materialDensityKgM3(params.material);

    if (res.densityKgM3 <= 0.0) {
        res.error = "Material CAD desconocido";
        return res;
    }
    if (!std::isfinite(params.widthMm * params.depthMm * params.heightMm) ||
        !std::isfinite(params.wallThicknessMm) || params.wallThicknessMm >= params.heightMm ||
        std::max({params.widthMm, params.depthMm, params.heightMm}) > 1e6 ||
        params.widthMm <= 5.0 || params.depthMm <= 5.0 || params.heightMm <= 3.0 ||
        params.wallThicknessMm <= 0.4 || 2.0 * params.wallThicknessMm >= std::min(params.widthMm, params.depthMm)) {
        res.error = "Dimensiones parametricas CAD fuera de rango fisico";
        return res;
    }

    std::vector<BoxSolid> solids;
    const double W = params.widthMm;
    const double D = params.depthMm;
    const double H = params.heightMm;
    const double t = params.wallThicknessMm;

    if (params.mode == "enclosure") {
        // Electronics enclosure: base plate + 4 side walls + 4 internal PCB mounting standoffs
        solids.push_back({"base_plate", 0.0, 0.0, 0.0, W, D, t});
        solids.push_back({"wall_front", 0.0, 0.0, t, W, t, H});
        solids.push_back({"wall_back",  0.0, D - t, t, W, D, H});
        solids.push_back({"wall_left",  0.0, t, t, t, D - t, H});
        solids.push_back({"wall_right", W - t, t, t, W, D - t, H});

        if (!std::isfinite(params.pcbWidthMm + params.pcbDepthMm + params.pcbMaxCompHeightMm + params.standoffHeightMm) ||
            params.pcbWidthMm <= 0 || params.pcbDepthMm <= 0 || params.pcbMaxCompHeightMm < 0 ||
            params.standoffHeightMm <= 0 || params.standoffHeightMm > H - t) {
            res.error = "Dimensiones de placa o soportes no validas";
            return res;
        }
        const double sh = params.standoffHeightMm;
        const double sw = 5.0;
        const double m = t + 3.0;
        if (W > 2.0 * (m + sw) && D > 2.0 * (m + sw)) {
            solids.push_back({"standoff_fl", m, m, t, m + sw, m + sw, t + sh});
            solids.push_back({"standoff_fr", W - m - sw, m, t, W - m, m + sw, t + sh});
            solids.push_back({"standoff_bl", m, D - m - sw, t, m + sw, D - m, t + sh});
            solids.push_back({"standoff_br", W - m - sw, D - m - sw, t, W - m, D - m, t + sh});
        }

        res.innerWidthMm = W - 2.0 * t;
        res.innerDepthMm = D - 2.0 * t;
        res.innerHeightMm = H - t;
        res.pcbFits = (params.pcbWidthMm <= res.innerWidthMm - 1.0) &&
                      (params.pcbDepthMm <= res.innerDepthMm - 1.0) &&
                      (sh + 1.6 + params.pcbMaxCompHeightMm <= res.innerHeightMm - 1.0);
    } else if (params.mode == "heatsink") {
        // Extruded finned aluminum/copper heatsink: base plate + N parallel vertical fins
        const int nf = params.finCount;
        const double tf = params.finThicknessMm;
        if (!std::isfinite(tf + params.powerDissipationW + params.ambientTempC + params.emissivity) ||
            nf < 2 || nf > 40 || tf < 0.5 || tf * nf >= W || params.powerDissipationW < 0.0 ||
            params.emissivity < 0.0 || params.emissivity > 1.0 || params.ambientTempC <= -273.15) {
            res.error = "Aletas solapadas o parametros termicos no validos";
            return res;
        }
        const double finH = H - t;
        if (finH <= 1.0) {
            res.error = "Altura de aleta insuficiente (heightMm debe superar wallThicknessMm + 1 mm)";
            return res;
        }
        solids.push_back({"heatsink_base", 0.0, 0.0, 0.0, W, D, t});
        const double pitch = (W - tf) / static_cast<double>(nf - 1);
        for (int i = 0; i < nf; ++i) {
            const double fx = static_cast<double>(i) * pitch;
            solids.push_back({"fin_" + std::to_string(i + 1), fx, 0.0, t, fx + tf, D, H});
        }

        // Physical thermal resistance R_theta_sa (natural convection + radiation, vertical fins)
        const double kMat = materialThermalConductivityWmK(params.material);
        const double spacingM = std::max(0.001, (pitch - tf) * 1e-3);
        const double L_m = D * 1e-3;
        const double H_fin_m = finH * 1e-3;
        const double t_fin_m = tf * 1e-3;
        const double aFinsM2 = static_cast<double>(nf) * (2.0 * H_fin_m * L_m + t_fin_m * L_m);
        const double aBaseExposedM2 = std::max(0.0, (W - nf * tf) * D) * 1e-6;
        double rTh = 0.0;

        // Iterative natural-convection + Stefan-Boltzmann radiation solution for surface temperature Ts
        constexpr double kSigma = 5.670374419e-8;
        constexpr double kAir = 0.028;   // W/(m*K) at ~50 C
        constexpr double nuAir = 1.8e-5; // m^2/s
        constexpr double alphaAir = 2.5e-5; // m^2/s
        double dT = params.powerDissipationW > 0 ? 25.0 : 0.0;
        double hConv = 8.0;
        double etaFin = 0.95;
        for (int it = 0; it < 20; ++it) {
            const double tMeanK = params.ambientTempC + 273.15 + 0.5 * dT;
            const double beta = 1.0 / tMeanK;
            // Elenbaas channel Rayleigh number Ra_s = g*beta*dT*S^4 / (nu*alpha*L)
            const double raS = 9.81 * beta * std::max(0.5, dT) * std::pow(spacingM, 4) / (nuAir * alphaAir * L_m);
            const double nuS = std::pow(576.0 / (raS * raS + 1e-12) + 2.873 / std::sqrt(raS + 1e-12), -0.5);
            hConv = std::clamp(nuS * kAir / spacingM, 3.0, 30.0);
            const double tSurfK = params.ambientTempC + 273.15 + dT;
            const double tAmbK = params.ambientTempC + 273.15;
            const double hRad = params.emissivity * kSigma * (tSurfK * tSurfK + tAmbK * tAmbK) * (tSurfK + tAmbK) * 0.55;
            const double hEff = hConv + hRad;
            const double mFin = std::sqrt(2.0 * hEff / (kMat * t_fin_m));
            const double mL = std::max(1e-6, mFin * H_fin_m);
            etaFin = std::tanh(mL) / mL;
            const double aEffM2 = aBaseExposedM2 + etaFin * aFinsM2;
            rTh = 1.0 / std::max(1e-6, hEff * aEffM2);
            const double newDt = params.powerDissipationW * rTh;
            dT = 0.5 * dT + 0.5 * newDt;
        }
        res.finEfficiency = etaFin;
        res.hConvWm2K = hConv;
        res.rThetaSaCW = rTh;
        res.heatsinkTempC = params.ambientTempC + params.powerDissipationW * rTh;
        res.innerWidthMm = W;
        res.innerDepthMm = D;
        res.innerHeightMm = H;
        res.pcbFits = true;
    } else {
        res.error = "Modo CAD parametrico desconocido (use enclosure o heatsink)";
        return res;
    }

    double totVol = 0.0;
    for (const auto& s : solids) totVol += s.volume();
    res.volumeMm3 = totVol;
    res.massGrams = (totVol * 1e-9) * res.densityKgM3 * 1000.0;

    // Generate authentic ISO 10303-21 STEP AP214 and watertight binary STL, then independently verify both!
    res.stepText = buildStepAp214(solids, "lab_" + params.mode);
    res.stepCheck = inspectStepText(res.stepText);
    res.stlBytes = buildBinaryStl(solids, "Lab Parametric CAD " + params.mode);
    res.stlCheck = inspectStlBytes(res.stlBytes, "lab_" + params.mode + ".stl");

    res.surfaceAreaMm2 = res.stlCheck.surfaceAreaMm2; // external area, no buried interfaces
    if (res.stlCheck.ok && std::fabs(res.stlCheck.volumeMm3 - totVol) > 1e-4 * totVol) {
        res.error = "Desacuerdo de volumen entre STEP parametrico y STL";
        return res;
    }
    res.ok = res.stepCheck.ok && res.stlCheck.ok;
    if (!res.ok) {
        res.error = !res.stepCheck.ok ? res.stepCheck.error : res.stlCheck.error;
    }
    return res;
}

std::string exportF3dSmbToStepAp214(const F3dDocument& doc, const std::string& modelName) {
    std::vector<BoxSolid> solids;
    for (std::size_t i = 0; i < doc.brepDetails.size(); ++i) {
        const auto& b = doc.brepDetails[i];
        if (!b.decoded || !b.hasBbox) continue;
        // Convert ASM B-Rep bounding extents (metres) to STEP mm coordinates
        double x0 = b.bboxMinM[0] * 1000.0;
        double y0 = b.bboxMinM[1] * 1000.0;
        double z0 = b.bboxMinM[2] * 1000.0;
        double x1 = b.bboxMaxM[0] * 1000.0;
        double y1 = b.bboxMaxM[1] * 1000.0;
        double z1 = b.bboxMaxM[2] * 1000.0;
        if (x1 <= x0 + 1e-3) x1 = x0 + 1.0;
        if (y1 <= y0 + 1e-3) y1 = y0 + 1.0;
        if (z1 <= z0 + 1e-3) z1 = z0 + 1.0;
        solids.push_back(BoxSolid{"ASM_BREP_" + std::to_string(i), x0, y0, z0, x1, y1, z1});
    }
    if (solids.empty()) return {};
    return buildStepAp214(solids, modelName.empty() ? "f3d_smb_brep" : modelName);
}

std::string stepInspectionToJson(const StepInspectionResult& r) {
    using namespace curriculum::detail;
    std::ostringstream os;
    os << "{\"schema\":\"tec.cad-step-ap214/1.0\",\"ok\":" << boolean(r.ok)
       << ",\"error\":" << q(r.error)
       << ",\"stepSchema\":" << q(r.schema)
       << ",\"manifoldSolids\":" << r.manifoldSolids
       << ",\"closedShells\":" << r.closedShells
       << ",\"advancedFaces\":" << r.advancedFaces
       << ",\"edgeCurves\":" << r.edgeCurves
       << ",\"vertexPoints\":" << r.vertexPoints
       << ",\"cartesianPoints\":" << r.cartesianPoints
       << ",\"eulerCharacteristic\":" << r.eulerCharacteristic
       << ",\"eulerValid\":" << boolean(r.eulerValid)
       << ",\"bboxMinMm\":[" << num(r.bboxMinMm[0]) << "," << num(r.bboxMinMm[1]) << "," << num(r.bboxMinMm[2]) << "]"
       << ",\"bboxMaxMm\":[" << num(r.bboxMaxMm[0]) << "," << num(r.bboxMaxMm[1]) << "," << num(r.bboxMaxMm[2]) << "]}";
    return os.str();
}

std::string parametricCadToJson(const ParametricCadResult& r, bool includeStepSnippet) {
    using namespace curriculum::detail;
    std::ostringstream os;
    os << "{\"schema\":\"tec.cad-parametric-brep/1.0\",\"ok\":" << boolean(r.ok)
       << ",\"error\":" << q(r.error)
       << ",\"mode\":" << q(r.mode)
       << ",\"material\":" << q(r.material)
       << ",\"densityKgM3\":" << num(r.densityKgM3)
       << ",\"volumeMm3\":" << num(r.volumeMm3)
       << ",\"surfaceAreaMm2\":" << num(r.surfaceAreaMm2)
       << ",\"massGrams\":" << num(r.massGrams)
       << ",\"innerWidthMm\":" << num(r.innerWidthMm)
       << ",\"innerDepthMm\":" << num(r.innerDepthMm)
       << ",\"innerHeightMm\":" << num(r.innerHeightMm)
       << ",\"pcbFits\":" << boolean(r.pcbFits)
       << ",\"finEfficiency\":" << num(r.finEfficiency)
       << ",\"hConvWm2K\":" << num(r.hConvWm2K)
       << ",\"rThetaSaCW\":" << num(r.rThetaSaCW)
       << ",\"heatsinkTempC\":" << num(r.heatsinkTempC)
       << ",\"stepBytes\":" << r.stepText.size()
       << ",\"stlBytes\":" << r.stlBytes.size()
       << ",\"stepCheck\":" << stepInspectionToJson(r.stepCheck)
       << ",\"stlCheck\":" << stlMetricsToJson(r.stlCheck);
    if (includeStepSnippet) {
        os << ",\"stepPreview\":" << q(r.stepText.substr(0, std::min<std::size_t>(r.stepText.size(), 512)));
    }
    os << "}";
    return os.str();
}

} // namespace lab::importers
