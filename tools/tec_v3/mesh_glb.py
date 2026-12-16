"""One local glTF 2.0 GLB surface profile, metres, +Y up.

export_glb(source, destination, source_unit="mm", source_up="Z") takes the
triangular OBJ / binary STL subset from obj_stl. For declarative GGB, also
select surface_id from the geometry_projects report. Only the sampled 3x3
grid is exported, never a continuous CAD surface, script, or animation.

inspect_glb(path) verifies our exact self-contained, indexed output profile.
It is not a general reader and never follows URIs or accepts external buffers.
Reference: https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html
"""
from __future__ import annotations

import json
import math
from pathlib import Path
import struct

from geometry_projects import _archive, _geogebra, _hash, _MM, _stl
from obj_stl import (_decode, _face, _measure, _write_stl, _XYZ, LIMIT,
                     MAX_TRIANGLES, MAX_VERTICES, RTOL)


_TRI = struct.Struct("<3I")
_HEADER = struct.Struct("<4sII")
_CHUNK = struct.Struct("<I4s")


def _sample_grid(raw, surface_id):
    if type(surface_id) is not int:
        raise ValueError("explicit_surface_id_required")
    _, payload = _archive(raw, _hash(raw))
    model = _geogebra(payload)
    row = next((r for r in model["objects"] if r["id"] == surface_id), None)
    if not row or row.get("state") != "surface_grid_only" or not row["sample"]["ordered"]:
        raise ValueError("unsupported_surface")
    vertices = [tuple(point) for point in row["sample"]["grid"]]
    if len(vertices) != 9 or len(set(vertices)) != 9:
        raise ValueError("collapsed_or_periodic_grid")
    faces = []
    for i in (0, 1, 3, 4):
        corners = (i, i+3, i+4, i+1)
        # All four corner turns must agree: no twisted, concave or folded cell.
        normals = []
        for j in range(4):
            tri = tuple(corners[(j+k) % 4] for k in range(3))
            _, _, _, n, length = _face(vertices, tri)
            normals.append(tuple(x/length for x in n))
        if any(math.dist(normals[0], n) > 1e-8 for n in normals[1:]):
            raise ValueError("nonplanar_or_nonconvex_grid_cell")
        faces.extend(((i, i+3, i+4), (i, i+4, i+1)))
    return vertices, faces, {"surface_id": surface_id, "sample_grid": [3, 3],
                             "continuous_surface": False, "animation_exported": False,
                             "script_members_not_executed": model["script_members_not_executed"]}


def _descriptor(points, count):
    coordinates = len(points) * _XYZ.size
    indices = count * _TRI.size
    return {
        "asset": {"version": "2.0"}, "scene": 0, "scenes": [{"nodes": [0]}],
        "nodes": [{"mesh": 0}],
        "meshes": [{"primitives": [{"attributes": {"POSITION": 0}, "indices": 1, "mode": 4}]}],
        "buffers": [{"byteLength": coordinates + indices}],
        "bufferViews": [
            {"buffer": 0, "byteOffset": 0, "byteLength": coordinates, "target": 34962},
            {"buffer": 0, "byteOffset": coordinates, "byteLength": indices, "target": 34963},
        ],
        "accessors": [
            {"bufferView": 0, "componentType": 5126, "count": len(points), "type": "VEC3",
             "min": list(map(min, zip(*points))), "max": list(map(max, zip(*points)))},
            {"bufferView": 1, "componentType": 5125, "count": 3*count, "type": "SCALAR"},
        ],
    }


def _json_block(points, count):
    blob = json.dumps(_descriptor(points, count), sort_keys=True, allow_nan=False,
                      separators=(",", ":")).encode("ascii")
    return blob + b" " * (-len(blob) % 4)


def _pack(points, faces):
    positions = b"".join(_XYZ.pack(*point) for point in points)
    triangles = b"".join(_TRI.pack(*face) for face in faces)
    joint = positions + triangles
    # glTF POSITION bounds must describe the actual serialized float32 values.
    rounded = list(_XYZ.iter_unpack(positions))
    doc = _json_block(rounded, len(faces))
    return (_HEADER.pack(b"glTF", 2, 28 + len(doc) + len(joint)) +
            _CHUNK.pack(len(doc), b"JSON") + doc + _CHUNK.pack(len(joint), b"BIN\0") + joint)


