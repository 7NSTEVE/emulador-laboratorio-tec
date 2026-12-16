"""Exercise the real material store and its 1D sample consumer, including incomplete data."""
import json
import math
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

if __name__ == "__main__":
    sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools" / "tec_v3"))

import material_properties as material


class MaterialPropertiesTest(unittest.TestCase):
    def setUp(self):
        self.data = json.loads(material.DATABASE.read_text(encoding="utf-8-sig"))
        self.bar = dict(materialId="mat_copper", lengthM=0.1, areaM2=1e-6, tempC=25.0)

    def evaluate_fixture(self, request):
        # Alter only the in-memory document; never replace the shared database.
        with patch.object(material, "DATABASE") as path:
            path.read_text.return_value = json.dumps(self.data)
            return material.evaluate(request)

    def test_public_model_entry_point(self):
        root = Path(__file__).resolve().parents[2]
        with tempfile.TemporaryDirectory(dir=root / "build" if (root / "build").is_dir() else None) as folder:
            source = Path(folder) / "sample.json"
            source.write_text(json.dumps(self.bar), encoding="utf-8")
            command = [sys.executable, "-B", "-X", "utf8", str(root / "tools/tec_v3/lab_exchange.py"),
                       "model", "materials", str(source)]
            output = subprocess.run(command, cwd=root, capture_output=True, check=True, timeout=20)
            envelope = json.loads(output.stdout.decode("utf-8"))
            self.assertTrue(envelope["ok"])
            self.assertEqual(envelope["domain"], "materials")
            self.assertEqual(envelope["result"], material.evaluate(self.bar))
            thermal = {"model": "solder_phase", "reference": "Sn60Pb40",
                       "profile": [[0, 180], [20, 200], [40, 180]]}
            source.write_text(json.dumps(thermal), encoding="utf-8")
            result = json.loads(subprocess.run(command, cwd=root, capture_output=True,
                                               check=True, timeout=20).stdout)["result"]
            self.assertAlmostEqual(result["timeInStateS"]["mixed"], 14.0)
            self.assertFalse(result["referenceParityVerified"])

    def test_real_inventory_and_units(self):
        rows = self.data["materials"]
        self.assertGreaterEqual(len(rows), 47)
        self.assertEqual(len(rows), len({row["id"] for row in rows}))
        for row in rows:
            with self.subTest(material=row["id"]):
                sample = material.evaluate({"materialId": row["id"]})
                self.assertEqual(sample["missingProperties"], [])
                self.assertEqual(sample["units"], material.UNITS)
                self.assertEqual(sample["properties"], {k: row[k] for k in material.UNITS})
                self.assertEqual(sample["provenance"], row["provenance"])
                self.assertNotIn("massKg", sample)
                json.dumps(sample, allow_nan=False)

    def test_copper_si_units(self):
        sample = material.evaluate(self.bar)
        self.assertAlmostEqual(sample["massKg"], 0.000896, places=12)
        self.assertAlmostEqual(sample["heatCapacityJPerK"], 0.34496, places=12)
        self.assertAlmostEqual(sample["deltaLengthM"], 8.25e-6, places=12)
        self.assertAlmostEqual(sample["resistanceOhm"], 0.001713012, places=12)
        self.assertAlmostEqual(sample["thermalResistanceKPerW"], 100000 / 401)
        self.assertEqual(sample["properties"]["dielectricStrengthVmm"], 0)
        self.assertLess(sample["properties"]["relativePermeability"], 1)

    def test_conductors_and_resistors_scale_with_geometry(self):
        for row in self.data["materials"]:
            if row["family"] not in ("conductors", "resistive"):
                continue
            with self.subTest(material=row["id"]):
                request = dict(self.bar, materialId=row["id"])
                bar = material.evaluate(request)
                thick = material.evaluate(dict(request, areaM2=2e-6))
                self.assertGreater(bar["resistanceOhm"], 0)
                self.assertAlmostEqual(bar["resistanceOhm"] / thick["resistanceOhm"], 2)
                self.assertAlmostEqual(bar["massKg"] / thick["massKg"], 0.5)
                self.assertAlmostEqual(bar["thermalResistanceKPerW"] / thick["thermalResistanceKPerW"], 2)

    def test_thermal_interface_and_non_ohmic_materials(self):
        for ident in ("mat_thermal_paste", "mat_thermal_pad", "mat_graphite", "mat_aluminum_6061", "mat_copper"):
            with self.subTest(material=ident):
                sample = material.evaluate(dict(materialId=ident, lengthM=0.001, areaM2=1e-4))
                self.assertGreater(sample["thermalResistanceKPerW"], 0)
                self.assertEqual(sample["deltaLengthM"], 0)
                if ident == "mat_thermal_pad":
                    self.assertAlmostEqual(sample["thermalResistanceKPerW"], 10 / 6)
        for ident in ("mat_thermal_pad", "mat_silicon", "mat_fr4"):
            sample = material.evaluate(dict(self.bar, materialId=ident))
            self.assertNotIn("resistanceOhm", sample)
            self.assertIn("resistanceOmitted", sample)

    def test_never_fill_missing_properties(self):
        row = next(r for r in self.data["materials"] if r["id"] == self.bar["materialId"])
        del row["tempCoeffPerK"]
        row["densityKgM3"] = None
        del row["ctePpmK"]
        del row["thermalConductivityWmK"]
        result = self.evaluate_fixture(self.bar)
        self.assertEqual(set(result["missingProperties"]),
                         {"tempCoeffPerK", "densityKgM3", "ctePpmK", "thermalConductivityWmK"})
        for key in ("resistanceOhm", "massKg", "heatCapacityJPerK", "deltaLengthM", "thermalResistanceKPerW"):
            self.assertNotIn(key, result)
        cold = self.evaluate_fixture(dict(self.bar, tempC=20))
        self.assertAlmostEqual(cold["resistanceOhm"], 0.00168)
        del row["resistivityOhmM"]
        self.assertNotIn("resistanceOhm", self.evaluate_fixture(dict(self.bar, tempC=20)))

    def test_bad_data_or_ambiguous_sample(self):
        with patch.dict(self.data["units"], densityKgM3="g/cm3"):
            with self.assertRaises(ValueError):
                self.evaluate_fixture(self.bar)
        row = next(r for r in self.data["materials"] if r["id"] == self.bar["materialId"])
        for key, value in (("densityKgM3", -1), ("thermalConductivityWmK", 0),
                           ("provenance", ""), ("resistivityOhmM", float("nan"))):
            with self.subTest(key=key), patch.dict(row, {key: value}), self.assertRaises(ValueError):
                self.evaluate_fixture(self.bar)
        self.data["materials"].append(row)
        with self.assertRaises(ValueError):
            self.evaluate_fixture(self.bar)

    def test_parallel_plate_grounded_in_dielectric_store(self):
        sample = dict(materialId="mat_mica", model="parallel_plate", lengthM=1e-3,
                      areaM2=0.01, voltageV=-10)
        cap = material.evaluate(sample)
        self.assertAlmostEqual(cap["capacitanceF"] * 1e12, 531.251269, places=5)
        self.assertAlmostEqual(cap["chargeC"], -10 * cap["capacitanceF"], places=16)
        self.assertAlmostEqual(cap["storedEnergyJ"], -5 * cap["chargeC"], places=16)
        self.assertEqual(cap["fieldVPerM"], -10000)
        self.assertFalse(cap["exceedsStrength"])
        # A gas does not satisfy the solid bar assumption, but may fill a capacitor.
        air = material.evaluate(dict(sample, materialId="mat_air", voltageV=20000))
        self.assertTrue(air["exceedsStrength"])
        self.assertAlmostEqual(cap["capacitanceF"] / air["capacitanceF"], 6 / 1.00059)

    def test_closed_core_feeds_hall_probe_consistently(self):
        from workbench_measurements import evaluate as readout
        sample = dict(materialId="mat_ferrite_mnzn", model="closed_core", lengthM=0.1,
                      areaM2=1e-4, turns=100, currentA=0.001)
        core = material.evaluate(sample)
        self.assertAlmostEqual(core["fieldAPerM"], 1)
        self.assertAlmostEqual(core["inductanceH"], 0.0289026524, places=9)
        self.assertAlmostEqual(100 * core["fluxWb"], core["inductanceH"] * 0.001, places=15)
        self.assertAlmostEqual(core["storedEnergyJ"], 50 * core["fluxWb"] * 0.001, places=15)
        hall = readout({"mode": "gaussmeter", "field_t": [0, 0, core["fluxDensityT"]],
                        "axis": [0, 0, -1], "sensitivity_v_per_t": 10, "full_scale_t": 0.1,
                        "zero_field_v": 1.5, "tare_v": 1.5})
        self.assertTrue(hall["ok"])
        self.assertAlmostEqual(hall["reading_gauss"], -28.9026524, places=6)
        reversed_core = material.evaluate(dict(sample, currentA=-0.001))
        self.assertAlmostEqual(reversed_core["fluxWb"], -core["fluxWb"], places=15)
        self.assertEqual(reversed_core["storedEnergyJ"], core["storedEnergyJ"])

    def test_field_models_do_not_fill_missing_properties_or_mix_units(self):
        req = dict(materialId="mat_mica", model="parallel_plate", lengthM=1e-3, areaM2=0.01, voltageV=10)
        core = dict(materialId="mat_silicon_steel", model="closed_core", lengthM=0.1, areaM2=1e-4,
                    turns=100, currentA=1)
        for bad in (dict(req, materialId="mat_copper"), dict(req, tempC=300), dict(req, voltageV=float("inf")),
                    dict(req, lengthM=0), dict(req, model="unknown"), dict(core, materialId="mat_mica"),
                    dict(core, turns=True), dict(core, turns=0), dict(core, currentA=1e308)):
            with self.subTest(request=bad), self.assertRaises(ValueError):
                material.evaluate(bad)
        for sample, prop in ((req, "relativePermittivity"), (core, "relativePermeability")):
            row = next(r for r in self.data["materials"] if r["id"] == sample["materialId"])
            with patch.dict(row, {prop: None}), self.assertRaises(ValueError):
                self.evaluate_fixture(sample)

    def test_installed_package_library_matches_independent_footprint_reader(self):
        from test_kicad_footprint_cli import KICAD_CLI, children, sexpr
        import hashlib
        import os
        override = os.environ.get("KICAD10_FOOTPRINT_DIR")
        if not KICAD_CLI and not override:
            self.skipTest("Requires KiCad 10 example geometry")
        root = Path(override) if override else Path(KICAD_CLI).resolve().parents[1] / "share/kicad/footprints"
        if not root.is_dir():
            self.skipTest("No KiCad library on this machine")
        data = json.loads((material.DATABASE.parent / "expansion/materials.json").read_bytes())
        rows = [row for row in data["items"] if row.get("footprintExamples")]
        self.assertGreaterEqual(len(rows), 6)
        examples = {key: value for row in rows for key, value in row["footprintExamples"].items()}
        self.assertGreaterEqual(len(examples), 34)
        self.assertEqual(len(examples), len(set(examples.values())))
        with patch.dict(os.environ, KICAD10_FOOTPRINT_DIR=str(root)):
            for ref, identifier in examples.items():
                with self.subTest(reference=ref):
                    library, name = identifier.split(":")
                    file = root / (library + ".pretty") / (name + ".kicad_mod")
                    raw_pads = children(sexpr(file, "footprint"), "pad")
                    sample = material.evaluate({"model": "footprint", "reference": ref})
                    self.assertEqual(sample["sourceSha256"], hashlib.sha256(file.read_bytes()).hexdigest())
                    self.assertEqual(sample["footprintId"], identifier)
                    self.assertEqual(sample["terminals"], sorted({p[1] for p in raw_pads if p[1]}))
                    self.assertGreater(sample["minimumPinCenterDistanceMm"], 0)
                    self.assertEqual(len(raw_pads), len(sample["pads"]))
                    for raw, pad in zip(raw_pads, sample["pads"]):
                        self.assertEqual(raw[1:4], [pad["pin"] or "", pad["type"], pad["shape"]])
                        self.assertEqual(children(raw, "layers")[0][1:], pad["layers"])
                        at = children(raw, "at")[0][1:]
                        self.assertEqual(list(map(float, at[:2])), [pad["xMm"], pad["yMm"]])
                        self.assertEqual(float(at[2]) % 360 if len(at) > 2 else 0, pad["angleDeg"])
                        self.assertEqual(list(map(float, children(raw, "size")[0][1:])),
                                         [pad["widthMm"], pad["heightMm"]])
                        drills = children(raw, "drill")
                        self.assertEqual(float(drills[0][1]) if drills else None, pad["drillMm"])
            # Exposed pad, isolated paste apertures, repeated tab and missing BGA ball.
            inspect = lambda ref: material.evaluate({"model": "footprint", "reference": ref})
            self.assertEqual(len(inspect("QFN")["terminals"]), 13)
            self.assertTrue(any(not p["pin"] and p["layers"] == ["F.Paste"] for p in inspect("QFN")["pads"]))
            self.assertEqual(sum(p["pin"] == "2" for p in inspect("DPAK")["pads"]), 2)
            self.assertNotIn("A1", inspect("BGA")["terminals"])
            self.assertAlmostEqual(inspect("DIP")["minimumPinCenterDistanceMm"], 2.54)
            self.assertAlmostEqual(inspect("0603")["minimumPinCenterDistanceMm"], 1.65)
            for part in ("1N4001G", "1N4004", "74LS08N", "74LS32N", "74LS04N"):
                with self.subTest(bomPart=part):
                    item = material.evaluate(dict(model="bom_footprint", reference=part,
                                                  xMm=15.4, yMm=-3.2, rotationDeg=213))
                    pins = {p["pin"]: p["signal"] for p in item["pads"]}
                    self.assertFalse(item["referenceParityVerified"])
                    if part.startswith("1N"):
                        self.assertEqual(pins, {"1": "K", "2": "A"})
                        self.assertAlmostEqual(item["leadPitchMm"], 10.16)
                        for contact in item["pads"]:
                            self.assertAlmostEqual(contact["diametralClearanceMm"], contact["drillMm"] - .86)
                    else:
                        self.assertEqual((pins["7"], pins["14"]), ("GND", "VCC"))
                        self.assertEqual(pins["2"], "1Y" if part == "74LS04N" else "1B")
                        self.assertAlmostEqual(item["leadPitchMm"], 2.54)
                        self.assertAlmostEqual(item["rowSpacingMm"], 7.62)
                        self.assertIsNone(item["fitsNominalDrill"])

    def test_no_bom_footprint_substitution_or_injected_pins(self):
        for args in ({"reference": "74LS384N"}, {"reference": "74LS86N"},
                     {"reference": "74LS374N"}, {"reference": "1N4004", "pinMap": {"1": "A", "2": "K"}},
                     {"reference": "1N4004", "wireDiameterMm": .1}):
            with self.subTest(args=args), self.assertRaises(ValueError):
                material.evaluate(dict(model="bom_footprint", **args))

    def test_footprint_transform_maps_drill_and_signals_without_library(self):
        import os
        import lab_exchange
        text = ('(footprint "SIP-8_19x3mm_P2.54mm" '
                '(pad "1" thru_hole rect (at 0 0) (size 2 2) (drill 0.8) (layers "*.Cu" "*.Mask")) '
                '(pad "2" thru_hole oval (at 2.54 0 90) (size 2 3) (drill 0.9) (layers "*.Cu" "*.Mask")))')
        request = dict(model="footprint", reference="SIP", rotationDeg=90, xMm=10, yMm=10,
                       pinMap={"1": "GND", "2": "OUT"}, wireDiameterMm=0.75)
        folder = material.DATABASE.parents[2] / "build"
        with tempfile.TemporaryDirectory(dir=folder if folder.is_dir() else None) as temp, \
                patch.dict(os.environ, KICAD10_FOOTPRINT_DIR=temp):
            lib = Path(temp) / "Package_SIP.pretty"
            lib.mkdir()
            path = lib / "SIP-8_19x3mm_P2.54mm.kicad_mod"
            path.write_text(text, encoding="utf-8")
            query = Path(temp) / "input.json"
            query.write_text(json.dumps(request), encoding="utf-8")
            sample = lab_exchange.model_action("materials", query)["result"]
            self.assertTrue(sample["fitsNominalDrill"])
            self.assertEqual(sample["pads"][1]["signal"], "OUT")
            self.assertAlmostEqual(sample["pads"][0]["diametralClearanceMm"], 0.05)
            self.assertAlmostEqual(sample["pads"][1]["xMm"], 10)
            self.assertAlmostEqual(sample["pads"][1]["yMm"], 7.46)
            self.assertEqual(sample["pads"][1]["angleDeg"], 180)
            self.assertFalse(material.evaluate(dict(request, wireDiameterMm=0.8))["fitsNominalDrill"])
            for bad in (dict(request, reference="../SIP"), dict(request, rotationDeg=True),
                        dict(request, wireDiameterMm=-1), dict(request, pinMap={"1": "A"}),
                        dict(request, pinMap={"1": "", "2": "B"}), dict(request, pinMap=[])):
                with self.subTest(request=bad), self.assertRaises(ValueError):
                    material.evaluate(bad)
            for bad_file in (text[:-1], text + ")", text.replace("SIP-8", "wrong"), text.replace("0.9", "-1")):
                path.write_text(bad_file, encoding="utf-8")
                with self.assertRaises(ValueError):
                    material.evaluate(request)

    def test_thermal_stack_all_contact_drops_balance(self):
        # Copper + TIM pad + copper: 2 x 0.1 mm of Cu and 1 mm of 6 W/(m K) pad.
        copper = {"materialId": "mat_copper", "thicknessM": .0001}
        pad = {"materialId": "mat_thermal_pad", "thicknessM": .001}
        req = {"model": "thermal_stack", "layers": [copper, pad, copper], "areaM2": .0001,
               "powerW": 2., "sinkC": 25., "contactsKPerW": [.1, .2, .3, .4]}
        out = material.evaluate(req)
        resistance = 2/401 + 10/6 + 1
        self.assertAlmostEqual(out["thermalResistanceKPerW"], resistance)
        self.assertAlmostEqual(out["sourceC"], 25 + 2 * resistance)
        self.assertAlmostEqual(out["heatFluxWm2"], 20000)
        self.assertEqual(out["contactDropsK"], [.2, .4, .6, .8])
        previous = out["sourceC"]
        for i, row in enumerate(out["layers"]):
            self.assertAlmostEqual(previous - row["hotFaceC"], out["contactDropsK"][i])
            self.assertAlmostEqual(row["hotFaceC"] - row["coldFaceC"], row["layerDropK"])
            self.assertAlmostEqual(row["layerDropK"] * row["thermalConductivityWmK"] /
                                   row["thicknessM"], out["heatFluxWm2"], places=7)
            self.assertTrue(row["provenance"])
            previous = row["coldFaceC"]
        self.assertAlmostEqual(previous - out["sinkC"], .8)
        zero = material.evaluate(dict(req, powerW=0))
        self.assertEqual(zero["sourceC"], 25.)
        self.assertTrue(all(r["hotFaceC"] == r["coldFaceC"] == 25 for r in zero["layers"]))

    def test_thermal_stack_rejects_invalid_or_out_of_scope_layers(self):
        layer = {"materialId": "mat_thermal_paste", "thicknessM": .00005}
        req = {"model": "thermal_stack", "layers": [layer], "areaM2": .0001,
               "powerW": 1., "sinkC": 25., "contactsKPerW": [0., 0.]}
        self.assertGreater(material.evaluate(req)["sourceC"], 25)
        for delta in (dict(contactsKPerW=[0]), dict(contactsKPerW=[-1, 0]), dict(powerW=True),
                      dict(powerW=-1), dict(powerW=1e308), dict(powerW=float("nan")), dict(areaM2=0),
                      dict(sinkC=-273.15), dict(sinkC=200.), dict(thicknessMm=.1),
                      dict(layers=[]), dict(layers=[layer]*65, contactsKPerW=[0.]*66),
                      dict(layers=[dict(layer, thicknessM=0)]), dict(layers=[dict(layer, materialId="mat_ipa")]),
                      dict(layers=[dict(layer, materialId="mat_electrolyte_liion")])):
            with self.subTest(delta=delta), self.assertRaises(ValueError):
                material.evaluate(dict(req, **delta))
        sample = next(r for r in self.data["materials"] if r["id"] == "mat_thermal_paste")
        del sample["thermalConductivityWmK"]
        with self.assertRaises(ValueError):
            self.evaluate_fixture(req)

    def test_chart_phase_boundaries_and_linear_profile(self):
        req = {"model": "solder_phase", "reference": "Sn60Pb40"}
        for temp, state in ((182, "solid"), (183, "solidus"), (186, "mixed"),
                            (190, "liquidus"), (191, "liquid")):
            out = material.evaluate(dict(req, tempC=temp))
            self.assertEqual(out["phase"], state)
            self.assertFalse(out["referenceParityVerified"])
            self.assertNotIn("liquidFraction", out)
            self.assertEqual(out["source"]["manufacturer"], "Kester")
        out = material.evaluate(dict(req, profile=[[0, 180], [15, 195], [20, 190],
                                                    [24, 190], [34, 180]]))
        for state, seconds in (("solid", 6), ("mixed", 14), ("liquid", 10), ("liquidus", 4)):
            self.assertAlmostEqual(out["timeInStateS"][state], seconds)
        self.assertEqual(out["durationS"], 34)
        self.assertEqual(out["peakC"], 195)
        eutectic = material.evaluate(dict(req, reference="Sn63Pb37",
                                          profile=[[1, 180], [4, 183], [8, 183], [10, 185]]))
        self.assertEqual(eutectic["timeInStateS"]["mixed"], 0)
        self.assertEqual(eutectic["timeInStateS"]["eutectic_boundary"], 4)
        self.assertEqual(eutectic["durationS"], 9)
        sac = material.evaluate(dict(req, reference="SAC305", tempC=218))
        self.assertEqual((sac["phase"], sac["solidusC"], sac["liquidusC"]), ("mixed", 217, 220))
        self.assertEqual(sac["composition"], "Sn96.5Ag3Cu0.5")

    def test_no_phase_interpretation_without_supported_composition_and_time(self):
        req = {"model": "solder_phase", "reference": "Sn60Pb40"}
        for invalid in ({"tempC": -273.15}, {"tempC": True}, {"tempC": math.nan},
                        {"tempC": 186, "reference": "SnBi"}, {"profile": [[0, 175]]},
                        {"profile": [[1, 180], [1, 200]]}, {"profile": [[1], [3, 190]]},
                        {"profile": [[0, 180], [1, 200]], "tempC": 186}):
            with self.subTest(invalid=invalid), self.assertRaises(ValueError):
                material.evaluate(dict(req, **invalid))

    def test_sensible_heat_is_signed_bounded_and_never_latent_heat(self):
        req = {"model": "sensible_heat", "materialId": "mat_copper", "massKg": .002,
               "initialC": 20., "finalC": 25.}
        self.assertAlmostEqual(material.evaluate(req)["sensibleHeatJ"], 3.85)
        self.assertAlmostEqual(material.evaluate(dict(req, initialC=30))["sensibleHeatJ"], -3.85)
        self.assertEqual(material.evaluate(dict(req, initialC=25))["sensibleHeatJ"], 0.)
        for row in self.data["materials"]:
            if row["family"] == "solders":
                sample = dict(req, materialId=row["id"])
                self.assertAlmostEqual(material.evaluate(sample)["sensibleHeatJ"], row["specificHeatJkgK"]*.01)
                with self.assertRaisesRegex(ValueError, "fase"):
                    material.evaluate(dict(sample, finalC=row["meltingPointC"]))
        for delta in (dict(massKg=0), dict(massKg=False), dict(finalC=-274), dict(initialC=1100),
                      dict(initialC=float("inf")), dict(materialId="mat_air"),
                      dict(materialId="mat_electrolyte_liion"), dict(extra=0)):
            with self.subTest(delta=delta), self.assertRaises(ValueError):
                material.evaluate(dict(req, **delta))

    def test_bad_requests(self):
        for request in (None, {}, {"materialId": "absent"}, {"materialId": "mat_copper", "tempC": 25},
                        dict(self.bar, tempC=-273.15), dict(self.bar, tempC=1100), dict(self.bar, areaM2=0),
                        dict(self.bar, areaM2=-1), dict(self.bar, areaM2=False),
                        dict(self.bar, materialId="mat_ipa"), dict(self.bar, lengthM="1"),
                        dict(self.bar, tempC=float("inf")), dict(self.bar, areaM2=1e-312),
                        dict(self.bar, lengthM=10**600), dict(self.bar, lengthM=1e308, areaM2=1e308),
                        dict(self.bar, lengthMM=1)):
            with self.subTest(request=request), self.assertRaises(ValueError):
                material.evaluate(request)


if __name__ == "__main__":
    unittest.main()
