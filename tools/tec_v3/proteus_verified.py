"""Fail-closed preflight and optional digital subset execution of Proteus files.

Use audit(root) for read-only diagnostics. simulate_verified(path, frames)
reimports the source and rejects incomplete topology *before* any solving.
Only direct pin/wire/junction evidence is accepted. Same-label groups remain
hypotheses, NC is not a logic source, and no vendor program or script is run.
"""
import argparse
from collections import Counter, defaultdict, deque
import json
from pathlib import Path
from xml.etree import ElementTree
from zipfile import BadZipFile

import circuit_interchange as ci
from cobertura_v3 import selected
import proteus_74ls386 as ls
import proteus_sequential as seq
from proteus_v3 import project_scope_summary


LIMITS = ["explicit_junctions_only", "no_implicit_bias_or_reset", "no_analog_or_power_validation",
          "no_external_models", "not_full_pds_or_vendor_equivalence"]

LS193_INPUTS = ("UP", "DOWN", "MR", "LOAD", "P0", "P1", "P2", "P3")
LS193_OUTPUTS = ("Q0", "Q1", "Q2", "Q3", "CO", "BO")


def step_74ls193(state, prev_up, prev_down, *, up, down, mr, load, data):
    """Deterministic 74LS193 4-bit up/down binary counter (TI SDLS074).

    state: integer 0..15. Returns (next_state, q_bits_lsb, co_active_low, bo_active_low).
    """
    q = int(state) & 0xF
    if mr:
        q = 0
    elif not load:
        q = sum(((int(data[i]) & 1) << i) for i in range(4))
    else:
        if prev_up == 0 and up == 1 and down == 1:
            q = (q + 1) & 0xF
        elif prev_down == 0 and down == 1 and up == 1:
            q = (q - 1) & 0xF
    q_bits = [(q >> i) & 1 for i in range(4)]
    co = 0 if (q == 15 and up == 0) else 1
    bo = 0 if (q == 0 and down == 0) else 1
    return q, q_bits, co, bo


class Blocked(ValueError):
    """Contains the complete structural reason list, never a speculative trace."""
    def __init__(self, assessment):
        self.report = assessment
        super().__init__("Incomplete digital topology: " + ", ".join(assessment["blockers"]))


def _cycles(dependencies):
    # Sequential boundaries have no combinational incoming edges.
    waiting = {key: len(values) for key, values in dependencies.items()}
    dependents = defaultdict(list)
    for key, values in dependencies.items():
        for source in values:
            dependents[source].append(key)
    ready = deque(key for key, count in waiting.items() if not count)
    while ready:
        for key in dependents[ready.popleft()]:
            waiting[key] -= 1
            if not waiting[key]:
                ready.append(key)
    return sorted(key for key, count in waiting.items() if count)


