import QtQuick
import QtTest
import "../src/lab_3d/qml" as Lab

// Exercise the production viewer without simulating a hardware measurement.
// The native bridge has a separate test for Verilog and VCD ingestion.
Item {
    id: host
    width: 390; height: 1020
    QtObject {
        id: bridge
        property var hdlVcdMap: ({})
        property string sent: ""
        signal digitalChanged()
        function verilogSimulate(src) { sent = src; return {ok:true} }
    }
    Lab.TecDigitalExtension {
        id: panel
        width: 376; height: implicitHeight
        bridgeRef: bridge; subTab: 2
    }
    TestCase {
        name: "DigitalWaveform"
        when: windowShown
        function control(id) {
            const c = findChild(panel, id)
            verify(!!c, "Missing control: " + id)
            return c
        }
        function init() {
            const a = []
            for (let i=0; i<8; ++i) {
                a.push({name:"dut.child"+i+".long_alias",width:1,type:"wire",
                        changes:[{t:0,v:"0"}, {t:5,v:"x"}, {t:10,v:"z"}, {t:30,v:"1"}]})
            }
            bridge.hdlVcdMap = {ok:true, end_time:40, console_log:"A\nB\n", timescale:"10ps", channels:a}
            bridge.digitalChanged()
            wait(16)
        }
        function test_native_time_and_pages() {
            compare(panel.endTick,40)
            compare(panel.consoleText,"A\nB")
            compare(panel.formatTime(panel.t2-panel.t1),"200 ps")
            verify(control("vcdDelta").text.indexOf("Δt: 200 ps") >= 0)
            compare(control("vcdPage").text,"Señales 1–7 de 8")
            verify(control("vcdRow1").text.indexOf("dut.child0.long_alias") >= 0)
            verify(control("vcdRow1").text.indexOf("T1: X") >= 0)
            verify(control("vcdRow1").text.indexOf("T2: Z") >= 0)
            mouseClick(control("vcdNextPage"))
            compare(control("vcdPage").text,"Señales 8–8 de 8")
            verify(control("vcdRow8").text.indexOf("dut.child7.long_alias") >= 0)
            verify(!control("vcdNextPage").enabled)
            mouseClick(control("vcdPreviousPage"))
            compare(panel.pageStart,0)
        }
        function test_values_preserve_unknown_and_precision() {
            compare(panel.valueText({width:4},"10xz"),"10XZ")
            compare(panel.valueText({width:9},"000000010"),"0x002")
            compare(panel.valueText({width:64},"1".repeat(64)),"0xFFFFFFFFFFFFFFFF")
            compare(panel.valueText({width:32,type:"real"},"10"),"10")
            const ch={changes:[{t:8,v:"1"},{t:8,v:"0"}],width:1}
            compare(panel.reading(ch,7),"sin muestra")
            compare(panel.reading(ch,8),"0")
        }
        function test_cutoff_exclusive_and_no_extrapolation() {
            const a=[]
            for (let i=0; i<401; ++i) a.push({t:i,v:String(i%2)})
            const ch={name:"clk",width:1,type:"reg",changes:a,truncated:true,changeCount:500,validUntil:401}
            bridge.hdlVcdMap={ok:true, endTime:500, channels:[ch], truncated:true, consoleLog:"Listo",timescale:"1ns"}
            bridge.digitalChanged()
            wait(16)
            compare(panel.reading(ch,399),"1")
            compare(panel.reading(ch,400),"0")
            compare(panel.reading(ch,401),"sin datos")
            compare(panel.reading(ch,499),"sin datos")
            verify(control("vcdTruncation").visible)
            verify(control("vcdRow1").text.indexOf("401/500") >= 0)
            compare(control("vcdConsole").text,"Listo")
            panel.moveCursor(2,401)
            verify(control("vcdRow1").text.indexOf("T2: sin datos") >= 0)
        }
        function test_keyboard_zoom_preserves_time() {
            const f=control("vcdT1")
            f.forceActiveFocus()
            keyClick(Qt.Key_Up)
            compare(panel.t1,9)
            keyClick(Qt.Key_Down)
            compare(panel.t1,8)
            mouseClick(control("vcdZoomIn"))
            compare(panel.tickSpan,20)
            compare(panel.t1,8)
            compare(panel.t2,28)
            mouseClick(control("vcdPanRight"))
            compare(panel.viewEnd,40)
            panel.moveCursor(1,0)
            compare(panel.viewStart,0)
            compare(panel.t2,28)
            mouseClick(control("vcdZoomOut"))
            compare(panel.tickSpan,40)
        }
        function test_incomplete_and_zero_duration_are_distinct() {
            const ch={name:"bus",width:4,changes:[{t:0,v:"0011"}]}
            bridge.hdlVcdMap={ok:true, endTime:0, channels:[ch], timescale:"100fs"}
            compare(panel.endTick,0)
            verify(!control("vcdCanvas").visible)
            compare(panel.reading(ch,0),"0x3")
            compare(panel.formatTime(0),"0 fs")
            bridge.hdlVcdMap={ok:true, channels:[ch]}
            verify(!panel.usableTrace)
            bridge.hdlVcdMap={ok:true, endTime:9007199254740992, channels:[ch]}
            verify(!panel.usableTrace)
            bridge.hdlVcdMap={ok:false, error:"Diseño no válido"}
            verify(control("vcdTraceStatus").text.indexOf("Diseño no válido") >= 0)
            verify(!control("vcdTruncation").visible)
        }
        function test_preset_keeps_custom_source() {
            const field=control("hdlCode")
            field.text="module untouched; endmodule"
            verify(panel.selectHdlPreset("multiplier_fsm"))
            verify(bridge.sent.indexOf("count <= 6'd5")>=0)
            verify(panel.selectHdlPreset("multiplier_seq"))
            verify(bridge.sent.indexOf("count <= 6'd32")>=0)
            compare(field.text,"module untouched; endmodule")
            verify(!panel.selectHdlPreset("missing"))
        }
    }
}
