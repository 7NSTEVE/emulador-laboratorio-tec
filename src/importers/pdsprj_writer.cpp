#include "importers/pdsprj_writer.h"

#include <utility>

namespace lab::importers {

PdsprjWriteResult exportPdsprjFromScratch(const std::vector<PdsExportDevice>& devices,
                                          const std::string& sheetName) {
    PdsprjWriteResult res;
    if (devices.empty()) {
        res.error = "Se requiere al menos un dispositivo para la vista previa .pdsprj";
        return res;
    }
    auto bytes = exportPdsprjDigitalBytes(devices, sheetName);
    const PdsprjReport preview = importPdsprjBytes(bytes, "inferred_preview.pdsprj", false);
    res.badEndpointCount = preview.badEndpointCount;
    if (!preview.ok || !preview.binaryDecoded || preview.badEndpointCount != 0) {
        res.error = "Fallo de relectura local de vista previa experimental .pdsprj: " + preview.error;
        return res;
    }
    res.bytes = std::move(bytes);
    res.scope = PdsprjWriteScope::InferredDigitalPreview;
    res.ok = true;
    res.roundTripVerified = true;
    return res;
}

PdsprjWriteResult patchPdsprjTemplateBytes(std::span<const std::uint8_t>,
                                           const std::vector<PdsTemplateEdit>&) {
    // The inferred container reader does not prove safe relocation of all
    // references or preservation of opaque ISIS records from the original.
    PdsprjWriteResult res;
    res.error = "PDSPRJ_PATCH_DISABLED: faltan validacion independiente DSN y conservacion de miembros opacos.";
    return res;
}

} // namespace lab::importers
