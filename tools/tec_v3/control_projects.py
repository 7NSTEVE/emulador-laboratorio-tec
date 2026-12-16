"""Bounded static projection of MATLAB source and Simulink packages (TEC v3).

No MATLAB code, callbacks, external links, binaries, or macros are executed.
By default the CLI emits anonymous counts only. --detail exposes local names,
parameter values and paths inside the package; it is for local use only.
"""
from __future__ import annotations

import argparse
import copy
import hashlib
import io
import json
import math
import os
from pathlib import Path
import posixpath
import re
import stat
from urllib.parse import unquote
from xml.etree import ElementTree as ET
from xml.parsers import expat
import zipfile
import zlib

from tec_inventory import Limits, Skip, preflight
from matlab_numeric import literal, parse_expression, parse_program

MAX_FILE = 16 * 1024 * 1024
MAX_SOURCE = 1024 * 1024
LIMITS = Limits(members=2048, member_bytes=4 * 1024 * 1024, expanded_bytes=32 * 1024 * 1024)
SCHEMA = "tec.control-project.v1"
VARIABLE = re.compile(r"[A-Za-z][A-Za-z0-9_]*")
WORKSPACE_KEYS = {"Gain", "InitialCondition", "Value", "Numerator", "Denominator",
                  "A", "B", "C", "D", "SampleTime", "Time", "Before", "After"}
SOLVER_KEYS = {"StartTime", "StopTime", "FixedStep", "Solver", "SolverName", "SolverType",
               "MaxStep", "MinStep", "InitialStep", "RelTol", "AbsTol"}


def sha(data):
    return hashlib.sha256(data).hexdigest()


def _mask_line(line):
    """Conservative MATLAB string/comment masking; leave the transpose operator."""
    i, out = 0, []
    while i < len(line):
        c = line[i]
        if c == "%":
            break
        if c == "'" and i > 0 and (line[i-1].isalnum() or line[i-1] in "])}_."):
            out.append(c)
        elif c in ('"', "'"):
            out.append("?")
            i += 1
            while i < len(line):
                if line[i] == c:
                    if i + 1 < len(line) and line[i+1] == c:
                        i += 2
                        continue
                    break
                i += 1
        else:
            out.append(c)
        i += 1
    return "".join(out)


def matlab_source(data):
    if len(data) > MAX_SOURCE or b"\x00" in data:
        raise ValueError("invalid_matlab_source")
    try:
        text = data.decode("utf-8-sig")
        codec = "utf-8"
    except UnicodeDecodeError:
        text = data.decode("latin-1")
        codec = "latin-1-fallback"
    if len(text.splitlines()) > 50000:
        raise ValueError("source_line_limit")
    assignments, calls, functions, diagnostics = [], set(), [], set()
    level = 0
    for num, line in enumerate(text.splitlines(), 1):
        if line.strip() == "%{":
            level += 1
            continue
        if level:
            level -= line.strip() == "%}"
            continue
        line = _mask_line(line).strip()
        if not line:
            continue
        if line.startswith("function "):
            head = line.split("=", 1)[-1] if "=" in line else line[9:]
            name = VARIABLE.match(head.strip())
            if name:
                functions.append(name[0])
            continue
        if "..." in line:
            diagnostics.add("continued_expression")
        hit = re.match(r"([A-Za-z]\w*)\s*=(?!=)(.*)", line, re.ASCII)
        if hit:
            expression = hit[2].strip().removesuffix(";").strip()
            matrix = literal(expression)
            row = {"name": hit[1], "line": num, "literal": matrix}
            if matrix is not None:
                row["shape"] = [len(matrix), len(matrix[0])]
            else:
                row["symbols"] = sorted(set(re.findall(r"\b[A-Za-z]\w*", expression, re.ASCII)))
            try:
                row["ast"] = parse_expression(expression)
            except ValueError as error:
                row["ast_diagnostic"] = str(error)
            assignments.append(row)
        calls.update(re.findall(r"\b([A-Za-z]\w*)\s*\(", line, re.ASCII))
    if level:
        diagnostics.add("unclosed_block_comment")
    try:
        parse_program(text)
        all_numeric_syntax = True
    except ValueError:
        all_numeric_syntax = False
    return {"schema": SCHEMA, "type": "matlab-static", "sha256": sha(data),
            "all_numeric_syntax": all_numeric_syntax,
            "encoding": codec, "functions": functions, "assignments": assignments,
            "calls_or_indices": sorted(calls), "diagnostics": sorted(diagnostics)}


