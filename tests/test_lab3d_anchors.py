"""Validate mechanical contact points against the exported GLB, without Blender."""
from pathlib import Path
import json
import math
import struct
import sys

assets = Path(sys.argv[1]) if len(sys.argv) == 2 else Path(__file__).resolve().parents[1] / "blender" / "assets"
m = json.loads((assets / "scene_manifest.json").read_text(encoding="utf-8"))
with (assets / "lab_scene.glb").open("rb") as f:
    header = f.read(20)
    assert header[:4] == b"glTF" and header[16:20] == b"JSON"
    model = json.loads(f.read(struct.unpack_from("<I", header, 12)[0]))
nodes = model["nodes"]
names = {n["name"]: i for i, n in enumerate(nodes)}
parents = {i: p for p, node in enumerate(nodes) for i in node.get("children", [])}

def world(name):
    i = names[name]
    pt = (0.,0.,0.)
    while True:
        n = nodes[i]
        assert "matrix" not in n
        x,y,z,w = n.get("rotation", (0.,0.,0.,1.))
        a,b,c = [p*k for p,k in zip(pt,n.get("scale",(1,1,1)))]
        tx,ty,tz = 2*(y*c-z*b), 2*(z*a-x*c), 2*(x*b-y*a)
        rot = (a+w*tx+y*tz-z*ty, b+w*ty+z*tx-x*tz, c+w*tz+x*ty-y*tx)
        pt = tuple(p+t for p,t in zip(rot,n.get("translation",(0,0,0))))
        if i not in parents:
            return pt
        i = parents[i]

anchors = {k:world(n) for k,n in {
    "GPE_CH1_POS":"GPE_J_CH1P_m", "GPE_CH1_NEG":"GPE_J_CH1N_m", "GPE_GND":"GPE_J_GND_m",
    "GPE_CH2_POS":"GPE_J_CH2P_m", "GPE_CH2_NEG":"GPE_J_CH2N_m",
    "GDM_COM":"GDM_J_COM_in", "GDM_MA":"GDM_J_MA_in"}.items()}
# The V socket was exported separately; its central insert is 3.4 mm in front of its root.
jack = next(c for c in m["controls"] if c["id"] == "GDM_JACK_V")
q = m["screens"]["dmm"]["quat"]
w,x,y,z = q
normal = [2*(x*z+w*y),2*(y*z-w*x),1-2*(x*x+y*y)]
anchors["GDM_HI"] = [c+.0034*n for c,n in zip(jack["pos"],normal)]
errors = {k: math.dist(m["terminals"][k], v)*1000 for k,v in anchors.items()}
for k, distance in errors.items():
    print(f"{k}: {distance:.4f} mm")
assert max(errors.values()) < .15, "A probe plug is not located at its socket"
assert len(m["breadboard"]["rail_ys"]) == 8
print("PASS: 8 sockets and 8 rail coordinates")


# Independent mesh oracle. Each of the octagonal discs in PB_HOYOS has
# 8 incident triangles at the centre and 2 at each point on its rim.
from collections import Counter
data=(assets / "lab_scene.glb").read_bytes()
bin_start=28 + struct.unpack_from("<I",header,12)[0]
assert data[bin_start-4:bin_start] == b"BIN\x00"
def accessor(i,fmt):
    info = model["accessors"][i]
    view = model["bufferViews"][info["bufferView"]]
    pos = bin_start + view.get("byteOffset",0) + info.get("byteOffset",0)
    stride = view.get("byteStride",struct.calcsize(fmt))
    return [struct.unpack_from(fmt,data,pos+stride*k) for k in range(info["count"])]
holes = model["meshes"][nodes[names["PB_HOYOS"]]["mesh"]]["primitives"][0]
xyz = accessor(holes["attributes"]["POSITION"],"<fff")
index_format={5121:"<B",5123:"<H",5125:"<I"}[model["accessors"][holes["indices"]]["componentType"]]
hits = Counter(i for i, in accessor(holes["indices"],index_format))
def micron(xyz):
    return tuple(round(c*1e6) for c in xyz)
centres = {micron(xyz[i]) for i,n in hits.items() if n==8}
bb = m["breadboard"]
lanes = list(bb["rail_ys"])
for strip in bb["strip_ys"]:
    for origin in (-.0125,.0045):
        lanes.extend(strip+origin+i*bb["pitch"] for i in range(5))
target = {micron((bb["row0_x"]+i*bb["pitch"],bb["top_z"],-y)) for y in lanes for i in range(63)}
assert len(centres)==1764 and centres==target, f"missing {len(target-centres)}, extra {len(centres-target)}"
print(f"PASS: {len(centres)} distinct GLB aperture centres match both strips and 8 rails at 1 micrometre precision")

# The sleeves are real openings and the pick point is the top of the
# insulating collar, not its centre. Validate the three sockets independently.
for number, color in enumerate(("VERDE", "AZUL", "AMARILLO")):
    ring = "BP_" + color + "_base"
    core = "BP_" + color + "_core"
    tip = list(world(ring))
    tip[1] += .010
    assert math.dist(tip, m["terminals"][f"BP:{number}"]) < .00005
    for name in (ring,core):
        parts=model["meshes"][nodes[names[name]]["mesh"]]["primitives"]
        assert len(parts)==(1 if name==ring else 2)
        pts=accessor(parts[0]["attributes"]["POSITION"],"<fff")
        assert min(math.hypot(x,z) for x,_,z in pts)>.0030, "socket is capped"
    liner=accessor(parts[1]["attributes"]["POSITION"],"<fff")
    assert max(y for x,y,z in liner)-min(y for x,y,z in liner)>.010
    assert min(y for x,y,z in liner if math.hypot(x,z)<.001)<-.007
    assert max(y for x,y,z in liner if math.hypot(x,z)<.001)<-.007
print("PASS: 3 hollow BP posts, anchors on collars and recessed liners")