def _preflight(path):
    path = Path(path)
    ci.require(path.suffix.lower() == ".pdsprj", "expected a Proteus source")
    doc, coverage = ci.import_proteus_project(path, include_scope=True)
    mapping, devices, pins, nets, recognized, rejected = ls._bind(doc)
    faults = defaultdict(set)
    controls, sources, probes, candidates = {}, {}, [], {}
    dependencies = {key: set() for key, dev in devices.items() if dev["scope"] == "gate"}
    for net, data in nets.items():
        if data["same_label_unmerged"]:
            faults["unconfirmed_label_links"].add(net)
        if len(data["outputs"]) > 1:
            faults["multiple_drivers"].add(net)
        if data["unknown"]:
            faults["unverified_pin_direction"].update(data["unknown"])
    for key, dev in devices.items():
        scope = dev["scope"]
        if dev.get("model") in ("74LS193", "74193") and scope in ("opaque", "direction_only"):
            pin_names = {p.split(".", 1)[1] for p in pins if p.startswith(key + ".")}
            in_pins = [p for p in ("UP", "CPU", "DOWN", "CPD", "MR", "LOAD", "PL_N", "PL", "P0", "P1", "P2", "P3", "D0", "D1", "D2", "D3") if p in pin_names]
            out_pins = [p for p in ("Q0", "Q1", "Q2", "Q3", "CO", "TCU", "BO", "TCD") if p in pin_names]
            if in_pins and out_pins:
                dev["scope"] = scope = "counter_74ls193"
                dev["inputs"] = in_pins
                dev["outputs"] = out_pins
                for pname in in_pins + out_pins:
                    ep = key + "." + pname
                    net = pins[ep]["net"]
                    if net is not None:
                        if ep in nets[net]["unknown"]:
                            nets[net]["unknown"].remove(ep)
                            faults["unverified_pin_direction"].discard(ep)
                        bucket = "outputs" if pname in out_pins else "inputs"
                        if ep not in nets[net][bucket]:
                            nets[net][bucket].append(ep)
        if scope in ("opaque", "direction_only"):
            faults["unsupported_device"].add(key)
        if scope == "probe":
            probes.append(key)
        if scope == "source":
            net = pins[key + ".Q0"]["net"]
            if net is not None:
                sources[key] = net
        if scope == "state":
            controls[key] = {}
        if scope in ("gate", "state"):
            if not any(pins[key + "." + pin]["net"] for pin in dev["outputs"]):
                faults["all_outputs_open"].add(key)
            # Pure logical symbols can omit all pad numbers. Never accept an
            # explicitly conflicting package assignment in a checked profile.
            if dev.get("pads_verified") is False and any(
                    pins[key + "." + p]["pad"] for p in dev["inputs"] + dev["outputs"]):
                faults["package_mismatch"].add(key)
        for pin in dev["inputs"]:
            endpoint = key + "." + pin
            net = pins[endpoint]["net"]
            if net is None:
                kind = "open_4013_control" if scope == "state" and pin in ("R", "S") else "open_input"
                faults[kind].add(endpoint)
                continue
            record = nets[net]
            if not record["outputs"]:
                faults["input_without_explicit_driver"].add(endpoint)
                other = {out for n in record["same_label_unmerged"] for out in nets[n]["outputs"]}
                if other:
                    candidates[endpoint] = {"net": net, "not_connected_to": sorted(other)}
                continue
            if len(record["outputs"]) != 1 or record["unknown"]:
                faults["ambiguous_input"].add(endpoint)
                continue
            source = record["outputs"][0].partition(".")[0]
            if scope == "state" and pin in ("S", "R", "CLK"):
                if devices[source]["scope"] != "source":
                    faults["derived_4013_control"].add(endpoint)
                else:
                    controls[key][pin] = source
            if scope == "gate" and source in dependencies:
                dependencies[key].add(source)
    stalled = _cycles(dependencies)
    if stalled:
        faults["combinational_loop_or_dependent"].update(stalled)
    if not sources:
        faults["no_wired_logicstate"].add("project")
    if not probes:
        faults["no_probe"].add("project")
    blockers = {name: sorted(items) for name, items in sorted(faults.items())}
    explicit = len(nets)
    candidate = len(doc["projection"]["sections"]["dsn"]["candidate_groups_same_label"])
    # 'ready' is the eligibility of the supported root subset, not N6.
    report = {"sha256": doc["source"]["sha256"], "ready": not blockers, "simulated": False,
              **project_scope_summary(coverage),
              "decision": "blocked" if blockers else "eligible_for_explicit_stimuli",
              "blockers": blockers, "clock_and_controls": controls, "wired_sources": sources,
              "probes": sorted(probes), "unmerged_driver_candidates": candidates,
              "explicit_nets": explicit, "candidate_nets_not_used": candidate,
              "verified_xor": sorted(recognized), "rejected_xor": rejected,
              "unsupported_models": {key: devices[key]["model"]
                                     for key in blockers.get("unsupported_device", [])}}
    return report, doc, mapping


def assess(path):
    """No execution, automatic stimulus, cached view or label merge."""
    return _preflight(path)[0]


def _check_frames(report, frames, size):
    ci.require(isinstance(frames, list) and 0 < len(frames) <= 4096 and
               len(frames)*size <= 250000, "invalid frame count or workload")
    previous = -1
    for i, frame in enumerate(frames):
        ci.require(isinstance(frame, dict) and set(frame) == {"t_ns", "drives"}, "frame fields")
        t, drives = frame["t_ns"], frame["drives"]
        ci.require(type(t) is int and previous < t <= 10**15, "increasing integer nanoseconds required")
        ci.require(isinstance(drives, dict) and drives.keys() == report["wired_sources"].keys()
                   and all(type(b) is int and b in (0, 1) for b in drives.values()),
                   "every wired LOGICSTATE needs an explicit 0/1 in each snapshot")
        for control in report["clock_and_controls"].values():
            s, r = drives[control["S"]], drives[control["R"]]
            ci.require(not (s and r), "simultaneous set and reset excluded from verified mode")
            ci.require(i > 0 or s != r, "first frame must initialize every 4013 explicitly")
        previous = t


