// Isolated --preset 12 --asymmetric-workflow-only. Parent provides UI-only
// operations from reference_workflow_ui.inc. Neither load nor apply a board:
// the independent drawing is an oracle for the manual placement, not its seed.
if (!check("asym_blank",blank && openDrawing() && counts(0,0) && state()==empty,
           "Empty editor and bench, no generator, source, probe or fixture")) return;

const auto commitField=[&](const QString& name,const QString& value) {
    if (!enter(name,value)) return false;
    auto* field=item(name);
    if (!field || !field->hasFocus()) return false;
    QKeyEvent down(QEvent::KeyPress,Qt::Key_Return,Qt::NoModifier);
    QKeyEvent up(QEvent::KeyRelease,Qt::Key_Return,Qt::NoModifier);
    QCoreApplication::sendEvent(field,&down);
    QCoreApplication::sendEvent(field,&up);
    waitRenderedFrames(win,2);
    return !field->property("dirty").toBool() && editor("invalidEntry").toString().isEmpty();
};
struct AsymPart { const char *id,*from,*to; qreal x,y; int kilo; };
const AsymPart expected[]{
    {"R1","H:2:10","H:2:18",.35,.22,1}, {"R2","H:4:18","H:4:34",.55,.60,2},
    {"R3","H:7:18","H:7:26",.64,.22,1}, {"R4","H:8:26","H:8:34",.83,.64,3}
};
const auto symbol=[&](const QString& id) -> QVariantMap {
    const auto parts=editor("parts").toList();
    for (const auto& p:parts) if (p.toMap().value("id").toString()==id) return p.toMap();
    return {};
};
const auto drawParts=[&] {
    if (!place("CH1",.14,.51) || !click("edTurn") || symbol("CH1").value("value").toDouble()!=5. ||
        std::abs(symbol("CH1").value("limitAmps").toDouble()-.1)>1.e-9) return false;
    for (const auto& p:expected) {
        if (!place("R",p.x,p.y) || editor("selected").toString()!=p.id ||
            !commitField("edValue",QString::number(p.kilo)+"k") ||
            symbol(p.id).value("value").toDouble()!=p.kilo*1000.) return false;
    }
    return counts(5,0) && state()==empty;
};
if (!check("asym_symbols",drawParts(),
           "CH1 5 V / 100 mA, 1k, 2k, 1k and 3k by typing, change focus with Return",
           "01-cuatro-resistencias")) return;
const auto link=[&](const QString& a,const QString& b,int n) {
    return click("edPin_"+a) && click("edPin_"+b) && counts(5,n);
};
const auto nameNet=[&](const QString& key,const QString& name) {
    const auto count=editor("wireCount").toInt();
    for (int n=0;n<count;++n) {
        if (!click("edNextWire")) return false;
        const auto pins=editor("chosenWire").toList();
        if (pins.size()!=2 || !pins.contains(key)) continue;
        return commitField("edNetName",name) &&
            editor("aliases").toMap().value(editor("nets").toMap().value(key).toString()).toString()==name;
    }
    return false;
};
if (!check("asym_label",link("R1_b","R2_a",1) && nameNet("R1.b","X"),
           "Name the first wired net X before adding the branch")) return;

// Target a real, clear interior point on the existing stroke. Derive it
// from the painted polyline, never from pin coordinates or a JS callback.
QPointF branchPoint;
qreal clearSpan=0;
const auto stroke=[&] {
    auto* canvas=item("edTraces");
    if (!canvas) return false;
    const auto routes=plain(canvas->property("paths")).toList();
    if (routes.size()!=1) return false;
    const auto path=routes.front().toList();
    auto point=[](const QVariant& sample) {
        const auto p=sample.toMap();
        return p.contains("x") && p.contains("y") ?
            QPointF(p.value("x").toDouble(),p.value("y").toDouble()) : sample.toPointF();
    };
    for (qsizetype i=1;i<path.size();++i) {
        QLineF segment(canvas->mapToScene(point(path.at(i-1))),canvas->mapToScene(point(path.at(i))));
        if (segment.length()<30 || segment.length()<=clearSpan || !validPoint(canvas,segment.center())) continue;
        if (QLineF(segment.center(),itemCenter("edPin_R1_b")).length()<18 ||
            QLineF(segment.center(),itemCenter("edPin_R2_a")).length()<18) continue;
        clearSpan=segment.length();
        branchPoint=segment.center();
    }
    return clearSpan>0;
};
const bool armed=click("edPin_R3_a") && editor("pendingPin").toString()=="R3.a" && until(stroke);
if (armed) {
    lastAction=QString("edTraces at %1,%2").arg(branchPoint.x()).arg(branchPoint.y());
    sendQtMouseClick(win,branchPoint);
}
const auto branched=[&] {
    if (!counts(5,2) || !editor("pendingPin").toString().isEmpty()) return false;
    const auto edge=editor("wires").toList().at(1).toList();
    const auto pins=editor("nets").toMap();
    const auto x=pins.value("R1.b").toString();
    return edge.size()==2 && edge.contains("R3.a") && (edge.contains("R1.b") || edge.contains("R2.a")) &&
        !x.isEmpty() && pins.size()==10 && pins.value("R2.a")==x && pins.value("R3.a")==x &&
        editor("aliases").toMap().value(x)=="X" && state()==empty;
};
const bool joined=armed && until(branched);
if (!check("asym_branch",joined,QString("R3.a by click on X, not a pin, segment %1 DIP at %2,%3; wires %4")
           .arg(clearSpan).arg(branchPoint.x()).arg(branchPoint.y()).arg(editor("wireCount").toInt()),
           "02-ramal-sobre-cable")) return;
