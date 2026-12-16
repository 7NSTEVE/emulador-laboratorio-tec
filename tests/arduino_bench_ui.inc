// Invoked by --ui-test (also --ui-test DIR --uno-only). No OS input.
// Sketches, NTC temperature, placement tool and the isolated P2 digital inputs are seeded.
// All jumper endpoints and transitions are driven by Qt window mouse events.
auto unoButton = [&](const QString& name) {
    QList<QQuickItem*> stack{win->contentItem()};
    while (!stack.isEmpty()) {
        QQuickItem* item = stack.takeLast();
        if (item->objectName() == name && item->isVisible() && item->isEnabled()) {
            const QPointF p = item->mapToScene(QPointF(item->width()/2., item->height()/2.));
            if (!QRectF(0,0,win->width(),win->height()).contains(p)) break;
            sendQtMouseClick(win,p);
            waitRenderedFrames(win,2);
            return true;
        }
        stack.append(item->childItems());
    }
    qWarning() << "UNO button unavailable:" << name;
    return false;
};
auto unoPick = [&](const QPointF& p, const QString& expected) {
    const QString hitName = debugPickAt(win,p);
    if (hitName != expected || !QRectF(0,0,win->width(),win->height()).contains(p)) {
        qWarning() << "UNO pick" << p << "expected" << expected << "got" << hitName;
        return false;
    }
    sendQtMouseClick(win,p);
    return true;
};
auto unoProject = [&](double x, double y, double z) {
    QVariant pixel;
    QMetaObject::invokeMethod(win, "projectWorldToViewport", Q_RETURN_ARG(QVariant, pixel),
                              Q_ARG(QVariant,x), Q_ARG(QVariant,y), Q_ARG(QVariant,z));
    return parseXY(pixel);
};
auto unoPart = [&](double x, double y, double z, const QString& name) {
    return unoPick(unoProject(x,y,z),name);
};
bridge.clearBreadboard();
bridge.setArduinoCoupled(false);
bridge.arduinoSetSensors(35,38,460,-1);
const bool ntcReady = bridge.arduinoSelectSketch("ntc_temp_alarm");
waitRenderedFrames(win,3);
const bool panelReady = unoButton("btnArduinoPanel") && win->property("arduinoPanelOpen").toBool()
    && win->property("activeView").toString()=="Arduino";
const auto& board = bridge.arduino();
const bool room = ntcReady && panelReady && !board.actuators().buzzerOn && !board.pinSpec(13).digitalHigh;
const bool alarm = room && unoPart(.112,.0047,.329,"UNO_HEAT") && board.sensors().ambientTempC==43.
    && board.actuators().buzzerOn && board.actuators().buzzerFreqHz==2000.
    && board.pinSpec(13).digitalHigh && board.actuators().lcdLine1.find("ALARM!")!=std::string::npos;
const auto hotCapture = snap("uno-ntc-alarm.png");
const bool normal = unoPart(.098,.0047,.329,"UNO_COOL") && board.sensors().ambientTempC==38.
    && !board.actuators().buzzerOn && !board.pinSpec(13).digitalHigh
    && board.actuators().lcdLine1.find("NORMAL")!=std::string::npos;
addCheck("uno_ntc_3d_alarm_and_recovery",alarm && normal,
         QString("38 -> 43 -> 38 C; panel=%1, alarm/LCD/D13=%2, normal=%3")
           .arg(panelReady).arg(alarm).arg(normal),hotCapture);

