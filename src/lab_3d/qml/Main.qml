import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs
import QtQuick3D
import QtQuick3D.Helpers
import QtQuick3D.AssetUtils

ApplicationWindow {
    id: win
    width: 1500
    height: 920
    visible: true
    title: "Emulador de Laboratorio TEC — Vista 3D en Tiempo Real"
    property bool darkTheme: initialDark
    readonly property color bgCard: darkTheme ? Qt.rgba(0.11, 0.12, 0.14, 0.92) : Qt.rgba(0.97, 0.97, 0.99, 0.94)
    readonly property color bgSub: darkTheme ? Qt.rgba(0.16, 0.17, 0.21, 0.92) : Qt.rgba(0.93, 0.94, 0.96, 0.95)
    readonly property color hairline: darkTheme ? Qt.rgba(1, 1, 1, 0.14) : Qt.rgba(0, 0, 0, 0.10)
    readonly property color fgMain: darkTheme ? "#F2F4F8" : "#1D1D1F"
    readonly property color fgMuted: darkTheme ? "#9EA7B5" : "#636366"
    readonly property color accentBlue: "#0A84FF"
    property bool drawerOpen: true
    property string hoverText: ""
    property string activeView: initialCamera || "Mesa"
    property bool sceneReady: false

    property var probePivotNode: null
    property var ch1KnobNode: null
    property var hkJogNode: null

    FileDialog {
        id: saveDlg
        fileMode: FileDialog.SaveFile
        nameFilters: ["Circuito JSON (*.json)"]
        onAccepted: bridge.saveJson(selectedFile)
    }
    FileDialog {
        id: loadDlg
        fileMode: FileDialog.OpenFile
        nameFilters: ["Circuito JSON (*.json)"]
        onAccepted: bridge.loadJson(selectedFile)
    }

    // Texturas dinámicas 60 FPS en RAM GPU vía QQuick3DTextureData (C++ QPainter)
    Texture {
        id: scopeTex
        textureData: scopeTexData
    }
    Texture {
        id: dmmTex
        textureData: dmmTexData
    }
    Texture {
        id: hantekTex
        textureData: hantekTexData
    }
    Texture {
        id: psuTex
        textureData: psuTexData
    }

    PrincipledMaterial {
        id: scopeMat
        baseColor: "#040812"
        baseColorMap: scopeTex
        emissiveMap: scopeTex
        emissiveFactor: Qt.vector3d(1.0, 1.0, 1.0)
        roughness: 0.22
        cullMode: Material.NoCulling
    }
    PrincipledMaterial {
        id: dmmMat
        baseColor: "#140c18"
        baseColorMap: dmmTex
        emissiveMap: dmmTex
        emissiveFactor: Qt.vector3d(1.05, 1.05, 1.05)
        roughness: 0.16
        cullMode: Material.NoCulling
    }
    PrincipledMaterial {
        id: hantekMat
        baseColor: "#0d1018"
        baseColorMap: hantekTex
        emissiveMap: hantekTex
        emissiveFactor: Qt.vector3d(1.0, 1.0, 1.0)
        roughness: 0.18
        cullMode: Material.NoCulling
    }
    PrincipledMaterial {
        id: psuMat
        baseColor: "#080a0e"
        baseColorMap: psuTex
        emissiveMap: psuTex
        emissiveFactor: Qt.vector3d(1.05, 1.05, 1.05)
        roughness: 0.16
        cullMode: Material.NoCulling
    }

    // Componente de botón Apple HIG compacto (sin recorte ni contraste roto)
    component HigButton: Rectangle {
        property string text: ""
        property bool active: false
        signal clicked()
        implicitHeight: 28
        implicitWidth: lbl.implicitWidth + 18
        radius: 7
        color: active ? accentBlue : (ma.containsMouse ? (darkTheme ? "#2C303A" : "#E5E7EC") : (darkTheme ? "#22252D" : "#FFFFFF"))
        border.color: active ? accentBlue : hairline
        border.width: 1
        Label {
            id: lbl
            anchors.centerIn: parent
            text: parent.text
            font.pixelSize: 11
            font.weight: active ? Font.DemiBold : Font.Medium
            color: active ? "#FFFFFF" : fgMain
        }
        MouseArea {
            id: ma
            anchors.fill: parent
            hoverEnabled: true
            cursorShape: Qt.PointingHandCursor
            onClicked: parent.clicked()
        }
    }

    function wireRuntimeNodes(root) {
        var info = bridge.discoverGlbNodes(root)
        var i
        for (i = 0; i < info.scopeModels.length; ++i) info.scopeModels[i].materials = [scopeMat]
        for (i = 0; i < info.dmmModels.length; ++i) info.dmmModels[i].materials = [dmmMat]
        for (i = 0; i < info.hantekModels.length; ++i) info.hantekModels[i].materials = [hantekMat]
        for (i = 0; i < info.glassModels.length; ++i) info.glassModels[i].materials = [glassOverlayMat]
        probePivotNode = info.probePivot
        ch1KnobNode = info.ch1Knob
        hkJogNode = info.hkJog
    }

    function sync3dRig() {
        if (probePivotNode) probePivotNode.eulerRotation = Qt.vector3d(0, bridge.probeAngleDeg, 0)
        if (ch1KnobNode) ch1KnobNode.eulerRotation = Qt.vector3d(0, 0, bridge.ch1KnobDeg)
    }

    Connections {
        target: bridge
        function onStateChanged() { sync3dRig() }
    }

    function setCameraView(name, instant) {
        activeView = name
        if (name === "Mesa") {
            camOrigin.position = Qt.vector3d(0.18, 0.09, 0.02)
            camOrigin.eulerRotation = Qt.vector3d(-24, -20, 0)
            cam.position = Qt.vector3d(0, 0, 2.08)
        } else if (name === "GDS-1202B") {
            camOrigin.position = Qt.vector3d(-0.10, 0.115, -0.09)
            camOrigin.eulerRotation = Qt.vector3d(-5, 0, 0)
            cam.position = Qt.vector3d(0, 0, 0.64)
        } else if (name === "GDM-8341") {
            camOrigin.position = Qt.vector3d(0.51, 0.11, -0.02)
            camOrigin.eulerRotation = Qt.vector3d(-10, 9, 0)
            cam.position = Qt.vector3d(0, 0, 0.58)
        } else if (name === "GPE-2323") {
            camOrigin.position = Qt.vector3d(0.86, 0.09, -0.04)
            camOrigin.eulerRotation = Qt.vector3d(-9, -20, 0)
            cam.position = Qt.vector3d(0, 0, 0.54)
        } else if (name === "Hantek") {
            camOrigin.position = Qt.vector3d(-0.73, 0.075, -0.14)
            camOrigin.eulerRotation = Qt.vector3d(-8, -16, 0)
            cam.position = Qt.vector3d(0, 0, 0.56)
        } else if (name === "Protoboard") {
            camOrigin.position = Qt.vector3d(-0.17, 0.02, 0.24)
            camOrigin.eulerRotation = Qt.vector3d(-54, 4, 0)
            cam.position = Qt.vector3d(0, 0, 0.34)
        }
    }

    Component.onCompleted: setCameraView(activeView, true)

    View3D {
        id: view3d
        anchors.fill: parent

        environment: SceneEnvironment {
            backgroundMode: SceneEnvironment.Color
            clearColor: darkTheme ? "#161A22" : "#D6DAE2"
            antialiasingMode: SceneEnvironment.MSAA
            antialiasingQuality: SceneEnvironment.High
            lightProbe: null
        }

        // Iluminación calibrada de laboratorio universitario (sin quemar blancos)
        DirectionalLight {
            eulerRotation.x: -44
            eulerRotation.y: 36
            brightness: 0.72
            color: "#FFF7EC"
            ambientColor: "#2C323E"
            castsShadow: true
            shadowMapQuality: Light.ShadowMapQualityHigh
            shadowFactor: 45
        }
        DirectionalLight {
            eulerRotation.x: -24
            eulerRotation.y: -140
            brightness: 0.30
            color: "#D0E0FF"
        }
        PointLight {
            position: Qt.vector3d(-0.2, 1.45, 0.55)
            brightness: 0.42
            color: "#FFFFFF"
            quadraticFade: 0.35
        }

        Node {
            id: camOrigin
            position: Qt.vector3d(-0.14, 0.09, 0.02)
            eulerRotation: Qt.vector3d(-24, -28, 0)

            PerspectiveCamera {
                id: cam
                position: Qt.vector3d(0, 0, 1.72)
                clipNear: 0.02
                clipFar: 25.0
                fieldOfView: 40
            }
        }

        OrbitCameraController {
            origin: camOrigin
            camera: cam
            panEnabled: true
        }

        RuntimeLoader {
            id: labScene
            source: sceneGlbUrl
            onStatusChanged: {
                if (status === RuntimeLoader.Success) {
                    win.sceneReady = true
                    shotDelay.restart()
                }
            }
        }

        // 3 pantallas vivas 60 FPS alineadas exactamente con screen_anchors.json + pickable hotspots
        Model {
            id: liveScopeScreen
            source: "#Rectangle"
            position: Qt.vector3d(screenAnchors.scope.pos[0], screenAnchors.scope.pos[1], screenAnchors.scope.pos[2])
            rotation: Qt.quaternion(screenAnchors.scope.quat[0], screenAnchors.scope.quat[1], screenAnchors.scope.quat[2], screenAnchors.scope.quat[3])
            scale: Qt.vector3d(screenAnchors.scope.size[0] / 100.0, screenAnchors.scope.size[1] / 100.0, 1.0)
            pickable: true
            objectName: "BTN_Measure"
            materials: [scopeMat]
        }
        Model {
            id: liveDmmScreen
            source: "#Rectangle"
            position: Qt.vector3d(screenAnchors.dmm.pos[0], screenAnchors.dmm.pos[1], screenAnchors.dmm.pos[2])
            rotation: Qt.quaternion(screenAnchors.dmm.quat[0], screenAnchors.dmm.quat[1], screenAnchors.dmm.quat[2], screenAnchors.dmm.quat[3])
            scale: Qt.vector3d(screenAnchors.dmm.size[0] / 100.0, screenAnchors.dmm.size[1] / 100.0, 1.0)
            pickable: true
            objectName: "GDM_B1_0"
            materials: [dmmMat]
        }
        Model {
            id: liveHantekScreen
            source: "#Rectangle"
            position: Qt.vector3d(screenAnchors.hantek.pos[0], screenAnchors.hantek.pos[1], screenAnchors.hantek.pos[2])
            rotation: Qt.quaternion(screenAnchors.hantek.quat[0], screenAnchors.hantek.quat[1], screenAnchors.hantek.quat[2], screenAnchors.hantek.quat[3])
            scale: Qt.vector3d(screenAnchors.hantek.size[0] / 100.0, screenAnchors.hantek.size[1] / 100.0, 1.0)
            pickable: true
            objectName: "HK_G_Wave"
            materials: [hantekMat]
        }
        Model {
            id: livePsuScreen
            visible: screenAnchors.psu !== undefined
            source: "#Rectangle"
            position: screenAnchors.psu ? Qt.vector3d(screenAnchors.psu.pos[0], screenAnchors.psu.pos[1], screenAnchors.psu.pos[2]) : Qt.vector3d(0,0,0)
            rotation: screenAnchors.psu ? Qt.quaternion(screenAnchors.psu.quat[0], screenAnchors.psu.quat[1], screenAnchors.psu.quat[2], screenAnchors.psu.quat[3]) : Qt.quaternion(1,0,0,0)
            scale: screenAnchors.psu ? Qt.vector3d(screenAnchors.psu.size[0] / 100.0, screenAnchors.psu.size[1] / 100.0, 1.0) : Qt.vector3d(1,1,1)
            pickable: true
            objectName: "GPE_BTN_ONOFF"
            materials: [psuMat]
        }
    }

    Timer {
        id: shotDelay
        interval: 260
        repeat: false
        onTriggered: {
            if (win.sceneReady && shotOutPath.length > 0) {
                bridge.saveWindowShot(win, shotOutPath)
            }
        }
    }

    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.LeftButton
        hoverEnabled: true
        propagateComposedEvents: true
        onPositionChanged: (mouse) => {
            var res = view3d.pick(mouse.x, mouse.y)
            hoverText = (res.objectHit && res.objectHit.objectName) ? res.objectHit.objectName : ""
            mouse.accepted = false
        }
        onPressed: (mouse) => {
            var res = view3d.pick(mouse.x, mouse.y)
            if (res.objectHit && res.objectHit.objectName) {
                var name = res.objectHit.objectName
                if (name.indexOf("KNOB") >= 0 || name.indexOf("BTN") >= 0 || name.indexOf("SOFTKEY") >= 0 ||
                    name.indexOf("GDM_B") >= 0 || name.indexOf("GDM_PLUG") >= 0 ||
                    name.indexOf("HK_G") >= 0 || name.indexOf("HK_JOG") >= 0 || name.indexOf("HK_OUT") >= 0 ||
                    name.indexOf("SONDA") >= 0 || name.indexOf("PROBE") >= 0) {
                    bridge.handlePick(name)
                    if (hkJogNode && name.indexOf("HK_") >= 0) hkJogNode.eulerRotation.z += 24
                    mouse.accepted = true
                    return
                }
            }
            mouse.accepted = false
        }
    }

    // Barra superior Apple HIG flotante
    Rectangle {
        id: topBar
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.margins: 12
        height: 48
        radius: 12
        color: bgCard
        border.color: hairline
        border.width: 1

        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: 12
            anchors.rightMargin: 12
            spacing: 8

            Label {
                text: "Lab Electrónica TEC"
                font.pixelSize: 13
                font.weight: Font.DemiBold
                color: fgMain
            }

            Rectangle { width: 1; height: 22; color: hairline }

            Repeater {
                model: ["Mesa", "Hantek", "GDS-1202B", "GDM-8341", "GPE-2323", "Protoboard"]
                delegate: HigButton {
                    text: modelData
                    active: activeView === modelData
                    onClicked: setCameraView(modelData, false)
                }
            }

            Item { Layout.fillWidth: true }

            ComboBox {
                id: presetBox
                Layout.preferredWidth: 210
                model: [
                    "0 · Divisor 10V / 1M / 1M",
                    "1 · RC tau = 1s (0.2 Hz)",
                    "2 · Puente Wheatstone",
                    "3 · Rectificador 1N4148",
                    "4 · Límite corriente CC"
                ]
                currentIndex: bridge.presetId
                onActivated: bridge.setPreset(currentIndex)
            }

            ComboBox {
                Layout.preferredWidth: 118
                model: ["Real", "Aprendizaje", "Diagnóstico"]
                currentIndex: bridge.opMode
                onActivated: bridge.setOpMode(currentIndex)
            }

            HigButton { text: "Guardar"; onClicked: saveDlg.open() }
            HigButton { text: "Cargar"; onClicked: loadDlg.open() }
            HigButton { text: darkTheme ? "Claro" : "Oscuro"; onClicked: darkTheme = !darkTheme }
            HigButton { text: drawerOpen ? "Ocultar panel" : "Panel"; onClicked: drawerOpen = !drawerOpen }
        }
    }

    // Panel lateral derecho Apple HIG (tarjetas limpias, sin recortes, contraste Light/Dark)
    Rectangle {
        visible: drawerOpen
        anchors.top: topBar.bottom
        anchors.bottom: parent.bottom
        anchors.right: parent.right
        anchors.margins: 12
        width: 356
        radius: 14
        color: bgCard
        border.color: hairline
        border.width: 1

        ScrollView {
            anchors.fill: parent
            anchors.margins: 12
            clip: true

            ColumnLayout {
                width: 330
                spacing: 10

                // 1. GW Instek GDS-1202B
                Rectangle {
                    Layout.fillWidth: true
                    implicitHeight: gdsCol.implicitHeight + 20
                    radius: 11; color: bgSub; border.color: hairline; border.width: 1
                    ColumnLayout {
                        id: gdsCol
                        anchors.fill: parent; anchors.margins: 10; spacing: 7
                        Label { text: "Osciloscopio GW Instek GDS-1202B"; font.pixelSize: 12; font.weight: Font.DemiBold; color: fgMain }
                        Flow {
                            Layout.fillWidth: true; spacing: 6
                            Label { text: "Sonda CH1:"; color: fgMuted; font.pixelSize: 11; height: 28; verticalAlignment: Text.AlignVCenter }
                            HigButton { text: "Off"; active: bridge.probe1 === "off"; onClicked: bridge.setProbe("off") }
                            HigButton { text: "1× (1M)"; active: bridge.probe1 === "1x"; onClicked: bridge.setProbe("1x") }
                            HigButton { text: "10× (10M)"; active: bridge.probe1 === "10x"; onClicked: bridge.setProbe("10x") }
                        }
                        Flow {
                            Layout.fillWidth: true; spacing: 6
                            Label { text: "Pantalla:"; color: fgMuted; font.pixelSize: 11; height: 28; verticalAlignment: Text.AlignVCenter }
                            HigButton { text: "1×"; active: bridge.screenAttn1 === 1; onClicked: bridge.setScreenAttn(1) }
                            HigButton { text: "10×"; active: bridge.screenAttn1 === 10; onClicked: bridge.setScreenAttn(10) }
                            HigButton { text: "Autoset"; onClicked: bridge.toggleScopeFlag("autoset") }
                            HigButton { text: bridge.scopeRun ? "Stop" : "Run"; onClicked: bridge.toggleScopeFlag("run") }
                        }
                        Flow {
                            Layout.fillWidth: true; spacing: 6
                            HigButton { text: "AC/DC/GND"; onClicked: bridge.cycleScopeCoupling() }
                            HigButton { text: "20MHz"; active: bridge.bwLimit; onClicked: bridge.toggleScopeFlag("bw") }
                            HigButton { text: "FFT"; active: bridge.fftOn; onClicked: bridge.toggleScopeFlag("fft") }
                            HigButton { text: "Menu"; active: bridge.measureMenu; onClicked: bridge.toggleScopeFlag("menu") }
                        }
                        RowLayout {
                            Layout.fillWidth: true; spacing: 8
                            Label { text: "V/div:"; color: fgMuted; font.pixelSize: 11 }
                            ComboBox {
                                Layout.preferredWidth: 88
                                model: [0.5, 1.0, 2.0, 5.0, 10.0]
                                currentIndex: Math.max(0, model.indexOf(bridge.vdiv1))
                                onActivated: bridge.setScopeVdiv(Number(model[currentIndex]))
                            }
                            Item { Layout.fillWidth: true }
                            Label {
                                text: "DC " + bridge.ch1Dc.toFixed(4) + " V"
                                font.family: "Consolas"; font.pixelSize: 12; font.weight: Font.Bold; color: accentBlue
                            }
                        }
                    }
                }

                // 2. GW Instek GDM-8341
                Rectangle {
                    Layout.fillWidth: true
                    implicitHeight: gdmCol.implicitHeight + 20
                    radius: 11; color: bgSub; border.color: hairline; border.width: 1
                    ColumnLayout {
                        id: gdmCol
                        anchors.fill: parent; anchors.margins: 10; spacing: 7
                        Label { text: "Multímetro GW Instek GDM-8341"; font.pixelSize: 12; font.weight: Font.DemiBold; color: fgMain }
                        RowLayout {
                            Layout.fillWidth: true
                            Label {
                                text: bridge.dmmText
                                font.family: "Consolas"; font.pixelSize: 16; font.weight: Font.Bold; color: fgMain
                            }
                            Item { Layout.fillWidth: true }
                            HigButton {
                                text: bridge.dmmProbes ? "Puntas: ON" : "Puntas: OFF"
                                active: bridge.dmmProbes
                                onClicked: bridge.setDmmProbes(!bridge.dmmProbes)
                            }
                        }
                        Flow {
                            Layout.fillWidth: true; spacing: 5
                            Repeater {
                                model: ["DCV", "ACV", "DCI", "OHM", "FREQ"]
                                delegate: HigButton {
                                    text: modelData
                                    active: bridge.dmmMode === modelData
                                    onClicked: bridge.setDmmMode(modelData)
                                }
                            }
                        }
                    }
                }

                // 3. Hantek HDG3000B serie
                Rectangle {
                    Layout.fillWidth: true
                    implicitHeight: hkCol.implicitHeight + 20
                    radius: 11; color: bgSub; border.color: hairline; border.width: 1
                    ColumnLayout {
                        id: hkCol
                        anchors.fill: parent; anchors.margins: 10; spacing: 7
                        Label { text: "Generador Hantek HDG3000B serie"; font.pixelSize: 12; font.weight: Font.DemiBold; color: fgMain }
                        RowLayout {
                            Layout.fillWidth: true; spacing: 6
                            HigButton {
                                text: bridge.genOn ? "Salida ON" : "Salida OFF"
                                active: bridge.genOn
                                onClicked: bridge.setGenParams(!bridge.genOn, bridge.genFreq, bridge.genVpp, bridge.genOffset, bridge.genLoad50)
                            }
                            ComboBox {
                                Layout.fillWidth: true
                                model: ["sine", "square", "triangle", "ramp", "noise"]
                                currentIndex: Math.max(0, model.indexOf(bridge.genWave))
                                onActivated: bridge.setGenWave(model[currentIndex])
                            }
                            HigButton {
                                text: "50Ω"
                                active: bridge.genLoad50
                                onClicked: bridge.setGenParams(bridge.genOn, bridge.genFreq, bridge.genVpp, bridge.genOffset, !bridge.genLoad50)
                            }
                        }
                        RowLayout {
                            Layout.fillWidth: true; spacing: 8
                            Label { text: "Frecuencia (Hz):"; color: fgMuted; font.pixelSize: 11 }
                            Item { Layout.fillWidth: true }
                            SpinBox {
                                Layout.preferredWidth: 158
                                from: 1; to: 100000; value: Math.round(bridge.genFreq); editable: true
                                onValueModified: bridge.setGenParams(bridge.genOn, value, bridge.genVpp, bridge.genOffset, bridge.genLoad50)
                            }
                        }
                        RowLayout {
                            Layout.fillWidth: true; spacing: 8
                            Label { text: "Amplitud (Vpp):"; color: fgMuted; font.pixelSize: 11 }
                            Item { Layout.fillWidth: true }
                            SpinBox {
                                Layout.preferredWidth: 158
                                from: 1; to: 20; value: Math.round(bridge.genVpp); editable: true
                                onValueModified: bridge.setGenParams(bridge.genOn, bridge.genFreq, value, bridge.genOffset, bridge.genLoad50)
                            }
                        }
                    }
                }

                // 4. Fuente DC GW Instek GPE-2323 (0-32 V / 3 A)
                Rectangle {
                    Layout.fillWidth: true
                    implicitHeight: psuCol.implicitHeight + 20
                    radius: 11; color: bgSub; border.color: hairline; border.width: 1
                    ColumnLayout {
                        id: psuCol
                        anchors.fill: parent; anchors.margins: 10; spacing: 7
                        Label { text: "Fuente DC GW Instek GPE-2323"; font.pixelSize: 12; font.weight: Font.DemiBold; color: fgMain }
                        RowLayout {
                            Layout.fillWidth: true; spacing: 6
                            HigButton {
                                text: bridge.psuOn ? "ON" : "OFF"
                                active: bridge.psuOn
                                onClicked: bridge.setPsuParams(!bridge.psuOn, bridge.psuVoltage, bridge.psuIlimit)
                            }
                            Label {
                                text: bridge.psuCC ? "Modo CC" : "Modo CV"
                                color: bridge.psuCC ? "#FF9F0A" : "#30D158"
                                font.weight: Font.DemiBold; font.pixelSize: 11
                            }
                            Item { Layout.fillWidth: true }
                            Label { text: "CH1 0–32V / 3A"; font.pixelSize: 10; color: fgMuted }
                        }
                        RowLayout {
                            Layout.fillWidth: true; spacing: 8
                            Label { text: "V:"; color: fgMuted; font.pixelSize: 11 }
                            Slider {
                                Layout.fillWidth: true; from: 0; to: 32; stepSize: 0.5; value: bridge.psuVoltage
                                onMoved: bridge.setPsuParams(bridge.psuOn, value, bridge.psuIlimit)
                            }
                            Label { text: bridge.psuVoltage.toFixed(1) + " V"; font.family: "Consolas"; color: fgMain }
                        }
                    }
                }

                // 5. Protoboard y metrología (Aprendizaje / Diagnóstico)
                Rectangle {
                    visible: bridge.opMode > 0
                    Layout.fillWidth: true
                    implicitHeight: diagCol.implicitHeight + 20
                    radius: 11; color: bgSub; border.color: hairline; border.width: 1
                    ColumnLayout {
                        id: diagCol
                        anchors.fill: parent; anchors.margins: 10; spacing: 6
                        Label {
                            text: bridge.opMode === 2 ? "Diagnóstico MNA+BE y Térmica" : "Metrología y Protoboard"
                            font.pixelSize: 12; font.weight: Font.DemiBold; color: fgMain
                        }
                        Flow {
                            Layout.fillWidth: true; spacing: 6
                            HigButton { text: "+ R 1MΩ (nodo)"; onClicked: bridge.addComponent("R", "H:4:6", "H:4:11", 1000000.0) }
                            HigButton { text: "+ R 10kΩ"; onClicked: bridge.addComponent("R", "H:4:6", "H:4:11", 10000.0) }
                        }
                        Repeater {
                            model: bridge.diagsList
                            delegate: Label {
                                text: modelData.id + ": " + Number(modelData.v).toFixed(3) + " V · " + Number(modelData.tempC).toFixed(1) + " °C"
                                font.family: "Consolas"; font.pixelSize: 11
                                color: modelData.damaged ? "#FF453A" : (modelData.hot ? "#FF9F0A" : fgMain)
                            }
                        }
                    }
                }
            }
        }
    }

    // Barra inferior mínima de estado
    Rectangle {
        id: statusPill
        anchors.bottom: parent.bottom
        anchors.left: parent.left
        anchors.margins: 12
        height: 32
        width: statusRow.implicitWidth + 24
        radius: 10
        color: bgCard
        border.color: hairline
        border.width: 1

        RowLayout {
            id: statusRow
            anchors.centerIn: parent
            spacing: 10
            Label {
                text: hoverText.length > 0 ? ("3D: " + hoverText) : bridge.statusNotice
                font.pixelSize: 11; color: fgMain
            }
            Label {
                visible: bridge.warningsList.length > 0
                text: bridge.warningsList.join(" · ")
                font.pixelSize: 11; color: "#FF9F0A"
            }
        }
    }
}
