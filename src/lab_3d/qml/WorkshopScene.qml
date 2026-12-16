pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick3D
import QtQuick3D.Helpers

// The rendered circuit and pickable physical sites share WorkshopCoupon state.
// Only the selected tool head is created; no timeline runs while idle.
Item {
    id: tray
    objectName: "workshopScene"
    required property WorkshopCoupon coupon
    required property bool lightRendering
    readonly property string site: coupon.target
    readonly property var contact: ({
        ground: groundStud, wire: guide, joint: jointPad, smd: smdFoot,
        bga: chip, isp: header, screw: screwHead, wash: bath, a: testA, b: testB
    })[site]
    readonly property string caption: ({
        ground: "ESD", wire: "AWG 22", joint: "J1", smd: "R1",
        bga: "BGA", isp: "ISP", screw: "PH", wash: "BAÑO", a: "A", b: "B"
    })[site]
    readonly property vector3d aim: contact.scenePosition
    // Inspection is a camera transform, not a workshop operation. It must
    // never actuate the selected head, even if a drag starts over a contact.
    property real inspection: 1
    property real yaw: 0
    property real elevation: 55
    readonly property bool optical: coupon.zoom || coupon.infrared
    readonly property bool inspecting: inspection > 1 || yaw !== 0 || elevation !== 55
    readonly property real zoomFactor: coupon.zoom ? 3 : inspection
    // Show the actual closure on demand after an accepted wire action.
    // This never replays cutting or crimping on the live board.
    property bool wireActionDone: false
    property bool closedWireView: false
    function resetView() {
        closedWireView = false
        inspection = 1
        yaw = 0
        elevation = 55
    }
    // Fit the working end and the handle, not just the pad under
    // the reticle. Hands-on wheel zoom stays independent of this preset.
    readonly property bool tallHead: site === "wire" || site === "smd" ||
        site === "a" || site === "b" || tool === "tool_desolder_pump" ||
        tool === "tool_microscope"
    readonly property bool underBga: site === "bga" && coupon.reflowed
    function viewDetail() {
        if (inspecting) { resetView(); return }
        if (optical) return
        if (site === "wire" && wireActionDone) {
            closedWireView = true
            inspection = 3.35
            elevation = 18
            yaw = 68
            return
        }
        if (tool === "tool_thermal_cam") {
            inspection = 2.25
            elevation = 43
            yaw = 18
            return
        }
        if (underBga) {
            // Shallow view past the package edge, not a fictitious X-ray.
            inspection = 3.25
            elevation = 8
            yaw = 14
            return
        }
        inspection = site === "wash" ? 1 : site === "ground" ? 2.23 :
                     site === "screw" ? 1.84 : tallHead ? 1.78 : 2.05
        elevation = site === "wash" ? 35 : site === "screw" ? 29 : 39
        yaw = site === "screw" || site === "smd" ? -23 : 23
    }
    function pixelFor(world) {
        // Same transform as the two-axis rig. mapFrom3DScene can still refer
        // to the last frame when opening the HEX editor or changing focus.
        const a = orbit.eulerRotation.y * Math.PI / 180
        const p = -pivot.eulerRotation.x * Math.PI / 180
        const dx = world.x - orbit.x, dy = world.y - orbit.y, dz = world.z - orbit.z
        const u = dx*Math.cos(a) - dz*Math.sin(a)
        const v = (dx*Math.sin(a) + dz*Math.cos(a))*Math.sin(p) - dy*Math.cos(p)
        return Qt.point(scene.width/2 + u*optics.horizontalMagnification,
                        scene.height/2 + v*optics.verticalMagnification)
    }
    function projected() {
        // Read the camera properties to invalidate overlay geometry on resize
        // as well as on focus changes, including when changing the render scale.
        if (optics.horizontalMagnification <= 0 || scene.width <= 0 || scene.height <= 0) return Qt.point(-1,-1)
        const point = scene.mapFrom3DScene(aim)
        return Qt.point(point.x, point.y)
    }
    property real screwDepth: 0
    readonly property bool driving: site === "screw" && press.running
    function hitSite(model) {
        if (!driving && !closedWireView && model && model.siteKey) coupon.applyAt(model.siteKey)
    }
    function pickTarget() {
        const point = projected()
        return scene.mapToItem(null, point.x, point.y)
    }
    function irColor(c) {
        // Fixed palette across the complete 23–500 °C fixture range. The
        // thermal camera is a comparison of samples, not a field solver.
        const w = Math.max(0, Math.min(1, (c - 23) / 320))
        const hot = Math.max(0, Math.min(1, (c - 343) / 157))
        return Qt.rgba(Math.min(1, w * 2 + .1), .28 + .57*w*w + .15*hot,
                       .88*(1-w) + .94*hot, 1)
    }
    // A brushed finish uses the scene's existing studio map in Alta. If the
    // asset is absent, a lower metal term preserves a readable diffuse lobe.
    // qmllint disable unqualified
    // studioIblUrl is set by the native QML context in main.cpp.
    readonly property string studioPath: typeof studioIblUrl === "string" ? studioIblUrl : ""
    // qmllint enable unqualified
    readonly property bool hasStudio: !lightRendering && studioPath.length > 0
    readonly property string tool: coupon.key
    component Finish: PrincipledMaterial {
        required property color paint
        required property real metal
        required property real rough
        property real coat: 0
        property real gloss: .22
        property color emission: "#000000"
        property bool thermal: false
        lighting: thermal ? PrincipledMaterial.NoLighting : PrincipledMaterial.FragmentLighting
        baseColor: paint
        metalness: tray.hasStudio ? metal : Math.min(metal, .46)
        roughness: rough
        clearcoatAmount: tray.lightRendering ? 0 : coat
        clearcoatRoughnessAmount: gloss
        emissiveFactor: Qt.vector3d(emission.r, emission.g, emission.b)
        alphaMode: paint.a < 1 ? PrincipledMaterial.Blend : PrincipledMaterial.Default
    }
    component Body: Model {
        id: body
        property string siteKey: ""
        property color paint: "#C3D3DC"
        property real metal: .36
        property real rough: .34
        property real coat: 0
        property real gloss: .22
        property color emission: "#000000"
        property bool sampleIR: false
        property Texture lettering: null
        pickable: !!siteKey
        castsShadows: !tray.lightRendering && paint.a >= 1
        receivesShadows: !tray.lightRendering
        materials: Finish {
            paint: body.paint; metal: body.metal; rough: body.rough
            coat: body.coat; gloss: body.gloss; emission: body.emission
            thermal: body.sampleIR
            baseColorMap: body.lettering
        }
    }
    component Block: Body {
        required property real dx
        required property real dy
        required property real dz
        source: "#Cube"
        scale: Qt.vector3d(dx * .01, dy * .01, dz * .01)
    }
    component Post: Block {
        required property real diameter
        source: "#Cylinder"
        dx: diameter; dz: diameter
    }
    component Dome: Block { source: "#Sphere" }

    // One indexed mesh per material. Each [height, radius, optional shift,
    // optional depth radius, optional bend in radians] is a cross-section.
    // An angled ring stays normal to a bent lead. Duplicate lip heights form
    // flats; an inward return profile makes a real open bore in a nozzle.
    // Only transforms, never the indexed buffers, change during a stroke.
    component Turned: Body {
        id: turn
        required property var stations
        property int facets: tray.lightRendering ? 16 : 32
        metal: .72; rough: .29
        geometry: ProceduralMesh {
            id: machined
            readonly property var result: {
                const v = [], n = [], ix = [], rows = turn.stations
                const count = turn.facets
                for (const ring of rows) {
                    const bend = ring[4] || 0
                    const c = bend ? Math.cos(bend) : 1, s = bend ? Math.sin(bend) : 0
                    for (let k = 0; k < count; ++k) {
                        const a = 2*Math.PI*k/count
                        const radial = ring[1]*Math.cos(a)
                        v.push(Qt.vector3d((ring[2] || 0) + radial*c, ring[0] - radial*s,
                                          (ring[3] || ring[1])*Math.sin(a)))
                    }
                }
                for (let r = 0; r+1 < rows.length; ++r) {
                    const base = r*count
                    for (let k = 0; k < count; ++k) {
                        const a = base+k, b = base+(k+1)%count
                        ix.push(a, a+count, b, b, a+count, b+count)
                    }
                }
                for (let r = 0; r < rows.length; ++r) {
                    for (let k = 0; k < count; ++k) {
                        const p = Math.max(0, r-1)*count+k, q = Math.min(rows.length-1, r+1)*count+k
                        const va = v[r*count+(k+count-1)%count], vb = v[r*count+(k+1)%count]
                        n.push(v[q].minus(v[p]).crossProduct(vb.minus(va)).normalized())
                    }
                }
                return {v, n, ix}
            }
            primitiveMode: ProceduralMesh.Triangles
            positions: result.v; normals: result.n; indexes: result.ix
        }
    }
    // Rounded injection-moulded shells with a separate rolled lip on both
    // faces. The corner count drops in Ligera, not the silhouette or contacts.
    component FilletBox: Body {
        id: shell
        required property real dx
        required property real dy
        required property real dz
        property real radius: .5
        metal: .15; rough: .45
        geometry: ProceduralMesh {
            readonly property var result: {
                const v=[], n=[], ix=[]
                const w=shell.dx*.5, h=shell.dy*.5, d=shell.dz*.5
                const r=Math.min(w*.99,d*.99,shell.radius)
                const bevel=Math.min(r*.46,h*.4,.32)
                const steps=tray.lightRendering ? 2 : 5, count=(steps+1)*4
                for (let j=0;j<4;++j) {
                    const face=j===0 || j===3
                    const y=[-h,-h+bevel,h-bevel,h][j]
                    const R=face ? r-bevel : r
                    for (let a=0;a<4;++a) {
                        const x0=(a===0 || a===3 ? 1 : -1)*(w-r)
                        const z0=(a<2 ? 1 : -1)*(d-r)
                        for (let k=0;k<=steps;++k) {
                            const t=(a+k/steps)*Math.PI*.5, c=Math.cos(t), s=Math.sin(t)
                            v.push(Qt.vector3d(x0+c*R,y,z0+s*R))
                            n.push(face ? Qt.vector3d(0,j===0 ? -1 : 1,0) : Qt.vector3d(c,0,s))
                        }
                    }
                }
                for (let i=0;i<count;++i) {
                    const next=(i+1)%count
                    for (let j=0;j<3;++j) {
                        const a=i+j*count,b=next+j*count
                        ix.push(a,a+count,b,b,a+count,b+count)
                    }
                    if (i>0 && i<count-1)
                        ix.push(0,i,next, 3*count,3*count+next,3*count+i)
                }
                return {v, n, ix}
            }
            primitiveMode: ProceduralMesh.Triangles
            positions: result.v; normals: result.n; indexes: result.ix
        }
    }
    // One machined profile for the through-hole and the matching screw.
    // The edge of the opening is geometry, never a dark patch over a solid.
    component FastenerSurface: Body {
        id: item
        property bool plate: false
        geometry: ProceduralMesh {
            readonly property var result: {
                const v=[], n=[], ix=[]
                const count=tray.lightRendering ? 24 : 48
                // Rays from (37,-12) to the four sides of the lid's end.
                // Include the exact four corners, even for the lighter LOD.
                const start=Math.atan2(-2.2,4)
                const edges=[start,Math.atan2(8.2,4),Math.atan2(8.2,-11.7),
                             Math.atan2(-2.2,-11.7)+2*Math.PI,start+2*Math.PI]
                function section(k) {
                    const u=4*k/count, face=Math.floor(u), d=u-face
                    const angle=item.plate ? edges[face]*(1-d)+edges[face+1]*d : 2*Math.PI*k/count
                    const c=Math.cos(angle), s=Math.sin(angle)
                    function at(r,y) { return Qt.vector3d(c*r,y,s*r) }
                    if (item.plate) {
                        const width=c>0 ? 4 : 11.7, depth=s>0 ? 8.2 : 2.2
                        const r=Math.min(width/Math.abs(c),depth/Math.abs(s))
                        return [at(r,-.6),at(r,.6),at(1.63,.6),at(1.43,.39),
                                at(1.43,-.47),at(1.56,-.6),at(r,-.6)]
                    }
                    // Four smoothly ground flutes. The working points of the
                    // matching bit land inside the conical pocket, not on top.
                    const lobe=1-.64*Math.pow(Math.abs(Math.sin(2*angle)),1.35)
                    return [at(0,-.65),at(2.47,-.65),at(2.80,-.53),at(2.80,.20),
                            at(2.57,.49),at(2.23,.65),at(1.03*lobe+.05,.65),
                            at(.84*lobe+.04,.59),at(.16*lobe+.04,.10),at(0,.10)]
                }
                const rings=[]
                for (let i=0;i<count;++i) rings.push(section(i))
                for (let j=0;j+1<rings[0].length;++j) {
                    const normals=[]
                    for (let i=0;i<count;++i) {
                        const a=rings[i], b=rings[(i+1)%count]
                        const chord=b[j].minus(a[j]).plus(b[j+1].minus(a[j+1]))
                        normals.push(a[j+1].minus(a[j]).crossProduct(chord).normalized())
                    }
                    for (let i=0;i<count;++i) {
                        const s=(i+1)%count, base=v.length, a=rings[i], b=rings[s]
                        const hard=item.plate && j===0
                        const x=hard ? normals[i] : normals[(i+count-1)%count].plus(normals[i]).normalized()
                        const y=hard ? normals[i] : normals[i].plus(normals[s]).normalized()
                        v.push(a[j],a[j+1],b[j+1],b[j]); n.push(x,x,y,y)
                        if (item.plate || j+2<rings[0].length) ix.push(base,base+1,base+2)
                        if (item.plate || j!==0) ix.push(base,base+2,base+3)
                    }
                }
                return {v,n,ix}
            }
            primitiveMode: ProceduralMesh.Triangles
            positions: result.v; normals: result.n; indexes: result.ix
        }
    }
    component Flux: Node {
        id: residue
        required property int mask
        visible: (tray.coupon.fluxMask & mask) !== 0
        Repeater3D {
            model: residue.visible ? (tray.lightRendering ? 5 : 9) : 0
            delegate: Dome {
                required property int index
                readonly property real angle: .49 + index * 2.28
                x: 2.7 * Math.cos(angle)
                z: (residue.mask === 1 ? 2.55 : 1.85) + Math.sin(angle)*.58
                y: residue.mask === 1 && x*x+z*z < 9 ? .95 : .78
                dx: 1.12 + .58 * Math.sin(index * 3.9)
                dz: .65 + .28 * Math.cos(index * 4.1)
                dy: .18 + .085 * Math.sin(index * 2.16)
                eulerRotation.y: index*41
                paint: index % 2 ? "#D9C9812B" : "#B9EFA037"
                metal: .03; rough: .17; coat: .6; gloss: .11
            }
        }
    }

    // Extend each boot into a flexible jacket, without a joint, separate
    // draw call or animation-time rebuild. The free end exits the default
    // framing; no second instrument or electrical connection is implied.
    function leadExit(boot, angleDeg) {
        const last = boot[boot.length-1], h = last[0], r = last[1]
        const side = angleDeg > 0 ? -1 : 1
        const arc = (103 - Math.abs(angleDeg))*Math.PI/180
        const radius = 6.4
        const steps = lightRendering ? 6 : 12
        const rings = boot.slice()
        for (let i = 1; i <= steps; ++i) {
            const a = arc*i/steps
            rings.push([h + radius*Math.sin(a), r, side*radius*(1-Math.cos(a)), r, side*a])
        }
        const end = rings[rings.length-1]
        rings.push([end[0]+72*Math.cos(arc), r, end[2]+side*72*Math.sin(arc), r, side*arc])
        return rings
    }

    // Tapered probes, insulating shutters, finger guards and flexible cable
    // boots. Silhouette reference: https://www.fluke.com/en/product/accessories/test-leads/tp175
    component Probe: Node {
        id: tip
        required property color handle
        readonly property real apex: .48
        readonly property real rim: .005
        // Centre the LOWEST point of the tilted metal rim, not the
        // unrotated origin. Both detail profiles contain the ±X vertices.
        readonly property real tilt: eulerRotation.z*Math.PI/180
        readonly property real seatX: apex*Math.sin(tilt) + Math.sign(tilt)*rim*Math.cos(tilt)
        readonly property real seatY: -apex*Math.cos(tilt) + rim*Math.abs(Math.sin(tilt))
        Turned {
            objectName: tip.objectName + "Needle"
            metal: .84; rough: .23; paint: "#E6CC93"
            stations: [[tip.apex,tip.rim],[.78,.19],[.85,.22],[3.65,.22],[3.8,.32],[4,.32]]
        }
        Turned {
            paint: tip.handle; metal: .02; rough: .52
            stations: [[3.55,.23],[3.55,.55],[3.7,.68],[5.2,.83],[5.35,.86],
                       [5.5,1.22],[5.7,1.32],[6.6,1.32],[6.85,2.15],[7.12,2.16],[7.31,1.43],
                       // Recess the core below the dark grip's 1.40 mm troughs.
                       [7.56,1.32],[11.76,1.32],[12.07,1.42],[12.3,1.42],[12.8,1.28],[13,1.05],[13.1,.4]]
        }
        Turned {
            paint: "#222831"; metal: .04; rough: .62
            stations: [[7.4,1.25],[7.55,1.48],[8,1.48],[8.3,1.41],[8.52,1.5],[8.9,1.5],
                       [9.08,1.4],[9.24,1.5],[9.68,1.5],[9.87,1.41],[10.02,1.48],[11.67,1.48],[11.94,1.3]]
        }
        Turned {
            objectName: tip.objectName + "Lead"
            paint: tip.handle; metal: .02; rough: .5
            facets: tray.lightRendering ? 12 : 20
            stations: tray.leadExit([[12.8,1.07],[13.22,1.1],[13.38,.8],[13.56,1.02],[13.82,1.02],
                                     [14,.76],[14.17,.91],[14.5,.9],[14.69,.58],[16,.55]], tip.eulerRotation.z)
        }
        Post { diameter: 2.67; y: 6.07; dy: .42; paint: "#E7E9E7"; metal: .02; rough: .44 }
    }

    // The coiled lead, jaw spring and visible screw thread share a swept
    // tube. A single continuous path leaves real air between successive turns.
    // A return spring compresses via its node transform; the ribbon, indices
    // and normals are never regenerated on a press.
    component Helix: Body {
        id: coil
        required property real windingRadius
        required property real wireRadius
        required property real lengthMm
        required property int turns
        property real leadMm: 0
        property bool thread: false
        property real riseMm: 0
        readonly property int wireSides: thread ? 4 : tray.lightRendering ? 5 : 8
        readonly property real pitchMm: (lengthMm - 2*leadMm) / turns
        geometry: ProceduralMesh {
            readonly property var mesh: {
                const rows = coil.turns * (tray.lightRendering ? 10 : 20)
                const sides = coil.wireSides
                const lead = coil.leadMm
                const total = coil.lengthMm
                const r = coil.windingRadius
                const sign = coil.thread ? -1 : 1
                const v = [], n = [], ix = [], path = [], reference = []
                const radial0 = Qt.vector3d(1,0,0)
                function root(x,y) {
                    path.push(Qt.vector3d(x,y,0)); reference.push(radial0)
                }
                if (lead > 0) { root(0,0); root(0,lead*.43); root(.68*r,.75*lead) }
                for (let i=0; i<=rows; ++i) {
                    const angle = sign*i/rows*coil.turns*2*Math.PI
                    const dx = Math.cos(angle), dz = Math.sin(angle)
                    path.push(Qt.vector3d(r*dx, lead + i/rows*(total-2*lead), r*dz))
                    reference.push(Qt.vector3d(dx,0,dz))
                }
                if (lead > 0) { root(.68*r,total-.75*lead); root(0,total-.43*lead); root(0,total) }
                if (coil.riseMm) {
                    for (let i=0; i<path.length; ++i) {
                        const h=coil.riseMm*path[i].y/total
                        path[i]=path[i].minus(Qt.vector3d(0,0,h))
                    }
                }
                for (let k=0; k<path.length; ++k) {
                    const t = path[Math.min(k+1,path.length-1)].minus(path[Math.max(k-1,0)]).normalized()
                    const b = t.crossProduct(reference[k]).normalized()
                    const out = b.crossProduct(t)
                    for (let j=0; j<sides; ++j) {
                        const phi = 2*Math.PI*j/sides
                        const normal = out.times(Math.cos(phi)).plus(b.times(Math.sin(phi)))
                        v.push(path[k].plus(normal.times(coil.wireRadius)))
                        n.push(normal)
                        if (!k) continue
                        const a = (k-1)*sides+j, next = (k-1)*sides+(j+1)%sides
                        ix.push(a,next,a+sides,next,next+sides,a+sides)
                    }
                }
                return {v,n,ix}
            }
            primitiveMode: ProceduralMesh.Triangles
            positions: mesh.v; normals: mesh.n; indexes: mesh.ix
        }
    }

    // A single texture follows each elliptical surface without a seam.
    // Both yarn directions are generated here: no vendor photograph.
    component Webbing: Body {
        id: band
        required property bool conductive
        required property Texture cloth
        paint: conductive ? "#839BA4" : "#61B8EB"
        rough: conductive ? .57 : .82
        metal: conductive ? .29 : .01
        lettering: cloth
        geometry: ProceduralMesh {
            readonly property var layers: {
                const rings = band.conductive
                    ? [[1.87,5.24,6.60],[1.74,5.09,6.41],[-2.68,5.09,6.41],[-2.94,5.24,6.60]]
                    : [[-2.94,5.24,6.60],[-2.90,5.94,7.34],[-2.70,6.06,7.50],
                       [1.85,6.06,7.50],[2.07,5.90,7.36],[2.07,5.40,6.74],[1.87,5.24,6.60]]
                const v=[], n=[], uv=[], ix=[]
                const segments=tray.lightRendering ? 28 : 56
                for (let i=0; i<rings.length; ++i) {
                    const [y,w,d]=rings[i], prev=rings[Math.max(0,i-1)], next=rings[Math.min(rings.length-1,i+1)]
                    for (let j=0;j<=segments;++j) {
                        const u=j/segments, a=2*Math.PI*u, c=Math.cos(a), s=Math.sin(a)
                        const rise=Qt.vector3d((next[1]-prev[1])*c, next[0]-prev[0], (next[2]-prev[2])*s)
                        const tangent=Qt.vector3d(-w*s,0,d*c)
                        v.push(Qt.vector3d(w*c,y,d*s))
                        n.push(rise.crossProduct(tangent).normalized())
                        uv.push(Qt.vector2d(u,(y+2.94)/5.01))
                        if (i && j) {
                            const p=v.length-segments-3, q=p+segments+1
                            ix.push(p,q,p+1,p+1,q,q+1)
                        }
                    }
                }
                return {v,n,uv,ix}
            }
            primitiveMode: ProceduralMesh.Triangles
            positions: layers.v; normals: layers.n; uv0s: layers.uv; indexes: layers.ix
        }
    }

    // Polyester, conductive lining, ABS clasp, steel snap and a polyurethane
    // coil. Miniature, not an assertion of personal protective compliance.
    // https://www.descoindustries.com/pdf/TB-S1015.pdf
    component Cuff: Node {
        id: cuff
        Texture {
            id: weave
            generateMipmaps: true; mipFilter: Texture.Linear
            sourceItem: Canvas {
                width: 512; height: 64
                onPaint: {
                    const p=getContext("2d")
                    p.reset(); p.fillStyle="#909BA3"; p.fillRect(0,0,width,height)
                    for(let x=0;x<width;x+=4) for(let y=0;y<height;y+=4) {
                        const over=((x+y)%8)===0
                        const shade=((x*3+y*5)%19)<8
                        p.fillStyle=shade ? "#CDD4DC" : "#E1E4E9"
                        p.fillRect(x,y,over?3:4,over?4:3)
                        p.fillStyle="#F8FAFB"
                        p.fillRect(x+1,y+1,over?1:2,over?2:1)
                    }
                    p.fillStyle="#BBC8D1"; p.fillRect(0,0,width,2); p.fillRect(0,height-2,width,2)
                }
            }
        }
        Turned {
            objectName: cuff.objectName+"Snap"
            paint: "#438EBB"; metal: .02; rough: .49
            stations: [[0,.01],[0,2.18],[.1,2.52],[1.1,2.52],[1.4,2.11],[1.47,.02]]
        }
        Post { diameter: 3.16; dy: .4; y: 1.56; paint: "#D5DCE1"; metal: .8; rough: .23 }
        Turned {
            paint: "#BAC9D4"; metal: .85; rough: .23
            stations: [[1.68,1.49],[1.82,1.52],[1.99,1.38],[2.02,1.08],[1.8,.98],[1.71,.98]]
        }
        Post { diameter: 1.95; dy: .14; y: 1.78; paint: "#455862"; metal: .73 }
        Node {
            x: -1.72; y: .75; eulerRotation.z: 90
            Turned { paint: "#458FBB"; metal: .02; rough: .53
                stations: [[0,.92],[2.09,.9],[2.4,.56],[2.5,.79],[2.86,.77],[3,.58],[3.21,.74],[3.64,.65],[3.9,.42],[7.1,.42],[7.1,.01]] }
        }
        Dome { objectName: cuff.objectName+"Elbow"; x: -8.7; y: .75; dx: .94; dy: .94; dz: .94; paint: "#458FBB"; metal: .04 }
        Node {
            x: -8.7; y: .75; eulerRotation.x: 90
            Helix {
                objectName: cuff.objectName+"Coil"
                lengthMm: 8.95; windingRadius: .94; wireRadius: .33; turns: 9; leadMm: .98
                riseMm: 1.46
                paint: "#54AAE1"; metal: .03; rough: .42; coat: .21
            }
        }
        Turned {
            objectName: cuff.objectName+"Sleeve"
            x: -8.7; z: 8.95; y: 2.21; eulerRotation.x: 90
            paint: "#2A7EAF"; metal: .01; rough: .52
            stations: [[0,.33],[.04,.51],[.18,.51],[.24,.43],[.31,.65],[.53,.65],[.61,.81],[1,.81]]
        }
        Node {
            x: -7; y: 1.06; z: 18.1
            Webbing { objectName: cuff.objectName+"Outer"; conductive: false; cloth: weave }
            Webbing { objectName: cuff.objectName+"Inside"; conductive: true; cloth: weave }
            FilletBox { x: -1.7; y: 1.15; z: -6.8; dx: 6.2; dy: 2.9; dz: 3.55; radius: .8; paint: "#255477" }
            FilletBox { x: -1.7; y: 2.54; z: -6.8; dx: 5.9; dy: .31; dz: 3.4; radius: .62; paint: "#5399C2"; rough: .48 }
            Turned {
                x: -1.7; z: -6.8; paint: "#C1CFD8"; metal: .84; rough: .23
                stations: [[2.64,1.35],[2.82,1.39],[2.97,1.28],[3.07,1.03],[3.04,.81],[2.74,.74]]
            }
            Post { x: -1.7; y: 2.83; z: -6.8; diameter: 1.49; dy: .14; paint: "#344550"; metal: .7 }
            // The loose end returns through the keeper, rather than
            // being an uninterrupted hard plastic ring.
            Node {
                x: 1.36; y: -.22; z: -7.09; eulerRotation.y: -14
                FilletBox { dx: .78; dy: 4.75; dz: 1.51; radius: .26; paint: "#2D6182"; metal: .03 }
                FilletBox { x: 1.71; z: -.56; dx: 4.4; dy: 4.26; dz: .36; radius: .15; paint: "#6BB7DD"; metal: .01; rough: .78 }
                Repeater3D {
                    model: 4
                    delegate: Block {
                        required property int index
                        x: .89+index*.61; z: -.759; dy: 3.98; dx: .16; dz: .07
                        paint: "#87C8E6"; metal: .01; rough: .81
                    }
                }
            }
        }
    }

    // https://hakkousa.com/chp-170-micro-cutter.html
    // https://www.kleintools.com/catalog/combination-cutting-tools/wire-strippercutter-16-26-awg-stranded
    // https://www.engineertools-jp.com/product-page/pa-09-connector-crimping-pliers
    // A matched pair of machined blanks, swept through a set of closed
    // profiles. The polished inner face is a second material, not a decal.
    // Dimensions are those of the demonstration sample (in mm); the crimp
    // is a single round sleeve, not a 4-die open-terminal PA-09.
    component JawBlank: Node {
        id: dieJaw
        required property int side
        required property string pattern
        readonly property var tooling: {
            const shear = dieJaw.pattern==="shear", die = dieJaw.pattern==="die"
            const fine = !tray.lightRendering, count=fine ? 24 : 16
            const edge=[], radius=die ? .625 : .337, gap=shear ? 0 : .014
            function row(y,x) {
                const w = y > -1.6 ? (y > -.45 ? 1.17 : 1.96) :
                    die ? 2.43+.035*(y+7.49) : shear ? .55+.28*(y+7.49) : 1.54+.125*(y+7.49)
                const depth = die ? 1.84 : shear ? .89 : .83
                const front = die ? depth*.5 : 0
                const b = Math.min((w-x)*.62, shear ? .48 : die ? .38 : .32)
                const lip = shear ? .025 : .085
                function p(u,z) {return Qt.vector3d(dieJaw.side*u,y,z)}
                edge.push([p(x,front),p(x+b,front),p(w-.08,front),p(w,front-.09),
                    p(w,front-depth+.09),p(w-.08,front-depth),p(x+b,front-depth),p(x,front-lip)])
            }
            function slot(c,r,n) {
                // Circumscribe, not inscribe. The distance to the planar
                // facet has to match the conductor, even at low LOD.
                const a=Math.acos(gap/r), rr=r/Math.cos(a/n)
                for (let i=0;i<=n;++i) {
                    const t=2*a*i/n-a
                    row(c+Math.sin(t)*rr, Math.cos(t)*rr)
                }
            }
            row(-7.55,shear ? 0 : .10); row(-7.29,gap)
            if (shear) row(-4.84,0)
            else {
                slot(-6.25,radius,count)
                if(!die) {
                    slot(-5.29,.42,fine ? 16 : 10)
                    slot(-4.13,.52,fine ? 16 : 10)
                    slot(-2.79,.59,fine ? 16 : 10)
                } else { row(-5.38,gap); row(-4.95,.18); row(-3.13,.18) }
            }
            row(shear ? -3.14 : die ? -2.40 : -1.98, shear ? .25 : .18)
            row(-1.48,.18); row(-.36,.11)
            const steel={v:[],n:[],ix:[]},lip={v:[],n:[],ix:[]}
            function face(g,a,b,c,d) {
                const j=g.v.length
                const normal=b.minus(a).crossProduct(d.minus(a)).normalized().times(dieJaw.side)
                g.v.push(a,b,c,d); g.n.push(normal,normal,normal,normal)
                if (dieJaw.side>0) g.ix.push(j,j+1,j+2,j,j+2,j+3)
                else g.ix.push(j,j+2,j+1,j,j+3,j+2)
            }
            for(let r=0;r<edge.length-1;++r) {
                const a=edge[r], b=edge[r+1]
                for (let k=0;k<8;++k) {
                    const q=(k+1)%8
                    face(k===0 || k>=6 ? lip : steel,a[k],a[q],b[q],b[k])
                }
            }
            // Triangulate end faces from an interior seed. Each face
            // follows its own winding and keeps the bevel normal sharp.
            for(let end=0;end<2;++end) {
                const ring=edge[end ? edge.length-1 : 0]
                const centre=ring[0].plus(ring[4]).times(.5)
                const normal=Qt.vector3d(0,end ? 1 : -1,0)
                for(let k=0;k<8;++k) {
                    const j=steel.v.length
                    steel.v.push(centre,ring[k],ring[(k+1)%8])
                    steel.n.push(normal,normal,normal)
                    if ((dieJaw.side>0)===!!end) steel.ix.push(j,j+1,j+2)
                    else steel.ix.push(j,j+2,j+1)
                }
            }
            return {steel,lip}
        }
        Body {
            objectName: dieJaw.side<0 ? "wkBlankLeft" : "wkBlankRight"
            paint: dieJaw.pattern==="die" ? "#30373D" : "#404951"
            metal: .73; rough: .48
            geometry: ProceduralMesh {
                primitiveMode: ProceduralMesh.Triangles
                positions: dieJaw.tooling.steel.v; normals: dieJaw.tooling.steel.n; indexes: dieJaw.tooling.steel.ix
            }
        }
        Body {
            objectName: dieJaw.side<0 ? "wkJawLeft" : "wkJawRight"
            paint: dieJaw.pattern==="die" ? "#9CA6AE" : "#D3D9DC"
            metal: .87; rough: dieJaw.pattern==="shear" ? .19 : .29
            geometry: ProceduralMesh {
                primitiveMode: ProceduralMesh.Triangles
                positions: dieJaw.tooling.lip.v; normals: dieJaw.tooling.lip.n; indexes: dieJaw.tooling.lip.ix
            }
        }
    }


    // Shared transverse pivot, individually machined cutters and dies.
    // At full stroke local x is the transverse (Z) coupon direction.
    // Only the working contours are dimensioned; handles are compact.
    component Pliers: Node {
        id: pliers
        required property string pattern
        readonly property bool shear: pattern === "shear"
        readonly property bool die: pattern === "die"
        readonly property color sleeve: die ? "#E79815" : shear ? "#147AA0" : "#CA4138"
        readonly property real phase: tray.closedWireView ? 1 : head.stroke
        readonly property real travel: Math.min(1, phase / .63)
        readonly property real close: Math.max(0, (phase - .63) / .37)
        readonly property real angle: 14*(1-close)
        x: -6.25 * Math.sin(eulerRotation.z * Math.PI/180)
        y: 6.25 * Math.cos(eulerRotation.z * Math.PI/180) + (1-travel)*6.1
        // Pitch the idle pliers to reveal the pivot; stand perpendicular to
        // the cable for the final closing travel.
        eulerRotation.z: -44 * (1-travel)
        Node {
            eulerRotation.y: -42 - 48*pliers.travel
            Repeater3D {
                model: [-1,1]
                delegate: Node {
                    id: arm
                    required property int modelData
                    readonly property real side: modelData
                    eulerRotation.z: side * pliers.angle
                    JawBlank { side: arm.modelData; pattern: pliers.pattern }
                    Turned {
                        facets: 16; paint: "#333D47"; rough: .43; metal: .74
                        stations: [[-.63,1.12,arm.side*.22,.93],[.26,1.7,0,.97],
                                   [1.88,.92,-arm.side*1.09,.79],[4.2,.95,-arm.side*2.25,.76],
                                   [5.3,.89,-arm.side*2.55,.78]]
                    }
                    Node {
                        // Preserve the pivot and contact planes. The
                        // longer crimp handles suggest their added leverage.
                        scale: Qt.vector3d(pliers.die ? .93 : 1,
                            pliers.die ? 1.19 : pliers.shear ? 1 : 1.1, 1)
                        y: 3.43*(1-scale.y)
                        // Soft, asymmetric overmould and ridged anti-slip inset.
                        Turned {
                            paint: pliers.sleeve; metal: .03; rough: .56; coat: .14
                            stations: [[3.43,.86,-arm.side*1.99,.87],[3.58,pliers.die ? 1.33 : 1.5,-arm.side*2.12,1.32],
                                       [4.16,1.67,-arm.side*2.43,1.42],[4.66,1.33,-arm.side*2.62,1.22],
                                       [7.02,1.35,-arm.side*3.14,1.24],[11.5,1.46,-arm.side*3.75,1.32],
                                       [14.08,1.51,-arm.side*3.83,1.4],[15.13,pliers.die ? 1.46 : 1.57,-arm.side*3.72,1.42],
                                       [15.65,pliers.die ? 1.48 : 1.23,-arm.side*3.56,1.19],
                                    [15.98,pliers.die ? 1.2 : .64,-arm.side*3.55,pliers.die ? 1.14 : .63],
                                       [16,.01,-arm.side*3.55]]
                        }
                        Turned {
                            paint: "#202932"; metal: .025; rough: .69
                            stations: [[5.1,.85,-arm.side*3.19,.91],[6,1.03,-arm.side*3.42,1.17],
                                       [9.7,1.13,-arm.side*4.11,1.19],[13.8,1.28,-arm.side*4.27,1.24],
                                       [14.6,.85,-arm.side*4.19,.98],[14.9,.48,-arm.side*4.04,.52]]
                        }
                        Repeater3D {
                            model: pliers.shear ? 4 : pliers.die ? 7 : 5
                            delegate: Block {
                                required property int index
                                x: -arm.side*(3.5+index*.13)
                                y: 7.5+index*(pliers.die ? .82 : 1.02)
                                eulerRotation.z: (pliers.die ? 7 : pliers.shear ? 25 : -17)*arm.side
                                dx: 1.78; dy: .32; dz: 2.54
                                paint: pliers.die ? "#3A3734" : "#333C42"; metal: .02; rough: .63
                            }
                        }
                    }
                }
            }
            // Captive pivot, recessed screw and return coil.
            Node {
                eulerRotation.x: 90
                Turned {
                    stations: [[-1.27,.01],[-1.27,1.53],[-1.1,1.9],[1.1,1.9],[1.28,1.58],[1.3,.01]]
                    paint: "#ACB5BD"
                }
                Post { diameter: 1.69; y: 1.36; dy: .22; paint: "#2D393E" }
                Block { y: 1.5; dx: 1.2; dy: .08; dz: .31; eulerRotation.y: 39; paint: "#EBEAE8" }
            }
            Node {
                y: 3.39; eulerRotation.z: 90; scale.y: 1 - pliers.close*.21
                Helix {
                    y: -2.62; lengthMm: 5.24; windingRadius: .45; wireRadius: .135; turns: 7; leadMm: .62
                    paint: "#D2D6D9"; metal: .8; rough: .32
                }
            }
        }
    }


    // Replaceable tin-plated bit, stainless nut, ceramic isolator, soft
    // handle and relief. Pump nozzle and spring-loaded piston are independent.
    // https://www.hakko.com/english/products/hakko_fx8801_8805.html
    // https://www.engineertools-jp.com/_files/ugd/104650_3b3ff41c6db944fd9f689350ad540cdc.pdf#page=75
    component SolderPencil: Node {
        id: pencil
        required property bool pump
        y: .15 + (1-head.stroke)*6.15 + (tray.coupon.soldered ? 1.3 : 0)
        eulerRotation.z: pump ? -31 : -44
        readonly property bool tinned: !pump && !tray.lightRendering
        readonly property var ironProfile: [[0,.02],[.12,.2],[.32,.23],[2.92,.7],[3.39,.74],[4,.74]]
        // Split the existing taper exactly halfway between rings 2 and 3.
        // The two finishes share one edge, without an overlapping sleeve.
        readonly property var tinEdge: [1.62,.465]
        Turned {
            paint: pencil.pump ? "#E3DECF" : pencil.tinned ? "#E1E4E2" : "#D3C1A7"
            metal: pencil.pump ? .14 : pencil.tinned ? .74 : .83
            rough: pencil.pump ? .48 : pencil.tinned ? .32 : .23
            stations: pencil.pump
                ? [[0,.32],[0,.65],[.26,.72],[3.55,.95],[3.78,.95],[3.79,.44],[0,.32]]
                : pencil.tinned ? pencil.ironProfile.slice(0,3).concat([pencil.tinEdge]) : pencil.ironProfile
        }
        Repeater3D {
            model: pencil.tinned ? 1 : 0
            delegate: Turned {
                paint: "#D3C1A7"; metal: .83; rough: .23
                stations: [pencil.tinEdge].concat(pencil.ironProfile.slice(3))
            }
        }
        Turned {
            paint: "#CAD0D2"; metal: .84; rough: .24
            stations: [[3.53,.61],[3.55,1.12],[3.83,1.31],[4.2,1.31],[4.36,1.04],
                       [8.47,1.04],[8.83,1.42],[9.36,1.42],[9.5,1.25]]
        }
        Turned {
            facets: 8; paint: "#9CA3A6"; metal: .77; rough: .23
            stations: [[6.39,.99],[6.59,1.37],[7.62,1.37],[7.73,.99]]
        }
        Post { diameter: 2.14; y: 5.14; dy: .32; paint: "#92694B"; metal: .63; rough: .37 }
        Post { diameter: 2.13; y: 5.67; dy: .23; paint: "#746460"; metal: .68 }
        Node {
            visible: !pencil.pump
            Turned {
                paint: "#19395A"; metal: .04; rough: .44; coat: .16
                stations: [[9.31,1.29],[9.39,1.79],[9.73,2.13],[10.22,2.14],[10.51,1.92],
                           [19.5,1.91],[19.99,2.02],[21.73,1.9],[22.24,1.67],[22.64,1],[22.7,.03]]
            }
            Turned {
                paint: "#343B44"; metal: .02; rough: .76
                stations: [[10.62,1.85],[10.86,2.15],[11.17,2.31],[11.73,2.26],[12.25,2.1],
                           [14.83,2.07],[16.14,2.14],[16.47,1.91],[16.76,2.15],[18.35,2.22],
                           [18.9,2.03],[19.1,1.84]]
            }
            Post { y: 10.5; dy: .52; diameter: 4.23; metal: .01; rough: .49; paint: "#F7B539" }
            Turned {
                objectName: pencil.objectName + "Lead"
                paint: "#222C37"; metal: .04; rough: .57
                facets: tray.lightRendering ? 12 : 20
                stations: tray.leadExit([[22.3,1.05],[22.72,1.12],[22.98,.78],[23.11,1],[23.51,1],
                                         [23.68,.72],[23.91,.85],[24.27,.85],[24.45,.58],[25.7,.54]],
                                       pencil.eulerRotation.z)
            }
        }
        Node {
            visible: pencil.pump
            Turned {
                paint: "#447FA2"; metal: .73; rough: .3
                stations: [[8.35,1.01],[8.43,1.83],[8.81,2.36],[9.25,2.39],[10.2,2.06],
                           [17.54,2.06],[17.88,2.26],[18.55,2.27],[18.74,1.94],[18.75,1.09]]
            }
            Repeater3D {
                model: 4
                delegate: Post {
                    required property int index
                    dy: .32; y: 11+index*.68; diameter: 4.32
                    paint: "#293C47"; metal: .16; rough: .57
                }
            }
            Node {
                y: -2.6*head.stroke
                Post { y: 20.83; diameter: 2.14; dy: 6.3; paint: "#C4CED1"; metal: .79; rough: .21 }
                Turned {
                    paint: "#303A42"; metal: .02; rough: .56
                    stations: [[23.21,.82],[23.36,1.25],[23.8,2.09],[24.43,2.14],[24.66,1.92],[24.7,.01]]
                }
            }
            FilletBox { y: 15.45; z: 2.01; dx: 1.96; dy: 3.11; dz: 1.1; radius: .43; paint: "#C95230"; metal: .09 }
        }
    }
    // Guarded reducer, bayonet and four vent banks of a hot-air handpiece.
    // https://www.hakko.com/english/products/hakko_fr810b.html
    component HotAir: Node {
        y: 3.36 + 5.34*(1-head.stroke); eulerRotation.z: 34
        Turned {
            paint: "#BFC3C3"; metal: .84; rough: .27
            stations: [[.02,1.17],[0,1.52],[.15,1.58],[3.45,1.58],[3.62,1.72],
                       [5.85,2.72],[6.04,2.8],[6.48,2.8],[6.55,2.62],[10.58,2.62],
                       [10.73,2.83],[11.19,2.83],[11.32,2.27],[5.95,2.27],[3.59,1.21],[.02,1.17]]
        }
        Post { y: 2.67; dy: .32; diameter: 2.4; paint: "#423A32"; metal: .37 }
        Post { y: 6.64; dy: .35; diameter: 5.66; paint: "#A28458"; metal: .71 }
        Post { y: 7.76; dy: 5.73; diameter: 1.13; eulerRotation.x: 90; paint: "#89979F"; metal: .79 }
        Turned {
            paint: "#203343"; metal: .06; rough: .5
            stations: [[10.76,2.51],[10.84,3.21],[11.23,3.58],[12.48,3.58],[12.8,3.15],
                       [18.8,2.84],[19.29,2.93],[19.72,2.58],[20.21,2.27],[20.4,.01]]
        }
        Repeater3D {
            model: 4
            delegate: Node {
                id: bank
                required property int index
                eulerRotation.y: 90*index
                Repeater3D {
                    model: 4
                    delegate: Block {
                        required property int index
                        z: 3.07 - .05*index; y: 13.61+index*.85
                        dx: 2.12; dy: .41; dz: .12; paint: "#0F1C25"; metal: .05; rough: .84
                    }
                }
            }
        }
        Post { diameter: 6.13; dy: .74; y: 18.45; paint: "#D07232"; metal: .17 }
        Turned {
            paint: "#28333B"; metal: .04; rough: .51
            stations: [[20,1.43],[20.9,1.55],[21.2,1.21],[21.4,1.4],[21.83,1.38],[22,1.01],
                       [22.22,1.15],[22.69,1.15],[22.75,.83],[23.49,.8],[23.53,.01]]
        }
    }

    // Objective + LED annulus and binocular eyecups of the inspection head.
    // https://amscope.com/products/sm-3tzz-144a-b
    component StereoScope: Node {
        y: 7.5; eulerRotation.z: -14
        Turned {
            paint: "#29313C"; metal: .41; rough: .37
            stations: [[.1,2.1],[0,4.41],[.3,4.76],[1.41,4.76],[1.73,3.67],[3.5,3.67],
                       [3.62,3.98],[4.11,3.98],[4.16,3.58],[5.7,3.58],[5.8,.01]]
        }
        Turned {
            paint: "#D6DDDC"; metal: .13; rough: .33; coat: .28
            stations: [[4.86,3.44],[5.13,4.42],[5.55,4.9],[9.24,4.96],[10.21,4.39],
                       [10.61,3.71],[10.64,.02]]
        }
        Post { y: 2.13; diameter: 7.46; dy: .53; paint: "#358A9A"; metal: .34 }
        Post { y: 8.1; eulerRotation.z: 90; diameter: 3.02; dy: 12.6; paint: "#303A41" }
        Repeater3D {
            model: [-1,1]
            delegate: Node {
                id: ocular
                required property int modelData
                x: modelData*2.36; y: 9.48; z: 1.52
                eulerRotation.x: 29
                eulerRotation.z: -modelData*12
                Turned {
                    paint: "#29323B"; metal: .27; rough: .37
                    stations: [[0,1.79],[2.13,1.79],[2.24,1.52],[5.37,1.52],[5.98,2.08],[6.44,2.08],
                               [6.7,1.89],[6.72,1.39],[6.37,1.24],[6.35,.02]]
                }
                Post { y: 4.66; diameter: 3.17; dy: .38; paint: "#C5CFD3"; metal: .71 }
                Dome { y: 6.35; dx: 2.44; dy: .42; dz: 2.44; paint: "#20496A"; rough: .09; coat: .72 }
                Block { x: -.53; y: 6.58; z: -.08; dx: .43; dy: .03; dz: .72; paint: "#85A4C8"; metal: .49 }
            }
        }
        Post { y: 12.5; z: -2.58; diameter: 3.4; dy: 6.52; paint: "#334051" }
        FilletBox { y: 16.19; z: -2.58; dx: 6.4; dy: 3.55; dz: 4.52; radius: .89; paint: "#234D69" }
        Repeater3D {
            model: tray.lightRendering ? 10 : 18
            delegate: Node {
                required property int index
                eulerRotation.y: index*360/(tray.lightRendering ? 10 : 18)
                Post { z: 4.72; diameter: .55; dy: .55; y: .6; emission: "#A5BECC"; paint: "#E0F8FF"; metal: .08 }
            }
        }
    }
    // Germanium-coloured lens surround and a recessed, state-dependent
    // viewfinder. Only the three measured areas are shown; no invented map.
    // https://www.flir.com/products/e5-xt/
    component Infrared: Node {
        // The three sample rows below are the very same J1, BGA and R1
        // inputs as the full-screen readout. No invented thermal pixels.
        // The objective axis still meets J1. Roll the grip around that
        // axis so the LCD is upright in the inspection camera.
        x: 7.4; y: 13.8; z: 2.95
        // fromAxesAndAngles applies its arguments in order. Roll in
        // objective coordinates before the two aim rotations.
        rotation: Quaternion.fromAxesAndAngles(
            Qt.vector3d(0,1,0),30,
            Qt.vector3d(0,0,1),-Math.atan2(x,Math.hypot(z,y))*180/Math.PI,
            Qt.vector3d(1,0,0),Math.atan2(z,y)*180/Math.PI)
        Turned {
            paint: "#222932"; metal: .09; rough: .51
            stations: [[.63,2.35],[.18,2.31],[0,2.46],[0,3.23],[.33,3.6],
                       [2.22,3.6],[2.31,3.25],[3.45,3.25]]
        }
        // Recessed objective, protective ring and soft two-shot housing.
        Dome { y: .68; dx: 4.8; dy: .87; dz: 4.8; paint: "#3B465F"; metal: .49; coat: .9; rough: .13 }
        Turned { paint: "#545E64"; metal: .72; rough: .27
            stations: [[.11,2.42],[.085,2.54],[.08,2.82],[.17,2.89]] }
        Post { diameter: 7.34; y: 1.51; dy: .37; paint: "#A6602F"; metal: .54 }
        FilletBox { y: 5.58; dx: 12.78; dy: 6.23; dz: 10.43; radius: 1.82; paint: "#262E37"; metal: .03; rough: .6 }
        FilletBox { y: 7.72; dx: 12.91; dy: .63; dz: 10.57; radius: 1.91; paint: "#CE7D34"; metal: .03; rough: .52 }
        FilletBox { y: 8.69; dx: 12.89; dy: 1.51; dz: 10.52; radius: 1.77; paint: "#17202A"; metal: .04; rough: .51 }
        FilletBox { y: 9.4; z: -.82; dx: 11.42; dy: .4; dz: 7.29; radius: .81; paint: "#465460"; metal: .56; rough: .29 }
        FilletBox { y: 9.61; z: -.82; dx: 11.14; dy: .19; dz: 6.98; radius: .59; paint: "#101B22"; metal: .23; coat: .57; rough: .24 }
        // Horizontal text on a single lit LCD, not an RGB photograph.
        Model {
            objectName: "wkIRFace"
            // Texture.sourceItem is reparented to a separate 2D tree.
            // Keep the actual panel addressable after that move.
            readonly property Item display: irScreen
            y: 9.721; z: -.82
            source: "#Rectangle"; eulerRotation.x: -90
            scale: Qt.vector3d(.105,.065,1)
            castsShadows: false; receivesShadows: false; pickable: false
            materials: PrincipledMaterial {
                lighting: PrincipledMaterial.NoLighting
                baseColor: "#FFFFFF"
                baseColorMap: Texture {
                    generateMipmaps: true; mipFilter: Texture.Linear
                    sourceItem: Rectangle {
                        id: irScreen
                        width: 420; height: 260
                        color: "#0A1320"
                        // Font fallback can change glyph width substantially.
                        // Scale the complete number, never elide a digit.
                        FontMetrics {
                            id: irMetrics
                            font.family: "Consolas"; font.pixelSize: 60; font.bold: true
                            function fit(line: string, w: real, h: real, cap: int): int {
                                return Math.max(1, Math.floor(Math.min(cap,
                                    60*w/Math.max(1,advanceWidth(line)), 60*h/Math.max(1,height))))
                            }
                        }
                        Rectangle {
                            width: parent.width; height: 44; color: "#233242"
                            Text {
                                objectName: "wkIRTitle"
                                anchors.fill: parent; leftPadding: 17
                                text: "IR    3 PT    °C"
                                font.family: "Consolas"; font.pixelSize: irMetrics.fit(text,width-25,height-2,34); font.bold: true
                                verticalAlignment: Text.AlignVCenter; color: "#BFE3ED"
                            }
                        }
                        Repeater {
                            model: 3
                            delegate: Item {
                                id: zone
                                required property int index
                                x: 0; y: 44+index*72
                                width: 420; height: 72
                                readonly property bool exposed: index === 0 || (index === 1 ? tray.coupon.seesBga : tray.coupon.seesR1)
                                readonly property string tag: index===0 ? "J1" : index===1 ? "BGA" : tray.coupon.smdInstalled ? "R1" : "R1*"
                                readonly property real reading: [tray.coupon.jointC,tray.coupon.bgaC,tray.coupon.smdC][index]
                                Rectangle {
                                    objectName: "wkIRDot"+zone.index
                                    x: 17; y: 9; width: 48; height: 54; radius: 5
                                    border.width: 2; border.color: "#9BA8AE"
                                    color: zone.exposed ? tray.irColor(zone.reading) : "#465361"
                                }
                                Text {
                                    objectName: "wkIRLine"+zone.index
                                    x: 82; y: 0; width: 331; height: 72
                                    font.family: "Consolas"; font.pixelSize: irMetrics.fit(text,width-5,height-2,55)
                                    font.bold: true
                                    verticalAlignment: Text.AlignVCenter; textFormat: Text.PlainText
                                    text: zone.tag.padEnd(4," ")+(zone.exposed ? zone.reading.toFixed(1) : "--").padStart(5," ")
                                    color: zone.exposed ? "#F2FAFF" : "#99A7B3"
                                }
                            }
                        }
                    }
                }
            }
        }
        // Recessed status strip. Mechanical buttons that cannot be
        // operated would suggest a second, non-existent menu.
        FilletBox { y: 9.455; z: 3.77; dx: 8.48; dy: .105; dz: .98; radius: .45; paint: "#0F161E"; metal: .06 }
        Repeater3D {
            model: 8
            delegate: FilletBox {
                required property int index
                x: -3.41+index*.66; z: 3.77; y: 9.523
                dx: .27; dy: .096; dz: .72; radius: .12; paint: "#33404D"; metal: .08; rough: .56
            }
        }
        Post {
            diameter: .54; y: 9.52; z: 3.77; x: 3.04; dy: .112
            paint: tray.coupon.seesBga && tray.coupon.seesR1 ? "#6CEBBD" : "#FFAF4E"
            sampleIR: true; metal: 0
        }
        Node {
            y: 5.22; z: 4.62; eulerRotation.x: 90
            Turned {
                paint: "#222B34"; metal: .04; rough: .68
                stations: [[0,2.78,0,2.21],[1.76,2.31,0,2.18],[3.21,2.18,0,1.83],[6.98,1.99,0,1.83],
                    [8.37,2.11,0,1.91],[8.92,2.37,0,2.08],[9.31,2.31,0,2.05]]
            }
            Turned {
                paint: "#303A42"; metal: .08; rough: .51
                stations: [[9.18,2.21,0,2.01],[9.37,2.45,0,2.24],[10,2.23,0,2.01],[10.11,.005]]
            }
            Repeater3D {
                model: 6
                delegate: Turned {
                    required property int index
                    y: 3.84+index*.77
                    paint: "#303940"; metal: .03; rough: .71
                    stations: [[0,2.13,0,1.87],[.1,2.17,0,1.93],[.23,2.17,0,1.93],[.32,2.1,0,1.88]]
                }
            }
        }
        FilletBox { y: 3.3; z: 6.65; dx: 2.86; dy: 1.93; dz: 2.12; radius: .71; paint: "#D96E27"; metal: .03; rough: .49 }
    }
    // Square hybrid heater/shroud around the 13 mm package. The inspection
    // aperture keeps the BGA visible, with a split mounting yoke at the back.
    // https://www.kurtzersa.com/fileadmin/KET/img/Ersa/download/Ersa-Catalog-Rework-Inspection-en.pdf#page=10
    component Reflow: Node {
        y: 1.62 + (1-head.stroke)*1.16
        Repeater3D {
            model: 4
            delegate: Node {
                required property int index
                eulerRotation.y: index*90
                Block { x: .38; y: 1.27; z: 7.18; dx: 14.36; dy: 2.54; dz: .76; paint: "#B9B7B0"; metal: .74; rough: .29 }
                Block { x: .61; y: 3.39; z: 7.31; dx: 14.62; dy: 1.77; dz: 1.22; paint: "#525657"; metal: .66 }
                Block { x: .12; y: 2.62; z: 6.61; dx: 13; dy: .5; dz: .34
                    paint: "#BD6A37"; emission: head.stroke > 0 ? "#EA6013" : "#38190C"; metal: .43 }
                Post { x: 7.11; z: 7.11; y: 4.36; diameter: 1.43; dy: .39; paint: "#A59474"; metal: .72 }
                Post { x: 7.11; z: 7.11; y: 4.58; diameter: .73; dy: .08; paint: "#343D43" }
            }
        }
        FilletBox { y: 5.26; z: -7.5; dx: 14.25; dy: 2.48; dz: 3.21; radius: .43; paint: "#324351"; metal: .54 }
        Repeater3D {
            model: 6
            delegate: Block {
                required property int index
                x: -4.68+index*1.86; y: 6.8; z: -7.51
                dx: .55; dy: 1.2; dz: 2.66; paint: "#9EA7A8"; metal: .74
            }
        }
    }

    // Stainless tank around the whole mat. The cycle marker is the well on
    // the coupon; the bath and the indicator follow only an accepted wash.
    // https://www.elma-ultrasonic.com/fileadmin/downloads/Produktprofile/Produktprofile_EN/Ultraschallgeraete/Elmasonic_EASY/PP_Elmasonic_EASY60H_EN.pdf
    component Tank: Node {
        FilletBox { y: -4.18; dx: 102.8; dy: 1.13; dz: 53.78; radius: 2.6; paint: "#72919A"; metal: .68; rough: .28 }
        Repeater3D {
            model: [-1,1]
            delegate: Node {
                id: rim
                required property int modelData
                readonly property int side: modelData
                FilletBox { x: 50.69*rim.side; y: -.23; dx: 1.4; dy: 7.26; dz: 53; radius: .56; paint: "#9CAFB7"; metal: .84; rough: .31 }
                FilletBox { x: 50.69*rim.side; y: 3.56; dx: 2.58; dy: .76; dz: 53; radius: .86; paint: "#CFD8D9"; metal: .68; rough: .2 }
                FilletBox { z: 26*rim.side; y: -.1; dx: 100; dy: 7.54; dz: 1.68; radius: .64; paint: "#91A6AE"; metal: .84; rough: .28 }
                FilletBox { z: 26*rim.side; y: 3.58; dx: 100.4; dy: .72; dz: 2.48; radius: .73; paint: "#CAD5DA"; metal: .72; rough: .19 }
                FilletBox { x: 50.67*rim.side; y: 3.92; dx: 3; dy: 1.14; dz: 15; radius: .77; paint: "#243646"; metal: .06; rough: .58 }
            }
        }
        FilletBox { x: 22; y: 1.38; z: 2.36; dx: 13.32; dy: 1.54; dz: .44; radius: .2; paint: "#B3BEBE"; metal: .66 }
        FilletBox { x: 22; y: 1.38; z: 6.64; dx: 13.32; dy: 1.54; dz: .44; radius: .2; paint: "#B3BEBE"; metal: .66 }
        Repeater3D {
            model: wash.running ? (tray.lightRendering ? 8 : 16) : 0
            delegate: Dome {
                required property int index
                x: 39*Math.sin(1.8+index*2.63); y: 3.22 + index%3*.07; z: 17*Math.cos(index*4.1)
                dx: 1.21 + .5*Math.sin(index); dy: dx*.71; dz: dx
                paint: "#B5A9F3FF"; metal: .03; rough: .08; coat: .65
            }
        }
    }
    // Six keyed contacts, pin-one tracer and an insulated ribbon terminated
    // at an adapter. The LED comes from complete readback, not button state.
    // https://onlinedocs.microchip.com/oxy/GUID-19DFE3E8-6314-4CFE-BA69-1357E28C8092-en-US-1/GUID-F0E0266F-3A52-4D72-9D0D-3DA7F84CA6D4.html
    component HeaderClip: Node {
        y: 1.07 + (1-head.stroke)*6.95
        FilletBox { dx: 6.68; dy: 4.27; dz: 9.2; y: 2.14; radius: .55; paint: "#262B32"; metal: .02; rough: .57 }
        FilletBox { dx: 7.08; dy: 1.07; dz: 9.64; y: 4.47; radius: .39; paint: "#3C434B"; metal: .06; rough: .48 }
        FilletBox { dx: 2.66; dy: 2.06; dz: 1.58; y: 2.96; z: 4.61; radius: .31; paint: "#1B1C21"; metal: .01 }
        Block { x: -2.84; y: 5.1; z: -3.29; dx: 1.08; dy: .18; dz: 1.46; paint: "#F1F1E3"; metal: .05 }
        Repeater3D {
            model: 6
            delegate: Node {
                id: conductor
                required property int index
                z: index*1.19-2.97
                Turned {
                    eulerRotation.z: -90; y: 4.18
                    facets: 10; paint: conductor.index===0 ? "#BB453D" : "#A0A7A6"; metal: .02; rough: .49
                    stations: [[0,.52],[.72,.53,-1.19],[3.04,.53,-2.11],[5.26,.53,-2.52],
                               [7.54,.53,-2.11],[10.5,.52,-1.3],[12.38,.51,-1.25]]
                }
            }
        }
        Node {
            x: 16.22; y: 5.43
            FilletBox { dx: 10.1; dy: 1.32; dz: 8.49; radius: .74; paint: "#147269"; metal: .14; rough: .38; coat: .23 }
            FilletBox { x: -3.84; y: .44; dx: 2.43; dy: 2.35; dz: 8.57; radius: .34; paint: "#20272F"; metal: .06 }
            Block { x: 1.01; y: .94; dx: 4.47; dy: 1.07; dz: 4.09; paint: "#242B34"; metal: .05; rough: .56 }
            Repeater3D {
                model: 4
                delegate: Block {
                    required property int index
                    x: -.56+index*1.05; y: .75; dx: .55; dy: .2; dz: 5.84; metal: .78; paint: "#CBCFC9"
                }
            }
            FilletBox { x: 3.83; y: .98; z: -2.9; dx: 1.15; dy: .68; dz: 1.54; radius: .23; paint: "#C3D6BD"; metal: .03
                emission: tray.coupon.verified ? "#63EE81" : "#121911" }
        }
    }

    View3D {
        id: scene
        anchors.fill: parent
        camera: optics
        readonly property real limit: Math.min(1, 1024 / Math.max(1, width))
        explicitTextureWidth: tray.lightRendering ? Math.max(1, Math.round(width * limit)) : 0
        explicitTextureHeight: tray.lightRendering ? Math.max(1, Math.round(height * limit)) : 0
        // Same HDR studio used on the live bench; the 1-unit scale here is
        // 1 mm, not 1 m. Only the high profile allocates AO and a shadow map.
        Texture { id: studio; source: tray.hasStudio ? tray.studioPath : "" }
        environment: SceneEnvironment {
            backgroundMode: SceneEnvironment.Color
            clearColor: "#162838"
            antialiasingMode: tray.lightRendering ? SceneEnvironment.NoAA : SceneEnvironment.MSAA
            antialiasingQuality: SceneEnvironment.Medium
            lightProbe: tray.hasStudio ? studio : null
            probeExposure: .79
            aoStrength: tray.lightRendering ? 0 : 39
            aoDistance: 3.2
            aoBias: .11
            aoSoftness: 46
            aoSampleRate: 2
        }
        DirectionalLight {
            eulerRotation: Qt.vector3d(-52, -38, 0)
            ambientColor: tray.hasStudio ? "#242730" : "#4E5863"
            brightness: tray.hasStudio ? 1.14 : 1.55
            color: "#FFF4E6"
            castsShadow: !tray.lightRendering
            shadowMapQuality: Light.ShadowMapQualityHigh
            softShadowQuality: Light.PCF8
            shadowFactor: 62; shadowBias: .24; shadowMapFar: 300
        }
        DirectionalLight {
            eulerRotation: Qt.vector3d(-27, 136, 0)
            brightness: tray.hasStudio ? .47 : .79; color: "#C1DBFF"
        }
        DirectionalLight {
            eulerRotation: Qt.vector3d(-18, 38, 0)
            brightness: tray.hasStudio ? .18 : .4; color: "#E0F2FF"
        }
        Node {
            id: orbit
            readonly property bool local: tray.inspection > 1
            readonly property bool cuff: local && tray.site === "ground"
            x: tray.coupon.zoom ? jointPad.x : local ? tray.aim.x - (cuff ? 3 : 0) : 0
            // Keep the lower edge of the wrist loop clear of the viewport.
            readonly property real lift: tray.closedWireView ? 5 : tray.tool === "tool_thermal_cam" ? 17 :
                tray.underBga ? 1.3 : tray.site === "ground" ? 2 :
                                         tray.tallHead ? 18 : 12
            y: local ? tray.aim.y + lift / tray.inspection : 2
            z: tray.coupon.zoom ? jointPad.z : local ? tray.aim.z + (cuff ? 7 : 0) : 0
            eulerRotation.y: tray.yaw
            Node {
                id: pivot
                eulerRotation.x: -tray.elevation
                OrthographicCamera {
                    id: optics
                    objectName: "wkOptics"
                    z: 175
                    clipNear: 1; clipFar: 300
                    // Keep the entire plate visible when orbiting at 1×.
                    readonly property real u: Math.abs(Math.cos(tray.yaw*Math.PI/180))
                    readonly property real v: Math.abs(Math.sin(tray.yaw*Math.PI/180))
                    readonly property real tilt: tray.elevation*Math.PI/180
                    readonly property real fieldW: orbit.local ? 106 : 106*u + 57*v
                    readonly property real fieldH: orbit.local ? 57
                        : Math.max(57, (106*v + 57*u)*Math.sin(tilt) + 16*Math.cos(tilt))
                    horizontalMagnification: Math.max(.01, Math.min(scene.width / fieldW, scene.height / fieldH)) * tray.zoomFactor
                    verticalMagnification: horizontalMagnification
                }
            }
        }
        // ESD mat, inset board, gold edge and board support feet.
        FilletBox { y: -2.3; dx: 96; dy: 2.6; dz: 49; radius: 3.6; paint: "#223847"; metal: 0; rough: .81 }
        WorkshopBoard {
            coupon: tray.coupon; lightRendering: tray.lightRendering
            solderColor: tray.coupon.infrared ? tray.irColor(tray.coupon.jointC) : "#D6DADD"
        }
        // ESD button and tether. It is not an electrical connection to A/B.
        Post { id: groundStud; x: -38; z: -11; y: 1.48; diameter: 7; dy: 1.5; paint: "#EAC174"; metal: .52; siteKey: "ground" }
        Post { x: -38; z: -11; y: 2.23; diameter: 5.9; dy: .21; paint: "#8C683E"; metal: .45 }
        Post { x: -38; z: -11; y: 2.4; diameter: 4.5; dy: .48; paint: "#CCD6DB"; metal: .64; rough: .21 }
        Post { id: studContact; objectName: "wkStudTop"; x: -38; z: -11; y: 2.649; diameter: 2.6; dy: .028; paint: "#74858F"; metal: .55 }
        Node {
            objectName: "wkStrap"
            visible: tray.coupon.grounded
            Repeater3D {
                model: tray.coupon.grounded ? 1 : 0
                delegate: Cuff {
                    objectName: "wkWorn"
                    x: studContact.x; y: studContact.y + studContact.dy/2; z: studContact.z
                }
            }
        }
        // Copper runway from J1 to B (43 mm), with two independent probe points.
        Post { id: testA; objectName: "wkPadA"; x: -37; y: .88; z: 13; diameter: 6; dy: .26; paint: "#F3C27B"; metal: .51; rough: .28; siteKey: "a" }
        Post { id: testB; objectName: "wkPadB"; x: 35; y: .88; z: 13; diameter: 6; dy: .26; paint: "#F3C27B"; metal: .51; rough: .28; siteKey: "b" }
        Block { x: 13.5; z: 13; y: .7675; dx: 43; dy: .035; dz: 2; paint: "#D98B57"; metal: .57; rough: .36 }
        // No seated mesh buffers when neither probe is on the board.
        Repeater3D {
            model: tray.coupon.probeCount
            delegate: Probe {
                required property int index
                readonly property var pad: index === 0 ? testA : testB
                objectName: index === 0 ? "wkProbeA" : "wkProbeB"
                handle: index === 0 ? "#F04B4C" : "#191C24"
                eulerRotation.z: index === 0 ? 16 : -16
                x: pad.x + seatX; z: pad.z; y: pad.y + pad.dy/2 + seatY
            }
        }
        // Cable anchor at x=-35; after trimming, the copper end lies at x=-11.
        Post {
            id: jacket
            objectName: "wkJacket"; siteKey: "wire"
            // Keep the conductor axis fixed over the J1 pad. Moving
            // down after trimming let the closed edge occupy the pad.
            x: -35 + dy / 2; y: 2.32; z: 13
            diameter: 2.6; dy: tray.coupon.lengthMm - tray.coupon.bareMm
            eulerRotation.z: 90; paint: "#C9372E"; metal: .01; rough: .48; coat: .12
        }
        Post {
            objectName: "wkConductor"
            x: -35 + dy / 2; y: jacket.y; z: 13
            diameter: .644; dy: tray.coupon.lengthMm
            eulerRotation.z: 90; paint: "#EAA36B"; metal: .57; rough: .29
        }
        Post { x: -35.65; z: 13; y: 1.56; diameter: 2; dy: 1.3; paint: "#C4CBD1"; metal: .61 }
        Post { x: -35.30; z: 13; y: jacket.y; diameter: 1.73; dy: .85; eulerRotation.z: 90; paint: "#E3DECC"; metal: .57 }
        FilletBox { x: -10.8; y: .775; z: 4; dx: 12; dy: .05; dz: 3.3; radius: .64; paint: "#243B40"; metal: 0 }
        Node {
            id: barrel
            objectName: "wkBarrel"
            x: -13.5; y: jacket.y; z: tray.coupon.crimped ? 13 : 4
            Turned {
                id: ferrule
                objectName: "wkSleeve"
                readonly property real diameter: tray.coupon.crimped ? 1.25 : 2.6
                readonly property real bore: tray.coupon.crimped ? .322 : .98
                readonly property real r: diameter/2
                stations: [[-2.5,bore],[-2.5,r-.08],[-2.42,r],[2.42,r],[2.5,r-.08],[2.5,bore],[-2.5,bore]]
                eulerRotation.z: 90; paint: "#E9AA5F"; metal: .55; rough: .27
            }
            // Rolled seam and two compression impressions track the sleeve.
            // The two ends of the seam stop at either side of
            // the die. A raised strip through it would penetrate it.
            Repeater3D {
                model: tray.coupon.crimped ? [-1,1] : [0]
                delegate: Block {
                    required property int modelData
                    x: modelData*1.7; y: ferrule.diameter/2
                    dx: modelData ? 1.37 : 4.77; dy: .025; dz: .095
                    paint: "#704727"; metal: .48
                }
            }
            Repeater3D {
                model: [-1,1]
                delegate: Post {
                    required property int modelData
                    x: modelData * (tray.coupon.crimped ? 1.26 : 2.32)
                    eulerRotation.z: 90
                    diameter: ferrule.diameter + .057; dy: tray.coupon.crimped ? .38 : .16
                    paint: tray.coupon.crimped ? "#B37B43" : "#F5D38D"; metal: .61; rough: .2
                }
            }
            Block { x: 2.95; y: 1.53 - jacket.y; dx: 1.48; dy: .44; dz: 1.13; eulerRotation.z: -44; paint: "#E8B473"; metal: .52 }
            FilletBox { x: 4.9; y: 1.1 - jacket.y; dx: 4.5; dy: .3; dz: 1.7; radius: .37; paint: "#F0C67C"; metal: .54; rough: .29 }
        }
        Post {
            id: jointPad
            objectName: "wkContactJ1"
            x: -8; y: .85; z: 13; diameter: 6; dy: .2; siteKey: "joint"
            sampleIR: tray.coupon.infrared
            paint: sampleIR ? tray.irColor(tray.coupon.jointC) : "#F4C36D"
            metal: tray.coupon.infrared ? 0 : .49; rough: .29
        }
        // The curved J1 meniscus lives in WorkshopBoard; this pad alone owns the pick.
        Flux { x: -8; z: 13; mask: 1 }
        // The narrow tool well stands outside the service lid.
        Block {
            id: bath; siteKey: "wash"; x: 22; z: 4.5; y: 1; dx: 12; dy: .48; dz: 4
            paint: "#51B5CA"; metal: .14
        }
        Repeater3D {
            model: 6
            delegate: Post {
                required property int index
                x: 17.5 + 1.8 * index; z: 4.5 + .5 * Math.cos(index * 3.14); y: 1.28
                diameter: 1.1; dy: .12; paint: "#CCF9FF"
            }
        }
        Block {
            objectName: "wkBathWave"; x: 0; y: 3; z: 0; dx: 90; dy: .5; dz: 44
            visible: wash.running && tray.site === "wash"; paint: "#786FDFF5"; metal: 0
        }
        // A 2 × 3 ISP header and a distinct AVR package. Readback is shown
        // in the panel; the green indicator is bound to verified memory only.
        // The formed leads and tapered stakes are batched on WorkshopBoard.
        Block { id: header; x: -26; z: -9; y: 1.65; dx: 6; dy: 1.8; dz: 9; siteKey: "isp"; paint: "#192027"; metal: .03; rough: .61 }
        Repeater3D {
            model: 3
            delegate: FilletBox {
                required property int index
                x: -26; y: 2.62; z: -11.54 + index*2.54; dx: 5.34; dy: .2; dz: 2.4
                radius: .37; paint: "#34393E"; metal: 0
            }
        }
        FilletBox { x: -15; y: 2.25; z: -9; dx: 7; dy: 2.38; dz: 13; radius: .46; paint: "#1A1F23"; metal: .04; rough: .68 }
        FilletBox { x: -15; y: 3.45; z: -9; dx: 6.65; dy: .2; dz: 12.65; radius: .44; paint: "#303436"; metal: .04; rough: .58 }
        Post { x: -17; y: 3.56; z: -13; diameter: 1.15; dy: .05; paint: "#BBC0BC"; metal: .06 }
        Post { x: -20; y: .94; z: -.4; diameter: 2.56; dy: .38; paint: "#DFDEC9"; metal: .1 }
        Block {
            objectName: "wkWriteLamp"; x: -20; y: 1.19; z: -.4; dx: 2.1; dy: 1.66; dz: 2.1
            source: "#Sphere"; paint: tray.coupon.verified ? "#55F3BA" : "#35564B"
            metal: 0; rough: .18; coat: .53; emission: tray.coupon.verified ? "#31925E" : "#000000"
        }
        // The 16 truncated balls touch the copper land and substrate, not
        // the PCB mask. Reuse one indexed surface per state in every socket.
        Node {
            id: array
            x: 5; z: -9
            readonly property real landY: .785
            readonly property real height: tray.coupon.reflowed ? 1.25 : 2.1
            readonly property real contactRadius: tray.coupon.reflowed ? .68 : .18
            ProceduralMesh {
                id: ballShape
                readonly property var result: {
                    const sides=tray.lightRendering ? 16 : 32, rows=tray.lightRendering ? 10 : 18
                    const h=array.height, foot=array.contactRadius
                    const da=2*Math.PI/sides
                    // Volume of a spheroid stopped at two equal circular
                    // contacts. Fit the polygonal frusta, not a smooth ideal
                    // sphere that would lose material on the lower LOD.
                    const target=Math.PI*2.1*(2*.95*.95+.18*.18)/3
                    function profile(radius) {
                        const theta=Math.acos(foot/radius), span=Math.sin(theta)
                        const rings=[]
                        let volume=0, last=0, previous=0
                        for (let k=0;k<=rows;++k) {
                            const a=theta*(2*k/rows-1)
                            const r=radius*Math.cos(a), y=h*(.5+.5*Math.sin(a)/span)
                            volume+=(y-last)*(r*r+previous*r+previous*previous)
                            rings.push([y,r])
                            previous=r; last=y
                        }
                        return {rings: rings, volume: volume*sides*Math.sin(da)/6}
                    }
                    let lo=foot, hi=1.45
                    for (let k=0;k<19;++k) {
                        const r=(lo+hi)*.5
                        if (profile(r).volume<target) lo=r
                        else hi=r
                    }
                    const radius=(lo+hi)*.5, rings=profile(radius).rings
                    const v=[], n=[], ix=[]
                    for (let j=0;j<=rows;++j) {
                        const y=rings[j][0], r=rings[j][1]
                        const slope=2*(radius*radius-foot*foot)*(2*y/h-1)/(r*h)
                        for (let k=0;k<sides;++k) {
                            const c=Math.cos(k*da), s=Math.sin(k*da)
                            v.push(Qt.vector3d(r*c,y,r*s))
                            n.push(Qt.vector3d(c,slope,s).normalized())
                            if (j>0) {
                                const base=(j-1)*sides, a=base+k, b=base+(k+1)%sides
                                ix.push(a,a+sides,b,b,a+sides,b+sides)
                            }
                        }
                    }
                    for (const upper of [false,true]) {
                        const start=v.length, y=upper ? h : 0, normal=Qt.vector3d(0,upper ? 1 : -1,0)
                        v.push(Qt.vector3d(0,y,0)); n.push(normal)
                        for (let k=0;k<sides;++k) {
                            v.push(Qt.vector3d(foot*Math.cos(k*da),y,foot*Math.sin(k*da))); n.push(normal)
                            const a=start+1+k, b=start+1+(k+1)%sides
                            if (upper) ix.push(start,b,a)
                            else ix.push(start,a,b)
                        }
                    }
                    return {v,n,ix}
                }
                primitiveMode: ProceduralMesh.Triangles
                positions: result.v; normals: result.n; indexes: result.ix
            }
            Repeater3D {
                model: 16
                delegate: Body {
                    required property int index
                    objectName: "wkBall" + index
                    x: ((index % 4) - 1.5) * 3; z: (Math.floor(index / 4) - 1.5) * 3
                    y: array.landY
                    geometry: ballShape
                    paint: "#CED1CA"; metal: .67; rough: .25
                }
            }
            FilletBox {
                objectName: "wkBgaSubstrate"
                y: array.landY + array.height + .14
                dx: 13.35; dy: .28; dz: 13.35; radius: .28; paint: "#155449"; metal: .08
            }
            FilletBox {
                id: chip; objectName: "wkBga"; siteKey: "bga"
                y: array.landY + array.height + .28 + .9; dx: 12.52; dy: 1.8; dz: 12.52; radius: .38
                sampleIR: tray.coupon.infrared && tray.coupon.seesBga
                paint: sampleIR ? tray.irColor(tray.coupon.bgaC) : "#282B2F"
                metal: .06; rough: .59
            }
            Post { x: -5; z: -5; y: chip.y + .92; diameter: 1.08; dy: .055; paint: "#D5D3BF"; metal: .08 }
            Flux { z: 5; mask: 4 }
        }
        // R1 moves as a unit. Tin end caps rest at 1.04 mm on the
        // two R1 lands, or at .75 mm in the detached part outline.
        Block { id: smdFoot; x: 25; y: .8; z: -9; dx: 11; dy: .09; dz: 5; siteKey: "smd"; paint: "#194D42"; metal: .03 }
        Repeater3D {
            model: [-1,1]
            delegate: Node {
                id: pad
                required property int modelData
                x: 25 + 4 * modelData; z: -9
                FilletBox { y: .94; dx: 3; dy: .2; dz: 4.5; radius: .3; paint: "#ECC078"; metal: .55 }
                Dome {
                    x: .39*pad.modelData; y: 1.046; dx: 1.66; dy: .79; dz: 3.65
                    paint: "#B7C0C3"; metal: .66; rough: .23
                    visible: tray.coupon.smdInstalled
                }
            }
        }
        Node {
            id: resistor
            objectName: "wkSmd"; x: tray.coupon.smdInstalled ? 25 : 35
            y: tray.coupon.smdInstalled ? 1.84 : 1.55; z: tray.coupon.smdInstalled ? -9 : 4
            FilletBox { dx: 7.82; dy: 1.23; dz: 3.5; radius: .22; paint: "#DBDDD2"; metal: 0; rough: .56 }
            FilletBox {
                objectName: "wkR1Film"; y: .67; dx: 5.86; dy: .24; dz: 3.48; radius: .23
                sampleIR: tray.coupon.infrared && tray.coupon.seesR1
                paint: sampleIR ? tray.irColor(tray.coupon.smdC) : "#222429"
                metal: .02; rough: .6
            }
            FilletBox { x: -3.6; dx: 1.6; dy: 1.6; dz: 3.62; radius: .17; paint: "#D9DDDE"; metal: .63; rough: .32 }
            FilletBox { x: 3.6; dx: 1.6; dy: 1.6; dz: 3.62; radius: .17; paint: "#D9DDDE"; metal: .63; rough: .32 }
        }
        Flux { x: 25; z: -8; mask: 2 }
        Node {
            objectName: "wkCover"; x: 5; y: 6; z: -9
            visible: tray.coupon.fastened || tray.screwDepth > 0
            // Ribbed lid: genuine open slots rather than black painted bars.
            Repeater3D {
                model: [-1,1]
                delegate: FilletBox {
                    required property int modelData
                    z: 7.25*modelData; dx: 72; dy: 1.2; dz: 4.5; radius: .6
                    paint: "#647988"; metal: .56; rough: .38
                }
            }
            FilletBox { x: -30.95; dx: 10.1; dy: 1.2; dz: 10.4; paint: "#647988"; metal: .56 }
            FastenerSurface {
                objectName: "wkLidBore"; plate: true
                x: 32; z: -3; paint: "#647988"; metal: .56; rough: .38
            }
            Repeater3D {
                model: 12
                delegate: FilletBox {
                    required property int index
                    x: -23.15 + 3.7 * index; dx: 1.9; dy: 1.2; dz: 10.53; radius: .49
                    paint: "#647988"; metal: .56; rough: .38
                }
            }
        }
        Turned {
            x: 37; z: -12
            stations: [[.75,3.46],[1.06,3.46],[1.22,3.2],[5.12,3.2],[5.4,2.94],[5.4,1.36],[.75,1.36]]
            paint: "#A4B0B9"; metal: .62
        }
        Node {
            id: fastener
            x: 37; y: 10.2 - 2.95*tray.screwDepth; z: -12
            // Right-handed thread: one turn per axial pitch. No rotation
            // is inferred from elapsed time or the display frame rate.
            eulerRotation.y: -360 * 2.95 * tray.screwDepth / threadPitch.pitchMm
            Post { y: -3; diameter: 2.28; dy: 5; paint: "#ABB5B9"; metal: .66 }
            Helix {
                id: threadPitch
                objectName: "wkThread"
                y: -5.34; lengthMm: 4.48; windingRadius: 1.12; wireRadius: .16; turns: 8
                thread: true; paint: "#C7CDD2"; metal: .73; rough: .23
            }
            FastenerSurface {
                id: screwHead; objectName: "wkScrew"; siteKey: "screw"
                paint: "#DFE3E6"; metal: .69; rough: .28
            }
        }
        Post {
            id: guide; objectName: "wkWireGuide"
            visible: tray.site === "wire" && !tray.closedWireView; siteKey: "wire"
            x: tray.coupon.key === "tool_flush_cutter" ? -11 : tray.coupon.key === "tool_wire_stripper" ? -16 : -13.5
            y: jacket.y; z: 13; eulerRotation.z: 90; diameter: 3; dy: 1; paint: "#53F6DF"
        }
        // Local tool heads. Only the active assembly is allocated. These
        // non-pickable models leave the coupon's own hit targets unobstructed.
        Node {
            id: head
            property real stroke: 0
            position: tray.site === "wash" ? Qt.vector3d(0,0,0) : tray.aim
            visible: !tray.coupon.zoom && !tray.coupon.infrared
            SequentialAnimation {
                id: press
                NumberAnimation { target: head; property: "stroke"; to: 1; duration: 155; easing.type: Easing.InOutCubic }
                PauseAnimation { duration: 42 }
                NumberAnimation {
                    target: tray; property: "screwDepth"; to: tray.coupon.fastened ? 1 : 0
                    duration: tray.site === "screw" ? 680 : 0
                    easing.type: Easing.InOutCubic
                }
                NumberAnimation { target: head; property: "stroke"; to: 0; duration: 185; easing.type: Easing.InOutCubic }
            }
            // One delegate at a time. Repeater3D keeps Qt 6.8 bound inline
            // components in their lexical context, unlike Loader3D here.
            Repeater3D {
                model: tray.tool === "tool_esd_kit" && !tray.coupon.grounded ? 1 : 0
                delegate: Cuff {
                    objectName: "wkHead_tool_esd_kit"
                    y: 6.8
                    visible: !tray.coupon.grounded
                }
            }
            Repeater3D {
                model: tray.tool === "tool_flush_cutter" ? 1 : 0
                delegate: Pliers { objectName: "wkHead_tool_flush_cutter"; pattern: "shear" }
            }
            Repeater3D {
                model: tray.tool === "tool_wire_stripper" ? 1 : 0
                delegate: Pliers { objectName: "wkHead_tool_wire_stripper"; pattern: "strip" }
            }
            Repeater3D {
                model: tray.tool === "tool_crimper" ? 1 : 0
                delegate: Pliers { objectName: "wkHead_tool_crimper"; pattern: "die" }
            }
            Repeater3D {
                model: tray.tool === "tool_soldering_iron" ? 1 : 0
                delegate: SolderPencil { objectName: "wkHead_tool_soldering_iron"; pump: false }
            }
            Repeater3D {
                model: tray.tool === "tool_continuity_probe" ? 1 : 0
                delegate: Probe {
                    objectName: "wkHead_tool_continuity_probe"
                    visible: tray.coupon.probeCount < 2
                    handle: tray.site === "a" ? "#F04B4C" : "#191C24"
                    eulerRotation.z: tray.site === "a" ? 16 : -16
                    y: 5.2
                }
            }
            Repeater3D {
                model: tray.tool === "tool_microscope" ? 1 : 0
                delegate: StereoScope { objectName: "wkHead_tool_microscope" }
            }
            Repeater3D {
                model: tray.tool === "tool_thermal_cam" ? 1 : 0
                delegate: Infrared { objectName: "wkHead_tool_thermal_cam" }
            }
            Repeater3D {
                model: tray.tool === "tool_desolder_pump" ? 1 : 0
                delegate: SolderPencil { objectName: "wkHead_tool_desolder_pump"; pump: true }
            }
            Repeater3D {
                model: tray.tool === "tool_hot_air" ? 1 : 0
                delegate: HotAir { objectName: "wkHead_tool_hot_air" }
            }
            Repeater3D {
                model: tray.tool === "tool_bga_rework" ? 1 : 0
                delegate: Reflow { objectName: "wkHead_tool_bga_rework" }
            }
            Repeater3D {
                model: tray.tool === "tool_ultrasonic_cleaner" ? 1 : 0
                delegate: Tank { objectName: "wkHead_tool_ultrasonic_cleaner" }
            }
            Repeater3D {
                model: tray.tool === "tool_programmer" ? 1 : 0
                delegate: HeaderClip { objectName: "wkHead_tool_programmer" }
            }
            Repeater3D {
                model: tray.tool === "tool_screwdriver_kit" ? 1 : 0
                delegate: PrecisionDriver {
                    objectName: "wkHead_tool_screwdriver_kit"
                    lightRendering: tray.lightRendering
                    // Inspection lets the user verify engagement at rest
                    // without committing a turn or changing the cover.
                    readonly property real engaged: tray.inspection > 1 ? 1 : head.stroke
                    y: .14 + 4.9*(1-engaged)
                    rotation: Quaternion.fromAxesAndAngles(
                        Qt.vector3d(0,1,0), fastener.eulerRotation.y,
                        Qt.vector3d(0,0,1), 64*(1-engaged),
                        Qt.vector3d(1,0,0), 13*(1-engaged))
                }
            }
        }
    }
    NumberAnimation { id: wash; target: marker; property: "scale"; from: .8; to: 1; duration: 625 }
    Connections {
        target: tray.coupon
        function onZoomChanged() { tray.resetView() }
        function onInfraredChanged() { tray.resetView() }
        function onKeyChanged() {
            tray.wireActionDone = false
            tray.resetView()
            press.stop()
            wash.stop()
            head.stroke = 0
            tray.screwDepth = tray.coupon.fastened ? 1 : 0
            marker.scale = 1
        }
        function onOperationsChanged() {
            tray.wireActionDone = tray.site === "wire" && tray.coupon.operations > 0
            tray.closedWireView = false
            if (tray.coupon.operations === 0) return
            if (tray.site === "wash") wash.restart()
            else press.restart()
        }
    }
    MouseArea {
        id: orbitInput
        anchors.fill: parent
        property point start
        property real yaw0
        property real elevation0
        property bool dragged: false
        preventStealing: true
        cursorShape: pressed && dragged ? Qt.ClosedHandCursor : Qt.PointingHandCursor
        onPressed: mouse => {
            start = Qt.point(mouse.x, mouse.y)
            yaw0 = tray.yaw
            elevation0 = tray.elevation
            dragged = false
        }
        onPositionChanged: mouse => {
            if (!pressed) return
            const dx = mouse.x - start.x, dy = mouse.y - start.y
            if (!dragged && dx*dx + dy*dy < 36) return
            dragged = true
            if (tray.optical) return
            tray.yaw = (yaw0 - dx*.44) % 360
            tray.elevation = Math.max(tray.underBga ? 6 : 18, Math.min(89, elevation0 + dy*.36))
        }
        onClicked: mouse => {
            if (!dragged) tray.hitSite(scene.pick(mouse.x, mouse.y).objectHit)
        }
        onWheel: event => {
            if (tray.optical) return
            const steps = event.angleDelta.y ? event.angleDelta.y/120 : event.pixelDelta.y/40
            tray.inspection = Math.max(tray.closedWireView ? 1.25 : 1, Math.min(4, tray.inspection * Math.pow(1.25, steps)))
        }
    }
    Rectangle {
        id: marker
        objectName: "wkMarker"
        readonly property point projectedPoint: tray.pixelFor(tray.aim)
        x: projectedPoint.x - width / 2
        y: projectedPoint.y - height / 2
        width: Math.max(26, Math.min(64, 7.4 * optics.horizontalMagnification)); height: width; radius: width / 2
        color: "transparent"; border.width: 2; border.color: "#85FFF0"
        visible: !tray.coupon.infrared && !tray.coupon.zoom && !tray.closedWireView
        Rectangle {
            // Leave the AWG22 conductor and the solder meniscus uncovered.
            readonly property bool roomLeft: marker.x >= width + 5
            readonly property bool preferLeft: tray.site === "wire" || tray.site === "joint"
            x: roomLeft && (preferLeft || marker.x+marker.width+width+4 >= tray.width) ? -width-3 : marker.width+3
            anchors.verticalCenter: parent.verticalCenter
            width: label.implicitWidth + 10; height: 21; radius: 4; color: "#DB102738"
            Label { id: label; anchors.centerIn: parent; text: tray.caption; font.pixelSize: 12; font.bold: true; color: "#A3FFF2" }
        }
    }
    // Each chip gets an unobscured label above its physical position.
    // At narrow sizes keep the live numbers in the panel instead.
    component Spot: Item {
        id: spot
        required property string tag
        required property real celsius
        required property bool exposed
        required property vector3d world
        readonly property point at: tray.pixelFor(world)
        readonly property color swatch: tray.irColor(celsius)
        readonly property bool compact: optics.horizontalMagnification < 5.8
        visible: tray.coupon.infrared && optics.horizontalMagnification >= 3.6
        x: at.x; y: at.y
        Rectangle {
            visible: spot.exposed
            x: -.75; y: -height
            width: 1.5; height: Math.max(13, 5*optics.horizontalMagnification)
            color: "#EDF2F5"
            Rectangle {
                anchors.horizontalCenter: parent.horizontalCenter; y: parent.height - 3
                width: 7; height: 7; radius: 4; color: spot.swatch; border.color: "#FFFFFF"
            }
        }
        Rectangle {
            x: -width/2; y: -height-Math.max(13, 5*optics.horizontalMagnification)
            width: spotLabel.implicitWidth + 13; height: spot.compact ? 20 : 23
            color: "#F10C1924"; border.color: spot.exposed ? spot.swatch : "#81909F"; radius: 5
            Label {
                id: spotLabel; anchors.centerIn: parent
                text: spot.tag + "  " + (!spot.exposed ? "—" : spot.compact
                    ? Math.round(spot.celsius) + "°" : tray.coupon.degrees(spot.celsius))
                color: spot.exposed ? "#F8FAFC" : "#B3BDC7"
                font.pixelSize: spot.compact ? 11 : 12; font.weight: Font.DemiBold
            }
        }
    }
    Spot { objectName: "wkIrJ1"; tag: "J1"; celsius: tray.coupon.jointC; exposed: true; world: jointPad.scenePosition }
    Spot { objectName: "wkIrBga"; tag: "BGA"; celsius: tray.coupon.bgaC; exposed: tray.coupon.seesBga; world: chip.scenePosition }
    Spot { objectName: "wkIrR1"; tag: "R1"; celsius: tray.coupon.smdC; exposed: tray.coupon.seesR1; world: resistor.scenePosition }
    Row {
        visible: tray.coupon.infrared
        anchors.left: parent.left; anchors.bottom: parent.bottom; anchors.margins: 8
        spacing: 7
        Label { text: "IR   ·   23 °C"; color: "#C7E5EE"; font.pixelSize: 12 }
        Rectangle {
            anchors.verticalCenter: parent.verticalCenter
            width: Math.min(154, tray.width*.35); height: 8; radius: 4
            gradient: Gradient {
                orientation: Gradient.Horizontal
                GradientStop { position: 0; color: tray.irColor(23) }
                GradientStop { position: 72/477; color: tray.irColor(95) }
                GradientStop { position: 144/477; color: tray.irColor(167) }
                GradientStop { position: 240/477; color: tray.irColor(263) }
                GradientStop { position: 320/477; color: tray.irColor(343) }
                GradientStop { position: 1; color: tray.irColor(500) }
            }
        }
        Label { text: "500 °C"; color: "#C7E5EE"; font.pixelSize: 12 }
    }
    Label {
        visible: !tray.coupon.infrared
        anchors.left: parent.left; anchors.bottom: parent.bottom; anchors.margins: 8
        color: "#C7E5EE"; font.pixelSize: 12
        text: tray.coupon.zoom ? "J1   /   3×" : "Clic: usar   ·   Arrastre: girar   ·   Rueda: acercar"
    }
}
