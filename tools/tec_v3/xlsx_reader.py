"""Bounded, read-only XLSX cell reader; no calculation, application, or network.

read_workbook(stream, size, file_id) returns private in-memory cells. All values
are stored literals, not display formatting. Numeric/date lexemes are preserved.
The CLI and scan(root) publish aggregate counts only, never text or formulas.
Use: python -B tools/tec_v3/xlsx_reader.py ROOT [--output NEW_JSON]
"""
from __future__ import annotations

import argparse
from collections import Counter
import json
from pathlib import Path, PurePosixPath
import re
import struct
from xml.etree import ElementTree as ET
import zipfile
import zlib

if __package__:
    from . import document_projects as opc
else:
    import document_projects as opc

Skip = opc.Skip
NS = "{http://schemas.openxmlformats.org/spreadsheetml/2006/main}"
REL = "http://schemas.openxmlformats.org/officeDocument/2006/relationships"
MAX_CELLS = 50000
MAX_LINKS = 50000
MAX_XML = 8 * 1024 * 1024
A1 = r"\$?[A-Za-z]{1,3}\$?[1-9][0-9]{0,6}"
CELL = re.compile(r"([A-Z]{1,3})([1-9][0-9]{0,6})")
# Anchored token scanning only. No translation, execution or range expansion.
TOKEN = re.compile(
    r'(?P<string>"(?:[^"]|"")*")'
    r"|(?P<function>[A-Za-z_][\w.]*)(?=\s*\()"
    r"|(?:(?P<sheet>'(?:[^']|'')+'|[\w.]+)!)?"
    rf"(?P<first>{A1})(?::(?P<last>{A1}))?(?![\w.$!(])"
    r"|(?P<num>(?:[0-9]+(?:\.[0-9]*)?|\.[0-9]+)(?:[Ee][+-]?[0-9]+)?)"
    r"|(?P<op>[\s(),;+\-*/^%&=<>])"
)


def _address(raw):
    ref = raw.replace("$", "").upper()
    match = CELL.fullmatch(ref)
    if not match or int(match[2]) > 1048576 or (len(match[1]) == 3 and match[1] > "XFD"):
        return None
    return ref


def references(formula, current, sheets):
    """Lexical A1 references, not an evaluated or complete dependency graph."""
    refs = []
    pos = 0
    if not formula.strip():
        return "unresolved", []
    while pos < len(formula):
        token = TOKEN.match(formula, pos)
        if not token:
            # No guessing for structured references, DDE, names or external books.
            return "unsupported", []
        pos = token.end()
        if token["function"] and token["function"].upper().split(".")[-1] in {
                "INDIRECT", "OFFSET", "WEBSERVICE", "HYPERLINK", "RTD"}:
            return "dynamic_or_link", []
        if not token["first"]:
            continue
        owner = current
        label = token["sheet"]
        if label:
            if label.startswith("'"):
                label = label[1:-1].replace("''", "'")
            if any(c in label for c in "[]:\\/"):
                return "unsupported", []
            owner = sheets.get(label.casefold())
        first = _address(token["first"])
        last = _address(token["last"]) if token["last"] else None
        if not first or (token["last"] and not last):
            return "unsupported", []
        refs.append({"sheet_id": owner, "first": first, "last": last})
        if len(refs) > 1024:
            raise Skip("reference_limit")
    return "lexical_a1", refs


def _text(item):
    # Concatenate rich text runs, not phonetic annotations.
    chunks = []
    for node in item:
        if node.tag == NS + "t":
            chunks.append(node.text or "")
        elif node.tag == NS + "r":
            chunks.append(node.findtext(NS + "t", ""))
    value = "".join(chunks)
    if len(value) > 32767:
        raise Skip("string_limit")
    return value


