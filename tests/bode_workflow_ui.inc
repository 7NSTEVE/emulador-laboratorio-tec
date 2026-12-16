// Included in lab_3d --ui-test <dir> --bode-ui-test --preset 10 --size 1366x900.
// Input is scoped to the test window. Panel, solver, cursors and GDS are not
// mocked. Only the bench perturbation/negative API case use bridge calls.
const auto runBodeUi = [&]() {
    auto item = [&](const QString& name) -> QQuickItem* {
        QList<QQuickItem*> stack{win->contentItem()};
        while (!stack.isEmpty()) {
            auto* q = stack.takeLast();
            if (q->isVisible() && q->objectName() == name) return q;
            stack.append(q->childItems());
        }
        return nullptr;
    };
    auto label = [&](const QString& name) {
        const auto* q = item(name);
        return q ? q->property("text").toString() : QString{};
    };
    auto key = [&](int code) {
        QKeyEvent press(QEvent::KeyPress, code, Qt::NoModifier);
        QKeyEvent release(QEvent::KeyRelease, code, Qt::NoModifier);
        QCoreApplication::sendEvent(win, &press);
        QCoreApplication::sendEvent(win, &release);
        waitRenderedFrames(win, 2);
    };
    auto sweep = [&]() {
        const auto before = bridge.acBodeMap().value("sweepId").toULongLong();
        return clickItem("bodeRunMna") &&
               bridge.acBodeMap().value("sweepId").toULongLong() == before + 1;
    };
    const bool opened = bridge.state().presetId == 10 && clickItem("btnAnalysisPanel");
    auto* pane = item("bodePanel");
    addCheck("bode_open", opened && pane, "Open Análisis on preset 10 (TEC RC); real Qt input");
    if (!opened || !pane) return;

    // Compiled QML and native LabBridge, not the tst_bode.qml mock.
    // The new case uses only signals and QKeyEvents inside this window.
    const auto segment = [&](const QString& caption) -> QQuickItem* {
        QList<QQuickItem*> stack{win->contentItem()};
        while (!stack.isEmpty()) {
            auto* q = stack.takeLast();
            if (q->isVisible() && q->isEnabled() && q->metaObject()->indexOfSignal("clicked()") >= 0 &&
                q->property("text").toString() == caption) return q;
            stack.append(q->childItems());
        }
        return nullptr;
    };
    const auto activate = [&](QQuickItem* q) {
        if (!q || !q->isEnabled()) return false;
        const bool invoked = QMetaObject::invokeMethod(q, "clicked", Qt::DirectConnection);
        waitRenderedFrames(win, 2);
        return invoked;
    };
    const bool controlTab = activate(segment(QStringLiteral("Control")));
    auto* selector = item("controlPlant");
    const auto choose = [&](int index) {
        if (!selector || !selector->isVisible() || !selector->isEnabled() ||
            !selector->setProperty("currentIndex", index)) return false;
        const bool invoked = QMetaObject::invokeMethod(selector, "activated", Qt::DirectConnection, Q_ARG(int, index));
        waitRenderedFrames(win, 2);
        return invoked;
    };
    const auto beforeDraft = bridge.controlAnalysisMap();
    const bool customDraft = controlTab && selector && selector->property("count").toInt() == 5 && choose(4);
    auto* numField = item("controlCustomNumerator");
    auto* denField = item("controlCustomDenominator");
    const auto submit = [&]() {
        if (!denField || !denField->isVisible() || !denField->isEnabled()) return false;
        denField->forceActiveFocus(Qt::TabFocusReason);
        waitRenderedFrames(win, 1);
        if (!denField->property("activeFocus").toBool()) return false;
        key(Qt::Key_Return);
        return true;
    };
    addCheck("control_gs_editor", customDraft && numField && denField && item("controlCustomRun") &&
             label("controlAnalysisResult").contains("actualizar") && !item("controlCustomTf") &&
             bridge.controlAnalysisMap() == beforeDraft,
             "Real Qt selector: four curricular plants and a G(s) draft; no automatic demo");
    if (customDraft && numField && denField) {
        const bool submitted = numField->setProperty("text", QStringLiteral("3")) &&
                               denField->setProperty("text", QStringLiteral("2 7")) && submit();
        const auto step = bridge.controlAnalysisMap();
        const auto timeResponse = step.value("response").toMap();
        const auto stepTimes = timeResponse.value("t").toList();
        const auto stepValues = timeResponse.value("y").toList();
        bool stepOk = submitted && step.value("mode").toString() == "step" && step.value("ok").toBool() &&
                      timeResponse.value("ok").toBool() && stepTimes.size() == 321 && stepValues.size() == 321;
        double stepError = 0.0;
        for (int i = 0; stepOk && i < stepTimes.size(); ++i) {
            const double expectedT = double(i) / 32.0;
            bool timeNumber = false, valueNumber = false;
            const double actualT = stepTimes[i].toDouble(&timeNumber), value = stepValues[i].toDouble(&valueNumber);
            stepError = std::max(stepError, std::abs(value + (3.0/7.0)*std::expm1(-3.5*expectedT)));
            stepOk = timeNumber && valueNumber && std::isfinite(actualT) &&
                     std::abs(actualT - expectedT) < 1e-10 && std::isfinite(value);
        }
        const auto shownTf = label("controlCustomTf");
        addCheck("control_gs_step", stepOk && stepError < 5e-7 && !shownTf.isEmpty() &&
                 shownTf == step.value("tfString").toString(),
                 QString("3/(2s+7), Enter on real field; %1 points, max error %2").arg(stepTimes.size()).arg(stepError,0,'g',6),
                 snap("bode-control-custom-step.png"));

        const bool bodeActivated = activate(item("controlMode_bode"));
        const auto transfer = bridge.controlAnalysisMap();
        const auto controlBode = transfer.value("bode").toMap();
        const auto angular = controlBode.value("freqRadS").toList();
        const auto magnitude = controlBode.value("magDb").toList();
        const auto angle = controlBode.value("phaseDeg").toList();
        bool bodeOk = bodeActivated && transfer.value("mode").toString() == "bode" &&
                      transfer.value("ok").toBool() && transfer.value("tfString").toString() == shownTf &&
                      controlBode.value("ok").toBool() && angular.size() == 200 &&
                      magnitude.size() == angular.size() && angle.size() == angular.size();
        double magError = 0.0, angleError = 0.0;
        for (int i = 0; bodeOk && i < angular.size(); ++i) {
            const double w = angular[i].toDouble(), mag = magnitude[i].toDouble(), deg = angle[i].toDouble();
            const double expectedW = 0.05*std::pow(4000.0, double(i)/199.0);
            bodeOk = std::isfinite(w) && std::abs(w - expectedW) < 2e-7 && std::isfinite(mag) && std::isfinite(deg);
            magError = std::max(magError, std::abs(mag - 20.0*std::log10(3.0/std::hypot(7.0,2.0*w))));
            angleError = std::max(angleError, std::abs(deg + std::atan2(2.0*w,7.0)*180.0/std::acos(-1.0)));
        }
        addCheck("control_gs_bode", bodeOk && magError < 5e-7 && angleError < 5e-7 &&
                 label("controlAnalysisResult").startsWith("GM: "),
                 QString("%1 frequencies; max %2 dB and %3 deg error").arg(angular.size()).arg(magError,0,'g',6).arg(angleError,0,'g',6));

        const bool changed = denField->setProperty("text", QStringLiteral("2 err"));
        const bool pending = changed && !item("controlCustomTf") &&
                             label("controlAnalysisResult").contains("actualizar") &&
                             bridge.controlAnalysisMap() == transfer;
        const bool invalidSubmitted = submit();
        const auto invalid = bridge.controlAnalysisMap();
        const auto error = invalid.value("error").toString();
        addCheck("control_gs_invalid", pending && invalidSubmitted && invalid.contains("ok") &&
                 !invalid.value("ok").toBool() && error.contains("denominador") &&
                 label("controlAnalysisResult") == error && !item("controlCustomTf") &&
                 !invalid.contains("bode") && !invalid.contains("response") && !invalid.contains("tfString"),
                 error);
        const bool motor = choose(1);
        const auto preset = bridge.controlAnalysisMap();
        addCheck("control_gs_restore_plant", motor && preset.value("ok").toBool() &&
                 preset.value("title").toString().contains("Motor DC") && !item("controlCustomRun"),
                 preset.value("title").toString());
        // Changing the plant while PID is active used to run the motor's
        // native gains while retaining the mass model labels and range caps.
        const auto displayedPid = [&](double kp, double ki, double kd) {
            const auto actual = bridge.controlAnalysisMap().value("effectivePid").toMap();
            const auto matchesGain = [&](const char* field, const char* name, double expected) {
                const auto* q = item(name);
                return q && actual.contains(field) &&
                       std::abs(actual.value(field).toDouble() - expected) < 1e-7 &&
                       std::abs(q->property("value").toDouble() - expected) < 1e-7 &&
                       q->property("to").toDouble() >= expected;
            };
            return !label("controlPidEffective").isEmpty() &&
                   matchesGain("kp","controlPidKp",kp) && matchesGain("ki","controlPidKi",ki)
                   && matchesGain("kd","controlPidKd",kd);
        };
        const bool initialMotor = activate(item("controlMode_pid")) && displayedPid(100.,200.,10.);
        const bool trms = choose(2) && displayedPid(1.8,1.2,2.);
        const bool againMotor = choose(1) && displayedPid(100.,200.,10.) &&
                               bridge.controlAnalysisMap().value("plantId").toString() == "dc_motor";
        addCheck("control_pid_gains", initialMotor && trms && againMotor,
                 label("controlPidEffective"), snap("bode-control-pid-motor.png"));
        (void)choose(0);
        (void)activate(item("controlMode_step"));
    }
    const bool originalTab = activate(segment(QStringLiteral("Bode / AC")));
    addCheck("control_gs_restore_tab", originalTab && item("bodePanel"), "Restore Bode / AC after isolated Control case");
    if (!originalTab) return;

    auto matches = [&](const QString& target, const std::string& endpoint) {
        const auto m = bridge.acBodeMap();
        return m.value("ok").toBool() && m.value("target").toString() == target &&
               m.value("outputEndpoint").toString() == QString::fromStdString(endpoint) &&
               m.value("benchRevision").toString() == bridge.schematicBenchRevision() &&
               m.value("backend").toString() == "mna_ac" && m.value("pointCount").toInt() >= 100;
    };
    const bool automatic = sweep() && matches("AUTO", bridge.state().scope.tip2);
    addCheck("bode_auto", automatic && pane->property("ready").toBool(), label("bodeStatus"));
    if (!automatic) return;
    const bool input = clickItem("bodeTargetCH1") && sweep() && matches("CH1", bridge.state().scope.tip1);
    const auto ch1 = bridge.acBodeMap().value("magDb").toList();
    addCheck("bode_ch1", input && !ch1.isEmpty(), label("bodeStatus"));
    const bool output = clickItem("bodeTargetCH2") && sweep() && matches("CH2", bridge.state().scope.tip2);
    const auto trace = bridge.acBodeMap();
    const auto ch2 = trace.value("magDb").toList();
    const auto freq = trace.value("freqHz").toList();
    const double cutoff = trace.value("cutoffMinus3DbHz").toDouble();
    const bool filtered = output && !ch1.isEmpty() && ch2.size() == ch1.size() && freq.size() == ch2.size() &&
                          ch1.last().toDouble() - ch2.last().toDouble() > 25. && cutoff > 13000. && cutoff < 17000.;
    addCheck("bode_ch2_rc", filtered, QString("RC CH2 cutoff %1 Hz, distinct from CH1").arg(cutoff));
    auto* plot = item("bodePlot");
    if (!filtered || !plot) {
        addCheck("bode_plot", false, "No usable RC trace", snap("bode-error.png"));
        return;
    }
    // Snap to the logarithmic X of an independent, known position in the
    // actual returned frequency vector. A and B must stay pinned separately.
    auto point = [&](int index) {
        const double x = std::log(freq[index].toDouble() / freq.front().toDouble()) /
                         std::log(freq.last().toDouble() / freq.front().toDouble());
        const double px = plot->property("padX").toDouble() + x * plot->property("span").toDouble();
        sendQtMouseClick(win, plot->mapToScene(QPointF(px, plot->height() * .35)));
    };
    const auto cursorA = [&]() { return pane->property("cursorA").toInt(); };
    const auto cursorB = [&]() { return pane->property("cursorB").toInt(); };
    point(40);
    const bool aPinned = cursorA() == 40 && label("bodeReadA").contains("kHz");
    const bool activateB = clickItem("bodeCursorB");
    point(80);
    const auto delta = label("bodeDelta");
    const auto expected = QString::number(ch2[80].toDouble() - ch2[40].toDouble(), 'f', 3).replace('.', ',');
    addCheck("bode_markers", aPinned && activateB && cursorA() == 40 && cursorB() == 80 &&
             delta.contains("kHz") && delta.contains(expected + " dB") && delta.contains(QStringLiteral("°")),
             delta, snap("01-bode-cursors.png"));
    addCheck("bode_visual_axes",plot->height()>242 && plot->width()>300 &&
             plot->property("subdivisionsPerDecade").toInt()==3 && label("bodeStatus").startsWith("H(f): ") &&
             label("bodeStatus").contains("101 muestras") && aPinned && cursorB()==80,
             QString("Expanded Bode chart %1×%2 DIP; logarithmic subdivisions; series and cursor provenance intact")
             .arg(plot->width()).arg(plot->height()));
    const auto phase = trace.value("phaseDeg").toList();
    const bool oracle = phase.size() == freq.size() && std::abs(freq[40].toDouble()-1e3) < .01 &&
                        std::abs(freq[80].toDouble()-1e5) < .01 &&
                        std::abs(ch2[40].toDouble()+.02861694) < .005 &&
                        std::abs(ch2[80].toDouble()+16.54106490) < .005 &&
                        std::abs(phase[40].toDouble()+3.78866418) < .02 &&
                        std::abs(phase[80].toDouble()+80.78915071) < .02;
    addCheck("bode_oracle", oracle, "Loaded RC analytic H(1 kHz), H(100 kHz): 0.005 dB, 0.02 degrees");
    key(Qt::Key_Left);
    addCheck("bode_key", cursorA() == 40 && cursorB() == 79 && label("bodeDelta") != delta,
             "Left arrow moves B by one actual sample only");
    const bool zoom = clickItem("bodeZoom") && pane->property("zoomed").toBool() &&
                      pane->property("low").toInt() == 40 && pane->property("high").toInt() == 79;
    addCheck("bode_zoom", zoom && clickItem("bodeFull") && !pane->property("zoomed").toBool(),
             "A-B zoom and full range");
    const auto revision = bridge.schematicBenchRevision();
    const bool overlay = clickItem("bodeOverlay") && bridge.scopeBodeOverlay();
    addCheck("bode_gds", overlay, "GDS overlay selected on current revision", snap("02-bode-gds.png"));
    const bool pinned = clickItem("bodePin") && label("bodePinnedLegend").contains("MNA") &&
                        label("bodePinnedLegend").contains("rev. " + revision) &&
                        !pane->property("comparing").toBool() && bridge.scopeBodeOverlay() &&
                        bridge.acBodeMap() == trace;
    addCheck("bode_pin", pinned, label("bodePinnedLegend"));

    // Perturb only the in-memory test bench. No saved project or physical scope.
    const bool changed = bridge.upsertComponent("Rm","R","H:4:18","H:4:26",2200.);
    waitRenderedFrames(win, 2);
    auto* toggle = item("bodeOverlay");
    addCheck("bode_expired", changed && revision != bridge.schematicBenchRevision() &&
             !bridge.scopeBodeOverlay() && !item("bodePlot") && !item("bodeReadA") &&
             toggle && !toggle->isEnabled() && label("bodeStatus").contains("El circuito") &&
             !pane->property("comparing").toBool() && pane->property("comparison").toString().isEmpty(),
             label("bodeStatus"), snap("03-bode-revision.png"));
    const bool updated = sweep() && matches("CH2", bridge.state().scope.tip2);
    const double cutoff2 = bridge.acBodeMap().value("cutoffMinus3DbHz").toDouble();
    addCheck("bode_rerun", updated && item("bodePlot") && cutoff2 > 6000. && cutoff2 < 8500. &&
             cutoff2 < .55 * cutoff, QString("Rm 1k -> 2.2k: fc %1 -> %2 Hz").arg(cutoff).arg(cutoff2),
             snap("04-bode-rerun.png"));
    if (updated) point(40);
    const auto changedReading = label("bodePinnedDelta");
    addCheck("bode_compare_passive", updated && pane->property("comparing").toBool() && cursorA() == 40 &&
             label("bodePinnedChanges").contains("Rm nominal: 1 kΩ → 2,2 kΩ") &&
             changedReading.contains("-0,078 dB") && changedReading.contains("-4,277°") &&
             !bridge.scopeBodeOverlay(), label("bodePinnedChanges") + " | " + changedReading,
             snap("04d-bode-resistor.png"));

    // The real ngspice path, when present, must produce samples in the same
    // physical units and at the same excitation/node as the preceding MNA run.
    if (bridge.ngspiceAvailable()) {
        const auto a = bridge.acBodeMap();
        const bool launched = clickItem("bodeRunNgspice");
        const auto b = bridge.acBodeMap();
        const auto fa = a.value("freqHz").toList(), fb = b.value("freqHz").toList();
        const auto ma = a.value("magDb").toList(), mb = b.value("magDb").toList();
        const auto pa = a.value("phaseDeg").toList(), pb = b.value("phaseDeg").toList();
        bool same = launched && b.value("ok").toBool() && b.value("backend").toString() == "ngspice" &&
                    b.value("requestedBackend") == b.value("backend") &&
                    b.value("fallbackReason").toString().isEmpty() &&
                    b.value("sourceId") == a.value("sourceId") && b.value("outputEndpoint") == a.value("outputEndpoint") &&
                    b.value("benchRevision") == a.value("benchRevision") && label("bodeStatus").contains("ngspice") &&
                    fa.size() == 101 && fb.size() == fa.size() && ma.size() == fa.size() && mb.size() == fa.size() &&
                    pa.size() == fa.size() && pb.size() == fa.size();
        double worstGain = 0., worstPhase = 0.;
        for (qsizetype i = 0; same && i < fa.size(); ++i) {
            const double eDb = std::abs(ma[i].toDouble()-mb[i].toDouble());
            const double eDeg = std::abs(pa[i].toDouble()-pb[i].toDouble());
            same = std::isfinite(eDb) && std::isfinite(eDeg) &&
                   std::abs(fa[i].toDouble()-fb[i].toDouble()) < 1e-7*fa[i].toDouble();
            worstGain = std::max(worstGain,eDb);
            worstPhase = std::max(worstPhase,eDeg);
        }
        addCheck("bode_ngspice", same && worstGain < .005 && worstPhase < .02 &&
                 pane->property("comparing").toBool() && label("bodePinnedLegend").contains("MNA"),
                 QString("%1; %2 points, max |MNA-ngspice| %3 dB, %4 deg")
                     .arg(label("bodeStatus")).arg(fb.size()).arg(worstGain).arg(worstPhase),
                 snap("04b-bode-ngspice.png"));
    } else {
        auto* ng = item("bodeRunNgspice");
        addCheck("bode_ngspice_unavailable", ng && !ng->isEnabled(), "No solver DLL; ngspice button disabled");
    }
    // N12: physically different circuits at the same GEN, CH2 and return.
    // Independent oracle: H = 1 / [(1 + 50 Yp)(1 + Zs YL) + 50 YL],
    // Yp = 1/1 MΩ + jω46 pF; high pass Zs = 2 Ω + 1/(jω10 nF),
    // YL = Yp + 1/1 kΩ. Low-pass anchor was checked in bode_oracle.
    const bool rewiredRc = bridge.upsertComponent("Rm","R","H:3:26","H:3:34",1000.) &&
                           bridge.upsertComponent("C1","C","H:1:18","H:1:26",1.e-8,0.,2.);
    waitRenderedFrames(win,2);
    const bool highPass = rewiredRc && sweep() && matches("CH2",bridge.state().scope.tip2);
    const auto hp = bridge.acBodeMap();
    const auto hpGain = hp.value("magDb").toList(), hpPhase = hp.value("phaseDeg").toList();
    if (highPass) point(40);
    const auto hpLow = label("bodePinnedDelta");
    const bool hpA = cursorA() == 40 && hpLow.contains("-24,036 dB") && hpLow.contains("+89,993°");
    if (highPass && clickItem("bodeCursorB")) point(80);
    const auto hpHigh = label("bodePinnedDelta");
    addCheck("bode_compare_filters", highPass && hpA && cursorB()==80 && pane->property("comparing").toBool() &&
             hpGain.size()==101 && hpPhase.size()==101 && std::abs(hpGain[40].toDouble()+24.06457340)<.005 &&
             std::abs(hpPhase[40].toDouble()-86.20458819)<.02 && std::abs(hpGain[80].toDouble()+.57497259)<.005 &&
             std::abs(hpPhase[80].toDouble()-8.41539740)<.02 && hpHigh.contains("+15,966 dB") &&
             hpHigh.contains("+89,205°") && !bridge.scopeBodeOverlay(), hpLow+" | "+hpHigh,
             snap("04e-bode-filtros.png"));
    const bool otherNode = clickItem("bodeTargetCH1") && sweep() && matches("CH1",bridge.state().scope.tip1);
    const auto blocked = label("bodePinnedDelta");
    const auto beforeClear = bridge.acBodeMap();
    const bool incompatible = !pane->property("comparing").toBool() &&
                              pane->property("comparison").toString().isEmpty() && blocked.contains("Sin comparación");
    const bool clearedPin = clickItem("bodePin");
    addCheck("bode_compare_guard", otherNode && incompatible && clearedPin &&
             !item("bodePinnedLegend") && !item("bodePinnedDelta") &&
             bridge.acBodeMap()==beforeClear && item("bodePlot"), blocked);
    const bool restoredRc = bridge.upsertComponent("Rm","R","H:4:18","H:4:26",2200.) &&
                            bridge.upsertComponent("C1","C","H:2:26","H:2:34",1.e-8,0.,2.);
    waitRenderedFrames(win,2);
    addCheck("bode_compare_restore", restoredRc && clickItem("bodeTargetCH2") && sweep() &&
             matches("CH2",bridge.state().scope.tip2) &&
             std::abs(bridge.acBodeMap().value("cutoffMinus3DbHz").toDouble()-cutoff2)<.01,
             "Restored RC on temporary bench; reference removed, same cutoff");
    bridge.setDmmProbes(false);
    waitRenderedFrames(win, 2);
    const auto refused = [&](const QString& target, const QString& why) {
        if (!clickItem("bodeTarget" + target) || !sweep()) return false;
        const auto result = bridge.acBodeMap();
        return !result.value("ok").toBool() && result.value("target").toString() == target &&
               result.value("pointCount").toInt() == 0 && result.value("backend").toString().isEmpty() &&
               !item("bodePlot") && !item("bodeReadA") && !bridge.scopeBodeOverlay() &&
               label("bodeStatus").contains(why);
    };
    // Use the same native SCPI command a user would send. Only the Bode
    // selection and sweep are operated with Qt events here.
    const auto setClamp = bridge.executeNativeScpi(":CHAN2:PROB:TYP CURRENT");
    const bool explicitClamp = setClamp.value("ok").toBool() && bridge.state().scope.ch2CurrentProbe &&
                               refused("CH2","pinza");
    const auto clampStatus = label("bodeStatus");
    const bool autoClamp = clickItem("bodeTargetAUTO") && sweep() && matches("AUTO",bridge.state().scope.tip1)
                        && label("bodeStatus").contains("CH1");
    addCheck("bode_clamp", explicitClamp && autoClamp, clampStatus + " | " + label("bodeStatus"),
             snap("04c-bode-auto-clamp.png"));
    bridge.executeNativeScpi(":CHAN2:PROB:TYP VOLTAGE");
    bridge.toggleScopeFlag("ch2");
    const bool autoOff = sweep() && matches("AUTO",bridge.state().scope.tip1);
    const bool explicitOff = refused("CH2","apagado");
    bridge.toggleScopeFlag("ch1");
    const bool bothOff = refused("AUTO","apagado");
    addCheck("bode_hidden", autoOff && explicitOff && bothOff, label("bodeStatus"));
    bridge.toggleScopeFlag("ch1");
    bridge.setProbe("off");
    const bool inactive = refused("CH1","desactivada") && refused("AUTO","desactivada");
    const auto probeStatus = label("bodeStatus");
    bridge.setProbe("1x");
    bridge.cycleScopeCoupling();
    bridge.cycleScopeCoupling();
    const bool grounded = refused("CH1","GND") && refused("AUTO","GND");
    addCheck("bode_probe", inactive && grounded, probeStatus + " | " + label("bodeStatus"));
    const bool attempted = clickItem("bodeTargetGDM") && sweep();
    addCheck("bode_gdm_disconnected", attempted && !bridge.acBodeMap().value("ok").toBool() &&
             !item("bodePlot") && label("bodeStatus").contains("desconectada"), label("bodeStatus"));
    bridge.setPreset(0);
    waitRenderedFrames(win, 2);
    const bool gdm = sweep() && matches("GDM", bridge.state().dmm.probeR);
    addCheck("bode_gdm", gdm && bridge.acBodeMap().value("sourceId").toString() == "PSU_CH1_V",
             label("bodeStatus"), snap("05-bode-divider.png"));
    const auto rejected = bridge.runBenchAcSweepAt(10., 1e6, 20, false, "INVALID");
    waitRenderedFrames(win, 2);
    addCheck("bode_invalid_api", !rejected.value("ok").toBool() && rejected.value("pointCount").toInt() == 0 &&
             rejected.value("backend").toString().isEmpty() && !item("bodePlot") && !bridge.scopeBodeOverlay(),
             rejected.value("error").toString());

    // RF.Spice-style marker. This ideal line is independent of the bench.
    // The first trace is distance at fixed f; the second is S11 versus f.
    const bool entered = clickItem("analysisSignalsTab") && clickItem("signalMode_smith");
    const bool line = entered && clickItem("smithEnd") &&
                      label("smithMarker").contains("250,00 mm") &&
                      label("smithMarker").contains("19,99") && label("smithMarker").contains("9,95");
    addCheck("smith_line", line, label("smithMarker"), snap("06-smith-distance.png"));
    const bool started = clickItem("signalMode_smith_sweep");
    const auto rf = bridge.signalsEmMap();
    auto* chart = item("signalPlot");
    const auto hz = rf.value("sweepHz").toList();
    const auto re = rf.value("smithArcRe").toList();
    const auto im = rf.value("smithArcIm").toList();
    const bool good = started && chart && rf.value("ok").toBool() && hz.size() == 101 &&
                      re.size() == hz.size() && im.size() == hz.size() &&
                      std::abs(hz[50].toDouble() - 300e6) < 0.01 &&
                      std::abs(re[50].toDouble() + 0.4004340295) < 1e-7 &&
                      std::abs(im[50].toDouble() + 0.1991295759) < 1e-7;
    addCheck("smith_sweep", good, "S11(300 MHz) for 250 mm, Z0=50, ZL=100+j50, v=c");
    if (!good) return;
    const double radius = chart->property("smithRadius").toDouble();
    sendQtMouseClick(win, chart->mapToScene(QPointF(chart->width() * .5 - .4004340295 * radius,
                                                    chart->height() * .5 + .1991295759 * radius)));
    const auto marker = label("smithMarker");
    addCheck("smith_cursor", marker.contains("300 MHz") && marker.contains("19,99") &&
             marker.contains("9,95") && marker.contains("-153,56"), marker, snap("07-smith-s11.png"));
    addCheck("smith_visual_readout",chart->height()>=190 && radius*2.>=chart->height()*.89 &&
             marker.startsWith("Frecuencia: ") && marker.contains("51/101") && marker.contains("S11"),
             QString("Smith circle %1 DIP in %2 DIP pane | %3").arg(2.*radius).arg(chart->height()).arg(marker));
    key(Qt::Key_Left);
    addCheck("smith_key", label("smithMarker").contains("294,6 MHz"), label("smithMarker"));
    key(Qt::Key_Right);
    const bool response = clickItem("smithResponse") && item("smithResponse")
                        && item("smithResponse")->property("active").toBool();
    const double spanRf = chart->property("responseSpan").toDouble();
    sendQtMouseClick(win, chart->mapToScene(QPointF(50 + spanRf*.25, 60.)));
    const auto quarter = label("smithMarker");
    addCheck("smith_response", response && quarter.contains("165 MHz") && quarter.contains("0,4472")
             && quarter.contains("-72,50"), quarter, snap("08-smith-response.png"));
    const bool impedance = clickItem("smithImpedance") && item("smithImpedance")
                        && item("smithImpedance")->property("active").toBool()
                        && label("smithMarker") == quarter;
    sendQtMouseClick(win, chart->mapToScene(QPointF(50 + spanRf*.75, 160.)));
    const auto inductive = label("smithMarker");
    addCheck("smith_z11", impedance && quarter.contains("42,96") && quarter.contains("− j45,81")
             && inductive.contains("435 MHz") && inductive.contains("23,28 + j21,22"),
             quarter + " | " + inductive, snap("08b-smith-z11.png"));
    sendQtMouseClick(win, chart->mapToScene(QPointF(50 + spanRf*.5, 60.)));
    const bool table = clickItem("smithComplex") && clickItem("smithTable");
    waitRenderedFrames(win, 3);
    const auto rect = label("smithRow50");
    const bool polar = clickItem("smithForm1");
    const auto polarReading = label("smithRow50");
    const bool logarithmic = clickItem("smithForm2");
    const auto logReading = label("smithRow50");
    const bool at300 = rect.contains("300 MHz") && rect.contains("-0,40043") && rect.contains("-0,19913")
                      && polarReading.contains("0,44721") && polarReading.contains("-153,56")
                      && logReading.contains("-6,990 dB") && logReading.contains("-153,56");
    addCheck("smith_formats", table && polar && logarithmic && at300,
             rect + " | " + polarReading + " | " + logReading, snap("09-smith-table.png"));
    const bool asOhms = clickItem("smithForm3");
    const auto zin = label("smithRow50");
    addCheck("smith_z11_table", asOhms && zin.contains("300 MHz") &&
             zin.contains("19,991 Ω") && zin.contains("-9,952 Ω"), zin, snap("09b-z11-table.png"));
    const auto matched = bridge.runEmSmithSweep(50.,50.,0.,.25,30e6,570e6,101);
    const auto gr = matched.value("smithArcRe").toList();
    const auto gi = matched.value("smithArcIm").toList();
    addCheck("smith_matched", matched.value("ok").toBool() && gr.size() == 101 && gi.size() == 101 &&
             std::abs(gr[50].toDouble()) < 1e-14 && std::abs(gi[50].toDouble()) < 1e-14,
             "ZL=Z0: zero reflected amplitude, no angle inferred");
    const auto bad = bridge.runEmSmithSweep(50.,100.,50.,.25,30e6,570e6,2);
    addCheck("smith_sparse", !bad.value("ok").toBool() && !bad.contains("smithArcRe"),
             bad.value("error").toString());

    // Native MNA plus the same inspector used in the manual reference
    // workflow. Configure an isolated bench by the public preset and source
    // commands, then select the actual SVG symbol by a Qt window click.
    bridge.setPreset(5);
    const auto panelOpened=clickItem("btnSchematicPanel");
    QElapsedTimer ready;
    ready.start();
    while (panelOpened && !item("schSymbol_R2") && ready.elapsed()<1600)
        waitRenderedFrames(win,1);
    const auto selected=panelOpened && clickItem("schSymbol_R2") && bridge.selectedCompId()=="R2";
    const auto probe=[&]{ return bridge.schematicSelection().value("dcProbe").toMap(); };
    const auto present=[&](bool atZero,double v,double ohms=50.) {
        const auto p=probe();
        const auto origin=atZero ? QStringLiteral("Calculado: solución estática a t = 0")
                                 : QStringLiteral("Calculado: punto de operación CC");
        return bridge.output().solverCheck.active=="mna" && p.value("available").toBool() &&
               p.contains("vAB") && p.contains("iAB") && p.contains("pAbsorbed") &&
               p.contains("staticAtZero") && p.value("staticAtZero").toBool()==atZero &&
               p.value("origin").toString()==origin && label("schDcOrigin")==origin &&
               (atZero ? label("schDcContext").contains("promedio") : !item("schDcContext")) &&
               std::abs(p.value("vAB").toDouble()-v)<2e-8 &&
               std::abs(p.value("iAB").toDouble()-v/ohms)<5e-10 &&
               std::abs(p.value("pAbsorbed").toDouble()-v*v/ohms)<5e-10;
    };
    // CH2 2 Vpp HighZ, phase 90°; 50-ohm generator, 50-ohm DUT,
    // 1 MOhm probe in parallel, C open for DC; analytic t=0, not an RMS.
    const double vHalf=1./(1.+50.*(1./50.+1.e-6));
    const auto standing=selected && present(true,vHalf);
    addCheck("dc_static_t0",standing,label("schDcOrigin")+" | "+label("schDcContext")+" | "+label("schDcVoltage"),
             snap("10-inspector-estatico-t0.png"));
    if (!standing) return;
    // Both generators remain ON, but just leaving their common shields
    // connected must not turn this resistor's unpowered DC result into AC.
    bridge.removeWire("W1");
    bridge.removeWire("W3");
    waitRenderedFrames(win,3);
    addCheck("dc_static_shield_only",bridge.state().gen.on && bridge.state().gen2.on &&
             bridge.state().wires.size()==2 && present(false,0.),label("schDcOrigin")+" | "+label("schDcVoltage"));
    const bool wired=bridge.upsertWire("W3","GEN2_OUT","H:10:27",3);
    waitRenderedFrames(win,3);
    addCheck("dc_static_ch2_wired",wired && present(true,vHalf),"CH2 signal lead alone restores t=0 classification");
    bridge.selectHanChannel(2);
    const bool off=bridge.setGenFullParams(false,"sine",500.,2.,0.,90.,.5,false);
    waitRenderedFrames(win,3);
    addCheck("dc_static_output_off",off && !bridge.state().gen2.on && present(false,0.),
             "CH2 remains physically wired but OUT2 OFF; no stale voltage or static label");
    const bool constant=bridge.setGenFullParams(true,"dc",500.,2.,2.,90.,.5,false);
    waitRenderedFrames(win,3);
    addCheck("dc_static_constant",constant && bridge.state().gen2.wave=="dc" && present(false,2.*vHalf),
             label("schDcOrigin")+" | "+label("schDcVoltage"),snap("11-inspector-cc-offset.png"));

    // The ripple parameter is not a front-panel control. Load a temporary
    // fixture through the real format, then inspect its SVG with Qt input.
    auto gpe=lab::makePresetBench(12);
    gpe.psu.on=true; gpe.psu.ch1On=true; gpe.psu.ch2On=true;
    gpe.psu.mode=0; gpe.psu.ch2Voltage=5.; gpe.psu.rippleVrms=.1;
    lab::BenchComp res;
    res.id="R2"; res.kind="R"; res.a="H:4:18"; res.b="H:4:26"; res.tolPct=0.;
    gpe.comps.push_back(res);
    gpe.wires={{"RP","PSU_CH2_POS","H:0:18",0},{"RN","PSU_CH2_NEG","H:0:26",1}};
    const auto loadGpe=[&](const char* name) {
        const auto path=QDir(uiTestDir).filePath(QString::fromLatin1(name));
        const auto json=QByteArray::fromStdString(lab::benchStateToJson(gpe));
        QSaveFile file(path);
        if (!file.open(QIODevice::WriteOnly) || file.write(json)!=json.size() || !file.commit())
            return false;
        if (!bridge.loadJson(path)) return false;
        waitRenderedFrames(win,4);
        if (!item("schSymbol_R2") && !clickItem("btnSchematicPanel")) return false;
        ready.restart();
        while (!item("schSymbol_R2") && ready.elapsed()<1600) waitRenderedFrames(win,1);
        return clickItem("schSymbol_R2") && bridge.selectedCompId()=="R2";
    };
    const double gpeV=5.*1000./1000.05;
    const bool gpeStanding=loadGpe("gpe-ch2-ripple.json") && bridge.state().psu.mode==0 &&
        bridge.state().psu.ch1On && bridge.state().psu.ch2On && bridge.state().psu.rippleVrms==.1 &&
        present(true,gpeV,1000.);
    addCheck("dc_static_gpe_ch2",gpeStanding,label("schDcOrigin")+" | "+label("schDcVoltage"),
             snap("12-inspector-ripple-gpe-ch2.png"));
    if (!gpeStanding) return;
    bridge.removeWire("RP");
    waitRenderedFrames(win,3);
    addCheck("dc_static_gpe_return_only",bridge.state().psu.ch2On && bridge.state().wires.size()==1 &&
             bridge.state().wires.front().a=="PSU_CH2_NEG" && present(false,0.,1000.),
             "CH2 return remains, CH1 has no leads; zero is a valid CC solution");
    const bool rewired=bridge.upsertWire("RP","PSU_CH2_POS","H:0:18",0);
    bridge.setPsuChannelEnable(2,false);
    waitRenderedFrames(win,3);
    addCheck("dc_static_gpe_ch2_off",rewired && !bridge.state().psu.ch2On && bridge.state().wires.size()==2 &&
             present(false,0.,1000.),"Both CH2 leads wired, CH2 off, CH1 still on and unwired");
    gpe.psu.rippleVrms=0.;
    addCheck("dc_static_gpe_zero_ripple",loadGpe("gpe-ch2-no-ripple.json") &&
             bridge.state().psu.ch2On && present(false,gpeV,1000.),
             "CH2 wired and on: zero ripple retains CC at the same nominal operating point");

    gpe.psu.on=false;
    gpe.genPower=true; gpe.gen.on=true; gpe.gen2.on=false;
    gpe.gen.wave="sine"; gpe.gen.freq=1000.; gpe.gen.vpp=2.;
    gpe.gen.offset=0.; gpe.gen.load50=false; gpe.gen.phaseDeg=0.;
    gpe.wires={{"RFP","GEN_OUT","H:0:18",0},{"RFN","GEN_GND","H:0:26",1}};
    auto& sc=gpe.scope;
    sc.ch1On=true; sc.ch2On=false; sc.probe1="1x";
    sc.tip1="H:1:18"; sc.gnd1="H:1:26"; sc.vdiv1=1.; sc.sdiv=200e-6;
    sc.offset1Div=0.; sc.trigLevel=0.; sc.trigSource=1; sc.mathMode=0;
    const bool gdsLoaded=loadGpe("gds-rf-scale.json");
    if (item("schSymbol_R2")) clickItem("btnSchematicPanel");
    setViewAndWait(win,"GDS-1202B");
    const auto vertical=projectControl(win,"GDS_KNOB_CH1_VDIV");
    const auto horizontal=projectControl(win,"GDS_KNOB_SDIV");
    const auto physicalPick=[&] {
        return debugPickAt(win,vertical)=="GDS_KNOB_CH1_VDIV" &&
               debugPickAt(win,horizontal)=="GDS_KNOB_SDIV";
    };
    const double vppRef=2./std::hypot(1.+50.*(1./1000.+1.e-6),50.*2.*3.141592653589793*1000.*46e-12);
    const auto rawStats=[&] {
        const auto& bench=bridge.state();
        const auto& tr=bridge.output().tr;
        const lab::BoardNets nets(bench);
        const auto a=tr.traces.find(nets.node(bench.scope.tip1));
        const auto b=tr.traces.find(nets.node(bench.scope.gnd1));
        if (!tr.ok || a==tr.traces.end() || b==tr.traces.end() || a->second.size()!=b->second.size() ||
            a->second.size()<4 || !(tr.dt>0.)) return lab::TraceStats{};
        std::vector<double> differential;
        differential.reserve(a->second.size());
        for (size_t i=0;i<a->second.size();++i) {
            const double v=a->second[i]-b->second[i];
            if (!std::isfinite(v)) return lab::TraceStats{};
            differential.push_back(v);
        }
        return lab::analyzeTrace(differential,tr.dt);
    };
    const auto correctSignal=[&] {
        const auto& acq=bridge.output().ch1Acq;
        const auto raw=rawStats();
        return bridge.output().ch1Connected && !acq.aliased && !acq.clipped &&
               std::isfinite(acq.stats.vpp) && acq.stats.vpp>0. &&
               std::abs(raw.vpp-vppRef)<.005 && std::abs(raw.freq-1000.)<25.;
    };
    // Validate actual display pixels, not a second plot built from the
    // samples. Yellow CH1 core within the 10×8 display graticule only.
    const auto raster=[&](const char* png) {
        const auto pic=bridge.currentScopeImage().convertToFormat(QImage::Format_RGB32);
        std::pair<double,double> result{0.,0.};
        if (pic.width()!=1600 || pic.height()!=960) return result;
        if (!pic.save(QDir(uiTestDir).filePath(QString::fromLatin1(png)))) return result;
        const auto yellow=[](QRgb px) { return qRed(px)>220 && qGreen(px)>180 && qBlue(px)<110; };
        int top=774,bottom=62;
        std::vector<double> centers;
        bool armed=false;
        double crossing=-1., prevY=0.;
        int prevX=-100;
        for (int x=123;x<1563;++x) {
            std::vector<int> column;
            for (int y=67;y<770;++y) if (yellow(pic.pixel(x,y))) {
                top=std::min(top,y); bottom=std::max(bottom,y);
                column.push_back(y);
            }
            if (column.empty()) continue;
            const auto n=column.size();
            const double y=(column[(n-1)/2]+column[n/2])*.5;
            // Hysteresis around center y=418; accept only upper→lower
            // crossings once the trace has reached the opposite band.
            if (y<406.) { armed=true; crossing=-1.; }
            if (armed && x-prevX<=4 && prevY<418. && y>=418.)
                crossing=prevX+(418.-prevY)*(x-prevX)/(y-prevY);
            if (armed && y>430.) {
                if (crossing>=0.) centers.push_back(crossing);
                crossing=-1.; armed=false;
            }
            prevX=x; prevY=y;
        }
        std::vector<double> spacings;
        for (size_t i=1;i<centers.size();++i) spacings.push_back(centers[i]-centers[i-1]);
        std::sort(spacings.begin(),spacings.end());
        const auto count=spacings.size();
        const double median=count ? (spacings[(count-1)/2]+spacings[count/2])*.5 : 0.;
        return std::pair{(bottom-top)/(712./8.), median/146.6};
    };
    const bool picked=physicalPick(), signal=correctSignal();
    const bool initialScale=std::abs(bridge.vdiv1()-1.)<1e-8 && std::abs(bridge.sdiv()-200e-6)<1e-10;
    const bool initial=gdsLoaded && picked && signal && initialScale;
    const auto baseGds=raster("13-gds-trace-base.png");
    const auto rawBefore=rawStats();
    const auto adcBefore=bridge.ch1Vpp();
    if (initial) sendQtMouseWheel(win,vertical,-120);
    const auto zoomV=raster("14-gds-trace-vertical.png");
    const auto adcVertical=bridge.ch1Vpp();
    const bool verticalReceived=std::abs(bridge.vdiv1()-.5)<1e-8;
    // The trace uses noisy, rounded ADC samples: 8 div / 256 per LSB
    // in this Sample fixture. Use those exact extrema for raster height.
    const bool r15=initial && correctSignal() && verticalReceived &&
        std::abs(baseGds.first-adcBefore)<.12 && std::abs(zoomV.first-2.*adcVertical)<.12 &&
        std::abs(baseGds.second-5.)<.15 && std::abs(zoomV.second-5.)<.15;
    addCheck("ref_gds_vertical",r15,QString("loaded=%1 pick=%2 signal=%3 initialScale=%4 wheelSent=%5 received=%6; raw %7 Vpp/%8 Hz; ADC %9 -> %10 Vpp (31.25 -> 15.625 mV/LSB); raster height %11 -> %12 div; period %13 -> %14 div")
             .arg(gdsLoaded).arg(picked).arg(signal).arg(initialScale).arg(initial).arg(verticalReceived)
             .arg(rawBefore.vpp).arg(rawBefore.freq).arg(adcBefore).arg(adcVertical)
             .arg(baseGds.first).arg(zoomV.first).arg(baseGds.second).arg(zoomV.second),
             snap("14-gds-panel-vertical.png"));
    const bool timeWheelSent=initial && physicalPick();
    if (timeWheelSent) sendQtMouseWheel(win,horizontal,120);
    const auto zoomT=raster("15-gds-trace-timebase.png");
    const bool timeReceived=std::abs(bridge.sdiv()-500e-6)<1e-10;
    const auto rawAfter=rawStats();
    addCheck("ref_gds_timebase",r15 && timeWheelSent && timeReceived && correctSignal() &&
             std::abs(zoomT.second-2.)<.12 && std::abs(zoomT.first-2.*bridge.ch1Vpp())<.12,
             QString("wheelSent=%1 received=%2; %3 s/div, raw %4 Vpp/%5 Hz; period %6 -> %7 div; raster height %8 div / ADC %9 Vpp")
             .arg(timeWheelSent).arg(timeReceived).arg(bridge.sdiv()).arg(rawAfter.vpp).arg(rawAfter.freq)
             .arg(zoomV.second).arg(zoomT.second).arg(zoomT.first).arg(bridge.ch1Vpp()),
             snap("15-gds-panel-timebase.png"));

    // Check the interval query on the actual sampled virtual acquisition,
    // not on the static operating point or the analog pre-ADC trace.
    bridge.selectHanChannel(1);
    const bool biased=bridge.setGenFullParams(true,"sine",1000.,2.,1.,0.,.5,false);
    const auto& acq=bridge.output().ch1Acq;
    const double begin=.125*acq.dt, finish=begin+.25e-3;
    const auto measured=bridge.scopeInterval(1,begin,finish);
    double mean=0., square=0.;
    constexpr int integrationN=16384;
    const bool usable=acq.dt>0. && acq.samples.size()>2 &&
        finish/acq.dt < double(acq.samples.size()-1);
    if (usable) for (int i=0;i<integrationN;++i) {
        const double point=(begin+(finish-begin)*(i+.5)/integrationN)/acq.dt;
        const auto lo=static_cast<size_t>(point);
        const double v=std::lerp(acq.samples[lo],acq.samples[lo+1],point-double(lo));
        mean+=v/integrationN;
        square+=v*v/integrationN;
    }
    const bool valid=biased && usable && measured.value("ok").toBool() &&
        measured.value("unit").toString()=="V" && measured.value("sampleCount").toInt()>=3 &&
        measured.value("startS").toDouble()==begin && measured.value("endS").toDouble()==finish &&
        std::abs(measured.value("meanV").toDouble()-mean)<.0001 &&
        std::abs(measured.value("rmsV").toDouble()-std::sqrt(square))<.0001 &&
        std::abs(measured.value("acRmsV").toDouble()-std::sqrt(std::max(0.,square-mean*mean)))<.0001;
    addCheck("ref_interval_acquired",valid,
        QString("CH1 biased sine, fractional quarter period: mean=%1 V, RMS=%2 V, AC RMS=%3 V, %4 original samples")
            .arg(measured.value("meanV").toDouble()).arg(measured.value("rmsV").toDouble())
            .arg(measured.value("acRmsV").toDouble()).arg(measured.value("sampleCount").toInt()));
    const auto invalid=[&](const QVariantMap& m) {
        return !m.value("ok").toBool() && !m.value("error").toString().isEmpty() &&
            !m.contains("rmsV") && !m.contains("meanV") && !m.contains("acRmsV");
    };
    addCheck("ref_interval_invalid",valid && invalid(bridge.scopeInterval(1,0.,.5*acq.dt)) &&
             invalid(bridge.scopeInterval(1,-acq.dt,finish)) && invalid(bridge.scopeInterval(2,begin,finish)),
             "Reject insufficient samples, out-of-range bounds and disconnected CH2 without fake values");

    const auto visibleAtCenter=[&](QQuickItem* child) {
        if (!child || !child->isVisible() || !child->isEnabled() || child->width()<1 || child->height()<1)
            return false;
        const auto center=child->mapToScene({child->width()*.5,child->height()*.5});
        if (!QRectF(0,0,win->width(),win->height()).contains(center)) return false;
        for (auto* p=child->parentItem();p;p=p->parentItem())
            if (p->clip() && !p->contains(p->mapFromScene(center))) return false;
        return true;
    };
    const auto postedKey=[&](int code,const QString& txt={},Qt::KeyboardModifiers mods=Qt::NoModifier) {
        QKeyEvent press(QEvent::KeyPress,code,mods,txt);
        QKeyEvent release(QEvent::KeyRelease,code,mods,txt);
        QCoreApplication::sendEvent(win,&press);
        QCoreApplication::sendEvent(win,&release);
    };
    const auto editMs=[&](const char* name,const QString& goal) {
        if (!visibleAtCenter(item(name)) || !clickItem(name)) return false;
        postedKey(Qt::Key_A,{},Qt::ControlModifier);
        for (const QChar ch:goal)
            postedKey(ch==QChar(',') ? int(Qt::Key_Comma) : int(Qt::Key_0)+ch.digitValue(),QString(ch));
        return label(name)==goal;
    };
    bool drawer=item("openScopeInterval")!=nullptr;
    if (valid && !drawer && visibleAtCenter(item("toggleControls"))) drawer=clickItem("toggleControls");
    // Scroll the drawer naturally until the opener is actually within its
    // clipped viewport. Never dispatch a click to a hidden panel child.
    if (drawer) for (int i=0;i<12 && !visibleAtCenter(item("openScopeInterval"));++i) {
        auto* target=item("openScopeInterval");
        auto* parent=target ? target->parentItem() : nullptr;
        while (parent && !parent->clip()) parent=parent->parentItem();
        if (!parent) { waitRenderedFrames(win,2); continue; }
        const auto rect=parent->mapRectToScene(parent->boundingRect());
        const auto center=target->mapToScene({target->width()*.5,target->height()*.5});
        sendQtMouseWheel(win,rect.center(), center.y()>rect.center().y() ? -120 : 120);
        pumpEventsMs(130);
    }
    if (drawer) pumpEventsMs(170);
    const bool dialogOpened=drawer && visibleAtCenter(item("openScopeInterval")) &&
        clickItem("openScopeInterval") && item("scopeIntervalStart")!=nullptr;
    const bool edited=dialogOpened && editMs("scopeIntervalStart","0,0317") &&
        editMs("scopeIntervalEnd","0,2817");
    const bool calculated=edited && visibleAtCenter(item("scopeIntervalCalculate")) &&
        clickItem("scopeIntervalCalculate");
    const auto text=label("scopeIntervalResult");
    const bool shown=calculated && visibleAtCenter(item("scopeIntervalResult")) &&
        text.contains("CH1") && text.contains("Promedio:") && text.contains("RMS total:") &&
        text.contains("RMS AC") && text.count(" V")>=3 && !item("scopeIntervalError") &&
        text.contains("0,0317") && text.contains("0,2817");
    const auto dialogShot=shown ? snap("16-intervalo-voltaje-gds.png") : QString{};
    const auto parseDisplayed=[&](const char* name) {
        bool ok=false;
        const double x=label(name).replace(',','.').toDouble(&ok);
        return ok ? x/1000. : -1.;
    };
    const bool boundsRejected=shown && editMs("scopeIntervalEnd","999") &&
        visibleAtCenter(item("scopeIntervalCalculate")) && clickItem("scopeIntervalCalculate") &&
        !item("scopeIntervalResult") && label("scopeIntervalError").contains("dentro de la captura");
    const bool restored=boundsRejected && visibleAtCenter(item("scopeIntervalFull")) && clickItem("scopeIntervalFull") &&
        parseDisplayed("scopeIntervalStart")==0. &&
        std::abs(parseDisplayed("scopeIntervalEnd")-double(acq.samples.size()-1)*acq.dt)<2e-12 &&
        !item("scopeIntervalError") && !item("scopeIntervalResult") && item("scopeIntervalRange") &&
        visibleAtCenter(item("scopeIntervalClose")) && label("scopeIntervalClose")=="Cerrar";
    addCheck("ref_interval_bounds_reset",boundsRejected && restored,
             QString("Input outside capture rejected=%1; whole record reset and Spanish close=%2").arg(boundsRejected).arg(restored));
    if (dialogOpened) key(Qt::Key_Escape);
    const bool escaped=dialogOpened && !item("scopeIntervalStart");
    addCheck("ref_interval_dialog",shown && escaped,
             QString("Drawer=%1 open=%2 keyboard=%3 calculate=%4 visible=%5 Esc=%6 | ")
             .arg(drawer).arg(dialogOpened).arg(edited).arg(calculated).arg(shown).arg(escaped)+text,dialogShot);
};
runBodeUi();
