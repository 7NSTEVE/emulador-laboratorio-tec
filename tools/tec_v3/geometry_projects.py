"""Static projection of Fusion, GeoGebra and binary STL for the TEC corpus.

Usage: python -B tools/tec_v3/geometry_projects.py PATH [--output NEW.json]
STL edit: INPUT.stl --export-stl NEW.stl --source-unit mm --target-unit mm --scale 2 1 3
Inspection is read-only. Only the explicit edit command writes a binary STL.
Scales are positive factors about the origin. Header and attributes are opaque;
the report records declared units, not embedded units. No collision check.
A file path inspects one project; a directory inspects all supported samples.
The immutable archive is the backing store. Member ordinals + hashes locate data
without copying raw objects, paths, scripts or arbitrary XML into the report.
Fusion method 93 uses Python 3.14+ or the optional zstandard module on 3.11.
"""
from __future__ import annotations

import argparse
import ast
import collections
import hashlib
import io
import json
import math
from pathlib import Path
import re
import stat
import struct
import xml.etree.ElementTree as ET
import zipfile
import zlib

from cobertura_v3 import selected
from tec_inventory import Limits, Skip, member, preflight

EXTENSIONS = (".f3d", ".ggb", ".stl")
LIMITS = Limits(members=1024, member_bytes=32 << 20, expanded_bytes=96 << 20)
MAX_INPUT = 64 << 20
SCHEMA = "tec.geometry.v1"
XYZ = {"point": 2, "point3d": 3, "vector": 2, "vector3d": 3}


def _hash(data):
    return hashlib.sha256(data).hexdigest()


def _zstd(raw, info):
    """Read an ordinary single-frame Zstd member; no external extraction."""
    offset = info.header_offset
    magic, _, flags, method, _, _, crc, packed, size, n, m = struct.unpack_from(
        "<4s5H3I2H", raw, offset)
    start = offset + 30
    end = start + n + m + info.compress_size
    if (magic != b"PK\x03\x04" or method != 93 or flags != info.flag_bits or
            flags & ~0x800 or packed != info.compress_size or size != info.file_size
            or crc != info.CRC or end > len(raw) or end > info._end_offset
            or raw[start:start+n].decode("utf8" if flags & 0x800 else "cp437") != info.orig_filename):
        raise ValueError("unsupported_zstd_header")
    stream = raw[start+n+m:end]
    if hasattr(zipfile, "ZIP_ZSTANDARD"):
        from compression import zstd
        try:
            decoder = zstd.ZstdDecompressor(options={zstd.DecompressionParameter.window_log_max: 25})
            result = decoder.decompress(stream, size + 1)
            if not decoder.eof or decoder.unused_data:
                raise ValueError("bad_zstd_frame")
            return result
        except zstd.ZstdError:
            raise ValueError("bad_zstd_frame") from None
    try:
        import zstandard as zs
    except ImportError:
        raise ValueError("method_93_requires_python314_or_zstandard") from None
    try:
        frame = zs.get_frame_parameters(stream)
        if frame.window_size > LIMITS.member_bytes or zs.frame_content_size(stream) not in (-1, size):
            raise ValueError("zstd_frame_limit")
        return zs.ZstdDecompressor().decompress(stream, max_output_size=max(1, size), allow_extra_data=False)
    except zs.ZstdError:
        raise ValueError("bad_zstd_frame") from None


