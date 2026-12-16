"""Check the workflow-to-reference matrix; optionally verify original assets and UI evidence.

No network. No screenshot or UI success is inferred from a matching file name.
The default CTest mode requires only the source tree and the standard library.
"""
import argparse
import csv
from collections import Counter
from datetime import datetime
from hashlib import sha256
from html import escape
import json
from math import isfinite
import os
from pathlib import Path
import re
import subprocess
import sys
from tempfile import mkdtemp
from urllib.parse import urlsplit


ROOT = Path(__file__).resolve().parents[1]
MATRIX = ROOT / "docs" / "Referencia-flujo-147.md"
# These are manifests of the reviewed set, not regenerated on each run.
GROUPS = {
    "T": ("01-Tinkercad", 20, "30652a29a778da21eadb6303eefbbd6abbaa6334ddd5ee856c188d396fd15d0a"),
    "L": ("02-LTspice", 18, "5540b8d98aa788fe4d12cfb1e5328ae4f9e8de38f6dfc014ba3b3eb1bb7d1353"),
    "K": ("03-KiCad", 31, "a6b05ef59092569692904979d4c80219001afb29784eeaaac7d1c46b37f9366f"),
    "N": ("04-ngspice", 16, "35996ee81355e812c466572945d878b3a569ce10956679e5361301867c74f0a5"),
    "A": ("05-Altium", 25, "01f6e5308ce45a05a8752f409c412fb6ca8545271ac2e9bcd0063e962aacd992"),
    "R": ("06-RFSpice", 20, "77e06c3fe50558a32e24d6469e2602e44a000355490d1b05f1076158c8903564"),
    "F": ("07-Fritzing", 5, "f69dabf358b3d93fbe29f5e85d84a98e9df70d70859f553576cb37ffbf44739b"),
    "M": ("08-Multisim", 12, "9459763cd9f4858b9e3cc18e5a429785937ded093b899867269d4cb67bf18764"),
}
INCLUDES = {
    "reference_workflow_only": ("reference_workflow_ui.inc", "breadboard_contacts_ui.inc"),
    "asymmetric_workflow_only": ("asymmetric_workflow_ui.inc",),
    "bode_only": ("bode_workflow_ui.inc",),
}
N04 = "schematic_n04_only"
N04_TEST = "schematic_n04_ui.inc"
N04_STEPS = ("sch_n04_draw", "sch_n04_preview", "sch_n04_topology",
             "sch_n04_jackets", "sch_n04_two_taps", "sch_n04_undo")
N04_SHOTS = {"sch_n04_draw": "n04-drawing.png", "sch_n04_preview": "n04-preview.png",
             "sch_n04_topology": "n04-mount-oblique.png", "sch_n04_undo": "n04-after-undo.png"}
EDITOR = {
    N04: set(N04_STEPS),
    "schematic_only": {"sch_cp_project_reopen", "sch_project_history", "sch_project_invalid",
        "sch_reject_dangling", "sch_reject_short", "sch_reject_bypass", "sch_manual_footprint_open",
        "sch_manual_footprint_history", "sch_manual_footprint_invalid", "sch_bridge_sync", "sch_wheatstone_mna",
        "sch_end_to_end"},
    "live_sync_only": {"live_fixture", "live_svg_target", "live_3d_target", "live_wrong_unit", "live_value_only",
        "live_inventory_ratings", "live_inventory_csv", "live_range", "live_history", "live_open_2d", "live_reconnect", "live_open_3d", "live_contact_history",
        "live_busy_hole_3d", "live_busy_hole_2d", "live_zoom_edit", "live_reinsert_3d", "live_free_again"},
}
FAILURE_ONLY = {"ref_close_panel", "ref_pcb_close", "bode_plot"}
STATUS = {"E": "Sin ejecución", "B": "Base parcial", "P": "Pendiente", "I": "Ilustración"}


def require(condition, problem):
    if not condition:
        raise ValueError(problem)


