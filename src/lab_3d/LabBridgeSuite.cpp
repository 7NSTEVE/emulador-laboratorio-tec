#include "LabBridge.h"
#include "ScreenRenderer.h"

#include "control/control_engine.h"
#include "control/plc_runtime.h"
#include "control/scada_bus.h"
#include "curriculum/software_compat.h"
#include "curriculum/tec_curriculum_catalog.h"
#include "curriculum/tec_resource_index.h"
#include "digital/fpga_toolchain.h"
#include "digital/vcd_parser.h"
#include "digital/verilog_runner.h"
#include "digital/vhdl_fpga.h"
#include "dsp/em_engine.h"
#include "dsp/signals_engine.h"
#include "dsp/trace_interval.h"
#include "electronics/ads1115_bpm.h"
#include "importers/cad_brep_step.h"
#include "importers/f3d_importer.h"
#include "mcu/arm_cortex_m.h"
#include "mcu/multi_arch_cpus.h"
#include "importers/ggb_importer.h"
#include "importers/matlab_subset.h"
#include "importers/ms14_importer.h"
#include "importers/ms14_writer.h"
#include "importers/pdsprj_importer.h"
#include "importers/pdsprj_writer.h"
// The importer exposes a data member named signals; keep the Qt macro out of this header.
#pragma push_macro("signals")
#undef signals
#include "importers/slx_importer.h"
#pragma pop_macro("signals")
#include "importers/stl_inspector.h"
#include "importers/universal_format_importers.h"
#include "project/interoperability_matrix.h"
#include "project/universal_project_ir.h"
#include "catalog/master_catalog_db.h"
#include "physics/em_fem_adaptive.h"
#include "physics/multidomain_engines.h"
#include "physics/quantum_tcad.h"
#include "ngspice_backend.h"
#include "schematics/pcb_impedance.h"

#include <QSet>
#include <QDesktopServices>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QUrl>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>

