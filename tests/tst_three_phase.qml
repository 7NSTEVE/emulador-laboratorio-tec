import QtQuick
import QtTest
import "../src/lab_3d/qml" as Lab

// UI contract only. Native observations are checked separately in
// test_mcp_server.py against the live Qt bridge, CLI and complex mesh oracle.
Item {
    id: host
    width: 448
    height: 768

    QtObject {
        id: observed
        property var acBodeMap: ({})
        property var signalsEmMap: ({})
        property var controlAnalysisMap: ({})
        property bool ngspiceAvailable: false
        property bool scopeBodeOverlay: false
        property int calls: 0
        property var args: []
        property bool singular: false
        signal analysisChanged()
        function v4SolveThreePhase(mode, vl, ra, xa, rb, xb, rc, xc) {
            calls++
            args = [mode, vl, ra, xa, rb, xb, rc, xc]
            if (singular) return { ok: false, error: "Estrella singular" }
            // Reference fixture: 120 V phase-neutral, 10/20/30 ohms.
            var delta = mode === "delta", open = mode === "Y_floating"
            var volts = open ? [82.3618302, 136.2545018, 149.9752046] :
                        delta ? [vl, vl, vl] : [120, 120, 120]
            var amps = open ? [8.236183, 6.812725, 4.999173] :
                       delta ? [24.979992, 27.495454, 15.099669] : [12, 6, 4]
            var p = open ? 2356.36363636 : delta ? 7920 : 2640
            return { ok: true, connection: mode, deltaLoad: delta, floatingNeutral: open,
                     vLineRmsV: vl, vPhaseRmsV: open ? null : (delta ? vl : 120),
                     vBranchARmsV: volts[0], vBranchBRmsV: volts[1], vBranchCRmsV: volts[2],
                     iLineA: amps[0], iLineB: amps[1], iLineC: amps[2],
                     neutralShiftRmsV: delta ? null : open ? 39.3332866 : 0,
                     neutralCurrentA: delta || open ? 0 : 7.21110255,
                     activePowerW: p, reactivePowerVar: 0, apparentPowerVA: p,
                     powerFactor: 1, unbalancePct: open ? 25.19224 : delta ? 32.96463 : 63.636364,
                     kclResidualA: open ? 1.25e-15 : 0 }
        }
    }
    Lab.TecAnalysisPanel {
        id: panel
        anchors.fill: parent
        bridgeRef: observed
        initialized: true
        activeTab: 3
    }
    TestCase {
        name: "ThreePhasePanel"
        when: windowShown
        function element(name) {
            var obj = findChild(panel, name)
            verify(obj !== null, name)
            return obj
        }
        function field(id) { return element("threePhase" + id) }
        function report() { return element("multiSolverResult").text }
        function execute() { mouseClick(element("multiSolverExecute")) }
        function init() {
            var selector = element("multiSolverSelector")
            var row = -1
            for (var n = 0; n < selector.count; ++n)
                if (selector.model[n].k === "three_phase") row = n
            verify(row >= 0)
            selector.currentIndex = row
            tryCompare(field("Panel"), "visible", true)
            field("Connection").currentIndex = 0
            field("Voltage").text = "207,84609690826525"
            field("RA").text = "10"; field("XA").text = "0"
            field("RB").text = "20"; field("XB").text = "0"
            field("RC").text = "30"; field("XC").text = "0"
            observed.calls = 0
            observed.singular = false
            panel.multiResult = ({})
            waitForRendering(panel)
        }
        function test_change_connection_keeps_loads() {
            execute()
            compare(observed.args, ["Y", 207.84609690826525, 10, 0, 20, 0, 30, 0])
            verify(report().includes("7,211103 A"))
            verify(report().includes("2640 W"))
            var mode = field("Connection")
            mode.forceActiveFocus()
            keyClick(Qt.Key_Down)
            tryCompare(mode, "currentIndex", 1)
            verify(!report().includes("2640 W"))
            execute()
            compare(observed.args, ["Y_floating", 207.84609690826525, 10, 0, 20, 0, 30, 0])
            verify(report().includes("82,36183 / 136,2545 / 149,9752"))
            verify(report().includes("0 A (abierto)"))
            verify(report().includes("39,33329 V"))
            verify(report().includes("2356,364 W"))
            verify(report().includes("1,250e-15 A"))
            mode.forceActiveFocus()
            keyClick(Qt.Key_Down)
            tryCompare(mode, "currentIndex", 2)
            execute()
            compare(observed.args[0], "delta")
            verify(report().includes("AB / BC / CA"))
            verify(report().includes("Neutro: no aplica"))
            verify(!report().includes("Corriente de neutro:"))
            verify(!report().includes("null"))
            verify(!report().includes("undefined"))
            compare(observed.calls, 3)
        }
        function test_net_power_factor_zero_and_undefined() {
            execute()
            verify(report().includes("FP neto: 1"))
            panel.multiResult = Object.assign({}, panel.multiResult, {
                activePowerW: 0, reactivePowerVar: 0, apparentPowerVA: 0,
                powerFactorDefined: false, powerFactor: null
            })
            verify(report().includes("FP neto: no definido"))
            verify(!report().includes("null"))
            panel.multiResult = Object.assign({}, panel.multiResult, {
                reactivePowerVar: -4320, apparentPowerVA: 4320,
                powerFactorDefined: true, powerFactor: 0
            })
            verify(report().includes("FP neto: 0"))
            verify(!report().includes("no definido"))
        }
        function test_input_and_return() {
            execute()
            var xa = field("XA")
            xa.forceActiveFocus()
            xa.selectAll()
            keyClick(Qt.Key_4)
            tryCompare(xa, "text", "4")
            verify(!report().includes("2640 W"))
            field("XB").text = "-3,2e-1"
            field("XC").text = "+1.75"
            field("RA").text = "0"
            field("Voltage").text = "4e2"
            keyClick(Qt.Key_Return)
            tryCompare(observed, "calls", 2)
            compare(observed.args, ["Y", 400, 0, 4, 20, -0.32, 30, 1.75])
        }
        function test_invalid_input_never_calls_solver() {
            var voltage = field("Voltage")
            for (var text of ["", "0", "-1", "1e500", "1e", "1,2.3"]) {
                voltage.text = text
                execute()
                verify(report().startsWith("Error:"), "V = " + text)
            }
            voltage.text = "208"
            field("RA").text = "-1"
            execute()
            verify(report().startsWith("Error:"))
            field("RA").text = "0"
            execute()
            verify(report().startsWith("Error:"))
            compare(observed.calls, 0)
        }
        function test_solver_error_replaces_previous_result() {
            execute()
            observed.singular = true
            execute()
            compare(observed.calls, 2)
            compare(report(), "Error: Estrella singular")
        }
    }
}
