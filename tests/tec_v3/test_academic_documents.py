"""Dispatch, privacy and end-to-end synthetic cases for the academic index."""
from contextlib import redirect_stdout
from importlib.util import find_spec
from io import BytesIO, StringIO
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch
import zipfile

import academic_documents as index
from tec_inventory import inventory


REL = "http://schemas.openxmlformats.org/officeDocument/2006/relationships"
P = "http://schemas.openxmlformats.org/presentationml/2006/main"
W = "http://schemas.openxmlformats.org/wordprocessingml/2006/main"
A = "http://schemas.openxmlformats.org/drawingml/2006/main"
S = "http://schemas.openxmlformats.org/spreadsheetml/2006/main"


def rels(kind, target):
    return (f'<Relationships xmlns="{index.opc.REL[1:-1]}"><Relationship Id="id" '
            f'Type="{REL}/{kind}" Target="{target}"/></Relationships>')


def office(root, fmt):
    with zipfile.ZipFile(root / ("private." + fmt), "w") as z:
        typ = index.opc.OFFICE["." + fmt]
        z.writestr("[Content_Types].xml", f'<Types xmlns="{index.opc.TYPES[1:-1]}">'
                   '<Override PartName="/main.xml" ContentType="application/vnd.openxmlformats-'
                   f'officedocument.{typ}.main+xml"/></Types>')
        z.writestr("_rels/.rels", rels("officeDocument", "main.xml"))
        if fmt == "docx":
            z.writestr("main.xml", f'<document xmlns="{W}"><body><p><r><t>private content</t></r>'
                       '</p></body></document>')
        elif fmt == "pptx":
            z.writestr("main.xml", f'<presentation xmlns="{P}" xmlns:r="{REL}">'
                       '<sldIdLst><sldId id="300" r:id="id"/></sldIdLst></presentation>')
            z.writestr("_rels/main.xml.rels", rels("slide", "item.xml"))
            z.writestr("item.xml", f'<sld xmlns="{P}" xmlns:a="{A}"><cSld><spTree><sp><txBody>'
                       '<a:p><a:r><a:t>private slide</a:t></a:r></a:p></txBody></sp></spTree></cSld></sld>')
        else:
            z.writestr("main.xml", f'<workbook xmlns="{S}" xmlns:r="{REL}"><sheets>'
                       '<sheet name="private tab" sheetId="1" r:id="id"/></sheets></workbook>')
            z.writestr("_rels/main.xml.rels", rels("worksheet", "item.xml"))
            z.writestr("item.xml", f'<worksheet xmlns="{S}"><sheetData><row r="1">'
                       '<c r="A1"><v>542678</v></c><c r="B1"><f>A1+1</f><v>891011</v></c>'
                       '</row></sheetData></worksheet>')