// Exercise the real Qt menu, including the product's registry order. No C++ sketch
// selection is substituted for the user-facing selector.
auto chooseProfile = [&](const QString& id, const QString& label) {
    auto* box = win->findChild<QQuickItem*>("unoSketchBox");
    auto ids = bridge.arduinoStateMap().value("builtinSketchIds").toStringList();
    ids.removeAll("custom_hex");
    ids.removeAll("custom_sketch");
    const int index = ids.indexOf(id);
    if (!box || index < 0 || ids.count(id) != 1 || box->property("count").toInt() != ids.size() ||
        !unoButton("unoSketchBox")) return false;
    waitRenderedFrames(win, 3);
    auto* popup = box->property("popup").value<QObject*>();
    auto* list = popup ? popup->property("contentItem").value<QQuickItem*>() : nullptr;
    QQuickItem* option = nullptr;
    if (!list || !QMetaObject::invokeMethod(list, "itemAtIndex", Q_RETURN_ARG(QQuickItem*, option),
                                            Q_ARG(int, index)) || !option || !option->isVisible()) return false;
    const auto point = option->mapToScene(QPointF(option->width() * .5, option->height() * .5));
    if (!QRectF(0,0,win->width(),win->height()).contains(point)) return false;
    sendQtMouseClick(win, point);
    waitRenderedFrames(win, 3);
    return board.activeSketchId() == id.toStdString() && box->property("currentIndex").toInt() == index &&
           box->property("displayText").toString() == label;
};
constexpr int p2Pins[]{3,5,6,9};
auto hubId=[&](int i) { return i==0 ? QStringLiteral("UNO_SERVO") : QString("UNO_SERVO_%1").arg(p2Pins[i]); };
auto hubX=[](int i) { return .075+.034*(i%2); };
auto hubZ=[](int i) { return .266+.035*(i/2); };
auto hornPoint = [&](int i, bool raised) {
    // OUTER half of the horn (local +X rotated around Y), not its pivot.
    return unoProject(hubX(i)+(raised?0.:.0002094),.02585,hubZ(i)+(raised?-.012:.0119982));
};