def _package(data):
    if len(data) > MAX_FILE:
        raise ValueError("archive_size_limit")
    stream = io.BytesIO(data)
    preflight(stream, len(data), LIMITS)
    parts, seen, total = {}, set(), 0
    with zipfile.ZipFile(stream) as archive:
        for info in archive.infolist():
            n = info.orig_filename
            if (not n or n != info.filename or "\\" in n or ":" in n or n.startswith("/") or
                    any(segment in ("", ".", "..") for segment in n.rstrip("/").split("/")) or
                    stat.S_ISLNK(info.external_attr >> 16)):
                raise ValueError("unsafe_member")
            if n.casefold() in seen:
                raise ValueError("ambiguous_member")
            seen.add(n.casefold())
            total += info.file_size
            if (info.flag_bits & 1 or info.compress_type not in (0, 8) or
                    info.file_size > LIMITS.member_bytes or total > LIMITS.expanded_bytes or
                    info.file_size > LIMITS.ratio * max(1, info.compress_size)):
                raise ValueError("unsupported_or_oversized_member")
            if info.is_dir():
                if info.file_size:
                    raise ValueError("directory_payload")
                continue
            parts[n] = archive.read(info)
    return parts


def _xml(data):
    # XML for the supported subset must be UTF-8. Reject entity declarations
    # before parsing, including UTF-16/32 disallowed by the NUL check.
    text = data.decode("utf-8-sig")
    if re.match(r"<\?xml\s", text):
        encoding = re.search(r'''encoding\s*=\s*["']([^"']+)''', text.partition("?>")[0])
        if encoding and encoding[1].lower() not in ("utf-8", "utf8"):
            raise ValueError("unsupported_xml_encoding")
    if b"\0" in data or b"<!DOCTYPE" in data or b"<!ENTITY" in data:
        raise ValueError("unsafe_xml")
    if data.count(b"<") > 100000:
        raise ValueError("node_limit")
    root = ET.fromstring(data)
    stack = [(root, 1)]
    while stack:
        el, depth = stack.pop()
        if depth > 80:
            raise ValueError("xml_depth_limit")
        stack.extend((child, depth+1) for child in el)
    return root


def _target(source, uri):
    uri = unquote(uri)
    if any(c in uri for c in ("\\", ":", "?", "#", "\x00")) or uri.startswith("//"):
        return None
    target = (uri[1:] if uri.startswith("/") else posixpath.join(posixpath.dirname(source), uri))
    target = posixpath.normpath(target)
    return None if target in (".", "..") or target.startswith("../") else target


def _relations(parts, diagnostics):
    links, keys = [], {}
    for name, data in parts.items():
        if not name.endswith(".rels"):
            continue
        prefix, relname = posixpath.split(name)
        if posixpath.basename(prefix) != "_rels":
            diagnostics.add("misplaced_relationship")
            continue
        source = posixpath.join(posixpath.dirname(prefix), relname[:-5])
        if source and source not in parts:
            diagnostics.add("missing_relationship_source")
        root = _xml(data)
        if root.tag.rsplit("}", 1)[-1] != "Relationships":
            raise ValueError("invalid_relationship_part")
        for item in root:
            if item.tag.rsplit("}", 1)[-1] != "Relationship":
                diagnostics.add("unknown_relationship_element")
                continue
            key, raw = item.get("Id", ""), item.get("Target", "")
            if not key or (source, key) in keys:
                raise ValueError("ambiguous_relationship_id")
            target = _target(source, raw)
            if item.get("TargetMode") == "External":
                status, target = "external", None
            elif not raw or not target:
                status = "invalid"
            else:
                status = "resolved" if target in parts else "missing"
            if status != "resolved":
                diagnostics.add(status + "_relationship")
            link = {"source": source, "id": key, "kind": item.get("Type", ""),
                    "target": target, "status": status}
            links.append(link)
            keys[source, key] = link
    return links, keys


