	// Included by runSchematicUi after unchanged(). The opt-in test returns
	// before writing the existing twelve-view optical manifest.
	if (cliArgs.contains("--schematic-n04-only")) {
		const auto focusAtStart=QGuiApplication::focusWindow();
		auto* paper=item("edBoard");
		const bool placed=paper && paper->width()>=402. && paper->height()>=250. && cableCount(0,0) &&
			add("CH1",.12,.50) && add("R",.34,.17) && add("R",.79,.17) &&
			add("C",.34,.83) && add("C",.79,.83);
		const auto numericEdit=[&](const QString& ref,const QString& value) {
			if (!click("edBody_"+ref) || !click("edValue")) return false;
			auto* f=item("edValue");
			if (!f || f->window()!=win || !f->hasFocus()) return false;
			const bool local=!f->hasActiveFocus();
			QObject* target=local ? static_cast<QObject*>(f) : static_cast<QObject*>(win);
			const auto key=[&](int k,const QString& text={}) {
				QKeyEvent down(QEvent::KeyPress,k,Qt::NoModifier,text);
				QKeyEvent up(QEvent::KeyRelease,k,Qt::NoModifier,text);
				QCoreApplication::sendEvent(target,&down);
				QCoreApplication::sendEvent(target,&up);
			};
			const auto n=f->property("text").toString().size();
			key(Qt::Key_End);
			for (qsizetype k=0;k<n;++k) key(Qt::Key_Backspace);
			for (const auto c:value) key(Qt::Key_0+c.digitValue(),QString(c));
			if (f->property("text").toString()!=value) return false;
			if (local) {
				QFocusEvent leave(QEvent::FocusOut,Qt::MouseFocusReason);
				QCoreApplication::sendEvent(f,&leave);
			}
			return click("edBody_R1"); // commit by leaving the field
		};
		const bool drawn=placed && numericEdit("R2","2200") && numericEdit("C2","47") &&
			wire("CH1_a","R1_a") && wire("R1_b","R2_a") && wire("R1_b","C1_a") &&
			wire("R2_b","C2_a") && wire("C1_b","CH1_b") && wire("C2_b","CH1_b") &&
			cableCount(5,6) && blocked() && unchanged() && QGuiApplication::focusWindow()==focusAtStart;
		addCheck("sch_n04_draw",drawn,"Blank sheet: five pointer placements, two typed values and twelve pin clicks",snap("n04-drawing.png"));
		if (!drawn) return;
		const auto drawing=[&](){return QVariantList{prop("parts"),prop("wires"),prop("nets")};};
		const auto savedDraft=drawing();
		const QMap<QString,double> values{{"R1",1000.},{"R2",2200.},{"C1",100.e-9},{"C2",47.e-9}};
		const Located expectedPins{
			{"R1.a","H:2:38"},{"R1.b","H:2:32"},{"R2.a","H:4:14"},{"R2.b","H:4:20"},
			{"C1.a","H:0:32"},{"C1.b","H:0:26"},{"C2.a","H:2:20"},{"C2.b","H:2:26"}};
		const Located expectedWires{
			{"0:PSU_CH1_POS","H:0:38"},{"1:PSU_CH1_NEG","H:4:26"},{"4:H:4:32","H:0:14"}};
		const auto valuesOk=[&](const QMap<QString,double>& seen) {
			if (seen.size()!=values.size()) return false;
			for (auto it=values.cbegin();it!=values.cend();++it)
				if (!seen.contains(it.key()) || !std::isfinite(seen.value(it.key())) ||
					std::abs(seen.value(it.key())-it.value())>1.e-10*it.value()) return false;
			return true;
		};
		const bool proposed=click("edPreview") && ready() && unchanged() && drawing()==savedDraft;
		const auto plan=prop("plan").toMap(), approved=prop("approved").toMap();
		const auto as=plan.value("assignments").toList(), js=plan.value("jumpers").toList();
		const auto token=plan.value("previewToken").toString();
		const auto* detailItem=item("edDetails");
		const auto detail=detailItem ? detailItem->property("text").toString() : QString{};
		Located shownPins,shownWires;
		QMap<QString,double> submitted;
		QSet<QString> sockets;
		bool labelled=true;
		for (const auto& v:as) {
			const auto m=v.toMap();
			const auto key=m.value("id").toString()+"."+m.value("pin").toString();
			const auto hole=m.value("hole").toString();
			shownPins[key]=hole; sockets.insert(hole);
			labelled &= detail.contains(key) && addressShown(detail,hole);
		}
		for (const auto& v:js) {
			const auto m=v.toMap();
			const auto from=m.value("from").toString(), to=m.value("to").toString();
			shownWires[m.value("color").toString()+":"+from]=to;
			sockets.insert(to); labelled &= addressShown(detail,to);
			if (from.startsWith("H:")) { sockets.insert(from); labelled &= addressShown(detail,from); }
		}
		for (const auto& v:approved.value("elements").toList()) {
			const auto m=v.toMap(); submitted[m.value("id").toString()]=m.value("value").toDouble();
		}
		const bool planOk=proposed && labelled && as.size()==8 && js.size()==3 && sockets.size()==12 &&
			shownPins==expectedPins && shownWires==expectedWires && valuesOk(submitted);
		addCheck("sch_n04_preview",planOk,"Exact 12 available contacts, 8 pins and 3 cables; no physical mutation",snap("n04-preview.png"));
		if (!planOk) return;
		const bool clicked=click("edApply") && waitDialog(false) && clearInspect() &&
			!win->property("schematicPanelOpen").toBool() && win->property("activeView").toString()=="Protoboard";
		const auto& state=bridge.state();
		Located mountedPins,mountedWires;
		QMap<QString,double> actual;
		bool physical=clicked && isolated() && state.comps.size()==4 && state.wires.size()==3 &&
			bridge.canUndo() && bridge.dynamicMeshes()!=meshesBefore;
		for (const auto& p:state.comps) {
			const auto ref=QString::fromStdString(p.id);
			mountedPins[ref+".a"]=QString::fromStdString(p.a);
			mountedPins[ref+".b"]=QString::fromStdString(p.b);
			actual[ref]=p.actual;
			physical &= p.nominal==p.actual && p.kind==(ref.startsWith("R")?"R":"C") &&
				p.failure.empty() && p.lifted.empty() && !p.pinADisconnected && !p.pinBDisconnected;
		}
		for (const auto& w:state.wires)
			mountedWires[QString::number(w.color)+":"+QString::fromStdString(w.a)]=QString::fromStdString(w.b);
		const auto P=clip(mountedPins.value("R1.a")), X=clip(mountedPins.value("C1.a"));
		const auto X2=clip(mountedPins.value("R2.a")), Y=clip(mountedPins.value("R2.b")), N=clip(mountedPins.value("C1.b"));
		const QSet<QString> groups{P,X,X2,Y,N};
		physical &= mountedPins==expectedPins && mountedWires==expectedWires && valuesOk(actual) &&
			groups.size()==5 && !groups.contains(QString{}) &&
			clip(mountedPins.value("R1.b"))==X && clip(mountedPins.value("C2.a"))==Y &&
			clip(mountedPins.value("C2.b"))==N && clip(mountedWires.value("0:PSU_CH1_POS"))==P &&
			clip(mountedWires.value("1:PSU_CH1_NEG"))==N && clip("H:4:32")==X &&
			clip(mountedWires.value("4:H:4:32"))==X2;
		const auto camera=edCamera(-50.,174.,.20);
		waitRenderedFrames(win,2);
		const auto image=snap("n04-mount-oblique.png");
		addCheck("sch_n04_topology",physical && camera.contains("pitch") && QImageReader(image).size().isValid(),
			"Four electrical nets across five distinct clips; the blue jumper joins only the two X clips",image);
		if (!physical) return;

		const auto jackets=[&](){
			struct Profile { double radius; std::vector<QVector3D> spine; };
			std::vector<Profile> traces;
			QSet<QString> keys,shells;
			for (const auto& v:bridge.dynamicMeshes()) {
				const auto m=v.toMap();
				const auto key=m.value("traceKey").toString();
				if (!key.startsWith("wire:")) continue;
				if (m.contains("jumperShell")) {
					const auto socket=m.value("jumperShell").toString();
					if (shells.contains(socket)) return -1.;
					shells.insert(socket);
				}
				if (m.value("kind").toString()!="cable") continue;
				const auto* geom=m.value("cableGeometry").value<QQuick3DGeometry*>();
				const auto sides=m.value("cableSides").toInt();
				const double radius=m.value("rad").toDouble();
				if (!geom || sides<8 || geom->stride()!=6*sizeof(float) || keys.contains(key) ||
					!std::isfinite(radius) || radius<.00054 || radius>.00086) return -1.;
				keys.insert(key);
				const auto bytes=geom->vertexData();
				const auto count=bytes.size()/geom->stride()-2*(sides+1);
				if (count<2*sides || count%sides) return -1.;
				Profile line{radius,{}};
				for (qsizetype k=0;k<count;k+=sides) {
					QVector3D centre;
					for (int j=0;j<sides;++j) {
						float xyz[3];
						std::memcpy(xyz,bytes.constData()+(k+j)*geom->stride(),sizeof(xyz));
						centre+=QVector3D(xyz[0],xyz[1],xyz[2]);
					}
					centre/=float(sides);
					if (!line.spine.empty()) {
						const auto from=line.spine.back(), delta=centre-from;
						const float length=delta.length();
						if (!std::isfinite(length) || length>2.f) return -1.;
						const int steps=int(std::ceil(length*2000.f));
						for (int j=1;j<steps;++j) line.spine.push_back(from+delta*(float(j)/steps));
					}
					line.spine.push_back(centre);
				}
				traces.push_back(std::move(line));
			}
			const QSet<QString> expectedShells{"H:0:38","H:4:26","H:4:32","H:0:14"};
			if (traces.size()!=3 || shells!=expectedShells) return -1.;
			double least=1.e6;
			for (std::size_t i=0;i<traces.size();++i) for (std::size_t j=0;j<i;++j) {
				const auto& a=traces[i]; const auto& b=traces[j];
				float best=1.e9f;
				for (const auto& p:a.spine) for (const auto& q:b.spine) best=std::min(best,(p-q).lengthSquared());
				least=std::min(least,1.e3*(std::sqrt(best)-a.radius-b.radius)-.5);
			}
			return least;
		};
		const auto nearest=jackets();
		const QJsonObject geometry{{"source","rendered_jackets"},
			{"housings",nearest>.20?4:0},{"jacket_count",nearest>.20?3:0},{"lower_bound_mm",nearest}};
		addCheck("sch_n04_jackets",nearest>.20,
			QString::fromUtf8(QJsonDocument(geometry).toJson(QJsonDocument::Compact)));

		const auto mounted=snapshot();
		auto local=state;
		local.psu.on=true; local.solverBackend="mna"; local.scope.sdiv=300.e-6;
		const lab::BoardNets nets(local);
		const auto xKey=nets.node(mountedPins.value("C1.a").toStdString());
		const auto yKey=nets.node(mountedPins.value("C2.a").toStdString());
		const auto result=lab::solveBench(local);
		bool tracesOk=result.ok && result.tr.ok && xKey!=yKey && xKey!="0" && yKey!="0" &&
			result.tr.traces.contains(xKey) && result.tr.traces.contains(yKey) &&
			std::abs(result.tr.dt-2.5e-6)<1.e-12 && snapshot()==mounted && isolated();
		QJsonObject observations{{"source","mna_copy_not_acquisition"},{"dt_s",result.tr.dt}};
		if (tracesOk) {
			const auto& vx=result.tr.traces.at(xKey); const auto& vy=result.tr.traces.at(yKey);
			tracesOk=vx.size()==1201 && vy.size()==1201;
			if (tracesOk) {
				const auto half=[](const auto& trace) {
					return int(std::find_if(trace.begin(),trace.end(),[](double v){return v>=2.5;})-trace.begin());
				};
				const int halfX=half(vx), halfY=half(vy);
				observations["samples"]=int(vx.size());
				observations["x60_v"]=vx[60]; observations["y60_v"]=vy[60];
				observations["x120_v"]=vx[120]; observations["y120_v"]=vy[120];
				observations["x_half_index"]=halfX; observations["y_half_index"]=halfY;
				// Independent KCL anchors on the shared 2.5 us sample grid.
				tracesOk=std::abs(vx[60]-3.3871512513)<5.e-6 && std::abs(vy[60]-1.9444416210)<5.e-6 &&
					std::abs(vx[120]-4.2808222072)<5.e-6 && std::abs(vy[120]-3.5162289286)<5.e-6 &&
					halfX==33 && halfY==78;
			}
		}
		addCheck("sch_n04_two_taps",tracesOk,
			QString::fromUtf8(QJsonDocument(observations).toJson(QJsonDocument::Compact)));
		const bool refused=open() && drawing()==savedDraft && click("edPreview") && problem("ocupada") &&
			enabled("edUndoBoard") && snapshot()==mounted && isolated();
		const bool undo=refused && click("edUndoBoard") && unchanged() && drawing()==savedDraft &&
			bridge.canRedo() && blocked() && !enabled("edUndoBoard");
		const bool noReplay=undo && errorCode(bridge.applySchematicBuild(approved,token))=="stale_preview" &&
			bridge.canRedo() && unchanged();
		addCheck("sch_n04_undo",noReplay,"Occupied preview refused, real Undo restores empty bank, drawing retained, API ticket cannot replay",
			snap("n04-after-undo.png"));
		return;
	}
