#pragma once
// software_compat — Matriz de compatibilidad técnica para el área 08 Software
// y equivalentes nativos integrados en Emulador Electrónica.
#include <string>
#include <vector>

namespace lab::curriculum {

struct SoftwareCompatEntry {
    std::string id;
    std::string toolName;
    std::string fileFormats;
    std::string driveArea;
    std::string nativeSupport;      // "native_importer" | "metadata_and_twin" | "native_engine" | "external_viewer"
    std::string emulatorModule;
    std::string technicalNotes;
    bool executableInEmulator = false;
};

const std::vector<SoftwareCompatEntry>& softwareCompatMatrix();
std::string softwareCompatArrayToJson();
std::string softwareCompatToJson();

} // namespace lab::curriculum