def simulate_verified(path, frames, *, vdd=5):
    """Run an eligible symbolic logic subset only, never native Proteus/VSM.

    All frames are independent LOGICSTATE snapshots; storage cells retain
    state across frames. Invalid topology raises Blocked before seeing frames.
    """
    report, doc, mapping = _preflight(path)
    if not report["ready"]:
        raise Blocked(report)
    _check_frames(report, frames, len(mapping))
    ci.require(not any(p["model"].startswith("74LS") for p in doc["projection"]["pin_map"].values())
               or vdd == 5, "TTL LS logic supports only the nominal 5 V profile here")
    if report["clock_and_controls"]:
        # This evaluation-only map translates verified 74LS386 sections into
        # XOR primitives. Never persist or pass it off as a source overlay.
        compiled = {**doc, "projection": {**doc["projection"], "pin_map": mapping}}
        run = seq.simulate(compiled, frames, vdd=vdd)
        ci.require(not run["unsupported_4013"] and not run["opaque_devices"] and not run["ambiguous_nets"],
                   "unverified sequential graph")
        trace = run["trace"]
        timing = run["timing"]
    else:
        trace = []
        for frame in frames:
            logic = ci.propagate(mapping, frame["drives"])
            ci.require(not logic["unresolved_devices"] and not logic["ambiguous_nets"],
                       "unverified combinational graph")
            trace.append({"t_ns": frame["t_ns"], "drives": dict(frame["drives"]),
                          "settled_probes": logic["probes"]})
        timing = {"model": "ideal_combinational_no_delays"}
    ci.require(all(set(row["settled_probes"]) == set(report["probes"])
                   and all(bit in (0, 1) for bit in row["settled_probes"].values()) for row in trace),
               "not every probe resolved")
    ci.require(ci.digest(Path(path).read_bytes()) == report["sha256"], "source changed during evaluation")
    return {**report, "schema": "tec.proteus-verified-trace/1", "decision": "digital_subset_evaluated",
            "simulated": True, "limits": LIMITS, "timing": timing, "trace": trace}


def audit(root):
    """Structural eligibility only; real projects receive no artificial frames."""
    root = Path(root).resolve(strict=True)
    ci.require(root.is_dir(), "expected corpus directory")
    projects, failures = {}, []
    totals = Counter(files=0, unique=0, failed=0, eligible=0, blocked=0, simulated=0,
                     open_4013_controls=0, clock_inputs_without_driver=0,
                     explicit_nets=0, candidate_nets_not_used=0)
    for path in selected(root, ".pdsprj"):
        totals["files"] += 1
        try:
            report = assess(path)
            ci.require(report["sha256"] == ci.digest(path.read_bytes()), "source changed during preflight")
            if report["sha256"] in projects:
                continue
            report["source_unchanged"] = True
            projects[report["sha256"]] = report
            faults = report["blockers"]
            totals.update(unique=1, eligible=int(report["ready"]), blocked=int(not report["ready"]),
                          simulated=int(report["simulated"]), explicit_nets=report["explicit_nets"],
                          candidate_nets_not_used=report["candidate_nets_not_used"],
                          open_4013_controls=len(faults.get("open_4013_control", [])),
                          clock_inputs_without_driver=sum(p.endswith(".CLK")
                              for p in faults.get("input_without_explicit_driver", [])))
        except (ValueError, OSError, EOFError, ElementTree.ParseError, BadZipFile) as exc:
            totals["failed"] += 1
            failures.append({"id": ci.digest(path.relative_to(root).as_posix().encode())[:16],
                             "error_type": type(exc).__name__})
    return {"schema": "tec.proteus-verified-readiness/1", "limits": LIMITS,
            "totals": dict(totals), "projects": projects, "failures": failures}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--corpus", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    if args.output.resolve().is_relative_to(args.corpus.resolve()):
        parser.error("choose a new output outside the source tree")
    result = audit(args.corpus)
    ci.save(result, args.output)
    print(json.dumps(result["totals"], sort_keys=True))
    raise SystemExit(int(bool(result["failures"]) or not result["projects"]))
