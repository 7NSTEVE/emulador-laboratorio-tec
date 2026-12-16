"""Synthetic WordprocessingML packages. No original application or network."""
from contextlib import redirect_stdout
from io import StringIO
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch
import zipfile

import docx_reader as doc
from tec_inventory import inventory

NS = (f'xmlns:w="{doc.W[:-1]}" xmlns:r="{doc.R}" xmlns:mc="{doc.MC[:-1]}" '
      'xmlns:m="http://schemas.openxmlformats.org/officeDocument/2006/math"')
SECT = ('<w:sectPr><w:headerReference w:type="default" r:id="head"/>'
        '<w:footerReference w:type="first" r:id="foot"/></w:sectPr>')


def rels(*edges):
    return f'<Relationships xmlns="{doc.opc.REL[1:-1]}">{"".join(edges)}</Relationships>'


def edge(rid, kind, path, extra=""):
    return f'<Relationship Id="{rid}" Type="{doc.R}/{kind}" Target="{path}" {extra}/>'


def para(text):
    return f'<w:p><w:r><w:t>{text}</w:t></w:r></w:p>'


class DocxReaderTest(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.base = Path(tmp.name)
        self.root = self.base / "data"
        self.root.mkdir()
        self.path = self.root / "private.docx"

    def make(self, content, *, prefix="", external_header=False):
        header = (edge("head", "header", "https://example.invalid/download", 'TargetMode="External"')
                  if external_header else edge("head", "header", "../h/header.xml"))
        with zipfile.ZipFile(self.path, "w") as z:
            z.writestr("[Content_Types].xml",
                       f'<Types xmlns="{doc.opc.TYPES[1:-1]}"><Override PartName="/src/document.xml" '
                       'ContentType="application/vnd.openxmlformats-officedocument.'
                       'wordprocessingml.document.main+xml"/></Types>')
            z.writestr("_rels/.rels", rels(edge("start", "officeDocument", "src/document.xml")))
            z.writestr("src/document.xml", prefix + f'<w:document {NS}><w:body>{content}{SECT}'
                       '</w:body></w:document>')
            z.writestr("src/_rels/document.xml.rels", rels(header, edge("foot", "footer", "/f/f.xml"),
                       edge("hyper", "hyperlink", "https://example.invalid/private", 'TargetMode="External"')))
            z.writestr("h/header.xml", f'<w:hdr {NS}>{para("private header")}</w:hdr>')
            z.writestr("f/f.xml", f'<w:ftr {NS}>{para("first footer")}</w:ftr>')
            z.writestr("unused.xml", b"not referenced or opened")

    def read(self):
        h0 = inventory(self.root, full=True)
        with self.path.open("rb") as stream:
            result = doc.read_document(stream, self.path.stat().st_size, h0["files"][0]["id"])
        return result, h0

    def test_scattered_text_fields_controls_and_section_provenance(self):
        self.make('<w:p><w:pPr><w:pStyle w:val="title"/><w:tabs><w:tab/></w:tabs></w:pPr>'
                  '<w:r><w:t xml:space="preserve">Before </w:t><w:tab/><w:t>A&amp;B</w:t></w:r>'
                  '<w:hyperlink r:id="hyper"><w:r><w:t>link</w:t></w:r></w:hyperlink>'
                  '<w:r><w:br/><w:instrText>NEVER FETCH</w:instrText><w:t>saved</w:t></w:r>'
                  '<w:del><w:r><w:t>deleted</w:t></w:r></w:del>'
                  '<w:ins><w:r><w:cr/><w:t>insert</w:t></w:r></w:ins></w:p><w:p/>')
        with patch("socket.socket", side_effect=AssertionError("no network")):
            result, h0 = self.read()
        body, header, footer = result["stories"]
        self.assertEqual(body["part_id"], h0["members"][2]["id"])
        self.assertEqual([p["text"] for p in doc.paragraphs(body)], ["Before \tA&Blink\nsaved\rinsert", ""])
        self.assertEqual(body["records"][0]["style"], "title")
        self.assertEqual(body["omitted"], {"field_instruction": 1, "deletion": 1})
        self.assertEqual(doc.paragraphs(header)[0]["text"], "private header")
        self.assertEqual(doc.paragraphs(footer)[0]["text"], "first footer")
        self.assertEqual(body["records"][-2]["part_id"], h0["members"][4]["id"])
        self.assertEqual(body["records"][-1]["part_id"], h0["members"][5]["id"])
        self.assertEqual(body["records"][-1]["variant"], "first")
        self.assertEqual(result["external_relationships"], 1)

    def test_nested_tables_cell_order_and_merges(self):
        self.make(para("before") + '<w:tbl><w:tr><w:tc><w:tcPr><w:gridSpan w:val="2"/>'
                  '<w:vMerge w:val="restart"/></w:tcPr>' + para("first") +
                  '<w:tbl><w:tr><w:tc>' + para("nested") + '</w:tc></w:tr></w:tbl>' +
                  para("tail") + '</w:tc></w:tr><w:tr><w:tc><w:tcPr><w:vMerge/></w:tcPr>'
                  '<w:p/></w:tc></w:tr></w:tbl>' + para("after"))
        body = self.read()[0]["stories"][0]
        cells = [(i, v) for i, v in enumerate(body["records"]) if v["kind"] == "cell"]
        self.assertEqual([(v["span"], v["vertical_merge"]) for _, v in cells],
                         [(2, "restart"), (1, None), (1, "continue")])
        ps = doc.paragraphs(body)
        self.assertEqual([p["text"] for p in ps], ["before", "first", "nested", "tail", "", "after"])
        self.assertEqual([p["parent"] for p in ps],
                         [None, cells[0][0], cells[1][0], cells[0][0], cells[2][0], None])

    def test_textboxes_do_not_double_count_compatibility_branch(self):
        self.make('<w:p><w:r><w:t>b</w:t><mc:AlternateContent><mc:Choice Requires="w">'
                  '<w:drawing><w:txbxContent>' + para("chosen") + '</w:txbxContent></w:drawing>'
                  '</mc:Choice><mc:Fallback><w:txbxContent>' + para("fallback") +
                  '</w:txbxContent></mc:Fallback></mc:AlternateContent><w:t>c</w:t></w:r></w:p>'
                  '<w:altChunk r:id="missing"/><m:oMath><m:t>not supported</m:t></m:oMath>')
        body = self.read()[0]["stories"][0]
        self.assertEqual([p["text"] for p in doc.paragraphs(body)], ["bc", "chosen"])
        self.assertEqual(body["omitted"], {"alternate_branch": 1, "alternate_chunk": 1, "math": 1})
        self.assertEqual(doc.scan(self.root)["records"]["textbox"], 1)

    def test_xml_policy_malformed_and_structure_budgets(self):
        self.make(para("text"), prefix='<!DOCTYPE document [<!ENTITY t "bad">]>')
        self.assertEqual(doc.scan(self.root)["errors"], {"xml_policy": 1})
        for value, expected in [
                ('<w:p><w:r><w:t><w:t>x</w:t></w:t></w:r></w:p>', "nested_text"),
                ('<w:tc/>', "invalid_table_structure"),
                ('<w:sdt>' * 129 + '</w:sdt>' * 129, "xml_structure_limit"),
                ('<w:sectPr><w:headerReference r:id="absent"/></w:sectPr>', "invalid_section_link")]:
            self.make(value)
            self.assertEqual(doc.scan(self.root)["errors"], {expected: 1})
        self.make(para("text"))
        for key, expected in [("MAX_RECORDS", "record_limit"), ("MAX_CHARS", "text_limit"),
                              ("MAX_STORIES_BYTES", "story_budget_or_codec"), ("MAX_NODES", "xml_structure_limit")]:
            with patch.object(doc, key, 1):
                self.assertEqual(doc.scan(self.root)["errors"], {expected: 1})

    def test_external_story_not_followed(self):
        self.make(para("p"), external_header=True)
        with patch("socket.socket", side_effect=AssertionError("no network")):
            self.assertEqual(doc.scan(self.root)["errors"], {"invalid_story_link": 1})

    def test_cli_rejects_overwrite_and_contains_aggregates_only(self):
        self.make(para("secret value"))
        original = self.path.read_bytes()
        output = self.base / "report.json"
        with redirect_stdout(StringIO()):
            self.assertEqual(doc.main([str(self.root), "--output", str(self.root / "out.json")]), 2)
            self.assertEqual(doc.main([str(self.root), "--output", str(output)]), 0)
            self.assertEqual(doc.main([str(self.root), "--output", str(output)]), 2)
        raw = output.read_text()
        for text in ("secret", "private", "example.invalid", "first footer", "src/document.xml"):
            self.assertNotIn(text, raw)
        self.assertEqual(json.loads(raw), doc.scan(self.root))
        self.assertEqual(original, self.path.read_bytes())


if __name__ == "__main__":
    unittest.main()
