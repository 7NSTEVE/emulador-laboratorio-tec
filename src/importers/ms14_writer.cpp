#include "importers/ms14_writer.h"

#include "importers/ms14_importer.h"
#include "importers/pkware_blast.h"

#include <cstring>
#include <utility>

namespace lab::importers {

Ms14WriteResult packMs14XmlDcl(std::span<const std::uint8_t> xml) {
    Ms14WriteResult res;
    res.xmlBytes = xml.size();
    std::vector<std::uint8_t> out = ms14PackXml(xml);
    std::vector<std::uint8_t> verifyXml;
    std::string err;
    if (!unpackMs14XmlDcl(out, verifyXml, &err) ||
        verifyXml.size() != xml.size() ||
        (!xml.empty() && std::memcmp(verifyXml.data(), xml.data(), xml.size()) != 0)) {
        res.error = "Fallo verificacion PKWARE DCL round-trip: " + err;
        return res;
    }
    res.scope = Ms14WriteScope::DclContainerOnly;
    res.ok = true;
    res.dclRoundTripVerified = true;
    res.bytes = std::move(out);
    return res;
}

bool unpackMs14XmlDcl(std::span<const std::uint8_t> ms14Bytes,
                      std::vector<std::uint8_t>& outXml,
                      std::string* errOut) {
    outXml.clear();
    auto dec = ms14Xml(ms14Bytes, 64u << 20);
    if (!dec) {
        if (errOut) *errOut = dec.error();
        return false;
    }
    outXml = std::move(*dec);
    return true;
}

Ms14WriteResult exportBenchToMs14Bytes(const LabBenchState& st, const std::string& title) {
    // Keep one exporter. The inferred bench preview is not a native Schema 67
    // document and cannot be made one by inserting a tag or inferred routes.
    auto bytes = exportMs14Bytes(st, title);
    std::vector<std::uint8_t> xml;
    std::string error;
    if (!unpackMs14XmlDcl(bytes, xml, &error)) {
        Ms14WriteResult r;
        r.error = "INFERRED_WRITER_V1 no se pudo releer: " + error;
        return r;
    }
    auto r = packMs14XmlDcl(xml);
    if (r.ok) {
        r.bytes = std::move(bytes);
        r.scope = Ms14WriteScope::InferredBenchPreview;
    }
    return r;
}

Ms14WriteResult patchMs14Bytes(std::span<const std::uint8_t>,
                               const std::vector<Ms14PatchEdit>&) {
    // A textual search cannot prove that LocalName belongs to one editable
    // CiComponent in the intended circuit or that every mutation is valid.
    // No replacement artifact is ever emitted by this unsupported operation.
    Ms14WriteResult r;
    r.error = "MS14_PATCH_DISABLED: se requiere un analizador XML con identidad, alcance y validacion de cambios.";
    return r;
}

} // namespace lab::importers
