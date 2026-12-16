#include "LabBridge.h"
#include "bench_display_nets.h"
#include "breadboard_verify.h"

#include <QSignalBlocker>
#include <QStringList>
#include <algorithm>
#include <optional>
#include <set>
#include <utility>

namespace lab3d {
namespace {
// Geometry is never evidence of conductivity. Use the same strict address
// decoder as the board verifier, not the legacy net parser (which accepts
// malformed coordinates such as H:0:01).
struct Socket {
    bool rail = false;
    int col = 0, row = 0;
    bool parse(const std::string& key) {
        return lab::breadboard::verify_detail::decode(key, rail, col, row);
    }
    int offset() const { return rail ? row % 21 : col % 5; }
    int size() const { return rail ? 21 : 5; }
    QString at(int i) const {
        return rail ? QStringLiteral("RAIL:%1:%2").arg(col).arg(row-row%21+i)
                    : QStringLiteral("H:%1:%2").arg(col-col%5+i).arg(row);
    }
};

bool lifted(const lab::BenchComp& c, bool pinB) {
    return pinB ? c.pinBDisconnected || c.lifted=="b"
                : c.pinADisconnected || c.lifted=="a";
}
bool boardJumper(const lab::BenchWire& wire) {
    Socket a,b;
    return !wire.id.empty() && wire.a!=wire.b && a.parse(wire.a) && b.parse(wire.b);
}
} // namespace

void LabBridge::setWirePaletteColor(int color) {
    // Unlike chooseWire(), a swatch does not arm a tool, end a selection
    // or repaint existing wires. Only the next new bridge uses this value.
    if (color < -1 || color > 4 || color == m_wireColor) return;
    m_wireColor=color;
    emit stateChanged();
}

QString LabBridge::editBreadboardWireBend(const QString& endpoint) {
    const auto notice=[&](QString message) {
        m_notice=std::move(message);
        emit stateChanged();
        return m_notice;
    };
    const auto key=endpoint.toStdString();
    Socket point;
    if (!point.parse(key)) return notice(QStringLiteral("Seleccione un punto de la placa."));
    if (m_pendingHoleA.isEmpty()) {
        const auto link=std::find_if(m_state.wires.begin(),m_state.wires.end(),[&](const auto& w) {
            return w.a==key || w.b==key;
        });
        if (link==m_state.wires.end() || !boardJumper(*link) ||
            std::count_if(m_state.wires.begin(),m_state.wires.end(),[&](const auto& w) {
                return w.a==key || w.b==key || w.id==link->id;
            })!=1)
            return notice(QStringLiteral("Elija un extremo de un puente entre dos orificios."));
        m_pendingHoleA=endpoint;
        m_bendWireId=QString::fromStdString(link->id);
        return notice(QStringLiteral("%1 · Elija un punto de paso por encima de la placa.").arg(m_bendWireId));
    }
    const auto origin=m_pendingHoleA.toStdString();
    const auto sid=m_bendWireId.toStdString();
    const auto link=std::find_if(m_state.wires.begin(),m_state.wires.end(),[&](const auto& w) {
        return w.id==sid && (w.a==origin || w.b==origin) && boardJumper(w);
    });
    if (link==m_state.wires.end() ||
        std::count_if(m_state.wires.begin(),m_state.wires.end(),[&](const auto& w) {
            return w.id==sid || w.a==origin || w.b==origin;
        })!=1) {
        m_pendingHoleA.clear();
        m_bendWireId.clear();
        return notice(QStringLiteral("El cable cambió. Seleccione de nuevo uno de sus extremos."));
    }
    if (link->a==key || link->b==key)
        return notice(QStringLiteral("Los extremos no cambian. Elija otro punto o pulse Esc."));
    if (m_suppressUndo)
        return notice(QStringLiteral("Espere a que termine la edición del banco."));
    const bool restoreArc=link->bendGuide==key;
    pushUndoSnapshot();
    if (restoreArc) link->bendGuide.clear();
    else link->bendGuide=key;
    m_pendingHoleA.clear();
    m_bendWireId.clear();
    // This is a presentation change, so do not advance the solver, thermal
    // state, instruments or the schematic electrical revision.
    rebuildDynamicMeshes();
    if (restoreArc) return notice(QStringLiteral("Curva automática de %1 restaurada.").arg(QString::fromStdString(sid)));
    return notice(QStringLiteral("%1 pasa sobre %2, sin conectar ese orificio.")
                  .arg(QString::fromStdString(sid),holeLabel(endpoint)));
}

QVariantMap LabBridge::breadboardContact(const QString& endpoint) const {
    Socket socket;
    const auto key=endpoint.toStdString();
    if (!socket.parse(key)) return {};

    // Match the seated contacts, not the entire clip or jumper-connected net.
    // During a move only that component's A/B sockets will be released. Meter
    // probes and scope clips are allowed to *touch* seated conductors.
    const bool bendEditing=m_activeTool=="wire_bend";
    const bool moving=m_activeTool=="move" && !m_movingCompId.isEmpty();
    const bool inserting=m_activeTool=="leg" ? !m_liftId.isEmpty()
                         : m_activeTool=="move" ? moving
                         : m_activeTool!="inspect" && m_activeTool!="remove" &&
                           m_activeTool!="remove_wire" && m_activeTool!="tool_caliper" &&
                           m_activeTool!="dmm_r" && m_activeTool!="dmm_b" && m_activeTool!="trace_net" &&
                           !bendEditing && !scopeToolSelected();
    // Only resolve jumpers when inspecting a specific connection, not for
    // every empty socket during fly-over. Compare copper, not solver labels:
    // equal numerical voltage alone is not electrical continuity.
    std::optional<lab::BoardNets> wiring;
    auto joined=[&](const std::string& a,const std::string& b) {
        const auto left=lab::rawNetOfEndpoint(a),right=lab::rawNetOfEndpoint(b);
        if (left==right) return true;
        if (m_state.wires.empty()) return false;
        if (!wiring) wiring.emplace(m_state);
        return wiring->root(left)==wiring->root(right);
    };
    QStringList owners;
    QString shunted;
    bool reserved=false;
    auto owner=[&](const std::string& ep,const std::string& id,const QString& suffix,bool releases=false) {
        if (ep!=key) return;
        owners.append(QString::fromStdString(id)+suffix);
        if (!releases) reserved=true;
    };
    for (const auto& c : m_state.comps) {
        const bool release=moving && c.id==m_movingCompId.toStdString();
        if (!lifted(c,false)) owner(c.a,c.id,QStringLiteral(".A"),release);
        if (!lifted(c,true)) owner(c.b,c.id,QStringLiteral(".B"),release);
        owner(c.c,c.id,QStringLiteral(".C"));
        owner(c.d,c.id,QStringLiteral(".D"));
        owner(c.e,c.id,QStringLiteral(".E"));
        if ((c.a==key || c.b==key) && !c.a.empty() && !c.b.empty() &&
            c.c.empty() && c.d.empty() && c.e.empty() &&
            !lifted(c,false) && !lifted(c,true) && joined(c.a,c.b))
            shunted=QString::fromStdString(c.id);
    }
    const bool source=m_activeTool=="PSU_CH1_POS" || m_activeTool=="PSU_CH1_NEG";
    const auto sourceKey=source ? m_activeTool.toStdString() : std::string{};
    const auto sourceLabel=!source ? QString{} : m_activeTool=="PSU_CH1_POS" ? QStringLiteral("CH1 +") : QStringLiteral("CH1 −");
    QString sourceLead, bendWire;
    const auto activeBendWire=m_bendWireId.toStdString();
    bool wireGuideOccupiedByEndpoint=false, isBendGuide=false;
    for (const auto& w : m_state.wires) {
        owner(w.a,w.id,{});
        owner(w.b,w.id,{});
        if (source && (lab::rawNetOfEndpoint(w.a)==sourceKey || lab::rawNetOfEndpoint(w.b)==sourceKey))
            sourceLead=QString::fromStdString(w.id);
        if (!bendEditing || !boardJumper(w)) continue;
        const bool terminal=w.a==key || w.b==key;
        if (!m_pendingHoleA.isEmpty()) {
            if (w.id==activeBendWire) {
                bendWire=m_bendWireId;
                wireGuideOccupiedByEndpoint=terminal;
                isBendGuide=w.bendGuide==key;
            }
        } else if (terminal || (bendWire.isEmpty() && w.bendGuide==key)) {
            bendWire=QString::fromStdString(w.id);
            isBendGuide=!terminal;
        }
    }

    const bool blocked=inserting && reserved;
    const auto start=socket.at(0), end=socket.at(socket.size()-1);
    QString alternative;
    if (blocked) {
        // Suggest, never take, the nearest available hole on this *same*
        // copper clip. Never cross the central channel or a rail break.
        for (int d=1;d<socket.size() && alternative.isEmpty();++d) {
            for (int i : {socket.offset()-d,socket.offset()+d}) {
                if (i<0 || i>=socket.size()) continue;
                const auto candidate=socket.at(i);
                if (candidate!=m_pendingHoleA && !occupiedBreadboardSocket(candidate.toStdString())) {
                    alternative=candidate;
                    break;
                }
            }
        }
    }
    const auto first=m_pendingHoleA.toStdString();
    const bool sameHole=endpoint==m_pendingHoleA;
    const bool sameStrip=!bendEditing && !first.empty() && lab::rawNetOfEndpoint(first)==lab::rawNetOfEndpoint(key);
    const bool sameNode=!bendEditing && !first.empty() && (sameStrip || joined(first,key));
    const bool bridgesCH1=source && sourceLead.isEmpty() &&
        joined(key,m_activeTool=="PSU_CH1_POS" ? "PSU_CH1_NEG" : "PSU_CH1_POS");
    const QString strip=socket.rail
        ? QStringLiteral("Riel · %1 a %2").arg(socket.row-socket.offset()+1).arg(socket.row-socket.offset()+21)
        : QStringLiteral("Tira · %1 a %2").arg(holeLabel(start),holeLabel(end));
    return {{"hole",endpoint},{"label",holeLabel(endpoint)},{"strip",strip},
            {"stripStart",start},{"stripEnd",end},{"occupied",!owners.isEmpty()},
            {"owner",owners.join(QStringLiteral(", "))},{"blocked",blocked},
            {"alternative",alternative},{"alternativeLabel",alternative.isEmpty()?QString{}:holeLabel(alternative)},
            {"sameHole",sameHole},{"sameStrip",sameStrip},{"sameNode",sameNode},
            {"movingId",m_movingCompId},{"inserting",inserting},
            {"sourceLabel",sourceLabel},{"sourceLead",sourceLead},
            {"bendWire",bendWire},{"bendOwnTerminal",wireGuideOccupiedByEndpoint},{"isBendGuide",isBendGuide},
            {"bridgesCH1",bridgesCH1},{"shunted",shunted}};
}

QVariantList LabBridge::liftedBreadboardContacts() const {
    QVariantList result;
    // A disconnected terminal retains its last physical position. This is
    // not a spare conductor, and another component may since have occupied it.
    for (const auto& c : m_state.comps) {
        for (bool pinB : {false,true}) {
            if (!lifted(c,pinB)) continue;
            const auto& key=pinB?c.b:c.a;
            Socket socket;
            if (!socket.parse(key)) continue;
            const auto hole=QString::fromStdString(key);
            const auto id=QString::fromStdString(c.id);
            const auto pin=pinB ? QStringLiteral("B") : QStringLiteral("A");
            result.append(QVariantMap{{"hole",hole},{"label",holeLabel(hole)},{"id",id},{"pin",pin},
                                      {"title",id+"."+pin},{"placing",m_liftId==id && c.lifted==(pinB?"b":"a")}});
        }
    }
    return result;
}

QString LabBridge::traceSchematicContact(const QString& id,const QString& revision,bool pinB) {
    // Resolve the physical pin of the *live* selection. A draft ID, an old
    // revision or a no-longer-unique instance may never move the other view.
    const auto* part=editableSchematicPart(id,revision);
    if (!part)
        return QStringLiteral("La mesa o la selección cambió, o hay una conexión pendiente. Revise la pieza y vuelva a intentarlo.");
    const QString pin=id+QStringLiteral(".")+(pinB ? QStringLiteral("B") : QStringLiteral("A"));
    if (lifted(*part,pinB))
        return QStringLiteral("%1 está al aire. No hay contacto eléctrico para rastrear.").arg(pin);
    if (!m_liftId.isEmpty())
        return QStringLiteral("Termine de colocar la patilla pendiente antes de rastrear otro contacto.");
    const auto& address=pinB ? part->b : part->a;
    Socket point;
    if (!point.parse(address))
        return QStringLiteral("%1 no tiene un orificio físico válido en esta mesa.").arg(pin);
    const auto origin=QString::fromStdString(address);
    {
        // Publish the complete trace selection once; no intermediate empty
        // readout, solve, history entry, wire, or operation on the drawing.
        const QSignalBlocker blocked(this);
        setActiveTool(QStringLiteral("trace_net"));
        m_tracedHole=origin;
        m_notice=QStringLiteral("%1 · %2 · Continuidad de cobre. Pulse Esc para salir.").arg(pin,holeLabel(origin));
    }
    emit stateChanged();
    return {};
}

QVariantMap LabBridge::schematicPinAtTracedContact() const {
    const auto unavailable=[](const QString& reason) -> QVariantMap {return {{"reason",reason}};};
    if (m_activeTool!=QStringLiteral("trace_net") || m_tracedHole.isEmpty() ||
        !m_pendingHoleA.isEmpty() || !m_movingCompId.isEmpty() || !m_liftId.isEmpty() || m_suppressUndo)
        return unavailable(QStringLiteral("Primero rastree un contacto de la protoboard."));
    const auto net=breadboardNetAt(m_tracedHole);
    if (net.isEmpty()) return unavailable(QStringLiteral("El orificio no es válido."));
    const auto key=m_tracedHole.toStdString();
    const lab::BenchComp* found=nullptr;
    int pin=-1;
    bool airborne=false;
    for (const auto& part:m_state.comps) {
        int i=0;
        for (const auto* address:{&part.a,&part.b,&part.c,&part.d,&part.e}) {
            const int p=i++;
            if (*address!=key) continue;
            if (p<2 && lifted(part,p==1)) { airborne=true; continue; }
            if (found) return unavailable(QStringLiteral("Este orificio contiene varias patillas; no se elegirá una automáticamente."));
            found=&part;
            pin=p;
        }
    }
    if (!found) return unavailable(airborne ? QStringLiteral("La patilla de este orificio está al aire.")
                                           : QStringLiteral("No hay una patilla asentada en el orificio seleccionado."));
    if (pin>1 || found->id.empty() ||
        std::count_if(m_state.comps.begin(),m_state.comps.end(),[&](const auto& p){return p.id==found->id;})!=1)
        return unavailable(QStringLiteral("Esta patilla no se puede identificar de forma única en el esquema vivo."));
    return {{"id",QString::fromStdString(found->id)},{"pin",pin==1 ? QStringLiteral("B") : QStringLiteral("A")},
            {"origin",m_tracedHole},{"revision",schematicBenchRevision()}};
}

QString LabBridge::selectTracedSchematicPin(const QString& revision,const QString& origin) {
    if (revision!=schematicBenchRevision() || origin!=m_tracedHole)
        return QStringLiteral("Cambió el contacto o la mesa. Vuelva a seleccionar el orificio.");
    const auto pin=schematicPinAtTracedContact();
    if (pin.contains("reason")) return pin.value("reason").toString();
    setSelectedCompId(pin.value("id").toString());
    return {};
}

QVariantMap LabBridge::breadboardNetAt(const QString& endpoint) const {
    const auto key=endpoint.toStdString();
    Socket original;
    if (!original.parse(key)) return {};
    // Distinguish an invalid physical address from a literal named endpoint.
    // Some legacy imports can be created through the API outside JSON checks.
    // Render no continuity through malformed socket aliases.
    const auto validKey=[](const std::string& value) {
        if (!lab::breadboard::verify_detail::label(value)) return false;
        if (!value.starts_with("H:") && !value.starts_with("RAIL:")) return true;
        Socket address;
        return address.parse(value);
    };
    lab::LabBenchState conductors;
    for (const auto& wire : m_state.wires)
        if (validKey(wire.a) && validKey(wire.b)) conductors.wires.push_back(wire);
    const lab::BoardNets copper(conductors);
    const auto root=[&](const std::string& address) {
        return copper.root(lab::rawNetOfEndpoint(address));
    };
    const auto target=root(key);
    const auto joined=[&](const std::string& address) {
        return validKey(address) && root(address)==target;
    };
    QVariantList clips;
    int sockets=0;
    const auto addClip=[&](const Socket& clip) {
        const auto first=clip.at(0), last=clip.at(clip.size()-1);
        if (root(first.toStdString())!=target) return;
        clips.append(QVariantMap{{"from",first},{"to",last},{"rail",clip.rail}});
        sockets+=clip.size();
    };
    for (int strip=0;strip<20;strip+=5)
        for (int row=0;row<63;++row) addClip({false,strip,row});
    for (int rail=0;rail<8;++rail)
        for (int row=0;row<63;row+=21) addClip({true,rail,row});
    QStringList terminals, openPins, bridges;
    std::set<std::string> endpoints;
    for (const auto& p : m_state.comps) {
        const auto id=QString::fromStdString(p.id);
        const auto pin=[&](const std::string& address,const QString& name,bool open) {
            if (!joined(address)) return;
            auto& list=open ? openPins : terminals;
            list.append(QStringLiteral("%1.%2 · %3").arg(id,name,holeLabel(QString::fromStdString(address))));
        };
        pin(p.a,QStringLiteral("A"),lifted(p,false));
        pin(p.b,QStringLiteral("B"),lifted(p,true));
        pin(p.c,QStringLiteral("C"),false);
        pin(p.d,QStringLiteral("D"),false);
        pin(p.e,QStringLiteral("E"),false);
    }
    for (const auto& w : conductors.wires) {
        if (!joined(w.a) || !joined(w.b)) continue;
        bridges.append(QString::fromStdString(w.id));
        for (const auto* leg : {&w.a,&w.b}) {
            Socket socket;
            if (!socket.parse(*leg)) endpoints.insert(lab::rawNetOfEndpoint(*leg));
        }
    }
    QStringList external;
    for (const auto& end : endpoints) external.append(holeLabel(QString::fromStdString(end)));
    std::sort(bridges.begin(),bridges.end());
    bridges.removeDuplicates();
    const auto clipCount=clips.size();
    const bool shortCh1=endpoints.contains("PSU_CH1_POS") && endpoints.contains("PSU_CH1_NEG");
    const auto top=[&](const QStringList& labels) {
        return labels.size()<=6 ? labels : labels.mid(0,6);
    };
    return {{"origin",endpoint},{"originLabel",holeLabel(endpoint)},{"clips",clips},
            {"clipCount",clipCount},{"socketCount",sockets},{"shortCh1",shortCh1},
            {"terminalCount",terminals.size()},{"terminals",top(terminals)},
            {"openCount",openPins.size()},{"openPins",top(openPins)},
            {"externalCount",external.size()},{"external",top(external)},
            {"bridgeCount",bridges.size()},{"bridges",top(bridges)}};
}
} // namespace lab3d
