"""Read-only audit of CD4013 paths in the explicit Proteus CDB7/DSN graph.

No label equivalence, hidden power, startup bit, external model execution or
whole-project simulation is assumed. A cut check validates an isolated truth
function over *all* boundary values; those are not acquired signal samples.
"""
import argparse
from collections import Counter, defaultdict
from itertools import product
import json
from pathlib import Path
from xml.etree import ElementTree
from zipfile import BadZipFile

import circuit_interchange as ci
from cobertura_v3 import selected
import proteus_sequential as ps


REFERENCES = {"4013": ps.REFERENCE, "74LS08": "https://www.ti.com/lit/ds/symlink/sn74ls08.pdf",
              "74LS193_pin_directions_only": "https://www.ti.com/lit/ds/symlink/sn74ls193.pdf"}
AND_PADS = {("1", "2", "3"), ("4", "5", "6"), ("9", "10", "8"), ("12", "13", "11")}
FF_PADS = {("5", "1", "3", "2", "4", "6"), ("9", "13", "11", "12", "10", "8")}
COUNTER_PADS = dict(zip(("D0", "Q0", "D1", "Q1", "D2", "Q2", "D3", "Q3",
                         "UP", "TCU", "DN", "TCD", "PL", "MR", "VCC", "GND"),
                        "15 3 1 2 10 6 9 7 5 12 4 13 11 14 16 8".split()))


def _roles(model, pads):
    if model == "4013" and set(pads) == ps.PINS:
        return ["D", "CLK", "R", "S"], ["Q", "$Q$"], "state"
    if model == "74LS193" and pads == COUNTER_PADS:
        return ["D0", "D1", "D2", "D3", "UP", "DN", "PL", "MR"], [
            "Q0", "Q1", "Q2", "Q3", "TCU", "TCD"], "direction_only"
    profile = ci._profile(model, set(pads))
    if not profile:
        return [], [], "opaque"
    op, inputs, output = profile
    return inputs, [output] if output else [], {"DRIVE": "source", "PROBE": "probe"}.get(op, "gate")


def _index(graph):
    """Check pin names, pads, slots, pointers and reverse links before reporting."""
    dsn = graph["sections"]["dsn"]
    cdb = graph["sections"]["cdb"]
    groups = dsn["explicit_groups"]
    net_table, pin_table, devices = {}, {}, {}
    reverse, by_wire, by_label = {}, {}, defaultdict(set)
    pointer_back = {}
    for net, group in groups.items():
        net_table[net] = {"wires": group["wires"], "inputs": [], "outputs": [], "unknown": []}
        for wire in group["wires"]:
            ci.require(wire not in by_wire and str(wire) in dsn["wires"], "inconsistent wire")
            by_wire[wire] = net
            for terminal in dsn["wires"][str(wire)]["terminals"]:
                address = (str(terminal["instance"]), terminal["slot"])
                ci.require(address not in pointer_back, "duplicate physical terminal")
                pointer_back[address] = wire
        for term in group["terminals"]:
            key = (str(term["instance"]), term["slot"])
            ci.require(key not in reverse, "duplicate terminal")
            reverse[key] = (net, term["pin"], term["pad"])
        for label in group["labels"]:
            by_label[label].add(net)
    ci.require(sum(len(ids) ** 2 for ids in by_label.values()) <= 250000,
               "label candidate fanout too large")
    for net, group in groups.items():
        # Candidate IDs only. A repeated label is not a graph edge.
        matches = set().union(*(by_label[label] for label in group["labels"])) - {net}
        net_table[net]["same_label_unmerged"] = sorted(matches)
    ci.require(len(by_wire) == len(dsn["wires"]), "missing explicit wire")
    for key, instance in cdb["instances"].items():
        ds = dsn["instances"][key]
        model = ds["model"]
        pads = {pin["name"]: pin["pad"] for pin in instance["pins"]}
        incoming, outgoing, scope = _roles(model, pads)
        devices[key] = {"model": model, "scope": scope, "inputs": incoming, "outputs": outgoing,
                        "cdb_offset": instance["cdb_offset"], "dsn_offset": ds["dsn_offset"]}
        if model == "4013" and scope == "state":
            devices[key]["pads_verified"] = tuple(pads[p] for p in ("D", "Q", "CLK", "$Q$", "R", "S")) in FF_PADS
        elif model == "74LS08" and scope == "gate":
            devices[key]["pads_verified"] = tuple(pads[p] for p in ("A", "B", "Y")) in AND_PADS
        ci.require(len(ds["pin_wires"]) == len(instance["pins"]), "pin count mismatch")
        for slot, row in enumerate(instance["pins"]):
            wire = ds["pin_wires"][slot]
            pin, pad = row["name"], row["pad"]
            endpoint = key + "." + pin
            net = by_wire[wire] if wire else None
            ci.require(graph["pin_map"][key]["nets"][pin] == net, "mapping mismatch")
            ci.require(pointer_back.pop((key, slot), 0) == wire, "wire pointer mismatch")
            back = reverse.pop((key, slot), None)
            ci.require(back == ((net, pin, pad) if wire else None), "terminal mismatch")
            pin_table[endpoint] = {"slot": slot, "pad": pad, "wire": wire or None, "net": net}
            if net is not None:
                role = "inputs" if pin in incoming else "outputs" if pin in outgoing else "unknown"
                net_table[net][role].append(endpoint)
    ci.require(not pointer_back and not reverse and len(pin_table) == cdb["pin_count"], "incomplete terminal coverage")
    for record in net_table.values():
        for role in ("inputs", "outputs", "unknown"):
            record[role].sort()
    return devices, pin_table, net_table


