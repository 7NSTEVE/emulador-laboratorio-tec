import QtQuick
import QtTest
import "../src/lab_3d/qml" as Lab

// Interactive UI click-through test for the 9 multi-architecture, VHDL/FPGA,
// and TEC BOM instrument/sensor entries in TecAnalysisPanel.qml (Análisis -> Avanzado).
Item {
    id: host
    width: 460
    height: 820

    QtObject {
        id: observed
        property var acBodeMap: ({})
        property var signalsEmMap: ({})
        property var controlAnalysisMap: ({})
        property bool ngspiceAvailable: false
        property bool scopeBodeOverlay: false
        property var history: []
        property bool forceError: false
        property real femResidual: 2e-13
        signal analysisChanged()

        function record(fn, args) {
            history = history.concat([{ fn: fn, args: args }])
        }
        function v4SolveEm3d(mode, er) {
            record("v4SolveEm3d", [mode, er])
            if (forceError) return { ok: false, error: "Sin convergencia P2" }
            return { ok: true, mode: "coax_3d_tet_p2", nodeCount: 1312, tetCount: 640, pcgIterations: 22,
                capacitanceNumericalF: 4.4562e-12, capacitanceAnalyticalF: 4.4562219943e-12,
                relErrorPct: 0.0005, residualNorm: femResidual }
        }
        function v4RunMcuMultiArch(arch, param) {
            record("v4RunMcuMultiArch", [arch, param])
            if (forceError) return { ok: false, error: "Fallo MCU " + arch }
            if (arch === "pic16f84a")
                return { ok: true, arch: arch, family: "PIC16", metrics: { wReg: 55, portB: 55 } }
            if (arch === "msp430g2553")
                return { ok: true, arch: arch, family: "MSP430", metrics: { r5Sum: 55, lpm0Entered: 1 } }
            if (arch === "8051")
                return { ok: true, arch: arch, family: "MCS-51", metrics: { acc: 110, port1: 55 } }
            if (arch === "mem_l1l2l3_vm")
                return { ok: true, arch: arch, family: "ComputerArchitecture", metrics: { l1HitRatePct: 68.5, l2HitRatePct: 72.0, l3Hits: 1200, roWriteFaultCaught: 1 } }
            return { ok: false, error: "Arquitectura desconocida" }
        }
        function v4RunVhdlFpga(mode, p1, p2, payload) {
            record("v4RunVhdlFpga", [mode, p1, p2, payload])
            if (forceError) return { ok: false, error: "Fallo FPGA " + mode }
            if (mode === "nexys4ddr")
                return { ok: true, mode: mode, device: "XC7A100T-1CSG324C", metrics: { switches16: p1, timingMet: 1 } }
            if (mode === "74ls384n")
                return { ok: true, mode: mode, device: "SN74LS384N", metrics: { product16: p1 * p2, isBoothMultiplierNotDff: 1 } }
            return { ok: false, error: "Modo FPGA desconocido" }
        }
        function v4SimulateVirtualInstrument(kind, p1, p2, p3) {
            record("v4SimulateVirtualInstrument", [kind, p1, p2, p3])
            if (forceError) return { ok: false, error: "Fallo instrumento " + kind }
            if (kind === "galvanometer")
                return { ok: true, instrument: kind, measurements: { galvCurrentMicroA: -11.281588 } }
            if (kind === "aneng_sz02")
                return { ok: true, instrument: kind, measurements: { countsMax: 9999, trueRms: 1 } }
            return { ok: false, error: "Instrumento desconocido" }
        }
        function v4SimulateSensor(kind, p1, p2, payload) {
            record("v4SimulateSensor", [kind, p1, p2, payload])
            if (forceError) return { ok: false, error: "Fallo sensor " + kind }
            if (kind === "mpx5050dp")
                return { ok: true, sensorKind: kind, metrics: { pressureKpa: p1, educationalOnly: 1, clinicallyValidated: 0 } }
            return { ok: false, error: "Sensor desconocido" }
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
        name: "MultiArchBomPanel"
        when: windowShown

        function element(name) {
            var obj = findChild(panel, name)
            verify(obj !== null, name)
            return obj
        }
        function report() { return element("multiSolverResult").text }
        function selectSolver(key) {
            var selector = element("multiSolverSelector")
            var row = -1
            for (var i = 0; i < selector.count; ++i) {
                if (selector.model[i].k === key) { row = i; break }
            }
            verify(row >= 0, "Solver encontrado en selector: " + key)
            selector.currentIndex = row
            compare(panel.multiSelectedKey, key)
            verify(report().indexOf("Seleccione un solver multidominio") >= 0, "Cambiar solver limpia resultado previo")
        }
        function execute() { mouseClick(element("multiSolverExecute")) }

        function init() {
            observed.history = []
            observed.forceError = false
            observed.femResidual = 2e-13
            panel.multiResult = ({})
            waitForRendering(panel)
        }

        function test_fem_p2_named_fixed_mesh_and_residual() {
            selectSolver("em3d_coax_p2")
            execute()
            compare(observed.history[0].fn, "v4SolveEm3d")
            compare(observed.history[0].args, ["fem_coax_p2", 4.4])
            verify(report().indexOf("malla fija") >= 0)
            verify(report().indexOf("4.4562 pF") >= 0)
            verify(report().indexOf("640 tetraedros") >= 0)
            observed.femResidual = 1e-6
            execute()
            verify(report().indexOf("no hay una solución FEM P2 convergente") >= 0)
            verify(report().indexOf(" pF") < 0)
            observed.forceError = true
            execute()
            verify(report().indexOf("Sin convergencia P2") >= 0)
        }

        function test_click_through_all_nine_new_solvers() {
            var cases = [
                { key: "mcu_pic16",    fn: "v4RunMcuMultiArch",          args: ["pic16f84a", 10],                       needle: "\"wReg\":55" },
                { key: "mcu_msp430",   fn: "v4RunMcuMultiArch",          args: ["msp430g2553", 10],                     needle: "\"lpm0Entered\":1" },
                { key: "mcu_8051",     fn: "v4RunMcuMultiArch",          args: ["8051", 10],                            needle: "\"acc\":110" },
                { key: "fpga_nexys4",  fn: "v4RunVhdlFpga",              args: ["nexys4ddr", 48, 5, "E3,J15,H17"],      needle: "XC7A100T" },
                { key: "ic_74ls384n",  fn: "v4RunVhdlFpga",              args: ["74ls384n", -25, 13, ""],               needle: "\"product16\":-325" },
                { key: "inst_galv",    fn: "v4SimulateVirtualInstrument",args: ["galvanometer", 1010.0, 100.0, 50.0],   needle: "-11.281588" },
                { key: "inst_sz02",    fn: "v4SimulateVirtualInstrument",args: ["aneng_sz02", 5.0, 100000.0, 2.0],      needle: "\"countsMax\":9999" },
                { key: "sens_mpx5050", fn: "v4SimulateSensor",           args: ["mpx5050dp", 16.0, 5.0, ""],            needle: "\"clinicallyValidated\":0" },
                { key: "mem_l1l2l3",   fn: "v4RunMcuMultiArch",          args: ["mem_l1l2l3_vm", 16],                   needle: "\"l3Hits\":1200" }
            ]
            for (var i = 0; i < cases.length; ++i) {
                var c = cases[i]
                selectSolver(c.key)
                execute()
                compare(observed.history.length, i + 1, "Llamada ejecutada para " + c.key)
                var last = observed.history[observed.history.length - 1]
                compare(last.fn, c.fn, "Metodo bridge para " + c.key)
                compare(last.args, c.args, "Argumentos bridge para " + c.key)
                verify(report().indexOf(c.needle) >= 0, "Salida QML contiene '" + c.needle + "' para " + c.key + ": " + report())
                verify(report().indexOf("Error:") < 0, "Sin error en " + c.key)
            }
        }

        function test_solver_error_rendering_and_recovery() {
            selectSolver("mcu_pic16")
            observed.forceError = true
            execute()
            compare(report(), "Error: Fallo MCU pic16f84a")
            observed.forceError = false
            execute()
            verify(report().indexOf("\"wReg\":55") >= 0)
        }
    }
}