def matrix():
    text = MATRIX.read_text(encoding="utf-8-sig")
    modules = dict(re.findall(r"^\| ([A-Z]) \| \[.+?\]\((\.\./src/[^)]+)\) \|$", text, re.M))
    source = (ROOT / "src/lab_3d/main.cpp").read_text(encoding="utf-8-sig")
    helpers = ROOT / "tests/reference_workflow_ui.inc"
    nested = helpers.read_text(encoding="utf-8-sig")
    checks = {}
    for flag, files in INCLUDES.items():
        ids = set()
        for name in files:
            owner = nested if flag == "asymmetric_workflow_only" else source
            include = name if flag == "asymmetric_workflow_only" else f"../../tests/{name}"
            require(f'#include "{include}"' in owner, f"missing entry point: {name}")
            test = (ROOT / "tests" / name).read_text(encoding="utf-8-sig")
            found = re.findall(r'\b(?:check|addCheck)\(\s*"((?:ref_|asym_|board_contact_|bode_|smith_|dc_static_)\w+)"', test)
            require(found and len(set(found)) == len(found) and not ids.intersection(found),
                    f"missing or duplicate checks in {name}")
            ids.update(found)
        # This optional comparison is unavailable on machines without ngspice.
        checks[flag] = ids - FAILURE_ONLY - {"bode_ngspice", "bode_ngspice_unavailable"}
    require('#include "../../tests/schematic_ui.inc"' in source, "editor UI test entry is missing")
    editor = (ROOT / "tests/schematic_ui.inc").read_text(encoding="utf-8-sig")
    declared = set(re.findall(r'\baddCheck\(\s*"((?:sch_|live_)\w+)"', editor))
    if 'addCheck("sch_reject_"+k' in editor:
        declared.update("sch_reject_" + k for k in re.findall(r'\brejected\(\s*"(\w+)"', editor))
    require(f'#include "{N04_TEST}"' in editor, "native N04 entry is missing")
    rc_editor = (ROOT / "tests" / N04_TEST).read_text(encoding="utf-8-sig")
    n04_ids = tuple(re.findall(r'\baddCheck\(\s*"(sch_n04_\w+)"', rc_editor))
    require(n04_ids == N04_STEPS and not declared.intersection(N04_STEPS), "N04 checks missing, reordered or duplicated")
    declared.update(n04_ids)
    for flag, ids in EDITOR.items():
        require(ids <= declared, f"missing declared {flag} checks: {ids - declared}")
        checks[flag] = ids
    require({"ref_blank", "ref_new", "ref_manual", "ref_draw", "ref_divider", "ref_divider_open",
             "ref_wire_palette_custom", "ref_wire_palette_restore", "board_contact_palette_keyboard_wire",
             "board_contact_palette_preserves_move", "board_contact_wire_visual_bend",
             "ref_divider_undo", "ref_dc_probe", "ref_dc_reverse", "ref_dc_compact", "ref_dc_open",
             "ref_dc_restore", "ref_dc_repaired", "ref_pcb_violation_location", "ref_pcb_violation_focus",
             "ref_pcb_violation_undo", "ref_route", "ref_backend_export", "ref_end",
             "ref_led_legend", "ref_led_legend_cancel", "board_contact_led_inventory", "ref_eco_preview",
             "ref_eco_cancel", "ref_eco_validate", "ref_eco_apply", "ref_eco_undo"} <= checks["reference_workflow_only"],
            "the core from-scratch workflow is missing")
    require({"asym_blank", "asym_branch", "asym_design", "asym_empty_after_drawing",
             "asym_hand_mount", "asym_jumpers", "asym_supply", "asym_energise", "asym_kcl",
             "asym_equal", "asym_airborne", "asym_misplaced", "asym_restored", "asym_reimport",
             "asym_reimport_history", "asym_empty_inventory", "asym_close_inventory_empty", "asym_listed",
             "asym_csv", "asym_inventory_stale", "asym_trace_live_contact",
             "asym_trace_refuses_airborne", "asym_trace_refuses_pending"} <= checks["asymmetric_workflow_only"],
            "the four-resistor branch and physical correspondence test is missing")
    names = set().union(*checks.values())
    rows = {}
    for line in text.splitlines():
        if not re.match(r"^\| [A-Z]\d", line):
            continue
        fields = [col.strip() for col in line.strip("|").split("|")]
        require(len(fields) == 6, f"invalid matrix row: {line}")
        key, kind, module, citations, action, limit = fields
        require(key not in rows and kind in STATUS and module in modules, f"invalid ID, status or module: {key}")
        file = (MATRIX.parent / modules[module]).resolve()
        require(file.is_relative_to(ROOT / "src") and file.is_file(), f"{key} missing module: {file}")
        ids = [] if citations == "-" else citations.split(",")
        require((kind == "E") == bool(ids) and len(ids) == len(set(ids)) and set(ids) <= names,
                f"{key}: inconsistent or unresolved checks {set(ids) - names}")
        require(len(action) >= 25 and len(limit) >= 25, f"{key}: missing task or scope limitation")
        rows[key] = (kind, file, ids, action, limit)
    expected = [f"{prefix}{i:02}" for prefix, (_, n, _) in GROUPS.items() for i in range(1, n+1)]
    require(list(rows) == expected, "wrong order, missing or unexpected IDs: " + str(set(rows) ^ set(expected)))
    return rows, checks


def gallery(base):
    from PIL import Image

    base = base.resolve(strict=True)
    assets, digests = {}, set()
    for prefix, (group, size, pinned) in GROUPS.items():
        folder = (base / group).resolve(strict=True)
        require(folder.parent == base, f"unexpected folder for {group}")
        manifest = folder / "manifest.json"
        require(sha256(manifest.read_bytes()).hexdigest() == pinned, f"changed manifest: {group}")
        entries = json.loads(manifest.read_text("utf-8-sig"))
        require(len(entries) == size, f"{group}: expected {size} references")
        for index, source in enumerate(entries, 1):
            key = f"{prefix}{index:02}"
            f = (folder / source["file"]).resolve(strict=True)
            require(f.parent == folder and f.name.startswith(f"{index:02}-"), f"{key}: wrong source path")
            digest = sha256(f.read_bytes()).hexdigest()
            require(digest == source["sha256"].lower() and digest not in digests, f"{key}: duplicate/changed bytes")
            require(urlsplit(source["source_url"]).scheme in {"https", "http"}, f"{key}: missing source URL")
            with Image.open(f) as image:
                require(image.size == (source["width"], source["height"]), f"{key}: changed dimensions")
                image.load()
            digests.add(digest)
            assets[key] = (source, f)
    return assets


