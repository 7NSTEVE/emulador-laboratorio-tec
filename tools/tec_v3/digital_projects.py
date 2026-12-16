"""TEC v3 digital project map (Python 3.11+, offline, static analysis only).

Run: python -I -B tools/tec_v3/digital_projects.py ROOT [--output NEW.json].
The console summary is anonymous. The optional local graph contains relative names,
module/port/label names and trace data. No build recipes, source, classes or binaries
are run. A reference is not proof a project compiles or that its trace is complete.
"""
from __future__ import annotations

import argparse
from collections import Counter, defaultdict
import hashlib
import json
from pathlib import Path, PurePosixPath
import posixpath
import re
import stat


SCHEMA = "tec.digital-projects.v1"
FAMILIES = {".c": "c", ".cpp": "cpp", ".cc": "cpp", ".cxx": "cpp",
            ".h": "header", ".hpp": "header", ".ino": "arduino", ".pde": "pde",
            ".asm": "assembly", ".s": "assembly", ".v": "verilog", ".vh": "verilog-header",
            ".sv": "systemverilog", ".svh": "systemverilog-header", ".vcd": "vcd", ".elf": "elf"}
SPECIAL = {"makefile": "makefile", "compile_command": "compile-notes",
           "library.properties": "arduino-library", "code_complete": "listing"}
MAX_BYTES = 2 << 20
MAX_TOTAL = 32 << 20
MAX_ITEMS = 50_000
MAX_FILES = 4_096
MAX_REFS = 16_384
MAX_TRACE_EVENTS = 40_000
MAX_LINE = 16_384
MAX_DEPTH = 48
IDENT = r"[A-Za-z_][\w$]*"
FEMTOSECONDS = {"fs": 1, "ps": 1000, "ns": 10**6, "us": 10**9,
                "ms": 10**12, "s": 10**15}


def _files(root):
    # Decline symlinks and Windows junctions even if they point back inside.
    queue, count, size, selected = [(root, 0)], 0, 0, 0
    while queue:
        folder, depth = queue.pop()
        if depth > MAX_DEPTH:
            raise ValueError("directory-depth-limit")
        for path in folder.iterdir():
            count += 1
            if count > MAX_ITEMS:
                raise ValueError("directory-item-limit")
            st = path.lstat()
            if stat.S_ISLNK(st.st_mode) or getattr(st, "st_file_attributes", 0) & 0x400:
                raise ValueError("symlink-or-junction")
            if stat.S_ISDIR(st.st_mode):
                queue.append((path, depth + 1))
                continue
            if not stat.S_ISREG(st.st_mode):
                continue
            family = SPECIAL.get(path.name.casefold(), FAMILIES.get(path.suffix.casefold()))
            if not family and (path.suffix or path.name.startswith(".")):
                continue
            with path.open("rb") as src:
                prefix = src.read(4)
                if prefix == b"\x7fELF":
                    family = "elf"
                if not family:
                    continue
                size += st.st_size
                selected += 1
                if st.st_size > MAX_BYTES or size > MAX_TOTAL or selected > MAX_FILES:
                    raise ValueError("input-budget")
                blob = prefix + src.read(st.st_size)
            if len(blob) != st.st_size:
                raise ValueError("size-changed")
            yield path.relative_to(root).as_posix(), family, blob


def _elf(blob):
    if len(blob) < 20 or blob[:4] != b"\x7fELF" or blob[4] not in (1, 2) or blob[5] not in (1, 2):
        raise ValueError("invalid-elf-header")
    bits = 32 if blob[4] == 1 else 64
    order = "little" if blob[5] == 1 else "big"
    if len(blob) < (52 if bits == 32 else 64) or blob[6] != 1:
        raise ValueError("incomplete-elf-header")
    machine = int.from_bytes(blob[18:20], order)
    arch = {3: "x86", 40: "arm", 62: "x86-64", 83: "avr", 183: "aarch64", 243: "riscv"}
    return {"bits": bits, "byteOrder": order, "machine": machine, "architecture": arch.get(machine, "unknown"),
            "identVersion": blob[6], "osAbi": blob[7], "scope": "header-only"}


