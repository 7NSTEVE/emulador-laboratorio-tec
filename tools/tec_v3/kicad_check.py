"""Differential KiCad pin/label checks on the lab's own synthetic divider.

Build kicad_probe against labengine as indicated in kicad_probe.cpp. Only
generated controls go to kicad-cli. No project or external sheet is loaded.
"""
import argparse
from collections import defaultdict
import hashlib
import json
import math
import os
from pathlib import Path
import re
import subprocess
import tempfile
import xml.etree.ElementTree as ET

from evidence_matrix import dump_new
from tec_circuit import SCHEMA, solve

ROOT = Path(__file__).resolve().parents[2]
PROBE = ROOT / "build" / ("kicad_probe.exe" if os.name == "nt" else "kicad_probe")
KICAD = Path.home() / "AppData/Local/Programs/KiCad/10.0/bin/kicad-cli.exe"
RESOURCES = (ROOT / "Recursos Drive TEC").resolve()


def run(command, *, cwd=None, data=None, expected=0):
    result = subprocess.run(command, cwd=cwd, input=data, capture_output=True, timeout=30)
    if result.returncode != expected:
        raise ValueError(f"fixture tool returned {result.returncode}, expected {expected}")
    return result.stdout


def cases():
    base = run([PROBE, "original"])
    if base.count(b'(label "S6L"') != 2:
        raise ValueError("unexpected native divider layout")
    layouts = {
        "original": base,
        "edited": run([PROBE, "edited"]),
        "global": base.replace(b'(label "S6L"', b'(global_label "S6L" (shape input)'),
        "renamed": base.replace(b'(label "S6L"', b'(label "SPLIT"', 1),
        "reversed": base.replace(b'(at 170.18 45.72 0)', b'(at 170.18 45.72 180)', 1),
        "gap": base.replace(b'(xy 165.1 45.72)', b'(xy 163.83 45.72)'),
        "near_gap": base.replace(b'(xy 165.1 45.72)', b'(xy 165.09 45.72)'),
        "micro_gap": base.replace(b'(xy 165.1 45.72)', b'(xy 165.0995 45.72)')}
    if len(set(layouts.values())) != len(layouts):
        raise ValueError("fixture mutation did not alter the expected token")
    return layouts


def xml_observations(raw):
    if len(raw) > 1024 * 1024 or b"<!DOCTYPE" in raw or b"<!ENTITY" in raw:
        raise ValueError("unexpected XML export")
    root = ET.fromstring(raw)
    values, pins = {}, {}
    for comp in root.findall("./components/comp"):
        ref = comp.attrib["ref"]
        scalar = re.fullmatch(r"(\d+(?:\.\d+)?) (kOhm|V DC)", comp.findtext("value", ""))
        if (not scalar or ref in values or (scalar[2] == "kOhm") != ref.startswith("R")):
            raise ValueError("unexpected fixture component")
        values[ref] = float(scalar[1]) * (1000 if scalar[2] == "kOhm" else 1)
    for net in root.findall("./nets/net"):
        for node in net.findall("node"):
            key = node.attrib["ref"] + "." + node.attrib["pin"]
            if key in pins:
                raise ValueError("ambiguous XML terminal")
            pins[key] = net.attrib["name"]
    if set(values) != {"R1", "R2", "V1"} or set(pins) != {r + "." + n for r in values for n in "12"}:
        raise ValueError("missing or additional KiCad terminals")
    return values, pins


def groups(pins):
    nets = defaultdict(list)
    for key, net in sorted(pins.items()):
        nets[net].append(key)
    return sorted(nets.values())