def _archive(raw, key):
    fp = io.BytesIO(raw)
    try:
        count = preflight(fp, len(raw), LIMITS)
        rows, payload, total = [], {}, 0
        with zipfile.ZipFile(fp) as z:
            if len(z.infolist()) != count:
                raise ValueError("directory_mismatch")
            for idx, info in enumerate(z.infolist()):
                if info.is_dir():
                    continue
                name = info.orig_filename
                row = member(key, idx, name, info.file_size)
                total += info.file_size
                if (row["unsafe_path"] or stat.S_ISLNK(info.external_attr >> 16)
                        or info.flag_bits & 1 or info.compress_type not in (0, 8, 93)):
                    raise ValueError("unsupported_member")
                if (total > LIMITS.expanded_bytes or info.file_size > LIMITS.member_bytes
                        or info.file_size > max(1, info.compress_size) * LIMITS.ratio):
                    raise ValueError("archive_limit")
                # Duplicate names must never silently select the last entry.
                canonical = name.replace("\\", "/").casefold()
                if canonical in payload:
                    raise ValueError("ambiguous_member")
                if info.compress_type == 93:
                    data = _zstd(raw, info)
                else:
                    data = z.read(info)
                if len(data) != info.file_size or zlib.crc32(data) != info.CRC:
                    raise ValueError("bad_member_integrity")
                row.update(method=info.compress_type, sha256=_hash(data))
                payload[canonical] = (idx, data)
                rows.append(row)
    except (Skip, zipfile.BadZipFile, zlib.error, EOFError, struct.error, NotImplementedError):
        raise ValueError("invalid_archive") from None
    return rows, payload


def _field(data, offset, encoding="ascii"):
    """Little-endian length-prefixed string in the observed Fusion manifests."""
    if offset + 4 > len(data):
        raise ValueError("short_manifest")
    count = struct.unpack_from("<I", data, offset)[0]
    end = offset + 4 + count * (2 if encoding == "utf-16le" else 1)
    if end > len(data) or count > 1024:
        raise ValueError("manifest_field_bounds")
    return data[offset+4:end].decode(encoding), end


def _fusion(payload):
    try:
        root_id, root = payload["manifest.dat"]
        version, offset = _field(root, 0)
        family, offset = _field(root, offset)
        kind, _ = _field(root, offset, "utf-16le")
    except KeyError:
        raise ValueError("missing_fusion_manifest") from None
    if (not re.fullmatch(r"\d+(?:-\d+){3}", version) or family != "FusionDocType"
            or kind.casefold() != ".f3d"):
        raise ValueError("not_a_fusion_document")
    assets, relations, breps = [], [], []
    for name, (idx, data) in payload.items():
        if not name.endswith("/manifest.dat"):
            continue
        if len(assets) >= 32:
            raise ValueError("fusion_asset_limit")
        label, position = _field(data, 0, "utf-16le")
        guid, position = _field(data, position, "utf-16le")
        if label != "FusionAssetName" or not re.fullmatch(r"[\da-fA-F]{8}(?:-[\da-fA-F]{4}){3}-[\da-fA-F]{12}", guid):
            raise ValueError("unsupported_fusion_asset")
        ref = struct.pack("<I", len(guid)) + guid.encode("utf-16le")
        relations.append(dict(source=root_id, target=idx, kind="asset_guid",
                              status="resolved" if ref in root else "unlinked"))
        segments = []
        parent = name.rsplit("/", 1)[0] + "/"
        for segment in ("FusionACTSegmentType", "FusionBrowserSegmentType", "FusionDesignSegmentType"):
            if struct.pack("<I", len(segment)) + segment.encode() not in data:
                continue
            pairs = sorted({path.rsplit("/", 1)[0] for path in payload
                            if re.fullmatch(re.escape(parent + segment.casefold()) + r"\d+/(?:bulk|meta)stream\.dat", path)})
            if not pairs:
                relations.append(dict(source=idx, target=None, kind=segment, status="missing"))
            for prefix in pairs:
                meta, meta_bytes = payload.get(prefix+"/metastream.dat", (None, b""))
                bulk, _ = payload.get(prefix+"/bulkstream.dat", (None, b""))
                correct = meta is not None and _field(meta_bytes, 0)[0] == segment
                segments.append(dict(type=segment, meta=meta, bulk=bulk))
                relations.append(dict(source=idx, target=meta, kind=segment,
                                      status="resolved" if correct else "missing_or_mismatched"))
                relations.append(dict(source=meta, target=bulk, kind="paired_stream",
                                      status="resolved" if correct and bulk is not None else "missing_or_mismatched"))
        assets.append(dict(member=idx, segments=segments))
    for name, (idx, data) in payload.items():
        if name.endswith((".smb", ".smbh")):
            breps.append(dict(member=idx, asm_signature=data.startswith(b"ASM BinaryFile"),
                              kind=Path(name).suffix, editable=False))
    return dict(manifest_version=version, assets=assets, relations=relations, brep_streams=breps,
                projection="manifest_links_only", geometry_decoded=False,
                unresolved=sum(edge["status"] != "resolved" for edge in relations))