// Probe each rendered hub at its world position. A changed sketch, a stale
// servo ID, an intercepted click or a double dispatch must fail the check.
{
    const bool wasRunning=win->property("arduinoAutoRun").toBool();
    win->setProperty("arduinoAutoRun",false);
    const bool course = panelReady && chooseProfile("dl_p2_codigo_ino", "P2 · Código original");
    const bool greeting = course && board.actuators().lcdLine0 == "> HOLA USUARIO <" &&
        board.actuators().servoAnglesByPin.empty();
    bool advanced = greeting;
    for (int i=0; i<10 && advanced; ++i) advanced = unoButton("unoSketchStep");
    const auto motorPoint = unoProject(.149,.024,.2784);
    const auto driverPoint = unoProject(.149,.0234,.31255);
    const QRectF canvas(0,0,win->width(),win->height());
    const bool noDriver = course && canvas.contains(motorPoint) && canvas.contains(driverPoint) &&
        debugPickAt(win,motorPoint) != "UNO_L298N" && debugPickAt(win,driverPoint) != "UNO_L298N";
    const bool noInputs = advanced && std::abs(board.simTimeSec()-1.05)<1.e-8 &&
        board.actuators().lcdLine0.find("P2 SIN DATOS")==0 && board.actuators().lcdLine1.find("Entrada D8")==0 &&
        board.actuators().servoAnglesByPin.empty() && !board.pinSpec(10).digitalHigh;
    const auto originalCapture = snap("uno-p2-curso-sin-entradas.png");
    const bool ready = panelReady && chooseProfile("dl_p2_i2c_servos_l298n", "P2 · Extensión L298N");
    const bool withDriver = ready && debugPickAt(win,unoProject(.149,.024,.2784)) == "UNO_L298N" &&
        debugPickAt(win,unoProject(.149,.0234,.31255)) == "UNO_L298N";
    addCheck("uno_p2_catalog_selector",greeting && noInputs && noDriver && withDriver,
             QString("course=%1 greeting=%2 D8 missing=%3 no L298N=%4 extension=%5 L298N=%6")
                 .arg(course).arg(greeting).arg(noInputs).arg(noDriver).arg(ready).arg(withDriver),originalCapture);
    int reached=0, arms=0, drives=0, hints=0;
    for (int i=0; i<4 && ready; ++i) {
        // Deliberate one-hot sensor inputs on the uncoupled board, not MNA wires.
        const bool motor=(i%2)!=0;
        bridge.arduino().applyExternalPinVoltages({
            {"ARD:D8",i==0?5.:0.}, {"ARD:D11",i==1?5.:0.}, {"ARD:D12",i==2?5.:0.},
            {"ARD:D13",i==3?5.:0.}, {"ARD:D4",motor?5.:0.}});
        const auto before=board.simTimeSec();
        const bool picked=unoPart(hubX(i),.0264,hubZ(i),hubId(i));
        waitRenderedFrames(win,2);
        if (picked && std::abs(board.simTimeSec()-before-.1)<1.e-8) ++reached;
        const auto hint=win->property("hoverText").toString();
        if (hint.contains(QString("D%1 ").arg(p2Pins[i])) && hint.contains("180°")) ++hints;
        const auto& state=board.actuators();
        if (state.l298nDirection==(motor?"CW":"STOP") &&
            std::abs(state.l298nPwm-(motor?200./255.:0.))<1.e-8) ++drives;
        for (int k=0; k<4; ++k) {
            const bool raised=(i==k);
            const auto angle=state.servoAnglesByPin.find(p2Pins[k]);
            const auto point=hornPoint(k,raised);
            if (angle!=state.servoAnglesByPin.end() && angle->second==(raised?180.:1.) &&
                QRectF(0,0,win->width(),win->height()).contains(point) &&
                debugPickAt(win,point)==hubId(k)) ++arms;
        }
    }
    // Capture before releasing D13 and D4: D9 is at 180°, the others at 1°.
    const auto p2Capture=snap("uno-p2-servo-hubs.png");
    const auto motorStart=board.simTimeSec();
    const bool motorClick=ready && unoPart(.149,.024,.2784,"UNO_L298N");
    const auto runningHint=win->property("hoverText").toString();
    const bool running=motorClick && runningHint.contains("CW") && runningHint.contains("78%") &&
        std::abs(board.simTimeSec()-motorStart-.1)<1.e-8;
    bridge.arduino().clearExternalPinDrives();
    const bool packageClick=running && unoPart(.149,.0234,.31255,"UNO_L298N");
    const auto stoppedHint=win->property("hoverText").toString();
    addCheck("uno_p2_motor_package",hints==4 && packageClick && stoppedHint.contains("STOP") &&
             stoppedHint.contains("0%") && board.actuators().l298nDirection=="STOP" &&
             std::abs(board.simTimeSec()-motorStart-.2)<1.e-8,
             QString("%1/4 servo hints; motor: %2; package: %3").arg(hints).arg(runningHint).arg(stoppedHint));
    addCheck("uno_p2_four_servo_hubs",ready && reached==4 && arms==16 && drives==4,
             QString("%1/4 hub clicks (100 ms), %2/16 horn angles picked, %3/4 motor states; seeded P2 inputs")
                 .arg(reached).arg(arms).arg(drives),p2Capture);
    auto framing=[&](double x0, double x1, double y0, double y1, double z0, double z1) {
        QVariant rect;
        if (!QMetaObject::invokeMethod(win,"schematicViewportRect",Q_RETURN_ARG(QVariant,rect))) return false;
        const auto f=rect.toString().split(',');
        if (f.size()!=4) return false;
        const auto view=QRectF(f[0].toDouble(),f[1].toDouble(),f[2].toDouble(),f[3].toDouble()).adjusted(1,1,-1,-1);
        for (double x : {x0,x1}) for (double y : {y0,y1}) for (double z : {z0,z1})
            if (!view.contains(unoProject(x,y,z))) return false;
        return true;
    };
    // Board + accessories, driver base and raised motor at their actual heights.
    const bool standalone=ready && framing(-.020,.131,0.,.0265,.230,.340) &&
        framing(.127,.171,0.,.0115,.296,.340) && framing(.136,.162,0.,.0255,.244,.316);
    setViewAndWait(win,"Montaje UNO");
    const bool assembly=win->property("activeView").toString()=="Montaje UNO" &&
        framing(-.301,.171,-.004,.058,.151,.340);
    addCheck("uno_p2_motor_framing",standalone && assembly,
             QString("P2 motor and four servos inside free viewport: UNO %1; assembly %2")
                 .arg(standalone).arg(assembly),snap("uno-p2-assembly.png"));
    setViewAndWait(win,"Arduino");
    const bool radar=panelReady && bridge.arduinoSelectSketch("hcsr04_servo_radar");
    waitRenderedFrames(win,3);
    const auto before=board.simTimeSec();
    const bool legacy=radar && unoPart(.088,.0264,.293,"UNO_SERVO");
    addCheck("uno_radar_servo_hub",legacy && std::abs(board.simTimeSec()-before-.1)<1.e-8,
             "Single D9 radar retained after leaving four-servo mode");
    // Generated local Blink only. Exercise the same Qt controller as the manual +0.1s action.
    {
        using Uno = lab::mcu::ArduinoUno;
        std::string hex, error;
        (void)Uno::assembleBlinkLed13Hex(hex, 2000);
        const bool loaded = bridge.arduinoLoadHex(QString::fromStdString(hex)).value("ok").toBool();
        const auto pending = [&]() {
            return bridge.arduinoStateMap().value("pendingAvrCycles").toULongLong();
        };
        bridge.arduinoReset();
        bridge.arduinoStep(.1);
        const auto firstCycles = board.avr().totalCycles;
        const auto firstPending = pending();
        bridge.arduinoStep(.1);
        const bool oneJob = firstPending && pending() == firstPending && firstCycles == board.avr().totalCycles;
        bridge.arduinoCancelStep();
        waitRenderedFrames(win, 2);
        const bool cancelled = !pending() && firstCycles == board.avr().totalCycles;
        addCheck("uno_hex_cancel_bounded", loaded && oneJob && cancelled &&
                 firstCycles >= 32000 && firstCycles <= 32008 && firstPending + firstCycles == 1600000 &&
                 std::abs(board.simTimeSec() - static_cast<double>(firstCycles) / Uno::kClockHz) < 1e-12,
                 QString("first=%1 remaining=%2 cancel=%3").arg(qulonglong(firstCycles)).arg(firstPending).arg(cancelled));
        bridge.arduinoReset();
        bridge.arduinoStep(.1);
        if (pending()) {
            QEventLoop drain;
            QObject::connect(&bridge, &lab3d::LabBridge::arduinoChanged, &drain, [&]() {
                if (!pending()) drain.quit();
            });
            QTimer::singleShot(7000, &drain, &QEventLoop::quit);
            drain.exec();
        }
        auto ref = std::make_unique<Uno>();
        const bool reference = ref->loadIntelHex(hex, error);
        for (std::uint64_t tick = 1; tick <= 10; ++tick) {
            const auto target = tick * 160000;
            if (target > ref->avr().totalCycles)
                ref->step(static_cast<double>(target - ref->avr().totalCycles) / Uno::kClockHz);
        }
        const auto elapsedCycles = board.avr().totalCycles;
        addCheck("uno_hex_cpu_clock", loaded && reference && !pending() &&
                 elapsedCycles >= 1600000 && elapsedCycles <= 1600008 && elapsedCycles == ref->avr().totalCycles &&
                 std::abs(board.simTimeSec() - static_cast<double>(elapsedCycles) / Uno::kClockHz) < 1e-12 &&
                 board.pinSpec(13).digitalHigh == ref->pinSpec(13).digitalHigh &&
                 board.actuators().serialLog == ref->actuators().serialLog && !board.actuators().serialLog.empty(),
                 QString("100 ms Qt vs 10 x 10 ms core, cycles=%1").arg(qulonglong(elapsedCycles)));
        bridge.arduinoStep(.1);
        bridge.arduinoReset();
        waitRenderedFrames(win, 2);
        const bool resetStopped = !pending() && !board.avr().totalCycles && board.simTimeSec() == 0.;
        bridge.arduinoStep(.1);
        const bool replaced = bridge.arduinoSelectSketch("blink_d13");
        waitRenderedFrames(win, 2);
        addCheck("uno_hex_cancel_stale", loaded && resetStopped && replaced && !pending() &&
                 board.activeSketchId() == "blink_d13" && std::abs(board.simTimeSec() - .05) < 1e-12,
                 "Reset and sketch replacement cancel pending AVR work");
    }
    win->setProperty("arduinoAutoRun",wasRunning);
}
const bool blinking = bridge.arduinoSelectSketch("blink_d13");
const bool coupled = unoButton("unoCoupled") && bridge.arduinoCoupled();
setViewAndWait(win,"Protoboard");
bridge.setActiveTool("R_1k");
auto unoHole = [&](const QString& ep) { return unoPick(projectHole(win,bridge,ep),"PB_SURFACE"); };
const bool resistor = unoHole("H:2:26") && unoHole("H:2:34") && bridge.state().comps.size()==1
    && bridge.state().comps[0].actual==1000.;