const auto partition=[&] {
    const auto pins=editor("nets").toMap(), aliases=editor("aliases").toMap();
    const auto hi=pins.value("CH1.a").toString(), lo=pins.value("CH1.b").toString();
    const auto x=pins.value("R1.b").toString(), y=pins.value("R3.b").toString();
    return counts(5,6) && pins.size()==10 && editor("openPins").toList().isEmpty() &&
        !hi.isEmpty() && !x.isEmpty() && !y.isEmpty() && !lo.isEmpty() &&
        hi!=lo && hi!=x && hi!=y && x!=lo && x!=y && y!=lo &&
        aliases.size()==2 && aliases.value(x)=="X" && aliases.value(y)=="Y" &&
        pins.value("R1.a")==hi && pins.value("R2.a")==x && pins.value("R3.a")==x &&
        pins.value("R4.a")==y && pins.value("R2.b")==lo && pins.value("R4.b")==lo;
};
const bool wired=link("R3_b","R4_a",3) && nameNet("R3.b","Y") &&
    link("CH1_a","R1_a",4) && link("R2_b","CH1_b",5) && link("R4_b","CH1_b",6) &&
    partition() && state()==empty;
if (!check("asym_design",wired,"10 pins / 4 nets, X={R1.b,R2.a,R3.a}, Y={R3.b,R4.a}; CH1 = 5 V",
           "03-esquema-con-ramal")) return;
const auto handDrawing=editor("parts").toList(), handLinks=editor("wires").toList();
const auto draftUnchanged=[&] {
    return partition() && editor("parts").toList()==handDrawing && editor("wires").toList()==handLinks;
};
const bool exitEditor=click("edCancel") && until([&]{return !item("edBoard") && !editor("visible").toBool();}) &&
    (!win->property("schematicPanelOpen").toBool() || click("btnSchematicPanel")) &&
    (!editor("ready").toBool()) && draftUnchanged() && state()==empty;
if (!check("asym_empty_after_drawing",exitEditor,"Drawing closed without Apply; physical board still empty")) return;

// The BOM must describe the bench, not the retained (nonempty) drawing.
const auto inventoryOpen=[&] {
    return catalog() && click("btnBoardInventory") && closedCatalog() &&
        until([&]{return item("inventoryContent") && enabled("inventoryClose");});
};
const auto inventoryModel=[&] {
    auto* contents=item("inventoryContent");
    return contents ? plain(contents->property("snapshot")).toMap() : QVariantMap{};
};
const auto inventoryClose=[&] {
    return click("inventoryClose") && until([&]{return !item("inventoryContent");});
};
const auto inventoryPath=QDir(uiTestDir).absoluteFilePath("inventory-"+QUuid::createUuid().toString(QUuid::WithoutBraces)+".csv");
const auto inventoryUrl=QUrl::fromLocalFile(inventoryPath).toString(QUrl::FullyEncoded);
const bool emptyInventory=inventoryOpen() && item("inventoryEmpty") && !enabled("inventoryCsv") &&
    inventoryModel().contains("groups") && inventoryModel().value("groups").toList().isEmpty() &&
    inventoryModel().value("componentCount",-1).toInt()==0 &&
    !bridge.exportMountedInventoryCsv(inventoryUrl,inventoryModel().value("token").toString()) &&
    !QFileInfo::exists(inventoryPath) && draftUnchanged() && state()==empty;
if (!check("asym_empty_inventory",emptyInventory,"Five symbols in the unplaced draft, no physical equipment listed or exported",
           "03b-lista-vacia")) return;
if (!check("asym_close_inventory_empty",inventoryClose() && draftUnchanged() && state()==empty,"Closing the inventory preserves both views")) return;

