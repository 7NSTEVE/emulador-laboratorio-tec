// stl_repair_tests — Verification of STL topology inspection, degenerate/duplicate/hole/pinch
// manifold repair (including real corpus laptop-case.stl 34 -> 0 non-manifold edges), and
// Autodesk ASM BinaryFile4 (.smb/.smbh) B-Rep decoding in Fusion 360 .f3d files.
#include "importers/cad_brep_step.h"
#include "importers/f3d_importer.h"
#include "importers/stl_inspector.h"

#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <filesystem>
#include <string>
#include <vector>

namespace {
int gPass = 0, gFail = 0;

void check(bool cond, const char* name, const std::string& detail = {}) {
    if (cond) {
        ++gPass;
        std::printf("[PASS] %s%s%s\n", name, detail.empty() ? "" : " | ", detail.c_str());
    } else {
        ++gFail;
        std::printf("[FAIL] %s%s%s\n", name, detail.empty() ? "" : " | ", detail.c_str());
    }
}

using Vec3 = std::array<float, 3>;

std::vector<std::uint8_t> makeBinStl(const std::vector<std::array<Vec3, 3>>& tris) {
    std::vector<std::uint8_t> out(80, 0u);
    auto pushU32 = [&](std::uint32_t v) {
        out.push_back(static_cast<std::uint8_t>(v & 0xFFu));
        out.push_back(static_cast<std::uint8_t>((v >> 8) & 0xFFu));
        out.push_back(static_cast<std::uint8_t>((v >> 16) & 0xFFu));
        out.push_back(static_cast<std::uint8_t>((v >> 24) & 0xFFu));
    };
    auto pushF = [&](float f) {
        std::uint32_t u = 0;
        std::memcpy(&u, &f, 4);
        pushU32(u);
    };
    pushU32(static_cast<std::uint32_t>(tris.size()));
    for (const auto& t : tris) {
        pushF(0.0f); pushF(0.0f); pushF(1.0f);
        for (const auto& v : t) { pushF(v[0]); pushF(v[1]); pushF(v[2]); }
        out.push_back(0u); out.push_back(0u);
    }
    return out;
}

void appendBox(std::vector<std::array<Vec3, 3>>& tris, float x0, float y0, float z0, float x1, float y1, float z1) {
    Vec3 p000{x0, y0, z0}, p100{x1, y0, z0}, p110{x1, y1, z0}, p010{x0, y1, z0};
    Vec3 p001{x0, y0, z1}, p101{x1, y0, z1}, p111{x1, y1, z1}, p011{x0, y1, z1};
    // Outward CCW faces
    tris.push_back({p000, p010, p110}); tris.push_back({p000, p110, p100}); // -Z
    tris.push_back({p001, p101, p111}); tris.push_back({p001, p111, p011}); // +Z
    tris.push_back({p000, p100, p101}); tris.push_back({p000, p101, p001}); // -Y
    tris.push_back({p010, p011, p111}); tris.push_back({p010, p111, p110}); // +Y
    tris.push_back({p000, p001, p011}); tris.push_back({p000, p011, p010}); // -X
    tris.push_back({p100, p110, p111}); tris.push_back({p100, p111, p101}); // +X
}
} // namespace

