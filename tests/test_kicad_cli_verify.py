#!/usr/bin/env python3
"""Live KiCad 10.0.x CLI verification harness for TEC EL-2110 kicad_exporter.

Verifies every generated .kicad_sch file against the real installed KiCad 10 CLI:
  1. `kicad-cli sch export svg <file.kicad_sch> -o <out_dir>` -> exit 0 & valid SVG > 1 KB
  2. `kicad-cli sch erc --severity-error --format json -o <erc.json> <file.kicad_sch>`
     -> exit 0, valid JSON report, zero parse/schema errors, zero ERC errors!
  3. Checks that rendered SVG contains expected Reference designators & Values.

Usage:
  python tests/test_kicad_cli_verify.py [--exe <kicad_exporter_tests.exe>] [--dir <out_dir>]
"""

from __future__ import annotations

import argparse
import json
import os
import re
import shutil
import subprocess
import sys
import xml.etree.ElementTree as ET
from collections import Counter
from decimal import Decimal
from pathlib import Path

DEFAULT_KICAD_CLI = Path.home() / "AppData" / "Local" / "Programs" / "KiCad" / "10.0" / "bin" / "kicad-cli.exe"
DEFAULT_SCRATCH_DIR = Path(__file__).resolve().parents[1] / "build" / "test-results" / "kicad"

EXPECTED_CASES = [
    "01_rc_lowpass_lab8",
    "02_bridge_rectifier_lab10",
    "03_active_analog_circuit",
    "04_empty_bench",
    "05_full_symbol_coverage",
]

EXPECTED_KICAD_SVG_TEXTS: dict[str, list[str]] = {
    "01_rc_lowpass_lab8": ["Rm1", "1 kOhm", "C1", "10 nF", "VG1", "GND"],
    "02_bridge_rectifier_lab10": ["D1", "D4", "1N4004", "C1", "1500 uF 25V", "RL1", "1 kOhm"],
    "03_active_analog_circuit": ["V1", "12 V DC", "F1", "SW1", "R1", "D1", "1N4733A", "RV1", "Q1", "2N2222", "Q2", "2N7000", "U1", "LM741", "D2"],
    "04_empty_bench": ["Empty Bench Edge Case"],
    "05_full_symbol_coverage": ["L1", "TH1", "R2", "Q3", "2N3906", "U2", "NAND", "U3", "NE555", "U4", "LM3914", "F2"],
}


def verify_job_stackup(path: Path, expected_layers: int) -> None:
    """Check nominal thickness in KiCad's exported job, including both masks."""
    job = json.loads(path.read_text(encoding="utf-8-sig"), parse_float=Decimal)
    specs = job["GeneralSpecs"]
    if specs["LayerNumber"] != expected_layers:
        raise ValueError(f"expected {expected_layers} copper layers")
    types = ["SolderMask", "Copper"] + ["Dielectric", "Copper"] * (expected_layers - 1) + ["SolderMask"]
    layers = [x for x in job["MaterialStackup"] if x["Type"] in types]
    if [x["Type"] for x in layers] != types:
        raise ValueError("required mask/copper/dielectric order is missing")
    values = [Decimal(str(x["Thickness"])) for x in layers]
    if any(not v.is_finite() or v <= 0 for v in values) or values != values[::-1]:
        raise ValueError("non-positive thickness or unexpected asymmetry in symmetric example")
    if any(x.get("Material") != "FR4" for x in layers if x["Type"] == "Dielectric"):
        raise ValueError("expected FR4 dielectric")
    total = Decimal(str(specs["BoardThickness"]))
    if total != Decimal("1.6") or sum(values) != total:
        raise ValueError(f"layers {sum(values)} mm vs board {total} mm; target 1.6 mm")


def verify_manual_outline(folder: Path, stem: str) -> None:
    """The 80 x 50 mm cut is the stroke centreline, not the job's ink bbox."""
    job = json.loads((folder / f"{stem}-job.gbrjob").read_text(encoding="utf-8-sig"), parse_float=Decimal)
    if job["GeneralSpecs"]["Size"] != {"X": Decimal("80.15"), "Y": Decimal("50.15")}:
        raise ValueError("expected 80.15 x 50.15 mm ink bounds for 0.15 mm stroke")
    layers = [layer for layer in job["MaterialStackup"] if layer["Type"] in {"SolderMask", "Copper", "Dielectric"}]
    if [layer["Thickness"] for layer in layers] != [Decimal(x) for x in ("0.01", "0.035", "1.51", "0.035", "0.01")]:
        raise ValueError("expected two 35 µm copper layers on 1.51 mm FR4 with two 10 µm masks")

    outline = (folder / f"{stem}-Edge_Cuts.gm1").read_text(encoding="utf-8-sig")
    if "%FSLAX46Y46*%" not in outline or "%MOMM*%" not in outline:
        raise ValueError("expected an absolute metric 4.6 Edge.Cuts plot")
    path, previous, tool, widths = Counter(), None, "", {}
    for line in outline.splitlines():
        if match := re.fullmatch(r"%ADD(\d+)C,([\d.]+)\*%", line):
            widths[match[1]] = Decimal(match[2])
        elif match := re.fullmatch(r"D(\d+)\*", line):
            tool = match[1]
        elif match := re.fullmatch(r"X(-?\d+)Y(-?\d+)D0([12])\*", line):
            point = (int(match[1]), -int(match[2]))
            if match[3] == "1":
                if previous is None or widths.get(tool) != Decimal("0.15"):
                    raise ValueError("invalid edge start or width")
                path[frozenset((previous, point))] += 1
            previous = point
        elif line.startswith(("X", "Y")):
            raise ValueError(f"unsupported Edge.Cuts coordinate: {line}")
    corners = [(0, 0), (80_000_000, 0), (80_000_000, 50_000_000), (0, 50_000_000)]
    if path != Counter(frozenset((corners[i-1], corners[i])) for i in range(4)):
        raise ValueError("Edge.Cuts is not a closed 80 x 50 mm rectangle")


