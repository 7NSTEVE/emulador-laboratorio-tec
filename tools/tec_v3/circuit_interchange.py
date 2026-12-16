"""Source-bound, editable circuit interchange for the TEC v3 pilot.

This is NOT a native MS14/PDS writer. Retain the immutable original beside the
overlay; verification re-imports the original, reapplies the edits and requires
byte-equivalent canonical JSON. Unknown fields are not interpreted or executed.
"""
import argparse
from collections import Counter, defaultdict, deque
from copy import deepcopy
import hashlib
import json
import math
from pathlib import Path
import subprocess
from xml.etree import ElementTree as ET
import zipfile

from cobertura_v3 import selected
from ms14_adapter import load_ms14, _project
from proteus_v3 import model_references, read_project
from tec_circuit import solve


SCHEMA = "tec.circuit-overlay/1"
MAX_JSON = 64 * 1024**2
MAX_EDITS = 10000


def encoded(document):
    return json.dumps(document, sort_keys=True, allow_nan=False, ensure_ascii=True,
                      separators=(",", ":")).encode("ascii")


def digest(data):
    return hashlib.sha256(data).hexdigest()


def require(cond, reason):
    if not cond:
        raise ValueError(reason)


def _pins(project):
    """Pin-to-net map for the strict DSN graph only. Equal labels never join nets."""
    dsn = project["sections"]["dsn"]
    explicit = {wire: str(group) for group, data in dsn["explicit_groups"].items()
                for wire in data["wires"]}
    result = {}
    for ident, inst in project["sections"]["cdb"]["instances"].items():
        key = str(ident)
        d = dsn["instances"][ident]
        names = [pin["name"] for pin in inst["pins"]]
        require(len(names) == len(d["pin_wires"]), "inconsistent pin observations")
        require(len(set(names)) == len(names), "ambiguous pin names")
        result[key] = {"model": d["model"],
                       "nets": dict(zip(names, [explicit[w] if w else None
                                                 for w in d["pin_wires"]]))}
    return result


def _profile(model, names):
    """Use exact model + exact pin set, never infer logic from output position."""
    if model in ("74LS08", "74LS32") and names == {"A", "B", "Y"}:
        return ("AND" if model == "74LS08" else "OR", ["A", "B"], "Y")
    if model == "NOT" and names == {"D", "Q"}:
        return "NOT", ["D"], "Q"
    if model == "LOGICSTATE" and names == {"Q0"}:
        return "DRIVE", [], "Q0"
    if model in ("LOGICPROBE", "LOGICPROBE (BIG)") and names == {"D0"}:
        return "PROBE", ["D0"], None
    if model == "NOR" and names == {"D0", "D1", "Q"}:
        return "NOR", ["D0", "D1"], "Q"
    if model in ("XOR", "AND", "OR") and names == {"D0", "D1", "Q"}:
        return model, ["D0", "D1"], "Q"
    for op in ("AND", "OR"):
        if model in {op + "_" + str(i) for i in range(2, 9)}:
            ins = ["D" + str(i) for i in range(int(model[-1]))]
            if names == set(ins + ["Q"]):
                return op, ins, "Q"
    return None


def _logic(op, values):
    if op == "AND":
        return 0 if 0 in values else "X" if "X" in values else 1
    if op in ("OR", "NOR"):
        if 1 in values:
            return int(op == "OR")
        return "X" if "X" in values else int(op == "NOR")
    if "X" in values:
        return "X"
    if op == "NOT":
        return 1 - values[0]
    if op == "XOR":
        return values[0] ^ values[1]
    raise ValueError("unknown logic primitive")


def propagate(instances, drives):
    """Conservative combinational transfer, not a complete Proteus simulation.

    Multiple drivers, ambiguous black-box pins, unconnected inputs, and cycles
    without enough forcing inputs remain X. A source can only drive LOGICSTATE.
    """
    gates, probes, black_boxes = {}, {}, {}
    drivers, consumers = defaultdict(list), defaultdict(list)
    possible_drivers = set()
    for key, device in instances.items():
        pins, model = device["nets"], device["model"]
        profile = _profile(model, set(pins))
        if not profile:
            black_boxes[key] = model
            possible_drivers.update(n for n in pins.values() if n is not None)
            continue
        op, inputs, out = profile
        if op == "PROBE":
            probes[key] = pins[inputs[0]]
            continue
        inp = [pins[s] for s in inputs]
        gates[key] = (op, inp, pins[out])
        if pins[out] is not None:
            drivers[pins[out]].append(key)
        for net in inp:
            if net is not None:
                consumers[net].append(key)
    for key, bit in drives.items():
        require(key in gates and gates[key][0] == "DRIVE" and type(bit) is int
                and bit in (0, 1), "invalid logic source")
    unknown_driver = {n for n, ids in drivers.items() if len(ids) != 1} | possible_drivers
    queue = deque(gates)
    state = {}
    while queue:
        key = queue.popleft()
        op, ins, net = gates[key]
        if net is None or net in unknown_driver or net in state:
            continue
        bit = (drives.get(key, "X") if op == "DRIVE"
               else _logic(op, [state.get(n, "X") for n in ins]))
        if bit != "X":
            state[net] = bit
            queue.extend(consumers.get(net, ()))
    return {"scope": "explicit_connectivity_combinational_only", "unknown": "X",
            "unresolved_devices": black_boxes,
            "ambiguous_nets": sorted(unknown_driver),
            "known_nets": state, "gate_count": sum(op != "DRIVE" for op, _, _ in gates.values()),
            "probes": {key: state.get(n, "X") for key, n in probes.items()}}