def _vcd(text):
    """Lex a bounded digital VCD subset, retaining aliases and original order."""
    stack, signals, widths, changes = [], [], {}, []
    ticks, scale, version = 0, None, None
    in_header, in_dump = True, False
    tokens = iter(text.split())
    for token in tokens:
        if token.startswith("$"):
            if token == "$end" and in_dump:
                in_dump = False
                continue
            if token in ("$dumpall", "$dumpvars", "$dumpoff", "$dumpon"):
                if in_header or in_dump:
                    raise ValueError("invalid-vcd-dump")
                in_dump = True
                continue
            values = []
            for value in tokens:
                if value == "$end":
                    break
                values.append(value)
            else:
                raise ValueError("unterminated-vcd-directive")
            if token == "$comment":
                continue
            if not in_header:
                raise ValueError("unknown-vcd-directive")
            if token == "$version":
                version = " ".join(values)[:256]
            elif token == "$timescale":
                match = re.fullmatch(r"(1|10|100)(fs|ps|ns|us|ms|s)", "".join(values))
                if not match or scale is not None:
                    raise ValueError("invalid-vcd-timescale")
                scale = int(match[1]) * FEMTOSECONDS[match[2]]
            elif token == "$scope":
                if len(values) != 2 or len(stack) >= MAX_DEPTH:
                    raise ValueError("invalid-vcd-scope")
                stack.append(values[1])
            elif token == "$upscope":
                if not stack:
                    raise ValueError("invalid-vcd-upscope")
                stack.pop()
            elif token == "$var":
                if len(values) < 4 or not re.fullmatch(r"\d{1,5}", values[1]) or len(signals) >= 4096:
                    raise ValueError("invalid-vcd-var")
                width, symbol = int(values[1]), values[2]
                if not 1 <= width <= 4096 or widths.setdefault(symbol, width) != width:
                    raise ValueError("invalid-vcd-width")
                signals.append({"path": stack + [values[3]], "symbol": symbol,
                                "type": values[0], "width": width, "range": "".join(values[4:])})
            elif token == "$enddefinitions":
                if stack or not signals:
                    raise ValueError("invalid-vcd-header")
                in_header = False
            elif token != "$date":
                raise ValueError("unknown-vcd-directive")
        elif in_header:
            raise ValueError("missing-vcd-enddefinitions")
        elif token.startswith("#"):
            if not re.fullmatch(r"#\d{1,24}", token) or int(token[1:]) < ticks:
                raise ValueError("invalid-vcd-time")
            ticks = int(token[1:])
        else:
            if token[0].casefold() == "b":
                bits, symbol = token[1:].lower(), next(tokens, "")
            else:
                bits, symbol = token[0].lower(), token[1:]
            if (symbol not in widths or not re.fullmatch("[01xz]+", bits)
                    or len(bits) > widths[symbol] or len(changes) >= MAX_TRACE_EVENTS):
                raise ValueError("unsupported-or-invalid-vcd-value")
            changes.append([ticks, symbol, bits])
    if in_header or in_dump:
        raise ValueError("unterminated-vcd")
    return {"timescaleFs": scale, "lastTick": ticks, "generator": version, "signals": signals,
            "changes": changes, "scope": "recorded-digital-events-only"}


def _lines(text):
    # Comment stripping preserves literal include filenames and line numbers.
    in_comment = False
    for n, raw in enumerate(text.splitlines(), 1):
        pieces, i = [], 0
        while i < len(raw):
            if in_comment:
                pos = raw.find("*/", i)
                if pos < 0:
                    break
                i, in_comment = pos+2, False
            elif raw.startswith("//", i):
                break
            elif raw.startswith("/*", i):
                i, in_comment = i+2, True
                pieces.append(" ")
            elif raw[i] == '"':
                j = i + 1
                while j < len(raw) and raw[j] != '"':
                    j += (2 if raw[j] == "\\" else 1)
                pieces.append(raw[i:j+1])
                i = j + 1
            else:
                pieces.append(raw[i])
                i += 1
        yield n, "".join(pieces).strip()
    if in_comment:
        raise ValueError("unterminated-block-comment")