def _props(block):
    return {el.get("Name"): el.text or "" for el in block.findall("P") if el.get("Name")}


def _graph(name, root, by_id, diagnostics):
    blocks, edges, children, sids = [], [], [], set()
    if root.tag != "System":
        raise ValueError("not_a_system")
    for block in root.findall("Block"):
        sid = block.get("SID")
        if not sid or sid in sids:
            raise ValueError("ambiguous_block_sid")
        sids.add(sid)
        ports = block.find("PortCounts")
        obj = {"sid": sid, "type": block.get("BlockType"), "name": block.get("Name"),
               "params": _props(block), "ports": {} if ports is None else dict(ports.attrib)}
        sub = block.find("System")
        if sub is not None:
            link = by_id.get((name, sub.get("Ref")))
            if link and link["status"] == "resolved" and link["kind"].endswith("/system"):
                obj["subsystem"] = link["target"]
                children.append(link["target"])
            else:
                diagnostics.add("unresolved_subsystem")
        blocks.append(obj)
    for line in root.findall("Line"):
        src = line.findtext("P[@Name='Src']", "")
        destinations = [x.text or "" for x in line.iter("P") if x.get("Name") == "Dst"]
        if not destinations:
            diagnostics.add("unconnected_line")
        for dst in destinations:
            for ep, direction in ((src, "out"), (dst, "in")):
                match = re.fullmatch(r"([^#]+)#" + direction + r":([1-9]\d*)", ep)
                if not match or match[1] not in sids:
                    diagnostics.add("unresolved_endpoint")
            edges.append({"src": src, "dst": dst})
    return {"part": name, "blocks": blocks, "edges": edges}, children


def _embedded_literals(model, diagnostics):
    """Inspect only the native model workspace's literal assignment subset.

    Non-data text invalidates the whole workspace. The variable names suffice
    for dependency inspection; no values are bound into a derived package.
    """
    nodes = model.findall("Model/ModelWorkspace") if model.tag == "ModelInformation" else []
    if not nodes:
        return set()

    def unsupported():
        diagnostics.add("unsupported_embedded_workspace")
        return set()

    if len(nodes) != 1 or (nodes[0].text or "").strip():
        return unsupported()
    fields = {}
    for child in nodes[0]:
        key = child.get("Name")
        if (child.tag != "P" or key not in {"WSMATLABCode", "WSDataSource"} or key in fields
                or len(child) or (child.tail or "").strip()):
            return unsupported()
        fields[key] = child.text or ""
    code = fields.get("WSMATLABCode", "")
    if (fields.get("WSDataSource", "").strip() != "MATLAB Code" or not code.isascii()
            or len(code) > 65536):
        return unsupported()
    names = set()
    for raw in code.split("\n"):
        line = raw.strip()
        if not line:
            continue
        match = re.fullmatch(r"([A-Za-z][A-Za-z0-9_]{0,62})[ \t]*=[ \t]*(.+);", line)
        if match is None or match[1] in names or len(names) >= 256:
            return unsupported()
        value = match[2].strip()
        if value.startswith(("-[", "+[")) or literal(value) is None:
            return unsupported()
        names.add(match[1])
    return names or unsupported()


def _workspace(systems, workspace, embedded, diagnostics):
    required = set()
    for graph in systems:
        for block in graph["blocks"]:
            for key, value in block["params"].items():
                if key not in WORKSPACE_KEYS or literal(value) is not None:
                    continue
                ref = value.strip().lstrip("+-")
                if VARIABLE.fullmatch(ref):
                    required.add(ref)
                else:
                    diagnostics.add("opaque_expression")
    # Explicit caller bindings take priority, as in the native importer.
    unbound = required - set(workspace)
    missing = sorted(unbound - embedded)
    if missing:
        diagnostics.add("missing_workspace")
    return {"required": sorted(required), "missing": missing, "embedded": sorted(embedded),
            "resolved_from_embedded": sorted(unbound & embedded)}


