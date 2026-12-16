// --ui-test <dir> --preset 12 --reference-workflow-only
// --ui-test <dir> --preset 12 --asymmetric-workflow-only
// Deliberately no loadBench(), injected netlist, QML action callbacks, real
// pointer, external applications or user documents. Query the screen/bridge
// after *each* action; a dispatched click alone does not constitute success.
const auto runReferenceWorkflow = [&]() {
    auto item = [&](const QString& name) -> QQuickItem* {
        QList<QQuickItem*> stack{win->contentItem()};
        while (!stack.empty()) {
            auto* q=stack.takeLast();
            if (q->isVisible() && q->objectName()==name && q->window()==win) return q;
            stack.append(q->childItems());
        }
        return nullptr;
    };
    const auto plain = [](const QVariant& v) {
        return v.metaType()==QMetaType::fromType<QJSValue>() ? v.value<QJSValue>().toVariant() : v;
    };
    const auto prop = [&](const QString& object, const char* key) -> QVariant {
        auto* q=win->findChild<QObject*>(object);
        return q ? plain(q->property(key)) : QVariant{};
    };
    const auto until = [&](auto test) {
        QElapsedTimer t;
        t.start();
        do {
            waitRenderedFrames(win,1);
            if (test()) return true;
        } while (t.elapsed()<1800);
        return false;
    };
    const auto validPoint = [&](QQuickItem* q, const QPointF& pos) {
        if (!q || !q->isEnabled() || !q->isVisible() ||
            !QRectF(0,0,win->width(),win->height()).contains(pos) ||
            !q->contains(q->mapFromScene(pos))) return false;
        for (auto* parent=q;parent;parent=parent->parentItem()) {
            if (parent->opacity()<.01 || (parent->clip() && !parent->contains(parent->mapFromScene(pos)))) return false;
        }
        return true;
    };
    QString lastAction;
    const auto click = [&](const QString& name) {
        lastAction=name;
        auto* q=item(name);
        if (!validPoint(q,itemCenter(name))) return false;
        return clickItem(name);
    };
    const auto enabled = [&](const QString& name) {
        const auto* q=item(name);
        return q && q->isEnabled();
    };
    const auto accessibleButton = [&](const QString& name) {
        auto* q=item(name);
        if (!validPoint(q,itemCenter(name)) || q->width()<28 || q->height()<28 || !q->activeFocusOnTab())
            return false;
        auto* a=QAccessible::queryAccessibleInterface(q);
        return a && a->isValid() && a->role()==QAccessible::Button &&
               !a->text(QAccessible::Name).trimmed().isEmpty();
    };
    const auto check = [&](const QString& id, bool ok, QString detail, const QString& shot=QString{}) {
        if (!ok) detail+=" | last: "+lastAction+" | "+bridge.statusNotice();
        const auto file=(!shot.isEmpty() || !ok) ? snap((ok ? shot : "failed-"+id)+".png") : QString{};
        addCheck(id,ok,detail,file);
        return ok;
    };
    const auto state = [&]() { return lab::benchStateToJson(bridge.state()); };
    const auto& bench=bridge.state();
    const bool blank=bench.presetId==12 && bench.comps.empty() && bench.wires.empty() &&
        !bench.psu.on && !bench.gen.on && !bench.gen2.on && bench.dmm.probeR.empty() &&
        bench.dmm.probeB.empty() && bench.scope.tip1.empty() && bench.scope.tip2.empty() &&
        bridge.pendingHoleA().isEmpty();
    const auto empty=state();
    const auto editor = [&](const char* key) { return prop("schematicEditor",key); };
    const auto counts = [&](int count, int wires) {
        return editor("pieceCount").isValid() && editor("wireCount").isValid() &&
            editor("pieceCount").toInt()==count && editor("wireCount").toInt()==wires;
    };
    const auto openDrawing = [&]() {
        return (win->property("schematicPanelOpen").toBool() || click("btnSchematicPanel")) &&
            click("btnSchematicEdit") && until([&]{return editor("opened").toBool() && item("edBoard");});
    };
    const auto place = [&](const QString& kind, qreal x, qreal y) {
        const int n=editor("pieceCount").toInt();
        if (!click("edPlace"+kind)) return false;
        auto* q=item("edBoard");
        if (!q) return false;
        lastAction="edBoard/"+kind;
        const auto pos=q->mapToScene(QPointF(q->width()*x,q->height()*y));
        if (!validPoint(q,pos)) return false;
        sendQtMouseClick(win,pos);
        return editor("pieceCount").toInt()==n+1;
    };
    // Use the actual search and nominal-value fields, not setProperty("text").
    const auto enter = [&](const QString& name,const QString& text) {
        if (!click(name)) return false;
        auto* field=item(name);
        if (!field || !field->hasFocus()) return false;
        const auto key = [&](int code, Qt::KeyboardModifiers mods,const QString& s) {
            QKeyEvent down(QEvent::KeyPress,code,mods,s),up(QEvent::KeyRelease,code,mods,s);
            QCoreApplication::sendEvent(field,&down);
            QCoreApplication::sendEvent(field,&up);
        };
        key(Qt::Key_A,Qt::ControlModifier,"a");
        if (text.isEmpty()) key(Qt::Key_Backspace,Qt::NoModifier,QString());
        for (const QChar ch : text) key(ch.toUpper().unicode(),Qt::NoModifier,QString(ch));
        waitRenderedFrames(win,2);
        return field->property("text").toString()==text;
    };
    const auto catalog = [&]() {
        return click("btnOpenComponentCatalog") &&
            until([&]{return prop("componentCatalogDialog","opened").toBool() && item("componentSearch");});
    };
    const auto closedCatalog = [&]() {
        return until([&]{return !item("componentSearch") && !prop("componentCatalogDialog","visible").toBool();});
    };
    const auto selectSocket = [&](const QString& key) {
        lastAction=key;
        return selectHole(key);
    };
    const auto sourceLead = [&](bool positive, const QString& target=QString{}) {
        const QString terminal=positive ? "PSU_CH1_POS" : "PSU_CH1_NEG";
        const QString hole=target.isEmpty() ? (positive ? "H:0:18" : "H:0:34") : target;
        const auto n=bench.wires.size();
        if (!catalog() || !enter("componentSearch","CH1") ||
            !until([&]{return enabled("componentRow_CH1");}) || !click("componentRow_CH1") ||
            !click(positive ? "componentSourcePositive" : "componentSourceNegative") ||
            enabled("componentPlaceScheme") || !click("componentPlaceBoard") || !closedCatalog() ||
            bridge.activeTool()!=terminal || bench.wires.size()!=n || !selectSocket(hole)) return false;
        return bench.wires.size()==n+1 && bridge.activeTool()=="inspect" &&
            bench.wires.back().a==terminal.toStdString() && bench.wires.back().b==hole.toStdString();
    };
    if (asymmetricOnly) {
#include "asymmetric_workflow_ui.inc"
        return;
    }
    if (!check("ref_blank",blank,"Empty physical board; no energised source, wires or instruments attached",
               "01-mesa-vacia")) return;
    const auto startHint = [&]() {
        auto* label=item("practiceAdvice");
        if (!label || !validPoint(label,label->mapToScene(QPointF(label->width()/2,label->height()/2)))) return false;
        const auto text=label->property("text").toString();
        return text.contains("Piezas") && text.contains("2D/KiCad") &&
            label->property("contentHeight").toDouble()<=label->height()+1;
    };
    check("ref_start_hint",startHint(),"The empty board names both entry points directly on the visible canvas");
    check("ref_top_access",accessibleButton("btnSchematicPanel") && accessibleButton("btnOpenComponentCatalog"),
        "2D and Parts: inside viewport, enabled, named Qt button, tab-stop and >=28 logical units");
    // Read colours from the instantiated visible QML labels, not estimates
    // from a palette or from anti-aliased edges in a scaled-down screenshot.
    const auto buttonContrast = [&](const QString& name) -> double {
        auto* q=item(name);
        if (!q || q->opacity()<.999 || !q->isEnabled()) return 0;
        const auto fgText=q->property("text").toString();
        const auto bg=q->property("color").value<QColor>();
        const auto lum = [](const QColor& c) {
            const auto lin=[](double s){return s<=.04045 ? s/12.92 : std::pow((s+.055)/1.055,2.4);};
            return .2126*lin(c.redF())+.7152*lin(c.greenF())+.0722*lin(c.blueF());
        };
        if (!bg.isValid() || bg.alpha()!=255 || fgText.isEmpty()) return 0;
        for (auto* label:q->childItems()) {
            if (!label->isVisible() || label->opacity()<.999 || label->property("text").toString()!=fgText) continue;
            const auto fg=label->property("color").value<QColor>();
            if (!fg.isValid() || fg.alpha()!=255 || label->implicitWidth()>q->width()+1) return 0;
            const auto a=lum(fg), b=lum(bg);
            return (std::max(a,b)+.05)/(std::min(a,b)+.05);
        }
        return 0;
    };
    const auto toolbarContrast=std::min(buttonContrast("btnSchematicPanel"),buttonContrast("btnOpenComponentCatalog"));
    check("ref_toolbar_contrast",toolbarContrast>=4.5,
        "2D and Parts: opaque label/background contrast (minimum) = "+QString::number(toolbarContrast,'f',2)+":1");
    const auto join = [&](const QString& a,const QString& b,int expected) {
        return click("edPin_"+a) && click("edPin_"+b) && counts(3,expected);
    };
    const auto net = [&](const QString& name) {
        auto* q=item("edNet_"+name);
        return q ? q->property("text").toString().trimmed() : QString{};
    };
    const bool clear=openDrawing() && counts(0,0) && place("R",.5,.5) && counts(1,0) &&
        click("edNew") && counts(0,0) && !item("edBody_R1") &&
        click("edBack") && counts(1,0) && item("edBody_R1") &&
        click("edRedo") && counts(0,0) && !item("edBody_R1") && state()==empty;
    if (!check("ref_new",clear,"Insert R > New > Undo > Redo leaves an empty sheet and an empty physical board",
               "02-hoja-vacia")) return;
    const bool drawn=place("CH1",.13,.56) && click("edTurn") && place("R",.5,.22) &&
        place("R",.87,.56) && click("edTurn") && join("CH1_a","R1_a",1) &&
        join("R1_b","R2_a",2) && join("R2_b","CH1_b",3) && state()==empty;
    if (!check("ref_draw",drawn,"Place and rotate, then connect six terminals with three onscreen wires",
               "03-divisor-dibujado")) return;
    const auto high=net("CH1_a"), mid=net("R1_b"), low=net("CH1_b");
    const bool labels=!high.isEmpty() && !mid.isEmpty() && !low.isEmpty() &&
        high!=mid && mid!=low && high!=low && high==net("R1_a") && mid==net("R2_a") && low==net("R2_b");
    check("ref_network_labels",labels,"Read 3 distinguishable text nets without colour: "+high+" / "+mid+" / "+low);
    const bool preview=!enabled("edApply") && click("edPreview") && editor("ready").toBool() &&
        enabled("edApply") && !editor("plan").toMap().value("previewToken").toString().isEmpty() && state()==empty;
    check("ref_preview",preview,"Valid preview with no implicit physical assembly","04-vista-previa");
    const auto drawing=editor("parts").toList(), cables=editor("wires").toList();
    const auto preserved = [&]() {
        return counts(3,3) && editor("parts").toList()==drawing && editor("wires").toList()==cables;
    };
    const bool closed=click("edCancel") && until([&]{return !item("edBoard") && !editor("visible").toBool();}) &&
        !editor("ready").toBool() && preserved() && state()==empty;
    if (!check("ref_cancel",closed,"Cancel releases preview but preserves the separate draft; still zero physical parts")) return;
    if (win->property("schematicPanelOpen").toBool() && !click("btnSchematicPanel")) {
        check("ref_close_panel",false,"Cannot close the schematic panel");
        return;
    }

    const auto previousTool=bridge.activeTool();
    if (!check("ref_catalog_open",catalog(),"Open Parts directly from the working canvas","05-catalogo")) return;
    check("ref_catalog_focus",item("componentSearch") && item("componentSearch")->hasFocus() &&
        !win->property("benchShortcuts").toBool(),"Search receives local focus; workbench shortcuts are suspended");
    // Validate the partition, not only three numbers: no missing or repeated
    // row may be hidden by a duplicate that happens to preserve the count.
    const auto destinationRows=[&](int key,int index,int expected) {
        std::set<QString> names;
        auto* picker=item("componentDestination");
        auto* label=item("componentResultCount");
        auto* list=item("componentResults");
        if (!picker || !label || !list || !picker->activeFocusOnTab() ||
            !validPoint(picker,itemCenter("componentDestination"))) return names;
        if (!key) picker->forceActiveFocus(Qt::TabFocusReason);
        if (!picker->hasFocus()) return names;
        if (key) {
            lastAction="componentDestination";
            QKeyEvent down(QEvent::KeyPress,key,Qt::NoModifier),up(QEvent::KeyRelease,key,Qt::NoModifier);
            QCoreApplication::sendEvent(picker,&down);
            QCoreApplication::sendEvent(picker,&up);
            waitRenderedFrames(win,2);
        }
        const auto rows=prop("componentCatalogDialog","matches").toList();
        auto* iface=QAccessible::queryAccessibleInterface(picker);
        if (!picker->hasFocus() || !iface || !iface->isValid() ||
            iface->text(QAccessible::Name)!="Filtrar por destino" || iface->role()!=QAccessible::ComboBox ||
            picker->property("currentIndex").toInt()!=index || rows.size()!=expected ||
            list->property("count").toInt()!=expected || !validPoint(label,itemCenter("componentResultCount")) ||
            label->property("truncated").toBool() || label->property("text").toString()!=QString("%1 piezas").arg(expected) ||
            bridge.activeTool()!=previousTool || !bridge.pendingHoleA().isEmpty() || state()!=empty) return names;
        for (const auto& row:rows) names.insert(row.toMap().value("kind").toString());
        names.erase(QString{});
        return names;
    };
    const auto allRows=destinationRows(0,0,21);
    const auto mountRows=destinationRows(Qt::Key_Down,1,13);
    const auto symbolRows=destinationRows(Qt::Key_Down,2,8);
    auto combined=mountRows;
    combined.insert(symbolRows.begin(),symbolRows.end());
    check("ref_catalog_destination",allRows.size()==21 && mountRows.size()==13 && symbolRows.size()==8 &&
        combined==allRows && mountRows.contains("R") && mountRows.contains("wire") && symbolRows.contains("POT") &&
        symbolRows.contains("BJT_NPN") && enabled("componentPlaceScheme") && !enabled("componentPlaceBoard"),
        QString("Destinations via arrow keys: all %1, physical %2, schematic-only %3, distinct union %4")
            .arg(allRows.size()).arg(mountRows.size()).arg(symbolRows.size()).arg(combined.size()),
            "05a-destino-esquema");
    const auto backToBoard=destinationRows(Qt::Key_Up,1,13);
    const auto backToAll=destinationRows(Qt::Key_Up,0,21);
    check("ref_catalog_unfilter",backToBoard==mountRows && backToAll==allRows && !backToAll.empty() &&
        prop("componentCatalogDialog","kind").toString()=="R" &&
        prop("componentCatalogDialog","valueSI").toDouble()==1000. && enabled("componentPlaceBoard"),
        "Return to all rows without changing the draft, selected tool or 1 kOhm value");
    const auto changeUnit = [&](int key,int index,double expected) {
        auto* combo=item("componentUnit");
        if (!combo || !combo->isEnabled() || !combo->activeFocusOnTab()) return false;
        // This is a local focus scope in a non-activating window. The first
        // arrow must not send focus back to the nominal-value field.
        if (key==Qt::Key_Down) combo->forceActiveFocus(Qt::TabFocusReason);
        if (!combo->hasFocus()) return false;
        QKeyEvent down(QEvent::KeyPress,key,Qt::NoModifier),up(QEvent::KeyRelease,key,Qt::NoModifier);
        QCoreApplication::sendEvent(combo,&down);
        QCoreApplication::sendEvent(combo,&up);
        waitRenderedFrames(win,2);
        return combo->hasFocus() && combo->property("currentIndex").toInt()==index &&
            prop("componentCatalogDialog","valueSI").toDouble()==expected && state()==empty;
    };
    const auto nominalText = [&]() {
        auto* field=item("componentNominal");
        return field ? field->property("text").toString() : QString();
    };
    const bool scaled=nominalText()=="1" && changeUnit(Qt::Key_Down,6,1.e6) && nominalText()=="1" &&
        changeUnit(Qt::Key_Up,5,1.e3) && nominalText()=="1";
    check("ref_units",scaled,"Arrow keys sent to the picker unit control: 1 kOhm, 1 MOhm, 1 kOhm; bench untouched");
    // The isolated window owns a local focus scope, not the desktop keyboard.
    // Move focus rather than invoking a formatter or changing QML properties.
    const auto pickUnit = [&](const QString& edited,const QString& shown,int unit,double si) {
        if (!enter("componentNominal",edited)) return false;
        auto* combo=item("componentUnit");
        auto* field=item("componentNominal");
        const auto validValue=[&]() {
            return std::abs(prop("componentCatalogDialog","valueSI").toDouble()-si)<1.e-8 &&
                state()==empty && enabled("componentPlaceBoard");
        };
        if (!combo || !field || !field->hasFocus() || !validValue()) return false;
        combo->forceActiveFocus(Qt::TabFocusReason);
        waitRenderedFrames(win,2);
        return combo->hasFocus() && !field->hasFocus() && nominalText()==shown &&
            combo->property("currentIndex").toInt()==unit && validValue();
    };
    const bool kiloText=pickUnit(QString::fromUtf8("2,2kΩ"),"2,2",5,2200.);
    check("ref_prefix_once",kiloText,"Inline 2,2kOhm becomes 2,2 with kOhm selected, SI=2200, not 2.2 MOhm",
          "05b-prefijo-unico");
    const bool baseText=pickUnit("3,3","3,3",5,3300.) && pickUnit(QString::fromUtf8("3300 Ω"),"3300",4,3300.);
    check("ref_prefix_override",baseText,"Bare 3,3 uses kOhm. Explicit 3300 Ohm wins over kOhm, value unchanged");
    const bool noResults=enter("componentSearch","zzzzzzqx99") &&
        until([&]{return item("componentEmpty") && !item("componentRow_R") && !enabled("componentPlaceBoard") && !enabled("componentPlaceScheme");}) &&
        state()==empty;
    check("ref_no_results",noResults,"No matching part: both placement actions disabled","06-busqueda-vacia");
    const bool restored=enter("componentSearch","") && until([&]{return enabled("componentRow_R");});
    const bool invalid=restored && click("componentRow_R") && enter("componentNominal","0") && item("componentValidation") &&
        !enabled("componentPlaceBoard") && !enabled("componentPlaceScheme") && !enabled("componentTrayAdd") && state()==empty;
    check("ref_bad_value",invalid,"0 ohm rejected by this resistor tool; no residual placement","07-valor-invalido");
    const bool cancelled=click("componentCancel") && closedCatalog() && bridge.activeTool()==previousTool &&
        bridge.pendingHoleA().isEmpty() && state()==empty && win->property("benchShortcuts").toBool();
    if (!check("ref_catalog_cancel",cancelled,"No tool, pending pin or physical state changed by cancel")) return;
    // The tray stores choices, not parts on either canvas. Automated captures
    // must not even open the user's settings file.
    {
        const auto traySize=[&]() { return prop("componentCatalogDialog","tray").toList().size(); };
        const auto unchanged=[&]() {
            return bridge.activeTool()==previousTool && bridge.pendingHoleA().isEmpty() && preserved() && state()==empty;
        };
        const bool saved=catalog() && traySize()==0 && prop("componentCatalogDialog","trayLocation").toUrl().isEmpty() &&
            enter("componentNominal",QStringLiteral("2,2kΩ")) && accessibleButton("componentTrayAdd") &&
            click("componentTrayAdd") && traySize()==1 && enter("componentNominal",QStringLiteral("2200 Ω")) &&
            !enabled("componentTrayAdd") && enter("componentNominal",QStringLiteral("2,2MΩ")) &&
            click("componentTrayAdd") && traySize()==2 && unchanged() &&
            click("componentCancel") && closedCatalog() && catalog() && traySize()==2 && unchanged();
        if (!check("ref_catalog_tray_save",saved,"2.2 kOhm = 2200 Ohm, separate from 2.2 MOhm after reopening; no user settings")) return;
        const auto slot=QStringLiteral("componentTrayUse_0");
        const bool named=accessibleButton(slot) && accessibleButton("componentTrayRemove_1");
        if (named) {
            auto* tile=item(slot);
            tile->forceActiveFocus(Qt::TabFocusReason);
            QKeyEvent down(QEvent::KeyPress,Qt::Key_Space,Qt::NoModifier),up(QEvent::KeyRelease,Qt::Key_Space,Qt::NoModifier);
            QCoreApplication::sendEvent(tile,&down);
            QCoreApplication::sendEvent(tile,&up);
            waitRenderedFrames(win,2);
        }
        const bool recalled=named && nominalText()=="2,2" && prop("componentCatalogDialog","valueSI").toDouble()==2200. &&
            enabled("componentPlaceScheme") && enabled("componentPlaceBoard") && !enabled("componentTrayAdd") && unchanged();
        check("ref_catalog_tray_pick",recalled,"Tab-focus + Space recalls the exact SI value without arming a tool","07-bandeja");
        const bool removed=click("componentTrayRemove_1") && traySize()==1 && click("componentTrayRemove_0") &&
            traySize()==0 && nominalText()=="2,2" && click("componentCancel") && closedCatalog() && unchanged();
        if (!check("ref_catalog_tray_remove",removed,"Removing both favourites preserves the chosen value, drawing and empty board")) return;
    }
    // A search result is not a promise that every view supports that part.
    // Use a genuine three-terminal selection and check its roles in the UI.
    const auto textOf = [&](const QString& name,const char* property="text") {
        auto* q=item(name);
        return q ? q->property(property).toString() : QString{};
    };
    const auto ledPreference=bridge.ledColor();
    const bool ledVisible=catalog() && enter("componentSearch","LED") &&
        until([&]{return enabled("componentRow_LED");}) && click("componentRow_LED") &&
        until([&]{return item("componentLedPreview") && item("componentLedTerminalOrder");});
    const bool ledLegend=ledVisible && ledPreference.size()==7 && ledPreference.startsWith('#') &&
        textOf("componentLedPreview")==QStringLiteral("Próximo LED en protoboard: ")+ledPreference.toUpper() &&
        textOf("componentLedTerminalOrder")==QStringLiteral("1. Ánodo (+) · 2. Cátodo (−)") &&
        enabled("componentPlaceBoard") && state()==empty && bridge.pendingHoleA().isEmpty() &&
        bridge.activeTool()==previousTool;
    check("ref_led_legend",ledLegend,"Next LED "+ledPreference+", positive anode before negative cathode; no placement",
          "07a-ficha-led");
    const bool ledCancel=click("componentCancel") && closedCatalog() && bridge.ledColor()==ledPreference &&
        bridge.activeTool()==previousTool && bridge.pendingHoleA().isEmpty() && state()==empty && preserved();
    if (!check("ref_led_legend_cancel",ledCancel,"LED preview leaves color, draft, pending contact, tool and bench unchanged")) return;
    const bool npnFound=catalog() && enter("componentSearch","NPN") &&
        until([&]{return enabled("componentRow_BJT_NPN");}) && click("componentRow_BJT_NPN");
    const QString roles=textOf("componentPinMap");
    const bool npnOnly=npnFound && item("componentPlaceBoard") && !enabled("componentPlaceBoard") &&
        enabled("componentPlaceScheme") && textOf("componentHelp").contains("No se puede colocar en la protoboard") &&
        roles.contains("a: C") && roles.contains("b: B") && roles.contains("c: E") && state()==empty;
    check("ref_catalog_npn",npnOnly,"NPN: explicit board limitation and C/B/E pin map: "+roles,"07b-npn-catalogo");
    const bool npnDrawing=npnFound && click("componentPlaceScheme") && closedCatalog() &&
        until([&]{return editor("opened").toBool() && item("edBoard");}) &&
        editor("tool").toString()=="BJT_NPN" && preserved() && state()==empty;
    if (!check("ref_catalog_to_drawing",npnDrawing,"Arm the NPN in the existing drawing only, before placement")) return;
    const auto placeThirdPin = [&](const QString& terminal) {
        auto* sheet=item("edBoard");
        if (!sheet) return false;
        QKeyEvent placeDown(QEvent::KeyPress,Qt::Key_Return,Qt::NoModifier);
        QKeyEvent placeUp(QEvent::KeyRelease,Qt::Key_Return,Qt::NoModifier);
        QCoreApplication::sendEvent(sheet,&placeDown);
        QCoreApplication::sendEvent(sheet,&placeUp);
        return until([&]{return counts(4,3) && item(terminal);});
    };
    const bool npnPlaced=placeThirdPin("edPin_Q1_c");
    const bool npnPins=npnPlaced && textOf("edRole_Q1_0")=="C" && textOf("edRole_Q1_1")=="B" &&
        textOf("edRole_Q1_2")=="E" && textOf("edPin_Q1_a","roleLabel").startsWith("C") &&
        textOf("edPin_Q1_b","roleLabel").startsWith("B") && textOf("edPin_Q1_c","roleLabel").startsWith("E") &&
        state()==empty;
    check("ref_npn_terminals",npnPins,"Enter on the sheet adds Q1 with three independent C/B/E terminals, no wires",
          "07c-npn-esquema");
    const bool backToBlank=(!npnPlaced || click("edBack")) && preserved() && click("edCancel") &&
        until([&]{return !item("edBoard");}) && !editor("visible").toBool() && state()==empty &&
        bridge.activeTool()==previousTool && win->property("benchShortcuts").toBool();
    if (!check("ref_cancel_npn",backToBlank,"Undo and cancel preserve divider draft and leave real board empty")) return;
    // Unlike an NPN, the potentiometer's cursor is the third logical
    // terminal but pad 2. Neither a plain R nor a generic pad 3 may stand in.
    const bool potFound=catalog() && enter("componentSearch","POT") &&
        until([&]{return enabled("componentRow_POT");}) && click("componentRow_POT");
    const auto potRoles=textOf("componentPinMap");
    const bool potReady=potFound && enabled("componentPlaceScheme") && !enabled("componentPlaceBoard") &&
        nominalText()=="10" && item("componentUnit") && item("componentUnit")->property("currentIndex").toInt()==5 &&
        prop("componentCatalogDialog","valueSI").toDouble()==10000. &&
        potRoles.contains("a: A") && potRoles.contains("b: B") && potRoles.contains("c: W") &&
        potRoles.contains("pad 2") && state()==empty;
    check("ref_catalog_pot",potReady,"POT: schematic-only 10 kOhm, both endpoints and a distinct wiper: "+potRoles,
          "07d-pot-catalogo");
    const bool potDrawing=potFound && click("componentPlaceScheme") && closedCatalog() &&
        until([&]{return editor("opened").toBool() && item("edBoard");}) &&
        editor("tool").toString()=="POT" && editor("toolValue").toDouble()==10000. &&
        preserved() && state()==empty;
    if (!check("ref_pot_to_drawing",potDrawing,"POT 10 kOhm armed without replacing the 1 kOhm divider")) return;
    const bool potPlaced=placeThirdPin("edPin_RV1_c");
    const bool potPins=potPlaced && textOf("edRole_RV1_0")=="A" && textOf("edRole_RV1_1")=="B" &&
        textOf("edRole_RV1_2")=="W" && textOf("edPin_RV1_a","roleLabel").contains("Extremo 1") &&
        textOf("edPin_RV1_b","roleLabel").contains("Extremo 3") &&
        textOf("edPin_RV1_c","roleLabel").contains("Cursor (pad 2)") && state()==empty;
    check("ref_pot_terminals",potPins,"Enter places RV1, A=1, B=3, W=2; no extra connections","07e-pot-esquema");
    const bool potCleared=(!potPlaced || click("edBack")) && preserved() && click("edCancel") &&
        until([&]{return !item("edBoard");}) && !editor("visible").toBool() && state()==empty &&
        bridge.activeTool()==previousTool && win->property("benchShortcuts").toBool();
    if (!check("ref_cancel_pot",potCleared,"Removing RV1 leaves the independent divider and board intact")) return;
    const auto arm = [&](const QString& kind,const QString& value,double expected) {
        return catalog() && click("componentRow_"+kind) && enter("componentNominal",value) &&
            click("componentPlaceBoard") && closedCatalog() && bridge.activeTool()=="CUSTOM" &&
            bridge.customCompKind()==kind && std::abs(bridge.customCompValue()-expected)<=std::abs(expected)*1.e-9 &&
            bridge.pendingHoleA().isEmpty() && state()==empty;
    };
    const bool oneP=arm("C","1pF",1.e-12);
    check("ref_one_pf",oneP,"1 pF armed, not inserted; SI="+QString::number(bridge.customCompValue(),'g',14));
    const bool halfP=arm("C","0,5 pF",5.e-13);
    check("ref_half_pf",oneP && halfP,"0.5 pF replaces 1 pF without absolute epsilon loss; SI="+
        QString::number(bridge.customCompValue(),'g',14));
    check("ref_si_kilo",arm("R","2,2k",2200.),"Decimal comma 2,2k arms a 2200 ohm resistor without placing it");
    if (!check("ref_arm",arm("R","1k",1000.) && preserved(),"Select 1k for the manual build, still zero real parts")) return;

    // Two physical 1 kOhm parts, four individual socket picks. The repeating
    // middle index (26) is intentional: it is the same five-hole metal strip,
    // but never the same socket. Do not apply the earlier preview.
    const bool first=until([&]{return win->property("activeView").toString()=="Protoboard";}) &&
        selectSocket("H:4:18") && bridge.pendingHoleA()=="H:4:18" && bench.comps.empty();
    if (!check("ref_first_lead",first,"First physical socket is pending, not a completed part","08-primer-terminal")) return;
    // Choosing a future cable colour must not silently cancel an unfinished
    // resistor placement. Exercise the focused, closed ComboBox itself.
    auto* palette=item("boardWirePalette");
    const auto beforePalette=state();
    const auto beforePaletteRevision=bridge.schematicBenchRevision();
    const auto beforePaletteWindow=QGuiApplication::focusWindow();
    const auto verifyColour=[&](int colour,const QString& label) {
        if (!palette || palette!=item("boardWirePalette") || !palette->isEnabled() || !palette->hasFocus() ||
            !palette->activeFocusOnTab() || palette->width()<28. || palette->height()<28. ||
            !validPoint(palette,itemCenter("boardWirePalette"))) return false;
        auto* role=QAccessible::queryAccessibleInterface(palette);
        auto* name=item("boardWireColorName");
        return role && role->isValid() && role->role()==QAccessible::ComboBox &&
            role->text(QAccessible::Name)=="Color del próximo cable" &&
            name && textOf("boardWireColorName")==label && name->width()>0 && name->height()>0 &&
            !name->property("truncated").toBool() && name->property("contentWidth").toDouble()<=name->width()+1 &&
            palette->property("currentIndex").toInt()==colour+1 && bridge.wireColor()==colour &&
            bridge.activeTool()=="CUSTOM" && bridge.customCompKind()=="R" && bridge.customCompValue()==1000. &&
            bridge.pendingHoleA()=="H:4:18" && bridge.schematicBenchRevision()==beforePaletteRevision && state()==beforePalette &&
            preserved() && QGuiApplication::focusWindow()==beforePaletteWindow;
    };
    const auto colourStep=[&](int key,int colour,const QString& label) {
        lastAction="boardWirePalette "+label;
        if (!palette || palette!=item("boardWirePalette") || !palette->hasFocus()) return false;
        const bool local=!palette->hasActiveFocus();
        QObject* target=local ? static_cast<QObject*>(palette) : static_cast<QObject*>(win);
        QKeyEvent down(QEvent::KeyPress,key,Qt::NoModifier),up(QEvent::KeyRelease,key,Qt::NoModifier);
        QCoreApplication::sendEvent(target,&down);
        if (!local || (palette==item("boardWirePalette") && palette->hasFocus())) QCoreApplication::sendEvent(target,&up);
        waitRenderedFrames(win,2);
        return verifyColour(colour,label);
    };
    if (palette) palette->forceActiveFocus(Qt::TabFocusReason);
    waitRenderedFrames(win,2);
    const auto paletteInfo=[&] {
        auto* control=item("boardWirePalette");
        auto* role=control ? QAccessible::queryAccessibleInterface(control) : nullptr;
        return QString("label=%1 focus=%2 index=%3 color=%4 tool=%5 socket=%6 name=%7 role=%8")
            .arg(textOf("boardWireColorName")).arg(control && control->hasFocus())
            .arg(control ? control->property("currentIndex").toInt() : -2).arg(bridge.wireColor())
            .arg(bridge.activeTool()).arg(bridge.pendingHoleA())
            .arg(role ? role->text(QAccessible::Name) : QString{}).arg(role ? int(role->role()) : -1);
    };
    const bool initialPalette=verifyColour(-1,"Automático");
    const bool selectedRed=initialPalette && colourStep(Qt::Key_Down,0,"Rojo");
    check("ref_wire_palette_custom",selectedRed,"Next cable: "+
          paletteInfo()+"; pending resistor e19 stays selected, board unchanged","08b-color-y-patilla");
    const bool autoAgain=selectedRed && colourStep(Qt::Key_Up,-1,"Automático");
    check("ref_wire_palette_restore",autoAgain,"Up returns to "+paletteInfo()+"; CUSTOM 1 kOhm and pending e19 preserved");
    const bool pending=catalog() && !enabled("componentPlaceBoard") && !enabled("componentPlaceScheme") &&
        item("componentHelp") && item("componentHelp")->property("text").toString().contains("H:4:18") &&
        click("componentCancel") && closedCatalog() && bridge.pendingHoleA()=="H:4:18" && bench.comps.empty();
    if (!check("ref_keep_pending",pending,"Opening and closing the picker cannot abandon a pending lead")) return;
    const auto placed = [&](size_t i,const char* id,const char* a,const char* b) {
        if (bench.comps.size()<=i) return false;
        const auto& c=bench.comps[i];
        return c.id==id && c.kind=="R" && c.a==a && c.b==b && c.nominal==1000. &&
            !c.pinADisconnected && !c.pinBDisconnected;
    };
    const bool pair=selectSocket("H:4:26") && bench.comps.size()==1 && bridge.pendingHoleA().isEmpty() &&
        selectSocket("H:2:26") && bench.comps.size()==1 && bridge.pendingHoleA()=="H:2:26" &&
        selectSocket("H:2:34") && bench.comps.size()==2 && bridge.pendingHoleA().isEmpty() &&
        placed(0,"R1","H:4:18","H:4:26") && placed(1,"R2","H:2:26","H:2:34") &&
        bench.wires.empty() && !bench.psu.on && preserved();
    if (!check("ref_manual",pair,"Manual R1 e19-e27, R2 c27-c35, no wire or source. Draft remains independent.",
               "09-manual-3d")) return;
    check("ref_start_hint_removed",!startHint(),"Initial empty-board advice no longer competes with wiring feedback");
    const auto physical=state();
    const bool live=click("btnSchematicPanel") && until([&]{
        return bridge.schematicTargets().size()==2 && item("schSymbol_R1") && item("schSymbol_R2");
    }) && click("schSymbol_R1") && bridge.selectedCompId()=="R1" && state()==physical;
    check("ref_physical_svg",live,"The two manual placements reach 2D; selecting the R1 symbol selects that physical component",
          "10-esquema-vivo");
    if (live) {
        const bool open=click("schToggleA") && bench.comps.front().pinADisconnected &&
            item("schPinState") && bridge.schematicSelection().value("openA").toBool();
        check("ref_open_lead",open,"Open lead visible on the active physical resistor","11-contacto-abierto");
        const bool undo=open && click("schUndo") && state()==physical && !item("schPinState") && preserved();
        if (!check("ref_manual_undo",undo,"Undo restores both socket coordinates and the untouched 2D draft")) return;
    }

    const auto pcbProp = [&](const char* key) { return prop("pcbEditor",key); };
    const auto design = [&]() { return pcbProp("design").toMap(); };
    const auto review = [&]() { return pcbProp("review").toMap(); };
    const auto layoutParts = [&]() { return design().value("placements").toList(); };
    const auto tracks = [&]() { return design().value("tracks").toList(); };
    const auto pcbOpen = [&]() {
        return until([&]{return pcbProp("opened").toBool() && item("pcbBoard") && item("pcbPointer");});
    };
    const auto pads = [&]() {
        QMap<QString,QString> nets;
        for (const auto& v : pcbProp("parts").toList()) {
            for (const auto& p : v.toMap().value("pads").toList()) {
                auto m=p.toMap();
                nets.insert(m.value("key").toString(),m.value("net").toString());
            }
        }
        return nets;
    };
    const auto benchNets = [&]() {
        auto m=pads();
        return m.size()==4 && !m.value("R1.2").isEmpty() && m.value("R1.2")==m.value("R2.1") &&
            m.value("R1.1")!=m.value("R1.2") && m.value("R2.2")!=m.value("R1.2") &&
            m.value("R1.1")!=m.value("R2.2");
    };
    const bool fromBoard=click("btnPcbEdit") && pcbOpen() && design().value("source").toString()=="bench" &&
        pcbProp("parts").toList().size()==2 && benchNets() && state()==physical && preserved();
    check("ref_pcb_bench",fromBoard,"PCB from manual sockets: 2 footprints, 4 pads, 3 nets including the shared row",
          "12-pcb-desde-mesa");
    if (item("pcbBoard") && !(click("pcbClose") && until([&]{return !item("pcbBoard");}))) {
        check("ref_pcb_close",false,"Cannot dismiss the unedited physical PCB");
        return;
    }
    const bool drawingPCB=openDrawing() && preserved() && click("edPcb") && pcbOpen() &&
        design().value("source").toString()=="drawing" && pcbProp("parts").toList().size()==3 &&
        layoutParts().isEmpty() && tracks().isEmpty() && review().value("unplaced").toInt()==3 &&
        !enabled("pcbExport") && state()==physical;
    if (!check("ref_pcb_drawing",drawingPCB,
            "Open the *unapplied* CH1 + R1 + R2 drawing as a PCB; not the two-part physical board",
            "13-pcb-sin-colocar")) return;
    const auto nets=pads();
    const bool connectivity=nets.size()==6 && !nets.value("V1.1").isEmpty() && !nets.value("R1.2").isEmpty() &&
        !nets.value("V1.2").isEmpty() && nets.value("V1.1")==nets.value("R1.1") &&
        nets.value("R1.2")==nets.value("R2.1") && nets.value("R2.2")==nets.value("V1.2") &&
        nets.value("V1.1")!=nets.value("R1.2") && nets.value("V1.2")!=nets.value("R1.2") &&
        nets.value("V1.1")!=nets.value("V1.2");
    if (!check("ref_pcb_nets",connectivity,"Three independent PCB nets have the exact six intended terminals")) return;
    const auto expand = [&](const QString& name,const QString& key) {
        auto* field=item(name);
        if (!field || !field->isEnabled()) return false;
        lastAction=name;
        const double before=design().value(key).toDouble();
        QKeyEvent up(QEvent::KeyPress,Qt::Key_Up,Qt::NoModifier);
        QKeyEvent release(QEvent::KeyRelease,Qt::Key_Up,Qt::NoModifier);
        QCoreApplication::sendEvent(field,&up);
        QCoreApplication::sendEvent(field,&release);
        waitRenderedFrames(win,2);
        return before>0 && design().value(key).toDouble()==before+1;
    };
    const bool outline=expand("pcbWidth","width") && expand("pcbHeight","height") &&
        layoutParts().isEmpty() && tracks().isEmpty() && pads()==nets;
    check("ref_contour",outline,"Edit a rectangular outline in millimetres, no alteration of pads or networks");
    // Select a real package for R1 only. A second 1 kOhm resistor must not
    // inherit its pitch merely because the electrical kind and value match.
    const auto beforePackage=design();
    const auto packages=bridge.kicadFootprintsForKind("R");
    const auto packagePart = [&](const QString& ref) -> QVariantMap {
        for (const auto& p : pcbProp("parts").toList())
            if (p.toMap().value("ref").toString()==ref) return p.toMap();
        return {};
    };
    const auto firstR=packagePart("R1"),secondR=packagePart("R2");
    const auto choosePackage = [&]() {
        if (!click("pcbPart_R1") || packages.isEmpty()) return false;
        auto* picker=item("pcbFootprint");
        if (!picker || !picker->isEnabled() || picker->property("currentIndex").toInt()!=0 ||
            !validPoint(picker,itemCenter("pcbFootprint"))) return false;
        lastAction="pcbFootprint";
        picker->forceActiveFocus(Qt::TabFocusReason);
        QKeyEvent down(QEvent::KeyPress,Qt::Key_Down,Qt::NoModifier);
        QKeyEvent up(QEvent::KeyRelease,Qt::Key_Down,Qt::NoModifier);
        QCoreApplication::sendEvent(picker,&down);
        QCoreApplication::sendEvent(picker,&up);
        return until([&] {
            const auto chosen=packagePart("R1");
            const auto overrides=design().value("drawing").toMap().value("footprints").toMap();
            return !pcbProp("stale").toBool() && item("pcbFootprint") &&
                item("pcbFootprint")->property("currentIndex").toInt()==1 &&
                chosen.value("footprint").toString()==packages.front() &&
                std::abs(chosen.value("pitch").toDouble()-7.62)<1.e-6 &&
                std::abs(firstR.value("pitch").toDouble()-2.54)<1.e-6 &&
                std::abs(secondR.value("pitch").toDouble()-2.54)<1.e-6 &&
                overrides.size()==1 && overrides.value("R1").toString()==packages.front() &&
                packagePart("R2")==secondR && pads()==nets && review().value("issues").toList().isEmpty() &&
                layoutParts().isEmpty() && tracks().isEmpty() && state()==physical && preserved();
        });
    };
    const auto mounting=[&](int known,int placed) {
        const auto summary=review().value("mounting").toMap();
        const auto label=textOf("pcbMounting");
        auto* control=item("pcbMounting");
        return control && control->width()>0 && control->height()>0 &&
            validPoint(control,itemCenter("pcbMounting")) && !control->property("truncated").toBool() &&
            control->property("contentWidth").toDouble()<=control->width()+1. &&
            label.contains("Montaje") && label.contains(QString("%1/3 con perfil").arg(known)) &&
            summary.contains("known") && summary.value("known").toInt()==known &&
            summary.contains("unknown") && summary.value("unknown").toInt()==3-known &&
            summary.contains("placed") && summary.value("placed").toInt()==placed &&
            summary.contains("conflicts") && summary.value("conflicts").toList().isEmpty() && pads()==nets;
    };
    const bool stockMounting=mounting(1,0);
    const bool changedPackage=choosePackage();
    const bool axialMounting=changedPackage && mounting(2,0);
    check("ref_pcb_footprint",changedPackage,"Package picker: R1 pitch 2.54 to 7.62 mm, R2 unmodified, six pin nets preserved",
          "13b-encapsulado-r1");
    const bool restoredPackage=design()!=beforePackage && click("pcbUndo") && design()==beforePackage &&
        click("pcbPart_R1") && item("pcbFootprint") && item("pcbFootprint")->property("currentIndex").toInt()==0 &&
        packagePart("R1")==firstR && packagePart("R2")==secondR && pads()==nets && state()==physical;
    check("ref_pcb_footprint_undo",restoredPackage,"Undo restores teaching pitch and picker without touching the physical board");
    check("ref_pcb_mechanical_profiles",stockMounting && axialMounting && restoredPackage && mounting(1,0),
        QString("Verified package profiles: 1/3=%1, 2/3=%2, undo=%3; 6 pad nets preserved; ")
            .arg(stockMounting).arg(axialMounting).arg(restoredPackage)+textOf("pcbMounting"));
    if (design()!=beforePackage) return;

    // Only coordinate queries are made via QML methods, never the placement
    // or routing callbacks. All placement/rotation/tracks are pointer events.
    auto* pcb=win->findChild<QObject*>("pcbEditor");
    const auto boardClick = [&](double x,double y) {
        auto* board=item("pcbBoard");
        auto* pointer=item("pcbPointer");
        QVariant pixel;
        if (!pcb || !board || !pointer || !std::isfinite(x) || !std::isfinite(y) ||
            !QMetaObject::invokeMethod(pcb,"toPixel",Q_RETURN_ARG(QVariant,pixel),
                Q_ARG(QVariant,QVariant(x)),Q_ARG(QVariant,QVariant(y)))) return false;
        auto result=plain(pixel);
        QPointF pt;
        if (result.canConvert<QPointF>()) {
            pt=result.toPointF();
        } else {
            auto m=result.toMap();
            if (!m.contains("x") || !m.contains("y")) return false;
            pt=QPointF(m.value("x").toDouble(),m.value("y").toDouble());
        }
        const auto pos=board->mapToScene(pt);
        if (!validPoint(pointer,pos)) return false;
        lastAction=QString("PCB (%1,%2)").arg(x).arg(y);
        sendQtMouseClick(win,pos);
        return true;
    };
    const auto placement = [&](const QString& ref) -> QVariantMap {
        for (const auto& p : layoutParts())
            if (p.toMap().value("ref").toString()==ref) return p.toMap();
        return {};
    };
    const auto footprint = [&](const QString& ref,double x,double y) {
        const auto n=layoutParts().size();
        if (!click("pcbPart_"+ref) || !boardClick(x,y)) return false;
        const auto placedAt=placement(ref);
        return layoutParts().size()==n+1 && !placedAt.isEmpty() &&
            std::abs(placedAt.value("x").toDouble()-x)<.51 &&
            std::abs(placedAt.value("y").toDouble()-y)<.51 &&
            placedAt.value("turn").toInt()==0;
    };
    const bool footprints=footprint("V1",37.,38.) && footprint("R1",15.,12.) && footprint("R2",57.,12.) &&
        review().value("ok").toBool() && review().value("unplaced").toInt()==0 &&
        review().value("unrouted").toInt()==3 && !review().value("ready").toBool() && !enabled("pcbExport");
    if (!check("ref_place_pcb",footprints,"Three hand-placed footprints with three unmade connections; export unavailable",
            "14-huellas-sin-cobre")) return;
    const auto beforeTurn=layoutParts();
    const bool turned=click("pcbRotate") && placement("R2").value("turn").toInt()!=0;
    const auto afterTurn=layoutParts();
    const bool rotation=turned && click("pcbUndo") && layoutParts()==beforeTurn && click("pcbRedo") &&
        layoutParts()==afterTurn && click("pcbUndo") && layoutParts()==beforeTurn && tracks().isEmpty();
    if (!check("ref_pcb_history",rotation,"Rotate R2, undo, redo, undo. All other placements and the copper remain untouched")) return;
    const auto tapPad = [&](const QString& key) {
        lastAction="pad "+key;
        QVariant xy;
        if (!pcb || !QMetaObject::invokeMethod(pcb,"padPoint",Q_RETURN_ARG(QVariant,xy),Q_ARG(QVariant,QVariant(key))))
            return false;
        const auto value=plain(xy);
        if (value.canConvert<QPointF>()) return boardClick(value.toPointF().x(),value.toPointF().y());
        const auto point=value.toMap();
        if (!point.contains("x") || !point.contains("y")) return false;
        return boardClick(point.value("x").toDouble(),point.value("y").toDouble());
    };
    const auto route = [&](const QString& a,const QString& b,int n) {
        if (!tapPad(a) || !tapPad(b)) return false;
        const auto copper=tracks();
        if (copper.size()!=n) return false;
        const auto latest=copper.constLast().toMap();
        return latest.value("from").toString()==a && latest.value("to").toString()==b &&
            !latest.value("layer").toString().isEmpty() && latest.value("width").toDouble()>0 &&
            review().value("unrouted").toInt()==3-n;
    };
    const bool wrongNet=click("pcbRoute") && tapPad("V1.1") && tapPad("R1.2") && tracks().isEmpty() &&
        pcbProp("warning").toBool() && pcbProp("message").toString().contains("R1.2") &&
        pcbProp("message").toString().contains("V1.1") && !enabled("pcbExport") &&
        pcbProp("startPad").toString()=="V1.1";
    check("ref_bad_trace",wrongNet,"Reject pads from different nets, show both endpoints, retain start pad",
          "14b-red-incorrecta");
    // Alternate elbows are committed by pointer taps on pads. Examine the
    // resulting copper, not a preview helper. Undo must revert geometry and
    // connectivity atomically, leaving routing active for the next attempt.
    const auto straightBase=design();
    const auto elbow = [&](const QString& a,const QString& b,int style,bool flipped,double x,double y) {
        if (!pcbProp("routing").toBool() || pcbProp("bendStyle").toInt()!=style ||
            pcbProp("bendFlipped").toBool()!=flipped || !route(a,b,1)) return false;
        const auto bends=tracks().constFirst().toMap().value("bends").toList();
        if (bends.size()!=1) return false;
        const auto pt=bends.constFirst().toMap();
        return std::abs(pt.value("x").toDouble()-x)<1.e-6 && std::abs(pt.value("y").toDouble()-y)<1.e-6 &&
            pads()==nets && review().value("issues").toList().isEmpty() && !enabled("pcbExport");
    };
    const auto undoElbow = [&]() {
        return !tracks().isEmpty() && click("pcbUndo") && design()==straightBase && pads()==nets &&
            pcbProp("routing").toBool() && review().value("unrouted").toInt()==3;
    };
    const bool path45=click("pcbMove") && click("pcbRoute") && click("pcb45") &&
        elbow("V1.1","R1.1",1,false,37.,34.);
    check("ref_pcb_45",path45,"V1.1 to R1.1: vertical then 45 degrees via (37,34) mm","14c-trazo-45");
    const bool pathFlipped=undoElbow() && click("pcbBendFlip") && elbow("V1.1","R1.1",1,true,15.,16.);
    check("ref_pcb_45_flip",pathFlipped,"Undo, flip, same endpoints, 45 degrees then vertical via (15,16) mm",
          "14d-trazo-45-invertido");
    const bool path90=undoElbow() && click("pcb90") && elbow("R2.2","V1.2",2,true,59.54,38.);
    check("ref_pcb_90",path90,"Undo, orthogonal route R2.2 to V1.2 via (59.54,38) mm","14e-trazo-90");
    const bool restoredFree=undoElbow() && click("pcbFree") && pcbProp("bendStyle").toInt()==0 &&
        state()==physical && preserved();
    check("ref_pcb_free",restoredFree,"Undo restores all three airwires, then switch to free routing");

    // One action joins equal nets but one segment crosses a foreign pad.
    // The violation must point to the pad, not just repeat the two net names.
    const auto padConflict=[](const QVariantMap& location) {
        return location.value("kind").toString()=="track-pad" &&
            location.value("from").toString()=="V1.1" && location.value("to").toString()=="R1.1" &&
            location.value("pad").toString()=="R1.2" && location.value("layer").toString()=="F.Cu" &&
            location.value("track",-1).toInt()==0 &&
            std::abs(location.value("x").toDouble()-17.54)<1.e-6 && std::abs(location.value("y").toDouble()-12.)<1.e-6;
    };
    const bool crosses=restoredFree && tapPad("V1.1") && boardClick(30.,12.) && tapPad("R1.1") &&
        tracks().size()==1 && !review().value("issues").toList().isEmpty() &&
        !review().value("ready").toBool() && !enabled("pcbExport") &&
        padConflict(review().value("locations").toList().value(0).toMap());
    const auto badCopper=design();
    const auto pastCopper=pcbProp("history"),futureCopper=pcbProp("future");
    const auto wasDirty=pcbProp("dirty");
    const bool openedIssues=crosses && click("pcbShowIssues") && until([&]{
        auto* list=item("pcbIssuesView");
        auto* row=item("pcbLocateIssue0");
        if (!list || !list->hasFocus() || list->property("currentIndex").toInt()!=0 || !enabled("pcbLocateIssue0") ||
            !validPoint(row,itemCenter("pcbLocateIssue0"))) return false;
        auto* a=QAccessible::queryAccessibleInterface(row);
        return a && a->isValid() && !a->text(QAccessible::Name).trimmed().isEmpty() &&
            a->text(QAccessible::Description).contains("F.Cu");
    });
    check("ref_pcb_violation_location",openedIssues,
          "V1.1 and R1.1 are the same net, but the track crosses R1.2 (17.54, 12 mm)","14f-aviso-de-cobre");
    if (openedIssues) {
        lastAction="Enter in pcbIssuesView";
        QKeyEvent down(QEvent::KeyPress,Qt::Key_Return,Qt::NoModifier),up(QEvent::KeyRelease,Qt::Key_Return,Qt::NoModifier);
        QCoreApplication::sendEvent(item("pcbIssuesView"),&down);
        if (auto *view=item("pcbIssuesView")) QCoreApplication::sendEvent(view,&up);
        else QCoreApplication::sendEvent(win,&up);
    }
    const bool goToPad=openedIssues && until([&] {
        auto* canvas=item("pcbBoard");
        if (item("pcbIssuesView") || !canvas || !canvas->hasFocus() || pcbProp("zoom").toDouble()<2. ||
            !padConflict(pcbProp("issueFocus").toMap())) return false;
        const auto scale=pcbProp("scaleMm").toDouble();
        const QPointF mark(pcbProp("leftMm").toDouble()+17.54*scale,pcbProp("topMm").toDouble()+12.*scale);
        return scale>0 && QLineF(mark,QPointF(canvas->width()/2,canvas->height()/2)).length()<2.;
    }) && design()==badCopper && pcbProp("history")==pastCopper && pcbProp("future")==futureCopper &&
        wasDirty.isValid() && pcbProp("dirty")==wasDirty &&
        pads()==nets && state()==physical && preserved() && !enabled("pcbExport");
    check("ref_pcb_violation_focus",goToPad,QString("Locate R1.2, zoom %1, no route, pad or undo-stack edit")
        .arg(pcbProp("zoom").toDouble()),"14g-ir-al-pad");
    const bool conflictUndo=click("pcbUndo") && click("pcbFit") && design()==straightBase && pads()==nets &&
        tracks().isEmpty() && review().value("issues").toList().isEmpty() && pcbProp("zoom").toDouble()==1. &&
        review().value("unrouted").toInt()==3 && !enabled("pcbExport") && state()==physical;
    if (!check("ref_pcb_violation_undo",conflictUndo,"Undo removes the sole collision and returns to the same three unrouted nets")) return;
    const bool routed=design()==straightBase && click("pcbMove") && click("pcbRoute") &&
        route("V1.1","R1.1",1) && route("R1.2","R2.1",2) &&
        route("R2.2","V1.2",3) && review().value("ready").toBool() && enabled("pcbExport") &&
        [&] {for (const auto& track : tracks()) if (!track.toMap().value("bends").toList().isEmpty()) return false;
             return true;}();
    if (!check("ref_route",routed,"Six pad clicks; 3/3 nets routed; export enabled only when ready",
               "15-placa-trazada")) return;
    check("ref_pcb_mechanical_scope",mounting(1,1),"All tracks connected; only one of three packages has a verified mechanical profile: "+textOf("pcbMounting"));
    const auto full=design();
    {
        // A17: run the actual popup, layer check box and keyboard locator.
        // Neither an inspection nor an empty query may create an undo step.
        const auto past=pcbProp("history"), next=pcbProp("future"), dirty=pcbProp("dirty");
        const auto picked=pcbProp("selected"), selectedTrack=pcbProp("selectedTrace"), routeMode=pcbProp("routing");
        const auto originalReview=review();
        const int originalFace=pcbProp("face").toInt();
        const auto intact=[&]() {
            return design()==full && pads()==nets && review()==originalReview &&
                pcbProp("history")==past && pcbProp("future")==next && pcbProp("dirty")==dirty &&
                pcbProp("face").toInt()==originalFace && pcbProp("selected")==picked &&
                pcbProp("selectedTrace")==selectedTrack && pcbProp("routing")==routeMode &&
                pcbProp("showFront").toBool() && pcbProp("showBack").toBool() &&
                enabled("pcbExport") && state()==physical && preserved();
        };
        const auto results=[&](int count) {
            return until([&] {
                auto* list=item("pcbFilterResults");
                return list && list->property("count").toInt()==count &&
                    (count ? validPoint(item("pcbFilterRow0"),itemCenter("pcbFilterRow0"))
                           : textOf("pcbFilterSummary").contains("Sin coincidencias"));
            });
        };
        const auto keyOn=[&](const QString& name,int key,Qt::KeyboardModifiers mods) {
            auto* control=item(name);
            if (!control || !control->hasFocus()) return false;
            lastAction=name+"/key";
            QKeyEvent keyDown(QEvent::KeyPress,key,mods),keyUp(QEvent::KeyRelease,key,mods);
            QCoreApplication::sendEvent(control,&keyDown);
            QCoreApplication::sendEvent(win,&keyUp);
            return true;
        };
        const auto midNet=nets.value("R1.2");
        const bool opened=accessibleButton("pcbFilter") && click("pcbFilter") && results(9);
        const bool combined=opened && click("pcbFilterTracks") && results(3) &&
            enter("pcbFilterNet",midNet+"_") && results(0) &&
            enter("pcbFilterNet",midNet) && results(1) && click("pcbFilterBack") && results(0) &&
            click("pcbFilterPads") && results(2) && click("pcbFilterFront") && results(2) &&
            click("pcbFilterTracks") && results(1) && textOf("pcbFilterRow0").contains("F.Cu") &&
            textOf("pcbFilterRow0").contains("R1.2") && textOf("pcbFilterRow0").contains("R2.1");
        check("ref_pcb_filter",combined,"6 pads + 3 tracks; net "+midNet+" has two through pads, one front track and no back track",
              "15a-filtro-cobre");
        const bool located=combined && click("pcbFilterNet") && keyOn("pcbFilterNet",Qt::Key_Down,Qt::NoModifier) &&
            keyOn("pcbFilterResults",Qt::Key_Return,Qt::NoModifier) && until([&] {
                const auto mark=pcbProp("issueFocus").toMap();
                auto* canvas=item("pcbBoard");
                if (!canvas || !canvas->hasFocus() || item("pcbFilterResults") ||
                    mark.value("kind").toString()!="filter" || mark.value("net").toString()!=midNet ||
                    mark.value("track",-1).toInt()!=1 || mark.value("layer").toString()!="F.Cu" ||
                    std::abs(mark.value("x").toDouble()-37.27)>1.e-6 ||
                    std::abs(mark.value("y").toDouble()-12.)>1.e-6) return false;
                const double scale=pcbProp("scaleMm").toDouble();
                const QPointF centre(pcbProp("leftMm").toDouble()+37.27*scale,pcbProp("topMm").toDouble()+12.*scale);
                return QLineF(centre,QPointF(canvas->width()/2,canvas->height()/2)).length()<2.;
            }) && intact();
        check("ref_pcb_filter_focus",located,"Down + Enter centres actual copper, not a design-rule error; active face, undo history and routing preserved",
              "15b-localizar-pista");
        const bool cleared=located && keyOn("pcbBoard",Qt::Key_F,Qt::ControlModifier) && results(9) &&
            click("pcbFilterTracks") && results(3) && click("pcbFilterClear") && results(9) &&
            click("pcbFilterClose") && click("pcbFit") && !pcbProp("filterActive").toBool() && intact();
        const bool hidden=cleared && click("pcb_showFront") && !pcbProp("showFront").toBool() &&
            click("pcbFilter") && results(6) && !enabled("pcbFilterFront") &&
            click("pcbFilterTracks") && results(0) && !pcbProp("showFront").toBool();
        if (item("pcbFilterClose")) click("pcbFilterClose");
        if (!pcbProp("showFront").toBool()) click("pcb_showFront");
        check("ref_pcb_filter_visibility",hidden && intact(),"Ctrl+F, clear and fit; hiding F.Cu leaves six through pads, zero tracks and does not switch the routing face");
    }
    const bool history=click("pcbUndo") && tracks().size()==2 && !enabled("pcbExport") &&
        review().value("unrouted").toInt()==1 && click("pcbRedo") && design()==full && enabled("pcbExport");
    if (!check("ref_track_undo",history,"Undo removes the last copper link and blocks export; redo restores exact design")) return;

    // These last checks are C++ bridge contracts. They do not exercise native
    // file pickers, KiCad itself, manufacturing rules or an actual board.
    const auto prefix=QDir(uiTestDir).absoluteFilePath("pcb-"+QUuid::createUuid().toString(QUuid::WithoutBraces));
    const QString work=prefix+".tecpcb", output=prefix+".kicad_pcb", rejected=prefix+"-incomplete.kicad_pcb";
    auto broken=full;
    auto fewer=tracks();
    fewer.removeLast();
    broken["tracks"]=fewer;
    const bool guarded=!QFileInfo::exists(rejected) && !bridge.savePcbDesign(rejected,broken) &&
        !QFileInfo::exists(rejected) && design()==full;
    check("ref_backend_reject",guarded,"Bridge: missing copper segment cannot create a KiCad file");
    const bool saved=!QFileInfo::exists(work) && bridge.savePcbDesign(work,full);
    const auto loaded=saved ? bridge.loadPcbDesign(work) : QVariantMap{};
    const bool roundtrip=saved && loaded.value("ok").toBool() &&
        loaded.value("review").toMap().value("ready").toBool() &&
        QJsonObject::fromVariantMap(loaded.value("design").toMap())==QJsonObject::fromVariantMap(full);
    check("ref_backend_roundtrip",roundtrip,"Bridge: save and reload entire EL2110-PCB document: "+work);
    QFile f(output);
    const bool exported=!f.exists() && bridge.savePcbDesign(output,full) && f.open(QIODevice::ReadOnly);
    const auto bytes=exported ? f.readAll() : QByteArray{};
    const bool content=bytes.contains("(kicad_pcb") && bytes.count("(footprint ")==3 &&
        bytes.count("(pad ")>=6 && bytes.count("(segment ")>=3 &&
        bytes.contains("\"R1\"") && bytes.contains("\"R2\"") && bytes.contains("\"V1\"");
    check("ref_backend_export",exported && content,"Bridge: KiCad file, 3 footprints, pads and copper: "+output);
    // Independent v1 fixture: both legacy MOSFET labels, one wired source and
    // actual copper. Reopening the same layout must not revalidate changed pins.
    {
        QTemporaryDir legacyPcb;
        auto mosBench=lab::makePresetBench(12);
        mosBench.psu.on=false;
        mosBench.psu.voltage=5.;
        mosBench.psu.ilimit=.2;
        lab::BenchComp n,p;
        n.id="Q8"; n.kind="NMOS"; n.a="H:4:6"; n.b="H:4:7"; n.c="H:4:8";
        p.id="Q2"; p.kind="PMOS"; p.a="H:4:10"; p.b="H:4:11"; p.c="H:4:12";
        mosBench.comps={n,p};
        mosBench.wires={{"W1","PSU_CH1_POS","H:3:6",0},{"W2","PSU_CH1_NEG","H:3:8",1}};
        const QString fp=QStringLiteral("Package_TO_SOT_THT:TO-220-3_Vertical");
        const std::map<std::string,std::string> fps{{"Q8",fp.toStdString()},{"Q2",fp.toStdString()}};
        lab3d::LabBridge pcbFixture;
        const auto write=[&](const QString& path,const QByteArray& data) {
            QFile file(path);
            return file.open(QIODevice::WriteOnly) && file.write(data)==data.size() && file.flush();
        };
        const auto openBench=[&](const QString& name) {
            const auto path=legacyPcb.filePath(name);
            return legacyPcb.isValid() &&
                write(path,QByteArray::fromStdString(lab::benchStateToJson(mosBench))) &&
                pcbFixture.loadJson(path) &&
                pcbFixture.setInstanceFootprint("Q8",fp) && pcbFixture.setInstanceFootprint("Q2",fp);
        };
        const bool loadedBench=openBench("legacy-source.json");
        QJsonArray v1Parts;
        const auto parts=lab::schematics::describeBenchPcb(mosBench,fps);
        const auto oldValue=[](const auto& part) {
            if (part.id=="Q8") return QStringLiteral("2N7000");
            if (part.id=="Q2") return QStringLiteral("BS250");
            return QString::fromStdString(part.value);
        };
        for (const auto& part : parts) {
            QJsonArray pins;
            for (const auto& pin : part.pads) {
                pins.append(QJsonObject{{"number",QString::fromStdString(pin.number)},{"role",QString::fromStdString(pin.role)},
                    {"key",QString::fromStdString(part.ref+"."+pin.number)},{"net",QString::fromStdString(pin.net)},
                    {"endpoint",QString::fromStdString(pin.endpoint)}});
            }
            v1Parts.append(QJsonObject{{"ref",QString::fromStdString(part.ref)},{"id",QString::fromStdString(part.id)},
                {"kind",QString::fromStdString(part.kind)},{"value",oldValue(part)},{"footprint",QString::fromStdString(part.footprint)},
                {"source",part.source},{"pitch",2.54},{"padWidth",part.source ? 1.6 : 1.905},{"padHeight",part.source ? 1.6 : 2.},
                {"pads",pins}});
        }
        const QJsonArray v1Exact{QJsonArray{n.nominal,n.param2,n.ratingA,n.ratingV,QString{}},
            QJsonArray{p.nominal,p.param2,p.ratingA,p.ratingV,QString{}},
            QJsonArray{mosBench.psu.voltage,mosBench.psu.ilimit}};
        const auto bytes=QJsonDocument(QJsonArray{"bench",v1Parts,v1Exact}).toJson(QJsonDocument::Compact);
        const auto revision=QString::fromLatin1(QCryptographicHash::hash(bytes,QCryptographicHash::Sha256).toHex());
        const QJsonArray poses{QJsonObject{{"ref","Q8"},{"x",17},{"y",15},{"turn",0}},
            QJsonObject{{"ref","V1"},{"x",17},{"y",30},{"turn",0}}};
        const QJsonArray copper{QJsonObject{{"from","Q8.1"},{"to","V1.1"},{"layer","F.Cu"},{"width",.3},
            {"bends",QJsonArray{}}}};
        const QJsonObject legacyDesign{{"source","bench"},{"revision",revision},{"width",80},{"height",50},
            {"placements",poses},{"tracks",copper}};
        const auto oldFile=legacyPcb.filePath("legacy-mos.tecpcb");
        const auto oldBytes=QJsonDocument(QJsonObject{{"format","EL2110-PCB"},{"version",1},{"design",legacyDesign}}).toJson();
        const bool written=loadedBench && write(oldFile,oldBytes);
        const auto oldLoaded=written ? pcbFixture.loadPcbDesign(oldFile) : QVariantMap{};
        const auto shown=oldLoaded.value("parts").toList();
        const bool legacy=parts.size()==3 && oldLoaded.value("ok").toBool() &&
            QJsonObject::fromVariantMap(oldLoaded.value("design").toMap())==legacyDesign && shown.size()==3 &&
            shown.at(0).toMap().value("kind").toString()=="PSU_CH1" &&
            shown.at(1).toMap().value("value").toString()=="NMOS" && shown.at(2).toMap().value("value").toString()=="PMOS";
        check("ref_pcb_mos_v1",legacy,"Legacy 2N7000/BS250 fingerprint reopens with generic labels and unchanged copper");
        mosBench.comps[0].subtype="IRF540N";
        const bool named=written && openBench("named-source.json");
        const auto current=named ? pcbFixture.pcbDesignSource() : QVariantMap{};
        const auto stale=named ? pcbFixture.loadPcbDesign(oldFile) : QVariantMap{};
        QFile unchanged(oldFile);
        check("ref_pcb_mos_v1_pinout",legacy && current.value("ok").toBool() &&
            current.value("revision").toString()!=revision && !stale.value("ok").toBool() &&
            !stale.value("error").toString().isEmpty() &&
            unchanged.open(QIODevice::ReadOnly) && unchanged.readAll()==oldBytes,
            "Choosing an explicit compatible-package IRF540N changes the pinout: old copper is rejected and the draft file is unchanged");
    }
    // The independent manual bench has R1 and R2, not the source drawn in
    // the draft. Review a real destructive copper diff before applying it.
    const auto ecoOldParts=pcbProp("parts");
    const auto ecoHistory=pcbProp("history"),ecoFuture=pcbProp("future"),ecoDirty=pcbProp("dirty");
    const auto ecoOriginal=[&]() {
        return design()==full && pcbProp("parts")==ecoOldParts && pads()==nets &&
            state()==physical && preserved();
    };
    const auto ecoUnchanged=[&]() {
        return ecoOriginal() && pcbProp("history")==ecoHistory && pcbProp("future")==ecoFuture &&
            pcbProp("dirty")==ecoDirty;
    };
    const auto ecoPair=[](const QVariantList& lines,const char* from,const char* to) {
        int found=0;
        for (const auto& raw:lines) {
            const auto line=raw.toMap();
            if (line.value("from").toString()==from && line.value("to").toString()==to &&
                line.value("layer").toString()=="F.Cu") ++found;
        }
        return found==1;
    };
    const auto ecoPreview=[&](bool validated) {
        const auto changes=pcbProp("pendingChanges").toMap();
        const auto gone=changes.value("removed").toList();
        const auto drops=changes.value("dropped").toList();
        const auto kept=changes.value("kept").toList();
        auto* list=item("pcbChangesView");
        auto* commit=item("pcbChangesApply");
        return list && list->property("count").toInt()>=3 && commit &&
            commit->isEnabled()==validated && (!validated || validPoint(commit,itemCenter("pcbChangesApply"))) &&
            changes.value("source").toString()=="bench" && changes.contains("validated") &&
            changes.value("validated").toBool()==validated && gone.size()==1 &&
            gone.first().toString()=="V1" && drops.size()==2 && kept.size()==1 &&
            ecoPair(drops,"V1.1","R1.1") && ecoPair(drops,"R2.2","V1.2") &&
            ecoPair(kept,"R1.2","R2.1") && ecoUnchanged();
    };
    const bool ecoOpen=click("pcbFromBoard") && until([&]{return ecoPreview(false);});
    if (!check("ref_eco_preview",ecoOpen,
          "Compare before replacing: remove only V1 and both V1 tracks; retain R1.2 to R2.1. Apply initially blocked",
          "15a-revisar-cambios")) return;
    const bool ecoCancel=click("pcbChangesCancel") && until([&]{return !item("pcbChangesView");}) &&
        ecoUnchanged() && review().value("ready").toBool() && enabled("pcbExport");
    if (!check("ref_eco_cancel",ecoCancel,"Cancel leaves pads, tracks, both histories, dirty flag, draft and bench unchanged")) return;
    const bool ecoCheck=click("pcbFromBoard") && until([&]{return ecoPreview(false);}) &&
        click("pcbChangesValidate") && until([&]{return ecoPreview(true);});
    if (!check("ref_eco_validate",ecoCheck,
          "Explicit validation enables Apply without importing, rerouting or editing revision","15b-validar-cambios")) return;
    const bool ecoApply=click("pcbChangesApply") && until([&]{return !item("pcbChangesView") &&
        design().value("source").toString()=="bench";}) && layoutParts().size()==2 &&
        tracks().size()==1 && ecoPair(tracks(),"R1.2","R2.1") && benchNets() &&
        !pads().contains("V1.1") && !pads().contains("V1.2") &&
        pcbProp("history").toList().size()==ecoHistory.toList().size()+1 &&
        pcbProp("future").toList().isEmpty() && state()==physical && preserved();
    check("ref_eco_apply",ecoApply,"Apply once: only R1 and R2, their four pads and shared track survive",
          "15c-solo-pista-comun");
    const bool ecoUndo=click("pcbUndo") && ecoOriginal() && pcbProp("history")==ecoHistory &&
        review().value("ready").toBool() && enabled("pcbExport");
    if (!check("ref_eco_undo",ecoUndo,"One Undo restores V1, both dropped copper paths, net names and exportability")) return;
    const bool dismissed=click("pcbClose") && until([&]{return !item("pcbBoard");}) &&
        (!item("edBoard") || (click("edCancel") && until([&]{return !item("edBoard");}))) &&
        (!win->property("schematicPanelOpen").toBool() || click("btnSchematicPanel"));
    if (!check("ref_views_restored",dismissed && state()==physical && preserved(),
          "Separate PCB, drawing and manual sockets survive switching views with no implicit rebuild",
          "16-regreso-a-la-mesa")) return;
    // Complete the same 5 V divider *by hand*, without a fixture or assigning
    // directly to the bridge. CH1 in the independent draft is not a cable.
    const bool connected=sourceLead(true) && sourceLead(false) && bench.wires.size()==2 &&
        !bridge.psuOn() && bridge.psuVoltage()==5.0 && preserved();
    if (!check("ref_source",connected,"Both CH1 terminals wired via Parts to a19 and a35; output still OFF",
               "17-fuente-manual")) return;
    const auto voltage = [&](double v) {
        const auto& dc=bridge.output().dc;
        return bridge.psuOn() && dc.ok && dc.converged && bridge.nodeMidLabel()=="H:4:26" &&
            std::isfinite(bridge.nodeMidVoltage()) && std::abs(bridge.nodeMidVoltage()-v)<.01;
    };
    const auto currentOk = [&]() {
        const auto& currents=bridge.output().dc.currents;
        const auto r1Current=currents.find("R1"),r2Current=currents.find("R2");
        // Positive current from a to b in BOTH manually oriented parts:
        // I = 5 V / (1000 ohm + 1000 ohm), with no voltmeter attached.
        return r1Current!=currents.end() && r2Current!=currents.end() &&
            std::abs(r1Current->second-.0025)<1.e-5 && std::abs(r2Current->second-.0025)<1.e-5 &&
            std::abs(r1Current->second-r2Current->second)<1.e-8;
    };
    const auto measurement = [&]() {
        const auto current = [&](const char* ref) {
            const auto& currents=bridge.output().dc.currents;
            const auto it=currents.find(ref);
            return it==currents.end() ? QStringLiteral("open") : QString::number(it->second*1000.,'g',8)+" mA";
        };
        return "Solver V("+bridge.nodeMidLabel()+") = "+QString::number(bridge.nodeMidVoltage(),'g',10)+
            " V; I(R1)="+current("R1")+"; I(R2)="+current("R2")+"; no DMM attached";
    };
    const bool powered=click("camera:GPE-2323") && until([&]{
        return debugPickAt(win,projectControl(win,"GPE_BTN_OUTPUT"))=="GPE_BTN_OUTPUT";
    }) && hit("GPE_BTN_OUTPUT") && voltage(2.5) && currentOk();
    if (!check("ref_divider",powered,measurement()+"; expected 2.5 V","18-salida-5v")) return;
    const auto assembled=state();
    // Probe the manually mounted resistor via the visible schematic, not
    // a voltmeter or the independent editor. Check the source and signs in
    // the labels, not just the existence of numeric properties in the bridge.
    const auto assembledRevision=bridge.schematicBenchRevision();
    const auto untouched=[&]{
        return assembled==state() && assembledRevision==bridge.schematicBenchRevision() && preserved();
    };
    const auto probe=[&]{ return bridge.schematicSelection().value("dcProbe").toMap(); };
    const auto dcLabels=[&]{
        return textOf("schDcOrigin")+" / "+textOf("schDcVoltage")+" / "+textOf("schDcCurrent")+
               " / "+textOf("schDcPower")+" / "+textOf("schDcReason");
    };
    const auto dcMatches=[&](bool inverted) {
        const auto data=probe();
        const double i=5./(1000.+1000.+.05);
        const auto number=[&](const char* field,double expected) {
            bool ok=false;
            const double actual=data.value(field).toDouble(&ok);
            return ok && std::isfinite(actual) && std::abs(actual-expected)<std::abs(expected)*1e-6;
        };
        const auto label=[&](const char* name) {
            return textOf(name).replace(".",",").replace("−","-").simplified();
        };
        return bridge.selectedCompId()=="R2" && data.value("available").toBool() &&
            data.value("staticAtZero").metaType()==QMetaType::fromType<bool>() &&
            !data.value("staticAtZero").toBool() && data.value("origin").toString()==label("schDcOrigin") &&
            !data.value("description").toString().trimmed().isEmpty() &&
            data.value("reason").toString().isEmpty() && !data.value("nodeA").toString().isEmpty() &&
            !data.value("nodeB").toString().isEmpty() && data.value("nodeA")!=data.value("nodeB") &&
            number("vAB",i*1000.) && number("iAB",i) && number("pAbsorbed",i*i*1000.) &&
            label("schDcOrigin")=="Calculado: punto de operación CC" && !item("schDcReason") &&
            label("schDcVoltage")== (inverted ? "V(B) - V(A): -2,4999 V" : "V(A) - V(B): +2,4999 V") &&
            label("schDcCurrent")== (inverted ? "I(B → A): -2,4999 mA" : "I(A → B): +2,4999 mA") &&
            label("schDcPower")=="Potencia absorbida: +6,2497 mW";
    };
    // Navigate the actual ScrollView by wheel. A child can be 'visible'
    // in Qt and still be clipped to the bottom of its parent.
    const auto revealProbe=[&](bool unavailable=false) {
        auto* pane=item("schDetails");
        if (!pane) return false;
        const QStringList rows=unavailable ? QStringList{"schDcOrigin","schDcReason"} :
            QStringList{"schDcOrigin","schDcVoltage","schDcCurrent","schDcPower","schDcReverse"};
        for (int step=0;step<10;++step) {
            const auto viewport=pane->mapRectToScene(pane->boundingRect()).adjusted(-1,-1,1,1);
            QRectF group;
            for (const auto& row:rows) {
                auto* field=item(row);
                if (!field || field->width()<=0 || field->height()<=0 ||
                    field->property("contentWidth").toDouble()>field->width()+1 ||
                    field->property("contentHeight").toDouble()>field->height()+1) return false;
                group=group.united(field->mapRectToScene(field->boundingRect()));
            }
            if (viewport.contains(group))
                return unavailable || accessibleButton("schDcReverse");
            if (group.height()>viewport.height() || group.width()>viewport.width()) return false;
            sendQtMouseWheel(win,QPointF(viewport.left()+12,viewport.center().y()),
                             group.bottom()>viewport.bottom() ? -120 : 120);
            waitRenderedFrames(win,3);
        }
        return false;
    };
    const auto pressSpace=[&](const QString& name) {
        lastAction=name;
        auto* target=item(name);
        if (!target || !target->activeFocusOnTab() || !validPoint(target,itemCenter(name))) return false;
        auto* info=QAccessible::queryAccessibleInterface(target);
        if (!info || info->role()!=QAccessible::Button || info->text(QAccessible::Name).isEmpty()) return false;
        auto* before=QGuiApplication::focusWindow();
        target->forceActiveFocus(Qt::TabFocusReason);
        if (!target->hasFocus() || (win->activeFocusItem() && win->activeFocusItem()!=target)) return false;
        const bool local=!target->hasActiveFocus();
        QObject* receiver=local ? static_cast<QObject*>(target) : static_cast<QObject*>(win);
        QKeyEvent down(QEvent::KeyPress,Qt::Key_Space,Qt::NoModifier," ");
        QKeyEvent up(QEvent::KeyRelease,Qt::Key_Space,Qt::NoModifier," ");
        QCoreApplication::sendEvent(receiver,&down);
        // Repeater may be rebuilt as a consequence of selecting a part.
        if (!local || (item(name)==target && target->hasFocus())) QCoreApplication::sendEvent(receiver,&up);
        waitRenderedFrames(win,3);
        return before==QGuiApplication::focusWindow();
    };
    const bool dcPanel=click("camera:Protoboard") && click("btnSchematicPanel") &&
        until([&]{return item("schSymbol_R1") && item("schSymbol_R2");}) && click("schSymbol_R1") &&
        bridge.selectedCompId()=="R1" && until([&]{return item("schSymbol_R2")!=nullptr;}) &&
        pressSpace("schSymbol_R2") && until([&]{return bridge.selectedCompId()=="R2";});
    const bool dcShown=dcPanel && revealProbe() && dcMatches(false) && untouched();
    check("ref_dc_probe",dcShown,dcLabels()+"; solver CC, R2, A to B, no meter","18b-inspector-cc");
    const bool flipped=dcShown && pressSpace("schDcReverse") && dcMatches(true) && untouched();
    check("ref_dc_reverse",flipped,dcLabels()+"; inverted reference, unchanged power, bench and revision",
          "18c-referencia-invertida");
    const QSize originalSize=win->size();
    const bool wasDark=win->property("darkTheme").toBool();
    const auto persistence=prop("benchPreferences","persistent");
    bool compactProbe=false;
    if (flipped && persistence.isValid() && !persistence.toBool()) {
        win->setProperty("darkTheme",true);
        win->resize(960,720);
        waitRenderedFrames(win,5);
        compactProbe=win->size()==QSize(960,720) && win->property("darkTheme").toBool() &&
            revealProbe() && dcMatches(true) && item("schDcReverse")->hasFocus() && untouched();
    }
    check("ref_dc_compact",compactProbe,QString("%1x%2, isolated dark inspector with focus: ")
          .arg(win->width()).arg(win->height())+dcLabels(),"18d-inspector-oscuro");
    if (win->size()!=originalSize) win->resize(originalSize);
    if (win->property("darkTheme").toBool()!=wasDark) win->setProperty("darkTheme",wasDark);
    waitRenderedFrames(win,5);
    // Resize and wheel scrolling can leave the Flickable moving after
    // one frame in which the control just fits. The first press would
    // stop the flick instead of activating the button. No retry click.
    lastAction="schDetails: await stationary viewport";
    const bool revealed=flipped && revealProbe();
    auto* details=item("schDetails");
    auto* scroller=details ? details->property("contentItem").value<QObject*>() : nullptr;
    QElapsedTimer settled;
    QElapsedTimer settling;
    settling.start();
    double stableY=0.;
    QPointF stableCenter;
    int transitions=0;
    bool sawMotion=false;
    const auto stationary=[&]{
        auto* button=item("schDcReverse");
        const auto center=itemCenter("schDcReverse");
        const auto y=scroller->property("contentY").toDouble();
        const bool moving=scroller->property("moving").toBool() || scroller->property("flicking").toBool();
        sawMotion=sawMotion || moving;
        if (!settled.isValid() || moving || !validPoint(button,center) ||
            std::abs(y-stableY)>.05 || std::abs(center.y()-stableCenter.y())>.05 ||
            std::abs(center.x()-stableCenter.x())>.05) {
            stableY=y;
            stableCenter=center;
            ++transitions;
            settled.start();
            return false;
        }
        return settled.elapsed()>=120;
    };
    const bool stable=revealed && scroller && scroller->property("contentY").isValid() &&
        scroller->property("moving").isValid() && scroller->property("flicking").isValid() &&
        until(stationary);
    const auto focusBefore=item("schDcReverse") && item("schDcReverse")->hasFocus();
    const auto priorLabels=dcLabels();
    const auto waited=settling.elapsed();
    const bool dispatched=stable && click("schDcReverse");
    const bool signedBack=dcMatches(false);
    const bool intact=untouched();
    const auto afterCenter=itemCenter("schDcReverse");
    const auto focusAfter=item("schDcReverse") && item("schDcReverse")->hasFocus();
    const bool unflipped=dispatched && signedBack && intact;
    check("ref_dc_restore",unflipped,
          QString("Reveal=%1 stationary=%2 wait=%3ms motion=%4 changes=%5 click=%6 signed=%7 intact=%8")
              .arg(revealed).arg(stable).arg(waited).arg(sawMotion).arg(transitions).arg(dispatched).arg(signedBack).arg(intact)
          +QString(" center=(%1,%2)->(%3,%4) contentY=%5->%6 focus=%7->%8; ")
              .arg(stableCenter.x()).arg(stableCenter.y()).arg(afterCenter.x()).arg(afterCenter.y())
              .arg(stableY).arg(scroller ? scroller->property("contentY").toDouble() : -1.)
              .arg(focusBefore).arg(focusAfter)+priorLabels+" -> "+dcLabels());
    if (win->property("schematicPanelOpen").toBool() && !click("btnSchematicPanel")) return;
    const bool offContact=click("legTool") &&
        until([&]{return debugPickAt(win,projectHole(win,bridge,"H:2:34"))=="PB_SURFACE";}) &&
        selectSocket("H:2:34") && (bench.comps.back().pinBDisconnected || bench.comps.back().lifted=="b") &&
        !bridge.output().dc.currents.count("R2") && voltage(5.) && preserved();
    if (!check("ref_divider_open",offContact,measurement()+"; R2.B open: expected 5 V, not stale 2.5 V",
               "19-divisor-abierto")) return;
    const auto pickR2=[&]{
        return bridge.selectedCompId()=="R2" || (until([&]{return item("schSymbol_R2")!=nullptr;}) &&
            click("schSymbol_R2") && bridge.selectedCompId()=="R2");
    };
    const bool openPanel=click("btnSchematicPanel");
    const bool openProbe=openPanel && pickR2() && revealProbe(true);
    const auto missing=probe();
    const bool noNumbers=openProbe && missing.contains("available") && !missing.value("available").toBool() &&
        !missing.contains("vAB") && !missing.contains("iAB") && !missing.contains("pAbsorbed") &&
        textOf("schDcReason")=="La patilla B está abierta." && !item("schDcVoltage") && !item("schDcCurrent") &&
        !item("schDcPower") && !item("schDcReverse") && voltage(5.);
    check("ref_dc_open",noNumbers,dcLabels()+"; no stale values and no fake zero","19b-inspector-abierto");
    const bool repaired=openPanel && click("schUndo") && state()==assembled &&
        voltage(2.5) && currentOk() && preserved();
    if (!check("ref_divider_undo",repaired,measurement()+"; one undo restores hand-picked sockets and current",
               "20-divisor-restaurado")) return;
    const bool fixedProbe=pickR2() && revealProbe() && dcMatches(false) && state()==assembled && preserved();
    check("ref_dc_repaired",fixedProbe,dcLabels()+"; exact topology after one undo","20b-inspector-restaurado");
    const bool returned=click("btnSchematicPanel") && !win->property("schematicPanelOpen").toBool() &&
        bench.comps.size()==2 && bench.wires.size()==2 && !bench.comps.back().pinBDisconnected && bench.comps.back().lifted.empty() && preserved();
    check("ref_end",returned,"No hidden fixture, no auto-placement; final drawing + manually powered board intact");
    if (returned) {
        const auto beforeFrame=state();
        const auto tool=bridge.activeTool(), firstHole=bridge.pendingHoleA();
        const auto rev=bridge.schematicBenchRevision();
        const bool oldLens=win->property("orthographic").toBool();
        // Independent of the camera's world-axis fit box: use the manifest
        // axes and the two physical solids from blender/instruments.py.
        const auto boardPoint=[&](float x,float y,float z) {
            const auto& b=assets.breadboard;
            const auto p=b.pos + x*b.axisX + y*b.axisY + z*b.axisZ;
            QVariant xy;
            QMetaObject::invokeMethod(win,"projectWorldToViewport",Q_RETURN_ARG(QVariant,xy),
                Q_ARG(QVariant,double(p.x())),Q_ARG(QVariant,double(p.y())),Q_ARG(QVariant,double(p.z())));
            return parseXY(xy);
        };
        const auto contactField=[&] {
            const auto first=boardPoint(-.078f,-.054f,.0132f);
            QRectF box(first,first);
            for (const float x : {-.078f,.094f}) for (const float y : {-.054f,.054f}) {
                const auto p=boardPoint(x,y,.0132f);
                box.setCoords(std::min(box.left(),p.x()),std::min(box.top(),p.y()),
                              std::max(box.right(),p.x()),std::max(box.bottom(),p.y()));
            }
            return box;
        };
        const auto beforeField=contactField();
        const bool frame=click("boardMountFrame") && until([&]{
            return win->property("orthographic").toBool() && win->property("inspectionFace").toString()=="superior";
        });
        waitRenderedFrames(win,4);
        QVariant rect;
        QMetaObject::invokeMethod(win,"schematicViewportRect",Q_RETURN_ARG(QVariant,rect));
        const auto fields=rect.toString().split(',');
        const QRectF view(fields.value(0).toDouble(),fields.value(1).toDouble(),
                          fields.value(2).toDouble(),fields.value(3).toDouble());
        QRectF badge;
        if (auto* q=item("boardDrawingComparison")) badge=q->mapRectToScene(q->boundingRect());
        int inside=0;
        for (int j=0;j<8;++j) {
            const auto point=boardPoint(-.010f+((j&1)?.1075f:-.1075f),(j&2)?.0725f:-.0725f,
                                        (j&4)?.036f:0.f);
            if (view.adjusted(1,1,-1,-1).contains(point) && !badge.contains(point)) ++inside;
        }
        const auto afterField=contactField();
        const bool larger=beforeField.isValid() && afterField.isValid() &&
            afterField.width()*afterField.height() > beforeField.width()*beforeField.height();
        const double coverage=std::max(afterField.width()/.172*.215/std::max(1.,view.width()),
                                       afterField.height()/.108*.145/std::max(1.,view.height()));
        int pickable=0;
        for (const auto* hole : {"H:0:0","H:0:62","H:19:0","H:19:62"})
            if (debugPickAt(win,projectHole(win,bridge,hole))=="PB_SURFACE") ++pickable;
        check("ref_mount_frame",frame && inside==8 && view.isValid() && larger && pickable==4 &&
            coverage>=.89 && coverage<=.93 &&
            beforeFrame==state() && rev==bridge.schematicBenchRevision() && bridge.activeTool()==tool &&
            bridge.pendingHoleA()==firstHole && preserved() && currentOk(),
            QString("Top orthographic: %1/8 unclipped corners, %2/4 edge picks. Viewport %3; white field %4 x %5 -> %6 x %7 DIP, fit %8%. Tool %9, circuit, first pin and solver unchanged.")
                .arg(inside).arg(pickable).arg(rect.toString()).arg(beforeField.width()).arg(beforeField.height())
                .arg(afterField.width()).arg(afterField.height()).arg(coverage*100).arg(tool),
            "taller-02-encuadre-placa");
        // Restore projection for the following independent contact/pick suite.
        win->setProperty("orthographic",oldLens);
        setViewAndWait(win,"Protoboard");
    }
};
runReferenceWorkflow();
