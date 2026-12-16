"""Validate mechanical contact points against the exported GLB, without Blender."""
from pathlib import Path
import json
import math
import struct
import sys

assets = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parents[1] / "blender" / "assets"
# A candidate can be tested before atomic deployment; retain the legacy C3
# oracle only for explicit inspection of a previous, nonproduction scene.
scene = Path(sys.argv[2]) if len(sys.argv) > 2 else assets / "lab_scene.glb"
m = json.loads((assets / "scene_manifest.json").read_text(encoding="utf-8"))
with scene.open("rb") as f:
    header = f.read(20)
    assert header[:4] == b"glTF" and header[16:20] == b"JSON"
    model = json.loads(f.read(struct.unpack_from("<I", header, 12)[0]))
nodes = model["nodes"]
names = {n["name"]: i for i, n in enumerate(nodes)}
parents = {i: p for p, node in enumerate(nodes) for i in node.get("children", [])}

def transform(n,pt):
    assert "matrix" not in n
    x,y,z,w = n.get("rotation", (0.,0.,0.,1.))
    a,b,c = [p*k for p,k in zip(pt,n.get("scale",(1,1,1)))]
    tx,ty,tz = 2*(y*c-z*b), 2*(z*a-x*c), 2*(x*b-y*a)
    rot = (a+w*tx+y*tz-z*ty, b+w*ty+z*tx-x*tz, c+w*tz+x*ty-y*tx)
    return tuple(p+t for p,t in zip(rot,n.get("translation",(0,0,0))))

def world(name,pt=(0.,0.,0.)):
    i = names[name]
    while True:
        n = nodes[i]
        pt=transform(n,pt)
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


# Independent mesh oracle for the deployed binary, not the generating arrays.
from bisect import bisect_left, bisect_right
from collections import Counter
data=scene.read_bytes()
bin_start=28 + struct.unpack_from("<I",header,12)[0]
assert data[bin_start-4:bin_start] == b"BIN\x00"
def accessor(i,fmt,doc=model,buf=data,base=bin_start):
    info = doc["accessors"][i]
    view = doc["bufferViews"][info["bufferView"]]
    pos = base + view.get("byteOffset",0) + info.get("byteOffset",0)
    stride = view.get("byteStride",struct.calcsize(fmt))
    return [struct.unpack_from(fmt,buf,pos+stride*k) for k in range(info["count"])]
def indexed(primitive):
    ix = primitive["indices"]
    fmt = {5121:"<B",5123:"<H",5125:"<I"}[model["accessors"][ix]["componentType"]]
    return [i for i, in accessor(ix,fmt)]

def micron(xyz):
    return tuple(round(c*1e6) for c in xyz)

def check_board(target):
    # Work in integer micrometres, welding only the split normals/UV seams.
    # For every socket cast one axial ray and four just inside the throat.
    xs = sorted({x for x,y,z in target})
    zs = sorted({z for x,y,z in target})
    top, = {y for x,y,z in target}
    bottom = top-4200
    # Largest circular axial lead rendered by LabBridge (1N4004): 400 um.
    # The four corners enclose that section, not just the 350 um capacitor.
    radius = 400
    ray_offsets = ((0,0), *((x*radius,z*radius) for x in (-1,1) for z in (-1,1)))
    expected_hits = {(x+dx,z+dz) for x,y,z in target for dx,dz in ray_offsets}
    hits, directed = set(), Counter()
    ring_vertices = set()
    assert "PB_POLVO_HOYOS" not in names
    for name in ("PB_CUERPO","PB_HOYOS"):
        assert parents[names[name]] == names["PROTOBOARD"]
        node = nodes[names[name]]
        for prim in model["meshes"][node["mesh"]]["primitives"]:
            pts = [micron(transform(node,p)) for p in accessor(prim["attributes"]["POSITION"],"<fff")]
            normals = accessor(prim["attributes"]["NORMAL"],"<fff")
            idx = indexed(prim)
            assert 0 == min(idx) and max(idx) < len(pts) == len(normals) < 65536
            assert not len(idx)%3 and set(idx) == set(range(len(pts)))
            if name == "PB_CUERPO":
                uv = accessor(prim["attributes"]["TEXCOORD_0"],"<ff")
                assert all(math.dist(tex,((x+78000)/172000,(z+54000)/108000)) < 1.e-5
                           for (x,y,z), tex in zip(pts,uv) if y == top-100)
            else:
                ring_vertices.update(pts)
            for start in range(0,len(idx),3):
                ids = idx[start:start+3]
                a,b,c = (pts[i] for i in ids)
                directed.update(((a,b),(b,c),(c,a)))
                u,v,w = (r-s for r,s in zip(b,a))
                j,k,l = (r-s for r,s in zip(c,a))
                cross = (v*l-w*k, w*j-u*l, u*k-v*j)
                assert any(cross), ("collapsed face",name,a,b,c)
                if name == "PB_HOYOS":
                    for i in ids:
                        assert abs(math.hypot(*normals[i])-1) < 1.e-5
                        assert sum(n*t for n,t in zip(normals[i],cross)) > 0, ("normal",a,b,c)
                if not cross[1] or max(a[1],b[1],c[1]) < bottom:
                    continue  # vertical walls or the underside
                x0,x1 = min(a[0],b[0],c[0])-radius, max(a[0],b[0],c[0])+radius
                z0,z1 = min(a[2],b[2],c[2])-radius, max(a[2],b[2],c[2])+radius
                for x in xs[bisect_left(xs,x0):bisect_right(xs,x1)]:
                    for z in zs[bisect_left(zs,z0):bisect_right(zs,z1)]:
                        for dx,dz in ray_offsets:
                            px,pz = x+dx,z+dz
                            # Barycentric test in the XZ projection; include
                            # triangles whose edge runs through the central ray.
                            q,r = px-a[0],pz-a[2]
                            d,e,f = -cross[1],q*l-r*j,u*r-w*q
                            if min(e,f,d-e-f) >= 0 or max(e,f,d-e-f) <= 0:
                                assert a[1] == b[1] == c[1] == bottom and cross[1] > 0, (
                                    "obstruction before floor", name, px,pz,a,b,c)
                                hits.add((px,pz))
    assert hits == expected_hits, ("missing socket floors", len(expected_hits - hits))
    assert all(n == 1 and directed[b,a] == 1 for (a,b),n in directed.items()), "open or reversed seam"
    radii = ((800,top-100),(520,top),(414,top-190),(414,bottom))
    assert ring_vertices == {(x+sx*half,h,z+sz*half) for x,_,z in target
                             for half,h in radii for sx in (-1,1) for sz in (-1,1)}
    print(f"PASS: {len(target)} blind sockets, {len(hits)} rays to floor (centre and +/-{radius} um), closed shell, UV and normals")