def _inventory_csv(detail, report, stamp, count):
    """Validate the bytes and exact column layout before interpreting any cells."""
    filename=Path(detail.split(": ", 1)[-1]).resolve(strict=True)
    require(filename.parent == report.parent and filename.suffix.lower()==".csv" and
            stamp-240 < filename.stat().st_mtime < stamp+5, "stale or unexpected inventory export")
    raw=filename.read_bytes()
    require(raw.startswith(b"\xef\xbb\xbf") and raw.count(b"\r\n")==count+1 and b"\x00" not in raw,
            f"unexpected inventory format; expected BOM + 1 header + {count} rows")
    with filename.open("r", encoding="utf-8-sig", newline="") as table:
        reader=csv.DictReader(table,strict=True)
        data=list(reader)
        keys=reader.fieldnames
    # 22 component/wire columns, 8 channel fields and three cells per contact A-E.
    channel_cols=["Fuente V", "Fuente límite A", "Frecuencia Hz", "Amplitud Vpp", "Desfase vertical V",
                  "Fase °", "Ciclo útil 0–1", "Carga configurada"]
    fixed_cols=["Sección", "Referencia", "Cantidad", "Componente", "Tipo", "Subtipo", "Unidad SI",
                "Nominal SI", "Con tolerancia SI", "Efectivo del modelo SI", "Tolerancia %", "Potencia W",
                "Límite V", "Límite A", "ESR Ω", "Parámetro 1", "Parámetro 2", "Color", "Etiqueta", "Avería",
                "Guía no conductora", "Ajuste"]
    contacts=[f"{field} {pin}" for pin in "ABCDE" for field in ("Terminal", "Rol", "Estado")]
    require(keys==fixed_cols+channel_cols+contacts and len(keys)==len(set(keys))==45 and len(data)==count and
            all(None not in rec and None not in rec.values()
            for rec in data), "missing, repeated, or surplus inventory cells")
    return filename, raw, data, keys, channel_cols


def verify_inventory_csv(checks, report, stamp):
    """Check real CSV produced by the 4R workflow, not a hand-built CSV fixture."""
    filename, raw, data, keys, channel_cols = _inventory_csv(checks["asym_csv"][0], report, stamp, 9)
    rows={r["Referencia"]:r for r in data}
    require(set(rows)=={"R1","R2","R3","R4","W1","W2","W3","W4","CH1"}
            and all(r["Cantidad"]=="1" for r in data), "inventory flattened a quantity or duplicated an instance")
    values=[1000,2000,1000,3000]
    pairs=[("H:2:10","H:2:18"), ("H:4:18","H:4:34"), ("H:7:18","H:7:26"), ("H:8:26","H:8:34")]
    wires=[("H:3:18","H:5:18"), ("H:3:34","H:5:34"), ("PSU_CH1_POS","H:0:10"), ("PSU_CH1_NEG","H:0:34")]
    for i in range(4):
        r=rows[f"R{i+1}"]
        require(r["Sección"]=="Componentes" and r["Unidad SI"]=="Ω" and r["Tipo"]=="R" and
                (r["Terminal A"],r["Terminal B"])==pairs[i] and r["Estado A"]==r["Estado B"]=="asignada" and
                all(float(r[f])==values[i] for f in ("Nominal SI","Con tolerancia SI","Efectivo del modelo SI")),
                f"R{i+1}: wrong value, state or contacts in inventory")
        w=rows[f"W{i+1}"]
        require(w["Sección"]=="Cables" and w["Tipo"]=="wire" and (w["Terminal A"],w["Terminal B"])==wires[i] and
                not w["Guía no conductora"],f"W{i+1}: wrong cable or phantom contact")
    ps=rows["CH1"]
    # Same eight 50 mA detents as the native gesture; no pre-rounding to 100 mA.
    limit=0.5
    for _ in range(8):
        limit -= 0.05
    require(ps["Sección"]=="Fuentes conectadas" and ps["Terminal A"]=="PSU_CH1_POS" and
            ps["Terminal B"]=="PSU_CH1_NEG" and "encendida" in ps["Ajuste"] and
            float(ps["Fuente V"])==5.0 and float(ps["Fuente límite A"])==limit and not any(ps[k] for k in channel_cols[2:]) and
            not any(r[k] for ref,r in rows.items() if ref!="CH1" for k in channel_cols),
            "inventory listed the full equipment rack or dropped a connected channel")
    print(f"Inventory: 4 parts, 4 wires, 1 channel, {len(keys)} fields, SHA256 {sha256(raw).hexdigest()}")
    return filename


