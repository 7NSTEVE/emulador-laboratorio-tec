// Included at the end of --curriculum-only. Exercise the same Qt values QML
// receives, not just the catalog, the solver, or the CLI JSON independently.
{
    const bool loaded = bridge.loadTecLab(QStringLiteral("cc_thevenin_maxpower"));
    const auto automatic = bridge.tecLabEvaluation();
    const auto manual = bridge.evaluateCurrentTecLab();
    const auto check = automatic.value("checks").toList().value(0).toMap();
    addCheck("curriculum_live_rubric",
             loaded && automatic.value("courseCode").toString() == "EL-2113" &&
             automatic.value("hasBankRubric").toBool() && automatic.value("totalCount").toInt() == 2 &&
             automatic.value("checks") == manual.value("checks") &&
             automatic.value("benchRevision").toString() == bridge.schematicBenchRevision() &&
             qAbs(check.value("allowedDeviation").toDouble() - 0.06) < 1.e-9 &&
             !check.value("criterionText").toString().isEmpty(), check.value("displayText").toString());

    // The same destination must not be truncated when it blocks a child path.
    QTemporaryDir outputs;
    const auto report = outputs.filePath("practice.html");
    const auto notes = outputs.filePath("practice.md");
    const auto bytesAt = [](const QString& path) {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray{};
    };
    const bool exported = outputs.isValid() && bridge.exportLabReport(report) && bridge.exportLabReport(notes);
    const auto original = exported ? bytesAt(report) : QByteArray{};
    addCheck("curriculum_report_course", exported && original.contains("EL-2113") &&
             bytesAt(notes).contains("EL-2113") && original.contains(check.value("criterionText").toString().toUtf8()) &&
             original.contains("CH2: Sin lectura") && bytesAt(notes).contains("CH2: Sin lectura"),
             QStringLiteral("HTML bytes=%1").arg(original.size()));
    const auto exportBase = outputs.filePath("artifacts/practice");
    const auto savedSchematic = exported && bridge.exportKiCadSchematic(exportBase + ".kicad_sch") &&
        bytesAt(exportBase + ".kicad_sch").contains("(kicad_sch");
    const auto savedPcb = exported && bridge.exportKiCadPcb(exportBase + ".kicad_pcb") &&
        bytesAt(exportBase + ".kicad_pcb").contains("(kicad_pcb");
    const auto savedSvg = exported && bridge.exportSchematicSvgFile(exportBase + ".svg") &&
        bytesAt(exportBase + ".svg").contains("<svg");
    const auto savedSpice = exported && bridge.exportSpiceNetlist(exportBase + ".cir") &&
        bytesAt(exportBase + ".cir").toLower().contains(".end");
    addCheck("export_readback", savedSchematic && savedPcb && savedSvg && savedSpice,
             QStringLiteral("schematic=%1 pcb=%2 svg=%3 spice=%4")
                 .arg(savedSchematic).arg(savedPcb).arg(savedSvg).arg(savedSpice));
    const auto blocked = report + "/child";
    addCheck("export_preserves_existing_destination",
             exported && !bridge.exportLabReport(blocked + ".md") &&
             !bridge.exportKiCadSchematic(blocked + ".kicad_sch") &&
             !bridge.exportKiCadPcb(blocked + ".kicad_pcb") &&
             !bridge.exportSchematicSvgFile(blocked + ".svg") &&
             !bridge.exportSpiceNetlist(blocked + ".cir") &&
             bridge.statusNotice().contains("No se pudo exportar") && !original.isEmpty() &&
             bytesAt(report) == original, QStringLiteral("Parent is a regular file"));
    const auto verifyEdit = [&](const QString& id, const QString& resistance) {
        const auto before = bridge.tecLabEvaluation();
        const auto revision = bridge.schematicBenchRevision();
        bridge.setSchematicPanelActive(true);
        bridge.setSelectedCompId("R1");
        const auto error = bridge.editSchematicNominal("R1", revision, resistance);
        const auto live = bridge.tecLabEvaluation();
        const auto explicitEval = bridge.evaluateCurrentTecLab();
        bridge.setSchematicPanelActive(false);
        return error.isEmpty() && live.value("labId").toString() == id &&
               live.value("benchRevision").toString() != revision &&
               live.value("checks") != before.value("checks") &&
               !live.value("checks").toList().isEmpty() &&
               live.value("checks") == explicitEval.value("checks");
    };
    const bool editedCC = verifyEdit("cc_thevenin_maxpower", "4000");
    const bool editedLegacy = bridge.loadTecLab("lab1_ohm_dci") && verifyEdit("lab1_ohm_dci", "330");
    addCheck("curriculum_rubric_after_nominal_edit", editedCC && editedLegacy,
             QStringLiteral("EL-2113=%1 EL-2110=%2").arg(editedCC).arg(editedLegacy));

    bridge.setPreset(0);
    bridge.setOpMode(0);
    const bool injected = bridge.injectBenchComponentFault("R1", "fault_resistor_burned").value("ok").toBool();
    const auto beforeRepair = ::lab::benchStateToJson(bridge.state());
    const auto beforeRevision = bridge.schematicBenchRevision();
    const bool undoBefore = bridge.canUndo(), redoBefore = bridge.canRedo();
    const bool blockedRepair = injected && !bridge.repairComponentById("R1") && bridge.repairAllFaultsNow() == 0 &&
        bridge.repairBenchComponentFault("R1","replace_component").value("code").toString() == "bench_energized" &&
        beforeRepair == ::lab::benchStateToJson(bridge.state()) && beforeRevision == bridge.schematicBenchRevision() &&
        undoBefore == bridge.canUndo() && redoBefore == bridge.canRedo();
    bridge.setPsuParams(false, 10., .5);
    const bool generatorOff = bridge.setGenParams(false, 1000., 5., 0., false);
    const bool recovered = blockedRepair && generatorOff && bridge.repairAllFaultsNow() == 1 &&
        bridge.benchFaultedComponents().isEmpty() && bridge.undo() && bridge.benchFaultedComponents().size() == 1 &&
        bridge.redo() && bridge.benchFaultedComponents().isEmpty();
    addCheck("bench_repair_shared_guard", recovered,
             QStringLiteral("blockedRepair=%1 recoverWithUndoRedo=%2").arg(blockedRepair).arg(recovered));

    const bool rlc = bridge.loadTecLab(QStringLiteral("ca_rlc_resonance_bode"));
    const auto pending = bridge.tecLabEvaluation();
    const auto measured = bridge.evaluateCurrentTecLab();
    addCheck("curriculum_deferred_sweep",
             rlc && pending.value("requiresEvaluation").toBool() && pending.value("checks").toList().isEmpty() &&
             !measured.value("requiresEvaluation").toBool() && !measured.value("checks").toList().isEmpty() &&
             measured.value("benchRevision") == pending.value("benchRevision"),
             measured.value("summary").toString());

    const bool digital = bridge.loadTecLab(QStringLiteral("digital_riscv_fib_fact"));
    const auto guide = bridge.tecLabEvaluation();
    addCheck("curriculum_specialized_guide",
             digital && guide.value("labId").toString() == "digital_riscv_fib_fact" &&
             !guide.value("passed").toBool() && !guide.value("hasBankRubric").toBool() &&
             !guide.value("summary").toString().isEmpty(), guide.value("summary").toString());

    const auto motor = bridge.runControlAnalysis("dc_motor", {}, "pid", 0., 0., 0., 3., 0.);
    const auto defaults = motor.value("effectivePid").toMap();
    const auto custom = bridge.runControlAnalysis("dc_motor", {}, "pid", 2., 3., 4., 3., 0.)
                            .value("effectivePid").toMap();
    addCheck("control_pid_effective_values",
             motor.value("plantId").toString() == "dc_motor" && defaults.value("kp").toDouble() == 100. &&
             defaults.value("ki").toDouble() == 200. && defaults.value("kd").toDouble() == 10. &&
             defaults.value("setpoint").toDouble() == 1. && custom.value("kp").toDouble() == 2. &&
             custom.value("ki").toDouble() == 3. && custom.value("kd").toDouble() == 4.,
             motor.value("plantId").toString());

    const auto sim = bridge.verilogSimulate("suma");
    addCheck("hdl_shared_trace_contract",
             sim.value("ok").toBool() && sim.value("endTime").toULongLong() > 0 &&
             sim.value("endTime").toULongLong() == sim.value("end_time").toULongLong() &&
             sim.contains("consoleLog") && sim.value("consoleLog") == sim.value("console_log") &&
             !sim.value("timescale").toString().isEmpty() && !sim.value("channels").toList().isEmpty(),
             sim.value("error").toString());

    QTemporaryDir captures;
    QByteArray bytes("$timescale 1ns $end\n$scope module bench $end\n$var wire 1 ! clk $end\n"
                     "$var wire 1 A a $end\n$var wire 1 B b $end\n$var wire 1 C c $end\n"
                     "$var wire 1 D d $end\n$var wire 1 E e $end\n$var wire 1 F f $end\n"
                     "$var wire 4 G data [3:0] $end\n$upscope $end\n$enddefinitions $end\n"
                     "#0\n1A\n0B\nxC\nzD\n1E\n0F\nb10xz G\n");
    for (int i = 0; i < 4097; ++i)
        bytes.append('#').append(QByteArray::number(i)).append((i % 2) ? "\n1!\n" : "\n0!\n");
    QFile capture(captures.filePath("bench.vcd"));
    const bool written = captures.isValid() && capture.open(QIODevice::WriteOnly) &&
                         capture.write(bytes) == bytes.size() && capture.flush();
    capture.close();
    const auto trace = written ? bridge.vcdInspectFile(capture.fileName()) : QVariantMap{};
    const auto channel = trace.value("channels").toList().value(0).toMap();
    const auto bus = trace.value("channels").toList().value(7).toMap();
    addCheck("vcd_four_state_bus", trace.value("channelCount").toInt() == 8 &&
             bus.value("name").toString() == "bench.data" && bus.value("range").toString() == "[3:0]" &&
             bus.value("changes").toList().value(0).toMap().value("v").toString() == "10xz",
             bus.value("name").toString());
    const auto changes = channel.value("changes").toList();
    addCheck("vcd_preview_boundary",
             trace.value("ok").toBool() && trace.value("truncated").toBool() &&
             channel.value("truncated").toBool() && channel.value("changeCount").toInt() == 4097 &&
             channel.value("validUntil").toInt() == 4096 && changes.size() == 4096 &&
             changes.value(400).toMap().value("t").toInt() == 400,
             QStringLiteral("events=%1 limit=%2").arg(channel.value("changeCount").toInt()).arg(changes.size()));
}