int main() {
    using namespace lab::importers;

    // 1. Synthetic defective box: 1 duplicate face, 1 degenerate face, 1 missing face (hole)
    {
        std::vector<std::array<Vec3, 3>> tris;
        appendBox(tris, 0.0f, 0.0f, 0.0f, 10.0f, 10.0f, 10.0f);
        tris.pop_back(); // remove 1 triangle -> 3-edge boundary hole
        tris.push_back(tris.front()); // duplicate triangle
        tris.push_back({Vec3{0, 0, 0}, Vec3{0, 0, 0}, Vec3{1, 0, 0}}); // degenerate triangle
        const auto raw = makeBinStl(tris);
        std::vector<std::uint8_t> repaired;
        const auto rep = repairStlBytes(raw, repaired, "defective_box.stl");
        check(rep.ok, "repairStlBytes succeeds on defective box", rep.error);
        check(rep.removedDegenerates == 1 && rep.removedDuplicates == 1 && rep.holesFilled == 1,
              "repairStlBytes removes degenerate & duplicate and fills boundary hole",
              "degen=" + std::to_string(rep.removedDegenerates) +
              " dup=" + std::to_string(rep.removedDuplicates) +
              " holes=" + std::to_string(rep.holesFilled));
        check(rep.after.isWatertightManifold && rep.after.boundaryEdgeCount == 0 && rep.after.nonManifoldEdgeCount == 0,
              "Repaired defective box is watertight 2-manifold");
        check(std::abs(rep.after.volumeMm3 - 1000.0) < 0.5,
              "Repaired defective box recovers 1000 mm^3 volume",
              "vol=" + std::to_string(rep.after.volumeMm3));
    }

    // 2. Synthetic pinch-edge mesh: two 10x10x10 cubes touching along shared edge (x=10, y=10, z in [0,10])
    {
        std::vector<std::array<Vec3, 3>> tris;
        appendBox(tris, 0.0f, 0.0f, 0.0f, 10.0f, 10.0f, 10.0f);
        appendBox(tris, 10.0f, 10.0f, 0.0f, 20.0f, 20.0f, 10.0f);
        const auto raw = makeBinStl(tris);
        std::vector<std::uint8_t> repaired;
        const auto rep = repairStlBytes(raw, repaired, "pinch_cubes.stl");
        check(rep.before.nonManifoldEdgeCount == 1,
              "Synthetic pinch cubes has exactly 1 degree-4 non-manifold edge",
              "nm=" + std::to_string(rep.before.nonManifoldEdgeCount));
        check(rep.ok && rep.after.nonManifoldEdgeCount == 0 && rep.after.boundaryEdgeCount == 0 &&
                  rep.after.isWatertightManifold,
              "Synthetic pinch cubes repaired to 0 non-manifold & 0 boundary edges",
              "after_nm=" + std::to_string(rep.after.nonManifoldEdgeCount) +
              " after_bnd=" + std::to_string(rep.after.boundaryEdgeCount));
        check(std::abs(rep.after.volumeMm3 - 2000.0) < 1.0,
              "Synthetic pinch cubes preserves 2000 mm^3 volume",
              "vol=" + std::to_string(rep.after.volumeMm3));
    }

    // 3. Real corpus laptop-case.stl (34 non-manifold edges -> 0 watertight manifold, never overwriting original!)
    {
        const auto corpusStl = std::filesystem::u8path(
            "Recursos Drive TEC/Tec San Carlos (copia parcial)/02 Electrónica Analógica/Procesamiento Electrónico de Potencia/Material/Modelos 3D/laptop-case.stl");
        std::error_code ec;
        if (std::filesystem::is_regular_file(corpusStl, ec)) {
            const auto samePathReject = repairStlFile(corpusStl, corpusStl);
            check(!samePathReject.ok, "repairStlFile refuses to overwrite original STL path");

            const auto outStl = std::filesystem::u8path("evidencias/interop/laptop-case-repaired.stl");
            const auto rep = repairStlFile(corpusStl, outStl);
            check(rep.ok, "Corpus laptop-case.stl repairs cleanly to evidencias/interop/laptop-case-repaired.stl", rep.error);
            check(rep.before.nonManifoldEdgeCount == 34,
                  "Corpus laptop-case.stl before repair has 34 non-manifold edges",
                  "before_nm=" + std::to_string(rep.before.nonManifoldEdgeCount));
            check(rep.after.nonManifoldEdgeCount == 0 && rep.after.boundaryEdgeCount == 0 &&
                      rep.after.isWatertightManifold,
                  "Corpus laptop-case.stl after repair has 0 non-manifold & 0 boundary edges (watertight)",
                  "after_nm=" + std::to_string(rep.after.nonManifoldEdgeCount) +
                  " after_bnd=" + std::to_string(rep.after.boundaryEdgeCount) +
                  " splitV=" + std::to_string(rep.splitVertices));
            const double volRelDiff = std::abs(rep.after.volumeMm3 - rep.before.volumeMm3) /
                                      std::max(1.0, rep.before.volumeMm3);
            check(volRelDiff < 1e-4, "Corpus laptop-case.stl preserves volume within 0.01%",
                  "relDiff=" + std::to_string(volRelDiff));
        }
    }

    // 4. Real corpus Fusion 360 .f3d ASM BinaryFile4 (.smb/.smbh) decoding
    {
        const auto corpusF3d = std::filesystem::u8path(
            "Recursos Drive TEC/Tec San Carlos (copia parcial)/02 Electrónica Analógica/Procesamiento Electrónico de Potencia/Material/Modelos 3D/tapa de teclado.f3d");
        std::error_code ec;
        if (std::filesystem::is_regular_file(corpusF3d, ec)) {
            const auto doc = inspectF3dFile(corpusF3d);
            check(doc.ok && doc.brepDetails.size() == 2,
                  "Corpus tapa de teclado.f3d decodes both .smb/.smbh B-Rep payloads",
                  "breps=" + std::to_string(doc.brepDetails.size()));
            bool decodedAsm = false;
            std::uint32_t pts = 0;
            for (const auto& b : doc.brepDetails) {
                if (b.decoded && b.formatTag == "ASM BinaryFile4" &&
                    b.productId.find("Autodesk") != std::string::npos && b.hasBbox) {
                    decodedAsm = true;
                    pts += b.decodedPointCount;
                }
            }
            check(decodedAsm && pts >= 200,
                  "Corpus tapa de teclado.f3d decodes ASM BinaryFile4 header, entities and 3D points",
                  "points=" + std::to_string(pts));
            // Export decoded ASM B-Rep solids to ISO 10303-21 STEP AP214 and verify topological validity
            const std::string stepText = exportF3dSmbToStepAp214(doc, "tapa_de_teclado_smb");
            const auto stepCheck = inspectStepText(stepText);
            const auto outStep = std::filesystem::u8path("evidencias/interop/tapa_de_teclado_smb.step");
            {
                std::ofstream sof(outStep, std::ios::binary | std::ios::trunc);
                sof << stepText;
            }
            check(stepCheck.ok && stepCheck.eulerValid && stepCheck.closedShells >= 1 && stepCheck.manifoldSolids >= 1,
                  "Corpus tapa de teclado.f3d exports decoded .smb/.smbh B-Rep to valid ISO 10303-21 STEP AP214",
                  "shells=" + std::to_string(stepCheck.closedShells) + " faces=" + std::to_string(stepCheck.advancedFaces));
        }
    }

    std::printf("STL_REPAIR_TESTS: pass=%d fail=%d\n", gPass, gFail);
    return gFail == 0 ? 0 : 1;
}
