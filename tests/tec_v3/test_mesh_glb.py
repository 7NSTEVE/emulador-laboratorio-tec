"""GLB surface exchange from the synthetic prism and static GGB fixtures."""
import json
from pathlib import Path
import struct
import tempfile
import unittest

import mesh_glb
from test_ggb_edit import XML, fixture
from test_obj_stl import PRISM, encode


class GlbTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)

    def test_common_closed_mesh_obj_and_stl(self):
        reports = []
        for data, ext, unit in [(PRISM, "obj", "cm"), (encode(PRISM)[0], "stl", "mm")]:
            source, out = self.root/("prism."+ext), self.root/(ext+".glb")
            source.write_bytes(data)
            r = mesh_glb.export_glb(source, out, source_unit=unit, source_up="Z")
            self.assertTrue(r["index_stream_equal"] and r["reimport_verified"])
            self.assertEqual(r["axis_mapping"], ["+x", "+z", "-y"])
            metrics = mesh_glb.inspect_glb(out)
            self.assertEqual(r["after"], metrics)
            self.assertEqual((metrics["vertices"], metrics["triangles"]), (6, 8))
            self.assertEqual(metrics["incidence_sha256"], r["before"]["incidence_sha256"])
            self.assertAlmostEqual(metrics["algebraic_volume"], 12e-6, delta=1e-11)
            self.assertAlmostEqual(metrics["area"], .0036, delta=1e-9)
            self.assertTrue(metrics["closed_oriented_edges"])
            self.assertLess(r["max_position_error_m"], 1e-8)
            self.assertEqual(source.read_bytes(), data)
            reports.append(metrics)
        self.assertEqual(reports[0]["incidence_sha256"], reports[1]["incidence_sha256"])
        self.assertEqual(reports[0]["bounds"], reports[1]["bounds"])

    def test_ggb_sampled_plane_is_not_a_solid(self):
        source, out = self.root/"plane.ggb", self.root/"plane.glb"
        source.write_bytes(fixture())
        r = mesh_glb.export_glb(source, out, source_unit="m", source_up="Z", surface_id=6)
        self.assertEqual(r["script_members_not_executed"], 1)
        self.assertFalse(r["continuous_surface"] or r["animation_exported"])
        self.assertEqual(r["after"]["bounds"], [[0, 1], [0, 2.5], [-2, 0]])
        self.assertEqual(r["after"]["area"], 3)
        self.assertEqual(r["after"]["boundary_edges"], 8)
        self.assertIsNone(r["after"]["algebraic_volume"])
        self.assertNotIn(b"javascript", out.read_bytes())

    def test_refuse_nonplanar_collapsed_or_missing_grid(self):
        source, out = self.root/"bad.ggb", self.root/"bad.glb"
        for xml, index in [(XML.replace("a*s + t", "s*t"), 6),
                           (XML.replace('a0="s" a1="t" a2="a*s + t"', 'a0="0" a1="t" a2="t"'), 6),
                           (XML, 4), (XML, None)]:
            with self.subTest(index=index), self.assertRaises(ValueError):
                source.write_bytes(fixture(xml))
                mesh_glb.export_glb(source, out, source_unit="cm", source_up="Z", surface_id=index)
            self.assertFalse(out.exists())

    def test_y_up_and_declared_units(self):
        src, dst = self.root/"source.obj", self.root/"target.glb"
        src.write_bytes(PRISM)
        report = mesh_glb.export_glb(src, dst, source_unit="cm", source_up="Y")
        self.assertEqual(report["axis_mapping"], ["+x", "+y", "+z"])
        self.assertAlmostEqual(report["after"]["bounds"][1][1], .04)
        old = dst.read_bytes()
        with self.assertRaises(FileExistsError):
            mesh_glb.export_glb(src, dst, source_unit="cm", source_up="Y")
        self.assertEqual(old, dst.read_bytes())
        for unit, up in (("m", "Z"), ("auto", "Z"), ("cm", "X")):
            with self.assertRaises(ValueError):
                mesh_glb.export_glb(src, self.root/"bad.glb", source_unit=unit, source_up=up)

    def test_chunk_metadata_and_index_validation(self):
        source, out = self.root/"source.obj", self.root/"mesh.glb"
        source.write_bytes(PRISM)
        mesh_glb.export_glb(source, out, source_unit="cm", source_up="Z")
        raw = out.read_bytes()
        magic, version, total, size, tag = struct.unpack_from("<4sIII4s", raw)
        self.assertEqual((magic, version, total, tag), (b"glTF", 2, len(raw), b"JSON"))
        self.assertEqual(size % 4, 0)
        header = json.loads(raw[20:20+size])
        self.assertEqual(header["accessors"][0]["componentType"], 5126)
        self.assertEqual(header["accessors"][1]["componentType"], 5125)
        self.assertEqual(struct.unpack_from("<I4s", raw, 20+size), (168, b"BIN\0"))
        self.assertNotIn("uri", header["buffers"][0])
        nan = raw[:28+size] + struct.pack("<f", float("nan")) + raw[32+size:]
        for bad in (raw[:-1], raw.replace(b"glTF", b"junk"), raw[:-4]+struct.pack("<I", 6),
                    raw.replace(b'"mode":4', b'"mode":5'), nan, raw.replace(b"BIN\0", b"TEXT")):
            with self.assertRaises(ValueError):
                mesh_glb._unpack(bad)


if __name__ == "__main__":
    unittest.main()