namespace lab3d {

QVariantMap LabBridge::scopeInterval(int channel, double startS, double endS) const {
    QVariantMap result{{"ok",false},{"channel",channel},{"unit",QStringLiteral("V")}};
    const auto fail=[&](const QString& error) {
        result["error"]=error;
        return result;
    };
    const auto& sc=m_state.scope;
    if (firmwareLive() || !gdsPower()) return fail(QStringLiteral("No hay una captura de tensión virtual disponible."));
    if (!sc.run || sc.singleArmed)
        return fail(QStringLiteral("Para este análisis se requiere una captura virtual en RUN."));
    if (sc.xyMode || (sc.acqMode!=0 && sc.acqMode!=3))
        return fail(QStringLiteral("Use una traza temporal en modo Muestra o Alta resolución."));
    if (const auto error=lab::acVoltageProbeError(sc,channel)) return fail(QString::fromUtf8(error));
    if ((channel==1 ? sc.gnd1 : sc.gnd2).empty())
        return fail(QStringLiteral("Conecte la referencia de la sonda de tensión."));
    const bool first=channel==1;
    const auto& acq=first ? m_output.ch1Acq : m_output.ch2Acq;
    if (!m_output.ok || !m_output.tr.ok || !(first ? m_output.ch1Connected : m_output.ch2Connected) ||
        acq.samples.size()<3 || !std::isfinite(acq.dt) || !(acq.dt>0.))
        return fail(QStringLiteral("El canal no tiene una captura utilizable."));
    if (acq.clipped || acq.aliased)
        return fail(QStringLiteral("La captura está recortada o submuestreada. Ajuste la escala y vuelva a medir."));
    result["recordEndS"]=double(acq.samples.size()-1)*acq.dt;
    result["dtS"]=acq.dt;
    const auto stats=lab::dsp::sampleInterval(acq.samples,acq.dt,startS,endS);
    using lab::dsp::IntervalError;
    switch (stats.error) {
    case IntervalError::None: break;
    case IntervalError::Bounds:
        return fail(QStringLiteral("El intervalo debe estar dentro de la captura y terminar después de su inicio."));
    case IntervalError::SampleCount:
        return fail(QStringLiteral("Seleccione un intervalo con al menos tres muestras originales."));
    default: return fail(QStringLiteral("La captura no contiene muestras numéricas válidas para ese intervalo."));
    }
    result["ok"]=true;
    result["error"]=QString{};
    result["startS"]=startS;
    result["endS"]=endS;
    result["meanV"]=stats.mean;
    result["rmsV"]=stats.rms;
    result["acRmsV"]=stats.rmsAc;
    result["sampleCount"]=static_cast<qulonglong>(stats.sampleCount);
    return result;
}

namespace {

namespace fs = std::filesystem;

fs::path toFsPath(const QString& pathOrUrl) {
    QString local = pathOrUrl.startsWith("file:") ? QUrl(pathOrUrl).toLocalFile() : pathOrUrl;
    const QByteArray u8 = local.toUtf8();
    return fs::path(std::u8string(reinterpret_cast<const char8_t*>(u8.constData()),
                                  static_cast<std::size_t>(u8.size())));
}

QVariantMap jsonToMap(const std::string& jsonText) {
    return QJsonDocument::fromJson(QByteArray::fromStdString(jsonText)).object().toVariantMap();
}

QVariantList jsonToList(const std::string& jsonText) {
    return QJsonDocument::fromJson(QByteArray::fromStdString(jsonText)).array().toVariantList();
}

bool parseCoeffList(const QString& s, std::vector<double>& out) {
    QString cleaned = s.trimmed();
    if (cleaned.isEmpty()) {
        // Omitir el campo conserva el valor predeterminado del análisis.
        out.clear();
        return true;
    }
    if (cleaned.front() == '[' || cleaned.back() == ']') {
        if (cleaned.front() != '[' || cleaned.back() != ']') return false;
        cleaned = cleaned.mid(1, cleaned.size() - 2);
    }
    if (cleaned.contains('[') || cleaned.contains(']')) return false;

    std::vector<double> values;
    cleaned.replace(';', ',');
    for (const QString& part : cleaned.split(',', Qt::KeepEmptyParts)) {
        const auto tokens = part.simplified().split(' ', Qt::SkipEmptyParts);
        if (tokens.isEmpty()) return false;
        for (const QString& token : tokens) {
            bool ok = false;
            const double value = token.toDouble(&ok);
            if (!ok || !std::isfinite(value)) return false;
            values.push_back(value);
        }
    }
    if (values.empty()) return false;
    out = std::move(values);
    return true;
}

QVariantMap vcdTraceToVariant(const lab::digital::VcdTrace& tr) {
    QVariantMap out;
    out["ok"] = true;
    out["timescale"] = QString::fromStdString(tr.timescale);
    out["endTime"] = static_cast<qulonglong>(tr.endTime);
    // A preview is not an acquisition. Preserve the first omitted timestamp
    // so a renderer never extends the last loaded value beyond its validity.
    constexpr std::size_t maxPerChannel = 4096;
    std::size_t remaining = 65536;
    bool anyTruncated = false;
    QVariantList chs;
    for (const auto& sig : tr.channels) {
        QVariantMap sm;
        sm["name"] = QString::fromStdString(sig.name);
        sm["width"] = static_cast<int>(sig.width);
        sm["type"] = QString::fromStdString(sig.type);
        sm["range"] = QString::fromStdString(sig.range);
        sm["changeCount"] = static_cast<qulonglong>(sig.changes.size());
        QVariantList chg;
        const auto limit = std::min({sig.changes.size(), maxPerChannel, remaining});
        remaining -= limit;
        const bool truncated = limit < sig.changes.size();
        sm["truncated"] = truncated;
        if (truncated) {
            anyTruncated = true;
            sm["validUntil"] = static_cast<qulonglong>(sig.changes[limit].time);
        }
        chg.reserve(static_cast<qsizetype>(limit));
        for (std::size_t i = 0; i < limit; ++i) {
            QVariantMap cm;
            cm["t"] = static_cast<qulonglong>(sig.changes[i].time);
            cm["v"] = QString::fromStdString(sig.changes[i].value);
            chg.append(cm);
        }
        sm["changes"] = chg;
        chs.append(sm);
    }
    out["channels"] = chs;
    out["channelCount"] = static_cast<int>(tr.channels.size());
    out["truncated"] = anyTruncated;
    return out;
}

const char* presetRiscvSource(const QString& preset) {
    if (preset == "factorial") {
        return
            ".text\n"
            "main:\n"
            "  li a0, 5\n"
            "  li t0, 1\n"
            "loop:\n"
            "  ble a0, zero, done\n"
            "  mul t0, t0, a0\n"
            "  addi a0, a0, -1\n"
            "  j loop\n"
            "done:\n"
            "  mv a0, t0\n"
            "  li a7, 1\n"
            "  ecall\n"
            "  li a7, 10\n"
            "  ecall\n";
    }
    if (preset == "sum_array") {
        return
            ".data\n"
            "arr: .word 3, 7, 11, 15, 21\n"
            ".text\n"
            "main:\n"
            "  la t0, arr\n"
            "  li t1, 5\n"
            "  li t2, 0\n"
            "loop:\n"
            "  beq t1, zero, end\n"
            "  lw t3, 0(t0)\n"
            "  add t2, t2, t3\n"
            "  addi t0, t0, 4\n"
            "  addi t1, t1, -1\n"
            "  j loop\n"
            "end:\n"
            "  mv a0, t2\n"
            "  li a7, 1\n"
            "  ecall\n"
            "  li a7, 10\n"
            "  ecall\n";
    }
    // fibonacci por defecto: fib(7) = 13
    return
        ".text\n"
        "main:\n"
        "  li t0, 7\n"
        "  li t1, 0\n"
        "  li t2, 1\n"
        "fib_loop:\n"
        "  beq t0, zero, done\n"
        "  add t3, t1, t2\n"
        "  mv t1, t2\n"
        "  mv t2, t3\n"
        "  addi t0, t0, -1\n"
        "  j fib_loop\n"
        "done:\n"
        "  mv a0, t1\n"
        "  li a7, 1\n"
        "  ecall\n"
        "  li a7, 10\n"
        "  ecall\n";
}

const char* presetVerilogSource(const QString& preset) {
    if (preset == "multiplier") {
        return
            "`timescale 1ns/1ps\n"
            "module multiplier(input [31:0] a, input [31:0] b, output [63:0] p);\n"
            "  assign p = a * b;\n"
            "endmodule\n"
            "module tb;\n"
            "  reg [31:0] a, b;\n"
            "  wire [63:0] p;\n"
            "  multiplier dut(.a(a), .b(b), .p(p));\n"
            "  initial begin\n"
            "    $dumpfile(\"multiplier.vcd\"); $dumpvars(0, tb);\n"
            "    a = 32'd13; b = 32'd19; #10; $display(\"p=%d\", p);\n"
            "    a = 32'd1000; b = 32'd2500; #10; $display(\"p=%d\", p);\n"
            "    a = 32'd100000; b = 32'd100000; #10; $display(\"p=%d\", p);\n"
            "    $finish;\n"
            "  end\n"
            "endmodule\n";
    }
    return
        "`timescale 1ns/1ps\n"
        "module suma(input [3:0] a, input [3:0] b, output [4:0] y);\n"
        "  assign y = a + b;\n"
        "endmodule\n"
        "module tb;\n"
        "  reg clk;\n"
        "  reg [3:0] a, b;\n"
        "  wire [4:0] y;\n"
        "  suma dut(.a(a), .b(b), .y(y));\n"
        "  initial begin clk = 0; end\n"
        "  always #5 clk = ~clk;\n"
        "  initial begin\n"
        "    $dumpfile(\"suma.vcd\"); $dumpvars(0, tb);\n"
        "    a = 4'd3; b = 4'd5; #10; $display(\"3+5=%d\", y);\n"
        "    a = 4'd9; b = 4'd6; #10; $display(\"9+6=%d\", y);\n"
        "    a = 4'd15; b = 4'd15; #10; $display(\"15+15=%d\", y);\n"
        "    #10; $finish;\n"
        "  end\n"
        "endmodule\n";
}

} // namespace

// ============================================================================
// Currículo 9 Áreas + Índice Solo Lectura Drive TEC + Matriz 08 Software
// ============================================================================

void LabBridge::ensureCurriculumIndexLoaded() {
    if (m_resourceIndexLoaded) return;
    m_resourceIndexLoaded = true;
    const auto root = lab::curriculum::TecResourceIndex::discoverDriveRoot();
    if (root.has_value()) {
        m_resourceIndex.load(*root);
    }
    emit curriculumChanged();
}

QVariantList LabBridge::tecAreasModel() const {
    const auto doc = QJsonDocument::fromJson(QByteArray::fromStdString(lab::curriculum::tecAreasToJson()));
    QVariantList areas = doc.object().value("areas").toArray().toVariantList();
    const auto& sum = m_resourceIndex.summary();
    for (auto& item : areas) {
        QVariantMap m = item.toMap();
        const std::string code = m.value("code").toString().toStdString();
        const auto exps = lab::curriculum::listCurriculumByArea(code);
        m["practiceCount"] = static_cast<int>(exps.size());
        QVariantList practiceCourses;
        QSet<QString> seenCourses;
        for (const auto& ex : exps) {
            const QString key = QString::fromStdString(ex.courseCode);
            if (key.isEmpty() || seenCourses.contains(key)) continue;
            seenCourses.insert(key);
            practiceCourses.append(QVariantMap{
                {"code", key}, {"label", QString::fromStdString(ex.courseName)}});
        }
        m["practiceCourses"] = practiceCourses;
        if (sum.available && sum.areas.contains(code)) {
            const auto& st = sum.areas.at(code);
            m["fileCount"] = st.fileCount;
            m["localFileCount"] = st.localFileCount;
            m["technicalQueueCount"] = st.technicalQueueCount;
        } else {
            m["fileCount"] = 0;
            m["localFileCount"] = 0;
            m["technicalQueueCount"] = 0;
        }
        if (code == "07" && m.value("fileCount").toInt() == 0) {
            m["statusNote"] = QStringLiteral("0 archivos locales (pendiente de carga en Drive)");
        }
        item = m;
    }
    return areas;
}

QVariantList LabBridge::tecCurriculumPracticesModel() const {
    const std::string areaFilter = (m_activeAreaCode.isEmpty() || m_activeAreaCode == "ALL")
                                       ? std::string{}
                                       : m_activeAreaCode.toStdString();
    const auto doc = QJsonDocument::fromJson(QByteArray::fromStdString(
        lab::curriculum::tecCurriculumToJson(areaFilter)));
    QVariantList all = doc.object().value("experiments").toArray().toVariantList();
    if (m_activeCourseCode.isEmpty() || m_activeCourseCode == "ALL") return all;

    QVariantList filtered;
    for (const auto& v : all) {
        const auto m = v.toMap();
        if (m.value("courseCode").toString().compare(m_activeCourseCode, Qt::CaseInsensitive) == 0 ||
            m.value("courseName").toString().compare(m_activeCourseCode, Qt::CaseInsensitive) == 0) {
            filtered.append(m);
        }
    }
    return filtered;
}

QVariantList LabBridge::tecResourceCourses() const {
    if (!m_resourceIndexLoaded || !m_resourceIndex.summary().available) return {};
    using Index = lab::curriculum::TecResourceIndex;
    const bool all = m_activeAreaCode.isEmpty() || m_activeAreaCode == "ALL";
    const auto area = m_activeAreaCode.toStdString();
    std::map<QString, QVariantMap> indexed;
    for (const auto& entry : m_resourceIndex.entries()) {
        if (entry.isFolder || entry.curso.empty() || (!all && entry.areaCode != area)) continue;
        const auto title = QString::fromStdString(entry.curso).normalized(QString::NormalizationForm_C).trimmed();
        if (title.isEmpty()) continue;
        const auto key = title.toCaseFolded();
        if (indexed.contains(key)) continue;
        // Modelo local: no incluir rutas ni nombres de archivos, ni usarlo en respuestas MCP.
        const bool looksLikePath = title.contains('\\') || title.startsWith('/') || title.contains(":/");
        const auto alias = QString::fromStdString(Index::publicResourceName(entry.curso));
        const auto label = QString::fromStdString(Index::sanitizeDisplayName(title.toStdString()));
        indexed.emplace(key, QVariantMap{{"code", looksLikePath || key == "all" ? alias : title},
                                         {"label", looksLikePath ? alias : label}});
    }
    QVariantList list;
    list.reserve(static_cast<int>(indexed.size()));
    for (const auto& [_, course] : indexed) list.append(course);
    return list;
}

QVariantList LabBridge::tecResourcesModel() const {
    if (!m_resourceIndexLoaded || !m_resourceIndex.summary().available) return {};
    const std::string area = (m_activeAreaCode.isEmpty() || m_activeAreaCode == "ALL")
                                 ? std::string{}
                                 : m_activeAreaCode.toStdString();
    const auto items = m_resourceIndex.query(area, m_activeResourceCourse.toStdString(), m_resourceExtFilter.toStdString(),
                                             m_resourceSearchQuery.toStdString(), false, 120);
    QVariantList list;
    list.reserve(static_cast<int>(items.size()));
    for (const auto& e : items) {
        QVariantMap m;
        // La etiqueta de documentos no expone nombres de estudiantes en capturas.
        using Index = lab::curriculum::TecResourceIndex;
        const auto localLabel = Index::sanitizeDisplayName(e.nombreNfc);
        m["name"] = QString::fromStdString(e.inTechnicalQueue && localLabel == e.nombreNfc
                                               ? localLabel : Index::publicResourceName(e.rutaNfc));
        m["areaCode"] = QString::fromStdString(e.areaCode);
        m["areaName"] = QString::fromStdString(e.areaName);
        m["curso"] = QString::fromStdString(e.curso);
        m["extension"] = QString::fromStdString(e.extension);
        m["sha256Catalog"] = QString::fromStdString(e.sha256Catalog);
        m["existsOnDisk"] = e.existsOnDisk;
        m["resolvedDiskPath"] = QString::fromStdString(e.resolvedDiskPath);
        list.append(m);
    }
    return list;
}

QVariantMap LabBridge::tecDriveSummary() const {
    return jsonToMap(m_resourceIndex.summaryToJson());
}

QVariantList LabBridge::softwareCompatModel() const {
    const auto doc = QJsonDocument::fromJson(QByteArray::fromStdString(lab::curriculum::softwareCompatToJson()));
    return doc.object().value("software").toArray().toVariantList();
}

void LabBridge::selectTecArea(const QString& areaCode) {
    if (m_activeAreaCode == areaCode) return;
    m_activeAreaCode = areaCode.isEmpty() ? QStringLiteral("ALL") : areaCode;
    m_activeCourseCode = QStringLiteral("ALL");
    m_activeResourceCourse = QStringLiteral("ALL");
    ensureCurriculumIndexLoaded();
    emit curriculumChanged();
}

void LabBridge::selectTecCourse(const QString& courseCode) {
    m_activeCourseCode = courseCode.isEmpty() ? QStringLiteral("ALL") : courseCode;
    emit curriculumChanged();
}

void LabBridge::selectTecResourceCourse(const QString& course) {
    const auto candidate = course.trimmed();
    const auto selected = candidate.isEmpty() ? QStringLiteral("ALL") : candidate;
    if (m_activeResourceCourse == selected) return;
    m_activeResourceCourse = selected;
    emit curriculumChanged();
}

void LabBridge::rescanTecDrive() {
    m_resourceIndexLoaded = true;
    const auto root = lab::curriculum::TecResourceIndex::discoverDriveRoot();
    if (root && m_resourceIndex.load(*root)) {
        const auto& summary = m_resourceIndex.summary();
        m_notice = QStringLiteral("Índice reescaneado: %1 archivos locales, %2 en Área 07")
                       .arg(summary.localFileCount).arg(summary.areas.at("07").localFileCount);
    } else {
        m_resourceIndex = lab::curriculum::TecResourceIndex{};
        m_notice = QStringLiteral("Biblioteca local no detectada (modo autónomo activo)");
    }
    if (m_activeResourceCourse != "ALL") {
        const auto courses = tecResourceCourses();
        if (std::none_of(courses.cbegin(), courses.cend(), [&](const QVariant& item) {
            return item.toMap().value("code").toString() == m_activeResourceCourse;
        })) m_activeResourceCourse = QStringLiteral("ALL");
    }
    emit curriculumChanged();
    emit stateChanged();
}

void LabBridge::setResourceSearchQuery(const QString& query, const QString& extFilter) {
    m_resourceSearchQuery = query.trimmed();
    m_resourceExtFilter = extFilter.trimmed();
    ensureCurriculumIndexLoaded();
    emit curriculumChanged();
}

QVariantMap LabBridge::queryTecResourcesMap(const QString& areaCode, const QString& ext,
                                            const QString& query, int maxResults, const QString& courseCode) {
    ensureCurriculumIndexLoaded();
    const auto raw = m_resourceIndex.queryToJson(
        areaCode.toStdString(), courseCode.toStdString(), ext.toStdString(), query.toStdString(), false, true,
        static_cast<std::size_t>(std::clamp(maxResults, 1, 500)));
    QVariantMap out = jsonToMap(raw);
    out["summary"] = jsonToMap(m_resourceIndex.summaryToJson(true));
    return out;
}

bool LabBridge::openLocalDocument(const QString& filePath) {
    if (filePath.trimmed().isEmpty()) return false;
    QString local = filePath.startsWith("file:") ? QUrl(filePath).toLocalFile() : filePath;
    const QFileInfo doc(local);
    const QString ext = doc.suffix().toLower();
    if (!doc.isFile() || (ext != "pdf" && ext != "docx" && ext != "pptx" && ext != "xlsx")) {
        m_notice = QStringLiteral("Documento local no disponible en el visor.");
        emit stateChanged();
        return false;
    }
    const bool opened = QDesktopServices::openUrl(QUrl::fromLocalFile(local));
    m_notice = opened ? QStringLiteral("Documento enviado al visor del sistema")
                      : QStringLiteral("No se pudo abrir el documento en el visor del sistema");
    emit stateChanged();
    return opened;
}

QVariantMap LabBridge::importTecFile(const QString& requestedPath) {
    using Index = lab::curriculum::TecResourceIndex;
    ensureCurriculumIndexLoaded();
    // La consulta pública entrega un alias; sólo el índice local lo resuelve.
    QString filePathOrUrl = requestedPath.startsWith("file:") ? QUrl(requestedPath).toLocalFile() : requestedPath;
    if (!QFileInfo(filePathOrUrl).isAbsolute()) {
        if (const auto resolved = m_resourceIndex.resolveOnDisk(filePathOrUrl.toStdString())) {
            const auto u8 = resolved->u8string();
            filePathOrUrl = QString::fromUtf8(reinterpret_cast<const char*>(u8.data()), qsizetype(u8.size()));
        }
    }
    filePathOrUrl = QFileInfo(filePathOrUrl).absoluteFilePath();
    const fs::path p = toFsPath(filePathOrUrl);
    const QString ext = QFileInfo(filePathOrUrl).suffix().toLower();
    QVariantMap rep;
    const auto prov = m_resourceIndex.computeProvenance(filePathOrUrl.toStdString());
    if (!prov) {
        m_notice = QStringLiteral("No se pudo verificar el archivo local antes de importarlo.");
        m_lastImportReport = QVariantMap{{"ok", false}, {"error", m_notice}};
        emit curriculumChanged();
        emit stateChanged();
        return m_lastImportReport;
    }

    if (ext == "ms14") {
        const auto ms = lab::importers::importMs14(p);
        rep["ok"] = ms.ok;
        rep["error"] = QString::fromStdString(ms.error);
        rep["sha256"] = QString::fromStdString(ms.sha256);
        rep["xmlBytes"] = static_cast<qulonglong>(ms.xmlBytes);
        rep["componentCount"] = static_cast<int>(ms.components.size());
        rep["mappedCount"] = static_cast<int>(ms.mapped.size());
        rep["unsupportedCount"] = static_cast<int>(ms.unsupported.size());
        rep["hasSpice"] = !ms.spice.empty();
        rep["hasKicadSch"] = !ms.kicadSch.empty();
        if (ms.ok && !ms.bench.comps.empty()) {
            pushUndoSnapshot();
            const bool meterFuseOpen = fuseOpen();
            const bool auxFuse = dmm2FuseOpen(), auxInstalled = dmm2Installed();
            m_state = ms.bench;
            m_state.dmm.fuseOpen = meterFuseOpen || m_state.dmm.fuseOpen;
            m_state.dmm2.fuseOpen = auxFuse || m_state.dmm2.fuseOpen;
            m_state.dmm2.installed = auxInstalled || m_state.dmm2.installed;
            resetPanelState();
            recompute("Circuito Multisim .ms14 importado (" + QString::number(ms.mapped.size()) + " componentes)");
        }
    } else if (ext == "pdsprj") {
        const auto pd = lab::importers::importPdsprj(p);
        rep = jsonToMap(lab::importers::pdsprjJson(p));
        if (pd.ok && !pd.twinVcdPreview.empty()) {
            m_hdlVcdMap = vcdTraceToVariant(lab::digital::parseVcd(pd.twinVcdPreview));
            m_hdlVcdMap["source"] = QString::fromStdString(pd.twinTitle);
            emit digitalChanged();
        }
    } else if (ext == "slx") {
        rep = runSlxSimulation(filePathOrUrl);
    } else if (ext == "m") {
        rep = runMatlabScript(filePathOrUrl, false);
    } else if (ext == "v") {
        rep = verilogSimulate(filePathOrUrl);
    } else if (ext == "vcd") {
        rep = vcdInspectFile(filePathOrUrl);
    } else if (ext == "asm" || ext == "s") {
        rep = riscvLoadProgram(filePathOrUrl);
        if (rep.value("ok").toBool()) {
            if (!m_riscv.program().empty()) {
                rep = riscvRun(50000);
            } else {
                rep["ok"] = false;
                rep["error"] = QStringLiteral("El archivo no contiene instrucciones RISC-V.");
                m_riscvStateMap = rep;
                emit digitalChanged();
            }
        }
        rep.remove("source"); // El texto permanece en el editor local, no en el informe.
    } else if (ext == "ino" || ext == "pde") {
        std::ifstream ifs(p);
        if (ifs) {
            std::ostringstream ss;
            ss << ifs.rdbuf();
            rep = arduinoLoadSketch(QString::fromStdString(ss.str()));
        } else {
            rep["ok"] = false;
            rep["error"] = QStringLiteral("No se pudo abrir el archivo .ino/.pde");
        }
    } else if (ext == "ggb") {
        rep = inspectGgbFile(filePathOrUrl);
    } else if (ext == "stl") {
        rep = inspectStlFile(filePathOrUrl);
    } else if (ext == "f3d") {
        rep = jsonToMap(lab::importers::f3dDocumentToJson(lab::importers::inspectF3dFile(p)));
    } else if (ext == "s1p" || ext == "s2p" || ext == "s3p" || ext == "s4p" || ext == "snp") {
        rep = analyzeTouchstoneFile(filePathOrUrl);
    } else {
        rep = inspectUniversalProject(filePathOrUrl);
    }

    // Varios importadores sustituyen todo el mapa; adjuntar la procedencia al final.
    const auto alias = QString::fromStdString(Index::publicResourceName(prov->rutaNfc));
    QVariantMap source{{"areaCode", QString::fromStdString(prov->areaCode)},
                       {"ruta_nfc", QString::fromStdString(prov->rutaNfc)},
                       {"curso", QString::fromStdString(prov->curso)},
                       {"seccion", QString::fromStdString(prov->seccion)},
                       {"bytes", static_cast<qulonglong>(prov->bytes)},
                       {"sha256", QString::fromStdString(prov->sha256)},
                       {"timestamp_utc", QString::fromStdString(prov->timestampUtc)}};
    if (prov->catalogHashMatch.has_value()) source["catalogHashMatch"] = *prov->catalogHashMatch;
    rep["sha256"] = source.value("sha256");
    rep["extension"] = "." + ext;
    rep["path"] = alias;
    rep["provenance"] = source;
    m_lastImportReport = rep; // Procedencia completa local. La respuesta MCP no publica rutas.
    source["ruta_nfc"] = alias;
    source["curso"] = QString::fromStdString(Index::publicResourceName(prov->curso));
    source["seccion"] = QString::fromStdString(Index::publicResourceName(prov->seccion));
    rep["provenance"] = source;
    if (rep.contains("error")) {
        QString message = rep.value("error").toString();
        message.replace(filePathOrUrl, alias).replace(QFileInfo(filePathOrUrl).fileName(), alias);
        rep["error"] = message;
    }
    m_notice = rep.value("ok").toBool()
                   ? (QStringLiteral("Archivo importado: ") + alias)
                   : (QStringLiteral("Importación: ") + rep.value("error").toString());
    emit curriculumChanged();
    emit stateChanged();
    return rep;
}

// ============================================================================
// Análisis AC / Bode sobre protoboard real (MNA AC o ngspice .ac dec)
// ============================================================================

void LabBridge::setScopeBodeOverlay(bool on) {
    if (on && firmwareLive()) return; // The simulated overlay cannot replace a live firmware frame.
    if (on && (!m_lastAcSweep.ok || m_acBodeMap.value("benchRevision").toString() != schematicBenchRevision())) {
        // Preserve the original no-argument API for first use, but never silently
        // replace a failed/stale explicit measurement with the default trace.
        if (!m_acBodeMap.isEmpty()) return;
        runBenchAcSweep(10.0, 1e6, 20, false);
        if (!m_lastAcSweep.ok) return;
    }
    if (m_scopeBodeOverlay == on) return;
    m_scopeBodeOverlay = on;
    if (m_scopeTex && !firmwareLive()) {
        m_scopeTex->updateFromImage(paintScopeScreen(m_state, displayScopeOutput(), this));
    }
    ++m_tick;
    emit stateChanged();
}

QVariantMap LabBridge::runBenchAcSweep(double fStartHz, double fStopHz, int pointsPerDecade, bool useNgspice) {
    return runBenchAcSweepAt(fStartHz, fStopHz, pointsPerDecade, useNgspice, QStringLiteral("AUTO"));
}

QVariantMap LabBridge::runBenchAcSweepAt(double fStartHz, double fStopHz, int pointsPerDecade,
                                         bool useNgspice, const QString& target) {
    const double f0 = std::clamp(fStartHz, 0.1, 1e7);
    const double f1 = std::clamp(std::max(fStopHz, f0 * 10.0), 1.0, 1e8);
    const int ppd = std::clamp(pointsPerDecade, 5, 100);
    // Select a physical *node*, not a simulated meter indication. All gains
    // are referred to the same circuit reference, not the probe's black lead.
    const auto key = target.trimmed().toUpper();
    std::string ep;
    m_lastAcSweep = {};
    if (!std::isfinite(fStartHz) || !std::isfinite(fStopHz)) {
        m_lastAcSweep.error = "Frecuencias no finitas.";
    } else if (key == "CH1" || key == "CH2") {
        const bool one = key == "CH1";
        ep = one ? m_state.scope.tip1 : m_state.scope.tip2;
        if (const auto* why = lab::acVoltageProbeError(m_state.scope, one ? 1 : 2))
            m_lastAcSweep.error = why;
    } else if (key == "GDM") {
        ep = m_state.dmm.probeR;
    } else if (key != "AUTO") {
        m_lastAcSweep.error = "Punto de salida desconocido. Elija Auto, CH1, CH2 o GDM.";
    }
    if (m_lastAcSweep.error.empty() && key != "AUTO" && ep.empty())
        m_lastAcSweep.error = "La punta elegida está desconectada. Conéctela o elija otra salida.";
    lab::BenchAcProvenance provenance;
    if (m_lastAcSweep.error.empty())
        m_lastAcSweep = lab::solveBenchAC(m_state, f0, f1, ppd, ep, useNgspice, &provenance);

    QVariantMap out;
    out["ok"] = m_lastAcSweep.ok;
    out["error"] = QString::fromStdString(m_lastAcSweep.error);
    out["backend"] = QString::fromStdString(provenance.backend);
    out["requestedBackend"] = useNgspice ? QStringLiteral("ngspice") : QStringLiteral("mna_ac");
    out["fallbackReason"] = QString::fromStdString(provenance.fallbackReason);
    out["sourceId"] = QString::fromStdString(provenance.sourceId);
    out["target"] = key;
    if (key == "AUTO" && m_lastAcSweep.ok) {
        const auto& s = m_state.scope;
        if (!lab::acVoltageProbeError(s, 2) && provenance.outputEndpoint == s.tip2)
            out["resolvedTarget"] = QStringLiteral("CH2");
        else if (!lab::acVoltageProbeError(s, 1) && provenance.outputEndpoint == s.tip1)
            out["resolvedTarget"] = QStringLiteral("CH1");
        else if (!m_state.dmm.probeR.empty() && provenance.outputEndpoint == m_state.dmm.probeR)
            out["resolvedTarget"] = QStringLiteral("GDM +");
    }
    out["outputEndpoint"] = QString::fromStdString(provenance.outputEndpoint);
    out["outputLabel"] = QString::fromStdString(lab::endpointLabel(provenance.outputEndpoint));
    out["referenceNode"] = QString::fromStdString(provenance.referenceNode);
    out["benchRevision"] = schematicBenchRevision();
    out["sweepId"] = m_acBodeMap.value("sweepId").toULongLong() + 1;
    out["startHz"] = f0;
    out["stopHz"] = f1;
    out["pointsPerDecade"] = ppd;
    out["cutoffMinus3DbHz"] = m_lastAcSweep.cutoffMinus3DbHz;
    out["resonanceHz"] = m_lastAcSweep.resonanceHz;
    out["qualityFactorQ"] = m_lastAcSweep.qualityFactorQ;
    out["gainMarginDb"] = m_lastAcSweep.gainMarginDb;
    out["phaseMarginDeg"] = m_lastAcSweep.phaseMarginDeg;

    QVariantList freqs, mags, phases;
    for (const auto& pt : m_lastAcSweep.points) {
        freqs.append(pt.freqHz);
        mags.append(pt.magDb);
        phases.append(pt.phaseDeg);
    }
    out["freqHz"] = freqs;
    out["magDb"] = mags;
    out["phaseDeg"] = phases;
    out["pointCount"] = static_cast<int>(m_lastAcSweep.points.size());

    m_acBodeMap = out;
    if (m_scopeBodeOverlay) {
        if (!m_lastAcSweep.ok || firmwareLive()) m_scopeBodeOverlay = false;
        if (m_scopeTex && !firmwareLive())
            m_scopeTex->updateFromImage(paintScopeScreen(m_state, displayScopeOutput(), this));
        ++m_tick;
        emit stateChanged();
    }
    emit analysisChanged();
    return out;
}

// ============================================================================
// Control LTI, PID, Simulink .slx y MATLAB .m
// ============================================================================

QVariantList LabBridge::curricularPlantsModel() const {
    return jsonToList(lab::control::curricularPlantsToJson());
}

QVariantMap LabBridge::runControlAnalysis(const QString& plantOrNum, const QString& denStr,
                                          const QString& mode,
                                          double kp, double ki, double kd,
                                          double tEnd, double ts) {
    using namespace lab::control;
    const QString m = mode.toLower();
    const bool discretize = m == "c2d_zoh" || m == "c2d_tustin";
    const auto finish = [this](QVariantMap result) {
        m_controlAnalysisMap = result;
        emit analysisChanged();
        return result;
    };
    const auto invalid = [&](const QString& reason) {
        QVariantMap result;
        result["mode"] = mode;
        result["ok"] = false;
        result["error"] = reason;
        return finish(std::move(result));
    };
    TransferFunction g;
    PidParams pid;
    QString title = plantOrNum;
    QString plantId;
    double horizon = tEnd > 0.0 ? tEnd : 10.0;

    if (const auto plant = findCurricularPlant(plantOrNum.toStdString())) {
        g = plant->tf;
        pid = plant->suggestedPid;
        plantId = QString::fromStdString(plant->id);
        title = QString::fromStdString(plant->name);
        if (tEnd <= 0.0) horizon = plant->suggestedTEnd;
    } else {
        std::vector<double> num, den;
        if (!parseCoeffList(plantOrNum, num)) {
            return invalid(QStringLiteral("Coeficientes inválidos del numerador: use una lista de números finitos."));
        }
        if (!parseCoeffList(denStr, den)) {
            return invalid(QStringLiteral("Coeficientes inválidos del denominador: use una lista de números finitos."));
        }
        if (num.empty()) num = {1.0};
        if (den.empty()) den = {1.0, 2.0, 4.0};
        g = TransferFunction{std::move(num), std::move(den), discretize ? 0.0 : ts};
        if (!g.isValid()) {
            return invalid(QStringLiteral("Función de transferencia inválida: revise el denominador no nulo y Ts."));
        }
        title = QString::fromStdString(g.toString());
    }

    if (kp != 0.0 || ki != 0.0 || kd != 0.0) {
        pid.kp = kp;
        pid.ki = ki;
        pid.kd = kd;
    }

    QVariantMap out;
    out["mode"] = mode;
    out["title"] = title;
    out["plantId"] = plantId;
    out["tfString"] = QString::fromStdString(g.toString());
    out["polesZeros"] = jsonToMap(poleZeroToJson(computePolesZeros(g)));

    if (m == "pid") {
        out["effectivePid"] = QVariantMap{{"kp", pid.kp}, {"ki", pid.ki}, {"kd", pid.kd},
                                         {"setpoint", pid.setpoint}};
        const auto resp = simulateClosedLoopPid(g, pid, horizon, std::clamp(horizon / 400.0, 0.002, 0.05));
        out["response"] = jsonToMap(timeResponseToJson(resp));
        out["ok"] = resp.ok;
        out["error"] = QString::fromStdString(resp.error);
    } else if (m == "impulse") {
        const auto resp = simulateImpulse(g, horizon, 320);
        out["response"] = jsonToMap(timeResponseToJson(resp));
        out["ok"] = resp.ok;
        out["error"] = QString::fromStdString(resp.error);
    } else if (m == "bode") {
        const auto b = computeControlBode(g, 0.05, 200.0, 200);
        out["bode"] = jsonToMap(controlBodeToJson(b));
        out["ok"] = b.ok;
        out["error"] = QString::fromStdString(b.error);
    } else if (m == "nyquist") {
        const auto n = computeNyquist(g, 0.05, 200.0, 240);
        out["nyquist"] = jsonToMap(nyquistToJson(n));
        out["ok"] = n.ok;
        out["error"] = QString::fromStdString(n.error);
    } else if (m == "rlocus") {
        const auto rl = computeRootLocus(g);
        out["rlocus"] = jsonToMap(rootLocusToJson(rl));
        out["ok"] = rl.ok;
        out["error"] = QString::fromStdString(rl.error);
    } else if (discretize) {
        // En c2d, Ts pertenece al resultado, no al G(s) de entrada.
        // Cero conserva el valor predeterminado; el motor rechaza otros
        // períodos no válidos sin sustituirlos silenciosamente.
        const double stepTs = ts == 0.0 ? 0.1 : ts;
        const auto gd = (m == "c2d_tustin") ? c2dTustin(g, stepTs) : c2dZOH(g, stepTs);
        if (!gd) {
            out["ok"] = false;
            out["error"] = QString::fromStdString(gd.error());
        } else {
            out["discreteTf"] = QString::fromStdString(gd->toString());
            const auto resp = simulateStep(*gd, horizon, 120);
            out["response"] = jsonToMap(timeResponseToJson(resp));
            out["ok"] = resp.ok;
            out["error"] = QString::fromStdString(resp.error);
        }
    } else {
        // step por defecto
        const auto resp = simulateStep(g, horizon, 320);
        out["response"] = jsonToMap(timeResponseToJson(resp));
        out["ok"] = resp.ok;
        out["error"] = QString::fromStdString(resp.error);
    }

    return finish(std::move(out));
}

QVariantMap LabBridge::runSlxSimulation(const QString& filePathOrUrl, const QVariantMap& workspaceOverride) {
    lab::importers::WorkspaceMap ws;
    for (auto it = workspaceOverride.begin(); it != workspaceOverride.end(); ++it) {
        if (it.value().metaType().id() == QMetaType::QString) {
            const QString s = it.value().toString().trimmed();
            if (!s.isEmpty()) {
                lab::control::Matrix mat;
                if (lab::importers::parseSlxMatrixLiteral(s.toStdString(), mat)) {
                    ws[it.key().toStdString()] = std::move(mat);
                }
            }
            continue;
        }
        const QVariantList rowsVar = it.value().toList();
        std::vector<std::vector<double>> rows;
        for (const auto& rv : rowsVar) {
            if (rv.canConvert<QVariantList>()) {
                std::vector<double> r;
                for (const auto& cv : rv.toList()) r.push_back(cv.toDouble());
                if (!r.empty()) rows.push_back(std::move(r));
            } else {
                rows.push_back({rv.toDouble()});
            }
        }
        if (!rows.empty()) ws[it.key().toStdString()] = lab::control::Matrix::fromRows(rows);
    }

    const auto model = lab::importers::parseSlxFile(toFsPath(filePathOrUrl), ws);
    QVariantMap out;
    out["mode"] = QStringLiteral("slx");
    out["filePath"] = filePathOrUrl;
    out["model"] = jsonToMap(lab::importers::slxModelToJson(model));
    QVariantList missingList;
    for (const auto& mv : model.missingVariables) missingList.append(QString::fromStdString(mv));
    out["missingVariables"] = missingList;
    if (model.ok && model.status == "ready") {
        const auto sim = lab::importers::simulateSlxModel(model, ws);
        out["simulation"] = jsonToMap(lab::importers::slxSimulationToJson(sim));
        out["ok"] = sim.ok;
        out["blocked"] = false;
        out["status"] = QString::fromStdString(sim.status);
        out["error"] = QString::fromStdString(sim.error);
    } else if (model.status == "missing_workspace_variables") {
        out["ok"] = false;
        out["blocked"] = true;
        out["status"] = QStringLiteral("missing_workspace_variables");
        QStringList names;
        for (const auto& mv : model.missingVariables) names.append(QString::fromStdString(mv));
        out["error"] = QStringLiteral("Modelo incompleto: faltan variables de workspace (") + names.join(QStringLiteral(", ")) + QStringLiteral(")");
    } else {
        out["ok"] = model.ok;
        out["blocked"] = false;
        out["status"] = QString::fromStdString(model.status);
        out["error"] = QString::fromStdString(model.error);
    }
    m_controlAnalysisMap = out;
    emit analysisChanged();
    return out;
}

QVariantMap LabBridge::runMatlabScript(const QString& codeOrPath, bool enableSympy) {
    lab::importers::MatlabExecOptions opts;
    opts.enableSympyBridge = enableSympy;
    const fs::path maybeFile = toFsPath(codeOrPath);
    std::error_code ec;
    lab::importers::MatlabExecResult res =
        (codeOrPath.indexOf('\n') < 0 && fs::is_regular_file(maybeFile, ec))
            ? lab::importers::executeMatlabFile(maybeFile, opts)
            : lab::importers::executeMatlabCode(codeOrPath.toStdString(), opts, "<inline.m>");
    QVariantMap out = jsonToMap(lab::importers::matlabResultToJson(res));
    out["mode"] = QStringLiteral("matlab");
    m_controlAnalysisMap = out;
    emit analysisChanged();
    return out;
}

// ============================================================================
// Señales, Comunicaciones, EM 1D / Carta de Smith, FV, ADS1115/PPG, GGB, STL
// ============================================================================

QVariantMap LabBridge::runSignalsAnalysis(const QString& mode, double p1, double p2, double p3) {
    using namespace lab::dsp;
    const QString m = mode.toLower();
    QVariantMap out;
    out["mode"] = m;

    if (m == "fft" || m == "spectrum") {
        const double f1 = p1 > 0.0 ? p1 : 50.0;
        const double f2 = p2 > 0.0 ? p2 : 220.0;
        const double fs = 2048.0;
        const auto t = timeAxis(fs, 512, false);
        const auto x = genMultitone(t, {f1, f2}, {1.5, 0.7});
        const auto sp = computeSpectrum(x, fs, WindowKind::Hann, false);
        out = jsonToMap(spectrumToJson(sp));
        out["mode"] = QStringLiteral("fft");
    } else if (m == "am_dsb_lc") {
        const auto r = simulateAmDsbLc(10000.0, 0.08, p1 > 0 ? p1 : 50.0, p2 > 0 ? p2 : 500.0, p3 > 0 ? p3 : 0.7);
        out = jsonToMap(amSimToJson(r));
        out["mode"] = QStringLiteral("am_dsb_lc");
    } else if (m == "am_dsb_sc_tec") {
        out = jsonToMap(amSimToJson(simulateAmDsbScTec()));
        out["mode"] = m;
    } else if (m == "am_dsb_sc") {
        const auto r = simulateAmDsbSc(10000.0, 5000, p1 > 0 ? p1 : 300.0, p2 > 0 ? p2 : 150.0, p3);
        out = jsonToMap(amSimToJson(r));
        out["mode"] = QStringLiteral("am_dsb_sc");
    } else if (m == "fm" || m == "pm") {
        const auto r = simulateFmPm(20000.0, 0.04, p1 > 0 ? p1 : 100.0, p2 > 0 ? p2 : 1500.0, p3 > 0 ? p3 : 3.0, m == "pm");
        out = jsonToMap(fmPmSimToJson(r));
        out["mode"] = m;
    } else if (m == "butterworth" || m == "chebyshev" || m == "chebyshev1" || m == "notch") {
        out = jsonToMap(filterPairToJson(designFilterPair(m.toStdString(), p1, p2, p3)));
    } else if (m == "ask" || m == "fsk" || m == "bpsk" || m == "qpsk") {
        DigitalModScheme sc = DigitalModScheme::QPSK;
        if (m == "bpsk") sc = DigitalModScheme::BPSK;
        else if (m == "fsk") sc = DigitalModScheme::FSK;
        else if (m == "ask") sc = DigitalModScheme::ASK;
        const auto r = simulateDigitalMod(sc, p1 != 0.0 ? p1 : 8.0,
                                          p2 > 100 ? static_cast<int>(std::min(p2, 100000.0)) : 4000, 42u);
        out = jsonToMap(digitalModToJson(r));
        out["mode"] = m;
    } else {
        out["ok"] = false;
        out["error"] = QStringLiteral("Modo DSP desconocido");
    }

    m_signalsEmMap = out;
    emit analysisChanged();
    return out;
}

QVariantMap LabBridge::runEmSmithAnalysis(double z0, double rLoad, double xLoad,
                                          double lengthM, double freqHz,
                                          double vf, double alphaNpM, bool solveStub) {
    using namespace lab::dsp;
    const auto tl = analyzeTransmissionLine({z0, {rLoad, xLoad}, lengthM, freqHz, vf, alphaNpM});
    QVariantMap out = jsonToMap(transmissionLineToJson(tl));
    out["mode"] = QStringLiteral("smith");
    out["z0"] = z0;
    out["rLoad"] = rLoad;
    out["xLoad"] = xLoad;
    out["lengthM"] = lengthM;
    out["freqHz"] = freqHz;
    out["velocityFactor"] = vf;
    out["alphaNpM"] = alphaNpM;
    if (solveStub && tl.ok && rLoad > 0.0) {
        const auto st = designSingleShuntStub(z0, {rLoad, xLoad});
        out["singleStub"] = jsonToMap(singleStubToJson(st));
        if (std::fabs(xLoad) < 1e-6) {
            const auto qw = designQuarterWaveTransformer(z0, rLoad, freqHz, vf);
            if (qw.ok) {
                QVariantMap qm;
                qm["zQuarterWave"] = qw.zQuarterWave;
                qm["lengthM"] = qw.lengthM;
                qm["zInRe"] = qw.zInAtDesign.real();
                qm["zInIm"] = qw.zInAtDesign.imag();
                out["quarterWave"] = qm;
            }
        }
    }
    m_signalsEmMap = out;
    emit analysisChanged();
    return out;
}

QVariantMap LabBridge::runEmSmithSweep(double z0, double rLoad, double xLoad, double lengthM,
                                        double firstHz, double lastHz, int pointCount) {
    // S11 at a single input reference plane, with the load and line held fixed.
    // The older mode "smith" instead samples distance at one frequency.
    QVariantMap out;
    out["mode"] = QStringLiteral("smith_sweep");
    out["ok"] = false;
    auto finish = [&](const QString& error) {
        out["error"] = error;
        out["ok"] = error.isEmpty();
        m_signalsEmMap = out;
        emit analysisChanged();
        return out;
    };
    if (!std::isfinite(z0) || z0 <= 0.0 || !std::isfinite(rLoad) || rLoad <= 0.0 ||
        !std::isfinite(xLoad) || !std::isfinite(lengthM) || lengthM < 0.0)
        return finish(QStringLiteral("Revise Z₀ y R (positivos), X y la longitud de la línea."));
    if (!std::isfinite(firstHz) || !std::isfinite(lastHz) || firstHz <= 0.0 || lastHz <= firstHz ||
        pointCount < 2 || pointCount > 1001)
        return finish(QStringLiteral("Use frecuencias positivas crecientes y entre 2 y 1001 muestras."));
    QVariantList hz, re, im;
    hz.reserve(pointCount);
    re.reserve(pointCount);
    im.reserve(pointCount);
    double previousDegrees = 0.0;
    for (int i = 0; i < pointCount; ++i) {
        const double f = std::lerp(firstHz, lastHz, double(i) / double(pointCount - 1));
        const auto tl = lab::dsp::analyzeTransmissionLine({z0, {rLoad, xLoad}, lengthM, f, 1.0, 0.0});
        if (!tl.ok) return finish(QString::fromStdString(tl.error));
        if (!std::isfinite(tl.gammaIn.real()) || !std::isfinite(tl.gammaIn.imag()) ||
            !std::isfinite(tl.electricalLengthDeg) || (i && f <= hz.last().toDouble()))
            return finish(QStringLiteral("No se puede resolver este intervalo de frecuencias."));
        // Gamma rotates twice the electrical length. Avoid joining points
        // more than 45 degrees apart into an aliased arc.
        if (i && std::abs(tl.electricalLengthDeg - previousDegrees) > 22.5)
            return finish(QStringLiteral("Aumente las muestras (máx. 1001), reduzca el intervalo o acorte la línea para resolver el arco."));
        previousDegrees = tl.electricalLengthDeg;
        hz.append(f);
        re.append(tl.gammaIn.real());
        im.append(tl.gammaIn.imag());
    }
    out["z0"] = z0;
    out["rLoad"] = rLoad;
    out["xLoad"] = xLoad;
    out["lengthM"] = lengthM;
    out["sweepHz"] = hz;
    out["smithArcRe"] = re;
    out["smithArcIm"] = im;
    return finish({});
}

QVariantMap LabBridge::runPlaneWaveAnalysis(double freqHz, double er1, double er2,
                                            double sigma2, double incidenceDeg) {
    const auto pw = lab::dsp::analyzePlaneWave({freqHz, er1, 1.0, er2, 1.0, sigma2, incidenceDeg});
    QVariantMap out = jsonToMap(lab::dsp::planeWaveToJson(pw));
    out["mode"] = QStringLiteral("plane_wave");
    m_signalsEmMap = out;
    emit analysisChanged();
    return out;
}

QVariantMap LabBridge::runPvSweep(double irradianceWm2, double tempC) {
    lab::Element pv;
    pv.id = "PV1";
    pv.kind = lab::Element::Kind::PvCell;
    pv.a = "pv_p";
    pv.b = "0";
    pv.cellsSeries = 36.0; // 21.6 V nominal at 0.60 V/cell
    pv.iPhoto = 3.2; // Isc nominal @ STC
    pv.irradianceWm2 = std::clamp(irradianceWm2, 50.0, 1500.0);
    pv.tempC = std::clamp(tempC, -10.0, 85.0);
    const auto curve = lab::sweepPvCurve(pv, 64);

    QVariantMap out;
    out["ok"] = curve.ok;
    out["mode"] = QStringLiteral("pv");
    out["irradianceWm2"] = curve.irradianceWm2;
    out["tempC"] = curve.tempC;
    out["vocV"] = curve.vocV;
    out["iscA"] = curve.iscA;
    out["vmppV"] = curve.vmppV;
    out["imppA"] = curve.imppA;
    out["pmppW"] = curve.pmppW;
    out["fillFactor"] = curve.fillFactor;
    QVariantList vs, is, ps;
    for (const auto& pt : curve.points) {
        vs.append(pt.voltageV);
        is.append(pt.currentA);
        ps.append(pt.powerW);
    }
    out["voltageV"] = vs;
    out["currentA"] = is;
    out["powerW"] = ps;
    m_signalsEmMap = out;
    emit analysisChanged();
    return out;
}

QVariantMap LabBridge::runAds1115Ppg(double targetBpm, double hum60HzV, double sps) {
    lab::electronics::PpgSynthParams sp;
    sp.targetBpm = std::clamp(targetBpm, 45.0, 180.0);
    sp.durationS = 8.0;
    sp.hum60HzAmpV = std::clamp(hum60HzV, 0.0, 0.5);
    lab::electronics::Ads1115Config cfg;
    cfg.sps = std::clamp(sps, 64.0, 860.0);
    const auto r = lab::electronics::simulateAndAnalyzePpg(sp, cfg);
    QVariantMap out = jsonToMap(lab::electronics::ppgAnalysisToJson(r));
    out["mode"] = QStringLiteral("ads1115_ppg");
    m_signalsEmMap = out;
    emit analysisChanged();
    return out;
}

QVariantMap LabBridge::inspectGgbFile(const QString& filePathOrUrl) {
    const auto doc = lab::importers::parseGgbFile(toFsPath(filePathOrUrl));
    QVariantMap out = jsonToMap(lab::importers::ggbDocumentToJson(doc));
    out["mode"] = QStringLiteral("ggb");
    if (doc.hasThumbnail && !doc.thumbnailPng.empty()) {
        const QByteArray raw(reinterpret_cast<const char*>(doc.thumbnailPng.data()),
                             static_cast<int>(doc.thumbnailPng.size()));
        out["thumbnailDataUri"] = QStringLiteral("data:image/png;base64,") + QString::fromLatin1(raw.toBase64());
    }
    m_signalsEmMap = out;
    emit analysisChanged();
    return out;
}

QVariantMap LabBridge::inspectStlFile(const QString& filePathOrUrl) {
    const auto m = lab::importers::inspectStlFile(toFsPath(filePathOrUrl));
    QVariantMap out = jsonToMap(lab::importers::stlMetricsToJson(m));
    out["mode"] = QStringLiteral("stl");
    m_signalsEmMap = out;
    emit analysisChanged();
    return out;
}

// ============================================================================
// Digital / MCU: RISC-V RV32IM + Verilog RTL / VCD
// ============================================================================

static QVariantList buildRiscvRegisterList(const lab::mcu::RiscvCpu& cpu) {
    QVariantList regs;
    regs.reserve(32);
    for (int i = 0; i < 32; ++i) {
        QVariantMap r;
        r["index"] = i;
        r["abi"] = QString::fromLatin1(lab::mcu::RiscvCpu::abiName(i));
        r["value"] = cpu.reg(i);
        regs.append(r);
    }
    return regs;
}

QVariantMap LabBridge::riscvLoadProgram(const QString& asmCodeOrPreset) {
    QString src = asmCodeOrPreset;
    if (src == "fibonacci" || src == "factorial" || src == "sum_array") {
        src = QString::fromUtf8(presetRiscvSource(src));
    } else if (src.indexOf('\n') < 0) {
        const fs::path maybe = toFsPath(src);
        std::error_code ec;
        if (fs::is_regular_file(maybe, ec)) {
            std::ifstream ifs(maybe);
            std::ostringstream ss;
            ss << ifs.rdbuf();
            src = QString::fromStdString(ss.str());
        }
    }

    std::string err;
    const bool ok = m_riscv.assemble(src.toStdString(), err);
    m_lastRiscvSource = src;
    QVariantMap out = jsonToMap(m_riscv.toJson());
    out["ok"] = ok;
    out["error"] = QString::fromStdString(err);
    out["source"] = src;
    out["registers"] = buildRiscvRegisterList(m_riscv);
    m_riscvStateMap = out;
    emit digitalChanged();
    return out;
}

QVariantMap LabBridge::riscvStep() {
    if (m_riscv.program().empty()) {
        return riscvLoadProgram(QStringLiteral("fibonacci"));
    }
    std::string err;
    const bool stepped = m_riscv.step(&err);
    QVariantMap out = jsonToMap(m_riscv.toJson());
    out["ok"] = stepped || m_riscv.isHalted();
    out["error"] = QString::fromStdString(err);
    out["source"] = m_lastRiscvSource;
    out["registers"] = buildRiscvRegisterList(m_riscv);
    m_riscvStateMap = out;
    emit digitalChanged();
    return out;
}

QVariantMap LabBridge::riscvRun(int maxSteps) {
    if (m_riscv.program().empty()) {
        riscvLoadProgram(QStringLiteral("fibonacci"));
    }
    const auto rr = m_riscv.run(static_cast<std::uint64_t>(std::clamp(maxSteps, 1, 200000)));
    QVariantMap out = jsonToMap(m_riscv.toJson());
    out["ok"] = rr.ok;
    out["error"] = QString::fromStdString(rr.error);
    out["source"] = m_lastRiscvSource;
    out["registers"] = buildRiscvRegisterList(m_riscv);
    m_riscvStateMap = out;
    emit digitalChanged();
    return out;
}

QVariantMap LabBridge::riscvReset() {
    if (!m_lastRiscvSource.isEmpty()) {
        return riscvLoadProgram(m_lastRiscvSource);
    }
    m_riscv.reset();
    m_riscvStateMap = jsonToMap(m_riscv.toJson());
    m_riscvStateMap["ok"] = true;
    m_riscvStateMap["registers"] = buildRiscvRegisterList(m_riscv);
    emit digitalChanged();
    return m_riscvStateMap;
}

QVariantMap LabBridge::riscvAddBreakpoint(const QString& pcOrLabel) {
    const std::string key = pcOrLabel.trimmed().toStdString();
    bool resolved = false;
    std::uint32_t addr = 0;
    if (auto it = m_riscv.symbols().find(key); it != m_riscv.symbols().end()) {
        addr = it->second;
        resolved = true;
    } else if (!key.empty()) {
        char* endp = nullptr;
        const unsigned long v = std::strtoul(key.c_str(), &endp, 0);
        if (endp && *endp == '\0') {
            addr = static_cast<std::uint32_t>(v);
            resolved = true;
        }
    }
    if (resolved) m_riscv.addBreakpoint(addr);
    QVariantMap out = jsonToMap(m_riscv.toJson());
    out["ok"] = resolved;
    out["addedBreakpoint"] = static_cast<qulonglong>(addr);
    out["registers"] = buildRiscvRegisterList(m_riscv);
    m_riscvStateMap = out;
    emit digitalChanged();
    return out;
}

QVariantMap LabBridge::riscvRemoveBreakpoint(quint32 pc) {
    m_riscv.removeBreakpoint(pc);
    QVariantMap out = jsonToMap(m_riscv.toJson());
    out["ok"] = true;
    out["registers"] = buildRiscvRegisterList(m_riscv);
    m_riscvStateMap = out;
    emit digitalChanged();
    return out;
}

QVariantMap LabBridge::riscvClearBreakpoints() {
    m_riscv.clearBreakpoints();
    QVariantMap out = jsonToMap(m_riscv.toJson());
    out["ok"] = true;
    out["registers"] = buildRiscvRegisterList(m_riscv);
    m_riscvStateMap = out;
    emit digitalChanged();
    return out;
}

QVariantMap LabBridge::verilogSimulate(const QString& sourceOrPresetOrPath) {
    lab::digital::VerilogSimResult sim;
    const fs::path maybeFile = toFsPath(sourceOrPresetOrPath);
    std::error_code ec;
    if (sourceOrPresetOrPath == "suma" || sourceOrPresetOrPath == "multiplier") {
        sim = lab::digital::runVerilogSource(presetVerilogSource(sourceOrPresetOrPath));
    } else if (sourceOrPresetOrPath.indexOf('\n') < 0 && fs::is_regular_file(maybeFile, ec)) {
        sim = lab::digital::runVerilogFile(maybeFile);
    } else {
        sim = lab::digital::runVerilogSource(sourceOrPresetOrPath.toStdString());
    }

    QVariantMap out = jsonToMap(lab::digital::verilogResultToJson(sim));
    // Retain CLI keys (end_time / console_log) while exposing the same Qt
    // trace contract as vcdInspectFile, including timescale and truncation.
    out["consoleLog"] = QString::fromStdString(sim.consoleLog);
    out["endTime"] = static_cast<qulonglong>(sim.endTime);
    if (sim.ok) {
        out.insert(vcdTraceToVariant(sim.trace));
    }
    m_hdlVcdMap = out;
    emit digitalChanged();
    return out;
}

QVariantMap LabBridge::vcdInspectFile(const QString& filePathOrUrl) {
    const fs::path p = toFsPath(filePathOrUrl);
    std::ifstream ifs(p, std::ios::binary);
    if (!ifs) {
        QVariantMap err{{"ok", false}, {"error", QStringLiteral("No se pudo abrir archivo .vcd")}};
        m_hdlVcdMap = err;
        emit digitalChanged();
        return err;
    }
    std::ostringstream ss;
    ss << ifs.rdbuf();
    try {
        const auto tr = lab::digital::parseVcd(ss.str());
        QVariantMap out = vcdTraceToVariant(tr);
        out["sourcePath"] = filePathOrUrl;
        m_hdlVcdMap = out;
        emit digitalChanged();
        return out;
    } catch (const std::exception& ex) {
        QVariantMap err{{"ok", false}, {"error", QString::fromStdString(ex.what())}};
        m_hdlVcdMap = err;
        emit digitalChanged();
        return err;
    }
}

// ============================================================================
// Plan v3: Representación Intermedia Universal, Matriz L1-L9, GGB dinámico, RF
// ============================================================================

QVariantMap LabBridge::inspectUniversalProject(const QString& filePathOrUrl) {
    const auto proj = lab::project::inspectPathToUniversalProject(toFsPath(filePathOrUrl));
    QVariantMap out = jsonToMap(lab::project::universalProjectToJson(proj));
    m_lastImportReport = out;
    emit curriculumChanged();
    return out;
}

QVariantMap LabBridge::roundTripUniversalProject(const QString& filePathOrUrl,
                                                 const QString& editElementId,
                                                 double editValue) {
    const auto proj = lab::project::inspectPathToUniversalProject(toFsPath(filePathOrUrl));
    if (!proj.ok) return jsonToMap(lab::project::universalProjectToJson(proj));
    const auto rt = lab::project::verifyUniversalProjectRoundTrip(proj, editElementId.toStdString(), editValue);
    return jsonToMap(lab::project::roundTripReportToJson(rt));
}

QVariantMap LabBridge::interoperabilityMatrixMap() const {
    return jsonToMap(lab::project::masterInteroperabilityMatrixToJson());
}

QVariantMap LabBridge::evaluateGeoGebraDynamic(const QString& filePathOrUrl,
                                               const QVariantMap& sliderOverrides) {
    const auto doc = lab::importers::parseGgbFile(toFsPath(filePathOrUrl));
    if (!doc.ok) return jsonToMap(lab::importers::ggbDocumentToJson(doc));
    std::map<std::string, double> ov;
    for (auto it = sliderOverrides.begin(); it != sliderOverrides.end(); ++it) {
        ov[it.key().toStdString()] = it.value().toDouble();
    }
    const auto ev = lab::importers::evaluateGgbDocument(doc, ov);
    QVariantMap out = jsonToMap(lab::importers::ggbEvalResultToJson(ev));
    out["document"] = jsonToMap(lab::importers::ggbDocumentToJson(doc));
    return out;
}

QVariantMap LabBridge::analyzeTouchstoneFile(const QString& filePathOrUrl) {
    const auto ts = lab::importers::importTouchstoneFile(toFsPath(filePathOrUrl));
    return jsonToMap(lab::importers::touchstoneToJson(ts));
}

// ============================================================================
// Plan v4: Catálogo Maestro Versionado, Sintetizador E3-E192 y Motores Multidominio
// ============================================================================

namespace {
const lab::catalog::MasterCatalogDb& cachedCatalogDb() {
    static lab::catalog::MasterCatalogDb db;
    if (!db.loaded()) db.load();
    return db;
}
} // namespace

QVariantMap LabBridge::v4CatalogSummary() const {
    return jsonToMap(cachedCatalogDb().summaryToJson());
}

QVariantMap LabBridge::v4CatalogSearch(const QString& query, const QString& labId,
                                       const QString& courseCode, const QString& status) const {
    return jsonToMap(cachedCatalogDb().searchToJson(query == "*" ? std::string{} : query.toStdString(), labId.toStdString(),
                                                    courseCode.toStdString(), status.toStdString()));
}

QVariantMap LabBridge::v4Plan809Traceability() const {
    return jsonToMap(cachedCatalogDb().plan809ToJson());
}

QVariantMap LabBridge::v4SynthesizePassive(const QString& kind, double requestedValue,
                                           const QString& eSeries, double tolPct,
                                           double ratedPowerW, double appliedVoltageV) const {
    lab::catalog::PassiveSynthRequest req;
    req.kind = kind.toStdString();
    req.requestedValue = requestedValue;
    req.eSeries = eSeries.toStdString();
    req.tolerancePct = tolPct;
    req.ratedPowerW = ratedPowerW;
    req.appliedVoltageV = appliedVoltageV;
    return jsonToMap(lab::catalog::passiveSynthToJson(lab::catalog::synthesizePassive(req)));
}

QVariantMap LabBridge::v4SolveEm2d(const QString& mode, double p1, double p2, double rhoCm3) const {
    const std::string m = mode.toLower().toStdString();
    if (rhoCm3 != 0.0 && m != "parallel_plate")
        return {{"ok", false}, {"error", "La carga volumétrica requiere placas paralelas"}};
    if (m == "parallel_plate" || m == "coax") {
        return jsonToMap(lab::physics::em2dElectrostaticToJson(
            lab::physics::solveElectrostatic2D(m, 65, p1, p2, rhoCm3)));
    }
    return jsonToMap(lab::physics::em2dMagnetostaticToJson(
        lab::physics::solveMagnetostatic2D(m, p1, p2, 100)));
}

QVariantMap LabBridge::v4SolveThreePhase(const QString& connection, double vLineRmsV,
                                         double raOhm, double xaOhm, double rbOhm, double xbOhm,
                                         double rcOhm, double xcOhm) const {
    // A read-only phasor calculation. No edits to bench wiring or simulation state.
    if (connection != "Y" && connection != "Y_floating" && connection != "delta")
        return {{"ok", false}, {"error", "Conexión trifásica no válida: use Y, Y_floating o delta."}};
    const auto result = lab::physics::analyzeThreePhaseNetwork(
        vLineRmsV, raOhm, xaOhm, rbOhm, xbOhm, rcOhm, xcOhm,
        connection == "delta", connection == "Y_floating");
    return jsonToMap(lab::physics::threePhaseToJson(result));
}

QVariantMap LabBridge::v4SimulateMotor(double vaV, double loadTorqueNm, bool lockedRotor) const {
    lab::physics::DcMotorParams mp;
    mp.vaV = vaV;
    mp.loadTorqueNm = loadTorqueNm;
    mp.lockedRotorFault = lockedRotor;
    mp.durationS = lockedRotor ? 8.0 : 2.0;
    return jsonToMap(lab::physics::dcMotorToJson(lab::physics::simulateDcMotorCoupled(mp)));
}

QVariantMap LabBridge::v4SimulatePowerConverter(const QString& topology, double vinV,
                                               double duty, double rLoadOhms) const {
    lab::physics::PowerConverterParams cp;
    cp.topology = topology.toLower().toStdString();
    cp.vinV = vinV;
    cp.duty = duty;
    cp.rLoadOhms = rLoadOhms;
    return jsonToMap(lab::physics::powerConverterToJson(lab::physics::simulatePowerConverter(cp)));
}

QVariantMap LabBridge::v4SimulateFaultRepair(const QString& faultId, const QVariant& actions) const {
    if (actions.isValid()) {
        std::vector<std::string> tools;
        for (const auto& tool : actions.toStringList()) tools.push_back(tool.toStdString());
        return jsonToMap(lab::catalog::faultSimulationToJson(
            lab::catalog::simulateFaultAndRepair(faultId.toStdString(), tools)));
    }
    return jsonToMap(lab::catalog::faultSimulationToJson(
        lab::catalog::simulateFaultAndRepair(faultId.toStdString())));
}

QVariantMap LabBridge::v4ExpandIcTransistors(const QString& icId) const {
    return jsonToMap(lab::catalog::transistorExpansionToJson(
        lab::catalog::expandIcToTransistors(icId.toStdString())));
}

QVariantMap LabBridge::v4SolveEm3d(const QString& mode, double er) const {
    const std::string m = mode.toLower().toStdString();
    if (m == "fem_coax_p2") {
        // Same structured analytic geometry and solve as the CLI. This path
        // does not import STEP/NURBS, or adapt the mesh.
        const auto result = lab::physics::solveEm3dFemCurvedCoaxP2(4, 16, 2, 10.0, er);
        return jsonToMap(lab::physics::em3dFemToJson(result));
    }
    if (m == "fdtd" || m == "fdtd_cavity") {
        lab::physics::Em3dFdtdParams p;
        p.er = er;
        return jsonToMap(lab::physics::em3dFdtdToJson(lab::physics::solveEm3dFdtdCavity(p)));
    }
    if (m == "waveguide" || m == "waveguide_te10" || m == "waveguide_cutoff") {
        lab::physics::Em3dWaveguideParams wp;
        wp.er = er;
        if (m == "waveguide_cutoff") wp.freqGHz = 4.0;
        return jsonToMap(lab::physics::em3dWaveguideToJson(lab::physics::solveEm3dWaveguideTe10(wp)));
    }
    if (m == "pml" || m == "fdtd_pml") {
        lab::physics::Em3dPmlParams pp;
        pp.er = er;
        return jsonToMap(lab::physics::em3dPmlToJson(lab::physics::solveEm3dFdtdPml(pp)));
    }
    if (m == "fem_parallel_plate" || m == "fem_coax" ||
        m == "fem_stl_box" || m == "fem_stl_lshape" || m == "fem_step_heatsink") {
        const std::string presetName = (m == "fem_coax") ? "coax_3d_tet"
                                     : (m == "fem_parallel_plate") ? "parallel_plate_tet"
                                     : m;
        return jsonToMap(lab::physics::em3dFemToJson(
            lab::physics::solveEm3dFemPreset(presetName, m == "fem_parallel_plate" ? 5 : 6, 10.0, er)));
    }
    return jsonToMap(lab::physics::em3dElectrostaticToJson(
        lab::physics::solveElectrostatic3D(m, 25, 10.0, er)));
}

QVariantMap LabBridge::v4RunPlc(const QString& scenarioOrStCode, int numScans, double cycleTimeMs) const {
    const std::string s = scenarioOrStCode.toStdString();
    if (s == "motor_starter" || s == "tank_level" || s == "conveyor_counter" || s == "ladder_blocks") {
        return jsonToMap(lab::control::plcResultToJson(lab::control::PlcRuntime::runPresetScenario(s, numScans, cycleTimeMs)));
    }
    lab::control::PlcRuntime plc;
    return jsonToMap(lab::control::plcResultToJson(
        plc.runStructuredText(s, std::clamp(numScans ? numScans : 40, 1, 10000), std::max(0.1, cycleTimeMs != 0 ? cycleTimeMs : 10.0))));
}

QVariantMap LabBridge::v4SimulateVlsiTcad(bool wetOx, double oxTempC, double oxTimeMin,
                                          double wavelengthNm, double na) const {
    lab::physics::VlsiTcadParams tp;
    tp.wetOxidation = wetOx;
    tp.oxTempC = oxTempC;
    tp.oxTimeMin = oxTimeMin;
    tp.wavelengthNm = wavelengthNm;
    tp.numericalAperture = na;
    return jsonToMap(lab::physics::vlsiTcadToJson(lab::physics::simulateVlsiProcessTcad(tp)));
}

QVariantMap LabBridge::v4GenerateGdsii(const QString& cellName) const {
    return jsonToMap(lab::physics::gdsiiResultToJson(
        lab::physics::generateAndVerifyGdsii(cellName.toStdString())));
}

QVariantMap LabBridge::v4AnalyzePanelGdsii(const QString& cellName) {
    return m_panelGdsii.analyze(cellName);
}

QVariantMap LabBridge::v4SavePanelGdsii(const QString& revision, const QString& format, const QUrl& selectedFile) const {
    return m_panelGdsii.saveNew(revision, format, selectedFile);
}

QVariantMap LabBridge::v4SimulateRfIc(const QString& kind, const QVariant& p1, const QVariant& p2) const {
    const std::string k = kind.toLower().toStdString();
    if (k == "pll" || k == "cd4046") {
        lab::physics::PllParams pp;
        if (p1.isValid()) pp.fRefStartHz = p1.toDouble();
        if (p2.isValid()) pp.fRefStepHz = p2.toDouble();
        return jsonToMap(lab::physics::pllResultToJson(lab::physics::simulatePllCd4046(pp)));
    }
    if (k == "dds" || k == "ad9833") {
        lab::physics::DdsParams dp;
        if (p1.isValid()) dp.targetFreqHz = p1.toDouble();
        if (p2.isValid()) dp.mclkHz = p2.toDouble();
        return jsonToMap(lab::physics::ddsResultToJson(lab::physics::simulateDdsAd9833(dp)));
    }
    lab::physics::Ad633Params ap;
    if (k == "ad633_am") ap.mode = "am_modulator";
    else if (k == "ad633_dsb_sc") ap.mode = "dsb_sc";
    else if (k == "ad633_doubler") ap.mode = "frequency_doubler";
    else if (k == "ad633_dc") ap.mode = "dc_point";
    else return {{"ok", false}, {"error", "Modo RF desconocido"}};
    if (p1.isValid()) ap.y1V = p1.toDouble();
    if (p2.isValid()) ap.modIndex = p2.toDouble();
    return jsonToMap(lab::physics::ad633ResultToJson(lab::physics::simulateAd633Multiplier(ap)));
}

QVariantMap LabBridge::v4GenerateParametricCad(const QString& mode, const QString& material,
                                               double widthMm, double depthMm, double heightMm,
                                               int finCount, double powerW) const {
    lab::importers::ParametricCadParams cp;
    cp.mode = mode.toLower().toStdString();
    cp.material = material.toStdString();
    cp.widthMm = widthMm;
    cp.depthMm = depthMm;
    cp.heightMm = heightMm;
    cp.finCount = finCount;
    cp.powerDissipationW = powerW;
    return jsonToMap(lab::importers::parametricCadToJson(lab::importers::generateParametricCadModel(cp), true));
}

QVariantMap LabBridge::armCortexMRunDemo(int nMax) const {
    lab::mcu::ArmCortexMCore arm;
    arm.loadThumbWords(lab::mcu::ArmCortexMCore::buildSumAndUartDemoThumb(static_cast<std::uint8_t>(std::clamp(nMax, 1, 200))));
    const auto r = arm.run(5000);
    QVariantMap m = jsonToMap(arm.toJson());
    m["ok"] = r.ok;
    return m;
}

QVariantMap LabBridge::simulateMemoryHierarchyPreset(const QString& pattern) const {
    lab::mcu::MemoryHierarchyConfig cfg;
    std::vector<std::uint32_t> trace;
    if (pattern.toLower() != "strided" && pattern.toLower() != "sequential")
        return {{"ok", false}, {"error", "Patrón de memoria desconocido"}};
    if (pattern.toLower() == "strided") {
        for (int i = 0; i < 512; ++i) trace.push_back(static_cast<std::uint32_t>(i) * 4096u);
    } else {
        for (int p = 0; p < 4; ++p)
            for (std::uint32_t a = 0; a < 2048; a += 4) trace.push_back(a);
    }
    return jsonToMap(lab::mcu::memoryHierarchyToJson(lab::mcu::simulateMemoryHierarchy(cfg, trace)));
}

QVariantMap LabBridge::v4SimulateSensor(const QString& kind, double p1, double p2, const QString& payload) const {
    return jsonToMap(lab::physics::sensorSuiteToJson(
        lab::physics::simulateSensorDevice(kind.toLower().toStdString(), p1, p2, payload.toStdString())));
}

QVariantMap LabBridge::v4SolveRobot6Dof(bool solveIk, double txMm, double tyMm, double tzMm) const {
    return jsonToMap(lab::physics::robotArm6DofToJson(
        lab::physics::solveRobotArm6Dof({15.0, -20.0, 35.0, 0.0, 25.0, 0.0}, solveIk, {txMm, tyMm, tzMm})));
}

QVariantMap LabBridge::v4SimulateDisplay(const QString& kind, double p1, double p2) const {
    (void)p2;
    const std::string k = kind.toLower().toStdString();
    std::vector<std::uint32_t> data;
    if (k == "ws2812b") {
        const std::uint32_t grb = (p1 > 0.0) ? static_cast<std::uint32_t>(p1) : 0x00FF80u;
        for (int b = 23; b >= 0; --b) data.push_back(((grb >> b) & 1u) ? 800u : 400u);
    } else if (k == "ili9341") {
        data = {0x1002Au, 0, 0, 0, 1, 0x1002Bu, 0, 0, 0, 1, 0x1002Cu, 0xF800u, 0x07E0u, 0x001Fu};
    }
    return jsonToMap(lab::physics::displayPeripheralToJson(
        lab::physics::simulateDisplayPeripheral(k, data)));
}

QVariantMap LabBridge::v4SimulateVirtualInstrument(const QString& kind, double p1, double p2, double p3) const {
    return jsonToMap(lab::physics::virtualInstrumentToJson(
        lab::physics::simulateVirtualInstrument(kind.toLower().toStdString(), p1, p2, p3)));
}

QVariantMap LabBridge::v4SimulateAdvancedDevice(const QString& kind, double p1, double p2) const {
    return jsonToMap(lab::physics::advancedDeviceToJson(
        lab::physics::simulateAdvancedDevice(kind.toLower().toStdString(), p1, p2)));
}

QVariantMap LabBridge::v4RunMonteCarloTolerance(const QString& topology,
                                                double nom1, double tolPct1,
                                                double nom2, double tolPct2,
                                                int trials) const {
    return jsonToMap(lab::physics::monteCarloToleranceToJson(
        lab::physics::runMonteCarloPassiveTolerance(topology.toLower().toStdString(), nom1, tolPct1, nom2, tolPct2, trials, 2110u)));
}

QVariantMap LabBridge::v4AnalyzePassiveScale(const QString& kind, double valueSI, double freqHz,
                                             double currentA, double tempC) const {
    return jsonToMap(lab::physics::passiveScaleToJson(
        lab::physics::analyzePassiveFullRange(kind.toLower().toStdString(), valueSI, freqHz, currentA, tempC)));
}

QVariantMap LabBridge::v4SimulateSubsystem(const QString& domain, const QString& model) const {
    return jsonToMap(lab::physics::subsystemModelToJson(
        lab::physics::simulateSubsystemModel(domain.toLower().toStdString(), model.toLower().toStdString())));
}

QVariantMap LabBridge::v4SimulateSubsystem(const QString& domain, const QString& model, double p1) const {
    return jsonToMap(lab::physics::subsystemModelToJson(
        lab::physics::simulateSubsystemModel(domain.toLower().toStdString(), model.toLower().toStdString(), p1)));
}

QVariantMap LabBridge::v4SimulateSubsystem(const QString& domain, const QString& model,
                                           double p1, double p2) const {
    return jsonToMap(lab::physics::subsystemModelToJson(
        lab::physics::simulateSubsystemModel(domain.toLower().toStdString(), model.toLower().toStdString(), p1, p2)));
}

QVariantMap LabBridge::v4SimulateSubsystem(const QString& domain, const QString& model,
                                           double p1, double p2, double p3) const {
    return jsonToMap(lab::physics::subsystemModelToJson(
        lab::physics::simulateSubsystemModel(domain.toLower().toStdString(), model.toLower().toStdString(), p1, p2, p3)));
}

QVariantMap LabBridge::v4RunMcuMultiArch(const QString& arch, int param) const {
    return jsonToMap(lab::mcu::multiArchResultToJson(
        lab::mcu::runMultiArchProfile(arch.toLower().toStdString(), param)));
}

QVariantMap LabBridge::v4RunVhdlFpga(const QString& mode, double p1, double p2, const QString& payload) const {
    return jsonToMap(lab::digital::fpgaTargetResultToJson(
        lab::digital::runVhdlFpgaOrBomIc(mode.toLower().toStdString(), p1, p2, payload.toStdString())));
}

QVariantMap LabBridge::v4FpgaSynthPnr(const QString& verilogOrPreset, const QString& family,
                                     const QString& topModule) const {
    lab::digital::FpgaBuildRequest req;
    req.family = family.isEmpty() ? "ice40" : family.toLower().toStdString();
    req.topModule = topModule.toStdString();
    if (verilogOrPreset == QLatin1String("counter") || verilogOrPreset == QLatin1String("blink") || verilogOrPreset.isEmpty()) {
        req.verilogSource = "module top(input wire clk, input wire rst, output reg [3:0] q); "
                            "always @(posedge clk) if (rst) q <= 4'b0; else q <= q + 4'b1; endmodule\n";
        if (req.topModule.empty()) req.topModule = "top";
    } else {
        const fs::path p = toFsPath(verilogOrPreset);
        std::error_code ec;
        if (fs::is_regular_file(p, ec)) {
            std::ifstream ifs(p, std::ios::binary);
            std::ostringstream ss; ss << ifs.rdbuf();
            req.verilogSource = ss.str();
        } else {
            req.verilogSource = verilogOrPreset.toStdString();
        }
    }
    return jsonToMap(lab::digital::fpgaBuildResultToJson(lab::digital::runFpgaToolchainFlow(req)));
}

QVariantMap LabBridge::v4ScadaBusRun(const QString& scenario, double setpoint, int scans) const {
    return jsonToMap(lab::control::scadaClosedLoopResultToJson(
        lab::control::runScadaClosedLoopDemo(scenario.toStdString(), setpoint, scans > 0 ? scans : 16)));
}

QVariantMap LabBridge::v4EmFemAdaptive(const QString& geometry, int polyOrder, int maxLevels,
                                      double er, const QString& stepPath) const {
    lab::physics::AdaptiveFemParams p;
    p.geometry = geometry.isEmpty() ? "curved_coax" : geometry.toLower().toStdString();
    p.polyOrder = (polyOrder == 1) ? 1 : 2;
    p.maxLevels = std::clamp(maxLevels, 1, 5);
    p.er = er > 0.0 ? er : 2.25;
    if (!stepPath.isEmpty()) p.stepPath = toFsPath(stepPath).string();
    return jsonToMap(lab::physics::adaptiveFemResultToJson(lab::physics::solveEmFemAdaptive(p)));
}

QVariantMap LabBridge::v4QuantumTcadRun(const QString& node, const QString& architecture,
                                       double gateLengthNm, double vddV) const {
    lab::physics::QuantumTcadParams p;
    if (!node.isEmpty()) p.node = node.toLower().toStdString();
    if (!architecture.isEmpty()) p.architecture = architecture.toLower().toStdString();
    if (gateLengthNm > 0.0) p.gateLengthNm = gateLengthNm;
    if (vddV > 0.0) p.vddV = vddV;
    return jsonToMap(lab::physics::quantumTcadResultToJson(lab::physics::simulateQuantumTcad(p)));
}

QVariantMap LabBridge::v3ExportMs14(const QString& filePathOrUrl) const {
    const fs::path dst = toFsPath(filePathOrUrl);
    if (dst.empty()) return {{"ok", false}, {"error", "Ruta destino .ms14 vacia"}};
    const auto wr = lab::importers::exportBenchToMs14Bytes(m_state, "Lab Bench");
    if (!wr.ok) return {{"ok", false}, {"error", QString::fromStdString(wr.error)}};
    std::ofstream of(dst, std::ios::binary | std::ios::trunc);
    if (!of) return {{"ok", false}, {"error", "No se pudo escribir archivo .ms14"}};
    of.write(reinterpret_cast<const char*>(wr.bytes.data()), static_cast<std::streamsize>(wr.bytes.size()));
    of.close();
    const auto rep = lab::importers::importMs14Bytes(wr.bytes);
    return {
        {"ok", rep.ok},
        {"path", QString::fromStdString(dst.string())},
        {"bytes", static_cast<qint64>(wr.bytes.size())},
        {"dclRoundTripVerified", wr.dclRoundTripVerified},
        {"roundtripMapped", static_cast<int>(rep.mapped.size())},
        {"roundtripUnsupported", static_cast<int>(rep.unsupported.size())},
        {"formatStatus", QStringLiteral("INFERRED")},
    };
}

QVariantMap LabBridge::v3ExportPdsprj(const QString& filePathOrUrl) const {
    const fs::path dst = toFsPath(filePathOrUrl);
    if (dst.empty()) return {{"ok", false}, {"error", "Ruta destino .pdsprj vacia"}};
    std::vector<lab::importers::PdsExportDevice> devs{
        {"S_CLK", "LOGICSTATE", {{"Q0", "CLK"}}},
        {"S_MR",  "LOGICSTATE", {{"Q0", "MR"}}},
        {"S_DN",  "LOGICSTATE", {{"Q0", "DN"}}},
        {"S_LD",  "LOGICSTATE", {{"Q0", "LD"}}},
        {"U1",    "74LS193",    {{"UP", "CLK"}, {"DOWN", "DN"}, {"MR", "MR"}, {"LOAD", "LD"},
                                 {"Q0", "Q0"}, {"Q1", "Q1"}, {"Q2", "Q2"}, {"Q3", "Q3"}}},
        {"P0",    "LOGICPROBE", {{"D0", "Q0"}}},
        {"P1",    "LOGICPROBE", {{"D0", "Q1"}}},
    };
    const auto wr = lab::importers::exportPdsprjFromScratch(devs, "Lab Preview");
    if (!wr.ok) return {{"ok", false}, {"error", QString::fromStdString(wr.error)}};
    std::ofstream of(dst, std::ios::binary | std::ios::trunc);
    if (!of) return {{"ok", false}, {"error", "No se pudo escribir archivo .pdsprj"}};
    of.write(reinterpret_cast<const char*>(wr.bytes.data()), static_cast<std::streamsize>(wr.bytes.size()));
    of.close();
    return {
        {"ok", true},
        {"path", QString::fromStdString(dst.string())},
        {"bytes", static_cast<qint64>(wr.bytes.size())},
        {"roundTripVerified", wr.roundTripVerified},
        {"badEndpointCount", static_cast<int>(wr.badEndpointCount)},
        {"formatStatus", QStringLiteral("INFERRED_DIGITAL_PREVIEW")},
    };
}

QVariantMap LabBridge::v3RepairStl(const QString& inPathOrUrl, const QString& outPathOrUrl) const {
    const fs::path src = toFsPath(inPathOrUrl);
    const fs::path dst = toFsPath(outPathOrUrl);
    if (src.empty() || dst.empty()) return {{"ok", false}, {"error", "Se requieren rutas STL de entrada y salida"}};
    const auto rep = lab::importers::repairStlFile(src, dst);
    return jsonToMap(lab::importers::stlRepairReportToJson(rep));
}

QVariantMap LabBridge::runKiCadPcbDrc(const QString& pcbPathOrUrl) const {
    const fs::path pcbP = toFsPath(pcbPathOrUrl);
    std::error_code ec;
    if (!fs::is_regular_file(pcbP, ec)) return {{"ok", false}, {"error", "Archivo .kicad_pcb no encontrado"}};
    fs::path cliExe;
    for (const auto& cand : {
            fs::path("D:/DevTools/KiCad/10.0/bin/kicad-cli.exe"),
            fs::path("D:/DevTools/KiCad/9.0/bin/kicad-cli.exe"),
            fs::path("C:/Program Files/KiCad/10.0/bin/kicad-cli.exe")}) {
        if (fs::is_regular_file(cand, ec)) { cliExe = cand; break; }
    }
    if (cliExe.empty()) return {{"ok", false}, {"available", false}, {"error", "kicad-cli no encontrado"}};
    const fs::path tmpJson = fs::temp_directory_path(ec) / "lab3d_kicad_drc_report.json";
    const std::string cmd = "\"" + cliExe.string() + "\" pcb drc --severity-all --format json --output \"" +
                            tmpJson.string() + "\" \"" + pcbP.string() + "\"";
    const int rc = std::system(cmd.c_str());
    std::ifstream ifs(tmpJson, std::ios::binary);
    if (!ifs) return {{"ok", false}, {"available", true}, {"exitCode", rc}, {"error", "kicad-cli no genero reporte"}};
    std::ostringstream ss; ss << ifs.rdbuf();
    ifs.close();
    fs::remove(tmpJson, ec);
    QVariantMap out = jsonToMap(ss.str());
    out["ok"] = (rc == 0);
    out["available"] = true;
    out["exitCode"] = rc;
    return out;
}

QVariantMap LabBridge::v3InspectHdf5Datasets(const QString& filePathOrUrl) const {
    const fs::path p = toFsPath(filePathOrUrl);
    std::error_code ec;
    const auto sz = fs::file_size(p, ec);
    if (ec || sz > (32u << 20)) {
        return {{"ok", false}, {"error", "Archivo HDF5/MAT v7.3 inaccesible o supera limite de 32 MiB"}};
    }
    std::ifstream ifs(p, std::ios::binary);
    if (!ifs) return {{"ok", false}, {"error", "No se pudo abrir archivo HDF5/MAT v7.3"}};
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(sz));
    if (sz > 0) ifs.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(sz));
    return jsonToMap(lab::importers::hdf5ReadResultToJson(
        lab::importers::readHdf5DatasetsBytes(bytes)));
}