bb = m["breadboard"]
lanes = list(bb["rail_ys"])
for strip in bb["strip_ys"]:
    for origin in (-.0125,.0045):
        lanes.extend(strip+origin+i*bb["pitch"] for i in range(5))
target = {micron((bb["row0_x"]+i*bb["pitch"],bb["top_z"],-y)) for y in lanes for i in range(63)}
assert len(target) == 1764
holes = model["meshes"][nodes[names["PB_HOYOS"]]["mesh"]]["primitives"]
if len(sys.argv) == 4 and sys.argv[3] == "--legacy-discs":
    # Eight incident triangles at the centre, two at each vertex on the rim.
    fan, = holes
    xyz = accessor(fan["attributes"]["POSITION"],"<fff")
    centres = {micron(xyz[i]) for i,n in Counter(indexed(fan)).items() if n==8}
    assert centres == target, f"missing {len(target-centres)}, extra {len(centres-target)}"
    print(f"PASS: legacy only, {len(centres)} registered flat discs (not sockets)")
else:
    assert len(holes) == 2, "expected countersinks and recessed wells, not legacy discs"
    check_board(target)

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


# The raised front details must follow their own chassis and stay outside
# every live pixel. Inspect actual indexed triangles in each screen's frame.
def in_screen_frame(screen, xyz):
    w,x,y,z=screen["quat"]
    a,b,c=(u-v for u,v in zip(xyz,screen["pos"]))
    # Inverse unit quaternion, so a positive local Z is towards the viewer.
    u,v,k=2*(z*b-y*c),2*(x*c-z*a),2*(y*a-x*b)
    return a+w*u+z*v-y*k,b+w*v+x*k-z*u,c+w*k+y*u-x*v


for device,relief,owner in (("scope","GDS_FRONT_RELIEF","SCOPE_TILT"),
                            ("dmm","GDM_FRONT_RELIEF","GDM8341"),
                            ("psu","GPE_FRONT_RELIEF","GPE2323"),
                            ("hantek","HDG_FRONT_RELIEF","HANTEK_HDG3000B")):
    node=nodes[names[relief]]
    assert parents[names[relief]]==names[owner]
    screen=m["screens"][device]
    half=[s*.5 for s in screen["size"]]
    edges=set()
    for primitive in model["meshes"][node["mesh"]]["primitives"]:
        points=[in_screen_frame(screen,world(relief,p))
                for p in accessor(primitive["attributes"]["POSITION"],"<fff")]
        indices=primitive["indices"]
        fmt={5121:"<B",5123:"<H",5125:"<I"}[model["accessors"][indices]["componentType"]]
        keys=[k for k, in accessor(indices,fmt)]
        for i in range(0,len(keys),3):
            tri=[points[k] for k in keys[i:i+3]]
            # The seal's rounded corners have clearance even for these AABBs.
            assert any(all(s*p[d]>half[d] for p in tri) for d in range(2) for s in (-1,1)), (
                device, "front relief crosses active aperture", tri)
        for p in points:
            for d in range(2):
                if 0 < abs(p[d])-half[d]<.004 and abs(p[1-d])<half[1-d] and p[2]>.0002:
                    edges.add((d,p[d]>0))
    assert len(edges)==4, (device,"missing raised optical rim",edges)
