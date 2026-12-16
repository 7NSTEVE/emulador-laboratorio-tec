"""Analytic checks and a systems-model round trip through the shared CLI."""
from contextlib import redirect_stdout
import io
import json
import math
from pathlib import Path
import tempfile
import unittest

from education_systems import evaluate
import lab_exchange


def run_model(name, **params):
    return evaluate({"model": name, "parameters": params})


class EducationSystemsTests(unittest.TestCase):
    def test_cli_defaults_and_json_round_trip(self):
        with tempfile.TemporaryDirectory() as tmp:
            source = Path(tmp) / "request.json"
            for name in ("calorimeter", "tandem_tanks", "solenoid"):
                with self.subTest(name=name):
                    source.write_text(json.dumps({"model": name}), encoding="utf-8")
                    captured = io.StringIO()
                    with redirect_stdout(captured):
                        self.assertEqual(lab_exchange.main(["model", "systems", str(source)]), 0)
                    report = json.loads(captured.getvalue())
                    self.assertEqual(report["domain"], "systems")
                    self.assertTrue(report["ok"])
                    self.assertTrue(report["result"]["educational_only"])
                    self.assertEqual(report["result"], run_model(name))

    def test_heater_energy_and_temperature(self):
        p = dict(mass_kg=1, specific_heat_J_kg_K=1000, resistance_ohm=4,
                 voltage_V=20, loss_W_K=0, initial_C=20, time_s=100)
        r = run_model("calorimeter", **p)
        self.assertEqual(r["current_A"], 5)
        self.assertEqual(r["stored_delta_J"], 10000)
        self.assertEqual(r["to_ambient_J"], 0)
        self.assertEqual(r["temperature_C"], 30)
        self.assertLessEqual(abs(r["error_K"]), 0.5 * r["adc_step_V"] / 0.01)
        p.update(loss_W_K=10)
        r = run_model("calorimeter", **p)
        self.assertAlmostEqual(r["temperature_C"], 20 + 10 * (1 - math.exp(-1)))
        self.assertAlmostEqual(r["to_ambient_J"], 10000 * math.exp(-1))
        p.update(voltage_V=0, initial_C=50, ambient_C=10)
        self.assertAlmostEqual(run_model("calorimeter", **p)["temperature_C"], 10 + 40 / math.e)

    def test_probe_rails_and_calibration(self):
        p = dict(time_s=0, initial_C=20, probe_V_K=0.1, offset_V=0.5,
                 adc_bits=8, adc_ref_V=5.1)
        r = run_model("calorimeter", **p)
        self.assertEqual(r["adc_code"], 125)
        self.assertFalse(r["adc_saturated"])
        self.assertAlmostEqual(r["error_K"], 0)
        self.assertAlmostEqual(run_model("calorimeter", **p, noise_sample_V=0.2)["error_K"], 2)
        for error, code in ((-4, 0), (4, 255)):
            r = run_model("calorimeter", **p, noise_sample_V=error)
            self.assertTrue(r["adc_saturated"])
            self.assertEqual(r["adc_code"], code)

    def test_tandem_poles_and_steady_state(self):
        for tau2 in (10.0, 10.0 + 1e-12, 10.0 - 1e-12):
            r = run_model("tandem_tanks", inflow_m3_s=0.1, tau1_s=10, tau2_s=tau2, time_s=10)
            self.assertAlmostEqual(r["volume1_m3"], 1 - 1 / math.e, places=12)
            self.assertAlmostEqual(r["volume2_m3"], 1 - 2 / math.e, places=12)
        r = run_model("tandem_tanks", time_s=1e6)
        self.assertAlmostEqual(r["outflow_m3_s"], 0.001)
        self.assertAlmostEqual(r["level1_m"], 0.2)
        self.assertAlmostEqual(r["level2_m"], 0.4)

    def test_tanks_volume_balance_by_finite_difference(self):
        p = dict(initial1_m=0.4, initial2_m=0.1, area1_m2=0.2, area2_m2=0.8,
                 tau1_s=15, tau2_s=5, inflow_m3_s=0.001)
        init = run_model("tandem_tanks", time_s=0, **p)
        self.assertAlmostEqual(init["level1_m"], 0.4)
        self.assertAlmostEqual(init["level2_m"], 0.1)
        r = run_model("tandem_tanks", time_s=12, **p)
        def volume(t):
            s = run_model("tandem_tanks", time_s=t, **p)
            return s["volume1_m3"] + s["volume2_m3"]
        derivative = (volume(12.001) - volume(11.999)) / 0.002
        self.assertAlmostEqual(derivative, p["inflow_m3_s"] - r["outflow_m3_s"], places=10)
        self.assertAlmostEqual(derivative, 0.2 * r["rate1_m_s"] + 0.8 * r["rate2_m_s"], places=10)

    def test_solenoid_center_symmetry_and_induction(self):
        p = dict(turns=100, radius_m=0.03, length_m=0.08)
        center = run_model("solenoid", current_A=2, current_slope_A_s=3, **p)
        gain = 4e-7 * math.pi * 100 / 0.10
        self.assertAlmostEqual(center["axial_T"], 2 * gain, places=13)
        self.assertAlmostEqual(center["emf_density_V_m2"], -3 * gain, places=13)
        for z in (0.02, 0.04, 1.0):
            a = run_model("solenoid", z_m=z, current_A=2, **p)
            b = run_model("solenoid", z_m=-z, current_A=-2, **p)
            self.assertEqual(a["axial_T"], -b["axial_T"])
            self.assertLess(a["axial_T"], center["axial_T"])

    def test_solenoid_far_axis_dipole_limit(self):
        r = run_model("solenoid", z_m=10000, length_m=0.1, radius_m=0.01, turns=10)
        dipole = 4e-7 * math.pi * 10 * 0.01**2 / (2 * 10000**3)
        self.assertAlmostEqual(r["axial_T"] / dipole, 1.0, places=9)

    def test_unknowns_invalid_units_and_nonfinite_rejected(self):
        for obj in (None, {}, {"model": []}, {"model": "nonexistent"},
                    {"model": "solenoid", "current_A": 7},
                    {"model": "calorimeter", "parameters": []}):
            with self.assertRaises(ValueError):
                evaluate(obj)
        for name, params in (("calorimeter", {"resistance_ohm": 0}),
                             ("calorimeter", {"time_s": 1e7, "loss_W_K": 0}),
                             ("calorimeter", {"adc_bits": False}),
                             ("calorimeter", {"adc_bits": 2.5}),
                             ("tandem_tanks", {"inflow_m3_s": -1}),
                             ("tandem_tanks", {"time_s": float("nan")}),
                             ("tandem_tanks", {"tau1_s": 0}),
                             ("solenoid", {"turns": 0.5}),
                             ("solenoid", {"current_A": float("inf")}),
                             ("solenoid", {"radius_mm": 20})):
            with self.subTest(name=name, parameters=params), self.assertRaises(ValueError):
                run_model(name, **params)