def verify_live_csv(checks, report, stamp):
    """Compare the edited, read-back inventory with the original project input."""
    filename, raw, data, keys, channel_cols = _inventory_csv(checks["live_inventory_csv"][0], report, stamp, 3)
    match = re.fullmatch(r"inventory-live-([a-f0-9]{8}(?:-[a-f0-9]{4}){3}-[a-f0-9]{12})\.csv", filename.name)
    require(match, "invalid live inventory instance")
    original = filename.with_name(f"live_sync_{match[1]}.json").resolve(strict=True)
    require(original.parent == report.parent and stamp-240 < original.stat().st_mtime < stamp+5,
            "inventory source belongs to another run")
    fixture = json.loads(original.read_text("utf-8-sig"))
    refs = {r["id"]:r for r in fixture["comps"]+fixture["wires"]}
    rows = {r["Referencia"]:r for r in data}
    require(set(refs)==set(rows)=={"R1","CP1","W1"} and len(fixture["comps"])==2 and len(fixture["wires"])==1,
            "expected exactly R1, CP1 and W1 on the physical bench")
    require(not any(r[k] for r in data for k in channel_cols) and all(r["Cantidad"]=="1" for r in data),
            "unconnected instrument or incorrect instance count")
    for key, pair in {"R1":("H:4:16","H:4:22"), "CP1":("H:6:30","H:6:33"), "W1":("H:3:22","H:7:30")}.items():
        row = rows[key]
        require((refs[key]["a"],refs[key]["b"])==pair==(row["Terminal A"],row["Terminal B"]) and
                row["Estado A"]==row["Estado B"]=="asignada" and not row["Avería"] and
                not any(row[f"Terminal {pin}"] for pin in "CDE"), f"{key}: contacts or status changed")
    resistor, cap, wire = rows["R1"], rows["CP1"], rows["W1"]
    base = refs["R1"]
    require(resistor["Sección"]==cap["Sección"]=="Componentes" and wire["Sección"]=="Cables" and
            wire["Tipo"]=="wire" and not wire["Guía no conductora"], "wrong component/wire section")
    text = '=1+1,"test-preserve"'
    require(base["tag"]==text and resistor["Etiqueta"]=="'"+text and
            all(not row["Etiqueta"] for row in (cap,wire)), "quoted label lost, executable, or double escaped")
    require(base["nominal"]==1000 and base["actual"]==1007 and float(resistor["Nominal SI"])==2200 and
            resistor["Tipo"]=="R" and resistor["Subtipo"]==base["subtype"]=="precision" and
            resistor["Unidad SI"]=="Ω" and float(resistor["Tolerancia %"])==base["tol_pct"]==2 and
            float(resistor["Potencia W"])==base["rated_power_w"]==2, "R1: rating, nominal or tolerance missing")
    expected = base["actual"]*2200/base["nominal"]
    require(all(abs(float(resistor[k])-expected)<1.e-9 for k in ("Efectivo del modelo SI","Con tolerancia SI")),
            "R1: effective or tolerance-adjusted value does not preserve the original deviation")
    require(cap["Tipo"]=="CP" and cap["Unidad SI"]=="F" and
            all(float(cap[k])==refs["CP1"]["actual"]==100.e-6 for k in (
                "Nominal SI","Con tolerancia SI","Efectivo del modelo SI")) and
            float(cap["Límite V"])==refs["CP1"]["rating_v"]==16 and
            float(cap["ESR Ω"])==refs["CP1"]["esr"]==.2 and
            (cap["Rol A"],cap["Rol B"])==("Positivo","Negativo"),
            "CP1: polarity, ESR, rating or SI magnitude changed")
    print(f"Live inventory: 2 parts, 1 wire, {len(keys)} fields, SHA256 {sha256(raw).hexdigest()}")
    return filename


def verify_n04(checks):
    actual = tuple(step for step in checks if step.startswith("sch_n04_"))
    require(actual == N04_STEPS, "N04: incomplete or out-of-order focused evidence")
    for key, name in N04_SHOTS.items():
        require(checks[key][1] is not None and checks[key][1].name == name,
                f"N04: missing the contemporaneous {key} frame")
    mesh = json.loads(checks["sch_n04_jackets"][0])
    require(mesh["source"] == "rendered_jackets" and mesh["housings"] == 4 and mesh["jacket_count"] == 3 and
            isfinite(mesh["lower_bound_mm"]) and mesh["lower_bound_mm"] > .20,
            "N04: incomplete modeled cable fit evidence")
    metrics = json.loads(checks["sch_n04_two_taps"][0])
    require(metrics["source"] == "mna_copy_not_acquisition" and metrics["samples"] == 1201 and
            abs(metrics["dt_s"] - 2.5e-6) < 1.e-12 and
            (metrics["x_half_index"], metrics["y_half_index"]) == (33, 78),
            "N04: wrong source or time base")
    for key, expected in (("x60_v", 3.3871512513), ("y60_v", 1.9444416210),
                          ("x120_v", 4.2808222072), ("y120_v", 3.5162289286)):
        require(isfinite(metrics[key]) and abs(metrics[key] - expected) < 5.e-6,
                f"N04: wrong unloaded numerical voltage at {key}")


def read_run(report, flag, required, binaries):
    from PIL import Image

    report = report.resolve(strict=True)
    payload = json.loads(report.read_text("utf-8-sig"))
    active = {key for key in (*INCLUDES, *EDITOR) if payload.get(key) is True}
    expected = {flag, "schematic_only"} if flag in {"live_sync_only", N04} else {flag}
    require(active == expected, f"{report}: wrong test group: {active} vs. {expected}")
    exe = Path(payload["executable_path"]).resolve(strict=True)
    require(exe.name in {"lab_3d", "lab_3d.exe"}, "unexpected binary name")
    binary_hash = sha256(exe.read_bytes()).hexdigest()
    require(binary_hash == payload["executable_sha256"], f"{report}: executable changed since run")
    binaries.add(binary_hash)
    require(len(binaries) == 1, "cannot combine reports from different builds")
    require(payload.get("all_passed") is True and payload.get("fails") == 0, f"{report}: failing test")
    require(payload.get("preset_on_launch") == (10 if flag == "bode_only" else 12), f"{report}: wrong preset")
    require(payload.get("isolated_capture") is True and "sendEvent" in payload.get("input_source", ""),
            f"{report}: not the isolated Qt run")
    stamp = datetime.fromisoformat(payload["timestamp"].replace("Z", "+00:00")).timestamp()
    require(abs(report.stat().st_mtime - stamp) < 120, f"{report}: timestamp does not match this output")
    require(exe.stat().st_mtime < stamp + 2, f"{report}: this executable is newer than the test")
    for name in INCLUDES.get(flag, ("schematic_ui.inc",)):
        require((ROOT / "tests" / name).stat().st_mtime < stamp+2, f"outdated result: {name}")
    if flag == N04:
        require((ROOT / "tests" / N04_TEST).stat().st_mtime < stamp+2,
                "outdated focused N04 fixture")
        require((ROOT / "src/breadboard_plan.h").stat().st_mtime < stamp+2,
                "N04 result predates the route planner")
    if flag == "asymmetric_workflow_only":
        require((ROOT / "tests/reference_workflow_ui.inc").stat().st_mtime < stamp+2,
                "outdated shared input helpers for asymmetric workflow")
    frames, checks = set(), {}
    for entry in payload["checks"]:
        key = entry["name"]
        require(key not in checks and entry.get("pass") is True and key not in FAILURE_ONLY,
                f"{report}: duplicate, failed or inconsistent step {key}")
        shot = None
        if entry.get("screenshot"):
            path = Path(entry["screenshot"])
            shot = (path if path.is_absolute() else report.parent / path.name).resolve(strict=True)
            shared = (key == "sch_wheatstone_return" and "sch_wheatstone_drawing" in checks and
                      checks["sch_wheatstone_drawing"][1] == shot)
            require(shot.parent == report.parent and shot.suffix.lower() == ".png" and (shot not in frames or shared),
                    f"{key}: invalid or repeated screenshot")
            require(stamp - 240 < shot.stat().st_mtime < stamp + 5, f"{key}: old or out-of-sequence screenshot")
            with Image.open(shot) as image:
                require(image.format == "PNG" and image.width >= 640 and image.height >= 480,
                        f"{key}: invalid frame")
                image.load()
                require(any(a != b for a, b in image.convert("RGB").getextrema()), f"{key}: blank frame")
            frames.add(shot)
        checks[key] = (entry["detail"], shot, report)
    require(required <= checks.keys(), f"{report}: missing {sorted(required - checks.keys())}")
    require(len(frames) >= {"bode_only": 2, "live_sync_only": 7, N04: 4}.get(flag, 12), f"{report}: missing UI evidence")
    if flag == N04:
        verify_n04(checks)
    if flag == "asymmetric_workflow_only":
        verify_inventory_csv(checks, report, stamp)
    if flag == "live_sync_only":
        verify_live_csv(checks, report, stamp)
    print(f"{flag}: {len(checks)} checks, {len(frames)} PNG, {payload['timestamp']}")
    return checks


