"""Anonymous structural index of DOCX, PPTX, XLSX and PDF resources.

scan(root, *, pdf_files=8, pdf_pages=16, office_files=64) samples independently
per format in H0 traversal order. Office unit IDs match H0 members; PDF page
IDs derive from the file ID and one-based page number. DOCX story order is
not pagination. "indexed" describes coverage of reader units only, not fidelity.
Only counters and fixed labels leave the readers; no paths, text, URLs, names,
formula strings or cell values. Source files are never written.

Usage: python -B tools/tec_v3/academic_documents.py ROOT [--output NEW_JSON]
       [--pdf-files 8] [--pdf-pages 16] [--office-files 64]
       python -B tools/tec_v3/academic_documents.py --guide-audit AUDIT_JSONL
       --ocr-manifest OCR_JSONL [--output NEW_JSON]
"""
from __future__ import annotations

import argparse
from collections import Counter
import hashlib
import json
from pathlib import Path, PureWindowsPath
import struct
from xml.etree import ElementTree as ET
from xml.parsers import expat
import zipfile
import zlib

if __package__:
    from . import document_projects as opc, docx_reader, pdf_reader, pptx_reader, xlsx_reader
else:
    import document_projects as opc
    import docx_reader
    import pdf_reader
    import pptx_reader
    import xlsx_reader


FORMATS = ("docx", "pptx", "xlsx", "pdf")
MAX_UNITS = 25000
READ_ERRORS = (opc.Skip, pdf_reader.PdfSkip, OSError, ValueError, RuntimeError, ET.ParseError,
               expat.ExpatError, EOFError, struct.error, zipfile.BadZipFile, zlib.error)


def _unit(unit_id, kind, position, metrics):
    return {"id": unit_id, "type": kind, "position": position, "metrics": dict(metrics)}


def _docx(data):
    units = []
    omitted = Counter({"external_links": data["external_relationships"]})
    for pos, story in enumerate(data["stories"], 1):
        metrics = Counter(r["kind"] for r in story["records"])
        metrics["nonempty_paragraphs"] = sum(bool(p["text"].strip()) for p in docx_reader.paragraphs(story))
        units.append(_unit(story["part_id"], story["kind"], pos, metrics))
        omitted.update(story["omitted"])
    return units, dict(omitted)


def _pptx(data):
    units = []
    for slide in data["slides"]:
        metrics = Counter({"hidden": int(slide["hidden"]), "notes": int(slide["notes"] is not None)})
        for story, prefix in ((slide, ""), (slide["notes"], "notes_")):
            if story is None:
                continue
            for block in story["blocks"]:
                metrics[prefix + block["kind"]] += 1
                for p in block["paragraphs"]:
                    metrics[prefix + "paragraphs"] += 1
                    metrics[prefix + "nonempty_paragraphs"] += bool(p["text"].strip())
                    metrics.update(prefix + span["kind"] for span in p["spans"])
        units.append(_unit(slide["part_id"], "slide", slide["position"], metrics))
    return units, data["omitted"]


def _xlsx(data):
    sheets = {key: Counter() for key in data["sheet_order"]}
    for cell in data["cells"]:
        metrics = sheets[cell["sheet_id"]]
        metrics["cells"] += 1
        metrics["type_" + cell["type"]] += 1
        if "formula" in cell:
            metrics["formulas"] += 1
            metrics["cache_" + cell["cache"]] += 1
            metrics["dependencies_" + cell["dependency_mode"]] += 1
            metrics.update("reference_" + ref["status"] for ref in cell["refs"])
    units = [_unit(key, "sheet", pos, metrics) for pos, (key, metrics) in enumerate(sheets.items(), 1)]
    return units, {"external_links": data["external_relationships"]}


def _pdf(data, file_id):
    units = []
    for page in data["pages"]:
        metrics = {"annotations": page["annotations"], "has_text": int(bool(page["text"].strip())),
                   "evidence_" + page["evidence"]: 1}
        metrics.update({"objects_" + k: n for k, n in page["object_counts"].items()})
        unit_id = opc.identity(file_id, page["page"], "pdf-page")
        units.append(_unit(unit_id, "page", page["page"], metrics))
    return units, {"pages_outside_preview": data["total_pages"] - len(units)}