print("PASS: 4 raised display surrounds; no front relief over live apertures")

# The Hantek jog wheel is a separate dynamic asset. Check actual rib crests,
# not material names, file length or the angle supplied by the controller.
wheel=next(c for c in m["controls"] if c["id"]=="HAN_KNOB_MAIN")
blob=(assets / wheel["glb"]).read_bytes()
n=struct.unpack_from("<I",blob,12)[0]
g=json.loads(blob[20:20+n])
crests=set()
for idx in g["scenes"][g["scene"]]["nodes"]:
    part=g["nodes"][idx]
    tx,ty,tz=part.get("translation",[0,0,0])
    assert "scale" not in part and "matrix" not in part
    for primitive in g["meshes"][part["mesh"]]["primitives"]:
        info=g["accessors"][primitive["attributes"]["POSITION"]]
        view=g["bufferViews"][info["bufferView"]]
        start=28+n+view.get("byteOffset",0)+info.get("byteOffset",0)
        for j in range(info["count"]):
            x,y,z=struct.unpack_from("<fff",blob,start+j*view.get("byteStride",12))
            if "rotation" in part:
                assert math.dist(part["rotation"],[math.sqrt(.5),0,0,math.sqrt(.5)])<1.e-6
                y,z=-z,y
            x,y,z=x+tx,y+ty,z+tz
            assert math.hypot(x,y)<.018614 and -.006502<z<.007522
            if z>.00751 and math.hypot(x,y)>.013:
                angle=math.atan2(y,x)%math.tau
                crests.add(int(angle*12/math.tau))
assert crests==set(range(12)), "Missing radial ribs"
print("PASS: 12 Hantek radial grip crests within the original dial envelope")


# Actual indexed key ink, not a file digest or a declaration from the generator.
# The same oracle covers fixed caps and manifest-driven ones. In particular the
# central GDM Auto key has its own frame: local Z is not always the panel normal.
def indexed(doc, buf, primitive):
    assert primitive.get("mode",4)==4
    base=28+struct.unpack_from("<I",buf,12)[0]
    xyz=accessor(primitive["attributes"]["POSITION"],"<fff",doc,buf,base)
    idx=primitive["indices"]
    fmt={5121:"<B",5123:"<H",5125:"<I"}[doc["accessors"][idx]["componentType"]]
    vertices=[xyz[i] for i, in accessor(idx,fmt,doc,buf,base)]
    assert vertices and len(vertices)%3==0
    return vertices


panels={}
for device,panel in (("scope","PANEL_DERECHO"),("dmm","GDM_FRONTAL"),("hantek","HK_FRONT")):
    plate=model["meshes"][nodes[names[panel]]["mesh"]]["primitives"][0]
    pts=[in_screen_frame(m["screens"][device],world(panel,p)) for p in indexed(model,data,plate)]
    panels[device]=[(min(row),max(row)) for row in zip(*pts)]


def check_ink(device,doc,buf,key,legend,project):
    name=legend["name"]
    def read(node):
        primitive,=doc["meshes"][node["mesh"]]["primitives"]
        material=doc["materials"][primitive["material"]]
        r,g,b,alpha=material["pbrMetallicRoughness"]["baseColorFactor"]
        assert alpha>.95, (name,"transparent key or label")
        return ([project(node,p) for p in indexed(doc,buf,primitive)],
                .2126*r+.7152*g+.0722*b)
    cap,background=read(key)
    glyph,foreground=read(legend)
    assert abs(foreground-background)>.22, (name,"ink indistinct from key")
    x,y,z=zip(*glyph)
    top=max(p[2] for p in cap)
    assert min(z)>top+.00002 and max(z)<top+.0009, (name,"buried or floating ink")
    for axis,ink in enumerate((x,y)):
        contour=[p[axis] for p in cap]
        assert min(contour)<min(ink)<max(ink)<max(contour), (name,"ink outside cap")
        left,right=panels[device][axis]
        assert left<min(ink)<max(ink)<right, (name,"key off the panel")
    assert 0<min(z)-panels[device][2][1]<.010, (name,"key behind or detached from face")
    # Test actual, front-facing area. A dot is the only sub-2-mm legend.
    area=0.
    for a,b,c in zip(glyph[::3],glyph[1::3],glyph[2::3]):
        area+=max(0.,(b[0]-a[0])*(c[1]-a[1])-(b[1]-a[1])*(c[0]-a[0]))*.5
    dot=name=="HK_LK_3_0"
    assert area>(.4 if dot else 1.)*1.e-6, (name,"no visible ink")
    assert max(y)-min(y)>(.001 if dot else .0022), (name,"undersized ink")


