"""Read-only transitional DOCX story reader, not a renderer or a field engine.

read_document(stream, size, file_id) returns private in-memory records in source
order per story. Parent and paragraph indices are zero based within each story;
section references identify headers and footers, not rendered pages. We choose
the first markup-compatibility branch once; this is not Word feature negotiation.
scan(root) and the CLI expose aggregate data only. No content or URLs in reports.

Usage: python -B tools/tec_v3/docx_reader.py ROOT [--output NEW_JSON]
"""
from __future__ import annotations

import argparse
from collections import Counter
import json
from pathlib import Path, PurePosixPath
import struct
from xml.etree import ElementTree as ET
from xml.parsers import expat
import zipfile
import zlib

if __package__:
    from . import document_projects as opc
else:
    import document_projects as opc

Skip = opc.Skip
W = "http://schemas.openxmlformats.org/wordprocessingml/2006/main|"
R = "http://schemas.openxmlformats.org/officeDocument/2006/relationships"
MC = "http://schemas.openxmlformats.org/markup-compatibility/2006|"
MAX_PART = 16 * 1024 * 1024
MAX_STORIES_BYTES = 24 * 1024 * 1024
MAX_NODES = 350000
MAX_RECORDS = 100000
MAX_CHARS = 2000000
STRUCTURES = {W + k: v for k, v in {"p": "paragraph", "tbl": "table", "tr": "row",
              "tc": "cell", "txbxContent": "textbox", "sectPr": "section"}.items()}
ROOTS = {"document": W + "document", "header": W + "hdr", "footer": W + "ftr"}
CONTROL = {W + "tab": "\t", W + "br": "\n", W + "cr": "\r",
           W + "noBreakHyphen": "\u2011", W + "softHyphen": "\u00ad"}
OMIT = {W + key: value for key, value in {
    "del": "deletion", "moveFrom": "moved_from", "instrText": "field_instruction",
    "altChunk": "alternate_chunk", "object": "object", "sym": "symbol",
    "sectPrChange": "prior_section", "pPrChange": "prior_paragraph_properties",
    "tcPrChange": "prior_cell_properties"}.items()}
OMIT["http://schemas.openxmlformats.org/officeDocument/2006/math|oMath"] = "math"


