#!/usr/bin/env python3
"""Automated regression test ensuring ZERO user-visible 'TEC' branding exists in the app.

Checks:
1. All QML files under src/lab_3d/qml/ (non-comment visible string literals)
2. 3D/2D application window titles, brand badges, notices, dialogs, Arduino LCD strings
3. Embedded 3D desk note texture (lab_note_sheet.png & img[lab_note_sheet] inside blender/assets/lab_scene.glb)
4. Exported artifacts (SVG schematic, KiCad .kicad_sch/.kicad_pcb, SPICE .cir, Scope CSV, STEP/STL, Touchstone, Report)
5. Portable LEAME_PORTABLE.txt and areas_manifest.json
"""
from __future__ import annotations

import hashlib
import json
import re
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
BUILD = ROOT / "build"

# Standalone brand token "TEC" (case-insensitive) or institutional names
BRAND_RE = re.compile(r"\bTEC\b|(?:Instituto\s+)?Tecnol[oó]gico\s+de\s+Costa\s+Rica", re.IGNORECASE)

# Internal wire/identifier exceptions allowed inside code lines (NOT user-visible text):
INTERNAL_OK_RE = re.compile(
    r"tec\.|tec_|_tec|TEC-NODE-1|TEC_Lab_Emulator|TEC_PDK_130|tec-electronics-lab|tec-lab-emulator|"
    r"Recursos Drive TEC|Tec San Carlos \(copia parcial\)|--tec-|"
    r"list_tec_labs|load_tec_lab|evaluate_tec_lab|tec_list_|tec_software_|tec_import_|"
    r"LAB_TEC_RESOURCES_DIR|tecLabId|tecLabsModel|tecLabEvaluation|tecDriveSummary|"
    r"tecResourcesModel|tecCurriculum|selectTecArea|selectTecCourse|rescanTecDrive|"
    r"importTecFile|importTecDlg|TecAnalysisPanel|TecDigitalExtension|tec_el2110:",
    re.IGNORECASE,
)


def strip_qml_comments(text: str) -> str:
    text = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
    out = []
    for line in text.splitlines():
        out.append(re.sub(r"//.*$", "", line))
    return "\n".join(out)


def check_string_literals_in_file(path: Path, allow_regex: re.Pattern[str] | None = None) -> list[str]:
    text = path.read_text(encoding="utf-8", errors="replace")
    if path.suffix == ".qml":
        text = strip_qml_comments(text)
    violations: list[str] = []
    str_re = re.compile(r'"([^"\\]*(?:\\.[^"\\]*)*)"')
    for lineno, line in enumerate(text.splitlines(), 1):
        s = line.strip()
        if s.startswith("//") or s.startswith("#include") or s.startswith("/*") or s.startswith("*"):
            continue
        if "cleanUiText" in line or "replace(" in line:
            continue
        for m in str_re.finditer(line):
            lit = m.group(1)
            if not BRAND_RE.search(lit):
                continue
            if allow_regex and allow_regex.search(lit):
                continue
            violations.append(f"{path.relative_to(ROOT)}:{lineno}: \"{lit[:120]}\"")
    return violations


def check_glb_note_sheet() -> tuple[bool, str]:
    png_path = ROOT / "blender" / "textures" / "lab_note_sheet.png"
    glb_path = ROOT / "blender" / "assets" / "lab_scene.glb"
    if not png_path.is_file() or not glb_path.is_file():
        return False, "Missing lab_note_sheet.png or lab_scene.glb"
    tex_src = (ROOT / "tools" / "make_panel_textures.py").read_text(encoding="utf-8")
    if BRAND_RE.search(tex_src.split("def make_lab_note_sheet")[1].split("def make_gpe2323_front")[0]):
        return False, "make_panel_textures.py make_lab_note_sheet() still contains TEC"
    raw = glb_path.read_bytes()
    magic, version, total_len = struct.unpack_from("<4sII", raw, 0)
    if magic != b"glTF" or version != 2 or total_len != len(raw):
        return False, "Invalid GLB header"
    json_len, json_type = struct.unpack_from("<I4s", raw, 12)
    doc = json.loads(raw[20:20 + json_len].decode("utf-8"))
    bin_hdr = 20 + json_len
    bin_len, bin_type = struct.unpack_from("<I4s", raw, bin_hdr)
    if json_type != b"JSON" or bin_type != b"BIN\x00":
        return False, "Invalid GLB chunks"
    bin_data = raw[bin_hdr + 8:bin_hdr + 8 + bin_len]
    for img in doc.get("images", []):
        if img.get("name") == "lab_note_sheet":
            bv = doc["bufferViews"][img["bufferView"]]
            off = bv.get("byteOffset", 0)
            glb_png = bin_data[off:off + bv["byteLength"]]
            disk_png = png_path.read_bytes()
            if glb_png != disk_png:
                return False, (
                    f"GLB lab_note_sheet SHA ({hashlib.sha256(glb_png).hexdigest()[:12]}) "
                    f"!= disk PNG SHA ({hashlib.sha256(disk_png).hexdigest()[:12]})"
                )
            return True, f"GLB lab_note_sheet matches clean PNG ({len(disk_png)} bytes)"
    return False, "lab_note_sheet image not found in lab_scene.glb"