// Build the same network mechanically: four two-pin components, two real
// jumpers across the centre gap and two external leads. Never call the
// circuit mutation API to rescue an interaction that failed.
const auto socket=[&](const QString& key) {
    waitRenderedFrames(win,3); // labels and practice tools can resize View3D
    return selectSocket(key);
};
const auto fitted=[&](int count,bool displaced=false) {
    if (int(bench.comps.size())!=count) return false;
    for (int i=0;i<count;++i) {
        const auto& p=expected[i];
        const auto& c=bench.comps[size_t(i)];
        if (c.id!=p.id || c.kind!="R" || c.nominal!=p.kilo*1000. ||
            c.a!=(displaced && i==2 ? "H:7:19" : p.from) || c.b!=p.to ||
            !c.lifted.empty() || c.pinADisconnected || c.pinBDisconnected) return false;
    }
    return true;
};
const auto populate=[&] {
    int count=0;
    for (const auto& p:expected) {
        if (!catalog() || !click("componentRow_R") ||
            !enter("componentNominal",QString::number(p.kilo)+"k") || !click("componentPlaceBoard") ||
            !closedCatalog() || bridge.activeTool()!="CUSTOM" || bridge.customCompKind()!="R" ||
            bridge.customCompValue()!=p.kilo*1000. || !fitted(count) || !bench.wires.empty() ||
            !until([&]{return win->property("activeView").toString()=="Protoboard";}) ||
            !socket(p.from) || bridge.pendingHoleA()!=p.from || !fitted(count) ||
            !socket(p.to) || !bridge.pendingHoleA().isEmpty() || !fitted(count+1)) return false;
        ++count;
    }
    return !bridge.psuOn() && bench.wires.empty() && draftUnchanged();
};
const bool mounted=populate();
if (!check("asym_hand_mount",mounted,QString("%1/4 manually mounted with eight distinct sockets, no jumpers yet")
           .arg(bench.comps.size()),"04-montaje-manual")) return;
const auto pairAcross=[&](int row) {
    const auto n=bench.wires.size();
    const auto from=QString("H:3:%1").arg(row), to=QString("H:5:%1").arg(row);
    return socket(from) && bridge.pendingHoleA()==from && bench.wires.size()==n &&
        socket(to) && bridge.pendingHoleA().isEmpty() && bench.wires.size()==n+1 &&
        bench.wires.back().a==from.toStdString() && bench.wires.back().b==to.toStdString();
};
const auto armJumper=[&] {
    return catalog() && enter("componentSearch","puente") && until([&]{return enabled("componentRow_wire");}) &&
        click("componentRow_wire") && click("componentPlaceBoard") && closedCatalog() && bridge.activeTool()=="wire";
};
const bool jumpers=armJumper() && pairAcross(18) && (bridge.activeTool()=="wire" || armJumper()) &&
    pairAcross(34) && !bridge.psuOn() && fitted(4) && draftUnchanged();
if (!check("asym_jumpers",jumpers,"Two different clips on each row; jumper X d19-f19 and jumper 0 d35-f35",
           "05-puentes-ranura")) return;
const auto comparison=[&] {
    auto* cue=item("boardContactCue");
    return cue ? plain(cue->property("correspondence")).toMap() : QVariantMap{};
};
const auto matches=[&](const QString& code,bool setup) {
    return until([&] {
        const auto v=comparison();
        return item("boardDrawingComparison") && v.value("code").toString()==code &&
            v.value("ok").toBool()==(code=="ok") &&
            (code!="ok" || (v.contains("sourceMatches") && v.value("sourceMatches").toBool()==setup));
    });
};
const auto contactInfo=[&]{return comparison().value("message").toString();};
const bool attached=sourceLead(true,"H:0:10") && sourceLead(false,"H:0:34") && bench.wires.size()==4 &&
    !bridge.psuOn() && bridge.psuVoltage()==5. && std::abs(bridge.psuIlimit()-.5)<1.e-9 &&
    fitted(4) && draftUnchanged() && matches("ok",false);
if (!check("asym_supply",attached,"CH1 + a11 and - a35, 5 V OFF; 500 mA vs drawing 100 mA: "+contactInfo(),
           "06-alimentacion-distinta")) return;
{
    const auto off=bridge.resistiveOperatingPoint();
    if (!check("asym_op_output_off",!off.value("ok").toBool() && off.value("sections").toList().isEmpty() &&
               off.value("reason").toString().contains("apagada") && draftUnchanged(),
               "Power off must not look like a solved circuit of zeros: "+off.value("reason").toString())) return;
}
const auto limitAndPower=[&] {
    if (!click("camera:GPE-2323") || !until([&] {
        return debugPickAt(win,projectControl(win,"GPE_KNOB_CH1_I"))=="GPE_KNOB_CH1_I" &&
               debugPickAt(win,projectControl(win,"GPE_BTN_OUTPUT"))=="GPE_BTN_OUTPUT";
    })) return false;
    for (int tick=1;tick<=8;++tick) {
        sendQtMouseWheel(win,projectControl(win,"GPE_KNOB_CH1_I"),-120);
        if (std::abs(bridge.psuIlimit()-(.5-.05*tick))>1.e-8 || bridge.psuOn()) return false;
    }
    return hit("GPE_BTN_OUTPUT") && bridge.psuOn() && !bridge.psuCC() && bridge.psuMode()==0;
};
const bool energised=limitAndPower();
if (!check("asym_energise",energised,QString("CH1 via current knob 8 ticks + OUTPUT, limit %1 mA, %2 V, CV=%3")
           .arg(bridge.psuIlimit()*1000.).arg(bridge.psuVoltage()).arg(!bridge.psuCC()),
           "07-fuente-cv")) return;
