"""Numerical checks and integration checks for ideal workbench measurements."""
import contextlib
import io
import json
import math
from pathlib import Path
import tempfile
import unittest

import lab_exchange
from workbench_measurements import evaluate


HALL = {"mode": "gaussmeter", "field_t": [0.001, 0.002, 0.003], "axis": [3, 4, 0],
        "sensitivity_v_per_t": 20, "full_scale_t": 0.05, "zero_field_v": 2.5, "tare_v": 2.5}
RF = {"mode": "rf_generator", "carrier_hz": 1e6, "available_dbm": 0, "source_ohm": 50,
      "load_ohm": 50, "am_depth": 1, "tone_hz": 1e3}
DIODE = {"mode": "curve_tracer", "device": "diode", "saturation_a": 1e-12, "ideality": 1,
         "temperature_k": 300, "start_v": 0, "stop_v": 1, "samples": 11, "current_limit_a": 0.01}
NMOS = {"mode": "curve_tracer", "device": "nmos", "gate_v": [0, 1, 2, 3], "threshold_v": 1,
        "beta_a_per_v2": 0.02, "start_v": 0, "stop_v": 3, "samples": 7, "current_limit_a": 0.03}
CLAMP = {"mode": "current_clamp", "signed_currents_a": [2, -1.5], "transfer_t_per_a": 0.002,
         "sensitivity_v_per_t": 20, "full_scale_t": 0.05, "zero_field_v": 2.5, "tare_v": 2.5}
LUX = {"mode": "luxmeter", "intensity_cd": 1000, "distance_m": 2, "incidence_deg": 60}
SOUND = {"mode": "sound_meter", "pressure_pa": [1, -1, 1, -1], "sample_rate_hz": 8000}
TACH = {"mode": "tachometer", "pulse_times_s": [0, 0.25, 0.5, 0.75], "gate_s": 1,
        "pulses_per_rev": 2, "clock_hz": 1000}
CAMERA = {"mode": "thermal_camera", "grid_c": [[20, 20], [20, 100]], "background_c": 20,
          "emissivity": 0.8, "assumed_emissivity": 0.8}
SPOT = {"mode": "ir_spot", "temperature_c": 100, "target_diameter_m": 0.05, "distance_m": 1,
        "distance_to_spot": 10, "background_c": 20, "emissivity": 0.8, "assumed_emissivity": 0.8}
LCR = {"mode": "lcr", "frequency_hz": 1000, "real_ohm": 2, "imag_ohm": -10}
TDR = {"mode": "tdr", "round_trip_s": 1e-7, "velocity_factor": 0.66,
       "z0_ohm": 50, "reflection": 0.5}


def edge(a, b, r, **kw):
    return {"a": a, "b": b, "resistance_ohm": r, **kw}


def network(*edges):
    return {"mode": "continuity", "source": "A", "target": "B", "edges": list(edges)}


def p8(part="A", feedback="learn"):
    # Synthetic ideal phasors are regression inputs, not measurements in the lab.
    b = part == "B"
    v1, v2, phase = (10., 15.9155, -90.) if b else (20., 16.934, -32.14)
    scale, offset = (10., -.5) if b else (2., 0.)
    angles = [math.tau * i / 100 for i in range(200)]
    ch1 = [v1 * .5 * math.cos(a) for a in angles]
    ch2 = [v2 * .5 * math.cos(a + math.radians(phase)) for a in angles]
    trace = [x + (y if b else -y) for x, y in zip(ch1, ch2)]
    peak = max(trace) - min(trace)
    scope = dict(ch1_on=True, ch2_on=True, ch1_connected=True, ch2_connected=True,
                 aliased=False, xy_mode=False, fft_on=False, probe1="10x", probe2="10x",
                 coupling1=1, coupling2=1, screen_attn1=10, screen_attn2=10,
                 vdiv1=5, vdiv2=5, math_unit="V", math_mode=2 if b else 1,
                 math_a=1, math_b=2, invert1=False, invert2=b, earth_isolated=b,
                 dt=1e-7, sdiv=2e-5, sample_rate_hz=1e7, record_length=2000, ch1_freq=1e4,
                 ch1_vpp=v1, ch2_vpp=v2, phase_21_deg=phase, math_span=peak,
                 ch1_trace=ch1, ch2_trace=ch2, math_trace=trace,
                 cursors_on=True, cursor_source="MATH", cursor_status="valid", cursor_mode="BOTH",
                 cursor_dt=1e-4, cursor_freq_hz=1e4, cursor_dv=peak, cursor_delta=peak,
                 cursor_unit="V", cx1_div=-2, cx2_div=3,
                 cy1_div=min(trace)/scale+offset, cy2_div=max(trace)/scale+offset,
                 math_vdiv=scale, math_y=offset)
    return dict(mode="el2110_scope_math", part=part, feedback=feedback,
                capture=dict(ok=True, scope=scope))


