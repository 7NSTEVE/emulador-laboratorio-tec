"""Import bounded SPICE R/V-DC netlists and includes into the neutral circuit."""
import argparse
import hashlib
import json
import math
from pathlib import Path
import re
import stat

from tec_circuit import SCHEMA, canonical, save, solve

IDENT = re.compile(r"^[A-Za-z0-9_.$:+-]{1,64}$")
VALUE = re.compile(r"^([+-]?(?:[0-9]+(?:\.[0-9]*)?|\.[0-9]+)(?:e[+-]?[0-9]+)?)(meg|mil|[fpnumkgt])?$", re.I)
UNITS = {"": 1., "f": 1e-15, "p": 1e-12, "n": 1e-9, "u": 1e-6, "m": 1e-3,
         "mil": 25.4e-6, "k": 1e3, "meg": 1e6, "g": 1e9, "t": 1e12}
INCLUDE = re.compile(r"^\.include\s+(?:\x22([^\x22]+)\x22|\x27([^\x27]+)\x27|(\S+))$", re.I)
MAX_FILE = 128 * 1024
MAX_TOTAL = 512 * 1024
MAX_VISITS = 32
MAX_DEPTH = 8


def numeric(token):
    m = VALUE.fullmatch(token)
    if not m:
        raise ValueError("expected a literal SPICE value and supported scale")
    x = float(m[1]) * UNITS[(m[2] or "").casefold()]
    if not math.isfinite(x):
        raise ValueError("nonfinite SPICE value")
    return x


def local_include(root, current, name):
    normalized = name.replace("\\", "/")
    parts = normalized.split("/")
    if any(not x or x == ".." or ":" in x for x in parts):
        raise ValueError("include must be relative and confined to project root")
    if any(ord(c) < 32 for c in normalized):
        raise ValueError("invalid include path")
    raw = current.parent.joinpath(*parts)
    path = raw.resolve(strict=True)
    if not path.is_relative_to(root) or not path.is_file():
        raise ValueError("include is outside the project or is not a file")
    for node in [raw, *raw.parents]:
        if node == root:
            break
        if node.is_symlink() or (getattr(node.lstat(), "st_file_attributes", 0)
                                 & getattr(stat, "FILE_ATTRIBUTE_REPARSE_POINT", 0)):
            raise ValueError("include must not traverse a filesystem link")
    return path


def import_spice(entry, project_root=None):
    entry = Path(entry).resolve(strict=True)
    root = Path(project_root).resolve(strict=True) if project_root else entry.parent
    if not entry.is_file() or not root.is_dir() or not entry.is_relative_to(root):
        raise ValueError("entry must be a file inside the project")
    documents, edges, parts, nets = {}, [], [], set()
    names = set()
    bytes_read = visits = 0

    def visit(path, stack):
        nonlocal bytes_read, visits
        ident = path.relative_to(root).as_posix()
        if path in stack:
            raise ValueError(f"include cycle: {ident}")
        visits += 1
        if len(stack) > MAX_DEPTH or visits > MAX_VISITS:
            raise ValueError("include budget exceeded")
        with path.open("rb") as stream:
            raw = stream.read(MAX_FILE + 1)
        bytes_read += len(raw)
        if len(raw) > MAX_FILE or bytes_read > MAX_TOTAL:
            raise ValueError("SPICE source exceeds byte budget")
        lines = raw.decode("utf-8-sig").splitlines()
        if not lines:
            raise ValueError(f"{ident}: empty netlist")
        imprint = {"path": ident, "size": len(raw), "sha256": hashlib.sha256(raw).hexdigest()}
        if ident in documents and documents[ident] != imprint:
            raise ValueError(f"{ident}: source changed during import")
        documents[ident] = imprint
        if not stack:
            # SPICE file line 1 is a title; included files have no implicit title.
            imprint["title"] = lines[0]
        ended = False
        for i, line in enumerate(lines, 1):
            if not stack and i == 1:
                continue
            s = line.strip()
            if not s or s.startswith("*"):
                continue
            try:
                if ended:
                    raise ValueError("content after .end")
                m = INCLUDE.fullmatch(s)
                if m:
                    dep = local_include(root, path, next(x for x in m.groups() if x is not None))
                    edges.append({"from": ident, "line": i, "to": dep.relative_to(root).as_posix(),
                                  "state": "resolved"})
                    visit(dep, (*stack, path))
                    continue
                args = s.split()
                head = args[0].casefold()
                if head in {".op", ".end"} and len(args) == 1:
                    if head == ".end" and stack:
                        raise ValueError(".end is allowed only in the entry file")
                    ended = head == ".end"
                    continue
                if len(args) not in (4, 5) or head[:1] not in {"r", "v"} or any(
                        not IDENT.fullmatch(v) for v in args[:3]):
                    raise ValueError("unsupported component, directive, or nonliteral netlist")
                name = args[0].upper()
                kind = name[0]
                if name in names:
                    raise ValueError("duplicate component name (case insensitive)")
                if len(args) == 5 and (kind != "V" or args[3].casefold() != "dc"):
                    raise ValueError("only static DC sources and two-pin resistors are supported")
                pins = [x.casefold() for x in args[1:3]]
                parts.append({"id": name, "kind": kind, "pins": pins, "value": numeric(args[-1]),
                              "source": {"path": ident, "line": i}})
                names.add(name)
                nets.update(pins)
            except (OSError, ValueError) as exc:
                raise ValueError(f"{ident}:{i}: {exc}") from exc

    visit(entry, ())
    return canonical({"schema": SCHEMA, "reference": "0",
                      "nets": [{"id": net} for net in sorted(nets)], "components": parts,
                      "origin": {"family": "spice", "subset": "literal-rv-dc",
                                 "entry": entry.relative_to(root).as_posix(),
                                 "files": sorted(documents.values(), key=lambda x: x["path"]),
                                 "dependencies": edges}})


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("--root", type=Path)
    parser.add_argument("--output", type=Path)
    args = parser.parse_args()
    try:
        project = import_spice(args.source, args.root)
        voltages = solve(project)
        if args.output:
            save(project, args.output)
        print(json.dumps({"project": project, "dc": voltages}, ensure_ascii=True))
    except (OSError, ValueError) as exc:
        parser.error(str(exc))


if __name__ == "__main__":
    main()