const auto electrical=[&](bool displaced,QString& detail) {
    // Verify each conductive class independently of the diagram and check
    // the actual solved nodes, never a guessed 'mid' label or missing->0.
    const lab::BoardNets copper(bench);
    const auto high=copper.node("PSU_CH1_POS"), lo=copper.node("PSU_CH1_NEG");
    const auto x=copper.node("H:2:18"), y=copper.node("H:7:26");
    const auto& out=bridge.output();
    const auto& dc=out.dc;
    const auto read=[](const auto& table,const std::string& name) {
        const auto found=table.find(name);
        return found==table.end() ? std::numeric_limits<double>::quiet_NaN() : found->second;
    };
    const auto vx=read(dc.nodeV,x), vy=read(dc.nodeV,y), vp=read(dc.nodeV,high);
    const auto i1=read(dc.currents,"R1"),i2=read(dc.currents,"R2");
    const auto i3=read(dc.currents,"R3"),i4=read(dc.currents,"R4");
    // CH1 has 50 milliohms of internal series resistance. Load below X is
    // 2k || (1k + 3k); the second path disconnects when R3.a goes to h20.
    const double load=displaced ? 2000. : 4000./3.;
    const double it=5./(1000.+.05+load), ex=it*load, ey=displaced ? 0. : .75*ex;
    const double branch=displaced ? 0. : ex/4000.;
    const double headroom=bridge.psuIlimit()-out.psuIout;
    detail=QString("Vs=%1 V X=%2 V Y=%3 V; mA: CH1=%4 R1=%5 R2=%6 R3=%7 R4=%8 margin=%9")
        .arg(vp,0,'g',9).arg(vx,0,'g',9).arg(vy,0,'g',9).arg(out.psuIout*1000.,0,'g',9)
        .arg(i1*1000.,0,'g',9).arg(i2*1000.,0,'g',9).arg(i3*1000.,0,'g',9)
        .arg(i4*1000.,0,'g',9).arg(headroom*1000.,0,'g',9);
    const auto h20=copper.node("H:7:19");
    return fitted(4,displaced) && bench.wires.size()==4 && bridge.psuOn() && !bridge.psuCC() &&
        !out.dmmConnected && dc.ok && dc.converged && lo=="0" && high!=lo && x!=lo && y!=lo &&
        high!=x && high!=y && x!=y &&
        high==copper.node("H:2:10") && x==copper.node("H:4:18") && x==copper.node("H:7:18") &&
        y==copper.node("H:8:26") && lo==copper.node("H:4:34") && lo==copper.node("H:8:34") &&
        h20!=x && h20!=y && h20!=high && h20!=lo &&
        std::abs(vp-(5.-.05*it))<1.e-5 && std::abs(vx-ex)<1.e-5 && std::abs(vy-ey)<1.e-5 &&
        std::abs(i1-it)<1.e-8 && std::abs(i2-ex/2000.)<1.e-8 && std::abs(i3-branch)<1.e-8 &&
        std::abs(i4-branch)<1.e-8 && std::abs(i1-i2-i3)<1.e-8 && std::abs(i3-i4)<1.e-8 &&
        std::abs(out.psuIout-it)<1.e-8 && headroom>.0978 && std::abs(headroom-(.1-it))<1.e-8;
};

QString baseline, errorLabel, recovery;
const bool solved=electrical(false,baseline);
if (!check("asym_kcl",solved,baseline+"; CC solution, 50 mOhm CH1, no meter")) return;
if (!check("asym_equal",click("camera:Protoboard") && matches("ok",true) && draftUnchanged(),
           "Connected network and source settings match the drawing","08-redes-coinciden")) return;

