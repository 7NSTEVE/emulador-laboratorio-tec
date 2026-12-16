"""Repeatable GPU smoke checks (not a subjective photorealism score).

Run: python tests/test_lab3d_visual_regression.py --runs 3 --bench
Placed parts: python tests/test_lab3d_visual_regression.py --components --size 1920x1080
Project-only samples: python tests/test_lab3d_visual_regression.py --project-components --size 1920x1080
Extra packages: python tests/test_lab3d_visual_regression.py --extended-components --size 1920x1080
Two-anchor mechanical carriers: python tests/test_lab3d_visual_regression.py --carrier-components --size 1920x1080
Wired UNO: python tests/test_lab3d_visual_regression.py --diode --size 1920x1080 --label despues
Assets only: python tests/test_lab3d_visual_regression.py --inventory-only
Local reference audit: add --visual-evidence DIR [DIR ...] (visual.json per run), or
--visual-evidence alone for the missing-screenshot ledger. Never launches the app.
GPU only: python tests/test_lab3d_visual_regression.py --bench-only --bench-repeats 3
For a paired run repeat the same command with --baseline PATH/TO/visual.json.
Needs the normal Windows/Qt build; Pillow for GPU capture or supplied PNG verification. The only endpoint is the app
instance started by this test. No mouse/keyboard injection, remote providers,
or previously captured screenshots. Reports below build/test-results.
"""
from __future__ import annotations

import argparse
from collections import Counter
import hashlib
import json
import math
import os
from pathlib import Path
import re
import struct
import subprocess
import sys
import time
import urllib.request

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
LAB_3D = ROOT / "build/lab_3d.exe"

TARGET = "lab10_bridge_rectifier"
OUT = ROOT / "build" / "test-results" / "auditoria-visual"


# A face reference is a model (or series), not every instrument cited by the
# catalog. Unknown SKU/brand stays unknown, even if a supplier image is similar.
DEVICE_LINKS = {
    "GDS-1202B": ("GW Instek", "GDS-1202B", "exact_model", "GDS1202B_CARCASA", "GDS_FRONT_RELIEF", "LAB_scope_satin"),
    "GDM-8341": ("GW Instek", "GDM-8341", "exact_model", "GDM_CARCASA", "GDM_FRONT_RELIEF", "LAB_meter_satin"),
    "GPE-2323": ("GW Instek", "GPE-2323", "exact_model", "GPE_CARCASA", "GPE_FRONT_RELIEF", "LAB_supply_satin"),
    "Hantek": ("Hantek", "HDG3000B", "series_only", "HK_CARCASA", "HDG_FRONT_RELIEF", "LAB_hantek_satin"),
}
BENCH_ID = "inst_gds1202b_gdm8341_gpe2323_hantek"
BOARD_ID = "conn_breadboard_cables_probes"
REPAIR_ID = "pcb_fab_repair_tools"


def face_geometry(doc, reachable, require_satin=False):
    """Check actual node→primitive→material edges; a name in materials[] is not enough."""
    targets = {row[4]: row[5] for row in DEVICE_LINKS.values()}
    faces = {}
    for i in sorted(reachable):
        node = doc["nodes"][i]
        name = node.get("name")
        if name not in targets and name != "PB_HOYOS":
            continue
        if name in faces:
            raise ValueError(f"{name}: expected one active mesh")
        primitives = doc["meshes"][node["mesh"]]["primitives"]
        active = []
        for p in primitives:
            vertices = doc["accessors"][p["attributes"]["POSITION"]]
            indices = doc["accessors"][p["indices"]]
            if (p.get("mode", 4) != 4 or vertices["type"] != "VEC3" or vertices["count"] < 3
                    or indices["type"] != "SCALAR" or indices["count"] < 3 or indices["count"] % 3):
                raise ValueError(f"{name}: missing indexed triangle geometry")
            mat = doc["materials"][p["material"]]
            pbr = mat.get("pbrMetallicRoughness", {})
            active.append({"material": mat.get("name"), "vertices": vertices["count"],
                           "indices": indices["count"], "roughness": pbr.get("roughnessFactor", 1.0),
                           "metallic": pbr.get("metallicFactor", 1.0)})
        faces[name] = active
    if "PB_HOYOS" not in faces:
        raise ValueError("missing active breadboard holes")
    # Count only active batches. lab3d_anchors independently checks welded
    # seams, registered vertices and rays through the deployed aperture.
    holes = faces.pop("PB_HOYOS")
    if len(holes) != 2 or [p["material"] for p in holes] != ["PB_socket_satin", "pb_hoyo"]:
        raise ValueError("missing breadboard countersinks or recessed wells")
    count, remainder = divmod(holes[0]["vertices"], 24)
    if (remainder or count != 1764 or holes[0]["indices"] != count * 48
            or holes[1]["vertices"] != count * 20 or holes[1]["indices"] != count * 30
            or any(h["metallic"] or not .5 <= h["roughness"] <= .95 for h in holes)):
        raise ValueError("review PB_HOYOS topology and finish before counting sockets")
    if require_satin:
        for name, material in targets.items():
            links = [part for part in faces.get(name, ()) if part["material"] == material]
            if not links or any(p["metallic"] != 0 or not .4 <= p["roughness"] <= .75 for p in links):
                raise ValueError(f"{name}: missing or mismatched active {material} polymer")
    return {"board_mesh_sockets": count, "board_socket_batches": holes, "active_front_primitives": faces}


def active_glb(raw, mesh_nodes=None, inspect_faces=False, require_satin=False):
    """Count only graph-reachable geometry, not detached nodes left in the file."""
    signature, version, length, size, chunk = struct.unpack_from("<4sIII4s", raw)
    if (signature, version, length, chunk) != (b"glTF", 2, len(raw), b"JSON") or size > len(raw)-20:
        raise ValueError("invalid GLB header")
    g = json.loads(raw[20:20+size])
    todo = list(g["scenes"][g.get("scene", 0)]["nodes"])
    nodes = set()
    while todo:
        i = todo.pop()
        if i not in nodes:
            nodes.add(i)
            todo.extend(g["nodes"][i].get("children", []))
    meshes = {g["nodes"][i]["mesh"] for i in nodes if "mesh" in g["nodes"][i]}
    if not meshes or any(not g["meshes"][m]["primitives"] for m in meshes):
        raise ValueError("GLB without usable scene geometry")
    if mesh_nodes is not None:
        mesh_nodes.update(g["nodes"][i]["name"] for i in nodes
                          if "mesh" in g["nodes"][i] and "name" in g["nodes"][i])
    materials = {p["material"] for m in meshes for p in g["meshes"][m]["primitives"] if "material" in p}
    images = set()
    for i in materials:
        m = g["materials"][i]
        for props in (m, m.get("pbrMetallicRoughness", {})):
            for key, value in props.items():
                if key.endswith("Texture"):
                    images.add(g["textures"][value["index"]]["source"])
    details = face_geometry(g, nodes, require_satin) if inspect_faces else {}
    return {**details, "nodes": len(nodes), "meshes": len(meshes), "materials": len(materials),
            "detached_nodes": [n.get("name", i) for i, n in enumerate(g["nodes"]) if i not in nodes],
            "images": [g["images"][i].get("name", str(i)) for i in sorted(images)]}


def asset_inventory(binary):
    """Read the exact deployed payload; catalog flags below are declarations, not a model count."""
    deployed = binary.parent / "assets"
    # A portable distribution has no src/ or blender/ tree. Never attribute
    # the current checkout's QML/C++ evidence to a historical executable.
    local_build = (binary.parent.is_relative_to(ROOT / "build") or
                   ((binary.parent / "CMakeCache.txt").is_file() and (ROOT / "CMakeLists.txt").is_file()))
    original = ROOT / "blender/assets" if local_build else None
    manifest = json.loads((deployed / "scene_manifest.json").read_bytes())
    controls = manifest["controls"]
    files = {c["glb"] for c in controls}
    screens = sorted(manifest["screens"])
    if screens != ["dmm", "hantek", "psu", "scope"] or set(screens) != {c["device"] for c in controls}:
        raise ValueError("screen/control device coverage changed")
    if len(files) != len(controls) or len({c["id"] for c in controls}) != len(controls) or len(files) < 58:
        raise ValueError("missing or duplicated control IDs / GLBs")
    for base in ((original, deployed) if original else (deployed,)):
        found = {p.relative_to(base).as_posix() for p in (base / "controls").rglob("*.glb")}
        if found != files:
            raise ValueError(f"{base}: controls differ from manifest: {sorted(files ^ found)}")
    hashes = {}
    mesh_nodes = set()
    for name in sorted(files | {"scene_manifest.json", "lab_scene.glb", "lab_ibl.hdr", "screen_anchors.json"}):
        raw = (deployed / name).read_bytes()
        if not raw or (original and raw != (original / name).read_bytes()):
            raise ValueError(f"stale or empty deployed asset: {name}")
        hashes[name] = hashlib.sha256(raw).hexdigest()
        if name.endswith(".glb"):
            graph = active_glb(raw, mesh_nodes if name == "lab_scene.glb" else None,
                               inspect_faces=name == "lab_scene.glb" and local_build, require_satin=local_build)
            if name == "lab_scene.glb":
                scene = graph
    if json.loads((deployed / "screen_anchors.json").read_bytes()) != manifest["screens"]:
        raise ValueError("screen anchor exports disagree with the manifest")
    expected = {"gds1202b_bezel", "gds1202b_panel", "gds1202b_lower", "gdm8341_front",
                "gpe2323_front", "hantek_panel", "breadboard_top", "lab_bench_albedo", "lab_note_sheet"}
    if expected.difference(scene["images"]):
        raise ValueError(f"unbound scene textures: {sorted(expected.difference(scene['images']))}")
    path = Path("data/catalog/master_catalog_v4.json")
    catalog = (binary.parent / path).read_bytes()
    if local_build and catalog != (ROOT / path).read_bytes():
        raise ValueError("stale deployed catalog metadata")
    catalog_data = json.loads(catalog)
    entries = catalog_data["entries"]
    catalog_version = catalog_data.get("version")
    audit = catalog_scene_audit(entries, mesh_nodes, local_build, catalog_version)
    if local_build:
        variant_inventory(entries, audit, scene)
    return {"binary_sha256": hashlib.sha256(binary.read_bytes()).hexdigest(), "asset_sha256": hashes,
            "scene": scene, "screen_anchors": screens, "terminals": len(manifest["terminals"]),
            "controls_by_device": Counter(c["device"] for c in controls),
            "controls_by_kind": Counter(c["kind"] for c in controls),
            "catalog_scene_audit": audit,
            "catalog_declarations_only": {"entries": len(entries), "sha256": hashlib.sha256(catalog).hexdigest(),
                 "visual3d": sorted(e["id"] for e in entries if e["layers"]["visual3d"]),
                 "no_visual3d": sorted(e["id"] for e in entries if not e["layers"]["visual3d"])}}


def secure_path(folder, relative):
    """Do not follow a manifest path outside its asset/evidence folder."""
    if not isinstance(relative, str) or not relative or ":" in relative:
        raise ValueError("expected a relative evidence path")
    rel = Path(relative.replace("\\", "/"))
    path = (folder / rel).resolve()
    if rel.anchor or ".." in rel.parts or not path.is_relative_to(folder.resolve()):
        raise ValueError("evidence path escapes its directory")
    return path


