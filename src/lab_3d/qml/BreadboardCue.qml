pragma ComponentBehavior: Bound
import QtQuick
import QtQuick3D

// A read-only overlay in View3D coordinates. No MouseArea, focus grab,
// 3D picking geometry or simulation calls: input still goes to PB_SURFACE.
Item {
    id: cue
    required property var controller
    required property View3D viewport
    required property var boardProjection
    readonly property real comparisonGutter: comparison.visible ? comparison.width + 16 : 0
    required property var drawing
    // The existing bench summary spells it out when visible. Else the
    // marker is the screen-reader fallback for a visible failed LED.
    property bool hasFaultSummary: false
    readonly property var ledFaults: {
        if (!visible || !controller || !controller.hasAnyFault) return []
        const result = []
        const meshes = controller.dynamicMeshes
        for (let i = 0; i < meshes.length; ++i)
            if (meshes[i].boardLedFault) result.push(meshes[i])
        return result
    }
    readonly property int ledFaultCount: ledFaults.length
    // This is a comparison, not an auto-router. Consult the independent draft
    // only for a complete, linked, supported drawing on the free bench.
    readonly property bool freeBench: visible && !!controller && controller.presetId === 12
    readonly property var correspondence: {
        if (!revision.length || !drawing || drawing.visible || drawing.projectDetached ||
                !freeBench || !drawing.hasSource || drawing.pieceCount < 2 ||
                drawing.openPins.length || drawing.invalidEntry ||
                tracing || drawing.drawingOnly.some(part => part.kind !== "ZENER"))
            return null
        return controller.compareBreadboardDrawing(drawing.documentFromDrawing())
    }
    readonly property string comparisonCode: correspondence ? correspondence.code : ""
    readonly property string comparisonTitle: {
        if (!correspondence) return ""
        if (correspondence.ok) return correspondence.sourceMatches
            ? "Piezas y redes coinciden" : "Redes iguales · ajuste CH1 distinto"
        switch (comparisonCode) {
        case "parts": case "source_open": return "Montaje pendiente"
        case "lifted": case "open": return "Rama abierta"
        case "short": case "shunted": return "Unión no prevista"
        case "capacity": case "unsupported": case "limit":
        case "endpoint": case "external": case "arduino": case "hole":
        case "zener_model": return "Sin comparación"
        case "zener_value": return "Revise la ruptura del Zener"
        default: return "Revise el montaje"
        }
    }
    clip: true

    readonly property string revision: visible && controller ? controller.schematicBenchRevision : ""
    readonly property var lifted: {
        const currentTool = tool // Changing tools cancels a pending reinsertion, not the open pin.
        return revision.length ? controller.liftedBreadboardContacts() : []
    }
    readonly property int openPinCount: lifted.length
    readonly property string pending: visible && controller ? controller.pendingHoleA : ""
    readonly property string tool: visible && controller ? controller.activeTool : ""
    readonly property bool bendEditing: tool === "wire_bend"
    readonly property bool tracing: tool === "trace_net"
    readonly property var netTrace: {
        if (!tracing || !revision.length || !controller.tracedHole) return null
        return controller.breadboardNetAt(controller.tracedHole)
    }
    readonly property int tracedClips: netTrace ? netTrace.clipCount : 0
    readonly property string traceTitle: {
        if (!netTrace) return "Elija un orificio"
        if (netTrace.shortCh1) return "CH1 + y − unidos"
        if (netTrace.terminalCount || netTrace.externalCount) return "Red conectada · " + netTrace.originLabel
        if (netTrace.bridgeCount) return "Puentes sin patillas · " + netTrace.originLabel
        return "Tira física sin conexión · " + netTrace.originLabel
    }
    function traceList(label: string, items: var, count: int): string {
        if (!count) return ""
        return label + " " + items.join(", ") + (count > items.length ? " y " + (count - items.length) + " más" : "")
    }
    readonly property string traceDetail: {
        if (!netTrace) return "Se muestran los contactos unidos por cobre. Esc para salir."
        const lines = [netTrace.clipCount + (netTrace.clipCount === 1 ? " grupo" : " grupos") +
                       " de cobre · " + netTrace.socketCount + " orificios"]
        if (netTrace.terminalCount) lines.push(traceList("Patillas:",netTrace.terminals,netTrace.terminalCount))
        if (netTrace.externalCount) lines.push(traceList("Bornes:",netTrace.external,netTrace.externalCount))
        if (netTrace.bridgeCount) lines.push(traceList("Puentes:",netTrace.bridges,netTrace.bridgeCount))
        if (netTrace.openCount) lines.push(traceList("Sin contacto:",netTrace.openPins,netTrace.openCount))
        lines.push("Continuidad física; no indica voltaje.")
        return lines.join("\n")
    }
    readonly property var contact: {
        if (!visible || !controller || !revision.length) return null
        const key = controller.hoveredHole || pending
        if (!key) return null
        const c = controller.breadboardContact(key)
        return c.hole ? c : null
    }
    readonly property var currentOpen: {
        for (const p of lifted)
            if (contact && p.hole === contact.hole) return p
        return contact || !openPinCount ? null : lifted[0]
    }
    readonly property string target: contact ? contact.hole : currentOpen ? currentOpen.hole : ""
    readonly property bool joined: !!contact && contact.sameNode && !contact.sameHole && !contact.blocked
    readonly property bool busy: !!contact && contact.blocked
    readonly property bool connectedSource: !!contact && !!contact.sourceLead
    readonly property bool shunted: !!contact && !!contact.shunted && !pending
    readonly property bool bridgesCH1: !!contact && contact.bridgesCH1 && !busy
    readonly property color accent: busy || currentOpen || joined || connectedSource || shunted || bridgesCH1 ? "#FFD080" : "#87D3FF"
    readonly property string headline: {
        if (bendEditing && contact) {
            if (!contact.bendWire) return contact.label + " · Elija un puente"
            if (pending) return contact.bendOwnTerminal
                    ? contact.bendWire + " · Extremo fijo" : contact.isBendGuide
                    ? contact.bendWire + " · Quitar guía" : contact.bendWire + " · Guía sobre " + contact.label
            return contact.bendWire + (contact.isBendGuide ? " · Paso visual" : " · Extremo del puente")
        }
        if (connectedSource) return contact.sourceLabel + " ya usa " + contact.sourceLead
        if (currentOpen) return currentOpen.title + " · Patilla fuera de " + currentOpen.label
        if (!contact) return ""
        if (bridgesCH1) return contact.label + " · Cortocircuito en CH1"
        if (shunted) return contact.shunted + " · Patillas en el mismo nodo"
        if (contact.sameHole) return contact.label + " · Primer punto"
        if (busy) return contact.label + " · Ocupado por " + contact.owner
        if (joined) return contact.label + " · Mismo nodo"
        if (contact.occupied) return contact.label + " · " + contact.owner
        if (contact.sourceLabel) return contact.sourceLabel + " → " + contact.label
        return contact.label + " · Libre"
    }
    // The catalogue closes before the first click. Keep the order of the
    // two terminals next to the socket, including for a custom capacitor.
    function placementTerminal(second: bool): string {
        const kind = tool === "CUSTOM" ? controller.customCompKind : tool
        switch (kind) {
        case "LED": case "D_1N4148": case "ZENER_5V1":
            return second ? "el cátodo" : "el ánodo"
        case "CP":
            return second ? "el negativo (−)" : "el positivo (+)"
        case "wire":
            return second ? "el otro extremo" : "el primer extremo"
        case "R": case "C": case "L": case "R_1k": case "R_10k": case "R_1M":
        case "C_10n": case "C_100u": case "L_10mH": case "NTC": case "LDR":
        case "SW": case "FUSE_1A":
            return second ? "la patilla B" : "la patilla A"
        default: return ""
        }
    }
    readonly property string instruction: {
        if (bendEditing && contact) {
            if (!pending) return "Seleccione un extremo de un puente. Sus contactos no cambian."
            if (contact.bendOwnTerminal) return "Elija un punto distinto de los extremos o pulse Esc."
            if (contact.isBendGuide) return "Clic aquí para recuperar la curva automática."
            return "El cable pasa por encima. No ocupa ni conecta ese orificio."
        }
        if (connectedSource) return "Retire ese cable o añada un puente en la misma tira."
        if (currentOpen && !busy) return currentOpen.placing
                ? "Elija dónde reinsertarla." : "Sin contacto eléctrico en esa patilla."
        if (!contact) return ""
        // A free neighbour on the same strip shares its electrical node.
        // Never suggest it as a remedy for a short or a bypassed component.
        if (contact.bridgesCH1) return "Esta tira uniría los dos bornes de la fuente. Elija otra red o pulse Esc."
        if (shunted) return "A y B están unidos por cobre. Revise las tiras y los puentes."
        if (pending && !contact.sameHole && contact.sameNode) {
            const origin = controller.holeLabel(pending)
            return (contact.sameStrip ? "Esta tira ya conecta con " : "Ya hay conexión por cable con ") +
                   origin + ". Elija otra red o pulse Esc."
        }
        if (busy) return contact.alternativeLabel
                ? "En la misma tira: " + contact.alternativeLabel + " libre."
                : "No quedan orificios libres en esa tira."
        const terminal = placementTerminal(!!pending)
        if (contact.sameHole) return "Elija otro orificio para " + (terminal || "el segundo punto") + ". Esc cancela."
        if (pending) return controller.holeLabel(pending) + " → " + contact.label + " · " + contact.strip +
                (terminal ? ". Clic para colocar " + terminal : "") + ". Esc cancela."
        if (tool === "move" && contact.movingId) return contact.movingId + " · Elija el nuevo punto A."
        if (terminal) return contact.strip + " · Clic para colocar " + terminal + "."
        return contact.strip
    }

    // Reading both transforms and the viewport extents makes projections
    // follow orbit, zoom, pan, lens switches and split-view resizing.
    function projectWorld(point: vector3d): vector3d {
        if (!visible || !viewport || !viewport.camera || width <= 0 || height <= 0)
            return Qt.vector3d(-1, -1, -1)
        const lens = viewport.camera
        const pose = lens.sceneTransform
        return boardProjection(point)
    }
    function project(hole: string): vector3d {
        if (!hole || !visible || !controller) return Qt.vector3d(-1, -1, -1)
        const pos = controller.endpointWorldPos(hole)
        return projectWorld(Qt.vector3d(pos.x, pos.y, pos.z))
    }
    function onBoard(point: vector3d): bool {
        return point.z > 0 && point.x >= 0 && point.x < width && point.y >= 0 && point.y < height
    }
    readonly property vector3d anchorPoint: project(target)
    readonly property bool pinVisible: !!target && onBoard(anchorPoint)

    // Highlight one physical clip only. Split rails have three independent
    // sections. A jumper may join sections but does not extend the clip.
    Rectangle {
        id: stripHalo
        readonly property vector3d startPoint: cue.project(cue.contact ? cue.contact.stripStart : "")
        readonly property vector3d endPoint: cue.project(cue.contact ? cue.contact.stripEnd : "")
        readonly property real dx: endPoint.x - startPoint.x
        readonly property real dy: endPoint.y - startPoint.y
        visible: !cue.bendEditing && !cue.tracing && cue.pinVisible && !!cue.contact && !cue.currentOpen &&
                 startPoint.z > 0 && endPoint.z > 0
        x: startPoint.x - height / 2
        y: startPoint.y - height / 2
        width: Math.sqrt(dx*dx + dy*dy) + height
        height: 7
        radius: height / 2
        transform: Rotation {
            origin.x: 3.5
            origin.y: 3.5
            angle: Math.atan2(stripHalo.dy, stripHalo.dx) * 180 / Math.PI
        }
        color: "#282181DB"
        border.width: 1
        border.color: "#BC126AB9"
    }

    Repeater {
        model: cue.netTrace ? cue.netTrace.clips : []
        delegate: Rectangle {
            id: traceClip
            required property var modelData
            readonly property vector3d first: cue.project(modelData.from)
            readonly property vector3d last: cue.project(modelData.to)
            readonly property real dx: last.x-first.x
            readonly property real dy: last.y-first.y
            visible: first.z>0 && last.z>0
            x: first.x-height/2; y: first.y-height/2
            width: Math.sqrt(dx*dx+dy*dy)+height; height: 9; radius: height/2
            color: "#316CD1FA"; border.width: 2; border.color: "#B680DCFF"
            Accessible.ignored: true // The panel states the same count and identities.
            transform: Rotation {
                origin.x: 4.5; origin.y: 4.5
                angle: Math.atan2(traceClip.dy,traceClip.dx)*180/Math.PI
            }
        }
    }
    Rectangle {
        objectName: "boardTraceSummary"
        visible: cue.tracing && cue.width>=195 && height+16<cue.height
        x: 8; y: 8
        width: Math.min(332,cue.width-16); height: traceWords.implicitHeight+14
        radius: 9
        color: "#FA152333"; border.color: "#52697C"
        Accessible.role: Accessible.StaticText
        Accessible.name: cue.traceTitle + ". " + cue.traceDetail
        Column {
            id: traceWords
            x: 12; y: 7; width: parent.width-24; spacing: 4
            Text {
                width: parent.width; wrapMode: Text.Wrap; textFormat: Text.PlainText
                text: cue.traceTitle; color: cue.netTrace && cue.netTrace.shortCh1 ? "#FFD080" : "#8ADBFF"
                font.pixelSize: 14; font.bold: true
            }
            Text {
                width: parent.width; wrapMode: Text.Wrap; textFormat: Text.PlainText
                text: cue.traceDetail; color: "#F2F6FE"; font.pixelSize: 13
            }
        }
    }
    Repeater {
        model: cue.ledFaults
        delegate: Rectangle {
            required property var modelData
            objectName: "boardLedFaultBadge_" + modelData.boardLedFault
            readonly property vector3d lens: cue.projectWorld(modelData.boardLedFaultLocus)
            readonly property bool announcedHere: !cue.hasFaultSummary
            visible: cue.onBoard(lens)
            width: 20; height: 20; radius: 6
            x: Math.max(2,Math.min(cue.width-width-2,Math.round(lens.x)+6))
            y: Math.max(2,Math.min(cue.height-height-2,Math.round(lens.y)-height-4))
            color: "#3C270D"
            border.width: 2
            border.color: "#FFD080"
            Accessible.ignored: !announcedHere
            Accessible.role: Accessible.StaticText
            Accessible.name: modelData.boardLedFault + " · Avería simulada, LED apagado y rama abierta"
            Text {
                anchors.centerIn: parent
                color: "#FFF0C5"
                font.pixelSize: 14; font.bold: true
                text: "!"
            }
        }
    }
    Repeater {
        model: cue.lifted
        delegate: Rectangle {
            required property var modelData
            readonly property vector3d pin: cue.project(modelData.hole)
            x: Math.round(pin.x) - width / 2
            y: Math.round(pin.y) - height / 2
            width: 16; height: 16; radius: 8
            visible: cue.onBoard(pin)
            color: "#3C270D"
            border.width: 2
            border.color: "#FFD080"
            Accessible.role: Accessible.StaticText
            Accessible.name: modelData.title + " sin contacto en " + modelData.label
            Text {
                anchors.centerIn: parent
                color: "#FFE2A4"
                font.pixelSize: 12; font.bold: true
                text: "!"
            }
        }
    }
    Rectangle {
        visible: !cue.tracing && cue.pinVisible && !cue.currentOpen
        x: Math.round(cue.anchorPoint.x) - width / 2
        y: Math.round(cue.anchorPoint.y) - height / 2
        width: 16; height: 16; radius: 8
        color: "transparent"
        border.width: 2
        border.color: cue.busy || cue.joined || cue.shunted || cue.bridgesCH1 ? "#873B08" : "#064C83"
        Rectangle {
            anchors.fill: parent; anchors.margins: 2
            color: "transparent"; radius: 6
            border.width: 2; border.color: cue.accent
        }
    }

    Rectangle {
        id: comparison
        objectName: "boardDrawingComparison"
        visible: !!cue.correspondence && width >= 160 && height + 16 <= cue.height
        readonly property bool clear: !!cue.correspondence && cue.correspondence.ok && cue.correspondence.sourceMatches
        // Leave the nearby, higher-priority socket cue unobstructed.
        readonly property bool overlaps: readout.visible && readout.y < 14 + height && readout.x < 14 + width
        x: 8
        y: overlaps ? Math.max(8, cue.height - height - 8) : 8
        width: Math.max(0, Math.min(326, cue.width-16))
        height: comparisonWords.implicitHeight + 14
        radius: 9
        color: "#F2152333"
        border.width: 1
        border.color: "#52697C"
        Accessible.role: Accessible.StaticText
        Accessible.name: comparisonName.text + ". " + comparisonHint.text
        Column {
            id: comparisonWords
            x: 12; y: 7; width: Math.max(0,parent.width-24); spacing: 2
            Text {
                id: comparisonName
                width: parent.width
                text: cue.comparisonTitle
                color: comparison.clear ? "#9DEAC6" : "#FFD080"
                font.pixelSize: 14; font.weight: Font.DemiBold
                textFormat: Text.PlainText; wrapMode: Text.Wrap
            }
            Text {
                id: comparisonHint
                width: parent.width
                text: cue.correspondence ? cue.correspondence.message : ""
                color: "#F2F6FE"
                font.pixelSize: 13
                textFormat: Text.PlainText; wrapMode: Text.Wrap
            }
        }
    }

    Rectangle {
        id: readout
        objectName: "boardContactReadout"
        visible: !cue.tracing && cue.pinVisible && width >= 100 && height + 30 < cue.height
        readonly property bool legReadout: cue.tool === "leg"
        readonly property bool roomLeft: cue.anchorPoint.x >= width + 70
        readonly property bool roomRight: cue.width - cue.anchorPoint.x >= width + 70
        readonly property bool sidePlacement: legReadout && (roomLeft || roomRight)
        readonly property real idealX: sidePlacement
            ? ((roomLeft && (!roomRight || cue.anchorPoint.x >= cue.width/2)) ? 12 : cue.width-width-12)
            : cue.anchorPoint.x - width/2
        x: Math.max(6, Math.min(cue.width - width - 6, Math.round(idealX)))
        // The sleeve is above the visual guide in the working view. Put the
        // callout below when it fits so the label doesn't hide the path.
        readonly property bool below: cue.anchorPoint.y <= height + 22 ||
                         ((cue.bendEditing || cue.tool === "wire") && cue.anchorPoint.y + height + 22 <= cue.height)
        y: Math.max(6,Math.min(cue.height-height-6,Math.round(sidePlacement
            ? cue.anchorPoint.y-height/2 : (below ? cue.anchorPoint.y + 16 : cue.anchorPoint.y - height - 16))))
        width: Math.max(0, Math.min(cue.width - 12, 340, Math.max(title.implicitWidth, help.implicitWidth) + 24))
        height: words.implicitHeight + 14
        radius: 9
        color: "#FA152333"
        border.width: 1; border.color: "#52697C"
        Accessible.role: Accessible.StaticText
        Accessible.name: cue.headline + ". " + cue.instruction
        Column {
            id: words
            x: 12; y: 7; width: Math.max(0, parent.width-24); spacing: 2
            Text {
                id: title
                width: parent.width
                text: cue.headline
                color: cue.accent
                font.pixelSize: 14; font.weight: Font.DemiBold
                textFormat: Text.PlainText; wrapMode: Text.Wrap
            }
            Text {
                id: help
                width: parent.width
                text: cue.instruction
                color: "#F2F6FE"
                font.pixelSize: 13
                textFormat: Text.PlainText; wrapMode: Text.Wrap
            }
        }
    }
}
