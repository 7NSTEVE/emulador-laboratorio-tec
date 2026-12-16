"""Exercise the numerical bench through its public API and the stdin interface."""
import json
import math
from pathlib import Path
import subprocess
import sys
import unittest

import electronics_models as em


class ElectricalBench(unittest.TestCase):
    r = dict(model="resistor", ohm=1000, voltage_v=20, rating_w=0.25, theta_k_w=180)
    cap = dict(model="capacitor", capacitance_f=1e-6, frequency_hz=1000,
               rms_v=2, esr_ohm=0.25, leakage_ohm=1e6)
    pn = dict(model="diode", temp_c=25, is_at_temp_a=1e-12, ideality=1, cjo_f=1e-12,
              junction_v=0.8, grading=0.5, transit_s=1e-9, rating_w=0.25,
              breakdown_v=5, avalanche_ohm=10)
    bat = dict(model="battery", open_v=3.8, resistance_ohm=0.1, capacity_ah=2,
               soc=1, discharge_a=1, duration_s=3600)

    def test_same_resistance_different_rating(self):
        small, large = em.evaluate(self.r), em.evaluate(dict(self.r, rating_w=10))
        self.assertEqual((small["power_w"], large["power_w"]), (0.4, 0.4))
        self.assertTrue(small["overload"])
        self.assertFalse(large["overload"])
        self.assertEqual(small["temperature_c"], 97.0)

    def test_tcr_and_aging_self_consistency(self):
        result = em.evaluate(dict(self.r, tcr_ppm_k=500, ambient_c=35, aging_pct=5))
        self.assertAlmostEqual(result["resistance_ohm"], 1050 * (1 + .0005 * (result["temperature_c"] - 25)))
        self.assertAlmostEqual(result["temperature_c"], 35 + 180 * result["power_w"])
        with self.assertRaisesRegex(ValueError, "equilibrio"):
            em.evaluate(dict(self.r, tcr_ppm_k=-5000))

    def test_open_circuit_noise(self):
        room = em.evaluate(dict(self.r, voltage_v=0, ambient_c=26.85, bandwidth_hz=1e4))
        self.assertAlmostEqual(room["noise_rms_v"] * 1e9, 407.03548, places=4)
        self.assertEqual(room["current_a"], 0)

    def test_capacitor_loss_and_impedance(self):
        normal = em.evaluate(self.cap)
        faulty = em.evaluate(dict(self.cap, esr_ohm=10, leakage_ohm=1e3))
        self.assertAlmostEqual(normal["imag_ohm"], -159.15494, places=4)
        self.assertGreater(faulty["esr_loss_w"], normal["esr_loss_w"])
        self.assertGreater(faulty["leakage_loss_w"], normal["leakage_loss_w"])
        self.assertAlmostEqual(faulty["power_w"], faulty["rms_a"]**2 * faulty["real_ohm"])
        self.assertGreater(em.evaluate(dict(self.cap, esl_h=.1))["imag_ohm"], 0)

    def test_pn_dc_and_capacitance(self):
        off = em.evaluate(dict(self.pn, voltage_v=0))
        self.assertEqual(off["current_a"], 0)
        self.assertEqual(off["depletion_f"], 1e-12)
        reverse = em.evaluate(dict(self.pn, voltage_v=-2.4))
        self.assertAlmostEqual(reverse["depletion_f"] * 1e12, .5)
        self.assertFalse(reverse["breakdown"])
        fault = em.evaluate(dict(self.pn, voltage_v=-6))
        self.assertTrue(fault["breakdown"] and fault["overload"])
        self.assertAlmostEqual(fault["power_w"], 0.6)

    def test_diffusion_and_slope(self):
        at = lambda v: em.evaluate(dict(self.pn, voltage_v=v))
        on = at(.55)
        numerical_g = (at(.550001)["current_a"] - at(.549999)["current_a"]) / 2e-6
        self.assertAlmostEqual(numerical_g, on["conductance_s"], places=8)
        self.assertAlmostEqual(on["diffusion_f"] * 1e9, numerical_g, places=8)
        self.assertGreater(on["depletion_f"], at(.4)["depletion_f"])

    def test_sine_rectification(self):
        spec = dict(model="rectifier", rms_v=12, load_ohm=4)
        full = em.evaluate(spec)
        half = em.evaluate(dict(spec, half_wave=1))
        three = em.evaluate(dict(spec, phases=3))
        self.assertAlmostEqual(full["mean_v"], 24 * math.sqrt(2) / math.pi)
        self.assertAlmostEqual(half["mean_v"], full["mean_v"] / 2)
        self.assertAlmostEqual(full["power_w"], 36)
        self.assertAlmostEqual(half["power_w"], 18)
        self.assertAlmostEqual(three["mean_v"], 3 * math.sqrt(6) * 12 / math.pi)

    def test_rectifier_against_numerical_integral(self):
        for phases, half in ((1, 0), (1, 1), (3, 0)):
            out = em.evaluate(dict(model="rectifier", rms_v=5, load_ohm=10, drop_v=.7,
                                   phases=phases, half_wave=half))
            values = []
            for k in range(12000):
                t = math.tau * k / 12000
                v = [math.sqrt(2) * 5 * math.sin(t + shift * math.tau / 3) for shift in range(3)]
                wave = max(v) - min(v) if phases == 3 else (v[0] if half else abs(v[0]))
                values.append(max(0, wave - (.7 if half else 1.4)))
            self.assertAlmostEqual(out["mean_v"], sum(values) / len(values), places=5)
            self.assertAlmostEqual(out["power_w"], sum(x*x for x in values) / len(values) / 10, places=5)
        self.assertEqual(em.evaluate(dict(model="rectifier", rms_v=.5, load_ohm=1, drop_v=.7))["rms_v"], 0)

    def test_battery_degradation_and_charge_conservation(self):
        fresh = em.evaluate(self.bat)
        aged = em.evaluate(dict(self.bat, capacity_loss_pct=50, resistance_growth_pct=100, duration_s=7200))
        self.assertEqual(fresh["end_soc"], .5)
        self.assertTrue(aged["exhausted"])
        self.assertEqual(aged["end_soc"], 0)
        self.assertLess(aged["loaded_v"], fresh["loaded_v"])
        self.assertAlmostEqual(aged["delivered_wh"] + aged["lost_wh"], 3.8)

    def test_switch_transient_thermal_response(self):
        device = dict(model="thermal_switch", current_a=10, on_ohm=.1, duty=.5, switching_j=1e-4,
                      frequency_hz=50000, ambient_c=20, theta_k_w=10, heat_capacity_j_k=2,
                      duration_s=20, limit_c=90)
        step = em.evaluate(device)
        self.assertEqual(step["tau_s"], 20)
        self.assertEqual(step["conduction_w"], step["switching_w"])
        self.assertAlmostEqual(step["temperature_c"], 20 + 100 * (1 - math.exp(-1)))
        self.assertFalse(step["overtemperature"])
        self.assertTrue(em.evaluate(dict(device, duration_s=60))["overtemperature"])

    def test_reject_invalid_input_and_silent_substitution(self):
        for bad in (None, {}, {"model": []}, {"model": "1N4007"}, dict(self.r, part_number=123),
                    dict(self.r, ohm=True), dict(self.r, ohm=0), dict(self.cap, frequency_hz=-1),
                    dict(self.pn, voltage_v=1000), dict(self.bat, soc=1.1), dict(self.r, ohm=math.nan),
                    dict(model="rectifier", phases=3, half_wave=1, rms_v=10, load_ohm=1)):
            with self.subTest(request=bad), self.assertRaises(ValueError):
                em.evaluate(bad)

    def test_induced_noise_phase_and_input_loading(self):
        req = dict(model="inductive_emi", frequency_hz=1000, signal_rms_v=1,
                   aggressor_rms_a=1, phase_deg=-90, mutual_h=.1 / (math.tau * 1000),
                   source_ohm=1000, input_ohm=1000, input_cap_f=0)
        aiding = em.evaluate(req)
        opposing = em.evaluate(dict(req, phase_deg=90))
        self.assertAlmostEqual(aiding["baseline_rms_v"], .5)
        self.assertAlmostEqual(aiding["induced_rms_v"], .1)
        self.assertAlmostEqual(aiding["reading_rms_v"], .55)
        self.assertAlmostEqual(opposing["emi_error_v"], -.05)
        self.assertLess(em.evaluate(dict(req, input_cap_f=1e-6))["reading_rms_v"], .55)
        self.assertEqual(em.evaluate(dict(req, mutual_h=0))["emi_error_v"], 0)

    def test_cli_accepts_windows_bom(self):
        cmd = [sys.executable, "-B", str(Path(em.__file__))]
        p = subprocess.run(cmd, input=json.dumps(self.r).encode("utf-8-sig"), capture_output=True, check=True)
        self.assertEqual(json.loads(p.stdout), em.evaluate(self.r))
        self.assertEqual(json.loads(p.stdout)["fidelity"], "generic")
        bad = subprocess.run(cmd, input=b'{"model":"LM741"}', capture_output=True)
        self.assertEqual(bad.returncode, 2)
        self.assertIn("LM741", json.loads(bad.stderr)["error"])
