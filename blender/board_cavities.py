"""Cut actual blind sockets into the exported, already registered glTF breadboard.

Runs in export_modular.py after the Blender export. For an older scene:
python -B blender/board_cavities.py blender/assets/lab_scene.glb [--out FILE]
The mould profile is a visual estimate, not a mechanical tolerance or a solver
contact. X,Z span the board in glTF metres, Y points out of the plastic.
"""
import argparse
from collections import Counter
import json
import math
from pathlib import Path
import struct
from tempfile import NamedTemporaryFile


# Square mouths follow the axis and section of BoardRecesses in ScreenRenderer.
# Its lower edge ends at 13.325 mm. These sockets remain open with that LOD off.
FLANGE = .00080
MOUTH = .00052
THROAT = .000414
SINK = .00019
DEPTH = .00420
CORNERS = ((-1, -1), (-1, 1), (1, 1), (1, -1))  # CCW looking down from +Y
VERSION = "blind-square-v1"


def _require(ok, reason):
    if not ok:
        raise ValueError(reason)


def _rings(xs, zs, top, crown):
    """Two materials, two indexed batches for the whole board, not a draw per socket."""
    rim, dark = ([], [], []), ([], [], [])
    for z in zs:
        for x in xs:
            def band(mesh, profile):
                points, normals, triangles = mesh
                for i, (sx, sz) in enumerate(CORNERS):
                    ex, ez = CORNERS[(i + 1) % 4]
                    # Separate side normals retain the four crisp corners.
                    dx, dz = (sx + ex) / 2, (sz + ez) / 2
                    for j, (half, height, tilt) in enumerate(profile):
                        if j:
                            a = len(points) - 2
                            triangles.extend(((a, a+1, a+3), (a, a+3, a+2)))
                        n = (dx*tilt, math.sqrt(1 - tilt*tilt), dz*tilt)
                        points.extend(((x+sx*half, height, z+sz*half),
                                       (x+ex*half, height, z+ez*half)))
                        normals.extend((n, n))

            band(rim, ((FLANGE, top, .22), (MOUTH, crown, 0), (THROAT, crown-SINK, -.92)))
            bottom = crown - DEPTH
            band(dark, ((THROAT, crown-SINK, -1), (THROAT, bottom, -1)))
            pts, ns, faces = dark
            a = len(pts)
            pts.extend((x+sx*THROAT, bottom, z+sz*THROAT) for sx, sz in CORNERS)
            ns.extend([(0, 1, 0)] * 4)
            faces.extend(((a, a+1, a+2), (a, a+2, a+3)))
    return rim, dark


def _cut_top(points, normals, uv, faces, offset, xs, zs):
    """Keep bevel and UVs; connect a shared cell grid to the four original edges."""
    floor = max(y for _, y, _ in points)
    cap = [f for f in faces if all(points[i][1] == floor for i in f)]
    ids = {i for f in cap for i in f}
    _require(len(cap) == 2 and len(ids) == 4, "unexpected PB_CUERPO cap")
    faces = [f for f in faces if f not in cap]
    ox, oy, oz = offset
    west = min(points[i][0] for i in ids)
    east = max(points[i][0] for i in ids)
    north = min(points[i][2] for i in ids)
    south = max(points[i][2] for i in ids)
    outer = [next(i for i in ids if points[i][0] == x and points[i][2] == z)
             for x, z in ((west, north), (west, south), (east, south), (east, north))]

    def vertex(x, z):
        x, z = x - ox, z - oz
        s, t = (x-west)/(east-west), (z-north)/(south-north)
        weights = ((1-s)*(1-t), (1-s)*t, s*t, s*(1-t))
        uv.append(tuple(sum(w*uv[i][j] for i, w in zip(outer, weights)) for j in (0, 1)))
        points.append((x, floor, z))
        normals.append((0, 1, 0))
        return len(points)-1

    def edges(values, lo, hi):
        bounds = [lo+.001, *[(a+b)/2 for a, b in zip(values, values[1:])], hi-.001]
        _require(all(a < c-FLANGE < c+FLANGE < b for a, b, c in zip(bounds, bounds[1:], values)),
                 "perforations intersect or leave the flat part of the plate")
        return bounds

    xb, zb = edges(xs, west+ox, east+ox), edges(zs, north+oz, south+oz)
    grid = [[vertex(x, z) for x in xb] for z in zb]
    for row, z in enumerate(zs):
        for col, x in enumerate(xs):
            a = (grid[row][col], grid[row+1][col], grid[row+1][col+1], grid[row][col+1])
            b = [vertex(x+sx*FLANGE, z+sz*FLANGE) for sx, sz in CORNERS]
            for i in range(4):
                j = (i+1) % 4
                faces.extend(((a[i], a[j], b[j]), (a[i], b[j], b[i])))

    # An inset strip avoids T-junctions against the existing bevel. No need to
    # alter one vertex of any of the non-planar sides of the original moulding.
    border = ([r[0] for r in grid], grid[-1], [r[-1] for r in reversed(grid)], grid[0][::-1])
    for i, inner in enumerate(border):
        a, b = outer[i], outer[(i+1) % 4]
        faces.append((a, b, inner[-1]))
        faces.extend((a, end, start) for start, end in zip(inner, inner[1:]))
    return faces, floor+oy


