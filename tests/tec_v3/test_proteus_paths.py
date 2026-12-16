"""Path audit invariants independent of any institutional files."""
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest

import circuit_interchange as ci
import proteus_paths as paths
import proteus_sequential as ps
from test_proteus_sequential import project, source
from test_proteus_v3 import archive, fixture


class PathAuditTest(unittest.TestCase):
    def test_reverse_joins_and_open_controls(self):
        overlay = project("floating")
        original = ci.encoded(overlay)
        audit = paths.describe(overlay)
        self.assertEqual(audit["missing_controls"], ["21.R", "21.S"])
        self.assertEqual(audit["paths"]["21"]["D"][0]["driver"], "14.Q0")
        self.assertEqual(audit["paths"]["21"]["CLK"][0]["driver"], "11.Q0")
        self.assertEqual(audit["paths"]["21"]["R"][0]["status"], "no_wire_pointer")
        self.assertEqual(audit["and_cuts"], [])
        self.assertEqual(audit["reset_checks"], [])
        self.assertEqual(ci.encoded(overlay), original)

    def test_wrong_terminal_in_same_net_is_not_accepted(self):
        overlay = project("toggle")
        graph = overlay["projection"]
        ds = graph["sections"]["dsn"]
        net = graph["pin_map"]["21"]["nets"]["D"]
        original = ds["instances"]["21"]["pin_wires"][0]
        alternate = next(w for w in ds["explicit_groups"][net]["wires"] if w != original)
        ds["instances"]["21"]["pin_wires"][0] = alternate
        with self.assertRaisesRegex(ValueError, "wire pointer mismatch"):
            paths.describe(overlay)

    def test_unmerged_labels_do_not_invent_a_clock(self):
        nets = {"n1": {"outputs": [], "unknown": [], "same_label_unmerged": ["n2"]},
                "n2": {"outputs": ["7.Q0"], "unknown": [], "same_label_unmerged": ["n1"]}}
        pins = {"2.CLK": {"net": "n1"}}
        edge = paths._fanin("2.CLK", {}, pins, nets)[0]
        self.assertEqual(edge["status"], "no_explicit_driver")
        self.assertEqual(edge["unmerged_matching_outputs"], ["7.Q0"])
        self.assertNotIn("driver", edge)

    def test_unknown_and_duplicate_drivers_do_not_authorize_a_cut(self):
        net = {"outputs": ["7.Q0", "6.Q0"], "unknown": [], "same_label_unmerged": []}
        pins = {"2.CLK": {"net": "n1"}}
        for status in ("multiple_drivers", "unknown_direction"):
            if status == "unknown_direction":
                net["outputs"].remove("6.Q0")
                net["unknown"].append("6.Q0")
            edge = paths._fanin("2.CLK", {}, pins, {"n1": net})[0]
            self.assertEqual(edge["status"], status)
            self.assertNotIn("driver", edge)

    def test_ternary_and_cut_and_rejection_of_wrong_pads(self):
        devices = {"30": {"scope": "state", "pads_verified": True},
                   "31": {"scope": "state", "pads_verified": True},
                   "80": {"model": "74LS08", "inputs": ["A", "B"], "scope": "gate", "pads_verified": True}}
        pins = {"30.D": {"net": "c"}, "80.A": {"net": "a"}, "80.B": {"net": "b"}}
        nets = {n: {"outputs": [driver], "unknown": []}
                for n, driver in [("a", "30.Q"), ("b", "31.$Q$"), ("c", "80.Y")]}
        pin_map = {"80": {"model": "74LS08", "nets": {"A": "a", "B": "b", "Y": "c"}}}
        edges = paths._fanin("30.D", devices, pins, nets)
        cut = paths._check_and_cut(edges, devices, pin_map)
        self.assertEqual(cut["inputs"], ["30.Q", "31.$Q$"])
        self.assertEqual([x["result"] for x in cut["rows"]], [0, 0, 0, 0, 1, "X", 0, "X", "X"])
        devices["80"]["pads_verified"] = False
        self.assertIsNone(paths._check_and_cut(edges, devices, pin_map))

    def test_reset_uncertainty_requires_an_explicit_clock(self):
        # If R is uncertain after reset and CLK is known low, all possible
        # outcomes retain 01. With unknown CLK and D a capture is also possible.
        for clock, expected in [(0, (0, 1)), ("X", ("X", "X"))]:
            with self.subTest(clock=clock):
                now = {"D": "X", "CLK": clock, "S": 0, "R": "X"}
                self.assertEqual(ps._step((0, 1), "X", now), expected)

    def test_deduplicate_by_content_not_by_name_and_count_failures(self):
        with TemporaryDirectory() as directory:
            root = Path(directory)
            data = source("direct")
            for name in ("A.pdsprj", "B.PDSPRJ"):
                (root / name).write_bytes(data)
            (root / "broken.pdsprj").write_bytes(archive(fixture(dangling=True)))
            report = paths.audit(root)
            self.assertEqual(report["totals"]["files"], 3)
            self.assertEqual(report["totals"]["unique"], 1)
            self.assertEqual(report["totals"]["failed"], 1)
            self.assertEqual(list(report["projects"]), [ci.digest(data)])
            self.assertNotIn(b"broken.pdsprj", ci.encoded(report))
            self.assertEqual(ci.encoded(report), ci.encoded(paths.audit(root)))

    def test_no_overlay_substitution(self):
        edited = ci.edit(project(), [{"id": "11", "field": "drive", "value": 1}])
        with self.assertRaisesRegex(ValueError, "unedited"):
            paths.describe(edited)


if __name__ == "__main__":
    unittest.main()
