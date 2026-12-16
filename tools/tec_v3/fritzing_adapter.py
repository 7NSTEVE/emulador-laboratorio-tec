"""Read-only adapter for the Fritzing Parts FZP/SVG catalog.

The catalog exposes electrical connector IDs, graphical pin references, internal
buses, and properties. SVG is never executed or confused with 3D geometry.
"""
from collections import Counter
import hashlib
import json
import os
from pathlib import Path, PurePosixPath
import xml.etree.ElementTree as ET

REVISION = "27535f2fd02097be9bed229b75aa8e9be282a4a0"
DEFAULT = Path(r"D:\DevTools\FritzingParts\27535f2f") / ("fritzing-parts-" + REVISION)
MAX_XML = 32 * 1024 * 1024
VIEWS = ("iconView", "breadboardView", "schematicView", "pcbView")


def _read_xml(path):
    with path.open("rb") as file:
        data = file.read(MAX_XML + 1)
    if len(data) > MAX_XML:
        raise ValueError("XML exceeds size limit")
    # Refuse entity definitions; no network fetches or script execution.
    if b"<!ENTITY" in data.upper():
        raise ValueError("XML entities are not supported")
    root = ET.fromstring(data)
    for item in root.iter():
        if isinstance(item.tag, str):
            item.tag = item.tag.rsplit("}", 1)[-1]
    return root, hashlib.sha256(data).hexdigest()


def _text(node, key):
    return (node.findtext(key) or "").strip()


def _svg(root, family, reference, cache):
    reference = PurePosixPath(reference)
    if reference.is_absolute() or ".." in reference.parts or "\\" in str(reference) or ":" in str(reference):
        raise ValueError("invalid Fritzing image path")
    for sub in (family, "core", "contrib", "user", "obsolete"):
        path = root / "svg" / sub / Path(*reference.parts)
        if not path.is_file() or not path.resolve().is_relative_to(root):
            continue
        if path not in cache:
            try:
                xml, sha = _read_xml(path)
                cache[path] = ({"path": path.relative_to(root).as_posix(), "sha256": sha,
                                "resolved": xml.tag == "svg"},
                               {el.get("id") for el in xml.iter() if el.get("id")})
            except (ET.ParseError, ValueError, OSError) as exc:
                cache[path] = ({"path": path.relative_to(root).as_posix(),
                                "resolved": False, "error": str(exc)}, set())
        return cache[path]
    return {"path": str(reference), "resolved": False}, set()


def parse_part(path, root, cache=None):
    root, path = Path(root).resolve(strict=True), Path(path).resolve(strict=True)
    if not path.is_relative_to(root) or path.suffix.lower() != ".fzp":
        raise ValueError("expected FZP within catalog")
    cache = {} if cache is None else cache
    module, sha = _read_xml(path)
    if module.tag != "module" or not module.get("moduleId"):
        raise ValueError("FZP missing moduleId")
    family = path.relative_to(root).parts[0]
    views, view_ids = {}, {}
    for key in VIEWS:
        v = module.find("views/" + key)
        if v is None:
            continue
        layers = v.find("layers")
        ref = layers.get("image", "") if layers is not None else ""
        asset, ids = _svg(root, family, ref, cache) if ref else ({"resolved": False}, set())
        views[key] = {"asset": asset, "layers": [dict(x.attrib) for x in layers.findall("layer")] if layers is not None else []}
        view_ids[key] = ids
    connectors = []
    for c in module.findall("connectors/connector"):
        refs = {}
        for key in VIEWS:
            v = c.find("views/" + key)
            if v is None:
                continue
            pins = []
            for pin in v.findall("p"):
                data = dict(pin.attrib)
                data["svg_id_found"] = bool(pin.get("svgId")) and pin.get("svgId") in view_ids.get(key, set())
                terminal = pin.get("terminalId")
                data["terminal_id_found"] = terminal in view_ids.get(key, set()) if terminal else None
                pins.append(data)
            refs[key] = pins
        connectors.append({"id": c.get("id", ""), "name": c.get("name", ""),
                           "type": c.get("type", ""), "description": _text(c, "description"), "views": refs})
    ids = [c["id"] for c in connectors]
    buses = []
    for bus in module.findall("buses/bus"):
        members = [p.get("connectorId", "") for p in bus.findall("nodeMember")]
        buses.append({"id": bus.get("id", ""), "members": members,
                      "unresolved_members": sorted(set(members) - set(ids))})
    return {"module_id": module.get("moduleId"), "title": _text(module, "title"),
            "label": _text(module, "label"), "description": _text(module, "description"),
            "source": path.relative_to(root).as_posix(), "source_sha256": sha,
            "properties": [{"name": p.get("name", ""), "value": p.text or "", "attributes": dict(p.attrib)}
                           for p in module.findall("properties/property")],
            "tags": [p.text or "" for p in module.findall("tags/tag")],
            "spice_templates": [p.text or "" for p in module.findall("spice/line")],
            "spice_templates_executed": False,
            "views": views, "connectors": connectors, "buses": buses,
            "duplicate_connector_ids": sorted(k for k,v in Counter(ids).items() if v > 1),
            "simulation_verified": False, "photorealistic_3d": False}