// One group per nominal part, one CSV row per actual instance. Comparing
// only the count would miss swapped pins, duplicates or a collapsed branch.
const auto beforeList=state();
const bool openInventory=inventoryOpen();
const auto list=inventoryModel();
const auto rows=list.value("groups").toList();
const auto revision=list.value("revision").toString();
const auto inventoryToken=list.value("token").toString();
const auto findInventoryRow=[](const QVariantMap& data,const QString& id) {
    for (const auto& entry:data.value("groups").toList()) {
        const auto group=entry.toMap();
        for (const auto& r:group.value("instances").toList()) {
            const auto one=r.toMap();
            if (one.value("id").toString()==id) return one;
        }
    }
    return QVariantMap{};
};
const auto resistorsMatch=[&] {
    const auto group=rows.value(0).toMap();
    if (group.value("quantity").toInt()!=2 || group.value("refs").toString()!="R1, R3" ||
        group.value("kind").toString()!="R" || group.value("unit").toString()!=QStringLiteral("Ω") ||
        group.value("nominal").toDouble()!=1000. || !group.value("label").toString().contains("1 kΩ")) return false;
    for (const auto& expectedPart:expected) {
        const auto entry=findInventoryRow(list,expectedPart.id);
        if (entry.value("effective").toDouble()!=1000.*expectedPart.kilo ||
            entry.value("rawA").toString()!=expectedPart.from || entry.value("rawB").toString()!=expectedPart.to ||
            entry.value("stateA").toString()!="asignada" || entry.value("stateB").toString()!="asignada") return false;
    }
    for (const auto& wire:bench.wires) {
        const auto w=findInventoryRow(list,QString::fromStdString(wire.id));
        if (w.value("rawA").toString().toStdString()!=wire.a || w.value("rawB").toString().toStdString()!=wire.b) return false;
    }
    const auto source=findInventoryRow(list,"CH1");
    return source.value("rawA").toString()=="PSU_CH1_POS" && source.value("rawB").toString()=="PSU_CH1_NEG";
};
const bool listCorrect=openInventory && enabled("inventoryCsv") && item("inventoryRow_R1") &&
    revision==bridge.schematicBenchRevision() && inventoryToken.startsWith(revision+":") &&
    inventoryToken.size()==revision.size()+65 && list.value("componentCount").toInt()==4 &&
    list.value("wireCount").toInt()==4 && list.value("connectedSources").toInt()==1 &&
    resistorsMatch() && beforeList==state() && draftUnchanged();
if (!check("asym_listed",listCorrect,"R1 + R3 grouped, R2 and R4 separate, four wires, one connected channel",
           "08a-lista-del-montaje")) return;
const auto readList=[&]() {
    QFile f(inventoryPath);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray{};
};
const bool written=bridge.exportMountedInventoryCsv(inventoryUrl,inventoryToken);
const auto bytes=readList();
const bool savedList=written && inventoryToken==revision+":"+QString::fromLatin1(QCryptographicHash::hash(bytes,QCryptographicHash::Sha256).toHex()) &&
    !bridge.exportMountedInventoryCsv(inventoryUrl,revision+":"+QString(64,'0')) && readList()==bytes && bytes.startsWith("\xEF\xBB\xBF") && bytes.count("\r\n")==10 &&
    bytes.contains("\"Referencia\",\"Cantidad\"") && bytes.contains("\"R3\",\"1\"") &&
    bytes.contains("\"H:7:18\"") && bytes.contains("\"H:7:26\"") && bytes.contains("\"CH1\",\"1\"") &&
    inventoryClose() && state()==beforeList && draftUnchanged();
if (!check("asym_csv",savedList,"By API, preserving the active drawing and bench: "+inventoryPath)) return;

// Explicit live SVG → real board contact. The independent drawing remains
// untouched, even though its R3 happens to have the same reference label.
const auto pickTraceSymbol=[&] {
    return click("btnSchematicPanel") && until([&]{return item("schSymbol_R3");}) &&
        click("schSymbol_R3") && until([&]{
            return bridge.selectedCompId()=="R3" && accessibleButton("schTraceA");
        });
};
const auto traceState=state();
const auto traceRevision=bridge.schematicBenchRevision();
const bool traceUndo=bridge.canUndo(), traceRedo=bridge.canRedo();
const auto tracePreserved=[&] {
    return state()==traceState && bridge.schematicBenchRevision()==traceRevision &&
        bridge.canUndo()==traceUndo && bridge.canRedo()==traceRedo && draftUnchanged();
};
const bool choseLiveR3=click("camera:Mesa") && pickTraceSymbol() &&
    win->property("activeView").toString()=="Mesa" && tracePreserved();
const bool followed=choseLiveR3 && click("schTraceA") && until([&] {
    return win->property("activeView").toString()=="Protoboard" &&
        !win->property("schematicPanelOpen").toBool() && bridge.activeTool()=="trace_net" &&
        bridge.tracedHole()=="H:7:18" && item("boardTraceSummary");
});
const auto tracedX=followed ? bridge.breadboardNetAt(bridge.tracedHole()) : QVariantMap{};
const auto tracedTerminals=tracedX.value("terminals").toStringList().join("|");
const bool xConfirmed=tracedX.value("originLabel").toString()=="h19" &&
    tracedX.value("clipCount").toInt()==2 && tracedX.value("socketCount").toInt()==10 &&
    tracedX.value("terminalCount").toInt()==3 && tracedX.value("openCount").toInt()==0 &&
    tracedX.value("bridges").toStringList()==QStringList{"W1"} &&
    tracedTerminals.contains("R1.B") && tracedTerminals.contains("R2.A") &&
    tracedTerminals.contains("R3.A") && !tracedTerminals.contains("R3.B");