def _project(parts, workspace):
    diagnostics = set()
    links, keys = _relations(parts, diagnostics)
    def main_part(suffix):
        found = [r["target"] for r in links if not r["source"] and
                 r["kind"].endswith("/" + suffix) and r["status"] == "resolved"]
        if len(found) != 1:
            raise ValueError("missing_or_ambiguous_" + suffix)
        return found[0]

    diagram = main_part("blockDiagram")
    model = _xml(parts[diagram])
    roots = model.findall(".//System")
    if len(roots) != 1:
        raise ValueError("missing_or_ambiguous_root_system")
    root = roots[0]
    link = keys.get((diagram, root.get("Ref")))
    if not link or link["status"] != "resolved" or not link["kind"].endswith("/system"):
        raise ValueError("missing_root_system_relation")
    visited, active, systems = set(), set(), []

    def visit(name):
        if name in active:
            diagnostics.add("cyclic_subsystem")
            return
        if name in visited:
            return
        if len(active) >= 64:
            raise ValueError("hierarchy_too_deep")
        active.add(name)
        visited.add(name)
        graph, children = _graph(name, _xml(parts[name]), keys, diagnostics)
        systems.append(graph)
        for child in children:
            visit(child)
        active.remove(name)
    visit(link["target"])
    for name in parts:
        if name.startswith("simulink/systems/") and name.endswith(".xml") and name not in visited:
            diagnostics.add("unreachable_system")

    solver = {}
    for r in links:
        if not r["source"] and r["kind"].endswith("/configSetInfo") and r["status"] == "resolved":
            info = r["target"]
            active_cfg = [el.get("PartName", "") for el in _xml(parts[info]).iter("ConfigSet")
                          if el.get("Active") == "true"]
            configs = [p["target"] for p in links if p["source"] == info and
                       p["kind"].endswith("/configSet") and p["status"] == "resolved"
                       and p["target"] in [_target(info, x) for x in active_cfg]]
            if len(configs) != 1:
                diagnostics.add("unresolved_config")
            else:
                solver = {el.get("Name"): el.text for el in _xml(parts[configs[0]]).iter("P")
                          if el.get("Name") in SOLVER_KEYS}
    release = None
    if "metadata/mwcoreProperties.xml" in parts:
        release = _xml(parts["metadata/mwcoreProperties.xml"]).findtext("{*}matlabRelease")
    if not solver:
        diagnostics.add("missing_solver_metadata")
    if not release:
        diagnostics.add("missing_release_metadata")
    embedded = _embedded_literals(model, diagnostics)
    required = _workspace(systems, workspace, embedded, diagnostics)
    return {"schema": SCHEMA, "type": "simulink-static", "release": release,
            "members": [{"name": name, "size": len(raw), "sha256": sha(raw)}
                        for name, raw in parts.items()],
            "relationships": links, "systems": systems, "solver": solver,
            "workspace": required, "diagnostics": sorted(diagnostics)}


def slx_project(data, workspace=None):
    variables = {} if workspace is None else workspace
    if not isinstance(variables, dict) or any(
            not isinstance(k, str) or not VARIABLE.fullmatch(k) or not isinstance(v, str) or literal(v) is None
            for k, v in variables.items()):
        raise ValueError("only_literal_workspace_values")
    return dict(_project(_package(data), variables), sha256=sha(data))


def _patch_parameters(data, replacements):
    """Replace only simple XML parameter text. The caller validates all values."""
    _xml(data)
    parser = expat.ParserCreate()
    stack, spans, found = [], [], set()

    def start(name, attrs):
        stack.append((name, attrs, parser.CurrentByteIndex))

    def end(name):
        tag, attrs, begin = stack.pop()
        if (len(stack) != 2 or stack[0][0] != "System" or stack[1][0] != "Block"
                or tag != "P"):
            return
        block = stack[1][1]
        key = (block.get("SID"), block.get("BlockType"), attrs.get("Name"))
        if key not in replacements:
            return
        if key in found:
            raise ValueError("duplicate_parameter")
        found.add(key)
        # Count bytes via Expat, not Unicode string offsets. Reject weird opening
        # tags instead of accidentally replacing part of an attribute.
        first = data.index(b">", begin) + 1
        last = parser.CurrentByteIndex
        if (first >= last or b"<" in data[first:last] or b">" in data[first:last]
                or b"&" in data[first:last]):
            raise ValueError("parameter_not_simple_text")
        spans.append((first, last, replacements[key].encode("ascii")))

    parser.StartElementHandler = start
    parser.EndElementHandler = end
    parser.Parse(data, True)
    if found != set(replacements):
        raise ValueError("parameter_not_found")
    start_at, chunks = 0, []
    for first, last, replacement in spans:
        chunks.extend((data[start_at:first], replacement))
        start_at = last
    chunks.append(data[start_at:])
    return b"".join(chunks)