def _fanin(sink, devices, pins, nets):
    """Directed graph slice, stopped at state boundaries and unsupported drivers."""
    pending, seen, edges = [sink], set(), []
    while pending:
        endpoint = pending.pop()
        if endpoint in seen:
            continue
        seen.add(endpoint)
        net = pins[endpoint]["net"]
        edge = {"to": endpoint, "net": net}
        edges.append(edge)
        if net is None:
            edge["status"] = "no_wire_pointer"
            continue
        data = nets[net]
        drivers = data["outputs"]
        if data["unknown"] or len(drivers) != 1:
            edge["status"] = ("unknown_direction" if data["unknown"] else
                              "multiple_drivers" if drivers else "no_explicit_driver")
            edge["unknown"] = data["unknown"]
            edge["drivers"] = drivers
            edge["unmerged_matching_outputs"] = [out for other in data["same_label_unmerged"]
                                                  for out in nets[other]["outputs"]]
            continue
        driver = drivers[0]
        key = driver.partition(".")[0]
        device = devices[key]
        edge.update(status=device["scope"], driver=driver)
        if device["scope"] == "gate":
            pending.extend(key + "." + pin for pin in reversed(device["inputs"]))
    return edges


def _check_and_cut(edges, devices, pin_map):
    """TI SDLS033 p. 1, lifted to X by enumerating the possible binary inputs."""
    if len(edges) != 3 or edges[0]["status"] != "gate":
        return None
    gate = edges[0]["driver"].partition(".")[0]
    if devices[gate]["model"] != "74LS08" or not devices[gate]["pads_verified"]:
        return None
    if not all(e["status"] == "state" and devices[e["driver"].partition(".")[0]]["pads_verified"]
               for e in edges[1:]):
        return None
    boundary = [e["driver"] for e in edges[1:]]
    if len({e["net"] for e in edges}) != 3:
        return None
    cut = {gate: pin_map[gate]}
    for edge in edges[1:]:
        cut[edge["driver"]] = {"model": "LOGICSTATE", "nets": {"Q0": edge["net"]}}
    rows = []
    for values in product((0, 1, "X"), repeat=2):
        drive = {name: bit for name, bit in zip(boundary, values) if bit != "X"}
        actual = ci.propagate(cut, drive)["known_nets"].get(edges[0]["net"], "X")
        possibilities = [((0, 1) if v == "X" else (v,)) for v in values]
        outputs = {a & b for a, b in product(*possibilities)}
        expected = outputs.pop() if len(outputs) == 1 else "X"
        ci.require(actual == expected, "74LS08 boundary truth mismatch")
        rows.append({"inputs": list(values), "result": actual, "expected": expected})
    return {"scope": "exhaustive_cut_values_not_observations", "gate": gate,
            "inputs": boundary, "sink": edges[0]["to"], "rows": rows}


