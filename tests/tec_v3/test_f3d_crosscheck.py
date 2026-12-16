"""F3D graph comparisons on synthetic packages; native build not required here."""
import hashlib
import io
import json
from pathlib import Path
import struct
import tempfile
import unittest
from unittest.mock import patch
import zipfile
import zlib

import f3d_crosscheck as check
from test_geometry_projects import fusion


GUID = "11111111-2222-3333-4444-555555555555"
BODY = "BREP." + GUID + ".smb"
MATERIAL = "ProteinAsset." + GUID + ".protein"


def archive(members):
    out = io.BytesIO()
    with zipfile.ZipFile(out, "w") as z:
        for name, data in members.items():
            z.writestr(name, data)
    return out.getvalue()


def package():
    return archive({
        "cnx.xml": '<root version="1"><group><link name="Assets"/></group></root>',
        "Assets/cnx.xml": '<root version="1"><group><link><uri name="name">Part.bin</uri></link></group></root>',
        "Assets/Part.bin": b"opaque payload",
    })


def field(name):
    return struct.pack("<I", len(name)) + name.encode("utf-16le")


def fixture():
    members = fusion()
    members["A/Breps/" + BODY] = members.pop("A/Body.smb")
    members["A/Materials/" + MATERIAL] = package()
    members["A/FusionDesignSegmentType4/BulkStream.dat"] = field(BODY) + field(MATERIAL)
    return members


def native_report(path, entries):
    body = [e.filename for e in entries if e.filename.endswith(".smb")]
    return {
        "ok": True, "detectedFormat": "fusion360_f3d", "formatVersion": "3-2-0-0",
        "rootSizeBytes": path.stat().st_size, "rootSha256": hashlib.sha256(path.read_bytes()).hexdigest(),
        "entries": [{"path": e.filename, "sizeBytes": e.file_size, "compressedBytes": e.compress_size,
                     "compressionMethod": e.compress_type} for e in entries],
        "unsupportedElements": [{"sourceType": "autodesk_asm_brep", "sourceId": name} for name in body],
        "metadata": {"doc_type": "FusionDocType", "brep_count": str(len(body)),
                     "material_count": "1", "mesh_stream_count": "0"},
        "compatibility": {"levels": [True, True, False, False, False, False, True, True, False]},
        "dependencies": [], "elements": [],
    }


class FusionCrosscheckTests(unittest.TestCase):
    def report(self, members, native=native_report):
        with tempfile.TemporaryDirectory() as folder:
            src = Path(folder) / "private.f3d"
            original = archive(members)
            src.write_bytes(original)
            with patch.object(check, "_native", native):
                report = check.audit(Path(folder))
            self.assertEqual(src.read_bytes(), original)
            return report

    def test_blob_and_nested_assets_not_bodies(self):
        result = self.report(fixture())
        s = result["summary"]
        self.assertEqual(s["native_checks"], 9)
        self.assertEqual(s["native_mismatches"], 0)
        self.assertEqual((s["manifest_links"], s["design_links"], s["material_links"]), (3, 2, 2))
        self.assertEqual(s["unresolved_links"], 0)
        self.assertEqual(s["nested_protein_files"], 3)
        p = result["projects"][0]
        self.assertEqual([e["offset"] for e in p["design_blob_links"]], [0, len(field(BODY))])
        self.assertFalse(p["native_cad_roundtrip_verified"] or p["geometry_decoded"])
        self.assertIsNone(p["body_count"])
        for token in (GUID, "private.f3d", "opaque payload", "Assets/Part.bin"):
            self.assertNotIn(token, json.dumps(result))

    def test_missing_ambiguous_and_spurious_references(self):
        missing = fixture()
        del missing["A/Breps/" + BODY]
        result = self.report(missing)
        self.assertEqual(result["summary"]["unresolved_links"], 1)
        self.assertEqual(result["projects"][0]["design_blob_links"][0]["status"], "missing")
        duplicate = fixture()
        duplicate["A/Other/" + BODY] = b"ASM BinaryFile"
        result = self.report(duplicate)
        self.assertEqual(result["projects"][0]["design_blob_links"][0]["status"], "ambiguous")
        # An embedded basename without an exact UTF-16 length prefix is not a relationship.
        fake = fixture()
        fake["A/FusionDesignSegmentType4/BulkStream.dat"] = b"junk" + BODY.encode("utf-16le")
        result = self.report(fake)
        self.assertEqual((result["summary"]["design_links"], result["summary"]["unlinked_blobs"]), (0, 2))

    def test_native_mismatch_cannot_be_hidden_by_equal_entry_counts(self):
        def incorrect(path, entries):
            doc = native_report(path, entries)
            doc["entries"][1]["sizeBytes"] += 1
            doc["rootSha256"] = "0" * 64
            return doc
        result = self.report(fixture(), incorrect)
        self.assertEqual(result["summary"]["native_mismatches"], 2)
        self.assertEqual(result["projects"][0]["comparison"]["mismatched_ordinals"], [1])

    def test_cnx_does_not_resolve_external_paths_or_entities(self):
        for part, status in (("../Secret", "unsupported"), ("https://example.com", "unsupported"),
                             ("absent.bin", "missing")):
            xml = f'<root version="1"><group><link><uri name="name">{part}</uri></link></group></root>'
            edge, = check._connections({"cnx.xml": (0, xml.encode())})
            self.assertEqual(edge["status"], status)
            self.assertIsNone(edge["target"])
        with self.assertRaises(ValueError):
            check._connections({"cnx.xml": (0, b'<!DOCTYPE root><root version="1"/>')})

    def test_preview_header_crc_and_dimensions(self):
        ihdr = b"IHDR" + struct.pack(">IIBBBBB", 256, 128, 8, 2, 0, 0, 0)
        prefix = b"\x89PNG\r\n\x1a\n\x00\x00\x00\r" + ihdr
        self.assertEqual(check._png_size(prefix + struct.pack(">I", zlib.crc32(ihdr))), "256x128")
        with self.assertRaises(ValueError):
            check._png_size(prefix + bytes(4))


if __name__ == "__main__":
    unittest.main()
