// PCB edits never mutate the bench. Resolve the source topology again at each
// transaction boundary, especially before replacing a file on disk.
#include "LabBridge.h"
#include "schematics/pcb_impedance.h"

#include <QCryptographicHash>
#include <QFile>
#include <QFileInfo>
#include <QJSValue>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSaveFile>
#include <QUrl>

#include <algorithm>
#include <cmath>
#include <set>
#include <stdexcept>

namespace lab3d {
namespace {
using namespace lab::schematics;
using FpMap = std::map<std::string,std::string>;
constexpr qint64 maxDraftBytes = 2*1024*1024;

[[noreturn]] void reject(const QString& text) {
    throw std::invalid_argument(text.toStdString());
}

QVariantMap failure(const std::exception& e) {
    return {{"ok",false},{"ready",false},{"error",QString::fromUtf8(e.what())}};
}

QJsonObject json(const QVariantMap& input) {
    // A QML JS object passed as a QVariantMap may contain nested QJSValues.
    QJsonObject out;
    for (auto it=input.cbegin(); it!=input.cend(); ++it) {
        const auto& v = it.value();
        out[it.key()] = QJsonValue::fromVariant(v.metaType()==QMetaType::fromType<QJSValue>()
                                                ? v.value<QJSValue>().toVariant() : v);
    }
    return out;
}

double number(const QJsonObject& o, const QString& name) {
    const auto v=o.value(name);
    if (!v.isDouble() || !std::isfinite(v.toDouble())) reject("Dato numérico inválido: " + name);
    return v.toDouble();
}

QString field(const QJsonObject& o, const QString& name) {
    const auto result=o.value(name).toString();
    if (result.isEmpty() || result.size()>128 || result.trimmed()!=result || result.contains(QChar::Null))
        reject("Identificador inválido: " + name);
    return result;
}

QJsonArray array(const QJsonObject& o, const QString& name, qsizetype limit) {
    const auto v=o.value(name);
    if (!v.isArray() || v.toArray().size()>limit) reject("Lista inválida o demasiado grande: " + name);
    return v.toArray();
}

PcbLayout layoutOf(const QJsonObject& d) {
    PcbLayout layout;
    layout.width=number(d,"width");
    layout.height=number(d,"height");
    for (const auto item : array(d,"placements",512)) {
        const auto p=item.toObject();
        const auto turn=number(p,"turn");
        if (turn<0 || turn>3 || std::floor(turn)!=turn) reject("El giro debe ser de 0, 90, 180 o 270 grados.");
        layout.placements.push_back({field(p,"ref").toStdString(),number(p,"x"),number(p,"y"),static_cast<int>(turn)});
    }
    for (const auto item : array(d,"tracks",1024)) {
        const auto t=item.toObject();
        PcbTrack track{field(t,"from").toStdString(),field(t,"to").toStdString(),
                       field(t,"layer").toStdString(),number(t,"width"),{}};
        for (const auto bend : array(t,"bends",128)) {
            const auto p=bend.toObject();
            track.bends.push_back({number(p,"x"),number(p,"y")});
        }
        layout.tracks.push_back(std::move(track));
    }
    return layout;
}

// The original fanout need not be a chain and layout coordinates are NOT
// electrical. Only explicit wires may combine two different symbol pins.
lab::LabBenchState drawingBench(const QJsonObject& drawing, std::map<std::string,QString>& endpointLabels) {
    lab::LabBenchState bench;
    std::map<QString,std::string> pins;
    std::set<QString> ids;
    QString sourceId;
    auto wire=[&](const std::string& a, const std::string& b) {
        bench.wires.push_back({"W"+std::to_string(bench.wires.size()+1),a,b,0});
    };
    static const std::set<std::string> supported {
        "CH1","R","C","CP","L","D","LED","ZENER","NTC","LDR","SCHOTTKY","XTAL","BATTERY","FUSE",
        "BJT_NPN","BJT_PNP","NMOS","PMOS","POT"
    };
    for (const auto item : array(drawing,"parts",512)) {
        const auto p=item.toObject();
        const auto id=field(p,"id");
        const auto kind=field(p,"kind").toStdString();
        const auto value=number(p,"value");
        if (!ids.insert(id).second || id.contains('.') || !supported.contains(kind))
            reject(id + ": símbolo no admitido o repetido. El plano anterior se conserva.");
        if (value<0 || value>1.e18) reject(id + ": valor fuera de intervalo.");
        const auto stem="N"+std::to_string(ids.size());
        const auto a=stem+"A", b=stem+"B";
        pins[id+".a"]=a;
        pins[id+".b"]=b;
        if (kind=="CH1") {
            if (!sourceId.isEmpty() || value>32.) reject("Use una sola fuente CH1 de 0 a 32 V.");
            sourceId=id;
            bench.psu.voltage=value;
            if (p.contains("limitAmps")) bench.psu.ilimit=number(p,"limitAmps");
            wire("PSU_CH1_POS",a);
            wire("PSU_CH1_NEG",b);
        } else {
            lab::BenchComp c;
            c.kind=kind; c.id=id.toStdString();
            c.nominal=c.actual=value;
            c.a=a; c.b=b;
            const bool bipolar=kind=="BJT_NPN" || kind=="BJT_PNP";
            if (kind=="POT") {
                // Drawing order is A, B, W. Physical order is A, W, B.
                pins[id+".c"]=c.c=stem+"C";
            } else if (bipolar || kind=="NMOS" || kind=="PMOS") {
                // The drawing uses C-B-E or D-G-S, not an assumed vendor pinout.
                // Even an unwired E/S is a distinct, selectable physical pad.
                pins[id+".c"]=c.c=stem+"C";
                c.param2=value;
                c.subtype=(bipolar ? kind.substr(4)+" beta=" : kind+" |Vth|=") +
                          QString::number(value,'g',9).toStdString() + (bipolar ? "" : " V");
            }
            // This is a generic symbol, not a diode part-number selection.
            if (kind=="D" || kind=="LED" || kind=="SCHOTTKY" || kind=="ZENER")
                c.subtype=kind+" "+QString::number(value,'g',9).toStdString()+" V";
            if (kind=="FUSE") c.ratingA=value;
            if (kind=="CP") c.ratingV=0;
            bench.comps.push_back(std::move(c));
        }
    }
    std::set<std::pair<QString,QString>> links;
    for (const auto row : array(drawing,"wires",4096)) {
        const auto pair=row.toArray();
        const auto a=pair.at(0).toString(), b=pair.at(1).toString();
        if (pair.size()!=2 || !pins.contains(a) || !pins.contains(b) || a==b ||
            !links.emplace(std::min(a,b),std::max(a,b)).second)
            reject("Enlace incompleto, repetido o sin pin en el esquema: " + a + " – " + b);
        wire(pins.at(a),pins.at(b));
    }
    // A label belongs to its pin's already resolved net. Never feed names
    // into wire union: an alias such as GND must not short disconnected nets.
    if (!sourceId.isEmpty()) {
        pins[sourceId+".a"]="PSU_CH1_POS";
        pins[sourceId+".b"]="PSU_CH1_NEG";
    }
    if (drawing.contains("netLabels") && !drawing.value("netLabels").isObject())
        reject("Lista de etiquetas inválida.");
    const auto labels=drawing.value("netLabels").toObject();
    static const QRegularExpression validName(QStringLiteral("^[a-zA-Z][a-zA-Z0-9_+-]{0,15}$"));
    static const QRegularExpression reserved(QStringLiteral("^(N[0-9]+|V\\+)$"),QRegularExpression::CaseInsensitiveOption);
    std::set<QString> names;
    for (auto it=labels.constBegin(); it!=labels.constEnd(); ++it) {
        const auto text=it.value().toString();
        if (!pins.contains(it.key()) || text!=text.trimmed() || !validName.match(text).hasMatch() ||
            reserved.match(text).hasMatch() || !names.insert(text.toUpper()).second)
            reject("Revise la etiqueta del pin " + it.key() + ".");
        endpointLabels.emplace(pins.at(it.key()),text);
    }
    return bench;
}

struct Source {
    lab::LabBenchState state;
    FpMap footprints;
    std::vector<PcbPart> parts;
    QVariantMap reply;
};

void checkDrawingPinouts(const Source& src) {
    // resolveBench has already checked the exact (kind,library:footprint)
    // allowlist. Verify electrical roles AND terminal identity as well:
    // a resistor, CP and diode all have two holes but incompatible pin maps.
    static const std::map<std::string,std::string> expected{
        {"R","12"},{"C","12"},{"L","12"},{"XTAL","12"},{"CP","+-"},
        {"LED","KA"},{"ZENER","KA"},{"SCHOTTKY","KA"},{"D","KA"},
        {"BJT_NPN","CBE"},{"BJT_PNP","CBE"},{"NMOS","DGS"},{"PMOS","DGS"},{"POT","1W3"}
    };
    for (const auto& [id,fp] : src.footprints) {
        const auto part=std::ranges::find_if(src.parts,[&](const auto& p){return !p.source && p.id==id;});
        const auto comp=std::ranges::find_if(src.state.comps,[&](const auto& c){return c.id==id;});
        if (part==src.parts.end() || comp==src.state.comps.end() || part->footprint!=fp ||
            comp->kind!=part->kind || !expected.contains(part->kind))
            reject("Huella no validada para "+QString::fromStdString(id)+".");
        const auto& roles=expected.at(part->kind);
        const std::string* endpoints[]={&comp->a,&comp->b,&comp->c};
        if (roles=="KA") std::swap(endpoints[0],endpoints[1]);
        if (roles=="1W3") std::swap(endpoints[1],endpoints[2]);
        // A generic two-terminal drawing may have an extra, unconnected
        // physical land. Never let it substitute either live endpoint.
        const bool extraNC=part->footprint=="Package_TO_SOT_SMD:SOT-23" &&
            roles=="KA" && part->pads.size()==3 && part->pads[2].role=="NC" &&
            part->pads[2].net.empty() && part->pads[2].endpoint.empty();
        if (part->pads.size()!=roles.size() && !extraNC)
            reject("Cantidad incorrecta de pads para "+QString::fromStdString(id)+".");
        for (std::size_t i=0; i<roles.size(); ++i) {
            const auto& p=part->pads[i];
            if (p.number!=std::to_string(i+1) || p.role!=roles.substr(i,1) || p.endpoint!=*endpoints[i])
                reject("Revise el orden de las patillas de "+QString::fromStdString(id)+".");
        }
    }
}

Source sourceOf(const lab::LabBenchState& bench, const QVariantMap& fps, const QJsonObject& d,
                bool requireRevision=true) {
    const auto mode=field(d,"source");
    Source src;
    std::map<std::string,QString> endpointLabels;
    if (mode=="drawing") {
        const auto drawing=d.value("drawing").toObject();
        src.state=drawingBench(drawing,endpointLabels);
        if (drawing.contains("footprints") && !drawing.value("footprints").isObject())
            reject("Lista de huellas inválida.");
        const auto selection=drawing.value("footprints").toObject();
        if (selection.size()>512) reject("Demasiadas huellas.");
        for (auto it=selection.constBegin(); it!=selection.constEnd(); ++it)
            src.footprints.emplace(it.key().toStdString(),field(selection,it.key()).toStdString());
    } else if (mode=="bench") {
        src.state=bench;
        for (auto it=fps.cbegin(); it!=fps.cend(); ++it) {
            const auto fp=it.value().toString().trimmed();
            if (!fp.isEmpty()) src.footprints[it.key().toStdString()]=fp.toStdString();
        }
    } else reject("Origen de placa desconocido.");
    src.parts=describeBenchPcb(src.state,src.footprints);
    if (mode=="drawing") checkDrawingPinouts(src);
    std::map<std::string,QString> aliases;
    for (const auto& p : src.parts) for (const auto& pad : p.pads) {
        auto it=endpointLabels.find(pad.endpoint);
        if (it!=endpointLabels.end() && (pad.net.empty() || !aliases.emplace(pad.net,it->second).second))
            reject("Una red admite una sola etiqueta. Revise el esquema.");
    }
    if (aliases.size()!=endpointLabels.size()) reject("No se encontró el terminal de una etiqueta.");
    QJsonArray list,identity;
    std::size_t compIndex=0;
    for (const auto& part : src.parts) {
        // describeBenchPcb emits sources first, then one part per original component.
        const auto* comp=part.source ? nullptr : &src.state.comps.at(compIndex++);
        QJsonArray pads,v1Pads;
        for (const auto& pad : part.pads) {
            QJsonObject p{{"number",QString::fromStdString(pad.number)},
                                   {"role",QString::fromStdString(pad.role)},
                                   {"key",QString::fromStdString(part.ref+"."+pad.number)},
                                   {"net",QString::fromStdString(pad.net)},
                                   {"endpoint",QString::fromStdString(pad.endpoint)}};
            // Omit an absent alias so pre-label .tecpcb fingerprints still match.
            if (auto it=aliases.find(pad.net); it!=aliases.end()) p["label"]=it->second;
            if (pad.offsetY!=0.) p["offsetY"]=pad.offsetY;
            if (part.kind=="POT" && part.circularFirst) {
                p["circular"]=true;
                p["drill"]=part.drill;
            }
            // Saved revisions predate the triangular SOT-23 artwork and
            // its NC copper. Keep the electrical fingerprint, never stale XY.
            if (pad.offsetX) {
                auto oldPad=p;
                oldPad.remove("offsetY");
                if (pad.role!="NC") v1Pads.append(oldPad);
                p["offsetX"]=*pad.offsetX;
            } else v1Pads.append(p);
            pads.append(p);
        }
        QJsonObject entry{{"ref",QString::fromStdString(part.ref)},{"id",QString::fromStdString(part.id)},
                                {"kind",QString::fromStdString(part.kind)},{"value",QString::fromStdString(part.value)},
                                {"footprint",QString::fromStdString(part.footprint)},{"source",part.source},
                                {"pitch",part.pitch},{"padWidth",part.v1Width},{"padHeight",part.v1Height},{"pads",pads}};
        // Keep .tecpcb v1 source identity stable. Geometry is not imported
        // from the file: always recompute it, and DRC, from the chosen package.
        auto v1Entry=entry;
        v1Entry["pads"]=v1Pads;
        // Only the v1 fingerprint keeps the old labels for unspecified MOSFETs.
        // Keep the actual subtype, footprint, pin numbers and nets in the digest.
        if (comp && comp->subtype.empty()) {
            if (part.kind=="NMOS") v1Entry["value"]=QStringLiteral("2N7000");
            else if (part.kind=="PMOS") v1Entry["value"]=QStringLiteral("BS250");
        }
        identity.append(v1Entry);
        entry["padWidth"]=part.padWidth;
        entry["padHeight"]=part.padHeight;
        entry["drill"]=part.drill;
        entry["corner"]=part.corner;
        entry["libraryPads"]=part.libraryPads;
        if (part.courtyard) {
            const auto& shape=*part.courtyard;
            entry["courtyard"]=QJsonObject{{"x1",shape.x1},{"y1",shape.y1},
                                          {"x2",shape.x2},{"y2",shape.y2},{"radius",shape.radius}};
        }
        list.append(entry);
    }
    // Include exact, unrounded nominal values. Do not invalidate a board
    // on scope refresh, a mouse-over, a measurement or a simulation tick.
    QJsonArray exact;
    for (const auto& c : src.state.comps)
        exact.append(QJsonArray{c.nominal,c.param2,c.ratingA,c.ratingV,QString::fromStdString(c.subtype)});
    for (const auto& p : src.parts) if (p.source) {
        if (p.kind=="PSU_CH1") exact.append(QJsonArray{src.state.psu.voltage,src.state.psu.ilimit});
        else if (p.kind=="PSU_CH2") exact.append(QJsonArray{src.state.psu.ch2Voltage,src.state.psu.ch2Ilimit});
        else {
            const auto& g=p.kind=="GEN_CH1" ? src.state.gen : src.state.gen2;
            exact.append(QJsonArray{g.vpp,g.freq,g.offset,g.phaseDeg,g.duty});
        }
    }
    const auto payload=QJsonDocument(QJsonArray{mode,identity,exact}).toJson(QJsonDocument::Compact);
    const auto revision=QString::fromLatin1(QCryptographicHash::hash(payload,QCryptographicHash::Sha256).toHex());
    if (requireRevision && revision!=field(d,"revision"))
        reject("Cambió el circuito de origen. Recupere esa versión o actualice la placa antes de exportar.");
    src.reply={{"ok",true},{"source",mode},{"revision",revision},{"parts",list.toVariantList()}};
    return src;
}

QVariantMap asReview(const PcbReview& r, const PcbLayout& layout) {
    QVariantList locations;
    for (const auto& loc : r.locations) {
        QVariantMap row{{"kind",QString::fromStdString(loc.kind)},
                        {"track",loc.track},{"peer",loc.peer},{"pad",QString::fromStdString(loc.pad)},
                        {"part",QString::fromStdString(loc.part)},{"other",QString::fromStdString(loc.other)}};
        if (!loc.kind.empty()) {
            row["x"]=loc.point.x;
            row["y"]=loc.point.y;
        }
        if (loc.track>=0) {
            const auto& t=layout.tracks.at(static_cast<std::size_t>(loc.track));
            row["from"]=QString::fromStdString(t.from);
            row["to"]=QString::fromStdString(t.to);
            row["layer"]=QString::fromStdString(t.layer);
        }
        if (loc.peer>=0) {
            const auto& t=layout.tracks.at(static_cast<std::size_t>(loc.peer));
            row["peerFrom"]=QString::fromStdString(t.from);
            row["peerTo"]=QString::fromStdString(t.to);
        }
        locations.append(row);
    }
    QVariantList airwires;
    for (const auto& [from,to] : r.airwires)
        airwires.append(QVariantMap{{"from",QString::fromStdString(from)},{"to",QString::fromStdString(to)}});
    const auto& m=r.mounting;
    QVariantList conflicts;
    QStringList affected;
    for (const auto& c : m.conflicts)
        conflicts.append(QVariantMap{{"a",QString::fromStdString(c.a)},
                                     {"b",QString::fromStdString(c.b)},{"gapMm",c.gapMm}});
    for (const auto& ref : m.affected) affected << QString::fromStdString(ref);
    const QVariantMap mounting{{"known",m.known},{"unknown",m.unknown},{"placed",m.placed},
                               {"count",m.count},{"conflicts",conflicts},{"affected",affected}};
    QStringList issues;
    for (const auto& problem : r.issues) issues << QString::fromStdString(problem);
    return {{"ok",true},{"ready",r.ready()},{"unplaced",r.unplaced},{"unrouted",r.unrouted},
            {"disconnected",r.disconnected},{"singletonNets",r.singletonNets},{"copperLength",r.copperLength},
            {"issues",issues},{"locations",locations},{"issuesTruncated",r.issuesTruncated},
            {"airwires",airwires},{"mounting",mounting}};
}

QString localFile(const QString& url) {
    const auto path=url.startsWith("file:",Qt::CaseInsensitive) ? QUrl(url).toLocalFile() : url;
    if (path.isEmpty() || !QFileInfo(path).isAbsolute()) reject("Seleccione un archivo local.");
    return path;
}
} // namespace

QVariantMap LabBridge::pcbDesignSource() const {
    try { return sourceOf(m_state,m_instanceFootprints,{{"source","bench"}},false).reply; }
    catch (const std::exception& e) { return failure(e); }
}

QVariantMap LabBridge::pcbDesignFromDrawing(const QVariantMap& drawing) const {
    try { return sourceOf(m_state,{},{{"source","drawing"},{"drawing",json(drawing)}},false).reply; }
    catch (const std::exception& e) { return failure(e); }
}

QVariantMap LabBridge::inspectPcbDesign(const QVariantMap& design) const {
    try {
        const auto d=json(design);
        const auto src=sourceOf(m_state,m_instanceFootprints,d);
        const auto layout=layoutOf(d);
        return asReview(inspectPcbLayout(src.parts,layout),layout);
    } catch (const std::exception& e) { return failure(e); }
}

bool LabBridge::savePcbDesign(const QString& fileUrl, const QVariantMap& design) {
    try {
        const auto path=localFile(fileUrl);
        const auto d=json(design);
        const auto src=sourceOf(m_state,m_instanceFootprints,d);
        const auto layout=layoutOf(d);
        const bool board=path.endsWith(".kicad_pcb",Qt::CaseInsensitive);
        QByteArray data;
        if (board) {
            const int reqLayers = d.value("copperLayers").toInt(2);
            data = QByteArray::fromStdString(exportManualKiCadPcb(
                src.state, layout, src.footprints,
                reqLayers >= 4 ? "EL-2110 | Placa multicapa FR-4 · validar encapsulados y DRC"
                               : "EL-2110 | Placa didáctica · validar encapsulados y DRC",
                reqLayers));
        } else if (path.endsWith(".tecpcb",Qt::CaseInsensitive)) {
            inspectPcbLayout(src.parts,layout);
            data=QJsonDocument(QJsonObject{{"format","EL2110-PCB"},{"version",1},{"design",d}}).toJson();
            if (data.size()>maxDraftBytes) reject("Borrador mayor a 2 MiB.");
        } else reject("Use .tecpcb para el borrador o .kicad_pcb para KiCad.");
        QSaveFile file(path);
        if (!file.open(QIODevice::WriteOnly) || file.write(data)!=data.size() || !file.commit())
            reject("No se pudo guardar la placa: " + file.errorString());
        m_notice=(board ? QStringLiteral("Placa exportada: ") : QStringLiteral("Borrador guardado: ")) + path;
        emit stateChanged();
        return true;
    } catch (const std::exception& e) {
        m_notice=QString::fromUtf8(e.what());
        emit stateChanged();
        return false;
    }
}

QVariantMap LabBridge::exportPcbGerberDrill(const QString& dirUrl, const QVariantMap& design) {
    try {
        const auto dirPath = localFile(dirUrl);
        const auto d = json(design);
        const auto src = sourceOf(m_state, m_instanceFootprints, d);
        const auto layout = layoutOf(d);
        const auto res = exportPcbGerberAndDrill(
            src.state, &layout, src.footprints,
            std::filesystem::u8path(dirPath.toUtf8().constData()));
        QVariantList files;
        for (const auto& f : res.filesWritten) files.push_back(QString::fromStdString(f));
        m_notice = res.ok
            ? QStringLiteral("Gerber RS-274X + NC-Drill exportados (%1 archivos, %2 taladros)")
                  .arg(files.size()).arg(res.drillHits)
            : QString::fromStdString(res.error);
        emit stateChanged();
        return {{"ok", res.ok}, {"error", QString::fromStdString(res.error)},
                {"files", files}, {"drillHits", res.drillHits}, {"apertureCount", res.apertureCount}};
    } catch (const std::exception& e) {
        m_notice = QString::fromUtf8(e.what());
        emit stateChanged();
        return failure(e);
    }
}

QVariantMap LabBridge::loadPcbDesign(const QString& fileUrl) const {
    try {
        const auto path=localFile(fileUrl);
        if (!path.endsWith(".tecpcb",Qt::CaseInsensitive)) reject("Abra un borrador .tecpcb.");
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly)) reject("No se pudo abrir el borrador: " + f.errorString());
        const auto raw=f.read(maxDraftBytes+1);
        if (raw.size()>maxDraftBytes || f.error()!=QFile::NoError) reject("No se pudo leer el borrador de hasta 2 MiB.");
        const auto doc=QJsonDocument::fromJson(raw).object();
        if (doc.value("format").toString()!="EL2110-PCB" || doc.value("version").toInt()!=1)
            reject("No corresponde a un borrador de placa versión 1.");
        const auto d=doc.value("design").toObject();
        auto src=sourceOf(m_state,m_instanceFootprints,d);
        const auto layout=layoutOf(d);
        src.reply["review"]=asReview(inspectPcbLayout(src.parts,layout),layout);
        src.reply["design"]=d.toVariantMap();
        return src.reply;
    } catch (const std::exception& e) { return failure(e); }
}

