"""Single-sheet synthetic KiCad controls; no source material from the TEC corpus.

The native lab currently flattens local/global labels on one sheet. These tests
measure pin connectivity, not a recoverable label namespace or sheet hierarchy.
The guard in kicad_probe rejects nested sheets before native import.
"""
import json
from pathlib import Path
import tempfile
import unittest

import kicad_check as kc


class ComparisonTests(unittest.TestCase):
    def test_incidence_independent_of_anonymous_net_spelling(self):
        a = {"R1.2": "S6L", "R2.1": "N1"}
        b = {"R1.2": "/S6L", "R2.1": "unconnected-(R2-Pad1)"}
        self.assertEqual(kc.groups(a), kc.groups(b))
        self.assertNotEqual(kc.groups(a), kc.groups(dict.fromkeys(a, "S6L")))

    def test_incomplete_or_duplicate_xml_is_never_a_match(self):
        for doc in (b"<export/>", b"<!DOCTYPE export><export/>",
                    b'<export><nets><net name="OUT"><node ref="R1" pin="1"/>'
                    b'<node ref="R1" pin="1"/></net></nets></export>'):
            with self.assertRaises(ValueError):
                kc.xml_observations(doc)


@unittest.skipUnless(kc.PROBE.is_file(), "build the standalone kicad_probe against labengine")
class NativeControls(unittest.TestCase):
    def test_flat_guard_does_not_follow_a_sheet_or_silently_flatten(self):
        for token, reason in ((b"sheet", "unsupported_hierarchy"),
                              (b"hierarchical_label", "unsupported_hierarchy"),
                              (b"bus", "unsupported_geometry"), (b"mirror", "unsupported_geometry")):
            raw = b'(kicad_sch ( ' + token + b' "control"))'
            reply = json.loads(kc.run([kc.PROBE, "inspect"], data=raw, expected=1))
            self.assertEqual(reply, {"diagnostic": reason})
        reply = kc.run([kc.PROBE, "inspect"], data=b'(' * 50, expected=1)
        self.assertEqual(json.loads(reply)["diagnostic"], "depth_limit")

    def test_positive_rotation_and_both_sub_grid_gaps(self):
        variants = kc.cases()
        def pins(name):
            row = json.loads(kc.run([kc.PROBE, "inspect"], data=variants[name]))
            return {c["id"]: c["pins"] for c in row["components"]}
        self.assertEqual(pins("original")["R2"], ["S6L", "0"])
        self.assertEqual(pins("reversed")["R2"], ["0", "S6L"])
        for name in ("renamed", "gap", "near_gap", "micro_gap"):
            p = pins(name)
            self.assertNotEqual(p["R1"][1], p["R2"][0], name)

    @unittest.skipUnless(kc.KICAD.is_file(), "KiCad CLI required")
    def test_vertical_gap_and_crossing_without_junction_against_kicad(self):
        base = kc.cases()["original"]
        crossing = b""" (wire (pts (xy 111.76 43.18) (xy 111.76 48.26))
            (stroke (width 0) (type default)) (uuid "2dc382a6-1459-488e-aae3-fc1b6a771e37"))
          (label "PSU_CH1_POS" (at 111.76 43.18 0)
            (effects (font (size 1.27 1.27)) (justify left bottom))
            (uuid "694f364c-256a-4f5d-9167-1d4cf992b5bb")) """
        controls = {"cross": base.replace(b'(label "S6L"', crossing + b'(label "S6L"', 1),
                    "vertical": base.replace(b'(xy 43.18 40.64)', b'(xy 43.18 40.6395)')}
        with tempfile.TemporaryDirectory() as folder:
            for name, data in controls.items():
                self.assertNotEqual(data, base)
                work = Path(folder)
                src = work / (name + ".kicad_sch")
                dest = work / (name + ".xml")
                src.write_bytes(data)
                kc.run([kc.KICAD, "sch", "export", "netlist", "--format", "kicadxml",
                        "-o", dest.name, src.name], cwd=work)
                _, xml = kc.xml_observations(dest.read_bytes())
                row = json.loads(kc.run([kc.PROBE, "inspect"], data=src.read_bytes()))
                native = {part["id"] + "." + str(i): net for part in row["components"]
                          for i, net in enumerate(part["pins"], 1)}
                self.assertEqual(kc.groups(xml), kc.groups(native), name)
                if name == "cross":
                    self.assertNotEqual(native["R1.1"], native["R1.2"])
                    self.assertEqual(len(kc.groups(xml)), 3)
                else:
                    self.assertTrue(xml["V1.1"].startswith("unconnected-"))
                    self.assertEqual(len(kc.groups(xml)), 4)
                self.assertEqual(src.read_bytes(), data)


if __name__ == "__main__":
    unittest.main()