def _source_document(path, fmt, graph, identity):
    require(digest(path.read_bytes()) == identity, "source changed during import")
    return {"schema": SCHEMA, "source": {"format": fmt, "sha256": identity},
            "projection": graph, "changes": [],
            "limits": ["requires_original", "neutral_only", "no_source_tool_parity"]}


def import_proteus_project(path, *, include_scope=False):
    """Return the immutable projection and, separately, its optional diagnostic scope."""
    path = Path(path)
    parsed = read_project(path, include_scope=include_scope)
    require(not parsed["issues"], "unsupported or incomplete Proteus graph")
    identity = parsed["project_sha256"]
    scope = parsed.pop("design_scope", None)
    pins = _pins(parsed)
    # Normalize integer dictionary keys to strings before serialization.
    graph = json.loads(json.dumps(parsed, allow_nan=False))
    graph["pin_map"] = pins
    graph["model_references"] = model_references(graph)
    return _source_document(path, "pdsprj", graph, identity), scope


def import_project(path, *, derive_view=True):
    """Read the source. Skip even partial solving for structural preflight."""
    path = Path(path)
    fmt = path.suffix.lower().lstrip(".")
    if fmt == "ms14":
        graph = load_ms14(path)
        identity = graph["sha256"]
        graph = {k: graph[k] for k in ("records", "ports", "rawNodes", "xmlBytes")}
        document = _source_document(path, fmt, graph, identity)
    elif fmt == "pdsprj":
        document, _ = import_proteus_project(path)
    else:
        raise ValueError("expected MS14 or PDSPRJ")
    return edit(document, []) if derive_view else document


def edit(project, changes):
    """Apply ordered edits only to an immutable source projection, then rederive."""
    require(project.get("schema") == SCHEMA and isinstance(changes, list), "overlay schema")
    operations = project["changes"] + changes
    require(len(operations) <= MAX_EDITS, "too many changes")
    original = project["projection"]
    fmt = project["source"]["format"]
    aliases, drives = {}, {}
    if fmt == "ms14":
        work = deepcopy(original)
        parts = {c["sourceId"]: c for c in work["records"]}
    elif fmt == "pdsprj":
        parts = deepcopy(original["pin_map"])
    else:
        raise ValueError("unsupported source")
    for op in operations:
        require(isinstance(op, dict) and set(op) == {"id", "field", "value"}, "edit fields")
        key, field, val = op["id"], op["field"], op["value"]
        require(isinstance(key, str) and key in parts, "unknown item")
        if field == "alias":
            require(isinstance(val, str) and val.isprintable() and val.strip()
                    and len(val) <= 128, "alias")
            aliases[key] = val
        elif fmt == "ms14" and field == "valueSI":
            require(parts[key]["kind"] in ("R", "C", "L", "V")
                    and parts[key]["valueSI"] is not None, "not an editable scalar")
            require(type(val) in (int, float) and 0 < val <= 1e15 and math.isfinite(val),
                    "positive finite SI value required")
            parts[key]["valueSI"] = val
        elif fmt == "pdsprj" and field == "drive":
            require(type(val) is int and val in (0, 1), "drive must be 0 or 1")
            drives[key] = val
        elif fmt == "pdsprj" and field == "inputNet":
            require(isinstance(val, list) and len(val) == 2, "expected [pin, net]")
            pin, net = val
            part = parts[key]
            profile = _profile(part["model"], set(part["nets"]))
            require(profile and pin in profile[1] and isinstance(net, str)
                    and net in original["sections"]["dsn"]["explicit_groups"], "not a supported input or net")
            part["nets"][pin] = net
        else:
            raise ValueError("unsupported edit")
    if fmt == "ms14":
        view = _project(work)
        if view["readyForDC"]:
            view["result"] = solve(view)
    else:
        view = {"pin_map": parts, "drives": drives, "logic": propagate(parts, drives),
                "readyForDC": False, "simulation": "PARTIAL_COMBINATIONAL_ONLY"}
    view["aliases"] = aliases
    return {**project, "changes": deepcopy(operations), "view": view}


def _replay(saved, fresh):
    require(saved.get("source") == fresh["source"], "wrong source")
    calculated = edit(fresh, saved["changes"])
    require(encoded(saved) == encoded(calculated), "projection or derived result differs")
    return calculated


def verify(project, source_path):
    return _replay(project, import_project(source_path))


def save(project, dest):
    raw = encoded(project)
    require(len(raw) <= MAX_JSON, "overlay too large")
    with Path(dest).open("xb") as out:
        out.write(raw)