def _dispatch(stream, size, file_id, kind, pdf_pages):
    if kind == "docx":
        return _docx(docx_reader.read_document(stream, size, file_id))
    if kind == "pptx":
        return _pptx(pptx_reader.read_presentation(stream, size, file_id))
    if kind == "xlsx":
        return _xlsx(xlsx_reader.read_workbook(stream, size, file_id))
    if kind == "pdf":
        if size > pdf_reader.MAX_BYTES:
            raise opc.Skip("size_limit")
        return _pdf(pdf_reader.read_pdf(stream.read(pdf_reader.MAX_BYTES + 1), preview_pages=pdf_pages), file_id)
    raise ValueError("unsupported_format")


def _index(path, file_id, kind, before, pdf_pages, budget):
    try:
        with path.open("rb") as stream:
            units, omitted = _dispatch(stream, before.st_size, file_id, kind, pdf_pages)
        after = path.stat(follow_symlinks=False)
        if any(getattr(before, k) != getattr(after, k) for k in ("st_ino", "st_size", "st_mtime_ns")):
            raise opc.Skip("changed_during_scan")
        if len(units) > budget:
            raise opc.Skip("unit_limit")
    except READ_ERRORS as exc:
        code = str(exc) if isinstance(exc, (opc.Skip, pdf_reader.PdfSkip)) else "read_or_structure_error"
        return {"status": "failed", "error": code}
    unexamined = omitted.get("pages_outside_preview", 0)
    return {"status": "partial" if unexamined else "indexed", "units": units,
            "total_units": len(units) + unexamined, "omitted": omitted}


def scan(root, *, pdf_files=8, pdf_pages=16, office_files=64):
    root = Path(root).resolve(strict=True)
    if not root.is_dir():
        raise ValueError("not_directory")
    for value, lo, hi in ((pdf_files, 0, 16), (pdf_pages, 1, pdf_reader.MAX_PAGES), (office_files, 0, 256)):
        if type(value) is not int or not lo <= value <= hi:
            raise ValueError("invalid_sample")
    limits = {"pdf_files": pdf_files, "pdf_pages": pdf_pages, "office_files_per_format": office_files,
              "max_units": MAX_UNITS, "pdf_bytes": pdf_reader.MAX_BYTES,
              "pdf_worker_seconds": pdf_reader.WORKER_TIMEOUT, "pdf_worker_memory": pdf_reader.MEMORY,
              "pdf_chars": pdf_reader.MAX_CHARS, "pdf_objects": pdf_reader.MAX_OBJECTS,
              "docx_story_bytes": docx_reader.MAX_STORIES_BYTES, "docx_records": docx_reader.MAX_RECORDS,
              "pptx_xml_bytes": pptx_reader.MAX_XML, "pptx_slides": pptx_reader.MAX_SLIDES,
              "xlsx_xml_bytes": xlsx_reader.MAX_XML, "xlsx_cells": xlsx_reader.MAX_CELLS}
    formats = {kind: Counter() for kind in FORMATS}
    errors, statuses, units, omissions = (Counter() for _ in range(4))
    records = []
    budget = MAX_UNITS
    try:
        for path, file_id, before in opc._files(root, errors):
            kind = path.suffix.lower()[1:]
            if kind not in formats:
                continue
            stats = formats[kind]
            stats["seen"] += 1
            row = {"id": file_id, "format": kind, "units": [], "total_units": None}
            if stats["seen"] > (pdf_files if kind == "pdf" else office_files):
                row.update(status="sampled_out", reason="file_budget")
            elif budget == 0:
                row.update(status="sampled_out", reason="unit_budget")
            else:
                row.update(_index(path, file_id, kind, before, pdf_pages, budget))
            if "error" in row:
                errors[row["error"]] += 1
            omissions.update(row.get("omitted", {}))
            units.update(unit["type"] for unit in row["units"])
            stats[row["status"]] += 1
            statuses[row["status"]] += 1
            stats["units_read"] += len(row["units"])
            budget -= len(row["units"])
            records.append(row)
    except opc.Skip as exc:
        errors[str(exc)] += 1
    summary = {"by_format": {k: dict(v) for k, v in formats.items()}, "statuses": dict(statuses),
               "units": dict(units), "omitted": dict(omissions), "errors": dict(errors),
               "partial": bool(errors or statuses["partial"] or statuses["sampled_out"])}
    return {"schema": "tec.v3.academic/1", "limits": limits, "documents": records, "summary": summary,
            "scope": "structural_units_only", "rendered": False, "recalculated": False, "ocr": False}


