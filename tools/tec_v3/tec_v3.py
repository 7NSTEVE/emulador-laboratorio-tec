"""Pilot command line for the neutral circuit and measured Multisim projection."""
import argparse
import json
import math
from pathlib import Path
import re
import subprocess
import tempfile

from tec_circuit import SCHEMA, canonical, divider_fixture, edit_value, load, save, solve


def spice_check(project, probe, executable):
    row = canonical(project)
    mapping = {row["reference"]: "0"}
    mapping.update({n["id"]: "n" + str(i) for i, n in enumerate(row["nets"], 1)
                    if n["id"] != row["reference"]})
    if probe not in mapping or mapping[probe] == "0":
        raise ValueError("oracle probe must name a nonreference net")
    lines = ["TEC v3 generated DC oracle"]
    for i, part in enumerate(row["components"], 1):
        pos, neg = (mapping[x] for x in part["pins"])
        name = part["kind"] + str(i)
        prefix = "DC " if part["kind"] == "V" else ""
        lines.append(f'{name} {pos} {neg} {prefix}{float(part["value"]):.17g}')
    lines += [".control", "op", f'print v({mapping[probe]})', "quit", ".endc", ".end"]
    with tempfile.TemporaryDirectory(prefix="tec-v3-spice-") as folder:
        circuit = Path(folder) / "generated.cir"
        circuit.write_text("\n".join(lines) + "\n", encoding="ascii")
        out = subprocess.run([str(Path(executable).resolve(strict=True)), "-b", str(circuit)],
                             cwd=folder, capture_output=True, text=True, timeout=12)
    pattern = rf'(?mi)^v\({mapping[probe]}\)\s*=\s*([-+\d.eE]+)'
    hit = re.search(pattern, out.stdout)
    if out.returncode or not hit:
        raise ValueError("ngspice did not return the requested OP voltage")
    value = float(hit[1])
    if not math.isfinite(value):
        raise ValueError("ngspice did not return a finite voltage")
    return value


def result(project, component, new_value, probe, output=None, oracle=None):
    original = canonical(project)
    updated = edit_value(original, component, new_value)
    before, after = [solve(p)["voltages_V"][probe] for p in (original, updated)]
    if output:
        save(updated, output)
        reloaded = load(output)
    else:
        with tempfile.TemporaryDirectory(prefix="tec-v3-roundtrip-") as root:
            path = Path(root) / "interchange.tec.json"
            save(updated, path)
            reloaded = load(path)
    measured = solve(reloaded)["voltages_V"][probe]
    if reloaded != updated or measured != after:
        raise ValueError("neutral-format roundtrip mismatch")
    outcome = {"schema": SCHEMA, "roundtrip": "neutral-format-only", "probe": probe,
               "before_V": before, "after_V": after, "reimported_V": measured,
               "edit": {"component": component, "value": new_value}}
    if oracle:
        ref = [spice_check(p, probe, oracle) for p in (original, reloaded)]
        max_abs = max(abs(a - b) for a, b in zip((before, after), ref))
        if max_abs > 1e-5:
            raise ValueError("independent oracle exceeds tolerance")
        outcome["ngspice"] = {"before_V": ref[0], "after_V": ref[1], "abs_error_V": max_abs}
    return outcome


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", choices=("divider", "multisim"))
    parser.add_argument("input", nargs="?")
    parser.add_argument("--edit", default="R2")
    parser.add_argument("--value", type=float, default=1000.0)
    parser.add_argument("--probe", default="vout")
    parser.add_argument("--output")
    parser.add_argument("--ngspice", metavar="LOCAL_EXECUTABLE")
    args = parser.parse_args()
    if args.source == "divider":
        if args.input:
            parser.error("divider does not take an input file")
        project = divider_fixture()
    else:
        if not args.input:
            parser.error("multisim requires an .ms14 file")
        from ms14_adapter import load_ms14
        try:
            imported = load_ms14(args.input)
        except (ValueError, OSError, RuntimeError, subprocess.SubprocessError) as e:
            parser.error(str(e))
        if not imported.get("readyForDC"):
            parser.error("source is not fully resolved within the R/V DC subset")
        project = {"schema": SCHEMA, "reference": imported["reference"],
                   "nets": imported["nets"], "components": imported["components"],
                   "origin": {k: v for k, v in imported.items()
                              if k not in {"schema", "reference", "nets", "components"}}}
    try:
        outcome = result(project, args.edit, args.value, args.probe, args.output, args.ngspice)
    except (KeyError, ValueError, OSError, subprocess.SubprocessError) as e:
        parser.error(str(e))
    print(json.dumps(outcome, ensure_ascii=False, sort_keys=True, indent=2))


if __name__ == "__main__":
    main()
