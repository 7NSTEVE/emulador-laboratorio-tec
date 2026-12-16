#!/usr/bin/env python3
"""Independent CAD round trip using the optional Open Cascade (OCP) Python binding.

  python -B tests/test_v4_cad_occt.py build/lab_cli.exe
  python -B tests/test_v4_cad_occt.py build/lab_cli.exe --evidence NEW_DIRECTORY

Exit 77 = reader unavailable (not a pass). No GUI, downloads or installs.
No files are retained unless --evidence points to a new directory.
"""

import argparse
from collections import Counter
from datetime import datetime, timezone
import hashlib
import importlib.util
import json
import math
import os
from pathlib import Path
import struct
import subprocess
import tempfile


def require(condition, message):
    if not condition:
        raise AssertionError(message)


def sha256(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def check_stl(raw):
    """Check the actual serialized triangles, not the exporter's internal report."""
    def dot(a, b):
        return sum(x*y for x, y in zip(a, b))

    def cross(a, b):
        return (a[1]*b[2]-a[2]*b[1], a[2]*b[0]-a[0]*b[2], a[0]*b[1]-a[1]*b[0])

    count, = struct.unpack_from("<I", raw, 80)
    require(len(raw) == 84 + count * 50, "incorrect binary STL length")
    edges = Counter()
    neighbours = {}
    volume, area = 0.0, 0.0
    for row in struct.iter_unpack("<12fH", raw[84:]):
        normal, p, q, r = row[:3], row[3:6], row[6:9], row[9:12]
        n = cross(tuple(x-y for x, y in zip(q, p)), tuple(x-y for x, y in zip(r, p)))
        require(dot(n, normal) > 0, "degenerate triangle or normal opposite to winding")
        area += math.sqrt(dot(n, n))/2
        volume += dot(p, cross(q, r))/6
        for a, b in ((p, q), (q, r), (r, p)):
            edges[a, b] += 1
            neighbours.setdefault(a, set()).add(b)
    require(edges and all(n == 1 and edges[b, a] == 1 for (a, b), n in edges.items()),
            "boundary, repeated or unpaired oriented STL edge")
    pending = [next(iter(neighbours))]
    reached = set()
    while pending:
        point = pending.pop()
        if point not in reached:
            reached.add(point)
            pending.extend(neighbours[point] - reached)
    require(len(reached) == len(neighbours), "disconnected STL envelope")
    euler = len(neighbours) - len(edges)//2 + count
    require(euler == 2 and volume > 0, "invalid STL Euler number or signed volume")
    return {"triangles": count, "vertices": len(neighbours), "edges": len(edges)//2,
            "euler": euler, "signed_volume_mm3": volume, "area_mm2": area}


def read_cad(step, stl, count, volume_mm3, area_mm2):
    from OCP.BRepCheck import BRepCheck_Analyzer
    from OCP.BRepGProp import BRepGProp
    from OCP.GProp import GProp_GProps
    from OCP.IFSelect import IFSelect_RetDone
    from OCP.STEPControl import STEPControl_Reader
    from OCP.StlAPI import StlAPI_Reader
    from OCP.TopAbs import TopAbs_SOLID, TopAbs_VERTEX, TopAbs_EDGE, TopAbs_FACE
    from OCP.TopExp import TopExp, TopExp_Explorer
    from OCP.TopTools import TopTools_IndexedMapOfShape
    from OCP.TopoDS import TopoDS_Shape

    def unique_count(shape, kind):
        items = TopTools_IndexedMapOfShape()
        TopExp.MapShapes_s(shape, kind, items)
        return items.Extent()

    def volume(shape):
        props = GProp_GProps()
        BRepGProp.VolumeProperties_s(shape, props, True)
        return props.Mass()

    reader = STEPControl_Reader()
    require(reader.ReadFile(str(step)) == IFSelect_RetDone, f"cannot read {step}")
    require(reader.TransferRoots() == 1, f"{step}: expected one root")
    body = reader.OneShape()
    require(not body.IsNull() and BRepCheck_Analyzer(body).IsValid(), f"invalid compound: {step}")
    explorer = TopExp_Explorer(body, TopAbs_SOLID)
    solids = []
    while explorer.More():
        solid = explorer.Current()
        v, e, f = [unique_count(solid, kind) for kind in (TopAbs_VERTEX, TopAbs_EDGE, TopAbs_FACE)]
        solid_volume = volume(solid)
        require(BRepCheck_Analyzer(solid).IsValid() and v-e+f == 2 and solid_volume > 0,
                f"{step}: invalid solid {len(solids)}")
        solids.append({"V": v, "E": e, "F": f, "euler": v-e+f, "volume_mm3": solid_volume})
        explorer.Next()
    actual = volume(body)
    require(len(solids) == count and math.isclose(actual, volume_mm3, rel_tol=1e-8),
            f"{step}: {len(solids)} solids, {actual} mm3; expected {count}, {volume_mm3} mm3")
    mesh = check_stl(stl.read_bytes())
    stl_shape = TopoDS_Shape()
    require(StlAPI_Reader().Read(stl_shape, str(stl)), f"cannot open {stl} with Open Cascade")
    mesh["occt_import_faces"] = unique_count(stl_shape, TopAbs_FACE)
    require(mesh["occt_import_faces"] == mesh["triangles"], f"{stl}: triangle count differs")
    require(math.isclose(mesh["signed_volume_mm3"], actual, rel_tol=1e-6) and
            math.isclose(mesh["area_mm2"], area_mm2, rel_tol=1e-6), f"{stl}: different volume or area")
    return {"step_sha256": sha256(step), "stl_sha256": sha256(stl), "step_is_valid": True,
            "solids": solids, "volume_mm3": actual, "stl": mesh}


def run(exe, case, mode, w, d, h, fins=0):
    step, stl = Path(case + ".step"), Path(case + ".stl")
    args = ["--v4-cad", mode, "--v4-width-mm", str(w), "--v4-depth-mm", str(d),
            "--v4-height-mm", str(h), "--cad-step-out", str(step), "--cad-stl-out", str(stl)]
    thickness = 2.5
    if mode == "enclosure":
        # Outer box minus hollow interior, plus four 5 x 5 x 5 mm mounting posts.
        count = 9
        analytic = w*d*h - (w-2*thickness)*(d-2*thickness)*(h-thickness) + 4*125
    else:
        args += ["--v4-fin-count", str(fins), "--v4-power-w", "15"]
        count = 1 + fins
        analytic = w*d*thickness + fins*2*d*(h-thickness)
    cp = subprocess.run([exe, *args], capture_output=True, timeout=30)
    require(cp.returncode == 0, f"CAD CLI failed: {cp.stdout!r} {cp.stderr!r}")
    meta = json.loads(cp.stdout)
    require(meta["ok"] and math.isclose(meta["volumeMm3"], analytic, rel_tol=1e-9),
            f"{case}: volume not as designed")
    result = read_cad(step, stl, count, analytic, meta["surfaceAreaMm2"])
    if mode == "heatsink":
        require(meta["rThetaSaCW"] > 0 and math.isclose(25+15*meta["rThetaSaCW"], meta["heatsinkTempC"]),
                f"{case}: temperature balance inconsistent")
        result.update(temperature_c=meta["heatsinkTempC"], rth_c_per_w=meta["rThetaSaCW"])
    result["args"] = args
    print(f"{case}: {count} STEP solids, {result['stl']['triangles']} STL faces, {analytic} mm3")
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", type=Path)
    parser.add_argument("--evidence", type=Path)
    options = parser.parse_args()
    exe = options.exe.resolve(strict=True)
    evidence = options.evidence.resolve() if options.evidence is not None else None
    if importlib.util.find_spec("OCP") is None:
        print("SKIP: optional OCP binding not installed")
        return 77
    import OCP

    summary = {"utc": datetime.now(timezone.utc).isoformat(), "cli": str(exe),
               "cli_sha256": sha256(exe), "reader": "Open Cascade " + OCP.__version__}
    jobs = [("enclosure", "enclosure", 100, 70, 35),
            ("heatsink", "heatsink", 100, 70, 35, 12),
            ("heatsink-custom", "heatsink", 112.5, 85, 37.5, 8)]
    # Keep STEPControl's file arguments ASCII even on an accented Windows path.
    with tempfile.TemporaryDirectory() as temp:
        previous = Path.cwd()
        os.chdir(temp)
        try:
            summary["cases"] = {job[0]: run(exe, *job) for job in jobs}
            require(sha256(exe) == summary["cli_sha256"], "CLI changed during verification")
            if evidence is not None:
                evidence.mkdir()
                for name, *_ in jobs:
                    for ext in (".step", ".stl"):
                        source = Path(name + ext)
                        (evidence / source).write_bytes(source.read_bytes())
                (evidence / "lectura_independiente.json").write_text(
                    json.dumps(summary, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
        finally:
            os.chdir(previous)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
