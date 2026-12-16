"""Sample PDF pages offline, without rendering, OCR, action or form handlers.

read_pdf(bytes) returns private text and evidence in page order, in memory.
scan(root) and the CLI publish only aggregated counts for the first N PDFs
in deterministic inventory traversal order. Objects are structural evidence:
presence is not visibility; absence of text does not identify a scan.

Usage: python -B tools/tec_v3/pdf_reader.py ROOT [--max-files 8] [--preview-pages N] [--output NEW_JSON]
Over 128 pages: refuse by default; opt in to a labelled prefix with --preview-pages.
Requires pypdfium2 installed in the interpreter's isolated environment.
"""
from __future__ import annotations

import argparse
from collections import Counter
import json
from pathlib import Path
import subprocess
import sys


MAX_BYTES = 16 * 1024 * 1024
MAX_PAGES = 128
MAX_OBJECTS = 100000
MAX_CHARS = 500000
WORKER_TIMEOUT = 12
MEMORY = 384 * 1024 * 1024


class PdfSkip(Exception):
    """A fixed diagnostic only; no input content in messages."""


def _limit_worker():
    """Limit only the disposable parser process, never the caller."""
    if sys.platform == "win32":
        import ctypes as c
        from ctypes import wintypes as t

        class Basic(c.Structure):
            _fields_ = [("times", c.c_longlong * 2), ("flags", t.DWORD),
                        ("working_set", c.c_size_t * 2), ("processes", t.DWORD),
                        ("affinity", c.c_size_t), ("priority", t.DWORD), ("scheduling", t.DWORD)]

        class Extended(c.Structure):
            _fields_ = [("basic", Basic), ("io", c.c_uint64 * 6),
                        ("process_memory", c.c_size_t), ("remaining", c.c_size_t * 3)]

        kernel = c.WinDLL("kernel32")
        kernel.CreateJobObjectW.argtypes = [c.c_void_p, t.LPCWSTR]
        kernel.CreateJobObjectW.restype = t.HANDLE
        kernel.SetInformationJobObject.argtypes = [t.HANDLE, c.c_int, c.c_void_p, t.DWORD]
        kernel.AssignProcessToJobObject.argtypes = [t.HANDLE, t.HANDLE]
        kernel.GetCurrentProcess.restype = t.HANDLE
        job = kernel.CreateJobObjectW(None, None)
        limits = Extended()
        limits.basic.flags = 0x100  # JOB_OBJECT_LIMIT_PROCESS_MEMORY
        limits.process_memory = MEMORY
        if not (job and kernel.SetInformationJobObject(job, 9, c.byref(limits), c.sizeof(limits))
                and kernel.AssignProcessToJobObject(job, kernel.GetCurrentProcess())):
            raise PdfSkip("no_memory_limit")
        # Process lifetime owns the job handle.
    elif sys.platform.startswith("linux"):
        import resource
        soft, hard = resource.getrlimit(resource.RLIMIT_AS)
        cap = min([MEMORY] + [n for n in (soft, hard) if n != resource.RLIM_INFINITY])
        resource.setrlimit(resource.RLIMIT_AS, (cap, cap))
    else:
        raise PdfSkip("no_memory_limit")


def _page(page, number, budget, raw):
    objects = Counter()
    kinds = {raw.FPDF_PAGEOBJ_TEXT: "text", raw.FPDF_PAGEOBJ_IMAGE: "image",
             raw.FPDF_PAGEOBJ_PATH: "path", raw.FPDF_PAGEOBJ_FORM: "form",
             raw.FPDF_PAGEOBJ_SHADING: "shading"}
    # Descend only a few levels; never decode image pixels or annotation targets.
    for obj in page.get_objects(max_depth=4):
        budget["objects"] += 1
        if budget["objects"] > MAX_OBJECTS:
            raise PdfSkip("object_limit")
        objects[kinds.get(obj.type, "other")] += 1
    annotations = raw.FPDFPage_GetAnnotCount(page)
    if annotations < 0:
        raise PdfSkip("annotation_count_failed")
    tx = page.get_textpage()
    try:
        count = tx.count_chars()
        if count < 0 or count + budget["characters"] > MAX_CHARS:
            raise PdfSkip("character_limit")
        text = tx.get_text_bounded(errors="replace") if count else ""
    finally:
        tx.close()
    budget["characters"] += max(count, len(text))
    if budget["characters"] > MAX_CHARS:
        raise PdfSkip("character_limit")
    if text.strip():
        evidence = "text_and_image" if objects["image"] else "text_detected"
    elif objects["image"]:
        evidence = "image_object_without_extracted_text"
    elif objects:
        evidence = "other_objects_without_extracted_text"
    elif annotations:
        evidence = "annotations_without_extracted_text"
    else:
        evidence = "no_text_objects_or_annotations_detected"
    return {"page": number, "text": text, "object_counts": dict(objects),
            "annotations": annotations, "evidence": evidence}


def _parse(data, preview_pages=None):
    import pypdfium2 as pdf
    import pypdfium2.raw as raw

    # Bytes only; no paths, form environment, JavaScript or link handling.
    try:
        book = pdf.PdfDocument(data)
    except pdf.PdfiumError as err:
        if getattr(err, "err_code", None) == raw.FPDF_ERR_PASSWORD:
            raise PdfSkip("password_required") from None
        raise PdfSkip("pdf_open_failed") from None
    pages, budget = [], Counter()
    try:
        total = len(book)
        if total < 1 or (preview_pages is None and total > MAX_PAGES):
            raise PdfSkip("page_limit")
        for index in range(min(total, preview_pages or MAX_PAGES)):
            page = book[index]
            try:
                pages.append(_page(page, index + 1, budget, raw))
            finally:
                page.close()
    finally:
        book.close()
    return {"pages": pages, "total_pages": total, "partial": len(pages) != total}