def _scalar(value):
    if type(value) not in (int, float) or not math.isfinite(value) or abs(value) > 1e100:
        raise ValueError("not_a_bounded_scalar")
    return float(value)


def _minus(a, b):
    if not isinstance(a, tuple) or not isinstance(b, tuple) or len(a) != len(b):
        raise ValueError("vector_dimensions")
    return tuple(_scalar(i-j) for i, j in zip(a, b))


def _cross(u, v):
    if len(u) != 3 or len(v) != 3:
        raise ValueError("cross_dimension")
    a, b, c = u
    d, e, f = v
    return tuple(_scalar(x) for x in (b*f-c*e, c*d-a*f, a*e-b*d))


def _expr(text):
    """Parse a deliberately small expression grammar. No eval/exec, no script runtime."""
    if len(text) > 768 or not re.fullmatch(r"[\w\s.,()+*/{}^\-\u2297]+", text):
        raise ValueError("expression_outside_subset")
    text = re.sub(r"_\{(\d+)\}", r"_sub_\1", text)
    try:
        tree = ast.parse(text.strip().replace("^", "**").replace("\u2297", "@"), mode="eval")
    except (SyntaxError, RecursionError, OverflowError):
        raise ValueError("bad_expression") from None
    if sum(1 for _ in ast.walk(tree)) > 96:
        raise ValueError("expression_limit")
    return tree.body


def _calculate(node, values):
    if isinstance(node, ast.Name):
        if node.id == "pi":
            return math.pi
        return values[node.id]
    if isinstance(node, ast.Constant):
        return _scalar(node.value)
    if isinstance(node, ast.Tuple) and len(node.elts) in (2, 3):
        return tuple(_scalar(_calculate(x, values)) for x in node.elts)
    if isinstance(node, ast.UnaryOp) and isinstance(node.op, (ast.UAdd, ast.USub)):
        a = _calculate(node.operand, values)
        return a if isinstance(node.op, ast.UAdd) else tuple(-v for v in a) if isinstance(a, tuple) else -a
    if (isinstance(node, ast.Call) and isinstance(node.func, ast.Name)
            and len(node.args) == 1 and not node.keywords and node.func.id in ("sin", "cos", "sqrt")):
        return _scalar(getattr(math, node.func.id)(_scalar(_calculate(node.args[0], values))))
    if not isinstance(node, ast.BinOp):
        raise ValueError("unsupported_expression")
    a, b = _calculate(node.left, values), _calculate(node.right, values)
    if isinstance(a, tuple) or isinstance(b, tuple):
        if isinstance(node.op, ast.Mult) and isinstance(a, tuple) != isinstance(b, tuple):
            factor, vector = (b, a) if isinstance(a, tuple) else (a, b)
            return tuple(_scalar(factor * v) for v in vector)
        if isinstance(node.op, ast.MatMult) and isinstance(a, tuple) and isinstance(b, tuple):
            return _cross(a, b)
        if isinstance(node.op, ast.Sub):
            return _minus(a, b)
        if isinstance(node.op, ast.Add) and isinstance(b, tuple):
            return _minus(a, tuple(-x for x in b))
        raise ValueError("unsupported_vector_operation")
    if isinstance(node.op, ast.Add):
        return _scalar(a+b)
    if isinstance(node.op, ast.Sub):
        return _scalar(a-b)
    if isinstance(node.op, ast.Mult):
        return _scalar(a*b)
    if isinstance(node.op, ast.Div):
        return _scalar(a/b)
    if isinstance(node.op, ast.Pow) and b.is_integer() and abs(b) <= 12:
        return _scalar(a**b)
    raise ValueError("unsupported_operation")


