pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import QtQuick.Controls

Item {
    id: workshop
    objectName: "workshopPanel"
    required property var bench
    required property bool lightRendering
    signal closed()
    readonly property bool compact: width < 820 || height < 575
    readonly property color ink: "#F1F7FB"
    readonly property color mint: "#84E8D9"
    readonly property color muted: "#B2C8D9"
    WorkshopCoupon { id: couponState; bench: workshop.bench }

    component Key: Button {
        id: key
        property bool highlightedKey: false
        property bool alignLeft: false
        implicitHeight: 33
        implicitWidth: Math.max(65, title.implicitWidth + 24)
        opacity: enabled ? 1 : .62
        background: Rectangle {
            color: key.highlightedKey ? (key.down ? "#5FB4AF" : key.hovered ? "#A2F2E9" : workshop.mint) :
                   (key.down ? "#2B5369" : key.hovered ? "#345266" : "#20384C")
            border.color: key.visualFocus ? "#FFE489" : key.highlightedKey ? workshop.mint : "#39576D"
            border.width: key.visualFocus ? 2 : 1
            radius: 7
        }
        contentItem: Label {
            id: title
            text: key.text
            color: key.highlightedKey ? "#053639" : workshop.ink
            leftPadding: key.alignLeft ? 8 : 0
            horizontalAlignment: key.alignLeft ? Text.AlignLeft : Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            font.pixelSize: 13
            font.weight: key.highlightedKey ? Font.DemiBold : Font.Medium
            elide: Text.ElideRight
        }
    }
    ColumnLayout {
        anchors.fill: parent
        spacing: workshop.compact ? 5 : 11
        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 1
                Label {
                    text: "Taller de reparación"
                    color: workshop.ink; font.pixelSize: workshop.compact ? 17 : 22; font.weight: Font.DemiBold
                }
                Label {
                    Layout.fillWidth: true
                    text: "Placa didáctica independiente · al cerrar se descarta esta práctica"
                    color: workshop.muted; font.pixelSize: 12; elide: Text.ElideRight
                }
            }
            Key { objectName: "workshopReset"; text: "Reiniciar"; onClicked: { surface.resetView(); couponState.reset() } }
            Key { objectName: "workshopClose"; text: "Cerrar"; onClicked: workshop.closed() }
        }
        ComboBox {
            visible: workshop.compact
            Layout.fillWidth: true
            Layout.preferredHeight: 31
            Accessible.name: "Herramienta"
            textRole: "name"; model: couponState.tools
            currentIndex: couponState.selected
            onActivated: index => couponState.choose(index)
        }
        RowLayout {
            Layout.fillWidth: true; Layout.fillHeight: true; spacing: 14
            ColumnLayout {
                visible: !workshop.compact
                // Keep the 3D surface large enough to inspect the working tips.
                Layout.minimumWidth: 186; Layout.preferredWidth: 202; Layout.maximumWidth: 210
                Layout.fillHeight: true; spacing: 3
                Repeater {
                    model: couponState.tools
                    delegate: Key {
                        required property var modelData
                        required property int index
                        objectName: "wk_" + modelData.id
                        highlightedKey: couponState.selected === index
                        alignLeft: true
                        text: (index < 9 ? "0" : "") + (index + 1) + "    " + modelData.name
                        Layout.fillHeight: true
                        Layout.fillWidth: true
                        Layout.minimumHeight: 30
                        onClicked: couponState.choose(index)
                    }
                }
            }
            ColumnLayout {
                Layout.fillHeight: true; Layout.fillWidth: true
                spacing: workshop.compact ? 5 : 10
                RowLayout {
                    Layout.fillWidth: true
                    Label {
                        Layout.fillWidth: true
                        color: workshop.mint; font.pixelSize: 14; font.weight: Font.DemiBold
                        text: (couponState.grounded ? "ESD conectada" : "ESD abierta")
                            + "    ·    " + couponState.lengthMm + " mm"
                            + "    ·    J1 " + (couponState.soldered ? "soldada" : "abierta")
                        elide: Text.ElideRight
                    }
                    Label {
                        color: workshop.muted; font.pixelSize: 12
                        text: couponState.timeSec.toFixed(0) + " s   /   " + couponState.hottest.toFixed(1) + " °C máx."
                    }
                }
                WorkshopScene {
                    id: surface
                    coupon: couponState
                    lightRendering: workshop.lightRendering
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Layout.minimumHeight: 90
                    clip: true
                }
                RowLayout {
                    visible: couponState.key === "tool_programmer"
                    Layout.fillWidth: true; spacing: 8
                    ScrollView {
                        Layout.fillWidth: true
                        Layout.preferredHeight: 55
                        clip: true
                        TextArea {
                            id: hex
                            objectName: "wkHex"
                            Accessible.name: "Intel HEX de la memoria AVR virtual"
                            text: couponState.hexText
                            color: workshop.ink; font.family: "Consolas"; font.pixelSize: 13
                            wrapMode: TextEdit.WrapAnywhere
                            selectByMouse: true
                            background: Rectangle { color: "#0A1926"; radius: 4; border.color: "#42647D" }
                            onTextChanged: if (activeFocus) couponState.hexText = text
                        }
                    }
                    ColumnLayout {
                        spacing: 1
                        Key { objectName: "wkSample"; text: "Ejemplo"; onClicked: couponState.hexText = workshop.bench.workshopSampleHex() }
                        Label { text: couponState.verified ? "Verificado" : "Sin verificar"; font.pixelSize: 12; color: couponState.verified ? workshop.mint : workshop.muted }
                    }
                }
                Label {
                    Layout.fillWidth: true
                    color: workshop.ink
                    text: couponState.tool.tip
                    wrapMode: Text.Wrap; font.pixelSize: workshop.compact ? 12 : 14
                }
                Label {
                    Layout.fillWidth: true
                    color: !couponState.feedback ? workshop.muted : couponState.accepted ? workshop.mint : "#FFD594"
                    font.pixelSize: workshop.compact ? 12 : 14; font.weight: Font.DemiBold
                    text: couponState.feedback || "Toque el punto indicado en 3D o use el botón de acción."
                    wrapMode: Text.WrapAnywhere; maximumLineCount: 2; elide: Text.ElideRight
                    Accessible.role: Accessible.StaticText
                }
                RowLayout {
                    Layout.fillWidth: true; spacing: 8
                    Key {
                        objectName: "wkCool"; text: "+60 s"
                        Accessible.description: "Dejar enfriar la placa durante un minuto simulado"
                        onClicked: couponState.cool()
                    }
                    Key {
                        objectName: "wkInspect"
                        visible: !surface.optical && (!workshop.compact || workshop.width >= 575 || !couponState.tool.preset)
                        text: surface.inspecting ? "Centrar" : "Detalle"
                        Accessible.description: "Cambiar la vista del útil sin operar la placa"
                        onClicked: surface.viewDetail()
                    }
                    Item { Layout.fillWidth: true }
                    Label { visible: !!couponState.tool.preset; text: "Consigna °C"; color: workshop.muted; font.pixelSize: 13 }
                    SpinBox {
                        id: temp
                        objectName: "wkSetpoint"
                        visible: !!couponState.tool.preset
                        Layout.preferredWidth: 135
                        Layout.preferredHeight: 33
                        Accessible.name: "Consigna en grados Celsius"
                        from: couponState.tool.min || 0; to: couponState.tool.max || 500; stepSize: 5
                        value: couponState.setpoint
                        onValueModified: couponState.setpoint = value
                    }
                    Key {
                        objectName: "workshopApply"
                        enabled: !surface.driving
                        highlightedKey: true; text: couponState.verb
                        onClicked: couponState.applyAt(couponState.target)
                    }
                }
            }
        }
    }
}
