"""Exercise the bounded GeoGebra 5.0 slider editor without launching GeoGebra."""
import io
import json
import math
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
import xml.etree.ElementTree as ET
import zipfile

import ggb_edit
from geometry_projects import inspect
from test_geometry_projects import SCENE


class Stream(io.BytesIO):
    """Force ZIP data descriptors just as a streaming producer would."""

    def seek(self, *args):
        raise io.UnsupportedOperation()


XML = SCENE.replace(
    "<construction>", """<construction><!-- ignored <value val="0.5"/> -->"""
).replace(
    "</construction>", """<expression label="B" exp="(4, 5)"/>
    <element label="B" type="point"><coords x="4" y="5" z="1"/></element></construction>"""
)


def fixture(xml=XML, method=zipfile.ZIP_DEFLATED, streaming=True):
    stream = Stream() if streaming else io.BytesIO()
    with zipfile.ZipFile(stream, "w") as z:
        z.comment = b"retain archive comment"
        for name, body in [
            ("geogebra_javascript.js", b"// fixture: retained, never evaluated\n"),
            ("geogebra.xml", xml),
            ("assets/opaque.bin", bytes(range(128))),
        ]:
            record = zipfile.ZipInfo(name, (2025, 1, 1, 0, 0, 0))
            record.create_system = 0
            record.comment = b"unchanged"
            z.writestr(record, body, compress_type=method)
    return stream.getvalue()


class GgbEditTests(unittest.TestCase):
    def test_stored_deflated_and_streaming_records_byte_identical(self):
        for codec in (zipfile.ZIP_STORED, zipfile.ZIP_DEFLATED):
            for streaming in (False, True):
                with self.subTest(codec=codec, streaming=streaming):
                    raw = fixture(method=codec, streaming=streaming)
                    edited, report = ggb_edit.edit_bytes(raw, 0, 1.25)
                    self.assertNotEqual(edited, raw)
                    self.assertEqual(report["script_members_not_executed"], 1)
                    self.assertEqual(report["states"]["matches_cache"], 3)
                    self.assertTrue(report["untouched_local_records_byte_equal"])
                    self.assertFalse(report["parity_tested"])
                    self.assertNotIn("never evaluated", json.dumps(report))
                    with zipfile.ZipFile(io.BytesIO(raw)) as src, zipfile.ZipFile(io.BytesIO(edited)) as dst:
                        self.assertIsNone(dst.testzip())
                        self.assertEqual(src.namelist(), dst.namelist())
                        self.assertEqual(src.comment, dst.comment)
                        for a, b in zip(src.infolist(), dst.infolist()):
                            self.assertEqual(a.comment, b.comment)
                            if a.filename != "geogebra.xml":
                                self.assertEqual(src.read(a), dst.read(b))
                                self.assertEqual(raw[a.header_offset:a._end_offset],
                                                 edited[b.header_offset:b._end_offset])
                        expected = XML.replace('<value val="0.5"/>\n', '<value val="1.25"/>\n')
                        expected = expected.replace('x="0.5" y="1"', 'x="1.25" y="2.5"')
                        self.assertEqual(dst.read("geogebra.xml"), expected.encode())

    def test_only_dependent_objects_move(self):
        edited, r = ggb_edit.edit_bytes(fixture(), 0, -1.5)
        self.assertEqual(r["edit"]["affected_coordinates"], [
            {"id": 2, "before": [.5, 1], "after": [-1.5, -3]},
            {"id": 4, "before": [.5, 1], "after": [-1.5, -3]},
        ])
        self.assertEqual(r["edit"]["changed_surface_grids"], [6])
        with zipfile.ZipFile(io.BytesIO(edited)) as z:
            by_id = {e.get("label"): e for e in ET.fromstring(z.read("geogebra.xml")).iter("element")}
            self.assertEqual(by_id["a"].find("value").get("val"), "-1.5")
            for key, expected in [("A", (-1.5, -3)), ("u", (-1.5, -3)), ("B", (4, 5))]:
                self.assertEqual(tuple(float(by_id[key].find("coords").get(i)) for i in "xy"), expected)

    def test_rejects_unknown_scene_stale_or_invalid_dependency(self):
        for xml in (XML.replace('y="1" z="1"', 'y="2" z="1"'),
                    XML.replace("<slider", "<ggbscript/><slider"),
                    XML.replace("<slider", '<slider min="0" max="1"/><slider'),
                    XML.replace("<construction>", '<construction><expression label="a" exp="0.5"/>'),
                    XML.replace("(a, 2*a)", "(a, 1/(2*a))"),
                    XML.replace('format="5.0"', 'format="99.1"')):
            with self.assertRaises(ValueError):
                ggb_edit.edit_bytes(fixture(xml), 0, 0)

    def test_rejects_range_bad_id_noop_and_output_collision(self):
        for idx, value in [(4, 1), (0, .5), (0, -2.1), (0, math.nan), (0, math.inf)]:
            with self.assertRaises(ValueError):
                ggb_edit.edit_bytes(fixture(), idx, value)
        with tempfile.TemporaryDirectory() as folder:
            src, dst = Path(folder)/"a.ggb", Path(folder)/"b.ggb"
            src.write_bytes(fixture())
            dst.write_bytes(b"keep")
            with self.assertRaises(FileExistsError):
                ggb_edit.export_slider(src, dst, 0, 1)
            with self.assertRaises(ValueError):
                ggb_edit.export_slider(src, src, 0, 1)
            self.assertEqual(src.read_bytes(), fixture())
            self.assertEqual(dst.read_bytes(), b"keep")

    def test_cli_reopen_and_graph_reset(self):
        with tempfile.TemporaryDirectory() as folder:
            src, dst, out = (Path(folder)/name for name in ("old.ggb", "new.ggb", "report.json"))
            src.write_bytes(fixture())
            cmd = [sys.executable, "-B", ggb_edit.__file__, str(src), "--export-ggb", str(dst),
                   "--value", "1.25", "--slider-id", "0", "--output", str(out)]
            p = subprocess.run(cmd, capture_output=True, timeout=25)
            self.assertEqual(p.returncode, 0, p.stderr)
            report = json.loads(out.read_bytes())
            self.assertTrue(report["reopened_from_disk"])
            self.assertEqual(report["source_sha256"], inspect(src)["sha256"])
            model = inspect(dst)["model"]
            self.assertEqual(model["objects"][0]["slider"]["current"], 1.25)
            trace = model["traces"][0]
            self.assertTrue(trace["reset_verified"])
            self.assertEqual(trace["coordinates"][-1]["2"], [1.25, 2.5])
            self.assertEqual(trace["surface_grids"][-1]["6"]["grid"][-1], [1, 2, 3.25])


if __name__ == "__main__":
    unittest.main()