QVariantMap LabBridge::importKicadSchProject(const QString& filePathOrUrl) const {
    const fs::path p = toFsPath(filePathOrUrl);
    const auto r = lab::importers::importKicadSchFile(p);
    QVariantList nets;
    for (const auto& n : r.nets) nets.push_back(QString::fromStdString(n));
    return {
        {"ok", r.ok},
        {"error", QString::fromStdString(r.error)},
        {"elementCount", static_cast<int>(r.elements.size())},
        {"netCount", static_cast<int>(r.nets.size())},
        {"nets", nets},
        {"hierarchicalSheets", r.metadata.count("hierarchical_sheets") ? std::atoi(r.metadata.at("hierarchical_sheets").c_str()) : 0}
    };
}

QVariantMap LabBridge::exportF3dToStep(const QString& f3dPathOrUrl, const QString& outStepPathOrUrl) const {
    const fs::path src = toFsPath(f3dPathOrUrl);
    const fs::path dst = toFsPath(outStepPathOrUrl);
    const auto doc = lab::importers::inspectF3dFile(src);
    if (!doc.ok) return {{"ok", false}, {"error", QString::fromStdString(doc.error)}};
    const std::string stepText = lab::importers::exportF3dSmbToStepAp214(doc, dst.stem().string());
    std::ofstream ofs(dst, std::ios::binary | std::ios::trunc);
    if (!ofs || stepText.empty()) return {{"ok", false}, {"error", "No se pudo escribir archivo STEP AP214"}};
    ofs << stepText;
    return {{"ok", true}, {"bytes", static_cast<qint64>(stepText.size())},
            {"brepCount", static_cast<int>(doc.brepDetails.size())}, {"path", QString::fromStdString(dst.string())}};
}

