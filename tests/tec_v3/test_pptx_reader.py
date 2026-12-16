"""Synthetic transitional OPC fragments, never passed to an Office program."""
from contextlib import redirect_stdout
from io import StringIO
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch
import zipfile

import pptx_reader as ppt
from tec_inventory import inventory


NS = (f'xmlns:p="{ppt.P[1:-1]}" xmlns:a="{ppt.A[1:-1]}" xmlns:r="{ppt.R}" '
      f'xmlns:mc="{ppt.MC[1:-1]}"')
ORDER = '<p:sldId id="501" r:id="z"/><p:sldId id="400" r:id="a"/>'


def edge(key, kind, target, extra=""):
    return f'<Relationship Id="{key}" Type="{ppt.R}/{kind}" Target="{target}" {extra}/>'


def rels(*edges):
    return f'<Relationships xmlns="{ppt.opc.REL[1:-1]}">{"".join(edges)}</Relationships>'


def shape(text, placeholder="body"):
    return (f'<p:sp><p:nvSpPr><p:nvPr><p:ph type="{placeholder}"/></p:nvPr></p:nvSpPr>'
            f'<p:txBody><a:p><a:r><a:t>{text}</a:t></a:r></a:p></p:txBody></p:sp>')


def story(content, tag="sld", extra=""):
    return (f'<p:{tag} {NS} {extra}><p:cSld><p:spTree>{content}'
            f'</p:spTree></p:cSld></p:{tag}>')