def _build_metadata(text, record, reference):
    """Only literal file tokens and previously defined simple Make variables."""
    symbols, standards, clocks, macros = {}, set(), set(), set()
    simple_var = re.compile(r"\$\(([A-Za-z_]\w*)\)")
    for n, raw in enumerate(text.splitlines(), 1):
        line = raw.partition("#")[0].strip()
        key = re.fullmatch(r"([A-Za-z_]\w*)\s*:?=\s*(.*)", line)
        if key:
            value = key[2]
            if "$" not in value and "\x60" not in value and len(value) <= 256:
                symbols[key[1]] = value
            line = value
        if not key and not re.match(r"^(?:gcc|g\+\+|cc|clang\+\+|clang|\$\((?:CC|CXX)\))\s", line):
            continue
        for word in line.split():
            if word.startswith("-std="):
                standards.add(word[5:])
            if word.startswith("-D"):
                macros.add(word[2:].split("=")[0])
            if re.fullmatch(r"-DF_CPU=\d{1,16}[uUlL]*", word):
                clocks.add(int(word[8:].rstrip("uUlL")))
            if not re.search(r"\.(?:c|cc|cpp|cxx|ino|s|asm|v|sv)$", word, re.I):
                continue
            if word.count("$") > 4:
                reference(n, "build-unit", word, "dynamic")
                continue
            expanded = simple_var.sub(lambda m: symbols.get(m[1], m[0]), word)
            dynamic = re.search(r"[|;<>&$\x60*?]", expanded)
            reference(n, "build-unit", expanded, "dynamic" if dynamic else "local")
    record["flags"] = {"standards": sorted(standards), "clockHz": sorted(clocks),
                       "macroNames": sorted(macros)}


def _source(family, text, record, reference):
    assem = family == "assembly"
    hdl = family in ("verilog", "verilog-header", "systemverilog", "systemverilog-header")
    methods, modules, labels, pins = set(), [], [], set()
    evidence = set()
    conditional_depth = 0
    for n, line in _lines(text):
        if assem:
            line = line.partition("#")[0].strip()
            label = re.match(r"([\w.$]+):", line)
            if label:
                labels.append({"name": label[1], "line": n})
            if re.search(r"\b(ecall|jalr?|addi|lui|auipc)\b", line, re.I):
                evidence.add("riscv-opcode-candidate")
            include = re.match(r'\.include\s+"([^"]+)"', line, re.I)
            if include:
                reference(n, "assembly-include", include[1], "local")
            continue
        # Do not select a preprocessor branch without board, compiler and defines.
        directive = re.match(r"(?:#|\x60)\s*(if|ifdef|ifndef|endif)\b", line)
        if directive:
            if directive[1] == "endif":
                conditional_depth = max(0, conditional_depth-1)
            else:
                conditional_depth += 1
            continue
        inc = re.match(r'(?:#|\x60)\s*include\s*(?:"([^"]+)"|<([^>]+)>|(.+))', line)
        if inc:
            ref = inc[1] or inc[2] or inc[3]
            scope = "local" if inc[1] else "system" if inc[2] else "dynamic"
            reference(n, "include", ref, scope, conditional_depth)
            if ref in ("Arduino.h", "Servo.h", "Wire.h", "LiquidCrystal_I2C.h"):
                evidence.add("arduino-library")
            continue
        # Only literal $dumpfile references; never a command.
        if hdl:
            module = re.match(rf"module\s+({IDENT})\b", line)
            if module:
                modules.append({"name": module[1], "line": n})
            dump = re.match(r'\$dumpfile\s*\(\s*"([^"]+)"\s*\)', line)
            if dump:
                reference(n, "dump-target", dump[1], "local")
            inst = re.match(rf"({IDENT})\s+({IDENT})\s*\(", line)
            if inst and inst[1] not in ("module", "if", "else", "always", "for", "function", "task"):
                reference(n, "module-instance", inst[1], "module")
        if family in ("arduino", "pde"):
            line = re.sub(r'"(?:[^"\\]|\\.)*"', '""', line)
            methods.update(re.findall(r"\bvoid\s+(setup|loop|draw)\s*\(", line))
            if re.search(r"\b(pinMode|digitalWrite|analogWrite|Serial\.begin)\s*\(", line):
                evidence.add("arduino-api")
            if re.search(r"\b(size|background|ellipse|createCanvas)\s*\(", line):
                evidence.add("processing-api")
            pins.update(re.findall(r"\b(?:pinMode|digitalWrite|analogWrite)\s*\(\s*(\w+)", line))
    if assem:
        record.update(labels=labels, indicators=sorted(evidence))
    if hdl:
        record["modules"] = modules
    if family in ("arduino", "pde"):
        arduino = "loop" in methods or any(s.startswith("arduino") for s in evidence)
        processing = "draw" in methods or "processing-api" in evidence
        dialect = "ambiguous" if arduino == processing else "arduino" if arduino else "processing"
        record.update(dialectCandidate=dialect, methods=sorted(methods), indicators=sorted(evidence),
                      pinExpressions=sorted(pins))