auto jumperTo = [&](const QString& hole, const QString& pin) {
    const auto sizeBefore = bridge.state().wires.size();
    const QString end = "ARD:" + pin;
    if (!unoButton("unoConnectPin") || bridge.activeTool()!="wire" ||
        win->property("activeView").toString()!="Protoboard" || !unoHole(hole) ||
        bridge.pendingHoleA()!=hole || !unoButton("unoViewBoard") ||
        win->property("activeView").toString()!="Arduino" ||
        !unoPick(projectHole(win,bridge,end),"UNO_PIN_" + pin)) return false;
    const auto& wires = bridge.state().wires;
    return wires.size()==sizeBefore+1 && wires.back().a==hole.toStdString()
        && wires.back().b==end.toStdString() && bridge.pendingHoleA().isEmpty() && bridge.activeTool()=="inspect";
};
const bool groundOK = jumperTo("H:4:34","GND");
const bool outputOK = jumperTo("H:4:26","D13");
const auto high = board.pinSpec(13);
const double expectedAmps = 5./(1000.+25.);
const bool driven = blinking && coupled && resistor && groundOK && outputOK && bridge.output().ok
    && bridge.state().wires.size()==2 && high.digitalHigh && !high.overcurrentFault
    && std::abs(high.measuredVoltage-1000.*expectedAmps)<.001
    && std::abs(high.measuredCurrentA-expectedAmps)<1.e-6;
