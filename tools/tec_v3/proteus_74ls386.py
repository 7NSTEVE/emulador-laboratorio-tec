"""Opt-in digital SN74LS386 adapter for verified, unedited CDB7/DSN graphs.

TI DL-S 7612118, top view and function table, scanned Texas Instruments TTL
Data Book, PDF page 744. Pin groups 2 and 3 differ from a standard '86.
No DLLs, model files or scripts are loaded. Boundary enumeration checks
logical functions, never the reachability of a machine state.
"""
import argparse
from collections import Counter, defaultdict
from copy import deepcopy
from itertools import product
import json
from pathlib import Path
from xml.etree import ElementTree
from zipfile import BadZipFile

import circuit_interchange as ci
import proteus_paths as paths
from cobertura_v3 import selected


SOURCE = ("https://www.bitsavers.org/components/ti/_dataBooks/"
          "1981_TI_The_TTL_Data_Book_For_Design_Engineers_2ed.pdf#page=744")
# (A, B, Y) by 0-based unit, DIL14. 7=GND and 14=VCC not in gate symbol.
PADS = (("1", "2", "3"), ("5", "6", "4"), ("8", "9", "10"), ("12", "13", "11"))
TABLE = {(0, 0): 0, (0, 1): 1, (1, 0): 1, (1, 1): 0}
MODEL = "74LS386"


def _identify(key, graph, counts):
    cdb, dsn = graph["sections"]["cdb"], graph["sections"]["dsn"]
    inst = cdb["instances"][key]
    part_id, unit = inst["part"], inst["unit_index"]
    part = cdb["parts"].get(str(part_id))
    if not part or (part["model"], part["value"], dsn["instances"][key]["model"]) != (MODEL,) * 3:
        return "model_not_confirmed"
    if not 0 <= unit < 4 or inst["ref"] != part["ref"] + ":" + "ABCD"[unit]:
        return "section_not_confirmed"
    if counts[part_id, unit] != 1:
        return "duplicate_section"
    pads = {pin["name"]: pin["pad"] for pin in inst["pins"]}
    if pads != dict(zip(("A", "B", "Y"), PADS[unit])):
        return "pinout_mismatch"
    if part["package"] != "DIL14":
        return "unverified_package"
    # Only the observed metadata profile is supported. Do not open these refs.
    for tag, value in (("PACKAGE", "DIL14"), ("MODFILE", "74XOR2.MDF"), ("ITFMOD", "TTLLS")):
        if [v for name, v in part["properties"] if name == tag] != [value]:
            return "unverified_" + tag.lower()
    return None


def _bind(doc):
    ci.require(doc["schema"] == ci.SCHEMA and doc["source"]["format"] == "pdsprj"
               and not doc["changes"], "expected unedited Proteus overlay")
    graph = doc["projection"]
    devices, pins, nets = paths._index(graph)
    cdb = graph["sections"]["cdb"]
    counts = Counter((r["part"], r["unit_index"]) for r in cdb["instances"].values())
    mapping = deepcopy(graph["pin_map"])
    recognized, rejected = {}, {}
    for key, dev in devices.items():
        if dev["model"] != MODEL:
            continue
        reason = _identify(key, graph, counts)
        if reason:
            rejected[key] = reason
            continue
        inst = cdb["instances"][key]
        dev.update(scope="gate", inputs=["A", "B"], outputs=["Y"], pads_verified=True)
        links = {}
        for name in ("A", "B", "Y"):
            endpoint = key + "." + name
            links[name] = dict(pins[endpoint])
            net = links[name]["net"]
            if net is not None:
                nets[net]["unknown"].remove(endpoint)
                nets[net]["outputs" if name == "Y" else "inputs"].append(endpoint)
        recognized[key] = {"ref": inst["ref"], "part": inst["part"], "unit_index": inst["unit_index"],
                           "cdb_offset": dev["cdb_offset"], "dsn_offset": dev["dsn_offset"],
                           "pins": links}
        # Translate only the evaluation view. Original names, pads, source
        # hashes and unresolved external model references are not rewritten.
        mapping[key] = {"model": "XOR", "nets": {"D0": links["A"]["net"], "D1": links["B"]["net"],
                                                "Q": links["Y"]["net"]}}
    for candidate in recognized.values():
        for link in candidate["pins"].values():
            net = link["net"]
            if net is not None:
                link.update({k: sorted(nets[net][k]) for k in
                             ("inputs", "outputs", "unknown", "same_label_unmerged")})
    return mapping, devices, pins, nets, recognized, rejected


def evaluate(overlay, drives):
    """Circuit-level combinational propagation with explicit LOGICSTATE stimuli.

    Non-combinational devices remain opaque. Missing sources and explicit X
    are unknown, not a default low. Use ci.reload_project for saved overlays.
    """
    mapping, _, _, _, recognized, rejected = _bind(overlay)
    ci.require(isinstance(drives, dict) and all(
        k in mapping and mapping[k]["model"] == "LOGICSTATE"
        and set(mapping[k]["nets"]) == {"Q0"}
        and (v == "X" or (type(v) is int and v in (0, 1))) for k, v in drives.items()),
        "expected LOGICSTATE stimuli in 0/1/X")
    logic = ci.propagate(mapping, {k: v for k, v in drives.items() if v != "X"})
    return {"source": dict(overlay["source"]), "recognized": recognized, "rejected": rejected, "logic": logic}


