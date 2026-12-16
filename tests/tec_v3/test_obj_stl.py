"""Triangular prism: 3-4-5 cm base, 2 cm height, V=12 cm^3, A=36 cm^2."""
import json
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest

import obj_stl


PRISM = b"""# units: cm
v 0 0 0
v 3 0 0
v 0 4 0
v 0 0 2
v 3 0 2
v 0 4 2
f 1 3 2
f 4 5 6
f 1 2 5
f 1 5 4
f 2 3 6
f 2 6 5
f 3 1 4
f -4 -3 -1
"""


def encode(obj):
    return obj_stl.convert_bytes(obj, ".obj", "cm", "mm")


class ObjStlTests(unittest.TestCase):
    def test_prism_roundtrip_cli(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            src, mid, end = (root / s for s in ("input.obj", "binary.stl", "returned.obj"))
            src.write_bytes(PRISM)
            reports = []
            for a, b, unit, target in [(src, mid, "cm", "mm"), (mid, end, "mm", "cm")]:
                report = b.with_suffix(".json")
                cmd = [sys.executable, "-B", obj_stl.__file__, str(a), str(b),
                       "--source-unit", unit, "--target-unit", target, "--output", str(report)]
                run = subprocess.run(cmd, capture_output=True, timeout=20)
                self.assertEqual(run.returncode, 0, run.stderr)
                reports.append(json.loads(report.read_bytes()))
            first, second = reports
            self.assertEqual(first["after"], second["before"])
            self.assertEqual(first["before"], second["after"])
            self.assertEqual(first["after"]["area"], 3600)
            self.assertEqual(first["after"]["algebraic_volume"], 12000)
            self.assertEqual(first["after"]["bounds"], [[0, 30], [0, 40], [0, 20]])
            self.assertEqual(first["before"]["area"], 36)
            self.assertEqual(second["after"]["algebraic_volume"], 12)
            self.assertEqual(first["before"]["incidence_sha256"], second["after"]["incidence_sha256"])
            self.assertEqual(first["before"]["triangles"], 8)
            self.assertEqual(first["before"]["vertices"], 6)
            self.assertTrue(all(r["reimport_verified"] for r in reports))
            self.assertEqual(src.read_bytes(), PRISM)
            self.assertTrue(end.read_bytes().startswith(b"# units: cm\n"))
            self.assertEqual(encode(end.read_bytes())[0], mid.read_bytes())
            with self.assertRaises(FileExistsError):
                obj_stl.convert(src, mid, source_unit="cm", target_unit="mm")

    def test_rejects_nonplanar_quad_and_unknown_directives(self):
        for unsupported in (b"f 1 2 3 4", b"f 1 2 3 4 5", b"f 1/1 2/2 3/3", b"f 1//2 2//3 3//4",
                            b"vn 0 1 0", b"vt 0 0", b"mtllib sample.mtl", b"call external.obj",
                            b"usemtl steel", b"o object", b"g group", b"f 1 2 3\\"):
            with self.subTest(unsupported=unsupported), self.assertRaises(ValueError):
                encode(PRISM + unsupported)

    def test_bad_indices_and_lossy_topology_rejected(self):
        for extra in (b"f 0 1 2", b"f 1 2 7", b"f -7 1 2", b"f 1 1 2", b"f 1 2 3",
                      b"v 1 1 1", b"v 0 0 0", b"v NaN 0 1", b"v 0 1 1e500"):
            with self.subTest(extra=extra), self.assertRaises(ValueError):
                encode(PRISM + extra)
        # Distinct double-precision positions would collide after float32 conversion.
        with self.assertRaises(ValueError):
            encode(b"v 1 0 0\nv 1.000000001 0 0\nv 0 2 0\nf 1 2 3")
        with self.assertRaises(ValueError):
            encode(PRISM.replace(b"units: cm", b"units: in"))
        with self.assertRaises(ValueError):
            obj_stl.convert_bytes(PRISM, ".obj", "unspecified", "mm")

    def test_open_winding_and_nonmanifold_have_no_volume(self):
        for raw, metric in [(PRISM.split(b"f -4")[0], "boundary_edges"),
                            (PRISM.replace(b"f 1 3 2", b"f 1 2 3"), "inconsistent_edges"),
                            (PRISM + b"f 1 2 6", "nonmanifold_edges")]:
            with self.subTest(metric=metric):
                data, r = encode(raw)
                self.assertGreater(r[metric], 0)
                self.assertIsNone(r["before"]["algebraic_volume"])
                self.assertIsNone(r["after"]["algebraic_volume"])
                obj, back = obj_stl.convert_bytes(data, ".stl", "mm", "cm")
                self.assertGreater(back[metric], 0)
                self.assertIsNone(back["after"]["algebraic_volume"])

    def test_binary_normal_attribute_and_truncation(self):
        raw, report = encode(PRISM)
        self.assertEqual(report["reversed_stl_normals"], 0)
        self.assertEqual(struct.unpack_from("<3f", raw, 84), (0, 0, -1))
        normal = struct.unpack_from("<3f", raw, 84+4*50)
        for observed, expected in zip(normal, (.8, .6, 0)):
            self.assertAlmostEqual(observed, expected)
        for bad in (raw[:-1], raw+b"x", raw[:132]+b"\x01"+raw[133:]):
            with self.assertRaises(ValueError):
                obj_stl.convert_bytes(bad, ".stl", "mm", "cm")


if __name__ == "__main__":
    unittest.main()
