#pragma once
// MS14: comprobación del contenedor DCL y previsualización experimental
// INFERRED_WRITER_V1 del banco. Ni exportación nativa Schema 67 ni patch
// de proyectos originales están validados o habilitados aquí.

#include "lab_circuit.h"

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace lab::importers {

struct Ms14PatchEdit {
    std::string ref;         // e.g. "R1"
    std::string newValue;    // e.g. "4.7kOhm"
    std::string newLabel;    // optional renamed LocalName
};

enum class Ms14WriteScope { None, DclContainerOnly, InferredBenchPreview };

struct Ms14WriteResult {
    bool ok = false;
    std::string error;
    std::vector<std::uint8_t> bytes;
    std::size_t xmlBytes = 0;
    bool dclRoundTripVerified = false;
    int patchedComponents = 0;
    Ms14WriteScope scope = Ms14WriteScope::None;
};

// Packs 32 KiB blocks with the shared DCL encoder and verifies the XML
// byte-for-byte. The check does not validate Multisim's project schema.
Ms14WriteResult packMs14XmlDcl(std::span<const std::uint8_t> xml);

// Decompresses a .ms14 container into raw UTF-8 XML bytes.
bool unpackMs14XmlDcl(std::span<const std::uint8_t> ms14Bytes,
                      std::vector<std::uint8_t>& outXml,
                      std::string* errOut = nullptr);

// Reuses the single inferred bench exporter; returns that exact payload.
Ms14WriteResult exportBenchToMs14Bytes(const LabBenchState& st,
                                       const std::string& title = "Lab Bench");

// Disabled until scoped, unambiguous XML edits can be validated; no output.
Ms14WriteResult patchMs14Bytes(std::span<const std::uint8_t> originalMs14,
                               const std::vector<Ms14PatchEdit>& edits);

} // namespace lab::importers