QVariantMap LabBridge::exportF3dToMesh(const QString& f3dPathOrUrl, const QString& outMeshPathOrUrl) const {
    const fs::path src = toFsPath(f3dPathOrUrl);
    const fs::path dst = toFsPath(outMeshPathOrUrl);
    std::string ext = dst.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    std::string err;
    const bool ok = lab::importers::exportF3dOgsMesh(src, dst, ext == ".obj", &err);
    return {{"ok", ok}, {"error", QString::fromStdString(err)}, {"path", QString::fromStdString(dst.string())}};
}

bool LabBridge::setTransistorLevelIcs(bool enabled) {
    m_state.transistorLevelIcs = enabled;
    recompute(enabled ? QStringLiteral("Expansión a transistores activa") : QStringLiteral("Macromodelos rápidos activos"));
    return m_state.transistorLevelIcs;
}

QVariantMap LabBridge::verifyExportedKicadSch(const QString& filePathOrUrl) const {
    const fs::path p = toFsPath(filePathOrUrl);
    const auto imp = lab::importers::importKicadSchFile(p);
    if (!imp.ok) {
        return {{"ok", false}, {"verified", false}, {"error", QString::fromStdString(imp.error)}};
    }
    const int expectedMin = static_cast<int>(m_state.comps.size());
    const int importedElems = static_cast<int>(imp.elements.size());
    const bool matched = importedElems >= expectedMin && !imp.nets.empty();
    return {
        {"ok", true},
        {"verified", matched},
        {"expectedComponents", expectedMin},
        {"reimportedElements", importedElems},
        {"reimportedNets", static_cast<int>(imp.nets.size())},
        {"summary", matched
            ? QString("Reimportación verificada: %1 elementos y %2 redes").arg(importedElems).arg(imp.nets.size())
            : QString("Aviso: %1 elementos reimportados frente a %2 en banco").arg(importedElems).arg(expectedMin)}
    };
}

