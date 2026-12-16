pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs as Files

// Two copper faces, top-view coordinates in mm. A pad key references the
// original netlist; placing a footprint or drawing a trace never edits it.
Dialog {
    id: pcb
    required property var labBridge
    property var drawingEditor: null
    property bool darkTheme: true
    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.max(400, parent.width - (parent.width > 900 ? 32 : 8))
    height: Math.max(350, parent.height - (parent.height > 600 ? 32 : 8))
    padding: 0
    modal: true
    focus: true
    closePolicy: Popup.NoAutoClose
    readonly property bool compact: width < 975
    readonly property bool small: width < 760
    onDarkThemeChanged: Qt.callLater(refresh)
    readonly property color laminate: darkTheme ? "#192431" : "#202b3b"
    readonly property color gridInk: darkTheme ? "#394b5d" : "#46576a"
    readonly property color frontCopper: "#ff685c"
    readonly property color backCopper: "#72a6ff"
    readonly property color paper: darkTheme ? "#182433" : "#ffffff"
    readonly property color strip: darkTheme ? "#202f41" : "#eff4f8"
    readonly property color rule: darkTheme ? "#40536a" : "#cedae4"
    readonly property color ink: darkTheme ? "#f1f7fd" : "#10263a"
    readonly property color quiet: darkTheme ? "#bdcddd" : "#405a71"
    readonly property color accent: darkTheme ? "#83d6ff" : "#065b92"
    readonly property color tint: darkTheme ? "#164d70" : "#d9efff"
    readonly property color warn: darkTheme ? "#ffbe99" : "#9f330e"
    readonly property color good: darkTheme ? "#85e8bc" : "#00633e"
    background: Rectangle { color: pcb.paper; radius: 9; border.color: pcb.rule }

    property var design: ({width:80,height:50,placements:[],tracks:[],revision:"",source:"bench"})
    property var parts: []
    property var review: ({ok:false,ready:false,issues:[],airwires:[],unplaced:0,unrouted:0,
                           disconnected:0,singletonNets:0,copperLength:0})
    readonly property var mounting: review.mounting ||
        ({known:0,unknown:0,placed:0,count:0,conflicts:[],affected:[]})
    property var pendingChanges: null
    property string ecoStatus: ""
    property var issueFocus: null
    readonly property bool canLocate: !stale && !startPad && !keyboardPositioning && !!review.locations
                                       && review.locations.length===review.issues.length
    onDesignChanged: issueFocus=null
    onStaleChanged: if (stale) issueFocus=null
    property var history: []
    property var future: []
    property bool wasDrawing: false
    property bool detached: false
    property bool dirty: false
    property bool stale: false
    property string selected: ""
    property int selectedTrace: -1
    property string startPad: ""
    property var bends: []
    property bool routing: false
    property int bendStyle: 0
    property bool bendFlipped: false
    property string hoverPad: ""
    property string pointed: ""
    property var cursor: ({x:10,y:10})
    property bool overBoard: false
    property bool keyboardPositioning: false
    property string message: ""
    property bool warning: false
    property real zoom: 1
    property real shiftX: 0
    property real shiftY: 0
    property int pendingTurn: 0
    property bool showAir: true
    property bool showFront: true
    property bool showBack: true
    property bool showLabels: true
    property bool showCourtyard: true
    property int face: 0
    property int traceSize: 1
    property int gridIndex: 1
    property int copperLayerOption: 0 // 0=2L, 1=4L, 2=6L, 3=8L
    readonly property int copperLayers: [2, 4, 6, 8][copperLayerOption]
    readonly property var impedanceInfo: labBridge ? labBridge.pcbImpedanceSummary(copperLayers, traceWidth, 0.18) : ({})
    readonly property string layer: face === 0 ? "F.Cu" : "B.Cu"
    readonly property real traceWidth: [0.2,0.3,0.5,0.8,1.0,1.5,2.0][traceSize]
    readonly property real grid: [0.25,0.5,1,1.27,2.54][gridIndex]
    readonly property bool hasDrawing: !!drawingEditor && (drawingEditor.parts || []).length > 0
    readonly property var selectedPart: partFor(selected)
    readonly property var footprintOptions: selectedPart && design.source==="drawing" && !selectedPart.source
                                         ? labBridge.kicadFootprintsForKind(selectedPart.kind) : []
    readonly property var selectedPlace: positionFor(selected)
    readonly property var trace: design.tracks[selectedTrace] || null
    readonly property var activePad: padFor(startPad || hoverPad || pointed || (trace ? trace.from : ""))
    readonly property string activeNet: activePad ? activePad.net : ""
    readonly property string sourceName: design.source === "drawing" ? (detached ? "Esquema guardado" : "Esquema 2D") : "Mesa 3D"
    readonly property bool canExport: review.ok && review.ready && !stale && !startPad
    readonly property real scaleMm: Math.max(0.1,Math.min((board.width-62)/design.width,(board.height-80)/design.height))*zoom
    readonly property real leftMm: (board.width-design.width*scaleMm)/2+shiftX
    readonly property real topMm: (board.height-design.height*scaleMm)/2+shiftY
    readonly property bool canUndo: bends.length || startPad || history.length
    readonly property string guide: !parts.length ? "Agregue símbolos en el esquema 2D o piezas en la mesa 3D."
        : routing ? (startPad ? "Seleccione otro pad de " + padName(activePad) + " o marque un quiebre. Esc cancela."
                              : "Seleccione el primer pad. Los destinos de su red se iluminan.")
        : selected ? "Coloque " + selected + " con clic o flechas y Entrar. R gira · Esc suelta."
        : trace ? "Pista seleccionada. Cambie la cara o el ancho en el inspector."
        : "Elija una huella y haga clic en la placa. Arrastre para moverla."

    function copy(obj) { return JSON.parse(JSON.stringify(obj)) }
    function padName(pad) { return !pad ? "" : (pad.label ? pad.label+" ("+pad.net+")" : pad.net || "Aislado") }
    function note(text, isError) { message = text; warning = !!isError }
    function partFor(ref) { return ref ? (parts.find(p => p.ref === ref) || null) : null }
    function positionFor(ref) { return ref ? (design.placements.find(p => p.ref === ref) || null) : null }
    function padFor(key) {
        if (!key) return null
        const part = partFor(key.split(".")[0])
        return part ? part.pads.find(p => p.key === key) || null : null
    }
    function localPoint(p, dx, dy) {
        const ux=[1,0,-1,0][p.turn], uy=[0,1,0,-1][p.turn]
        return Qt.point(p.x+ux*dx-uy*dy,p.y+uy*dx+ux*dy)
    }
    function padAt(p, i) {
        const part = partFor(p.ref)
        const pad=part.pads[i]
        return localPoint(p,pad.offsetX===undefined ? i*part.pitch : pad.offsetX,pad.offsetY || 0)
    }
    function boundsOf(p, part) {
        const box={x0:p.x,y0:p.y,x1:p.x,y1:p.y}
        for (let i=0;i<part.pads.length;++i) {
            const q=padAt(p,i)
            box.x0=Math.min(box.x0,q.x); box.y0=Math.min(box.y0,q.y)
            box.x1=Math.max(box.x1,q.x); box.y1=Math.max(box.y1,q.y)
        }
        return box
    }
    function wrongFace(key) {
        if (!key || layer!=="B.Cu") return false
        const part=partFor(key.split(".")[0])
        if (!part || part.drill!==0) return false
        note("El pad SMD "+key+" solo conecta en F.Cu. Elija la cara superior.",true)
        return true
    }
    function padPoint(key) {
        if (!key) return null
        const p = positionFor(key.split(".")[0])
        if (!p) return null
        const i = partFor(p.ref).pads.findIndex(item => item.key === key)
        return i < 0 ? null : padAt(p,i)
    }
    function toPixel(x,y) { return Qt.point(leftMm + scaleMm*x, topMm + scaleMm*y) }
    function pixel(p) { return toPixel(p.x,p.y) }
    function millimetres(x,y) { return Qt.point((x-leftMm)/scaleMm,(y-topMm)/scaleMm) }
    function snap(x) { return Math.round(Math.round(x/grid)*grid*10000)/10000 }
    function gridPoint(p) { return {x:snap(p.x),y:snap(p.y)} }
    function inside(p) { return p.x>=0 && p.y>=0 && p.x<=design.width && p.y<=design.height }
    function refresh() { if (board.available) board.requestPaint() }
    function refit() {
        if (issueFocus) { issueFocus=null; note("") }
        zoom=1; shiftX=0; shiftY=0; refresh()
    }
    // A filter only inspects placed copper. Through-hole pads occur once,
    // even when both faces are visible. Never infer a net from the display name.
    readonly property bool canFilter: !stale && !startPad && !keyboardPositioning &&
                                      !pointer.dragRef && !pointer.panning && design.placements.length>0
    readonly property bool filterActive: !!issueFocus && issueFocus.kind==="filter"
    onShowFrontChanged: if (filterActive) refit()
    onShowBackChanged: if (filterActive) refit()
    function visibleCopper() {
        const rows=[], placed=new Set(design.placements.map(p=>p.ref)), pads=new Map()
        if (!showFront && !showBack) return rows
        for (const part of parts) {
            if (!placed.has(part.ref)) continue
            for (const p of part.pads) {
                pads.set(p.key,p)
                const smd=part.drill===0
                if (smd && !showFront) continue
                rows.push({pad:p.key,track:-1,layer:smd ? "F.Cu" : "*.Cu",net:p.net,alias:p.label || "",
                           title:"Pad "+p.key+"  ·  "+padName(p)+(smd ? "  ·  SMD · F.Cu" : "  ·  Pasante")})
            }
        }
        for (let i=0; i<design.tracks.length; ++i) {
            const t=design.tracks[i], p=pads.get(t.from)
            if (!p || !pads.has(t.to) || !(t.layer==="F.Cu" ? showFront : t.layer==="B.Cu" && showBack)) continue
            rows.push({pad:"",track:i,layer:t.layer,net:p.net,alias:p.label || "",
                       title:"Pista "+(i+1)+"  ·  "+t.from+" → "+t.to+"  ·  "+padName(p)+"  ·  "+t.layer})
        }
        return rows
    }
    function locateCopper(row) {
        if (!canFilter || !row) return
        let point=padPoint(row.pad)
        if (row.track>=0) {
            // A bounding-box centre can be in empty space on a bent trace.
            // Centre on the longest actual copper segment instead.
            const t=design.tracks[row.track]
            if (!t || t.layer!==row.layer || !(t.layer==="F.Cu" ? showFront : showBack)) return
            const points=pathPoints(t)
            let longest=0
            for (let i=1; i<points.length; ++i) {
                const a=points[i-1], b=points[i]
                if (!a || !b) return
                const length=Math.hypot(a.x-b.x,a.y-b.y)
                if (length>longest) {
                    longest=length
                    point=Qt.point((a.x+b.x)/2,(a.y+b.y)/2)
                }
            }
        }
        if (!point) return
        const target={kind:"filter",layer:row.layer,pad:row.pad,track:row.track,net:row.net,
                      x:point.x,y:point.y}
        centreOn(target,row.title,false)
    }
    function issueAddress(target) {
        if (!target || !target.kind) return "Sin ubicación en el plano"
        const faceName=target.kind==="filter" ? "" : (target.layer || "Soporte de la huella")+"  ·  "
        return faceName+"X "+target.x.toFixed(2).replace(".",",")+"  /  Y "
                +target.y.toFixed(2).replace(".",",")+" mm"
    }
    function locateIssue(index) {
        if (!canLocate) return
        const target=review.locations[index]
        if (!target || !target.kind || !isFinite(target.x) || !isFinite(target.y)) return
        if (target.layer==="F.Cu") showFront=true
        else if (target.layer==="B.Cu") showBack=true
        centreOn(target,review.issues[index],true)
    }
    function centreOn(target,description,isError) {
        // Navigation is not an edit: keep the selected footprint or trace.
        issueFocus=target
        cursor={x:target.x,y:target.y}
        overBoard=false
        zoom=Math.min(32,Math.max(2.5,zoom,15*zoom/scaleMm))
        // Center after the footer and dialog have settled, including narrow windows.
        note(description+"  ·  "+issueAddress(target)+"  ·  Inicio: ver la placa.",isError)
        Qt.callLater(function() {
            if (!pcb.visible || !pcb.issueFocus || pcb.issueFocus.x!==target.x || pcb.issueFocus.y!==target.y) return
            pcb.shiftX=(pcb.design.width/2-target.x)*pcb.scaleMm
            pcb.shiftY=(pcb.design.height/2-target.y)*pcb.scaleMm
            board.forceActiveFocus(Qt.TabFocusReason)
            pcb.refresh()
        })
    }
    function zoomAt(x,y,k) {
        const original=millimetres(x,y)
        zoom=Math.max(.55, Math.min(32, zoom*k))
        const current=pixel(original)
        shiftX+=x-current.x
        shiftY+=y-current.y
        refresh()
    }
    function clearPointer() {
        if (issueFocus) { issueFocus=null; note("") }
        keyboardPositioning=false
        selected=""; selectedTrace=-1; pointed=""; hoverPad=""; pendingTurn=0
        startPad=""; bends=[]; refresh()
    }
    function tool(route) {
        clearPointer(); routing=route; note("")
        if (route) {
            if (face===0) showFront=true
            else showBack=true
        }
        board.forceActiveFocus()
    }
    function snapshot() { return {design:design,parts:parts,detached:detached} }
    function remember() {
        if (design.revision) history=history.slice(-39).concat([snapshot()])
        future=[]
    }
    function restore(frame) {
        design=frame.design; parts=frame.parts; detached=frame.detached
        clearPointer(); dirty=true; checkOrigin(); refresh()
    }
    function undo() {
        if (bends.length) { bends=bends.slice(0,-1); note(""); refresh(); return }
        if (startPad) { startPad=""; note(""); refresh(); return }
        if (!history.length) return
        future=future.concat([snapshot()])
        const frame=history[history.length-1]
        history=history.slice(0,-1)
        restore(frame)
    }
    function redo() {
        if (!future.length || startPad) return
        history=history.concat([snapshot()])
        const frame=future[future.length-1]
        future=future.slice(0,-1)
        restore(frame)
    }
    function drawing() {
        const next=copy({parts:drawingEditor ? drawingEditor.parts : [],
                     wires:drawingEditor ? drawingEditor.wires : [],
                     netLabels:drawingEditor ? drawingEditor.netLabels || {} : {}})
        // A package choice belongs to this PCB only, not to the breadboard
        // or a second drawing that happens to use the same reference.
        if (design.source==="drawing" && !detached && design.drawing.footprints) {
            const fp=design.drawing.footprints
            next.footprints={}
            for (const p of next.parts) {
                if (typeof fp[p.id]==="string" && design.drawing.parts.some(old=>old.id===p.id && old.kind===p.kind))
                    next.footprints[p.id]=fp[p.id]
            }
        }
        return next
    }
    function setDrawingFootprint(fp) {
        if (!selectedPart || selectedPart.source || stale || design.source!=="drawing") return
        const next=copy(design), id=selectedPart.id
        const selection=next.drawing.footprints || {}
        if (fp) selection[id]=fp
        else delete selection[id]
        next.drawing.footprints=selection
        const src=labBridge.pcbDesignFromDrawing(next.drawing)
        if (!src.ok) { note(src.error,true); return }
        if (src.revision===next.revision) return
        next.revision=src.revision
        if (edit(next,selected+" · Huella actualizada. Revise la separación entre pistas.")) {
            parts=src.parts
            board.forceActiveFocus(); refresh()
        }
    }
    function packageTitle(fp) {
        const name=fp.split(":").pop()
        const cp=name.match(/^CP_Radial_D([0-9.]+)mm_P([0-9.]+)mm$/)
        if (cp) return "CP Ø"+String(Number(cp[1])).replace(".",",")
                    +" · paso "+String(Number(cp[2])).replace(".",",")+" mm"
        const pitch=name.match(/_P([0-9.]+)mm/)
        return pitch ? name.split("_").slice(0,2).join(" ")+" · "+pitch[1]+" mm" : name.replace(/_/g," ")
    }
    function checkOrigin() {
        const r=labBridge.inspectPcbDesign(design)
        if (r.ok) review=r
        stale=!r.ok
        if (design.source==="drawing" && !detached) {
            const now=labBridge.pcbDesignFromDrawing(drawing())
            stale=stale || !now.ok || now.revision!==design.revision
        }
        if (stale) note("El origen cambió. Actualice desde " + sourceName + " para revisar las pistas.",true)
        else note("")
        refresh()
        return !stale
    }

    function canonical(obj) {
        if (Array.isArray(obj)) return "["+obj.map(v=>canonical(v)).join(",")+"]"
        if (obj && typeof obj==="object")
            return "{"+Object.keys(obj).sort().map(k=>JSON.stringify(k)+":"+canonical(obj[k])).join(",")+"}"
        return JSON.stringify(obj)
    }
    function partition(list) {
        const groups=new Map()
        for (const p of list) for (const q of p.pads) {
            const key=q.net || q.key
            if (!groups.has(key)) groups.set(key,[])
            groups.get(key).push(q.key)
        }
        return Array.from(groups.values()).map(g=>g.sort().join(", ")).sort()
    }
    function prepareSource(useDrawing) {
        const d=useDrawing ? drawing() : null
        const src=useDrawing ? labBridge.pcbDesignFromDrawing(d) : labBridge.pcbDesignSource()
        if (!src.ok) return {error:src.error}
        const next={revision:src.revision,source:src.source,width:design.width,height:design.height,placements:[],tracks:[]}
        if (useDrawing) next.drawing=d
        const fresh=new Map(src.parts.map(p=>[p.ref,p])), fits=new Set(), keep=new Map()
        const removed=[], added=[], modified=[], dropped=[], kept=[], geometry=[], rows=[]
        const samePins=(a,b)=>a && b && a.id===b.id && a.kind===b.kind &&
              a.pads.length===b.pads.length && a.pads.every((q,i)=>q.number===b.pads[i].number && q.role===b.pads[i].role)
        for (const p of parts) {
            const match=fresh.get(p.ref)
            if (samePins(p,match)) {
                fits.add(p.ref)
                if (p.footprint!==match.footprint || p.pitch!==match.pitch || p.value!==match.value) {
                    modified.push(p.ref)
                    rows.push("Modificar · "+p.ref+" · "+match.value+
                              (p.footprint!==match.footprint || p.pitch!==match.pitch ? " · cambia la huella o el paso de los terminales" : ""))
                }
            } else {
                removed.push(p.ref)
                rows.push("Retirar · "+p.ref+(positionFor(p.ref) ? " · pierde su colocación" : ""))
            }
        }
        for (const p of src.parts) if (!fits.has(p.ref)) {
            added.push(p.ref)
            rows.push("Incorporar · "+p.ref+" · sin colocar")
        }
        for (const p of design.placements) if (fits.has(p.ref)) {
            next.placements.push(p)
            geometry.push({ref:p.ref,x:p.x,y:p.y,turn:p.turn,side:"F.Cu"})
            const mm=n=>String(n).replace(".",",")
            rows.push("Conservar colocación · "+p.ref+" · X "+mm(p.x)+" / Y "+mm(p.y)+
                      " mm · "+(90*p.turn)+"° · cara superior")
            for (const q of fresh.get(p.ref).pads) keep.set(q.key,q.net)
        }
        for (const t of design.tracks) {
            const row={from:t.from,to:t.to,layer:t.layer}
            if (keep.get(t.from) && keep.get(t.from)===keep.get(t.to)) {
                kept.push(row); next.tracks.push(t)
            } else {
                dropped.push(row)
                rows.push("Retirar pista · "+t.from+" → "+t.to+" · "+t.layer)
            }
        }
        const before=partition(parts), after=partition(src.parts)
        const gone=before.filter(g=>!after.includes(g)), incoming=after.filter(g=>!before.includes(g))
        for (const g of gone) rows.push("Red anterior · "+g)
        for (const g of incoming) rows.push("Red resultante · "+g)
        if (kept.length) rows.push("Conservar · "+kept.length+" pistas compatibles; sus extremos siguen a sus terminales")
        if (!rows.length) rows.push("No cambian las conexiones ni la colocación.")
        const r=labBridge.inspectPcbDesign(next)
        if (!r.ok) return {error:r.error}
        const token=canonical({base:design,detached:detached,source:src.source,revision:src.revision,next:next})
        return {source:src.source,removed:removed,added:added,modified:modified,changedNets:{before:gone,after:incoming},
                dropped:dropped,kept:kept,geometry:geometry,rows:rows,validated:false,token:token,review:r,next:next,parts:src.parts}
    }
    function commitSource(plan) {
        const previous=!!design.revision
        remember(); design=plan.next; parts=plan.parts; review=plan.review
        detached=false; stale=false; dirty=previous
        tool(false); refit()
        if (plan.removed.length || plan.dropped.length)
            note("Actualización aplicada · "+plan.removed.length+" piezas y "+plan.dropped.length+" pistas retiradas. Puede deshacer.",true)
        else note("Placa actualizada. Revise las uniones pendientes antes de exportar.")
    }
    function fromSource(useDrawing) {
        const plan=prepareSource(useDrawing)
        if (plan.error) { note(plan.error,true); return }
        if (plan.next.revision===design.revision && design.source===plan.source && !detached) {
            checkOrigin(); note("La placa ya coincide con " + sourceName + "."); return
        }
        if (design.revision && (design.placements.length || design.tracks.length || detached ||
                (design.drawing && Object.keys(design.drawing.footprints || {}).length))) {
            ecoStatus=""
            pendingChanges=plan
            changeList.open()
        } else commitSource(plan)
    }
    function validateChanges(applyNow) {
        if (!pendingChanges || (applyNow && !pendingChanges.validated)) return
        const plan=prepareSource(pendingChanges.source==="drawing")
        if (plan.error) {
            pendingChanges=Object.assign({},pendingChanges,{validated:false})
            ecoStatus=plan.error
        } else if (plan.token!==pendingChanges.token) {
            pendingChanges=plan
            ecoStatus="Cambió el origen o la placa. Revise y valide la nueva lista."
        } else if (applyNow) {
            changeList.close()
            commitSource(plan)
        } else {
            pendingChanges=Object.assign({},plan,{validated:true})
            ecoStatus=plan.review.ready ? "Cambios comprobados. Aún no se aplicaron." :
                                         "Cambios comprobados para el borrador. El resultado aún no se puede exportar."
        }
    }
    function openDrawing() { wasDrawing=true; open() }
    onOpened: {
        clearPointer(); routing=false
        if (design.revision) checkOrigin()
        if (wasDrawing || !design.revision) fromSource(wasDrawing)
        wasDrawing=false
        if (!pendingChanges) board.forceActiveFocus()
        refresh()
    }
    onClosed: clearPointer()

    function edit(next, feedback) {
        const check=labBridge.inspectPcbDesign(next)
        if (!check.ok) { note(check.error,true); return false }
        remember(); design=next; review=check; dirty=true
        note(feedback || "")
        refresh()
        return true
    }
    function choose(ref) {
        tool(false); selected=ref
        const p=positionFor(ref)
        pendingTurn=p ? p.turn : 0
        if (p) cursor={x:p.x,y:p.y}
        refresh()
    }
    function place(ref,x,y,turn) {
        if (!ref || stale) return
        const next=copy(design)
        const p={ref:ref,x:x,y:y,turn:turn}
        const index=next.placements.findIndex(item=>item.ref===ref)
        if (index<0) next.placements.push(p)
        else next.placements[index]=p
        if (edit(next)) { selected=ref; pendingTurn=turn; cursor={x:x,y:y}; refresh() }
    }
    function rotate() {
        if (!selected) return
        pendingTurn=(pendingTurn+1)%4
        if (selectedPlace) place(selected,selectedPlace.x,selectedPlace.y,pendingTurn)
        refresh()
    }
    function sizeBoard(key,n) {
        const next=copy(design)
        if (!isFinite(n) || n===next[key]) return
        next[key]=n
        if (edit(next)) refit()
    }
    function removeSelection() {
        const next=copy(design)
        let msg=""
        if (trace) next.tracks.splice(selectedTrace,1)
        else if (selectedPlace) {
            next.placements=next.placements.filter(p=>p.ref!==selected)
            next.tracks=next.tracks.filter(t=>!t.from.startsWith(selected+".") && !t.to.startsWith(selected+"."))
            msg=selected+" volvió a la lista. Pistas retiradas: "+(design.tracks.length-next.tracks.length)+". Deshacer para restaurar."
        } else return
        if (edit(next,msg)) clearPointer()
    }
    function updateTrace() {
        if (!trace || stale || wrongFace(trace.from) || wrongFace(trace.to)) return
        const next=copy(design)
        next.tracks[selectedTrace].layer=layer
        next.tracks[selectedTrace].width=traceWidth
        edit(next)
    }
    function nearestPad(p) {
        let best="",m=0
        for (const place of design.placements) {
            const part=partFor(place.ref)
            if (part.drill===0 && !showFront) continue
            for (let i=0;i<part.pads.length;++i) {
                const q=padAt(place,i), dist=Math.hypot(p.x-q.x,p.y-q.y)
                if (dist<=Math.max(8/scaleMm, Math.max(part.padWidth,part.padHeight)*.7) && (!best || dist<m)) {
                    best=part.pads[i].key; m=dist
                }
            }
        }
        return best
    }
    function partAt(p) {
        for (let i=design.placements.length-1;i>=0;--i) {
            const pos=design.placements[i],box=boundsOf(pos,partFor(pos.ref))
            if (p.x>=box.x0-2 && p.x<=box.x1+2 && p.y>=box.y0-2 && p.y<=box.y1+2) return pos.ref
        }
        return ""
    }
    function pathPoints(t) { return [padPoint(t.from)].concat(t.bends).concat([padPoint(t.to)]) }
    // bends stores user clicks only. Derive elbows once for preview and
    // commit, so the cue matches copper and Undo removes exactly one click.
    function previewPoints(origin, target, anchors, style, flipped) {
        const result=[origin]
        for (let i=0; i<=anchors.length; ++i) {
            const a=result[result.length-1], b=i===anchors.length ? target : anchors[i]
            const dx=b.x-a.x, dy=b.y-a.y, ax=Math.abs(dx), ay=Math.abs(dy)
            if (ax<1e-7 && ay<1e-7) continue
            if (style && ax>1e-7 && ay>1e-7) {
                if (style===2) result.push(flipped ? {x:a.x,y:b.y} : {x:b.x,y:a.y})
                else if (Math.abs(ax-ay)>1e-7) {
                    const run=Math.min(ax,ay)
                    const x=flipped ? a.x+Math.sign(dx)*run : b.x-Math.sign(dx)*run
                    const y=flipped ? a.y+Math.sign(dy)*run : b.y-Math.sign(dy)*run
                    result.push({x:Math.round(x*1e6)/1e6,y:Math.round(y*1e6)/1e6})
                }
            }
            result.push(b)
        }
        return result
    }
    function setBendStyle(style) {
        bendStyle=style
        board.forceActiveFocus()
        refresh()
    }
    function flipBend() {
        bendFlipped=!bendFlipped
        board.forceActiveFocus()
        refresh()
    }
    function traceAt(p) {
        let idx=-1, best=Infinity
        for (let i=0;i<design.tracks.length;++i) {
            const t=design.tracks[i]
            if ((t.layer==="F.Cu" && !showFront) || (t.layer==="B.Cu" && !showBack)) continue
            const points=pathPoints(t)
            for (let j=1;j<points.length;++j) {
                const a=points[j-1], b=points[j], dx=b.x-a.x, dy=b.y-a.y
                const k=Math.max(0,Math.min(1,((p.x-a.x)*dx+(p.y-a.y)*dy)/(dx*dx+dy*dy||1)))
                const distance=Math.hypot(p.x-a.x-k*dx,p.y-a.y-k*dy)
                if (distance<best && distance<t.width/2+5/scaleMm) {idx=i; best=distance}
            }
        }
        return idx
    }
    function selectTrace(i) {
        tool(false)
        selectedTrace=i; face=trace.layer==="F.Cu"?0:1
        const index=[0.2,0.3,0.5,0.8,1,1.5,2].indexOf(trace.width)
        if (index>=0) traceSize=index
        refresh()
    }
    function connectTo(key) {
        if (!key || stale) return
        if (issueFocus) { issueFocus=null; note(""); refresh() }
        const pad=padFor(key)
        if (!pad || !padPoint(key)) { note("Coloque esta huella primero.",true); return }
        if (!pad.net) { note(key+" está desconectado en el origen.",true); return }
        if (wrongFace(startPad) || wrongFace(key)) return
        if (!routing) tool(true)
        if (!startPad) { startPad=key; pointed=""; note(""); refresh(); return }
        if (startPad===key) { note("Elija otro pad de "+padName(pad)+".",true); return }
        const next=copy(design)
        const path=previewPoints(padPoint(startPad),padPoint(key),bends,bendStyle,bendFlipped)
        if (path.length<2) { note("Separe los pads antes de unirlos.",true); return }
        if (path.length>130) { note("Hasta 128 quiebres por pista. Deshaga un punto o use trazado libre.",true); return }
        next.tracks.push({from:startPad,to:key,layer:layer,width:traceWidth,bends:path.slice(1,-1)})
        if (edit(next)) {
            if (face===0) showFront=true
            else showBack=true
            startPad=""; bends=[]; refresh()
        }
    }
    function clickAt(p) {
        if (!inside(p)) { note("Elija un punto dentro del contorno.",true); return }
        const key=nearestPad(p)
        if (routing) {
            if (key) connectTo(key)
            else if (startPad) {
                if (bends.length>=128) { note("Límite de 128 quiebres por pista.",true); return }
                const at=gridPoint(p)
                const last=bends.length ? bends[bends.length-1] : padPoint(startPad)
                if (!inside(at)) { note("La rejilla deja este punto fuera de la placa.",true); return }
                if (Math.hypot(at.x-last.x,at.y-last.y)<1e-7) return
                bends=bends.concat([at]); note(""); refresh()
            } else note("Inicie la pista en un pad.",true)
            return
        }
        const hit=partAt(p)
        if (hit && (!selected || selectedPlace)) { choose(hit); pointed=key; return }
        const t=traceAt(p)
        if (t>=0 && (!selected || selectedPlace)) { selectTrace(t); return }
        if (selected) place(selected,snap(p.x),snap(p.y),pendingTurn)
        else clearPointer()
    }
    function cancelPcbTool() {
        if (issueFocus) refit()
        else if (startPad || routing || selected || trace) tool(false)
        else close()
    }
    function handleKey(event) {
        const k=event.key, control=event.modifiers & Qt.ControlModifier
        if (k===Qt.Key_Escape) cancelPcbTool()
        else if (control && k===Qt.Key_Z) undo()
        else if (control && k===Qt.Key_Y) redo()
        else if (control && k===Qt.Key_S) saveDraft.open()
        else if (control && k===Qt.Key_F && canFilter) copperFilter.open()
        else if (k===Qt.Key_R) rotate()
        else if (k===Qt.Key_X) tool(true)
        else if (k===Qt.Key_M) tool(false)
        else if (k===Qt.Key_Home) refit()
        else if (k===Qt.Key_D && !control && showIssues.visible && showIssues.enabled) issueList.open()
        else if (k===Qt.Key_Delete) removeSelection()
        else if (routing && k===Qt.Key_Space && (event.modifiers & Qt.ShiftModifier)) {
            if (bendStyle===0) setBendStyle(1)
            else flipBend()
        }
        else if (k===Qt.Key_Enter || k===Qt.Key_Return || k===Qt.Key_Space) {
            // A one-step move often ends inside the original courtyard.
            // Hit testing would select the same part and snap back to it.
            if (keyboardPositioning && selected && !routing) {
                place(selected,cursor.x,cursor.y,pendingTurn)
                keyboardPositioning=false; refresh()
            } else clickAt(cursor)
        }
        else if (k===Qt.Key_Left || k===Qt.Key_Right || k===Qt.Key_Up || k===Qt.Key_Down) {
            const step=grid*((event.modifiers & Qt.ShiftModifier) ? 5 : 1)
            keyboardPositioning=!!selected && !routing
            cursor={x:Math.max(0,Math.min(design.width,snap(cursor.x+step*(k===Qt.Key_Left?-1:k===Qt.Key_Right?1:0)))),
                    y:Math.max(0,Math.min(design.height,snap(cursor.y+step*(k===Qt.Key_Up?-1:k===Qt.Key_Down?1:0))))}
            overBoard=true; hoverPad=nearestPad(cursor); refresh()
        } else return
        event.accepted=true
    }
    function save(url, boardFile) {
        const suffix=boardFile ? ".kicad_pcb" : ".tecpcb"
        if (!url.toString().toLowerCase().endsWith(suffix)) { note("La extensión debe ser "+suffix+".",true); return }
        if (boardFile && !checkOrigin()) return
        const payload = (boardFile && copperLayers >= 4) ? Object.assign({}, design, {copperLayers: copperLayers}) : design
        const ok=labBridge.savePcbDesign(url.toString(),payload)
        if (ok && !boardFile) dirty=false
        note(labBridge.statusNotice,!ok)
    }
    Files.FileDialog {
        id: saveDraft; title: "Guardar borrador editable"; fileMode: Files.FileDialog.SaveFile
        nameFilters: ["Placa del laboratorio (*.tecpcb)"]; defaultSuffix: "tecpcb"
        onAccepted: pcb.save(selectedFile,false)
    }
    Files.FileDialog {
        id: exportBoard; title: "Exportar placa KiCad"; fileMode: Files.FileDialog.SaveFile
        nameFilters: ["Placa KiCad (*.kicad_pcb)"]; defaultSuffix: "kicad_pcb"
        onAccepted: pcb.save(selectedFile,true)
    }
    Files.FolderDialog {
        id: exportGerberDir; title: "Seleccionar carpeta para Gerber RS-274X + NC-Drill"
        onAccepted: {
            const payload = Object.assign({}, design, {copperLayers: copperLayers})
            const res = labBridge.exportPcbGerberDrill(selectedFolder.toString(), payload)
            note(res.ok ? labBridge.statusNotice : (res.error || "Error al exportar Gerber/Drill"), !res.ok)
        }
    }
    Files.FileDialog {
        id: openDraft; title: "Abrir borrador editable"; fileMode: Files.FileDialog.OpenFile
        nameFilters: ["Placa del laboratorio (*.tecpcb)"]
        onAccepted: {
            const r=pcb.labBridge.loadPcbDesign(selectedFile.toString())
            if (!r.ok) { pcb.note(r.error,true); return }
            pcb.remember(); pcb.design=r.design; pcb.parts=r.parts; pcb.review=r.review
            pcb.dirty=false; pcb.stale=false; pcb.detached=r.design.source==="drawing"
            pcb.tool(false); pcb.refit()
            pcb.note(pcb.detached ? "Copia del esquema guardado. No cambia el esquema abierto." : "Placa vinculada al montaje actual.")
        }
    }

    Popup {
        id: copperFilter
        objectName: "pcbFilterPanel"
        parent: Overlay.overlay
        anchors.centerIn: parent
        popupType: Popup.Item
        enter: Transition {}
        exit: Transition {}
        width: Math.min(570,pcb.width-24)
        height: Math.min(480,pcb.height-28)
        padding: 14
        modal: true; focus: true
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
        background: Rectangle { radius: 10; color: pcb.paper; border.color: pcb.rule }
        property int objectType: 0
        property string surface: ""
        property var pending: null
        readonly property var copper: visible && pcb.canFilter ? pcb.visibleCopper() : []
        readonly property var matches: {
            const key=filterNet.text.trim()
            return copper.filter(row=>
                (objectType===0 || (objectType===1 ? row.track<0 : row.track>=0)) &&
                (!surface || row.layer==="*.Cu" || row.layer===surface) &&
                (!key || row.net===key || row.alias===key))
        }
        function resetQuery() {
            objectType=0; surface=""; filterNet.clear()
            filterNet.forceActiveFocus(Qt.TabFocusReason)
        }
        function go(index) {
            if (!pcb.canFilter || !matches[index]) return
            pending=matches[index]
            close()
        }
        onAboutToShow: pending=null
        onOpened: resetQuery()
        onClosed: if (pending) pcb.locateCopper(pending)
        contentItem: ColumnLayout {
            spacing: 6
            RowLayout {
                Caption { text: "Filtrar cobre visible"; color: pcb.ink; font.pixelSize: 16; font.bold: true }
                Tool { objectName: "pcbFilterClose"; text: "Cerrar"; hint: "Volver sin localizar (Esc)"; onClicked: copperFilter.close() }
            }
            RowLayout {
                Caption { text: "Objeto"; Layout.preferredWidth: 55; Layout.fillWidth: false }
                FilterChoice { objectName: "pcbFilterAll"; text: "Todos"; active: copperFilter.objectType===0; onClicked: copperFilter.objectType=0 }
                FilterChoice { objectName: "pcbFilterPads"; text: "Pads"; active: copperFilter.objectType===1; onClicked: copperFilter.objectType=1 }
                FilterChoice { objectName: "pcbFilterTracks"; text: "Pistas"; active: copperFilter.objectType===2; onClicked: copperFilter.objectType=2 }
            }
            RowLayout {
                Caption { text: "Capa"; Layout.preferredWidth: 55; Layout.fillWidth: false }
                FilterChoice { objectName: "pcbFilterBoth"; text: "Visibles"; active: !copperFilter.surface; onClicked: copperFilter.surface="" }
                FilterChoice { objectName: "pcbFilterFront"; text: "F.Cu"; enabled: pcb.showFront; hint: "Superior"; active: copperFilter.surface==="F.Cu"; onClicked: copperFilter.surface="F.Cu" }
                FilterChoice { objectName: "pcbFilterBack"; text: "B.Cu"; enabled: pcb.showBack; hint: "Inferior"; active: copperFilter.surface==="B.Cu"; onClicked: copperFilter.surface="B.Cu" }
            }
            RowLayout {
                Caption { text: "Red"; Layout.preferredWidth: 55; Layout.fillWidth: false }
                TextField {
                    id: filterNet
                    objectName: "pcbFilterNet"
                    Layout.fillWidth: true; Layout.preferredHeight: 34
                    color: pcb.ink; placeholderTextColor: pcb.quiet
                    placeholderText: "Red o etiqueta exacta"
                    selectByMouse: true
                    Accessible.name: placeholderText
                    Accessible.description: "Vacío: todas las redes. Flecha abajo para recorrer resultados; Entrar para localizar."
                    background: Rectangle {
                        color: pcb.strip; radius: 5; border.color: filterNet.activeFocus ? pcb.accent : pcb.rule
                        border.width: filterNet.activeFocus ? 2 : 1
                    }
                    Keys.onDownPressed: {
                        if (filterRows.count) {
                            filterRows.currentIndex=0
                            filterRows.forceActiveFocus(Qt.TabFocusReason)
                        }
                    }
                    onAccepted: copperFilter.go(0)
                }
                Tool { objectName: "pcbFilterClear"; text: "Limpiar"; hint: "Mostrar todo el cobre visible"; onClicked: copperFilter.resetQuery() }
            }
            Caption {
                objectName: "pcbFilterSummary"
                color: filterRows.count ? pcb.quiet : pcb.warn
                text: !pcb.showFront && !pcb.showBack ? "Active una capa de cobre en el inspector."
                    : !filterRows.count ? "Sin coincidencias. Revise la red y las capas visibles."
                    : (filterRows.count===1 ? "1 resultado" : filterRows.count+" resultados")+"  ·  Seleccione para localizar."
            }
            ListView {
                id: filterRows
                objectName: "pcbFilterResults"
                Layout.fillWidth: true; Layout.fillHeight: true
                clip: true; spacing: 3
                model: copperFilter.matches
                keyNavigationEnabled: true; activeFocusOnTab: true
                highlightMoveDuration: 0
                ScrollBar.vertical: ScrollBar {}
                Accessible.name: "Resultados de cobre. Use las flechas y pulse Entrar para localizar."
                Keys.onReturnPressed: copperFilter.go(currentIndex)
                Keys.onEnterPressed: copperFilter.go(currentIndex)
                Keys.onSpacePressed: copperFilter.go(currentIndex)
                delegate: ItemDelegate {
                    id: hit
                    required property var modelData
                    required property int index
                    objectName: "pcbFilterRow"+index
                    width: filterRows.width-12
                    height: Math.max(36,hitText.implicitHeight+16)
                    padding: 8; focusPolicy: Qt.NoFocus
                    text: modelData.title
                    Accessible.name: text
                    onClicked: copperFilter.go(index)
                    background: Rectangle {
                        radius: 5
                        color: hit.hovered || hit.ListView.isCurrentItem ? pcb.tint : pcb.strip
                        border.color: hit.ListView.isCurrentItem && filterRows.activeFocus ? pcb.accent : pcb.rule
                        border.width: hit.ListView.isCurrentItem && filterRows.activeFocus ? 2 : 1
                    }
                    contentItem: Text {
                        id: hitText
                        text: hit.text; textFormat: Text.PlainText; wrapMode: Text.Wrap
                        font.pixelSize: 13; color: pcb.ink
                        verticalAlignment: Text.AlignVCenter
                    }
                }
            }
        }
    }

    // These are the actual blocking issues of the current layout. Mounting
    // advisories remain independent (the violet F.CrtYd overlay and inspector).
    Popup {
        id: issueList
        objectName: "pcbIssueList"
        property int pendingIndex: -1
        onAboutToShow: pendingIndex=-1
        onClosed: if (pendingIndex>=0) pcb.locateIssue(pendingIndex)
        enter: Transition {}
        exit: Transition {}
        parent: Overlay.overlay
        anchors.centerIn: parent
        popupType: Popup.Item
        width: Math.min(620,pcb.width-24)
        height: Math.min(pcb.height-32,460,120+pcb.review.issues.length*88)
        padding: 14
        modal: true; focus: true
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
        background: Rectangle { radius: 10; color: pcb.paper; border.color: pcb.rule }
        onOpened: {
            issueRows.currentIndex=0
            issueRows.positionViewAtBeginning()
            issueRows.forceActiveFocus(Qt.TabFocusReason)
        }
        function go(index) {
            if (!pcb.canLocate || index<0 || index>=pcb.review.locations.length || !pcb.review.locations[index].kind) return
            pendingIndex=index
            close()
        }
        contentItem: ColumnLayout {
            spacing: 6
            RowLayout {
                Layout.fillWidth: true
                Caption { text: "Incidencias de la placa"; color: pcb.ink; font.pixelSize: 16; font.bold: true }
                Tool { text: "Cerrar"; hint: "Volver sin cambiar la vista (Esc)"; onClicked: issueList.close() }
            }
            Caption {
                text: pcb.review.issuesTruncated
                    ? "Se muestran las primeras 64. Seleccione una fila para localizarla."
                    : "Seleccione una fila para localizarla. Estas incidencias impiden exportar."
            }
            ListView {
                id: issueRows
                objectName: "pcbIssuesView"
                Layout.fillWidth: true; Layout.fillHeight: true
                clip: true; spacing: 4
                model: issueList.visible ? pcb.review.issues : []
                keyNavigationEnabled: true
                highlightMoveDuration: 0
                ScrollBar.vertical: ScrollBar {}
                Accessible.name: "Incidencias. Use las flechas y pulse Entrar para localizar."
                Keys.onReturnPressed: event => { event.accepted=true; issueList.go(currentIndex) }
                Keys.onEnterPressed: event => { event.accepted=true; issueList.go(currentIndex) }
                Keys.onSpacePressed: event => { event.accepted=true; issueList.go(currentIndex) }
                delegate: ItemDelegate {
                    id: issueRow
                    required property string modelData
                    required property int index
                    readonly property var target: (pcb.review.locations || [])[index]
                    objectName: "pcbLocateIssue"+index
                    enabled: pcb.canLocate && !!target && !!target.kind
                    width: issueRows.width-12
                    height: Math.max(62,issueText.implicitHeight+20)
                    padding: 10
                    focusPolicy: Qt.NoFocus
                    Accessible.name: modelData
                    Accessible.description: pcb.issueAddress(target)+". Pulse para localizar en la placa."
                    onClicked: issueList.go(index)
                    background: Rectangle {
                        radius: 6
                        color: issueRow.hovered || issueRow.ListView.isCurrentItem ? pcb.tint : pcb.strip
                        border.color: issueRow.ListView.isCurrentItem && issueRows.activeFocus ? pcb.accent : pcb.rule
                        border.width: issueRow.ListView.isCurrentItem && issueRows.activeFocus ? 2 : 1
                    }
                    contentItem: Text {
                        id: issueText
                        text: (issueRow.index+1)+". "+issueRow.modelData+"\n"+pcb.issueAddress(issueRow.target)
                        textFormat: Text.PlainText; wrapMode: Text.Wrap
                        font.pixelSize: 13; color: issueRow.enabled ? pcb.ink : pcb.quiet
                        verticalAlignment: Text.AlignVCenter
                    }
                }
            }
        }
    }


    Popup {
        id: changeList
        objectName: "pcbChangeList"
        parent: Overlay.overlay
        anchors.centerIn: parent
        popupType: Popup.Item
        enter: Transition {}
        exit: Transition {}
        width: Math.min(700,pcb.width-24)
        height: Math.min(486,pcb.height-32)
        padding: 16
        modal: true
        focus: true
        closePolicy: Popup.CloseOnEscape
        background: Rectangle { radius: 10; color: pcb.paper; border.color: pcb.rule }
        onOpened: changesView.forceActiveFocus(Qt.TabFocusReason)
        onClosed: {
            pcb.pendingChanges=null
            pcb.ecoStatus=""
            board.forceActiveFocus()
        }
        contentItem: ColumnLayout {
            spacing: 10
            Caption {
                Layout.fillWidth: true
                font.pixelSize: 18; font.bold: true; color: pcb.ink
                text: "Actualizar la placa desde "+(pcb.pendingChanges && pcb.pendingChanges.source==="drawing" ? "el esquema" : "la mesa")
            }
            Caption {
                Layout.fillWidth: true
                text: pcb.pendingChanges
                    ? pcb.pendingChanges.removed.length+" piezas y "+pcb.pendingChanges.dropped.length+
                      " pistas para retirar · "+pcb.pendingChanges.kept.length+" pistas para conservar"
                    : ""
            }
            ListView {
                id: changesView
                objectName: "pcbChangesView"
                Layout.fillWidth: true; Layout.fillHeight: true
                model: pcb.pendingChanges ? pcb.pendingChanges.rows : []
                clip: true; spacing: 3; keyNavigationEnabled: true
                Accessible.name: "Lista de cambios. Use las flechas para revisar."
                ScrollBar.vertical: ScrollBar {}
                delegate: ItemDelegate {
                    id: changeRow
                    required property string modelData
                    width: changesView.width-12
                    height: Math.max(32,changeText.implicitHeight+12)
                    padding: 6; focusPolicy: Qt.NoFocus
                    Accessible.name: modelData
                    background: Rectangle {
                        radius: 4
                        color: changeRow.ListView.isCurrentItem ? pcb.tint : pcb.strip
                        border.color: changeRow.ListView.isCurrentItem && changesView.activeFocus ? pcb.accent : pcb.rule
                    }
                    contentItem: Text {
                        id: changeText
                        text: changeRow.modelData
                        textFormat: Text.PlainText; wrapMode: Text.Wrap
                        color: pcb.ink; font.pixelSize: 13
                        verticalAlignment: Text.AlignVCenter
                    }
                }
            }
            Caption {
                Layout.fillWidth: true
                text: pcb.ecoStatus || "La placa no cambia hasta que pulse Aplicar."
                Accessible.name: text
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                Tool { objectName: "pcbChangesCancel"; text: "Cancelar"; onClicked: changeList.close() }
                Tool { objectName: "pcbChangesValidate"; text: "Validar"; onClicked: pcb.validateChanges(false) }
                Tool {
                    objectName: "pcbChangesApply"; text: "Aplicar"; primary: true
                    enabled: !!pcb.pendingChanges && pcb.pendingChanges.validated
                    onClicked: pcb.validateChanges(true)
                }
            }
        }
    }

    component Tool: Button {
        id: action
        property bool active: false
        property bool primary: false
        property string hint: ""
        property bool danger: false
        implicitHeight: primary ? 36 : 32
        implicitWidth: Math.max(32,caption.implicitWidth+18)
        Accessible.name: text
        Accessible.description: hint
        focusPolicy: Qt.StrongFocus
        ToolTip.visible: hint.length>0 && (hovered || visualFocus)
        ToolTip.delay: 450
        ToolTip.text: hint
        background: Rectangle {
            radius: 6
            color: !action.enabled ? pcb.strip : action.down ? "#085682" : action.primary ? "#0865a4"
                : action.active || action.hovered ? pcb.tint : "transparent"
            border.width: action.visualFocus ? 2 : action.active ? 1 : 0
            // Keep a visible focus ring against blue in either theme.
            border.color: action.primary && action.visualFocus ? "white" : pcb.accent
        }
        contentItem: Text {
            id: caption; text: action.text; font.pixelSize: 13
            font.weight: (action.primary || action.active) ? Font.DemiBold : Font.Medium
            horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter
            color: !action.enabled ? pcb.quiet : action.down || action.primary ? "white" :
                   action.danger ? pcb.warn : action.active ? pcb.accent : pcb.ink
            opacity: action.enabled ? 1 : .68
            elide: Text.ElideRight
        }
    }
    component FilterChoice: Tool {
        Accessible.checkable: true
        Accessible.checked: active
    }
    component Caption: Text {
        color: pcb.quiet; font.pixelSize: 12; textFormat: Text.PlainText
        verticalAlignment: Text.AlignVCenter; wrapMode: Text.Wrap
        Layout.fillWidth: true
    }
    component Rule: Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: pcb.rule }
    component DimensionBox: SpinBox {
        Layout.fillWidth: true; Layout.maximumWidth: 124; Layout.minimumWidth: 86
        from: 10; to: 500; editable: true
        // Basic defaults to two 40-DIP buttons, leaving only 18 DIP for
        // three digits in this inspector. Keep both targets at least 28.
        Component.onCompleted: {
            if (up.indicator) up.indicator.width=28
            if (down.indicator) down.indicator.width=28
        }
    }
    component Inspector: ColumnLayout {
        spacing: 8
        Caption { text: "Contorno · mm"; font.bold: true; color: pcb.ink }
        GridLayout {
            Layout.fillWidth: true; columnSpacing: 3; rowSpacing: 4
            columns: pcb.small ? 2 : 3
            Text { visible: pcb.small; text: "Ancho"; color: pcb.quiet }
            DimensionBox {
                objectName: "pcbWidth"; value: pcb.design.width
                Accessible.name: "Ancho de la placa en milímetros"
                onValueModified: pcb.sizeBoard("width",value)
            }
            Text { text: pcb.small ? "Alto" : "×"; color: pcb.quiet }
            DimensionBox {
                objectName: "pcbHeight"; value: pcb.design.height
                Accessible.name: "Alto de la placa en milímetros"
                onValueModified: pcb.sizeBoard("height",value)
            }
        }
        RowLayout {
            Caption { text: "Rejilla" }
            ComboBox {
                objectName: "pcbGrid"; Accessible.name: "Paso de la rejilla"
                model: ["0,25 mm","0,5 mm","1 mm","1,27 mm","2,54 mm"]
                Layout.preferredWidth: 101; currentIndex: pcb.gridIndex
                onActivated: index => { pcb.gridIndex=index; pcb.refresh() }
            }
        }
        Rule {}
        Caption { text: "Capas visibles"; font.bold: true; color: pcb.ink }
        Repeater {
            model: [{id:"showFront",name:"F.Cu · Superior",tint:pcb.frontCopper},
                    {id:"showBack",name:"B.Cu · Inferior",tint:pcb.backCopper},
                    {id:"showAir",name:"Redes pendientes",tint:"#41d9e7"},
                    {id:"showCourtyard",name:"Límite de huellas",tint:"#ea89dd"},
                    {id:"showLabels",name:"Referencias",tint:"#f5e995"}]
            delegate: RowLayout {
                id: layerRow
                required property var modelData
                readonly property bool active: modelData.id===(pcb.face===0 ? "showFront" : "showBack")
                spacing: 6
                Rectangle { color: layerRow.modelData.tint; implicitWidth: 10; implicitHeight: 10; radius: 2; border.color: pcb.quiet }
                CheckBox {
                    id: visibilityToggle
                    Layout.fillWidth: true
                    Layout.preferredHeight: 30
                    Layout.minimumHeight: 28
                    objectName: "pcb_"+layerRow.modelData.id
                    text: layerRow.modelData.name
                    font.pixelSize: 12
                    leftPadding: 2; rightPadding: 4; spacing: 6
                    Accessible.name: text
                    Accessible.description: layerRow.active ? "Capa activa de trazado. Cambia sólo su visibilidad." : "Cambia sólo su visibilidad."
                    checked: pcb[layerRow.modelData.id]
                    onToggled: { pcb[layerRow.modelData.id]=checked; pcb.refresh() }
                    background: Rectangle {
                        radius: 4
                        color: layerRow.active ? pcb.tint : visibilityToggle.hovered ? pcb.strip : "transparent"
                        border.color: visibilityToggle.activeFocus ? pcb.accent : "transparent"
                        border.width: 2
                    }
                    indicator: Rectangle {
                        x: visibilityToggle.leftPadding+4; y: (visibilityToggle.height-height)/2
                        width: 16; height: 16; radius: 3
                        color: visibilityToggle.checked ? pcb.accent : pcb.paper
                        border.color: visibilityToggle.checked ? pcb.accent : pcb.quiet
                        Text {
                            anchors.centerIn: parent
                            text: "✓"; visible: visibilityToggle.checked
                            font.pixelSize: 12; font.bold: true
                            color: pcb.darkTheme ? "#10263a" : "#ffffff"
                        }
                    }
                    contentItem: Text {
                        leftPadding: 22
                        text: visibilityToggle.text+(layerRow.active ? " · Activa" : "")
                        color: pcb.ink; font: visibilityToggle.font
                        elide: Text.ElideRight; verticalAlignment: Text.AlignVCenter
                    }
                }
            }
        }
        Rule {}
        Caption { text: "Comprobación local"; font.bold: true; color: pcb.ink }
        Caption {
            objectName: "pcbReview"
            text: pcb.stale ? "Origen desactualizado" : pcb.review.ready ? "Trazado completo"
                : pcb.review.issuesTruncated ? "Más de 64 incidencias"
                : pcb.review.issues.length ? "Revise "+pcb.review.issues.length+(pcb.review.issues.length===1 ? " incidencia" : " incidencias")
                : pcb.review.unplaced+" por colocar · "+pcb.review.unrouted+" por unir"
            color: pcb.review.ready && !pcb.stale ? pcb.good : pcb.warn
        }
        Caption {
            readonly property int count: pcb.design.tracks.length
            text: pcb.review.copperLength.toFixed(2).replace(".",",")+" mm de cobre · "+count+(count===1?" pista":" pistas")
        }
        Caption {
            visible: pcb.review.disconnected>0 || pcb.review.singletonNets>0
            text: pcb.review.disconnected+(pcb.review.disconnected===1?" pad aislado · ":" pads aislados · ")
                  +pcb.review.singletonNets+(pcb.review.singletonNets===1?" red de un pad. ":" redes de un pad. ")
                  +"Revise si es intencional."
            color: pcb.warn
        }
        Repeater {
            model: pcb.review.issues
            delegate: Tool {
                id: localIssue
                required property int index
                required property string modelData
                readonly property var target: (pcb.review.locations || [])[index]
                Layout.fillWidth: true
                objectName: "pcbInspectorIssue"+index
                enabled: pcb.canLocate && !!target && !!target.kind
                text: modelData
                hint: pcb.issueAddress(target)
                implicitHeight: Math.max(32,issueLabel.implicitHeight+12)
                implicitWidth: 1; padding: 6
                contentItem: Text {
                    id: issueLabel
                    text: (localIssue.enabled ? "→ " : "• ")+localIssue.text
                    color: localIssue.down ? "#ffffff" : pcb.warn
                    font.pixelSize: 12; textFormat: Text.PlainText; wrapMode: Text.Wrap
                    verticalAlignment: Text.AlignVCenter
                }
                onClicked: pcb.locateIssue(index)
            }
        }
        Caption { text: "Separación entre redes: 0,2 mm. Cobre al borde: 0,5 mm." }
        Caption {
            visible: pcb.design.source==="drawing" && Object.keys(pcb.design.drawing.netLabels || {}).length>0
            text: "Los alias no unen redes. KiCad usa el nombre indicado entre paréntesis al señalar el pad."
        }
        Rule {}
        Caption { text: "Espacio de montaje"; font.bold: true; color: pcb.ink }
        Caption {
            text: pcb.mounting.placed+" de "+pcb.mounting.known+" perfiles colocados."
                  +(pcb.mounting.unknown ? " Sin verificar: "+pcb.mounting.unknown+"." : "")
                  +" Línea discontinua: límite de montaje de KiCad (F.CrtYd)."
        }
        Caption {
            visible: !!pcb.selectedPart && !pcb.selectedPart.courtyard
            text: pcb.selected+" no tiene perfil de montaje verificado."
        }
        Repeater {
            model: pcb.mounting.conflicts
            delegate: Caption {
                required property var modelData
                readonly property real overlap: -modelData.gapMm
                color: pcb.warn
                text: "• "+modelData.a+" y "+(modelData.b==="Edge.Cuts" ? "el borde" : modelData.b)
                      +": invasión de "+(overlap<.01 ? "<0,01" : overlap.toFixed(2).replace(".",","))+" mm."
            }
        }
        Caption {
            visible: pcb.mounting.count>pcb.mounting.conflicts.length
            color: pcb.warn
            text: "Se muestran "+pcb.mounting.conflicts.length+" de "+pcb.mounting.count+" solapes."
        }
        Caption {
            visible: pcb.mounting.count>0
            color: pcb.warn
            text: "Separe los perfiles en naranja. Es un aviso de montaje, no un fallo del cobre."
        }
        Caption { text: "Se exportan soportes didácticos THT y SMD. Verifique el encapsulado y ejecute el DRC en KiCad antes de fabricar." }
    }

    contentItem: ColumnLayout {
        spacing: 0
        RowLayout {
            Layout.fillWidth: true; Layout.leftMargin: 14; Layout.rightMargin: 10; spacing: 4
            Layout.preferredHeight: 50
            Text {
                text: (pcb.small ? "PCB" : "Diseño de PCB")+(pcb.dirty ? " •" : "")
                color: pcb.ink; font.pixelSize: 17; font.weight: Font.DemiBold
            }
            Caption { visible: !pcb.compact; text: "   /   "+pcb.sourceName; elide: Text.ElideRight; wrapMode: Text.NoWrap }
            Item { Layout.fillWidth: true; visible: pcb.compact }
            Tool {
                objectName: "pcbFromBoard"; text: pcb.small ? "3D" : "Desde mesa"
                active: pcb.design.source==="bench"
                hint: "Actualizar desde la mesa 3D. Conserva las huellas y pistas compatibles."
                onClicked: pcb.fromSource(false)
            }
            Tool {
                objectName: "pcbFromDrawing"; text: pcb.small ? "2D" : "Desde esquema"
                active: pcb.design.source==="drawing" && !pcb.detached
                hint: "Actualizar desde el esquema 2D sin modificar la mesa."; enabled: pcb.hasDrawing
                onClicked: pcb.fromSource(true)
            }
            Rectangle { color: pcb.rule; implicitWidth: 1; implicitHeight: 21; Layout.leftMargin: 3; Layout.rightMargin: 3 }
            Tool { objectName: "pcbLoad"; text: "Abrir"; hint: "Abrir un borrador .tecpcb"; onClicked: openDraft.open() }
            Tool {
                objectName: "pcbSave"; text: "Guardar"; hint: "Guardar borrador .tecpcb (Ctrl+S). Si procede de la mesa, conserve también el montaje."
                enabled: !!pcb.design.revision && !pcb.startPad
                onClicked: saveDraft.open()
            }
            Tool {
                objectName: "pcbExport"; text: pcb.compact ? "KiCad" : "Exportar a KiCad"; primary: true
                hint: pcb.canExport ? "Guardar .kicad_pcb con estas pistas" : "Termine las pistas y resuelva los avisos de la placa."
                enabled: pcb.canExport
                onClicked: if (pcb.checkOrigin()) exportBoard.open()
            }
            Tool {
                objectName: "pcbExportGerber"; text: pcb.compact ? "Gerber" : "Gerber/Drill"
                hint: pcb.canExport ? "Exportar paquete Gerber RS-274X y taladrado Excellon NC-Drill" : "Complete las pistas para exportar Gerber/Drill."
                enabled: pcb.canExport
                onClicked: if (pcb.checkOrigin()) exportGerberDir.open()
            }
            Tool { objectName: "pcbClose"; text: "Cerrar"; hint: "Vuelve al laboratorio y conserva el plano en esta sesión."; onClicked: pcb.close() }
        }
        Rule {}
        Rectangle {
            Layout.fillWidth: true; implicitHeight: 46; color: pcb.strip
            RowLayout {
                anchors.fill: parent; anchors.leftMargin: 8; anchors.rightMargin: 8; spacing: 3
                Tool {
                    objectName: "pcbMove"; text: "Mover"; active: !pcb.routing
                    hint: "Colocar y mover huellas (M)"; onClicked: pcb.tool(false)
                }
                Tool {
                    objectName: "pcbRoute"; text: "Trazar"; active: pcb.routing
                    hint: "Trazar de pad a pad (X). El cambio de cara se hace en un pad pasante."
                    onClicked: pcb.tool(true)
                }
                Tool {
                    objectName: "pcbRotate"; text: pcb.small ? "90°" : "Girar 90°"
                    enabled: !!pcb.selected && !pcb.stale
                    hint: "Giro horario alrededor del pad uno (R)"
                    onClicked: pcb.rotate()
                }
                Tool {
                    objectName: "pcbUndo"; text: pcb.small ? "↶" : "Deshacer"; hint: "Deshacer (Ctrl+Z)"
                    enabled: pcb.canUndo; onClicked: pcb.undo()
                }
                Tool {
                    objectName: "pcbRedo"; text: pcb.small ? "↷" : "Rehacer"; hint: "Rehacer (Ctrl+Y)"
                    enabled: pcb.future.length>0 && !pcb.startPad; onClicked: pcb.redo()
                }
                Item { Layout.fillWidth: true }
                Rectangle { color: pcb.face===0 ? "#f36b63" : "#539bff"; implicitWidth: 10; implicitHeight: 10; radius: 2; border.color: pcb.quiet }
                ComboBox {
                    objectName: "pcbLayer"; Accessible.name: "Cara de cobre activa"
                    Layout.preferredWidth: pcb.compact ? 76 : 146
                    model: pcb.compact ? ["F.Cu","B.Cu"] : ["F.Cu · Superior","B.Cu · Inferior"]
                    currentIndex: pcb.face; enabled: !pcb.startPad
                    onActivated: index => {
                        pcb.face=index
                        if (index===0) pcb.showFront=true
                        else pcb.showBack=true
                        pcb.updateTrace(); pcb.refresh()
                    }
                }
                ComboBox {
                    objectName: "pcbTrackWidth"; Accessible.name: "Ancho de pista"
                    Layout.preferredWidth: 91
                    model: ["0,2 mm","0,3 mm","0,5 mm","0,8 mm","1 mm","1,5 mm","2 mm"]
                    currentIndex: pcb.traceSize
                    onActivated: index => { pcb.traceSize=index; pcb.updateTrace(); pcb.refresh() }
                }
                ComboBox {
                    objectName: "pcbStackupLayers"; Accessible.name: "Capas de cobre FR-4"
                    Layout.preferredWidth: 68
                    model: ["2L","4L","6L","8L"]
                    currentIndex: pcb.copperLayerOption
                    onActivated: index => { pcb.copperLayerOption = index }
                }
                Label {
                    objectName: "pcbImpedanceReadout"
                    visible: !pcb.compact && pcb.impedanceInfo && pcb.impedanceInfo.ok === true
                    text: pcb.impedanceInfo && pcb.impedanceInfo.ok
                          ? ("Z0 " + Number(pcb.impedanceInfo.z0Ohms).toFixed(1) + " Ω · Zdiff " + Number(pcb.impedanceInfo.zDiffOhms).toFixed(1) + " Ω")
                          : ""
                    font.pixelSize: 11; color: pcb.quiet
                }
                Tool { objectName: "pcbFit"; text: pcb.small ? "Ver" : "Ajustar"; hint: "Encuadrar placa (Inicio)"; onClicked: pcb.refit() }
            }
        }
        Rule {}
        RowLayout {
            Layout.fillWidth: true; Layout.fillHeight: true; spacing: 0
            ScrollView {
                id: paletteView
                Layout.preferredWidth: pcb.small ? 184 : 224
                Layout.fillHeight: true; clip: true
                contentWidth: availableWidth
                ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                ColumnLayout {
                    width: paletteView.availableWidth-24
                    x: 12; spacing: 6
                    Item { implicitHeight: 5 }
                    Caption {
                        text: "Huellas   "+pcb.design.placements.length+" / "+pcb.parts.length
                        font.pixelSize: 15; color: pcb.ink; font.weight: Font.DemiBold
                    }
                    Caption {
                        visible: !pcb.parts.length
                        text: "Sin componentes. Cierre la placa para crear el circuito en el editor 2D."
                    }
                    Repeater {
                        model: pcb.parts
                        delegate: Tool {
                            id: pick
                            required property var modelData
                            readonly property var pos: pcb.positionFor(modelData.ref)
                            Layout.fillWidth: true; implicitHeight: 48
                            objectName: "pcbPart_"+modelData.ref
                            active: pcb.selected===modelData.ref
                            text: modelData.ref+" · "+modelData.value
                            hint: modelData.footprint+" · "+modelData.pads.length+" pads"
                            Accessible.description: pos ? "Colocada" : "Pendiente de colocar"
                            onClicked: pcb.choose(modelData.ref)
                            contentItem: Column {
                                spacing: 2
                                RowLayout {
                                    width: parent.width; spacing: 3
                                    Text { text: pick.modelData.ref; color: pcb.ink; font.bold: true; font.pixelSize: 14 }
                                    Text {
                                        Layout.fillWidth: true; text: pick.modelData.value; textFormat: Text.PlainText
                                        color: pcb.quiet; elide: Text.ElideRight; horizontalAlignment: Text.AlignRight; font.pixelSize: 12
                                    }
                                }
                                Text {
                                    text: pick.pos ? pick.pos.x+" × "+pick.pos.y+" mm  ·  "+(90*pick.pos.turn)+"°" : "Por colocar  ·  "+pick.modelData.pads.length+" pads"
                                    color: pick.pos ? pcb.good : pcb.quiet; font.pixelSize: 11
                                }
                            }
                        }
                    }
                    Rule {}
                    Caption {
                        visible: pcb.routing
                        text: "Ángulo de pista"; font.bold: true; color: pcb.ink
                    }
                    RowLayout {
                        visible: pcb.routing
                        Layout.fillWidth: true; spacing: 3
                        Tool {
                            objectName: "pcbFree"; text: "Libre"; Layout.fillWidth: true
                            active: pcb.bendStyle===0; onClicked: pcb.setBendStyle(0)
                            hint: "Unir los puntos con segmentos rectos sin limitar el ángulo"
                        }
                        Tool {
                            objectName: "pcb45"; text: "45°"; Layout.fillWidth: true
                            active: pcb.bendStyle===1; onClicked: pcb.setBendStyle(1)
                            hint: "Combinar segmentos horizontales o verticales con diagonales a 45 grados"
                        }
                        Tool {
                            objectName: "pcb90"; text: "90°"; Layout.fillWidth: true
                            active: pcb.bendStyle===2; onClicked: pcb.setBendStyle(2)
                            hint: "Combinar segmentos horizontales y verticales"
                        }
                    }
                    Tool {
                        visible: pcb.routing && pcb.bendStyle!==0
                        objectName: "pcbBendFlip"; text: "Invertir codo"
                        Layout.fillWidth: true; active: pcb.bendFlipped
                        hint: "Cambiar el orden de los segmentos de la pista en curso (Mayús + Espacio)"
                        onClicked: pcb.flipBend()
                    }
                    Caption {
                        visible: !!pcb.selectedPart
                        text: pcb.selectedPart ? pcb.selected+"  ·  paso "+String(pcb.selectedPart.pitch).replace(".",",")+" mm" : ""
                        font.bold: true; color: pcb.ink
                    }
                    ComboBox {
                        objectName: "pcbFootprint"
                        visible: pcb.footprintOptions.length>0
                        enabled: !pcb.stale
                        Layout.fillWidth: true; Layout.minimumWidth: 70; Layout.preferredWidth: 145
                        Accessible.name: "Encapsulado de "+pcb.selected
                        Accessible.description: pcb.selectedPart ? pcb.selectedPart.footprint : ""
                        model: ["Soporte didáctico"].concat(pcb.footprintOptions.map(fp=>pcb.packageTitle(fp)))
                        currentIndex: pcb.selectedPart ? 1+pcb.footprintOptions.indexOf(pcb.selectedPart.footprint) : 0
                        ToolTip.visible: hovered || visualFocus
                        ToolTip.text: pcb.selectedPart ? pcb.selectedPart.footprint : ""
                        onActivated: index => pcb.setDrawingFootprint(index>0 ? pcb.footprintOptions[index-1] : "")
                    }
                    Caption {
                        visible: !!pcb.selectedPart
                        text: pcb.selectedPart ?
                            (pcb.selectedPart.libraryPads ? "Pads KiCad 10" : "Pads didácticos")
                            +(pcb.selectedPart.drill===0 ? " · SMD · F.Cu" :
                              " · broca Ø "+String(pcb.selectedPart.drill).replace(".",",")+" mm") : ""
                    }
                    Caption {
                        visible: pcb.footprintOptions.length>0
                        text: "Verifique el orden de las patillas en la hoja de datos de la pieza."
                    }
                    Repeater {
                        model: pcb.selectedPart ? pcb.selectedPart.pads : []
                        delegate: Tool {
                            required property var modelData
                            Layout.fillWidth: true; text: modelData.number+" · "+modelData.role+"    "+(modelData.label || modelData.net || "Aislado")
                            objectName: "pcbPad_"+modelData.key
                            enabled: !!pcb.selectedPlace && !!modelData.net
                            hint: "Iniciar pista desde "+modelData.key+" · "+pcb.padName(modelData)
                            onClicked: pcb.connectTo(modelData.key)
                        }
                    }
                    Caption {
                        visible: !!pcb.trace
                        text: pcb.trace ? pcb.trace.from+" → "+pcb.trace.to+" · "+pcb.trace.layer+" · "+pcb.trace.width+" mm" : ""
                        font.bold: true; color: pcb.ink
                    }
                    Tool {
                        objectName: "pcbRemove"; visible: !!pcb.selectedPlace || !!pcb.trace; danger: true
                        Layout.fillWidth: true; text: pcb.trace ? "Quitar pista" : "Retirar huella"
                        hint: "Se quitan también sus pistas. Puede deshacer (Ctrl+Z)."; onClicked: pcb.removeSelection()
                    }
                    Caption {
                        text: "Uniones pendientes  ·  "+pcb.review.unrouted
                        color: pcb.ink; font.bold: true
                    }
                    Repeater {
                        model: pcb.review.airwires
                        delegate: Tool {
                            required property var modelData
                            Layout.fillWidth: true; text: modelData.from+" → "+modelData.to
                            enabled: !!pcb.padPoint(modelData.from) && !!pcb.padPoint(modelData.to)
                            hint: "Pulse para iniciar en "+modelData.from+"; vuelva a pulsar para terminar en "+modelData.to+"."
                            active: pcb.startPad===modelData.from || pcb.startPad===modelData.to
                            onClicked: pcb.connectTo(pcb.startPad===modelData.from ? modelData.to : modelData.from)
                        }
                    }
                    Rule { visible: pcb.compact }
                    Loader { active: pcb.compact; Layout.fillWidth: true; sourceComponent: Inspector {} }
                    Item { implicitHeight: 10 }
                }
            }
            Rectangle {
                id: fieldArea
                color: "#031429"
                clip: true
                Layout.fillWidth: true; Layout.fillHeight: true; Layout.minimumWidth: 175
                Canvas {
                    id: board
                    objectName: "pcbBoard"
                    anchors.fill: parent
                    activeFocusOnTab: true
                    Accessible.role: Accessible.Graphic
                    Accessible.name: "Plano de dos caras. "+(pcb.issueFocus ? pcb.message : pcb.guide)
                    Accessible.description: "Flechas para mover el cursor. Entrar para colocar o trazar. Inicio encuadra."
                                            +(pcb.canFilter ? " Ctrl+F: filtrar el cobre visible." : "")
                                            +(showIssues.visible && showIssues.enabled ? " D: localizar una incidencia." : "")
                    function toPixel(x,y) { return pcb.toPixel(x,y) }
                    Keys.onPressed: event => pcb.handleKey(event)
                    onAvailableChanged: if (available) requestPaint()
                    onWidthChanged: requestPaint()
                    onHeightChanged: requestPaint()
                    onPaint: {
                        const c=getContext("2d")
                        c.reset()
                        const s=pcb.scaleMm, left=pcb.leftMm, top=pcb.topMm
                        const w=s*pcb.design.width, h=s*pcb.design.height
                        function line(a,b,tint,n) {
                            c.beginPath(); c.moveTo(a.x,a.y); c.lineTo(b.x,b.y)
                            c.strokeStyle=tint; c.lineWidth=n; c.stroke()
                        }
                        function label(x,y,txt,color,sz,align) {
                            c.fillStyle=color; c.font="600 "+sz+"px 'Segoe UI'"
                            c.textAlign=align || "center"; c.textBaseline="middle"; c.fillText(txt,x,y)
                        }
                        function track(points,color,n) {
                            if (!points.length) return
                            c.beginPath()
                            for (let j=0;j<points.length;j++) {
                                const p=pcb.pixel(points[j])
                                if (j===0) c.moveTo(p.x,p.y)
                                else c.lineTo(p.x,p.y)
                            }
                            c.lineJoin="round"; c.lineCap="round"; c.lineWidth=n; c.strokeStyle=color; c.stroke()
                        }
                        function ellipse(p,rx,ry,color) {
                            c.beginPath(); c.ellipse(p.x-rx,p.y-ry,2*rx,2*ry); c.fillStyle=color; c.fill()
                        }
                        function outline(pos,ghost) {
                            const part=pcb.partFor(pos.ref)
                            if (!part) return
                            const box=pcb.boundsOf(pos,part), a=pcb.toPixel(box.x0,box.y0)
                            const x=a.x,y=a.y,dx=s*(box.x1-box.x0),dy=s*(box.y1-box.y0)
                            const gx=s*(pos.turn%2?2.2:2), gy=s*(pos.turn%2?2:2.2)
                            const active=pcb.selected===pos.ref
                            if (active || ghost) {
                                c.fillStyle=ghost ? "rgba(106,210,255,.22)" : "rgba(57,164,225,.25)"
                                c.fillRect(x-gx,y-gy,dx+2*gx,dy+2*gy)
                            }
                            let topLabel=y-gy, bottomLabel=y+dy+gy
                            const problem=!ghost && pcb.mounting.affected.indexOf(pos.ref)>=0
                            // Keep verified profiles on top where both boundaries
                            // nearly coincide (e.g. the 1.77 mm header at 100%).
                            c.strokeStyle=ghost ? "#86d7fd" : "#fff1a3"; c.lineWidth=Math.max(1,s*.105)
                            const sx=s*(pos.turn%2?1.8:1.6),sy=s*(pos.turn%2?1.6:1.8)
                            c.strokeRect(x-sx,y-sy,dx+2*sx,dy+2*sy)
                            if ((pcb.showCourtyard || active) && part.courtyard) {
                                const f=part.courtyard
                                const first=pcb.pixel(pcb.localPoint(pos,f.x1,f.y1))
                                const second=pcb.pixel(pcb.localPoint(pos,f.x2,f.y2))
                                const r=s*f.radius
                                const x0=Math.min(first.x,second.x)-r, y0=Math.min(first.y,second.y)-r
                                const fw=Math.abs(second.x-first.x)+2*r, fh=Math.abs(second.y-first.y)+2*r
                                topLabel=Math.min(topLabel,y0); bottomLabel=Math.max(bottomLabel,y0+fh)
                                c.beginPath()
                                if (r===0) c.rect(x0,y0,fw,fh)
                                else if (f.x1===f.x2 && f.y1===f.y2) c.arc(first.x,first.y,r,0,2*Math.PI)
                                else c.roundedRect(x0,y0,fw,fh,r,r)
                                c.save()
                                c.strokeStyle=problem ? "#ffb278" : active ? "#87dfff" : "#ea89dd"
                                c.lineWidth=problem ? 2.5 : active ? 1.8 : 1.25
                                // Dashes reveal the solid educational outline
                                // in the gaps. Never offset actual millimetres.
                                c.lineCap="butt"; c.setLineDash([5,3])
                                c.stroke(); c.setLineDash([])
                                c.restore()
                            } else if (active && !part.courtyard) {
                                // Selection halo only: no inferred assembly geometry.
                                c.strokeStyle="#87dfff"; c.lineWidth=1.8
                                c.strokeRect(x-gx,y-gy,dx+2*gx,dy+2*gy)
                            }
                            if (pcb.showLabels && !ghost) {
                                const fontSize=Math.max(11,Math.min(17,s*1.55))
                                label(x+dx/2,topLabel-fontSize*.76,(problem?"! ":"")+pos.ref,
                                      problem?"#ffb278":active?"#9be9ff":"#fff1a3",fontSize)
                                if (s>=13 && part.value.length<17)
                                    label(x+dx/2,bottomLabel+fontSize*.68,part.value,"#bcc7d1",fontSize-2)
                            }
                            const smd=part.drill===0
                            if (smd && !pcb.showFront && !ghost) return
                            for (let i=0;i<part.pads.length;++i) {
                                const p=pcb.pixel(pcb.padAt(pos,i)), pad=part.pads[i]
                                const rx=Math.max(3,s*(pos.turn%2 ? part.padHeight : part.padWidth)*.5)
                                const ry=Math.max(3,s*(pos.turn%2 ? part.padWidth : part.padHeight)*.5)
                                const target=pcb.activeNet!=="" && pcb.activeNet===pad.net
                                const chosen=pcb.startPad===pad.key || pcb.hoverPad===pad.key
                                if (target || chosen) {
                                    c.beginPath(); c.arc(p.x,p.y,Math.max(rx,ry)+3,0,2*Math.PI)
                                    c.lineWidth=chosen?2.4:1.6; c.strokeStyle=chosen?"#ffffff":"#46ffe0"; c.stroke()
                                }
                                const color=ghost?"#94dcff":(!pad.net ? "#98a4b2" : target ? "#6debc8" : "#f3ba57")
                                if (!smd && i===0 && part.corner===0) {
                                    c.fillStyle=color; c.fillRect(p.x-rx,p.y-ry,2*rx,2*ry)
                                } else if (smd || (i===0 && part.corner<.5) || Math.abs(rx-ry)>.001) {
                                    const radius=Math.min(rx,ry)*(smd ? .5 : i===0 ? 2*part.corner : 1)
                                    c.beginPath(); c.roundedRect(p.x-rx,p.y-ry,rx*2,ry*2,radius,radius)
                                    c.fillStyle=color; c.fill()
                                } else ellipse(p,rx,ry,color)
                                if (smd) {
                                    if (!ghost && Math.min(rx,ry)>=5.5)
                                        label(p.x,p.y,pad.number,"#06172b",Math.min(14,Math.floor(1.6*Math.min(rx,ry))))
                                    continue
                                }
                                const hole=Math.max(1.8,part.drill*s/2)
                                ellipse(p,hole,hole,"#06172b")
                                if (!ghost && hole>=5.5) label(p.x,p.y,pad.number,"#f3f9fa",Math.min(14,Math.floor(1.6*hole)))
                            }
                        }
                        c.fillStyle=pcb.laminate; c.fillRect(left,top,w,h)
                        let spacing=pcb.grid
                        while (spacing*s<8) spacing*=2
                        c.fillStyle=pcb.gridInk
                        for (let i=Math.max(0,Math.floor(-left/(s*spacing))); i*spacing<pcb.design.width; ++i) {
                            const x=left+i*spacing*s
                            if (x>width) break
                            for (let j=Math.max(0,Math.floor(-top/(s*spacing)));j*spacing<pcb.design.height;++j) {
                                const y=top+j*spacing*s
                                if (y>height) break
                                c.fillRect(Math.round(x),Math.round(y),1.25,1.25)
                            }
                        }
                        c.strokeStyle="#c9d4dc"; c.lineWidth=1.3; c.strokeRect(left,top,w,h)
                        function rulerLabel(x,y,txt,color,align) {
                            c.font="600 11px 'Segoe UI'"
                            const tw=c.measureText(txt).width
                            const xmin=align==="right" ? x-tw : x-tw/2
                            if (xmin>=3 && xmin+tw<=width-3 && y>=8 && y<=height-8)
                                label(x,y,txt,color,11,align)
                        }
                        let interval=5
                        while (interval*s<40) interval*=2
                        for (let i=0;i<pcb.design.width;i+=interval) {
                            const x=left+s*i
                            line({x:x,y:top-5},{x:x,y:top+2},"#8197ac",1)
                            // Leave room for the complete board width; e.g.
                            // 80 and 81 mm used to collide on the last tick.
                            if (left+w-x>57) rulerLabel(x,top-16,i+"","#afc6da")
                        }
                        for (let j=interval;j<pcb.design.height;j+=interval) {
                            const y=top+s*j
                            line({x:left-5,y:y},{x:left+2,y:y},"#8197ac",1)
                            rulerLabel(left-9,y,j+"","#afc6da","right")
                        }
                        rulerLabel(left+w,top-16,pcb.design.width+" mm","#d9e9f9","right")
                        label(left+w/2,top+h+17,pcb.design.width+" × "+pcb.design.height+" mm    /    Edge.Cuts","#b6c9df",11)
                        for (const layer of (pcb.face===0?["B.Cu","F.Cu"]:["F.Cu","B.Cu"])) {
                            if (layer==="F.Cu" ? !pcb.showFront : !pcb.showBack) continue
                            for (let i=0;i<pcb.design.tracks.length;++i) {
                                const t=pcb.design.tracks[i]
                                if (t.layer!==layer) continue
                                const p=pcb.pathPoints(t), n=Math.max(1.6,t.width*s)
                                if (pcb.issueFocus && (i===pcb.issueFocus.track || i===pcb.issueFocus.peer))
                                    track(p,pcb.filterActive?"#6ef7d7":"#ffcd65",n+5)
                                if (i===pcb.selectedTrace) track(p,"#e8f8ff",n+4)
                                track(p,layer==="F.Cu"?pcb.frontCopper:pcb.backCopper,n)
                            }
                        }
                        if (pcb.showAir) {
                            for (const join of pcb.review.airwires) {
                                const a=pcb.padPoint(join.from),b=pcb.padPoint(join.to)
                                if (a && b) {
                                    const lit=pcb.activeNet && pcb.activeNet===pcb.padFor(join.from).net
                                    line(pcb.pixel(a),pcb.pixel(b),lit?"#60fff2":"#51c6d5",lit?2:1)
                                }
                            }
                        }
                        for (const item of pcb.design.placements) outline(item,false)
                        if (pcb.issueFocus) {
                            const target=pcb.issueFocus
                            const p=pcb.pixel(target), radius=Math.max(15,Math.min(42,1.42*s))
                            c.beginPath(); c.arc(p.x,p.y,radius,0,2*Math.PI)
                            c.strokeStyle="#191a21"; c.lineWidth=6; c.stroke()
                            const markColor=pcb.filterActive?"#6ef7d7":"#ffcd65"
                            c.strokeStyle=markColor; c.lineWidth=3; c.stroke()
                            const marker=target.pad || target.part || (pcb.filterActive ? "Pista "+(target.track+1) : "!")
                            c.font="600 12px 'Segoe UI'"
                            const markerWidth=Math.min(140,Math.max(24,c.measureText(marker).width+14))
                            const y=p.y-radius-15
                            c.fillStyle=markColor; c.fillRect(p.x-markerWidth/2,y-10,markerWidth,20)
                            label(p.x,y,marker,"#191a21",12)
                        }
                        if (pcb.overBoard && pcb.inside(pcb.cursor)) {
                            const p=pcb.pixel(pcb.cursor)
                            line({x:p.x-11,y:p.y},{x:p.x+11,y:p.y},"#a6dcef",1)
                            line({x:p.x,y:p.y-11},{x:p.x,y:p.y+11},"#a6dcef",1)
                            if (pcb.startPad) {
                                const target=pcb.hoverPad ? pcb.padPoint(pcb.hoverPad) : pcb.cursor
                                track(pcb.previewPoints(pcb.padPoint(pcb.startPad),target,pcb.bends,pcb.bendStyle,pcb.bendFlipped),
                                      pcb.face===0?"#fe8e85":"#86b4ff",Math.max(1.6,pcb.traceWidth*s))
                            } else if (pcb.selected && (!pcb.selectedPlace || pointer.dragRef || pcb.keyboardPositioning)) {
                                c.globalAlpha=.78
                                outline({ref:pcb.selected,x:pcb.cursor.x,y:pcb.cursor.y,turn:pcb.pendingTurn},true)
                                c.globalAlpha=1
                            }
                        }
                    }
                    MouseArea {
                        id: pointer
                        objectName: "pcbPointer"
                        anchors.fill: parent; hoverEnabled: true
                        acceptedButtons: Qt.LeftButton | Qt.RightButton | Qt.MiddleButton
                        cursorShape: panning ? Qt.ClosedHandCursor : pcb.routing ? Qt.CrossCursor : Qt.ArrowCursor
                        property bool panning: false
                        property bool moved: false
                        property string dragRef: ""
                        property var start: ({x:0,y:0})
                        property var origin: ({x:0,y:0})
                        property var offset: ({x:0,y:0})
                        onExited: { pcb.overBoard=false; pcb.hoverPad=""; pcb.refresh() }
                        onCanceled: { panning=false; dragRef=""; pcb.refresh() }
                        onWheel: wheel => {
                            pcb.zoomAt(wheel.x,wheel.y,wheel.angleDelta.y>0 ? 1.2 : 1/1.2)
                            wheel.accepted=true
                        }
                        onPressed: mouse => {
                            pcb.keyboardPositioning=false
                            board.forceActiveFocus()
                            moved=false; dragRef=""
                            if (mouse.button===Qt.RightButton) { pcb.tool(false); return }
                            start={x:mouse.x,y:mouse.y}
                            panning=mouse.button===Qt.MiddleButton || (mouse.modifiers & Qt.AltModifier)!==0
                            if (panning) { origin={x:pcb.shiftX,y:pcb.shiftY}; return }
                            if (pcb.routing || (pcb.selected && !pcb.selectedPlace)) return
                            const at=pcb.millimetres(mouse.x,mouse.y)
                            dragRef=pcb.partAt(at)
                            if (dragRef) {
                                const pos=pcb.positionFor(dragRef)
                                offset={x:at.x-pos.x,y:at.y-pos.y}
                                pcb.choose(dragRef)
                            }
                        }
                        onPositionChanged: mouse => {
                            pcb.keyboardPositioning=false
                            const dx=mouse.x-start.x,dy=mouse.y-start.y
                            if (panning) { pcb.shiftX=origin.x+dx; pcb.shiftY=origin.y+dy; pcb.refresh(); return }
                            if (Math.abs(dx)+Math.abs(dy)>4) moved=true
                            const p=pcb.millimetres(mouse.x,mouse.y)
                            pcb.cursor=dragRef && moved ? pcb.gridPoint({x:p.x-offset.x,y:p.y-offset.y}) : pcb.gridPoint(p)
                            pcb.overBoard=pcb.inside(p)
                            pcb.hoverPad=pcb.nearestPad(p)
                            pcb.refresh()
                        }
                        onReleased: mouse => {
                            if (panning || mouse.button!==Qt.LeftButton) { panning=false; dragRef=""; return }
                            if (dragRef && moved) pcb.place(dragRef,pcb.cursor.x,pcb.cursor.y,pcb.pendingTurn)
                            else pcb.clickAt(pcb.millimetres(mouse.x,mouse.y))
                            dragRef=""; pcb.refresh()
                        }
                    }
                }
                Rectangle {
                    anchors.fill: parent; border.width: board.activeFocus ? 2 : 0
                    border.color: "#61bbec"; color: "transparent"
                }
                Rectangle {
                    visible: pcb.activePad!==null
                    anchors.top: parent.top; anchors.right: parent.right; anchors.margins: 9
                    color: "#0c2035"; radius: 5; border.color: "#577991"
                    width: Math.min(parent.width-20, hoverText.implicitWidth+20); height: 30
                    Text {
                        id: hoverText; anchors.fill: parent; anchors.leftMargin: 10; anchors.rightMargin: 10
                        color: "#ddf9ff"; font.pixelSize: 12; textFormat: Text.PlainText; elide: Text.ElideRight
                        verticalAlignment: Text.AlignVCenter
                        text: pcb.activePad ? pcb.activePad.key+"   /   "+pcb.activePad.role+"   /   "+pcb.padName(pcb.activePad) : ""
                    }
                }
                Rectangle {
                    anchors.centerIn: parent; visible: !pcb.design.placements.length && !pcb.selected
                    width: Math.max(100,Math.min(340,parent.width-78)); height: intro.implicitHeight+34
                    color: "#e10a2037"; border.color: "#52768d"; radius: 8
                    Text {
                        id: intro; anchors.centerIn: parent; color: "#e6f4ff"; wrapMode: Text.Wrap
                        width: parent.width-26; font.pixelSize: 15; horizontalAlignment: Text.AlignHCenter
                        text: pcb.parts.length ? "Elija una huella a la izquierda y colóquela en la placa."
                            : "Empiece con un esquema 2D o un montaje en la mesa."
                    }
                }
            }
            ScrollView {
                id: inspectView; visible: !pcb.compact; clip: true
                Layout.preferredWidth: 235; Layout.fillHeight: true
                contentWidth: availableWidth
                ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                Loader {
                    active: !pcb.compact; x:12; y:12; width: inspectView.availableWidth-24
                    sourceComponent: Inspector {}
                }
            }
        }
        Rule {}
        RowLayout {
            Layout.leftMargin: 12; Layout.rightMargin: 12; Layout.fillWidth: true
            Layout.preferredHeight: 32
            Caption {
                objectName: "pcbStatus"
                maximumLineCount: 1; elide: Text.ElideRight; wrapMode: Text.NoWrap
                color: pcb.review.ready && !pcb.stale ? pcb.good : pcb.warn
                text: pcb.stale ? "Origen modificado" : !pcb.review.ok ? "Sin plano" : pcb.review.ready ? "Trazado completo"
                    : pcb.review.issues.length ? pcb.review.issues[0]
                    : pcb.review.unplaced+" por colocar · "+pcb.review.unrouted+" por unir"
                font.weight: Font.DemiBold
            }
            Tool {
                objectName: "pcbFilter"
                text: "Filtrar"
                active: pcb.filterActive
                enabled: pcb.canFilter
                hint: "Buscar pads y pistas por red y capa visible (Ctrl+F)."
                onClicked: copperFilter.open()
            }
            Tool {
                id: showIssues
                objectName: "pcbShowIssues"
                visible: pcb.review.issues.length>0
                enabled: pcb.canLocate && pcb.review.locations.some(row=>!!row.kind)
                text: pcb.small ? "Localizar" : "Ver incidencias ("+pcb.review.issues.length+(pcb.review.issuesTruncated ? "+" : "")+")"
                active: true
                hint: "Localice cada incidencia sin cambiar el trazado (D)."
                onClicked: issueList.open()
            }
            Text {
                objectName: "pcbMounting"
                font.pixelSize: 12; font.weight: Font.Medium
                color: pcb.mounting.count ? pcb.warn : pcb.quiet
                text: "Montaje · "+pcb.mounting.known+"/"+(pcb.mounting.known+pcb.mounting.unknown)
                      +(pcb.small ? "" : " con perfil")
                      +(pcb.mounting.count ? "  ·  "+pcb.mounting.count+(pcb.mounting.count===1 ? " aviso" : " avisos") : "")
                Accessible.description: pcb.mounting.unknown+" sin verificar. "+pcb.mounting.count+" solapes."
            }
            Text {
                color: pcb.quiet; font.pixelSize: 12
                text: (pcb.small ? "" : "  ·  X "+pcb.cursor.x.toFixed(2).replace(".",",")
                       +"   Y "+pcb.cursor.y.toFixed(2).replace(".",",")+" mm    /    ")+pcb.layer+"    "+Math.round(pcb.zoom*100)+" %"
            }
        }
        Rectangle {
            Layout.fillWidth: true; color: pcb.strip; implicitHeight: Math.max(34,footer.implicitHeight+12)
            Text {
                id: footer
                anchors.verticalCenter: parent.verticalCenter; anchors.left: parent.left; anchors.right: parent.right; anchors.margins: 12
                text: pcb.message || pcb.guide+(pcb.compact ? "" : "    ·    Rueda: zoom    ·    Alt + arrastre: desplazar")
                color: pcb.warning ? pcb.warn : pcb.ink; textFormat: Text.PlainText
                elide: Text.ElideMiddle; maximumLineCount: 2; wrapMode: Text.WrapAnywhere; font.pixelSize: 13
            }
        }
    }
}