class P8CaptureReview(unittest.TestCase):
    def test_both_phasors_and_exam_redaction(self):
        for part, target in (("A", 10.64), ("B", 18.7964)):
            learned = evaluate(p8(part))
            self.assertTrue(learned["passed"], learned)
            self.assertAlmostEqual(learned["nominal"]["mathVpp"], target, delta=.01)
            self.assertEqual(len(learned["guideSha256"]), 64)
            self.assertEqual(learned["hints"], [])
            exam = evaluate(p8(part, "exam"))
            self.assertTrue(exam["passed"])
            self.assertEqual(exam["passedChecks"], 10)
            for field in ("hints", "checks", "nominal", "guideSha256"):
                self.assertNotIn(field, exam)
            for field in ("emptyBenchVerified", "exportsVerified", "referenceParityVerified"):
                self.assertFalse(exam[field])

    def test_nonnominal_units_missing_ground_and_disconnected_channels(self):
        for fields in (dict(ch2_connected=False), dict(aliased=True), dict(ch1_on=1),
                       dict(math_unit="V²", math_mode=3), dict(math_span=None),
                       dict(math_a=2, math_b=1), dict(invert2=False), dict(earth_isolated=False),
                       dict(cursor_source="CH1"), dict(cursor_unit="V²"),
                       dict(cursor_dv=9.4141), dict(cursor_status="invalid_grid"),
                       dict(cursor_mode="X"), dict(cursor_delta=0), dict(cursor_freq_hz=0),
                       dict(fft_on=True), dict(math_unit="V2", math_mode=3),
                       dict(vdiv1=1), dict(probe1="1x"), dict(record_length=1000, sdiv=1e-5),
                       dict(ch1_vpp=float("nan")), dict(cy1_div=False), dict(sdiv=0)):
            with self.subTest(fields=fields):
                req = p8("B", "exam")
                req["capture"]["scope"].update(fields)
                result = evaluate(req)
                self.assertTrue(result["ok"])
                self.assertFalse(result["passed"])
                self.assertNotIn("hints", result)
                self.assertNotIn("checks", result)
                json.dumps(result, allow_nan=False)

    def test_trace_and_cursor_cross_checks(self):
        for change in ("scaled", "reversed", "nonfinite", "wrong_frequency", "shifted", "mixed"):
            with self.subTest(change=change):
                req = p8()
                sc = req["capture"]["scope"]
                if change == "scaled":
                    for k in ("ch1_trace", "ch2_trace", "math_trace"):
                        sc[k] = [v / 2 for v in sc[k]]
                elif change == "reversed":
                    for k in ("ch1_trace", "ch2_trace", "math_trace"):
                        sc[k].reverse()
                elif change == "nonfinite":
                    sc["math_trace"][19] = float("inf")
                elif change == "wrong_frequency":
                    for k in ("ch1_trace", "ch2_trace", "math_trace"):
                        sc[k] = [sc[k][2 * i % 200] for i in range(200)]
                elif change == "shifted":
                    sc["cy1_div"] += .5
                    sc["cy2_div"] += .5
                else:
                    sc["ch2_trace"][12] += .1
                result = evaluate(req)
                self.assertFalse(result["passed"])
                self.assertTrue(result["hints"])
                json.dumps(result, allow_nan=False)

    def test_invalid_envelope_and_negative_delta(self):
        for fields in (dict(part="C"), dict(feedback="show"), dict(capture={}), dict(fake=True)):
            self.assertFalse(evaluate({**p8(), **fields})["ok"])
        req = p8()
        sc = req["capture"]["scope"]
        sc["cy2_div"], sc["cy1_div"] = sc["cy1_div"], sc["cy2_div"]
        sc["cursor_dv"] *= -1
        sc["cursor_delta"] *= -1
        sc["cx1_div"], sc["cx2_div"] = sc["cx2_div"], sc["cx1_div"]
        sc["cursor_dt"] *= -1
        self.assertTrue(evaluate(req)["passed"])


