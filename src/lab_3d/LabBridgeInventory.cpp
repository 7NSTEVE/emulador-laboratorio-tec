#include "LabBridge.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QJsonDocument>
#include <QLocale>
#include <QSaveFile>
#include <QUrl>
#include <algorithm>
#include <QByteArrayList>
#include <QSet>
#include <cmath>

// Physical inventory only: no draft, PCB footprint defaults, or inferred
// “missing” components. A seated but electrically open part is still here.
namespace lab3d {
namespace {

QString number(double d) {
    return QLocale::c().toString(d, 'g', QLocale::FloatingPointShortest);
}

QString valueText(double value, const QString& unit) {
    static const QStringList symbols{"p","n","µ","m","","k","M","G","T"};
    if (!std::isfinite(value)) return QStringLiteral("sin valor");
    int order=0;
    const auto mag=std::abs(value);
    if (mag>0.) order=std::clamp(int(std::floor(std::log10(mag)/3.)), -4, 4);
    auto text=QString::number(value/std::pow(1000.,order),'g',8);
    return text.replace('.',',') + " " + symbols.at(order+4) + unit;
}

// Keep the original terminal separately: endpointLabel intentionally combines
// the two grounded generator shields, which is wrong in a physical wiring list.
QString socketText(const QString& endpoint) {
    if (endpoint.startsWith("H:") || endpoint.startsWith("RAIL:"))
        return QString::fromStdString(lab::endpointLabel(endpoint.toStdString()));
    return endpoint;
}

QString pinRole(const QString& type,int index) {
    if (type=="channel") return index==0 ? "Salida" : index==1 ? "Retorno" : "";
    if (type=="CP" || type=="BATTERY" || type=="PV_PANEL")
        return index==0 ? "Positivo" : index==1 ? "Negativo" : "";
    if (type=="LED" || type=="ZENER" || type=="D" || type=="SCHOTTKY")
        return index==0 ? "Ánodo" : index==1 ? "Cátodo" : "";
    if (type=="SHUNT")
        return index==0 ? "Fuerza +" : index==1 ? "Fuerza −" : index==2 ? "Medida +" : index==3 ? "Medida −" : "";
    if (type=="POT") return index==0 ? "Extremo 1" : index==1 ? "Extremo 3" : index==2 ? "Cursor 2" : "";
    if (type=="BJT_NPN" || type=="BJT_PNP")
        return index==0 ? "Colector" : index==1 ? "Base" : index==2 ? "Emisor" : "";
    if (type=="NMOS" || type=="PMOS")
        return index==0 ? "Drenador" : index==1 ? "Compuerta" : index==2 ? "Fuente" : "";
    return {};
}

QString jack(const QString& name) {
    if (name=="PSU_POS") return "PSU_CH1_POS";
    if (name=="PSU_NEG") return "PSU_CH1_NEG";
    return name;
}

struct Rows {
    QSet<QString> jacks;
    QHash<QByteArray,qsizetype> byModel;
    struct Group {
        QVariantMap shared;
        QVariantList instances;
        QStringList references, details;
    };
    QList<Group> groups;

