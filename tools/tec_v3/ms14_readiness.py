"""Explain MS14 DC readiness without solving disconnected or lossy projections.

The native bridge exposes pin incidences, not model libraries.  A native
mapping flag is not evidence of an exact model or a valid DC reduction.
"""
import argparse
from collections import Counter, defaultdict
import hashlib
import json
import math
from pathlib import Path
import subprocess

from cobertura_v3 import selected
from evidence_matrix import dump_new
from ms14_adapter import load_ms14, NATIVE, ROOT
from tec_circuit import edit_value, SCHEMA, solve

ARITY = {"R": 2, "V": 1, "GND": 1}
DEVICE_KINDS = {*ARITY, "C", "D", "L", "logic", "opaque"}
FIXTURE = ROOT / "tests" / "tec_v3" / "fixtures" / "ms14_divider.ms14"


def islands(nets, edges):
    """Connectivity of accepted R/V edges, *not* the source circuit."""
    adjacency = defaultdict(set)
    for left, right in edges:
        adjacency[left].add(right)
        adjacency[right].add(left)
    unseen = set(nets)
    isolated = sum(not adjacency[node] for node in nets if node != "0")
    groups = reached = 0
    while unseen:
        stack = [unseen.pop()]
        size = 0
        has_reference = False
        while stack:
            node = stack.pop()
            size += 1
            has_reference |= node == "0"
            for other in adjacency[node]:
                if other in unseen:
                    unseen.remove(other)
                    stack.append(other)
        if has_reference:
            reached = size
        else:
            groups += 1
    return {"nets": len(nets), "unreferenced_nets": len(nets) - reached,
            "unreferenced_groups": groups, "isolated_nonreference_nets": isolated}


def assess(graph):
    """Recheck reciprocal pins, aliasing, device models and actual R/V coverage."""
    records, raw, ports = graph["records"], graph["rawNodes"], graph["ports"]
    nodes = {n["sourceId"]: n["id"] for n in raw}
    components = {c["sourceId"]: c for c in records}
    by_port = {p["id"]: p for p in ports}
    nets = set(nodes.values())
    faults, pins, models = Counter(), Counter(), Counter()
    kinds, open_by_device, opaque_by_arity = Counter(), Counter(), Counter()
    if len(nodes) != len(raw) or len(by_port) != len(ports) or len(components) != len(records):
        pins["duplicate_identifier"] += 1
    forward = Counter((p["id"], n) for p in ports for n in p["nodeIds"])
    reverse = Counter((p, n["sourceId"]) for n in raw for p in n["portIds"])
    if forward != reverse:
        pins["nonreciprocal"] += sum((forward - reverse).values()) + sum((reverse - forward).values())
    pins["repeated_edge"] += sum(v - 1 for v in forward.values())
    owners = Counter(p for c in records for p in c["portIds"])
    pins["bad_membership"] += sum(owners[p] != 1 for p in by_port)
    resolved = {}
    for pin in ports:
        targets = pin["nodeIds"]
        owner = components.get(pin["owner"])
        if not targets:
            pins["open"] += 1
            kind = owner["kind"] if owner else "unknown"
            open_by_device[kind if kind in DEVICE_KINDS else "unknown"] += 1
        elif len(targets) != 1:
            pins["multiple_targets"] += 1
        elif targets[0] not in nodes:
            pins["missing_node"] += 1
        elif forward[pin["id"], targets[0]] == reverse[pin["id"], targets[0]] == 1:
            resolved[pin["id"]] = nodes[targets[0]]
    rails, expected, edges = {}, Counter(), []
    for c in records:
        k = c["kind"] if c["kind"] in DEVICE_KINDS else "opaque"
        kinds[k] += 1
        if not c["mappedNative"]:
            models["native_unmapped"] += 1
        actual = []
        for p in c["portIds"]:
            if p not in by_port or by_port[p]["owner"] != c["sourceId"]:
                pins["missing_or_wrong_owner"] += 1
                actual.append(None)
            else:
                actual.append(resolved.get(p))
        if actual != c["pinNets"]:
            pins["inconsistent_projection"] += 1
        if k not in ARITY:
            if k == "opaque":
                opaque_by_arity[str(len(actual))] += 1
                if c["mappedNative"]:
                    models["opaque_despite_native_mapping"] += 1
            continue
        if not c["mappedNative"]:
            models["rv_ground_unmapped"] += 1
        if len(actual) != ARITY[k]:
            pins["wrong_terminal_count"] += 1
            continue
        if None in actual:
            pins["rv_ground_incomplete_records"] += 1
            continue
        if k == "GND":
            if actual != ["0"]:
                faults["misplaced_ground"] += 1
            continue
        value = c["valueSI"]
        if type(value) not in (float, int) or not 0 < value <= 1e15 or not math.isfinite(value):
            models["invalid_scalar"] += 1
            continue
        if k == "V":
            actual.append("0")
        left, right = actual
        if left == right:
            pins["shorted_device"] += 1
            continue
        if k == "V" and left in rails:
            if rails[left] != value:
                faults["conflicting_rail"] += 1
            continue
        if not c["mappedNative"]:
            continue
        if k == "V":
            rails[left] = value
        expected[k + c["sourceId"], k, value, left, right] += 1
        edges.append((left, right))
    projected = Counter((c["id"], c["kind"], c["value"], *c["pins"]) for c in graph["components"])
    if expected != projected:
        faults["inconsistent_components"] += 1
    if (graph["reference"] != "0" or len(graph["nets"]) != len(nets)
            or {n["id"] for n in graph["nets"]} != nets):
        faults["inconsistent_nets"] += 1
    topology = islands(nets, edges)
    topology.update(distinct_valid_rails=len(rails), accepted_rv_edges=len(edges))
    if not records:
        faults["no_records"] += 1
    if kinds["opaque"]:
        faults["opaque_devices"] += kinds["opaque"]
    for k in ("C", "L", "D", "logic"):
        if kinds[k]:
            faults["outside_rv_" + k] += kinds[k]
    if +pins:
        faults["pin_issues"] += 1
    if models["rv_ground_unmapped"] or models["invalid_scalar"]:
        faults["unusable_rv_ground_model"] += 1
    if "0" not in nets:
        faults["no_reference_net"] += 1
    if not rails:
        faults["no_accepted_source"] += 1
    if topology["unreferenced_groups"]:
        faults["fragmented_rv_projection"] += 1
    admitted = graph["readyForDC"] is True and graph["schema"] == SCHEMA and not graph["diagnostics"]
    if not admitted and not faults:
        faults["adapter_rejected"] += 1
    result = {"records": len(records), "ports": len(ports), "kinds": dict(kinds),
              "open_by_device": dict(open_by_device), "opaque_by_arity": dict(opaque_by_arity),
              "models": dict(models), "pins": dict(+pins), "topology": topology,
              "adapter_admitted": admitted, "blockers": dict(faults), "solved": False}
    if admitted and not faults:
        try:
            solution = solve(graph)
            if not all(math.isfinite(v) for table in solution.values() for v in table.values()):
                raise ValueError("nonfinite")
        except (ValueError, ArithmeticError):
            result["blockers"]["solver_rejected"] = 1
        else:
            result["solved"] = True
    return result