def pcb_tree(text):
    """Read only the little, unrotated, THT divisor fixture, not general KiCad."""
    stack = [[]]
    for m in re.finditer(r'\(|\)|"(?:[^"\\]|\\.)*"|[^\s()"]+|"', text):
        token = m[0]
        if token == "(":
            stack.append([])
        elif token == ")":
            require(len(stack) > 1 and stack[-1], "unbalanced or empty PCB section")
            section = stack.pop()
            stack[-1].append(section)
        else:
            stack[-1].append(json.loads(token) if token.startswith('"') else token)
    require(len(stack) == 1 and len(stack[0]) == 1 and stack[0][0][0] == "kicad_pcb", "not one PCB")
    return stack[0][0]


def verify_divider(text, design):
    """Independent six-pin and copper oracle for the actual three-click-pair fixture.

    A DRC alone could pass if both ends were silently renamed or a pad was lost.
    """
    def fields(node, name):
        return [v for v in node if isinstance(v, list) and v[0] == name]

    def field(node, name):
        values = fields(node, name)
        require(len(values) == 1, f"expected one {name}")
        return values[0][1:]

    def point(node, name):
        x, y, *angle = map(float, field(node, name))
        require(not any(angle), "the unrotated test board was rotated")
        return x, y

    root = pcb_tree(text)
    expect = [("V1.1", "R1.1"), ("R1.2", "R2.1"), ("R2.2", "V1.2")]
    positions = {"V1": (37, 38), "R1": (15, 12), "R2": (57, 12)}
    require(design["source"] == "drawing" and len(design["placements"]) == 3, "not the drawing fixture")
    require({p["ref"]: (p["x"], p["y"]) for p in design["placements"] if p["turn"] == 0} == positions,
            "unexpected TEC placements")
    require([(p["from"], p["to"]) for p in design["tracks"]] == expect, "wrong TEC pin pairs")
    outline = field(root, "gr_rect")
    require(field(outline, "layer") == ["Edge.Cuts"] and point(outline, "start") == (0, 0) and
            point(outline, "end") == (design["width"], design["height"]), "board outline differs from TEC")
    nets = {n: label for _, n, label in fields(root, "net") if int(n) > 0}
    require(len(nets) == len(set(nets.values())) == 3 and all(nets.values()), "need 3 distinct named nets")
    pads = {}
    for part in fields(root, "footprint"):
        refs = [p[2] for p in fields(part, "property") if p[1] == "Reference"]
        require(len(refs) == 1 and refs[0] in positions and field(part, "layer") == ["F.Cu"], "wrong part")
        ref = refs[0]
        x, y = point(part, "at")
        require((x, y) == positions[ref] and len(fields(part, "pad")) == 2, f"{ref} changed placement or pins")
        for pad in fields(part, "pad"):
            key = ref + "." + pad[1]
            n, label = field(pad, "net")
            dx, dy = point(pad, "at")
            require(key not in pads and nets.get(n) == label and pad[2] == "thru_hole", f"invalid pad {key}")
            pads[key] = n, (round(x + dx, 6), round(y + dy, 6))
    require(set(pads) == {pin for pair in expect for pin in pair}, "different six pad identities")
    require(not fields(root, "via") and not fields(root, "zone") and not fields(root, "arc"), "extra copper")
    wanted, seen = [], []
    for (a, b), trace in zip(expect, design["tracks"]):
        n, start = pads[a]
        require(n == pads[b][0] and not trace["bends"], f"wrong net or new bends: {a} -> {b}")
        wanted.append((n, start, pads[b][1], trace["layer"], trace["width"]))
    require({t[0] for t in wanted} == nets.keys(), "two of the three connections merged")
    for segment in fields(root, "segment"):
        seen.append((field(segment, "net")[0], point(segment, "start"), point(segment, "end"),
                     field(segment, "layer")[0], float(field(segment, "width")[0])))
    require(Counter(wanted) == Counter(seen), f"manual copper differs: expected {wanted}, got {seen}")
    return [(a, b, nets[pads[a][0]]) for a, b in expect]


