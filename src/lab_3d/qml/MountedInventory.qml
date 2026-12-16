pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls as QC
import QtQuick.Controls.Basic as Basic
import QtQuick.Layouts
import QtQuick.Dialogs as Files

QC.Dialog {
    id: inv
    objectName: "boardInventory"
    required property var controller
    property bool darkTheme: true
    readonly property color paper: darkTheme ? "#182433" : "#fcfdfe"
    readonly property color ink: darkTheme ? "#eef5fb" : "#10263a"
    readonly property color muted: darkTheme ? "#b5c6d8" : "#4a637b"
    readonly property color rule: darkTheme ? "#718ba4" : "#697e91"
    readonly property bool stale: visible && String(controller.schematicBenchRevision) !== String(body.snapshot.revision)
    property string notice: ""
    property var activeFaults: []
    title: "Lista del montaje"
    parent: QC.Overlay.overlay
    anchors.centerIn: parent
    modal: true
    focus: true
    width: Math.min(780, parent ? parent.width - 24 : 780)
    height: Math.min(550, parent ? parent.height - 24 : 550)
    palette.window: paper
    palette.windowText: ink
    palette.button: paper
    palette.buttonText: ink
    background: Rectangle { color: inv.paper; border.color: inv.rule; radius: 10 }
    function refresh() {
        body.snapshot = controller.mountedInventory()
        activeFaults = controller.benchFaultedComponents()
    }
    function faultFor(ref) {
        for (const fault of activeFaults)
            if (fault.compId === ref) return String(fault.failure)
        return ""
    }
    onAboutToShow: { notice = ""; refresh() }
    onOpened: closeButton.forceActiveFocus()
    onAboutToHide: controller.setBenchReworkEsdConnected(false)

    Files.FileDialog {
        id: csv
        title: "Guardar lista del montaje"
        fileMode: Files.FileDialog.SaveFile
        nameFilters: ["CSV (*.csv)"]
        defaultSuffix: "csv"
        property string openedToken: ""
        onAccepted: {
            if (!inv.controller.exportMountedInventoryCsv(selectedFile, openedToken)) {
                inv.notice = String(inv.controller.statusNotice || "No se guardó el CSV.")
                inv.refresh()
            } else inv.notice = "CSV guardado."
        }
    }

    contentItem: ColumnLayout {
        id: body
        objectName: "inventoryContent"
        property var snapshot: ({groups:[],revision:"",componentCount:0,wireCount:0,connectedSources:0})
        spacing: 9
        QC.Label {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            textFormat: Text.PlainText
            color: inv.muted
            text: body.snapshot.componentCount + " componentes · " + body.snapshot.wireCount + " cables · " +
                body.snapshot.connectedSources + " fuentes conectadas"
        }
        Basic.CheckBox {
            objectName: "benchReworkEsd"
            visible: body.snapshot.componentCount > 0
            text: "Pulsera ESD virtual"
            Accessible.description: "Se desconecta al cambiar el montaje o cerrar esta lista."
            checked: inv.controller.benchReworkEsdConnected
            onToggled: inv.controller.setBenchReworkEsdConnected(checked)
        }
        RowLayout {
            Layout.fillWidth: true
            visible: list.count > 0
            QC.Label { Layout.preferredWidth: 128; text: "Referencias"; color: inv.ink; font.bold: true }
            QC.Label { Layout.preferredWidth: 63; text: "Cantidad"; color: inv.ink; font.bold: true }
            QC.Label { Layout.fillWidth: true; text: "Componente"; color: inv.ink; font.bold: true }
        }
        QC.Label {
            objectName: "inventoryEmpty"
            Layout.fillWidth: true
            visible: list.count === 0
            text: "La mesa está vacía. Aquí aparecen piezas y conexiones del montaje, no del borrador."
            wrapMode: Text.WordWrap
            color: inv.ink
        }
        ListView {
            id: list
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            spacing: 8
            model: body.snapshot.groups || []
            activeFocusOnTab: count > 0
            QC.ScrollBar.vertical: QC.ScrollBar {}
            Accessible.role: Accessible.List
            Accessible.name: "Elementos del montaje"
            section.property: "section"
            section.delegate: QC.Label {
                required property string section
                text: section
                textFormat: Text.PlainText
                color: inv.muted
                font.bold: true
                padding: 5
            }
            delegate: Rectangle {
                id: entry
                required property var modelData
                objectName: "inventoryRow_" + modelData.first
                readonly property string fault: inv.faultFor(modelData.first)
                readonly property bool coldJoint: fault === "fault_cold_solder"
                width: ListView.view.width - 12
                height: columns.implicitHeight + 16
                color: ListView.isCurrentItem && list.activeFocus ? (inv.darkTheme ? "#263e52" : "#deedf8") : inv.paper
                border.color: inv.rule
                border.width: ListView.isCurrentItem && list.activeFocus ? 2 : 1
                radius: 5
                Accessible.role: Accessible.ListItem
                Accessible.name: modelData.refs + ", " + modelData.quantity + ", " + modelData.label
                Accessible.description: modelData.description
                RowLayout {
                    id: columns
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.margins: 8
                    y: 8
                    QC.Label { Layout.preferredWidth: 112; Layout.alignment: Qt.AlignTop; text: entry.modelData.refs; textFormat: Text.PlainText; wrapMode: Text.Wrap; color: inv.ink }
                    QC.Label { Layout.preferredWidth: 63; Layout.alignment: Qt.AlignTop; text: String(entry.modelData.quantity); color: inv.ink }
                    ColumnLayout {
                        Layout.fillWidth: true
                        QC.Label { Layout.fillWidth: true; text: entry.modelData.label; textFormat: Text.PlainText; wrapMode: Text.Wrap; font.bold: true; color: inv.ink }
                        QC.Label { Layout.fillWidth: true; text: entry.modelData.description || ""; textFormat: Text.PlainText; wrapMode: Text.Wrap; color: inv.muted }
                        Flow {
                            Layout.fillWidth: true
                            visible: Boolean(entry.modelData.first) && entry.modelData.section !== "Fuentes" && entry.modelData.section !== "Cables"
                            spacing: 6
                            Basic.Button {
                                objectName: "faultInject_" + entry.modelData.first
                                text: "Inyectar avería"
                                font.pixelSize: 11
                                onClicked: {
                                    var modes = inv.controller.componentFaultCatalog(entry.modelData.first)
                                    if (modes && modes.length > 0) {
                                        var r = inv.controller.injectBenchComponentFault(entry.modelData.first, modes[0].id)
                                        inv.notice = r.ok ? ("Avería activa en " + entry.modelData.first + ": " + r.faultName) : String(r.error || "")
                                        inv.refresh()
                                    }
                                }
                            }
                            Basic.Button {
                                objectName: "faultRepair_" + entry.modelData.first
                                text: entry.coldJoint ? "Resoldar " + entry.modelData.first : "Reparar"
                                font.pixelSize: 11
                                onClicked: {
                                    var r = inv.controller.repairBenchComponentFault(entry.modelData.first, entry.coldJoint ? "solder_joint" : "")
                                    inv.notice = r.ok ? ("Reparado: " + entry.modelData.first) : String(r.error || "")
                                    inv.refresh()
                                }
                            }
                            Basic.Button {
                                objectName: "faultCold_" + entry.modelData.first
                                visible: entry.modelData.kind === "R" && !entry.fault
                                enabled: !inv.stale
                                text: "Simular soldadura fría en " + entry.modelData.first
                                font.pixelSize: 11
                                onClicked: {
                                    const r = inv.controller.injectBenchComponentFault(entry.modelData.first, "fault_cold_solder")
                                    inv.notice = r.ok ? "Soldadura fría activa en " + entry.modelData.first : String(r.error || "")
                                    inv.refresh()
                                }
                            }
                            Basic.Button {
                                objectName: "faultContinuity_" + entry.modelData.first
                                visible: entry.coldJoint
                                enabled: !inv.stale
                                text: "Continuidad en " + entry.modelData.first
                                font.pixelSize: 11
                                onClicked: {
                                    const r = inv.controller.diagnoseBenchComponentFault(entry.modelData.first, "probe_continuity")
                                    inv.notice = r.ok
                                        ? "Continuidad en circuito: " + Number(r.ohms).toLocaleString(Qt.locale(), "f", 2)
                                          + " Ω · " + (r.beep ? "con tono." : "sin tono.") + " No se cambió el montaje."
                                        : String(r.error || "")
                                }
                            }
                        }
                    }
                }
            }
        }
        QC.Label {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            textFormat: Text.PlainText
            color: inv.ink
            visible: text.length > 0
            text: inv.stale ? "El montaje cambió. Actualice la lista." : inv.notice
        }
        RowLayout {
            Layout.fillWidth: true
            Basic.Button { text: "Actualizar"; visible: inv.stale; onClicked: { inv.notice = ""; inv.refresh() } }
            Item { Layout.fillWidth: true }
            Basic.Button {
                objectName: "inventoryCsv"
                text: "Guardar CSV…"
                enabled: !inv.stale && list.count > 0
                onClicked: { csv.openedToken = body.snapshot.token; csv.open() }
            }
            Basic.Button { id: closeButton; objectName: "inventoryClose"; text: "Cerrar"; onClicked: inv.close() }
        }
    }
}