def _cell(node, strings, shared_id, sheet_id, sheet_names):
    ref = node.get("r", "")
    if CELL.fullmatch(ref) is None or not _address(ref):
        raise Skip("unsupported_address")
    if any(len(node.findall(NS + tag)) > 1 for tag in ("f", "v", "is")):
        raise Skip("ambiguous_cell")
    typ = node.get("t", "n")
    types = {"s": "shared", "inlineStr": "inline", "n": "number", "b": "boolean",
             "d": "iso_date", "e": "error", "str": "text"}
    if typ not in types:
        raise Skip("unsupported_cell_type")
    formula = node.find(NS + "f")
    inline = node.find(NS + "is")
    v = node.find(NS + "v")
    raw = None if v is None else (v.text or "")
    item = {"sheet_id": sheet_id, "address": ref, "type": types[typ], "stored": raw,
            "cache": "not_formula", "style": node.get("s"), "refs": []}
    if inline is not None or typ == "inlineStr":
        if inline is None or typ != "inlineStr" or v is not None or formula is not None:
            raise Skip("invalid_inline_string")
        item["stored"] = _text(inline)
    elif typ == "s":
        if not raw or not re.fullmatch(r"[0-9]{1,8}", raw) or int(raw) >= len(strings):
            raise Skip("shared_string_index")
        item.update(stored=strings[int(raw)], shared_part=shared_id, shared_index=int(raw))
    elif formula is None and (raw is None or (not raw and typ != "str")):
        item["type"] = "blank"
        item["stored"] = None
    if raw and typ == "n" and not re.fullmatch(r"[+-]?(?:[0-9]+(?:\.[0-9]*)?|\.[0-9]+)(?:[Ee][+-]?[0-9]+)?", raw):
        raise Skip("invalid_numeric_literal")
    if raw and typ == "b" and raw not in {"0", "1", "true", "false"}:
        raise Skip("invalid_boolean")
    if formula is not None:
        # An empty XML value, no value element, and the saved number 0 differ.
        item["cache"] = "missing" if v is None else ("empty" if raw == "" else "saved_unverified")
        source = formula.text or ""
        if len(source) > 8192:
            raise Skip("formula_limit")
        item.update(formula=source, formula_type=formula.get("t", "normal"),
                    shared_formula_index=formula.get("si"), dependency_mode="unresolved")
        if item["formula_type"] == "normal":
            item["dependency_mode"], item["refs"] = references(source, sheet_id, sheet_names)
    return item


def read_workbook(stream, size, file_id):
    """Parse the transitional OOXML worksheet subset; never follow external links."""
    if size > 32 * 1024 * 1024:
        raise Skip("workbook_size_limit")
    graph = opc.inspect_office(stream, size, file_id, ".xlsx")
    if not graph["family_verified"] or graph["issues"]:
        raise Skip("invalid_opc")
    with zipfile.ZipFile(stream) as archive:
        parts = {entry.orig_filename: entry for entry in archive.infolist() if not entry.is_dir()}
        ids = {entry.orig_filename: opc.identity(file_id, i, entry.orig_filename)
               for i, entry in enumerate(archive.infolist())}
        remaining = MAX_XML

        def xml(path, tag):
            nonlocal remaining
            entry = parts.get(path)
            if entry is None:
                raise Skip("missing_part")
            remaining -= entry.file_size
            if (remaining < 0 or entry.flag_bits & 1 or
                    entry.compress_type not in (zipfile.ZIP_STORED, zipfile.ZIP_DEFLATED) or
                    entry.file_size > max(1, entry.compress_size) * 1000):
                raise Skip("part_budget_or_codec")
            return opc._xml(archive, entry, tag)

        def links(source, kind):
            path = PurePosixPath(source)
            relpath = str(path.parent / "_rels" / (path.name + ".rels")) if source else "_rels/.rels"
            tree = xml(relpath, opc.REL + "Relationships")
            result = {}
            for edge in tree:
                if edge.get("Type") != REL + "/" + kind:
                    continue
                status, part = opc._resolve(source, edge.get("Target"), edge.get("TargetMode", "Internal"))
                if status != "internal" or part not in parts:
                    raise Skip("unavailable_required_part")
                result[edge.get("Id")] = part
            return result

        books = links("", "officeDocument")
        if len(books) != 1:
            raise Skip("unsupported_workbook")
        book = next(iter(books.values()))
        tree = xml(book, NS + "workbook")
        sheets = links(book, "worksheet")
        shared = links(book, "sharedStrings")
        if len(shared) > 1:
            raise Skip("ambiguous_shared_strings")
        shared_part = next(iter(shared.values()), None)
        strings = [] if not shared_part else [
            _text(si) for si in xml(shared_part, NS + "sst").findall(NS + "si")]
        tabs, names, used = [], {}, set()
        for node in tree.findall(NS + "sheets/" + NS + "sheet"):
            name = node.get("name", "")
            part = sheets.get(node.get("{" + REL + "}id"))
            if not name or not part or part in used or name.casefold() in names:
                raise Skip("unsupported_or_duplicate_sheet")
            used.add(part)
            names[name.casefold()] = ids[part]
            tabs.append((part, name))
        if not 1 <= len(tabs) <= 64:
            raise Skip("sheet_limit")
        cells, occupied = [], set()
        budget = MAX_LINKS
        for part, _ in tabs:
            worksheet = xml(part, NS + "worksheet")
            rows = worksheet.findall(NS + "sheetData")
            if len(rows) != 1:
                raise Skip("missing_or_duplicate_sheet_data")
            for row in rows[0].findall(NS + "row"):
                for node in row.findall(NS + "c"):
                    item = _cell(node, strings, ids.get(shared_part), ids[part], names)
                    coord = (ids[part], item["address"])
                    row_index = CELL.fullmatch(coord[1])[2]
                    if coord in occupied or row.get("r", row_index) != row_index:
                        raise Skip("ambiguous_coordinate")
                    occupied.add(coord)
                    budget -= len(item["refs"])
                    if len(occupied) > MAX_CELLS or budget < 0:
                        raise Skip("workbook_graph_limit")
                    cells.append(item)
        for item in cells:
            for ref in item["refs"]:
                if not ref["sheet_id"]:
                    state = "unknown_sheet"
                elif ref["last"]:
                    state = "range_not_expanded"
                elif (ref["sheet_id"], ref["first"]) in occupied:
                    state = "stored_cell"
                else:
                    state = "unstored_cell"
                ref["status"] = state
        return {"file_id": file_id, "book_id": ids[book], "cells": cells,
                "names": {ids[part]: name for part, name in tabs},
                "sheet_order": [ids[part] for part, _ in tabs], "strings": len(strings),
                "external_relationships": sum(x["status"] == "external" for x in graph["relations"])}