if (!check("asym_trace_live_contact",followed && xConfirmed && tracePreserved(),
           "Real SVG R3.A → h19, two clips / W1; no history, bench or independent-draft change: "+tracedTerminals,
           "08c-rastrear-desde-esquema")) return;

{
    const auto destination=bridge.schematicPinAtTracedContact();
    const bool exact=destination.value("id").toString()=="R3" && destination.value("pin").toString()=="A" &&
        destination.value("origin").toString()=="H:7:18" && destination.value("revision").toString()==traceRevision;
    const bool reopened=exact && click("boardTraceToSchematic") && until([&]{
        const auto* tag=item("schTracedPin");
        const auto* picked=item("schPicked");
        return tag && picked && tag->property("text").toString().contains("R3.A") &&
            tag->property("text").toString().contains("h19") && picked->property("text").toString().contains("R3") &&
            bridge.selectedCompId()=="R3" && win->property("activeView").toString()=="Protoboard" &&
            win->property("schematicPanelOpen").toBool();
    });
    const bool selected=check("asym_trace_return",reopened && tracePreserved(),
        "Exact h19 contact selects R3.A on its shared net, not R1.B or R2.A: "+
        QString::fromUtf8(QJsonDocument::fromVariant(destination).toJson(QJsonDocument::Compact)),
        "08f-regreso-al-esquema");
    if (!selected || !click("btnSchematicPanel") || !until([&]{return !win->property("schematicPanelOpen").toBool();})) return;
}
const QString pendingOrigin="H:1:41";
const bool firstEnd=armJumper() && socket(pendingOrigin) && bridge.pendingHoleA()==pendingOrigin;
const bool openedDuringWire=firstEnd && pickTraceSymbol();
QString pendingProblem;
const bool pendingPreserved=openedDuringWire && click("schTraceA") && until([&]{
    auto* message=item("schTraceError");
    if (!message) return false;
    pendingProblem=message->property("text").toString();
    return pendingProblem.contains("pendiente") &&
        win->property("schematicPanelOpen").toBool() &&
        win->property("activeView").toString()=="Protoboard" && bridge.activeTool()=="wire" &&
        bridge.pendingHoleA()==pendingOrigin && bridge.tracedHole().isEmpty() && tracePreserved();
});
const bool pendingExplained=check("asym_trace_refuses_pending",pendingPreserved,
    "The open jumper keeps its first socket, camera and active tool: "+pendingProblem,
    "08e-rastreo-conexion-pendiente");
if (win->property("schematicPanelOpen").toBool() && !click("btnSchematicPanel")) return;
if (!pendingExplained) return;

// A one-strip error is not a tiny change in resistance. The visible leg now
// goes to its own node, the branch loses current and the original X rises.
const auto relocate=[&](const QString& from,const QString& to) {
    if (bridge.activeTool()!="leg" && !click("legTool")) return false;
    return socket(from) && bench.comps.at(2).lifted=="a" && matches("lifted",false) &&
        socket(to) && bench.comps.at(2).a==to.toStdString() && bench.comps.at(2).lifted.empty();
};
const bool lifted=click("legTool") && socket("H:7:18") && bench.comps.at(2).lifted=="a" &&
    matches("lifted",false) && draftUnchanged();
if (!check("asym_airborne",lifted,"R3.A lifted from h19; no conducting contact: "+contactInfo(),
           "08b-patilla-levantada")) return;

const auto raised=findInventoryRow(bridge.mountedInventory(),"R3");
const bool staleRefused=revision!=bridge.schematicBenchRevision() &&
    raised.value("rawA").toString()=="H:7:18" && raised.value("stateA").toString()=="abierta" &&
    !bridge.exportMountedInventoryCsv(inventoryUrl,inventoryToken) && readList()==bytes &&
    bench.comps.at(2).lifted=="a" && draftUnchanged();
check("asym_inventory_stale",staleRefused,"R3.A now in air with h19 retained. Stale export refused, previous bytes unchanged.");

const auto raisedState=state();
const auto raisedRevision=bridge.schematicBenchRevision();
const auto raisedView=win->property("activeView").toString();
const bool raisedUndo=bridge.canUndo(), raisedRedo=bridge.canRedo();
const auto raisedPreserved=[&] {
    return state()==raisedState && bridge.schematicBenchRevision()==raisedRevision &&
        bridge.canUndo()==raisedUndo && bridge.canRedo()==raisedRedo &&
        win->property("activeView").toString()==raisedView && bridge.activeTool()=="leg" &&
        bridge.tracedHole().isEmpty() && bench.comps.at(2).lifted=="a" && draftUnchanged();
};
const bool choseLifted=pickTraceSymbol() && raisedPreserved();
// Native calls only test the backend guards with operands the current UI
// cannot produce. The real GUI click below tests what the student sees.
const bool guardsOlder=choseLifted && raisedRevision!=traceRevision &&
    !bridge.traceSchematicContact("R3",traceRevision,false).isEmpty() &&
    !bridge.traceSchematicContact("R4",raisedRevision,false).isEmpty() && raisedPreserved();
