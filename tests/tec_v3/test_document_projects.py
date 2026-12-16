"""Bounded synthetic tests; no installed Office, 7-Zip or student data needed."""
from contextlib import redirect_stdout
from io import StringIO
import json
from pathlib import Path
import struct
import tempfile
import unittest
from unittest.mock import patch
import warnings
import zipfile

import document_projects as docs
from tec_inventory import inventory, Skip


TYPES = ('<Types xmlns="http://schemas.openxmlformats.org/package/2006/content-types">'
         '<Override PartName="/word/document.xml" ContentType="application/vnd.openxmlformats-'
         'officedocument.wordprocessingml.document.main+xml"/></Types>')
START = '<Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships">'
END = '</Relationships>'
ROOT = (START + '<Relationship Id="rId1" Type="http://schemas.openxmlformats.org/officeDocument/'
        '2006/relationships/officeDocument" Target="word/document.xml"/>' + END)


class DocumentProjectsTest(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.base = Path(temp.name)
        self.root = self.base / "estudiante"
        self.root.mkdir()

    def package(self, relations, *, manifest=TYPES, extra=()):
        path = self.root / "información privada.docx"
        with warnings.catch_warnings():
            warnings.simplefilter("ignore", UserWarning)
            with zipfile.ZipFile(path, "w", compression=zipfile.ZIP_DEFLATED) as z:
                z.writestr("[Content_Types].xml", manifest)
                z.writestr("_rels/.rels", ROOT)
                z.writestr("word/document.xml", b"opaque private contents")
                z.writestr("word/_rels/document.xml.rels", START + relations + END)
                for key, value in extra:
                    z.writestr(key, value)
        return path

    def test_ids_join_inventory_graph_external_is_not_opened(self):
        f = self.package('<Relationship Id="img" Type="test/image" Target="../media/a%20b.png"/>'
                         '<Relationship Id="link" Type="test/hyperlink" TargetMode="External" '
                         'Target="https://example.invalid/private"/>',
                         extra=[("media/a b.png", b"bytes")])
        before = f.read_bytes()
        with patch("socket.socket", side_effect=AssertionError("no network")):
            report = docs.inspect_corpus(self.root)
        self.assertEqual(report, docs.inspect_corpus(self.root))
        self.assertEqual(before, f.read_bytes())
        data = inventory(self.root, full=True)
        doc = report["documents"][0]
        self.assertEqual(doc["id"], data["files"][0]["id"])
        self.assertTrue(doc["family_verified"])
        self.assertEqual(doc["parts"], 5)
        self.assertEqual(doc["relations"][1]["target"], data["members"][-1]["id"])
        self.assertEqual(doc["relations"][1]["source"], data["members"][2]["id"])
        self.assertEqual(report["summary"]["relationship_states"], {"resolved": 2, "external": 1})
        self.assertIsNone(doc["relations"][2]["target"])
        self.assertNotIn("private", json.dumps(report))
        self.assertNotIn("example.invalid", json.dumps(report))
        self.assertNotIn("estudiante", json.dumps(report))

    def test_dangling_duplicate_and_bad_targets(self):
        self.package(''.join(f'<Relationship Id="r" Type="test/image" Target="{target}"/>'
                             for target in ("no.png", "../../secret.xml", "file:///C:/secret.xml",
                                            "http://example.invalid", "%2e%2e/%2e%2e/value", "%2f")))
        row = docs.inspect_corpus(self.root)["documents"][0]
        self.assertEqual(row["issues"], {"missing": 1, "duplicate_relationship_id": 5,
                                        "outside_package": 2, "external_unmarked": 2, "invalid": 1})

    def test_xml_policy_and_bounded_expansion(self):
        for manifest, reason in (
            ('<!DOCTYPE Types [<!ENTITY p "bad">]>' + TYPES, "xml_policy"),
            ((TYPES + " " * (docs.XML_LIMIT + 1)).encode(), "xml_size_limit"),
            (TYPES.encode("utf-16"), "read_or_structure_error"),
        ):
            with self.subTest(reason=reason):
                self.package("", manifest=manifest)
                report = docs.inspect_corpus(self.root)
                self.assertIn(reason, report["summary"]["errors"])
                self.assertNotIn("relations", report["documents"][0])

    def test_bad_member_duplicate_wrong_extension_and_missing_manifest(self):
        for member, reason in (("../x", "unsafe_part"), ("word/document.xml", "duplicate_part")):
            self.package("", extra=[(member, b"")])
            self.assertIn(reason, docs.inspect_corpus(self.root)["summary"]["errors"])
        path = self.package("").rename(self.root / "wrong.xlsx")
        row = docs.inspect_corpus(self.root)["documents"][0]
        self.assertFalse(row["family_verified"])
        with zipfile.ZipFile(path, "w") as z:
            z.writestr("fake.xml", b"")
        self.assertIn("missing_opc_manifest", docs.inspect_corpus(self.root)["summary"]["errors"])

    def test_signature_independent_of_suffix(self):
        raw = b"\x89PNG\r\n\x1a\n" + struct.pack(">I4sIIBB", 13, b"IHDR", 7, 8, 8, 6)
        (self.root / "mismatch.jpg").write_bytes(raw)
        row = docs.inspect_corpus(self.root)["documents"][0]
        self.assertEqual((row["signature"], row["width"], row["height"]), ("png", 7, 8))
        self.assertTrue(row["alpha_channel"])
        self.assertEqual(docs.inspect_header(b"%PDF-1.7")["version"], "1.7")
        self.assertEqual(docs.inspect_header(b"\x00\x00")["signature"], "unrecognized")
        self.assertEqual(docs.inspect_header(b"\x00\x00\x00\x18ftypisom0000")["signature"], "isobmff")
        self.assertEqual(docs.inspect_header(b"ID3" + bytes(7))["signature"], "id3")

    def test_python_dependencies_never_import_or_execute(self):
        src = (b"import os, gpiozero, private_name, local, duplicated\n"
               b"from . import x\n__import__('private_name')\nraise AssertionError('must not execute')\n")
        result = docs._python_source(src, {"local": ["a"], "duplicated": ["a", "b"]})
        self.assertEqual(result["status"], "parsed")
        self.assertEqual([x["status"] for x in result["imports"]],
                         ["stdlib", "external_unverified", "external_unverified", "local_candidate",
                          "ambiguous", "relative_unresolved"])
        self.assertEqual(result["dynamic_calls_unresolved"], 1)
        self.assertNotIn("private_name", json.dumps(result))
        self.assertEqual(docs._python_source(b"if ???", {}), {"status": "unparsed"})

    def test_source_budgets_and_incomplete_expression(self):
        self.assertEqual(docs._python_source(b"x=1+" * 1000, {})["status"], "source_limit")
        self.assertEqual(docs._python_source(b"x" * 300000, {})["status"], "source_limit")
        self.assertEqual(docs._python_source(b"x = (", {})["status"], "unparsed")

    def test_sevenzip_reads_only_python_into_memory(self):
        path = self.root / "data.7z"
        path.write_bytes(b"7z")
        listing = (b"Path = src.py\nSize = 10\nEncrypted = -\n\n"
                   b"Path = cache\\cached.pyc\nSize = 123\nEncrypted = -\n")
        with patch.object(docs, "_seven_call", side_effect=[listing, b"import os\n"]) as run:
            result = docs.inspect_python(path, "id", "fake")
        self.assertEqual([m["status"] for m in result["members"]], ["parsed", "listed_only"])
        self.assertEqual(result["members"][1]["id"], docs.identity("id", 1, r"cache\cached.pyc"))
        self.assertEqual(run.call_count, 2)
        self.assertIn("-so", run.call_args[0][1])
        self.assertIn("-spd", run.call_args[0][1])
        self.assertEqual(len(list(self.root.iterdir())), 1)
        self.assertEqual(docs.inspect_corpus(self.root)["summary"]["by_scope"], {"sevenzip_not_configured": 1})

    def test_sevenzip_rejects_ambiguous_and_excessive_entries(self):
        for name in ("../x.py", "C:/x.py", "*.py", "@cmd.py", "-danger.py"):
            with self.assertRaises(Skip):
                docs._seven_index(f"Path = {name}\nSize = 1\nEncrypted = -".encode())
        for attrs in ("Size = 500000\nEncrypted = -", "Size = 2\nEncrypted = +"):
            with self.assertRaises(Skip):
                docs._seven_index(f"Path = s.py\n{attrs}".encode())
        bad = self.root / "7z.exe"
        bad.write_bytes(b"x")
        with self.assertRaises(Skip):
            docs.inspect_corpus(self.root, sevenzip=bad)

    def test_cli_preserves_originals_and_previous_reports(self):
        self.package("")
        output = self.base / "manifest.json"
        with redirect_stdout(StringIO()):
            self.assertEqual(docs.main([str(self.root), "--output", str(self.root / "report.json")]), 2)
            self.assertEqual(docs.main([str(self.root), "--output", str(output)]), 0)
            before = output.read_bytes()
            self.assertEqual(docs.main([str(self.root), "--output", str(output)]), 2)
            self.assertEqual(before, output.read_bytes())
        self.assertEqual(json.loads(before)["summary"]["opc_families_verified"], 1)


if __name__ == "__main__":
    unittest.main()