def optical_meter():
    def comp(role, kind, a, b, value, **extra):
        return dict(id=role, kind=kind, a="H:"+a, b="H:"+b, actual=value, nominal=value,
                    pin_a_disc=False, pin_b_disc=False, failure="", lifted="", **extra)

    def wire(name, a, b):
        return dict(id=name, a=a, b="H:"+b)

    return {"mode": "el2110_lm3914", "state": {
        "psu": dict(on=True, ch1_on=True, ch2_on=True, mode=0, voltage=12, ch2_voltage=5.5,
                    ilimit=.5, ch2_ilimit=.5),
        "dmm": dict(mode="DCV", hold=False, rel=False, probe_r="H:1:6", probe_b="H:7:31"),
        "comps": [comp("sensor", "LM3914", "2:11", "2:31", 10, c="H:2:1", d="H:2:16",
                       e="H:2:21", param2=1),
                  comp("protection", "R", "4:6", "4:11", 39000),
                  comp("first", "R", "4:16", "4:21", 1210),
                  comp("second", "R", "3:21", "3:31", 8470),
                  comp("decoupling", "CP", "1:1", "1:31", 10e-6, rating_v=25)],
        "wires": [wire("P", "PSU_CH1_POS", "0:1"), wire("Q", "PSU_CH1_NEG", "0:31"),
                  wire("R", "PSU_CH2_POS", "0:6"), wire("S", "PSU_CH2_NEG", "5:31"),
                  wire("T", "H:4:31", "6:31")]}}