def file_digest(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def reference_inventory(archive=None, driver_photo=None):
    """Join original TEC hashes, not previews, derivative crops or gallery screenshots."""
    area = ROOT / "references/fotos-originales-carátulas"
    origin = area / "SHA256 originales TEC.json"
    index = ROOT / "references/inventory.json"
    records, unavailable = [], []
    if origin.is_file() and index.is_file():
        entries = json.loads(index.read_bytes())["entries"]
        photos = {Path(r["file"]).name: r for r in entries if r["kind"] == "foto"}
        folders = {"GDS-1202B": "GDS-1202B", "GDM-8341": "GDM-8341",
                   "Hantek-HDG3000B": "Hantek", "Protoboard-no-identificada": "Protoboard"}
        seen = set()
        for rel, expected in json.loads(origin.read_bytes()):
            path = secure_path(area, rel)
            item = photos.get(path.name)
            device = folders.get(path.parent.parent.name)
            identity = {"Hantek": "HDG3000B", "Protoboard": "Protoboard"}.get(device, device)
            if (not item or not identity or identity not in item["instrument"]
                    or expected != item["sha256"] or path.parent.name != "TEC-originales"
                    or expected in seen):
                raise ValueError(f"{rel}: ambiguous TEC device, manifest mismatch or duplicate image")
            seen.add(expected)
            if not path.is_file():
                unavailable.append(rel)
                continue
            if path.stat().st_size != item["bytes"] or file_digest(path) != expected:
                raise ValueError(f"{rel}: original does not match both SHA256 inventories")
            records.append({"device": device, "source": "TEC_original", "sha256": expected,
                            "file": path.relative_to(ROOT).as_posix()})
    else:
        unavailable.append("TEC photo manifests")
    if archive is not None:
        import zipfile
        manifest = json.loads(index.read_bytes())
        if (archive.stat().st_size != manifest["source_zip_bytes"]
                or file_digest(archive) != manifest["source_zip_sha256"]):
            raise ValueError("source archive is not the inventoried TEC set")
        seen = {item["sha256"] for item in records}
        extra = {"IMG_0068.DNG": "GDS-1202B", "IMG_0069.DNG": "GDS-1202B",
                 "IMG_0072.DNG": "Protoboard"}
        with zipfile.ZipFile(archive) as package:
            for row in manifest["entries"]:
                name = row["file"]
                if row["kind"] != "foto" or row["sha256"] in seen or Path(name).name not in extra:
                    continue
                with package.open(name) as stream:
                    digest = hashlib.file_digest(stream, "sha256").hexdigest()
                if digest != row["sha256"]:
                    raise ValueError(f"{name}: original in TEC archive differs from inventory")
                records.append({"device": extra[Path(name).name], "file": f"{archive.name}!{name}",
                                "sha256": digest, "source": "TEC_original"})
                seen.add(digest)
    if driver_photo is not None:
        digest = file_digest(driver_photo)
        if digest != "804179a638204f2d6beeb98b9cdf5a5dfc81ef6a5d8f39f6318b5382d3d024ef":
            raise ValueError("review replacement iThor 2D A–E reference")
        records.append({"device": "tool_screwdriver_kit", "file": driver_photo.name, "sha256": digest,
                        "source": "QianLi iThor 2D A–E, shape reference only; generic PH in scene"})
    # Product images have a different provenance from the TEC units. In
    # particular the black protoboard has different binding-post colours.
    products = (
        ("GPE-2323", "GPE-2323_01_0925.jpg", "07535e14351cd12e323a06b1bfb652cb8d40cb08b30e2358c6469ab90319aadc"),
        ("GDM-8341", "GDM-8341_01_0124.jpg", "1604ec53575a19a8001bf147544dccf51d7079f60e3e096eb7fa874e595d1ce2"),
        ("Hantek", "20220301100028_1077726216.jpg", "38e8421772b0ca489c8957dcb527b62e7e7150764ef7430bbd0d644d8bc995f7"),
        ("Protoboard", "protoboard-de-1660-puntos-con-plataforma.jpg", "5d493f9300c0da2594039d7b13ff7509540aa22884043670934cbf11a915609d"),
    )
    for device, name, digest in products:
        path = ROOT / name
        if not path.is_file():
            unavailable.append(name)
        elif file_digest(path) != digest:
            raise ValueError(f"{name}: review replacement product reference")
        else:
            records.append({"device": device, "file": name, "sha256": digest,
                            "source": "different_board" if device == "Protoboard" else "product_image"})
    return {"images": records, "missing": unavailable,
            "counts": Counter(item["source"] for item in records)}


def fixture_images(doc, captures):
    """Bind a native board view only to cases that passed their own local checks."""
    by_trial = {}
    for check in doc.get("checks", []):
        if "trial" in check:
            by_trial.setdefault(check["trial"], {})[check["test"]] = check
    observed = []
    # A native carrier session is complete only with all banks, including
    # the final partial bank, and the same two baselines for that trial.
    frames = {Path(s["file"]).name for s in captures}
    banks = (len(CARRIERS)+3)//4
    for trial, tests in by_trial.items():
        if not any(k.startswith("carriers-") for k in tests):
            continue
        required = {f"trial-{trial:02d}-carriers-{i}-{view}.png"
                    for i in range(banks) for view in ("top", "side", "oblique")}
        required.update(f"trial-{trial:02d}-carriers-blank-{view}.png" for view in ("top", "side"))
        if required - frames:
            raise ValueError(f"missing carrier captures: {sorted(required - frames)}")
    for shot in captures:
        label = re.fullmatch(r"trial-(\d+)-(components-(\w+)|extended-side|carriers-(0|[1-9]\d*)-top)\.png",
                             Path(shot["file"]).name)
        if not label:
            continue
        tests = by_trial.get(int(label[1]), {})
        group = ("carriers-" + label[4]) if label[4] else label[3] or "extended"
        state = tests.get(group + "-state")
        if label[4] and (int(label[4]) >= banks or not state):
            raise ValueError(f"{group}: unexpected carrier bank or missing state")
        if not state:
            continue
        expected = list(carrier_fixture(int(label[4])) if label[4] else
                        extended_fixture() if group == "extended" else part_fixture(group))
        if state.get("fixture") != expected:
            raise ValueError(f"{group}: screenshot and expected fixture differ")
        for spec in expected:
            kind = spec["kind"]
            if label[4]:
                required = [group + "-top-camera", group + "-side-camera", group + "-oblique-camera",
                            "carriers-blank-top-camera", "carriers-blank-side-camera",
                            "carrier-outline-" + kind, "carrier-pins-" + kind]
                required.extend(f"carrier-relief-{a[0]}-{b[0]}" for i, a in enumerate(CARRIERS)
                                for b in CARRIERS[i+1:] if kind in (a[0], b[0]))
            elif group == "extended":
                required = ["extended-sockets-" + kind, "extended-body-" + kind]
            elif group in {"power", "standard"}:
                required = ["local-change-" + group + "-" + spec["id"], "variant-switch-" + spec["id"]]
            else:
                required = ["local-change-" + spec["id"]]
            if any(name not in tests for name in required):
                raise ValueError(f"{group}: screenshot lacks per-part check for {spec['id']}")
            observed.append({"kind": kind, "subtype": spec.get("subtype"),
                             "watts": spec.get("rated_power_w"), "frame": shot["file"],
                             "id": spec["id"], "checks": required})
    return observed


def sampled_views(row, cases):
    """The two diode branches and the power-block branch share placement kinds."""
    candidates = {*row.get("fixture_kinds", []), *row.get("extended_fixture_kinds", []),
                  *row.get("carrier_fixture_kinds", [])}
    if row["id"] == "res_power_wirewound":
        candidates.add("R")
    result = set()
    for part in cases:
        kind = part["kind"]
        if kind not in candidates:
            continue
        if kind == "R" and ((part["watts"] or 0) >= 5) != (row["id"] == "res_power_wirewound"):
            continue
        if kind == "D" and (part["subtype"] in ("1N4004", "1N4001G")) != (row["id"] == "diode_1n4004_rectifier"):
            continue
        result.add(part["frame"])
    return sorted(result)


def native_captures(folder, inventory):
    """Validate supplied native run provenance. A valid image is *not* a parity result."""
    from PIL import Image, ImageStat
    folder = folder.resolve()
    doc = json.loads(secure_path(folder, "visual.json").read_text(encoding="utf-8-sig"))
    if (doc.get("ok") is not True or doc.get("completed") is not True or
            any(c.get("ok") is not True for c in doc.get("checks", []))):
        raise ValueError("capture session incomplete or failed")
    if (str(doc.get("binary_sha256")).lower() != inventory["binary_sha256"]
            or str(doc.get("scene_sha256")).lower() != inventory["asset_sha256"]["lab_scene.glb"]):
        raise ValueError("stale native binary or GLB in visual.json")
    hashes = doc.get("screenshots_sha256")
    if not isinstance(hashes, dict) or not hashes:
        raise ValueError("a benchmark, loose image or empty hash list does not prove a native capture")
    rows = []
    for name, sha in sorted(hashes.items()):
        path = secure_path(folder, name)
        if path.suffix.lower() != ".png" or file_digest(path) != str(sha).lower():
            raise ValueError(f"{name}: native screenshot format or SHA256 mismatch")
        with Image.open(path) as image:
            if image.format != "PNG" or image.width < 320 or image.height < 180:
                raise ValueError(f"{name}: native screenshot missing or too small")
            image.load()
            sigma = ImageStat.Stat(image.convert("L")).stddev[0]
            if sigma < 4:
                raise ValueError(f"{name}: empty native capture")
            rows.append({"file": name, "sha256": sha.lower(), "size": list(image.size),
                         "sigma": round(sigma, 2), "view": re.sub(r"^trial-\d+-", "", path.stem.lower())})
    return {"session": folder.name, "manifest_sha256": file_digest(folder / "visual.json"),
            "captures": rows, "fixture_observations": fixture_images(doc, rows)}


def workshop_views(tool_id, runs):
    """Only attach profiles of the same head, in a session with its own primary frame."""
    primary = "visual_" + tool_id
    extra = {"tool_caliper": {"calibre-centros", "caliper"},
             "tool_tweezers": {"18c_tweezers", "tweezers"}}.get(tool_id, set())
    profile = {"tool_soldering_iron": "02d_iron_profile", "tool_programmer": "09b_isp_profile"}.get(tool_id)
    names = []
    for run in runs:
        images = run["captures"]
        names.extend(im["file"] for im in images if im["view"] in {primary} | extra)
        if profile:
            # Never count a side view as a missing "visual_tool_*" image.
            fronts = {im["sha256"] for im in images if im["view"] == primary}
            if fronts:
                names.extend(im["file"] for im in images if im["view"] == profile and im["sha256"] not in fronts)
    return names


def visual_review(inventory, folders, archive=None, driver_photo=None):
    """Cross-check every declared family and the 27-section source requirements."""
    if not inventory["catalog_scene_audit"]["source_checked"]:
        raise ValueError("review against the canonical build; portable hashes belong to their own runs")
    refs = reference_inventory(archive, driver_photo)
    runs = [native_captures(folder, inventory) for folder in folders]
    images = [im for run in runs for im in run["captures"]]
    cases = [test for run in runs for test in run["fixture_observations"]]
    originals = {item["sha256"] for item in refs["images"]}
    if any(im["sha256"] in originals for im in images):
        raise ValueError("reference reused as native screenshot")
    views = {"GDS-1202B": {"gds", "gds-1202b", "gds-1202b-front"},
             "GDM-8341": {"gdm", "gdm-8341", "gdm-8341-front"},
             "GPE-2323": {"gpe", "gpe-2323", "gpe-2323-front"},
             "Hantek": {"hantek", "hantek-front", "hdg3000b"},
             "Protoboard": {"proto", "protoboard"}}
    devices, unique = [], {}
    for name, labels in views.items():
        maker, model, identity, node, relief, _ = DEVICE_LINKS.get(
            name, (None, None, "unknown_brand", "PB_CUERPO", "PB_HOYOS", None))
        matches = [im for im in images if im["view"] in labels]
        for im in matches:
            if unique.setdefault(im["sha256"], name) != name:
                raise ValueError("same native capture assigned to different devices")
        valid = [ref for ref in refs["images"] if ref["device"] == name and ref["source"] != "different_board"]
        devices.append({"device": name, "manufacturer": maker, "model_or_series": model,
                        "identity": identity, "scene_nodes": [node, relief],
                        "TEC_originals": sum(ref["source"] == "TEC_original" for ref in valid),
                        "product_images": sum(ref["source"] == "product_image" for ref in valid),
                        "front_captures": [im["file"] for im in matches],
                        "ready_for_manual_comparison": bool(valid and matches),
                        "exact_variant_visual_parity": False})
    tools = json.loads((ROOT / "data/catalog/fault_taxonomy_v4.json").read_bytes())["workbenchTools"]
    repair = [{"id": t["id"], "name": t["name"], "functional_check_not_photo": t["verified3dCheck"],
               "native_views": workshop_views(t["id"], runs),
               "shape_references": [r["file"] for r in refs["images"] if r["device"] == t["id"]],
               "identity": "generic", "exact_variant_visual_parity": False} for t in tools]
    for row in inventory["catalog_scene_audit"]["rows"]:
        row["native_fixture_frames"] = sampled_views(row, cases)
        if row["id"] in {BENCH_ID, BOARD_ID}:
            row["native_device_views"] = [d["device"] for d in devices if d["front_captures"]
                                          and (d["device"] == "Protoboard") == (row["id"] == BOARD_ID)]
        if row["id"] == REPAIR_ID:
            row["native_tool_views"] = [item["id"] for item in repair if item["native_views"]]
    # Preserve source lines and named requirements, not a Cartesian product
    # of brands and bodies. Some rows are courses or formulas, not objects.
    plan = json.loads((ROOT / "data/catalog/expansion_scope.json").read_bytes())
    sections = [{"section": s["section"], "title": s["title"],
                 "requirements": s["table_rows"] + [r for r in s["requirements"] if r.get("label")]}
                for s in plan["sections"]]
    return {"schema": "tec.visual-review/1", "reference_inventory": refs, "native_runs": runs,
            "devices": devices, "workshop": repair, "rows": sum(len(s["requirements"]) for s in sections),
            "extended_scope_unverified_by_variant": sections, "exact_variant_visual_parity": False,
            "scope": "Hashes and named views permit manual review only. No image similarity, physical fit, "
                     "finish or commercial parity is inferred from source markers, screenshots or solver tests."}


def stats(image, box):
    from PIL import ImageStat
    gray = image.crop(box).convert("L")
    return {"sigma": round(ImageStat.Stat(gray).stddev[0], 2),
            "bright_pixels": sum(gray.histogram()[80:])}


# Isolated inspection fixtures, not functional circuits. C has two body shapes.
# The first four items occupy the upper strip; the next four use the lower one.
PARTS = {
    "passives": [("R", 4700), ("L", .01), ("FUSE", .1), ("D", 0),
                 ("ZENER", 5.1), ("CP", 100e-6), ("C", 100e-9), ("C", 100e-6)],
    "devices": [("POT", 10000), ("LDR", 10000), ("NTC", 10000), ("SW", .05),
                ("BJT_NPN", 100), ("BJT_PNP", 100), ("NMOS", 2), ("LED", 0)],
    "packages": [("OPAMP", 1e5), ("NE555", 0), ("LM3914", 0), ("GATE", 0)],
}
# These native project kinds do not appear in the advertised placement enum.
# The four ideal dependent sources are instructional V/I indicators, not hardware.
PROJECT_PARTS = [("PMOS", 1.2), ("SCR", .0005), ("PV_PANEL", 1), ("TRAFO", .5),
                 ("VCVS", 2), ("VCCS", .01), ("CCVS", 10), ("CCCS", 2)]


# Explicit gaps are kept separate from "visual3d": a visible family exemplar
# does not imply a specific finish, body, marking, pin pattern or footprint.
# Original names, references and package ranges are retained without inventing
# a manufacturer × SKU Cartesian product the source catalog does not define.
VARIANT_GAPS = {
    "res_metal_film_param": "Axial didáctica; faltan tamaños SMD 01005–2512 y acabados de película/carbón por serie.",
    "res_power_wirewound": "Bloque cerámico genérico ≥5 W; faltan TO-247, variantes bobinadas y dimensiones por potencia.",
    "res_shunt_manganin": "Solo dos extremos; faltan Kelvin 4T, SMD 2512, redes y resistencia fusible.",
    "res_pot_lin_log": "Trimmer genérico; faltan RV16 de eje, reóstato, digipot y referencias lineal/log.",
    "res_ntc_ptc_ldr_mov": "NTC y LDR genéricos; faltan PTC, MOV, galgas y cotejo GL5528.",
    "cap_ceramic_film_mica": "C cambia con el valor; faltan SMD y diferenciación de película, mica, papel y polímero.",
    "cap_electrolytic_super_x2": "Electrolítico radial; faltan tantalio, supercondensador, variable, X1/X2/Y1/Y2.",
    "ind_power_toroid_choke": "Bobina axial; no acredita el toroide de 14 mm, 1210, ferrita, aire, modo común ni acoplado.",
    "xfmr_power_rf_flyback_3ph": "Cuatro terminales; faltan EI48 cotejado, aislamiento, toma central, audio, RF, flyback y 3Φ.",
    "xtal_quartz_saw_delay": "Cristal de cápsula metálica; faltan 3225, resonador, piezo, SAW y línea de retardo.",
    "diode_1n4004_rectifier": "La rama epoxi selecciona 1N4004/1N4001G por subtipo; D sin subtipo no la prueba. Faltan series y puentes 1Φ/3Φ.",
    "diode_1n4148_fast": "D de vidrio no identifica 1N4148, 1N914, UF4007 ni FR107; falta cotejar encapsulado.",
    "diode_schottky_1n5819": "Axial compartido; faltan cuerpos/serigrafía 1N5817/19 y SMA de SS14/34.",
    "diode_zener_1n4733a_tvs": "Zener axial; faltan BZX55/84 y TVS SMAJ/SMBJ/SMCJ específicos.",
    "diode_special_rf_opto": "Varactor axial; faltan SOD-323, TO-18, BPW34, túnel, PIN, Gunn, avalancha y VCSEL.",
    "led_rgb_uv_ir": "LED radial; verificar número de patas, lente, color, RGB, UV e IR por referencia.",
    "bjt_npn_2n2222_family": "TO-92 compartido; faltan TO-18, TO-220, TO-3 y patillaje individual.",
    "bjt_pnp_2n3906_darlington": "TO-92 compartido; faltan potencia, Darlington y patillaje individual.",
    "jfet_2n5457_j201": "TO-92 genérico; revisar marcación y orden de terminales de J201, 2N5457 y J113.",
    "mosfet_n_2n7000_irf540n": "TO-92 compartido; faltan TO-220 y SOT-23 por referencia.",
    "mosfet_p_irf9540n_bs250": "TO-92 compartido; faltan IRF9540N TO-220 y AO3401A SOT-23.",
    "power_scr_triac_igbt_sic_gan": "SCR/IGBT/TRIAC genéricos; faltan TO-247 y variantes DIAC, SiC, GaN, UJT/PUT.",
    "ic_opamp_lm741_tl072_lm358": "DIP-8/adaptador no representa SOIC, todos los simples, dobles ni cuádruples.",
    "ic_comp_inamp_audio": "Visor mecánico: AD620, LM393 y TDA2030A. No acredita sus patas en circuito ni las demás variantes.",
    "ic_timer_ne555_family": "NE555 DIP-8/adaptador no acredita NE556 ni TLC555.",
    "ic_reg_lm78xx_lm317_tl431": "TO-220 compartido; faltan SOT-223 y referencias ajustables o de baja caída identificadas.",
    "ic_adc_dac_ads1115_mcp4725": "Adaptador LM3914: no es un módulo ADS1115/MCP4725 ni los demás ADC/DAC.",
    "ic_pll_dds_mux_ad633": "Visor mecánico: CD4051B y AD9833. Faltan variantes, entre otras multiplicador, PLL, SCF y RMS-DC.",
    "dig_ttl_cmos_gates": "DIP-14 genérico; faltan SOIC-14 y diferenciación de familias, funciones y marcajes.",
    "dig_ff_counters_msi_alu": "Visor mecánico: 74LS74A, 74LS193 y 74LS245. Una puerta no acredita registros, multiplexores o ALU.",
    "mcu_arduino_uno_atmega328p": "UNO R3 didáctica; falta cotejo de placa, conectores y cara inferior. No acredita Nano.",
    "cpu_riscv_rv32im": "Portadora conceptual. La ISA no especifica la geometría de un procesador físico.",
    "mcu_stm32_esp32_rp2040_pic_fpga": "Geometría de ejemplo LQFP-64 y CSG324, sin cotejo de un kit físico ni sus circuitos.",
    "mem_eeprom_sram_flash_dram": "Adaptador SOIC-8; sin distinción de memorias, DIP, BGA ni microSD.",
    "sens_suite_temp_dist_imu_env": "HC-SR04 didáctico no acredita los demás sensores de temperatura, distancia, IMU, fuerza, corriente y ambiente.",
    "act_motor_dc_coupled": "Servo didáctico, no motor CC 37D, BLDC ni NEMA 17.",
    "pwr_converters_drivers_renewables": "Panel FV no demuestra los convertidores, controladores, baterías, BMS ni red trifásica.",
    BENCH_ID: "Tres modelos GW Instek identificados; HDG3000B identifica solo la serie. No hay cotejo métrico multivista.",
    "inst_advanced_vna_spec_logic_fluke": "Instrumentación virtual no equivale a carcasas, escalas, conectores ni pantallas de los modelos citados.",
    BOARD_ID: "Base verde sin marca confirmada. La placa de producto negra es distinta. Faltan otras capacidades, conectores y sondas por modelo.",
    "prot_switches_relays_opto": "Pulsador y fusible aislados; faltan interruptores, relés, contactores, disyuntores y optoacopladores.",
    "disp_lcd_oled_tft_7seg_ws2812": "LCD 16×2 no cubre 20×4, OLED, TFT, 7/14 segmentos, MAX7219, WS2812B ni teclado.",
    "rf_telecom_em_2d": "Cálculos y gráficas sin correspondencia física de antenas, módulos y líneas por referencia.",
    "ctrl_robotics_plc_trms": "Cuerpo genérico de PLC sin cotejar plantas, robot, TRMS, PLC Siemens, HMI ni neumática.",
    REPAIR_ID: "Una acción por herramienta no demuestra todas sus puntas, accesorios, dimensiones y acabados.",
    "vlsi_cmos_pdk_stdcell": "Dado didáctico sin correspondencia con celdas, litografía ni microscopía de fabricación.",
    "bio_ecg_ppg_educational": "Portadora genérica; faltan placa, contactos y aislamiento de ECG, PPG, EMG y EEG.",
    "cad_enclosure_f3d_stl": "Disipador genérico; no acredita cuerpo CAD importado, material ni fabricación.",
    "phys_general_ii_iii_bench": "Sin montajes físicos individualizados para mecánica, fluidos, termodinámica, óptica y campos.",
}


def variant_inventory(entries, audit, geometry):
    if set(VARIANT_GAPS) != {entry["id"] for entry in entries}:
        raise ValueError("update visual variant review for every catalog ID")
    rows = {row["id"]: row for row in audit["rows"]}
    for e in entries:
        row = rows[e["id"]]
        if e.get("referenceParityVerified") is not False:
            raise ValueError(f"{e['id']}: review measured reference evidence before claiming parity")
        row.update(manufacturers_listed=e["manufacturers"], package_spec=e["package3d"],
                   technical_reference_not_photo=e["datasheetRef"], unresolved=VARIANT_GAPS[e["id"]],
                   exact_variant_visual_parity=False)
    board = rows[BOARD_ID]
    size = re.search(r"Breadboard_(\d+)", board["package_spec"])
    board["catalog_points"] = int(size[1]) if size else None
    board["active_mesh_sockets"] = geometry["board_mesh_sockets"]
    if size and board["active_mesh_sockets"] != board["catalog_points"]:
        board["discrepancy"] = "Active grid differs from the named catalog capacity"
        board["socket_delta"] = board["active_mesh_sockets"] - board["catalog_points"]
    return audit


def workshop_head_models(scene, exercise):
    """Audit the 14 visible selected heads and both mutually exclusive ESD states.

    This is a strict static source contract, not evidence of rendering. Keep
    the Qt capture checks as the independent proof for selection and wear.
    """
    expected = {
        "tool_flush_cutter": "Pliers", "tool_wire_stripper": "Pliers",
        "tool_crimper": "Pliers", "tool_soldering_iron": "SolderPencil",
        "tool_continuity_probe": "Probe", "tool_microscope": "StereoScope",
        "tool_thermal_cam": "Infrared", "tool_desolder_pump": "SolderPencil",
        "tool_hot_air": "HotAir", "tool_bga_rework": "Reflow",
        "tool_ultrasonic_cleaner": "Tank", "tool_programmer": "HeaderClip",
        "tool_screwdriver_kit": "PrecisionDriver", "tool_esd_kit": "Cuff",
    }
    source = re.sub(r'//[^\n]*|/\*.*?\*/', '', scene, flags=re.S)
    # No optional wildcard between the selector and '?' on ordinary heads.
    heads = re.findall(r'Repeater3D\s*\{\s*model:\s*tray\.tool\s*===\s*"(tool_[a-z_]+)"'
                       r'\s*\?\s*1\s*:\s*0\s*delegate:\s*(\w+)\s*\{'
                       r'\s*objectName:\s*"wkHead_(tool_[a-z_]+)"', source)
    held = re.findall(r'Repeater3D\s*\{\s*model:\s*tray\.tool\s*===\s*"tool_esd_kit"'
                      r'\s*&&\s*!tray\.coupon\.grounded\s*\?\s*1\s*:\s*0'
                      r'\s*delegate:\s*Cuff\s*\{\s*objectName:\s*"wkHead_tool_esd_kit"'
                      r'\s*;?\s*(?:y:\s*[0-9.]+\s*;?\s*)?visible:\s*!tray\.coupon\.grounded\s*;?\s*\}\s*\}',
                      source)
    worn = re.findall(r'\bNode\s*\{\s*objectName:\s*"wkStrap"\s*;?\s*visible:\s*tray\.coupon\.grounded'
                      r'\s*;?\s*Repeater3D\s*\{\s*model:\s*tray\.coupon\.grounded\s*\?\s*1\s*:\s*0'
                      r'\s*delegate:\s*Cuff\s*\{\s*objectName:\s*"wkWorn"([^{}]*)\}\s*\}\s*\}',
                      source)
    if (len(held) != 1 or len(worn) != 1 or re.search(r'\bvisible\s*:', worn[0])
            or len(re.findall(r'objectName:\s*"wkWorn"', source)) != 1
            or len(re.findall(r'objectName:\s*"wkStrap"', source)) != 1):
        raise ValueError("ESD cuff: require one ungrounded head and one grounded strap")
    heads.append(("tool_esd_kit", "Cuff", "tool_esd_kit"))
    if (sorted(re.findall(r'objectName:\s*"wkHead_(tool_[a-z_]+)"', source)) != sorted(expected)
            or set(expected) != set(exercise)
            or sorted(heads) != sorted((tool, kind, tool) for tool, kind in expected.items())):
        raise ValueError("missing, duplicated, guarded or swapped workshop head")
    # Shared component classes still represent different physical ends.
    for tool, setting in (("flush_cutter", 'pattern: "shear"'),
                          ("wire_stripper", 'pattern: "strip"'),
                          ("crimper", 'pattern: "die"'),
                          ("soldering_iron", "pump: false"),
                          ("desolder_pump", "pump: true")):
        if not re.search(r'objectName:\s*"wkHead_tool_' + tool + r'"\s*;\s*'
                         + re.escape(setting) + r'\s*;?\s*\}', source):
            raise ValueError(f"{tool}: unexpected working head configuration")
    return {tool: kind for _, kind, tool in heads}


def uno_servo_contract(uno, arm_marker):
    """Check the source wiring of the instantiated horn; runtime Qt tests prove movement."""
    uno = re.sub(r"//[^\n]*|/\*.*?\*/", "", uno, flags=re.S)
    braces = re.compile(r""" "(?:\\.|[^"\\])*" | '(?:\\.|[^'\\])*' | [{}] """, re.X)

    def body(source, opening):
        depth = 0
        for token in braces.finditer(source, opening):
            if token[0] == "{":
                depth += 1
            elif token[0] == "}":
                depth -= 1
                if depth == 0:
                    return source[opening + 1:token.start()]
        return ""

    servo = re.search(r'\bRepeater3D\s*\{\s*model\s*:\s*'
                      r'\(\s*!bench\.assemblyView\s*\|\|\s*bench\.servoInUse\s*\)\s*\?\s*'
                      r'\(\s*bench\.multiServoActive\s*\?\s*bench\.multiServoPins\.length\s*:\s*1\s*\)'
                      r'\s*:\s*0\s*delegate\s*:\s*Node\s*(\{)\s*id\s*:\s*srvNode\b', uno)
    if not servo:
        return False
    delegate = body(uno, servo.start(1))
    declarations = re.split(r'\bPart\s*\{', delegate, maxsplit=1)[0]
    if not all(re.search(expr, declarations, re.M) for expr in (
            r'^\s*readonly property var selectedServo:\s*bench\.multiServoActive\s*\?\s*'
            r'bench\.multiServoPins\[\s*index\s*\]\s*:\s*bench\.servoForKey\("UNO_SERVO"\)[ \t]*$',
            r'^\s*readonly property string pinKey:\s*selectedServo\s*\?\s*selectedServo\.pin\s*:\s*"9"[ \t]*$',
            r'^\s*readonly property var angle:\s*bench\.servoAngleForPin\(\s*pinKey\s*\)[ \t]*$')):
        return False
    horn = re.search(r'\bRepeater3D\s*\{\s*model\s*:\s*srvNode\.angle\s*===\s*null\s*\?\s*0\s*:\s*1'
                     r'\s*delegate\s*:\s*Node\s*(\{)\s*objectName\s*:\s*"arduino-servo-horn-D"'
                     r'\s*\+\s*srvNode\.pinKey[ \t]*$', delegate, re.M)
    if not horn:
        return False
    moving = body(delegate, horn.start(1))
    arm = re.search(r'\bPart\s*(\{)', moving)
    return (arm is not None and
            re.search(r'^\s*eulerRotation\.y:\s*srvNode\.angle\s*-\s*90[ \t]*$', moving[:arm.start()], re.M)
            is not None and re.sub(r"\s+", "", arm_marker) in
            re.sub(r"\s+", "", body(moving, arm.start(1))))


def uno_servo_self_test():
    source = (ROOT / "src/lab_3d/qml/ArduinoBench.qml").read_text(encoding="utf-8")
    pick = 'objectName: srvNode.index === 0 ? "UNO_SERVO" : ("UNO_SERVO_" + srvNode.pinKey)'
    mutations = (
        ("fixed index", "bench.multiServoPins[index] :", "bench.multiServoPins[0] :"),
        ("fixed pin", "selectedServo ? selectedServo.pin", 'selectedServo ? "9"'),
        ("aggregate angle", "readonly property var angle: bench.servoAngleForPin(pinKey)",
         "readonly property var angle: bench.actuators.servoAngleDeg"),
        ("always visible horn", "model: srvNode.angle === null ? 0 : 1", "model: 1"),
        ("fixed horn", "eulerRotation.y: srvNode.angle - 90", "eulerRotation.y: 0"),
        ("fixed pick", pick, 'objectName: "UNO_SERVO"'),
    )
    if not uno_servo_contract(source, pick):
        raise ValueError("actual UNO servo wiring rejected")
    for label, original, replacement in mutations:
        if original not in source or uno_servo_contract(source.replace(original, replacement)
                                                         + "\n// " + original, pick):
            raise ValueError(f"UNO negative control failed: {label}")
    print("UNO source contract: actual source accepted, six mutations rejected")


def catalog_scene_audit(entries, mesh_nodes, local_build, catalog_version=None):
    """Reviewed crosswalk, not a 1:1 model count or proof of rendered pixels."""
    # Catalog families include multiple packages; a type match covers only
    # the example named here. One BenchComp kind can also serve two entries.
    bench = {
        "res_metal_film_param": ("R", "axial, no SMD"),
        "res_pot_lin_log": ("POT", "trimmer"),
        "res_ntc_ptc_ldr_mov": ("NTC LDR", "NTC y LDR, no toda la familia"),
        "cap_ceramic_film_mica": ("C", "disco o cuerpo radial según valor"),
        "cap_electrolytic_super_x2": ("CP", "electrolítico radial"),
        "ind_power_toroid_choke": ("L", "bobina axial"),
        "xfmr_power_rf_flyback_3ph": ("TRAFO", "transformador de cuatro terminales"),
        "diode_1n4004_rectifier": ("D", "rectificador 1N4004/1N4001G"),
        "diode_1n4148_fast": ("D", "cápsula de vidrio genérica, no identificación de modelo"),
        "diode_zener_1n4733a_tvs": ("ZENER", "Zener axial"),
        "led_rgb_uv_ir": ("LED", "radial o RGB de cátodo común"),
        "bjt_npn_2n2222_family": ("BJT_NPN", "TO-92 compartido"),
        "bjt_pnp_2n3906_darlington": ("BJT_PNP", "TO-92 compartido"),
        "mosfet_n_2n7000_irf540n": ("NMOS", "TO-92 compartido"),
        "mosfet_p_irf9540n_bs250": ("PMOS", "TO-92 compartido"),
        "power_scr_triac_igbt_sic_gan": ("SCR", "SCR con cuerpo compartido, no toda la familia"),
        "ic_opamp_lm741_tl072_lm358": ("OPAMP", "DIP-8 o adaptador"),
        "ic_timer_ne555_family": ("NE555", "DIP-8 o adaptador"),
        "ic_adc_dac_ads1115_mcp4725": ("LM3914", "adaptador LM3914, no módulo ADS1115"),
        "dig_ttl_cmos_gates": ("GATE", "compuerta DIP-14, no toda la serie"),
        "pwr_converters_drivers_renewables": ("PV_PANEL", "panel FV, no todos los convertidores"),
        "prot_switches_relays_opto": ("FUSE SW", "fusible y pulsador, no relés ni optoacopladores"),
    }
    qml = {
        "mcu_arduino_uno_atmega328p": ('objectName: "UNO_RESET"', "UNO R3, no Nano"),
        "sens_suite_temp_dist_imu_env": ('caption: "HC-SR04"', "HC-SR04, no todos los sensores"),
        "act_motor_dc_coupled": ('objectName: srvNode.index === 0 ? "UNO_SERVO" : ("UNO_SERVO_" + srvNode.pinKey)',
                                 "servo, no motor CC 37D"),
        "disp_lcd_oled_tft_7seg_ws2812": ("bench.lcdCell(", "LCD 16×2, no OLED ni TFT"),
    }
    glb = {
        "inst_gds1202b_gdm8341_gpe2323_hantek": ("GDS1202B_CARCASA", "GDM_CARCASA", "GPE_CARCASA", "HK_CARCASA"),
        "conn_breadboard_cables_probes": ("PB_CUERPO", "PB_HOYOS"),
    }
    gaps = {
        "res_power_wirewound": "No se verificó el cuerpo de potencia en este banco histórico.",
        "dig_ff_counters_msi_alu": "GATE no acredita un contador, registro ni ALU.",
    }
    # The extended fixture is separate from the original project fixture.
    # Neither changes the advertised enum nor proves a working solver.
    extended = {
        "res_shunt_manganin": ("SHUNT", "puente de dos terminales, no Kelvin de cuatro hilos"),
        "xtal_quartz_saw_delay": ("XTAL", "cápsula ovalada HC-49, sin confirmar modelo comercial"),
        "diode_schottky_1n5819": ("SCHOTTKY", "Schottky axial en epoxi, sin acreditar variante comercial"),
        "diode_special_rf_opto": ("VARACTOR", "diodo axial compartido"),
        "jfet_2n5457_j201": ("JFET", "TO-92 compartido"),
        "ic_reg_lm78xx_lm317_tl431": ("REGULATOR", "TO-220 compartido"),
        "power_scr_triac_igbt_sic_gan": ("IGBT TRIAC", "TO-220 compartido"),
    }
    # Demonstration carriers are project-load fixtures, NOT live placement
    # kinds. Presence here states no result until the native frames pass.
    carriers = {
        "cpu_riscv_rv32im": ("RISCV", "QFN-48 ilustrativo, no CPU física verificada"),
        "mcu_stm32_esp32_rp2040_pic_fpga": ("MCU_BOARD FPGA", "LQFP-64 y CSG324 didácticos, no kits específicos"),
        "mem_eeprom_sram_flash_dram": ("MEM_IC", "SOIC-8 sobre adaptador, sin tipo de memoria específico"),
        "ctrl_robotics_plc_trms": ("PLC_MOD", "bornera de dos posiciones, no PLC/robot comercial"),
        "vlsi_cmos_pdk_stdcell": ("VLSI_DIE", "dado y microhilos ilustrativos, no transistores ni proceso"),
        "bio_ecg_ppg_educational": ("ECG_MOD", "cuerpo LFCSP-20, no módulo biomédico identificado"),
        "cad_enclosure_f3d_stl": ("HEATSINK", "extrusión de seis aletas, no el CAD exportado"),
        "ic_comp_inamp_audio": ("INAMP_IC", "SOIC-8 + resistor RG didáctico, no integrado comercial verificado"),
        "ic_pll_dds_mux_ad633": ("RF_IC", "portador MSOP-10 + cristal RF ilustrativo, no módulo comercial"),
        "dig_ff_counters_msi_alu": ("MSI_IC", "SOIC-16 con marca de pin 1, no familia comercial completa"),
        "inst_advanced_vna_spec_logic_fluke": ("VINST_POD", "módulo portátil OLED + 2 SMA ilustrativo, no instrumento físico"),
        "rf_telecom_em_2d": ("RF_MOD", "meandro microstrip oro + SMA didáctico, no placa RF calibrada"),
        "pcb_fab_repair_tools": ("PCB_COUPON", "cupón de prueba con 32 contactos; no se verifican capas, acabado ni fabricación"),
        "phys_general_ii_iii_bench": ("PHYS_RIG", "dos bobinas laterales y sonda ilustrativa; no es un par de Helmholtz coaxial"),
    }
    carrier_kinds = {k for names, _ in carriers.values() for k in names.split()}
    if carrier_kinds != {spec[0] for spec in CARRIERS} or len(carrier_kinds) != len(CARRIERS):
        raise ValueError("carrier fixture or family mapping needs review")
    extra = {k for names, _ in extended.values() for k in names.split()}
    if extra != {spec[0] for spec in EXTENDED} or len(extra) != len(EXTENDED):
        raise ValueError("extended project fixture or family mapping needs review")
    ideal = {"VCVS", "VCCS", "CCVS", "CCCS"}
    placeable = {k for group in PARTS.values() for k, _ in group}
    project = {k for k, _ in PROJECT_PARTS}
    kinds = placeable | project
    if extra & kinds or not (set(extended) | {"pcb_fab_repair_tools"}) <= {e["id"] for e in entries}:
        raise ValueError("project mesh coverage or catalog ID needs review")
    if kinds != ideal | {k for names, _ in bench.values() for k in names.split()}:
        raise ValueError("catalog to BenchComp mapping needs review")
    if len({e["id"] for e in entries}) != len(entries):
        raise ValueError("duplicate catalog ID")
    # The known older portable catalogs have fewer declarations. They still
    # must match their exact historical sets, not an arbitrary subset.
    base_declared = set(bench) | set(qml) | set(glb)
    declared_models = base_declared | set(extended) | {"res_power_wirewound"} | set(carriers)
    # Older portable sets predate the seven new carriers. Keep the former
    # exact set; never silently approve an arbitrary subset of today's flags.
    pre_expansion = declared_models - {
        "ic_comp_inamp_audio", "ic_pll_dds_mux_ad633", "dig_ff_counters_msi_alu",
        "inst_advanced_vna_spec_logic_fluke", "rf_telecom_em_2d", "pcb_fab_repair_tools",
        "phys_general_ii_iii_bench"}
    historical_models = pre_expansion | {"dig_ff_counters_msi_alu"}
    actual_flags = {e["id"] for e in entries if e["layers"]["visual3d"]}
    choices = [declared_models]
    if not local_build and catalog_version == "4.0.0":
        choices = [base_declared, base_declared | set(gaps), historical_models]
    elif not local_build and catalog_version == "4.0.1":
        choices = [base_declared, historical_models]
    elif not local_build and catalog_version == "4.0.2":
        choices.append(pre_expansion)
    if (len(entries) != 49 or declared_models != {e["id"] for e in entries}
            or actual_flags not in choices):
        raise ValueError(f"catalog declarations changed; review scene crosswalk: {sorted(actual_flags ^ declared_models)}")
    required = {name for names in glb.values() for name in names}
    if not required <= mesh_nodes:
        raise ValueError(f"unreachable mesh nodes: {sorted(required - mesh_nodes)}")
    source = {}
    if local_build:
        src = ROOT / "src/lab_3d"
        def read(filename):
            return (src / filename).read_text(encoding="utf-8")
        resources, main, uno = read("resources.qrc"), read("qml/Main.qml"), read("qml/ArduinoBench.qml")
        # The first servo keeps its original pick ID; the others follow their pin.
        # Check the instantiated delegate and moving arm, not a caption or comment.
        if not uno_servo_contract(uno, qml["act_motor_dc_coupled"][0]):
            raise ValueError("missing UNO servo delegate, per-pin drive or moving arm")
        uno = re.sub(r"//[^\n]*|/\*.*?\*/", "", uno, flags=re.S)
        if (not all(name in resources for name in ("qml/Main.qml", "qml/ArduinoBench.qml"))
                or not all(name in main for name in ("ArduinoBench {", "source: sceneGlbUrl", "model: bridge.dynamicMeshes"))
                or not all(key in uno for key, _ in qml.values())):
            raise ValueError("missing QML scene consumer or UNO accessory marker")
        bridge = read("LabBridge.cpp").split("void LabBridge::rebuildDynamicMeshes()", 1)[1].split("\n}", 1)[0]
        dynamic = set(re.findall(r'\bc\.kind\s*==\s*"([A-Z0-9_]+)"', re.sub(r"//[^\n]*|/\*.*?\*/", "", bridge, flags=re.S)))
        schema = read("LiveControlServer.cpp").split('schemaObj("place_component"', 1)[1].split("schemaObj(", 1)[0]
        enum = re.search(r'"kind"\s*,\s*propEnum\("string",\s*\{([^}]+)\}', schema)
        declared = set(re.findall(r'"([^"]+)"', enum[1])) if enum else set()
        # BATT1 is switched from Project 1, not place_component or the
        # eight-part fixture. List it explicitly as a mesh without a fixture.
        panel_kinds = {"BATTERY"}
        button = main.partition('objectName: "btnP1Battery"')[2].partition("}")[0]
        switch = read("LabBridge.cpp").partition("bool LabBridge::toggleProyecto1Battery(")[2].partition("\n}")[0]
        battery = bridge.partition('c.kind == "BATTERY"')[2].partition("} else if")[0]
        button, switch, battery = (re.sub(r"//[^\n]*|/\*.*?\*/", "", s, flags=re.S) for s in (button, switch, battery))
        if (panel_kinds & (kinds | extra | carrier_kinds)
                or "onClicked:" not in button or ".toggleProyecto1Battery(" not in button
                or '"BATT1"' not in switch or not re.search(r'kind\s*=\s*"BATTERY"', switch)
                or not re.search(r"psu\.ch1On\s*=\s*false", switch)
                or "Shape::BeveledBox" not in battery or battery.count("cables.add(") != 2):
            raise ValueError("missing Project 1 battery switch, housing or insulated pair")
        expected_meshes = kinds | extra | carrier_kinds | panel_kinds
        if (carrier_kinds & (kinds | extra) or "carrier::visit(" not in bridge
                or "package::upload(" not in read("CarrierGeometry.h")):
            raise ValueError("carrier routes lost or duplicated")
        # The upgraded power block also routes its own radial leads. Do not
        # count the predicate if the actual geometry branch is disconnected.
        active = re.sub(r"\s+", "", re.sub(r"//[^\n]*|/\*.*?\*/", "", bridge, flags=re.S))
        power_mesh = ('powerBlock=c.kind=="R"&&c.ratedPowerW>=5.;' in active
                      and 'if(powerBlock){radialLeads(' in active and "Shape::BeveledBox" in active)
        if declared != placeable or dynamic != expected_meshes or not power_mesh:
            raise ValueError(f"placement delta {sorted(declared ^ placeable)}, mesh delta {sorted(dynamic ^ expected_meshes)} or missing power-resistor branch")
        source = {"LabBridge::rebuildDynamicMeshes": sorted(dynamic), "place_component": sorted(placeable),
                  "project_fixtures_outside_enum": sorted(project),
                  "panel_only_kinds": sorted(panel_kinds),
                  "extended_project_fixtures": sorted(extra),
                  "carrier_project_fixtures": sorted(carrier_kinds),
                  "project_meshes_without_fixture": sorted(dynamic - kinds - extra - carrier_kinds)}
    rows = []
    for entry in sorted(entries, key=lambda e: (e["category"], e["id"])):
        key = entry["id"]
        row = {"id": key, "category": entry["category"], "name": entry["name"],
               "declared_visual3d": entry["layers"]["visual3d"]}
        if key in glb:
            row.update(status="scene_nodes", active_mesh_nodes=glb[key])
        elif key == "pcb_fab_repair_tools":
            # Individually verified tool routes, not a complete 3D station.
            # The master's visual3d flag describes the family, not these routes.
            row["status"] = "source_not_checked"
            if local_build:
                tools = json.loads((ROOT / "data/catalog/fault_taxonomy_v4.json").read_bytes())["workbenchTools"]
                names = ("caliperTool", "caliperFixed", "caliperSliding", "caliperReadout")
                if (entry["electricalParams"]["toolsCount"] != len(tools)
                        or sum(t["id"] == "tool_caliper" and t["action"] == "measure_dimension" for t in tools) != 1
                        or not all(f'objectName: "{name}"' in main for name in names)
                        or 'bridge.activeTool = "tool_caliper"' not in main or "bridge.caliper" not in main
                        or "LabBridge::caliper() const" not in read("LabBridge.cpp")):
                    raise ValueError("missing caliper declaration, bridge or interactive QML markers")
                tool_ids = ["tool_caliper"]
                descriptions = ["calibre entre centros de orificios, sin certificar exactitud física"]
                tweezers = [tool for tool in tools if tool["id"] == "tool_tweezers"]
                if len(tweezers) != 1:
                    raise ValueError("missing unique ESD tweezer declaration")
                if tweezers[0]["functional3d"]:
                    pilot = ("fuseExtract", "fusePick", "fuseSeat", "fuseConfirm", "fuseCancel")
                    cutaway = read("qml/FuseCutaway.qml")
                    if (not all(f'"{name}"' in cutaway for name in pilot)
                            or 'toolId: "tool_tweezers"' not in cutaway
                            or 'qml/FuseCutaway.qml' not in read("resources.qrc")
                            or 'FuseCutaway {' not in main
                            or 'bridge.canReplaceFuse' not in main or 'bridge.repairFuse()' not in main
                            or 'lab::replaceVirtualFuse(m_state)' not in read("LabBridge.cpp")):
                        raise ValueError("missing interactive GDM fuse workshop route")
                    tool_ids.append("tool_tweezers")
                    names += pilot
                    descriptions.append("pinza ESD para fusible virtual del GDM, corte didáctico")
                exercise = {t["id"]: t for t in tools if t["id"] not in {"tool_caliper", "tool_tweezers"}}
                coupon, scene = read("qml/WorkshopCoupon.qml"), read("qml/WorkshopScene.qml")
                test = (ROOT / "tests/workshop_ui.inc").read_text(encoding="utf-8")
                if (not all(f"qml/{s}.qml" in resources for s in ("Workshop", "WorkshopScene", "WorkshopCoupon"))
                        or 'objectName: "btnWorkshop"' not in main or "Workshop {" not in main
                        or "WorkshopScene {" not in read("qml/Workshop.qml")
                        or "scene.pick(" not in scene or "coupon.applyAt(" not in scene
                        or "workshop_ui.inc" not in read("main.cpp") or "sendQtMouseClick(" not in test
                        or "add_test(NAME lab3d_workshop" not in (ROOT / "CMakeLists.txt").read_text(encoding="utf-8")):
                    raise ValueError("missing 3D workshop launcher, real pick, resource or test")
                if set(re.findall(r'\bid: "(tool_[a-z_]+)"', coupon)) != set(exercise):
                    raise ValueError("repair coupon selectors and tool catalog differ")
                heads = workshop_head_models(scene, exercise)
                media = re.search(r'const QStringList tools\s*\{([^}]+)\}', test)
                selected = re.findall(r'"(tool_[a-z_]+)"', media[1]) if media else []
                if (not all(f"qml/{s}.qml" in resources for s in ("WorkshopBoard", "PrecisionDriver"))
                        or "WorkshopBoard {" not in scene
                        or sorted(selected) != sorted(exercise)
                        or 'snap("visual_" + tool + ".png")' not in test
                        or 'addCheck("wk_visual_" + tool' not in test
                        or 'objectName: "driverCrossPoint"' not in read("qml/PrecisionDriver.qml")
                        or "component Layer: Model" not in read("qml/WorkshopBoard.qml")):
                    raise ValueError("missing, swapped or untested 3D repair model")
                row["selected_head_types"] = heads
                for tool_id, item in exercise.items():
                    if not item["functional3d"]:
                        continue
                    check = "wk_" + tool_id
                    if (f'case "{tool_id}":' not in coupon or f'addCheck("{check}"' not in test
                            or item["verified3dCheck"] != "lab3d_workshop/" + check or not item["scope3d"]):
                        raise ValueError(f"{tool_id}: missing dedicated workshop action, scope or acceptance test")
                    tool_ids.append(tool_id)
                names += ("btnWorkshop", "workshopScene", "workshopCoupon")
                descriptions.append("taller en placa didáctica aislada; no interviene circuitos del usuario")
                row.update(status="partial", tool_id="tool_caliper", tool_ids=tool_ids,
                           qml_reference=list(names), scope=f"{len(tool_ids)}/{len(tools)}: " +
                           "; ".join(descriptions) + ".")
                # The stand-alone test coupon is a separate demonstrator; it
                # cannot attest to any of the workshop tools or actions.
                names, carrier_scope = carriers[key]
                row.update(carrier_fixture_kinds=names.split(), source_mesh_kinds=names.split(),
                           carrier_scope=carrier_scope)
        elif key in carriers:
            names, scope = carriers[key]
            row.update(status="partial" if local_build else "source_not_checked",
                       source_mesh_kinds=names.split(), scope=scope + "; sin equivalencia eléctrica ni comercial.")
            if local_build:
                row["carrier_fixture_kinds"] = names.split()
        elif key == "res_power_wirewound" and actual_flags in (declared_models, historical_models, pre_expansion):
            row.update(status="partial" if local_build else "source_not_checked", source_mesh_kinds=["R"],
                       scope="Cuerpo cerámico genérico para R nominal ≥5 W; rama de render, no variante certificada.")
        elif key in bench or key in qml or key in extended:
            row["status"] = "partial" if local_build else "source_not_checked"
            if key in bench:
                row.update(fixture_kinds=bench[key][0].split(), scope=bench[key][1])
            elif key in qml:
                row.update(qml_reference=qml[key][0], scope=qml[key][1])
            if key in extended and local_build:
                names, scope = extended[key]
                row.update(extended_fixture_kinds=names.split(), extended_scope=scope)
        else:
            row.update(status="no_scene_identified", scope=gaps.get(key, "Sin correspondencia 3D identificada."))
        rows.append(row)
    return {"scope": "Static source markers and reachable GLB mesh nodes only; not runtime or variant coverage.",
            "source_checked": local_build, "source_markers": source,
            "ideal_source_fixtures_not_physical_models": sorted(ideal),
            "counts": Counter(row["status"] for row in rows), "rows": rows}

# First row, package pin count, stored a/b/c/d/e mapped to physical pin numbers.
# The 555's shared trigger/threshold net is anchored at 2. LM3914 is a teaching
# adapter, not a claim of five-terminal equivalence to the complete device.
DIP_LAYOUT = {
    "OPAMP":  (6, 8, (3, 2, 6, 7, 4)),
    "NE555": (18, 8, (2, 7, 3, 8, 1)),
    "LM3914": (28, 18, (5, 2, 3, 7, 8)),
    "GATE": (41, 14, (1, 2, 3, 14, 7)),
}


def dip_hole(first, count, pin):
    # Pin 1 on F (5), return on E (4) across the actual upper centre groove.
    return f"H:5:{first+pin-1}" if pin <= count//2 else f"H:4:{first+count-pin}"


def part_fixture(group):
    """Place cases on distinct terminal strips with room for leads and the LM3914 bar."""
    if group in {"standard", "power"}:
        # Same sockets, values and camera; change only the rating and diode
        # subtype. Generic placement alone could pass with just bare leads.
        power = group == "power"
        yield dict(id="RatedR", kind="R", nominal=47, rated_power_w=5.0 if power else .25,
                   a="H:4:6", b="H:4:16")
        yield dict(id="AxialD", kind="D", nominal=0, subtype="1N4004" if power else "1N4148",
                   a="H:4:29", b="H:4:35")
        return
    if group == "legacy":
        # Deliberately impossible as a direct DIP. Preserve the saved nets;
        # the body needs an adapter, not five bare leads stretched to its centre.
        yield dict(id="Legacy741", kind="OPAMP", subtype="LM741", nominal=1e5,
                   a="H:4:6", b="H:4:46", c="H:5:6", d="H:5:46", e="H:5:26")
        yield dict(id="FormedLED", kind="LED", nominal=0, a="H:14:41", b="H:14:47")
        return
    for i, (kind, value) in enumerate(PROJECT_PARTS if group == "project" else PARTS[group]):
        row = (8, 20, 32, 44)[i % 4]
        col = 4 if i < 4 else 14
        pins = {"a": f"H:{col}:{row-3}", "b": f"H:{col}:{row+3}"}
        if kind in {"POT", "BJT_NPN", "BJT_PNP", "NMOS", "PMOS", "SCR"}:
            pins["c"] = f"H:{col}:{row}"
        if kind in {"TRAFO", "VCVS", "VCCS", "CCVS", "CCCS"}:
            pins.update(c=f"H:{col+1}:{row-3}", d=f"H:{col+1}:{row+3}")
        if kind == "LED":
            pins = {"a": "H:14:44", "b": "H:14:45"}
        if group == "packages":
            start, count, physical = DIP_LAYOUT[kind]
            pins = {key: dip_hole(start, count, pin) for key, pin in zip("abcde", physical)}
            if kind in ("OPAMP", "GATE"):
                pins["subtype"] = "LM741" if kind == "OPAMP" else "AND"
        yield dict(id=f"{kind}{i+1}", kind=kind, nominal=value, **pins)


def check_placement_schema(local, url, check):
    request = urllib.request.Request(url + "/mcp", headers={"Content-Type": "application/json"},
                                     data=b'{"jsonrpc":"2.0","id":1,"method":"tools/list","params":{}}')
    with local.open(request, timeout=10) as response:
        tools = json.load(response)["result"]["tools"]
    placement = next(t for t in tools if t["name"] == "place_component")
    properties = placement["inputSchema"]["properties"]
    declared = set(properties["kind"]["enum"])
    sampled = {kind for group in PARTS.values() for kind, _ in group}
    check("component-kinds", declared == sampled, sampled=sorted(sampled),
          missing=sorted(declared - sampled), unexpected=sorted(sampled - declared))
    return {"rated_power_w", "subtype"} <= set(properties)


def socket_contrast(image, board, corners):
    """All observable mouths in the overhead *empty* frame, not evidence of depth.

    The four corner projections are independent Qt coordinates. They span the
    same horizontal plane, viewed normally; interpolate actual rail locations,
    not 28 evenly spaced lanes. Measure contrast against the local plastic so
    a dark viewport or an occluded row cannot pass by global brightness alone.
    """
    from statistics import median
    w, h = image.size
    if len(corners) != 4 or not all(p["found"] and p.get("inside_window", True) for p in corners):
        raise ValueError("missing projected board corners")
    tl, tr, bl, br = [(p["x"] * w / p.get("window_width", w),
                       p["y"] * h / p.get("window_height", h)) for p in corners]
    pitch = math.dist(tl, tr) / 62.
    if (pitch < 9 or tr[0] <= tl[0] or bl[1] <= tl[1] or abs(tl[1]-tr[1]) > 1.5 or
            abs(tl[0]-bl[0]) > 1.5 or abs(math.dist(bl, br) / pitch - 62) > .1):
        raise ValueError("not a resolved overhead view of the board")
    pixels = image.convert("L")

    def sample(x, y):
        if not (0 < x < w and 0 < y < h):
            raise ValueError("cropped socket")
        return pixels.getpixel((math.floor(x), math.floor(y)))

    rails = board["rail_ys"]
    lanes = [("RAIL:" + str(i), y) for i, y in enumerate(rails)]
    for strip, centre in enumerate(board["strip_ys"]):
        for n in range(10):
            y = centre + (-.0125 if n < 5 else .0045) + (n % 5) * board["pitch"]
            lanes.append(("H:" + str(10 * strip + 9 - n), y))
    contrasts = {}
    for lane, position in lanes:
        v = (rails[0] - position) / (rails[0] - rails[3])
        for i in range(63):
            u = i / 62.
            x, y = tuple((1-v) * ((1-u)*a + u*b) + v * ((1-u)*c + u*d)
                         for a, b, c, d in zip(tl, tr, bl, br))
            centre = median(sample(x+dx*pitch*.052, y+dy*pitch*.052)
                            for dx, dy in ((0,0),(1,0),(-1,0),(0,1),(0,-1)))
            shoulder = median(sample(x+dx*pitch*.38, y+dy*pitch*.38)
                              for dx, dy in ((1,0),(-1,0),(0,1),(0,-1)))
            contrasts[f"{lane}:{i}"] = shoulder - centre
    weak = [key for key, value in contrasts.items() if value < 35]
    return dict(count=len(contrasts), low_contrast=len(weak), examples=weak[:12],
                minimum=min(contrasts.values()), median=median(contrasts.values()),
                threshold=35, pitch_px=round(pitch, 3))


def inspect_parts(call, check, shot, project_path=None, variants=False):
    from PIL import ImageChops
    call("set_ui_config", drawer_open=False, labs_panel_open=False, arduino_panel_open=False,
         analysis_panel_open=False, ai_panel_open=False, schematic_panel_open=False, selected_comp_id="")
    call("clear_breadboard")
    top = dict(view="Protoboard", pitch=-90, yaw=-6, distance=.16)
    call("set_camera_view", **top)
    empty = shot("components-empty")
    if not project_path:
        endpoints = ("RAIL:0:0", "RAIL:0:62", "RAIL:3:0", "RAIL:3:62")
        corners = [call("get_control_viewport_pos", endpoint=ep) for ep in endpoints]
        board = json.loads((LAB_3D.parent / "assets/scene_manifest.json").read_bytes())["breadboard"]
        contrast = socket_contrast(empty, board, corners)
        check("board-socket-contrast", contrast["count"] == 1764 and contrast["low_contrast"] == 0,
              corners=corners, **contrast)
        call("set_camera_view", view="Protoboard", pitch=-42, yaw=-14, distance=.18)
        shot("components-empty-oblique")
        call("set_camera_view", **top)
    w, h = empty.size
    groups = ("project",) if project_path else (*PARTS, "legacy")
    if variants:
        groups += ("standard", "power")
    standard = None
    for group in groups:
        call("clear_breadboard")
        rows = list(part_fixture(group))
        if project_path:
            # Load a normal, reproducible project into this test's isolated process.
            project = {"preset_id": 12, "comps": rows, "wires": [], "irradiance_wm2": 0}
            with project_path.open("x", encoding="utf-8") as f:
                json.dump(project, f, indent=2)
            call("load_project", path=str(project_path))
        else:
            for spec in rows:
                call("place_component", **spec)
        state = call("set_camera_view", **top)
        parts = {c["id"]: c for c in state["state"]["comps"]}
        check(group + "-state", state["ui"]["active_view"] == "Protoboard" and len(parts) == len(rows)
              and all(all(parts.get(s["id"], {}).get(k) == v for k, v in s.items()) for s in rows),
              fixture=rows, camera=state["ui"]["camera_summary"])
        # Compare to this session's empty board at exactly the same camera.
        # A changed patch shows a local render change, NOT photorealism or pin accuracy.
        image = shot("components-" + group)
        diff = ImageChops.difference(image, empty).convert("L")
        if group == "standard":
            standard = image
        if group == "power":
            variant_diff = ImageChops.difference(image, standard).convert("L")
        for s in rows:
            endpoints = (s["a"], s["b"])
            if group == "packages":
                # Sample the package centre, not two signal pins on the same side.
                first, count, _ = DIP_LAYOUT[s["kind"]]
                endpoints = (dip_hole(first, count, 1), dip_hole(first, count, count//2+1))
            points = [call("get_control_viewport_pos", endpoint=ep) for ep in endpoints]
            x, y = (round(sum(p[k] for p in points) / 2) for k in ("x", "y"))
            r = max(12, round(h * .032))
            box = (x-r, y-r, x+r, y+r)
            valid = all(p["found"] and 0 < p["x"] < w and 0 < p["y"] < h for p in points)
            changed = sum(diff.crop(box).histogram()[24:]) if valid else 0
            label = group + "-" + s["id"] if group in ("power", "standard") else s["id"]
            check("local-change-" + label, valid and changed >= .01 * (2*r)**2,
                  box=box, changed_pixels=changed, endpoints=points)
            if group == "power":
                changed = sum(variant_diff.crop(box).histogram()[16:]) if valid else 0
                check("variant-switch-" + s["id"], valid and changed >= .01 * (2*r)**2,
                      box=box, changed_pixels=changed, fixture=s)
            if s["id"] == "Legacy741":
                # On each span require visible coloured insulation instead of
                # a generic bare-metal fan. Native --fit-test checks actual geometry.
                for side, t in (("left", .25), ("right", .75)):
                    cx = round((1-t)*points[0]["x"] + t*points[1]["x"])
                    strip = (cx-r, y-2*r, cx+r, y+3*r)
                    pixels = image.crop(strip).tobytes()
                    delta = diff.crop(strip).tobytes()
                    count = sum(d >= 24 and max(red, green, blue)-min(red, green, blue) >= 32
                                for red, green, blue, d in zip(pixels[::3], pixels[1::3], pixels[2::3], delta))
                    check("adapter-insulation-" + side, valid and count >= r,
                          box=strip, colored_pixels=count, minimum=r)
        call("set_camera_view", view="Protoboard", pitch=-42, yaw=-14, distance=.18)
        oblique = shot("components-" + group + "-oblique")
        if group == "passives" and oblique.size == (1920, 1080):
            # Fixed camera fixture: sample body surfaces, not the bands, end caps
            # or wire leads. A missing custom mesh previously passed local-change
            # because the generic trim still renders after replacing the Repeater.
            for part, box, channel, min_fraction in (
                ("resistor", (680, 420, 690, 428), "warm", .25),
                ("inductor", (834, 400, 896, 417), "copper", .08),
                ("electrolytic", (872, 592, 915, 609), "blue", .30),
            ):
                rgb = oblique.crop(box).tobytes()
                pixels = list(zip(rgb[::3], rgb[1::3], rgb[2::3]))
                if channel == "blue":
                    matching = sum(b-r > 25 and b-g > 9 for r,g,b in pixels)
                else:
                    matching = sum(r-b > (36 if channel == "warm" else 32)
                                   and r-g > (8 if channel == "warm" else 13)
                                   for r,g,b in pixels)
                check("solid-surface-" + part, matching >= min_fraction*len(pixels),
                      box=box, matching=matching, total=len(pixels),
                      minimum_fraction=min_fraction)


# Project-only mesh fixtures. Give a three-pin package three adjacent clips;
# a and b flank c. The last four cases span four pitches and have NO sense
# leads, even if the catalog example is a Kelvin shunt.
# kind, nominal, upper/lower strip, centre, body height, interior half-width
# and half-height in mm for an oblique inspection. The SHUNT sample is
# the manganin bridge, not white ceramic on the white board. Strip 9 keeps
# dark TO-220 housings projected over the board rather than the dark desk.
EXTENDED = (
    ("IGBT",      1.,     9, 13, 12.2, 3.4, 2.35),
    ("JFET",      .0015,  9, 24,  9.5, 1.3, 1.10),
    ("REGULATOR", 5.,     9, 35, 12.2, 3.4, 2.35),
    ("TRIAC",     .0005,  9, 46, 12.2, 3.4, 2.35),
    ("SCHOTTKY",  .25,   14, 13,  5.5, 1.5,  .75),
    ("VARACTOR",  25e-12,14, 24,  5.5, 1.2,  .56),
    ("SHUNT",     .10,   14, 35,  9.2, 3.7,  .50),
    ("XTAL",      16e6,  14, 46,  8.9, 3.6, 1.15),
)


def extended_fixture():
    for kind, nominal, strip, row, *_ in EXTENDED:
        step = 1 if strip == 9 else 2
        part = dict(id=kind + "1", kind=kind, nominal=nominal,
                    a=f"H:{strip}:{row-step}", b=f"H:{strip}:{row+step}")
        if step == 1:
            part["c"] = f"H:{strip}:{row}"
        yield part


def inspect_extended(call, check, shot, project_path):
    """Evidence for project loading, projected sockets and solid surfaces.

    The metal at the socket and the package itself are independent tests.
    Neither proves pin-to-case continuity, an electrical model or the part ID.
    """
    from PIL import ImageChops
    rows = list(extended_fixture())
    with project_path.open("x", encoding="utf-8") as f:
        json.dump(dict(preset_id=12, comps=rows, wires=[]), f, indent=2)
    call("set_preset", preset_id=12)
    call("clear_breadboard")
    call("set_ui_config", drawer_open=False, labs_panel_open=False, arduino_panel_open=False,
         analysis_panel_open=False, ai_panel_open=False, schematic_panel_open=False, selected_comp_id="")
    # Align the camera with the row axis. Keep the same preset so the empty
    # and populated boards have exactly the same viewport and status bars.
    side = dict(view="Protoboard", pitch=-32, yaw=-6, distance=.18)
    call("set_camera_view", **side)
    empty = shot("extended-empty")
    call("load_project", path=str(project_path))
    call("set_camera_view", view="Protoboard", pitch=-90, yaw=-6, distance=.16)
    shot("extended-top")
    call("set_camera_view", view="Protoboard", pitch=-45, yaw=-20, distance=.17)
    shot("extended-oblique")
    call("set_camera_view", **side)
    image = shot("extended-side")
    snapshot = call("lab_state")
    state, ui = snapshot["state"], snapshot["ui"]
    actual = {s["id"]: s for s in state["comps"]}
    sockets = [s[k] for s in rows for k in "abc" if k in s]
    check("extended-state", len(actual) == len(state["comps"]) == len(rows)
          and not state["wires"] and len(set(sockets)) == len(sockets) == 20
          and all(actual.get(s["id"], {}).items() >= s.items() for s in rows)
          and all(not (s["pin_a_disc"] or s["pin_b_disc"] or s["lifted"]) for s in actual.values()),
          fixture=rows, observed=state["comps"])
    camera = [float(n) for n in ui["camera_summary"].split(",")]
    check("extended-camera", ui["active_view"] == "Protoboard" and not ui["drawer_open"]
          and camera == [side[k] for k in ("pitch", "yaw", "distance")], camera=camera)
    diff = ImageChops.difference(image, empty).convert("L")
    w, h = image.size
    a = math.radians(-side["pitch"])
    for spec, (_, _, strip, _, height, rx, ry) in zip(rows, EXTENDED):
        kind = spec["kind"]
        points = [call("get_control_viewport_pos", endpoint=spec[k]) for k in "abc" if k in spec]
        left, right = points[:2]
        midx = (left["x"] + right["x"]) / 2
        midy = (left["y"] + right["y"]) / 2
        pitch = (right["x"] - left["x"]) / (2 if len(points) == 3 else 4)
        if pitch <= 0:
            raise ValueError(f"invalid projected pitch {kind}: {pitch}")
        scale = pitch / 2.54
        # Pinhole correction for height above the strip. Dimensions from
        # ManifestLoader::columnY and Main.qml's Protoboard orbit (millimetres).
        forward = -(12.5 if strip == 9 else -20.5) - 8 * math.sin(math.radians(6))
        up = 13.3 - 24
        depth = 1000 * side["distance"] - forward * math.cos(a) - up * math.sin(a)
        elevation = up * math.cos(a) - forward * math.sin(a)

        def raised(x, y, mm):
            ratio = depth / (depth - mm * math.sin(a))
            return (w/2 + (x-w/2) * ratio,
                    y - scale * mm * (math.cos(a) + elevation/depth * math.sin(a)) * ratio)

        valid = all(p["found"] and 0 < p["x"] < w and 0 < p["y"] < h
                    and abs(p["y"] - midy) < 1 for p in points)
        if len(points) == 3:
            valid &= abs(points[2]["x"] - midx) < 1
        # Sample a narrow corridor from each bore up its exposed pin, well
        # below the first bend. Shadows on the board alone aren't a body.
        traces = []
        for point in points:
            y0 = round(raised(point["x"], point["y"], 3.2)[1])
            y1 = round(raised(point["x"], point["y"], .35)[1])
            line = []
            for y in range(y0, y1):
                x = round(raised(point["x"], point["y"], 3.2 - 2.85*(y-y0)/(y1-y0))[0])
                radius = max(1, round(.28*scale))
                line.append(diff.crop((x-radius, y, x+radius+1, y+1)).getextrema()[1] >= 30)
            traces.append(round(sum(line)/max(1,len(line)), 3))
        check("extended-sockets-" + kind, valid and min(traces) >= .45, endpoints=points,
              pin_trace_fractions=traces, pitch_pixels=round(pitch, 3), minimum=.45)
        # A central patch above all leads (or inside the axial diode,
        # excluding the two lead ends). Require changed body area on both
        # sides, not just a centre line or the projection of the terminals.
        x, y = raised(midx, midy, height)
        width = max(2, round(rx * scale))
        half = max(2, round(ry * scale))
        x, y = round(x), round(y)
        box = (x-width, y-half, x+width, y+half)
        valid = 0 <= box[0] < box[2] <= w and 0 <= box[1] < box[3] <= h
        crop = diff.crop(box)
        quadrants = [round(sum(crop.crop((i, j, i+width, j+half)).histogram()[30:])/(width*half), 3)
                     for i in (0, width) for j in (0, half)]
        check("extended-body-" + kind, valid and min(quadrants) >= .5,
              box=box, changed_fraction_by_quadrant=quadrants, minimum=.5)


# Kind, anchor spacing in hole pitches / 2, outline x/z and height of the
# reference deck above the hole (mm). No extra electrical pins implied.
# Place one set at a time: a foreground row must never conceal a back-row pin.
CARRIERS = (
    ("MCU_BOARD",  4, 26.,  16., 8.60),
    ("RISCV",      4, 26.,  16., 8.60),
    ("FPGA",       4, 26.,  16., 8.60),
    ("HEATSINK",   3, 22.,  16., 9.50),
    ("MEM_IC",     3, 19.5,  7.6, 8.50),
    ("ECG_MOD",    3, 19.5,  7.6, 8.50),
    ("PLC_MOD",    3, 19.5,  7.6, 8.50),
    ("VLSI_DIE",   3, 19.5,  7.6, 8.50),
    ("INAMP_IC",   3, 19.5,  7.6, 8.50),
    ("RF_IC",      3, 19.5,  7.6, 8.50),
    ("MSI_IC",     3, 19.5,  7.6, 8.50),
    ("VINST_POD",  4, 26.,  16., 8.60),
    ("RF_MOD",     4, 26.,  16., 8.60),
    ("PCB_COUPON", 4, 26.,  16., 8.60),
    ("PHYS_RIG",   4, 26.,  16., 8.60),
)


def carrier_fixture(bank):
    for row, (kind, steps, *_) in zip((11, 23, 35, 47), CARRIERS[bank * 4:bank * 4 + 4]):
        yield dict(id=kind + "1", kind=kind, nominal=1.,
                   a=f"H:9:{row-steps}", b=f"H:9:{row+steps}")


def carrier_projection(image, points, steps, orbit):
    """Perspective projection oriented along the real row, not screen fractions."""
    w, h = image.size
    (x1, y1), (x2, y2) = [(p["x"] * w / p["window_width"], p["y"] * h / p["window_height"])
                           for p in points]
    if not all(p["found"] and p["inside_window"] for p in points) or x2 <= x1 or abs(y2 - y1) > 1.5:
        raise ValueError("projected carrier anchors invalid or not aligned with camera")
    scale = (x2 - x1) / (2 * steps * 2.54)
    x0, y0 = (x1 + x2) / 2, (y1 + y2) / 2
    # Nominal arm: -178,24,240 mm. The manifest centre is -170,0,240;
    # row 9 at +12.5 along -Z, top at 13.3, board yaw -6 degrees.
    pitch = math.radians(-orbit["pitch"])
    s, c = math.sin(pitch), math.cos(pitch)
    forward = -12.5 - 8 * math.sin(math.radians(6))
    depth = orbit["distance"] * 1000 - forward * c - (13.3 - 24) * s

    def at(x, z, up):
        ratio = depth / (depth - up * s - z * c)
        return (round(w/2 + (x0 - w/2 + scale*x) * ratio),
                round(h/2 + (y0 - h/2 + scale*(z*s - up*c)) * ratio))

    return at, scale


def carrier_outline(filled, blank, points, spec, orbit):
    """Measure footprint against a second frame at the same pose with no parts."""
    from PIL import ImageChops, ImageStat
    kind, steps, width, depth, deck = spec
    at, scale = carrier_projection(filled, points, steps, orbit)
    delta = ImageChops.difference(filled, blank).convert("L")
    x0, y0 = at(-width/2, -depth/2, deck)
    x1, y1 = at(width/2, depth/2, deck)
    if not (0 < x0 < x1 < filled.width and 0 < y0 < y1 < filled.height):
        raise ValueError(f"clipped {kind} body")
    # Four quadrants, four strips inside the perimeter and four strips
    # immediately outside. A dot, wire, shadow or a wrongly scaled solid
    # should not meet this combination. Do not include the next carrier.
    sx, sy = (x1-x0)/2, (y1-y0)/2
    cx, cy = x0+sx, y0+sy
    edge = max(2, round(scale*.60))
    gap = round(scale*(2.7 if kind == "PLC_MOD" else 1.55))
    def fraction(x, y, dx, dy):
        box = (round(x-dx), round(y-dy), round(x+dx), round(y+dy))
        if not (0 <= box[0] < box[2] <= filled.width and 0 <= box[1] < box[3] <= filled.height):
            raise ValueError(f"clipped {kind} sample {box}")
        area = delta.crop(box)
        return round(sum(area.histogram()[48:])/(area.width*area.height), 3)
    quadrants = [fraction(cx+i*sx*.45, cy+j*sy*.45, sx*.43, sy*.43)
                 for i in (-1, 1) for j in (-1, 1)]
    inside, outside, fins = [], [], []
    # Off-axis parts retain perspective even at pitch=-90. The sink is an
    # extrusion, not a 22 x 16 mm flat sheet. Its base bottom, shoulders
    # and upper edges displace differently in *both* screen directions.
    # Reference = seated lead 5.50 + standoff 1 + base 3 = 9.50 mm.
    # Crest centre +/-9, outer radius .38, height 12.25 above bottom.
    silhouette = [x0, y0, x1, y1]
    if kind == "HEATSINK":
        outline = [at(i*span, j*8, deck+lift)
                   for i in (-1, 1) for j in (-1, 1)
                   for span, lift in ((11.,-3.),(11.,0.),(9.38,9.25))]
        a, b = zip(*outline)
        silhouette = [min(a), min(b), max(a), max(b)]
        for n in range(6):
            x, y = at(-9+3.6*n, 0, deck+9.25)
            fins.append(fraction(x, y, max(1, scale*.24), sy*.55))
    for i in (-1, 1):
        inside += [fraction(cx+i*(sx-edge*1.45), cy, edge, sy*.73),
                   fraction(cx, cy+i*(sy-edge*1.45), sx*.73, edge)]
        end = 0 if i < 0 else 2
        outside += [fraction(silhouette[end]+i*gap, cy, edge*.60, sy*.67),
                    fraction(cx, silhouette[end+1]+i*gap, sx*.67, edge*.60)]
    body = filled.crop((x0, y0, x1, y1)).convert("L")
    miniature = body.resize((20, 12))
    signature = list(miniature.get_flattened_data() if hasattr(miniature,"get_flattened_data") else miniature.getdata())
    # Remove the DC level: hue or a uniformly recoloured box is not relief.
    avg = sum(signature) / len(signature)
    signature = [x-avg for x in signature]
    return dict(box=[x0,y0,x1,y1], px_per_mm=round(scale,3), quadrants=quadrants,
                projected_outline=silhouette, fin_samples=fins, endpoints=points,
                edge_inside=inside, edge_outside=outside, width_mm=width, depth_mm=depth,
                luminance_sigma=round(ImageStat.Stat(body).stddev[0],3)), signature


def inspect_carriers(call, check, shot, out, prefix):
    """Native project loader -> scene -> projected dimensions, texture and supports."""
    from PIL import ImageChops
    call("set_preset", preset_id=12)
    call("clear_breadboard")
    call("set_ui_config", drawer_open=False, labs_panel_open=False, arduino_panel_open=False,
         analysis_panel_open=False, ai_panel_open=False, schematic_panel_open=False, selected_comp_id="")
    top = dict(view="Protoboard", pitch=-90, yaw=-6, distance=.150)
    side = dict(view="Protoboard", pitch=-16, yaw=-6, distance=.168)
    signatures = {}
    def frame(orbit, label):
        call("set_camera_view", **orbit)
        image = shot(label)
        ui = call("lab_state")["ui"]
        observed = [float(v) for v in ui["camera_summary"].split(",")]
        check(label + "-camera", ui["active_view"] == "Protoboard" and not ui["drawer_open"]
              and observed == [orbit[k] for k in ("pitch", "yaw", "distance")], camera=observed)
        return image
    blank = frame(top, "carriers-blank-top")
    blank_side = frame(side, "carriers-blank-side")
    for bank in range((len(CARRIERS) + 3) // 4):
        rows = list(carrier_fixture(bank))
        group = "carriers-" + str(bank)
        project = out / f"{prefix}-{group}-project.json"
        with project.open("x", encoding="utf-8") as f:
            json.dump(dict(preset_id=12, comps=rows, wires=[]), f, indent=2)
        call("load_project", path=str(project))
        state = call("lab_state")["state"]
        actual = {s["id"]: s for s in state["comps"]}
        sockets = [row[k] for row in rows for k in "ab"]
        check(group + "-state", len(actual) == len(state["comps"]) == len(rows)
              and not state["wires"] and len(set(sockets)) == len(sockets) == 2 * len(rows)
              and all(actual.get(row["id"], {}).items() >= row.items() for row in rows)
              and all(not (s["pin_a_disc"] or s["pin_b_disc"] or s["lifted"])
                      for s in actual.values()), fixture=rows, observed=state["comps"])

        def anchors(row):
            return [call("get_control_viewport_pos", endpoint=row[k]) for k in "ab"]

        image = frame(top, group + "-top")
        for row, spec in zip(rows, CARRIERS[bank*4:bank*4+4]):
            kind = row["kind"]
            values, signatures[kind] = carrier_outline(image, blank, anchors(row), spec, top)
            check("carrier-outline-" + kind, min(values["quadrants"]) >= .52
                  and min(values["edge_inside"]) >= .42 and max(values["edge_outside"]) < .42
                  and (kind != "HEATSINK" or (len(values["fin_samples"]) == 6 and min(values["fin_samples"]) >= .52))
                  and values["luminance_sigma"] >= 5.0, **values)
        image = frame(side, group + "-side")
        delta = ImageChops.difference(image, blank_side).convert("L")
        for row, (kind, steps, *_) in zip(rows, CARRIERS[bank*4:bank*4+4]):
            pins = anchors(row)
            at, scale = carrier_projection(image, pins, steps, side)
            traces = []
            for sign in (-1, 1):
                trace = []
                for i in range(30):
                    x, y = at(sign*2.54*steps, 0, .55+i*.1)
                    margin = max(1, round(.30*scale))
                    trace.append(delta.crop((x-margin, y, x+margin+1, y+1)).getextrema()[1] >= 30)
                traces.append(round(sum(trace)/len(trace), 3))
            check("carrier-pins-" + kind, min(traces) >= .50,
                  pin_trace_fractions=traces, endpoints=pins, px_per_mm=round(scale, 3))
        frame(dict(view="Protoboard",pitch=-42,yaw=-28,distance=.16), group+"-oblique")
    # Compare centred luminance patterns pairwise (not colours or SHA alone).
    # This check is separate from the exact per-footprint C++ geometry tests.
    for i, (kind, sig) in enumerate(signatures.items()):
        for other, ref in list(signatures.items())[:i]:
            distance = math.sqrt(sum((a-b)**2 for a,b in zip(sig, ref))/len(sig))
            check("carrier-relief-" + other + "-" + kind, distance > 5,
                  luminance_pattern_rms=round(distance,3))


def uno_surface(image, anchors):
    """Projected pin coordinates survive a hidden board. Check the PCB pixels too."""
    corners = [anchors["ARD:" + pin] for pin in ("D13", "D0", "5V", "A5")]
    pixel = image.load()

    def sample(offset):
        # Follow the skewed header quadrilateral. Stay inside the two headers
        # and above the processor; allow partial occlusion by the 5 V jumper.
        cyan = neutral = valid = 0
        for j in range(32):
            v = .14 + (j+.5)/32*.40 + offset
            for i in range(48):
                u = .12 + (i+.5)/48*.76
                weights = ((1-u)*(1-v), u*(1-v), (1-u)*v, u*v)
                x, y = (round(sum(w*p[k] for w, p in zip(weights, corners))) for k in ("x", "y"))
                if 0 <= x < image.width and 0 <= y < image.height:
                    r, g, b = pixel[x, y]
                    valid += 1
                    cyan += g-r >= 30 and b-r >= 30 and abs(g-b) < 65
                    neutral += min(r,g,b) > 155 and max(r,g,b)-min(r,g,b) < 60
        return dict(samples=valid, mask=cyan/max(1, valid), light=neutral/max(1, valid))

    board, desk = sample(0), sample(-.85)
    ok = (board["samples"] == 48*32 and board["mask"] >= .25 and board["light"] >= .005
          and (desk["samples"] < 384 or board["mask"] >= desk["mask"] + .10))
    return ok, board, desk


def inspect_uno_assembly(call, check, shot, baseline):
    """One live series circuit. Only a historical run may lack the shared camera."""
    from PIL import ImageChops
    call("clear_breadboard")
    call("set_ui_config", drawer_open=False, labs_panel_open=False, arduino_panel_open=False,
         analysis_panel_open=False, ai_panel_open=False, schematic_panel_open=False, selected_comp_id="")
    # SW1 uses two independent clips, 7.62 mm apart, on the lower board.
    # Leave the second physical tab on each clip free (5.08 mm across).
    switch = dict(id="SW1", kind="SW", nominal=.05, subtype="SPST", a="H:14:21", b="H:14:24")
    tabs = ("H:12:21", "H:12:24")
    parts = [switch, dict(id="R1", kind="R", nominal=330, a="H:16:28", b="H:16:34"),
             dict(id="LED1", kind="LED", nominal=2, a="H:15:43", b="H:15:44")]
    wires = [dict(id="W1", a="ARD:5V", b="H:10:21", color=0),
             dict(id="W2", a="ARD:GND", b="H:18:44", color=1),
             dict(id="W3", a="H:10:24", b="H:18:28", color=4),
             dict(id="W4", a="H:19:34", b="H:19:43", color=3)]
    for spec in parts:
        call("place_component", **spec)
    for spec in wires:
        call("connect_wire", **spec)
    call("arduino_set_coupled", coupled=True)
    call("set_camera_view", view="Protoboard")
    # Older binaries echo even unknown view names while leaving the old angle.
    ui = call("set_camera_view", view="Montaje UNO")["ui"]
    native = [float(v) for v in ui["camera_summary"].split(",")[:2]] == [-53, -26]
    check("uno-camera", native or baseline, native=native, camera=ui["camera_summary"])
    hero = dict(view="Montaje UNO") if native else dict(view="Protoboard", pitch=-53, yaw=-26, distance=.44)
    overhead = dict(view="Montaje UNO:superior") if native else dict(view="Protoboard", pitch=-90, yaw=0, distance=.45)

    def project(ep):
        return call("get_control_viewport_pos", endpoint=ep)

    def overview(label, camera):
        ui = call("set_camera_view", **camera)["ui"]
        im = shot("diode-" + label)
        anchors = {ep: project(ep) for ep in ("H:0:0", "H:19:62", "ARD:D0", "ARD:D13", "ARD:A5",
                                               "ARD:5V", "ARD:GND")}
        check("uno-frame-" + label, not ui["arduino_panel_open"] and not ui["drawer_open"]
              and ui["active_view"] == camera["view"].split(":")[0]
              and all(p["found"] and 0 < p["x"] < im.width and .07*im.height < p["y"] < .95*im.height
                      for p in anchors.values()), camera=ui["camera_summary"], anchors=anchors)
        ok, board, desk = uno_surface(im, anchors)
        check("uno-pcb-" + label, ok, board=board, desk=desk)

    for closed, label in enumerate(("open", "closed")):
        if closed:
            call("place_component", **switch, param2=1)
        snap = call("lab_state")
        state = snap["state"]
        actual = {s["id"]: s for s in state["comps"] + state["wires"]}
        sockets = [s[k] for s in actual.values() for k in ("a", "b")]
        check("uno-wiring-" + label, len(set(sockets)) == len(sockets) == 14
              and set(tabs).isdisjoint(sockets)
              and all(actual.get(s["id"], {}).items() >= s.items() for s in parts+wires)
              and actual["SW1"]["param2"] == closed, reserved_tabs=tabs, parts=state["comps"], wires=state["wires"])
        arduino = call("arduino_get_state")
        d = {s["id"]: s for s in snap["output"]["diagnostics"]}
        led = d["LED1"]
        currents = [d[p["id"]]["i"] for p in parts]
        check("uno-current-" + label, arduino["couplingSolved"] and not any(s["damaged"] for s in d.values())
              and max(currents)-min(currents) < 2e-5
              and (.008 < led["i"] < .010 and led["led_light"] > .8 if closed
                   else abs(led["i"]) < 1e-6 and led["led_light"] < .001),
              currents=currents, led=led, solved=arduino["couplingSolved"])
        overview(label, hero)
        call("set_camera_view", view="Protoboard", pitch=-90, yaw=-6, distance=.16)
        image = shot("diode-board-" + label)
        if not closed:
            off = image
            continue
        # Compare only the emitting body and the plunger, not the UI or wires.
        diff = ImageChops.difference(image, off).convert("L")
        for spec in (switch, parts[2]):
            holes = [spec["a"], spec["b"]]
            if spec is switch:
                holes.extend(tabs)
            ends = [project(ep) for ep in holes]
            x, y = (round(sum(p[k] for p in ends)/len(ends)) for k in ("x", "y"))
            r = round(.032 * image.height)
            box = (x-r, y-r, x+r, y+r)
            changed = sum(diff.crop(box).histogram()[12:])
            check("uno-response-" + spec["id"], all(p["found"] for p in ends) and changed >= r,
                  box=box, changed_pixels=changed)
    overview("top", overhead)
    call("set_camera_view", view="Protoboard", pitch=-37, yaw=-12, distance=.15)
    shot("diode-detail")


def run(out, index, checks, size, tour, oblique, components=False, project_components=False, diode=False,
        extended_components=False, carrier_components=False):
    from capture_final_audit import free_port, rpc_tool
    from PIL import Image, ImageStat
    port = free_port()
    url = f"http://127.0.0.1:{port}"
    width, height = map(int, size.split("x"))
    prefix = f"trial-{index:02}"
    cmd = [str(LAB_3D), "--control-port", str(port), "--ai-memory-vault",
           "--ai-config", str(out / "local.json"), "--clean", "--size", size,
           "--capture-session", "--quality", "high"]
    def call(name, **values):
        result = rpc_tool(url + "/mcp", name, values)
        if "error" in result:
            raise RuntimeError(f"{name}: {result['error']}")
        return result

    def check(test, ok, **details):
        checks.append({"test": test, "trial": index, "ok": bool(ok), **details})
        print("PASS" if ok else "FAIL", test, details, flush=True)

    def shot(label):
        p = out / f"{prefix}-{label}.png"
        time.sleep(0.5)
        cap = call("capture_3d_viewport", path=str(p))
        if not cap.get("saved"):
            raise RuntimeError(f"could not save {p}")
        with Image.open(p) as im:
            if im.size != (cap["width"], cap["height"]):
                raise RuntimeError("returned image dimensions do not match saved file")
            if abs((im.width / width) / (im.height / height) - 1) > 0.025:
                raise RuntimeError(f"unexpected viewport: {im.size}, requested {size}")
            if label == "lm3914":
                checks.append({"test":"window-dimensions", "ok":True, "trial":index,
                               "requested":size, "raster":list(im.size), "scale":im.width/width})
            return im.convert("RGB").resize((width, height))

    with (out / f"{prefix}.log").open("wb") as log:
        proc = subprocess.Popen(cmd, cwd=ROOT, stdout=log, stderr=subprocess.STDOUT)
        try:
            local = urllib.request.build_opener(urllib.request.ProxyHandler({}))
            until = time.monotonic() + 40
            while time.monotonic() < until:
                if proc.poll() is not None:
                    raise RuntimeError(f"lab_3d terminated, code={proc.returncode}")
                try:
                    with local.open(url + "/health", timeout=1.5) as reply:
                        if json.load(reply).get("status") == "ok":
                            break
                except OSError:
                    pass
                time.sleep(0.2)
            else:
                raise RuntimeError("local control server not ready")
            time.sleep(0.8)
            if diode:
                inspect_uno_assembly(call, check, shot, out.parent.name == "antes")
                return
            if components:
                variants = check_placement_schema(local, url, check)
                check("variant-api", variants or out.parent.name == "antes", exposed=variants)
                inspect_parts(call, check, shot, variants=variants)
                return
            if extended_components:
                inspect_extended(call, check, shot, out / f"{prefix}-extended-project.json")
                return
            if carrier_components:
                inspect_carriers(call, check, shot, out, prefix)
                return
            if project_components:
                inspect_parts(call, check, shot, out / f"{prefix}-components-project.json")
                return
            if oblique:
                # From 90° / 270° the neighbouring chassis can hide the target
                # even when the viewport is not blank. Keep both types of shot.
                call("set_preset", preset_id=0)
                call("set_ui_config", labs_panel_open=False, drawer_open=False)
                for view, side, yaw, pitch, distance in [
                    ("GDM-8341", "rear-wide", 171, -7, .71),
                    ("GDM-8341", "quarter-pos", 53, -31, .68),
                    ("GPE-2323", "quarter-neg", -52, -34, .64),
                    ("Hantek", "quarter-pos", 58, -29, .62),
                    ("GDS-1202B", "quarter-pos", 54, -26, .73),
                    ("GDS-1202B", "quarter-neg", -54, -26, .73),
                    ("GDM-8341", "quarter-neg", -57, -23, .68),
                    ("GPE-2323", "top-wide", 0, -89, .72),
                    ("Hantek", "top-wide", 0, -89, .72),
                ]:
                    state = call("set_camera_view", view=view, yaw=yaw, pitch=pitch, distance=distance)["ui"]
                    label = f"{view}-{side}"
                    im = shot(label)
                    area = stats(im, (width//10, height//6, 9*width//10, 5*height//6))
                    check("nonblank-" + label, state["active_view"] == view and area["sigma"] > 4,
                          camera=state["camera_summary"], **area)
                return
            if index == 1:
                call("load_tec_lab", lab_id="proyecto1_lm3914")
                call("set_ui_config", labs_panel_open=True)
                lm = call("set_camera_view", view="Protoboard")["ui"]
                shot("lm3914")
                check("lm3914-board", lm["active_view"] == "Protoboard" and lm["labs_panel_open"]
                      and lm["tec_lab_id"] == "proyecto1_lm3914", lab=lm["tec_lab_id"])
            call("load_tec_lab", lab_id=TARGET)
            call("set_camera_view", view="Protoboard")
            for order, selection in enumerate((["D1", ""] if index % 2 else ["", "D1"])):
                if order:
                    call("set_ui_config", schematic_panel_open=False)
                state = call("set_ui_config", schematic_panel_open=True, labs_panel_open=False,
                             selected_comp_id=selection, drawer_open=False)["ui"]
                summary = call("get_schematic_summary")
                img = shot("schematic-" + (selection or "empty"))
                # Sample the interior of the canvas, excluding labels and borders.
                area = stats(img, (55, 176, 410, 329))
                # A single "drawing / failed" label is not a schematic. Require
                # coloured strokes spread across multiple horizontal bands.
                strips = [img.crop((55, y, 410, y+17)) for y in range(176, 329, 17)]
                bright_bands = sum(sum(strip.convert("L").histogram()[80:]) >= 10 for strip in strips)
                colored_bands = sum(sum(count for count, rgb in strip.getcolors(17*355)
                                        if max(rgb) > 100 and max(rgb)-min(rgb) > 40) >= 25
                                    for strip in strips)
                check("schematic-first" if not order else "schematic-reopen",
                      state["schematic_panel_open"] and state["tec_lab_id"] == TARGET
                      and state["selected_comp_id"] == selection
                      and summary.get("componentCount") == 6 and area["sigma"] > 2
                      and area["bright_pixels"] >= 150 and bright_bands >= 4 and colored_bands >= 2,
                      selection=selection, components=summary.get("componentCount"),
                      bright_bands=bright_bands, colored_bands=colored_bands, **area)
            if index != 1:
                return
            call("set_ui_config", schematic_panel_open=False, selected_comp_id="", labs_panel_open=True)
            call("set_camera_view", view="GDS-1202B")
            shot("lab10-scope")
            for cid in ["GDS_BTN_POWER", "GDS_JACK_CH1", "GDS_BTN_RUNSTOP"]:
                point = call("get_control_viewport_pos", control_id=cid)
                check("panel-clear-" + cid, point.get("found") and 412 < point["x"] < width
                      and 50 < point["y"] < height, point=point)
            def dial():
                controls = call("list_3d_controls")["controls"]
                return next(c["angle_deg"] for c in controls if c["id"] == "GDS_KNOB_CH1_VDIV")
            angle = dial()
            call("activate_3d_control", control_id="GDS_KNOB_CH1_VDIV", delta_steps=1)
            turn = dial()
            call("activate_3d_control", control_id="GDS_KNOB_CH1_VDIV", delta_steps=-1)
            restored = dial()
            check("dial-round-trip", abs(angle - turn) > 0.001 and abs(restored - angle) < 0.001,
                  start=angle, turned=turn, final=restored)
            call("set_ui_config", labs_panel_open=False)
            call("set_preset", preset_id=0)
            call("set_camera_view", view="Mesa")
            for yaw in range(0, 360, 45 if tour else 90):
                camera = call("set_camera_view", yaw=yaw, pitch=-26, distance=1.88)["ui"]["camera_summary"]
                im = shot(f"orbit-{yaw:03}")
                area = stats(im, (width//10, height//6, 9*width//10, 5*height//6))
                delta = (float(camera.split(",")[1])-yaw+180) % 360 - 180
                check(f"nonblank-orbit-{yaw}", abs(delta) < 0.5 and area["sigma"] > 8,
                      camera=camera, **area)
            if tour:
                # A wide orbit with two sidebars may place the camera behind
                # the room walls unless constraints include both X and Z.
                panels = call("set_ui_config", labs_panel_open=True, drawer_open=True)["ui"]
                for yaw in (0, 90, 180, 270):
                    camera = call("set_camera_view", yaw=yaw, pitch=-10, distance=4.5)["ui"]["camera_summary"]
                    im = shot(f"panels-{yaw:03}")
                    area = stats(im, (430, height//6, width-400, 5*height//6))
                    check(f"panels-orbit-{yaw}", panels["labs_panel_open"] and panels["drawer_open"]
                          and float(camera.split(",")[2]) < 4.4 and area["sigma"] > 8,
                          camera=camera, **area)
                call("set_ui_config", labs_panel_open=False, drawer_open=False)
            call("set_camera_view", view="Mesa")
            theme = call("set_ui_config", drawer_open=True, dark_theme=True)["ui"]
            dark = shot("dark")
            pane = dark.crop((width - 330, height//5, width - 40, 4*height//5)).convert("L")
            mean = ImageStat.Stat(pane).mean[0]
            check("dark-inspector", theme["dark_theme"] and theme["drawer_open"] and mean < 80,
                  mean_luma=round(mean, 2))
            arduino = call("set_ui_config", drawer_open=False, dark_theme=False, arduino_panel_open=True)["ui"]
            call("arduino_select_sketch", sketch_id="hcsr04_servo_radar")
            call("arduino_set_sensors", distance_cm=18.0, ambient_temp_c=32.0, light_lux=640.0)
            radar = call("arduino_step", dt_sec=0.25)
            shot("arduino")
            check("arduino-radar", arduino["arduino_panel_open"] and arduino["active_view"] == "Arduino"
                  and radar["sketchId"] == "hcsr04_servo_radar" and radar["sensors"]["distanceCm"] == 18
                  and 0 <= radar["actuators"]["servoAngleDeg"] <= 180,
                  view=arduino["active_view"], sketch=radar["sketchId"],
                  distance=radar["sensors"]["distanceCm"], angle=radar["actuators"]["servoAngleDeg"])
            call("set_ui_config", arduino_panel_open=False)
            call("set_ui_config", drawer_open=False, dark_theme=False)
            call("set_camera_view", view="GDS-1202B")
            call("set_camera_view", yaw=180, pitch=-12, distance=0.55)
            shot("gds-back")
            if tour:
                for view in ("GDS-1202B","GDM-8341","GPE-2323","Hantek"):
                    call("set_camera_view", view=view)
                    for side, yaw, pitch in [("front",0,-10), ("left",90,-14),
                                             ("back",180,-12), ("right",270,-14),
                                             ("top",0,-85)]:
                        distance = 0.56
                        if side == "back":
                            yaw, pitch, distance = {
                                "Hantek": (197, -8, 0.65),
                                "GDM-8341": (171, -7, 0.52),
                                "GPE-2323": (160, -5, 0.51)
                            }.get(view, (yaw, pitch, distance))
                        state = call("set_camera_view", yaw=yaw, pitch=pitch, distance=distance)["ui"]
                        label = f"{view}-{side}"
                        im = shot(label)
                        area = stats(im, (width//10, height//6, 9*width//10, 5*height//6))
                        check("nonblank-" + label, state["active_view"] == view and area["sigma"] > 4,
                              camera=state["camera_summary"], **area)
        finally:
            if proc.poll() is not None:
                check("unexpected-termination", False, exit_code=proc.returncode,
                      status_hex=hex(proc.returncode & 0xffffffff))
            else:
                proc.terminate()
                try:
                    proc.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    proc.kill()
                    proc.wait()


# Physical targets, not Qt's logical window size. The two larger targets keep
# exactly the same logical UI but double the raster density, as in the first audit.
TARGETS = {
    "1920x1080": ("1920x1080", 1, 25),
    "2560x1440": ("2560x1440", 1, 20),
    "3840x2160": ("1920x1080", 2, 25),
    "5120x2880": ("2560x1440", 2, 20),
}
FRAMES = 90


def validate_trace(data, pixels):
    """Check the producer contract independently. Never infer order from old logs."""
    logical, dpr, floor = TARGETS[pixels]
    # This harness always requests Mesa/preset 0. Older controlled runs lack
    # both labels, but a labelled detail orbit must never be paired with Mesa.
    if ("camera" in data or "benchmark_workload" in data) and (
            data.get("camera"), data.get("benchmark_workload")) != ("Mesa", "Mesa/preset0/orbit+GPE/v1"):
        raise ValueError("Incompatible benchmark camera or workload for the Mesa comparison")
    if data.get("frame_times_order") != "chronological":
        raise ValueError("Missing chronological trace: sorted/legacy data cannot establish stutter order")
    if (data.get("resolution"), data.get("device_pixel_ratio"), data.get("window_pixels")) != (
            logical, dpr, pixels):
        raise ValueError(f"Expected {logical} at DPR {dpr} -> {pixels}, got "
                         f"{data.get('resolution')} at {data.get('device_pixel_ratio')} -> {data.get('window_pixels')}")
    times = data.get("frame_times_ms")
    if (not isinstance(times, list) or len(times) != FRAMES or data.get("frames_measured") != FRAMES
            or any(type(t) not in (int, float) or not math.isfinite(t) or t <= 0 for t in times)):
        raise ValueError("Invalid frame count or interval")
    ordered = sorted(times)
    if ordered == times and len(set(times)) > 1:
        raise ValueError("Intervals are already sorted: inspect the producer before interpreting spikes")
    # Match C++ order statistics (zero-based floor(n*q)), not interpolated quantiles.
    mean = math.fsum(times) / len(times)
    expected = {"avg_ms": mean, "avg_fps": 1000 / mean, "max_ms": ordered[-1],
                "p95_ms": ordered[int(FRAMES * .95)], "p99_ms": ordered[int(FRAMES * .99)]}
    for key, value in expected.items():
        if not math.isclose(data.get(key, math.nan), value, rel_tol=1e-7):
            raise ValueError(f"{key} does not match raw trace")
    # CPU is process time / elapsed time, so can exceed 100% on several cores.
    # DXGI memory usage is not a GPU busy percentage. Don't substitute zero.
    # An index from the environment alone is never proof of the GPU used.
    idx, name, luid = (data.get(k) for k in ("active_dxgi_adapter_index", "gpu_name", "gpu_luid"))
    if (data.get("gpu_verified") is not True or data.get("gpu_verification") != "qt-device-dxgi-luid"
            or data.get("gpu_backend") not in ("d3d11", "d3d12") or data.get("gpu_software") is not False
            or type(idx) is not int or idx < 0 or not isinstance(name, str) or not name.strip()
            or not isinstance(luid, str) or not re.fullmatch("[0-9a-f]{16}", luid) or not int(luid, 16)):
        raise ValueError("Unverified Qt hardware adapter: no usable device LUID")
    quality, scene = data.get("graphics_quality"), data.get("scene_pixels")
    if (quality not in ("high", "light") or not isinstance(scene, str)
            or not re.fullmatch(r"[1-9][0-9]{0,4}x[1-9][0-9]{0,4}", scene)
            or any(int(n) > int(cap) for n, cap in zip(scene.split("x"), pixels.split("x")))):
        raise ValueError("Missing or invalid actual scene raster or graphics grade")
    adapters = data.get("dxgi_adapters")
    if not isinstance(adapters, list) or any(not isinstance(ad, dict) for ad in adapters):
        raise ValueError("Missing DXGI inventory for Qt hardware adapter")
    matches = [ad for ad in adapters if ad.get("index") == idx or ad.get("luid") == luid]
    if (len(matches) != 1 or type(matches[0].get("index")) is not int or matches[0]["index"] != idx
            or matches[0].get("software") is not False or matches[0].get("name") != name
            or matches[0].get("luid") != luid or matches[0].get("used_vram_mb") != data.get("gpu_used_vram_mb")
            or matches[0].get("used_nonlocal_mb") != data.get("gpu_used_nonlocal_mb")):
        raise ValueError("Qt device LUID does not uniquely match the DXGI inventory")
    selected = data.get("requested_dxgi_adapter_index")
    if selected is None and "gpu_request_honored" in data:
        raise ValueError("Requested adapter not recorded")
    if selected is not None and (type(selected) is not int or selected < 0 or
                                 data.get("gpu_request_honored") is not (selected == idx)):
        raise ValueError("Requested and observed adapter comparison is inconsistent")
    load_keys = ("load_ms", "wall_time_s", "cpu_time_s", "cpu_util_approx_pct",
                 "working_set_mb", "private_mb", "gpu_used_vram_mb", "gpu_used_nonlocal_mb")
    for key in load_keys:
        value = data.get(key)
        if key in ("gpu_used_vram_mb", "gpu_used_nonlocal_mb") and value is None:
            continue
        if type(value) not in (int, float) or not math.isfinite(value) or value < 0:
            raise ValueError(f"Missing or invalid {key}")
    if data["wall_time_s"] <= 0 or not math.isclose(data["cpu_util_approx_pct"],
            100 * data["cpu_time_s"] / data["wall_time_s"], rel_tol=1e-6):
        raise ValueError("Invalid process CPU timing")
    return {"window_pixels": pixels, "resolution": logical, "device_pixel_ratio": dpr,
            "floor_fps": floor, "ok": expected["avg_fps"] >= floor and expected["p99_ms"] < 150,
            "fps": expected["avg_fps"], "p95_ms": expected["p95_ms"], "p99_ms": expected["p99_ms"],
            "max_frame_index_0based": times.index(ordered[-1]), "frames_over_50ms": sum(t > 50 for t in times),
            "gpu_name": data["gpu_name"], "active_dxgi_adapter_index": data["active_dxgi_adapter_index"],
            "gpu_backend": data["gpu_backend"], "gpu_luid": luid, "gpu_verified": True,
            "graphics_quality": quality, "scene_pixels": scene, "gpu_selection": data.get("gpu_selection"),
            "requested_dxgi_adapter_index": selected, "gpu_request_honored": data.get("gpu_request_honored"),
            **{key: data.get(key) for key in load_keys}}


def compare_benchmarks(baseline, current, results_dir):
    """Compare matching A/B workloads only; recheck source files, not summary values."""
    a = json.loads(baseline.read_text(encoding="utf-8"))
    if not a.get("completed") or "benchmark_conditions" not in a:
        raise ValueError("Incomplete/legacy baseline lacks controlled workload and chronological trace")
    if a["benchmark_conditions"] != current["benchmark_conditions"] or a["scene_sha256"] != current["scene_sha256"]:
        raise ValueError("Cannot compare runs with different benchmark conditions or scene")
    def read_traces(report, folder):
        traces = {}
        for check in report["checks"]:
            if "trace_sha256" not in check:
                continue
            pixels, trial = check["window_pixels"], check["trial"]
            if (pixels, trial) in traces or pixels not in TARGETS or type(trial) is not int:
                raise ValueError("Duplicate or invalid benchmark identity")
            raw = (folder / f"benchmark-{pixels}-{trial:02}.json").read_bytes()
            if hashlib.sha256(raw).hexdigest() != check["trace_sha256"]:
                raise ValueError("Benchmark trace changed after collection")
            traces[pixels, trial] = validate_trace(json.loads(raw), pixels)
        return traces
    before, after = read_traces(a, baseline.parent), read_traces(current, results_dir)
    pairs = []
    repeats = current["benchmark_conditions"]["repeats"]
    for trial in range(1, repeats + 1):
        for pixels in TARGETS:
            one, two = before.get((pixels, trial)), after.get((pixels, trial))
            if not one or not two or any(one[k] != two[k] for k in ("gpu_name", "active_dxgi_adapter_index", "gpu_backend", "gpu_luid", "graphics_quality", "scene_pixels")):
                raise ValueError(f"Missing pair or mismatched GPU for {pixels}, trial {trial}")
            keys = ("fps", "p95_ms", "p99_ms", "load_ms", "cpu_util_approx_pct", "working_set_mb", "gpu_used_vram_mb")
            pairs.append({"trial": trial, "window_pixels": pixels,
                          "delta_b_minus_a": {k: two[k] - one[k] if None not in (one[k], two[k]) else None
                                              for k in keys}})
    return {"baseline_binary_sha256": a["binary_sha256"], "pairs": pairs,
            "note": "Descriptive deltas only; system load and thermal state are not controlled."}


def benchmark(out, result, repeats, baseline):
    env = os.environ.copy()
    # Use a small window to measure native scale before requesting high DPI.
    # Otherwise 5K at a desktop scale of 2 could accidentally request 10K.
    def execute(path, logical, scale, frames):
        subprocess.run([str(LAB_3D), "--benchmark", logical, "--frames", str(frames), "--preset", "0",
                        "--camera", "Mesa", "--bench-out", str(path), "--no-control-server", "--capture-session",
                        "--ai-memory-vault", "--ai-config", str(out / "local.json")],
                       cwd=ROOT, capture_output=True, timeout=100, check=True,
                       env={**env, "QT_SCALE_FACTOR": str(scale)})
        return json.loads(path.read_bytes())
    native = execute(out / "dpi-probe.json", "800x600", 1, 30)["device_pixel_ratio"]
    if not math.isfinite(native) or native <= 0:
        raise ValueError("Invalid native device pixel ratio")
    conditions = {"workload": "Mesa/preset0/orbit+GPE/v1", "frames": FRAMES, "repeats": repeats,
                  "native_dpr": native, "platform": sys.platform, "cpu": env.get("PROCESSOR_IDENTIFIER"),
                  "runtime_sha256": {name: hashlib.sha256((LAB_3D.parent / name).read_bytes()).hexdigest()
                                     for name in ("Qt6Core.dll", "Qt6Quick.dll", "Qt6Quick3D.dll", "assets/lab_ibl.hdr")},
                  "renderer_env": {k: env.get(k) for k in ("QSG_RHI_BACKEND", "QSG_RENDER_LOOP",
                                   "QSG_NO_VSYNC", "QT_D3D_ADAPTER_INDEX", "QT_SCALE_FACTOR_ROUNDING_POLICY")}}
    result["benchmark_conditions"] = conditions
    adapter = None
    for trial in range(1, repeats + 1):
        for pixels, (logical, dpr, _) in TARGETS.items():
            path = out / f"benchmark-{pixels}-{trial:02}.json"
            trace = execute(path, logical, dpr / native, FRAMES)
            check = {"test": path.stem, "trial": trial, **validate_trace(trace, pixels),
                     "trace_sha256": hashlib.sha256(path.read_bytes()).hexdigest()}
            observed = (check["gpu_luid"], check["gpu_backend"], check["gpu_name"], check["graphics_quality"])
            if adapter is not None and adapter != observed:
                raise ValueError("GPU or graphics grade changed during benchmark series")
            adapter = observed
            result["checks"].append(check)
            print("BENCH", check, flush=True)
    if hashlib.sha256(LAB_3D.read_bytes()).hexdigest() != result["binary_sha256"]:
        raise ValueError("Binary changed during the run")
    if hashlib.sha256((LAB_3D.parent / "assets/lab_scene.glb").read_bytes()).hexdigest() != result["scene_sha256"]:
        raise ValueError("Scene changed during the run")
    if baseline:
        result["benchmark_comparison"] = compare_benchmarks(baseline, result, out)


def main():
    global LAB_3D
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--binary", type=Path, default=LAB_3D,
                        help="Exact lab_3d.exe to inspect (defaults to the canonical build)")
    parser.add_argument("--runs", type=int, default=3)
    parser.add_argument("--size", choices=["1500x920", "1920x1080", "2560x1440", "3840x2160"], default="1500x920")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--bench", action="store_true")
    mode.add_argument("--uno-servo-self-test", action="store_true", help="Only verify UNO source wiring and six negatives; no Qt")
    mode.add_argument("--bench-only", action="store_true", help="No screenshots or live control session")
    parser.add_argument("--bench-repeats", type=int, choices=range(1, 6), default=1)
    parser.add_argument("--baseline", type=Path, help="Prior controlled visual.json for paired deltas")
    parser.add_argument("--visual-evidence", type=Path, nargs="*", metavar="DIR",
                        help="With --inventory-only: validate original photos and zero or more native visual.json runs")
    parser.add_argument("--reference-archive", type=Path, help="Optional inventoried TEC photo archive. Never extracted.")
    parser.add_argument("--driver-photo", type=Path, help="Optional original iThor 2D A–E reference, never copied.")
    views = parser.add_mutually_exclusive_group()
    views.add_argument("--inventory-only", action="store_true", help="Audit shipped GLBs and catalog; no GUI")
    views.add_argument("--components", action="store_true", help="Capture all live place_component kinds")
    views.add_argument("--diode", action="store_true", help="Wired UNO, switch, resistor and LED, open and closed")
    views.add_argument("--project-components", action="store_true",
                       help="Capture eight additional native BenchComp kinds using load_project")
    views.add_argument("--extended-components", action="store_true",
                       help="Inspect eight extra project packages and their projected pin traces")
    views.add_argument("--carrier-components", action="store_true",
                       help="Load mechanical carriers; check silhouettes, support pins and distinct relief")
    parser.add_argument("--carrier-out", type=Path,
                        help="New evidence directory for --carrier-components; existing directories are never reused")
    views.add_argument("--oblique", action="store_true", help="Only complementary wide/oblique shots")
    views.add_argument("--tour", action="store_true",
                        help="Capture front, sides, rear and top of each device for manual inspection")
    parser.add_argument("--label", choices=["antes","despues","manual"], default="manual")
    args = parser.parse_args()
    if args.uno_servo_self_test:
        try:
            uno_servo_self_test()
        except ValueError as exc:
            parser.error(str(exc))
        return 0
    if args.carrier_out is not None and not args.carrier_components:
        parser.error("--carrier-out requires --carrier-components")
    LAB_3D = args.binary.resolve()
    if not LAB_3D.is_file() or LAB_3D.name.lower() != "lab_3d.exe":
        parser.error(f"missing or invalid lab_3d.exe: {LAB_3D}")
    if not (LAB_3D.parent / "assets/lab_scene.glb").is_file():
        parser.error(f"missing adjacent assets/lab_scene.glb: {LAB_3D.parent}")
    if (args.reference_archive or args.driver_photo) and args.visual_evidence is None:
        parser.error("Reference paths require --visual-evidence")
    if args.visual_evidence is not None and not args.inventory_only:
        parser.error("--visual-evidence requires --inventory-only")
    if args.inventory_only:
        if args.bench or args.bench_only or args.baseline or args.bench_repeats != 1:
            parser.error("--inventory-only cannot run benchmarks")
        try:
            inventory = asset_inventory(LAB_3D)
            if args.visual_evidence is not None:
                inventory["visual_review"] = visual_review(inventory, args.visual_evidence,
                                                         args.reference_archive, args.driver_photo)
        except (OSError, ValueError, TypeError, KeyError, IndexError, struct.error) as exc:
            print(f"FAIL: {exc}", file=sys.stderr)
            return 1
        OUT.mkdir(parents=True, exist_ok=True)
        report = OUT / ("review.json" if args.visual_evidence is not None else "inventory.json")
        report.write_text(json.dumps(inventory, indent=2, sort_keys=True) + "\n", encoding="utf-8")
        print("PASS:", len(inventory["asset_sha256"]), "packaged assets;",
              inventory["scene"]["meshes"], "active meshes;", report)
        if args.visual_evidence is not None:
            review = inventory["visual_review"]
            print("Ready for manual review:", sum(d["ready_for_manual_comparison"] for d in review["devices"]),
                  "of", len(review["devices"]), "devices/boards. No photorealism claim.")
        return 0
    if args.oblique or args.components or args.project_components or args.diode or args.extended_components or args.carrier_components:
        args.runs = 1
    if not 1 <= args.runs <= 12:
        parser.error("runs must be in 1..12")
    if args.bench_only:
        if args.oblique or args.tour or args.components or args.project_components or args.diode or args.extended_components or args.carrier_components:
            parser.error("--bench-only cannot capture views")
        args.runs = 0
    if (args.baseline or args.bench_repeats != 1) and not (args.bench or args.bench_only):
        parser.error("--baseline and --bench-repeats require --bench or --bench-only")
    out = args.carrier_out.resolve() if args.carrier_out else OUT / args.label / time.strftime("%Y%m%d-%H%M%S")
    out.mkdir(parents=True, exist_ok=False)
    checks = []
    scene = LAB_3D.parent / "assets" / "lab_scene.glb"
    result = {"checks": checks, "size": args.size, "runs": args.runs,
              "argv": sys.argv[1:],
              "binary_path": str(LAB_3D),
              "binary_sha256": hashlib.sha256(LAB_3D.read_bytes()).hexdigest(),
              "scene_sha256": hashlib.sha256(scene.read_bytes()).hexdigest()}
    print(out, flush=True)
    try:
        for index in range(1, args.runs+1):
            run(out, index, checks, args.size, args.tour, args.oblique, args.components, args.project_components,
                args.diode, args.extended_components, args.carrier_components)
        if args.bench or args.bench_only:
            benchmark(out, result, args.bench_repeats, args.baseline)
        result["completed"] = True
    except Exception as exc:
        result["error"] = str(exc)
        raise
    finally:
        result["ok"] = bool(result.get("completed")) and all(c["ok"] for c in checks)
        result["screenshots_sha256"] = {p.name: hashlib.sha256(p.read_bytes()).hexdigest()
                                         for p in sorted(out.glob("trial-*.png"))}
        (out / "visual.json").write_text(json.dumps(result, indent=2), encoding="utf-8")
    return 0 if result["ok"] else 1


if __name__ == "__main__":
    raise SystemExit(main())
