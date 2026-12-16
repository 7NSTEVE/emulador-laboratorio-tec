#pragma once
// f3d_importer — Inspector y desempaquetador sin pérdida de archivos Fusion 360 (.f3d).
// Lee el directorio central ZIP (incluidos miembros comprimidos con Zstd método 93),
// decodifica Manifest.dat, inventario B-Rep (.smb/.smbh), materiales (.protein),
// mallas OGS (Fusion_mesh_000/stream_mesh_000), configuración (.dsgcfg/.dsgcfgrule)
// y miniatura Previews/small.png (opcionalmente vía 7z.exe en solo lectura cuando hay Zstd).

#include <array>
#include <cstdint>
#include <filesystem>
#include <map>
#include <span>
#include <string>
#include <vector>

namespace lab::importers {

struct F3dAsmBrepInfo {
    std::string memberPath;
    std::uint64_t byteSize = 0;
    bool decoded = false;
    std::string formatTag;        // e.g. "ASM BinaryFile4"
    std::uint32_t formatVersion = 0;
    std::uint32_t headerEntities = 0;
    std::uint32_t headerFlags = 0;
    std::string productId;        // e.g. "Autodesk Neutron"
    std::string asmKernelVersion; // e.g. "ASM 232.3.0.65535 NT"
    std::string timestamp;        // e.g. "Thu Jun 11 19:25:36 2026"
    std::map<std::string, std::uint32_t> entityCounts;
    std::uint32_t opaqueAsmSubtypeCount = 0;
    std::vector<std::string> opaqueAsmSubtypes;
    std::uint32_t decodedPointCount = 0;
    bool hasBbox = false;
    std::array<double, 3> bboxMinM{0.0, 0.0, 0.0};
    std::array<double, 3> bboxMaxM{0.0, 0.0, 0.0};
};

struct F3dOgsMeshInfo {
    std::string memberPath;
    std::uint64_t byteSize = 0;
    bool decoded = false;
    std::uint32_t vertexCount = 0;
    std::uint32_t triangleCount = 0;
    std::array<double, 3> bboxMin{0.0, 0.0, 0.0};
    std::array<double, 3> bboxMax{0.0, 0.0, 0.0};
    std::string note;
};

struct F3dTimelineNode {
    std::string sourceMember;
    std::string kind;   // Sketch, Extrude, Fillet, Revolve, Parameter, Feature, etc.
    std::string name;
};

struct F3dEntryInfo {
    std::string path;
    std::uint16_t compressionMethod = 0; // 0=Store, 8=Deflate, 93=Zstd
    std::uint32_t compressedSize = 0;
    std::uint32_t uncompressedSize = 0;
    std::string assetKind; // manifest | properties | brep | ogs_mesh | material_protein | config | design_stream | preview_png | other
};

struct F3dDocument {
    bool ok = false;
    std::string error;
    std::string sourcePath;
    std::string sha256;
    std::uint64_t fileBytes = 0;

    std::string docType;       // ej. "FusionDocType"
    std::string formatVersion; // ej. "3-2-0-0"
    std::string description;   // ej. "Documento de Fusion"
    std::vector<std::string> guids;
    std::vector<std::string> modules; // CAM, ParaMesh, SimCommon, ...

    std::vector<F3dEntryInfo> entries;
    std::vector<std::string> brepFiles;
    std::vector<F3dAsmBrepInfo> brepDetails;
    std::vector<F3dOgsMeshInfo> ogsMeshes;
    std::vector<F3dTimelineNode> timelineNodes;
    std::vector<std::string> materialFiles;
    std::vector<std::string> meshStreamFiles;
    std::vector<std::string> configFiles;
    std::vector<std::uint16_t> compressionMethods;
    std::uint64_t totalUncompressedBytes = 0;

    bool hasPreviewPng = false;
    std::uint32_t previewWidth = 0;
    std::uint32_t previewHeight = 0;
    bool zstdMembersDecoded = false;
    bool zstdNativeUsed = false;
    std::vector<std::string> warnings;
};

F3dDocument inspectF3dBytes(std::span<const std::uint8_t> data,
                            const std::string& label = {},
                            const std::filesystem::path& sourcePathFor7z = {});

F3dDocument inspectF3dFile(const std::filesystem::path& path);

// Exporta la malla de teselacion OGS decodificada de un .f3d (Fusion_mesh_000 / stream_mesh_000)
// a archivo .stl binario o .obj ASCII para visualizacion 3D y FEM.
bool exportF3dOgsMesh(const std::filesystem::path& f3dPath,
                      const std::filesystem::path& outMeshPath,
                      bool asObj = false,
                      std::string* errorOut = nullptr);

std::string f3dDocumentToJson(const F3dDocument& doc);

} // namespace lab::importers
