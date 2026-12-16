"""Offline synthetic PDF tests (reportlab, Pillow and pypdfium2)."""
from contextlib import redirect_stdout
from importlib.util import find_spec
from io import BytesIO, StringIO
import json
from pathlib import Path
import subprocess
import tempfile
import unittest
from unittest.mock import patch

import pdf_reader as reader


def fixture():
    from reportlab.lib.utils import ImageReader
    from reportlab.pdfgen.canvas import Canvas

    output = BytesIO()
    c = Canvas(output, pagesize=(240, 180), invariant=1)
    image = ImageReader(BytesIO(b"P6\n2 1\n255\n" + bytes([255, 0, 0, 0, 255, 0])))
    c.drawString(15, 80, "Private fixture 123")
    c.showPage()
    c.drawImage(image, 10, 30, width=60, height=30)
    c.showPage()
    c.showPage()  # No drawing, text or annotation.
    c.rect(20, 20, 50, 30)
    c.showPage()
    c.drawString(30, 130, "Caption")
    c.drawImage(image, 10, 30, width=60, height=30)
    c.showPage()
    c.linkURL("https://example.invalid/private", (10, 10, 50, 20))
    c.showPage()
    c.save()
    return output.getvalue()


AVAILABLE = all(find_spec(name) for name in ("reportlab", "PIL", "pypdfium2"))


class PDFReaderTest(unittest.TestCase):
    @unittest.skipUnless(AVAILABLE, "requires reportlab, Pillow and pypdfium2")
    def test_text_pixels_empty_vector_mixed_and_annotation(self):
        pages = reader.read_pdf(fixture())["pages"]
        self.assertEqual([p["page"] for p in pages], list(range(1, 7)))
        self.assertEqual([p["text"] for p in pages], ["Private fixture 123", "", "", "", "Caption", ""])
        self.assertEqual([p["evidence"] for p in pages], [
            "text_detected", "image_object_without_extracted_text", "no_text_objects_or_annotations_detected",
            "other_objects_without_extracted_text", "text_and_image", "annotations_without_extracted_text"])
        self.assertEqual(pages[1]["object_counts"], {"image": 1})
        self.assertEqual(pages[2]["object_counts"], {})
        self.assertEqual(pages[5]["annotations"], 1)

    @unittest.skipUnless(AVAILABLE, "requires reportlab, Pillow and pypdfium2")
    def test_cli_aggregates_only_deterministic_sample_and_unchanged_source(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp) / "data"
            root.mkdir()
            source = root / "a-private.pdf"
            original = fixture()
            source.write_bytes(original)
            (root / "b.pdf").write_bytes(b"invalid; not in sample")
            output = Path(temp) / "result.json"
            opts = [str(root), "--max-files", "1", "--output"]
            with redirect_stdout(StringIO()) as console:
                self.assertEqual(reader.main([*opts, str(root / "bad.json")]), 2)
                self.assertEqual(reader.main([*opts, str(output)]), 0)
            summary = json.loads(output.read_text())
            self.assertEqual(summary["counts"], {"sampled": 1, "read": 1, "pages": 6,
                                                "annotations": 1, "pages_with_images": 2, "pages_with_text": 2})
            self.assertFalse(summary["ocr"] or summary["rendered"] or summary["actions_followed"])
            for text in ("fixture 123", "private", "Caption", "example.invalid", "scan"):
                self.assertNotIn(text, console.getvalue() + output.read_text())
            self.assertEqual(original, source.read_bytes())
            with patch.object(reader, "scan", return_value=summary), redirect_stdout(StringIO()):
                self.assertEqual(reader.main([*opts, str(output)]), 2)
            self.assertEqual(summary, json.loads(output.read_text()))

    @unittest.skipUnless(AVAILABLE, "requires reportlab, Pillow and pypdfium2")
    def test_page_object_and_character_limits_on_trusted_fixture_only(self):
        data = fixture()
        for key, code in [("MAX_PAGES", "page_limit"), ("MAX_CHARS", "character_limit"),
                          ("MAX_OBJECTS", "object_limit")]:
            with patch.object(reader, key, 1), self.assertRaisesRegex(reader.PdfSkip, code):
                reader._parse(data)

    @unittest.skipUnless(AVAILABLE, "requires reportlab, Pillow and pypdfium2")
    def test_partial_is_not_counted_as_complete(self):
        with tempfile.TemporaryDirectory() as temp:
            (Path(temp) / "test.pdf").write_bytes(fixture())
            counts = reader.scan(Path(temp), preview_pages=2)["counts"]
            self.assertEqual(counts["partial_documents"], 1)
            self.assertEqual(counts.get("read", 0), 0)
            self.assertEqual(counts["pages"], 2)
            self.assertEqual(counts["pages_not_read"], 4)

    def test_reject_header_size_and_invalid_sample(self):
        for n in (-1, 0, 129, True, "1"):
            with self.assertRaisesRegex(reader.PdfSkip, "invalid_preview"):
                reader.read_pdf(b"%PDF-test", preview_pages=n)
        with patch.object(reader.subprocess, "run") as run:
            with self.assertRaisesRegex(reader.PdfSkip, "invalid_header"):
                reader.read_pdf(b"x.pdf")
            with patch.object(reader, "MAX_BYTES", 8), self.assertRaisesRegex(reader.PdfSkip, "size_limit"):
                reader.read_pdf(b"%PDF-1.7\n")
            run.assert_not_called()
        for limit in (0, 17):
            with self.assertRaisesRegex(reader.PdfSkip, "invalid_sample"):
                reader.scan(Path.cwd(), limit)

    def test_worker_timeout_and_process_failure_do_not_leak_content(self):
        for failure, code in [(subprocess.TimeoutExpired("private", 1), "worker_timeout"),
                              (OSError("private"), "worker_failure")]:
            with patch.object(reader.subprocess, "run", side_effect=failure) as run:
                with self.assertRaises(reader.PdfSkip) as error:
                    reader.read_pdf(b"%PDF-test")
                self.assertEqual(str(error.exception), code)
                self.assertIn("-I", run.call_args.args[0])
                self.assertNotIn(b"%PDF-test", run.call_args.args[0])
                self.assertEqual(run.call_args.kwargs["input"], b"%PDF-test")
                self.assertFalse(run.call_args.kwargs["shell"])

    def test_invalid_document_is_reported_without_private_name(self):
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp) / "secret.pdf"
            path.write_bytes(b"not a PDF")
            result = reader.scan(Path(temp))
            self.assertEqual(result["errors"], {"invalid_header": 1})
            self.assertNotIn("secret", json.dumps(result))


if __name__ == "__main__":
    unittest.main()
