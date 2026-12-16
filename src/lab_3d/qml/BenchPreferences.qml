pragma ComponentBehavior: Bound
import QtCore
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// The application owns the shortcuts. This editor only commits a complete,
// conflict-free mapping and the two sizes used by the existing resize grips.
Dialog {
    id: prefs
    title: "Ajustes del laboratorio"
    modal: true
    focus: true
    anchors.centerIn: parent
    width: Math.min(460, parent ? parent.width - 24 : 460)
    height: Math.min(implicitHeight, parent ? parent.height - 24 : 456)
    padding: 14
    closePolicy: Popup.CloseOnEscape

    // No persistent backend exists unless the interactive host opts in.
    property bool persistent: false
    property url settingsLocation: StandardPaths.writableLocation(StandardPaths.AppConfigLocation).toString()
                                  + "/interfaz.ini"
    property real leftExtra: 0
    property real rightSize: 354
    property string graphicsQuality: "auto"
    property string draftQuality: "auto"
    property bool darkTheme: false
    property bool hasSavedTheme: false
    readonly property var qualityValues: ["auto", "high", "light"]
    readonly property var defaults: ({
        fullscreen: "F11", labs: "Ctrl+L", schematic: "Ctrl+E", controls: "Ctrl+I",
        recenter: "Ctrl+0", top: "Ctrl+T", orthographic: "Ctrl+Shift+O"
    })
    readonly property var actions: [
        { key: "fullscreen", label: "Pantalla completa" },
        { key: "labs", label: "Prácticas y Cursos" },
        { key: "schematic", label: "Esquemático 2D" },
        { key: "controls", label: "Controles" },
        { key: "recenter", label: "Recentrar la cámara" },
        { key: "top", label: "Vista cenital" },
        { key: "orthographic", label: "Proyección ortográfica" }
    ]
    // Allow only single, unambiguous chords; reserve Escape, Undo/Redo,
    // clipboard and system controls. Never accept free-form key sequences.
    readonly property var choices: [
        "F2", "F3", "F5", "F6", "F7", "F8", "F9", "F11", "F12",
        "Ctrl+0", "Ctrl+1", "Ctrl+2", "Ctrl+3", "Ctrl+4", "Ctrl+5",
        "Ctrl+6", "Ctrl+7", "Ctrl+8", "Ctrl+9", "Ctrl+E", "Ctrl+I",
        "Ctrl+L", "Ctrl+T", "Ctrl+Shift+O"
    ]
    property var keys: defaults
    property var draft: defaults
    readonly property bool valid: validKeys(draft)
    readonly property bool storageActive: storage !== null && storage.status === Loader.Ready
    property bool restoring: false

    function validKeys(map) {
        if (!map || typeof map !== "object") return false
        const used = []
        for (const action of actions) {
            const seq = map[action.key]
            if (choices.indexOf(seq) < 0 || used.indexOf(seq) >= 0) return false
            used.push(seq)
        }
        return true
    }
    function choose(action, sequence) {
        if (choices.indexOf(sequence) < 0 || !Object.prototype.hasOwnProperty.call(defaults, action))
            return false
        const next = Object.assign({}, draft)
        next[action] = sequence
        draft = next
        return true
    }
    function duplicate(key) {
        return actions.some(action => action.key !== key && draft[action.key] === draft[key])
    }
    function editDefaults() {
        draft = defaults
        draftQuality = "auto"
        leftPixels.value = 0
        rightPixels.value = 354
    }
    function commit() {
        if (!valid) return false
        leftExtra = leftPixels.value
        rightSize = rightPixels.value
        keys = draft
        graphicsQuality = qualityValues.includes(draftQuality) ? draftQuality : "auto"
        return true
    }

    function serialize() {
        const obj = { left: Math.round(leftExtra), right: Math.round(rightSize), keys: keys, quality: graphicsQuality }
        if (hasSavedTheme) obj.darkTheme = !!darkTheme
        return JSON.stringify(obj)
    }
    function restore(snapshot) {
        let decoded
        try { decoded = JSON.parse(snapshot) } catch (e) { decoded = null }
        restoring = true
        leftExtra = decoded && Number.isInteger(decoded.left) && decoded.left >= 0
                    && decoded.left <= 8192 ? decoded.left : 0
        rightSize = decoded && Number.isInteger(decoded.right) && decoded.right >= 334
                    && decoded.right <= 8192 ? decoded.right : 354
        keys = decoded && validKeys(decoded.keys) ? decoded.keys : defaults
        graphicsQuality = decoded && qualityValues.includes(decoded.quality) ? decoded.quality : "auto"
        hasSavedTheme = !!(decoded && typeof decoded.darkTheme === "boolean")
        if (hasSavedTheme) darkTheme = decoded.darkTheme
        restoring = false
    }
    function persist() {
        if (!restoring && persistent && storage && storage.item)
            (storage.item as Settings).setValue("snapshot", serialize())
    }
    // Settings coalesces writes during grip dragging. Store under the local
    // app config directory even when the host has no organization name.
    property Loader storage: Loader {
        active: prefs.persistent
        sourceComponent: Component {
            Settings { location: prefs.settingsLocation; category: "Mesa3D" }
        }
        onLoaded: prefs.restore((item as Settings).value("snapshot", ""))
    }
    onLeftExtraChanged: persist()
    onRightSizeChanged: persist()
    onKeysChanged: persist()
    onGraphicsQualityChanged: persist()
    onDarkThemeChanged: { if (!restoring) { hasSavedTheme = true; persist() } }
    onAboutToShow: {
        draft = keys
        draftQuality = graphicsQuality
        leftPixels.value = Math.round(leftExtra)
        rightPixels.value = Math.round(rightSize)
    }

    contentItem: ScrollView {
        id: scroll
        clip: true
        implicitHeight: fields.implicitHeight
        contentWidth: availableWidth
        ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
        ColumnLayout {
            id: fields
            width: scroll.availableWidth - 12
            spacing: 4
            RowLayout {
                Layout.fillWidth: true
                Label { text: "Calidad 3D"; Layout.fillWidth: true }
                ComboBox {
                    objectName: "graphicsQuality"
                    Accessible.name: "Calidad del renderizado 3D"
                    Layout.preferredWidth: 158
                    Layout.preferredHeight: 30
                    model: ["Automática", "Alta", "Ligera"]
                    currentIndex: prefs.qualityValues.indexOf(prefs.draftQuality)
                    onActivated: index => prefs.draftQuality = prefs.qualityValues[index]
                }
            }
            Label {
                Layout.fillWidth: true
                text: "Ligera reduce efectos: hasta 720p en la vista general y 900p al inspeccionar de cerca. Los menús y la simulación no cambian."
                wrapMode: Text.Wrap
            }
            Repeater {
                model: prefs.actions
                delegate: RowLayout {
                    id: slot
                    required property var modelData
                    Layout.fillWidth: true
                    Label {
                        Layout.fillWidth: true
                        text: slot.modelData.label
                        font.bold: prefs.duplicate(slot.modelData.key)
                        elide: Text.ElideRight
                    }
                    ComboBox {
                        objectName: "shortcut_" + slot.modelData.key
                        Accessible.name: slot.modelData.label
                        Layout.preferredWidth: 158
                        Layout.preferredHeight: 30
                        model: prefs.choices
                        currentIndex: prefs.choices.indexOf(prefs.draft[slot.modelData.key])
                        onActivated: index => prefs.choose(slot.modelData.key, prefs.choices[index])
                    }
                }
            }
            Label {
                Layout.fillWidth: true
                text: prefs.valid ? "Los anchos se ajustan al espacio disponible."
                                  : "Hay atajos repetidos. Cambie las filas en negrita."
                font.bold: !prefs.valid
                wrapMode: Text.Wrap
                topPadding: 5
                bottomPadding: 3
            }
            RowLayout {
                Layout.fillWidth: true
                Label { text: "Ampliación izquierda (px)"; Layout.fillWidth: true }
                SpinBox {
                    id: leftPixels
                    objectName: "leftExtraPixels"
                    Accessible.name: "Ampliación izquierda en píxeles"
                    Layout.preferredWidth: 158
                    Layout.preferredHeight: 30
                    from: 0; to: 8192; stepSize: 8; editable: true
                }
            }
            RowLayout {
                Layout.fillWidth: true
                Label { text: "Ancho de controles (px)"; Layout.fillWidth: true }
                SpinBox {
                    id: rightPixels
                    objectName: "rightSizePixels"
                    Accessible.name: "Ancho de controles en píxeles"
                    Layout.preferredWidth: 158
                    Layout.preferredHeight: 30
                    from: 334; to: 8192; stepSize: 8; editable: true
                }
            }
        }
    }
    footer: DialogButtonBox {
        Button {
            objectName: "resetPreferences"
            text: "Restablecer"
            DialogButtonBox.buttonRole: DialogButtonBox.ResetRole
            onClicked: prefs.editDefaults()
        }
        Button {
            text: "Cancelar"
            DialogButtonBox.buttonRole: DialogButtonBox.RejectRole
        }
        Button {
            objectName: "savePreferences"
            text: "Aplicar"
            enabled: prefs.valid
            DialogButtonBox.buttonRole: DialogButtonBox.AcceptRole
        }
    }
    onAccepted: commit()
}