QString traceProblem;
const bool openExplained=choseLifted && click("schTraceA") && until([&]{
    auto* message=item("schTraceError");
    if (!message) return false;
    traceProblem=message->property("text").toString();
    return traceProblem.contains("R3.A") && traceProblem.contains("al aire") &&
        win->property("schematicPanelOpen").toBool() && raisedPreserved();
});
const bool traceErrorShown=check("asym_trace_refuses_airborne",guardsOlder && openExplained,
    "Expired revision and mismatched ID refused; current GUI explains the open pin without losing the leg tool: "+traceProblem,
    "08d-rastreo-patilla-abierta");
if (win->property("schematicPanelOpen").toBool() && !click("btnSchematicPanel")) return;
if (!traceErrorShown) return;
// R14. Deliberately inspect the network after the physical substitution at
// h20. An isolated-but-grounded 1k+3k branch genuinely carries 0 A; an
// unseated R3.A before substitution must not have a numerical current.
const auto opEntry=[](const QVariantMap& table,const QString& id) {
    for (const auto& group:table.value("sections").toList())
        for (const auto& row:group.toMap().value("rows").toList()) {
            const auto data=row.toMap();
            if (data.value("id").toString()==id) return data;
        }
    return QVariantMap{};
};
const auto opValue=[&](const QVariantMap& table,const QString& id,const QString& unit,double ideal,double tolerance) {
    const auto row=opEntry(table,id);
    bool valid=false;
    const auto amount=row.value("value").toDouble(&valid);
    return table.value("ok").toBool() && valid && row.value("available").toBool() &&
        row.value("unit").toString()==unit && std::abs(amount-ideal)<=tolerance;
};
const auto opOpenTable=bridge.resistiveOperatingPoint();
const auto opAbsent=[&](const QString& id) {
    const auto row=opEntry(opOpenTable,id);
    return row.contains("available") && !row.value("available").toBool() && !row.contains("value") &&
        row.value("reading").toString()=="Sin contacto" && row.value("detail").toString().contains("A");
};
if (!check("asym_op_open",opOpenTable.value("ok").toBool() && opAbsent("I_R3") && opAbsent("P_R3") &&
           opValue(opOpenTable,"I_R4","A",0.,1.e-13) && draftUnchanged(),
           "R3.A lifted: no I/P number; R4 has a calculated zero from an intact ground path. "+
           opOpenTable.value("reason").toString())) return;
const bool shifted=socket("H:7:19") && draftUnchanged() && matches("open",false) &&
    contactInfo().contains("R3.A") && contactInfo().contains("h20") && electrical(true,errorLabel);