class Lm3914NativeReview(unittest.TestCase):
    def test_untrimmed_margin_is_not_a_false_positive(self):
        out = evaluate(optical_meter())
        self.assertTrue(out["ok"] and out["macroConnectivityVerified"])
        self.assertEqual(out["nominalWithoutAdjustmentV"], 10.)
        self.assertAlmostEqual(out["typical"]["referenceDemandV"], 10.87525)
        self.assertAlmostEqual(out["typical"]["headroomV"], -.37525)
        self.assertAlmostEqual(out["highDemandScenario"]["referenceDemandV"], 11.7364)
        self.assertFalse(out["checks"]["typicalReference"])
        self.assertIsNone(out["typical"]["idealLitAtSetpoint"])
        self.assertIsNone(out["typical"]["approxCurrentPerLedA"])
        self.assertFalse(out["thermalVerified"] or out["discreteLedWiringVerified"]
                         or out["referenceParityVerified"] or out["emptyBenchVerified"])

    def test_portable_supply_is_exclusive_and_never_read_from_idle_ch1(self):
        req = optical_meter()
        state = req["state"]
        state["psu"].update(ch1_on=False, voltage=17.)
        state["wires"] = state["wires"][2:]
        cell = dict(id="BATT1", kind="BATTERY", a="H:0:1", b="H:0:31", rating_a=2., param2=.25,
                    nominal=9., actual=9., failure="", lifted="", pin_a_disc=False, pin_b_disc=False)
        state["comps"].append(cell)
        state["dmm"].update(probe_r="H:4:6", probe_b="H:2:31")
        out = evaluate(req)
        self.assertTrue(out["ok"] and out["macroConnectivityVerified"])
        self.assertEqual(out["supply"]["kind"], "BATTERY")
        self.assertFalse(out["supply"]["measured"])
        self.assertAlmostEqual(out["typical"]["headroomV"], -3.37525)
        self.assertIsNone(out["typical"]["idealLitAtSetpoint"])
        cell.update(nominal=15., actual=15.)
        self.assertIsNone(evaluate(req)["typical"]["approxCurrentPerLedA"])
        cell["a"], cell["b"] = cell["b"], cell["a"]
        self.assertFalse(evaluate(req)["ok"])
        cell["a"], cell["b"] = cell["b"], cell["a"]
        state["psu"]["ch1_on"] = True
        self.assertFalse(evaluate(req)["ok"])
        state["psu"]["ch1_on"] = False
        state["wires"].append(dict(id="stale", a="PSU_POS", b="H:3:1"))
        self.assertFalse(evaluate(req)["ok"])

    def test_current_includes_internal_ladder(self):
        req = optical_meter()
        req["state"]["comps"][3]["actual"] = 7697.39194
        req["state"]["psu"]["ilimit"] = .05
        req["state"]["comps"].reverse()
        for wire in req["state"]["wires"]:
            wire["a"], wire["b"] = wire["b"], wire["a"]
        result = evaluate(req)
        typical = result["typical"]
        self.assertTrue(result["checks"]["typicalReference"])
        self.assertFalse(result["checks"]["highReferenceDomain"])
        self.assertAlmostEqual(typical["referenceDemandV"], 10.)
        self.assertAlmostEqual(typical["approxCurrentPerLedA"], 10*(1.28/1210 + 10/12000))
        self.assertFalse(typical["limitCoversTenLedSinksOnly"])
        self.assertEqual(typical["idealLitAtSetpoint"], 5)
        self.assertEqual(len(typical["idealThresholdsV"]), 10)

    def test_missing_inputs_faults_short_or_wrong_probe_are_rejected(self):
        for collection in ("wires", "comps"):
            for i in range(5):
                req = optical_meter()
                req["state"][collection].pop(i)
                with self.subTest(collection=collection, omitted=i):
                    self.assertFalse(evaluate(req)["ok"])
        for mutate in (lambda s: s["wires"][1].update(pin_a_disc=True),
                       lambda s: s["dmm"].update(low_jack=True),
                       lambda s: s["comps"][3].pop("actual"),
                       lambda s: s["comps"][3].update(actual=float("inf")),
                       lambda s: s["comps"][1].update(pin_a_disc=True),
                       lambda s: s["comps"][2].update(failure="short"),
                       lambda s: s["comps"][0].update(e="H:3:16"),
                       lambda s: s["comps"][4].update(a="H:1:31", b="H:1:1"),
                       lambda s: s["dmm"].update(probe_r="H:3:1"),
                       lambda s: s["psu"].update(ch1_on=False),
                       lambda s: s["wires"][0].update(b="H:2:1"),
                       lambda s: s["wires"][0].update(b="H:20:1"),
                       lambda s: s["wires"][2].update(b="H:3:1")):
            req = optical_meter()
            mutate(req["state"])
            with self.subTest(line=mutate.__code__.co_firstlineno):
                self.assertFalse(evaluate(req)["ok"])


