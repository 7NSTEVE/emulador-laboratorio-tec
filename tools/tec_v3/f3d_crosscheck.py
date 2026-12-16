"""Cross-check local F3D packages against the existing C++ --v3-inspect reader.

Read-only. A repeated SHA proves the original is intact, not that an editable
Fusion document can be reconstructed. Reports contain no original member names.
Only the project build's lab_cli is invoked; no CAD runtime or project script.
"""
from __future__ import annotations

import argparse
from collections import Counter, defaultdict
import io
import json
from pathlib import Path
import re
import struct
import subprocess
import xml.etree.ElementTree as ET
import zipfile
import zlib

from cobertura_v3 import selected
from geometry_projects import MAX_INPUT, _archive, _field, _fusion, _hash


PROJECT = Path(__file__).resolve().parents[2]
NATIVE = PROJECT / "build" / "lab_cli.exe"
_BLOBS = {"BREP": ("smb", "smbh"), "ProteinAsset": ("protein",),
          "DesignConfigurationRule": ("dsgcfgrule",), "DesignConfigurationTable": ("dsgcfg",)}
_GUID = r"[a-fA-F0-9]{8}(?:-[a-fA-F0-9]{4}){3}-[a-fA-F0-9]{12}"
_START = re.compile(b"|".join(re.escape((prefix + ".").encode("utf-16le")) for prefix in _BLOBS))
_UNSAFE = re.compile(r'[%!<>&|^";\x00-\x1f]')
_TYPES = {suffix for extensions in _BLOBS.values() for suffix in extensions}


def _blob_links(model, entries, data):
    """Exact length-prefixed basename references in the matching asset only."""
    links, candidates, referenced = [], set(), set()
    for asset in model["assets"]:
        root = entries[asset["member"]].filename.rsplit("/", 1)[0] + "/"
        by_name = defaultdict(list)
        for ordinal, info in enumerate(entries):
            if info.filename.startswith(root) and info.filename.rsplit(".", 1)[-1].lower() in _TYPES:
                by_name[info.filename.rsplit("/", 1)[-1]].append(ordinal)
                candidates.add(ordinal)
        for segment in asset["segments"]:
            source = segment["bulk"]
            if segment["type"] != "FusionDesignSegmentType" or source is None:
                continue
            payload = data[source]
            for number, match in enumerate(_START.finditer(payload)):
                if number >= 2048:
                    raise ValueError("too_many_blob_references")
                if match.start() < 4:
                    continue
                offset = match.start()-4
                try:
                    name, _ = _field(payload, offset, "utf-16le")
                except ValueError:
                    continue
                fields = name.split(".")
                if (len(fields) != 3 or fields[2] not in _BLOBS.get(fields[0], ())
                        or not re.fullmatch(_GUID, fields[1])):
                    continue
                hits = by_name.get(name, [])
                target = hits[0] if len(hits) == 1 else None
                if target is not None:
                    referenced.add(target)
                links.append(dict(source=source, offset=offset, target=target, kind=fields[2],
                                  status="resolved" if target is not None else "ambiguous" if hits else "missing"))
    return links, sorted(candidates - referenced)


def _connections(package):
    """Follow only simple sibling links in Autodesk material package cnx.xml files."""
    links = []
    for name, (ordinal, xml) in package.items():
        if name.rsplit("/", 1)[-1] != "cnx.xml":
            continue
        if len(xml) > 256 << 10 or b"\0" in xml or re.search(rb"<!\s*(DOCTYPE|ENTITY)", xml, re.I):
            raise ValueError("unsupported_cnx_xml")
        try:
            root = ET.fromstring(xml.decode("utf-8-sig"))
        except ET.ParseError:
            raise ValueError("invalid_cnx_xml") from None
        if root.tag != "root" or root.get("version") != "1":
            raise ValueError("unknown_cnx_version")
        prefix = name[:-len("cnx.xml")]
        for el in root.findall("./group/link"):
            if len(links) >= 2048:
                raise ValueError("too_many_package_links")
            uris = el.findall("uri")
            if len(uris) > 1 or (uris and uris[0].get("name") != "name"):
                raise ValueError("unsupported_cnx_target")
            part = uris[0].text if uris else el.get("name")
            kind = "resource" if uris else "group"
            target, status = None, "unsupported"
            if part and re.fullmatch(r"[\w-][\w.-]{0,191}", part):
                key = prefix + part.casefold() + ("" if uris else "/cnx.xml")
                if key in package:
                    target, status = package[key][0], "resolved"
                else:
                    status = "missing"
            links.append(dict(source=ordinal, target=target, kind=kind, status=status))
    return links


