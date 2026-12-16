import QtQuick
import QtQuick.Controls
import QtTest
import "../src/lab_3d/qml" as Lab

Item {
    id: host
    property int fired: 0
    Shortcut {
        sequence: prefs.keys.top
        enabled: !prefs.visible
        autoRepeat: false
        onActivated: host.fired++
    }
    width: 640
    height: 480
    Lab.BenchPreferences { id: prefs; persistent: false }
    Component {
        id: isolated
        Lab.BenchPreferences {
            settingsLocation: Qt.resolvedUrl("../build/test-results/atajos-pruebas.ini")
            persistent: true
        }
    }
    TestCase {
        name: "BenchPreferences"
        when: windowShown

        function init() {
            prefs.restore("")
            prefs.open()
            tryCompare(prefs, "opened", true)
            verify(!prefs.storageActive)
        }
        function cleanup() {
            prefs.close()
            tryCompare(prefs, "visible", false)
            verify(!prefs.storageActive)
        }
        function test_initial_values_and_size() {
            compare(prefs.leftExtra, 0)
            compare(prefs.rightSize, 354)
            compare(prefs.keys, {fullscreen: "F11", labs: "Ctrl+L", schematic: "Ctrl+E",
                    controls: "Ctrl+I", recenter: "Ctrl+0", top: "Ctrl+T", orthographic: "Ctrl+Shift+O"})
            verify(prefs.valid)
            verify(prefs.height > 300 && prefs.height <= 456)
            for (const action of prefs.actions) {
                const selector = findChild(prefs.contentItem, "shortcut_" + action.key)
                verify(selector !== null)
                compare(selector.currentText, prefs.keys[action.key])
            }
        }
        function test_graphics_quality_transaction_and_migration() {
            const selector = findChild(prefs.contentItem, "graphicsQuality")
            verify(selector)
            compare(selector.currentText, "Automática")
            prefs.draftQuality = "light"
            prefs.reject()
            compare(prefs.graphicsQuality, "auto")
            prefs.open()
            tryCompare(prefs, "opened", true)
            compare(prefs.draftQuality, "auto")
            prefs.draftQuality = "light"
            prefs.accept()
            compare(prefs.graphicsQuality, "light")
            const serialized = prefs.serialize()
            prefs.restore('{"quality":"unsupported"}')
            compare(prefs.graphicsQuality, "auto")
            prefs.restore(serialized)
            compare(prefs.graphicsQuality, "light")
            prefs.open()
            tryCompare(prefs, "opened", true)
            prefs.editDefaults()
            prefs.accept()
            compare(prefs.graphicsQuality, "auto")
        }
        function test_unsupported_keys_and_duplicate_rejected() {
            for (const key of ["Escape", "Ctrl+Y", "Ctrl+Z", "Ctrl+C", "Alt+F4", "g", "Ctrl+1,Ctrl+2", ""])
                verify(!prefs.choose("top", key))
            verify(!prefs.choose("unknown", "F2"))
            verify(prefs.choose("top", "Ctrl+L"))
            verify(!prefs.valid)
            verify(!prefs.commit())
            compare(prefs.keys.top, "Ctrl+T")
            verify(prefs.choose("labs", "Ctrl+T"))
            verify(prefs.valid)
            prefs.accept()
            compare(prefs.keys.top, "Ctrl+L")
            compare(prefs.keys.labs, "Ctrl+T")
        }
        function test_cancel_is_transactional() {
            verify(prefs.choose("controls", "Ctrl+2"))
            findChild(prefs.contentItem, "rightSizePixels").value = 545
            prefs.reject()
            compare(prefs.rightSize, 354)
            compare(prefs.keys.controls, "Ctrl+I")
            prefs.open()
            tryCompare(prefs, "opened", true)
            compare(findChild(prefs.contentItem, "shortcut_controls").currentText, "Ctrl+I")
        }
        function test_roundtrip_resize_and_reset() {
            verify(prefs.choose("orthographic", "F7"))
            findChild(prefs.contentItem, "rightSizePixels").value = 545
            findChild(prefs.contentItem, "leftExtraPixels").value = 110
            prefs.accept()
            const saved = prefs.serialize()
            prefs.restore("")
            prefs.restore(saved)
            compare(prefs.leftExtra, 110)
            compare(prefs.rightSize, 545)
            compare(prefs.keys.orthographic, "F7")
            prefs.open()
            tryCompare(prefs, "opened", true)
            prefs.editDefaults()
            prefs.accept()
            compare(prefs.leftExtra, 0)
            compare(prefs.rightSize, 354)
            compare(prefs.keys.orthographic, "Ctrl+Shift+O")
        }
        function test_shortcut_after_apply_and_reset() {
            const apply = findChild(prefs.footer, "savePreferences")
            const reset = findChild(prefs.footer, "resetPreferences")
            verify(apply && reset)
            host.fired = 0
            keyClick(Qt.Key_T, Qt.ControlModifier)
            compare(host.fired, 0)
            verify(prefs.choose("top", "Ctrl+L"))
            verify(!apply.enabled)
            verify(prefs.choose("top", "F6"))
            verify(apply.enabled)
            mouseClick(apply)
            tryCompare(prefs, "visible", false)
            keyClick(Qt.Key_T, Qt.ControlModifier)
            compare(host.fired, 0)
            keyClick(Qt.Key_F6)
            compare(host.fired, 1)
            prefs.open()
            tryCompare(prefs, "opened", true)
            mouseClick(reset)
            compare(prefs.keys.top, "F6")
            mouseClick(apply)
            tryCompare(prefs, "visible", false)
            keyClick(Qt.Key_T, Qt.ControlModifier)
            compare(host.fired, 2)
        }
        function test_isolated_settings_backend() {
            // Real QSettings, but only under the test output directory.
            const editor = createTemporaryObject(isolated, prefs.parent)
            verify(editor !== null)
            tryVerify(() => editor.storageActive)
            verify(editor.settingsLocation.toString().endsWith("/build/test-results/atajos-pruebas.ini"))
            editor.restore("")
            editor.open()
            tryCompare(editor, "opened", true)
            verify(editor.choose("top", "F6"))
            editor.accept()
            editor.leftExtra = 97
            editor.rightSize = 429
            editor.persistent = false
            tryVerify(() => !editor.storageActive)
            editor.restore("")
            compare(editor.keys.top, "Ctrl+T")
            editor.persistent = true
            tryVerify(() => editor.storageActive)
            compare(editor.keys.top, "F6")
            compare(editor.leftExtra, 97)
            compare(editor.rightSize, 429)
        }
        function test_invalid_persisted_input() {
            prefs.restore('{"left":-20,"right":99999,"keys":{"controls":"Ctrl+X"}}')
            compare(prefs.leftExtra, 0)
            compare(prefs.rightSize, 354)
            compare(prefs.keys, prefs.defaults)
            prefs.restore('{"left":40,"right":360,"keys":null}')
            compare(prefs.leftExtra, 40)
            compare(prefs.rightSize, 360)
            compare(prefs.keys, prefs.defaults)
            prefs.restore("not json")
            compare(prefs.leftExtra, 0)
            compare(prefs.rightSize, 354)
            compare(prefs.keys, prefs.defaults)
        }
    }
    Component {
        id: trayFixture
        Lab.ComponentCatalog {
            bench: QtObject {
                property string pendingHoleA: ""
                property string activeTool: "inspect"
                property string customCompKind: ""
                property real customCompValue: 0
                property string ledColor: "#ff0000"
            }
            editor: QtObject {
                property bool hasSource: false
                property string lastKind: ""
                property real lastValue: 0
                function hasSymbol(kind) { return kind !== "wire" }
                function pickSymbol(kind, value) {
                    lastKind = kind
                    lastValue = value || 0
                    return true
                }
            }
        }
    }
    TestCase {
        name: "ComponentTray"
        when: windowShown
        function openTray(location = "") {
            const dialog = createTemporaryObject(trayFixture, host, {trayLocation: location})
            verify(dialog)
            dialog.present(null)
            tryCompare(dialog, "opened", true)
            compare(dialog.trayStore.active, location.toString() !== "")
            return dialog
        }
        function control(dialog, name) {
            const q = findChild(dialog.contentItem, "component" + name)
            verify(q && q.visible, name + " should be visible")
            return q
        }
        function press(dialog, name) {
            // A newly visible tray/page must have its final geometry before
            // Qt dispatches the click, not two still overlapping delegates.
            verify(waitForPolish(host.Window.window))
            const q = control(dialog, name)
            verify(q.enabled && q.width >= 28 && q.height >= 28, name + " should be actionable")
            mouseClick(q)
            wait(0)
        }
        function test_setting_roundtrip_and_destination() {
            const location = Qt.resolvedUrl("../build/test-results/catalogo-pruebas.ini")
            const writer = openTray(location)
            verify(writer.restoreTray("[]"))
            control(writer,"Nominal").text = "2,2kΩ"
            press(writer,"TrayAdd")
            compare(writer.tray.length, 1)
            control(writer,"Nominal").text = "2200 Ω"
            verify(!control(writer,"TrayAdd").enabled)
            control(writer,"Nominal").text = "2,2MΩ"
            press(writer,"TrayAdd")
            compare(writer.tray.length, 2)
            compare(writer.bench.activeTool, "inspect")
            press(writer,"Cancel")
            tryCompare(writer,"visible",false)
            writer.trayLocation = ""
            tryVerify(() => !writer.trayStore.active)
            const reader = openTray(location)
            compare(reader.tray.length, 2)
            control(reader,"Search").text = "desconocido"
            compare(reader.matches.length, 0)
            const tile = control(reader,"TrayUse_0")
            tile.forceActiveFocus(Qt.TabFocusReason)
            tryCompare(tile,"activeFocus",true)
            keyClick(Qt.Key_Space)
            tryCompare(reader,"valueSI",2200)
            compare(control(reader,"Nominal").text, "2,2")
            compare(reader.bench.activeTool, "inspect")
            compare(reader.editor.lastKind, "")
            press(reader,"PlaceBoard")
            compare(reader.bench.activeTool, "CUSTOM")
            compare(reader.bench.customCompKind, "R")
            compare(reader.bench.customCompValue, 2200)
            reader.present(null)
            tryCompare(reader,"opened",true)
            press(reader,"TrayUse_1")
            press(reader,"PlaceScheme")
            compare(reader.editor.lastKind, "R")
            compare(reader.editor.lastValue, 2200000)
            compare(reader.bench.customCompValue, 2200)
        }
        function test_reject_corrupt_or_duplicate_preferences() {
            const dialog = openTray()
            verify(dialog.restoreTray('[{"kind":"R","number":"1","prefix":"m"},{"kind":"R","number":"1","prefix":"M"}]'))
            const saved = JSON.stringify(dialog.tray)
            for (const malformed of [
                "not JSON", "{}", '[null]', '[{"kind":"missing"}]', '[{"kind":"CH1","negative":1}]',
                '[{"kind":"LED","tool":"CUSTOM"}]', '[{"kind":"C","number":"1e309","prefix":"k"}]',
                '[{"kind":"R","number":"0","prefix":""}]', '[{"kind":"C","number":"4k","prefix":"k"}]',
                '[{"kind":"R","number":"2.2","prefix":"k"},{"kind":"R","number":"2200","prefix":""}]',
                JSON.stringify(Array.from({length:25}, (_,i) => ({kind:"R",number:String(i+1),prefix:""})))
            ]) {
                verify(!dialog.restoreTray(malformed), malformed)
                compare(JSON.stringify(dialog.tray), saved)
                compare(dialog.bench.activeTool, "inspect")
            }
            press(dialog,"TrayUse_0")
            compare(dialog.valueSI, 0.001)
            press(dialog,"TrayUse_1")
            compare(dialog.valueSI, 1000000)
        }
        function test_paging_pending_pin_and_terminal() {
            const dialog = openTray()
            verify(dialog.restoreTray('[{"kind":"BJT_NPN"},{"kind":"CH1","negative":false},{"kind":"CH1","negative":true}]'))
            compare(dialog.traySlots,2)
            press(dialog,"TrayUse_0")
            verify(!control(dialog,"PlaceBoard").enabled)
            verify(control(dialog,"PlaceScheme").enabled)
            press(dialog,"TrayNext")
            dialog.bench.pendingHoleA = "H:0:18"
            verify(!control(dialog,"TrayUse_2").enabled)
            verify(!control(dialog,"PlaceScheme").enabled)
            verify(!control(dialog,"TrayAdd").enabled)
            dialog.bench.pendingHoleA = ""
            dialog.editor.hasSource = true
            press(dialog,"TrayUse_2")
            verify(dialog.negativeTerminal)
            compare(dialog.bench.activeTool,"inspect")
            verify(!control(dialog,"PlaceScheme").enabled)
            press(dialog,"TrayRemove_2")
            compare(dialog.trayPage,0)
            compare(dialog.tray.length,2)
            verify(dialog.negativeTerminal)
            press(dialog,"PlaceBoard")
            compare(dialog.bench.activeTool,"PSU_CH1_NEG")
        }
        function test_tray_layout_data() {
            return [{tag:"compact-dark", w:640, h:480, dark:true, slots:2},
                    {tag:"desktop-light", w:960, h:720, dark:false, slots:3}]
        }
        function test_tray_layout(data) {
            const surface = host.Window.window
            const w = surface.width, h = surface.height
            try {
                surface.width = data.w
                surface.height = data.h
                const dialog = openTray()
                dialog.darkTheme = data.dark
                verify(dialog.restoreTray('[{"kind":"R","number":"2,2","prefix":"k"},{"kind":"CP","number":"100","prefix":"µ"},{"kind":"CH1","negative":true},{"kind":"BJT_NPN"}]'))
                tryCompare(dialog, "traySlots", data.slots)
                verify(waitForPolish(surface))
                const pane = dialog.contentItem
                const row = ["TrayPrev"]
                for (let i = 0; i < data.slots; ++i) row.push("TrayUse_" + i, "TrayRemove_" + i)
                row.push("TrayNext")
                let edge = 0
                for (const name of row) {
                    const q = control(dialog, name)
                    const origin = q.mapToItem(pane, 0, 0)
                    verify(q.width >= 28 && q.height >= 28 && q.activeFocusOnTab, name)
                    verify(origin.x >= edge - 0.5 && origin.y >= 0 && origin.y + q.height <= pane.height, name)
                    edge = origin.x + q.width
                }
                waitForRendering(pane, 100)
                grabImage(host.Overlay.overlay).save("D:/Proyectos/Emulador Electrónica/build/test-results/bandeja-" + data.tag + ".png")
                verify(edge <= pane.width + 0.5, "Goes to " + edge + " inside " + pane.width)
            } finally {
                surface.width = w
                surface.height = h
            }
        }
    }
}