def _label(text):
    return re.sub(r"_\{(\d+)\}", r"_sub_\1", text or "")


def _compile_scene(root):
    construction = root.find("construction")
    if construction is None or len(construction) > 1024:
        raise ValueError("construction_limit")
    objects, definitions, initial, sliders = {}, {}, {}, {}
    for position, el in enumerate(construction):
        if el.tag == "element":
            label = _label(el.get("label"))
            if not label or label in objects or len(label) > 96:
                raise ValueError("ambiguous_label")
            etype = el.get("type", "")
            record = {"id": position, "type": etype if etype.isalnum() and len(etype) <= 32 else "other"}
            objects[label] = record
            animation = el.find("animation")
            if animation is not None:
                record["animation"] = {
                    "playing": animation.get("playing") == "true",
                    "speed": animation.get("speed") if re.fullmatch(
                        r"-?\d{1,6}(\.\d{1,9})?", animation.get("speed", "")) else None,
                    "type": animation.get("type") if animation.get("type") in ("0", "1", "2", "3") else None,
                }
            slider = el.find("slider")
            if slider is not None and etype == "numeric" and el.find("value") is not None:
                try:
                    low = _scalar(_calculate(_expr(slider.get("min", "")), {}))
                    high = _scalar(_calculate(_expr(slider.get("max", "")), {}))
                    current = _scalar(float(el.find("value").get("val", "nan")))
                    if not low <= current <= high:
                        raise ValueError("invalid_interval")
                    sliders[label] = (low, high, current)
                except (ArithmeticError, ValueError, KeyError):
                    record["slider"] = "unsupported"
            xyz = el.find("coords")
            if xyz is not None and etype in XYZ:
                dim = XYZ[etype]
                try:
                    coords = tuple(_scalar(float(xyz.get(k, "nan"))) for k in "xyz"[:dim])
                    scale = _scalar(float(xyz.get("xyzw"[dim], "nan")))
                    if scale == 0 and etype.startswith("vector"):
                        initial[label] = coords
                    elif scale != 0 and etype.startswith("point"):
                        initial[label] = tuple(_scalar(x/scale) for x in coords)
                except (ValueError, ArithmeticError):
                    pass
        elif el.tag == "expression":
            label = _label(el.get("label"))
            if label in definitions:
                raise ValueError("duplicate_definition")
            definitions[label] = ("expression", [el.get("exp", "")])
        elif el.tag == "command":
            source, dest = el.find("input"), el.find("output")
            if source is None or dest is None:
                continue
            if len(source.attrib) > 32 or len(dest.attrib) > 32:
                raise ValueError("command_limit")
            inputs = [source.get("a" + str(i), "") for i in range(len(source.attrib))]
            for out in dest.attrib.values():
                label = _label(out)
                if label in definitions:
                    raise ValueError("duplicate_definition")
                definitions[label] = (el.get("name", ""), inputs)
    compiled = {}
    for label, record in objects.items():
        if label in sliders:
            low, high, current = sliders[label]
            record["slider"] = {"min": low, "max": high, "current": current}
            continue
        op, inputs = definitions.get(label, ("", []))
        if op != "expression":
            record["depends_on"] = sorted({objects[_label(x)]["id"] for x in inputs if _label(x) in objects})
        surface = op == "Surface" and record["type"] == "surfacecartesian3d" and len(inputs) == 9
        if not surface and (record["type"] not in XYZ or not ((op == "expression" and len(inputs) == 1)
                or (op == "Vector" and len(inputs) in (1, 2) and record["type"].startswith("vector")))):
            record["state"] = "opaque"
            continue
        try:
            trees = [_expr(s) for s in inputs]
        except ValueError:
            record["state"] = "opaque_expression"
            continue
        deps = {n.id for t in trees for n in ast.walk(t)
                if isinstance(n, ast.Name) and n.id not in {"sin", "cos", "sqrt", "pi"}}
        if surface:
            if not all(isinstance(trees[i], ast.Name) for i in (3, 6)) or trees[3].id == trees[6].id:
                record["state"] = "opaque_surface"
                continue
            deps -= {trees[3].id, trees[6].id}
        record["depends_on"] = sorted(objects[name]["id"] for name in deps if name in objects)
        if deps - objects.keys():
            record["state"] = "unresolved_reference"
            continue
        compiled[label] = (op, trees)
    return objects, compiled, initial, sliders


