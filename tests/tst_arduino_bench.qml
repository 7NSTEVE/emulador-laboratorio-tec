import QtQuick
import QtQuick3D
import QtTest
import "../src/lab_3d/qml" as Lab

// Exercise the actual scene delegate with an isolated controller spy. This test
// never edits a user circuit; integration captures are performed by lab_3d.
Item {
    width: 840; height: 600
    QtObject {
        id: spy
        property var wiresList: []
        property string activeTool: "inspect"
        property string pendingHoleA: ""
        property int wireColor: -1
        property int resets: 0
        property real elapsed: 0
        property var sensorArgs: []
        function arduinoReset() { resets++ }
        function arduinoStep(dt) { elapsed += dt }
        function arduinoSetSensors(cm, c, lx, a0) { sensorArgs = [cm,c,lx,a0] }
        function endpointWorldPos(ep) {
            const i = bench.socketNames.indexOf(ep.slice(4))
            const x = i < 14 ? 63.5 - i * 2.54 - (i >= 8 ? 1.524 : 0) :
                      (i < 20 ? 50.8 + (i - 14) * 2.54 : 35.56 + (i - 20) * 2.54)
            return {x: (x - 11)*.001, y: .0125, z: i < 14 ? .24854 : .2968}
        }
        function holeLabel(s) { return s }
        function addWire(a, b, color) { wiresList = wiresList.concat([{rawA:a,rawB:b,color:color}]); return true }
    }
    View3D {
        id: view
        anchors.fill: parent
        camera: lens
        DirectionalLight { eulerRotation.x: -64 }
        PerspectiveCamera {
            id: lens
            position: Qt.vector3d(.055,.223,.275)
            eulerRotation.x: -90; clipNear: .002; clipFar: 5; fieldOfView: 38
        }
        Lab.ArduinoBench { id: bench; controller: spy }
    }
    TestCase {
        name: "ArduinoBench"
        when: windowShown
        function init() {
            bench.assemblyView = false
            spy.activeTool = "inspect"
            spy.pendingHoleA = ""
            spy.wiresList = []
            spy.elapsed = 0
            spy.resets = 0
            spy.sensorArgs = []
            bench.stateData = { sketchId:"hcsr04_servo_radar",
                sensors:{distanceCm:35, ambientTempC:27, lightLux:460, potA0Volts:1.7},
                actuators:{lcdLine0:"DIST 35", lcdLine1:"TEST", servoAngleDeg:0} }
        }
        function test_lcd_cells_follow_sketch() {
            compare(bench.lcdCell(0), "D")
            compare(bench.lcdCell(4), " ")
            compare(bench.lcdCell(15), "")
            compare(bench.lcdCell(16), "T")
            bench.stateData = {actuators: {lcdLine0:"0123456789abcdefOVERFLOW", lcdLine1:"  0°"}}
            compare(bench.lcdCell(15), "f")
            compare(bench.lcdCell(16), " ")
            compare(bench.lcdCell(18), "0")
            compare(bench.lcdCell(19), "°")
            compare(bench.lcdCell(32), "")
            bench.stateData = {}
            compare(bench.lcdCell(0), "")
            compare(bench.lcdCell(16), "")
        }
        function test_sensor_and_servo() {
            bench.activate("UNO_NEAR")
            compare(spy.sensorArgs, [30,27,460,1.7])
            bench.activate("UNO_FAR")
            compare(spy.sensorArgs, [40,27,460,1.7])
            verify(bench.hint("UNO_SERVO").includes("0°"))
            bench.activate("UNO_SERVO")
            compare(spy.elapsed,.1)
            bench.activate("UNO_RESET")
            compare(spy.resets, 1)
            bench.stateData = {sketchId:"blink_d13"}
            bench.activate("UNO_SERVO")
            compare(spy.elapsed, .1)
            bench.activate("UNO_STEP")
            compare(spy.elapsed, .2)
        }
        function test_sensor_limits() {
            bench.stateData = {sensors:{distanceCm:3, ambientTempC:18, lightLux:45, potA0Volts:-1}}
            bench.activate("UNO_NEAR")
            compare(spy.sensorArgs, [2,18,45,-1])
            bench.stateData = {sensors:{distanceCm:399, ambientTempC:25, lightLux:320, potA0Volts:0}}
            bench.activate("UNO_FAR")
            compare(spy.sensorArgs, [400,25,320,0])
        }
        function test_nominal_and_loaded_pin_values() {
            const pins = []
            pins[13] = {mode:"OUTPUT",theveninV:5,measuredVoltage:4.87805,measuredCurrentA:0.00487805}
            bench.stateData = {couplingSolved:true,pins:pins}
            verify(bench.pinHint("D13").includes("Vth 5.00 V"))
            verify(!bench.pinHint("D13").includes("MNA"))
            spy.wiresList = [{rawA:"ARD:D13",rawB:"H:4:26"}]
            verify(bench.pinHint("D13").includes("MNA 4.878 V, 4.878 mA"))
            bench.stateData = {couplingSolved:false,pins:pins}
            verify(bench.pinHint("D13").includes("sin solución MNA"))
            verify(!bench.pinHint("D13").includes("4.878"))
        }
        function test_ntc_controls_follow_selected_sketch() {
            bench.activate("UNO_HEAT")
            compare(spy.sensorArgs, [])
            function ambient(c) {
                bench.stateData = {sketchId:"ntc_temp_alarm", sensors:{
                    ambientTempC:c, distanceCm:41, lightLux:512, potA0Volts:1.65}}
            }
            ambient(38)
            verify(bench.hint("UNO_COOL").includes("A0 fijo"))
            bench.activate("UNO_HEAT")
            compare(spy.sensorArgs, [41,43,512,1.65])
            bench.activate("UNO_COOL")
            compare(spy.sensorArgs, [41,33,512,1.65])
            ambient(78)
            bench.activate("UNO_HEAT")
            compare(spy.sensorArgs, [41,80,512,1.65])
            ambient(2)
            bench.activate("UNO_COOL")
            compare(spy.sensorArgs, [41,0,512,1.65])
            spy.sensorArgs = []
            ambient(0)
            bench.activate("UNO_COOL")
            compare(spy.sensorArgs, [])
            ambient(80)
            bench.activate("UNO_HEAT")
            compare(spy.sensorArgs, [])
        }
        function test_ntc_picks() {
            function pick(x) {
                const p = view.mapFrom3DScene(Qt.vector3d(x,.0047,.329))
                const hit = view.pick(p.x,p.y).objectHit
                return hit ? hit.objectName : ""
            }
            bench.stateData = {sketchId:"ntc_temp_alarm", sensors:{ambientTempC:38}}
            tryVerify(function(){ return pick(.098) === "UNO_COOL" && pick(.112) === "UNO_HEAT" },5000)
            bench.stateData = {sketchId:"blink_d13"}
            tryVerify(function(){ return !pick(.098) && !pick(.112) },5000)
        }
        function test_wire_is_explicit_and_unique() {
            compare(bench.socketNames.length, 23)
            bench.activate("UNO_PIN_D13")
            verify(!bench.hasWiring)
            spy.activeTool = "wire"
            bench.activate("UNO_PIN_D13")
            verify(!bench.hasWiring)
            spy.pendingHoleA = "H:2:13"
            bench.activate("UNO_PIN_D99")
            verify(!bench.hasWiring)
            bench.activate("UNO_PIN_D13")
            verify(bench.hasWiring)
            compare(spy.wiresList.length,1)
            compare(spy.wiresList[0].rawA, "H:2:13")
            compare(spy.wiresList[0].rawB, "ARD:D13")
            compare(spy.activeTool,"inspect")
            spy.activeTool = "wire"
            bench.activate("UNO_PIN_D13")
            compare(spy.wiresList.length,1)
            spy.wiresList = [{rawA:"ARD:D13",rawB:"H:2:13"}]
            spy.activeTool = "wire"
            bench.activate("UNO_PIN_D13")
            compare(spy.wiresList.length,1)
        }
        function pick(x,y,z) {
            const p = view.mapFrom3DScene(Qt.vector3d(x,y,z))
            const obj = view.pick(p.x,p.y).objectHit
            return obj ? obj.objectName : ""
        }
        function test_assembly_participating_accessories() {
            // A wired board in Blink mode must still be connectable at every
            // anchor. No picking through an invisible HC-SR04 or servo.
            spy.wiresList = [{rawA:"ARD:5V",rawB:"H:2:13"}]
            bench.assemblyView = true
            tryVerify(function() { return pick(.081,.0148,.257) === "UNO_NEAR" &&
                                          pick(.089,.026,.293) === "UNO_SERVO" },5000)
            bench.stateData = {sketchId:"blink_d13", actuators:{lcdLine0:"LAB BLINK D13"}}
            verify(!bench.lcdInUse)
            tryVerify(function() { return !pick(.081,.0148,.257) && !pick(.107,.0148,.257) &&
                                          !pick(.089,.026,.293) },5000)
            verifyPins()
            compare(spy.wiresList.length,1)
            compare(spy.wiresList[0].rawA, "ARD:5V")
            bench.stateData = {sketchId:"ntc_temp_alarm", sensors:{ambientTempC:38}}
            tryVerify(function() { return pick(.098,.0047,.329) === "UNO_COOL" },5000)
            verify(bench.lcdInUse)
            bench.stateData = {sketchId:"dl_p2_i2c_servos_l298n"}
            tryVerify(function() { return pick(.089,.026,.293) === "UNO_SERVO" &&
                                          !pick(.081,.0148,.257) && !pick(.098,.0047,.329) },5000)
            verify(bench.lcdInUse)
            bench.stateData = {sketchId:"adc_voltmeter_a0"}
            verify(bench.lcdInUse)
            verify(!bench.servoInUse)
            bench.stateData = {sketchId:"custom_hex", actuators:{servoAnglesByPin:{"9":0}}}
            verify(bench.servoInUse)
            verify(bench.lcdInUse)
            bench.stateData = {sketchId:"blink_d13"}
            bench.assemblyView = false
            tryVerify(function() { return pick(.081,.0148,.257) === "UNO_NEAR" &&
                                          pick(.089,.026,.293) === "UNO_SERVO" },5000)
            verifyPins()
        }
        function test_single_servo_pin_transform() {
            // Inspect the node that actually parents the 3D arm. Unlike
            // ray-picking tests, this works headlessly without a 3D renderer.
            bench.assemblyView = true
            function expectArm(pin, degrees) {
                const name = "arduino-servo-horn-D" + pin
                tryVerify(function() {
                    const arm = findChild(bench, name)
                    return arm !== null && Math.abs(arm.eulerRotation.y - (degrees - 90)) < .001
                },1000)
                verify(bench.hint("UNO_SERVO").includes("D" + pin + " · " + degrees + "°"))
            }
            bench.stateData = {sketchId:"custom_hex", actuators:{servoAnglesByPin:{"9":0}}}
            expectArm("9", 0)
            bench.stateData = {sketchId:"custom_sketch", actuators:{servoAngleDeg:90, servoAnglesByPin:{"3":0}}}
            expectArm("3", 0)
            bench.stateData = {sketchId:"custom_sketch", actuators:{servoAngleDeg:0, servoAnglesByPin:{"3":90}}}
            expectArm("3", 90)
        }
        function test_header_mouth_and_recess() {
            // Check real ray hits, not just a box with the expected objectName.
            // Four sides of the rim must surround each live terminal, flush at
            // its world height. A ray down the centre must enter the aperture.
            function probe(x,y,z) {
                const p = view.mapFrom3DScene(Qt.vector3d(x,y,z))
                return view.pick(p.x,p.y)
            }
            tryVerify(function() { return pick(-.006,.009,.250) === "UNO_RESET" },5000)
            const offsets = [[1,0],[-1,0],[0,1],[0,-1]]
            for (const pin of bench.socketNames) {
                const anchor = spy.endpointWorldPos("ARD:" + pin)
                const key = "UNO_PIN_" + pin
                for (const d of offsets) {
                    const rim = probe(anchor.x + d[0]*.001,anchor.y,anchor.z + d[1]*.001)
                    verify(!!rim.objectHit, key + " rim missing")
                    compare(rim.objectHit.objectName,key)
                    verify(Math.abs(rim.scenePosition.y - anchor.y) < .00005,
                           key + " rim height " + rim.scenePosition.y)
                }
                const centre = probe(anchor.x,anchor.y,anchor.z)
                verify(!!centre.objectHit, key + " recess missing")
                compare(centre.objectHit.objectName,key)
                const depth = anchor.y - centre.scenePosition.y
                verify(depth > .0007 && depth < .0085, key + " depth (m) " + depth)
            }
        }
        function test_real_3d_picks() {
            tryVerify(function(){ return pick(-.006,.009,.250) === "UNO_RESET" },5000)
            compare(pick(.035,.00975,.2837), "UNO_STEP")
            compare(pick(.081,.0148,.257), "UNO_NEAR")
            compare(pick(.107,.0148,.257), "UNO_FAR")
            compare(pick(.089,.026,.293), "UNO_SERVO")
            verifyPins()
        }
        function verifyPins() {
            compare(bench.socketNames.length, 23)
            for (let i=0;i<bench.socketNames.length;++i) {
                const anchor = spy.endpointWorldPos("ARD:" + bench.socketNames[i])
                compare(pick(anchor.x,.0127,anchor.z), "UNO_PIN_" + bench.socketNames[i])
            }
        }
    }
}

