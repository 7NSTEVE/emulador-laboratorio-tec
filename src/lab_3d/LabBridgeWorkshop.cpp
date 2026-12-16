#include "LabBridge.h"
#include "../breadboard_verify.h"
#include "../mcu/arduino_uno.h"

#include <QByteArray>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>

namespace {

constexpr std::size_t kWorkshopFlashBytes = 1024;
constexpr qsizetype kWorkshopMaxText = 64 * 1024;

QVariantMap workshopProgramImage(const QString& intelHex) {
    if (intelHex.size() > kWorkshopMaxText)
        return {{"ok", false}, {"error", QStringLiteral("El HEX excede 64 KiB de texto")}, {"count", 0}};

    // Reuse the real AVR Intel HEX loader, but never touch or run the main bench's MCU.
    lab::mcu::AvrCore fixture;
    std::string error;
    if (!fixture.loadIntelHex(intelHex.toUtf8().toStdString(), error))
        return {{"ok", false}, {"error", QString::fromStdString(error)}, {"count", 0}};
    if (fixture.programBytes == 0 || fixture.programBytes > kWorkshopFlashBytes)
        return {{"ok", false}, {"error", QStringLiteral("La placa virtual admite una imagen de 1 a 1024 bytes")}, {"count", 0}};

    QByteArray readback(kWorkshopFlashBytes, '\0');
    for (std::size_t i = 0; i < kWorkshopFlashBytes; ++i) {
        const auto word = fixture.flash[i / 2];
        readback[qsizetype(i)] = static_cast<char>((word >> ((i % 2) * 8)) & 0xffu);
    }
    return {{"ok", true}, {"error", QString{}}, {"count", int(fixture.programBytes)},
            {"flash", QString::fromLatin1(readback.toHex())},
            {"preview", QString::fromLatin1(readback.left(8).toHex(' ')).toUpper()}};
}

struct FaultEntry {
    QString id;
    QString name;
    QString domain;
    QString physicalEffect;
    QStringList repairActions;
};

QVector<FaultEntry> loadFaultTaxonomy() {
    QVector<FaultEntry> out;
    QStringList candidates;
    const QString appDir = QCoreApplication::applicationDirPath();
    if (!appDir.isEmpty()) {
        candidates << QDir(appDir).filePath("data/catalog/fault_taxonomy_v4.json")
                   << QDir(appDir).filePath("../data/catalog/fault_taxonomy_v4.json");
    }
    candidates << QStringLiteral("data/catalog/fault_taxonomy_v4.json");

    QByteArray raw;
    for (const QString& path : candidates) {
        QFile f(path);
        if (f.exists() && f.open(QIODevice::ReadOnly)) {
            raw = f.readAll();
            break;
        }
    }
    if (!raw.isEmpty()) {
        const auto doc = QJsonDocument::fromJson(raw);
        if (doc.isObject()) {
            const auto modes = doc.object().value("faultModes").toArray();
            for (const auto& v : modes) {
                const auto o = v.toObject();
                FaultEntry e;
                e.id = o.value("id").toString();
                e.name = o.value("name").toString();
                e.domain = o.value("domain").toString();
                e.physicalEffect = o.value("physicalEffect").toString();
                for (const auto& act : o.value("repairActions").toArray()) {
                    e.repairActions.push_back(act.toString());
                }
                if (!e.id.isEmpty()) out.push_back(std::move(e));
            }
        }
    }
    if (out.isEmpty()) {
        // Minimal built-in fallback mirroring data/catalog/fault_taxonomy_v4.json
        out = {
            {"fault_resistor_burned", "Resistencia quemada", "passive", "Circuito abierto por sobrecarga termica", {"desolder_joint", "replace_component", "solder_joint"}},
            {"fault_capacitor_damaged", "Capacitor danado (ESR alta / fuga)", "passive", "ESR x15 y resistencia de fuga paralela 500 Ohm", {"desolder_joint", "replace_component", "solder_joint"}},
            {"fault_transistor_failed", "Transistor averiado (corto C-E)", "semiconductor", "Corto interno C-E / D-S de baja impedancia", {"hot_air_rework", "replace_component", "solder_joint"}},
            {"fault_fuse_blown", "Fusible abierto", "protection", "Interrupcion enclavada del circuito", {"replace_component"}},
            {"fault_cold_solder", "Soldadura fria", "interconnect", "Resistencia serie elevada (+47 Ohm)", {"apply_flux", "solder_joint"}},
            {"fault_broken_trace", "Pista PCB partida", "pcb", "Circuito abierto en la conexion", {"bridge_jumper_wire", "solder_joint"}},
            {"fault_solder_bridge", "Puente de soldadura", "pcb", "Cortocircuito de 0.08 Ohm entre terminales", {"desolder_wick", "probe_continuity"}},
            {"fault_mosfet_overheat", "MOSFET sobrecalentado", "semiconductor", "Fallo termico en corto D-S (0.15 Ohm)", {"hot_air_rework", "replace_component", "apply_thermal_paste"}},
            {"fault_esd_damage", "Descarga electrostatica (ESD)", "semiconductor", "Fuga de compuerta/entrada (2.2 kOhm)", {"esd_mat_ground", "replace_component"}},
            {"fault_reverse_polarity", "Polaridad invertida", "power", "Venteo/apertura por polaridad inversa", {"replace_component"}},
        };
    }
    return out;
}

bool faultRecommendedForKind(const QString& faultId, const std::string& kind) {
    // Interconnect/PCB/EMI faults apply to ANY component on the bench
    if (faultId == "fault_cold_solder" || faultId == "fault_solder_bridge" ||
        faultId == "fault_broken_trace" || faultId == "fault_emi_noise") {
        return true;
    }
    if (kind == "R" || kind == "POT" || kind == "NTC" || kind == "LDR") {
        return faultId == "fault_resistor_burned";
    }
    if (kind == "C" || kind == "CP") {
        return faultId == "fault_capacitor_damaged" || faultId == "fault_reverse_polarity";
    }
    if (kind == "FUSE") {
        return faultId == "fault_fuse_blown";
    }
    if (kind == "BJT_NPN" || kind == "BJT_PNP" || kind == "SCR" || kind == "TRIAC" || kind == "IGBT") {
        return faultId == "fault_transistor_failed" || faultId == "fault_esd_damage";
    }
    if (kind == "NMOS" || kind == "PMOS") {
        return faultId == "fault_mosfet_overheat" || faultId == "fault_transistor_failed" || faultId == "fault_esd_damage";
    }
    if (kind == "D" || kind == "ZENER" || kind == "LED") {
        return faultId == "fault_reverse_polarity" || faultId == "fault_resistor_burned" || faultId == "fault_esd_damage";
    }
    if (kind == "L" || kind == "TRAFO") {
        return faultId == "fault_transformer_damaged";
    }
    if (kind == "OPAMP" || kind == "NE555" || kind == "LM3914" || kind == "GATE" || kind == "REGULATOR") {
        return faultId == "fault_esd_damage" || faultId == "fault_reverse_polarity" || faultId == "fault_transistor_failed";
    }
    return true;
}

QStringList requiredActionsForFault(const QVector<FaultEntry>& tax, const std::string& failureId) {
    const QString fid = QString::fromStdString(failureId);
    for (const auto& e : tax) {
        if (e.id == fid) return e.repairActions;
    }
    // Legacy short failure tags ("burned", "led_burned", "fuse_blown", "reverse", "overvoltage")
    return {QStringLiteral("replace_component")};
}

bool benchMayBeEnergized(const lab::LabBenchState& st) {
    // Conservative virtual interlock. Check both generator outputs and
    // decline a powered battery or external-drive bench, rather than merely
    // examining a channel's display or the scope's Run/Stop state.
    return st.psu.on || (st.genPower && (st.gen.on || st.gen2.on)) ||
           !st.externalPinVoltages.empty() ||
           std::any_of(st.comps.begin(),st.comps.end(),[](const auto& c) {
               return c.kind=="BATTERY" && c.nominal!=0.0;
           });
}

QVariantMap reworkError(const QString& code, const QString& message) {
    return {{"ok",false},{"code",code},{"error",message}};
}

} // namespace