def describe(overlay):
    ci.require(overlay["source"]["format"] == "pdsprj" and not overlay["changes"],
               "audit requires an unedited Proteus source")
    graph = overlay["projection"]
    devices, pins, nets = _index(graph)
    ci.require(sum(d["scope"] == "state" for d in devices.values()) * len(pins) <= 250000,
               "project exceeds bounded path analysis")
    paths, cuts, direct_reset = {}, [], []
    direct_clocks = 0
    for key, dev in devices.items():
        if dev["scope"] != "state":
            continue
        paths[key] = {}
        for pin in ("D", "CLK", "R", "S"):
            edges = _fanin(key + "." + pin, devices, pins, nets)
            paths[key][pin] = edges
            if pin == "D" and dev["pads_verified"]:
                checked = _check_and_cut(edges, devices, graph["pin_map"])
                if checked:
                    cuts.append(checked)
            if pin == "CLK" and edges[0]["status"] == "source":
                direct_clocks += 1
        # Direct R path: use separate single-frame stimuli with no other drives.
        # A free S remains X, so R=1 guarantees /Q=1 but does NOT imply Q=0.
        paths_here = paths[key]
        r = paths_here["R"][0]
        if (r["status"] == "source" and paths_here["CLK"][0]["status"] == "source"
                and paths_here["S"][0]["status"] == "no_wire_pointer" and dev["pads_verified"]):
            src = r["driver"].partition(".")[0]
            rows = []
            for bit in (0, 1, "X"):
                sample = ps.simulate(overlay, [{"t_ns": 0, "drives": {src: bit}}])["trace"][0]
                inputs, outputs = sample["sampled_inputs"][key], sample["settled_outputs"][key]
                ci.require(inputs["S"] == "X" and inputs["R"] == bit, "control path mismatch")
                ci.require(outputs == {"Q": "X", "$Q$": 1 if bit == 1 else "X"},
                           "open set must not resolve reset state")
                rows.append({"drive": bit, "inputs": inputs, "internal_outputs": outputs})
            direct_reset.append({"scope": "isolated_stimuli_not_acquisition", "from": r["driver"],
                                 "to": r["to"], "net": r["net"], "rows": rows})
    floating = sorted(key + "." + pin for key, data in paths.items() for pin in ("S", "R")
                      if data[pin][0]["status"] == "no_wire_pointer")
    counts = {"instances": len(devices), "nets": len(nets), "wires": len(graph["sections"]["dsn"]["wires"]),
              "pins": len(pins), "assigned_pins": sum(p["net"] is not None for p in pins.values()),
              "halves": len(paths), "missing_control_wires": len(floating),
              "direct_clock_inputs": direct_clocks, "and_cuts": len(cuts),
              "checked_cut_rows": sum(len(c["rows"]) for c in cuts), "direct_reset_checks": len(direct_reset)}
    return {"sha256": overlay["source"]["sha256"], "counts": counts, "devices": devices, "pins": pins,
            "nets": nets, "paths": paths, "missing_controls": floating, "and_cuts": cuts,
            "reset_checks": direct_reset}


def audit(root):
    root = Path(root).resolve(strict=True)
    ci.require(root.is_dir(), "expected corpus directory")
    projects, failed = {}, []
    totals = Counter(files=0, unique=0, failed=0)
    for path in selected(root, ".pdsprj"):
        totals["files"] += 1
        try:
            overlay = ci.import_project(path)
            sha = overlay["source"]["sha256"]
            if sha not in projects:
                projects[sha] = describe(overlay)
                totals.update(projects[sha]["counts"])
                totals["unique"] += 1
        except (ValueError, OSError, ElementTree.ParseError, BadZipFile, EOFError) as exc:
            totals["failed"] += 1
            failed.append({"source_id": ci.digest(path.relative_to(root).as_posix().encode())[:16],
                           "error_type": type(exc).__name__})
    return {"schema": "tec.proteus-explicit-paths/1", "references": REFERENCES,
            "limits": ["strict_wire_groups_only", "not_a_complete_simulation", "no_external_tool_parity",
                       "no_power_inference", "no_native_output", "counts_per_unique_sha256"],
            "totals": dict(totals), "projects": projects, "failures": failed}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--corpus", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    report = audit(args.corpus)
    ci.save(report, args.output)
    print(json.dumps(report["totals"], sort_keys=True))
    raise SystemExit(int(bool(report["failures"]) or not report["projects"]))