def verify_three_pin_plots(folder: Path, stem: str) -> None:
    """Verify actual metric phototools against C-B-E, D-G-S and A-W-B.

    The example traces are straight, have unique names and no vias. Independently
    compare physical coordinates, side, width and hole tooling, in µm.
    """
    flashes, holes, traces = Counter(), Counter(), {"F": Counter(), "B": Counter()}
    pad_shapes = {}
    if stem == "12_manual_pot":
        for index, net in enumerate(("END_A", "WIPER", "END_B")):
            y = 14000 + 2540 * index
            end = 57460 if index == 1 else 60000
            for ref, x in [("RV1", 15000), ("RV2", end)]:
                flashes[ref, str(index+1), net, x, y] += 1
                holes[x, y, 800] += 1
                pad_shapes[ref, str(index+1)] = "circle", Decimal("1.44"), Decimal("1.44"), 0
            traces["F"][net, 15000, y, end, y, 300] += 1
    else:
        for face, first, pitch, x0, drill, names in (
            ("F", 1, 1270, 15000, 750, ("COL", "BASE", "EMIT")),
            ("B", 3, 2540, 57000, 1100, ("DRN", "GATE", "SRC")),
        ):
            w, h = ("1.05", "1.5") if first == 1 else ("1.905", "2")
            for index, net in enumerate(names):
                x = x0 + pitch * index
                for ref, y in [(f"Q{first}", 10000), (f"Q{first+1}", 38000)]:
                    flashes[ref, str(index+1), net, x, y] += 1
                    holes[x, y, drill] += 1
                    shape = "rect" if index == 0 else "oval"
                    pad_shapes[ref, str(index+1)] = shape, Decimal(w), Decimal(h), 0
                traces[face][net, x, 10000, x, 38000, 500] += 1

    verify_plots(folder, stem, flashes, holes, traces, pad_shapes)


def aperture_shape(kind: str, values: str) -> tuple:
    """Decode KiCad 10 axis-aligned, solid THT and SMD flashes."""
    d = [Decimal(v) for v in values.split("X")]
    if kind == "C" and len(d) == 1:
        return "circle", d[0], d[0], 0
    if kind in ("O", "R") and len(d) == 2:
        return ("oval" if kind == "O" else "rect"), d[0], d[1], 0
    if kind == "RoundRect" and len(d) == 10 and d[-1] == 0:
        radius, dx, dy = d[0], abs(d[1]), abs(d[2])
        corners = [(d[i], d[i + 1]) for i in range(1, 9, 2)]
        ccw = [(-dx, -dy), (dx, -dy), (dx, dy), (-dx, dy)]
        if min(radius, dx, dy) > 0 and any(corners == ccw[k:] + ccw[:k] for k in range(4)):
            return "roundrect", 2*(dx+radius), 2*(dy+radius), radius
    raise ValueError(f"unexpected KiCad copper aperture {kind}: {values}")


def check_flash(target: tuple, actual: tuple, label: str) -> None:
    # Gerber prints 6-decimal parameters in mm (1 nm); reconstruction combines three.
    if not target or not actual or target[0] != actual[0] or any(
        abs(t-a) > Decimal("0.000003") for t, a in zip(target[1:], actual[1:])
    ):
        raise ValueError(f"{label}: expected {target} aperture, got {actual}")


def drill_hits(path: Path) -> Counter:
    drill_text = path.read_text(encoding="utf-8-sig")
    if "METRIC" not in drill_text or "G90" not in drill_text:
        raise ValueError("expected absolute metric Excellon drill")
    tools, found, tool = {}, Counter(), ""
    for line in drill_text.splitlines():
        if match := re.fullmatch(r"T(\d+)C([\d.]+)", line):
            tools[match[1]] = Decimal(match[2]) * 1000
        elif match := re.fullmatch(r"T(\d+)", line):
            tool = match[1]
        elif match := re.fullmatch(r"X(-?[\d.]+)Y(-?[\d.]+)", line):
            found[Decimal(match[1])*1000, -Decimal(match[2])*1000, tools[tool]] += 1
        elif line.startswith(("X", "Y")):
            raise ValueError(f"unsupported drill coordinate: {line}")
    return found


def verify_do41_drill(board: Path, folder: Path) -> None:
    """Check KiCad's actual tooling output at D1 pad centers, not the PCB token."""
    targets = [part for part in board.read_text(encoding="utf-8-sig").split('\n\t(footprint "')[1:]
               if part.startswith('D_DO-41_SOD81_P10.16mm_Horizontal"') and '(property "Reference" "D1"' in part]
    if len(targets) != 1 or '(property "Value" "1N4007"' not in targets[0]:
        raise ValueError("expected the 1N4007 DO-41 at D1")
    origin = re.search(r'\(at ([-.\d]+) ([-.\d]+)\)', targets[0])
    if not origin:
        raise ValueError("missing D1 location")
    x, y = map(Decimal, origin.groups())
    drill_file = folder / f"{board.stem}.drl"
    if drill_file.stat().st_mtime_ns < board.stat().st_mtime_ns:
        raise ValueError("stale 1N4007 drill output")
    centers = {(x*1000, y*1000), ((x+Decimal("10.16"))*1000, y*1000)}
    expected = Counter({(px, py, 1100): 1 for px, py in centers})
    actual = Counter({key: count for key, count in drill_hits(drill_file).items() if key[:2] in centers})
    if actual != expected:
        raise ValueError(f"1N4007 DO-41 Excellon: expected {expected}, found {actual}")