AUDIT_LIMIT_BYTES = 8 * 1024 * 1024
AUDIT_LIMIT_ROWS = 10000
AUDIT_STATES = ("text_read", "image_or_short", "duplicate")
AUDIT_AREAS = tuple(s.casefold() for s in ("01 Circuitos", "02 Electrónica Analógica",
                  "03 Sistemas Digitales", "04 Señales y Comunicaciones", "05 Control", "06 Electivas"))
AUDIT_DOMAINS = ("circuitos", "control", "analogica", "digital", "instrumentos",
                 "potencia", "rf", "firmware", "fisica", "pcb")
AUDIT_FORMATS = (".pdf", ".docx", ".txt", ".md", ".pptx", ".xlsx")


def _audit_object(pairs):
    value = dict(pairs)
    if len(value) != len(pairs):
        raise ValueError("audit_duplicate_key")
    return value


def _audit_rows(manifest):
    with Path(manifest).open("rb") as stream:
        data = stream.read(AUDIT_LIMIT_BYTES + 1)
    if len(data) > AUDIT_LIMIT_BYTES:
        raise ValueError("audit_manifest_size")
    try:
        records = []
        for line in data.decode("utf-8-sig").split("\n"):
            if line.strip():
                if len(records) >= AUDIT_LIMIT_ROWS:
                    raise ValueError("audit_manifest_rows")
                record = json.loads(line, object_pairs_hook=_audit_object)
                if not isinstance(record, dict):
                    raise ValueError("audit_record_type")
                records.append(record)
    except (UnicodeError, RecursionError) as exc:
        raise ValueError("audit_manifest_encoding") from exc
    return records, hashlib.sha256(data).hexdigest()


def _audit_path(value):
    # Identifiers only. No path read is ever driven by either manifest.
    if not isinstance(value, str) or not 0 < len(value) <= 2048 or any(c in value for c in (":", "\0", "\r", "\n")):
        raise ValueError("audit_path")
    path = PureWindowsPath(value)
    if path.anchor or not path.parts or ".." in path.parts:
        raise ValueError("audit_path")
    return tuple(s.casefold() for s in path.parts)


def _audit_number(record, field):
    value = record.get(field)
    if type(value) is not int or not 0 <= value <= 100000000:
        raise ValueError("audit_number")
    return value


