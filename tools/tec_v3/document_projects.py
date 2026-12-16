"""Read-only P2 inspection of TEC resources; no rendering, macros, or code execution.

Use: python -B tools/tec_v3/document_projects.py ROOT [--output NEW_JSON]
     [--sevenzip ABSOLUTE_PATH_TO_TRUSTED_7Z]
ZIP entry ordinals and anonymous IDs join the H0 inventory. No file names, URLs,
document content, or original scripts are copied into the report.
"""
from __future__ import annotations

import argparse
import ast
from collections import Counter, defaultdict
import hashlib
import io
import json
import os
from pathlib import Path, PurePosixPath
import re
import stat
import struct
import subprocess
import sys
import threading
import tokenize
from urllib.parse import unquote, urlsplit
from xml.etree import ElementTree as ET
import zipfile
import zlib

if __package__:
    from .tec_inventory import Limits, Skip, identity, preflight
else:
    from tec_inventory import Limits, Skip, identity, preflight


OFFICE = {".docx": "wordprocessingml.document", ".pptx": "presentationml.presentation",
          ".xlsx": "spreadsheetml.sheet"}
HEADER = {".pdf", ".mp4", ".mp3", ".gif", ".bmp", ".jpg", ".jpeg", ".jfif", ".png"}
XML_LIMIT = 2 * 1024 * 1024
REL = "{http://schemas.openxmlformats.org/package/2006/relationships}"
TYPES = "{http://schemas.openxmlformats.org/package/2006/content-types}"
DOCUMENT = {"http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument",
            "http://purl.oclc.org/ooxml/officeDocument/relationships/officeDocument"}
EDGES = set("officeDocument image notesSlide slideMaster slideLayout slide theme comments "
            "hyperlink video audio media worksheet drawing chart externalLink externalLinkPath "
            "embeddedPackage package oleObject vbaProject styles sharedStrings".split())
SAFE_MODULES = set("Adafruit_ADS1x15 RPi smbus smbus2 serial numpy scipy matplotlib PIL "
                   "tkinter PyQt5 gpiozero board busio adafruit_ads1x15 pandas".split())


def _unclear(name):
    # Package member names are never passed to filesystem resolution.
    return (not name or "\\" in name or ":" in name or
            any(ord(c) < 32 for c in name) or
            any(part in {"", ".", ".."} for part in name.split("/")))


def _xml(archive, entry, expected):
    # Decode as UTF-8 before detection: never let an XML encoding directive
    # switch the parser to a different interpretation of the checked input.
    if entry.file_size > XML_LIMIT:
        raise Skip("xml_size_limit")
    text = archive.read(entry).decode("utf-8-sig")
    if ("\0" in text or "<!DOCTYPE" in text or "<!ENTITY" in text or
            text.count("<") > 25000):
        raise Skip("xml_policy")
    tree = ET.fromstring(text)
    if tree.tag != expected:
        raise Skip("xml_structure")
    return tree


def _resolve(source, target, mode):
    """OPC target relative to its owning part, NOT to the .rels directory."""
    if mode == "External":
        return "external", None
    if mode != "Internal" or not target:
        return "invalid", None
    try:
        ref = urlsplit(target)
        path = unquote(ref.path, errors="strict")
    except ValueError:
        return "invalid", None
    if ref.scheme or ref.netloc or path.startswith(("//", "\\")):
        return "external_unmarked", None
    if ref.query or re.search(r"%(?:2f|5c)", ref.path, re.I):
        return "invalid", None
    if not path:
        return ("internal", source) if source and ref.fragment else ("invalid", None)
    parts = [] if path.startswith("/") else source.split("/")[:-1]
    for part in path.removeprefix("/").split("/"):
        if part == "..":
            if not parts:
                return "outside_package", None
            parts.pop()
        elif part != ".":
            parts.append(part)
    resolved = "/".join(parts)
    return ("invalid", None) if _unclear(resolved) else ("internal", resolved)