class WorkbenchTests(unittest.TestCase):
    def measured(self, request):
        result = evaluate(request)
        json.dumps(result, allow_nan=False)
        self.assertTrue(result["ok"], result)
        return result

    def test_hall_projection_tare_and_overrange(self):
        reading = self.measured(HALL)
        self.assertAlmostEqual(reading["reading_gauss"], 22)
        self.assertAlmostEqual(reading["sensor_v"], 2.544)
        reversed_axis = self.measured(dict(HALL, axis=[-0.3, -0.4, 0]))
        self.assertAlmostEqual(reversed_axis["reading_t"], -0.0022)
        cross = self.measured(dict(HALL, axis=[2, -1, 0], tare_v=2.48))
        self.assertAlmostEqual(cross["projected_t"], 0)
        self.assertAlmostEqual(cross["reading_gauss"], 10)
        clipped = self.measured(dict(HALL, full_scale_t=0.001))
        self.assertTrue(clipped["overrange"])
        self.assertIsNone(clipped["reading_t"])
        self.assertIsNone(clipped["reading_gauss"])
        self.assertAlmostEqual(clipped["sensor_v"], 2.52)

    def test_rf_am_is_consistent_with_sampled_power_and_frequency(self):
        rf = self.measured(RF)
        self.assertEqual([x["frequency_hz"] for x in rf["spectrum"]], [999000, 1000000, 1001000])
        self.assertEqual([x["power_w"] for x in rf["spectrum"]], [0.00025, 0.001, 0.00025])
        # Independently integrate a whole modulation period without aliasing.
        samples = 8192
        carrier_v = math.sqrt(0.1)
        voltages = [carrier_v * (1 + math.cos(math.tau * i / samples))
                    * math.cos(math.tau * 1000 * i / samples) for i in range(samples)]
        self.assertAlmostEqual(max(voltages), rf["peak_envelope_v"])
        self.assertAlmostEqual(math.fsum(v * v for v in voltages) / samples / 50,
                               rf["load_power_w"], places=14)
        self.assertAlmostEqual(rf["load_dbm"], 10 * math.log10(1.5))

    def test_rf_cw_mismatch(self):
        cw = {k: v for k, v in RF.items() if k not in ("am_depth", "tone_hz")}
        rf = self.measured(dict(cw, load_ohm=150))
        self.assertEqual(len(rf["spectrum"]), 1)
        self.assertAlmostEqual(rf["delivery_ratio"], 0.75)
        self.assertAlmostEqual(rf["load_rms_v"] ** 2 / 150, 0.00075)

    def test_diode_tracer_compliance_clamps_voltage_not_just_current(self):
        points = self.measured(DIODE)["curves"][0]["points"]
        self.assertAlmostEqual(points[0]["current_a"], 0)
        self.assertAlmostEqual(points[5]["current_a"], 0.000250975, delta=1e-9)
        self.assertTrue(points[6]["limited"])
        self.assertAlmostEqual(points[-1]["voltage_v"], 0.5952643, delta=1e-6)
        self.assertAlmostEqual(points[-1]["current_a"], 0.01)
        extreme = self.measured(dict(DIODE, stop_v=100, temperature_k=1))
        self.assertTrue(extreme["curves"][0]["points"][-1]["limited"])

    def test_mos_tracer_regions_and_current_limit(self):
        low, threshold, normal, high = self.measured(NMOS)["curves"]
        for curve in (low, threshold):
            self.assertFalse(any(p["current_a"] for p in curve["points"]))
        self.assertAlmostEqual(normal["points"][1]["current_a"], 0.0075)
        self.assertAlmostEqual(normal["points"][-1]["current_a"], 0.01)
        point = high["points"][-1]
        self.assertTrue(point["limited"])
        self.assertAlmostEqual(point["voltage_v"], 1)
        self.assertAlmostEqual(point["current_a"], 0.03)
        self.assertAlmostEqual(point["power_w"], 0.03)
        huge = self.measured(dict(NMOS, current_limit_a=1e-12, gate_v=[100], beta_a_per_v2=1000))
        self.assertGreater(huge["curves"][0]["points"][-1]["voltage_v"], 0)

    def test_new_instruments_reject_inconsistent_parameters(self):
        bad = (dict(HALL, axis=[0, 0, 0]), dict(HALL, field_t=[1, 2]), dict(HALL, sensitivity_v_per_t=0),
               dict(HALL, axis=[1, 2, True]), dict(HALL, tare_v=math.nan),
               dict(RF, tone_hz=RF["carrier_hz"]), dict(RF, am_depth=0), dict(RF, am_depth=1.5),
               dict(RF, carrier_hz=1e11), dict(RF, load_ohm=0),
               dict(DIODE, samples=True), dict(DIODE, stop_v=0), dict(DIODE, samples=513),
               dict(DIODE, gate_v=[1]), dict(DIODE, current_limit_a=-1),
               dict(NMOS, gate_v=[2, 2]), dict(NMOS, gate_v=[]), dict(NMOS, gate_v=[math.inf]),
               dict(NMOS, gate_v=list(range(17))), dict(NMOS, threshold_v=math.nan))
        for request in bad:
            with self.subTest(request=request):
                self.assertFalse(evaluate(request)["ok"])

    def test_signed_hall_clamp_cancellation_polarity_and_saturation(self):
        self.assertAlmostEqual(self.measured(CLAMP)["reading_a"], 0.5)
        self.assertEqual(self.measured(dict(CLAMP, signed_currents_a=[3, -3]))["reading_a"], 0)
        self.assertAlmostEqual(self.measured(dict(CLAMP, transfer_t_per_a=0.01,
                                                  signed_currents_a=[-1, -1]))["reading_a"], -2)
        self.assertIsNone(self.measured(dict(CLAMP, signed_currents_a=[26]))["reading_a"])
        self.assertAlmostEqual(self.measured(dict(CLAMP, tare_v=2.48))["reading_a"], 1.0)

    def test_lux_distance_obliquity_and_relative_response(self):
        self.assertAlmostEqual(self.measured(LUX)["reading_lux"], 125)
        self.assertAlmostEqual(self.measured(dict(LUX, distance_m=1))["reading_lux"], 500)
        self.assertAlmostEqual(self.measured(dict(LUX, incidence_deg=0, relative_response=0.9))["reading_lux"], 225)
        self.assertEqual(self.measured(dict(LUX, incidence_deg=120))["reading_lux"], 0)

    def test_z_weighted_rms_reference_and_window(self):
        data = self.measured(SOUND)
        self.assertAlmostEqual(data["lz_eq_db"], 93.9794, delta=0.0001)
        self.assertAlmostEqual(data["duration_s"], 0.0005)
        self.assertAlmostEqual(self.measured(dict(SOUND, pressure_pa=[2e-5, -2e-5]))["lz_eq_db"], 0)
        self.assertIsNone(self.measured(dict(SOUND, pressure_pa=[0, 0]))["lz_eq_db"])
        sine = [math.sqrt(2) * math.sin(math.tau * i/16) for i in range(128)]
        self.assertAlmostEqual(self.measured(dict(SOUND, pressure_pa=sine))["pressure_rms_pa"], 1)

    def test_tachometer_gate_period_resolution_and_missing_pulse(self):
        data = self.measured(TACH)
        self.assertEqual(data["gated_rpm"], 120)
        self.assertEqual(data["period_rpm"], 120)
        self.assertEqual(data["resolution_rpm"], 30)
        missing = self.measured(dict(TACH, pulse_times_s=[0, 0.25, 0.75]))
        self.assertEqual(missing["longest_interval_s"], 0.5)
        self.assertEqual(missing["gated_rpm"], 90)
        empty = self.measured(dict(TACH, pulse_times_s=[]))
        self.assertTrue(empty["below_gate_resolution"])
        self.assertIsNone(empty["period_rpm"])

    def test_thermal_camera_and_spot_share_radiometric_mixing(self):
        image = self.measured(CAMERA)
        self.assertEqual((image["width"], image["height"]), (2, 2))
        self.assertAlmostEqual(image["image_c"][1][1], 100)
        self.assertAlmostEqual(image["image_c"][0][1], 20)
        quarter = self.measured(SPOT)
        expected = ((373.15**4 + 3 * 293.15**4) / 4)**0.25 - 273.15
        self.assertAlmostEqual(quarter["fill"], 0.25)
        self.assertAlmostEqual(quarter["reading_c"], expected)
        self.assertGreater(expected, 40)
        self.assertAlmostEqual(self.measured(dict(CAMERA, binning=2))["image_c"][0][0], expected)
        self.assertAlmostEqual(self.measured(dict(SPOT, distance_m=0.5))["reading_c"], 100)
        wrong = self.measured(dict(SPOT, assumed_emissivity=1, distance_m=0.5))
        self.assertLess(wrong["reading_c"], 100)
        cold = self.measured(dict(SPOT, assumed_emissivity=0.01, temperature_c=-180))
        self.assertTrue(cold["invalid_calibration"])
        self.assertIsNone(cold["reading_c"])

    def test_sensor_contract_rejects_inconsistent_units_and_times(self):
        cases = (dict(CLAMP, signed_currents_a=[False]), dict(CLAMP, signed_currents_a=[]),
                 dict(LUX, distance_m=0), dict(LUX, incidence_deg=181),
                 dict(SOUND, pressure_pa=[0]), dict(SOUND, pressure_pa=[math.inf, 0]),
                 dict(TACH, pulse_times_s=[0.5, 0.2]), dict(TACH, pulse_times_s=[1]),
                 dict(TACH, pulse_times_s=[0.001, 0.0018]), dict(TACH, pulses_per_rev=True),
                 dict(CAMERA, binning=3), dict(CAMERA, grid_c=[[1, 2], [3]]),
                 dict(CAMERA, grid_c=[[-273.15, 0], [0, 1]]), dict(SPOT, distance_to_spot=0),
                 dict(SPOT, assumed_emissivity=0))
        for req in cases:
            with self.subTest(req=req):
                self.assertFalse(evaluate(req)["ok"])

    def test_capacitive_series_fit(self):
        result = self.measured(dict(LCR, imag_ohm=-159.15494309189535))
        self.assertEqual(result["kind"], "capacitive")
        self.assertEqual(result["esr_ohm"], 2.0)
        self.assertAlmostEqual(result["capacitance_f"], 1e-6, places=15)
        self.assertIsNone(result["inductance_h"])
        self.assertAlmostEqual(result["quality_factor"], 79.57747154595)
        self.assertAlmostEqual(result["magnitude_ohm"], math.hypot(2, 159.15494309189535))
        self.assertLess(result["phase_deg"], 0)

    def test_inductor_resistor_and_short(self):
        coil = self.measured(dict(LCR, imag_ohm=2 * math.pi, real_ohm=0))
        self.assertAlmostEqual(coil["inductance_h"], 0.001)
        self.assertIsNone(coil["capacitance_f"])
        self.assertEqual(coil["phase_deg"], 90)
        self.assertIsNone(coil["quality_factor"])
        self.assertEqual(coil["quality_state"], "unbounded")
        resistor = self.measured(dict(LCR, imag_ohm=0))
        self.assertEqual(resistor["kind"], "resistive")
        self.assertEqual(resistor["quality_factor"], 0)
        self.assertEqual(resistor["phase_deg"], 0)
        short = self.measured(dict(LCR, real_ohm=0, imag_ohm=0))
        self.assertEqual(short["kind"], "short")
        self.assertIsNone(short["phase_deg"])
        self.assertEqual(short["quality_state"], "undefined")

    def test_tdr_time_is_round_trip(self):
        result = self.measured(TDR)
        self.assertEqual(result["kind"], "mismatch")
        self.assertAlmostEqual(result["distance_m"], 9.893151114)
        self.assertAlmostEqual(result["load_ohm"], 150)
        negative = self.measured(dict(TDR, reflection=-1 / 3))
        self.assertAlmostEqual(negative["load_ohm"], 25)

    def test_tdr_end_conditions(self):
        for reflection, kind, ohms in ((1, "open", None), (-1, "short", 0), (0, "matched", 50)):
            result = self.measured(dict(TDR, reflection=reflection))
            self.assertEqual(result["kind"], kind)
            self.assertEqual(result["load_ohm"], ohms)
            self.assertEqual(result["distance_m"] is None, reflection == 0)

    def test_contacts_series_parallel_and_threshold(self):
        serial = network(edge("A", "X", 1.8, contact_ohm=0.2), edge("X", "B", 8))
        result = self.measured(serial)
        self.assertAlmostEqual(result["resistance_ohm"], 10)
        self.assertFalse(result["continuity"])
        self.assertTrue(self.measured(dict(serial, threshold_ohm=10.1))["continuity"])
        serial["edges"].append(edge("A", "B", 10))
        parallel = self.measured(serial)
        self.assertAlmostEqual(parallel["resistance_ohm"], 5)
        self.assertTrue(parallel["continuity"])

    def test_unbalanced_bridge_is_not_shortest_path(self):
        # At A=1V and B=0V, X=4/7 V and Y=3/7 V; input current is 5/7 A.
        bridge = [edge("A", "X", 1), edge("X", "B", 2), edge("A", "Y", 2),
                  edge("Y", "B", 1), edge("X", "Y", 1), edge("A", "dangling", 0.1),
                  edge("unused", "floating", 7)]
        for edges in (bridge, list(reversed(bridge))):
            self.assertAlmostEqual(self.measured(network(*edges))["resistance_ohm"], 1.4)

    def test_open_short_and_ideal_jumpers(self):
        cable = network(edge("A", "X", 0), edge("X", "Y", 5), edge("Y", "B", 0))
        self.assertEqual(self.measured(cable)["resistance_ohm"], 5)
        cable["edges"][1]["state"] = "open"
        disconnected = self.measured(cable)
        self.assertFalse(disconnected["continuity"])
        self.assertEqual(disconnected["kind"], "open")
        self.assertIsNone(disconnected["resistance_ohm"])
        cable["edges"][1]["state"] = "short"
        shorted = self.measured(cable)
        self.assertEqual(shorted["kind"], "short")
        self.assertEqual(shorted["resistance_ohm"], 0)
        self.assertTrue(shorted["continuity"])

    def test_copper_lead_and_contact_from_materials_model(self):
        bar = {"materialId": "mat_copper", "lengthM": 1, "areaM2": 1e-6, "tempC": 20}
        wire = {"a": "A", "b": "B", "conductor": bar, "contact_ohm": 0.2}
        cold = self.measured(network(wire))
        self.assertAlmostEqual(cold["resistance_ohm"], 0.2168)
        bar["tempC"] = 45
        self.assertGreater(self.measured(network(wire))["resistance_ohm"], 0.2168)
        for bad in (dict(wire, resistance_ohm=1), dict(wire, conductor={}),
                    dict(wire, conductor=dict(bar, materialId="not-a-material"))):
            self.assertFalse(evaluate(network(bad))["ok"])

    def test_intermittent_contact_snapshot_windows(self):
        lead = edge("A", "B", 0.2, open_windows_s=[[0.01, 0.02], [1, 1.5]])
        self.assertFalse(evaluate(network(lead))["ok"])
        for t, closed in ((0, True), (0.01, False), (0.02, True), (1.1, False), (0.01, False)):
            sample = self.measured(dict(network(lead), time_s=t))
            self.assertEqual(sample["time_s"], t)
            self.assertEqual(sample["continuity"], closed)
        for bad in ([[1, 1]], [[0.5, 1], [0.8, 1.5]], [[True, 1]], [[1]], [], None):
            net = network(dict(lead, open_windows_s=bad))
            self.assertFalse(evaluate(dict(net, time_s=1))["ok"])

    def test_reject_invalid_requests_and_nonfinite_values(self):
        for request in (None, {}, {"mode": []}, dict(LCR, real_ohm=-1),
                        dict(LCR, frequency_hz=0), dict(LCR, imag_ohm=True),
                        dict(LCR, real_ohm=float("nan")), dict(LCR, imag_ohm=1e-320),
                        dict(LCR, real_ohm=10**1000), dict(TDR, velocity_factor=1.2),
                        dict(TDR, round_trip_s=-1), dict(TDR, reflection=1.2),
                        dict(TDR, z0_ohm=0), dict(TDR, velocity_factor=float("inf")),
                        dict(TDR, unsupported=1), network(), network(edge("A", "X", 0)),
                        network(edge("A", "B", -1)), network(edge("A", "B", 1, state="oops")),
                        network(edge("A", "B", 1, contact_ohm=-1)),
                        network(edge("A", "B", 1, unknown=1)), network(edge("", "B", 1)),
                        network(*([edge("A", "B", 1)] * 257)),
                        network(*(edge("A", str(i), 1) for i in range(64)))):
            with self.subTest(request=request):
                result = evaluate(request)
                self.assertFalse(result["ok"])
                self.assertTrue(result["error"])
                json.dumps(result, allow_nan=False)

    def test_lab_exchange_entry_for_all_modes_and_failure(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "measurement.json"
            for request in (LCR, TDR, HALL, RF, DIODE, NMOS, CLAMP, LUX, SOUND, TACH, CAMERA, SPOT,
                            p8(), p8("B", "exam"), optical_meter(),
                            network(edge("A", "B", 3)), dict(TDR, reflection=2)):
                path.write_text(json.dumps(request), encoding="utf-8")
                stdout = io.StringIO()
                with contextlib.redirect_stdout(stdout):
                    code = lab_exchange.main(["model", "workbench", str(path)])
                response = json.loads(stdout.getvalue())
                self.assertEqual(response["domain"], "workbench")
                self.assertEqual(response["result"], evaluate(request))
                self.assertEqual(code, 0 if response["ok"] else 1)