def _unpack(blob):
    if not 28 <= len(blob) <= LIMIT or _HEADER.unpack_from(blob) != (b"glTF", 2, len(blob)):
        raise ValueError("glb_header")
    n, kind = _CHUNK.unpack_from(blob, 12)
    if kind != b"JSON" or not 4 <= n <= 8192 or n % 4 or n + 28 > len(blob):
        raise ValueError("glb_json_size")
    binary, tag = _CHUNK.unpack_from(blob, 20+n)
    if tag != b"BIN\0" or binary + n + 28 != len(blob):
        raise ValueError("glb_bin_size")
    block = blob[20:20+n]
    try:
        root = json.loads(block.decode("ascii"))
        positions, indices = root["accessors"]
        v, i = positions["count"], indices["count"]
    except (TypeError, ValueError, KeyError, RecursionError) as error:
        raise ValueError("glb_accessors") from error
    if (type(v) is not int or type(i) is not int or not 3 <= v <= MAX_VERTICES
            or not 3 <= i <= 3*MAX_TRIANGLES or i % 3 or 12*v + 4*i != binary):
        raise ValueError("glb_count_bounds")
    data = memoryview(blob)[28+n:]
    points = list(_XYZ.iter_unpack(data[:12*v]))
    faces = list(_TRI.iter_unpack(data[12*v:]))
    if not all(math.isfinite(x) for p in points for x in p) or len(set(points)) != v:
        raise ValueError("invalid_or_collapsed_positions")
    if any(max(face) >= v for face in faces):
        raise ValueError("glb_index_out_of_bounds")
    # This also rejects transforms, duplicate JSON keys, URIs, additional
    # primitives and accessor offsets outside our own canonical layout.
    if block != _json_block(points, len(faces)):
        raise ValueError("not_generated_surface_profile")
    return points, faces


def _metrics(points, faces):
    # Reuse the existing edge-incidence, normal-drift and float32 guards.
    topo = _stl(_write_stl(points, faces), topology=True)
    metrics = _measure(points, faces, "m", topo["closed_oriented_edges"])
    for field in ("boundary_edges", "nonmanifold_edges", "inconsistent_edges",
                  "closed_oriented_edges", "self_intersections_checked"):
        metrics[field] = topo[field]
    return metrics


def _read(path):
    if path.is_symlink() or not path.is_file():
        raise ValueError("expected_local_regular_file")
    with path.open("rb") as f:
        data = f.read(LIMIT+1)
    if len(data) > LIMIT:
        raise ValueError("mesh_size_limit")
    return data


def inspect_glb(path):
    """Read only the canonical one-mesh GLB generated by this module."""
    data = _read(Path(path))
    return {**_metrics(*_unpack(data)), "sha256": _hash(data)}


def export_glb(source, destination, *, source_unit, source_up, surface_id=None):
    """Create a new GLB, reopen it and return a JSON-serializable QA record."""
    src, dst = Path(source), Path(destination)
    ext = src.suffix.casefold()
    if (ext not in (".obj", ".stl", ".ggb") or dst.suffix.casefold() != ".glb"
            or dst.is_symlink() or src.resolve() == dst.resolve()):
        raise ValueError("expected_source_and_new_glb")
    if source_unit not in _MM or source_up not in ("Y", "Z"):
        raise ValueError("explicit_unit_and_up_axis_required")
    raw = _read(src)
    details = {}
    if ext == ".ggb":
        vertices, faces, details = _sample_grid(raw, surface_id)
    else:
        if surface_id is not None:
            raise ValueError("surface_id_only_for_ggb")
        vertices, faces = _decode(raw, ext, source_unit)
    scale = _MM[source_unit] / 1000
    axes = ["+x", "+z", "-y"] if source_up == "Z" else ["+x", "+y", "+z"]
    oriented = [(x, z, -y) for x, y, z in vertices] if source_up == "Z" else vertices
    points = [tuple(x*scale for x in p) for p in oriented]
    if not faces or any(not math.isfinite(x) or abs(x) > 1e30 for p in points for x in p):
        raise ValueError("invalid_or_empty_source")
    intended = _metrics(points, faces)
    before = _measure(vertices, faces, source_unit, intended["closed_oriented_edges"])
    packed = _pack(points, faces)
    positions, indices = _unpack(packed)
    if indices != faces or any(not math.isclose(x, y, rel_tol=RTOL) for a, b in zip(points, positions)
                               for x, y in zip(a, b)):
        raise ValueError("position_or_index_mismatch")
    derived = _metrics(positions, indices)
    if before["incidence_sha256"] != derived["incidence_sha256"]:
        raise ValueError("topology_mismatch")
    for key, power in (("area", 2), ("algebraic_volume", 3)):
        if before[key] is not None and not math.isclose(
                before[key] * scale**power, derived[key], rel_tol=RTOL):
            raise ValueError("metric_drift")
    with dst.open("xb") as f:
        f.write(packed)
    after = inspect_glb(dst)
    if after != {**derived, "sha256": _hash(packed)} or _read(src) != raw:
        raise ValueError("disk_verification_failed")
    return {"schema": "tec.geometry.surface-glb.v1", "source_format": ext,
            "source_sha256": _hash(raw), "source_up": source_up, "target_up": "Y",
            "axis_mapping": axes, "scale_to_metres": scale, "relative_tolerance": RTOL,
            "before": before, "after": after, "index_stream_equal": True,
            "max_position_error_m": max(math.dist(a, b) for a, b in zip(points, positions)),
            "output_profile": "glTF 2.0 GLB / POSITION float32 / indices uint32 / TRIANGLES",
            "materials_exported": False, "normals_exported": False,
            "source_unchanged": True, "reimport_verified": True, **details}
