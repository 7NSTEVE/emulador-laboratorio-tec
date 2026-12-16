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

    // Los tiempos VCD son ticks enteros, no píxeles ni fracciones del zoom.
    // No se presenta un instante si su representación en JS pierde precisión.
    readonly property var trace: bridgeRef && bridgeRef.hdlVcdMap ? bridgeRef.hdlVcdMap : ({})
    readonly property var channels: trace.channels || []
    readonly property real endTick: {
        const n = Number(trace.endTime !== undefined ? trace.endTime : trace.end_time)
        return Number.isSafeInteger(n) && n >= 0 ? n : -1
    }
    readonly property bool usableTrace: channels.length > 0 && trace.ok !== false && endTick >= 0
    readonly property int pageSize: 7
    property int firstChannel: 0
    readonly property int pageStart: Math.min(firstChannel, Math.max(0, Math.floor((channels.length - 1) / pageSize)) * pageSize)
    readonly property var shownChannels: channels.slice(pageStart, pageStart + pageSize)
    property real vcdZoom: 1
    property real panTick: 0
    readonly property real tickSpan: Math.max(1, Math.ceil(endTick / vcdZoom))
    readonly property real viewStart: Math.max(0, Math.min(panTick, endTick - tickSpan))
    readonly property real viewEnd: Math.min(endTick, viewStart + tickSpan)
    property real requestedT1: -1
    property real requestedT2: -1
    readonly property real t1: Math.max(0, Math.min(endTick, requestedT1 < 0 ? Math.round(endTick * 0.2) : requestedT1))
    readonly property real t2: Math.max(0, Math.min(endTick, requestedT2 < 0 ? Math.round(endTick * 0.7) : requestedT2))
    readonly property string consoleText: String(trace.consoleLog || trace.console_log || "").trim()
    readonly property color warningColor: darkTheme ? "#FFD28F" : "#874800"
    readonly property color unknownColor: darkTheme ? "#FF96AD" : "#9D174D"
    readonly property color highZColor: darkTheme ? "#D8BCFF" : "#6A259D"

    function formatTime(tick) {
        const m = /^(1|10|100)\s*(s|ms|us|ns|ps|fs)$/.exec(String(trace.timescale || "").trim())
        if (!m) return String(tick) + " ticks"
        // Multiplicar por diez o cien como texto, incluso para relojes largos.
        return (tick === 0 ? "0" : String(tick) + m[1].slice(1)) + " " + m[2]
    }
    function validUntil(ch) {
        if (!ch.truncated) return endTick
        const n = Number(ch.validUntil)
        return Number.isSafeInteger(n) && n >= 0 ? Math.min(n, endTick) : 0
    }
    function valueText(ch, raw) {
        const s = String(raw)
        if (ch.type === "real" || ch.type === "realtime") return s
        // Un parseInt del bus completo falsearía X/Z y redondearía más de 53 bits.
        if (ch.width <= 1 || !/^[01]+$/.test(s)) return s.toUpperCase()
        let hex = ""
        for (let i = 0; i < s.length; ) {
            const len = (s.length - i) % 4 || 4
            hex += parseInt(s.slice(i, i + len), 2).toString(16).toUpperCase()
            i += len
        }
        return "0x" + hex
    }
    function afterTick(changes, tick) {
        let lo = 0, hi = changes.length
        while (lo < hi) {
            const mid = Math.floor((lo + hi) / 2)
            if (Number(changes[mid].t) <= tick) lo = mid + 1
            else hi = mid
        }
        return lo
    }
    function reading(ch, tick) {
        if (tick < 0 || tick > endTick || (ch.truncated && tick >= validUntil(ch)))
            return "sin datos"
        const a = ch.changes || []
        const i = afterTick(a, tick) - 1
        return i < 0 ? "sin muestra" : valueText(ch, a[i].v)
    }
    function channelTitle(ch) {
        return String(ch.name || "Sin nombre") + (ch.range ? " " + ch.range : "")
    }
    function moveCursor(id, tick) {
        if (!usableTrace || !Number.isFinite(tick)) return
        const n = Math.max(0, Math.min(endTick, Math.round(tick)))
        if (id === 1) requestedT1 = n
        else requestedT2 = n
        if (n < viewStart || n > viewEnd) panTick = Math.max(0, n - Math.floor(tickSpan / 2))
    }
    function zoom(factor) {
        const center = Math.round((viewStart + viewEnd) / 2)
        vcdZoom = Math.max(1, Math.min(Math.max(1, endTick), vcdZoom * factor))
        panTick = Math.max(0, center - Math.floor(tickSpan / 2))
    }

    onShownChannelsChanged: if (vcdCanvas) vcdCanvas.requestPaint()
    onT1Changed: if (vcdCanvas) vcdCanvas.requestPaint()
    onT2Changed: if (vcdCanvas) vcdCanvas.requestPaint()
    onViewStartChanged: if (vcdCanvas) vcdCanvas.requestPaint()
    onViewEndChanged: if (vcdCanvas) vcdCanvas.requestPaint()
    onDarkThemeChanged: if (vcdCanvas) vcdCanvas.requestPaint()
    onTraceChanged: {
        firstChannel = 0
        panTick = 0
        vcdZoom = 1
        requestedT1 = requestedT2 = -1
    }

    // El testbench curricular debe producir product/done y estados de reloj:
    // el preset combinacional de 32 bits no cubre el multiplicador secuencial.
    readonly property var hdlPresets: ["suma", "multiplier", "multiplier_fsm", "multiplier_seq"]
    function sequentialBench(bits) {
        const hi = bits - 1
        const wide = 2 * bits - 1
        const a = bits === 5 ? 13 : 100000
        const b = bits === 5 ? 19 : 100000
        return [
            "\x60timescale 1ns / 1ns",
            "module ShiftProduct(input wire clk, input wire rst, input wire start,",
            "    input wire [" + hi + ":0] a, input wire [" + hi + ":0] b,",
            "    output reg [" + wide + ":0] product, output reg done);",
            "  reg [" + wide + ":0] partial; reg [" + wide + ":0] m;",
            "  reg [" + hi + ":0] q; reg [5:0] count; reg running;",
            "  always @(posedge clk or posedge rst) begin",
            "    if (rst) begin",
            "      partial <= 0; m <= 0; q <= 0; count <= 0;",
            "      running <= 0; done <= 0; product <= 0;",
            "    end else if (start && !running) begin",
            "      partial <= 0; m <= {" + bits + "'b0, a}; q <= b;",
            "      count <= 6'd" + bits + "; running <= 1; done <= 0;",
            "    end else if (running && count > 0) begin",
            "      if (q[0] == 1'b1) partial <= partial + m;",
            "      m <= m << 1; q <= q >> 1; count <= count - 1;",
            "    end else if (running && count == 0) begin",
            "      product <= partial; done <= 1; running <= 0;",
            "    end",
            "  end",
            "endmodule",
            "module tb;",
            "  reg clk; reg rst; reg start;",
            "  reg [" + hi + ":0] a; reg [" + hi + ":0] b;",
            "  wire [" + wide + ":0] product; wire done;",
            "  ShiftProduct dut(.clk(clk), .rst(rst), .start(start), .a(a), .b(b),",
            "                   .product(product), .done(done));",
            "  always #5 clk = ~clk;",
            "  initial begin",
            "    $dumpfile(\"producto.vcd\"); $dumpvars(0, tb);",
            "    clk = 0; rst = 1; start = 0; a = 0; b = 0;",
            "    #20; rst = 0; #10; a = " + a + "; b = " + b + ";",
            "    start = 1; #10; start = 0;",
            "    #" + ((bits + 2) * 10) + ";",
            "    $display(\"product=%d done=%d\", product, done); $finish;",
            "  end",
            "endmodule"
        ].join("\n")
    }
    function selectHdlPreset(name) {
        const i = hdlPresets.indexOf(name)
        if (i < 0 || !bridgeRef) return false
        hdlInit = true
        hdlPreset.currentIndex = i
        const src = i < 2 ? name : sequentialBench(i === 2 ? 5 : 32)
        const result = bridgeRef.verilogSimulate(src)
        return !!(result && result.ok)
    }

    component TickField: TextField {
        id: field
        required property int cursorNumber
        readonly property real tick: cursorNumber === 1 ? root.t1 : root.t2
        objectName: "vcdT" + cursorNumber
        Accessible.name: "Cursor T" + cursorNumber + " en pasos de " + (root.trace.timescale || "reloj")
        Layout.fillWidth: true
        Layout.preferredWidth: 80
        Layout.minimumWidth: 40
        implicitHeight: 30
        font.family: "Consolas"; font.pixelSize: 13
        color: root.fgMain
        text: String(tick)
        selectByMouse: true
        background: Rectangle {
            radius: 5; color: root.bgSub
            border.width: field.activeFocus ? 2 : 1
            border.color: field.activeFocus ? root.accentText : root.hairline
        }
        function commit() {
            if (/^\d+$/.test(text.trim()) && Number.isSafeInteger(Number(text)))
                root.moveCursor(cursorNumber, Number(text))
            text = Qt.binding(function() { return String(field.tick) })
        }
        onEditingFinished: commit()
        Keys.onUpPressed: root.moveCursor(cursorNumber, tick + 1)
        Keys.onDownPressed: root.moveCursor(cursorNumber, tick - 1)
    }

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
            border.color: parent.activeFocus ? root.accentText : parent.active ? root.accentBlue : root.hairline
            border.width: parent.activeFocus ? 2 : 1
        }
        contentItem: Label {
            text: parent.text; font: parent.font; opacity: parent.enabled ? 1 : 0.55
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
                    Accessible.name: "Programa RISC-V"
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
                    Accessible.name: "Editor de código RISC-V"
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
                    Accessible.name: "Punto de interrupción RISC-V"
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


            RowLayout {
                Layout.fillWidth: true; spacing: 5
                ComboBox {
                    id: hdlPreset
                    Layout.fillWidth: true; implicitHeight: 28
                    model: ["Suma", "Producto 32 × 32", "FSM 5 × 5", "FSM 32 × 32"]
                    objectName: "hdlPreset"; Accessible.name: "Ejemplo de Verilog"
                }
                FlatBtn {
                    text: "Simular"
                    active: true
                    onClicked: root.selectHdlPreset(root.hdlPresets[hdlPreset.currentIndex])
                }
                FlatBtn {
                    id: hdlCodeToggle
                    property bool openEditor: false
                    text: openEditor ? "Ocultar" : "Código"
                    active: openEditor
                    onClicked: openEditor = !openEditor
                }
                FlatBtn { objectName: "vcdZoomOut"; text: "−"; Accessible.name: "Alejar traza"; enabled: root.usableTrace && root.vcdZoom > 1; onClicked: root.zoom(0.5) }
                FlatBtn { objectName: "vcdZoomIn"; text: "+"; Accessible.name: "Ampliar traza"; enabled: root.usableTrace && root.tickSpan > 1; onClicked: root.zoom(2) }
            }
            ColumnLayout {
                visible: hdlCodeToggle.openEditor
                Layout.fillWidth: true; spacing: 4
                ScrollView {
                    Layout.fillWidth: true; Layout.preferredHeight: 96; clip: true
                    TextArea {
                        id: hdlCustomCode
                        objectName: "hdlCode"; Accessible.name: "Editor de código Verilog"
                        font.family: "Consolas"; font.pixelSize: 11; color: root.fgMain
                        text: "`timescale 1ns/1ps\nmodule tb;\n  reg a, b; wire y;\n  assign y = a ^ b;\n  initial begin a=0; b=0; #10; a=1; #10; b=1; #10; $finish; end\nendmodule\n"
                        background: Rectangle { radius: 6; color: root.darkTheme ? "#111B28" : "#F6F9FC"; border.color: root.hairline }
                    }
                }
                FlatBtn { text: "Simular código Verilog"; active: true; onClicked: if (bridgeRef) bridgeRef.verilogSimulate(hdlCustomCode.text) }
            }

            Label {
                objectName: "vcdTraceStatus"
                Layout.fillWidth: true; wrapMode: Text.WrapAnywhere; textFormat: Text.PlainText
                font.pixelSize: 12; font.weight: Font.Medium
                color: root.usableTrace ? root.fgMain : root.unknownColor
                text: {
                    const d = root.trace
                    if (d.ok === false) return "HDL/VCD · " + (d.error || "No se pudo calcular la traza.")
                    if (!root.channels.length) return "Sin señales. Simule un diseño o importe un archivo .vcd."
                    if (root.endTick < 0) return "Tiempo final ausente o fuera de la precisión del visor. No se dibuja la traza."
                    return (d.backend ? d.backend + " · " : "") + root.channels.length + " señales · " +
                           root.formatTime(root.endTick) + " · " + (d.timescale || "escala no declarada") + "/paso"
                }
            }
            Label {
                objectName: "vcdTruncation"
                Layout.fillWidth: true; wrapMode: Text.Wrap
                visible: root.usableTrace && !!root.trace.truncated
                font.pixelSize: 12; font.weight: Font.DemiBold; color: root.warningColor
                text: "Vista parcial. La zona rayada no tiene datos cargados; no representa un nivel estable."
            }
            RowLayout {
                Layout.fillWidth: true; spacing: 5
                visible: root.usableTrace
                FlatBtn {
                    objectName: "vcdPreviousPage"
                    text: "Anterior"; Accessible.name: "Señales anteriores"
                    enabled: root.pageStart > 0
                    onClicked: root.firstChannel = Math.max(0, root.pageStart - root.pageSize)
                }
                Label {
                    objectName: "vcdPage"
                    Layout.fillWidth: true; horizontalAlignment: Text.AlignHCenter
                    font.pixelSize: 12; color: root.fgMain; wrapMode: Text.Wrap
                    text: "Señales " + (root.pageStart + 1) + "–" +
                          (root.pageStart + root.shownChannels.length) + " de " + root.channels.length
                }
                FlatBtn {
                    objectName: "vcdNextPage"
                    text: "Siguiente"; Accessible.name: "Señales siguientes"
                    enabled: root.pageStart + root.pageSize < root.channels.length
                    onClicked: root.firstChannel = root.pageStart + root.pageSize
                }
            }
            Canvas {
                id: vcdCanvas
                objectName: "vcdCanvas"
                Layout.fillWidth: true
                Layout.preferredHeight: 28 + 30 * root.shownChannels.length
                visible: root.usableTrace && root.endTick > 0
                readonly property int labelWidth: 48
                readonly property real waveWidth: Math.max(1, width - labelWidth - 10)
                Accessible.role: Accessible.Graphic
                Accessible.name: "Ondas VCD. Valores y nombres de señal en la tabla de cursores."
                onWidthChanged: requestPaint()
                onHeightChanged: requestPaint()
                onVisibleChanged: if (visible) requestPaint()
                onPaint: {
                    const ctx = getContext("2d")
                    ctx.clearRect(0, 0, width, height)
                    ctx.fillStyle = root.darkTheme ? "#101925" : "#F6F9FC"
                    ctx.fillRect(0, 0, width, height)
                    if (!root.usableTrace || root.endTick <= 0) return
                    const start = root.viewStart, end = root.viewEnd, span = root.tickSpan
                    const left = labelWidth, scale = waveWidth / span
                    const chs = root.shownChannels
                    const padT = 19, rowH = 30
                    const timeX = function(t) { return left + (t - start) * scale }
                    const bitY = function(v, y) {
                        return v === "1" ? y - 10 : v === "0" ? y + 10 : v === "Z" ? y + 4 : y - 3
                    }
                    for (let r = 0; r < chs.length; ++r) {
                        const ch = chs[r], a = ch.changes || []
                        const limit = Math.min(root.validUntil(ch), end)
                        const y = padT + r * rowH + rowH / 2
                        ctx.fillStyle = root.fgMain
                        ctx.fillText("S" + (root.pageStart + r + 1), 4, y + 4)
                        ctx.strokeStyle = root.hairline; ctx.lineWidth = 1
                        ctx.beginPath(); ctx.moveTo(left, y + 14); ctx.lineTo(left + waveWidth, y + 14); ctx.stroke()
                        if (ch.truncated && limit < end) {
                            const cut = timeX(Math.max(start, limit))
                            ctx.save(); ctx.beginPath(); ctx.rect(cut, y - 13, left + waveWidth - cut, 26); ctx.clip()
                            ctx.strokeStyle = root.warningColor; ctx.globalAlpha = 0.65
                            for (let u = cut - 24; u < left + waveWidth; u += 8) {
                                ctx.beginPath(); ctx.moveTo(u, y + 13); ctx.lineTo(u + 26, y - 13); ctx.stroke()
                            }
                            ctx.restore()
                        }
                        for (let i = Math.max(0, root.afterTick(a, start) - 1); i < a.length; ++i) {
                            const t0 = Number(a[i].t)
                            if (t0 >= limit) break
                            const t1 = (i + 1 < a.length) ? Math.min(Number(a[i + 1].t), limit) : limit
                            const x0 = timeX(Math.max(t0, start)), x1 = timeX(t1)
                            const val = String(a[i].v).toUpperCase()
                            const bit = ch.width <= 1 && ch.type !== "real" && ch.type !== "realtime"
                            const unknown = val.indexOf("X") !== -1, highZ = val.indexOf("Z") !== -1
                            ctx.strokeStyle = unknown ? root.unknownColor : highZ ? root.highZColor :
                                              bit ? root.accentText : root.goodText
                            ctx.lineWidth = 1.6
                            if (bit) {
                                const yv = bitY(val, y)
                                if (i > 0 && t0 >= start) {
                                    ctx.beginPath(); ctx.moveTo(x0, bitY(String(a[i-1].v).toUpperCase(), y))
                                    ctx.lineTo(x0, yv); ctx.stroke()
                                }
                                if (highZ) ctx.setLineDash([4, 3])
                                ctx.beginPath(); ctx.moveTo(x0, yv); ctx.lineTo(x1, yv); ctx.stroke()
                                ctx.setLineDash([])
                                if ((unknown || highZ) && x1 - x0 >= 15) {
                                    ctx.fillStyle = unknown ? root.unknownColor : root.highZColor
                                    ctx.fillText(val, x0 + 3, highZ ? y : y + 9)
                                }
                            } else {
                                const wing = Math.min(3, (x1 - x0) / 2)
                                ctx.beginPath()
                                ctx.moveTo(x0, y); ctx.lineTo(x0 + wing, y - 10); ctx.lineTo(x1 - wing, y - 10)
                                ctx.lineTo(x1, y); ctx.lineTo(x1 - wing, y + 10); ctx.lineTo(x0 + wing, y + 10)
                                ctx.closePath(); ctx.stroke()
                                if (x1 - x0 > 23) {
                                    const label = root.valueText(ch, a[i].v)
                                    if (ctx.measureText(label).width + 10 < x1 - x0) {
                                        ctx.fillStyle = root.fgMain; ctx.fillText(label, x0 + 5, y + 4)
                                    }
                                }
                            }
                        }
                    }
                    const cursors = [root.t1, root.t2]
                    for (let j = 0; j < 2; ++j) {
                        const t = cursors[j]
                        if (t < start || t > end) continue
                        const x = timeX(t)
                        ctx.strokeStyle = ctx.fillStyle = j ? root.highZColor : root.warningColor
                        ctx.lineWidth = 1.2; ctx.setLineDash(j ? [6, 3] : [2, 2])
                        ctx.beginPath(); ctx.moveTo(x, padT); ctx.lineTo(x, height - 4); ctx.stroke()
                        ctx.setLineDash([])
                        ctx.fillText(j ? "T2" : "T1", j ? Math.min(width - 17, x + 2) : x - 15, 13)
                    }
                }
                MouseArea {
                    anchors.fill: parent
                    onClicked: (m) => {
                        if (m.x < vcdCanvas.labelWidth) return
                        const f = Math.min(1, (m.x - vcdCanvas.labelWidth) / vcdCanvas.waveWidth)
                        const t = root.viewStart + f * root.tickSpan
                        root.moveCursor(Math.abs(t - root.t1) <= Math.abs(t - root.t2) ? 1 : 2, t)
                    }
                }
            }
            RowLayout {
                Layout.fillWidth: true; spacing: 5
                visible: root.usableTrace && root.endTick > 0
                FlatBtn {
                    objectName: "vcdPanLeft"
                    text: "‹"; Accessible.name: "Retroceder media ventana"
                    enabled: root.viewStart > 0
                    onClicked: root.panTick = Math.max(0, root.viewStart - Math.ceil(root.tickSpan/2))
                }
                Label {
                    objectName: "vcdInterval"
                    Layout.fillWidth: true; wrapMode: Text.Wrap; horizontalAlignment: Text.AlignHCenter
                    text: root.formatTime(root.viewStart) + " – " + root.formatTime(root.viewEnd) +
                          " · " + (root.endTick / root.tickSpan).toFixed(1) + "×"
                    color: root.fgMain; font.pixelSize: 12
                }
                FlatBtn {
                    objectName: "vcdPanRight"
                    text: "›"; Accessible.name: "Avanzar media ventana"
                    enabled: root.viewEnd < root.endTick
                    onClicked: root.panTick = root.viewStart + Math.ceil(root.tickSpan/2)
                }
            }
            RowLayout {
                Layout.fillWidth: true; spacing: 6
                visible: root.usableTrace
                Label { text: "T1"; font.bold: true; color: root.warningColor }
                TickField { cursorNumber: 1 }
                Label { text: "T2"; font.bold: true; color: root.highZColor }
                TickField { cursorNumber: 2 }
                Label {
                    text: "pasos"; font.pixelSize: 12; color: root.fgMuted
                }
            }
            Label {
                objectName: "vcdDelta"
                Layout.fillWidth: true; wrapMode: Text.Wrap
                visible: root.usableTrace
                font.pixelSize: 12; font.weight: Font.DemiBold; color: root.fgMain
                text: "T1: " + root.formatTime(root.t1) + " · T2: " + root.formatTime(root.t2) +
                      " · Δt: " + root.formatTime(Math.abs(root.t2 - root.t1))
            }
            Label {
                Layout.fillWidth: true; wrapMode: Text.Wrap
                visible: root.usableTrace; color: root.fgMuted; font.pixelSize: 12
                text: "X: desconocido · Z: alta impedancia. ↑/↓: un paso por cursor."
            }
            Repeater {
                model: root.usableTrace ? root.shownChannels : []
                delegate: Label {
                    required property int index
                    required property var modelData
                    readonly property var ch: modelData
                    readonly property int ordinal: root.pageStart + index + 1
                    readonly property int loaded: (ch.changes || []).length
                    objectName: "vcdRow" + ordinal
                    Layout.fillWidth: true; Layout.minimumWidth: 0
                    textFormat: Text.PlainText; wrapMode: Text.WrapAnywhere
                    font.family: "Consolas"; font.pixelSize: 12
                    color: root.fgMain; padding: 5
                    background: Rectangle { color: index % 2 ? root.bgCard : root.bgSub; radius: 5 }
                    text: "S" + ordinal + " · " + root.channelTitle(ch) +
                          " · " + loaded + (ch.truncated ? "/" + ch.changeCount : "") + " cambios\n" +
                          "T1: " + root.reading(ch, root.t1) + "   T2: " + root.reading(ch, root.t2) +
                          (ch.truncated ? "\nSin datos desde " + root.formatTime(root.validUntil(ch)) : "")
                }
            }
            Label {
                objectName: "vcdConsole"
                Layout.fillWidth: true; Layout.minimumWidth: 0; wrapMode: Text.WrapAnywhere
                font.family: "Consolas"; font.pixelSize: 12; color: root.fgMain
                textFormat: Text.PlainText
                visible: text.length > 0
                text: [root.trace.source || root.trace.sourcePath || "", root.consoleText].filter(Boolean).join("\n")
            }
        }
    }
}