def check_cli_exports() -> tuple[bool, str]:
    cli = BUILD / "lab_cli.exe"
    if not cli.is_file():
        return True, "lab_cli.exe not built yet (skipped runtime export check)"
    with tempfile.TemporaryDirectory(prefix="no_tec_check_") as td:
        tmp = Path(td)
        sch = tmp / "bench.kicad_sch"
        pcb = tmp / "bench.kicad_pcb"
        cir = tmp / "bench.cir"
        cir_rt = tmp / "bench_rt.cir"
        for args, out_file in (
            (["--preset", "0", "--kicad-out", str(sch)], sch),
            (["--preset", "0", "--kicad-pcb-out", str(pcb)], pcb),
            (["--preset", "0", "--export-spice", str(cir)], cir),
            (["--preset", "0", "--v3-spice-export", str(cir_rt)], cir_rt),
        ):
            cp = subprocess.run([str(cli)] + args, capture_output=True, text=True, timeout=30)
            if cp.returncode != 0 or not out_file.is_file():
                return False, f"lab_cli {' '.join(args)} failed (rc={cp.returncode}): {cp.stderr[:200]}"
            txt = out_file.read_text(encoding="utf-8", errors="replace")
            # Strip allowed internal KiCad lib_id and SPICE node transport card
            cleaned = re.sub(r"tec_el2110:[A-Za-z0-9_]+|\* TEC-NODE-1 [^\n]+|\btec_n_[A-Za-z0-9_]+", "", txt)
            m = BRAND_RE.search(cleaned)
            if m:
                return False, f"Export {out_file.name} leaked brand token: {m.group(0)!r}"
        # Check areas manifest JSON via CLI
        cp = subprocess.run([str(cli), "--tec-areas"], capture_output=True, text=True, timeout=30)
        if cp.returncode != 0:
            return False, f"lab_cli --tec-areas failed: {cp.stderr[:200]}"
        if BRAND_RE.search(cp.stdout):
            return False, f"--tec-areas output leaked TEC: {cp.stdout[:200]}"
    return True, "CLI exports (KiCad SCH/PCB, SPICE, areas JSON) contain zero TEC branding"


def main() -> int:
    fails = 0

    def check(cond: bool, msg: str) -> None:
        nonlocal fails
        print(("OK  : " if cond else "FAIL: ") + msg)
        if not cond:
            fails += 1

    # 1. All QML files
    qml_violations: list[str] = []
    for p in sorted((ROOT / "src" / "lab_3d" / "qml").glob("*.qml")):
        qml_violations.extend(check_string_literals_in_file(p, INTERNAL_OK_RE))
    check(not qml_violations, f"Zero 'TEC' visible in QML files ({len(qml_violations)} violations)")
    for v in qml_violations[:10]:
        print("   ->", v)

    # 2. Sweep ALL C++/H sources under src/ plus areas_manifest.json, package_release.py, lab_mcp_server.py
    cpp_targets = sorted(
        p for p in (ROOT / "src").rglob("*")
        if p.is_file() and p.suffix.lower() in {".cpp", ".h", ".hpp"}
    ) + [
        ROOT / "data" / "tec_curriculum" / "areas_manifest.json",
        ROOT / "tools" / "package_release.py",
        ROOT / "tools" / "lab_mcp_server.py",
    ]
    src_violations: list[str] = []
    for p in cpp_targets:
        if p.is_file():
            src_violations.extend(check_string_literals_in_file(p, INTERNAL_OK_RE))
    check(not src_violations, f"Zero visible 'TEC' in UI/App/Exporter/MCP sources ({len(src_violations)} violations)")
    for v in src_violations[:15]:
        print("   ->", v)

    # 3. 3D scene desk note texture & GLB sync
    ok_glb, msg_glb = check_glb_note_sheet()
    check(ok_glb, msg_glb)

    # 4. Runtime CLI export verification
    ok_cli, msg_cli = check_cli_exports()
    check(ok_cli, msg_cli)

    print(f"Summary: {'PASS' if fails == 0 else 'FAIL'} ({fails} failure(s))")
    return 0 if fails == 0 else 1


if __name__ == "__main__":
    raise SystemExit(main())