def check_copper(checks, cli, output):
    desc, _, report = checks["ref_backend_export"]
    board = Path(desc.removeprefix("Bridge: KiCad file, 3 footprints, pads and copper: ")).resolve(strict=True)
    work = Path(checks["ref_backend_roundtrip"][0].removeprefix(
        "Bridge: save and reload entire EL2110-PCB document: ")).resolve(strict=True)
    require(board.parent == report.parent and re.fullmatch(r"pcb-[\da-f-]{36}\.kicad_pcb", board.name)
            and board.with_suffix(".tecpcb") == work, "PCB files outside this run or unrelated names")
    for p in (board, work):
        require(-2 < report.stat().st_mtime - p.stat().st_mtime < 240 and 0 < p.stat().st_size < 2**20,
                f"stale or unexpected PCB fixture {p}")
    original = board.read_bytes()
    draft = json.loads(work.read_text(encoding="utf-8-sig"))
    require(draft["format"] == "EL2110-PCB" and draft["version"] == 1, "invalid saved document")
    pairs = verify_divider(original.decode("utf-8-sig"), draft["design"])
    print("PCB", board, sha256(original).hexdigest(), pairs)
    if not cli:
        return board, work, pairs, None, None
    cli = cli.resolve(strict=True)
    require(cli.name in {"kicad-cli", "kicad-cli.exe"}, "expected the KiCad CLI")
    output.mkdir(parents=True, exist_ok=True)
    dest = Path(mkdtemp(prefix=board.stem+"-", dir=output.resolve())) / "drc.json"
    # KiCad can create .kicad_prl by the input even with --output elsewhere.
    # Give it byte-identical copper in a fresh evidence folder without a
    # project file. No auxiliary files may contaminate the UI output.
    isolated = dest.with_name(board.name)
    with isolated.open("xb") as f:
        f.write(original)
    require(isolated.read_bytes() == original, "KiCad input differs from exported board")
    proc = subprocess.run([str(cli), "pcb", "drc", "--severity-all", "--format", "json", "--output",
                           str(dest), str(isolated)], cwd=dest.parent, timeout=60, capture_output=True)
    require(proc.returncode == 0 and dest.is_file(), f"KiCad DRC failed ({proc.returncode}): {proc.stderr[:300]!r}")
    require(board.read_bytes() == original == isolated.read_bytes(), "board changed during DRC")
    d = json.loads(dest.read_text(encoding="utf-8-sig"))
    require(Path(d["source"]).name == board.name, "DRC report does not name this board")
    stats = Counter(v["severity"] for v in d["violations"])
    stats["unconnected"] = len(d["unconnected_items"])
    print("DRC", d["kicad_version"], dest, f'errors={stats["error"]} warnings={stats["warning"]}',
          f'unconnected={stats["unconnected"]}')
    require(not stats["error"] and not stats["unconnected"], "KiCad found errors or dangling connections")
    return board, work, pairs, dest, stats


