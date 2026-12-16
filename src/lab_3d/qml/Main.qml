import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import QtQuick3D
import QtQuick3D.Helpers
import QtQuick3D.AssetUtils

ApplicationWindow {
    id: win
    width: initialWidth > 0 ? initialWidth : 1500
    height: initialHeight > 0 ? initialHeight : 920
    // Test-only surface. Keep native input and focus on the user's own apps.
    // grabWindow reads this scene graph, not the Windows desktop.
    flags: automatedCapture ? (Qt.Window | Qt.WindowDoesNotAcceptFocus | Qt.WindowTransparentForInput
                                  | Qt.FramelessWindowHint | Qt.WindowStaysOnBottomHint) : Qt.Window
    opacity: automatedCapture ? 0 : 1
    visible: true
    title: "Emulador de Electrónica — Suite de Laboratorio"
    function cleanUiText(value) {
        const s = String(value === undefined || value === null ? "" : value)
        return s.replace(/\bdel\s+TEC\b/gi, "")
                .replace(/\bTEC\s+San\s+Carlos\b/gi, "")
                .replace(/\bTEC\s*·\s*/gi, "")
                .replace(/\s*·\s*TEC\b/gi, "")
                .replace(/\bTEC_/gi, "")
                .replace(/\bTEC\b/gi, "")
                .replace(/\s{2,}/g, " ")
                .replace(/\s+([,.;:)])/g, "$1")
                .trim()
    }
    property bool darkTheme: initialDark
    readonly property color bgCard: darkTheme ? "#182433" : "#FCFDFE"
    readonly property color bgSub: darkTheme ? "#202F41" : "#EFF4F8"
    readonly property color hairline: darkTheme ? "#384B61" : "#CFDBE6"
    readonly property color fgMain: darkTheme ? "#EEF5FB" : "#10263A"
    readonly property color fgMuted: darkTheme ? "#B5C6D8" : "#4A637B"
    readonly property color accentBlue: darkTheme ? "#16679B" : "#075F91"
    readonly property color accentText: darkTheme ? "#80D4FF" : "#075F91"
    readonly property color goodText: darkTheme ? "#6DE2BA" : "#006F58"
    readonly property color warnText: darkTheme ? "#FFD187" : "#9C4904"
    readonly property color alertText: darkTheme ? "#FF8F89" : "#B2322F"
    color: darkTheme ? "#0D1724" : "#DBE6EE"
    font.family: "Segoe UI"
    font.pixelSize: 12
    palette.window: bgCard
    palette.windowText: fgMain
    palette.base: darkTheme ? "#111E2D" : "#FFFFFF"
    palette.alternateBase: bgSub
    palette.button: darkTheme ? "#273B50" : "#E6EFF5"
    palette.buttonText: fgMain
    palette.text: fgMain
    palette.placeholderText: fgMuted
    palette.dark: fgMuted
    palette.mid: hairline
    palette.midlight: bgSub
    palette.highlight: accentBlue
    palette.highlightedText: "#FFFFFF"
    minimumWidth: 640
    minimumHeight: 480
    readonly property bool compact: width < cameras.implicitWidth + selectors.implicitWidth + sections.implicitWidth + 54
    readonly property bool narrow: width < cameras.implicitWidth + sections.implicitWidth + 50
    readonly property bool leftOpen: labsPanelOpen || schematicPanelOpen || aiPanelOpen || arduinoPanelOpen || analysisPanelOpen
    readonly property real leftInset: !leftOpen ? 0 : 20 + (labsPanelOpen ? labsPanel.width :
        schematicPanelOpen ? schematicPanel.width : analysisPanelOpen ? analysisPanel.width : aiPanelOpen ? aiPanel.width : arduinoPanel.width)
    BenchPreferences {
        id: prefs
        objectName: "benchPreferences"
        persistent: !automatedCapture && !Qt.application.arguments.includes("--benchmark") &&
                    !Qt.application.arguments.includes("--input-check")
        onHasSavedThemeChanged: {
            if (hasSavedTheme && !initialDark) win.darkTheme = darkTheme
        }
    }
    readonly property string requestedQuality: graphicsQualityOverride || prefs.graphicsQuality
    readonly property bool lightRendering: requestedQuality === "light" ||
                                           (requestedQuality === "auto" && memoryLimitedGraphics)
    readonly property size renderedScenePixels: view3d.effectiveTextureSize
    property alias leftExtra: prefs.leftExtra
    property alias rightSize: prefs.rightSize
    readonly property bool showInspector: drawerOpen && (!leftOpen || width - leftInset - rightPanel.width > 510)
    readonly property real rightInset: showInspector ? rightPanel.width + 20 : 0
    property bool inspectBoard: false
    readonly property bool measuring: bridge.activeTool === "tool_caliper"
    readonly property var gauge: measuring ? bridge.caliper : ({})
    readonly property string gaugeText: gauge.b ? Number(gauge.mm).toFixed(2).replace(".", ",") + " mm" : "—"
    property bool orthographic: false
    property bool showAllControls: false
    property string preArduinoView: "Mesa"
    property int previousVisibility: Window.Windowed
    function toggleFullscreen() {
        if (visibility === Window.FullScreen) visibility = previousVisibility
        else { previousVisibility = visibility; visibility = Window.FullScreen }
    }
    function closeAuxiliaryExcept(which) {
        if (which !== "ai") aiPanelOpen = false
        if (which !== "labs") labsPanelOpen = false
        if (which !== "schematic") schematicPanelOpen = false
        if (which !== "arduino") arduinoPanelOpen = false
        if (which !== "analysis") analysisPanelOpen = false
    }
    function fitPanel(baseWidth) {
        return Math.min(Math.max(baseWidth, baseWidth + leftExtra), Math.max(baseWidth, width * 0.54))
    }
    property bool drawerOpen: initialDrawerOpen
    property bool aiPanelOpen: false
    // A single command for pointer, keyboard and accessibility. Resolve the
    // destination before changing the bench; a new catalog kind must fail visibly.
    function practiceDestination(practice) {
        if (!practice || !practice.id) return null
        switch (practice.benchKind) {
        case "BreadboardCircuit": return { panel: "labs", label: "Protoboard" }
        case "AcBodeBench": return { panel: "analysis", tab: 0, label: "Bode / AC" }
        case "ControlSystemBench": return { panel: "analysis", tab: 1, label: "Control" }
        case "SignalsCommsBench":
            if (practice.id === "signals_am_dsbsc_modem")
                return { panel: "analysis", tab: 2, mode: "am_dsb_sc", label: "Señales · AM-DSB-SC" }
            if (practice.id === "signals_digital_qpsk_ber")
                return { panel: "analysis", tab: 2, mode: "qpsk", label: "Señales · QPSK" }
            return null
        case "EmSmithBench": return { panel: "analysis", tab: 2, mode: "smith", label: "Carta de Smith" }
        case "BiomedicalAds1115Bench": return { panel: "analysis", tab: 2, mode: "ads1115_ppg", label: "Señales · ADS1115" }
        case "ArduinoBench": return { panel: "digital", tab: 0, label: "Arduino Uno" }
        case "RiscvBench": return { panel: "digital", tab: 1, label: "RISC-V" }
        case "VerilogVcdBench": return { panel: "digital", tab: 2, preset: "multiplier_seq", label: "HDL · Multiplicador de 32 bits" }
        case "DigitalLogicBench":
            if (practice.id === "digital_gray_counter") return { panel: "labs", label: "Contador Gray" }
            if (practice.id === "digital_multiplier_fsm")
                return { panel: "digital", tab: 2, preset: "multiplier_fsm", label: "HDL · Multiplicador FSM" }
        }
        return null
    }
    function activateCurriculumPractice(practice) {
        const destination = practiceDestination(practice)
        if (!destination) {
            labsPanel.showPracticeError("Esta guía no tiene un banco compatible. El montaje no cambió.")
            return false
        }
        const id = practice.id
        const changed = bridge.tecLabId !== id
        if (changed && labsPanel.examMode && !labsPanel.examRevealed) {
            labsPanel.showPracticeError("Termine la autoevaluación local antes de cambiar de práctica.")
            return false
        }
        // Reopening the same guide must not discard the student's work.
        if (changed && !bridge.loadTecLab(id)) {
            labsPanel.showPracticeError(bridge.statusNotice || "No se pudo abrir la práctica.")
            return false
        }
        labsPanel.practiceError = ""
        labsPanel.rememberGuide(practice)
        if (destination.panel === "analysis") {
            win.analysisSubTab = destination.tab
            if (destination.mode) analysisPanel.sigMode = destination.mode
            win.analysisPanelOpen = true
            if (destination.tab === 0) analysisPanel.refreshPracticeSweep()
            else if (destination.mode && bridge.signalsEmMap.mode !== destination.mode)
                analysisPanel.refreshSignalsTab()
            else analysisPanel.ensureActiveResult()
            analysisPanel.focusActiveTab()
        } else if (destination.panel === "digital") {
            win.digitalSubTab = destination.tab
            win.arduinoPanelOpen = true
            if (changed && destination.preset)
                digitalExtension.selectHdlPreset(destination.preset)
            const focusTarget = [unoTab, riscvTab, hdlTab][destination.tab]
            if (focusTarget && focusTarget.visible) focusTarget.forceActiveFocus(Qt.TabFocusReason)
        } else {
            win.labsPanelOpen = true
            if (changed) win.setCameraView("Protoboard", true)
            labsPanel.focusGuide()
        }
        return true
    }

    property bool labsPanelOpen: false
    property bool schematicPanelOpen: false
    property bool arduinoPanelOpen: false
    property bool analysisPanelOpen: false
    property int labsSubTab: 0
    property alias analysisSubTab: analysisPanel.activeTab
    property int digitalSubTab: 0
    property bool arduinoAutoRun: false
    onAiPanelOpenChanged: if (aiPanelOpen) closeAuxiliaryExcept("ai")
    onLabsPanelOpenChanged: {
        if (labsPanelOpen) {
            closeAuxiliaryExcept("labs")
            bridge.ensureCurriculumIndexLoaded()
        }
    }
    onAnalysisPanelOpenChanged: if (analysisPanelOpen) closeAuxiliaryExcept("analysis")
    onSchematicPanelOpenChanged: {
        if (schematicPanelOpen) closeAuxiliaryExcept("schematic")
        bridge.setSchematicPanelActive(schematicPanelOpen || detachedSchematic)
        if (schematicPanelOpen) schematicPanel.resetView()
    }
    onDetachedSchematicChanged: bridge.setSchematicPanelActive(schematicPanelOpen || detachedSchematic)
    onArduinoPanelOpenChanged: {
        if (arduinoPanelOpen) {
            closeAuxiliaryExcept("arduino")
            preArduinoView = activeView === "Arduino" ? "Mesa" : activeView
            if (digitalSubTab === 0) setCameraView("Arduino", true)
        } else {
            arduinoAutoRun = false
            bridge.arduinoCancelStep()
            if (activeView === "Arduino") setCameraView(preArduinoView, true)
        }
    }
    function toggleLeftPanel(which) {
        if (which === "ai") aiPanelOpen = !aiPanelOpen
        else if (which === "labs") labsPanelOpen = !labsPanelOpen
        else if (which === "schematic") schematicPanelOpen = !schematicPanelOpen
        else if (which === "arduino") arduinoPanelOpen = !arduinoPanelOpen
        else if (which === "analysis") analysisPanelOpen = !analysisPanelOpen
    }
    function toggleControls() {
        if (!showInspector && leftOpen && width - leftInset - rightPanel.width <= 510) {
            closeAuxiliaryExcept("")
            drawerOpen = true
        } else drawerOpen = !drawerOpen
    }
    property string selectedAiProvider: liveMcp ? liveMcp.activeAiProvider : "google"
    property string hoverText: ""
    property string hoverControlId: ""
    property string activeView: initialCamera || "Mesa"
    onActiveViewChanged: if (activeView !== "Protoboard" && dmm2LeadArmed)
        bridge.activeTool = "inspect"
    property bool sceneReady: false
    property int loadedControlsCount: 0
    property string hanPressedOutput: ""
    property var hanOutput1Body: null
    property var hanOutput2Body: null
    property real hanOutput2Rest: 0
    // Keep the calibrated plane fixed; move the embedded mesh inward.
    property real hanOutput2Depth: hanPressedOutput === "HAN_BTN_OUT2" ? -.002 : 0
    Behavior on hanOutput2Depth { NumberAnimation { duration: 60 } }
    onHanOutput2DepthChanged: if (hanOutput2Body) hanOutput2Body.z = hanOutput2Rest + hanOutput2Depth
    property string dragKnobId: ""
    property real dragStartX: 0
    property real dragStartY: 0
    property int dragSteps: 0
    property bool knobMoved: false
    readonly property var panelAreas: bridge.panelAreas()
    property bool orbitActive: false
    property real orbitLastX: 0
    property real orbitLastY: 0
    property real orbitAngleAccum: 0
    property bool hideBoardWires: false
    property bool detachedAnalysis: false
    property bool detachedSchematic: false
    property bool detachedDigital: false
    property bool detachedAi: false
    property string lastKicadVerifyMsg: ""

    FileDialog {
        id: saveDlg
        fileMode: FileDialog.SaveFile
        nameFilters: ["Circuito JSON (*.json)"]
        onAccepted: {
            const saved = bridge.saveJson(selectedFile)
            if (draftEditor.visible) draftEditor.note(saved ? "Proyecto guardado." : "No se pudo guardar el proyecto.", !saved)
        }
        onRejected: if (draftEditor.visible) draftEditor.note("Guardado cancelado. Se conserva el dibujo.", false)
    }
    FileDialog {
        id: loadDlg
        fileMode: FileDialog.OpenFile
        nameFilters: ["Circuito JSON (*.json)"]
        onAccepted: bridge.loadJson(selectedFile)
    }
    FileDialog {
        id: csvDlg
        fileMode: FileDialog.SaveFile
        nameFilters: ["Osciloscopio CSV (*.csv)"]
        onAccepted: bridge.exportScopeCsv(selectedFile)
    }
    FileDialog {
        id: pngDlg
        fileMode: FileDialog.SaveFile
        nameFilters: ["Captura Pantalla PNG (*.png)"]
        onAccepted: bridge.exportScopePng(selectedFile)
    }
    FileDialog {
        id: spiceDlg
        fileMode: FileDialog.SaveFile
        nameFilters: ["Netlist SPICE (*.cir *.sp)"]
        onAccepted: bridge.exportSpiceNetlist(selectedFile)
    }
    FileDialog {
        id: kicadDlg
        fileMode: FileDialog.SaveFile
        nameFilters: ["Esquemático KiCad 10 (*.kicad_sch)"]
        onAccepted: {
            if (bridge.exportKiCadSchematic(selectedFile)) {
                const v = bridge.verifyExportedKicadSch(selectedFile)
                win.lastKicadVerifyMsg = v.summary || (v.verified ? "Reimportación KiCad verificada" : (v.error || ""))
            }
        }
    }
    FileDialog {
        id: kicadPcbDlg
        fileMode: FileDialog.SaveFile
        nameFilters: ["PCB KiCad 10 (*.kicad_pcb)"]
        onAccepted: bridge.exportKiCadPcb(selectedFile)
    }
    FileDialog {
        id: svgDlg
        fileMode: FileDialog.SaveFile
        nameFilters: ["Esquemático 2D SVG (*.svg)"]
        onAccepted: bridge.exportSchematicSvgFile(selectedFile)
    }
    FileDialog {
        id: reportDlg
        fileMode: FileDialog.SaveFile
        nameFilters: ["Informe HTML imprimible (*.html)", "Informe Markdown (*.md)"]
        onAccepted: bridge.exportLabReport(selectedFile)
    }
    FileDialog {
        id: hexDlg
        fileMode: FileDialog.OpenFile
        nameFilters: ["Firmware AVR Intel HEX (*.hex)", "Todos los archivos (*)"]
        onAccepted: bridge.arduinoLoadHexFile(selectedFile)
    }
    FileDialog {
        id: importTecDlg
        fileMode: FileDialog.OpenFile
        nameFilters: [
            "Archivos técnicos (*.ms14 *.pdsprj *.slx *.m *.v *.vcd *.asm *.ino *.ggb *.stl)",
            "Todos los archivos (*)"
        ]
        onAccepted: bridge.importTecFile(selectedFile)
    }
    Timer {
        id: arduinoTimer
        objectName: "arduinoTimer"
        interval: 120
        repeat: true
        running: win.arduinoAutoRun && win.arduinoPanelOpen && !fuseDialog.visible && !workshopDialog.visible && !packageDialog.visible
        onRunningChanged: if (!running) bridge.arduinoCancelStep()
        onTriggered: {
            const sample = arduinoPanel.ard
            if (sample.sketchId === "custom_hex" && sample.avr.halted) win.arduinoAutoRun = false
            else bridge.arduinoStep(0.1)
        }
    }
    readonly property bool benchShortcuts: !draftEditor.visible && !prefs.visible && !fuseDialog.visible && !workshopDialog.visible && !packageDialog.visible && !partCatalog.visible && !pcbEditor.visible && !mountedBoardInventory.visible && !scopeIntervalPanel.visible && !operatingPointDialog.visible && !boardWirePaletteControl.popup.visible
    Shortcut { sequence: "Ctrl+Shift+A"; enabled: win.benchShortcuts; autoRepeat: false; onActivated: partCatalog.present(win.activeFocusItem) }
    Shortcut { sequences: [StandardKey.Undo]; enabled: win.benchShortcuts; onActivated: bridge.undo() }
    Shortcut { sequences: [StandardKey.Redo]; enabled: win.benchShortcuts; onActivated: bridge.redo() }

    Shortcut { sequence: prefs.keys.fullscreen; enabled: win.benchShortcuts; autoRepeat: false; onActivated: win.toggleFullscreen() }
    Shortcut { sequence: prefs.keys.labs; enabled: win.benchShortcuts; autoRepeat: false; onActivated: win.toggleLeftPanel("labs") }
    Shortcut { sequence: prefs.keys.schematic; enabled: win.benchShortcuts; autoRepeat: false; onActivated: win.toggleLeftPanel("schematic") }
    Shortcut { sequence: prefs.keys.controls; enabled: win.benchShortcuts; autoRepeat: false; onActivated: win.toggleControls() }
    Shortcut { sequence: prefs.keys.recenter; enabled: win.benchShortcuts; autoRepeat: false; onActivated: setCameraView(activeView, true) }
    Shortcut { sequence: prefs.keys.top; enabled: win.benchShortcuts; autoRepeat: false; onActivated: win.topView() }
    Shortcut { sequence: prefs.keys.orthographic; enabled: win.benchShortcuts; autoRepeat: false; onActivated: win.orthographic = !win.orthographic }
    Shortcut { sequence: "Alt+W"; enabled: win.benchShortcuts; onActivated: camOrigin.position = Qt.vector3d(camOrigin.position.x, camOrigin.position.y, camOrigin.position.z - 0.03) }
    Shortcut { sequence: "Alt+S"; enabled: win.benchShortcuts; onActivated: camOrigin.position = Qt.vector3d(camOrigin.position.x, camOrigin.position.y, camOrigin.position.z + 0.03) }
    Shortcut { sequence: "Alt+A"; enabled: win.benchShortcuts; onActivated: camOrigin.position = Qt.vector3d(camOrigin.position.x - 0.03, camOrigin.position.y, camOrigin.position.z) }
    Shortcut { sequence: "Alt+D"; enabled: win.benchShortcuts; onActivated: camOrigin.position = Qt.vector3d(camOrigin.position.x + 0.03, camOrigin.position.y, camOrigin.position.z) }
    Shortcut { sequence: "Alt+Q"; enabled: win.benchShortcuts; onActivated: camOrigin.position = Qt.vector3d(camOrigin.position.x, Math.max(0.01, camOrigin.position.y - 0.02), camOrigin.position.z) }
    Shortcut { sequence: "Alt+E"; enabled: win.benchShortcuts; onActivated: camOrigin.position = Qt.vector3d(camOrigin.position.x, camOrigin.position.y + 0.02, camOrigin.position.z) }
    readonly property bool boardGestureArmed: (activeView === "Protoboard" || activeView === "Montaje UNO") && bridge.activeTool !== "inspect"
    readonly property bool dmm2LeadArmed: bridge.activeTool === "dmm2_r" || bridge.activeTool === "dmm2_b"
    function toggleDmm2Lead(tool) {
        if (!bridge.dmm2Installed) return
        if (bridge.activeTool === tool) {
            bridge.activeTool = "inspect"
            return
        }
        if (activeView !== "Protoboard") setCameraView("Protoboard", true)
        bridge.activeTool = tool
    }
    Shortcut {
        sequence: "Escape"
        autoRepeat: false
        enabled: win.benchShortcuts && (win.measuring || win.dmm2LeadArmed || win.boardGestureArmed || win.leftOpen || win.showInspector || win.visibility === Window.FullScreen)
        onActivated: {
            if (win.measuring || win.dmm2LeadArmed || win.boardGestureArmed) bridge.activeTool = "inspect"
            else if (win.leftOpen) win.closeAuxiliaryExcept("")
            else if (win.visibility === Window.FullScreen) win.toggleFullscreen()
            else win.drawerOpen = false
        }
    }

    Texture {
        id: studioIblTex
        source: studioIblUrl
    }

    // Foreground panel mode keeps one source texel sharp. In the long shot
    // a display shrinks by several times: sample the mip chain rather than
    // losing strokes or turning subpixel waveforms into isolated bright dots.
    readonly property bool minifiedDisplays: activeView === "Mesa" && cameraRange > .79
    Texture {
        id: scopeTex
        textureData: scopeTexData
        generateMipmaps: win.minifiedDisplays
        mipFilter: win.minifiedDisplays ? Texture.Linear : Texture.None
        minFilter: Texture.Linear
        magFilter: Texture.Linear
    }
    Texture {
        id: dmmTex
        textureData: dmmTexData
        generateMipmaps: win.minifiedDisplays
        mipFilter: win.minifiedDisplays ? Texture.Linear : Texture.None
        minFilter: Texture.Linear
        magFilter: Texture.Linear
    }
    Texture {
        id: hantekTex
        textureData: hantekTexData
        generateMipmaps: win.minifiedDisplays
        mipFilter: win.minifiedDisplays ? Texture.Linear : Texture.None
        minFilter: Texture.Linear
        magFilter: Texture.Linear
    }
    Texture {
        id: psuTex
        textureData: psuTexData
        generateMipmaps: win.minifiedDisplays
        mipFilter: win.minifiedDisplays ? Texture.Linear : Texture.None
        minFilter: Texture.Linear
        magFilter: Texture.Linear
    }

    // Reflect the probe on the cover glass, never bake highlights into live readings.
    PrincipledMaterial {
        id: scopeMat
        baseColor: "#040812"
        baseColorMap: scopeTex
        emissiveMap: scopeTex
        emissiveFactor: Qt.vector3d(1.45, 1.45, 1.45)
        roughness: 0.18
        specularAmount: 0.39
        clearcoatAmount: 0.22
        clearcoatRoughnessAmount: 0.21
        cullMode: Material.NoCulling
    }
    PrincipledMaterial {
        id: dmmMat
        baseColor: "#140c18"
        baseColorMap: dmmTex
        emissiveMap: dmmTex
        // Smoke-tinted VFD window (TEC IMG_0169); do not brighten the
        // other instruments or disturb the live display anchor.
        emissiveFactor: Qt.vector3d(1.55, 1.55, 1.55)
        roughness: 0.17
        specularAmount: 0.24
        clearcoatAmount: 0.14
        clearcoatRoughnessAmount: 0.10
        cullMode: Material.NoCulling
    }
    PrincipledMaterial {
        id: hantekMat
        baseColor: "#0d1018"
        baseColorMap: hantekTex
        emissiveMap: hantekTex
        emissiveFactor: Qt.vector3d(1.45, 1.45, 1.45)
        roughness: 0.16
        specularAmount: 0.36
        clearcoatAmount: 0.28
        clearcoatRoughnessAmount: 0.175
        cullMode: Material.NoCulling
    }
    PrincipledMaterial {
        id: psuMat
        baseColor: "#080a0e"
        baseColorMap: psuTex
        emissiveMap: psuTex
        emissiveFactor: Qt.vector3d(1.65, 1.65, 1.65)
        roughness: 0.14
        specularAmount: 0.38
        clearcoatAmount: 0.33
        clearcoatRoughnessAmount: 0.16
        cullMode: Material.NoCulling
    }
    PrincipledMaterial {
        id: boardLegendMat
        baseColorMap: Texture {
            textureData: boardLegendData
            generateMipmaps: true
            // Estimate the projected pitch in rendered pixels, not window
            // pixels. Keep trilinear filtering at a distance and sample the
            // full-res lead-ins once a socket spans at least three pixels.
            readonly property real pitchPx: !win.sceneReady ? 0 :
                .00254 * win.renderedScenePixels.height * Math.abs(Math.sin(camOrigin.eulerRotation.x * Math.PI / 180)) /
                (2 * Math.tan(cam.fieldOfView * Math.PI / 360) * Math.max(.025, win.cameraRange))
            mipFilter: pitchPx >= 8 ? Texture.None : pitchPx >= 5.5 ? Texture.Nearest : Texture.Linear
            minFilter: Texture.Linear
            magFilter: Texture.Linear
        }
        roughness: 0.54
        specularAmount: 0.30
        clearcoatAmount: 0.095
        clearcoatRoughnessAmount: 0.36
        alphaMode: PrincipledMaterial.Mask
        alphaCutoff: 0.5
    }

    component HigButton: Rectangle {
        id: action
        property string text: ""
        property bool active: false
        readonly property bool hovered: ma.containsMouse
        signal clicked()
        implicitHeight: 30
        implicitWidth: Math.max(29, lbl.implicitWidth + 16)
        radius: 6
        activeFocusOnTab: true
        Accessible.role: Accessible.Button
        Accessible.name: text
        Accessible.onPressAction: if (enabled) clicked()
        Keys.onSpacePressed: clicked()
        Keys.onReturnPressed: clicked()
        Keys.onEnterPressed: clicked()
        opacity: enabled ? 1 : 0.47
        color: active ? accentBlue : (hovered ? (darkTheme ? "#365675" : "#D9EBF7") : bgCard)
        border.color: activeFocus ? (active ? "#FFFFFF" : (darkTheme ? "#A1E4FF" : "#1383B4")) : (active ? accentBlue : hairline)
        border.width: activeFocus ? 2 : 1
        scale: ma.pressed ? .966 : 1
        Behavior on scale { NumberAnimation { duration: 65 } }
        Label {
            id: lbl
            anchors.centerIn: parent
            text: action.text
            font.pixelSize: 12
            font.weight: Font.DemiBold
            color: action.active ? "#FFFFFF" : fgMain
        }
        MouseArea {
            id: ma
            anchors.fill: parent
            hoverEnabled: true
            cursorShape: Qt.PointingHandCursor
            onClicked: action.clicked()
        }
    }

    component LabCombo: ComboBox {
        id: box
        font.pixelSize: 12
        background: Rectangle {
            implicitWidth: 116; implicitHeight: 32; radius: 6
            color: box.down ? box.palette.mid : box.palette.button
            border.width: box.visualFocus ? 2 : 1
            border.color: box.visualFocus ? win.accentText : win.hairline
        }
        contentItem: Text {
            leftPadding: 9; rightPadding: 3
            color: box.palette.buttonText
            text: box.displayText
            font: box.font
            verticalAlignment: Text.AlignVCenter
            elide: Text.ElideRight
        }
        ToolTip.visible: hovered && displayText.length > 0
        ToolTip.delay: 550
        ToolTip.text: displayText
    }

    component Grip: Rectangle {
        id: grip
        property bool rightEdge: false
        width: 8; height: 76; radius: 4
        anchors.verticalCenter: parent.verticalCenter
        color: handle.containsMouse || handle.pressed ? win.accentText : win.hairline
        MouseArea {
            id: handle
            anchors.fill: parent
            hoverEnabled: true
            cursorShape: Qt.SizeHorCursor
            property real startX: 0
            property real startSize: 0
            onPressed: mouse => {
                startX = mapToItem(null, mouse.x, mouse.y).x
                startSize = grip.rightEdge ? win.rightSize : win.leftExtra
            }
            onPositionChanged: mouse => {
                if (!(mouse.buttons & Qt.LeftButton)) return
                let delta = mapToItem(null, mouse.x, mouse.y).x - startX
                if (grip.rightEdge) win.rightSize = Math.max(334, Math.min(win.width * .44, startSize - delta))
                else win.leftExtra = Math.max(0, Math.min(win.width * .54 - 360, startSize + delta))
            }
            onDoubleClicked: {
                if (grip.rightEdge) win.rightSize = 354
                else win.leftExtra = 0
            }
        }
    }

    function markPickableRecursive(item, ctrlId) {
        if (!item) return
        if (item.pickable !== undefined) {
            item.pickable = true
            item.objectName = ctrlId
        }
        if (item.children) {
            for (var i = 0; i < item.children.length; ++i) {
                markPickableRecursive(item.children[i], ctrlId)
            }
        }
    }

    function debugPickAt(px, py) {
        const loc = view3d.mapFromItem(null, px, py)
        var res = view3d.pick(loc.x, loc.y)
        if (!res.objectHit) return ""
        return res.objectHit.objectName ? res.objectHit.objectName : "<unnamed>"
    }

    function projectBoardPoint(point) {
        if (!mountingBoard) return view3d.mapFrom3DScene(point)
        // In Qt 6.8 View3D.mapFrom3DScene recomputes the orthographic
        // projection using item DIPs, not the explicit light-pass texture.
        // Use the camera's normalized *rendered* projection for HUD and picks.
        const p = orthoCam.mapToViewport(point)
        return Qt.vector3d(p.x * view3d.width, p.y * view3d.height, p.z)
    }
    function projectWorldToViewport(wx, wy, wz) {
        var p = projectBoardPoint(Qt.vector3d(wx, wy, wz))
        const pos = view3d.mapToItem(null, p.x, p.y)
        return pos.x.toFixed(2) + "," + pos.y.toFixed(2)
    }

    function schematicViewportRect() {
        const p = view3d.mapToItem(null, 0, 0)
        return [p.x, p.y, view3d.width, view3d.height].join(",")
    }
    
    function cameraSummary() {
        return camOrigin.eulerRotation.x.toFixed(2) + "," + camOrigin.eulerRotation.y.toFixed(2) + "," + cam.position.z.toFixed(3)
    }

    function setCameraOrbit(pitch, yaw, dist) {
        leaveFaceView()
        if (pitch !== undefined && pitch !== -9999 && Number.isFinite(Number(pitch))) camOrigin.eulerRotation.x = Math.max(-90, Math.min(0, Number(pitch)))
        if (yaw !== undefined && yaw !== -9999 && Number.isFinite(Number(yaw))) camOrigin.eulerRotation.y = Number(yaw)
        if (dist !== undefined && !isNaN(dist) && Number(dist) > 0.05) {
            nominalDistance = Math.max(0.15, Math.min(4.5, Number(dist)))
            zoomFactor = 1
        }
    }

    // Read the animated 3D transform, not the logical command state.
    function controlTravelMm(ctrlId) {
        if (ctrlId === "HAN_BTN_OUT2")
            return hanOutput2Body ? (hanOutput2Body.z - hanOutput2Rest) * 1000 : undefined
        if (ctrlId === "HAN_BTN_OUT1" && !hanOutput1Body) return undefined
        for (let i = 0; i < physicalControls.count; ++i) {
            const part = physicalControls.objectAt(i)
            if (part && part.objectName === ctrlId)
                return part.travelMm
        }
        return undefined
    }

    function findControlPos(ctrlId) {
        for (var i = 0; i < sceneControls.length; ++i) {
            if (sceneControls[i].id === ctrlId) {
                return projectWorldToViewport(sceneControls[i].px, sceneControls[i].py, sceneControls[i].pz)
            }
        }
        for (const area of panelAreas)
            if (area.id === ctrlId) return projectWorldToViewport(area.px, area.py, area.pz)
        return "-1,-1"
    }

    function orbitStepForBenchmark(degDelta) {
        orbitAngleAccum += degDelta
        camOrigin.eulerRotation.y += degDelta
    }

    // Frame against the actual free viewport, preserving the user's orbit/zoom.
    // Scene units are metres, not Qt's default centimetres.
    property real nominalDistance: 1.89
    property real zoomFactor: 1
    readonly property real fit: Math.max(1.0, 1.56 * view3d.height / Math.max(1, view3d.width))
    // In metres. Keep the near plane inside the room, not behind the rear wall
    // at -4 m. Changing azimuth never destroys the requested zoom.
    readonly property real roomLimit: {
        const yaw = camOrigin.eulerRotation.y * Math.PI / 180
        const reach = Math.cos(camOrigin.eulerRotation.x * Math.PI / 180)
        const dx = reach * Math.sin(yaw), dz = reach * Math.cos(yaw)
        const sideLimit = Math.abs(dx) > .001 ? ((dx < 0 ? -4.04 : 4.04) - camOrigin.x) / dx : 8.0
        const backLimit = Math.abs(dz) > .001 ? ((dz < 0 ? -3.85 : 4.0) - camOrigin.z) / dz : 8.0
        return Math.max(.10, Math.min(sideLimit, backLimit))
    }
    // World-axis bounds of chassis + controls (metres), rounded outwards
    // from lab_scene.glb and the manifest. No scale changes to the models.
    // The Uno box covers the PCB and headers, not the separate sensor rig.
    readonly property var faceBox: {
        switch (activeView) {
        case "GDS-1202B": return {x:-.100, y:.1073, z:-.1686, hx:.194, hy:.110, hz:.096, yaw:0}
        case "GDM-8341": return {x:.4936, y:.0996, z:-.0385, hx:.164, hy:.103, hz:.187, yaw:-9.17}
        case "GPE-2323": return {x:.8271, y:.0908, z:-.0266, hx:.153, hy:.092, hz:.191, yaw:-19.48}
        case "Hantek": return {x:-.737, y:.0635, z:-.2638, hx:.189, hy:.065, hz:.167, yaw:17.19}
        case "Protoboard": return {x:-.180, y:.018, z:.239, hx:.116, hy:.018, hz:.084, yaw:-6}
        case "Arduino": return {x:.020, y:.009, z:.2727, hx:.040, hy:.009, hz:.029, yaw:0}
        case "Montaje UNO": return {x:-.118, y:.027, z:.239, hx:.183, hy:.031, hz:.088, yaw:0}
        default: return null
        }
    }
    property bool fitUnoAssembly: false
    property real boardMountGutter: -1
    readonly property bool mountingBoard: boardMountGutter >= 0 && activeView === "Protoboard" &&
                                          orthographic && inspectionFace === "superior"
    // PB_PLACA_VERDE is 215 x 145 mm (blender/instruments.py). In the
    // board-aligned top view do not rotate its world-axis box a second time.
    readonly property real mountScale: .91 * Math.min(Math.max(1,view3d.width) / .215,
                                                       Math.max(1,view3d.height) / .145)
    readonly property real mountShift: {
        if (!mountingBoard) return 0
        // Use spare horizontal space for the comparison badge. Snapshot its
        // width at the button press so moving the mouse never moves the board.
        const side = (view3d.width - .215 * mountScale) / 2
        return -Math.max(0,Math.min(side - 8,boardMountGutter - side)) / mountScale
    }
    property string inspectionFace: ""
    readonly property bool sideCut: inspectionFace === "izquierda" || inspectionFace === "derecha"
    readonly property real faceRange: {
        // Frame the four servo arms and driver without moving board contacts
        // or overriding the separate PCB inspection and user zoom.
        if (activeView === "Arduino" && !inspectionFace && unoBench.multiServoActive && (unoBench.l298nInUse || unoBench.courseP2))
            return Math.max(nominalDistance, .250) * fit
        if (!faceBox || (!inspectionFace && !fitUnoAssembly)) return nominalDistance * fit
        if (mountingBoard)
            return Math.max(1,view3d.height) / (2 * Math.tan(cam.fieldOfView * Math.PI / 360) * mountScale)
        // Fit all eight corners to 88% of the *uncovered* viewport. For a
        // perspective lens each corner has a different distance to the eye.
        const h = Math.max(1, view3d.height)
        const tanV = .88 * Math.tan(cam.fieldOfView * Math.PI / 360)
        const tanH = tanV * Math.max(1, view3d.width) / h
        const pitch = camOrigin.eulerRotation.x * Math.PI / 180
        const yaw = camOrigin.eulerRotation.y * Math.PI / 180
        const cp = Math.cos(pitch), sp = Math.sin(pitch)
        const cy = Math.cos(yaw), sy = Math.sin(yaw)
        // P2 extends only towards +X and +Z relative to the fixed wiring-view
        // origin; preserve the original breadboard edge and PCB inspection.
        const withDriver = fitUnoAssembly && !inspectionFace && unoBench.l298nInUse && unoBench.multiServoActive
        const maxX = withDriver ? .290 : faceBox.hx
        const maxZ = withDriver ? .102 : faceBox.hz
        let range = .03
        for (let i = 0; i < 8; ++i) {
            const x = (i & 1) ? maxX : -faceBox.hx
            const y = (i & 2) ? faceBox.hy : -faceBox.hy
            const z = (i & 4) ? maxZ : -faceBox.hz
            const right = x * cy - z * sy
            const forward = x * sy + z * cy
            const up = y * cp + forward * sp
            const depth = forward * cp - y * sp
            const span = Math.max(Math.abs(right) / tanH, Math.abs(up) / tanV)
            range = Math.max(range, depth + .012, span + (orthographic ? 0 : depth))
        }
        return range
    }
    readonly property real cameraRange: Math.min(faceRange * zoomFactor, roomLimit, 8.0)
    // Adjacent instruments are separated along world X. An explicit side
    // inspection cuts away only the foreground in front of the selected box.
    // A 5 mm guard keeps the selected case intact. Free orbit restores the
    // normal near plane; wiring and electrical state never change.
    readonly property real cameraNear: sideCut && faceBox
        ? Math.max(.006, cameraRange - faceBox.hx - .005) : .006

    function leaveFaceView() {
        if (!inspectionFace && !fitUnoAssembly) return
        nominalDistance = faceRange / fit
        boardMountGutter = -1
        inspectionFace = ""
        fitUnoAssembly = false
    }
    function inspectFace(face) {
        const box = faceBox
        if (!box || !["superior", "izquierda", "derecha", "posterior"].includes(face)) return
        if (face !== "superior" && (activeView === "Protoboard" || activeView === "Arduino" || activeView === "Montaje UNO")) return
        hoverText = ""
        hoverControlId = ""
        bridge.clearBoardHover()
        boardMountGutter = -1
        camOrigin.position = Qt.vector3d(box.x, box.y, box.z)
        const yaw = face === "superior" ? box.yaw : face === "posterior" ? 180 + box.yaw
                  : face === "derecha" ? 90 : -90
        camOrigin.eulerRotation = Qt.vector3d(face === "superior" ? -90 : face === "posterior" ? -6 : 0, yaw, 0)
        zoomFactor = 1
        inspectionFace = face
    }
    function topView() {
        if (faceBox) { inspectFace("superior"); return }
        camOrigin.eulerRotation = Qt.vector3d(-90, 0, 0)
        zoomFactor = 1
    }
    function frameBoardForMounting() {
        // Opt-in. Keep the current wiring tool and pending termination.
        if (activeView !== "Protoboard") return
        orthographic = true
        inspectFace("superior")
        boardMountGutter = boardContactCue.comparisonGutter
    }
    function setCameraView(name, instant) {
        // The same presets are addressable from --camera and set_camera_view.
        const parts = name.split(":")
        const face = parts.length === 2 ? parts[1] : ""
        name = parts[0]
        // A hidden auxiliary lead must never follow a camera switch.
        if ((win.measuring && name !== "Protoboard" && name !== "Montaje UNO") ||
            (win.dmm2LeadArmed && name !== "Protoboard")) bridge.activeTool = "inspect"
        boardMountGutter = -1
        fitUnoAssembly = false
        inspectionFace = ""
        if (name === "Arduino" && !arduinoPanelOpen) {
            if (activeView === "Arduino:superior") activeView = "Arduino"
            arduinoPanelOpen = true
            if (face && activeView === "Arduino") inspectFace(face)
            return
        }
        hoverText = ""
        hoverControlId = ""
        bridge.clearBoardHover()
        zoomFactor = 1
        activeView = name
        if (name === "Mesa") {
            camOrigin.position = Qt.vector3d(0.04, 0.075, 0.045)
            camOrigin.eulerRotation = Qt.vector3d(-26, -4, 0)
            nominalDistance = 1.83
        } else if (name === "GDS-1202B") {
            camOrigin.position = Qt.vector3d(-0.10, 0.127, -0.09)
            camOrigin.eulerRotation = Qt.vector3d(-8, 0, 0)
            nominalDistance = 0.425
        } else if (name === "GDM-8341") {
            camOrigin.position = Qt.vector3d(0.495, 0.128, -0.02)
            camOrigin.eulerRotation = Qt.vector3d(-13, -4, 0)
            nominalDistance = 0.445
        } else if (name === "GPE-2323") {
            camOrigin.position = Qt.vector3d(0.821, 0.079, -0.02)
            camOrigin.eulerRotation = Qt.vector3d(-9, -20, 0)
            nominalDistance = 0.49
        } else if (name === "Hantek") {
            camOrigin.position = Qt.vector3d(-0.705, 0.076, -0.14)
            camOrigin.eulerRotation = Qt.vector3d(-7, 7, 0)
            nominalDistance = 0.388
        } else if (name === "Protoboard") {
            camOrigin.position = Qt.vector3d(-0.178, 0.024, 0.24)
            camOrigin.eulerRotation = Qt.vector3d(-66, -5, 0)
            nominalDistance = 0.252
        } else if (name === "Montaje UNO") {
            // Keep the whole breadboard and UNO inside the free viewport, even
            // with the Digital panel open. This view changes no electrical state.
            camOrigin.position = Qt.vector3d(-.118, .027, .239)
            camOrigin.eulerRotation = Qt.vector3d(-53, -26, 0)
            fitUnoAssembly = true
        } else if (name === "Arduino") {
            camOrigin.position = Qt.vector3d(0.055, 0.023, 0.284)
            camOrigin.eulerRotation = Qt.vector3d(-58, -6, 0)
            nominalDistance = 0.195
        } else if (name === "NanoVNA-H4") {
            camOrigin.position = Qt.vector3d(0.56, 0.042, 0.25)
            camOrigin.eulerRotation = Qt.vector3d(-46, -12, 0)
            nominalDistance = 0.22
        } else if (name === "tinySA Ultra" || name === "tinySA") {
            camOrigin.position = Qt.vector3d(0.72, 0.042, 0.25)
            camOrigin.eulerRotation = Qt.vector3d(-46, -16, 0)
            nominalDistance = 0.22
        }
        if (face) inspectFace(face)
    }

    Component.onCompleted: setCameraView(activeView, true)

    // The gauge uses mm locally; its parent converts once to world metres.
    component GaugePart: Model {
        id: body
        required property real dx
        required property real dy
        required property real dz
        property color finish: "#B6C2C9"
        property real specularMetal: .69
        source: "#Cube"; scale: Qt.vector3d(dx/100,dy/100,dz/100)
        pickable: false; castsShadows: false; receivesShadows: false
        materials: PrincipledMaterial { baseColor: body.finish; metalness: body.specularMetal; roughness: .34 }
    }

    // Molded meter-scale ABS; the steel measuring faces stay independent.
    component GaugeHousing: Model {
        id: shell
        required property real widthMm
        required property real heightMm
        required property real depthMm
        property real radiusMm: 1.2
        property color finish: "#222A30"
        pickable: false
        castsShadows: false
        geometry: ProceduralMesh {
            readonly property var mesh: {
                const ring=[], v=[], normals=[], ix=[]
                const x=shell.widthMm*.5, y=shell.heightMm*.5, z=shell.depthMm*.5
                const r=Math.min(shell.radiusMm,x,z)
                const corners=[[x-r,z-r],[-x+r,z-r],[-x+r,-z+r],[x-r,-z+r]]
                for (let c=0;c<4;++c)
                    for (let j=0;j<=5;++j) {
                        const a=(c+j/5)*Math.PI*.5
                        ring.push(Qt.vector3d(corners[c][0]+r*Math.cos(a),0,corners[c][1]+r*Math.sin(a)))
                    }
                function tri(a,b,c,n) {
                    const k=v.length
                    v.push(a,b,c); normals.push(n,n,n); ix.push(k,k+1,k+2)
                }
                for (let j=0;j<ring.length;++j) {
                    const a=ring[j], b=ring[(j+1)%ring.length]
                    const at=Qt.vector3d(a.x,y,a.z), bt=Qt.vector3d(b.x,y,b.z)
                    const ab=Qt.vector3d(a.x,-y,a.z), bb=Qt.vector3d(b.x,-y,b.z)
                    const out=Qt.vector3d(b.z-a.z,0,a.x-b.x).normalized()
                    tri(ab,at,bt,out); tri(ab,bt,bb,out)
                    tri(Qt.vector3d(0,y,0),bt,at,Qt.vector3d(0,1,0))
                    tri(Qt.vector3d(0,-y,0),ab,bb,Qt.vector3d(0,-1,0))
                }
                return {v:v,n:normals,i:ix}
            }
            primitiveMode: ProceduralMesh.Triangles
            positions: mesh.v; normals: mesh.n; indexes: mesh.i
        }
        materials: PrincipledMaterial { baseColor: shell.finish; metalness: .02; roughness: .52; specularAmount: .31 }
    }

    View3D {
        id: view3d
        anchors.fill: parent
        anchors.leftMargin: win.leftInset
        anchors.rightMargin: win.rightInset
        anchors.topMargin: topBar.y + topBar.height + 8
        anchors.bottomMargin: Math.min(win.height * .44, 48 + (practice.visible ? practice.height + 5 : 0))
        camera: win.orthographic ? orthoCam : cam
        // An internal render target smaller than the UI on low-memory GPUs.
        // Keep the View3D item at its normal size so picking, overlays, and UI
        // stay in their regular coordinate system.
        readonly property real nativeDpr: Math.max(.25, Screen.devicePixelRatio || 1)
        // A focused view needs enough image pixels for the physical lettering
        // and socket rims. Keep the cheaper 720p ceiling on the whole lab.
        readonly property bool detailPass: win.faceBox !== null && win.cameraRange < .70
        readonly property int lightMaxWidth: detailPass ? 1600 : 1280
        readonly property int lightMaxHeight: detailPass ? 900 : 720
        readonly property real lightScale: Math.min(1, lightMaxWidth / Math.max(1, width * nativeDpr),
                                                   lightMaxHeight / Math.max(1, height * nativeDpr))
        explicitTextureWidth: win.lightRendering ? Math.max(1, Math.round(width * nativeDpr * lightScale)) : 0
        explicitTextureHeight: win.lightRendering ? Math.max(1, Math.round(height * nativeDpr * lightScale)) : 0

        environment: ExtendedSceneEnvironment {
            backgroundMode: SceneEnvironment.Color
            clearColor: darkTheme ? "#1B2029" : "#CFD8E4"
            antialiasingMode: win.lightRendering ? SceneEnvironment.NoAA : SceneEnvironment.MSAA
            // FXAA softens one-pixel silkscreen strokes in the focused views.
            fxaaEnabled: win.lightRendering && !view3d.detailPass
            antialiasingQuality: SceneEnvironment.Medium
            lightProbe: studioIblUrl.length > 0 ? studioIblTex : null
            probeExposure: 0.94
            tonemapMode: ExtendedSceneEnvironment.TonemapModeFilmic
            exposure: 0.69
            ditheringEnabled: true
            // Contact contrast within a few millimetres, rather than a wide dark halo.
            aoStrength: win.lightRendering ? 0 : 50
            aoDistance: 0.017
            aoSoftness: 53
            aoBias: 0.0006
            aoSampleRate: 2
        }

        // Iluminación PBR calibrada con sombras de contacto suaves en la mesa
        DirectionalLight {
            eulerRotation.x: -48
            eulerRotation.y: 34
            brightness: 1.19
            color: "#FFF7EE"
            ambientColor: "#20232D"
            castsShadow: !win.lightRendering
            shadowMapQuality: Light.ShadowMapQualityHigh
            shadowFactor: 82
            shadowBias: 0.0009
            shadowMapFar: 4.0
            softShadowQuality: Light.PCF8
        }
        DirectionalLight {
            eulerRotation.x: -28
            eulerRotation.y: -135
            brightness: 0.33
            color: "#E2EBFA"
        }
        PointLight {
            position: Qt.vector3d(-0.24, 1.35, 0.50)
            brightness: 0.42
            color: "#FFFFFF"
            quadraticFade: 0.28
        }

        Node {
            id: camOrigin
            position: Qt.vector3d(0.04, 0.075, 0.045)
            eulerRotation: Qt.vector3d(-26, -4, 0)

            PerspectiveCamera {
                id: cam
                position: Qt.vector3d(0, 0, win.cameraRange)
                clipNear: win.cameraNear
                clipFar: 14.0
                fieldOfView: 38
            }
            OrthographicCamera {
                id: orthoCam
                position: Qt.vector3d(win.mountShift, 0, win.cameraRange)
                clipNear: win.cameraNear
                clipFar: 14
                // Match the apparent size of the orbit centre on switching lens.
                readonly property real dipScale: Math.max(1, view3d.height) / (2 * Math.tan(19 * Math.PI / 180) * Math.max(.025, win.cameraRange))
                // Explicit render targets use DPR 1 even on HiDPI displays.
                readonly property bool explicitMount: win.mountingBoard && view3d.explicitTextureHeight > 0
                horizontalMagnification: dipScale * (explicitMount ? view3d.explicitTextureWidth / Math.max(1,view3d.width) : 1)
                verticalMagnification: dipScale * (explicitMount ? view3d.explicitTextureHeight / Math.max(1,view3d.height) : 1)
            }
        }

        // Panning and wheel input are routed by viewportMouse only.
        ArduinoBench {
            id: unoBench
            visible: win.arduinoPanelOpen || hasWiring || win.activeView === "Montaje UNO"
            assemblyView: win.activeView === "Montaje UNO"
            stateData: visible ? bridge.arduinoStateMap : ({})
        }

        // TEC IMG_0071: both keys are opal; the yellow and green trails
        // around them are printed ink, not the light source.
        PrincipledMaterial {
            id: outputOneOpal
            readonly property bool lit: bridge.screenTick >= 0 && bridge.controlDepressed("HAN_BTN_OUT1")
            baseColor: "#c2c1ba"
            specularAmount: .31
            roughness: .54
            emissiveFactor: lit ? Qt.vector3d(.31, .28, .37) : Qt.vector3d(0, 0, 0)
        }
        PrincipledMaterial {
            id: outputTwoOpal
            readonly property bool lit: bridge.screenTick >= 0 && bridge.controlDepressed("HAN_BTN_OUT2")
            baseColor: "#c2c1ba"
            specularAmount: .31
            roughness: .54
            emissiveFactor: lit ? Qt.vector3d(.31, .28, .37) : Qt.vector3d(0, 0, 0)
        }
        // Chasis estáticos + mesa/pared/hoja EL-2110
        RuntimeLoader {
            id: labScene
            source: sceneGlbUrl
            onStatusChanged: {
                if (status === RuntimeLoader.Success) {
                    bridge.markChassisPickable(this)
                    win.hanOutput2Body = bridge.bindHanLamp(this, 2, outputTwoOpal)
                    if (win.hanOutput2Body) win.hanOutput2Rest = win.hanOutput2Body.z
                    else console.warn("HDG: OUT2 mesh or private material unavailable")
                    win.sceneReady = true
                    if (shotDelay.interval > 0) shotDelay.restart()
                }
            }
        }

        // Surfaces match the room installed by tools/scene_mechanics.py.
        // The coated wall sits behind the actual window frame and cable duct;
        // the tile joint lines remain visible below the local support shadow.
        Model {
            source: "#Rectangle"
            position: Qt.vector3d(0, 1.21, -3.976)
            scale: Qt.vector3d(.084, .0394, 1)
            pickable: false
            castsShadows: false
            materials: [PrincipledMaterial {
                baseColorMap: Texture {
                    textureData: workshopWallData
                    generateMipmaps: true
                    mipFilter: Texture.Linear
                }
                roughness: .9
                specularAmount: .18
            }]
        }
        Model {
            source: "#Rectangle"
            position: Qt.vector3d(.05, -.759, -.02)
            eulerRotation.x: -90
            scale: Qt.vector3d(.04, .028, 1)
            pickable: false
            castsShadows: false
            receivesShadows: false
            materials: [PrincipledMaterial {
                lighting: PrincipledMaterial.NoLighting
                alphaMode: PrincipledMaterial.Blend
                baseColorMap: Texture {
                    textureData: benchFloorContactData
                    generateMipmaps: true
                    mipFilter: Texture.Linear
                }
            }]
        }

        // Static contact shadows above the bench, never a picking target.
        Model {
            source: "#Rectangle"
            position: Qt.vector3d(.05, .00035, -.02)
            eulerRotation.x: -90
            scale: Qt.vector3d(.024, .012, 1)
            pickable: false
            castsShadows: false
            receivesShadows: false
            materials: [PrincipledMaterial {
                lighting: PrincipledMaterial.NoLighting
                alphaMode: PrincipledMaterial.Blend
                baseColorMap: Texture {
                    textureData: benchShadowData
                    generateMipmaps: true
                    mipFilter: Texture.Linear
                    minFilter: Texture.Linear
                }
            }]
        }

        // Superficie pickable milimétrica sobre los hoyos de la protoboard (H06)
        Model {
            id: pbSurfacePick
            source: "#Rectangle"
            visible: bridge.breadboardInfo.px !== undefined
            position: bridge.breadboardInfo.px !== undefined
                ? Qt.vector3d(bridge.breadboardInfo.px, bridge.breadboardInfo.py, bridge.breadboardInfo.pz)
                : Qt.vector3d(0, 0, 0)
            rotation: bridge.breadboardInfo.qw !== undefined
                ? Qt.quaternion(bridge.breadboardInfo.qw, bridge.breadboardInfo.qx, bridge.breadboardInfo.qy, bridge.breadboardInfo.qz)
                : Qt.quaternion(1, 0, 0, 0)
            scale: Qt.vector3d(0.172 / 100.0, 0.108 / 100.0, 1.0)
            castsShadows: false
            receivesShadows: !win.lightRendering
            pickable: true
            objectName: "PB_SURFACE"
            materials: [boardLegendMat]
        }

        // Carrier and legend share the calibration frame but not the pick
        // plane. Local Z is normal to the top; .00368 m clears the green deck.
        Node {
            position: pbSurfacePick.position
            rotation: pbSurfacePick.rotation
            visible: pbSurfacePick.visible
            // No geometry is requested in Light mode or for a distant bench.
            // The underlying legend and the single hit plane remain unchanged.
            Model {
                objectName: "PB_SOCKET_RECESSES"
                readonly property bool detailed: win.sceneReady && !win.lightRendering &&
                    win.cameraRange < .68 && (win.activeView === "Protoboard" ||
                    win.activeView === "Montaje UNO" || win.activeView === "Arduino" || win.inspectBoard)
                visible: detailed
                geometry: detailed ? boardRecesses.geometry() : null
                castsShadows: false
                pickable: false
                materials: [PrincipledMaterial {
                    vertexColorsEnabled: true
                    roughness: .51
                    specularAmount: .29
                }]
            }
            Model {
                source: "#Rectangle"
                position: Qt.vector3d(-.018, 0, -.0097)
                scale: Qt.vector3d(.00212, .00142, 1)
                pickable: false
                castsShadows: false
                materials: [PrincipledMaterial {
                    baseColorMap: Texture {
                        textureData: boardCarrierData
                        generateMipmaps: true
                        mipFilter: Texture.Linear
                    }
                    roughness: .32
                    specularAmount: .44
                    clearcoatAmount: .29
                    clearcoatRoughnessAmount: .19
                }]
            }
        }

        // The three banana sockets are outside the rectangular breadboard.
        // Keep the opening pickable even after inserting a lead. Dynamic cable
        // meshes never intercept clicks. Centres are the manifest terminals.
        Repeater3D {
            model: ["BP:0", "BP:1", "BP:2"]
            delegate: Model {
                readonly property var post: bridge.endpointWorldPos(modelData)
                source: "#Cylinder"
                objectName: "PB_SURFACE"
                pickable: true
                castsShadows: false
                receivesShadows: false
                position: Qt.vector3d(post.x, post.y, post.z)
                scale: Qt.vector3d(.000166, .000004, .000166)
                materials: [PrincipledMaterial {
                    lighting: PrincipledMaterial.NoLighting
                    alphaMode: PrincipledMaterial.Blend
                    baseColor: "#01000000"
                }]
            }
        }


        // Instrumento 3D opt-in: NanoVNA-H4 (133 x 75 x 18 mm) con LCD 480x320 en vivo (win32-shm) y jog físico
        Node {
            id: nanovnaBench3d
            objectName: "NANOVNA_H4_UNIT"
            visible: bridge.vnaFirmwareState !== "off" || win.activeView === "NanoVNA-H4"
            position: Qt.vector3d(0.56, 0.026, 0.25)
            eulerRotation: Qt.vector3d(-34, -12, 0)
            // Carcasa aluminio anodizado negro (133 x 75 x 18 mm)
            Model {
                source: "#Cube"
                scale: Qt.vector3d(0.00133, 0.00075, 0.00018)
                pickable: false
                materials: [PrincipledMaterial { baseColor: "#1B1E24"; metalness: 0.45; roughness: 0.42 }]
            }
            // Marco biselado de la pantalla LCD 4"
            Model {
                source: "#Cube"
                position: Qt.vector3d(0.004, 0.0, 0.0092)
                scale: Qt.vector3d(0.00098, 0.00064, 0.00001)
                pickable: false
                materials: [PrincipledMaterial { baseColor: "#0A0C10"; metalness: 0.1; roughness: 0.22 }]
            }
            // Pantalla LCD 480x320 texturizada en vivo desde firmware real NanoVNA-H4 v1.2.46 (táctil en 3D)
            Model {
                objectName: "VNA_SCREEN"
                source: "#Rectangle"
                position: Qt.vector3d(0.004, 0.0, 0.0098)
                scale: Qt.vector3d(0.00090, 0.00060, 1.0)
                pickable: nanovnaBench3d.visible
                castsShadows: false
                receivesShadows: false
                materials: [PrincipledMaterial {
                    lighting: PrincipledMaterial.NoLighting
                    baseColorMap: Texture {
                        textureData: vnaTexData
                        minFilter: Texture.Linear
                        magFilter: Texture.Linear
                    }
                }]
            }
            // Conectores SMA dorados CH0 (S11) y CH1 (S21) en el borde izquierdo (pickables)
            Model {
                objectName: "VNA_JACK_CH0"
                source: "#Cylinder"
                position: Qt.vector3d(-0.071, 0.017, 0.0)
                eulerRotation: Qt.vector3d(0, 0, 90)
                scale: Qt.vector3d(0.000075, 0.00010, 0.000075)
                pickable: nanovnaBench3d.visible
                materials: [PrincipledMaterial { baseColor: "#D4AF37"; metalness: 0.88; roughness: 0.24 }]
            }
            Model {
                objectName: "VNA_JACK_CH1"
                source: "#Cylinder"
                position: Qt.vector3d(-0.071, -0.017, 0.0)
                eulerRotation: Qt.vector3d(0, 0, 90)
                scale: Qt.vector3d(0.000075, 0.00010, 0.000075)
                pickable: nanovnaBench3d.visible
                materials: [PrincipledMaterial { baseColor: "#D4AF37"; metalness: 0.88; roughness: 0.24 }]
            }
            // Interruptor deslizante Power en el borde superior derecho
            Model {
                objectName: "VNA_BTN_POWER"
                source: "#Cube"
                position: Qt.vector3d(0.048, 0.0395, 0.0)
                scale: Qt.vector3d(0.00014, 0.00005, 0.00009)
                pickable: nanovnaBench3d.visible
                materials: [PrincipledMaterial { baseColor: bridge.vnaFirmwareState !== "off" ? "#1E8E5A" : "#8A2B2B"; metalness: 0.25; roughness: 0.4 }]
            }
            // Interruptor jog superior de 3 vías (pickable en 3D -> LabBridge::activateControl -> firmware)
            Model {
                objectName: "VNA_BTN_LEFT"
                source: "#Cube"
                position: Qt.vector3d(-0.022, 0.0395, 0.0)
                scale: Qt.vector3d(0.00014, 0.00005, 0.00009)
                pickable: nanovnaBench3d.visible
                materials: [PrincipledMaterial { baseColor: "#404B5A"; metalness: 0.25; roughness: 0.45 }]
            }
            Model {
                objectName: "VNA_BTN_PUSH"
                source: "#Cube"
                position: Qt.vector3d(0.0, 0.0405, 0.0)
                scale: Qt.vector3d(0.00016, 0.00006, 0.00010)
                pickable: nanovnaBench3d.visible
                materials: [PrincipledMaterial { baseColor: "#6B7C93"; metalness: 0.35; roughness: 0.35 }]
            }
            Model {
                objectName: "VNA_BTN_RIGHT"
                source: "#Cube"
                position: Qt.vector3d(0.022, 0.0395, 0.0)
                scale: Qt.vector3d(0.00014, 0.00005, 0.00009)
                pickable: nanovnaBench3d.visible
                materials: [PrincipledMaterial { baseColor: "#404B5A"; metalness: 0.25; roughness: 0.45 }]
            }
        }

        // Instrumento 3D opt-in: tinySA Ultra (117 x 72 x 23 mm) con LCD 480x320 en vivo (win32-shm) y jog físico
        Node {
            id: tinysaBench3d
            objectName: "TINYSA_ULTRA_UNIT"
            visible: bridge.saFirmwareState !== "off" || win.activeView === "tinySA Ultra"
            position: Qt.vector3d(0.72, 0.026, 0.25)
            eulerRotation: Qt.vector3d(-34, -16, 0)
            Model {
                source: "#Cube"
                scale: Qt.vector3d(0.00117, 0.00072, 0.00023)
                pickable: false
                materials: [PrincipledMaterial { baseColor: "#14171D"; metalness: 0.42; roughness: 0.46 }]
            }
            Model {
                source: "#Cube"
                position: Qt.vector3d(0.003, 0.0, 0.0118)
                scale: Qt.vector3d(0.00096, 0.00062, 0.00001)
                pickable: false
                materials: [PrincipledMaterial { baseColor: "#080A0E"; metalness: 0.1; roughness: 0.22 }]
            }
            Model {
                objectName: "SA_SCREEN"
                source: "#Rectangle"
                position: Qt.vector3d(0.003, 0.0, 0.0124)
                scale: Qt.vector3d(0.00088, 0.000586, 1.0)
                pickable: tinysaBench3d.visible
                castsShadows: false
                receivesShadows: false
                materials: [PrincipledMaterial {
                    lighting: PrincipledMaterial.NoLighting
                    baseColorMap: Texture {
                        textureData: saTexData
                        minFilter: Texture.Linear
                        magFilter: Texture.Linear
                    }
                }]
            }
            // Conectores SMA dorados RF IN y CAL OUT en el borde izquierdo (pickables)
            Model {
                objectName: "SA_JACK_RF"
                source: "#Cylinder"
                position: Qt.vector3d(-0.063, 0.016, 0.0)
                eulerRotation: Qt.vector3d(0, 0, 90)
                scale: Qt.vector3d(0.000075, 0.00010, 0.000075)
                pickable: tinysaBench3d.visible
                materials: [PrincipledMaterial { baseColor: "#D4AF37"; metalness: 0.88; roughness: 0.24 }]
            }
            Model {
                objectName: "SA_JACK_CAL"
                source: "#Cylinder"
                position: Qt.vector3d(-0.063, -0.016, 0.0)
                eulerRotation: Qt.vector3d(0, 0, 90)
                scale: Qt.vector3d(0.000075, 0.00010, 0.000075)
                pickable: tinysaBench3d.visible
                materials: [PrincipledMaterial { baseColor: "#D4AF37"; metalness: 0.88; roughness: 0.24 }]
            }
            // Interruptor deslizante Power en el borde superior derecho
            Model {
                objectName: "SA_BTN_POWER"
                source: "#Cube"
                position: Qt.vector3d(0.044, 0.038, 0.0)
                scale: Qt.vector3d(0.00014, 0.00005, 0.00009)
                pickable: tinysaBench3d.visible
                materials: [PrincipledMaterial { baseColor: bridge.saFirmwareState !== "off" ? "#1E8E5A" : "#8A2B2B"; metalness: 0.25; roughness: 0.4 }]
            }
            // Jog físico superior de 3 vías (pickable en 3D -> LabBridge::activateControl -> tinySA Ultra)
            Model {
                objectName: "SA_BTN_LEFT"
                source: "#Cube"
                position: Qt.vector3d(-0.020, 0.038, 0.0)
                scale: Qt.vector3d(0.00014, 0.00005, 0.00009)
                pickable: tinysaBench3d.visible
                materials: [PrincipledMaterial { baseColor: "#404B5A"; metalness: 0.25; roughness: 0.45 }]
            }
            Model {
                objectName: "SA_BTN_PUSH"
                source: "#Cube"
                position: Qt.vector3d(0.0, 0.039, 0.0)
                scale: Qt.vector3d(0.00016, 0.00006, 0.00010)
                pickable: tinysaBench3d.visible
                materials: [PrincipledMaterial { baseColor: "#6B7C93"; metalness: 0.35; roughness: 0.35 }]
            }
            Model {
                objectName: "SA_BTN_RIGHT"
                source: "#Cube"
                position: Qt.vector3d(0.020, 0.038, 0.0)
                scale: Qt.vector3d(0.00014, 0.00005, 0.00009)
                pickable: tinysaBench3d.visible
                materials: [PrincipledMaterial { baseColor: "#404B5A"; metalness: 0.25; roughness: 0.45 }]
            }
        }

        // Controles físicos 3D individuales (H03 + H04: picking 1-a-1 + animación mecánica en eje real)
        Repeater3D {
            id: physicalControls
            model: sceneControls
            delegate: Node {
                objectName: modelData.id
                readonly property real travelMm: animNode.position.z * 1000
                position: Qt.vector3d(modelData.px, modelData.py, modelData.pz)
                rotation: Qt.quaternion(modelData.qw, modelData.qx, modelData.qy, modelData.qz)

                Node {
                    id: animNode
                    readonly property bool isKnob: modelData.kind === "knob"
                    readonly property bool depressed: modelData.id === "HAN_BTN_OUT1"
                        ? win.hanPressedOutput === modelData.id
                        : !isKnob && bridge.screenTick >= 0 && bridge.controlDepressed(modelData.id)
                    readonly property real targetAngle: isKnob ? Number(bridge.controlAngles[modelData.id] || 0.0) : 0.0
                    // Keep the scalar bindings separate from Qt Quick 3D's
                    // compound vector/quaternion properties. Local +Z faces
                    // the viewer: increasing the setting turns clockwise.
                    property real shownAngle: targetAngle
                    property real shownDepth: depressed ? -0.0020 : 0.0
                    Behavior on shownAngle { NumberAnimation { duration: 75 } }
                    Behavior on shownDepth { NumberAnimation { duration: 60 } }
                    eulerRotation: Qt.vector3d(0, 0, -shownAngle)
                    position: Qt.vector3d(0, 0, shownDepth)

                    RuntimeLoader {
                        source: modelData.glbUrl
                        onStatusChanged: {
                            if (status === RuntimeLoader.Success) {
                                var nMarked = bridge.markSubtreePickable(this, modelData.id)
                                if (nMarked === 0) win.markPickableRecursive(this, modelData.id)
                                if (modelData.id === "HAN_BTN_OUT1") {
                                    win.hanOutput1Body = bridge.bindHanLamp(this, 1, outputOneOpal)
                                    if (!win.hanOutput1Body) console.warn("HDG: OUT1 mesh or private material unavailable")
                                }
                                win.loadedControlsCount += 1
                            }
                        }
                    }
                }
            }
        }

        // Type and silk referenced to the panel coordinates of the TEC image.
        Node {
            position: Qt.vector3d(screenAnchors.hantek.pos[0], screenAnchors.hantek.pos[1], screenAnchors.hantek.pos[2])
            rotation: Qt.quaternion(screenAnchors.hantek.quat[0], screenAnchors.hantek.quat[1], screenAnchors.hantek.quat[2], screenAnchors.hantek.quat[3])
            // Standalone CH1/2 cap. Its hit rectangle and body use the same datum;
            // the stationary printing sits behind this surface, never over it.
            Model {
                source: "#Cube"
                position: Qt.vector3d(.080, -.053, -.0017)
                scale: Qt.vector3d(.00015, .00008, .00004)
                pickable: false
                materials: [PrincipledMaterial { baseColor: "#242326"; roughness: .67 }]
            }
            Model {
                source: "#Rectangle"
                // Anchor Z=121.20 mm, panel=119.00, raised insert<=119.14.
                // Silk at 119.52 clears the insert and remains behind a fully
                // pressed 121.75 mm navigation/output cap (2 mm travel).
                position: Qt.vector3d(.054, -.004, -.00168)
                scale: Qt.vector3d(.003, .0011, 1)
                pickable: false
                castsShadows: false
                receivesShadows: false
                materials: [PrincipledMaterial {
                    roughness: .59
                    alphaMode: PrincipledMaterial.Mask
                    alphaCutoff: .40
                    baseColorMap: Texture {
                        textureData: generatorLegendData
                        generateMipmaps: true
                        mipFilter: Texture.Linear
                        minFilter: Texture.Linear
                    }
                }]
            }
        }

        // Thin, non-occluding pick surfaces on buttons embedded in the GLB.
        Repeater3D {
            model: win.panelAreas
            delegate: Model {
                source: "#Rectangle"
                objectName: modelData.id
                pickable: true
                castsShadows: false
                receivesShadows: false
                position: Qt.vector3d(modelData.px, modelData.py, modelData.pz)
                rotation: Qt.quaternion(modelData.qw, modelData.qx, modelData.qy, modelData.qz)
                scale: Qt.vector3d(modelData.w * .00001, modelData.h * .00001, 1)
                materials: [PrincipledMaterial {
                    lighting: PrincipledMaterial.NoLighting
                    alphaMode: PrincipledMaterial.Blend
                    baseColor: win.hoverControlId === modelData.id ? "#301a99e8" : "#01000000"
                }]
            }
        }

        // Componentes en protoboard + cables punto-a-punto + sondas dinámicas (H06)
        Repeater3D {
            model: bridge.dynamicMeshes
            delegate: Model {
                id: leadMesh
                readonly property string partId: modelData.benchPartId || ""
                objectName: partId.length ? "PART:" + partId : ""
                readonly property bool tracing: leadInspector.focusedLead !== ""
                readonly property bool followed: tracing && modelData.externalLead === true
                    && leadInspector.follows(modelData.traceKey, modelData.sharedStem || 0)
                readonly property bool aiChangedPart: partId.length > 0 && !!liveMcp
                    && (liveMcp.aiHighlightedIds || []).indexOf(partId) >= 0
                visible: !(sweptCable && win.hideBoardWires)
                opacity: modelData.externalLead === true && (tracing ? !followed : win.inspectBoard) ? .13 : 1
                castsShadows: opacity > .5 && modelData.glass !== true
                // Analytic shapes for small fittings, cached meshes for silhouettes and extruded wire jackets.
                readonly property bool sweptCable: modelData.kind === "cable"
                readonly property bool boxShape: modelData.kind === "box"
                geometry: sweptCable ? (modelData.cableGeometry || null) : (modelData.packageGeometry || null)
                source: sweptCable || modelData.packageGeometry ? ""
                    : boxShape ? "#Cube" : modelData.kind === "sphere" ? "#Sphere" : "#Cylinder"
                position: Qt.vector3d(modelData.px, modelData.py, modelData.pz)
                rotation: Qt.quaternion(modelData.qw, modelData.qx, modelData.qy, modelData.qz)
                scale: sweptCable ? Qt.vector3d(1, 1, 1)
                    : boxShape ? Qt.vector3d(modelData.dx / 100.0, modelData.dy / 100.0, modelData.dz / 100.0)
                    : modelData.kind === "sphere"
                        ? Qt.vector3d(modelData.rad / 50.0, modelData.rad / 50.0, modelData.rad / 50.0)
                        : Qt.vector3d(modelData.rad / 50.0, modelData.len / 100.0, modelData.rad / 50.0)
                // Probe placement, wiring and servicing need the original hole hit.
                // Qt 6.8 must never build a picking BVH for the procedural,
                // shared package or cable geometries. Use a primitive hit
                // volume at the same transform, only in bench inspection.
                readonly property bool canInspect: partId.length > 0 && !sweptCable
                    && win.schematicPanelOpen && bridge.activeTool === "inspect"
                pickable: canInspect && !modelData.packageGeometry
                Repeater3D {
                    model: leadMesh.canInspect && leadMesh.geometry ? 1 : 0
                    delegate: Model {
                        source: leadMesh.boxShape ? "#Cube" : "#Cylinder"
                        objectName: leadMesh.objectName
                        pickable: true
                        castsShadows: false
                        receivesShadows: false
                        materials: [PrincipledMaterial {
                            lighting: PrincipledMaterial.NoLighting
                            alphaMode: PrincipledMaterial.Blend
                            baseColor: "#01000000"
                        }]
                    }
                }
                materials: [
                    PrincipledMaterial {
                        baseColor: modelData.color
                        emissiveFactor: leadMesh.followed ? Qt.vector3d(.1, .6, .76)
                            : (leadMesh.aiChangedPart ? Qt.vector3d(.08, .48, .62)
                            : Qt.vector3d(modelData.er || 0, modelData.eg || 0, modelData.eb || 0))
                        metalness: modelData.metal
                        roughness: modelData.rough
                        alphaMode: modelData.glass === true ? PrincipledMaterial.Blend : PrincipledMaterial.Default
                        clearcoatAmount: modelData.coat || 0
                        clearcoatRoughnessAmount: 0.18
                    }
                ]
            }
        }

        // Non-invasive centre gauge. Slide the carriage without rebuilding
        // bench meshes or creating a model for every tick on the steel beam.
        Repeater3D {
            model: win.gauge.a ? 1 : 0
            delegate: Node {
                objectName: "caliperFrame"
                position: win.gauge.origin || Qt.vector3d(0,0,0)
                rotation: win.gauge.rotation || Qt.quaternion(1,0,0,0)
                scale: Qt.vector3d(.001,.001,.001)
                // Generic centre gauge; this is not a branded metrology
                // instrument or a vernier. Never move the nominal datums with
                // the decorative bevel. X remains 0 and the selected span.
                ProceduralMesh {
                    id: jawShape
                    readonly property var dataSet: {
                        const v=[], n=[], ix=[]
                        function face(a,b,c,d) {
                            const base=v.length, axis=b.minus(a).crossProduct(d.minus(a)).normalized()
                            v.push(a,b,c,d); n.push(axis,axis,axis,axis)
                            ix.push(base,base+1,base+2,base,base+2,base+3)
                        }
                        function cap(row) {
                            // Three quads cover the octagonal end without a
                            // coincident centre point or degenerate triangle.
                            face(row[0],row[1],row[2],row[3])
                            face(row[0],row[3],row[4],row[7])
                            face(row[7],row[4],row[5],row[6])
                        }
                        let last=[]
                        for (const p of [[.17,.96,.26],[1.6,.96,.78],[5.2,1.1,.78],[13.8,3.31,1.53],
                                         [15,3.6,1.65],[21,3.6,1.65],[25,3.6,1.65]]) {
                            const row=[], w=p[1], d=p[2], b=Math.min(.28,d*.36)
                            for (const q of [[b,-d],[w-b,-d],[w,-d+b],[w,d-b],[w-b,d],[b,d],[0,d-b],[0,-d+b]])
                                row.push(Qt.vector3d(q[0],p[0],q[1]))
                            if (!last.length) cap(row)
                            else for (let i=0;i<8;++i) face(last[i],row[i],row[(i+1)%8],last[(i+1)%8])
                            last=row
                        }
                        cap(last.reverse())
                        return {v:v,n:n,ix:ix}
                    }
                    primitiveMode: ProceduralMesh.Triangles
                    positions: dataSet.v; normals: dataSet.n; indexes: dataSet.ix
                }
                PrincipledMaterial {
                    id: jawSteel
                    baseColor: "#C1C8CA"; metalness: win.lightRendering ? .56 : .79; roughness: .27
                }
                Node {
                    eulerRotation.x: -24
                    Model {
                        objectName: "caliperFixed"; geometry: jawShape; eulerRotation.y: 180
                        pickable: false; castsShadows: false; materials: [jawSteel]
                    }
                    GaugePart { x: -2.3; y: 25; dx: 4.6; dy: 7; dz: 9 }
                    GaugePart { x: -2.3; y: 28.6; dx: 4.4; dy: .35; dz: 8; finish: "#149CB3"; specularMetal: .04 }
                    // Rolled edges of the beam, guide groove and dark
                    // backing stay clear of the moving nominal jaw.
                    GaugePart { x: 105.5; y: 26; dx: 211; dy: 4.5; dz: 7.45 }
                    Repeater3D {
                        model: [-1,1]
                        delegate: Node {
                            id: runner
                            required property int modelData
                            x: 105.5; y: 26; z: 3.73*modelData
                            GaugePart { dx: 211; dy: 3.77; dz: .51; finish: "#88929A" }
                            GaugePart { dx: 211; dy: .43; dz: .46; y: 1.98; eulerRotation.x: -45*runner.modelData; finish: "#D8E0E2" }
                            GaugePart { dx: 211; dy: .45; dz: .04; z: .27*runner.modelData; finish: "#4E5557" }
                        }
                    }
                    Model {
                        x: 105.5; y: 28.29; source: "#Rectangle"; eulerRotation.x: -90
                        scale: Qt.vector3d(2.11,.073,1); pickable: false; castsShadows: false
                        materials: PrincipledMaterial {
                            metalness: .34; roughness: .37
                            baseColorMap: Texture {
                                generateMipmaps: true; mipFilter: Texture.Linear
                                sourceItem: Canvas {
                                    width: 2110; height: 74
                                    onPaint: {
                                        const ctx=getContext("2d")
                                        const metal=ctx.createLinearGradient(0,0,0,height)
                                        metal.addColorStop(0,"#929B9F"); metal.addColorStop(.14,"#CCD1D1")
                                        metal.addColorStop(.48,"#B4BABC"); metal.addColorStop(.94,"#D0D4D5")
                                        metal.addColorStop(1,"#929B9F")
                                        ctx.fillStyle=metal; ctx.fillRect(0,0,width,height)
                                        for (let line=2;line<height;line+=2) {
                                            ctx.fillStyle=line%6 ? "rgba(255,255,255,0.06)" : "rgba(46,55,61,0.08)"
                                            ctx.fillRect(0,line,width,1)
                                        }
                                        ctx.fillStyle="#202B31"; ctx.font="bold 24px Arial"
                                        for (let i=0;i<=200;++i) {
                                            ctx.fillRect(10*i-1,0,2,i%10===0 ? 42 : i%5===0 ? 31 : 18)
                                            if (i%10===0) ctx.fillText(String(i),10*i+3,67)
                                        }
                                    }
                                }
                            }
                        }
                    }
                    Node {
                        x: win.gauge.mm || 0
                        Model {
                            objectName: "caliperSliding"; geometry: jawShape
                            pickable: false; castsShadows: false; materials: [jawSteel]
                        }
                        GaugeHousing { x: 16; y: 25; widthMm: 33; heightMm: 9.3; depthMm: 13.5 }
                        GaugeHousing { x: 13.9; y: 29.85; widthMm: 22; heightMm: .32; depthMm: 9.7; finish: "#4B5358" }
                        // Two slotted retainers, a casing split and one lock
                        // indicator. No fake buttons that cannot be pressed.
                        GaugeHousing { x: 16; y: 26.93; widthMm: 33.16; heightMm: .42; depthMm: 13.65; finish: "#131B21" }
                        GaugeHousing {
                            objectName: "caliperLockLens"
                            x: 29; y: 29.88; widthMm: 2.45; heightMm: .65; depthMm: 2.45; radiusMm: 1.17
                            finish: win.gauge.locked ? "#18AC87" : "#CF8626"
                        }
                        Repeater3D {
                            model: [-1,1]
                            delegate: Node {
                                required property int modelData
                                x: 29; y: 29.72; z: 4.22*modelData
                                GaugePart { dx: 2.67; dy: .23; dz: 2.67; source: "#Cylinder"; finish: "#141A1E"; specularMetal: .11 }
                                GaugePart { dx: 2.05; dy: .33; dz: 2.05; y: .05; source: "#Cylinder"; finish: "#C0CACC" }
                                GaugePart { dx: 1.52; dy: .052; dz: .29; y: .231; eulerRotation.y: 32; finish: "#293135" }
                            }
                        }
                        Node {
                            // The knurl follows the carriage, not a timer.
                            x: 20.9; y: 19.1; z: 1.7; eulerRotation.x: 90
                             GaugePart { dx: 5.5; dy: 4.2; dz: 5.5; source: "#Cylinder"; finish: "#8C959B" }
                            Repeater3D {
                                model: 18
                                delegate: Node {
                                    required property int index
                                    eulerRotation.y: index*20 - (win.gauge.mm || 0)/2.75*180/Math.PI
                                    GaugePart { x: 2.75; dx: .34; dy: 4.05; dz: .28; finish: "#8B9297" }
                                }
                            }
                        }
                        // The engraved index on the moving face is on the
                        // same X=span datum as the inside measuring flat.
                        GaugePart { x: .63; y: 29.8; dx: 1.89; dy: .36; dz: 10.8; finish: "#DDA249"; specularMetal: .12 }
                        GaugePart { objectName: "caliperIndex"; x: 0; y: 30.01; dx: .29; dy: .11; dz: 10.74; finish: "#333839"; specularMetal: .18 }
                        GaugePart { x: 13.9; y: 29.88; dx: 21.9; dy: .55; dz: 9.5; finish: "#455663"; specularMetal: .27 }
                        Model {
                            x: 13.9; y: 30.21; source: "#Rectangle"; eulerRotation.x: -90
                            scale: Qt.vector3d(.207,.083,1); pickable: false; castsShadows: false
                            materials: PrincipledMaterial {
                                lighting: PrincipledMaterial.NoLighting
                                baseColorMap: Texture {
                                    generateMipmaps: true; mipFilter: Texture.Linear
                                    sourceItem: Rectangle {
                                        width: 400; height: 160
                                        gradient: Gradient {
                                            GradientStop { position: 0; color: "#8F9D8C" }
                                            GradientStop { position: .19; color: "#BCCCBA" }
                                            GradientStop { position: .82; color: "#C6D3BF" }
                                            GradientStop { position: 1; color: "#A2B29E" }
                                        }
                                        // Draw each LCD digit from the same rounded
                                        // text as the accessibility readout. The mask
                                        // includes the decimal comma; no clipping at
                                        // three whole digits, no fake precision.
                                        Canvas {
                                            anchors.fill: parent
                                            property string displayText: win.gaugeText
                                            onDisplayTextChanged: requestPaint()
                                            onPaint: {
                                                const c=getContext("2d")
                                                c.reset()
                                                const s=displayText.replace(" mm","")
                                                const codes=[63,6,91,79,102,109,125,7,127,111]
                                                function segment(x,y,w,h,active) {
                                                    c.fillStyle=active ? "#142B24" : "rgba(25,48,38,.047)"
                                                    const d=Math.min(w,h)*.43
                                                    c.beginPath()
                                                    if (w>h) {
                                                        c.moveTo(x,y+h/2); c.lineTo(x+d,y); c.lineTo(x+w-d,y)
                                                        c.lineTo(x+w,y+h/2); c.lineTo(x+w-d,y+h); c.lineTo(x+d,y+h)
                                                    } else {
                                                        c.moveTo(x+w/2,y); c.lineTo(x+w,y+d); c.lineTo(x+w,y+h-d)
                                                        c.lineTo(x+w/2,y+h); c.lineTo(x,y+h-d); c.lineTo(x,y+d)
                                                    }
                                                    c.closePath(); c.fill()
                                                }
                                                let x=s==="—" ? 167 : 319-59*s.replace(",","").length-15
                                                for (const character of s) {
                                                    if (character===",") {
                                                        c.fillStyle="#142B24"; c.fillRect(x-2,118,12,12)
                                                        c.fillRect(x-3,130,7,8); x+=15; continue
                                                    }
                                                    const code=character==="—" ? 64 : codes[Number(character)]
                                                    segment(x+5,22,42,11,code&1)
                                                    segment(x+42,28,11,47,code&2)
                                                    segment(x+42,79,11,47,code&4)
                                                    segment(x+5,121,42,11,code&8)
                                                    segment(x,79,11,47,code&16)
                                                    segment(x,28,11,47,code&32)
                                                    segment(x+5,72,42,11,code&64)
                                                    x+=59
                                                }
                                            }
                                        }
                                        Text {
                                            anchors.right: parent.right; anchors.rightMargin: 9
                                            anchors.bottom: parent.bottom; anchors.bottomMargin: 23
                                            text: "mm"; color: "#203A30"; font.family: "Arial"
                                            font.pixelSize: 35; font.weight: Font.DemiBold
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
        // Hovering must not reconstruct the instruments and cables for each hole.
        Repeater3D {
            model: win.measuring && win.gauge.locked ? [] : [bridge.hoveredHole, bridge.pendingHoleA]
            delegate: Model {
                readonly property var marker: modelData.length > 0 ? bridge.endpointWorldPos(modelData) : null
                visible: !!marker
                source: "#Cylinder"
                position: marker ? Qt.vector3d(marker.x, marker.y + 0.0008, marker.z) : Qt.vector3d(0, 0, 0)
                scale: Qt.vector3d(.000023, .000012, .000023)
                pickable: false
                castsShadows: false
                materials: [ PrincipledMaterial {
                    lighting: PrincipledMaterial.NoLighting
                    baseColor: index === 0 ? "#30D158" : "#FFD60A"
                } ]
            }
        }

        // 4 pantallas vivas GPU alineadas con scene_manifest.json
        Model {
            id: liveScopeScreen
            source: "#Rectangle"
            position: Qt.vector3d(screenAnchors.scope.pos[0], screenAnchors.scope.pos[1], screenAnchors.scope.pos[2])
            rotation: Qt.quaternion(screenAnchors.scope.quat[0], screenAnchors.scope.quat[1], screenAnchors.scope.quat[2], screenAnchors.scope.quat[3])
            scale: Qt.vector3d(screenAnchors.scope.size[0] / 100.0, screenAnchors.scope.size[1] / 100.0, 1.0)
            pickable: false
            materials: [scopeMat]
        }
        Model {
            id: liveDmmScreen
            source: "#Rectangle"
            position: Qt.vector3d(screenAnchors.dmm.pos[0], screenAnchors.dmm.pos[1], screenAnchors.dmm.pos[2])
            rotation: Qt.quaternion(screenAnchors.dmm.quat[0], screenAnchors.dmm.quat[1], screenAnchors.dmm.quat[2], screenAnchors.dmm.quat[3])
            scale: Qt.vector3d(screenAnchors.dmm.size[0] / 100.0, screenAnchors.dmm.size[1] / 100.0, 1.0)
            pickable: false
            materials: [dmmMat]
        }
        Model {
            id: liveHantekScreen
            source: "#Rectangle"
            position: Qt.vector3d(screenAnchors.hantek.pos[0], screenAnchors.hantek.pos[1], screenAnchors.hantek.pos[2])
            rotation: Qt.quaternion(screenAnchors.hantek.quat[0], screenAnchors.hantek.quat[1], screenAnchors.hantek.quat[2], screenAnchors.hantek.quat[3])
            scale: Qt.vector3d(screenAnchors.hantek.size[0] / 100.0, screenAnchors.hantek.size[1] / 100.0, 1.0)
            pickable: false
            materials: [hantekMat]
        }
        Model {
            id: livePsuScreen
            source: "#Rectangle"
            position: Qt.vector3d(screenAnchors.psu.pos[0], screenAnchors.psu.pos[1], screenAnchors.psu.pos[2])
            rotation: Qt.quaternion(screenAnchors.psu.quat[0], screenAnchors.psu.quat[1], screenAnchors.psu.quat[2], screenAnchors.psu.quat[3])
            scale: Qt.vector3d(screenAnchors.psu.size[0] / 100.0, screenAnchors.psu.size[1] / 100.0, 1.0)
            pickable: false
            materials: [psuMat]
        }
    }

    Timer {
        id: shotDelay
        interval: 420
        repeat: false
        onTriggered: {
            if (win.sceneReady && shotOutPath.length > 0) {
                bridge.saveWindowShot(win, shotOutPath)
            }
        }
    }

    ResistiveOperatingPointDialog {
        id: operatingPointDialog
        controller: bridge
        darkTheme: win.darkTheme
        onClosed: { if (schOperatingPointButton.visible) schOperatingPointButton.forceActiveFocus() }
    }

    ScopeIntervalDialog {
        id: scopeIntervalPanel
        controller: bridge
    }

    MountedInventory {
        id: mountedBoardInventory
        controller: bridge
        darkTheme: win.darkTheme
        onClosed: { if (topPartCatalogButton.visible) topPartCatalogButton.forceActiveFocus() }
    }

    BreadboardCue {
        id: boardContactCue
        objectName: "boardContactCue"
        boardProjection: win.projectBoardPoint
        hasFaultSummary: practice.visible && bridge.faultSummary.length > 0
        drawing: draftEditor
        anchors.fill: view3d
        z: 2
        controller: bridge
        viewport: view3d
        visible: (win.activeView === "Protoboard" || win.activeView === "Montaje UNO") && !win.measuring
    }

    // The readout remains legible even edge-on, without a 2D input surface.
    Rectangle {
        visible: win.measuring; z: 2
        anchors.top: view3d.top; anchors.left: view3d.left; anchors.margins: 10
        width: Math.max(0, Math.min(view3d.width-20, gaugeLabel.implicitWidth+22))
        height: Math.max(32, gaugeLabel.implicitHeight+10); radius: 8; color: "#F51C2A31"
        Label {
            id: gaugeLabel; objectName: "caliperReadout"
            readonly property bool overPost: win.measuring && bridge.hoveredHole.startsWith("BP:")
            anchors.centerIn: parent; width: Math.max(0, parent.width-20); elide: Text.ElideRight
            wrapMode: Text.Wrap; maximumLineCount: 2
            color: overPost ? "#FFE2A6" : "#D4F6EC"; font.pixelSize: 13; font.weight: Font.DemiBold
            Accessible.name: text
            text: overPost ? "Borne elevado: elija un orificio del plano de la placa" :
                  !win.gauge.a ? "Elija el primer orificio · distancia nominal entre centros (mm)" :
                  !win.gauge.b ? bridge.holeLabel(win.gauge.a) + " · elija el segundo orificio" :
                  win.gaugeText + " · " + bridge.holeLabel(win.gauge.a) + " ↔ " + bridge.holeLabel(win.gauge.b)
                     + (win.gauge.locked ? " · Clic para repetir · Esc para salir" : " · Clic para fijar")
        }
    }

    // Manejador unificado de eventos de ratón/rueda/arrastre 3D (H02 + H03 + H06)
    MouseArea {
        id: viewportMouse
        // One pointer can hold SET VIEW or ON/OFF while moving to POWER.
        property string psuBootKey: ""
        onCanceled: {
            win.hanPressedOutput = ""
            psuBootKey = ""; bridge.endPanelHold(true); dragKnobId = ""; orbitActive = false
        }
        onExited: { hoverText = ""; hoverControlId = ""; bridge.clearBoardHover() }
        anchors.fill: view3d
        z: 1
        acceptedButtons: Qt.LeftButton
        hoverEnabled: true
        propagateComposedEvents: true

        readonly property bool dmmAim: bridge.activeTool === "dmm_r" || bridge.activeTool === "dmm_b"
        readonly property bool dmm2Aim: bridge.dmm2Installed && win.activeView === "Protoboard" && win.dmm2LeadArmed
        readonly property bool scopeAim: bridge.activeTool === "probe_tip" || bridge.activeTool === "probe_gnd"
                                          || bridge.activeTool === "probe2_tip" || bridge.activeTool === "probe2_gnd"
        readonly property string scopeRelease: (bridge.activeTool.endsWith("_tip") ? "Retirar punta " : "Retirar pinza ")
                                                + (bridge.activeTool.startsWith("probe2_") ? "2" : "1")
        function probeEye(surface) {
            // Orthographic sightlines are parallel; do not converge on the camera.
            return win.orthographic ? surface.plus(cam.scenePosition.minus(camOrigin.scenePosition))
                                    : cam.scenePosition
        }
        // Detents follow displacement from press, not the number of move events.
        // The release position is authoritative even if Qt coalesced every move.
        function advanceKnob(x, y) {
            const dx = x - dragStartX
            if (!Number.isFinite(dx) || !Number.isFinite(y)) {
                knobMoved = true
                return
            }
            if (Math.abs(dx) >= 4 || Math.abs(y - dragStartY) >= 4)
                knobMoved = true
            const target = Math.trunc(dx / 12)
            while (dragSteps !== target) {
                const direction = target > dragSteps ? 1 : -1
                const timeKnob = dragKnobId === "GDS_KNOB_SDIV"
                const before = timeKnob ? bridge.sdiv : 0
                bridge.activateControl(dragKnobId, direction)
                // A clipped step did not move the knob; do not undo it later.
                if (timeKnob && bridge.sdiv === before)
                    break
                dragSteps += direction
            }
        }
        onPositionChanged: (mouse) => {
            if (psuBootKey.length > 0) {
                mouse.accepted = true
                return
            }
            if (dragKnobId.length > 0) {
                advanceKnob(mouse.x, mouse.y)
                mouse.accepted = true
                return
            }
            if (orbitActive) {
                win.leaveFaceView()
                var odx = mouse.x - orbitLastX
                var ody = mouse.y - orbitLastY
                orbitLastX = mouse.x
                orbitLastY = mouse.y
                if (mouse.modifiers & Qt.ControlModifier) {
                    var sc = cam.position.z * 0.0018
                    const target = camOrigin.position.plus(camOrigin.right.times(-odx * sc)).plus(camOrigin.up.times(ody * sc))
                    camOrigin.position = Qt.vector3d(Math.max(-1.25, Math.min(1.35, target.x)),
                                                    Math.max(.012, Math.min(1.2, target.y)),
                                                    Math.max(-.85, Math.min(.75, target.z)))
                } else {
                    camOrigin.eulerRotation.y -= odx * 0.24
                    camOrigin.eulerRotation.x = Math.max(-90, Math.min(0, camOrigin.eulerRotation.x - ody * 0.18))
                }
                mouse.accepted = true
                return
            }
            var res = view3d.pick(mouse.x, mouse.y)
            if (!res.objectHit || res.objectHit.objectName !== "PB_SURFACE")
                bridge.clearBoardHover()
            if (res.objectHit && res.objectHit.objectName) {
                var nm = res.objectHit.objectName
                if (nm.startsWith("PART:")) {
                    hoverControlId = ""
                    hoverText = nm.slice(5) + " · Seleccionar en el esquema"
                    return
                }
                if (nm.startsWith("UNO_")) {
                    hoverControlId = ""
                    hoverText = unoBench.hint(nm)
                    return
                }
                if (nm === "PB_SURFACE") {
                    hoverControlId = ""
                    if (scopeAim) {
                        hoverText = "GDS · " + bridge.aimScope(probeEye(res.scenePosition), res.scenePosition, false)
                    } else if (dmm2Aim) {
                        hoverText = bridge.aimDmm2(res.scenePosition, false)
                    } else if (dmmAim) {
                        hoverText = "GDM · " + bridge.aimDmm(probeEye(res.scenePosition), res.scenePosition, false)
                    } else {
                        bridge.hoverBreadboardPoint(res.scenePosition.x, res.scenePosition.y, res.scenePosition.z)
                        hoverText = bridge.hoveredHole.length > 0
                            ? ("Protoboard: " + bridge.holeLabel(bridge.hoveredHole) + " (Herramienta: " + bridge.activeTool + ")")
                            : "Protoboard doble"
                    }
                } else {
                    hoverControlId = nm
                    hoverText = bridge.controlHint(nm)
                }
            } else {
                hoverControlId = ""
                hoverText = ""
            }
            mouse.accepted = false
        }

        onPressed: (mouse) => {
            var res = view3d.pick(mouse.x, mouse.y)
            if (res.objectHit && res.objectHit.objectName) {
                var name = res.objectHit.objectName
                if (name === "VNA_SCREEN" || name === "SA_SCREEN") {
                    const uv = res.uvPosition
                    const tx = Math.max(0, Math.min(479, Math.round(uv.x * 479)))
                    const ty = Math.max(0, Math.min(319, Math.round((1.0 - uv.y) * 319)))
                    bridge.firmwareVmTouch(name === "VNA_SCREEN" ? "nanovna_h4" : "tinysa_ultra", tx, ty)
                    mouse.accepted = true
                    return
                }
                if (name.startsWith("PART:")) {
                    bridge.setSelectedCompId(name.slice(5))
                    mouse.accepted = true
                    return
                }
                if (name.startsWith("UNO_")) {
                    unoBench.activate(name)
                    if (name.startsWith("UNO_SERVO") || name === "UNO_L298N")
                        hoverText = unoBench.hint(name)
                    mouse.accepted = true
                    return
                }
                if (!bridge.psuPower && (name === "GPE_BTN_SETVIEW" || name === "GPE_BTN_OUTPUT")) {
                    psuBootKey = name
                    bridge.activateControl(name, 1) // record the held key; no output change
                    mouse.accepted = true
                    return
                }
                if (name === "PB_SURFACE") {
                    if (scopeAim)
                        bridge.aimScope(probeEye(res.scenePosition), res.scenePosition, true)
                    else if (win.dmm2LeadArmed) {
                        if (dmm2Aim) bridge.aimDmm2(res.scenePosition, true)
                        else bridge.activeTool = "inspect"
                    } else if (dmmAim)
                        bridge.aimDmm(probeEye(res.scenePosition), res.scenePosition, true)
                    else
                        bridge.clickBreadboardPoint(res.scenePosition.x, res.scenePosition.y, res.scenePosition.z)
                    mouse.accepted = true
                    return
                }
                if (name.indexOf("_KNOB_") >= 0) {
                    dragKnobId = name
                    dragStartX = mouse.x
                    dragStartY = mouse.y
                    dragSteps = 0
                    knobMoved = false
                    mouse.accepted = true
                    return
                }
                if (name.indexOf("_BTN_") >= 0 || name.indexOf("_SIDE_") >= 0 || name.indexOf("_SK_") >= 0 || name.indexOf("_JACK_") >= 0 || name.indexOf("_TERM_") >= 0 || name.indexOf("_PORT_") >= 0) {
                    if (name === "GPE_BTN_SETVIEW" || name === "GDM_BTN_HOLD" || name === "GDM_BTN_2ND" ||
                            (name === "GDM_BTN_MXMN" && !bridge.dmmShift)) {
                        bridge.beginPanelHold(name)
                    }
                    if (name === "HAN_BTN_OUT1" || name === "HAN_BTN_OUT2")
                        win.hanPressedOutput = name
                    bridge.activateControl(name, 1)
                    mouse.accepted = true
                    return
                }
            }
            orbitActive = true
            orbitLastX = mouse.x
            orbitLastY = mouse.y
            mouse.accepted = true
        }

        onReleased: (mouse) => {
            win.hanPressedOutput = ""
            bridge.endPanelHold(false)
            if (psuBootKey.length > 0) {
                const endPick = view3d.pick(mouse.x, mouse.y)
                const held = psuBootKey
                psuBootKey = ""
                if (endPick.objectHit && endPick.objectHit.objectName === "GPE_BTN_POWER")
                    bridge.startPsuSetup(held)
                mouse.accepted = true
                return
            }
            if (dragKnobId.length > 0) {
                advanceKnob(mouse.x, mouse.y)
                if (!knobMoved)
                    bridge.activateControl(dragKnobId, 0) // push, not a wheel or drag step
                dragKnobId = ""
                mouse.accepted = true
                return
            }
            if (orbitActive) {
                orbitActive = false
                mouse.accepted = true
                return
            }
            mouse.accepted = false
        }

        onWheel: (wheel) => {
            var res = view3d.pick(wheel.x, wheel.y)
            if (res.objectHit && res.objectHit.objectName) {
                var nm = res.objectHit.objectName
                if (nm.indexOf("_KNOB_") >= 0) {
                    const dy = wheel.angleDelta.y
                    if (dy !== 0) {
                        // A single wheel event can carry several horizontal-position detents.
                        const count = nm === "GDS_KNOB_HPOS" ? Math.max(1, Math.trunc(Math.abs(dy) / 120)) : 1
                        const isFine = (wheel.modifiers & Qt.ShiftModifier) !== 0
                        bridge.activateControlFine(nm, dy > 0 ? count : -count, isFine)
                    }
                    wheel.accepted = true
                    return
                }
            }
            var dz = -wheel.angleDelta.y * 0.0008
            zoomFactor = Math.max(0.12, Math.min(3.0, zoomFactor * Math.exp(dz)))
            wheel.accepted = true
        }
    }

    // Tres grupos; se reordenan sin ocultar acciones al cambiar el DPI.
    Rectangle {
        id: topBar
        z: 3
        MouseArea { anchors.fill: parent; hoverEnabled: true; onWheel: wheel => wheel.accepted = true }
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.margins: 10
        height: narrow ? 124 : compact ? 86 : 48
        radius: 11
        color: bgCard
        border.color: hairline
        border.width: 1

        RowLayout {
            anchors.left: parent.left
            id: cameras
            anchors.leftMargin: 10
            y: (48 - height) / 2
            spacing: 5

            Label {
                text: "Lab Electrónica"
                font.pixelSize: 13
                font.weight: Font.DemiBold
                color: fgMain
            }

            Rectangle { implicitWidth: 1; implicitHeight: 20; color: hairline }

            Repeater {
                model: ["Mesa", "Hantek", "GDS-1202B", "GDM-8341", "GPE-2323", "Protoboard"]
                delegate: HigButton {
                    objectName: "camera:" + modelData
                    text: modelData
                    active: activeView === modelData
                    onClicked: setCameraView(modelData, false)
                }
            }

        }
        RowLayout {
            id: selectors
            x: compact ? 10 : sections.x - width - 12
            y: (compact ? 38 : 0) + (48 - height) / 2
            spacing: 5

            LabCombo {
                id: presetBox
                objectName: "presetBox"
                Accessible.name: "Montaje o práctica activa"
                Layout.preferredWidth: win.width < 800 ? 158 : 204
                model: [
                    "0 · Divisor 10V / 1M / 1M",
                    "1 · RC tau = 1s (0.2 Hz)",
                    "2 · Puente Wheatstone",
                    "3 · Rectificador 1N4148",
                    "4 · Límite corriente CC",
                    "5 · R1 y R2 de 50 Ω",
                    "6 · Corriente en serie",
                    "7 · Error de conexión",
                    "8 · LED y polaridad",
                    "9 · LED RGB",
                    "10 · Lab 8 / RC",
                    "11 · Sensor NTC",
                    "12 · Mesa vacía (libre)",
                    "13 · RC Paso 5V (1k / 100µF)",
                    "14 · Lab 8 Completo + Math"
                ]
                currentIndex: bridge.tecLabId.length > 0 ? -1 : bridge.presetId
                displayText: {
                    if (bridge.tecLabId) {
                        for (const item of bridge.tecLabsModel)
                            if (item.id === bridge.tecLabId) return item.title
                        const guide = labsPanel.activeLabInfo
                        return guide && guide.title ? win.cleanUiText(guide.title) : bridge.tecLabId
                    }
                    return currentIndex >= 0 && currentIndex < count ? currentText : "Circuito personalizado"
                }
                onActivated: bridge.setPreset(currentIndex)
            }

            LabCombo {
                Layout.preferredWidth: 136
                enabled: !(labsPanel.examMode && !labsPanel.examRevealed)
                Accessible.name: "Modo de funcionamiento del banco"
                model: ["Real", "Aprendizaje", "Diagnóstico"]
                currentIndex: bridge.opMode
                onActivated: bridge.setOpMode(currentIndex)
            }

            HigButton { text: "↶"; enabled: bridge.canUndo; onClicked: bridge.undo(); Accessible.name: "Deshacer"; ToolTip.visible: hovered; ToolTip.text: "Deshacer (Ctrl+Z)" }
            HigButton { text: "↷"; enabled: bridge.canRedo; onClicked: bridge.redo(); Accessible.name: "Rehacer"; ToolTip.visible: hovered; ToolTip.text: "Rehacer (Ctrl+Y)" }
            HigButton { text: "Guardar"; onClicked: saveDlg.open() }
            HigButton { text: "Cargar"; onClicked: loadDlg.open() }
            HigButton { text: darkTheme ? "Claro" : "Oscuro"; onClicked: { darkTheme = !darkTheme; prefs.darkTheme = darkTheme } }
        }
        RowLayout {
            id: sections
            x: narrow ? 10 : parent.width - width - 10
            y: (narrow ? 76 : 0) + (48 - height) / 2
            spacing: 5
            HigButton { objectName: "btnLabsPanel"; text: "Prácticas"; active: labsPanelOpen; onClicked: win.toggleLeftPanel("labs") }
            HigButton { objectName: "btnSchematicPanel"; text: "2D/KiCad"; active: schematicPanelOpen; onClicked: win.toggleLeftPanel("schematic") }
            HigButton { id: topPartCatalogButton; objectName: "btnOpenComponentCatalog"; text: "Piezas"; Accessible.description: "Buscar y colocar componentes en el esquema o la protoboard"; onClicked: partCatalog.present(topPartCatalogButton) }
            HigButton { objectName: "btnAnalysisPanel"; text: "Análisis"; active: analysisPanelOpen; onClicked: win.toggleLeftPanel("analysis") }
            HigButton { objectName: "btnArduinoPanel"; text: "Digital / MCU"; active: arduinoPanelOpen; onClicked: win.toggleLeftPanel("arduino") }
            HigButton { text: "IA & MCP"; active: aiPanelOpen; enabled: !(labsPanel.examMode && !labsPanel.examRevealed); onClicked: win.toggleLeftPanel("ai") }
            HigButton { objectName: "toggleControls"; text: "Controles"; active: showInspector; onClicked: win.toggleControls() }
        }
    }

    Grip {
        visible: win.leftOpen
        z: 6
        x: win.leftInset - 9
    }
    Grip {
        visible: win.showInspector
        z: 6
        rightEdge: true
        x: win.width - win.rightInset + 1
    }

    // Panel izquierdo · Conversación y configuración separadas
    Rectangle {
        id: aiPanel
        z: 5
        visible: aiPanelOpen
        anchors.top: topBar.bottom
        anchors.bottom: statusPill.top
        anchors.left: parent.left
        anchors.margins: 10
        width: win.fitPanel(360)
        radius: 13
        color: bgCard
        border.color: hairline
        border.width: 1
        property int aiRev: 0
        property bool settingsOpen: false

        function currentProviderObj() {
            var list = liveMcp ? liveMcp.aiProviders : []
            for (var i = 0; i < list.length; ++i) {
                if (list[i].id === selectedAiProvider) return list[i]
            }
            return list.length > 0 ? list[0] : ({id: "google", display_name: "Google Gemini", base_url: "", model: "", strategy: "failover", key_count: 0})
        }

        function syncProviderFields() {
            var list = liveMcp ? liveMcp.aiProviders : []
            var idx = 0
            for (var i = 0; i < list.length; ++i) {
                if (list[i].id === selectedAiProvider) { idx = i; break }
            }
            if (aiProvCombo.currentIndex !== idx) aiProvCombo.currentIndex = idx
            var p = currentProviderObj()
            aiBaseUrlField.text = p.base_url || ""
            aiModelField.text = p.model || ""
        }

        Connections {
            target: liveMcp
            function onAiChanged() {
                if (liveMcp && liveMcp.activeAiProvider && selectedAiProvider !== liveMcp.activeAiProvider) {
                    selectedAiProvider = liveMcp.activeAiProvider
                }
                aiPanel.aiRev += 1
                aiPanel.syncProviderFields()
            }
        }

        ScrollView {
            anchors.fill: parent
            anchors.margins: 10
            clip: true

            ColumnLayout {
                width: aiPanel.width - 28
                spacing: 8

                RowLayout {
                    Layout.fillWidth: true
                    Label {
                        text: "Asistente del laboratorio"
                        font.pixelSize: 14; font.weight: Font.DemiBold
                        Layout.fillWidth: true; color: fgMain
                    }
                    HigButton {
                        objectName: "btnDetachAi"
                        text: "Desacoplar"
                        onClicked: { win.detachedAi = true; win.aiPanelOpen = false }
                    }
                    HigButton {
                        text: aiPanel.settingsOpen ? "Conversación" : "Configuración"
                        active: aiPanel.settingsOpen
                        onClicked: aiPanel.settingsOpen = !aiPanel.settingsOpen
                    }
                }
                Rectangle {
                    visible: aiPanel.settingsOpen
                    Layout.fillWidth: true
                    implicitHeight: mcpCol.implicitHeight + 16
                    radius: 10; color: bgSub; border.color: hairline; border.width: 1
                    ColumnLayout {
                        id: mcpCol
                        anchors.fill: parent; anchors.margins: 8; spacing: 5
                        RowLayout {
                            Layout.fillWidth: true
                            Rectangle { implicitWidth: 9; implicitHeight: 9; radius: 5; color: (liveMcp && liveMcp.mcpListening) ? "#30D158" : "#FF9F0A" }
                            Label {
                                text: (liveMcp && liveMcp.mcpListening)
                                    ? ("MCP Vivo · " + liveMcp.mcpToolCount + " herramientas")
                                    : "MCP Local (inactivo)"
                                font.pixelSize: 12; font.weight: Font.DemiBold; color: fgMain
                                Layout.fillWidth: true
                            }
                            HigButton { text: "Copiar JSON"; onClicked: if (liveMcp) liveMcp.copyMcpSnippetToClipboard() }
                        }
                        Label {
                            text: (liveMcp && liveMcp.mcpListening)
                                ? (liveMcp.mcpUrl + " · llamadas: " + liveMcp.mcpCallCount + (liveMcp.mcpLastCall.length > 0 ? (" · " + liveMcp.mcpLastCall) : ""))
                                : "Arranque normal abre 127.0.0.1:18421/mcp"
                            font.family: "Consolas"; font.pixelSize: 11; color: fgMuted; wrapMode: Text.Wrap
                            Layout.fillWidth: true
                        }
                    }
                }

                Rectangle {
                    Layout.fillWidth: true
                    visible: aiPanel.settingsOpen
                    implicitHeight: provCol.implicitHeight + 16
                    radius: 10; color: bgSub; border.color: hairline; border.width: 1
                    ColumnLayout {
                        id: provCol
                        anchors.fill: parent; anchors.margins: 8; spacing: 6
                        RowLayout {
                            Layout.fillWidth: true
                            Label { text: "Proveedores y claves"; font.pixelSize: 12; font.weight: Font.DemiBold; color: fgMain; Layout.fillWidth: true }
                            Label { text: liveMcp ? liveMcp.vaultBackend : ""; font.pixelSize: 10; color: "#30D158" }
                        }
                        LabCombo {
                            id: aiProvCombo
                            Layout.fillWidth: true
                            model: liveMcp ? liveMcp.aiProviders : []
                            textRole: "display_name"
                            onActivated: {
                                if (currentIndex >= 0 && currentIndex < model.length) {
                                    selectedAiProvider = model[currentIndex].id
                                    aiBaseUrlField.text = model[currentIndex].base_url || ""
                                    aiModelField.text = model[currentIndex].model || ""
                                }
                            }
                            Component.onCompleted: aiPanel.syncProviderFields()
                        }
                        RowLayout {
                            Layout.fillWidth: true; spacing: 4
                            Label { text: "URL:"; font.pixelSize: 11; color: fgMuted; Layout.preferredWidth: 36 }
                            TextField { id: aiBaseUrlField; Layout.fillWidth: true; font.pixelSize: 11; placeholderText: "https://..." }
                        }
                        RowLayout {
                            Layout.fillWidth: true; spacing: 4
                            Label { text: "Mod:"; font.pixelSize: 11; color: fgMuted; Layout.preferredWidth: 36 }
                            TextField { id: aiModelField; Layout.fillWidth: true; font.pixelSize: 11; placeholderText: "modelo" }
                        }
                        Flow {
                            Layout.fillWidth: true; spacing: 5
                            HigButton {
                                text: "Failover"
                                active: aiPanel.currentProviderObj().strategy === "failover"
                                onClicked: if (liveMcp) liveMcp.configureAiProvider(selectedAiProvider, aiBaseUrlField.text, aiModelField.text, "failover", true)
                            }
                            HigButton {
                                text: "Round-Robin"
                                active: aiPanel.currentProviderObj().strategy === "round_robin"
                                onClicked: if (liveMcp) liveMcp.configureAiProvider(selectedAiProvider, aiBaseUrlField.text, aiModelField.text, "round_robin", true)
                            }
                            HigButton {
                                text: "Activar"
                                active: liveMcp && liveMcp.activeAiProvider === selectedAiProvider
                                onClicked: if (liveMcp) liveMcp.configureAiProvider(selectedAiProvider, aiBaseUrlField.text, aiModelField.text, aiPanel.currentProviderObj().strategy || "failover", true)
                            }
                            HigButton {
                                text: "Reset"
                                onClicked: if (liveMcp) liveMcp.resetAiKeyCooldowns(selectedAiProvider)
                            }
                        }
                        RowLayout {
                            Layout.fillWidth: true; spacing: 4
                            TextField { id: aiKeyLabelField; Layout.preferredWidth: 92; font.pixelSize: 11; placeholderText: "etiqueta" }
                            TextField { id: aiKeySecretField; Layout.fillWidth: true; font.pixelSize: 11; echoMode: TextInput.Password; placeholderText: "API key (DPAPI)" }
                            HigButton {
                                text: "+ Key"
                                onClicked: {
                                    if (liveMcp && aiKeySecretField.text.length > 0) {
                                        liveMcp.addAiApiKey(selectedAiProvider, aiKeyLabelField.text, aiKeySecretField.text)
                                        aiKeySecretField.text = ""
                                        aiKeyLabelField.text = ""
                                    }
                                }
                            }
                        }
                        Repeater {
                            model: (liveMcp && aiPanel.aiRev >= 0) ? liveMcp.keyRingForProvider(selectedAiProvider) : []
                            delegate: RowLayout {
                                Layout.fillWidth: true; spacing: 4
                                Rectangle { implicitWidth: 7; implicitHeight: 7; radius: 4; color: modelData.cooling_down ? "#FF9F0A" : "#30D158" }
                                Label {
                                    text: modelData.label + " (" + modelData.masked_preview + ") · " + modelData.requests + "r/" + modelData.failures + "f"
                                          + (modelData.cooling_down ? (" [" + modelData.cooldown_remaining_s + "s]") : "")
                                    font.family: "Consolas"; font.pixelSize: 10; color: fgMain
                                    Layout.fillWidth: true; elide: Text.ElideRight
                                }
                                HigButton { text: "×"; onClicked: if (liveMcp) liveMcp.removeAiApiKey(selectedAiProvider, modelData.label) }
                            }
                        }
                    }
                }

                Rectangle {
                    Layout.fillWidth: true
                    visible: !aiPanel.settingsOpen
                    implicitHeight: chatCol.implicitHeight + 16
                    radius: 10; color: bgSub; border.color: hairline; border.width: 1
                    ColumnLayout {
                        id: chatCol
                        anchors.fill: parent; anchors.margins: 8; spacing: 6
                        RowLayout {
                            Layout.fillWidth: true
                            Label { text: "Conversación"; font.pixelSize: 12; font.weight: Font.DemiBold; color: fgMain; Layout.fillWidth: true }
                            HigButton { text: "Limpiar"; onClicked: if (liveMcp) liveMcp.clearAiTranscript() }
                        }
                        Label {
                            visible: !liveMcp || liveMcp.aiTranscript.length === 0
                            Layout.fillWidth: true; wrapMode: Text.Wrap; color: fgMuted
                            text: !liveMcp ? "Conexión local inactiva." : "Consulte el montaje o pida una acción. El historial de esta sesión aparecerá aquí."
                        }
                        Repeater {
                            model: liveMcp ? liveMcp.aiTranscript : []
                            delegate: Rectangle {
                                Layout.fillWidth: true
                                implicitHeight: msgCol.implicitHeight + 10
                                radius: 7
                                color: modelData.role === "user" ? Qt.rgba(0.04, 0.52, 1.0, 0.16)
                                     : (modelData.role === "error" ? Qt.rgba(1.0, 0.27, 0.23, 0.18) : bgCard)
                                ColumnLayout {
                                    id: msgCol
                                    anchors.fill: parent; anchors.margins: 5; spacing: 3
                                    Label {
                                        Layout.fillWidth: true
                                        textFormat: Text.PlainText
                                        text: (modelData.role === "user" ? "Usted" : modelData.role === "assistant" ? "Asistente" : modelData.role)
                                            + (modelData.tool_calls_count ? (" · operaciones: " + modelData.tool_calls_count) : "") + "\n" + modelData.text
                                        font.pixelSize: 12; color: fgMain; wrapMode: Text.Wrap
                                    }
                                    Label {
                                        visible: !!(modelData.tool_summary && String(modelData.tool_summary).length > 0)
                                        Layout.fillWidth: true
                                        textFormat: Text.PlainText
                                        text: "Acciones: " + String(modelData.tool_summary || "")
                                        font.family: "Consolas"; font.pixelSize: 10; color: accentText; wrapMode: Text.Wrap
                                    }
                                }
                            }
                        }
                        Rectangle {
                            id: aiDiffCard
                            objectName: "aiVisualDiffCard"
                            visible: !!liveMcp && liveMcp.lastAiDiff && (liveMcp.lastAiDiff.totalChanges || 0) > 0
                            Layout.fillWidth: true
                            implicitHeight: aiDiffCol.implicitHeight + 10
                            radius: 8; color: bgSub; border.color: accentText; border.width: 1
                            ColumnLayout {
                                id: aiDiffCol; anchors.fill: parent; anchors.margins: 6; spacing: 4
                                Label {
                                    Layout.fillWidth: true; wrapMode: Text.Wrap
                                    font.family: "Consolas"; font.pixelSize: 10; font.weight: Font.DemiBold; color: accentText
                                    text: "Último cambio IA (" + (liveMcp.lastAiDiff.totalChanges || 0) + "): " + (liveMcp.lastAiDiff.summary || "")
                                }
                                RowLayout {
                                    Layout.fillWidth: true; spacing: 5
                                    HigButton {
                                        objectName: "btnRevertAiChange"
                                        text: "Revertir cambio IA"
                                        enabled: !!liveMcp && liveMcp.hasAiUndoSnapshot
                                        onClicked: if (liveMcp) liveMcp.revertLastAiChange()
                                    }
                                    HigButton {
                                        text: "Quitar resalte"
                                        visible: !!liveMcp && (liveMcp.aiHighlightedIds || []).length > 0
                                        onClicked: if (liveMcp) liveMcp.clearAiHighlight()
                                    }
                                }
                            }
                        }
                        RowLayout {
                            Layout.fillWidth: true; spacing: 4
                            TextField {
                                id: aiPromptField
                                Layout.fillWidth: true; font.pixelSize: 11
                                enabled: !(labsPanel.examMode && !labsPanel.examRevealed)
                                placeholderText: (labsPanel.examMode && !labsPanel.examRevealed)
                                    ? "Asistente bloqueado durante el modo examen"
                                    : "Ej: Arma un RC 1k/100uF y mide en ngspice..."
                                onAccepted: {
                                    if (liveMcp && !liveMcp.aiRunning && !(labsPanel.examMode && !labsPanel.examRevealed) && text.trim().length > 0) {
                                        var p = text.trim(); text = ""
                                        liveMcp.runInternalAiPrompt(p, selectedAiProvider)
                                    }
                                }
                            }
                            HigButton {
                                text: "Enviar"; active: true
                                enabled: !!liveMcp && !(labsPanel.examMode && !labsPanel.examRevealed) && aiPromptField.text.trim().length > 0
                                visible: !(liveMcp && liveMcp.aiRunning)
                                onClicked: {
                                    if (liveMcp && !(labsPanel.examMode && !labsPanel.examRevealed) && aiPromptField.text.trim().length > 0) {
                                        var p = aiPromptField.text.trim(); aiPromptField.text = ""
                                        liveMcp.runInternalAiPrompt(p, selectedAiProvider)
                                    }
                                }
                            }
                            HigButton {
                                text: "Cancelar"; active: true
                                visible: !!(liveMcp && liveMcp.aiRunning)
                                onClicked: if (liveMcp) liveMcp.cancelAiPrompt()
                            }
                        }
                    }
                }
            }
        }
    }

    // Panel izquierdo: Cursos TEC (9 Áreas Curriculares · Prácticas · Archivos TEC RO · 08 Software)
    Rectangle {
        id: labsPanel
        z: 5
        visible: labsPanelOpen
        anchors.top: topBar.bottom
        anchors.bottom: statusPill.top
        anchors.left: parent.left
        anchors.margins: 10
        width: win.fitPanel(labsPanel.guideExpanded ? 540 : 416)
        property bool guideExpanded: false
        radius: 13
        color: bgCard
        border.color: hairline
        border.width: 1
        property string lmMode: "bar"
        property string lmScale: "project_10v"
        property real lmVin: 5.0
        property bool examMode: false
        property bool examRevealed: false
        property int examElapsedSec: 0
        property var checkedSteps: ({})
        property bool p1UseBattery: false
        property real p1BattV: 5.0
        // A guide survives closing this panel, changing filters, and Undo.
        // Keep presentation data only, not the local resource paths.
        property var knownGuides: ({})
        property int practiceFocusIndex: 0
        property string practiceError: ""
        readonly property string guideId: bridge.tecLabId
        onGuideIdChanged: {
            examMode = false
            examRevealed = false
            examElapsedSec = 0
            practiceError = ""
        }
        readonly property var evaluation: bridge.tecLabEvaluation || ({})
        readonly property bool hasCriteria: (evaluation.totalCount || 0) > 0
        readonly property bool examLocked: examMode && !examRevealed
        function guideFrom(item) {
            return {id: item.id, title: win.cleanUiText(item.title), objectives: item.objectives,
                    benchKind: item.benchKind, procedureSteps: item.steps || item.procedureSteps || []}
        }
        function rememberGuide(item) {
            if (knownGuides[item.id]) return
            const next = Object.assign({}, knownGuides)
            next[item.id] = guideFrom(item)
            knownGuides = next
        }
        readonly property var activeLabInfo: {
            const id = guideId
            if (!id) return null
            if (knownGuides[id]) return knownGuides[id]
            const list = bridge.tecLabsModel || []
            for (let i = 0; i < list.length; ++i)
                if (list[i].id === id) return list[i]
            const expanded = (win.labsPanelOpen && bridge.tecCurriculumPracticesModel) || []
            for (let i = 0; i < expanded.length; ++i)
                if (expanded[i].id === id) return guideFrom(expanded[i])
            return null
        }
        function ensurePracticeVisible(item) {
            if (!item || !item.visible || !win.labsPanelOpen || win.labsSubTab !== 0) return
            const viewport = practiceScroll.contentItem
            const top = item.mapToItem(viewport, 0, 0).y
            const bottom = top + item.height
            // A guide begins at the Back button. Aligning only the button's
            // lower edge would leave the entire exercise below the viewport.
            const delta = (item === backToPractices || top < 8) ? top - 8 : Math.max(0, bottom - viewport.height + 8)
            viewport.contentY = Math.max(0, Math.min(viewport.contentHeight - viewport.height, viewport.contentY + delta))
        }
        function focusPracticeAt(index) {
            if (practiceEntries.count === 0) return
            const i = Math.max(0, Math.min(practiceEntries.count - 1, index))
            const target = practiceEntries.itemAt(i)
            if (target && target.visible) {
                practiceFocusIndex = i
                target.forceActiveFocus(Qt.TabFocusReason)
                ensurePracticeVisible(target)
            }
        }
        function focusGuide() {
            Qt.callLater(function() {
                if (!win.labsPanelOpen || !guideId || win.labsSubTab !== 0) return
                backToPractices.forceActiveFocus(Qt.TabFocusReason)
                ensurePracticeVisible(backToPractices)
            })
        }
        function showPracticeError(message) {
            practiceError = message
            Qt.callLater(function() { ensurePracticeVisible(practiceErrorLabel) })
        }
        Connections {
            target: bridge
            function onCurriculumChanged() {
                labsPanel.practiceFocusIndex = 0
                labsPanel.practiceError = ""
            }
        }
        Timer {
            interval: 1000; repeat: true
            running: labsPanel.examMode && !labsPanel.examRevealed
            onTriggered: labsPanel.examElapsedSec += 1
        }

        ScrollView {
            id: practiceScroll
            objectName: "curriculumPracticeScroll"
            anchors.fill: parent
            anchors.margins: 12
            clip: true

            ColumnLayout {
                width: labsPanel.width - 32
                spacing: 9

                RowLayout {
                    Layout.fillWidth: true
                    Label {
                        text: "Prácticas y Cursos · Ingeniería Electrónica"
                        font.pixelSize: 14; font.weight: Font.DemiBold; color: fgMain
                        Layout.fillWidth: true
                    }
                    HigButton { text: "Importar…"; onClicked: importTecDlg.open() }
                }

                Rectangle {
                    Layout.fillWidth: true; height: 34; radius: 8
                    color: bgSub; border.color: hairline; border.width: 1
                    RowLayout {
                        anchors.fill: parent; anchors.margins: 3; spacing: 3
                        HigButton { Layout.fillWidth: true; text: "Prácticas"; active: win.labsSubTab === 0; onClicked: win.labsSubTab = 0 }
                        HigButton { Layout.fillWidth: true; text: "Archivos"; active: win.labsSubTab === 1; onClicked: { win.labsSubTab = 1; bridge.ensureCurriculumIndexLoaded() } }
                        HigButton { Layout.fillWidth: true; text: "Software"; active: win.labsSubTab === 2; onClicked: { win.labsSubTab = 2; bridge.ensureCurriculumIndexLoaded() } }
                        HigButton { objectName: "catalogTab"; Layout.fillWidth: true; text: "Catálogo v4"; active: win.labsSubTab === 3; onClicked: win.labsSubTab = 3 }
                    }
                }

                RowLayout {
                    visible: win.labsSubTab === 0 || win.labsSubTab === 1
                    Layout.fillWidth: true; spacing: 6
                    Label { text: "Área:"; font.pixelSize: 11; color: fgMuted }
                    LabCombo {
                        id: areaCombo
                        objectName: "curriculumAreaSelector"
                        Accessible.name: "Área curricular"
                        Layout.fillWidth: true
                        model: [
                            {code: "01", label: "01 · Circuitos y Fundamentos (EL-2110)"},
                            {code: "02", label: "02 · Electrónica Analógica y Potencia"},
                            {code: "03", label: "03 · Diseño Lógico y Digital"},
                            {code: "04", label: "04 · Señales, Comunicaciones y EM"},
                            {code: "05", label: "05 · Control Automático"},
                            {code: "06", label: "06 · Electivas"},
                            {code: "07", label: "07 · Cursos de Servicio (estado)"},
                            {code: "08", label: "08 · Software y Compatibilidad"},
                            {code: "09", label: "09 · Aportes de la Comunidad"},
                            {code: "ALL", label: "Todas las áreas (01–09)"}
                        ]
                        textRole: "label"
                        currentIndex: {
                            const area = bridge.activeAreaCode || "ALL"
                            for (let i = 0; i < model.length; ++i)
                                if (model[i].code === area) return i
                            return -1
                        }
                        onActivated: function(index) {
                            if (index >= 0 && index < model.length) bridge.selectTecArea(model[index].code)
                        }
                    }
                }

                RowLayout {
                    visible: win.labsSubTab === 0 || win.labsSubTab === 1
                    Layout.fillWidth: true; spacing: 6
                    Label { text: "Curso:"; font.pixelSize: 11; color: fgMuted }
                    LabCombo {
                        objectName: "curriculumCourseSelector"
                        Accessible.name: win.labsSubTab === 1 ? "Curso de los archivos" : "Curso de las prácticas"
                        Layout.fillWidth: true
                        textRole: "label"
                        model: {
                            const list = [{code: "ALL", label: "Todos los cursos"}]
                            if (!win.labsPanelOpen || (win.labsSubTab !== 0 && win.labsSubTab !== 1)) return list
                            if (win.labsSubTab === 1) {
                                const courses = bridge.tecResourceCourses || []
                                for (let i = 0; i < courses.length; ++i) list.push(courses[i])
                                return list
                            }
                            const seen = ({})
                            const areaCode = bridge.activeAreaCode
                            const areas = bridge.tecAreasModel || []
                            for (let i = 0; i < areas.length; ++i) {
                                if (areaCode && areaCode !== "ALL" && areas[i].code !== areaCode) continue
                                const courses = areas[i].practiceCourses || []
                                for (let j = 0; j < courses.length; ++j) {
                                    const course = courses[j]
                                    if (seen[course.code]) continue
                                    seen[course.code] = true
                                    list.push(course)
                                }
                            }
                            return list
                        }
                        currentIndex: {
                            const active = win.labsSubTab === 1 ? bridge.activeResourceCourse : bridge.activeCourseCode
                            for (let i = 0; i < model.length; ++i)
                                if (model[i].code === active) return i
                            return 0
                        }
                        onActivated: function(index) {
                            if (index < 0 || index >= model.length) return
                            if (win.labsSubTab === 1) bridge.selectTecResourceCourse(model[index].code)
                            else bridge.selectTecCourse(model[index].code)
                        }
                    }
                }

                Rectangle { Layout.fillWidth: true; height: 1; color: hairline }

                // SEGMENTO 0: PRÁCTICAS FILTRADAS + RÚBRICA EN VIVO + LM3914
                ColumnLayout {
                    visible: win.labsSubTab === 0
                    Layout.fillWidth: true; spacing: 6

                    // Keep the active control above the scrollable list of guides.
                    RowLayout {
                        id: potControlRow
                        objectName: "potControlRow"
                        property QtObject controlSource: bridge
                        readonly property var activePot: {
                            if (!win.labsPanelOpen || win.labsSubTab !== 0 || !controlSource || !controlSource.tecLabId)
                                return null
                            const list = controlSource.compsList || []
                            for (let i = 0; i < list.length; ++i)
                                if (list[i].kind === "POT") return list[i]
                            return null
                        }
                        readonly property real reading: potControlRow.activePot ? Number(potControlRow.activePot.potPos ?? 0.5) : 0.5
                        visible: potControlRow.activePot !== null
                        Layout.fillWidth: true; spacing: 6
                        Label {
                            text: potControlRow.activePot ? ("Pot " + potControlRow.activePot.id + ":") : ""
                            font.pixelSize: 12; color: fgMuted
                        }
                        Slider {
                            objectName: "potPosSlider"
                            Layout.fillWidth: true; from: 0.0; to: 1.0; stepSize: 0.01
                            value: potControlRow.reading
                            Accessible.name: qsTr("Posición del potenciómetro")
                            onMoved: if (potControlRow.activePot)
                                potControlRow.controlSource.setPotPosition(potControlRow.activePot.id, value)
                        }
                        Label {
                            objectName: "potPosReading"
                            text: Math.round(potControlRow.reading * 100) + "%"
                            Layout.minimumWidth: 42
                            horizontalAlignment: Text.AlignRight
                            font.family: "Consolas"; font.pixelSize: 12; color: fgMain
                        }
                    }

                    Label {
                        id: practiceErrorLabel
                        objectName: "practiceRouteError"
                        visible: text.length > 0
                        text: labsPanel.practiceError
                        Layout.fillWidth: true; wrapMode: Text.Wrap
                        color: alertText
                    }
                    RowLayout {
                        visible: bridge.tecLabId.length > 0
                        Layout.fillWidth: true
                        Label {
                            Layout.fillWidth: true; elide: Text.ElideRight
                            text: "Activa: " + (labsPanel.activeLabInfo ? labsPanel.activeLabInfo.title : bridge.tecLabId)
                            color: fgMain
                        }
                        HigButton { text: "Ver guía"; onClicked: labsPanel.focusGuide() }
                    }
                    Label {
                        visible: practiceEntries.count === 0
                        text: "Sin prácticas para esta selección. Cambie de curso o área."
                        Layout.fillWidth: true; wrapMode: Text.Wrap; color: fgMuted
                    }
                    Repeater {
                        id: practiceEntries
                        model: win.labsPanelOpen && win.labsSubTab === 0 ? bridge.tecCurriculumPracticesModel : []
                        delegate: Rectangle {
                            id: practiceEntry
                            required property var modelData
                            required property int index
                            Layout.fillWidth: true
                            implicitHeight: rowLab.implicitHeight + 16
                            radius: 7
                            readonly property bool isCurrent: bridge.tecLabId === modelData.id
                            readonly property var destination: win.practiceDestination(modelData)
                            readonly property string bankName: destination ? destination.label : "Banco no disponible"
                            activeFocusOnTab: index === Math.min(labsPanel.practiceFocusIndex, practiceEntries.count - 1)
                            onActiveFocusChanged: if (activeFocus) {
                                labsPanel.practiceFocusIndex = index
                                labsPanel.ensurePracticeVisible(practiceEntry)
                            }
                            Accessible.role: Accessible.Button
                            Accessible.name: win.cleanUiText(modelData.title)
                            Accessible.description: (isCurrent ? "Activa. " : "") + bankName + ". Flechas para recorrer, Intro o espacio para abrir."
                            objectName: "practiceEntry_" + modelData.id
                            function activate() { win.activateCurriculumPractice(modelData) }
                            Accessible.onPressAction: activate()
                            Keys.onPressed: event => {
                                switch (event.key) {
                                case Qt.Key_Return:
                                case Qt.Key_Enter:
                                case Qt.Key_Space:
                                    event.accepted = true
                                    if (!event.isAutoRepeat) activate()
                                    break
                                case Qt.Key_Up: labsPanel.focusPracticeAt(index - 1); event.accepted = true; break
                                case Qt.Key_Down: labsPanel.focusPracticeAt(index + 1); event.accepted = true; break
                                case Qt.Key_Home: labsPanel.focusPracticeAt(0); event.accepted = true; break
                                case Qt.Key_End: labsPanel.focusPracticeAt(practiceEntries.count - 1); event.accepted = true; break
                                }
                            }
                            color: isCurrent ? Qt.rgba(0.04, 0.45, 0.78, 0.16) : (labMa.containsMouse ? bgSub : "transparent")
                            border.color: activeFocus ? fgMain : (isCurrent ? accentText : hairline)
                            border.width: activeFocus ? 3 : (isCurrent ? 2 : 1)
                            RowLayout {
                                id: rowLab
                                anchors.fill: parent; anchors.margins: 8; spacing: 6
                                Label {
                                    text: practiceEntry.modelData.courseCode || ("A" + practiceEntry.modelData.areaCode)
                                    font.family: "Consolas"; font.pixelSize: 11; font.bold: true
                                    color: practiceEntry.isCurrent ? accentText : fgMuted
                                    Layout.preferredWidth: 65; elide: Text.ElideRight
                                }
                                ColumnLayout {
                                    Layout.fillWidth: true; spacing: 2
                                    Label {
                                        text: win.cleanUiText(practiceEntry.modelData.title)
                                        font.pixelSize: 13; font.weight: practiceEntry.isCurrent ? Font.DemiBold : Font.Medium
                                        color: fgMain; wrapMode: Text.Wrap; Layout.fillWidth: true
                                    }
                                    Label {
                                        text: (practiceEntry.isCurrent ? "Activa · " : "") + practiceEntry.bankName
                                        font.pixelSize: 12; color: fgMuted; elide: Text.ElideRight; Layout.fillWidth: true
                                    }
                                }
                            }
                            MouseArea {
                                id: labMa
                                anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor
                                onClicked: {
                                    practiceEntry.forceActiveFocus(Qt.MouseFocusReason)
                                    practiceEntry.activate()
                                }
                            }
                        }
                    }

                    ColumnLayout {
                        visible: bridge.tecLabId.length > 0
                        Layout.fillWidth: true; spacing: 5
                        Rectangle { Layout.fillWidth: true; height: 1; color: hairline }
                        HigButton {
                            id: backToPractices
                            objectName: "backToPracticeList"
                            text: "Volver a la lista"
                            onClicked: {
                                if (practiceEntries.count) labsPanel.focusPracticeAt(labsPanel.practiceFocusIndex)
                                else {
                                    areaCombo.forceActiveFocus(Qt.TabFocusReason)
                                    labsPanel.ensurePracticeVisible(areaCombo)
                                }
                            }
                        }
                        Label {
                            objectName: "activePracticeTitle"
                            Layout.fillWidth: true; wrapMode: Text.Wrap
                            text: labsPanel.activeLabInfo ? labsPanel.activeLabInfo.title : bridge.tecLabId
                            color: fgMain; font.pixelSize: 14; font.weight: Font.DemiBold
                        }
                        Label {
                            Layout.fillWidth: true; wrapMode: Text.Wrap; color: fgMuted
                            visible: text.length > 0
                            text: labsPanel.examLocked ? "Autoevaluación local. No se guarda ni se envía un intento."
                                : (!labsPanel.hasCriteria || labsPanel.evaluation.requiresEvaluation)
                                    ? labsPanel.evaluation.summary || "Sin evaluación automática." : ""
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            Label {
                                text: labsPanel.hasCriteria ? "Criterios" : "Guía"
                                font.pixelSize: 12; font.weight: Font.DemiBold; color: fgMain; Layout.fillWidth: true
                            }
                            HigButton {
                                objectName: "btnExamMode"
                                visible: labsPanel.hasCriteria
                                text: labsPanel.examMode
                                    ? ("Salir " + Math.floor(labsPanel.examElapsedSec / 60) + ":" + String(labsPanel.examElapsedSec % 60).padStart(2, "0"))
                                    : "Autoevaluación"
                                active: labsPanel.examMode
                                onClicked: {
                                    labsPanel.examMode = !labsPanel.examMode
                                    labsPanel.examRevealed = false
                                    labsPanel.examElapsedSec = 0
                                    if (labsPanel.examMode) {
                                        bridge.setOpMode(0)
                                        win.aiPanelOpen = false
                                    }
                                }
                            }
                            HigButton {
                                objectName: "btnEvaluateCurriculum"
                                text: "Evaluar"
                                visible: (!labsPanel.examMode || labsPanel.examRevealed)
                                         && !!bridge.tecLabEvaluation.requiresEvaluation
                                onClicked: bridge.evaluateCurrentTecLab()
                            }
                            Rectangle {
                                visible: (!labsPanel.examMode || labsPanel.examRevealed)
                                         && !bridge.tecLabEvaluation.requiresEvaluation
                                         && (bridge.tecLabEvaluation.totalCount || 0) > 0
                                radius: 5; implicitWidth: badgeLbl.implicitWidth + 10; implicitHeight: 20
                                color: bridge.tecLabEvaluation.passed ? "#1F7A4C" : "#B06008"
                                Label {
                                    id: badgeLbl; anchors.centerIn: parent
                                    text: bridge.tecLabEvaluation.passed
                                        ? ("CUMPLE " + bridge.tecLabEvaluation.passedCount + "/" + bridge.tecLabEvaluation.totalCount)
                                        : ("REV " + (bridge.tecLabEvaluation.passedCount || 0) + "/" + (bridge.tecLabEvaluation.totalCount || 0))
                                    font.family: "Consolas"; font.pixelSize: 10; font.bold: true; color: "#FFFFFF"
                                }
                            }
                        }
                        Repeater {
                            model: bridge.tecLabEvaluation.checks || []
                            delegate: RowLayout {
                                Layout.fillWidth: true; spacing: 5
                                Rectangle {
                                    implicitWidth: 6; implicitHeight: 6; radius: 3
                                    color: (labsPanel.examMode && !labsPanel.examRevealed) ? fgMuted : (modelData.passed ? goodText : alertText)
                                }
                                Label {
                                    text: (labsPanel.examMode && !labsPanel.examRevealed)
                                        ? (String(modelData.label || modelData.metricId || "Criterio") + " — [oculto en autoevaluación]")
                                        : modelData.displayText
                                    font.family: "Consolas"; font.pixelSize: 10; color: fgMain
                                    wrapMode: Text.Wrap; Layout.fillWidth: true
                                }
                            }
                        }
                        ColumnLayout {
                            visible: labsPanel.activeLabInfo !== null
                            Layout.fillWidth: true; spacing: 3
                            Label {
                                visible: !!(labsPanel.activeLabInfo && labsPanel.activeLabInfo.objectives)
                                Layout.fillWidth: true; wrapMode: Text.Wrap
                                font.pixelSize: 11; color: fgMuted
                                text: "Objetivo: " + win.cleanUiText(labsPanel.activeLabInfo ? labsPanel.activeLabInfo.objectives : "")
                            }
                            Repeater {
                                model: (labsPanel.activeLabInfo && labsPanel.activeLabInfo.procedureSteps) ? labsPanel.activeLabInfo.procedureSteps : []
                                delegate: RowLayout {
                                    Layout.fillWidth: true; spacing: 5
                                    readonly property string stepKey: bridge.tecLabId + ":" + index
                                    readonly property bool doneStep: !!labsPanel.checkedSteps[stepKey]
                                    CheckBox {
                                        Accessible.name: (index + 1) + ". " + win.cleanUiText(modelData)
                                        checked: parent.doneStep
                                        implicitWidth: 20; implicitHeight: 20
                                        onToggled: {
                                            const next = Object.assign({}, labsPanel.checkedSteps)
                                            next[parent.stepKey] = checked
                                            labsPanel.checkedSteps = next
                                        }
                                    }
                                    Label {
                                        Layout.fillWidth: true; wrapMode: Text.Wrap
                                        font.pixelSize: 11
                                        color: parent.doneStep ? goodText : fgMain
                                        text: (index + 1) + ". " + win.cleanUiText(modelData)
                                    }
                                }
                            }
                        }
                        Flow {
                            Layout.fillWidth: true; spacing: 5
                            HigButton {
                                visible: labsPanel.hasCriteria
                                text: labsPanel.examMode ? (labsPanel.examRevealed ? "Resultado" : "Ver resultado") : "Reevaluar"
                                active: true
                                enabled: !(labsPanel.examMode && labsPanel.examRevealed)
                                onClicked: { labsPanel.examRevealed = true; bridge.evaluateCurrentTecLab() }
                            }
                            HigButton {
                                objectName: "btnBuildFromScratch"
                                enabled: !labsPanel.examLocked
                                text: "Desde cero"
                                ToolTip.visible: hovered
                                ToolTip.text: "Vacía la protoboard manteniendo la guía y rúbrica activas"
                                onClicked: { bridge.clearBreadboardKeepLab(); win.setCameraView("Protoboard", true) }
                            }
                            HigButton {
                                objectName: "btnExpandGuide"
                                text: labsPanel.guideExpanded ? "Compactar guía" : "Expandir guía"
                                active: labsPanel.guideExpanded
                                onClicked: labsPanel.guideExpanded = !labsPanel.guideExpanded
                            }
                            HigButton { objectName: "btnExportLabReport"; enabled: !labsPanel.examLocked; text: "Informe"; onClicked: reportDlg.open() }
                            HigButton { text: "2D"; onClicked: win.toggleLeftPanel("schematic") }
                            HigButton { text: "Bode"; onClicked: { win.analysisSubTab = 0; win.analysisPanelOpen = true; analysisPanel.refreshPracticeSweep(); analysisPanel.focusActiveTab() } }
                        }
                        // Contextual 3D 3-bit Gray Counter clock/reset controls (Diseño Lógico P2)
                        RowLayout {
                            visible: bridge.tecLabId === "digital_gray_counter"
                            Layout.fillWidth: true; spacing: 6
                            id: grayRow
                            property var gSt: bridge.grayCounterState()
                            onVisibleChanged: if (visible) gSt = bridge.grayCounterState()
                            HigButton { objectName: "btnGrayClock"; text: "Reloj (+1)"; active: true; onClicked: grayRow.gSt = bridge.grayCounterStep() }
                            HigButton { objectName: "btnGrayReset"; text: "Reset (000)"; onClicked: grayRow.gSt = bridge.grayCounterReset() }
                            Label {
                                Layout.fillWidth: true
                                text: "Q2Q1Q0 = " + (parent.gSt.binary || "000") + " (paso " + (parent.gSt.step || 0) + ")"
                                font.family: "Consolas"; font.pixelSize: 10; font.bold: true; color: accentText
                            }
                        }
                    }

                    ColumnLayout {
                        id: lmCol
                        visible: bridge.activeAreaCode === "01" || bridge.tecLabId === "proyecto1_lm3914"
                        Layout.fillWidth: true; spacing: 6
                        readonly property var lmData: labsPanelOpen ? bridge.lm3914Evaluate(labsPanel.lmVin, Math.max(5.0, bridge.psuVoltage), labsPanel.lmMode, labsPanel.lmScale, 1210.0, 8200.0) : null
                        Rectangle { Layout.fillWidth: true; height: 1; color: hairline }
                        Label { text: "Proyecto 1 · Voltímetro TI LM3914"; font.pixelSize: 12; font.weight: Font.DemiBold; color: fgMain }
                        RowLayout {
                            Layout.fillWidth: true; spacing: 5
                            HigButton { text: "Barra"; active: labsPanel.lmMode === "bar"; onClicked: { labsPanel.lmMode = "bar"; bridge.setLm3914BarMode("U1", true) } }
                            HigButton { text: "Punto"; active: labsPanel.lmMode === "dot"; onClicked: { labsPanel.lmMode = "dot"; bridge.setLm3914BarMode("U1", false) } }
                            HigButton { text: "0–10 V"; active: labsPanel.lmScale === "project_10v"; onClicked: labsPanel.lmScale = "project_10v" }
                            HigButton { text: "0–5 V"; active: labsPanel.lmScale === "calibrated_5v"; onClicked: labsPanel.lmScale = "calibrated_5v" }
                        }
                        RowLayout {
                            visible: bridge.tecLabId === "proyecto1_lm3914"
                            Layout.fillWidth: true; spacing: 5
                            HigButton {
                                objectName: "btnP1Battery"
                                text: labsPanel.p1UseBattery ? "Batería ON" : "Usar Batería"
                                active: labsPanel.p1UseBattery
                                onClicked: {
                                    labsPanel.p1UseBattery = !labsPanel.p1UseBattery
                                    bridge.toggleProyecto1Battery(labsPanel.p1UseBattery, labsPanel.p1BattV)
                                }
                            }
                            Slider {
                                visible: labsPanel.p1UseBattery
                                Layout.fillWidth: true; from: 0.0; to: 12.0; stepSize: 0.25
                                value: labsPanel.p1BattV
                                onMoved: { labsPanel.p1BattV = value; bridge.toggleProyecto1Battery(true, value) }
                            }
                            Label {
                                visible: labsPanel.p1UseBattery
                                text: labsPanel.p1BattV.toFixed(2) + " V"
                                font.family: "Consolas"; font.pixelSize: 10; color: fgMain
                            }
                        }
                        RowLayout {
                            Layout.fillWidth: true; spacing: 5
                            Label { text: "Vin:"; font.pixelSize: 10; color: fgMuted }
                            Slider { Layout.fillWidth: true; from: 0; to: 10; stepSize: 0.25; value: labsPanel.lmVin; onMoved: labsPanel.lmVin = value }
                            Label { text: labsPanel.lmVin.toFixed(2) + " V"; font.family: "Consolas"; font.pixelSize: 10; color: fgMain }
                        }
                        RowLayout {
                            Layout.fillWidth: true; spacing: 3
                            Repeater {
                                model: (lmCol.lmData && lmCol.lmData.result && lmCol.lmData.result.ledStates) ? lmCol.lmData.result.ledStates : []
                                delegate: Rectangle {
                                    Layout.fillWidth: true; height: 17; radius: 4
                                    readonly property color onCol: index < 4 ? "#229A52" : (index < 7 ? "#C99318" : "#C83B33")
                                    color: modelData.on ? onCol : bgSub
                                    border.color: hairline; border.width: 0.8
                                    Label { anchors.centerIn: parent; text: String(index + 1); font.family: "Consolas"; font.pixelSize: 9; font.bold: true; color: modelData.on ? "#FFFFFF" : fgMuted }
                                }
                            }
                        }
                    }
                }

                // SEGMENTO 1: ARCHIVOS TEC SOLO LECTURA
                ColumnLayout {
                    visible: win.labsSubTab === 1
                    Layout.fillWidth: true; spacing: 6
                    readonly property var drv: labsPanelOpen ? bridge.tecDriveSummary : ({})

                    RowLayout {
                        Layout.fillWidth: true; spacing: 5
                        TextField {
                            id: resSearchField
                            Layout.fillWidth: true; implicitHeight: 28
                            placeholderText: "Buscar .ms14, .slx, .m, .v, .asm, .ggb, .pdf…"
                            font.pixelSize: 11; color: fgMain
                            onTextChanged: bridge.setResourceSearchQuery(text, "")
                        }
                        HigButton { text: "Reescanear"; onClicked: bridge.rescanTecDrive() }
                    }

                    Label {
                        Layout.fillWidth: true; wrapMode: Text.Wrap
                        font.family: "Consolas"; font.pixelSize: 10; color: fgMuted
                        text: parent.drv.available
                            ? ("Índice solo lectura: " + parent.drv.totalFiles + " archivos · " + parent.drv.verifiedLocalCopies + " copias locales registradas")
                            : "Biblioteca local no detectada. Use Importar… para abrir cualquier archivo local."
                    }

                    Label {
                        visible: bridge.lastImportReport.sha256 !== undefined && bridge.lastImportReport.sha256.length > 0
                        Layout.fillWidth: true; wrapMode: Text.Wrap
                        font.family: "Consolas"; font.pixelSize: 10; color: accentText
                        text: "Última importación: " + (bridge.lastImportReport.ok ? "OK" : "REV")
                              + " · SHA-256: " + String(bridge.lastImportReport.sha256 || "").slice(0, 16) + "…"
                    }

                    Repeater {
                        model: (labsPanelOpen && win.labsSubTab === 1) ? bridge.tecResourcesModel : []
                        delegate: Rectangle {
                            Layout.fillWidth: true; implicitHeight: resRow.implicitHeight + 8; radius: 6
                            color: "transparent"; border.color: hairline; border.width: 0.5
                            RowLayout {
                                id: resRow; anchors.fill: parent; anchors.margins: 5; spacing: 5
                                ColumnLayout {
                                    Layout.fillWidth: true; spacing: 1
                                    Label { text: win.cleanUiText(modelData.name || modelData.nombreNfc || ""); font.pixelSize: 11; font.weight: Font.Medium; color: fgMain; elide: Text.ElideRight; Layout.fillWidth: true }
                                    Label {
                                        text: (modelData.curso || modelData.areaName || "") + " · " + (modelData.extension || "")
                                              + (modelData.sha256Catalog ? (" · " + String(modelData.sha256Catalog).slice(0, 8)) : "")
                                        font.family: "Consolas"; font.pixelSize: 10; color: fgMuted; elide: Text.ElideRight; Layout.fillWidth: true
                                    }
                                }
                                HigButton {
                                    visible: !!modelData.existsOnDisk && [".ms14",".pdsprj",".slx",".m",".v",".vcd",".asm",".ino",".ggb",".stl"].indexOf(String(modelData.extension || "").toLowerCase()) >= 0
                                    text: "Importar"
                                    onClicked: bridge.importTecFile(modelData.resolvedDiskPath)
                                }
                                HigButton {
                                    visible: !!modelData.existsOnDisk && [".pdf",".docx",".pptx",".xlsx"].indexOf(String(modelData.extension || "").toLowerCase()) >= 0
                                    text: "Abrir"
                                    onClicked: bridge.openLocalDocument(modelData.resolvedDiskPath)
                                }
                            }
                        }
                    }
                }

                // SEGMENTO 2: SOFTWARE (08) Y ESTADO DE ÁREAS (INCL. 07 CURSOS DE SERVICIO)
                ColumnLayout {
                    visible: win.labsSubTab === 2
                    Layout.fillWidth: true; spacing: 6

                    RowLayout {
                        Layout.fillWidth: true
                        Label { text: "07 Cursos de Servicio · Estado de índice"; font.pixelSize: 12; font.weight: Font.DemiBold; color: fgMain; Layout.fillWidth: true }
                        HigButton { text: "Reescanear"; onClicked: bridge.rescanTecDrive() }
                    }
                    Label {
                        Layout.fillWidth: true; wrapMode: Text.Wrap
                        font.pixelSize: 11; color: fgMuted
                        objectName: "lblServiceAreaStatus"
                        readonly property var serviceDrive: (win.labsPanelOpen && win.labsSubTab === 2)
                                                             ? bridge.tecDriveSummary : ({})
                        text: {
                            if (!serviceDrive.available)
                                return "Área 07: biblioteca local no detectada."
                            const areas = serviceDrive.areas || []
                            for (let i = 0; i < areas.length; ++i) {
                                const area = areas[i]
                                if (area.areaCode === "07") {
                                    const count = area.localFileCount
                                    return "Área 07 (Cursos de Servicio): " + count
                                           + (count === 1 ? " archivo local." : " archivos locales.")
                                }
                            }
                            return "Área 07: sin información de la copia local."
                        }
                    }

                    Rectangle { Layout.fillWidth: true; height: 1; color: hairline }
                    Label { text: "08 Software · Compatibilidad nativa"; font.pixelSize: 12; font.weight: Font.DemiBold; color: fgMain }

                    Repeater {
                        model: (labsPanelOpen && win.labsSubTab === 2) ? bridge.softwareCompatModel : []
                        delegate: ColumnLayout {
                            Layout.fillWidth: true; spacing: 2
                            RowLayout {
                                Layout.fillWidth: true
                                Label { text: modelData.toolName || ""; font.pixelSize: 12; font.weight: Font.DemiBold; color: fgMain; Layout.fillWidth: true }
                                Label {
                                    text: modelData.executableInEmulator ? "Nativo" : "Visor / Referencia"
                                    font.family: "Consolas"; font.pixelSize: 10
                                    color: modelData.executableInEmulator ? goodText : fgMuted
                                }
                            }
                            Label {
                                text: (modelData.fileFormats || "") + "  ·  " + (modelData.emulatorModule || "")
                                font.family: "Consolas"; font.pixelSize: 10; color: fgMuted; wrapMode: Text.Wrap; Layout.fillWidth: true
                            }
                            Rectangle { Layout.fillWidth: true; height: 1; color: hairline; opacity: 0.5 }
                        }
                    }
                }

                // SEGMENTO 3: CATÁLOGO MAESTRO VERSIONADO PLAN 809 (v4) + SINTETIZADOR E3-E192
                ColumnLayout {
                    id: catV4Col
                    visible: win.labsSubTab === 3
                    Layout.fillWidth: true; spacing: 8
                    property string catQuery: ""
                    property double synthRatedW: 0.25
                    property var catSum: (win.labsPanelOpen && win.labsSubTab === 3) ? bridge.v4CatalogSummary() : ({})
                    readonly property bool browsing: win.labsPanelOpen && win.labsSubTab === 3
                    readonly property var plan: browsing ? bridge.v4Plan809Traceability() : ({})
                    readonly property var catHits: browsing ? bridge.v4CatalogSearch(catQuery.trim(),
                        catalogLab.currentValue || "", catalogCourse.currentValue || "", "") : ({})
                    // Guide shortcuts are not V4 entries. Never broaden the family or change the CLI count.
                    function p9GuideTools(course, lab, query, plan) {
                        if (course !== "EL2110" || !plan || !plan.courses || !plan.laboratories) return []
                        const allowed = ["lab_electrical_measurements", "lab_dc_ac_circuits"]
                        const linked = allowed.some(id => (!lab || id === lab)
                            && plan.courses.some(c => c.code === course && c.labs && c.labs.indexOf(id) >= 0)
                            && plan.laboratories.some(l => l.id === id && l.courses && l.courses.indexOf(course) >= 0))
                        if (!linked) return []
                        const items = [
                            { ref: "F1", tool: "FUSE_1A", title: "F1 · Fusible 1 A", words: "fusibles fuse fuse_1a 1a" },
                            { ref: "S1", tool: "SW", title: "S1 · Interruptor SPST", words: "interruptores spst sw switch" }
                        ]
                        const text = query.trim().toLowerCase().replace(/á/g, "a").replace(/\b1\s+a\b/g, "1a")
                        if (!text || text === "*") return items
                        const tokens = text.split(/\s+/)
                        return items.filter(item => {
                            const hay = "el2110 p9 practica 9 figura 1 " + item.ref.toLowerCase() + " " + item.words
                            return tokens.every(t => hay.indexOf(t) >= 0)
                        })
                    }

                    function selectP9GuideTool(tool) {
                        if (!browsing || bridge.pendingHoleA || !p9Shortcuts.some(row => row.tool === tool)) return
                        bridge.activeTool = tool
                        if (win.activeView !== "Protoboard") win.setCameraView("Protoboard", true)
                        win.labsPanelOpen = false
                    }
                    readonly property var p9Shortcuts: (browsing && catSum && catSum.ok && catHits && catHits.ok)
                        ? p9GuideTools(catalogCourse.currentValue || "", catalogLab.currentValue || "", catQuery, plan)
                        : []
                    property var synthRes: (win.labsPanelOpen && win.labsSubTab === 3) ? bridge.v4SynthesizePassive("R", 1000, "E24", 1.0, catV4Col.synthRatedW, 20.0) : ({})

                    HigButton {
                        id: openPartCatalog
                        objectName: "openComponentCatalog"
                        Layout.fillWidth: true
                        implicitHeight: 36
                        active: true
                        text: "Elegir pieza…"
                        Accessible.description: "Busque una pieza para colocar en el esquema o en la protoboard."
                        onClicked: partCatalog.present(openPartCatalog)
                    }
                    ComponentCatalog {
                        id: partCatalog
                        bench: bridge
                        editor: draftEditor
                        trayLocation: prefs.persistent ? prefs.settingsLocation : ""
                        darkTheme: win.darkTheme
                        onRevealInventory: mountedBoardInventory.open()
                        onRevealBoard: {
                            win.closeAuxiliaryExcept("")
                            if (win.activeView !== "Protoboard") win.setCameraView("Protoboard", true)
                        }
                    }
                    Label {
                        Layout.fillWidth: true; wrapMode: Text.Wrap
                        font.pixelSize: 12; font.weight: Font.DemiBold; color: fgMain
                        text: "Catálogo Maestro · Ingeniería Electrónica (v4)"
                    }
                    Label {
                        Layout.fillWidth: true; wrapMode: Text.Wrap
                        font.family: "Consolas"; font.pixelSize: 11; color: fgMuted
                        text: (catV4Col.catSum && catV4Col.catSum.ok)
                              ? (catV4Col.catSum.entryCount + " fichas · " + catV4Col.catSum.materialCount + " materiales · "
                                 + catV4Col.catSum.laboratoryCount + " laboratorios · " + catV4Col.catSum.plan809CourseCount + " cursos · "
                                 + catV4Col.catSum.faultModeCount + " averías")
                              : "Base de datos v4 no cargada"
                    }
                    TextField {
                        id: catSearchField
                        objectName: "catalogSearch"
                        Layout.fillWidth: true; implicitHeight: 30
                        placeholderText: "Buscar componente, código de curso o laboratorio…"
                        color: fgMain
                        placeholderTextColor: fgMuted
                        onTextChanged: catV4Col.catQuery = text
                    }
                    RowLayout {
                        Layout.fillWidth: true; spacing: 6
                        ComboBox {
                            id: catalogCourse
                            objectName: "catalogCourse"
                            Layout.preferredWidth: 130; Layout.minimumWidth: 90; implicitHeight: 30
                            textRole: "label"; valueRole: "code"
                            model: [{label: "Todo curso", code: ""}].concat(
                                (catV4Col.plan.courses || []).map(c => ({label: c.code, code: c.code})))
                            Accessible.name: "Curso del Plan 809"
                        }
                        ComboBox {
                            id: catalogLab
                            objectName: "catalogLab"
                            Layout.fillWidth: true; Layout.minimumWidth: 100; implicitHeight: 30
                            textRole: "name"; valueRole: "id"
                            model: [{name: "Todo laboratorio", id: ""}].concat(
                                (catV4Col.plan.laboratories || []).map(lab => ({name: lab.name, id: lab.id})))
                            Accessible.name: "Laboratorio del Plan 809"
                        }
                    }
                    Label {
                        Layout.fillWidth: true; wrapMode: Text.Wrap
                        font.pixelSize: 11; color: fgMuted
                        text: (catV4Col.catHits.matchCount || 0) + (catV4Col.catHits.matchCount === 1 ? " ficha" : " fichas")
                              + (catV4Col.p9Shortcuts.length ? " · " + catV4Col.p9Shortcuts.length
                                 + (catV4Col.p9Shortcuts.length === 1 ? " acceso P9" : " accesos P9") : "")
                              + (catalogCourse.currentIndex > 0 && catV4Col.plan.courses && catV4Col.plan.courses[catalogCourse.currentIndex - 1]
                                 ? " · " + catV4Col.plan.courses[catalogCourse.currentIndex - 1].name : "")
                    }
                    Label {
                        objectName: "catalogP9Hint"
                        Layout.fillWidth: true; wrapMode: Text.Wrap
                        visible: catV4Col.p9Shortcuts.length > 0
                        font.pixelSize: 11; color: bridge.pendingHoleA ? warnText : fgMuted
                        text: bridge.pendingHoleA
                            ? "Termine la conexión pendiente antes de cambiar de herramienta."
                            : "P9 · Figura 1. Son herramientas de montaje, no fichas nuevas ni réplicas certificadas. Elija una y marque dos orificios en su placa."
                    }
                    Repeater {
                        model: catV4Col.p9Shortcuts
                        delegate: HigButton {
                            objectName: "catalogP9_" + modelData.ref
                            Layout.fillWidth: true
                            text: modelData.title
                            enabled: !bridge.pendingHoleA
                            active: bridge.activeTool === modelData.tool
                            onClicked: catV4Col.selectP9GuideTool(modelData.tool)
                        }
                    }
                    RowLayout {
                        Layout.fillWidth: true; spacing: 6
                        HigButton {
                            Layout.fillWidth: true; text: "1kΩ ¼W @20V"
                            active: catV4Col.synthRatedW < 1.0
                            onClicked: catV4Col.synthRatedW = 0.25
                        }
                        HigButton {
                            Layout.fillWidth: true; text: "1kΩ 10W @20V"
                            active: catV4Col.synthRatedW >= 10.0
                            onClicked: catV4Col.synthRatedW = 10.0
                        }
                    }
                    Rectangle {
                        Layout.fillWidth: true
                        implicitHeight: synthReadoutLbl.implicitHeight + 14
                        radius: 7
                        color: bgSub
                        border.color: (catV4Col.synthRes && catV4Col.synthRes.failedOpen) ? alertText : hairline
                        border.width: 1
                        Label {
                            id: synthReadoutLbl
                            anchors.fill: parent; anchors.margins: 7
                            wrapMode: Text.Wrap
                            font.family: "Consolas"; font.pixelSize: 10
                            color: (catV4Col.synthRes && catV4Col.synthRes.failedOpen) ? alertText : goodText
                            text: (catV4Col.synthRes && catV4Col.synthRes.ok)
                                ? ("E-Series " + catV4Col.synthRes.eSeries + " · " + catV4Col.synthRes.snappedValue + " Ω · " + catV4Col.synthRes.colorCode
                                   + " (SMD " + catV4Col.synthRes.smdCode + ")\nP=" + Number(catV4Col.synthRes.dissipatedPowerW).toFixed(2)
                                   + " W (" + Number(catV4Col.synthRes.powerRatioPct).toFixed(0) + "%) · Tj="
                                   + Number(catV4Col.synthRes.steadyTempC).toFixed(1) + " °C · "
                                   + (catV4Col.synthRes.failedOpen ? "FALLA ABIERTA POR SOBRECALENTAMIENTO" : "OPERACIÓN SEGURA"))
                                : ""
                        }
                    }
                    Rectangle { Layout.fillWidth: true; height: 1; color: hairline }
                    Repeater {
                        model: (catV4Col.catHits && catV4Col.catHits.entries) ? catV4Col.catHits.entries : []
                        delegate: ColumnLayout {
                            id: catalogCard
                            readonly property var mechanical: bridge.v4PackageOptions(modelData.id || "")
                            Layout.fillWidth: true; spacing: 2
                            RowLayout {
                                Layout.fillWidth: true
                                Label { text: win.cleanUiText(modelData.name || ""); font.pixelSize: 11; font.weight: Font.DemiBold; color: fgMain; wrapMode: Text.Wrap; Layout.fillWidth: true }
                                Label {
                                    text: (modelData.verifiedLayers || 0) + "/" + (modelData.totalLayers || 13)
                                    font.family: "Consolas"; font.pixelSize: 10; font.weight: Font.DemiBold
                                    color: (modelData.implementationStatus === "SIMULATED_VERIFIED") ? goodText
                                         : (modelData.implementationStatus === "PARAMETRIC_MODEL") ? accentText : warnText
                                }
                            }
                            Label {
                                text: win.cleanUiText((modelData.implementationStatus || "") + " · " + (modelData.datasheetRef || ""))
                                font.family: "Consolas"; font.pixelSize: 10; color: fgMuted; wrapMode: Text.Wrap; Layout.fillWidth: true
                            }
                            HigButton {
                                id: inspectButton
                                objectName: "viewPackage_" + modelData.id
                                visible: catalogCard.mechanical.length > 0
                                Layout.fillWidth: true
                                text: "Inspeccionar en 3D" + (catalogCard.mechanical.length > 1
                                    ? " · " + catalogCard.mechanical.length + " vistas mecánicas" : "")
                                onClicked: packageDialog.showFamily(modelData.id, inspectButton)
                            }
                            Label {
                                Layout.fillWidth: true; wrapMode: Text.Wrap
                                font.pixelSize: 10; color: fgMuted
                                text: (modelData.plan809Courses || []).join(" · ")
                                visible: text.length > 0
                            }
                            Label {
                                Layout.fillWidth: true; wrapMode: Text.Wrap
                                font.pixelSize: 10; color: warnText
                                text: win.cleanUiText((modelData.limitations || []).join(" · "))
                                visible: text.length > 0
                            }
                            Rectangle { Layout.fillWidth: true; height: 1; color: hairline; opacity: 0.5 }
                        }
                    }
                }
            }
        }
    }

    // Panel izquierdo: Análisis Científico (Bode / AC · Control · Señales & EM)
    TecAnalysisPanel {
        id: analysisPanel
        z: 5
        visible: analysisPanelOpen && !win.detachedAnalysis
        onFocusVna3d: win.setCameraView("NanoVNA-H4", false)
        onFocusSa3d: win.setCameraView("tinySA Ultra", false)
        onDetachRequested: { win.detachedAnalysis = true; win.analysisPanelOpen = false }
        anchors.top: topBar.bottom
        anchors.bottom: statusPill.top
        anchors.left: parent.left
        anchors.margins: 10
        width: {
            const widePlot = activeTab === 0 || (activeTab === 2 &&
                (sigMode === "smith" || sigMode === "smith_sweep"))
            if (!widePlot) return win.fitPanel(430)
            // Preserve a visible workbench alongside the dock; the scene
            // already follows leftInset and does not sit under the chart.
            const target = win.width >= 1100 ? Math.min(700, win.width * .48) : win.fitPanel(430)
            return Math.min(target, Math.max(1, win.width - 20), Math.max(280, win.width - 510))
        }
        bridgeRef: bridge
        darkTheme: win.darkTheme
        bgCard: win.bgCard
        bgSub: win.bgSub
        hairline: win.hairline
        fgMain: win.fgMain
        fgMuted: win.fgMuted
        accentBlue: win.accentBlue
        accentText: win.accentText
        goodText: win.goodText
        warnText: win.warnText
        alertText: win.alertText
    }

    // Panel izquierdo: Esquemático 2D Vivo (IEEE/IEC SVG) + Exportación Real KiCad 10 (.kicad_sch)
    Rectangle {
        id: schematicPanel
        z: 5
        visible: schematicPanelOpen
        anchors.top: topBar.bottom
        anchors.bottom: statusPill.top
        anchors.left: parent.left
        anchors.margins: 10
        width: Math.min(win.fitPanel(490), Math.max(340, win.width * .55))
        radius: 13
        color: bgCard
        border.color: hairline
        border.width: 1

        // This is a projection of the real bench. Only the modal drawing
        // editor owns a draft; no write-back is triggered by a model signal.
        readonly property var part: win.schematicPanelOpen ? bridge.schematicSelection : ({})
        readonly property string partId: part.id || ""
        readonly property var dcProbe: part.dcProbe || null
        property bool dcReversed: false
        function dcSigned(value, factor, suffix) {
            const v = Number(value) * factor
            const digits = Math.abs(v).toLocaleString(Qt.locale("es_CR"), "f", 4)
            return (v < 0 ? "-" : v > 0 ? "+" : "") + digits + " " + suffix
        }
        readonly property bool small: width < 435
        readonly property bool shortPanel: height < 470
        readonly property string benchRevision: bridge.schematicBenchRevision
        property string editError: ""
        property bool editLedPower: false
        property string traceError: ""
        property string tracedPinLabel: ""
        onPartIdChanged: {
            dcReversed = false
            traceError = ""
            tracedPinLabel = ""
            editError = ""
            editLedPower = false
            if (directValField) directValField.resetEntry()
            if (details) details.contentItem.contentY = 0
        }
        onBenchRevisionChanged: {
            tracedPinLabel = ""
            if (!visible) return
            if (directValField && directValField.dirty && !directValField.committing)
                editError = "La mesa cambió. Pulse Restablecer antes de editar."
            else editError = ""
        }
        function toggleContact(pinB) {
            if (!partId) return
            editError = bridge.toggleSchematicContact(partId, benchRevision, pinB)
        }
        function traceContact(pinB) {
            if (!partId) return
            traceError = bridge.traceSchematicContact(partId, benchRevision, pinB)
            if (!traceError) {
                win.schematicPanelOpen = false
                win.setCameraView("Protoboard", false)
            }
        }
        property real zoom: 1
        property bool reloadPending: false
        property bool retried: false
        function resetView() {
            zoom = 1
            diagram.contentX = 0
            diagram.contentY = 0
            retried = false
        }
        function reload() {
            if (!win.schematicPanelOpen || reloadPending) return
            reloadPending = true
            bridge.setSchematicPanelActive(false)
            Qt.callLater(function() {
                if (win.schematicPanelOpen) bridge.setSchematicPanelActive(true)
                schematicPanel.reloadPending = false
            })
        }
        function zoomAt(step, ax, ay) {
            const oldZoom = zoom
            const left = diagram.contentX + ax, top = diagram.contentY + ay
            zoom = Math.max(1, Math.min(5, oldZoom * step))
            diagram.contentX = Math.max(0, Math.min(diagram.width * (zoom - 1), left * zoom / oldZoom - ax))
            diagram.contentY = Math.max(0, Math.min(diagram.height * (zoom - 1), top * zoom / oldZoom - ay))
        }
        Timer {
            interval: 350
            running: win.schematicPanelOpen && !schematicPanel.retried && !schematicPanel.reloadPending
                     && (diagramImage.status === Image.Error || diagramImage.status === Image.Null)
            onTriggered: {
                schematicPanel.retried = true
                schematicPanel.reload()
            }
        }
        ColumnLayout {
            anchors.fill: parent; anchors.margins: 10; spacing: 7
            RowLayout {
                Layout.fillWidth: true; spacing: 8
                Label {
                    text: schematicPanel.small ? "Esquema" : "Esquema 2D"
                    font.pixelSize: 16; font.weight: Font.DemiBold; color: fgMain
                }
                Label {
                    text: diagramImage.status === Image.Ready ? "En vivo" : "…"
                    color: goodText; font.weight: Font.DemiBold
                    Layout.fillWidth: true
                }
                HigButton {
                    objectName: "btnDetachSchematic"
                    text: "Desacoplar"
                    onClicked: { win.detachedSchematic = true; win.schematicPanelOpen = false }
                }
                HigButton {
                    objectName: "schInspectBoard"
                    text: schematicPanel.small ? "Ver 3D" : "Ver placa 3D"
                    Accessible.description: "Acercar la protoboard y activar la selección de piezas"
                    onClicked: {
                        if (bridge.pendingHoleA.length) {
                            schematicPanel.editError = "Termine la conexión pendiente antes de cambiar de herramienta."
                            return
                        }
                        bridge.activeTool = "inspect"
                        win.setCameraView("Protoboard", true)
                    }
                }
                HigButton {
                    objectName: "btnSchematicEdit"; text: "Dibujar"
                    Accessible.description: "Abrir un borrador independiente con vista previa antes de montar"
                    onClicked: draftEditor.open()
                }
                HigButton {
                    objectName: "btnPcbEdit"; text: schematicPanel.small ? "PCB" : "Diseñar PCB"
                    Accessible.name: "Diseñar PCB"
                    Accessible.description: "Abrir el editor de pistas usando el banco actual"
                    onClicked: pcbEditor.open()
                }
            }
            RowLayout {
                Layout.fillWidth: true
                HigButton {
                    id: schOperatingPointButton
                    objectName: "schOperatingPoint"
                    text: "Tabla CC"
                    Accessible.description: "Ver tensiones, corrientes y potencias calculadas del montaje resistivo."
                    onClicked: operatingPointDialog.open()
                }
                Label {
                    objectName: "schTracedPin"
                    Layout.fillWidth: true
                    visible: text.length > 0
                    text: schematicPanel.tracedPinLabel
                    color: fgMain
                    elide: Text.ElideRight
                    Accessible.name: text
                }
            }
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: Math.max(90, Math.min(schematicPanel.width * .58, schematicPanel.height * .41))
                radius: 9; color: "#0D1521"; border.color: hairline; border.width: 1
                Flickable {
                    id: diagram
                    anchors.fill: parent; anchors.margins: 3; clip: true
                    boundsBehavior: Flickable.StopAtBounds
                    contentWidth: width * schematicPanel.zoom
                    contentHeight: height * schematicPanel.zoom
                    Image {
                        id: diagramImage
                        width: diagram.contentWidth
                        height: diagram.contentHeight
                        source: win.schematicPanelOpen && !schematicPanel.reloadPending ? bridge.schematicSvgDataUri : ""
                        sourceSize.width: 2048
                        fillMode: Image.PreserveAspectFit
                        asynchronous: false
                        retainWhileLoading: true
                        smooth: true
                        mipmap: true
                        cache: false
                        // Exact exported bounds, including the letterbox and
                        // the current zoom. A pan must not select a symbol.
                        Repeater {
                            model: win.schematicPanelOpen && diagramImage.status === Image.Ready ? bridge.schematicTargets : []
                            delegate: Rectangle {
                                required property var modelData
                                id: symbolHit
                                objectName: "schSymbol_" + modelData.id
                                x: (diagramImage.width - diagramImage.paintedWidth) / 2 + modelData.x * diagramImage.paintedWidth
                                y: (diagramImage.height - diagramImage.paintedHeight) / 2 + modelData.y * diagramImage.paintedHeight
                                width: modelData.w * diagramImage.paintedWidth
                                height: modelData.h * diagramImage.paintedHeight
                                radius: 5
                                color: symbolHover.hovered ? "#2265DBFF" : "transparent"
                                border.width: activeFocus ? 2 : symbolHover.hovered ? 1 : 0
                                border.color: "#82DCFF"
                                activeFocusOnTab: width > 0 && height > 0
                                    && x + width >= diagram.contentX && x <= diagram.contentX + diagram.width
                                    && y + height >= diagram.contentY && y <= diagram.contentY + diagram.height
                                Accessible.role: Accessible.Button
                                Accessible.name: "Inspeccionar " + modelData.id
                                function selectSymbol() { bridge.setSelectedCompId(modelData.id) }
                                Accessible.onPressAction: selectSymbol()
                                Keys.onSpacePressed: event => { selectSymbol(); event.accepted = true }
                                Keys.onReturnPressed: event => { selectSymbol(); event.accepted = true }
                                Keys.onEnterPressed: event => { selectSymbol(); event.accepted = true }
                                HoverHandler { id: symbolHover; cursorShape: Qt.PointingHandCursor }
                                TapHandler {
                                    gesturePolicy: TapHandler.DragThreshold
                                    onTapped: { symbolHit.forceActiveFocus(Qt.MouseFocusReason); symbolHit.selectSymbol() }
                                }
                            }
                        }
                    }
                    WheelHandler {
                        target: null
                        onWheel: event => {
                            if (event.angleDelta.y) schematicPanel.zoomAt(event.angleDelta.y > 0 ? 1.2 : 1/1.2, event.x, event.y)
                            event.accepted = true
                        }
                    }
                }
                Label {
                    anchors.centerIn: parent
                    visible: diagramImage.status !== Image.Ready
                    text: diagramImage.status === Image.Error || (schematicPanel.retried && diagramImage.status === Image.Null)
                          ? "No se pudo cargar el esquema. Pulse Recargar." : "Dibujando el circuito…"
                    color: "#D8EBFD"
                }
            }
            RowLayout {
                Layout.fillWidth: true; spacing: 5
                HigButton { text: "−"; enabled: schematicPanel.zoom > 1; Accessible.name: "Reducir esquema"; onClicked: schematicPanel.zoomAt(.8, diagram.width / 2, diagram.height / 2) }
                Label { text: Math.round(schematicPanel.zoom * 100) + " %"; color: fgMain; font.family: "Consolas" }
                HigButton { objectName: "schZoomPlus"; text: "+"; enabled: schematicPanel.zoom < 5; Accessible.name: "Ampliar esquema"; onClicked: schematicPanel.zoomAt(1.25, diagram.width / 2, diagram.height / 2) }
                HigButton { text: "Ajustar"; onClicked: schematicPanel.resetView() }
                Item { Layout.fillWidth: true }
                HigButton { objectName: "schUndo"; text: schematicPanel.small ? "↶" : "Deshacer"; Accessible.name: "Deshacer en la mesa"; enabled: bridge.canUndo; onClicked: bridge.undo() }
                HigButton { objectName: "schRedo"; text: schematicPanel.small ? "↷" : "Rehacer"; Accessible.name: "Rehacer en la mesa"; enabled: bridge.canRedo; onClicked: bridge.redo() }
                HigButton { text: "Recargar"; onClicked: schematicPanel.reload() }
            }
            ScrollView {
                id: details
                objectName: "schDetails"
                Layout.fillWidth: true; Layout.fillHeight: true; clip: true
                contentWidth: availableWidth
                ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                ColumnLayout {
                    width: Math.max(1, details.availableWidth - 10); spacing: 7
                    Label {
                        visible: !schematicPanel.shortPanel
                        readonly property var sum: (schematicPanelOpen && schematicPanel.benchRevision.length > 0)
                                                    ? bridge.schematicSummaryMap() : ({})
                        text: (sum.componentCount || 0) + " piezas · " + (sum.sourceCount || 0)
                              + " fuentes · " + (sum.netCount || 0) + " nodos · " + (sum.wireCount || 0)
                              + " cables · " + (sum.faultCount || 0) + " fallos"
                        Layout.fillWidth: true; wrapMode: Text.Wrap
                        font.pixelSize: 12; color: fgMuted
                    }
                    Label {
                        Layout.fillWidth: true; wrapMode: Text.Wrap
                        visible: !schematicPanel.partId
                        text: bridge.compsList.length
                              ? "Seleccione una pieza en el esquema o en la placa 3D. Los cambios se aplican a la misma mesa."
                              : "Dibuje un circuito o agregue una pieza en la placa 3D. El esquema se actualizará aquí."
                        font.pixelSize: 13; color: fgMain
                    }
                    Rectangle {
                        Layout.fillWidth: true; implicitHeight: selectionBody.implicitHeight + 20
                        visible: !!schematicPanel.partId
                        color: bgSub; radius: 9; border.color: hairline
                        ColumnLayout {
                            id: selectionBody
                            x: 10; y: 10; width: Math.max(1, parent.width - 20); spacing: 7
                            RowLayout {
                                Layout.fillWidth: true
                                Label {
                                    objectName: "schPicked"
                                    text: schematicPanel.partId + "  ·  " + (schematicPanel.part.kind || "")
                                    color: fgMain; font.weight: Font.DemiBold; font.pixelSize: 15; elide: Text.ElideRight
                                    Layout.fillWidth: true
                                }
                                Label { text: "A: " + (schematicPanel.part.a || "") + "    B: " + (schematicPanel.part.b || ""); color: fgMuted; font.family: "Consolas"; elide: Text.ElideRight; Layout.maximumWidth: selectionBody.width * .64 }
                            }
                            Flow {
                                Layout.fillWidth: true
                                spacing: 5
                                visible: !!schematicPanel.part.pinA || !!schematicPanel.part.pinB
                                HigButton {
                                    objectName: "schTraceA"
                                    text: "Rastrear A en 3D"
                                    visible: !!schematicPanel.part.pinA
                                    enabled: !directValField.dirty
                                    Accessible.name: text + " de " + schematicPanel.partId
                                    onClicked: schematicPanel.traceContact(false)
                                }
                                HigButton {
                                    objectName: "schTraceB"
                                    text: "Rastrear B en 3D"
                                    visible: !!schematicPanel.part.pinB
                                    enabled: !directValField.dirty
                                    Accessible.name: text + " de " + schematicPanel.partId
                                    onClicked: schematicPanel.traceContact(true)
                                }
                            }
                            Label {
                                objectName: "schTraceError"
                                Layout.fillWidth: true
                                wrapMode: Text.Wrap
                                visible: text.length > 0
                                text: schematicPanel.traceError
                                color: warnText
                                Accessible.role: Accessible.StaticText
                                Accessible.name: text
                            }
                            Flow {
                                Layout.fillWidth: true; spacing: 5
                                visible: schematicPanel.part.kind === "LED"
                                // Keep both values in sight. A pending edit stays bound to
                                // its property until the user applies it or presses Escape.
                                HigButton {
                                    objectName: "schLedCurrentMode"
                                    text: "Encendido: " + (schematicPanel.part.ledOnCurrentText || "0") + " mA"
                                    active: !schematicPanel.editLedPower
                                    enabled: !directValField.dirty
                                    Accessible.description: "Editar la corriente de encendido del LED"
                                    onClicked: schematicPanel.editLedPower = false
                                }
                                HigButton {
                                    objectName: "schLedPowerMode"
                                    text: "Potencia máx.: " + (schematicPanel.part.ledRatedPowerText || "—") + " mW"
                                    active: schematicPanel.editLedPower
                                    enabled: !directValField.dirty
                                    Accessible.description: "Editar la potencia máxima del LED"
                                    onClicked: schematicPanel.editLedPower = true
                                }
                            }
                            RowLayout {
                                id: directEditRow
                                Layout.fillWidth: true; spacing: 7
                                readonly property bool led: schematicPanel.part.kind === "LED"
                                readonly property bool ledPower: led && schematicPanel.editLedPower
                                visible: led || !!schematicPanel.part.unit
                                Label {
                                    text: directEditRow.ledPower ? "Máxima (mW)" :
                                          directEditRow.led ? "Encendido (mA)" :
                                          "Valor (" + (schematicPanel.part.unit || "") + ")"
                                    color: fgMain; font.pixelSize: 12
                                }
                                TextField {
                                    id: directValField
                                    objectName: directEditRow.ledPower ? "schLedRatedPower" :
                                                directEditRow.led ? "schLedOnCurrent" : "schNominal"
                                    Layout.fillWidth: true; Layout.minimumWidth: 70; implicitHeight: 32
                                    font.family: "Consolas"; font.pixelSize: 14; color: fgMain
                                    maximumLength: 64; selectByMouse: true
                                    Accessible.name: directEditRow.ledPower ? "Potencia máxima de " + schematicPanel.partId + " en mW" :
                                                     directEditRow.led ? "Corriente de encendido de " + schematicPanel.partId + " en mA" :
                                                     "Valor nominal de " + schematicPanel.partId + " en " + (schematicPanel.part.unit || "")
                                    Accessible.description: directEditRow.ledPower
                                        ? "Si el LED supera este límite puede quemarse en la simulación. Pulse Intro para aplicar."
                                        : directEditRow.led
                                        ? "Sólo afecta el brillo. 0 deja el LED sin umbral. Pulse Intro para aplicar."
                                        : "Admite coma o punto decimal y prefijos como k, m o µ. Pulse Intro para aplicar."
                                    property bool dirty: false
                                    property bool committing: false
                                    property string editingId: ""
                                    property string editingRevision: ""
                                    Binding on text {
                                        when: !directValField.dirty
                                        value: directEditRow.ledPower ? (schematicPanel.part.ledRatedPowerText || "") :
                                               directEditRow.led ? (schematicPanel.part.ledOnCurrentText || "0") :
                                               (schematicPanel.part.valueText || "")
                                        restoreMode: Binding.RestoreNone
                                    }
                                    onTextEdited: {
                                        if (!dirty) {
                                            editingId = schematicPanel.partId
                                            editingRevision = schematicPanel.benchRevision
                                        }
                                        dirty = true
                                        schematicPanel.editError = ""
                                    }
                                    function resetEntry() {
                                        dirty = false
                                        schematicPanel.editError = ""
                                    }
                                    function commitEntry() {
                                        if (!dirty || committing) return
                                        committing = true
                                        const error = directEditRow.ledPower
                                            ? bridge.editSchematicLedRatedPower(editingId, editingRevision, text)
                                            : directEditRow.led
                                            ? bridge.editSchematicLedOnCurrent(editingId, editingRevision, text)
                                            : bridge.editSchematicNominal(editingId, editingRevision, text)
                                        committing = false
                                        if (error) schematicPanel.editError = error
                                        else resetEntry()
                                    }
                                    onAccepted: commitEntry()
                                    Keys.onEscapePressed: event => { resetEntry(); event.accepted = true }
                                    background: Rectangle {
                                        radius: 5; color: bgCard
                                        border.color: directValField.activeFocus ? accentText : hairline
                                        border.width: directValField.activeFocus ? 2 : 1
                                    }
                                }
                                HigButton {
                                    objectName: "schApplyNominal"; text: "Aplicar"; enabled: directValField.dirty
                                    active: enabled; onClicked: directValField.commitEntry()
                                }
                                HigButton {
                                    objectName: "schResetNominal"; text: schematicPanel.small ? "↺" : "Restablecer"
                                    Accessible.name: "Restablecer el valor de la mesa"
                                    visible: directValField.dirty; onClicked: directValField.resetEntry()
                                }
                            }
                            Label {
                                Layout.fillWidth: true
                                visible: directEditRow.led
                                text: directEditRow.ledPower
                                    ? "Límite térmico, no consumo. Si el LED lo supera, se quema en la simulación y su rama queda abierta."
                                    : "0 = sin umbral. No cambia la corriente eléctrica ni los límites del LED."
                                wrapMode: Text.Wrap; color: fgMuted; font.pixelSize: 11
                            }
                            RowLayout {
                                Layout.fillWidth: true; spacing: 6
                                visible: !!schematicPanel.part.pinA || !!schematicPanel.part.pinB || !!schematicPanel.part.failure
                                HigButton {
                                    objectName: "schToggleA"
                                    visible: !!schematicPanel.part.pinA
                                    text: schematicPanel.part.openA ? "Conectar A" : "Abrir A"
                                    Accessible.name: text + " de " + schematicPanel.partId + " en " + (schematicPanel.part.a || "")
                                    enabled: !directValField.dirty
                                    onClicked: schematicPanel.toggleContact(false)
                                }
                                HigButton {
                                    objectName: "schToggleB"
                                    visible: !!schematicPanel.part.pinB
                                    text: schematicPanel.part.openB ? "Conectar B" : "Abrir B"
                                    Accessible.name: text + " de " + schematicPanel.partId + " en " + (schematicPanel.part.b || "")
                                    enabled: !directValField.dirty
                                    onClicked: schematicPanel.toggleContact(true)
                                }
                                HigButton {
                                    visible: !!schematicPanel.part.failure
                                    text: "Reparar"; active: true
                                    enabled: !directValField.dirty
                                    onClicked: bridge.repairComponentById(schematicPanel.partId)
                                }
                            }
                            Label {
                                objectName: "schPinState"
                                Layout.fillWidth: true; wrapMode: Text.Wrap
                                visible: !!schematicPanel.part.openA || !!schematicPanel.part.openB
                                text: "Sin contacto: " + (schematicPanel.part.openA ? (schematicPanel.part.openB ? "A y B" : "A") : "B") + ". Esta rama está abierta."
                                color: warnText; font.weight: Font.DemiBold
                            }
                            ColumnLayout {
                                Layout.fillWidth: true; spacing: 4
                                readonly property var probe: schematicPanel.dcProbe
                                visible: probe !== null
                                Label {
                                    objectName: "schDcOrigin"
                                    Layout.fillWidth: true; wrapMode: Text.Wrap
                                    text: (parent.probe && parent.probe.origin) || "Calculado: punto de operación CC"
                                    color: fgMain; font.weight: Font.DemiBold
                                    Accessible.description: (parent.probe && parent.probe.description) || "No es la lectura del multímetro GDM ni un valor RMS."
                                }
                                Label {
                                    objectName: "schDcContext"
                                    Layout.fillWidth: true; wrapMode: Text.Wrap
                                    visible: !!parent.probe && !!parent.probe.available && !!parent.probe.staticAtZero
                                    text: visible ? (parent.probe.description || "") : ""
                                    color: fgMuted
                                }
                                Label {
                                    objectName: "schDcVoltage"
                                    Layout.fillWidth: true; wrapMode: Text.Wrap
                                    visible: !!parent.probe && !!parent.probe.available
                                    text: visible ? (schematicPanel.dcReversed ? "V(B) − V(A): " : "V(A) − V(B): ")
                                          + schematicPanel.dcSigned(parent.probe.vAB, schematicPanel.dcReversed ? -1 : 1, "V") : ""
                                    color: fgMain
                                }
                                Label {
                                    objectName: "schDcCurrent"
                                    Layout.fillWidth: true; wrapMode: Text.Wrap
                                    visible: !!parent.probe && !!parent.probe.available
                                    text: visible ? (schematicPanel.dcReversed ? "I(B → A): " : "I(A → B): ")
                                          + schematicPanel.dcSigned(parent.probe.iAB, schematicPanel.dcReversed ? -1000 : 1000, "mA") : ""
                                    color: fgMain
                                }
                                Label {
                                    objectName: "schDcPower"
                                    Layout.fillWidth: true; wrapMode: Text.Wrap
                                    visible: !!parent.probe && !!parent.probe.available
                                    text: visible ? "Potencia absorbida: " + schematicPanel.dcSigned(parent.probe.pAbsorbed, 1000, "mW") : ""
                                    color: fgMain
                                }
                                Label {
                                    objectName: "schDcReason"
                                    Layout.fillWidth: true; wrapMode: Text.Wrap
                                    visible: !!parent.probe && !parent.probe.available
                                    text: visible ? (parent.probe.reason || "Sin lectura de CC.") : ""
                                    color: warnText
                                }
                                HigButton {
                                    objectName: "schDcReverse"
                                    visible: !!parent.probe && !!parent.probe.available
                                    text: "Invertir referencia"
                                    Accessible.description: "Cambia el signo del voltaje y la corriente sin modificar el circuito."
                                    onClicked: schematicPanel.dcReversed = !schematicPanel.dcReversed
                                }
                            }
                        }
                    }
                    Label {
                        objectName: "schEditError"
                        visible: text.length > 0; text: schematicPanel.editError
                        Layout.fillWidth: true; wrapMode: Text.Wrap
                        color: alertText; font.weight: Font.DemiBold
                        Accessible.role: Accessible.AlertMessage
                    }
                    Flow {
                        Layout.fillWidth: true; spacing: 5
                        HigButton {
                            text: "Ninguno"
                            visible: bridge.compsList.length > 0
                            active: bridge.selectedCompId.length === 0
                            onClicked: bridge.setSelectedCompId("")
                        }
                        Repeater {
                            model: schematicPanelOpen ? bridge.compsList : []
                            delegate: HigButton {
                                objectName: "schComp_" + modelData.id
                                text: modelData.id + " (" + modelData.kind + ")"
                                active: bridge.selectedCompId === modelData.id
                                onClicked: bridge.setSelectedCompId(bridge.selectedCompId === modelData.id ? "" : modelData.id)
                            }
                        }
                    }
                    RowLayout {
                        id: footprintRow
                        Layout.fillWidth: true; spacing: 6
                        visible: !!schematicPanel.partId && selectedFpOptions.length > 0
                        readonly property var selectedFpOptions: schematicPanel.partId ? bridge.kicadFootprintsForKind(schematicPanel.part.kind) : []
                        Label { text: "Huella KiCad"; font.pixelSize: 12; color: fgMuted }
                        ComboBox {
                            id: fpCombo
                            objectName: "fpCombo"
                            Layout.fillWidth: true; Layout.minimumWidth: 70; font.pixelSize: 12
                            Accessible.name: "Huella KiCad de " + schematicPanel.partId
                            model: ["(Sin huella explícita)"].concat(footprintRow.selectedFpOptions)
                            currentIndex: {
                                const cur = (bridge.instanceFootprints && bridge.instanceFootprints[schematicPanel.partId]) || ""
                                return footprintRow.selectedFpOptions.indexOf(cur) + 1
                            }
                            onActivated: idx => bridge.setInstanceFootprint(schematicPanel.partId, idx > 0 ? footprintRow.selectedFpOptions[idx - 1] : "")
                        }
                    }
                    Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: hairline }
                    Flow {
                        Layout.fillWidth: true; spacing: 5
                        HigButton { text: "KiCad"; Accessible.name: "Exportar esquema KiCad"; onClicked: kicadDlg.open() }
                        HigButton { text: "PCB"; Accessible.name: "Exportar placa KiCad"; onClicked: kicadPcbDlg.open() }
                        HigButton { text: "SVG"; Accessible.name: "Exportar esquema vectorial"; onClicked: svgDlg.open() }
                        HigButton { text: "SPICE"; Accessible.name: "Exportar circuito SPICE"; onClicked: spiceDlg.open() }
                        HigButton { text: "Informe"; onClicked: reportDlg.open() }
                    }
                    Label {
                        objectName: "kicadVerifyStatus"
                        visible: win.lastKicadVerifyMsg.length > 0
                        Layout.fillWidth: true; wrapMode: Text.Wrap
                        font.family: "Consolas"; font.pixelSize: 10; color: goodText
                        text: win.lastKicadVerifyMsg
                    }
                    RowLayout {
                        Layout.fillWidth: true; spacing: 5
                        Label { text: "Insertar IC/Potencia 3D:"; font.pixelSize: 11; color: fgMuted }
                        ComboBox {
                            id: extKindCombo
                            objectName: "extKindCombo"
                            Layout.fillWidth: true; font.pixelSize: 11
                            model: ["JFET", "IGBT", "TRIAC", "SCR", "REGULATOR", "OPAMP", "NE555", "LM3914", "GATE", "SHUNT", "TRAFO", "PV_PANEL"]
                        }
                        HigButton {
                            objectName: "btnInsertExtendedKind"
                            text: "+ Colocar"
                            onClicked: {
                                const k = extKindCombo.currentText
                                const idx = bridge.compsList.length + 1
                                const col = Math.min(56, 4 + (idx * 4) % 48)
                                const cid = k.slice(0, 2) + idx
                                const is2p = (k === "PV_PANEL" || k === "SHUNT")
                                bridge.upsertComponent(cid, k, "H:0:" + col, "H:2:" + col, 1.0, 0.0, 0.2, 0.5, cid,
                                                       is2p ? "" : ("H:4:" + col))
                                bridge.setSelectedCompId(cid)
                            }
                        }
                    }
                }
            }
        }
    }

    // Panel izquierdo: Arduino Uno Virtual (ATmega328P AVR) + Sensores y Acoplamiento Eléctrico MNA
    Rectangle {
        id: arduinoPanel
        z: 5
        visible: arduinoPanelOpen
        anchors.top: topBar.bottom
        anchors.bottom: statusPill.top
        anchors.left: parent.left
        anchors.margins: 10
        width: win.fitPanel(404)
        radius: 13
        color: bgCard
        border.color: hairline
        border.width: 1
        readonly property var ard: arduinoPanelOpen ? bridge.arduinoStateMap : ({})

        ScrollView {
            anchors.fill: parent; anchors.margins: 10; clip: true
            ColumnLayout {
                width: arduinoPanel.width - 28; spacing: 8

                RowLayout {
                    Layout.fillWidth: true
                    Label {
                        text: win.digitalSubTab === 0 ? "Arduino Uno (ATmega328P · I2C)"
                              : (win.digitalSubTab === 1 ? "CPU RISC-V (RV32IM · 5 etapas)" : "Verilog RTL & Ondas VCD")
                        font.pixelSize: 13; font.weight: Font.DemiBold; color: fgMain; Layout.fillWidth: true
                    }
                    HigButton {
                        objectName: "btnDetachDigital"
                        text: "Desacoplar"
                        onClicked: { win.detachedDigital = true; win.arduinoPanelOpen = false }
                    }
                    HigButton {
                        visible: win.digitalSubTab === 0
                        objectName: "unoCoupled"
                        text: bridge.arduinoCoupled ? "MNA ON" : (arduinoPanel.ard.couplingActive ? "MNA auto" : "MNA OFF")
                        active: bridge.arduinoCoupled
                        onClicked: bridge.setArduinoCoupled(!bridge.arduinoCoupled)
                    }
                }

                Rectangle {
                    Layout.fillWidth: true; height: 34; radius: 8
                    color: bgSub; border.color: hairline; border.width: 1
                    RowLayout {
                        anchors.fill: parent; anchors.margins: 3; spacing: 3
                        HigButton { id: unoTab; Layout.fillWidth: true; text: "Arduino Uno"; active: win.digitalSubTab === 0; onClicked: win.digitalSubTab = 0 }
                        HigButton { id: riscvTab; Layout.fillWidth: true; text: "RISC-V"; active: win.digitalSubTab === 1; onClicked: win.digitalSubTab = 1 }
                        HigButton { id: hdlTab; Layout.fillWidth: true; text: "HDL / VCD"; active: win.digitalSubTab === 2; onClicked: win.digitalSubTab = 2 }
                    }
                }

                Rectangle { Layout.fillWidth: true; height: 1; color: hairline }

                TecDigitalExtension {
                    id: digitalExtension
                    visible: win.arduinoPanelOpen && win.digitalSubTab !== 0
                    Layout.fillWidth: true
                    bridgeRef: bridge
                    subTab: win.digitalSubTab
                    darkTheme: win.darkTheme
                    bgCard: win.bgCard
                    bgSub: win.bgSub
                    hairline: win.hairline
                    fgMain: win.fgMain
                    fgMuted: win.fgMuted
                    accentBlue: win.accentBlue
                    accentText: win.accentText
                    goodText: win.goodText
                }

                ColumnLayout {
                    visible: win.digitalSubTab === 0
                    Layout.fillWidth: true; spacing: 8

                Flow {
                    Layout.fillWidth: true; spacing: 5
                    HigButton { objectName: "unoViewBoard"; text: "Ver placa"; active: activeView === "Arduino"; onClicked: setCameraView("Arduino", true) }
                    HigButton { objectName: "unoViewAssembly"; text: "Ver montaje"; active: activeView === "Montaje UNO"; onClicked: setCameraView("Montaje UNO", true) }
                    HigButton { objectName: "unoConnectPin"; text: "Conectar pin"; onClicked: { bridge.activeTool = "wire"; setCameraView("Protoboard", true) } }
                }
                Label {
                    Layout.fillWidth: true
                    visible: bridge.activeTool === "wire"; wrapMode: Text.Wrap
                    text: bridge.pendingHoleA ? "Vuelva a Ver placa y seleccione el pin de destino." : "Seleccione un orificio en la protoboard."
                    color: fgMuted
                }
                Rectangle {
                    Layout.fillWidth: true; Layout.preferredHeight: ardCtrlCol.implicitHeight + 14
                    radius: 10; color: bgSub; border.color: hairline; border.width: 1
                    ColumnLayout {
                        id: ardCtrlCol; anchors.fill: parent; anchors.margins: 7; spacing: 5
                        RowLayout {
                            Layout.fillWidth: true; spacing: 5
                            LabCombo {
                                id: ardSketchBox
                                Layout.fillWidth: true
                                objectName: "unoSketchBox"
                                // Read the built-in registry once; a simulation tick must not reset an open menu.
                                property var sketchIds: []
                                Component.onCompleted: sketchIds = (bridge.arduinoStateMap.builtinSketchIds || [])
                                    .filter(id => id !== "custom_hex" && id !== "custom_sketch")
                                model: sketchIds.map(id => id === "dl_p2_codigo_ino" ? "P2 · Código original" :
                                    id === "dl_p2_i2c_servos_l298n" ? "P2 · Extensión L298N" : id)
                                currentIndex: sketchIds.indexOf(arduinoPanel.ard.sketchId)
                                displayText: currentIndex < 0 ? String(arduinoPanel.ard.sketchId || "") : currentText
                                onActivated: function(index) {
                                    if (index >= 0 && index < sketchIds.length) bridge.arduinoSelectSketch(sketchIds[index])
                                }
                            }
                            HigButton {
                                objectName: "unoSketchStep"
                                text: arduinoPanel.ard.pendingAvrCycles > 0 ? "Cancelar" : "+0.1s"
                                onClicked: {
                                    if (arduinoPanel.ard.pendingAvrCycles > 0) {
                                        win.arduinoAutoRun = false
                                        bridge.arduinoCancelStep()
                                    } else bridge.arduinoStep(0.1)
                                }
                            }
                            HigButton { text: win.arduinoAutoRun ? "Pausa" : "Run"; active: win.arduinoAutoRun; onClicked: win.arduinoAutoRun = !win.arduinoAutoRun }
                            HigButton { text: "Reset"; onClicked: { win.arduinoAutoRun = false; bridge.arduinoReset() } }
                        }
                        // LCD 16x2 simulado
                        Rectangle {
                            Layout.fillWidth: true; Layout.preferredHeight: 50; radius: 6
                            color: "#1B3B1E"; border.color: "#3F7A44"; border.width: 1
                            Column {
                                anchors.centerIn: parent; spacing: 2
                                Label {
                                    text: (arduinoPanel.ard.actuators && arduinoPanel.ard.actuators.lcdLine0) ? win.cleanUiText(arduinoPanel.ard.actuators.lcdLine0) : "LAB EL-2110 UNO "
                                    font.family: "Consolas"; font.pixelSize: 12; font.bold: true; color: "#A9F77F"
                                }
                                Label {
                                    text: (arduinoPanel.ard.actuators && arduinoPanel.ard.actuators.lcdLine1) ? arduinoPanel.ard.actuators.lcdLine1 : "ATmega328P READY"
                                    font.family: "Consolas"; font.pixelSize: 12; font.bold: true; color: "#A9F77F"
                                }
                            }
                        }
                        Label {
                            text: {
                                const elapsed = "t=" + Number(arduinoPanel.ard.simTimeSec || 0).toFixed(2) + "s"
                                if (arduinoPanel.ard.sketchId === "custom_hex") {
                                    const sample = arduinoPanel.ard
                                    const clock = Number(sample.clockHz)
                                    const pendingMs = Math.ceil(1000 * Number(sample.pendingAvrCycles || 0) / clock)
                                    return "AVR " + (Number(sample.avr.cycles) / clock).toFixed(6) + " s" +
                                        (sample.avr.halted ? " · detenido" : pendingMs ? " · " + pendingMs + " ms pendientes" : "")
                                }
                                if (unoBench.courseP2) return elapsed + " · D10 digital · D7/D2/D0 entradas"
                                if (unoBench.processControl) return elapsed + " · D10 PWM · D7/D2 dirección"
                                const a = arduinoPanel.ard.actuators || ({})
                                return elapsed + " · Servo=" + Number(a.servoAngleDeg ?? 90).toFixed(0) +
                                    "° · Buzzer=" + (a.buzzerOn ? Number(a.buzzerFreqHz).toFixed(0) + "Hz" : "OFF")
                            }
                            font.family: "Consolas"; font.pixelSize: 11; color: fgMuted
                        }
                    }
                }

                // Sensores virtuales acoplados
                Rectangle {
                    Layout.fillWidth: true; Layout.preferredHeight: ardSensCol.implicitHeight + 14
                    radius: 10; color: bgSub; border.color: hairline; border.width: 1
                    ColumnLayout {
                        id: ardSensCol; anchors.fill: parent; anchors.margins: 7; spacing: 4
                        Label { text: "Sensores Virtuales (HC-SR04 · NTC · LDR · A0)"; font.pixelSize: 11; font.weight: Font.DemiBold; color: fgMain }
                        RowLayout {
                            Layout.fillWidth: true
                            Label { text: "HC-SR04:"; font.pixelSize: 11; color: fgMuted; Layout.preferredWidth: 56 }
                            Slider {
                                id: sDist; Layout.fillWidth: true; from: 2; to: 200; stepSize: 1
                                value: (arduinoPanel.ard.sensors && arduinoPanel.ard.sensors.distanceCm !== undefined) ? arduinoPanel.ard.sensors.distanceCm : 35
                                onMoved: bridge.arduinoSetSensors(value, sTemp.value, sLux.value, -1)
                            }
                            Label { text: sDist.value.toFixed(0) + "cm"; font.family: "Consolas"; font.pixelSize: 11; color: fgMain; Layout.preferredWidth: 42 }
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            Label { text: "NTC °C:"; font.pixelSize: 11; color: fgMuted; Layout.preferredWidth: 56 }
                            Slider {
                                id: sTemp; Layout.fillWidth: true; from: 0; to: 80; stepSize: 1
                                value: (arduinoPanel.ard.sensors && arduinoPanel.ard.sensors.ambientTempC !== undefined) ? arduinoPanel.ard.sensors.ambientTempC : 25
                                onMoved: bridge.arduinoSetSensors(sDist.value, value, sLux.value, -1)
                            }
                            Label { text: sTemp.value.toFixed(0) + "°C"; font.family: "Consolas"; font.pixelSize: 11; color: fgMain; Layout.preferredWidth: 42 }
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            Label { text: "LDR lux:"; font.pixelSize: 11; color: fgMuted; Layout.preferredWidth: 56 }
                            Slider {
                                id: sLux; Layout.fillWidth: true; from: 1; to: 2000; stepSize: 10
                                value: (arduinoPanel.ard.sensors && arduinoPanel.ard.sensors.lightLux !== undefined) ? arduinoPanel.ard.sensors.lightLux : 500
                                onMoved: bridge.arduinoSetSensors(sDist.value, sTemp.value, value, -1)
                            }
                            Label { text: sLux.value.toFixed(0) + "lx"; font.family: "Consolas"; font.pixelSize: 11; color: fgMain; Layout.preferredWidth: 42 }
                        }
                    }
                }

                // Pines D0..D13 y A0..A5
                Rectangle {
                    Layout.fillWidth: true; Layout.preferredHeight: ardPinCol.implicitHeight + 14
                    radius: 10; color: bgSub; border.color: hairline; border.width: 1
                    ColumnLayout {
                        id: ardPinCol; anchors.fill: parent; anchors.margins: 7; spacing: 4
                        Label { text: "Pines Eléctricos (ARD:D0..A5 · 25Ω OUT / 40mA max)"; font.pixelSize: 11; font.weight: Font.DemiBold; color: fgMain }
                        Flow {
                            Layout.fillWidth: true; spacing: 4
                            Repeater {
                                model: arduinoPanelOpen ? (arduinoPanel.ard.pins || []) : []
                                delegate: Rectangle {
                                    width: 68; height: 22; radius: 5
                                    readonly property real displayV: (modelData.measuredVoltage !== undefined && Number.isFinite(Number(modelData.measuredVoltage)))
                                        ? Number(modelData.measuredVoltage)
                                        : Number(modelData.theveninV || 0)
                                    color: modelData.overcurrentFault ? "#C82424"
                                         : (displayV > 2.5 ? Qt.rgba(0.18, 0.82, 0.34, 0.25) : bgCard)
                                    border.color: modelData.overcurrentFault ? "#FF453A" : hairline; border.width: 1
                                    Label {
                                        anchors.centerIn: parent
                                        text: modelData.name + " " + parent.displayV.toFixed(1) + "V"
                                        font.family: "Consolas"; font.pixelSize: 10; color: fgMain
                                    }
                                }
                            }
                        }
                    }
                }

                // Monitor Serial + Controles de Baudios/Timestamp/Autoscroll/Limpiar + Depurador AVR
                RowLayout {
                    id: serialCtrlRow
                    property int baudRate: 9600
                    property bool showTimestamp: false
                    property bool autoScroll: true
                    Layout.fillWidth: true; spacing: 4
                    ComboBox {
                        objectName: "unoSerialBaud"
                        implicitWidth: 88; font.pixelSize: 10
                        model: [9600, 19200, 38400, 57600, 115200]
                        onActivated: idx => serialCtrlRow.baudRate = Number(model[idx])
                    }
                    HigButton {
                        objectName: "unoSerialTs"
                        text: "Hora"
                        active: serialCtrlRow.showTimestamp
                        onClicked: serialCtrlRow.showTimestamp = !serialCtrlRow.showTimestamp
                    }
                    HigButton {
                        objectName: "unoSerialAuto"
                        text: "Auto"
                        active: serialCtrlRow.autoScroll
                        onClicked: serialCtrlRow.autoScroll = !serialCtrlRow.autoScroll
                    }
                    HigButton {
                        objectName: "unoSerialClear"
                        text: "Limpiar"
                        onClicked: bridge.arduinoClearSerial()
                    }
                }
                Rectangle {
                    Layout.fillWidth: true; Layout.preferredHeight: 115
                    radius: 10; color: "#0C1016"; border.color: hairline; border.width: 1
                    ScrollView {
                        id: serialScroll
                        anchors.fill: parent; anchors.margins: 6; clip: true
                        Label {
                            width: 360; wrapMode: Text.Wrap
                            text: {
                                const raw = (arduinoPanel.ard.actuators && arduinoPanel.ard.actuators.serialLog) ? arduinoPanel.ard.actuators.serialLog : ""
                                if (!raw.length) return "(Monitor Serial UART0 " + serialCtrlRow.baudRate + " baud vacío)"
                                if (!serialCtrlRow.showTimestamp) return raw
                                const ts = "[" + Number(arduinoPanel.ard.simTimeSec || 0).toFixed(3) + "s] "
                                return raw.split("\n").map(l => l.length ? (ts + l) : "").join("\n")
                            }
                            onTextChanged: if (serialCtrlRow.autoScroll && serialScroll.contentItem) serialScroll.contentItem.contentY = Math.max(0, height - serialScroll.height)
                            font.family: "Consolas"; font.pixelSize: 11; color: "#8BE9FD"
                        }
                    }
                }
                RowLayout {
                    Layout.fillWidth: true; spacing: 5
                    TextField {
                        id: uartTxField
                        objectName: "unoUartTx"
                        Layout.fillWidth: true; implicitHeight: 28
                        font.family: "Consolas"; font.pixelSize: 11; color: fgMain
                        placeholderText: "Enviar comando por Serial UART0…"
                        onAccepted: {
                            if (text.length > 0) {
                                bridge.arduinoSendUartRx(text + "\n")
                                text = ""
                            }
                        }
                    }
                    HigButton {
                        text: "Enviar TX"
                        enabled: uartTxField.text.length > 0
                        onClicked: uartTxField.accepted()
                    }
                }
                Rectangle {
                    id: ardIdeCard
                    property bool ideOpen: false
                    property string ideFeedback: ""
                    Layout.fillWidth: true; Layout.preferredHeight: ardIdeCol.implicitHeight + 14
                    radius: 10; color: bgSub; border.color: hairline; border.width: 1
                    ColumnLayout {
                        id: ardIdeCol; anchors.fill: parent; anchors.margins: 7; spacing: 5
                        RowLayout {
                            Layout.fillWidth: true; spacing: 5
                            Label { text: "Editor Sketch / Firmware AVR"; font.pixelSize: 11; font.weight: Font.DemiBold; color: fgMain; Layout.fillWidth: true }
                            HigButton { text: ardIdeCard.ideOpen ? "Ocultar" : "Código"; active: ardIdeCard.ideOpen; onClicked: ardIdeCard.ideOpen = !ardIdeCard.ideOpen }
                            HigButton { objectName: "unoLoadHexBtn"; text: "Cargar .hex"; onClicked: hexDlg.open() }
                        }
                        ScrollView {
                            visible: ardIdeCard.ideOpen
                            Layout.fillWidth: true; Layout.preferredHeight: 115; clip: true
                            TextArea {
                                id: ardCodeArea
                                font.family: "Consolas"; font.pixelSize: 11; color: fgMain
                                text: "void setup() {\n  pinMode(13, OUTPUT);\n  Serial.begin(9600);\n  Serial.println(\"UNO listo\");\n}\nvoid loop() {\n  digitalWrite(13, HIGH);\n  delay(250);\n  digitalWrite(13, LOW);\n  delay(250);\n}\n"
                                background: Rectangle { radius: 6; color: darkTheme ? "#101925" : "#FFFFFF"; border.color: hairline }
                            }
                        }
                        RowLayout {
                            visible: ardIdeCard.ideOpen
                            Layout.fillWidth: true; spacing: 5
                            HigButton {
                                text: "Cargar Sketch"; active: true
                                onClicked: {
                                    const res = bridge.arduinoLoadSketch(ardCodeArea.text)
                                    ardIdeCard.ideFeedback = res.ok ? "Sketch cargado correctamente" : ("Error: " + (res.error || "sintaxis"))
                                    if (!res.ok && res.error) {
                                        const m = /(?:line|l[íi]nea)\s*(\d+)/i.exec(res.error)
                                        if (m) {
                                            const ln = Math.max(1, Number(m[1]))
                                            const lines = ardCodeArea.text.split("\n")
                                            let off = 0
                                            for (let i = 0; i < Math.min(ln - 1, lines.length); ++i) off += lines[i].length + 1
                                            const endOff = off + (lines[ln - 1] ? lines[ln - 1].length : 0)
                                            ardCodeArea.select(off, endOff)
                                        }
                                    }
                                }
                            }
                            Label {
                                Layout.fillWidth: true; elide: Text.ElideRight
                                font.family: "Consolas"; font.pixelSize: 10
                                color: ardIdeCard.ideFeedback.startsWith("Error") ? alertText : goodText
                                text: ardIdeCard.ideFeedback
                            }
                        }
                        // Depurador paso a paso AVR (breakpoints por PC, registros R0..R31 y vista SRAM)
                        ColumnLayout {
                            id: ardDebugBox
                            objectName: "arduinoDebuggerBox"
                            property var dbg: ({})
                            Layout.fillWidth: true; spacing: 4
                            RowLayout {
                                Layout.fillWidth: true; spacing: 4
                                HigButton {
                                    objectName: "unoStepInstrBtn"
                                    text: "Paso AVR"
                                    onClicked: ardDebugBox.dbg = bridge.arduinoStepInstruction()
                                }
                                TextField {
                                    id: avrBpField
                                    objectName: "unoBpPcField"
                                    implicitWidth: 72; implicitHeight: 26
                                    font.family: "Consolas"; font.pixelSize: 10; color: fgMain
                                    placeholderText: "PC (hex)"
                                }
                                HigButton {
                                    objectName: "unoToggleBpBtn"
                                    text: "+/- BP"
                                    onClicked: {
                                        const raw = avrBpField.text.trim()
                                        const pcVal = raw.startsWith("0x") || raw.startsWith("0X") ? parseInt(raw, 16) : parseInt(raw, 10)
                                        if (Number.isFinite(pcVal) && pcVal >= 0) ardDebugBox.dbg = bridge.arduinoToggleBreakpoint(pcVal)
                                    }
                                }
                                HigButton {
                                    objectName: "unoClearBpBtn"
                                    text: "Limpiar BP"
                                    onClicked: ardDebugBox.dbg = bridge.arduinoClearBreakpoints()
                                }
                            }
                            Label {
                                objectName: "unoDebugRegsLabel"
                                visible: ardDebugBox.dbg && ardDebugBox.dbg.pc !== undefined
                                Layout.fillWidth: true; wrapMode: Text.Wrap
                                font.family: "Consolas"; font.pixelSize: 10; color: fgMuted
                                text: {
                                    const d = ardDebugBox.dbg || {}
                                    if (d.pc === undefined) return ""
                                    const regs = (d.regs || []).slice(0, 8).map((v, i) => "r" + i + "=" + v).join(" ")
                                    const bps = (d.breakpoints || []).map(b => "0x" + Number(b).toString(16)).join(",")
                                    return "PC=0x" + Number(d.pc).toString(16) + " SP=0x" + Number(d.sp || 0).toString(16) +
                                           " SREG=0x" + Number(d.sreg || 0).toString(16) +
                                           (d.hitBreakpoint ? " [BREAK]" : "") +
                                           (bps.length ? (" · BP[" + bps + "]") : "") + "\n" + regs
                                }
                            }
                        }
                    }
                }
                }
            }
        }
    }

    // Panel lateral compacto (colapsable para vista limpia sin tapar GPE-2323)
    Rectangle {
        id: rightPanel
        z: 2
        visible: win.showInspector
        anchors.top: topBar.bottom
        anchors.bottom: statusPill.top
        anchors.right: parent.right
        anchors.margins: 10
        width: Math.min(win.rightSize, Math.max(334, win.width * .44))
        radius: 13
        color: bgCard
        border.color: hairline
        border.width: 1

        ScrollView {
            anchors.fill: parent
            anchors.margins: 10
            clip: true

            id: inspectorScroll
            Connections {
                target: win
                function onActiveViewChanged() { inspectorScroll.contentItem.contentY = 0 }
                function onShowAllControlsChanged() { inspectorScroll.contentItem.contentY = 0 }
            }
            ColumnLayout {
                width: rightPanel.width - 28
                spacing: 10

                RowLayout {
                    Layout.fillWidth: true; spacing: 6
                    Label {
                        Layout.fillWidth: true; color: fgMain
                        text: showAllControls ? "Todos los controles" : activeView === "Mesa" ? "Banco de trabajo" : activeView
                        font.pixelSize: 16; font.weight: Font.DemiBold
                    }
                    HigButton {
                        text: showAllControls ? "Por equipo" : "Ver todos"
                        active: showAllControls
                        onClicked: showAllControls = !showAllControls
                    }
                }
                Label {
                    visible: !showAllControls && activeView === "Mesa"
                    Layout.fillWidth: true; wrapMode: Text.Wrap; color: fgMuted
                    text: "Seleccione un instrumento para verlo de cerca y ajustar sus controles."
                }
                Repeater {
                    model: !showAllControls && activeView === "Mesa" ? [
                        { camera: "GDS-1202B", title: "Osciloscopio" },
                        { camera: "GDM-8341", title: "Multímetro" },
                        { camera: "GPE-2323", title: "Fuente" },
                        { camera: "Hantek", title: "Generador" },
                        { camera: "Protoboard", title: "Montaje" }
                    ] : []
                    delegate: Rectangle {
                        id: instrumentCard
                        readonly property string reading: {
                            switch (modelData.camera) {
                            case "GDS-1202B": return !bridge.gdsPower ? "Apagado" : bridge.probe1 === "off" ? "CH1 sin sonda" : "CH1 · " + bridge.probe1
                            case "GDM-8341": return bridge.dmmText
                            case "GPE-2323": return !bridge.psuPower ? "Apagada" : !bridge.psuOn ? "Salida inactiva" : "CH1 · " + bridge.psuVout.toFixed(2) + " V"
                            case "Hantek": return !bridge.hanPower ? "Apagado" : !bridge.genOn ? "Salida inactiva" : bridge.genFreq.toPrecision(4) + " Hz"
                            default: return bridge.compsList.length + " componentes"
                            }
                        }
                        Layout.fillWidth: true; implicitHeight: 56; radius: 8
                        color: cardHover.containsMouse ? (darkTheme ? "#304B64" : "#DDEEF7") : bgSub
                        border.color: activeFocus ? accentText : hairline
                        activeFocusOnTab: true
                        Accessible.role: Accessible.Button
                        Accessible.name: modelData.title + " " + modelData.camera + ", " + reading
                        Accessible.onPressAction: setCameraView(modelData.camera, false)
                        Keys.onReturnPressed: setCameraView(modelData.camera, false)
                        Keys.onSpacePressed: setCameraView(modelData.camera, false)
                        RowLayout {
                            anchors.fill: parent; anchors.margins: 9
                            Column {
                                spacing: 1
                                Label { text: modelData.title; color: fgMain; font.pixelSize: 13; font.weight: Font.DemiBold }
                                Label { text: modelData.camera; color: fgMuted; font.pixelSize: 11 }
                            }
                            Label {
                                Layout.fillWidth: true; elide: Text.ElideRight
                                text: instrumentCard.reading; font.family: "Consolas"; font.pixelSize: 12
                                horizontalAlignment: Text.AlignRight; color: accentText
                            }
                            Label { text: "›"; color: accentText; font.pixelSize: 19 }
                        }
                        MouseArea { id: cardHover; anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor; onClicked: setCameraView(modelData.camera, false) }
                    }
                }
                Label {
                    visible: activeView === "Arduino" && !showAllControls
                    text: "Los controles de la placa y el monitor serie están en el panel Arduino."
                    color: fgMuted; Layout.fillWidth: true; wrapMode: Text.Wrap
                }

                // 0. Motor eléctrico (MNA nativo / ngspice-47 / Cotejo <1%)
                Rectangle {
                    Layout.fillWidth: true
                    visible: showAllControls || activeView === "Mesa" || activeView === "Arduino"
                    implicitHeight: solverCol.implicitHeight + 16
                    radius: 10; color: bgSub; border.color: hairline; border.width: 1
                    ColumnLayout {
                        id: solverCol
                        anchors.fill: parent; anchors.margins: 8; spacing: 5
                        Label {
                            text: bridge.ngspiceAvailable
                                ? ("Motor Eléctrico (" + bridge.ngspiceVersion + " + MNA)")
                                : "Motor Eléctrico (MNA nativo)"
                            font.pixelSize: 12; font.weight: Font.DemiBold; color: fgMain
                        }
                        Flow {
                            Layout.fillWidth: true; spacing: 5
                            HigButton { text: "MNA"; active: bridge.solverBackend === "mna"; onClicked: bridge.setSolverBackend("mna") }
                            HigButton { text: bridge.ngspiceAvailable ? bridge.ngspiceVersion : "ngspice"; active: bridge.solverBackend === "ngspice"; onClicked: bridge.setSolverBackend("ngspice") }
                            HigButton { text: "Cotejo <1%"; active: bridge.solverBackend === "crosscheck"; onClicked: bridge.setSolverBackend("crosscheck") }
                            HigButton { text: "SPICE .cir"; onClicked: spiceDlg.open(); ToolTip.visible: hovered; ToolTip.text: "Exporta netlist SPICE estándar (.cir, verificada en ngspice-47 -b)" }
                            HigButton { text: "KiCad .sch"; onClicked: kicadDlg.open(); ToolTip.visible: hovered; ToolTip.text: "Exporta esquemático real KiCad 10 (.kicad_sch)" }
                        }
                        Label {
                            Layout.fillWidth: true; wrapMode: Text.Wrap
                            text: bridge.crosscheckSummary
                            font.family: "Consolas"; font.pixelSize: 10
                            color: bridge.solverBackend === "crosscheck" ? (bridge.crosscheckWithin1Pct ? "#30D158" : "#FF9F0A") : fgMuted
                        }
                    }
                }

                // 1. GDS-1202B (H01 + H07)
                Rectangle {
                    Layout.fillWidth: true
                    visible: showAllControls || activeView === "GDS-1202B"
                    implicitHeight: gdsCol.implicitHeight + 16
                    radius: 10; color: bgSub; border.color: hairline; border.width: 1
                    ColumnLayout {
                        id: gdsCol
                        anchors.fill: parent; anchors.margins: 8; spacing: 5
                        Label { text: "Osciloscopio GW Instek GDS-1202B"; font.pixelSize: 12; font.weight: Font.DemiBold; color: fgMain }
                        Rectangle {
                            Layout.fillWidth: true
                            implicitHeight: fwRow.implicitHeight + 10
                            radius: 7
                            color: bridge.firmwareLive ? Qt.rgba(0.12, 0.54, 0.30, 0.22) : bgCard
                            border.color: bridge.firmwareLive ? "#30D158" : hairline
                            border.width: 1
                            ColumnLayout {
                                id: fwRow
                                anchors.fill: parent; anchors.margins: 5; spacing: 4
                                RowLayout {
                                    Layout.fillWidth: true; spacing: 6
                                    Rectangle {
                                        implicitWidth: 8; implicitHeight: 8; radius: 4
                                        color: bridge.firmwareLive ? "#30D158"
                                             : (bridge.firmwareState === "booting" || bridge.firmwareState === "starting" || bridge.firmwareState === "connecting" ? "#FF9F0A"
                                             : (bridge.firmwareState === "error" ? "#FF453A" : fgMuted))
                                    }
                                    Label {
                                        text: bridge.firmwareLive
                                            ? "GDS-1202B Firmware VM (externo)"
                                            : (bridge.firmwareState === "booting" || bridge.firmwareState === "starting" || bridge.firmwareState === "connecting"
                                                ? ("Firmware VM: " + bridge.firmwareState + "…")
                                                : "VM QEMU inactiva")
                                        font.pixelSize: 11; font.weight: Font.DemiBold
                                        color: bridge.firmwareLive ? goodText : fgMain
                                        Layout.fillWidth: true; elide: Text.ElideRight
                                    }
                                    HigButton {
                                        objectName: "btnGdsLanguageToggle"
                                        text: bridge.gdsLanguage === "SPANISH" ? "Menú: ES" : "Menu: EN"
                                        active: bridge.gdsLanguage === "SPANISH"
                                        onClicked: bridge.setGdsLanguage(bridge.gdsLanguage === "SPANISH" ? "ENGLISH" : "SPANISH")
                                    }
                                    HigButton {
                                        objectName: "btnGdsFirmwareToggle"
                                        text: (bridge.firmwareConnected || bridge.firmwareState === "starting" || bridge.firmwareState === "connecting") ? "Detener VM" : "FW Real"
                                        active: bridge.firmwareLive
                                        onClicked: {
                                            if (bridge.firmwareConnected || bridge.firmwareState === "starting" || bridge.firmwareState === "connecting") {
                                                bridge.stopFirmwareVm(true)
                                            } else {
                                                bridge.startFirmwareVm(18430)
                                            }
                                        }
                                    }
                                }
                                Label {
                                    visible: bridge.firmwareLive || bridge.firmwareError.length > 0
                                    text: bridge.firmwareLive
                                        ? ("800×480 RGB vivo · " + bridge.firmwareFps.toFixed(1) + " FPS · botones/perillas 3D + ngspice en vivo")
                                        : bridge.firmwareError
                                    font.family: "Consolas"; font.pixelSize: 9
                                    color: bridge.firmwareLive ? fgMuted : "#FF453A"
                                    wrapMode: Text.Wrap; Layout.fillWidth: true
                                }
                            }
                        }
                        Flow {
                            Layout.fillWidth: true; spacing: 5
                            HigButton { text: "Off"; active: bridge.probe1 === "off"; onClicked: bridge.setProbe("off") }
                            HigButton { text: "BNC(14pF)"; active: bridge.probe1 === "bnc"; onClicked: bridge.setProbe("bnc") }
                            HigButton { text: "1×"; active: bridge.probe1 === "1x"; onClicked: bridge.setProbe("1x") }
                            HigButton { objectName: "drawerProbe10"; text: "10×"; active: bridge.probe1 === "10x"; onClicked: bridge.setProbe("10x") }
                        }
                        Flow {
                            Layout.fillWidth: true; spacing: 5
                            HigButton { text: "Scr 1×"; active: bridge.screenAttn1 === 1; onClicked: bridge.setScreenAttn(1) }
                            HigButton { text: "Scr 10×"; active: bridge.screenAttn1 === 10; onClicked: bridge.setScreenAttn(10) }
                            HigButton { text: "Autoset"; onClicked: bridge.toggleScopeFlag("autoset") }
                            HigButton { text: bridge.scopeRun ? "Stop" : "Run"; active: !bridge.scopeRun; onClicked: bridge.toggleScopeFlag("run") }
                            HigButton { text: "Single"; onClicked: bridge.toggleScopeFlag("single") }
                        }
                        Flow {
                            Layout.fillWidth: true; spacing: 5
                            HigButton { text: "CH1"; active: bridge.gdsActiveChannel === 1; onClicked: bridge.setGdsActiveChannel(1) }
                            HigButton { text: "CH2"; active: bridge.gdsActiveChannel === 2; onClicked: bridge.setGdsActiveChannel(2) }
                            HigButton { text: ["DC","AC","GND"][bridge.gdsActiveChannel === 2 ? bridge.coupling2 : bridge.coupling1]; onClicked: bridge.gdsActiveChannel === 2 ? bridge.cycleScopeCoupling2() : bridge.cycleScopeCoupling() }
                            HigButton { text: "Inv"; active: bridge.gdsActiveChannel === 2 ? bridge.invert2 : bridge.invert1; onClicked: bridge.gdsActiveChannel === 2 ? bridge.toggleScopeInvert2() : bridge.toggleScopeFlag("invert") }
                            HigButton { text: "20MHz"; active: bridge.bwLimit; onClicked: bridge.toggleScopeFlag("bw") }
                            HigButton { text: "FFT"; active: bridge.fftOn; onClicked: bridge.toggleScopeFlag("fft") }
                            HigButton { text: "XY"; active: bridge.scopeXyMode; onClicked: bridge.setScopeXyMode(!bridge.scopeXyMode) }
                            HigButton {
                                text: ["Math OFF", "CH1-CH2", "CH1+CH2", "CH1×CH2", "CH1÷CH2"][bridge.scopeMathMode]
                                active: bridge.scopeMathMode > 0
                                onClicked: bridge.setScopeMathMode((bridge.scopeMathMode + 1) % 5)
                            }
                            HigButton {
                                text: ["Sample", "Peak", "Avg", "HiRes"][bridge.scopeAcqMode]
                                active: bridge.scopeAcqMode > 0
                                onClicked: bridge.setScopeAcqMode((bridge.scopeAcqMode + 1) % 4)
                            }
                            HigButton { text: "Cursores"; active: bridge.cursorsOn; onClicked: bridge.toggleScopeFlag("cursors") }
                            HigButton {
                                id: openScopeInterval
                                objectName: "openScopeInterval"
                                text: "Medir intervalo"
                                onClicked: scopeIntervalPanel.present(openScopeInterval)
                            }
                            HigButton { text: "Menú"; active: bridge.measureMenu; onClicked: bridge.toggleScopeFlag("menu") }
                            HigButton { text: "Utility"; active: bridge.gdsActiveRoot === "utility"; onClicked: bridge.activateControl("GDS_BTN_UTILITY", 1) }
                            HigButton { text: "Display"; active: bridge.gdsActiveRoot === "display"; onClicked: bridge.activateControl("GDS_BTN_DISPLAY", 1) }
                            HigButton { text: "Save/Rcl"; active: bridge.gdsActiveRoot === "save_recall"; onClicked: bridge.activateControl("GDS_BTN_SAVE_RECALL", 1) }
                            HigButton { text: "Zoom"; active: bridge.gdsActiveRoot === "zoom"; onClicked: bridge.activateControl("GDS_BTN_ZOOM", 1) }
                            HigButton { text: "Play"; onClicked: bridge.activateControl("GDS_BTN_PLAY_PAUSE", 1) }
                            HigButton { text: "Ref"; active: bridge.gdsActiveRoot === "ref"; onClicked: bridge.activateControl("GDS_BTN_REF", 1) }
                            HigButton {
                                objectName: "btnSaveScopeRef"
                                text: bridge.scopeRef1Active ? "Act. R1" : "Guardar R1"
                                active: bridge.scopeRef1Active
                                onClicked: bridge.saveScopeReference(1, bridge.scopeRefDefaultChannel(), "")
                            }
                            HigButton {
                                objectName: "btnClearScopeRef"
                                visible: bridge.scopeRef1Active || bridge.scopeRef2Active || bridge.scopeRef3Active || bridge.scopeRef4Active
                                text: "Limpiar Ref"
                                onClicked: bridge.clearScopeReference(0)
                            }
                            HigButton { text: "Bus"; active: bridge.gdsActiveRoot === "bus"; onClicked: bridge.activateControl("GDS_BTN_BUS", 1) }
                            HigButton { text: "APP"; active: bridge.gdsActiveRoot === "app"; onClicked: bridge.activateControl("GDS_BTN_FFT", 1) }
                            HigButton { text: "Help"; active: bridge.gdsActiveRoot === "help"; onClicked: bridge.activateControl("GDS_BTN_HELP", 1) }
                            HigButton { text: "Hardcopy"; onClicked: bridge.activateControl("GDS_BTN_HARDCOPY", 1) }
                            HigButton { text: "CAL 2V"; active: bridge.gdsProbeCompConnected; onClicked: bridge.activateControl("GDS_TERM_PROBE_COMP", 1) }
                            HigButton { text: "Aislado"; active: bridge.scopeEarthIsolated; onClicked: bridge.setScopeEarthIsolated(!bridge.scopeEarthIsolated) }
                            HigButton { text: bridge.gdsPower ? "Power ON" : "Power OFF"; active: bridge.gdsPower; onClicked: bridge.activateControl("GDS_BTN_POWER", 1) }
                            HigButton { text: "CSV"; onClicked: csvDlg.open() }
                            HigButton { text: "PNG"; onClicked: pngDlg.open() }
                        }
                        RowLayout {
                            Layout.fillWidth: true; spacing: 5
                            Label { text: "Color traza:"; color: themeInkDim; font.pixelSize: 10 }
                            Repeater {
                                model: [
                                    { ch: 1, tag: "CH1", cols: ["#ffe050", "#45f59b", "#ff7a45", "#ffffff"] },
                                    { ch: 2, tag: "CH2", cols: ["#62d3ff", "#ff82d6", "#a6ff4d", "#ffae42"] }
                                ]
                                delegate: Row {
                                    required property var modelData
                                    spacing: 3
                                    Label {
                                        text: modelData.tag
                                        color: modelData.ch === 1 ? bridge.scopeCh1Color : bridge.scopeCh2Color
                                        font.pixelSize: 10; font.bold: true; anchors.verticalCenter: parent.verticalCenter
                                    }
                                    Repeater {
                                        model: modelData.cols
                                        delegate: Rectangle {
                                            required property string modelData
                                            readonly property int chNum: parent.parent.modelData.ch
                                            readonly property bool selected: (chNum === 1 ? bridge.scopeCh1Color : bridge.scopeCh2Color).toLowerCase() === modelData.toLowerCase()
                                            width: 13; height: 13; radius: 7
                                            color: modelData
                                            border.width: selected ? 2 : 1
                                            border.color: selected ? "#ffffff" : "#3a4b5c"
                                            MouseArea {
                                                anchors.fill: parent
                                                cursorShape: Qt.PointingHandCursor
                                                onClicked: bridge.scopeSetTraceColor(chNum, modelData)
                                            }
                                        }
                                    }
                                }
                            }
                        }
                        Label {
                            visible: bridge.scopeRefCompareSummary.length > 0
                            Layout.fillWidth: true
                            text: bridge.scopeRefCompareSummary
                            color: "#dceaff"
                            font.pixelSize: 11
                            font.family: "Consolas"
                            wrapMode: Text.Wrap
                        }
                        RowLayout {
                            visible: bridge.cursorsOn
                            Layout.fillWidth: true; spacing: 6
                            LabCombo {
                                objectName: "scopeCursorTrace"
                                Layout.preferredWidth: 92
                                model: ["CH1", "CH2", "MATH"]
                                currentIndex: model.indexOf(bridge.scopeCursorSource)
                                displayText: "Y: " + bridge.scopeCursorSource
                                onActivated: bridge.setScopeCursorY(model[currentIndex], bridge.scopeCursorY1, bridge.scopeCursorY2)
                            }
                            Label { text: "Y1"; color: "#9af5ce" }
                            Slider {
                                Layout.fillWidth: true
                                objectName: "scopeCursorY1"
                                from: -4; to: 4; stepSize: 0.01; value: bridge.scopeCursorY1
                                onMoved: bridge.setScopeCursorY(bridge.scopeCursorSource, value, bridge.scopeCursorY2)
                            }
                            Label { text: "Y2"; color: "#9af5ce" }
                            Slider {
                                Layout.fillWidth: true
                                objectName: "scopeCursorY2"
                                from: -4; to: 4; stepSize: 0.01; value: bridge.scopeCursorY2
                                onMoved: bridge.setScopeCursorY(bridge.scopeCursorSource, bridge.scopeCursorY1, value)
                            }
                        }
                        RowLayout {
                            Layout.fillWidth: true; spacing: 6
                            LabCombo {
                                Layout.fillWidth: true
                                displayText: (bridge.vdiv1 < 1 ? Number((bridge.vdiv1 * 1000).toPrecision(4)) + " mV" : bridge.vdiv1 + " V") + "/div"
                                model: [0.005, 0.01, 0.02, 0.05, 0.1, 0.2, 0.5, 1.0, 2.0, 5.0, 10.0]
                                currentIndex: Math.max(0, model.indexOf(bridge.vdiv1))
                                onActivated: bridge.setScopeVdiv(Number(model[currentIndex]))
                            }
                            LabCombo {
                                Layout.fillWidth: true
                                displayText: (bridge.sdiv < .001 ? Number((bridge.sdiv * 1e6).toPrecision(4)) + " µs"
                                            : bridge.sdiv < 1 ? Number((bridge.sdiv * 1000).toPrecision(4)) + " ms" : bridge.sdiv + " s") + "/div"
                                model: [1e-6, 2e-6, 5e-6, 1e-5, 2e-5, 5e-5, 1e-4, 2e-4, 5e-4, 1e-3, 2e-3, 5e-3, 0.01, 0.02, 0.05, 0.1, 0.2, 0.5, 1.0]
                                currentIndex: Math.max(0, model.indexOf(bridge.sdiv))
                                onActivated: bridge.setScopeSdiv(Number(model[currentIndex]))
                            }
                        }
                        Label {
                            text: bridge.scopeRecordLength + " puntos · " + (bridge.scopeSampleRateHz >= 1e6
                                  ? Number((bridge.scopeSampleRateHz / 1e6).toPrecision(4)) + " MS/s"
                                  : bridge.scopeSampleRateHz >= 1e3 ? Number((bridge.scopeSampleRateHz / 1e3).toPrecision(4)) + " kS/s"
                                  : bridge.scopeSampleRateHz.toFixed(0) + " S/s")
                            font.pixelSize: 12; color: fgMuted
                        }
                        Label {
                            text: bridge.ch1Connected
                                ? ("CH1 DC · entrada: " + bridge.ch1Dc.toFixed(4) + " V · pantalla: " + bridge.ch1DisplayedDc.toFixed(4) + " V")
                                : "CH1 · entrada desconectada"
                            font.family: "Consolas"; font.pixelSize: 11; font.weight: Font.Bold
                            Layout.fillWidth: true; wrapMode: Text.Wrap
                            color: bridge.ch1Connected ? accentText : fgMuted
                        }
                    }
                }

                // 2. GDM-8341
                Rectangle {
                    Layout.fillWidth: true
                    visible: showAllControls || activeView === "GDM-8341"
                    implicitHeight: gdmCol.implicitHeight + 16
                    radius: 10; color: bgSub; border.color: hairline; border.width: 1
                    ColumnLayout {
                        id: gdmCol
                        anchors.fill: parent; anchors.margins: 8; spacing: 5
                        RowLayout {
                            Layout.fillWidth: true; spacing: 6
                            Label { Layout.fillWidth: true; text: "Multímetro GW Instek GDM-8341"; font.pixelSize: 12; font.weight: Font.DemiBold; color: fgMain }
                            HigButton { text: bridge.dmmPower ? "Power ON" : "Power OFF"; active: bridge.dmmPower; onClicked: bridge.toggleDmmPower() }
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            Label { text: bridge.dmmText; font.family: "Consolas"; font.pixelSize: 15; font.weight: Font.Bold; color: fgMain }
                            Item { Layout.fillWidth: true }
                            HigButton {
                                text: bridge.dmmProbes ? "Puntas ON" : bridge.dmmProbesDetached ? "Puntas OFF" : "Retirar punta"
                                active: !bridge.dmmProbesDetached
                                onClicked: bridge.setDmmProbes(bridge.dmmProbesDetached)
                            }
                        }
                        Flow {
                            Layout.fillWidth: true; spacing: 4
                            enabled: bridge.dmmPower
                            Repeater {
                                model: ["DCV", "ACV", "DCI", "ACI", "OHM", "CONT", "DIODE", "CAP", "FREQ", "PERIOD", "DBM", "DCACV", "DCACI"]
                                delegate: HigButton { text: modelData; active: bridge.dmmMode === modelData; onClicked: bridge.setDmmMode(modelData) }
                            }
                            HigButton { text: "HOLD"; active: bridge.dmmHold; onClicked: bridge.setDmmHold(!bridge.dmmHold) }
                            HigButton { text: "REL"; active: bridge.dmmRel; onClicked: bridge.toggleDmmFlag("rel") }
                            HigButton { text: "MIN/MAX"; active: bridge.dmmMinMaxActive; onClicked: bridge.toggleDmmMinMax() }
                            HigButton { text: "MATH"; active: bridge.dmmMathActive; onClicked: bridge.toggleDmmMath() }
                            HigButton { text: "COMP"; active: bridge.dmmCompareActive; onClicked: bridge.toggleDmmComp() }
                            HigButton { text: "dBm"; active: bridge.dmmLevelUnit === "dBm" || bridge.dmmLevelUnit === "W"; onClicked: bridge.toggleDmmLevel(false) }
                            HigButton { text: "dB"; active: bridge.dmmLevelUnit === "dB"; onClicked: bridge.toggleDmmLevel(true) }
                            HigButton { text: "2ND"; active: bridge.dmmSecond; onClicked: bridge.activateControl("GDM_BTN_2ND", 1) }
                            HigButton { text: "MENU"; active: bridge.dmmMenuOpen; onClicked: bridge.toggleDmmMenu() }
                            HigButton { text: bridge.dmmTrigExt ? "TRIG EXT" : "TRIG"; active: bridge.dmmTrigExt; onClicked: bridge.triggerDmmNow() }
                            HigButton { text: "Tasa " + bridge.dmmRate; onClicked: bridge.cycleDmmRate() }
                            HigButton { text: "Borne V"; active: !bridge.lowJack && !bridge.highJack; onClicked: bridge.selectDmmJack("V") }
                            HigButton { text: "0.5 A"; active: bridge.lowJack; onClicked: bridge.selectDmmJack("MA") }
                            HigButton { text: "12 A"; active: bridge.highJack; onClicked: bridge.selectDmmJack("12A") }
                        }
                    }
                }

                // 3. Hantek HDG3000B serie
                Rectangle {
                    Layout.fillWidth: true
                    visible: showAllControls || activeView === "Hantek"
                    implicitHeight: hkCol.implicitHeight + 16
                    radius: 10; color: bgSub; border.color: hairline; border.width: 1
                    ColumnLayout {
                        id: hkCol
                        anchors.fill: parent; anchors.margins: 8; spacing: 5
                        RowLayout {
                            Layout.fillWidth: true; spacing: 6
                            Label { Layout.fillWidth: true; text: "Generador Hantek HDG3000B serie"; font.pixelSize: 12; font.weight: Font.DemiBold; color: fgMain }
                            HigButton { text: bridge.hanPower ? "Power ON" : "Power OFF"; active: bridge.hanPower; onClicked: bridge.activateControl("HAN_BTN_PWR", 1) }
                        }
                        LabCombo {
                            Layout.fillWidth: true
                            model: [
                                "Serie HDG3000B (sin confirmar)",
                                "HDG3012B (15 MHz)", "HDG3022B (25 MHz)", "HDG3042B (40 MHz)",
                                "HDG3062B (60 MHz)", "HDG3082B (80 MHz)", "HDG3102B (100 MHz)"
                            ]
                            currentIndex: Math.max(0, model.indexOf(bridge.genVariant))
                            onActivated: bridge.setGenVariant(model[currentIndex])
                        }
                        RowLayout {
                            Layout.fillWidth: true; spacing: 5
                            enabled: bridge.hanPower
                            HigButton { text: "CH" + bridge.hanChannel; onClicked: bridge.selectHanChannel(3 - bridge.hanChannel) }
                            HigButton { text: bridge.genOn ? "ON" : "OFF"; active: bridge.genOn; onClicked: bridge.activateControl("HAN_BTN_OUT" + bridge.hanChannel, 1) }
                            LabCombo {
                                Layout.fillWidth: true
                                model: ["sine", "square", "triangle", "ramp", "pulse", "noise", "arb", "harmonic", "dc"]
                                currentIndex: Math.max(0, model.indexOf(bridge.genWave))
                                onActivated: bridge.setGenWave(model[currentIndex])
                            }
                            HigButton {
                                text: bridge.genLoad50 ? "50 Ω" : "HighZ"
                                active: bridge.genLoad50
                                onClicked: bridge.setGeneratorLoad(!bridge.genLoad50)
                                ToolTip.visible: hovered
                                ToolTip.text: "Referencia de amplitud, no cambia las resistencias del montaje"
                            }
                        }
                        RowLayout {
                            Layout.fillWidth: true; spacing: 4
                            enabled: bridge.hanPower
                            Label { text: "f(Hz):"; color: fgMuted; font.pixelSize: 10 }
                            TextField {
                                id: hkFreqField
                                Layout.fillWidth: true; font.family: "Consolas"; font.pixelSize: 11
                                text: Number(bridge.genFreq).toString()
                                onEditingFinished: {
                                    var v = Number(text)
                                    if (isFinite(v) && v >= 0.1)
                                        bridge.setGenFullParams(bridge.genOn, bridge.genWave, v, bridge.genVpp, bridge.genOffset, bridge.genPhase, bridge.genDuty, bridge.genLoad50)
                                }
                            }
                            Label { text: "Vpp:"; color: fgMuted; font.pixelSize: 10 }
                            TextField {
                                id: hkVppField
                                Layout.preferredWidth: 62; font.family: "Consolas"; font.pixelSize: 11
                                text: Number(bridge.genVpp).toFixed(3)
                                onEditingFinished: {
                                    var v = Number(text)
                                    if (isFinite(v) && v > 0)
                                        bridge.setGenFullParams(bridge.genOn, bridge.genWave, bridge.genFreq, v, bridge.genOffset, bridge.genPhase, bridge.genDuty, bridge.genLoad50)
                                    text = Qt.binding(function() { return Number(bridge.genVpp).toFixed(3) })
                                }
                            }
                        }
                        RowLayout {
                            Layout.fillWidth: true; spacing: 4
                            enabled: bridge.hanPower
                            Label { text: "Off(V):"; color: fgMuted; font.pixelSize: 10 }
                            TextField {
                                Layout.preferredWidth: 54; font.family: "Consolas"; font.pixelSize: 10
                                text: Number(bridge.genOffset).toFixed(3)
                                onEditingFinished: {
                                    var v = Number(text)
                                    if (isFinite(v)) bridge.setGenFullParams(bridge.genOn, bridge.genWave, bridge.genFreq, bridge.genVpp, v, bridge.genPhase, bridge.genDuty, bridge.genLoad50)
                                    text = Qt.binding(function() { return Number(bridge.genOffset).toFixed(3) })
                                }
                            }
                            Label { text: "Fase°:"; color: fgMuted; font.pixelSize: 10 }
                            TextField {
                                Layout.preferredWidth: 48; font.family: "Consolas"; font.pixelSize: 10
                                text: Number(bridge.genPhase).toFixed(0)
                                onEditingFinished: {
                                    var v = Number(text)
                                    if (isFinite(v)) bridge.setGenFullParams(bridge.genOn, bridge.genWave, bridge.genFreq, bridge.genVpp, bridge.genOffset, v, bridge.genDuty, bridge.genLoad50)
                                }
                            }
                            Label { text: "Duty%:"; color: fgMuted; font.pixelSize: 10 }
                            TextField {
                                Layout.preferredWidth: 46; font.family: "Consolas"; font.pixelSize: 10
                                text: Math.round(bridge.genDuty * 100).toString()
                                onEditingFinished: {
                                    var v = Number(text)
                                    if (isFinite(v)) bridge.setGenFullParams(bridge.genOn, bridge.genWave, bridge.genFreq, bridge.genVpp, bridge.genOffset, bridge.genPhase, v / 100.0, bridge.genLoad50)
                                }
                            }
                        }
                        Flow {
                            Layout.fillWidth: true; spacing: 4
                            enabled: bridge.hanPower
                            LabCombo {
                                Layout.preferredWidth: 106
                                model: ["none","am","dsbam","fm","pm","ask","fsk","3fsk","4fsk","psk","bpsk","qpsk","osk","pwm"]
                                currentIndex: Math.max(0, model.indexOf(bridge.hanModMode))
                                displayText: "Mod: " + bridge.hanModMode.toUpperCase()
                                onActivated: bridge.setHanModMode(model[currentIndex])
                            }
                            HigButton { text: "Sweep"; active: bridge.hanSweepOn; onClicked: bridge.setHanSweepOn(!bridge.hanSweepOn, false) }
                            HigButton { text: "Burst"; active: bridge.hanBurstOn; onClicked: bridge.setHanBurstOn(!bridge.hanBurstOn, "TRIG") }
                            HigButton { text: "Trigger"; onClicked: bridge.triggerHanManual() }
                            HigButton { text: "Counter"; active: bridge.hanCounterOn; onClicked: bridge.toggleHanCounter() }
                            HigButton { text: "Sync"; active: bridge.hanSyncOut; onClicked: bridge.setHanSyncOut(!bridge.hanSyncOut) }
                            HigButton { text: "CH1=CH2"; onClicked: bridge.copyHanChannel() }
                            HigButton { text: "Guardar S" + bridge.hanStoreSlot; onClicked: bridge.storeHanSlot(bridge.hanStoreSlot) }
                            HigButton { text: "Cargar S" + bridge.hanStoreSlot; onClicked: bridge.recallHanSlot(bridge.hanStoreSlot) }
                        }
                        Label {
                            visible: bridge.hanCounterOn
                            Layout.fillWidth: true
                            text: bridge.hanCounterValid
                                ? ("Frecuencímetro 80 MHz: " + bridge.hanCounterHz.toFixed(2) + " Hz · Duty " + bridge.hanCounterDutyPct.toFixed(1) + "%")
                                : "Frecuencímetro 80 MHz: sin señal"
                            font.family: "Consolas"; font.pixelSize: 10; color: accentText
                        }
                    }
                }

                // 4. GW Instek GPE-2323 (Dual CH1/CH2 + Indep/Series/Parallel)
                Rectangle {
                    Layout.fillWidth: true
                    visible: showAllControls || activeView === "GPE-2323"
                    implicitHeight: psuOuterCol.implicitHeight + 16
                    radius: 10; color: bgSub; border.color: hairline; border.width: 1
                    ColumnLayout {
                        id: psuOuterCol
                        anchors.fill: parent; anchors.margins: 8; spacing: 5
                        RowLayout {
                            Layout.fillWidth: true; spacing: 6
                            Label { Layout.fillWidth: true; text: "GPE-2323 · Referencia 2 × 32 V / 3 A"; font.pixelSize: 12; font.weight: Font.DemiBold; color: fgMain }
                            HigButton { text: bridge.psuPower ? "Power ON" : "Power OFF"; active: bridge.psuPower; onClicked: bridge.togglePsuPower() }
                        }
                        ColumnLayout {
                            id: psuCol
                            Layout.fillWidth: true; spacing: 5
                            enabled: bridge.psuPower && !bridge.psuSettingUp
                            Flow {
                                Layout.fillWidth: true; spacing: 4
                                HigButton { text: bridge.psuOn ? "OUTPUT ON" : "OUTPUT OFF"; active: bridge.psuOn; onClicked: bridge.activateControl("GPE_BTN_OUTPUT", 1) }
                                HigButton { text: "Indep"; active: bridge.psuMode === 0; onClicked: bridge.setPsuFull(bridge.psuOn, 0, bridge.psuVoltage, bridge.psuIlimit, bridge.psuCh2Voltage, bridge.psuCh2Ilimit) }
                                HigButton { text: "Series"; active: bridge.psuMode === 1; onClicked: bridge.setPsuFull(bridge.psuOn, 1, bridge.psuVoltage, bridge.psuIlimit, bridge.psuCh2Voltage, bridge.psuCh2Ilimit) }
                                HigButton { text: "Parallel"; active: bridge.psuMode === 2; onClicked: bridge.setPsuFull(bridge.psuOn, 2, bridge.psuVoltage, bridge.psuIlimit, bridge.psuCh2Voltage, bridge.psuCh2Ilimit) }
                                HigButton { text: "Set View"; active: bridge.psuSetView; onClicked: bridge.togglePsuSetView() }
                                HigButton { text: "Lock"; active: bridge.psuLocked; onClicked: bridge.togglePsuLock() }
                                HigButton { text: bridge.psuFineStep ? "Fino" : "Grueso"; active: bridge.psuFineStep; onClicked: bridge.togglePsuFineStep() }
                                HigButton { text: bridge.psuFourDigits ? "4 díg" : "3 díg"; active: bridge.psuFourDigits; onClicked: bridge.setPsuFourDigits(!bridge.psuFourDigits) }
                                HigButton { text: bridge.psuStartupOn ? "Arranque ON" : "Arranque OFF"; active: bridge.psuStartupOn; onClicked: bridge.setPsuStartupOn(!bridge.psuStartupOn) }
                            }
                            RowLayout {
                                Layout.fillWidth: true; spacing: 5
                                Label { text: "CH1 V:"; color: fgMuted; font.pixelSize: 10 }
                                Slider {
                                    Layout.fillWidth: true; from: 0; to: 32
                                    stepSize: bridge.psuFineStep ? (bridge.psuFourDigits ? 0.01 : 0.1) : 0.5
                                    enabled: !bridge.psuLocked; value: bridge.psuVoltage
                                    onMoved: bridge.setPsuFull(bridge.psuOn, bridge.psuMode, value, bridge.psuIlimit, bridge.psuCh2Voltage, bridge.psuCh2Ilimit)
                                }
                                Label { text: !bridge.psuOn ? (bridge.psuVoltage.toFixed(2) + "V") : bridge.psuVout.toFixed(2) + "V/" + (bridge.psuCC ? "CC" : "CV"); font.family: "Consolas"; font.pixelSize: 11; color: bridge.psuCC ? (darkTheme ? "#FF9F0A" : "#9A4300") : (darkTheme ? "#30D158" : "#146541") }
                            }
                            RowLayout {
                                Layout.fillWidth: true; spacing: 5
                                Label { text: "CH1 I:"; color: fgMuted; font.pixelSize: 10 }
                                Slider {
                                    Layout.fillWidth: true; from: 0.001; to: 3.0
                                    stepSize: bridge.psuFineStep ? (bridge.psuFourDigits ? 0.001 : 0.01) : 0.05
                                    value: bridge.psuIlimit
                                    onMoved: bridge.setPsuFull(bridge.psuOn, bridge.psuMode, bridge.psuVoltage, value, bridge.psuCh2Voltage, bridge.psuCh2Ilimit)
                                }
                                Label { text: (bridge.psuOn && !bridge.psuSetView ? bridge.psuIout : bridge.psuIlimit).toFixed(3) + "A"; font.family: "Consolas"; font.pixelSize: 11; color: fgMuted }
                            }
                            RowLayout {
                                Layout.fillWidth: true; spacing: 5
                                Label { text: "CH2 V:"; color: fgMuted; font.pixelSize: 10 }
                                Slider {
                                    Layout.fillWidth: true; from: 0; to: 32
                                    stepSize: bridge.psuFineStep ? (bridge.psuFourDigits ? 0.01 : 0.1) : 0.5
                                    value: bridge.psuCh2Voltage; enabled: !bridge.psuLocked && bridge.psuMode === 0
                                    onMoved: bridge.setPsuFull(bridge.psuOn, bridge.psuMode, bridge.psuVoltage, bridge.psuIlimit, value, bridge.psuCh2Ilimit)
                                }
                                Label { text: !bridge.psuOn ? (bridge.psuCh2Voltage.toFixed(2) + "V") : bridge.psuCh2Vout.toFixed(2) + "V/" + (bridge.psuCh2PanelCC ? "CC" : "CV"); font.family: "Consolas"; font.pixelSize: 11; color: bridge.psuCh2PanelCC ? (darkTheme ? "#FF9F0A" : "#9A4300") : (darkTheme ? "#30D158" : "#146541") }
                            }
                            RowLayout {
                                Layout.fillWidth: true; spacing: 5
                                Label { text: "CH2 I:"; color: fgMuted; font.pixelSize: 10 }
                                Slider {
                                    Layout.fillWidth: true; from: 0.001; to: 3.0
                                    stepSize: bridge.psuFineStep ? (bridge.psuFourDigits ? 0.001 : 0.01) : 0.05
                                    value: bridge.psuCh2Ilimit; enabled: bridge.psuMode !== 2
                                    onMoved: bridge.setPsuFull(bridge.psuOn, bridge.psuMode, bridge.psuVoltage, bridge.psuIlimit, bridge.psuCh2Voltage, value)
                                }
                                Label { text: (bridge.psuOn && !bridge.psuSetView ? bridge.psuCh2Iout : bridge.psuCh2Ilimit).toFixed(3) + "A"; font.family: "Consolas"; font.pixelSize: 11; color: fgMuted }
                            }
                            RowLayout {
                                Layout.fillWidth: true; spacing: 5
                                Label { text: "Ripple mV:"; color: fgMuted; font.pixelSize: 10 }
                                Slider {
                                    Layout.fillWidth: true; from: 0; to: 100; stepSize: 1; value: bridge.psuRippleMv
                                    onMoved: bridge.setPsuRippleMv(value)
                                }
                                Label { text: bridge.psuRippleMv.toFixed(0) + " mV"; font.family: "Consolas"; font.pixelSize: 10; color: fgMuted }
                            }
                            Label {
                                visible: bridge.psuMode !== 0
                                Layout.fillWidth: true
                                text: bridge.psuMode === 1
                                    ? ("Serie (±V): " + bridge.psuSeriesVout.toFixed(2) + " V totales")
                                    : ("Paralelo: " + (bridge.psuIout + bridge.psuCh2Iout).toFixed(3) + " A / máx " + (2 * bridge.psuIlimit).toFixed(2) + " A")
                                font.family: "Consolas"; font.pixelSize: 10; color: accentText
                            }
                        }
                    }
                }

                // 5. Protoboard interactiva + Modo Aprendizaje/Diagnóstico (H01: nodo teórico visible solo cuando opMode > 0)
                Rectangle {
                    Layout.fillWidth: true
                    visible: showAllControls || activeView === "Protoboard"
                    implicitHeight: diagCol.implicitHeight + 16
                    radius: 10; color: bgSub; border.color: hairline; border.width: 1
                    ColumnLayout {
                        id: diagCol
                        anchors.fill: parent; anchors.margins: 8; spacing: 5
                        RowLayout {
                            Layout.fillWidth: true
                            Label { Layout.fillWidth: true; text: "Protoboard doble"; font.pixelSize: 12; font.weight: Font.DemiBold; color: fgMain }
                            HigButton {
                                objectName: "caliperTool"; text: active ? "Cerrar calibre" : "Calibre"
                                active: win.measuring
                                ToolTip.visible: hovered
                                Accessible.description: "Dos clics miden en mm entre los centros nominales de la protoboard. Esc para salir."
                                ToolTip.text: Accessible.description
                                onClicked: {
                                    if (win.measuring) bridge.activeTool = "inspect"
                                    else {
                                        if (win.activeView !== "Protoboard") win.setCameraView("Protoboard", true)
                                        bridge.activeTool = "tool_caliper"
                                    }
                                }
                            }
                        }
                        Rectangle {
                            objectName: "gdm2Card"
                            Layout.fillWidth: true
                            implicitHeight: auxMeterControls.implicitHeight + 16
                            radius: 8; color: bgCard; border.color: hairline
                            ColumnLayout {
                                id: auxMeterControls
                                anchors.fill: parent; anchors.margins: 8; spacing: 5
                                Label {
                                    text: "Multímetro 2 · Corriente CC"
                                    Layout.fillWidth: true
                                    wrapMode: Text.Wrap
                                    color: fgMain; font.weight: Font.DemiBold
                                }
                                Label {
                                    visible: bridge.dmm2Installed
                                    Layout.fillWidth: true; wrapMode: Text.Wrap
                                    text: "Equipo independiente. Rango ±50 mA. Conecte las puntas en serie."
                                    color: fgMuted
                                }
                                Label {
                                    objectName: "gdm2Reading"
                                    visible: bridge.dmm2Installed
                                    Layout.fillWidth: true; wrapMode: Text.Wrap
                                    text: bridge.dmm2Text
                                    Accessible.name: "Lectura del multímetro 2: " + text
                                    color: bridge.dmm2FuseOpen ? alertText : fgMain
                                    font.family: "Consolas"; font.pixelSize: 15; font.bold: true
                                }
                                Flow {
                                    Layout.fillWidth: true; spacing: 4
                                    HigButton {
                                        objectName: "gdm2Install"
                                        text: bridge.dmm2Installed ? "Retirar equipo 2" : "Instalar multímetro 2"
                                        enabled: !bridge.dmm2Installed || (!bridge.dmm2ProbeR && !bridge.dmm2ProbeB)
                                        Accessible.description: "Agrega un segundo instrumento con sus propias puntas"
                                        onClicked: bridge.setDmm2Installed(!bridge.dmm2Installed)
                                    }
                                    HigButton {
                                        objectName: "gdm2ProbeR"; visible: bridge.dmm2Installed
                                        text: "Punta 2 · mA"
                                        active: bridge.activeTool === "dmm2_r"
                                        Accessible.description: active
                                            ? "Punta positiva armada. Pulse otra vez para desarmarla."
                                            : "Armar la punta positiva del multímetro 2."
                                        onClicked: win.toggleDmm2Lead("dmm2_r")
                                    }
                                    HigButton {
                                        objectName: "gdm2ProbeB"; visible: bridge.dmm2Installed
                                        text: "Punta 2 · COM"
                                        active: bridge.activeTool === "dmm2_b"
                                        Accessible.description: active
                                            ? "Punta común armada. Pulse otra vez para desarmarla."
                                            : "Armar la punta común del multímetro 2."
                                        onClicked: win.toggleDmm2Lead("dmm2_b")
                                    }
                                    HigButton {
                                        objectName: "gdm2Unplug"; visible: bridge.dmm2Installed
                                        text: "Retirar ambas puntas"
                                        enabled: !!(bridge.dmm2ProbeR || bridge.dmm2ProbeB)
                                        onClicked: bridge.detachDmm2Probes()
                                    }
                                    HigButton {
                                        objectName: "gdm2ReplaceFuse"; visible: bridge.dmm2Installed && bridge.dmm2FuseOpen
                                        text: "Reponer fusible 2"
                                        enabled: bridge.canReplaceDmm2Fuse
                                        Accessible.description: "Retire ambas puntas del equipo 2 antes de cambiar el fusible"
                                        onClicked: bridge.replaceDmm2FuseNow()
                                    }
                                }
                                Label {
                                    objectName: "gdm2ArmedNote"
                                    visible: bridge.dmm2Installed
                                    Layout.fillWidth: true; wrapMode: Text.Wrap
                                    text: win.dmm2LeadArmed
                                        ? "Punta armada: " + (bridge.activeTool === "dmm2_r" ? "mA" : "COM") +
                                          ". Elija un orificio libre con el puntero. Esc cancela."
                                        : "Sin punta armada. Elija mA o COM."
                                    color: win.dmm2LeadArmed ? fgMain : fgMuted
                                }
                                Label {
                                    objectName: "gdm2RedSeat"; visible: bridge.dmm2Installed
                                    Layout.fillWidth: true; wrapMode: Text.Wrap
                                    text: "mA (naranja): " + (bridge.dmm2ProbeR ? bridge.holeLabel(bridge.dmm2ProbeR) : "sin conectar")
                                    color: fgMuted
                                }
                                Label {
                                    objectName: "gdm2ComSeat"; visible: bridge.dmm2Installed
                                    Layout.fillWidth: true; wrapMode: Text.Wrap
                                    text: "COM (violeta): " + (bridge.dmm2ProbeB ? bridge.holeLabel(bridge.dmm2ProbeB) : "sin conectar")
                                    color: fgMuted
                                }
                            }
                        }
                        ConnectionInspector {
                            id: leadInspector
                            objectName: "leadInspector"
                            Layout.fillWidth: true
                            controller: bridge
                        }
                        Flow {
                            Layout.fillWidth: true; spacing: 4
                            HigButton { text: win.inspectBoard ? "Restaurar cables" : "Atenuar cables"; active: win.inspectBoard; onClicked: win.inspectBoard = !win.inspectBoard }
                            HigButton { text: "Inspección"; active: bridge.activeTool === "inspect"; onClicked: bridge.activeTool = "inspect" }
                            HigButton { text: "Cable"; active: bridge.activeTool === "wire"; onClicked: bridge.activeTool = "wire" }
                            TextField { id:ledHex; width:88; height:28; text:bridge.ledColor; maximumLength:7; placeholderText:"#RRGGBB"
                                validator:RegularExpressionValidator{regularExpression:/^#[0-9a-fA-F]{6}$/}
                                onEditingFinished:if(acceptableInput)bridge.chooseLed(text) }
                            HigButton { text: "+R 1M"; active: bridge.activeTool === "R_1M"; onClicked: bridge.activeTool = "R_1M" }
                            HigButton { text: "+R 10k"; active: bridge.activeTool === "R_10k"; onClicked: bridge.activeTool = "R_10k" }
                            HigButton { text: "+C 100u"; active: bridge.activeTool === "C_100u"; onClicked: bridge.activeTool = "C_100u" }
                            HigButton { text: "+D 1N4"; active: bridge.activeTool === "D_1N4148"; onClicked: bridge.activeTool = "D_1N4148" }
                            HigButton { text: "Patilla"; active: bridge.activeTool==="leg"; onClicked: bridge.activeTool="leg" }
                            HigButton { text: "+NTC 10k"; active: bridge.activeTool==="NTC"; onClicked: bridge.activeTool="NTC" }
                            HigButton { text: "+LED"; active: bridge.activeTool==="LED"; onClicked: bridge.activeTool="LED" }
                            HigButton { text: "+C polar"; active: bridge.activeTool==="CP"; onClicked: bridge.activeTool="CP" }
                            HigButton { text: "+Zener"; active: bridge.activeTool==="ZENER_5V1"; onClicked: bridge.activeTool="ZENER_5V1" }
                            HigButton { text: "+Fus 1A"; active: bridge.activeTool==="FUSE_1A"; onClicked: bridge.activeTool="FUSE_1A" }
                            HigButton { text: "+SW"; active: bridge.activeTool==="SW"; onClicked: bridge.activeTool="SW" }
                            HigButton { text: "+LDR"; active: bridge.activeTool==="LDR"; onClicked: bridge.activeTool="LDR" }
                            HigButton { text: "+Pot 10k"; active: bridge.activeTool==="POT_10k"; onClicked: bridge.activeTool="POT_10k" }
                            HigButton { text: "+L 10mH"; active: bridge.activeTool==="L_10mH"; onClicked: bridge.activeTool="L_10mH" }
                            HigButton { text: "Mover"; active: bridge.activeTool === "move"; onClicked: bridge.activeTool = "move" }
                            HigButton { text: "Quitar"; active: bridge.activeTool === "remove"; onClicked: bridge.activeTool = "remove" }
                            HigButton { text: "Sonda 1"; active: bridge.activeTool === "probe_tip"; onClicked: bridge.activeTool = "probe_tip" }
                            HigButton { text: "GND 1"; active: bridge.activeTool === "probe_gnd"; onClicked: bridge.activeTool = "probe_gnd" }
                            HigButton { text: "Sonda 2"; active: bridge.activeTool === "probe2_tip"; onClicked: bridge.activeTool = "probe2_tip" }
                            HigButton { text: "GND 2"; active: bridge.activeTool === "probe2_gnd"; onClicked: bridge.activeTool = "probe2_gnd" }
                            HigButton { objectName: "scopeLift"; visible: viewportMouse.scopeAim
                                text: viewportMouse.scopeRelease; onClicked: bridge.releaseScopeContact() }
                            HigButton { text: "DMM +"; active: bridge.activeTool === "dmm_r"; onClicked: bridge.activeTool = "dmm_r" }
                            HigButton { text: "DMM COM"; active: bridge.activeTool === "dmm_b"; onClicked: bridge.activeTool = "dmm_b" }
                            HigButton { text: "Borne V"; active: !bridge.lowJack && !bridge.highJack; onClicked: bridge.selectDmmJack("V") }
                            HigButton { text: "Borne mA"; active: bridge.lowJack; onClicked: bridge.selectDmmJack("MA") }
                            HigButton { text: "Borne 12A"; active: bridge.highJack; onClicked: bridge.selectDmmJack("12A") }
                            HigButton { text: "+PSU2+"; onClicked: bridge.addWire("PSU_CH2_POS", "RAIL:2:1", 2) }
                            HigButton { text: "+PSU2-"; onClicked: bridge.addWire("PSU_CH2_NEG", "RAIL:3:1", 1) }
                            HigButton { text: "+PSU GND"; onClicked: bridge.addWire("PSU_GND", "RAIL:1:1", 3) }
                            HigButton { text: "Quitar cable"; active: bridge.activeTool === "remove_wire"; onClicked: bridge.activeTool = "remove_wire" }
                            HigButton {
                                objectName: "btnTransistorLevel"
                                text: bridge.transistorLevelIcs ? "ICs: Transistores" : "ICs: Macro"
                                active: bridge.transistorLevelIcs
                                ToolTip.visible: hovered
                                ToolTip.text: "Expande circuitos integrados compatibles a nivel transistor en vivo"
                                onClicked: bridge.setTransistorLevelIcs(!bridge.transistorLevelIcs)
                            }
                            HigButton { text: "Reparar fallos"; visible: bridge.hasAnyFault; active: true; onClicked: bridge.repairAllFaultsNow() }
                        }
                        RowLayout {
                            visible: bridge.hasLdr
                            Layout.fillWidth: true; spacing: 5
                            Label { text: "LDR lux:"; font.pixelSize: 11; color: fgMuted }
                            Slider { Layout.fillWidth: true; from: 1; to: 2000; stepSize: 10; value: bridge.lightLux; onMoved: bridge.setLightLux(value) }
                            Label { text: bridge.lightLux.toFixed(0); font.family: "Consolas"; font.pixelSize: 11; color: fgMain }
                        }
                        Label {
                            visible: bridge.opMode > 0
                            text: "Referencia teórica nodo (" + bridge.nodeMidLabel + "): " + bridge.nodeMidVoltage.toFixed(4) + " V"
                            font.family: "Consolas"; font.pixelSize: 11; color: accentText
                        }
                        Repeater {
                            model: bridge.opMode > 0 ? bridge.diagsList : []
                            delegate: Label {
                                text: modelData.displayText
                                Layout.fillWidth: true; wrapMode: Text.Wrap
                                font.family: "Consolas"; font.pixelSize: 10
                                color: modelData.damaged ? alertText : (modelData.hot ? warnText : fgMain)
                            }
                        }
                    }
                }
            }
        }
    }

    Popup {
        id: packageDialog
        objectName: "packageDialog"
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(1060, win.width - 24)
        height: Math.min(714, win.height - 20)
        padding: win.width < 740 ? 12 : 17
        modal: true
        focus: true
        closePolicy: Popup.CloseOnEscape
        property string family: ""
        property Item opener
        function showFamily(id, trigger) {
            if (!id || !bridge.v4PackageOptions(id).length) return
            family = id
            opener = trigger
            open()
        }
        onClosed: {
            if (opener && opener.visible) opener.forceActiveFocus()
            opener = null
            family = ""
        }
        background: Rectangle { radius: 14; color: "#112131"; border.color: "#496274" }
        Overlay.modal: Rectangle { color: "#A009121B" }
        contentItem: Loader {
            active: packageDialog.visible
            focus: true
            sourceComponent: PackageViewer {
                familyId: packageDialog.family
                options: bridge.v4PackageOptions(familyId)
                host: bridge
                lightRendering: win.lightRendering
                studioPath: studioIblUrl
                onDismiss: packageDialog.close()
            }
        }
    }

    // The cutaway is a temporary preview, not a second circuit. No tool,
    // camera, connection or undo entry is changed by opening or cancelling it.
    PcbEditor {
        id: pcbEditor
        objectName: "pcbEditor"
        labBridge: bridge
        drawingEditor: draftEditor
        darkTheme: win.darkTheme
    }

    SchematicEditor {
        id: draftEditor
        bench: bridge
        darkTheme: win.darkTheme
        pcbAvailable: true
        onDesignPcb: pcbEditor.openDrawing()
        // «Dibujar» enlazado necesita el esquema activo para editar la mesa.
        onOpened: bridge.setSchematicPanelActive(true)
        onClosed: bridge.setSchematicPanelActive(win.schematicPanelOpen)
        onSaveProject: saveDlg.open()
        onRevealBoard: {
            win.schematicPanelOpen = false
            win.setCameraView("Protoboard", true)
        }
    }
    
    Popup {
        id: fuseDialog
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(930, win.width - 24)
        height: Math.min(602, win.height - 20)
        padding: 16
        modal: true
        focus: true
        closePolicy: Popup.CloseOnEscape
        property int openedPreset: -1
        readonly property bool validSession: bridge.canReplaceFuse && openedPreset === bridge.presetId
        onValidSessionChanged: if (visible && !validSession) close()
        function start() {
            if (!bridge.canReplaceFuse) return
            openedPreset = bridge.presetId
            open()
        }
        background: Rectangle { radius: 14; color: "#112131"; border.color: "#496274" }
        Overlay.modal: Rectangle { color: "#A009121B" }
        contentItem: Loader {
            active: fuseDialog.visible
            focus: true
            sourceComponent: FuseCutaway {
                lightRendering: win.lightRendering
                allowed: fuseDialog.validSession
                onCancelled: fuseDialog.close()
                onConfirmed: {
                    if (fuseDialog.validSession && bridge.repairFuse()) fuseDialog.close()
                }
            }
        }
    }

    // A simulator-only strip, not a fabricated message inside the instrument.
    Rectangle {
        id:practice
        property string traceJumpError: ""
        readonly property var tracedSchematicPin: {
            if (bridge.activeTool !== "trace_net" || !bridge.tracedHole || !bridge.schematicBenchRevision)
                return ({})
            return bridge.schematicPinAtTracedContact()
        }
        onTracedSchematicPinChanged: traceJumpError = ""
        readonly property bool rcBoard:bridge.presetId===10 && activeView==="Protoboard"
        readonly property bool showStartHint: bridge.presetId === 12 && bridge.activeTool === "inspect"
            && bridge.compsList.length === 0 && bridge.wiresList.length === 0 && bridge.dmmProbesDetached
            && !bridge.faultSummary.length && !draftEditor.visible && !partCatalog.visible && !pcbEditor.visible
        z:3
        visible: !(aiPanelOpen || labsPanelOpen || schematicPanelOpen || arduinoPanelOpen || analysisPanelOpen) && (bridge.presetId>=6 || bridge.hasSensor || bridge.faultSummary.length>0 || bridge.activeTool==="leg" || bridge.activeTool==="LED" || bridge.activeTool==="CP" || ((activeView==="Protoboard" || activeView==="Montaje UNO") && (bridge.wiresList.length>0 || bridge.activeTool==="wire")))
        anchors.left:parent.left;anchors.leftMargin:10
        anchors.bottom:statusPill.top;anchors.bottomMargin:5
        width:Math.min(660,parent.width - win.rightInset - 20)
        height:practiceBody.implicitHeight+16
        color:"#F71B2F39";radius:10
        Column {
            id:practiceBody; anchors.left:parent.left;anchors.right:parent.right;anchors.top:parent.top
            anchors.margins:8; spacing:4
            Label {
                text: bridge.presetId===10
                    ? "SIMULACIÓN   /   RC · 1 kΩ + 10 nF    /    Nunca desconecte la tierra de protección"
                    : "SIMULACIÓN    /    No reproduzca los fallos en equipos reales"
                width: parent.width; wrapMode: Text.Wrap
                color:"#CCDDE3";font.pixelSize:11;font.bold:true
            }
            Label {
                objectName:"rcPanel";visible:bridge.presetId===10;width:parent.width;wrapMode:Text.Wrap
                text:(bridge.scopeRun?"":"STOP   |   ")+bridge.rcReading
                font.pixelSize:15;font.bold:true;color:"#CBE9FC"
            }
            Label {
                objectName:"ntcPanel";visible:bridge.hasSensor;width:parent.width;wrapMode:Text.Wrap
                text:"NTC   ·   "+bridge.sensorC.toFixed(0)+" °C     |     GDM  "+bridge.dmmText
                font.pixelSize:15;font.bold:true;color:"#CBE9FC"
            }
            Label {
                width:parent.width; wrapMode:Text.Wrap
                objectName: "practiceAdvice"
                Accessible.role: Accessible.StaticText
                Accessible.name: text
                text:bridge.faultSummary || (practice.showStartHint? "Para empezar: elija Piezas para montar, o abra 2D/KiCad para dibujar. " + bridge.dmmText:
                    practice.rcBoard?"Seleccione un elemento y pulse los agujeros. Las letras sugieren una ruta.":
                    bridge.presetId===10?"CH1 y CH2 comparten referencia. M abre el menú de la traza rosa.":
                    bridge.hasSensor?"Cambie la temperatura de la perla. Observe la lectura del multímetro.":
                    bridge.presetId===9?"Tres uniones · cátodo común. Abra una rama para cambiar la mezcla.":
                    bridge.presetId===8?"LED por corriente · C polarizado. La franja clara marca el negativo.":
                    bridge.activeTool==="leg"?"Clic en la patilla y luego en su destino.":"Punta roja: "+(bridge.lowJack?"0,5 A":"V")+"  ·  "+bridge.dmmText)
                font.pixelSize:14;font.bold:true;color:bridge.faultSummary?"#FFD082":"#A9EAC8"
            }
            Label {
                objectName: "boardTraceToSchematicHint"
                width: parent.width
                wrapMode: Text.Wrap
                color: fgMuted
                visible: win.activeView === "Protoboard" && bridge.activeTool === "trace_net" &&
                         !!bridge.tracedHole && text.length > 0
                text: practice.traceJumpError || practice.tracedSchematicPin.reason || ""
                Accessible.name: text
            }
            Flow {
                width:parent.width;spacing:5;visible:practice.rcBoard
                Repeater {
                    model:[["R_1k","R 1k · e19/e27"],["C_10n","C 10n · c27/c35"],["GEN_OUT","OUT · a19"],["GEN_GND","Retorno · a35"],
                           ["probe_tip","CH1 · c19"],["probe_gnd","Ref 1 · b35"],["probe2_tip","CH2 · a27"],["probe2_gnd","Ref 2 · e35"]]
                    delegate:HigButton {
                        objectName:"rcTool"+index
                        text:modelData[1];active:bridge.activeTool===modelData[0]
                        onClicked:bridge.activeTool=modelData[0]
                    }
                }
            }
            Flow {
                width:parent.width;spacing:5
                WirePalette {
                    id: boardWirePaletteControl
                    visible: win.activeView === "Protoboard" || win.activeView === "Montaje UNO"
                    selectedWireColor: bridge.wireColor
                    darkTheme: win.darkTheme
                    onWireColorRequested: value => bridge.setWirePaletteColor(value)
                }
                HigButton { objectName:"legTool";text:"Patilla"; active:bridge.activeTool==="leg";onClicked:bridge.activeTool="leg" }
                HigButton {
                    id: boardTraceNetButton
                    objectName: "boardTraceNet"
                    text: "Rastrear red"
                    active: bridge.activeTool === "trace_net"
                    visible: win.activeView === "Protoboard" || win.activeView === "Montaje UNO"
                    enabled: active || bridge.pendingHoleA.length === 0
                    Accessible.description: enabled
                        ? "Seleccione un orificio para seguir sus contactos. Esc cierra el rastreo."
                        : "Termine la conexión o pulse Esc antes de rastrear."
                    onClicked: bridge.activeTool = active ? "inspect" : "trace_net"
                    Keys.onEscapePressed: event => {
                        if (active) {
                            bridge.activeTool = "inspect"
                            event.accepted = true
                        }
                    }
                }
                HigButton {
                    objectName: "boardTraceToSchematic"
                    text: "Ver patilla en esquema"
                    visible: boardTraceNetButton.active && !!bridge.tracedHole
                    enabled: !!practice.tracedSchematicPin.id
                    Accessible.description: !enabled ? (practice.tracedSchematicPin.reason || "")
                        : "Seleccione " + practice.tracedSchematicPin.id + "." + practice.tracedSchematicPin.pin + " en el esquema vivo."
                    onClicked: {
                        const target = practice.tracedSchematicPin
                        practice.traceJumpError = bridge.selectTracedSchematicPin(target.revision, target.origin)
                        if (!practice.traceJumpError) {
                            win.closeAuxiliaryExcept("schematic")
                            win.schematicPanelOpen = true
                            schematicPanel.tracedPinLabel = target.id + "." + target.pin + " · " + bridge.holeLabel(target.origin)
                            Qt.callLater(function() { if (win.schematicPanelOpen) diagram.forceActiveFocus() })
                        }
                    }
                }
                HigButton {
                    id: startBoardPartsButton
                    objectName: "startBoardParts"
                    text: "Añadir pieza a la protoboard"
                    visible: practice.showStartHint
                    Accessible.description: "Abra el catálogo con las piezas montables filtradas. No coloca nada automáticamente."
                    onClicked: {
                        if (win.activeView !== "Protoboard") win.setCameraView("Protoboard", true)
                        partCatalog.present(startBoardPartsButton, 1)
                    }
                }
                HigButton {
                    objectName: "boardWireBend"
                    text: "Curva de cable"
                    active: bridge.activeTool === "wire_bend"
                    visible: bridge.wiresList.length > 0 && (win.activeView === "Protoboard" || win.activeView === "Montaje UNO")
                    Accessible.description: "Elija un extremo del cable y marque un punto de paso visual sin cambiar sus conexiones."
                    onClicked: bridge.activeTool = active ? "inspect" : "wire_bend"
                }
                HigButton { objectName:"rcEmpty";visible:bridge.presetId===10;text:"Placa vacía";onClicked:{bridge.emptyRcBoard();setCameraView("Protoboard",true)} }
                HigButton { objectName:"rcPower";visible:bridge.presetId===10;text:bridge.rcSource?"Salida OFF":"Salida ON";onClicked:bridge.activateControl("HAN_BTN_OUT1",1) }
                HigButton { objectName:"rcProbe";visible:bridge.presetId===10;text:"Sonda 2 · "+bridge.probe2;onClicked:bridge.toggleProbe2() }
                HigButton { objectName:"rcGround";visible:bridge.presetId===10;text:"Pinza 2";active:bridge.activeTool==="probe2_gnd";onClicked:{bridge.activeTool="probe2_gnd";setCameraView("Protoboard",false)} }
                HigButton { objectName:"rcLift";visible:bridge.presetId===10 && viewportMouse.scopeAim
                    text:viewportMouse.scopeRelease;onClicked:bridge.releaseScopeContact() }
                HigButton { objectName:"rcScope";visible:bridge.presetId===10;text:"Osciloscopio";onClicked:{bridge.activeTool="inspect";setCameraView("GDS-1202B",false)} }
                HigButton { objectName:"rcReset";visible:bridge.presetId===10;text:"Restaurar RC";onClicked:{bridge.activeTool="inspect";bridge.setPreset(10)} }
                HigButton { objectName:"ntcDown";visible:bridge.hasSensor;text:"−5 °C";enabled:bridge.sensorC>-20;onClicked:bridge.setSensorC(bridge.sensorC-5) }
                HigButton { objectName:"ntcUp";visible:bridge.hasSensor;text:"+5 °C";enabled:bridge.sensorC<80;onClicked:bridge.setSensorC(bridge.sensorC+5) }
                Repeater {
                    model:bridge.hasSensor?[0,25,50]:[]
                    delegate:HigButton { objectName:"ntc"+modelData; text:modelData+" °C";active:bridge.sensorC===modelData;onClicked:bridge.setSensorC(modelData) }
                }
                HigButton { objectName:"practiceLeads";visible:bridge.presetId===6 || bridge.presetId===7 || bridge.fuseOpen
                    text:bridge.dmmProbesDetached?"Poner puntas":bridge.dmmProbes?"Retirar puntas":"Retirar punta"
                    onClicked:bridge.setDmmProbes(bridge.dmmProbesDetached) }
                HigButton { objectName:"repairFuse"; visible:bridge.fuseOpen; text:"Pinza ESD · Fusible mA"
                    enabled:bridge.canReplaceFuse; onClicked:fuseDialog.start() }
                HigButton { objectName:"practiceSupply"; visible:bridge.presetId===8 || bridge.capOpen || bridge.activeTool==="CP"
                    text:bridge.psuOn?"Salida OFF":"Salida ON";onClicked:bridge.activateControl("GPE_BTN_OUTPUT",1) }
                HigButton { objectName:"capFlip";visible:bridge.presetId===8 || bridge.capOpen || bridge.activeTool==="CP"
                    text:"Girar C";enabled:!bridge.psuOn;onClicked:bridge.turnCap() }
                HigButton { objectName:"capReplace";visible:bridge.capOpen;text:"Reponer C";enabled:!bridge.psuOn;onClicked:bridge.repairCap() }
                HigButton { objectName:"ledHue"; visible:bridge.presetId===8; text:"Cambiar color";onClicked:bridge.chooseLed(bridge.ledColor==="#2680f0"?"#ef4730":"#2680f0") }
                Repeater {
                    model:bridge.presetId===9?["R","G","B"]:[]
                    delegate:HigButton {objectName:"die"+index;text:"Rama "+modelData;onClicked:bridge.toggleDie("R"+(index+1))}
                }
            }
        }
    }

    // Service fixture is local to this modal. No extra View3D or AVR RAM
    // remains allocated during normal bench work.
    Popup {
        id: workshopDialog
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(1150, win.width - 16)
        height: Math.min(680, win.height - 16)
        padding: win.width < 860 ? 10 : 16
        modal: true
        focus: true
        closePolicy: Popup.CloseOnEscape
        background: Rectangle { radius: 14; color: "#102131"; border.color: "#476074" }
        Overlay.modal: Rectangle { color: "#A00D1924" }
        contentItem: Loader {
            active: workshopDialog.visible
            focus: true
            sourceComponent: Workshop {
                bench: bridge
                lightRendering: win.lightRendering
                onClosed: workshopDialog.close()
            }
        }
    }

    // Cámara e inspección: acciones fuera de las zonas de picking.
    Row {
        id: viewTools
        anchors.right: parent.right; anchors.bottom: parent.bottom; anchors.margins: 10
        spacing: 5; z: 3
        HigButton {
            id: facePicker
            objectName: "btnInstrumentFaces"
            visible: !!win.faceBox && activeView !== "Protoboard" && activeView !== "Arduino" && activeView !== "Montaje UNO"
            text: win.sideCut ? "Corte: " + win.inspectionFace : "Caras"
            active: !!win.inspectionFace
            Accessible.name: "Inspeccionar caras del equipo"
            ToolTip.visible: hovered
            ToolTip.text: "Los laterales ocultan el primer plano sin mover ni desconectar equipos"
            onClicked: faceMenu.open()
            Menu {
                id: faceMenu
                y: -height - 5
                MenuItem { text: "Panel frontal"; onTriggered: win.setCameraView(win.activeView, true) }
                MenuItem { text: "Posterior"; onTriggered: win.inspectFace("posterior") }
                MenuItem { text: "Superior"; onTriggered: win.inspectFace("superior") }
                MenuSeparator {}
                MenuItem { text: "Corte lateral izquierdo"; onTriggered: win.inspectFace("izquierda") }
                MenuItem { text: "Corte lateral derecho"; onTriggered: win.inspectFace("derecha") }
            }
        }
        HigButton {
            objectName: "btnInspectBoard"
            visible: activeView === "Protoboard" || activeView === "Montaje UNO" || win.inspectBoard
            text: win.inspectBoard ? "Restaurar cables" : "Atenuar cables"
            active: win.inspectBoard
            onClicked: win.inspectBoard = !win.inspectBoard
            ToolTip.visible: hovered; ToolTip.text: "Cambia la visibilidad sin desconectar el circuito"
        }
        HigButton {
            objectName: "btnHideBoardWires"
            visible: activeView === "Protoboard" || activeView === "Montaje UNO" || win.hideBoardWires
            text: win.hideBoardWires ? "Mostrar cables" : "Ocultar cables"
            active: win.hideBoardWires
            onClicked: win.hideBoardWires = !win.hideBoardWires
            ToolTip.visible: hovered; ToolTip.text: "Oculta visualmente los cables sin alterar el circuito eléctrico"
        }
        HigButton {
            objectName: "btnFocusSelectedComp"
            visible: bridge.selectedCompId.length > 0
            text: "Enfocar " + bridge.selectedCompId
            onClicked: {
                const pos = bridge.componentWorldPos(bridge.selectedCompId)
                if (pos && pos.ok) {
                    camOrigin.position = Qt.vector3d(pos.x, pos.y + 0.012, pos.z)
                    camOrigin.eulerRotation = Qt.vector3d(-58, -6, 0)
                    nominalDistance = 0.14
                    zoomFactor = 1
                }
            }
            ToolTip.visible: hovered; ToolTip.text: "Centra la cámara 3D sobre la pieza seleccionada"
        }
        HigButton {
            objectName: "boardMountFrame"
            visible: win.activeView === "Protoboard"
            text: "Encuadrar montaje"
            Accessible.description: "Ajustar la protoboard completa al espacio visible desde arriba, sin cambiar el montaje"
            onClicked: win.frameBoardForMounting()
        }
        HigButton { text: "Cenital"; onClicked: win.topView(); ToolTip.visible: hovered; ToolTip.text: "Vista superior · " + prefs.keys.top }
        HigButton { text: "Ortográfica"; active: win.orthographic; onClicked: win.orthographic = !win.orthographic; ToolTip.visible: hovered; ToolTip.text: "Cambiar proyección · " + prefs.keys.orthographic }
        HigButton { text: "Recentrar"; onClicked: setCameraView(activeView, true); ToolTip.visible: hovered; ToolTip.text: "Recentrar cámara · " + prefs.keys.recenter }
        HigButton { text: prefs.keys.fullscreen; onClicked: win.toggleFullscreen(); Accessible.name: "Pantalla completa"; ToolTip.visible: hovered; ToolTip.text: "Pantalla completa · " + prefs.keys.fullscreen }
        HigButton {
            objectName: "btnWorkshop"; text: "Taller"
            Accessible.description: "Abrir la placa independiente de reparación"
            ToolTip.visible: hovered; ToolTip.text: "Taller de reparación · placa didáctica"
            onClicked: workshopDialog.open()
        }
        HigButton { objectName: "btnPreferences"; text: "Ajustes"; onClicked: prefs.open() }
    }

    // Barra inferior de estado
    Rectangle {
        id: statusPill
        z: 2
        anchors.bottom: parent.bottom
        anchors.left: parent.left
        anchors.margins: 10
        height: 30
        width: Math.max(0, Math.min(viewTools.x - 19, statusRow.implicitWidth + 22)); clip: true
        radius: 9
        color: bgCard
        border.color: hairline
        border.width: 1

        RowLayout {
            id: statusRow
            anchors.left:parent.left;anchors.leftMargin:10;anchors.verticalCenter:parent.verticalCenter
            anchors.right: parent.right; anchors.rightMargin: 10
            spacing: 10
            Label {
                Layout.fillWidth: true; elide: Text.ElideRight
                text: win.cleanUiText(hoverText.length > 0 ? hoverText : bridge.statusNotice)
                font.pixelSize: 11; color: fgMain
            }
            Label {
                visible: bridge.firmwareBadge.length > 0
                text: "● " + bridge.firmwareBadge
                font.pixelSize: 11; font.weight: Font.DemiBold; color: goodText
            }
            Label {
                visible: bridge.warningsList.length > 0
                Layout.maximumWidth: Math.max(100, (viewTools.x - 19) * .55); elide: Text.ElideRight
                text: bridge.warningsList.join(" · ")
                font.pixelSize: 11; color: warnText
            }
        }
    }

    // Ventanas secundarias desacoplables sincronizadas con bridge / liveMcp (062)
    Window {
        id: detachedAnalysisWin
        objectName: "detachedAnalysisWindow"
        visible: win.detachedAnalysis
        title: "Análisis Científico · Ventana Desacoplada"
        width: 560; height: 720
        color: win.bgCard
        onClosing: win.detachedAnalysis = false
        TecAnalysisPanel {
            anchors.fill: parent
            detachedMode: true
            bridgeRef: bridge
            darkTheme: win.darkTheme
            bgCard: win.bgCard; bgSub: win.bgSub; hairline: win.hairline
            fgMain: win.fgMain; fgMuted: win.fgMuted
            accentBlue: win.accentBlue; accentText: win.accentText
            goodText: win.goodText; warnText: win.warnText; alertText: win.alertText
            onFocusVna3d: win.setCameraView("NanoVNA-H4", false)
            onFocusSa3d: win.setCameraView("tinySA Ultra", false)
        }
    }
    Window {
        id: detachedSchematicWin
        objectName: "detachedSchematicWindow"
        visible: win.detachedSchematic
        title: "Esquema 2D en Vivo · Ventana Desacoplada"
        width: 680; height: 540
        color: win.bgCard
        onClosing: win.detachedSchematic = false
        ColumnLayout {
            anchors.fill: parent; anchors.margins: 10; spacing: 8
            RowLayout {
                Layout.fillWidth: true
                Label { text: "Esquema 2D Sincronizado"; font.pixelSize: 15; font.weight: Font.DemiBold; color: win.fgMain; Layout.fillWidth: true }
                HigButton { text: "Acoplar"; onClicked: { win.detachedSchematic = false; win.schematicPanelOpen = true } }
                HigButton { text: "Exportar KiCad"; onClicked: kicadDlg.open() }
                HigButton { text: "Exportar SVG"; onClicked: svgDlg.open() }
            }
            Rectangle {
                Layout.fillWidth: true; Layout.fillHeight: true; radius: 8; color: "#FFFFFF"; border.color: win.hairline
                Image {
                    anchors.fill: parent; anchors.margins: 8
                    fillMode: Image.PreserveAspectFit
                    source: win.detachedSchematic ? bridge.schematicSvgDataUri : ""
                }
            }
        }
    }
    Window {
        id: detachedDigitalWin
        objectName: "detachedDigitalWindow"
        visible: win.detachedDigital
        title: "Digital / MCU / Arduino · Ventana Desacoplada"
        width: 520; height: 640
        color: win.bgCard
        onClosing: win.detachedDigital = false
        ColumnLayout {
            anchors.fill: parent; anchors.margins: 10; spacing: 8
            RowLayout {
                Layout.fillWidth: true
                Label { text: "Digital / MCU (Sincronizado)"; font.pixelSize: 15; font.weight: Font.DemiBold; color: win.fgMain; Layout.fillWidth: true }
                HigButton { text: "Acoplar"; onClicked: { win.detachedDigital = false; win.arduinoPanelOpen = true } }
                HigButton { text: "Paso AVR"; onClicked: bridge.arduinoStepInstruction() }
                HigButton { text: "Reiniciar"; onClicked: bridge.arduinoReset() }
            }
            TecDigitalExtension {
                Layout.fillWidth: true; Layout.fillHeight: true
                bridgeRef: bridge
                subTab: Math.max(1, win.digitalSubTab)
                darkTheme: win.darkTheme
                bgCard: win.bgCard; bgSub: win.bgSub; hairline: win.hairline
                fgMain: win.fgMain; fgMuted: win.fgMuted
                accentBlue: win.accentBlue; accentText: win.accentText; goodText: win.goodText
            }
        }
    }
    Window {
        id: detachedAiWin
        objectName: "detachedAiWindow"
        visible: win.detachedAi
        title: "Asistente IA & MCP · Ventana Desacoplada"
        width: 480; height: 600
        color: win.bgCard
        onClosing: win.detachedAi = false
        ColumnLayout {
            anchors.fill: parent; anchors.margins: 10; spacing: 8
            RowLayout {
                Layout.fillWidth: true
                Label { text: "Asistente IA & MCP"; font.pixelSize: 15; font.weight: Font.DemiBold; color: win.fgMain; Layout.fillWidth: true }
                HigButton { text: "Acoplar"; onClicked: { win.detachedAi = false; win.aiPanelOpen = true } }
                HigButton { text: "Revertir IA"; enabled: !!liveMcp && liveMcp.hasAiUndoSnapshot; onClicked: if (liveMcp) liveMcp.revertLastAiChange() }
            }
            ScrollView {
                Layout.fillWidth: true; Layout.fillHeight: true; clip: true
                ColumnLayout {
                    width: detachedAiWin.width - 36; spacing: 6
                    Repeater {
                        model: (win.detachedAi && liveMcp) ? liveMcp.aiTranscript : []
                        delegate: Rectangle {
                            Layout.fillWidth: true; implicitHeight: dMsgLbl.implicitHeight + 12; radius: 7; color: win.bgSub
                            Label { id: dMsgLbl; anchors.fill: parent; anchors.margins: 6; wrapMode: Text.Wrap; font.pixelSize: 12; color: win.fgMain; text: (modelData.role || "") + ": " + (modelData.text || "") }
                        }
                    }
                }
            }
            RowLayout {
                Layout.fillWidth: true; spacing: 5
                TextField {
                    id: detAiInput; Layout.fillWidth: true; font.pixelSize: 11
                    placeholderText: "Instrucción para el asistente IA..."
                    onAccepted: {
                        if (liveMcp && !liveMcp.aiRunning && text.trim().length > 0) {
                            const p = text.trim(); text = ""
                            liveMcp.runInternalAiPrompt(p, aiPanel.selectedAiProvider)
                        }
                    }
                }
                HigButton { text: "Enviar"; active: true; enabled: detAiInput.text.trim().length > 0; onClicked: detAiInput.accepted() }
            }
        }
    }
}
