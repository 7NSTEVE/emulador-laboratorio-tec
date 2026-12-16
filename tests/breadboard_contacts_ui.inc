// Called only by --reference-workflow-only. The UI path projects real
// physical sockets, checks the Qt Quick 3D pick and dispatches a Qt click.
// Test observation uses the bench/solver, not just text or a screenshot.
{
    win->setProperty("drawerOpen",false);
    bridge.setPreset(0);
    bridge.setDmmProbes(false);
    bridge.setProbe("off");
    setViewAndWait(win,"Protoboard");
    const auto findBoardItem=[&](const QString& name)->QQuickItem* {
        QList<QQuickItem*> remaining{win->contentItem()};
        while (!remaining.isEmpty()) {
            auto* item=remaining.takeLast();
            if (item->objectName()==name) return item;
            remaining.append(item->childItems());
        }
        return nullptr;
    };
    auto* cue=findBoardItem("boardContactCue");
    auto* readout=findBoardItem("boardContactReadout");
    const auto cueCount=[&](){return cue ? cue->property("openPinCount").toInt() : -1;};
    const auto headline=[&](){return cue ? cue->property("headline").toString() : QString{};};
    const auto visibleCue=[&](){
        return cue && cue->isVisible() && cue->property("pinVisible").toBool() &&
               readout && readout->isVisible() && readout->width()>0 && readout->height()>0;
    };
    const auto originClicks=[&](const QString& key) -> std::pair<bool,bool> {
        const QPointF pt=projectHole(win,bridge,key);
        if (!QRectF(0,0,win->width(),win->height()).contains(pt) ||
            debugPickAt(win,pt)!="PB_SURFACE") return {};
        const auto t=static_cast<quint64>(QDateTime::currentMSecsSinceEpoch());
        const auto global=win->mapToGlobal(pt);
        const auto send=[&](QEvent::Type type, Qt::MouseButtons held, quint64 offset) {
            QMouseEvent event(type,pt,pt,global,Qt::LeftButton,held,Qt::NoModifier,testDevice());
            event.setTimestamp(t+offset);
            QCoreApplication::sendEvent(win,&event);
        };
        send(QEvent::MouseButtonPress,Qt::LeftButton,0);
        send(QEvent::MouseButtonRelease,Qt::NoButton,1);
        const bool selected=bridge.pendingHoleA()==key;
        send(QEvent::MouseButtonDblClick,Qt::LeftButton,40);
        send(QEvent::MouseButtonRelease,Qt::NoButton,41);
        const bool retained=bridge.pendingHoleA()==key;
        waitRenderedFrames(win,2);
        // Also exercise a repeated plain press, e.g. a slower second click.
        const bool repeat=selectHole(key) && bridge.pendingHoleA()==key &&
            bridge.statusNotice().contains("sigue como origen") && headline().contains("Primer punto");
        return {selected,retained && repeat};
    };
    const auto midOK=[&](){
        return bridge.output().dc.ok && bridge.output().dc.converged &&
               bridge.output().dc.currents.count("R2") && std::abs(bridge.nodeMidVoltage()-5.)<.01;
    };
    const auto liftedOK=[&](){
        return bridge.output().dc.ok && bridge.output().dc.converged &&
               !bridge.output().dc.currents.count("R2") &&
               std::abs(bridge.nodeMidVoltage()-10.)<.01 && cueCount()==1 &&
               !bridge.breadboardContact("H:1:11").value("occupied").toBool();
    };
    const bool closed=midOK() && cueCount()==0 &&
          bridge.breadboardContact("H:1:11").value("owner").toString()=="R2.B";
    bridge.setActiveTool("leg");
    // On preset 0 the leg tool reveals the practice strip; wait for the
    // resized View3D to present before projecting the first physical click.
    waitRenderedFrames(win,3);
    const bool lift=selectHole("H:1:11");
    bridge.clearBoardHover(); // The fault must remain located after the cursor leaves.
    const QString liftShot=snap("contacto-01-patilla-abierta.png");
    addCheck("board_contact_lift_and_solve",closed && lift && liftedOK() && visibleCue() &&
             headline().contains("R2.B") && headline().contains("b12"),
             QStringLiteral("R2.B at b12: Vmid 5 -> %1 V, overlay=%2").arg(bridge.nodeMidVoltage()).arg(headline()),liftShot);

    const auto beforeBusy=lab::benchStateToJson(bridge.state());
    const auto busyRev=bridge.schematicBenchRevision();
    const bool onWire=selectHole("H:0:11");
    const QString busyShot=snap("contacto-02-cable-ocupado.png");
    const auto busy=bridge.breadboardContact("H:0:11");
    addCheck("board_contact_reject_seated_wire",onWire && liftedOK() && visibleCue() &&
             busy.value("blocked").toBool() && busy.value("owner").toString()=="W2" &&
             busy.value("alternative").toString()=="H:1:11" && headline().contains("W2") &&
             beforeBusy==lab::benchStateToJson(bridge.state()) && busyRev==bridge.schematicBenchRevision(),
             QStringLiteral("Rejected R2.B on W2; no changed graph, revision or voltage: %1").arg(headline()),busyShot);
    const bool reseat=selectHole("H:3:11");
    const QString seatShot=snap("contacto-03-reconexion.png");
    const bool onNew=reseat && midOK() && cueCount()==0 &&
            bridge.breadboardContact("H:3:11").value("owner").toString()=="R2.B";
    const bool undoContact=bridge.undo() && liftedOK();
    const bool redoContact=bridge.redo() && midOK() && cueCount()==0;
    const bool undoOpen=bridge.undo() && liftedOK() && bridge.undo() && midOK() && cueCount()==0 &&
            bridge.breadboardContact("H:1:11").value("owner").toString()=="R2.B";
    addCheck("board_contact_reseat_and_history",onNew && undoContact && redoContact && undoOpen,
             QStringLiteral("d12=%1 undo=%2 redo=%3 original b12=%4").arg(onNew).arg(undoContact).arg(redoContact).arg(undoOpen),seatShot);

    bridge.clearBreadboard();
    int checkedSockets=0;
    const auto revEmpty=bridge.schematicBenchRevision();
    for (const bool rail : {false,true}) {
        for (int col=0;col<(rail?8:20);++col) for (int row=0;row<63;++row) {
            const QString ep=QString(rail?"RAIL:%1:%2":"H:%1:%2").arg(col).arg(row);
            const auto info=bridge.breadboardContact(ep);
            const auto first=info.value("stripStart").toString();
            const auto last=info.value("stripEnd").toString();
            const auto net=lab::rawNetOfEndpoint(ep.toStdString());
            if (info.value("hole").toString()==ep && !info.value("occupied").toBool() &&
                first!=last && lab::rawNetOfEndpoint(first.toStdString())==net &&
                lab::rawNetOfEndpoint(last.toStdString())==net) ++checkedSockets;
        }
    }
    addCheck("board_contact_1764_and_strict_decode",checkedSockets==1764 &&
             revEmpty==bridge.schematicBenchRevision() && bridge.state().comps.empty() && bridge.state().wires.empty() &&
             bridge.breadboardContact("H:19:62").value("label").toString()=="II:j63" &&
             bridge.breadboardContact("H:0:01").isEmpty() && bridge.breadboardContact("RAIL:8:0").isEmpty() &&
             bridge.breadboardContact("H:0:63").isEmpty() && bridge.breadboardContact("H:20:0").isEmpty() &&
             bridge.breadboardContact("H:x:1").isEmpty() && bridge.breadboardContact("PSU_POS").isEmpty() &&
             bridge.breadboardContact("RAIL:7:20").value("stripEnd").toString()=="RAIL:7:20" &&
             bridge.breadboardContact("RAIL:7:21").value("stripStart").toString()=="RAIL:7:21" &&
             bridge.breadboardContact("RAIL:7:42").value("stripStart").toString()=="RAIL:7:42",
             QStringLiteral("%1/1764 physical addresses (API); no mutation").arg(checkedSockets));

    bridge.setActiveTool("R_1k");
    const bool made=selectHole("H:2:26") && selectHole("H:2:34") && bridge.state().comps.size()==1;
    bridge.setActiveTool("wire");
    const auto freeRevision=bridge.schematicBenchRevision();
    const bool occupiedFirst=selectHole("H:2:26") && bridge.pendingHoleA().isEmpty();
    const auto [startWire,wireOriginPreserved]=originClicks("H:1:26");
    const bool repeatWire=wireOriginPreserved && bridge.state().wires.empty() &&
            bridge.schematicBenchRevision()==freeRevision;
    const bool joined=bridge.breadboardContact("H:4:26").value("sameNode").toBool() &&
                      !bridge.breadboardContact("H:5:26").value("sameNode").toBool() &&
                      !bridge.breadboardContact("H:11:26").value("sameNode").toBool();
    const bool occupiedSecond=selectHole("H:2:34") && bridge.pendingHoleA()=="H:1:26" &&
                  bridge.state().wires.empty() && bridge.schematicBenchRevision()==freeRevision;
    const QString wireShot=snap("contacto-04-destino-ocupado.png");
    addCheck("board_contact_busy_keeps_origin",made && occupiedFirst && startWire && occupiedSecond &&
             joined && visibleCue() && headline().contains("R1.B"),
             QStringLiteral("placed=%1 blocked A=%2 blocked B=%3 target=%4").arg(made).arg(occupiedFirst).arg(occupiedSecond).arg(headline()),wireShot);
    const bool wired=selectHole("H:1:38") && bridge.state().wires.size()==1 &&
            bridge.state().wires.front().a=="H:1:26" && bridge.state().wires.front().b=="H:1:38";
    const bool firstPin=selectHole("H:3:26");
    const auto linked=bridge.breadboardContact("H:3:38");
    const bool viaBridge=firstPin && linked.value("sameNode").toBool() && !linked.value("sameStrip").toBool();
    bridge.setActiveTool("R_1k");
    const bool sameStrip=selectHole("H:3:27") && selectHole("H:4:27") &&
        bridge.state().comps.size()==2 && bridge.state().comps.back().a=="H:3:27" &&
        bridge.state().comps.back().b=="H:4:27" &&
        bridge.breadboardContact("H:4:27").value("shunted").toString()=="R2" &&
        headline().contains("mismo nodo");
    addCheck("board_contact_strip_vs_jumpers",wired && viaBridge && sameStrip,
             QStringLiteral("wire b27-b39=%1, shared node without shared clip=%2, legal d28-e28 retained=%3")
                .arg(wired).arg(viaBridge).arg(sameStrip));
    const bool back=bridge.undo() && bridge.canRedo() && bridge.state().comps.size()==1;
    const bool blockedRedo=selectHole("H:2:26") && bridge.pendingHoleA().isEmpty() && bridge.canRedo() &&
            bridge.redo() && bridge.state().comps.size()==2;
    bridge.setActiveTool("move");
    const auto beforeMove=bridge.schematicBenchRevision();
    const bool moveStarted=selectHole("H:2:26");
    const auto [choseMoveOrigin,moveOriginPreserved]=originClicks("H:2:26");
    const bool moveSelect=moveStarted && choseMoveOrigin;
    const bool repeatMove=moveOriginPreserved && bridge.schematicBenchRevision()==beforeMove;
    addCheck("board_contact_repeat_on_origin",repeatWire && repeatMove,
             QStringLiteral("Qt DblClick and repeated Press on A keep the origin, without history entry: wire=%1 move=%2")
                .arg(repeatWire).arg(repeatMove));
    const auto preferred=bridge.wireColor();
    const auto beforePalette=lab::benchStateToJson(bridge.state());
    const bool redoBeforePalette=bridge.canRedo(), undoBeforePalette=bridge.canUndo();
    bridge.setWirePaletteColor(4);
    const bool paletteBeforeB=bridge.wireColor()==4 && bridge.activeTool()=="move" &&
          bridge.pendingHoleA()=="H:2:26" && bridge.schematicBenchRevision()==beforeMove &&
          lab::benchStateToJson(bridge.state())==beforePalette &&
          bridge.canUndo()==undoBeforePalette && bridge.canRedo()==redoBeforePalette;
    bridge.setWirePaletteColor(5);
    bridge.setWirePaletteColor(-2);
    const bool invalidPaletteIgnored=bridge.wireColor()==4 &&
        bridge.activeTool()=="move" && bridge.pendingHoleA()=="H:2:26";
    bridge.setWirePaletteColor(preferred);
    const bool moveBusy=selectHole("H:1:38") && bridge.pendingHoleA()=="H:2:26" &&
                       bridge.schematicBenchRevision()==beforeMove;
    const bool moved=selectHole("H:2:36") && bridge.state().comps.size()==2 &&
                     bridge.state().comps.front().a=="H:2:26" && bridge.state().comps.front().b=="H:2:36";
    addCheck("board_contact_move_and_redo",back && blockedRedo && moveSelect && moveBusy && moved,
             QStringLiteral("undo=%1 redo after blocked contact=%2 own socket=%3 occupied lead=%4 moved=%5")
                  .arg(back).arg(blockedRedo).arg(moveSelect).arg(moveBusy).arg(moved));
    addCheck("board_contact_palette_preserves_move",paletteBeforeB && invalidPaletteIgnored && moved,
             "Palette setter keeps tool, pending socket, component identity, history and existing wires; invalid index ignored");

    // Second physical strip, built without a prewired template. The
    // catalogue arms the same tool keys. Use the bench API for the source
    // setting; all parts, both leads and the fault itself use actual picks.
    bridge.clearBreadboard();
    bridge.setActiveTool("R_1k");
    const bool pair=selectHole("H:14:18") && selectHole("H:14:26") &&
                    selectHole("H:12:26") && selectHole("H:12:34") &&
                    bridge.state().comps.size()==2 && !bridge.state().psu.on;
    bridge.setActiveTool("PSU_CH1_POS");
    const auto pairRev=bridge.schematicBenchRevision();
    const bool collision=selectHole("H:14:18") && bridge.activeTool()=="PSU_CH1_POS" &&
                         bridge.state().wires.empty() && bridge.schematicBenchRevision()==pairRev;
    const bool positive=selectHole("H:10:18") && bridge.activeTool()=="inspect" &&
            bridge.state().wires.size()==1 && bridge.state().wires[0].a=="PSU_CH1_POS" &&
            bridge.state().wires[0].b=="H:10:18";
    bridge.setActiveTool("PSU_CH1_POS");
    const auto once=lab::benchStateToJson(bridge.state());
    const auto onceRev=bridge.schematicBenchRevision();
    const bool duplicate=selectHole("H:10:19") && lab::benchStateToJson(bridge.state())==once &&
            bridge.schematicBenchRevision()==onceRev && bridge.activeTool()=="PSU_CH1_POS";
    bridge.setActiveTool("PSU_CH1_NEG");
    const bool warned=bridge.breadboardContact("H:11:18").value("bridgesCH1").toBool() &&
            !bridge.breadboardContact("H:15:18").value("bridgesCH1").toBool();
    const bool negative=selectHole("H:10:34") && bridge.activeTool()=="inspect" && warned &&
            bridge.state().wires.size()==2 && bridge.state().wires[1].a=="PSU_CH1_NEG" &&
            bridge.state().wires[1].b=="H:10:34" && !bridge.state().psu.on;
    const bool leadsHistory=bridge.undo() && lab::benchStateToJson(bridge.state())==once && bridge.redo() &&
            bridge.state().wires.size()==2;
    addCheck("board_contact_ch1_manual",pair && collision && positive && duplicate && negative && leadsHistory,
             QStringLiteral("manual=%1 busy=%2 plus=%3 no duplicate=%4 minus=%5 history=%6")
                 .arg(pair).arg(collision).arg(positive).arg(duplicate).arg(negative).arg(leadsHistory));
    bridge.setPsuParams(true,5.,.5);
    const auto unloaded=bridge.nodeMidVoltage();
    const bool solved=bridge.output().dc.ok && bridge.output().dc.converged &&
            std::abs(unloaded-2.5)<.001 && bridge.output().dc.currents.count("R2");
    bridge.setDmmEndpoints("H:11:26","H:11:34");
    const double measured=bridge.output().dmmMain.value;
    const bool loaded=bridge.output().dmmConnected && bridge.output().dmmMain.inputOhms==1.e7 &&
                      std::abs(measured-5./2.0001)<.001;
    // Independent names, order and A/B orientation. Even "0" here is just
    // the name chosen for the positive rail, not evidence of contact to CH1−.
    const auto manualDocument=[](const QString& kind,double value,bool reverseUpper) {
        const auto pin=[](const QString& id,const QString& side,const QString& net) {
            return QVariantMap{{"id",id},{"pin",side},{"net",net}};
        };
        return QVariantMap{
            {"source",QVariantMap{{"volts",5.},{"limitAmps",.5}}},
            {"elements",QVariantList{
                QVariantMap{{"id","Lower"},{"kind","R"},{"value",1000.}},
                QVariantMap{{"id","Upper"},{"kind",kind},{"value",value}}}},
            {"pins",QVariantList{
                pin("PSU_CH1_POS","terminal","0"), pin("PSU_CH1_NEG","terminal","return"),
                pin("Lower","a","return"), pin("Lower","b","mid"),
                pin("Upper","a",reverseUpper?"mid":"0"), pin("Upper","b",reverseUpper?"0":"mid")}}
        };
    };
    const auto diagram=manualDocument("R",1000.,true);
    const auto compare=[&]() {return bridge.compareBreadboardDrawing(diagram).value("code").toString();};
    const auto captureComparison=[&]() {
        return cue ? cue->property("comparisonCode").toString() : QString{};
    };
    const auto verified=lab::benchStateToJson(bridge.state());
    const auto verifiedRevision=bridge.schematicBenchRevision();
    const auto comparison=bridge.compareBreadboardDrawing(diagram);
    auto otherSetup=diagram;
    otherSetup["source"]=QVariantMap{{"volts",5.},{"limitAmps",.1}};
    const auto onlyLeads=bridge.compareBreadboardDrawing(otherSetup);
    const auto wrongValue=bridge.compareBreadboardDrawing(manualDocument("R",330.,false));
    auto malformed=diagram;
    auto truncated=diagram.value("pins").toList(); truncated.removeLast();
    malformed["pins"]=truncated;
    const bool noMutation= !bridge.compareBreadboardDrawing(malformed).value("ok").toBool() &&
            verified==lab::benchStateToJson(bridge.state()) && verifiedRevision==bridge.schematicBenchRevision();
    addCheck("board_contact_compare_contact_partition",comparison.value("ok").toBool() &&
             comparison.value("sourceMatches").toBool() && onlyLeads.value("ok").toBool() &&
             !onlyLeads.value("sourceMatches").toBool() && wrongValue.value("code").toString()=="nominal" &&
             noMutation, QStringLiteral("R orientation and labels ignored; different current limit explicit; %1")
             .arg(comparison.value("message").toString()));
    const QString matchedCue=captureComparison();
    bridge.setActiveTool("leg");
    const bool floating=selectHole("H:12:34") && !bridge.output().dc.currents.count("R2") &&
            bridge.output().dc.ok && bridge.output().dc.converged && bridge.output().dmmConnected &&
            cueCount()==1 && std::abs(bridge.output().dmmMain.value-5./1.0001)<.001;
    const auto measuredOpen=bridge.output().dmmMain.value;
    const auto openComparison=captureComparison();
    const bool actualLifted=compare()=="lifted";
    const auto floatingShot=snap("contacto-05-divisor-libre.png");
    const bool restored=bridge.undo() && cueCount()==0 && bridge.output().dmmConnected &&
            bridge.output().dc.currents.count("R2") && std::abs(bridge.output().dmmMain.value-measured)<1.e-6;
    addCheck("board_contact_ch1_loaded_divider",solved && loaded && floating && restored,
             QStringLiteral("DC %1 V; GDM 10 MΩ: closed %2 V; lifted %3 V; undo %4 V")
                .arg(unloaded,0,'g',8).arg(measured,0,'g',8).arg(measuredOpen,0,'g',8)
                .arg(bridge.output().dmmMain.value,0,'g',8),floatingShot);
    const auto matchedShot=snap("contacto-06-dibujo-y-placa.png");
    auto* drawingCue=findBoardItem("boardDrawingComparison");
    addCheck("board_contact_compare_live",actualLifted && matchedCue=="ok" && openComparison=="lifted" &&
             captureComparison()=="ok" && drawingCue && drawingCue->isVisible() && compare()=="ok",
             QStringLiteral("Unapplied drawing vs manual placement: %1 -> %2 -> %3")
             .arg(matchedCue,openComparison,captureComparison()),matchedShot);
    // Native mutations below test the comparison only, not additional picks.
    const bool misplaced=bridge.moveComponent("R2","H:12:28","H:12:34") &&
            compare()=="open" && bridge.undo() && compare()=="ok";
    const bool bypass=bridge.addWire("H:13:18","H:13:26",0) &&
            compare()=="shunted" && bridge.undo() && compare()=="ok";
    const bool noDestination=bridge.addWire("H:13:18","H:14:36",0) &&
            compare()=="dangling" && bridge.undo() && compare()=="ok";
    addCheck("board_contact_compare_open_short_dangling",misplaced && bypass && noDestination,
             QStringLiteral("Wrong row=%1, bypass=%2, loose jumper=%3; each undone separately")
                .arg(misplaced).arg(bypass).arg(noDestination));
    bridge.clearBreadboard();
    const bool polar=bridge.addComponent("CP","H:2:0","H:2:6",1.e-6) &&
         bridge.addComponent("R","H:3:6","H:3:12",1000.) &&
         bridge.addWire("PSU_POS","H:0:0",0) && bridge.addWire("PSU_NEG","H:0:12",1);
    const auto polarized=manualDocument("CP",1.e-6,false);
    const auto reversed=manualDocument("CP",1.e-6,true);
    addCheck("board_contact_compare_polarity",polar && bridge.compareBreadboardDrawing(polarized).value("ok").toBool() &&
             !bridge.compareBreadboardDrawing(reversed).value("ok").toBool() &&
             bridge.moveComponent("CP1","H:2:6","H:2:0") &&
             !bridge.compareBreadboardDrawing(polarized).value("ok").toBool() &&
             bridge.undo() && bridge.compareBreadboardDrawing(polarized).value("ok").toBool(),
             "Changing the polarity of CP is not equivalent; PSU_POS and PSU_NEG aliases accepted");
    bridge.clearBreadboard();
    const bool disc=bridge.addComponent("C","H:2:6","H:2:0",1.e-6) &&
         bridge.addComponent("R","H:3:6","H:3:12",1000.) &&
         bridge.addWire("PSU_POS","H:0:0",0) && bridge.addWire("PSU_NEG","H:0:12",1);
    const bool bothWays=disc && bridge.compareBreadboardDrawing(manualDocument("C",1.e-6,false)).value("ok").toBool()
        && bridge.compareBreadboardDrawing(manualDocument("C",1.e-6,true)).value("ok").toBool();
    addCheck("board_contact_compare_nonpolar",bothWays,"Unpolarised C can exchange A and B independently of R");
    bridge.clearBreadboard();
    const auto preview=bridge.previewSchematicBuild(diagram);
    const auto beforeCompare=bridge.schematicBenchRevision();
    const bool keptTicket=preview.value("ok").toBool() && compare()=="parts" &&
        bridge.schematicBenchRevision()==beforeCompare && bridge.state().comps.empty() &&
        bridge.applySchematicBuild(diagram,preview.value("previewToken").toString()).value("ok").toBool()
        && compare()=="ok";
    addCheck("board_contact_compare_retains_preview",keptTicket,
             "Comparing cannot invalidate the unapplied preview or consume its ticket");

    // Enter a real independent drawing and compare an independently picked
    // 1N4733A mounted in reverse bias: K to CH1+, A to the resistor.
    bridge.clearBreadboard();
    const auto zenerDocument=manualDocument("ZENER",5.1,true);
    const auto refusedPlan=bridge.previewSchematicBuild(zenerDocument);
    const bool noAutoZener=!refusedPlan.value("ok").toBool() &&
        refusedPlan.value("previewToken").toString().isEmpty() &&
        bridge.state().comps.empty() && bridge.state().wires.empty();
    auto* editor=win->findChild<QObject*>("schematicEditor");
    const auto editorUp=[&]() {return editor && editor->property("opened").toBool();};
    const bool panelReady=(win->property("schematicPanelOpen").toBool() || clickItem("btnSchematicPanel")) &&
        clickItem("btnSchematicEdit");
    waitRenderedFrames(win,3);
    const auto placeMark=[&](qreal u,qreal v) {
        auto* sheet=findBoardItem("edBoard");
        if (!sheet || !sheet->isVisible()) return false;
        const auto pt=sheet->mapToScene(QPointF(sheet->width()*u,sheet->height()*v));
        if (!QRectF(0,0,win->width(),win->height()).contains(pt)) return false;
        const auto before=editor->property("pieceCount").toInt();
        sendQtMouseClick(win,pt);
        return editor->property("pieceCount").toInt()==before+1;
    };
    const bool freshSketch=panelReady && editorUp() &&
        (!editor->property("pieceCount").toInt() || clickItem("edNew")) &&
        editor->property("pieceCount").toInt()==0;
    const bool drawingReady=freshSketch && clickItem("edPlaceCH1") && placeMark(.13,.56) &&
        clickItem("edPlaceR") && clickItem("edTurn") && placeMark(.87,.56) && clickItem("edLibrary");
    waitRenderedFrames(win,3);
    auto* search=findBoardItem("edLibrarySearch");
    bool selectedZener=false;
    if (drawingReady && search && clickItem("edLibrarySearch") && search->hasFocus()) {
        for (const QChar ch : QStringLiteral("zener")) {
            QKeyEvent down(QEvent::KeyPress,ch.toUpper().unicode(),Qt::NoModifier,QString(ch));
            QKeyEvent up(QEvent::KeyRelease,ch.toUpper().unicode(),Qt::NoModifier,QString(ch));
            QCoreApplication::sendEvent(search,&down); QCoreApplication::sendEvent(search,&up);
        }
        waitRenderedFrames(win,2);
        selectedZener=search->property("text").toString()=="zener" && clickItem("edChoose_ZENER");
    }
    waitRenderedFrames(win,3);
    const bool drawnZener=selectedZener && placeMark(.50,.22) &&
        clickItem("edPin_CH1_a") && clickItem("edPin_D1_b") &&
        clickItem("edPin_D1_a") && clickItem("edPin_R1_b") &&
        clickItem("edPin_R1_a") && clickItem("edPin_CH1_b") &&
        editor->property("pieceCount").toInt()==3 && editor->property("wireCount").toInt()==3;
    if (editorUp()) clickItem("edCancel"); // Keep the draft; do not apply a mount.
    waitRenderedFrames(win,3);
    if (win->property("schematicPanelOpen").toBool()) clickItem("btnSchematicPanel");
    waitRenderedFrames(win,3);
    const auto zenerWaiting=captureComparison();
    bridge.setActiveTool("ZENER_5V1");
    const bool zenerPart=selectHole("H:14:26") && selectHole("H:14:18") &&
         bridge.state().comps.size()==1 && bridge.state().comps.front().subtype=="1N4733A";
    bridge.setActiveTool("R_1k");
    const bool loadPart=selectHole("H:12:26") && selectHole("H:12:34") && bridge.state().comps.size()==2;
    bridge.setActiveTool("PSU_CH1_POS");
    const bool zenerPlus=selectHole("H:10:18");
    bridge.setActiveTool("PSU_CH1_NEG");
    const bool zenerMinus=selectHole("H:10:34");
    const auto zenerCode=[&](const QVariantMap& doc) {
        return bridge.compareBreadboardDrawing(doc).value("code").toString();
    };
    const QString correctZener=zenerCode(zenerDocument);
    const QString sameZener=captureComparison();
    const auto zenerShot=snap("contacto-07-zener-manual.png");
    addCheck("board_contact_compare_zener_manual",noAutoZener && drawnZener && !editorUp() &&
             zenerWaiting=="parts" && zenerPart && loadPart && zenerPlus && zenerMinus &&
             correctZener=="ok" && sameZener=="ok" && !bridge.state().psu.on,
             QStringLiteral("1N4733A: drawing %1, physical picks %2/%3/%4/%5, cue %6 -> %7, comparison %8, no auto mount %9")
                 .arg(drawnZener).arg(zenerPart).arg(loadPart).arg(zenerPlus).arg(zenerMinus)
                 .arg(zenerWaiting,sameZener,correctZener).arg(noAutoZener),zenerShot);
    const auto diode=bridge.state().comps.empty() ? lab::BenchComp{} : bridge.state().comps.front();
    const auto changeZener=[&](double v,const QString& model) {
        return bridge.upsertComponent(QString::fromStdString(diode.id),"ZENER","H:14:26","H:14:18",
                                      5.1,5.,10.,.5,"1N4733A",{},{},{},1.,.2,v,model);
    };
    const bool reversedZener=zenerCode(manualDocument("ZENER",5.1,false))=="different";
    const bool forwardNotBreakdown=zenerCode(manualDocument("ZENER",.7,true))=="zener_value";
    const bool wrongBreakdown=zenerPart && changeZener(.7,"1N4733A") && zenerCode(zenerDocument)=="zener_value" &&
        captureComparison()=="zener_value" && bridge.undo() && zenerCode(zenerDocument)=="ok";
    const bool wrongModel=zenerPart && changeZener(5.1,"1N4742A") && zenerCode(zenerDocument)=="zener_model" &&
        captureComparison()=="zener_model" && bridge.undo() && zenerCode(zenerDocument)=="ok";
    addCheck("board_contact_compare_zener_negatives",reversedZener && forwardNotBreakdown && wrongBreakdown && wrongModel,
             QStringLiteral("K/A fixed=%1; forward 0.7 V rejected in drawing=%2; VZ (param2) rejected=%3; other model=%4")
                 .arg(reversedZener).arg(forwardNotBreakdown).arg(wrongBreakdown).arg(wrongModel));

    // Traverse the actual closed ComboBox with Qt arrow key events while
    // a manual wire still has only one picked end. No palette action may
    // change the circuit or consume the pending contact.
    const auto paletteAtStart=bridge.wireColor();
    bridge.clearBreadboard();
    bridge.setActiveTool("wire");
    const QString paletteStart="H:1:26", paletteEnd="H:1:38";
    const bool paletteStartPicked=selectHole(paletteStart) && bridge.pendingHoleA()==paletteStart;
    auto* palette=findBoardItem("boardWirePalette");
    const auto paletteBench=lab::benchStateToJson(bridge.state());
    const auto paletteRev=bridge.schematicBenchRevision();
    const bool paletteUndo=bridge.canUndo(), paletteRedo=bridge.canRedo();
    const QStringList names{"Automático","Rojo","Negro","Amarillo","Verde","Azul"};
    const auto intactPending=[&]() {
        return bridge.activeTool()=="wire" && bridge.pendingHoleA()==paletteStart &&
            bridge.schematicBenchRevision()==paletteRev && lab::benchStateToJson(bridge.state())==paletteBench &&
            bridge.canUndo()==paletteUndo && bridge.canRedo()==paletteRedo;
    };
    const auto nameAt=[&](int i) {
        if (!palette || i<0 || i>=names.size()) return false;
        return palette->property("currentIndex").toInt()==i && bridge.wireColor()==i-1 &&
            palette->property("currentText").toString().compare(names[i],Qt::CaseInsensitive)==0 &&
            intactPending();
    };
    const auto arrow=[&](int key,int to) {
        QKeyEvent press(QEvent::KeyPress,key,Qt::NoModifier),release(QEvent::KeyRelease,key,Qt::NoModifier);
        QCoreApplication::sendEvent(palette,&press);
        QCoreApplication::sendEvent(palette,&release);
        waitRenderedFrames(win,2);
        return palette->hasFocus() && nameAt(to);
    };
    auto* accessible=palette ? QAccessible::queryAccessibleInterface(palette) : nullptr;
    bool paletteNames=paletteStartPicked && palette && palette->isVisible() && palette->isEnabled() &&
        palette->activeFocusOnTab() && accessible && accessible->isValid() &&
        accessible->role()==QAccessible::ComboBox && !accessible->text(QAccessible::Name).trimmed().isEmpty() &&
        nameAt(paletteAtStart+1);
    int paletteCount=0;
    if (paletteNames) {
        palette->forceActiveFocus(Qt::TabFocusReason);
        paletteNames=palette->hasFocus();
        for (int i=paletteAtStart+1;paletteNames && i>0;--i) paletteNames=arrow(Qt::Key_Up,i-1);
        if (paletteNames && nameAt(0)) ++paletteCount;
        for (int i=1;paletteNames && i<names.size();++i) {
            paletteNames=arrow(Qt::Key_Down,i);
            if (paletteNames) ++paletteCount;
        }
    }
    const bool blueWire=paletteNames && paletteCount==6 && selectHole(paletteEnd) &&
        bridge.state().wires.size()==1 && bridge.state().wires.front().a==paletteStart.toStdString() &&
        bridge.state().wires.front().b==paletteEnd.toStdString() &&
        bridge.state().wires.front().color==4 && bridge.pendingHoleA().isEmpty();
    bool blueJacket=false;
    for (const auto& mesh : bridge.dynamicMeshes()) {
        const auto part=mesh.toMap();
        if (part.value("kind").toString()=="cable" && part.value("traceKey").toString()=="wire:W1" &&
            part.value("color").toString().compare("#1E58C8",Qt::CaseInsensitive)==0) blueJacket=true;
    }
    const auto blueShot=snap("paleta-01-puente-azul.png");
    const bool blueBelow=readout && readout->isVisible() &&
        readout->mapToScene(QPointF{}).y()>projectHole(win,bridge,paletteEnd).y()+8.;
    addCheck("board_contact_palette_keyboard_wire",blueWire && blueJacket && blueBelow,
             QStringLiteral("%1/6 named preferences during a wire gesture; actual blue sleeve %2; readout below %3; no interim mutation")
                 .arg(paletteCount).arg(blueJacket).arg(blueBelow),blueShot);

    // Draw and reroute a separate red jumper so the visual control from the
    // preceding round remains comparable. No contact exists at its guide.
    bridge.clearBreadboard();
    bridge.setWirePaletteColor(0);
    bridge.setActiveTool("wire");
    const QString wireEntry="H:1:26", wireExit="H:1:38", guide1="H:4:34", guide2="H:3:30";
    const bool freeWire=selectHole(wireEntry) && selectHole(wireExit) && bridge.state().wires.size()==1;
    const auto straightJson=lab::benchStateToJson(bridge.state());
    const auto straightNetlist=lab::exportBenchSpiceNetlist(bridge.state());
    const auto straightRevision=bridge.schematicBenchRevision();
    const auto bentTo=[&](const QString& at) {
        if (bridge.state().wires.size()!=1) return false;
        const auto& w=bridge.state().wires.front();
        return w.a==wireEntry.toStdString() && w.b==wireExit.toStdString() &&
               w.bendGuide==at.toStdString() && lab::exportBenchSpiceNetlist(bridge.state())==straightNetlist;
    };
    const auto jacketVertex=[&](const QString& at) {
        for (const auto& mesh : bridge.dynamicMeshes()) {
            const auto props=mesh.toMap();
            if (props.value("boardBend").toString()==at &&
                props.value("traceKey").toString()=="wire:W1")
                return props.value("boardBendPoint").value<QVector3D>();
        }
        return QVector3D{};
    };
    const auto bendButton=QStringLiteral("boardWireBend");
    const bool bendArmed=freeWire && clickItem(bendButton) && bridge.activeTool()=="wire_bend" &&
        selectHole(wireEntry) && bridge.pendingHoleA()==wireEntry;
    const bool terminalFixed=bendArmed && selectHole(wireExit) && bridge.pendingHoleA()==wireEntry &&
        lab::benchStateToJson(bridge.state())==straightJson && headline().contains("Extremo fijo");
    const bool firstGuide=terminalFixed && selectHole(guide1) && bridge.pendingHoleA().isEmpty() &&
        bentTo(guide1) && !bridge.breadboardContact(guide1).value("occupied").toBool() &&
        bridge.schematicBenchRevision()==straightRevision && headline().contains("Paso visual");
    const auto firstVertex=jacketVertex(guide1);
    const bool movedGuide=firstGuide && selectHole(wireEntry) && selectHole(guide2) && bentTo(guide2) &&
        bridge.pendingHoleA().isEmpty() && bridge.schematicBenchRevision()==straightRevision;
    const auto secondVertex=jacketVertex(guide2);
    const auto bendShot=snap("contacto-08-curva-cable.png");
    const QPointF projectedGuide=projectHole(win,bridge,guide2);
    const bool calloutBelow=readout && readout->isVisible() &&
        readout->mapToScene(QPointF{}).y() > projectedGuide.y()+8.;
    addCheck("board_contact_wire_visual_bend",freeWire && bendArmed && terminalFixed && firstGuide && movedGuide &&
             !firstVertex.isNull() && !secondVertex.isNull() && (firstVertex-secondVertex).length()>.004f && calloutBelow,
             QStringLiteral("Qt picks: wire %1, tool %2, ends fixed %3, first guide %4, move %5, callout below %6, unchanged solver")
                 .arg(freeWire).arg(bendArmed).arg(terminalFixed).arg(firstGuide).arg(movedGuide).arg(calloutBelow),bendShot);
    const bool bendsUndo=movedGuide && selectHole(wireEntry) && bridge.pendingHoleA()==wireEntry &&
        bridge.undo() && bridge.pendingHoleA().isEmpty() && bentTo(guide1) &&
        bridge.undo() && bentTo({}) && jacketVertex(guide1).isNull() &&
        bridge.redo() && bentTo(guide1) && bridge.redo() && bentTo(guide2);
    const bool restoreArc=bendsUndo && selectHole(wireEntry) && selectHole(guide2) && bentTo({}) &&
        jacketVertex(guide2).isNull() && bridge.undo() && bentTo(guide2);
    const auto geometryJson=lab::benchStateToJson(bridge.state());
    const bool cancelledBend=bridge.activeTool()=="wire_bend" && selectHole(wireEntry) &&
       bridge.pendingHoleA()==wireEntry && clickItem(bendButton) && bridge.activeTool()=="inspect" &&
       bridge.pendingHoleA().isEmpty() && lab::benchStateToJson(bridge.state())==geometryJson;
    bridge.setActiveTool("wire");
    const bool guideNonConductive=selectHole(guide2) && bridge.pendingHoleA()==guide2 &&
        !bridge.breadboardContact(wireEntry).value("sameNode").toBool() &&
        !bridge.breadboardContact(wireExit).value("sameNode").toBool() &&
        !bridge.breadboardContact(guide2).value("occupied").toBool();
    bridge.setActiveTool("inspect");
    addCheck("board_contact_wire_bend_undo",bendsUndo && restoreArc && cancelledBend && guideNonConductive && bentTo(guide2),
             QStringLiteral("undo/redo=%1; restore default=%2; cancel=%3; guide is unseated isolated copper=%4")
                 .arg(bendsUndo).arg(restoreArc).arg(cancelledBend).arg(guideNonConductive));
    const auto legacy=lab::parseBenchStateJson(straightJson);
    const bool readLegacy=legacy && legacy->wires.size()==1 && legacy->wires.front().bendGuide.empty() &&
        straightJson.find("bend_guide")==std::string::npos;
    const auto path=QDir(uiTestDir).filePath("contacto-curva-cable.proyecto.json");
    const auto fixture=QUrl::fromLocalFile(path).toString(QUrl::FullyEncoded);
    const bool wroteGuide=bentTo(guide2) && bridge.saveJson(fixture);
    QFile written(path);
    QByteArray bytes;
    if (wroteGuide && written.open(QIODevice::ReadOnly)) bytes=written.readAll();
    written.close();
    auto malformedGuide=bytes;
    malformedGuide.replace(guide2.toUtf8(),"H:99:30");
    const bool rejectsBadGuide=!bytes.isEmpty() && malformedGuide!=bytes &&
        !lab::parseBenchStateJson(malformedGuide.toStdString());
    bridge.clearBreadboard();
    const bool reread=wroteGuide && bridge.state().wires.empty() && bridge.loadJson(fixture) &&
        bentTo(guide2) && (jacketVertex(guide2)-secondVertex).length()<1.e-6f;
    addCheck("board_contact_wire_bend_persistence",readLegacy && rejectsBadGuide && reread,
             QStringLiteral("legacy JSON without visual field=%1, invalid guide rejected=%2, reopened geometry=%3")
                 .arg(readLegacy).arg(rejectsBadGuide).arg(reread));

    // The saved W1 goes from b27 to b39 over d31. Connect the resistor's
    // actual A on the first clip; the resistor body and the overpass do not
    // put its B, or the hole under the cable, in the same conductor class.
    const QString traceButton="boardTraceNet", traceOrigin="H:4:26", resistorA="H:2:26", resistorB="H:2:34";
    bridge.setActiveTool("R_1k");
    const bool traceFixture=reread && selectHole(resistorA) && selectHole(resistorB) &&
        bridge.state().comps.size()==1 && bridge.state().comps.front().id=="R1";
    const auto selectedTrace=[&]() {return bridge.breadboardNetAt(bridge.tracedHole());};
    const auto enabledTrace=[&]() {return clickItem(traceButton) && bridge.activeTool()=="trace_net";};
    const auto traced=[&](const QString& name) {
        return selectHole(name) && bridge.tracedHole()==name &&
            selectedTrace().value("origin").toString()==name;
    };
    const auto traceBench=lab::benchStateToJson(bridge.state());
    const auto traceRevision=bridge.schematicBenchRevision();
    const auto traceUndo=bridge.canUndo(), traceRedo=bridge.canRedo();
    const auto traceIntact=[&]() {
        return lab::benchStateToJson(bridge.state())==traceBench &&
               bridge.schematicBenchRevision()==traceRevision &&
               bridge.canUndo()==traceUndo && bridge.canRedo()==traceRedo;
    };
    const bool tracedCopper=traceFixture && enabledTrace() && traced(traceOrigin);
    const auto connectedTrace=selectedTrace();
    const auto selectionBeforeEmpty=bridge.selectedCompId();
    const auto inspectBeforeEmpty=win->property("activeView");
    const bool noGuessOnEmpty=tracedCopper &&
        bridge.schematicPinAtTracedContact().value("id").toString().isEmpty() &&
        !bridge.selectTracedSchematicPin(traceRevision,traceOrigin).isEmpty() &&
        !bridge.selectTracedSchematicPin(traceRevision,resistorA).isEmpty() &&
        bridge.selectedCompId()==selectionBeforeEmpty && win->property("activeView")==inspectBeforeEmpty &&
        bridge.tracedHole()==traceOrigin && traceIntact();
    addCheck("board_contact_trace_refuses_adjacent_hole",noGuessOnEmpty,
             "Same copper strip as R1.A, but clicked e27 is empty; origin mismatch also refused.");
    bridge.clearBoardHover();
    const auto traceShot=snap("red-01-tiras-unidas.png");
    auto* tracePanel=findBoardItem("boardTraceSummary");
    auto* traceAccess=tracePanel ? QAccessible::queryAccessibleInterface(tracePanel) : nullptr;
    const bool namedTrace=tracePanel && tracePanel->isVisible() && traceAccess && traceAccess->isValid() &&
        traceAccess->text(QAccessible::Name).contains("R1.A") &&
        traceAccess->text(QAccessible::Name).contains("2 grupos");
    addCheck("board_contact_trace_wire_nets",tracedCopper && traceIntact() &&
             connectedTrace.value("clipCount").toInt()==2 && connectedTrace.value("socketCount").toInt()==10 &&
             connectedTrace.value("bridges").toStringList()==QStringList{"W1"} &&
             connectedTrace.value("terminals").toStringList()==QStringList{"R1.A · c27"} &&
             cue && cue->property("tracedClips").toInt()==2 && namedTrace,
             QStringLiteral("The W1 bridge joins two five-socket clips and seats R1.A, not R1.B; named readout=%1")
                 .arg(namedTrace),traceShot);
    const bool emptyGuide=traced(guide2) && selectedTrace().value("clipCount").toInt()==1 &&
        selectedTrace().value("bridgeCount").toInt()==0 && selectedTrace().value("terminalCount").toInt()==0 &&
        cue && cue->property("traceTitle").toString().contains("sin conexión");
    const auto guideTraceShot=snap("red-02-guia-sin-contacto.png");
    const bool farResistor=traced("H:4:34") &&
        selectedTrace().value("bridgeCount").toInt()==0 &&
        selectedTrace().value("terminals").toStringList()==QStringList{"R1.B · c35"};
    auto* stopTrace=findBoardItem(traceButton);
    bool traceEsc=false;
    if (stopTrace && stopTrace->isVisible()) {
        stopTrace->forceActiveFocus(Qt::TabFocusReason);
        QKeyEvent down(QEvent::KeyPress,Qt::Key_Escape,Qt::NoModifier);
        QKeyEvent up(QEvent::KeyRelease,Qt::Key_Escape,Qt::NoModifier);
        QCoreApplication::sendEvent(stopTrace,&down); QCoreApplication::sendEvent(stopTrace,&up);
        waitRenderedFrames(win,2);
        traceEsc=bridge.activeTool()=="inspect" && bridge.tracedHole().isEmpty() &&
            tracePanel && !tracePanel->isVisible() && traceIntact();
    }
    const bool leftApart=bridge.disconnectComponentPin("R1",false) && enabledTrace() && traced(traceOrigin) &&
        selectedTrace().value("terminalCount").toInt()==0 &&
        selectedTrace().value("openPins").toStringList()==QStringList{"R1.A · c27"} &&
        bridge.undo() && bridge.tracedHole().isEmpty() && lab::benchStateToJson(bridge.state())==traceBench;
    addCheck("board_contact_trace_nonconductor",emptyGuide && farResistor && traceEsc && leftApart,
             QStringLiteral("Air pass %1, series resistor %2, Escape without history %3, open lead listed separately %4")
                 .arg(emptyGuide).arg(farResistor).arg(traceEsc).arg(leftApart),guideTraceShot);

    // Two neighbouring groups of the same rail are separate copper. A
    // deliberately placed virtual jumper is what makes them one group.
    bridge.clearBreadboard();
    const QString railA="RAIL:0:18", railB="RAIL:0:24";
    const auto clipStarts=[&]() {
        QStringList out;
        for (const auto& clip : selectedTrace().value("clips").toList())
            out.append(clip.toMap().value("from").toString());
        return out;
    };
    const bool splitRails=enabledTrace() && traced(railA) &&
        clipStarts()==QStringList{"RAIL:0:0"} && selectedTrace().value("socketCount").toInt()==21 &&
        traced(railB) && clipStarts()==QStringList{"RAIL:0:21"} && selectedTrace().value("socketCount").toInt()==21;
    bridge.setActiveTool("wire");
    const bool railJumper=selectHole(railA) && bridge.pendingHoleA()==railA && selectHole(railB) &&
        bridge.state().wires.size()==1 && bridge.state().wires.front().a==railA.toStdString() &&
        bridge.state().wires.front().b==railB.toStdString();
    const bool linkedRails=railJumper && enabledTrace() && traced(railA) &&
        clipStarts()==(QStringList{"RAIL:0:0","RAIL:0:21"}) &&
        selectedTrace().value("socketCount").toInt()==42 &&
        cue && cue->property("traceTitle").toString().contains("Puentes sin patillas");
    const auto railsShot=snap("red-03-riel-separado-y-puente.png");
    addCheck("board_contact_trace_split_rail",splitRails && linkedRails && bridge.undo() &&
             bridge.tracedHole().isEmpty() && bridge.state().wires.empty(),
             QStringLiteral("Qt rail picks: 21 isolated then 42 across existing jumper, no circuit terminals; split %1 linked %2")
                 .arg(splitRails).arg(linkedRails),railsShot);
    bridge.setWirePaletteColor(paletteAtStart);

    // Virtual 5 V, series current-limiting R and discrete LED, created by
    // real picks on an empty bench. Scope: modeled light and circuit state,
    // not a physical measurement or a rating for real equipment.
    bridge.clearBreadboard();
    bridge.setPsuParams(false,5.,.1);
    setViewAndWait(win,"Protoboard");
    const QString ledA="H:12:26", ledB="H:12:34";
    bridge.setActiveTool("R_1k");
    const bool seriesR=selectHole("H:14:18") && selectHole("H:14:26") &&
        bridge.state().comps.size()==1;
    bridge.setActiveTool("LED");
    waitRenderedFrames(win,3);
    const bool diodePlaced=selectHole(ledA) && selectHole(ledB) && bridge.state().comps.size()==2 &&
        bridge.state().comps.front().kind=="R" && bridge.state().comps.back().kind=="LED" &&
        bridge.state().comps.back().a==ledA.toStdString() && bridge.state().comps.back().b==ledB.toStdString() &&
        !bridge.state().comps.back().id.empty() && bridge.state().comps.back().id!=bridge.state().comps.front().id;
    // Placement assigns a unique ID across the board (e.g. LED2 after
    // R1). Use the real placed instance, never require a fixture-only name.
    const auto ledId=diodePlaced ? bridge.state().comps.back().id : std::string{};
    const auto ledRef=QString::fromStdString(ledId);
    bridge.setActiveTool("PSU_CH1_POS");
    const bool ledPlus=selectHole("H:10:18");
    bridge.setActiveTool("PSU_CH1_NEG");
    const bool ledMinus=selectHole("H:10:34");
    const auto inventoryLed=[&](bool reverse,bool failed) {
        const auto inventory=bridge.mountedInventory();
        if (!diodePlaced || inventory.value("componentCount").toInt()!=2 ||
            inventory.value("wireCount").toInt()!=2 || inventory.value("connectedSources").toInt()!=1)
            return false;
        int seen=0;
        for (const auto& entry:inventory.value("groups").toList()) {
            const auto group=entry.toMap();
            if (group.value("kind").toString()!="LED") continue;
            const auto rows=group.value("instances").toList();
            if (group.value("quantity").toInt()!=1 || rows.size()!=1) return false;
            const auto part=rows.front().toMap();
            if (part.value("id").toString()!=ledRef ||
                part.value("rawA").toString()!=(reverse ? ledB : ledA) ||
                part.value("rawB").toString()!=(reverse ? ledA : ledB) ||
                part.value("roleA").toString()!=QStringLiteral("Ánodo") ||
                part.value("roleB").toString()!=QStringLiteral("Cátodo") ||
                part.value("stateA").toString()!="asignada" || part.value("stateB").toString()!="asignada" ||
                part.value("failure").toString()!=(failed ? QStringLiteral("led_burned") : QString{}))
                return false;
            ++seen;
        }
        return seen==1;
    };
    const auto diag=[&]() {
        for (const auto& item : bridge.output().compDiags)
            if (item.id==ledId) return item;
        return lab::CompDiag{};
    };
    const auto emissive=[&]() -> double {
        for (const auto& raw : bridge.dynamicMeshes()) {
            const auto part=raw.toMap();
            if (part.value("benchPartId").toString()==ledRef && part.value("glass").toBool() &&
                part.value("lamp").toBool())
                return part.value("er").toDouble()+part.value("eg").toDouble()+part.value("eb").toDouble();
        }
        return -1.;
    };
    const auto ledFaults=[&]() {return cue ? cue->property("ledFaultCount").toInt() : -1;};
    const auto boardPowerClick=[&](bool on) {
        if (bridge.psuOn()==on) return false;
        setViewAndWait(win,"GPE-2323");
        const bool toggled=hit("GPE_BTN_OUTPUT") && bridge.psuOn()==on;
        setViewAndWait(win,"Protoboard");
        return toggled;
    };
    const bool unlit=diodePlaced && !bridge.psuOn() && diag().id==ledId &&
        diag().ledLight<1.e-8 && emissive()==0. && ledFaults()==0;
    const bool powerOn=boardPowerClick(true);
    bridge.clearBoardHover();
    const double initialAmps=diag().currentA;
    const double initialLight=diag().ledLight;
    const auto& currents=bridge.output().dc.currents;
    const bool sameCurrent=currents.count("R1") &&
        std::abs(currents.at("R1")-initialAmps)<1.e-7 && initialAmps>.001 && initialAmps<.006;
    const bool lit=powerOn && bridge.output().dc.ok && bridge.output().dc.converged &&
        initialLight>0.1 && emissive()>0.1 && sameCurrent && ledFaults()==0;
    const bool inventoryLit=lit && inventoryLed(false,false);
    const auto onShot=snap("led-01-encendido.png");
    const bool turnedOff=boardPowerClick(false) && diag().ledLight<1.e-8 &&
           emissive()==0. && ledFaults()==0;
    addCheck("board_contact_led_free_series",seriesR && diodePlaced && ledPlus && ledMinus && unlit && lit && turnedOff,
             QStringLiteral("Virtual series LED: placement %1/%2, CH1 leads %3/%4, power cycle %5/%6/%7, I=%8 mA, emitted=%9")
                 .arg(seriesR).arg(diodePlaced).arg(ledPlus).arg(ledMinus).arg(unlit).arg(lit).arg(turnedOff)
                 .arg(initialAmps*1000.,0,'g',7).arg(initialLight,0,'g',7)+" · "+ledRef,onShot);
    // Deliberate native inversion while output is OFF. The separate Qt
    // mounting and output actions above were physical picks.
    const bool inverted=turnedOff && bridge.moveComponent(ledRef,ledB,ledA) && boardPowerClick(true) &&
        bridge.output().dc.ok && bridge.output().dc.converged && diag().id==ledId &&
        std::abs(diag().currentA)<1.e-5 && diag().ledLight==0. && emissive()==0. && ledFaults()==0;
    const bool inventoryInverted=inverted && inventoryLed(true,false);
    const auto negativeShot=snap("led-02-invertido.png");
    const bool restoredDirection=boardPowerClick(false) && bridge.moveComponent(ledRef,ledA,ledB);
    addCheck("board_contact_led_reverse_dark",inverted && restoredDirection,
             "Inverse connection at the existing native move API is dark and is not a fault; source operated by Qt",negativeShot);

    // Keep voltage and series resistance unchanged. Lower only the model
    // rating in this synthetic fixture, so engine's existing fault path
    // is exercised without implying a safe/unsafe real-world threshold.
    const auto led=diodePlaced ? bridge.state().comps.back() : lab::BenchComp{};
    const bool benchRating=restoredDirection && bridge.upsertComponent(ledRef,"LED",ledA,ledB,
        led.nominal,led.tolPct,led.esr,led.potPos,QString::fromStdString(led.tag),
        {},{},{},led.ratedPowerW,std::max(.001,initialAmps*.5),led.param2,QString::fromStdString(led.subtype));
    const auto failedLed=[&]() {
        for (const auto& c : bridge.state().comps)
            if (c.id==ledId && c.failure=="led_burned")
                return diag().openBranch && !bridge.output().dc.currents.count(ledId) &&
                       diag().ledLight==0. && emissive()==0.;
        return false;
    };
    const auto badge=[&]() { return findBoardItem("boardLedFaultBadge_"+ledRef); };
    const bool failureLive=benchRating && boardPowerClick(true) && failedLed();
    const bool inventoryFailed=failureLive && inventoryLed(false,true);
    bridge.clearBoardHover();
    const auto faultShot=snap("led-03-averia-virtual.png");
    auto* advice=findBoardItem("practiceAdvice");
    auto* summaryA11y=advice ? QAccessible::queryAccessibleInterface(advice) : nullptr;
    const bool fullSummary=advice && advice->isVisible() && summaryA11y && summaryA11y->isValid() &&
        summaryA11y->role()==QAccessible::StaticText && summaryA11y->text(QAccessible::Name).contains(ledRef) &&
        summaryA11y->text(QAccessible::Name).contains("abierto");
    const bool siteWarning=badge() && badge()->isVisible() && ledFaults()==1 &&
        !badge()->property("announcedHere").toBool() && fullSummary;
    const bool newPanel=clickItem("btnSchematicPanel") && win->property("schematicPanelOpen").toBool();
    waitRenderedFrames(win,3);
    auto* marker=badge();
    auto* localized=marker ? QAccessible::queryAccessibleInterface(marker) : nullptr;
    const bool fallback=siteWarning && newPanel && marker && marker->isVisible() && !advice->isVisible() &&
        marker->property("announcedHere").toBool() && localized && localized->isValid() &&
        localized->text(QAccessible::Name).contains(ledRef) &&
        localized->text(QAccessible::Name).contains("Avería simulada");
    if (win->property("schematicPanelOpen").toBool()) clickItem("btnSchematicPanel");
    addCheck("board_contact_led_fault_anchor",failureLive && siteWarning && fallback,
             QStringLiteral("Engine open LED=%1; one actual lens badge with summary=%2; accessible fallback=%3")
                 .arg(failureLive).arg(siteWarning).arg(fallback),faultShot);
    const bool offFault=boardPowerClick(false) && failedLed();
    const auto ledOutput=QUrl::fromLocalFile(QDir(uiTestDir).filePath("led-averia-virtual.proyecto.json")).toString(QUrl::FullyEncoded);
    const bool wroteFault=offFault && bridge.saveJson(ledOutput);
    bridge.clearBreadboard();
    const bool loadedFault=wroteFault && bridge.state().comps.empty() && bridge.loadJson(ledOutput) &&
        !bridge.psuOn() && failedLed() && ledFaults()==1;
    const bool inventoryReopened=loadedFault && inventoryLed(false,true);
    const auto reopenShot=snap("led-04-reabierto.png");
    const bool replaces=loadedFault && bridge.repairComponentById(ledRef) && ledFaults()==0 &&
        !bridge.faultSummary().contains(ledRef) && !bridge.state().comps.empty() &&
        bridge.state().comps.back().failure.empty();
    addCheck("board_contact_led_fault_persistence",loadedFault && replaces,
             QStringLiteral("Reopened saved failure with outputs off=%1; explicit virtual replacement removes warning=%2")
                 .arg(loadedFault).arg(replaces),reopenShot);
    const bool inventoryReplacement=replaces && inventoryLed(false,false);
    addCheck("board_contact_led_inventory",inventoryLit && inventoryInverted && inventoryFailed &&
             inventoryReopened && inventoryReplacement,
             QStringLiteral("Mounted LED %1, anode/cathode and exact sockets; inventory lit=%2, inverted=%3, "
                 "failed=%4, reopened=%5, replacement=%6")
                 .arg(ledRef).arg(inventoryLit).arg(inventoryInverted).arg(inventoryFailed)
                 .arg(inventoryReopened).arg(inventoryReplacement),QString{});
    bridge.setPreset(0);
}
