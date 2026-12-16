"""Edit one free slider in the supported declarative subset of GeoGebra 5.0.

Select the construction ordinal from geometry_projects.inspect (...objects[].id).
A new ZIP is produced without running scripts or refreshing thumbnails. Only the
selected numeric value and dependent coordinate caches are patched in the XML.
The original resource records (including compressed bytes) are compared exactly.
"""
from __future__ import annotations

import argparse
import io
import json
from pathlib import Path
import re
import struct
from xml.parsers import expat
import xml.etree.ElementTree as ET
import zipfile
import zlib

from geometry_projects import (MAX_INPUT, _archive, _compile_scene, _evaluate,
                               _geogebra, _hash, _label, _scalar, inspect)


# No update listeners, constrained points, scripts or composite commands.
_ALLOWED = {"construction", "expression", "command", "input", "output", "element",
            "coords", "value", "slider", "animation", "show", "layer", "labelMode",
            "objColor", "lineStyle", "pointSize", "pointStyle", "coordStyle"}
_NUMERIC = re.compile(rb"""\s(val|[xyzw])\s*=\s*(["'])([+\-0-9.eE]+)\2""")


def _attribute_positions(xml):
    """Locate real tags, not text inside comments, escaped strings or CDATA."""
    parser = expat.ParserCreate("UTF-8")
    stack, positions = [], {}

    def visit(name, attrs):
        if len(stack) > 128:
            raise ValueError("xml_depth_limit")
        if (name in ("value", "coords") and
                [x[0] for x in stack] == ["geogebra", "construction", "element"]):
            label = _label(stack[-1][1])
            start = parser.CurrentByteIndex
            end = xml.find(b">", start, start + 1024)
            if end < 0:
                raise ValueError("attribute_bounds")
            seen = set()
            for match in _NUMERIC.finditer(xml, start, end):
                char = match[1].decode("ascii")
                key = label, char
                if key in positions or attrs.get(char) != match[3].decode("ascii"):
                    raise ValueError("ambiguous_attribute")
                positions[key] = match.span(3)
                seen.add(char)
            if seen != set(attrs):
                raise ValueError("unsupported_attribute")
        stack.append((name, attrs.get("label")))

    # _geogebra has already rejected DTDs and oversized/non-UTF-8 input.
    parser.StartElementHandler = visit
    parser.EndElementHandler = lambda _: stack.pop()
    try:
        parser.Parse(xml, True)
    except expat.ExpatError:
        raise ValueError("invalid_xml") from None
    return positions


def _patch_scene(xml, model, slider_id, value):
    if (model["format"] != "5.0" or
            set(model["states"]) - {"matches_cache", "slider", "surface_grid_only"}):
        raise ValueError("unsupported_scene_or_stale_cache")
    root = ET.fromstring(xml.decode("utf-8-sig"))
    scenes = root.findall("construction")
    if len(scenes) != 1 or any(el.tag not in _ALLOWED for el in scenes[0].iter()):
        raise ValueError("unsupported_construction")
    scene = scenes[0]
    objects, compiled, initial, sliders = _compile_scene(root)
    target = next((k for k in sliders if objects[k]["id"] == slider_id), None)
    if target is None:
        raise ValueError("not_a_free_slider")
    for node in scene:
        if node.tag == "expression" and _label(node.get("label")) not in compiled:
            raise ValueError("derived_value_not_editable")
        if node.tag == "command":
            outputs = node.findall("output")
            if (node.get("name") not in ("Vector", "Surface") or len(outputs) != 1
                    or len(outputs[0].attrib) != 1 or _label(outputs[0].get("a0")) not in compiled):
                raise ValueError("unsupported_command")
        if node.tag == "element" and _label(node.get("label")) in sliders:
            if len(node.findall("slider")) != 1 or len(node.findall("value")) != 1:
                raise ValueError("ambiguous_slider")
    low, high, current = sliders[target]
    value = _scalar(value)
    if not low <= value <= high or value == current:
        raise ValueError("unchanged_or_out_of_range")

    defaults = {key: s[2] for key, s in sliders.items()}
    expected = _evaluate(objects, compiled, {**defaults, target: value})
    original = _evaluate(objects, compiled, defaults)
    if set(expected) != set(objects) or set(original) != set(objects):
        raise ValueError("unresolved_dependency")
    changes = {(target, "val"): value}
    affected, grids = [], []
    for key, (op, _) in compiled.items():
        old, new = original[key], expected[key]
        if op == "Surface":
            if not old["ordered"] or not new["ordered"]:
                raise ValueError("unsupported_surface_domain")
            if old != new:
                grids.append(objects[key]["id"])
            continue
        if old == new:
            continue
        pos = objects[key]["id"]
        coords = scene[pos].find("coords")
        # Preserve homogeneous coordinates; vector w/z is zero by convention.
        if coords is None or len(scene[pos].findall("coords")) != 1:
            raise ValueError("missing_coordinate_cache")
        scale = _scalar(float(coords.get("xyzw"[len(new)], "nan"))) or 1.0
        for axis, before, after in zip("xyz", initial[key], new):
            if before != after:
                changes[key, axis] = _scalar(after * scale)
        affected.append({"id": pos, "before": list(old), "after": list(new)})

    spans = _attribute_positions(xml)
    if changes.keys() - spans.keys():
        raise ValueError("missing_numeric_attribute")
    edits = sorted((spans[key], repr(x).encode("ascii")) for key, x in changes.items())
    output, cursor = bytearray(), 0
    for (start, end), data in edits:
        output.extend(xml[cursor:start])
        output.extend(data)
        cursor = end
    output.extend(xml[cursor:])
    return bytes(output), {
        "slider_id": slider_id, "before": current, "after": value,
        "numeric_attributes_patched": len(edits), "affected_coordinates": affected,
        "changed_surface_grids": grids,
    }


