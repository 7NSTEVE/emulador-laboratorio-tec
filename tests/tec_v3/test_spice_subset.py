from pathlib import Path
import tempfile
import unittest

from spice_subset import import_spice, numeric
from tec_circuit import edit_value, load, save, solve

FIXTURE = Path(__file__).resolve().parent / "fixtures" / "spice"


class SpiceSubsetTest(unittest.TestCase):
    def test_measured_divider_edit_and_neutral_roundtrip(self):
        a = import_spice(FIXTURE / "divisor.cir")
        self.assertEqual([x["path"] for x in a["origin"]["files"]],
                         ["divisor.cir", "resistencias.inc"])
        self.assertEqual(a["origin"]["dependencies"][0]["state"], "resolved")
        self.assertAlmostEqual(solve(a)["voltages_V"]["out"], 10 / 3)
        b = edit_value(a, "R2", 1000)
        with tempfile.TemporaryDirectory() as d:
            target = Path(d) / "out.json"
            save(b, target)
            self.assertEqual(load(target), b)
            self.assertAlmostEqual(solve(load(target))["voltages_V"]["out"], 2.5)
        self.assertEqual(import_spice(FIXTURE / "divisor.cir"), a)

    def test_values_preserve_milli_vs_mega(self):
        self.assertEqual(numeric("2m"), .002)
        self.assertEqual(numeric("2MEG"), 2e6)
        self.assertAlmostEqual(numeric("1mil"), .0000254)
        with self.assertRaises(ValueError):
            numeric("{gain}")

    def test_strict_errors(self):
        with tempfile.TemporaryDirectory() as d:
            root = Path(d)
            for body in ("C1 n 0 1u", ".include ../escape.inc",
                         ".include missing.inc", "R2 0 n 1k\nr2 n 0 1k",
                         ".control\nshell anything", "V1 n 0 PULSE(0 1)",
                         ".end\nR1 n 0 1k"):
                with self.subTest(body=body):
                    source = root / "x.cir"
                    source.write_text("test\n" + body + "\n", encoding="utf-8")
                    with self.assertRaises(ValueError):
                        import_spice(source)
            (root / "x.cir").write_text("test\n.include y.inc\n", encoding="utf-8")
            (root / "y.inc").write_text(".include z.inc\n", encoding="utf-8")
            (root / "z.inc").write_text(".include y.inc\n", encoding="utf-8")
            with self.assertRaisesRegex(ValueError, "cycle"):
                import_spice(root / "x.cir")