class AcademicIndexTest(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.base = Path(temp.name)
        self.root = self.base / "source"
        self.root.mkdir()

    def test_dispatch_calls_only_requested_reader(self):
        with patch.object(index.docx_reader, "read_document",
                          return_value={"stories": [], "external_relationships": 0}) as doc, \
             patch.object(index.pptx_reader, "read_presentation",
                          return_value={"slides": [], "omitted": {}}) as ppt, \
             patch.object(index.xlsx_reader, "read_workbook",
                          return_value={"cells": [], "sheet_order": [], "external_relationships": 0}) as xl, \
             patch.object(index.pdf_reader, "read_pdf", return_value={"pages": [], "total_pages": 0}) as pdf:
            for kind, func in [("docx", doc), ("pptx", ppt), ("xlsx", xl), ("pdf", pdf)]:
                src = BytesIO(b"bytes")
                index._dispatch(src, 5, "uid", kind, 4)
                if kind == "pdf":
                    func.assert_called_once_with(b"bytes", preview_pages=4)
                else:
                    func.assert_called_once_with(src, 5, "uid")
            with self.assertRaisesRegex(ValueError, "unsupported_format"):
                index._dispatch(BytesIO(), 0, "uid", "other", 4)
            self.assertEqual([f.call_count for f in (doc, ppt, xl, pdf)], [1, 1, 1, 1])

    def test_anonymous_index_joins_h0_and_preserves_sources(self):
        for kind in ("docx", "pptx", "xlsx"):
            office(self.root, kind)
        (self.root / "private.pdf").write_bytes(b"ignored-by-sample")
        sources = {p: p.read_bytes() for p in self.root.iterdir()}
        h0 = inventory(self.root, full=True)
        with patch.object(index.pdf_reader, "read_pdf", side_effect=AssertionError("unselected")):
            result = index.scan(self.root, pdf_files=0)
        self.assertEqual(result["summary"]["statuses"], {"indexed": 3, "sampled_out": 1})
        self.assertTrue(result["summary"]["partial"])
        self.assertEqual(result["summary"]["units"], {"sheet": 1, "document": 1, "slide": 1})
        catalog = {doc["format"]: doc for doc in result["documents"]}
        self.assertEqual({r["id"] for r in h0["files"]}, {r["id"] for r in catalog.values()})
        for doc in catalog.values():
            for unit in doc["units"]:
                self.assertIn(unit["id"], {r["id"] for r in h0["members"] if r["parent"] == doc["id"]})
                self.assertEqual(unit["position"], 1)
        sheet = catalog["xlsx"]["units"][0]["metrics"]
        self.assertEqual((sheet["cells"], sheet["cache_saved_unverified"], sheet["reference_stored_cell"]),
                         (2, 1, 1))
        for secret in ("private", "A1+1", "main.xml", "content", "item.xml"):
            self.assertNotIn(secret, json.dumps(result))
        self.assertNotIn(542678, sheet.values())
        self.assertNotIn(891011, sheet.values())
        self.assertEqual({p: p.read_bytes() for p in self.root.iterdir()}, sources)

    @unittest.skipUnless(find_spec("pypdfium2") and find_spec("reportlab"), "requires PDFium and reportlab")
    def test_end_to_end_four_readers_actual_pdf_prefix(self):
        from reportlab.pdfgen.canvas import Canvas

        for kind in ("docx", "pptx", "xlsx"):
            office(self.root, kind)
        out = BytesIO()
        canvas = Canvas(out, invariant=1)
        canvas.drawString(50, 100, "do not publish")
        canvas.showPage()
        canvas.showPage()
        canvas.save()
        path = self.root / "private.pdf"
        path.write_bytes(out.getvalue())
        result = index.scan(self.root, pdf_pages=1)
        self.assertEqual(result["summary"]["statuses"], {"indexed": 3, "partial": 1})
        self.assertEqual(result["summary"]["errors"], {})
        pdf = next(d for d in result["documents"] if d["format"] == "pdf")
        self.assertEqual((pdf["total_units"], pdf["omitted"]["pages_outside_preview"]), (2, 1))
        self.assertEqual(pdf["units"][0]["type"], "page")
        self.assertEqual(pdf["units"][0]["metrics"]["has_text"], 1)
        self.assertNotIn("do not publish", json.dumps(result))
        self.assertEqual(path.read_bytes(), out.getvalue())

    def test_failure_is_local_and_other_types_still_indexed(self):
        (self.root / "0.docx").write_bytes(b"not a package")
        (self.root / "1.docx").write_bytes(b"never read")
        (self.root / "not-supported.html").write_bytes(b"ignored")
        office(self.root, "xlsx")
        report = index.scan(self.root, office_files=1)
        self.assertEqual(report["summary"]["statuses"], {"indexed": 1, "failed": 1, "sampled_out": 1})
        self.assertEqual(sum(report["summary"]["errors"].values()), 1)
        self.assertTrue(report["summary"]["partial"])
        for item in report["documents"]:
            if item["status"] != "indexed":
                self.assertEqual(item["units"], [])
                self.assertIsNone(item["total_units"])

    def test_unit_limit_invalid_sample_and_no_partial_inference(self):
        office(self.root, "docx")
        office(self.root, "xlsx")
        with patch.object(index, "MAX_UNITS", 1):
            report = index.scan(self.root)
        self.assertEqual(report["summary"]["statuses"], {"indexed": 1, "sampled_out": 1})
        self.assertEqual(report["documents"][-1]["reason"], "unit_budget")
        self.assertFalse(index.scan(self.root)["summary"]["partial"])
        for invalid in ({"pdf_files": 17}, {"pdf_pages": 0}, {"office_files": -1}, {"pdf_files": False}):
            with self.assertRaisesRegex(ValueError, "invalid_sample"):
                index.scan(self.root, **invalid)

    def test_cli_aggregate_stdout_new_report_only(self):
        office(self.root, "docx")
        options = [str(self.root), "--output"]
        out = self.base / "index.json"
        with redirect_stdout(StringIO()) as console:
            self.assertEqual(index.main([*options, str(self.root / "ignored.json")]), 2)
            self.assertEqual(index.main([*options, str(out)]), 0)
            before = out.read_bytes()
            self.assertEqual(index.main([*options, str(out)]), 2)
        self.assertNotIn("private", console.getvalue())
        self.assertNotIn("documents", console.getvalue())
        self.assertEqual(out.read_bytes(), before)
        self.assertEqual(index.scan(self.root), json.loads(before))

    def _audit_manifests(self, audit_rows, ocr_rows):
        paths = (self.base / "guide_audit.jsonl", self.base / "legacy_ocr.jsonl")
        for path, rows in zip(paths, (audit_rows, ocr_rows)):
            path.write_text("".join(json.dumps(row) + "\n" for row in rows), encoding="utf-8")
        return paths

    @staticmethod
    def _guide_row(path, status="image_or_short", pages=2):
        row = {"path": path, "area": "01 Circuitos", "status": status, "pages": pages, "chars": 0,
               "domains": []}
        if status != "duplicate":
            row["excerpt"] = "private excerpt never returned"
        return row

    @staticmethod
    def _ocr_row(path, *, pages=2, ocr_pages=2):
        return {"ruta": path, "paginas": pages, "paginas_ocr": ocr_pages, "caracteres": 42,
                "estado": "ok", "error": "private error never returned"}

    def test_join_is_legacy_path_page_candidate_not_sha_or_parity(self):
        # Mirror the observed cardinalities, but never depend on the local private corpus.
        drive = "Recursos Drive TEC/private/"
        audit = [self._guide_row(drive + f"doc-{n}.pdf") for n in range(36)]
        audit += [self._guide_row(drive + f"doc-{n}.docx", pages=0) for n in range(6)]
        audit += [self._guide_row(f"Instructivos/Laboratorio_{n}.pdf", "text_read", n)
                  for n in range(1, 11)]
        audit += [dict(self._guide_row("copies/private sibling.pdf", "duplicate", 0),
                       duplicate_of="Instructivos/Laboratorio_1.pdf")]
        ocr = [self._ocr_row(f"PRIVATE\\DOC-{n}.PDF") for n in range(31)]
        # Exact basename in a different directory is not an OCR link.
        ocr += [self._ocr_row(f"private unrelated/doc-{n}.pdf") for n in range(31, 93)]
        inputs = self._audit_manifests(audit, ocr)
        before = tuple(p.read_bytes() for p in inputs)
        result = index.reconcile_guide_audit(*inputs)
        self.assertEqual(result["summary"]["statuses"], {"text_read": 10, "image_or_short": 42, "duplicate": 1})
        self.assertEqual(result["summary"]["legacy_ocr_join"],
                         {"path_and_page_count_match": 31, "candidate_pages": 62, "candidate_ocr_chars": 1302,
                          "unmatched_pdf": 5, "not_pdf": 6})
        self.assertEqual(result["summary"]["ocr_records"], 93)
        self.assertEqual(result["summary"]["duplicate_target_count_reported"], 1)
        self.assertEqual(result["summary"]["outside_drive_prefix"], {"text_read": 10, "duplicate": 1})
        self.assertEqual(result["EL2110_guides_in_manifest"], [
            {"id": f"P{n:02}", "status": "text_read", "pages": n} for n in range(1, 11)])
        self.assertIs(result["document_bytes_verified"], False)
        self.assertIs(result["corpus_completeness_verified"], False)
        self.assertIs(result["simulation_parity_verified"], False)
        for private in ("private", "Laboratorio", "duplicate_of", "doc-1", "excerpt"):
            self.assertNotIn(private, json.dumps(result))
        out = self.base / "audit-summary.json"
        args = ["--guide-audit", str(inputs[0]), "--ocr-manifest", str(inputs[1]), "--output", str(out)]
        with redirect_stdout(StringIO()) as console:
            self.assertEqual(index.main(args), 0)
            self.assertEqual(index.main(args), 2)
        self.assertNotIn("private", console.getvalue())
        self.assertEqual(result, json.loads(out.read_text(encoding="utf-8")))
        self.assertEqual(tuple(p.read_bytes() for p in inputs), before)

    def test_audit_join_rejects_partial_mismatched_or_ambiguous_metadata(self):
        group = [self._guide_row("Recursos Drive TEC/books/" + name + ".pdf")
                 for name in ("partial", "samebasename", "mismatch")]
        legacy = [self._ocr_row("books/partial.pdf", ocr_pages=1), self._ocr_row("other/samebasename.pdf"),
                  self._ocr_row("books/mismatch.pdf", pages=3)]
        result = index.reconcile_guide_audit(*self._audit_manifests(group, legacy))
        self.assertEqual(result["summary"]["legacy_ocr_join"],
                         {"partial_or_empty_ocr": 1, "unmatched_pdf": 1, "page_count_mismatch": 1})
        self.assertTrue(all(row["status"] == "not_in_manifest" for row in result["EL2110_guides_in_manifest"]))
        for item, pattern in ((self._guide_row("../private.pdf"), "audit_path"),
                              (self._guide_row("D:/private.pdf"), "audit_path"),
                              (group[0], "audit_identity_or_status"),
                              (dict(self._guide_row("private.pdf", "duplicate", 0),
                                    duplicate_of="missing.pdf"), "audit_duplicate_relation")):
            with self.subTest(pattern=pattern):
                with self.assertRaisesRegex(ValueError, pattern):
                    index.reconcile_guide_audit(*self._audit_manifests(group + [item], legacy))


if __name__ == "__main__":
    unittest.main()
