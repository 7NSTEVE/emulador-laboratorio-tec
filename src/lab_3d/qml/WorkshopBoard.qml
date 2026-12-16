pragma ComponentBehavior: Bound
import QtQuick
import QtQuick3D
import QtQuick3D.Helpers

// Passive geometry for the service coupon. Coordinates are millimetres in the
// same frame as the pickable workpieces. No timer, electrical state or picker.
Node {
    id: pcb
    required property bool lightRendering
    required property WorkshopCoupon coupon
    required property color solderColor
    readonly property var layers: buildLayers(lightRendering ? 24 : 48)

    component Layer: Model {
        id: layer
        required property var buffers
        required property color finish
        property real metal: 0
        property real matte: .43
        property real coating: 0
        property Texture pattern: null
        property bool thermal: false
        pickable: false
        castsShadows: false
        geometry: ProceduralMesh {
            primitiveMode: ProceduralMesh.Triangles
            positions: layer.buffers.v
            normals: layer.buffers.n
            uv0s: layer.buffers.uv
            indexes: layer.buffers.ix
        }
        materials: PrincipledMaterial {
            lighting: layer.thermal ? PrincipledMaterial.NoLighting : PrincipledMaterial.FragmentLighting
            baseColor: layer.finish
            metalness: pcb.lightRendering ? Math.min(.46,layer.metal) : layer.metal
            roughness: layer.matte
            baseColorMap: layer.pattern
            clearcoatAmount: layer.coating; clearcoatRoughnessAmount: .3
        }
    }

    // Collect disjoint parts by finish. A single submission covers all 16
    // formed leads, and another all four plated bores, lands and ISP stakes.
    function buildLayers(steps) {
        function batch() { return {v:[], n:[], uv:[], ix:[]} }
        const mask = batch(), edge = batch(), gold = batch(), tin = batch(), joint = batch()
        function point(x,y,z) { return Qt.vector3d(x,y,z) }
        function face(g,a,b,c,d) {
            const first = g.v.length
            const normal = b.minus(a).crossProduct(d.minus(a)).normalized()
            g.v.push(a,b,c,d)
            g.n.push(normal,normal,normal,normal)
            g.ix.push(first,first+1,first+2,first,first+2,first+3)
            if (g === mask) {
                for (const p of [a,b,c,d])
                    g.uv.push(Qt.vector2d((p.x+44)/88, (21-p.z)/42))
            }
        }
        function plane(g,x,z,x1,z1,y) {
            face(g,point(x,y,z),point(x,y,z1),point(x1,y,z1),point(x1,y,z))
        }
        function wall(a,b) {
            face(edge,point(a.x,-1,a.z),a,b,point(b.x,-1,b.z))
        }
        plane(mask,-38,-21,38,21,.75)
        plane(mask,-44,-15,-38,15,.75)
        plane(mask,38,-15,44,15,.75)
        wall(point(-38,.75,-21),point(38,.75,-21))
        wall(point(38,.75,21),point(-38,.75,21))
        wall(point(44,.75,-15),point(44,.75,15))
        wall(point(-44,.75,15),point(-44,.75,-15))

        // A routed R3 corner and a real 2.4 mm through-hole in each corner.
        // The mat is visible through the barrel, not a painted black disk.
        for (const x of [-41,41]) for (const z of [-18,18]) {
            function ring(i) {
                const a = 2*Math.PI*i/steps, c = Math.cos(a), s = Math.sin(a)
                const r = x*c > 0 && z*s > 0 ? 3 : 3/Math.max(Math.abs(c),Math.abs(s))
                function at(radius,y) { return point(x+c*radius,y,z+s*radius) }
                return [at(1.2,-1),at(1.2,.75),at(1.3,.82),at(1.89,.82),at(1.94,.75),at(r,.75)]
            }
            let a = ring(0)
            for (let i=1; i<=steps; ++i) {
                const b = ring(i)
                for (let j=0; j<5; ++j)
                    face(j === 4 ? mask : gold,a[j],b[j],b[j+1],a[j+1])
                if (Math.abs((a[5].x+b[5].x)/2)>38.001 && Math.abs((a[5].z+b[5].z)/2)>15.001)
                    wall(a[5],b[5])
                a = b
            }
        }
        // Header posts are square at the ends and tapered at the tips.
        for (let i=0; i<6; ++i) {
            const x = -27.27 + (i%2)*2.54, z = -11.54 + Math.floor(i/2)*2.54
            function strip(y,r) {
                return [point(x-r,y,z-r),point(x+r,y,z-r),point(x+r,y,z+r),point(x-r,y,z+r)]
            }
            const base=strip(2.5,.32), mid=strip(4.08,.32), tip=strip(4.4,.17)
            for (let j=0; j<4; ++j) {
                const k = (j+1)%4
                face(gold,base[j],mid[j],mid[k],base[k])
                face(gold,mid[j],tip[j],tip[k],mid[k])
            }
            face(gold,tip[3],tip[2],tip[1],tip[0])
        }
        // Each gull wing starts inside the package, bends down at its own side,
        // then seats on a separate land. No conducting bar crosses the body.
        const bend = [[3.35,2.29],[3.91,2.29],[4.16,2.12],[4.41,1.20],[4.58,1.08],[5.22,1.08]]
        for (const sign of [-1,1]) for (let i=0; i<8; ++i) {
            const z = -14.25 + i*1.5
            const x = -15 + sign*4.92
            plane(gold,x-.64,z-.45,x+.64,z+.45,.805)
            for (let j=1; j<bend.length; ++j) {
                function p(k,h,w) { return point(-15+sign*bend[k][0],bend[k][1]+h,z+sign*w) }
                const a=p(j-1,0,-.31), b=p(j-1,0,.31), c=p(j,0,.31), d=p(j,0,-.31)
                const e=p(j-1,-.28,-.31), f=p(j-1,-.28,.31), g=p(j,-.28,.31), h=p(j,-.28,-.31)
                face(tin,a,b,c,d); face(tin,e,a,d,h); face(tin,b,f,g,c); face(tin,f,e,h,g)
                if (j===bend.length-1) face(tin,d,c,g,h)
            }
        }
        // Individual copper lands at 3 mm pitch sit under the 4 × 4 array.
        for (let i=0; i<16; ++i) {
            const x = 5 + (i%4 - 1.5)*3, z = -9 + (Math.floor(i/4)-1.5)*3
            plane(gold,x-.78,z-.78,x+.78,z+.78,.785)
        }
        // J1: a low, oblong wetting fillet around a 1.7 mm brass tongue.
        // Datum is the pad face (0.95 mm), not the centre of a submerged ball.
        const profile = [[.943,2.67,2.13],[1.01,2.51,1.95],[1.12,2.32,1.61],
                         [1.27,2.18,1.23],[1.39,2.12,1.04],[1.48,1.95,.91],
                         [1.54,1.65,.73],[1.57,1.02,.48],[1.59,.45,.22],[1.595,.001,.001]]
        function bead(i,j) {
            const a = Math.PI*2*i/steps, row = profile[j]
            const wetting = 1 + .026*Math.sin(3*a) + .012*Math.cos(5*a)
            return point(-8.30 + row[1]*Math.cos(a)*wetting,row[0],13 + row[2]*Math.sin(a)*wetting)
        }
        for (let i=0; i<steps; ++i) for (let j=1; j<profile.length; ++j)
            face(joint,bead(i,j-1),bead(i,j),bead(i+1,j),bead(i+1,j-1))
        // Smooth highlights over the meniscus while keeping the rim sharp.
        for (let i=0; i<joint.v.length; ++i) {
            const p = joint.v[i]
            const side = Math.max(0,(1.59-p.y)/.65)
            joint.n[i] = point((p.x+8.30)*side*.41,.25+Math.abs(p.y-1.17)*3.8,
                               (p.z-13)*side*1.50).normalized()
        }
        return {mask:mask, edge:edge, gold:gold, tin:tin, joint:joint}
    }

    Layer { buffers: pcb.layers.edge; finish: "#BAA171"; matte: .64 }
    Layer { objectName: "wkCopper"; buffers: pcb.layers.gold; finish: "#F4C36D"; metal: .56; matte: .30 }
    Layer { buffers: pcb.layers.tin; finish: "#D3DBDF"; metal: .65; matte: .29 }
    Layer {
        objectName: "wkFillet"
        visible: pcb.coupon.soldered
        buffers: pcb.layers.joint
        thermal: pcb.coupon.infrared
        finish: pcb.solderColor; metal: pcb.coupon.infrared ? 0 : .64
        matte: .24; coating: pcb.coupon.infrared ? 0 : .12
    }
    Layer {
        objectName: "wkMask"
        buffers: pcb.layers.mask
        // Unmeasured regions are neutral, not counterfeit 23 °C samples.
        finish: pcb.coupon.infrared ? "#314654" : "#FFFFFF"
        pattern: pcb.coupon.infrared ? null : silk
        matte: .48; coating: pcb.lightRendering ? 0 : .17
    }

    // Keep markings factual: no unverified manufacturer, batch or part code.
    component Legend: Model {
        id: legend
        required property string label
        visible: !pcb.coupon.infrared
        source: "#Rectangle"
        eulerRotation.x: -90
        scale: Qt.vector3d(.052,.026,1)
        castsShadows: false; pickable: false
        materials: PrincipledMaterial {
            baseColor: "#C1C5BC"; roughness: .68
            alphaMode: PrincipledMaterial.Blend
            baseColorMap: Texture {
                generateMipmaps: true; mipFilter: Texture.Linear
                sourceItem: Text {
                    width: 192; height: 96
                    font.family: "Arial"; font.pixelSize: 80; font.bold: true
                    horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter
                    text: legend.label; color: "#FFFFFF"
                }
            }
        }
    }
    Legend { x: -15; z: -8; y: 3.565; label: "AVR" }
    Legend { x: 5; z: -8; y: pcb.coupon.reflowed ? 4.13 : 4.98; label: "4×4" }

    // One static mask texture instead of dozens of live labels and traces.
    // Both profiles sample the same artwork, including J1 at 3x inspection.
    Texture {
        id: silk
        generateMipmaps: true; mipFilter: Texture.Linear
        tilingModeHorizontal: Texture.ClampToEdge
        tilingModeVertical: Texture.ClampToEdge
        sourceItem: Canvas {
            id: artwork
            readonly property int dots: pcb.lightRendering ? 16 : 30
            width: 88*dots; height: 42*dots
            onPaint: {
                const c = getContext("2d")
                c.reset()
                c.translate(width/2,height/2)
                c.scale(dots,dots)
                const silkInk = "#E7E9D8"
                function line(coords, color, stroke) {
                    c.strokeStyle=color; c.lineWidth=stroke
                    c.beginPath(); c.moveTo(coords[0],coords[1])
                    for (let i=2; i<coords.length; i+=2) c.lineTo(coords[i],coords[i+1])
                    c.stroke()
                }
                function ring(x,z,r,color,stroke) {
                    c.strokeStyle=color; c.lineWidth=stroke
                    c.beginPath(); c.arc(x,z,r,0,2*Math.PI); c.stroke()
                }
                function ink(x,z,caption,h) {
                    c.save(); c.scale(1/dots,1/dots)
                    c.textAlign="center"; c.textBaseline="middle"; c.fillStyle=silkInk
                    c.font="bold " + Math.round(dots*h) + "px Arial"
                    c.fillText(caption,x*dots,z*dots); c.restore()
                }
                function corners(x,z,w,h) {
                    for (const d of [-1,1]) for (const b of [-1,1])
                        line([x+d*(w-1.2),z+b*h,x+d*w,z+b*h,x+d*w,z+b*(h-1.2)],silkInk,.18)
                }
                const lacquer = c.createLinearGradient(-42,-21,43,21)
                lacquer.addColorStop(0,"#12594A"); lacquer.addColorStop(.45,"#17695A")
                lacquer.addColorStop(1,"#0B5043")
                c.fillStyle=lacquer; c.fillRect(-44,-21,88,42)
                c.lineJoin="round"; c.lineCap="round"
                // Mask-over-copper: six ISP runs, matched to physical pin pitch.
                const routes = [
                    [-27.27,-11.54,-27.27,-14.2,-25.1,-16.37,-22.9,-16.37,-20.78,-14.25,-20,-14.25],
                    [-24.73,-11.54,-23.6,-11.54,-22.39,-12.75,-20,-12.75],
                    [-24.73,-9,-22.4,-9,-21.65,-9.75,-20,-9.75],
                    [-24.73,-6.46,-23.1,-6.46,-21.31,-8.25,-20,-8.25],
                    [-27.27,-6.46,-27.27,-4.8,-25.4,-2.93,-24,-2.93,-20.18,-6.75,-20,-6.75],
                    [-27.27,-9,-29.7,-9,-30.5,-8.2,-30.5,-4.2,-28.0,-1.7,-23.75,-1.7,-20.2,-5.25,-20,-5.25]
                ]
                for (const run of routes) {
                    line(run,"#0D443B",.68)
                    line(run,"#27816B",.39)
                }
                // Pin-one references and land clearances stay outside the devices.
                corners(-26,-9,3.5,5.03); corners(-15,-9,5.94,7.05)
                corners(5,-9,7.15,7.1); corners(25,-9,6.1,3.22)
                for (const x of [-29.1,-20.5,-1.65]) {
                    const z = x < -25 ? -14.93 : -16.77
                    line([x-.41,z-.38,x+.41,z-.38,x,z+.32,x-.41,z-.38],silkInk,.26)
                }
                ink(-37.8,-5.41,"ESD",2.55); ink(-26,-17.35,"ISP",2.6)
                ink(-15,-18.55,"U1",2.35); ink(5,-18.55,"BGA",2.35)
                ink(25,-14.48,"R1",2.6)
                ink(-20,2.28,"WR",1.95)
                corners(-10.8,4,6.58,2.14)
                corners(35,4,4.96,2.23)
                line([-40.8,7.76,40.8,7.76],"#B5D4C8",.14)
                for (const x of [-37,-8,35]) {
                    ring(x,13,3.25,"#052E25",.46)
                    ring(x,13,3.60,silkInk,.19)
                }
                line([-5,13,32,13],"#073E33",2.39)
                ink(-37,18.49,"A",2.85); ink(-8,18.49,"J1",2.85); ink(35,18.49,"B",2.85)
                ink(-24,18.49,"AWG 22",2.08)
                ink(13.5,18.49,"Cu   43 × 2 mm",2.08)
                // Access to the wire and detached SMD remains unobstructed.
                line([-29.9,17.23,-29.9,16.55,-18.1,16.55,-18.1,17.23],silkInk,.15)
                line([1.37,18.5,-2.5,18.5,-2.5,17.79],silkInk,.15)
                line([25.63,18.5,29.5,18.5,29.5,17.79],silkInk,.15)
                for (const x of [-41,41]) for (const z of [-18,18]) ring(x,z,2.13,"#0E3B36",.23)
            }
        }
    }
}
