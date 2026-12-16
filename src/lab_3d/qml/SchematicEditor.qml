pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Window

// El dibujo se guarda junto a la mesa, sin aplicarlo. Mover un símbolo
// nunca llama al solucionador ni mueve una patilla física.
Popup {
    id: ed
    objectName: "schematicEditor"
    required property var bench
    signal revealBoard()
    signal designPcb()
    signal saveProject()
    property bool pcbAvailable: false
    parent: Overlay.overlay
    anchors.centerIn: parent
    property bool expanded: false
    readonly property bool canExpand: !!parent && parent.width >= 900 && (parent.width >= 1160 || parent.height >= 760)
    width: expanded && canExpand ? parent.width - 16 : Math.min(1072, parent.width - 16)
    height: expanded && canExpand ? parent.height - 16 : Math.min(676, parent.height - 16)
    padding: compact ? 8 : 14
    modal: true
    focus: true
    closePolicy: Popup.NoAutoClose
    background: Rectangle { radius: 12; color: ed.bgOuter; border.color: ed.borderOuter }

    property bool darkTheme: true
    readonly property bool compact: width < 800 || height < 560
    FontMetrics { id:metrics; font.family:ed.font.family; font.pixelSize:ed.compact ? 12 : 13; font.weight:Font.Medium }
    readonly property bool wideGlyphs: metrics.advanceWidth("Duplicar") > (compact ? 76 : 83)
    readonly property bool narrow: width<960 || wideGlyphs
    readonly property bool tight: width<840 && wideGlyphs
    readonly property color bgOuter: darkTheme ? "#101e29" : "#eef4f8"
    // Technical drawing sheet (K28/L01), deliberately independent of shell theme.
    readonly property color paperColor: "#f4f2ea"
    readonly property color gridInk: "#aaa797"
    readonly property color symbolInk: "#842b24"
    readonly property color notationInk: "#244b49"
    readonly property color bgPanel: darkTheme ? "#192c3a" : "#ffffff"
    readonly property color bgInput: darkTheme ? "#0e1d29" : "#f5f9fc"
    readonly property color borderOuter: darkTheme ? "#415465" : "#c5d5e2"
    readonly property color ink: darkTheme ? "#edf5fc" : "#10263a"
    readonly property color quiet: darkTheme ? "#aec2d3" : "#4a637b"
    readonly property color accent: darkTheme ? "#64e5c3" : "#076a6c"
    readonly property color hot: darkTheme ? "#ffa489" : "#b2322f"
    readonly property color btnBg: darkTheme ? "#22394a" : "#e2edf4"
    readonly property color btnHover: darkTheme ? "#304f65" : "#cfe2ee"
    readonly property color btnDisabled: darkTheme ? "#192d3b" : "#edf3f7"
    readonly property color btnActive: darkTheme ? "#184b49" : "#d1f0ea"
    readonly property color btnDisabledInk: darkTheme ? "#849bab" : "#597083"
    property real viewZoom: 1.0
    property real panX: 0
    property real panY: 0
    function setZoom(nextZoom) {
        viewZoom = Math.max(0.55, Math.min(2.25, Math.round(nextZoom * 20) / 20))
        if (Math.abs(viewZoom - 1.0) < 0.01) { viewZoom = 1.0; panX = 0; panY = 0 }
    }
    function resetViewport() { viewZoom = 1.0; panX = 0; panY = 0 }
    function togglePaper() {
        if (!canExpand || compact) return
        finishEntry()
        expanded = !expanded
        resetViewport()
        grid.forceActiveFocus(Qt.OtherFocusReason)
    }
    function zoomAt(x,y,step) {
        if (!step) return
        const held = toBoardCoords(x,y), previous = viewZoom
        setZoom(previous + step)
        if (viewZoom === previous || viewZoom === 1) return
        // Keep the same pin under the pointer instead of zooming into
        // the paper's center. Returning to 100% still fits the whole sheet.
        const cx = grid.width/2, cy = grid.height/2
        panX = x-cx - (held.x-cx)*viewZoom
        panY = y-cy - (held.y-cy)*viewZoom
    }
    function toBoardCoords(mx, my) {
        if (viewZoom === 1.0 && panX === 0 && panY === 0) return Qt.point(mx, my)
        const cx = grid.width * 0.5, cy = grid.height * 0.5
        return Qt.point((mx - panX - cx) / viewZoom + cx, (my - panY - cy) / viewZoom + cy)
    }
    readonly property string revision: bench ? String(bench.schematicBenchRevision) : ""
    property var parts: []        // {id,kind,value,u,v,turn} · u/v en [0,1]
    property var wires: []        // pares de claves locales: ["CH1.a","R1.a"]
    // Names are annotations attached to a pin, never an implicit connection.
    property var netLabels: ({})
    property int selectedWire: -1
    property real toolValue: 0
    property int toolTurn: 0
    readonly property var chosenWire: selectedWire >= 0 && selectedWire < wireCount ? wires[selectedWire] : null
    readonly property string markedNet: chosenWire ? (nets[chosenWire[0]] || "") :
                                        pendingPin ? (nets[pendingPin] || "") : (nets[searchMark] || "")
    property string searchMark: ""
    property var aliasConflict: null
    function locateAliasConflict(existing) {
        const pair=aliasConflict
        if (!pair || !nets[pair.requested] || !nets[pair.occupied] ||
            nets[pair.requested]===nets[pair.occupied] || netLabels[pair.occupied]!==pair.name)
            return
        const pin=existing ? pair.occupied : pair.requested
        selectedWire=-1
        searchMark=pin
        revealTerminal(pin)
    }
    readonly property bool canSearchNetworks: !!wireCount && !tool && !pendingPin &&
        !field.dirty && !limitField.dirty && !netNameField.dirty
    function netSearchRows(query) {
        const groups=Object.create(null), rows=[]
        for (const wire of wires) for (const pin of wire) {
            const id=nets[pin]
            if (!id) continue
            if (!groups[id]) {
                groups[id]={net:id,title:netTitle(pin),members:[]}
                rows.push(groups[id])
            }
            if (!groups[id].members.includes(pin)) groups[id].members.push(pin)
        }
        const needle=query.trim().toLowerCase()
        return rows.filter(r=>!needle || (r.title+" "+r.net+" "+r.members.join(" ")).toLowerCase().includes(needle))
    }
    readonly property bool canSearchPins: pieceCount>0 && !tool &&
        !field.dirty && !limitField.dirty && !netNameField.dirty
    function terminalRole(kind,side) {
        const idx=side===".a" ? 0 : side===".b" ? 1 : 2
        return pinout(kind)[idx] || (polarized(kind) ? (idx===0 ? "Positivo" : "Negativo") :
               diode(kind) ? (idx===0 ? "Ánodo" : "Cátodo") : "")
    }
    function liveContact(part,side) {
        if (!linkedCurrent || !part || side===".c") return ""
        const raw=side===".a" ? part.rawA : part.rawB
        return raw ? mountingContact(raw) : ""
    }
    // Cross-probing takes a physical address from one verified import.
    // A draft's labels, even identical R1.b/N1, are never a board identity.
    function linkedHole(key) {
        if (!linkedCurrent || projectDetached || !key || !revision) return ""
        const side=key.slice(-2)
        if (side!==".a" && side!==".b") return ""
        const part=parts.find(p=>p.id===key.slice(0,-2))
        if (!part || !["R","C","CP"].includes(part.kind)) return ""
        const raw=side===".a" ? part.rawA : part.rawB
        return raw && (raw.startsWith("H:") || raw.startsWith("RAIL:")) ? raw : ""
    }
    function canTracePin(key) {
        return liveIdle && !ready && !!linkedHole(key) &&
               typeof bench.traceSchematicContact==="function"
    }
    function tracePin(key, expectedRevision) {
        if (expectedRevision!==linkedRevision || !canTracePin(key)) {
            note("No hay un contacto vigente para esta patilla. Revise el enlace con la mesa.",true)
            return
        }
        const id=key.slice(0,-2), previous=bench.selectedCompId, priorSelection=selected
        if (previous!==id) bench.setSelectedCompId(id)
        const error=bench.traceSchematicContact(id,expectedRevision,key.endsWith(".b"))
        if (error) {
            if (bench.selectedCompId!==previous) bench.setSelectedCompId(previous)
            selected=priorSelection
            note(error,true)
            return
        }
        close()
        revealBoard()
    }
    function followTracedPin() {
        if (!liveIdle || !linkedCurrent || bench.activeTool!=="trace_net" ||
            !bench.tracedHole || typeof bench.schematicPinAtTracedContact!=="function") return false
        const target=bench.schematicPinAtTracedContact()
        if (!target || !target.id || target.id!==bench.selectedCompId ||
            target.revision!==linkedRevision || target.origin!==bench.tracedHole ||
            (target.pin!=="A" && target.pin!=="B")) return false
        const key=target.id+"."+target.pin.toLowerCase()
        if (linkedHole(key)!==target.origin || !revealTerminal(key)) return false
        selected=""
        selectedWire=-1
        searchMark=key
        note(key+" · "+mountingContact(target.origin)+" · Red "+netTitle(key)+". F8 vuelve a la placa.")
        return true
    }
    function pinSearchRows(query) {
        const needle=query.trim().toLowerCase(), rows=[]
        const free=new Set(openPins)
        for (const p of parts) {
            for (const side of terminals(p.kind)) {
                const key=p.id+side, role=terminalRole(p.kind,side), contact=liveContact(p,side)
                const label=key+(role ? " · "+role : "")+" · "+
                    (free.has(key) ? "sin cable" : netTitle(key))+(contact ? " · "+contact : "")
                if (!needle || label.toLowerCase().includes(needle))
                    rows.push({members:[key],title:label})
            }
        }
        return rows
    }
    function keepPinInView(terminal) {
        const at=terminal.mapToItem(grid,terminal.width/2,terminal.height/2), margin=18*viewZoom
        if (at.x<margin || at.y<margin || at.x>grid.width-margin || at.y>grid.height-margin) {
            panX+=grid.width/2-at.x
            panY+=grid.height/2-at.y
        }
    }
    function revealTerminal(key) {
        const part=parts.findIndex(p=>key.startsWith(p.id+"."))
        if (part<0) return null
        const symbol=symbols.itemAt(part), terminal=symbol && symbol.terminalFor(key.slice(-2))
        if (!terminal || terminal.keyName!==key) return null
        keepPinInView(terminal)
        terminal.forceActiveFocus(Qt.TabFocusReason)
        return terminal
    }
    property var history: []
    property var redoHistory: []
    property bool projectDetached: false
    property string tool: ""
    property string selected: ""
    property string pendingPin: ""
    property bool branchFromWire: false
    onPendingPinChanged: if (!pendingPin) branchFromWire=false
    property string message: ""
    property bool warning: false
    property string invalidEntry: ""
    property var plan: null
    property string ticketRevision: ""
    property string builtRevision: ""
    property var approved: null
    property bool offerBranches: false
    // Enlace en vivo con la mesa: tras «Desde 3D» el dibujo sigue a la mesa y
    // un valor cambiado aquí se aplica a la misma pieza 3D, con el Deshacer de
    // la mesa. Agregar o quitar piezas o cables separa el dibujo; eso se arma
    // con Vista previa y Aplicar, como antes.
    property bool liveLinked: false
    // The revision that supplied the actual drawing, not the latest value
    // from the bridge. A delayed timer must never authorize a stale edit.
    property string linkedRevision: ""
    readonly property bool linkedCurrent: liveLinked && linkedRevision === revision
    property bool liveSilent: false
    readonly property bool liveIdle: opened && !tool && !pendingPin &&
                                     !field.dirty && !limitField.dirty && !netNameField.dirty
    function unlink(reason) {
        if (!liveLinked) return
        liveLinked = false
        linkedRevision = ""
        liveTimer.stop()
        if (reason) note(reason)
    }
    Timer {
        id: liveTimer
        interval: 120
        onTriggered: {
            if (!ed.liveLinked || !ed.opened) return
            if (ed.liveIdle) ed.importFromBench(true)
            else restart()
        }
    }
    Connections {
        target: ed.bench
        function onSchematicChanged() {
            const id = ed.bench ? ed.bench.selectedCompId : ""
            if (ed.liveLinked && ed.opened && ed.liveIdle && id && id !== ed.selected &&
                ed.parts.some(p => p.id === id))
                ed.selected = id
        }
    }
    readonly property int selectionIndex: parts.findIndex(p => p.id === selected)
    readonly property var chosen: selectionIndex < 0 ? null : parts[selectionIndex]
    readonly property bool ready: !!plan && !!plan.ok && !!plan.previewToken &&
                                  ticketRevision === revision && !!approved
    readonly property bool canRevert: builtRevision !== "" &&
                                      builtRevision === revision && !!bench && bench.canUndo
    readonly property var supply: parts.find(p => p.kind === "CH1") || null
    readonly property bool hasSource: !!supply
    readonly property int pieceCount: parts.length
    readonly property int wireCount: wires.length
    readonly property bool editing: !!chosen && !ready
    readonly property bool editingSupply: editing && chosen.kind === "CH1"
    readonly property var nets: connectivity()
    readonly property var aliases: {
        const result = {}
        for (const k in netLabels)
            if (nets[k]) result[nets[k]] = netLabels[k]
        return result
    }
    property string inspectedOpenPin: ""
    readonly property bool canInspectPins: openPins.length > 0 && !ready && !tool && !pendingPin &&
        !field.dirty && !limitField.dirty && !netNameField.dirty
    function inspectOpenPin(next) {
        if (!canInspectPins) return
        const index=openPins.indexOf(inspectedOpenPin)
        const key=openPins[index<0 ? 0 : next ? (index+1)%openPins.length : index]
        const terminal=revealTerminal(key)
        if (!terminal) return
        selected=""
        selectedWire=-1
        searchMark=""
        inspectedOpenPin=key
        const role=terminal.roleLabel
        note(key+(role ? " · "+role : "")+" · Sin cable. Intro para conectar; F6 para ver otro.")
    }
    onOpenPinsChanged: if (!openPins.includes(inspectedOpenPin)) inspectedOpenPin=""
    readonly property var openPins: {
        const connected = {}
        for (const w of wires) { connected[w[0]]=true; connected[w[1]]=true }
        const free = []
        for (const p of parts)
            for (const side of terminals(p.kind)) if (!connected[p.id+side]) free.push(p.id+side)
        return free
    }
    // While placing wires keep the sheet quiet. Once every pin has a wire,
    // its net identity must remain readable without hover, focus or colour.
    // This does not mean that the connections have passed validation.
    readonly property bool labelConnectedPins: ready || (pieceCount > 0 && openPins.length === 0)
    // One selectable row per affected pin. Use real net identities (not
    // aliases or trace intersections). These are the same local checks as
    // preview; a clean list is not an electrical or physical certification.
    readonly property bool canReview: pieceCount > 0 && !ready && !tool && !pendingPin &&
        !field.dirty && !limitField.dirty && !netNameField.dirty
    property string reviewPin: ""
    readonly property var pinFindings: {
        const findings=[], free=new Set(openPins)
        for (const p of parts) {
            const a=p.id+".a", b=p.id+".b"
            if (assemblable(p.kind) && nets[a] && nets[a]===nets[b]) {
                const source=p.kind==="CH1"
                const title=source ? "Cortocircuito en CH1" : p.id+" puenteado"
                const msg=source ? "Cortocircuito entre los bornes de CH1." :
                                   "Los dos pines de "+p.id+" están unidos en el mismo nodo."
                const pair=[a,b].map(key=>({key:key,open:false,title:title,message:msg,
                    detail:"Misma red que "+(key===a ? b : a)+" · "+netTitle(key)}))
                if (source) findings.unshift(...pair)
                else findings.push(...pair)
            }
            const pins=terminals(p.kind), roles=pinout(p.kind)
            for (let i=0;i<pins.length;++i) {
                const key=p.id+pins[i]
                if (!free.has(key)) continue
                const role=roles[i] || (polarized(p.kind) ? (i===0 ? "Positivo" : "Negativo") :
                                       diode(p.kind) ? (i===0 ? "Ánodo" : "Cátodo") : "")
                findings.push({key:key,open:true,title:"Sin cable",
                    detail:role || symbol(p.kind).name,
                    message:"Pin libre: "+key+". Conéctelo antes de armar."})
            }
        }
        return findings
    }
    readonly property var drawingOnly: parts.filter(p => !assemblable(p.kind))
    readonly property string placement: tool ? symbol(tool).name + " · " + formatted(tool, toolValue) : ""
    readonly property var symbolPalette: [
        {id:"CH1", name:"Fuente CC", value:5, unit:"V", keys:"Alimentación tensión voltaje DC", hint:"Canal 1 de la fuente de la mesa"},
        {id:"R", name:"Resistor", value:1000, unit:"Ω", hint:"Resistencia · 2,2 kΩ"},
        {id:"C", name:"Capacitor", value:1e-7, unit:"F", keys:"Condensador", hint:"Capacitancia · 100 nF"},
        {id:"CP", name:"Capacitor polarizado", value:1e-7, unit:"F", keys:"Condensador", hint:"Electrolítico · positivo en a"},
        {id:"L", name:"Inductor", value:1e-3, unit:"H", hint:"Bobina · 1 mH"},
        {id:"D", name:"Diodo", value:.7, unit:"V", hint:"Tensión directa · ánodo en a"},
        {id:"LED", name:"LED", value:2, unit:"V", hint:"Diodo emisor de luz · tensión directa"},
        {id:"ZENER", name:"Diodo Zener", value:5.1, unit:"V", hint:"Tensión de ruptura"},
        {id:"SCHOTTKY", name:"Diodo Schottky", value:.3, unit:"V", hint:"Tensión directa"},
        {id:"NTC", name:"Termistor NTC", value:10000, unit:"Ω", hint:"Resistencia de referencia"},
        {id:"LDR", name:"Fotorresistor", value:10000, unit:"Ω", keys:"Fotoresistor fotorresistencia fotoresistencia", hint:"Luz · resistencia de referencia"},
        {id:"XTAL", name:"Cristal", value:16e6, unit:"Hz", hint:"Frecuencia de resonancia"},
        {id:"BATTERY", name:"Batería", value:9, unit:"V", hint:"Pila · tensión nominal"},
        {id:"FUSE", name:"Fusible", value:1, unit:"A", hint:"Corriente nominal"},
        {id:"BJT_NPN", name:"Transistor NPN", value:150, unit:"β", hint:"Ganancia de corriente · C, B, E"},
        {id:"BJT_PNP", name:"Transistor PNP", value:150, unit:"β", hint:"Ganancia de corriente · C, B, E"},
        {id:"NMOS", name:"MOSFET canal N", value:2, unit:"V", keys:"Transistor de efecto de campo", hint:"Magnitud del umbral · D, G, S"},
        {id:"PMOS", name:"MOSFET canal P", value:1.2, unit:"V", keys:"Transistor de efecto de campo", hint:"Magnitud del umbral · D, G, S"},
        {id:"POT", name:"Potenciómetro", value:10000, unit:"Ω", keys:"Trimpot preset resistencia variable cursor", hint:"Resistencia total · A extremo 1, B extremo 3, W cursor (pad 2)"}
    ]
    function symbol(kind) { return symbolPalette.find(s => s.id === kind) || null }
    function hasSymbol(kind) { return !!symbol(kind) }
    readonly property var quickSymbols: ["CH1","R","C","CP"]
    function assemblable(kind) { return kind === "POT" || quickSymbols.includes(kind) }
    function polarized(kind) { return kind === "CH1" || kind === "CP" || kind === "BATTERY" }
    function diode(kind) { return ["D","LED","SCHOTTKY","ZENER"].includes(kind) }
    function bipolar(kind) { return kind === "BJT_NPN" || kind === "BJT_PNP" }
    function transistor(kind) { return bipolar(kind) || kind === "NMOS" || kind === "PMOS" }
    function threeLeads(kind) { return transistor(kind) || kind === "POT" }
    function terminals(kind) { return threeLeads(kind) ? [".a",".b",".c"] : [".a",".b"] }
    function localLead(kind, side) {
        if (kind === "POT" && side === ".c") return {x:0,y:50,dx:0,dy:1}
        if (transistor(kind)) {
            if (side === ".b") return {x:-50,y:0,dx:-1,dy:0}
            const dy = side === ".a" ? -1 : 1
            return {x:12,y:50*dy,dx:0,dy:dy}
        }
        const dx = side === ".a" ? -1 : 1
        return {x:50*dx,y:0,dx:dx,dy:0}
    }
    // Electrical roles, not a universal physical TO-92 pinout. They match
    // kicad_exporter.cpp::pushPin and the native circuit element order.
    function pinout(kind) {
        if (bipolar(kind)) return ["C · Colector","B · Base","E · Emisor"]
        if (transistor(kind)) return ["D · Drenador","G · Compuerta","S · Fuente"]
        if (kind === "POT") return ["A · Extremo 1","B · Extremo 3","W · Cursor (pad 2)"]
        return []
    }
    function netTitle(pin) { return aliases[nets[pin]] || nets[pin] || "" }
    function fieldUnit(kind) { return kind === "C" || kind === "CP" ? "nF" : symbol(kind).unit }
    function formatted(kind, value) {
        if (!hasSymbol(kind)) return ""
        if (bipolar(kind)) return "β " + Number(value.toPrecision(5))
        const units = ["p","n","µ","m","","k","M","G"]
        const tier = value > 0 ? Math.max(-4, Math.min(3, Math.floor(Math.log10(value)/3 + 1e-10))) : 0
        return Number((value / Math.pow(1000,tier)).toPrecision(6)) + " " + units[tier+4] + symbol(kind).unit
    }
    function pickSymbol(kind, nominal) {
        if (!hasSymbol(kind) || (kind === "CH1" && hasSource)) return false
        finishEntry()
        if (invalidEntry) { note(invalidEntry,true); invalidEntry=""; return false }
        if (!visible) open()
        invalidate()
        selectedWire = -1
        pendingPin = selected = ""
        toolValue = Number.isFinite(nominal) && nominal > 0 && (kind !== "CH1" || nominal <= 32)
                    ? nominal : symbol(kind).value
        toolTurn = 0
        tool = kind
        note("")
        grid.forceActiveFocus(Qt.OtherFocusReason)
        return true
    }
    function duplicate() {
        finishEntry()
        if (!chosen || chosen.kind === "CH1") return
        const p = chosen
        if (pickSymbol(p.kind,p.value)) toolTurn = p.turn
    }
    function requestProjectSave() {
        // Reuse the main window's single save dialog. A cancelled dialog
        // must not close this sheet, apply a plan or discard its undo stack.
        finishEntry()
        if (invalidEntry) { note(invalidEntry,true); invalidEntry=""; return }
        if (field.dirty || limitField.dirty || netNameField.dirty) {
            note("Termine de editar el valor antes de guardar.", true)
            return
        }
        if (projectDetached && parts.length) {
            note("Dibujo sin vincular. Edítelo para incluirlo en este proyecto antes de guardar.", true)
            return
        }
        saveProject()
    }
    function openPcb() {
        finishEntry()
        if (invalidEntry) { note(invalidEntry,true); invalidEntry=""; return }
        if (!parts.length || pendingPin || !pcbAvailable) return
        close()
        designPcb()
    }

    onRevisionChanged: {
        if (liveLinked && opened) liveTimer.restart()
        if (ticketRevision !== "" && revision !== ticketRevision) {
            invalidate()
            note("Cambió la mesa. Revise la vista previa otra vez.", true)
        }
        if (builtRevision !== "" && builtRevision !== revision)
            builtRevision = ""
    }
    onClosed: { liveTimer.stop(); library.close(); networkSearch.close(); review.close(); searchMark=""; invalidate(); resetViewport(); expanded=false; selectedWire=-1; tool = ""; pendingPin = ""; invalidEntry = ""; note("") }
    onChosenChanged: syncValue()
    onSelectedChanged: if (liveLinked && selected && selected !== "CH1" && bench &&
                           bench.selectedCompId !== selected) bench.setSelectedCompId(selected)
    onOpened: {
        grid.forceActiveFocus(Qt.OtherFocusReason)
        if (projectDetached) note(detachedHint,true)
        if (liveLinked && !followTracedPin()) liveTimer.restart()
    }
    readonly property string detachedHint: "Este archivo no contiene dibujo. Se conservó el anterior por separado. Edítelo o use Desde 3D para vincularlo."
    Connections {
        target: ed.bench
        function onProjectDrawingRequested() {
            // Never report a successful save while the user's typed number
            // has not yet been accepted by its input field.
            if (field.dirty || limitField.dirty || netNameField.dirty) return
            // A user can save immediately after Return, before the 120 ms
            // live refresh. Do not package the former value beside a new board.
            if (ed.liveLinked && !ed.linkedCurrent) {
                if (ed.tool || ed.pendingPin) return
                ed.importFromBench(true)
                if (!ed.linkedCurrent) return
            }
            const state = {parts:ed.parts, wires:ed.wires}
            if (Object.keys(ed.netLabels).length) state.netLabels = ed.netLabels
            const data = ed.parts.length ? JSON.stringify(state) : ""
            ed.bench.supplyProjectDrawing(data,ed.projectDetached)
        }
        function onProjectDrawingRestored(data, detached, replace) {
            // A legacy project can retain the previous drawing for recovery,
            // never its live binding. Cancel the refresh queued by recompute()
            // before a new board with the same R1 can replace that drawing.
            ed.unlink("")
            ed.invalidate()
            ed.builtRevision = ed.selected = ed.pendingPin = ed.tool = ed.invalidEntry = ""
            ed.selectedWire = -1
            if (replace) {
                const doc = data ? JSON.parse(data) : {parts:[],wires:[]}
                ed.history = []; ed.redoHistory = []
                ed.parts = doc.parts; ed.wires = doc.wires; ed.netLabels = doc.netLabels || ({})
            }
            ed.projectDetached = detached
            ed.note(detached ? ed.detachedHint : (data ? "Dibujo del proyecto recuperado. Revise el montaje antes de aplicar." : ""),detached)
        }
    }

    // Un MouseArea no siempre recibe foco de teclado. Confirme el campo
    // en su símbolo de origen antes de seleccionar, mover o conectar otro.
    function finishEntry() {
        if (field.activeFocus || limitField.activeFocus || netNameField.activeFocus)
            grid.forceActiveFocus(Qt.MouseFocusReason)
    }
    function note(text, isError) {
        reviewPin = ""
        aliasConflict = null
        message = text
        warning = !!isError
    }
    function invalidate() {
        offerBranches = false
        plan = null
        approved = null
        ticketRevision = ""
    }
    function beforeEdit() {
        invalidEntry = ""
        invalidate()
        history = history.slice(-39).concat([{parts: parts, wires: wires, labels: netLabels, detached: projectDetached}])
        projectDetached = false
        selectedWire = -1
        redoHistory = []
        pendingPin = ""
        note("")
        if (!liveSilent) unlink("El dibujo se separó de la mesa. Las piezas y cables nuevos se arman con Vista previa y Aplicar.")
    }
    // Atrás y Rehacer siguen siendo pasos del dibujo. Volver a un dibujo
    // anterior lo separa de la mesa; «Desde 3D» lo vuelve a enlazar.
    readonly property bool canBack: history.length > 0
    readonly property bool canRedo: redoHistory.length > 0
    function back() {
        if (!history.length) return
        unlink("")
        invalidEntry = ""
        invalidate()
        redoHistory = redoHistory.slice(-39).concat([{parts: parts, wires: wires, labels: netLabels, detached: projectDetached}])
        const last = history[history.length - 1]
        history = history.slice(0, -1)
        parts = last.parts
        wires = last.wires
        netLabels = last.labels
        selectedWire = -1
        projectDetached = !!last.detached
        selected = pendingPin = tool = ""
        note("Paso del dibujo deshecho. La mesa no cambió.")
    }
    function redo() {
        if (!redoHistory.length) return
        unlink("")
        invalidEntry = ""
        invalidate()
        history = history.slice(-39).concat([{parts: parts, wires: wires, labels: netLabels, detached: projectDetached}])
        const next = redoHistory[redoHistory.length - 1]
        redoHistory = redoHistory.slice(0, -1)
        parts = next.parts
        wires = next.wires
        netLabels = next.labels
        selectedWire = -1
        projectDetached = !!next.detached
        selected = pendingPin = tool = ""
        note("Paso del dibujo rehecho. La mesa no cambió.")
    }
    // live: refresco automático de un dibujo ya enlazado. No pasa por el
    // historial del dibujo ni roba el foco; si la mesa ya no se puede dibujar,
    // el dibujo se separa y queda como estaba.
    function importFromBench(live) {
        if (!bench) return
        if (!live) {
            finishEntry()
            if (invalidEntry) { note(invalidEntry,true); return }
        }
        const observedRevision = revision
        const reply = bench.schematicDraftFromBench()
        if (!reply || !reply.ok) {
            const err = reply && reply.errors && reply.errors.length ? reply.errors[0] : null
            if (live) { unlink("El dibujo se separó de la mesa: " + (err ? err.message : "no se pudo leer la mesa.")); return }
            note("Se conservó el dibujo. " + (err ? err.message : "No se pudo leer la mesa."),true)
            return
        }
        const incoming = reply.parts
        const count = incoming.length
        // Reuse a student's layout when only pins, wires or values changed.
        // A new layout must fit the same symbol clearance as manual placement.
        let reuse = count === parts.length
        for (let i=0; reuse && i<count; ++i) {
            const q = incoming[i]
            reuse = parts.some(p => p.id === q.id && p.kind === q.kind)
        }
        const rows = Math.ceil(count/Math.max(1,Math.floor(grid.width/140)))
        const cols = Math.ceil(count/rows)
        if (!reuse && (grid.width < 140 || rows * 88 > grid.height)) {
            if (live) { unlink("El dibujo se separó de la mesa: el montaje ya no cabe sin solapar símbolos."); return }
            note("El montaje no cabe sin solapar símbolos. Se conservó el dibujo.",true)
            return
        }
        const imported = [], links = [], tail = {}
        function join(net,pin) {
            const key = "net:" + net
            if (tail[key] !== undefined) links.push([tail[key],pin])
            tail[key] = pin
        }
        for (let i=0; i<count; ++i) {
            const q = incoming[i]
            const old = reuse ? parts.find(p => p.id === q.id) : null
            const row = Math.floor(i/cols)
            const inRow = Math.min(cols,count-row*cols)
            imported.push({id:q.id, kind:q.kind, value:q.value,
                           limitAmps:q.kind === "CH1" ? reply.limitAmps : 0.1,
                           rawA:q.rawA, rawB:q.rawB,
                           u:old ? old.u : (i%cols+.5)/inRow,
                           v:old ? old.v : (row+.5)/rows, turn:old ? old.turn : 0})
            join(q.netA,q.id+".a")
            join(q.netB,q.id+".b")
        }
        // Only now is the complete import an undoable change of the draft.
        // A named net describes its entire set of physical endpoints. Keep
        // it across a value edit or reroute, not across a split or merge.
        const names = Object.keys(netLabels), retained = {}
        if (reuse && !projectDetached && names.length) {
            const next = connectivity(imported,links)
            for (const anchor of names) {
                const same = Object.keys(nets).every(pin =>
                    (nets[pin] === nets[anchor]) === (next[pin] === next[anchor]))
                if (same) retained[anchor] = netLabels[anchor]
            }
        }
        const omitted = names.length - Object.keys(retained).length
        // En vivo manda la selección de la mesa: elegir o soltar una pieza en 3D se ve aquí.
        const keep = live && imported.some(p => p.id === bench.selectedCompId) ? bench.selectedCompId : ""
        if (live) { invalidate(); liveSilent = true } else beforeEdit()
        parts = imported
        wires = links
        netLabels = retained
        selected = pendingPin = tool = ""
        selected = keep
        liveSilent = false
        linkedRevision = observedRevision
        liveLinked = true
        if (live) return
        note("Desde 3D: CH1, " + (count-1) + " piezas y " + links.length + " enlaces. La mesa no cambió." +
             (omitted ? " Etiquetas no trasladadas: "+omitted+". Puede recuperarlas con Atrás." : ""),omitted>0)
    }
    function clearDrawing() {
        beforeEdit()
        parts = []; wires = []; netLabels = ({})
        resetViewport()
        selected = tool = ""
        note("Lienzo vacío. Puede recuperar el dibujo con Atrás.")
    }
    function arm(kind) {
        if (kind && tool !== kind) { pickSymbol(kind); return }
        invalidate()
        selectedWire = -1
        tool = selected = pendingPin = ""
        note("")
    }
    function position(u, v, turn, kind) {
        const xpad = threeLeads(kind) ? 73 : turn % 2 ? 65 : 68
        const ypad = threeLeads(kind) ? 70 : turn % 2 ? 67 : 42
        return Qt.point(Math.max(xpad, Math.min(grid.width-xpad, u*grid.width)),
                        Math.max(ypad, Math.min(grid.height-ypad, v*grid.height)))
    }
    function fits(u,v,turn,exceptId,kind) {
        const p = position(u,v,turn,kind)
        const w = threeLeads(kind) ? 73 : turn%2 ? 52 : 66
        const h = threeLeads(kind) ? 70 : turn%2 ? 66 : 39
        for (const part of parts) {
            if (part.id === exceptId) continue
            const q = position(part.u,part.v,part.turn,part.kind)
            if (Math.abs(q.x-p.x) < (threeLeads(part.kind) ? 73 : part.turn%2 ? 52 : 66) + w
                && Math.abs(q.y-p.y) < (threeLeads(part.kind) ? 70 : part.turn%2 ? 66 : 39) + h)
                return false
        }
        return true
    }
    function addAt(x,y,fromWire) {
        finishEntry()
        if (!tool) {
            const hit=traces.hitWire(x,y)
            if ((pendingPin || fromWire) && hit.ambiguous)
                note("Dos redes se cruzan aquí. Elija un tramo alejado del cruce o pulse su etiqueta.",true)
            else if (fromWire && hit.index>=0) startWireBranch(hit.index)
            else if (hit.index>=0) tapWire(hit.index,hit.x,hit.y)
            else if (pendingPin)
                note("No hay un cable aquí. Elija otro pin o un tramo; Esc cancela.")
            else selectWire(-1)
            return
        }
        if (tool === "CH1" && hasSource) return
        if (pieceCount >= 41) { note("La hoja admite 41 símbolos. Quite uno antes de continuar.",true); return }
        const pos = position(Math.round(x/16)*16/grid.width, Math.round(y/16)*16/grid.height, toolTurn,tool)
        const u = pos.x/grid.width, v = pos.y/grid.height
        if (!fits(u,v,toolTurn,"",tool)) {
            note("Aquí se solapan dos símbolos. Elija otro punto.",true)
            return
        }
        const kind = tool
        const prefix = transistor(kind) ? "Q" : kind === "POT" ? "RV" : kind === "CP" ? "C" : kind === "SCHOTTKY" || kind === "ZENER" ? "D" :
                       kind === "BATTERY" ? "BT" : kind === "FUSE" ? "F" : kind === "XTAL" ? "Y" : kind
        let n = 1
        while (parts.some(p => p.id.toUpperCase() === prefix + n)) ++n
        const id = kind === "CH1" ? "CH1" : prefix+n
        beforeEdit()
        parts = parts.concat([{id:id,kind:kind,value:toolValue,limitAmps:0.1,
                               u:u,v:v,turn:toolTurn}])
        selected = id
        tool = ""
    }
    function change(index, props) {
        const copy = parts.slice()
        copy[index] = Object.assign({}, parts[index], props)
        beforeEdit()
        parts = copy
        syncValue()
    }
    function move(index, x,y,turn) {
        const p = parts[index]
        const pos = position(Math.round(x/16)*16/grid.width,Math.round(y/16)*16/grid.height,turn,p.kind)
        const u = pos.x/grid.width, v = pos.y/grid.height
        if (!fits(u,v,turn,p.id,p.kind)) {
            note("No se movió: otro símbolo ocupa ese espacio.",true)
            return
        }
        change(index, {u:u,v:v,turn:turn})
    }
    function selectWire(index) {
        finishEntry()
        invalidate()
        selected = pendingPin = tool = ""
        selectedWire = index
        netNameField.dirty = false
        netNameField.text = index >= 0 ? (aliases[nets[wires[index][0]]] || "") : ""
        note(index >= 0 ? "Se resaltó la red. B inicia un ramal hacia un pin libre. Quitar borra solo este cable, no la red completa." : "")
    }
    // Drawing a branch onto a trace is only a shorthand for a pin-to-pin
    // link. The stroke can reroute; no electrical point is inferred from
    // its screen coordinates, and clicking the same net never toggles it.
    function startWireBranch(index) {
        if (index<0 || index>=wireCount) return
        finishEntry()
        if (invalidEntry) return
        invalidate()
        tool = selected = ""
        selectedWire = -1
        pendingPin = wires[index][0]
        branchFromWire = true
        note("")
        grid.forceActiveFocus()
    }
    function commitBranch(start,target) {
        const net=nets[target]
        if (!net || !nets[start]) return
        if (nets[start]===net) {
            note(start+" ya pertenece a "+netTitle(target)+". No se quitó ni agregó un cable.")
            return
        }
        if ((start==="CH1.a" && net===nets["CH1.b"]) || (start==="CH1.b" && net===nets["CH1.a"])) {
            note("Ese ramal uniría los bornes de CH1. Elija otra red.",true)
            return
        }
        if (wires.some(w=>w[0]===start || w[1]===start)) {
            if (aliases[nets[start]] && aliases[net])
                note("Redes con nombres distintos: "+netTitle(start)+" y "+netTitle(target)+". Quite una etiqueta antes de unirlas.",true)
            else note(start+" ya tiene cable. Para unir dos redes o añadir otro cable desde ese pin, elija un pin de destino.",true)
            return
        }
        beforeEdit()
        wires = wires.concat([[start,target]])
        note(start+" conectado a "+netTitle(target)+" por "+target+".")
    }
    function tapWire(index,x,y) {
        if (index<0 || index>=wireCount) return
        if (!pendingPin) { selectWire(index); return }
        if (branchFromWire) {
            note("El ramal ya tiene red de origen. Elija un pin libre o pulse Esc.")
            return
        }
        const link=wires[index], a=pole(link[0]), b=pole(link[1])
        if (!a || !b) return
        const distance=p=>Math.hypot(x-p.x,y-p.y)
        commitBranch(pendingPin,distance(a)<=distance(b) ? link[0] : link[1])
    }
    function nameSelectedWire() {
        if (!chosenWire) return
        const pinKey = chosenWire[0], net = nets[pinKey]
        const name = netNameField.text.trim()
        const other = Object.keys(netLabels).find(k => nets[k] !== net &&
                                                    netLabels[k].toUpperCase() === name.toUpperCase())
        if (other || (name && (!/^[a-zA-Z][a-zA-Z0-9_+-]{0,15}$/.test(name) || /^(N[0-9]+|V\+)$/i.test(name)))) {
            netNameField.text = aliases[net] || ""
            invalidEntry = other ? "Otra red ya tiene ese nombre. Para unirlas, dibuje un cable." :
                                   "Use una letra inicial y hasta 16 caracteres: letras, cifras, +, − o _. N1, N2… y V+ están reservados."
            note(invalidEntry,true)
            if (other) aliasConflict={requested:pinKey,occupied:other,name:netLabels[other]}
            return
        }
        invalidEntry = ""
        if ((aliases[net] || "") === name) { netNameField.text = name; return }
        const labels = Object.assign({},netLabels), index = selectedWire
        for (const k of Object.keys(labels)) if (nets[k] === net) delete labels[k]
        if (name) labels[pinKey] = name
        beforeEdit()
        netLabels = labels
        selectedWire = index
        netNameField.text = name
        note(name ? "Nombre de red: " + name + ". No se modificaron los contactos." : "Etiqueta eliminada.")
    }
    function replaceWires(remaining) {
        // A split keeps the name on its anchored side. If the anchor was
        // removed, relocate it to one remaining pin in that original net.
        const labels = {}
        for (const key of Object.keys(netLabels)) {
            if (remaining.some(w => w[0]===key || w[1]===key)) labels[key]=netLabels[key]
            else {
                const kept = remaining.find(w => nets[w[0]] === nets[key])
                if (kept) labels[kept[0]]=netLabels[key]
            }
        }
        wires = remaining
        netLabels = labels
    }
    function removeSelection() {
        finishEntry()
        if (chosenWire) {
            const index = selectedWire
            beforeEdit()
            replaceWires(wires.filter((w,i) => i!==index))
            note("Cable retirado. Con Atrás puede recuperarlo.")
            return
        }
        if (!chosen) return
        const key = selected + "."
        beforeEdit()
        replaceWires(wires.filter(w => !w[0].startsWith(key) && !w[1].startsWith(key)))
        parts = parts.filter(p => p.id !== selected)
        selected = tool = ""
    }
    function syncValue() {
        if (!chosen) return
        field.dirty = limitField.dirty = false
        field.text = Number((chosen.value * (chosen.kind === "C" || chosen.kind === "CP" ? 1e9 : 1)).toPrecision(12)).toString()
        limitField.text = Number((chosen.limitAmps * 1e3).toPrecision(12)).toString()
    }
    // Unitless input uses the unit printed beside the field. An explicit
    // suffix is SI and must have the same dimension; never coerce 5 V to 5 Ω.
    function parseValue(raw, kind, isLimit) {
        const unit = isLimit ? "A" : symbol(kind).unit
        let text = raw.trim().replace(",",".").replace(/ohms?$/i,"Ω")
        if (unit === "β") text = text.startsWith("β") ? text.slice(1).trim() : text.replace(/\s*β$/,"")
        const m = /^(\d+(?:\.\d*)?|\.\d+)(?:[eE]([+-]?\d+))?\s*([pnuµμmkKMG]?)(Ω|ohms?|Hz|H|V|F|A)?$/
                    .exec(text)
        if (!m || (m[4] && m[4] !== unit)) return NaN
        const pow = {p:-12,n:-9,u:-6,"µ":-6,"μ":-6,m:-3,k:3,K:3,M:6,G:9}
        const exponent = m[3] ? pow[m[3]] : m[4] ? 0 : isLimit ? -3 : unit==="F" ? -9 : 0
        return Number(m[1]+"e"+(Number(m[2] || 0)+exponent))
    }
    function setValue(isLimit) {
        if (!chosen || (isLimit && chosen.kind !== "CH1")) return
        const isSource = chosen.kind === "CH1"
        const next = parseValue((isLimit ? limitField : field).text,chosen.kind,isLimit)
        if (!Number.isFinite(next) || (isSource ? (isLimit ? next < .01 || next > 3 : next < 0 || next > 32)
                                                : next <= 0 || (symbol(chosen.kind).unit === "F" && !Number.isFinite(next*1e9)))) {
            syncValue()
            invalidEntry = isSource ? "CH1 admite 0–32 V y de 10 a 3000 mA. Se mantuvo el valor anterior." :
                                      "Valor inválido. Se mantuvo el anterior. Revise la unidad: " + fieldUnit(chosen.kind) + "."
            note(invalidEntry,true)
            return
        }
        invalidEntry = ""
        // Enlazado con la mesa: el valor va a la misma pieza 3D y el dibujo se
        // refresca desde la mesa, así nunca muestran valores distintos.
        if (liveLinked && bench) {
            if (!linkedCurrent) {
                syncValue()
                invalidEntry = "La mesa cambió durante la edición. Revise el valor actualizado y vuelva a intentarlo."
                note(invalidEntry,true)
                liveTimer.restart()
                return
            }
            if (next === (isLimit ? chosen.limitAmps : chosen.value)) { syncValue(); note(""); return }
            if (isSource) {
                const volts = isLimit ? bench.psuVoltage : next, amps = isLimit ? next : bench.psuIlimit
                bench.setPsuParams(bench.psuOn, volts, amps)
                const took = Math.abs(bench.psuVoltage - volts) < 1e-9 && Math.abs(bench.psuIlimit - amps) < 1e-9
                if (!took) { syncValue(); note("La fuente no aceptó el cambio. Revise que esté encendida y sin bloqueo.",true); return }
                (isLimit ? limitField : field).dirty = false
                note("Aplicado en la fuente CH1 de la mesa. Los cambios de la fuente no entran en Deshacer.")
                liveTimer.restart()
                return
            }
            if (bench.selectedCompId !== chosen.id) bench.setSelectedCompId(chosen.id)
            const error = bench.editSchematicNominal(chosen.id, linkedRevision, String(next))
            if (error) { syncValue(); note(error,true); return }
            field.dirty = false
            note("Aplicado en la mesa 3D: " + chosen.id + " = " + formatted(chosen.kind, next) + ".")
            liveTimer.restart()
            return
        }
        if (next !== (isLimit ? chosen.limitAmps : chosen.value))
            change(selectionIndex, isLimit ? {limitAmps:next} : {value:next})
        else { syncValue(); note("") }
    }
    function pin(key) {
        if (!nets[key]) return
        finishEntry()
        invalidate()
        tool = selected = ""
        selectedWire = -1
        if (branchFromWire && key!==pendingPin) {
            commitBranch(key,pendingPin)
            return
        }
        if (!pendingPin || pendingPin === key) {
            pendingPin = pendingPin ? "" : key
            note("")
            return
        }
        const start = pendingPin
        const existing = wires.findIndex(w => (w[0]===start && w[1]===key) ||
                                               (w[0]===key && w[1]===start))
        if (existing < 0 && nets[start] !== nets[key] && aliases[nets[start]] && aliases[nets[key]]) {
            note("Redes con nombres distintos: "+netTitle(start)+" y "+netTitle(key)+". Quite una etiqueta antes de unirlas.",true)
            pendingPin=""
            return
        }
        beforeEdit()
        if (existing >= 0) {
            replaceWires(wires.filter((w,i) => i!==existing))
            note("Cable retirado.")
        } else {
            wires = wires.concat([[start,key]])
            note("Cable conectado. Repita el mismo par de pines para quitarlo.")
        }
    }

    // Una intersección de trazos no crea un nudo. Solo conectan los dos
    // extremos elegidos por el usuario. Las etiquetas son opacas, no huecos.
    function connectivity(components,connections) {
        const groups = {}, labels = {}, keys = []
        for (const p of (components || parts)) {
            for (const side of terminals(p.kind)) {
                const k = p.id+side
                groups[k] = k
                keys.push(k)
            }
        }
        function root(k) {
            while (groups[k] !== k && groups[k] !== undefined) k = groups[k]
            return k
        }
        for (const w of (connections || wires))
            if (groups[w[0]] !== undefined && groups[w[1]] !== undefined)
                groups[root(w[0])] = root(w[1])
        const names = {}
        names[root("CH1.a")] = "V+"
        names[root("CH1.b")] = "0"
        let count = 0
        for (const k of keys) {
            const g = root(k)
            if (!names[g]) names[g] = "N" + (++count)
            labels[k] = names[g]
        }
        return labels
    }
    function documentFromDrawing() {
        const elements = [], pins = []
        for (const p of parts) {
            const source = p.kind === "CH1"
            if (!source)
                elements.push({id:p.id,kind:p.kind,value:p.value})
            for (const terminalKey of terminals(p.kind)) {
                const side = terminalKey.slice(1)
                const terminal = side === "a" ? "PSU_CH1_POS" : "PSU_CH1_NEG"
                pins.push({id:source ? terminal : p.id,pin:source ? "terminal" : side,
                           net:nets[p.id + "." + side]})
            }
        }
        return {elements:elements,pins:pins,source:{volts:supply.value,limitAmps:supply.limitAmps}}
    }
    function fail(reply) {
        const error = reply && reply.errors && reply.errors.length ? reply.errors[0] : reply
        const code = error && error.code
        if (code === "bench_not_empty") {
            note("La mesa está ocupada. Cancele y abra una mesa vacía; no se borró nada.",true)
        } else if (code === "stale_preview") {
            note("El plan venció. Solicite otra vista previa.",true)
        } else if ((code === "route_width" || code === "route_fork") && parts.length<=9 &&
                   parts.every(p => p.kind === "CH1" || p.kind === "R")) {
            // Only offer the alternative after the normal preview has refused a fork.
            offerBranches = true
            note(String(error.message),true)
        } else {
            note(error && error.message ? String(error.message) : "No se pudo validar el montaje.",true)
        }
    }
    function preview(independentR) {
        finishEntry()
        invalidate()
        if (invalidEntry) { note(invalidEntry,true); invalidEntry=""; return }
        pendingPin = tool = ""
        if (drawingOnly.length) {
            const p = drawingOnly[0]
            if (threeLeads(p.kind)) {
                const open = terminals(p.kind).filter(side => openPins.includes(p.id+side))
                const missing = open.length ? " Pin libre: "+p.id+open[0]+" ("+pinout(p.kind)[terminals(p.kind).indexOf(open[0])]+")." : ""
                note(p.id+": el armado automático no admite este transistor."+missing+" Se conserva el dibujo completo.",true)
            } else note(p.id+" ("+symbol(p.kind).name+"): puede dibujarlo y guardarlo. Se admiten CH1, R, C, C ± y el divisor de potenciómetro con R. La mesa no cambió.",true)
            return
        }
        if (!hasSource) { note("Coloque la fuente CH1 y conecte sus dos bornes.",true); return }
        if (pinFindings.length) {
            const first = pinFindings[0]
            // Disconnecting the load can leave both R and W open. Identify
            // the missing cursor explicitly without hiding source shorts.
            const cursor = first.open && pinFindings.find(f => f.open && f.key.endsWith(".c"))
            note((cursor || first).message+" Revise las conexiones con F7.",true)
            return
        }
        const doc = documentFromDrawing()
        if (independentR === true) doc.routing = "independent-r"
        const rev = revision
        const result = bench.previewSchematicBuild(doc)
        if (!result || !result.ok || !result.previewToken) { fail(result); return }
        if (!rev || rev !== revision) { fail({code:"stale_preview"}); return }
        approved = doc
        ticketRevision = rev
        plan = result
        note(independentR === true ? "Ramas R comprobadas. Aplicar arma el circuito con CH1 apagado." :
                                    "Plan comprobado. Aplicar arma el circuito con la salida apagada.")
    }
    function apply() {
        if (!ready) return
        const token = plan.previewToken, doc = approved
        invalidate()
        const result = bench.applySchematicBuild(doc, token)
        if (!result || !result.ok) { fail(result); return }
        projectDetached = false
        builtRevision = revision
        note("Montaje aplicado. CH1 apagado.")
        close()
        revealBoard()
    }
    function revertBuild() {
        if (!canRevert) return
        const old = builtRevision
        invalidate()
        bench.undo()
        if (revision === old) { note("No se pudo deshacer el montaje.", true); return }
        builtRevision = ""
        note("Montaje deshecho. El dibujo se conserva.")
    }

    // The paper is deliberately identical in both themes. Keep each ink
    // legible against it, and retain net labels for monochrome or ambiguity.
    readonly property var netInks: ["#087762","#8750b5","#975318","#1b729d","#ad456d",
                                    "#4a7118","#605eab","#15797b","#a44939","#4c6786"]
    function netColor(node) {
        if (hasSource && nets["CH1.a"] === nets["CH1.b"] && node === nets["CH1.a"]) return "#ae2721"
        if (node === "V+" || node === "0") return node === "V+" ? "#b24224" : "#345aba"
        const index = Number(String(node).slice(1)) || 1
        return netInks[(index-1)%netInks.length]
    }
    function pinPose(obj,side) {
        const turn = obj.part.turn
        const cos = [1,0,-1,0][turn], sin = [0,1,0,-1][turn]
        const {x,y,dx,dy} = localLead(obj.part.kind,side)
        return {x:obj.x+cos*x-sin*y, y:obj.y+sin*x+cos*y,dx:cos*dx-sin*dy,dy:sin*dx+cos*dy}
    }
    function pole(key) {
        const index = parts.findIndex(p => key.startsWith(p.id+"."))
        if (index < 0) return null
        const obj = symbols.itemAt(index)
        if (!obj) return null
        return pinPose(obj,key.slice(-2))
    }
    // Variantes Manhattan: elija el trayecto corto que no atraviesa cuerpos.
    // Si dos redes se cruzan, un pequeño claro evita representar una unión.
    function route(a,b,used,node) {
        function stem(pin) {
            const limit = pin.dx ? (pin.dx>0 ? grid.width-pin.x : pin.x)
                                 : (pin.dy>0 ? grid.height-pin.y : pin.y)
            let reach = Math.max(8, Math.min(16, limit-10))
            const axis=pin.dx ? "x" : "y"
            const line=pin.dx ? pin.y : pin.x
            const direction = pin.dx || pin.dy
            const maxReach = gap => { if (gap > 0) reach=Math.min(reach, Math.max(5,gap)) }
            for (const lane of used) {
                if (lane.net===node) continue
                const parallel=lane.axis===axis
                if (parallel ? Math.abs(lane.line-line)>=7 : (line<lane.lo-7||line>lane.hi+7)) continue
                const near=parallel ? (direction>0 ? lane.lo : lane.hi) : lane.line
                const gap=(near-pin[axis])*direction
                if (gap>0) maxReach(gap-7)
            }
            for (let j=0; j<symbols.count; ++j) {
                const s=symbols.itemAt(j)
                if (!s) continue
                const v=s.part.turn%2!==0
                const half=threeLeads(s.part.kind) ? 56 : pin.dx ? (v ? 54 : 30) : (v ? 64 : 54)
                if (Math.abs(line-s[pin.dx ? "y":"x"])>=half) continue
                const pad=threeLeads(s.part.kind) ? 56 : pin.dx ? (v ? (direction>0?36:64) : 54) : (v?54:30)
                maxReach((s[axis]-pin[axis])*direction-pad-1)
            }
            return {x:pin.x+pin.dx*reach, y:pin.y+pin.dy*reach}
        }
        const p = stem(a), q = stem(b)
        let best = null, bestScore = Infinity
        const boxes = [], xs = [p.x,q.x,(p.x+q.x)/2], ys = [p.y,q.y,(p.y+q.y)/2]
        for (let i = 0; i < symbols.count; ++i) {
            const s = symbols.itemAt(i)
            if (!s) continue
            const multi=threeLeads(s.part.kind)
            const w = multi ? 56 : s.part.turn%2 ? 36 : 54, h = multi ? 56 : s.part.turn%2 ? 54 : 30
            const right=multi ? 56 : s.part.turn%2 ? 64 : w
            boxes.push({l:s.x-w,r:s.x+right,t:s.y-h,b:s.y+h})
            // Reserve la etiqueta horizontal de cada pin ajeno (hasta 28 px)
            // y la mitad del grosor del trazo; no dibuje un nudo donde no lo hay.
            for (const side of terminals(s.part.kind)) {
                const pin=pinPose(s,side)
                const px=pin.x, py=pin.y
                if ((px===a.x && py===a.y) || (px===b.x && py===b.y)) continue
                boxes.push({l:px-16,r:px+16,t:py-12,b:py+12})
            }
            for (const x of [s.x-w-10,s.x+right+10]) if (!xs.includes(x)) xs.push(x)
            for (const y of [s.y-h-10,s.y+h+10]) if (!ys.includes(y)) ys.push(y)
        }
        // Más de dos conductores alrededor de una fila necesitan carriles
        // adicionales; un candidato por cada lado del tramo ya ocupado.
        for (const lane of used) {
            if (lane.net===node) continue
            const options=lane.axis==="x" ? ys : xs
            for (const shift of [-12,12])
                if (!options.includes(lane.line+shift)) options.push(lane.line+shift)
        }
        // Many candidate bends use the same lane. Index obstacles once
        // per lane, retaining their original order for deterministic ties.
        const horizontal = {}, vertical = {}
        function obstacles(axis,line) {
            const cache = axis==="x" ? horizontal : vertical
            if (!cache[line]) cache[line] = {
                lanes: used.filter(lane => lane.net!==node && lane.axis===axis && Math.abs(line-lane.line)<7),
                boxes: boxes.filter(r => axis==="x" ? line>r.t && line<r.b : line>r.l && line<r.r)
            }
            return cache[line]
        }
        function score(path) {
            let length = 0, direction = a.dx ? "x" : "y"
            for (let i=1;i<path.length;++i) {
                const u=path[i-1], v=path[i]
                if (u.x < 1 || u.y < 1 || u.x >= grid.width || u.y >= grid.height) return
                if (u.x===v.x && u.y===v.y) continue
                const next = u.x!==v.x ? "x" : "y"
                if (direction !== next) length += 4
                direction = next
                length += Math.abs(u.x-v.x) + Math.abs(u.y-v.y)
                if (length >= bestScore) return
                // Un cruce perpendicular no es un nudo. No comparta ni
                // el codo de otra red: su halo ocupa 7 píxeles.
                const line = next==="x" ? u.y : u.x
                const lo = Math.min(u[next],v[next]), hi = Math.max(u[next],v[next])
                const near=obstacles(next,line)
                for (const lane of near.lanes) {
                    const overlap = Math.min(hi,lane.hi) - Math.max(lo,lane.lo)
                    if (overlap > -7) length += 1500 + Math.max(0,overlap)
                    if (length >= bestScore) return
                }
                for (const box of near.boxes) {
                    if (next==="x" ? hi>box.l && lo<box.r : hi>box.t && lo<box.b) {
                        length += 10000
                        if (length >= bestScore) return
                    }
                }
            }
            if (direction !== (b.dx ? "x" : "y")) length += 4
            if (length < bestScore) { best = path; bestScore = length }
        }
        for (const x of xs) score([p,{x:x,y:p.y},{x:x,y:q.y},q])
        for (const y of ys) score([p,{x:p.x,y:y},{x:q.x,y:y},q])
        // Con muchos símbolos pruebe un codo extra por el medio o junto
        // a las salidas sin multiplicar todos los carriles. Así la diagonal
        // de un puente no borra el retorno donde dos líneas se superponen.
        if (bestScore >= 1500 && symbols.count > 5) {
            for (const x of [(p.x+q.x)/2,p.x-12,p.x+12,q.x-12,q.x+12]) {
                for (const y of ys)
                    score([p, {x:p.x,y:y}, {x:x,y:y}, {x:x,y:q.y}, q])
                if (bestScore < 1500) break
            }
            for (const y of [(p.y+q.y)/2,p.y-12,p.y+12,q.y-12,q.y+12]) {
                for (const x of xs)
                    score([p, {x:x,y:p.y}, {x:x,y:y}, {x:q.x,y:y}, q])
                if (bestScore < 1500) break
            }
        }
        // Un puente girado en una ventana estrecha puede agotar los codos
        // rápidos. Sólo entonces se exploran pasillos hasta el siguiente giro.
        // No se añaden enlaces; cruzar otra red en ángulo recto sigue siendo legal.
        if (bestScore >= 1500 && symbols.count === 6 && used.length <= 64) {
            const xx=[p.x,q.x,2,grid.width-2], yy=[p.y,q.y,2,grid.height-2]
            const rows=boxes.slice(), columns=[]
            for (const box of boxes) {
                xx.push(box.l,box.r)
                yy.push(box.t,box.b)
                columns.push({l:box.t,r:box.b,t:box.l,b:box.r})
            }
            for (const lane of used) {
                if (lane.net === node) continue
                const horiz=lane.axis === "x"
                const offset=horiz ? yy : xx, along=horiz ? xx : yy
                offset.push(lane.line-7,lane.line+7)
                along.push(lane.lo-7,lane.hi+7)
                const blocks=horiz ? rows : columns
                blocks.push({l:lane.lo-7,r:lane.hi+7,t:lane.line-7,b:lane.line+7})
            }
            const axis=(values,end,max) => values.filter((v,i)=>v>=2 && v<=max-2 && values.indexOf(v)===i)
                .sort((a,b)=>Math.abs(a-end)-Math.abs(b-end))
            const xv=axis(xx,q.x,grid.width), yv=axis(yy,q.y,grid.height)
            // Límite tanto de memoria como de exploración por trazo.
            const cap=1200, seen={}
            const queue=[{x:p.x,y:p.y,h:false,k:xv.indexOf(p.x),prev:null},
                         {x:p.x,y:p.y,h:true,k:yv.indexOf(p.y),prev:null}]
            for (let j=0; j<queue.length && bestScore>=1500; ++j) {
                const start=queue[j], h=start.h
                const coord=h ? start.x : start.y, row=h ? start.y : start.x
                let lo=2, hi=(h ? grid.width : grid.height)-2
                for (const box of (h ? rows : columns)) {
                    if (row<=box.t || row>=box.b) continue
                    if (coord>=box.r) lo=Math.max(lo,box.r)
                    else if (coord<=box.l) hi=Math.min(hi,box.l)
                    else { lo=hi=coord; break }
                }
                const options=h ? xv : yv
                for (let k=0; k<options.length; ++k) {
                    const v=options[k]
                    if (v===coord || v<lo || v>hi) continue
                    const x=h ? v : row, y=h ? row : v
                    if (x===q.x || y===q.y) {
                        const path=[q,{x:x,y:y}]
                        for (let at=start; at; at=at.prev) path.push({x:at.x,y:at.y})
                        score(path.reverse())
                        if (bestScore<1500) break
                    }
                    // Alternar ejes. Un punto admite una visita por dirección.
                    const key=h ? 2*(k+start.k*xv.length) : 2*(start.k+k*xv.length)+1
                    if (seen[key] || queue.length>=cap) continue
                    seen[key]=true
                    queue.push({x:x,y:y,h:!h,k:k,prev:start})
                }
            }
        }
        // Busque un segundo codo también en los divisores con una rama
        // paralela. Con muchos símbolos, evite el producto cartesiano.
        if (bestScore >= 1500 && symbols.count<=5) {
            xs.push(2,grid.width-2)
            ys.push(2,grid.height-2)
            for (const x of xs) for (const y of ys) {
                score([p, {x:x,y:p.y}, {x:x,y:y}, {x:q.x,y:y}, q])
                score([p, {x:p.x,y:y}, {x:x,y:y}, {x:x,y:q.y}, q])
            }
        }
        // Elimine el retorno sobre el último segmento: no dibuje una falsa
        // derivación si el desvío vuelve a pasar sobre la salida de un pin.
        const path = []
        for (const tip of [a].concat(best || [p,{x:q.x,y:p.y},q]).concat([b])) {
            const n = path.length, last = path[n-1], prior = path[n-2]
            if (last && last.x === tip.x && last.y === tip.y) continue
            if (prior && ((tip.x===last.x && last.x===prior.x)
                       || (tip.y===last.y && last.y===prior.y))) path.pop()
            path.push(tip)
        }
        for (let k=1;k<path.length;++k) {
            const u=path[k-1], v=path[k]
            if (u.x===v.x && u.y===v.y) continue
            const axis = u.x!==v.x ? "x" : "y"
            used.push({net:node, axis:axis, line:axis==="x"?u.y:u.x,
                       lo:Math.min(u[axis],v[axis]), hi:Math.max(u[axis],v[axis])})
        }
        return path
    }
    // A painted dot never changes connectivity. Find the first split of
    // two Manhattan routes that already share an exact terminal in wires.
    // The shorter run can end inside the other, so compare directions, not
    // point count or an incidental geometric crossing.
    function firstFork(a,b) {
        if (!a.length || !b.length || a[0].x!==b[0].x || a[0].y!==b[0].y) return null
        let i=1, j=1, x=a[0].x, y=a[0].y, back=null
        while (i<a.length && j<b.length) {
            const ax=a[i].x-x, ay=a[i].y-y, bx=b[j].x-x, by=b[j].y-y
            const la=Math.abs(ax)+Math.abs(ay), lb=Math.abs(bx)+Math.abs(by)
            if (!la || !lb) {
                if (!la) ++i
                if (!lb) ++j
                continue
            }
            if ((ax && ay) || (bx && by)) return null
            const adx=Math.sign(ax), ady=Math.sign(ay), bdx=Math.sign(bx), bdy=Math.sign(by)
            if (adx!==bdx || ady!==bdy) {
                if (!back || (back.dx===adx && back.dy===ady) || (back.dx===bdx && back.dy===bdy))
                    return null
                return {x:x,y:y,arms:[back,{dx:adx,dy:ady,n:la},{dx:bdx,dy:bdy,n:lb}]}
            }
            const n=Math.min(la,lb)
            const end=la<=lb ? a[i] : b[j]
            x=end.x; y=end.y
            back={dx:-adx,dy:-ady,n:n+(back && back.dx===-adx && back.dy===-ady ? back.n : 0)}
        }
        return null
    }
    function visibleJunctions(routes, links, netByPin) {
        const degree=Object.create(null), terminal=Object.create(null), segments=[]
        for (const [a,b] of links) {
            degree[a]=(degree[a] || 0)+1
            degree[b]=(degree[b] || 0)+1
        }
        if (!Object.values(degree).some(count=>count>1)) return []
        for (let i=0;i<links.length;++i) {
            const path=routes[i]
            if (!path || path.length<2) continue
            const [a,b]=links[i], net=netByPin[a]
            if (!net || net!==netByPin[b]) continue
            if (degree[a]>1) {
                if (!terminal[a]) terminal[a]=[]
                terminal[a].push(path)
            }
            if (degree[b]>1) {
                if (!terminal[b]) terminal[b]=[]
                terminal[b].push(path.slice().reverse())
            }
            for (let j=1;j<path.length;++j) {
                const u=path[j-1],v=path[j]
                segments.push({net:net,x0:Math.min(u.x,v.x),x1:Math.max(u.x,v.x),
                              y0:Math.min(u.y,v.y),y1:Math.max(u.y,v.y)})
            }
        }
        const joins=Object.create(null)
        for (const key of Object.keys(terminal)) {
            const group=terminal[key],net=netByPin[key]
            for (let i=0;i<group.length;++i) for (let j=i+1;j<group.length;++j) {
                const fork=firstFork(group[i],group[j])
                if (!fork) continue
                const id=net+":"+fork.x+":"+fork.y
                let join=joins[id]
                if (!join) {
                    // If the repair stroke could cover an unrelated trace at
                    // this crowded bend, keep the unambiguous crossover and
                    // visibly equal net labels rather than add a false dot.
                    const nearOther=segments.some(s => s.net!==net &&
                        Math.hypot(Math.max(s.x0-fork.x,fork.x-s.x1,0),Math.max(s.y0-fork.y,fork.y-s.y1,0))<=8)
                    join=joins[id]={x:fork.x,y:fork.y,net:net,pin:key,suppressed:nearOther,arms:[]}
                }
                for (const arm of fork.arms) {
                    const same=join.arms.find(r=>r.dx===arm.dx && r.dy===arm.dy)
                    if (same) same.n=Math.max(same.n,arm.n)
                    else join.arms.push(arm)
                }
            }
        }
        return Object.values(joins).filter(j=>!j.suppressed)
    }
    function mountingContact(pin) {
        const raw = String(pin)
        if (raw === "PSU_CH1_POS") return "CH1 +"
        if (raw === "PSU_CH1_NEG") return "CH1 −"
        if (!raw.startsWith("H:") || !bench || typeof bench.holeLabel !== "function") return raw
        // Display the board's printed 1-based address next to the unchanged
        // backend key. Strip II must not be mistaken for the first strip.
        const address = String(bench.holeLabel(raw)).toUpperCase()
        return address+" ("+raw+")"
    }
    function detailLines() {
        if (!ready) return ""
        const out = []
        if (typeof plan.summary === "string" && plan.summary.length) out.push(plan.summary + "\n")
        if (parts.some(p => p.kind === "POT")) out.push("Cursor W (c) al 50 % · R de W a CH1−")
        const placements = plan.assignments || []
        const jumps = plan.jumpers || []
        for (const a of placements)
            out.push(a.id+"."+a.pin+"  →  "+mountingContact(a.hole))
        for (const j of jumps)
            out.push(mountingContact(j.from)+"  →  "+mountingContact(j.to))
        return out.join("\n")
    }
    // Render the same electrical symbol in the picker, placement ghost and
    // document. Two-pin paths run from a (-50,0) to b (+50,0). For Q
    // devices the three local tips are defined by pinPose: C/D, B/G, E/S.
    component Mark: Canvas {
        required property string kind
        property bool vertical: false
        property color stroke: ed.symbolInk
        readonly property bool multi:ed.threeLeads(kind)
        width:104; height:multi ? 104 : 38
        onVerticalChanged: requestPaint()
        onKindChanged: requestPaint()
        onStrokeChanged: requestPaint()
        onPaint: {
            const ctx = getContext("2d")
            ctx.clearRect(0,0,width,height)
            ctx.save()
            ctx.translate(width/2,height/2)
            ctx.scale(width/104,height/(multi ? 104 : 38))
            ctx.lineWidth = width<90 ? 2.4 : 1.65
            ctx.strokeStyle = stroke
            ctx.lineCap = ctx.lineJoin = "round"
            ctx.beginPath()
            function line(x1,y1,x2,y2) { ctx.moveTo(x1,y1); ctx.lineTo(x2,y2) }
            function leads(a,b) { line(-50,0,a,0); line(b,0,50,0) }
            function plus(x,y) { line(x-3.5,y,x+3.5,y); line(x,y-3.5,x,y+3.5) }
            function arrow(x,y,dir) {
                line(x-6*dir,y+6,x,y); line(x-4*dir,y,x,y); line(x,y,x,y+4)
            }
            if (kind === "POT") {
                leads(-22,22)
                ctx.moveTo(-22,0)
                for (let i=0;i<6;++i) ctx.lineTo(-18.3333+i*7.3333,i%2 ? 8 : -8)
                ctx.lineTo(22,0)
                line(0,50,0,10); line(0,10,-5,16); line(0,10,5,16)
            } else if (multi) {
                line(12,-50,12,-15); line(12,15,12,50)
                if (ed.bipolar(kind)) {
                    line(-50,0,-8,0)
                    line(-8,-14,-8,14)
                    line(-8,-6,12,-15); line(-8,6,12,15)
                    if (kind==="BJT_NPN") {
                        line(9,14,1,14); line(9,14,4,8)
                    } else {
                        line(-5,7,3,7); line(-5,7,0,13)
                    }
                } else {
                    line(-50,0,-11,0); line(-11,-15,-11,15)
                    for (const y of [-12,0,12]) line(-5,y-4,-5,y+4)
                    line(-5,-12,12,-12); line(12,-15,12,-12)
                    line(-5,12,12,12); line(12,0,12,15)
                    line(-5,0,12,0)
                    if (kind==="NMOS") { line(-2,0,4,-4); line(-2,0,4,4) }
                    else { line(10,0,4,-4); line(10,0,4,4) }
                }
            } else if (kind === "CH1") {
                leads(-15,15)
                ctx.moveTo(15,0); ctx.arc(0,0,15,0,2*Math.PI)
                plus(-6.5,0)
                if (vertical) line(7,-3,7,3)
                else line(4,0,10,0)
            } else if (kind === "R" || kind === "NTC" || kind === "LDR") {
                leads(-22,22)
                ctx.moveTo(-22,0)
                for (let i=0;i<6;++i) ctx.lineTo(-18.3333+i*7.3333,i%2 ? 8 : -8)
                ctx.lineTo(22,0)
                if (kind === "NTC") { line(-20,14,-12,14); line(-12,14,14,-14) }
                if (kind === "LDR") {
                    // Light arrows point inward, unlike the LED.
                    for (const x of [-14,-4]) {
                        line(x-6,-17,x,-11); line(x-4,-11,x,-11); line(x,-15,x,-11)
                    }
                }
            } else if (kind === "C" || kind === "CP") {
                leads(-5,5); line(-5,-14,-5,14)
                if (kind === "CP") {
                    ctx.moveTo(10,-14); ctx.quadraticCurveTo(0,0,10,14); plus(-18,-9)
                } else line(5,-14,5,14)
            } else if (kind === "L") {
                leads(-24,24)
                ctx.moveTo(-24,0)
                for(let j=0;j<4;++j) ctx.arc(-18+j*12,0,6,Math.PI,2*Math.PI)
            } else if (ed.diode(kind)) {
                leads(-11,10)
                ctx.moveTo(-11,-12); ctx.lineTo(10,0); ctx.lineTo(-11,12); ctx.closePath()
                line(10,-12,10,12)
                if (kind === "LED") { arrow(22,-16,1); arrow(31,-11,1) }
                if (kind === "ZENER") { line(10,-12,4,-16); line(10,12,16,16) }
                if (kind === "SCHOTTKY") {
                    line(10,-12,4,-12); line(4,-12,4,-8)
                    line(10,12,16,12); line(16,12,16,8)
                }
            } else if (kind === "BATTERY") {
                leads(-12,12)
                for (const x of [-12,4]) { line(x,-14,x,14); line(x+8,-8,x+8,8) }
                plus(-23,-9)
            } else if (kind === "XTAL") {
                leads(-13,13); line(-13,-12,-13,12); line(13,-12,13,12)
                ctx.rect(-7,-15,14,30)
            } else if (kind === "FUSE") {
                leads(0,0); ctx.rect(-20,-8,40,16)
            }
            ctx.stroke()
            ctx.restore()
        }
    }
    function filterSymbols(query) {
        const normalize = str => str.toLowerCase().normalize("NFD").replace(/[\u0300-\u036f]/g,"")
        const words = normalize(query.trim()).split(/\s+/)
        return symbolPalette.filter(s => {
            const text = normalize(s.name+" "+s.id+" "+s.unit+" "+s.hint+" "+(s.keys || ""))
            return words.every(word => text.indexOf(word)>=0)
        })
    }
    Popup {
        id: review
        objectName:"edReviewPanel"
        font.family:ed.font.family
        parent:Overlay.overlay
        anchors.centerIn:parent
        width:Math.min(454,ed.width-20); height:Math.min(392,ed.height-20)
        modal:true; focus:true; padding:14
        closePolicy:Popup.CloseOnEscape
        background:Rectangle {color:ed.bgPanel; border.color:ed.borderOuter; radius:12}
        property Item opener:null
        property var destination:null
        function start() {
            if (!ed.canReview || visible) return
            opener=grid.Window.window ? grid.Window.window.activeFocusItem : null
            destination=null
            open()
        }
        function choose(index) {
            if (index<0 || index>=ed.pinFindings.length) return
            destination=ed.pinFindings[index]
            close()
        }
        onOpened: {
            const last=ed.pinFindings.findIndex(r=>r.key===ed.reviewPin)
            if (ed.pinFindings.length) {
                results.forceLayout()
                results.currentIndex=Math.max(0,last)
                results.positionViewAtIndex(results.currentIndex,ListView.Contain)
                results.forceActiveFocus(Qt.TabFocusReason)
            } else closeReview.forceActiveFocus(Qt.TabFocusReason)
        }
        onClosed: {
            const row=destination
            destination=null
            // A restored project could have replaced the sheet mid-review.
            if (row && ed.opened && ed.canReview && ed.pinFindings.includes(row) && ed.revealTerminal(row.key)) {
                // Focusing an ERC terminal is navigation, not a component
                // selection. Arrow keys and Delete must not edit the old symbol.
                ed.selected=""
                ed.selectedWire=-1
                ed.searchMark=row.open ? "" : row.key
                if (row.open) ed.inspectedOpenPin=row.key
                ed.note(row.key+" · "+row.title+". "+(row.open ? "Intro para conectar." :
                        row.detail+". Revise los cables resaltados."),true)
                ed.reviewPin=row.key
            } else if (ed.opened) {
                if (opener && opener.visible && opener.enabled) opener.forceActiveFocus(Qt.TabFocusReason)
                else grid.forceActiveFocus()
            }
            opener=null
        }
        contentItem:ColumnLayout {
            spacing:8
            RowLayout {
                Layout.fillWidth:true
                Caption {text:"Revisar conexiones"; font.pixelSize:17; font.bold:true; color:ed.ink; Layout.fillWidth:true}
                Caption {text:results.count===1 ? "1 pin" : results.count+" pines"}
            }
            Caption {
                Layout.fillWidth:true; wrapMode:Text.WordWrap
                text:"Pines sin cable, corto en CH1 y puentes en R, C y C ±. No verifica límites eléctricos ni el montaje 3D."
            }
            ListView {
                id:results
                objectName:"edReviewResults"
                Layout.fillWidth:true; Layout.fillHeight:true
                implicitHeight:220; cacheBuffer:600; displayMarginEnd:600
                model:ed.pinFindings
                clip:true; spacing:4; keyNavigationEnabled:true
                activeFocusOnTab:count>0
                Accessible.name:"Pines por revisar"
                Keys.onSpacePressed:review.choose(currentIndex)
                Keys.onReturnPressed:review.choose(currentIndex)
                Keys.onEnterPressed:review.choose(currentIndex)
                ScrollBar.vertical:ScrollBar {}
                delegate:Button {
                    id: finding
                    required property var modelData
                    required property int index
                    objectName:"edReviewPin_"+modelData.key.replace(".","_")
                    width:ListView.view.width-12; height:54
                    focusPolicy:Qt.NoFocus
                    text:modelData.key+" · "+modelData.title+" · "+modelData.detail
                    Accessible.name:"Ir a "+text
                    onClicked:review.choose(index)
                    contentItem:RowLayout {
                        spacing:12
                        Caption {
                            Layout.preferredWidth:72; leftPadding:6
                            text:finding.modelData.key; color:ed.ink; font.bold:true
                        }
                        ColumnLayout {
                            Layout.fillWidth:true; spacing:2
                            Caption {text:finding.modelData.title; font.bold:true; color:ed.hot; Layout.fillWidth:true}
                            Caption {text:finding.modelData.detail; Layout.fillWidth:true}
                        }
                        Caption {text:"›"; font.pixelSize:23; color:ed.accent; rightPadding:5}
                    }
                    background:Rectangle {
                        radius:6
                        color:finding.hovered || finding.down ? ed.btnHover : ed.bgInput
                        border.width:results.currentIndex===finding.index && results.activeFocus ? 2 : 1
                        border.color:results.currentIndex===finding.index ? ed.accent : ed.borderOuter
                    }
                }
                Caption {
                    objectName:"edReviewEmpty"
                    visible:!results.count
                    anchors.centerIn:parent; width:parent.width-20
                    text:"Sin hallazgos en estas reglas."
                    color:ed.ink; horizontalAlignment:Text.AlignHCenter
                }
            }
            RowLayout {
                Layout.fillWidth:true
                Caption {text:results.count ? "↑ ↓ Elegir   ·   Intro Ir al pin" : ""; Layout.fillWidth:true}
                Act {id:closeReview; objectName:"edReviewClose"; text:"Cerrar"; onClicked:review.close()}
            }
        }
    }
    Popup {
        id: networkSearch
        objectName:"edNetSearch"
        parent:Overlay.overlay
        anchors.centerIn:parent
        width:Math.min(430,ed.width-20); height:Math.min(330,ed.height-20)
        modal:true; focus:true; padding:12
        closePolicy:Popup.CloseOnEscape
        background:Rectangle { color:ed.bgPanel; border.color:ed.borderOuter; radius:12 }
        property string destination:""
        property Item opener:null
        property bool pins:false
        property bool sendToBoard:false
        property string openedRevision:""
        readonly property bool expired:pins && !!openedRevision && openedRevision!==ed.revision
        readonly property string currentPin: {
            const i=netResults.currentIndex, rows=netResults.model
            return pins && rows && i>=0 && i<rows.length ? rows[i].members[0] : ""
        }
        function start(pinMode) {
            if (visible || !(pinMode ? ed.canSearchPins : ed.canSearchNetworks)) return
            pins=!!pinMode
            sendToBoard=false
            openedRevision=ed.liveLinked ? ed.linkedRevision : ""
            destination=""
            opener=grid.Window.window ? grid.Window.window.activeFocusItem : null
            open()
        }
        function choose(index, trace) {
            const rows=netResults.model
            if (index<0 || index>=rows.length) return
            const row=rows[index]
            sendToBoard=trace===true
            destination=row.members.find(pin=>pin.toLowerCase()===netQuery.text.trim().toLowerCase()) || row.members[0]
            close()
        }
        function resetResults() {
            ed.searchMark=""
            ed.aliasConflict=null
            destination=""
            netResults.currentIndex=0
        }
        Connections {
            target:ed
            function onPartsChanged(){ networkSearch.resetResults() }
            function onWiresChanged(){ networkSearch.resetResults() }
            function onNetLabelsChanged(){ networkSearch.resetResults() }
        }
        onOpened:{netQuery.clear(); netResults.currentIndex=0; netQuery.forceActiveFocus()}
        onClosed:{
            const key=destination
            destination=""
            if (key && ed.opened && sendToBoard) {
                opener=null
                sendToBoard=false
                ed.tracePin(key,openedRevision)
                return
            }
            if (key && ed.opened && (pins ? ed.canSearchPins : ed.canSearchNetworks) &&
                ed.revealTerminal(key)) {
                // Navigation never edits the prior symbol or commits a cable.
                ed.selected=""
                ed.selectedWire=-1
                const connected=ed.wires.some(w=>w.includes(key))
                ed.searchMark=connected ? key : ""
                const contact=ed.liveContact(ed.parts.find(p=>p.id===key.slice(0,-2)),key.slice(-2))
                ed.note(key+" · "+(connected ? "Red "+ed.netTitle(key) : "Sin cable")+
                        (contact ? " · "+contact : "")+
                        (ed.pendingPin ? " · Desde "+ed.pendingPin+". Intro para confirmar; Esc cancela." :
                         ". Intro para cablear. E para editar la pieza."+(ed.canTracePin(key) ? " F8 para ver en placa." : "")))
            } else if (opener && opener.visible) opener.forceActiveFocus(Qt.TabFocusReason)
            else grid.forceActiveFocus()
            opener=null
        }
        contentItem:ColumnLayout {
            spacing:6
            Keys.onPressed: event => {
                if (event.key!==Qt.Key_F8 || event.modifiers!==Qt.NoModifier || !traceButton.visible) return
                event.accepted=true
                if (traceButton.enabled && !event.isAutoRepeat) networkSearch.choose(netResults.currentIndex,true)
            }
            RowLayout {
                Layout.fillWidth:true
                Caption {text:networkSearch.pins ? "Localizar pin" : "Buscar red"; color:ed.ink; font.bold:true; Layout.fillWidth:true}
                Act {
                    id:traceButton
                    objectName:"edTracePin"
                    visible:networkSearch.pins && !!networkSearch.openedRevision && !ed.pendingPin
                    enabled:visible && !networkSearch.expired && ed.canTracePin(networkSearch.currentPin)
                    text:"Ver en placa · F8"
                    Accessible.name:"Rastrear "+networkSearch.currentPin+" en la protoboard (F8)"
                    ToolTip.visible:hovered
                    ToolTip.text:enabled ? Accessible.name : "Elija una patilla física del montaje actual"
                    onClicked:networkSearch.choose(netResults.currentIndex,true)
                }
            }
            TextField {
                id:netQuery
                objectName:"edNetQuery"
                Layout.fillWidth:true; implicitHeight:34
                color:ed.ink; placeholderTextColor:ed.quiet
                placeholderText:networkSearch.pins ? "Pin, función, red o contacto · R2.a" : "Nombre o patilla · R2.a"
                Accessible.name:networkSearch.pins ? "Localizar pin por nombre, función, red o contacto" :
                                                   "Buscar red por nombre o patilla"
                Accessible.description:"Flechas para recorrer. Intro enfoca; no cambia el cableado."
                background:Rectangle {color:ed.bgInput; border.color:netQuery.activeFocus ? ed.accent : ed.borderOuter; border.width:netQuery.activeFocus ? 2 : 1; radius:5}
                onTextChanged:netResults.currentIndex=0
                Keys.onDownPressed:netResults.incrementCurrentIndex()
                Keys.onUpPressed:netResults.decrementCurrentIndex()
                onAccepted:networkSearch.choose(netResults.currentIndex)
            }
            Caption { text:networkSearch.expired ? "La mesa cambió. Abra el localizador otra vez para rastrear." :
                           netResults.count ? netResults.count+(networkSearch.pins ? " pines" : " redes")+" · Intro para localizar" :
                                           "No hay coincidencias"; Layout.fillWidth:true }
            ListView {
                id:netResults
                objectName:"edNetResults"
                Layout.fillWidth:true; Layout.fillHeight:true
                model:!networkSearch.visible ? [] : networkSearch.pins ? ed.pinSearchRows(netQuery.text) : ed.netSearchRows(netQuery.text)
                activeFocusOnTab: count>0
                Accessible.name:networkSearch.pins ? "Pines y contactos" : "Redes y extremos"
                Keys.onReturnPressed:networkSearch.choose(currentIndex)
                Keys.onEnterPressed:networkSearch.choose(currentIndex)
                Keys.onSpacePressed:networkSearch.choose(currentIndex)
                clip:true; spacing:4
                ScrollBar.vertical:ScrollBar {}
                delegate:Button {
                    id:netResultRow
                    required property var modelData
                    required property int index
                    width:ListView.view.width; height:42
                    objectName:"edNetResult_"+index
                    text:networkSearch.pins ? modelData.title : modelData.title+" · "+modelData.members.join(", ")
                    focusPolicy:Qt.NoFocus
                    Accessible.name:text
                    Accessible.selected:index===netResults.currentIndex
                    contentItem:Caption {text:netResultRow.text; color:ed.ink; verticalAlignment:Text.AlignVCenter}
                    background:Rectangle {
                        radius:6; color:netResultRow.index===netResults.currentIndex ? ed.btnActive : ed.bgInput
                        border.width:netResultRow.index===netResults.currentIndex ? 2 : 1
                        border.color:netResultRow.index===netResults.currentIndex ? ed.accent : ed.borderOuter
                    }
                    onClicked:networkSearch.choose(index)
                }
            }
        }
    }
    Popup {
        id: library
        objectName: "edLibraryPanel"
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(468,ed.width-20)
        height: Math.min(490,ed.height-20)
        padding: ed.compact ? 12 : 18
        modal:true; focus:true
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
        background: Rectangle { color:ed.bgPanel; border.color:ed.borderOuter; radius:12 }
        onOpened: { query.clear(); symbolList.currentIndex=0; query.forceActiveFocus() }
        function pick(kind) {
            if (kind==="CH1" && ed.hasSource) return
            close()
            ed.pickSymbol(kind)
        }
        contentItem: ColumnLayout {
            spacing:8
            RowLayout {
                Layout.fillWidth:true
                Caption { text:"Biblioteca de símbolos"; color:ed.ink; font.pixelSize:18; font.bold:true; Layout.fillWidth:true }
                Act { text:"Cerrar"; objectName:"edLibraryClose"; onClicked:library.close() }
            }
            TextField {
                id:query
                objectName:"edLibrarySearch"
                Accessible.name:"Buscar símbolo por nombre, código o unidad"
                placeholderText:"Buscar por nombre, código o unidad"
                placeholderTextColor:ed.quiet; color:ed.ink
                Layout.fillWidth:true; implicitHeight:38
                selectByMouse:true; font.pixelSize:14
                background: Rectangle { color:ed.bgInput; radius:6; border.color:query.activeFocus ? ed.accent : ed.borderOuter }
                onTextChanged: symbolList.currentIndex = 0
                Keys.onDownPressed: symbolList.incrementCurrentIndex()
                Keys.onUpPressed: symbolList.decrementCurrentIndex()
                onAccepted: if (symbolList.currentIndex>=0 && symbolList.currentIndex<symbolList.count)
                                library.pick(symbolList.model[symbolList.currentIndex].id)
            }
            ListView {
                id:symbolList
                objectName:"edSymbolList"
                Layout.fillWidth:true; Layout.fillHeight:true
                clip:true; spacing:3; boundsBehavior:Flickable.StopAtBounds
                model:ed.filterSymbols(query.text)
                ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
                delegate: ItemDelegate {
                    id:row
                    required property var modelData
                    required property int index
                    objectName:"edChoose_"+modelData.id
                    width:symbolList.width-12; height:52
                    enabled: modelData.id!=="CH1" || !ed.hasSource
                    readonly property bool current: row.ListView.isCurrentItem
                    readonly property string scope: !enabled ? "Ya en la hoja" :
                                                     modelData.id === "POT" ? "Divisor + R" :
                                                     ed.assemblable(modelData.id) ? "2D + armado" : ed.pcbAvailable ? "2D + PCB" : "Dibujo 2D"
                    Accessible.name: modelData.name+" · "+scope
                    onClicked: library.pick(modelData.id)
                    Keys.onReturnPressed: library.pick(modelData.id)
                    Keys.onEnterPressed: library.pick(modelData.id)
                    background: Rectangle {
                        radius:6
                        color:row.current ? ed.btnActive : row.hovered ? ed.btnHover : "transparent"
                        border.color:row.visualFocus || row.current ? ed.accent : "transparent"
                    }
                    contentItem: RowLayout {
                        spacing:10
                        Item {
                            Layout.preferredWidth:63; Layout.preferredHeight:44
                            Mark {
                                anchors.centerIn:parent
                                kind:row.modelData.id; stroke:ed.ink
                                width:multi ? 44 : 63; height:multi ? 44 : 25
                            }
                        }
                        ColumnLayout {
                            spacing:2; Layout.fillWidth:true
                            Caption { text:row.modelData.name; color:ed.ink; font.bold:true; Layout.fillWidth:true }
                            Caption { text:row.modelData.hint; Layout.fillWidth:true; font.pixelSize:12 }
                        }
                        Caption { text:row.scope; color:ed.assemblable(row.modelData.id) && row.enabled ? ed.accent : ed.quiet; font.pixelSize:12 }
                    }
                }
                Caption {
                    visible:!symbolList.count
                    anchors.centerIn:parent; width:parent.width-16
                    text:"Sin coincidencias. Pruebe con LED, bobina o R."
                    horizontalAlignment:Text.AlignHCenter; wrapMode:Text.WordWrap
                }
            }
            Caption { Layout.fillWidth:true; text:"↑ ↓ para elegir   ·   Intro para colocar   ·   Esc para salir" }
        }
    }
    component Act: Button {
        id: act
        property bool active: false
        property bool primary: false
        implicitHeight: ed.compact ? 28 : primary ? 36 : 34
        Accessible.name: text
        focusPolicy: Qt.StrongFocus
        implicitWidth: Math.max(28,contentItem.implicitWidth + (ed.compact ? ed.tight ? 10 : 15 : 22))
        horizontalPadding: ed.compact ? ed.tight ? 4 : 7 : 10
        verticalPadding: 0
        contentItem: Text {
            text: act.text; font.family:ed.font.family; font.pixelSize: ed.compact ? 12 : 13
            font.weight: act.primary || act.active ? Font.DemiBold : Font.Medium
            color: !act.enabled ? ed.btnDisabledInk : act.primary ? (ed.darkTheme ? "#102c2a" : "#ffffff") :
                   act.active ? ed.accent : ed.ink
            verticalAlignment: Text.AlignVCenter; horizontalAlignment: Text.AlignHCenter
        }
        background: Rectangle {
            radius: 6
            color: !act.enabled ? ed.btnDisabled :
                   act.primary ? (act.down ? (ed.darkTheme ? "#50cfb1" : "#075a5e") :
                                  act.hovered ? (ed.darkTheme ? "#8bffdf" : "#087a7d") : ed.accent) :
                   act.down ? (ed.darkTheme ? "#365667" : "#c2dfec") :
                   act.active ? ed.btnActive : act.hovered ? ed.btnHover : ed.bgOuter
            border.color: act.active ? ed.accent : "transparent"
            Rectangle {
                anchors.fill:parent; anchors.margins:-2
                radius:8; visible:act.visualFocus
                color:"transparent"; border.width:2
                border.color:ed.darkTheme ? "#ecf8ff" : "#075f91"
            }
        }
    }
    component Caption: Text {
        color: ed.quiet
        font.family:ed.font.family
        font.pixelSize: ed.compact ? 12 : 13
        textFormat: Text.PlainText
        elide: Text.ElideRight
    }
    component Terminal: Item {
        id: tip
        required property string keyName
        required property int symbolTurn
        property string roleLabel:""
        objectName: "edPin_" + keyName.replace(".","_")
        readonly property bool pick: ed.pendingPin === keyName
        readonly property bool reviewFocus: activeFocus && ed.reviewPin===keyName
        readonly property bool showBadge: pick || activeFocus ||
                                           (linked && (ed.labelConnectedPins || netName===ed.markedNet))
        activeFocusOnTab:true
        Accessible.role: Accessible.Button
        Accessible.name: keyName+(roleLabel ? " · "+roleLabel : "")+" · "+(linked ? ed.netTitle(keyName) : "sin conectar")
        Accessible.description: ed.pendingPin ?
            (tip.pick ? "Cancelar cable" : "Conectar con "+ed.pendingPin) :
            "Intro inicia un cable. E edita la pieza. Ctrl+K localiza otra patilla."+
            (ed.canTracePin(keyName) ? " F8 muestra el contacto en la placa." : "")
        Accessible.onPressAction: ed.pin(keyName)
        onActiveFocusChanged: if (activeFocus && ed.opened) ed.keepPinInView(tip)
        Keys.onPressed: event => {
            if (event.key===Qt.Key_F8 && event.modifiers===Qt.NoModifier) {
                event.accepted=true
                if (!event.isAutoRepeat && ed.canTracePin(keyName)) ed.tracePin(keyName,ed.linkedRevision)
                return
            }
            if (event.key!==Qt.Key_E || event.modifiers!==Qt.NoModifier ||
                ed.pendingPin || ed.tool || ed.ready) return
            ed.selectedWire=-1
            ed.selected=keyName.slice(0,-2)
            field.forceActiveFocus(Qt.ShortcutFocusReason)
            field.selectAll()
            event.accepted=true
        }
        Keys.onSpacePressed: ed.pin(keyName)
        Keys.onReturnPressed: ed.pin(keyName)
        Keys.onEnterPressed: ed.pin(keyName)
        Rectangle {
            anchors.fill:parent
            visible:tip.activeFocus || (tip.linked && tip.netName===ed.markedNet)
            anchors.margins:tip.activeFocus ? -3 : 0
            objectName:"edPinFocus_"+tip.keyName.replace(".","_")
            color:"transparent"; border.width:tip.activeFocus ? 3 : 1
            border.color:tip.reviewFocus ? "#ae2721" : tip.activeFocus ? "#132d3c" : "#075f91"; radius:7
        }
        readonly property bool linked: ed.wires.some(w => w[0]===keyName || w[1]===keyName)
        readonly property string netName: linked ? (ed.nets[keyName] || "") : ""
        readonly property color stripe: linked ? ed.netColor(ed.nets[keyName]) : "#415c73"
        width: 28; height: 28
        Rectangle {
            anchors.centerIn: parent
            // The parent rotates with the symbol; net names stay upright.
            rotation: -tip.symbolTurn * 90
            width: tip.linked ? (tip.showBadge ? Math.max(24,Math.ceil(netText.implicitWidth)+6) : 5) : (tip.showBadge ? 18 : 9)
            height: tip.linked && tip.showBadge ? Math.max(20,Math.ceil(netText.implicitHeight)+4) : width
            radius: tip.linked && !tip.showBadge ? 1 : width/2
            color: tip.pick ? "#ffcb63" : tip.linked && !tip.showBadge ? tip.stripe : tip.activeFocus ? "#dbf1ed" : ed.paperColor
            border.width: 2; border.color: tip.stripe
            Rectangle { visible: !tip.linked; anchors.centerIn: parent; width: 4; height: 4; radius: 2; color: tip.stripe }
            Text {
                id: netText
                visible: tip.linked
                opacity:tip.showBadge ? 1 : 0
                objectName: "edNet_" + tip.keyName.replace(".","_")
                font.family:ed.font.family
                anchors.centerIn: parent
                text: tip.netName
                Accessible.name: tip.keyName+" · red "+tip.netName
                textFormat: Text.PlainText
                font.pixelSize: tip.netName.length>2 ? 11 : 12
                font.weight: Font.DemiBold
                color: "#122b3b"
            }
        }
        Rectangle {
            objectName:"edReviewMark_"+tip.keyName.replace(".","_")
            visible:tip.reviewFocus
            x:16; y:-5; width:13; height:13; radius:6.5
            rotation:-tip.symbolTurn*90
            color:"#ae2721"
            Text {anchors.centerIn:parent; text:"!"; font.bold:true; font.pixelSize:11; color:"#fff"}
        }
        MouseArea {
            id: pinHit
            anchors.fill: parent; hoverEnabled: true
            cursorShape: Qt.CrossCursor
            onClicked: ed.pin(tip.keyName)
            // El tooltip compartido de Qt toma el texto cuando arranca la
            // espera. Espere aquí: el clic puede cambiar la red al soltar el pin.
            readonly property bool hoveringPin: ed.opened && containsMouse && !pressed
            property bool hintReady: false
            onHoveringPinChanged: {
                hintReady = false
                if (hoveringPin) delayHint.restart()
                else delayHint.stop()
            }
            Timer {
                id: delayHint
                interval: 450
                onTriggered: pinHit.hintReady = pinHit.hoveringPin
            }
            ToolTip.visible: hintReady && hoveringPin
            ToolTip.delay: 0
            ToolTip.text: tip.keyName + (tip.roleLabel ? " · "+tip.roleLabel : "") + " · " + (tip.linked ? ed.netTitle(tip.keyName) : "sin conectar")
        }
    }

    function turnPart() {
        if (tool) toolTurn=(toolTurn+1)%4
        else if (chosen) move(selectionIndex,chosen.u*grid.width,chosen.v*grid.height,(chosen.turn+1)%4)
    }
    function leaveMode() {
        if (pendingPin || tool || chosenWire) {
            selectedWire = -1
            pendingPin = tool = ""
            note("")
        } else close()
    }
    contentItem: ColumnLayout {
        spacing: ed.compact ? 5 : 10
        Keys.onPressed: key => {
            if (library.visible || networkSearch.visible || review.visible || !ed.opened) return
            if (key.key===Qt.Key_F7 && key.modifiers===Qt.NoModifier && ed.canReview) {
                review.start()
                key.accepted=true
                return
            }
            if (key.key===Qt.Key_K && key.modifiers===Qt.ControlModifier && ed.canSearchPins) {
                networkSearch.start(true)
                key.accepted=true
                return
            }
            if (key.key===Qt.Key_L && key.modifiers===Qt.ControlModifier && ed.canSearchNetworks) {
                networkSearch.start()
                key.accepted=true
                return
            }
            if (key.key===Qt.Key_F6 && key.modifiers===Qt.NoModifier && ed.canInspectPins) {
                ed.inspectOpenPin(true)
                key.accepted=true
                return
            }
            if (key.key===Qt.Key_S && key.modifiers===Qt.ControlModifier) {
                key.accepted=true
                if (!key.isAutoRepeat) ed.requestProjectSave()
                return
            }
            if (key.key===Qt.Key_Escape) {
                if (field.activeFocus || limitField.activeFocus || netNameField.activeFocus) {
                    field.dirty=limitField.dirty=netNameField.dirty=false
                    ed.syncValue()
                    netNameField.text = ed.aliases[ed.markedNet] || ""
                    ed.invalidEntry = ""
                    grid.forceActiveFocus()
                    ed.note("")
                } else ed.leaveMode()
                key.accepted=true
                return
            }
            if (field.activeFocus || limitField.activeFocus || netNameField.activeFocus) return
            if (key.modifiers & Qt.ControlModifier) {
                if (key.key===Qt.Key_Z && !(key.modifiers & Qt.ShiftModifier)) ed.back()
                else if (key.key===Qt.Key_Y || key.key===Qt.Key_Z) ed.redo()
                else if (key.key===Qt.Key_D) ed.duplicate()
                else if (key.key===Qt.Key_0) ed.resetViewport()
                else if (key.key===Qt.Key_M && ed.canExpand && !ed.compact) ed.togglePaper()
                else return
            } else if (key.modifiers === Qt.NoModifier) {
                if (key.key===Qt.Key_A) library.open()
                else if (key.key===Qt.Key_Delete) ed.removeSelection()
                else if (key.key===Qt.Key_R) ed.turnPart()
                else if (key.key===Qt.Key_E && ed.editing) { field.forceActiveFocus(); field.selectAll() }
                else if (key.key===Qt.Key_B && ed.chosenWire) ed.startWireBranch(ed.selectedWire)
                else if (key.key===Qt.Key_L && ed.chosenWire) { netNameField.forceActiveFocus(); netNameField.selectAll() }
                else return
            } else return
            key.accepted=true
        }
        RowLayout {
            Layout.fillWidth: true
            Caption { text: ed.tight ? "Hoja" : "Esquemático"; color: ed.ink; font.pixelSize: ed.compact ? 17 : 21; font.bold: true }
            Caption {
                Layout.fillWidth: true
                text: "  /   " + (ed.parts.length - Number(ed.hasSource)) + " piezas   ·   " + ed.wires.length + " cables"
            }
            Act {
                objectName:"edExpand"; visible:ed.canExpand && !ed.compact
                text:ed.expanded ? "Restaurar" : "Ampliar"
                Accessible.name:ed.expanded ? "Restaurar tamaño de la hoja" : "Ampliar la hoja al área disponible"
                ToolTip.visible:hovered; ToolTip.text:text+" la hoja (Ctrl+M)"
                onClicked:ed.togglePaper()
            }
            Act { text: ed.tight ? "↓ 3D" : "Desde 3D"; objectName: "edFrom3D"; enabled: !!ed.bench
                  Accessible.name:"Importar desde la mesa 3D"; ToolTip.visible:hovered; ToolTip.text:Accessible.name
                  onClicked: ed.importFromBench() }
            Caption { objectName: "edLive"; visible: ed.liveLinked; text: ed.linkedCurrent ? "● En vivo" : "Pendiente"
                      color: ed.linkedCurrent ? ed.accent : ed.hot; font.pixelSize: 12; font.bold: true
                      Layout.alignment: Qt.AlignVCenter
                      Accessible.name: ed.linkedCurrent ? "El dibujo sigue la mesa 3D en vivo" : "La mesa cambió. Actualización pendiente." }
            Act { text: "Atrás"; objectName: "edBack"; enabled: ed.canBack; onClicked: ed.back() }
            Act { text: "Rehacer"; objectName: "edRedo"; enabled: ed.canRedo; onClicked: ed.redo() }
            Act { text: "Nuevo"; objectName: "edNew"; enabled: ed.parts.length > 0; onClicked: ed.clearDrawing() }
            Act {
                objectName:"edSave"; text:"Guardar"
                Accessible.name:"Guardar proyecto con dibujo y mesa"
                ToolTip.visible:hovered; ToolTip.text:"Guardar el proyecto sin aplicar el montaje (Ctrl+S)"
                onClicked:ed.requestProjectSave()
            }
            Act { text: "Cerrar"; objectName: "edCancel"; onClicked: { ed.finishEntry(); ed.close() }
                  ToolTip.visible:hovered; ToolTip.text:"Conservar el dibujo sin aplicar cambios a la mesa" }
        }
        RowLayout {
            Layout.fillWidth: true; spacing: 5
            Act {
                objectName:"edLibrary"; text:ed.tight ? "Añadir" : ed.narrow ? "+ Símbolo" : "+ Símbolo  ·  A"
                primary:ed.pieceCount===0 && !ed.tool
                implicitHeight:ed.compact ? 28 : 34
                active:ed.tool!=="" && !ed.quickSymbols.includes(ed.tool)
                Accessible.name:"Añadir símbolo (A)"
                ToolTip.visible:hovered; ToolTip.text:"Buscar en la biblioteca de símbolos (A)"
                onClicked: library.open()
            }
            Repeater {
                model: ed.quickSymbols
                delegate: Act {
                    id: choice
                    required property string modelData
                    required property int index
                    objectName: "edPlace"+modelData
                    Accessible.name:"Colocar "+ed.symbol(modelData).name+" ("+modelData+")"
                    text: ed.narrow ? [ed.tight ? "CH1" : "CH1 · CC","R","C","C ±"][index] :

                          ["CH1 · CC","R · Resistor","C · Capacitor","C ± · Polarizado"][index]
                    enabled: modelData !== "CH1" || !ed.hasSource
                    active: ed.tool === modelData
                    onClicked: ed.arm(modelData)
                }
            }
            Act {
                objectName: "edUnsupported"; text: ed.tight ? "?" : ed.width<820 ? "Ayuda" : "Alcance"
                Accessible.name:"¿Qué se puede montar automáticamente?"
                onClicked: {
                    ed.arm("")
                    ed.note("CH1: hasta 10 etapas en serie. Use una R o dos R en paralelo por etapa, incluso en etapas consecutivas. Puede terminar con C o C ±. También: puente de Wheatstone de cinco R o potenciómetro con R de W a CH1−. Los CI requieren un adaptador.",true)
                }
            }
            Item { Layout.fillWidth: true }
            Act {
                text:"Girar"; objectName:"edTurn"; enabled: !!ed.chosen || !!ed.tool
                ToolTip.visible:hovered; ToolTip.text:"Girar un cuarto de vuelta (R)"
                onClicked: ed.turnPart()
            }
            Act { text:ed.tight ? "Copia" : "Duplicar"; objectName:"edDuplicate"; enabled: !!ed.chosen && ed.chosen.kind!=="CH1"
                  ToolTip.visible:hovered; ToolTip.text:"Copiar valor y orientación sin cables (Ctrl+D)"
                  onClicked:ed.duplicate() }
            Act { text:"Quitar"; objectName:"edRemove"; enabled:!!ed.chosen || !!ed.chosenWire
                  ToolTip.visible:hovered; ToolTip.text:"Quitar la selección (Supr)"; onClicked:ed.removeSelection() }
        }
        RowLayout {
            Layout.fillWidth: true; Layout.fillHeight: true
            spacing: ed.compact ? 6 : 12
            Rectangle {
                id: grid
                objectName: "edBoard"
                color: ed.paperColor; radius: 7; clip: true
                activeFocusOnTab:true
                Accessible.role:Accessible.Pane
                Accessible.name:"Hoja del esquema. A para buscar, flechas para posicionar, Intro para colocar. Ctrl+K localiza pines."
                property bool keyboardPlacement:false
                property real cursorX:0
                property real cursorY:0
                Keys.onPressed:key => {
                    const dx=key.key===Qt.Key_Left ? -1 : key.key===Qt.Key_Right ? 1 : 0
                    const dy=key.key===Qt.Key_Up ? -1 : key.key===Qt.Key_Down ? 1 : 0
                    if (ed.tool && (dx || dy || key.key===Qt.Key_Return || key.key===Qt.Key_Enter)) {
                        if (!keyboardPlacement) {
                            cursorX=16*Math.round(grid.width/32); cursorY=16*Math.round(grid.height/32)
                            keyboardPlacement=true
                        }
                        cursorX=Math.min(grid.width-1,Math.max(0,cursorX+16*dx))
                        cursorY=Math.min(grid.height-1,Math.max(0,cursorY+16*dy))
                        if (!dx && !dy) ed.addAt(cursorX,cursorY)
                    } else if (ed.chosen && (dx || dy)) {
                        const p=ed.chosen
                        ed.move(ed.selectionIndex,p.u*grid.width+16*dx,p.v*grid.height+16*dy,p.turn)
                    } else return
                    key.accepted=true
                }
                Connections {
                    target:ed
                    function onToolChanged() { grid.keyboardPlacement=false }
                }
                Layout.fillWidth: true; Layout.fillHeight: true; Layout.minimumWidth: 302; Layout.minimumHeight: 168
                MouseArea {
                    anchors.fill: parent
                    id:paper
                    hoverEnabled: !!ed.tool || !!ed.pendingPin
                    acceptedButtons: Qt.LeftButton | Qt.MiddleButton | Qt.RightButton
                    cursorShape: pressedButtons & Qt.MiddleButton ? Qt.ClosedHandCursor : (ed.tool ? Qt.CrossCursor : Qt.ArrowCursor)
                    property real lastPanX: 0
                    property real lastPanY: 0
                    onPressed: event => {
                        if (event.button === Qt.MiddleButton) {
                            lastPanX = event.x; lastPanY = event.y
                        }
                    }
                    onPositionChanged: event => {
                        grid.keyboardPlacement=false
                        if (pressedButtons & Qt.MiddleButton) {
                            ed.panX += event.x - lastPanX
                            ed.panY += event.y - lastPanY
                            lastPanX = event.x; lastPanY = event.y
                        }
                    }
                    onWheel: wheel => {
                        if (wheel.modifiers & Qt.ControlModifier || ed.viewZoom !== 1.0) {
                            const delta = wheel.angleDelta.y || wheel.pixelDelta.y
                            ed.zoomAt(wheel.x,wheel.y,Math.sign(delta)*.15)
                            wheel.accepted = true
                        }
                    }
                    onClicked: event => {
                        if (event.button === Qt.RightButton) { ed.arm(""); return }
                        if (event.button !== Qt.LeftButton) return
                        grid.forceActiveFocus(Qt.MouseFocusReason)
                        const pt = ed.toBoardCoords(event.x, event.y)
                        ed.addAt(pt.x, pt.y, !!(event.modifiers & Qt.ShiftModifier))
                    }
                }
                Item {
                    id: boardStage
                    width: grid.width; height: grid.height
                    x: ed.panX; y: ed.panY
                    scale: ed.viewZoom
                    transformOrigin: Item.Center
                Canvas {
                    id: traces
                    objectName:"edTraces"
                    property var paths:[]
                    property var junctions:[]
                    function hitWire(x,y) {
                        const limit=Math.pow(7/ed.viewZoom,2)
                        let distance=limit, firstNet=""
                        const hit={index:-1,x:x,y:y,ambiguous:false}
                        // Ordinary selection keeps the top trace on ties.
                        // Branching refuses ANY nearby distinct net at a
                        // crossover so a visible clearance cannot be shorted.
                        for (let i=0;i<paths.length && i<ed.wireCount;++i) {
                            const path=paths[i]
                            if (!path) continue
                            for (let j=1;j<path.length;++j) {
                                const a=path[j-1], b=path[j]
                                const px=Math.max(Math.min(a.x,b.x),Math.min(x,Math.max(a.x,b.x)))
                                const py=Math.max(Math.min(a.y,b.y),Math.min(y,Math.max(a.y,b.y)))
                                const d=(px-x)*(px-x)+(py-y)*(py-y)
                                if (d>limit) continue
                                const net=ed.nets[ed.wires[i][0]] || ""
                                if (firstNet && net && firstNet!==net) hit.ambiguous=true
                                if (!firstNet) firstNet=net
                                if (d<=distance) { hit.index=i; hit.x=px; hit.y=py; distance=d }
                            }
                        }
                        return hit
                    }
                    anchors.fill: parent
                    Connections {
                        target: ed
                        function onWiresChanged() { traces.paths=[]; traces.junctions=[]; traces.requestPaint() }
                        function onMarkedNetChanged() { traces.requestPaint() }
                        function onSelectedWireChanged() { traces.requestPaint() }
                        function onPartsChanged() { traces.requestPaint() }
                    }
                    onPaint: {
                        const ctx = getContext("2d")
                        ctx.clearRect(0,0,width,height)
                        ctx.fillStyle = ed.gridInk
                        for (let x=16;x<width;x+=16)
                            for (let y=16;y<height;y+=16) ctx.fillRect(x-0.5,y-0.5,1,1)
                        ctx.lineJoin = "round"; ctx.lineCap = "round"
                        const used = [], routed = []
                        for (let i=0;i<ed.wireCount;++i) {
                            const wire = ed.wires[i]
                            const p = ed.pole(wire[0]), q = ed.pole(wire[1])
                            if (!p || !q) continue
                            const pts = ed.route(p,q,used,ed.nets[wire[0]])
                            routed[i]=pts
                            ctx.beginPath()
                            ctx.moveTo(p.x,p.y)
                            for (let j=1;j<pts.length;++j) ctx.lineTo(pts[j].x,pts[j].y)
                            const focus = ed.nets[wire[0]] === ed.markedNet
                            ctx.strokeStyle = i===ed.selectedWire ? "#203e51" : grid.color; ctx.lineWidth=i===ed.selectedWire ? 5.2 : 6.0; ctx.stroke()
                            ctx.strokeStyle = ed.netColor(ed.nets[wire[0]]); ctx.lineWidth=focus ? 3.2 : 1.8; ctx.stroke()
                        }
                        // The halo is still painted for every crossover. Repair
                        // only the three arms of a shared-terminal fork.
                        const joins=ed.visibleJunctions(routed,ed.wires,ed.nets)
                        for (const j of joins) {
                            const focus=j.net===ed.markedNet, color=ed.netColor(j.net)
                            ctx.beginPath()
                            for (const s of j.arms) {
                                const n=Math.min(s.n,4.5)
                                ctx.moveTo(j.x,j.y)
                                ctx.lineTo(j.x+s.dx*n,j.y+s.dy*n)
                            }
                            ctx.strokeStyle=color; ctx.lineWidth=focus ? 3.2 : 1.8; ctx.stroke()
                            ctx.beginPath()
                            ctx.arc(j.x,j.y,focus ? 3.4 : 3.0,0,2*Math.PI)
                            ctx.fillStyle=color; ctx.fill()
                        }
                        paths=routed
                        junctions=joins
                    }
                }
                Canvas {
                    id:wireGhost
                    z:1
                    anchors.fill:parent
                    visible:!!ed.pendingPin && paper.containsMouse
                    readonly property point pointer:ed.toBoardCoords(paper.mouseX,paper.mouseY)
                    readonly property var hit:visible ? traces.hitWire(pointer.x,pointer.y) : null
                    onPointerChanged: if (visible) requestPaint()
                    onHitChanged: if (visible) requestPaint()
                    onVisibleChanged: if (visible) requestPaint()
                    onPaint: {
                        const ctx=getContext("2d")
                        ctx.clearRect(0,0,width,height)
                        const start=ed.pendingPin ? ed.pole(ed.pendingPin) : null
                        if (!start) return
                        const target=hit && hit.index>=0 && !hit.ambiguous ? hit : null
                        const x=target ? target.x : pointer.x, y=target ? target.y : pointer.y
                        const same=target && ed.nets[ed.wires[target.index][0]]===ed.nets[ed.pendingPin]
                        ctx.beginPath(); ctx.moveTo(start.x,start.y)
                        if (start.dx) ctx.lineTo(x,start.y)
                        else ctx.lineTo(start.x,y)
                        ctx.lineTo(x,y)
                        ctx.strokeStyle=hit && hit.ambiguous ? "#a3322a" : "#175e75"
                        ctx.lineWidth=1.8; ctx.setLineDash([5,4]); ctx.stroke()
                        ctx.setLineDash([])
                        if (target && !same) {
                            ctx.beginPath(); ctx.arc(x,y,5,0,2*Math.PI)
                            ctx.stroke()
                        }
                    }
                }
                Repeater {
                    model:Object.keys(ed.netLabels)
                    delegate:Rectangle {
                        id:flag
                        required property string modelData
                        readonly property int indexOfWire:ed.wires.findIndex(w => w[0]===modelData || w[1]===modelData)
                        readonly property var path:traces.paths[indexOfWire] || []
                        readonly property point anchor: {
                            let best=0, px=0, py=0
                            for (let i=1;i<path.length;++i) {
                                const a=path[i-1], b=path[i]
                                const length=Math.abs(a.x-b.x)+Math.abs(a.y-b.y)
                                if(length>best) {best=length; px=(a.x+b.x)/2; py=(a.y+b.y)/2}
                            }
                            return Qt.point(px,py)
                        }
                        visible:path.length>1
                        objectName:"edNetLabel_"+modelData.replace(".","_")
                        width:tagText.implicitWidth+12; height:20; radius:4
                        x:Math.min(grid.width-width-1,Math.max(1,anchor.x-width/2))
                        y:anchor.y>24 ? anchor.y-21 : anchor.y+2
                        color:"#f7fafc"; border.color:ed.netColor(ed.nets[modelData])
                        border.width:activeFocus ? 2 : 1
                        activeFocusOnTab:true
                        Accessible.role:Accessible.Button
                        Accessible.name:(ed.pendingPin ? "Conectar a " : "Seleccionar red ") + tagText.text
                        Accessible.onPressAction:flag.activate()
                        Keys.onSpacePressed:flag.activate()
                        Keys.onReturnPressed:flag.activate()
                        Keys.onEnterPressed:flag.activate()
                        function activate() { ed.tapWire(indexOfWire,anchor.x,anchor.y) }
                        Text { id:tagText; anchors.centerIn:parent; color:"#15384b"; font.bold:true; font.pixelSize:12
                               text:ed.netLabels[flag.modelData] || ""; textFormat:Text.PlainText }
                        MouseArea {
                            anchors.fill:parent; cursorShape:Qt.PointingHandCursor
                            onClicked: event => {
                                flag.forceActiveFocus(Qt.MouseFocusReason)
                                if (event.modifiers & Qt.ShiftModifier) ed.startWireBranch(flag.indexOfWire)
                                else flag.activate()
                            }
                        }
                    }
                }
                Column {
                    visible: !ed.parts.length && !ghost.visible; anchors.centerIn: parent; spacing: 6
                    Text {
                        anchors.horizontalCenter: parent.horizontalCenter
                        text: ed.tool ? "Coloque " + ed.tool : "Su primer circuito"
                        color: "#243e52"; font.pixelSize: ed.compact ? 18 : 24; font.bold: true
                    }
                    Text {
                        width: grid.width-30; horizontalAlignment:Text.AlignHCenter; wrapMode:Text.WordWrap
                        text: ed.tool ? "Haga clic en cualquier punto libre." : "Pulse + Símbolo o la tecla A para elegir una pieza.\nHaga clic aquí para colocarla."
                        color: "#435b70"; font.pixelSize: 13; lineHeight: 1.25
                    }
                }
                Item {
                    id:ghost
                    z:4
                    visible: !!ed.tool && (paper.containsMouse || grid.keyboardPlacement)
                    readonly property point pointer:grid.keyboardPlacement ? Qt.point(grid.cursorX,grid.cursorY) :
                                                    ed.toBoardCoords(paper.mouseX,paper.mouseY)
                    readonly property point snap: ed.position(Math.round(pointer.x/16)*16/Math.max(1,grid.width),
                                                              Math.round(pointer.y/16)*16/Math.max(1,grid.height),ed.toolTurn,ed.tool)
                    x:snap.x; y:snap.y; rotation: ed.toolTurn*90
                    readonly property bool free:visible && grid.width>0 && grid.height>0 && ed.fits(x/grid.width,y/grid.height,ed.toolTurn,"",ed.tool)
                    Rectangle {
                        x:-64; y:-height/2; width:128; height:ed.threeLeads(ed.tool) ? 128 : 50; radius:6
                        color:ghost.free ? "#dbf1ed" : "#ffded7"
                        border.color:ghost.free ? "#086958" : "#a32919"
                    }
                    Mark { x:-52; y:-height/2; kind:ed.tool; vertical:ed.toolTurn%2===1; stroke:ghost.free ? "#086958":"#a32919" }
                }
                Repeater {
                    id: symbols
                    model: ed.parts.length
                    delegate: Item {
                        id: sym
                        required property int index
                        readonly property var part: ed.parts[index] || ({id:"",kind:"",u:0,v:0,turn:0,value:0})
                        readonly property bool vertical: part.turn%2 === 1
                        readonly property bool multi:ed.threeLeads(part.kind)
                        readonly property var roles:ed.pinout(part.kind)
                        readonly property bool potentiometer:part.kind==="POT"
                        function terminalFor(side) { return side===".a" ? leadA : side===".b" ? leadB : leadC.item }
                        readonly property point captionTop:potentiometer
                            ? Qt.point([-40,24,-40,-76][part.turn],[-49,-16,22,-16][part.turn])
                            : Qt.point([24,-40,-70,-40][part.turn],[-16,25,-16,-61][part.turn])
                        readonly property point center: ed.position(part.u,part.v,part.turn,part.kind)
                        property point delta: Qt.point(0,0)
                        x: center.x + delta.x
                        y: center.y + delta.y
                        z: drag.pressed ? 3 : ed.selected === part.id ? 2 : 1
                        onXChanged: traces.requestPaint()
                        onYChanged: traces.requestPaint()
                        Rectangle {
                            x: sym.multi ? -31 : sym.vertical ? -35 : -41
                            y: sym.multi ? -31 : sym.vertical ? -41 : -34
                            width: sym.multi ? 62 : sym.vertical ? 70 : 82; height:sym.multi ? 62 : sym.vertical ? 82 : 68
                            visible: ed.selected===sym.part.id
                            color: "#dbf1ed"; radius: 8; border.color: "#6dbbb1"
                        }
                        Text {
                            x: sym.multi ? sym.captionTop.x : sym.vertical ? 23 : -50
                            y: sym.multi ? sym.captionTop.y : sym.vertical ? -19 : -33
                            width: sym.multi ? (sym.potentiometer ? (sym.vertical ? 54 : 80) : sym.vertical ? 80 : 46) : sym.vertical ? 40 : 100; horizontalAlignment:Text.AlignHCenter
                            text: sym.part.id; font.bold:true; font.pixelSize:13; color:ed.notationInk
                        }
                        Text {
                            x: sym.multi ? sym.captionTop.x : sym.vertical ? 19 : -54
                            y: sym.multi ? sym.captionTop.y + 18 : sym.vertical ? 1 : 18
                            width: sym.multi ? (sym.potentiometer ? (sym.vertical ? 54 : 80) : sym.vertical ? 80 : 46) : sym.vertical ? 45 : 108; horizontalAlignment:Text.AlignHCenter
                            text: ed.formatted(sym.part.kind,sym.part.value)
                            font.pixelSize: 12; minimumPixelSize: 9; fontSizeMode:Text.Fit
                            color:ed.notationInk; elide:Text.ElideRight
                        }

                        Item {
                            rotation: sym.part.turn * 90
                            transformOrigin: Item.TopLeft
                            Mark { x:-52; y:-height/2; kind:sym.part.kind; vertical:sym.vertical }
                            Terminal {
                                id:leadA
                                readonly property var lead:ed.localLead(sym.part.kind,".a")
                                x:lead.x-14; y:lead.y-14
                                symbolTurn:sym.part.turn; keyName:sym.part.id+".a"; roleLabel:ed.terminalRole(sym.part.kind,".a")
                            }
                            Terminal {
                                id:leadB
                                readonly property var lead:ed.localLead(sym.part.kind,".b")
                                x:lead.x-14; y:lead.y-14
                                symbolTurn:sym.part.turn; keyName:sym.part.id+".b"; roleLabel:ed.terminalRole(sym.part.kind,".b")
                            }
                            Loader {
                                id:leadC
                                active:sym.multi
                                readonly property var lead:ed.localLead(sym.part.kind,".c")
                                x:lead.x-14; y:lead.y-14
                                sourceComponent:Terminal { symbolTurn:sym.part.turn; keyName:sym.part.id+".c"; roleLabel:sym.roles[2] || "" }
                            }
                            Repeater {
                                model:sym.multi ? 3 : 0
                                delegate:Text {
                                    required property int index
                                    objectName:"edRole_"+sym.part.id+"_"+index
                                    text:sym.roles[index] ? sym.roles[index][0] : ""
                                    font.bold:true; font.pixelSize:11; color:"#1a3852"
                                    x:(sym.potentiometer ? [-36,36,12] : [1,-34,1])[index] - width/2
                                    y:(sym.potentiometer ? [-11,-11,30] : [-29,-11,29])[index] - height/2
                                    rotation: -sym.part.turn*90
                                }
                            }
                        }
                        MouseArea {
                            id: drag
                            objectName: "edBody_" + sym.part.id
                            x: sym.vertical ? -32 : -34; y: sym.vertical ? -34 : -32
                            width: -2*x; height:-2*y
                            cursorShape: pressed ? Qt.ClosedHandCursor : Qt.OpenHandCursor
                            property point start
                            onPressed: event => {
                                ed.finishEntry()
                                grid.forceActiveFocus(Qt.MouseFocusReason)
                                ed.invalidate()
                                ed.selectedWire = -1
                                ed.selected = sym.part.id
                                ed.tool = ed.pendingPin = ""
                                start = mapToItem(boardStage,event.x,event.y)
                                ed.note("")
                            }
                            onPositionChanged: event => {
                                if (!pressed) return
                                const now = mapToItem(boardStage,event.x,event.y)
                                const dx=now.x-start.x, dy=now.y-start.y
                                if (Math.abs(dx)+Math.abs(dy) >= 4) ed.invalidate()
                                sym.delta = Qt.point(dx,dy)
                            }
                            onReleased: {
                                const dx=sym.delta.x, dy=sym.delta.y
                                sym.delta = Qt.point(0,0)
                                if (Math.abs(dx)+Math.abs(dy)>=4)
                                    ed.move(sym.index,sym.center.x+dx,sym.center.y+dy,sym.part.turn)
                            }
                            onCanceled: sym.delta = Qt.point(0,0)
                        }
                    }
                }
                }
            }
            Rectangle {
                Layout.fillHeight: true
                Layout.preferredWidth: ed.compact ? 184 : 250
                radius: 7; color: ed.bgPanel; border.color: ed.darkTheme ? "transparent" : ed.borderOuter
                ColumnLayout {
                    anchors.fill: parent; anchors.margins: ed.compact ? 9 : 15; spacing: ed.compact ? 3 : 8
                    Caption {
                        objectName: "edPlanHeading"
                        text: ed.ready ? "ARMADO · "+(ed.plan.assignments || []).length+" pines / "+
                                         (ed.plan.jumpers || []).length+" cables" : ed.chosen ?
                              ed.chosen.id+"  /  "+ed.symbol(ed.chosen.kind).name.toUpperCase() :
                              ed.chosenWire ? "RED  /  "+ed.markedNet : ed.tool ? "COLOCAR  /  "+ed.tool :
                              ed.pieceCount ? "CONEXIONES" : "HOJA NUEVA"
                        Layout.fillWidth:true
                        color:ed.accent; font.bold:true; font.pixelSize:12
                    }
                    RowLayout {
                        visible: ed.editing
                        Layout.fillWidth:true
                        TextField {
                            id:field
                            objectName:"edValue"
                            Accessible.name:ed.chosen ? "Valor de "+ed.chosen.id+" en "+ed.fieldUnit(ed.chosen.kind) : "Valor"
                            ToolTip.visible:hovered
                            ToolTip.text:"Use la unidad indicada o escriba el valor completo, por ejemplo 2,2 kΩ o 10 µF."
                            Layout.fillWidth:true; Layout.minimumWidth:48
                            implicitHeight:ed.compact ? 28 : 33
                            selectByMouse:true; color:ed.ink
                            font.pixelSize:14
                            background: Rectangle { radius:5; color:ed.bgInput; border.color:field.activeFocus ? ed.accent : ed.borderOuter }
                            property bool dirty: false
                            onTextEdited: { dirty=true; ed.invalidate() }
                            onEditingFinished: if (dirty) { dirty=false; ed.setValue(false) }
                        }
                        Caption {text: ed.chosen ? ed.fieldUnit(ed.chosen.kind) : ""; color:ed.ink}
                    }
                    RowLayout {
                        visible: ed.editingSupply
                        Layout.fillWidth:true
                        TextField {
                            id:limitField
                            objectName:"edCurrent"
                            Accessible.name:"Límite de corriente en miliamperios"
                            Layout.fillWidth:true; Layout.minimumWidth:48
                            implicitHeight:ed.compact ? 28 : 33
                            selectByMouse:true; color:ed.ink
                            font.pixelSize:14
                            background: Rectangle { radius:5; color:ed.bgInput; border.color:limitField.activeFocus ? ed.accent : ed.borderOuter }
                            property bool dirty: false
                            onTextEdited: { dirty=true; ed.invalidate() }
                            onEditingFinished: if (dirty) { dirty=false; ed.setValue(true) }
                        }
                        Caption {text:"mA"; color:ed.ink}
                    }
                    TextField {
                        id:netNameField
                        visible: !!ed.chosenWire && !ed.ready
                        objectName:"edNetName"
                        Accessible.name:"Etiqueta de red"
                        placeholderText:"Nombre de red · VOUT"
                        placeholderTextColor:ed.quiet
                        Layout.fillWidth:true; implicitHeight:ed.compact ? 28 : 34
                        selectByMouse:true; color:ed.ink; font.pixelSize:14
                        background:Rectangle { radius:5; color:ed.bgInput; border.color:netNameField.activeFocus ? ed.accent : ed.borderOuter }
                        property bool dirty:false
                        onTextEdited: { dirty=true; ed.invalidate() }
                        onEditingFinished: if (dirty) { dirty=false; ed.nameSelectedWire() }
                    }
                    ColumnLayout {
                        Layout.fillWidth:true
                        spacing:4
                        visible:ed.pieceCount>0 && !ed.chosenWire && !ed.ready && !ed.tool
                        Caption {
                            Layout.fillWidth:true
                            objectName:"edFreePins"
                            color: ed.openPins.length ? ed.quiet : ed.accent
                            text: ed.openPins.length ? "Pines libres: "+ed.openPins.length+" · "+
                                  (ed.inspectedOpenPin || ed.openPins[0]) : "Cada pin tiene cable"
                        }
                        RowLayout {
                            Layout.fillWidth:true
                            visible:ed.openPins.length>0 && !ed.pendingPin
                            Act {
                                objectName:"edGoOpenPin"; text:"Ir al pin"
                                enabled:ed.canInspectPins
                                Accessible.name:"Ir a la patilla sin cable"
                                onClicked:ed.inspectOpenPin(false)
                            }
                            Act {
                                objectName:"edNextOpenPin"; text:ed.tight ? "Otro" : "Siguiente"
                                enabled:ed.canInspectPins
                                Accessible.name:"Ir a la siguiente patilla sin cable (F6)"
                                onClicked:ed.inspectOpenPin(true)
                            }
                        }
                    }
                    RowLayout {
                        Layout.fillWidth:true
                        visible:ed.pieceCount>0 && !ed.tool && !ed.pendingPin
                        spacing:4
                        Act {
                            objectName:"edFindNet"
                            text:ed.tight ? "Buscar" : "Buscar red"
                            visible:ed.wireCount>0
                            enabled:ed.canSearchNetworks
                            Accessible.name:"Buscar red (Ctrl+L)"
                            Layout.fillWidth:true
                            onClicked:networkSearch.start()
                        }
                        Act {
                            objectName:"edReview"
                            text:ed.compact ? "Revisar" : "Revisar · F7"
                            visible:!ed.ready
                            enabled:ed.canReview
                            Accessible.name:"Revisar conexiones (F7)"
                            ToolTip.visible:hovered
                            ToolTip.text:"Revisar conexiones (F7)"
                            Layout.fillWidth:true
                            onClicked:review.start()
                        }
                    }
                    ColumnLayout {
                        Layout.fillWidth:true
                        visible:!!ed.aliasConflict && !ed.pendingPin && !ed.tool
                        Caption {
                            Layout.fillWidth:true
                            color:ed.hot
                            text:ed.aliasConflict ? "Nombre repetido: "+ed.aliasConflict.name : ""
                        }
                        RowLayout {
                            Layout.fillWidth:true
                            Act {
                                objectName:"edAliasRequested"
                                text:ed.compact ? "Este" : "Este cable"
                                Layout.fillWidth:true
                                Accessible.name:ed.aliasConflict ? "Localizar la red solicitada, "+ed.aliasConflict.requested : text
                                onClicked:ed.locateAliasConflict(false)
                            }
                            Act {
                                objectName:"edAliasOccupied"
                                text:"Dueño"
                                Layout.fillWidth:true
                                Accessible.name:ed.aliasConflict ? "Localizar la red que ya se llama "+ed.aliasConflict.name+", "+ed.aliasConflict.occupied : text
                                onClicked:ed.locateAliasConflict(true)
                            }
                        }
                    }
                    Flickable {
                        id: info
                        objectName: "edPlanContacts"
                        Layout.fillWidth: true
                        Layout.fillHeight:true
                        clip: true; contentWidth:width; contentHeight:details.implicitHeight
                        boundsBehavior:Flickable.StopAtBounds
                        // The last jumper can otherwise be invisible until
                        // the first scroll, making the plan look incomplete.
                        ScrollBar.vertical: ScrollBar {
                            id: planRail
                            objectName: "edPlanRail"
                            policy: info.contentHeight > info.height ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff
                            implicitWidth: 10
                            padding: 2
                            Accessible.name: "Desplazar las conexiones"
                            contentItem: Rectangle {
                                color: planRail.pressed ? ed.accent : "#9ab6c8"
                                radius: 3
                            }
                            background: Rectangle { color: ed.bgInput; radius: 5 }
                        }
                        Text {
                            id: details
                            objectName:"edDetails"
                            font.family:ed.font.family
                            width:info.width-12
                            color:ed.ink; font.pixelSize:ed.compact ? 12 : 13
                            textFormat:Text.PlainText; wrapMode:Text.Wrap; lineHeight:1.38
                            onTextChanged: info.contentY=0
                            text: {
                                if (ed.ready) return ed.detailLines()
                                if (ed.chosenWire) {
                                    const peers=Object.keys(ed.nets).filter(k => ed.nets[k]===ed.markedNet)
                                    return "Cable seleccionado\n"+ed.chosenWire[0]+" ↔ "+ed.chosenWire[1]+
                                           "\n\nPines de la red\n"+peers.join(" · ")+
                                           "\n\nIntro guarda la etiqueta. El nombre no une pines ni cambia las conexiones físicas."
                                }
                                if (ed.tool) return ed.placement+"\n\n"+ed.symbol(ed.tool).hint+
                                    "\n\nClic para colocar. También puede usar las flechas e Intro. R gira la pieza y Esc cancela."+
                                    (ed.assemblable(ed.tool) ? "" : "\n\nSin armado automático en 3D.")

                                if (ed.chosen) {
                                    const p=ed.chosen
                                    const sign=ed.polarized(p.kind)
                                    const label = k => ed.wires.some(w => w[0]===k || w[1]===k) ? ed.netTitle(k) : "sin cable"
                                    if (ed.threeLeads(p.kind)) {
                                        const roles=ed.pinout(p.kind)
                                        return ed.terminals(p.kind).map((s,i) => s.slice(1)+"   "+roles[i]+"   →   "+label(p.id+s)).join("\n")+
                                            "\n\n"+ed.symbol(p.kind).hint+".\n\n"+
                                            (p.kind==="POT" ? "Divisor: conecte A y B a los bornes de CH1 y una R de W a CH1−. El cursor inicia al 50 %." :
                                             "Girar no cambia qué pin es cada uno. Verifique el encapsulado físico. Sin armado automático.")
                                    }
                                    return (sign ? "a  (+)   " : ed.diode(p.kind) ? "a  (ánodo)   " : "a   ") + label(p.id+".a") +
                                        "\n" + (sign ? "b  (−)   " : ed.diode(p.kind) ? "b  (cátodo)   " : "b   ") + label(p.id+".b")+
                                        (p.kind==="CP" ? "\n\nEl pin a es el positivo." : "")+
                                        (ed.assemblable(p.kind) ? "" : "\n\n"+ed.symbol(p.kind).hint+". Sin armado automático en 3D.")+
                                        "\n\nE para editar el valor. R para girar. Arrastre el cuerpo para moverlo."
                                }
                                if (!ed.wires.length) return "Para cablear, pulse un pin y después el otro. Desde un pin libre puede terminar el cable en un tramo de una red existente. Los cruces no conectan.\n\nPara quitar un cable, repita el mismo par de pines.\n\nA   Buscar símbolo\nR   Girar\nCtrl+D   Duplicar\nCtrl+Z   Deshacer\nCtrl+S   Guardar proyecto"
                                const missing=ed.openPins.length ? "Falta conectar\n"+ed.openPins.join(" · ")+"\n\n" : ""
                                return missing+ed.wires.map(w => w[0]+"  ↔\uFE0E  "+w[1]+"    ·  "+ed.netTitle(w[0])).join("\n")
                            }
                        }
                    }
                    Caption {
                        Layout.fillWidth:true
                        text:ed.hasSource ? "CH1   "+ed.supply.value+" V  /  "+Number((ed.supply.limitAmps*1000).toPrecision(10))+" mA" : "CH1 sin colocar"
                        color:ed.hasSource ? ed.ink : ed.quiet
                    }
                    Caption {
                        objectName:"edAssemblyHint"
                        Layout.fillWidth:true
                        text:ed.drawingOnly.length ? "Sin armar: "+ed.drawingOnly.map(p => p.id).join(", ") :
                             ed.wideGlyphs ? "Al armar: OFF" : "Salida apagada al armar"
                        fontSizeMode:Text.HorizontalFit; minimumPixelSize:11
                        color:ed.drawingOnly.length ? ed.quiet : ed.accent
                        Accessible.name:ed.drawingOnly.length ? text : "Salida apagada al armar"
                        ToolTip.visible:(truncated || ed.wideGlyphs) && hintHover.hovered
                        ToolTip.text:Accessible.name
                        HoverHandler {id:hintHover}
                    }
                    RowLayout {
                        Layout.fillWidth:true
                        Act {
                            objectName:"edFindPin"
                            Layout.fillWidth:true
                            visible:ed.pieceCount>0 && !ed.tool
                            enabled:ed.canSearchPins
                            text:ed.compact ? "Pines" : "Ver pines"
                            Accessible.name:"Localizar un pin por nombre o contacto (Ctrl+K)"
                            ToolTip.visible:hovered; ToolTip.text:Accessible.name
                            onClicked:networkSearch.start(true)
                        }
                        Act {
                            objectName:"edNextWire"
                            Layout.fillWidth:true
                            visible:ed.wireCount>0 && !ed.ready
                            text:ed.compact ? "Cable" : "Ver cable"
                            Accessible.name:"Seleccionar el siguiente cable para nombrar la red o quitarlo"
                            ToolTip.visible:hovered; ToolTip.text:"Recorrer cables del dibujo"
                            onClicked:ed.selectWire((ed.selectedWire+1)%ed.wireCount)
                        }
                    }
                }
            }
        }
        Text {
            Layout.fillWidth:true
            Layout.minimumHeight:ed.compact ? 28 : 34
            objectName:"edMessage"
            text:ed.message || (ed.branchFromWire ? "Ramal desde "+ed.netTitle(ed.pendingPin)+" · Elija un pin libre. Esc cancela." : ed.pendingPin ? "Desde "+ed.pendingPin+" · Elija destino con Ctrl+K o pulse otro pin. Esc cancela." :
                 ed.tool ? ed.placement+"   ·   Haga clic para colocar o pulse Esc para cancelar." :
                 !ed.pieceCount ? "¿Ya tiene un montaje en la mesa? Use «Desde 3D» para traer sus conexiones." :
                 !ed.wires.length ? "Conecte dos pines con clic o Ctrl+K e Intro. Repita el par para quitar el cable." :
                 "Seleccione un cable para nombrar su red. El dibujo se guarda junto con el proyecto.")
            color:ed.warning ? ed.hot : ed.quiet
            font.family:ed.font.family
            font.pixelSize:ed.compact ? 12 : 13
            textFormat:Text.PlainText; wrapMode:Text.WordWrap; verticalAlignment:Text.AlignVCenter
        }
        RowLayout {
            Layout.fillWidth:true
            Act {
                objectName:"edUndoBoard"; text:ed.tight ? "Revertir" : ed.narrow ? "Deshacer 3D" : "Deshacer montaje"
                enabled:ed.canRevert; onClicked:ed.revertBuild()
            }
            Act { objectName:"edZoomOut"; text:"−"; ToolTip.visible:hovered; ToolTip.text:"Alejar lienzo (Ctrl+Rueda)"; onClicked:ed.setZoom(ed.viewZoom - 0.15) }
            Act { objectName:"edZoomReset"; text:Math.round(ed.viewZoom*100)+"%"; ToolTip.visible:hovered; ToolTip.text:"Restablecer vista 100%"; onClicked:ed.resetViewport() }
            Act { objectName:"edZoomIn"; text:"+"; ToolTip.visible:hovered; ToolTip.text:"Acercar lienzo (Ctrl+Rueda)"; onClicked:ed.setZoom(ed.viewZoom + 0.15) }
            Item { Layout.fillWidth:true }
            Act {
                visible: ed.offerBranches
                objectName:"edPreviewLegs"; text:"Ramas R"
                Accessible.name:"Vista previa de resistores en ramas independientes"
                ToolTip.visible:hovered
                ToolTip.text:"Dos o más ramas de CH1+ a CH1−, hasta ocho resistores en total. Sin uniones entre ramas."
                onClicked:ed.preview(true)
            }
            Act {
                objectName:"edPcb"; text:ed.narrow ? "PCB" : "Diseñar PCB"
                primary:ed.drawingOnly.length>0
                visible:ed.pcbAvailable; enabled:ed.pieceCount>0 && !ed.pendingPin
                Accessible.name:"Diseñar PCB desde este esquema"
                onClicked:ed.openPcb()
            }
            Act { objectName:"edPreview"; text:ed.tight ? "Revisar" : "Vista previa"; primary:!ed.ready && ed.pieceCount>0 && (!ed.pcbAvailable || !ed.drawingOnly.length); onClicked:ed.preview() }
            Act { objectName:"edApply"; text:ed.tight ? "Armar" : "Aplicar en 3D"; primary:true; enabled:ed.ready; onClicked:ed.apply() }
        }
    }
}

