"""Synthetic OPC fragments for the bounded XLSX reader. No Office dependency."""
from contextlib import redirect_stdout
from io import StringIO
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch
import zipfile

import xlsx_reader as reader
from tec_inventory import inventory


REL = reader.REL
SS = reader.NS[1:-1]
PACKAGE = reader.opc.REL[1:-1]


def edge(key, kind, target, attrs=""):
    return f'<Relationship Id="{key}" Type="{REL}/{kind}" Target="{target}" {attrs}/>'


def rels(*items):
    return f'<Relationships xmlns="{PACKAGE}">{"".join(items)}</Relationships>'


class XlsxReaderTest(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.base = Path(tmp.name)
        self.root = self.base / "corpus"
        self.root.mkdir()
        self.path = self.root / "private-file.xlsx"

    def make(self, cells, *, target="sheets/one.xml", attr="", prefix="", row=1):
        # Deliberately non-standard package paths: relationships are authoritative.
        with zipfile.ZipFile(self.path, "w") as z:
            z.writestr("[Content_Types].xml",
                       f'<Types xmlns="{reader.opc.TYPES[1:-1]}"><Override PartName="/book/main.xml" '
                       'ContentType="application/vnd.openxmlformats-officedocument.'
                       'spreadsheetml.sheet.main+xml"/></Types>')
            z.writestr("_rels/.rels", rels(edge("id", "officeDocument", "book/main.xml")))
            z.writestr("book/main.xml",
                       f'<workbook xmlns="{SS}" xmlns:r="{REL}"><sheets>'
                       '<sheet name="private-sheet" sheetId="1" r:id="rA"/>'
                       '<sheet name="O&apos;Brien 2" sheetId="2" r:id="rB"/>'
                       '</sheets></workbook>')
            z.writestr("book/_rels/main.xml.rels", rels(
                edge("rStrings", "sharedStrings", "/resources/text.xml"),
                edge("rB", "worksheet", "sheets/two.xml"),
                edge("rA", "worksheet", target, attr),
                edge("rExternal", "externalLink", "https://example.invalid/secret", 'TargetMode="External"')))
            z.writestr("resources/text.xml",
                       f'<sst xmlns="{SS}"><si><r><t xml:space="preserve">private </t></r>'
                       '<r><t>string</t></r><rPh><t>not content</t></rPh></si></sst>')
            z.writestr("book/sheets/two.xml",
                       f'<worksheet xmlns="{SS}"><sheetData><row r="1"><c r="A1"><v>5</v></c>'
                       '</row></sheetData></worksheet>')
            z.writestr("book/sheets/one.xml", prefix + f'<worksheet xmlns="{SS}"><sheetData>'
                       f'<row r="{row}">{cells}</row></sheetData></worksheet>')

    def read(self):
        src = inventory(self.root, full=True)
        with self.path.open("rb") as stream:
            return reader.read_workbook(stream, self.path.stat().st_size, src["files"][0]["id"]), src

    def test_stale_saved_value_remains_distinct_from_expected(self):
        self.make('<c r="A1"><v>2</v></c><c r="B1"><f>A1+1</f><v>99</v></c>'
                  '<c r="C1"><f>B1+1</f></c><c r="D1"><f>A1*0</f><v>0</v></c>'
                  '<c r="E1"><f>A1</f><v/></c>')
        parsed, h0 = self.read()
        a, stale, missing, zero, empty = parsed["cells"][:5]
        self.assertEqual(a["stored"], "2")
        self.assertEqual(stale["formula"], "A1+1")
        self.assertEqual(stale["stored"], "99")
        # The independent fixture expectation is 3. Never evaluate the XML formula.
        self.assertNotEqual(stale["stored"], "3")
        self.assertEqual(stale["cache"], "saved_unverified")
        self.assertEqual((missing["cache"], missing["stored"]), ("missing", None))
        self.assertEqual((zero["cache"], zero["stored"]), ("saved_unverified", "0"))
        self.assertEqual((empty["cache"], empty["stored"]), ("empty", ""))
        self.assertEqual(stale["refs"], [{"sheet_id": a["sheet_id"], "first": "A1",
                                          "last": None, "status": "stored_cell"}])
        self.assertEqual(stale["sheet_id"], h0["members"][-1]["id"])
        self.assertEqual(parsed["book_id"], h0["members"][2]["id"])
        summary = reader.scan(self.root)
        self.assertEqual(summary["cache_states"], {"saved_unverified": 2, "missing": 1, "empty": 1})
        self.assertFalse(summary["recalculated"])

    def test_quoted_cross_sheet_ranges_and_literals(self):
        self.make("""<c r="A1"><f>SUM('O''Brien 2'!$a$1,B1:C3,D7,NoTab!A5,"E1",""" +
                  '''"ignore ""Z9""",LOG10(20))</f><v>12</v></c>''')
        book, _ = self.read()
        row = book["cells"][0]
        self.assertEqual(row["dependency_mode"], "lexical_a1")
        self.assertEqual([r["status"] for r in row["refs"]],
                         ["stored_cell", "range_not_expanded", "unstored_cell", "unknown_sheet"])
        self.assertEqual(row["refs"][0]["sheet_id"], book["sheet_order"][1])
        self.assertEqual((row["refs"][1]["first"], row["refs"][1]["last"]), ("B1", "C3"))

    def test_unsupported_references_are_not_invented(self):
        self.make('''<c r="A1"><f>'[2]Other'!B1</f></c><c r="B1"><f>INDIRECT("D1")</f></c>
                  <c r="C1"><f t="shared" si="17"/><v>23</v></c>
                  <c r="D1"><f>SomeName+A1</f></c><c r="E1"><f>Table1[Amount]</f></c>''')
        with patch("socket.socket", side_effect=AssertionError("offline")):
            result = reader.scan(self.root)
        self.assertEqual(result["counts"]["external_relationships"], 1)
        self.assertEqual(result["dependency_modes"], {"unsupported": 3, "dynamic_or_link": 1, "unresolved": 1})
        self.assertEqual(result["reference_states"], {})

    def test_text_types_provenance_and_report_privacy(self):
        self.make('<c r="A1" t="s"><v>0</v></c><c r="B1" t="inlineStr"><is><t>=A1</t></is></c>'
                  '<c r="C1" s="2"/><c r="D1" t="b"><v>1</v></c><c r="E1" t="e"><v>#REF!</v></c>'
                  '<c r="F1" t="str"><f>"private value"</f><v>private value</v></c>'
                  '<c r="G1" t="d"><v>2025-01-01</v></c>')
        parsed, src = self.read()
        c = parsed["cells"]
        self.assertEqual(c[0]["stored"], "private string")
        self.assertEqual(c[0]["shared_part"], src["members"][4]["id"])
        self.assertEqual(c[1]["stored"], "=A1")
        self.assertNotIn("formula", c[1])
        self.assertEqual([r["type"] for r in c[2:7]], ["blank", "boolean", "error", "text", "iso_date"])
        report = json.dumps(reader.scan(self.root))
        for sensitive in ("private", "O'Brien", "#REF!", "example.invalid", "A1", "2025-01-01"):
            self.assertNotIn(sensitive, report)

    def test_rejection_is_local_to_workbook(self):
        for xml, code in [
                ('<c r="A1" t="n"><v>invalid</v></c>', "invalid_numeric_literal"),
                ('<c r="A1" t="b"><v>7</v></c>', "invalid_boolean"),
                ('<c r="A1" t="s"><v>-1</v></c>', "shared_string_index"),
                ('<c r="A1"/><c r="A1"/>', "ambiguous_coordinate"),
                ('<c r="C2"/>', "ambiguous_coordinate"),
                ('<c r="XFE1"/>', "unsupported_address"),
                ('<c r="A1"><v>2</v><v>3</v></c>', "ambiguous_cell"),
                ('<c r="A1"><f>' + '1' * 8193 + '</f></c>', "formula_limit")]:
            with self.subTest(code=code):
                self.make(xml)
                self.assertEqual(reader.scan(self.root)["errors"], {code: 1})
        self.make("", target="https://example.invalid/private", attr='TargetMode="External"')
        self.assertEqual(reader.scan(self.root)["errors"], {"unavailable_required_part": 1})
        self.make("", prefix='<!DOCTYPE worksheet [<!ENTITY p "bad">]>')
        self.assertEqual(reader.scan(self.root)["errors"], {"xml_policy": 1})
        self.make('<c r="A1"/>')
        with patch.object(reader, "MAX_CELLS", 1):
            self.assertEqual(reader.scan(self.root)["errors"], {"workbook_graph_limit": 1})

    def test_cli_no_write_inside_source_or_over_previous_output(self):
        self.make('<c r="A1"/>')
        original = self.path.read_bytes()
        output = self.base / "new.json"
        with redirect_stdout(StringIO()):
            self.assertEqual(reader.main([str(self.root), "--output", str(self.root / "out.json")]), 2)
            self.assertEqual(reader.main([str(self.root), "--output", str(output)]), 0)
            self.assertEqual(reader.main([str(self.root), "--output", str(output)]), 2)
        self.assertEqual(json.loads(output.read_text()), reader.scan(self.root))
        self.assertEqual(original, self.path.read_bytes())


if __name__ == "__main__":
    unittest.main()