QVariantMap LabBridge::runRawNgspiceDeck(const QString& netlistText) const {
    const std::string deck = netlistText.toStdString();
    if (deck.empty()) return {{"ok", false}, {"error", "Netlist SPICE vacío"}};
    const auto parsed = lab::importers::importSpiceNetlistText(deck, "interactive_console.cir");
    if (!parsed.ok || parsed.elements.empty()) {
        return {{"ok", false}, {"error", QString::fromStdString(parsed.error.empty() ? "No se detectaron elementos SPICE válidos" : parsed.error)}};
    }
    const auto ng = lab::probeNgspice();
    std::string err;
    lab::Solution dc;
    QString backendName = QStringLiteral("native_mna");
    if (ng.available) {
        dc = lab::solveDCNgspice(parsed.elements, &err);
        if (dc.ok) backendName = QString::fromStdString(ng.version.empty() ? "ngspice-47" : ng.version);
    }
    if (!dc.ok) {
        dc = lab::solveDC(parsed.elements);
    }
    QVariantMap nodes;
    QStringList lines;
    lines << QString("Backend: %1 · Elementos: %2").arg(backendName).arg(parsed.elements.size());
    for (const auto& [k, v] : dc.nodeV) {
        nodes[QString::fromStdString(k)] = v;
        lines << QString("  V(%1) = %2 V").arg(QString::fromStdString(k)).arg(v, 0, 'f', 6);
    }
    for (const auto& [k, c] : dc.currents) {
        lines << QString("  I(%1) = %2 mA").arg(QString::fromStdString(k)).arg(c * 1000.0, 0, 'f', 4);
    }
    return {
        {"ok", dc.ok},
        {"backend", backendName},
        {"ngspiceAvailable", ng.available},
        {"elementCount", static_cast<int>(parsed.elements.size())},
        {"nodeVoltages", nodes},
        {"stdoutText", lines.join("\n")},
        {"error", QString::fromStdString(dc.ok ? "" : (err.empty() ? "No convergio punto de operacion DC" : err))}
    };
}