def read_part(part, root=None):
    """Read an exact catalog-relative FZP, without scanning the full library."""
    if not isinstance(part, str) or len(part)>512 or "\\" in part or ":" in part or any(ord(c)<32 for c in part):
        raise ValueError("invalid catalog part")
    rel=PurePosixPath(part)
    if rel.is_absolute() or len(rel.parts)!=2 or rel.parts[0] not in ("core","contrib","user","obsolete") or rel.suffix.lower()!=".fzp" or ".." in rel.parts:
        raise ValueError("expected catalog-relative family/name.fzp")
    root=Path(root or os.environ.get("LAB_FRITZING_PARTS_DIR",DEFAULT)).resolve(strict=True)
    row=parse_part(root/Path(*rel.parts),root)
    repo=Path(__file__).resolve().parents[2]
    index_path=repo/"data/catalog/external_fritzing_index.json"
    native=repo/"data/catalog/master_catalog_v4.json"
    if index_path.is_file() and native.is_file():
        index=json.loads(index_path.read_text(encoding="utf-8"))
        if index.get("native_catalog_sha256")==hashlib.sha256(native.read_bytes()).hexdigest():
            candidate=next((entry for entry in index.get("entries",[]) if entry.get("module_id")==row["module_id"] and entry.get("source_sha256")==row["source_sha256"]),None)
            if candidate and "native_family_candidate" in candidate:
                row["native_family_candidate"]=candidate["native_family_candidate"]
    return {"schema":"tec.fritzing.part/1","ok":True,"part":row,
            "scope":"catalog metadata only; no physical device simulation claim"}


def inventory(root=None, query="", limit=None):
    root = Path(root or os.environ.get("LAB_FRITZING_PARTS_DIR", DEFAULT)).resolve(strict=True)
    if not (root / "core").is_dir() or not (root / "svg").is_dir():
        raise ValueError("expected Fritzing catalog with core/ and svg/")
    cache, errors, rows = {}, [], []
    counters = Counter()
    for family in ("core", "contrib", "user", "obsolete"):
        directory = root / family
        if not directory.is_dir():
            continue
        for p in sorted(directory.glob("*.fzp")):
            counters["files_scanned"] += 1
            try:
                row = parse_part(p, root, cache)
            except (ET.ParseError, ValueError, OSError) as exc:
                errors.append({"source": p.relative_to(root).as_posix(), "error": str(exc)})
                continue
            counters["parsed"] += 1
            counters["connectors"] += len(row["connectors"])
            counters["buses"] += len(row["buses"])
            counters["unresolved_views"] += sum(not v["asset"]["resolved"] for v in row["views"].values())
            counters["unresolved_pin_refs"] += sum(not pin["svg_id_found"] for c in row["connectors"] for pins in c["views"].values() for pin in pins)
            if query.casefold() in " ".join((row["module_id"], row["title"], row["source"], " ".join(row["tags"]))).casefold():
                rows.append(row)
    ids = Counter(r["module_id"] for r in rows)
    return {"schema": "tec.fritzing.catalog/1", "ok": not errors,
            "root": str(root), "expected_revision": REVISION,
            "counters": dict(counters), "query": query, "matched": len(rows),
            "duplicate_module_ids_in_matches": sorted(k for k,v in ids.items() if v > 1),
            "errors": errors, "parts": rows if limit is None else rows[:limit],
            "scope": "metadata, SVG pin references and buses; no 3D or SPICE model claims"}