def _rewrite(data, changes=None):
    """Repackage only in memory, without extracting any member to disk."""
    changes = changes or {}
    buffer = io.BytesIO()
    with zipfile.ZipFile(io.BytesIO(data)) as src, zipfile.ZipFile(buffer, "w") as dst:
        dst.comment = src.comment
        for info in src.infolist():
            payload = src.read(info)
            if info.filename in changes:
                payload = _patch_parameters(payload, changes[info.filename])
            dst.writestr(copy.copy(info), payload)
    return buffer.getvalue()


def _verified_patch(data, original, expected, changes):
    edited = _rewrite(data, changes)
    actual = slx_project(edited)
    if (actual["systems"] != expected or actual["relationships"] != original["relationships"]
            or actual["solver"] != original["solver"] or actual["release"] != original["release"]
            or [r["name"] for r in actual["members"]] != [r["name"] for r in original["members"]]
            or [r for r in actual["members"] if r["name"] not in changes] !=
               [r for r in original["members"] if r["name"] not in changes]):
        raise ValueError("roundtrip_mismatch")
    return edited, actual


WORKSPACE_SCHEMA = "tec.workspace.v1"
MAX_WORKSPACE = 256 * 1024
BINDABLE = {("Gain", "Gain"), ("Integrator", "InitialCondition"), ("Constant", "Value")}


def _unique_keys(entries):
    out = {}
    for name, entry in entries:
        if name in out:
            raise ValueError("duplicate_workspace_key")
        out[name] = entry
    return out


def _numeric_matrix(value):
    matrix = [[value]] if type(value) in (int, float) else value
    if (not isinstance(matrix, list) or not matrix or not isinstance(matrix[0], list)
            or not matrix[0] or len(matrix) * len(matrix[0]) > 2048
            or any(not isinstance(row, list) or len(row) != len(matrix[0]) for row in matrix)):
        raise ValueError("workspace_not_numeric_matrix")
    for row in matrix:
        for x in row:
            if (type(x) not in (int, float) or type(x) is int and abs(x) > 2**53
                    or not math.isfinite(x)):
                raise ValueError("workspace_number_out_of_range")
    return matrix


def _render_matrix(matrix, negative=False):
    def number(v):
        v = -v if negative else v
        return str(v) if type(v) is int else repr(v)
    if len(matrix) == len(matrix[0]) == 1:
        return number(matrix[0][0])
    return "[" + ";".join(" ".join(map(number, row)) for row in matrix) + "]"


def parse_workspace(content, model_hash):
    """Read only explicit, finite JSON. Never import workscripts or execute code.

    Format: {"schema":"tec.workspace.v1","model_sha256":"<input SLX hash>",
             "variables":{"K":[[3,4]],"x_0":[[0],[1]],"scale":2}}
    Matrices are row-major: one-dimensional arrays have ambiguous orientation
    and are rejected. Binding to the file hash prevents accidental reuse.
    """
    if len(content) > MAX_WORKSPACE:
        raise ValueError("workspace_too_large")
    try:
        doc = json.loads(content.decode("utf-8-sig"), object_pairs_hook=_unique_keys)
    except RecursionError as exc:
        raise ValueError("workspace_too_deep") from exc
    if (not isinstance(doc, dict) or set(doc) != {"schema", "model_sha256", "variables"}
            or doc["schema"] != WORKSPACE_SCHEMA):
        raise ValueError("invalid_workspace_schema")
    if doc["model_sha256"] != model_hash:
        raise ValueError("workspace_model_hash_mismatch")
    table = doc["variables"]
    if (not isinstance(table, dict) or not 0 < len(table) <= 256
            or any(not VARIABLE.fullmatch(key) or len(key) > 63 for key in table)):
        raise ValueError("invalid_workspace_names")
    values = {key: _numeric_matrix(value) for key, value in table.items()}
    if any(literal(_render_matrix(mat)) is None for mat in values.values()):
        raise ValueError("workspace_literal_too_long")
    return values