def _read(src):
    magic, version, size, n, tag = struct.unpack_from("<4sIII4s", src)
    _require((magic, version, size, tag) == (b"glTF", 2, len(src), b"JSON"), "not glTF 2")
    doc = json.loads(src[20:20+n])
    m, kind = struct.unpack_from("<I4s", src, 20+n)
    _require(kind == b"BIN\0" and 28+n+m == len(src) and len(doc["buffers"]) == 1,
             "expected one glTF binary buffer")
    return doc, memoryview(src)[28+n:]


def _write(doc, old, changes):
    binary = bytearray()
    for i, view in enumerate(doc["bufferViews"]):
        _require(view["buffer"] == 0 and not view.get("extensions"), "nonstandard buffer view")
        off = view.get("byteOffset", 0)
        buf = changes[i] if i in changes else old[off:off+view["byteLength"]]
        binary.extend(bytes(-len(binary) % 4))
        view.update(byteOffset=len(binary), byteLength=len(buf))
        binary.extend(buf)
    doc["buffers"][0]["byteLength"] = len(binary)
    binary.extend(bytes(-len(binary) % 4))
    meta = json.dumps(doc, ensure_ascii=False, separators=(",", ":")).encode("utf-8")
    meta += b" " * (-len(meta) % 4)
    return (struct.pack("<4sIII4s", b"glTF", 2, 28+len(meta)+len(binary), len(meta), b"JSON") +
            meta + struct.pack("<I4s", len(binary), b"BIN\0") + binary)


