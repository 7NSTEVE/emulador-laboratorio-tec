pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Dialog {
    id: interval
    objectName: "scopeIntervalDialog"
    required property var controller
    property Item opener: null
    property var intervalResult: ({})
    property string errorText: ""
    property string recordText: ""
    property real recordEndS: 0
    readonly property int channel: channelPick.currentIndex + 1
    title: "Medir un intervalo del osciloscopio"
    parent: Overlay.overlay
    anchors.centerIn: parent
    modal: true
    focus: true
    closePolicy: Popup.CloseOnEscape
    width: Math.min(456, Math.max(220, parent ? parent.width - 24 : 456))
    height: Math.min(520, Math.max(220, parent ? parent.height - 24 : 520))
    footer: DialogButtonBox {
        Button {
            objectName: "scopeIntervalClose"
            text: "Cerrar"
            DialogButtonBox.buttonRole: DialogButtonBox.RejectRole
            onClicked: interval.close()
        }
    }

    function present(trigger) {
        opener = trigger
        channelPick.currentIndex = 0
        setWindow()
        open()
    }
    function parseMs(value) {
        const t = value.trim()
        return /^[+-]?(?:\d+(?:[.,]\d*)?|[.,]\d+)(?:[eE][+-]?\d+)?$/.test(t)
                   ? Number(t.replace(",", ".")) / 1000 : NaN
    }
    function setWindow() {
        intervalResult = ({})
        errorText = ""
        startInput.text = "0"
        const record = controller.scopeInterval(channel, 0, 0)
        if (Number.isFinite(record.recordEndS) && record.recordEndS > 0) {
            recordEndS = record.recordEndS
            endInput.text = editableMs(recordEndS)
            range.setValues(0, recordEndS)
            recordText = "Captura disponible: 0 a " + displayMs(recordEndS) + " ms"
        } else {
            recordEndS = 0
            range.setValues(0, 0)
            endInput.text = ""
            recordText = record.error || "No hay captura utilizable."
        }
    }
    function clearResult() { intervalResult = ({}); errorText = "" }
    function displayMs(seconds) { return (seconds * 1000).toPrecision(6).replace(".", ",") }
    function editableMs(seconds) {
        // Round toward zero so a displayed full span does not exceed the record.
        return String(Math.floor(seconds * 1e12) / 1e9).replace(".", ",")
    }
    function syncRange() {
        const a = parseMs(startInput.text)
        const b = parseMs(endInput.text)
        if (recordEndS > 0 && Number.isFinite(a) && Number.isFinite(b)
                && a >= 0 && a <= b && b <= recordEndS)
            range.setValues(a, b)
    }
    function calculate() {
        clearResult()
        const a = parseMs(startInput.text)
        const b = parseMs(endInput.text)
        if (!Number.isFinite(a) || !Number.isFinite(b)) {
            errorText = "Ingrese los dos tiempos en ms. Puede usar coma o punto decimal."
            return
        }
        if (recordEndS > 0 && (a < 0 || b > recordEndS)) {
            errorText = "Use tiempos entre 0 y " + displayMs(recordEndS) + " ms, dentro de la captura."
            return
        }
        if (a >= b) {
            errorText = "El fin debe ser posterior al inicio."
            return
        }
        const measured = controller.scopeInterval(channel, a, b)
        if (!measured.ok) {
            errorText = measured.error || "El intervalo no pudo medirse."
            return
        }
        intervalResult = measured
    }
    function inVolts(value) { return Number(value).toLocaleString(Qt.locale("es_CR"), "f", 6) + " V" }
    onOpened: startInput.forceActiveFocus()
    onClosed: {
        if (opener && opener.visible && opener.enabled) opener.forceActiveFocus()
        opener = null
    }

    contentItem: ScrollView {
        id: scroll
        clip: true
        contentWidth: availableWidth
        ColumnLayout {
            width: scroll.availableWidth
            spacing: 8
            Label {
                Layout.fillWidth: true; wrapMode: Text.Wrap
                text: "Usa la captura virtual de tensión. El tiempo cero es el inicio del registro, no el disparo. RUN · Muestra o Alta resolución."
            }
            RowLayout {
                Layout.fillWidth: true
                Label { text: "Canal" }
                ComboBox {
                    id: channelPick; objectName: "scopeIntervalChannel"
                    model: ["CH1", "CH2"]
                    Accessible.name: "Canal del intervalo"
                    onActivated: interval.setWindow()
                }
                Item { Layout.fillWidth: true }
                Button {
                    objectName: "scopeIntervalFull"
                    text: "Usar todo el registro"
                    onClicked: interval.setWindow()
                }
            }
            Label { Layout.fillWidth: true; wrapMode: Text.Wrap; text: interval.recordText }
            GridLayout {
                Layout.fillWidth: true; columns: 2
                Label { text: "Inicio (ms)" }
                TextField {
                    id: startInput; objectName: "scopeIntervalStart"
                    Layout.fillWidth: true; Layout.minimumWidth: 48
                    Accessible.name: "Inicio en milisegundos"
                    selectByMouse: true; maximumLength: 24
                    onTextEdited: { interval.clearResult(); interval.syncRange() }
                    onAccepted: interval.calculate()
                }
                Label { text: "Fin (ms)" }
                TextField {
                    id: endInput; objectName: "scopeIntervalEnd"
                    Layout.fillWidth: true; Layout.minimumWidth: 48
                    Accessible.name: "Fin en milisegundos"
                    selectByMouse: true; maximumLength: 24
                    onTextEdited: { interval.clearResult(); interval.syncRange() }
                    onAccepted: interval.calculate()
                }
            }
            RangeSlider {
                id: range
                objectName: "scopeIntervalRange"
                Layout.fillWidth: true
                from: 0
                to: Math.max(1e-12, interval.recordEndS)
                enabled: interval.recordEndS > 0
                Accessible.name: "Selección visual del intervalo de captura"
                first.onMoved: {
                    startInput.text = interval.editableMs(first.value)
                    interval.clearResult()
                }
                second.onMoved: {
                    endInput.text = interval.editableMs(second.value)
                    interval.clearResult()
                }
            }
            Button {
                objectName: "scopeIntervalCalculate"
                text: "Calcular intervalo"
                onClicked: interval.calculate()
            }
            Label {
                objectName: "scopeIntervalError"
                Layout.fillWidth: true; wrapMode: Text.Wrap
                visible: interval.errorText.length > 0
                text: interval.errorText
                Accessible.name: text
            }
            Label {
                objectName: "scopeIntervalResult"
                Layout.fillWidth: true; wrapMode: Text.Wrap
                visible: !!interval.intervalResult.ok
                text: !visible ? "" : "CH" + interval.intervalResult.channel + " · " +
                      interval.displayMs(interval.intervalResult.startS) + " a " +
                      interval.displayMs(interval.intervalResult.endS) + " ms\n" +
                      "Promedio: " + interval.inVolts(interval.intervalResult.meanV) + "\n" +
                      "RMS total: " + interval.inVolts(interval.intervalResult.rmsV) + "\n" +
                      "RMS AC (sin el promedio): " + interval.inVolts(interval.intervalResult.acRmsV) + "\n" +
                      "Muestras del intervalo: " + interval.intervalResult.sampleCount
                Accessible.name: text
            }
        }
    }
}