def _material(ordinal, raw):
    if len(raw) > 8 << 20:
        raise ValueError("oversize_protein_package")
    rows, package = _archive(raw, _hash(raw))
    return {"ordinal": ordinal, "member_hashes": [
        {"ordinal": row["ordinal"], "sha256": row["sha256"], "size": row["size"]} for row in rows],
        "links": _connections(package), "appearance_decoded": False}


def _png_size(data):
    if (len(data) < 33 or data[:16] != b"\x89PNG\r\n\x1a\n\x00\x00\x00\rIHDR"
            or zlib.crc32(data[12:29]) != struct.unpack_from(">I", data, 29)[0]):
        raise ValueError("invalid_preview_header")
    width, height = struct.unpack_from(">II", data, 16)
    if min(width, height) <= 0:
        raise ValueError("invalid_preview_size")
    return f"{width}x{height}"


def _native(path, entries):
    # The Windows inspector may use its installed 7-Zip for the preview and
    # manifest. Keep shell substitutions and wildcard arguments out of that path.
    if (_UNSAFE.search(str(path.resolve())) or any(_UNSAFE.search(e.filename) or "?" in e.filename
                                        or "*" in e.filename for e in entries)):
        raise ValueError("unsupported_native_path")
    if NATIVE.is_symlink() or not NATIVE.is_file():
        raise ValueError("build_lab_cli_not_found")
    p = subprocess.run([str(NATIVE), "--v3-inspect", str(path.resolve())], cwd=PROJECT,
                       capture_output=True, timeout=30, check=False)
    if p.returncode:
        raise ValueError("native_inspection_failed")
    return json.loads(p.stdout)


def _compare(raw, rows, entries, model, previews, native):
    native_entries = native["entries"]
    metadata = native["metadata"]
    fields = tuple(zip(entries, native_entries))
    mismatches = [n for n, (a, b) in enumerate(fields)
                  if (a.filename, a.file_size, a.compress_size, a.compress_type) !=
                  (b.get("path"), b.get("sizeBytes"), b.get("compressedBytes"), b.get("compressionMethod"))]
    brep_paths = {entries[r["member"]].filename for r in model["brep_streams"]}
    unsupported = {u.get("sourceId") for u in native["unsupportedElements"]
                   if u.get("sourceType") == "autodesk_asm_brep"}
    checks = {
        "format": native["ok"] is True and native["detectedFormat"] == "fusion360_f3d",
        "root_sha256": native["rootSha256"] == _hash(raw),
        "root_size": native["rootSizeBytes"] == len(raw),
        "manifest": (native["formatVersion"] == model["manifest_version"]
                     and metadata.get("doc_type") == "FusionDocType"),
        "directory_order_size_method": not mismatches and len(native_entries) == len(entries),
        "brep_inventory": (unsupported == brep_paths
                           and metadata.get("brep_count") == str(len(brep_paths))),
        "protein_inventory": metadata.get("material_count") == str(sum(r["kind"] == ".protein" for r in rows)),
        "ogs_inventory": metadata.get("mesh_stream_count") == str(sum(
            "ogs/defaultscene/" in e.filename.lower() and not e.is_dir() for e in entries)),
        "preview_ihdr": metadata.get("preview_dimensions") == (previews[0]["size"] if previews else None),
    }
    return {"checks": checks, "mismatched_ordinals": mismatches,
            "native_dependencies": len(native["dependencies"]), "native_elements": len(native["elements"]),
            "native_member_hashes": sum(bool(entry.get("sha256")) for entry in native_entries),
            "native_levels_claimed_not_tested": [i for i, flag in enumerate(
                native["compatibility"]["levels"], 1) if flag is True]}


