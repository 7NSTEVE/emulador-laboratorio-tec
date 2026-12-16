pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick3D
import QtQuick3D.Helpers

// Local millimetres, schematic proportions only. The preview never owns or
// changes a circuit: the parent rechecks the live interlock on confirmation.
Item {
    id: cut
    objectName: "fuseCutaway"
    readonly property string toolId: "tool_tweezers"
    required property bool lightRendering
    required property bool allowed
    signal confirmed()
    signal cancelled()

    property int step: 0
    property real progress: 0
    // Optical inspection only. It must not change the actual fuse, current,
    // stage, latch or pending history. Travel always uses the whole fixture.
    property bool detailView: false
    readonly property string focusTitle: ["Elemento abierto", "Repuesto", "Agarre de las pinzas", "Asiento del cartucho"][step]
    readonly property real pocketZ: -13.2
    readonly property bool ready: allowed && !travel.running
    readonly property var instructions: [
        "Retire el fusible abierto del soporte.",
        "Tome el repuesto de la bandeja derecha.",
        "Encaje los dos extremos en los contactos.",
        "El repuesto está en posición. Confirme para restablecer la entrada."
    ]
    function phase(a, b) { return Math.max(0, Math.min(1, (progress - a) / (b - a))) }
    function advance(expected) {
        if (!ready || step !== expected) return
        if (step === 3) { confirmed(); return }
        detailView = false
        step++
        travel.to = step
        travel.start()
    }
    NumberAnimation {
        id: travel
        target: cut; property: "progress"; duration: 390
        easing.type: Easing.InOutQuad
    }
    // Native QA and accessible controls operate on the same active cartridge
    // as the View3D pick. Return scene (window) pixels, not texture pixels.
    // Project both actual tube centres. X remains along the ferrules,
    // so separation in image Y is the limiting visibility constraint.
    function projectedSpacing() {
        const old = scene.mapFrom3DScene(spent.scenePosition)
        const replacement = scene.mapFrom3DScene(spare.scenePosition)
        return Qt.point(old.y, replacement.y)
    }
    function pickTarget() {
        const p = scene.mapFrom3DScene(step === 0 ? spent.scenePosition : spare.scenePosition)
        return scene.mapToItem(null, p.x, p.y)
    }

    // Only this modal allocates its small mesh cache, released on close.
    // A local probe uses the same studio file as the workbench in Alta.
    readonly property string probeSource: !lightRendering && typeof studioIblUrl !== "undefined"
                                          ? studioIblUrl : ""
    component Part: Model {
        id: part
        required property real sx
        required property real sy
        required property real sz
        property color tint: "#C4D2D8"
        property real metal: .59
        property real matte: .31
        property real polish: 0
        source: "#Cube"
        scale: Qt.vector3d(sx / 100, sy / 100, sz / 100)
        pickable: false
        castsShadows: !cut.lightRendering && tint.a >= .999
        receivesShadows: !cut.lightRendering
        materials: PrincipledMaterial {
            baseColor: part.tint
            metalness: cut.lightRendering ? Math.min(part.metal, .48) : part.metal
            roughness: part.matte
            clearcoatAmount: cut.lightRendering ? 0 : part.polish
            clearcoatRoughnessAmount: .18
            alphaMode: part.tint.a < 1 ? PrincipledMaterial.Blend : PrincipledMaterial.Default
        }
    }
    // Milled stock with radius in millimetres, a satin bevel and smooth
    // corner normals. Local bounds remain ±50 to preserve dimensional checks.
    component Stock: Part {
        id: stock
        property real radius: .6
        source: ""
        geometry: ProceduralMesh {
            id: stockMesh
            readonly property var shape: {
                const v = [], n = [], ix = []
                const w = stock.sx, d = stock.sz, h = stock.sy
                const r = Math.min(stock.radius, w*.49, d*.49)
                const bevel = Math.min(r*.45,h*.23,.38)
                const steps = cut.lightRendering ? 2 : 5
                const count = (steps+1)*4
                // Normals before model scaling: compensate for the later
                // inverse transpose, including on the thin solder-mask layer.
                for (const row of [[-h*.5,bevel,-1],[-h*.5+bevel,0,0],
                                   [h*.5-bevel,0,0],[h*.5,bevel,1]]) {
                    for (let c=0;c<4;++c) {
                        const cx = (c===0 || c===3 ? 1:-1)*(w*.5-r)
                        const cz = (c<=1 ? 1:-1)*(d*.5-r)
                        for (let j=0;j<=steps;++j) {
                            const a = Math.PI/2*(c+j/steps)
                            const x = Math.cos(a), z = Math.sin(a)
                            v.push(Qt.vector3d(100*(cx+(r-row[1])*x)/w,
                                               100*row[0]/h,100*(cz+(r-row[1])*z)/d))
                            n.push(row[2]===0 ? Qt.vector3d(x*w,0,z*d).normalized()
                                             : Qt.vector3d(0,row[2],0))
                        }
                    }
                }
                for (let i=0;i<count;++i) {
                    const k = (i+1)%count
                    for (let s=0;s<3*count;s+=count)
                        ix.push(s+i,s+i+count,s+k, s+k,s+i+count,s+k+count)
                    if (i>0 && i<count-1)
                        ix.push(0,i,k, 3*count,3*count+k,3*count+i)
                }
                return { v:v,n:n,ix:ix }
            }
            primitiveMode: ProceduralMesh.Triangles
            positions: shape.v; normals: shape.n; indexes: shape.ix
        }
    }
    // Rolled cap, with its thin folded lip, swage and stamped end face
    // formed from one profile. The cylindrical bearing remains Ø6.4.
    component Ferrule: Part {
        id: ferrule
        required property int side
        x: side*13; eulerRotation.z: -90*side
        sx: 6.4; sy: 6; sz: 6.4
        metal: .79; matte: .27; tint: "#C7CED4"
        source: ""
        geometry: ProceduralMesh {
            id: swage
            readonly property var shape: {
                const v=[], n=[], ix=[]
                const count=cut.lightRendering?20:40
                const outline=[[-3,.01],[-3,3.07],[-2.88,3.2],[-2.62,3.2],
                               [-2.5,3.08],[-2.34,3.08],[-2.17,3.2],[-1.88,3.2],
                               [2.57,3.2],[2.82,3.15],[2.98,2.95],[3,2.7],
                               [3,1.83],[2.92,1.68],[2.92,.01]]
                for (let j=0;j<outline.length;++j) {
                    const pre=outline[Math.max(0,j-1)], post=outline[Math.min(outline.length-1,j+1)]
                    for (let i=0;i<count;++i) {
                        const a=2*Math.PI*i/count, ca=Math.cos(a), sa=Math.sin(a)
                        v.push(Qt.vector3d(ca*outline[j][1]*100/6.4,outline[j][0]*100/6,sa*outline[j][1]*100/6.4))
                        n.push(Qt.vector3d(ca*(post[0]-pre[0])*6.4,(pre[1]-post[1])*6,sa*(post[0]-pre[0])*6.4).normalized())
                        const p=j*count+i, q=j*count+(i+1)%count
                        if (j+1<outline.length) ix.push(p,p+count,q, q,p+count,q+count)
                    }
                }
                return { v:v,n:n,ix:ix }
            }
            primitiveMode: ProceduralMesh.Triangles
            positions: shape.v; normals: shape.n; indexes: shape.ix
        }
    }
    component Cartridge: Node {
        id: tube
        required property bool broken
        required property bool targetNow
        property string hitName: broken ? "spentGlass" : "spareGlass"
        Part {
            objectName: tube.hitName
            source: "#Cylinder"; eulerRotation.z: 90
            sx: 6; sy: 20; sz: 6; metal: .015; matte: .16; polish: .51
            tint: tube.broken ? "#5EC49574" : "#48A1DDE4"
            pickable: tube.targetNow
        }
        // The small reflected strip is on the upper rear quadrant of the
        // glass. Keep the middle unobstructed for the actual fuse link.
        Part { y: 2.99; z: .22; sx: 18.3; sy: .05; sz: .16; tint: "#8CD4F6FB"; metal: .05 }
        Part { y: .12; z: 2.99; sx: 18.3; sy: .11; sz: .04; tint: "#63A6D2DF"; metal: .04 }
        Part {
            visible: !tube.broken; source: "#Cylinder"; eulerRotation.z: 90
            sx: .34; sy: 20.2; sz: .34; tint: "#FFF0CF"; metal: .42; matte: .27
        }
        Repeater3D {
            model: [-1,1]
            delegate: Node {
                required property int modelData
                id: endRing
                Part {
                    visible: tube.broken
                    source: "#Cylinder"; eulerRotation.z: 86
                    x: 5.9*endRing.modelData; y: .28*endRing.modelData
                    sx: .34; sy: 8.36; sz: .34; tint: "#E3B88B"; metal: .39
                }
                Part {
                    visible: tube.broken
                    source: "#Sphere"; x: 1.74*endRing.modelData; y: .57*endRing.modelData
                    sx: .72; sy: .57; sz: .61; tint: "#734531"; metal: .58; matte: .45
                }
                Part {
                    x: endRing.modelData*9.53; source: "#Cylinder"; eulerRotation.z: 90
                    sx: 6.05; sy: .85; sz: 6.05; metal: .14
                    tint: tube.broken ? "#CD5A32" : "#14896D"
                }
            }
        }
        Ferrule {
            objectName: tube.broken ? "spentCapA" : "fuseCapA"
            side: -1; pickable: tube.targetNow
        }
        Ferrule {
            objectName: tube.broken ? "spentCapB" : "fuseCapB"
            side: 1; pickable: tube.targetNow
        }
    }
    component CutButton: Button {
        id: button
        property bool primary: false
        implicitHeight: 36
        implicitWidth: label.implicitWidth + 32
        opacity: enabled ? 1 : .65
        background: Rectangle {
            radius: 7
            color: button.primary ? (button.down ? "#4CB8B3" : button.hovered ? "#95EFE0" : "#72DCCC")
                                  : (button.hovered ? "#344E61" : "#213646")
            border.color: button.visualFocus ? "#FCF6CA" : button.primary ? "#72DCCC" : "#4F687B"
            border.width: button.visualFocus ? 2 : 1
        }
        contentItem: Label {
            id: label
            text: button.text; color: button.primary ? "#052F32" : "#F1F8FF"
            horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter
            font.pixelSize: 14; font.weight: Font.DemiBold
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 10
        RowLayout {
            Layout.fillWidth: true
            ColumnLayout {
                spacing: 2
                Label {
                    text: "GDM-8341    /    CORTE DIDÁCTICO"
                    font.pixelSize: 12; font.weight: Font.DemiBold; font.letterSpacing: 1.1; color: "#89C6E8"
                }
                Label {
                    text: "Fusible virtual de mA"; font.pixelSize: 22; font.weight: Font.DemiBold; color: "#F2F7FC"
                }
            }
            Item { Layout.fillWidth: true }
            CutButton {
                objectName: "fuseDetail"
                visible: cut.width >= 585
                text: cut.detailView ? "Vista general" : "Ver detalle"
                Accessible.description: "Examinar el cartucho sin retirarlo ni cambiar la medición"
                enabled: cut.ready
                onClicked: cut.detailView = !cut.detailView
            }
            ColumnLayout {
                spacing: 3
                Label {
                    Layout.alignment: Qt.AlignRight
                    text: "Pinza ESD"; color: "#E2EDF5"; font.pixelSize: 15; font.weight: Font.DemiBold
                }
                Label {
                    Layout.alignment: Qt.AlignRight
                    text: cut.allowed ? "Ambas puntas desconectadas" : "Reposición bloqueada"
                    font.pixelSize: 13; color: cut.allowed ? "#7FE8D6" : "#FCD395"
                }
            }
        }

        Item {
            id: viewport
            Layout.fillWidth: true; Layout.fillHeight: true
            Layout.minimumHeight: 150
            View3D {
                id: scene
                objectName: "fuseViewport"
                anchors.fill: parent
                camera: cutCam
                // Keep the light profile free of shadow maps and ambient
                // occlusion. Neither profile needs a continuous render loop.
                readonly property real renderScale: Math.min(Math.max(1.2,Screen.devicePixelRatio || 1),1024/Math.max(1,width))
                explicitTextureWidth: cut.lightRendering ? Math.max(1, Math.round(width * renderScale)) : 0
                explicitTextureHeight: cut.lightRendering ? Math.max(1, Math.round(height * renderScale)) : 0
                Texture { id: studio; source: cut.probeSource }
                environment: SceneEnvironment {
                    backgroundMode: SceneEnvironment.Color
                    clearColor: "#192C3C"
                    antialiasingMode: cut.lightRendering ? SceneEnvironment.NoAA : SceneEnvironment.MSAA
                    antialiasingQuality: SceneEnvironment.Medium
                    lightProbe: cut.probeSource.length ? studio : null
                    probeExposure: .66
                    aoStrength: cut.lightRendering ? 0 : 39
                    aoDistance: 1.9
                    aoSoftness: 52
                    aoBias: .055
                    aoSampleRate: 2
                }
                DirectionalLight {
                    eulerRotation: Qt.vector3d(-51, -32, 0)
                    color: "#FFF3DF"
                    ambientColor: cut.probeSource.length ? "#2F3742" : "#626E78"
                    brightness: 1.27
                    castsShadow: !cut.lightRendering
                    shadowMapQuality: Light.ShadowMapQualityHigh
                    shadowMapFar: 270
                    shadowBias: .032
                    shadowFactor: 66
                    softShadowQuality: Light.PCF8
                }
                DirectionalLight {
                    eulerRotation: Qt.vector3d(-29, 135, 0)
                    color: "#CFEAFF"; brightness: cut.lightRendering ? .87 : .53
                }
                Node {
                    // Frame the full arc above the rear pocket as well as
                    // the front lip, leaving room for both native captions.
                    // During pickup the new glass is 9 mm above the holder.
                    // At 33 degrees its projection used to cover the old glass
                    // even though it sits 18.2 mm farther forward in the tray.
                    x: !cut.detailView ? 0 : cut.step === 1 ? 21 : cut.step === 3 ? -23.5 : -20
                    y: !cut.detailView ? 6.8 : cut.step === 2 ? 18.85 : cut.step === 3 ? 7.3 : 5.9
                    z: cut.detailView ? 5 : 0
                    eulerRotation.x: !cut.detailView ? -53 : cut.step === 2 ? -55 : -33
                    OrthographicCamera {
                        id: cutCam
                        objectName: "fuseOptics"
                        z: 175; clipNear: 1; clipFar: 300
                        horizontalMagnification: cut.detailView
                            ? Math.min(scene.width / 44, scene.height / 25)
                            : Math.min(scene.width / 98, scene.height / 59)
                        verticalMagnification: horizontalMagnification
                    }
                }
                // Moulded ESD tray: the underside, polished edge, polymer
                // liner and recessed storage pockets read as separate stock.
                Stock { y: -2.55; sx: 86; sy: 2.2; sz: 42; radius: 3.1; tint: "#263845"; metal: .13; matte: .56 }
                Stock { y: -1.41; sx: 85.6; sy: .38; sz: 41.6; radius: 3; tint: "#79909D"; metal: .49; matte: .34 }
                Stock { y: -1; sx: 85; sy: .55; sz: 41; radius: 2.9; tint: "#495D6B"; metal: .16; matte: .55 }
                // FR-4 edge with a dark solder mask, modest silkscreen and
                // plated through-holes. Its working surface remains at y=0.
                Stock { x: -20; y: -.435; z: 5; sx: 40; sy: .58; sz: 21; radius: 1.4; tint: "#AA9863"; metal: .02; matte: .6 }
                Stock { x: -20; y: -.075; z: 5; sx: 40; sy: .15; sz: 21; radius: 1.4; tint: "#126556"; metal: .04; matte: .48; polish: .19 }
                Repeater3D {
                    model: [-1,1]
                    delegate: Node {
                        required property int modelData
                        id: silk
                        x: -20
                        Part { y: .019; z: 5+silk.modelData*4.6; sx: 14.4; sy: .038; sz: .16; tint: "#D9E6CD"; metal: .03 }
                        Part { y: .02; x: silk.modelData*7.2; z: 5; sx: .16; sy: .04; sz: 9.3; tint: "#D9E6CD"; metal: .03 }
                        Part { y: .023; x: silk.modelData*8; z: 5; sx: 1.6; sy: .044; sz: .19; tint: "#D9E6CD"; metal: .03 }
                        Part { y: .023; x: silk.modelData*17.96; z: -3.6; source: "#Cylinder"; sx: 2.27; sy: .05; sz: 2.27; tint: "#C8A050" }
                        Part { y: .08; x: silk.modelData*17.96; z: -3.6; source: "#Cylinder"; sx: 1.4; sy: .07; sz: 1.4; tint: "#163A34"; metal: .09 }
                    }
                }
                Repeater3D {
                    model: [{x:-20,z:cut.pocketZ},{x:21,z:5}]
                    delegate: Node {
                        required property var modelData
                        x: modelData.x; z: modelData.z
                        Stock { y: -.22; sx: 35; sy: 1; sz: 10; radius: 1.4; tint: "#122632"; metal: .04; matte: .71 }
                        Stock { z: -5.3; y: .45; sx: 36; sy: 2.3; sz: 1; radius: .44; tint: "#8595A1"; metal: .31 }
                        Stock { z:  5.3; y: .45; sx: 36; sy: 2.3; sz: 1; radius: .44; tint: "#8595A1"; metal: .31 }
                        Stock { x: -13; y: .64; sx: 5; sy: .72; sz: 7; radius: 1; tint: "#364D59"; metal: .05; matte: .66 }
                        Stock { x:  13; y: .64; sx: 5; sy: .72; sz: 7; radius: 1; tint: "#364D59"; metal: .05; matte: .66 }
                    }
                }
                // Two low-profile fasteners retain the liner in the free
                // corners. Their tips stay within the footprint of the base.
                Repeater3D {
                    model: [{x:39,z:-17},{x:39,z:17},{x:-39,z:17}]
                    delegate: Node {
                        required property var modelData
                        x: modelData.x; z: modelData.z
                        Part { source: "#Cylinder"; y: -.63; sx: 3.12; sy: .2; sz: 3.12; tint: "#263947"; metal: .32 }
                        Part { source: "#Cylinder"; y: -.42; sx: 2.49; sy: .29; sz: 2.49; tint: "#AFB7BC"; metal: .72 }
                        Part { y: -.25; sx: 1.58; sy: .06; sz: .3; eulerRotation.y: 26; tint: "#252E39"; metal: .36 }
                        Part { y: -.25; sx: .3; sy: .06; sz: 1.58; eulerRotation.y: 26; tint: "#252E39"; metal: .36 }
                    }
                }
                Repeater3D {
                    model: [-33, -7]
                    delegate: Node {
                        required property real modelData
                        x: modelData; z: 5
                        Stock { y: .11; sx: 8; sy: .22; sz: 10; tint: "#DAB267"; radius: .92; metal: .68 }
                        Stock { y: .36; sx: 6.4; sy: .28; sz: 8; tint: "#9AA5AD"; radius: .55; metal: .78 }
                        Part { y: 2.55; z: -3.45; sx: 4; sy: 3.9; sz: .5; tint: "#A2BAC7" }
                        Part { y: 2.55; z:  3.45; sx: 4; sy: 3.9; sz: .5; tint: "#A2BAC7" }
                        Part { y: 4.98; z: -3.68; sx: 4; sy: 1.2; sz: .5; eulerRotation.x: -23 }
                        Part { y: 4.98; z:  3.68; sx: 4; sy: 1.2; sz: .5; eulerRotation.x: 23 }
                        Part { y: .05; z: 7.4; sx: 1.15; sy: .1; sz: 4.8; tint: "#63BDA2"; metal: .12 }
                        Part { y: .12; z: 9; source: "#Cylinder"; sx: 1.8; sy: .2; sz: 1.8; tint: "#E1BC78" }
                        Part { y: .24; z: 9; source: "#Cylinder"; sx: .8; sy: .1; sz: .8; tint: "#16282B" }
                    }
                }
                Stock { radius: .46; metal: .7; objectName: "fuseContactA"; x: -33; y: .75; z: 5; sx: 5; sy: .5; sz: 7.4; pickable: cut.step === 2 }
                Stock { radius: .46; metal: .7; objectName: "fuseContactB"; x: -7; y: .75; z: 5; sx: 5; sy: .5; sz: 7.4; pickable: cut.step === 2 }

                Cartridge {
                    id: spent
                    objectName: "fuseSpent"; broken: true; targetNow: cut.step === 0
                    x: -20; z: 5 + (cut.pocketZ - 5) * cut.phase(.13, .39)
                    y: 4.2 + 7 * (cut.phase(0, .13) - cut.phase(.39, .5))
                }
                Cartridge {
                    id: spare
                    objectName: "fuseCartridge"; broken: false; targetNow: cut.step === 1 || cut.step === 2
                    x: 21 - 41 * cut.phase(1.26, 2); z: 5
                    y: 4.2 + 9 * (cut.phase(1, 1.26) - cut.phase(2, 2.58))
                }
                Node {
                    id: jaws
                    objectName: "fuseTweezers"
                    readonly property real reach: cut.phase(.55, .93)
                    readonly property real release: cut.phase(2.58, 3)
                    // Clear the glass before moving sideways after seating.
                    readonly property real retreat: cut.phase(2.82, 3)
                    x: cut.progress < .5 ? spent.x : -20 + reach * (spare.x + 20) + 24 * retreat
                    z: cut.progress < .5 ? spent.z : cut.pocketZ + (5 - cut.pocketZ) * reach - 7 * retreat
                    y: cut.progress < .5 ? spent.y : spare.y + 8 * (cut.phase(.5,.58) - cut.phase(.92,1)) + 7 * release
                    readonly property real spread: 3.25 + 1.15 * (cut.phase(.5,.57) - cut.phase(.93,1) + release)
                    Stock { radius: .15; metal: .76; matte: .24; objectName: "fuseJawA"; z: -jaws.spread; sx: 1.6; sy: 1; sz: .5; tint: "#E3EBEB" }
                    Stock { radius: .15; metal: .76; matte: .24; objectName: "fuseJawB"; z:  jaws.spread; sx: 1.6; sy: 1; sz: .5; tint: "#E3EBEB" }
                    // Two tapered spring leaves meet at a single handle end.
                    Repeater3D {
                        model: [-1, 1]
                        delegate: Node {
                            id: leaf
                            required property real modelData
                            // Build the tapered form once; the grip opens by
                            // rotating the whole leaf about its common root.
                            x: 17; y: 23; z: modelData * .36
                            eulerRotation.x: -modelData * Math.atan((jaws.spread - .36) / 23) * 180 / Math.PI
                            ProceduralMesh {
                                id: profile
                                readonly property var shape: {
                                    const v = [], n = [], ix = []
                                    function quad(a,b,c,d) {
                                        const i=v.length, normal=b.minus(a).crossProduct(d.minus(a)).normalized()
                                        v.push(a,b,c,d); n.push(normal,normal,normal,normal)
                                        ix.push(i,i+1,i+2,i,i+2,i+3)
                                    }
                                    // Satin stamping with rolled edges and a sprung tip.
                                    // Keep the working flats in their own measured meshes.
                                    function cap(loop) {
                                        for (let j=1;j<loop.length-1;++j) {
                                            const k=v.length, a=loop[0], b=loop[j], c=loop[j+1]
                                            const norm=b.minus(a).crossProduct(c.minus(a)).normalized()
                                            v.push(a,b,c); n.push(norm,norm,norm); ix.push(k,k+1,k+2)
                                        }
                                    }
                                    let row = []
                                    for (const p of [[-17,-23.1,.75,.24],[-16.1,-20.2,.9,.26],
                                                     [-14.2,-16.95,1.2,.285],[-12,-13.6,1.64,.315],
                                                     [-9.9,-11,1.9,.35],[-1.2,-1.1,1.9,.36],
                                                     [-.48,-.43,1.73,.36],[0,0,1.2,.36]]) {
                                        const w=p[2], d=p[3], r=d*.45
                                        const next=[]
                                        for (const q of [[-w+r,-d],[w-r,-d],[w,-d+r],[w,d-r],
                                                         [w-r,d],[-w+r,d],[-w,d-r],[-w,-d+r]])
                                            next.push(Qt.vector3d(p[0]+q[0],p[1],q[1]))
                                        if (!row.length) cap(next)
                                        else for (let j=0;j<8;++j) quad(row[j],next[j],next[(j+1)%8],row[(j+1)%8])
                                        row = next
                                    }
                                    cap(row.reverse())
                                    return {v:v,n:n,ix:ix}
                                }
                                primitiveMode: ProceduralMesh.Triangles
                                positions: shape.v; normals: shape.n; indexes: shape.ix
                            }
                            Model {
                                geometry: profile
                                pickable: false
                                castsShadows: !cut.lightRendering
                                receivesShadows: !cut.lightRendering
                                materials: PrincipledMaterial {
                                    baseColor: "#455662"; metalness: .36; roughness: .39
                                    clearcoatAmount: cut.lightRendering ? 0 : .18
                                }
                            }
                            // Raised grip: two flanks per rib in one draw per leaf.
                            Model {
                                objectName: leaf.modelData < 0 ? "fuseGripA" : "fuseGripB"
                                pickable: false
                                castsShadows: !cut.lightRendering
                                materials: PrincipledMaterial {
                                    baseColor: "#69818C"; metalness: .36; roughness: .44
                                }
                                geometry: ProceduralMesh {
                                    readonly property var mesh: {
                                        const v=[], n=[], ix=[], s=leaf.modelData
                                        function flank(a,b,c,d) {
                                            const j=v.length
                                            const normal=b.minus(a).crossProduct(d.minus(a)).normalized()
                                            v.push(a,b,c,d); n.push(normal,normal,normal,normal)
                                            ix.push(j,j+1,j+2,j,j+2,j+3)
                                        }
                                        for (let j=0;j<10;++j) {
                                            const y=-10.06+j*.556, x=-9.9+(y+11)*8.7/9.9
                                            const at=(u,t,h)=>Qt.vector3d(x+.72*u+.66*t,y-.63*u+.75*t,s*h)
                                            const a=at(-1.06*s,-.15,.346), b=at(1.06*s,-.15,.346)
                                            const c=at(1.06*s,0,.46), d=at(-1.06*s,0,.46)
                                            flank(a,b,c,d)
                                            flank(d,c,at(1.06*s,.15,.346),at(-1.06*s,.15,.346))
                                        }
                                        return {v,n,ix}
                                    }
                                    primitiveMode: ProceduralMesh.Triangles
                                    positions: mesh.v; normals: mesh.n; indexes: mesh.ix
                                }
                            }
                            Part {
                                x: -16.63; y: -21.62; sx: 1.63; sy: 3.05; sz: .56; eulerRotation.z: -16
                                tint: "#D5E0EA"; metal: .73; matte: .26
                            }
                            Part {
                                x: -3.3; y: -3.5; sx: 2.85; sy: 1.15; sz: .77; eulerRotation.z: -41
                                tint: "#35B3A1"; metal: .12
                            }
                        }
                    }
                }
            }
            MouseArea {
                anchors.fill: parent
                enabled: cut.ready && cut.step < 3
                cursorShape: Qt.PointingHandCursor
                onClicked: mouse => {
                    const result = scene.pick(mouse.x, mouse.y)
                    if (result.objectHit) cut.advance(cut.step)
                }
            }
            Label {
                visible: !cut.detailView && cut.progress >= 1
                x: viewport.width / 2 - 29 * cutCam.horizontalMagnification - width / 2
                y: viewport.height / 2 - 15.7 * cutCam.verticalMagnification - height / 2
                text: "Retirado"; color: "#FFD59D"; font.pixelSize: 13; font.weight: Font.DemiBold
            }
            Rectangle {
                visible: cut.detailView
                anchors.left: parent.left; anchors.top: parent.top; anchors.margins: 8
                width: focusLabel.implicitWidth + 18; height: 24; radius: 5; color: "#ED102536"
                Label {
                    id: focusLabel
                    anchors.centerIn: parent; text: "Detalle   /   " + cut.focusTitle
                    color: "#D4F8F3"; font.pixelSize: 12; font.weight: Font.DemiBold
                }
            }
            Row {
                visible: !cut.detailView
                anchors.bottom: parent.bottom; anchors.bottomMargin: 7
                anchors.horizontalCenter: parent.horizontalCenter
                width: 82 * cutCam.horizontalMagnification
                Repeater {
                    model: [cut.step === 0 ? "Fusible abierto" : cut.step < 3 ? "Soporte vacío" : "Repuesto en posición",
                            cut.step < 2 ? "Repuesto" : "Bandeja"]
                    delegate: Label {
                        required property string modelData
                        required property int index
                        width: parent.width / 2
                        horizontalAlignment: Text.AlignHCenter
                        text: modelData; font.pixelSize: 13; font.weight: Font.DemiBold
                        color: index === 0 && cut.step === 0 ? "#FFD59D" : "#DCFAF6"
                    }
                }
            }
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 12
            Label { text: (cut.step+1) + " / 4"; color: "#80DDCC"; font.weight: Font.Bold; font.pixelSize: 15 }
            Label {
                Layout.fillWidth: true; wrapMode: Text.Wrap
                text: cut.instructions[cut.step]; color: "#F2F6FB"; font.pixelSize: 15; font.weight: Font.DemiBold
            }
        }
        RowLayout {
            Layout.fillWidth: true
            Label {
                Layout.fillWidth: true; wrapMode: Text.Wrap
                text: "Vista simulada. Cancelar conserva el circuito."
                color: "#BBD0E1"; font.pixelSize: 13
            }
            CutButton { objectName: "fuseCancel"; text: "Cancelar"; onClicked: cut.cancelled() }
            CutButton {
                objectName: ["fuseExtract", "fusePick", "fuseSeat", "fuseConfirm"][cut.step]
                text: ["Retirar con pinza", "Tomar repuesto", "Encajar fusible", "Confirmar cambio"][cut.step]
                enabled: cut.ready; primary: true
                onClicked: cut.advance(cut.step)
            }
        }
    }
}
