"""Pruebas sin Qt ni red para el registro reproducible de EL-2110."""
import hashlib
import json
from pathlib import Path
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import measurement_report as mr


def evaluation():
    return {"labId": "lab10_bridge_rectifier", "title": "Lab 10", "passed": True,
            "passedCount": 1, "totalCount": 1,
            "checks": [{"metricId": "scope.ch2_vpp", "label": "Rizado",
                        "expected": .05, "measured": .1875, "passed": True,
                        "criterionText": "máximo 0.3 Vpp", "unit": "Vpp"}]}


def output():
    return {"ok": True, "preset_id": 0, "v_ideal_no_load": 9999,
            "scope": {"ch1_on": True, "ch1_connected": True, "ch1_mean": 1.3,
                      "ch2_on": True, "ch2_connected": False, "ch2_mean": 0,
                      "ch1_freq": 0., "run": True},
            "dmm": {"mode": "DCI", "unit": "mA", "value": .015103, "formatted": "15.103",
                    "overload": False, "connected": True}}


class ReportTest(unittest.TestCase):
    def setUp(self):
        staging = ROOT / "build" / "test-results"
        staging.mkdir(parents=True, exist_ok=True)
        tmp = tempfile.TemporaryDirectory(dir=staging, prefix="mediciones-")
        self.addCleanup(tmp.cleanup)
        self.base = Path(tmp.name)
        self.dest = self.base / "informe"

    def save(self, obj, name="input.json"):
        path = self.base / name
        path.write_text(json.dumps(obj, ensure_ascii=False), encoding="utf-8")
        return path

    def test_offline_replay_and_source_hash(self):
        capture = self.save(evaluation())
        run = mr.generate([capture], self.dest)["runs"][0]
        self.assertEqual(run["source"]["sha256"], hashlib.sha256(capture.read_bytes()).hexdigest())
        row = run["rows"][0]
        self.assertAlmostEqual(row["reference"]["relative_pct"], 275.)
        self.assertTrue(row["passed"])
        self.assertEqual(row["criterion"], "máximo 0.3 Vpp")
        first = {f.name: f.read_bytes() for f in self.dest.iterdir()}
        self.assertEqual(first.keys(), {"informe.html", "registro.json"})
        self.assertIn("275 %", first["informe.html"].decode())
        self.assertEqual(mr.generate([capture], self.dest), json.loads(first["registro.json"]))
        self.assertEqual(first, {f.name: f.read_bytes() for f in self.dest.iterdir()})

    def test_multirun_and_audit_not_grade(self):
        audit = self.save({"checks": {"rubrica_lab10_recalculo": evaluation()}}, "audit.json")
        live = self.save({"jsonrpc": "2.0", "result": {"content": [
            {"type": "text", "text": json.dumps({"evaluation": evaluation()})}]}}, "eval.json")
        runs = mr.generate([audit, live], self.dest)["runs"]
        self.assertIsNone(runs[0]["passed"])
        self.assertTrue(runs[1]["passed"])
        self.assertEqual([r["source"]["name"] for r in runs], ["audit.json", "eval.json"])

    def test_undefined_and_zero_reference(self):
        ev = evaluation()
        ev["passed"], ev["passedCount"] = False, 0
        ev["checks"][0].update(passed=False, expected=0, errorPct=40)
        row = mr.rubric(ev)["rows"][0]
        self.assertIsNone(row["reference"]["relative_pct"])
        self.assertEqual(row["reference"]["delta"], .1875)
        ev["checks"][0]["measured"] = None
        self.assertIsNone(mr.rubric(ev)["rows"][0]["reference"]["delta"])
        self.assertIn("Sin lectura", mr.render({"runs": [mr.snapshot(self.save(ev))]}))

    def test_read_display_unit_not_solver_or_si_value(self):
        run = mr.instrument_output(output())
        self.assertNotIn("9999", json.dumps(run))
        rows = {r["metric"]: r for r in run["rows"]}
        self.assertEqual(rows["dmm.formatted"]["measured"], 15.103)
        self.assertEqual(rows["dmm.formatted"]["unit"], "mA")
        self.assertIsNone(rows["scope.ch2_mean"]["measured"])
        self.assertIsNone(rows["scope.ch1_freq"]["measured"])
        self.assertEqual(rows["scope.ch1_mean"]["measured"], 1.3)
        self.assertIsNone(run["passed"])

    def test_off_overload_alias(self):
        doc = output()
        doc["scope"].update(run=False, aliased=True)
        doc["dmm"].update(overload=True, formatted="OL", unit="")
        report = mr.generate([self.save(doc)], self.dest)
        self.assertTrue(all(r["measured"] is None for r in report["runs"][0]["rows"]))
        self.assertIn("aliasing", mr.render(report))

    def test_external_theory_does_not_override_grade(self):
        theory = {"source": "Cálculo independiente", "values": {"scope.ch2_vpp": {"value": .15, "unit": "Vpp"}}}
        path = self.save(theory, "theory.json")
        data = self.save(evaluation())
        row = mr.generate([data], self.dest, path)["runs"][0]["rows"][0]
        self.assertAlmostEqual(row["theory"]["relative_pct"], 25.)
        self.assertAlmostEqual(row["reference"]["relative_pct"], 275.)
        self.assertTrue(row["passed"])
        theory["values"]["scope.ch2_vpp"]["unit"] = "mV"
        with self.assertRaisesRegex(ValueError, "Unidades"):
            mr.generate([data], self.dest, self.save(theory, "theory.json"))
        with self.assertRaisesRegex(ValueError, "única"):
            mr.generate([data, data], self.dest, path)

    def test_malformed_or_mismatched_input_rejected(self):
        for value in (True, "123", float("nan"), float("inf"), None):
            ev = evaluation()
            ev["checks"][0]["measured"] = value
            with self.assertRaises(ValueError):
                mr.rubric(ev)
        with self.assertRaises(ValueError):
            mr.rubric({**evaluation(), "totalCount": 3})
        with self.assertRaises(ValueError):
            mr.snapshot(self.save({"loaded_lab_id": "otro", "evaluation": evaluation()}))
        with self.assertRaises(ValueError):
            mr.instrument_output({**output(), "ok": False})
        self.assertFalse(self.dest.exists())

    def test_html_escaped_no_overwrite(self):
        capture = self.save({**evaluation(), "title": "<script>mal</script>", "credential": "omit-this"})
        report = mr.generate([capture], self.dest)
        self.assertNotIn("omit-this", json.dumps(report))
        self.assertNotIn("<script>", mr.render(report))
        self.assertIn("&lt;script&gt;", mr.render(report))
        saved = (self.dest / "registro.json").read_bytes()
        with self.assertRaisesRegex(ValueError, "otro registro"):
            mr.generate([self.save(output())], self.dest)
        self.assertEqual(saved, (self.dest / "registro.json").read_bytes())


if __name__ == "__main__":
    unittest.main()