def _state_dimensions(values):
    # For the supported state-feedback / observer convention only. This is not
    # a general signal-dimension inference engine for arbitrary SLX graphs.
    if not {"A", "B", "C"} <= values.keys() or not ({"K", "L"} & values.keys()):
        return
    n, m, p = len(values["A"]), len(values["B"][0]), len(values["C"])
    expected = {"A": (n, n), "B": (n, m), "C": (p, n), "K": (m, n), "L": (n, p),
                "x_0": (n, 1), "xh_0": (n, 1)}
    for key in values.keys() & expected.keys():
        if (len(values[key]), len(values[key][0])) != expected[key]:
            raise ValueError("state_workspace_shape_mismatch")


def bind_workspace(data, content):
    """Materialize supported signed variable references into a new data package.

    The input must be an exact match, not a partial overlay. This validates
    structure and dimensions for known conventions, not provenance or physics.
    """
    original = slx_project(data)
    if any(d not in {"missing_workspace", "missing_release_metadata", "missing_solver_metadata"}
           for d in original["diagnostics"]):
        raise ValueError("unresolved_structure")
    values = parse_workspace(content, original["sha256"])
    required = set(original["workspace"]["required"])
    if required - values.keys():
        raise ValueError("missing_workspace_variables")
    if values.keys() - required:
        raise ValueError("unused_workspace_variables")
    _state_dimensions(values)
    expected, changes, bytes_changed = copy.deepcopy(original["systems"]), {}, 0
    for system in expected:
        for block in system["blocks"]:
            for name, old in block["params"].items():
                if name not in WORKSPACE_KEYS or literal(old) is not None:
                    continue
                match = re.fullmatch(r"([+-]?)([A-Za-z]\w*)", old.strip(), re.ASCII)
                if not match or (block["type"], name) not in BINDABLE:
                    raise ValueError("unsupported_workspace_reference")
                new = _render_matrix(values[match[2]], negative=match[1] == "-")
                bytes_changed += len(new)
                if bytes_changed > MAX_FILE or literal(new) is None:
                    raise ValueError("workspace_expansion_limit")
                block["params"][name] = new
                key = (block["sid"], block["type"], name)
                changes.setdefault(system["part"], {})[key] = new
    edited, actual = _verified_patch(data, original, expected, changes)
    if not changes or actual["workspace"]["required"]:
        raise ValueError("incomplete_binding")
    return edited, {"before": original["sha256"], "after": actual["sha256"],
                    "workspace_sha256": sha(content), "variables": len(values),
                    "references": sum(map(len, changes.values())), "systems_updated": len(changes),
                    "other_members_verified": len(actual["members"]) - len(changes),
                    "scope": "literal_binding_only", "diagnostics": actual["diagnostics"]}


def verify_repack(data):
    """Verify the projection and every payload after a no-edit package roundtrip.

    This asserts member names, order and hashes, not identical ZIP compression
    or compatibility with a separate vendor implementation.
    """
    parts = _package(data)
    projected = _project(parts, {})
    after = _package(_rewrite(data))
    if projected != _project(after, {}) or list(parts) != list(after) or parts != after:
        raise ValueError("repack_mismatch")
    return len(parts)


