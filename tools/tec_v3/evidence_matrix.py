"""TEC v3: assemble an auditable, read-only matrix from measured evidence."""
import argparse
import hashlib
import json
from pathlib import Path
import re

LEVELS = ("recognize", "unpack", "import", "edit", "simulate",
          "project", "export", "roundtrip", "parity")
STATES = {"passed", "partial", "failed", "untested", "not_applicable"}
SCHEMA = "tec.interop.evidence.v1"
KEY = re.compile(r"^[a-z0-9][a-z0-9._:+-]{0,63}$")
MAX_BYTES = 16 * 1024 * 1024


def read_json(path):
    def pairs(items):
        obj = {}
        for key, value in items:
            if key in obj:
                raise ValueError(f"duplicate JSON property: {key}")
            obj[key] = value
        return obj

    def no_constant(value):
        raise ValueError(f"nonfinite JSON value: {value}")

    with path.open("rb") as stream:
        data = stream.read(MAX_BYTES + 1)
    if len(data) > MAX_BYTES:
        raise ValueError("JSON exceeds evidence budget")
    return json.loads(data.decode("utf-8-sig"), object_pairs_hook=pairs,
                      parse_constant=no_constant), hashlib.sha256(data).hexdigest()


def inside(root, location):
    if not isinstance(location, str) or not location or "\\" in location:
        raise ValueError("evidence locations must be portable relative paths")
    names = location.split("/")
    if any(not n or n in {".", ".."} or ":" in n for n in names):
        raise ValueError("invalid evidence location")
    path = root.joinpath(*names).resolve(strict=True)
    if not path.is_relative_to(root) or not path.is_file():
        raise ValueError("evidence must be a file beneath the evidence root")
    return path


def gate_result(gate, passed_through, level):
    """The first unmet applicable gate ends the accumulated level."""
    if passed_through == level - 1 and gate in ("passed", "not_applicable"):
        return level
    return passed_through


def assemble(claims, evidence_root):
    if not isinstance(claims, list):
        raise ValueError("claim file must be a list")
    evidence_root = evidence_root.resolve(strict=True)
    sources, keys, rows = {}, set(), []
    for claim in claims:
        if not isinstance(claim, dict):
            raise ValueError("claim must be an object")
        identity = tuple(claim.get(k) for k in ("family", "version", "direction", "scope"))
        if any(not isinstance(value, str) or not KEY.fullmatch(value) for value in identity):
            raise ValueError("family, version, direction and scope must be stable identifiers")
        if identity in keys:
            raise ValueError(f"duplicate claim identity: {identity}")
        keys.add(identity)
        raw_gates = claim.get("gates", {})
        if not isinstance(raw_gates, dict) or raw_gates.keys() - set(LEVELS):
            raise ValueError("unknown evidence gate")
        gates = {}
        through = verified = 0
        for level, operation in enumerate(LEVELS, 1):
            raw = raw_gates.get(operation, {})
            if not isinstance(raw, dict) or raw.keys() - {"state", "note", "evidence", "oracle"}:
                raise ValueError("malformed gate")
            state = raw.get("state", "untested")
            note = raw.get("note", "")
            if not isinstance(state, str) or state not in STATES or not isinstance(note, str):
                raise ValueError("invalid state or evidence note")
            if state != "untested" and not note.strip():
                raise ValueError("a tested or inapplicable gate requires a scope note")
            refs = raw.get("evidence", [])
            if not isinstance(refs, list) or any(not isinstance(v, str) for v in refs):
                raise ValueError("evidence must be a list of paths")
            if state in {"passed", "partial", "failed"} and not refs:
                raise ValueError("missing measured evidence")
            for ref in refs:
                if ref not in sources:
                    _, sources[ref] = read_json(inside(evidence_root, ref))
            oracle = raw.get("oracle")
            if operation == "parity" and state == "passed" and (
                    not isinstance(oracle, dict) or any(not isinstance(oracle.get(k), str)
                        or not oracle[k].strip() for k in ("name", "version"))):
                raise ValueError("functional parity requires a named and versioned source oracle")
            gates[operation] = {"level": level, "state": state,
                                "note": note, "evidence": sorted(set(refs))}
            if oracle is not None:
                gates[operation]["oracle"] = oracle
            through = gate_result(state, through, level)
            if through == level and state == "passed":
                verified = level
        rows.append({"family": identity[0], "version": identity[1],
                     "direction": identity[2], "scope": identity[3],
                     "verified_through": verified, "gates": gates})
    return {"schema": SCHEMA, "sources_sha256": sources,
            "claims": sorted(rows, key=lambda x: (x["family"], x["version"], x["direction"], x["scope"]))}


def dump_new(target, obj):
    with target.open("x", encoding="utf-8", newline="\n") as stream:
        json.dump(obj, stream, ensure_ascii=False, indent=2, sort_keys=True, allow_nan=False)
        stream.write("\n")


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("claims", type=Path)
    p.add_argument("--evidence-root", required=True, type=Path)
    p.add_argument("--output", required=True, type=Path)
    a = p.parse_args()
    try:
        claims, source = read_json(a.claims)
        report = assemble(claims, a.evidence_root)
        report["input_claims_sha256"] = source
        dump_new(a.output, report)
    except (OSError, ValueError) as e:
        p.error(str(e))
    print(json.dumps({"schema": SCHEMA, "claims": len(report["claims"]),
                      "sources": len(report["sources_sha256"])}))


if __name__ == "__main__":
    main()