def _resolve(records, links):
    by_name = {f["path"]: f for f in records}
    modules, libraries = defaultdict(list), defaultdict(list)
    for row in records:
        folder = posixpath.dirname(row["path"])
        for module in row.get("modules", []):
            modules[(folder, module["name"])].append(row["path"])
        if row["family"] == "arduino-library" and "metadata" in row:
            libraries[posixpath.dirname(folder)].append(folder)
    for link in links:
        src, ref, scope = link["source"], link["reference"], link["scope"]
        folder = posixpath.dirname(src)
        ref = ref.replace("\\", "/")
        candidates = []
        if scope == "dynamic":
            link["status"] = "dynamic"
            continue
        if scope == "module":
            candidates = modules[(folder, ref)]
        else:
            rel = posixpath.normpath(posixpath.join(folder, ref))
            if (ref.startswith("/") or ":" in ref or ".." == rel or rel.startswith("../")
                    or any(ord(ch) < 32 for ch in ref)):
                link["status"] = "blocked"
                continue
            if scope == "local" and rel in by_name:
                candidates = [rel]
            # A sibling Arduino library is a candidate, not an installed toolchain.
            elif by_name[src].get("dialectCandidate") == "arduino" and "/" not in ref:
                for parent in PurePosixPath(src).parents:
                    base = "" if str(parent) == "." else str(parent)
                    for lib in libraries.get(base, []):
                        for subdir in ("", "src"):
                            candidate = posixpath.join(lib, subdir, ref)
                            if candidate in by_name:
                                candidates.append(candidate)
                    if candidates:
                        break
                if candidates:
                    link["scope"] = "library-candidate"
        if len(candidates) > 1:
            link.update(status="ambiguous", candidates=sorted(candidates))
        elif candidates:
            target = candidates[0]
            status = ("candidate" if link["scope"] == "library-candidate" else
                      "unreadable" if "diagnostic" in by_name[target] else "resolved")
            link.update(status=status, target=target)
        else:
            link["status"] = ("external" if scope == "system" else
                              "not-recorded" if link["kind"] == "dump-target" else "missing")


def _cycles(records, links):
    """Iterative strongly connected components, including direct self-includes."""
    outgoing = {f["path"]: set() for f in records}
    incoming = {name: set() for name in outgoing}
    for edge in links:
        if edge["status"] != "resolved" or edge["kind"] not in ("include", "assembly-include"):
            continue
        a, b = edge["source"], edge["target"]
        outgoing[a].add(b)
        incoming[b].add(a)
    order, seen = [], set()
    for root in outgoing:
        stack = [(root, False)]
        while stack:
            node, done = stack.pop()
            if done:
                order.append(node)
            elif node not in seen:
                seen.add(node)
                stack.append((node, True))
                stack.extend((v, False) for v in outgoing[node] if v not in seen)
    seen.clear()
    cyclic = []
    for name in reversed(order):
        if name in seen:
            continue
        stack, group = [name], []
        while stack:
            node = stack.pop()
            if node not in seen:
                seen.add(node)
                group.append(node)
                stack.extend(incoming[node] - seen)
        if len(group) > 1 or name in outgoing[name]:
            cyclic.append(sorted(group))
    return sorted(cyclic)


