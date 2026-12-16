#include "LabBridge.h"
#include "../engine.h"

#include <algorithm>
#include <cmath>

namespace lab3d {
namespace {

double componentTemperatureC(const lab::LabBenchOutput& out, const std::string& compId, double ambientC) {
    for (const auto& d : out.compDiags) {
        if (d.id == compId) {
            return std::isfinite(d.thermal.tempC) ? d.thermal.tempC : ambientC;
        }
    }
    return ambientC;
}

} // namespace

QVariantList LabBridge::reworkToolsCatalog() const {
    const auto mk = [](const char* id, const char* name, const char* role, bool needsPowerOff, bool needsEsd) {
        return QVariantMap{
            {"id", QString::fromLatin1(id)},
            {"name", QString::fromUtf8(name)},
            {"role", QString::fromLatin1(role)},
            {"requiresPowerOff", needsPowerOff},
            {"requiresEsd", needsEsd},
            {"implemented", QString::fromLatin1(id) == "tool_multimeter_cont" ||
                            QString::fromLatin1(id) == "tool_esd_strap" ||
                            QString::fromLatin1(id) == "tool_flux_pen" ||
                            QString::fromLatin1(id) == "tool_iron" ||
                            QString::fromLatin1(id) == "tool_solder_wick" ||
                            QString::fromLatin1(id) == "tool_desolder" ||
                            QString::fromLatin1(id) == "tool_hot_air" ||
                            QString::fromLatin1(id) == "tool_tweezers"},
            {"metadataOnly", QString::fromLatin1(id) == "tool_ir_cam" ||
                             QString::fromLatin1(id) == "tool_microscope_3x" ||
                             QString::fromLatin1(id) == "tool_magnifier"},
        };
    };
    return {
        mk("tool_ir_cam",          "Cámara térmica IR",           "diagnostic",   false, false),
        mk("tool_microscope_3x",   "Microscopio 3x",              "diagnostic",   false, false),
        mk("tool_multimeter_cont", "Continuidad en pines",        "diagnostic",   true,  false),
        mk("tool_logic_probe",     "Sonda lógica",                "diagnostic",   false, false),
        mk("tool_esd_strap",       "Pulsera antiestática ESD",    "preparation",  false, false),
        mk("tool_flux_pen",        "Pluma de flux RMA",           "preparation",  true,  true),
        mk("tool_iron",            "Cautín regulado 350 °C",      "intervention", true,  true),
        mk("tool_desolder",        "Bomba desoldadora",           "intervention", true,  true),
        mk("tool_solder_wick",     "Malla desoldadora",           "intervention", true,  true),
        mk("tool_hot_air",         "Estación de aire caliente",   "intervention", true,  true),
        mk("tool_tweezers",        "Pinza ESD de reemplazo",      "intervention", true,  true),
        mk("tool_wire_stripper",   "Puente / pelacables",         "intervention", true,  true),
        mk("tool_thermal_paste",   "Pasta térmica",               "intervention", true,  true),
        mk("tool_cleaner_ultra",   "Limpiador ultrasónico IPA",   "intervention", true,  true),
        mk("tool_crimper",         "Crimpadora de terminales",    "mechanical",   true,  false),
        mk("tool_magnifier",       "Lupa de inspección",          "diagnostic",   false, false),
    };
}

QVariantMap LabBridge::applyReworkTool(const QString& compId, const QString& toolId) {
    if (toolId == "tool_esd_strap") {
        setBenchReworkEsdConnected(true);
        return {
            {"ok", true},
            {"toolId", toolId},
            {"code", "esd_connected"},
            {"esdConnected", benchReworkEsdConnected()},
            {"message", QStringLiteral("Pulsera ESD virtual conectada al banco activo.")},
        };
    }

    if (toolId == "tool_ir_cam") {
        if (!m_output.ok || !m_output.dc.ok)
            return {{"ok", false}, {"code", "reading_unavailable"}, {"toolId", toolId}};
        if (!compId.isEmpty() && std::none_of(m_output.compDiags.begin(),m_output.compDiags.end(),
            [&](const auto& d) { return d.id == compId.toStdString(); }))
            return {{"ok", false}, {"code", "unknown_component"}, {"toolId", toolId}};
        QVariantList hotspots;
        QString hottestId;
        double maxTempC = m_state.sensorC;
        for (const auto& d : m_output.compDiags) {
            const double tC = std::isfinite(d.thermal.tempC) ? d.thermal.tempC : m_state.sensorC;
            if (tC > maxTempC) {
                maxTempC = tC;
                hottestId = QString::fromStdString(d.id);
            }
            hotspots.push_back(QVariantMap{
                {"compId", QString::fromStdString(d.id)},
                {"tempC", tC},
                {"powerW", d.thermal.powerW},
                {"overheated", d.thermal.hot},
            });
        }
        const double selTemp = compId.isEmpty() ? maxTempC : componentTemperatureC(m_output, compId.toStdString(), m_state.sensorC);
        return {
            {"ok", true},
            {"toolId", toolId},
            {"code", "ir_thermal_scan"},
            {"metadataOnly", true},
            {"compId", compId},
            {"selectedTempC", selTemp},
            {"hotspotCompId", hottestId},
            {"hotspotTempC", maxTempC},
            {"ambientC", m_state.sensorC},
            {"components", hotspots},
        };
    }

    const std::string key = compId.toStdString();
    lab::BenchComp* target = nullptr;
    for (auto& c : m_state.comps) {
        if (c.id == key) { target = &c; break; }
    }
    if (!target) {
        return {{"ok", false}, {"code", "unknown_component"},
                {"error", QStringLiteral("Componente no encontrado en la mesa: ") + compId}};
    }

    if (toolId == "tool_microscope_3x" || toolId == "tool_magnifier") {
        return {
            {"ok", true},
            {"toolId", toolId},
            {"code", "optical_inspection"},
            {"metadataOnly", true},
            {"compId", compId},
            {"kind", QString::fromStdString(target->kind)},
            {"subtype", QString::fromStdString(target->subtype)},
            {"nominal", target->nominal},
            {"actual", target->actual},
            {"pinA", QString::fromStdString(target->a)},
            {"pinB", QString::fromStdString(target->b)},
            {"pinADisconnected", target->pinADisconnected},
            {"pinBDisconnected", target->pinBDisconnected},
            {"failure", QString::fromStdString(target->failure)},
            {"tempC", componentTemperatureC(m_output, key, m_state.sensorC)},
            {"magnification", toolId == "tool_microscope_3x" ? 3.0 : 2.0},
        };
    }

    if (toolId == "tool_multimeter_cont") {
        return diagnoseBenchComponentFault(compId, QStringLiteral("probe_continuity"));
    }

    auto benchEnergized = [&]() {
        return (m_state.psu.on && (m_state.psu.ch1On || m_state.psu.ch2On)) ||
               (m_state.genPower && (m_state.gen.on || m_state.gen2.on));
    };

    if (toolId == "tool_flux_pen") {
        if (benchEnergized()) {
            return {{"ok", false}, {"code", "bench_energized"}, {"toolId", toolId},
                    {"error", QStringLiteral("Apague fuente y generador antes de aplicar flux.")}};
        }
        if (!benchReworkEsdConnected()) {
            return {{"ok", false}, {"code", "esd_disconnected"}, {"toolId", toolId},
                    {"error", QStringLiteral("Conecte primero la pulsera ESD virtual.")}};
        }
        return {{"ok", true}, {"code", "flux_applied"}, {"toolId", toolId},
                {"preparationOnly", true}, {"compId", compId},
                {"message", QStringLiteral("Flux RMA aplicado sobre pads de ") + compId}};
    }

    if (toolId == "tool_iron" && target->failure == "fault_cold_solder") {
        auto result = repairBenchComponentFault(compId, QStringLiteral("solder_joint"));
        result["toolId"] = toolId;
        return result;
    }

    if ((toolId == "tool_solder_wick" || toolId == "tool_desolder") && target->failure == "fault_solder_bridge") {
        if (benchEnergized()) {
            return {{"ok", false}, {"code", "bench_energized"}, {"toolId", toolId},
                    {"error", QStringLiteral("Apague fuente y generador antes de desoldar.")}};
        }
        if (!benchReworkEsdConnected()) {
            return {{"ok", false}, {"code", "esd_disconnected"}, {"toolId", toolId},
                    {"error", QStringLiteral("Conecte primero la pulsera ESD virtual.")}};
        }
        auto result = repairBenchComponentFault(compId, QStringLiteral("desolder_wick"));
        result["toolId"] = toolId;
        return result;
    }

    if ((toolId == "tool_tweezers" || toolId == "tool_hot_air") && !target->failure.empty() &&
        target->failure != "fault_cold_solder" && target->failure != "fault_solder_bridge") {
        if (benchEnergized()) {
            return {{"ok", false}, {"code", "bench_energized"}, {"toolId", toolId},
                    {"error", QStringLiteral("Apague fuente y generador antes de reemplazar el componente.")}};
        }
        if (!benchReworkEsdConnected()) {
            return {{"ok", false}, {"code", "esd_disconnected"}, {"toolId", toolId},
                    {"error", QStringLiteral("Conecte primero la pulsera ESD virtual.")}};
        }
        auto result = repairBenchComponentFault(compId, QStringLiteral("replace_component"));
        result["toolId"] = toolId;
        return result;
    }

    return {{"ok", false}, {"code", "unsupported_rework_tool"}, {"toolId", toolId},
            {"error", QStringLiteral("Herramienta o avería no implementada en este piloto.")}};
}

} // namespace lab3d