    void append(const QVariantMap& shared, QVariantMap entry, const QStringList& endpoints,
                bool raisedA=false, bool raisedB=false) {
        const auto key=QJsonDocument::fromVariant(shared).toJson(QJsonDocument::Compact);
        if (!byModel.contains(key)) {
            byModel.insert(key,groups.size());
            groups.append(Group{shared,{},{},{}});
        }
        auto& group=groups[byModel.value(key)];
        const auto id=entry.value("id").toString();
        QStringList detail{id};
        if (!entry.value("effective").toString().isEmpty())
            detail << "Efectivo: " + valueText(entry.value("effective").toDouble(),shared.value("unit").toString());
        for (qsizetype pin=0;pin<endpoints.size();++pin) {
            const auto& raw=endpoints.at(pin);
            if (raw.isEmpty() && pin>1) continue;
            const auto code=QString(QStringLiteral("ABCDE").at(pin));
            const auto role=pinRole(shared.value("kind").toString(),int(pin));
            const bool lifted=(pin==0 && raisedA) || (pin==1 && raisedB);
            const auto state=raw.isEmpty() ? QStringLiteral("sin asignar") :
                             lifted ? QStringLiteral("abierta") : QStringLiteral("asignada");
            entry["raw"+code]=raw;
            entry["role"+code]=role;
            entry["state"+code]=state;
            if (!raw.isEmpty() && !lifted) jacks.insert(jack(raw));
            detail << code + (role.isEmpty() ? "" : " ("+role+")") + ": " +
                (raw.isEmpty() ? state : socketText(raw)+(lifted ? " · abierta" : ""));
        }
        if (!entry.value("failure").toString().isEmpty()) detail << "Avería: "+entry.value("failure").toString();
        if (!entry.value("tag").toString().isEmpty()) detail << "Etiqueta: "+entry.value("tag").toString();
        if (!entry.value("guide").toString().isEmpty()) detail << "Guía no conductora: "+socketText(entry.value("guide").toString());
        if (!entry.value("configuration").toString().isEmpty()) detail << entry.value("configuration").toString();
        entry["detail"]=detail.join(" · ");
        group.references << id;
        group.details << entry.value("detail").toString();
        group.instances.append(entry);
    }
};

void addPart(Rows& rows, const lab::BenchComp& part,const lab::LabBenchState& bench) {
    const auto kind=QString::fromStdString(part.kind), subtype=QString::fromStdString(part.subtype);
    const bool ohms=kind=="R" || kind=="POT" || kind=="NTC" || kind=="LDR" || kind=="SHUNT";
    const bool farads=kind=="C" || kind=="CP";
    const bool passive=ohms || farads || kind=="L";
    static const QHash<QString,QString> descriptions{
        {"R","Resistencia"},{"C","Capacitor"},{"CP","Capacitor polarizado"},{"L","Inductor"},
        {"LED","LED"},{"D","Diodo"},{"ZENER","Diodo Zener"},{"POT","Potenciómetro"},{"NTC","NTC a 25 °C"},
        {"LDR","LDR a 10 lx"},{"FUSE","Fusible"},{"SW","Interruptor"},{"SHUNT","Shunt"},
        {"BATTERY","Batería"},{"XTAL","Cristal"},{"BJT_NPN","Transistor NPN"},{"BJT_PNP","Transistor PNP"},
        {"NMOS","MOSFET N"},{"PMOS","MOSFET P"},{"OPAMP","Amplificador operacional"},
        {"GATE","Compuerta lógica"},{"ANALOG_SWITCH","Interruptor analógico"}};
    QString label=descriptions.value(kind,kind);
    if (!subtype.isEmpty() && subtype!=kind) label+=" "+subtype;
    QVariantMap shared{{"section","Componentes"},{"kind",kind},{"subtype",subtype}};
    QVariantMap row{{"id",QString::fromStdString(part.id)},{"tag",QString::fromStdString(part.tag)},
                    {"failure",QString::fromStdString(part.failure)}};
    // These raw state parameters are retained even for uncommon models for
    // which there is no unambiguous dimension for the first parameter.
    shared["model1"]=number(part.nominal);
    shared["model2"]=number(part.param2);
    if (passive || kind=="BATTERY" || kind=="LED" || kind=="ZENER" || kind=="XTAL" || kind=="FUSE") {
        const QString unit=ohms ? "Ω" : farads ? "F" : kind=="L" ? "H" :
                           kind=="FUSE" ? "A" : kind=="XTAL" ? "Hz" : "V";
        double value=part.nominal;
        if (kind=="ZENER") value=part.param2>.5 ? part.param2 : (part.nominal>.5 ? part.nominal : 5.1);
        if (kind=="FUSE") value=part.ratingA>.01 ? part.ratingA : 1.;
        if (kind=="LED") value=std::clamp(part.nominal,1.5,3.6);
        if (kind=="XTAL" && value<=1.e3) value=16.e6;
        shared["nominal"]=number(value);
        shared["unit"]=unit;
        label+=" · "+valueText(value,unit);
    }
    if (passive) {
        auto effective=part.actual>0 ? part.actual : part.nominal;
        row["actual"]=number(effective);
        if (kind=="SHUNT") effective=std::max(1.e-4, effective>0. ? effective : .1);
        if (kind=="NTC") effective=lab::ntcResistance(effective,bench.sensorC);
        if (kind=="LDR") effective=lab::ldrResistance(effective,bench.lightLux);
        row["effective"]=number(effective);
        shared["tolerance"]=number(part.tolPct);
        label+=" ±"+number(part.tolPct).replace('.',',')+" %";
    }
    if (farads) shared["esr"]=number(part.esr);
    if (kind=="CP") {
        shared["voltage"]=number(part.ratingV);
        label+=" · "+valueText(part.ratingV,"V");
    }
    if (kind=="R" || kind=="POT" || kind=="SHUNT") {
        shared["power"]=number(part.ratedPowerW);
        label+=" · "+valueText(part.ratedPowerW,"W");
    }
    if (kind=="POT") row["configuration"]="Cursor: "+number(100.*part.potPos)+" %";
    if (kind=="NTC") row["configuration"]="Temperatura: "+number(bench.sensorC)+" °C";
    if (kind=="LDR") row["configuration"]="Iluminación: "+number(bench.lightLux)+" lx";
    if (kind=="SW") row["configuration"]=part.param2>=.5 ? "Cerrado" : "Abierto";
    if (kind=="LED") {
        shared["color"]=QString::fromStdString(part.ledHex);
        shared["current"]=number(part.ratingA>0 && part.ratingA<.5 ? part.ratingA : .030);
        shared["power"]=number(part.ratedPowerW>0. && std::abs(part.ratedPowerW-.25)>1.e-9 ? part.ratedPowerW : .080);
        label+=" · "+shared.value("color").toString();
    }
    shared["label"]=label;
    rows.append(shared,row,{QString::fromStdString(part.a),QString::fromStdString(part.b),
                            QString::fromStdString(part.c),QString::fromStdString(part.d),
                            QString::fromStdString(part.e)},
                 part.pinADisconnected || part.lifted=="a",part.pinBDisconnected || part.lifted=="b");
}

void appendInventoryWire(Rows& rows,const lab::BenchWire& wire) {
    const QString a=QString::fromStdString(wire.a), b=QString::fromStdString(wire.b);
    const auto onBoard=[](const QString& s){return s.startsWith("H:") || s.startsWith("RAIL:") || s.startsWith("BP:");};
    const auto role=onBoard(a) && onBoard(b) ? QStringLiteral("Puente") : QStringLiteral("Cable");
    static const QStringList colours{"Rojo","Negro","Amarillo","Verde","Azul"};
    auto colour=colours.value(wire.color,"Color "+QString::number(wire.color));
    QVariantMap shared{{"section","Cables"},{"kind","wire"},{"color",colour},{"label",role+" · "+colour}};
    rows.append(shared,{{"id",QString::fromStdString(wire.id)},{"guide",QString::fromStdString(wire.bendGuide)}},{a,b});
}

int addChannels(Rows& rows, const lab::LabBenchState& board) {
    int count=0;
    for (int i=0;i<4;++i) {
        const QString id=i==0 ? "CH1" : i==1 ? "CH2" : i==2 ? "GEN" : "GEN2";
        const QString a=i<2 ? "PSU_"+id+"_POS" : id+"_OUT", b=i<2 ? "PSU_"+id+"_NEG" : id+"_GND";
        const bool pos=rows.jacks.contains(a), neg=rows.jacks.contains(b);
        if (!pos && !neg) continue;
        auto label=(i<2 ? QStringLiteral("GPE-2323 · ") : QStringLiteral("Generador · "))+id;
        bool on=false;
        QVariantMap source{{"id",id}};
        if (i<2) {
            const auto& s=board.psu;
            on=s.on && (i==0 ? s.ch1On : s.ch2On);
            source["sourceV"]=number(i==0?s.voltage:s.ch2Voltage);
            source["sourceI"]=number(i==0?s.ilimit:s.ch2Ilimit);
            label+=" · "+valueText(i==0?s.voltage:s.ch2Voltage,"V")+" · límite "+valueText(i==0?s.ilimit:s.ch2Ilimit,"A");
        } else {
            const auto& g=i==2 ? board.gen : board.gen2;
            on=board.genPower && g.on;
            source["freq"]=number(g.freq);
            source["amp"]=number(g.vpp);
            source["offset"]=number(g.offset);
            source["phase"]=number(g.phaseDeg);
            source["duty"]=number(g.duty);
            source["load"]=g.load50 ? "50 Ω" : "Alta impedancia";
            label+=" · "+QString::fromStdString(g.wave)+" · "+valueText(g.freq,"Hz")+" · "+valueText(g.vpp,"Vpp");
        }
        source["configuration"]=on ? "Ajuste de salida: encendida" : "Ajuste de salida: apagada";
        rows.append({{"section","Fuentes conectadas"},{"kind","channel"},{"label",label}},source,
                    {pos?a:QString{},neg?b:QString{}});
        ++count;
    }
    return count;
}

// Quote every cell, and escape text that a spreadsheet might execute. Values
// generated internally retain their signs and decimal point as SI numbers.
QByteArray cell(QString text,bool numeric=false) {
    if (!numeric) {
        QStringView clean(text);
        while (!clean.isEmpty() && (clean.front().isSpace() || clean.front().category()==QChar::Other_Format ||
                                     clean.front().category()==QChar::Other_Control))
            clean=clean.sliced(1);
        if ((!clean.isEmpty() && QStringLiteral("=+-@＝＋－＠").contains(clean.front())) ||
            text.startsWith('\t') || text.startsWith('\r') || text.startsWith('\n'))
            text.prepend('\'');
    }
    return '"' + text.replace('"',"\"\"").toUtf8() + '"';
}

QByteArray encodeCsv(const QVariantList& rows) {
    struct Column {QString key,name; bool numeric=false;};
    QList<Column> columns{
        {"section","Sección"},{"id","Referencia"},{"quantity","Cantidad",true},{"label","Componente"},
        {"kind","Tipo"},{"subtype","Subtipo"},{"unit","Unidad SI"},{"nominal","Nominal SI",true},
        {"actual","Con tolerancia SI",true},{"effective","Efectivo del modelo SI",true},
        {"tolerance","Tolerancia %",true},{"power","Potencia W",true},{"voltage","Límite V",true},
        {"current","Límite A",true},{"esr","ESR Ω",true},{"model1","Parámetro 1",true},
        {"model2","Parámetro 2",true},{"color","Color"},{"tag","Etiqueta"},{"failure","Avería"},
        {"guide","Guía no conductora"},{"configuration","Ajuste"},
        {"sourceV","Fuente V",true},{"sourceI","Fuente límite A",true},{"freq","Frecuencia Hz",true},
        {"amp","Amplitud Vpp",true},{"offset","Desfase vertical V",true},{"phase","Fase °",true},
        {"duty","Ciclo útil 0–1",true},{"load","Carga configurada"}};
    for (QChar pin : QStringLiteral("ABCDE")) {
        columns.append(Column{"raw"+QString(pin),"Terminal "+QString(pin)});
        columns.append(Column{"role"+QString(pin),"Rol "+QString(pin)});
        columns.append(Column{"state"+QString(pin),"Estado "+QString(pin)});
    }
    QByteArray csv="\xEF\xBB\xBF";
    QByteArrayList cells;
    for (const auto& f:columns) cells<<cell(f.name);
    csv+=cells.join(',')+"\r\n";
    for (const auto& group:rows) {
        const auto shared=group.toMap();
        const auto members=shared.value("instances").toList();
        for (const auto& member:members) {
            const auto row=member.toMap();
            cells.clear();
            for (const auto& f:columns)
                cells<<cell(f.key=="quantity" ? QStringLiteral("1") :
                    row.value(f.key,shared.value(f.key)).toString(), f.numeric);
            csv+=cells.join(',')+"\r\n";
        }
    }
    return csv;
}

} // namespace

QVariantMap LabBridge::mountedInventory() const {
    Rows table;
    for (const auto& component:m_state.comps) addPart(table,component,m_state);
    for (const auto& cable:m_state.wires) appendInventoryWire(table,cable);
    const int sources=addChannels(table,m_state);
    QVariantList groups;
    for (const auto& g:table.groups) {
        auto row=g.shared;
        row["first"]=g.references.constFirst();
        row["refs"]=g.references.join(", ");
        row["quantity"]=int(g.references.size());
        row["instances"]=g.instances;
        row["description"]=g.details.join('\n');
        groups.append(row);
    }
    const auto revision=schematicBenchRevision();
    const auto hash=QCryptographicHash::hash(encodeCsv(groups),QCryptographicHash::Sha256).toHex();
    const QString token=revision+":"+QString::fromLatin1(hash);
    return {{"revision",revision},{"token",token},{"componentCount",int(m_state.comps.size())},
            {"wireCount",int(m_state.wires.size())},{"connectedSources",sources},{"groups",groups}};
}

bool LabBridge::exportMountedInventoryCsv(const QString& fileUrl,const QString& token) {
    const auto result=[&](bool success,const QString& message) {
        m_notice=message;
        emit stateChanged();
        return success;
    };
    const auto snapshot=mountedInventory();
    if (token.isEmpty() || token!=snapshot.value("token").toString())
        return result(false,"El montaje cambió. Actualice la lista antes de guardar.");
    if (m_state.comps.empty() && m_state.wires.empty())
        return result(false,"No hay piezas ni cables en el montaje.");
    const QUrl url(fileUrl);
    const auto path=QDir::fromNativeSeparators(url.toLocalFile());
    const QFileInfo info(path);
    if (!url.isLocalFile() || url.hasQuery() || url.hasFragment() || !url.host().isEmpty() ||
        !info.isAbsolute() || path.startsWith("//") || info.suffix().compare("csv",Qt::CaseInsensitive)!=0 ||
        info.isSymLink() || !info.dir().exists() || (info.exists() && !info.isFile()))
        return result(false,"Elija un archivo .csv dentro de una carpeta local existente.");
    const auto csv=encodeCsv(snapshot.value("groups").toList());
    QSaveFile out(path);
    if (!out.open(QIODevice::WriteOnly) || out.write(csv)!=csv.size() || !out.commit())
        return result(false,"No se pudo guardar la lista: "+out.errorString());
    return result(true,"Lista del montaje guardada: "+info.fileName());
}

} // namespace lab3d
