"""Reprofile only the three BP sockets of an exported TEC scene (glTF 2).
Run after the Blender export: python tools/bench_posts.py blender/assets/lab_scene.glb
Check a copy first: same command followed by --out scene-with-posts.glb.
The rim, collars and recess follow TEC IMG_0090/0092. Dimensions are visual
estimates inside the existing envelope, not measured hardware dimensions.
"""
import argparse
import json
import math
import struct
from pathlib import Path

COLORS = ("VERDE", "AZUL", "AMARILLO")
# (radius, axial station) in mm, relative to existing mesh origins.
BODY = [(4.18,-8.4),(7.6,-8.4),(8.15,-8.05),(8.15,-6.1),(7.7,-5.8),
        (6.9,-5.8),(6.9,-4.6),(8.1,-4.6),(8.5,-4.3),(8.5,-1.4),
        (8.1,-1.1),(8.1,-.7),(8.45,-.4),(8.45,2.45),(8.05,2.8),
        (8.05,3.12),(8.32,3.45),(8.32,9.27),(8.11,9.75),(7.75,10),
        (6.05,10),(5.77,9.74),(5.45,9.32),(4.16,7.15),(4.18,-8.4)]
RIM = [(4.15,-7.98),(4.15,5.1),(4.05,5.35),(3.77,5.5),(3.35,5.5),(3.17,5.25)]
LINER = [(3.17,5.25),(3.17,-7.9),(.02,-7.9)]


def turned(profile, steps=48):
    """Y-up glTF. Separate adjacent bands for sharp steps and smooth contours."""
    pos, normals, uv, idx = [], [], [], []
    for (r0,h0),(r1,h1) in zip(profile,profile[1:]):
        start = len(pos)//3
        length = math.hypot(h1-h0, r1-r0)
        n, up = (h1-h0)/length, (r0-r1)/length
        for i in range(steps):
            c, s = math.cos(math.tau*i/steps), math.sin(math.tau*i/steps)
            for r,h in ((r0,h0),(r1,h1)):
                pos.extend((r*c*.001,h*.001,r*s*.001))
                normals.extend((n*c,up,n*s))
                uv.extend((i/steps,(h+10)/20))
            a = start+2*i
            b = start+2*((i+1)%steps)
            idx.extend((a,a+1,b,b,a+1,b+1))
    assert min(idx)==0 and max(idx)+1==len(pos)//3==len(normals)//3==len(uv)//2
    return {"POSITION":pos,"NORMAL":normals,"TEXCOORD_0":uv,"indices":idx}


def update(data):
    magic,ver,size,n,tag = struct.unpack_from("<4sIII4s",data)
    assert magic == b"glTF" and ver == 2 and len(data)==size and tag==b"JSON"
    g = json.loads(data[20:20+n])
    m, tag = struct.unpack_from("<I4s",data,20+n)
    assert tag==b"BIN\0" and 28+n+m==len(data) and len(g["buffers"])==1
    old = memoryview(data)[28+n:]
    ac, views = g["accessors"],g["bufferViews"]
    nodes = {o["name"]:o["mesh"] for o in g["nodes"] if "mesh" in o}
    owned = {nodes["BP_"+color+"_"+part] for color in COLORS for part in ("base","core")}
    assert len(owned)==6
    # Shared index buffers are OK only among the posts. Refuse a changed layout.
    def access(p):
        return dict(p["attributes"],indices=p["indices"])
    other = {i for j,mesh in enumerate(g["meshes"]) if j not in owned
             for p in mesh["primitives"] for i in access(p).values()}
    shadow = next(i for i,v in enumerate(g["materials"]) if v["name"]=="pb_hoyo")
    body, metal, inside = map(turned,(BODY,RIM,LINER))
    replacements = {}
    def set_data(p, values):
        ids = access(p)
        assert ids.keys()==values.keys()
        for k,i in ids.items():
            a = ac[i]
            is_index = k=="indices"
            dim = 1 if is_index else 2 if k=="TEXCOORD_0" else 3
            assert i not in other and not a.get("byteOffset")
            assert a["componentType"] == (5123 if is_index else 5126)
            vi = a["bufferView"]
            assert sum(o.get("bufferView")==vi for o in ac)==1 and "byteStride" not in views[vi]
            arr = values[k]
            blob = struct.pack("<"+("H" if is_index else "f")*len(arr),*arr)
            if vi in replacements:
                assert replacements[vi]==blob
                continue
            replacements[vi]=blob
            a["count"]=len(arr)//dim
            if k=="POSITION":
                pack = struct.unpack("<"+"f"*len(arr),blob)
                for key,f in (("max",max),("min",min)):
                    a[key]=[f(pack[j::3]) for j in range(3)]
    def new_liner():
        p={"attributes":{},"material":shadow}
        for k in inside:
            ix = k=="indices"
            (p if ix else p["attributes"])[k]=len(ac)
            ac.append({"bufferView":len(views),"componentType":5123 if ix else 5126,
                       "type":"SCALAR" if ix else "VEC2" if k=="TEXCOORD_0" else "VEC3"})
            views.append({"buffer":0,"target":34963 if ix else 34962})
        return p
    liner=None
    for color in COLORS:
        pp = g["meshes"][nodes["BP_"+color+"_base"]]["primitives"]
        cc = g["meshes"][nodes["BP_"+color+"_core"]]["primitives"]
        assert len(pp)==1 and len(cc) in (1,2)
        assert g["materials"][cc[0]["material"]]["name"]=="pb_metal"
        if liner is None:
            liner = cc[1] if len(cc)==2 else new_liner()
            assert liner["material"]==shadow
        if len(cc)==1:
            cc.append(liner)
        assert cc[1]==liner
        set_data(pp[0],body)
        set_data(cc[0],metal)
    set_data(liner,inside)
    binary=bytearray()
    for i,v in enumerate(views):
        assert v["buffer"]==0
        part=replacements.get(i)
        if part is None:
            a=v.get("byteOffset",0)
            part=old[a:a+v["byteLength"]]
        binary.extend(bytes(-len(binary)%4))
        v.update(byteOffset=len(binary),byteLength=len(part))
        binary.extend(part)
    g["buffers"][0]["byteLength"]=len(binary)
    binary.extend(bytes(-len(binary)%4))
    meta=json.dumps(g,ensure_ascii=False,separators=(",",":")).encode()
    meta+=b" "*(-len(meta)%4)
    return (struct.pack("<4sIII4s",b"glTF",2,28+len(meta)+len(binary),len(meta),b"JSON")+
            meta+struct.pack("<I4s",len(binary),b"BIN\0")+binary)


if __name__=="__main__":
    cli=argparse.ArgumentParser(description=__doc__)
    cli.add_argument("scene",type=Path)
    cli.add_argument("--out",type=Path)
    args=cli.parse_args()
    src=args.scene.read_bytes()
    output=update(src)
    assert update(output)==output, "The post transformation must be idempotent"
    dest=args.out or args.scene
    if output!=src or dest!=args.scene:
        dest.write_bytes(output)
    print("BP sockets 3/3, idempotent:", dest)