def _surface(forms, values):
    """Sample a 3x3 parameter grid, not a triangulation or cached mesh."""
    u0, u1, v0, v1 = (_scalar(_calculate(forms[i], values)) for i in (4, 5, 7, 8))
    samples = []
    for u in (u0, (u0 + u1) / 2, u1):
        for v in (v0, (v0 + v1) / 2, v1):
            env = {**values, forms[3].id: u, forms[6].id: v}
            samples.append([_scalar(_calculate(expr, env)) for expr in forms[:3]])
    return {"domain": [u0, u1, v0, v1], "ordered": u0 <= u1 and v0 <= v1, "grid": samples}


def _evaluate(objects, compiled, values):
    values = dict(values)
    pending = set(compiled)
    for _ in range(len(compiled)):
        before = len(pending)
        for name in sorted(pending):
            op, forms = compiled[name]
            try:
                if op == "Surface":
                    values[name] = _surface(forms, values)
                    pending.remove(name)
                    continue
                args = [_calculate(x, values) for x in forms]
                result = _minus(args[1], args[0]) if op == "Vector" and len(args) == 2 else args[0]
                if isinstance(result, tuple) and len(result) == XYZ[objects[name]["type"]]:
                    values[name] = result
            except KeyError:
                continue
            except (ArithmeticError, ValueError, TypeError):
                pass
            pending.remove(name)
        if before == len(pending):
            break
    return values


def _geogebra(payload):
    if "geogebra.xml" not in payload:
        raise ValueError("missing_geogebra_xml")
    ordinal, xml = payload["geogebra.xml"]
    if len(xml) > 2 << 20 or b"\0" in xml or re.search(rb"<!\s*(DOCTYPE|ENTITY)", xml, re.I):
        raise ValueError("unsafe_or_oversize_xml")
    try:
        root = ET.fromstring(xml.decode("utf-8-sig"))
    except ET.ParseError:
        raise ValueError("invalid_xml") from None
    if root.tag != "geogebra" or not re.fullmatch(r"\d+(?:\.\d+){1,3}", root.get("format", "")):
        raise ValueError("not_geogebra")
    objects, compiled, initial, sliders = _compile_scene(root)
    if len(sliders) > 32 or len(compiled) > 128:
        raise ValueError("dynamic_model_limit")
    defaults = {name: s[2] for name, s in sliders.items()}
    baseline = _evaluate(objects, compiled, defaults)
    for key in compiled:
        record = objects[key]
        if key not in baseline:
            record["state"] = "unsupported_or_blocked"
        elif compiled[key][0] == "Surface":
            record["state"] = "surface_grid_only"
            record["sample"] = baseline[key]
        elif key not in initial:
            record["state"] = "computed_no_cached_coordinates"
        else:
            record["coordinates"] = list(baseline[key])
            err = math.dist(initial[key], baseline[key])
            record["coordinate_error"] = err
            record["state"] = "matches_cache" if err <= 1e-7 else "cache_mismatch"
    traces = []
    for name, (lo, hi, current) in sliders.items():
        # A declarative parameter sweep is not an emulation of animation timing.
        ticks = [lo, (lo+hi)/2, hi] + [lo+(hi-lo)*n/11 for n in range(1, 11)] + [current]
        samples, surfaces, affected = [], [], set()
        for x in ticks:
            computed = _evaluate(objects, compiled, {**defaults, name: x})
            sample = {str(objects[k]["id"]): list(v) for k, v in computed.items() if k in compiled and isinstance(v, tuple)}
            surfaces.append({str(objects[k]["id"]): v for k, v in computed.items() if isinstance(v, dict)})
            samples.append(sample)
            affected.update(objects[k]["id"] for k in compiled if computed.get(k) != baseline.get(k))
        traces.append({"slider": objects[name]["id"], "values": ticks, "coordinates": samples,
                       "surface_grids": surfaces, "affected": sorted(affected),
                       "reset_verified": computed == baseline and all(k in computed for k in compiled)})
    version = root.get("version", "")
    return {"projection": "declarative_points_vectors_surface_grids", "timing_emulated": False, "xml_member": ordinal,
            "format": root.get("format"), "version": version if re.fullmatch(r"\d+(\.\d+)*", version) else None,
            "objects": list(objects.values()), "states": dict(collections.Counter(
                row.get("state", "slider") if "state" in row or "slider" in row else "other"
                for row in objects.values())), "traces": traces,
            "script_members_not_executed": sum(path.endswith(".js") for path in payload)}


