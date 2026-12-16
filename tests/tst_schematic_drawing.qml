import QtQuick
import QtQuick.Controls
import QtQuick.Window
import QtTest
import "../src/lab_3d/qml" as Lab

// Headless checks of the real QML surface, including pointer/keyboard focus.
// Physical previews, actual file I/O and the native compiler are separately
// exercised by lab3d_schematic. A draft must never invoke the physical solver.
Item {
    id:host
    width:1088; height:692
    property int boardRequests:0
    property int pcbRequests:0
    property int saveRequests:0
    property int cancelledSaves:0
    // Cancel through a real, nested Qt popup without opening an OS dialog.
    // The native suite separately writes and reopens the project on disk.
    Dialog {
        id:savePrompt
        title:"Guardar proyecto"
        standardButtons:Dialog.Cancel
        modal:true; focus:true
        anchors.centerIn:parent
        onRejected:host.cancelledSaves++
    }
    property string saved:""
    property var importData:({})
    QtObject {
        id:fake
        property string schematicBenchRevision:"1"
        property string selectedCompId:""
        property int liveWrites:0
        property string activeTool:"inspect"
        property string tracedHole:""
        property var tracedPin:({})
        property int traceCalls:0
        property string traceError:""
        function traceSchematicContact(id,rev,pinB) {
            traceCalls++
            if (traceError) return traceError
            if (rev!==schematicBenchRevision || id!==selectedCompId) return "Selección no vigente"
            const part=host.importData.parts.find(p=>p.id===id)
            if (!part) return "No hay tal componente en la mesa"
            activeTool="trace_net"
            tracedHole=pinB ? part.rawB : part.rawA
            tracedPin={id:id,pin:pinB?"B":"A",origin:tracedHole,revision:rev}
            return ""
        }
        function schematicPinAtTracedContact() { return tracedPin }
        signal schematicChanged()
        function setSelectedCompId(id) { selectedCompId=id; schematicChanged() }
        function editSchematicNominal(id,rev,text) {
            if (rev!==schematicBenchRevision || id!==selectedCompId) return "Revisión no vigente"
            const part=host.importData.parts.find(p=>p.id===id)
            if (!part) return "Falta el componente"
            part.value=Number(text)
            liveWrites++
            schematicBenchRevision=String(Number(schematicBenchRevision)+1)
            return ""
        }
        readonly property bool canUndo:false
        signal projectDrawingRequested()
        signal projectDrawingRestored(string data, bool detached, bool replace)
        function supplyProjectDrawing(data,detached) { host.saved=data }
        function schematicDraftFromBench() { return host.importData }
        function previewSchematicBuild(doc) {
            host.boardRequests++
            return {ok:false, errors:[{message:"Prueba sin mesa"}]}
        }
    }
    Lab.SchematicEditor {
        id:ed
        font.family:"Segoe UI" // Main.qml's ApplicationWindow in the desktop build.
        bench:fake
        pcbAvailable:true
        onRevealBoard:host.boardRequests++
        onDesignPcb:host.pcbRequests++
        onSaveProject:{ host.saveRequests++; savePrompt.open() }
    }
    TestCase {
        name:"SchematicDrawing"
        when:windowShown
        function visibleItem(name) {
            const item=findChild(host.Overlay.overlay,name)
            verify(!!item,"Falta "+name)
            verify(item.visible,name+" debe estar visible")
            return item
        }
        function click(name) { mouseClick(visibleItem(name)); wait(12) }
        function clickAt(x,y) {
            const board=visibleItem("edBoard")
            mouseClick(board,x*board.width,y*board.height)
        }
        function add(kind,x,y) {
            const n=ed.pieceCount
            if (ed.quickSymbols.includes(kind)) click("edPlace"+kind)
            else verify(ed.pickSymbol(kind))
            clickAt(x,y)
            compare(ed.pieceCount,n+1,kind+" en hoja")
            compare(ed.chosen.kind,kind)
            wait(15)
        }
        function wire(a,b) { click("edPin_"+a); click("edPin_"+b) }
        function clickSettledField(name) {
            tryCompare(ed,"opened",true)
            tryCompare(savePrompt,"visible",false)
            tryVerify(function() {
                const search=findChild(host.Overlay.overlay,"edLibrarySearch")
                return !search || !search.visible
            })
            const input=visibleItem(name)
            const window=host.Window.window
            verify(window && window.active,"La ventana debe recibir teclado")
            verify(waitForPolish(window,2000),"No se estabilizó la geometría")
            tryVerify(function() {
                if (!input.visible || !input.enabled || input.width<2 || input.height<2) return false
                const info=findChild(host.Overlay.overlay,"edPlanContacts")
                if (info && (info.moving || info.flicking)) return false
                const pt=input.mapToItem(host,input.width/2,input.height/2)
                return pt.x>=0 && pt.y>=0 && pt.x<host.width && pt.y<host.height
            })
            mouseClick(input)
            tryCompare(input,"activeFocus",true)
        }
        function type(name,value) {
            clickSettledField(name)
            keyClick(Qt.Key_A,Qt.ControlModifier)
            keyClick(Qt.Key_Backspace)
            for (const c of value) keyClick(c)
            keyClick(Qt.Key_Return)
        }
        function init() {
            host.boardRequests=0; host.pcbRequests=0; host.saved=""
            host.saveRequests=0; host.cancelledSaves=0
            fake.projectDrawingRestored("",false,true)
            fake.liveWrites=0
            fake.traceCalls=0
            fake.tracedPin=({})
            fake.tracedHole=""
            fake.activeTool="inspect"
            fake.traceError=""
            fake.selectedCompId=""
            fake.schematicBenchRevision="1"
            ed.open()
            tryCompare(ed,"opened",true)
            waitForRendering(ed.contentItem,100)
            wait(24)
        }
        function cleanup() {
            savePrompt.close()
            ed.close()
            tryCompare(ed,"visible",false)
            host.width=1088; host.height=692
            ed.darkTheme=true
        }
        function test_expand_and_zoom() {
            host.width=1440; host.height=920
            tryCompare(ed,"width",1072)
            add("R",.28,.5)
            add("L",.72,.5)
            wire("R1_b","L1_a")
            const original=JSON.stringify([ed.parts,ed.wires,ed.nets,ed.history])
            const board=visibleItem("edBoard")
            const prior=board.width
            click("edExpand")
            tryCompare(ed,"width",host.width-16)
            tryCompare(ed,"height",host.height-16)
            tryVerify(function(){ return board.width>prior })
            const x=Math.round(board.width*.32),y=Math.round(board.height*.24)
            const anchor=ed.toBoardCoords(x,y)
            mouseWheel(board,x,y,0,120,Qt.NoButton,Qt.ControlModifier)
            tryCompare(ed,"viewZoom",1.15)
            const after=ed.toBoardCoords(x,y)
            fuzzyCompare(after.x,anchor.x,1)
            fuzzyCompare(after.y,anchor.y,1)
            keyClick(Qt.Key_M,Qt.ControlModifier)
            tryCompare(ed,"width",1072)
            tryCompare(board,"width",prior)
            compare(ed.viewZoom,1)
            compare(ed.panX,0)
            compare(ed.panY,0)
            compare(JSON.stringify([ed.parts,ed.wires,ed.nets,ed.history]),original)
            compare(host.boardRequests,0)
        }
        function clickStroke(index,point) {
            const canvas=visibleItem("edTraces"), board=visibleItem("edBoard")
            let p=point, longest=0
            if (!p) {
                const route=canvas.paths[index]
                for(let j=1;j<route.length;++j) {
                    const a=route[j-1],b=route[j]
                    const length=Math.abs(a.x-b.x)+Math.abs(a.y-b.y)
                    if (length>longest) {
                        longest=length
                        p={x:(a.x+b.x)/2,y:(a.y+b.y)/2}
                    }
                }
                verify(longest>24,"Tramo suficiente para un clic fuera de los pines")
            }
            const at=canvas.mapToItem(board,p.x,p.y)
            mouseClick(board,at.x,at.y)
            wait(20)
        }
        function test_branch_to_trace_and_named_keyboard_target() {
            add("CH1",.14,.55); click("edTurn")
            add("R",.43,.28)
            add("R",.77,.69)
            wire("CH1_a","R1_a")
            click("edNextWire")
            type("edNetName","ENTRADA")
            const base=JSON.stringify(ed.wires), history=ed.history.length
            const trace=visibleItem("edTraces")
            tryVerify(function(){ return trace.paths.length===1 })
            click("edPin_R2_a")
            compare(ed.pendingPin,"R2.a")
            clickStroke(0)
            compare(ed.wireCount,2)
            compare(ed.pendingPin,"")
            compare(ed.history.length,history+1)
            compare(ed.netTitle("R2.a"),"ENTRADA")
            verify(JSON.stringify(ed.wires)!==base)
            compare(Object.keys(ed.netLabels),["CH1.a"])
            const withBranch=JSON.stringify(ed.wires)
            tryVerify(function(){ return trace.paths.length===2 })
            click("edPin_R2_a")
            clickStroke(0)
            verify(ed.message.indexOf("ya pertenece")>=0)
            compare(JSON.stringify(ed.wires),withBranch)
            compare(ed.history.length,history+1)
            keyClick(Qt.Key_Escape)
            compare(ed.pendingPin,"")
            click("edBack")
            compare(JSON.stringify(ed.wires),base)
            verify(ed.nets["R2.a"]!==ed.nets["CH1.a"])
            click("edRedo")
            compare(JSON.stringify(ed.wires),withBranch)
            compare(ed.netTitle("R2.a"),"ENTRADA")
            // The label is usable without a pointer and names the exact
            // existing net. Do not add a floating pseudo-terminal.
            add("R",.77,.24)
            click("edPin_R3_a")
            const name=visibleItem("edNetLabel_CH1_a")
            name.forceActiveFocus(Qt.TabFocusReason)
            tryCompare(name,"activeFocus",true)
            keyClick(Qt.Key_Return)
            compare(ed.pendingPin,"")
            compare(ed.wireCount,3)
            compare(ed.netTitle("R3.a"),"ENTRADA")
            fake.projectDrawingRequested()
            const document=JSON.parse(host.saved)
            compare(document.netLabels,{"CH1.a":"ENTRADA"})
            for (const pair of document.wires) for (const pin of pair)
                verify(/^(CH1|R[1-3])\.[ab]$/.test(pin),"Sólo terminales de componentes en JSON: "+pin)
            click("edNew")
            fake.projectDrawingRestored(host.saved,false,true)
            compare(ed.wireCount,3)
            compare(ed.netTitle("R2.a"),"ENTRADA")
            compare(ed.netTitle("R3.a"),"ENTRADA")
            compare(host.boardRequests,0)
        }
        function test_locate_both_alias_conflicts_compact() {
            host.width=640; host.height=480
            tryCompare(ed,"width",624)
            add("R",.15,.23); add("R",.85,.23)
            add("R",.15,.77); add("R",.85,.77)
            wire("R1_b","R2_a"); wire("R3_b","R4_a")
            click("edNextWire"); type("edNetName","SALIDA")
            click("edNextWire")
            const before=JSON.stringify([ed.parts,ed.wires,ed.netLabels,ed.history])
            type("edNetName","salida")
            verify(ed.warning)
            verify(waitForPolish(host.Window.window,2000))
            for (const id of ["edAliasRequested","edAliasOccupied"]) {
                const control=visibleItem(id), at=control.mapToItem(host,0,0)
                verify(at.x>=0 && at.y>=0 && at.x+control.width<=host.width &&
                       at.y+control.height<=host.height,
                       id+" geometry "+[at.x,at.y,control.width,control.height])
                verify(control.height>=28)
            }
            click("edAliasRequested")
            tryCompare(visibleItem("edPin_R3_b"),"activeFocus",true)
            compare(ed.markedNet,ed.nets["R4.a"])
            click("edAliasOccupied")
            tryCompare(visibleItem("edPin_R1_b"),"activeFocus",true)
            compare(ed.markedNet,ed.nets["R2.a"])
            verify(ed.nets["R3.b"]!==ed.nets["R1.b"])
            compare(ed.netSearchRows("SALIDA")[0].members,["R1.b","R2.a"])
            compare(JSON.stringify([ed.parts,ed.wires,ed.netLabels,ed.history]),before)
            compare(host.boardRequests,0)
        }
        function test_search_uses_live_connected_pins() {
            add("R",.15,.50); add("R",.85,.50)
            add("R",.50,.19); click("edTurn")
            add("R",.50,.81); click("edTurn")
            wire("R1_b","R2_a"); wire("R3_b","R4_a")
            click("edNextWire"); type("edNetName","ROJO")
            click("edNextWire"); type("edNetName","rojo")
            verify(ed.warning)
            type("edNetName","AZUL")
            const original=JSON.stringify([ed.parts,ed.wires,ed.netLabels,ed.history])
            keyClick(Qt.Key_L,Qt.ControlModifier)
            const input=visibleItem("edNetQuery")
            tryCompare(input,"activeFocus",true)
            for (const c of "r2.a") keyClick(c)
            tryCompare(visibleItem("edNetResults"),"count",1)
            compare(ed.netSearchRows("r2.a")[0].members,["R1.b","R2.a"])
            compare(ed.netSearchRows("AZUL")[0].members,["R3.b","R4.a"])
            compare(ed.netSearchRows("R2.b").length,0)
            keyClick(Qt.Key_Return)
            tryCompare(visibleItem("edPin_R2_a"),"activeFocus",true)
            compare(ed.searchMark,"R2.a")
            compare(ed.markedNet,ed.nets["R1.b"])
            verify(ed.markedNet!==ed.nets["R3.b"])
            compare(JSON.stringify([ed.parts,ed.wires,ed.netLabels,ed.history]),original)
            wire("R1_b","R2_a")
            compare(ed.searchMark,"")
            compare(ed.netSearchRows("ROJO").length,0)
            compare(ed.netSearchRows("R2.a").length,0)
            click("edBack")
            compare(ed.netSearchRows("ROJO")[0].members,["R1.b","R2.a"])
            click("edFindNet")
            tryCompare(visibleItem("edNetQuery"),"activeFocus",true)
            keyClick(Qt.Key_Escape)
            tryVerify(function() {
                const query=findChild(host.Overlay.overlay,"edNetQuery")
                return !query || !query.visible
            })
            tryCompare(visibleItem("edFindNet"),"activeFocus",true)
            keyClick(Qt.Key_F6)
            tryCompare(visibleItem("edPin_R1_a"),"activeFocus",true)
            compare(host.boardRequests,0)
        }
        function test_no_branch_at_crossing_or_between_named_nets() {
            add("R",.15,.50); add("R",.85,.50)
            add("R",.50,.19); click("edTurn")
            add("R",.50,.81); click("edTurn")
            add("R",.20,.83)
            wire("R1_b","R2_a"); wire("R3_b","R4_a")
            click("edNextWire"); type("edNetName","ROJO")
            click("edNextWire"); type("edNetName","AZUL")
            const traces=visibleItem("edTraces")
            tryVerify(function(){ return traces.paths.length===2 })
            const pathA=traces.paths[0], pathB=traces.paths[1]
            let crossing=null
            for (let i=1;i<pathA.length;++i)
                for (let j=1;j<pathB.length;++j) {
                    const a=pathA[i-1], b=pathA[i], c=pathB[j-1], d=pathB[j]
                    const between=(x,y,z)=>z>Math.min(x,y)+9 && z<Math.max(x,y)-9
                    if (a.y===b.y && c.x===d.x && between(a.x,b.x,c.x) && between(c.y,d.y,a.y))
                        crossing={x:c.x,y:a.y}
                    if (a.x===b.x && c.y===d.y && between(c.x,d.x,a.x) && between(a.y,b.y,c.y))
                        crossing={x:a.x,y:c.y}
                }
            verify(crossing,"Dos trazos efectivamente se cruzan lejos de sus extremos")
            // Crossings are not junctions, labels are not electrical ties.
            compare(ed.pinFindings.map(row=>row.key),["R1.a","R2.b","R3.a","R4.b","R5.a","R5.b"])
            verify(ed.pinFindings.every(row=>row.open))
            const before=JSON.stringify([ed.wires,ed.nets,ed.netLabels,ed.history])
            click("edPin_R5_a")
            clickStroke(0,crossing)
            compare(ed.pendingPin,"R5.a")
            verify(ed.warning && ed.message.indexOf("se cruzan")>=0)
            compare(JSON.stringify([ed.wires,ed.nets,ed.netLabels,ed.history]),before)
            keyClick(Qt.Key_Escape)
            const board=visibleItem("edBoard"), point=traces.mapToItem(board,crossing.x,crossing.y)
            mouseClick(board,point.x,point.y,Qt.LeftButton,Qt.ShiftModifier)
            verify(ed.warning && ed.message.indexOf("se cruzan")>=0)
            compare(ed.pendingPin,"")
            verify(!ed.branchFromWire)
            compare(JSON.stringify([ed.wires,ed.nets,ed.netLabels,ed.history]),before)
            click("edPin_R1_b")
            click("edNetLabel_R3_b")
            verify(ed.warning && ed.message.indexOf("nombres distintos")>=0)
            compare(ed.pendingPin,"R1.b")
            compare(JSON.stringify([ed.wires,ed.nets,ed.netLabels,ed.history]),before)
            keyClick(Qt.Key_Escape)
            compare(ed.pendingPin,"")
            compare(host.boardRequests,0)
        }
        function test_start_branch_from_wire_or_label() {
            add("CH1",.14,.55); click("edTurn")
            add("R",.43,.27); add("R",.77,.69)
            wire("CH1_a","R1_a")
            click("edNextWire"); type("edNetName","ENTRADA")
            click("edNextWire")
            keyClick(Qt.Key_B)
            compare(ed.branchFromWire,true)
            compare(ed.netTitle(ed.pendingPin),"ENTRADA")
            const before=JSON.stringify([ed.wires,ed.netLabels,ed.history])
            click("edPin_CH1_b")
            verify(ed.warning && ed.message.indexOf("bornes de CH1")>=0)
            compare(JSON.stringify([ed.wires,ed.netLabels,ed.history]),before)
            click("edPin_R2_a")
            compare(ed.branchFromWire,false)
            compare(ed.wireCount,2)
            compare(ed.netTitle("R2.a"),"ENTRADA")
            compare(ed.wires[1],["R2.a","CH1.a"])
            click("edBack")
            compare(ed.wireCount,1)
            const tag=visibleItem("edNetLabel_CH1_a")
            mouseClick(tag,tag.width/2,tag.height/2,Qt.LeftButton,Qt.ShiftModifier)
            compare(ed.branchFromWire,true)
            click("edPin_R2_b")
            compare(ed.wireCount,2)
            compare(ed.netTitle("R2.b"),"ENTRADA")
            fake.projectDrawingRequested()
            const saved=JSON.parse(host.saved)
            compare(saved.wires[1],["R2.b","CH1.a"])
            compare(saved.netLabels,{"CH1.a":"ENTRADA"})
            compare(host.boardRequests,0)
        }
        function test_branch_never_shorts_the_supply() {
            add("CH1",.14,.55); click("edTurn")
            add("R",.53,.31)
            wire("CH1_a","R1_a")
            const before=JSON.stringify([ed.wires,ed.nets,ed.history])
            click("edPin_CH1_b")
            tryVerify(function(){return visibleItem("edTraces").paths.length===1})
            clickStroke(0)
            compare(ed.pendingPin,"CH1.b")
            verify(ed.warning && ed.message.indexOf("bornes de CH1")>=0)
            compare(JSON.stringify([ed.wires,ed.nets,ed.history]),before)
            verify(ed.nets["CH1.a"]!==ed.nets["CH1.b"])
            keyClick(Qt.Key_Escape)
            compare(ed.pendingPin,"")
            compare(host.boardRequests,0)
        }
        function test_inspect_free_pins_without_editing() {
            add("R",.20,.5); add("POT",.72,.5)
            wire("R1_a","RV1_a")
            wire("R1_b","RV1_b")
            compare(ed.openPins,["RV1.c"])
            const draft=JSON.stringify([ed.parts,ed.wires,ed.netLabels,ed.history])
            const tip=visibleItem("edPin_RV1_c"),board=visibleItem("edBoard")
            const normal=[ed.panX,ed.panY]
            click("edGoOpenPin")
            tryCompare(tip,"activeFocus",true)
            verify(ed.message.indexOf("Cursor")>=0)
            compare([ed.panX,ed.panY],normal)
            ed.setZoom(1.75); ed.panX=1000
            keyClick(Qt.Key_F6)
            tryCompare(tip,"activeFocus",true)
            const p=tip.mapToItem(board,tip.width/2,tip.height/2)
            fuzzyCompare(p.x,board.width/2,.01)
            fuzzyCompare(p.y,board.height/2,.01)
            compare(JSON.stringify([ed.parts,ed.wires,ed.netLabels,ed.history]),draft)
            keyClick(Qt.Key_Return)
            compare(ed.pendingPin,"RV1.c")
            keyClick(Qt.Key_Escape)
            compare(ed.pendingPin,"")
            click("edZoomReset")
            click("edNew")
            add("R",.45,.5)
            click("edGoOpenPin")
            tryCompare(visibleItem("edPin_R1_a"),"activeFocus",true)
            click("edNextOpenPin")
            tryCompare(visibleItem("edPin_R1_b"),"activeFocus",true)
            keyClick(Qt.Key_F6)
            tryCompare(visibleItem("edPin_R1_a"),"activeFocus",true)
            wire("R1_a","R1_b")
            compare(ed.openPins.length,0)
            compare(ed.inspectedOpenPin,"")
            compare(host.boardRequests,0)
        }
        function test_review_short_bypass_and_repair() {
            host.width=640; host.height=480; ed.darkTheme=false
            tryCompare(ed,"width",624)
            add("CH1",.17,.25); click("edTurn")
            add("R",.80,.25); add("CP",.5,.77)
            wire("CH1_a","R1_a"); wire("R1_a","CH1_b"); wire("R1_a","R1_b")
            // Short through a third terminal, bypassed resistor, two
            // open polarized pins. Diagnose all six pins, not just one.
            const state=()=>JSON.stringify([ed.parts,ed.wires,ed.netLabels,ed.history,ed.redoHistory])
            const before=state()
            click("edPreview")
            verify(ed.warning && ed.message.includes("Cortocircuito") && !ed.ready)
            click("edReview")
            const list=visibleItem("edReviewResults")
            tryCompare(list,"count",6)
            verify(visibleItem("edReviewPin_CH1_b").text.includes("Cortocircuito"))
            verify(visibleItem("edReviewPin_R1_a").text.includes("puenteado"))
            click("edReviewPin_CH1_b")
            tryCompare(visibleItem("edPin_CH1_b"),"activeFocus",true)
            visibleItem("edReviewMark_CH1_b")
            compare(ed.markedNet,ed.nets["R1.a"])
            compare(state(),before)
            keyClick(Qt.Key_F7)
            tryCompare(list,"activeFocus",true)
            compare(list.currentIndex,1)
            keyClick(Qt.Key_Down); keyClick(Qt.Key_Down); keyClick(Qt.Key_Return)
            tryCompare(visibleItem("edPin_R1_b"),"activeFocus",true)
            verify(ed.message.includes("R1 puenteado"))
            keyClick(Qt.Key_F7); keyClick(Qt.Key_Escape)
            tryCompare(visibleItem("edPin_R1_b"),"activeFocus",true)
            compare(state(),before)
            wire("R1_a","CH1_b"); wire("R1_b","R1_a")
            click("edReview")
            tryCompare(list,"count",4)
            verify(visibleItem("edReviewPin_C1_b").text.includes("Negativo"))
            click("edReviewPin_C1_b")
            tryCompare(visibleItem("edPin_C1_b"),"activeFocus",true)
            compare(ed.markedNet,"")
            keyClick(Qt.Key_Return)
            compare(ed.pendingPin,"C1.b")
            keyClick(Qt.Key_F7)
            compare(ed.pendingPin,"C1.b")
            verify(!list.visible)
            click("edPin_CH1_b"); wire("R1_b","C1_a")
            click("edReview")
            tryCompare(list,"count",0)
            visibleItem("edReviewEmpty")
            click("edReviewClose")
            click("edBack")
            keyClick(Qt.Key_F7)
            tryCompare(list,"count",2)
            verify(visibleItem("edReviewPin_C1_a").text.includes("Positivo"))
            keyClick(Qt.Key_Escape); click("edRedo")
            compare(ed.pinFindings.length,0)
            compare(host.boardRequests,0)
        }
        function test_review_jump_clears_unrelated_selection_data() {
            return [
                {tag:"flecha", key:Qt.Key_Right, expected:"La flecha no debe mover la anterior R2."},
                {tag:"suprimir", key:Qt.Key_Delete, expected:"Supr no debe eliminar la anterior R2 ni sus cables."}
            ]
        }
        function test_review_jump_clears_unrelated_selection(row) {
            add("CH1",.17,.25); click("edTurn")
            add("R",.80,.25); add("R",.50,.77)
            wire("CH1_a","R1_a"); wire("R1_a","CH1_b")
            wire("R1_b","R2_a"); wire("R2_b","CH1_b")
            click("edBody_R2")
            compare(ed.selected,"R2")
            const state=()=>JSON.stringify([ed.parts,ed.wires,ed.netLabels,ed.history,
                ed.redoHistory,ed.pendingPin,ed.liveLinked,ed.projectDetached])
            const before=state()

            keyClick(Qt.Key_F7)
            const list=visibleItem("edReviewResults")
            tryCompare(list,"activeFocus",true)
            keyClick(Qt.Key_Escape)
            tryCompare(list,"visible",false)
            compare(ed.selected,"R2") // Cancellation is not a jump.
            compare(state(),before)

            keyClick(Qt.Key_F7)
            tryCompare(list,"activeFocus",true)
            compare(list.currentIndex,0)
            keyClick(Qt.Key_Down)
            compare(list.currentIndex,1)
            keyClick(Qt.Key_Return)
            const pin=visibleItem("edPin_CH1_b")
            tryCompare(pin,"activeFocus",true)
            visibleItem("edReviewMark_CH1_b")
            compare(ed.markedNet,ed.nets["CH1.b"])
            compare(state(),before)
            keyClick(row.key)
            verify(state()===before,row.expected)
            compare(ed.selected,"")
            compare(visibleItem("edRemove").enabled,false)
            tryCompare(pin,"activeFocus",true)
            compare(host.boardRequests,0)
        }
        function test_review_third_pin_keyboard_offscreen() {
            click("edLibrary")
            const query=visibleItem("edLibrarySearch")
            tryCompare(query,"activeFocus",true)
            for (const c of "pot") keyClick(c)
            tryCompare(visibleItem("edSymbolList"),"count",1)
            keyClick(Qt.Key_Return)
            tryCompare(ed,"tool","POT")
            clickAt(.84,.78)
            tryCompare(ed,"pieceCount",1)
            for (let i=0;i<5;i++) click("edZoomIn")
            const tip=visibleItem("edPin_RV1_c"), board=visibleItem("edBoard")
            const at=()=>tip.mapToItem(board,tip.width/2,tip.height/2)
            verify(at().x>board.width || at().y>board.height)
            keyClick(Qt.Key_F7)
            const list=visibleItem("edReviewResults")
            tryCompare(list,"count",3)
            verify(visibleItem("edReviewPin_RV1_c").text.includes("Cursor"))
            keyClick(Qt.Key_Down); keyClick(Qt.Key_Down); keyClick(Qt.Key_Space)
            tryCompare(tip,"activeFocus",true)
            visibleItem("edReviewMark_RV1_c")
            fuzzyCompare(at().x,board.width/2,.01)
            fuzzyCompare(at().y,board.height/2,.01)
            compare(ed.viewZoom,1.75)
            compare(ed.history.length,1)
            compare(ed.wireCount,0)
            compare(host.boardRequests,0)
        }
        function test_junction_only_at_shared_terminal() {
            const point=(x,y)=>({x:x,y:y})
            const turns=[
                [point(60,20),point(60,50),point(90,50)],
                [point(60,100),point(60,20)],
                [point(20,84),point(100,84)]
            ]
            const links=[["R1.b","R2.a"],["R3.a","R1.b"],["R4.b","R5.a"]]
            const nets={"R1.b":"0","R2.a":"0","R3.a":"0","R4.b":"N1","R5.a":"N1"}
            const j=ed.visibleJunctions(turns,links,nets)
            compare(j.length,1)
            compare(j[0].pin,"R1.b")
            compare(j[0].net,"0")
            compare([j[0].x,j[0].y],[60,50])
            compare(j[0].arms.map(r=>[r.dx,r.dy]),[[0,-1],[1,0],[0,1]])
            // Unlinked crossing with no shared endpoint, including same-net
            // geometric paths, cannot become an electrical junction.
            compare(ed.visibleJunctions(turns.slice(1),links.slice(1),nets),[])
            const same=Object.assign({},nets,{"R4.b":"0","R5.a":"0"})
            compare(ed.visibleJunctions(turns.slice(1),links.slice(1),same),[])
            // An unrelated trace at the fork itself suppresses the marker
            // rather than making a T appear into the neighbouring conductor.
            const crowded=turns.slice(0,2).concat([[point(20,52),point(100,52)]])
            compare(ed.visibleJunctions(crowded,links,nets),[])
        }
        function test_real_junction_and_reversal() {
            // Keep the measured joint inside the software test grab's crop
            // even when Qt scales native window pixels above 100%.
            add("CH1",.16,.25); click("edTurn")
            add("R",.52,.24); add("POT",.78,.68)
            click("edTurn")
            wire("RV1_c","R1_b")
            wire("CH1_a","RV1_a")
            wire("CH1_b","RV1_b")
            wire("CH1_b","R1_a")
            const traces=visibleItem("edTraces")
            tryVerify(function(){return traces.junctions.some(j=>j.pin==="CH1.b" && j.arms.length===3)})
            const valid=traces.junctions.find(j=>j.pin==="CH1.b")
            const original=JSON.stringify([ed.parts,ed.wires,ed.nets,ed.history])
            compare(valid.net,"0")
            verify(ed.nets["RV1.c"]!==ed.nets["CH1.b"])
            verify(ed.nets["RV1.a"]!==ed.nets["CH1.b"])
            waitForRendering(traces,1000)
            wait(45)
            const screenshot=grabImage(host)
            const at=traces.mapToItem(host,valid.x,valid.y)
            const color=Qt.color(ed.netColor("0"))
            // grabImage in QtTest/Win32 can crop in logical dimensions,
            // yet address samples in physical pixels with QT_SCALE_FACTOR.
            const scales=[[screenshot.width/host.width,screenshot.height/host.height],
                          [host.Screen.devicePixelRatio,host.Screen.devicePixelRatio]]
            const solid=scales.some(scale=>{
                const x=Math.round(at.x*scale[0]), y=Math.round(at.y*scale[1])
                if (x<2 || y<2 || x+2>=screenshot.width || y+2>=screenshot.height) return false
                return [[0,0],[1,1],[1,-1],[-1,1],[-1,-1]].every(offset =>
                    Qt.colorEqual(screenshot.pixel(x+offset[0],y+offset[1]),color))
            })
            verify(solid,"La marca queda sólida sobre el halo de la unión real")
            compare(JSON.stringify([ed.parts,ed.wires,ed.nets,ed.history]),original)
            wire("R1_a","CH1_b")
            tryVerify(function(){return !traces.junctions.some(j=>j.pin==="CH1.b")})
            compare(ed.wireCount,3)
            verify(ed.nets["R1.a"]!==ed.nets["CH1.b"])
            click("edBack")
            tryVerify(function(){return traces.junctions.some(j=>j.pin==="CH1.b")})
            compare(ed.nets["R1.a"],"0")
            compare(host.boardRequests,0)
            const draft=ed.documentFromDrawing()
            compare(draft.pins.length,7)
            compare(draft.pins.find(p=>p.id==="RV1" && p.pin==="c").net,ed.nets["R1.b"])
            click("edPreview")
            compare(host.boardRequests,1)
            compare(ed.message,"Prueba sin mesa")
            verify(!ed.ready)
        }
        function test_technical_sheet_reduces_idle_pin_badges() {
            add("R",.20,.50); add("R",.77,.50)
            wire("R1_b","R2_a")
            const paper=visibleItem("edBoard"), pin=visibleItem("edPin_R1_b")
            const badge=visibleItem("edNet_R1_b")
            compare(paper.color,Qt.color("#f4f2ea"))
            compare(pin.width,28); compare(pin.height,28)
            clickAt(.50,.15)
            mouseMove(paper,paper.width/2,paper.height*.15)
            tryCompare(badge,"opacity",0)
            const before=JSON.stringify([ed.parts,ed.wires,ed.netLabels,ed.history])
            click("edNextWire")
            compare(badge.opacity,1)
            compare(pin.width,28); compare(pin.height,28)
            compare(JSON.stringify([ed.parts,ed.wires,ed.netLabels,ed.history]),before)
            compare(host.boardRequests,0)
        }
        function luminance(c) {
            const channel = v => v<=.04045 ? v/12.92 : Math.pow((v+.055)/1.055,2.4)
            return .05 + .2126*channel(c.r) + .7152*channel(c.g) + .0722*channel(c.b)
        }
        function test_completed_sheet_keeps_labels_readable() {
            host.width=640; host.height=480
            tryCompare(ed,"width",624)
            add("CH1",.50,.23); click("edTurn"); click("edTurn"); click("edTurn")
            add("R",.12,.23); click("edTurn"); click("edTurn"); click("edTurn")
            add("R",.12,.77); click("edTurn")
            add("R",.88,.23); add("R",.88,.77)
            add("R",.50,.77); click("edTurn"); click("edTurn")
            wire("R1_b","R5_a"); wire("R2_a","R1_b"); wire("CH1_a","R1_a")
            wire("R3_b","R5_b"); wire("R4_a","R3_b"); wire("CH1_b","R2_b")
            wire("R4_b","CH1_b"); wire("R3_a","CH1_a")
            const board=visibleItem("edBoard")
            mouseMove(board,board.width/2,board.height/2)
            compare(ed.wireCount,8)
            compare(ed.markedNet,"")
            verify(!ed.ready)
            const expected={CH1_a:"V+",CH1_b:"0",R1_a:"V+",R1_b:"N1",R2_a:"N1",R2_b:"0",
                            R3_a:"V+",R3_b:"N2",R4_a:"N2",R4_b:"0",R5_a:"N1",R5_b:"N2"}
            const boxes=[]
            for (const key in expected) {
                const pin=visibleItem("edPin_"+key), text=visibleItem("edNet_"+key)
                const box=text.parent
                compare(text.text,expected[key])
                compare(text.opacity,1)
                verify(box.width>=text.width+4 && box.height>=text.height+2,key)
                verify(luminance(box.color)/luminance(text.color)>=4.5,key)
                const origin=box.mapToItem(board,0,0), end=box.mapToItem(board,box.width,box.height)
                fuzzyCompare(end.x-origin.x,box.width,.01)
                fuzzyCompare(end.y-origin.y,box.height,.01)
                verify(origin.x>=0 && origin.y>=0 && end.x<=board.width && end.y<=board.height,key)
                for (const prev of boxes)
                    verify(origin.x>=prev.end.x || end.x<=prev.origin.x || origin.y>=prev.end.y ||
                           end.y<=prev.origin.y,key+" tapa "+prev.key)
                boxes.push({key:key,origin:origin,end:end})
                const at=text.mapToItem(pin,text.width/2,text.height/2)
                fuzzyCompare(at.x,pin.width/2,.51)
                fuzzyCompare(at.y,pin.height/2,.51)
            }
            verify(visibleItem("edPin_R5_a").stripe!==visibleItem("edPin_R5_b").stripe)
            click("edBack")
            tryCompare(visibleItem("edNet_R1_b"),"opacity",0)
            click("edRedo")
            tryCompare(visibleItem("edNet_R1_b"),"opacity",1)
            compare(host.boardRequests,0)
        }
        function test_net_ink_contrast() {
            add("CH1",.2,.5)
            add("R",.74,.5)
            const paper=visibleItem("edBoard")
            for (const dark of [true,false]) {
                ed.darkTheme=dark
                const ids=["V+","0"]
                for (let i=0;i<ed.netInks.length;++i) ids.push("N"+(i+1))
                for (const name of ids)
                    verify(luminance(paper.color)/luminance(Qt.color(ed.netColor(name)))>=4.5,name)
            }
            wire("CH1_a","CH1_b")
            compare(ed.nets["CH1.a"],ed.nets["CH1.b"])
            verify(luminance(paper.color)/luminance(Qt.color(ed.netColor(ed.nets["CH1.a"])))>=4.5)
        }
        function test_keyboard_pin_lookup_and_cabling() {
            host.width=640; host.height=480
            tryCompare(ed,"width",624)
            add("R",.21,.50); add("POT",.77,.50)
            const sheet=visibleItem("edBoard")
            const start=JSON.stringify([ed.parts,ed.wires,ed.history,ed.netLabels])
            const locate=function(text,name) {
                keyClick(Qt.Key_K,Qt.ControlModifier)
                const query=visibleItem("edNetQuery")
                tryCompare(query,"activeFocus",true)
                for (const c of text) keyClick(c)
                tryCompare(visibleItem("edNetResults"),"count",1)
                keyClick(Qt.Key_Return)
                const pin=visibleItem("edPin_"+name)
                tryCompare(pin,"activeFocus",true)
                const ring=visibleItem("edPinFocus_"+name)
                verify(ring.border.width>=2)
                return pin
            }
            click("edFindPin")
            tryCompare(visibleItem("edNetQuery"),"activeFocus",true)
            tryCompare(visibleItem("edNetResults"),"count",5)
            keyClick(Qt.Key_Escape)
            tryCompare(visibleItem("edFindPin"),"activeFocus",true)
            compare(ed.selected,"RV1")
            ed.setZoom(1.75); ed.panX=1000
            const a=locate("r1.b","R1_b")
            const pt=a.mapToItem(sheet,a.width/2,a.height/2)
            verify(pt.x>0 && pt.x<sheet.width && pt.y>0 && pt.y<sheet.height)
            compare(ed.selected,"")
            keyClick(Qt.Key_Right); keyClick(Qt.Key_Delete)
            compare(JSON.stringify([ed.parts,ed.wires,ed.history,ed.netLabels]),start)
            keyClick(Qt.Key_Space)
            compare(ed.pendingPin,"R1.b")
            ed.setZoom(.55)
            locate("cursor","RV1_c")
            compare(ed.pendingPin,"R1.b")
            compare(ed.wireCount,0)
            keyClick(Qt.Key_Return)
            compare(ed.wireCount,1)
            compare(ed.wires[0],["R1.b","RV1.c"])
            locate("r1.b","R1_b")
            keyClick(Qt.Key_E)
            tryCompare(visibleItem("edValue"),"activeFocus",true)
            compare(ed.selected,"R1")
            for (const c of "3k") keyClick(c)
            keyClick(Qt.Key_Return)
            compare(ed.parts[0].value,3000)
            compare(ed.parts[1].value,10000)
            const find=visibleItem("edFindPin"),next=visibleItem("edNextWire")
            verify(waitForPolish(host.Window.window,2000))
            const pos=find.mapToItem(host,0,0), posNext=next.mapToItem(host,0,0)
            verify(pos.x+find.width<=posNext.x && posNext.x+next.width<=host.width)
            compare(host.boardRequests,0)
        }
        function test_toolbar_contrast() {
            function check(button) {
                const fg=luminance(button.contentItem.color), bg=luminance(button.background.color)
                verify(Math.max(fg,bg)/Math.min(fg,bg)>=4.5,button.objectName+" sin contraste suficiente")
            }
            add("CH1",.20,.5)
            for (const dark of [true,false]) {
                ed.darkTheme=dark
                for (const id of ["edApply","edPlaceCH1","edPreview","edUnsupported"]) {
                    const button=visibleItem(id)
                    check(button)
                    if (!button.enabled) continue
                    mouseMove(button,button.width/2,button.height/2)
                    check(button)
                    mousePress(button)
                    check(button)
                    mouseRelease(button)
                }
            }
        }
        function test_full_sheet_routes() {
            host.width=1700; host.height=1040
            tryCompare(ed.parent,"width",host.width)
            tryCompare(ed,"canExpand",true)
            tryCompare(ed,"width",1072)
            click("edExpand")
            tryCompare(ed,"width",host.width-16)
            const parts=[], wires=[["CH1.a","R1.a"]]
            for (let i=0;i<=40;i++) {
                parts.push({id:i ? "R"+i : "CH1",kind:i ? "R" : "CH1",value:i ? 1000 : 5,
                            limitAmps:.1,u:(i%8+.5)/8,v:(Math.floor(i/8)+.5)/6,turn:i%2})
                if (i) wires.push(["R"+i+".b", i===40 ? "CH1.b" : "R"+(i+1)+".a"])
            }
            fake.projectDrawingRestored(JSON.stringify({parts:parts,wires:wires}),false,true)
            const traces=visibleItem("edTraces")
            tryVerify(function(){ return traces.paths.length===wires.length })
            compare(ed.pieceCount,41)
            compare(ed.openPins.length,0)
            for(let i=0;i<wires.length;i++) {
                const path=traces.paths[i]
                verify(path && path.length>=2)
                const first=ed.pole(wires[i][0]), last=ed.pole(wires[i][1])
                fuzzyCompare(path[0].x,first.x,.01)
                fuzzyCompare(path[0].y,first.y,.01)
                fuzzyCompare(path[path.length-1].x,last.x,.01)
                fuzzyCompare(path[path.length-1].y,last.y,.01)
                for(let j=1;j<path.length;j++)
                    verify(path[j-1].x===path[j].x || path[j-1].y===path[j].y,"Segmento no ortogonal en "+i)
            }
            compare(host.boardRequests,0)
        }
        function test_picker_and_placement() {
            click("edLibrary")
            const input=visibleItem("edLibrarySearch")
            tryCompare(input,"activeFocus",true)
            for (const c of "bobina") keyClick(c)
            tryCompare(visibleItem("edSymbolList"),"count",1)
            keyClick(Qt.Key_Return)
            tryCompare(ed,"tool","L")
            compare(ed.pieceCount,0)
            keyClick(Qt.Key_R)
            keyClick(Qt.Key_Right)
            keyClick(Qt.Key_Return)
            tryCompare(ed,"pieceCount",1)
            compare(ed.parts[0].turn,1)
            type("edValue","2.2mH")
            compare(ed.parts[0].value,.0022)
            click("edDuplicate")
            clickAt(.18,.4)
            compare(ed.pieceCount,2)
            compare(ed.parts[1].turn,1)
            compare(ed.parts[1].value,.0022)
            compare(ed.parts[1].id,"L2")
            compare(ed.wireCount,0)
            click("edPreview")
            verify(ed.warning && ed.message.indexOf("L1")>=0 && !ed.ready)
            compare(host.boardRequests,0)
            click("edPcb")
            tryCompare(host,"pcbRequests",1)
            verify(!ed.visible)
            compare(ed.pieceCount,2)
        }
        function test_reimport_label_membership() {
            add("CH1",.14,.5)
            add("R",.45,.5)
            add("R",.81,.5)
            wire("CH1_a","R1_a")
            wire("R1_b","R2_a")
            wire("R2_b","CH1_b")
            click("edNextWire")
            type("edNetName","entrada")
            click("edNextWire")
            type("edNetName","medio")
            compare(ed.netTitle("R1.a"),"entrada")
            compare(ed.netTitle("R2.a"),"medio")
            host.importData={ok:true,limitAmps:.1,parts:[
                {id:"CH1",kind:"CH1",value:5,netA:"v1",netB:"ret",rawA:"PSU_CH1_POS",rawB:"PSU_CH1_NEG"},
                {id:"R1",kind:"R",value:2200,netA:"v1",netB:"m",rawA:"H:4:2",rawB:"H:4:7"},
                {id:"R2",kind:"R",value:1000,netA:"m",netB:"ret",rawA:"H:1:7",rawB:"H:1:12"}
            ]}
            click("edFrom3D")
            compare(ed.parts[1].value,2200)
            compare(ed.netTitle("R1.a"),"entrada")
            compare(ed.netTitle("R2.a"),"medio")
            // Same parts and anchor R1.b, different physical membership.
            host.importData.parts[2].netA="ret"
            host.importData.parts[2].netB="m"
            host.importData.parts[2].rawA="H:1:12"
            host.importData.parts[2].rawB="H:1:7"
            click("edFrom3D")
            verify(ed.warning && ed.message.indexOf("Etiquetas no trasladadas: 1")>=0)
            compare(ed.netTitle("R1.a"),"entrada")
            verify(ed.netTitle("R1.b")!=="medio")
            verify(ed.netTitle("R2.a")!=="medio")
            click("edBack")
            compare(ed.netTitle("R1.b"),"medio")
            compare(ed.netTitle("R2.a"),"medio")
            compare(host.boardRequests,0)
        }
        function importLiveDivider() {
            host.importData={ok:true,limitAmps:.1,parts:[
                {id:"CH1",kind:"CH1",value:5,netA:"hi",netB:"lo",rawA:"PSU_CH1_POS",rawB:"PSU_CH1_NEG"},
                {id:"R1",kind:"R",value:1000,netA:"hi",netB:"mid",rawA:"H:4:2",rawB:"H:4:7"},
                {id:"R2",kind:"R",value:1000,netA:"mid",netB:"lo",rawA:"H:1:7",rawB:"H:1:12"}
            ]}
            click("edFrom3D")
            verify(ed.linkedCurrent)
        }
        function test_live_legacy_detach() {
            importLiveDivider()
            const old=JSON.stringify([ed.parts,ed.wires,ed.netLabels,ed.history,ed.redoHistory])
            fake.projectDrawingRequested()
            const saved=host.saved
            // Loading a project without the drawing extension retains
            // the previous drawing, but only as an independent document.
            host.importData.parts[1].value=4700
            fake.schematicBenchRevision="2"
            fake.projectDrawingRestored(saved,true,false)
            wait(180)
            compare(ed.projectDetached,true)
            compare(ed.parts[1].value,1000)
            compare(ed.liveLinked,false)
            compare(ed.linkedCurrent,false)
            compare(ed.linkedRevision,"")
            compare(JSON.stringify([ed.parts,ed.wires,ed.netLabels,ed.history,ed.redoHistory]),old)
            compare(ed.linkedHole("R1.b"),"")
            click("edBody_R1")
            type("edValue","2,2k")
            compare(fake.liveWrites,0)
            compare(ed.parts[1].value,2200)
            compare(host.importData.parts[1].value,4700)
            click("edBack")
            compare(ed.projectDetached,true)
            compare(ed.parts[1].value,1000)
            click("edFrom3D")
            compare(ed.projectDetached,false)
            compare(ed.linkedCurrent,true)
            compare(ed.parts[1].value,4700)
        }
        function test_live_pin_trace_roundtrip() {
            host.width=640; host.height=480
            tryCompare(ed,"width",624)
            importLiveDivider()
            verify(waitForPolish(host.Window.window,2000))
            const hint=visibleItem("edAssemblyHint")
            verify(!hint.truncated,"leyenda "+hint.width+" vs. "+hint.implicitWidth)
            const snapshot=()=>JSON.stringify([ed.parts,ed.wires,ed.history,ed.redoHistory,ed.netLabels])
            const original=snapshot()
            function find(key) {
                keyClick(Qt.Key_K,Qt.ControlModifier)
                tryCompare(visibleItem("edNetQuery"),"activeFocus",true)
                for (const c of key) keyClick(c)
                tryCompare(visibleItem("edNetResults"),"count",1)
                return visibleItem("edTracePin")
            }
            const source=find("ch1.a")
            verify(!source.enabled)
            keyClick(Qt.Key_F8)
            compare(fake.traceCalls,0)
            keyClick(Qt.Key_Escape)
            tryCompare(source,"visible",false)
            const trace=find("r1.b")
            verify(trace.enabled)
            keyClick(Qt.Key_F8)
            tryCompare(ed,"visible",false)
            compare(fake.traceCalls,1)
            compare(fake.selectedCompId,"R1")
            compare(fake.tracedHole,"H:4:7")
            compare(host.boardRequests,1)
            ed.open()
            tryCompare(ed,"opened",true)
            tryCompare(visibleItem("edPin_R1_b"),"activeFocus",true)
            compare(ed.searchMark,"R1.b")
            compare(ed.markedNet,ed.nets["R2.a"])
            compare(ed.selected,"")
            keyClick(Qt.Key_Delete); keyClick(Qt.Key_Left)
            compare(snapshot(),original)
            // The other side of the copper strip is a different contact.
            keyClick(Qt.Key_F8)
            tryCompare(ed,"visible",false)
            fake.tracedHole="H:1:7"
            fake.tracedPin={id:"R1",pin:"B",origin:"H:1:7",revision:"1"}
            ed.open()
            tryCompare(ed,"opened",true)
            compare(ed.searchMark,"")
            tryCompare(visibleItem("edBoard"),"activeFocus",true)
            fake.traceError="Primero termine la operación pendiente."
            verify(find("r2.a").enabled)
            click("edTracePin")
            compare(fake.traceCalls,3)
            compare(fake.selectedCompId,"R1")
            verify(ed.opened && ed.warning && ed.message.includes("pendiente"))
            compare(host.boardRequests,2)
            compare(snapshot(),original)
            fake.traceError=""
            click("edFindPin")
            tryCompare(visibleItem("edNetQuery"),"activeFocus",true)
            for (const c of "r2.a") keyClick(c)
            const expired=visibleItem("edTracePin")
            tryCompare(expired,"enabled",true)
            fake.schematicBenchRevision="2"
            tryCompare(expired,"enabled",false)
            tryCompare(ed,"linkedCurrent",true)
            verify(!expired.enabled)
            keyClick(Qt.Key_F8)
            compare(fake.traceCalls,3)
            keyClick(Qt.Key_Escape)
            click("edBack")
            verify(!ed.liveLinked)
            click("edRedo")
            verify(!ed.liveLinked)
            click("edFindPin")
            tryCompare(visibleItem("edNetQuery"),"activeFocus",true)
            for (const c of "r1.b") keyClick(c)
            keyClick(Qt.Key_Return)
            tryCompare(visibleItem("edPin_R1_b"),"activeFocus",true)
            keyClick(Qt.Key_F8)
            compare(fake.traceCalls,3)
            compare(host.boardRequests,2)
            compare(fake.liveWrites,0)
            compare(ed.pendingPin,"")
        }
        function test_live_revision_guard_and_immediate_save() {
            importLiveDivider()
            compare(ed.pinSearchRows("H:4:2")[0].members,["R1.a"])
            click("edBody_R1")
            clickSettledField("edValue")
            keyClick(Qt.Key_A,Qt.ControlModifier)
            for (const c of "2k") keyClick(c)
            // The revision changes while a draft is dirty. Supplying the
            // CURRENT revision here would bypass the native stale check.
            host.importData.parts[1].value=4700
            fake.schematicBenchRevision="2"
            verify(!ed.linkedCurrent)
            compare(ed.pinSearchRows("H:4:2").length,0)
            keyClick(Qt.Key_Return)
            compare(fake.liveWrites,0)
            verify(ed.warning && ed.message.includes("mesa cambió"))
            tryCompare(ed,"linkedCurrent",true)
            compare(ed.parts[1].value,4700)
            compare(ed.chosen.id,"R1")
            type("edValue","2,2k")
            compare(fake.liveWrites,1)
            // Save before the 120 ms timer can import the accepted value.
            fake.projectDrawingRequested()
            const saved=JSON.parse(host.saved)
            compare(saved.parts[1].value,2200)
            compare(saved.parts[1].rawA,"H:4:2")
            compare(saved.parts[1].rawB,"H:4:7")
            compare(saved.parts[2].value,1000)
            compare(ed.linkedRevision,"3")
            compare(host.boardRequests,0)
        }
        function test_palette_and_units() {
            compare(ed.symbolPalette.length,19)
            compare(ed.filterSymbols("trimpot").map(p => p.id),["POT"])
            compare(ed.filterSymbols("condensador electrolitico").map(p => p.id),["CP"])
            compare(ed.filterSymbols("transistor campo").map(p => p.id),["NMOS","PMOS"])
            compare(ed.filterSymbols("transistor").length,4)
            verify(!ed.pickSymbol("OPA_UNKNOWN",42))
            compare(ed.pieceCount,0)
            for (const part of ed.symbolPalette) {
                add(part.id,.5,.5)
                verify(ed.chosen.kind===part.id && ed.chosen.value===part.value)
                compare(ed.parseValue(ed.formatted(part.id,part.value),part.id,false),part.value)
                const pinCount=(["BJT_NPN","BJT_PNP","NMOS","PMOS","POT"].indexOf(part.id)>=0) ? 3 : 2
                compare(ed.terminals(part.id).length,pinCount)
                click("edNew")
            }
            verify(ed.pickSymbol("R",4700))
            verify(ed.placement.indexOf("4.7 kΩ")>=0)
            clickAt(.22,.5)
            type("edValue","2,2k")
            compare(ed.chosen.value,2200)
            type("edValue","47uF")
            verify(ed.warning)
            compare(ed.chosen.value,2200)
            type("edValue","4M")
            compare(ed.chosen.value,4e6)
            add("CP",.58,.5)
            type("edValue","47uF")
            compare(ed.chosen.value,47e-6)
            compare(visibleItem("edValue").text,"47000")
            type("edValue","220,5")
            compare(ed.chosen.value,220.5e-9)
            compare(ed.parseValue("100 µF","C",false),.0001)
            compare(ed.parseValue("2,2 kΩ","R",false),2200)
            compare(ed.parseValue("150","CH1",true),.15)
            compare(ed.parseValue("β 180","BJT_NPN",false),180)
            compare(ed.parseValue("220 β","BJT_PNP",false),220)
            verify(isNaN(ed.parseValue("180 V","BJT_NPN",false)))
            verify(isNaN(ed.parseValue("220 β","NMOS",false)))
            verify(isNaN(ed.parseValue("5V","C",false)))
            verify(isNaN(ed.parseValue("1kHz","R",false)))
            compare(host.boardRequests,0)
        }
        function test_save_and_cancel() {
            add("R",.2,.5)
            add("L",.7,.5)
            wire("R1_b","L1_a")
            click("edNextWire")
            type("edNetName","salida")
            const before=JSON.stringify([ed.parts,ed.wires,ed.netLabels,ed.history])
            for (let i=0;i<2;i++) {
                if (!i) click("edSave")
                else keyClick(Qt.Key_S,Qt.ControlModifier)
                tryCompare(savePrompt,"opened",true)
                compare(host.saveRequests,i+1)
                mouseClick(savePrompt.standardButton(Dialog.Cancel))
                tryCompare(savePrompt,"visible",false)
                compare(host.cancelledSaves,i+1)
                verify(ed.opened)
                compare(JSON.stringify([ed.parts,ed.wires,ed.netLabels,ed.history]),before)
                compare(host.boardRequests,0)
            }
            click("edBody_R1")
            clickSettledField("edValue")
            keyClick(Qt.Key_A,Qt.ControlModifier)
            for (const c of "6,8k") keyClick(c)
            keyClick(Qt.Key_S,Qt.ControlModifier)
            tryCompare(savePrompt,"opened",true)
            compare(host.saveRequests,3)
            compare(ed.parts[0].value,6800)
            mouseClick(savePrompt.standardButton(Dialog.Cancel))
            tryCompare(savePrompt,"visible",false)
            compare(host.cancelledSaves,3)
            fake.projectDrawingRequested()
            const doc=JSON.parse(host.saved)
            compare(doc.parts[0].value,6800)
            compare(doc.netLabels["R1.b"],"salida")
            fake.projectDrawingRestored(host.saved,true,true)
            click("edSave")
            verify(ed.warning && ed.message.indexOf("sin vincular")>=0)
            compare(host.saveRequests,3)
            compare(ed.parts[0].value,6800)
            compare(host.boardRequests,0)
        }
        function test_name_and_reopen() {
            add("R",.16,.5); add("L",.50,.5); add("LED",.84,.5)
            wire("R1_b","L1_a")
            wire("L1_b","LED1_a")
            tryVerify(function(){ return !!findChild(host.Overlay.overlay,"edNextWire") })
            const pin1=visibleItem("edPin_R1_b"), pin2=visibleItem("edPin_L1_a")
            const paper=visibleItem("edBoard")
            const a=pin1.mapToItem(paper,14,14), b=pin2.mapToItem(paper,14,14)
            waitForRendering(paper)
            tryVerify(function(){ return visibleItem("edTraces").paths.length===2 })
            mouseClick(paper,(a.x+b.x)/2,(a.y+b.y)/2)
            tryCompare(ed,"selectedWire",0)
            type("edNetName","vout")
            compare(ed.netTitle("L1.a"),"vout")
            compare(ed.netTitle("R1.b"),"vout")
            click("edNextWire")
            type("edNetName","vout")
            verify(ed.warning)
            verify(ed.netTitle("LED1.a")!=="vout")
            type("edNetName","sense")
            compare(ed.netTitle("LED1.a"),"sense")
            wire("R1_b","LED1_a")
            verify(ed.warning)
            compare(ed.wireCount,2)
            compare(host.boardRequests,0)
            fake.projectDrawingRequested()
            const stored=JSON.parse(host.saved)
            compare(stored.parts.length,3); compare(stored.wires.length,2)
            compare(stored.netLabels["R1.b"],"vout")
            click("edNew")
            compare(Object.keys(ed.netLabels).length,0)
            fake.projectDrawingRestored(host.saved,false,true)
            compare(ed.netTitle("R1.b"),"vout")
            compare(ed.netTitle("LED1.a"),"sense")
            compare(ed.wireCount,2)
            click("edNextWire"); click("edRemove")
            compare(ed.wireCount,1)
            compare(Object.keys(ed.netLabels).length,1)
            click("edBack")
            compare(ed.netTitle("R1.b"),"vout")
            click("edRedo")
            compare(ed.wireCount,1)
            click("edBody_LED1"); click("edRemove")
            compare(ed.wireCount,0)
            compare(Object.keys(ed.netLabels).length,0)
            compare(host.boardRequests,0)
        }
        function test_three_terminals_data() {
            return [{tag:"npn",kind:"BJT_NPN",roles:"CBE"}, {tag:"pnp",kind:"BJT_PNP",roles:"CBE"},
                    {tag:"nmos",kind:"NMOS",roles:"DGS"}, {tag:"pmos",kind:"PMOS",roles:"DGS"},
                    {tag:"pot",kind:"POT",roles:"ABW"}]
        }
        function test_three_terminals(row) {
            add("CH1",.16,.5); click("edTurn")
            add("R",.45,.5)
            add(row.kind,.78,.5)
            const pot=row.kind==="POT", id=pot ? "RV1" : "Q1"
            const grid=visibleItem("edBoard")
            compare(ed.chosen.id,id)
            if (pot) {
                compare(ed.chosen.value,10000)
                compare(ed.chosen.kind,"POT")
                compare(ed.parseValue("47 kΩ","POT",false),47000)
                type("edValue","47k")
                compare(ed.chosen.value,47000)
            }
            compare(Object.keys(ed.nets).length,7)
            verify(!ed.nets["R1.c"])
            compare(ed.openPins.length,7)
            wire("CH1_a",id+"_a"); wire("CH1_a","R1_a"); wire("R1_b",id+"_b")
            compare(ed.openPins,["CH1.b",id+".c"])
            verify(ed.nets["CH1.b"]!==ed.nets[id+".c"],"La tercera patilla no es tierra implícita")
            click("edPreview")
            verify(ed.warning && ed.message.indexOf(id+".c")>=0 && !ed.ready)
            wire("CH1_b",id+"_c")
            compare(ed.openPins.length,0)
            compare(ed.nets[id+".c"],"0")
            compare(ed.nets[id+".a"],"V+")
            compare(ed.nets[id+".b"],ed.nets["R1.b"])
            const initial=JSON.stringify(ed.nets)
            click("edBody_"+id)
            for (let turn=0;turn<4;turn++) {
                compare(ed.chosen.turn,turn)
                const body=visibleItem("edBody_"+id)
                const center=body.mapToItem(grid,body.width/2,body.height/2)
                const c=[1,0,-1,0][turn],s=[0,1,0,-1][turn]
                for(let i=0;i<3;i++) {
                    const key=["a","b","c"][i]
                    const role=visibleItem("edRole_"+id+"_"+i)
                    const pin=visibleItem("edPin_"+id+"_"+key)
                    compare(role.text,row.roles[i])
                    compare(pin.roleLabel[0],row.roles[i])
                    const tag=visibleItem("edNet_"+id+"_"+key)
                    const left=tag.mapToItem(grid,0,0),right=tag.mapToItem(grid,10,0)
                    fuzzyCompare(right.x-left.x,10,.01)
                    fuzzyCompare(right.y-left.y,0,.01)
                    const tip=pin.mapToItem(grid,14,14)
                    const x=(pot ? [-50,50,0] : [12,-50,12])[i],y=(pot ? [0,0,50] : [-50,0,50])[i]
                    fuzzyCompare(tip.x,center.x+c*x-s*y,.01)
                    fuzzyCompare(tip.y,center.y+s*x+c*y,.01)
                    const endpoint=ed.pole(id+"."+key)
                    fuzzyCompare(endpoint.x,tip.x,.01)
                    fuzzyCompare(endpoint.y,tip.y,.01)
                }
                compare(JSON.stringify(ed.nets),initial)
                click("edTurn")
            }
            if (pot) {
                click("edTurn")
                compare(ed.chosen.turn,1)
            }
            click("edNextWire")
            type("edNetName","bias")
            fake.projectDrawingRequested()
            const doc=JSON.parse(host.saved)
            compare(doc.parts[2].kind,row.kind)
            if (pot) { compare(doc.parts[2].value,47000); compare(doc.parts[2].turn,1) }
            compare(doc.wires[3][1],id+".c")
            click("edNew")
            fake.projectDrawingRestored(host.saved,false,true)
            compare(JSON.stringify(ed.nets),initial)
            compare(ed.netTitle(id+".a"),"bias")
            if (pot) { compare(ed.parts[2].value,47000); compare(ed.parts[2].turn,1) }
            wire(id+"_c","CH1_b")
            verify(ed.openPins.indexOf(id+".c")>=0)
            click("edBack")
            compare(ed.nets[id+".c"],"0")
            compare(host.boardRequests,0)
        }
        function test_small_layout() {
            ed.darkTheme=false
            host.width=640; host.height=480
            tryCompare(ed,"width",624)
            wait(40)
            for (const id of ["edLibrary","edPlaceCH1","edDuplicate","edRemove","edPcb","edApply","edSave","edCancel"]) {
                const button=visibleItem(id)
                const p=button.mapToItem(host,0,0)
                verify(p.x>=0 && p.x+button.width<=host.width,id+" fuera del ancho: x="+p.x+" ancho="+button.width+
                       " ventana="+host.width+" hoja="+ed.width+" estrecha="+ed.tight)
                verify(p.y>=0 && p.y+button.height<=host.height,id+" fuera del alto")
                verify(button.height>=28)
            }
            click("edLibrary")
            click("edChoose_L")
            tryCompare(ed,"tool","L")
            clickAt(.5,.5)
            compare(ed.pieceCount,1)
        }
    }
}