QVariantMap LabBridge::pcbImpedanceSummary(int copperLayers, double traceWidthMm, double diffSpacingMm) const {
    const int nL = std::clamp(copperLayers, 2, 8) & ~1;
    const auto st = standardFr4Stackup(nL, 4.4, 0.02);
    double hMm = 0.20;
    double dielectricEr = 4.4;
    for (const auto& ly : st.layers) {
        if ((ly.type == "core" || ly.type == "prepreg") && ly.thicknessMm > 0.01) {
            hMm = ly.thicknessMm; dielectricEr = ly.er; break;
        }
    }
    const double w = std::clamp(traceWidthMm, 0.08, 4.0);
    const double s = std::clamp(diffSpacingMm, 0.10, 2.0);
    const auto ms = calcMicrostripImpedance(w, hMm, 0.035, dielectricEr);
    const auto dm = calcDiffMicrostripImpedance(w, s, hMm, 0.035, dielectricEr);
    const double w50 = solveMicrostripWidthMm(50.0, hMm, 0.035, dielectricEr);
    const double wd90 = solveDiffMicrostripWidthMm(90.0, s, hMm, 0.035, dielectricEr);
    QStringList layerNames;
    for (const auto& name : st.copperLayerNames) layerNames << QString::fromStdString(name);
    return {
        {"ok", ms.ok && dm.ok},
        {"copperLayers", st.copperLayers},
        {"totalThicknessMm", st.totalThicknessMm},
        {"dielectricHMm", hMm},
        {"er", dielectricEr},
        {"z0Ohms", ms.z0Ohms},
        {"zDiffOhms", dm.zDiffOhms},
        {"w50Mm", w50},
        {"wDiff90Mm", wd90},
        {"layerNames", layerNames},
    };
}
} // namespace lab3d
