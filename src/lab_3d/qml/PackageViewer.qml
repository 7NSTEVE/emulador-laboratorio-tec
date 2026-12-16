pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick3D
import QtQuick3D.AssetUtils

// Mechanical studio only. No circuit, firmware, project or undo state is
// cloned here. Closing the modal unloads the View3D and its offscreen target.
FocusScope {
    id: inspector
    objectName: "packageViewer"
    required property string familyId
    required property var options
    required property var host
    required property bool lightRendering
    required property string studioPath
    signal dismiss()
    focus: true
    property real yaw: -25
    property real elevation: 38
    property real zoomRatio: 1
    readonly property int selected: chooser.currentIndex
    readonly property var itemData: selected < 0 || !familyId ? ({}) : host.v4PackagePreview(familyId, selected)
    readonly property string code: itemData.code || ""
    // The CAD is only the local attributed SOIC-8; it is not an electrical
    // LM393DR implementation. Qt 6.8.3 RuntimeLoader clears m_boundsDirty if
    // bounds is read synchronously on statusChanged before the first frame,
    // so wait for boundsChanged before inspecting cad.bounds.
    property bool cadBoundsReady: false
    readonly property bool cadReady: code === "LM393" && !!itemData.cadUrl
        && cad.status === RuntimeLoader.Success && cadBoundsReady
        && cad.bounds.minimum.times(1000).fuzzyEquals(Qt.vector3d(-2.45,0,-3), .002)
        && cad.bounds.maximum.times(1000).fuzzyEquals(Qt.vector3d(2.45,1.75,3), .002)
    readonly property vector3d envelope: cadReady ? Qt.vector3d(4.90,1.75,6.00)
        : (itemData.extent || Qt.vector3d(26,10,16))
    readonly property real pixelsPerMm: lens.horizontalMagnification
    readonly property int layerCount: cadReady ? 3 : fallback.count
    readonly property int visibleParametricLayers: fallback.count
    readonly property string sourceLabel: cadReady ? "LM393DR · SOIC-8 genérico · KiCad"
        : code === "LM393" ? "LM393 · SOIC-8 paramétrico" : itemData.outline || "Sin geometría"
    readonly property bool compact: width < 715 || height < 490
    function pose(h, v) { yaw = h; elevation = v; zoomRatio = 1; orbitPad.forceActiveFocus() }
    function drag(h, v) { yaw = (yaw + h) % 360; elevation = Math.max(-90, Math.min(90, elevation + v)) }
    function zoom(f) { zoomRatio = Math.max(.65, Math.min(4, zoomRatio * f)) }
    function mm(value) { return Number(value).toFixed(2).replace(".", ",") }
    Keys.onPressed: event => {
        switch (event.key) {
        case Qt.Key_Left: drag(-10, 0); break
        case Qt.Key_Right: drag(10, 0); break
        case Qt.Key_Up: drag(0, 10); break
        case Qt.Key_Down: drag(0, -10); break
        case Qt.Key_Plus: case Qt.Key_Equal: zoom(1.2); break
        case Qt.Key_Minus: zoom(1/1.2); break
        case Qt.Key_Home: pose(-25, 38); break
        case Qt.Key_Escape: dismiss(); break
        default: return
        }
        event.accepted = true
    }
    component ViewButton: Button {
        id: action
        implicitHeight: 30
        implicitWidth: Math.max(40, caption.implicitWidth + (inspector.compact ? 15 : 23))
        activeFocusOnTab: true
        Accessible.name: text
        background: Rectangle {
            radius: 7
            border.color: action.visualFocus ? "#8AD4F5" : "#476078"
            border.width: action.visualFocus ? 2 : 1
            color: action.down ? "#27587D" : action.hovered ? "#26445E" : "#1D3347"
        }
        contentItem: Text {
            id: caption
            text: action.text
            color: "#E1EFF8"
            font.pixelSize: 12
            font.weight: Font.Medium
            verticalAlignment: Text.AlignVCenter
            horizontalAlignment: Text.AlignHCenter
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: inspector.compact ? 6 : 10
        RowLayout {
            Layout.fillWidth: true
            Label {
                Layout.fillWidth: true
                text: "Inspección mecánica"
                color: "#F2F7FC"
                font.pixelSize: inspector.compact ? 15 : 19
                font.weight: Font.DemiBold
                elide: Text.ElideRight
            }
            ComboBox {
                id: chooser
                objectName: "packageChoice"
                Layout.preferredWidth: Math.min(330, inspector.width * .47)
                implicitHeight: 33
                model: inspector.options
                enabled: count > 1
                Accessible.name: "Encapsulado"
                onActivated: inspector.pose(-25, 38)
            }
            ViewButton { objectName: "packageClose"; text: "Cerrar"; onClicked: inspector.dismiss() }
        }
        Rectangle {
            id: well
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumHeight: 105
            clip: true
            color: "#203344"
            View3D {
                id: scene
                objectName: "packageScene"
                anchors.fill: parent
                camera: lens
                readonly property real limit: Math.min(1, 1080 / Math.max(1, width))
                explicitTextureWidth: inspector.lightRendering ? Math.max(1, Math.round(width * limit)) : 0
                explicitTextureHeight: inspector.lightRendering ? Math.max(1, Math.round(height * limit)) : 0
                Texture { id: studio; source: inspector.studioPath }
                environment: SceneEnvironment {
                    backgroundMode: SceneEnvironment.Color
                    clearColor: "#253848"
                    antialiasingMode: inspector.lightRendering ? SceneEnvironment.NoAA : SceneEnvironment.MSAA
                    antialiasingQuality: SceneEnvironment.High
                    lightProbe: inspector.studioPath ? studio : null
                    probeExposure: .80
                    aoStrength: inspector.lightRendering ? 0 : 46
                    aoDistance: .85
                    aoBias: .018
                    aoSoftness: 48
                    aoSampleRate: 2
                }
                DirectionalLight {
                    eulerRotation: Qt.vector3d(-54, -42, 0)
                    ambientColor: inspector.studioPath ? "#34343F" : "#6C747C"
                    color: "#FFF6EB"; brightness: inspector.studioPath ? 1.14 : 1.5
                    castsShadow: !inspector.lightRendering
                    shadowMapQuality: Light.ShadowMapQualityHigh
                    softShadowQuality: Light.PCF8
                    shadowFactor: 56; shadowBias: .045; shadowMapFar: 110
                }
                DirectionalLight { eulerRotation: Qt.vector3d(-24, 130, 0); color: "#BFDFFF"; brightness: .62 }
                DirectionalLight { eulerRotation: Qt.vector3d(44, 31, 0); color: "#ECF3FF"; brightness: .6 }
                Node {
                    eulerRotation.y: inspector.yaw
                    Node {
                        eulerRotation.x: -inspector.elevation
                        OrthographicCamera {
                            id: lens
                            z: 65; clipNear: 1; clipFar: 130
                            readonly property real rad: Math.PI / 180
                            readonly property real c: Math.abs(Math.cos(inspector.yaw*rad))
                            readonly property real s: Math.abs(Math.sin(inspector.yaw*rad))
                            readonly property real theta: Math.abs(inspector.elevation*rad)
                            readonly property vector3d span: inspector.envelope
                            readonly property real fieldW: Math.max(1, span.x*c + span.z*s)
                            readonly property real fieldH: Math.max(1, (span.x*s + span.z*c)*Math.sin(theta) + span.y*Math.cos(theta))
                            horizontalMagnification: Math.max(.01, Math.min(scene.width/fieldW, scene.height/fieldH)*.77*inspector.zoomRatio)
                            verticalMagnification: horizontalMagnification
                        }
                    }
                }
                Node {
                    // Meters in glTF, millimetres in this orthographic studio.
                    // Keep unverified geometry out of the camera frustum.
                    position: Qt.vector3d(0, inspector.cadReady ? -.875 : -500, 0)
                    scale: Qt.vector3d(1000,1000,1000)
                    RuntimeLoader {
                        id: cad
                        objectName: "packageCadLoader"
                        source: inspector.itemData.cadUrl || ""
                        onSourceChanged: inspector.cadBoundsReady = false
                        onBoundsChanged: if (source.toString().length > 0) inspector.cadBoundsReady = true
                    }
                }
                Node {
                    position: (inspector.itemData.centre || Qt.vector3d(0, 0, 0)).times(-1)
                    Repeater3D {
                        id: fallback
                        model: inspector.cadReady ? [] : inspector.itemData.layers || []
                        delegate: Model {
                            id: element
                            required property var modelData
                            geometry: element.modelData.mesh
                            readonly property real k: inspector.itemData.mm || 1
                            scale: Qt.vector3d(k,k,k)
                            materials: PrincipledMaterial {
                                baseColor: element.modelData.colour
                                metalness: element.modelData.metal
                                roughness: element.modelData.rough
                                clearcoatAmount: element.modelData.coat
                                clearcoatRoughnessAmount: .23
                            }
                        }
                    }
                }
            }
            MouseArea {
                id: orbitPad
                objectName: "packageOrbit"
                anchors.fill: parent
                focus: true
                activeFocusOnTab: true
                cursorShape: pressed ? Qt.ClosedHandCursor : Qt.OpenHandCursor
                property point previous
                onPressed: e => { forceActiveFocus(); previous = Qt.point(e.x,e.y) }
                onPositionChanged: e => {
                    if (!pressed) return
                    inspector.drag((previous.x-e.x)*.43,(e.y-previous.y)*.39)
                    previous = Qt.point(e.x,e.y)
                }
                onWheel: e => { inspector.zoom(Math.pow(1.16,e.angleDelta.y/120)); e.accepted = true }
                onDoubleClicked: inspector.pose(-25,38)
            }
            Label {
                x: 13; y: 10
                text: inspector.sourceLabel
                color: "#D3E7F4"
                font.pixelSize: 12; font.weight: Font.DemiBold
            }
            Column {
                anchors { left: parent.left; bottom: parent.bottom; margins: 13 }
                spacing: 4
                readonly property real tick: lens.horizontalMagnification
                readonly property real measure: tick > 400 ? .1 : tick > 200 ? .25 : tick > 100 ? .5 :
                                                 tick > 55 ? 1 : tick > 20 ? 2 : tick > 10 ? 5 : 10
                Label { font.pixelSize: 11; color: "#E0F1FA"; text: String(parent.measure).replace(".", ",") + " mm" }
                Rectangle { width: parent.measure*parent.tick; height: 2; color: "#D7ECF8" }
            }
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: 5
            ViewButton { objectName: "packageIso"; text: "3D"; onClicked: inspector.pose(-25,38) }
            ViewButton { objectName: "packageTop"; text: "Superior"; onClicked: inspector.pose(0,90) }
            ViewButton { objectName: "packageSide"; text: "Perfil"; onClicked: inspector.pose(0,0) }
            ViewButton { objectName: "packageBottom"; text: "Inferior"; onClicked: inspector.pose(0,-90) }
            Item { Layout.fillWidth: true }
            Label {
                visible: !inspector.compact
                text: "Arrastre para girar · rueda para acercar"
                color: "#B5CBDF"; font.pixelSize: 11
            }
            ViewButton { objectName: "packageMinus"; text: "−"; onClicked: inspector.zoom(1/1.25) }
            ViewButton { objectName: "packagePlus"; text: "+"; onClicked: inspector.zoom(1.25) }
        }
        Label {
            Layout.fillWidth: true; wrapMode: Text.Wrap; color: "#E6F0F9"
            font.pixelSize: 12; font.weight: Font.DemiBold
            text: {
                const p = inspector.itemData
                if (!p.extent) return "No se encontró un modelo para esta ficha."
                const pins = p.pins ? p.pins + " patas · paso " + inspector.mm(p.pitch) + " mm" : "Montaje ilustrativo"
                const h = inspector.envelope
                return pins + "     |     Envolvente: " + inspector.mm(h.x) + " × " + inspector.mm(h.z)
                    + " × " + inspector.mm(h.y) + " mm"
            }
        }
        Label {
            Layout.fillWidth: true; wrapMode: Text.Wrap; color: "#B8CEDF"
            font.pixelSize: 11
            text: inspector.cadReady
                  ? "KiCAD © 2025 · CC BY-SA 4.0 · STEP adaptado a GLB. No es CAD de TI ni conecta terminales."
                  : (inspector.itemData.source || "") + ". " + (inspector.itemData.scope || "")
                    + " Esta vista no conecta terminales ni cambia el circuito."
        }
    }
}