def reload_project(dest, source_path):
    with Path(dest).open("rb") as inp:
        raw = inp.read(MAX_JSON + 1)
    require(len(raw) <= MAX_JSON, "overlay too large")
    saved = json.loads(raw)
    require(isinstance(saved, dict) and encoded(saved) == raw, "not a canonical overlay")
    return verify(saved, source_path)


def trial_changes(document):
    """Use a real scalar or LOGICSTATE when present. Label-only is not simulation."""
    if document["source"]["format"] == "ms14":
        records = document["projection"]["records"]
        for c in records:
            v = c["valueSI"]
            if c["kind"] == "R" and v is not None and 0 < v < 9e14:
                return [{"id": c["sourceId"], "field": "valueSI", "value": v * 1.01}]
        if records:
            return [{"id": records[0]["sourceId"], "field": "alias", "value": "probe_1"}]
        return []
    return [{"id": key, "field": "drive", "value": 1}
            for key, value in document["projection"]["pin_map"].items()
            if value["model"] == "LOGICSTATE"]


def corpus(root):
    """No resource execution or on-disk copies. Re-import and replay each neutral stream."""
    root = Path(root).resolve(strict=True)
    require(root.is_dir(), "expected a corpus directory")
    report = {"schema": "tec.circuit-coverage/1", "roundtrip": "neutral_json_only",
              "source_preservation": "external_original_sha256", "source_tool_parity": "not_verified",
              "formats": {}, "rows": []}
    for fmt in ("ms14", "pdsprj"):
        totals = Counter(files=0, imported=0, edited=0, neutral_roundtrips=0, full_dc_ready=0, failed=0)
        for path in selected(root, "." + fmt):
            totals["files"] += 1
            item = {"source_id": digest(path.relative_to(root).as_posix().encode())[:16],
                    "format": fmt}
            try:
                original = import_project(path)
                item["sha256"] = original["source"]["sha256"]
                changes = trial_changes(original)
                revision = edit(original, changes)
                raw = encoded(revision)
                require(len(raw) <= MAX_JSON, "overlay too large")
                restored = verify(json.loads(raw), path)
                require(raw == encoded(restored), "overlay replay mismatch")
                view = restored["view"]
                item["roundtrip_sha256"] = digest(raw)
                item["edited_field"] = changes[0]["field"] if changes else None
                item["readyForDC"] = view["readyForDC"]
                if fmt == "ms14":
                    item["records"] = len(view["records"])
                    item["diagnostics"] = view["diagnostics"]
                    totals["records"] += item["records"]
                else:
                    item["records"] = len(view["pin_map"])
                    item["logic_gate_count"] = view["logic"]["gate_count"]
                    item["logic_drive_count"] = len(view["drives"])
                    item["known_nets"] = len(view["logic"]["known_nets"])
                    item["unresolved_devices"] = len(view["logic"]["unresolved_devices"])
                    item["model_references"] = len(restored["projection"]["model_references"])
                    for key in ("records", "logic_gate_count", "logic_drive_count", "known_nets",
                                "unresolved_devices", "model_references"):
                        totals[key] += item[key]
                totals["imported"] += int(bool(item["records"]))
                totals["edited"] += int(bool(changes))
                totals["neutral_roundtrips"] += 1
                totals["full_dc_ready"] += int(view["readyForDC"])
                if changes:
                    totals["edit_" + changes[0]["field"]] += 1
            except (OSError, ValueError, RuntimeError, ET.ParseError, zipfile.BadZipFile,
                    subprocess.SubprocessError, EOFError) as exc:
                totals["failed"] += 1
                item["error_type"] = type(exc).__name__
            report["rows"].append(item)
        report["formats"][fmt] = dict(totals)
    return report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    choice = parser.add_mutually_exclusive_group(required=True)
    choice.add_argument("--corpus", type=Path)
    choice.add_argument("--source", type=Path)
    parser.add_argument("--resume", type=Path, help="verify a neutral revision against --source")
    parser.add_argument("--change", action="append", default=[], metavar="JSON",
                        help='e.g. {"id":"2","field":"valueSI","value":1000}')
    parser.add_argument("--output", type=Path, help="write a new file, never overwrite")
    args = parser.parse_args()
    if args.corpus:
        if args.resume or args.change:
            parser.error("use --source for project edits")
        result = corpus(args.corpus)
        if args.output:
            save(result, args.output)
        print(json.dumps(result["formats"], sort_keys=True))
        return int(any(row["failed"] for row in result["formats"].values())
                   or not result["rows"])
    project = (reload_project(args.resume, args.source) if args.resume
               else import_project(args.source))
    if args.change and not args.output:
        parser.error("editing requires --output")
    project = edit(project, [json.loads(c) for c in args.change])
    if args.output:
        save(project, args.output)
        project = reload_project(args.output, args.source)
    print(json.dumps({"source": project["source"], "change_count": len(project["changes"]),
                      "readyForDC": project["view"]["readyForDC"],
                      "roundtrip": "neutral_only" if args.output or args.resume else "not_requested"}))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
