import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Extensión Digital / MCU Apple HIG: subvistas RISC-V (RV32IM + pipeline 5 etapas)
// y HDL / VCD (simulador Verilog RTL + trazador vectorial de ondas con zoom y cursores Δt).
Item {
    id: root
    property var bridgeRef
    property int subTab: 1 // 1 = RISC-V, 2 = HDL / VCD
    property bool darkTheme: false
    property color bgCard: "#FCFDFE"
    property color bgSub: "#EFF4F8"
    property color hairline: "#CFDBE6"
    property color fgMain: "#10263A"
    property color fgMuted: "#4A637B"
    property color accentBlue: "#075F91"
    property color accentText: "#075F91"
    property color goodText: "#006F58"

    property real vcdZoom: 1.0
    property real cursor1Frac: 0.2
    property real cursor2Frac: 0.7
    property bool riscvInit: false
    property bool hdlInit: false

    implicitHeight: activeCol.implicitHeight

    function ensureTabData() {
        if (!visible || !bridgeRef) return
        if (subTab === 1 && !riscvInit) {
            riscvInit = true
            if (!(bridgeRef.riscvStateMap && bridgeRef.riscvStateMap.ok)) {
                bridgeRef.riscvLoadProgram("fibonacci")
                bridgeRef.riscvRun(5000)
            }
        } else if (subTab === 2 && !hdlInit) {
            hdlInit = true
            if (!(bridgeRef.hdlVcdMap && bridgeRef.hdlVcdMap.channels && bridgeRef.hdlVcdMap.channels.length > 0)) {
                bridgeRef.verilogSimulate("suma")
            }
        }
    }

    onVisibleChanged: ensureTabData()
    onSubTabChanged: {
        ensureTabData()
        if (subTab === 2) vcdCanvas.requestPaint()
    }

    Connections {
        target: bridgeRef
        function onDigitalChanged() {
            if (root.visible && root.subTab === 1 && !rvCode.activeFocus && bridgeRef && bridgeRef.riscvStateMap && bridgeRef.riscvStateMap.source) {
                rvCode.text = bridgeRef.riscvStateMap.source
            }
            if (root.visible && root.subTab === 2) vcdCanvas.requestPaint()
        }
    }

    component FlatBtn: Button {
        property bool active: false
        implicitHeight: 27
        leftPadding: 9; rightPadding: 9
        font.pixelSize: 11
        font.weight: active ? Font.DemiBold : Font.Medium
        background: Rectangle {
            radius: 7
            color: parent.active ? root.accentBlue : (parent.hovered ? root.bgSub : root.bgCard)
            border.color: parent.active ? root.accentBlue : root.hairline
            border.width: 1
        }
        contentItem: Label {
            text: parent.text; font: parent.font
            color: parent.active ? "#FFFFFF" : root.fgMain
            horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter
        }
    }

    ColumnLayout {
        id: activeCol
        width: root.width
        spacing: 8

        // ====================================================================
        // SUBVISTA 1: RISC-V RV32IM + PIPELINE 5 ETAPAS + REGISTROS x0-x31
        // ====================================================================
        ColumnLayout {
            id: rvPanel
            visible: root.subTab === 1
            Layout.fillWidth: true; spacing: 8
            readonly property var rv: (root.visible && bridgeRef) ? bridgeRef.riscvStateMap : ({})

            RowLayout {
                Layout.fillWidth: true; spacing: 5
                ComboBox {
                    id: rvPreset
                    Layout.fillWidth: true; implicitHeight: 28
                    model: ["fibonacci", "factorial", "sum_array"]
                    onActivated: if (bridgeRef) { bridgeRef.riscvLoadProgram(currentText); rvCode.text = bridgeRef.riscvStateMap.source || "" }
                }
                FlatBtn { text: "Paso"; onClicked: if (bridgeRef) bridgeRef.riscvStep() }
                FlatBtn { text: "Ejecutar"; active: true; onClicked: if (bridgeRef) bridgeRef.riscvRun(50000) }
                FlatBtn { text: "Reiniciar"; onClicked: if (bridgeRef) bridgeRef.riscvReset() }
            }

            ScrollView {
                Layout.fillWidth: true; Layout.preferredHeight: 112
                clip: true
                TextArea {
                    id: rvCode
                    font.family: "Consolas"; font.pixelSize: 11
                    color: root.fgMain
                    text: rvPanel.rv.source || ""
                    background: Rectangle {
                        radius: 7; color: root.darkTheme ? "#111B28" : "#F6F9FC"
                        border.color: root.hairline; border.width: 1
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true; spacing: 6
                FlatBtn { text: "Ensamblar código"; onClicked: if (bridgeRef) bridgeRef.riscvLoadProgram(rvCode.text) }
                Label {
                    Layout.fillWidth: true; elide: Text.ElideRight
                    font.family: "Consolas"; font.pixelSize: 10; color: root.fgMuted
                    readonly property var r: rvPanel.rv
                    text: "PC=0x" + Number(r.pc || 0).toString(16) + " · Ciclos=" + (r.cycles || 0)
                          + " · " + (r.halted ? "HALT" : "ACTIVO")
                }
            }
            RowLayout {
                Layout.fillWidth: true; spacing: 5
                TextField {
                    id: rvBpField
                    Layout.fillWidth: true; implicitHeight: 26
                    font.family: "Consolas"; font.pixelSize: 11; color: root.fgMain
                    placeholderText: "Breakpoint (etiqueta o 0xPC)"
                    onAccepted: {
                        if (bridgeRef && text.trim().length > 0) {
                            bridgeRef.riscvAddBreakpoint(text.trim())
                            text = ""
                        }
                    }
                }
                FlatBtn { text: "+BP"; onClicked: rvBpField.accepted() }
                FlatBtn { text: "Limpiar BP"; onClicked: if (bridgeRef) bridgeRef.riscvClearBreakpoints() }
            }

            // Pipeline de 5 etapas (IF / ID / EX / MEM / WB)
            Rectangle { Layout.fillWidth: true; height: 1; color: root.hairline }
            Label {
                text: "Pipeline 5 etapas (RAW=" + (parent.rv.raw_forwards || 0)
                      + " · Stall=" + (parent.rv.load_use_stalls || 0)
                      + " · Flush=" + (parent.rv.branch_flushes || 0) + ")"
                font.pixelSize: 11; font.weight: Font.DemiBold; color: root.fgMain
            }
            RowLayout {
                Layout.fillWidth: true; spacing: 4
                readonly property var pipeHist: parent.rv.pipeline || []
                readonly property var lastStage: pipeHist.length > 0 ? pipeHist[pipeHist.length - 1] : ({})
                Repeater {
                    model: [
                        {st: "IF", val: parent.lastStage.IF || "NOP"},
                        {st: "ID", val: parent.lastStage.ID || "NOP"},
                        {st: "EX", val: parent.lastStage.EX || "NOP"},
                        {st: "MEM", val: parent.lastStage.MEM || "NOP"},
                        {st: "WB", val: parent.lastStage.WB || "NOP"}
                    ]
                    delegate: Rectangle {
                        Layout.fillWidth: true; height: 34; radius: 6
                        color: root.bgSub; border.color: root.hairline; border.width: 1
                        Column {
                            anchors.centerIn: parent; width: parent.width - 4
                            Label { text: modelData.st; font.family: "Consolas"; font.pixelSize: 9; font.bold: true; color: root.accentText; anchors.horizontalCenter: parent.horizontalCenter }
                            Label { text: modelData.val; width: parent.width; elide: Text.ElideRight; horizontalAlignment: Text.AlignHCenter; font.family: "Consolas"; font.pixelSize: 9; color: root.fgMain }
                        }
                    }
                }
            }

            // Banco de registros x0-x31 (4 columnas limpias)
            Rectangle { Layout.fillWidth: true; height: 1; color: root.hairline }
            Label { text: "Registros RV32IM (x0–x31)"; font.pixelSize: 11; font.weight: Font.DemiBold; color: root.fgMain }
            GridLayout {
                Layout.fillWidth: true; columns: 4; columnSpacing: 4; rowSpacing: 3
                readonly property var regs: parent.rv.registers || []
                Repeater {
                    model: parent.regs
                    delegate: Rectangle {
                        Layout.fillWidth: true; height: 22; radius: 4
                        color: (modelData.value !== 0) ? (root.darkTheme ? "#1C3246" : "#E5F1FA") : root.bgSub
                        border.color: root.hairline; border.width: 0.7
                        Label {
                            anchors.centerIn: parent
                            text: (modelData.abi || ("x" + index)) + "=" + modelData.value
                            font.family: "Consolas"; font.pixelSize: 10
                            color: (modelData.value !== 0) ? root.accentText : root.fgMuted
                        }
                    }
                }
            }

            Label {
                Layout.fillWidth: true; wrapMode: Text.Wrap
                font.family: "Consolas"; font.pixelSize: 11
                color: (parent.rv.error && parent.rv.error.length > 0) ? "#C9342D" : root.goodText
                text: (parent.rv.error && parent.rv.error.length > 0)
                    ? ("Error: " + parent.rv.error)
                    : ("Salida ecall: " + ((parent.rv.console && parent.rv.console.length > 0) ? parent.rv.console : "(sin salida)"))
            }
        }

        // ====================================================================
        // SUBVISTA 2: HDL / VERILOG RTL + TRAZADOR VECTORIAL VCD CON Δt
        // ====================================================================
        ColumnLayout {
            visible: root.subTab === 2
            Layout.fillWidth: true; spacing: 8
            readonly property var hdl: (root.visible && bridgeRef) ? bridgeRef.hdlVcdMap : ({})

            RowLayout {
                Layout.fillWidth: true; spacing: 5
                ComboBox {
                    id: hdlPreset
                    Layout.fillWidth: true; implicitHeight: 28
                    model: ["suma", "multiplier"]
                }
                FlatBtn {
                    text: "Simular"
                    active: true
                    onClicked: if (bridgeRef) bridgeRef.verilogSimulate(hdlPreset.currentText)
                }
                FlatBtn {
                    id: hdlCodeToggle
                    property bool openEditor: false
                    text: openEditor ? "Ocultar" : "Código"
                    active: openEditor
                    onClicked: openEditor = !openEditor
                }
                FlatBtn { text: "−"; onClicked: { root.vcdZoom = Math.max(1.0, root.vcdZoom / 1.5); vcdCanvas.requestPaint() } }
                FlatBtn { text: "+"; onClicked: { root.vcdZoom = Math.min(8.0, root.vcdZoom * 1.5); vcdCanvas.requestPaint() } }
            }
            ColumnLayout {
                visible: hdlCodeToggle.openEditor
                Layout.fillWidth: true; spacing: 4
                ScrollView {
                    Layout.fillWidth: true; Layout.preferredHeight: 96; clip: true
                    TextArea {
                        id: hdlCustomCode
                        font.family: "Consolas"; font.pixelSize: 11; color: root.fgMain
                        text: "`timescale 1ns/1ps\nmodule tb;\n  reg a, b; wire y;\n  assign y = a ^ b;\n  initial begin a=0; b=0; #10; a=1; #10; b=1; #10; $finish; end\nendmodule\n"
                        background: Rectangle { radius: 6; color: root.darkTheme ? "#111B28" : "#F6F9FC"; border.color: root.hairline }
                    }
                }
                FlatBtn { text: "Simular código Verilog"; active: true; onClicked: if (bridgeRef) bridgeRef.verilogSimulate(hdlCustomCode.text) }
            }

            Canvas {
                id: vcdCanvas
                Layout.fillWidth: true; Layout.preferredHeight: 225
                onPaint: {
                    var ctx = getContext("2d")
                    ctx.clearRect(0, 0, width, height)
                    ctx.fillStyle = root.darkTheme ? "#101925" : "#F6F9FC"
                    ctx.fillRect(0, 0, width, height)
                    ctx.strokeStyle = root.hairline; ctx.lineWidth = 1
                    ctx.strokeRect(0.5, 0.5, width - 1, height - 1)

                    var d = (bridgeRef && root.visible) ? bridgeRef.hdlVcdMap : ({})
                    var chs = d.channels || []
                    var endT = Math.max(1, Number(d.endTime || 1))
                    var viewT = endT / root.vcdZoom
                    if (chs.length === 0) {
                        ctx.fillStyle = root.fgMuted; ctx.font = "11px sans-serif"
                        ctx.fillText("Pulse Simular o importe un archivo .v / .vcd.", 14, height / 2)
                        return
                    }

                    var labelW = 72, padR = 10, padT = 10, padB = 22
                    var waveW = width - labelW - padR
                    var maxRows = Math.min(chs.length, 7)
                    var rowH = (height - padT - padB) / maxRows

                    for (var r = 0; r < maxRows; ++r) {
                        var ch = chs[r]
                        var yTop = padT + r * rowH + 4
                        var yBot = padT + (r + 1) * rowH - 5
                        var yMid = (yTop + yBot) * 0.5

                        ctx.fillStyle = root.fgMain; ctx.font = "10px Consolas"
                        var shortName = ch.name.length > 9 ? ch.name.slice(-9) : ch.name
                        ctx.fillText(shortName, 6, yMid + 3)

                        ctx.strokeStyle = root.darkTheme ? "#223246" : "#DCE6F0"
                        ctx.beginPath(); ctx.moveTo(labelW, yBot + 4); ctx.lineTo(labelW + waveW, yBot + 4); ctx.stroke()

                        var changes = ch.changes || []
                        ctx.strokeStyle = (ch.width > 1) ? (root.darkTheme ? "#58D6A3" : "#0F7A5B") : (root.darkTheme ? "#60B8FF" : "#075F91")
                        ctx.lineWidth = 1.6
                        for (var c = 0; c < changes.length; ++c) {
                            var t0 = Number(changes[c].t)
                            var t1 = (c + 1 < changes.length) ? Number(changes[c + 1].t) : endT
                            if (t0 > viewT) break
                            var x0 = labelW + (t0 / viewT) * waveW
                            var x1 = labelW + (Math.min(t1, viewT) / viewT) * waveW
                            var valStr = String(changes[c].v || "0")
                            if (ch.width <= 1) {
                                var yv = (valStr === "1") ? yTop : ((valStr === "0") ? yBot : yMid)
                                if (c > 0) {
                                    var prevVal = String(changes[c - 1].v || "0")
                                    var yPrev = (prevVal === "1") ? yTop : ((prevVal === "0") ? yBot : yMid)
                                    ctx.beginPath(); ctx.moveTo(x0, yPrev); ctx.lineTo(x0, yv); ctx.stroke()
                                }
                                ctx.beginPath(); ctx.moveTo(x0, yv); ctx.lineTo(x1, yv); ctx.stroke()
                            } else {
                                ctx.beginPath()
                                ctx.moveTo(x0, yMid); ctx.lineTo(Math.min(x0 + 3, x1), yTop); ctx.lineTo(Math.max(x0 + 3, x1 - 3), yTop)
                                ctx.lineTo(x1, yMid); ctx.lineTo(Math.max(x0 + 3, x1 - 3), yBot); ctx.lineTo(Math.min(x0 + 3, x1), yBot); ctx.closePath()
                                ctx.stroke()
                                if (x1 - x0 > 24) {
                                    var numVal = parseInt(valStr, 2)
                                    ctx.fillStyle = root.fgMain; ctx.font = "9px Consolas"
                                    ctx.fillText(isNaN(numVal) ? valStr.slice(0, 6) : ("0x" + numVal.toString(16)), x0 + 5, yMid + 3)
                                }
                            }
                        }
                    }

                    // Cursores T1 y T2
                    var cx1 = labelW + root.cursor1Frac * waveW
                    var cx2 = labelW + root.cursor2Frac * waveW
                    ctx.strokeStyle = root.darkTheme ? "#F0B65A" : "#B06008"
                    ctx.lineWidth = 1.2; ctx.setLineDash([3, 3])
                    ctx.beginPath(); ctx.moveTo(cx1, padT); ctx.lineTo(cx1, height - padB); ctx.stroke()
                    ctx.beginPath(); ctx.moveTo(cx2, padT); ctx.lineTo(cx2, height - padB); ctx.stroke()
                    ctx.setLineDash([])
                    ctx.fillStyle = root.fgMuted; ctx.font = "9px Consolas"
                    ctx.fillText("T1=" + (root.cursor1Frac * viewT).toFixed(1), cx1 + 2, height - 6)
                    ctx.fillText("T2=" + (root.cursor2Frac * viewT).toFixed(1), Math.min(cx2 + 2, width - 48), height - 6)
                }

                MouseArea {
                    anchors.fill: parent
                    onClicked: (m) => {
                        var f = Math.max(0.0, Math.min(1.0, (m.x - 72) / Math.max(1, vcdCanvas.width - 82)))
                        if (Math.abs(f - root.cursor1Frac) <= Math.abs(f - root.cursor2Frac)) root.cursor1Frac = f
                        else root.cursor2Frac = f
                        vcdCanvas.requestPaint()
                    }
                }
            }

            Label {
                Layout.fillWidth: true; wrapMode: Text.Wrap
                font.family: "Consolas"; font.pixelSize: 11; color: root.fgMain
                readonly property var d: parent.hdl
                readonly property real dtVal: Math.abs(root.cursor2Frac - root.cursor1Frac) * Math.max(1, Number(d.endTime || 1)) / root.vcdZoom
                text: "Escala: " + (d.timescale || "1ns") + " · Zoom " + root.vcdZoom.toFixed(1) + "× · Δt = " + dtVal.toFixed(1)
                      + (d.source ? ("\nOrigen: " + d.source) : "")
                      + (d.consoleLog ? ("\n" + d.consoleLog.trim()) : "")
            }
        }
    }
}