def _repack(raw, ordinal, xml):
    """Patch one ordinary ZIP32 entry. All other local records stay verbatim."""
    with zipfile.ZipFile(io.BytesIO(raw)) as z:
        entries, central = z.infolist(), z.start_dir
    info = entries[ordinal]
    if (info.orig_filename != "geogebra.xml" or info.compress_type not in (0, 8)
            or info.flag_bits & ~0x80E or info.extra or any(i.is_dir() for i in entries)):
        raise ValueError("unsupported_zip_layout")
    base = info.header_offset
    magic, _, flags, method, _, _, crc, size, length, n, m = struct.unpack_from("<4s5H3I2H", raw, base)
    start = base + 30 + n + m
    end = start + info.compress_size
    old = info.CRC, info.compress_size, info.file_size
    if (magic != b"PK\x03\x04" or flags != info.flag_bits or method != info.compress_type
            or m or ((crc, size, length) != old and not (flags & 8 and not (crc or size or length)))):
        raise ValueError("unsupported_local_header")
    if method == 8:
        compressor = zlib.compressobj(wbits=-15)
        packed = compressor.compress(xml) + compressor.flush()
    else:
        packed = xml
    new = zlib.crc32(xml), len(packed), len(xml)
    header = bytearray(raw[:start])
    trailer = raw[end:info._end_offset]
    if flags & 8:
        if len(trailer) not in (12, 16) or trailer[:-12] not in (b"", b"PK\x07\x08"):
            raise ValueError("unsupported_descriptor")
        if struct.unpack("<III", trailer[-12:]) != old:
            raise ValueError("bad_descriptor")
        trailer = trailer[:-12] + struct.pack("<III", *new)
    elif trailer:
        raise ValueError("unknown_zip_padding")
    if not flags & 8 or (crc, size, length) == old:
        struct.pack_into("<III", header, base + 14, *new)
    delta = len(packed) - info.compress_size
    tail, pos = bytearray(raw[central:]), 0
    for idx, other in enumerate(entries):
        if struct.unpack_from("<I", tail, pos + 42)[0] != other.header_offset:
            raise ValueError("unexpected_header_offset")
        if idx == ordinal:
            struct.pack_into("<III", tail, pos + 16, *new)
        elif other.header_offset > base:
            struct.pack_into("<I", tail, pos + 42, other.header_offset + delta)
        pos += 46 + sum(struct.unpack_from("<3H", tail, pos + 28))
    if tail[pos:pos+4] != b"PK\x05\x06":
        raise ValueError("expected_zip32_directory")
    struct.pack_into("<I", tail, pos + 16, central + delta)
    output = b"".join((header, packed, trailer, raw[info._end_offset:central], tail))
    if len(output) > MAX_INPUT:
        raise ValueError("output_limit")
    for idx, other in enumerate(entries):
        if idx != ordinal:
            a, b = other.header_offset, other._end_offset
            shift = delta if a > base else 0
            if raw[a:b] != output[a+shift:b+shift]:
                raise ValueError("resource_record_changed")
    return output