def render(path, rows, assets, checks, copper=None, binary_hash=None):
    """Local, read-only report: thumbnail on the left, evidence on the right."""
    require(path.suffix.lower() == ".html" and not path.is_symlink(), "the report needs a dedicated HTML file")
    marker = "<!doctype html><!-- EL2110-reference-matrix -->"
    if path.exists():
        require(path.read_text(encoding="utf-8").startswith(marker), "refusing to replace an unrelated report")
    head = """<html lang="es"><meta charset="utf-8"><meta name="viewport" content="width=device-width, initial-scale=1">
<meta name="referrer" content="no-referrer">
<title>147 referencias | Laboratorio de electrónica</title>
<style>
*{box-sizing:border-box}body{margin:auto;max-width:1250px;background:#f4f6f8;color:#16293d;padding:24px;font:16px/1.5 system-ui}
h1,h2,h3{letter-spacing:-.03em;line-height:1.2}h2{margin:52px 0 16px}h3{margin:0;font-size:20px}
p{margin:.45em 0}a{color:#075996;text-underline-offset:.2em}:focus-visible{outline:3px solid #955000;outline-offset:2px}
nav{display:flex;flex-wrap:wrap;gap:10px 24px;border-block:1px solid #becbd7;padding:16px 0;margin:24px 0}
article{display:grid;grid-template-columns:minmax(190px,28%) 1fr;gap:22px;padding:20px;border:1px solid #d6dfe7;border-radius:10px;background:white;margin:12px 0;break-inside:avoid}
img{display:block;width:100%;height:180px;object-fit:contain;background:#f1f4f8;border-radius:5px}
small,.note{color:#45596c}small{display:block;margin-top:6px}summary{cursor:pointer;font-weight:600;color:#064f88}
aside{margin:.7em 0;overflow-wrap:anywhere}strong{font-weight:700}.seen{color:#066145}.unseen{color:#784101}
span{display:inline-block;margin:0 12px 8px 0;font-size:14px;font-weight:650}.evidence{max-width:480px}
fieldset{border:0;padding:8px 0;margin-top:16px;display:none}legend{font-weight:650}
label{padding:9px 12px 9px 0;cursor:pointer}input{accent-color:#075996;margin-inline-end:7px}
@supports selector(:has(*)){fieldset{display:flex;flex-wrap:wrap}}
@media print{fieldset,nav{display:none}body{padding:0;background:white}article{border:0}}
@media(max-width:690px){body{padding:14px}article{grid-template-columns:1fr;padding:14px;gap:14px}}
</style><body><main id="arriba"><h1>Del circuito vacío a la placa</h1>"""
    statuses = {key: "V" if ids and all(i in checks for i in ids) else kind
                for key, (kind, _, ids, _, _) in rows.items()}
    counts = Counter(statuses.values())
    html = [marker, head,
            f"<p><strong>{len(rows)} referencias · {counts['V']} con evidencia parcial de ejecución</strong></p>",
            "<p>Cada fila distingue la operación probada de lo que falta. Una misma prueba puede cubrir"
            " varias referencias. No se certifican similitud visual, paridad completa ni fabricación.</p>",
            f'<p><a href="{MATRIX.as_uri()}">Matriz, criterios y protocolo técnico</a></p><nav aria-label="Programas">']
    for code, (name, size, _) in GROUPS.items():
        kinds = "".join(sorted({v for k, v in statuses.items() if k[0] == code}))
        html.append(f'<a data-states="{kinds}" href="#{code}">{name[3:]} ({size})</a>')
    html.append("</nav>")
    if checks:
        require(binary_hash and re.fullmatch(r"[a-f0-9]{64}", binary_hash), "report needs a verified binary hash")
        logs = sorted({report for _, _, report in checks.values()})
        html.append(f'<details><summary>Cómo se verificó · {len(logs)} informes</summary>'
                    f'<aside>SHA-256 de la aplicación: <code>{binary_hash}</code></aside>'
                    '<p>Eventos internos de la ventana Qt, no automatización del ratón del sistema. '
                    'Las lecturas son del modelo eléctrico. Abrir o guardar archivos en el puente C++ no demuestra '
                    'que se hayan probado los diálogos del sistema.</p><ul>')
        for log in logs:
            run = json.loads(log.read_text("utf-8-sig"))
            require(run.get("executable_sha256") == binary_hash and run.get("all_passed") is True,
                    f"run changed before HTML export: {log}")
            html.append(f'<li><a href="{log.as_uri()}">{escape(log.parent.name)}</a> · '
                        f'{len(run["checks"])} comprobaciones · {escape(run["timestamp"])}</li>')
        html.append("</ul></details>")
    if "live_inventory_csv" in checks:
        listed=Path(checks["live_inventory_csv"][0].split(": ",1)[-1]).resolve(strict=True)
        html.append(f'<p><a href="{listed.as_uri()}">Montaje con tolerancia y condensador polarizado en CSV</a>: 2,2 kΩ nominal, 2215,4 Ω efectivos; se conservan la polaridad y la etiqueta como texto.</p>')
    if "asym_csv" in checks:
        listed=Path(checks["asym_csv"][0].split(": ",1)[-1]).resolve(strict=True)
        html.append(f'<p><a href="{listed.as_uri()}">Montaje asimétrico en CSV</a>: cuatro resistencias, cuatro cables y un canal conectado. Una fila por instancia, en unidades SI.</p>')
    if copper:
        board, work, pairs, drc, stats = copper
        html.append(f'<p><a href="{work.as_uri()}">Divisor dibujado</a> · <a href="{board.as_uri()}">Placa KiCad</a>. '
                    'Se verificaron las seis patillas y los tres segmentos de cobre del archivo exportado:</p><ul>')
        for a, b, label in pairs:
            html.append(f'<li>{a} → {b}: {escape(label)}</li>')
        html.append("</ul>")
        if drc:
            html.append(f'<p><a href="{drc.as_uri()}">DRC de KiCad</a>: {stats["error"]} errores, '
                        f'{stats["warning"]} advertencias y {stats["unconnected"]} conexiones pendientes. '
                        'Solo para este divisor y las reglas de esta placa didáctica.</p>')
    options = ['<input type="radio" name="estado" checked>Todas']
    for key, title in {"V": "Con evidencia parcial", **STATUS}.items():
        if counts[key] == 0:
            continue
        # Keep the page usable offline without scripts. Unsupported :has()
        # browsers fall back to a complete, unfiltered list of every row.
        current = f"main:has(#show-{key}:checked)"
        html.append(f'<style>{current} article:not([data-state="{key}"]),'
                    f'{current} nav a:not([data-states*="{key}"]),'
                    f'{current} section:not(:has([data-state="{key}"])){{display:none}}</style>')
        options.append(f'<input type="radio" name="estado" id="show-{key}">{title} ({counts[key]})')
    html.append('<fieldset><legend>Filtrar por estado</legend>' +
                "".join(f"<label>{opt}</label>" for opt in options) + "</fieldset>")
    for key, (kind, module, ids, action, limit) in rows.items():
        if key.endswith("01"):
            if key != "T01":
                html.append("</section>")
            html.append(f'<section aria-labelledby="{key[0]}"><h2 id="{key[0]}">{GROUPS[key[0]][0][3:]}</h2>')
        source, image = assets[key]
        title = escape(source["title"])
        seen = statuses[key] == "V"
        label = "Tramo con evidencia" if seen else STATUS[kind]
        tone = "seen" if seen else "unseen"
        html.append(f'<article id="{key}" data-state="{statuses[key]}"><div><a href="{image.as_uri()}"><img loading="lazy"'
                    f' src="{image.as_uri()}" alt="{title}"></a><small>{source["width"]} × {source["height"]} · '
                    f'<a href="{escape(source["source_url"])}" rel="noreferrer">Origen</a></small></div>'
                    f'<div><span>{key}</span><span class="{tone}">{label}</span>'
                    f'<a href="{module.as_uri()}">{module.name}</a><h3>{title}</h3>'
                    f'<p>{escape(action)}</p><p class="note"><b>Límite:</b> {escape(limit)}</p>')
        if ids:
            html.append("<details><summary>Ver comprobaciones del emulador</summary>")
            for name in ids:
                if name in checks:
                    detail, shot, report = checks[name]
                    html.append(f'<aside><a href="{report.as_uri()}">{name}</a> · {escape(detail)}')
                    if shot:
                        html.append(f'<a href="{shot.as_uri()}"><img class="evidence" loading="lazy" '
                                    f'src="{shot.as_uri()}" alt="Comprobación de {name}"></a>')
                    html.append("</aside>")
                else:
                    html.append(f'<aside>{name}: falta informe de ejecución.</aside>')
            html.append("</details>")
        html.append('<small><a href="#arriba">Volver al índice</a></small></div></article>')
    html.append("</section></main></body></html>")
    path.write_text("\n".join(html), encoding="utf-8")
    print("REPORT", path.resolve())


