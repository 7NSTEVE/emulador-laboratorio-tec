"""Independent numeric and malformed-container checks, with no corpus dependency."""
import hashlib
import json
import math
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest
import zipfile

import geometry_projects as geo


SCENE = """<geogebra format="5.0" version="5.0.791.0"><construction>
<element type="numeric" label="a"><slider min="-2" max="2"/><value val="0.5"/>
  <animation playing="true" speed="1" type="0"/></element>
<expression label="A" exp="(a, 2*a)"/>
<element label="A" type="point"><coords x="0.5" y="1" z="1"/></element>
<command name="Vector"><input a0="A"/><output a0="u"/></command>
<element type="vector" label="u"><coords x="0.5" y="1" z="0"/></element>
<command name="Surface"><input a0="s" a1="t" a2="a*s + t" a3="s" a4="0" a5="1" a6="t"
  a7="0" a8="2"/><output a0="p"/></command><element type="surfacecartesian3d" label="p"/>
</construction></geogebra>"""


def fusion():
    def field(s, enc="ascii"):
        return struct.pack("<I", len(s)) + s.encode(enc)

    ident = field("12345678-1234-1234-1234-123456789abc", "utf-16le")
    design = field("FusionDesignSegmentType")
    base = "A/FusionDesignSegmentType4/"
    return {
        "Manifest.dat": field("3-2-0-0") + field("FusionDocType") + field(".f3d", "utf-16le") + ident,
        "A/Manifest.dat": field("FusionAssetName", "utf-16le") + ident + design,
        "A/Body.smb": b"ASM BinaryFile...",
        base + "MetaStream.dat": design,
        base + "BulkStream.dat": b"undecoded-payload",
    }


def mesh(quads):
    data = bytearray(80) + struct.pack("<I", 2 * len(quads))
    for a, b, c, d in quads:
        for u, v, w in ((a, b, c), (a, c, d)):
            data.extend(struct.pack("<12fH", 0, 0, 0, *u, *v, *w, 0))
    return bytes(data)


def cube():
    bottom = [(2, 3, 4), (12, 3, 4), (12, 13, 4), (2, 13, 4)]
    top = [(x, y, 14) for x, y, _ in bottom]
    return [bottom[::-1], top] + [(bottom[i-1], bottom[i], top[i], top[i-1]) for i in range(4)]


def plate(diameter):
    """Analytical 20x10x2 reference converted to facets, NOT read from Fusion."""
    inner, outer = [], []
    for start, end in zip([(-10,-5), (10,-5), (10,5), (-10,5)], [(10,-5), (10,5), (-10,5), (-10,-5)]):
        for j in range(64):
            x, y = (a + j * (b-a) / 64 for a, b in zip(start, end))
            r = diameter / (2 * math.hypot(x, y))
            outer.append((x, y, 0))
            inner.append((x*r, y*r, 0))

    def top(p):
        return (p[0], p[1], 2)

    faces = []
    for i in range(len(inner)):
        a, b, c, d = inner[i-1], outer[i-1], outer[i], inner[i]
        faces.extend([(d, c, b, a), (top(a), top(b), top(c), top(d)),
                      (b, c, top(c), top(b)), (d, a, top(a), top(d))])
    return mesh(faces)


class GeometryTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)

    def archive(self, name, members):
        path = self.root / name
        with zipfile.ZipFile(path, "w") as z:
            for key, data in members.items():
                z.writestr(key, data)
        return path

    def test_ggb_independent_parameter_trace_and_preservation(self):
        js = b"throw Error('never-run-sentinel')"
        path = self.archive("private-name.ggb", {"geogebra.xml": SCENE, "geogebra_javascript.js": js})
        original = path.read_bytes()
        report = geo.inspect(path)
        self.assertEqual(report["sha256"], hashlib.sha256(original).hexdigest())
        self.assertEqual(path.read_bytes(), original)
        self.assertEqual(report["members"][1]["sha256"], hashlib.sha256(js).hexdigest())
        self.assertNotIn("never-run-sentinel", json.dumps(report))
        m = report["model"]
        self.assertEqual(m["script_members_not_executed"], 1)
        self.assertEqual(m["states"], {"slider": 1, "matches_cache": 2, "surface_grid_only": 1})
        self.assertTrue(m["objects"][0]["animation"]["playing"])
        self.assertFalse(m["timing_emulated"])
        self.assertEqual(m["objects"][1]["depends_on"], [0])
        self.assertEqual(m["objects"][2]["depends_on"], [2])
        t, = m["traces"]
        self.assertTrue(t["reset_verified"])
        self.assertEqual(t["affected"], [2, 4, 6])
        expected = [-2, 0, 2] + [4 * n / 11 - 2 for n in range(1, 11)] + [.5]
        self.assertEqual(t["values"], expected)
        for i, a in enumerate(expected):
            self.assertEqual(t["coordinates"][i], {"2": [a, 2*a], "4": [a, 2*a]})
            self.assertEqual(t["surface_grids"][i]["6"]["grid"][-1], [1, 2, a+2])

    def test_ggb_cross_product_and_subscript(self):
        xml = """<geogebra format="5.0"><construction>
          <expression label="v_{1}" exp="(1, 0, 0)"/><element type="vector3d" label="v_{1}"/>
          <expression label="w" exp="(0, 1, 0)"/><element type="vector3d" label="w"/>
          <expression label="u" exp="v_{1} \u2297 w"/><element type="vector3d" label="u">
          <coords x="0" y="0" z="1" w="0"/></element></construction></geogebra>"""
        p = self.archive("three.ggb", {"geogebra.xml": xml})
        row = geo.inspect(p)["model"]["objects"][-1]
        self.assertEqual(row["coordinates"], [0, 0, 1])
        self.assertEqual(row["depends_on"], [1, 3])

    def test_ggb_rejects_dtd_and_duplicate_ids(self):
        for xml in ("<!DOCTYPE geogebra>" + SCENE, SCENE.replace('label="u"', 'label="A"')):
            with self.assertRaises(ValueError):
                geo.inspect(self.archive("bad.ggb", {"geogebra.xml": xml}))

    def test_unresolved_expression_never_falls_back_to_cache(self):
        for bad in ("u", "(a,a/0)", "(a,missing)", "(a,open(1))", "(a,2^999)"):
            xml = SCENE.replace("(a, 2*a)", bad)
            m = geo.inspect(self.archive("test.ggb", {"geogebra.xml": xml}))["model"]
            self.assertNotIn("matches_cache", m["states"])
            self.assertNotIn("4", m["traces"][0]["coordinates"][0])
            self.assertFalse(m["traces"][0]["reset_verified"])

    def test_fusion_asset_graph_and_missing_pair(self):
        members = fusion()
        path = self.archive("fixture.F3D", members)
        r = geo.inspect(path)
        self.assertFalse(r["native_writer"] or r["model"]["geometry_decoded"])
        self.assertEqual(r["model"]["unresolved"], 0)
        self.assertEqual([(e["source"], e["target"]) for e in r["model"]["relations"]],
                         [(0, 1), (1, 3), (3, 4)])
        self.assertTrue(r["model"]["brep_streams"][0]["asm_signature"])
        members.popitem()
        self.assertEqual(geo.inspect(self.archive("partial.f3d", members))["model"]["unresolved"], 1)

    def test_bad_paths_headers_duplicates_crc(self):
        for members in ({"../x": b"", **fusion()}, {**fusion(), "MANIFEST.DAT": b""},
                        {**fusion(), "Manifest.dat": b"\xff"*16}, {"x.dat": b"other"}):
            with self.assertRaises(ValueError):
                geo.inspect(self.archive("bad.f3d", members))
        p = self.archive("bad.f3d", fusion())
        p.write_bytes(p.read_bytes().replace(b"undecoded-payload", b"undeCoded-payload"))
        with self.assertRaises(ValueError):
            geo.inspect(p)

    def test_closed_open_nonmanifold_and_reversed_cube(self):
        p = self.root / "cube.stl"
        faces = cube()
        p.write_bytes(mesh(faces))
        m = geo.inspect(p)["model"]
        self.assertEqual(m["area"], 600)
        self.assertEqual(m["algebraic_volume"], 1000)
        self.assertEqual(m["units"], "unspecified")
        for changed, why in ((faces[:-1], "boundary_edges"), (faces + [faces[-1]], "nonmanifold_edges"),
                             (faces[:-1] + [faces[-1][::-1]], "inconsistent_edges")):
            p.write_bytes(mesh(changed))
            m = geo.inspect(p)["model"]
            self.assertGreater(m[why], 0)
            self.assertIsNone(m["algebraic_volume"])

    def test_stl_cli_edit_reopen_cube_and_identity_roundtrip(self):
        src, dst = self.root / "cube.stl", self.root / "scaled.stl"
        report = self.root / "edit.json"
        raw = bytearray(mesh(cube()))
        raw[:80] = bytes(range(80))
        for i in range(12):
            struct.pack_into("<H", raw, 132 + 50*i, 32768 + i)
        src.write_bytes(raw)
        cmd = [sys.executable, "-B", geo.__file__, str(src), "--export-stl", str(dst),
               "--output", str(report), "--source-unit", "mm", "--target-unit", "mm",
               "--scale", "2", "1", "3"]
        proc = subprocess.run(cmd, capture_output=True, timeout=10)
        self.assertEqual(proc.returncode, 0, proc.stderr)
        r = json.loads(report.read_text(encoding="utf8"))
        self.assertTrue(r["reimport_verified"])
        self.assertEqual(r["before"]["incidence_sha256"], r["after"]["incidence_sha256"])
        self.assertEqual(r["before"]["algebraic_volume"], 1000)
        expected = geo.inspect(dst)["model"]
        self.assertEqual(expected["area"], 2200)
        self.assertEqual(expected["bounds"], [[4, 24], [3, 13], [12, 42]])
        self.assertEqual(expected["algebraic_volume"], 6000)
        self.assertEqual(src.read_bytes(), raw)
        self.assertEqual(dst.read_bytes()[:84], raw[:84])
        self.assertEqual(dst.read_bytes()[132::50], raw[132::50])
        self.assertEqual(dst.read_bytes()[133::50], raw[133::50])
        identity = self.root / "identity.stl"
        geo.transform_stl(src, identity, source_unit="mm", target_unit="mm", scale=(1, 1, 1))
        self.assertEqual(identity.read_bytes(), raw)
        denied = subprocess.run(cmd[:7], capture_output=True, timeout=10)
        self.assertNotEqual(denied.returncode, 0)

    def test_stl_unit_change_and_anisotropic_normal(self):
        src, dst = self.root / "input.stl", self.root / "output.stl"
        src.write_bytes(mesh(cube()))
        r = geo.transform_stl(src, dst, source_unit="cm", target_unit="mm", scale=(1, 1, 1))
        self.assertEqual(r["after"]["algebraic_volume"], 1000000)
        self.assertFalse(r["units_embedded"])
        # Plane x + y + z = 1 has normal (1,1,1), proportional to (1,2,2)
        # after scaling x by two. Its open boundary makes volume meaningless.
        tri = struct.pack("<I12fH", 1, 1,1,1, 1,0,0, 0,1,0, 0,0,1, 0)
        result, check = geo._edit_stl(bytes(80)+tri, "mm", "mm", [2, 1, 1])
        for actual, wanted in zip(struct.unpack_from("<3f", result, 84), (1/3, 2/3, 2/3)):
            self.assertAlmostEqual(actual, wanted)
        self.assertFalse(check["volume_checked"])
        self.assertIsNone(check["after"]["algebraic_volume"])

    def test_stl_nonmanifold_keeps_connectivity_without_volume(self):
        faces = cube()
        src = self.root / "not-closed.stl"
        src.write_bytes(mesh(faces + [faces[-1]]))
        r = geo.transform_stl(src, self.root / "result.stl", source_unit="mm",
                              target_unit="mm", scale=(2, 1, 1))
        self.assertEqual(r["after"]["boundary_edges"], 0)
        self.assertGreater(r["after"]["nonmanifold_edges"], 0)
        self.assertTrue(r["topology_preserved"])
        self.assertFalse(r["volume_checked"])
        self.assertFalse(r["physical_volume_certified"])
        self.assertIsNone(r["after"]["algebraic_volume"])

    def test_stl_invalid_params_collision_and_no_overwrite(self):
        src, dst = self.root / "input.stl", self.root / "output.stl"
        original = mesh(cube())
        src.write_bytes(original)
        for unit, factor in (("mm", 0), ("cm", -2), ("mm", math.inf), ("mm", math.nan),
                             ("mm", 1e-80), ("unspecified", 1)):
            with self.assertRaises(ValueError):
                geo.transform_stl(src, dst, source_unit=unit, target_unit="mm", scale=(factor, 1, 1))
            self.assertFalse(dst.exists())
        with self.assertRaises(ValueError):
            geo.transform_stl(src, src, source_unit="mm", target_unit="mm", scale=(1, 2, 3))
        dst.write_bytes(b"keep")
        with self.assertRaises(FileExistsError):
            geo.transform_stl(src, dst, source_unit="mm", target_unit="mm", scale=(1, 2, 3))
        self.assertEqual(dst.read_bytes(), b"keep")
        self.assertEqual(src.read_bytes(), original)

    def test_reference_plate_bore_4_to_6(self):
        p = self.root / "plate.stl"
        for d in (4, 6):
            p.write_bytes(plate(d))
            m = geo.inspect(p)["model"]
            expected = 400 - math.pi * d*d / 2
            self.assertEqual(m["bounds"], [[-10, 10], [-5, 5], [0, 2]])
            self.assertTrue(math.isclose(m["algebraic_volume"], expected, rel_tol=.001))

    def test_reject_nonfinite_or_truncated_mesh(self):
        p = self.root / "input.stl"
        raw = mesh(cube())
        for invalid in [raw[:-1], raw[:84]+struct.pack("<f", math.inf)+raw[88:]]:
            p.write_bytes(invalid)
            with self.assertRaises(ValueError):
                geo.inspect(p)

    def test_repeatability_cli_and_exclusive_output(self):
        self.archive("private-name.ggb", {"geogebra.xml": SCENE})
        self.archive("private-name.f3d", fusion())
        (self.root / "private-name.stl").write_bytes(mesh(cube()))
        output = self.root / "output.json"
        command = [sys.executable, "-B", geo.__file__, str(self.root), "--output", str(output)]
        run = subprocess.run(command, capture_output=True, timeout=10)
        self.assertEqual(run.returncode, 0, run.stderr)
        data = output.read_text(encoding="utf8")
        self.assertNotIn("private-name", data)
        self.assertEqual(geo.corpus(self.root), json.loads(data))
        self.assertNotEqual(subprocess.run(command, capture_output=True, timeout=10).returncode, 0)
        self.assertEqual(data, output.read_text(encoding="utf8"))


if __name__ == "__main__":
    unittest.main()
