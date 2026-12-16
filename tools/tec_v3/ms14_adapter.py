"""MS14 -> anonymous pin graph -> constrained DC projection (no MS14 writing)."""
import argparse
from collections import Counter, defaultdict
import json
import os
from pathlib import Path
import subprocess

from tec_circuit import canonical, SCHEMA

ROOT = Path(__file__).resolve().parents[2]
_NATIVE_NAME = "tec_ms14_native.exe" if os.name == "nt" else "tec_ms14_native"
_DEFAULT_NATIVE = (ROOT / "build" / _NATIVE_NAME) if (ROOT / "build" / _NATIVE_NAME).exists() else (ROOT / _NATIVE_NAME)
NATIVE = Path(os.environ.get("TEC_MS14_NATIVE", _DEFAULT_NATIVE))
GRAPH = "tec.ms14-graph/1"


def _project(g):
    """Validate every direction of the relation, including unsupported components."""
    errors = Counter()
    by_port = {p["id"]: p for p in g["ports"]}
    nodes = {n["sourceId"]: n for n in g["rawNodes"]}
    grouped = defaultdict(list)
    port_owners = Counter()
    pin_edges, node_edges = Counter(), Counter()
    for n in g["rawNodes"]:
        grouped[n["id"]].append(n["sourceId"])
        node_edges.update((port, n["sourceId"]) for port in n["portIds"])
    for pin in g["ports"]:
        pin_edges.update((pin["id"], node) for node in pin["nodeIds"])
    if pin_edges != node_edges:
        errors["nonreciprocal_edges"] += sum((pin_edges-node_edges).values()) + sum((node_edges-pin_edges).values())
    errors["duplicate_edges"] += sum(n-1 for n in node_edges.values() if n > 1)
    components = []
    rail_sources = {}
    adjacency = defaultdict(set)
    for c in g["records"]:
        cid, k, val = c["sourceId"], c["kind"], c["valueSI"]
        pins = []
        for port_id in c["portIds"]:
            port_owners[port_id] += 1
            port = by_port.get(port_id)
            if not port or port["owner"] != cid:
                errors["unresolved_port"] += 1
                pins.append(None)
                continue
            choices = port["nodeIds"]
            if len(choices) != 1 or choices[0] not in nodes:
                errors["ambiguous_or_open"] += 1
                pins.append(None)
                continue
            pins.append(nodes[choices[0]]["id"])
        c["pinNets"] = pins
        if k not in ("R", "V", "GND"):
            errors["outside_dc_subset"] += 1
            continue
        if not c["mappedNative"] or len(pins) != (2 if k == "R" else 1) or None in pins:
            errors["invalid_part"] += 1
            continue
        if k == "GND":
            if pins != ["0"]:
                errors["bad_ground"] += 1
            continue
        if k == "V":
            net = pins[0]
            if net in rail_sources:
                if rail_sources[net] != val:
                    errors["conflicting_rail"] += 1
                continue  # multiple identical rail symbols represent one supply
            rail_sources[net] = val
            pins = [net, "0"]
        if val is None or pins[0] == pins[1]:
            errors["invalid_part"] += 1
            continue
        adjacency[pins[0]].add(pins[1])
        adjacency[pins[1]].add(pins[0])
        components.append({"id": k + cid, "kind": k, "value": val, "pins": pins})
    if not g["records"]:
        errors["no_component_records"] += 1
    errors["bad_port_membership"] += sum(port_owners[k] != 1 for k in by_port)
    if not rail_sources:
        errors["no_dc_source"] += 1
    if "0" not in grouped:
        errors["no_ground"] += 1
    queue, reached = ["0"], {"0"}
    while queue:
        for name in adjacency[queue.pop()]:
            if name not in reached:
                reached.add(name)
                queue.append(name)
    errors["unreachable_net"] += len(set(grouped) - reached)
    g.update(schema=GRAPH, reference="0", components=components, readyForDC=False,
             nets=[{"id": key, "sourceIds": ids} for key, ids in sorted(grouped.items())],
             sourceFormat="MS14")
    if not +errors:
        try:
            canonical({**g, "schema": SCHEMA})
        except ValueError:
            errors["outside_solver_limits"] += 1
        else:
            g.update(schema=SCHEMA, readyForDC=True)
    g["diagnostics"] = dict(+errors)
    return g


def load_ms14(path):
    """Return graph; only documents with readyForDC=true have a DC schema."""
    file = Path(path).resolve(strict=True)
    if not file.is_file() or file.suffix.lower() != ".ms14" or file.stat().st_size > 64 * 1024**2:
        raise ValueError("invalid MS14 input")
    if not NATIVE.is_file():
        raise RuntimeError("compile CMake target tec_ms14_native in the canonical checkout")
    proc = subprocess.run([str(NATIVE), str(file)], capture_output=True, timeout=45,
                          creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
    if proc.returncode:
        raise ValueError("invalid MS14 input")
    return _project(json.loads(proc.stdout))


def main():
    args = argparse.ArgumentParser()
    args.add_argument("input", type=Path)
    ns = args.parse_args()
    try:
        print(json.dumps(load_ms14(ns.input), allow_nan=False, separators=(",", ":")))
        return 0
    except (ValueError, OSError, RuntimeError, subprocess.TimeoutExpired):
        print('{"ok":false,"error":"ms14_input_or_reader_unavailable"}')
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
