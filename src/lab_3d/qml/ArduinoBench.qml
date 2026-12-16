pragma ComponentBehavior: Bound
import QtQuick
import QtQuick3D
import QtQuick3D.Helpers

// Virtual bench accessories. The board is in millimetres in this file;
// wire endpoints come from the same world anchors as the electrical bridge.
// UNO R3 layout reference: https://docs.arduino.cc/resources/datasheets/A000066-datasheet.pdf
Node {
    id: bench
    property var controller: bridge
    property var stateData: ({})
    property string selectedPin: ""
    // In the wiring view instantiate only the accessories used by the sketch.
    // Removing inactive pick targets avoids invisible obstacles above jumpers.
    property bool assemblyView: false
    // A direction marker, not a calibrated RPM gauge. Drive it from elapsed
    // board time so pausing the simulation also stops animation and redraws.
    property real motorPhase: 0
    property real motorSeconds: -1
    property string motorProgram: ""
    onStateDataChanged: sampleMotor(stateData)
    function sampleMotor(sample) {
        const now = Number(sample.simTimeSec)
        const program = String(sample.sketchId || "")
        const motor = sample.actuators || ({})
        const dt = now - motorSeconds
        if (motorSeconds < 0 || program !== motorProgram || !Number.isFinite(now) || dt < 0) {
            motorPhase = 0
        } else if (dt > 0) {
            const duty = Math.min(1, Math.max(0, Number(motor.l298nPwm || 0)))
            const sign = motor.l298nDirection === "CW" ? 1 : (motor.l298nDirection === "CCW" ? -1 : 0)
            if (sign && duty > .01) motorPhase = (motorPhase + sign * dt * (6 + 24 * duty) / .033) % 360
        }
        motorSeconds = Number.isFinite(now) ? now : -1
        motorProgram = program
    }
    readonly property bool courseP2: stateData.sketchId === "dl_p2_codigo_ino"
    readonly property bool processControl: stateData.sketchId === "dl_p2_i2c_servos_l298n"
    readonly property bool custom: stateData.sketchId === "custom_hex" || stateData.sketchId === "custom_sketch"
    readonly property var multiServoPins: {
        const byPin = actuators.servoAnglesByPin || ({})
        const keys = Object.keys(byPin)
        if (courseP2 || processControl) return [{pin: "3", tag: "V1·D3"}, {pin: "5", tag: "V2·D5"}, {pin: "6", tag: "V3·D6"}, {pin: "9", tag: "VE·D9"}]
        if (custom && keys.length > 1) return keys.slice(0, 4).map(k => ({pin: k, tag: "D" + k}))
        return []
    }
    readonly property bool multiServoActive: multiServoPins.length > 1
    readonly property bool l298nInUse: processControl ||
            (custom && (actuators.l298nDirection !== undefined && actuators.l298nDirection !== "STOP" || Number(actuators.l298nPwm || 0) > 0.01))
    readonly property bool servoInUse: radar || courseP2 || processControl ||
            (custom && Object.keys(actuators.servoAnglesByPin || {}).length > 0)
    function servoAngleForPin(pinKey) {
        const byPin = actuators.servoAnglesByPin
        // No command during the course greeting or after losing an input.
        // Never substitute the aggregate angle retained from a different port.
        if (courseP2) return byPin && Number.isFinite(byPin[pinKey]) ? byPin[pinKey] : null
        if (byPin && byPin[pinKey] !== undefined && Number.isFinite(Number(byPin[pinKey])))
            return Number(byPin[pinKey])
        return actuators.servoAngleDeg === undefined ? 90 : Number(actuators.servoAngleDeg)
    }
    readonly property bool lcdInUse: thermal || radar || courseP2 || processControl || custom ||
                                      stateData.sketchId === "adc_voltmeter_a0"
    readonly property var pins: stateData.pins || []
    readonly property var sensors: stateData.sensors || ({})
    readonly property var actuators: stateData.actuators || ({})
    readonly property bool radar: stateData.sketchId === "hcsr04_servo_radar"
    readonly property bool thermal: stateData.sketchId === "ntc_temp_alarm"
    readonly property bool hasWiring: {
        const wires = bench.controller.wiresList
        for (let i = 0; i < wires.length; ++i) {
            if (String(wires[i].rawA || wires[i].a).startsWith("ARD:") ||
                String(wires[i].rawB || wires[i].b).startsWith("ARD:")) return true
        }
        return false
    }
    readonly property var socketNames: [
        "D0", "D1", "D2", "D3", "D4", "D5", "D6", "D7", "D8", "D9",
        "D10", "D11", "D12", "D13", "A0", "A1", "A2", "A3", "A4", "A5", "3V3", "5V", "GND"
    ]
    // Fixed cells do not rescale when a line becomes short or goes blank.
    function lcdCell(index) {
        if (index < 0 || index >= 32) return ""
        const line = index < 16 ? actuators.lcdLine0 : actuators.lcdLine1
        return String(line || "").charAt(index % 16)
    }
    function pinHint(pin) {
        const index = socketNames.indexOf(pin)
        if (index < 0) return ""
        const label = "Arduino · " + pin
        if (bench.controller.activeTool === "wire" && bench.controller.pendingHoleA)
            return label + " · conectar a " + bench.controller.holeLabel(bench.controller.pendingHoleA)
        const p = pins[index]
        if (index >= 20) return label + " · alimentación"
        if (!p) return label
        const end = "ARD:" + pin
        const wires = bench.controller.wiresList
        let connected = false
        for (let i = 0; i < wires.length; ++i) {
            const w = wires[i]
            if ((w.rawA || w.a) === end || (w.rawB || w.b) === end) { connected = true; break }
        }
        const loaded = !connected ? "" : (stateData.couplingSolved && Number.isFinite(p.measuredVoltage)
            && Number.isFinite(p.measuredCurrentA) ? " · MNA " + p.measuredVoltage.toFixed(3) + " V, "
            + (1000*p.measuredCurrentA).toFixed(3) + " mA" : " · sin solución MNA")
        return label + " · " + p.mode + " · Vth " + Number(p.theveninV).toFixed(2) + " V" + loaded
               + (p.overcurrentFault ? " · SOBRECORRIENTE" : "")
    }
    // Pick names belong to the same ordered delegates that draw the arms:
    // only the first one uses the legacy unsuffixed ID.
    function servoForKey(key) {
        if (key === "UNO_SERVO") {
            if (multiServoActive) return multiServoPins[0]
            if (radar) return {pin: "9", tag: "D9"}
            if (custom) {
                const pins = Object.keys(actuators.servoAnglesByPin || {})
                if (pins.length === 1) return {pin: pins[0], tag: "D" + pins[0]}
            }
        } else if (multiServoActive) {
            for (let i = 1; i < multiServoPins.length; ++i) {
                const choice = multiServoPins[i]
                if (key === "UNO_SERVO_" + choice.pin) return choice
            }
        }
        return null
    }
    function hint(key) {
        if (key === "UNO_RESET") return "Reiniciar Arduino"
        if (key === "UNO_STEP") return "Arduino · avanzar 0,1 s"
        if (key.startsWith("UNO_SERVO")) {
            const servo = servoForKey(key)
            if (servo) {
                const angle = servoAngleForPin(servo.pin)
                return "Servo " + servo.tag + " · " + (angle === null ? "sin orden" : Math.round(angle) + "°") + " · avanzar 0,1 s"
            }
            return key === "UNO_SERVO" ? "Servo · seleccione hcsr04_servo_radar" : ""
        }
        if (key === "UNO_L298N" && !l298nInUse) return ""
        if (key === "UNO_L298N")
            return "L298N Motor CC · " + String(actuators.l298nDirection || "STOP") + " · PWM " + Math.round(Number(actuators.l298nPwm || 0) * 100) + "%"
        if (key === "UNO_COOL" || key === "UNO_HEAT")
            return "NTC · " + Number(sensors.ambientTempC).toFixed(1) + " °C · " +
                   (key === "UNO_COOL" ? "bajar 5 °C" : "subir 5 °C") +
                   (sensors.potA0Volts >= 0 ? " · A0 fijo por potenciómetro" : "")
        if (key === "UNO_NEAR" || key === "UNO_FAR")
            return "HC-SR04 · " + Number(sensors.distanceCm).toFixed(1) + " cm · " +
                   (key === "UNO_NEAR" ? "acercar objeto 5 cm" : "alejar objeto 5 cm")
        return pinHint(key.slice(8))
    }
    function activate(key) {
        if (key === "UNO_RESET") { bench.controller.arduinoReset(); selectedPin = ""; return }
        if (key === "UNO_STEP" || (key.startsWith("UNO_SERVO") && servoForKey(key)) || (key === "UNO_L298N" && l298nInUse)) {
            bench.controller.arduinoStep(0.1); return
        }
        if (key === "UNO_NEAR" || key === "UNO_FAR") {
            if (sensors.distanceCm === undefined) return
            const cm = Math.min(400, Math.max(2, sensors.distanceCm + (key === "UNO_NEAR" ? -5 : 5)))
            bench.controller.arduinoSetSensors(cm, sensors.ambientTempC, sensors.lightLux, sensors.potA0Volts)
            return
        }
        if (key === "UNO_COOL" || key === "UNO_HEAT") {
            if (!thermal || !Number.isFinite(sensors.ambientTempC)) return
            const c = Math.min(80, Math.max(0, sensors.ambientTempC + (key === "UNO_COOL" ? -5 : 5)))
            if (c !== sensors.ambientTempC)
                bench.controller.arduinoSetSensors(sensors.distanceCm, c, sensors.lightLux, sensors.potA0Volts)
            return
        }
        if (!key.startsWith("UNO_PIN_")) return
        const pin = key.slice(8)
        if (socketNames.indexOf(pin) < 0) return
        selectedPin = selectedPin === pin ? "" : pin
        // A click in inspection mode never modifies a circuit. A new jumper
        // requires the wire tool and a previously selected physical hole.
        const start = bench.controller.pendingHoleA
        if (bench.controller.activeTool !== "wire" || !start) return
        const end = "ARD:" + pin
        const wires = bench.controller.wiresList
        for (let i = 0; i < wires.length; ++i) {
            const w = wires[i]
            if ((w.rawA === end && w.rawB === start) || (w.rawA === start && w.rawB === end)) {
                bench.controller.activeTool = "inspect"
                return
            }
        }
        const color = bench.controller.wireColor >= 0 ? bench.controller.wireColor : (pin === "GND" ? 1 : (pin === "5V" ? 0 : 4))
        if (bench.controller.addWire(start, end, color)) bench.controller.activeTool = "inspect"
    }
    component Part: Model {
        id: part
        property real dx: 1
        property real dy: 1
        property real dz: 1
        property color ink: "#20262a"
        property real metallic: 0.02
        property real matte: 0.52
        property real coat: 0
        property vector3d light: Qt.vector3d(0,0,0)
        source: "#Cube"
        scale: Qt.vector3d(dx / 100, dy / 100, dz / 100)
        pickable: objectName.length > 0
        materials: PrincipledMaterial {
            baseColor: part.ink
            roughness: part.matte
            metalness: part.metallic
            clearcoatAmount: part.coat
            clearcoatRoughnessAmount: .29
            emissiveFactor: part.light
        }
    }
    component Disc: Part {
        source: "#Cylinder"
        dz: dx
    }
    // Sweep a hard-edged profile around a closed outline; the opening stays
    // hollow. Local units are mm. Both pin strips reuse a single socket mesh.
    component Shell: ProceduralMesh {
        required property var profile // [axial position, half-width, half-depth]
        property var outline: [[-1,-1],[1,-1],[1,1],[-1,1]]
        readonly property var mesh: {
            const vertices = [], faces = [], directions = []
            function point(row, corner) {
                return Qt.vector3d(row[1] * corner[0], row[0], row[2] * corner[1])
            }
            for (let i = 1; i < profile.length; ++i) {
                for (let j = 0; j < outline.length; ++j) {
                    const k = (j + 1) % outline.length
                    const a = point(profile[i-1], outline[j]), b = point(profile[i], outline[j])
                    const c = point(profile[i], outline[k]), d = point(profile[i-1], outline[k])
                    const n = b.minus(a).crossProduct(d.minus(a)).normalized()
                    const v = vertices.length
                    vertices.push(a, b, c, d)
                    directions.push(n, n, n, n)
                    faces.push(v, v+1, v+2, v, v+2, v+3)
                }
            }
            return {p: vertices, n: directions, ix: faces}
        }
        primitiveMode: ProceduralMesh.Triangles
        positions: mesh.p
        normals: mesh.n
        indexes: mesh.ix
    }
    component SocketCup: Node {
        id: cup
        required property Geometry shell
        property string key: ""
        property bool selected: false
        Model {
            geometry: cup.shell
            objectName: cup.key
            pickable: objectName.length > 0
            materials: PrincipledMaterial {
                baseColor: cup.selected ? "#008B78" : "#181B21"
                roughness: .43
                emissiveFactor: cup.selected ? Qt.vector3d(.01,.47,.34) : Qt.vector3d(0,0,0)
            }
        }
        // Metal springs sit *inside* the mouth, not above the wire anchor.
        Part { y: -1.22; dx: 1.31; dy: .17; dz: 1.31; ink: "#06080a"; objectName: cup.key }
        Part { y: -.78; x: -.53; dx: .12; dy: .79; dz: .75; ink: "#AB8851"; metallic: .74; matte: .35 }
        Part { y: -.78; x:  .53; dx: .12; dy: .79; dz: .75; ink: "#AB8851"; metallic: .74; matte: .35 }
    }
    // Keep antialiased glyph edges at distance; decals do not intercept hits.
    component Mark: Model {
        id: decal
        required property string caption
        required property real widthMm
        required property real heightMm
        property color tint: "#e9efed"
        source: "#Rectangle"
        eulerRotation.x: -90
        scale: Qt.vector3d(widthMm / 100, heightMm / 100, 1)
        pickable: false; castsShadows: false
        materials: PrincipledMaterial {
            baseColor: decal.tint; roughness: .68
            alphaMode: PrincipledMaterial.Blend
            baseColorMap: Texture {
                generateMipmaps: true; mipFilter: Texture.Linear
                sourceItem: Text {
                    width: Math.round(32 * decal.widthMm); height: Math.round(32 * decal.heightMm)
                    color: "white"; font.family: "Arial"; font.bold: true; font.pixelSize: height
                    fontSizeMode: Text.Fit; minimumPixelSize: 8
                    horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter
                    text: decal.caption
                }
            }
        }
    }
    // Tin terminations on a ceramic body at the original package pitches.
    component Chiplet: Node {
        id: chip
        property color ceramic: "#B5966D"
        y: 4.32
        Part { dx: 2.14; dy: .58; dz: 1.03; ink: "#BFC3C4"; metallic: .79; matte: .27 }
        Part { dx: 1.16; dy: .65; dz: 1.06; ink: chip.ceramic; matte: .4 }
    }
    component PgmStrip: Node {
        Part { y: 5.15; dx: 5; dy: 2.3; dz: 7.6; ink: "#1b1e22" }
        Repeater3D {
            model: 6
            delegate: Part {
                required property int index
                x: (index % 2 - .5)*2.54; y: 7.5; z: (Math.floor(index/2) - 1)*2.54
                dx: .65; dy: 7; dz: .65; ink: "#dcb369"; metallic: .79; matte: .24
            }
        }
    }
    // The expensive geometry and screen textures do not exist when unused.
    Repeater3D {
        model: bench.visible ? 1 : 0
        delegate: Node {
            position: Qt.vector3d(-0.011, 0, 0.246)
            scale: Qt.vector3d(.001, .001, .001)
            // A000066 UNO-TH_Rev3e.brd: x in mm, z = 53.34 - CAD y.
            // Thin mask skins around the exposed laminate at the routed edge.
            Repeater3D {
                model: [[33.02, 26.67, 66.04, 53.34], [67.31, 31.877, 2.54, 32.766]]
                delegate: Node {
                    id: slab
                    required property var modelData
                    x: modelData[0]; z: modelData[1]
                    Part { y: 3.15; dx: slab.modelData[2]; dy: 1.28; dz: slab.modelData[3]; ink: "#777451"; matte: .61 }
                    Part { y: 3.895; dx: slab.modelData[2]; dy: .21; dz: slab.modelData[3]; ink: "#006477"; matte: .36 }
                    Part { y: 2.455; dx: slab.modelData[2]; dy: .11; dz: slab.modelData[3]; ink: "#075460"; matte: .41 }
                }
            }
            Repeater3D {
                model: [[15.24,2.54],[66.04,17.78],[66.04,45.72],[13.97,50.8]]
                delegate: Node {
                    required property var modelData
                    x: modelData[0]; z: modelData[1]
                    Disc { y: 1.2; dx: 4.5; dy: 2.4; ink: "#252a2b" }
                    Disc { y: 4.05; dx: 4.25; dy: .1; ink: "#bdbaa7"; metallic: .79 }
                    Disc { y: 4.13; dx: 3.45; dy: .08; ink: "#716b50"; metallic: .45 }
                    Disc { y: 4.19; dx: 3.15; dy: .06; ink: "#102027" }
                }
            }
            // USB-B: chamfered folded shield, return lip and interior tongue.
            Model {
                x: 1.8; y: 9.6; z: 15.3; eulerRotation.z: 90
                geometry: Shell {
                    outline: [[-1,-1],[.67,-1],[1,-.69],[1,.69],[.67,1],[-1,1]]
                    profile: [[-8,5.6,6],[7.78,5.6,6],[8,5.44,5.84],
                              [8,5.16,5.56],[7.64,5.07,5.47],[-1.8,5.07,5.47]]
                }
                materials: PrincipledMaterial { baseColor: "#AAB3BC"; metalness: .81; roughness: .32 }
            }
            Part { x: 6.3; y: 9.08; z: 15.3; dx: 6.94; dy: 8.74; dz: 10.91; ink: "#30383F" }
            Part { x: -.84; y: 9.52; z: 15.3; dx: 7.55; dy: 3.49; dz: 6.25; ink: "#CECFC0"; matte: .39 }
            Repeater3D {
                model: 2
                delegate: Node {
                    required property int index
                    z: 12.78 + index*5.04
                    Part { x: -.8; y: 15.225; dx: 4.4; dy: .08; dz: .92; ink: "#313E47"; metallic: .65 }
                    Part { x: -.32; y: 15.27; dx: 3.52; dy: .09; dz: .52; ink: "#808D96"; metallic: .84 }
                    Part { x: -.84; y: 11.28; dx: 6.14; dy: .11; dz: .62; ink: "#B6985B"; metallic: .82 }
                    Part { x: -.84; y: 7.75; dx: 6.14; dy: .11; dz: .62; ink: "#B6985B"; metallic: .82 }
                }
            }
            Part { x: 8.79; y: 15.23; z: 15.3; dx: .14; dy: .09; dz: 8; ink: "#495762"; metallic: .64 }
            Part { x: 6.93; y: 9.5; z: 46; dx: 10.12; dy: 11; dz: 9; ink: "#191E23"; matte: .37 }
            Part { x: .45; y: 6.47; z: 46; dx: 3; dy: 4.95; dz: 8.98; ink: "#191D22" }
            Model {
                x: .12; y: 10.2; z: 46; eulerRotation.z: 90
                geometry: Shell {
                    outline: {
                        const ring = []
                        for (let i = 0; i < 40; ++i)
                            ring.push([Math.cos(i*Math.PI/20), Math.sin(i*Math.PI/20)])
                        return ring
                    }
                    profile: [[-1.8,4.45,4.45],[1.78,4.45,4.45],[2.1,4.12,4.12],
                              [2.1,3.51,3.51],[1.8,3.2,3.2],[-1.8,3.2,3.2]]
                }
                materials: PrincipledMaterial { baseColor: "#22262A"; roughness: .36 }
            }
            Disc { x: 1.76; y: 10.2; z: 46; dx: 6.44; dy: .27; eulerRotation.z: 90; ink: "#070a0c" }
            Disc { x: .15; y: 10.2; z: 46; dx: 2.1; dy: 3.1; eulerRotation.z: 90; ink: "#B8B299"; metallic: .76; matte: .28 }
            // DIP-28 moulding, socket, tin shoulders, orientation mark and engraving.
            Part { x: 46.355; y: 5; z: 36.957; dx: 36; dy: 2; dz: 10.1; ink: "#191A1D" }
            Repeater3D {
                model: 28
                delegate: Node {
                    required property int index
                    x: 29.845 + (index % 14) * 2.54; z: index < 14 ? 33.147 : 40.767
                    eulerRotation.y: index < 14 ? 0 : 180
                    Part { y: 6.99; dx: .66; dy: 2.1; dz: .27; ink: "#ACB4B9"; metallic: .73; matte: .32 }
                    Part { y: 7.96; z: .23; dx: .7; dy: .25; dz: .65; ink: "#C5CACE"; metallic: .79; matte: .26 }
                }
            }
            Part { x: 46.355; y: 8; z: 36.957; dx: 35.55; dy: 3.5; dz: 7.15; ink: "#222629"; objectName: "UNO_STEP" }
            Part { x: 46.355; y: 8; z: 36.957; dx: 35.66; dy: .21; dz: 7.32; ink: "#35373A" }
            Part { x: 46.355; y: 9.81; z: 36.957; dx: 35.13; dy: .15; dz: 6.8; ink: "#2B2D30"; matte: .59 }
            Disc { x: 62.45; y: 9.92; z: 34.77; dx: 1.3; dy: .09; ink: "#101318" }
            Mark { x: 46.355; y: 9.94; z: 36.957; widthMm: 21; heightMm: 2.42; caption: "ATMEGA328P-PU"; tint: "#A5A7A0" }
            // USB interface MLF32, plated edges, resonator, regulator and nearby passives.
            Node {
                x: 19.939; z: 18.669
                // The individual MLF32 lands are resolved on the CAD top layer.
                Part { y: 4.16; dx: 5.11; dy: .26; dz: 5.11; ink: "#585F63"; metallic: .61; matte: .37 }
                Part { y: 4.63; dx: 5; dy: 1.2; dz: 5; ink: "#23272b" }
                Disc { x: -1.64; y: 5.25; z: 1.64; dx: .58; dy: .065; ink: "#7D8382" }
                Mark { y: 5.31; widthMm: 4.1; heightMm: 1.25; caption: "16U2"; tint: "#B0B4A9" }
            }
            Part { x: 18.923; y: 4.24; z: 27.178; dx: 11; dy: .48; dz: 4.48; ink: "#868D90"; metallic: .64 }
            Part { x: 18.923; y: 5.19; z: 27.178; dx: 9.72; dy: 1.85; dz: 3.62; ink: "#C3C8C6"; metallic: .76; matte: .25 }
            Part { x: 41.275; y: 4.5; z: 28.448; dx: 3.6; dy: .96; dz: 1.39; ink: "#D4AB82" }
            Part { x: 5.33; y: 4.31; z: 35.941; dx: 2.9; dy: .59; dz: 3.64; ink: "#A4ACB5"; metallic: .78 }
            Repeater3D {
                model: 3
                delegate: Part {
                    required property int index
                    x: 10.44; y: 4.34; z: 35.941 + (index - 1)*2.3114
                    dx: 2.2; dy: .53; dz: .91; ink: "#AFB6B7"; metallic: .76; matte: .36
                }
            }
            // D1, four isolated resistor arrays, U5 and U2 share the artwork
            // coordinate frame; the silvery pad extensions come from EAGLE.
            Part { x: 21.59; y: 4.23; z: 50.546; dx: 5.42; dy: .39; dz: 2.05; ink: "#B8C0BB"; metallic: .77 }
            Part { x: 21.59; y: 5.29; z: 50.546; dx: 4.57; dy: 2.3; dz: 3.6; ink: "#21252B" }
            Part { x: 23.09; y: 6.46; z: 50.546; dx: .55; dy: .06; dz: 3.5; ink: "#A9B1AB" }
            Mark { x: 20.97; y: 6.52; z: 50.546; widthMm: 2.2; heightMm: 1.4; caption: "M7"; tint: "#D2D6D0" }
            Repeater3D {
                model: [[27.94,29.464],[27.94,13.97],[12.827,16.51],[58.42,19.558]]
                delegate: Part {
                    required property var modelData
                    x: modelData[0]; z: modelData[1]; y: 4.37
                    dx: 1.4; dy: .65; dz: 3.17; ink: "#242726"; matte: .57
                }
            }
            Part { x: 19.05; y: 4.65; z: 33.02; dx: 3.02; dy: 1.21; dz: 3.07; ink: "#25282C" }
            Part { x: 21.971; y: 4.61; z: 38.1; dx: 1.61; dy: 1.14; dz: 2.91; ink: "#212426" }
            Repeater3D {
                model: 8
                delegate: Part {
                    required property int index
                    x: 19.05 + (index < 4 ? -1.83 : 1.83); y: 4.26; z: 33.02 + (index%4 - 1.5)*.65
                    dx: .89; dy: .42; dz: .26; ink: "#ABB6B8"; metallic: .76
                }
            }
            Part { x: 7.747; y: 5.04; z: 35.941; dx: 3.62; dy: 2.04; dz: 6.5; ink: "#2B2E32" }
            Part { x: 4.064; y: 4.74; z: 26.797; dx: 3.4; dy: 1.42; dz: 4.8; ink: "#B69A50" }
            Repeater3D {
                model: [[12.065,23.495],[27.94,8.89],[27.94,21.844],[27.94,23.495],
                        [45.72,30.48],[12.7,11.43],[16.002,23.749],[22.225,23.749],
                        [18.415,37.973,90],[25.527,37.973,90],[44.323,42.799]]
                delegate: Chiplet {
                    required property var modelData
                    x: modelData[0]; z: modelData[1]; eulerRotation.y: modelData[2] || 0
                }
            }
            Chiplet { x: 19.05; z: 23.749; ceramic: "#242628" }
            Chiplet { x: 41.275; z: 30.607; ceramic: "#242628" }
            Repeater3D {
                model: 2
                delegate: Node {
                    required property int index
                    x: 18.415 + index * 7.112; z: 44.196
                    Part { y: 4.45; dx: 6.45; dy: .9; dz: 6.5; ink: "#31343A" }
                    Disc { y: 7.27; dx: 6.2; dy: 5.05; ink: "#494B50"; metallic: .44; matte: .34 }
                    Disc { y: 9.86; dx: 6.26; dy: .26; ink: "#959C9E"; metallic: .75; matte: .29 }
                    Disc { y: 10.07; dx: 5.78; dy: .2; ink: "#D6D8D3"; metallic: .69; matte: .34 }
                    Part { y: 10.2; dx: 4.08; dy: .075; dz: .16; ink: "#747F82"; eulerRotation.y: 45 }
                    Part { y: 10.2; dx: 4.08; dy: .075; dz: .16; ink: "#747F82"; eulerRotation.y: -45 }
                    Part { y: 7.32; z: 3.03; dx: 1.44; dy: 4.64; dz: .16; ink: "#BAC2BE" }
                }
            }
            // Live reset and status LED; no shadow state for pin 13.
            Part { x: 6.35; y: 4.45; z: 3.937; dx: 7.74; dy: .9; dz: 6.5; ink: "#161D23" }
            Part { x: 6.35; y: 5.7; z: 3.937; dx: 6.4; dy: 3.4; dz: 6; ink: "#babfc4"; metallic: .65; objectName: "UNO_RESET" }
            Disc { x: 6.35; y: 7.51; z: 3.937; dx: 4.47; dy: .28; ink: "#26292F" }
            Disc { x: 6.35; y: 8.15; z: 3.937; dx: 3.85; dy: 1.5; ink: "#AB2320"; coat: .33; objectName: "UNO_RESET" }
            Part {
                readonly property bool illuminated: !!(bench.pins[13] && bench.pins[13].digitalHigh)
                x: 27.94; y: 4.6; z: 11.176; dx: 2.6; dy: 1.2; dz: 1.55
                ink: illuminated ? "#ffdd65" : "#846c42"
                light: illuminated ? Qt.vector3d(1.2, .54, .04) : Qt.vector3d(0,0,0)
            }
            Part { x: 27.94; y: 4.53; z: 16.764; dx: 2.46; dy: 1; dz: 1.4; ink: "#AB955C" }
            Part { x: 27.94; y: 4.53; z: 19.05; dx: 2.46; dy: 1; dz: 1.4; ink: "#AB955C" }
            Part { x: 58.42; y: 4.6; z: 16.764; dx: 2.5; dy: 1.2; dz: 1.5; ink: "#30de94"; light: Qt.vector3d(.06, .62, .25) }
            // The aperture centre follows the solver endpoint exactly. The shell
            // and its recessed floor have the same interaction identity.
            Shell {
                id: headerLiner
                profile: [[-8.5,1.253,1.28],[-.14,1.259,1.28],[0,1.14,1.15],
                          [0,.86,.86],[-.3,.59,.59],[-1.2,.59,.59]]
            }
            Repeater3D {
                model: bench.socketNames
                delegate: SocketCup {
                    required property string modelData
                    readonly property var point: bench.controller.endpointWorldPos("ARD:" + modelData)
                    shell: headerLiner
                    key: "UNO_PIN_" + modelData
                    selected: modelData === bench.selectedPin
                    x: point.x * 1000 + 11; y: point.y * 1000; z: point.z * 1000 - 246
                }
            }
            // Passive header positions that have no independent solver terminal.
            Repeater3D {
                model: [[18.796,2.54],[21.336,2.54],[23.876,2.54],[26.416,2.54],
                        [27.94,50.8],[30.48,50.8],[33.02,50.8],[43.18,50.8],[45.72,50.8]]
                delegate: SocketCup {
                    required property var modelData
                    shell: headerLiner
                    x: modelData[0]; y: 12.5; z: modelData[1]
                }
            }
            PgmStrip { x: 64.897; z: 25.4 }
            PgmStrip { x: 18.288; z: 7.112; eulerRotation.y: 90 }
            // Silk layer; the shader rejects transparent pixels rather than
            // putting a blended pane over the 3D components and sockets.
            Model {
                source: "#Rectangle"; y: 4.035; x: 34.29; z: 26.67
                eulerRotation.x: -90
                scale: Qt.vector3d(.6858, .5334, 1)
                castsShadows: false; pickable: false
                materials: PrincipledMaterial {
                    baseColor: "#F4FFFC"; roughness: .49
                    clearcoatAmount: .13; clearcoatRoughnessAmount: .33
                    alphaMode: PrincipledMaterial.Mask; alphaCutoff: .35
                    baseColorMap: Texture {
                        generateMipmaps: true; mipFilter: Texture.Linear
                        sourceItem: Item {
                            width: 1372; height: 1067
                            Image {
                                anchors.fill: parent; source: "UnoCopper.svg"
                                sourceSize.width: 1372; sourceSize.height: 1067
                            }
                            Text { x: 648; y: 368; text: "ARDUINO"; font.pixelSize: 52; font.bold: true; color: "white" }
                            Rectangle {
                                x: 932; y: 346; width: 176; height: 102; radius: 21; color: "#EDF4EF"
                                Text { anchors.centerIn: parent; text: "UNO"; font.pixelSize: 72; font.bold: true; color: "#005161" }
                            }
                            Text { x: 769; y: 481; text: "16 MHz"; font.pixelSize: 33; font.bold: true; color: "white" }
                            Text { x: 205; y: 45; text: "RST"; font.pixelSize: 29; font.bold: true; color: "white" }
                            Text { x: 712; y: 185; text: "DIGITAL (PWM ~)"; font.pixelSize: 32; font.bold: true; color: "white" }
                            Text { x: 672; y: 859; text: "POWER"; font.pixelSize: 31; font.bold: true; color: "white" }
                            Text { x: 1039; y: 859; text: "ANALOG IN"; font.pixelSize: 31; font.bold: true; color: "white" }
                            Text { x: 1212; y: 319; text: "ON"; font.pixelSize: 29; font.bold: true; color: "white" }
                            Text { x: 601; y: 318; text: "TX"; font.pixelSize: 28; font.bold: true; color: "white" }
                            Text { x: 601; y: 364; text: "RX"; font.pixelSize: 28; font.bold: true; color: "white" }
                            Text { x: 604; y: 205; text: "L"; font.pixelSize: 30; font.bold: true; color: "white" }
                            Text { x: 1259; y: 601; text: "ICSP"; font.pixelSize: 25; font.bold: true; color: "white" }
                            Repeater {
                                model: 18
                                delegate: Text {
                                    required property int index
                                    x: (63.5 - 2.54 * index - (index >= 8 ? 1.524 : 0)) * 20 - width / 2
                                    // ICSP1 occupies the inboard space behind SDA/SCL.
                                    // Fit their outward Rev3e labels in the 1.26 mm lip.
                                    readonly property bool edgeLabel: index >= 16
                                    width: edgeLabel ? 46 : 87; height: edgeLabel ? 21 : 40
                                    y: edgeLabel ? 2 : 112; rotation: edgeLabel ? 0 : 90
                                    text: index > 13 ? ["GND", "AREF", "SDA", "SCL"][index-14] :
                                          ([3,5,6,9,10,11].indexOf(index) >= 0 ? "~" : "") + index
                                    horizontalAlignment: edgeLabel ? Text.AlignHCenter : Text.AlignLeft
                                    verticalAlignment: Text.AlignVCenter
                                    fontSizeMode: edgeLabel ? Text.Fit : Text.FixedSize
                                    color: "white"; font.pixelSize: edgeLabel ? 17 : (index > 13 ? 23 : 32); font.bold: true
                                }
                            }
                            Repeater {
                                model: ["3V3", "5V", "GND", "GND", "Vin", "A0", "A1", "A2", "A3", "A4", "A5"]
                                delegate: Text {
                                    required property int index
                                    required property string modelData
                                    x: (index < 5 ? 35.56 + 2.54*index : 50.8 + 2.54*(index-5)) * 20 - width / 2
                                    // A0-A5: z=47.60..49.15 mm, clear of the A5 mounting ring.
                                    readonly property bool analogLabel: index >= 5
                                    width: 49; height: analogLabel ? 31 : 39
                                    y: analogLabel ? 952 : 913; text: modelData
                                    horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter
                                    fontSizeMode: analogLabel ? Text.Fit : Text.FixedSize
                                    color: "white"; font.pixelSize: analogLabel ? 27 : 21; font.bold: true
                                }
                            }
                        }
                    }
                }
            }
            // HC-SR04 controls feed the very same sensor environment as the
            // side slider. No hidden cross-connections or mock pulse trains.
            Repeater3D {
                model: !bench.assemblyView || bench.radar ? 1 : 0
                delegate: Node {
                    x: 105; z: bench.multiServoActive ? -6 : 11
                    Part { y: 2; dx: 45; dy: 1.6; dz: 20; ink: "#0F3970"; matte: .44; coat: .13 }
                    Mark { y: 2.87; z: -6.86; widthMm: 13; heightMm: 2.7; caption: "HC-SR04" }
                    Mark { y: 2.87; z: 7.01; widthMm: 15; heightMm: 1.62; caption: "Vcc Trig Echo Gnd" }
                    Repeater3D {
                        model: 4
                        delegate: Node {
                            required property int index
                            x: index < 2 ? -20.45 : 20.45; z: index % 2 ? -8.17 : 8.17
                            Disc { y: 2.89; dx: 2.78; dy: .18; ink: "#CCD1C7"; metallic: .72 }
                            Disc { y: 3; dx: 1.79; dy: .11; ink: "#13263C" }
                        }
                    }
                    Repeater3D {
                        model: 2
                        delegate: Node {
                            required property int index
                            id: receiver
                            readonly property string key: index === 0 ? "UNO_NEAR" : "UNO_FAR"
                            x: index === 0 ? -13 : 13
                            Disc { y: 3.28; dx: 16.43; dy: 1; ink: "#26292D"; matte: .66 }
                            Disc { y: 8.91; dx: 15.91; dy: 10.43; ink: "#BFC4C7"; metallic: .77; matte: .31; objectName: receiver.key }
                            Disc { y: 14.16; dx: 16.14; dy: .58; ink: "#D4D7D5"; metallic: .81; matte: .24; objectName: receiver.key }
                            Disc { y: 14.5; dx: 14.55; dy: .35; ink: "#555e64"; metallic: .64; objectName: receiver.key }
                            Disc { y: 14.73; dx: 13.7; dy: .14; ink: "#18313a"; objectName: receiver.key }
                            // Backing and raised cross-weave terminate inside the lip.
                            Repeater3D {
                                model: 17
                                delegate: Part {
                                    required property int index
                                    z: (index-8) * .76; y: 14.83
                                    dz: .15; dx: 2*Math.sqrt(43.56 - z*z); dy: .07
                                    ink: "#6B777B"; metallic: .66; matte: .34; castsShadows: false
                                }
                            }
                            Repeater3D {
                                model: 17
                                delegate: Part {
                                    required property int index
                                    x: (index-8) * .76; y: 14.9
                                    dx: .18; dz: 2*Math.sqrt(43.56 - x*x); dy: .09
                                    ink: "#737d81"; metallic: .7; castsShadows: false
                                }
                            }
                        }
                    }
                    Part { y: 3.12; dx: 8.54; dy: .64; dz: 4.65; ink: "#969F9F"; metallic: .74 }
                    Part { y: 4.12; dx: 7.5; dy: 1.52; dz: 4; ink: "#C6CBCF"; metallic: .74; matte: .24 }
                    Part { y: 2; z: 10.56; dx: 10.15; dy: 2.54; dz: 2.54; ink: "#21282C" }
                    Repeater3D {
                        model: 4
                        delegate: Part { required property int index; x: (index - 1.5)*2.54; y: 2; z: 12.5; dx: .55; dy: .55; dz: 6.5; ink: "#cfa754"; metallic: .75 }
                    }
                }
            }
            // Servo arm tracks the actual command, including an angle of 0°.
            // Both P2 profiles use four independent servo bodies; only commanded horns are pickable.
            Repeater3D {
                model: (!bench.assemblyView || bench.servoInUse) ? (bench.multiServoActive ? bench.multiServoPins.length : 1) : 0
                delegate: Node {
                    id: srvNode
                    required property int index
                    // For a single custom servo, use the same pin as the hint.
                    // The aggregate angle can belong to a different output.
                    readonly property var selectedServo: bench.multiServoActive
                                                          ? bench.multiServoPins[index] : bench.servoForKey("UNO_SERVO")
                    readonly property string pinKey: selectedServo ? selectedServo.pin : "9"
                    readonly property string tagText: selectedServo ? selectedServo.tag : "D9"
                    readonly property var angle: bench.servoAngleForPin(pinKey)
                    x: bench.multiServoActive ? (91 + (index % 2) * 34) : 104
                    z: bench.multiServoActive ? (20 + Math.floor(index / 2) * 35) : 47
                    Part { y: 10; dx: 22; dy: 20; dz: 12; ink: "#143E7E"; matte: .36; coat: .34; objectName: srvNode.index === 0 ? "UNO_SERVO" : ("UNO_SERVO_" + srvNode.pinKey) }
                    Part { y: 2; dx: 22.5; dy: 3; dz: 12.5; ink: "#173976" }
                    Part { y: 17.5; dx: 32; dy: 2.2; dz: 12.4; ink: "#204884"; coat: .28; objectName: srvNode.index === 0 ? "UNO_SERVO" : ("UNO_SERVO_" + srvNode.pinKey) }
                    Part { y: 14.98; dx: 22.27; dy: .49; dz: 12.17; ink: "#143364"; matte: .44 }
                    Mark { visible: bench.multiServoActive; x: 5.5; y: 20.1; z: 4.75; widthMm: 10; heightMm: 2.2; caption: srvNode.tagText }
                    Repeater3D {
                        model: 2
                        delegate: Node {
                            required property int index
                            x: index ? 13.6 : -13.6
                            Disc { y: 18.63; dx: 3.63; dy: .16; ink: "#456FAA" }
                            Disc { y: 18.78; dx: 2.23; dy: .17; ink: "#132747" }
                        }
                    }
                    Disc { x: 2; y: 20.95; dx: 7; dy: 3.74; ink: "#225295"; matte: .31 }
                    Disc { x: -5; y: 21; dx: 12; dy: 4; ink: "#184788" }
                    Disc { x: -5; y: 23.13; dx: 7.48; dy: .46; ink: "#123764" }
                    Disc { x: -5; y: 23.8; dx: 5; dy: 2; ink: "#e5e4d8" }
                    Repeater3D {
                        model: srvNode.angle === null ? 0 : 1
                        delegate: Node {
                            objectName: "arduino-servo-horn-D" + srvNode.pinKey
                            x: -5; y: 25
                            eulerRotation.y: srvNode.angle - 90
                            Part { x: 6; dx: 20; dy: 1.7; dz: 4.4; ink: "#f0eee2"; objectName: srvNode.index === 0 ? "UNO_SERVO" : ("UNO_SERVO_" + srvNode.pinKey) }
                            Disc { dx: 6; dy: 2.2; ink: "#f0eee2"; objectName: srvNode.index === 0 ? "UNO_SERVO" : ("UNO_SERVO_" + srvNode.pinKey) }
                            Disc { y: 1.2; dx: 2.7; dy: .4; ink: "#B8BABA"; metallic: .75; objectName: srvNode.index === 0 ? "UNO_SERVO" : ("UNO_SERVO_" + srvNode.pinKey) }
                            Part { y: 1.42; dx: 1.64; dy: .09; dz: .34; ink: "#323D44"; eulerRotation.y: 30 }
                            Part { y: 1.42; dx: 1.64; dy: .09; dz: .34; ink: "#323D44"; eulerRotation.y: -60 }
                            Repeater3D {
                                model: 5
                                delegate: Disc {
                                    required property int index
                                    x: 5 + index*2.18; y: .91; dx: .97; dy: .13; ink: "#72818d"; castsShadows: false
                                }
                            }
                        }
                    }
                }
            }
            // The L298N belongs to the teaching extension, not the course sketch.
            Repeater3D {
                model: bench.l298nInUse ? 1 : 0
                delegate: Node {
                    id: l298nNode
                    // Keep the motor and lower PCB outside the servo sweep and mounting tabs.
                    x: bench.multiServoActive ? 160 : 146; z: 72
                    readonly property string dir: String(bench.actuators.l298nDirection || "STOP")
                    readonly property real pwm: Number(bench.actuators.l298nPwm || 0)
                    // Red FR4 L298N PCB (43 x 43 mm)
                    Part { y: 1.6; dx: 43; dy: 1.6; dz: 43; ink: "#9E1B1B"; matte: .38; coat: .22; objectName: "UNO_L298N" }
                    // Seat the board on its corner standoffs. Keep the lettering and
                    // status lights in the free strip between the IC and the terminals.
                    Repeater3D {
                        model: 4
                        delegate: Disc {
                            required property int index
                            x: index < 2 ? -18 : 18; z: index % 2 ? 18 : -18
                            y: .4; dx: 4.4; dy: .8; ink: "#28292B"; matte: .75
                        }
                    }
                    Mark { x: 1; y: 2.5; z: 1; widthMm: 18.8; heightMm: 3.2; caption: "L298N H-BRIDGE" }
                    // Multiwatt-15 IC + black anodized multi-fin aluminum heatsink
                    Part { y: 12.9; z: -5.45; dx: 19.5; dy: 21; dz: 4.6; ink: "#1B1E22"; matte: .46; objectName: "UNO_L298N" }
                    Part { y: 13.9; z: -9; dx: 24; dy: 23; dz: 2.5; ink: "#14171B"; metallic: .55; matte: .42 }
                    Repeater3D {
                        model: 6
                        delegate: Part {
                            required property int index
                            x: -10 + index * 4; y: 13.9; z: -14; dx: 1.4; dy: 23; dz: 7.5
                            ink: "#161A1E"; metallic: .58; matte: .39
                        }
                    }
                    // Three blue screw terminal blocks (OUT1/2, +12V/GND/5V, OUT3/4)
                    Part { x: -17; y: 6.5; z: 4; dx: 7.5; dy: 10; dz: 12; ink: "#125CA6"; matte: .38 }
                    Part { x: 0;   y: 6.5; z: 16; dx: 16; dy: 10; dz: 7.5; ink: "#125CA6"; matte: .38 }
                    Part { x: 17;  y: 6.5; z: 4; dx: 7.5; dy: 10; dz: 12; ink: "#125CA6"; matte: .38 }
                    // Power & direction indicator LEDs
                    Disc { x: -7.5; y: 3.0; z: 5.25; dx: 2.4; dy: 1.2; ink: "#EF4444"; light: Qt.vector3d(0.9, 0.08, 0.08) }
                    Disc {
                        x: 0; y: 3.0; z: 5.25; dx: 2.4; dy: 1.2
                        ink: l298nNode.dir === "CW" ? "#22C55E" : "#1F3B29"
                        light: l298nNode.dir === "CW" ? Qt.vector3d(0.1, 1.3 * l298nNode.pwm, 0.25) : Qt.vector3d(0,0,0)
                    }
                    Disc {
                        x: 7.5; y: 3.0; z: 5.25; dx: 2.4; dy: 1.2
                        ink: l298nNode.dir === "CCW" ? "#F59E0B" : "#3E2F18"
                        light: l298nNode.dir === "CCW" ? Qt.vector3d(1.2 * l298nNode.pwm, 0.7 * l298nNode.pwm, 0.05) : Qt.vector3d(0,0,0)
                    }
                    // Coupled DC Motor adjacent to OUT1/OUT2
                    Node {
                        x: 0; y: 12; z: -39.6
                        Disc { eulerRotation.x: 90; dx: 24; dy: 30; ink: "#A8B0B5"; metallic: .82; matte: .28; objectName: "UNO_L298N" }
                        Disc { z: 15.8; eulerRotation.x: 90; dx: 23.4; dy: 2.8; ink: "#20242A"; matte: .52 }
                        Disc { z: -15.8; eulerRotation.x: 90; dx: 8.5; dy: 2.4; ink: "#8C9499"; metallic: .82; matte: .26 }
                        // Rotating shaft + dual-blade visual tachometer propeller
                        Node {
                            z: -21
                            eulerRotation.z: bench.motorPhase
                            Disc { eulerRotation.x: 90; dx: 2.3; dy: 11; ink: "#D9DFE3"; metallic: .88; matte: .18 }
                            Disc { z: -4; eulerRotation.x: 90; dx: 6.5; dy: 3.0; ink: "#EAB308"; matte: .34 }
                            // Half diagonal 11.23 mm; shaft centre 12 mm above the bench.
                            Part { z: -4; dx: 22; dy: 4.5; dz: 1.2; ink: "#EAB308"; matte: .32 }
                            Part { x: 8; z: -4.7; dx: 3.5; dy: 3.5; dz: 0.3; ink: "#1F2937" }
                        }
                    }
                }
            }
            // Virtual NTC module: adjust the existing environment, not A0 itself.
            // The alarm follows the active sketch's buzzer, not a local threshold.
            Node {
                visible: bench.thermal
                x: 116; z: 78
                Part { y: 1.15; dx: 28; dy: 2.3; dz: 26; ink: "#1f495c" }
                Repeater3D {
                    // Hidden Qt Quick 3D ancestors can still expose pickable children.
                    model: bench.thermal ? 2 : 0
                    delegate: Node {
                        id: pad
                        required property int index
                        readonly property string code: index === 0 ? "UNO_COOL" : "UNO_HEAT"
                        x: index === 0 ? -7 : 7; z: 5
                        Part { y: 2.85; dx: 10; dy: 1.1; dz: 10; ink: "#171e25" }
                        Disc { y: 4; dx: 8.7; dy: 1.4; ink: pad.index === 0 ? "#2667ba" : "#cd4423"; objectName: pad.code }
                        Part { y: 4.73; dx: 5.6; dy: .06; dz: 1.2; ink: "#fcfcff" }
                        Part { visible: pad.index === 1; y: 4.74; dx: 1.2; dy: .07; dz: 5.6; ink: "#fcfcff" }
                    }
                }
                Part { x: -7; y: 2.7; z: -6; dx: 10; dy: .8; dz: 8; ink: "#18232b" }
                Disc { x: -7; y: 3.5; z: -6; dx: 7.84; dy: 1; ink: "#BABBB4"; metallic: .74 }
                Disc { x: -7; y: 4.47; z: -6; dx: 7.3; dy: 1.61; ink: "#562D23"; matte: .34; coat: .45 }
                Mark { x: -7; y: 5.34; z: -6; widthMm: 4.39; heightMm: 1.98; caption: "NTC" }
                Disc { x: 7; y: 3; z: -6; dx: 6.5; dy: 1.4; ink: "#1b2024" }
                Disc {
                    x: 7; y: 3.8; z: -6; dx: 4.8; dy: .5
                    ink: bench.actuators.buzzerOn ? "#ff3426" : "#603838"
                    light: bench.actuators.buzzerOn ? Qt.vector3d(1.2, .05, .03) : Qt.vector3d(0,0,0)
                }
            }
            // Two-line instrument display; both lines are borrowed from the
            // active sketch. This is an indicator, not an extra MNA peripheral.
            Repeater3D {
                model: !bench.assemblyView || bench.lcdInUse ? 1 : 0
                delegate: Node {
                    x: 60; z: 78
                    Part { y: 1.6; dx: 80; dy: 1.6; dz: 26; ink: "#0A4E3D"; coat: .12 }
                    // Exposed plated 1x16 lands along the module edge.
                    Repeater3D {
                        model: 16
                        delegate: Node {
                            required property int index
                            x: -32.51 + 2.54*index; z: -11.77
                            Disc { y: 2.46; dx: 1.82; dy: .16; ink: "#C4AD73"; metallic: .72; matte: .33 }
                            Disc { y: 2.56; dx: .96; dy: .09; ink: "#0A211F" }
                        }
                    }
                    Part { y: 4.5; dx: 72; dy: 4.3; dz: 21; ink: "#22282B"; matte: .44 }
                    Part { y: 6.69; dx: 70.71; dy: .22; dz: 20.28; ink: "#3A4143"; metallic: .4; matte: .36 }
                    Part { y: 6.88; dx: 66.28; dy: .25; dz: 17.24; ink: "#101617"; matte: .55 }
                    Repeater3D {
                        model: 4
                        delegate: Node {
                            required property int index
                            x: index < 2 ? -37.7 : 37.7; z: index % 2 ? 10 : -10
                            Disc { y: 2.51; dx: 3.55; dy: .29; ink: "#C3AB72"; metallic: .68 }
                            Disc { y: 2.68; dx: 2.44; dy: .13; ink: "#192A25" }
                            Disc { y: .42; dx: 3.62; dy: .84; ink: "#222729" }
                        }
                    }
                    Model {
                        source: "#Rectangle"; y: 7.045
                        eulerRotation.x: -90; scale: Qt.vector3d(.648,.16,1)
                        castsShadows: false; pickable: false
                        materials: PrincipledMaterial {
                            lighting: PrincipledMaterial.NoLighting
                            baseColorMap: Texture {
                                sourceItem: Rectangle {
                                    width: 648; height: 160
                                    gradient: Gradient {
                                        GradientStop { position: 0; color: "#0B2926" }
                                        GradientStop { position: .14; color: "#204F42" }
                                        GradientStop { position: .82; color: "#193F36" }
                                        GradientStop { position: 1; color: "#0B2926" }
                                    }
                                    Repeater {
                                        model: 32
                                        delegate: Rectangle {
                                            id: cell
                                            required property int index
                                            x: 6 + (index % 16) * 40; y: index < 16 ? 10 : 84
                                            width: 36; height: 66; radius: 1; color: "#29091A0E"
                                            Text {
                                                anchors.centerIn: parent
                                                text: bench.lcdCell(cell.index)
                                                color: "#C2FFAC"; font.family: "Consolas"; font.pixelSize: 57
                                                textFormat: Text.PlainText
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}