# Matching label and carrier names are a public contract of the exported
# chassis. Verify scene membership too: a detached GLB node is not rendered.
fixed={
    ("scope","SCOPE_TILT"):[("BTN_"+k,"BTN_"+k+"_lbl") for k in
        "BUS_B Display H_Left H_Right Help MATH PlayPause REF_R SaveRecall Search Select SetClear Utility Zoom".split()],
    ("dmm","GDM8341"):[("GDM_B2_"+k,"GDM_L2_"+k) for k in "1345"],
    ("hantek","HANTEK_HDG3000B"):(
        [("HK_BTN_"+k,"HK_L_"+k) for k in "PQ"]+
        [("HK_G_"+k,"HK_LG_"+k) for k in "Burst Mod Sweep Trigger Utility".split()]+
        [("HK_KEY_%d_%d"%divmod(i,3),"HK_LK_%d_%d"%divmod(i,3)) for i in range(12)])
}
roots=set(model["scenes"][model.get("scene",0)]["nodes"])
fixed_count=0
for (device,owner),pairs in fixed.items():
    assert names[owner] in roots, ("detached chassis",owner)
    for body,label in pairs:
        assert parents[names[body]]==parents[names[label]]==names[owner], (owner,body,label)
        check_ink(device,model,data,nodes[names[body]],nodes[names[label]],
                  lambda n,p: in_screen_frame(m["screens"][device],world(n["name"],p)))
        fixed_count+=1

# Include all labelled buttons; illuminated blanks and softkeys use the
# associated display or panel rather than text on the moving cap.
moving={
    ("scope","GDS_BTN_"):"ACQUIRE AUTOSET CH1 CH2 CURSOR DEFAULT FFT MEASURE RUNSTOP SINGLE TRIG_50 TRIG_FORCE TRIG_SLOPE",
    ("dmm","GDM_BTN_"):"2ND ACV AUTO DCV DIODE FREQ HOLD OHM REL",
    ("hantek","HAN_BTN_"):"LEFT LOAD RIGHT WAVE"
}
controls={c["id"]:c for c in m["controls"]}
assert len(controls)==len(m["controls"])
checked=set()
for (device,prefix),suffixes in moving.items():
    for suffix in suffixes.split():
        control=controls[prefix+suffix]
        assert control["device"]==device and control["kind"]=="button"
        path=(assets/control["glb"]).resolve()
        assert path.is_file() and path not in checked, (control["id"],"missing or duplicated control")
        checked.add(path)
        buf=path.read_bytes()
        doc=json.loads(buf[20:20+struct.unpack_from("<I",buf,12)[0]])
        live=[doc["nodes"][i] for i in doc["scenes"][doc.get("scene",0)]["nodes"]]
        ink=[node for node in live if "_lbl" in node["name"] or node["name"].startswith(("GDM_L","HK_L"))]
        assert len(ink)==1 and len(live)==2,(control["id"],"detached cap or ink")
        w,x,y,z=control["quat"]
        mount={"translation":control["pos"],"rotation":[x,y,z,w]}
        def mounted(node,p):
            return in_screen_frame(m["screens"][device],transform(mount,transform(node,p)))
        check_ink(device,doc,buf,next(n for n in live if n is not ink[0]),ink[0],mounted)
print(f"PASS: {fixed_count} chassis and {len(checked)} moving key legends: placement, ink height, contrast and orientation")

# GPE legends belong to the stationary panel above the switches. Measure indexed
# ink extent across both knob pairs, the tracking modes and output keys.
assert names["GPE2323"] in roots
relief=nodes[names["GPE_FRONT_RELIEF"]]
markings={model["materials"][p["material"]]["name"]:p for p in model["meshes"][relief["mesh"]]["primitives"]}
ink=indexed(model,data,markings["LAB_indigo"])
bed=indexed(model,data,markings["LAB_pale"])
front=max(p[2] for p in bed)
for x,y in ((31,146),(85,146),(31,120),(85,120),(58,132),(58,128),(58,110),(54,86),(84,86)):
    nearby=[p for p in ink if abs(p[0]*1000-x)<8 and abs(p[1]*1000-y)<1.9 and p[2]>front]
    assert nearby and max(p[1] for p in nearby)-min(p[1] for p in nearby)>.0018, (
        "missing or occluded GPE legend",x,y)
    assert max(p[0] for p in nearby)-min(p[0] for p in nearby)>.006, (
        "missing or occluded GPE legend",x,y)
print("PASS: GPE fixed panel ink above both knob pairs and control groups")