def _stl(raw, *, topology=False):
    incidence = hashlib.sha256() if topology else None
    if len(raw) < 84:
        raise ValueError("short_stl")
    count = struct.unpack_from("<I", raw, 80)[0]
    if not 0 < count <= 200000 or len(raw) != 84 + count * 50:
        raise ValueError("only_exact_binary_stl_supported")
    vertices, edges, balance = {}, collections.Counter(), collections.Counter()
    area, volumes, degenerate, reversed_normals = [], [], 0, 0
    for item in struct.iter_unpack("<12fH", memoryview(raw)[84:]):
        if not all(math.isfinite(n) for n in item[:12]):
            raise ValueError("nonfinite_stl")
        normal, a, b, c = item[:3], item[3:6], item[6:9], item[9:12]
        if not vertices:
            origin = a
        ids = [vertices.setdefault(v, len(vertices)) for v in (a, b, c)]
        if incidence is not None:
            incidence.update(struct.pack("<3I", *ids))
        for i, j in zip(ids, ids[1:] + ids[:1]):
            key = (min(i, j), max(i, j))
            edges[key] += 1
            balance[key] += 1 if i < j else -1
        cross = _cross(_minus(b, a), _minus(c, a))
        size = math.hypot(*cross)
        degenerate += size == 0
        reversed_normals += sum(v*w for v, w in zip(cross, normal)) < 0
        area.append(size * .5)
        volumes.append(sum(v*w for v, w in zip(cross, _minus(a, origin))) / 6)
    boundary = sum(n == 1 for n in edges.values())
    nonmanifold = sum(n > 2 for n in edges.values())
    winding = sum(n == 2 and balance[k] != 0 for k, n in edges.items())
    closed = not (boundary or nonmanifold or winding or degenerate)
    return dict(projection="binary_stl_mesh", units="unspecified", triangles=count, vertices=len(vertices),
                area=math.fsum(area), boundary_edges=boundary, nonmanifold_edges=nonmanifold,
                inconsistent_edges=winding, degenerate_faces=degenerate, reversed_normals=reversed_normals,
                closed_oriented_edges=closed, self_intersections_checked=False,
                algebraic_volume=abs(math.fsum(volumes)) if closed else None,
                bounds=[[min(axis), max(axis)] for axis in zip(*vertices)],
                **({"incidence_sha256": incidence.hexdigest()} if incidence is not None else {}))


_MM = {"mm": 1.0, "cm": 10.0, "m": 1000.0, "in": 25.4}
_STL_FACE = struct.Struct("<12fH")
_VOLUME_RTOL = 1e-5