def scan(root):
    """Aggregate counters only. Never serialize a raw read_workbook result."""
    root = Path(root).resolve(strict=True)
    if not root.is_dir():
        raise Skip("not_directory")
    counts, types, cache, modes, references_seen, errors = (Counter() for _ in range(6))
    for path, file_id, before in opc._files(root, errors):
        if path.suffix.lower() != ".xlsx":
            continue
        counts["seen"] += 1
        if counts["seen"] > 256:
            raise Skip("workbook_count_limit")
        try:
            with path.open("rb") as stream:
                result = read_workbook(stream, before.st_size, file_id)
            after = path.stat(follow_symlinks=False)
            if any(getattr(after, k) != getattr(before, k) for k in ("st_ino", "st_mtime_ns", "st_size")):
                raise Skip("changed_during_scan")
        except (Skip, ValueError, OSError, RuntimeError, ET.ParseError, EOFError,
                zipfile.BadZipFile, zlib.error, struct.error) as err:
            errors[str(err) if isinstance(err, Skip) else "read_or_structure_error"] += 1
            continue
        counts.update({"read": 1, "sheets": len(result["sheet_order"]), "cells": len(result["cells"]),
                       "shared_strings": result["strings"], "external_relationships": result["external_relationships"],
                       "formulas": sum("formula" in cell for cell in result["cells"])})
        for cell in result["cells"]:
            types[cell["type"]] += 1
            if "formula" in cell:
                cache[cell["cache"]] += 1
                modes[cell["dependency_mode"]] += 1
                references_seen.update(ref["status"] for ref in cell["refs"])
    return {"schema": "tec.v3.xlsx/1", "counts": dict(counts), "cell_types": dict(types),
            "cache_states": dict(cache), "dependency_modes": dict(modes),
            "reference_states": dict(references_seen), "errors": dict(errors), "recalculated": False}


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path)
    parser.add_argument("--output", type=Path)
    args = parser.parse_args(argv)
    try:
        root = args.root.resolve(strict=True)
        if args.output and args.output.resolve().is_relative_to(root):
            raise Skip("output_inside_source")
        result = scan(root)
        if args.output:
            with args.output.open("x", encoding="utf-8", newline="\n") as out:
                json.dump(result, out, sort_keys=True, indent=2)
                out.write("\n")
        print(json.dumps(result, sort_keys=True))
        return 1 if result["errors"] else 0
    except (OSError, Skip, ValueError) as err:
        print(json.dumps({"error": str(err) if isinstance(err, Skip) else "io_error"}))
        return 2


if __name__ == "__main__":
    raise SystemExit(main())
