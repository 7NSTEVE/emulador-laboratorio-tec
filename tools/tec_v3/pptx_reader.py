"""Read-only transitional PPTX slide and notes text, not visual layout.

read_presentation(stream, size, file_id) returns private data in memory. The
slide order comes only from p:sldIdLst; shape order is XML order, not reading
order. Cached a:fld text is never evaluated. No media, external resources,
embedded objects, inherited layouts or macros are opened.
scan(root) and the CLI return anonymous totals, never paths, text or URLs.

Usage: python -B tools/tec_v3/pptx_reader.py ROOT [--output NEW_JSON]
"""
from __future__ import annotations

import argparse
from collections import Counter
import json
from pathlib import Path, PurePosixPath
import struct
from xml.etree import ElementTree as ET
import zipfile
import zlib

if __package__:
    from . import document_projects as opc
else:
    import document_projects as opc

Skip = opc.Skip
P = "{http://schemas.openxmlformats.org/presentationml/2006/main}"
A = "{http://schemas.openxmlformats.org/drawingml/2006/main}"
R = "http://schemas.openxmlformats.org/officeDocument/2006/relationships"
MC = "{http://schemas.openxmlformats.org/markup-compatibility/2006}"
MAX_XML = 24 * 1024 * 1024
MAX_SLIDES = 512
MAX_RECORDS = 100000
MAX_CHARS = 2000000
MEDIA = {"image", "video", "audio", "media"}
EMBEDDED = {"package", "embeddedPackage", "oleObject", "vbaProject"}


def _paragraph(node, budget):
    """Keep original run breaks, whitespace, field results and manual line breaks."""
    spans = []
    for item in node:
        if item.tag == A + "br":
            spans.append({"kind": "break", "text": "\n"})
        elif item.tag in (A + "r", A + "fld"):
            text = item.findall(A + "t")
            if len(text) > 1:
                raise Skip("ambiguous_text_run")
            raw = (text[0].text or "") if text else ""
            spans.append({"kind": "field_result" if item.tag == A + "fld" else "run", "text": raw})
    budget["records"] += len(spans) + 1
    budget["chars"] += sum(len(span["text"]) for span in spans)
    if budget["records"] > MAX_RECORDS or budget["chars"] > MAX_CHARS:
        raise Skip("text_limit")
    return {"spans": spans, "text": "".join(span["text"] for span in spans)}


def _story(tree, part_id, budget, omitted):
    roots = tree.findall(P + "cSld/" + P + "spTree")
    if len(roots) != 1:
        raise Skip("missing_or_duplicate_shape_tree")
    blocks = []

    def add(body, path, kind, **attrs):
        budget["records"] += 1
        if budget["records"] > MAX_RECORDS:
            raise Skip("text_limit")
        paragraphs = [] if body is None else [_paragraph(e, budget) for e in body.findall(A + "p")]
        blocks.append({"kind": kind, "path": path, "paragraphs": paragraphs, **attrs})

    def walk(parent, prefix=()):
        if len(prefix) > 48:
            raise Skip("group_depth_limit")
        for index, item in enumerate(parent):
            path = prefix + (index,)
            if item.tag == P + "grpSp":
                walk(item, path)
            elif item.tag == MC + "AlternateContent":
                # Select only one representation: first containing DrawingML
                # text, otherwise the first available. Not feature negotiation.
                branches = list(item)
                if not branches or any(b.tag not in {MC + "Choice", MC + "Fallback"} for b in branches):
                    raise Skip("invalid_alternate_content")
                chosen = next((i for i, branch in enumerate(branches)
                               if next(branch.iter(A + "t"), None) is not None), 0)
                omitted["alternate_branches"] += len(branches) - 1
                walk(branches[chosen], path + (chosen,))
            elif item.tag in (P + "sp", P + "cxnSp"):
                bodies = item.findall(P + "txBody")
                if len(bodies) > 1:
                    raise Skip("ambiguous_shape")
                if bodies:
                    ph = item.find("./*/" + P + "nvPr/" + P + "ph")
                    add(bodies[0], path, "shape",
                        placeholder=ph.get("type", "obj") if ph is not None else None)
            elif item.tag == P + "graphicFrame":
                table = item.find(A + "graphic/" + A + "graphicData/" + A + "tbl")
                if table is None:
                    omitted["non_table_graphics"] += 1
                    continue
                for row_index, row in enumerate(table.findall(A + "tr")):
                    for column, cell in enumerate(row.findall(A + "tc")):
                        add(cell.find(A + "txBody"), path, "table_cell", row=row_index, column=column)
            elif item.tag == P + "pic":
                omitted["picture_shapes"] += 1
            elif item.tag not in (P + "nvGrpSpPr", P + "grpSpPr", P + "extLst"):
                omitted["other_shapes"] += 1

    walk(roots[0])
    if tree.find(P + "timing") is not None:
        omitted["timing_trees"] += 1
    return {"part_id": part_id, "blocks": blocks}