addCheck("uno_d13_3d_wiring_loaded",driven,
         QString("MNA=%1 R=%2 GND=%3 D13=%4 Vload=%5 V Ipin=%6 mA")
            .arg(coupled).arg(resistor).arg(groundOK).arg(outputOK)
            .arg(high.measuredVoltage).arg(high.measuredCurrentA*1000.),snap("uno-d13-high.png"));
bool stepped = true;
for (int i=0; i<5 && stepped; ++i) stepped=unoPart(.035,.00975,.2837,"UNO_STEP");
const auto low = board.pinSpec(13);
addCheck("uno_d13_3d_loaded_transition",driven && stepped && bridge.output().ok
         && bridge.state().wires.size()==2 && !low.digitalHigh
         && std::abs(low.measuredVoltage)<.001 && std::abs(low.measuredCurrentA)<1.e-6,
         QString("5 x 100 ms; Vload=%1 V Ipin=%2 mA").arg(low.measuredVoltage).arg(low.measuredCurrentA*1000.),
         snap("uno-d13-low.png"));
// A physical load on D13 must track subsequent steps in automatic mode
// without claiming that the virtual NTC has an external lead on A0.
const bool automatic = unoButton("unoCoupled") && !bridge.arduinoCoupled()
    && bridge.arduinoStateMap().value("couplingActive").toBool();
const bool tempAgain = bridge.arduinoSelectSketch("ntc_temp_alarm");
waitRenderedFrames(win,3);
const bool ntcLoaded = automatic && tempAgain && unoPart(.112,.0047,.329,"UNO_HEAT")
    && board.actuators().buzzerOn && std::abs(board.pinSpec(13).measuredCurrentA-expectedAmps)<1.e-6;
const bool released = unoPart(.098,.0047,.329,"UNO_COOL")
    && !board.actuators().buzzerOn && std::abs(board.pinSpec(13).measuredCurrentA)<1.e-6
    && board.analogRead(14)>0 && board.analogRead(14)<512;
addCheck("uno_virtual_a0_with_d13_load",driven && ntcLoaded && released,
         QString("auto=%1 hot loaded=%2 recovered=%3 ADC=%4").arg(automatic)
             .arg(ntcLoaded).arg(released).arg(board.analogRead(14)));
