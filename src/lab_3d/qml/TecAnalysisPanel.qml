import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs as FileDialogs

// Panel colapsable "Análisis" — Diseño Apple HIG (plano, divisor por línea fina,
// cero tarjetas anidadas, cero emojis, cero estética neón, tema claro y oscuro).
Rectangle {
    id: root
    property var bridgeRef
    property bool darkTheme: false
    property color bgCard: "#FCFDFE"
    property color bgSub: "#EFF4F8"
    property color hairline: "#CFDBE6"
    property color fgMain: "#10263A"
    property color fgMuted: "#4A637B"
    property color accentBlue: "#075F91"
    property color accentText: "#075F91"
    property color goodText: "#006F58"
    property color warnText: "#9C4904"
    property color alertText: "#B2322F"

    property int activeTab: 0 // 0=Bode/AC, 1=Control, 2=Señales & EM, 3=Multidominio
    property bool detachedMode: false
    signal focusVna3d()
    signal focusSa3d()
    signal detachRequested()
    property var multiResult: ({})
    property string multiSelectedKey: "em3d_fdtd"
    property string ctrlPlant: "mass_spring_damper"
    property string ctrlMode: "step"
    property bool ctrlUseCustom: false
    property bool ctrlCustomDirty: false
    property bool ctrlUseDiscrete: false
    readonly property bool ctrlDiscreteActive: ctrlUseCustom && ctrlUseDiscrete
    readonly property string ctrlDomain: ctrlDiscreteActive ? "G(z)" : "G(s)"
    readonly property real ctrlPeriod: {
        const s = ctrlSamplePeriod.text.trim().replace(",", ".")
        return /^[+]?(?:\d+\.?\d*|\.\d+)(?:[eE][+-]?\d+)?$/.test(s) ? Number(s) : NaN
    }
    readonly property bool ctrlPeriodValid: Number.isFinite(ctrlPeriod) && ctrlPeriod > 0
                                            && Number.isFinite(100 * ctrlPeriod)
    readonly property bool ctrlCoefficientsPresent: ctrlNumerator.text.trim().length > 0
                                                    && ctrlDenominator.text.trim().length > 0
    readonly property bool ctrlCustomReady: ctrlCoefficientsPresent && (!ctrlDiscreteActive || ctrlPeriodValid)
    property real pidKp: 12.0
    property real pidKi: 8.0
    property real pidKd: 2.5
    property string sigMode: "smith" // fft | am_dsb_sc | fm | qpsk | smith | smith_sweep | pv | ads1115_ppg
    property real smithR: 100.0
    property real smithX: 50.0
    property real smithLen: 0.25
    property real pvIrrad: 1000.0
    property real pvTemp: 25.0
    property real ppgBpm: 72.0
    property bool initialized: false

    radius: 13
    color: bgCard
    border.color: hairline
    border.width: 1

    readonly property color plotBg: darkTheme ? "#111B28" : "#F6F9FC"
    readonly property color plotGrid: darkTheme ? "#253549" : "#D9E4EE"
    readonly property color tracePrimary: darkTheme ? "#60B8FF" : "#075F91"
    readonly property color traceSecondary: darkTheme ? "#58D6A3" : "#0F7A5B"
    readonly property color traceWarn: darkTheme ? "#F0B65A" : "#B06008"

    function ensureActiveResult() {
        if (!visible || !bridgeRef) return
        // Opening another workspace must not run a hidden sweep, overwrite
        // imported data or reset a pinned comparison.
        if (activeTab === 0 && !bode.ac.sweepId) bode.sweep(false)
        else if (activeTab === 1 && !bridgeRef.controlAnalysisMap.mode && !ctrlUseCustom)
            runSelectedControl(false)
        else if (activeTab === 2 && !bridgeRef.signalsEmMap.mode) refreshSignalsTab()
    }
    function ensureInitialized() {
        if (!visible || !bridgeRef || initialized) return
        initialized = true
        ensureActiveResult()
    }
    function focusActiveTab() {
        const target = [bodeTab, controlTab, signalsTab, advancedTab][activeTab]
        if (target && target.visible) target.forceActiveFocus(Qt.TabFocusReason)
    }
    function refreshPracticeSweep() {
        // Activating the same card twice must preserve the user's cursors.
        if (!bridgeRef || (bode.ac.sweepId && !bode.stale)) return
        bode.sweep(bode.ac.requestedBackend === "ngspice")
    }
    function usePidValues(p) {
        if (!p || !Number.isFinite(p.kp) || !Number.isFinite(p.ki) || !Number.isFinite(p.kd)) return
        pidKp = p.kp
        pidKi = p.ki
        pidKd = p.kd
    }
    readonly property var suggestedPid: {
        if (ctrlUseCustom || !bridgeRef || !bridgeRef.curricularPlantsModel) return null
        const plants = bridgeRef.curricularPlantsModel
        for (let i = 0; i < plants.length; ++i)
            if (plants[i].id === ctrlPlant) return plants[i].suggestedPid
        return null
    }

    // Shared physical scale for like quantities. A secondary series never
    // gets its own silent normalization, and unrelated units get their own band.
    function traceRange(rows, count) {
        let lo = Infinity, hi = -Infinity
        if (count < 2) return null
        for (const row of rows) {
            if (!row || row.length !== count) return null
            for (const sample of row) {
                if (!Number.isFinite(sample)) return null
                lo = Math.min(lo, sample)
                hi = Math.max(hi, sample)
            }
        }
        if (!Number.isFinite(hi - lo)) return null
        if (hi === lo) { lo -= 1; hi += 1 }
        return {low:lo, high:hi}
    }
    function drawBand(ctx, w, y0, h, xs, rows, caption, domain, logX, phase) {
        if (!xs || w < 150 || h < 90) return
        const bounds = traceRange(rows, xs.length)
        if (!bounds) return
        const Xraw = x => logX ? Math.log10(x) : x
        const left = 59, right = w - 17, top = y0 + 24, bottom = y0 + h - 21
        const x0 = Xraw(xs[0]), x1 = Xraw(xs[xs.length - 1])
        if (!(Number.isFinite(x0) && Number.isFinite(x1) && x1 > x0)) return
        for (let j = 1; j < xs.length; ++j)
            if (!Number.isFinite(xs[j]) || !(xs[j] > xs[j-1])) return
        const tick = v => String(Number(v.toPrecision(3))).replace(".", ",")
        ctx.save()
        ctx.font = "11px sans-serif"; ctx.fillStyle = root.fgMain
        ctx.textAlign = "left"; ctx.fillText(caption, 6, y0 + 14)
        ctx.textAlign = "right"; ctx.fillText(domain, w - 8, y0 + 14)
        ctx.strokeStyle = root.plotGrid; ctx.lineWidth = 1; ctx.setLineDash([])
        for (let i = 0; i <= 2; ++i) {
            const y = top + (bottom-top) * i/2
            ctx.beginPath(); ctx.moveTo(left, y); ctx.lineTo(right, y); ctx.stroke()
            ctx.fillText(tick(bounds.high - (bounds.high-bounds.low)*i/2), left-5, y+4)
        }
        ctx.textAlign = "left"; ctx.fillText(tick(xs[0]), left, bottom+15)
        ctx.textAlign = "right"; ctx.fillText(tick(xs[xs.length-1]), right, bottom+15)
        ctx.textAlign = "center"
        ctx.fillText(tick(logX ? Math.pow(10,(x0+x1)/2) : (x0+x1)/2), (left+right)/2, bottom+15)
        rows.forEach((row,index) => {
            ctx.strokeStyle = index || phase ? root.traceSecondary : root.tracePrimary
            ctx.lineWidth = 1.8; ctx.setLineDash(index ? [5, 4] : [])
            ctx.beginPath()
            for (let j = 0; j < xs.length; ++j) {
                const x = left+(right-left)*(Xraw(xs[j])-x0)/(x1-x0)
                const y = bottom-(bottom-top)*(row[j]-bounds.low)/(bounds.high-bounds.low)
                if (j === 0 || (phase && Math.abs(row[j]-row[j-1]) > 180)) ctx.moveTo(x,y)
                else ctx.lineTo(x,y)
            }
            ctx.stroke()
        })
        ctx.restore()
    }

    function controlModeIssue(which) {
        if (!ctrlDiscreteActive) return ""
        if (which === "pid") return "El PID del laboratorio requiere una planta continua G(s)."
        if (which === "bode" || which === "nyquist") {
            if (!ctrlPeriodValid) return "Ingrese un Ts positivo y finito."
            // The bridge starts at 0.05 rad/s and requires a nonzero sweep.
            // Do not ask it to report points past Nyquist for very long Ts.
            if (Math.PI / ctrlPeriod * 0.999 < 0.05 * 1.01)
                return "Ts demasiado largo para este barrido bajo Nyquist. Use Escalón o un Ts menor."
        }
        return ""
    }

    function selectControlDomain(discrete) {
        if (ctrlUseDiscrete === discrete) return
        ctrlCustomDirty = true
        ctrlUseDiscrete = discrete
        if (discrete && ctrlMode === "pid") ctrlMode = "step"
    }

    function runSelectedControl(usePidTuning) {
        if (!bridgeRef || (ctrlUseCustom && !ctrlCustomReady) || controlModeIssue(ctrlMode)) return
        const num = ctrlUseCustom ? ctrlNumerator.text.trim() : ""
        // Reserve bare IDs for the selector. Explicit coefficient lists cannot
        // be mistaken for a curricular plant if the user types its ID.
        const numOrPlant = ctrlUseCustom ? (num.startsWith("[") ? num : "[" + num + "]") : ctrlPlant
        const den = ctrlUseCustom ? ctrlDenominator.text.trim() : ""
        const tune = ctrlMode === "pid" && (usePidTuning || ctrlUseCustom)
        if (ctrlUseCustom) ctrlCustomDirty = false
        const ts = ctrlDiscreteActive ? ctrlPeriod : 0
        const horizon = ctrlDiscreteActive ? 100 * ts : 0
        bridgeRef.runControlAnalysis(numOrPlant, den, ctrlMode,
                                     tune ? pidKp : 0, tune ? pidKi : 0, tune ? pidKd : 0, horizon, ts)
        // The bridge resolves classroom presets before simulation. Reflect
        // those actual gains even when the caller requested defaults (0,0,0).
        if (ctrlMode === "pid") usePidValues(bridgeRef.controlAnalysisMap.effectivePid)
    }

    function refreshSignalsTab() {
        if (!bridgeRef) return
        if (sigMode === "smith") {
            bridgeRef.runEmSmithAnalysis(50.0, smithR, smithX, smithLen, 300e6, 1.0, 0.0, true)
        } else if (sigMode === "smith_sweep") {
            signalPane.runSweep()
        } else if (sigMode === "pv") {
            bridgeRef.runPvSweep(pvIrrad, pvTemp)
        } else if (sigMode === "ads1115_ppg") {
            bridgeRef.runAds1115Ppg(ppgBpm, 0.06, 250.0)
        } else {
            bridgeRef.runSignalsAnalysis(sigMode, 0, 0, 0)
        }
    }

    onVisibleChanged: {
        if (visible) {
            ensureInitialized()
            bodeCanvas.requestPaint()
            ctrlCanvas.requestPaint()
            sigCanvas.requestPaint()
        }
    }
    onDarkThemeChanged: {
        if (visible) {
            bodeCanvas.requestPaint()
            ctrlCanvas.requestPaint()
            sigCanvas.requestPaint()
        }
    }

    Connections {
        target: bridgeRef
        function onAnalysisChanged() {
            if (!root.visible) return
            bodeCanvas.requestPaint()
            ctrlCanvas.requestPaint()
            sigCanvas.requestPaint()
        }
    }

    component AxisField: TextField {
        property string caption
        Accessible.name: caption
        Layout.fillWidth: true
        Layout.minimumWidth: 36
        Layout.preferredWidth: 100
        implicitHeight: 30
        font.family: "Consolas"
        font.pixelSize: 13
        color: root.fgMain
        selectByMouse: true
        background: Rectangle {
            radius: 5
            color: root.bgCard
            border.width: parent.activeFocus ? 2 : 1
            border.color: parent.activeFocus ? root.accentText : root.hairline
        }
    }

    component SegButton: Button {
        property bool active: false
        implicitHeight: 28
        leftPadding: 10; rightPadding: 10
        font.pixelSize: 11
        font.weight: active ? Font.DemiBold : Font.Medium
        background: Rectangle {
            radius: 6
            border.width: parent.activeFocus ? 2 : 0
            border.color: parent.active ? root.fgMain : root.accentText
            color: parent.active ? root.accentBlue : (parent.hovered ? root.bgCard : "transparent")
        }
        contentItem: Label {
            text: parent.text; font: parent.font
            color: parent.active ? "#FFFFFF" : root.fgMain
            horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter
        }
    }

    component FlatBtn: Button {
        property bool active: false
        opacity: enabled ? 1 : 0.55
        implicitHeight: 28
        leftPadding: 10; rightPadding: 10
        font.pixelSize: 11
        font.weight: active ? Font.DemiBold : Font.Medium
        background: Rectangle {
            radius: 7
            color: parent.active ? root.accentBlue : (parent.hovered ? root.bgSub : root.bgCard)
            border.color: parent.activeFocus ? root.accentText : (parent.active ? root.accentBlue : root.hairline)
            border.width: parent.activeFocus ? 2 : 1
        }
        contentItem: Label {
            text: parent.text; font: parent.font
            color: parent.active ? "#FFFFFF" : root.fgMain
            horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter
        }
    }

    // Both chart types expose their original data to keyboard and screen
    // readers. Render only one page at a time; never interpolate table cells.
    component SampleRows: ColumnLayout {
        id: sampleView
        required property string prefix
        required property int first
        required property int last
        required property int current
        required property var captions
        required property var formatSample
        property string cursorName: ""
        property var forms: []
        property int form: 0
        signal choose(int idx)
        property bool expanded: false
        readonly property int offset: first + 5 * Math.floor(Math.max(0,current-first)/5)
        readonly property int tail: Math.min(last,offset+4)
        Layout.fillWidth: true
        Layout.minimumWidth: 0
        spacing: 3
        onVisibleChanged: if (!visible) expanded = false
        function bringIntoView() {
            if (!visible) return
            const viewport = analysisScroll.contentItem
            const top = sampleView.mapToItem(viewport, 0, 0).y
            const bottom = sampleView.mapToItem(viewport, 0, height).y
            if (top < 0)
                viewport.contentY = Math.max(0,viewport.contentY + top - 3)
            else if (bottom > viewport.height)
                viewport.contentY = Math.max(0, Math.min(viewport.contentHeight - viewport.height,
                                                         viewport.contentY + bottom - viewport.height + 3))
        }
        onHeightChanged: if (expanded) Qt.callLater(bringIntoView)
        RowLayout {
            Layout.fillWidth: true; spacing: 4
            FlatBtn {
                objectName: sampleView.prefix + "Table"
                onActiveFocusChanged: if (activeFocus) Qt.callLater(sampleView.bringIntoView)
                text: (sampleView.expanded ? "▾ " : "▸ ") + "Muestras" + sampleView.cursorName
                active: sampleView.expanded
                Accessible.name: (active ? "Ocultar" : "Ver") + " tabla de muestras" + sampleView.cursorName
                Accessible.checkable: true; Accessible.checked: active
                onClicked: sampleView.expanded = !sampleView.expanded
            }
            Item { Layout.fillWidth: true }
            FlatBtn {
                objectName: sampleView.prefix + "Earlier"
                visible: sampleView.expanded
                text: "−5"; enabled: sampleView.offset > sampleView.first
                Accessible.name: "Cinco muestras atrás"
                onClicked: sampleView.choose(Math.max(sampleView.first,sampleView.current-5))
            }
            Label {
                visible: sampleView.expanded
                font.pixelSize: 11; color: root.fgMuted
                text: (sampleView.offset + 1) + "–" + (sampleView.tail + 1)
            }
            FlatBtn {
                objectName: sampleView.prefix + "Later"
                visible: sampleView.expanded
                text: "+5"; enabled: sampleView.tail < sampleView.last
                Accessible.name: "Cinco muestras adelante"
                onClicked: sampleView.choose(Math.min(sampleView.last,sampleView.current+5))
            }
        }
        RowLayout {
            visible: sampleView.expanded && sampleView.forms.length > 0
            Layout.fillWidth: true; spacing: 4
            Repeater {
                model: sampleView.forms
                FlatBtn {
                    required property int index
                    required property string modelData
                    objectName: sampleView.prefix + "Form" + index
                    text: modelData
                    Layout.fillWidth: true
                    active: sampleView.form === index
                    Accessible.name: "Formato de la tabla: " + text
                    Accessible.checkable: true; Accessible.checked: active
                    onClicked: sampleView.form = index
                }
            }
        }
        Repeater {
            model: sampleView.visible && sampleView.expanded
                   ? Math.max(0,sampleView.tail - sampleView.offset + 2) : 0
            FlatBtn {
                id: sampleRow
                required property int index
                readonly property int point: sampleView.offset + index - 1
                readonly property bool heading: index === 0
                readonly property var cells: heading ? sampleView.captions : sampleView.formatSample(point)
                text: cells.join(" · ")
                objectName: sampleView.prefix + (heading ? "Heading" : "Row" + point)
                onActiveFocusChanged: if (activeFocus) Qt.callLater(sampleView.bringIntoView)
                Layout.fillWidth: true; Layout.minimumWidth: 0
                implicitHeight: heading ? 20 : Math.max(28,contentItem.implicitHeight + 6)
                enabled: !heading; opacity: 1
                active: !heading && sampleView.current === point
                Accessible.ignored: heading
                Accessible.name: heading ? "" : "Muestra " + (point+1) + ": "
                    + sampleView.captions[0] + " " + cells[0] + ", "
                    + sampleView.captions[1] + " " + cells[1] + ", "
                    + sampleView.captions[2] + " " + cells[2]
                Accessible.checkable: !heading; Accessible.checked: active
                onClicked: sampleView.choose(point)
                contentItem: RowLayout {
                    spacing: 3
                    Repeater {
                        model: 3
                        Label {
                            required property int index
                            Layout.fillWidth: true; Layout.minimumWidth: 0; Layout.preferredWidth: 100
                            horizontalAlignment: index ? Text.AlignRight : Text.AlignLeft
                            wrapMode: Text.Wrap
                            color: sampleRow.active ? "#FFFFFF" : sampleRow.heading ? root.fgMuted : root.fgMain
                            font.pixelSize: sampleRow.heading ? 11 : 12
                            font.weight: sampleRow.active ? Font.DemiBold : Font.Normal
                            text: sampleRow.cells[index] || ""
                        }
                    }
                }
            }
        }
    }

    ScrollView {
        id: analysisScroll
        anchors.fill: parent
        anchors.margins: 12
        clip: true
        contentWidth: availableWidth

        ColumnLayout {
            width: Math.max(200, analysisScroll.availableWidth)
            spacing: 10

            // Cabecera limpia + control segmentado Apple HIG
            RowLayout {
                Layout.fillWidth: true
                Label {
                    text: "Análisis Científico"
                    font.pixelSize: 14; font.weight: Font.DemiBold; color: root.fgMain
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    elide: Text.ElideRight
                }
                Label {
                    text: activeTab === 0 ? "AC / Bode" : (activeTab === 1 ? "Control LTI" : (activeTab === 2 ? "DSP · EM · FV" : "Multidominio"))
                    font.pixelSize: 11; color: root.fgMuted
                    Layout.minimumWidth: 0
                    elide: Text.ElideRight
                }
                FlatBtn {
                    objectName: "btnDetachAnalysis"
                    visible: !root.detachedMode
                    text: "Desacoplar"
                    implicitHeight: 24
                    leftPadding: 7; rightPadding: 7
                    font.pixelSize: 10
                    onClicked: root.detachRequested()
                }
            }

            Rectangle {
                Layout.fillWidth: true; height: 34; radius: 8
                color: root.bgSub; border.color: root.hairline; border.width: 1
                RowLayout {
                    anchors.fill: parent; anchors.margins: 3; spacing: 3
                    SegButton { id: bodeTab; objectName: "analysisBodeTab"; Layout.fillWidth: true; text: "Bode / AC"; active: root.activeTab === 0; onClicked: { root.activeTab = 0; root.ensureActiveResult(); bodeCanvas.requestPaint() } }
                    SegButton { id: controlTab; objectName: "analysisControlTab"; Layout.fillWidth: true; text: "Control"; active: root.activeTab === 1; onClicked: { root.activeTab = 1; root.ensureActiveResult(); ctrlCanvas.requestPaint() } }
                    SegButton { id: signalsTab; objectName: "analysisSignalsTab"; Layout.fillWidth: true; text: "Señales"; active: root.activeTab === 2; onClicked: { root.activeTab = 2; root.ensureActiveResult(); sigCanvas.requestPaint() } }
                    SegButton { id: advancedTab; objectName: "analysisAdvancedTab"; Layout.fillWidth: true; text: "Avanzado"; active: root.activeTab === 3; onClicked: { root.activeTab = 3 } }
                }
            }

            Rectangle { Layout.fillWidth: true; height: 1; color: root.hairline }

            // ================================================================
            // SEGMENTO 0: BODE / AC SOBRE PROTOBOARD REAL
            // ================================================================
            ColumnLayout {
                id: bode
                Layout.minimumWidth: 0
                objectName: "bodePanel"
                visible: root.activeTab === 0
                Layout.fillWidth: true
                spacing: 6
                readonly property var ac: root.bridgeRef ? root.bridgeRef.acBodeMap || ({}) : ({})
                readonly property bool stale: ac.benchRevision !== undefined && root.bridgeRef
                    && String(ac.benchRevision) !== String(root.bridgeRef.schematicBenchRevision)
                readonly property bool liveFirmware: !!(root.bridgeRef && root.bridgeRef.firmwareLive)
                readonly property var samples: evaluate(ac)
                readonly property bool ready: !stale && samples.length > 1
                readonly property real firstHz: parse(bodeStart.text)
                readonly property real lastHz: parse(bodeStop.text)
                readonly property real density: parse(bodePpd.text)
                property string target: "AUTO"
                readonly property string inputIssue: {
                    if (!(firstHz >= 0.1 && firstHz <= 1e7)) return "Inicio: de 0,1 Hz a 10 MHz."
                    if (!(lastHz >= 10 * firstHz && lastHz <= 1e8)) return "Fin: al menos 10 veces el inicio y hasta 100 MHz."
                    if (!(Number.isInteger(density) && density >= 5 && density <= 100)) return "Use de 5 a 100 puntos enteros por década."
                    return ""
                }
                readonly property bool pending: ready && (target !== (ac.target || "AUTO")
                    || (ac.startHz !== undefined && (firstHz !== ac.startHz || lastHz !== ac.stopHz
                                                       || density !== ac.pointsPerDecade)))
                readonly property bool canRun: !!root.bridgeRef && !inputIssue
                readonly property bool overlay: !!(root.bridgeRef && root.bridgeRef.scopeBodeOverlay)
                readonly property bool ngEnabled: !!(root.bridgeRef && root.bridgeRef.ngspiceAvailable)
                property int cursorA: 0
                property int cursorB: 0
                property bool useB: false
                property int low: 0
                property int high: 0
                readonly property bool zoomed: ready && (low > 0 || high < samples.length - 1)
                readonly property bool canZoom: ready && cursorA !== cursorB
                    && (Math.min(cursorA, cursorB) !== low || Math.max(cursorA, cursorB) !== high)
                readonly property string runKey: String(ac.sweepId || "") + ":" + samples.length
                // Session-only reference. Never assign it to the bridge or to
                // the scope. A stale *current* result hides both traces.
                property var pinned: null
                property var passiveParts: []
                readonly property bool identified: ac.sweepId > 0 && !!ac.sourceId && !!ac.outputEndpoint
                    && !!ac.referenceNode && !!String(ac.benchRevision || "")
                    && (ac.backend === "ngspice" || ac.backend === "mna_ac")
                readonly property bool canPin: ready && !pending && !inputIssue && identified
                readonly property string compareIssue: {
                    if (!pinned) return ""
                    if (!ready || pending || inputIssue || pinned.id === ac.sweepId)
                        return "Repita el barrido para comparar."
                    if (!identified || pinned.source !== ac.sourceId || pinned.endpoint !== ac.outputEndpoint
                        || pinned.ground !== ac.referenceNode)
                        return "Sin comparación: cambió la fuente, la salida o el retorno."
                    const mismatch = "Sin comparación: use las mismas frecuencias."
                    if (pinned.rows.length !== samples.length) return mismatch
                    // Allow roundoff between MNA and ngspice, never resample.
                    for (let i = 0; i < samples.length; ++i)
                        if (Math.abs(samples[i].hz - pinned.rows[i].hz) > 1e-7 * pinned.rows[i].hz)
                            return mismatch
                    return ""
                }
                readonly property bool comparing: !!pinned && compareIssue.length === 0
                readonly property string comparison: {
                    if (!comparing) return ""
                    const i = useB ? cursorB : cursorA
                    const now = samples[i], ref = pinned.rows[i]
                    if (!now || !ref) return ""
                    const angle = now.deg - ref.deg
                    const principal = angle - 360 * Math.floor((angle + 180) / 360)
                    return (useB ? "B" : "A") + " · " + hz(now.hz) + " · actual − fija   "
                        + signed(now.db - ref.db) + " dB   " + signed(principal) + "°"
                }
                onRunKeyChanged: { resetCursors(); passiveParts = snapshotParts() }
                onReadyChanged: bodeCanvas.requestPaint()
                Component.onCompleted: { resetCursors(); passiveParts = snapshotParts() }

                function snapshotParts() {
                    const list = root.bridgeRef ? root.bridgeRef.compsList || [] : []
                    const items = []
                    for (const c of list) {
                        if (!["R", "C", "CP", "L"].includes(c.kind) || !Number.isFinite(c.nominal)) continue
                        items.push({id:c.id, kind:c.kind, nominal:c.nominal, pins:c.a + "–" + c.b})
                    }
                    return items
                }
                function nominalLabel(c) {
                    const scale = c.nominal > 0 ? Math.max(-4, Math.min(3, Math.floor(Math.log10(c.nominal) / 3))) : 0
                    const prefix = ["p","n","µ","m","","k","M","G"][scale + 4]
                    return String(Number((c.nominal / Math.pow(1000, scale)).toPrecision(6))).replace(".", ",")
                        + " " + prefix + (c.kind === "R" ? "Ω" : c.kind === "L" ? "H" : "F")
                }
                function changedParts() {
                    if (!comparing) return ""
                    const changes = []
                    for (const old of pinned.parts) {
                        const next = passiveParts.find(c => c.id === old.id && c.kind === old.kind)
                        if (!next) continue
                        if (old.nominal !== next.nominal)
                            changes.push(old.id + " nominal: " + nominalLabel(old) + " → " + nominalLabel(next))
                        if (old.pins !== next.pins)
                            changes.push(old.id + ": " + old.pins + " → " + next.pins)
                    }
                    return changes.slice(0,2).join(" · ") + (changes.length > 2 ? " · +" + (changes.length - 2) : "")
                }
                function pinCurve() {
                    if (pinned) { pinned = null; return }
                    if (!canPin) return
                    // evaluate() and snapshotParts() return fresh JS records,
                    // not live Qt list wrappers. New runs replace those lists.
                    pinned = {id:ac.sweepId, source:ac.sourceId, endpoint:ac.outputEndpoint,
                              ground:ac.referenceNode, rows:samples, parts:passiveParts,
                              label:"Fija #" + ac.sweepId + " · " + (ac.backend === "ngspice" ? "ngspice" : "MNA")
                                    + " · " + (ac.sourceId === "GEN_V" ? "GEN" : ac.sourceId === "PSU_CH1_V" ? "GPE CH1" : ac.sourceId)
                                    + " → " + (ac.outputLabel || ac.outputEndpoint) + " / " + returnLabel(ac.referenceNode)
                                    + " · rev. " + ac.benchRevision}
                }

                function parse(value) {
                    const s = value.trim().replace(",", ".")
                    return /^[+]?(?:\d+\.?\d*|\.\d+)(?:[eE][+-]?\d+)?$/.test(s) ? Number(s) : NaN
                }
                function evaluate(run) {
                    if (!run.ok) return []
                    const f = run.freqHz || [], m = run.magDb || [], p = run.phaseDeg || []
                    if (f.length < 2 || f.length !== m.length || f.length !== p.length
                        || (run.pointCount !== undefined && f.length !== run.pointCount)) return []
                    const rows = []
                    for (let j = 0; j < f.length; ++j) {
                        if (!Number.isFinite(f[j]) || f[j] <= 0 || (j && f[j] <= f[j - 1])
                            || !Number.isFinite(m[j]) || !Number.isFinite(p[j])) return []
                        rows.push({hz:f[j], x:Math.log10(f[j]), db:m[j], deg:p[j]})
                    }
                    return rows
                }
                function hz(v) {
                    const level = Math.abs(v) >= 1e6 ? 1e6 : Math.abs(v) >= 1e3 ? 1e3 : 1
                    return String(Number((v / level).toPrecision(6))).replace(".", ",")
                            + (level === 1e6 ? " MHz" : level === 1e3 ? " kHz" : " Hz")
                }
                function signed(v) {
                    return (v > 0.0005 ? "+" : "") + (Math.abs(v) < 0.0005 ? 0 : v).toFixed(3).replace(".", ",")
                }
                function returnLabel(raw) {
                    // Backend strips are zero-based; the board and probes show one-based holes.
                    const clip = /^(B2)?S([0-9]+)(L|R)$/.exec(raw || "")
                    if (!clip) return raw || "la referencia del banco"
                    const n = Number(clip[2])+1
                    return (clip[1] ? "II: " : "") + (clip[3] === "L" ? "a"+n+"–e"+n : "f"+n+"–j"+n)
                }
                function reading(which) {
                    if (!ready) return ""
                    const a = samples[cursorA], b = samples[cursorB]
                    if (!a || !b) return ""
                    if (which === 2) return hz(b.hz - a.hz) + "   " + signed(b.db - a.db) + " dB   " + signed(b.deg - a.deg) + "°"
                    const v = which === 1 ? b : a
                    return hz(v.hz) + "   " + signed(v.db) + " dB   " + signed(v.deg) + "°"
                }
                function sweep(ng) {
                    if (canRun && (!ng || ngEnabled))
                        root.bridgeRef.runBenchAcSweepAt(firstHz, lastHz, density, ng, target)
                }
                function fullRange() {
                    low = 0
                    high = Math.max(0, samples.length - 1)
                    bodeCanvas.requestPaint()
                }
                function resetCursors() {
                    fullRange()
                    cursorA = Math.round(high * 0.25)
                    cursorB = Math.round(high * 0.75)
                    useB = false
                }
                function moveTo(index) {
                    if (!ready) return
                    const i = Math.max(low, Math.min(index, high))
                    if (useB) cursorB = i
                    else cursorA = i
                }
                function nearest(x) {
                    // Snap to actual samples in logarithmic X, also on nonuniform sweeps.
                    let l = low, r = high
                    while (l + 1 < r) {
                        const mid = Math.floor((l + r) / 2)
                        if (samples[mid].x < x) l = mid
                        else r = mid
                    }
                    return Math.abs(samples[l].x - x) <= Math.abs(samples[r].x - x) ? l : r
                }

                GridLayout {
                    Layout.fillWidth: true; Layout.minimumWidth: 0
                    columns: 3
                    columnSpacing: 8; rowSpacing: 3
                    Label { text: "Inicio (Hz)"; Layout.minimumWidth: 0; Layout.fillWidth: true; wrapMode: Text.Wrap; color: root.fgMuted; font.pixelSize: 11 }
                    Label { text: "Fin (Hz)"; Layout.minimumWidth: 0; Layout.fillWidth: true; wrapMode: Text.Wrap; color: root.fgMuted; font.pixelSize: 11 }
                    Label { text: "Puntos/década"; Layout.minimumWidth: 0; Layout.fillWidth: true; wrapMode: Text.Wrap; color: root.fgMuted; font.pixelSize: 11 }
                    AxisField { id: bodeStart; onAccepted: bode.sweep(false); objectName: "bodeStartHz"; caption: "Inicio en hercios"; text: "10" }
                    AxisField { id: bodeStop; onAccepted: bode.sweep(false); objectName: "bodeStopHz"; caption: "Fin en hercios"; text: "1e6" }
                    AxisField { id: bodePpd; onAccepted: bode.sweep(false); objectName: "bodePpd"; caption: "Puntos por década"; text: "20" }
                }
                RowLayout {
                    Layout.fillWidth: true; Layout.minimumWidth: 0; spacing: 4
                    Label { text: "Salida"; color: root.fgMuted; font.pixelSize: 12; rightPadding: 4 }
                    Repeater {
                        model: ["AUTO", "CH1", "CH2", "GDM"]
                        FlatBtn {
                            required property string modelData
                            objectName: "bodeTarget" + modelData
                            Layout.fillWidth: true
                            text: modelData === "AUTO" ? "Auto" : modelData === "GDM" ? "GDM +" : modelData
                            active: bode.target === modelData
                            Accessible.name: "Nodo de salida: " + text
                            Accessible.checkable: true
                            Accessible.checked: active
                            onClicked: bode.target = modelData
                        }
                    }
                }
                RowLayout {
                    Layout.fillWidth: true; Layout.minimumWidth: 0
                    spacing: 5
                    FlatBtn {
                        objectName: "bodeRunMna"
                        Layout.fillWidth: true; implicitHeight: 34
                        text: "Barrido MNA"
                        active: enabled && (!bode.ready || bode.ac.backend !== "ngspice")
                        enabled: bode.canRun
                        onClicked: bode.sweep(false)
                    }
                    FlatBtn {
                        objectName: "bodeRunNgspice"
                        Layout.fillWidth: true; implicitHeight: 34
                        text: "ngspice .ac"
                        active: enabled && bode.ready && bode.ac.backend === "ngspice"
                        enabled: bode.canRun && bode.ngEnabled
                        Accessible.description: bode.ngEnabled ? "Ejecutar el barrido con ngspice" : "ngspice no está disponible"
                        onClicked: bode.sweep(true)
                    }
                    FlatBtn {
                        objectName: "bodeOverlay"
                        Layout.fillWidth: true; implicitHeight: 34
                        text: bode.overlay ? "Ocultar del GDS" : "Mostrar en GDS"
                        enabled: bode.overlay || (bode.ready && !bode.liveFirmware && !bode.pending)
                        Accessible.description: bode.liveFirmware ? "No disponible con firmware en vivo" : "Traza simulada sobre la pantalla del GDS"
                        onClicked: root.bridgeRef.setScopeBodeOverlay(!bode.overlay)
                    }
                }
                RowLayout {
                    Layout.fillWidth: true; spacing: 6
                    Label {
                        objectName: "bodeStatus"
                        Layout.fillWidth: true; Layout.minimumWidth: 0
                        font.pixelSize: 12
                        font.weight: Font.DemiBold
                        wrapMode: Text.Wrap
                        textFormat: Text.PlainText
                        color: bode.stale ? root.warnText : bode.ready ? root.fgMain : root.alertText
                        text: {
                            if (bode.stale) return "El circuito cambió. Repita el barrido."
                            if (!bode.ac.ok) return bode.ac.error || "Conecte una fuente y seleccione Barrido MNA."
                            if (!bode.ready) return "Datos incompletos o no válidos. Repita el barrido."
                            const from = bode.ac.sourceId === "GEN_V" ? "GEN" : bode.ac.sourceId === "PSU_CH1_V" ? "GPE CH1" : "CA"
                            const via = bode.ac.backend === "ngspice" ? "ngspice" : bode.ac.backend === "mna_ac" ? "MNA" : "Sin identificar"
                            const node = bode.ac.target === "AUTO" ? bode.ac.resolvedTarget : bode.ac.target
                            const at = node ? node + " " : ""
                            return "H(f): " + from + " → " + at + (bode.ac.outputLabel || "salida")
                                + "   ·   " + via + "   ·   " + bode.samples.length + " muestras"
                        }
                    }
                    FlatBtn {
                        objectName: "bodePin"
                        text: bode.pinned ? "Quitar fija" : "Fijar curva"
                        enabled: !!bode.pinned || bode.canPin
                        Accessible.description: bode.pinned ? "Solo quita la curva de referencia."
                            : "Conserva este barrido en memoria para compararlo con el siguiente."
                        onClicked: bode.pinCurve()
                    }
                }
                Label {
                    objectName: "bodePinnedLegend"
                    Layout.fillWidth: true; Layout.minimumWidth: 0
                    visible: !!bode.pinned
                    text: bode.pinned ? bode.pinned.label : ""
                    color: root.fgMuted; font.pixelSize: 11; wrapMode: Text.Wrap; textFormat: Text.PlainText
                }
                Label {
                    objectName: "bodePinnedChanges"
                    Layout.fillWidth: true; Layout.minimumWidth: 0
                    visible: text.length > 0; text: bode.changedParts()
                    color: root.fgMain; font.pixelSize: 11; wrapMode: Text.Wrap; textFormat: Text.PlainText
                }
                Label {
                    objectName: "bodePinnedDelta"
                    Layout.fillWidth: true; Layout.minimumWidth: 0
                    visible: text.length > 0; text: bode.comparison || bode.compareIssue
                    color: bode.comparing ? root.fgMain : root.fgMuted
                    font.pixelSize: 12; font.weight: Font.DemiBold; wrapMode: Text.Wrap
                    Accessible.description: "Diferencia de fase entre −180° y 180° a la misma frecuencia."
                }
                Label {
                    objectName: "bodeInputIssue"
                    Layout.fillWidth: true
                    font.pixelSize: 12; color: root.warnText
                    visible: text.length > 0
                    wrapMode: Text.Wrap
                    text: bode.inputIssue || (bode.pending ? "Cambios sin aplicar. Se muestra el último barrido." : "")
                }
                Label {
                    objectName: "bodeFallback"
                    Layout.fillWidth: true
                    font.pixelSize: 12; color: root.warnText
                    visible: text.length > 0
                    wrapMode: Text.Wrap
                    textFormat: Text.PlainText
                    text: !bode.stale && bode.ac.fallbackReason
                        ? (bode.ready ? "Se usó MNA. ngspice: " : "ngspice: ") + bode.ac.fallbackReason : ""
                }
                Canvas {
                    id: bodeCanvas
                    objectName: "bodePlot"
                    Layout.fillWidth: true
                    Layout.preferredHeight: Math.max(242, Math.min(286, root.height * .36))
                    visible: bode.ready
                    activeFocusOnTab: visible || activeFocus
                    Accessible.role: Accessible.Chart
                    Accessible.name: "Ganancia en decibelios y fase en grados sobre frecuencia logarítmica"
                    Accessible.description: "Seleccione A o B, flechas para mover, Inicio o Fin para extremos. "
                        + bode.reading(bode.useB ? 1 : 0) + ". " + bode.comparison
                    readonly property real padX: 52
                    readonly property real span: Math.max(1, width - padX - 18)
                    readonly property int subdivisionsPerDecade: 3
                    onActiveFocusChanged: requestPaint()
                    onWidthChanged: requestPaint()
                    onHeightChanged: requestPaint()
                    onVisibleChanged: if (visible) requestPaint()
                    Connections {
                        target: bode
                        function onCursorAChanged() { bodeCanvas.requestPaint() }
                        function onCursorBChanged() { bodeCanvas.requestPaint() }
                        function onUseBChanged() { bodeCanvas.requestPaint() }
                        function onSamplesChanged() { bodeCanvas.requestPaint() }
                        function onComparingChanged() { bodeCanvas.requestPaint() }
                    }
                    Keys.onPressed: event => {
                        if (!bode.ready) return
                        const index = bode.useB ? bode.cursorB : bode.cursorA
                        const stride = event.modifiers & Qt.ControlModifier ? 10 : 1
                        if (event.key === Qt.Key_Left) bode.moveTo(index - stride)
                        else if (event.key === Qt.Key_Right) bode.moveTo(index + stride)
                        else if (event.key === Qt.Key_Home) bode.moveTo(bode.low)
                        else if (event.key === Qt.Key_End) bode.moveTo(bode.high)
                        else if (event.key === Qt.Key_A) bode.useB = false
                        else if (event.key === Qt.Key_B) bode.useB = true
                        else if (event.key === Qt.Key_Escape && bode.zoomed) bode.fullRange()
                        else return
                        event.accepted = true
                    }
                    MouseArea {
                        anchors.fill: parent
                        enabled: bode.ready
                        cursorShape: Qt.CrossCursor
                        preventStealing: true
                        function selectPoint(xPos) {
                            if (!bode.ready) return
                            const x0 = bode.samples[bode.low].x, x1 = bode.samples[bode.high].x
                            bode.moveTo(bode.nearest(x0 + (xPos - bodeCanvas.padX) / bodeCanvas.span * (x1 - x0)))
                        }
                        onPressed: mouse => {
                            bodeCanvas.forceActiveFocus()
                            if (mouse.modifiers & Qt.ShiftModifier) bode.useB = true
                            selectPoint(mouse.x)
                        }
                        onPositionChanged: mouse => { if (pressed) selectPoint(mouse.x) }
                    }
                    onPaint: {
                        const ctx = getContext("2d")
                        ctx.clearRect(0, 0, width, height)
                        const data = bode.samples, lo = bode.low, hi = bode.high
                        if (!bode.ready || !data[hi] || hi <= lo) return
                        const reference = bode.comparing ? bode.pinned.rows : null
                        const xMin = data[lo].x, xMax = data[hi].x
                        const paneHeight = (height - 76) / 2
                        function X(x) { return padX + (x - xMin) * span / (xMax - xMin) }
                        function line(x1, y1, x2, y2, color, weight) {
                            ctx.strokeStyle = color; ctx.lineWidth = weight
                            ctx.beginPath(); ctx.moveTo(x1, y1); ctx.lineTo(x2, y2); ctx.stroke()
                        }
                        function label(x, y, s, align, color) {
                            ctx.textAlign = align; ctx.fillStyle = color
                            ctx.fillText(s, x, y)
                        }
                        function pane(key, top, caption, color) {
                            let min = Infinity, max = -Infinity
                            for (let i = lo; i <= hi; ++i) {
                                min = Math.min(min, data[i][key]); max = Math.max(max, data[i][key])
                                if (reference) {
                                    min = Math.min(min, reference[i][key]); max = Math.max(max, reference[i][key])
                                }
                            }
                            // Dynamic independent axes, also for a flat response.
                            const padding = Math.max(key === "db" ? 0.25 : 1, (max - min) * 0.09)
                            min -= padding; max += padding
                            function Y(v) { return top + paneHeight * (max - v) / (max - min) }
                            label(8, top - 8, caption, "left", color)
                            for (let tick = 0; tick <= 2; ++tick) {
                                const val = max - tick * (max - min) / 2, y = Y(val)
                                line(padX, y, padX + span, y, root.plotGrid, 1)
                                label(padX - 5, y + 4, val.toFixed(max - min < 2 ? 2 : 1).replace(".", ","), "right", root.fgMuted)
                            }
                            // Full-height major ticks and subtle 2/3/5 marks
                            // expose the logarithmic grid without visual clutter.
                            for (let d = Math.floor(xMin); d <= Math.floor(xMax); ++d) {
                                if (d >= xMin) line(X(d), top, X(d), top + paneHeight, root.plotGrid, 1)
                                if (span / (xMax-xMin) >= 34) {
                                    for (const multiplier of [2,3,5]) {
                                        const tick = d + Math.log10(multiplier)
                                        if (tick > xMin && tick < xMax)
                                            line(X(tick), top, X(tick), top + paneHeight, root.plotGrid, .55)
                                    }
                                }
                            }
                            if (bode.ac.cutoffMinus3DbHz > 0) {
                                const fc = X(Math.log10(bode.ac.cutoffMinus3DbHz))
                                if (fc >= padX && fc <= padX + span) {
                                    ctx.setLineDash([2, 3])
                                    line(fc, top, fc, top + paneHeight, root.traceWarn, 1.5)
                                    ctx.setLineDash([])
                                }
                            }
                            function trace(rows, fixed) {
                                ctx.strokeStyle = fixed ? root.fgMuted : color
                                ctx.lineWidth = fixed ? 1.65 : 2
                                ctx.setLineDash(fixed ? [6, 4] : [])
                                ctx.beginPath()
                                for (let k = lo; k <= hi; ++k) {
                                    const x = X(data[k].x), y = Y(rows[k][key])
                                    if (k === lo || (key === "deg" && Math.abs(rows[k].deg - rows[k-1].deg) > 180))
                                        ctx.moveTo(x, y)
                                    else ctx.lineTo(x, y)
                                }
                                ctx.stroke()
                                ctx.setLineDash([])
                            }
                            trace(data, false)
                            if (reference) {
                                trace(reference, true)
                                if (key === "deg") {
                                    const y = top - 12
                                    line(width - 125, y, width - 104, y, color, 2)
                                    label(width - 99, y + 4, "actual", "left", root.fgMain)
                                    ctx.setLineDash([6, 4])
                                    line(width - 58, y, width - 34, y, root.fgMuted, 1.65)
                                    ctx.setLineDash([])
                                    label(width - 29, y + 4, "fija", "left", root.fgMain)
                                }
                            }
                            function cursor(isB) {
                                const sample = data[isB ? bode.cursorB : bode.cursorA]
                                if (!sample) return
                                const sx = X(sample.x), sy = Y(sample[key])
                                const ink = isB === bode.useB ? root.fgMain : root.fgMuted
                                if (isB) ctx.setLineDash([4, 3])
                                line(sx, top, sx, top + paneHeight, ink, isB === bode.useB ? 1.6 : 1)
                                ctx.setLineDash([])
                                ctx.strokeStyle = ink; ctx.lineWidth = 1.6; ctx.fillStyle = root.plotBg
                                ctx.beginPath()
                                if (isB) ctx.rect(sx - 3.5, sy - 3.5, 7, 7)
                                else ctx.arc(sx, sy, 4, 0, 2 * Math.PI)
                                ctx.fill(); ctx.stroke()
                            }
                            cursor(!bode.useB); cursor(bode.useB)
                            if (key === "db") {
                                const xa = X(data[bode.cursorA].x), xb = X(data[bode.cursorB].x)
                                function badge(mark, x, y, selected) {
                                    const left = Math.max(padX, Math.min(padX + span - 17, x - 8))
                                    ctx.fillStyle = root.plotBg; ctx.fillRect(left, y, 17, 15)
                                    ctx.strokeStyle = selected ? root.accentText : root.fgMuted
                                    ctx.lineWidth = selected ? 1.5 : 1
                                    ctx.strokeRect(left + .5, y + .5, 16, 14)
                                    label(left + 8.5, y + 11, mark, "center", root.fgMain)
                                }
                                badge("A", xa, top + 3, !bode.useB)
                                badge("B", xb, top + (Math.abs(xa-xb)<21 ? 20 : 3), bode.useB)
                            }
                        }
                        ctx.fillStyle = root.plotBg; ctx.fillRect(0, 0, width, height)
                        ctx.strokeStyle = activeFocus ? root.accentText : root.hairline
                        ctx.lineWidth = activeFocus ? 2 : 1
                        ctx.strokeRect(1, 1, width - 2, height - 2)
                        ctx.font = "11px sans-serif"
                        pane("db", 24, "Ganancia (dB)", root.tracePrimary)
                        pane("deg", 52 + paneHeight, "Fase (°)", root.traceSecondary)
                        label(width - 10, 16, "Frecuencia · log" + (bode.zoomed ? "  /  A–B" : ""), "right", root.fgMuted)
                        label(padX, height - 7, bode.hz(data[lo].hz), "left", root.fgMain)
                        label(padX + span, height - 7, bode.hz(data[hi].hz), "right", root.fgMain)
                        let lastX = padX
                        for (let power = Math.ceil(xMin); power < xMax; ++power) {
                            const xp = X(power)
                            if (xp - lastX > 48 && padX + span - xp > 48) {
                                label(xp, height - 7, bode.hz(Math.pow(10, power)), "center", root.fgMuted)
                                lastX = xp
                            }
                        }
                    }
                }
                ColumnLayout {
                    visible: bode.ready
                    Layout.fillWidth: true; spacing: 3
                    Repeater {
                        model: ["A", "B", "B−A"]
                        RowLayout {
                            id: cursorRow
                            required property string modelData
                            required property int index
                            Layout.fillWidth: true; spacing: 6
                            FlatBtn {
                                objectName: "bodeCursor" + cursorRow.modelData
                                visible: cursorRow.index < 2
                                Layout.preferredWidth: 48
                                active: bode.useB === (cursorRow.index === 1)
                                text: cursorRow.index ? "B □" : "A ○"
                                Accessible.name: "Mover cursor " + cursorRow.modelData
                                Accessible.checkable: true
                                Accessible.checked: active
                                onClicked: {
                                    bode.useB = cursorRow.index === 1
                                    bodeCanvas.forceActiveFocus()
                                }
                            }
                            Label {
                                Layout.preferredWidth: 48
                                visible: cursorRow.index === 2
                                text: "B−A"; color: root.fgMain
                                font.weight: Font.DemiBold
                                horizontalAlignment: Text.AlignHCenter
                            }
                            Label {
                                objectName: cursorRow.index === 2 ? "bodeDelta" : "bodeRead" + cursorRow.modelData
                                Layout.fillWidth: true; Layout.minimumWidth: 0
                                font.family: "Consolas"; font.pixelSize: 13
                                horizontalAlignment: Text.AlignRight
                                wrapMode: Text.Wrap
                                color: root.fgMain
                                text: bode.reading(cursorRow.index)
                                Accessible.name: cursorRow.modelData + ": " + text
                            }
                        }
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        FlatBtn {
                            objectName: "bodeZoom"; text: "Ampliar A–B"
                            enabled: bode.canZoom
                            onClicked: {
                                bode.low = Math.min(bode.cursorA, bode.cursorB)
                                bode.high = Math.max(bode.cursorA, bode.cursorB)
                                bodeCanvas.requestPaint()
                            }
                        }
                        FlatBtn {
                            objectName: "bodeFull"; text: "Ver todo"
                            enabled: bode.zoomed
                            onClicked: bode.fullRange()
                        }
                        Label {
                            Layout.fillWidth: true; Layout.minimumWidth: 0
                            horizontalAlignment: Text.AlignRight; wrapMode: Text.Wrap
                            color: root.fgMuted; font.pixelSize: 11
                            text: "Arrastre o use ← →. Mayús + clic: B."
                        }
                    }
                    SampleRows {
                        prefix: "bode"; cursorName: bode.useB ? " · B" : " · A"
                        first: bode.low; last: bode.high
                        current: bode.useB ? bode.cursorB : bode.cursorA
                        captions: ["Frecuencia", "Ganancia", "Fase"]
                        formatSample: i => {
                            const v = bode.ready ? bode.samples[i] : null
                            return v ? [bode.hz(v.hz),bode.signed(v.db) + " dB",bode.signed(v.deg) + "°"] : []
                        }
                        onChoose: idx => bode.moveTo(idx)
                    }
                    Label {
                        objectName: "bodeMetrics"
                        Layout.fillWidth: true; wrapMode: Text.Wrap
                        font.pixelSize: 12; color: root.fgMain
                        text: !bode.ready ? "" : "Corte estimado (−3 dB respecto al máximo muestreado): " + (bode.ac.cutoffMinus3DbHz > 0 ? bode.hz(bode.ac.cutoffMinus3DbHz) : "—")
                             + "    Pico muestreado: " + (bode.ac.resonanceHz > 0 ? bode.hz(bode.ac.resonanceHz) : "—")
                             + "    Q: " + (bode.ac.qualityFactorQ > 0 ? bode.ac.qualityFactorQ.toFixed(2).replace(".", ",") : "—")
                    }
                    Label {
                        Layout.fillWidth: true; wrapMode: Text.Wrap
                        font.pixelSize: 11; color: root.fgMuted
                        textFormat: Text.PlainText
                        objectName: "bodeReference"
                        text: !bode.ready ? "" : "Pequeña señal respecto a " + bode.returnLabel(bode.ac.referenceNode)
                              + ". No es una lectura del instrumento. B−A usa la fase mostrada."
                              + (bode.liveFirmware ? " El GDS está en modo firmware." : "")
                    }
                }
            }

            // ================================================================
            // SEGMENTO 1: CONTROL LTI / PID / SIMULINK .slx / MATLAB .m
            // ================================================================
            ColumnLayout {
                id: controlPane
                visible: root.activeTab === 1
                Layout.minimumWidth: 0; Layout.fillWidth: true; spacing: 8
                readonly property var rawCtrl: (root.visible && bridgeRef) ? bridgeRef.controlAnalysisMap : ({})
                readonly property bool hidesDraft: root.ctrlUseCustom && root.ctrlCustomDirty
                                                    && rawCtrl.mode !== "slx" && rawCtrl.mode !== "matlab"
                readonly property var ctrl: hidesDraft ? ({}) : rawCtrl
                onHidesDraftChanged: if (ctrlCanvas) ctrlCanvas.requestPaint()

                RowLayout {
                    Layout.fillWidth: true; spacing: 6
                    Label { text: "Planta:"; font.pixelSize: 11; color: root.fgMuted }
                    ComboBox {
                        id: plantBox
                        objectName: "controlPlant"
                        Accessible.name: "Planta curricular o función de transferencia propia"
                        Layout.fillWidth: true; implicitHeight: 28
                        model: [
                            {id: "mass_spring_damper", label: "Masa-Resorte-Amortiguador (EL-4514)"},
                            {id: "dc_motor", label: "Motor DC Velocidad (EL-4514)"},
                            {id: "trms_33942", label: "TRMS 33-942 Cabeceo (EL-5409)"},
                            {id: "inverted_pendulum", label: "Péndulo Invertido Linealizado"},
                            {id: "custom", label: "Función personalizada"}
                        ]
                        textRole: "label"
                        onActivated: {
                            const choice = model[currentIndex].id
                            if (choice === "custom") {
                                root.ctrlCustomDirty = true
                                root.ctrlUseCustom = true
                            } else {
                                root.ctrlUseCustom = false
                                root.ctrlPlant = choice
                                root.usePidValues(root.suggestedPid)
                                root.runSelectedControl(false)
                            }
                        }
                    }
                }

                ColumnLayout {
                    visible: root.ctrlUseCustom
                    Layout.minimumWidth: 0; Layout.fillWidth: true; spacing: 4
                    RowLayout {
                        Layout.fillWidth: true; spacing: 6
                        FlatBtn {
                            objectName: "controlDomainContinuous"
                            text: "G(s) continua"
                            active: !root.ctrlUseDiscrete
                            onClicked: root.selectControlDomain(false)
                        }
                        FlatBtn {
                            objectName: "controlDomainDiscrete"
                            text: "G(z) discreta"
                            active: root.ctrlUseDiscrete
                            onClicked: root.selectControlDomain(true)
                        }
                    }
                    Label {
                        Layout.fillWidth: true; wrapMode: Text.Wrap
                        font.pixelSize: 11; color: root.fgMuted
                        text: root.ctrlDiscreteActive
                              ? "Potencias descendentes de z, no de z⁻¹. Escalón: 101 muestras separadas por Ts."
                              : "Coeficientes en orden descendente. 1 2 representa s + 2."
                    }
                    GridLayout {
                        Layout.fillWidth: true; columns: 2; columnSpacing: 8; rowSpacing: 4
                        Label { text: "Numerador"; font.pixelSize: 11; color: root.fgMain }
                        AxisField {
                            id: ctrlNumerator
                            objectName: "controlCustomNumerator"
                            caption: "Coeficientes del numerador de " + root.ctrlDomain
                            text: "1"
                            placeholderText: "Ej. 1"
                            onTextChanged: if (root.ctrlUseCustom) root.ctrlCustomDirty = true
                            onAccepted: root.runSelectedControl(true)
                        }
                        Label { text: "Denominador"; font.pixelSize: 11; color: root.fgMain }
                        AxisField {
                            id: ctrlDenominator
                            objectName: "controlCustomDenominator"
                            caption: "Coeficientes del denominador de " + root.ctrlDomain
                            text: "1 2"
                            placeholderText: "Ej. 1 2"
                            onTextChanged: if (root.ctrlUseCustom) root.ctrlCustomDirty = true
                            onAccepted: root.runSelectedControl(true)
                        }
                        Label {
                            visible: root.ctrlDiscreteActive
                            text: "Período Ts (s)"; font.pixelSize: 11; color: root.fgMain
                        }
                        AxisField {
                            id: ctrlSamplePeriod
                            objectName: "controlCustomTs"
                            visible: root.ctrlDiscreteActive
                            caption: "Período de muestreo Ts en segundos"
                            text: "0,1"
                            placeholderText: "Ej. 0,1"
                            onTextChanged: if (root.ctrlDiscreteActive) root.ctrlCustomDirty = true
                            onAccepted: root.runSelectedControl(true)
                        }
                    }
                    FlatBtn {
                        objectName: "controlCustomRun"
                        text: "Calcular " + root.ctrlDomain
                        active: true
                        enabled: !!bridgeRef && root.ctrlCustomReady && !root.controlModeIssue(root.ctrlMode)
                        onClicked: root.runSelectedControl(true)
                    }
                    Label {
                        objectName: "controlCustomTf"
                        visible: root.ctrlUseCustom && !root.ctrlCustomDirty && text.length > 0
                        Layout.fillWidth: true; wrapMode: Text.WrapAnywhere; textFormat: Text.PlainText
                        color: root.fgMain; font.pixelSize: 11
                        text: controlPane.ctrl.ok === true ? controlPane.ctrl.tfString || "" : ""
                    }
                }

                Flow {
                    Layout.fillWidth: true; spacing: 5
                    Repeater {
                        model: [
                            {k: "step", t: "Escalón"},
                            {k: "pid", t: "PID"},
                            {k: "bode", t: "Bode"},
                            {k: "nyquist", t: "Nyquist"},
                            {k: "rlocus", t: "Rlocus"}
                        ]
                        delegate: FlatBtn {
                            objectName: "controlMode_" + modelData.k
                            text: modelData.t
                            active: root.ctrlMode === modelData.k
                            enabled: !root.controlModeIssue(modelData.k)
                            Accessible.description: root.controlModeIssue(modelData.k)
                            onClicked: {
                                root.ctrlMode = modelData.k
                                root.runSelectedControl(true)
                            }
                        }
                    }
                }

                // Controles PID visibles solo cuando modo == pid (divulgación progresiva)
                GridLayout {
                    visible: root.ctrlMode === "pid" && !root.ctrlDiscreteActive
                    Layout.fillWidth: true; columns: 3; columnSpacing: 6; rowSpacing: 2
                    Label { text: "Kp " + root.pidKp.toFixed(1); font.family: "Consolas"; font.pixelSize: 12; color: root.fgMain }
                    Slider {
                        objectName: "controlPidKp"
                        Accessible.name: "Ganancia proporcional Kp"
                        Layout.columnSpan: 2; Layout.fillWidth: true
                        from: 0.1; to: Math.max(40, root.suggestedPid ? 2 * root.suggestedPid.kp : 200)
                        stepSize: 0.1; snapMode: Slider.SnapAlways; value: Math.min(to, root.pidKp)
                        onMoved: { root.pidKp = Math.round(value * 10) / 10; root.runSelectedControl(true) }
                    }
                    Label { text: "Ki " + root.pidKi.toFixed(1); font.family: "Consolas"; font.pixelSize: 12; color: root.fgMain }
                    Slider {
                        objectName: "controlPidKi"
                        Accessible.name: "Ganancia integral Ki"
                        Layout.columnSpan: 2; Layout.fillWidth: true
                        from: 0; to: Math.max(30, root.suggestedPid ? 2 * root.suggestedPid.ki : 400)
                        stepSize: 0.1; snapMode: Slider.SnapAlways; value: Math.min(to, root.pidKi)
                        onMoved: { root.pidKi = Math.round(value * 10) / 10; root.runSelectedControl(true) }
                    }
                    Label { text: "Kd " + root.pidKd.toFixed(1); font.family: "Consolas"; font.pixelSize: 12; color: root.fgMain }
                    Slider {
                        objectName: "controlPidKd"
                        Accessible.name: "Ganancia derivativa Kd"
                        Layout.columnSpan: 2; Layout.fillWidth: true
                        from: 0; to: Math.max(15, root.suggestedPid ? 2 * root.suggestedPid.kd : 40)
                        stepSize: 0.1; snapMode: Slider.SnapAlways; value: Math.min(to, root.pidKd)
                        onMoved: { root.pidKd = Math.round(value * 10) / 10; root.runSelectedControl(true) }
                    }
                    Label {
                        objectName: "controlPidEffective"
                        Layout.columnSpan: 2; Layout.fillWidth: true; Layout.minimumWidth: 0
                        textFormat: Text.PlainText; wrapMode: Text.Wrap
                        font.pixelSize: 12; color: root.fgMuted
                        readonly property var p: controlPane.ctrl.effectivePid
                        visible: !!p && controlPane.ctrl.mode === "pid"
                        text: !p ? "" : "Aplicado: " + p.kp + " / " + p.ki + " / " + p.kd
                              + " · consigna " + p.setpoint
                        Accessible.name: !p ? "" : "PID aplicado, Kp " + p.kp + ", Ki " + p.ki + ", Kd " + p.kd
                                         + ", consigna " + p.setpoint
                    }
                    FlatBtn {
                        objectName: "controlPidReset"
                        visible: !root.ctrlUseCustom
                        text: "Restablecer"
                        Accessible.name: "Restablecer PID sugerido de la planta"
                        onClicked: root.runSelectedControl(false)
                    }
                }

                Canvas {
                    id: ctrlCanvas
                    objectName: "controlPlot"
                    Accessible.role: Accessible.Chart
                    Accessible.name: controlPane.ctrl.mode === "bode"
                                     ? "Magnitud en dB y fase en grados frente a frecuencia angular en radianes por segundo"
                                     : "Respuesta de control: " + (controlPane.ctrl.mode || "sin cálculo")
                    Layout.fillWidth: true; Layout.preferredHeight: controlPane.ctrl.mode === "bode" ? 280 : 230
                    onPaint: {
                        var ctx = getContext("2d")
                        ctx.clearRect(0, 0, width, height)
                        ctx.fillStyle = root.plotBg
                        ctx.fillRect(0, 0, width, height)
                        ctx.strokeStyle = root.hairline
                        ctx.lineWidth = 1
                        ctx.strokeRect(0.5, 0.5, width - 1, height - 1)

                        var c = controlPane.ctrl
                        if (c.mode === "bode" && c.bode && c.bode.ok) {
                            const b = c.bode
                            root.drawBand(ctx,width,0,height/2,b.freqRadS,[b.magDb],"Ganancia · dB","rad/s · log",true,false)
                            root.drawBand(ctx,width,height/2,height/2,b.freqRadS,[b.phaseDeg],"Fase · °","rad/s · log",true,true)
                            return
                        }
                        var padL = 38, padR = 14, padT = 14, padB = 22
                        var pw = width - padL - padR, ph = height - padT - padB
                        ctx.strokeStyle = root.plotGrid
                        for (var g = 0; g <= 4; ++g) {
                            ctx.beginPath(); ctx.moveTo(padL, padT + ph * g / 4); ctx.lineTo(padL + pw, padT + ph * g / 4); ctx.stroke()
                            ctx.beginPath(); ctx.moveTo(padL + pw * g / 4, padT); ctx.lineTo(padL + pw * g / 4, padT + ph); ctx.stroke()
                        }

                        var drawXY = function(xs, ys, col, sampled) {
                            if (!xs || !ys || xs.length < 2) return
                            var minX = xs[0], maxX = xs[0], minY = ys[0], maxY = ys[0]
                            for (var i = 1; i < xs.length; ++i) {
                                minX = Math.min(minX, xs[i]); maxX = Math.max(maxX, xs[i])
                                minY = Math.min(minY, ys[i]); maxY = Math.max(maxY, ys[i])
                            }
                            if (Math.abs(maxX - minX) < 1e-9) { minX -= 1; maxX += 1 }
                            if (Math.abs(maxY - minY) < 1e-9) { minY -= 1; maxY += 1 }
                            ctx.strokeStyle = col; ctx.lineWidth = 2.0
                            if (sampled) ctx.fillStyle = col
                            ctx.beginPath()
                            for (var j = 0; j < xs.length; ++j) {
                                var px = padL + ((xs[j] - minX) / (maxX - minX)) * pw
                                var py = padT + (1.0 - (ys[j] - minY) / (maxY - minY)) * ph
                                if (sampled) ctx.fillRect(px - 1.5, py - 1.5, 3, 3)
                                else if (j === 0) ctx.moveTo(px, py); else ctx.lineTo(px, py)
                            }
                            if (!sampled) ctx.stroke()
                            ctx.fillStyle = root.fgMuted; ctx.font = "11px sans-serif"
                            ctx.fillText(maxY.toFixed(2), 4, padT + 8)
                            ctx.fillText(minY.toFixed(2), 4, padT + ph)
                            ctx.fillText(maxX.toFixed(1), padL + pw - 22, height - 6)
                        }

                        if (c.mode === "slx" && c.simulation && c.simulation.ok) {
                            drawXY(c.simulation.time, c.simulation.primarySignal, root.tracePrimary)
                        } else if (c.mode === "nyquist" && c.nyquist && c.nyquist.ok) {
                            drawXY(c.nyquist.real, c.nyquist.imag, root.tracePrimary)
                        } else if (c.mode === "rlocus" && c.rlocus && c.rlocus.ok) {
                            var branches = c.rlocus.branches || []
                            var minR = -10, maxR = 2, minI = -6, maxI = 6
                            for (var bi = 0; bi < branches.length; ++bi) {
                                var br = branches[bi]
                                for (var k = 0; k < br.length; ++k) {
                                    minR = Math.min(minR, Math.max(-25, br[k].re))
                                    maxR = Math.max(maxR, Math.min(10, br[k].re))
                                    minI = Math.min(minI, Math.max(-20, br[k].im))
                                    maxI = Math.max(maxI, Math.min(20, br[k].im))
                                }
                            }
                            var cols = [root.tracePrimary, root.traceSecondary, root.traceWarn, "#8E63CE"]
                            for (var b2 = 0; b2 < branches.length; ++b2) {
                                var br2 = branches[b2]
                                ctx.strokeStyle = cols[b2 % cols.length]; ctx.lineWidth = 1.8
                                ctx.beginPath()
                                for (var p = 0; p < br2.length; ++p) {
                                    var rx = padL + ((Math.max(minR, Math.min(maxR, br2[p].re)) - minR) / Math.max(1e-6, maxR - minR)) * pw
                                    var ry = padT + (1.0 - (Math.max(minI, Math.min(maxI, br2[p].im)) - minI) / Math.max(1e-6, maxI - minI)) * ph
                                    if (p === 0) ctx.moveTo(rx, ry); else ctx.lineTo(rx, ry)
                                }
                                ctx.stroke()
                            }
                        } else if (c.response && c.response.ok) {
                            drawXY(c.response.t, c.response.y, root.tracePrimary, root.ctrlDiscreteActive && c.mode === "step")
                        }
                    }
                }

                Label {
                    objectName: "controlAnalysisResult"
                    Layout.fillWidth: true; wrapMode: Text.Wrap
                    textFormat: Text.PlainText
                    font.family: "Consolas"; font.pixelSize: 11; color: root.fgMain
                    readonly property var c: parent.ctrl
                    text: {
                        if (controlPane.hidesDraft) {
                            if (!root.ctrlCoefficientsPresent)
                                return "Ingrese el numerador y el denominador de " + root.ctrlDomain + "."
                            if (root.ctrlDiscreteActive && !root.ctrlPeriodValid)
                                return "Ts debe ser positivo en segundos y 100·Ts debe ser finito."
                            return root.controlModeIssue(root.ctrlMode) || "Calcule " + root.ctrlDomain + " para actualizar la gráfica."
                        }
                        if (c.mode === "bode" && c.bode && c.bode.ok) {
                            return "GM: " + (c.bode.hasGainMargin ? Number(c.bode.gainMarginDb).toFixed(2) + " dB" : "∞")
                                + "   ·   PM: " + (c.bode.hasPhaseMargin ? Number(c.bode.phaseMarginDeg).toFixed(1) + "°" : "—")
                        }
                        if (c.mode === "slx" && c.status === "missing_workspace_variables") {
                            var mv = c.missingVariables || []
                            return "SLX incompleto (BLOCKED) · Faltan variables del workspace: " + mv.join(", ")
                        }
                        if (c.ok === false && c.error) return c.error
                        if (c.mode === "slx" && c.simulation && c.simulation.stepInfo) {
                            var si = c.simulation.stepInfo
                            return "SLX " + (c.simulation.primarySignalName || "") + " · Mp=" + Number(si.overshootPct).toFixed(1) + "% · ts=" + Number(si.settlingTime).toFixed(2) + "s · yss=" + Number(si.steadyState).toFixed(3)
                        }
                        if (c.response && c.response.stepInfo) {
                            var s = c.response.stepInfo
                            return "tr=" + Number(s.riseTime).toFixed(2) + "s  ·  ts=" + Number(s.settlingTime).toFixed(2)
                                + "s  ·  Mp=" + Number(s.overshootPct).toFixed(1) + "%  ·  yss=" + Number(s.steadyState).toFixed(3)
                        }
                        return c.tfString || c.error || "Seleccione planta o importe .slx / .m"
                    }
                }

                // Entrada manual de variables de workspace para .slx simbólicos (divulgación progresiva)
                ColumnLayout {
                    id: slxVarsBox
                    visible: parent.ctrl.mode === "slx" && parent.ctrl.status === "missing_workspace_variables"
                    Layout.fillWidth: true; spacing: 6
                    property var manualValues: ({})

                    Rectangle { Layout.fillWidth: true; height: 1; color: root.hairline }
                    Label {
                        Layout.fillWidth: true; wrapMode: Text.Wrap
                        font.pixelSize: 11; color: root.warnText
                        text: "Introduzca las matrices en sintaxis MATLAB (ej. [0 1 0; 0 0 1; -10 -17 -8]). No se simulan valores inventados."
                    }
                    Repeater {
                        model: slxVarsBox.visible ? (parent.parent.ctrl.missingVariables || []) : []
                        delegate: RowLayout {
                            Layout.fillWidth: true; spacing: 6
                            Label {
                                text: modelData + " ="
                                Layout.preferredWidth: 42
                                font.family: "Consolas"; font.pixelSize: 11; font.weight: Font.DemiBold
                                color: root.fgMain
                            }
                            TextField {
                                Layout.fillWidth: true; implicitHeight: 28
                                font.family: "Consolas"; font.pixelSize: 11
                                placeholderText: "Matriz o escalar para " + modelData
                                text: slxVarsBox.manualValues[modelData] || ""
                                onTextChanged: {
                                    var m = slxVarsBox.manualValues
                                    m[modelData] = text
                                    slxVarsBox.manualValues = m
                                }
                            }
                        }
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        Item { Layout.fillWidth: true }
                        FlatBtn {
                            text: "Simular .slx con variables"
                            active: true
                            onClicked: {
                                if (!bridgeRef) return
                                var c = parent.parent.parent.ctrl
                                bridgeRef.runSlxSimulation(c.filePath || (c.model ? c.model.sourcePath : ""), slxVarsBox.manualValues)
                            }
                        }
                    }
                }
            }

            // ================================================================
            // SEGMENTO 2: SEÑALES, COMUNICACIONES, EM / SMITH, FV, ADS1115/PPG
            // ================================================================
            ColumnLayout {
                visible: root.activeTab === 2
                Layout.minimumWidth: 0; Layout.fillWidth: true; spacing: 5
                readonly property var se: (root.visible && bridgeRef) ? bridgeRef.signalsEmMap : ({})
                id: signalPane
                readonly property bool sweep: root.sigMode === "smith_sweep"
                readonly property bool spectrum: root.sigMode === "fft"
                readonly property bool digital: ["qpsk", "bpsk", "fsk", "ask"].includes(root.sigMode)
                readonly property bool filters: ["butterworth", "chebyshev1", "notch"].includes(root.sigMode)
                readonly property bool amplitude: ["am_dsb_sc", "am_dsb_sc_tec", "am_dsb_lc"].includes(root.sigMode)
                readonly property bool angle: root.sigMode === "fm" || root.sigMode === "pm"
                readonly property string family: digital ? "qpsk" : filters ? "butterworth"
                    : amplitude ? "am_dsb_sc" : angle ? "fm" : root.sigMode
                readonly property var modes: digital
                    ? [{k:"qpsk", t:"QPSK"}, {k:"bpsk", t:"BPSK"}, {k:"ask", t:"ASK"}, {k:"fsk", t:"FSK"}]
                    : filters ? [{k:"butterworth", t:"Butterworth"}, {k:"chebyshev1", t:"Chebyshev I"}, {k:"notch", t:"Notch"}]
                    : amplitude ? [{k:"am_dsb_sc", t:"DSB-SC · 150 Hz"}, {k:"am_dsb_sc_tec", t:"DSB-SC · 75 Hz"},
                                   {k:"am_dsb_lc", t:"AM con portadora"}]
                    : angle ? [{k:"fm", t:"FM"}, {k:"pm", t:"PM"}] : []
                readonly property var views: spectrum ? ["Amplitud · dB", "PSD · dB/Hz", "Amplitud · lineal", "PSD · lineal/Hz"]
                    : digital ? ["Constelación", "Diagrama de ojo", "BER vs. Eb/N₀"]
                    : filters ? ["Magnitud · dB", "Fase · °"] : []
                property int displayMode: 0
                onDisplayModeChanged: sigCanvas.requestPaint()
                function choose(key) {
                    selected = 0
                    graph = 0
                    if (!modes.some(option => option.k === key)) displayMode = 0
                    root.sigMode = key
                    root.refreshSignalsTab()
                }
                property int graph: 0 // 0 complex plane, 1 S11 magnitude/phase, 2 Z11 resistance/reactance
                readonly property bool response: sweep && graph !== 0
                readonly property bool zView: sweep && graph === 2
                onGraphChanged: sigCanvas.requestPaint()
                readonly property bool smith: root.sigMode === "smith" || sweep
                readonly property real lineZ: bode.parse(smithZ.text)
                readonly property real fromHz: bode.parse(smithFirst.text) * 1e6
                readonly property real toHz: bode.parse(smithLast.text) * 1e6
                readonly property real count: bode.parse(smithCount.text)
                readonly property string inputError: {
                    if (!sweep) return ""
                    if (!(lineZ >= 1 && lineZ <= 1000)) return "Use una impedancia de referencia de 1 a 1000 Ω."
                    if (!(fromHz >= 1 && fromHz < toHz && toHz <= 1e11))
                        return "Ingrese frecuencias crecientes de 1 Hz a 100 GHz. Los campos usan MHz."
                    if (!Number.isInteger(count) || count < 2 || count > 1001)
                        return "Ingrese de 2 a 1001 muestras enteras."
                    return ""
                }
                readonly property var trace: makeTrace(se)
                readonly property bool fresh: smith && se.mode === root.sigMode && se.ok === true
                    && !inputError && se.rLoad === root.smithR && se.xLoad === root.smithX
                    && se.lengthM === root.smithLen && (sweep ? se.z0 === lineZ
                    && trace.length >= 2 && trace.length === count && trace[0].at === fromHz && trace[count-1].at === toHz
                    : se.z0 === 50 && se.freqHz === 300e6 && se.velocityFactor === 1 && se.alphaNpM === 0)
                readonly property bool valid: fresh && trace.length >= 2
                property int selected: 0
                readonly property int index: valid ? Math.min(selected, trace.length - 1) : 0
                readonly property var marker: valid ? trace[index] : null
                onValidChanged: sigCanvas.requestPaint()
                onIndexChanged: sigCanvas.requestPaint()
                function runSweep() {
                    if (root.bridgeRef && !inputError)
                        root.bridgeRef.runEmSmithSweep(lineZ, root.smithR, root.smithX, root.smithLen,
                                                       fromHz, toHz, count)
                }
                function makeTrace(data) {
                    if (!smith || !data || data.mode !== root.sigMode || !data.ok || !Number.isFinite(data.z0) || data.z0 <= 0)
                        return []
                    const x = data.smithArcRe || [], y = data.smithArcIm || [], f = data.sweepHz || []
                    if (x.length < 2 || x.length !== y.length || (sweep && f.length !== x.length)
                        || !Number.isFinite(data.lengthM) || data.lengthM < 0) return []
                    const rows = []
                    for (let i = 0; i < x.length; ++i) {
                        if (!Number.isFinite(x[i]) || !Number.isFinite(y[i]) ||
                            (sweep && (!Number.isFinite(f[i]) || f[i] <= 0 || (i && f[i] <= f[i-1])))) return []
                        const mag2 = x[i]*x[i] + y[i]*y[i]
                        if (mag2 > 1.000001) return []
                        const den = (1-x[i])*(1-x[i]) + y[i]*y[i]
                        rows.push({
                            re:x[i], im:y[i], mag:Math.sqrt(mag2),
                            phase:mag2 < 1e-24 ? null : Math.atan2(y[i], x[i]) * 180 / Math.PI,
                            resistance:den < 1e-20 ? null : data.z0*(1-mag2)/den,
                            reactance:den < 1e-20 ? null : data.z0*2*y[i]/den,
                            at:sweep ? f[i] : data.lengthM * i / (x.length - 1)
                        })
                    }
                    return rows
                }
                function number(v, digits) {
                    const rounded = Number(v.toFixed(digits))
                    return rounded.toFixed(digits).replace(".", ",")
                }
                function position(row) {
                    if (!sweep) return number(row.at*1000, 2) + " mm"
                    return row.at < 1e9 ? bode.hz(row.at)
                         : String(Number((row.at/1e9).toPrecision(6))).replace(".", ",") + " GHz"
                }
                // Keep the axes fixed across cursor moves. R is positive in this
                // passive model, whereas the line can rotate X through zero.
                readonly property var zAxis: {
                    if (!sweep || !valid) return null
                    let rMax = 0, xMax = 0
                    for (const row of trace) {
                        if (row.resistance === null || !Number.isFinite(row.resistance)
                            || !Number.isFinite(row.reactance)) return null
                        rMax = Math.max(rMax, row.resistance)
                        xMax = Math.max(xMax, Math.abs(row.reactance))
                    }
                    return {r:axis(rMax), x:axis(xMax)}
                }
                function axis(maximum) {
                    const bound = maximum < 1e-10 ? 1.0 : maximum * 1.05
                    const divisor = bound >= 1000 ? 1e3 : bound < 1 ? 1e-3 : 1
                    const scale = Math.pow(10,Math.floor(Math.log10(bound))-1)
                    const limit = Math.ceil(bound/scale)*scale
                    const unit = divisor > 1 ? "kΩ" : divisor < 1 ? "mΩ" : "Ω"
                    return {max:limit, unit:unit,
                            top:String(Number((limit/divisor).toPrecision(3))).replace(".",","),
                            mid:String(Number((limit/divisor/2).toPrecision(3))).replace(".",",")}
                }
                // A very low but finite input impedance is not a short circuit.
                function ohms(value, digits) {
                    const a = Math.abs(value)
                    if (a > 1e-10 && a < Math.pow(10,1-digits))
                        return String(Number(value.toPrecision(3))).replace(".",",")
                    return number(value,digits)
                }
                function impedance(row) {
                    if (row.resistance === null) return "∞ Ω"
                    return ohms(row.resistance, 2) + (row.reactance < -1e-10 ? " − j" : " + j")
                         + ohms(Math.abs(row.reactance), 2) + " Ω"
                }


                Flow {
                    Layout.fillWidth: true; spacing: 5
                    Repeater {
                        model: [
                            {k: "smith", t: "Smith · línea"},
                            {k: "smith_sweep", t: "Barrido S11"},
                            {k: "fft", t: "FFT / PSD"},
                            {k: "butterworth", t: "Filtros"},
                            {k: "am_dsb_sc", t: "AM"},
                            {k: "fm", t: "FM / PM"},
                            {k: "qpsk", t: "Digital"},
                            {k: "pv", t: "Panel FV"},
                            {k: "ads1115_ppg", t: "ADS1115/BPM"}
                        ]
                        delegate: FlatBtn {
                            text: modelData.t
                            objectName: "signalMode_" + modelData.k
                            active: signalPane.family === modelData.k
                            onClicked: signalPane.choose(modelData.k)
                        }
                    }
                }

                // Controles contextuales mínimos según submodo
                RowLayout {
                    visible: signalPane.modes.length > 0 || signalPane.views.length > 0
                    Layout.fillWidth: true; Layout.minimumWidth: 0; spacing: 6
                    ComboBox {
                        objectName: "signalVariant"
                        Accessible.name: "Tipo de modulación o filtro"
                        visible: signalPane.modes.length > 0
                        model: signalPane.modes; textRole: "t"
                        Layout.fillWidth: true; Layout.minimumWidth: 0; implicitHeight: 30
                        currentIndex: signalPane.modes.findIndex(option => option.k === root.sigMode)
                        onActivated: index => signalPane.choose(signalPane.modes[index].k)
                    }
                    ComboBox {
                        objectName: "signalView"
                        Accessible.name: "Vista del análisis de señales"
                        visible: signalPane.views.length > 0
                        model: signalPane.views
                        Layout.fillWidth: true; Layout.minimumWidth: 0; implicitHeight: 30
                        currentIndex: signalPane.displayMode
                        onActivated: index => signalPane.displayMode = index
                    }
                }
                Label {
                    objectName: "signalLegend"
                    id: signalLegend
                    Layout.fillWidth: true; Layout.minimumWidth: 0
                    font.pixelSize: 12; color: root.fgMuted; wrapMode: Text.Wrap
                    visible: text.length > 0
                    text: {
                        const d = signalPane.se
                        if (!d.ok || d.mode !== root.sigMode) return ""
                        if (signalPane.filters) return "Continua: H(s) analógico · Discontinua: H(z) digital"
                        if (signalPane.amplitude || signalPane.angle) return "Escala común · Continua: recuperada · Discontinua: mensaje"
                        if (root.sigMode === "pv") return "Corriente (A) y potencia (W) por separado frente a tensión (V)"
                        if (signalPane.digital && signalPane.displayMode === 1)
                            return "Ojo interpolado de " + d.eyeQuantity + " · Umbral: " + Number(d.eyeThreshold).toFixed(3)
                        if (signalPane.digital && signalPane.displayMode === 2)
                            return "Curva: teoría · Puntos: simulación. Se omiten las muestras sin errores en escala logarítmica."
                        return ""
                    }
                }
                ColumnLayout {
                    visible: signalPane.smith
                    Layout.minimumWidth: 0; Layout.fillWidth: true
                    spacing: 4
                    GridLayout {
                        Layout.fillWidth: true; columns: 2; columnSpacing: 8; rowSpacing: 1
                        Label { text: "R  " + root.smithR.toFixed(0) + " Ω"; font.pixelSize: 12; color: root.fgMain }
                        Slider {
                            Layout.fillWidth: true; Layout.preferredHeight: 28; from: 10; to: 250; stepSize: 5; value: root.smithR
                            Accessible.name: "Resistencia de carga en ohmios"
                            onMoved: { root.smithR = value; root.refreshSignalsTab() }
                        }
                        Label { text: "X  " + root.smithX.toFixed(0) + " Ω"; font.pixelSize: 12; color: root.fgMain }
                        Slider {
                            Layout.fillWidth: true; Layout.preferredHeight: 28; from: -150; to: 150; stepSize: 5; value: root.smithX
                            Accessible.name: "Reactancia de carga en ohmios"
                            onMoved: { root.smithX = value; root.refreshSignalsTab() }
                        }
                        Label { text: "Línea  " + (root.smithLen*1000).toFixed(0) + " mm"; font.pixelSize: 12; color: root.fgMain }
                        Slider {
                            Layout.fillWidth: true; Layout.preferredHeight: 28; from: 0; to: 0.5; stepSize: 0.005; value: root.smithLen
                            Accessible.name: "Longitud de la línea en metros"
                            onMoved: { root.smithLen = value; root.refreshSignalsTab() }
                        }
                    }
                    GridLayout {
                        visible: signalPane.sweep
                        Layout.minimumWidth: 0; Layout.fillWidth: true; columns: 4; columnSpacing: 5; rowSpacing: 1
                        Label { Layout.minimumWidth: 0; Layout.fillWidth: true; wrapMode: Text.Wrap; text: "Z₀ (Ω)"; color: root.fgMuted; font.pixelSize: 11 }
                        Label { Layout.minimumWidth: 0; Layout.fillWidth: true; wrapMode: Text.Wrap; text: "Inicio (MHz)"; color: root.fgMuted; font.pixelSize: 11 }
                        Label { Layout.minimumWidth: 0; Layout.fillWidth: true; wrapMode: Text.Wrap; text: "Fin (MHz)"; color: root.fgMuted; font.pixelSize: 11 }
                        Label { Layout.minimumWidth: 0; Layout.fillWidth: true; wrapMode: Text.Wrap; text: "Muestras"; color: root.fgMuted; font.pixelSize: 11 }
                        AxisField { id: smithZ; objectName: "smithZ"; text: "50"; caption: "Impedancia de referencia en ohmios"; onAccepted: signalPane.runSweep() }
                        AxisField { id: smithFirst; objectName: "smithFirst"; text: "30"; caption: "Frecuencia inicial en megahercios"; onAccepted: signalPane.runSweep() }
                        AxisField { id: smithLast; objectName: "smithLast"; text: "570"; caption: "Frecuencia final en megahercios"; onAccepted: signalPane.runSweep() }
                        AxisField { id: smithCount; objectName: "smithCount"; text: "101"; caption: "Muestras del barrido lineal"; onAccepted: signalPane.runSweep() }
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        Label {
                            Layout.fillWidth: true; Layout.minimumWidth: 0; wrapMode: Text.Wrap
                            font.pixelSize: 11; color: root.fgMuted
                            text: signalPane.sweep
                                ? "Puerto de entrada · barrido lineal · carga fija · línea ideal, v = c."
                                : "Distancia desde la carga · 300 MHz · Z₀ = 50 Ω · línea ideal, v = c."
                        }
                        FlatBtn {
                            visible: signalPane.sweep; objectName: "smithRun"
                            text: "Barrer S11"; enabled: !signalPane.inputError; active: enabled
                            onClicked: signalPane.runSweep()
                        }
                    }
                    RowLayout {
                        visible: signalPane.sweep && signalPane.valid
                        Layout.fillWidth: true; spacing: 4
                        FlatBtn {
                            objectName: "smithComplex"
                            Layout.fillWidth: true; text: "Smith"
                            Accessible.name: "Carta de Smith de S11"
                            active: !signalPane.response
                            Accessible.checkable: true; Accessible.checked: active
                            onClicked: { signalPane.graph = 0; sigCanvas.forceActiveFocus() }
                        }
                        FlatBtn {
                            objectName: "smithResponse"
                            Layout.fillWidth: true; text: root.width < 400 ? "S11" : "S11 · |Γ| y fase"
                            Accessible.name: "Magnitud y fase de S11 en función de la frecuencia"
                            active: signalPane.graph === 1
                            Accessible.checkable: true; Accessible.checked: active
                            onClicked: { signalPane.graph = 1; sigCanvas.forceActiveFocus() }
                        }
                        FlatBtn {
                            objectName: "smithImpedance"
                            Layout.fillWidth: true; text: root.width < 400 ? "Z11" : "Z11 · R y X"
                            Accessible.name: "Resistencia y reactancia de entrada en función de la frecuencia"
                            enabled: signalPane.zAxis !== null
                            active: signalPane.zView
                            Accessible.checkable: true; Accessible.checked: active
                            onClicked: { signalPane.graph = 2; sigCanvas.forceActiveFocus() }
                        }
                    }
                    Label {
                        objectName: "smithStatus"
                        visible: !signalPane.valid; Layout.fillWidth: true; wrapMode: Text.Wrap
                        textFormat: Text.PlainText; color: root.warnText; font.pixelSize: 12
                        text: signalPane.inputError || signalPane.se.error ||
                              (signalPane.sweep ? "Aplique el barrido para ver las muestras actuales." : "Pulse Smith para actualizar la línea.")
                    }
                }
                GridLayout {
                    visible: root.sigMode === "pv"
                    Layout.fillWidth: true; columns: 3; columnSpacing: 6
                    Label { text: root.pvIrrad.toFixed(0) + " W/m²"; font.family: "Consolas"; font.pixelSize: 10; color: root.fgMuted }
                    Slider { Layout.columnSpan: 2; Layout.fillWidth: true; from: 100; to: 1200; stepSize: 50; value: root.pvIrrad; onMoved: { root.pvIrrad = value; root.refreshSignalsTab() } }
                    Label { text: root.pvTemp.toFixed(0) + " °C"; font.family: "Consolas"; font.pixelSize: 10; color: root.fgMuted }
                    Slider { Layout.columnSpan: 2; Layout.fillWidth: true; from: 0; to: 75; stepSize: 5; value: root.pvTemp; onMoved: { root.pvTemp = value; root.refreshSignalsTab() } }
                }
                GridLayout {
                    visible: root.sigMode === "ads1115_ppg"
                    Layout.fillWidth: true; columns: 3; columnSpacing: 6
                    Label { text: root.ppgBpm.toFixed(0) + " BPM"; font.family: "Consolas"; font.pixelSize: 10; color: root.fgMuted }
                    Slider { Layout.columnSpan: 2; Layout.fillWidth: true; from: 45; to: 165; stepSize: 1; value: root.ppgBpm; onMoved: { root.ppgBpm = value; root.refreshSignalsTab() } }
                }

                Canvas {
                    id: sigCanvas
                    Layout.fillWidth: true
                    Layout.preferredHeight: signalPane.smith
                        ? Math.max(190, Math.min(root.height - 522, 288)) : 235
                    objectName: "signalPlot"
                    visible: !signalPane.smith || signalPane.valid
                    activeFocusOnTab: signalPane.valid || activeFocus
                    Accessible.role: Accessible.Chart
                    Accessible.name: signalPane.valid ? (signalPane.zView ? "Resistencia y reactancia: "
                        : signalPane.response ? "Magnitud y fase: " : "Carta de Smith: ") + smithMarker.text : "Gráfico " + root.sigMode
                    Accessible.description: signalPane.valid ? "Flechas para moverse por las muestras. Inicio y Fin para saltar a los extremos."
                        : (signalPane.views[signalPane.displayMode] || "") + " " + signalLegend.text
                    readonly property real smithRadius: Math.min(width, height) * 0.45
                    readonly property real responseSpan: Math.max(1,width - 64)
                    onVisibleChanged: if (visible) requestPaint()
                    onWidthChanged: requestPaint()
                    onHeightChanged: requestPaint()
                    onActiveFocusChanged: {
                        requestPaint()
                        // Keep the current RF marker and the table disclosure
                        // visible when the chart gets mouse or keyboard focus.
                        if (activeFocus && signalPane.valid && !smithTable.expanded)
                            Qt.callLater(smithTable.bringIntoView)
                    }
                    Keys.onPressed: event => {
                        if (!signalPane.valid) return
                        const last = signalPane.trace.length - 1
                        if (event.key === Qt.Key_Left) signalPane.selected = Math.max(0, signalPane.index-1)
                        else if (event.key === Qt.Key_Right) signalPane.selected = Math.min(last, signalPane.index+1)
                        else if (event.key === Qt.Key_Home) signalPane.selected = 0
                        else if (event.key === Qt.Key_End) signalPane.selected = last
                        else return
                        event.accepted = true
                    }
                    MouseArea {
                        anchors.fill: parent
                        enabled: signalPane.valid
                        cursorShape: Qt.CrossCursor
                        preventStealing: true
                        function pick(mx, my) {
                            if (signalPane.sweep && signalPane.response) {
                                const fraction = Math.max(0,Math.min(1,(mx-50)/sigCanvas.responseSpan))
                                signalPane.selected = Math.round(fraction*(signalPane.trace.length-1))
                                return
                            }
                            const x = (mx - width/2) / sigCanvas.smithRadius
                            const y = (height/2 - my) / sigCanvas.smithRadius
                            let best = signalPane.index, distance = Infinity
                            for (let i = 0; i < signalPane.trace.length; ++i) {
                                const row = signalPane.trace[i]
                                const d = (row.re - x)*(row.re - x) + (row.im - y)*(row.im - y)
                                if (d < distance - 1e-14 || (Math.abs(d-distance) <= 1e-14 &&
                                    Math.abs(signalPane.index-i) < Math.abs(signalPane.index-best))) {
                                    distance = d
                                    best = i
                                }
                            }
                            signalPane.selected = best
                        }
                        onPressed: mouse => { sigCanvas.forceActiveFocus(); pick(mouse.x, mouse.y) }
                        onPositionChanged: mouse => { if (pressed) pick(mouse.x, mouse.y) }
                    }

                    onPaint: {
                        var ctx = getContext("2d")
                        ctx.clearRect(0, 0, width, height)
                        ctx.fillStyle = root.plotBg
                        ctx.fillRect(0, 0, width, height)
                        ctx.strokeStyle = root.hairline
                        ctx.lineWidth = 1
                        ctx.strokeRect(0.5, 0.5, width - 1, height - 1)

                        var d = (bridgeRef && root.visible) ? bridgeRef.signalsEmMap : ({})
                        var m = d.mode || root.sigMode
                        var padL = 36, padR = 14, padT = 14, padB = 20
                        var pw = width - padL - padR, ph = height - padT - padB

                        if (signalPane.smith) {
                            if (!signalPane.valid) return
                            const cx = width/2, cy = height/2, r = smithRadius
                            const rows = signalPane.trace
                            if (signalPane.sweep && signalPane.response) {
                                // Uniform frequency samples, same cursor as the complex plane.
                                // A matched line has zero reflection and undefined phase.
                                const span = sigCanvas.responseSpan, h = Math.max(1,(height-80)/2)
                                const fx = i => 50 + i*span/(rows.length-1)
                                ctx.font = "11px sans-serif"
                                const z = signalPane.zView ? signalPane.zAxis : null
                                if (signalPane.zView && !z) return
                                const drawBand = (lower,top) => {
                                    const color = lower ? root.traceSecondary : root.tracePrimary
                                    const axis = z ? (lower ? z.x : z.r) : null
                                    const phase = !z && lower
                                    const valueOf = row => z ? (lower ? row.reactance : row.resistance)
                                                           : (lower ? row.phase : row.mag)
                                    const maximum = axis ? axis.max : phase ? 180 : 1
                                    const ordinate = value => top + h*(1 - value/maximum)/(lower ? 2 : 1)
                                    ctx.fillStyle = color; ctx.textAlign = "left"
                                    const caption = axis ? (lower ? "Reactancia Im Z11" : "Resistencia Re Z11") + " ("+axis.unit+")"
                                                         : phase ? "Fase de S11 (°)" : "Magnitud |S11|"
                                    ctx.fillText(caption, 50, top-8)
                                    ctx.fillStyle = root.fgMuted; ctx.textAlign = "right"
                                    const ticks = axis ? [axis.top,lower ? "0" : axis.mid,lower ? "−"+axis.top : "0"]
                                                       : phase ? ["180°","0°","−180°"] : ["1","0,5","0"]
                                    ctx.strokeStyle = root.plotGrid; ctx.lineWidth = 1; ctx.beginPath()
                                    for (let j = 0; j < 3; ++j) {
                                        const y = top + j*h/2
                                        ctx.moveTo(50,y); ctx.lineTo(50+span,y)
                                        ctx.fillText(ticks[j],43,y+4)
                                    }
                                    for (let j = 0; j <= 4; ++j) {
                                        const x = 50 + j*span/4
                                        ctx.moveTo(x,top); ctx.lineTo(x,top+h)
                                    }
                                    ctx.stroke()
                                    let prev = null
                                    ctx.strokeStyle = color; ctx.lineWidth = 2; ctx.beginPath()
                                    for (let j = 0; j < rows.length; ++j) {
                                        const value = valueOf(rows[j])
                                        if (value !== null) {
                                            const x = fx(j), y = ordinate(value)
                                            if (prev === null || (phase && Math.abs(value-prev) > 180)) ctx.moveTo(x,y)
                                            else ctx.lineTo(x,y)
                                        }
                                        prev = value
                                    }
                                    ctx.stroke()
                                    const x = fx(signalPane.index)
                                    const value = valueOf(signalPane.marker)
                                    ctx.strokeStyle = root.fgMain; ctx.lineWidth = 1
                                    ctx.beginPath(); ctx.moveTo(x,top); ctx.lineTo(x,top+h); ctx.stroke()
                                    if (value !== null) {
                                        ctx.fillStyle = color
                                        ctx.beginPath(); ctx.arc(x,ordinate(value),4,0,Math.PI*2); ctx.fill()
                                    } else {
                                        ctx.fillStyle = root.fgMain
                                        ctx.fillText("Sin fase",width-14,top-8)
                                    }
                                }
                                drawBand(false,24)
                                drawBand(true,56+h)
                                ctx.fillStyle = root.fgMain; ctx.textAlign = "left"
                                ctx.fillText(signalPane.position(rows[0]),50,height-6)
                                ctx.textAlign = "right"
                                ctx.fillText(signalPane.position(rows[rows.length-1]),width-14,height-6)
                                if (activeFocus) {
                                    ctx.strokeStyle = root.accentText; ctx.lineWidth = 2
                                    ctx.strokeRect(1,1,width-2,height-2)
                                }
                                return
                            }
                            function circle(x, y, radius) {
                                ctx.beginPath(); ctx.arc(x, y, radius, 0, Math.PI*2)
                            }
                            ctx.save()
                            circle(cx, cy, r)
                            ctx.strokeStyle = root.fgMuted; ctx.lineWidth = 1; ctx.stroke(); ctx.clip()
                            ctx.strokeStyle = root.plotGrid
                            ctx.beginPath(); ctx.moveTo(cx-r, cy); ctx.lineTo(cx+r, cy); ctx.stroke()
                            // Constant normalized resistance and reactance loci, clipped to |Γ| ≤ 1.
                            const grid = [0.2, 0.5, 1, 2, 5]
                            for (let i = 0; i < grid.length; ++i) {
                                const v = grid[i]
                                circle(cx + r*v/(1+v), cy, r/(1+v)); ctx.stroke()
                                circle(cx+r, cy-r/v, r/v); ctx.stroke()
                                circle(cx+r, cy+r/v, r/v); ctx.stroke()
                            }
                            if (!signalPane.sweep && d.swrCircleRadius > 0) {
                                ctx.strokeStyle = root.traceWarn; ctx.setLineDash([4,3])
                                circle(cx, cy, d.swrCircleRadius*r); ctx.stroke(); ctx.setLineDash([])
                            }
                            ctx.restore()
                            ctx.strokeStyle = root.tracePrimary; ctx.lineWidth = 2
                            ctx.beginPath()
                            for (let i = 0; i < rows.length; ++i) {
                                const x = cx + rows[i].re*r, y = cy - rows[i].im*r
                                if (i === 0) ctx.moveTo(x, y)
                                else ctx.lineTo(x, y)
                            }
                            ctx.stroke()
                            const first = rows[0], end = rows[rows.length-1], chosen = signalPane.marker
                            ctx.fillStyle = root.traceWarn
                            circle(cx + first.re*r, cy - first.im*r, 4); ctx.fill()
                            ctx.fillStyle = root.traceSecondary
                            ctx.fillRect(cx + end.re*r - 4, cy - end.im*r - 4, 8, 8)
                            const px = cx + chosen.re*r, py = cy - chosen.im*r
                            ctx.lineWidth = 1; ctx.strokeStyle = root.fgMain
                            ctx.setLineDash([3,3]); ctx.beginPath(); ctx.moveTo(cx,cy); ctx.lineTo(px,py)
                            ctx.stroke(); ctx.setLineDash([])
                            ctx.lineWidth = 2; circle(px, py, 7); ctx.stroke()
                            ctx.font = "11px sans-serif"; ctx.fillStyle = root.fgMuted
                            ctx.textAlign = "left"; ctx.fillText("+jX", 10, 17); ctx.fillText("−jX", 10, height-9)
                            ctx.textAlign = "right"; ctx.fillText("Γ", width-11, 17)
                            if (activeFocus) {
                                ctx.strokeStyle = root.accentText
                                ctx.strokeRect(1,1,width-2,height-2)
                            }
                            return
                        }
                        if (!d.ok || m !== root.sigMode) return
                        const view = signalPane.displayMode
                        // Malla y escala compartidas por ambas curvas; no ajustar cada
                        // filtro por separado ni interpolar bits o errores en la UI.
                        if (signalPane.spectrum || signalPane.filters || (signalPane.digital && view > 0)) {
                            const eye = signalPane.digital && view === 1
                            const ber = signalPane.digital && view === 2
                            const phase = signalPane.filters && view === 1
                            const xs = eye ? d.eyeTime : ber ? d.ebN0CurveDb : d.freqHz
                            let rows = [], label = ""
                            if (signalPane.spectrum) {
                                rows = [[d.magDb, d.psdDbHz, d.magLinear, d.psdLinearHz][view]]
                                label = signalPane.views[view]
                            } else if (signalPane.filters && d.analog && d.digital) {
                                rows = phase ? [d.analog.phaseDeg, d.digital.phaseDeg] : [d.analog.magDb, d.digital.magDb]
                                label = signalPane.views[view]
                            } else if (eye) {
                                rows = d.eyeTraces
                                label = "Decisión · " + d.eyeQuantity
                            } else if (ber) {
                                rows = [d.berCurveTheory, d.berCurveSim]
                                label = "BER"
                            }
                            if (!xs || xs.length < 2 || !rows || !rows.length) return
                            let low = Infinity, high = -Infinity
                            for (const values of rows) {
                                if (!values || values.length !== xs.length) return
                                for (let k = 0; k < values.length; ++k) {
                                    if (!Number.isFinite(values[k])) return
                                    if (ber && values[k] <= 0) continue
                                    const y = ber ? Math.log10(values[k]) : values[k]
                                    low = Math.min(low, y); high = Math.max(high, y)
                                }
                            }
                            if (!Number.isFinite(low) || !Number.isFinite(high)) return
                            if (ber) { low = Math.floor(low); high = 0 }
                            else if (phase) { low = -180; high = 180 }
                            else if (eye) { low -= 0.1; high += 0.1 }
                            else if (signalPane.spectrum && view >= 2) low = 0
                            if (low >= high) { low -= 1; high += 1 }
                            const left = 55, top = 28, right = width - 24, bottom = height - 29
                            const X = x => left + (x - xs[0]) * (right-left) / (xs[xs.length-1]-xs[0])
                            const Y = y => bottom - (y-low) * (bottom-top) / (high-low)
                            const tick = value => String(Number(value.toPrecision(3))).replace(".",",")
                            ctx.font = "12px sans-serif"; ctx.fillStyle = root.fgMain
                            ctx.textAlign = "left"; ctx.fillText(label, 8, 16)
                            ctx.textAlign = "right"; ctx.fillText(eye ? "Tiempo / T" : ber ? "Eb/N₀ · dB" : "Hz", width-8, 16)
                            ctx.strokeStyle = root.plotGrid; ctx.lineWidth = 1; ctx.setLineDash([])
                            const steps = ber ? Math.max(1, Math.ceil((high-low)/2)) : 4
                            for (let k = 0; k <= steps; ++k) {
                                const y = ber ? Math.max(low, high-2*k) : high-(high-low)*k/steps
                                ctx.beginPath(); ctx.moveTo(left, Y(y)); ctx.lineTo(right, Y(y)); ctx.stroke()
                                ctx.fillText(ber ? "1e" + y : tick(y), left - 6, Y(y)+4)
                            }
                            ctx.textAlign = "center"
                            for (let k = 0; k <= 4; ++k) {
                                const x = xs[0] + (xs[xs.length-1]-xs[0])*k/4
                                ctx.fillText(tick(x), X(x), height-8)
                            }
                            for (let row = 0; row < rows.length; ++row) {
                                const values = rows[row]
                                ctx.strokeStyle = eye || row === 0 ? root.tracePrimary : root.traceSecondary
                                ctx.fillStyle = ctx.strokeStyle
                                ctx.lineWidth = eye ? 1 : 1.8
                                ctx.globalAlpha = eye ? 0.5 : 1
                                ctx.setLineDash(signalPane.filters && row === 1 ? [5, 4] : [])
                                ctx.beginPath()
                                let restart = true
                                for (let k = 0; k < xs.length; ++k) {
                                    if (ber && values[k] <= 0) continue
                                    if (phase && (row ? d.digital : d.analog).magDb[k] < -160) {
                                        restart = true
                                        continue
                                    }
                                    const x = X(xs[k]), y = Y(ber ? Math.log10(values[k]) : values[k])
                                    if (ber && row === 1) { ctx.fillRect(x-2.5, y-2.5, 5, 5); continue }
                                    if (restart || (phase && Math.abs(values[k]-values[k-1]) > 180)) ctx.moveTo(x,y)
                                    else ctx.lineTo(x,y)
                                    restart = false
                                }
                                ctx.stroke()
                            }
                            ctx.globalAlpha = 1
                            if (eye) {
                                ctx.strokeStyle = root.traceWarn; ctx.setLineDash([4,3])
                                ctx.beginPath(); ctx.moveTo(left, Y(d.eyeThreshold)); ctx.lineTo(right, Y(d.eyeThreshold)); ctx.stroke()
                            }
                            ctx.setLineDash([])
                            return
                        }
                        if (signalPane.digital && d.constellationI) {
                            var ci = d.constellationI, cq = d.constellationQ || []
                            var cx2 = width / 2, cy2 = height / 2, sc = Math.min(pw, ph) * 0.24
                            ctx.strokeStyle = root.plotGrid
                            ctx.beginPath(); ctx.moveTo(padL, cy2); ctx.lineTo(padL + pw, cy2); ctx.stroke()
                            ctx.beginPath(); ctx.moveTo(cx2, padT); ctx.lineTo(cx2, padT + ph); ctx.stroke()
                            ctx.fillStyle = root.tracePrimary
                            for (var si = 0; si < ci.length; ++si) {
                                var sx = cx2 + ci[si] * sc, sy = cy2 - (cq[si] || 0) * sc
                                ctx.fillRect(sx - 1.5, sy - 1.5, 3, 3)
                            }
                            return
                        }

                        if (m !== root.sigMode || !d.ok) return
                        if (signalPane.amplitude || signalPane.angle)
                            root.drawBand(ctx,width,0,height,d.t,[d.demodulated,d.message],"Amplitud","Tiempo · s",false,false)
                        else if (m === "pv") {
                            root.drawBand(ctx,width,0,height/2,d.voltageV,[d.currentA],"Corriente · A","Tensión · V",false,false)
                            root.drawBand(ctx,width,height/2,height/2,d.voltageV,[d.powerW],"Potencia · W","Tensión · V",false,false)
                        } else if (m === "ads1115_ppg")
                            root.drawBand(ctx,width,0,height,d.timeS,[d.filteredVolts],"PPG · V","Tiempo · s",false,false)
                    }
                }

                RowLayout {
                    Layout.fillWidth: true
                    visible: signalPane.valid
                    FlatBtn {
                        objectName: "smithHome"
                        text: signalPane.sweep ? "○ Inicio" : "○ Carga"
                        onClicked: { signalPane.selected = 0; sigCanvas.forceActiveFocus() }
                    }
                    Slider {
                        objectName: "smithIndex"
                        Layout.fillWidth: true; Layout.preferredHeight: 28; from: 0; to: Math.max(1, signalPane.trace.length - 1)
                        stepSize: 1; value: signalPane.index; snapMode: Slider.SnapAlways
                        Accessible.name: "Muestra de la carta de Smith"
                        onMoved: signalPane.selected = Math.round(value)
                    }
                    FlatBtn {
                        objectName: "smithEnd"
                        text: signalPane.sweep ? "□ Fin" : "□ Entrada"
                        onClicked: { signalPane.selected = signalPane.trace.length - 1; sigCanvas.forceActiveFocus() }
                    }
                }
                Rectangle {
                    visible: signalPane.valid
                    color: root.plotBg; border.color: root.hairline; radius: 6
                    Layout.fillWidth: true
                    implicitHeight: smithMarker.implicitHeight + 12
                    Label {
                    id: smithMarker
                    objectName: "smithMarker"
                    visible: signalPane.valid
                    anchors.fill: parent; anchors.margins: 6; wrapMode: Text.Wrap
                    font.pixelSize: 12; color: root.fgMain
                    text: {
                        const sample = signalPane.marker
                        if (!sample) return ""
                        const a = sample.phase === null ? "fase no definida" : signalPane.number(sample.phase,2) + "°"
                        return (signalPane.sweep ? "Frecuencia: " : "Distancia: ") + signalPane.position(sample)
                            + "  ·  " + (signalPane.index+1) + "/" + signalPane.trace.length
                            + "  ·  " + (signalPane.sweep ? "Zin" : "Z") + " = " + signalPane.impedance(sample)
                            + "\n" + (signalPane.sweep ? "S11" : "Γ") + " = " + signalPane.number(sample.re,4)
                            + (sample.im < -0.00005 ? " − j" : " + j") + signalPane.number(Math.abs(sample.im),4)
                            + "  ·  " + signalPane.number(sample.mag,4) + " ∠ " + a
                    }
                    }
                }
                SampleRows {
                    id: smithTable
                    prefix: "smith"; visible: signalPane.valid
                    first: 0; last: signalPane.trace.length - 1
                    current: signalPane.index
                    forms: signalPane.sweep ? ["Re/Im", "Polar", "dB / fase", "Z11 · Ω"] : ["Re/Im", "Polar", "dB / fase"]
                    readonly property string parameter: signalPane.sweep ? "S11" : "Γ"
                    captions: [signalPane.sweep ? "Frecuencia" : "Distancia",
                               form === 0 ? "Real " + parameter : form === 1 ? "|" + parameter + "|" : form === 3 ? "Re Z11" : parameter + " (dB)",
                               form === 0 ? "Imag. " + parameter : form === 3 ? "Im Z11" : "Fase"]
                    onFormsChanged: if (form >= forms.length) form = 0
                    formatSample: i => {
                        const v = signalPane.valid ? signalPane.trace[i] : null
                        if (!v) return []
                        if (smithTable.form === 3)
                            return [signalPane.position(v),
                                    v.resistance === null ? "∞ Ω" : signalPane.ohms(v.resistance,3) + " Ω",
                                    v.reactance === null ? "—" : signalPane.ohms(v.reactance,3) + " Ω"]
                        if (smithTable.form === 0)
                            return [signalPane.position(v),signalPane.number(v.re,5),signalPane.number(v.im,5)]
                        const level = smithTable.form === 1 ? signalPane.number(v.mag,5)
                            : v.mag < 1e-12 ? "−∞ dB" : signalPane.number(20*Math.log10(v.mag),3) + " dB"
                        return [signalPane.position(v),level,v.phase === null ? "—" : signalPane.number(v.phase,2)+"°"]
                    }
                    onChoose: idx => signalPane.selected = idx
                }
                Label {
                    visible: !signalPane.smith || (signalPane.valid && !signalPane.sweep)
                    Layout.fillWidth: true; wrapMode: Text.Wrap
                    font.family: "Consolas"; font.pixelSize: 11; color: root.fgMain
                    readonly property var d: parent.se
                    text: {
                        var m = d.mode || root.sigMode
                        if (m === "smith" && d.ok && d.zIn && signalPane.valid) {
                            var stubTxt = (d.singleStub && d.singleStub.ok)
                                ? ("  ·  Stub d=" + Number(d.singleStub.d1Lambda).toFixed(3) + "λ, l=" + Number(d.singleStub.lStub1ShortLambda).toFixed(3) + "λ")
                                : ""
                            const rl = signalPane.trace[signalPane.trace.length-1].mag < 1e-12 ? "∞" : Number(d.returnLossDb).toFixed(1)
                            return "VSWR=" + Number(d.vswr).toFixed(2) + "  ·  RL=" + rl + " dB  ·  Zin="
                                + Number(d.zIn.re).toFixed(1) + (d.zIn.im >= 0 ? "+j" : "-j") + Math.abs(Number(d.zIn.im)).toFixed(1) + " Ω" + stubTxt
                        }
                        if (m === "fft" && d.ok) return "Pico: " + Number(d.peakFreqHz).toFixed(1) + " Hz (" + Number(d.peakDb).toFixed(1) + " dB) · N=" + d.fftSize
                        if (signalPane.filters && m === root.sigMode && d.ok)
                            return "Orden " + d.order + " · " + d.cutoffHz + " Hz · muestreo " + d.fs + " Hz"
                                + (d.qFactor ? " · Q=" + d.qFactor : d.rippleDb ? " · rizado " + d.rippleDb + " dB" : "")
                        if ((signalPane.amplitude || signalPane.angle) && m === root.sigMode && d.ok)
                            return "Correlación: " + Number(d.recoveryCorrelation).toFixed(4) + " · portadora " + Number(d.fcHz).toFixed(0) + " Hz"
                                + (d.lpfCutoffHz ? " · filtro " + d.lpfCutoffHz + " Hz" : "")
                        if ((m === "qpsk" || m === "bpsk" || m === "fsk" || m === "ask") && d.ok)
                            return d.scheme + " @ Eb/N0=" + Number(d.ebN0Db).toFixed(1) + " dB · BER sim=" + Number(d.berSimulated).toExponential(2) + " (teórica=" + Number(d.berTheoretical).toExponential(2) + ")"
                        if (m === "pv" && d.ok)
                            return "Voc=" + Number(d.vocV).toFixed(2) + "V · Isc=" + Number(d.iscA).toFixed(2) + "A · Pmpp=" + Number(d.pmppW).toFixed(1) + "W · FF=" + Number(d.fillFactor * 100).toFixed(1) + "%"
                        if (m === "ads1115_ppg" && d.ok)
                            return "ADS1115 (0x48 · " + Number(d.lsbUv).toFixed(1) + " µV/LSB) · " + Number(d.estimatedBpm).toFixed(1) + " BPM · Est. educativa: "
                                + Number(d.systolicMmHg).toFixed(0) + "/" + Number(d.diastolicMmHg).toFixed(0) + " mmHg"
                        if (m === "stl" && d.ok)
                            return "STL (" + d.format + ") · " + d.triangleCount + " triángulos · " + Number(d.sizeMm[0]).toFixed(1) + "×" + Number(d.sizeMm[1]).toFixed(1) + "×" + Number(d.sizeMm[2]).toFixed(1) + " mm · Vol=" + (Number(d.volumeMm3) / 1000).toFixed(1) + " cm³"
                        if (m === "ggb" && d.ok)
                            return "GeoGebra " + d.version + " · " + d.elementCount + " elementos · " + d.expressionCount + " expresiones · " + d.commandCount + " comandos"
                        return d.error || "Seleccione un análisis."
                    }
                }
            }

            // ================================================================
            // SEGMENTO 3: SOLVERS MULTIDOMINIO (EM 3D, PLC, VLSI/GDSII, RF IC, CAD, ARM/CACHE)
            // ================================================================
            ColumnLayout {
                id: multiPanel
                visible: root.activeTab === 3
                Layout.fillWidth: true; spacing: 8

                readonly property var multiSolvers: [
                    { k: "em3d_fdtd",     t: "EM 3D Yee FDTD — Cavidad PEC TE101" },
                    { k: "em3d_sphere",   t: "EM 3D Laplace — Capacitor esférico" },
                    { k: "em3d_coax_p2",  t: "EM 3D · FEM P2 coaxial (malla fija)" },
                    { k: "plc_motor",     t: "PLC IEC 61131-3 ST — Arranque Y-Δ" },
                    { k: "plc_ladder",    t: "PLC IEC 61131-3 Ladder — Contador" },
                    { k: "plc_blocks",    t: "PLC IEC 61131-3 Ladder — Bloques y temporizadores" },
                    { k: "vlsi_tcad",     t: "VLSI TCAD — Deal-Grove / 193 nm" },
                    { k: "vlsi_gdsii",    t: "VLSI GDSII v6.0 — DRC / LVS CMOS" },
                    { k: "rf_pll",        t: "PLL CD4046 — Lazo Tipo II" },
                    { k: "rf_dds",        t: "DDS AD9833 — 28 bits / DAC 10 bits" },
                    { k: "rf_ad633",      t: "AD633 — Modulador AM" },
                    { k: "cad_enclosure", t: "CAD B-Rep — Carcasa STEP AP214" },
                    { k: "cad_heatsink",  t: "CAD B-Rep — Disipador Al6061" },
                    { k: "ic_lm741",      t: "Silicio — LM741 (20 BJT)" },
                    { k: "arm_cortex_m",  t: "MCU — ARM Cortex-M Thumb" },
                    { k: "mem_cache",     t: "Memoria — Caché L1/L2 + SDRAM" },
                    { k: "em2d_coax",     t: "EM 2D — Coaxial 10 V · εr = 4,4" },
                    { k: "motor_cc",      t: "Motor CC — 12 V · 0,01 N·m" },
                    { k: "motor_lock",    t: "Motor CC — Rotor bloqueado 8 s" },
                    { k: "buck",          t: "Buck — 24 V · 50 % · 10 Ω" },
                    { k: "repair",        t: "Reparación — Soldadura fría" },
                    { k: "rf_dsb",        t: "AD633 — Doble banda lateral DSB-SC" },
                    { k: "em2d_plates",   t: "EM 2D — Placas paralelas · 2 V · εr = 2" },
                    { k: "three_phase",   t: "Trifásica — Estrella y triángulo" },
                    { k: "mcu_pic16",     t: "MCU — PIC16F84A 14-bit Mid-Range (BOM)" },
                    { k: "mcu_msp430",    t: "MCU — TI MSP430G2553 16-bit + LPM0 (BOM)" },
                    { k: "mcu_8051",      t: "CPU Clásico — Intel 8051 / MCS-51" },
                    { k: "fpga_nexys4",   t: "FPGA — Nexys 4 DDR Artix-7 + STA (BOM)" },
                    { k: "ic_74ls384n",   t: "IC BOM — 74LS384N Multiplicador Booth 8×1" },
                    { k: "inst_galv",     t: "Instrumento BOM — Galvanómetro + Wheatstone MNA" },
                    { k: "inst_sz02",     t: "Instrumento BOM — ANENG SZ02 True RMS (10 MΩ)" },
                    { k: "sens_mpx5050",  t: "Sensor BOM — MPX5050DP + ADS1115 (Educativo)" },
                    { k: "mem_l1l2l3",    t: "Arquitectura — Caché L1/L2/L3 + TLB + BHT" },
                    { k: "fpga_synth_pnr", t: "FPGA OSS CAD — Síntesis Yosys + PnR + STA" },
                    { k: "scada_bus",      t: "SCADA Industrial — Modbus TCP/RTU + MQTT + OPC-UA" },
                    { k: "em_fem_adaptive", t: "EM 3D — FEM NURBS P2 Adaptativo (Kelly h)" },
                    { k: "quantum_tcad",   t: "Quantum TCAD — GAAFET 3 nm (Schrödinger-Poisson + NEGF)" }
                ]

                function runSelectedMulti() {
                    if (!root.bridgeRef) return
                    var k = root.multiSelectedKey
                    if (k === "em3d_fdtd") root.multiResult = root.bridgeRef.v4SolveEm3d("fdtd", 1.0)
                    else if (k === "em3d_sphere") root.multiResult = root.bridgeRef.v4SolveEm3d("sphere", 2.0)
                    else if (k === "em3d_coax_p2") root.multiResult = root.bridgeRef.v4SolveEm3d("fem_coax_p2", 4.4)
                    else if (k === "plc_motor") root.multiResult = root.bridgeRef.v4RunPlc("motor_starter", 35, 10.0)
                    else if (k === "plc_ladder") root.multiResult = root.bridgeRef.v4RunPlc("conveyor_counter", 25, 20.0)
                    else if (k === "plc_blocks") root.multiResult = root.bridgeRef.v4RunPlc("ladder_blocks", 0, 0.0)
                    else if (k === "vlsi_tcad") root.multiResult = root.bridgeRef.v4SimulateVlsiTcad(true, 1000.0, 60.0, 193.0, 1.35)
                    else if (k === "vlsi_gdsii") root.multiResult = root.bridgeRef.v4AnalyzePanelGdsii(gdsCell.text)
                    else if (k === "rf_pll") root.multiResult = root.bridgeRef.v4SimulateRfIc("pll", 10000.0, 12000.0)
                    else if (k === "rf_dds") root.multiResult = root.bridgeRef.v4SimulateRfIc("dds", 100000.0, 25000000.0)
                    else if (k === "rf_ad633") root.multiResult = root.bridgeRef.v4SimulateRfIc("ad633_am", 4.0, 0.5)
                    else if (k === "cad_enclosure") root.multiResult = root.bridgeRef.v4GenerateParametricCad("enclosure", "ABS", 100, 70, 35, 8, 10)
                    else if (k === "cad_heatsink") root.multiResult = root.bridgeRef.v4GenerateParametricCad("heatsink", "Aluminum_6061", 80, 60, 30, 12, 15)
                    else if (k === "ic_lm741") root.multiResult = root.bridgeRef.v4ExpandIcTransistors("LM741")
                    else if (k === "arm_cortex_m") root.multiResult = root.bridgeRef.armCortexMRunDemo(10)
                    else if (k === "mem_cache") root.multiResult = root.bridgeRef.simulateMemoryHierarchyPreset("sequential")
                    else if (k === "em2d_coax") root.multiResult = root.bridgeRef.v4SolveEm2d("coax", 10, 4.4)
                    else if (k === "three_phase") root.multiResult = phases.compute()
                    else if (k === "em2d_plates") {
                        var density = Number(plateRho.text.replace(",", "."))
                        root.multiResult = plateRho.acceptableInput && isFinite(density)
                            ? root.bridgeRef.v4SolveEm2d("parallel_plate", 2, 2, density)
                            : { ok: false, error: "Introduzca una densidad de carga finita en C/m³." }
                    }
                    else if (k === "motor_cc" || k === "motor_lock") root.multiResult = root.bridgeRef.v4SimulateMotor(12, 0.01, k === "motor_lock")
                    else if (k === "buck") root.multiResult = root.bridgeRef.v4SimulatePowerConverter("buck", 24, 0.5, 10)
                    else if (k === "repair") root.multiResult = root.bridgeRef.v4SimulateFaultRepair("fault_cold_solder")
                    else if (k === "rf_dsb") root.multiResult = root.bridgeRef.v4SimulateRfIc("ad633_dsb_sc", 4, 0.5)
                    else if (k === "mcu_pic16") root.multiResult = root.bridgeRef.v4RunMcuMultiArch("pic16f84a", 10)
                    else if (k === "mcu_msp430") root.multiResult = root.bridgeRef.v4RunMcuMultiArch("msp430g2553", 10)
                    else if (k === "mcu_8051") root.multiResult = root.bridgeRef.v4RunMcuMultiArch("8051", 10)
                    else if (k === "fpga_nexys4") root.multiResult = root.bridgeRef.v4RunVhdlFpga("nexys4ddr", 48, 5, "E3,J15,H17")
                    else if (k === "ic_74ls384n") root.multiResult = root.bridgeRef.v4RunVhdlFpga("74ls384n", -25, 13, "")
                    else if (k === "inst_galv") root.multiResult = root.bridgeRef.v4SimulateVirtualInstrument("galvanometer", 1010.0, 100.0, 50.0)
                    else if (k === "inst_sz02") root.multiResult = root.bridgeRef.v4SimulateVirtualInstrument("aneng_sz02", 5.0, 100000.0, 2.0)
                    else if (k === "sens_mpx5050") root.multiResult = root.bridgeRef.v4SimulateSensor("mpx5050dp", 16.0, 5.0, "")
                    else if (k === "mem_l1l2l3") root.multiResult = root.bridgeRef.v4RunMcuMultiArch("mem_l1l2l3_vm", 16)
                    else if (k === "fpga_synth_pnr") root.multiResult = root.bridgeRef.v4FpgaSynthPnr("counter", "ice40", "top")
                    else if (k === "scada_bus") root.multiResult = root.bridgeRef.v4ScadaBusRun("tank_motor_hmi", 75.0, 16)
                    else if (k === "em_fem_adaptive") root.multiResult = root.bridgeRef.v4EmFemAdaptive("curved_coax", 2, 3, 2.25, "")
                    else if (k === "quantum_tcad") root.multiResult = root.bridgeRef.v4QuantumTcadRun("3nm", "gaafet", 12.0, 0.70)
                }

                RowLayout {
                    Layout.fillWidth: true; spacing: 6
                    ComboBox {
                        id: multiCombo
                        objectName: "multiSolverSelector"
                        Layout.fillWidth: true
                        implicitHeight: 30
                        model: multiPanel.multiSolvers
                        textRole: "t"
                        onCurrentIndexChanged: {
                            if (currentIndex >= 0 && currentIndex < multiPanel.multiSolvers.length) {
                                root.multiSelectedKey = multiPanel.multiSolvers[currentIndex].k
                                root.multiResult = ({})
                            }
                        }
                    }
                    FlatBtn {
                        objectName: "multiSolverExecute"
                        text: "Ejecutar"
                        active: true
                        onClicked: multiPanel.runSelectedMulti()
                    }
                }

                // (Los paneles NanoVNA-H4, tinySA Ultra y Reparación 3D viven debajo de multiSolverResult
                // para mantener los controles y resultados del solver seleccionado siempre visibles arriba.)

                ColumnLayout {
                    id: gdsPanel
                    objectName: "gdsiiExportPanel"
                    visible: root.multiSelectedKey === "vlsi_gdsii"
                    Layout.fillWidth: true
                    spacing: 6

                    readonly property string revision: visible && root.multiResult && root.multiResult.ok
                                                        ? (root.multiResult.exportRevision || "") : ""
                    property var saved: ({})
                    onRevisionChanged: {
                        saved = ({})
                        if (gdsZoom && gdsZoom.visible) gdsZoom.close()
                    }

                    function chooseFile(fileKind) {
                        if (!revision.length || gdsSave.visible) return
                        saved = ({})
                        // Do not reuse a previous name, extension or revision.
                        gdsSave.selectedFile = ""
                        gdsSave.pendingRevision = revision
                        gdsSave.fileKind = fileKind
                        gdsSave.open()
                    }

                    FileDialogs.FileDialog {
                        id: gdsSave
                        objectName: "gdsiiSaveDialog"
                        property string pendingRevision: ""
                        property string fileKind: "gds"
                        fileMode: FileDialogs.FileDialog.SaveFile
                        title: fileKind === "gds" ? "Guardar GDSII en un archivo nuevo" : "Guardar SVG en un archivo nuevo"
                        defaultSuffix: fileKind
                        nameFilters: fileKind === "gds" ? ["GDSII (*.gds)"] : ["Imagen vectorial (*.svg)"]
                        onAccepted: {
                            if (root.bridgeRef && gdsPanel.revision.length && pendingRevision === gdsPanel.revision)
                                gdsPanel.saved = root.bridgeRef.v4SavePanelGdsii(pendingRevision, fileKind, selectedFile)
                            else
                                gdsPanel.saved = { ok: false, error: "El análisis cambió. Ejecútelo de nuevo." }
                            pendingRevision = ""
                        }
                        onRejected: pendingRevision = ""
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        Label { text: "Celda"; color: root.fgMain; font.pixelSize: 12 }
                        TextField {
                            id: gdsCell
                            objectName: "gdsiiCellName"
                            Layout.fillWidth: true; implicitHeight: 28
                            font.family: "Consolas"; font.pixelSize: 12
                            text: "CMOS_INV_X1"; maximumLength: 32
                            validator: RegularExpressionValidator { regularExpression: /[A-Za-z0-9_$?]{1,32}/ }
                            onTextEdited: root.multiResult = ({})
                            onAccepted: multiPanel.runSelectedMulti()
                        }
                    }
                    Image {
                        id: gdsPreview
                        objectName: "gdsiiMaskPreview"
                        Layout.fillWidth: true; Layout.preferredWidth: 1
                        Layout.preferredHeight: Math.min(235, width * 2 / 3)
                        visible: gdsPanel.revision.length > 0 && status === Image.Ready
                        source: gdsPanel.revision.length ? (root.multiResult.maskPreview || "") : ""
                        cache: false
                        fillMode: Image.PreserveAspectFit
                        smooth: true
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        enabled: gdsPanel.revision.length > 0 && !gdsSave.visible
                        opacity: enabled ? 1.0 : 0.5
                        FlatBtn {
                            objectName: "gdsiiSaveBinary"
                            text: "Guardar GDSII…"
                            onClicked: gdsPanel.chooseFile("gds")
                        }
                        FlatBtn {
                            objectName: "gdsiiSaveSvg"
                            text: "Guardar SVG…"
                            onClicked: gdsPanel.chooseFile("svg")
                        }
                        FlatBtn {
                            id: enlargeMasks
                            objectName: "gdsiiEnlarge"
                            text: "Ampliar"
                            active: visualFocus
                            enabled: gdsPreview.visible && gdsPreview.status === Image.Ready
                            Accessible.name: "Ampliar máscara GDSII y leyenda a escala uno a uno"
                            onClicked: gdsZoom.open()
                        }
                    }

                    // Show the SVG at its intrinsic size, scrolling instead of
                    // scaling in narrow windows. No new analysis or file access.
                    Popup {
                        id: gdsZoom
                        objectName: "gdsiiZoom"
                        parent: Overlay.overlay
                        anchors.centerIn: parent
                        modal: true
                        focus: true
                        padding: 10
                        width: parent ? Math.max(0, Math.min(980, parent.width - 16)) : 0
                        height: parent ? Math.max(0, Math.min(700, parent.height - 16)) : 0
                        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
                        onOpened: {
                            maskViewport.contentX = 0
                            maskViewport.contentY = 0
                            maskViewport.forceActiveFocus()
                        }
                        onClosed: if (enlargeMasks.enabled && enlargeMasks.visible) enlargeMasks.forceActiveFocus()
                        background: Rectangle {
                            radius: 10
                            color: root.bgCard
                            border.color: root.hairline
                        }
                        contentItem: ColumnLayout {
                            spacing: 8
                            RowLayout {
                                Layout.fillWidth: true
                                Label {
                                    text: "Máscara · 1:1"
                                    color: root.fgMain
                                    font.pixelSize: 13
                                    font.weight: Font.DemiBold
                                    Layout.fillWidth: true
                                    elide: Text.ElideRight
                                }
                                FlatBtn {
                                    objectName: "gdsiiZoomLegend"
                                    text: "Leyenda"
                                    active: visualFocus
                                    visible: maskViewport.contentWidth > maskViewport.width
                                    onClicked: maskViewport.showLegend()
                                }
                                FlatBtn {
                                    objectName: "gdsiiZoomClose"
                                    text: "Cerrar"
                                    active: visualFocus
                                    Accessible.name: "Cerrar la vista ampliada de la máscara"
                                    onClicked: gdsZoom.close()
                                }
                            }
                            Flickable {
                                id: maskViewport
                                objectName: "gdsiiZoomViewport"
                                Layout.fillWidth: true
                                Layout.fillHeight: true
                                Layout.minimumWidth: 0
                                Layout.minimumHeight: 0
                                clip: true
                                contentWidth: maskAtScale.width
                                contentHeight: maskAtScale.height
                                boundsBehavior: Flickable.StopAtBounds
                                activeFocusOnTab: true
                                Accessible.name: "Máscara «" + gdsCell.text + "» a escala uno a uno"
                                Accessible.description: "Use las flechas para recorrer el diseño, Inicio para volver al título, Fin para ver la leyenda y Escape para cerrar."
                                ScrollBar.vertical: ScrollBar {}
                                ScrollBar.horizontal: ScrollBar {}
                                function showLegend() {
                                    contentX = Math.max(0, contentWidth - width)
                                    contentY = 0
                                    forceActiveFocus()
                                }
                                Keys.onLeftPressed: contentX = Math.max(0, contentX - 48)
                                Keys.onRightPressed: contentX = Math.max(0, Math.min(contentWidth - width, contentX + 48))
                                Keys.onUpPressed: contentY = Math.max(0, contentY - 48)
                                Keys.onDownPressed: contentY = Math.max(0, Math.min(contentHeight - height, contentY + 48))
                                Keys.onPressed: event => {
                                    if (event.key === Qt.Key_Home) {
                                        contentX = 0
                                        contentY = 0
                                    } else if (event.key === Qt.Key_End) {
                                        showLegend()
                                    } else return
                                    event.accepted = true
                                }
                                Image {
                                    id: maskAtScale
                                    objectName: "gdsiiZoomImage"
                                    source: gdsZoom.visible && gdsPreview.status === Image.Ready ? gdsPreview.source : ""
                                    cache: false
                                    fillMode: Image.Pad
                                    Accessible.role: Accessible.Graphic
                                    Accessible.name: "Contornos y leyenda de las capas GDSII"
                                }
                            }
                        }
                    }
                    Label {
                        objectName: "gdsiiSaveStatus"
                        Layout.fillWidth: true
                        wrapMode: Text.WrapAnywhere; textFormat: Text.PlainText
                        font.pixelSize: 11
                        color: gdsPanel.saved.ok ? root.goodText : (gdsPanel.saved.error ? root.alertText : root.fgMuted)
                        text: gdsPanel.saved.ok ? ("Guardado: " + gdsPanel.saved.path + " · " + gdsPanel.saved.bytes + " B")
                            : (gdsPanel.saved.error || (gdsPreview.status === Image.Error
                               ? "No se pudo mostrar la vista. Puede guardar el SVG para abrirlo por separado."
                               : "Se guardará un archivo nuevo. No se reemplazan archivos existentes."))
                    }
                }


                RowLayout {
                    visible: root.multiSelectedKey === "em2d_plates"
                    Layout.fillWidth: true
                    Label { text: "ρ (C/m³)"; color: root.fgMain }
                    TextField {
                        id: plateRho
                        Layout.fillWidth: true; implicitHeight: 28
                        font.family: "Consolas"; font.pixelSize: 12
                        text: "1.416670050048e-10"
                        validator: RegularExpressionValidator {
                            regularExpression: /[+-]?(?:\d+(?:[.,]\d*)?|[.,]\d+)(?:[eE][+-]?\d+)?/
                        }
                        onTextEdited: root.multiResult = ({})
                        onAccepted: multiPanel.runSelectedMulti()
                    }
                }
                Label {
                    visible: root.multiSelectedKey === "em2d_plates"
                    Layout.fillWidth: true; wrapMode: Text.Wrap
                    color: root.fgMain; font.pixelSize: 11
                    text: "Carga uniforme con signo. Use 0 para Laplace o un valor distinto de 0 para Poisson."
                }

                ColumnLayout {
                    id: phases
                    objectName: "threePhasePanel"
                    visible: root.multiSelectedKey === "three_phase"
                    Layout.fillWidth: true
                    spacing: 6
                    readonly property bool isDelta: phaseMode.currentIndex === 2
                    function invalidate() { root.multiResult = ({}) }
                    function submit() { multiPanel.runSelectedMulti() }

                    component ImpedanceField: TextField {
                        required property var editor
                        Layout.fillWidth: true
                        Layout.minimumWidth: 50
                        Layout.preferredWidth: 96
                        implicitHeight: 30
                        font.family: "Consolas"; font.pixelSize: 12
                        selectByMouse: true
                        validator: RegularExpressionValidator {
                            regularExpression: /[+-]?(?:\d+(?:[.,]\d*)?|[.,]\d+)(?:[eE][+-]?\d+)?/
                        }
                        onTextEdited: editor.invalidate()
                        onAccepted: editor.submit()
                    }

                    function compute() {
                        var mode = ["Y", "Y_floating", "delta"][phaseMode.currentIndex]
                        if (!mode) return { ok: false, error: "Seleccione una conexión." }
                        var inputs = [phaseVoltage, ra, xa, rb, xb, rc, xc]
                        var values = []
                        for (var i = 0; i < inputs.length; ++i) {
                            var field = inputs[i]
                            var n = Number(field.text.replace(",", "."))
                            if (field.text.trim() === "" || !field.acceptableInput || !isFinite(n))
                                return { ok: false, error: "Revise " + field.Accessible.name + ": escriba un número finito." }
                            values.push(n)
                        }
                        if (values[0] <= 0)
                            return { ok: false, error: "La tensión entre líneas debe ser positiva." }
                        for (var j = 1; j < values.length; j += 2) {
                            if (values[j] < 0 || (values[j] === 0 && values[j+1] === 0))
                                return { ok: false, error: "Cada rama requiere R ≥ 0 y una impedancia distinta de cero." }
                        }
                        return root.bridgeRef.v4SolveThreePhase(mode, values[0], values[1], values[2],
                                                               values[3], values[4], values[5], values[6])
                    }

                    function displayResult(r) {
                        function fmt(n) {
                            if (n === null || n === undefined || !isFinite(n)) return "no aplica"
                            var mag = Math.abs(n)
                            return ((mag > 0 && mag < 0.0001) || mag >= 1e7
                                ? n.toExponential(3) : Number(n.toPrecision(7)).toString()).replace(".", ",")
                        }
                        var branches = r.deltaLoad ? "AB / BC / CA" : "A / B / C"
                        var rows = [
                            "Tensión entre líneas: " + fmt(r.vLineRmsV) + " V RMS",
                            "V (" + branches + "): " + [r.vBranchARmsV, r.vBranchBRmsV, r.vBranchCRmsV].map(fmt).join(" / ") + " V RMS",
                            "I (A / B / C): " + [r.iLineA, r.iLineB, r.iLineC].map(fmt).join(" / ") + " A RMS"
                        ]
                        if (r.deltaLoad) rows.push("Neutro: no aplica en triángulo")
                        else {
                            rows.push("Corriente de neutro: " + fmt(r.neutralCurrentA) + " A" + (r.floatingNeutral ? " (abierto)" : ""))
                            rows.push("Desplazamiento de neutro: " + fmt(r.neutralShiftRmsV) + " V RMS")
                        }
                        rows.push("P: " + fmt(r.activePowerW) + " W    Q: " + fmt(r.reactivePowerVar) + " var")
                        var validFactor = r.powerFactorDefined !== false &&
                                          typeof r.powerFactor === "number" && isFinite(r.powerFactor)
                        rows.push("|ΣS|: " + fmt(r.apparentPowerVA) + " VA    FP neto: " +
                                  (validFactor ? fmt(r.powerFactor) : "no definido"))
                        rows.push("Desequilibrio de corriente: " + fmt(r.unbalancePct) + " %")
                        rows.push("Residuo de corrientes: " + fmt(r.kclResidualA) + " A")
                        return rows.join("\n")
                    }

                    ComboBox {
                        id: phaseMode
                        objectName: "threePhaseConnection"
                        Accessible.name: "Conexión trifásica"
                        Layout.fillWidth: true
                        implicitHeight: 31
                        model: ["Y · Neutro conectado", "Y · Neutro abierto", "Δ · Triángulo"]
                        onCurrentIndexChanged: if (phases.visible) root.multiResult = ({})
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        Label { text: "V entre líneas (RMS)"; color: root.fgMain; font.pixelSize: 12 }
                        ImpedanceField {
                            id: phaseVoltage
                            editor: phases
                            objectName: "threePhaseVoltage"
                            Accessible.name: "tensión entre líneas en voltios RMS"
                            text: "207,84609690826525"
                        }
                    }
                    GridLayout {
                        columns: 3
                        Layout.fillWidth: true
                        columnSpacing: 8; rowSpacing: 4
                        Label { text: "Rama"; color: root.fgMuted; font.pixelSize: 11 }
                        Label { text: "R (Ω)"; color: root.fgMuted; font.pixelSize: 11 }
                        Label { text: "X (Ω)"; color: root.fgMuted; font.pixelSize: 11 }
                        Label { text: phases.isDelta ? "AB" : "A"; color: root.fgMain }
                        ImpedanceField { id: ra; editor: phases; objectName: "threePhaseRA"; Accessible.name: phases.isDelta ? "R de AB" : "R de A"; text: "10" }
                        ImpedanceField { id: xa; editor: phases; objectName: "threePhaseXA"; Accessible.name: phases.isDelta ? "X de AB" : "X de A"; text: "0" }
                        Label { text: phases.isDelta ? "BC" : "B"; color: root.fgMain }
                        ImpedanceField { id: rb; editor: phases; objectName: "threePhaseRB"; Accessible.name: phases.isDelta ? "R de BC" : "R de B"; text: "20" }
                        ImpedanceField { id: xb; editor: phases; objectName: "threePhaseXB"; Accessible.name: phases.isDelta ? "X de BC" : "X de B"; text: "0" }
                        Label { text: phases.isDelta ? "CA" : "C"; color: root.fgMain }
                        ImpedanceField { id: rc; editor: phases; objectName: "threePhaseRC"; Accessible.name: phases.isDelta ? "R de CA" : "R de C"; text: "30" }
                        ImpedanceField { id: xc; editor: phases; objectName: "threePhaseXC"; Accessible.name: phases.isDelta ? "X de CA" : "X de C"; text: "0" }
                    }
                    Label {
                        Layout.fillWidth: true; wrapMode: Text.Wrap
                        color: root.fgMuted; font.pixelSize: 11
                        text: "Fuente equilibrada. X positiva: bobina; X negativa: capacitor. El cálculo no altera los cables del banco."
                    }
                }

                Rectangle { Layout.fillWidth: true; Layout.preferredHeight: 1; color: root.hairline }

                Label {
                    objectName: "multiSolverResult"
                    function tcadResult(r) {
                        const p = r.implantProfile
                        function n(x) { return Number(x).toPrecision(5).replace(".", ",") }
                        return [
                            "Implante tras el recocido",
                            "Superficie C(0): " + n(p.surfaceConcentrationCm3) + " cm⁻³",
                            "Pico en la malla: " + n(p.peakConcentrationCm3) + " cm⁻³",
                            "Profundidad del pico: " + n(p.peakDepthUm) + " µm",
                            "Paso de malla: " + n(1000 * p.meshPitchUm) + " nm",
                            r.junctionPresent ? "Unión: " + n(r.junctionDepthUm) + " µm" : "Sin unión",
                            r.sheetResistanceOhmSq === null ? "Hoja: circuito abierto" :
                                "Resistencia de hoja: " + n(r.sheetResistanceOhmSq) + " Ω/□",
                            "Dosis inicial → final (cm⁻²):",
                            n(r.initialDoseCm2) + " → " + n(r.finalDoseCm2),
                            "Error de conservación: " + n(r.doseConservationErrorPct) + " %",
                            "Óxido: " + n(r.oxideThicknessNm) + " nm",
                            "B/A: " + n(r.dealGroveLinearUmHr) + " µm/h",
                            "B: " + n(r.dealGroveParabolicUm2Hr) + " µm²/h",
                            "Rayleigh: " + n(r.rayleighResolutionNm) + " nm",
                            "Profundidad de foco: " + n(r.depthOfFocusNm) + " nm",
                            "Contraste aéreo: " + n(r.aerialContrast),
                            "Ancho impreso: " + n(r.printedCdNm) + " nm"
                        ].join("\n")
                    }
                    Layout.fillWidth: true; wrapMode: Text.Wrap
                    font.family: "Consolas"; font.pixelSize: 11; color: root.fgMain
                    text: {
                        var r = root.multiResult
                        if (!r || Object.keys(r).length === 0)
                            return "Seleccione un solver multidominio y pulse Ejecutar."
                        if (r.ok === false)
                            return "Error: " + (r.error || "ejecución fallida")
                        if (root.multiSelectedKey === "three_phase") return phases.displayResult(r)
                        if (root.multiSelectedKey === "vlsi_tcad" && r.implantProfile) return tcadResult(r)
                        if (root.multiSelectedKey === "em3d_coax_p2") {
                            if (r.mode !== "coax_3d_tet_p2" || typeof r.residualNorm !== "number"
                                    || !(r.residualNorm >= 0 && r.residualNorm < 1e-10)
                                    || !Number.isFinite(r.capacitanceNumericalF)
                                    || !Number.isFinite(r.capacitanceAnalyticalF)
                                    || !Number.isFinite(r.relErrorPct))
                                return "Error: no hay una solución FEM P2 convergente."
                            return "Coaxial electrostático P2, malla fija\n"
                                + "Radios 2 y 6 mm; longitud 20 mm; 10 V; εr = 4,4\n"
                                + "Capacitancia FEM: " + (r.capacitanceNumericalF * 1e12).toFixed(4)
                                + " pF\nCapacitancia analítica: " + (r.capacitanceAnalyticalF * 1e12).toFixed(4)
                                + " pF\nError: " + r.relErrorPct.toFixed(4) + " %"
                                + "\nResiduo relativo: " + r.residualNorm.toExponential(2)
                                + " · " + r.pcgIterations + " iteraciones\n"
                                + r.nodeCount + " nodos · " + r.tetCount + " tetraedros"
                        }
                        const fields = resultDetails.fields(r)
                        let lines = []
                        for (const key of fields.slice(0, 12))
                            lines.push(key + ": " + resultDetails.preview(r[key]))
                        if (fields.length > 12)
                            lines.push("Resumen: 12 de " + fields.length + " campos. Abra el resultado completo.")
                        return lines.join("\n")
                    }
                }

                FlatBtn {
                    id: openResultDetails
                    objectName: "multiDetailsOpen"
                    visible: resultDetails.fields(root.multiResult).length > 0
                    text: "Ver resultado completo"
                    onClicked: resultDetails.open()
                }

                Popup {
                    id: resultDetails
                    objectName: "multiDetailsPopup"
                    parent: Overlay.overlay
                    anchors.centerIn: parent
                    width: parent ? Math.min(650, parent.width - 16) : 0
                    height: parent ? Math.min(540, parent.height - 16) : 0
                    padding: 10
                    modal: true; focus: true
                    closePolicy: Popup.CloseOnEscape
                    property var path: []
                    property int page: 0
                    property int pageSize: 12
                    readonly property var node: path.reduce((value, key) => value ? value[key] : undefined, root.multiResult)
                    readonly property var keys: Array.isArray(node) ? null : fields(node)
                    readonly property int count: Array.isArray(node) ? node.length
                        : typeof node === "string" ? Math.ceil(node.length / 500) : keys.length
                    readonly property int start: page * pageSize
                    readonly property int stop: Math.min(start + pageSize, count)
                    function fields(value) {
                        // Internal export capability and encoded image are not
                        // result fields; the mask has its own image viewer.
                        return value && typeof value === "object"
                            ? Object.keys(value).filter(key => key !== "maskPreview" && key !== "exportRevision") : []
                    }
                    function propertyKey(index) { return keys === null ? index : keys[index] }
                    function preview(value) {
                        if (Array.isArray(value)) return value.length + " elementos"
                        if (value && typeof value === "object") {
                            const keys = fields(value)
                            if (keys.length <= 6 && keys.every(k => value[k] === null
                                    || ["number","boolean"].includes(typeof value[k])
                                    || (typeof value[k] === "string" && value[k].length < 40)))
                                return JSON.stringify(value)
                            return keys.length + " campos"
                        }
                        if (typeof value === "string" && value.length > 160) return value.slice(0,160) + "… (ver detalle)"
                        return value === null ? "null (sin valor)" : String(value)
                    }
                    function navigate(key) {
                        page = 0
                        path = path.concat([key])
                        resultScroll.contentItem.contentY = 0
                        resultBack.forceActiveFocus()
                    }
                    function previousLevel() {
                        page = 0
                        path = path.slice(0, -1)
                        resultScroll.contentItem.contentY = 0
                        if (!path.length) resultClose.forceActiveFocus()
                    }
                    onOpened: resultClose.forceActiveFocus()
                    onClosed: if (openResultDetails.visible) openResultDetails.forceActiveFocus()
                    Connections {
                        target: root
                        function onMultiResultChanged() {
                            resultDetails.path = []
                            resultDetails.page = 0
                            if (resultDetails.visible) resultDetails.close()
                        }
                    }
                    background: Rectangle {
                        radius: 10
                        color: root.bgCard
                        border.color: root.hairline
                    }
                    contentItem: ColumnLayout {
                        spacing: 6
                        RowLayout {
                            Layout.fillWidth: true
                            Label {
                                Layout.fillWidth: true
                                text: "Resultado completo"
                                color: root.fgMain; font.pixelSize: 14; font.bold: true
                            }
                            FlatBtn {
                                id: resultClose
                                objectName: "multiDetailsClose"
                                text: "Cerrar"
                                onClicked: resultDetails.close()
                            }
                        }
                        Label {
                            Layout.fillWidth: true
                            wrapMode: Text.WrapAnywhere; textFormat: Text.PlainText
                            color: root.fgMuted
                            text: "Resultado" + (resultDetails.path.length ? " › " + resultDetails.path.join(" › ") : "")
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            FlatBtn {
                                id: resultBack
                                objectName: "multiDetailsBack"
                                text: "Subir"
                                Accessible.name: "Subir un nivel del resultado"
                                enabled: resultDetails.path.length > 0
                                onClicked: resultDetails.previousLevel()
                            }
                            Label {
                                objectName: "multiDetailsStatus"
                                Layout.fillWidth: true; color: root.fgMain; wrapMode: Text.Wrap
                                text: resultDetails.count === 0 ? "Sin elementos"
                                    : (resultDetails.start + 1) + "–" + resultDetails.stop + " de " + resultDetails.count
                            }
                            FlatBtn {
                                objectName: "multiDetailsPrev"
                                text: "‹"; Accessible.name: "Página anterior de resultados"
                                enabled: resultDetails.page > 0
                                onClicked: { --resultDetails.page; resultScroll.contentItem.contentY = 0 }
                            }
                            FlatBtn {
                                objectName: "multiDetailsNext"
                                text: "›"; Accessible.name: "Página siguiente de resultados"
                                enabled: resultDetails.stop < resultDetails.count
                                onClicked: { ++resultDetails.page; resultScroll.contentItem.contentY = 0 }
                            }
                        }
                        ScrollView {
                            id: resultScroll
                            Layout.fillWidth: true; Layout.fillHeight: true
                            contentWidth: availableWidth
                            clip: true
                            ColumnLayout {
                                width: resultScroll.availableWidth
                                spacing: 3
                                Repeater {
                                    objectName: "multiDetailsRows"
                                    model: Math.max(0, resultDetails.stop - resultDetails.start)
                                    delegate: RowLayout {
                                        required property int index
                                        readonly property int idx: resultDetails.start + index
                                        readonly property bool segment: typeof resultDetails.node === "string"
                                        readonly property var key: segment ? (idx * 500 + 1) + "…" : resultDetails.propertyKey(idx)
                                        readonly property var value: segment ? resultDetails.node.slice(idx * 500, (idx+1)*500)
                                            : resultDetails.node && resultDetails.node[key]
                                        readonly property bool expandable: !segment
                                            && ((value !== null && typeof value === "object")
                                                || (typeof value === "string" && value.length > 160))
                                        Layout.fillWidth: true
                                        Label {
                                            objectName: "multiDetailsValue" + index
                                            Layout.fillWidth: true
                                            wrapMode: Text.WrapAnywhere; textFormat: Text.PlainText
                                            font.pixelSize: 12; color: root.fgMain
                                            text: key + ": " + (segment ? value : resultDetails.preview(value))
                                        }
                                        FlatBtn {
                                            objectName: "multiDetailsDrill" + index
                                            visible: expandable
                                            text: "Abrir"
                                            Accessible.name: "Inspeccionar " + key
                                            onClicked: resultDetails.navigate(key)
                                        }
                                    }
                                }
                            }
                        }
                    }
                }

                // Panel en vivo de Firmware Real NanoVNA-H4 v1.2.46 (STM32F303 Cortex-M4F, win32-shm 480x320)
                ColumnLayout {
                    id: vnaLiveBox
                    objectName: "vnaFirmwareLiveBox"
                    Layout.fillWidth: true
                    spacing: 5
                    readonly property string fwState: (root.bridgeRef && root.bridgeRef.vnaFirmwareState) ? root.bridgeRef.vnaFirmwareState : "off"
                    readonly property bool fwActive: fwState !== "off"
                    Rectangle { Layout.fillWidth: true; height: 1; color: root.hairline }
                    RowLayout {
                        Layout.fillWidth: true; spacing: 6
                        Label {
                            Layout.fillWidth: true
                            text: "NanoVNA-H4 · Firmware Real (" + vnaLiveBox.fwState + ")"
                            font.pixelSize: 12; font.weight: Font.DemiBold; color: root.fgMain
                        }
                        FlatBtn {
                            objectName: "vnaFwToggleBtn"
                            text: vnaLiveBox.fwActive ? "Detener FW" : "Iniciar FW Real"
                            active: Boolean(root.bridgeRef && root.bridgeRef.vnaFirmwareLive)
                            onClicked: {
                                if (!root.bridgeRef) return
                                if (vnaLiveBox.fwActive) root.bridgeRef.stopVnaFirmwareVm(true)
                                else root.bridgeRef.startVnaFirmwareVm(18431)
                            }
                        }
                        FlatBtn {
                            objectName: "vnaFwView3dBtn"
                            text: "Ver 3D"
                            onClicked: root.focusVna3d()
                        }
                    }
                    Rectangle {
                        Layout.fillWidth: true
                        height: 156
                        radius: 6
                        color: "#0E121A"
                        border.width: 1
                        border.color: root.hairline
                        visible: vnaLiveBox.fwActive
                        Image {
                            id: vnaFwLiveImage
                            objectName: "vnaFwLiveImage"
                            anchors.fill: parent
                            anchors.margins: 3
                            fillMode: Image.PreserveAspectFit
                            cache: false
                            source: (vnaLiveBox.fwActive && root.bridgeRef) ? ("image://labscreens/vna?" + root.bridgeRef.vnaFirmwareTick) : ""
                            MouseArea {
                                objectName: "vnaFwTouchArea"
                                anchors.fill: parent
                                cursorShape: Qt.PointingHandCursor
                                onClicked: mouse => {
                                    if (!root.bridgeRef) return
                                    const pw = vnaFwLiveImage.paintedWidth > 0 ? vnaFwLiveImage.paintedWidth : vnaFwLiveImage.width
                                    const ph = vnaFwLiveImage.paintedHeight > 0 ? vnaFwLiveImage.paintedHeight : vnaFwLiveImage.height
                                    const ox = (vnaFwLiveImage.width - pw) * 0.5
                                    const oy = (vnaFwLiveImage.height - ph) * 0.5
                                    const u = Math.max(0, Math.min(1, (mouse.x - ox) / Math.max(1, pw)))
                                    const v = Math.max(0, Math.min(1, (mouse.y - oy) / Math.max(1, ph)))
                                    root.bridgeRef.firmwareVmTouch("nanovna_h4", Math.round(u * 479), Math.round(v * 319))
                                }
                            }
                        }
                    }
                    Flow {
                        Layout.fillWidth: true; spacing: 4
                        visible: vnaLiveBox.fwActive
                        FlatBtn { text: "50 Ω"; active: root.bridgeRef && root.bridgeRef.vnaFirmwareDut === "load50"; onClicked: root.bridgeRef.sendVnaDut("load50") }
                        FlatBtn { text: "Abierto"; active: root.bridgeRef && root.bridgeRef.vnaFirmwareDut === "open"; onClicked: root.bridgeRef.sendVnaDut("open") }
                        FlatBtn { text: "Corto"; active: root.bridgeRef && root.bridgeRef.vnaFirmwareDut === "short"; onClicked: root.bridgeRef.sendVnaDut("short") }
                        FlatBtn { text: "RC 50Ω+100pF"; active: root.bridgeRef && root.bridgeRef.vnaFirmwareDut === "rc_series 50 100"; onClicked: root.bridgeRef.sendVnaDut("rc_series 50 100") }
                        FlatBtn { text: "Carga del banco"; onClicked: root.bridgeRef.bindVnaDutFromBench() }
                        FlatBtn {
                            objectName: "vnaFwPushTableBtn"
                            text: "Tabla S11/S21 banco"
                            onClicked: {
                                if (!root.bridgeRef) return
                                root.multiResult = root.bridgeRef.pushBenchVnaTableToFirmware("H:0:2", "H:0:8", "H:0:14", 10e6, 50e6)
                            }
                        }
                        FlatBtn { text: "◀"; onClicked: root.bridgeRef.sendVnaPress("LEFT") }
                        FlatBtn { text: "● Jog"; onClicked: root.bridgeRef.sendVnaPress("PUSH") }
                        FlatBtn { text: "▶"; onClicked: root.bridgeRef.sendVnaPress("RIGHT") }
                        FlatBtn { text: "Menú táctil"; onClicked: root.bridgeRef.firmwareVmTouch("nanovna_h4", 440, 20) }
                        FlatBtn { text: "Marker 1"; onClicked: root.bridgeRef.executeVnaShell("marker 1 on", 5000) }
                        FlatBtn { text: "Recall 0"; onClicked: root.bridgeRef.executeVnaShell("recall 0", 5000) }
                        FlatBtn {
                            text: "CAL off + Sweep"
                            onClicked: {
                                if (!root.bridgeRef) return
                                root.bridgeRef.executeVnaShell("pause", 8000)
                                root.bridgeRef.executeVnaShell("cal off", 8000)
                                root.bridgeRef.executeVnaShell("sweep 10000000 50000000 11", 8000)
                                root.bridgeRef.executeVnaShell("resume", 8000)
                            }
                        }
                    }
                }

                // Panel en vivo de Firmware Real tinySA Ultra (STM32F303 Cortex-M4F, win32-shm 480x320)
                ColumnLayout {
                    id: saLiveBox
                    objectName: "saFirmwareLiveBox"
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    spacing: 5
                    readonly property string fwState: (root.bridgeRef && root.bridgeRef.saFirmwareState) ? root.bridgeRef.saFirmwareState : "off"
                    readonly property bool fwActive: fwState !== "off"
                    Rectangle { Layout.fillWidth: true; height: 1; color: root.hairline }
                    RowLayout {
                        Layout.fillWidth: true; Layout.minimumWidth: 0; spacing: 6
                        Label {
                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            elide: Text.ElideRight
                            text: "tinySA Ultra · FW (" + saLiveBox.fwState + ")"
                            font.pixelSize: 12; font.weight: Font.DemiBold; color: root.fgMain
                        }
                        FlatBtn {
                            objectName: "saFwToggleBtn"
                            text: saLiveBox.fwActive ? "Detener FW" : "Iniciar FW Real"
                            active: Boolean(root.bridgeRef && root.bridgeRef.saFirmwareLive)
                            onClicked: {
                                if (!root.bridgeRef) return
                                if (saLiveBox.fwActive) root.bridgeRef.stopSaFirmwareVm(true)
                                else root.bridgeRef.startSaFirmwareVm(18435)
                            }
                        }
                        FlatBtn {
                            objectName: "saFwView3dBtn"
                            text: "Ver 3D"
                            onClicked: root.focusSa3d()
                        }
                    }
                    Label {
                        Layout.fillWidth: true
                        visible: saLiveBox.fwActive
                        font.pixelSize: 10
                        color: (root.bridgeRef && root.bridgeRef.saFirmwareError) ? root.alertText : root.fgMuted
                        wrapMode: Text.Wrap
                        text: {
                            if (!root.bridgeRef) return ""
                            if (root.bridgeRef.saFirmwareError) return root.bridgeRef.saFirmwareError
                            return root.bridgeRef.saFirmwareBadge + " · " + root.bridgeRef.saFirmwareFrames
                                   + " frames (" + Number(root.bridgeRef.saFirmwareFps).toFixed(1) + " FPS)"
                        }
                    }
                    Rectangle {
                        Layout.fillWidth: true
                        height: 156
                        radius: 6
                        color: "#0E121A"
                        border.width: 1
                        border.color: root.hairline
                        visible: saLiveBox.fwActive
                        Image {
                            id: saFwLiveImage
                            objectName: "saFwLiveImage"
                            anchors.fill: parent
                            anchors.margins: 3
                            fillMode: Image.PreserveAspectFit
                            cache: false
                            source: (saLiveBox.fwActive && root.bridgeRef) ? ("image://labscreens/sa?" + root.bridgeRef.saFirmwareTick) : ""
                            MouseArea {
                                objectName: "saFwTouchArea"
                                anchors.fill: parent
                                cursorShape: Qt.PointingHandCursor
                                onClicked: mouse => {
                                    if (!root.bridgeRef) return
                                    const pw = saFwLiveImage.paintedWidth > 0 ? saFwLiveImage.paintedWidth : saFwLiveImage.width
                                    const ph = saFwLiveImage.paintedHeight > 0 ? saFwLiveImage.paintedHeight : saFwLiveImage.height
                                    const ox = (saFwLiveImage.width - pw) * 0.5
                                    const oy = (saFwLiveImage.height - ph) * 0.5
                                    const u = Math.max(0, Math.min(1, (mouse.x - ox) / Math.max(1, pw)))
                                    const v = Math.max(0, Math.min(1, (mouse.y - oy) / Math.max(1, ph)))
                                    root.bridgeRef.firmwareVmTouch("tinysa_ultra", Math.round(u * 479), Math.round(v * 319))
                                }
                            }
                        }
                    }
                    Flow {
                        Layout.fillWidth: true; spacing: 4
                        visible: saLiveBox.fwActive
                        FlatBtn {
                            objectName: "saFwPushFftBtn"
                            text: "Espectro FFT del banco"
                            onClicked: {
                                if (!root.bridgeRef) return
                                root.multiResult = root.bridgeRef.sendSaSpectrumFromBench()
                            }
                        }
                        FlatBtn { text: "◀"; onClicked: root.bridgeRef.firmwareVmControl("tinysa_ultra", "SA_BTN_LEFT", 0, false) }
                        FlatBtn { text: "● Jog"; onClicked: root.bridgeRef.firmwareVmControl("tinysa_ultra", "SA_BTN_PUSH", 0, false) }
                        FlatBtn { text: "▶"; onClicked: root.bridgeRef.firmwareVmControl("tinysa_ultra", "SA_BTN_RIGHT", 0, false) }
                        FlatBtn { text: "Menú táctil"; onClicked: root.bridgeRef.firmwareVmTouch("tinysa_ultra", 440, 20) }
                        FlatBtn { text: "Sweep 100k–900M"; onClicked: root.bridgeRef.executeSaShell("sweep 100000 900000000", 5000) }
                        FlatBtn { text: "RBW Auto"; onClicked: root.bridgeRef.executeSaShell("rbw auto", 5000) }
                        FlatBtn { text: "RBW 10 kHz"; onClicked: root.bridgeRef.executeSaShell("rbw 10", 5000) }
                        FlatBtn { text: "Marker Peak"; onClicked: root.bridgeRef.executeSaShell("marker 1 peak", 5000) }
                        FlatBtn { text: "Pause"; onClicked: root.bridgeRef.executeSaShell("pause", 5000) }
                        FlatBtn { text: "Resume"; onClicked: root.bridgeRef.executeSaShell("resume", 5000) }
                        FlatBtn { text: "CAL 30 MHz"; onClicked: root.bridgeRef.executeSaShell("caloutput 30", 5000) }
                        FlatBtn { text: "CAL Off"; onClicked: root.bridgeRef.executeSaShell("caloutput off", 5000) }
                        FlatBtn { text: "Atten Auto"; onClicked: root.bridgeRef.executeSaShell("attenuate auto", 5000) }
                        FlatBtn { text: "LNA On"; onClicked: root.bridgeRef.executeSaShell("lna on", 5000) }
                        FlatBtn { text: "LNA Off"; onClicked: root.bridgeRef.executeSaShell("lna off", 5000) }
                    }
                }

                // Barra de Reparación 3D en Vivo sobre la protoboard activa (con enclavamientos de energía y ESD)
                ColumnLayout {
                    id: liveReworkBox
                    objectName: "liveRework3dBox"
                    Layout.fillWidth: true
                    spacing: 5
                    Rectangle { Layout.fillWidth: true; height: 1; color: root.hairline }
                    RowLayout {
                        Layout.fillWidth: true; spacing: 6
                        Label {
                            Layout.fillWidth: true
                            text: "Reparación 3D en Vivo · " + ((root.bridgeRef && root.bridgeRef.selectedCompId) ? root.bridgeRef.selectedCompId : "R1") +
                                  ((root.bridgeRef && root.bridgeRef.benchReworkEsdConnected) ? " · ESD OK" : " · Sin ESD")
                            font.pixelSize: 12; font.weight: Font.DemiBold; color: root.fgMain
                        }
                    }
                    Flow {
                        Layout.fillWidth: true; spacing: 4
                        readonly property string targetId: (root.bridgeRef && root.bridgeRef.selectedCompId) ? root.bridgeRef.selectedCompId : "R1"
                        FlatBtn {
                            objectName: "reworkIrBtn"
                            text: "Cámara IR"
                            onClicked: if (root.bridgeRef) root.multiResult = root.bridgeRef.applyReworkTool(parent.targetId, "tool_ir_cam")
                        }
                        FlatBtn {
                            objectName: "reworkMicroBtn"
                            text: "Microscopio 3×"
                            onClicked: if (root.bridgeRef) root.multiResult = root.bridgeRef.applyReworkTool(parent.targetId, "tool_microscope_3x")
                        }
                        FlatBtn {
                            objectName: "reworkContBtn"
                            text: "Continuidad"
                            onClicked: if (root.bridgeRef) root.multiResult = root.bridgeRef.applyReworkTool(parent.targetId, "tool_multimeter_cont")
                        }
                        FlatBtn {
                            objectName: "reworkEsdBtn"
                            text: "Pulsera ESD"
                            active: Boolean(root.bridgeRef && root.bridgeRef.benchReworkEsdConnected)
                            onClicked: if (root.bridgeRef) root.multiResult = root.bridgeRef.applyReworkTool(parent.targetId, "tool_esd_strap")
                        }
                        FlatBtn {
                            objectName: "reworkFluxBtn"
                            text: "Flux RMA"
                            onClicked: if (root.bridgeRef) root.multiResult = root.bridgeRef.applyReworkTool(parent.targetId, "tool_flux_pen")
                        }
                        FlatBtn {
                            objectName: "reworkIronBtn"
                            text: "Cautín 350 °C"
                            onClicked: if (root.bridgeRef) root.multiResult = root.bridgeRef.applyReworkTool(parent.targetId, "tool_iron")
                        }
                        FlatBtn {
                            objectName: "reworkWickBtn"
                            text: "Malla desoldar"
                            onClicked: if (root.bridgeRef) root.multiResult = root.bridgeRef.applyReworkTool(parent.targetId, "tool_solder_wick")
                        }
                        FlatBtn {
                            objectName: "reworkTweezersBtn"
                            text: "Pinza ESD"
                            onClicked: if (root.bridgeRef) root.multiResult = root.bridgeRef.applyReworkTool(parent.targetId, "tool_tweezers")
                        }
                    }
                }

                // Herramientas interactivas Flujo 147 (Consola ngspice, Barrido paramétrico, Expresión de onda, Microstrip RF)
                ColumnLayout {
                    id: flow147Box
                    objectName: "flow147ToolsBox"
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    spacing: 5
                    property string flowOutput: ""
                    Rectangle { Layout.fillWidth: true; height: 1; color: root.hairline }
                    Label {
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        wrapMode: Text.Wrap
                        text: "Consola SPICE · Barrido · Expresión de onda · Microstrip RF"
                        font.pixelSize: 12; font.weight: Font.DemiBold; color: root.fgMain
                    }
                    TextArea {
                        id: spiceDeckInput
                        objectName: "ngspiceConsoleInput"
                        Layout.fillWidth: true; Layout.minimumWidth: 0; Layout.preferredWidth: 100; Layout.preferredHeight: 68
                        font.family: "Consolas"; font.pixelSize: 11; color: root.fgMain
                        text: "* Divisor DC\nV1 in 0 10\nR1 in mid 1k\nR2 mid 0 1k\n.op\n.end"
                        background: Rectangle { radius: 6; color: root.plotBg; border.color: root.hairline }
                    }
                    Flow {
                        Layout.fillWidth: true; Layout.minimumWidth: 0; spacing: 4
                        FlatBtn {
                            objectName: "btnRunNgspiceDeck"
                            text: "Ejecutar SPICE"
                            active: true
                            onClicked: {
                                if (!root.bridgeRef) return
                                const r = root.bridgeRef.runRawNgspiceDeck(spiceDeckInput.text)
                                flow147Box.flowOutput = r.ok ? (r.stdoutText || "OK") : ("Error SPICE: " + (r.error || ""))
                            }
                        }
                        FlatBtn {
                            objectName: "btnRunParamSweep"
                            text: "Barrido paramétrico"
                            onClicked: {
                                if (!root.bridgeRef) return
                                const cid = root.bridgeRef.selectedCompId || "R1"
                                const r = root.bridgeRef.runParametricSweep(cid, 500, 5000, 5)
                                flow147Box.flowOutput = r.ok
                                    ? ("Barrido " + r.compId + " (" + r.steps + " pasos): Vpp CH2 = " + (r.ch2Vpp || []).map(v => Number(v).toFixed(2)).join(", "))
                                    : ("Barrido: " + (r.error || ""))
                            }
                        }
                        FlatBtn {
                            objectName: "btnEvalWaveExpr"
                            text: "Onda: ch1-ch2"
                            onClicked: {
                                if (!root.bridgeRef) return
                                const r = root.bridgeRef.evalWaveformExpr(waveExprField.text)
                                flow147Box.flowOutput = r.ok
                                    ? (r.expr + " -> Vpp=" + Number(r.vpp).toFixed(3) + " V · RMS=" + Number(r.rms).toFixed(3) + " V · media=" + Number(r.mean).toFixed(3) + " V")
                                    : ("Onda: " + (r.error || ""))
                            }
                        }
                        FlatBtn {
                            objectName: "btnCalcMicrostrip"
                            text: "Microstrip 50 Ω"
                            onClicked: {
                                if (!root.bridgeRef) return
                                const r = root.bridgeRef.calcMicrostripInteractive(2.95, 1.6, 4.4, 0.035, 2.4)
                                flow147Box.flowOutput = r.ok
                                    ? ("Microstrip FR-4: Z0=" + Number(r.z0Ohms).toFixed(2) + " Ω · er_eff=" + Number(r.erEff).toFixed(2) + " · λ/4=" + Number(r.quarterWaveMm).toFixed(2) + " mm · W(50Ω)=" + Number(r.widthFor50OhmMm).toFixed(2) + " mm")
                                    : ("Microstrip: " + (r.error || ""))
                            }
                        }
                    }
                    TextField {
                        id: waveExprField
                        objectName: "waveExprInput"
                        Layout.fillWidth: true; Layout.minimumWidth: 0; Layout.preferredWidth: 100; implicitHeight: 28
                        font.family: "Consolas"; font.pixelSize: 11; color: root.fgMain
                        text: "ch1 - ch2"
                        placeholderText: "Expresión de onda (ej: ch1 - ch2, abs(ch1)*2, db(ch2))"
                    }
                    Label {
                        objectName: "flow147OutputLabel"
                        visible: flow147Box.flowOutput.length > 0
                        Layout.fillWidth: true; Layout.minimumWidth: 0; wrapMode: Text.Wrap
                        font.family: "Consolas"; font.pixelSize: 10; color: root.fgMain
                        text: flow147Box.flowOutput
                    }
                }
            }
        }
    }
}
