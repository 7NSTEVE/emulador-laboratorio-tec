"""MS14 -> strict R/V DC SPICE -> neutral reimport. Never export a fragment.

Only a closed graph accepted by the native adapter and the independent topology
check is eligible. The optional oracle sees just generated ASCII literal cards.
This is not a native Multisim writer or a comparison with Multisim.
"""
import argparse
from copy import deepcopy
import hashlib
import json
import math
from pathlib import Path
import re
import subprocess
import tempfile

from ms14_adapter import NATIVE, ROOT, _project, load_ms14
from ms14_readiness import assess
from spice_subset import import_spice
from tec_circuit import canonical, solve

RESOURCES = (ROOT / "Recursos Drive TEC").resolve()
NET = re.compile(r"0|(?:N|VCC_|VDD_|VSS_)[0-9]{1,24}")
PART = re.compile(r"[RV][0-9]{1,24}")
TOLERANCE = {"rel_tol": 1e-10, "abs_tol": 1e-12}


class Blocked(ValueError):
    def __init__(self, digest, reasons):
        self.sha256 = digest
        self.reasons = sorted(reasons)
        super().__init__("incomplete DC model: " + ", ".join(self.reasons))


def _sha(path):
    with path.open("rb") as source:
        return hashlib.file_digest(source, "sha256").hexdigest()


def _admit(graph):
    verdict = assess(graph)
    if not verdict["adapter_admitted"] or verdict["blockers"] or not verdict["solved"]:
        raise Blocked(graph["sha256"], verdict["blockers"])


def _revision(graph, part, value):
    # Change a source-bound scalar, not just the derived component list.
    if not PART.fullmatch(part) or type(value) not in (int, float) or not 0 < value <= 1e15:
        raise ValueError("expected R/V identifier and positive SI scalar")
    if not any(row["id"] == part for row in graph["components"]):
        raise ValueError("no projected component with that identifier")
    revised = deepcopy(graph)
    for row in revised["records"]:
        if row["kind"] + row["sourceId"] == part:
            row["valueSI"] = value
            revised = _project(revised)
            _admit(revised)
            return revised
    raise ValueError("unresolved source component")


def _cards(graph):
    row = canonical(graph)
    if row["reference"] != "0" or any(not NET.fullmatch(n["id"]) for n in row["nets"]):
        raise ValueError("unexpected MS14 net identifier")
    lines = ["TEC MS14 literal R/V DC projection"]
    for part in row["components"]:
        name = part["id"]
        if not PART.fullmatch(name) or name[0] != part["kind"]:
            raise ValueError("unexpected MS14 component identifier")
        a, b = part["pins"]
        prefix = "DC " if name[0] == "V" else ""
        lines.append(f'{name} {a} {b} {prefix}{float(part["value"]):.17g}')
    return ("\n".join(lines + [".op", ".end"]) + "\n").encode("ascii")


def _semantics(graph):
    # SPICE folds identifier case. Preserve pin order, polarity, IDs and scalars.
    return (sorted(n["id"].lower() for n in graph["nets"]),
            sorted((c["id"], c["kind"], tuple(p.lower() for p in c["pins"]), c["value"])
                   for c in graph["components"]))


def _vectors(graph):
    solved = solve(graph)
    return {"voltages_V": {n.lower(): v for n, v in solved["voltages_V"].items()},
            "source_currents_A": {i.lower(): v for i, v in solved["source_currents_A"].items()}}


def _compare(expected, observed):
    maxima = {}
    for quantity, table in expected.items():
        other = observed[quantity]
        if (table.keys() != other.keys() or any(not math.isfinite(other[k]) or not math.isclose(
                v, other[k], **TOLERANCE) for k, v in table.items())):
            raise ValueError("DC comparison failed: " + quantity)
        maxima[quantity] = max(abs(v - other[k]) for k, v in table.items())
    return maxima