def verify_plots(folder: Path, stem: str, flashes: Counter, holes: Counter,
                 traces: dict, pad_shapes: dict, back_flashes: Counter | None = None) -> None:
    found = drill_hits(folder / f"{stem}.drl")
    if found != holes:
        raise ValueError(f"Excellon holes: missing {holes-found}, extra {found-holes}")

    for face, ext in (("F", "gtl"), ("B", "gbl")):
        plot = (folder / f"{stem}-{face}_Cu.{ext}").read_text(encoding="utf-8-sig")
        if "%FSLAX46Y46*%" not in plot or "%MOMM*%" not in plot:
            raise ValueError(f"{face}.Cu: expected KiCad 10 absolute 4.6 mm Gerber")
        shapes, seen, lines = {}, Counter(), Counter()
        macro = "%AMRoundRect*" in plot
        ref = pin = net = aperture = ""
        cursor = None
        for line in plot.splitlines():
            if match := re.fullmatch(r"%ADD(\d+)([A-Za-z]+),([+\dX.-]+)\*%", line):
                code, kind, values = match.groups()
                if code in shapes or (kind == "RoundRect" and not macro):
                    raise ValueError(f"{face}.Cu: ambiguous aperture {line}")
                shapes[code] = aperture_shape(kind, values)
            elif line.startswith(("%ADD", "%LPC", "%LM", "%LR", "%LS", "%SR", "G02", "G03")):
                raise ValueError(f"{face}.Cu: unsupported shape or transform: {line}")
            elif match := re.fullmatch(r"%TO\.P,([^,]+),([^,*]+)(?:,.*)?\*%", line):
                ref, pin = match.groups()
            elif match := re.fullmatch(r"%TO\.N,([^*]+)\*%", line):
                net = match[1]
            elif line == "%TD*%":
                ref = pin = net = ""
            elif match := re.fullmatch(r"D(\d+)\*", line):
                aperture = match[1]
            elif match := re.fullmatch(r"X(-?\d+)Y(-?\d+)D0([123])\*", line):
                x, y = Decimal(match[1])/1000, -Decimal(match[2])/1000
                if match[3] == "3":
                    check_flash(pad_shapes.get((ref, pin)), shapes.get(aperture), f"{face}.Cu {ref}.{pin}")
                    seen[ref, pin, net, x, y] += 1
                elif match[3] == "1":
                    if cursor is None:
                        raise ValueError(f"{face}.Cu: drawing without a start point")
                    if aperture not in shapes or shapes[aperture][0] != "circle":
                        raise ValueError(f"{face}.Cu: expected a circular trace aperture")
                    lines[net, cursor[0], cursor[1], x, y, shapes[aperture][1]*1000] += 1
                cursor = x, y
            elif line.startswith(("X", "Y")):
                raise ValueError(f"unsupported Gerber coordinate: {line}")
        expected = back_flashes if face == "B" and back_flashes is not None else flashes
        if seen != expected or lines != traces[face]:
            raise ValueError(f"{face}.Cu: missing pads {expected-seen}, extra {seen-expected}; "
                             f"missing tracks {traces[face]-lines}, extra {lines-traces[face]}")


def verify_sot23_plots(folder: Path, stem: str, kicad_cli: Path) -> bool:
    """Check the actual G-S-D plots in micrometres, including differential layer coverage."""
    front, back, holes = Counter(), Counter(), Counter()
    traces, shapes = {"F": Counter(), "B": Counter()}, {}
    # Baseline if only the CLI is installed. If present, compare directly to
    # the library expressed in its *original* axes before checking the plots.
    sites = {"1": (0, 0), "2": (1900, 0), "3": (950, -1875)}
    roots = [kicad_cli.resolve().parents[1] / "share/kicad/footprints"]
    if os.environ.get("KICAD10_FOOTPRINT_DIR"):
        roots.insert(0, Path(os.environ["KICAD10_FOOTPRINT_DIR"]))
    catalog = next((p / "Package_TO_SOT_SMD.pretty" / "SOT-23.kicad_mod" for p in roots
                    if (p / "Package_TO_SOT_SMD.pretty").is_dir()), None)
    if catalog is not None:
        text = catalog.read_text(encoding="utf-8-sig")
        pads = re.findall(r'\(pad "(\d+)" smd roundrect\s+\(at ([-.\d]+) ([-.\d]+)\)\s+'
                          r'\(size ([.\d]+) ([.\d]+)\)\s+\(layers ([^)]+)\)\s+'
                          r'\(roundrect_rratio ([.\d]+)\)', text)
        if len(pads) != 3 or sorted(p[0] for p in pads) != list(sites):
            raise ValueError("SOT-23: expected exactly three roundrect pads in the KiCad library")
        xy = {}
        for pin, x, y, w, h, layers, r in pads:
            if (Decimal(w), Decimal(h), Decimal(r)) != (Decimal("1.475"), Decimal(".6"), Decimal(".25")) or (
                set(layers.split()) != {'"F.Cu"', '"F.Paste"', '"F.Mask"'}
            ):
                raise ValueError(f"SOT-23 pad {pin}: unexpected size, corner ratio or side")
            xy[pin] = Decimal(x)*1000, Decimal(y)*1000
        ox, oy = xy["1"]
        if {pin: (y-oy, ox-x) for pin, (x, y) in xy.items()} != sites:
            raise ValueError("SOT-23 manual and installed pad frames differ")
    for pin, role in (("1", "G"), ("2", "S"), ("3", "D")):
        dx, dy = sites[pin]
        for ref, y in (("Q1", 10000), ("Q2", 38000)):
            front[ref, pin, "A_"+role, 15000+dx, y+dy] += 1
            shapes[ref, pin] = "roundrect", Decimal(".60"), Decimal("1.475"), Decimal(".15")
        traces["F"]["A_"+role, 15000+dx, 10000+dy, 15000+dx, 38000+dy, 300] += 1
        for ref, x in (("Q3", 34000), ("Q4", 66000)):
            front[ref, pin, "B_"+role, x-dy, 12000+dx] += 1
            shapes[ref, pin] = "roundrect", Decimal("1.475"), Decimal(".60"), Decimal(".15")
        traces["F"]["B_"+role, 34000-dy, 12000+dx, 66000-dy, 12000+dx, 300] += 1
    for pin, net, y in (("1", "CROSS", 38000), ("2", "BACK", 40540)):
        for ref, x in (("R1", 5000), ("R2", 28000)):
            front[ref, pin, net, x, y] += 1
            back[ref, pin, net, x, y] += 1
            holes[x, y, 850] += 1
            shapes[ref, pin] = (("roundrect", Decimal("1.6"), Decimal("1.6"), Decimal(".4"))
                                if pin == "1" else ("circle", Decimal("1.6"), Decimal("1.6"), 0))
        traces["B"][net, 5000, y, 28000, y, 300] += 1
    verify_plots(folder, stem, front, holes, traces, shapes, back)
    return catalog is not None


