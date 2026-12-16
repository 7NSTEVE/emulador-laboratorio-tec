"""Read-only MS14 fixture to R/V SPICE, including refusal and integrity cases."""
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

from ms14_fixture import divider
import ms14_spice as bridge
from spice_subset import import_spice
from tec_circuit import solve


class SpiceExportTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.base = Path(temp.name)
        self.src = self.base / "private-source.ms14"
        self.dst = self.base / "result.cir"
        self.src.write_bytes(divider())

    def test_file_roundtrip_and_oriented_source_current(self):
        result = bridge.export_ms14(self.src, self.dst)
        self.assertEqual(result["source_sha256"], hashlib.sha256(divider()).hexdigest())
        self.assertEqual(result["netlist_sha256"], hashlib.sha256(self.dst.read_bytes()).hexdigest())
        self.assertEqual(result["projected"], result["reimported"])
        self.assertNotIn("oracle", result)
        self.assertNotIn("private", self.dst.read_text() + json.dumps(result))
        self.assertEqual(self.dst.read_text().splitlines()[1:],
                         ["R1 N101 N102 1000", "R2 N102 0 2000", "V3 N101 0 DC 5", ".op", ".end"])
        model = import_spice(self.dst)
        self.assertEqual(model["origin"]["dependencies"], [])
        measurements = solve(model)
        self.assertAlmostEqual(measurements["voltages_V"]["n102"], 10 / 3)
        self.assertAlmostEqual(measurements["source_currents_A"]["V3"], -5 / 3000)
        self.assertEqual(self.src.read_bytes(), divider())

    def test_edit_reprojects_original_and_checks_voltage(self):
        for i, (key, value, expected) in enumerate([("R2", 1000, 2.5), ("V3", 12, 8),
                                                     ("R1", 0.002, 10000 / 2000.002)]):
            path = self.base / f"edit{i}.cir"
            data = bridge.export_ms14(self.src, path, edit=(key, value))
            self.assertEqual(data["edit"], {"id": key, "valueSI": value})
            self.assertAlmostEqual(data["reimported"]["voltages_V"]["n102"], expected)
            self.assertEqual(data["max_abs_error"], {"voltages_V": 0, "source_currents_A": 0})
        self.assertEqual(self.src.read_bytes(), divider())

    def test_rejections_never_run_oracle_or_write_fragments(self):
        for kwargs in ({"extra": True}, {"break_edge": True}, {"r2": "10A"},
                       {"second_terminal": 102}, {"supply": "VDD"}):
            with self.subTest(kwargs=kwargs), patch.object(bridge, "_oracle") as oracle:
                self.src.write_bytes(divider(**kwargs))
                with self.assertRaises(bridge.Blocked) as failure:
                    bridge.export_ms14(self.src, self.dst, edit=("R2", 1000), ngspice="unused")
                self.assertTrue(failure.exception.reasons)
                oracle.assert_not_called()
                self.assertFalse(self.dst.exists())
                self.assertEqual(self.src.read_bytes(), divider(**kwargs))

    def test_no_untyped_changes_or_control_cards(self):
        for op in (("R2", 0), ("V3", float("nan")), ("R1", float("inf")), ("R1", True),
                   ("R8", 2), ("R2", -1.0), ("V3\n.include bad", 1.0), ("R1", 1e-18)):
            with self.subTest(op=op), self.assertRaises(ValueError):
                bridge.export_ms14(self.src, self.dst, edit=op)
        graph = bridge.load_ms14(self.src)
        graph["nets"][1]["id"] = graph["components"][0]["pins"][0] = "N1\n.control"
        graph["components"][2]["pins"][0] = "N1\n.control"
        with self.assertRaisesRegex(ValueError, "identifier"):
            bridge._cards(graph)
        self.assertFalse(self.dst.exists())

    def test_semantic_mismatch_before_publication(self):
        def reversed_resistor(path):
            project = import_spice(path)
            project["components"][0]["pins"].reverse()
            return project
        # Reversing a resistor preserves the solution but not terminal order.
        with patch.object(bridge, "import_spice", side_effect=reversed_resistor):
            with self.assertRaisesRegex(ValueError, "topology"):
                bridge.export_ms14(self.src, self.dst)
        self.assertFalse(self.dst.exists())

    def test_source_change_or_bad_oracle_discards_unpublished_netlist(self):
        with self.assertRaises(ValueError):
            bridge.export_ms14(self.src, self.dst, ngspice="untrusted")
        self.assertFalse(self.dst.exists())
        with patch.object(bridge, "_sha", side_effect=[hashlib.sha256(divider()).hexdigest(),
                                                       "changed", "changed"]):
            with self.assertRaisesRegex(ValueError, "changed"):
                bridge.export_ms14(self.src, self.dst)
        self.assertEqual(list(self.base.iterdir()), [self.src])

    def test_reject_wrong_voltage_or_incomplete_current(self):
        expected = {"voltages_V": {"0": 0., "n1": 1.}, "source_currents_A": {"v1": 0.1}}
        with self.assertRaises(ValueError):
            bridge._compare(expected, dict(expected, source_currents_A={}))
        with self.assertRaises(ValueError):
            bridge._compare(expected, dict(expected, voltages_V={"0": 0., "n1": 1.1}))

    def test_no_overwrite_or_resource_output(self):
        with patch.object(bridge, "RESOURCES", self.base):
            with self.assertRaises(ValueError):
                bridge.export_ms14(self.src, self.dst)
        self.dst.write_bytes(b"keep")
        with self.assertRaises(ValueError):
            bridge.export_ms14(self.src, self.dst)
        with self.assertRaises(ValueError):
            bridge.export_ms14(self.src, self.src)
        self.assertEqual(self.dst.read_bytes(), b"keep")
        self.assertEqual(self.src.read_bytes(), divider())

    def test_cli_edited_and_rejected_inputs(self):
        cmd = [sys.executable, "-B", bridge.__file__, str(self.src), "--edit", "R2", "1000",
               "--output"]
        ok = subprocess.run(cmd + [str(self.dst)], capture_output=True, timeout=30)
        self.assertEqual(ok.returncode, 0)
        self.assertEqual(json.loads(ok.stdout)["reimported"]["voltages_V"]["n102"], 2.5)
        other = self.base / "blocked.cir"
        self.src.write_bytes(divider(extra=True))
        refused = subprocess.run(cmd + [str(other)], capture_output=True, timeout=30)
        self.assertEqual(refused.returncode, 1)
        self.assertIn("opaque_devices", json.loads(refused.stdout)["blockers"])
        self.assertFalse(other.exists())


if __name__ == "__main__":
    unittest.main()