def inspect_office(stream, size, file_id, extension, limits=Limits()):
    """Read the OPC graph only; H0 independently verifies payload hashes."""
    count = preflight(stream, size, limits)
    with zipfile.ZipFile(stream) as archive:
        items = archive.infolist()
        if len(items) != count:
            raise Skip("index_mismatch")
        lookup = {}
        ids = {"": file_id}
        metadata_size = 0
        for ordinal, entry in enumerate(items):
            name = entry.orig_filename
            if entry.is_dir():
                continue
            if _unclear(name) or stat.S_ISLNK(entry.external_attr >> 16):
                raise Skip("unsafe_part")
            if name in lookup:
                raise Skip("duplicate_part")
            if name == "[Content_Types].xml" or name.endswith(".rels"):
                metadata_size += entry.file_size
                if (metadata_size > 8 * XML_LIMIT or entry.flag_bits & 1 or
                        entry.compress_type not in {zipfile.ZIP_STORED, zipfile.ZIP_DEFLATED} or
                        entry.file_size > max(1, entry.compress_size) * limits.ratio):
                    raise Skip("metadata_limit_or_codec")
            lookup[name] = entry
            ids[name] = identity(file_id, ordinal, name)
        if "[Content_Types].xml" not in lookup or "_rels/.rels" not in lookup:
            raise Skip("missing_opc_manifest")
        types = _xml(archive, lookup["[Content_Types].xml"], TYPES + "Types")
        main_type = "application/vnd.openxmlformats-officedocument." + OFFICE[extension] + ".main+xml"
        roots = {node.get("PartName", "").removeprefix("/") for node in types.findall(TYPES + "Override")
                 if node.get("ContentType") == main_type}
        issues = Counter()
        edges = []
        main = []
        for name, part in lookup.items():
            if not name.endswith(".rels"):
                continue
            if name == "_rels/.rels":
                source = ""
            else:
                path = PurePosixPath(name)
                if path.parent.name != "_rels" or len(path.name) <= 5:
                    issues["bad_relationship_part"] += 1
                    continue
                source = str(path.parent.parent / path.name[:-5])
                if source not in lookup:
                    issues["orphan_relationship_part"] += 1
                    continue
            tree = _xml(archive, part, REL + "Relationships")
            seen = set()
            for ordinal, node in enumerate(tree):
                if len(edges) >= 20000:
                    raise Skip("relationship_limit")
                key = node.get("Id")
                if node.tag != REL + "Relationship" or not key or not node.get("Type"):
                    issues["invalid_relationship"] += 1
                    continue
                if key in seen:
                    issues["duplicate_relationship_id"] += 1
                seen.add(key)
                value = node.get("Type")
                kind = value.rsplit("/", 1)[-1]
                status, target = _resolve(source, node.get("Target"), node.get("TargetMode", "Internal"))
                if status == "internal":
                    status = "resolved" if target in lookup else "missing"
                if status not in {"resolved", "external"}:
                    issues[status] += 1
                if not source and value in DOCUMENT:
                    main.append(target)
                edges.append({"id": identity(ids[name], ordinal, key), "source": ids[source],
                              "target": ids.get(target), "status": status,
                              "kind": kind if kind in EDGES else "other"})
        if len(main) != 1 or main[0] not in roots or main[0] not in lookup:
            issues["main_part_mismatch"] += 1
        return {"scope": "opc_graph", "parts": len(lookup), "issues": dict(issues),
                "family_verified": not issues["main_part_mismatch"],
                "relationship_parts": sum(n.endswith(".rels") for n in lookup),
                "relations": edges}


def inspect_header(prefix):
    """Signature only, with dimensions when unambiguous; no payload decoder."""
    pdf = re.match(rb"%PDF-(\d\.\d)", prefix)
    if pdf:
        return {"signature": "pdf", "version": pdf[1].decode("ascii")}
    if prefix[4:8] == b"ftyp" and len(prefix) >= 16:
        return {"signature": "isobmff"}
    if prefix.startswith(b"ID3") and len(prefix) >= 10:
        return {"signature": "id3"}
    if len(prefix) >= 4 and prefix[0] == 255 and prefix[1] & 0xe6 == 0xe2 and prefix[2] >> 4 != 15:
        return {"signature": "mpeg_layer_3_candidate"}
    if prefix.startswith(b"\xff\xd8\xff"):
        return {"signature": "jpeg"}
    if prefix.startswith((b"GIF87a", b"GIF89a")) and len(prefix) >= 10:
        w, h = struct.unpack_from("<HH", prefix, 6)
        return {"signature": "gif", "width": w, "height": h}
    if prefix.startswith(b"\x89PNG\r\n\x1a\n") and len(prefix) >= 26 and prefix[12:16] == b"IHDR":
        w, h = struct.unpack_from(">II", prefix, 16)
        return {"signature": "png", "width": w, "height": h, "alpha_channel": prefix[25] in {4, 6}}
    if prefix.startswith(b"BM") and len(prefix) >= 26 and int.from_bytes(prefix[14:18], "little") >= 40:
        w, h = struct.unpack_from("<ii", prefix, 18)
        return {"signature": "bmp", "width": w, "height": abs(h)}
    return {"signature": "unrecognized"}


