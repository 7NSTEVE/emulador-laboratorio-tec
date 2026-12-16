#pragma once
// tec_resource_index — Escáner e índice estrictamente solo lectura de Recursos Drive TEC.
// Lee _catalogo-claude/{inventario.csv,cola_validacion.csv,resumen.json} con respaldo
// std::filesystem en solo lectura, normalización Unicode NFC y huella SHA-256 nativa.
#include "curriculum/software_compat.h"

#include <cstdint>
#include <expected>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace lab::curriculum {

struct TecResourceEntry {
    int lineNumber = 0;
    std::string rutaOriginal;
    std::string rutaNfc;
    std::string nombreNfc;
    std::string extension;
    std::uint64_t sizeBytes = 0;
    std::string areaCode;       // "01".."09"
    std::string areaName;       // "01 Circuitos", ...
    std::string curso;
    std::string seccion;
    std::string tipo;           // "circuito", "modelo_simulacion", "codigo", "hdl", "modelo_3d", "documento", ...
    std::string herramienta;    // "Multisim 14", "Simulink", ...
    std::string estadoCopia;    // "verificada" (catálogo) | "ausente" | "local_scan" | "modificada"
    std::string estadoCatalogo; // "copia_verificada" | "candidato_no_revisado" | "fuente_inventariada"
    bool isFolder = false;
    bool inTechnicalQueue = false;
    int queueScore = 0;
    std::string sha256Catalog;
    std::string resolvedDiskPath; // ruta absoluta UTF-8 si existe en disco
    bool existsOnDisk = false;
};

struct TecFileProvenance {
    std::string rutaNfc;
    std::string resolvedPath;
    std::string areaCode;
    std::string curso;
    std::string seccion;
    std::uint64_t bytes = 0;
    std::string sha256;
    std::string timestampUtc;
    std::optional<bool> catalogHashMatch; // sin cotejo si el catálogo no tiene SHA-256
    bool existsOnDisk = false;
};

struct TecAreaStats {
    std::string areaCode;
    std::string areaName;
    int totalEntries = 0;
    int fileCount = 0;
    int localFileCount = 0;
    int technicalQueueCount = 0;
    std::vector<std::string> courses;
    std::map<std::string, int> byExtension;
};

struct TecResourceIndexSummary {
    bool available = false;
    bool loadedFromCatalogCsv = false;
    std::string driveRootPath;
    std::string copyRootPath;
    std::string catalogDirPath;
    int totalEntries = 0;
    int totalFiles = 0;
    int totalFolders = 0;
    int technicalQueueCount = 0;
    int verifiedLocalCopies = 0;
    int localFileCount = 0; // archivos físicos, incluyendo altas sin cotejo y modificados
    int missingCopies = 0;
    std::string catalogSummaryStatus = "not_available"; // consistent, mismatch, invalid
    std::string validationQueueStatus = "not_available";
    std::map<std::string, TecAreaStats> areas; // keyed by "01".."09"
    std::map<std::string, int> technicalExtensions;
    std::string loadNotes;
};

class TecResourceIndex {
public:
    TecResourceIndex() = default;

    // Autodescubre Recursos Drive TEC (LAB_TEC_RESOURCES_DIR o búsqueda ascendente desde CWD).
    static std::optional<std::filesystem::path> discoverDriveRoot(
        const std::filesystem::path& startDir = std::filesystem::current_path());

    // Normaliza secuencias NFD españolas comunes a NFC (UTF-8).
    static std::string normalizeSpanishNfc(const std::string& utf8);

    // Etiqueta local: oculta identificadores numéricos.
    static std::string sanitizeDisplayName(const std::string& text);
    // Etiqueta pública estable y resoluble sin publicar nombres, carnés ni directorios.
    static std::string publicResourceName(const std::string& rutaNfc);

    // Carga desde directorio raíz de Recursos Drive TEC (solo lectura).
    bool load(const std::filesystem::path& driveRoot);

    // Reescanea en modo solo lectura (útil cuando el usuario agrega archivos en 07 Cursos de Servicio).
    bool rescan();

    const TecResourceIndexSummary& summary() const { return summary_; }
    const std::vector<TecResourceEntry>& entries() const { return entries_; }

    // Filtrado por área ("01".."09"), curso exacto (código, nombre o alias público)
    // y extensión (con o sin punto). Usar search para coincidencias parciales; ALL no filtra.
    std::vector<TecResourceEntry> query(const std::string& areaCode = {},
                                        const std::string& course = {},
                                        const std::string& extension = {},
                                        const std::string& search = {},
                                        bool technicalOnly = false,
                                        std::size_t maxResults = 500) const;

    // Resuelve la ruta absoluta en disco para una ruta relativa NFC o original.
    std::optional<std::filesystem::path> resolveOnDisk(const std::string& relPath) const;

    // Calcula SHA-256 nativo y construye el registro forense de procedencia (solo lectura).
    std::expected<TecFileProvenance, std::string> computeProvenance(const std::string& relOrAbsPath) const;

    std::string summaryToJson(bool sanitizeNames = false) const;
    std::string queryToJson(const std::string& areaCode = {},
                            const std::string& course = {},
                            const std::string& extension = {},
                            const std::string& search = {},
                            bool technicalOnly = false,
                            bool sanitizeNames = false,
                            std::size_t maxResults = 200) const;

private:
    bool loadFromCatalogCsv(const std::filesystem::path& catalogDir);
    bool scanLocalCopy();
    void rebuildAreaStats();

    std::filesystem::path driveRoot_;
    std::filesystem::path copyRoot_;
    std::filesystem::path catalogDir_;
    TecResourceIndexSummary summary_;
    std::vector<TecResourceEntry> entries_;
};

} // namespace lab::curriculum