def edit_gain(data, system, sid, value):
    """Edit one literal Gain, then re-read graph and verify all untouched members."""
    original = slx_project(data)
    if any(d not in {"missing_release_metadata", "missing_solver_metadata", "missing_workspace"}
           for d in original["diagnostics"]):
        raise ValueError("unresolved_structure")
    expected = copy.deepcopy(original["systems"])
    hits = [b for g in expected if g["part"] == system for b in g["blocks"]
            if b["sid"] == sid and b["type"] == "Gain"]
    if len(hits) != 1:
        raise ValueError("gain_not_unique")
    before, after = literal(hits[0]["params"].get("Gain", "")), literal(value)
    if (before is None or after is None or not value.isascii() or
            (len(before), len(before[0])) != (len(after), len(after[0]))):
        raise ValueError("literal_shape_mismatch")
    hits[0]["params"]["Gain"] = value
    changes = {system: {(sid, "Gain", "Gain"): value}}
    return _verified_patch(data, original, expected, changes)[0]


def _regular(node):
    mode = node.lstat()
    return not (stat.S_ISLNK(mode.st_mode) or getattr(mode, "st_file_attributes", 0) & 0x400)


def _files(root):
    if not _regular(root):
        raise ValueError("linked_input")
    if root.is_file():
        if root.suffix.lower() not in (".slx", ".m"):
            raise ValueError("unsupported_extension")
        yield root
        return
    def fail(error):
        raise error
    for base, dirs, files in os.walk(root, onerror=fail, followlinks=False):
        dirs[:] = sorted(d for d in dirs if _regular(Path(base) / d))
        for f in sorted(files):
            path = Path(base) / f
            if path.suffix.lower() in (".slx", ".m") and _regular(path) and path.is_file():
                yield path