namespace lab3d {

QVariantMap LabBridge::workshopProgramHex(const QString& intelHex) const {
    return workshopProgramImage(intelHex);
}

bool LabBridge::workshopVerifyHex(const QString& intelHex, const QString& flash) const {
    const auto loaded = workshopProgramImage(intelHex);
    return loaded.value("ok").toBool() && loaded.value("flash").toString() == flash;
}

QString LabBridge::workshopSampleHex() const {
    // 4 bytes at 0x0000: 0x34 0x12 0x78 0x56, checksum 0xE8, then EOF.
    return QStringLiteral(":0400000034127856E8\n:00000001FF");
}

QVariantList LabBridge::componentFaultCatalog(const QString& compId) const {
    const auto tax = loadFaultTaxonomy();
    const lab::BenchComp* target = nullptr;
    if (!compId.isEmpty()) {
        const std::string idStr = compId.toStdString();
        for (const auto& c : m_state.comps) {
            if (c.id == idStr) { target = &c; break; }
        }
    }
    QVariantList result;
    for (const auto& e : tax) {
        const bool recommended = !target || faultRecommendedForKind(e.id, target->kind);
        if (target && !recommended) continue;
        QVariantList acts;
        for (const auto& a : e.repairActions) acts.push_back(a);
        QVariantMap item;
        item["id"] = e.id;
        item["name"] = e.name;
        item["domain"] = e.domain;
        item["physicalEffect"] = e.physicalEffect;
        item["repairActions"] = acts;
        item["active"] = (target && QString::fromStdString(target->failure) == e.id);
        result.push_back(item);
    }
    return result;
}

QVariantMap LabBridge::injectBenchComponentFault(const QString& compId, const QString& faultMode) {
    const std::string idStr = compId.toStdString();
    lab::BenchComp* target = nullptr;
    for (auto& c : m_state.comps) {
        if (c.id == idStr) { target = &c; break; }
    }
    if (!target) {
        return {{"ok", false}, {"error", QStringLiteral("Componente no encontrado en la mesa: ") + compId}};
    }
    const auto tax = loadFaultTaxonomy();
    const FaultEntry* entry = nullptr;
    for (const auto& e : tax) {
        if (e.id == faultMode) { entry = &e; break; }
    }
    if (!entry) {
        return {{"ok", false}, {"error", QStringLiteral("Modo de avería desconocido: ") + faultMode}};
    }

    pushUndoSnapshot();
    target->failure = faultMode.toStdString();
    recompute(QStringLiteral("Avería inyectada en %1: %2").arg(compId, entry->name));

    int faultCount = 0;
    for (const auto& c : m_state.comps) {
        if (!c.failure.empty()) ++faultCount;
    }
    QVariantList acts;
    for (const auto& a : entry->repairActions) acts.push_back(a);
    return {
        {"ok", true},
        {"compId", compId},
        {"kind", QString::fromStdString(target->kind)},
        {"faultMode", faultMode},
        {"faultName", entry->name},
        {"requiredActions", acts},
        {"activeFaultCount", faultCount},
        {"dmmText", dmmText()},
        {"dmmRawV", m_output.dmmRawV},
        {"ch1Dc", m_output.ch1Dc},
        {"nodeMidVoltage", m_output.nodeMidVoltage},
        {"warnings", warningsList()}
    };
}

bool LabBridge::benchReworkEsdConnected() const {
    return !m_reworkEsdRevision.isEmpty() && m_reworkEsdRevision==schematicBenchRevision();
}

void LabBridge::setBenchReworkEsdConnected(bool attached) {
    const auto revision=attached ? schematicBenchRevision() : QString{};
    if (m_reworkEsdRevision==revision) return;
    m_reworkEsdRevision=revision;
    emit stateChanged();
}

QVariantMap LabBridge::diagnoseBenchComponentFault(const QString& compId, const QString& tool) const {
    const auto key=compId.toStdString();
    const auto part=std::find_if(m_state.comps.begin(),m_state.comps.end(),
                                 [&](const auto& c){ return c.id==key; });
    if (part==m_state.comps.end())
        return reworkError("unknown_component",QStringLiteral("No se encontró la pieza en la mesa."));
    if (tool!="probe_continuity")
        return reworkError("unsupported_tool",QStringLiteral("Este banco de diagnóstico sólo admite continuidad."));
    if (benchMayBeEnergized(m_state))
        return reworkError("bench_energized",QStringLiteral("Apague las salidas simuladas antes de medir continuidad."));
    const auto inBoard=[](const std::string& pin) {
        bool rail=false; int col=0,row=0;
        return lab::breadboard::verify_detail::decode(pin,rail,col,row);
    };
    if (!inBoard(part->a) || !inBoard(part->b) || part->pinADisconnected ||
        part->pinBDisconnected || !part->lifted.empty())
        return reworkError("unseated_contact",QStringLiteral("Se requieren dos patillas conectadas en la mesa."));
    // The solver loads the in-circuit branch through its normal GDM
    // continuity stamp. This virtual sample cannot recable the live meter,
    // consume undo/redo history, latch a fault or alter the selected part.
    auto sample=m_state;
    sample.dmm=lab::DmmState{};
    sample.dmm.mode="CONT";
    sample.dmm.probeR=part->a;
    sample.dmm.probeB=part->b;
    sample.solverBackend="mna";
    const auto reading=lab::solveBench(sample);
    if (!reading.ok || !reading.dc.ok || !reading.dc.converged || !reading.dmmConnected ||
        reading.dmmMain.overload || !std::isfinite(reading.dmmMain.value))
        return reworkError("reading_unavailable",QStringLiteral("Sin lectura válida de continuidad en el circuito montado."));
    return {{"ok",true},{"code","continuity"},{"compId",compId},
            {"ohms",reading.dmmMain.value},{"beep",reading.dmmMain.continuityBeep},
            {"pinA",QString::fromStdString(part->a)},{"pinB",QString::fromStdString(part->b)},
            {"inCircuit",true}};
}

QVariantMap LabBridge::repairBenchComponentFault(const QString& compId, const QString& repairAction) {
    const std::string idStr = compId.toStdString();
    lab::BenchComp* target = nullptr;
    for (auto& c : m_state.comps) {
        if (c.id == idStr) { target = &c; break; }
    }
    if (!target) {
        return {{"ok", false}, {"error", QStringLiteral("Componente no encontrado en la mesa: ") + compId}};
    }
    if (target->failure.empty()) {
        return {{"ok", false}, {"error", QStringLiteral("El componente no presenta ninguna avería activa: ") + compId}};
    }
    if (repairAction=="probe_continuity" || repairAction=="thermal_camera_scan")
        return reworkError("diagnostic_only",QStringLiteral("Un diagnóstico no repara una avería."));
    if (repairAction=="apply_flux" || repairAction=="esd_mat_ground")
        return reworkError("preparation_only",QStringLiteral("La preparación no repara la pieza por sí sola."));
    if (target->failure=="fault_cold_solder") {
        if (repairAction!="solder_joint")
            return reworkError("explicit_solder_required",QStringLiteral("Seleccione Resoldar la unión."));
        if (benchMayBeEnergized(m_state))
            return reworkError("bench_energized",QStringLiteral("Apague ambas salidas simuladas antes de resoldar."));
        if (!benchReworkEsdConnected())
            return reworkError("esd_disconnected",QStringLiteral("Conecte primero la pulsera ESD virtual en esta mesa."));
    }

    const auto tax = loadFaultTaxonomy();
    const QStringList allowed = requiredActionsForFault(tax, target->failure);
    if (!repairAction.isEmpty() && !allowed.contains(repairAction)) {
        QVariantList req;
        for (const auto& a : allowed) req.push_back(a);
        return {
            {"ok", false},
            {"error", QStringLiteral("Acción de reparación '%1' no corrige la avería '%2'")
                          .arg(repairAction, QString::fromStdString(target->failure))},
            {"requiredActions", req}
        };
    }

    if (!lab::canRepairBoardFaults(m_state))
        return reworkError("bench_energized",QStringLiteral("Apague las salidas simuladas antes de reparar el montaje."));
    const QString prevFault = QString::fromStdString(target->failure);
    pushUndoSnapshot();
    target->failure.clear();
    recompute(QStringLiteral("Componente %1 reparado (%2)")
                  .arg(compId, repairAction.isEmpty() ? QStringLiteral("reemplazo") : repairAction));

    int faultCount = 0;
    for (const auto& c : m_state.comps) {
        if (!c.failure.empty()) ++faultCount;
    }
    return {
        {"ok", true},
        {"compId", compId},
        {"previousFault", prevFault},
        {"repairAction", repairAction.isEmpty() ? allowed.value(0) : repairAction},
        {"activeFaultCount", faultCount},
        {"dmmText", dmmText()},
        {"dmmRawV", m_output.dmmRawV},
        {"ch1Dc", m_output.ch1Dc},
        {"nodeMidVoltage", m_output.nodeMidVoltage}
    };
}

QVariantList LabBridge::benchFaultedComponents() const {
    const auto tax = loadFaultTaxonomy();
    QVariantList out;
    for (const auto& c : m_state.comps) {
        if (c.failure.empty()) continue;
        QVariantList acts;
        for (const auto& a : requiredActionsForFault(tax, c.failure)) acts.push_back(a);
        out.push_back(QVariantMap{
            {"compId", QString::fromStdString(c.id)},
            {"kind", QString::fromStdString(c.kind)},
            {"failure", QString::fromStdString(c.failure)},
            {"requiredActions", acts}
        });
    }
    return out;
}

} // namespace lab3d