// Original P2 is a behavioral profile, not the H-bridge extension or AVR firmware.
// Re-use the real 1k/GND, and connect D10 in 3D. Only command inputs are synthetic.
{
    const bool wasRunning=win->property("arduinoAutoRun").toBool();
    win->setProperty("arduinoAutoRun",false);
    QString d13Lead;
    for (const auto& w : bridge.state().wires)
        if (w.a=="H:4:26" && w.b=="ARD:D13") d13Lead=QString::fromStdString(w.id);
    if (!d13Lead.isEmpty()) bridge.removeWire(d13Lead);

    setViewAndWait(win,"Arduino");
    const bool original = panelReady && chooseProfile("dl_p2_codigo_ino","P2 · Código original");
    const bool wired = original && resistor && groundOK && !d13Lead.isEmpty() && jumperTo("H:4:26","D10");
    const QString d10Lead = wired ? QString::fromStdString(bridge.state().wires.back().id) : QString{};
    const QRectF canvas(0,0,win->width(),win->height());
    const auto motorPoint=unoProject(.149,.024,.2784), driverPoint=unoProject(.149,.0234,.31255);
    const bool noHBridge=canvas.contains(motorPoint) && canvas.contains(driverPoint) &&
        debugPickAt(win,motorPoint)!="UNO_L298N" && debugPickAt(win,driverPoint)!="UNO_L298N";
    const auto seed = [&](int openValve, bool mx, bool omitD11=false) {
        std::map<std::string,double> inputs{
            {"D8",openValve==0?5.:0.}, {"D11",openValve==1?5.:0.},
            {"D12",openValve==2?5.:0.}, {"D13",openValve==3?5.:0.},
            {"D4",mx?5.:0.}, {"D7",0.}, {"D2",0.}, {"D0",0.},
            {"A0",0.}, {"A1",0.}, {"A2",0.}, {"A3",0.}
        };
        if (omitD11) inputs.erase("D11");
        // A recompute drops seeds on uncabled inputs. Each Qt step consumes a
        // fresh input frame; no fake load is injected at output D10.
        bridge.arduino().clearExternalPinDrives();
        bridge.arduino().applyExternalPinVoltages(inputs);
    };
    const auto loadedPin = [&](bool mx) {
        const auto p=board.pinSpec(10);
        const auto& out=bridge.output();
        const auto v=out.externalPinMeasuredV.find("ARD:D10");
        const auto i=out.externalPinMeasuredI.find("ARD:D10");
        const auto amps=mx?expectedAmps:0.;
        const auto volts=1000.*amps;
        const auto& wires=bridge.state().wires;
        return out.ok && out.dc.ok && wires.size()==2 && wires.back().id==d10Lead.toStdString() &&
            v!=out.externalPinMeasuredV.end() && i!=out.externalPinMeasuredI.end() &&
            std::abs(v->second-volts)<.001 && std::abs(i->second-amps)<1.e-6 &&
            std::abs(p.measuredVoltage-v->second)<1.e-9 && std::abs(p.measuredCurrentA-i->second)<1.e-9 &&
            p.mode==lab::mcu::PinMode::Output && p.digitalHigh==mx && p.theveninV==(mx?5.:0.) &&
            p.theveninR==25. && !p.overcurrentFault && board.actuators().l298nPwm==0.;
    };
    const auto d10Hint = [&]() -> QString {
        const auto p=projectHole(win,bridge,"ARD:D10");
        if (!canvas.contains(p) || debugPickAt(win,p)!="UNO_PIN_D10") return {};
        quint64 timestamp=static_cast<quint64>(QDateTime::currentMSecsSinceEpoch());
        // MouseArea onPositionChanged supplies the pin hint. A press only
        // refreshes servo/motor tips. Use window-local events, not OS input.
        for (const auto& q : {p+QPointF(0.,-5.),p}) {
            QMouseEvent move(QEvent::MouseMove,q,q,win->mapToGlobal(q),
                             Qt::NoButton,Qt::NoButton,Qt::NoModifier,testDevice());
            move.setTimestamp(timestamp++);
            QCoreApplication::sendEvent(win,&move);
        }
        waitRenderedFrames(win,2);
        return win->property("hoverText").toString();
    };

    if (wired) bridge.arduinoStep(.9); // Sit at 0.95 s before the first hub click.
    int hubs=0, horns=0, electrical=0;
    for (int activeValve=0; activeValve<4 && wired; ++activeValve) {
        const bool mx=(activeValve%2)!=0;
        const auto before=board.simTimeSec();
        seed(activeValve,mx);
        if (unoPart(hubX(activeValve),.0264,hubZ(activeValve),hubId(activeValve)) &&
            std::abs(board.simTimeSec()-before-.1)<1.e-8) ++hubs;
        const auto& state=board.actuators();
        if (loadedPin(mx) && state.servoAnglesByPin.size()==4 && !state.servoAnglesByPin.contains(10) &&
            state.i2cActive && state.lcdI2cAddr==0x27 &&
            (state.lcdLine0.find("MEZCLANDO")!=std::string::npos)==mx) ++electrical;
        for (int k=0; k<4; ++k) {
            const bool raised=k==activeValve;
            const auto angle=state.servoAnglesByPin.find(p2Pins[k]);
            const auto pin=board.pinSpec(p2Pins[k]);
            const auto point=hornPoint(k,raised);
            if (angle!=state.servoAnglesByPin.end() && angle->second==(raised?180.:1.) &&
                std::abs(pin.pwmDuty*20000.-(raised?2500.:511.))<1.e-6 &&
                canvas.contains(point) && debugPickAt(win,point)==hubId(k)) ++horns;
        }
    }

    const auto high=board.pinSpec(10);
    const auto highHint=wired?d10Hint():QString{};
    const bool hintHigh=highHint.startsWith("Arduino · D10") && highHint.contains("MNA 4.878 V, 4.878 mA");
    const auto highCapture=snap("uno-p2-curso-d10-high.png");
    if (wired) seed(3,true,true);
    const bool missing=wired && unoButton("unoSketchStep") && loadedPin(false) &&
        board.actuators().lcdLine0.starts_with("P2 SIN DATOS") &&
        board.actuators().lcdLine1.starts_with("Entrada D11") && board.actuators().servoAnglesByPin.empty();

    if (wired) seed(0,false);
    const bool recovered=wired && unoButton("unoSketchStep") && loadedPin(false) &&
        board.actuators().servoAnglesByPin.size()==4 &&
        board.actuators().lcdLine0.find("AGREGANDO")!=std::string::npos;
    const auto lowHint=wired?d10Hint():QString{};
    const bool hintLow=lowHint.startsWith("Arduino · D10") && lowHint.contains("MNA 0.000 V, 0.000 mA");
    const auto lowCapture=snap("uno-p2-curso-d10-low.png");
    if (wired) seed(0,true);
    const bool beforeUnplug=wired && unoButton("unoSketchStep") && loadedPin(true);
    if (!d10Lead.isEmpty()) bridge.removeWire(d10Lead);
    const auto open=board.pinSpec(10);
    const auto openHint=wired?d10Hint():QString{};
    const bool unplugged=beforeUnplug && bridge.state().wires.size()==1 && open.digitalHigh &&
        std::abs(open.measuredVoltage-5.)<.001 && std::abs(open.measuredCurrentA)<1.e-6 &&
        openHint.startsWith("Arduino · D10") && !openHint.contains("MNA") &&
        !openHint.contains("sin solución");

    addCheck("uno_p2_original_servo_horns",wired && noHBridge && hubs==4 && horns==16 &&
        board.avr().totalCycles==0 && board.avr().programBytes==0,
        QString("Original=%1 sin L298N=%2; %3/4 ejes, %4/16 brazos y pulsos; entradas sembradas, sin HEX")
            .arg(original).arg(noHBridge).arg(hubs).arg(horns),highCapture);
    addCheck("uno_p2_original_d10_mna",electrical==4 && recovered && hintHigh && hintLow,
        QString("%1/4 pasos D10; medido=%2 V/%3 mA; alto=%4; bajo=%5")
            .arg(electrical).arg(high.measuredVoltage).arg(high.measuredCurrentA*1000.)
            .arg(highHint).arg(lowHint),lowCapture);
    addCheck("uno_p2_original_missing_input_and_open_load",missing && recovered && unplugged,
        QString("D11 ausente desactiva órdenes=%1; recuperado=%2; carga retirada sin lectura MNA=%3")
            .arg(missing).arg(recovered).arg(unplugged));
    win->setProperty("arduinoAutoRun",wasRunning);
}
win->setProperty("arduinoPanelOpen",false);
bridge.setArduinoCoupled(false);
bridge.setPreset(0);
waitRenderedFrames(win,3);