def edit_bytes(raw, slider_id, value):
    """Validate, edit and verify in memory before opening a new destination."""
    if len(raw) > MAX_INPUT or type(slider_id) is not int:
        raise ValueError("invalid_input")
    rows, members = _archive(raw, _hash(raw))
    before = _geogebra(members)
    ordinal, xml = members["geogebra.xml"]
    changed, edit = _patch_scene(xml, before, slider_id, value)
    packed = _repack(raw, ordinal, changed)
    new_rows, new_members = _archive(packed, _hash(packed))
    if set(members) != set(new_members) or new_members["geogebra.xml"] != (ordinal, changed):
        raise ValueError("member_inventory_changed")
    kept = []
    for name, original in members.items():
        if name == "geogebra.xml":
            continue
        if new_members[name] != original:
            raise ValueError("resource_payload_changed")
        kept.append({"ordinal": original[0], "sha256": rows[original[0]]["sha256"]})
    after = _geogebra(new_members)
    modified = {row["id"]: row["after"] for row in edit["affected_coordinates"]}
    if before["states"] != after["states"] or len(before["objects"]) != len(after["objects"]):
        raise ValueError("invalid_reimport_state")
    for left, right in zip(before["objects"], after["objects"]):
        key = left["id"]
        if key == slider_id:
            if right["slider"]["current"] != value:
                raise ValueError("slider_mismatch")
        elif key in modified:
            if right.get("coordinates") != modified[key] or right.get("state") != "matches_cache":
                raise ValueError("dependency_mismatch")
        elif key not in edit["changed_surface_grids"] and left != right:
            raise ValueError("unexpected_change")
    return packed, {
        "schema": "tec.geometry.ggb-edit.v1", "format": after["format"],
        "source_sha256": _hash(raw), "output_sha256": _hash(packed),
        "changed_member": {"ordinal": ordinal, "old_sha256": rows[ordinal]["sha256"],
                           "new_sha256": new_rows[ordinal]["sha256"]},
        "unchanged_members": kept, "untouched_local_records_byte_equal": True,
        "states": after["states"], "edit": edit, "reimport_verified": True,
        "thumbnail_regenerated": False, "timing_emulated": False,
        "script_members_not_executed": after["script_members_not_executed"],
        "parity_tested": False,
    }


def export_slider(source, destination, slider_id, value):
    source, destination = Path(source), Path(destination)
    if (source.suffix.lower() != ".ggb" or destination.suffix.lower() != ".ggb"
            or source.is_symlink() or not source.is_file() or destination.is_symlink()
            or source.resolve() == destination.resolve()):
        raise ValueError("expected_distinct_ggb_paths")
    with source.open("rb") as stream:
        raw = stream.read(MAX_INPUT + 1)
    packed, report = edit_bytes(raw, slider_id, value)
    with destination.open("xb") as stream:
        stream.write(packed)
    reopened = inspect(destination)
    with source.open("rb") as stream:
        if reopened["sha256"] != report["output_sha256"] or stream.read(MAX_INPUT + 1) != raw:
            raise ValueError("file_roundtrip_failed")
    return {**report, "source_unchanged": True, "reopened_from_disk": True}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("--slider-id", type=int, required=True)
    parser.add_argument("--value", type=float, required=True)
    parser.add_argument("--export-ggb", type=Path, required=True)
    parser.add_argument("--output", type=Path, help="new JSON report")
    p = parser.parse_args()
    try:
        if p.output and (not p.output.parent.is_dir() or p.output.exists() or p.output.is_symlink()
                         or p.output.resolve() == p.export_ggb.resolve()):
            parser.error("choose a separate new report path")
        report = export_slider(p.source, p.export_ggb, p.slider_id, p.value)
        if p.output:
            with p.output.open("x", encoding="utf8", newline="\n") as out:
                json.dump(report, out, indent=2, allow_nan=False, sort_keys=True)
                out.write("\n")
    except (OSError, ValueError, RuntimeError, OverflowError, struct.error) as err:
        parser.error(str(err))
    print(json.dumps(report, allow_nan=False, sort_keys=True))


if __name__ == "__main__":
    main()