def _oracle(executable, circuit, expected):
    exe = Path(executable)
    if (not exe.is_absolute() or not exe.is_file() or exe.resolve().is_relative_to(RESOURCES)
            or exe.resolve().name.lower() not in {"ngspice", "ngspice_con.exe", "ngspice.exe"}):
        raise ValueError("expected a trusted ngspice console executable outside the corpus")
    out = subprocess.run([str(exe.resolve()), "-n", "-b", "-r", "op.raw", circuit.name],
                         cwd=circuit.parent, stdin=subprocess.DEVNULL, capture_output=True, timeout=15)
    if out.returncode:
        raise ValueError("ngspice rejected the generated netlist")
    with (circuit.parent / "op.raw").open("rb") as src:
        raw = src.read(131073)
    if len(raw) > 131072:
        raise ValueError("ngspice raw data over limit")
    # Fail closed if the oracle uses a different plot or a binary dialect.
    head, _, body = raw.decode("ascii").replace("\r\n", "\n").partition("\nVariables:\n")
    meta = dict(line.split(": ", 1) for line in head.splitlines() if ": " in line)
    version = re.search(r"ngspice-([0-9.]+)", meta.get("Command", ""))
    labels, _, raw_values = body.partition("\nValues:\n")
    variables = [r.split() for r in labels.splitlines()]
    values = raw_values.split()
    if (not version or meta.get("Plotname") != "Operating Point" or meta.get("Flags") != "real"
            or meta.get("No. Points", "").strip() != "1"
            or meta.get("No. Variables", "").strip() != str(len(variables))
            or values[:1] != ["0"] or len(values) != len(variables) + 1):
        raise ValueError("invalid ngspice OP data")
    actual = {"voltages_V": {"0": 0.0}, "source_currents_A": {}}
    for i, (row, value) in enumerate(zip(variables, values[1:])):
        if len(row) != 3 or row[0] != str(i):
            raise ValueError("unexpected ngspice variable")
        match = re.fullmatch(r"([vi])\(([a-z0-9_]+)\)", row[1].lower())
        if not match or (match[1], row[2]) not in {("v", "voltage"), ("i", "current")}:
            raise ValueError("unexpected ngspice quantity")
        table = actual["voltages_V" if match[1] == "v" else "source_currents_A"]
        if match[2] in table:
            raise ValueError("duplicate ngspice vector")
        table[match[2]] = float(value)
    return {"name": "ngspice", "version": version[1], "measured": actual,
            "max_abs_error": _compare(expected, actual)}


def export_ms14(source, destination, *, edit=None, ngspice=None):
    """Publish exclusively after a complete, verified conversion to a new .cir."""
    src = Path(source).resolve(strict=True)
    dst = Path(destination)
    if (dst.suffix.casefold() != ".cir" or dst.exists() or dst.is_symlink()
            or dst.resolve().is_relative_to(RESOURCES) or NATIVE.resolve().is_relative_to(RESOURCES)):
        raise ValueError("expected a new .cir outside the corpus and a trusted reader")
    graph = load_ms14(src)
    if _sha(src) != graph["sha256"]:
        raise ValueError("source changed during import")
    _admit(graph)
    if edit is not None:
        graph = _revision(graph, *edit)
    payload = _cards(graph)
    imprint = hashlib.sha256(payload).hexdigest()
    expected = _vectors(graph)
    result = {"schema": "tec.ms14-spice/1", "scope": "MS14 to literal R/V DC to neutral",
              "source_sha256": graph["sha256"], "netlist_sha256": imprint,
              "edit": None if edit is None else {"id": edit[0], "valueSI": edit[1]},
              "component_count": len(graph["components"]), "net_count": len(graph["nets"]),
              "losses": ["schematic_layout", "editor_metadata", "raw_port_and_symbol_identity"],
              "tolerance": TOLERANCE, "projected": expected}
    # No output is published on rejection. Reparse exactly the bytes to publish.
    with tempfile.TemporaryDirectory(prefix="ms14-op-", dir=dst.parent.resolve()) as tmp:
        work = Path(tmp) / "generated.cir"
        work.write_bytes(payload)
        parsed = import_spice(work)
        if _semantics(parsed) != _semantics(graph) or parsed["origin"]["files"][0]["sha256"] != imprint:
            raise ValueError("SPICE reimport changed topology or values")
        result["reimported"] = _vectors(parsed)
        result["max_abs_error"] = _compare(expected, result["reimported"])
        if ngspice:
            result["oracle"] = _oracle(ngspice, work, expected)
        if _sha(work) != imprint or _sha(src) != graph["sha256"]:
            raise ValueError("input or netlist changed before publication")
    with dst.open("xb") as stream:
        stream.write(payload)
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--edit", nargs=2, metavar=("COMPONENT", "VALUE_SI"))
    parser.add_argument("--ngspice", type=Path, help="trusted local ASCII-raw ngspice console")
    args = parser.parse_args()
    try:
        edit = (args.edit[0], float(args.edit[1])) if args.edit else None
        result = export_ms14(args.source, args.output, edit=edit, ngspice=args.ngspice)
    except Blocked as exc:
        print(json.dumps({"status": "blocked", "source_sha256": exc.sha256, "blockers": exc.reasons}))
        return 1
    except (OSError, RuntimeError, ValueError, subprocess.SubprocessError) as exc:
        print(json.dumps({"status": "failed", "error": type(exc).__name__}))
        return 2
    print(json.dumps(result, allow_nan=False, sort_keys=True))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