def _edit_stl(raw, source_unit, target_unit, scale):
    """Diagonal scaling about (0,0,0); STL carries no trustworthy units."""
    if source_unit not in _MM or target_unit not in _MM:
        raise ValueError("explicit_stl_units_required")
    if len(scale) != 3 or any(_scalar(x) <= 0 for x in scale):
        raise ValueError("positive_stl_scale_required")
    conversion = _MM[source_unit] / _MM[target_unit]
    factors = [conversion * x for x in scale]
    if not all(0 < x <= 1e30 for x in factors):
        raise ValueError("invalid_stl_factor")

    initial = _stl(raw, topology=True)
    edited = bytearray(raw)  # retain the 80-byte header, face count and attribute words
    for pos in range(84, len(raw), _STL_FACE.size):
        face = _STL_FACE.unpack_from(raw, pos)
        if len(set(factors)) > 1 and any(face[:3]):
            # Transform nonzero normals by inverse transpose, not like points.
            n = [x / factor for x, factor in zip(face[:3], factors)]
            length = math.hypot(*n)
            if not math.isfinite(length) or length == 0:
                raise ValueError("invalid_stl_normal")
            struct.pack_into("<3f", edited, pos, *(x/length for x in n))
        points = [x * factors[i % 3] for i, x in enumerate(face[3:12])]
        try:
            struct.pack_into("<9f", edited, pos+12, *points)
        except OverflowError:
            raise ValueError("coordinate_out_of_range") from None

    result = bytes(edited)
    after = _stl(result, topology=True)
    # Count equality alone cannot detect a change in shared-vertex connectivity.
    for field in ("incidence_sha256", "vertices", "triangles", "degenerate_faces",
                  "boundary_edges", "nonmanifold_edges", "inconsistent_edges", "reversed_normals"):
        if initial[field] != after[field]:
            raise ValueError("stl_topology_or_orientation_changed")
    if raw[:84] != result[:84] or raw[132::50] != result[132::50] or raw[133::50] != result[133::50]:
        raise ValueError("stl_metadata_changed")
    expected = None
    if initial["algebraic_volume"] is not None:
        expected = initial["algebraic_volume"] * math.prod(factors)
        if not math.isclose(after["algebraic_volume"], expected, rel_tol=_VOLUME_RTOL):
            raise ValueError("stl_algebraic_volume_mismatch")
    return result, {
        "schema": "tec.geometry.stl-edit.v1", "format": "binary_stl_float32",
        "source_unit_declared": source_unit, "target_unit_declared": target_unit,
        "units_embedded": False, "scale_xyz": list(scale), "coordinate_factors": factors,
        "pivot": [0, 0, 0], "source_sha256": _hash(raw), "output_sha256": _hash(result),
        "before": initial, "after": after, "topology_preserved": True,
        "header_and_attributes_preserved": True, "expected_algebraic_volume": expected,
        "volume_rtol": _VOLUME_RTOL, "volume_checked": expected is not None,
        "physical_volume_certified": False, "parity_tested": False,
    }


def transform_stl(source, destination, *, source_unit, target_unit, scale):
    """Export only to a new STL, then reopen it. Never modify the input mesh."""
    source, destination = Path(source), Path(destination)
    if (source.suffix.casefold() != ".stl" or destination.suffix.casefold() != ".stl"
            or source.is_symlink() or not source.is_file() or destination.is_symlink()
            or destination.resolve() == source.resolve()):
        raise ValueError("expected_distinct_stl_paths")
    with source.open("rb") as f:
        # At most 200,000 50-byte facets plus the binary header.
        raw = f.read(84 + 200000 * _STL_FACE.size + 1)
    edited, report = _edit_stl(raw, source_unit, target_unit, scale)
    with destination.open("xb") as f:
        f.write(edited)
    reopened = inspect(destination)
    metrics = {k: v for k, v in report["after"].items() if k != "incidence_sha256"}
    if (reopened["sha256"] != report["output_sha256"] or reopened["model"] != metrics
            or source.stat().st_size != len(raw) or source.read_bytes() != raw):
        raise ValueError("stl_roundtrip_failed")
    return {**report, "reimport_verified": True, "source_unchanged": True, "native_writer": True}


def inspect(path):
    path = Path(path)
    ext = path.suffix.casefold()
    if ext not in EXTENSIONS or not path.is_file() or path.is_symlink():
        raise ValueError("unsupported_input")
    with path.open("rb") as f:
        raw = f.read(MAX_INPUT+1)
    if len(raw) > MAX_INPUT:
        raise ValueError("input_limit")
    key = _hash(raw)
    if ext == ".stl":
        rows, model = [], _stl(raw)
    else:
        rows, payload = _archive(raw, key)
        model = (_geogebra if ext == ".ggb" else _fusion)(payload)
    return dict(schema=SCHEMA, kind=ext, sha256=key, size=len(raw), members=rows,
                model=model, original_backed=True, native_writer=False, parity_tested=False)