def positive_control():
    """Immutable DCL fixture, then a neutral edit checked against Ohm's law."""
    circuit = load_ms14(FIXTURE)
    if not assess(circuit)["solved"]:
        raise ValueError("MS14 positive control rejected")
    checks = []
    for resistance in (2000, 1000):
        model = circuit if resistance == 2000 else edit_value(circuit, "R2", resistance)
        actual = solve(model)
        voltage, current = actual["voltages_V"]["N102"], -actual["source_currents_A"]["V3"]
        expect = 5 / (1000 + resistance)
        if (not math.isclose(voltage, expect * resistance, rel_tol=1e-12)
                or not math.isclose(current, expect, rel_tol=1e-12)):
            raise ValueError("divider oracle mismatch")
        checks.append({"r2_ohm": resistance, "out_V": voltage, "delivered_A": current})
    if hashlib.sha256(FIXTURE.read_bytes()).hexdigest() != circuit["sha256"]:
        raise ValueError("control changed")
    return {"scope": "synthetic_5V_1k_divider_neutral_edit_only", "sha256": circuit["sha256"],
            "oracle": "Ohm series divider", "rtol": 1e-12, "checks": checks}


def analyze(root):
    root = Path(root).resolve(strict=True)
    if not root.is_dir() or NATIVE.resolve().is_relative_to(root):
        raise ValueError("expected corpus directory separate from the native reader")
    if not NATIVE.is_file():
        raise RuntimeError("missing native bridge")
    control = positive_control()
    counts = Counter(files=0, failed=0, records=0, ports=0, adapter_admitted=0, solved=0, blocked=0)
    rows, blocked = [], Counter()
    aggregates = {key: Counter() for key in ("kinds", "open_by_device", "opaque_by_arity",
                                            "models", "pins", "topology")}
    for path in selected(root, ".ms14"):
        ident = hashlib.sha256(path.relative_to(root).as_posix().encode()).hexdigest()[:16]
        counts["files"] += 1
        try:
            graph = load_ms14(path)
            if hashlib.sha256(path.read_bytes()).hexdigest() != graph["sha256"]:
                raise ValueError("source changed")
            row = assess(graph)
            row.update(id=ident, sha256=graph["sha256"])
        except (OSError, RuntimeError, ValueError, subprocess.TimeoutExpired) as exc:
            counts["failed"] += 1
            rows.append({"id": ident, "error": type(exc).__name__})
            continue
        for key in ("records", "ports", "adapter_admitted", "solved"):
            counts[key] += int(row[key])
        counts["blocked"] += bool(row["blockers"])
        blocked.update(row["blockers"].keys())
        for key, counter in aggregates.items():
            counter.update(row[key])
        rows.append(row)
    return {"schema": "tec.ms14-readiness/1", "scope": "anonymous strict R/V DC projection",
            "limits": ["overlapping_blockers", "open_ports_may_be_intentional",
                       "islands_of_rv_projection_only", "no_library_or_model_parity"],
            "reader_sha256": hashlib.sha256(NATIVE.read_bytes()).hexdigest(),
            "positive_control": control, "totals": counts, "blocked_files_by_reason": blocked,
            "observations": aggregates, "files": rows}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    root = args.root.resolve(strict=True)
    if args.output.resolve().is_relative_to(root) or args.output.exists():
        parser.error("choose a new report outside the corpus")
    data = analyze(root)
    dump_new(args.output, data)
    print(json.dumps({k: v for k, v in data.items() if k != "files"}, sort_keys=True))
    return int(not data["totals"]["files"] or data["totals"]["failed"] > 0)


if __name__ == "__main__":
    raise SystemExit(main())
