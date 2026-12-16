pragma ComponentBehavior: Bound
import QtQuick
import QtQuick3D
import QtQuick3D.Helpers

// A generic cruciform precision tool for the teaching coupon, not a branded
// replica. The tip sits at the local origin; the workshop controls its motion.
// Coordinates below are visual stations along a 125-unit reference silhouette.
Node {
    id: driver
    required property bool lightRendering
    readonly property real unit: 22 / 125
    scale: Qt.vector3d(unit, unit, unit)

    // One indexed surface per finish. The flute, detent cups, milling and cap
    // cutouts are recesses of the actual surface, not decals or loose circles.
    component Turned: Model {
        id: body
        required property var rings
        required property color finish
        property real metal: .66
        property real satin: .36
        property string pattern: ""
        property int divisions: pattern === "grip" ? (driver.lightRendering ? 40 : 80)
                                     : (driver.lightRendering ? 24 : 48)
        castsShadows: !driver.lightRendering
        receivesShadows: !driver.lightRendering
        pickable: false
        materials: PrincipledMaterial {
            // The dark grip loses the studio reflection in the lighter pass.
            baseColor: driver.lightRendering && body.pattern !== "bit"
                       ? Qt.lighter(body.finish, 1.62) : body.finish
            metalness: driver.lightRendering ? Math.min(.48, body.metal) : body.metal
            roughness: body.satin
        }
        geometry: ProceduralMesh {
            id: lathe
            readonly property var result: {
                const count = body.divisions, rows = body.rings
                const v = [], n = [], ix = []
                for (const row of rows) {
                    const y = row[0]
                    for (let i = 0; i < count; ++i) {
                        const a = 2 * Math.PI * i / count
                        let radius = row[1]
                        if (body.pattern === "bit") {
                            // Four tapered grinding channels disappear into the shank.
                            radius *= 1 - row[2] * Math.pow(Math.abs(Math.sin(2*a)), 1.35)
                        } else if (body.pattern === "grip") {
                            if ((y >= 44.6 && y <= 52.2) || (y >= 71.25 && y <= 78.25)) {
                                radius -= .65 * Math.pow((1 + Math.cos(10*a)) * .5, 4)
                            } else {
                                // Recesses are cut in three rows; smooth at the rim.
                                const dy = Math.min(Math.abs(y-56.5), Math.abs(y-61.5), Math.abs(y-66.5))
                                const arc = Math.acos(Math.max(-1, Math.min(1, Math.cos(8*a)))) * .594
                                const falloff = Math.max(0, 1 - (arc*arc + dy*dy) / 2.55)
                                radius -= .67 * falloff * falloff
                            }
                        } else if (body.pattern === "cap" && radius > 8) {
                            radius -= 1.1 * Math.pow(Math.abs(Math.sin(2*a)), 22)
                        }
                        v.push(Qt.vector3d(Math.cos(a) * radius, y, Math.sin(a) * radius))
                    }
                }
                for (let j = 0; j < rows.length; ++j) {
                    for (let i = 0; i < count; ++i) {
                        const index = j*count+i
                        const next = j*count+(i+1)%count
                        const prev = j*count+(i+count-1)%count
                        const up = v[Math.min(j+1, rows.length-1)*count + i]
                        const down = v[Math.max(0, j-1)*count + i]
                        n.push(up.minus(down).crossProduct(v[next].minus(v[prev])).normalized())
                        if (j+1 < rows.length)
                            ix.push(index,index+count,next, next,index+count,next+count)
                    }
                }
                return { vertices:v, normals:n, indices:ix }
            }
            primitiveMode: ProceduralMesh.Triangles
            positions: result.vertices
            normals: result.normals
            indexes: result.indices
        }
    }
    Turned {
        objectName: "driverCrossPoint"
        pattern: "bit"
        finish: "#C5C8CD"; metal: .82; satin: .26
        // Working dimensions in the same millimetres as the teaching
        // screw. Preserve the shortened handle, not its old 0.196 mm tip.
        rings: [[0,.001,0],[0,.21,.64],[.45,.83,.64],[.51,.90,.64],
                [.63,.96,.64],[.86,.84,.59],[1.39,.54,.24],[1.74,.49,0],
                [3.4,.47,0],[4.2,.44,0],[4.8,.38,0],[5.39,.316,0]]
                .map(row => [row[0]/driver.unit,row[1]/driver.unit,row[2]])
    }
    Turned {
        finish: "#575E6C"; satin: .32
        rings: [[30.17,1.7],[30.25,2.60],[30.52,3.06],[30.85,3.06],[43.95,3.06],[44.25,3.0]]
    }
    Turned {
        objectName: "driverRecessedGrip"
        pattern: "grip"
        finish: "#494E59"; satin: .39
        rings: {
            const rows = [[44.2,3],[44.25,4.24],[44.76,4.97],[45.6,5.69],[46,5.69],
                          [51.55,5.69],[51.8,5.64],[52.2,5.15],[52.66,4.75],[53.1,4.75]]
            const steps = driver.lightRendering ? 20 : 40
            for (let i=0; i<=steps; ++i) rows.push([54 + 15*i/steps,4.75])
            return rows.concat([[70.5,4.75],[71.25,5.35],[71.67,5.69],[72,5.69],
                                [77.3,5.69],[77.65,5.59],[78.25,5.1],[78.6,3.73]])
        }
    }
    Turned {
        finish: "#565C68"; satin: .34
        rings: [[78.58,3.73],[78.93,3.74],[83.93,3.74],[84.43,3.54],[84.45,2.845],
                [84.86,2.845],[116.8,2.845],[117.3,3.22],[117.5,4.1]]
    }
    Turned {
        finish: "#2F343F"; metal: .41; satin: .46
        rings: [[116.82,2.83],[116.95,4.04],[117.1,4.31],[117.24,4.31],[117.31,6.3],[117.46,6.3]]
    }
    Turned {
        objectName: "driverSwivelCap"
        pattern: "cap"
        finish: "#555B69"; satin: .29
        rings: [[117.2,4],[117.25,7.42],[117.44,8.57],[117.75,9.17],[118.2,9.57],[118.7,9.57],
                [123.84,9.57],[124.25,9.40],[124.94,8.89],[125,7.8],[125,.002]]
    }
    // Flush cross-head pin passing through the upper ferrule.
    Model {
        source: "#Cylinder"; y: 81.25; eulerRotation.x: 90
        scale: Qt.vector3d(.016, .075, .016)
        pickable: false; castsShadows: false
        materials: PrincipledMaterial { baseColor: "#222632"; metalness: .43; roughness: .31 }
    }
}
