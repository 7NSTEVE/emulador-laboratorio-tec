pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic as Basic
import QtQuick.Layouts

// A color setting only. The owner explicitly arms and cancels placement.
Basic.ComboBox {
    id: selector
    objectName: "boardWirePalette"
    required property int selectedWireColor
    property bool darkTheme: true
    signal wireColorRequested(int value)

    readonly property var choices: [
        {value:-1, name:"Automático", hex:"transparent"},
        {value:0, name:"Rojo", hex:"#B81E1E"},
        {value:1, name:"Negro", hex:"#191A1D"},
        {value:2, name:"Amarillo", hex:"#D8AC16"},
        {value:3, name:"Verde", hex:"#1C8C38"},
        {value:4, name:"Azul", hex:"#1E58C8"}
    ]
    readonly property color paper: darkTheme ? "#182433" : "#fcfdfe"
    readonly property color rest: darkTheme ? "#202f41" : "#eff4f8"
    readonly property color ink: darkTheme ? "#eef5fb" : "#10263a"
    readonly property color quiet: darkTheme ? "#b5c6d8" : "#4a637b"
    readonly property color outline: darkTheme ? "#718ba4" : "#697e91"
    readonly property color accent: darkTheme ? "#80d4ff" : "#075f91"
    readonly property color highlight: darkTheme ? "#183f5d" : "#dceffc"
    readonly property var currentChoice: choices[currentIndex] || choices[0]
    // Measure all names with the actual app font, not just the selected text.
    // Reserve room for the swatch, indicator padding and a small margin;
    // changing color must not resize this control or obscure its name.
    readonly property real longestNameWidth: {
        const measuredFont = nameMetrics.font
        if (measuredFont.pixelSize < 1 && measuredFont.pointSize < 1) return 0
        return Math.max(...choices.map(choice => nameMetrics.advanceWidth(choice.name)))
    }
    implicitWidth: Math.ceil(Math.max(174, leftPadding + rightPadding + longestNameWidth + 42))
    implicitHeight: 36
    hoverEnabled: true
    focusPolicy: Qt.StrongFocus
    activeFocusOnTab: true
    font.pixelSize: 13
    model: choices
    textRole: "name"
    valueRole: "value"
    // indexOfValue() can run before the ComboBox has built its internal model.
    currentIndex: Math.max(0, choices.findIndex(choice => choice.value === selector.selectedWireColor))
    Accessible.name: "Color del próximo cable"
    Accessible.description: "Solo cambia el color; no activa otra herramienta ni mueve los extremos."
    palette.button: paper
    palette.buttonText: ink
    palette.base: paper
    palette.text: ink
    palette.window: paper
    palette.windowText: ink
    palette.dark: ink
    palette.highlight: highlight
    palette.highlightedText: ink

    FontMetrics {
        id: nameMetrics
        font: selector.font
    }

    background: Rectangle {
        radius: 6
        color: selector.down || selector.hovered ? selector.rest : selector.paper
        border.width: selector.activeFocus ? 2 : 1
        border.color: selector.activeFocus ? selector.accent : selector.outline
    }
    contentItem: RowLayout {
        spacing: 7
        Swatch {
            Layout.leftMargin: 9
            colorChoice: selector.currentChoice
        }
        Label {
            objectName: "boardWireColorName"
            Layout.fillWidth: true
            Layout.rightMargin: 5
            text: selector.currentChoice.name
            color: selector.ink
            elide: Text.ElideRight
            font: selector.font
            Accessible.ignored: true
        }
    }
    delegate: Basic.ItemDelegate {
        id: colorRow
        required property var modelData
        required property int index
        objectName: "boardWireColorOption_" + modelData.value
        implicitHeight: 34
        width: selector.width - 2
        text: modelData.name
        hoverEnabled: true
        highlighted: selector.highlightedIndex === index
        Accessible.role: Accessible.ListItem
        Accessible.name: text
        Accessible.selected: selector.currentIndex === index

        background: Rectangle {
            color: colorRow.highlighted || colorRow.hovered || colorRow.index === selector.currentIndex
                 ? selector.highlight : selector.paper
            border.color: selector.accent
            border.width: colorRow.activeFocus ? 2 : 0
        }
        contentItem: RowLayout {
            spacing: 7
            Swatch { colorChoice: colorRow.modelData }
            Label {
                Layout.fillWidth: true
                text: colorRow.text
                color: selector.ink
                elide: Text.ElideRight
                font: selector.font
                Accessible.ignored: true
            }
            Label {
                objectName: "wireColorTick"
                Layout.preferredWidth: 13
                text: colorRow.index === selector.currentIndex ? "✓" : ""
                color: selector.accent
                horizontalAlignment: Text.AlignHCenter
                Accessible.ignored: true
            }
        }
    }
    onActivated: index => {
        if (selector.visible && selector.enabled && index >= 0 && index < choices.length
                && choices[index].value !== selector.selectedWireColor)
            selector.wireColorRequested(choices[index].value)
    }

    component Swatch: Rectangle {
        id: chip
        required property var colorChoice
        Layout.preferredWidth: 16
        Layout.preferredHeight: 16
        radius: 8
        color: colorChoice.hex
        border.color: selector.outline
        border.width: 1
        Accessible.ignored: true
        Label {
            anchors.centerIn: parent
            visible: chip.colorChoice.value === -1
            text: "↻"
            font.pixelSize: 11
            color: selector.quiet
            Accessible.ignored: true
        }
    }
}