def reconcile_guide_audit(audit_manifest, ocr_manifest):
    """Reconcile legacy summaries only. A pathname plus page count is not a document hash."""
    audit, audit_sha = _audit_rows(audit_manifest)
    ocr, ocr_sha = _audit_rows(ocr_manifest)
    indexed, legacy = {}, {}
    for rec in audit:
        path = _audit_path(rec.get("path"))
        if path in indexed or rec.get("status") not in AUDIT_STATES:
            raise ValueError("audit_identity_or_status")
        indexed[path] = rec
    for rec in ocr:
        path = _audit_path(rec.get("ruta"))
        pages = _audit_number(rec, "paginas")
        ocr_pages = _audit_number(rec, "paginas_ocr")
        chars = _audit_number(rec, "caracteres")
        if path in legacy or ocr_pages > pages:
            raise ValueError("ocr_identity_or_counts")
        legacy[path] = (pages, ocr_pages, chars, rec.get("estado") == "ok")
    state, external, pages_by_state, chars_by_state = (Counter() for _ in range(4))
    domains, joins, formats, area = (Counter() for _ in range(4))
    duplicate_targets = set()
    for path, rec in indexed.items():
        status = rec["status"]
        pages = _audit_number(rec, "pages")
        chars = _audit_number(rec, "chars")
        state[status] += 1
        pages_by_state[status] += pages
        chars_by_state[status] += chars
        in_drive = path[0] == "recursos drive tec"
        if not in_drive:
            external[status] += 1
        label = rec.get("area")
        if not isinstance(label, str):
            raise ValueError("audit_area")
        key = f"{AUDIT_AREAS.index(label.casefold())+1:02}" if label.casefold() in AUDIT_AREAS else "other"
        area[(key, status)] += 1
        terms = rec.get("domains")
        if not isinstance(terms, list) or any(d not in AUDIT_DOMAINS for d in terms):
            raise ValueError("audit_domain")
        if status == "duplicate":
            target = _audit_path(rec.get("duplicate_of"))
            if target not in indexed or indexed[target]["status"] == "duplicate" or pages or chars or terms:
                raise ValueError("audit_duplicate_relation")
            duplicate_targets.add(target)
        else:
            domains.update(set(terms))
        if status != "image_or_short":
            continue
        ext = PureWindowsPath(path[-1]).suffix
        formats[ext if ext in AUDIT_FORMATS else "other"] += 1
        candidate = legacy.get(path[1:]) if in_drive and ext == ".pdf" else None
        if ext != ".pdf":
            joins["not_pdf"] += 1
        elif not candidate:
            joins["unmatched_pdf"] += 1
        elif pages != candidate[0]:
            joins["page_count_mismatch"] += 1
        elif not (0 < pages == candidate[1] and candidate[2] > 0 and candidate[3]):
            joins["partial_or_empty_ocr"] += 1
        else:
            joins["path_and_page_count_match"] += 1
            joins["candidate_pages"] += pages
            joins["candidate_ocr_chars"] += candidate[2]
    guides = []
    for n in range(1, 11):
        row = indexed.get(("instructivos", f"laboratorio_{n}.pdf"))
        guides.append({"id": f"P{n:02}", "status": row["status"] if row is not None else "not_in_manifest",
                       "pages": row["pages"] if row is not None else None})
    return {
        "schema": "tec.v3.guide-audit-summary/1",
        "scope": "selected_manifest_records_only",
        "manifest_sha256": {"audit": audit_sha, "ocr": ocr_sha},
        "document_bytes_verified": False, "corpus_completeness_verified": False, "simulation_parity_verified": False,
        "summary": {"records": len(audit), "statuses": dict(state), "pages": sum(pages_by_state.values()),
                    "characters": sum(chars_by_state.values()), "pages_by_status": dict(pages_by_state),
                    "characters_by_status": dict(chars_by_state), "outside_drive_prefix": dict(external),
                    "areas": {key: {s: area[key, s] for s in AUDIT_STATES} for key in ("01", "02", "03", "04", "05", "06", "other")},
                    "duplicate_target_count_reported": len(duplicate_targets), "keyword_domains": dict(domains),
                    "insufficient_formats": dict(formats), "ocr_records": len(ocr),
                    "legacy_ocr_pages": sum(v[1] for v in legacy.values()),
                    "legacy_ocr_chars": sum(v[2] for v in legacy.values()), "legacy_ocr_join": dict(joins)},
        "EL2110_guides_in_manifest": guides,
    }


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path, nargs="?")
    parser.add_argument("--guide-audit", type=Path)
    parser.add_argument("--ocr-manifest", type=Path)
    parser.add_argument("--output", type=Path)
    parser.add_argument("--pdf-files", type=int, default=8)
    parser.add_argument("--pdf-pages", type=int, default=16)
    parser.add_argument("--office-files", type=int, default=64)
    args = parser.parse_args(argv)
    try:
        if args.guide_audit or args.ocr_manifest:
            if args.root or not (args.guide_audit and args.ocr_manifest):
                raise ValueError("audit_mode_requires_two_manifests")
            result = reconcile_guide_audit(args.guide_audit, args.ocr_manifest)
        else:
            if args.root is None:
                raise ValueError("source_directory_required")
            root = args.root.resolve(strict=True)
            if args.output and args.output.resolve().is_relative_to(root):
                raise ValueError("output_inside_source")
            result = scan(root, pdf_files=args.pdf_files, pdf_pages=args.pdf_pages, office_files=args.office_files)
        if args.output:
            with args.output.open("x", encoding="utf-8", newline="\n") as out:
                json.dump(result, out, indent=2, sort_keys=True)
                out.write("\n")
        print(json.dumps(result["summary"], sort_keys=True))
        return 1 if result["summary"].get("errors") else 0
    except (ValueError, OSError):
        print(json.dumps({"error": "invalid_input_or_output"}))
        return 2


if __name__ == "__main__":
    raise SystemExit(main())