def pad_frame(name: str, x: Decimal, y: Decimal) -> tuple:
    """Orient KiCad's library axes along this fixture's +X pad order."""
    if "3296W" in name:
        return -x, -y
    if "3386P" in name:
        return -y, x
    if "PinHeader_1x02" in name:
        return y, -x
    return x, y


def library_courtyard(text: str, name: str) -> tuple:
    """Independent F.CrtYd centreline geometry for the 18 library patterns only.
    Represent each keepout as an axis-aligned box, point or line plus a radius.
    Derived directly from library files, independent of editor constants.
    """
    blocks = []
    for raw in text.split("\n\t(fp_")[1:]:
        block = raw.split("\n\t)", 1)[0]
        if '(layer "F.CrtYd")' not in block:
            continue
        points = {k: pad_frame(name, Decimal(x), Decimal(y)) for k, x, y in re.findall(
            r"\((start|center|mid|end) ([-.\d]+) ([-.\d]+)\)", block)}
        blocks.append((block.split()[0], points))
    kinds = Counter(kind for kind, _ in blocks)
    if kinds == {"circle": 1}:
        circle = blocks[0][1]
        x, y = circle["center"]
        a, b = circle["end"]
        radius = ((x-a)**2 + (y-b)**2).sqrt()
        if radius > 0:
            return x, y, x, y, radius
    if kinds == {"rect": 1}:
        rect = blocks[0][1]
        (x1, y1), (x2, y2) = rect["start"], rect["end"]
        if x1 != x2 and y1 != y2:
            return min(x1, x2), min(y1, y2), max(x1, x2), max(y1, y2), 0
    if kinds in ({"line": 4}, {"line": 2, "arc": 2}):
        # TO-92 rectangle in segments, or HC49 horizontal stadium.
        points = [p[key] for _, p in blocks for key in ("start", "end")]
        xs, ys = zip(*points)
        a, b, c, d = min(xs), min(ys), max(xs), max(ys)
        corners = [(a,b), (c,b), (c,d), (a,d)]
        if a < c and b < d and Counter(points) == Counter(corners*2):
            edges = {(frozenset((p["start"], p["end"])), kind) for kind, p in blocks}
            side = "arc" if kinds["arc"] else "line"
            expected = {(frozenset((corners[i-1], corners[i])), "line" if i % 2 else side)
                        for i in range(4)}
            if edges == expected and side == "line":
                return a, b, c, d, 0
            if edges == expected:
                y, r = (b+d)/2, (d-b)/2
                midpoints = {p["start"][0]: p["mid"] for kind, p in blocks if kind == "arc"}
                if midpoints == {a: (a-r, y), c: (c+r, y)}:
                    return a, y, c, y, r
    raise ValueError(f"{name}: unsupported or open KiCad F.CrtYd geometry")


def courtyard_gaps(placed: dict) -> dict:
    """Signed mm, positive for separation; independent of electrical DRC."""
    gaps, previous = {}, {}
    for ref, (x0, y0, (a, b, c, d, r)) in placed.items():
        l, t, right, bottom = x0+a, y0+b, x0+c, y0+d
        gaps[ref, "Edge.Cuts"] = min(l, t, 80-right, 50-bottom) - r
        for other, (x1, y1, x2, y2, radius) in previous.items():
            dx, dy = max(l-x2, x1-right), max(t-y2, y1-bottom)
            gap = max(dx, dy)
            if gap > 0:
                gap = (max(dx, 0)**2 + max(dy, 0)**2).sqrt()
            gaps[other, ref] = gap - r - radius
        previous[ref] = l, t, right, bottom, r
    return gaps


