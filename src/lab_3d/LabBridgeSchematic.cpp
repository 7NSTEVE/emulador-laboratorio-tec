#include "LabBridge.h"
#include "bench_display_nets.h"
#include "breadboard_session.h"
#include "breadboard_correspondence.h"
#include <QHash>
#include <QJSValue>
#include <QSet>
#include <QStringList>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMetaMethod>
#include <QMetaType>
#include <QRegularExpression>
#include <QUuid>
#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <set>
#include <vector>

namespace lab3d {
namespace {
using namespace lab::breadboard;

QVariant unpack(const QVariant& val) {
    if (val.metaType() == QMetaType::fromType<QJSValue>())
        return val.value<QJSValue>().toVariant();
    return val;
}

// Do not let QVariant convert null/bool, "1k", "100nF", or a missing value
// to a default. The QML editor is responsible for explicit SI conversion.
bool numberSI(const QVariant& input, double& out) {
    const auto val = unpack(input);
    switch (val.typeId()) {
    case QMetaType::Int:       case QMetaType::UInt:
    case QMetaType::LongLong:  case QMetaType::ULongLong:
    case QMetaType::Float:     case QMetaType::Double:
        out = val.toDouble();
        return std::isfinite(out);
    default:
        return false;
    }
}

bool textField(const QVariantMap& row, const QString& name, std::string& out) {
    const auto v = unpack(row.value(name));
    if (v.typeId() != QMetaType::QString) return false;
    const auto s = v.toString();
    if (s.isEmpty() || s.size() > 128 || s.trimmed() != s) return false;
    out = s.toStdString();
    return QString::fromStdString(out) == s && verify_detail::label(out);
}

Verification decodeDocument(const QVariantMap& doc, BuildRequest& request) {
    using verify_detail::reject;
    const auto elements = unpack(doc.value("elements"));
    const auto pins = unpack(doc.value("pins"));
    const auto source = unpack(doc.value("source"));
    if (doc.contains("routing")) {
        std::string policy;
        if (!textField(doc,"routing",policy) || policy!="independent-r")
            return reject("routing","Trazado no admitido.");
        request.layout=LayoutPolicy::IndependentR;
    }
    if (doc.size() != (doc.contains("routing") ? 4 : 3) || elements.typeId() != QMetaType::QVariantList ||
        pins.typeId() != QMetaType::QVariantList || source.typeId() != QMetaType::QVariantMap)
        return reject("document", "Se requieren piezas, patillas y una fuente CH1.");
    const auto parts = elements.toList();
    const auto ends = pins.toList();
    const auto ch1 = source.toMap();
    if (parts.size() > 40 || ends.size() > 82)
        return reject("capacity", "Este esquema excede la capacidad del trazador.");
    if (ch1.size() != 2 || !numberSI(ch1.value("volts"),request.volts) ||
        !numberSI(ch1.value("limitAmps"),request.limitAmps))
        return reject("source", "Indique la tensión en voltios y el límite de corriente en amperios.");
    for (const auto& raw : parts) {
        const auto row = unpack(raw).toMap();
        Component part;
        double value = 0.;
        if (row.size() != 3 || !textField(row,"id",part.id) || !textField(row,"kind",part.kind))
            return reject("component", "Cada componente requiere identificador, tipo y valor en SI.");
        if (!numberSI(row.value("value"),value))
            return reject("value", "Valor numérico en ohmios o faradios ausente o inválido: " + part.id);
        if (!request.valuesSI.emplace(part.id,value).second)
            return reject("duplicate_id", "Identificador duplicado: " + part.id);
        request.elements.push_back(std::move(part));
    }
    for (const auto& raw : ends) {
        const auto row = unpack(raw).toMap();
        PinNet p;
        if (row.size() != 3 || !textField(row,"id",p.id) || !textField(row,"pin",p.pin) ||
            !textField(row,"net",p.net))
            return reject("pin", "Cada patilla y cada borne de CH1 requieren una red explícita.");
        request.pins.push_back(std::move(p));
    }
    return {true, "ok", {}};
}

QVariantMap failure(const Verification& error) {
    const QVariantMap item{{"code",QString::fromStdString(error.code)},
                           {"message",QString::fromStdString(error.message)}};
    return {{"ok",false},{"errors",QVariantList{item}},{"assignments",QVariantList{}},
            {"jumpers",QVariantList{}},{"previewToken",QString{}}};
}

QVariantMap success(const Plan& layout, const QString& token) {
    QVariantList contacts, cables;
    for (const auto& p : layout.assignments)
        contacts.append(QVariantMap{{"id",QString::fromStdString(p.id)},
                                    {"pin",QString::fromStdString(p.pin)},
                                    {"hole",QString::fromStdString(p.hole)}});
    for (const auto& w : layout.jumpers)
        cables.append(QVariantMap{{"from",QString::fromStdString(w.from)},
                                  {"to",QString::fromStdString(w.to)},
                                  {"color",QString::fromStdString(w.color)}});
    const auto summary = token.isEmpty()
        ? QStringLiteral("Montaje aplicado. Salidas apagadas. Puede deshacerlo en un paso.")
        : QStringLiteral("Conexiones y patillas verificadas. Se apagarán las salidas de la fuente y el generador. "
                         "No se han comprobado la potencia admisible, las tensiones límite ni los transitorios.");
    return {{"ok",true},{"errors",QVariantList{}},{"assignments",contacts},
            {"jumpers",cables},{"summary",summary},{"previewToken",token}};
}

// KiCad footprints belong to physical instances. They may be assigned from
// the 3D panel without ever opening the drawing editor.
QString footprintError(const QJsonObject& fps, const lab::LabBenchState& bench) {
    const auto& cs=bench.comps;
    for (auto it=fps.constBegin();it!=fps.constEnd();++it) {
        const auto id=it.key().toStdString(), fp=it.value().toString().toStdString();
        const auto part=std::find_if(cs.begin(),cs.end(),[&](const auto& c) { return c.id==id; });
        if (part==cs.end()) return QStringLiteral("Huella sin pieza física: %1.").arg(it.key());
        const auto allowed=lab::schematics::supportedKiCadFootprintsForKind(part->kind);
        if (std::find(allowed.begin(),allowed.end(),fp)==allowed.end())
            return QStringLiteral("Huella no compatible con %1.").arg(it.key());
    }
    return {};
}

// A draft may be incomplete (even a single part with no supply). Verify
// storage and references, not electrical readiness. No preview token, cached
// net partition or executable request ever comes from a project file.
QString drawingError(const QJsonObject& drawing, const lab::LabBenchState& bench) {
    const auto parts=drawing.value("parts").toArray();
    const auto wires=drawing.value("wires").toArray();
    // Unlabelled drawings use the v1 envelope for backwards compatibility.
    // v2 adds one mandatory non-empty table: endpoint -> descriptive name.
    const bool labelled=drawing.contains("netLabels");
    if (drawing.size()!=(labelled ? 5 : 4) || drawing.value("version").toInt(-1)!=(labelled ? 2 : 1) ||
        !drawing.value("footprints").isObject() || !drawing.value("wires").isArray() ||
        parts.isEmpty() || parts.size()>41)
        return QStringLiteral("Versión o estructura del dibujo 2D no admitida.");
    static const QSet<QString> symbols{"R","C","CP","L","D","LED","ZENER","SCHOTTKY",
                                        "NTC","LDR","XTAL","BATTERY","FUSE",
                                        "BJT_NPN","BJT_PNP","NMOS","PMOS","POT"};
    QSet<QString> ids, pins, links;
    QHash<QString,QStringList> neighbours;
    for (const auto& symbol : parts) {
        const auto p=symbol.toObject();
        const auto id=p.value("id").toString(), kind=p.value("kind").toString();
        const auto key=QString::fromStdString(verify_detail::foldedId(id.toStdString()));
        const bool source=kind=="CH1", contacts=p.contains("rawA") || p.contains("rawB");
        const auto u=p.value("u").toDouble(-1), v=p.value("v").toDouble(-1);
        const int turn=p.value("turn").toInt(-1);
        const auto value=p.value("value").toDouble(-1), limit=p.value("limitAmps").toDouble(-1);
        if (p.size()!=(contacts ? 9 : 7) || key.isEmpty() || ids.contains(key) ||
            (source ? id!="CH1" : (key=="CH1" || !symbols.contains(kind))) ||
            (contacts && !source && kind!="R" && kind!="C" && kind!="CP") ||
            u<0 || u>1 || v<0 || v>1 || turn<0 || turn>3 || limit<.01 || limit>3 ||
            (source ? (value<0 || value>32) : value<=0))
            return QStringLiteral("Símbolo 2D inválido o repetido: %1.").arg(id);
        if (contacts) {
            const auto a=p.value("rawA").toString(), b=p.value("rawB").toString();
            const auto valid=source
                ? ((a=="PSU_POS" || a=="PSU_CH1_POS") && (b=="PSU_NEG" || b=="PSU_CH1_NEG"))
                : (a!=b && a.startsWith("H:") && b.startsWith("H:") &&
                   !verify_detail::contact(a.toStdString()).empty() && !verify_detail::contact(b.toStdString()).empty());
            if (!valid) return QStringLiteral("Contactos 2D inválidos: %1.").arg(id);
        }
        ids.insert(key);
        pins.insert(id+".a"); pins.insert(id+".b");
        // No implicit ground: c exists even in an unfinished drawing with
        // no emitter/source/wiper connection. Never accept c on a two-lead part.
        if (kind=="BJT_NPN" || kind=="BJT_PNP" || kind=="NMOS" || kind=="PMOS" || kind=="POT")
            pins.insert(id+".c");
    }
    if (wires.size()>pins.size()*(pins.size()-1)/2)
        return QStringLiteral("Demasiados enlaces para las patillas de este dibujo.");
    for (const auto& wire : wires) {
        const auto pair=wire.toArray();
        if (pair.size()!=2) return QStringLiteral("Enlace 2D incompleto.");
        const auto a=pair.at(0).toString(), b=pair.at(1).toString();
        const auto key=a<b ? a+"/"+b : b+"/"+a;
        if (a==b || !pins.contains(a) || !pins.contains(b) || links.contains(key))
            return QStringLiteral("Enlace 2D inválido o duplicado: %1.").arg(key);
        links.insert(key);
        if (labelled) {
            neighbours[a].append(b);
            neighbours[b].append(a);
        }
    }
    if (labelled) {
        const auto labels=drawing.value("netLabels").toObject();
        if (labels.isEmpty() || labels.size()>pins.size()/2)
            return QStringLiteral("Número de etiquetas 2D inválido.");
        static const QRegularExpression validName(QStringLiteral("\\A[A-Za-z][A-Za-z0-9_+-]{0,15}\\z"));
        static const QRegularExpression reserved(QStringLiteral("\\A(?:N[0-9]+|V\\+)\\z"));
        QSet<QString> seenPins, seenNames;
        for (auto it=labels.constBegin();it!=labels.constEnd();++it) {
            const auto name=it.value().toString(), key=name.toUpper();
            if (!neighbours.contains(it.key()) || seenPins.contains(it.key()) ||
                !validName.match(name).hasMatch() || reserved.match(key).hasMatch() || seenNames.contains(key))
                return QStringLiteral("Etiqueta 2D inválida o repetida en %1.").arg(it.key());
            seenNames.insert(key);
            // Only explicit wires identify a net; equally named disconnected
            // pins must never be merged by loading the user's document.
            QStringList pending{it.key()};
            while (!pending.isEmpty()) {
                const auto pin=pending.takeLast();
                if (seenPins.contains(pin)) continue;
                seenPins.insert(pin);
                pending.append(neighbours.value(pin));
            }
        }
    }
    return footprintError(drawing.value("footprints").toObject(),bench);
}
QString nominalUnit(const std::string& kind) {
    if (kind=="R" || kind=="POT" || kind=="SHUNT" || kind=="NTC" || kind=="LDR") return QStringLiteral("Ω");
    if (kind=="C" || kind=="CP") return QStringLiteral("F");
    if (kind=="L") return QStringLiteral("H");
    if (kind=="XTAL") return QStringLiteral("Hz");
    if (kind=="BATTERY" || kind=="REGULATOR") return QStringLiteral("V");
    return {};
}

// Legacy LED entries inherit the generic 0.25 W marker. Display the actual
// limit used by advanceBench, not 250 mW, which would misrepresent the part.
double ledRatedWatts(const lab::BenchComp& c) {
    return c.ratedPowerW>0. && std::abs(c.ratedPowerW-.25)>1.e-9 ? c.ratedPowerW : .080;
}

QString engineeringValue(double value, const QString& unit) {
    int exponent=0;
    QString prefix;
    if (value>0. && std::isfinite(value)) {
        exponent=std::clamp(int(std::floor(std::log10(value)/3.)), -4, 3);
        prefix=QStringLiteral("pnµm kMG").mid(exponent+4,1).trimmed();
    }
    return QString::number(value/std::pow(1000.,exponent),'g',12).replace('.',',')+" "+prefix+unit;
}

bool physicalContact(const std::string& endpoint) {
    bool rail=false;
    int column=0, row=0;
    return verify_detail::decode(endpoint,rail,column,row);
}

// Classify the bench, not the individual trace: a variable output wired
// elsewhere on the bench is not proof that this resistor actually oscillates.
bool staticProbeAtTimeZero(const lab::LabBenchState& state, const lab::LabBenchOutput& output) {
    if (!state.externalPinVoltages.empty()) return true; // sampled digital or external drives
    const auto attached=[&](const std::string& jack) {
        const auto pair=[&](const std::string& a,const std::string& b) {
            if (a.empty() || b.empty()) return false;
            const auto rawA=lab::rawNetOfEndpoint(a), rawB=lab::rawNetOfEndpoint(b);
            return rawA!=rawB && (rawA==jack || rawB==jack);
        };
        for (const auto& wire:state.wires)
            if (pair(wire.a,wire.b)) return true;
        for (const auto& c:state.comps) {
            if (c.pinADisconnected || c.pinBDisconnected || !c.lifted.empty() || !c.failure.empty())
                continue; // Unstamped branches are not real connections.
            for (const auto* ep:{&c.a,&c.b,&c.c,&c.d,&c.e})
                if (lab::rawNetOfEndpoint(*ep)==jack) return true;
        }
        const auto& branches=output.dc.currents;
        const auto& scope=state.scope;
        const bool firstScopeReturn=scope.probe1!="off" && !scope.gnd1.empty();
        return (output.dmmConnected && pair(state.dmm.probeR,state.dmm.probeB)) ||
               (branches.contains("SC1_R") && pair(scope.tip1,scope.gnd1)) ||
               (branches.contains("SC2_R") && pair(scope.tip2,scope.gnd2)) ||
               (branches.contains("SCOPE_GROUND_LINK") && pair(scope.gnd1,scope.gnd2)) ||
               (branches.contains("GEN_SCOPE_RETURN") &&
                (firstScopeReturn ? pair(scope.gnd1,"GEN_GND") :
                                    scope.probe2!="off" && pair(scope.gnd2,"GEN_GND")));
    };
    const auto variable=[&](const lab::GenState& g,const char* outputJack) {
        // The solver interprets unrecognised waveform names as sine. Only
        // the exact dc waveform (or no AC amplitude) is a constant source.
        return state.genPower && g.on && g.wave!="dc" && g.vpp!=0. && attached(outputJack);
    };
    // CH2's positive terminal is checked in independent mode. Tracking
    // connects additional terminals via relays and needs its own oracle.
    const auto& psu=state.psu;
    const bool variableGpe=psu.on && psu.rippleVrms>0. &&
        ((psu.ch1On && attached("PSU_CH1_POS")) ||
         (psu.mode==0 && psu.ch2On && attached("PSU_CH2_POS")));
    return variable(state.gen,"GEN_OUT") || variable(state.gen2,"GEN2_OUT") || variableGpe;
}

QVariantMap dcResistanceProbe(const lab::BenchComp& c, const lab::LabBenchState& state,
                              const lab::LabBenchOutput& output) {
    const bool openA=c.a.empty() || c.pinADisconnected || c.lifted=="a";
    const bool openB=c.b.empty() || c.pinBDisconnected || c.lifted=="b";
    const lab::BoardNets nets(state);
    const auto a=openA ? std::string{} : nets.node(c.a);
    const auto b=openB ? std::string{} : nets.node(c.b);
    const bool atTimeZero=staticProbeAtTimeZero(state,output);
    QVariantMap result{{"available",false},{"reason",QString{}},
                       {"nodeA",QString::fromStdString(a)},{"nodeB",QString::fromStdString(b)},
                       {"staticAtZero",atTimeZero},
                       {"origin",atTimeZero ? QStringLiteral("Calculado: solución estática a t = 0")
                                            : QStringLiteral("Calculado: punto de operación CC")},
                       {"description",atTimeZero
                           ? QStringLiteral("Fuentes al inicio y estados externos actuales. No es un promedio, valor RMS ni lectura del GDM.")
                           : QStringLiteral("No es la lectura del multímetro GDM ni un valor RMS.")}};
    const auto unavailable=[&](const QString& reason) {
        result["reason"]=reason;
        return result;
    };
    if (openA && openB) return unavailable(QStringLiteral("Ambas patillas están abiertas."));
    if (openA) return unavailable(QStringLiteral("La patilla A está abierta."));
    if (openB) return unavailable(QStringLiteral("La patilla B está abierta."));
    if (!c.failure.empty()) return unavailable(QStringLiteral("La resistencia está averiada; rama abierta."));
    const auto& dc=output.dc;
    if (!dc.ok || !dc.converged)
        return unavailable(QStringLiteral("No hay un punto de operación CC convergente."));
    if (!output.ok)
        return unavailable(QStringLiteral("El cálculo de la mesa no se completó."));
    // ngspice (including crosscheck) can mark a missing OP vector as 0 V.
    // Check the active backend, not the requested one: an MNA fallback is
    // still inspectable, whereas an ngspice version string is not MNA.
    if (output.solverCheck.active!="mna")
        return unavailable(QStringLiteral("Cálculo CC no disponible: este motor no confirma la presencia de todas las muestras."));
    if (std::count_if(state.comps.begin(),state.comps.end(),
                      [&](const auto& part){ return part.id==c.id; })!=1)
        return unavailable(QStringLiteral("El identificador de la resistencia está duplicado."));
    const auto va=dc.nodeV.find(a), vb=dc.nodeV.find(b);
    const auto i=dc.currents.find(c.id);
    // Solution::V defaults missing nodes to zero; a probe must not.
    if (a.empty() || b.empty() || va==dc.nodeV.end() || vb==dc.nodeV.end() || i==dc.currents.end())
        return unavailable(QStringLiteral("El punto CC no contiene ambos nodos y la corriente de esta rama."));
    const double voltage=va->second-vb->second;
    const double current=i->second; // solver's resistor current points from A to B
    const double absorbed=voltage*current;
    if (!std::isfinite(voltage) || !std::isfinite(current) || !std::isfinite(absorbed))
        return unavailable(QStringLiteral("El punto CC devolvió un valor no finito."));
    result["available"]=true;
    result["vAB"]=voltage;
    result["iAB"]=current;
    result["pAbsorbed"]=absorbed;
    return result;
}
} // namespace

// Read the current MNA solution. Never rerun the solver, change the bench,
// or treat an absent node (including a floating island) as measured zero.
QVariantMap LabBridge::resistiveOperatingPoint() const {
    namespace verify = lab::breadboard::verify_detail;
    const auto& st=m_state;
    const auto& dc=m_output.dc;
    QVariantMap report{{"ok",false},{"reason",QString{}},{"revision",schematicBenchRevision()},
                       {"origin",QString{}},{"reference",QString{}},{"sections",QVariantList{}}};
    const auto stop=[&](const QString& reason) {
        report["reason"]=reason;
        return report;
    };
    if (st.comps.empty() || st.comps.size()>40)
        return stop(QStringLiteral("Monte de 1 a 40 resistencias y conecte ambos bornes de CH1."));
    if (!st.psu.on || !st.psu.ch1On)
        return stop(QStringLiteral("La salida CH1 está apagada. Enciéndala para calcular el punto CC."));
    if (st.psu.mode!=0 || st.psu.rippleVrms!=0. || verify::externalLoads(st) ||
        staticProbeAtTimeZero(st,m_output))
        return stop(QStringLiteral("Use CH1 independiente en continua, sin ondulación, sondas ni otras fuentes."));
    if (m_output.psuCC || !dc.limited.empty())
        return stop(QStringLiteral("La fuente está limitando corriente. Revise el montaje y el límite de CH1."));
    if (!m_output.ok || !dc.ok || !dc.converged || m_output.solverCheck.active!="mna")
        return stop(QStringLiteral("Se necesita una solución CC convergente del motor MNA."));
    constexpr auto pos="PSU_CH1_POS", neg="PSU_CH1_NEG";
    bool wiredPos=false, wiredNeg=false;
    const auto socket=[](const std::string& key) {
        bool rail=false;
        int col=0, row=0;
        return verify::decode(key,rail,col,row);
    };
    for (const auto& wire:st.wires) {
        for (const auto* end:{&wire.a,&wire.b}) {
            if (*end==pos) wiredPos=true;
            else if (*end==neg) wiredNeg=true;
            else if (!socket(*end))
                return stop(QStringLiteral("Esta tabla admite sólo puentes de protoboard y los bornes de CH1."));
        }
    }
    if (!wiredPos || !wiredNeg)
        return stop(QStringLiteral("Conecte CH1+ y CH1− a la protoboard para definir la referencia."));
    const lab::BoardNets nets(st);
    const auto high=nets.node(pos), low=nets.node(neg);
    if (low!="0" || high.empty() || high==low)
        return stop(QStringLiteral("No se distinguen los bornes. Revise el retorno y los puentes de CH1."));

    // Build a contact graph only to reject unreferenced islands. This is
    // not a second electrical solve. A branch tied only to CH1− CAN read 0.
    std::vector<std::string> order{high};
    std::map<std::string,QStringList> pins{{high,{QStringLiteral("CH1+")}}};
    std::map<std::string,std::vector<std::string>> edges;
    const auto terminal=[&](const std::string& node,const QString& name) {
        if (node==low) return;
        if (!pins.contains(node)) order.push_back(node);
        pins[node].append(name);
    };
    QSet<QString> seen;
    QVariantList currents, powers, volts;
    const auto entry=[](const QString& category,const QString& id,const QString& label,
                        const QString& detail,const QString& unit,double value,bool available) {
        const bool voltage=category=="V";
        const QString key=voltage ? category+id : category+"_"+id;
        QVariantMap row{{"id",key},{"symbol",category+"("+id+")"},{"label",label},
                        {"detail",detail},{"available",available}};
        if (!available) {
            row["reading"]=QStringLiteral("Sin contacto");
            return row;
        }
        row["value"]=value;
        row["unit"]=unit;
        double display=voltage ? value : value*1.e3;
        QString suffix=voltage ? unit : "m"+unit;
        // Preserve the sign of very small nonzero quantities rather than
        // displaying a rounded signed zero. Formulas and exports use SI.
        const bool tiny=display!=0. && std::abs(display)<.0001;
        QString number=QString::number(std::abs(tiny ? value : display),tiny ? 'e' : 'f',4);
        if (value>0.) number.prepend('+');
        if (value<0.) number.prepend(QChar(0x2212));
        row["reading"]=number.replace('.',',')+" "+(tiny ? unit : suffix);
        return row;
    };
    for (const auto& c:st.comps) {
        if (c.kind!="R" || !c.c.empty() || !c.d.empty() || !c.e.empty() ||
            !std::isfinite(c.actual) || c.actual<=0.)
            return stop(QStringLiteral("Sólo se admiten resistencias de dos patillas con valor positivo."));
        const auto id=QString::fromStdString(c.id);
        const auto key=id.toCaseFolded();
        if (key.trimmed().isEmpty() || key=="ch1" || key.startsWith("psu_") || seen.contains(key))
            return stop(QStringLiteral("Revise las referencias duplicadas, vacías o reservadas."));
        seen.insert(key);
        const bool airA=c.a.empty() || c.pinADisconnected || c.lifted=="a";
        const bool airB=c.b.empty() || c.pinBDisconnected || c.lifted=="b";
        if ((!airA && !socket(c.a)) || (!airB && !socket(c.b)) ||
            (!c.lifted.empty() && c.lifted!="a" && c.lifted!="b"))
            return stop(QStringLiteral("Revise las patillas de %1 en la protoboard.").arg(id));
        const auto probe=dcResistanceProbe(c,st,m_output);
        const bool present=probe.value("available").toBool();
        const QString reason=probe.value("reason").toString();
        if (!present && !airA && !airB && c.failure.empty()) return stop(id+": "+reason);
        if (present) {
            const auto a=nets.node(c.a), b=nets.node(c.b);
            terminal(a,id+".A"); terminal(b,id+".B");
            edges[a].push_back(b);
            edges[b].push_back(a);
        }
        currents.append(entry("I",id,present ? QStringLiteral("A → B") : QString{},reason,
                              "A",probe.value("iAB").toDouble(),present));
        powers.append(entry("P",id,present ? QStringLiteral("Absorbida") : QString{},reason,
                            "W",probe.value("pAbsorbed").toDouble(),present));
    }
    std::set<std::string> referenced{high,low};
    std::vector<std::string> frontier{high,low};
    for (size_t n=0;n<frontier.size();++n)
        for (const auto& next:edges[frontier[n]])
            if (referenced.insert(next).second) frontier.push_back(next);
    int index=0;
    for (const auto& node:order) {
        const auto v=dc.nodeV.find(node);
        if (!referenced.contains(node))
            return stop(QStringLiteral("Hay una red flotante sin camino a CH1: %1.").arg(pins[node].join(", ")));
        if (v==dc.nodeV.end() || !std::isfinite(v->second))
            return stop(QStringLiteral("Falta una tensión calculada de la red."));
        volts.append(entry("V",QString::number(++index),pins[node].join(QStringLiteral(" · ")),{},
                           "V",v->second,true));
    }
    // MNA branch current enters the positive terminal. Use external voltage,
    // not the internal setpoint before the 50 mΩ output resistor.
    const auto source=dc.branch.find("PSU_CH1_V");
    const auto reference=dc.nodeV.find(low);
    if (source==dc.branch.end() || reference==dc.nodeV.end() || reference->second!=0. ||
        !std::isfinite(source->second) || !std::isfinite(dc.nodeV.at(high)*source->second))
        return stop(QStringLiteral("Falta la corriente de CH1 o su referencia de tensión."));
    const double into=source->second;
    currents.append(entry("I","CH1",QStringLiteral("Entra por CH1+"),QStringLiteral("Negativa si entrega corriente."),"A",into,true));
    powers.append(entry("P","CH1",QStringLiteral("Entregada"),QStringLiteral("Positiva al entregar, negativa al absorber."),"W",-dc.nodeV.at(high)*into,true));
    const auto section=[](const QString& title,const QVariantList& rows) {
        return QVariantMap{{"title",title},{"rows",rows}};
    };
    report["ok"]=true;
    report["origin"]=QStringLiteral("Calculado con MNA · punto de operación CC");
    report["reference"]=QStringLiteral("CH1− = 0 V");
    report["sections"]=QVariantList{section(QStringLiteral("Tensiones"),volts),
                                    section(QStringLiteral("Corrientes"),currents),
                                    section(QStringLiteral("Potencias"),powers)};
    return report;
}

QVariantMap LabBridge::schematicSelection() const {
    if (m_selectedCompId.isEmpty()) return {};
    const auto id=m_selectedCompId.toStdString();
    const auto it=std::find_if(m_state.comps.begin(),m_state.comps.end(),[&](const auto& c){ return c.id==id; });
    if (it==m_state.comps.end()) return {};
    const auto& c=*it;
    const auto unit=nominalUnit(c.kind);
    QVariantMap part{{"id",m_selectedCompId},{"kind",QString::fromStdString(c.kind)},
            {"unit",unit},{"valueText",unit.isEmpty() ? QString{} : engineeringValue(c.nominal,unit)},
            {"a",QString::fromStdString(lab::endpointLabel(c.a))},
            {"b",QString::fromStdString(lab::endpointLabel(c.b))},
            {"pinA",physicalContact(c.a)},{"pinB",physicalContact(c.b)},
            {"openA",c.pinADisconnected || c.lifted=="a"},{"openB",c.pinBDisconnected || c.lifted=="b"},
            {"failure",QString::fromStdString(c.failure)}};
    if (c.kind=="R") part["dcProbe"]=dcResistanceProbe(c,m_state,m_output);
    if (c.kind=="LED") {
        part["ledOnCurrentText"]=QString::number(c.ledOnCurrentA*1000.,'g',12).replace('.',',');
        part["ledRatedPowerText"]=QString::number(ledRatedWatts(c)*1000.,'g',12).replace('.',',');
    }
    return part;
}

lab::BenchComp* LabBridge::editableSchematicPart(const QString& id, const QString& revision) {
    if (!m_schematicActive || id.isEmpty() || id!=m_selectedCompId ||
        revision!=schematicBenchRevision() || m_suppressUndo ||
        !m_pendingHoleA.isEmpty() || !m_movingCompId.isEmpty()) return nullptr;
    const auto key=id.toStdString();
    lab::BenchComp* found=nullptr;
    for (auto& c : m_state.comps) if (c.id==key) {
        if (found) return nullptr;
        found=&c;
    }
    return found;
}

QString LabBridge::editSchematicNominal(const QString& id, const QString& revision, const QString& text) {
    auto* part=editableSchematicPart(id,revision);
    if (!part || !m_liftId.isEmpty())
        return QStringLiteral("La mesa cambió o hay una operación pendiente. Revise la pieza y vuelva a intentarlo.");
    const auto unit=nominalUnit(part->kind);
    if (unit.isEmpty()) return QStringLiteral("Este símbolo no admite edición de valor.");
    const auto entry=text.trimmed();
    if (entry==engineeringValue(part->nominal,unit)) return {}; // Do not round a displayed value back into the model.
    // A plain number means the stated base unit; explicit SI prefixes are
    // case-sensitive. Do not accept arbitrary Number() syntax or mixed units.
    static const QRegularExpression syntax(QStringLiteral(
        R"(^([+]?(?:[0-9]+(?:[.,][0-9]*)?|[.,][0-9]+)(?:[eE][+-]?[0-9]+)?)\s*([pnuµμmkMG]?)(Ω|[oO][hH][mM][sS]?|F|H|V|Hz)?$)"));
    const auto match=syntax.match(entry);
    QString suffix=match.captured(3);
    if (suffix.startsWith("ohm",Qt::CaseInsensitive)) suffix=QStringLiteral("Ω");
    bool ok=false;
    const double mantissa=match.captured(1).replace(',','.').toDouble(&ok);
    const auto prefix=match.captured(2).replace("u",QStringLiteral("µ")).replace(QStringLiteral("μ"),QStringLiteral("µ"));
    const int exponent=prefix.isEmpty() ? 0 : int(QStringLiteral("pnµm kMG").indexOf(prefix))-4;
    const auto scale=std::pow(1000.,std::abs(exponent));
    const auto nominal=exponent<0 ? mantissa/scale : mantissa*scale;
    if (entry.size()>64 || !match.hasMatch() || !ok || (!suffix.isEmpty() && suffix!=unit) ||
        !std::isfinite(nominal) || nominal<=0.)
        return QStringLiteral("Use un valor positivo en %1. Ejemplo: %2.").arg(unit,engineeringValue(part->nominal,unit));
    if (nominal==part->nominal) return {};
    if ((part->kind=="XTAL" && nominal<=1000.) || (part->kind=="REGULATOR" && nominal<=.5))
        return QStringLiteral("El modelo requiere más de %1.").arg(part->kind=="XTAL" ? "1 kHz" : "0,5 V");
    // Keep the exact tolerance sample, not just the tolerance specification.
    // Never reconstruct the part from incomplete display data.
    const double ratio=part->nominal>0. && part->actual>0. ? part->actual/part->nominal : 1.;
    const double actual=nominal*ratio;
    if (!std::isfinite(actual) || actual<=0. || actual>1.e18 || actual<1.e-18)
        return QStringLiteral("Valor fuera del intervalo numérico de la mesa.");
    // Mirror the lower clamp of the R and Kelvin shunt solver stamps.
    // No apparently successful edit if the applied value would differ.
    if ((part->kind=="R" && actual<1.e-3) || (part->kind=="SHUNT" && actual<1.e-4))
        return QStringLiteral("Con la tolerancia, la resistencia efectiva debe ser al menos %1.")
            .arg(part->kind=="R" ? QStringLiteral("1 mΩ") : QStringLiteral("0,1 mΩ"));
    pushUndoSnapshot();
    part->nominal=nominal;
    part->actual=actual;
    recompute(QStringLiteral("%1 · Valor nominal: %2").arg(id,engineeringValue(nominal,unit)));
    return {};
}

QString LabBridge::editSchematicLedOnCurrent(const QString& id, const QString& revision, const QString& text) {
    auto* part=editableSchematicPart(id,revision);
    if (!part || !m_liftId.isEmpty())
        return QStringLiteral("La mesa cambió o hay una operación pendiente. Seleccione de nuevo el LED.");
    if (part->kind!="LED") return QStringLiteral("Esta propiedad sólo se aplica a un LED.");
    const auto entry=text.trimmed();
    if (entry==QString::number(part->ledOnCurrentA*1000.,'g',12).replace('.',',')) return {};
    static const QRegularExpression syntax(QStringLiteral(
        R"(\A([+]?(?:[0-9]+(?:[.,][0-9]*)?|[.,][0-9]+)(?:[eE][+-]?[0-9]+)?)(?:\s*mA)?\z)"));
    const auto match=syntax.match(entry);
    bool ok=false;
    const double current=match.captured(1).replace(',','.').toDouble(&ok)/1000.;
    if (entry.size()>64 || !match.hasMatch() || !ok || !lab::BenchComp::validLedOnCurrent(current))
        return QStringLiteral("Use entre 0 y 1000 mA. 0 conserva el brillo sin umbral.");
    if (current==part->ledOnCurrentA) return {};
    pushUndoSnapshot();
    part->ledOnCurrentA=current;
    recompute(QStringLiteral("%1 · Corriente de encendido: %2 mA")
              .arg(id,QString::number(current*1000.,'g',12).replace('.',',')));
    return {};
}

QString LabBridge::editSchematicLedRatedPower(const QString& id, const QString& revision, const QString& text) {
    auto* part=editableSchematicPart(id,revision);
    if (!part || !m_liftId.isEmpty())
        return QStringLiteral("La mesa cambió o hay una operación pendiente. Seleccione de nuevo el LED.");
    if (part->kind!="LED") return QStringLiteral("Esta propiedad sólo se aplica a un LED.");
    const auto entry=text.trimmed();
    if (entry==QString::number(ledRatedWatts(*part)*1000.,'g',12).replace('.',',')) return {};
    // Bare numbers are mW as labelled. "10m" is the notation in guide 9 §5.11.
    static const QRegularExpression syntax(QStringLiteral(
        R"(\A([+]?(?:[0-9]+(?:[.,][0-9]*)?|[.,][0-9]+)(?:[eE][+-]?[0-9]+)?)\s*(mW|m|W)?\z)"));
    const auto match=syntax.match(entry);
    bool ok=false;
    const double value=match.captured(1).replace(',','.').toDouble(&ok);
    const double watts=match.captured(2)=="W" ? value : value/1000.;
    // Match the project reader's bounds. Never silently clamp a saved edit
    // or accept the legacy marker as an explicit 250 mW rating.
    if (entry.size()>64 || !match.hasMatch() || !ok || !std::isfinite(watts) || watts<.001 || watts>1000.)
        return QStringLiteral("Use de 1 a 1 000 000 mW. Ejemplo: 10 mW o 0,01 W.");
    if (std::abs(watts-.25)<=1.e-9)
        return QStringLiteral("El modelo reserva 250 mW para el límite predeterminado de 80 mW. Elija otro valor.");
    if (watts==ledRatedWatts(*part)) return {};
    pushUndoSnapshot();
    part->ratedPowerW=watts;
    recompute(QStringLiteral("%1 · Potencia máxima: %2 mW")
              .arg(id,QString::number(watts*1000.,'g',12).replace('.',',')));
    return {};
}

bool LabBridge::occupiedBreadboardSocket(const std::string& endpoint) const {
    // The wire may have been inserted after the leg was lifted. Compare
    // physical holes, never electrical net IDs or neighbouring sockets.
    if (!physicalContact(endpoint)) return false;
    for (const auto& c : m_state.comps) {
        if ((c.a==endpoint && !c.pinADisconnected && c.lifted!="a") ||
            (c.b==endpoint && !c.pinBDisconnected && c.lifted!="b") ||
            c.c==endpoint || c.d==endpoint || c.e==endpoint) return true;
    }
    for (const auto& w : m_state.wires) if (w.a==endpoint || w.b==endpoint) return true;
    return false;
}

QString LabBridge::toggleSchematicContact(const QString& id, const QString& revision, bool pinB) {
    const auto* part=editableSchematicPart(id,revision);
    if (!part || (!m_liftId.isEmpty() && m_liftId!=id))
        return QStringLiteral("Termine la operación de la mesa y vuelva a seleccionar la pieza.");
    if (!physicalContact(pinB ? part->b : part->a))
        return QStringLiteral("La patilla no tiene un orificio físico válido.");
    const bool open=pinB ? part->pinBDisconnected || part->lifted=="b"
                         : part->pinADisconnected || part->lifted=="a";
    if (open && occupiedBreadboardSocket(pinB ? part->b : part->a))
        return QStringLiteral("El orificio original está ocupado. Retire el cable o la patilla antes de reconectar.");
    if (!open && !part->lifted.empty())
        return QStringLiteral("Reconecte primero la otra patilla.");
    // Preserve the retained coordinates. Reuse the canonical undo, solver,
    // contact and mesh updates; never clear or reassemble the bench.
    if (open && m_liftId==id && part->lifted==(pinB ? "b" : "a")) m_liftId.clear();
    const bool applied=open ? reconnectComponentPin(id,pinB) : disconnectComponentPin(id,pinB);
    return applied ? QString{} : QStringLiteral("La pieza ya no está disponible.");
}

// A synchronous request captures immutable JS arrays only on save or project
// transitions. Moving a symbol never serializes a project or runs MNA.
bool LabBridge::collectProjectDrawing() {
    if (!isSignalConnected(QMetaMethod::fromSignal(&LabBridge::projectDrawingRequested))) return true;
    m_requestingDrawing=true;
    emit projectDrawingRequested();
    const bool ready=!m_requestingDrawing;
    m_requestingDrawing=false;
    return ready;
}

void LabBridge::supplyProjectDrawing(const QString& drawing, bool detached) {
    if (!m_requestingDrawing) return;
    m_projectDrawing={drawing,detached};
    m_requestingDrawing=false;
}

QString LabBridge::encodeProjectDrawing(std::string& json) const {
    const bool withDrawing=!m_projectDrawing.detached && !m_projectDrawing.json.isEmpty();
    if (!withDrawing && m_instanceFootprints.isEmpty()) return {};
    const auto fps=QJsonObject::fromVariantMap(m_instanceFootprints);
    auto doc=withDrawing ? QJsonDocument::fromJson(m_projectDrawing.json.toUtf8()).object() : QJsonObject{};
    doc.insert("version",doc.contains("netLabels") ? 2 : 1);
    doc.insert("footprints",fps);
    const auto issue=withDrawing ? drawingError(doc,m_state) : footprintError(fps,m_state);
    if (!issue.isEmpty()) return issue;
    // Preserve the original bench serialization, including 15-digit SI
    // formatting. Legacy readers already ignore unknown top-level keys.
    if (!json.starts_with("{")) return QStringLiteral("Formato de mesa inesperado.");
    const auto ext=QJsonDocument(doc).toJson(QJsonDocument::Compact);
    const auto key=withDrawing ? "\n  \"schematicEditor\": " : "\n  \"instanceFootprints\": ";
    json.insert(1,key+ext.toStdString()+",");
    return {};
}

QString LabBridge::decodeProjectDrawing(const QByteArray& bytes, const lab::LabBenchState& bench,
                                        Drawing& drawing, QVariantMap& footprints) const {
    const auto document=QJsonDocument::fromJson(bytes);
    if (!document.isObject() && (bytes.contains("\"schematicEditor\"") || bytes.contains("\"instanceFootprints\"")))
        return QStringLiteral("JSON del dibujo 2D inválido.");
    const auto extension=document.object().value("schematicEditor");
    const auto physical=document.object().value("instanceFootprints");
    if (!physical.isUndefined()) {
        // Never resolve conflicts by taking one of two competing sources.
        const auto doc=physical.toObject();
        const auto fps=doc.value("footprints").toObject();
        if (!extension.isUndefined() || doc.size()!=2 || doc.value("version").toInt(-1)!=1 || fps.isEmpty())
            return QStringLiteral("Bloque de huellas 3D inválido o duplicado.");
        if (auto issue=footprintError(fps,bench);!issue.isEmpty()) return issue;
        footprints=fps.toVariantMap();
        return {};
    }
    if (extension.isUndefined()) return {};
    auto doc=extension.toObject();
    if (auto issue=drawingError(doc,bench);!issue.isEmpty()) return issue;
    footprints=doc.take("footprints").toObject().toVariantMap();
    doc.remove("version");
    drawing.json=QString::fromUtf8(QJsonDocument(doc).toJson(QJsonDocument::Compact));
    return {};
}

QVariantMap LabBridge::schematicDraftFromBench() const {
    using namespace lab::breadboard;
    if (m_state.comps.empty()) return failure({false,"empty","La mesa no contiene componentes."});
    if (m_state.comps.size()>40 || m_state.wires.size()>883)
        return failure({false,"capacity","El montaje excede la capacidad del editor."});
    if (m_suppressUndo || !m_pendingHoleA.isEmpty() || !m_movingCompId.isEmpty() || !m_liftId.isEmpty())
        return failure({false,"bench_busy","Termine primero la operación de la mesa."});

    // Never project a subset or infer a value. User-visible labels like e7 are
    // not contacts; retained coordinates of a lifted leg are not conductors.
    BuildRequest request;
    for (const auto& c : m_state.comps) {
        if (c.kind!="R" && c.kind!="C" && c.kind!="CP")
            return failure({false,"unsupported","No se puede importar "+c.id+" ("+c.kind+") desde 3D. Solo se admiten R, C y CP."});
        if (verify_detail::foldedId(c.id)=="CH1")
            return failure({false,"duplicate_id","La referencia CH1 está reservada para la fuente."});
        if (verify_detail::contact(c.a).empty() || verify_detail::contact(c.b).empty())
            return failure({false,"contact","Contacto no compatible en "+c.id+"."});
        request.elements.push_back({c.id,c.kind});
        request.valuesSI.emplace(c.id,c.nominal);
    }
    if (m_arduinoCoupled || verify_detail::externalLoads(m_state))
        return failure({false,"external","Hay sondas, una placa u otras cargas que el editor no puede representar."});
    const auto& psu=m_state.psu;
    if (!std::isfinite(psu.voltage) || psu.voltage<0. || psu.voltage>32. ||
        !std::isfinite(psu.ilimit) || psu.ilimit<.01 || psu.ilimit>3.)
        return failure({false,"source","Consigna de CH1 fuera de rango."});

    // Legacy CH1 aliases are equivalent only for the electrical verifier.
    // Keep the exact saved contact IDs on the resulting editor symbols.
    auto observed=m_state;
    std::string pos=verify_detail::positive, neg=verify_detail::negative;
    for (auto& wire : observed.wires) {
        for (auto* endpoint : {&wire.a,&wire.b}) {
            if (*endpoint=="PSU_POS") { pos=*endpoint; *endpoint=verify_detail::positive; }
            if (*endpoint=="PSU_NEG") { neg=*endpoint; *endpoint=verify_detail::negative; }
            if (verify_detail::contact(*endpoint).empty())
                return failure({false,"endpoint","Extremo no compatible en "+wire.id+": "+*endpoint+"."});
        }
    }
    const lab::BoardNets nets(observed);
    request.pins.push_back({verify_detail::positive,"terminal",nets.node(pos)});
    request.pins.push_back({verify_detail::negative,"terminal",nets.node(neg)});
    for (const auto& c : observed.comps) {
        request.pins.push_back({c.id,"a",nets.node(c.a)});
        request.pins.push_back({c.id,"b",nets.node(c.b)});
    }
    // Check both directions against an independent physical contact graph.
    const auto checked=verifyBench(request.elements,request.pins,observed,
                                   request.valuesSI,ValueCheck::JsonRoundTrip);
    if (!checked.ok) return failure(checked);

    QVariantList parts;
    const auto symbol=[&](const std::string& id,const std::string& kind,double value,
                          const std::string& a,const std::string& b) {
        parts.append(QVariantMap{{"id",QString::fromStdString(id)},{"kind",QString::fromStdString(kind)},
            {"value",value},{"rawA",QString::fromStdString(a)},{"rawB",QString::fromStdString(b)},
            {"netA",QString::fromStdString(nets.node(a))},{"netB",QString::fromStdString(nets.node(b))}});
    };
    symbol("CH1","CH1",psu.voltage,pos,neg);
    for (const auto& c : observed.comps) symbol(c.id,c.kind,c.nominal,c.a,c.b);
    return {{"ok",true},{"parts",parts},{"limitAmps",psu.ilimit}};
}

QVariantMap LabBridge::compareBreadboardDrawing(const QVariantMap& doc) const {
    using namespace lab::breadboard;
    // A read-only check. In particular, never call processSchematicBuild:
    // that operation invalidates a previous preview even on a failed load.
    BuildRequest drawing;
    auto status=decodeDocument(doc,drawing);
    if (status.ok && m_arduinoCoupled)
        status=verify_detail::reject("arduino","No se compara la placa acoplada a Arduino.");
    if (status.ok && (drawing.volts<0 || drawing.volts>32 ||
                      drawing.limitAmps<.01 || drawing.limitAmps>3.))
        status=verify_detail::reject("source","Revise la tensión y el límite de CH1 del dibujo.");
    if (status.ok) status=compareManualContacts(drawing,m_state);
    const auto& ch=m_state.psu;
    // Source settings are not part of a topology claim. Expose a mismatch
    // separately (e.g. 100 mA in the draft vs. 500 mA in the free bench).
    const bool sourceMatches=status.ok && ch.mode==0 && ch.rippleVrms==0. &&
        std::abs(ch.voltage-drawing.volts)<1.e-10 && std::abs(ch.ilimit-drawing.limitAmps)<1.e-10;
    QString message=QString::fromStdString(status.message);
    if (status.ok) {
        const auto setup=[](double v,double i) {
            return QStringLiteral("%1 V · %2 mA").arg(v,0,'g',6).arg(i*1000.,0,'g',6);
        };
        if (ch.mode!=0 || ch.rippleVrms!=0.)
            message=QStringLiteral("El dibujo usa CH1 independiente sin rizado.");
        else if (!sourceMatches)
            message=QStringLiteral("CH1: %1. Dibujo: %2.").arg(setup(ch.voltage,ch.ilimit),
                                                            setup(drawing.volts,drawing.limitAmps));
        else message=QStringLiteral("CH1 %1 · %2. No se comparan mediciones.")
                         .arg(ch.on && ch.ch1On ? QStringLiteral("activa") : QStringLiteral("apagada"),
                              setup(ch.voltage,ch.ilimit));
    }
    return {{"ok",status.ok},{"code",QString::fromStdString(status.code)},{"message",message},
            {"sourceMatches",sourceMatches}};
}

QVariantMap LabBridge::previewSchematicBuild(const QVariantMap& doc) {
    return processSchematicBuild(doc,{},false);
}

QVariantMap LabBridge::applySchematicBuild(const QVariantMap& doc, const QString& previewToken) {
    return processSchematicBuild(doc,previewToken,true);
}

QVariantMap LabBridge::processSchematicBuild(const QVariantMap& doc, const QString& token, bool apply) {
    using namespace lab::breadboard;
    // Always consume any old ticket first, including malformed or failed requests.
    auto session = std::move(m_schematicSession);
    if (!emptyForSchematic(m_state) || m_arduinoCoupled)
        return failure({false,"bench_not_empty","Hay piezas, cables, sondas o una placa acoplada. "
                                                "El banco se conserva. Guárdelo y use una mesa vacía."});
    if (m_suppressUndo || !m_pendingHoleA.isEmpty() || !m_movingCompId.isEmpty() || !m_liftId.isEmpty())
        return failure({false,"bench_busy","Termine la operación pendiente antes de armar el circuito."});
    if (!m_psuPower || psuSettingUp() || m_psuLock)
        return failure({false,"source_busy","La fuente debe estar encendida y desbloqueada, fuera del menú de ajuste."});
    BuildRequest request;
    const auto decoded = decodeDocument(doc,request);
    if (!decoded.ok) return failure(decoded);

    if (!apply) {
        const auto fresh = QUuid::createUuid().toString(QUuid::WithoutBraces);
        auto next = std::make_shared<SchematicSession>();
        const auto proposal = next->preview(request,m_state,m_schematicRevision,fresh.toStdString());
        if (!proposal.status.ok) return failure(proposal.status);
        m_schematicSession = std::move(next);
        return success(proposal.route,fresh);
    }
    if (!session || token.isEmpty())
        return failure({false,"stale_preview","Vuelva a generar la vista previa antes de aplicar."});
    auto staged = session->consume(request,m_state,m_schematicRevision,token.toStdString());
    if (!staged.status.ok) return failure(staged.status);
    if (!staged.bench) return failure({false,"no_plan","No se obtuvo un banco completo."});
    auto result = success(staged.route,{});

    // All fallible validation precedes the snapshot. Never call per-hole
    // setters: they would expose an incomplete intermediate wiring to MNA.
    pushUndoSnapshot();
    // A generated circuit cannot replace bench instrument hardware.
    staged.bench->dmm2.fuseOpen=dmm2FuseOpen();
    staged.bench->dmm2.installed=dmm2Installed();
    m_state = std::move(*staged.bench);
    m_hasPresetInit = true;
    m_activeTool = "inspect";
    m_hoveredHole.clear();
    m_selectedCompId.clear();
    m_hasFrozenScope = false;
    recompute(result.value("summary").toString());
    return result;
}
} // namespace lab3d
