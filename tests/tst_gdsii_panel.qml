import QtQuick
import QtQuick.Dialogs as FileDialogs
import QtTest
import "../src/lab_3d/qml" as Lab

// Exercise the actual panel and Qt Quick FileDialog. The spy below does
// not write files or emulate DRC; gdsii_panel_export_tests checks the
// separate C++ writer, bytes and races. Native OS dialogs are not covered.
Item {
    id: host
    width: 430
    height: 820

    QtObject {
        id: observed
        property var acBodeMap: ({})
        property var signalsEmMap: ({})
        property var controlAnalysisMap: ({})
        property bool ngspiceAvailable: false
        property bool scopeBodeOverlay: false
        property int analyses: 0
        property int saves: 0
        property bool deny: false
        property string cell: ""
        property string revision: ""
        property string format: ""
        property string destination: ""
        signal analysisChanged()
        function v4AnalyzePanelGdsii(name) {
            analyses++
            cell = name
            if (!name.length) return { ok: false, error: "Indique el nombre de la celda." }
            return { ok: true, cellName: name, parsedBoundaryCount: 11,
                     exportRevision: "local-" + analyses,
                     maskPreview: "data:image/svg+xml;base64," + Qt.btoa(
                         '<svg xmlns="http://www.w3.org/2000/svg" width="960" height="640">' +
                         '<rect width="960" height="640" fill="#0B1220"/>' +
                         '<text x="780" y="100" font-size="13" fill="#FFFFFF">5  METAL1 (3)</text></svg>') }
        }
        function v4SavePanelGdsii(ticket, kind, selected) {
            saves++
            revision = ticket
            format = kind
            destination = selected.toString()
            if (deny) return { ok: false, error: "No se pudo crear el archivo." }
            return { ok: true, path: destination, bytes: kind === "gds" ? 826 : 2905 }
        }
    }

    Lab.TecAnalysisPanel {
        id: panel
        anchors.fill: parent
        bridgeRef: observed
        initialized: true
        activeTab: 3
    }

    TestCase {
        name: "GdsiiExportPanel"
        when: windowShown

        function child(name) {
            let item = findChild(panel, name)
            // Qt can reparent Popup content to the overlay of this window.
            if (!item && name.indexOf("gdsiiZoom") === 0 && host.Window.contentItem)
                item = findChild(host.Window.contentItem, name)
            verify(item !== undefined && item !== null, name)
            return item
        }
        function choose(key) {
            const selector = child("multiSolverSelector")
            for (let i = 0; i < selector.count; ++i) {
                if (selector.model[i].k === key) {
                    selector.currentIndex = i
                    return
                }
            }
            fail("No se encontró " + key)
        }
        function execute() {
            mouseClick(child("multiSolverExecute"))
            tryCompare(child("gdsiiSaveBinary"), "enabled", true)
            tryCompare(child("gdsiiSaveSvg"), "enabled", true)
        }
        function selector(kind) {
            const dialog = child("gdsiiSaveDialog")
            mouseClick(child(kind === "gds" ? "gdsiiSaveBinary" : "gdsiiSaveSvg"))
            tryCompare(dialog, "visible", true)
            compare(dialog.fileMode, FileDialogs.FileDialog.SaveFile)
            compare(dialog.defaultSuffix, kind)
            verify(dialog.nameFilters[0].indexOf("*." + kind) >= 0)
            compare(dialog.pendingRevision, panel.multiResult.exportRevision)
            verify(dialog.selectedFile.toString().indexOf("selector-") < 0, "No heredar el destino anterior")
            return dialog
        }
        // Inject the URL in QML. FileDialog.accept() would replace the
        // value with the platform helper result, outside this test.
        function acceptSelection(dialog, target) {
            dialog.selectedFile = target
            compare(dialog.selectedFile.toString(), target.toString())
            dialog.done(FileDialogs.FileDialog.Accepted)
            tryCompare(dialog, "visible", false)
            compare(dialog.pendingRevision, "")
        }
        function init() {
            choose("vlsi_gdsii")
            tryCompare(child("gdsiiExportPanel"), "visible", true)
            const dialog = child("gdsiiSaveDialog")
            dialog.options = FileDialogs.FileDialog.DontUseNativeDialog
            dialog.currentFolder = Qt.resolvedUrl(".")
            child("gdsiiCellName").text = "INV_TEC_TEST"
            panel.multiResult = ({})
            observed.analyses = 0
            observed.saves = 0
            observed.deny = false
            if (host.Window.window) host.Window.window.requestActivate()
            waitForRendering(panel)
        }
        function cleanup() {
            const dialog = child("gdsiiSaveDialog")
            if (dialog.visible) dialog.reject()
            const zoom = child("gdsiiZoom")
            if (zoom.visible) zoom.close()
            if (host.Window.window) host.Window.window.requestActivate()
        }
        function test_preview_and_edit() {
            compare(child("gdsiiSaveBinary").enabled, false)
            compare(child("gdsiiSaveSvg").enabled, false)
            compare(child("gdsiiEnlarge").enabled, false)
            execute()
            compare(observed.cell, "INV_TEC_TEST")
            tryCompare(child("gdsiiMaskPreview"), "status", Image.Ready)
            tryCompare(child("gdsiiMaskPreview"), "visible", true)
            const report = child("multiSolverResult").text
            verify(report.indexOf("INV_TEC_TEST") >= 0)
            verify(report.indexOf("base64") < 0 && report.indexOf("exportRevision") < 0)
            const field = child("gdsiiCellName")
            field.forceActiveFocus()
            field.selectAll()
            keyClick(Qt.Key_A)
            tryCompare(child("gdsiiSaveBinary"), "enabled", false)
            compare(child("gdsiiMaskPreview").visible, false)
            compare(child("gdsiiEnlarge").enabled, false)
            execute()
            compare(observed.analyses, 2)
            choose("rf_pll")
            choose("vlsi_gdsii")
            tryCompare(child("gdsiiSaveSvg"), "enabled", false)
            compare(observed.saves, 0)
        }
        function test_empty_cell_and_recovery() {
            execute()
            const field = child("gdsiiCellName")
            field.forceActiveFocus()
            field.selectAll()
            keyClick(Qt.Key_Backspace)
            compare(field.text, "")
            mouseClick(child("multiSolverExecute"))
            compare(observed.cell, "")
            compare(child("multiSolverResult").text, "Error: Indique el nombre de la celda.")
            compare(child("gdsiiSaveBinary").enabled, false)
            compare(child("gdsiiEnlarge").enabled, false)
            field.forceActiveFocus()
            keyClick(Qt.Key_X)
            keyClick(Qt.Key_Return)
            tryCompare(child("gdsiiSaveSvg"), "enabled", true)
            compare(observed.analyses, 3)
            compare(observed.saves, 0)
        }
        function test_full_size_legend_and_keyboard() {
            execute()
            const open = child("gdsiiEnlarge")
            const zoom = child("gdsiiZoom")
            const thumb = child("gdsiiMaskPreview")
            tryCompare(open, "enabled", true)
            open.forceActiveFocus()
            keyClick(Qt.Key_Space)
            tryCompare(zoom, "visible", true)
            const view = child("gdsiiZoomViewport")
            const image = child("gdsiiZoomImage")
            tryCompare(image, "status", Image.Ready)
            tryCompare(view, "activeFocus", true)
            compare(image.source.toString(), thumb.source.toString())
            compare(image.paintedWidth, 960)
            compare(image.paintedHeight, 640)
            verify(view.width < image.paintedWidth)
            verify(view.width >= 180)
            verify(view.height >= 276)
            keyClick(Qt.Key_End)
            tryCompare(view, "contentX", view.contentWidth - view.width)
            verify(view.contentX <= 780 && view.contentX + view.width >= 960)
            keyClick(Qt.Key_Home)
            tryCompare(view, "contentX", 0)
            keyClick(Qt.Key_Right)
            verify(view.contentX > 0)
            keyClick(Qt.Key_Left)
            tryCompare(view, "contentX", 0)
            mouseClick(child("gdsiiZoomLegend"))
            tryCompare(view, "contentX", view.contentWidth - view.width)
            keyClick(Qt.Key_Escape)
            tryCompare(zoom, "visible", false)
            tryCompare(open, "activeFocus", true)
            mouseClick(open)
            tryCompare(zoom, "visible", true)
            mouseClick(child("gdsiiZoomClose"))
            tryCompare(zoom, "visible", false)
            mouseClick(open)
            tryCompare(zoom, "visible", true)
            panel.multiResult = ({})
            tryCompare(zoom, "visible", false)
            tryCompare(open, "enabled", false)
            compare(observed.analyses, 1)
            compare(observed.saves, 0)
        }
        function test_without_preview_zoom_stays_disabled() {
            panel.multiResult = ({ ok: true, exportRevision: "held-result" })
            const open = child("gdsiiEnlarge")
            tryCompare(open, "enabled", false)
            compare(child("gdsiiMaskPreview").visible, false)
            mouseClick(open)
            compare(child("gdsiiZoom").visible, false)
            compare(observed.saves, 0)
        }
        function test_cancel_both_formats() {
            execute()
            for (const kind of ["gds", "svg"]) {
                const dialog = selector(kind)
                dialog.reject()
                tryCompare(dialog, "visible", false)
                compare(dialog.pendingRevision, "")
                compare(observed.saves, 0)
            }
        }
        function test_saves_forward_selected_url() {
            execute()
            for (const kind of ["svg", "gds"]) {
                const dialog = selector(kind)
                const target = Qt.resolvedUrl("selector-test-" + kind + "." + kind)
                acceptSelection(dialog, target)
                compare(observed.format, kind)
                compare(observed.destination, target.toString())
                compare(observed.revision, "local-1")
                const status = child("gdsiiSaveStatus").text
                verify(status.indexOf(kind === "gds" ? "826 B" : "2905 B") >= 0)
            }
            compare(observed.saves, 2)
            compare(observed.analyses, 1)
        }
        function test_changed_result_rejects_pending_save() {
            execute()
            const dialog = selector("svg")
            panel.multiResult = ({})
            acceptSelection(dialog, Qt.resolvedUrl("selector-stale.svg"))
            compare(observed.saves, 0)
            verify(child("gdsiiSaveStatus").text.indexOf("cambió") >= 0)
        }
        function test_native_error_never_displays_success() {
            execute()
            observed.deny = true
            const dialog = selector("gds")
            acceptSelection(dialog, Qt.resolvedUrl("selector-rejected.gds"))
            compare(observed.saves, 1)
            compare(child("gdsiiSaveStatus").text, "No se pudo crear el archivo.")
        }
    }
}
