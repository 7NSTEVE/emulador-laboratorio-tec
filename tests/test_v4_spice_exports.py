"""Cross-check the six *exported* educational IC decks with ngspice batch mode.

Uses stdin only: no staging deck, saved rawfile, or independent adapter from
MNA elements. 77 means that the ngspice batch executable is not installed.
"""
from __future__ import annotations

import argparse
import json
import math
import os
from pathlib import Path
import re
import shutil
import subprocess


def find_spice() -> str | None:
    configured = os.environ.get("LAB_NGSPICE_CLI")
    if configured:
        return configured
    console = Path(r"D:\DevTools\ngspice\cli\Spice64\bin\ngspice_con.exe")
    if console.is_file():
        return str(console)
    return shutil.which("ngspice_con" if os.name == "nt" else "ngspice")


def operating_point(exe: str, deck: str) -> float:
    # No arbitrary scripts: accept only component statements, generated models
    # and the disclosed DC bias estimate, then append our own analysis block.
    body = deck.removesuffix(".end\n")
    if body == deck or not body.endswith("\n"):
        raise ValueError("export lacks terminal .end")
    for line in body.splitlines():
        statement = line.lstrip().lower()
        if statement.startswith(".") and not statement.startswith((".model ", ".nodeset ")):
            raise ValueError(f"unexpected SPICE directive: {line}")
    commands = ".control\nset numdgt=15\nop\nprint v(out)\nquit\n.endc\n.end\n"
    run = subprocess.run([exe, "-n", "-b"], input=body + commands, capture_output=True,
                         text=True, timeout=30, errors="replace")
    value = re.search(r"(?im)^\s*v\(out\)\s*=\s*([+\-.0-9eE]+)\s*$", run.stdout)
    if run.returncode != 0 or not value:
        raise RuntimeError(f"ngspice rc={run.returncode}: {run.stderr[-350:]} {run.stdout[-350:]}")
    return float(value[1])


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--cli", type=Path, required=True)
    args = parser.parse_args()
    exe = find_spice()
    if not exe:
        print("SKIP: ngspice console unavailable")
        return 77
    print(f"ngspice={exe}")
    failures = 0
    for part in ("CMOS_INV", "TTL_7400", "LM741", "TL081", "NE555", "LM3914"):
        try:
            result = subprocess.run([str(args.cli.resolve()), "--v4-expand-ic", part],
                                    capture_output=True, check=True, timeout=30)
            record = json.loads(result.stdout)
            if not (record["ok"] and record["dcConverged"] and record["spiceComplete"]):
                raise ValueError("incomplete expansion or native DC failed")
            deck = record["spiceNetlist"]
            seeds = re.findall(r"(?im)^\s*\.nodeset[^\r\n]*", deck)
            expected = [".nodeset V(U1_e8)=-11.8"] if part == "TL081" else []
            if seeds != expected:
                raise ValueError(f"unexpected convergence hints: {seeds}")
            native = record["sampleOutputV"]
            spice = operating_point(exe, deck)
            error = abs(native - spice)
            print(f"{part}: MNA={native:.10g} V SPICE={spice:.10g} V delta={error:.6g} V")
            if not math.isfinite(error) or error >= 1e-3:
                raise ValueError("DC error >= 1 mV")
            if seeds:
                # A multi-root fixture: show the uncontrolled baseline too,
                # without requiring different ngspice builds to pick one root.
                unseeded = operating_point(exe, deck.replace(seeds[0] + "\n", ""))
                print(f"TL081: no Q8 estimate (diagnostic only)={unseeded:.10g} V")
        except (KeyError, TypeError, ValueError, OSError, RuntimeError, subprocess.SubprocessError) as exc:
            failures += 1
            print(f"FAIL {part}: {exc}")
    print(f"{6 - failures}/6 exported IC operating points within 1 mV")
    return int(failures != 0)


if __name__ == "__main__":
    raise SystemExit(main())