def _check(cut, boundaries, outputs):
    """Bounded Cartesian product of independent net levels, not power-on bits.

    boundaries: endpoint -> net; outputs: endpoint -> (net, op, names).
    Lift binary reference functions to X by agreement of all completions.
    """
    ci.require(len(boundaries) <= 6, "cut exceeds enumeration budget")
    graph = dict(cut)
    for endpoint, net in boundaries.items():
        graph[endpoint] = {"model": "LOGICSTATE", "nets": {"Q0": net}}
    rows = []
    for vector in product((0, 1, "X"), repeat=len(boundaries)):
        inputs = dict(zip(boundaries, vector))
        drives = {k: v for k, v in inputs.items() if v != "X"}
        known = ci.propagate(graph, drives)["known_nets"]
        actual, expected = [], []
        for net, op, names in outputs.values():
            choices = [(0, 1) if inputs[k] == "X" else (inputs[k],) for k in names]
            possible = {TABLE[a, b] if op == "XOR" else a & b for a, b in product(*choices)}
            actual.append(known.get(net, "X"))
            expected.append(possible.pop() if len(possible) == 1 else "X")
        ci.require(actual == expected, "reference truth mismatch")
        rows.append({"input": list(vector), "actual": actual, "expected": expected})
    return {"inputs": boundaries, "input_order": list(boundaries), "output_order": list(outputs),
            "outputs": {k: {"net": net, "operation": op, "inputs": names}
                        for k, (net, op, names) in outputs.items()}, "rows": rows}


def _boundary(key, devices, pins, nets):
    gate = devices[key]
    if gate["model"] not in (MODEL, "74LS08") or not gate.get("pads_verified"):
        return None
    output = pins[key + ".Y"]["net"]
    if output is None or nets[output]["unknown"] or nets[output]["outputs"] != [key + ".Y"]:
        return None
    inputs = {}
    for pin in ("A", "B"):
        edge = paths._fanin(key + "." + pin, devices, pins, nets)[0]
        if edge["status"] not in ("source", "state"):
            return None
        driver = edge["driver"]
        if edge["status"] == "state" and not devices[driver.partition(".")[0]]["pads_verified"]:
            return None
        inputs[driver] = edge["net"]
    if len(set(inputs.values()) | {output}) != 3:
        return None
    return inputs, (output, "XOR" if gate["model"] == MODEL else "AND", list(inputs))


def describe(overlay):
    mapping, devices, pins, nets, recognized, rejected = _bind(overlay)
    cuts, grouped = {}, defaultdict(list)
    for key, device in devices.items():
        boundary = _boundary(key, devices, pins, nets)
        if not boundary:
            continue
        inputs, result = boundary
        if key in recognized:
            cuts[key] = _check({key: mapping[key]}, inputs, {key + ".Y": result})
        for endpoint in nets[result[0]]["inputs"]:
            inst, name = endpoint.split(".", 1)
            ff = devices[inst]
            if name != "D" or ff["scope"] != "state" or not ff["pads_verified"]:
                continue
            clk = paths._fanin(inst + ".CLK", devices, pins, nets)[0]
            if clk["status"] == "source":
                grouped[clk["net"]].append((key, endpoint, inputs, result))
    combined = []
    for clk, group in grouped.items():
        if len(group) < 2 or len(group) > 6 or not any(k in cuts for k, *_ in group):
            continue
        gates, boundaries, outputs, floating = {}, {}, {}, []
        for key, endpoint, inputs, result in group:
            gates[key] = mapping[key]
            boundaries.update(inputs)
            outputs[endpoint] = result
            ff = endpoint.partition(".")[0]
            floating.extend(ff + "." + p for p in ("S", "R") if pins[ff + "." + p]["net"] is None)
        if len(boundaries) <= 6:
            combined.append({"clock_net": clk, "open_controls": floating,
                             "scope": "independent_terminal_levels_not_reachable_state_claims",
                             **_check(gates, boundaries, outputs)})
    return {"sha256": overlay["source"]["sha256"], "recognized": recognized, "rejected": rejected,
            "isolated_xor": cuts, "shared_clock_d_cuts": combined}


def audit(root):
    root = Path(root).resolve(strict=True)
    ci.require(root.is_dir(), "expected corpus directory")
    projects, failures = {}, []
    counts = Counter(files=0, unique=0, failed=0, verified_units=0, rejected_units=0,
                     xor_rows=0, shared_clock_rows=0)
    for path in selected(root, ".pdsprj"):
        counts["files"] += 1
        try:
            doc = ci.import_project(path)
            sha = doc["source"]["sha256"]
            if sha in projects:
                continue
            result = projects[sha] = describe(doc)
            counts["unique"] += 1
            counts["verified_units"] += len(result["recognized"])
            counts["rejected_units"] += len(result["rejected"])
            counts["xor_rows"] += sum(len(c["rows"]) for c in result["isolated_xor"].values())
            counts["shared_clock_rows"] += sum(len(c["rows"]) for c in result["shared_clock_d_cuts"])
        except (ValueError, OSError, ElementTree.ParseError, BadZipFile, EOFError) as exc:
            counts["failed"] += 1
            failures.append({"source_id": ci.digest(path.relative_to(root).as_posix().encode())[:16],
                             "error_type": type(exc).__name__})
    return {"schema": "tec.proteus-74ls386/1", "references": {**paths.REFERENCES, MODEL: SOURCE},
            "scope": "Boolean cut validation only; no observed bit values, external models, native write or PDS parity",
            "totals": dict(counts), "projects": projects, "failures": failures}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--corpus", required=True, type=Path)
    parser.add_argument("--output", required=True, type=Path)
    args = parser.parse_args()
    report = audit(args.corpus)
    ci.save(report, args.output)
    print(json.dumps(report["totals"], sort_keys=True))
    raise SystemExit(int(bool(report["failures"]) or not report["projects"]))
