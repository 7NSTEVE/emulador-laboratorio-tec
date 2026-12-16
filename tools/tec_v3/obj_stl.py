"""Controlled exchange between triangular OBJ (v/f) and binary STL.

Example: obj_stl.py wedge.obj wedge.stl --source-unit cm --target-unit mm
For the reverse direction, swap both paths and units and choose a new output.
No implicit tessellation, axis remapping, mesh repair, external files, or scripts.
"""
from __future__ import annotations

import argparse
import hashlib
import io
import json
import math
from pathlib import Path
import re
import struct

from geometry_projects import _cross, _hash, _minus, _MM, _stl, _STL_FACE


LIMIT = 24 << 20
MAX_TRIANGLES = 100_000
MAX_VERTICES = 120_000
RTOL = 1e-5
_NUMBER = re.compile(rb"[+-]?(?:[0-9]+(?:\.[0-9]*)?|\.[0-9]+)(?:[eE][+-]?[0-9]+)?")
_INDEX = re.compile(rb"[+-]?[0-9]{1,9}")
_XYZ = struct.Struct("<3f")


def _load_obj(raw, unit):
    vertices, faces = [], []
    stream = io.BytesIO(raw)
    for lineno, line in enumerate(stream, 1):
        if lineno > 300_000 or len(line) > 1024 or b"\0" in line or b"\\" in line:
            raise ValueError("unsupported_or_oversize_obj_line")
        statement, _, note = line.partition(b"#")
        if re.match(rb"(?i)^\s*units?\b", note):
            if not re.fullmatch(rb"(?i)\s*units?\s*[:=]\s*" + unit.encode("ascii") + rb"\s*", note):
                raise ValueError("unit_conflict")
        parts = statement.split()
        if not parts:
            continue
        if parts[0] == b"v":
            if (len(vertices) == MAX_VERTICES or len(parts) != 4
                    or any(not _NUMBER.fullmatch(t) for t in parts[1:])):
                raise ValueError("expected_three_vertex_coordinates")
            p = tuple(float(t) for t in parts[1:])
            if not all(math.isfinite(x) and abs(x) <= 1e30 for x in p):
                raise ValueError("unsupported_coordinate")
            vertices.append(p)
        elif parts[0] == b"f":
            if len(faces) == MAX_TRIANGLES or len(parts) != 4:
                raise ValueError("only_explicit_triangles")
            face = []
            for token in parts[1:]:
                if not _INDEX.fullmatch(token):
                    raise ValueError("only_bare_obj_indices")
                index = int(token)
                # Negative indices are relative to vertices declared at this line.
                idx = index - 1 if index > 0 else len(vertices) + index
                if not 0 <= idx < len(vertices):
                    raise ValueError("invalid_or_forward_index")
                face.append(idx)
            faces.append(tuple(face))
        else:
            raise ValueError("unsupported_obj_directive")
    if len(set(vertices)) != len(vertices):
        raise ValueError("would_weld_coincident_vertices")
    return vertices, faces


def _load_stl(raw):
    if (len(raw) < 84 or len(raw) > 84 + MAX_TRIANGLES * _STL_FACE.size or
            len(raw) != 84 + struct.unpack_from("<I", raw, 80)[0] * _STL_FACE.size):
        raise ValueError("bad_binary_stl_size")
    vertices, faces, ids = [], [], {}
    for item in _STL_FACE.iter_unpack(memoryview(raw)[84:]):
        if item[-1] != 0:
            raise ValueError("unsupported_stl_attribute")
        if not all(math.isfinite(x) and abs(x) <= 1e30 for x in item[:-1]):
            raise ValueError("unsupported_stl_coordinate")
        face = []
        for i in (3, 6, 9):
            p = item[i:i+3]
            if p not in ids:
                if len(vertices) == MAX_VERTICES:
                    raise ValueError("vertex_limit")
                ids[p] = len(vertices)
                vertices.append(p)
            face.append(ids[p])
        faces.append(tuple(face))
    return vertices, faces


def _face(vertices, indices):
    a, b, c = (vertices[i] for i in indices)
    n = _cross(_minus(b, a), _minus(c, a))
    length = math.hypot(*n)
    if length == 0:
        raise ValueError("degenerate_triangle")
    return a, b, c, n, length


def _write_stl(vertices, faces):
    try:
        rounded = [_XYZ.unpack(_XYZ.pack(*v)) for v in vertices]
    except OverflowError:
        raise ValueError("float32_overflow") from None
    if len(set(rounded)) != len(vertices):
        raise ValueError("float32_would_weld_vertices")
    result = bytearray(80) + struct.pack("<I", len(faces))
    for face in faces:
        a, b, c, n, size = _face(rounded, face)
        _, _, _, expected, magnitude = _face(vertices, face)
        unit = tuple(x/size for x in n)
        if math.dist(unit, tuple(x/magnitude for x in expected)) > RTOL:
            raise ValueError("float32_normal_drift")
        result.extend(_STL_FACE.pack(*unit, *a, *b, *c, 0))
    return bytes(result)


def _write_obj(vertices, faces, unit):
    output = io.BytesIO()
    output.write(f"# units: {unit}\n".encode("ascii"))
    for p in vertices:
        output.write(("v " + " ".join(format(x, ".17g") for x in p) + "\n").encode("ascii"))
    for a, b, c in faces:
        output.write(f"f {a+1} {b+1} {c+1}\n".encode("ascii"))
    return output.getvalue()


