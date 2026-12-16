pragma ComponentBehavior: Bound
import QtCore
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Basic as Basic
import QtQuick.Layouts

// A picker, not a second circuit model. Browsing must never place a component,
// overwrite an open lead or mutate the bench. The two editors own placement.
Popup {
    id: picker
    objectName: "componentCatalogDialog"
    required property var bench
    required property var editor
    property bool darkTheme: true
    signal revealBoard()
    signal revealInventory()
    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(830, parent ? parent.width - 16 : 830)
    height: Math.min(586 + (tray.length ? 57 : 0), parent ? parent.height - 16 : 586)
    padding: compact ? 12 : 18
    modal: true
    focus: true
    closePolicy: Popup.CloseOnEscape
    background: Rectangle { radius: 12; color: picker.paper; border.color: picker.line }

    readonly property bool compact: width < 710 || height < 540
    readonly property color paper: darkTheme ? "#182433" : "#fcfdfe"
    readonly property color surface: darkTheme ? "#202f41" : "#eff4f8"
    readonly property color line: darkTheme ? "#41566b" : "#c5d3df"
    readonly property color controlLine: darkTheme ? "#718ba4" : "#697e91"
    readonly property color ink: darkTheme ? "#eef5fb" : "#10263a"
    readonly property color quiet: darkTheme ? "#b5c6d8" : "#4a637b"
    readonly property color accent: darkTheme ? "#80d4ff" : "#075f91"
    readonly property color solid: darkTheme ? "#16679b" : "#075f91"
    readonly property color highlight: darkTheme ? "#183f5d" : "#dceffc"
    readonly property color errorInk: darkTheme ? "#ffaaa1" : "#a82c29"

    // Only routes with real placement handlers. Empty tool = schematic only.
    // No multi-terminal components via CUSTOM: the bench accepts only two
    // endpoints there. C/B/E and D/G/S follow the logical pins, not a package.
    readonly property var groups: ["Todas", "Pasivos", "Diodos", "Sensores", "Conexión", "Fuentes", "Transistores"]
    readonly property var parts: [
        {kind:"R", name:"Resistencia", group:1, tool:"CUSTOM", unit:"Ω", initial:"1k", values:["220", "1k", "4,7k", "1M"], variant:"Fija · no polarizada",
            pins:["A","B"], info:"Sin polaridad. Puede intercambiar los extremos.", tags:"resistor ohm resistencia axial", aliases:"resistencia fija|resistor fijo|resistencia axial|resistencias|fixed resistor|ohmios"},
        {kind:"C", name:"Capacitor", group:1, tool:"CUSTOM", unit:"F", initial:"10n", values:["22p", "10n", "100n", "1µ"], variant:"No polarizado",
            pins:["A","B"], info:"Sin polaridad. Use la versión polarizada si necesita marcar el positivo.", tags:"condensador cerámico no polarizado faradio", aliases:"condensador|capacitor cerámico|cerámico|capacitor sin polaridad|condensador no polarizado|nonpolar capacitor"},
        {kind:"CP", name:"Capacitor polarizado", group:1, tool:"CUSTOM", unit:"F", initial:"100µ", values:["1µ", "10µ", "47µ", "100µ"], variant:"Electrolítico · positivo primero",
            pins:["+","−"], info:"El primer terminal es el positivo. Revise la polaridad antes de energizar.", tags:"condensador electrolítico faradio", aliases:"electrolítico|capacitor con polaridad|condensador polarizado|condensador electrolítico|polarized capacitor|electrolytic capacitor"},
        {kind:"L", name:"Inductor", group:1, tool:"CUSTOM", unit:"H", initial:"10m", values:["10µ", "1m", "10m", "100m"], variant:"Bobina · no polarizada",
            pins:["A","B"], info:"Bobina sin polaridad. El valor se expresa en henrios.", tags:"bobina inductancia henrio", aliases:"bobina|inductancia|choke|choque inductivo|inductores|inductor coil"},
        {kind:"POT", name:"Potenciómetro", group:1, tool:"", unit:"Ω", initial:"10k", values:["1k", "10k", "50k", "100k"], variant:"Variable · con cursor",
            pins:["A","B","W"], info:"El valor nominal se mide entre A y B; W es el cursor. Verifique el patillaje del encapsulado.", tags:"pot resistencia variable cursor trimmer ajustable", aliases:"trimpot|trim pot|trimmer|resistencia variable|resistor variable|potentiometer|pot meter|wiper|cursor"},
        {kind:"LED", name:"LED", group:2, tool:"LED", model:"Diodo emisor de luz",
            pins:["Ánodo (+)","Cátodo (−)"], info:"Elija primero el ánodo. Incluya una resistencia en serie para limitar la corriente.", tags:"luz diodo emisor", aliases:"diodo luminoso|diodo emisor de luz|luz indicadora|light emitting diode"},
        {kind:"D", name:"Diodo", group:2, tool:"D_1N4148", model:"1N4148",
            pins:["Ánodo","Cátodo"], info:"Diodo de pequeña señal. La banda indica el cátodo, el segundo terminal.", tags:"rectificador conmutación", aliases:"1N-4148|diodo de señal|diodo de conmutación|diodo rápido|diodo de pequeña señal|switching diode"},
        {kind:"ZENER", name:"Diodo Zener", group:2, tool:"ZENER_5V1", model:"1N4733A · 5,1 V",
            pins:["Ánodo","Cátodo"], info:"En regulación inversa el cátodo va al potencial mayor. Limite la corriente.", tags:"zener regulador 5v1", aliases:"diodo de ruptura|zener 5v1|zener 5,1 V|5,1 V|avalancha|zener diode"},
        {kind:"SCHOTTKY", name:"Diodo Schottky", group:2, tool:"", model:"Schottky",
            pins:["Ánodo","Cátodo"], info:"Suele tener menor caída directa que un diodo de silicio convencional. La barra señala el cátodo.", tags:"schottky barrera", aliases:"diodo de barrera|barrera Schottky|diodo de barrera Schottky|schottky barrier diode"},
        {kind:"NTC", name:"Termistor NTC", group:3, tool:"NTC", model:"10 kΩ",
            pins:["A","B"], info:"Al subir la temperatura, la resistencia disminuye.", tags:"temperatura térmico termistor", aliases:"termistor|sensor térmico|sensor de temperatura|termistor de coeficiente negativo|sonda ntc|NTC 10k|thermistor"},
        {kind:"LDR", name:"Fotorresistencia", group:3, tool:"LDR", model:"GL5528",
            pins:["A","B"], info:"Al recibir más luz, baja su resistencia. No tiene polaridad ni genera tensión como una celda solar.", tags:"luz sensor fotoresistencia", aliases:"fotocelda|fotoresistor|fotorresistor|resistencia dependiente de la luz|resistor dependiente de la luz|sensor de luz|photoresistor|GL 5528"},
        {kind:"wire", name:"Puente", group:4, tool:"wire", model:"Cable de conexión",
            pins:["Inicio","Fin"], info:"Elija dos contactos para unir sus redes en la protoboard.", tags:"jumper cable alambre conexión", aliases:"cable puente|cable de conexión|jumper wire|latiguillo|alambre de conexión|conductor"},
        {kind:"SW", name:"Interruptor", group:4, tool:"SW", model:"SPST",
            pins:["A","B"], info:"SPST: abre o cierra una sola trayectoria. No conmuta entre dos salidas.", tags:"switch contacto", aliases:"switch|apagador|interruptor unipolar|interruptor simple|interruptor spst|llave"},
        {kind:"FUSE", name:"Fusible", group:4, tool:"FUSE_1A", model:"F1A · 1 A", schematicValue:1,
            pins:["A","B"], info:"Se conecta en serie con la carga que quiere proteger.", tags:"protección 1a", aliases:"fuse|fusible 1A|fusible de 1 A|fusible rápido|protección de sobrecorriente|fusible de un amperio"},
        {kind:"XTAL", name:"Cristal", group:1, tool:"", model:"Cuarzo",
            pins:["A","B"], info:"Resonador de dos terminales. Por sí solo no genera una señal: el oscilador requiere un circuito activo.", tags:"cuarzo cristal oscilador", aliases:"cristal de cuarzo|resonador de cuarzo|resonador|quartz|quartz crystal|crystal resonator"},
        {kind:"CH1", name:"Fuente de banco", group:5, tool:"PSU_CH1_POS", model:"Canal CH1",
            pins:["+","−"], info:"En la protoboard, conecte un borne a la vez. En el esquema, coloque la fuente completa.", tags:"fuente voltaje tensión alimentación dc gpe", aliases:"GPE-2323|Canal 1|fuente de laboratorio|fuente de alimentación|fuente CC|fuente DC|bench supply|power supply"},
        {kind:"BATTERY", name:"Batería", group:5, tool:"", model:"Fuente continua",
            pins:["+","−"], info:"La línea larga representa el terminal positivo.", tags:"pila celda voltaje batería", aliases:"pila|celda|batería cc|batería dc|fuente independiente|fuente continua ideal|battery"},
        {kind:"BJT_NPN", name:"Transistor NPN", group:6, tool:"", model:"BJT · β = 150",
            pins:["C","B","E"], info:"La flecha sale del emisor. Revise el orden físico en la hoja de datos.", tags:"bipolar colector base emisor CBE BJT NPN", aliases:"NPN|BJT NPN|transistor bipolar npn|bipolar npn|N-P-N"},
        {kind:"BJT_PNP", name:"Transistor PNP", group:6, tool:"", model:"BJT · β = 150",
            pins:["C","B","E"], info:"La flecha apunta hacia la base. Revise el orden físico en la hoja de datos.", tags:"bipolar colector base emisor CBE BJT PNP", aliases:"PNP|BJT PNP|transistor bipolar pnp|bipolar pnp|P-N-P"},
        {kind:"NMOS", name:"MOSFET de canal N", group:6, tool:"", model:"NMOS · |Vth| = 2 V",
            pins:["D","G","S"], info:"El umbral no es la tensión de conducción plena. Revise el orden físico en la hoja de datos.", tags:"drenador drenaje compuerta puerta fuente DGS canal N MOSFET", aliases:"MOSFET N|canal N|MOSFET canal N|MOS canal N|MOS de canal N|transistor de efecto de campo canal N|N-channel MOSFET"},
        {kind:"PMOS", name:"MOSFET de canal P", group:6, tool:"", model:"PMOS · |Vth| = 1,2 V",
            pins:["D","G","S"], info:"El valor mostrado es la magnitud del umbral. Revise el orden físico en la hoja de datos.", tags:"drenador drenaje compuerta puerta fuente DGS canal P MOSFET", aliases:"MOSFET P|canal P|MOSFET canal P|MOS canal P|MOS de canal P|transistor de efecto de campo canal P|P-channel MOSFET"}
    ]

    property Item opener: null
    property int group: 0
    property int destination: 0
    property bool negativeTerminal: false
    property var drafts: ({})
    property string nominalPrefix: ""
    property string problem: ""
    readonly property var searchIndex: buildSearchIndex(parts)
    readonly property var matches: filterParts(search.text, group, searchIndex).filter(part =>
        destination === 0 || (destination === 1 ? canPlace(part) : canDraw(part) && !canPlace(part)))
    readonly property var chosen: matches[results.currentIndex] || null
    readonly property string kind: chosen ? chosen.kind : ""
    readonly property bool threePins: !!chosen && chosen.pins.length === 3
    readonly property bool configurable: !!chosen && !!chosen.unit
    readonly property var parsed: chosen && chosen.unit ? parseSI(nominal.text, chosen.unit, nominalPrefix) : null
    readonly property real valueSI: parsed ? parsed.value : 0
    readonly property bool valid: !!chosen && (!configurable || valueSI > 0)
    readonly property bool pending: !!bench && !!bench.pendingHoleA
    readonly property bool duplicateSource: kind === "CH1" && !!editor && !!editor.hasSource
    readonly property bool inScheme: canDraw(chosen)
    readonly property bool inBoard: canPlace(chosen)
    readonly property string nextLedHex: kind === "LED" && bench && /^#[0-9a-f]{6}$/i.test(bench.ledColor || "")
                                         ? bench.ledColor.toUpperCase() : ""
    readonly property bool manualOnly: inScheme && typeof editor.assemblable === "function" && !editor.assemblable(kind)
    readonly property string issue: {
        if (pending) return "Termine o cancele la conexión en " + bench.pendingHoleA + " antes de cambiar de pieza."
        if (problem) return problem
        if (duplicateSource) return "CH1 ya está en el esquema. Aún puede conectar un borne en la protoboard."
        if (chosen && !inBoard && !inScheme) return "Esta pieza no está disponible en los editores activos."
        return ""
    }

    function canDraw(part) {
        return !!part && !!editor && typeof editor.hasSymbol === "function"
            && typeof editor.pickSymbol === "function" && editor.hasSymbol(part.kind)
    }
    function canPlace(part) {
        return !!part && !!part.tool && !!bench
    }
    function placementName(part, abbreviated) {
        const s = canDraw(part), b = canPlace(part)
        if (s && b) return abbreviated ? "2D + 3D" : "Esquema y protoboard"
        if (s) return abbreviated ? "2D" : "Solo esquema"
        if (b) return abbreviated ? "3D" : "Solo protoboard"
        return abbreviated ? "—" : "Sin editor disponible"
    }
    function variantName(part) {
        return part ? part.model || part.variant || "" : ""
    }
    function fold(s) {
        // Only the search index is accent- and case-insensitive. The editor's
        // distinct milli/mega prefixes are parsed without folding.
        return s.normalize("NFKD").toLowerCase().replace(/[\u0300-\u036f]/g,"")
            .replace(/[µμ]/g,"u").replace(/(\d),(?=\d)/g,"$1.")
            .replace(/[^a-z0-9ωβ.]+/g," ").trim().replace(/\s+/g," ")
    }
    function buildSearchIndex(parts) {
        return parts.map((p, order) => {
            const names = [p.kind,p.name].map(fold)
            const aliases = p.aliases.split("|").map(fold)
            const labels = [p.model || "",p.variant || ""].map(fold).filter(Boolean)
            const keys = names.concat(aliases,labels)
            const tokens = keys.concat(fold(p.tags), fold(p.unit || "")).join(" ").trim().split(/\s+/)
            return {part:p, order:order, names:names, keys:keys, tokens:tokens,
                    compactKeys:keys.map(k => k.replace(/\s+/g,""))}
        })
    }
    function filterParts(query, category, index) {
        const key = fold(query.trim())
        if (!key && query.trim()) return []
        const words = key ? key.split(" ") : []
        const compactKey = key.replace(/\s+/g,"")
        const ranked = []
        for (const row of index) {
            if (category !== 0 && category !== row.part.group) continue
            let score = 0
            if (key && !row.names.includes(key)) {
                if (row.keys.includes(key) || (compactKey.length > 1 && row.compactKeys.includes(compactKey))) {
                    score = 1
                } else {
                    score = 10
                    for (const w of words) {
                        if (row.tokens.includes(w)) continue
                        // Single-letter channel names and symbols should not
                        // match a random letter buried inside a model name.
                        if (w.length > 1 && row.tokens.some(t => t.startsWith(w))) score += 2
                        else if (w.length > 2 && row.tokens.some(t => t.includes(w))) score += 4
                        else { score = -1; break }
                    }
                }
            }
            if (score >= 0) ranked.push({row:row,score:score})
        }
        ranked.sort((a,b) => a.score - b.score || a.row.order - b.row.order)
        return ranked.map(r => r.row.part)
    }
    // Prefix case matters (1 mΩ != 1 MΩ). No parseFloat truncation, no
    // guessed units or clamping. The two placement paths receive SI numbers.
    function parseSI(raw, unit, assumedPrefix = "") {
        const m = /^((?:\d+(?:[.,]\d*)?|[.,]\d+)(?:[eE][+-]?\d+)?)\s*([pnuµμmkKMGT]?)\s*(Ω|Ω|[oO][hH][mM][sS]?|F|H)?$/.exec(raw.trim())
        if (!m) return null
        if (m[3] && m[3] !== unit && !(unit === "Ω" && (m[3] === "Ω" || /^ohms?$/i.test(m[3])))) return null
        const factor = {"":1, p:1e-12, n:1e-9, u:1e-6, "µ":1e-6, "μ":1e-6, m:1e-3, k:1e3, K:1e3, M:1e6, G:1e9, T:1e12}
        // An explicit base unit (e.g. 3300 Ω) overrides the selector, too.
        const inlineUnit = !!(m[2] || m[3])
        const inputPrefix = inlineUnit ? m[2] : assumedPrefix
        const value = Number(m[1].replace(",", ".")) * factor[inputPrefix]
        const prefix = inputPrefix.replace(/[uμ]/,"µ").replace("K","k")
        return isFinite(value) && value > 0
            ? {number:m[1], prefix:prefix, value:value, inlineUnit:inlineUnit} : null
    }
    function readSI(raw, unit) {
        const parsedValue = parseSI(raw, unit)
        return parsedValue ? parsedValue.value : 0
    }

    // The tray contains reusable choices, not mounted components or a second
    // netlist. Derive names, units, routes and tools from the *current*
    // catalogue; never accept those fields from a saved setting.
    property url trayLocation: ""
    property var tray: []
    readonly property int trayLimit: 24
    readonly property int traySlots: width >= 760 ? 3 : width >= 540 ? 2 : 1
    readonly property int trayPages: Math.ceil(tray.length / traySlots)
    property int trayPage: 0
    onTrayPagesChanged: trayPage = Math.max(0, Math.min(trayPage, trayPages - 1))
    readonly property var trayCards: tray.map(row => describeChoice(row))
    readonly property var currentChoice: !valid ? null
        : configurable ? {kind: kind, number: parsed.number, prefix: parsed.prefix}
        : kind === "CH1" ? {kind: kind, negative: negativeTerminal} : {kind: kind}
    readonly property int currentCard: currentChoice
        ? trayCards.findIndex(card => sameChoice(card, describeChoice(currentChoice))) : -1
    function describeChoice(row) {
        if (!row || typeof row !== "object" || Array.isArray(row)) return null
        const part = parts.find(p => p.kind === row.kind)
        if (!part) return null
        const fields = Object.keys(row).length
        if (part.unit) {
            if (fields !== 3 || typeof row.number !== "string" || row.number.length > 96 ||
                    !["","p","n","µ","m","k","M","G","T"].includes(row.prefix)) return null
            const parsedNumber = parseSI(row.number, part.unit, row.prefix)
            if (!parsedNumber || parsedNumber.inlineUnit || parsedNumber.number !== row.number) return null
            return {part: part, value: parsedNumber.value,
                    detail: row.number.replace(".", ",") + " " + row.prefix + part.unit}
        }
        if (part.kind === "CH1") {
            if (fields !== 2 || typeof row.negative !== "boolean") return null
            return {part: part, value: row.negative, detail: row.negative ? "CH1 − Negativo" : "CH1 + Positivo"}
        }
        if (fields !== 1) return null
        return {part: part, value: null, detail: part.kind === "LED" || part.kind === "wire"
                ? "Color de la mesa" : variantName(part)}
    }
    function sameChoice(a, b) {
        return !!a && !!b && a.part.kind === b.part.kind && a.value === b.value
    }
    // Never partially replace a valid tray with a damaged or newer schema.
    function restoreTray(snapshot) {
        if (typeof snapshot !== "string" || snapshot.length > 8192) return false
        let rows
        try { rows = JSON.parse(snapshot) } catch (e) { return false }
        if (!Array.isArray(rows) || rows.length > trayLimit) return false
        const cards = []
        for (const row of rows) {
            const card = describeChoice(row)
            if (!card || cards.some(c => sameChoice(c, card))) return false
            cards.push(card)
        }
        tray = rows
        trayPage = 0
        return true
    }
    property Loader trayStore: Loader {
        active: picker.trayLocation.toString().length > 0
        sourceComponent: Component {
            Settings { location: picker.trayLocation; category: "Catalogo" }
        }
        onLoaded: picker.restoreTray((item as Settings).value("bandeja-v1", "[]"))
    }
    function saveTray(rows) {
        tray = rows
        if (trayStore.item) (trayStore.item as Settings).setValue("bandeja-v1", JSON.stringify(rows))
    }
    function addToTray() {
        if (!opened || pending || !currentChoice || currentCard >= 0 || tray.length >= trayLimit ||
                !describeChoice(currentChoice)) return
        saveTray(tray.concat([currentChoice]))
        trayPage = trayPages - 1
    }
    function removeFromTray(index) {
        if (!opened || !Number.isInteger(index) || index < 0 || index >= tray.length) return
        saveTray(tray.filter((_, i) => i !== index))
        if (!tray.length) search.forceActiveFocus()
    }
    function recallChoice(index) {
        if (!opened || pending || !Number.isInteger(index)) return
        const row = tray[index], card = describeChoice(row)
        if (!card) return
        group = 0
        destination = 0
        search.text = card.part.name
        results.currentIndex = matches.findIndex(p => p.kind === row.kind)
        if (kind !== row.kind) return
        if (card.part.unit) writeNominal(row.number, row.prefix)
        if (row.kind === "CH1") negativeTerminal = row.negative
        if (configurable) inspect()
        else results.forceActiveFocus()
    }
    function rememberNominal() {
        if (chosen && chosen.unit)
            drafts[chosen.kind] = {text:nominal.text, prefix:nominalPrefix}
    }
    function loadNominal() {
        if (!nominal) return
        if (!chosen || !chosen.unit) {
            nominalPrefix = ""
            nominal.text = ""
            return
        }
        const saved = drafts[chosen.kind] ?? {text:chosen.initial, prefix:""}
        const n = parseSI(saved.text, chosen.unit, saved.prefix)
        nominalPrefix = n ? n.prefix : saved.prefix
        nominal.text = n ? n.number : saved.text
    }
    function writeNominal(number, prefix) {
        // Set the fallback before removing an explicit suffix. The equivalent
        // SI value is unchanged during normalization, without rounding.
        nominalPrefix = prefix
        nominal.text = number
        rememberNominal()
    }
    function normalizeNominal() {
        const n = parsed
        if (n && n.inlineUnit) writeNominal(n.number, n.prefix)
    }
    function usePreset(raw) {
        const n = chosen && chosen.unit ? parseSI(raw, chosen.unit) : null
        if (!n) return
        writeNominal(n.number, n.prefix)
        nominal.forceActiveFocus()
        nominal.selectAll()
    }
    function resetSearch() {
        group = 0
        destination = 0
        search.clear()
        results.currentIndex = matches.length ? 0 : -1
        results.positionViewAtBeginning()
        search.forceActiveFocus()
    }
    function present(trigger, initialDestination) {
        opener = trigger || null
        drafts = ({})
        negativeTerminal = false
        problem = ""
        resetSearch()
        if (initialDestination === 1 || initialDestination === 2) destination = initialDestination
        loadNominal()
        open()
    }
    function step(delta) {
        if (!matches.length) return
        results.currentIndex = Math.min(matches.length - 1, Math.max(0, results.currentIndex + delta))
        results.positionViewAtIndex(results.currentIndex, ListView.Contain)
    }
    function usable(control) {
        return opened && !!control && control.visible && control.enabled
    }
    function revealInspectorControl(control) {
        if (!usable(control) || !inspector || !inspector.visible) return false
        let parentItem = control.parent
        while (parentItem && parentItem !== inspector.contentItem) parentItem = parentItem.parent
        if (!parentItem) return false
        // QML still considers a clipped child "visible". Scroll a focused
        // preset/field fully onto the screen before it can act on a key.
        const loc = control.mapToItem(inspector.contentItem, 0, 0)
        const end = loc.y + control.height
        const wanted = loc.y < inspector.contentY ? loc.y - 4
                     : end > inspector.contentY + inspector.height ? end - inspector.height + 4
                     : inspector.contentY
        const low = inspector.originY
        const high = low + Math.max(0,inspector.contentHeight - inspector.height)
        const clipped = loc.y < inspector.contentY - 0.5 || end > inspector.contentY + inspector.height + 0.5
        inspector.contentY = Math.min(high, Math.max(low, wanted))
        return clipped
    }
    function confirmKey(event, control, activate) {
        if (control.inputMethodComposing) { event.accepted = false; return }
        event.accepted = true
        // A held Return can repeat into the newly focused action after
        // leaving the search field. Only a fresh press can place anything.
        if (event.isAutoRepeat || !usable(control) || !(control.focus || control.activeFocus)) return
        if (revealInspectorControl(control)) return
        activate()
    }
    function inspect() {
        if (!opened || !chosen) return
        if (configurable && usable(nominal)) {
            nominal.forceActiveFocus()
            nominal.selectAll()
        } else if (usable(boardAction)) boardAction.forceActiveFocus()
        else if (usable(schemeAction)) schemeAction.forceActiveFocus()
    }
    function finishNominalInput() {
        normalizeNominal()
        if (usable(boardAction)) boardAction.forceActiveFocus()
        else if (usable(schemeAction)) schemeAction.forceActiveFocus()
    }
    function startOnBoard() {
        if (!usable(boardAction) || !valid || !inBoard || pending) return
        if (configurable) {
            bench.customCompValue = valueSI
            if (bench.customCompValue !== valueSI) {
                problem = "La mesa no aceptó ese valor. Revise la unidad y la magnitud."
                return
            }
            bench.customCompKind = kind
        }
        bench.activeTool = (kind === "CH1" && negativeTerminal) ? "PSU_CH1_NEG" : chosen.tool
        opener = null
        close()
        revealBoard()
    }
    function startOnScheme() {
        if (!usable(schemeAction) || !valid || !inScheme || pending || duplicateSource) return
        const accepted = editor.pickSymbol(kind, configurable ? valueSI : chosen.schematicValue)
        if (!accepted) {
            problem = "El esquema no aceptó la selección. Revise la pieza y el valor."
            return
        }
        opener = null
        close()
    }
    onMatchesChanged: {
        if (results) {
            results.currentIndex = matches.length ? 0 : -1
            results.positionViewAtBeginning()
        }
    }
    onKindChanged: {
        problem = ""
        loadNominal()
    }
    onOpened: search.forceActiveFocus()
    onClosed: {
        if (opener && opener.visible && opener.enabled) opener.forceActiveFocus()
        opener = null
    }

    component Action: Basic.Button {
        id: action
        property bool primary: false
        implicitWidth: Math.max(32, label.implicitWidth + (picker.compact ? 16 : 24))
        implicitHeight: 36
        hoverEnabled: true
        focusPolicy: Qt.StrongFocus
        Accessible.name: text
        contentItem: Label {
            id: label
            text: action.text
            font.pixelSize: 13
            font.weight: Font.DemiBold
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            color: !action.enabled ? picker.quiet : action.primary ? "white" : action.checked ? picker.accent : picker.ink
        }
        background: Rectangle {
            radius: 6
            color: !action.enabled ? picker.surface : action.primary ? picker.solid
                 : action.down || action.checked || action.hovered ? picker.highlight : picker.paper
            border.width: action.activeFocus ? 2 : 1
            border.color: action.activeFocus ? (action.primary ? "#64c6ff" : picker.accent)
                        : action.checked ? picker.accent : action.primary && action.enabled ? picker.solid
                        : action.enabled ? picker.controlLine : picker.line
            opacity: action.down ? 0.82 : 1
        }
        onFocusChanged: { if (focus) picker.revealInspectorControl(action) }
        Keys.onReturnPressed: event => picker.confirmKey(event, action, () => action.click())
        Keys.onEnterPressed: event => picker.confirmKey(event, action, () => action.click())
        Keys.onSpacePressed: event => picker.confirmKey(event, action, () => action.click())
    }

    component Input: Basic.TextField {
        id: input
        implicitHeight: 36
        leftPadding: 10
        rightPadding: 10
        color: picker.ink
        placeholderTextColor: picker.quiet
        selectedTextColor: "white"
        selectionColor: picker.solid
        selectByMouse: true
        font.pixelSize: 14
        maximumLength: 96
        background: Rectangle {
            radius: 6
            color: picker.paper
            border.width: input.activeFocus ? 2 : 1
            border.color: input.activeFocus ? picker.accent : picker.controlLine
        }
    }

    // In the two-lead symbols the first physical contact is on the left.
    // Transistors have three distinct logical terminals, never a 2-pin body.
    component Glyph: Canvas {
        id: drawing
        required property string symbol
        property color stroke: picker.accent
        onStrokeChanged: requestPaint()
        onSymbolChanged: requestPaint()
        onWidthChanged: requestPaint()
        onHeightChanged: requestPaint()
        onPaint: {
            const c = getContext("2d")
            c.clearRect(0, 0, width, height)
            c.save()
            c.scale(width / 120, height / 52)
            c.lineWidth = width < 95 ? 3.2 : 2.2
            c.strokeStyle = stroke
            c.fillStyle = stroke
            c.lineJoin = "round"
            c.lineCap = "round"
            function path(...xy) {
                c.beginPath()
                c.moveTo(xy[0], xy[1])
                for (let i = 2; i < xy.length; i += 2) c.lineTo(xy[i], xy[i+1])
                c.stroke()
            }
            function contacts(a,b) { path(6,26,a,26); path(b,26,114,26) }
            function node(x,y) { c.beginPath(); c.arc(x,y,2.7,0,2*Math.PI); c.fill() }
            switch (symbol) {
            case "R": case "NTC": case "LDR":
                contacts(35,85)
                c.strokeRect(35,17,50,18)
                if (symbol === "NTC") path(35,44,43,44,77,8)
                if (symbol === "LDR") {
                    path(40,3,50,12,45,12); path(50,12,50,7)
                    path(58,3,68,12,63,12); path(68,12,68,7)
                }
                break
            case "POT":
                contacts(35,85); c.strokeRect(35,17,50,18)
                path(60,48,60,35); path(54,41,60,35,66,41)
                node(60,48); break
            case "CP": case "C": case "BATTERY":
                contacts(54,66)
                path(54,8,54,44)
                if (symbol === "CP") {
                    c.beginPath(); c.moveTo(71,8); c.quadraticCurveTo(61,26,71,44); c.stroke()
                } else if (symbol === "BATTERY") path(66,17,66,35)
                else path(66,8,66,44)
                if (symbol !== "C") { path(35,13,45,13); path(40,8,40,18) }
                break
            case "L":
                contacts(28,92)
                c.beginPath()
                for (let x = 36; x <= 84; x += 16) c.arc(x,26,8,Math.PI,2*Math.PI)
                c.stroke()
                break
            case "D": case "LED": case "ZENER": case "SCHOTTKY":
                contacts(45,73); path(45,12,45,40,73,26,45,12); path(73,12,73,40)
                if (symbol === "ZENER") { path(66,8,73,12); path(73,40,80,44) }
                if (symbol === "SCHOTTKY") { path(66,18,66,12,73,12); path(73,40,80,40,80,34) }
                if (symbol === "LED") {
                    path(79,15,90,4,85,4); path(90,4,90,9)
                    path(90,18,101,7,96,7); path(101,7,101,12)
                }
                break
            case "SW":
                contacts(40,80); node(40,26); node(80,26); path(40,26,77,9); break
            case "FUSE":
                path(6,26,114,26); c.strokeRect(35,17,50,18); break
            case "XTAL":
                contacts(44,76); path(44,10,44,42); path(76,10,76,42); c.strokeRect(51,12,18,28); break
            case "CH1":
                contacts(39,81); c.beginPath(); c.arc(60,26,21,0,2*Math.PI); c.stroke()
                path(46,26,56,26); path(51,21,51,31); path(65,26,74,26); break
            case "wire":
                path(6,26,114,26); break
            case "BJT_NPN": case "BJT_PNP":
                path(20,26,46,26); path(46,11,46,41)
                path(46,19,89,10,89,4); path(46,33,89,42,89,48)
                if (symbol === "BJT_NPN") path(68,31,81,40,65,43)
                else path(71,32,55,35,68,44)
                break
            case "NMOS": case "PMOS":
                path(20,26,41,26); path(41,12,41,40)
                path(51,10,51,16); path(51,23,51,29); path(51,36,51,42)
                path(51,13,89,13,89,4); path(51,39,89,39,89,48)
                path(51,26,89,26,89,39)
                if (symbol === "NMOS") path(69,20,57,26,69,32)
                else path(69,20,81,26,69,32)
                break
            }
            if (["BJT_NPN","BJT_PNP","NMOS","PMOS"].includes(symbol)) {
                node(89,4); node(20,26); node(89,48)
            } else { node(6,26); node(114,26) }
            c.restore()
        }
    }

    contentItem: ColumnLayout {
        objectName: "componentCatalog"
        spacing: picker.compact ? 7 : 11
        RowLayout {
            Layout.fillWidth: true
            Label {
                text: "Elegir pieza"
                font.pixelSize: picker.compact ? 18 : 21
                font.weight: Font.DemiBold
                color: picker.ink
                Layout.fillWidth: true
            }
            Label {
                text: "↑ ↓  Recorrer    ·    Intro  Configurar    ·    Esc  Cerrar"
                font.pixelSize: 12
                color: picker.quiet
            }
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: 6
            Input {
                id: search
                objectName: "componentSearch"
                Layout.fillWidth: true
                placeholderText: picker.compact ? "Nombre, símbolo o modelo…" : "Nombre, símbolo o modelo: trimpot, 1N4148, bobina…"
                Accessible.name: "Buscar una pieza"
                Accessible.description: "Puede escribir sinónimos y nombres sin tildes. Recorra los resultados con las flechas arriba y abajo."
                Keys.onUpPressed: picker.step(-1)
                Keys.onDownPressed: picker.step(1)
                Keys.onReturnPressed: event => picker.confirmKey(event, search, picker.inspect)
                Keys.onEnterPressed: event => picker.confirmKey(event, search, picker.inspect)
                onAccepted: picker.inspect()
            }
            Action {
                objectName: "componentClear"
                text: "Limpiar"
                Accessible.name: "Limpiar búsqueda y filtros"
                enabled: search.text.length > 0 || picker.group !== 0 || picker.destination !== 0
                onClicked: picker.resetSearch()
            }
            Action {
                objectName: "componentTrayAdd"
                Layout.preferredWidth: 148
                text: picker.currentCard >= 0 ? "Ya en bandeja" : picker.tray.length >= picker.trayLimit
                      ? "Bandeja llena" : "Añadir a bandeja"
                enabled: picker.valid && !picker.pending && picker.currentCard < 0 && picker.tray.length < picker.trayLimit
                Accessible.description: "Guarda esta elección para reutilizarla sin colocarla. Hasta 24 opciones."
                ToolTip.visible: hovered
                ToolTip.text: Accessible.description
                ToolTip.delay: 500
                onClicked: picker.addToTray()
            }
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: picker.compact ? 4 : 6
            Repeater {
                model: picker.groups
                delegate: Action {
                    required property int index
                    required property string modelData
                    objectName: "componentGroup_" + index
                    text: modelData
                    implicitHeight: 30
                    checked: picker.group === index
                    Accessible.role: Accessible.RadioButton
                    Accessible.checked: checked
                    onClicked: picker.group = index
                }
            }
            Item { Layout.fillWidth: true }
        }
        RowLayout {
            Layout.fillWidth: true
            Label { text: "Destino"; font.pixelSize: 13; color: picker.ink }
            Basic.ComboBox {
                id: destinationFilter
                objectName: "componentDestination"
                Layout.preferredWidth: 166
                implicitHeight: 34
                model: ["Todos", "Para protoboard", "Solo esquema"]
                currentIndex: picker.destination
                activeFocusOnTab: true
                Accessible.name: "Filtrar por destino"
                Accessible.description: "Para protoboard incluye las piezas que también se dibujan. Solo esquema excluye el montaje."
                palette.button: picker.paper
                palette.buttonText: picker.ink
                palette.base: picker.paper
                palette.text: picker.ink
                palette.window: picker.paper
                palette.windowText: picker.ink
                palette.dark: picker.ink
                palette.highlight: picker.solid
                palette.highlightedText: "white"
                background: Rectangle {
                    radius: 6
                    color: picker.paper
                    border.width: destinationFilter.activeFocus ? 2 : 1
                    border.color: destinationFilter.activeFocus ? picker.accent : picker.controlLine
                }
                onActivated: index => picker.destination = index
            }
            Label {
                Layout.fillWidth: true
                text: "2D = esquema · 3D = protoboard"
                font.pixelSize: 12
                color: picker.quiet
                elide: Text.ElideRight
            }
            Label {
                objectName: "componentResultCount"
                text: picker.matches.length + (picker.matches.length === 1 ? " pieza" : " piezas")
                font.pixelSize: 12
                color: picker.quiet
            }
        }
        RowLayout {
            objectName: "componentTray"
            visible: picker.tray.length > 0
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            Layout.maximumWidth: picker.availableWidth
            Layout.preferredHeight: 46
            spacing: 5
            ColumnLayout {
                spacing: 1
                Label { text: "Bandeja"; font.pixelSize: 13; font.weight: Font.DemiBold; color: picker.ink }
                Label {
                    readonly property int first: picker.trayPage * picker.traySlots
                    text: (first + 1) + "–" + Math.min(first + picker.traySlots, picker.tray.length) + " de " + picker.tray.length
                    font.pixelSize: 12
                    color: picker.quiet
                }
            }
            Action {
                objectName: "componentTrayPrev"
                visible: picker.trayPages > 1
                enabled: picker.trayPage > 0
                implicitWidth: 30
                text: "‹"
                Accessible.name: "Ver las piezas anteriores de la bandeja"
                onClicked: --picker.trayPage
            }
            Repeater {
                model: picker.traySlots
                delegate: RowLayout {
                    id: traySlot
                    required property int index
                    readonly property int choiceIndex: picker.trayPage * picker.traySlots + index
                    readonly property var card: picker.trayCards[choiceIndex] || null
                    readonly property string summary: card ? card.part.name + ", " + card.detail : ""
                    visible: !!card
                    Layout.fillWidth: true
                    Layout.minimumWidth: 114
                    Layout.preferredWidth: 210
                    Layout.maximumWidth: 236
                    spacing: 2
                    Basic.Button {
                        id: tile
                        objectName: "componentTrayUse_" + traySlot.choiceIndex
                        readonly property bool selected: picker.currentCard === traySlot.choiceIndex
                        Layout.fillWidth: true
                        Layout.minimumWidth: 84
                        implicitHeight: 46
                        hoverEnabled: true
                        enabled: !picker.pending
                        focusPolicy: Qt.StrongFocus
                        Accessible.name: "Recuperar " + traySlot.summary
                        Accessible.description: "Muestra la pieza y su configuración. Después elija dónde colocarla."
                        ToolTip.visible: hovered
                        ToolTip.text: traySlot.summary
                        ToolTip.delay: 500
                        onClicked: picker.recallChoice(traySlot.choiceIndex)
                        Keys.onReturnPressed: event => picker.confirmKey(event, tile, () => tile.click())
                        Keys.onEnterPressed: event => picker.confirmKey(event, tile, () => tile.click())
                        Keys.onSpacePressed: event => picker.confirmKey(event, tile, () => tile.click())
                        background: Rectangle {
                            radius: 6
                            color: tile.selected || tile.hovered ? picker.highlight : picker.surface
                            border.width: tile.activeFocus ? 2 : 1
                            border.color: tile.activeFocus || tile.selected ? picker.accent : picker.controlLine
                        }
                        contentItem: RowLayout {
                            spacing: 6
                            Glyph {
                                Layout.preferredWidth: 42
                                Layout.preferredHeight: 20
                                visible: tile.width >= 145
                                symbol: traySlot.card ? traySlot.card.part.kind : ""
                                stroke: tile.selected ? picker.accent : picker.ink
                                Accessible.ignored: true
                            }
                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 1
                                Label {
                                    Layout.fillWidth: true
                                    text: traySlot.card ? traySlot.card.part.name : ""
                                    color: picker.ink
                                    font.pixelSize: 13
                                    font.weight: Font.DemiBold
                                    elide: Text.ElideRight
                                }
                                Label {
                                    Layout.fillWidth: true
                                    text: traySlot.card ? traySlot.card.detail : ""
                                    color: picker.quiet
                                    font.pixelSize: 12
                                    elide: Text.ElideMiddle
                                }
                            }
                        }
                    }
                    Action {
                        objectName: "componentTrayRemove_" + traySlot.choiceIndex
                        implicitWidth: 28
                        text: "×"
                        Accessible.name: "Quitar de la bandeja: " + traySlot.summary
                        ToolTip.visible: hovered
                        ToolTip.text: Accessible.name
                        ToolTip.delay: 500
                        onClicked: picker.removeFromTray(traySlot.choiceIndex)
                    }
                }
            }
            Item { Layout.fillWidth: true; visible: picker.tray.length < (picker.trayPage + 1) * picker.traySlots }
            Action {
                objectName: "componentTrayNext"
                visible: picker.trayPages > 1
                enabled: picker.trayPage + 1 < picker.trayPages
                implicitWidth: 30
                text: "›"
                Accessible.name: "Ver las piezas siguientes de la bandeja"
                onClicked: ++picker.trayPage
            }
        }
        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: picker.compact ? 8 : 12
            Rectangle {
                Layout.fillHeight: true
                Layout.preferredWidth: Math.round(picker.availableWidth * 0.44)
                radius: 8
                color: picker.paper
                border.color: picker.line
                ListView {
                    id: results
                    objectName: "componentResults"
                    anchors.fill: parent
                    anchors.margins: 4
                    boundsBehavior: Flickable.StopAtBounds
                    clip: true
                    spacing: 2
                    model: picker.matches
                    keyNavigationEnabled: true
                    activeFocusOnTab: count > 0
                    Accessible.name: "Piezas disponibles"
                    Accessible.role: Accessible.List
                    Accessible.description: picker.chosen ? picker.chosen.name : "Sin coincidencias"
                    ScrollBar.vertical: Basic.ScrollBar { policy: ScrollBar.AsNeeded }
                    Keys.onReturnPressed: event => picker.confirmKey(event, results, picker.inspect)
                    Keys.onEnterPressed: event => picker.confirmKey(event, results, picker.inspect)
                    Keys.onSpacePressed: event => picker.confirmKey(event, results, picker.inspect)
                    Keys.onPressed: event => {
                        if (event.key === Qt.Key_Home || event.key === Qt.Key_End) {
                            picker.step(event.key === Qt.Key_Home ? -results.count : results.count)
                            event.accepted = true
                        }
                    }
                    delegate: Basic.ItemDelegate {
                        id: row
                        required property var modelData
                        required property int index
                        readonly property bool selected: ListView.isCurrentItem
                        objectName: "componentRow_" + modelData.kind
                        width: results.width - 12
                        height: picker.compact ? 42 : 49
                        leftPadding: 9
                        rightPadding: 6
                        hoverEnabled: true
                        focusPolicy: Qt.NoFocus
                        Accessible.role: Accessible.ListItem
                        Accessible.name: modelData.name + (picker.variantName(modelData) ? ", " + picker.variantName(modelData) : "")
                        Accessible.description: picker.placementName(modelData, false)
                        Accessible.selected: selected
                        onClicked: {
                            results.currentIndex = index
                            results.forceActiveFocus()
                        }
                        background: Rectangle {
                            radius: 6
                            color: row.selected ? picker.highlight : row.hovered ? picker.surface : picker.paper
                            border.width: row.selected && results.activeFocus ? 2 : 0
                            border.color: picker.accent
                        }
                        contentItem: RowLayout {
                            spacing: 8
                            Glyph {
                                Layout.preferredWidth: picker.compact ? 48 : 60
                                Layout.preferredHeight: picker.compact ? 22 : 26
                                symbol: row.modelData.kind
                                stroke: row.selected ? picker.accent : picker.ink
                                Accessible.ignored: true
                            }
                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: 1
                                Label {
                                    Layout.fillWidth: true
                                    text: row.modelData.name
                                    elide: Text.ElideRight
                                    font.pixelSize: 13
                                    font.weight: row.selected ? Font.Bold : Font.Medium
                                    color: picker.ink
                                }
                                Label {
                                    Layout.fillWidth: true
                                    text: picker.variantName(row.modelData)
                                    elide: Text.ElideRight
                                    font.pixelSize: 12
                                    color: picker.quiet
                                }
                            }
                            Rectangle {
                                Layout.preferredWidth: 56
                                Layout.preferredHeight: 23
                                radius: 5
                                color: picker.surface
                                Label {
                                    anchors.centerIn: parent
                                    objectName: "componentAvailability_" + row.modelData.kind
                                    text: picker.placementName(row.modelData, true)
                                    font.pixelSize: 11
                                    font.weight: Font.DemiBold
                                    color: picker.ink
                                    Accessible.ignored: true
                                }
                                ToolTip.visible: row.hovered
                                ToolTip.text: picker.placementName(row.modelData, false)
                                ToolTip.delay: 650
                            }
                            Label {
                                Layout.preferredWidth: 14
                                text: row.selected ? "✓" : ""
                                font.pixelSize: 16
                                color: picker.accent
                                Accessible.ignored: true
                            }
                        }
                    }
                }
                ColumnLayout {
                    width: parent.width - 24
                    anchors.centerIn: parent
                    visible: !picker.chosen
                    Label {
                        objectName: "componentEmpty"
                        Layout.fillWidth: true
                        text: "Sin coincidencias"
                        horizontalAlignment: Text.AlignHCenter
                        wrapMode: Text.WordWrap
                        font.weight: Font.DemiBold
                        font.pixelSize: 15
                        color: picker.ink
                    }
                    Action {
                        text: "Ver todas"
                        Layout.alignment: Qt.AlignHCenter
                        onClicked: picker.resetSearch()
                    }
                }
            }
            Rectangle {
                Layout.fillWidth: true
                Layout.fillHeight: true
                radius: 8
                color: picker.surface
                Label {
                    visible: !picker.chosen
                    anchors.centerIn: parent
                    width: parent.width - 28
                    text: "Pruebe con otro nombre o cambie el filtro."
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.WordWrap
                    color: picker.quiet
                    font.pixelSize: 14
                }
                Flickable {
                    id: inspector
                    objectName: "componentInspector"
                    visible: !!picker.chosen
                    anchors.fill: parent
                    anchors.margins: picker.compact ? 10 : 16
                    clip: true
                    contentWidth: width
                    contentHeight: details.implicitHeight
                    boundsBehavior: Flickable.StopAtBounds
                    ScrollBar.vertical: Basic.ScrollBar {
                        policy: inspector.contentHeight > inspector.height ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff
                    }
                    Connections {
                        target: picker
                        function onKindChanged() { inspector.contentY = 0 }
                    }
                    ColumnLayout {
                        id: details
                        width: inspector.width - 8
                        spacing: picker.compact ? 5 : 9
                        Label {
                            text: "FICHA DE LA PIEZA"
                            color: picker.quiet
                            font.pixelSize: 11
                            font.weight: Font.DemiBold
                            Accessible.ignored: true
                        }
                        Label {
                            objectName: "componentTitle"
                            Layout.fillWidth: true
                            text: picker.chosen ? picker.chosen.name : ""
                            font.pixelSize: picker.compact ? 17 : 19
                            font.weight: Font.DemiBold
                            wrapMode: Text.WordWrap
                            color: picker.ink
                        }
                        Label {
                            objectName: "componentSelectedRoute"
                            Layout.fillWidth: true
                            text: picker.chosen ? picker.placementName(picker.chosen, false) : ""
                            wrapMode: Text.WordWrap
                            color: picker.accent
                            font.pixelSize: 13
                            font.weight: Font.DemiBold
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            Label {
                                Layout.fillWidth: true
                                text: !picker.chosen ? "" : picker.kind === "POT" ? "A"
                                    : picker.chosen.pins.length === 3 ? picker.chosen.pins[1] : "1  " + picker.chosen.pins[0]
                                color: picker.ink
                                font.pixelSize: 13
                                horizontalAlignment: Text.AlignRight
                            }
                            Glyph {
                                Layout.preferredWidth: picker.compact ? 86 : 122
                                Layout.preferredHeight: picker.compact ? 36 : 52
                                symbol: picker.kind
                                Accessible.ignored: true
                            }
                            Label {
                                Layout.fillWidth: true
                                text: !picker.chosen ? "" : picker.kind === "POT" ? "B"
                                    : picker.chosen.pins.length === 3 ? picker.chosen.pins[0] + "\n" + picker.chosen.pins[2]
                                    : "2  " + picker.chosen.pins[1]
                                lineHeightMode: Text.FixedHeight
                                lineHeight: picker.threePins ? (picker.compact ? 25 : 37) : 16
                                verticalAlignment: Text.AlignVCenter
                                color: picker.ink
                                font.pixelSize: 13
                            }
                        }
                        Label {
                            Layout.fillWidth: true
                            text: picker.variantName(picker.chosen)
                            font.weight: Font.DemiBold
                            font.pixelSize: 14
                            color: picker.ink
                        }
                        RowLayout {
                            visible: picker.kind === "LED"
                            Layout.fillWidth: true
                            Rectangle {
                                visible: picker.nextLedHex.length > 0
                                Layout.preferredWidth: 16
                                Layout.preferredHeight: 16
                                radius: 8
                                color: picker.nextLedHex || "transparent"
                                border.color: picker.controlLine
                                Accessible.ignored: true
                            }
                            Label {
                                objectName: "componentLedPreview"
                                Layout.fillWidth: true
                                text: picker.nextLedHex ? "Próximo LED en protoboard: " + picker.nextLedHex : "Color de protoboard no disponible."
                                color: picker.ink
                                wrapMode: Text.WordWrap
                                font.pixelSize: 13
                            }
                        }
                        Label {
                            objectName: "componentLedTerminalOrder"
                            Layout.fillWidth: true
                            visible: picker.kind === "LED"
                            text: "1. Ánodo (+) · 2. Cátodo (−)"
                            font.pixelSize: 13
                            color: picker.quiet
                            wrapMode: Text.WordWrap
                        }
                        Label {
                            objectName: "componentPinMap"
                            Layout.fillWidth: true
                            visible: picker.threePins
                            text: !picker.chosen || picker.chosen.pins.length !== 3 ? ""
                                : picker.kind === "POT" ? "a: A · Extremo 1\nb: B · Extremo 3\nc: W · Cursor (pad 2)"
                                : picker.chosen.pins[0] === "C" ? "a: C · Colector\nb: B · Base\nc: E · Emisor"
                                                               : "a: D · Drenador\nb: G · Compuerta\nc: S · Fuente"
                            font.pixelSize: 13
                            wrapMode: Text.WordWrap
                            color: picker.ink
                        }
                        RowLayout {
                            visible: picker.kind === "CH1"
                            spacing: 6
                            Action {
                                objectName: "componentSourcePositive"
                                text: "+  Positivo"
                                checked: !picker.negativeTerminal
                                Accessible.role: Accessible.RadioButton
                                Accessible.checked: checked
                                onClicked: picker.negativeTerminal = false
                            }
                            Action {
                                objectName: "componentSourceNegative"
                                text: "−  Negativo"
                                checked: picker.negativeTerminal
                                Accessible.role: Accessible.RadioButton
                                Accessible.checked: checked
                                onClicked: picker.negativeTerminal = true
                            }
                        }
                        Label {
                            Layout.fillWidth: true
                            visible: picker.configurable
                            text: "Valor nominal"
                            font.weight: Font.DemiBold
                            font.pixelSize: 13
                            color: picker.ink
                        }
                        RowLayout {
                            visible: picker.configurable
                            Layout.fillWidth: true
                            Input {
                                id: nominal
                                objectName: "componentNominal"
                                Layout.fillWidth: true
                                Accessible.name: "Magnitud del valor nominal"
                                Accessible.description: feedback.text
                                placeholderText: picker.chosen && picker.chosen.unit ? "Ejemplo: " + picker.chosen.initial + picker.chosen.unit : ""
                                onTextChanged: picker.problem = ""
                                onTextEdited: picker.rememberNominal()
                                onEditingFinished: picker.normalizeNominal()
                                onFocusChanged: {
                                    if (focus) picker.revealInspectorControl(nominal)
                                    else if (picker.opened) picker.normalizeNominal()
                                }
                                Keys.onReturnPressed: event => picker.confirmKey(event, nominal, picker.finishNominalInput)
                                Keys.onEnterPressed: event => picker.confirmKey(event, nominal, picker.finishNominalInput)
                                onAccepted: picker.finishNominalInput()
                            }
                            Basic.ComboBox {
                                id: units
                                objectName: "componentUnit"
                                Layout.preferredWidth: 89
                                implicitHeight: 36
                                enabled: !!picker.parsed
                                readonly property var prefixes: ["p","n","µ","m","","k","M","G","T"]
                                model: picker.chosen && picker.chosen.unit ? prefixes.map(prefix => prefix + picker.chosen.unit) : []
                                currentIndex: model.length ? prefixes.indexOf(picker.parsed ? picker.parsed.prefix
                                                                                         : picker.nominalPrefix) : -1
                                // While a full expression is being typed, don't
                                // display the same unit twice side by side.
                                displayText: picker.parsed && picker.parsed.inlineUnit ? "Unidad"
                                           : currentIndex >= 0 ? currentText : "Unidad"
                                Accessible.name: "Unidad del valor nominal"
                                Accessible.description: "Se aplica al número si no escribe un prefijo o unidad explícitos."
                                palette.dark: picker.ink
                                palette.button: picker.paper
                                palette.buttonText: picker.ink
                                palette.base: picker.paper
                                palette.text: picker.ink
                                palette.window: picker.paper
                                palette.windowText: picker.ink
                                palette.highlight: picker.solid
                                palette.highlightedText: "white"
                                background: Rectangle {
                                    color: units.hovered ? picker.highlight : picker.paper
                                    radius: 6
                                    border.color: units.activeFocus ? picker.accent : units.enabled ? picker.controlLine : picker.line
                                    border.width: units.activeFocus ? 2 : 1
                                }
                                onActivated: index => {
                                    if (picker.parsed) picker.writeNominal(picker.parsed.number, prefixes[index])
                                }
                                onFocusChanged: { if (focus) picker.revealInspectorControl(units) }
                            }
                        }
                        Label {
                            id: feedback
                            objectName: "componentValidation"
                            Layout.fillWidth: true
                            visible: picker.configurable
                            text: !picker.chosen || !picker.chosen.unit ? "" : picker.valid
                                ? "= " + Number(picker.valueSI.toPrecision(12)).toString().replace(".", ",") + " " + picker.chosen.unit
                                : "Escriba un valor finito mayor que cero, por ejemplo " + picker.chosen.initial + picker.chosen.unit + "."
                            wrapMode: Text.WordWrap
                            font.pixelSize: 13
                            color: picker.valid ? picker.quiet : picker.errorInk
                        }
                        RowLayout {
                            visible: picker.configurable
                            spacing: 5
                            Repeater {
                                model: picker.chosen && picker.chosen.values ? picker.chosen.values : []
                                delegate: Action {
                                    required property string modelData
                                    objectName: "componentPreset_" + modelData
                                    text: modelData + (picker.chosen && picker.chosen.unit ? picker.chosen.unit : "")
                                    implicitHeight: 30
                                    checked: !!picker.chosen && !!picker.chosen.unit && picker.readSI(modelData, picker.chosen.unit) === picker.valueSI
                                    onClicked: picker.usePreset(modelData)
                                }
                            }
                        }
                        Label {
                            Layout.fillWidth: true
                            text: picker.chosen ? picker.chosen.info : ""
                            wrapMode: Text.WordWrap
                            font.pixelSize: 13
                            color: picker.ink
                        }
                    }
                }
            }
        }
        Label {
            objectName: "componentHelp"
            Layout.fillWidth: true
            text: picker.issue || (!picker.chosen ? "Cambie los filtros para elegir una pieza."
                : picker.kind === "CH1" ? "CH1 " + (picker.negativeTerminal ? "−" : "+") + ": elija un agujero para el cable de este borne."
                : picker.kind === "POT" ? "El catálogo conserva el cursor en 2D. No lo envía a la protoboard."
                : picker.threePins ? "Tres patillas en el esquema. No se puede colocar en la protoboard."
                : !picker.inBoard ? "Elija la posición del símbolo. No se arma automáticamente."
                : !picker.inScheme ? "Seleccione los dos contactos en la mesa."
                : picker.manualOnly ? "Para montarla, elija los contactos manualmente en la protoboard."
                : "En el esquema, elija la posición del símbolo. En la protoboard, elija ambos contactos.")
            wrapMode: Text.WordWrap
            font.pixelSize: 13
            color: picker.issue ? picker.errorInk : picker.quiet
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            Action {
                objectName: "componentCancel"
                text: "Cancelar"
                onClicked: picker.close()
            }
            Action {
                objectName: "btnBoardInventory"
                text: "Lista del montaje"
                onClicked: {
                    picker.close()
                    picker.revealInventory()
                }
            }
            Item { Layout.fillWidth: true }
            Action {
                id: schemeAction
                objectName: "componentPlaceScheme"
                text: "En esquema"
                primary: enabled && !boardAction.enabled
                enabled: picker.inScheme && picker.valid && !picker.pending && !picker.duplicateSource
                Accessible.description: "Elegir dónde dibujar el símbolo. No modifica la protoboard."
                onClicked: picker.startOnScheme()
            }
            Action {
                id: boardAction
                objectName: "componentPlaceBoard"
                text: "En protoboard"
                primary: enabled
                enabled: picker.inBoard && picker.valid && !picker.pending
                Accessible.description: picker.kind === "CH1" ? "Elegir un contacto para el borne seleccionado." : "Elegir manualmente los dos contactos en la mesa."
                onClicked: picker.startOnBoard()
            }
        }
    }
}
