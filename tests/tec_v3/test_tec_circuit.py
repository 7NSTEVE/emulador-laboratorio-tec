import copy
import tempfile
import unittest
from pathlib import Path

from tec_circuit import canonical, divider_fixture, edit_value, load, save, solve


class CircuitTest(unittest.TestCase):
    def test_edit_export_reimport(self):
        raw = divider_fixture()
        baseline = copy.deepcopy(raw)
        self.assertAlmostEqual(10/3, solve(raw)["voltages_V"]["vout"])
        edited = edit_value(raw, "R2", 1000.0)
        self.assertEqual(raw, baseline)
        self.assertAlmostEqual(2.5, solve(edited)["voltages_V"]["vout"])
        with tempfile.TemporaryDirectory() as d:
            path = Path(d) / "circuit.json"
            save(edited, path)
            self.assertEqual(edited, load(path))
            self.assertAlmostEqual(2.5, solve(load(path))["voltages_V"]["vout"])
            with self.assertRaises(FileExistsError):
                save(edited, path)

    def test_reversed_source_keeps_orientation(self):
        data = divider_fixture()
        data["components"][0]["pins"].reverse()
        self.assertAlmostEqual(-10/3, solve(data)["voltages_V"]["vout"])

    def test_opaque_fields_survive(self):
        data = divider_fixture()
        data["components"][2]["original"] = {"ordinal": 4, "flags": ["opaque", 14]}
        edited = edit_value(data, "R2", 1000.0)
        self.assertEqual(edited["components"][1]["original"], data["components"][2]["original"])

    def test_dangling_or_duplicate_connection_rejected(self):
        data = divider_fixture()
        data["components"][0]["pins"][0] = "does-not-exist"
        with self.assertRaises(ValueError):
            canonical(data)
        data = divider_fixture()
        data["nets"].append(data["nets"][0])
        with self.assertRaises(ValueError):
            canonical(data)

    def test_floating_net_rejected(self):
        data = divider_fixture()
        data["nets"].append({"id": "floating"})
        with self.assertRaises(ValueError):
            solve(data)

    def test_unknown_component_no_silent_substitution(self):
        data = divider_fixture()
        data["components"][1]["kind"] = "UNKNOWN"
        with self.assertRaises(ValueError):
            solve(data)


if __name__ == "__main__":
    unittest.main()
