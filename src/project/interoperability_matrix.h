#pragma once
// interoperability_matrix — Matriz maestra Plan v3 (escala L1–L9) y auditoría
// de corpus en solo lectura sobre todos los archivos y contenedores anidados.

#include <array>
#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace lab::project {

struct FormatMatrixRow {
    std::string id;
    std::string ecosystem;
    std::string category;   // "drive_observed" | "container_internal" | "ecosystem_recommended"
    std::string priority;   // "P0" | "P1" | "P2"
    std::vector<std::string> extensions;
    int observedDriveCount = 0;
    int achievedLevel = 0;  // 0..9: compuertas consecutivas declaradas; no certifica el corpus
    int targetLevel = 9;
    std::array<bool, 9> levels{};
    std::string implementationModule;
    std::string verificationTest;
    std::string remainingGap;
};

struct CorpusAuditReport {
    bool ok = false;
    std::string error;
    std::string rootPath;
    int totalFiles = 0;
    int accessErrors = 0;
    int unclassifiedFiles = 0;
    int containerArchivesInspected = 0;
    int embeddedEntriesInspected = 0;
    std::map<std::string, int> byExtension;
    std::map<std::string, int> byDetectedFormat;
    std::map<std::string, int> byHighestLevel;
    std::map<std::string, int> embeddedByExtension;
};

std::vector<FormatMatrixRow> buildMasterInteroperabilityMatrix();

std::string masterInteroperabilityMatrixToJson();

CorpusAuditReport auditCorpusReadOnly(const std::filesystem::path& rootDir);

std::string corpusAuditToJson(const CorpusAuditReport& rep);

} // namespace lab::project