def read_presentation(stream, size, file_id):
    """Return ordered slides with separate speaker notes and H0 part identities."""
    if size > 128 * 1024 * 1024:
        raise Skip("presentation_size_limit")
    graph = opc.inspect_office(stream, size, file_id, ".pptx")
    if not graph["family_verified"] or graph["issues"]:
        raise Skip("invalid_opc")
    omitted = Counter({"external_links": 0, "media_relationships": 0})
    for edge in graph["relations"]:
        if edge["status"] == "external":
            omitted["external_links"] += 1
        elif edge["kind"] in MEDIA:
            omitted["media_relationships"] += 1
        elif edge["kind"] in EMBEDDED:
            omitted["embedded_relationships"] += 1

    with zipfile.ZipFile(stream) as archive:
        items = {q.orig_filename: q for q in archive.infolist() if not q.is_dir()}
        ids = {q.orig_filename: opc.identity(file_id, i, q.orig_filename)
               for i, q in enumerate(archive.infolist())}
        remaining = MAX_XML

        def xml(path, tag):
            nonlocal remaining
            entry = items[path]
            remaining -= entry.file_size
            if (remaining < 0 or entry.flag_bits & 1 or
                    entry.compress_type not in (zipfile.ZIP_STORED, zipfile.ZIP_DEFLATED) or
                    entry.file_size > max(1, entry.compress_size) * 1000):
                raise Skip("presentation_budget_or_codec")
            return opc._xml(archive, entry, tag)

        def links(source, role):
            path = PurePosixPath(source)
            relpath = str(path.parent / "_rels" / (path.name + ".rels")) if source else "_rels/.rels"
            found = {}
            if relpath not in items:
                return found
            for link in xml(relpath, opc.REL + "Relationships"):
                if link.get("Type") != R + "/" + role:
                    continue
                state, target = opc._resolve(source, link.get("Target"), link.get("TargetMode", "Internal"))
                if state != "internal" or target not in items:
                    raise Skip("unavailable_story")
                found[link.get("Id")] = target
            return found

        main = links("", "officeDocument")
        if len(main) != 1:
            raise Skip("unsupported_main_story")
        source = next(iter(main.values()))
        root = xml(source, P + "presentation")
        lists = root.findall(P + "sldIdLst")
        if len(lists) != 1:
            raise Skip("missing_or_duplicate_slide_list")
        order = lists[0].findall(P + "sldId")
        if len(order) > MAX_SLIDES:
            raise Skip("slide_limit")
        targets = links(source, "slide")
        slides, used, ids_seen, budget = [], set(), set(), Counter()
        for position, link in enumerate(order, 1):
            key = link.get("id", "")
            path = targets.get(link.get("{" + R + "}id"))
            if (not key.isascii() or not key.isdigit() or len(key) > 10 or
                    int(key) in ids_seen or not path or path in used):
                raise Skip("ambiguous_or_unavailable_slide")
            ids_seen.add(int(key))
            used.add(path)
            tree = xml(path, P + "sld")
            slide = _story(tree, ids[path], budget, omitted)
            slide.update(position=position, slide_id=key, notes=None,
                         hidden=tree.get("show") in ("0", "false"))
            notes = links(path, "notesSlide")
            if len(notes) > 1:
                raise Skip("ambiguous_notes")
            if notes:
                note = next(iter(notes.values()))
                if note in used:
                    raise Skip("ambiguous_notes")
                used.add(note)
                reverse = links(note, "slide")
                if reverse and list(reverse.values()) != [path]:
                    raise Skip("notes_backlink_mismatch")
                slide["notes"] = _story(xml(note, P + "notes"), ids[note], budget, omitted)
                slide["notes"]["backlink"] = bool(reverse)
            slides.append(slide)
        omitted["unlisted_slide_relationships"] = len(targets) - len(slides)
        return {"file_id": file_id, "presentation_id": ids[source],
                "slides": slides, "omitted": dict(omitted)}


def scan(root):
    """Publish only fixed, aggregate counters. Do not serialize read_presentation."""
    root = Path(root).resolve(strict=True)
    if not root.is_dir():
        raise Skip("not_directory")
    counts, slide_counts, notes_counts, omissions, errors = (Counter() for _ in range(5))
    for path, file_id, before in opc._files(root, errors):
        if path.suffix.lower() != ".pptx":
            continue
        counts["seen"] += 1
        if counts["seen"] > 256:
            raise Skip("presentation_count_limit")
        try:
            with path.open("rb") as stream:
                result = read_presentation(stream, before.st_size, file_id)
            after = path.stat(follow_symlinks=False)
            if any(getattr(before, k) != getattr(after, k) for k in ("st_ino", "st_size", "st_mtime_ns")):
                raise Skip("changed_during_scan")
        except (Skip, OSError, ValueError, RuntimeError, ET.ParseError,
                EOFError, zipfile.BadZipFile, struct.error, zlib.error) as err:
            errors[str(err) if isinstance(err, Skip) else "read_or_structure_error"] += 1
            continue
        counts["read"] += 1
        omissions.update(result["omitted"])
        for slide in result["slides"]:
            counts["hidden_slides"] += slide["hidden"]
            counts["notes_with_backlink"] += bool(slide["notes"] and slide["notes"]["backlink"])
            for story, totals in ((slide, slide_counts), (slide["notes"], notes_counts)):
                if story is None:
                    continue
                totals["parts"] += 1
                for block in story["blocks"]:
                    totals[block["kind"]] += 1
                    for paragraph in block["paragraphs"]:
                        totals["paragraphs"] += 1
                        totals["nonempty_paragraphs"] += bool(paragraph["text"].strip())
                        totals.update(span["kind"] for span in paragraph["spans"])
    return {"schema": "tec.v3.pptx/1", "counts": dict(counts), "slides": dict(slide_counts),
            "notes": dict(notes_counts), "omitted": dict(omissions), "errors": dict(errors),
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
    except (OSError, ValueError, Skip) as exc:
        print(json.dumps({"error": str(exc) if isinstance(exc, Skip) else "io_error"}))
        return 2


if __name__ == "__main__":
    raise SystemExit(main())
