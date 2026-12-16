"""Differential audit: native CLI neutral projection vs Proteus explicit pins.

This compares *partitions of terminal IDs*, not generated net names or just
net counts. The native CLI's roundtrip is its internal JSON self-check,
not an exported PDS file and not an instrument trace from Proteus VSM.
Only the local build/lab_cli program is run; inputs are treated as data.
"""
import argparse
from collections import Counter, defaultdict
import json
import os
from pathlib import Path
import subprocess
from xml.etree import ElementTree
from zipfile import BadZipFile

import circuit_interchange as ci
import proteus_paths as paths
from cobertura_v3 import selected


ROOT = Path(__file__).resolve().parents[2]
CLI = ROOT / "build" / ("lab_cli.exe" if os.name == "nt" else "lab_cli")


def native(flag, path, *, numeric_probe=None):
    """No --out or file rewrite. numeric_probe is for synthetic tests only."""
    ci.require(flag in ("--v3-inspect", "--v3-roundtrip", "--import-file"), "unknown CLI mode")
    cmd = [str(CLI), flag, str(Path(path).resolve(strict=True))]
    if numeric_probe is not None:
        ci.require(flag == "--v3-roundtrip", "edits belong to IR self-checks only")
        cmd.extend(["--v3-edit", numeric_probe])
    result = subprocess.run(cmd, cwd=ROOT, capture_output=True, stdin=subprocess.DEVNULL, timeout=30,
                            creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
    ci.require(0 < len(result.stdout) <= 16 * 1024**2, "CLI failed")
    doc = json.loads(result.stdout)
    ci.require(isinstance(doc, dict), "invalid CLI response")
    if numeric_probe is not None and result.returncode == 1:
        # A rejected numeric edit is a valid negative control, not a subprocess
        # failure. Preserve the CLI's actual diagnostic, not a synthetic error.
        ci.require(doc.get("ok") is False and "losses" in doc and "editsApplied" in doc,
                   "invalid negative-control response")
    else:
        ci.require(result.returncode == 0 and doc.get("ok") is True, "invalid CLI response")
    return doc


def _pairs(groups):
    return sum(n*(n-1)//2 for n in Counter(groups).values())


def partition(reference, observed, total_ref, total_obs):
    """Detect new joins and splits even for count-preserving permutations."""
    ci.require(set(reference) == set(observed), "pin IDs differ")
    before = {k: v for k, v in reference.items() if v is not None}
    after = {k: v for k, v in observed.items() if v is not None}
    common = before.keys() & after.keys()
    overlap = _pairs((before[k], after[k]) for k in common)
    joined, severed = _pairs(after.values()) - overlap, _pairs(before.values()) - overlap
    open_changed = sorted(before.keys() ^ after.keys())
    merged = defaultdict(set)
    split = defaultdict(set)
    for k in common:
        merged[after[k]].add(before[k])
        split[before[k]].add(after[k])
    return {"reference_nets": total_ref, "observed_nets": total_obs,
            "same_partition": not (joined or severed or open_changed) and total_ref == total_obs,
            "additional_pin_pairs": joined, "lost_pin_pairs": severed,
            "changed_nc": open_changed,
            "joined_reference_nets": sorted(sorted(v) for v in merged.values() if len(v) > 1),
            "split_reference_nets": sorted(k for k, v in split.items() if len(v) > 1)}


def _reference(groups, pins):
    assigned = {}
    for net, group in groups.items():
        for term in group["terminals"]:
            endpoint = str(term["instance"]) + "." + term["pin"]
            ci.require(endpoint in pins and endpoint not in assigned, "ambiguous terminal")
            assigned[endpoint] = net
    ci.require(set(assigned) == {k for k, v in pins.items() if v["net"] is not None},
               "incomplete terminal assignment")
    return {key: assigned.get(key) for key in pins}


def compare(overlay, inspected):
    ci.require(not overlay["changes"] and overlay["source"]["sha256"] == inspected["rootSha256"]
               and inspected["detectedFormat"] == "proteus_pdsprj", "not the same source")
    graph = overlay["projection"]
    ds = graph["sections"]["dsn"]
    db = graph["sections"]["cdb"]
    devices, pins, nets = paths._index(graph)
    strict = {k: v["net"] for k, v in pins.items()}
    candidates = _reference(ds["candidate_groups_same_label"], pins)
    names = {inst["ref"] or "INST_" + key: key for key, inst in db["instances"].items()}
    ci.require(len(names) == len(devices), "duplicate instance reference")
    labels = set(inspected["nets"])
    ci.require("NC" not in labels and len(labels) == len(inspected["nets"]), "ambiguous native net name")
    observed, mappings = {}, {}
    for row in inspected["elements"]:
        key = names.get(row["id"])
        ci.require(key in devices and key not in mappings and row["kind"] == devices[key]["model"],
                   "ambiguous or changed instance")
        mappings[key] = row["params"].get("mapping", "")
        for item in row["pins"]:
            name, sep, label = item.partition("=")
            endpoint = key + "." + name
            ci.require(sep and endpoint in pins and endpoint not in observed
                       and (label == "NC" or label in labels), "unmatched native pin")
            observed[endpoint] = None if label == "NC" else label
    ci.require(set(observed) == set(pins), "unprojected native terminals")
    explicit = partition(strict, observed, len(nets), len(labels))
    candidate = partition(candidates, observed, len(ds["candidate_groups_same_label"]), len(labels))
    missing_reset, missing_set, bridged, incomplete_xor = [], [], [], []
    sources = defaultdict(list)
    for key, dev in devices.items():
        if dev["scope"] == "source" and observed[key + ".Q0"] is not None:
            sources[observed[key + ".Q0"]].append(key + ".Q0")
    for key, dev in devices.items():
        if dev["scope"] == "state":
            for pin, missing in ((".R", missing_reset), (".S", missing_set)):
                if observed[key + pin] is None:
                    missing.append(key + pin)
            clk = key + ".CLK"
            for driver in sources[observed[clk]]:
                if strict[clk] != strict[driver]:
                    bridged.append({"source": driver, "source_net": strict[driver],
                                    "sink": clk, "sink_net": strict[clk]})
        if dev["model"] == "74LS386" and mappings[key] == "gate:XOR":
            incomplete_xor.extend(key + "." + p for p in ("A", "B", "Y")
                                  if observed.get(key + "." + p) is None)
    return {"pins": len(pins), "instances": len(mappings),
            "pin_ids_models_complete": True, "against_explicit": explicit,
            "against_label_candidates": candidate, "clock_joins_not_explicit": bridged,
            "open_reset": sorted(missing_reset), "open_set": sorted(missing_set),
            "xor_mapped_with_open_pin": incomplete_xor}


def inspect_one(path):
    path = Path(path)
    overlay = ci.import_project(path)
    sha = overlay["source"]["sha256"]
    try:
        inspected = native("--v3-inspect", path)
        imported = native("--import-file", path)
        rt = native("--v3-roundtrip", path)
    finally:
        ci.require(ci.digest(path.read_bytes()) == sha, "source changed during comparison")
    ci.require(imported["sha256"] == sha and imported["binary_decoded"], "no matching binary decode")
    result = compare(overlay, inspected)
    ds = overlay["projection"]["sections"]["dsn"]
    dsn_opaque = next(m for m in overlay["projection"]["members"] if m["path"] == "ROOT.DSN")
    entry = next(e for e in inspected["entries"] if e["path"].upper() == "ROOT.DSN")
    expected = {"explicit_net_count": len(ds["explicit_groups"]),
                "candidate_net_count": len(ds["candidate_groups_same_label"]),
                "wire_count": len(ds["wires"]), "junction_count": len(ds["nodes"]),
                "instance_count": result["instances"], "root_dsn_bytes": dsn_opaque["bytes"],
                "assigned_pin_count": ds["counts"]["assigned_pins"],
                "unassigned_pin_count": ds["counts"]["unassigned_pins"],
                "bad_endpoint_count": ds["counts"]["bad_endpoint_counts"]}
    raw_counts = {key: imported[key] for key in expected}
    ci.require(entry["sizeBytes"] == expected["root_dsn_bytes"], "DSN descriptor length mismatch")
    result.update(sha256=sha, source_unchanged=True,
                  native_counts=raw_counts, decoded_counts_match=raw_counts == expected,
                  projection_dsn={"descriptor_fields": sorted(entry), "size": entry["sizeBytes"],
                                  "preview_characters": len(entry.get("textPreview", "")),
                                  "original_dsn_sha256": dsn_opaque["sha256"]},
                  cli_level_claim=inspected["compatibility"]["highestVerifiedLevel"],
                  neutral_self_check=rt,
                  native_digital_report={k: imported[k] for k in (
                      "decoded_digital_simulated", "mapped_digital_instances",
                      "unsupported_digital_instances", "decoded_vcd_bytes", "twin_provenance")})
    return result


def audit(root):
    root = Path(root).resolve(strict=True)
    ci.require(root.is_dir(), "expected a corpus directory")
    cli_sha = ci.digest(CLI.read_bytes())
    projects, failures = {}, []
    totals = Counter(files=0, unique=0, failed=0, instances=0, pins=0,
                     exact_explicit=0, exact_candidates=0, counts_match=0, extra_pairs=0,
                     lost_pairs=0, extra_clock_joins=0, open_reset=0, open_set=0)
    for path in selected(root, ".pdsprj"):
        totals["files"] += 1
        try:
            report = inspect_one(path)
            if report["sha256"] in projects:
                continue
            projects[report["sha256"]] = report
            strict = report["against_explicit"]
            totals.update(unique=1, instances=report["instances"], pins=report["pins"],
                          exact_explicit=int(strict["same_partition"]),
                          exact_candidates=int(report["against_label_candidates"]["same_partition"]),
                          counts_match=int(report["decoded_counts_match"]),
                          extra_pairs=strict["additional_pin_pairs"], lost_pairs=strict["lost_pin_pairs"],
                          extra_clock_joins=len(report["clock_joins_not_explicit"]),
                          open_reset=len(report["open_reset"]), open_set=len(report["open_set"]))
        except (OSError, ValueError, EOFError, ElementTree.ParseError, BadZipFile,
                subprocess.SubprocessError, KeyError, StopIteration) as exc:
            totals["failed"] += 1
            failures.append({"id": ci.digest(path.relative_to(root).as_posix().encode())[:16],
                             "error_type": type(exc).__name__})
    ci.require(ci.digest(CLI.read_bytes()) == cli_sha, "CLI changed during audit")
    return {"schema": "tec.proteus-cli-diff/1", "cli_sha256": cli_sha, "totals": dict(totals),
            "scope": ["counts_per_unique_source", "compare_cli_inspect_pins_not_post_reimport",
                      "neutral_json_roundtrip_not_pds_write", "no_external_proteus_vsm_run",
                      "vcd_byte_count_not_trace_equivalence", "label_unions_not_confirmed_by_reference_netlist"],
            "projects": projects, "failures": failures}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--corpus", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    report = audit(args.corpus)
    ci.save(report, args.output)
    print(json.dumps(report["totals"], sort_keys=True))
    raise SystemExit(int(bool(report["failures"]) or not report["projects"]))