def crosscheck(path):
    path = Path(path)
    if path.is_symlink() or not path.is_file() or path.suffix.lower() != ".f3d":
        raise ValueError("expected_f3d")
    with path.open("rb") as f:
        raw = f.read(MAX_INPUT + 1)
    if len(raw) > MAX_INPUT:
        raise ValueError("oversize_f3d")
    digest = _hash(raw)
    rows, package = _archive(raw, digest)
    model = _fusion(package)
    with zipfile.ZipFile(io.BytesIO(raw)) as z:
        entries = z.infolist()
    data = {idx: b for idx, b in package.values()}
    blobs, unlinked = _blob_links(model, entries, data)
    previews, materials = [], []
    for name, (ordinal, content) in package.items():
        if name.endswith(".protein"):
            if len(materials) >= 4:
                raise ValueError("protein_count_limit")
            materials.append(_material(ordinal, content))
        elif name.endswith(".png"):
            previews.append({"ordinal": ordinal, "size": _png_size(content)})
    native = _native(path, entries)
    check = _compare(raw, rows, entries, model, previews, native)
    with path.open("rb") as f:
        if f.read(MAX_INPUT + 1) != raw:
            raise ValueError("original_changed_during_inspection")
    return {
        "sha256": digest, "size": len(raw), "source_unchanged": True,
        "zipped_directories": sum(e.is_dir() for e in entries), "files": rows,
        "manifest_version": model["manifest_version"], "manifest_links": model["relations"],
        "asm_streams": model["brep_streams"], "design_blob_links": blobs,
        "unlinked_blob_ordinals": unlinked, "preview_headers": previews, "material_packages": materials,
        "comparison": check, "body_count": None, "geometry_decoded": False,
        "native_cad_write_verified": False, "native_cad_roundtrip_verified": False,
    }


def audit(root):
    if root.is_symlink() or not root.is_dir():
        raise ValueError("expected_local_directory")
    projects = [crosscheck(path) for path in selected(root, ".f3d")]
    totals = Counter(projects=len(projects))
    for p in projects:
        totals["directory_entries"] += p["zipped_directories"]
        totals["files_hashed"] += len(p["files"])
        totals["preview_headers"] += len(p["preview_headers"])
        totals["asm_signatures"] += sum(s["asm_signature"] for s in p["asm_streams"])
        totals["unlinked_blobs"] += len(p["unlinked_blob_ordinals"])
        totals["native_checks"] += len(p["comparison"]["checks"])
        totals["native_mismatches"] += sum(not b for b in p["comparison"]["checks"].values())
        totals["native_elements"] += p["comparison"]["native_elements"]
        totals["native_dependencies"] += p["comparison"]["native_dependencies"]
        totals["native_member_hashes"] += p["comparison"]["native_member_hashes"]
        for q in p["material_packages"]:
            totals["nested_protein_files"] += len(q["member_hashes"])
        for name, edges in [("manifest", p["manifest_links"]), ("design", p["design_blob_links"]),
                            ("material", [e for q in p["material_packages"] for e in q["links"]])]:
            totals[name+"_links"] += len(edges)
            totals["unresolved_links"] += sum(e["status"] != "resolved" for e in edges)
    return {"schema": "tec.geometry.f3d-check.v1", "summary": dict(totals), "projects": projects}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    try:
        if args.output.resolve().is_relative_to(args.root.resolve()) or args.output.exists():
            parser.error("choose a new JSON report outside the input directory")
        report = audit(args.root)
        with args.output.open("x", encoding="utf8", newline="\n") as f:
            json.dump(report, f, indent=2, sort_keys=True, allow_nan=False)
            f.write("\n")
    except (ValueError, RuntimeError, OSError, struct.error, subprocess.TimeoutExpired) as error:
        parser.error(str(error))
    s = report["summary"]
    print(json.dumps(s, sort_keys=True))
    return int(not s["projects"] or any(s[k] for k in ("unresolved_links", "unlinked_blobs", "native_mismatches")))


if __name__ == "__main__":
    raise SystemExit(main())