def scan(root, *, detail=False, verify_gain=False):
    summary = dict(matlab=0, assignments=0, literal_assignments=0, numeric_ast=0,
                   unsupported_ast=0, all_numeric_syntax=0, slx=0,
                   members=0, systems=0, blocks=0, edges=0,
                   relationships=0, resolved=0, missing_workspace_models=0,
                   embedded=0, resolved_from_embedded=0, embedded_workspace_models=0,
                   unsupported_embedded_workspace_models=0,
                   repacked_models=0, repacked_members=0,
                   gain_roundtrips=0, unmodified_member_checks=0, failed=0)
    report = {"schema": SCHEMA, "mode": "static", "summary": summary, "files": []}
    total = 0
    for number, path in enumerate(_files(Path(root)), 1):
        if number > 5000:
            raise ValueError("file_count_limit")
        limit = MAX_SOURCE if path.suffix.lower() == ".m" else MAX_FILE
        try:
            with path.open("rb") as fp:
                data = fp.read(limit + 1)
            total += len(data)
            if total > 256 * 1024 * 1024:
                raise OverflowError("control_corpus_limit")
            if path.suffix.lower() == ".m":
                obj = matlab_source(data)
                summary["matlab"] += 1
                item = {"assignments": len(obj["assignments"]),
                        "literal_assignments": sum(a["literal"] is not None for a in obj["assignments"]),
                        "numeric_ast": sum("ast" in a for a in obj["assignments"]),
                        "unsupported_ast": sum("ast_diagnostic" in a for a in obj["assignments"]),
                        "all_numeric_syntax": int(obj["all_numeric_syntax"]),
                        "functions": len(obj["functions"]), "call_or_index_names": len(obj["calls_or_indices"])}
                reasons = {}
                for row in obj["assignments"]:
                    if "ast_diagnostic" in row:
                        key = row["ast_diagnostic"]
                        reasons[key] = reasons.get(key, 0) + 1
                item["ast_rejections"] = reasons
                for key in ("assignments", "literal_assignments", "numeric_ast", "unsupported_ast",
                            "all_numeric_syntax"):
                    summary[key] += item[key]
            else:
                obj = slx_project(data)
                item = {"members": len(obj["members"]), "relationships": len(obj["relationships"]),
                        "resolved": sum(l["status"] == "resolved" for l in obj["relationships"]),
                        "systems": len(obj["systems"]), "blocks": sum(len(g["blocks"]) for g in obj["systems"]),
                        "edges": sum(len(g["edges"]) for g in obj["systems"]),
                        "embedded": len(obj["workspace"]["embedded"]),
                        "resolved_from_embedded": len(obj["workspace"]["resolved_from_embedded"]),
                        "embedded_workspace_models": int(bool(obj["workspace"]["embedded"])),
                        "unsupported_embedded_workspace_models": int(
                            "unsupported_embedded_workspace" in obj["diagnostics"]),
                        "missing_workspace_models": int(bool(obj["workspace"]["missing"]))}
                if verify_gain:
                    item.update(repacked_models=1, repacked_members=verify_repack(data))
                    for system in obj["systems"]:
                        for block in system["blocks"]:
                            if block["type"] != "Gain":
                                continue
                            matrix = literal(block["params"].get("Gain", ""))
                            if matrix is None:
                                continue
                            matrix[0][0] = 0.0 if matrix[0][0] != 0.0 else 1.0
                            expr = "[" + ";".join(" ".join(map(str, row)) for row in matrix) + "]"
                            edited = edit_gain(data, system["part"], block["sid"], expr)
                            item.update(gain_roundtrips=1, unmodified_member_checks=len(obj["members"])-1)
                            if detail:
                                obj["gain_edit"] = {"system": system["part"], "sid": block["sid"],
                                                    "after": expr, "sha256": sha(edited)}
                            break
                        if "gain_roundtrips" in item:
                            break
                summary["slx"] += 1
                for key, value in item.items():
                    summary[key] += value
                item["release"] = obj["release"]
            item.update(type=obj["type"], sha256=obj["sha256"], diagnostics=obj["diagnostics"])
            if detail:
                item["graph"] = obj
        except (ValueError, LookupError, ET.ParseError, Skip, OSError, RuntimeError, EOFError, zipfile.BadZipFile,
                expat.ExpatError, zlib.error) as exc:
            summary["failed"] += 1
            item = {"error": type(exc).__name__, "ordinal": number}
            if detail:
                item["diagnostic"] = str(exc)
        report["files"].append(item)
    return report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("--detail", action="store_true")
    parser.add_argument("--verify-gain", action="store_true", help="Repack all SLX in memory; edit one literal per eligible model.")
    action = parser.add_mutually_exclusive_group()
    action.add_argument("--gain", nargs=3, metavar=("SYSTEM_XML", "SID", "LITERAL"))
    action.add_argument("--workspace", type=Path, help=(
        "Bind tec.workspace.v1 JSON with model_sha256 and variables (scalars or nested row arrays). "
        "Materializes supported Gain, Integrator.InitialCondition and Constant.Value parameters."))
    parser.add_argument("--output", type=Path, help="New .slx for --gain or --workspace; never overwritten.")
    args = parser.parse_args()
    try:
        if args.gain or args.workspace or args.output:
            if (not (args.gain or args.workspace) or not args.output or args.source.suffix.lower() != ".slx"
                    or args.output.suffix.lower() != ".slx" or not _regular(args.source)
                    or not args.source.is_file() or args.detail or args.verify_gain):
                parser.error("provide --gain or --workspace with one .slx and --output new.slx only")
            with args.source.open("rb") as fp:
                data = fp.read(MAX_FILE + 1)
            if args.workspace:
                if (args.workspace.suffix.lower() != ".json" or not _regular(args.workspace)
                        or not args.workspace.is_file()):
                    parser.error("workspace must be a regular JSON file")
                with args.workspace.open("rb") as fp:
                    edited, receipt = bind_workspace(data, fp.read(MAX_WORKSPACE + 1))
            else:
                edited = edit_gain(data, *args.gain)
                receipt = {"before": sha(data), "after": sha(edited), "verified_edit": True}
            with args.output.open("xb") as dst:
                dst.write(edited)
            print(json.dumps(receipt, sort_keys=True))
            return 0
        report = scan(args.source, detail=args.detail, verify_gain=args.verify_gain)
        print(json.dumps(report, sort_keys=True, ensure_ascii=True, indent=2))
        return int(report["summary"]["failed"] > 0)
    except (ValueError, LookupError, OverflowError, Skip, ET.ParseError, OSError, RuntimeError,
            zipfile.BadZipFile, zlib.error, expat.ExpatError) as exc:
        parser.error(str(exc))


if __name__ == "__main__":
    raise SystemExit(main())
