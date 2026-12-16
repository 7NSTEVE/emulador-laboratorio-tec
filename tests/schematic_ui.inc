// Included only by lab_3d --ui-test <dir> --preset 12 --schematic-only.
// No external project, forged netlist, global cursor, physical instrument or
// saved user bench. Positive paths enter the same drawing tool as a user.
const auto runSchematicUi = [&]() {
	const auto id = QUuid::createUuid().toString(QUuid::WithoutBraces);
	const auto snapshot = [&]() { return lab::benchStateToJson(bridge.state()); };
	const auto clearInspect = [&]() {
		// Leave the scene controls alone: park the synthetic pointer on the
		// application chrome. No global movement and no click on a PCB hole.
		const QPointF p(2.,2.);
		QMouseEvent move(QEvent::MouseMove,p,p,win->mapToGlobal(p),Qt::NoButton,
						 Qt::NoButton,Qt::NoModifier,testDevice());
		QCoreApplication::sendEvent(win,&move);
		const auto selected = bridge.property("selectedCompId");
		if (!selected.isValid()) return false;
		if (!selected.toString().isEmpty() &&
			!bridge.setProperty("selectedCompId",QStringLiteral(""))) return false;
		waitRenderedFrames(win,2);
		return bridge.property("selectedCompId").toString().isEmpty();
	};
	const bool clearStart=clearInspect();
	addCheck("sch_selection_empty",clearStart,"No current component highlight or global mouse input");
	if (!clearStart) return;
	const auto original = snapshot();
	const auto meshesBefore = bridge.dynamicMeshes();
	const bool undoBefore = bridge.canUndo();
	const auto originalState = [&]() {
		return original == snapshot() && bridge.dynamicMeshes() == meshesBefore &&
			   bridge.canUndo() == undoBefore;
	};
	const auto isolated = [&]() {
		const auto& b = bridge.state();
		return !b.psu.on && !b.gen.on && !b.gen2.on &&
			b.scope.probe1 == "off" && b.scope.probe2 == "off" &&
			b.scope.tip1.empty() && b.scope.tip2.empty() && b.scope.gnd1.empty() &&
			b.scope.gnd2.empty() && b.dmm.probeR.empty() && b.dmm.probeB.empty();
	};
	const bool blank = isolated() && bridge.state().comps.empty() &&
					   bridge.state().wires.empty() && bridge.state().presetId == 12;
	addCheck("sch_starts_empty",blank,"Preset 12, blank components and wires; disconnected probes; outputs off");
	if (!blank) return;
	auto item = [&](const QString& name) -> QQuickItem* {
		QList<QQuickItem*> scan{win->contentItem()};
		while (!scan.isEmpty()) {
			QQuickItem* q = scan.takeLast();
			if (q->isVisible() && q->objectName()==name) return q;
			scan.append(q->childItems());
		}
		return nullptr;
	};
	const auto prop = [&](const char* key) -> QVariant {
		QObject* editor = win->findChild<QObject*>("schematicEditor");
		if (!editor) return {};
		const auto v = editor->property(key);
		return v.metaType() == QMetaType::fromType<QJSValue>() ? v.value<QJSValue>().toVariant() : v;
	};
	const auto enabled = [&](const QString& name) {
		auto* q=item(name);
		return q && q->isEnabled();
	};
	const auto click = [&](const QString& name) {
		if (!enabled(name) || !clickItem(name)) return false;
		waitRenderedFrames(win,1);
		return true;
	};
	// This small integration target reaches the same SVG, inspector, Qt Quick
	// 3D hit test and bench history as a user; no desktop focus is requested.
	if (cliArgs.contains("--live-sync-only")) {
		const auto typeLedEntry=[&](const QString& name,const QString& value) {
			auto* field=item(name);
			if (!field || !field->isEnabled() || field->window()!=win) return false;
			field->forceActiveFocus();
			const auto key=[&](int code, Qt::KeyboardModifiers mods, const QString& text) {
				QKeyEvent down(QEvent::KeyPress,code,mods,text), up(QEvent::KeyRelease,code,mods,text);
				QCoreApplication::sendEvent(field,&down); QCoreApplication::sendEvent(field,&up);
			};
			key(Qt::Key_A,Qt::ControlModifier,"a");
			for (const auto ch:value) key(ch.toUpper().unicode(),Qt::NoModifier,QString(ch));
			if (!field->property("dirty").toBool() || field->property("text").toString()!=value) return false;
			key(Qt::Key_Return,Qt::NoModifier,{});
			waitRenderedFrames(win,2);
			return true;
		};
		// EL2110 Guía 9, Fig. 1 and Table 2. Eight individual placements
		// and six jumpers on the existing empty bench; no Lab 9 fixture/load.
		const auto runLab9 = [&]() {
			bool placed = blank && bridge.tecLabId().isEmpty();
			const auto part = [&](const char* id, const char* kind, const char* a, const char* b,
								  double value, const char* c = "", double watts = .25, double amps = 1.) {
				placed &= bridge.upsertComponent(id,kind,a,b,value,0.,.2,0.,id,c,{},{},watts,amps,0.);
			};
			part("F1","FUSE","H:2:1","H:2:6",.05);
			part("S1","SW","H:3:6","H:3:11",.01);
			part("C1","C","H:1:11","H:5:11",10.e-6);
			part("R1","R","H:4:11","H:1:17",1000.);
			part("P1","POT","H:0:19","H:0:17",1000.,"H:0:18");
			part("C2","CP","H:3:17","H:3:19",1.e-6);
			part("R3","R","H:1:18","H:1:24",100.);
			part("LED_BLUE","LED","H:5:23","H:5:24",3.,"",.100,.020);
			placed &= bridge.upsertWire("W1","PSU_POS","H:0:1",0);
			placed &= bridge.upsertWire("W2","PSU_NEG","H:9:11",1);
			placed &= bridge.upsertWire("W3","H:8:11","H:8:24",1);
			placed &= bridge.upsertWire("W4","H:3:24","H:7:24",1);
			placed &= bridge.upsertWire("W5","H:2:19","H:2:24",1);
			placed &= bridge.upsertWire("W6","H:2:17","H:7:23",0);
			bridge.setPsuParams(true,12.,.5);
			bridge.setDmmMode("OHM");
			bridge.setDmmEndpoints("H:9:23","H:9:24");
			const auto topology = [&]() {
				QStringList pins;
				for (const auto& c : bridge.state().comps)
					pins << QString::fromStdString(c.id+"/"+c.kind+"/"+c.a+"/"+c.b+"/"+c.c);
				for (const auto& w : bridge.state().wires)
					pins << QString::fromStdString(w.id+"/"+w.a+"/"+w.b);
				return pins;
			};
			const auto wiring = topology();
			const auto openSwitch = [&]() {
				const auto& comps = bridge.state().comps;
				return std::any_of(comps.begin(),comps.end(),[](const auto& c) {
					return c.id=="S1" && c.kind=="SW" && c.param2==0.;
				});
			};
			const bool built = placed && bridge.state().comps.size()==8 && bridge.state().wires.size()==6 &&
				bridge.tecLabId().isEmpty() && openSwitch() && bridge.dmmMode()=="OHM" &&
				bridge.state().dmm.probeR=="H:9:23" && bridge.state().dmm.probeB=="H:9:24";
			addCheck("lab9_blank_figure1",built,"Eight placed parts and six hand-addressed jumpers; S1 open, no practice load");
			if (!built) return;
			const auto measure = [&](double expected) {
				const auto& out = bridge.output();
				return out.ok && !out.dmmMain.overload && std::isfinite(out.dmmMain.value) &&
					std::abs(out.dmmMain.value-expected)<.12 && bridge.dmmMode()=="OHM" &&
					openSwitch() && topology()==wiring && bridge.tecLabId().isEmpty();
			};
			// Independent Table 2 oracle: (1-x)*1000 + (1000*x || 100).
			constexpr double expected[] = {1000,950,866.666667,775,680,583.333333,
										   485.714286,387.5,288.888889,190,90.909091};
			QStringList readings;
			int passed=0;
			for (int i=0;i<=10;++i) {
				const bool set=bridge.setPotPosition("P1",double(i)/10.);
				passed += set && measure(expected[i]);
				readings << QString("%1%=%2 Ω").arg(i*10).arg(bridge.output().dmmMain.value,0,'f',5);
			}
			addCheck("lab9_table2_same_bench",passed==11,QString("%1/11, %2").arg(passed).arg(readings.join(" | ")));

			const bool ready=bridge.setPotPosition("P1",.7) && measure(387.5);
			const auto beforeEdit=snapshot();
			bridge.setSchematicPanelActive(true);
			bridge.setSelectedCompId("R3");
			const auto revBefore=bridge.schematicBenchRevision();
			const auto error=bridge.editSchematicNominal("R3",revBefore,QStringLiteral("150 Ω"));
			const bool edited=ready && error.isEmpty() && bridge.schematicBenchRevision()!=revBefore &&
				measure(300.+700.*150./850.) &&
				bridge.schematicSelection().value("valueText").toString().contains("150");
			addCheck("lab9_live_2d_value",edited,
				QString("Same R3 and contacts, 100→150 Ω at 70%: %1 Ω. %2").arg(bridge.output().dmmMain.value).arg(error));
			const bool undone=error.isEmpty() && bridge.undo() && snapshot()==beforeEdit && measure(387.5);
			addCheck("lab9_live_2d_undo",undone,QString("Restores exact physical state and %1 Ω").arg(bridge.output().dmmMain.value));

			if (!undone) return;
			const bool setup=bridge.upsertComponent("S1","SW","H:3:6","H:3:11",.01,0.,.2,0.,
				"S1",{},{},{},.25,1.,1.) && bridge.setPotPosition("P1",.6);
			bridge.setDmmMode("DCV");
			const auto diodeDiag=[&]() -> lab::CompDiag {
				for (const auto& d:bridge.output().compDiags) if (d.id=="LED_BLUE") return d;
				return {};
			};
			const auto beforeThreshold=snapshot();
			const auto beforeLight=diodeDiag();
			const bool panelOpen=win->property("schematicPanelOpen").toBool() || click("btnSchematicPanel");
			bridge.setSelectedCompId("LED_BLUE");
			waitRenderedFrames(win,2);
			const auto typeCurrent=[&](const QString& value) { return typeLedEntry("schLedOnCurrent",value); };
			const auto editRev=bridge.schematicBenchRevision();
			const bool rejects=setup && panelOpen && typeCurrent(QStringLiteral("4 V")) && item("schEditError") &&
				snapshot()==beforeThreshold && bridge.schematicBenchRevision()==editRev;
			addCheck("lab9_led_reject_wrong_unit",rejects,"Qt inspector refuses volts as LED on-current; no mutation");
			const bool typed=rejects && typeCurrent(QStringLiteral("4,0 mA"));
			const auto afterLight=diodeDiag();
			const auto altered=snapshot();
			const auto parsed=lab::parseBenchStateJson(altered);
			const bool jsonLed=parsed && parsed->comps.size()==8 &&
				parsed->comps.back().ledOnCurrentA==.004 &&
				parsed->comps.back().ratedPowerW==.100 && parsed->comps.back().ratingA==.020;
			const bool dark=typed && bridge.output().ok && beforeLight.ledLight>0. &&
				afterLight.id=="LED_BLUE" && afterLight.ledLight==0. && !afterLight.openBranch &&
				std::abs(afterLight.currentA-.0030312)<.00003 &&
				beforeLight.currentA==afterLight.currentA && beforeLight.voltageV==afterLight.voltageV &&
				topology()==wiring && jsonLed && !item("schEditError");
			addCheck("lab9_led_on_current",dark,QString("Qt 4 mA at 60%, LED dark while %1 mA still flows")
				.arg(afterLight.currentA*1000.,0,'f',5));
			const bool undoThreshold=dark && bridge.undo() && snapshot()==beforeThreshold && diodeDiag().ledLight>0.;
			const bool restored=undoThreshold && bridge.redo() && snapshot()==altered && diodeDiag().ledLight==0.;
			const bool potShift=restored && bridge.setPotPosition("P1",.4);
			const auto on=diodeDiag();
			addCheck("lab9_led_threshold_cross",potShift && bridge.output().ok && on.ledLight>0. &&
				std::abs(on.currentA-.0046422)<.00003 && topology()==wiring,
				QString("Undo/redo keeps same circuit; at 40% current %1 mA exceeds 4 mA").arg(on.currentA*1000.,0,'f',5));
			if (win->property("schematicPanelOpen").toBool()) win->setProperty("schematicPanelOpen",false);
			// Figure 1 on the same eight parts, not a preset or forced sample.
			// W6 becomes the only current path to LED; GDM1 stays across LED.
			const auto testSeriesMeter=[&]() {
				const auto view=win->property("activeView").toString();
				const bool hadControls=win->property("showInspector").toBool();
				const auto projection=win->property("orthographic");
				const auto gutter=win->property("boardMountGutter");
				const auto restore=qScopeGuard([&] {
					// Clean only the isolated fixture even if a new assertion fails.
					if (bridge.state().dmm2.installed) {
						const auto& d=bridge.state().dmm2;
						if (!d.probeR.empty() || !d.probeB.empty()) click("gdm2Unplug");
						if (d.fuseOpen && enabled("gdm2ReplaceFuse")) click("gdm2ReplaceFuse");
						if (d.probeR.empty() && d.probeB.empty()) click("gdm2Install");
					}
					bridge.setActiveTool("inspect");
					if (win->property("showInspector").toBool()!=hadControls) click("toggleControls");
					if (win->property("activeView").toString()!=view) click("camera:"+view);
					win->setProperty("orthographic",projection);
					win->setProperty("boardMountGutter",gutter);
				});
				const auto label=[&](const QString& name) {
					auto* q=item(name);
					return q ? q->property("text").toString() : QString{};
				};
				const auto seated=[&](bool hi,const QString& hole) {
					const auto& d=bridge.state().dmm2;
					return (hi?d.probeR:d.probeB)==hole.toStdString();
				};
				const auto boardPress=[&](const QString& hole) {
					const auto pt=projectHole(win,bridge,hole);
					const auto hit=debugPickAt(win,pt);
					if (!QRectF(0,0,win->width(),win->height()).contains(pt) || hit!="PB_SURFACE") {
						qWarning()<<"GDM2_QT_HIT"<<hole<<pt<<hit;
						return false;
					}
					sendQtMouseClick(win,pt);
					return true;
				};
				const auto selectLead=[&](bool hi) {
					// These buttons toggle placement: a rejected hit leaves the
					// tool armed, so clicking it again would disarm it.
					const QString tool=hi?"dmm2_r":"dmm2_b";
					return bridge.activeTool()==tool ||
						(click(hi?"gdm2ProbeR":"gdm2ProbeB") && bridge.activeTool()==tool);
				};
				const auto seat=[&](bool hi,const QString& hole) {
					return selectLead(hi) && boardPress(hole) && seated(hi,hole);
				};
				const auto noBranch=[](const lab::LabBenchOutput& out) {
					return out.ok && !out.dmm2Connected && out.dmm2RawA==0. &&
						!out.dc.currents.contains("DMM_AUX_BURDEN");
				};
				const QString hi="H:2:17", lo="H:7:23";
				const auto detached=[&]() {
					return seated(true,QString{}) && seated(false,QString{}) && noBranch(bridge.output());
				};

				if (!potShift || !bridge.setPotPosition("P1",.5)) return false;
				bridge.setPsuParams(false,12.,.5);
				const bool viewReady=click("camera:Protoboard") && win->property("activeView").toString()=="Protoboard" &&
					(win->property("showInspector").toBool() || click("toggleControls")) &&
					click("boardMountFrame");
				bridge.setActiveTool("remove_wire");
				const auto& cables=bridge.state().wires;
				const bool cut=viewReady && boardPress(hi) && cables.size()==5 &&
					std::none_of(cables.begin(),cables.end(),[](const auto& w) { return w.id=="W6"; });
				const bool installed=cut && !bridge.state().dmm2.installed && click("gdm2Install") &&
					bridge.state().dmm2.installed && detached();
				const auto fig1=topology();
				if (installed) bridge.setPsuParams(true,12.,.5);
				const bool half=installed && bridge.state().psu.on && seat(true,hi) && noBranch(bridge.output()) && seated(false,QString{});
				addCheck("lab9_gdm2_one_lead",half,"Removed W6 and seated HI through real board hits; one lead alone cannot close Fig. 1");
				if (!half) return false;

				const auto halfBench=snapshot();
				const auto halfRev=bridge.schematicBenchRevision();
				const bool comArmed=selectLead(false);
				const bool duplicateHit=comArmed && boardPress(hi);
				const auto refusal=bridge.statusNotice();
				const bool protectedSeat=duplicateHit && snapshot()==halfBench &&
					bridge.schematicBenchRevision()==halfRev && seated(true,hi) && seated(false,QString{});
				const bool blockedSeat=protectedSeat && refusal.contains("orificio ocupado",Qt::CaseInsensitive);
				addCheck("lab9_gdm2_same_seat",blockedSeat,
					QString("COM armed=%1; board hit=%2; unchanged bench/revision/contacts=%3; %4")
						.arg(comArmed).arg(duplicateHit).arg(protectedSeat).arg(refusal));

				// Different physical holes on the same copper are allowed to
				// seat, but must not fabricate a through-current reading.
				const bool sameStripContact=seat(false,"H:4:17") && seated(true,hi);
				const auto sameStripText=label("gdm2Reading");
				const bool noCurrent=sameStripContact && noBranch(bridge.output()) &&
					sameStripText==QStringLiteral("SIN MEDIDA VÁLIDA");
				const bool undone=sameStripContact && bridge.undo();
				const bool sameClip=undone && snapshot()==halfBench && bridge.canRedo();
				addCheck("lab9_gdm2_invalid_contacts",sameStripContact && noCurrent && sameClip,
					QString("Distinct COM seat=%1; no branch/current=%2; exact undo/redo=%3; %4")
						.arg(sameStripContact).arg(noCurrent).arg(sameClip).arg(sameStripText));
				if (!blockedSeat || !noCurrent || !sameClip || !seat(false,lo) || bridge.canRedo()) return false;

				const auto sense=[&](double sign) {
					const auto& out=bridge.output();
					const auto& meter=bridge.state().dmm;
					const auto i=out.dc.currents.find("DMM_AUX_BURDEN");
					const auto led=diodeDiag();
					const double v=out.dmmMain.value, a=out.dmm2RawA, ledV=led.voltageV;
					const double tap=ledV+std::abs(a);  // 1 Ω series burden.
					const double pot=500.+1./(1./500.+1./100.);
					const double balance=(12.-tap)/(1000.+.05+.05+.01)-tap/pot;
					return bridge.state().wires.size()==5 && topology()==fig1 &&
						out.ok && out.dc.ok && out.dmmConnected && out.dmm2Connected && !out.dmm2Main.overload &&
						meter.mode=="DCV" && !meter.lowJack && !meter.fuseOpen &&
						meter.probeR=="H:9:23" && meter.probeB=="H:9:24" &&
						i!=out.dc.currents.end() && std::abs(i->second-a)<1.e-9 &&
						out.dmm2Main.fullScale==.05 && out.dmm2Main.unit=="mA" &&
						std::abs(out.dmm2Main.value-a)<.00000051 &&
						std::abs(a-sign*.0039545)<.00003 && std::abs(v-2.95968)<.010 &&
						std::abs(std::abs(a)-balance)<.000003 &&
						led.id=="LED_BLUE" && !led.openBranch && led.ledLight==0. &&
						std::abs(std::abs(a)-led.currentA-ledV/1.e7)<.000002;
				};
				const bool dual=sense(1.) && label("gdm2Reading")==bridge.property("dmm2Text").toString() &&
					label("gdm2Reading").contains("mA") && item("gdm2RedSeat") && item("gdm2ComSeat");
				const auto goodBench=snapshot();
				addCheck("lab9_gdm2_simultaneous",dual,
					QString("GDM1=%1 V; GDM2 raw=%2 mA; independent KCL with 1 Ω burden")
						.arg(bridge.output().dmmMain.value,0,'f',5).arg(bridge.output().dmm2RawA*1000.,0,'f',6),
					snap("lab9-fig1-two-meters.png"));
				const bool history=dual && bridge.undo() && snapshot()==halfBench && noBranch(bridge.output()) &&
					bridge.redo() && snapshot()==goodBench && sense(1.);
				const bool reversed=history && click("gdm2Unplug") && detached() &&
					seat(true,lo) && seat(false,hi) && sense(-1.);
				addCheck("lab9_gdm2_signed_history",reversed,
					"Undo opens the path, redo restores both results, swapping HI/COM changes only current sign");
				if (!reversed) return false;

				QTemporaryDir projects;
				const auto healthy=projects.filePath("two-instruments.json");
				const auto reversedBench=snapshot();
				const auto save=projects.isValid() && bridge.saveJson(healthy) && snapshot()==reversedBench;
				QFile saved(healthy);
				const auto read=saved.open(QIODevice::ReadOnly) ? saved.readAll() : QByteArray{};
				saved.close();
				const auto aux=QJsonDocument::fromJson(read).object().value("dmm2").toObject();
				const bool reopened=save && aux.value("installed").toBool() && !aux.value("fuse_open").toBool(true) &&
					aux.value("probe_r").toString()==lo && aux.value("probe_b").toString()==hi &&
					click("gdm2Unplug") && detached() && bridge.loadJson(healthy) &&
					snapshot()==reversedBench && sense(-1.);
				addCheck("lab9_gdm2_project",reopened,"Real project save/load retains separate contacts and both signed measurements");
				if (!reopened) return false;

				// Separate fault board. 24 V/(25 Ω + 1 Ω + 0.05 Ω) > 0.5 A.
				// Power is enabled only after the two probe gestures succeed.
				bridge.clearBreadboard();
				const bool cold=bridge.state().dmm2.installed && detached() &&
					bridge.upsertComponent("ROVER","R","H:1:21","H:1:29",25.,0.,.0,0.,
						"ROVER",{},{},{},50.,2.,0.) &&
					bridge.upsertWire("P","PSU_POS","H:3:21",0) &&
					bridge.upsertWire("N","PSU_NEG","H:7:33",1);
				bridge.setDmmMode("DCV");
				bridge.setDmmEndpoints("H:4:21","H:8:33");
				bridge.setPsuParams(false,24.,1.);
				if (!cold || !seat(true,"H:4:29") || !seat(false,"H:9:33")) return false;
				bridge.setPsuParams(true,24.,1.);
				const auto tripped=[&]() {
					const auto& out=bridge.output();
					return bridge.state().dmm2.fuseOpen && !bridge.state().dmm.fuseOpen &&
						noBranch(out) && out.dmmConnected && !out.dmmMain.overload &&
						out.dmmMain.value>23.9 && out.psuIout<.00001;
				};
				const bool blew=tripped() && !enabled("gdm2ReplaceFuse");
				const auto fuseImage=snap("lab9-gdm2-fuse.png");
				const auto broken=projects.filePath("gdm2-fuse-open.json");
				const bool savedFuse=blew && bridge.saveJson(broken);
				const bool latched=savedFuse && bridge.undo() && bridge.state().dmm2.fuseOpen &&
					bridge.redo() && bridge.state().dmm2.fuseOpen && bridge.loadJson(healthy) &&
					bridge.state().dmm2.fuseOpen && !bridge.state().dmm.fuseOpen && noBranch(bridge.output());
				bridge.setPsuParams(false,12.,.5);
				const bool repaired=latched && click("gdm2Unplug") && detached() &&
					enabled("gdm2ReplaceFuse") && click("gdm2ReplaceFuse") && !bridge.state().dmm2.fuseOpen &&
					!bridge.state().dmm.fuseOpen && bridge.loadJson(broken) && tripped();
				bridge.setPsuParams(false,24.,1.);
				const bool clean=repaired && click("gdm2Unplug") && click("gdm2ReplaceFuse") &&
					click("gdm2Install") && !bridge.state().dmm2.installed && !bridge.state().dmm2.fuseOpen;
				addCheck("lab9_gdm2_private_fuse",blew && latched && repaired && clean,
					"Only GDM2 fuse opens; board history and healthy project cannot repair it; saved fault and detached replacement verified",
					fuseImage);
				return clean;
			};
			const bool meter2=testSeriesMeter();
			addCheck("lab9_gdm2_end_to_end",meter2,"Opt-in GDM2 series measurement, same board, history, save and private fuse");
		};
		runLab9();
		// Use the real P9 template, then edit the same LED through the inspector.
		// Do not inject a new JSON bench to manufacture the 5.11 failure.
		const auto testP9Reports = [&] {
			if (!bridge.loadTecLab("lab9_led_fuse_protection")) return false;
			bridge.setPsuParams(false,12.,.5);
			bridge.removeWire("W6");
			if (!bridge.dmm2Installed() && !bridge.setDmm2Installed(true)) return false;
			const auto seatAux=[&](const QString& tool,const QString& endpoint) {
				bridge.setActiveTool(tool);
				const auto pos=bridge.endpointWorldPos(endpoint);
				bridge.aimDmm2(QVector3D(pos.value("x").toFloat(),pos.value("y").toFloat(),pos.value("z").toFloat()),true);
			};
			seatAux("dmm2_r","H:2:17");
			seatAux("dmm2_b","H:7:23");
			bridge.setActiveTool("inspect");
			if (bridge.dmm2ProbeR()!="H:2:17" || bridge.dmm2ProbeB()!="H:7:23" || !click("btnSchematicPanel")) return false;
			const auto closePanel=qScopeGuard([&] { win->setProperty("schematicPanelOpen",false); });
			bridge.setSelectedCompId("LED_BLUE");
			waitRenderedFrames(win,2);
			if (!typeLedEntry("schLedOnCurrent","4 mA") || item("schEditError") || !click("schLedPowerMode")) return false;
			const auto typePower=[&](const QString& value) { return typeLedEntry("schLedRatedPower",value); };
			const auto before=snapshot();
			const auto rev=bridge.schematicBenchRevision();
			const bool rejected=typePower("10 mA") && item("schEditError") && !enabled("schLedCurrentMode") &&
				typePower("250 mW") && item("schEditError") && typePower("0 mW") && item("schEditError") &&
				snapshot()==before && bridge.schematicBenchRevision()==rev;
			addCheck("lab9_power_reject",rejected,"Wrong units, legacy 250 mW marker and zero leave LED and revision untouched");
			const bool changed=rejected && typePower("0,1 W") && !item("schEditError") &&
				bridge.schematicSelection().value("ledRatedPowerText").toString()=="100" &&
				bridge.schematicSelection().value("ledOnCurrentText").toString()=="4";
			const auto after=snapshot();
			const bool history=changed && !bridge.editSchematicLedRatedPower("LED_BLUE",rev,"10 mW").isEmpty() &&
				snapshot()==after && bridge.undo() && snapshot()==before && bridge.redo() && snapshot()==after;
			addCheck("lab9_power_edit",history,"Qt 10→100 mW, 4 mA retained, stale edits rejected, undo/redo on the same bench");
			if (!history) return false;
			bridge.setPsuParams(true,12.,.5);
			const auto ledDiag=[&]() -> lab::CompDiag {
				for (const auto& d:bridge.output().compDiags) if (d.id=="LED_BLUE") return d;
				return {};
			};
			const auto exportBoth=[&](const QString& name,const QString& state) {
				for (const auto& ext : {QStringLiteral(".html"),QStringLiteral(".md")}) {
					const auto path=QDir(uiTestDir).absoluteFilePath(name+ext);
					if (!bridge.exportLabReport(path)) return false;
					QFile in(path);
					if (!in.open(QIODevice::ReadOnly)) return false;
					const auto text=QString::fromUtf8(in.readAll());
					if (!text.contains(QStringLiteral("Lecturas simultáneas simuladas: GDM 1")) ||
					    !text.contains(QStringLiteral("GDM 2")) || !text.contains(state) ||
					    !text.contains(QStringLiteral("no la secuencia completa ni las tablas")))
						return false;
				}
				return true;
			};
			const bool optical=bridge.setPotPosition("P1",.49) && ledDiag().ledLight>0. &&
				bridge.setPotPosition("P1",.50) && ledDiag().id=="LED_BLUE" && !ledDiag().openBranch &&
				ledDiag().ledLight==0. && ledDiag().thermal.powerW>.010 && ledDiag().thermal.powerW<.100 &&
				bridge.evaluateCurrentTecLab().value("passed").toBool() &&
				exportBoth("lab9-observacion-optica",QStringLiteral("LED apagado, rama no abierta"));
			const bool burnt=optical && typePower("10m") && !item("schEditError") &&
				bridge.schematicSelection().value("ledRatedPowerText").toString()=="10" &&
				bridge.schematicSelection().value("ledOnCurrentText").toString()=="4" &&
				ledDiag().openBranch && !bridge.evaluateCurrentTecLab().value("passed").toBool() &&
				exportBoth("lab9-observacion-dano",QStringLiteral("LED abierto por el fallo simulado observado"));
			addCheck("lab9_power_failure",burnt,"P9 §5.11 typed 10m at first dark point; same LED, both meters and 4 mA threshold",
				snap("lab9-led-rated-power.png"));
			return burnt;
		};
		addCheck("lab9_gdm2_report_consumer",testP9Reports(),
			"Native report exports both observations as a partial snapshot in HTML and MD; no worksheet/session grade");
		// Restore the empty bench before the existing unrelated R/CP scenario.
		bridge.clearBreadboard();
		bridge.setSchematicPanelActive(false);
		waitRenderedFrames(win,2);
		const bool reset=isolated() && bridge.state().comps.empty() && bridge.state().wires.empty();
		addCheck("lab9_restore_empty",reset,"Blank bench restored before legacy live-sync fixture");
		if (!reset) return;

		auto fixture=bridge.state();
		lab::BenchComp r;
		r.id="R1"; r.kind="R"; r.a="H:4:16"; r.b="H:4:22";
		r.nominal=1000.; r.actual=1007.; r.tolPct=2.; r.tag="=1+1,\"test-preserve\"";
		r.ratedPowerW=2.; r.ratingA=.125; r.esr=.07; r.param2=.03; r.subtype="precision";
		lab::BenchComp cap;
		cap.id="CP1"; cap.kind="CP"; cap.a="H:6:30"; cap.b="H:6:33";
		cap.nominal=cap.actual=100.e-6; cap.ratingV=16.;
		fixture.comps={r,cap};
		fixture.wires={{"W1","H:3:22","H:7:30",2}};
		const auto json=QByteArray::fromStdString(lab::benchStateToJson(fixture));
		QSaveFile file(QDir(uiTestDir).absoluteFilePath("live_sync_"+id+".json"));
		const bool created=file.open(QIODevice::WriteOnly) && file.write(json)==json.size() && file.commit() &&
			bridge.loadJson(file.fileName()) && bridge.state().comps.size()==2 && isolated();
		addCheck("live_fixture",created,"Physical R1 + CP1, one jumper, no energized outputs");
		if (!created) return;
		const auto before=snapshot();
		const auto rev=[&]() { return bridge.schematicBenchRevision().toULongLong(); };
		const auto startRevision=rev();
		const auto svg=[&]() {
			return QByteArray::fromBase64(bridge.schematicSvgDataUri().section(',',1,1).toLatin1());
		};
		const auto selected=[&](const QString& key) {
			const auto* label=item("schPicked");
			return label && label->property("text").toString().startsWith(key+" ") && bridge.selectedCompId()==key &&
				bridge.schematicSelection().value("id").toString()==key &&
				svg().contains("class=\"sym selected\"") && svg().contains("data-id=\""+key.toUtf8()+"\"");
		};
		const bool panel=click("btnSchematicPanel") && click("schInspectBoard");
		waitRenderedFrames(win,4);
		const bool direct=panel && bridge.schematicTargets().size()==2 && click("schSymbol_CP1") &&
			selected("CP1") && bridge.schematicSelection().value("valueText").toString()==QStringLiteral("100 µF") &&
			snapshot()==before && startRevision==rev();
		addCheck("live_svg_target",direct,"Tap physical symbol CP1; engineering value; no solver revision",
			snap("01-esquema-placa.png"));
		if (!direct) return;
		const auto pickPart=[&](const QString& key) {
			for (const auto& entry:bridge.dynamicMeshes()) {
				const auto m=entry.toMap();
				if (m.value("benchPartId").toString()!=key) continue;
				QVariant answer;
				QMetaObject::invokeMethod(win,"projectWorldToViewport",Q_RETURN_ARG(QVariant,answer),
					Q_ARG(QVariant,m.value("px")),Q_ARG(QVariant,m.value("py")),Q_ARG(QVariant,m.value("pz")));
				const auto pt=parseXY(answer);
				if (!QRectF(0,0,win->width(),win->height()).contains(pt) || debugPickAt(win,pt)!="PART:"+key) continue;
				sendQtMouseClick(win,pt); waitRenderedFrames(win,2);
				return selected(key);
			}
			return false;
		};
		const bool reverse=pickPart("R1") && rev()==startRevision && snapshot()==before;
		addCheck("live_3d_target",reverse,"3D body click selects R1 in SVG and inspector, without MNA",
			snap("02-seleccion-desde-3d.png"));
		if (!reverse) return;
		const auto typeValue=[&](const QString& value) {
			if (!click("schNominal")) return false;
			auto* field=item("schNominal");
			if (!field || !field->hasFocus() || field->window()!=win) return false;
			const auto key=[&](int code, Qt::KeyboardModifiers mods, const QString& text) {
				QKeyEvent down(QEvent::KeyPress,code,mods,text), up(QEvent::KeyRelease,code,mods,text);
				QCoreApplication::sendEvent(field,&down); QCoreApplication::sendEvent(field,&up);
			};
			key(Qt::Key_A,Qt::ControlModifier,"a");
			for (const auto ch : value) key(ch.toUpper().unicode(),Qt::NoModifier,QString(ch));
			// The reset control appears on first edit. Wait for the resulting
			// layout pass, otherwise a click can land on the old button rect.
			waitRenderedFrames(win,2);
			const auto entered=field->property("text").toString();
			if (entered!=value || !field->property("dirty").toBool()) {
				qWarning()<<"LIVE_EDIT input"<<entered<<"expected"<<value<<"dirty"<<field->property("dirty");
				return false;
			}
			return click("schApplyNominal");
		};
		const bool rejected=typeValue("47 uF") && item("schEditError") && rev()==startRevision && snapshot()==before;
		addCheck("live_wrong_unit",rejected,"Reject capacitance on resistor before snapshot",snap("03-unidad-incompatible.png"));
		if (!rejected) return;
		const bool below=typeValue(QStringLiteral("0,25 mΩ")) && item("schEditError") &&
			item("schEditError")->property("text").toString().contains("1 m") &&
			rev()==startRevision && snapshot()==before;
		addCheck("live_range",below,"Reject R1 below solver minimum, unchanged snapshot and electrical revision");
		if (!below) return;
		const bool typed=typeValue(QStringLiteral("2,2 kΩ"));
		const auto& changed=bridge.state().comps.front();
		const auto edited=snapshot();
		const bool value=typed && rev()==startRevision+1 && changed.nominal==2200. &&
			std::abs(changed.actual-2215.4)<1.e-9 && changed.ratedPowerW==r.ratedPowerW &&
			changed.ratingA==r.ratingA && changed.tolPct==r.tolPct && changed.esr==r.esr &&
			changed.tag==r.tag && changed.subtype==r.subtype && changed.param2==r.param2 &&
			changed.a==r.a && changed.b==r.b && bridge.state().wires.size()==1 && !item("schEditError");
		addCheck("live_value_only",value,"2,2 kΩ -> 2200 Ω; actual=2215.4 Ω; metadata, wires and terminals preserved",
			snap("04-valor-en-vivo.png"));
		if (!value) return;
		{
			// Keep the actual deviation and the 16 V electrolytic rating.
			// The raw tag is unchanged in the circuit. Only CSV text is escaped.
			const auto list=bridge.mountedInventory();
			const auto rowById=[&](const QString& ref) {
				for (const auto& entry:list.value("groups").toList()) {
					auto row=entry.toMap();
					if (row.value("first").toString()!=ref || row.value("quantity").toInt()!=1) continue;
					const auto instance=row.value("instances").toList().value(0).toMap();
					for (auto it=instance.cbegin();it!=instance.cend();++it) row.insert(it.key(),it.value());
					return row;
				}
				return QVariantMap{};
			};
			const auto resistor=rowById("R1"), polarized=rowById("CP1");
			const QString rawTag=QString::fromStdString(r.tag);
			const bool entries=list.value("componentCount").toInt()==2 && list.value("wireCount").toInt()==1 &&
				list.value("connectedSources",-1).toInt()==0 && resistor.value("tag").toString()==rawTag &&
				rawTag==QStringLiteral("=1+1,\"test-preserve\"") && resistor.value("subtype").toString()=="precision" &&
				resistor.value("nominal").toDouble()==2200. && resistor.value("actual").toDouble()==changed.actual &&
				resistor.value("effective").toDouble()==changed.actual && resistor.value("tolerance").toDouble()==2. &&
				resistor.value("power").toDouble()==2. && resistor.value("unit").toString()==QStringLiteral("Ω") &&
				polarized.value("nominal").toDouble()==100.e-6 && polarized.value("voltage").toDouble()==16. &&
				polarized.value("unit").toString()=="F" && polarized.value("roleA").toString()=="Positivo" &&
				polarized.value("roleB").toString()=="Negativo" && polarized.value("rawA").toString()=="H:6:30" &&
				polarized.value("rawB").toString()=="H:6:33" && snapshot()==edited;
			addCheck("live_inventory_ratings",entries,"Catalog values are not effective values: 2200 nominal, 2215.4 effective, 2%, 2 W; CP1 100 uF, 16 V +/-");
			const auto csvPath=QDir(uiTestDir).absoluteFilePath("inventory-live-"+id+".csv");
			const auto token=list.value("token").toString();
			QFile readBack(csvPath);
			const bool stored=entries && !readBack.exists() &&
				bridge.exportMountedInventoryCsv(QUrl::fromLocalFile(csvPath).toString(QUrl::FullyEncoded),token) &&
				readBack.open(QIODevice::ReadOnly);
			const auto contents=stored ? readBack.readAll() : QByteArray{};
			const bool literal=stored && contents.startsWith("\xEF\xBB\xBF") && contents.count("\r\n")==4 &&
				contents.count("\"'=1+1,\"\"test-preserve\"\"\"")==1 && !contents.contains("\"=1+1,") &&
				token==QString::number(rev())+":"+QString::fromLatin1(QCryptographicHash::hash(contents,QCryptographicHash::Sha256).toHex()) &&
				snapshot()==edited && bridge.state().comps.front().tag==r.tag && rev()==startRevision+1;
			addCheck("live_inventory_csv",literal,"CSV has a quoted literal, tag unchanged in reopened project: "+csvPath);
		}
		const bool undo=click("schUndo") && snapshot()==before && bridge.canRedo();
		const auto undoRev=rev();
		const bool ignored=undo && typeValue("1000") && snapshot()==before && rev()==undoRev && bridge.canRedo() &&
			!bridge.editSchematicNominal("R1",QString::number(startRevision),"330").isEmpty() &&
			rev()==undoRev && snapshot()==before && bridge.canRedo() && click("schRedo") && snapshot()==edited;
		addCheck("live_history",ignored,"Undo > unchanged value and stale edit do not destroy redo > redo");
		if (!ignored) return;
		const auto contactRev=rev();
		const bool lifted=click("schToggleA") && rev()==contactRev+1 && item("schPinState") &&
			bridge.state().comps.front().pinADisconnected && bridge.state().comps.front().a==r.a &&
			svg().contains("class=\"nc-marker\"") && bridge.schematicSelection().value("openA").toBool();
		bool loose=false;
		for (const auto& mesh:bridge.dynamicMeshes())
			loose |= mesh.toMap().value("freeEndpoint").toString()=="H:4:16";
		addCheck("live_open_2d",lifted && loose,"2D disconnect -> open contact + loose lead in 3D",snap("05-patilla-abierta.png"));
		if (!lifted || !loose) return;
		const bool restored=click("schToggleA") && snapshot()==edited && !item("schPinState") &&
			!svg().contains("class=\"nc-marker\"") && rev()==contactRev+2;
		addCheck("live_reconnect",restored,"Same retained socket, no topology replacement");
		if (!restored) return;
		bridge.setActiveTool("leg");
		waitRenderedFrames(win,3);
		const bool opened=selectHole("H:4:22");
		waitRenderedFrames(win,2);
		const bool seen=opened && selected("R1") && item("schPinState") && svg().contains("class=\"nc-marker\"") &&
			bridge.schematicSelection().value("openB").toBool() && rev()==contactRev+3;
		addCheck("live_open_3d",seen,"Physical hole click in leg mode -> SVG marker, pin status and selected R1");
		if (!seen) return;
		const auto oldLabel=bridge.schematicSelection().value("b").toString();
		const auto openSnapshot=snapshot();
		const bool occupied=selectHole("H:3:22") && snapshot()==openSnapshot &&
			rev()==contactRev+3 && bridge.schematicSelection().value("openB").toBool();
		addCheck("live_busy_hole_3d",occupied,"A socket occupied by a jumper refuses a moved lead, no solver or state change");
		if (!occupied) return;
		const bool moved=selectHole("H:4:27");
		waitRenderedFrames(win,2);
		const auto newLabel=bridge.schematicSelection().value("b").toString();
		const bool rerouted=moved && oldLabel!=newLabel && bridge.state().comps.front().b=="H:4:27" &&
			!bridge.schematicSelection().value("openB").toBool() && !item("schPinState") &&
			!svg().contains("class=\"nc-marker\"") && rev()==contactRev+4 && bridge.state().wires.size()==1;
		addCheck("live_reinsert_3d",rerouted,"3D reinsert B -> 2D endpoint "+oldLabel+" -> "+newLabel,
			snap("06-cambio-desde-3d.png"));
		if (!rerouted) return;
		const auto restoredHistory=click("schUndo") && item("schPinState") && click("schUndo") &&
			snapshot()==edited && !item("schPinState") && isolated();
		addCheck("live_contact_history",restoredHistory,"Two undo steps restore the same fully connected original sockets");
		if (!restoredHistory) return;
		bridge.setActiveTool("inspect");
		const bool zoomHit=click("schZoomPlus") && click("schSymbol_CP1") && selected("CP1");
		const bool capTyped=zoomHit && typeValue(QStringLiteral("47 µF"));
		const bool zoomed=capTyped && std::abs(bridge.state().comps.back().nominal-47.e-6)<1.e-15 &&
			bridge.schematicSelection().value("valueText").toString()==QStringLiteral("47 µF");
		if (!zoomed) qWarning()<<"LIVE_CAP hit"<<zoomHit<<"typed"<<capTyped<<"selected"<<bridge.schematicSelection()
			<<"error"<<(item("schEditError") ? item("schEditError")->property("text").toString() : QString{});
		addCheck("live_zoom_edit",zoomed,"Zoom, tap CP1, edit 47 µF in SI; no draft or preview consumed",snap("07-capacitor.png"));
		bridge.removeComponent("CP1");
		waitRenderedFrames(win,2);
		addCheck("live_no_stale_selection",bridge.selectedCompId().isEmpty() && !item("schPicked") &&
			!item("schSymbol_CP1") && bridge.schematicTargets().size()==1 &&
			prop("pieceCount").toInt()==0 && isolated(),"Delete from physical model: no phantom selection, no changes to draft");
		const bool filled=click("schComp_R1") && click("schToggleA") &&
			bridge.upsertWire("W2","H:4:16","H:8:50",1);
		waitRenderedFrames(win,2);
		const auto filledRevision=rev();
		const auto busySnapshot=snapshot();
		const bool blocked=filled && click("schToggleA") && item("schEditError") &&
			item("schEditError")->property("text").toString().contains("ocupado") &&
			bridge.schematicSelection().value("openA").toBool() && rev()==filledRevision && snapshot()==busySnapshot;
		addCheck("live_busy_hole_2d",blocked,"Retained socket taken by another wire blocks 2D reconnection without any mutation");
		if (!blocked) return;
		bridge.removeWire("W2");
		waitRenderedFrames(win,2);
		const bool nowFree=click("schToggleA") && !item("schEditError") &&
			!bridge.schematicSelection().value("openA").toBool() && bridge.state().comps.front().a==r.a && isolated();
		addCheck("live_free_again",nowFree,"Releasing the occupied socket permits reconnection");
		return;
	}

	const auto waitDialog = [&](bool show) {
		QElapsedTimer t;
		t.start();
		do {
			waitRenderedFrames(win,1);
			if (show ? (prop("opened").toBool() && item("edBoard")) :
					   (!prop("visible").toBool() && !item("edBoard"))) return true;
		} while (t.elapsed()<1800);
		return false;
	};
	const auto open = [&]() {
		if (!win->property("schematicPanelOpen").toBool() && !click("btnSchematicPanel")) return false;
		return click("btnSchematicEdit") && waitDialog(true);
	};
	const auto add = [&](const QString& kind, double u, double v) {
		if (!click("edPlace"+kind)) return false;
		auto* pad=item("edBoard");
		if (!pad) return false;
		const int count=prop("pieceCount").toInt();
		sendQtMouseClick(win,pad->mapToScene(QPointF(u*pad->width(),v*pad->height())));
		waitRenderedFrames(win,1);
		return prop("pieceCount").toInt()==count+1;
	};
	const auto wire = [&](const QString& a,const QString& b) {
		return click("edPin_"+a) && click("edPin_"+b);
	};
	const auto ready = [&]() {
		return prop("ready").toBool() && enabled("edApply") &&
			!prop("plan").toMap().value("previewToken").toString().isEmpty();
	};
	const auto blocked = [&]() {
		return item("edBoard") && !enabled("edApply") && !prop("ready").toBool();
	};
	const auto problem = [&](const QString& token) {
		return blocked() && prop("warning").toBool() &&
			   prop("message").toString().contains(token,Qt::CaseInsensitive);
	};
	const auto errorCode = [](const QVariantMap& result) {
		if (result.value("ok").toBool()) return QString();
		const auto list=result.value("errors").toList();
		return list.isEmpty() ? result.value("code").toString() :
			list.constFirst().toMap().value("code").toString();
	};
	const auto cableCount = [&](int pieces,int wires) {
		return prop("pieceCount").isValid() && prop("pieceCount").toInt()==pieces &&
			   prop("wireCount").isValid() && prop("wireCount").toInt()==wires;
	};
	// Inspect visible text and screen-space orientation, not just net names
	// in the document. A label rotating with a capacitor would be unreadable.
	const auto badge=[&](const QString& key,const QString& expected) {
		const auto* pin=item("edPin_"+key);
		const auto* label=item("edNet_"+key);
		if (!pin || !label || !label->parentItem() || label->property("text").toString()!=expected)
			return false;
		const auto left=label->mapToScene(QPointF(0,0));
		const auto right=label->mapToScene(QPointF(label->width(),0));
		return right.x()>left.x()+3 && std::abs(right.y()-left.y())<.25 &&
			label->width()<=label->parentItem()->width()-3 && label->height()<=label->parentItem()->height() &&
			QLineF(itemCenter("edNet_"+key),itemCenter("edPin_"+key)).length()<1.;
	};
	const auto addressShown=[&](const QString& detail,const QString& hole) {
		return detail.contains(bridge.holeLabel(hole).toUpper()+" ("+hole+")");
	};
	// Derive electrical clips from the new physical state independently of
	// either the placement solver or the 2D labels. Never accept H:0/4 == H:5.
	const auto clip = [](const QString& hole) -> QString {
		const auto tokens=hole.split(':');
		if (tokens.size()!=3 || tokens[0]!="H") return {};
		bool cOk=false,rOk=false;
		const int col=tokens[1].toInt(&cOk), row=tokens[2].toInt(&rOk);
		if (!cOk || !rOk || col<0 || col>=10 || row<0 || row>=63 ||
			hole != QString("H:%1:%2").arg(col).arg(row)) return {};
		return QString("%1:%2").arg(col/5).arg(row);
	};
	using Located = QMap<QString,QString>;
	const auto validate = [&](const QString& kind, const QVariantMap& plan, Located& actual, bool parallel,bool highPass=false) {
		const auto& b=bridge.state();
		const QString second=kind=="R"?"R2":"C1";
		if (!isolated() || b.comps.size()!=(parallel?3u:2u) || b.wires.size()!=2 ||
			std::abs(b.psu.voltage-5.)>1e-9 || std::abs(b.psu.ilimit-.1)>1e-10 ||
			b.psu.mode!=0 || bridge.dynamicMeshes()==meshesBefore) return false;
		for (const auto& c:b.comps) {
			const auto key=QString::fromStdString(c.id);
			if (key!="R1" && key!=second && !(parallel && key=="R3")) return false;
			const auto expected=key=="R1"?QStringLiteral("R"):kind;
			const double value=expected=="R"?1000.:1e-7;
			if (QString::fromStdString(c.kind)!=expected || !std::isfinite(c.nominal) ||
				std::abs(c.nominal-value)>value*1e-9 || !std::isfinite(c.actual) ||
				std::abs(c.actual-value)>value*1e-9 || !c.lifted.empty() ||
				c.pinADisconnected || c.pinBDisconnected || !c.failure.empty()) return false;
			actual[key+".a"]=QString::fromStdString(c.a);
			actual[key+".b"]=QString::fromStdString(c.b);
		}
		const auto terminal = [](const QString& s) -> QString {
			if (s=="PSU_CH1_POS") return "CH1+";
			if (s=="PSU_CH1_NEG") return "CH1-";
			return {};
		};
		for (const auto& w:b.wires) {
			auto a=QString::fromStdString(w.a), z=QString::fromStdString(w.b);
			if (terminal(a).isEmpty()) a.swap(z);
			const auto pin=terminal(a);
			if (pin.isEmpty() || w.color!=(pin=="CH1+"?0:1)) return false;
			actual[pin]=z;
		}
		Located shown;
		const auto pins=plan.value("assignments").toList();
		const auto leads=plan.value("jumpers").toList();
		if (!plan.value("ok").toBool() || pins.size()!=(parallel?6:4) || leads.size()!=2) return false;
		for (const auto& rec:pins) {
			const auto a=rec.toMap();
			shown[a.value("id").toString()+"."+a.value("pin").toString()]=a.value("hole").toString();
		}
		for (const auto& rec:leads) {
			const auto j=rec.toMap();
			auto a=j.value("from").toString(), z=j.value("to").toString();
			if (terminal(a).isEmpty()) a.swap(z);
			const auto key=terminal(a);
			if (key.isEmpty() || j.value("color").toString() != (key=="CH1+"?"0":"1")) return false;
			shown[key]=z;
		}
		if (actual.size()!=(parallel?8:6) || actual!=shown) return false;
		QStringList used;
		for (const auto& hole:actual) {
			if (used.contains(hole) || clip(hole).isEmpty()) return false;
			used << hole;
		}
		if (highPass) {
			// Distinguish CH1+ -> C1 -> R1 -> CH1- from the low-pass drawing.
			const Located expected{{"CH1+","H:0:32"},{"C1.a","H:4:32"},{"C1.b","H:4:26"},
				{"R1.a","H:0:26"},{"R1.b","H:0:20"},{"CH1-","H:4:20"}};
			return kind=="C" && !parallel && actual==expected;
		}
		const auto input=clip(actual.value("CH1+"));
		const auto mid=clip(actual.value("R1.b"));
		const auto ret=clip(actual.value("CH1-"));
		return input!=mid && mid!=ret && input!=ret && !input.isEmpty() &&
			!mid.isEmpty() && !ret.isEmpty() && input==clip(actual.value("R1.a")) &&
			mid==clip(actual.value(second+".a")) && ret==clip(actual.value(second+".b")) &&
			(!parallel || (mid==clip(actual.value("R3.b")) && ret==clip(actual.value("R3.a"))));
	};

	const auto numbers=[&](const char* method, int count) {
		QVariant value;
		QList<double> out;
		if (!QMetaObject::invokeMethod(win,method,Q_RETURN_ARG(QVariant,value))) return out;
		const auto terms=value.toString().split(',');
		if (terms.size()!=count) return out;
		for(const auto& term:terms) {
			bool ok=false;
			const double n=term.toDouble(&ok);
			if (!ok || !std::isfinite(n)) return QList<double>{};
			out.append(n);
		}
		return out;
	};
	const auto edCamera=[&](double pitch, double yaw, double distance) -> QJsonObject {
		if (!QMetaObject::invokeMethod(win,"setCameraOrbit",
			Q_ARG(QVariant,pitch),Q_ARG(QVariant,yaw),Q_ARG(QVariant,distance))) return {};
		QElapsedTimer timer;
		timer.start();
		do {
			waitRenderedFrames(win,2);
			const auto c=numbers("cameraSummary",3);
			if(c.size()==3 && std::abs(c[0]-pitch)<.02 &&
			   std::abs(std::remainder(c[1]-yaw,360.))<.02 && std::abs(c[2]-distance)<.0011)
				return {{"pitch",c[0]},{"yaw",c[1]},{"distance",c[2]}};
		} while(timer.elapsed()<1600);
		return {};
	};
	const auto edAtHeight=[&](const QString& hole, double rise) -> QPointF {
		const auto p=bridge.endpointWorldPos(hole);
		if (!p.contains("x") || !p.contains("y") || !p.contains("z")) return {-1.,-1.};
		QVariant ret;
		if (!QMetaObject::invokeMethod(win,"projectWorldToViewport",Q_RETURN_ARG(QVariant,ret),
			Q_ARG(QVariant,p.value("x").toDouble()),Q_ARG(QVariant,p.value("y").toDouble()+rise),
			Q_ARG(QVariant,p.value("z").toDouble()))) return {-1.,-1.};
		return parseXY(ret);
	};
	const auto checkDividerCopy = [&]() {
		// An immutable MNA check, not a command to the instrument.
		// R2 is drawn a -> b from the midpoint to the independent return.
		auto local=bridge.state();
		const auto before=snapshot();
		local.psu.on = true;
		const auto result=lab::solveBench(local);
		double r1=0., r2=0.;
		for (const auto& c:local.comps) {
			if (c.id=="R1") r1=c.actual;
			if (c.id=="R2") r2=c.actual;
		}
		const double expectedI=5./(r1+r2+.05);
		const double expectedV=expectedI*r2;
		double voltage=0.,current=0.;
		bool found=false;
		for (const auto& d:result.compDiags) {
			if (d.id!="R2") continue;
			found=true;
			voltage=d.voltageV;
			current=d.currentA;
		}
		// 10 µV + 10 nA accommodate matrix tolerances, not a hard-coded
		// two-decimal display. Resistances are realized, not catalog values.
		const bool ok=found && r1>0. && r2>0. && before==snapshot() && isolated() &&
			std::abs(voltage-expectedV)<10e-6 && std::abs(current-expectedI)<10e-9;
		const auto detail=QString("copy only: R1=%1 ohm R2=%2 ohm; R2 drop %3 V vs %4 V; I=%5 A vs %6 A")
			.arg(r1,0,'g',12).arg(r2,0,'g',12).arg(voltage,0,'g',12).arg(expectedV,0,'g',12)
			.arg(current,0,'g',12).arg(expectedI,0,'g',12);
		addCheck("sch_divider_snapshot",ok,detail);
	};

	// Capture the complete application's own frame buffer, not a desktop
	// screenshot. Coordinates below are DIP measured in that same window.
	QJsonArray views;
	const auto photographs = [&](const QString& label, const Located& actual) {
		struct Pose { QString name; double pitch, yaw, distance; };
		const Pose poses[] = {{"top",-85.,-6.,.16},{"angle",-42.,-14.,.18},{"reverse",-50.,174.,.20}};
		for (const auto& pose:poses) {
			const auto& [tag,pitch,yaw,distance] = pose;
			const auto fn="sch_"+label+"_"+tag+".png";
			const auto cam = edCamera(pitch,yaw,distance);
			waitRenderedFrames(win,2);
			const auto imagePath=snap(fn);
			const auto pixelSize=QImageReader(imagePath).size();
			const auto bounds=QRectF(0.,0.,win->width(),win->height());
			bool visible=cam.contains("pitch") && cam.contains("yaw") && cam.contains("distance") &&
				pixelSize.isValid() && win->property("activeView").toString()=="Protoboard" &&
				!win->property("schematicPanelOpen").toBool() && !item("edBoard");
			const auto v=numbers("schematicViewportRect",4);
			const QRectF viewport(v.value(0),v.value(1),v.value(2),v.value(3));
			visible &= viewport.isValid() && bounds.contains(viewport);
			const QJsonObject rect{{"x",viewport.x()},{"y",viewport.y()},
				{"width",viewport.width()},{"height",viewport.height()}};
			QJsonArray coords;
			for (auto i=actual.cbegin();i!=actual.cend();++i) {
				const auto hole=i.value();
				const auto center=projectHole(win,bridge,hole);
				const auto high4=edAtHeight(hole,.004);
				const auto high55=edAtHeight(hole,.0055);
				visible &= viewport.contains(center) && viewport.contains(high4) && viewport.contains(high55);
				coords.append(QJsonObject{{"id",i.key()},{"hole",hole},{"x",center.x()},{"y",center.y()},
					{"x4",high4.x()},{"y4",high4.y()},{"x5_5",high55.x()},{"y5_5",high55.y()}});
			}
			const QJsonObject shot{{"file",fn},{"width",pixelSize.width()},{"height",pixelSize.height()},
				{"logicalWidth",win->width()},{"logicalHeight",win->height()},
				{"camera",cam},{"view",rect},{"points",coords}};
			views.append(shot);
			addCheck("sch_"+label+"_"+tag,visible,
					 QString::fromUtf8(QJsonDocument(shot).toJson(QJsonDocument::Compact)),imagePath);
		}
	};
	setViewAndWait(win,"Protoboard");
	// Opt-in boundary run; keep the standard CTest and 12-view optical
	// manifest isolated. No supplied labels, seats, 3D device or saved bank.
	if (cliArgs.contains("--schematic-boundaries")) {
		const auto boundary=[&]() -> bool {
			// (x,y) in editor DIP, quarter turns, signed electrical stage.
			// A negative number means a reversed pair member, NOT a rotation.
			constexpr int pose[][4] = {
				{80,64,2,0}, // CH1
				{224,64,0,1}, // R1
				{224,176,2,-1}, // R2
				{368,64,0,2}, // R3
				{512,64,0,3}, // R4
				{512,176,2,-3}, // R5
				{656,64,1,4}, // R6
				{656,288,2,5}, // R7
				{656,400,0,-5}, // R8
				{512,288,2,6}, // R9
				{368,288,2,7}, // R10
				{368,400,0,-7}, // R11
				{224,288,2,8}, // R12
				{80,288,2,9}, // R13
				{80,400,0,-9}, // R14
				{80,176,3,10}, // R15
				{368,176,0,11}, // R16
			};
			const auto name=[](int i){ return i ? QString("R%1").arg(i) : QStringLiteral("CH1"); };
			QJsonObject observed;
			const auto tick=[&](const QString& key,bool ok,const QString& note,bool photo=false) {
				const auto file=photo?snap("boundary_"+key+".png"):QString{};
				ok &= !photo || QImageReader(file).size().isValid();
				const bool measured=ok && (key=="rise" || key=="fall" || key=="redo9" || key=="redo10");
				const auto summary=measured ? QString::fromUtf8(QJsonDocument(observed).toJson(QJsonDocument::Compact)) : note;
				addCheck("sch_limit_"+key,ok,summary,file);
				return ok;
			};
			const auto drawing=[&]() {
				return QVariantList{prop("parts"),prop("wires"),prop("nets")};
			};
			const auto cold=[&]() {
				return blocked() && prop("ticketRevision").toString().isEmpty() &&
					prop("approved").toMap().isEmpty() && prop("plan").toMap().isEmpty();
			};
			const auto axes=[&](int i,int turn) {
				const QPointF offset[]={{50.,0.},{0.,50.},{-50.,0.},{0.,-50.}};
				const auto body=itemCenter("edBody_"+name(i));
				const auto a=itemCenter("edPin_"+name(i)+"_a");
				const auto b=itemCenter("edPin_"+name(i)+"_b");
				return body.x()>0. && body.y()>0. && QLineF(body-offset[turn],a).length()<.5 &&
					QLineF(body+offset[turn],b).length()<.5;
			};
			const auto place=[&](int i) {
				auto* pad=item("edBoard");
				const auto& xy=pose[i];
				if (!pad || pad->width()<725 || pad->height()<442 ||
					!add(i?"R":"CH1",xy[0]/pad->width(),xy[1]/pad->height())) return false;
				for (int t=0;t<xy[2];++t) if (!click("edTurn")) return false;
				const auto part=prop("chosen").toMap();
				return part.value("id").toString()==name(i) && part.value("turn").toInt()==xy[2] && axes(i,xy[2]);
			};
			const auto extend=[&](int i) {
				const QString prev=i==15?"R13_b":"R15_b";
				return wire("CH1_b",prev) && place(i) && wire(prev,name(i)+"_a") && wire(name(i)+"_b","CH1_b");
			};
			const auto back=[&](int count) {
				for (int i=0;i<count;++i) if (!click("edBack") || !cold()) return false;
				return true;
			};
			// Explicit expected partition and physical witnesses, independent
			// of the order of Qt delegates and of the placement implementation.
			const auto expected=[&](int stages) {
				const auto hole=[&](int col,int k) {
					return QString("H:%1:%2").arg(col).arg(stages==9?1+6*k:61-6*k);
				};
				Located result{{"CH1.a",hole(0,0)},{"CH1.b",hole(stages==9?0:4,stages)}};
				for (int i=1;i<=stages+5;++i) {
					const int s=pose[i][3], n=std::abs(s), col=s<0?2:n%2?4:0;
					result[name(i)+".a"]=hole(col,s<0?n:n-1);
					result[name(i)+".b"]=hole(col,s<0?n-1:n);
				}
				return result;
			};
			const auto partition=[&](int stages,bool withoutR14=false) {
				const auto net=prop("nets").toMap();
				// Logical roles for the two excessive sketches; do not make
				// up an out-of-board hole for the eleventh stage.
				QMap<QString,int> role{{"CH1.a",0},{"CH1.b",stages}};
				for (int i=1;i<=stages+5;++i) {
					if (withoutR14 && i==14) continue;
					const int s=pose[i][3], n=std::abs(s);
					role[name(i)+".a"]=s<0?n:n-1;
					role[name(i)+".b"]=s<0?n-1:n;
				}
				if (net.keys()!=role.keys() || net.value("CH1.a").toString()!="V+" || net.value("CH1.b").toString()!="0") return false;
				for (auto a=role.cbegin();a!=role.cend();++a)
					for (auto b=role.cbegin();b!=role.cend();++b)
						if (net[a.key()].toString().isEmpty() ||
							((a.value()==b.value())!=(net[a.key()]==net[b.key()]))) return false;
				return true;
			};
			const auto shown=[&](int n) {
				const auto plan=prop("plan").toMap();
				Located seen;
				for (const auto& v:plan.value("assignments").toList()) {
					const auto m=v.toMap();
					seen[m.value("id").toString()+"."+m.value("pin").toString()]=m.value("hole").toString();
				}
				for (const auto& v:plan.value("jumpers").toList()) {
					const auto m=v.toMap();
					const auto from=m.value("from").toString();
					if (from!="PSU_CH1_POS" && from!="PSU_CH1_NEG") return false;
					seen[from=="PSU_CH1_POS"?"CH1.a":"CH1.b"]=m.value("to").toString();
				}
				return ready() && partition(n) && seen==expected(n) &&
					plan.value("assignments").toList().size()==2*(n+5) && plan.value("jumpers").toList().size()==2;
			};
			// Undo can retire and rebuild pointer-valued geometry. Compare
			// bytes, materials, transforms, paths and identities, not addresses.
			const auto meshes=[&]() {
				QVariantList result;
				for (const auto& entry:bridge.dynamicMeshes()) {
					auto m=entry.toMap();
					for (const auto* k:{"packageGeometry","cableGeometry"}) {
						if (!m.contains(k)) continue;
						const auto* g=m.take(k).value<QQuick3DGeometry*>();
						if (!g || g->vertexData().isEmpty()) return QVariantList{};
						m[k]=QVariantList{g->objectName(),g->stride(),g->vertexData(),g->indexData()};
					}
					result.append(m);
				}
				return result;
			};
			const auto physical=[&](int n) {
				auto copy=bridge.state();
				if (!isolated() || !copy.psu.ch1On || copy.psu.ch2On || copy.psu.mode ||
					copy.psu.voltage!=5. || copy.psu.ilimit!=.1 || copy.wires.size()!=2 ||
					int(copy.comps.size())!=n+5 || !bridge.canUndo() || bridge.canRedo()) return false;
				Located seen;
				for (const auto& c:copy.comps) {
					if (c.kind!="R" || c.nominal!=1000. || c.actual!=1000. || !c.failure.empty() ||
						!c.lifted.empty() || c.pinADisconnected || c.pinBDisconnected) return false;
					const auto key=QString::fromStdString(c.id);
					seen[key+".a"]=QString::fromStdString(c.a);
					seen[key+".b"]=QString::fromStdString(c.b);
				}
				for (const auto& w:copy.wires) {
					const bool pos=w.a=="PSU_CH1_POS";
					if ((!pos && w.a!="PSU_CH1_NEG") || w.color!=(pos?0:1)) return false;
					seen[pos?"CH1.a":"CH1.b"]=QString::fromStdString(w.b);
				}
				if (seen!=expected(n)) return false;
				const auto before=snapshot();
				copy.psu.on=true;
				copy.solverBackend="mna";
				const auto solution=lab::solveBench(copy);
				const double amps=5./(n==9?6500.05:7500.05);
				if (!solution.ok || !solution.dc.ok || int(solution.compDiags.size())!=n+5 ||
					!(std::abs(solution.psuIout-amps)<1.e-8)) return false;
				QJsonArray branches;
				for (int i=1;i<=n+5;++i) {
					const int stage=pose[i][3];
					const double current=amps*(stage<0?-.5:stage%2?.5:1.);
					const auto& d=solution.compDiags;
					const auto key=name(i).toStdString();
					const auto hit=std::find_if(d.begin(),d.end(),[&](const auto& a){ return a.id==key; });
					if (hit==d.end() || hit->openBranch || !(std::abs(hit->currentA-current)<1.e-8) ||
						!(std::abs(hit->voltageV-1000.*current)<1.e-5)) return false;
					branches.append(QJsonObject{{"id",name(i)},{"V",hit->voltageV},{"A",hit->currentA}});
				}
				QJsonObject anchors;
				for (auto k=seen.cbegin();k!=seen.cend();++k) anchors.insert(k.key(),k.value());
				observed=QJsonObject{{"stages",n},{"liveOn",bridge.state().psu.on},{"anchors",anchors},
					{"copyA",solution.psuIout},{"copyBranches",branches}};
				return snapshot()==before && isolated();
			};
			// The toolbar buttons have no objectName. Demand one visible
			// clickable glyph instead of issuing undo()/redo() on the bridge.
			const auto toolbar=[&](bool redo) {
				if (item("edBoard") || !win->property("benchShortcuts").toBool()) return false;
				const QString glyph=redo?QStringLiteral("\u21B7"):QStringLiteral("\u21B6");
				QList<QQuickItem*> pending{win->contentItem()};
				QQuickItem* action=nullptr;
				while (!pending.isEmpty()) {
					auto* q=pending.takeLast();
					if (!q->isVisible()) continue;
					if (q->isEnabled() && q->metaObject()->indexOfSignal("clicked()")>=0 &&
						q->property("text").toString()==glyph) {
						if (action) return false;
						action=q;
					}
					pending.append(q->childItems());
				}
				if (!action) return false;
				const auto center=action->mapToScene(QPointF(.5*action->width(),.5*action->height()));
				if (!QRectF(0,0,win->width(),win->height()).contains(center)) return false;
				const auto prior=bridge.schematicBenchRevision();
				sendQtMouseClick(win,center);
				return bridge.schematicBenchRevision()!=prior;
			};
			const auto start=[&]() {
				if (!open() || !cableCount(0,0) || !cold() || !originalState()) return false;
				for (int i=0;i<=14;++i) if (!place(i)) return false;
				QString prev="CH1_a";
				for (int g=1;g<=13;g+=3) {
					if (!wire(prev,name(g)+"_a") || !wire(name(g)+"_a",name(g+1)+"_b") ||
						!wire(name(g)+"_b",name(g+1)+"_a")) return false;
					prev=name(g)+"_b";
					if (g<13) {
						if (!wire(prev,name(g+2)+"_a")) return false;
						prev=name(g+2)+"_b";
					}
				}
				return wire(prev,"CH1_b") && cableCount(15,20) && partition(9) &&
					prop("history").toList().size()==40 && originalState();
			};
			const auto apply=[&](int n) {
				if (!click("edApply") || !waitDialog(false) || win->property("schematicPanelOpen").toBool() ||
					win->property("activeView").toString()!="Protoboard" || !clearInspect() || !physical(n) ||
					!edCamera(-79.,-6.,.33).contains("pitch")) return false;
				const auto v=numbers("schematicViewportRect",4);
				const QRectF viewport(v.value(0),v.value(1),v.value(2),v.value(3));
				if (!viewport.isValid() || !QRectF(0.,0.,win->width(),win->height()).contains(viewport)) return false;
				const auto anchors=expected(n);
				for (const auto& hole:anchors)
					if (!viewport.contains(projectHole(win,bridge,hole)) ||
						!viewport.contains(edAtHeight(hole,.0055))) return false;
				return true;
			};
			const auto emptyWithRedo=[&]() { return originalState() && isolated() && bridge.canRedo(); };
			const auto close=[&]() { return click("edCancel") && waitDialog(false); };
			if (!tick("nine",start(),"9 stages: 14 resistors, 20 links, 40-entry local undo bound",true)) return false;
			const auto nine=drawing();
			if (!tick("rise",click("edPreview") && shown(9) && apply(9),
				"30 contacts; CH1+ 0:1 to CH1- 0:55, five reversed half currents on MNA copy",true)) return false;
			const auto saved9=snapshot();
			const auto mesh9=meshes();
			const auto rev9=bridge.schematicBenchRevision();
			const auto still9=[&]() {
				return !mesh9.isEmpty() && saved9==snapshot() && mesh9==meshes() &&
					bridge.schematicBenchRevision()==rev9 && bridge.canUndo() && !bridge.canRedo() && isolated();
			};
			if (!tick("occupied",open() && drawing()==nine && extend(15) && partition(10) &&
				cableCount(16,21) && click("edPreview") && problem("ocupada") && still9() && enabled("edUndoBoard"),
				"The new tenth stage cannot replace the first network",true)) return false;
			const auto ten=drawing();
			if (!tick("unmount",click("edUndoBoard") && emptyWithRedo() && cold() && !enabled("edUndoBoard") &&
				drawing()==ten,"3D undo leaves newer drawing and exact empty bank")) return false;
			const auto emptyRev=bridge.schematicBenchRevision();
			const auto preserved=[&]() {
				return emptyWithRedo() && emptyRev==bridge.schematicBenchRevision();
			};
			if (!tick("before_turn",click("edPreview") && shown(10) && preserved(),"Pre-edit ticket")) return false;
			const auto doc=prop("approved").toMap();
			const auto ticket=prop("plan").toMap().value("previewToken").toString();
			if (!tick("turn",click("edBody_R15") && click("edTurn") && cold() &&
				axes(15,0) && drawing()!=ten &&
				click("edPreview") && shown(10) && doc==prop("approved").toMap() &&
				ticket!=prop("plan").toMap().value("previewToken").toString() &&
				back(1) && drawing()==ten && axes(15,3) && preserved(),"R15 turns 270 to 0 degrees; same electrical intent, fresh ticket")) return false;
			if (!tick("prune",click("edBody_R1") && click("edRemove") && cableCount(15,17) &&
				back(1) && drawing()==ten && click("edNew") && cableCount(0,0) && back(1) &&
				drawing()==ten && preserved(),"Restore all four links, R1 vs R10..R15, and undo New")) return false;
			if (!tick("before_depth",click("edPreview") && shown(10) && preserved(),"New ticket before invalid extension")) return false;
			const auto prior=prop("plan").toMap().value("previewToken").toString();
			if (!tick("eleven16",extend(16) && cableCount(17,22) && partition(11) && click("edPreview") &&
				problem("10 etapas") && cold() && preserved(),
				"11 stages, 16 parts: reject complete network, no partial build",true)) return false;
			const auto over=drawing();
			if (!tick("eleven15",click("edBody_R14") && click("edRemove") && cableCount(16,20) &&
				partition(11,true) && click("edPreview") && problem("10 etapas") &&
				cold() && preserved(),"11 stages still invalid at 15 parts; no dangling leads",true)) return false;
			if (!tick("recover",back(1) && drawing()==over && back(4) && drawing()==ten &&
				errorCode(bridge.applySchematicBuild(doc,prior))=="stale_preview" && cold() && preserved(),
				"Exact draft recovered; failed previews consumed old ticket without dropping redo")) return false;
			if (!tick("redo9",close() && toolbar(true) && saved9==snapshot() && mesh9==meshes() && physical(9) &&
				open() && drawing()==ten && cold() && !enabled("edUndoBoard"),
				"Real toolbar redo rebuilds the old 9-stage network and geometry, not the new 10-stage drawing")) return false;
			if (!tick("return10",close() && toolbar(false) && emptyWithRedo() && open() && drawing()==ten &&
				click("edPreview") && shown(10) && emptyWithRedo(),"Toolbar undo and new preview leave redo available",true)) return false;
			if (!tick("fall",apply(10),"32 contacts; CH1+ 0:61 to CH1- 4:1, copied MNA, redo invalidated",true)) return false;
			const auto saved10=snapshot();
			const auto mesh10=meshes();
			if (!tick("rewind",open() && drawing()==ten && back(7) && drawing()==nine && enabled("edUndoBoard") &&
				saved10==snapshot() && !mesh10.isEmpty() && mesh10==meshes() && click("edUndoBoard") &&
				emptyWithRedo() && drawing()==nine && cold(),"Seven local edits undone independently of the complete 3D build",true)) return false;
			if (!tick("redo10",close() && toolbar(true) && saved10==snapshot() && mesh10==meshes() && physical(10),
				"Redo now restores ten stages, not the discarded nine-stage redo")) return false;
			return toolbar(false) && open() && drawing()==nine && cold() && !enabled("edUndoBoard") &&
				close() && click("btnSchematicPanel") && emptyWithRedo();
		};
		const bool complete=boundary();
		addCheck("sch_limit_complete",complete,"Two independent histories; no shared scene persisted");
		return;
	}
	photographs("empty",{});
	const bool first=open() && cableCount(0,0) && blocked() && originalState();
	addCheck("sch_blank_document",first,"2D/KiCad > Dibujar; no preset imported",snap("editor_blank.png"));
	if (!first) return;
	const auto unchanged = [&]() {
		return originalState() && isolated();
	};
#include "schematic_n04_ui.inc"
	const auto rejected=[&](const QString& k,const QString& note,bool ok) {
		const auto path=snap("editor_reject_"+k+".png");
		addCheck("sch_reject_"+k,ok && unchanged(),note+" | "+prop("message").toString(),path);
	};
	rejected("empty","No invisible source",click("edPreview") && problem("CH1"));
	rejected("unsupported","No fake part",click("edUnsupported") && problem("adaptador") && cableCount(0,0));

	// The source, R1 and second element are placed by pointer; V+/0 and
	// the intermediate node are never supplied by the test to the editor.
	const auto draw = [&](const QString& kind,bool highPass=false) {
		const auto second=kind=="R"?QStringLiteral("R2"):QStringLiteral("C1");
		if (highPass) return cableCount(0,0) && add("CH1",.13,.56) && click("edTurn") &&
			add("C",.50,.22) && add("R",.87,.56) && click("edTurn") &&
			wire("CH1_a","C1_a") && wire("C1_b","R1_a") && wire("R1_b","CH1_b") &&
			cableCount(3,3) && blocked() && unchanged();
		return cableCount(0,0) &&
			add("CH1",.13,.56) && click("edTurn") &&
			add("R",.50,.22) &&
			add(kind,.87,.56) && click("edTurn") &&
			wire("CH1_a","R1_a") && wire("R1_b",second+"_a") &&
			wire(second+"_b","CH1_b") && cableCount(3,3) && blocked() && unchanged();
	};
	// Exercise K07 on the native editor, not a detached QML fixture. Activate
	// only the Qt scene's focus scope so keys bubble through the actual window
	// in this non-activating test; never focus the desktop or a result by hand.
	const auto checkReview = [&]() {
		const auto* held=QGuiApplication::focusWindow();
		auto* scene=win->contentItem();
		const bool hadFocus=scene->hasFocus();
		const auto restore=qScopeGuard([&] { scene->setFocus(hadFocus,Qt::OtherFocusReason); });
		scene->setFocus(true,Qt::OtherFocusReason);
		const auto key=[&](int code) {
			QKeyEvent down(QEvent::KeyPress,code,Qt::NoModifier),up(QEvent::KeyRelease,code,Qt::NoModifier);
			QCoreApplication::sendEvent(win,&down);
			QCoreApplication::sendEvent(win,&up);
			waitRenderedFrames(win,1);
		};
		const auto focused=[&](const QString& name) {
			auto* q=item(name);
			return q && q->hasActiveFocus() && q->window()==win;
		};
		const auto waitFor=[&](const QString& name) {
			QElapsedTimer timer;
			timer.start();
			while (!focused(name) && timer.elapsed()<1200) waitRenderedFrames(win,1);
			return focused(name);
		};
		const auto document=[&]() {
			return QVariantList{prop("parts"),prop("wires"),prop("netLabels"),prop("nets"),
				prop("history"),prop("redoHistory")};
		};
		const auto before=document();
		const auto revision=bridge.schematicBenchRevision();
		const bool redo=bridge.canRedo();
		const auto intact=[&]() {
			return blocked() && unchanged() && document()==before && revision==bridge.schematicBenchRevision() &&
				bridge.canRedo()==redo && QGuiApplication::focusWindow()==held;
		};
		const bool selected=problem("Cortocircuito") && click("edBody_R2") &&
			prop("selected").toString()=="R2" && focused("edBoard");
		if (selected) key(Qt::Key_F7);
		const bool opened=selected && waitFor("edReviewResults") &&
			item("edReviewResults")->property("count").toInt()==2 &&
			item("edReviewResults")->property("currentIndex").toInt()==0 &&
			item("edReviewPin_CH1_b") && item("edReviewPin_CH1_b")->property("text").toString().contains("Cortocircuito");
		const auto panel=snap("editor_review_short.png");
		if (opened) key(Qt::Key_Escape);
		const bool cancelled=opened && waitFor("edBoard") && !item("edReviewResults") &&
			prop("selected").toString()=="R2" && intact();
		addCheck("sch_review_cancel",cancelled && QImageReader(panel).size().isValid(),
			QString("CH1 short: R2 selected=%1; F7 opened two findings=%2; Esc restored selection and focus=%3")
				.arg(selected).arg(opened).arg(cancelled),panel);
		if (!cancelled) return false;

		key(Qt::Key_F7);
		if (!waitFor("edReviewResults")) return false;
		key(Qt::Key_Down);
		if (!focused("edReviewResults") || item("edReviewResults")->property("currentIndex").toInt()!=1) return false;
		key(Qt::Key_Return);
		const auto net=prop("nets").toMap().value("CH1.b").toString();
		const auto located=[&]() {
			return focused("edPin_CH1_b") && item("edReviewMark_CH1_b") && !item("edReviewResults") &&
				prop("selected").toString().isEmpty() && prop("selectedWire").toInt()==-1 &&
				prop("pendingPin").toString().isEmpty() && problem("CH1.b") && problem("Cortocircuito") &&
				!net.isEmpty() && net==prop("markedNet").toString() && intact();
		};
		const bool jumped=waitFor("edPin_CH1_b") && located();
		if (jumped) key(Qt::Key_Right);
		const bool stayed=jumped && located();
		if (stayed) key(Qt::Key_Delete);
		const auto destination=snap("editor_review_pin.png");
		const bool safe=stayed && located() && QImageReader(destination).size().isValid();
		addCheck("sch_review_pin",safe,
			QString("Down/Enter CH1.b=%1; Right kept drawing=%2; Delete safe=%3; %4")
				.arg(jumped).arg(stayed).arg(safe).arg(prop("message").toString()),destination);
		return safe;
	};
	const auto checkWireEditing = [&]() {
		rejected("dangling","Removed through both pins",
			wire("R1_b","R2_a") && cableCount(3,2) && click("edPreview") && problem("Pin libre"));
		rejected("short","CH1+ and CH1- bridged",
			click("edBack") && wire("CH1_a","CH1_b") && cableCount(3,4) &&
			click("edPreview") && problem("Cortocircuito"));
		if (!checkReview()) return false;
		rejected("bypass","Both R1 legs tied",
			click("edBack") && wire("R1_a","R1_b") && click("edPreview") && problem("mismo nodo"));
		const bool removed=click("edBack") && click("edBody_R2") && click("edRemove") && cableCount(2,1)
			&& click("edBack") && cableCount(3,3);
		addCheck("sch_remove_restore",removed && unchanged(),"Deleting a symbol removes exactly two incident wires");
		const auto old=prop("parts").toList();
		const auto first=itemCenter("edBody_R1");
		const bool staged=click("edPreview") && ready();
		sendQtMouseDrag(win,first,first+QPointF(32.,32.),6);
		const bool shifted=QLineF(first,itemCenter("edBody_R1")).length()>16.;
		const bool reverted=blocked() && cableCount(3,3) && click("edBack") &&
			prop("parts").toList()==old && QLineF(first,itemCenter("edBody_R1")).length()<1.;
		addCheck("sch_move_cancels_ticket",staged && shifted && reverted && unchanged(),
				 "Drag: same connections, new coordinates, no implicit apply");
		const bool cancel=click("edPreview") && ready() && click("edCancel") &&
			waitDialog(false) && unchanged() && open() && cableCount(3,3) && blocked();
		addCheck("sch_cancel",cancel,"Closing revokes the UI preview, preserves only the local drawing");
		return removed && staged && shifted && reverted && cancel;
	};
	const auto checkInvalidation=[&]() {
		// The only injected component is a foreign edit, never a solution.
		// It must block the pending plan; it is removed by exactly one undo.
		const bool staged=click("edPreview") && ready();
		const auto token=prop("plan").toMap().value("previewToken").toString();
		const auto draft=prop("approved").toMap();
		const bool inserted=bridge.upsertComponent("EXT1","R","H:4:19","H:4:27",2200.);
		waitRenderedFrames(win,2);
		const auto changed=snapshot();
		const auto response=bridge.applySchematicBuild(draft,token);
		const bool conflict=blocked() && changed!=original && bridge.state().comps.size()==1 &&
			errorCode(response)=="bench_not_empty" && snapshot()==changed;
		addCheck("sch_foreign_edit",staged && inserted && conflict,
				 "Foreign resistor: disabled Apply and no overwrite",snap("editor_foreign.png"));
		if (!inserted) return false;
		bridge.undo();
		waitRenderedFrames(win,2);
		const bool undone=unchanged() && blocked() && bridge.canRedo();
		addCheck("sch_restore_foreign",undone,"One undo restores the exact original bank and redo");
		if (!undone) return false;
		// Do not consume the ticket while the foreign board is visible!
		// The old occupied-board case consumed it before Undo. A -> B -> A
		// must invalidate it even when A is byte-identical and empty again.
		const auto untouchedAba=[&]() {
			if (!click("edPreview") || !ready() || !bridge.canRedo()) return false;
			const auto atA=bridge.schematicBenchRevision();
			const auto docA=prop("approved").toMap();
			const auto ticketA=prop("plan").toMap().value("previewToken").toString();
			if (atA.isEmpty() || ticketA.isEmpty() || docA.isEmpty() || !bridge.redo()) return false;
			waitRenderedFrames(win,2);
			const auto atB=bridge.schematicBenchRevision();
			const bool away=atB!=atA && snapshot()==changed && blocked() &&
				prop("ticketRevision").toString().isEmpty() && !prop("canRevert").toBool();
			if (!bridge.undo()) return false;
			waitRenderedFrames(win,2);
			const auto atA2=bridge.schematicBenchRevision();
			if (!away || atA2==atA || atA2==atB || !unchanged() || !blocked() ||
				!bridge.canRedo() || prop("revision").toString()!=atA2) return false;
			const auto refused=bridge.applySchematicBuild(docA,ticketA);
			const bool intact=errorCode(refused)=="stale_preview" &&
				refused.value("assignments").toList().isEmpty() && refused.value("jumpers").toList().isEmpty() &&
				refused.value("previewToken").toString().isEmpty() && unchanged() &&
				bridge.schematicBenchRevision()==atA2 && bridge.canRedo();
			if (!intact || !bridge.redo()) return false;
			const bool sameForeign=snapshot()==changed;
			const bool back=bridge.undo();
			waitRenderedFrames(win,2);
			return sameForeign && back && unchanged() && blocked() && bridge.canRedo();
		};
		const bool abaOK=untouchedAba();
		addCheck("sch_unspent_preview_aba",abaOK,"Blank > foreign > identical blank, untouched token expired, redo preserved");
		if (!abaOK) return false;
		const bool fresh=click("edPreview") && ready();
		const auto signedToken=prop("plan").toMap().value("previewToken").toString();
		const auto doc=prop("approved").toMap();
		auto changedDoc=doc;
		auto source=doc.value("source").toMap();
		source["volts"]=3.3;
		changedDoc["source"]=source;
		const bool stale=errorCode(bridge.applySchematicBuild(changedDoc,signedToken))=="stale_preview" &&
			errorCode(bridge.applySchematicBuild(doc,signedToken))=="stale_preview";
		const auto attempt=[&](const QVariant& bad) {
			auto malformed=doc;
			auto supply=malformed.value("source").toMap();
			supply["volts"]=bad;
			malformed["source"]=supply;
			return errorCode(bridge.previewSchematicBuild(malformed))=="source";
		};
		const bool types=attempt(QStringLiteral("5")) && attempt(true);
		const bool again=click("edApply") && problem("venció") && cableCount(3,3);
		const bool noChange=unchanged() && bridge.canRedo();
		addCheck("sch_stale_document",fresh && stale && again && noChange,
				 "Rejected changed voltage, consumed token, obsolete UI and no undo/redo damage");
		addCheck("sch_strict_source",types && noChange,"QVariant QString and bool are not voltages");
		return staged && conflict && fresh && stale && again && noChange && types;
	};

	const auto junctionMarks=[&]() -> QVariantList {
		auto* traces=item("edTraces");
		if (!traces) return {};
		const auto marks=traces->property("junctions");
		return (marks.metaType()==QMetaType::fromType<QJSValue>() ? marks.value<QJSValue>().toVariant() : marks).toList();
	};
	// A visual crossing is not a junction. Connect the two nets explicitly
	// after the crossing, then remove only that extra wire in reverse.
	const bool crossingParts=add("R",.15,.50) && add("R",.85,.50) &&
		add("R",.50,.19) && click("edTurn") && add("R",.50,.81) && click("edTurn");
	if (crossingParts) {
		const auto a=itemCenter("edPin_R1_b"), b=itemCenter("edPin_R2_a");
		const auto c=itemCenter("edPin_R3_b"), d=itemCenter("edPin_R4_a");
		const bool crosses=std::abs(a.y()-b.y())<1. && std::abs(c.x()-d.x())<1. &&
			a.x()<c.x() && c.x()<b.x() && c.y()<a.y() && a.y()<d.y();
		const auto joined=[&](bool shouldJoin) {
			const auto net=prop("nets").toMap();
			return net.size()==8 && net.value("R1.b")==net.value("R2.a") &&
				net.value("R3.b")==net.value("R4.a") &&
				(net.value("R1.b")==net.value("R4.a"))==shouldJoin;
		};
		const bool separate=crosses && wire("R1_b","R2_a") && wire("R3_b","R4_a") &&
			cableCount(4,2) && joined(false) && junctionMarks().isEmpty();
		const auto photo=snap("editor_crossing.png");
		const bool tied=wire("R1_b","R4_a") && joined(true);
		const bool separateAgain=wire("R4_a","R1_b") && joined(false) && cableCount(4,2);
		addCheck("sch_crossing",separate && tied && separateAgain && unchanged(),
				 "Crossing has no junction dot; explicit join and reverse-order removal",photo);
	} else addCheck("sch_crossing",false,"Missing symbol");
	if (!click("edNew") || !cableCount(0,0)) return;

	// Regression: three collinear paths; the return once masked the entire
	// positive conductor after mirroring CH1 and R1. Measure actual pixels,
	// not a QML callback or node count, before clearing this scratch sketch.
	const bool inLine=add("CH1",.14,.50) && click("edTurn") && click("edTurn") &&
		add("R",.50,.50) && click("edTurn") && click("edTurn") && add("C",.86,.50) &&
		wire("CH1_a","R1_a") && wire("R1_b","C1_a") && wire("C1_b","CH1_b") &&
		click("edPreview") && ready() && unchanged();
	const auto lanesImage=snap("editor_collinear.png");
	const QImage row(lanesImage);
	const auto* board=item("edBoard");
	bool positive=false,midpoint=false,negative=false;
	if (inLine && !row.isNull() && board && win->width()>0 && win->height()>0) {
		const double sx=double(row.width())/win->width(), sy=double(row.height())/win->height();
		const int x=qRound(itemCenter("edBody_R1").x()*sx);
		const int y0=qRound(board->mapToScene(QPointF(0.,0.)).y()*sy);
		const int y1=qRound(board->mapToScene(QPointF(0.,board->height())).y()*sy);
		if (x>=0 && x<row.width() && y0>=0 && y1<=row.height()) {
			for (int y=y0;y<y1;++y) {
				const auto c=row.pixelColor(x,y);
				const auto nearInk=[&](int r,int g,int b) {
					return std::abs(c.red()-r)<=16 && std::abs(c.green()-g)<=16 && std::abs(c.blue()-b)<=16;
				};
				positive |= nearInk(178,66,36);
				midpoint |= nearInk(8,119,98);
				negative |= nearInk(52,90,186);
			}
		}
	}
	addCheck("sch_independent_collinear_traces",inLine && positive && midpoint && negative,
			 QString("R1 centerline V+=%1 N1=%2 return=%3").arg(positive).arg(midpoint).arg(negative),lanesImage);
	if (!click("edNew") || !cableCount(0,0)) return;

	const auto enterR1AndPreview=[&]() {
		// Deliberately leave the field by clicking R2, not with Return.
		// The pending numeric edit belongs to R1 only.
		if (!click("edBody_R1") || !click("edValue")) return false;
		auto* field=item("edValue");
		if (!field || field->window()!=win || !field->hasFocus()) return false;
		const auto* held=QGuiApplication::focusWindow();
		// A capture window never requests OS focus. Route Qt events only
		// to its clicked field if no window-level focus item is available.
		const bool local=!field->hasActiveFocus();
		QObject* receiver=local ? static_cast<QObject*>(field) : static_cast<QObject*>(win);
		const auto key=[&](int k, const QString& text = QString()) {
			QKeyEvent down(QEvent::KeyPress,k,Qt::NoModifier,text);
			QKeyEvent up(QEvent::KeyRelease,k,Qt::NoModifier,text);
			QCoreApplication::sendEvent(receiver,&down);
			QCoreApplication::sendEvent(receiver,&up);
		};
		key(Qt::Key_End);
		for (int i=0;i<4;++i) key(Qt::Key_Backspace);
		key(Qt::Key_2,"2"); key(Qt::Key_2,"2"); key(Qt::Key_0,"0"); key(Qt::Key_0,"0");
		if (field->property("text").toString()!="2200") return false;
		if (local) {
			QFocusEvent leave(QEvent::FocusOut,Qt::MouseFocusReason);
			QCoreApplication::sendEvent(field,&leave);
		}
		return click("edBody_R2") && click("edPreview") && ready() &&
			QGuiApplication::focusWindow()==held;
	};
	const auto checkEntry=[&]() {
		if (!enterR1AndPreview()) return false;
		const auto received=prop("approved").toMap().value("elements").toList();
		QMap<QString,double> values;
		for (const auto& elem:received) {
			const auto e=elem.toMap();
			values[e.value("id").toString()]=e.value("value").toDouble();
		}
		const bool matched=values.size()==2 && values.value("R1")==2200. && values.value("R2")==1000.;
		return matched && click("edBack") && blocked() && unchanged();
	};


	const auto drawingNow=[&]() { return QVariantList{prop("parts"),prop("wires"),prop("nets")}; };
	const auto rejectedImport=[&](const QString& ref) {
		const auto before=drawingNow();
		const auto history=prop("history"), redo=prop("redoHistory");
		const auto state=snapshot();
		const auto rev=bridge.schematicBenchRevision();
		return click("edFrom3D") && problem(ref) && before==drawingNow() &&
			history==prop("history") && redo==prop("redoHistory") &&
			state==snapshot() && rev==bridge.schematicBenchRevision();
	};
	enum class ImportCase { Blank, Preserve, SplitRail, Reversed };
	const auto syncFromBoard=[&](ImportCase mode) {
		const bool blankFirst=mode==ImportCase::Blank, aliases=mode==ImportCase::SplitRail;
		const auto prior=drawingNow();
		auto expected=prop("nets").toMap();
		if (mode==ImportCase::Reversed) {
			const auto oldA=expected.value("R1.a");
			expected["R1.a"]=expected.value("R1.b");
			expected["R1.b"]=oldA;
		}
		const auto state=snapshot();
		const auto revision=bridge.schematicBenchRevision();
		const bool undo=bridge.canUndo(), redo=bridge.canRedo();
		if (blankFirst && (!click("edNew") || !cableCount(0,0))) return false;
		const auto baseline=drawingNow();
		if (!click("edFrom3D") || prop("warning").toBool() || !blocked()) return false;
		const auto imported=drawingNow();
		const auto nets=prop("nets").toMap();
		const auto parts=prop("parts").toList();
		const auto& b=bridge.state();
		if (parts.size()!=int(b.comps.size()+1) || nets.size()!=2*parts.size() ||
			nets.keys()!=expected.keys() || nets.value("CH1.a").toString()!="V+" || nets.value("CH1.b").toString()!="0") return false;
		// Names N1, N2, ... may change. The equivalence of every pair may not.
		for (const auto& p:expected.keys()) for (const auto& q:expected.keys()) {
			if ((expected.value(p)==expected.value(q))!=(nets.value(p)==nets.value(q))) return false;
		}
		QMap<QString,QVariantMap> rows;
		for (const auto& variant:parts) {
			const auto row=variant.toMap();
			rows[row.value("id").toString()]=row;
		}
		const auto source=rows.value("CH1");
		if (source.value("rawA").toString()!=(aliases?"PSU_POS":"PSU_CH1_POS") ||
			source.value("rawB").toString()!=(aliases?"PSU_NEG":"PSU_CH1_NEG") ||
			source.value("value").toDouble()!=b.psu.voltage ||
			source.value("limitAmps").toDouble()!=b.psu.ilimit) return false;
		for (const auto& c:b.comps) {
			const auto row=rows.value(QString::fromStdString(c.id));
			if (row.value("rawA").toString().toStdString()!=c.a ||
				row.value("rawB").toString().toStdString()!=c.b ||
				row.value("kind").toString().toStdString()!=c.kind ||
				row.value("value").toDouble()!=c.nominal) return false;
		}
		if (blankFirst) {
			// Use the actual pin locator of the linked drawing, not an
			// independent draft with the same reference or a mocked bridge.
			const auto* held=QGuiApplication::focusWindow();
			auto* scene=win->contentItem();
			const bool hadFocus=scene->hasFocus();
			const auto priorTool=bridge.activeTool(), priorPart=bridge.selectedCompId();
			const auto restore=qScopeGuard([&] {
				bridge.setActiveTool(priorTool);
				bridge.setSelectedCompId(priorPart);
				scene->setFocus(hadFocus,Qt::OtherFocusReason);
			});
			scene->setFocus(true,Qt::OtherFocusReason);
			const auto address=rows.value("R1").value("rawB").toString();
			const auto beforeHistory=prop("history"), beforeRedo=prop("redoHistory");
			const auto intact=[&] {
				return state==snapshot() && imported==drawingNow() && revision==bridge.schematicBenchRevision() &&
					beforeHistory==prop("history") && beforeRedo==prop("redoHistory") &&
					bridge.canUndo()==undo && bridge.canRedo()==redo && QGuiApplication::focusWindow()==held;
			};
			const auto type=[&](int code, const QString& text) {
				QKeyEvent press(QEvent::KeyPress,code,Qt::NoModifier,text);
				QKeyEvent release(QEvent::KeyRelease,code,Qt::NoModifier,text);
				QCoreApplication::sendEvent(win,&press);
				QCoreApplication::sendEvent(win,&release);
			};
			const auto waitFocus=[&](const QString& name) {
				QElapsedTimer t;
				t.start();
				do {
					if (const auto* pin=item(name); pin && pin->hasActiveFocus()) return true;
					waitRenderedFrames(win,1);
				} while (t.elapsed()<1200);
				return false;
			};
			const bool query=prop("linkedCurrent").toBool() && click("edFindPin") && waitFocus("edNetQuery");
			addCheck("sch_linked_pin_query",query,"Linked pin keyboard search from an imported CP drawing");
			if (!query) return false;
			type(Qt::Key_R,"r"); type(Qt::Key_1,"1"); type(Qt::Key_Period,"."); type(Qt::Key_B,"b");
			waitRenderedFrames(win,2);
			const bool reached=item("edNetResults") && item("edNetResults")->property("count").toInt()==1 &&
				click("edTracePin") && waitDialog(false) && bridge.activeTool()=="trace_net" &&
				bridge.selectedCompId()=="R1" && bridge.tracedHole()==address &&
				win->property("activeView").toString()=="Protoboard" && intact();
			const auto copper=reached ? bridge.breadboardNetAt(address) : QVariantMap{};
			const auto pins=copper.value("terminals").toStringList().join("|");
			const bool exact=reached && copper.value("terminalCount").toInt()==2 &&
				pins.contains("R1.B") && pins.contains("C1.A");
			addCheck("sch_linked_pin_board",exact,address+" on R1.b: "+pins,snap("sch_linked_pin_board.png"));
			if (!exact) return false;
			const bool back=click("boardTraceToSchematic") && item("schTracedPin") &&
				item("schTracedPin")->property("text").toString().contains("R1.B") &&
				open() && prop("linkedCurrent").toBool() && prop("searchMark").toString()=="R1.b" &&
				prop("markedNet").toString()==nets.value("C1.a").toString() &&
				waitFocus("edPin_R1_b") && intact();
			addCheck("sch_linked_pin_return",back,
				"Desk, inspector and drawing share R1.b without changing the circuit, revision or draft history",
				snap("sch_linked_pin_return.png"));
			if (!back) return false;
		}
		return click("edBack") && baseline==drawingNow() &&
			click("edRedo") && imported==drawingNow() && click("edBack") &&
			(!blankFirst || click("edBack")) && prior==drawingNow() &&
			state==snapshot() && revision==bridge.schematicBenchRevision() &&
			undo==bridge.canUndo() && redo==bridge.canRedo();
	};

	// Cross-channel persistence. The editor builds CP, never LED. Load a project
	// generated from bench #8 while the original drawing stays open. Test paths
	// are unique within uiTestDir and do not refer to any user project.
	const auto fileStem=QDir(uiTestDir).absoluteFilePath("schematic_polar_"+id);
	const QString target=fileStem+"_saved.json";
	const QString source=fileStem+"_in.json";
	const auto targetUrl=QUrl::fromLocalFile(target).toString(QUrl::FullyEncoded);
	const auto readSaved=[](const QString& path) {
		QFile file(path);
		if (!file.open(QIODevice::ReadOnly)) return QByteArray{};
		const auto bytes=file.readAll();
		return file.error()==QFileDevice::NoError ? bytes : QByteArray{};
	};
	const auto seedInput=[&](const QByteArray& bytes) {
		QSaveFile seed(source);
		return seed.open(QIODevice::WriteOnly) && seed.write(bytes)==bytes.size() && seed.commit();
	};
	const auto savedProject=[&](const std::string& expected) {
		const auto bytes=readSaved(target);
		auto root=QJsonDocument::fromJson(bytes).object();
		const auto ext=root.take("schematicEditor").toObject();
		const auto physical=lab::parseBenchStateJson(bytes.toStdString());
		const QJsonObject expectedDrawing{{"version",1},
			{"parts",QJsonArray::fromVariantList(prop("parts").toList())},
			{"wires",QJsonArray::fromVariantList(prop("wires").toList())},
			{"footprints",QJsonObject::fromVariantMap(bridge.instanceFootprints())}};
		return physical && lab::benchStateToJson(*physical)==expected &&
			root==QJsonDocument::fromJson(QByteArray::fromStdString(expected)).object() &&
			ext==expectedDrawing;
	};
	const bool bare=!QFile::exists(source) && cableCount(0,0) && bridge.saveJson(source) &&
		readSaved(source).toStdString()==original && unchanged();
	addCheck("sch_legacy_save",bare,"The empty editor writes exactly the legacy bytes");
	if (!bare) return;
	const auto checkPolarHistory=[&](const std::string& assembled,const QVariantMap& approvedPlan) {
		const auto step=[&](bool ok) {
			if (ok) waitRenderedFrames(win,2);
			return ok && blocked() && cableCount(3,3);
		};
		const auto sameCp=[&]() {
			Located inspected;
			return snapshot()==assembled && validate("CP",approvedPlan,inspected,false);
		};
		if (!step(bridge.redo()) || !sameCp()) return false;
		// Replace the blank project, clear the bench by undo and reload from
		// disk. Recheck all six holes and three independent electrical clips.
		const auto footprints=bridge.kicadFootprintsForKind("R");
		if (footprints.size()<2 || !bridge.setInstanceFootprint("R1",footprints.constLast())) return false;
		const auto expectedFp=bridge.instanceFootprints();
		const auto originalDraft=drawingNow();
		const auto assembledRev=bridge.schematicBenchRevision();
		const bool written=expectedFp.value("R1").toString()==footprints.constLast() &&
			bridge.saveJson(targetUrl) && savedProject(assembled) &&
			assembledRev==bridge.schematicBenchRevision() && sameCp();
		const auto originalBytes=readSaved(target);
		// A different drawing really replaces the first one before we close
		// the editor. A stale in-memory CP draft cannot satisfy this test.
		const bool switched=written && step(bridge.undo()) && unchanged() && bridge.canRedo() &&
			bridge.instanceFootprints().isEmpty() && click("edNew") && draw("R") &&
			drawingNow()!=originalDraft && click("edCancel") && waitDialog(false);
		const auto otherDraft=drawingNow();
		const auto exactProject=[&]() {
			return sameCp() && drawingNow()==originalDraft && !prop("projectDetached").toBool() &&
				bridge.instanceFootprints()==expectedFp && blocked() &&
				prop("ticketRevision").toString().isEmpty() && prop("approved").toMap().isEmpty();
		};
		const bool reopened=switched && bridge.loadJson(targetUrl) && open() &&
			!bridge.canRedo() && exactProject();
		addCheck("sch_cp_project_reopen",reopened,
			"Saved CP -> undo to blank -> draw RR -> close and reopen; drawing, pins, turns, wires, footprints and clips");
		if (!reopened) return false;
		const bool restored=step(bridge.undo()) && unchanged() && bridge.canRedo() &&
			drawingNow()==otherDraft && bridge.instanceFootprints().isEmpty() &&
			step(bridge.redo()) && !bridge.canRedo() && exactProject();
		addCheck("sch_project_history",restored,"Undo and redo the entire project, never a stale approval");
		if (!restored) return false;
		const auto rejectBroken=[&](int flaw) {
			auto root=QJsonDocument::fromJson(originalBytes).object();
			auto drawing=root.value("schematicEditor").toObject();
			if (flaw==0) drawing["version"]=2;
			if (flaw==1) drawing["footprints"]=QJsonObject{{"R1","unknown:package"}};
			if (flaw==2) {
				auto wires=drawing.value("wires").toArray();
				wires.replace(0,QJsonArray{"CH1.a","R404.b"});
				drawing["wires"]=wires;
			}
			if (flaw==3) {
				auto parts=drawing.value("parts").toArray();
				auto symbol=parts.first().toObject();
				symbol["u"]=1.25;
				parts.replace(0,symbol);
				drawing["parts"]=parts;
			}
			root["schematicEditor"]=drawing;
			const auto rev=bridge.schematicBenchRevision();
			const auto history=prop("history"), redo=prop("redoHistory");
			return seedInput(QJsonDocument(root).toJson()) && !bridge.loadJson(source) &&
				rev==bridge.schematicBenchRevision() && bridge.canUndo() && !bridge.canRedo() &&
				exactProject() && history==prop("history") && redo==prop("redoHistory") && readSaved(target)==originalBytes;
		};
		const bool intact=rejectBroken(0) && rejectBroken(1) && rejectBroken(2) && rejectBroken(3);
		addCheck("sch_project_invalid",intact,"Unknown version, unsupported footprint, absent pin, impossible position: atomic rejection");
		if (!intact) return false;
		const bool synced=syncFromBoard(ImportCase::Blank) && sameCp();
		addCheck("sch_cp_sync_from_disk",synced,
			"Blank draft -> From 3D -> back/redo; compare every pin, copper group, CH1 and voltage limit");
		if (!synced) return false;
		// Move the existing CH1 leads to two independent sections of the
		// same rail. Conflating their labels would short this RC assembly.
		const auto rails=[&]() {
			const auto wires=bridge.state().wires;
			for (const auto& w:wires) {
				const bool positive=w.a=="PSU_CH1_POS" || w.b=="PSU_CH1_POS";
				const auto hole=QString::fromStdString(w.a.starts_with("H:")?w.a:w.b);
				if (!bridge.upsertWire(QString::fromStdString(w.id),positive?"PSU_POS":"PSU_NEG",
						positive?"RAIL:1:18":"RAIL:1:21",positive?0:1) ||
					!bridge.upsertWire(positive?"JPOS":"JNEG",positive?"RAIL:1:19":"RAIL:1:22",hole,4))
					return false;
			}
			if (!syncFromBoard(ImportCase::SplitRail)) return false;
			for (int i=0;i<4;++i) if (!bridge.undo()) return false;
			return sameCp();
		};
		const bool split=rails();
		addCheck("sch_cp_split_rail",split,"Legacy CH1 IDs, two sections of rail 1, same three copper groups");
		if (!split) return false;
		auto ledBench=lab::makePresetBench(8);
		ledBench.psu.on=false;
		ledBench.psu.ch2On=false;
		ledBench.dmm.fuseOpen=bridge.state().dmm.fuseOpen;
		const auto getPinPair=[](const lab::LabBenchState& b,const std::string& ref) -> const lab::BenchComp* {
			const lab::BenchComp* found=nullptr;
			for (const auto& c:b.comps) if (c.id==ref) {
				if (found) return nullptr;
				found=&c;
			}
			return found;
		};
		for (auto& c:ledBench.comps) {
			if (c.id=="LED1" || c.id=="CP1") std::swap(c.a,c.b);
			if (c.id=="LED1") {
				c.ledHex="#1274B6";
				c.pinBDisconnected=true;
				c.lifted="b";
			}
		}
		std::reverse(ledBench.comps.begin(),ledBench.comps.end());
		const auto exactLed=[&](const lab::LabBenchState& state) {
			const auto* led=getPinPair(state,"LED1");
			const auto* cp=getPinPair(state,"CP1");
			return !state.psu.on && state.comps.size()==3 && state.wires.size()==4 &&
				led && led->kind=="LED" && led->a=="H:4:40" && led->b=="H:4:32" &&
				!led->pinADisconnected && led->pinBDisconnected && led->lifted=="b" &&
				led->ledHex=="#1274B6" && led->failure.empty() &&
				cp && cp->kind=="CP" && cp->a=="H:8:38" && cp->b=="H:8:25" &&
				!cp->pinADisconnected && !cp->pinBDisconnected && cp->lifted.empty() &&
				cp->failure.empty() && state.dmm.probeR=="H:2:32" && state.dmm.probeB=="H:2:40";
		};
		if (!exactLed(ledBench) || readSaved(target)!=originalBytes) return false;
		const auto payload=QByteArray::fromStdString(lab::benchStateToJson(ledBench));
		const bool detached=seedInput(payload) && step(bridge.loadJson(source)) && exactLed(bridge.state()) &&
			!bridge.canRedo() && prop("projectDetached").toBool() && drawingNow()==originalDraft &&
			bridge.instanceFootprints().isEmpty();
		addCheck("sch_legacy_detached",detached,"Do not attach the previous CP drawing to a legacy LED project");
		if (!detached) return false;
		const auto loaded=snapshot();
		const auto loadedRev=bridge.schematicBenchRevision();
		const bool partial=rejectedImport("LED1") && exactLed(bridge.state());
		addCheck("sch_no_partial_led_import",partial,"LED1 cannot be silently omitted from an imported project");
		if (!partial) return false;
		// Exercise the real JSON-RPC dispatcher in process; no listener or OS input.
		const auto liveSave=[&](const QString& path,bool expected) {
			const QJsonObject params{{"name","save_project"},{"arguments",QJsonObject{{"path",path}}}};
			const auto reply=liveMcp.handleJsonRpc({{"jsonrpc","2.0"},{"id",id},
				{"method","tools/call"},{"params",params}});
			const auto result=reply.value("result").toObject();
			const auto content=result.value("content").toArray();
			if (reply.value("id").toString()!=id || content.size()!=1 ||
				result.value("isError").toBool()==expected) return false;
			const auto raw=content.at(0).toObject().value("text").toString().toUtf8();
			const auto body=QJsonDocument::fromJson(raw).object();
			return body.value("saved").isBool() && body.value("saved").toBool()==expected &&
				body.value("path").toString()==path && snapshot()==loaded && exactLed(bridge.state()) &&
				bridge.statusNotice().startsWith(expected ? "Guardado: " : "No se pudo guardar") &&
				bridge.schematicBenchRevision()==loadedRev && bridge.canUndo() && !bridge.canRedo();
		};
#ifdef _WIN32
		// Allow in-place writes but deny rename so a truncating implementation
		// would destroy the CP project. Only this test's UUID file is opened.
		const auto native=QDir::toNativeSeparators(target).toStdWString();
		const auto reader=CreateFileW(native.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,
			nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
		if (reader==INVALID_HANDLE_VALUE) return false;
		const bool refused=liveSave(target,false);
		const bool preserved=CloseHandle(reader)!=0 && refused && readSaved(target)==originalBytes;
#else
		const bool preserved=liveSave(target+"/invalid.json",false) && readSaved(target)==originalBytes;
#endif
		addCheck("sch_cp_failed_replace",preserved,
			"MCP reports failure; original CP bytes, loaded LED state, revision and history retained");
		if (!preserved) return false;
		const bool replaced=liveSave(target,true) && readSaved(target).toStdString()==loaded;
		addCheck("sch_cp_live_replace",replaced,"MCP retry replaces the project with the exact LED + CP data");
		if (!replaced) return false;
		QFile saved(target);
		if (!saved.open(QIODevice::ReadOnly)) return false;
		const auto restoredProject=lab::parseBenchStateJson(saved.readAll().toStdString());
		if (!restoredProject || !exactLed(*restoredProject) ||
			lab::benchStateToJson(*restoredProject)!=loaded || snapshot()!=loaded) return false;
		// A empty -> B editor CP -> C imported LED+CP; C -> B -> C -> B -> A.
		// Check the old assembly ticket in the caller after history returns to A.
		return step(bridge.undo()) && exactProject() && bridge.canRedo() &&
			step(bridge.redo()) && exactLed(bridge.state()) && snapshot()==loaded && !bridge.canRedo() &&
			prop("projectDetached").toBool() && bridge.instanceFootprints().isEmpty() &&
			step(bridge.undo()) && exactProject() && step(bridge.undo()) && unchanged() && drawingNow()==otherDraft &&
			bridge.canRedo() && !enabled("edUndoBoard");
	};
	const auto checkCp=[&]() {
		const bool swapped=wire("R1_b","C1_a") && wire("C1_b","CH1_b") &&
			wire("R1_b","C1_b") && wire("C1_a","CH1_b") &&
			cableCount(3,3) && click("edPreview") && problem("Polaridad") && problem("C1");
		rejected("cp","Polarized capacitor reversed at same two nodes",swapped);
		return swapped && click("edBack") && click("edBack") && click("edBack") && click("edBack") &&
			   cableCount(3,3) && unchanged();
	};
	const auto exercise=[&](const QString& label,const QString& kind,bool parallel=false,bool highPass=false) {
		// R3 is added through the same pin clicks used by the student,
		// with its leads reversed relative to R2. No netlist injection.
		const bool drawn=draw(kind,highPass) && (!parallel || (add("R",.50,.73) &&
			wire("R2_a","R3_b") && wire("R2_b","R3_a") && cableCount(4,5) && blocked() && unchanged()));
		addCheck("sch_"+label+"_clicks",drawn,parallel ? "CH1 and R1 + (R2 || reversed R3), ten terminal clicks" :
				 highPass ? "CH1, series C1 and shunt R1; six terminal clicks" : "Placed CH1, R1, load; two rotations and six terminal clicks",
				 snap("editor_"+label+"_drawing.png"));
		if (!drawn || (!parallel && kind=="R" && (!checkWireEditing() || !checkInvalidation())) ||
			(kind=="CP" && !checkCp())) return false;
		if (!parallel && kind=="R") {
			const bool edited=checkEntry();
			addCheck("sch_keyboard_no_enter",edited,"Qt key events, no OS focus; R1=2200 without Return; undo");
			if (!edited) return false;
		}
		const auto draft=drawingNow();
		const bool planned=click("edPreview") && ready() && unchanged() && (!highPass || draft==drawingNow());
		const auto plan=prop("plan").toMap();
		const auto doc=prop("approved").toMap();
		const auto token=plan.value("previewToken").toString();
		const auto details=item("edDetails");
		const auto detail=details ? details->property("text").toString() : QString();
		bool complete=details && !detail.isEmpty() && !token.isEmpty();
		for (const auto& a:plan.value("assignments").toList()) {
			const auto rec=a.toMap();
			complete &= detail.contains(rec.value("id").toString()+"."+rec.value("pin").toString()) &&
						detail.contains(rec.value("hole").toString());
		}
		for (const auto& a:plan.value("jumpers").toList()) {
			const auto rec=a.toMap();
			const auto end=rec.value("from").toString().startsWith("H:")?"from":"to";
			complete &= detail.contains(rec.value(end).toString());
		}
		addCheck("sch_"+label+"_preview",planned && complete,detail,snap("editor_"+label+"_preview.png"));
		if (!planned || !complete) return false;
		if (kind=="CP") {
			bool addressed=badge("CH1_a","V+") && badge("CH1_b","0") &&
				badge("C1_a","N1") && badge("C1_b","0") &&
				bridge.holeLabel("H:4:32").toUpper()=="E33" &&
				bridge.holeLabel("H:14:32").toUpper()=="II:E33";
			for (const auto& p:plan.value("assignments").toList())
				addressed &= addressShown(detail,p.toMap().value("hole").toString());
			for (const auto& j:plan.value("jumpers").toList()) {
				const auto w=j.toMap();
				for (const auto& endpoint:{w.value("from").toString(),w.value("to").toString()})
					if (endpoint.startsWith("H:")) addressed &= addressShown(detail,endpoint);
			}
			addCheck("sch_printed_addresses",addressed,
				"Rotated CH1 / C1 labels stay upright; printed 1-based addresses and exact raw 3D contacts");
			const auto rev=bridge.schematicBenchRevision();
			const bool redo=bridge.canRedo();
			const auto intact=[&]() {
				return rev==bridge.schematicBenchRevision() && redo==bridge.canRedo() && unchanged() &&
					ready() && token==prop("plan").toMap().value("previewToken").toString();
			};
			const bool written=!QFile::exists(target) && bridge.saveJson(targetUrl) && savedProject(original);
			const auto previewBytes=readSaved(target);
			const bool kept=written && intact() && !bridge.saveJson(target+"/invalid.json") &&
				bridge.statusNotice().startsWith("No se pudo guardar") && intact() && readSaved(target)==previewBytes;
			addCheck("sch_cp_save_preview",kept,"Save and rejected destination retain the active one-use preview");
			if (!kept) return false;
		}
		const bool clicked=click("edApply") && waitDialog(false) &&
			!win->property("schematicPanelOpen").toBool() &&
			win->property("activeView").toString()=="Protoboard";
		Located actual;
		const bool built=clicked && clearInspect() && validate(kind,plan,actual,parallel,highPass) && bridge.canUndo();
		addCheck("sch_"+label+"_net",built,"Every physical lead, hole, clip, jumper and nominal compared; CH1 off");
		if (!built) return false;
		if (parallel) {
			auto copy=bridge.state();
			copy.solverBackend="mna";
			copy.psu.on=true;
			const auto result=lab::solveBench(copy);
			const double expected=5./(1000.+500.+.05);
			bool ok=result.ok && result.dc.ok && isolated() && result.compDiags.size()==3 &&
				std::abs(result.psuIout-expected)<1.e-8;
			for (const auto& d:result.compDiags) {
				const double current=d.id=="R1"?expected:d.id=="R2"?expected*.5:-expected*.5;
				ok &= !d.openBranch && std::abs(d.currentA-current)<1.e-8 &&
					std::abs(d.voltageV-1000.*current)<1.e-5;
			}
			addCheck("sch_parallel_mna",ok,
				QString("Copy only: input %1 A vs %2 A, opposite half-currents on R2 and R3")
					.arg(result.psuIout,0,'g',12).arg(expected,0,'g',12));
		} else if (kind=="R") checkDividerCopy();
		const auto after=snapshot();
		const auto meshes=bridge.dynamicMeshes();
		const auto stillBuilt=[&]() {
			return after==snapshot() && meshes==bridge.dynamicMeshes() && isolated() && bridge.canUndo();
		};
		// Repeating the exact same intent after the modal closed must never
		// create a second load, push another undo snapshot or enable power.
		const auto duplicate=bridge.applySchematicBuild(doc,token);
		addCheck("sch_"+label+"_repeat",errorCode(duplicate)=="bench_not_empty" && stillBuilt(),
				 "Same one-use ticket, occupied bank; no second placement");
		if (parallel || highPass) {
			// Keep the original 12-view optical fixture unchanged.
			const auto camera=edCamera(-50.,174.,.20);
			waitRenderedFrames(win,2);
			const auto picture=snap("sch_"+label+"_reverse.png");
			addCheck("sch_"+label+"_reverse",camera.contains("pitch") && QImageReader(picture).size().isValid() &&
				stillBuilt(),highPass ? "C1 then R1, six exact anchors" : "R1 + (R2 || R3), eight distinct anchors",picture);
		} else photographs(label,actual);
		const bool occupied=open() && click("edPreview") && problem("ocupada") &&
			enabled("edUndoBoard") && stillBuilt();
		addCheck("sch_"+label+"_occupied",occupied,"An existing bench is never replaced",
				 snap("editor_"+label+"_occupied.png"));
		const bool restored=occupied && click("edUndoBoard") && blocked() && !enabled("edUndoBoard") &&
			bridge.canRedo() && unchanged() && (!highPass || draft==drawingNow()) && (parallel?cableCount(4,5):cableCount(3,3));
		addCheck("sch_"+label+"_undo",restored,"One click restores the exact state and leaves the drawing intact");
		if (!restored) return false;
		if (kind=="CP") {
			const bool preserved=checkPolarHistory(after,plan);
			addCheck("sch_cp_project_undo_redo",preserved,
				"Editor CP, load #8 reversed with LED cathode lifted, save, B-C-B-A; pins and draft");
			if (!preserved) return false;
		}
		const bool replay=errorCode(bridge.applySchematicBuild(doc,token))=="stale_preview" &&
			bridge.canRedo() && unchanged();
		addCheck("sch_"+label+"_no_replay",replay,"No re-use after undo; redo history preserved");
		return replay && click("edNew") && cableCount(0,0);
	};
	// Start from an empty editor. No preset import, BuildRequest, hole table
	// or injected preview: the editor creates all twelve logical terminals.
	const auto wheatstone=[&]() {
		const bool drawn=cableCount(0,0) && add("CH1",.5,.23) &&
			add("R",.12,.23) && add("R",.12,.77) &&
			add("R",.88,.23) && add("R",.88,.77) && add("R",.5,.77) &&
			wire("CH1_a","R1_a") && wire("CH1_a","R3_a") &&
			wire("CH1_b","R2_b") && wire("CH1_b","R4_b") &&
			wire("R1_b","R2_a") && wire("R1_b","R5_a") &&
			wire("R3_b","R4_a") && wire("R3_b","R5_b") &&
			cableCount(6,8) && blocked() && unchanged();
		const auto shot=snap("editor_wheatstone_drawing.png");
		addCheck("sch_wheatstone_drawing",drawn,"Six symbols, sixteen terminal clicks",shot);
		// Monochrome regression. At the return elbow on R4.b there must be
		// one continuous path and clear paper under its horizontal run.
		// The old diagonal followed the same leg for 12 px before turning.
		const QImage drawing(shot);
		const auto reach=itemCenter("edPin_R4_b");
		const auto source=itemCenter("edPin_CH1_b");
		bool clearReturn=drawn && !drawing.isNull() && win->width()>0 && win->height()>0;
		if (clearReturn) {
			const double sx=double(drawing.width())/win->width(), sy=double(drawing.height())/win->height();
			const double mid=.5*(source.y()+reach.y());
			bool inside=true;
			const auto stroke=[&](int x0,int x1,int y0,int y1) {
				for (int y=qRound((mid+y0)*sy);y<=qRound((mid+y1)*sy);++y)
					for (int x=qRound((reach.x()+x0)*sx);x<=qRound((reach.x()+x1)*sx);++x) {
						if (!drawing.valid(x,y)) { inside=false; return false; }
						if (qGray(drawing.pixel(x,y))<185) return true;
					}
				return false;
			};
			for (int y : {5,9,12,15,19}) clearReturn &= stroke(4,17,y,y);
			for (int x : {-18,-24,-30})
				clearReturn &= stroke(x,x,-2,2) && !stroke(x,x,9,14);
			clearReturn &= inside;
		}
		addCheck("sch_wheatstone_return",clearReturn,"Monochrome R4 return: continuous elbow, no false tap",shot);
		const auto* left=item("edPin_R5_a");
		const auto* right=item("edPin_R5_b");
		const bool identified=drawn && left && right && left->property("stripe").isValid() &&
			right->property("stripe").isValid() && left->property("stripe")!=right->property("stripe") &&
			badge("R1_b","N1") && badge("R2_a","N1") && badge("R5_a","N1") &&
			badge("R3_b","N2") && badge("R4_a","N2") && badge("R5_b","N2");
		addCheck("sch_distinct_bridge_nets",identified,"Two bridge nodes: three upright N1 and three N2 labels, distinct inks");
		// A balanced all-1k bridge would hide a missing central resistor.
		if (!drawn || !enterR1AndPreview() || !unchanged()) return false;
		const auto proposal=prop("plan").toMap();
		const auto pins=proposal.value("assignments").toList();
		const auto wires=proposal.value("jumpers").toList();
		const auto* details=item("edDetails");
		const auto detail=details ? details->property("text").toString() : QString();
		Located shown,actual;
		QStringList holes;
		for (const auto& rec:pins) {
			const auto p=rec.toMap();
			const auto h=p.value("hole").toString();
			shown[p.value("id").toString()+"."+p.value("pin").toString()]=h;
			holes << h;
		}
		int blue=0;
		for (const auto& rec:wires) {
			const auto w=rec.toMap();
			const auto a=w.value("from").toString(), b=w.value("to").toString();
			const auto color=w.value("color").toString();
			shown["w:"+color+":"+a]=b;
			holes << b;
			if (a.startsWith("H:") && color=="4") { holes << a; ++blue; }
		}
		bool complete=pins.size()==10 && wires.size()==4 && blue==2 &&
			shown.size()==14 && holes.size()==16 && holes.removeDuplicates()==0;
		for (const auto& h:holes) complete &= !clip(h).isEmpty() && detail.contains(h) && addressShown(detail,h);
		addCheck("sch_wheatstone_preview",complete,detail,snap("editor_wheatstone_preview.png"));
		if (!complete || !click("edApply") || !waitDialog(false) || !clearInspect()) return false;
		const auto& state=bridge.state();
		bool built=isolated() && state.comps.size()==5 && state.wires.size()==4 &&
			bridge.canUndo() && bridge.dynamicMeshes()!=meshesBefore &&
			win->property("activeView").toString()=="Protoboard";
		for (const auto& p:state.comps) {
			const auto name=QString::fromStdString(p.id);
			actual[name+".a"]=QString::fromStdString(p.a);
			actual[name+".b"]=QString::fromStdString(p.b);
			const double ohms=p.id=="R1"?2200.:1000.;
			built &= p.kind=="R" && p.actual==ohms && p.nominal==ohms;
		}
		for (const auto& w:state.wires)
			actual["w:"+QString::number(w.color)+":"+QString::fromStdString(w.a)]=QString::fromStdString(w.b);
		built &= actual==shown;
		const auto camera=edCamera(-50.,174.,.20);
		waitRenderedFrames(win,2);
		const auto picture=snap("sch_wheatstone_reverse.png");
		addCheck("sch_wheatstone_mount",built && camera.contains("pitch") &&
		         QImageReader(picture).size().isValid(),"Preview and applied pins, two jumpers and CH1 leads",picture);
		if (!built) return false;
		// With R1=2200 and all others 1000: VA=13/35 VP, VB=16/35 VP.
		const auto before=snapshot();
		auto local=state;
		local.solverBackend="mna"; local.psu.on=true;
		const auto solved=lab::solveBench(local);
		const double vp=5./(1.+.05*29./35000.);
		const QMap<QString,double> numerator{{"R1",22.},{"R2",13.},{"R3",19.},{"R4",16.},{"R5",-3.}};
		bool good=solved.ok && solved.dc.ok && !solved.psuCC && solved.compDiags.size()==5 &&
			std::abs(solved.psuIout-vp*29./35000.)<1.e-8 && before==snapshot() && isolated();
		QStringList seen;
		for (const auto& d:solved.compDiags) {
			const auto name=QString::fromStdString(d.id);
			const double drop=vp*numerator.value(name)/35.;
			good &= numerator.contains(name) && !seen.contains(name) && !d.openBranch &&
				std::abs(d.voltageV-drop)<1.e-5 &&
				std::abs(d.currentA-drop/(d.id=="R1"?2200.:1000.))<1.e-8;
			seen << name;
		}
		addCheck("sch_wheatstone_mna",good,"Snapshot only: unequal arms, negative diagonal, all five signed currents");
		const bool synced=good && open() && syncFromBoard(ImportCase::Preserve);
		addCheck("sch_bridge_sync",synced,"Wheatstone: five R, unequal arm, diagonal and all twelve pin identities");
		return synced && click("edUndoBoard") && unchanged() &&
			click("edNew") && cableCount(0,0);
	};
	const bool rr=exercise("divider","R");
	const bool rc=rr && exercise("rc","C");
	const bool cp=rc && exercise("cp","CP");
	const bool branched=cp && exercise("parallel","R",true);
	const bool highPassMounted=branched && exercise("highpass","C",false,true);
	const bool wheat=highPassMounted && wheatstone();
	addCheck("sch_wheatstone_end_to_end",wheat,"Drawing to board through editor and native planner");
	// Use the same popup at its 640x480 layout size. No desktop resize,
	// cursor movement or injected drawing. Reversing click order and
	// turning CH1, R1, R2 and R5 used to hide 80 px behind the return.
	if (wheat) {
		auto* ed=win->findChild<QObject*>("schematicEditor");
		const auto oldW=prop("width"), oldH=prop("height");
		const bool sized=ed && ed->setProperty("width",624.) && ed->setProperty("height",464.);
		waitRenderedFrames(win,3);
		const auto* pad=item("edBoard");
		const auto turn=[&](int times) {
			for (int i=0;i<times;++i) if (!click("edTurn")) return false;
			return true;
		};
		const bool compact=sized && pad && prop("compact").toBool() &&
			std::abs(pad->width()-418.)<=1. && pad->height()>=300.;
		const bool drawn=compact && cableCount(0,0) && add("CH1",.5,.23) && turn(3) &&
			add("R",.12,.23) && turn(3) && add("R",.12,.77) && turn(1) &&
			add("R",.88,.23) && add("R",.88,.77) && add("R",.5,.77) && turn(2) &&
			wire("R1_b","R5_a") && wire("R2_a","R1_b") && wire("CH1_a","R1_a") &&
			wire("R3_b","R5_b") && wire("R4_a","R3_b") && wire("CH1_b","R2_b") &&
			wire("R4_b","CH1_b") && wire("R3_a","CH1_a") &&
			cableCount(6,8) && blocked() && badge("R3_b","N2") && badge("R4_b","0");
		const auto image=snap("editor_wheatstone_compact.png");
		const QImage result(image);
		const auto at=itemCenter("edPin_R3_b");
		int separated=0;
		if (drawn && !result.isNull() && win->width()>0 && win->height()>0) {
			const double sx=double(result.width())/win->width(), sy=double(result.height())/win->height();
			for (int dy : {30,40,50}) {
				const int y=qRound((at.y()+dy)*sy);
				const auto shade=[&](int dx) {
					const int x=qRound((at.x()+dx)*sx);
					return result.valid(x,y) ? qGray(result.pixel(x,y)) : -1;
				};
				const auto stroke=[&](int x) { const int g=shade(x); return g>=0 && g<185; };
				if (stroke(8) && shade(12)>=185 && stroke(16)) ++separated;
			}
		}
		const bool clear=click("edNew") && cableCount(0,0);
		const bool back=ed && ed->setProperty("width",oldW) && ed->setProperty("height",oldH);
		waitRenderedFrames(win,3);
		addCheck("sch_compact_corridors",drawn && separated==3 && clear && back &&
			prop("width")==oldW && prop("height")==oldH && unchanged(),
			QString("Small popup, 6 symbols, 8 links; N2 and CH1 return separated at %1/3 rows").arg(separated),image);
	}
	// Independent of the drawing below, inspect every attainable ordered
	// physical profile on a disposable bridge with the actual scene assets.
	// Each ring centre lies on a rendered jacket spine. Sampling at <=0.5 mm
	// makes sample distance minus 0.5 mm a conservative pairwise lower bound.
	const auto jacketProfiles=[&]() {
		auto probe=std::make_unique<lab3d::LabBridge>();
		for (auto* t:{probe->scopeTexData(),probe->dmmTexData(),probe->hantekTexData(),probe->psuTexData()})
			if (t && !t->parent()) t->QObject::setParent(probe.get());
		probe->setValidatedAssets(assets);
		probe->setPreset(12);
		int layouts=0;
		double worst=1.e6;
		const auto originalBench=snapshot();
		const auto profile=[&](const std::vector<int>& lengths) {
			QVariantList parts,pins;
			const auto node=[&](const QString& ref,const QString& pin,const QString& net) {
				pins.append(QVariantMap{{"id",ref},{"pin",pin},{"net",net}});
			};
			node("PSU_CH1_POS","terminal","in");node("PSU_CH1_NEG","terminal","out");
			int count=0;
			// Deliberately present the longest path first.
			for (auto it=lengths.rbegin();it!=lengths.rend();++it) {
				QString from="in";
				for (int i=0;i<*it;++i) {
					const auto ref=QString("R%1").arg(++count);
					const auto to=i+1==*it ? QStringLiteral("out") : QString("tap%1").arg(count);
					parts.append(QVariantMap{{"id",ref},{"kind","R"},{"value",1000.}});
					node(ref,"a",from);node(ref,"b",to);from=to;
				}
			}
			const QVariantMap request{{"elements",parts},{"pins",pins},{"routing","independent-r"},
				{"source",QVariantMap{{"volts",5.},{"limitAmps",.1}}}};
			const auto token=probe->previewSchematicBuild(request).value("previewToken").toString();
			if (token.isEmpty() || !probe->applySchematicBuild(request,token).value("ok").toBool() ||
				probe->state().psu.on || probe->state().wires.size()!=2*lengths.size()) return false;
			struct Cord { float r; std::vector<QVector3D> samples; };
			std::vector<Cord> jacket;
			QSet<QString> keys,shells;
			for (const auto& v:probe->dynamicMeshes()) {
				const auto m=v.toMap();
				const auto key=m.value("traceKey").toString();
				if (!key.startsWith("wire:")) continue;
				if (m.contains("jumperShell")) {
					const auto socket=m.value("jumperShell").toString();
					if (shells.contains(socket)) return false;
					shells.insert(socket);
					const auto p=probe->endpointWorldPos(socket);
					const auto base=QVector3D(p["x"].toFloat(),p["y"].toFloat(),p["z"].toFloat());
					const auto centre=QVector3D(m["px"].toFloat(),m["py"].toFloat(),m["pz"].toFloat());
					if ((base+assets.breadboard.axisZ*.003385f-centre).length()>.00001f) return false;
				}
				if (m.value("kind").toString()!="cable") continue;
				const auto* g=m.value("cableGeometry").value<QQuick3DGeometry*>();
				const int sides=m.value("cableSides").toInt();
				if (!g || g->stride()!=6*sizeof(float) || sides<8 || keys.contains(key)) return false;
				keys.insert(key);
				const auto data=g->vertexData();
				const auto body=data.size()/g->stride()-2*(sides+1);
				if (body<2*sides || body%sides) return false;
				const float radius=m.value("rad").toFloat();
				if (!std::isfinite(radius) || radius<.00054f || radius>.00086f) return false;
				Cord cord{radius,{}};
				for (qsizetype k=0;k<body;k+=sides) {
					QVector3D centre;
					for (int j=0;j<sides;++j) {
						float xyz[3];
						std::memcpy(xyz,data.constData()+(j+k)*g->stride(),sizeof(xyz));
						centre+=QVector3D(xyz[0],xyz[1],xyz[2]);
					}
					centre/=float(sides);
					if (!cord.samples.empty()) {
						const auto a=cord.samples.back();
						const auto length=(centre-a).length();
						if (!std::isfinite(length) || length>2.f) return false;
						const int steps=int(std::ceil(length*2000.f));
						for (int j=1;j<steps;++j) cord.samples.push_back(a+(centre-a)*(float(j)/steps));
					}
					cord.samples.push_back(centre);
				}
				for (const auto& other:jacket) {
					float best=1.e9f;
					for (const auto& a:cord.samples) for (const auto& b:other.samples)
						best=std::min(best,(a-b).lengthSquared());
					const double clearance=1000.*(std::sqrt(best)-cord.r-other.r)-.5;
					if (!std::isfinite(clearance) || clearance<.20) return false;
					worst=std::min(worst,clearance);
				}
				jacket.push_back(std::move(cord));
			}
			return jacket.size()==2*lengths.size() && std::size_t(shells.size())==4*lengths.size()-2 &&
				probe->undo() && probe->state().comps.empty() && probe->state().wires.empty();
		};
		for (int n=2;n<=8;++n) for (int cuts=1;cuts<(1<<(n-1));++cuts) {
			std::vector<int> lengths(1,1);
			for (int i=0;i<n-1;++i) {
				if (cuts & (1<<i)) lengths.push_back(1);else ++lengths.back();
			}
			if (!std::is_sorted(lengths.begin(),lengths.end())) continue;
			if (!profile(lengths)) {
				addCheck("sch_legs_clearance",false,QString("Profile n=%1, cuts=%2; completed=%3").arg(n).arg(cuts).arg(layouts));
				return false;
			}
			++layouts;
		}
		addCheck("sch_legs_clearance",layouts==58 && originalBench==snapshot(),
			QString("%1 physical profiles; worst jacket gap lower bound %2 mm").arg(layouts).arg(worst,0,'f',3));
		return layouts==58 && originalBench==snapshot();
	};
	// Two paths: R1-R2 in series against a reversed R3. The separate
	// opt-in must not silently change how the original Preview behaves.
	const auto independent=[&]() {
		const bool drawn=cableCount(0,0) && add("CH1",.50,.18) &&
			add("R",.22,.50) && add("R",.78,.50) && add("R",.50,.82) &&
			wire("CH1_a","R1_a") && wire("R1_b","R2_a") && wire("R2_b","CH1_b") &&
			wire("CH1_a","R3_b") && wire("CH1_b","R3_a") && cableCount(4,5);
		const bool preview=drawn && !item("edPreviewLegs") && click("edPreview") && problem("bifurca") && blocked() &&
			unchanged() && click("edPreviewLegs") && ready() &&
			prop("approved").toMap().value("routing").toString()=="independent-r" &&
			prop("plan").toMap().value("assignments").toList().size()==6 &&
			prop("plan").toMap().value("jumpers").toList().size()==4 && unchanged();
		const auto* heading=item("edPlanHeading");
		const auto* pane=item("edPlanContacts");
		const auto* bar=item("edPlanRail");
		const auto* labels=item("edDetails");
		const auto legend=labels ? labels->property("text").toString() : QString();
		bool contacts=preview && heading && pane && labels &&
			heading->property("text").toString().contains("6 pines / 4 cables") &&
			legend.count(QStringLiteral("→"))==10 && !heading->property("truncated").toBool();
		if (contacts && pane->property("contentHeight").toDouble()>pane->height())
			contacts &= bar && bar->opacity()>.4 && bar->width()>0 && bar->height()>0 &&
				bar->property("size").toDouble()>0 && bar->property("size").toDouble()<1.;
		for (const auto& j:prop("plan").toMap().value("jumpers").toList()) {
			const auto w=j.toMap();
			for (const auto& endpoint:{w.value("from").toString(),w.value("to").toString()})
				if (endpoint.startsWith("H:")) contacts &= addressShown(legend,endpoint);
		}
		addCheck("sch_legs_preview",preview && contacts,"Standard fork rejected; alternative lists all 6 pins and 4 jumpers with printed addresses",
		         snap("editor_legs_preview.png"));
		if (!preview || !click("edApply") || !waitDialog(false) || !clearInspect()) return false;
		const auto& board=bridge.state();
		const bool physical=isolated() && board.comps.size()==3 && board.wires.size()==4 &&
			!board.psu.on && board.psu.ch1On && bridge.canUndo();
		auto local=board; local.solverBackend="mna"; local.psu.on=true;
		const auto solved=lab::solveBench(local);
		const auto v=5./(1.+.05*.0015);
		bool correct=physical && solved.ok && solved.dc.ok && !solved.psuCC &&
			std::abs(solved.psuIout-v*.0015)<1.e-8 && solved.compDiags.size()==3;
		for (const auto& part:solved.compDiags) {
			const double drop=(part.id=="R3"?-1.:.5)*v;
			correct &= !part.openBranch && std::abs(part.currentA-drop/1000.)<1.e-8 &&
				std::abs(part.voltageV-drop)<1.e-5;
		}
		edCamera(-50.,174.,.20);waitRenderedFrames(win,2);
		addCheck("sch_legs_mna",correct,"Signed voltage and current on both paths; only a detached copy energized",
		         snap("sch_legs_reverse.png"));
		const auto stem=QDir(uiTestDir).absoluteFilePath("ramas_r_"+id+".json");
		const auto savedPhysical=snapshot();
		const auto layout=drawingNow();
		const auto rev=bridge.schematicBenchRevision();
		const bool written=correct && !QFile::exists(stem) && bridge.saveJson(stem) &&
			snapshot()==savedPhysical && drawingNow()==layout && rev==bridge.schematicBenchRevision();
		const auto bytes=readSaved(stem);
		auto saved=QJsonDocument::fromJson(bytes).object();
		const auto ext=saved.take("schematicEditor").toObject();
		const bool canonical=written && saved==QJsonDocument::fromJson(QByteArray::fromStdString(savedPhysical)).object() &&
			ext.size()==4 && ext.value("version").toInt()==1 &&
			ext.value("parts").toArray()==QJsonArray::fromVariantList(prop("parts").toList()) &&
			ext.value("wires").toArray()==QJsonArray::fromVariantList(prop("wires").toList()) &&
			!bytes.contains("previewToken") && !bytes.contains("independent-r");
		addCheck("sch_legs_project",canonical,"Reversed R3 and both paths; no reusable route or preview ticket in the project");
		// Use the project as loaded from disk, not the blank drawing or the
		// original MNA snapshot. Four distinct free holes on the R2 strips.
		QString reading;
		const auto meterCheck=[&]() {
			auto picked=lab::parseBenchStateJson(bytes.toStdString());
			if (!picked || picked->psu.on || lab::benchStateToJson(*picked)!=savedPhysical) return false;
			QSet<QString> busy;
			for (const auto& part:picked->comps) {busy.insert(QString::fromStdString(part.a));busy.insert(QString::fromStdString(part.b));}
			for (const auto& wire:picked->wires) {busy.insert(QString::fromStdString(wire.a));busy.insert(QString::fromStdString(wire.b));}
			for (const auto* hole:{"H:1:22","H:1:28","H:3:22","H:3:28"})
				if (busy.contains(hole)) return false;
			picked->solverBackend="mna";
			picked->psu.on=true;
			picked->dmm.mode="DCV"; picked->dmm.manualFullScale=5.;
			picked->dmm.probeR="H:1:22"; picked->dmm.probeB="H:1:28";
			picked->scope.probe1="1x"; picked->scope.screenAttn1=1;
			picked->scope.ch1On=true; picked->scope.coupling1=0;
			picked->scope.tip1="H:3:22"; picked->scope.gnd1="H:3:28";
			const auto loaded=lab::solveBench(*picked);
			const double shunted=1./(.001+1.e-7+1.e-6);
			const double g=.001+1./(1000.+shunted);
			const double vp=5./(1.+.05*g), tap=vp*shunted/(1000.+shunted);
			const auto metered=[&](const lab::LabBenchOutput& s,double sign) {
				return s.ok && s.dc.ok && s.tr.ok && s.ch1Connected && s.dmmConnected &&
					!s.sharedGround && !s.jackMismatch && !s.dmmMain.overload && !s.psuCC &&
					s.dmmMain.inputOhms==1.e7 && s.dmmMain.unit=="V" &&
					std::abs(s.psuIout-vp*g)<1.e-8 &&
					std::abs(s.dmmRawV-sign*tap)<1.e-5 && std::abs(s.dmmMain.value-sign*tap)<6.e-5 &&
					std::abs(s.ch1InputDc-tap)<1.e-5 && s.ch1InputDc < v/2.-.001;
			};
			std::swap(picked->dmm.probeR,picked->dmm.probeB);
			const auto reversed=lab::solveBench(*picked);
			reading=QString("R2: GDS 1M %1 V, GDM 10M %2 V, swapped %3 V; expected %4 V, I(CH1) %5 mA")
				.arg(loaded.ch1InputDc,0,'f',7).arg(loaded.dmmRawV,0,'f',7).arg(reversed.dmmRawV,0,'f',7)
				.arg(tap,0,'f',7).arg(loaded.psuIout*1000.,0,'f',7);
			return metered(loaded,1.) && metered(reversed,-1.) &&
				snapshot()==savedPhysical && isolated() && drawingNow()==layout;
		};
		const bool metered=canonical && meterCheck();
		addCheck("sch_legs_meters",metered,reading.isEmpty()?QStringLiteral("Project changed or a probe hole was occupied"):reading);
		const auto restored=metered && open() && syncFromBoard(ImportCase::Preserve) &&
			click("edUndoBoard") && unchanged() && click("edNew") && cableCount(0,0);
		addCheck("sch_legs_sync",restored,"All 8 terminal identities, edit history and atomic removal");
		return restored;
	};
	const bool legs=wheat && independent() && jacketProfiles();
	// Global Undo must rewind the MCP/3D move, not the earlier auto-build.
	// The editor's contextual Undo must not claim a foreign operation.
	const auto moveHistory=[&]() {
		if (!draw("R") || !click("edPreview") || !ready() ||
			!click("edApply") || !waitDialog(false) || !clearInspect()) return false;
		const auto assembled=snapshot();
		const auto atBuild=bridge.schematicBenchRevision();
		if (assembled==original || !bridge.canUndo() || bridge.canRedo() ||
			prop("builtRevision").toString()!=atBuild || !prop("canRevert").toBool()) return false;
		QString oldA,oldB;
		for (const auto& c:bridge.state().comps) if (c.id=="R1") {
			oldA=QString::fromStdString(c.a); oldB=QString::fromStdString(c.b);
		}
		if (!oldA.startsWith("H:") || !oldB.startsWith("H:")) return false;
		// Lane 3 is unused by the automatic router. Keep the same copper,
		// but move BOTH actual contacts; JSON equality must see the change.
		const auto newA=QStringLiteral("H:3:")+oldA.section(':',2,2);
		const auto newB=QStringLiteral("H:3:")+oldB.section(':',2,2);
		if (newA==oldA || newB==oldB || newA==newB ||
			lab::rawNetOfEndpoint(oldA.toStdString())!=lab::rawNetOfEndpoint(newA.toStdString()) ||
			lab::rawNetOfEndpoint(oldB.toStdString())!=lab::rawNetOfEndpoint(newB.toStdString())) return false;
		if (!bridge.moveComponent("R1",newA,newB)) return false;
		waitRenderedFrames(win,2);
		const auto moved=snapshot();
		const auto atMove=bridge.schematicBenchRevision();
		if (moved==assembled || atMove==atBuild || !open() || enabled("edUndoBoard") ||
			prop("canRevert").toBool() || !prop("builtRevision").toString().isEmpty() ||
			!click("edPreview") || !problem("ocupada") || moved!=snapshot()) return false;
		if (!bridge.undo()) return false;
		waitRenderedFrames(win,2);
		const auto atUndo=bridge.schematicBenchRevision();
		if (atUndo==atBuild || atUndo==atMove || snapshot()!=assembled || !bridge.canRedo() ||
			!bridge.canUndo() || enabled("edUndoBoard") || !blocked()) return false;
		// A refused or identity move must not consume the real redo entry.
		if (bridge.moveComponent("DOES_NOT_EXIST",newA,newB) ||
			bridge.moveComponent("R1",newA,newA) || !bridge.moveComponent("R1",oldA,oldB) ||
			bridge.schematicBenchRevision()!=atUndo || !bridge.canRedo() || snapshot()!=assembled) return false;
		if (!bridge.redo() || snapshot()!=moved || bridge.canRedo()) return false;
		const bool synced=syncFromBoard(ImportCase::Preserve) && bridge.moveComponent("R1",newB,newA) &&
			syncFromBoard(ImportCase::Reversed) && bridge.undo() && snapshot()==moved;
		addCheck("sch_moved_sync",synced,"R1: slide within clips, then exchange the actual a/b nets and undo");
		if (!synced) return false;
		const bool refused=bridge.disconnectComponentPin("R1",true) && rejectedImport("R1") &&
			bridge.undo() && snapshot()==moved;
		addCheck("sch_no_lifted_import",refused,"A retained hole is not an electrical contact; keep the prior draft");
		if (!refused) return false;
		if (!bridge.undo() || snapshot()!=assembled || !bridge.undo()) return false;
		waitRenderedFrames(win,2);
		return unchanged() && bridge.canRedo() && blocked() && !enabled("edUndoBoard") &&
			cableCount(3,3) && click("edNew") && cableCount(0,0);
	};
	const bool historyOK=legs && moveHistory();
	addCheck("sch_move_history",historyOK,"Build > two-pin move > undo preserves build > redo > undo twice returns blank");
	const bool closeEditor=historyOK && click("edCancel") && waitDialog(false) &&
		click("btnSchematicPanel") && unchanged();
	addCheck("sch_end_to_end",rr && rc && cp && branched && highPassMounted && wheat && legs && historyOK && closeEditor,
			 "Seven drawings + move history from empty > preview > 3D > undo, no persisted changes");
	// An explicit KiCad assignment must survive even if no editable drawing
	// exists. Use the live 3D bridge after the editor has closed, not a
	// synthetic editor document. Keep the earlier CP/LED evidence intact.
	const auto withoutDrawing=[&]() {
		const auto stem=QDir(uiTestDir).absoluteFilePath("manual_kicad_"+id);
		const auto plain=stem+"_plain.json", chosen=stem+"_assigned.json", bad=stem+"_invalid.json";
		const auto options=bridge.kicadFootprintsForKind("R");
		if (options.size()<2 || options.constFirst()==options.constLast() ||
			QFile::exists(plain) || QFile::exists(chosen) || QFile::exists(bad) ||
			!cableCount(0,0) || !bridge.instanceFootprints().isEmpty() ||
			!bridge.addComponent("R","H:4:32","H:4:26",1000.) || bridge.state().comps.size()!=1) return false;
		const auto ref=QString::fromStdString(bridge.state().comps.front().id);
		const auto bench=snapshot();
		const auto stable=[&]() {
			return snapshot()==bench && cableCount(0,0) && !prop("projectDetached").toBool() &&
				!prop("visible").toBool() && isolated();
		};
		const auto savedPlain=bridge.saveJson(plain) && readSaved(plain).toStdString()==bench;
		if (!savedPlain || !bridge.setInstanceFootprint(ref,options.constLast()) || !bridge.saveJson(chosen)) return false;
		const auto assigned=bridge.instanceFootprints();
		const auto data=readSaved(chosen);
		auto root=QJsonDocument::fromJson(data).object();
		const auto extension=root.take("instanceFootprints").toObject();
		const QJsonObject expected{{"version",1},{"footprints",QJsonObject::fromVariantMap(assigned)}};
		const auto clear=bridge.loadJson(plain) && bridge.instanceFootprints().isEmpty() && stable();
		const auto opened=clear && assigned.value(ref).toString()==options.constLast() &&
			extension==expected && root==QJsonDocument::fromJson(readSaved(plain)).object() &&
			bridge.loadJson(chosen) && bridge.instanceFootprints()==assigned && stable() && !bridge.canRedo();
		addCheck("sch_manual_footprint_open",opened,"Physical R only; original legacy bytes, no fake draft, explicit footprint on reopen");
		if (!opened) return false;
		const bool history=bridge.undo() && stable() && bridge.instanceFootprints().isEmpty() &&
			bridge.canRedo() && bridge.redo() && stable() && bridge.instanceFootprints()==assigned && !bridge.canRedo();
		addCheck("sch_manual_footprint_history",history,"Undo project load to unassigned R, redo exact package on same two holes");
		if (!history) return false;
		const auto reject=[&](int flaw) {
			auto broken=root;
			auto block=extension;
			if (flaw==0) block["version"]=2;
			if (flaw==1) block["footprints"]=QJsonObject{{"R404",options.constLast()}};
			if (flaw==2) block["footprints"]=QJsonObject{{ref,"unknown:package"}};
			if (flaw==3) {
				// Each source alone would be valid. Their competing assignments are not.
				const QJsonObject resistor{{"id",ref},{"kind","R"},{"value",1000.},{"u",.5},{"v",.5},{"turn",0},{"limitAmps",.1}};
				broken["schematicEditor"]=QJsonObject{{"version",1},{"parts",QJsonArray{resistor}},
					{"wires",QJsonArray{}},{"footprints",QJsonObject{{ref,options.constFirst()}}}};
			}
			broken["instanceFootprints"]=block;
			const auto bytes=QJsonDocument(broken).toJson();
			QSaveFile corrupt(bad);
			const auto revision=bridge.schematicBenchRevision();
			return corrupt.open(QIODevice::WriteOnly) && corrupt.write(bytes)==bytes.size() && corrupt.commit() &&
				!bridge.loadJson(bad) && stable() && bridge.instanceFootprints()==assigned &&
				bridge.schematicBenchRevision()==revision && bridge.canUndo() && !bridge.canRedo() && readSaved(chosen)==data;
		};
		const auto intact=reject(0) && reject(1) && reject(2) && reject(3);
		addCheck("sch_manual_footprint_invalid",intact,"Unknown version, orphan, incompatible package and duplicate sources rejected without mutation");
		// Added R, loaded unassigned, loaded assigned: unwind all three.
		return intact && bridge.undo() && bridge.instanceFootprints().isEmpty() &&
			bridge.undo() && bridge.instanceFootprints()==assigned && stable() && bridge.undo() &&
			bridge.instanceFootprints().isEmpty() && unchanged() && cableCount(0,0);
	};
	addCheck("sch_manual_footprint_cleanup",closeEditor && withoutDrawing(),
		"Three undo steps restore the initially blank 3D and 2D bench");
	// Exercise the drawing-only path with real Qt clicks, then cross a real
	// JSON boundary. An inductor must stay an inductor and never be substituted
	// with a physically assemblable part. Labels must not change connectivity.
	const auto enterDrawingText=[&](const QString& itemName,const QString& text) {
		if (!click(itemName)) return false;
		auto* input=item(itemName);
		if (!input || input->window()!=win || !input->hasFocus()) return false;
		for (const auto ch:text) {
			QKeyEvent down(QEvent::KeyPress,ch.toUpper().unicode(),Qt::NoModifier,QString(ch));
			QKeyEvent up(QEvent::KeyRelease,ch.toUpper().unicode(),Qt::NoModifier,QString(ch));
			QCoreApplication::sendEvent(input,&down);
			QCoreApplication::sendEvent(input,&up);
		}
		if (input->property("text").toString()!=text) return false;
		QKeyEvent enter(QEvent::KeyPress,Qt::Key_Return,Qt::NoModifier);
		QKeyEvent release(QEvent::KeyRelease,Qt::Key_Return,Qt::NoModifier);
		QCoreApplication::sendEvent(input,&enter);
		QCoreApplication::sendEvent(input,&release);
		waitRenderedFrames(win,2);
		return true;
	};
	const auto checkLabelledDraft=[&]() {
		if (!closeEditor || !cableCount(0,0) || !open()) return false;
		const auto stem=QDir(uiTestDir).absoluteFilePath("drawing_labels_"+id);
		const auto savedDraft=stem+".json", malformed=stem+"_invalid.json";
		if (QFile::exists(savedDraft) || QFile::exists(malformed) ||
			!add("R",.2,.5) || !click("edLibrary")) return false;
		waitRenderedFrames(win,3);
		const bool pickerVisible=item("edLibrarySearch") && item("edChoose_L") && item("edSymbolList") &&
			item("edSymbolList")->property("count").toInt()>=19 && cableCount(1,0);
		addCheck("sch_symbol_picker",pickerVisible,"Searchable library shows at least 19 symbols and has not placed one",
			snap("editor_library.png"));
		if (!pickerVisible || !click("edChoose_L") || prop("tool").toString()!="L") return false;
		auto* paper=item("edBoard");
		if (!paper) return false;
		sendQtMouseClick(win,paper->mapToScene(QPointF(.77*paper->width(),.5*paper->height())));
		waitRenderedFrames(win,2);
		if (!cableCount(2,0) || !wire("R1_b","L1_a") || !click("edNextWire") ||
			!enterDrawingText("edNetName","VOUT")) return false;
		const auto labels=prop("netLabels").toMap();
		const auto draft=drawingNow();
		const bool scoped=labels.size()==1 && labels.value("R1.b").toString()=="VOUT" &&
			click("edPreview") && problem("L1") && blocked() && unchanged() && isolated();
		addCheck("sch_free_symbols",scoped,"R1 to L1, named VOUT, automatic placement explicitly refused; no physical changes",
			snap("editor_labelled_drawing.png"));
		if (!scoped || !bridge.saveJson(savedDraft)) return false;
		const auto bytes=readSaved(savedDraft);
		auto root=QJsonDocument::fromJson(bytes).object();
		const auto extension=root.value("schematicEditor").toObject();
		if (extension.value("version").toInt()!=2 ||
			extension.value("netLabels").toObject()!=QJsonObject::fromVariantMap(labels) ||
			!click("edNew") || !cableCount(0,0) || !bridge.loadJson(savedDraft)) return false;
		waitRenderedFrames(win,2);
		const auto intact=[&]() {
			return drawingNow()==draft && prop("netLabels").toMap()==labels && blocked() &&
				original==snapshot() && isolated() && item("edBody_L1") && item("edNetLabel_R1_b");
		};
		const bool reopened=intact();
		addCheck("sch_labelled_reopen",reopened,"Real saved v2 document reopened after clearing: names, endpoints, values, drawn L1, blank physical state");
		if (!reopened) return false;
		const auto rejectLabel=[&](const QJsonObject& badLabels) {
			auto broken=extension;
			broken["netLabels"]=badLabels;
			root["schematicEditor"]=broken;
			const auto invalidBytes=QJsonDocument(root).toJson();
			const auto revision=bridge.schematicBenchRevision();
			QSaveFile file(malformed);
			return file.open(QIODevice::WriteOnly) && file.write(invalidBytes)==invalidBytes.size() &&
				file.commit() && !bridge.loadJson(malformed) && revision==bridge.schematicBenchRevision() && intact();
		};
		const bool rejected=rejectLabel({{"R9.a","VOUT"}}) && rejectLabel({{"R1.b","N1"}}) &&
			rejectLabel({{"R1.b","VOUT"},{"L1.a","OTHER"}}) && readSaved(savedDraft)==bytes;
		addCheck("sch_labelled_invalid",rejected,"Orphan, reserved and conflicting labels rejected without changing the document");
		return rejected && click("edNew") && click("edCancel") && waitDialog(false) &&
			click("btnSchematicPanel") && isolated() && original==snapshot() && cableCount(0,0);
	};
	addCheck("sch_labelled_roundtrip",checkLabelledDraft(),"Named drawing-only net from scratch to disk and back, no changes to 3D");
	const auto checkThreeLegs=[&]() {
		if (!open() || !cableCount(0,0) || !add("CH1",.16,.5) || !click("edTurn") ||
			!add("R",.45,.5) || !click("edLibrary")) return false;
		waitRenderedFrames(win,3);
		if (!enterDrawingText("edLibrarySearch","NPN") || prop("tool").toString()!="BJT_NPN") return false;
		auto* paper=item("edBoard");
		if (!paper) return false;
		sendQtMouseClick(win,paper->mapToScene(QPointF(.78*paper->width(),.5*paper->height())));
		waitRenderedFrames(win,2);
		if (!item("edPin_Q1_c") || !wire("Q1_c","CH1_b") || !wire("CH1_a","Q1_a") ||
			!wire("CH1_a","R1_a") || !wire("R1_b","Q1_b") || !click("edNextWire") ||
			!enterDrawingText("edNetName","EMISOR") || !click("edBody_Q1") || !click("edTurn")) return false;
		const auto design=[&](const QString& footprint = {}) {
			QVariantMap inputs{{"parts",prop("parts")},{"wires",prop("wires")},{"netLabels",prop("netLabels")}};
			if (!footprint.isEmpty()) inputs.insert("footprints",QVariantMap{{"Q1",footprint}});
			return bridge.pcbDesignFromDrawing(inputs);
		};
		const auto intact=[&](bool openLeg) {
			const auto result=design();
			if (!result.value("ok").toBool()) return false;
			QMap<QString,QVariantList> terminals;
			for (const auto& obj:result.value("parts").toList()) {
				const auto record=obj.toMap();
				terminals[record.value("id").toString()]=record.value("pads").toList();
			}
			const auto v=terminals.value("V1"), q=terminals.value("Q1"), r=terminals.value("R1");
			if (v.size()!=2 || q.size()!=3 || r.size()!=2) return false;
			const auto collector=q.at(0).toMap(), base=q.at(1).toMap(), emitter=q.at(2).toMap();
			const auto plus=v.at(0).toMap(), minus=v.at(1).toMap();
			const auto c=collector.value("net").toString(), b=base.value("net").toString();
			const auto e=emitter.value("net").toString(), gnd=minus.value("net").toString();
			return collector.value("role").toString()=="C" && base.value("role").toString()=="B" && emitter.value("role").toString()=="E" &&
				!c.isEmpty() && !b.isEmpty() && !e.isEmpty() && !gnd.isEmpty() &&
				c!=b && c!=e && b!=e && c==plus.value("net").toString() && c==r.at(0).toMap().value("net").toString() &&
				b==r.at(1).toMap().value("net").toString() &&
				(openLeg ? e!=gnd && emitter.value("label").toString().isEmpty() :
					e==gnd && emitter.value("label").toString()=="EMISOR" && minus.value("label").toString()=="EMISOR") &&
				isolated() && original==snapshot();
		};
		const auto complete=cableCount(3,4) && prop("openPins").toList().isEmpty() && intact(false);
		addCheck("sch_three_to_pcb",complete,"Rotated NPN: C/B/E, CH1 and R1 verified individually on PCB; named emitter preserved",
			snap("editor_npn_rotated.png"));
		if (!complete) return false;
		// The drawing is a generic beta model, not a named TO-92 2N3904.
		// Both family options are available; pad count alone must not let a
		// three-pin potentiometer footprint through the BJT allowlist.
		const auto acceptsPackage=[&](const QString& fp,double pitch) {
			const auto result=design(fp);
			if (!result.value("ok").toBool()) return false;
			for (const auto& obj:result.value("parts").toList()) {
				const auto record=obj.toMap();
				if (record.value("id").toString()=="Q1")
					return record.value("footprint").toString()==fp &&
						qFuzzyCompare(record.value("pitch").toDouble(),pitch) &&
						record.value("pads").toList().size()==3;
			}
			return false;
		};
		const bool inlineOk=acceptsPackage(QStringLiteral("Package_TO_SOT_THT:TO-92_Inline"),1.27);
		const bool powerOk=acceptsPackage(QStringLiteral("Package_TO_SOT_THT:TO-220-3_Vertical"),2.54);
		const auto wrongPackage=design(QStringLiteral("Potentiometer_THT:Potentiometer_Bourns_3296W_Vertical"));
		const bool potRefused=wrongPackage.contains("ok") && !wrongPackage.value("ok").toBool();
		const bool packages=inlineOk && powerOk && potRefused && intact(false);
		addCheck("sch_three_footprints",packages,
			QString("Generic Q1: TO-92 Inline 1.27 mm=%1; TO-220 2.54 mm=%2; incompatible 3296W refused=%3; original preserved")
				.arg(inlineOk).arg(powerOk).arg(potRefused));
		if (!packages) return false;
		const auto fileName=QDir(uiTestDir).absoluteFilePath("drawing_npn_"+id+".json");
		const auto before=drawingNow();
		if (QFile::exists(fileName) || !bridge.saveJson(fileName) || !click("edNew") || !bridge.loadJson(fileName)) return false;
		waitRenderedFrames(win,2);
		const bool reopened=before==drawingNow() && intact(false);
		addCheck("sch_three_file",reopened,"Q1.c, EMISOR and rotation survived saving and reloading");
		if (!reopened) return false;
		// Pins beyond the real part's arity must not alias an existing lead,
		// silently disappear or cause a partial restore into this live drawing.
		const auto bytes=readSaved(fileName);
		const auto invalid=QDir(uiTestDir).absoluteFilePath("drawing_npn_bad_pin_"+id+".json");
		const auto rejectPin=[&](const QString& wrong) {
			auto root=QJsonDocument::fromJson(bytes).object();
			auto ext=root.value("schematicEditor").toObject();
			auto wires=ext.value("wires").toArray();
			wires.append(QJsonArray{wrong,QStringLiteral("CH1.b")});
			ext["wires"]=wires;
			root["schematicEditor"]=ext;
			const auto raw=QJsonDocument(root).toJson();
			const auto rev=bridge.schematicBenchRevision();
			QSaveFile file(invalid);
			return file.open(QIODevice::WriteOnly) && file.write(raw)==raw.size() &&
				file.commit() && !bridge.loadJson(invalid) && rev==bridge.schematicBenchRevision() &&
				before==drawingNow() && intact(false);
		};
		const bool bounds=!QFile::exists(invalid) && rejectPin("Q1.d") && rejectPin("R1.c") && readSaved(fileName)==bytes;
		addCheck("sch_three_pin_bounds",bounds,"No phantom fourth pin on Q1 or third pin on R1; malformed file cannot mutate the draft");
		if (!bounds) return false;
		const bool opened=wire("Q1_c","CH1_b") && click("edPreview") && problem("Q1.c") &&
			cableCount(3,3) && intact(true);
		addCheck("sch_three_open",opened,"Open Q1.c stays unconnected; no silent ground on PCB and no 3D partial placement",
			snap("editor_npn_open.png"));
		return opened && click("edBack") && intact(false) && click("edNew") && click("edCancel") && waitDialog(false) &&
			click("btnSchematicPanel") && cableCount(0,0) && original==snapshot();
	};
	addCheck("sch_three_roundtrip",checkThreeLegs(),"NPN: undo disconnected leg, preserve bench and return to blank");
	const auto checkPotDraft=[&]() {
		if (!open() || !cableCount(0,0) || !add("CH1",.16,.55) || !click("edTurn") ||
			!add("R",.52,.24) || !click("edLibrary")) return false;
		waitRenderedFrames(win,3);
		if (!enterDrawingText("edLibrarySearch","trimpot") || prop("tool").toString()!="POT")
			return false;
		auto* paper=item("edBoard");
		if (!paper) return false;
		sendQtMouseClick(win,paper->mapToScene(QPointF(.78*paper->width(),.68*paper->height())));
		waitRenderedFrames(win,2);
		const auto label=[&](const QString& pin,const QString& role) {
			auto* hit=item(QString("edPin_RV1_")+pin);
			return hit && hit->property("roleLabel").toString().startsWith(role);
		};
		if (!cableCount(3,0) || !label("a","A") || !label("b","B") || !label("c","W") ||
			!wire("RV1_c","R1_b") || !wire("CH1_a","RV1_a") || !wire("CH1_b","RV1_b") ||
			!wire("CH1_b","R1_a") || !click("edNextWire") ||
			!enterDrawingText("edNetName","CURSOR") || !click("edBody_RV1") || !click("edTurn")) return false;
		const QString fp=QStringLiteral("Potentiometer_THT:Potentiometer_Bourns_3296W_Vertical");
		const auto design=[&](const QString& footprint) {
			return bridge.pcbDesignFromDrawing({{"parts",prop("parts")},{"wires",prop("wires")},{"netLabels",prop("netLabels")},
				{"footprints",QVariantMap{{"RV1",footprint}}}});
		};
		const auto pinCheck=[&](bool openCursor) {
			const auto result=design(fp);
			if (!result.value("ok").toBool()) return false;
			QMap<QString,QVariantMap> components;
			for (const auto& obj:result.value("parts").toList()) {
				const auto record=obj.toMap();
				components[record.value("id").toString()]=record;
			}
			const auto rv=components.value("RV1");
			const auto p=rv.value("pads").toList(), v=components.value("V1").value("pads").toList();
			const auto r=components.value("R1").value("pads").toList();
			if (p.size()!=3 || v.size()!=2 || r.size()!=2 ||
				rv.value("footprint").toString()!=fp || !qFuzzyCompare(rv.value("pitch").toDouble(),2.54)) return false;
			const auto a=p.at(0).toMap(), w=p.at(1).toMap(), b=p.at(2).toMap();
			const auto netA=a.value("net").toString(), netW=w.value("net").toString(), netB=b.value("net").toString();
			const auto netR=r.at(1).toMap().value("net").toString();
			return a.value("number").toString()=="1" && b.value("number").toString()=="3" && w.value("number").toString()=="2" &&
				a.value("role").toString()=="1" && b.value("role").toString()=="3" && w.value("role").toString()=="W" &&
				!netA.isEmpty() && !netB.isEmpty() && !netW.isEmpty() && netA!=netB && netA!=netW && netB!=netW &&
				netA==v.at(0).toMap().value("net").toString() && netB==v.at(1).toMap().value("net").toString() &&
				netB==r.at(0).toMap().value("net").toString() &&
				(openCursor ? netW!=netR && w.value("label").toString().isEmpty() :
					netW==netR && w.value("label").toString()=="CURSOR") && isolated() && original==snapshot();
		};
		const auto mismatch=design(QStringLiteral("Package_TO_SOT_THT:TO-92_Inline"));
		const bool mapped=pinCheck(false) && mismatch.contains("ok") && !mismatch.value("ok").toBool();
		addCheck("sch_pot_pad_map",mapped,"RV1: A=pad 1, W=pad 2, B=pad 3; THT 3296W 2.54 mm and wrong TO-92 refused",
			snap("editor_pot_rotated.png"));
		if (!mapped) return false;
		const auto marks=junctionMarks();
		const bool forkVisible=std::ranges::any_of(marks,[](const QVariant& mark) {
			const auto j=mark.toMap();
			return j.value("pin").toString()=="CH1.b" && j.value("net").toString()=="0" && j.value("arms").toList().size()==3;
		});
		addCheck("sch_pot_shared_junction",forkVisible,
				 "A three-arm joint appears only at the shared terminal CH1.b; V+ and CURSOR stay separate");
		if (!forkVisible) return false;
		const auto file=QDir(uiTestDir).absoluteFilePath("drawing_rv_"+id+".json");
		const auto before=drawingNow();
		const auto aliases=prop("netLabels");
		if (QFile::exists(file) || !bridge.saveJson(file) || !click("edNew") || !bridge.loadJson(file))
			return false;
		waitRenderedFrames(win,3);
		const bool persisted=before==drawingNow() && prop("netLabels")==aliases && pinCheck(false) &&
			label("a","A") && label("b","B") && label("c","W");
		addCheck("sch_pot_reopen",persisted,"Rotated RV1 and named cursor stay in the original draft on disk, not on the 3D bench");
		if (!persisted) return false;
		const bool blockedW=wire("RV1_c","R1_b") && click("edPreview") && problem("RV1.c") && cableCount(3,3) && pinCheck(true);
		addCheck("sch_pot_open_wiper",blockedW,"Disconnected W stays on pad 2 as independent net, no hidden short or 3D mutation",
			snap("editor_pot_open.png"));
		const bool preview=blockedW && click("edBack") && pinCheck(false) && click("edPreview") && ready() &&
			prop("plan").toMap().value("assignments").toList().size()==5 &&
			prop("plan").toMap().value("jumpers").toList().size()==3 && isolated() && original==snapshot();
		addCheck("sch_pot_preview",preview,"Connected W: five pins, two leads and a return jumper, bench unchanged");
		if (!preview || !click("edApply") || !waitDialog(false) || !clearInspect()) return false;
		const auto& board=bridge.state();
		const auto rv=std::ranges::find_if(board.comps,[](const auto& c){return c.id=="RV1";});
		const auto load=std::ranges::find_if(board.comps,[](const auto& c){return c.id=="R1";});
		const bool mounted=isolated() && board.psu.ch1On && board.comps.size()==2 && board.wires.size()==3 &&
			bridge.canUndo() && bridge.dynamicMeshes()!=meshesBefore && rv!=board.comps.end() && load!=board.comps.end() &&
			rv->kind=="POT" && rv->actual==10000. && rv->potPos==.5 && rv->a=="H:4:27" && rv->b=="H:4:25" &&
			rv->c=="H:4:26" && load->kind=="R" && load->actual==1000. && load->a=="H:0:20" && load->b=="H:0:26";
		auto local=board;
		local.solverBackend="mna"; local.psu.on=true;
		const auto solved=lab::solveBench(local);
		const auto d=std::ranges::find_if(solved.compDiags,[](const auto& part){return part.id=="R1";});
		// R1.a is the return: Vab is negative. W sees 5k in parallel with the 1k load.
		const bool correct=mounted && solved.ok && solved.dc.ok && !solved.psuCC && solved.psuVout>4.9 &&
			d!=solved.compDiags.end() && !d->openBranch && std::abs(d->voltageV+solved.psuVout/7.)<1.e-5 &&
			std::abs(d->currentA+solved.psuVout/7000.)<1.e-8 && isolated();
		edCamera(-50.,174.,.20); waitRenderedFrames(win,2);
		addCheck("sch_pot_mna",correct,"Only the detached copy energized: V(W) = V(CH1)/7, signed R1 drop and current",
			snap("sch_pot_mounted.png"));
		const bool reverted=correct && open() && enabled("edUndoBoard") && click("edUndoBoard") &&
			blocked() && bridge.canRedo() && original==snapshot() && before==drawingNow() && pinCheck(false);
		addCheck("sch_pot_undo",reverted,"One undo restores the empty bench and keeps the complete 2D draft");
		return reverted && click("edNew") &&
			click("edCancel") && waitDialog(false) && click("btnSchematicPanel") && cableCount(0,0) && original==snapshot();
	};
	addCheck("sch_pot_roundtrip",checkPotDraft(),"Full POT drawing, PCB, persistence, open cursor and undo through real app");
	const auto path=QDir(uiTestDir).filePath("schematic_views.json");
	const auto bytes=QJsonDocument(QJsonObject{{"runId",id},{"views",views}}).toJson(QJsonDocument::Indented);
	QSaveFile file(path);
	const bool saved=file.open(QIODevice::WriteOnly) && file.write(bytes)==bytes.size() && file.commit();
	addCheck("sch_view_manifest",saved && views.size()==12,id+" / "+path);
};
runSchematicUi();
