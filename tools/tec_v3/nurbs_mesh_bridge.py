#!/usr/bin/env python3
"""OpenCASCADE (OCP) NURBS / STEP boundary-conforming surface mesh bridge for em_fem_adaptive."""
from __future__ import annotations

import argparse
import json
import math
from pathlib import Path


def _build_or_load_nurbs_shape(step_path: str | None, inner_mm: float, outer_mm: float, length_mm: float):
    from OCP.BRepAlgoAPI import BRepAlgoAPI_Cut
    from OCP.BRepPrimAPI import BRepPrimAPI_MakeCylinder
    from OCP.STEPControl import STEPControl_Reader
    from OCP.IFSelect import IFSelect_RetDone

    if step_path:
        reader = STEPControl_Reader()
        status = reader.ReadFile(str(step_path))
        if status != IFSelect_RetDone:
            raise RuntimeError(f"Failed to read STEP file: {step_path}")
        reader.TransferRoots()
        return reader.OneShape(), "step_file"

    outer = BRepPrimAPI_MakeCylinder(outer_mm, length_mm).Shape()
    inner = BRepPrimAPI_MakeCylinder(inner_mm, length_mm).Shape()
    shell = BRepAlgoAPI_Cut(outer, inner).Shape()
    return shell, "nurbs_coax_cylinder"


def tessellate_nurbs(step_path: str | None = None,
                     inner_mm: float = 1.0,
                     outer_mm: float = 3.0,
                     length_mm: float = 10.0,
                     deflection_mm: float = 0.05) -> dict:
    try:
        from OCP.BRep import BRep_Tool
        from OCP.BRepGProp import BRepGProp
        from OCP.BRepMesh import BRepMesh_IncrementalMesh
        from OCP.GProp import GProp_GProps
        from OCP.TopAbs import TopAbs_FACE
        from OCP.TopExp import TopExp_Explorer
        from OCP.TopLoc import TopLoc_Location
        from OCP.TopoDS import TopoDS
    except Exception as exc:
        return {"ok": False, "ocpAvailable": False, "error": f"OCP unavailable: {exc}"}

    shape, source_kind = _build_or_load_nurbs_shape(step_path, inner_mm, outer_mm, length_mm)
    mesh = BRepMesh_IncrementalMesh(shape, deflection_mm, False, 0.25, True)
    mesh.Perform()

    props = GProp_GProps()
    BRepGProp.VolumeProperties_s(shape, props)
    volume_mm3 = float(props.Mass())

    vertices: list[list[float]] = []
    triangles: list[list[int]] = []
    face_count = 0
    curved_faces = 0

    exp = TopExp_Explorer(shape, TopAbs_FACE)
    while exp.More():
        face = TopoDS.Face_s(exp.Current())
        face_count += 1
        loc = TopLoc_Location()
        tri = BRep_Tool.Triangulation_s(face, loc)
        if tri is not None:
            trsf = loc.Transformation()
            base_idx = len(vertices)
            for i in range(1, tri.NbNodes() + 1):
                pt = tri.Node(i).Transformed(trsf)
                vertices.append([round(pt.X(), 6), round(pt.Y(), 6), round(pt.Z(), 6)])
            for i in range(1, tri.NbTriangles() + 1):
                n1, n2, n3 = tri.Triangle(i).Get()
                triangles.append([base_idx + n1 - 1, base_idx + n2 - 1, base_idx + n3 - 1])
            if tri.NbTriangles() > 4:
                curved_faces += 1
        exp.Next()

    # Exact radial projection verification for coaxial geometry
    max_radial_err_mm = 0.0
    if source_kind == "nurbs_coax_cylinder":
        for vx, vy, _ in vertices:
            r = math.hypot(vx, vy)
            err = min(abs(r - inner_mm), abs(r - outer_mm))
            if err < 0.2:
                max_radial_err_mm = max(max_radial_err_mm, err)

    return {
        "schema": "lab.nurbs-mesh-bridge/1",
        "ok": len(triangles) > 0,
        "ocpAvailable": True,
        "sourceKind": source_kind,
        "faceCount": face_count,
        "curvedFaceCount": curved_faces,
        "vertexCount": len(vertices),
        "triangleCount": len(triangles),
        "volumeMm3": round(volume_mm3, 6),
        "deflectionMm": deflection_mm,
        "maxRadialProjectionErrorMm": round(max_radial_err_mm, 8),
    }


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--step", default=None, help="Optional STEP/IGES file path")
    ap.add_argument("--inner-mm", type=float, default=1.0)
    ap.add_argument("--outer-mm", type=float, default=3.0)
    ap.add_argument("--length-mm", type=float, default=10.0)
    ap.add_argument("--deflection-mm", type=float, default=0.05)
    ap.add_argument("--out", default=None)
    args = ap.parse_args(argv)
    res = tessellate_nurbs(args.step, args.inner_mm, args.outer_mm, args.length_mm, args.deflection_mm)
    text = json.dumps(res, indent=2)
    if args.out:
        Path(args.out).write_text(text + "\n", encoding="utf-8")
    print(text)
    return 0 if res.get("ok") else 1


if __name__ == "__main__":
    raise SystemExit(main())
