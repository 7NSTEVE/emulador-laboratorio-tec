"""Verification tests for DEVSIM 2D 7 nm double-gate FinFET Density-Gradient TCAD."""
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools" / "tec_v3"))

import devsim_adapter  # noqa: E402


class DevsimFinfetQuantumTests(unittest.TestCase):
    def test_mos_depletion_1d_poisson_and_charge(self):
        for voltage, doping in ((0., 0.), (.5, 0.), (.5, 1e23), (-.5, 1e23)):
            with self.subTest(voltage=voltage, doping=doping):
                r = devsim_adapter.evaluate({"kind": "mos_depletion_1d", "gate_V": voltage, "acceptors_m3": doping})
                eps0, tox, tsi = 8.8541878128e-12, 2e-9, 50e-9
                rho = -1.602176634e-19*doping
                expected = (voltage-rho*tsi**2/(2*eps0*11.7))/(tox/(eps0*3.9)+tsi/(eps0*11.7))
                self.assertTrue(r["ok"], r)
                self.assertAlmostEqual(r["gate_C_m2"], expected, delta=1e-7)
                self.assertAlmostEqual(r["interface_V"], voltage-expected*tox/(eps0*3.9), delta=1e-6)
                self.assertAlmostEqual(r["gate_C_m2"]+r["bulk_C_m2"]+r["fixed_C_m2"], 0., delta=1e-7)
        for extra in ({"oxide_m": 0}, {"acceptors_m3": -1}, {"gate_V": True}, {"cells": 10000}):
            with self.assertRaises(ValueError):
                devsim_adapter.validate({"kind": "mos_depletion_1d", **extra})

    def test_parallel_plate_1d_preserved(self):
        r = devsim_adapter.evaluate({
            "kind": "parallel_plate_1d",
            "length_m": 1e-6,
            "area_m2": 1e-8,
            "relative_permittivity": 3.9,
            "voltage_V": 2.0,
            "cells": 40,
        })
        self.assertTrue(r["ok"])
        self.assertEqual(r["backend"], "DEVSIM")

    def test_finfet_7nm_density_gradient_quantum_confinement(self):
        r = devsim_adapter.evaluate({
            "kind": "finfet_2d_dg",
            "fin_thickness_nm": 7.0,
            "oxide_thickness_nm": 1.0,
            "gate_length_nm": 14.0,
            "vg_min_V": 0.50,
            "vg_max_V": 1.00,
            "vg_steps": 6,
        })
        self.assertTrue(r["ok"], msg=f"DEVSIM FinFET failed: {r}")
        self.assertEqual(r["backend"], "DEVSIM")
        # Quantum confinement raises threshold voltage (Delta Vth > +20 mV)
        self.assertGreater(r["delta_vth_mV"], 20.0)
        self.assertLess(r["delta_vth_mV"], 300.0)
        # Bohm potential pushes electron centroid strictly inward away from Si/SiO2 interface
        self.assertGreater(r["centroid_quantum_nm"], r["centroid_classical_nm"] + 0.5)
        self.assertGreater(r["charge_reduction_pct"], 10.0)
        print(
            f"PASS devsim_finfet_2d_dg: Vth_cl={r['vth_classical_V']:.4f}V "
            f"Vth_qm={r['vth_quantum_V']:.4f}V dVth=+{r['delta_vth_mV']:.2f}mV "
            f"centroid={r['centroid_classical_nm']:.3f}->{r['centroid_quantum_nm']:.3f}nm "
            f"(+{r['centroid_shift_nm']:.3f}nm) Q_red={r['charge_reduction_pct']:.1f}%",
            flush=True,
        )

    def test_thinner_fin_has_stronger_quantum_vth_shift(self):
        r7 = devsim_adapter.evaluate({"kind": "finfet_2d_dg", "fin_thickness_nm": 7.0})
        r5 = devsim_adapter.evaluate({"kind": "finfet_2d_dg", "fin_thickness_nm": 5.0})
        self.assertTrue(r7["ok"] and r5["ok"])
        # Smaller fin thickness increases quantum confinement energy ~ 1/t_si^2 -> larger Delta Vth
        self.assertGreater(r5["delta_vth_mV"], r7["delta_vth_mV"])

    def test_negative_invalid_finfet_request(self):
        with self.assertRaises(ValueError):
            devsim_adapter.validate({"kind": "finfet_2d_dg", "fin_thickness_nm": 0.1})


if __name__ == "__main__":
    unittest.main()