def startup(exe):
    """Use the normal zero-argument path but never start an uninstrumented window."""
    exe = exe.resolve(strict=True)
    require(exe.name in {"lab_3d.exe", "lab_3d"}, "expected lab_3d")
    binary = exe.read_bytes()
    require(b"LAB3D_ISOLATED_STARTUP_TEST" in binary and b"LAB3D_STARTUP: " in binary,
            "no startup observer in this executable; not launching")
    env = dict(os.environ, LAB3D_ISOLATED_STARTUP_TEST="check-new-bench-v1")
    proc = subprocess.run([str(exe)], cwd=exe.parent, env=env, timeout=50, capture_output=True,
                          creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
    output = proc.stdout.decode("utf-8", "replace").splitlines()
    lines = [line for line in output if line.startswith("LAB3D_STARTUP: ")]
    require(not any("LIVE_MCP_READY:" in line for line in output), "startup test exposed a control server")
    require(proc.returncode == 0 and len(lines) == 1 and re.fullmatch(
        r"LAB3D_STARTUP: preset=12 components=0 wires=0 empty=1 picker=1 isolated=1 controls=[1-9]\d* result=PASS",
        lines[0]), f"startup failed: rc={proc.returncode}, {lines}, {proc.stderr[-350:]!r}")
    print("EXE", exe, sha256(binary).hexdigest())
    print(lines[0])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--gallery", type=Path, help="local source directory; needs Pillow")
    parser.add_argument("--workflow", type=Path, help="report from --reference-workflow-only; needs Pillow")
    parser.add_argument("--asymmetric", type=Path, help="report from --asymmetric-workflow-only; needs Pillow")
    parser.add_argument("--drawing", type=Path, help="separate --schematic-only report; needs Pillow")
    parser.add_argument("--live", type=Path, help="separate --live-sync-only report; needs Pillow")
    parser.add_argument("--n04", type=Path, help="separate --schematic-n04-only report; needs Pillow")
    parser.add_argument("--bode", type=Path, help="report from --bode-ui-test; needs Pillow")
    parser.add_argument("--kicad-cli", type=Path, help="run KiCad DRC on this exact workflow export")
    parser.add_argument("--drc-dir", type=Path, help="separate destination for the DRC JSON")
    parser.add_argument("--startup-exe", type=Path, help="launch lab_3d with zero CLI options and isolated observer")
    parser.add_argument("--html", type=Path, help="optional local HTML report; requires --gallery")
    args = parser.parse_args()
    if args.html and not args.gallery:
        parser.error("--html requires --gallery")
    if bool(args.kicad_cli) != bool(args.drc_dir) or (args.kicad_cli and not args.workflow):
        parser.error("--kicad-cli and --drc-dir require each other and --workflow")
    rows, required = matrix()
    print("MATRIX", len(rows), dict(Counter(row[0] for row in rows.values())))
    if args.startup_exe:
        startup(args.startup_exe)
    assets = {}
    if args.gallery:
        assets = gallery(args.gallery)
        require(set(assets) == set(rows), "gallery-matrix mismatch")
        print("GALLERY", len(assets), "distinct hashes, decoded images and dimensions")
    runs, binaries = {}, set()
    for provided, flag in [(args.workflow, "reference_workflow_only"), (args.bode, "bode_only"),
                           (args.asymmetric, "asymmetric_workflow_only"),
                           (args.drawing, "schematic_only"), (args.live, "live_sync_only"), (args.n04, N04)]:
        if provided:
            results = read_run(provided, flag, required[flag], binaries)
            # Isolated editor runs share a preamble with --drawing. Do not count that as another run.
            if flag == "live_sync_only":
                results = {k: v for k, v in results.items() if k.startswith("live_")}
            if flag == N04:
                results = {k: v for k, v in results.items() if k in N04_STEPS}
            require(not (results.keys() & runs.keys()), "unexpected duplicate names across runs")
            runs.update(results)
    if binaries:
        print("BINARY SHA-256", next(iter(binaries)))
    copper = check_copper(runs, args.kicad_cli, args.drc_dir) if args.workflow else None
    hit = [key for key, (_, _, ids, _, _) in rows.items() if ids and all(x in runs for x in ids)]
    print("EVIDENCE", len(hit), "references with limited runtime evidence; not feature or visual parity")
    if args.html:
        render(args.html, rows, assets, runs, copper, next(iter(binaries), None))


if __name__ == "__main__":
    try:
        main()
    except (ImportError, OSError, KeyError, IndexError, TypeError, ValueError, subprocess.SubprocessError) as exc:
        print("REFERENCE_ERROR:", exc, file=sys.stderr)
        raise SystemExit(1)