def _measure(vertices, faces, unit, closed):
    if not faces:
        raise ValueError("empty_mesh")
    names, seen, incidence = {}, set(), hashlib.sha256()
    areas, volumes = [], []
    for indices in faces:
        key = tuple(sorted(indices))
        if key in seen:
            raise ValueError("duplicate_triangle")
        seen.add(key)
        a, _, _, normal, size = _face(vertices, indices)
        areas.append(size / 2)
        if closed:
            volumes.append(sum(x*y for x, y in zip(normal, _minus(a, vertices[0]))) / 6)
        # Canonical first-use numbering survives a vertex-table permutation.
        ids = [names.setdefault(i, len(names)) for i in indices]
        incidence.update(struct.pack("<3I", *ids))
    if len(names) != len(vertices):
        raise ValueError("unreferenced_vertex")
    return dict(unit=unit, vertices=len(vertices), triangles=len(faces),
                bounds=[[min(ax), max(ax)] for ax in zip(*vertices)],
                incidence_sha256=incidence.hexdigest(), area=math.fsum(areas),
                algebraic_volume=abs(math.fsum(volumes)) if closed else None)


def _decode(raw, fmt, unit):
    if fmt not in (".obj", ".stl") or unit not in _MM or len(raw) > LIMIT:
        raise ValueError("unsupported_format_size_or_unit")
    return _load_obj(raw, unit) if fmt == ".obj" else _load_stl(raw)


def convert_bytes(raw, source_format, source_unit, target_unit):
    """Verify the serialized target against both source coordinates and incidences."""
    vertices, faces = _decode(raw, source_format, source_unit)
    if target_unit not in _MM or not faces:
        raise ValueError("missing_target_unit_or_empty_mesh")
    factor = _MM[source_unit] / _MM[target_unit]
    converted = [tuple(x * factor for x in p) for p in vertices]
    if source_format == ".obj":
        target, payload = ".stl", _write_stl(converted, faces)
    else:
        target, payload = ".obj", _write_obj(converted, faces, target_unit)
    other, new_faces = _decode(payload, target, target_unit)
    stl = _stl(raw if target == ".obj" else payload, topology=True)
    closed = stl["closed_oriented_edges"]
    before = _measure(vertices, faces, source_unit, closed)
    after = _measure(other, new_faces, target_unit, closed)
    if not (before["incidence_sha256"] == stl["incidence_sha256"] == after["incidence_sha256"]):
        raise ValueError("topology_mismatch")
    # Both codecs preserve face order, but may change vertex indices.
    for indices, new_indices in zip(faces, new_faces):
        for i, j in zip(indices, new_indices):
            if not all(math.isclose(x, y, rel_tol=RTOL) for x, y in zip(converted[i], other[j])):
                raise ValueError("coordinate_drift")
    for key, exponent in (("area", 2), ("algebraic_volume", 3)):
        if before[key] is not None and not math.isclose(
                before[key] * factor**exponent, after[key], rel_tol=RTOL):
            raise ValueError("metric_drift")
    return payload, {
        "schema": "tec.geometry.obj-stl.v1", "source_format": source_format, "target_format": target,
        "source_sha256": _hash(raw), "output_sha256": _hash(payload),
        "before": before, "after": after, "coordinate_factor": factor, "relative_tolerance": RTOL,
        "topology_preserved": True, "all_coordinates_verified": True,
        "boundary_edges": stl["boundary_edges"], "nonmanifold_edges": stl["nonmanifold_edges"],
        "inconsistent_edges": stl["inconsistent_edges"], "closed_oriented_edges": closed,
        "stl_header_not_transferred": source_format == ".stl" and any(raw[:80]),
        "normal_policy": "derive_from_winding_for_stl_omit_for_obj",
        "reversed_stl_normals": stl["reversed_normals"],
        "obj_comments_not_transferred": source_format == ".obj" and b"#" in raw,
        "self_intersections_checked": False, "physical_volume_certified": False,
    }


def convert(source, destination, *, source_unit, target_unit):
    source, destination = Path(source), Path(destination)
    src, dst = source.suffix.lower(), destination.suffix.lower()
    if ({src, dst} != {".obj", ".stl"} or source.is_symlink() or not source.is_file()
            or destination.is_symlink() or source.resolve() == destination.resolve()):
        raise ValueError("expected_obj_stl_paths")
    with source.open("rb") as f:
        raw = f.read(LIMIT + 1)
    payload, report = convert_bytes(raw, src, source_unit, target_unit)
    with destination.open("xb") as f:
        f.write(payload)
    with destination.open("rb") as f:
        reread = f.read(LIMIT + 1)
    verified = _measure(*_decode(reread, dst, target_unit), target_unit, report["closed_oriented_edges"])
    with source.open("rb") as f:
        if reread != payload or verified != report["after"] or f.read(LIMIT + 1) != raw:
            raise ValueError("file_roundtrip_failed")
    return {**report, "reimport_verified": True, "source_unchanged": True}


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("source", type=Path)
    p.add_argument("destination", type=Path)
    p.add_argument("--source-unit", required=True, choices=_MM)
    p.add_argument("--target-unit", required=True, choices=_MM)
    p.add_argument("--output", type=Path, help="new JSON report")
    args = p.parse_args()
    try:
        if args.output and (args.output.exists() or args.output.is_symlink()
                            or not args.output.parent.is_dir()
                            or args.output.resolve() == args.destination.resolve()):
            p.error("choose a separate new report path")
        report = convert(args.source, args.destination,
                         source_unit=args.source_unit, target_unit=args.target_unit)
        if args.output:
            with args.output.open("x", encoding="utf8", newline="\n") as f:
                json.dump(report, f, sort_keys=True, allow_nan=False, indent=2)
                f.write("\n")
    except (ValueError, OSError, OverflowError, struct.error) as err:
        p.error(str(err))
    print(json.dumps(report, sort_keys=True, allow_nan=False))


if __name__ == "__main__":
    main()