def verify_fixture_courtyards(placed: dict) -> None:
    gaps = courtyard_gaps(placed)
    closest = min(gaps, key=gaps.get)
    if len(placed) != 18 or min(gaps.values()) < Decimal("0.5"):
        raise ValueError(f"fixture F.CrtYd gap at {closest}: {gaps[closest]} mm, expected ≥ 0.5")
    # Negative control: restore the previous row spacing in memory. These three
    # mechanical interferences were real even though KiCad's electrical DRC passed.
    old = {}
    for i, (ref, (x, _, shape)) in enumerate(placed.items()):
        old[ref] = (x, 5+16*(i//6)+7*(i % 2), shape)
    collisions = {pair: gap for pair, gap in courtyard_gaps(old).items() if gap < 0}
    if set(collisions) != {("C1", "C2"), ("C1", "Edge.Cuts"), ("RV1", "RV2")}:
        raise ValueError(f"previous fixture must reproduce the three F.CrtYd interferences: {collisions}")
    print(f"    ok   independent F.CrtYd: 18 patterns, minimum {gaps[closest]} mm at {closest}")
    print("    ok   old placement rejected: " +
          ", ".join(f"{a}/{b} {gap:.3f} mm" for (a,b),gap in collisions.items()))


def read_editor_profiles(board: Path) -> dict:
    """Test-only snapshot emitted from PcbPart, not from the exported carrier."""
    path = board.with_suffix(".courtyards.tsv")
    if path.stat().st_mtime_ns < board.stat().st_mtime_ns:
        raise ValueError(f"stale editor profiles: {path}")
    result = {}
    for row in path.read_text(encoding="utf-8").splitlines():
        ref, name, *values = row.split("\t")
        if not ref or ref in result or len(values) != 5:
            raise ValueError(f"invalid or repeated editor profile: {row!r}")
        shape = tuple(Decimal(n) for n in values)
        if not all(n.is_finite() for n in shape):
            raise ValueError(f"{ref}: non-finite editor profile")
        result[ref] = name, shape
    if len(result) != 18:
        raise ValueError("expected exactly 18 editor profiles")
    return result


def check_radial_profile(ref: str, model: str, pads: dict, shape: tuple) -> None:
    """Compare nominal packages, not the synthetic values of the Gerber fixture.
    Panasonic FR, straight leads, pp. 1 and 4, EEUFR1C102 / EEUFR1C680:
    https://industrial.panasonic.com/cdbs/www-data/pdf/RDF0000/ABA0000C1259.pdf
    """
    nominal = {"C1": ("EEUFR1C102", 10, 5, "0.6", "0.4"),
               "C2": ("EEUFR1C680", 5, 2, "0.5", "0.3")}
    code, diameter, pitch, lead, play = nominal[ref]
    cx = Decimal(pitch) / 2
    if (pads["1"][:2] != (0, 0) or pads["2"][:2] != (pitch, 0) or
            any(p[4] - Decimal(lead) != Decimal(play) for p in pads.values()) or
            shape != (cx, 0, cx, 0, (diameter + Decimal(".5")) / 2)):
        raise ValueError(f"{ref}: wrong nominal pitch, lead clearance or diameter for {code}")
    # Confirm actual fabrication outline, not the dimensions in the library name.
    circles, hmarks, vmarks = [], [], []
    for raw in model.split("\n\t(fp_")[1:]:
        block = raw.split("\n\t)", 1)[0]
        if '(layer "F.Fab")' not in block:
            continue
        pts = {k: (Decimal(x), Decimal(y)) for k, x, y in re.findall(
            r"\((start|center|end) ([-.\d]+) ([-.\d]+)\)", block)}
        if block.startswith("circle"):
            x, y = pts["end"]
            circles.append((pts["center"], 4 * ((x-cx)**2 + y**2)))
        if block.startswith("line"):
            (x1, y1), (x2, y2) = sorted((pts["start"], pts["end"]))
            if x1 == x2:
                vmarks.append((x1, y1, y2))
            if y1 == y2:
                hmarks.append((y1, x1, x2))
    plus = [(x, y) for y, x1, x2 in hmarks for x, y1, y2 in vmarks
            if x1 < x < x2 and y1 < y < y2]
    if circles != [((cx, 0), diameter**2)] or len(plus) != 1 or plus[0][0] >= cx:
        raise ValueError(f"{ref}: expected nominal {code} F.Fab circle and + nearest pad 1")


def verify_profile_fixture(board: Path, folder: Path, kicad_cli: Path) -> int:
    """Cross-check pad geometry against installed KiCad footprints, not the exporter.
    Only the 18 simple THT patterns of 13_manual_library are supported here.
    """
    candidates = [kicad_cli.resolve().parents[1] / "share/kicad/footprints"]
    if os.environ.get("KICAD10_FOOTPRINT_DIR"):
        candidates.insert(0, Path(os.environ["KICAD10_FOOTPRINT_DIR"]))
    library = next((p for p in candidates if (p / "Resistor_THT.pretty").is_dir()), None)
    pad_re = re.compile(
        r'\(pad "(\d+)" thru_hole (circle|rect|oval|roundrect)\s+\(at ([-.\d]+) ([-.\d]+)\)'
        r'\s+\(size ([.\d]+) ([.\d]+)\)\s+\(drill ([.\d]+)\)')

    def pads(text: str, source: str = "") -> dict:
        result = {}
        for block in text.split('(pad "')[1:]:
            match = pad_re.match('(pad "' + block)
            if not match or match[1] in result:
                raise ValueError(f"{source}: invalid or repeated THT pad")
            pin, shape = match[1], match[2]
            x, y, w, h, drill = (Decimal(value) for value in match.groups()[2:])
            x, y = pad_frame(source, x, y)
            ratio = re.search(r'\(roundrect_rratio ([.\d]+)\)', block)
            if bool(ratio) != (shape == "roundrect"):
                raise ValueError(f"{source} pad {pin}: incorrect radius field")
            result[pin] = x, y, w, h, drill, shape, Decimal(ratio[1]) if ratio else None
        return result

    flashes, holes, traces = Counter(), Counter(), {"F": Counter(), "B": Counter()}
    seen, networks, pad_shapes, placed = set(), {}, {}, {}
    editor = read_editor_profiles(board) if library is not None else {}
    text = board.read_text(encoding="utf-8-sig")
    for index, body in enumerate(text.split('\n\t(footprint "')[1:]):
        name = re.search(r'\(descr "Educational THT carrier; verify package: ([\w.-]+):([\w.-]+)"\)', body)
        at = re.search(r'\(at ([.\d]+) ([.\d]+)\)', body)
        ref = re.search(r'\(property "Reference" "([^"]+)"', body)
        if not name or not at or not ref or name[2] in seen or not body.startswith(name[2]+'"'):
            raise ValueError("expected one labeled instance of each THT package")
        seen.add(name[2])
        pattern = pads(body)
        if library is not None:
            path = library / (name[1]+".pretty") / (name[2]+".kicad_mod")
            model = path.read_text(encoding="utf-8-sig")
            expected = pads(model, name[2])
            shape = library_courtyard(model, name[2])
            if editor.pop(ref[1], None) != (name[1]+":"+name[2], shape):
                raise ValueError(f"{ref[1]}: editor mounting profile differs from {path}: expected {shape}")
            if ref[1] in ("C1", "C2"):
                check_radial_profile(ref[1], model, expected, shape)
            placed[ref[1]] = Decimal(at[1]), Decimal(at[2]), shape
            if pattern != expected:
                raise ValueError(f"{ref[1]}: pad geometry differs from {path}: {pattern!r} vs {expected!r}")
        if len(pattern) != (2 if index < 14 else 3):
            raise ValueError(f"{ref[1]}: unexpected pin count")
        pair, bottom = divmod(index, 2)
        x0, y0 = 6+25*(pair % 3), 6+15*(pair // 3)+Decimal("8.5")*bottom
        if (Decimal(at[1]), Decimal(at[2])) != (x0, y0):
            raise ValueError(f"{ref[1]}: footprint anchor moved")
        for pin, (px, py, w, h, drill, kind, ratio) in pattern.items():
            pad_shapes[ref[1], pin] = kind, w, h, (ratio or 0)*min(w, h)
            net = re.search(r'\(pad "' + pin + r'" [^\n]*\(net \d+ "([^"]+)"\)', body)
            if not net:
                raise ValueError(f"{ref[1]}.{pin}: missing net")
            x, y = (x0+px)*1000, (y0+py)*1000
            holes[x, y, drill*1000] += 1
            flashes[ref[1], pin, net[1], x, y] += 1
            if not bottom:
                if net[1] in networks:
                    raise ValueError(f"joined distinct networks: {net[1]}")
                networks[net[1]] = pair, pin, x, y
            else:
                contact = networks.get(net[1])
                if not contact or contact[:2] != (pair, pin):
                    raise ValueError(f"{ref[1]}.{pin}: pin order/connection mismatch")
                traces["F"][net[1], contact[2], contact[3], x, y, 300] += 1
    if (len(seen), len(flashes), len(holes), len(networks), len(traces["F"])) != (18, 40, 40, 20, 20):
        raise ValueError("expected 18 THT packages, 40 pads and 20 separate routes")
    verify_plots(folder, board.stem, flashes, holes, traces, pad_shapes)
    if library is not None:
        verify_fixture_courtyards(placed)
        print("    ok   18 editor F.CrtYd profiles; both radial F.Fab diameters, + marks and nominal FR lead pitches")
    return len(seen) if library is not None else 0


def find_kicad_cli(explicit: str | None) -> Path:
    if explicit:
        p = Path(explicit)
        if p.is_file():
            return p
    if DEFAULT_KICAD_CLI.is_file():
        return DEFAULT_KICAD_CLI
    found = shutil.which("kicad-cli")
    if found:
        return Path(found)
    raise FileNotFoundError(
        f"kicad-cli.exe not found at {DEFAULT_KICAD_CLI} or on PATH."
    )


def find_test_exe(explicit: str | None, out_dir: Path | None) -> Path | None:
    if explicit:
        p = Path(explicit)
        return p if p.is_file() else None
    candidates = [
        DEFAULT_SCRATCH_DIR / "kicad_exporter_tests.exe",
        Path(__file__).resolve().parent.parent / "build" / "kicad_exporter_tests.exe",
        Path(__file__).resolve().parent.parent / "build" / "Release" / "kicad_exporter_tests.exe",
    ]
    if out_dir:
        candidates.insert(0, out_dir / "kicad_exporter_tests.exe")
    for c in candidates:
        if c.is_file():
            return c
    return None


def run_cmd(args: list[str]) -> subprocess.CompletedProcess[str]:
    return subprocess.run(
        args,
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
        timeout=60,
    )


def verify_schematic(kicad_cli: Path, sch_path: Path, svg_dir: Path, erc_dir: Path) -> tuple[bool, list[str]]:
    errors: list[str] = []
    stem = sch_path.stem

    # 1. KiCad CLI SVG Export
    case_svg_dir = svg_dir / stem
    case_svg_dir.mkdir(parents=True, exist_ok=True)
    svg_cmd = [str(kicad_cli), "sch", "export", "svg", str(sch_path), "-o", str(case_svg_dir)]
    res_svg = run_cmd(svg_cmd)
    if res_svg.returncode != 0:
        errors.append(
            f"sch export svg failed (exit={res_svg.returncode}): {res_svg.stderr.strip() or res_svg.stdout.strip()}"
        )
    else:
        svgs = list(case_svg_dir.glob("*.svg"))
        if not svgs:
            errors.append(f"sch export svg produced no .svg file in {case_svg_dir}")
        else:
            svg_file = svgs[0]
            sz = svg_file.stat().st_size
            if sz <= 1024:
                errors.append(f"exported SVG too small ({sz} bytes <= 1024): {svg_file}")
            else:
                # Validate well-formed XML SVG and verify KiCad rendered expected designators/values
                try:
                    svg_text = svg_file.read_text(encoding="utf-8", errors="replace")
                    root = ET.fromstring(svg_text)
                    if not root.tag.lower().endswith("svg"):
                        errors.append(f"exported SVG root tag unexpected: {root.tag}")
                    else:
                        rendered_texts = {
                            (el.text or "").strip()
                            for el in root.iter()
                            if el.tag.lower().endswith("text") and (el.text or "").strip()
                        }
                        for expected_tok in EXPECTED_KICAD_SVG_TEXTS.get(stem, []):
                            if expected_tok not in rendered_texts and expected_tok not in svg_text:
                                errors.append(
                                    f"KiCad exported SVG missing rendered label '{expected_tok}'"
                                )
                except ET.ParseError as exc:
                    errors.append(f"exported SVG XML parse error: {exc}")
                print(f"    ok   kicad-cli svg export -> {svg_file.name} ({sz} bytes)")

    # 2. KiCad CLI ERC Check (--severity-error --format json)
    erc_json = erc_dir / f"{stem}_erc.json"
    erc_cmd = [
        str(kicad_cli),
        "sch",
        "erc",
        "--severity-error",
        "--format",
        "json",
        "--output",
        str(erc_json),
        str(sch_path),
    ]
    res_erc = run_cmd(erc_cmd)
    if res_erc.returncode != 0:
        errors.append(
            f"sch erc failed (exit={res_erc.returncode}): {res_erc.stderr.strip() or res_erc.stdout.strip()}"
        )
    elif not erc_json.is_file():
        errors.append(f"sch erc did not write JSON report: {erc_json}")
    else:
        try:
            report = json.loads(erc_json.read_text(encoding="utf-8"))
        except json.JSONDecodeError as exc:
            errors.append(f"ERC JSON report invalid: {exc}")
            report = {}

        if report:
            sheets = report.get("sheets", [])
            err_violations: list[dict] = []
            for sheet in sheets:
                for v in sheet.get("violations", []):
                    if v.get("severity") == "error":
                        err_violations.append(v)
            if err_violations:
                summary = "; ".join(
                    f"{v.get('type')}: {v.get('description')}" for v in err_violations[:5]
                )
                errors.append(f"ERC reported {len(err_violations)} error(s): {summary}")
            else:
                print(
                    f"    ok   kicad-cli sch erc  -> 0 errors "
                    f"(kicad={report.get('kicad_version', '?')}, sheets={len(sheets)})"
                )

    # 3. Also verify matching C++ live SVG exists and parses as valid XML
    live_svg = sch_path.with_name(f"{stem}_live.svg")
    if live_svg.is_file():
        live_sz = live_svg.stat().st_size
        try:
            root = ET.fromstring(live_svg.read_text(encoding="utf-8"))
            if not root.tag.lower().endswith("svg"):
                errors.append(f"live SVG root tag unexpected: {root.tag}")
            elif root.attrib.get("viewBox") != "0 0 960 560":
                errors.append(f"live SVG viewBox mismatch: {root.attrib.get('viewBox')}")
            else:
                print(f"    ok   C++ live 2D svg    -> {live_svg.name} ({live_sz} bytes, viewBox=0 0 960 560)")
        except ET.ParseError as exc:
            errors.append(f"live SVG XML parse error: {exc}")

    return (len(errors) == 0), errors


def main() -> int:
    parser = argparse.ArgumentParser(description="Verify generated KiCad 10 schematics with kicad-cli.")
    parser.add_argument("--kicad-cli", default=None, help="Path to kicad-cli.exe")
    parser.add_argument("--exe", default=None, help="Path to kicad_exporter_tests.exe")
    parser.add_argument("--dir", default=None, help="Directory containing (or to generate) .kicad_sch files")
    args = parser.parse_args()

    kicad_cli = find_kicad_cli(args.kicad_cli)
    ver_res = run_cmd([str(kicad_cli), "--version"])
    if ver_res.returncode != 0:
        print(f"FAIL: kicad-cli --version failed (exit={ver_res.returncode})", file=sys.stderr)
        return 1
    print(f"KiCad CLI: {kicad_cli} (version {ver_res.stdout.strip()})")

    work_dir = Path(args.dir) if args.dir else (DEFAULT_SCRATCH_DIR / "kicad_test_out")
    work_dir.mkdir(parents=True, exist_ok=True)

    # Run C++ test generator if available (or if no .kicad_sch files exist yet)
    exe_path = find_test_exe(args.exe, work_dir.parent)
    if exe_path is not None:
        print(f"Running C++ exporter tests: {exe_path} --out-dir {work_dir}")
        gen_res = run_cmd([str(exe_path), "--out-dir", str(work_dir)])
        print(gen_res.stdout.rstrip())
        if gen_res.returncode != 0:
            print(gen_res.stderr.rstrip(), file=sys.stderr)
            print(f"FAIL: kicad_exporter_tests.exe exited with {gen_res.returncode}", file=sys.stderr)
            return 1

    sch_files = sorted(work_dir.glob("*.kicad_sch"))
    if not sch_files:
        print(f"FAIL: No .kicad_sch files found in {work_dir}", file=sys.stderr)
        return 1

    found_stems = {p.stem for p in sch_files}
    missing = [c for c in EXPECTED_CASES if c not in found_stems]
    if missing:
        print(f"FAIL: Missing expected schematic fixtures: {missing}", file=sys.stderr)
        return 1

    svg_dir = work_dir / "kicad_cli_svgs"
    erc_dir = work_dir / "kicad_cli_erc"
    svg_dir.mkdir(parents=True, exist_ok=True)
    erc_dir.mkdir(parents=True, exist_ok=True)

    passed = 0
    failed = 0
    for sch in sch_files:
        print(f"\n[KiCad CLI Verify: {sch.name}]")
        ok, errs = verify_schematic(kicad_cli, sch, svg_dir, erc_dir)
        if ok:
            passed += 1
        else:
            failed += 1
            for e in errs:
                print(f"    FAIL {e}", file=sys.stderr)

    print(f"\nKiCad 10 CLI Verification Summary: {passed}/{len(sch_files)} schematics passed, {failed} failed.")

    # 4. Verify generated .kicad_pcb files (including dense 20+ net stress PCB) with real KiCad 10 DRC + Gerbers/Drill
    pcb_files = sorted(work_dir.glob("*.kicad_pcb"))
    manual_cases = {"10_manual_layout", "11_manual_three_pins", "12_manual_pot", "13_manual_library",
                    "16_manual_sot23"}
    auto_sot23 = "17_auto_sot23"
    do41_case = "09_auto_do41_1n4007_6l"
    if exe_path is not None:
        missing_boards = (manual_cases | {do41_case, auto_sot23}) - {board.stem for board in pcb_files}
        if missing_boards:
            print(f"FAIL: Missing PCB examples: {sorted(missing_boards)}", file=sys.stderr)
            return 1
    pcb_passed = 0
    pcb_failed = 0
    drc_dir = work_dir / "kicad_cli_drc"
    gerb_dir = work_dir / "kicad_cli_gerbers"
    drc_dir.mkdir(parents=True, exist_ok=True)
    gerb_dir.mkdir(parents=True, exist_ok=True)
    for pcb in pcb_files:
        print(f"\n[KiCad CLI PCB Verify: {pcb.name}]")
        errs: list[str] = []
        drc_json = drc_dir / f"{pcb.stem}_drc.json"
        res_drc = run_cmd([
            str(kicad_cli), "pcb", "drc", "--severity-all", "--format", "json",
            "--output", str(drc_json), str(pcb),
        ])
        if res_drc.returncode != 0 or not drc_json.is_file():
            errs.append(f"pcb drc failed (exit={res_drc.returncode}): {res_drc.stderr.strip()}")
        else:
            rep = json.loads(drc_json.read_text(encoding="utf-8"))
            all_v = rep.get("violations", [])
            err_v = [v for v in all_v if v.get("severity") == "error"]
            warn_v = [v for v in all_v if v.get("severity") == "warning"]
            unconn = rep.get("unconnected_items", [])
            if err_v or warn_v or unconn:
                errs.append(f"PCB DRC errors={len(err_v)}, warnings={len(warn_v)}, unconnected={len(unconn)}: {all_v[:3]}")
            else:
                print(f"    ok   kicad-cli pcb drc --severity-all -> 0 errors, 0 warnings, 0 unconnected")

        case_gdir = gerb_dir / pcb.stem
        case_gdir.mkdir(parents=True, exist_ok=True)
        pcb_txt = pcb.read_text(encoding="utf-8", errors="replace")
        is_8layer = '(6 "In6.Cu"' in pcb_txt
        is_6layer = (not is_8layer) and ('(4 "In4.Cu"' in pcb_txt)
        is_4layer = (not is_8layer) and (not is_6layer) and ('(1 "In1.Cu"' in pcb_txt and '(2 "In2.Cu"' in pcb_txt)
        if is_8layer:
            layers_arg = "F.Cu,In1.Cu,In2.Cu,In3.Cu,In4.Cu,In5.Cu,In6.Cu,B.Cu,Edge.Cuts"
            min_files = 10
            expected_layers = 8
        elif is_6layer:
            layers_arg = "F.Cu,In1.Cu,In2.Cu,In3.Cu,In4.Cu,B.Cu,Edge.Cuts"
            min_files = 8
            expected_layers = 6
        elif is_4layer:
            layers_arg = "F.Cu,In1.Cu,In2.Cu,B.Cu,Edge.Cuts"
            min_files = 6
            expected_layers = 4
        else:
            layers_arg = "F.Cu,B.Cu,Edge.Cuts"
            min_files = 4
            expected_layers = 2
        res_g = run_cmd([str(kicad_cli), "pcb", "export", "gerbers", "--layers", layers_arg,
                         "-o", str(case_gdir), str(pcb)])
        res_d = run_cmd([str(kicad_cli), "pcb", "export", "drill", "-o", str(case_gdir) + os.sep, str(pcb)])
        gfiles = list(case_gdir.glob("*"))
        if res_g.returncode != 0 or res_d.returncode != 0 or not list(case_gdir.glob("*.drl")) or len(gfiles) < min_files:
            errs.append(f"PCB gerber/drill export failed (gerb={res_g.returncode}, drill={res_d.returncode}, files={len(gfiles)})")
        else:
            print(f"    ok   kicad-cli gerbers+drill ({layers_arg}) -> {len(gfiles)} files")

        if pcb.stem in {"07_dense_20net_stress", "08_multilayer_4layer_stress", "14_controlled_6layer_90ohm", "15_controlled_8layer_100ohm", do41_case, auto_sot23, *manual_cases}:
            try:
                verify_job_stackup(case_gdir / f"{pcb.stem}-job.gbrjob", expected_layers)
                if pcb.stem == do41_case:
                    verify_do41_drill(pcb, case_gdir)
                    print("    ok   1N4007 DO-41: two 1.10 mm drills, 10.16 mm apart, in the KiCad Excellon")
                if pcb.stem in manual_cases:
                    # An old export left by an earlier run is not evidence.
                    for suffix in ("-job.gbrjob", "-Edge_Cuts.gm1", "-F_Cu.gtl", "-B_Cu.gbl", ".drl"):
                        if (case_gdir / (pcb.stem + suffix)).stat().st_mtime_ns < pcb.stat().st_mtime_ns:
                            raise ValueError(f"stale manufacturing output: {pcb.stem}{suffix}")
                    verify_manual_outline(case_gdir, pcb.stem)
                    print("    ok   80 x 50 mm cut; Cu 2 x 35 µm, FR4 1.51 mm, masks 2 x 10 µm")
                if pcb.stem == "11_manual_three_pins":
                    verify_three_pin_plots(case_gdir, pcb.stem)
                    print("    ok   CBE + DGS: 12 holes, 12 pads on each face, 6 traces with exact nets and widths")
                if pcb.stem == "12_manual_pot":
                    verify_three_pin_plots(case_gdir, pcb.stem)
                    print("    ok   A-W-B: 6 holes, 6 pads on each face, 3 traces including the rotated 3386P wiper")
                if pcb.stem == "16_manual_sot23":
                    library_checked = verify_sot23_plots(case_gdir, pcb.stem, kicad_cli)
                    print("    ok   GSD: 16 front / 4 back pads, 4 drills, 8 traces; SMD shape and rotation")
                    if library_checked:
                        print("    ok   KiCad SOT-23 library matches pad XY, size, side and corner radius")
                    else:
                        print("    SKIP  Installed SOT-23 library not found; checked against fixed baseline")
                if pcb.stem == "13_manual_library":
                    profiles = verify_profile_fixture(pcb, case_gdir, kicad_cli)
                    print("    ok   40 drills, 40 pads per face incl. Gerber shapes, 20 tracks")
                    if profiles:
                        print(f"    ok   {profiles} installed KiCad THT patterns: pad XY, size, shape, radius and drill")
                    else:
                        print("    SKIP  No installed .kicad_mod files; skipped library pad and F.CrtYd checks")
            except (OSError, KeyError, TypeError, ValueError, ArithmeticError) as exc:
                errs.append(f"PCB manufacturing output failed: {exc}")

        if errs:
            pcb_failed += 1
            for e in errs:
                print(f"    FAIL {e}", file=sys.stderr)
        else:
            pcb_passed += 1

    if pcb_files:
        print(f"KiCad 10 PCB DRC Summary: {pcb_passed}/{len(pcb_files)} PCBs passed, {pcb_failed} failed.")
    return 0 if (failed == 0 and pcb_failed == 0) else 1


if __name__ == "__main__":
    sys.exit(main())