QVariantMap LabBridge::runParametricSweep(const QString& compId, double startVal, double stopVal, int steps) const {
    if (compId.isEmpty() || !std::isfinite(startVal) || !std::isfinite(stopVal) || startVal <= 0.0 || stopVal <= 0.0) {
        return {{"ok", false}, {"error", "Parámetros de barrido inválidos"}};
    }
    const int n = std::clamp(steps, 2, 25);
    const std::string sid = compId.toStdString();
    int targetIdx = -1;
    for (int i = 0; i < static_cast<int>(m_state.comps.size()); ++i) {
        if (m_state.comps[static_cast<std::size_t>(i)].id == sid) { targetIdx = i; break; }
    }
    if (targetIdx < 0) return {{"ok", false}, {"error", "Componente no encontrado: " + compId}};

    QVariantList vals, ch1Vpp, ch2Vpp, dmmVals;
    for (int k = 0; k < n; ++k) {
        const double frac = static_cast<double>(k) / static_cast<double>(n - 1);
        const double v = startVal + (stopVal - startVal) * frac;
        lab::LabBenchState copy = m_state;
        copy.comps[static_cast<std::size_t>(targetIdx)].nominal = v;
        copy.comps[static_cast<std::size_t>(targetIdx)].actual = v;
        const auto out = lab::advanceBench(copy);
        vals.push_back(v);
        ch1Vpp.push_back(out.ch1Acq.stats.vpp);
        ch2Vpp.push_back(out.ch2Acq.stats.vpp);
        dmmVals.push_back(out.dmmConnected ? out.dmmMain.value : 0.0);
    }
    return {
        {"ok", true},
        {"compId", compId},
        {"steps", n},
        {"values", vals},
        {"ch1Vpp", ch1Vpp},
        {"ch2Vpp", ch2Vpp},
        {"dmmValues", dmmVals}
    };
}

