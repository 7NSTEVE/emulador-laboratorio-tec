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
    title: "Emulador de Laboratorio TEC EL-2110 — Vista 3D en Tiempo Real"
    property bool darkTheme: initialDark
    readonly property color bgCard: darkTheme ? Qt.rgba(0.11, 0.12, 0.14, 0.90) : Qt.rgba(0.97, 0.98, 0.99, 0.92)
    readonly property color bgSub: darkTheme ? Qt.rgba(0.16, 0.17, 0.21, 0.90) : Qt.rgba(0.93, 0.94, 0.96, 0.94)
    readonly property color hairline: darkTheme ? Qt.rgba(1, 1, 1, 0.14) : Qt.rgba(0, 0, 0, 0.10)
    readonly property color fgMain: darkTheme ? "#F2F4F8" : "#1D1D1F"
    readonly property color fgMuted: darkTheme ? "#9EA7B5" : "#636366"
    readonly property color accentBlue: "#0A84FF"
    minimumWidth: 640
    minimumHeight: 480
    readonly property bool compact: width < 1380
    property bool drawerOpen: initialDrawerOpen
    property bool aiPanelOpen: false
    property bool labsPanelOpen: false
    property bool schematicPanelOpen: false
    property bool arduinoPanelOpen: false
    property bool arduinoAutoRun: false
    onSchematicPanelOpenChanged: bridge.setSchematicPanelActive(schematicPanelOpen)
    function toggleLeftPanel(which) {
        aiPanelOpen = (which === "ai") ? !aiPanelOpen : false
        labsPanelOpen = (which === "labs") ? !labsPanelOpen : false
        schematicPanelOpen = (which === "schematic") ? !schematicPanelOpen : false
        arduinoPanelOpen = (which === "arduino") ? !arduinoPanelOpen : false
    }
    property string selectedAiProvider: liveMcp ? liveMcp.activeAiProvider : "google"
    property string hoverText: ""
    property string hoverControlId: ""
    property string activeView: initialCamera || "Mesa"
    property bool sceneReady: false
    property int loadedControlsCount: 0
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
        onAccepted: bridge.exportKiCadSchematic(selectedFile)
    }
    FileDialog {
        id: svgDlg
        fileMode: FileDialog.SaveFile
        nameFilters: ["Esquemático 2D SVG (*.svg)"]
        onAccepted: bridge.exportSchematicSvgFile(selectedFile)
    }
    Timer {
        id: arduinoTimer
        interval: 120
        repeat: true
        running: win.arduinoAutoRun && win.arduinoPanelOpen
        onTriggered: bridge.arduinoStep(0.1)
    }
    Shortcut { sequences: [StandardKey.Undo]; onActivated: bridge.undo() }
    Shortcut { sequences: [StandardKey.Redo]; onActivated: bridge.redo() }

    Texture {
        id: studioIblTex
        source: studioIblUrl
    }

    // Texturas dinámicas GPU (generateMipmaps: false y filtrado lineal para nitidez tipográfica)
    Texture {
        id: scopeTex
        textureData: scopeTexData
        generateMipmaps: false
        mipFilter: Texture.None
        minFilter: Texture.Linear
        magFilter: Texture.Linear
    }
    Texture {
        id: dmmTex
        textureData: dmmTexData
        generateMipmaps: false
        mipFilter: Texture.None
        minFilter: Texture.Linear
        magFilter: Texture.Linear
    }
    Texture {
        id: hantekTex
        textureData: hantekTexData
        generateMipmaps: false
        mipFilter: Texture.None
        minFilter: Texture.Linear
        magFilter: Texture.Linear
    }
    Texture {
        id: psuTex
        textureData: psuTexData
        generateMipmaps: false
        mipFilter: Texture.None
        minFilter: Texture.Linear
        magFilter: Texture.Linear
    }

    PrincipledMaterial {
        id: scopeMat
        baseColor: "#040812"
        baseColorMap: scopeTex
        emissiveMap: scopeTex
        emissiveFactor: Qt.vector3d(1.45, 1.45, 1.45)
        roughness: 0.18
        cullMode: Material.NoCulling
    }
    PrincipledMaterial {
        id: dmmMat
        baseColor: "#140c18"
        baseColorMap: dmmTex
        emissiveMap: dmmTex
        emissiveFactor: Qt.vector3d(1.65, 1.65, 1.65)
        roughness: 0.14
        cullMode: Material.NoCulling
    }
    PrincipledMaterial {
        id: hantekMat
        baseColor: "#0d1018"
        baseColorMap: hantekTex
        emissiveMap: hantekTex
        emissiveFactor: Qt.vector3d(1.45, 1.45, 1.45)
        roughness: 0.16
        cullMode: Material.NoCulling
    }
    PrincipledMaterial {
        id: psuMat
        baseColor: "#080a0e"
        baseColorMap: psuTex
        emissiveMap: psuTex
        emissiveFactor: Qt.vector3d(1.65, 1.65, 1.65)
        roughness: 0.14
        cullMode: Material.NoCulling
    }
    PrincipledMaterial {
        id: boardLegendMat
        baseColorMap: Texture {
            textureData: boardLegendData
            generateMipmaps: true
            mipFilter: Texture.Linear
            minFilter: Texture.Linear
        }
        roughness: 0.73
        alphaMode: PrincipledMaterial.Mask
        alphaCutoff: 0.5
    }

    component HigButton: Rectangle {
        property string text: ""
        property bool active: false
        readonly property bool hovered: ma.containsMouse
        signal clicked()
        implicitHeight: 27
        implicitWidth: lbl.implicitWidth + 16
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
        var res = view3d.pick(px, py)
        if (!res.objectHit) return ""
        return res.objectHit.objectName ? res.objectHit.objectName : "<unnamed>"
    }

    function projectWorldToViewport(wx, wy, wz) {
        var p = view3d.mapFrom3DScene(Qt.vector3d(wx, wy, wz))
        return p.x.toFixed(2) + "," + p.y.toFixed(2)
    }

    function cameraSummary() {
        return camOrigin.eulerRotation.x.toFixed(2) + "," + camOrigin.eulerRotation.y.toFixed(2) + "," + cam.position.z.toFixed(3)
    }

    function setCameraOrbit(pitch, yaw, dist) {
        if (pitch !== undefined && !isNaN(pitch)) camOrigin.eulerRotation.x = Math.max(-85, Math.min(10, Number(pitch)))
        if (yaw !== undefined && !isNaN(yaw)) camOrigin.eulerRotation.y = Number(yaw)
        if (dist !== undefined && !isNaN(dist) && Number(dist) > 0.05) {
            nominalDistance = Math.max(0.15, Math.min(4.5, Number(dist)))
            zoomFactor = 1
        }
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
    function setCameraView(name, instant) {
        hoverText = ""
        hoverControlId = ""
        bridge.clearBoardHover()
        zoomFactor = 1
        activeView = name
        if (name === "Mesa") {
            camOrigin.position = Qt.vector3d(0.04, 0.075, 0.045)
            camOrigin.eulerRotation = Qt.vector3d(-26, -4, 0)
            nominalDistance = 1.88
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
        }
    }

    Component.onCompleted: setCameraView(activeView, true)

    View3D {
        id: view3d
        anchors.fill: parent
        anchors.rightMargin: drawerOpen ? 352 : 0
        camera: cam

        environment: ExtendedSceneEnvironment {
            backgroundMode: SceneEnvironment.Color
            clearColor: darkTheme ? "#1B2029" : "#CFD8E4"
            antialiasingMode: SceneEnvironment.MSAA
            antialiasingQuality: SceneEnvironment.Medium
            lightProbe: studioIblUrl.length > 0 ? studioIblTex : null
            probeExposure: 0.9
            tonemapMode: ExtendedSceneEnvironment.TonemapModeFilmic
            exposure: 0.69
            ditheringEnabled: true
            aoStrength: 55
            aoDistance: 0.024
            aoSoftness: 42
            aoBias: 0.0006
            aoSampleRate: 2
        }

        // Iluminación PBR calibrada con sombras de contacto suaves en la mesa
        DirectionalLight {
            eulerRotation.x: -48
            eulerRotation.y: 34
            brightness: 1.15
            color: "#FFF7EC"
            ambientColor: "#252735"
            castsShadow: true
            shadowMapQuality: Light.ShadowMapQualityHigh
            shadowFactor: 88
            shadowBias: 0.0009
            shadowMapFar: 4.0
            softShadowQuality: Light.PCF4
        }
        DirectionalLight {
            eulerRotation.x: -28
            eulerRotation.y: -135
            brightness: 0.38
            color: "#D8E6FF"
        }
        PointLight {
            position: Qt.vector3d(-0.1, 1.35, 0.45)
            brightness: 0.52
            color: "#FFFFFF"
            quadraticFade: 0.28
        }

        Node {
            id: camOrigin
            position: Qt.vector3d(0.04, 0.075, 0.045)
            eulerRotation: Qt.vector3d(-26, -4, 0)

            PerspectiveCamera {
                id: cam
                position: Qt.vector3d(0, 0, nominalDistance * zoomFactor * fit)
                clipNear: 0.02
                clipFar: 10.0
                fieldOfView: 38
            }
        }

        OrbitCameraController {
            id: orbitCtrl
            origin: camOrigin
            camera: cam
            mouseEnabled: false
            panEnabled: true
        }

        // Chasis estáticos + mesa/pared/hoja EL-2110
        RuntimeLoader {
            id: labScene
            source: sceneGlbUrl
            onStatusChanged: {
                if (status === RuntimeLoader.Success) {
                    bridge.markChassisPickable(this)
                    win.sceneReady = true
                    if (shotDelay.interval > 0) shotDelay.restart()
                }
            }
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
            receivesShadows: false
            pickable: true
            objectName: "PB_SURFACE"
            materials: [boardLegendMat]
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


        // Controles físicos 3D individuales (H03 + H04: picking 1-a-1 + animación mecánica en eje real)
        Repeater3D {
            model: sceneControls
            delegate: Node {
                objectName: modelData.id
                position: Qt.vector3d(modelData.px, modelData.py, modelData.pz)
                rotation: Qt.quaternion(modelData.qw, modelData.qx, modelData.qy, modelData.qz)

                Node {
                    id: animNode
                    readonly property bool isKnob: modelData.kind === "knob"
                    readonly property bool depressed: !isKnob && bridge.screenTick >= 0 && bridge.controlDepressed(modelData.id)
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
            // Black CH1/2 key absent from the base mesh. Its top is under the
            // printed overlay; the dedicated pick rectangle uses the same datum.
            Model {
                source: "#Cube"
                position: Qt.vector3d(.080, -.053, -.0017)
                scale: Qt.vector3d(.00015, .00008, .00004)
                pickable: false
                materials: [PrincipledMaterial { baseColor: "#242326"; roughness: .67 }]
            }
            Model {
                source: "#Rectangle"
                position: Qt.vector3d(.054, -.004, .00245)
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
                source: modelData.kind === "sphere" ? "#Sphere" : "#Cylinder"
                position: Qt.vector3d(modelData.px, modelData.py, modelData.pz)
                rotation: Qt.quaternion(modelData.qw, modelData.qx, modelData.qy, modelData.qz)
                scale: modelData.kind === "sphere"
                    ? Qt.vector3d(modelData.rad / 50.0, modelData.rad / 50.0, modelData.rad / 50.0)
                    : Qt.vector3d(modelData.rad / 50.0, modelData.len / 100.0, modelData.rad / 50.0)
                pickable: false
                materials: [
                    PrincipledMaterial {
                        baseColor: modelData.color
                        emissiveFactor: Qt.vector3d(modelData.er || 0, modelData.eg || 0, modelData.eb || 0)
                        metalness: modelData.metal
                        roughness: modelData.rough
                    }
                ]
            }
        }

        // Hovering must not reconstruct the instruments and cables for each hole.
        Repeater3D {
            model: [bridge.hoveredHole, bridge.pendingHoleA]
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

    // Manejador unificado de eventos de ratón/rueda/arrastre 3D (H02 + H03 + H06)
    MouseArea {
        id: viewportMouse
        // One pointer can hold SET VIEW or ON/OFF while moving to POWER.
        property string psuBootKey: ""
        onCanceled: { psuBootKey = ""; bridge.endPanelHold(true); dragKnobId = ""; orbitActive = false; orbitCtrl.enabled = true }
        onExited: { hoverText = ""; hoverControlId = ""; bridge.clearBoardHover() }
        anchors.fill: view3d
        z: 1
        acceptedButtons: Qt.LeftButton
        hoverEnabled: true
        propagateComposedEvents: true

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
                var odx = mouse.x - orbitLastX
                var ody = mouse.y - orbitLastY
                orbitLastX = mouse.x
                orbitLastY = mouse.y
                if (mouse.modifiers & Qt.ControlModifier) {
                    var sc = cam.position.z * 0.0018
                    camOrigin.position = camOrigin.position.plus(camOrigin.right.times(-odx * sc)).plus(camOrigin.up.times(ody * sc))
                } else {
                    camOrigin.eulerRotation.y -= odx * 0.24
                    camOrigin.eulerRotation.x = Math.max(-85, Math.min(10, camOrigin.eulerRotation.x - ody * 0.18))
                }
                mouse.accepted = true
                return
            }
            var res = view3d.pick(mouse.x, mouse.y)
            if (!res.objectHit || res.objectHit.objectName !== "PB_SURFACE")
                bridge.clearBoardHover()
            if (res.objectHit && res.objectHit.objectName) {
                var nm = res.objectHit.objectName
                if (nm === "PB_SURFACE") {
                    bridge.hoverBreadboardPoint(res.scenePosition.x, res.scenePosition.y, res.scenePosition.z)
                    hoverControlId = ""
                    hoverText = bridge.hoveredHole.length > 0
                        ? ("Protoboard: " + bridge.holeLabel(bridge.hoveredHole) + " (Herramienta: " + bridge.activeTool + ")")
                        : "Protoboard doble"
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
                if (!bridge.psuPower && (name === "GPE_BTN_SETVIEW" || name === "GPE_BTN_OUTPUT")) {
                    psuBootKey = name
                    bridge.activateControl(name, 1) // record the held key; no output change
                    mouse.accepted = true
                    return
                }
                if (name === "PB_SURFACE") {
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
                    orbitCtrl.enabled = false
                    mouse.accepted = true
                    return
                }
                if (name.indexOf("_BTN_") >= 0 || name.indexOf("_SIDE_") >= 0 || name.indexOf("_SK_") >= 0 || name.indexOf("_JACK_") >= 0) {
                    if (name === "GPE_BTN_SETVIEW" || name === "GDM_BTN_HOLD" || name === "GDM_BTN_2ND") {
                        bridge.beginPanelHold(name)
                    }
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
                orbitCtrl.enabled = true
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
                    if (wheel.angleDelta.y !== 0)
                        bridge.activateControl(nm, wheel.angleDelta.y > 0 ? 1 : -1)
                    wheel.accepted = true
                    return
                }
            }
            var dz = -wheel.angleDelta.y * 0.0008
            zoomFactor = Math.max(0.12, Math.min(3.0, zoomFactor * Math.exp(dz)))
            wheel.accepted = true
        }
    }

    // Barra superior Apple HIG flotante
    Rectangle {
        id: topBar
        z: 3
        MouseArea { anchors.fill: parent; hoverEnabled: true; onWheel: wheel => wheel.accepted = true }
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.margins: 10
        height: compact ? 86 : 44
        radius: 11
        color: bgCard
        border.color: hairline
        border.width: 1

        RowLayout {
            anchors.left: parent.left
            anchors.leftMargin: 10
            y: (44 - height) / 2
            spacing: 6

            Label {
                text: "TEC EL-2110"
                font.pixelSize: 13
                font.weight: Font.DemiBold
                color: fgMain
            }

            Rectangle { width: 1; height: 20; color: hairline }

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
            anchors.right: parent.right
            anchors.rightMargin: 10
            y: (compact ? 42 : 0) + (44 - height) / 2
            spacing: 6

            ComboBox {
                id: presetBox
                Layout.preferredWidth: compact ? 168 : 196
                model: [
                    "0 · Divisor 10V / 1M / 1M",
                    "1 · RC tau = 1s (0.2 Hz)",
                    "2 · Puente Wheatstone",
                    "3 · Rectificador 1N4148",
                    "4 · Límite corriente CC",
                    "5 · Dos señales / 50 Ω",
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
                currentIndex: bridge.presetId
                onActivated: bridge.setPreset(currentIndex)
            }

            ComboBox {
                Layout.preferredWidth: 114
                model: ["Real", "Aprendizaje", "Diagnóstico"]
                currentIndex: bridge.opMode
                onActivated: bridge.setOpMode(currentIndex)
            }

            HigButton { text: "↶"; active: bridge.canUndo; onClicked: bridge.undo() }
            HigButton { text: "↷"; active: bridge.canRedo; onClicked: bridge.redo() }
            HigButton { text: "Guardar"; onClicked: saveDlg.open() }
            HigButton { text: "Cargar"; onClicked: loadDlg.open() }
            HigButton { text: darkTheme ? "Claro" : "Oscuro"; onClicked: darkTheme = !darkTheme }
            HigButton { objectName: "btnLabsPanel"; text: "Labs"; active: labsPanelOpen; onClicked: win.toggleLeftPanel("labs") }
            HigButton { objectName: "btnSchematicPanel"; text: "2D/KiCad"; active: schematicPanelOpen; onClicked: win.toggleLeftPanel("schematic") }
            HigButton { objectName: "btnArduinoPanel"; text: "Arduino"; active: arduinoPanelOpen; onClicked: win.toggleLeftPanel("arduino") }
            HigButton { text: "IA & MCP"; active: aiPanelOpen; onClicked: win.toggleLeftPanel("ai") }
            HigButton { objectName: "toggleControls"; text: drawerOpen ? "Vista limpia" : "Controles"; active: !drawerOpen; onClicked: drawerOpen = !drawerOpen }
        }
    }

    // Panel izquierdo colapsable: Agente IA Interno, Rotador de API Keys (estilo Servulus) y Puente MCP en Vivo
    Rectangle {
        id: aiPanel
        z: 5
        visible: aiPanelOpen
        anchors.top: topBar.bottom
        anchors.bottom: statusPill.top
        anchors.left: parent.left
        anchors.margins: 10
        width: 360
        radius: 13
        color: bgCard
        border.color: hairline
        border.width: 1
        property int aiRev: 0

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
                width: 338
                spacing: 8

                Rectangle {
                    Layout.fillWidth: true
                    implicitHeight: mcpCol.implicitHeight + 16
                    radius: 10; color: bgSub; border.color: hairline; border.width: 1
                    ColumnLayout {
                        id: mcpCol
                        anchors.fill: parent; anchors.margins: 8; spacing: 5
                        RowLayout {
                            Layout.fillWidth: true
                            Rectangle { width: 9; height: 9; radius: 5; color: (liveMcp && liveMcp.mcpListening) ? "#30D158" : "#FF9F0A" }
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
                            font.family: "Consolas"; font.pixelSize: 10; color: fgMuted; wrapMode: Text.Wrap
                            Layout.fillWidth: true
                        }
                    }
                }

                Rectangle {
                    Layout.fillWidth: true
                    implicitHeight: provCol.implicitHeight + 16
                    radius: 10; color: bgSub; border.color: hairline; border.width: 1
                    ColumnLayout {
                        id: provCol
                        anchors.fill: parent; anchors.margins: 8; spacing: 6
                        RowLayout {
                            Layout.fillWidth: true
                            Label { text: "Proveedores IA & Rotador API Keys"; font.pixelSize: 12; font.weight: Font.DemiBold; color: fgMain; Layout.fillWidth: true }
                            Label { text: liveMcp ? liveMcp.vaultBackend : ""; font.pixelSize: 9; color: "#30D158" }
                        }
                        ComboBox {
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
                            Label { text: "URL:"; font.pixelSize: 10; color: fgMuted; Layout.preferredWidth: 36 }
                            TextField { id: aiBaseUrlField; Layout.fillWidth: true; font.pixelSize: 10; placeholderText: "https://..." }
                        }
                        RowLayout {
                            Layout.fillWidth: true; spacing: 4
                            Label { text: "Mod:"; font.pixelSize: 10; color: fgMuted; Layout.preferredWidth: 36 }
                            TextField { id: aiModelField; Layout.fillWidth: true; font.pixelSize: 10; placeholderText: "modelo" }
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
                            TextField { id: aiKeyLabelField; Layout.preferredWidth: 92; font.pixelSize: 10; placeholderText: "etiqueta" }
                            TextField { id: aiKeySecretField; Layout.fillWidth: true; font.pixelSize: 10; echoMode: TextInput.Password; placeholderText: "API key (DPAPI)" }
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
                                Rectangle { width: 7; height: 7; radius: 4; color: modelData.cooling_down ? "#FF9F0A" : "#30D158" }
                                Label {
                                    text: modelData.label + " (" + modelData.masked_preview + ") · " + modelData.requests + "r/" + modelData.failures + "f"
                                          + (modelData.cooling_down ? (" [" + modelData.cooldown_remaining_s + "s]") : "")
                                    font.family: "Consolas"; font.pixelSize: 9; color: fgMain
                                    Layout.fillWidth: true; elide: Text.ElideRight
                                }
                                HigButton { text: "×"; onClicked: if (liveMcp) liveMcp.removeAiApiKey(selectedAiProvider, modelData.label) }
                            }
                        }
                    }
                }

                Rectangle {
                    Layout.fillWidth: true
                    implicitHeight: chatCol.implicitHeight + 16
                    radius: 10; color: bgSub; border.color: hairline; border.width: 1
                    ColumnLayout {
                        id: chatCol
                        anchors.fill: parent; anchors.margins: 8; spacing: 6
                        RowLayout {
                            Layout.fillWidth: true
                            Label { text: "Agente IA Interno (Control 100% Lab)"; font.pixelSize: 12; font.weight: Font.DemiBold; color: fgMain; Layout.fillWidth: true }
                            HigButton { text: "Limpiar"; onClicked: if (liveMcp) liveMcp.clearAiTranscript() }
                        }
                        Repeater {
                            model: liveMcp ? liveMcp.aiTranscript : []
                            delegate: Rectangle {
                                Layout.fillWidth: true
                                implicitHeight: msgLbl.implicitHeight + 10
                                radius: 7
                                color: modelData.role === "user" ? Qt.rgba(0.04, 0.52, 1.0, 0.16)
                                     : (modelData.role === "error" ? Qt.rgba(1.0, 0.27, 0.23, 0.18) : bgCard)
                                Label {
                                    id: msgLbl
                                    anchors.fill: parent; anchors.margins: 5
                                    text: "[" + modelData.role + (modelData.tool_calls_count ? (" · " + modelData.tool_calls_count + " tools") : "") + "] " + modelData.text
                                    font.pixelSize: 10; color: fgMain; wrapMode: Text.Wrap
                                }
                            }
                        }
                        RowLayout {
                            Layout.fillWidth: true; spacing: 4
                            TextField {
                                id: aiPromptField
                                Layout.fillWidth: true; font.pixelSize: 11
                                placeholderText: "Ej: Arma un RC 1k/100uF y mide en ngspice..."
                                onAccepted: {
                                    if (liveMcp && text.trim().length > 0) {
                                        var p = text.trim(); text = ""
                                        liveMcp.runInternalAiPrompt(p, selectedAiProvider)
                                    }
                                }
                            }
                            HigButton {
                                text: "Enviar"; active: true
                                visible: !(liveMcp && liveMcp.aiRunning)
                                onClicked: {
                                    if (liveMcp && aiPromptField.text.trim().length > 0) {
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

    // Panel izquierdo: Catálogo Oficial de 10 Prácticas TEC EL-2110 + Proyecto 1 LM3914
    Rectangle {
        id: labsPanel
        z: 5
        visible: labsPanelOpen
        anchors.top: topBar.bottom
        anchors.bottom: statusPill.top
        anchors.left: parent.left
        anchors.margins: 10
        width: 392
        radius: 13
        color: bgCard
        border.color: hairline
        border.width: 1
        property string lmMode: "bar"
        property string lmScale: "project_10v"
        property real lmVin: 5.0

        ScrollView {
            anchors.fill: parent
            anchors.margins: 10
            clip: true

            ColumnLayout {
                width: 370
                spacing: 8

                Label {
                    text: "Prácticas Oficiales TEC EL-2110 (Labs 1–10 + Proyecto 1)"
                    font.pixelSize: 13; font.weight: Font.DemiBold; color: fgMain
                    wrapMode: Text.Wrap; Layout.fillWidth: true
                }

                // Selector de práctica (14 configuraciones verificadas)
                Rectangle {
                    Layout.fillWidth: true
                    implicitHeight: labListCol.implicitHeight + 12
                    radius: 10; color: bgSub; border.color: hairline; border.width: 1
                    ColumnLayout {
                        id: labListCol
                        anchors.fill: parent; anchors.margins: 6; spacing: 4
                        Repeater {
                            model: labsPanelOpen ? bridge.tecLabsModel : []
                            delegate: Rectangle {
                                Layout.fillWidth: true
                                implicitHeight: rowLab.implicitHeight + 10
                                radius: 7
                                readonly property bool isCurrent: bridge.tecLabId === modelData.id
                                color: isCurrent ? Qt.rgba(0.04, 0.52, 1.0, 0.22) : (labMa.containsMouse ? bgCard : "transparent")
                                border.color: isCurrent ? accentBlue : hairline
                                border.width: isCurrent ? 1.2 : 0.6
                                RowLayout {
                                    id: rowLab
                                    anchors.fill: parent; anchors.margins: 5; spacing: 6
                                    Label {
                                        text: "L" + modelData.labNumber
                                        font.family: "Consolas"; font.pixelSize: 10; font.bold: true
                                        color: isCurrent ? accentBlue : fgMuted
                                        Layout.preferredWidth: 26
                                    }
                                    ColumnLayout {
                                        Layout.fillWidth: true; spacing: 1
                                        Label {
                                            text: modelData.title
                                            font.pixelSize: 11; font.weight: isCurrent ? Font.DemiBold : Font.Medium
                                            color: fgMain; elide: Text.ElideRight; Layout.fillWidth: true
                                        }
                                        Label {
                                            text: modelData.id + " · " + (modelData.pdfSource || "")
                                            font.pixelSize: 9; color: fgMuted; elide: Text.ElideRight; Layout.fillWidth: true
                                        }
                                    }
                                }
                                MouseArea {
                                    id: labMa
                                    anchors.fill: parent; hoverEnabled: true; cursorShape: Qt.PointingHandCursor
                                    onClicked: bridge.loadTecLab(modelData.id)
                                }
                            }
                        }
                    }
                }

                // Rúbrica en vivo de la práctica activa
                Rectangle {
                    visible: bridge.tecLabId.length > 0
                    Layout.fillWidth: true
                    implicitHeight: evalCol.implicitHeight + 16
                    radius: 10; color: bgSub; border.color: hairline; border.width: 1
                    ColumnLayout {
                        id: evalCol
                        anchors.fill: parent; anchors.margins: 8; spacing: 5
                        RowLayout {
                            Layout.fillWidth: true
                            Label {
                                text: "Rúbrica en vivo · " + bridge.tecLabId
                                font.pixelSize: 12; font.weight: Font.DemiBold; color: fgMain; Layout.fillWidth: true
                            }
                            Rectangle {
                                radius: 6; implicitWidth: badgeLbl.implicitWidth + 12; implicitHeight: 20
                                color: bridge.tecLabEvaluation.passed ? "#1F8A4C" : "#C97A10"
                                Label {
                                    id: badgeLbl; anchors.centerIn: parent
                                    text: bridge.tecLabEvaluation.passed
                                        ? ("PASS " + bridge.tecLabEvaluation.passedCount + "/" + bridge.tecLabEvaluation.totalCount)
                                        : ("REV " + (bridge.tecLabEvaluation.passedCount || 0) + "/" + (bridge.tecLabEvaluation.totalCount || 0))
                                    font.family: "Consolas"; font.pixelSize: 10; font.bold: true; color: "#FFFFFF"
                                }
                            }
                        }
                        Repeater {
                            model: bridge.tecLabEvaluation.checks || []
                            delegate: RowLayout {
                                Layout.fillWidth: true; spacing: 4
                                Rectangle { width: 7; height: 7; radius: 4; color: modelData.passed ? "#30D158" : "#FF453A" }
                                Label {
                                    text: modelData.label + ": " + Number(modelData.measured).toFixed(3) + " " + modelData.unit
                                          + " (esp " + Number(modelData.expected).toFixed(3) + ", err " + Number(modelData.errorPct).toFixed(2) + "%)"
                                    font.family: "Consolas"; font.pixelSize: 10; color: fgMain
                                    wrapMode: Text.Wrap; Layout.fillWidth: true
                                }
                            }
                        }
                        RowLayout {
                            Layout.fillWidth: true; spacing: 6
                            HigButton { text: "Re-evaluar"; active: true; onClicked: bridge.evaluateCurrentTecLab() }
                            HigButton { text: "Ver Esquemático 2D"; onClicked: win.toggleLeftPanel("schematic") }
                        }
                    }
                }

                // Widget interactivo LM3914 (Proyecto 1 TEC EL-2110)
                Rectangle {
                    id: lmCard
                    Layout.fillWidth: true
                    implicitHeight: lmCol.implicitHeight + 16
                    radius: 10; color: bgSub; border.color: hairline; border.width: 1
                    readonly property var lmData: labsPanelOpen ? bridge.lm3914Evaluate(labsPanel.lmVin, Math.max(5.0, bridge.psuVoltage), labsPanel.lmMode, labsPanel.lmScale, 1210.0, 8200.0) : null
                    ColumnLayout {
                        id: lmCol
                        anchors.fill: parent; anchors.margins: 8; spacing: 6
                        Label { text: "Proyecto 1 · Voltímetro Óptico TI LM3914"; font.pixelSize: 12; font.weight: Font.DemiBold; color: fgMain }
                        RowLayout {
                            Layout.fillWidth: true; spacing: 5
                            HigButton { text: "Barra"; active: labsPanel.lmMode === "bar"; onClicked: labsPanel.lmMode = "bar" }
                            HigButton { text: "Punto"; active: labsPanel.lmMode === "dot"; onClicked: labsPanel.lmMode = "dot" }
                            HigButton { text: "0–10 V"; active: labsPanel.lmScale === "project_10v"; onClicked: labsPanel.lmScale = "project_10v" }
                            HigButton { text: "0–5 V"; active: labsPanel.lmScale === "calibrated_5v"; onClicked: labsPanel.lmScale = "calibrated_5v" }
                        }
                        RowLayout {
                            Layout.fillWidth: true; spacing: 5
                            Label { text: "Vin:"; font.pixelSize: 10; color: fgMuted }
                            Slider {
                                Layout.fillWidth: true; from: 0; to: 10; stepSize: 0.25; value: labsPanel.lmVin
                                onMoved: labsPanel.lmVin = value
                            }
                            Label { text: labsPanel.lmVin.toFixed(2) + " V"; font.family: "Consolas"; font.pixelSize: 10; color: fgMain }
                        }
                        RowLayout {
                            Layout.fillWidth: true; spacing: 4
                            Repeater {
                                model: (lmCard.lmData && lmCard.lmData.result && lmCard.lmData.result.ledStates) ? lmCard.lmData.result.ledStates : []
                                delegate: Rectangle {
                                    Layout.fillWidth: true; height: 18; radius: 4
                                    readonly property color onCol: index < 4 ? "#22C55E" : (index < 7 ? "#EAB308" : "#EF4444")
                                    color: modelData.on ? onCol : (darkTheme ? "#222630" : "#D6DAE2")
                                    border.color: hairline; border.width: 1
                                    Label {
                                        anchors.centerIn: parent; text: String(index + 1)
                                        font.family: "Consolas"; font.pixelSize: 9; font.bold: true
                                        color: modelData.on ? "#0A0C10" : fgMuted
                                    }
                                }
                            }
                        }
                        Label {
                            text: (lmCard.lmData && lmCard.lmData.ok && lmCard.lmData.result)
                                ? ("LEDs: " + lmCard.lmData.result.litCount + "/10 · Vref=" + Number(lmCard.lmData.result.referenceVoltage).toFixed(2) + "V · Tj=" + Number(lmCard.lmData.result.power.estimatedJunctionCelsius).toFixed(1) + "°C")
                                : ""
                            font.family: "Consolas"; font.pixelSize: 10; color: fgMuted
                        }
                    }
                }
            }
        }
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
        width: 470
        radius: 13
        color: bgCard
        border.color: hairline
        border.width: 1

        ColumnLayout {
            anchors.fill: parent; anchors.margins: 10; spacing: 8
            RowLayout {
                Layout.fillWidth: true
                Label {
                    text: "Esquemático 2D Vivo & KiCad 10 (.kicad_sch)"
                    font.pixelSize: 13; font.weight: Font.DemiBold; color: fgMain; Layout.fillWidth: true
                }
                HigButton { text: "KiCad .kicad_sch"; active: true; onClicked: kicadDlg.open() }
                HigButton { text: "SVG"; onClicked: svgDlg.open() }
                HigButton { text: "SPICE"; onClicked: spiceDlg.open() }
            }
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: 280
                radius: 10; color: "#0D1117"; border.color: hairline; border.width: 1; clip: true
                Image {
                    anchors.fill: parent; anchors.margins: 4
                    source: schematicPanelOpen ? bridge.schematicSvgDataUri : ""
                    fillMode: Image.PreserveAspectFit
                    smooth: true
                    cache: false
                }
            }
            Label {
                readonly property var sum: (schematicPanelOpen && bridge.screenTick >= 0) ? bridge.schematicSummaryMap() : ({})
                text: "Topología: " + (sum.componentCount || 0) + " comp · " + (sum.sourceCount || 0)
                      + " fuentes · " + (sum.netCount || 0) + " nodos · " + (sum.wireCount || 0)
                      + " cables · " + (sum.faultCount || 0) + " fallos"
                font.family: "Consolas"; font.pixelSize: 10; color: fgMuted
            }
            Label {
                text: "Selección bidireccional 2D ↔ 3D (clic resalta el componente en la protoboard):"
                font.pixelSize: 10; color: fgMuted
            }
            ScrollView {
                Layout.fillWidth: true; Layout.fillHeight: true; clip: true
                Flow {
                    width: schematicPanel.width - 28; spacing: 5
                    HigButton {
                        text: "Ninguno"
                        active: bridge.selectedCompId.length === 0
                        onClicked: bridge.setSelectedCompId("")
                    }
                    Repeater {
                        model: schematicPanelOpen ? bridge.compsList : []
                        delegate: HigButton {
                            text: modelData.id + " (" + modelData.kind + ")"
                            active: bridge.selectedCompId === modelData.id
                            onClicked: bridge.setSelectedCompId(bridge.selectedCompId === modelData.id ? "" : modelData.id)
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
        width: 404
        radius: 13
        color: bgCard
        border.color: hairline
        border.width: 1
        readonly property var ard: arduinoPanelOpen ? bridge.arduinoStateMap : ({})

        ScrollView {
            anchors.fill: parent; anchors.margins: 10; clip: true
            ColumnLayout {
                width: 382; spacing: 8

                RowLayout {
                    Layout.fillWidth: true
                    Label { text: "Arduino Uno (ATmega328P · 16 MHz)"; font.pixelSize: 13; font.weight: Font.DemiBold; color: fgMain; Layout.fillWidth: true }
                    HigButton {
                        text: bridge.arduinoCoupled ? "MNA ON" : "MNA OFF"
                        active: bridge.arduinoCoupled
                        onClicked: bridge.setArduinoCoupled(!bridge.arduinoCoupled)
                    }
                }

                Rectangle {
                    Layout.fillWidth: true; Layout.preferredHeight: ardCtrlCol.implicitHeight + 14
                    radius: 10; color: bgSub; border.color: hairline; border.width: 1
                    ColumnLayout {
                        id: ardCtrlCol; anchors.fill: parent; anchors.margins: 7; spacing: 5
                        RowLayout {
                            Layout.fillWidth: true; spacing: 5
                            ComboBox {
                                id: ardSketchBox
                                Layout.fillWidth: true
                                model: ["blink_d13", "pwm_fade_d9", "adc_voltmeter_a0", "ntc_temp_alarm", "hcsr04_servo_radar"]
                                currentIndex: Math.max(0, model.indexOf(arduinoPanel.ard.sketchId || "blink_d13"))
                                onActivated: bridge.arduinoSelectSketch(model[currentIndex])
                            }
                            HigButton { text: "+0.1s"; onClicked: bridge.arduinoStep(0.1) }
                            HigButton { text: win.arduinoAutoRun ? "Pausa" : "Run"; active: win.arduinoAutoRun; onClicked: win.arduinoAutoRun = !win.arduinoAutoRun }
                            HigButton { text: "Reset"; onClicked: bridge.arduinoReset() }
                        }
                        // LCD 16x2 simulado
                        Rectangle {
                            Layout.fillWidth: true; Layout.preferredHeight: 50; radius: 6
                            color: "#1B3B1E"; border.color: "#3F7A44"; border.width: 1
                            Column {
                                anchors.centerIn: parent; spacing: 2
                                Label {
                                    text: (arduinoPanel.ard.actuators && arduinoPanel.ard.actuators.lcdLine0) ? arduinoPanel.ard.actuators.lcdLine0 : "TEC EL-2110 UNO "
                                    font.family: "Consolas"; font.pixelSize: 12; font.bold: true; color: "#A9F77F"
                                }
                                Label {
                                    text: (arduinoPanel.ard.actuators && arduinoPanel.ard.actuators.lcdLine1) ? arduinoPanel.ard.actuators.lcdLine1 : "ATmega328P READY"
                                    font.family: "Consolas"; font.pixelSize: 12; font.bold: true; color: "#A9F77F"
                                }
                            }
                        }
                        Label {
                            text: "t=" + Number(arduinoPanel.ard.simTimeSec || 0).toFixed(2) + "s · Servo="
                                  + Number((arduinoPanel.ard.actuators && arduinoPanel.ard.actuators.servoAngleDeg) || 90).toFixed(0)
                                  + "° · Buzzer=" + ((arduinoPanel.ard.actuators && arduinoPanel.ard.actuators.buzzerOn) ? (Number(arduinoPanel.ard.actuators.buzzerFreqHz).toFixed(0) + "Hz") : "OFF")
                            font.family: "Consolas"; font.pixelSize: 10; color: fgMuted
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
                            Label { text: "HC-SR04:"; font.pixelSize: 10; color: fgMuted; Layout.preferredWidth: 56 }
                            Slider {
                                id: sDist; Layout.fillWidth: true; from: 2; to: 200; stepSize: 1
                                value: (arduinoPanel.ard.sensors && arduinoPanel.ard.sensors.distanceCm !== undefined) ? arduinoPanel.ard.sensors.distanceCm : 35
                                onMoved: bridge.arduinoSetSensors(value, sTemp.value, sLux.value, -1)
                            }
                            Label { text: sDist.value.toFixed(0) + "cm"; font.family: "Consolas"; font.pixelSize: 10; color: fgMain; Layout.preferredWidth: 42 }
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            Label { text: "NTC °C:"; font.pixelSize: 10; color: fgMuted; Layout.preferredWidth: 56 }
                            Slider {
                                id: sTemp; Layout.fillWidth: true; from: 0; to: 80; stepSize: 1
                                value: (arduinoPanel.ard.sensors && arduinoPanel.ard.sensors.ambientTempC !== undefined) ? arduinoPanel.ard.sensors.ambientTempC : 25
                                onMoved: bridge.arduinoSetSensors(sDist.value, value, sLux.value, -1)
                            }
                            Label { text: sTemp.value.toFixed(0) + "°C"; font.family: "Consolas"; font.pixelSize: 10; color: fgMain; Layout.preferredWidth: 42 }
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            Label { text: "LDR lux:"; font.pixelSize: 10; color: fgMuted; Layout.preferredWidth: 56 }
                            Slider {
                                id: sLux; Layout.fillWidth: true; from: 1; to: 2000; stepSize: 10
                                value: (arduinoPanel.ard.sensors && arduinoPanel.ard.sensors.lightLux !== undefined) ? arduinoPanel.ard.sensors.lightLux : 500
                                onMoved: bridge.arduinoSetSensors(sDist.value, sTemp.value, value, -1)
                            }
                            Label { text: sLux.value.toFixed(0) + "lx"; font.family: "Consolas"; font.pixelSize: 10; color: fgMain; Layout.preferredWidth: 42 }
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
                                    color: modelData.overcurrentFault ? "#C82424"
                                         : (modelData.theveninV > 2.5 ? Qt.rgba(0.18, 0.82, 0.34, 0.25) : bgCard)
                                    border.color: modelData.overcurrentFault ? "#FF453A" : hairline; border.width: 1
                                    Label {
                                        anchors.centerIn: parent
                                        text: modelData.name + " " + Number(modelData.theveninV).toFixed(1) + "V"
                                        font.family: "Consolas"; font.pixelSize: 9; color: fgMain
                                    }
                                }
                            }
                        }
                    }
                }

                // Monitor Serial
                Rectangle {
                    Layout.fillWidth: true; Layout.preferredHeight: 115
                    radius: 10; color: "#0C1016"; border.color: hairline; border.width: 1
                    ScrollView {
                        anchors.fill: parent; anchors.margins: 6; clip: true
                        Label {
                            width: 360; wrapMode: Text.Wrap
                            text: (arduinoPanel.ard.actuators && arduinoPanel.ard.actuators.serialLog && arduinoPanel.ard.actuators.serialLog.length > 0)
                                ? arduinoPanel.ard.actuators.serialLog : "(Monitor Serial UART0 9600 baud vacío)"
                            font.family: "Consolas"; font.pixelSize: 10; color: "#8BE9FD"
                        }
                    }
                }
            }
        }
    }

    // Panel lateral compacto (colapsable para vista limpia sin tapar GPE-2323)
    Rectangle {
        z: 2
        visible: drawerOpen
        anchors.top: topBar.bottom
        anchors.bottom: parent.bottom
        anchors.right: parent.right
        anchors.margins: 10
        width: 332
        radius: 13
        color: bgCard
        border.color: hairline
        border.width: 1

        ScrollView {
            anchors.fill: parent
            anchors.margins: 10
            clip: true

            ColumnLayout {
                width: 310
                spacing: 8

                // 0. Motor eléctrico (MNA nativo / ngspice-47 / Cotejo <1%)
                Rectangle {
                    Layout.fillWidth: true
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
                            text: bridge.crosscheckSummary
                            font.family: "Consolas"; font.pixelSize: 10
                            color: bridge.solverBackend === "crosscheck" ? (bridge.crosscheckWithin1Pct ? "#30D158" : "#FF9F0A") : fgMuted
                        }
                    }
                }

                // 1. GDS-1202B (H01 + H07)
                Rectangle {
                    Layout.fillWidth: true
                    implicitHeight: gdsCol.implicitHeight + 16
                    radius: 10; color: bgSub; border.color: hairline; border.width: 1
                    ColumnLayout {
                        id: gdsCol
                        anchors.fill: parent; anchors.margins: 8; spacing: 5
                        Label { text: "Osciloscopio GW Instek GDS-1202B"; font.pixelSize: 12; font.weight: Font.DemiBold; color: fgMain }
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
                            HigButton { text: ["DC","AC","GND"][bridge.coupling1]; onClicked: bridge.cycleScopeCoupling() }
                            HigButton { text: "Inv"; active: bridge.invert1; onClicked: bridge.toggleScopeFlag("invert") }
                            HigButton { text: "20MHz"; active: bridge.bwLimit; onClicked: bridge.toggleScopeFlag("bw") }
                            HigButton { text: "FFT"; active: bridge.fftOn; onClicked: bridge.toggleScopeFlag("fft") }
                            HigButton { text: "XY"; active: bridge.scopeXyMode; onClicked: bridge.setScopeXyMode(!bridge.scopeXyMode) }
                            HigButton {
                                text: ["Math OFF", "CH1-CH2", "CH1+CH2", "CH1×CH2"][bridge.scopeMathMode]
                                active: bridge.scopeMathMode > 0
                                onClicked: bridge.setScopeMathMode((bridge.scopeMathMode + 1) % 4)
                            }
                            HigButton {
                                text: ["Sample", "Peak", "Avg", "HiRes"][bridge.scopeAcqMode]
                                active: bridge.scopeAcqMode > 0
                                onClicked: bridge.setScopeAcqMode((bridge.scopeAcqMode + 1) % 4)
                            }
                            HigButton { text: "Cursores"; active: bridge.cursorsOn; onClicked: bridge.toggleScopeFlag("cursors") }
                            HigButton { text: "Menú"; active: bridge.measureMenu; onClicked: bridge.toggleScopeFlag("menu") }
                            HigButton { text: "Aislado"; active: bridge.scopeEarthIsolated; onClicked: bridge.setScopeEarthIsolated(!bridge.scopeEarthIsolated) }
                            HigButton { text: "CSV"; onClicked: csvDlg.open() }
                            HigButton { text: "PNG"; onClicked: pngDlg.open() }
                        }
                        RowLayout {
                            Layout.fillWidth: true; spacing: 6
                            ComboBox {
                                Layout.preferredWidth: 88
                                model: [0.005, 0.01, 0.02, 0.05, 0.1, 0.2, 0.5, 1.0, 2.0, 5.0, 10.0]
                                currentIndex: Math.max(0, model.indexOf(bridge.vdiv1))
                                onActivated: bridge.setScopeVdiv(Number(model[currentIndex]))
                            }
                            ComboBox {
                                Layout.preferredWidth: 94
                                model: [1e-6, 2e-6, 5e-6, 1e-5, 2e-5, 5e-5, 1e-4, 2e-4, 5e-4, 1e-3, 2e-3, 5e-3, 0.01, 0.02, 0.05, 0.1, 0.2, 0.5, 1.0]
                                currentIndex: Math.max(0, model.indexOf(bridge.sdiv))
                                onActivated: bridge.setScopeSdiv(Number(model[currentIndex]))
                            }
                            Label {
                                text: bridge.scopeRecordLength + "pts@" + (bridge.scopeSampleRateHz >= 1000 ? (bridge.scopeSampleRateHz/1000).toFixed(0)+"k" : bridge.scopeSampleRateHz.toFixed(0))
                                font.pixelSize: 10; color: fgMuted
                            }
                        }
                        Label {
                            text: bridge.ch1Connected
                                ? ("CH1 entrada: " + bridge.ch1Dc.toFixed(4) + " V · pantalla: " + bridge.ch1DisplayedDc.toFixed(4) + " V")
                                : "CH1 entrada: DESCONECTADO (0.0000 V)"
                            font.family: "Consolas"; font.pixelSize: 11; font.weight: Font.Bold
                            color: bridge.ch1Connected ? accentBlue : fgMuted
                        }
                    }
                }

                // 2. GDM-8341
                Rectangle {
                    Layout.fillWidth: true
                    implicitHeight: gdmCol.implicitHeight + 16
                    radius: 10; color: bgSub; border.color: hairline; border.width: 1
                    ColumnLayout {
                        id: gdmCol
                        anchors.fill: parent; anchors.margins: 8; spacing: 5
                        Label { text: "Multímetro GW Instek GDM-8341"; font.pixelSize: 12; font.weight: Font.DemiBold; color: fgMain }
                        RowLayout {
                            Layout.fillWidth: true
                            Label { text: bridge.dmmText; font.family: "Consolas"; font.pixelSize: 15; font.weight: Font.Bold; color: fgMain }
                            Item { Layout.fillWidth: true }
                            HigButton { text: bridge.dmmProbes ? "Puntas ON" : "Puntas OFF"; active: bridge.dmmProbes; onClicked: bridge.setDmmProbes(!bridge.dmmProbes) }
                        }
                        Flow {
                            Layout.fillWidth: true; spacing: 4
                            Repeater {
                                model: ["DCV", "ACV", "DCI", "ACI", "OHM", "CONT", "DIODE", "CAP", "FREQ", "PERIOD", "DBM", "DCACV"]
                                delegate: HigButton { text: modelData; active: bridge.dmmMode === modelData; onClicked: bridge.setDmmMode(modelData) }
                            }
                            HigButton { text: "HOLD"; active: bridge.dmmHold; onClicked: bridge.toggleDmmFlag("hold") }
                            HigButton { text: "REL"; active: bridge.dmmRel; onClicked: bridge.toggleDmmFlag("rel") }
                            HigButton { text: "MIN/MAX"; active: bridge.dmmMinMaxActive; onClicked: bridge.toggleDmmMinMax() }
                        }
                    }
                }

                // 3. Hantek HDG3000B serie
                Rectangle {
                    Layout.fillWidth: true
                    implicitHeight: hkCol.implicitHeight + 16
                    radius: 10; color: bgSub; border.color: hairline; border.width: 1
                    ColumnLayout {
                        id: hkCol
                        anchors.fill: parent; anchors.margins: 8; spacing: 5
                        Label { text: "Generador Hantek HDG3000B serie"; font.pixelSize: 12; font.weight: Font.DemiBold; color: fgMain }
                        ComboBox {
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
                            HigButton { text: "CH" + bridge.hanChannel; onClicked: bridge.selectHanChannel(3 - bridge.hanChannel) }
                            HigButton { text: bridge.genOn ? "ON" : "OFF"; active: bridge.genOn; onClicked: bridge.activateControl("HAN_BTN_OUT" + bridge.hanChannel, 1) }
                            ComboBox {
                                Layout.fillWidth: true
                                model: ["sine", "square", "triangle", "ramp", "pulse", "noise", "dc"]
                                currentIndex: Math.max(0, model.indexOf(bridge.genWave))
                                onActivated: bridge.setGenWave(model[currentIndex])
                            }
                            HigButton { text: "50Ω"; active: bridge.genLoad50; onClicked: bridge.setGeneratorLoad(!bridge.genLoad50) }
                        }
                        RowLayout {
                            Layout.fillWidth: true; spacing: 4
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
                                text: Number(bridge.genVpp).toFixed(2)
                                onEditingFinished: {
                                    var v = Number(text)
                                    if (isFinite(v) && v > 0)
                                        bridge.setGenFullParams(bridge.genOn, bridge.genWave, bridge.genFreq, v, bridge.genOffset, bridge.genPhase, bridge.genDuty, bridge.genLoad50)
                                }
                            }
                        }
                        RowLayout {
                            Layout.fillWidth: true; spacing: 4
                            Label { text: "Off(V):"; color: fgMuted; font.pixelSize: 10 }
                            TextField {
                                Layout.preferredWidth: 54; font.family: "Consolas"; font.pixelSize: 10
                                text: Number(bridge.genOffset).toFixed(2)
                                onEditingFinished: {
                                    var v = Number(text)
                                    if (isFinite(v)) bridge.setGenFullParams(bridge.genOn, bridge.genWave, bridge.genFreq, bridge.genVpp, v, bridge.genPhase, bridge.genDuty, bridge.genLoad50)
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
                    }
                }

                // 4. GW Instek GPE-2323 (Dual CH1/CH2 + Indep/Series/Parallel)
                Rectangle {
                    Layout.fillWidth: true
                    implicitHeight: psuCol.implicitHeight + 16
                    radius: 10; color: bgSub; border.color: hairline; border.width: 1
                    ColumnLayout {
                        id: psuCol
                        enabled: bridge.psuPower && !bridge.psuSettingUp
                        anchors.fill: parent; anchors.margins: 8; spacing: 5
                        Label { text: "GPE-2323 · Referencia 2 × 32 V / 3 A"; font.pixelSize: 12; font.weight: Font.DemiBold; color: fgMain }
                        Flow {
                            Layout.fillWidth: true; spacing: 5
                            HigButton { text: bridge.psuOn ? "OUTPUT ON" : "OUTPUT OFF"; active: bridge.psuOn; onClicked: bridge.activateControl("GPE_BTN_OUTPUT", 1) }
                            HigButton { text: "Indep"; active: bridge.psuMode === 0; onClicked: bridge.setPsuFull(bridge.psuOn, 0, bridge.psuVoltage, bridge.psuIlimit, bridge.psuCh2Voltage, bridge.psuCh2Ilimit) }
                            HigButton { text: "Series"; active: bridge.psuMode === 1; onClicked: bridge.setPsuFull(bridge.psuOn, 1, bridge.psuVoltage, bridge.psuIlimit, bridge.psuCh2Voltage, bridge.psuCh2Ilimit) }
                            HigButton { text: "Parallel"; active: bridge.psuMode === 2; onClicked: bridge.setPsuFull(bridge.psuOn, 2, bridge.psuVoltage, bridge.psuIlimit, bridge.psuCh2Voltage, bridge.psuCh2Ilimit) }
                        }
                        RowLayout {
                            Layout.fillWidth: true; spacing: 5
                            Label { text: "CH1 V:"; color: fgMuted; font.pixelSize: 10 }
                            Slider {
                                Layout.fillWidth: true; from: 0; to: 32; stepSize: 0.5; enabled: !bridge.psuLocked; value: bridge.psuVoltage
                                onMoved: bridge.setPsuFull(bridge.psuOn, bridge.psuMode, value, bridge.psuIlimit, bridge.psuCh2Voltage, bridge.psuCh2Ilimit)
                            }
                            Label { text: !bridge.psuOn ? "OFF" : bridge.psuVout.toFixed(2) + "V/" + (bridge.psuCC ? "CC" : "CV"); font.family: "Consolas"; font.pixelSize: 10; color: bridge.psuCC ? (darkTheme ? "#FF9F0A" : "#9A4300") : (darkTheme ? "#30D158" : "#146541") }
                        }
                        RowLayout {
                            Layout.fillWidth: true; spacing: 5
                            Label { text: "CH1 I:"; color: fgMuted; font.pixelSize: 10 }
                            Slider {
                                Layout.fillWidth: true; from: 0.01; to: 3.0; stepSize: 0.05; value: bridge.psuIlimit
                                onMoved: bridge.setPsuFull(bridge.psuOn, bridge.psuMode, bridge.psuVoltage, value, bridge.psuCh2Voltage, bridge.psuCh2Ilimit)
                            }
                            Label { text: bridge.psuIlimit.toFixed(2) + "A"; font.family: "Consolas"; font.pixelSize: 10; color: fgMuted }
                        }
                        RowLayout {
                            Layout.fillWidth: true; spacing: 5
                            Label { text: "CH2 V:"; color: fgMuted; font.pixelSize: 10 }
                            Slider {
                                Layout.fillWidth: true; from: 0; to: 32; stepSize: 0.5; value: bridge.psuCh2Voltage; enabled: !bridge.psuLocked && bridge.psuMode === 0
                                onMoved: bridge.setPsuFull(bridge.psuOn, bridge.psuMode, bridge.psuVoltage, bridge.psuIlimit, value, bridge.psuCh2Ilimit)
                            }
                            Label { text: !bridge.psuOn ? "OFF" : bridge.psuCh2Vout.toFixed(2) + "V/" + (bridge.psuCh2PanelCC ? "CC" : "CV"); font.family: "Consolas"; font.pixelSize: 10; color: bridge.psuCh2PanelCC ? (darkTheme ? "#FF9F0A" : "#9A4300") : (darkTheme ? "#30D158" : "#146541") }
                        }
                        RowLayout {
                            Layout.fillWidth: true; spacing: 5
                            Label { text: "CH2 I:"; color: fgMuted; font.pixelSize: 10 }
                            Slider {
                                Layout.fillWidth: true; from: 0.01; to: 3.0; stepSize: 0.05; value: bridge.psuCh2Ilimit; enabled: bridge.psuMode !== 2
                                onMoved: bridge.setPsuFull(bridge.psuOn, bridge.psuMode, bridge.psuVoltage, bridge.psuIlimit, bridge.psuCh2Voltage, value)
                            }
                            Label { text: bridge.psuCh2Ilimit.toFixed(2) + "A"; font.family: "Consolas"; font.pixelSize: 10; color: fgMuted }
                        }
                    }
                }

                // 5. Protoboard interactiva + Modo Aprendizaje/Diagnóstico (H01: nodo teórico visible solo cuando opMode > 0)
                Rectangle {
                    Layout.fillWidth: true
                    implicitHeight: diagCol.implicitHeight + 16
                    radius: 10; color: bgSub; border.color: hairline; border.width: 1
                    ColumnLayout {
                        id: diagCol
                        anchors.fill: parent; anchors.margins: 8; spacing: 5
                        Label { text: "Protoboard doble (clic 3D en los orificios)"; font.pixelSize: 12; font.weight: Font.DemiBold; color: fgMain }
                        Flow {
                            Layout.fillWidth: true; spacing: 4
                            HigButton { text: "Insp"; active: bridge.activeTool === "inspect"; onClicked: bridge.activeTool = "inspect" }
                            HigButton { text: "Cable"; active: bridge.activeTool === "wire"; onClicked: bridge.activeTool = "wire" }
                            Repeater {
                                model: ["#D24545","#202831","#E7B51E","#1F9850","#2763B5"]
                                delegate: Rectangle {
                                    width:22; height:22; radius:11; color:modelData; border.width:bridge.wireColor===index?3:1
                                    border.color:bridge.wireColor===index?accentBlue:hairline
                                    MouseArea { anchors.fill:parent; onClicked:bridge.chooseWire(index) }
                                }
                            }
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
                            HigButton { text: "DMM +"; active: bridge.activeTool === "dmm_r"; onClicked: bridge.activeTool = "dmm_r" }
                            HigButton { text: "DMM COM"; active: bridge.activeTool === "dmm_b"; onClicked: bridge.activeTool = "dmm_b" }
                            HigButton { text: "Borne V"; active: !bridge.lowJack; onClicked: bridge.activateControl("GDM_JACK_V",1) }
                            HigButton { text: "Borne mA"; active: bridge.lowJack; onClicked: bridge.activateControl("GDM_JACK_MA",1) }
                            HigButton { text: "+PSU2+"; onClicked: bridge.addWire("PSU_CH2_POS", "RAIL:2:1", 2) }
                            HigButton { text: "+PSU2-"; onClicked: bridge.addWire("PSU_CH2_NEG", "RAIL:3:1", 1) }
                            HigButton { text: "+PSU GND"; onClicked: bridge.addWire("PSU_GND", "RAIL:1:1", 3) }
                            HigButton { text: "Quitar cable"; active: bridge.activeTool === "remove_wire"; onClicked: bridge.activeTool = "remove_wire" }
                            HigButton { text: "Reparar fallos"; visible: bridge.hasAnyFault; active: true; onClicked: bridge.repairAllFaultsNow() }
                        }
                        RowLayout {
                            visible: bridge.hasLdr
                            Layout.fillWidth: true; spacing: 5
                            Label { text: "LDR lux:"; font.pixelSize: 10; color: fgMuted }
                            Slider { Layout.fillWidth: true; from: 1; to: 2000; stepSize: 10; value: bridge.lightLux; onMoved: bridge.setLightLux(value) }
                            Label { text: bridge.lightLux.toFixed(0); font.family: "Consolas"; font.pixelSize: 10; color: fgMain }
                        }
                        Label {
                            visible: bridge.opMode > 0
                            text: "Referencia teórica nodo (" + bridge.nodeMidLabel + "): " + bridge.nodeMidVoltage.toFixed(4) + " V"
                            font.family: "Consolas"; font.pixelSize: 11; color: "#5AC8FA"
                        }
                        Repeater {
                            model: bridge.opMode > 0 ? bridge.diagsList : []
                            delegate: Label {
                                text: modelData.id + ": " + Number(modelData.v).toFixed(3) + " V · " + Number(modelData.tempC).toFixed(1) + " °C"
                                font.family: "Consolas"; font.pixelSize: 10
                                color: modelData.damaged ? "#FF453A" : (modelData.hot ? "#FF9F0A" : fgMain)
                            }
                        }
                    }
                }
            }
        }
    }

    // A simulator-only strip, not a fabricated message inside the instrument.
    Rectangle {
        id:practice
        readonly property bool rcBoard:bridge.presetId===10 && activeView==="Protoboard"
        z:3
        visible: !(aiPanelOpen || labsPanelOpen || schematicPanelOpen || arduinoPanelOpen) && (bridge.presetId>=6 || bridge.hasSensor || bridge.faultSummary.length>0 || bridge.activeTool==="leg" || bridge.activeTool==="LED" || bridge.activeTool==="CP")
        anchors.left:parent.left;anchors.leftMargin:10
        anchors.bottom:statusPill.top;anchors.bottomMargin:5
        width:Math.min(610,parent.width-(drawerOpen ? 370:20))
        height:practiceBody.implicitHeight+16
        color:"#F71B2F39";radius:10
        Column {
            id:practiceBody; anchors.left:parent.left;anchors.right:parent.right;anchors.top:parent.top
            anchors.margins:8; spacing:4
            Label {
                text: bridge.presetId===10
                    ? "SIMULACIÓN   /   RC · 1 kΩ + 10 nF    /    Nunca desconecte la tierra de protección"
                    : "SIMULACIÓN    /    No reproduzca los fallos en equipos reales"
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
                text:bridge.faultSummary || (practice.rcBoard?"Seleccione un elemento y pulse los agujeros. Las letras sugieren una ruta.":
                    bridge.presetId===10?"CH1 y CH2 comparten referencia. M abre el menú de la traza rosa.":
                    bridge.hasSensor?"Cambie la temperatura de la perla. Observe la lectura del multímetro.":
                    bridge.presetId===9?"Tres uniones · cátodo común. Abra una rama para cambiar la mezcla.":
                    bridge.presetId===8?"LED por corriente · C polarizado. La franja clara marca el negativo.":
                    bridge.activeTool==="leg"?"Clic en la patilla y luego en su destino.":"Punta roja: "+(bridge.lowJack?"0,5 A":"V")+"  ·  "+bridge.dmmText)
                font.pixelSize:14;font.bold:true;color:bridge.faultSummary?"#FFD082":"#A9EAC8"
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
                HigButton { objectName:"legTool";text:"Patilla"; active:bridge.activeTool==="leg";onClicked:bridge.activeTool="leg" }
                HigButton { objectName:"rcEmpty";visible:bridge.presetId===10;text:"Placa vacía";onClicked:{bridge.emptyRcBoard();setCameraView("Protoboard",true)} }
                HigButton { objectName:"rcPower";visible:bridge.presetId===10;text:bridge.rcSource?"Salida OFF":"Salida ON";onClicked:bridge.activateControl("HAN_BTN_OUT1",1) }
                HigButton { objectName:"rcProbe";visible:bridge.presetId===10;text:"Sonda 2 · "+bridge.probe2;onClicked:bridge.toggleProbe2() }
                HigButton { objectName:"rcGround";visible:bridge.presetId===10;text:"Pinza 2";active:bridge.activeTool==="probe2_gnd";onClicked:{bridge.activeTool="probe2_gnd";setCameraView("Protoboard",false)} }
                HigButton { objectName:"rcScope";visible:bridge.presetId===10;text:"Osciloscopio";onClicked:{bridge.activeTool="inspect";setCameraView("GDS-1202B",false)} }
                HigButton { objectName:"rcReset";visible:bridge.presetId===10;text:"Restaurar RC";onClicked:{bridge.activeTool="inspect";bridge.setPreset(10)} }
                HigButton { objectName:"ntcDown";visible:bridge.hasSensor;text:"−5 °C";enabled:bridge.sensorC>-20;onClicked:bridge.setSensorC(bridge.sensorC-5) }
                HigButton { objectName:"ntcUp";visible:bridge.hasSensor;text:"+5 °C";enabled:bridge.sensorC<80;onClicked:bridge.setSensorC(bridge.sensorC+5) }
                Repeater {
                    model:bridge.hasSensor?[0,25,50]:[]
                    delegate:HigButton { objectName:"ntc"+modelData; text:modelData+" °C";active:bridge.sensorC===modelData;onClicked:bridge.setSensorC(modelData) }
                }
                HigButton { objectName:"practiceLeads";visible:bridge.presetId===6 || bridge.presetId===7 || bridge.fuseOpen
                    text:bridge.dmmProbes?"Retirar puntas":"Poner puntas";onClicked:bridge.setDmmProbes(!bridge.dmmProbes) }
                HigButton { objectName:"repairFuse"; visible:bridge.fuseOpen; text:"Reponer fusible"; enabled:!bridge.dmmProbes;onClicked:bridge.repairFuse() }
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

    // Barra inferior de estado
    Rectangle {
        id: statusPill
        z: 2
        anchors.bottom: parent.bottom
        anchors.left: parent.left
        anchors.margins: 10
        height: 30
        width: Math.min(parent.width-20,statusRow.implicitWidth+22);clip:true
        radius: 9
        color: bgCard
        border.color: hairline
        border.width: 1

        RowLayout {
            id: statusRow
            anchors.left:parent.left;anchors.leftMargin:10;anchors.verticalCenter:parent.verticalCenter
            spacing: 10
            Label {
                text: hoverText.length > 0 ? hoverText : bridge.statusNotice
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