def update(src, board):
    doc, old = _read(src)
    nodes = doc["nodes"]
    ids = {n["name"]: i for i, n in enumerate(nodes) if "name" in n}
    plate, holes = (nodes[ids[k]] for k in ("PB_CUERPO", "PB_HOYOS"))
    holder = nodes[ids["PROTOBOARD"]]["children"]
    _require(all(ids[k] in holder for k in ("PB_HOYOS", "PB_CUERPO")) and
             all(not any(key in node for key in ("matrix", "scale", "rotation")) for node in (plate, holes))
             and not any(holes.get("translation", ())) and "PB_POLVO_HOYOS" not in ids,
             "changed board placement or obstructing dust geometry")
    body, sockets = (doc["meshes"][node["mesh"]] for node in (plate, holes))
    if sockets.get("extras", {}).get("socketProfile") == VERSION:
        return src
    for node in (plate, holes):
        _require(sum(1 for n in nodes if n.get("mesh") == node["mesh"]) == 1, "shared board mesh")
    p, = body["primitives"]
    h, = sockets["primitives"]
    _require(set(p["attributes"]) == {"POSITION", "NORMAL", "TEXCOORD_0"} and
             set(h["attributes"]) == {"POSITION", "NORMAL"}, "unrecognised breadboard attributes")

    acc, views, changes = doc["accessors"], doc["bufferViews"], {}
    references = Counter(i for mesh in doc["meshes"] for prim in mesh["primitives"]
                         for i in (*prim["attributes"].values(), prim.get("indices")))
    view_uses = Counter(a.get("bufferView") for a in acc + doc.get("images", []))

    def read(i):
        a = acc[i]
        view = views[a["bufferView"]]
        _require(not a.get("byteOffset") and not view.get("byteStride") and "sparse" not in a,
                 "expected contiguous breadboard data")
        start = view.get("byteOffset", 0)
        buf = old[start:start+view["byteLength"]]
        if a["type"] == "SCALAR":
            fmt = {5121: "B", 5123: "H", 5125: "I"}[a["componentType"]]
            rows = list(struct.iter_unpack("<3"+fmt, buf))
            _require(len(rows)*3 == a["count"], "unexpected index count")
        else:
            _require(a["componentType"] == 5126, "expected float attributes")
            rows = list(struct.iter_unpack({"VEC2": "<2f", "VEC3": "<3f"}[a["type"]], buf))
            _require(len(rows) == a["count"], "unexpected vertex count")
        return rows

    def replace(prim, key, rows):
        index = key == "indices"
        link = prim if index else prim["attributes"]
        i = link.get(key)
        # Some Blender exports share the body's index stream with the other boxes.
        if i is None or references[i] != 1 or view_uses[acc[i]["bufferView"]] != 1:
            i = link[key] = len(acc)
            acc.append({"bufferView": len(views)})
            views.append({"buffer": 0, "target": 34963 if index else 34962})
        a = acc[i]
        dims = len(rows[0])
        a.update(componentType=5123 if index else 5126, type="SCALAR" if index else f"VEC{dims}",
                 count=len(rows) * (3 if index else 1))
        if key == "POSITION":
            a.update(min=list(map(min, zip(*rows))), max=list(map(max, zip(*rows))))
        else:
            a.pop("min", None)
            a.pop("max", None)
        pack = struct.Struct(f"<{dims}" + ("H" if index else "f")).pack
        changes[a["bufferView"]] = b"".join(pack(*r) for r in rows)

    # Derive all contact centres from the native manifest, but first prove that
    # the exported fans agree with it. Never silently change the established grid.
    pitch, crown = board["pitch"], board["top_z"]
    xs = [board["row0_x"]+i*pitch for i in range(63)]
    zs = sorted([-y for y in board["rail_ys"]] +
                [-s-o-i*pitch for s in board["strip_ys"] for o in (-.0125, .0045) for i in range(5)])
    fan = read(h["attributes"]["POSITION"])
    degree = Counter(i for f in read(h["indices"]) for i in f)
    expected = {(round(x, 6), round(crown, 6), round(z, 6)) for x in xs for z in zs}
    actual = {tuple(round(v, 6) for v in fan[i]) for i, n in degree.items() if n == 8}
    _require(actual == expected and len(actual) == 1764 and len(fan) == len(actual)*9,
             "exported legacy fan centres do not match the registered grid")
    pts, ns, uv = (read(p["attributes"][key]) for key in ("POSITION", "NORMAL", "TEXCOORD_0"))
    faces, top = _cut_top(pts, ns, uv, read(p["indices"]), plate["translation"], xs, zs)
    _require(0 < crown-top < .00015, "moulding no longer matches the native legend")
    replace(p, "TEXCOORD_0", uv)
    rim = {"attributes": {}, "material": len(doc["materials"])}
    doc["materials"].append({"name": "PB_socket_satin", "pbrMetallicRoughness": {
        "baseColorFactor": [.245, .232, .201, 1], "metallicFactor": 0, "roughnessFactor": .65}})
    sockets["primitives"] = [rim, h]
    sockets.setdefault("extras", {})["socketProfile"] = VERSION
    for prim, (pos, norm, tri) in zip((p, rim, h), ((pts, ns, faces), *_rings(xs, zs, top, crown))):
        _require(len(pos) == len(norm) <= 65535, "exceeds 16-bit geometry budget")
        replace(prim, "POSITION", pos)
        replace(prim, "NORMAL", norm)
        replace(prim, "indices", tri)
    return _write(doc, old, changes)


def perforate(scene, out=None):
    src = Path(scene)
    target = Path(out) if out else src
    manifest = json.loads(src.with_name("scene_manifest.json").read_bytes())
    before = src.read_bytes()
    after = update(before, manifest["breadboard"])
    _require(update(after, manifest["breadboard"]) == after, "repeat export changed the mesh")
    if after != before or src != target:
        with NamedTemporaryFile(dir=target.parent, suffix=".tmp", delete=False) as f:
            f.write(after)
        temp = Path(f.name)
        try:
            _require(src.read_bytes() == before, "source changed while perforating")
            temp.replace(target)
        finally:
            temp.unlink(missing_ok=True)
    print("PB_HOYOS: 1764 blind sockets:", target)


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("scene", type=Path)
    cli.add_argument("--out", type=Path)
    args = cli.parse_args()
    perforate(args.scene, args.out)