QVariantMap LabBridge::evalWaveformExpr(const QString& expr) const {
    const std::string src = expr.trimmed().toStdString();
    if (src.empty()) return {{"ok", false}, {"error", "Expresión vacía"}};
    const auto& out = m_hasFrozenScope ? m_frozenScopeOut : m_output;
    const auto& s1 = out.ch1Acq.samples;
    const auto& s2 = out.ch2Acq.samples;
    const std::size_t n = std::min(s1.size(), s2.size());
    if (n == 0) return {{"ok", false}, {"error", "Sin muestras activas en el osciloscopio"}};

    // Minimal recursive-descent evaluator over ch1, ch2, t and elementary math functions
    struct WfParser {
        const std::string& s;
        std::size_t pos = 0;
        double vCh1 = 0.0, vCh2 = 0.0, vT = 0.0;
        bool err = false;
        void skip() { while (pos < s.size() && std::isspace(static_cast<unsigned char>(s[pos]))) ++pos; }
        double parseExpr() {
            double v = parseTerm();
            for (;;) {
                skip();
                if (pos < s.size() && s[pos] == '+') { ++pos; v += parseTerm(); }
                else if (pos < s.size() && s[pos] == '-') { ++pos; v -= parseTerm(); }
                else break;
            }
            return v;
        }
        double parseTerm() {
            double v = parsePow();
            for (;;) {
                skip();
                if (pos < s.size() && s[pos] == '*') { ++pos; v *= parsePow(); }
                else if (pos < s.size() && s[pos] == '/') {
                    ++pos;
                    const double d = parsePow();
                    v = (std::fabs(d) > 1e-18) ? (v / d) : 0.0;
                } else break;
            }
            return v;
        }
        double parsePow() {
            double v = parseUnary();
            skip();
            if (pos < s.size() && s[pos] == '^') { ++pos; v = std::pow(v, parseUnary()); }
            return v;
        }
        double parseUnary() {
            skip();
            if (pos < s.size() && s[pos] == '+') { ++pos; return parseUnary(); }
            if (pos < s.size() && s[pos] == '-') { ++pos; return -parseUnary(); }
            return parsePrimary();
        }
        double parsePrimary() {
            skip();
            if (pos >= s.size()) { err = true; return 0.0; }
            if (s[pos] == '(') {
                ++pos;
                const double v = parseExpr();
                skip();
                if (pos < s.size() && s[pos] == ')') ++pos; else err = true;
                return v;
            }
            if (std::isdigit(static_cast<unsigned char>(s[pos])) || s[pos] == '.') {
                char* endp = nullptr;
                const double v = std::strtod(s.c_str() + pos, &endp);
                if (endp == s.c_str() + pos) { err = true; return 0.0; }
                pos = static_cast<std::size_t>(endp - s.c_str());
                return v;
            }
            if (std::isalpha(static_cast<unsigned char>(s[pos])) || s[pos] == '_') {
                const std::size_t st = pos;
                while (pos < s.size() && (std::isalnum(static_cast<unsigned char>(s[pos])) || s[pos] == '_')) ++pos;
                std::string id = s.substr(st, pos - st);
                for (char& ch : id) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                skip();
                if (pos < s.size() && s[pos] == '(') {
                    ++pos;
                    const double arg = parseExpr();
                    skip();
                    if (pos < s.size() && s[pos] == ')') ++pos; else err = true;
                    if (id == "abs") return std::fabs(arg);
                    if (id == "sin") return std::sin(arg);
                    if (id == "cos") return std::cos(arg);
                    if (id == "sqrt") return arg >= 0.0 ? std::sqrt(arg) : 0.0;
                    if (id == "log10") return arg > 1e-18 ? std::log10(arg) : -18.0;
                    if (id == "db" || id == "db20") return 20.0 * std::log10(std::max(1e-12, std::fabs(arg)));
                    err = true; return 0.0;
                }
                if (id == "ch1" || id == "v1") return vCh1;
                if (id == "ch2" || id == "v2") return vCh2;
                if (id == "t") return vT;
                if (id == "pi") return 3.14159265358979323846;
                err = true; return 0.0;
            }
            err = true;
            return 0.0;
        }
    };

    double vmin = 1e300, vmax = -1e300, sum = 0.0, sumSq = 0.0;
    QVariantList preview;
    const std::size_t stride = std::max<std::size_t>(1, n / 128);
    for (std::size_t i = 0; i < n; ++i) {
        WfParser p{src, 0, s1[i], s2[i], out.ch1Acq.dt * static_cast<double>(i), false};
        const double y = p.parseExpr();
        p.skip();
        if (p.err || p.pos != src.size() || !std::isfinite(y)) {
            return {{"ok", false}, {"error", "Sintaxis no válida en expresión de onda: " + expr}};
        }
        vmin = std::min(vmin, y);
        vmax = std::max(vmax, y);
        sum += y;
        sumSq += y * y;
        if (i % stride == 0) preview.push_back(y);
    }
    const double mean = sum / static_cast<double>(n);
    const double rms = std::sqrt(sumSq / static_cast<double>(n));
    return {
        {"ok", true},
        {"expr", expr},
        {"sampleCount", static_cast<int>(n)},
        {"min", vmin},
        {"max", vmax},
        {"vpp", vmax - vmin},
        {"mean", mean},
        {"rms", rms},
        {"samples", preview}
    };
}

