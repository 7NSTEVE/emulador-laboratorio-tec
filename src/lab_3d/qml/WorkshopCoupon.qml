pragma ComponentBehavior: Bound
import QtQuick

// An isolated, unpowered service coupon. Lengths in millimetres, temperatures
// in Celsius, time advanced by operations, not wall-clock time or frame rate.
// The AVR loader is shared with the native bench; this fixture never runs code.
QtObject {
    id: coupon
    objectName: "workshopCoupon"
    required property var bench
    readonly property var tools: [
        { id: "tool_esd_kit", name: "Pulsera ESD", site: "ground", action: "Conectar", tip: "Descargue la pulsera sobre el tapete de 1 MΩ antes de intervenir los chips." },
        { id: "tool_flush_cutter", name: "Corte al ras", site: "wire", action: "Cortar", tip: "Recorte el cable de 30 a 24 mm para que termine sobre la lengüeta de J1." },
        { id: "tool_wire_stripper", name: "Pelacables", site: "wire", action: "Pelar", tip: "Descubra 5 mm del extremo de cobre AWG 22 sin acortar el conductor." },
        { id: "tool_crimper", name: "Crimpadora", site: "wire", action: "Crimpar", tip: "Comprima el casquillo sobre el cobre desnudo para apoyar la lengüeta en J1." },
        { id: "tool_soldering_iron", name: "Cautín", site: "joint", action: "Soldar", tip: "Deposite soldadura en J1. El modelo necesita que la unión alcance 217 °C.", min: 180, max: 480, preset: 330 },
        { id: "tool_continuity_probe", name: "Continuidad", site: "a", action: "Apoyar punta", tip: "Mida de A a B con las dos puntas. Fuente de 1 mA limitada a 2 V; indica continuidad por debajo de 30 Ω." },
        { id: "tool_microscope", name: "Microscopio", site: "joint", action: "Ampliar", tip: "Inspeccione el filete de J1 y los residuos. Repita para recuperar el campo completo." },
        { id: "tool_thermal_cam", name: "Cámara IR", site: "joint", action: "Explorar", tip: "Compare J1, BGA y R1. El color sigue a la pieza, aun fuera de su huella. La tapa impide medir lo que cubre." },
        { id: "tool_desolder_pump", name: "Desoldador", site: "joint", action: "Aspirar", tip: "Funda y retire el filete de J1. La unión vuelve a quedar abierta.", min: 250, max: 400, preset: 350 },
        { id: "tool_hot_air", name: "Aire caliente", site: "smd", action: "Retirar SMD", tip: "Retire la resistencia de la huella R1 y vuelva a colocarla con aire caliente.", min: 100, max: 500, preset: 315 },
        { id: "tool_bga_rework", name: "Estación BGA", site: "bga", action: "Refundir", tip: "Refunda las 16 bolas de la matriz BGA para asentar el encapsulado.", min: 120, max: 260, preset: 245 },
        { id: "tool_ultrasonic_cleaner", name: "Ultrasonidos", site: "wash", action: "Lavar", tip: "Retire los residuos de fundente en el baño. La placa debe estar por debajo de 60 °C." },
        { id: "tool_programmer", name: "Programador", site: "isp", action: "Grabar HEX", tip: "Grabe y relea la memoria AVR aislada. No ejecuta el archivo ni modifica la placa UNO del laboratorio." },
        { id: "tool_screwdriver_kit", name: "Destornillador", site: "screw", action: "Fijar tapa", tip: "Asiente el tornillo de la cubierta de servicio. La tapa cerrada bloquea el acceso a los chips." }
    ]
    property int selected: 0
    readonly property var tool: tools[selected]
    readonly property string key: tool.id
    property int setpoint: 23
    property string feedback: ""
    property bool accepted: false
    property int operations: 0
    property bool grounded: false
    property real esdVolts: 1000
    property real lengthMm: 30
    property real bareMm: 0
    property bool crimped: false
    property bool soldered: false
    property bool smdInstalled: true
    property bool reflowed: false
    property bool fastened: false
    property bool zoom: false
    property bool infrared: false
    property int fluxMask: 0   // 1 = J1, 2 = R1, 4 = BGA
    property int probeCount: 0
    property real jointC: 23
    property real smdC: 23
    property real bgaC: 23
    property real timeSec: 0
    property string hexText: bench.workshopSampleHex()
    property string flash: ""
    property int programmedBytes: 0
    readonly property bool verified: flash.length > 0 && bench.workshopVerifyHex(hexText, flash)
    readonly property real hottest: Math.max(jointC, smdC, bgaC)
    // IR samples belong to physical subjects, not empty lands. A removed R1
    // sits on the side tray, outside the service cover. No synthetic reading
    // is inferred for a chip concealed under the lid.
    readonly property bool seesBga: !fastened
    readonly property bool seesR1: !fastened || !smdInstalled
    readonly property string r1Name: smdInstalled ? "R1" : "R1 · bandeja"
    function degrees(c) { return c.toFixed(1) + " °C" }
    readonly property string irReport: "IR · J1 " + degrees(jointC)
        + "     BGA " + (seesBga ? degrees(bgaC) : "cubierto")
        + "     " + r1Name + " " + (seesR1 ? degrees(smdC) : "cubierta")
    readonly property string target: key === "tool_continuity_probe" && probeCount === 1 ? "b" : tool.site
    readonly property string verb: key === "tool_screwdriver_kit" && fastened ? "Abrir tapa"
        : key === "tool_hot_air" && !smdInstalled ? "Montar SMD"
        : key === "tool_microscope" && zoom ? "Vista general"
        : key === "tool_thermal_cam" && infrared ? "Salir de IR"
        : key === "tool_esd_kit" && grounded ? "Desconectar"
        : key === "tool_continuity_probe" ? "Punta " + target.toUpperCase() : tool.action
    // 24 mm of 22 AWG + 43 x 2 x .035 mm PCB copper + crimp, joint and
    // two probe contacts. -1 represents an open path, never a measured ohm.
    readonly property real pathOhms: crimped && soldered
        ? 0.00001724 * (lengthMm / 0.326 + 43 / (2 * 0.035)) + 0.010
          + 0.008 * (1 + 0.0039 * (jointC - 23)) + 2 * 0.035 : -1
    readonly property real probeAmps: probeCount === 2 && pathOhms > 0 ? Math.min(0.001, 2 / pathOhms) : 0
    readonly property bool continuity: probeAmps > 0 && pathOhms < 30
    readonly property string reading: probeCount < 2 ? "—" : probeAmps === 0 ? "OL"
        : pathOhms.toFixed(3) + " Ω   ·   " + (probeAmps * pathOhms * 1000).toFixed(3) + " mV"

    readonly property string meterReport: reading + (continuity ? "  ·  continuidad" : "  ·  circuito abierto")
    function choose(i) {
        selected = i
        setpoint = tool.preset || 23
        zoom = false
        infrared = false
        probeCount = 0
        feedback = ""
        accepted = false
    }
    function reset() {
        grounded = crimped = soldered = reflowed = fastened = false
        smdInstalled = true
        lengthMm = 30
        bareMm = timeSec = fluxMask = operations = programmedBytes = 0
        jointC = smdC = bgaC = 23
        esdVolts = 1000
        flash = ""
        hexText = bench.workshopSampleHex()
        choose(0)
    }
    function reject(message) {
        accepted = false
        feedback = message
        return false
    }
    function finish(message) {
        accepted = true
        feedback = message
        ++operations
        return true
    }
    // Independent first-order thermal masses; explicit elapsed time lets
    // learners inspect heat after an action even on slow integrated GPUs.
    function advance(seconds) {
        jointC = 23 + (jointC - 23) * Math.exp(-seconds / 9)
        smdC = 23 + (smdC - 23) * Math.exp(-seconds / 13)
        bgaC = 23 + (bgaC - 23) * Math.exp(-seconds / 20)
        timeSec += seconds
    }
    function cool() {
        advance(60)
        // Preserve the active live instrument, not a stale sampled value.
        feedback = infrared ? irReport : probeCount === 2 ? meterReport
                 : "Pasaron 60 s. Máxima del conjunto: " + degrees(hottest) + "."
        accepted = true
    }
    function heat(site, seconds, tau) {
        const initial = site === "joint" ? jointC : site === "smd" ? smdC : bgaC
        advance(seconds)
        const reached = setpoint + (initial - setpoint) * Math.exp(-seconds / tau)
        if (site === "joint") jointC = reached
        else if (site === "smd") smdC = reached
        else bgaC = reached
        if (reached < 217)
            return reject("Sólo " + reached.toFixed(1) + " °C en el contacto. Aumente la consigna.")
        return true
    }
    function applyAt(site) {
        if (site !== target)
            return reject("Seleccione el punto marcado en la placa.")
        if ((site === "smd" || site === "bga" || site === "isp") && fastened)
            return reject("Abra primero la cubierta con el destornillador.")
        if ((site === "smd" || site === "bga" || site === "isp") && !grounded)
            return reject("Conecte primero la pulsera ESD.")
        switch (key) {
        case "tool_esd_kit":
            grounded = !grounded
            if (!grounded) return finish("Pulsera desconectada. El acceso a los chips vuelve a estar bloqueado.")
            // 100 pF and 1 MΩ; integrate ten time constants, not instant zero.
            esdVolts *= Math.exp(-0.001 / (1000000 * 1e-10))
            advance(0.001)
            return finish("Pulsera a tierra · 1 MΩ · carga residual: " + esdVolts.toPrecision(2) + " V.")
        case "tool_flush_cutter":
            if (lengthMm === 24) return reject("El cable ya está a 24 mm.")
            lengthMm -= 6
            return finish("Corte de 6 mm. Ahora retire el aislante con el pelacables.")
        case "tool_wire_stripper":
            if (lengthMm !== 24) return reject("Corte primero a 24 mm.")
            if (bareMm) return reject("El conductor ya está pelado.")
            bareMm = 5
            return finish("5 mm de cobre expuesto. Coloque el terminal con la crimpadora.")
        case "tool_crimper":
            if (bareMm !== 5) return reject("Faltan 5 mm de conductor desnudo.")
            if (crimped) return reject("El terminal ya está comprimido.")
            crimped = true
            return finish("Casquillo cerrado. Falta soldar la lengüeta a J1.")
        case "tool_soldering_iron":
        case "tool_desolder_pump": {
            const remove = key === "tool_desolder_pump"
            if (!crimped) return reject("Prepare primero el cable: corte, pelado y crimpado.")
            if (remove !== soldered) return reject(remove ? "No hay filete que retirar." : "J1 ya está soldada.")
            if (!heat(site, 3, 1.3)) return false
            soldered = !remove
            fluxMask |= 1
            return finish("J1 · " + jointC.toFixed(1) + " °C · " + (soldered ? "filete formado." : "soldadura retirada.") + " Compruebe la continuidad.")
        }
        case "tool_continuity_probe":
            probeCount = probeCount === 1 ? 2 : 1
            return finish(probeCount === 1 ? "Punta roja en A. Toque B con la negra."
                : meterReport)
        case "tool_microscope":
            zoom = !zoom
            return finish(!zoom ? "Vista general." : "J1 a 3× · " + (soldered ? "filete continuo" : "sin soldadura")
                + (fluxMask & 1 ? " · hay fundente." : " · superficie limpia."))
        case "tool_thermal_cam":
            infrared = !infrared
            return finish(infrared ? irReport : "Cámara IR cerrada.")
        case "tool_hot_air":
            if (!heat(site, 6, 3)) return false
            smdInstalled = !smdInstalled
            fluxMask |= 2
            return finish("R1 · " + smdC.toFixed(1) + " °C · " + (smdInstalled ? "dos contactos soldados." : "resistencia en la bandeja."))
        case "tool_bga_rework":
            if (reflowed) return reject("La matriz de 4 × 4 ya está asentada.")
            if (!heat(site, 25, 8)) return false
            reflowed = true
            fluxMask |= 4
            return finish("BGA · " + bgaC.toFixed(1) + " °C · se asentaron los 16 contactos de la matriz.")
        case "tool_ultrasonic_cleaner":
            if (hottest >= 60) return reject("Baño bloqueado. Deje enfriar la placa con +60 s.")
            if (!fluxMask) return reject("No hay fundente que limpiar.")
            if (fastened) return reject("Retire la cubierta antes de lavar la placa.")
            advance(90)
            fluxMask = 0
            return finish("Baño de 90 s. Placa enjuagada y sin restos de fundente.")
        case "tool_programmer": {
            const result = bench.workshopProgramHex(hexText)
            if (!result.ok) return reject("HEX rechazado: " + result.error)
            if (!bench.workshopVerifyHex(hexText, result.flash)) return reject("La relectura no coincide.")
            flash = result.flash
            programmedBytes = result.count
            return finish("AVR · " + programmedBytes + " B de extensión · relectura íntegra · " + flash.slice(0, 16).toUpperCase())
        }
        case "tool_screwdriver_kit":
            fastened = !fastened
            return finish(fastened ? "Tapa fijada. Los chips ya no están expuestos." : "Tapa abierta. Chips accesibles.")
        }
        return reject("Herramienta no reconocida.")
    }
}