def _story(archive, part, kind, part_id, links, totals):
    """Bounded event parser. Never expand a table grid or follow a relationship."""
    records, tags, active, alternate = [], [], [], []
    omitted = Counter()
    skip_depth = 0
    body_count = 0

    def add(label, **values):
        totals["records"] += 1
        if totals["records"] > MAX_RECORDS:
            raise Skip("record_limit")
        index = len(records)
        records.append({"kind": label, "parent": active[-1] if active else None, **values})
        return index

    def start(tag, attrs):
        nonlocal skip_depth, body_count
        totals["nodes"] += 1
        if totals["nodes"] > MAX_NODES or len(tags) >= 128 or len(attrs) > 256:
            raise Skip("xml_structure_limit")
        if not tags and tag != ROOTS[kind]:
            raise Skip("wrong_story_root")
        if skip_depth:
            skip_depth += 1
            return
        if tags and tags[-1] == W + "t":
            raise Skip("nested_text")
        if tag in OMIT:
            omitted[OMIT[tag]] += 1
            skip_depth = 1
            return
        previous = tags[-1] if tags else None
        if previous == MC + "AlternateContent":
            if tag not in (MC + "Choice", MC + "Fallback"):
                raise Skip("invalid_alternate_content")
            if alternate[-1]:
                omitted["alternate_branch"] += 1
                skip_depth = 1
                return
            alternate[-1] = True
        if tag == MC + "AlternateContent":
            alternate.append(False)
        if tag == W + "body":
            if previous != W + "document":
                raise Skip("invalid_body")
            body_count += 1
        tags.append(tag)
        parent = records[active[-1]] if active else None
        if tag in STRUCTURES:
            if kind == "document" and W + "body" not in tags:
                raise Skip("structure_outside_body")
            label = STRUCTURES[tag]
            if label in ("row", "cell") and (not parent or parent["kind"] !=
                                            {"row": "table", "cell": "row"}[label]):
                raise Skip("invalid_table_structure")
            metadata = {"span": 1, "vertical_merge": None} if label == "cell" else {}
            active.append(add(label, **metadata))
        elif tag in (W + "headerReference", W + "footerReference"):
            role = "header" if tag == W + "headerReference" else "footer"
            target = links.get((role, attrs.get(R + "|id")))
            if not target or not parent or parent["kind"] != "section":
                raise Skip("invalid_section_link")
            add(role + "_reference", part_id=target, variant=attrs.get(W + "type"))
        elif parent and parent["kind"] == "cell" and previous == W + "tcPr":
            if tag == W + "gridSpan":
                value = attrs.get(W + "val", "")
                if not (0 < len(value) <= 5 and value.isascii() and value.isdigit() and int(value) > 0):
                    raise Skip("invalid_span")
                parent["span"] = int(value)
            elif tag == W + "vMerge":
                state = attrs.get(W + "val", "continue")
                if state not in ("restart", "continue"):
                    raise Skip("invalid_merge")
                parent["vertical_merge"] = state
        elif tag == W + "pStyle" and parent and parent["kind"] == "paragraph":
            parent["style"] = attrs.get(W + "val")
        elif tag == W + "t" or (tag in CONTROL and previous == W + "r"):
            if not parent or parent["kind"] != "paragraph":
                raise Skip("text_outside_paragraph")
            if tag == W + "t":
                add("text", text=[])
            else:
                add("control", text=CONTROL[tag], break_type=attrs.get(W + "type"))

    def characters(value):
        if not skip_depth and tags and tags[-1] == W + "t":
            totals["characters"] += len(value)
            if totals["characters"] > MAX_CHARS:
                raise Skip("text_limit")
            records[-1]["text"].append(value)

    def end(tag):
        nonlocal skip_depth
        if skip_depth:
            skip_depth -= 1
            return
        tags.pop()
        if tag in STRUCTURES:
            active.pop()
        elif tag == MC + "AlternateContent":
            alternate.pop()
        elif tag == W + "t":
            records[-1]["text"] = "".join(records[-1]["text"])

    def forbidden(*_):
        raise Skip("xml_policy")

    parser = expat.ParserCreate(encoding="UTF-8", namespace_separator="|")
    parser.StartDoctypeDeclHandler = forbidden
    parser.EntityDeclHandler = forbidden
    parser.ExternalEntityRefHandler = forbidden
    parser.StartElementHandler, parser.EndElementHandler = start, end
    parser.CharacterDataHandler = characters
    # Feed once, bounded: avoids quadratic reparse of very large binary tokens.
    parser.Parse(archive.read(part), True)
    if kind == "document" and body_count != 1:
        raise Skip("missing_or_duplicate_body")
    return {"kind": kind, "part_id": part_id, "records": records, "omitted": dict(omitted)}


def paragraphs(story):
    """Return ordered paragraphs and their direct text only; nested textboxes are separate."""
    chunks = {}
    for index, record in enumerate(story["records"]):
        if record["kind"] == "paragraph":
            chunks[index] = []
        elif record["kind"] in ("control", "text"):
            chunks[record["parent"]].append(record["text"])
    return [{"index": i, "parent": story["records"][i]["parent"], "text": "".join(text)}
            for i, text in chunks.items()]


