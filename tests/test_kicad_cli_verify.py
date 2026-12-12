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
import shutil
import subprocess
import sys
import xml.etree.ElementTree as ET
from pathlib import Path

DEFAULT_KICAD_CLI = Path(r"C:\Users\nelso\AppData\Local\Programs\KiCad\10.0\bin\kicad-cli.exe")
DEFAULT_SCRATCH_DIR = Path(
    r"C:\Users\nelso\.gemini\antigravity\brain\ede83c0f-ea52-4273-89f8-e16aa1094eeb\scratch\test_kicad_build"
)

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
    return 0 if failed == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
