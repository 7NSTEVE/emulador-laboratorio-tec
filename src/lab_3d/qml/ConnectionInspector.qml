pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Inspection is a rendering filter, never a command to the circuit.
ColumnLayout {
    id: root
    required property var controller
    property bool expanded: false
    property string selectedKey: ""
    readonly property int preset: controller.presetId
    readonly property var rows: visible && expanded ? controller.connectionTraces : []
    readonly property var selection: {
        if (selectedKey !== "") {
            for (const row of rows)
                if (row.traceKey === selectedKey && row.hasMesh) return row
        }
        return null
    }
    readonly property string focusedLead: selection ? selection.traceKey : ""
    function follows(key: string, stem: int): bool {
        if (!selection) return false
        return stem ? (selection.stems & stem) !== 0 : key === focusedLead
    }
    onPresetChanged: selectedKey = ""
    onVisibleChanged: if (!visible) selectedKey = ""
    onExpandedChanged: if (!expanded) selectedKey = ""
    onRowsChanged: if (!selection) selectedKey = ""
    spacing: 4
    Button {
        objectName: "toggleConnections"
        Layout.fillWidth: true
        text: root.expanded ? "Cerrar inspector de cables" : "Inspeccionar cables y sondas"
        Accessible.description: "Muestra extremos, nodos y estado de las conexiones."
        onClicked: root.expanded = !root.expanded
    }
    Label {
        visible: root.expanded
        Layout.fillWidth: true
        wrapMode: Text.Wrap
        text: root.selection
            ? "Resaltado: " + root.selection.title + ". Pulse otra vez para restaurar la vista."
            : "Seleccione una fila para seguir el cable. La presencia de un cable no indica circulación de corriente."
        textFormat: Text.PlainText
    }
    Repeater {
        model: root.rows
        delegate: Button {
            id: rowButton
            required property var modelData
            readonly property bool traced: modelData.traceKey === root.focusedLead
            readonly property string pathText: modelData.title + " · " + modelData.route
            readonly property string note: modelData.detail + (modelData.hasMesh ? "" : " · sin malla 3D")
            objectName: "connection:" + modelData.traceKey
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            enabled: modelData.hasMesh
            Accessible.name: pathText
            Accessible.description: note
            Accessible.checkable: true
            Accessible.checked: traced
            onClicked: root.selectedKey = traced ? "" : modelData.traceKey
            padding: 7
            background: Rectangle {
                color: rowButton.traced ? rowButton.palette.highlight : rowButton.palette.base
                radius: 6
                border.width: rowButton.visualFocus ? 2 : 1
                border.color: rowButton.visualFocus || rowButton.hovered ?
                    rowButton.palette.highlight : rowButton.palette.mid
            }
            contentItem: ColumnLayout {
                spacing: 2
                Label {
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    text: (rowButton.traced ? "✓ " : "") + rowButton.pathText
                    textFormat: Text.PlainText
                    font.weight: Font.DemiBold
                    color: rowButton.traced ? rowButton.palette.highlightedText : root.palette.text
                    wrapMode: Text.Wrap
                }
                Label {
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    text: rowButton.note
                    textFormat: Text.PlainText
                    color: rowButton.traced ? rowButton.palette.highlightedText : root.palette.windowText
                    wrapMode: Text.Wrap
                }
            }
        }
    }
}