def _worker(preview_pages):
    try:
        _limit_worker()
        data = sys.stdin.buffer.read(MAX_BYTES + 1)
        if len(data) > MAX_BYTES:
            raise PdfSkip("size_limit")
        result = _parse(data, preview_pages)
    except PdfSkip as exc:
        result = {"error": str(exc)}
    except ImportError:
        result = {"error": "pdfium_unavailable"}
    except MemoryError:
        result = {"error": "memory_limit"}
    except Exception:
        result = {"error": "parser_error"}
    sys.stdout.buffer.write(json.dumps(result, ensure_ascii=True).encode("ascii"))


def _check_preview(value):
    if value is not None and (type(value) is not int or not 1 <= value <= MAX_PAGES):
        raise PdfSkip("invalid_preview")


def read_pdf(data, *, preview_pages=None):
    """Send a byte buffer, not a filename, to a short-lived isolated interpreter."""
    _check_preview(preview_pages)
    if not isinstance(data, bytes) or not data.startswith(b"%PDF-"):
        raise PdfSkip("invalid_header")
    if len(data) > MAX_BYTES:
        raise PdfSkip("size_limit")
    command = [sys.executable, "-I", "-B", "-c",
               "import runpy,sys; runpy.run_path(sys.argv[1])['_worker'](int(sys.argv[2]) or None)",
               str(Path(__file__).resolve()), str(preview_pages or 0)]
    try:
        worker = subprocess.run(command, input=data, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL,
                                timeout=WORKER_TIMEOUT, shell=False, cwd=Path(sys.executable).parent,
                                creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        if worker.returncode or len(worker.stdout) > 8 * 1024 * 1024:
            raise PdfSkip("worker_failure")
        result = json.loads(worker.stdout)
    except subprocess.TimeoutExpired as exc:
        raise PdfSkip("worker_timeout") from exc
    except (ValueError, OSError) as exc:
        raise PdfSkip("worker_failure") from exc
    if "error" in result:
        raise PdfSkip(result["error"])
    return result


def scan(root, max_files=8, *, preview_pages=None):
    _check_preview(preview_pages)
    if __package__:
        from . import document_projects as opc
    else:
        import document_projects as opc
    root = Path(root).resolve(strict=True)
    if not root.is_dir() or not 1 <= max_files <= 16:
        raise PdfSkip("invalid_sample")
    counts, evidence, objects, errors = (Counter() for _ in range(4))
    if preview_pages is not None:
        counts.update({"preview_limit": preview_pages, "partial_documents": 0, "pages_not_read": 0})
    try:
        for path, _, before in opc._files(root, errors):
            if path.suffix.lower() != ".pdf":
                continue
            counts["sampled"] += 1
            try:
                if before.st_size > MAX_BYTES:
                    raise PdfSkip("size_limit")
                with path.open("rb") as stream:
                    result = read_pdf(stream.read(MAX_BYTES + 1), preview_pages=preview_pages)
                after = path.stat(follow_symlinks=False)
                if any(getattr(before, k) != getattr(after, k) for k in ("st_ino", "st_size", "st_mtime_ns")):
                    raise PdfSkip("changed_during_scan")
            except (OSError, PdfSkip) as exc:
                errors[str(exc) if isinstance(exc, PdfSkip) else "read_error"] += 1
            else:
                if result["partial"]:
                    counts["partial_documents"] += 1
                    counts["pages_not_read"] += result["total_pages"] - len(result["pages"])
                else:
                    counts["read"] += 1
                for page in result["pages"]:
                    counts["pages"] += 1
                    counts["annotations"] += page["annotations"]
                    counts["pages_with_text"] += bool(page["text"].strip())
                    counts["pages_with_images"] += bool(page["object_counts"].get("image"))
                    objects.update(page["object_counts"])
                    evidence[page["evidence"]] += 1
            if counts["sampled"] == max_files:
                break
    except opc.Skip as exc:
        raise PdfSkip(str(exc)) from exc
    return {"schema": "tec.v3.pdf.sample/1", "sample_limit": max_files, "counts": dict(counts),
            "evidence": dict(evidence), "object_counts": dict(objects), "errors": dict(errors),
            "ocr": False, "rendered": False, "actions_followed": False}


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path)
    parser.add_argument("--max-files", type=int, default=8)
    parser.add_argument("--preview-pages", type=int)
    parser.add_argument("--output", type=Path)
    args = parser.parse_args(argv)
    try:
        root = args.root.resolve(strict=True)
        if args.output and args.output.resolve().is_relative_to(root):
            raise PdfSkip("output_inside_source")
        report = scan(root, args.max_files, preview_pages=args.preview_pages)
        if args.output:
            with args.output.open("x", encoding="utf-8", newline="\n") as out:
                json.dump(report, out, sort_keys=True, indent=2)
                out.write("\n")
        print(json.dumps(report, sort_keys=True))
        return 1 if report["errors"] else 0
    except (OSError, PdfSkip, ValueError) as exc:
        print(json.dumps({"error": str(exc) if isinstance(exc, PdfSkip) else "io_error"}))
        return 2


if __name__ == "__main__":
    raise SystemExit(main())