if (!check("asym_misplaced",shifted,contactInfo()+" | "+errorLabel,"09-patilla-h20")) return;
{
    const auto initial=state();
    const auto rev=bridge.schematicBenchRevision();
    const bool canUndo=bridge.canUndo(),canRedo=bridge.canRedo();
    const auto noMutation=[&]{
        return initial==state() && rev==bridge.schematicBenchRevision() && bridge.canUndo()==canUndo &&
               bridge.canRedo()==canRedo && draftUnchanged() && matches("open",false);
    };
    const bool shown=click("btnSchematicPanel") && until([&]{return accessibleButton("schOperatingPoint");}) &&
        click("schOperatingPoint") && until([&]{return item("operatingPointContent") && item("opReading_V1") && item("opReading_V2");});
    auto* body=item("operatingPointContent");
    const auto op=body ? plain(body->property("snapshot")).toMap() : QVariantMap{};
    const auto reading=[&](const QString& id){return opEntry(op,id).value("reading").toString();};
    const auto onScreen=[&](const QString& id) {
        auto* q=item("opReading_"+id);
        return q && validPoint(q,q->mapToScene(q->boundingRect().center())) &&
            !q->property("truncated").toBool() && q->property("text").toString()==reading(id);
    };
    const double amps=5./3000.05;
    const double terminal=amps*3000.;
    const auto opLine=reading("V1")+" / "+reading("V2")+" / "+reading("I_CH1")+" / "+reading("P_CH1")+
        " | "+op.value("reason").toString();
    const bool correct=shown && op.value("revision").toString()==rev &&
        op.value("origin").toString().contains("MNA") && op.value("reference").toString()=="CH1− = 0 V" &&
        op.value("sections").toList().size()==3 &&
        opValue(op,"V1","V",terminal,1.e-6) && opValue(op,"V2","V",amps*2000.,1.e-6) &&
        opValue(op,"I_R1","A",amps,1.e-9) && opValue(op,"I_R2","A",amps,1.e-9) &&
        opValue(op,"I_R3","A",0.,1.e-13) && opValue(op,"I_R4","A",0.,1.e-13) &&
        opValue(op,"P_R1","W",amps*amps*1000.,1.e-9) && opValue(op,"P_R2","W",amps*amps*2000.,1.e-9) &&
        opValue(op,"I_CH1","A",-amps,1.e-9) && opValue(op,"P_CH1","W",amps*terminal,1.e-9) &&
        opEntry(op,"P_CH1").value("label").toString()=="Entregada" &&
        reading("I_CH1").startsWith("−") && reading("P_CH1").startsWith("+") &&
        reading("I_R3")=="0,0000 mA" && onScreen("V1") && onScreen("V2");
    const bool voltsShown=check("asym_op_volts",correct && noMutation(),
        "At h20, CH1+ and R2.A relative to CH1−; I entering CH1+, P delivered at the posts: "+opLine,
        "09a-tabla-tensiones");
    const auto advance=[&](const QString& target) {
        for (int n=0;n<22;++n) {
            auto* focus=win->activeFocusItem();
            while (focus && !focus->property("currentIndex").isValid()) focus=focus->parentItem();
            if (!focus || !focus->hasActiveFocus()) return false;
            const int index=focus->property("currentIndex").toInt();
            auto* selected=focus->property("currentItem").value<QQuickItem*>();
            if (selected && selected->objectName()=="opRow_"+target)
                return until([&]{return onScreen(target);});
            if (index+1>=focus->property("count").toInt()) return false;
            QKeyEvent down(QEvent::KeyPress,Qt::Key_Down,Qt::NoModifier);
            QKeyEvent up(QEvent::KeyRelease,Qt::Key_Down,Qt::NoModifier);
            QCoreApplication::sendEvent(win,&down);
            QCoreApplication::sendEvent(win,&up);
            waitRenderedFrames(win,1);
        }
        return false;
    };
    waitRenderedFrames(win,3);
    const bool currentsShown=shown && advance("I_CH1") && onScreen("I_R3");
    check("asym_op_current",currentsShown && noMutation(),"Down to CH1; a seated unpowered branch reads 0 mA: "+opLine,
        "09b-tabla-corrientes");
    const bool outputShown=currentsShown && advance("P_CH1");
    check("asym_op_power",outputShown && noMutation(),"Power delivered at the posts, excluding internal loss: "+opLine,
        "09c-tabla-potencias");
    const bool dismissed=item("opClose") && click("opClose") && until([&]{
        return !item("operatingPointContent") && item("schOperatingPoint") && item("schOperatingPoint")->hasFocus();
    });
    const bool back=win->property("schematicPanelOpen").toBool() && click("btnSchematicPanel") &&
        until([&]{return !win->property("schematicPanelOpen").toBool();});
    if (!check("asym_op_close",dismissed && back && noMutation(),"Closing restores focus and both documents; no undo command") ||
        !voltsShown || !outputShown) return;
}
const bool reseated=relocate("H:7:19","H:7:18") && draftUnchanged() && matches("ok",true) &&
    electrical(false,recovery);
if (!check("asym_restored",reseated,contactInfo()+" | "+recovery,"10-patilla-h19")) return;

// Reimport may select a different spanning tree or renumber unlabelled
// nets. Compare contacts and aliases by membership, not by wire order.
const auto intact=state();
const auto rawEnds=[&] {
    for (const auto& p:expected) {
        const auto part=symbol(p.id);
        if (part.value("rawA").toString()!=p.from || part.value("rawB").toString()!=p.to ||
            part.value("kind").toString()!="R" || part.value("value").toDouble()!=p.kilo*1000.) return false;
    }
    const auto ch1=symbol("CH1");
    return ch1.value("rawA").toString()=="PSU_CH1_POS" && ch1.value("rawB").toString()=="PSU_CH1_NEG" &&
        ch1.value("value").toDouble()==5. && std::abs(ch1.value("limitAmps").toDouble()-.1)<1.e-8;
};
const bool imported=openDrawing() && draftUnchanged() && symbol("R1").value("rawA").toString().isEmpty() &&
    click("edFrom3D") && until(rawEnds) && partition() && state()==intact;
if (!check("asym_reimport",imported,"Reload from the repaired board; preserve all 10 raw contacts and X/Y membership",
           "11-importar-desde-mesa")) return;
const bool roundTrip=click("edBack") && draftUnchanged() && state()==intact && click("edRedo") &&
    rawEnds() && partition() && state()==intact;
check("asym_reimport_history",roundTrip,"One editor undo and redo leave the physical circuit untouched");