def _seven_call(tool, args, cap):
    """Consume only bounded stdout from an explicitly chosen 7-Zip binary."""
    proc = subprocess.Popen([str(tool), *args], cwd=tool.parent, stdin=subprocess.DEVNULL,
                            stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, shell=False,
                            creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
    timer = threading.Timer(10, proc.kill)
    timer.start()
    try:
        with proc.stdout:
            output = proc.stdout.read(cap + 1)
        if len(output) > cap:
            raise Skip("seven_output_limit")
        if proc.wait(timeout=10):
            raise Skip("seven_read_error")
        return output
    finally:
        timer.cancel()
        if proc.poll() is None:
            proc.kill()
        proc.wait()


def _seven_index(data):
    entries = []
    total = 0
    seen = set()
    for ordinal, block in enumerate(re.split(r"\n{2,}", data.decode("utf-8").replace("\r\n", "\n").strip())):
        if ordinal >= 256:
            raise Skip("seven_member_limit")
        props = {}
        for line in block.splitlines():
            k, separator, v = line.partition(" = ")
            if not separator or k in props:
                raise Skip("ambiguous_listing")
            props[k] = v
        name = props.get("Path", "").replace("\\", "/")
        if (_unclear(name) or name.casefold() in seen or any(x in name for x in "*?") or
                name.startswith(("@", "-")) or not props.get("Size", "").isdigit()):
            raise Skip("invalid_seven_member")
        seen.add(name.casefold())
        if props.get("Attributes", "").startswith("D") or props.get("Folder") == "+":
            continue
        size = int(props["Size"])
        total += size
        if total > 32 * 1024 * 1024 or props.get("Encrypted") != "-" or any(
                key in props for key in ("Link", "Symbolic Link", "Hard Link")):
            raise Skip("seven_policy")
        if name.casefold().endswith(".py") and size > 256 * 1024:
            raise Skip("source_limit")
        # Preserve the raw separators for H0's deterministic ID. Validation
        # above uses normalized names, also rejecting separator aliases.
        entries.append((ordinal, props["Path"], size))
    return entries


def _python_source(raw, local):
    # Parsing a Unicode string avoids invoking any codec named by the source.
    if len(raw) > 256 * 1024:
        return {"status": "source_limit"}
    try:
        text = raw.decode("utf-8-sig")
        logical_length = 0
        for number, token in enumerate(tokenize.generate_tokens(io.StringIO(text).readline)):
            # Limit recursive expression chains before entering the AST builder.
            logical_length = 0 if token.type == tokenize.NEWLINE else logical_length + 1
            if number >= 50000 or logical_length > 1500:
                return {"status": "source_limit"}
        tree = ast.parse(text)
    except (SyntaxError, ValueError, RecursionError, OverflowError, tokenize.TokenError):
        return {"status": "unparsed"}
    imports, variables = [], 0
    for node in ast.walk(tree):
        if isinstance(node, ast.Import):
            refs = [item.name.split(".")[0] for item in node.names]
        elif isinstance(node, ast.ImportFrom):
            if node.level:
                imports.append({"status": "relative_unresolved"})
                continue
            refs = [(node.module or "").split(".")[0]]
        else:
            if isinstance(node, ast.Call) and (getattr(node.func, "id", None) == "__import__" or
                                             getattr(node.func, "attr", None) == "import_module"):
                variables += 1
            continue
        for name in refs:
            if name in local:
                deps = local[name]
                imports.append({"status": "local_candidate" if len(deps) == 1 else "ambiguous",
                                "candidates": deps})
            elif name in sys.stdlib_module_names:
                imports.append({"status": "stdlib", "module": name})
            else:
                imports.append({"status": "external_unverified",
                                "module": name if name in SAFE_MODULES else None,
                                "module_id": hashlib.sha256(name.encode()).hexdigest()})
    return {"status": "parsed", "imports": imports, "dynamic_calls_unresolved": variables}


def inspect_python(path, file_id, tool):
    if path.stat().st_size > 16 * 1024 * 1024:
        raise Skip("seven_input_limit")
    listing = _seven_call(tool, ["l", "-t7z", "-slt", "-ba", "-sccUTF-8", "--", str(path)], 512 * 1024)
    entries = _seven_index(listing)
    modules = defaultdict(list)
    for ordinal, name, _ in entries:
        if name.endswith(".py"):
            modules[PurePosixPath(name.replace("\\", "/")).stem].append(identity(file_id, ordinal, name))
    members = []
    for ordinal, name, size in entries:
        ext = PurePosixPath(name.replace("\\", "/")).suffix.lower()
        row = {"id": identity(file_id, ordinal, name), "size": size,
               "kind": ext if ext in {".py", ".pyc", ".save"} else "other",
               "status": "listed_only"}
        if ext == ".py":
            content = _seven_call(tool, ["e", "-t7z", "-so", "-spd", "--", str(path), name], size)
            if len(content) != size:
                raise Skip("seven_size_mismatch")
            row["sha256"] = hashlib.sha256(content).hexdigest()
            row.update(_python_source(content, modules))
        members.append(row)
    return {"scope": "static_python", "members": members}


def _files(root, errors):
    queue = [(root, identity("tec-v3", 0, "root"), 0)]
    budget = 100000
    while queue:
        directory, pid, depth = queue.pop()
        if depth > 64:
            raise Skip("depth_limit")
        try:
            with os.scandir(directory) as scan:
                entries = []
                for entry in scan:
                    budget -= 1
                    if budget < 0:
                        raise Skip("file_limit")
                    entries.append(entry)
        except OSError:
            errors["directory_access"] += 1
            continue
        for i, entry in enumerate(sorted(entries, key=lambda e: (e.name.casefold(), e.name))):
            pid2 = identity(pid, i, entry.name)
            try:
                # DirEntry.stat() may report st_ino=0 on Windows.
                st = Path(entry.path).stat(follow_symlinks=False)
            except OSError:
                errors["stat_failed"] += 1
                continue
            if stat.S_ISLNK(st.st_mode) or getattr(st, "st_file_attributes", 0) & 0x400:
                errors["link_or_reparse"] += 1
            elif stat.S_ISDIR(st.st_mode):
                queue.append((Path(entry.path), pid2, depth + 1))
            elif stat.S_ISREG(st.st_mode):
                yield Path(entry.path), pid2, st


def inspect_corpus(root, *, sevenzip=None):
    root = Path(root).resolve(strict=True)
    if not root.is_dir():
        raise Skip("not_directory")
    tool = None
    if sevenzip:
        tool = Path(sevenzip).resolve(strict=True)
        if (not Path(sevenzip).is_absolute() or not tool.is_file() or tool.is_relative_to(root)
                or tool.name.casefold() not in {"7z.exe", "7zz", "7z"}):
            raise Skip("invalid_sevenzip")
    documents = []
    graph_edges = 0
    statuses, edges, sources, errors, kinds, signatures = (Counter() for _ in range(6))
    for path, file_id, stat_before in _files(root, errors):
        extension = path.suffix.lower()
        if extension not in OFFICE and extension not in HEADER and extension != ".7z":
            continue
        kinds[extension] += 1
        row = {"id": file_id, "kind": extension, "size": stat_before.st_size}
        try:
            if extension == ".7z":
                if tool:
                    row.update(inspect_python(path, file_id, tool))
                else:
                    row["scope"] = "sevenzip_not_configured"
            else:
                with path.open("rb") as stream:
                    if extension in OFFICE:
                        row.update(inspect_office(stream, stat_before.st_size, file_id, extension))
                    else:
                        row.update(scope="header_only", **inspect_header(stream.read(64)))
            stat_after = path.stat(follow_symlinks=False)
            if any(getattr(stat_after, k) != getattr(stat_before, k) for k in ("st_ino", "st_mtime_ns", "st_size")):
                raise Skip("changed_during_scan")
        except (Skip, OSError, RuntimeError, EOFError, ValueError, ET.ParseError, zipfile.BadZipFile,
                zlib.error, struct.error, subprocess.SubprocessError) as err:
            code = str(err) if isinstance(err, Skip) else "read_or_structure_error"
            row = {"id": file_id, "kind": extension, "scope": "failed", "error": code}
            errors[code] += 1
        graph_edges += len(row.get("relations", []))
        graph_edges += sum(len(member.get("imports", [])) for member in row.get("members", []))
        if graph_edges > 100000:
            raise Skip("graph_limit")
        statuses[row["scope"]] += 1
        if "signature" in row:
            signatures[row["signature"]] += 1
        edges.update(edge["status"] for edge in row.get("relations", []))
        sources.update(member["status"] for member in row.get("members", []))
        documents.append(row)
    summary = {"schema": "tec.v3.documents/1", "by_kind": dict(kinds), "by_scope": dict(statuses),
               "signatures": dict(signatures), "errors": dict(errors), "relationship_states": dict(edges),
               "opc_parts": sum(row.get("parts", 0) for row in documents),
               "opc_families_verified": sum(row.get("family_verified", False) for row in documents),
               "opc_with_issues": sum(bool(row.get("issues")) for row in documents),
               "python_member_states": dict(sources)}
    return {"summary": summary, "documents": documents}


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path)
    parser.add_argument("--sevenzip", type=Path)
    parser.add_argument("--output", type=Path)
    args = parser.parse_args(argv)
    try:
        root = args.root.resolve(strict=True)
        if args.output and args.output.resolve().is_relative_to(root):
            raise Skip("output_inside_source")
        report = inspect_corpus(root, sevenzip=args.sevenzip)
        if args.output:
            with args.output.open("x", encoding="utf-8", newline="\n") as out:
                json.dump(report, out, sort_keys=True, indent=2)
                out.write("\n")
        print(json.dumps(report["summary"], sort_keys=True))
        return 1 if report["summary"]["errors"] else 0
    except (OSError, Skip, ValueError) as err:
        print(json.dumps({"error": str(err) if isinstance(err, Skip) else "io_error"}))
        return 2


if __name__ == "__main__":
    raise SystemExit(main())

