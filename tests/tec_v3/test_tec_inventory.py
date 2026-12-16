"""Synthetic, offline H0 tests. Run: py -3.11 -B -m unittest -v test_tec_inventory."""
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
import warnings
import zipfile

from tec_inventory import inventory, Limits, Skip


class InventoryTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.base = Path(tmp.name)
        self.root = self.base / "carpeta privada"
        self.root.mkdir()

    def write_archive(self, entries, ext=".slx"):
        path = self.root / ("modelo_ñ" + ext)
        with warnings.catch_warnings():
            warnings.simplefilter("ignore", UserWarning)
            with zipfile.ZipFile(path, "w", compression=zipfile.ZIP_DEFLATED) as z:
                for key, data in entries:
                    z.writestr(key, data)
        return path

    def test_no_name_or_absolute_path_and_distinct_occurrences(self):
        for n in ("oculto.pdf", "óptico.pdf"):
            (self.root/n).write_bytes(b"%PDF-1.7")
        a = inventory(self.root, full=True)
        self.assertEqual(a, inventory(self.root, full=True))
        self.assertEqual(a["summary"]["files"], 2)
        self.assertNotEqual(a["files"][0]["id"], a["files"][1]["id"])
        self.assertEqual(a["files"][0]["sha256"], hashlib.sha256(b"%PDF-1.7").hexdigest())
        self.assertEqual(a["files"][0]["sha256"], a["files"][1]["sha256"])
        for text in ("privada", "oculto", "óptico", str(self.root)):
            self.assertNotIn(text, json.dumps(a, ensure_ascii=False))

    def test_duplicate_ordinals_and_path_safety(self):
        self.write_archive([("estructuras/", b""), ("a.xml", b"one"), ("a.xml", b"two"),
                            ("../escape.py", b"raise RuntimeError"), ("C:\\private.js", b"invalid")])
        result = inventory(self.root, full=True)
        m = result["members"]
        self.assertEqual([x["ordinal"] for x in m], [1, 2, 3, 4])
        self.assertTrue(all(x["parent"] == result["files"][0]["id"] for x in m))
        self.assertNotEqual(m[0]["id"], m[1]["id"])
        self.assertEqual(result["summary"]["payload_status"], {"hashed": 2, "unsafe_entry": 2})
        self.assertFalse((self.base / "escape.py").exists())
        self.assertNotIn("private.js", json.dumps(result))

    def test_rejects_broken_and_oversized(self):
        (self.root / "torn.jar").write_bytes(b"PK\x03\x04")
        self.write_archive([("x", b"A"*2048), ("y", b"ok")])
        q = inventory(self.root, limits=Limits(member_bytes=128))
        self.assertEqual(q["errors"], {"bad_directory": 1})
        self.assertEqual(q["payload_status"], {"hashed": 1, "payload_limit": 1})
        self.assertFalse(q["complete_member_hashes"])
        self.assertIn("directory_limit", inventory(self.root, limits=Limits(members=1))["errors"])

    def test_reference_subset_and_office(self):
        for ext in (".jar", ".ggb", ".slx", ".pdsprj", ".f3d", ".docx", ".xlsx", ".pptx", ".zip"):
            self.write_archive([("t.xml", b"<t/>")], ext)
        q = inventory(self.root)
        self.assertEqual(q["reference_members"], 5)
        self.assertEqual(q["members"], 9)
        self.assertTrue(q["complete_member_hashes"])
        self.assertEqual(q["hashed_files"], 9)

    def test_sevenzip_is_explicit_and_not_from_corpus(self):
        (self.root / "fixture.7z").write_bytes(b"7z")
        (self.root / "7z.exe").write_bytes(b"not executable")
        q = inventory(self.root)
        self.assertEqual(q["errors"], {"sevenzip_not_configured": 1})
        with self.assertRaises(Skip):
            inventory(self.root, sevenzip=self.root / "7z.exe")

    def test_extensionless_and_opaque(self):
        (self.root / "Emulator").write_bytes(b"\x7fELF\x02")
        (self.root / ".DS_Store").write_bytes(b"")
        (self.root / "mail.someprivatename").write_bytes(b"unparsed")
        q = inventory(self.root)
        self.assertEqual(q["by_extension"], {"no_extension": 1, ".ds_store": 1, "other": 1})
        self.assertEqual(q["signatures"]["ELF64"], 1)
        self.assertNotIn("someprivatename", json.dumps(q))

    def test_cli_refuses_source_output_and_overwrite(self):
        cli = Path(__file__).resolve().parents[2] / "tools" / "tec_v3" / "tec_inventory.py"
        def run(dest):
            return subprocess.run([sys.executable, "-I", "-B", str(cli), str(self.root), "--output", str(dest), "--full"],
                                  capture_output=True, timeout=10)
        self.assertEqual(run(self.root / "bad.json").returncode, 2)
        self.assertFalse((self.root / "bad.json").exists())
        out = self.base / "report.json"
        result = run(out)
        self.assertEqual(result.returncode, 0)
        self.assertEqual(json.loads(result.stdout), json.loads(out.read_bytes())["summary"])
        raw = out.read_bytes()
        self.assertEqual(run(out).returncode, 2)
        self.assertEqual(raw, out.read_bytes())


    def test_header_and_role_are_not_inferred_from_suffix(self):
        for name, data in (("Makefile", b"all:\n"), ("compile_command", b"gcc file.c"),
                           ("misleading.exe", b"#!/usr/bin/env python\n"),
                           ("core", b"\x7fELF\x02"), ("test.ms14", b"MSMCompressedElectronicsWorkbenchXML"),
                           ("raw.kicad_pcb", b"(kicad_pcb"), ("experiment.s2p", b"!")):
            (self.root / name).write_bytes(data)
        q = inventory(self.root)
        self.assertEqual(q["header_mismatches"], {".exe": 1})
        self.assertEqual(q["signatures"]["SHEBANG"], 1)
        self.assertEqual(q["signatures"]["MSM_COMPRESSED"], 1)
        self.assertEqual(q["by_extension"][".s2p"], 1)
        self.assertEqual(q["by_extension"][".kicad_pcb"], 1)
        self.assertEqual(q["extensionless_roles"], {"makefile": 1, "build_recipe": 1, "elf_binary": 1})

    @staticmethod
    def rels(*targets):
        ns = "http://schemas.openxmlformats.org/package/2006/relationships"
        lines = [f'<Relationships xmlns="{ns}">']
        for i, (target, mode) in enumerate(targets):
            lines.append(f'<Relationship Id="rId{i}" Type="example:{i}" Target="{target}" TargetMode="{mode}"/>')
        return "".join(lines + ["</Relationships>"]).encode()

    def test_slx_relationships_preserve_ids_without_leaking_names(self):
        self.write_archive([
            ("_rels/.rels", self.rels(("simulink/blockdiagram.xml", "Internal"))),
            ("simulink/blockdiagram.xml", b"<root/>"),
            ("simulink/_rels/blockdiagram.xml.rels", self.rels(
                ("parts/My%20Subsystem.xml", "Internal"), ("../absent.xml", "Internal"),
                ("parts/duplicate.xml", "Internal"), ("https://private.example/path", "External"),
                ("../../outside.bin", "Internal"), ("..%2f..%2foutside", "Internal"))),
            ("simulink/parts/My Subsystem.xml", b"<model/>"),
            ("simulink/parts/duplicate.xml", b"<a/>"),
            ("simulink/parts/duplicate.xml", b"<b/>"),
            ("metadata/mwcorePropertiesReleaseInfo.xml", b"<r><release>R2024b</release></r>")])
        data = inventory(self.root, full=True)
        q = data["summary"]
        self.assertEqual(q["slx_releases"], {"R2024b": 1})
        self.assertEqual(q["unique_family_markers"], {".slx": 1})
        self.assertEqual(q["slx_relationships"],
                         {"resolved": 2, "missing": 1, "ambiguous": 1, "external": 1, "unsafe": 2})
        self.assertEqual(q["member_kinds_by_container"][".slx"][".rels"], 2)
        self.assertEqual(data["files"][0]["duplicate_member_names"], 1)
        m = data["members"]
        self.assertEqual(m[0]["relationships"][0]["source"], data["files"][0]["id"])
        self.assertEqual(m[0]["relationships"][0]["target"], m[1]["id"])
        self.assertEqual(m[2]["relationships"][0]["source"], m[1]["id"])
        self.assertEqual(m[2]["relationships"][0]["target"], m[3]["id"])
        self.assertEqual(m[4]["path_id"], m[5]["path_id"])
        self.assertNotEqual(m[4]["id"], m[5]["id"])
        for token in ("My Subsystem", "private.example", "outside.bin", "duplicate.xml"):
            self.assertNotIn(token, json.dumps(data))

    def test_slx_metadata_safety_and_independent_budget(self):
        self.write_archive([
            ("_rels/.rels", b'<!DOCTYPE a [<!ENTITY test "xx">]><r>&test;</r>'),
            ("simulink/_rels/broken.xml.rels", b"<unclosed>"),
            ("simulink/_rels/absent.xml.rels", self.rels(("ok.xml", "Internal")))])
        q = inventory(self.root)
        self.assertEqual(q["metadata_errors"], {"forbidden_xml_declaration": 1, "invalid_rel_xml": 1})
        self.assertEqual(q["slx_relationships"], {"orphan_source": 1})
        self.assertTrue(q["complete_member_hashes"])
        self.assertEqual(inventory(self.root, limits=Limits(metadata_bytes=1))["metadata_errors"],
                         {"metadata_not_read": 3})
        self.assertEqual(inventory(self.root, limits=Limits(total_relations=0))["metadata_errors"]
                         ["relationship_limit"], 1)

    def test_jar_links_are_indexed_without_code_execution(self):
        manifest = (b"Manifest-Version: 1.0\r\nMain-Class: tec.sub.\r\n Demo\r\n"
                    b"Class-Path: example.jar https://private.example/remote.jar\r\n\r\n")
        self.write_archive([("META-INF/MANIFEST.MF", manifest),
                            ("tec/sub/Demo.class", b"\xca\xfe\xba\xbe\x00\x00\x00\x34")], ".jar")
        data = inventory(self.root, full=True)
        m = data["members"]
        self.assertEqual(m[0]["manifest"]["main_class_id"], m[1]["id"])
        self.assertEqual(m[0]["manifest"]["dependency_count"], 2)
        self.assertEqual(m[1]["class_major"], 52)
        self.assertNotIn("private.example", json.dumps(data))
        self.assertNotIn("Demo.class", json.dumps(data))
        self.write_archive([("META-INF/MANIFEST.MF", manifest)], ".jar")
        self.assertEqual(inventory(self.root)["jar_entrypoints"], {"missing": 1})

    @unittest.skipUnless(hasattr(zipfile, "ZIP_ZSTANDARD"), "stdlib ZIP_ZSTANDARD requires Python 3.14+")
    def test_zstd_integrity_and_size_bound(self):
        path = self.root / "model.f3d"
        content = bytes(range(256)) * 12
        with zipfile.ZipFile(path, "w", compression=zipfile.ZIP_ZSTANDARD) as z:
            z.writestr("Manifest.dat", content)
        result = inventory(self.root, full=True)
        self.assertEqual(result["members"][0]["sha256"], hashlib.sha256(content).hexdigest())
        self.assertEqual(inventory(self.root, limits=Limits(member_bytes=32))["payload_status"],
                         {"payload_limit": 1})
        raw = bytearray(path.read_bytes())
        marker = raw.index(b"PK\x01\x02")
        raw[marker+16] ^= 1
        path.write_bytes(raw)
        self.assertEqual(inventory(self.root)["payload_status"], {"member_read_error": 1})


if __name__ == "__main__":
    unittest.main()