QVariantMap LabBridge::inspectTwoPortTouchstone(const QString& filePathOrUrl) const {
    const fs::path p = toFsPath(filePathOrUrl);
    const auto ts = lab::importers::importTouchstoneFile(p);
    if (!ts.ok) return {{"ok", false}, {"error", QString::fromStdString(ts.error)}};
    QVariantList freqs, s11Db, s21Db;
    for (const auto& pt : ts.points) {
        freqs.push_back(pt.freqHz);
        const double m11 = (!pt.sMatrix.empty()) ? std::abs(pt.sMatrix[0]) : 0.0;
        const double m21 = (pt.sMatrix.size() >= 3) ? std::abs(pt.sMatrix[2]) : 0.0;
        s11Db.push_back(20.0 * std::log10(std::max(1e-12, m11)));
        s21Db.push_back(20.0 * std::log10(std::max(1e-12, m21)));
    }
    return {
        {"ok", true},
        {"ports", ts.nPorts},
        {"z0", ts.z0},
        {"pointCount", static_cast<int>(ts.points.size())},
        {"freqsHz", freqs},
        {"s11Db", s11Db},
        {"s21Db", s21Db}
    };
}

QVariantMap LabBridge::calcMicrostripInteractive(double widthMm, double heightMm, double er,
                                                 double thicknessMm, double freqGhz) const {
    if (!(widthMm > 0.0 && heightMm > 0.0 && er >= 1.0 && thicknessMm >= 0.0 && freqGhz > 0.0)) {
        return {{"ok", false}, {"error", "Dimensiones o frecuencia inválidas para microstrip"}};
    }
    const auto r = lab::schematics::calcMicrostripImpedance(widthMm, heightMm, thicknessMm, er);
    const double cMmPerNs = 299.792458;
    const double lambdaMm = cMmPerNs / (freqGhz * std::sqrt(std::max(1.0, r.erEff)));
    const double w50Mm = lab::schematics::solveMicrostripWidthMm(50.0, heightMm, thicknessMm, er);
    return {
        {"ok", r.ok},
        {"z0Ohms", r.z0Ohms},
        {"erEff", r.erEff},
        {"propDelayPsPerMm", r.propDelayPsPerMm},
        {"lambdaMm", lambdaMm},
        {"quarterWaveMm", lambdaMm * 0.25},
        {"widthFor50OhmMm", w50Mm}
    };
}

} // namespace lab3d
