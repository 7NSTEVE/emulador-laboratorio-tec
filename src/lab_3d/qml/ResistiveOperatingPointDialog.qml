pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls as QC
import QtQuick.Controls.Basic as Basic
import QtQuick.Layouts

QC.Dialog {
    id: point
    objectName: "boardOperatingPoint"
    required property var controller
    property bool darkTheme: true
    readonly property color paper: darkTheme ? "#182433" : "#fcfdfe"
    readonly property color ink: darkTheme ? "#eef5fb" : "#10263a"
    readonly property color quiet: darkTheme ? "#b5c6d8" : "#4a637b"
    readonly property color borderInk: darkTheme ? "#718ba4" : "#697e91"
    readonly property bool stale: !!body.snapshot.revision &&
                                  String(controller.schematicBenchRevision) !== String(body.snapshot.revision)
    title: "Punto de operación CC"
    parent: QC.Overlay.overlay
    anchors.centerIn: parent
    modal: true
    focus: true
    width: Math.min(720, parent ? parent.width - 24 : 720)
    height: Math.min(510, parent ? parent.height - 24 : 510)
    palette.window: paper
    palette.windowText: ink
    palette.button: paper
    palette.buttonText: ink
    background: Rectangle { radius: 10; color: point.paper; border.color: point.borderInk }

    function refresh() {
        body.snapshot = controller.resistiveOperatingPoint()
        list.positionViewAtBeginning()
    }
    onAboutToShow: refresh()
    onOpened: (list.visible && list.count ? list : closeButton).forceActiveFocus()

    contentItem: ColumnLayout {
        id: body
        objectName: "operatingPointContent"
        property var snapshot: ({ok:false, sections:[]})
        readonly property var rows: (snapshot.sections || []).reduce((all, s) =>
            all.concat((s.rows || []).map(r => ({section:s.title, data:r}))), [])
        spacing: 8
        QC.Label {
            Layout.fillWidth: true
            text: "Calculado por el motor CC · no es una lectura del multímetro."
            textFormat: Text.PlainText
            wrapMode: Text.WordWrap
            color: point.ink
            font.bold: true
        }
        QC.Label {
            Layout.fillWidth: true
            visible: text.length > 0 && !point.stale
            text: [body.snapshot.origin, body.snapshot.reference].filter(Boolean).join(" · ")
            textFormat: Text.PlainText
            wrapMode: Text.WordWrap
            color: point.quiet
        }
        QC.Label {
            objectName: "opState"
            Layout.fillWidth: true
            visible: text.length > 0
            text: point.stale ? "El montaje cambió. Actualice para volver a calcular."
                : !body.snapshot.ok ? (body.snapshot.reason || "Punto de operación no disponible.") : ""
            textFormat: Text.PlainText
            wrapMode: Text.WordWrap
            color: point.ink
        }
        ListView {
            id: list
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            visible: !point.stale && body.rows.length > 0
            activeFocusOnTab: visible
            keyNavigationEnabled: true
            spacing: 3
            model: body.rows
            Accessible.role: Accessible.List
            Accessible.name: "Valores calculados de corriente continua"
            QC.ScrollBar.vertical: QC.ScrollBar {}
            section.property: "section"
            section.delegate: QC.Label {
                required property string section
                text: section
                textFormat: Text.PlainText
                color: point.ink
                font.bold: true
                padding: 5
            }
            delegate: Rectangle {
                id: row
                required property var modelData
                readonly property var sample: modelData.data
                readonly property string result: sample.available ? (sample.reading || "No disponible")
                    : (sample.reading && !/[0-9]/.test(sample.reading) ? sample.reading : "Sin contacto")
                objectName: "opRow_" + sample.id
                width: ListView.view.width - 12
                height: fields.implicitHeight + 14
                radius: 4
                color: ListView.isCurrentItem && list.activeFocus ? (point.darkTheme ? "#263e52" : "#deedf8") : point.paper
                border.color: point.borderInk
                Accessible.role: Accessible.ListItem
                Accessible.name: [sample.symbol,sample.label,result].filter(Boolean).join(", ")
                Accessible.description: sample.detail || ""
                RowLayout {
                    id: fields
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.margins: 8
                    y: 7
                    ColumnLayout {
                        Layout.fillWidth: true
                        QC.Label {
                            Layout.fillWidth: true
                            text: [row.sample.symbol,row.sample.label].filter(Boolean).join(" · ")
                            textFormat: Text.PlainText
                            wrapMode: Text.Wrap
                            color: point.ink
                        }
                        QC.Label {
                            Layout.fillWidth: true
                            visible: text.length > 0
                            text: row.sample.detail || ""
                            textFormat: Text.PlainText
                            wrapMode: Text.Wrap
                            color: point.quiet
                        }
                    }
                    QC.Label {
                        objectName: "opReading_" + row.sample.id
                        Layout.preferredWidth: point.width < 490 ? 107 : 146
                        text: row.result
                        textFormat: Text.PlainText
                        wrapMode: Text.Wrap
                        horizontalAlignment: Text.AlignRight
                        font.bold: true
                        color: point.ink
                    }
                }
            }
        }
        Item { Layout.fillHeight: true; visible: !list.visible }
        RowLayout {
            Layout.fillWidth: true
            Basic.Button { objectName: "opRefresh"; text: "Actualizar"; onClicked: point.refresh() }
            Item { Layout.fillWidth: true }
            Basic.Button { id: closeButton; objectName: "opClose"; text: "Cerrar"; onClicked: point.close() }
        }
    }
}