def corpus(root):
    root = Path(root)
    if not root.is_dir() or root.is_symlink():
        raise ValueError("not_a_local_directory")
    summary, projects = {}, []
    for ext in EXTENSIONS:
        tally = collections.Counter(files=0, inspected=0, failed=0, members=0)
        for path in selected(root, ext):
            tally["files"] += 1
            identifier = _hash(path.relative_to(root).as_posix().encode("utf8"))
            try:
                entry = inspect(path)
            except (OSError, ValueError, RuntimeError, OverflowError, struct.error) as error:
                reason = str(error) if type(error) is ValueError and re.fullmatch(r"[a-z0-9_]{1,80}", str(error)) else type(error).__name__
                projects.append(dict(id=identifier, kind=ext, error=reason))
                tally["failed"] += 1
                continue
            model = entry["model"]
            tally["inspected"] += 1
            tally["members"] += len(entry["members"])
            if ext == ".ggb":
                tally["objects"] += len(model["objects"])
                tally["cache_matches"] += model["states"].get("matches_cache", 0)
                tally["slider_traces"] += len(model["traces"])
                tally["slider_resets_verified"] += sum(t["reset_verified"] for t in model["traces"])
                tally["surface_grids"] += model["states"].get("surface_grid_only", 0)
                tally["opaque_objects"] += model["states"].get("opaque", 0)
                tally["script_members_not_executed"] += model["script_members_not_executed"]
            elif ext == ".f3d":
                tally["asset_manifests"] += len(model["assets"])
                tally["relationships"] += len(model["relations"])
                tally["unresolved"] += model["unresolved"]
                tally["brep_streams"] += len(model["brep_streams"])
            else:
                tally["triangles"] += model["triangles"]
                tally["boundary_edges"] += model["boundary_edges"]
                tally["nonmanifold_edges"] += model["nonmanifold_edges"]
            projects.append({**entry, "id": identifier})
        summary[ext] = dict(tally)
    return {"schema": SCHEMA, "summary": summary, "projects": projects}


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("source", type=Path)
    p.add_argument("--output", type=Path)
    p.add_argument("--export-stl", type=Path, metavar="NEW.stl",
                   help="export a new binary mesh, requires both units and --scale")
    p.add_argument("--source-unit", choices=_MM)
    p.add_argument("--target-unit", choices=_MM)
    p.add_argument("--scale", type=float, nargs=3, metavar=("X", "Y", "Z"),
                   help="positive multipliers about the origin, prior to unit conversion")
    args = p.parse_args()
    edits = (args.source_unit, args.target_unit, args.scale)
    if args.export_stl and not all(edits) or not args.export_stl and any(edits):
        p.error("use --export-stl, --source-unit, --target-unit and --scale together")
    try:
        if args.export_stl:
            if args.output and (args.output.exists() or args.output.is_symlink()
                                or not args.output.parent.is_dir()
                                or args.output.resolve() == args.export_stl.resolve()):
                p.error("choose a separate new JSON report path")
            report = transform_stl(args.source, args.export_stl, source_unit=args.source_unit,
                                   target_unit=args.target_unit, scale=args.scale)
        else:
            report = corpus(args.source) if args.source.is_dir() else inspect(args.source)
        if args.output:
            with args.output.open("x", encoding="utf8", newline="\n") as f:
                json.dump(report, f, sort_keys=True, ensure_ascii=True, allow_nan=False, indent=2)
                f.write("\n")
    except (OSError, ValueError, RuntimeError, OverflowError, struct.error) as error:
        p.error(str(error))
    print(json.dumps(report.get("summary", report) if args.output else report,
                     sort_keys=True, ensure_ascii=True, allow_nan=False))
    return int("summary" in report and (not report["projects"] or any(
        r["failed"] for r in report["summary"].values())))


if __name__ == "__main__":
    raise SystemExit(main())
