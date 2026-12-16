import QtQuick
import QtTest
import "../src/lab_3d/qml" as Lab

Item {
    width: 360
    height: 760
    QtObject {
        id: model
        property int presetId: 0
        property var connectionTraces: []
    }
    Lab.ConnectionInspector {
        id: inspector
        width: 316
        controller: model
    }
    TestCase {
        id: tests
        name: "ConnectionInspector"
        when: windowShown
        function row(key, mesh, stems) {
            return { traceKey:key, title:key, route:"a5 ↔ II:f12", detail:"Nodo B2S11R",
                     hasMesh:mesh, stems:stems }
        }
        function button(key) {
            const target = findChild(inspector, "connection:" + key)
            verify(!!target)
            return target
        }
        function init() {
            inspector.visible = true
            inspector.expanded = false
            inspector.selectedKey = ""
            model.presetId = 0
            model.connectionTraces = [row("wire:W1",true,1),row("wire:W2",true,1),
                                      row("gds:1",true,0),row("gds:2",false,0)]
        }
        function test_toggle_highlight_keeps_topology() {
            const snapshot = JSON.stringify(model.connectionTraces)
            compare(inspector.rows.length,0)
            mouseClick(findChild(inspector, "toggleConnections"))
            compare(inspector.rows.length,4)
            // Repeater gives delegates a non-zero implicit width before the
            // layout has separated their hit rectangles. Wait for geometry.
            verify(waitForPolish(inspector))
            tryVerify(function() {
                const w1 = button("wire:W1"), w2 = button("wire:W2"), gds = button("gds:1")
                return w2.width > 0 && w2.height > 0 && w2.y >= w1.y + w1.height
                    && gds.y >= w2.y + w2.height
            })
            mouseClick(button("wire:W2"))
            compare(inspector.focusedLead,"wire:W2")
            verify(inspector.follows("wire:W2",0))
            verify(!inspector.follows("wire:W1",0))
            verify(inspector.follows("wire:W1",1)) // shared cable before the fork
            verify(!inspector.follows("wire:W1",2))
            verify(waitForPolish(inspector))
            mouseClick(button("wire:W2"))
            compare(inspector.focusedLead,"")
            compare(JSON.stringify(model.connectionTraces),snapshot)
        }
        function test_mesh_not_connectivity() {
            inspector.expanded = true
            verify(!button("gds:2").enabled)
            verify(button("gds:1").enabled)
            inspector.selectedKey = "gds:1"
            compare(inspector.focusedLead,"gds:1")
            model.connectionTraces = [row("gds:1",false,0)]
            compare(inspector.focusedLead,"")
            model.connectionTraces = [row("gds:1",true,0)]
            compare(inspector.focusedLead,"")
        }
        function test_no_stale_focus() {
            inspector.expanded = true
            inspector.selectedKey = "wire:W1"
            compare(inspector.focusedLead,"wire:W1")
            model.presetId = 10
            compare(inspector.focusedLead,"")
            inspector.selectedKey = "wire:W1"
            inspector.visible = false
            compare(inspector.focusedLead,"")
            inspector.visible = true
            compare(inspector.focusedLead,"")
            inspector.selectedKey = "wire:W2"
            inspector.expanded = false
            compare(inspector.focusedLead,"")
        }
    }
}
