"""End-to-end tests: independent synthetic DCL envelope -> native parser -> DC."""
import hashlib
import json
from pathlib import Path
from tempfile import TemporaryDirectory
import subprocess
import sys
import unittest

import ms14_adapter
from ms14_fixture import divider, envelope
import tec_circuit

ROOT = Path(__file__).resolve().parent
SAMPLE = ROOT / "fixtures" / "ms14_divider.ms14"


class TestMultisim(unittest.TestCase):
    def setUp(self):
        self.temp = TemporaryDirectory(prefix="ms14_")
        self.addCleanup(self.temp.cleanup)
        self.path = Path(self.temp.name) / "ms14_ámbito con espacios.ms14"

    def project(self, src):
        self.path.write_bytes(src)
        data = ms14_adapter.load_ms14(self.path)
        self.assertEqual(src, self.path.read_bytes())
        self.assertEqual(hashlib.sha256(src).hexdigest(), data["sha256"])
        self.assertNotIn("private-label-do-not-export", json.dumps(data))
        self.assertNotIn(str(self.path), json.dumps(data))
        return data

    def reject_projection(self, src, error):
        graph = self.project(src)
        self.assertFalse(graph["readyForDC"])
        self.assertEqual(graph["schema"], ms14_adapter.GRAPH)
        self.assertIn(error, graph["diagnostics"])
        with self.assertRaises(ValueError):
            tec_circuit.solve(graph)

    def test_native_container_and_neutral_edit(self):
        self.assertEqual(SAMPLE.read_bytes(), divider())
        data = self.project(divider())
        self.assertTrue(data["readyForDC"])
        self.assertEqual(len(data["records"]),4)
        self.assertEqual(len(data["ports"]),6)
        self.assertEqual(len(data["rawNodes"]),3)
        self.assertEqual(data["records"][1]["pinNets"], ["N102","0"])
        initial = tec_circuit.solve(data)["voltages_V"]
        self.assertAlmostEqual(initial["N102"], 10/3, places=12)
        edited = tec_circuit.edit_value(data, "R2", 1000)
        dest = self.path.with_name("ms14_edited.neutral.json")
        tec_circuit.save(edited, dest)
        restored = tec_circuit.load(dest)
        self.assertEqual(restored, edited)
        self.assertEqual(restored["ports"], data["ports"])
        self.assertEqual(restored["rawNodes"], data["rawNodes"])
        self.assertAlmostEqual(tec_circuit.solve(restored)["voltages_V"]["N102"], 2.5, places=12)
        self.assertEqual(data["components"][1]["value"], 2000)
        self.assertEqual(self.path.read_bytes(), divider())

    def test_cli_interface(self):
        cmd = [sys.executable, "-B", str(Path(ms14_adapter.__file__)), str(SAMPLE)]
        raw = subprocess.check_output(cmd, cwd=self.temp.name, timeout=30)
        self.assertEqual(json.loads(raw), ms14_adapter.load_ms14(SAMPLE))

    def test_parameter_changes_not_hash(self):
        for r, source, answer in (("3k", "4V", 3.0), ("2200", "12V", 8.25), ("0.001Meg","6V", 3.0)):
            with self.subTest(r=r):
                d = self.project(divider(r, source))
                self.assertAlmostEqual(tec_circuit.solve(d)["voltages_V"]["N102"], answer, places=12)

    def test_topology_change_not_hash(self):
        data = self.project(divider(second_terminal=101))
        self.assertEqual(data["components"][1]["pins"], ["N102","N101"])
        self.assertAlmostEqual(tec_circuit.solve(data)["voltages_V"]["N102"], 5.0, places=12)

    def test_nonreciprocal_pin(self):
        self.reject_projection(divider(break_edge=True), "nonreciprocal_edges")

    def test_unresolved_pin(self):
        self.reject_projection(divider(second_terminal=104), "ambiguous_or_open")

    def test_short(self):
        self.reject_projection(divider(second_terminal=102), "invalid_part")

    def test_unmapped(self):
        self.reject_projection(divider(extra=True), "outside_dc_subset")

    def test_malformed_or_nonpositive_resistance(self):
        for x in ("0", "-10", "NaN", "1k??"):
            self.reject_projection(divider(x), "invalid_part")

    def test_reject_wrong_units(self):
        for val in ("2kV", "10A", "2nF", "22Hz", "4H"):
            self.reject_projection(divider(r2=val), "invalid_part")
        for val in ("5A", "3.3Ohm", "2uF", "500Hz", "1H"):
            self.reject_projection(divider(voltage=val), "no_dc_source")
        proper = self.project(divider(r2="2000Ohm",voltage="5000mV"))
        self.assertAlmostEqual(tec_circuit.solve(proper)["voltages_V"]["N102"], 10/3, places=12)

    def test_supply_is_explicit(self):
        for x in ("NaN","-1V","0","5V?"):
            self.reject_projection(divider(voltage=x), "no_dc_source")
        for name in ("VSS", "VDD", "OTHER"):
            self.reject_projection(divider(supply=name), "no_dc_source")

    def test_empty_is_not_dc(self):
        raw = b"<MSMElectronicsWorkbench><Project/></MSMElectronicsWorkbench>"
        self.reject_projection(envelope(raw), "no_component_records")

    def test_corrupt_or_truncated_dcl(self):
        buf = divider()
        for data in (b"", b"X"+buf[1:], buf[:-3], buf+b"x", envelope(b"<err/>")):
            self.path.write_bytes(data)
            with self.assertRaises(ValueError):
                ms14_adapter.load_ms14(self.path)


if __name__ == "__main__":
    unittest.main(verbosity=2)
