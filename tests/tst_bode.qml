import QtQuick
import QtTest
import "../src/lab_3d/qml" as Lab

// Deterministic view fixtures only. tests/bode_workflow_ui.inc drives the real
// LabBridge and MNA; ac_bode_power_pv_tests exercises ngspice and its fallback.
Item {
    id: host
    width: 430
    height: 780
    QtObject {
        id: engine
        property var acBodeMap: ({})
        property var compsList: []
        property var controlAnalysisMap: ({})
        property var curricularPlantsModel: [
            {id:"mass_spring_damper", suggestedPid:{kp:12,ki:8,kd:2.5,setpoint:1}},
            {id:"dc_motor", suggestedPid:{kp:100,ki:200,kd:10,setpoint:1}},
            {id:"trms_33942", suggestedPid:{kp:1.8,ki:1.2,kd:2,setpoint:0.5}},
            {id:"inverted_pendulum", suggestedPid:{kp:100,ki:1,kd:20,setpoint:0}}
        ]
        property var signalsEmMap: ({})
        property bool ngspiceAvailable: true
        property bool scopeBodeOverlay: false
        property bool firmwareLive: false
        property string schematicBenchRevision: "12"
        property int nextSweep: 0
        property var calls: []
        property var controlCalls: []
        signal analysisChanged()
        function fixture() {
            return {ok:true, benchRevision:schematicBenchRevision, sweepId:++nextSweep,
                    backend:"mna_ac", target:"AUTO", sourceId:"GEN_V", outputLabel:"a27",
                    referenceNode:"GEN_GND", outputEndpoint:"H:0:26", startHz:10, stopHz:1e6, pointsPerDecade:20,
                    freqHz:[10, 50, 1000, 10000, 1000000], magDb:[0, -0.1, -3, -20, -60],
                    phaseDeg:[0, -10, -45, -80, -89.943], pointCount:5, cutoffMinus3DbHz:1000}
        }
        function runBenchAcSweepAt(start, stop, intervals, ng, target) {
            calls = [start, stop, intervals, ng, target]
            const result = fixture()
            result.backend = ng ? "ngspice" : "mna_ac"
            result.target = target
            result.startHz = start; result.stopHz = stop; result.pointsPerDecade = intervals
            acBodeMap = result
            analysisChanged()
        }
        function runControlAnalysis(numOrPlant, den, mode, kp, ki, kd, horizon, ts) {
            controlCalls = controlCalls.concat([[numOrPlant, den, mode, kp, ki, kd, horizon, ts]])
            if (den === "1 err") {
                controlAnalysisMap = {mode:mode, ok:false, error:"Coeficientes inválidos del denominador."}
            } else if (numOrPlant === "[dc_motor]") {
                controlAnalysisMap = {mode:mode, ok:false, error:"Coeficientes inválidos del numerador."}
            } else {
                // Routing fixture only; the product solver is covered by the native/MCP suites.
                const num = numOrPlant.replace(/^\[|\]$/g, "")
                const plant = curricularPlantsModel.find(item => item.id === numOrPlant)
                const effective = plant && !kp && !ki && !kd ? plant.suggestedPid
                    : {kp:kp,ki:ki,kd:kd,setpoint:plant ? plant.suggestedPid.setpoint : 1}
                controlAnalysisMap = {mode:mode, ok:true, tfString:den ? num + " / " + den : num,
                    effectivePid:mode === "pid" ? effective : undefined,
                    response:{ok:true, t:[0,1], y:[0,0.5],
                              stepInfo:{riseTime:0.8,settlingTime:1,overshootPct:0,steadyState:0.5}}}
            }
            analysisChanged()
        }
        function runEmSmithSweep(z, r, x, length, first, last, count) {
            calls = [z,r,x,length,first,last,count]
            // Deliberately synthetic semicircle: this is a marker fixture, not a line solver.
            const re = [], im = [], hz = []
            for (let k = 0; k < count; ++k) {
                const angle = Math.PI * k / (count-1)
                re.push(0.5 * Math.cos(angle))
                im.push(0.5 * Math.sin(angle))
                hz.push(first + (last-first) * k / (count-1))
            }
            signalsEmMap = {ok:true,mode:"smith_sweep",rLoad:r,xLoad:x,z0:z,lengthM:length,
                            sweepHz:hz, smithArcRe:re,smithArcIm:im}
            analysisChanged()
        }
        function runEmSmithAnalysis(z, r, x, length, f, vf, loss, stub) {
            signalsEmMap = {ok:true,mode:"smith",rLoad:r,xLoad:x,z0:z,lengthM:length,
                            freqHz:f,velocityFactor:vf,alphaNpM:loss,
                            smithArcRe:[0.35,0,-0.35],smithArcIm:[0,-0.35,0]}
            analysisChanged()
        }
        function setScopeBodeOverlay(enabled) { scopeBodeOverlay = enabled }
    }
    Lab.TecAnalysisPanel {
        id: panel
        anchors.fill: parent
        bridgeRef: engine
        initialized: true
        activeTab: 0
        fgMain: darkTheme ? "#E8F1F8" : "#10263A"
        fgMuted: darkTheme ? "#B5C6D8" : "#4A637B"
        bgCard: darkTheme ? "#182433" : "#FCFDFE"
        bgSub: darkTheme ? "#223548" : "#EFF4F8"
        accentText: darkTheme ? "#7DCBFF" : "#075F91"
        hairline: darkTheme ? "#3A5065" : "#CFDBE6"
    }
    TestCase {
        name: "BenchAcBode"
        when: windowShown
        function ui(key) {
            const q = findChild(panel, "bode" + key)
            verify(q !== null, "bode" + key)
            return q
        }
        function controlUi(key) {
            const q = findChild(panel, "control" + key)
            verify(q !== null, "control" + key)
            return q
        }
        function chooseControl(index) {
            const selector = controlUi("Plant")
            selector.currentIndex = index
            selector.activated(index)
        }
        function init() {
            panel.multiResult = ({})
            panel.activeTab = 0
            panel.ctrlUseCustom = false
            panel.ctrlCustomDirty = false
            panel.ctrlUseDiscrete = false
            panel.ctrlPlant = "mass_spring_damper"
            panel.ctrlMode = "step"
            controlUi("Plant").currentIndex = 0
            controlUi("CustomNumerator").text = "1"
            controlUi("CustomDenominator").text = "1 2"
            controlUi("CustomTs").text = "0,1"
            engine.controlCalls = []
            engine.controlAnalysisMap = ({})
            panel.sigMode = "smith"
            host.width = 430
            host.height = 780
            panel.darkTheme = false
            engine.calls = []
            engine.firmwareLive = false
            engine.scopeBodeOverlay = false
            engine.ngspiceAvailable = true
            engine.schematicBenchRevision = "12"
            ui("Panel").pinned = null
            engine.compsList = [{id:"Rm", kind:"R", nominal:1000, a:"e19", b:"e27"}]
            engine.acBodeMap = engine.fixture()
            ui("StartHz").text = "10"; ui("StopHz").text = "1e6"; ui("Ppd").text = "20"
            ui("Panel").target = "AUTO"
            tryCompare(ui("Panel"), "ready", true)
            waitForRendering(panel)
        }
        function test_control_custom_function_uses_native_route_and_preserves_plants() {
            panel.activeTab = 1
            const selector = controlUi("Plant")
            compare(selector.count, 5)
            const plants = ["mass_spring_damper", "dc_motor", "trms_33942", "inverted_pendulum"]
            for (let i = 0; i < plants.length; ++i) {
                chooseControl(i)
                compare(engine.controlCalls[i], [plants[i], "", "step", 0, 0, 0, 0, 0])
                verify(!controlUi("CustomNumerator").visible)
            }
            chooseControl(4)
            compare(engine.controlCalls.length, 4) // choosing a draft does not replace a simulation
            verify(controlUi("CustomNumerator").visible && controlUi("CustomDenominator").visible)
            verify(!controlUi("CustomTf").visible && controlUi("AnalysisResult").text.includes("actualizar"))
            controlUi("CustomNumerator").text = "2"
            controlUi("CustomDenominator").text = "1 3"
            waitForRendering(panel)
            mouseClick(controlUi("CustomRun"))
            compare(engine.controlCalls[4], ["[2]","1 3","step",0,0,0,0,0])
            verify(controlUi("CustomTf").visible)
            compare(controlUi("CustomTf").text, "2 / 1 3")
            mouseClick(controlUi("Mode_bode"))
            compare(engine.controlCalls[5], ["[2]","1 3","bode",0,0,0,0,0])
            mouseClick(controlUi("Mode_pid"))
            compare(engine.controlCalls[6], ["[2]","1 3","pid",panel.pidKp,panel.pidKi,panel.pidKd,0,0])
            chooseControl(1)
            compare(engine.controlCalls[7], ["dc_motor","","pid",0,0,0,0,0])
            verify(!controlUi("CustomRun").visible)
        }
        function test_multi_details_beyond_summary_and_nested_arrays() {
            panel.activeTab = 3
            const fixture = {ok:true}
            for (let i = 0; i < 23; ++i)
                fixture["field" + i] = i
            fixture.drcViolations = Array.from({length:33}, (_,i) => ({rule:"DRC-" + i}))
            fixture.log = "a".repeat(6100) + "FIN-LOG"
            fixture.maskPreview = "image-data"
            fixture.exportRevision = "private-capability"
            panel.multiResult = fixture
            function item(name) {
                const row = name.match(/^Details(?:Value|Drill)(\d+)$/)
                const value = row ? findChild(item("DetailsRows").itemAt(Number(row[1])), "multi" + name)
                    : findChild(panel, "multi" + name) || findChild(host, "multi" + name)
                verify(value, name)
                return value
            }
            verify(item("SolverResult").text.includes("Resumen: 12 de 26"))
            mouseClick(item("DetailsOpen"))
            const pop = item("DetailsPopup")
            tryCompare(pop, "visible", true)
            compare(item("DetailsStatus").text, "1–12 de 26")
            mouseClick(item("DetailsNext"))
            compare(item("DetailsValue11").text, "field22: 22")
            mouseClick(item("DetailsNext"))
            compare(item("DetailsStatus").text, "25–26 de 26")
            compare(item("DetailsValue0").text, "drcViolations: 33 elementos")
            const drill = item("DetailsDrill0")
            verify(drill.visible && drill.enabled, "DRC desplegable")
            drill.forceActiveFocus()
            keyClick(Qt.Key_Space)
            compare(item("DetailsStatus").text, "1–12 de 33")
            mouseClick(item("DetailsNext"))
            mouseClick(item("DetailsNext"))
            compare(item("DetailsStatus").text, "25–33 de 33")
            mouseClick(item("DetailsDrill8"))
            compare(item("DetailsValue0").text, "rule: DRC-32")
            mouseClick(item("DetailsBack"))
            mouseClick(item("DetailsBack"))
            mouseClick(item("DetailsNext"))
            mouseClick(item("DetailsNext"))
            const log = item("DetailsDrill1")
            verify(log.visible && log.enabled, "Registro desplegable")
            log.forceActiveFocus()
            keyClick(Qt.Key_Space)
            compare(item("DetailsStatus").text, "1–12 de 13")
            mouseClick(item("DetailsNext"))
            compare(item("DetailsStatus").text, "13–13 de 13")
            verify(item("DetailsValue0").text.endsWith("FIN-LOG"))
            panel.multiResult = {ok:false, error:"fallo nuevo"}
            tryCompare(pop, "visible", false)
            mouseClick(item("DetailsOpen"))
            tryCompare(pop, "visible", true)
            compare(item("DetailsValue1").text, "error: fallo nuevo")
            keyClick(Qt.Key_Escape)
            tryCompare(pop, "visible", false)
            verify(item("DetailsOpen").activeFocus)
            panel.multiResult = ({})
        }

        function test_control_pid_matches_plant_and_reset() {
            panel.activeTab = 1
            chooseControl(1)
            mouseClick(controlUi("Mode_pid"))
            for (const i of [1,2,3,0]) {
                chooseControl(i)
                const expected = engine.curricularPlantsModel[i].suggestedPid
                for (const gain of ["Kp","Ki","Kd"]) {
                    const slider = controlUi("Pid" + gain)
                    compare(slider.value, expected[gain.toLowerCase()])
                    verify(slider.to >= slider.value)
                    verify(slider.Accessible.name.length > 0)
                }
                verify(controlUi("PidEffective").text.includes("consigna " + expected.setpoint))
            }
            chooseControl(1)
            const ki = controlUi("PidKi")
            ki.forceActiveFocus()
            keyClick(Qt.Key_Right)
            fuzzyCompare(panel.pidKi,200.1,1e-7)
            fuzzyCompare(engine.controlAnalysisMap.effectivePid.ki,200.1,1e-7)
            mouseClick(controlUi("PidReset"))
            compare(ki.value,200)
            verify(controlUi("PidEffective").text.includes("100 / 200 / 10"))
        }

        function test_practice_does_not_reset_current_bode() {
            panel.refreshPracticeSweep()
            compare(engine.calls.length,0)
            engine.schematicBenchRevision = "13"
            panel.refreshPracticeSweep()
            compare(engine.calls,[10,1e6,20,false,"AUTO"])
            const latest = engine.acBodeMap.sweepId
            panel.refreshPracticeSweep()
            compare(engine.acBodeMap.sweepId,latest)
            for (let i = 0; i < 4; ++i) {
                panel.activeTab = i
                panel.focusActiveTab()
                verify(findChild(panel,"analysis" + ["Bode","Control","Signals","Advanced"][i] + "Tab").activeFocus)
            }
        }

        function test_control_custom_draft_validation_and_narrow_layout() {
            panel.activeTab = 1
            host.width = 348
            panel.darkTheme = true
            chooseControl(4)
            waitForRendering(panel)
            for (const key of ["CustomNumerator", "CustomDenominator", "CustomRun"]) {
                const q = controlUi(key)
                verify(q.visible && q.mapToItem(host,q.width,0).x <= host.width, key)
            }
            controlUi("CustomNumerator").text = " "
            verify(!controlUi("CustomRun").enabled)
            verify(controlUi("AnalysisResult").text.includes("Ingrese"))
            controlUi("CustomDenominator").forceActiveFocus()
            keyClick(Qt.Key_Return)
            compare(engine.controlCalls.length, 0)
            controlUi("CustomNumerator").text = "1"
            controlUi("CustomDenominator").text = "1 err"
            mouseClick(controlUi("CustomRun"))
            compare(engine.controlCalls[0], ["[1]","1 err","step",0,0,0,0,0])
            verify(controlUi("AnalysisResult").text.includes("denominador"))
            verify(!controlUi("CustomTf").visible)
            controlUi("CustomDenominator").text = "1 2"
            verify(controlUi("AnalysisResult").text.includes("actualizar"))
            controlUi("CustomDenominator").forceActiveFocus()
            keyClick(Qt.Key_Return)
            compare(engine.controlCalls[1], ["[1]","1 2","step",0,0,0,0,0])
            compare(controlUi("CustomTf").text, "1 / 1 2")
        }
        function test_control_discrete_domain_period_and_mode_guard() {
            panel.activeTab = 1
            chooseControl(4)
            const ts = controlUi("CustomTs")
            const run = controlUi("CustomRun")
            verify(!ts.visible && run.text === "Calcular G(s)")
            waitForRendering(panel)
            mouseClick(controlUi("Mode_pid"))
            compare(panel.ctrlMode, "pid")
            mouseClick(controlUi("DomainDiscrete"))
            compare(panel.ctrlMode, "step")
            compare(engine.controlCalls.length, 1) // only the earlier G(s) PID
            verify(ts.visible && run.text === "Calcular G(z)" && !controlUi("Mode_pid").enabled)
            controlUi("CustomNumerator").text = "[2 1]"
            controlUi("CustomDenominator").text = "4 -2"
            ts.text = "0,125"
            mouseClick(run)
            compare(engine.controlCalls[1], ["[2 1]","4 -2","step",0,0,0,12.5,0.125])
            ts.text = "0.25"
            verify(!controlUi("CustomTf").visible)
            ts.forceActiveFocus()
            keyClick(Qt.Key_Return)
            compare(engine.controlCalls[2], ["[2 1]","4 -2","step",0,0,0,25,0.25])
            mouseClick(controlUi("Mode_bode"))
            compare(engine.controlCalls[3], ["[2 1]","4 -2","bode",0,0,0,25,0.25])
            ts.text = "70"
            verify(!run.enabled && !controlUi("Mode_bode").enabled && !controlUi("Mode_nyquist").enabled)
            verify(controlUi("AnalysisResult").text.includes("Nyquist"))
            ts.forceActiveFocus()
            keyClick(Qt.Key_Return)
            compare(engine.controlCalls.length, 4)
            mouseClick(controlUi("Mode_step"))
            compare(engine.controlCalls[4], ["[2 1]","4 -2","step",0,0,0,7000,70])
            mouseClick(controlUi("DomainContinuous"))
            verify(!ts.visible && controlUi("Mode_pid").enabled)
            mouseClick(run)
            compare(engine.controlCalls[5], ["[2 1]","4 -2","step",0,0,0,0,0])
        }
        function test_control_discrete_invalid_period_and_plant_alias() {
            panel.activeTab = 1
            host.width = 348
            panel.darkTheme = true
            chooseControl(4)
            waitForRendering(panel)
            mouseClick(controlUi("DomainDiscrete"))
            const ts = controlUi("CustomTs")
            const run = controlUi("CustomRun")
            tryCompare(ts, "visible", true)
            waitForRendering(panel)
            verify(ts.mapToItem(host,ts.width,0).x <= host.width + 0.01,
                   "Ts right edge " + ts.mapToItem(host,ts.width,0).x + " within " + host.width)
            ts.forceActiveFocus()
            for (const candidate of ["", "0", "-0.1", "NaN", "Infinity", "1e309", "1e307", "0x10", "1 s"]) {
                ts.text = candidate
                verify(!run.enabled && controlUi("AnalysisResult").text.includes("Ts debe ser"), candidate)
                keyClick(Qt.Key_Return)
                compare(engine.controlCalls.length, 0)
            }
            ts.text = "0.125"
            controlUi("CustomNumerator").text = "dc_motor"
            mouseClick(run)
            compare(engine.controlCalls[0], ["[dc_motor]","1 2","step",0,0,0,12.5,0.125])
            verify(controlUi("AnalysisResult").text.includes("numerador") && !controlUi("CustomTf").visible)
            chooseControl(1)
            compare(engine.controlCalls[1], ["dc_motor","","step",0,0,0,0,0])
            verify(!ts.visible)
        }
        function test_compare_saved_and_current_at_one_bin() {
            const p = ui("Panel")
            engine.acBodeMap = Object.assign(engine.fixture(), {phaseDeg:[0,-10,179,-80,-90]})
            const previous = engine.acBodeMap.sweepId
            ui("Pin").forceActiveFocus()
            keyClick(Qt.Key_Space)
            verify(p.pinned && p.pinned.id === previous && !p.comparing)
            compare(engine.acBodeMap.sweepId, previous)
            engine.schematicBenchRevision = "13"
            engine.compsList = [{id:"Rm", kind:"R", nominal:2200, a:"e19", b:"e27"}]
            verify(!p.comparing && !ui("Plot").visible && ui("Pin").enabled)
            engine.acBodeMap = Object.assign(engine.fixture(), {backend:"ngspice", phaseDeg:[0,-10,-179,-80,-90],
                                                           magDb:[0,-0.5,-7,-25,-62]})
            tryCompare(p, "comparing", true)
            verify(ui("PinnedLegend").text.includes("MNA") && ui("PinnedLegend").text.includes("rev. 12"))
            verify(ui("Status").text.includes("ngspice"))
            verify(ui("PinnedChanges").text.includes("Rm nominal: 1 kΩ → 2,2 kΩ"))
            ui("Plot").forceActiveFocus()
            keyClick(Qt.Key_Right)
            compare(p.cursorA,2)
            verify(ui("PinnedDelta").text.includes("-4,000 dB") && ui("PinnedDelta").text.includes("+2,000°"))
            keyClick(Qt.Key_B)
            verify(ui("PinnedDelta").text.startsWith("B · ") && ui("PinnedDelta").text.includes("-5,000 dB"))
            host.width = 348; panel.darkTheme = true
            waitForRendering(panel)
            for (const key of ["Pin","PinnedChanges","PinnedLegend","PinnedDelta","Plot"]) {
                const q = ui(key)
                verify(q.visible && q.mapToItem(host,q.width,0).x <= host.width, key)
            }
            const current = engine.acBodeMap.sweepId
            mouseClick(ui("Pin"))
            verify(!p.pinned && !p.comparing && !ui("PinnedDelta").visible)
            compare(engine.acBodeMap.sweepId, current)
            compare(p.cursorA,2)
        }
        function test_compare_refuses_unrelated_or_invalid_runs() {
            const p = ui("Panel")
            mouseClick(ui("Pin"))
            verify(!!p.pinned)
            for (const bad of [{sourceId:"PSU_CH1_V"},{outputEndpoint:"H:4:26"},{referenceNode:"other"},
                               {freqHz:[10,50,1010,10000,1000000]}, {backend:""},{ok:false},
                               {magDb:[0,1,NaN,3,4]}]) {
                engine.acBodeMap = Object.assign(engine.fixture(), bad)
                verify(!p.comparing && p.comparison === "" && p.compareIssue !== "")
                verify(!!p.pinned && ui("Pin").enabled)
            }
            engine.acBodeMap = Object.assign(engine.fixture(), {freqHz:[10,50,1000.00001,10000,1000000]})
            verify(p.comparing)
            ui("Ppd").text = "40"
            verify(!p.comparing && !p.comparison)
            mouseClick(ui("Pin"))
            verify(!p.pinned && !ui("Pin").enabled)
            ui("Ppd").text = "20"
            engine.acBodeMap = Object.assign(engine.fixture(), {referenceNode:""})
            verify(!ui("Pin").enabled)
        }
        function test_real_sample_nearest_log_not_array_position() {
            const plot = ui("Plot")
            // 10^3 Hz is 40% (not 50%) of the logarithmic span.
            mouseClick(plot, plot.padX + plot.span * 0.4, 38)
            compare(ui("Panel").cursorA, 2)
            verify(ui("ReadA").text.includes("1 kHz") && ui("ReadA").text.includes("-3,000"))
            mouseClick(plot, plot.padX + plot.span * 0.95, 105, Qt.LeftButton, Qt.ShiftModifier)
            compare(ui("Panel").cursorB, 4)
            verify(ui("Delta").text.includes("999 kHz"))
            verify(ui("Delta").text.includes("-57,000 dB") && ui("Delta").text.includes("-44,943°"))
            mouseClick(plot, plot.padX + plot.span * 0.23, 45)
            compare(ui("Panel").cursorB, 1) // log10(141 Hz): closer to 50 Hz than 1000 Hz
            mouseDrag(plot, plot.padX + 12, 44, plot.span - 13, 0)
            compare(ui("Panel").cursorB, 4)
        }
        function test_keyboard_zoom_and_reset() {
            const view = ui("Panel")
            mouseClick(ui("CursorB"))
            keyClick(Qt.Key_Left)
            compare(view.cursorB, 2)
            mouseClick(ui("Zoom"))
            verify(view.zoomed)
            compare(view.low, 1); compare(view.high, 2)
            mouseClick(ui("CursorA"))
            keyClick(Qt.Key_End)
            compare(view.cursorA, 2)
            verify(!ui("Zoom").enabled)
            keyClick(Qt.Key_Escape)
            verify(!view.zoomed)
            keyClick(Qt.Key_Home)
            keyClick(Qt.Key_B); keyClick(Qt.Key_End)
            compare(view.cursorA, 0); compare(view.cursorB, 4)
            keyClick(Qt.Key_Left, Qt.ControlModifier)
            compare(view.cursorB, 0)
            compare(ui("Delta").text, "0 Hz   0,000 dB   0,000°")
            engine.analysisChanged()
            compare(view.cursorB, 0) // unrelated signals must not move a cursor
            mouseClick(ui("RunMna"))
            compare(view.cursorA, 1); compare(view.cursorB, 3)
        }
        function test_range_validation_and_targets() {
            for (const input of ["", "NaN", "-1", "0x10", "0,01", "1e300", "1x", "1e6"]) {
                ui("StartHz").text = input
                verify(!ui("RunMna").enabled && !ui("RunNgspice").enabled, input)
                verify(ui("InputIssue").text.length > 0)
            }
            ui("StartHz").text = "0,5"
            ui("StopHz").text = "1,25e5"
            for (const density of ["4","10,5","101","10 pts"]) {
                ui("Ppd").text = density
                verify(!ui("RunMna").enabled, density)
            }
            compare(engine.calls.length, 0)
            ui("Ppd").text = "40"
            for (const key of ["CH1","CH2","GDM","AUTO"]) {
                mouseClick(ui("Target" + key))
                verify(!ui("Overlay").enabled)
                mouseClick(ui("RunNgspice"))
                compare(engine.calls, [0.5,125000,40,true,key])
                verify(ui("Status").text.includes("ngspice"))
                verify(ui("Overlay").enabled)
            }
            engine.ngspiceAvailable = false
            verify(!ui("RunNgspice").enabled)
            ui("StartHz").forceActiveFocus()
            keyClick(Qt.Key_Return)
            compare(engine.calls, [0.5,125000,40,false,"AUTO"])
        }
        function test_stale_and_overlay() {
            mouseClick(ui("Overlay"))
            verify(engine.scopeBodeOverlay)
            mouseClick(ui("Overlay"))
            verify(!engine.scopeBodeOverlay)
            engine.schematicBenchRevision = "13"
            verify(ui("Status").text.includes("El circuito cambió"))
            verify(!ui("Overlay").enabled && !ui("Plot").visible)
            compare(ui("ReadA").text, "")
            compare(ui("Metrics").text, "")
            mouseClick(ui("RunMna"))
            verify(ui("Plot").visible && ui("Overlay").enabled)
            engine.firmwareLive = true
            verify(!ui("Overlay").enabled)
        }
        function test_invalid_does_not_reuse_previous_numbers() {
            for (const problem of [{phaseDeg:[1]}, {freqHz:[10,100,100,1000,1e6]},
                                   {freqHz:[0,10,100,1000,1e6]}, {magDb:[1,2,NaN,3,4]},
                                   {magDb:[1,2,null,3,4]}, {pointCount:4}]) {
                engine.acBodeMap = Object.assign(engine.fixture(), problem)
                verify(!ui("Plot").visible && !ui("Overlay").enabled)
                verify(ui("Status").text.includes("Datos incompletos"))
                compare(ui("Delta").text, "")
            }
            engine.acBodeMap = {ok:false,error:"Punta desconectada",sweepId:++engine.nextSweep}
            compare(ui("Status").text, "Punta desconectada")
            verify(!ui("Overlay").enabled)
        }
        function rfItem(name) {
            const element = findChild(panel, name)
            verify(element !== null, name)
            return element
        }
        function test_smith_frequency_cursor_and_storage_order() {
            mouseClick(rfItem("analysisSignalsTab"))
            mouseClick(rfItem("signalMode_smith_sweep"))
            const chart = rfItem("signalPlot")
            const marker = rfItem("smithMarker")
            tryCompare(chart, "visible", true)
            waitForRendering(panel)
            compare(engine.calls, [50,100,50,0.25,30e6,570e6,101])
            verify(marker.text.includes("30 MHz") && marker.text.includes("150,00"))
            mouseClick(chart, chart.width/2, chart.height/2 - chart.smithRadius/2)
            verify(marker.text.includes("300 MHz") && marker.text.includes("51/101"))
            verify(marker.text.includes("30,00 + j40,00 Ω") && marker.text.includes("90,00°"))
            keyClick(Qt.Key_Right)
            verify(marker.text.includes("305,4 MHz"))
            keyClick(Qt.Key_End)
            verify(marker.text.includes("570 MHz") && marker.text.includes("16,67"))
            mouseClick(rfItem("smithResponse"))
            waitForRendering(panel)
            verify(rfItem("smithResponse").active)
            mouseClick(chart,50 + chart.responseSpan*.25,40)
            verify(marker.text.includes("165 MHz") && marker.text.includes("45,00°"))
            mouseClick(rfItem("smithImpedance"))
            waitForRendering(panel)
            verify(rfItem("smithImpedance").active && marker.text.includes("165 MHz"))
            mouseClick(chart,50 + chart.responseSpan*.5,40)
            verify(marker.text.includes("30,00 + j40,00 Ω") && marker.text.includes("300 MHz"))
            keyClick(Qt.Key_End)
            mouseClick(rfItem("smithComplex"))
            verify(rfItem("smithComplex").active && marker.text.includes("570 MHz"))
            waitForRendering(panel)
            verifyVisibleRow(rfItem("smithTable"))
            mouseClick(rfItem("smithTable"))
            waitForRendering(panel)
            verifyVisibleRow(rfItem("smithRow100"))
            compare(rfItem("smithRow100").cells, ["570 MHz","-0,50000","0,00000"])
            mouseClick(rfItem("smithForm1"))
            compare(rfItem("smithRow100").cells, ["570 MHz","0,50000","180,00°"])
            mouseClick(rfItem("smithForm2"))
            compare(rfItem("smithRow100").cells, ["570 MHz","-6,021 dB","180,00°"])
            mouseClick(rfItem("smithForm3"))
            compare(rfItem("smithRow100").cells, ["570 MHz","16,667 Ω","0,000 Ω"])
            mouseClick(rfItem("smithForm0"))
            mouseClick(rfItem("smithEarlier"))
            verify(marker.text.includes("543 MHz") && marker.text.includes("96/101"))
            verifyVisibleRow(rfItem("smithRow99"))
            mouseClick(rfItem("smithLater"))
            verify(marker.text.includes("570 MHz"))
            mouseClick(rfItem("smithTable"))
            waitForRendering(panel)
            rfItem("smithFirst").text = "2,5"
            verify(!chart.visible)
            rfItem("smithZ").text = "75"
            rfItem("smithCount").text = "123"
            mouseClick(rfItem("smithRun"))
            compare(engine.calls, [75,100,50,0.25,2.5e6,570e6,123])
            verify(chart.visible)
            rfItem("smithCount").text = "1"
            verify(!chart.visible && !rfItem("smithRun").enabled)
            rfItem("smithCount").text = "101"
            rfItem("smithFirst").text = "30"
            rfItem("smithZ").text = "50"
        }
        function test_smith_matched_reject_stale_and_nonfinite() {
            mouseClick(rfItem("analysisSignalsTab"))
            mouseClick(rfItem("signalMode_smith_sweep"))
            const chart = rfItem("signalPlot"), marker = rfItem("smithMarker")
            const run = engine.signalsEmMap
            const zero = run.sweepHz.map(() => 0)
            engine.signalsEmMap = Object.assign({},run,{smithArcRe:zero,smithArcIm:zero})
            verify(marker.text.includes("fase no definida"))
            mouseClick(rfItem("smithResponse"))
            waitForRendering(panel)
            mouseDrag(chart, 50, 50, chart.responseSpan, 0)
            verify(marker.text.includes("570 MHz") && marker.text.includes("fase no definida"))
            mouseClick(rfItem("smithImpedance"))
            waitForRendering(panel)
            verify(rfItem("smithImpedance").active && marker.text.includes("50,00 + j0,00 Ω"))
            compare(chart.parent.zAxis.x.max,1)
            compare(chart.parent.impedance({resistance:.00044245844,reactance:-.000021}),"0,000442 − j0,000021 Ω")
            mouseClick(rfItem("smithTable"))
            waitForRendering(panel)
            verifyVisibleRow(rfItem("smithRow100"))
            mouseClick(rfItem("smithForm2"))
            compare(rfItem("smithRow100").cells, ["570 MHz","−∞ dB","—"])
            mouseClick(rfItem("smithForm0"))
            const unsorted = run.sweepHz.slice()
            unsorted[4] = unsorted[3]
            const nonFinite = run.smithArcRe.slice()
            nonFinite[2] = NaN
            for (const problem of [{sweepHz:unsorted}, {smithArcRe:nonFinite}, {smithArcIm:[0,0]},
                                   {rLoad:125}, {mode:"smith"}, {sweepHz:[5,10]}, {lengthM:.01}]) {
                engine.signalsEmMap = Object.assign({},run,problem)
                verify(!marker.visible && !chart.visible && !rfItem("smithTable").visible)
            }
            engine.signalsEmMap = {mode:"smith_sweep",ok:false,error:"Barrido demasiado disperso"}
            compare(rfItem("smithStatus").text, "Barrido demasiado disperso")
            verify(!chart.visible && !marker.visible)
            waitForRendering(panel)
        }
        function test_smith_keyboard_reveals_collapsed_table_and_samples() {
            panel.darkTheme = true
            host.width = 348; host.height = 650
            waitForRendering(panel)
            mouseClick(rfItem("analysisSignalsTab"))
            mouseClick(rfItem("signalMode_smith_sweep"))
            waitForRendering(panel)
            const table = rfItem("smithTable")
            rfItem("smithEnd").forceActiveFocus(Qt.TabFocusReason)
            keyClick(Qt.Key_Tab)
            tryCompare(table,"activeFocus",true)
            verifyVisibleRow(table)
            keyClick(Qt.Key_Space)
            tryCompare(table,"active",true)
            const row = rfItem("smithRow1")
            for (let k=0; !row.activeFocus && k<10; ++k) keyClick(Qt.Key_Tab)
            verify(row.activeFocus)
            verifyVisibleRow(row)
            keyClick(Qt.Key_Space)
            verify(rfItem("smithMarker").text.includes("2/101"))
            verify(row.active)
            mouseClick(table)
        }
        function test_smith_narrow_dark() {
            panel.darkTheme = true
            host.width = 348
            host.height = 714
            waitForRendering(panel)
            mouseClick(rfItem("analysisSignalsTab"))
            mouseClick(rfItem("signalMode_smith_sweep"))
            waitForRendering(panel)
            const marker = rfItem("smithMarker")
            verify(marker.visible && marker.text.includes("30 MHz"))
            for (const name of ["smithZ","smithFirst","smithCount","smithRun","smithResponse","smithImpedance",
                                "signalPlot","smithEnd","smithMarker","smithTable"]) {
                const v = rfItem(name)
                verify(v.mapToItem(host,0,0).x >= 0 && v.mapToItem(host,v.width,0).x <= host.width, name)
            }
        }
        function test_smith_distance_not_frequency() {
            mouseClick(rfItem("analysisSignalsTab"))
            mouseClick(rfItem("signalMode_smith"))
            const marker = rfItem("smithMarker")
            tryCompare(marker, "visible", true)
            waitForRendering(panel)
            verify(marker.text.includes("0,00 mm") && !marker.text.includes("MHz"))
            mouseClick(rfItem("smithEnd"))
            verify(marker.text.includes("250,00 mm") && !marker.text.includes("S11"))
            keyClick(Qt.Key_Left)
            verify(marker.text.includes("125,00 mm") && marker.text.includes("-90,00°"))
            engine.signalsEmMap = Object.assign({},engine.signalsEmMap,
                                    {smithArcRe:[0,0,0],smithArcIm:[0,0,0]})
            verify(marker.text.includes("fase no definida"))
            engine.signalsEmMap = Object.assign({},engine.signalsEmMap,{smithArcIm:[0,NaN,0]})
            verify(!marker.visible && !rfItem("signalPlot").visible)
        }
        function verifyVisibleRow(row) {
            tryVerify(function() {
                const y = row.mapToItem(host,0,0).y
                return row.visible && row.height > 0 && y >= 12 && y + row.height <= host.height - 11
            }, 1000, row.objectName + " must be inside the scroll viewport")
        }
        function test_table_uses_real_samples_and_selected_cursor() {
            compare(ui("Panel").returnLabel("S34L"),"a35–e35")
            compare(ui("Panel").returnLabel("B2S0R"),"II: f1–j1")
            compare(ui("Panel").returnLabel("GEN_GND"),"GEN_GND")
            mouseClick(ui("CursorB"))
            mouseClick(ui("Table"))
            tryCompare(ui("Row2"), "visible", true)
            waitForRendering(panel)
            verifyVisibleRow(ui("Row4"))
            compare(ui("Row2").cells, ["1 kHz","-3,000 dB","-45,000°"])
            mouseClick(ui("Row2"))
            compare(ui("Panel").cursorA, 1)
            compare(ui("Panel").cursorB, 2)
            verify(ui("Row2").active)
            ui("Row1").forceActiveFocus()
            keyClick(Qt.Key_Space)
            compare(ui("Panel").cursorB, 1)
            verify(ui("Row1").active)
            mouseClick(ui("Table"))
            waitForRendering(panel)
        }
        function test_fallback_and_narrow_dark() {
            engine.acBodeMap = Object.assign(engine.fixture(), {requestedBackend:"ngspice", fallbackReason:"DLL no disponible"})
            verify(ui("Status").text.includes("MNA") && !ui("Status").text.includes("ngspice"))
            verify(ui("Fallback").text.includes("DLL no disponible"))
            panel.darkTheme = true
            host.width = 348
            waitForRendering(panel)
            verify(ui("Plot").width <= host.width)
            for (const name of ["RunMna","TargetGDM","Overlay","Ppd","ReadA","Zoom"]) {
                const v = ui(name)
                verify(v.mapToItem(host, v.width, 0).x <= host.width, name)
            }
        }
    }
}