def compare(case, row, xml):
    values, cli = xml_observations(xml)
    components = row["components"]
    native = {c["id"] + "." + str(i): net for c in components for i, net in enumerate(c["pins"], 1)}
    if (len(components) != 3 or any(c["kind"] != c["id"][0] for c in components)
            or {c["id"]: c["value"] for c in components} != values or set(native) != set(cli)):
        raise ValueError("component, value or pin mismatch")
    if values != {"R1": 1000, "R2": 1000 if case == "edited" else 2000, "V1": 5}:
        raise ValueError("unexpected divider values")
    mid = "S6L" if case == "global" else "/S6L"
    expected = {"V1.1": "/PSU_CH1_POS", "V1.2": "GND", "R1.1": "/PSU_CH1_POS",
                "R1.2": "/SPLIT" if case == "renamed" else mid, "R2.1": mid, "R2.2": "GND"}
    if case == "reversed":
        expected["R2.1"], expected["R2.2"] = expected["R2.2"], expected["R2.1"]
    if case in {"gap", "near_gap", "micro_gap"}:
        if not cli["R2.1"].startswith("unconnected-"):
            raise ValueError("KiCad did not detect the physical gap")
        expected["R2.1"] = cli["R2.1"]
    if expected != cli:
        raise ValueError("the exported netlist no longer represents the declared fixture")
    names = {k: "0" if n == "GND" else n.removeprefix("/") for k, n in cli.items()
             if not n.startswith("unconnected-")}
    if any(native[key] != name for key, name in names.items()):
        raise ValueError("unexpected named net assignment")
    same = groups(native) == groups(cli)
    result = {"sha256": row["sha256"], "version": row["version"], "wires": row["wires"],
              "labels": row["labels"], "native_pins": native, "kicad_pins": cli,
              "nets_native": len(groups(native)), "nets_kicad": len(groups(cli)),
              "incidence_equal": same, "values_si": values}
    if not same:
        if case not in {"near_gap", "micro_gap"} or native["R2.1"] != native["R1.2"]:
            raise ValueError("unexpected pin continuity mismatch")
        result["status"] = "rejected_native_false_connection"
    elif case in {"renamed", "gap", "near_gap", "micro_gap"}:
        result["status"] = "open_control_no_simulation"
    else:
        project = {"schema": SCHEMA, "reference": "0", "components": components,
                   "nets": [{"id": n} for n in sorted(set(native.values()))]}
        dc = solve(project)
        current = 5 / (1000 + values["R2"])
        if (not math.isclose(dc["voltages_V"]["S6L"], current * values["R2"], rel_tol=1e-12)
                or not math.isclose(-dc["source_currents_A"]["V1"], current, rel_tol=1e-12)):
            raise ValueError("analytic divider mismatch")
        result.update(status="verified_divider", neutral_dc=dc)
    return result


def verify(kicad=KICAD, scratch=None):
    exe = Path(kicad).resolve(strict=True)
    if exe.name.lower() not in {"kicad-cli", "kicad-cli.exe"} or exe.is_relative_to(RESOURCES):
        raise ValueError("select the trusted KiCad CLI, not a resource executable")
    if scratch is not None and Path(scratch).resolve().is_relative_to(RESOURCES):
        raise ValueError("keep evidence outside the resource corpus")
    version = run([exe, "--version"]).decode("ascii").strip()
    observations = {}
    with tempfile.TemporaryDirectory(prefix="kicad-control-", dir=scratch) as d:
        work = Path(d).resolve()
        for name, payload in cases().items():
            source = work / (name + ".kicad_sch")
            output = work / (name + ".xml")
            source.write_bytes(payload)
            row = json.loads(run([PROBE, "inspect"], data=source.read_bytes()))
            run([exe, "sch", "export", "netlist", "--format", "kicadxml", "-o",
                 output.name, source.name], cwd=work)
            if source.read_bytes() != payload or row["sha256"] != hashlib.sha256(payload).hexdigest():
                raise ValueError("source changed during comparison")
            observations[name] = compare(name, row, output.read_bytes())
    synthetic_sheet = b'(kicad_sch (version 20250114) (sheet (property "Sheetfile" "child.kicad_sch")))'
    reason = json.loads(run([PROBE, "inspect"], data=synthetic_sheet, expected=1))
    if reason != {"diagnostic": "unsupported_hierarchy"}:
        raise ValueError("sheet was not explicitly rejected")
    return {"schema": "tec.kicad-pin-controls/1", "scope": "synthetic one-sheet R/V divider",
            "oracle": {"name": "kicad-cli sch export netlist", "version": version},
            "probe_sha256": hashlib.sha256(PROBE.read_bytes()).hexdigest(),
            "limitations": ["no_hierarchy", "scope_labels_checked_in_xml_not_preserved_by_native_import",
                            "no_vendor_simulation"],
            "sheet_guard": reason, "cases": observations,
            "equal_incidence": sum(r["incidence_equal"] for r in observations.values()),
            "rejected": [k for k, r in observations.items() if not r["incidence_equal"]]}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--kicad-cli", type=Path, default=KICAD)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    if args.output.exists() or args.output.resolve().is_relative_to(RESOURCES):
        parser.error("choose a new evidence path outside the corpus")
    report = verify(args.kicad_cli, args.output.resolve().parent)
    dump_new(args.output, report)
    print(json.dumps({k: v for k, v in report.items() if k != "cases"}))
    return int(bool(report["rejected"]))


if __name__ == "__main__":
    raise SystemExit(main())
