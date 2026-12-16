"""Offline MS14 readiness: the full graph must pass before any DC solve."""
import copy
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

from ms14_adapter import _project, load_ms14
from ms14_fixture import divider
import ms14_readiness as audit


class ReadinessTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.base = Path(temp.name)
        self.source = self.base / "corpus"
        self.source.mkdir()
        self.path = self.source / "private-name.ms14"

    def graph(self, **kw):
        self.path.write_bytes(divider(**kw))
        return load_ms14(self.path)

    def rejected(self, graph, key):
        # Even a forged positive flag must not make an incomplete graph runnable.
        graph["readyForDC"] = True
        graph["schema"] = audit.SCHEMA
        graph["diagnostics"] = {}
        with patch.object(audit, "solve", side_effect=AssertionError("partial graph was solved")):
            row = audit.assess(graph)
        self.assertFalse(row["solved"])
        self.assertIn(key, row["blockers"])
        return row

    def test_divider_ohm_and_neutral_edit(self):
        g = self.graph()
        before = copy.deepcopy(g)
        row = audit.assess(g)
        self.assertEqual(before, g)
        self.assertTrue(row["solved"])
        self.assertEqual(row["blockers"], {})
        self.assertEqual(row["topology"]["accepted_rv_edges"], 3)
        self.assertEqual(row["topology"]["unreferenced_groups"], 0)
        a, b = audit.positive_control()["checks"]
        self.assertAlmostEqual(a["out_V"], 10 / 3)
        self.assertAlmostEqual(a["delivered_A"], 5 / 3000)
        self.assertAlmostEqual(b["out_V"], 2.5)
        self.assertAlmostEqual(b["delivered_A"], 0.0025)

    def test_opaque_not_synonymous_with_unmapped(self):
        g = self.graph(extra=True)
        g["records"][-1]["mappedNative"] = True
        row = self.rejected(g, "opaque_devices")
        self.assertEqual(row["models"], {"opaque_despite_native_mapping": 1})
        self.assertEqual(row["topology"]["unreferenced_groups"], 0)

    def test_logic_diode_and_reactive_are_not_ignored(self):
        for kind in ("logic", "C", "D", "L"):
            with self.subTest(kind=kind):
                g = self.graph(extra=True)
                g["records"][-1]["kind"] = kind
                self.rejected(g, "outside_rv_" + kind)

    def test_bad_incidence_missing_target_and_short(self):
        for kw, code in (({"break_edge": True}, "nonreciprocal"),
                         ({"second_terminal": 104}, "missing_node"),
                         ({"second_terminal": 102}, "shorted_device")):
            with self.subTest(kw=kw):
                row = self.rejected(self.graph(**kw), "pin_issues")
                self.assertIn(code, row["pins"])
        g = self.graph()
        g["ports"][0]["nodeIds"] = ["101", "102"]
        self.assertIn("multiple_targets", self.rejected(g, "pin_issues")["pins"])
        g = self.graph()
        g["ports"][0]["owner"] = "2"
        self.assertIn("missing_or_wrong_owner", self.rejected(g, "pin_issues")["pins"])

    def test_open_ground_is_not_missing_reference(self):
        g = self.graph()
        g["ports"][-1]["nodeIds"] = []
        g["rawNodes"][-1]["portIds"].remove("41")
        row = self.rejected(_project(g), "pin_issues")
        self.assertEqual(row["open_by_device"], {"GND": 1})
        self.assertNotIn("no_reference_net", row["blockers"])

    def test_bad_scalar_no_source_and_no_reference(self):
        row = self.rejected(self.graph(r2="1kV"), "unusable_rv_ground_model")
        self.assertEqual(row["models"]["invalid_scalar"], 1)
        self.rejected(self.graph(supply="VSS"), "no_accepted_source")
        g = self.graph()
        g["rawNodes"][-1]["id"] = "N103"
        self.rejected(_project(g), "no_reference_net")

    def test_disjoint_resistive_island_is_not_an_accepted_fragment(self):
        g = self.graph()
        g["records"].append({"sourceId": "9", "kind": "R", "mappedNative": True,
                             "valueSI": 1000, "portIds": ["91", "92"]})
        for port, node in (("91", "109"), ("92", "110")):
            g["ports"].append({"owner": "9", "nodeIds": [node], "id": port})
            g["rawNodes"].append({"id": "N" + node, "sourceId": node, "portIds": [port]})
        row = self.rejected(_project(g), "fragmented_rv_projection")
        self.assertEqual(row["topology"]["unreferenced_groups"], 1)
        self.assertEqual(row["topology"]["unreferenced_nets"], 2)
        self.assertEqual(row["topology"]["isolated_nonreference_nets"], 0)

    def test_identical_rail_symbols_coalesce_conflicts_fail(self):
        g = self.graph()
        g["records"].append({"sourceId": "8", "kind": "V", "mappedNative": True,
                             "valueSI": 5, "portIds": ["81"]})
        g["ports"].append({"owner": "8", "nodeIds": ["101"], "id": "81"})
        g["rawNodes"][0]["portIds"].append("81")
        row = audit.assess(_project(g))
        self.assertTrue(row["solved"])
        self.assertEqual(row["topology"]["distinct_valid_rails"], 1)
        g["records"][-1]["valueSI"] = 12
        self.rejected(_project(g), "conflicting_rail")

    def test_stale_payload_and_numerical_failure_are_not_solved(self):
        g = self.graph()
        g["components"].pop()
        self.rejected(g, "inconsistent_components")
        with patch.object(audit, "solve", side_effect=ValueError("singular")):
            row = audit.assess(self.graph())
        self.assertEqual(row["blockers"], {"solver_rejected": 1})
        self.assertFalse(row["solved"])

    def test_occurrence_counts_corruption_privacy_determinism(self):
        data = divider()
        self.path.write_bytes(data)
        (self.source / "other-name.ms14").write_bytes(data)
        (self.source / "bad.ms14").write_bytes(b"bad")
        (self.source / "opaque.ms14").write_bytes(divider(extra=True))
        report = audit.analyze(self.source)
        self.assertEqual(report, audit.analyze(self.source))
        totals = report["totals"]
        self.assertEqual((totals["files"], totals["failed"], totals["blocked"], totals["solved"]),
                         (4, 1, 1, 2))
        self.assertEqual(report["blocked_files_by_reason"], {"opaque_devices": 1})
        matches = [r for r in report["files"] if r.get("sha256") == hashlib.sha256(data).hexdigest()]
        self.assertEqual(len({r["id"] for r in matches}), 2)
        self.assertEqual(self.path.read_bytes(), data)
        self.assertNotIn("private-name", json.dumps(report))
        self.assertNotIn("private-label", json.dumps(report))

    def test_no_executable_from_source_and_new_outputs_only(self):
        self.graph()
        with patch.object(audit, "NATIVE", self.source / "bad.exe"):
            with self.assertRaises(ValueError):
                audit.analyze(self.source)
        def cli(output):
            return subprocess.run([sys.executable, "-B", str(Path(audit.__file__)), str(self.source),
                                   "--output", str(output)], capture_output=True, timeout=60)
        inside = self.source / "bad.json"
        self.assertNotEqual(cli(inside).returncode, 0)
        self.assertFalse(inside.exists())
        outside = self.base / "report.json"
        self.assertEqual(cli(outside).returncode, 0)
        raw = outside.read_bytes()
        self.assertEqual(json.loads(raw)["totals"]["solved"], 1)
        self.assertNotEqual(cli(outside).returncode, 0)
        self.assertEqual(raw, outside.read_bytes())


if __name__ == "__main__":
    unittest.main()