class PptxReaderTest(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.base = Path(tmp.name)
        self.root = self.base / "examples"
        self.root.mkdir()
        self.path = self.root / "private.pptx"

    def make(self, content, order=ORDER, back="z", prefix="", external=False):
        first = (edge("z", "slide", "https://example.invalid/secret", 'TargetMode="External"')
                 if external else edge("z", "slide", "../pages/z.xml"))
        with zipfile.ZipFile(self.path, "w") as z:
            z.writestr("[Content_Types].xml",
                       f'<Types xmlns="{ppt.opc.TYPES[1:-1]}"><Override PartName="/deck/book.xml" '
                       'ContentType="application/vnd.openxmlformats-officedocument.'
                       'presentationml.presentation.main+xml"/></Types>')
            z.writestr("_rels/.rels", rels(edge("main", "officeDocument", "deck/book.xml")))
            z.writestr("deck/book.xml", f'<p:presentation {NS}><p:sldIdLst>{order}</p:sldIdLst></p:presentation>')
            z.writestr("deck/_rels/book.xml.rels", rels(edge("a", "slide", "/pages/a.xml"), first))
            z.writestr("pages/a.xml", story(shape("last"), extra='show="0"'))
            z.writestr("pages/z.xml", prefix + story(content))
            z.writestr("pages/_rels/z.xml.rels", rels(
                edge("n", "notesSlide", "../notes/speaker.xml"),
                edge("m", "image", "../media/untouched.png"),
                edge("l", "hyperlink", "https://example.invalid/private", 'TargetMode="External"')))
            z.writestr("notes/speaker.xml", story(shape("secret speaker text"), tag="notes"))
            if back:
                z.writestr("notes/_rels/speaker.xml.rels", rels(edge("b", "slide", f"../pages/{back}.xml")))
            z.writestr("media/untouched.png", b"do not decode")

    def read(self):
        h0 = inventory(self.root, full=True)
        with self.path.open("rb") as stream:
            return ppt.read_presentation(stream, self.path.stat().st_size, h0["files"][0]["id"]), h0

    def test_order_uses_slide_list_not_files_or_relationship_order(self):
        self.make(shape("first"))
        result, h0 = self.read()
        first, last = result["slides"]
        self.assertEqual([s["slide_id"] for s in result["slides"]], ["501", "400"])
        self.assertEqual([s["position"] for s in result["slides"]], [1, 2])
        self.assertEqual(first["part_id"], h0["members"][5]["id"])
        self.assertEqual(last["part_id"], h0["members"][4]["id"])
        self.assertEqual(first["blocks"][0]["paragraphs"][0]["text"], "first")
        self.assertTrue(last["hidden"])
        self.assertIsNone(last["notes"])
        note = first["notes"]
        self.assertTrue(note["backlink"])
        self.assertEqual(note["part_id"], h0["members"][7]["id"])
        self.assertEqual(note["blocks"][0]["placeholder"], "body")
        self.assertEqual(note["blocks"][0]["paragraphs"][0]["text"], "secret speaker text")

    def test_runs_nested_groups_tables_and_alternates(self):
        self.make('<p:grpSp><p:sp><p:txBody><a:p><a:r><a:t> x&amp;y </a:t></a:r>'
                  '<a:br/><a:fld type="slidenum"><a:t>42</a:t></a:fld></a:p><a:p/>'
                  '</p:txBody></p:sp></p:grpSp>'
                  '<p:graphicFrame><a:graphic><a:graphicData><a:tbl><a:tr><a:tc/>'
                  '<a:tc><a:txBody><a:p><a:r><a:t>cell</a:t></a:r></a:p></a:txBody></a:tc>'
                  '</a:tr></a:tbl></a:graphicData></a:graphic></p:graphicFrame>'
                  '<mc:AlternateContent><mc:Choice Requires="p">' + shape("preferred") +
                  '</mc:Choice><mc:Fallback>' + shape("duplicate") + '</mc:Fallback></mc:AlternateContent>'
                  '<mc:AlternateContent><mc:Choice Requires="p"><p:pic/></mc:Choice><mc:Fallback>' +
                  shape("fallback") + '</mc:Fallback></mc:AlternateContent>')
        result, _ = self.read()
        group, empty, cell, preferred, fallback = result["slides"][0]["blocks"]
        self.assertEqual(group["path"], (0, 0))
        self.assertEqual([p["text"] for p in group["paragraphs"]], [" x&y \n42", ""])
        self.assertEqual(group["paragraphs"][0]["spans"][-1]["kind"], "field_result")
        self.assertEqual(empty["paragraphs"], [])
        self.assertEqual((cell["row"], cell["column"]), (0, 1))
        self.assertEqual(cell["paragraphs"][0]["text"], "cell")
        self.assertEqual(preferred["paragraphs"][0]["text"], "preferred")
        self.assertEqual(fallback["paragraphs"][0]["text"], "fallback")
        self.assertEqual(result["omitted"]["alternate_branches"], 2)

    def test_links_are_never_opened_and_no_slide_inference(self):
        self.make(shape("first"), order='<p:sldId id="501" r:id="z"/>', back=None)
        original = zipfile.ZipFile.open

        def guard(archive, item, *args, **kwargs):
            self.assertNotIn(getattr(item, "filename", item), ("media/untouched.png", "pages/a.xml"))
            return original(archive, item, *args, **kwargs)

        with patch("socket.socket", side_effect=AssertionError("offline")), patch.object(zipfile.ZipFile, "open", guard):
            report = ppt.scan(self.root)
        self.assertEqual(report["slides"]["parts"], 1)
        self.assertEqual(report["notes"]["parts"], 1)
        self.assertEqual(report["counts"]["notes_with_backlink"], 0)
        self.assertEqual(report["omitted"], {"external_links": 1, "media_relationships": 1,
                                             "unlisted_slide_relationships": 1})

    def test_invalid_notes_backlink_or_story_and_duplicate_order(self):
        for opts, failure in [
                ({"back": "a"}, "notes_backlink_mismatch"),
                ({"external": True}, "unavailable_story"),
                ({"order": ORDER + ORDER}, "ambiguous_or_unavailable_slide"),
                ({"order": '<p:sldId id="333" r:id="missing"/>'}, "ambiguous_or_unavailable_slide"),
                ({"prefix": '<!DOCTYPE sld [<!ENTITY t "bad">]>'}, "xml_policy")]:
            with self.subTest(failure=failure):
                self.make(shape("x"), **opts)
                self.assertEqual(ppt.scan(self.root)["errors"], {failure: 1})

    def test_budgets_do_not_emit_partial_record_counts(self):
        self.make(shape("secret text"))
        for key, code in [("MAX_XML", "presentation_budget_or_codec"), ("MAX_SLIDES", "slide_limit"),
                          ("MAX_CHARS", "text_limit"), ("MAX_RECORDS", "text_limit")]:
            with patch.object(ppt, key, 1):
                report = ppt.scan(self.root)
                self.assertEqual(report["errors"], {code: 1})
                self.assertEqual(report["slides"], {})
        self.make("<p:grpSp>" * 49 + shape("x") + "</p:grpSp>" * 49)
        self.assertEqual(ppt.scan(self.root)["errors"], {"group_depth_limit": 1})

    def test_aggregate_only_and_no_overwrite(self):
        self.make(shape("learner example"))
        original = self.path.read_bytes()
        out = self.base / "report.json"
        with redirect_stdout(StringIO()) as console:
            self.assertEqual(ppt.main([str(self.root), "--output", str(self.root / "out.json")]), 2)
            self.assertEqual(ppt.main([str(self.root), "--output", str(out)]), 0)
            self.assertEqual(ppt.main([str(self.root), "--output", str(out)]), 2)
        for private in ("learner", "private", "secret", "example.invalid", "pages/z.xml"):
            self.assertNotIn(private, console.getvalue() + out.read_text())
        self.assertEqual(json.loads(out.read_text()), ppt.scan(self.root))
        self.assertEqual(original, self.path.read_bytes())


if __name__ == "__main__":
    unittest.main()