def analyze(root):
    root = Path(root)
    st = root.lstat()
    if not stat.S_ISDIR(st.st_mode) or getattr(st, "st_file_attributes", 0) & 0x400:
        raise ValueError("expected-directory-without-links")
    records, links = [], []
    for name, family, data in _files(root):
        row = {"path": name, "family": family, "bytes": len(data),
               "sha256": hashlib.sha256(data).hexdigest()}
        records.append(row)

        def reference(line, kind, ref, scope, conditional_depth=0):
            if len(links) >= MAX_REFS or len(ref) > 1024:
                raise OverflowError("dependency-budget")
            links.append({"source": name, "line": line, "kind": kind,
                          "reference": ref, "scope": scope, "conditionalDepth": conditional_depth})

        start = len(links)
        try:
            if family == "elf":
                row["header"] = _elf(data)
                continue
            if b"\0" in data:
                raise ValueError("binary-or-unknown-text-encoding")
            try:
                text = data.decode("utf-8-sig")
                row["encoding"] = "utf-8"
            except UnicodeDecodeError:
                text = data.decode("latin-1")
                row["encoding"] = "latin-1-fallback"
            if any(len(line) > MAX_LINE for line in text.splitlines()):
                raise ValueError("line-budget")
            if family == "arduino-library":
                row["metadata"] = {k: v.strip() for line in text.splitlines()
                                   for k, sep, v in [line.partition("=")] if sep and
                                   k in ("name", "version", "architectures", "depends")}
            elif family in ("makefile", "compile-notes"):
                _build_metadata(text, row, reference)
            elif family == "vcd":
                row["trace"] = _vcd(text)
            elif family == "listing":
                row["addressRows"] = len(re.findall(r"(?m)^0x[\da-fA-F]+\s+0x[\da-fA-F]+\b", text))
            else:
                _source(family, text, row, reference)
        except ValueError as error:
            del links[start:]
            row["diagnostic"] = str(error)[:128]
    records.sort(key=lambda f: f["path"])
    links.sort(key=lambda l: (l["source"], l["line"], l["kind"], l["reference"]))
    _resolve(records, links)
    cycles = _cycles(records, links)
    summary = {"files": len(records), "families": dict(Counter(f["family"] for f in records)),
               "diagnostics": sum("diagnostic" in f for f in records),
               "pdeCandidates": dict(Counter(f.get("dialectCandidate", "unknown") for f in records
                                              if f["family"] == "pde")),
               "references": len(links), "statuses": dict(Counter(l["status"] for l in links)),
               "includeCycles": len(cycles), "vcdEvents": sum(len(f.get("trace", {}).get("changes", []))
                                                          for f in records)}
    return {"schema": SCHEMA, "scope": "lexical-static-subset", "summary": summary,
            "files": records, "links": links, "cycles": cycles}


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("root", type=Path)
    ap.add_argument("--output", type=Path, help="New detailed local graph outside input; contains relative names")
    args = ap.parse_args(argv)
    try:
        if args.output and args.output.resolve().is_relative_to(args.root.resolve()):
            raise ValueError("output-inside-source")
        graph = analyze(args.root)
        if args.output:
            with args.output.open("x", encoding="utf-8", newline="\n") as stream:
                json.dump(graph, stream, sort_keys=True, indent=2)
                stream.write("\n")
    except (OSError, OverflowError, ValueError) as error:
        ap.error(type(error).__name__ if isinstance(error, OSError) else str(error))
    print(json.dumps(graph["summary"], sort_keys=True))
    return 1 if graph["summary"]["diagnostics"] else 0


if __name__ == "__main__":
    raise SystemExit(main())