def read_document(stream, size, file_id):
    if size > 128 * 1024 * 1024:
        raise Skip("document_size_limit")
    graph = opc.inspect_office(stream, size, file_id, ".docx")
    if not graph["family_verified"] or graph["issues"]:
        raise Skip("invalid_opc")
    with zipfile.ZipFile(stream) as archive:
        items = {q.orig_filename: q for q in archive.infolist() if not q.is_dir()}
        ids = {q.orig_filename: opc.identity(file_id, i, q.orig_filename)
               for i, q in enumerate(archive.infolist())}

        def links(source):
            owner = PurePosixPath(source)
            relpath = str(owner.parent / "_rels" / (owner.name + ".rels")) if source else "_rels/.rels"
            if relpath not in items:
                return
            tree = opc._xml(archive, items[relpath], opc.REL + "Relationships")
            for edge in tree:
                typ = edge.get("Type")
                if typ not in (R + "/officeDocument", R + "/header", R + "/footer"):
                    continue
                state, path = opc._resolve(source, edge.get("Target"), edge.get("TargetMode", "Internal"))
                if state != "internal" or path not in items:
                    raise Skip("invalid_story_link")
                yield typ.rsplit("/", 1)[-1], edge.get("Id"), path

        roots = [path for role, _, path in links("") if role == "officeDocument"]
        if len(roots) != 1:
            raise Skip("unsupported_main_story")
        main = roots[0]
        stories = {main: "document"}
        refs = {}
        for role, rid, path in links(main):
            if role not in ("header", "footer") or stories.setdefault(path, role) != role:
                raise Skip("ambiguous_story")
            refs[role, rid] = ids[path]
        if len(stories) > 128:
            raise Skip("story_count_limit")
        budget = MAX_STORIES_BYTES
        totals, parsed = Counter(), []
        for path, kind in stories.items():
            part = items[path]
            budget -= part.file_size
            if (budget < 0 or part.file_size > MAX_PART or part.flag_bits & 1 or
                    part.compress_type not in (zipfile.ZIP_STORED, zipfile.ZIP_DEFLATED) or
                    part.file_size > max(1, part.compress_size) * 1000):
                raise Skip("story_budget_or_codec")
            parsed.append(_story(archive, part, kind, ids[path], refs, totals))
        return {"file_id": file_id, "stories": parsed,
                "external_relationships": sum(e["status"] == "external" for e in graph["relations"])}


def scan(root):
    """Aggregate fixed labels only, no document strings, names, paths or targets."""
    root = Path(root).resolve(strict=True)
    if not root.is_dir():
        raise Skip("not_directory")
    counts, roles, kinds, omitted, errors = (Counter() for _ in range(5))
    for path, file_id, before in opc._files(root, errors):
        if path.suffix.lower() != ".docx":
            continue
        counts["seen"] += 1
        if counts["seen"] > 256:
            raise Skip("document_count_limit")
        try:
            with path.open("rb") as stream:
                result = read_document(stream, before.st_size, file_id)
            after = path.stat(follow_symlinks=False)
            if any(getattr(after, k) != getattr(before, k) for k in ("st_ino", "st_mtime_ns", "st_size")):
                raise Skip("changed_during_scan")
        except (Skip, OSError, ValueError, RuntimeError, expat.ExpatError, ET.ParseError,
                EOFError, zipfile.BadZipFile, struct.error, zlib.error) as err:
            errors[str(err) if isinstance(err, Skip) else "read_or_structure_error"] += 1
            continue
        counts.update({"read": 1, "external_relationships": result["external_relationships"]})
        for story in result["stories"]:
            roles[story["kind"]] += 1
            kinds.update(item["kind"] for item in story["records"])
            omitted.update(story["omitted"])
            counts["nonempty_paragraphs"] += sum(bool(p["text"].strip()) for p in paragraphs(story))
    return {"schema": "tec.v3.docx/1", "counts": dict(counts), "stories": dict(roles),
            "records": dict(kinds), "omitted": dict(omitted), "errors": dict(errors),
            "rendered": False, "fields_evaluated": False}


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path)
    parser.add_argument("--output", type=Path)
    args = parser.parse_args(argv)
    try:
        root = args.root.resolve(strict=True)
        if args.output and args.output.resolve().is_relative_to(root):
            raise Skip("output_inside_source")
        report = scan(root)
        if args.output:
            with args.output.open("x", encoding="utf-8", newline="\n") as out:
                json.dump(report, out, sort_keys=True, indent=2)
                out.write("\n")
        print(json.dumps(report, sort_keys=True))
        return 1 if report["errors"] else 0
    except (Skip, OSError, ValueError) as err:
        print(json.dumps({"error": str(err) if isinstance(err, Skip) else "io_error"}))
        return 2


if __name__ == "__main__":
    raise SystemExit(main())
