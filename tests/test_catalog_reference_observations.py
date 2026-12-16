#!/usr/bin/env python3
"""Unit & integration tests for Catalog v4 commercial reference parity infrastructure (Phase 0 & A1)."""
from __future__ import annotations

import copy
import hashlib
from itertools import permutations
import json
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
for p in (ROOT / "tools", ROOT / "tools" / "catalog", ROOT / "tools" / "tec_v3"):
    if str(p) not in sys.path:
        sys.path.insert(0, str(p))

import catalog_expansion as ce
import reference_observer as ro
import reference_registry as rr
import validate_catalog_v4 as v4


def _sample_source(sha_hex: str) -> dict:
    return {
        "schema": "catalog.reference-source/1",
        "part": "TEST1N4007",
        "expansionItemId": "test-rectifiers",
        "manufacturer": "TestSemi",
        "document": {
            "title": "TEST1N4007 Datasheet",
            "documentId": "TEST-1N4007-D",
            "revision": "Rev. 1",
            "url": "https://example.invalid/test1n4007.pdf",
            "localFilename": "test1n4007.pdf",
            "sha256": sha_hex,
        },
        "probe": {
            "circuitMode": "diode_forward",
            "kind": "D",
            "subtype": "1N4004",
            "psuV": 10.0,
            "seriesR": 10.0,
            "secondaryPsuV": 2.0,
            "secondarySeriesR": 100.0,
            "package3dClass": "DO-41",
            "catalogEntryId": "diode_rect_1n4007",
            "parasiticKey": "cjoPf",
            "ctestName": "catalog_reference_observations_tests",
        },
        "parameters": [
            {
                "layer": layer,
                "metric": f"metric_{layer}",
                "unit": "1",
                "expected": 1.0,
                "tolerance": 0.1,
                "page": 1,
                "condition": "25 C nominal",
                "kind": "typical",
            }
            for layer in rr.REQUIRED_LAYERS
        ],
    }


class CatalogReferenceInfrastructureTests(unittest.TestCase):
    def test_tolerance_policy_loads_all_13_layers(self):
        policy = rr.load_tolerance_policy()
        self.assertEqual(policy["schema"], "catalog.tolerance-policy/1")
        self.assertEqual(set(policy["layers"].keys()), set(rr.REQUIRED_LAYERS))

    def test_registry_rejects_missing_layer_bad_hash_bad_page_and_non_pdf(self):
        policy = rr.load_tolerance_policy()
        with tempfile.TemporaryDirectory() as td:
            tdir = Path(td)
            pdf_bytes = b"%PDF-1.4\n1 0 obj<<>>endobj\n%%EOF\n"
            sha = hashlib.sha256(pdf_bytes).hexdigest()
            (tdir / "test1n4007.pdf").write_bytes(pdf_bytes)

            good = _sample_source(sha)
            rec = rr.validate_source_record(good, policy, verify_pdf=False)
            self.assertEqual(rec["part"], "TEST1N4007")

            # Missing one layer must fail
            missing_layer = copy.deepcopy(good)
            missing_layer["parameters"].pop()
            with self.assertRaisesRegex(ValueError, "missing required layers"):
                rr.validate_source_record(missing_layer, policy)

            # Invalid SHA-256 format must fail
            bad_sha = copy.deepcopy(good)
            bad_sha["document"]["sha256"] = "not-a-hash"
            with self.assertRaisesRegex(ValueError, "64 hex"):
                rr.validate_source_record(bad_sha, policy)

            # Page 0 must fail
            bad_page = copy.deepcopy(good)
            bad_page["parameters"][0]["page"] = 0
            with self.assertRaisesRegex(ValueError, "page must be integer >= 1"):
                rr.validate_source_record(bad_page, policy)

            # Negative tolerance must fail
            bad_tol = copy.deepcopy(good)
            bad_tol["parameters"][0]["tolerance"] = -0.01
            with self.assertRaisesRegex(ValueError, "invalid tolerance"):
                rr.validate_source_record(bad_tol, policy)

            # Local PDF hash mismatch must fail when verify_pdf=True
            wrong_sha = copy.deepcopy(good)
            wrong_sha["document"]["sha256"] = "0" * 64
            with self.assertRaisesRegex(ValueError, "SHA-256 mismatch"):
                rr.validate_source_record(wrong_sha, policy, verify_pdf=True, datasheets_dir=tdir)

    def test_non_applicable_layers_require_justification_and_never_count_as_true(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td).resolve()
            (root / "tests").mkdir()
            ev = "tests/ok.py"
            (root / ev).write_text("# ok\n", encoding="utf-8")
            obs_rel = "tests/obs.json"
            item = {
                "id": "cad-enclosure-ref",
                "label": "Carcasa",
                "section": 21,
                "references": ["BOX-100"],
                "status": "reference_verified",
                "verified_references": ["BOX-100"],
                "evidence": [ev],
                "not_applicable_layers": {"electrical": "Carcasa mecánica polimérica sin función de circuito activo."},
                "layer_evidence": {k: [ev, obs_rel] for k in ce.LAYERS if k != "electrical"},
            }
            obs = [
                {
                    "id": item["id"],
                    "reference": "BOX-100",
                    "layer": k,
                    "metric": "m",
                    "unit": "mm",
                    "source": "doc p.1",
                    "test": ev,
                    "expected": 10.0,
                    "observed": 10.0,
                    "tolerance": 0.1,
                }
                for k in ce.LAYERS
                if k != "electrical"
            ]
            (root / obs_rel).write_text(
                json.dumps({"schema": "tec.catalog-reference-observations/1", "observations": obs}),
                encoding="utf-8",
            )
            res = ce.validate_item(root, "materials", item)
            self.assertTrue(res["parity_proved"])

            # Empty justification must be rejected
            bad_na = copy.deepcopy(item)
            bad_na["not_applicable_layers"]["electrical"] = "short"
            with self.assertRaisesRegex(ValueError, "justificación"):
                ce.validate_item(root, "materials", bad_na)

            # Including a non-applicable layer inside layer_evidence must be rejected
            overlap = copy.deepcopy(item)
            overlap["layer_evidence"]["electrical"] = [ev]
            with self.assertRaisesRegex(ValueError, "13 capas"):
                ce.validate_item(root, "materials", overlap)

    def test_master_validator_rejects_unjustified_na_and_unverified_parity(self):
        docs = [v4.load_json(name)[0] for name in v4.SCHEMAS]
        # Non-applicable marked True in layers must fail
        bad1 = copy.deepcopy(docs)
        bad1[0]["entries"][0]["layerApplicability"] = {
            "electrical": {"applicable": False, "justification": "No aplica en este ensayo sintético."}
        }
        with self.assertRaisesRegex(ValueError, "cannot be marked True"):
            v4.validate(*bad1)

        # Non-applicable with empty justification must fail
        bad2 = copy.deepcopy(docs)
        cad = next(e for e in bad2[0]["entries"] if e["id"] == "cad_enclosure_f3d_stl")
        cad["layerApplicability"] = {"electrical": {"applicable": False, "justification": ""}}
        with self.assertRaisesRegex(ValueError, "explicit justification"):
            v4.validate(*bad2)

        # Claiming referenceParityVerified=True without observations must fail
        bad3 = copy.deepcopy(docs)
        bad3[0]["entries"][0]["referenceParityVerified"] = True
        with self.assertRaisesRegex(ValueError, "no evidence"):
            v4.validate(*bad3)

    def test_3d_package_dimension_reader_extracts_real_cpp_constants(self):
        do41 = ro._measure_3d_package_dims_mm("DO-41")
        self.assertGreater(do41["diameterMm"], 1.5)
        self.assertGreater(do41["lengthMm"], 3.5)
        self.assertEqual(do41["leadCount"], 2.0)

        to92 = ro._measure_3d_package_dims_mm("TO-92")
        self.assertGreater(to92["widthMm"], 4.0)
        self.assertEqual(to92["leadCount"], 3.0)

        dip8 = ro._measure_3d_package_dims_mm("PDIP-8")
        self.assertGreater(dip8["lengthMm"], 9.0)
        self.assertEqual(dip8["leadCount"], 8.0)

        dip14 = ro._measure_3d_package_dims_mm("PDIP-14")
        self.assertAlmostEqual(dip14["bodyLengthMm"], 19.30, places=2)
        self.assertEqual(dip14["leadCount"], 14.0)

        dip16 = ro._measure_3d_package_dims_mm("PDIP-16")
        self.assertAlmostEqual(dip16["bodyLengthMm"], 19.30, places=2)
        self.assertEqual(dip16["leadCount"], 16.0)

    def test_pinout_uses_exact_source_roles_and_rejects_permuted_nets(self):
        cases = (
            ("IRF540N", "Q1", ("D", "G", "S"), ("G", "D", "S")),
            ("2N7000", "Q1", ("D", "G", "S"), ("S", "G", "D")),
            ("2N5457", "Q1", ("D", "G", "S"), ("D", "S", "G")),
            ("1N4007", "D1", ("A", "K"), ("K", "A")),
            ("LM7805", "U1", ("IN", "GND", "OUT"), ("IN", "GND", "OUT")),
        )
        for part, ref, bench, physical in cases:
            with self.subTest(part=part):
                raw = json.loads((rr.SOURCES_DIR / f"{part}.json").read_text(encoding="utf-8-sig"))
                record = rr.validate_source_record(raw, verify_pdf=False)
                witness, reason = ro._pinout_role_witness(record)
                self.assertEqual(reason, "reviewed_reference")
                self.assertIsNotNone(witness)
                component, = witness["state"]["comps"]
                self.assertEqual(component["id"], ref)
                self.assertEqual([component[k] for k in "abc"[:len(bench)]], ["PINROLE_" + r for r in bench])
                self.assertEqual(witness["state"]["wires"], [])
                fp = witness["footprint"]
                local = fp.split(":", 1)[1]

                def board(roles=physical, codes=(41, 7, 3)):
                    ids = dict(zip(physical, codes))
                    nets = " ".join(f'(net {n} "PINROLE_{r}")' for r, n in ids.items())
                    pads = [f'(pad "{i}" thru_hole circle (at {i} 0)\n (drill 1) '
                            f'(net {ids[r]} "PINROLE_{r}"))' for i, r in enumerate(roles, 1)]
                    # Reverse the file order; only the physical number identifies the pad.
                    return (f'(kicad_pcb (net 0 "") {nets} (footprint "{local}" '
                            f'(descr "{fp}") (property "Reference" "{ref}") '
                            + " ".join(reversed(pads)) + "))")

                def matches(text):
                    return ro._pinout_matches_witness(ro._parse_kicad_pcb_dut(text, ref), witness)

                self.assertEqual([p for p in permutations(physical) if matches(board(p))], [physical])
                self.assertTrue(matches(board(codes=(3, 15, 71))))
                valid = board()
                link = f'(net 41 "PINROLE_{physical[0]}")'
                first = valid.index('(footprint ')
                for bad in (
                    board(physical[:-1]), board((physical[1], *physical[1:])),
                    board(codes=(41, 41, 3)), board(codes=(0, 7, 3)),
                    valid.replace('(pad "1"', '(pad "2"'),
                    valid.replace('(pad "1"', '(pad "9" (at 9 0)) (pad "1"'),
                    valid.replace('(pad "1"', '(pad "9") (pad "1"'),
                    valid.replace(link, "", 1), valid.replace(link, '(net 7 "PINROLE_X")', 1),
                    valid.replace(link, link + link), valid.replace(link, '(net 0 "")'),
                    valid[:first] + valid[first:].replace(link, ""),
                    valid[:first] + valid[first:].replace(link, link.replace("41", "7")),
                    valid[:first] + valid[first:-1] + valid[first:],
                    valid.replace(f'"{ref}"', '"OTHER"'), valid.replace(fp, "Other:" + local),
                    valid.replace(f'"{local}"', '"generic"'), valid[:-1],
                ):
                    self.assertFalse(matches(bad), bad)
                pcb = ro._parse_kicad_pcb_dut(valid, ref)
                self.assertFalse(ro._pinout_matches_witness(pcb, None))
                self.assertFalse(ro._pinout_matches_witness({**pcb, "found": False}, witness))
                wrong_roles = copy.deepcopy(record)
                pins = wrong_roles["probe"]["pinoutChecks"]
                pins["1"], pins["2"] = pins["2"], pins["1"]
                self.assertEqual(ro._pinout_role_witness(wrong_roles), (None, "manifest_disagrees_with_reviewed_source"))
                for wrong in (
                    {**record, "part": "NMOS"}, {**record, "manufacturer": "Generic"},
                    {**record, "schema": "not-a-reference-source"},
                    {**record, "document": {**record["document"], "sha256": "0" * 64}},
                    {**record, "probe": {**record["probe"], "subtype": "NMOS"}},
                    {**record, "probe": {**record["probe"], "package3dClass": "SOT-23"}},
                ):
                    self.assertIsNone(ro._pinout_role_witness(wrong)[0])

    def test_2n5457_does_not_inherit_a_generic_fet_map_or_certify_sibling_parts(self):
        raw = json.loads((rr.SOURCES_DIR / "2N5457.json").read_bytes())
        record = rr.validate_source_record(raw, verify_pdf=False)
        probe = record["probe"]
        generic = {**probe, "pinoutChecks": {"1": "D", "2": "G", "3": "S"}}
        self.assertEqual(ro._pinout_role_witness({**record, "probe": generic}),
                         (None, "manifest_disagrees_with_reviewed_source"))
        # J201 has its own independent MMBFJ202/D SOT-23 datasheet, so swapping
        # 2N5457's datasheet onto J201 must fail identity verification; unreviewed
        # sibling parts must fail with no_reviewed_reference.
        j201_wrong = {**record, "part": "J201", "probe": {**probe, "subtype": "J201"}}
        self.assertEqual(ro._pinout_role_witness(j201_wrong), (None, "unmatched_reference_identity"))
        for variant in ("MPF102", "2N5458"):
            with self.subTest(variant=variant):
                other = {**record, "part": variant, "probe": {**probe, "subtype": variant}}
                self.assertEqual(ro._pinout_role_witness(other), (None, "no_reviewed_reference"))

    @unittest.skipUnless(ro._default_cli().is_file(), "build lab_cli before running export tests")
    def test_reviewed_pinouts_match_native_pcb_export(self):
        for part in (
            "1N4007", "1N5404", "SS14", "SS34", "BZX84",
            "2N2222", "2N3904", "2N3906", "TIP31", "2N3055",
            "2N5457", "J201", "IRF540N", "2N7000", "BS170", "IRLZ44N", "AO3400A",
            "LM7805", "LM317", "TL431", "LM4040", "REF02",
            "LM741", "LM358", "LM324", "NE555", "NE556", "LM3914",
            "7400", "7404", "7474", "7490", "74161", "4017",
        ):
            with self.subTest(part=part), tempfile.TemporaryDirectory() as td:
                record = rr.validate_source_record(json.loads((rr.SOURCES_DIR / f"{part}.json").read_bytes()),
                                                   verify_pdf=False)
                witness, status = ro._pinout_role_witness(record)
                self.assertIsNotNone(witness, status)
                ref = ro._dut_id(record["probe"])
                state = Path(td) / "state.json"
                pcb = Path(td) / "dut.kicad_pcb"
                state.write_text(json.dumps(witness["state"]), encoding="utf-8")
                proc = ro._run_cli(ro._default_cli(), ["--state-in", str(state), "--kicad-pcb-out", str(pcb),
                                                        "--kicad-footprint", f"{ref}={witness['footprint']}"])
                self.assertEqual(proc.returncode, 0, proc.stderr)
                parsed = ro._parse_kicad_pcb_dut(pcb.read_text(encoding="utf-8"), ref)
                self.assertTrue(ro._pinout_matches_witness(parsed, witness), parsed)

    def test_jfet_fault_requires_current_voltage_and_recovery_on_q1(self):
        def point(v, i, opened, rin=10e6):
            return {
                "ok": True, "solver": {"dc_valid": True},
                "dmm": {"mode": "DCV", "unit": "V", "value": v, "input_ohms": rin, "connected": True,
                        "overload": False, "hold": False, "rel": False, "jack_mismatch": False},
                "psu": {"vout": 12., "on": True, "ch1_on": True, "ch1_connected": True, "cc_mode": False},
                "diagnostics": [{"id": "Q1", "i": i, "open_branch": opened},
                                {"id": "RS", "i": i, "open_branch": False},
                                {"id": "RD", "i": i + v / rin, "open_branch": False}],
            }

        probe = {"drainR": 2200., "psuV": 12.}
        normal = point(5.4, .003, False)
        opened = point(11.998, 0., True, 11.1e6)
        cycle = [normal, opened, copy.deepcopy(normal)]
        self.assertIsNotNone(ro._jfet_open_cycle(cycle, probe))
        for phase, keys, value in (
            (0, ("dmm", "connected"), False), (0, ("solver", "dc_valid"), False),
            (1, ("diagnostics", 0, "id"), "C1"), (1, ("diagnostics", 0, "open_branch"), False),
            (1, ("diagnostics", 1, "open_branch"), True), (1, ("diagnostics", 0, "i"), .003),
            (1, ("dmm", "value"), 5.4), (1, ("dmm", "unit"), "mV"),
            (1, ("dmm", "value"), float("nan")), (1, ("psu", "on"), False),
            (2, ("dmm", "hold"), True), (2, ("diagnostics", 0, "open_branch"), True),
        ):
            bad = copy.deepcopy(cycle)
            node = bad[phase]
            for key in keys[:-1]:
                node = node[key]
            node[keys[-1]] = value
            self.assertIsNone(ro._jfet_open_cycle(bad, probe), (phase, keys))
        for bad in ([normal, opened], [normal] * 3, [opened] * 3, [normal, opened, point(7.6, .002, False)]):
            self.assertIsNone(ro._jfet_open_cycle(bad, probe))

    @unittest.skipUnless(ro._default_cli().is_file(), "build lab_cli before running export tests")
    def test_jfet_native_fault_is_an_open_q1_not_a_generic_capacitor_probe(self):
        raw = json.loads((rr.SOURCES_DIR / "2N5457.json").read_bytes())
        record = rr.validate_source_record(raw, verify_pdf=False)
        self.assertNotIn("v4FaultId", record["probe"])
        rows = ro.observe_part(record)
        fault, = (row for row in rows if row["layer"] == "faults")
        self.assertEqual(fault["observed"], 1.0)
        self.assertEqual(fault["faultVerification"]["status"], "open_restored")
        self.assertEqual(fault["faultVerification"]["scope"], "Q1_electrical_open_branch")

    def test_diode_fault_witness_rejects_false_passes(self):
        def point(vout, va, idc, opened, rin=10e6):
            ir = idc + va / rin
            return {
                "ok": True, "solver": {"dc_valid": True},
                "dmm": {"mode": "DCV", "unit": "V", "value": va, "input_ohms": rin, "connected": True,
                        "overload": False, "hold": False, "rel": False, "jack_mismatch": False},
                "psu": {"vout": vout, "on": True, "ch1_on": True, "ch1_connected": True,
                        "cc_mode": False, "iout": ir},
                "diagnostics": [{"id": "R1", "i": ir, "open_branch": False, "damaged": False},
                                {"id": "D1", "i": idc, "open_branch": opened, "damaged": False}],
            }

        probe = {"secondaryPsuV": 1.8, "secondarySeriesR": 10.0}
        nominal = point(1.7951, .8068, .09883, False)
        opened = point(1.8, 1.8 / (1 + 10 / 10e6), 0., True)
        cycle = [nominal, opened, copy.deepcopy(nominal)]
        self.assertIsNotNone(ro._diode_open_cycle(cycle, probe))
        for phase, keys, value in (
            (0, ("diagnostics", 1, "damaged"), True), (0, ("psu", "on"), False),
            (1, ("diagnostics", 1, "id"), "C1"), (1, ("diagnostics", 1, "open_branch"), False),
            (1, ("diagnostics", 0, "open_branch"), True), (1, ("diagnostics", 1, "i"), .02),
            (1, ("dmm", "value"), .8068), (1, ("dmm", "unit"), "mV"),
            (1, ("dmm", "value"), True), (1, ("dmm", "value"), float("nan")),
            (1, ("solver", "dc_valid"), False), (1, ("psu", "cc_mode"), True),
            (2, ("dmm", "hold"), True), (2, ("diagnostics", 1, "open_branch"), True),
        ):
            with self.subTest(phase=phase, keys=keys):
                bad = copy.deepcopy(cycle)
                node = bad[phase]
                for key in keys[:-1]:
                    node = node[key]
                node[keys[-1]] = value
                self.assertIsNone(ro._diode_open_cycle(bad, probe))
        for bad in (cycle[:2], [nominal] * 3, [opened] * 3, [nominal, opened, point(1.7951, .825, .09701, False)]):
            self.assertIsNone(ro._diode_open_cycle(bad, probe))
        self.assertIsNone(ro._diode_open_cycle(cycle, {**probe, "secondarySeriesR": 100.0}))

    @unittest.skipUnless(ro._default_cli().is_file(), "build lab_cli before running 1N4007 fault test")
    def test_1n4007_native_fault_is_d1_open_and_restored_without_thermal_damage(self):
        raw = json.loads((rr.SOURCES_DIR / "1N4007.json").read_bytes())
        record = rr.validate_source_record(raw, verify_pdf=False)
        self.assertNotIn("v4FaultId", record["probe"])
        rows = ro.observe_part(record)
        fault, = (row for row in rows if row["layer"] == "faults")
        self.assertEqual(fault["observed"], 1.0)
        evidence = fault["faultVerification"]
        self.assertEqual(evidence["status"], "open_restored")
        self.assertEqual(evidence["scope"], "D1_electrical_open_branch")
        self.assertGreater(evidence["samples"]["nominal"]["diodeA"], .09)
        self.assertAlmostEqual(evidence["samples"]["open"]["diodeA"], 0., places=6)
        self.assertEqual(evidence["samples"]["nominal"], evidence["samples"]["restored"])
        # Reintroducing the generic capacitor flag must fail closed, not certify D1.
        wrong = {**record, "probe": {**record["probe"], "v4FaultId": "fault_reverse_polarity"}}
        fault, = (row for row in ro.observe_part(wrong) if row["layer"] == "faults")
        self.assertEqual(fault["observed"], 0.0)
        self.assertEqual(fault["faultVerification"]["status"], "unsupported_probe")

    def test_lm7805_fault_witness_requires_intact_load_and_nominal_recovery(self):
        def point(vo, opened, vin=9.9972):
            load = vo / 100.
            output = load + vo / 10e6
            return {
                "ok": True, "solver": {"dc_valid": True},
                "dmm": {"mode": "DCV", "unit": "mV" if opened else "V",
                        "value": vo, "input_ohms": 10e6, "connected": True,
                        "overload": False, "hold": False, "rel": False, "jack_mismatch": False},
                "psu": {"set_v": 10., "vout": vin, "on": True, "ch1_on": True, "ch1_connected": True,
                        "cc_mode": False, "iout": 0. if opened else output + .007},
                "diagnostics": [{"id": "U1", "i": output, "open_branch": opened, "damaged": False},
                                {"id": "RL", "i": load, "open_branch": False, "damaged": False}],
            }

        probe = {"psuV": 10., "loadR": 100.}
        nominal, opened = point(4.998, False), point(0., True, vin=10.)
        cycle = [nominal, opened, copy.deepcopy(nominal)]
        self.assertIsNotNone(ro._regulator_open_cycle(cycle, probe))
        residual = ro._regulator_open_cycle([nominal, point(.00005, True, vin=10.), nominal], probe)
        self.assertAlmostEqual(residual["open"]["outputV"], .00005, places=8)
        for phase, keys, value in (
            (0, ("diagnostics", 0, "damaged"), True), (0, ("psu", "on"), False),
            (1, ("diagnostics", 0, "id"), "C1"), (1, ("diagnostics", 0, "open_branch"), False),
            (1, ("diagnostics", 1, "open_branch"), True), (1, ("diagnostics", 1, "i"), .02),
            (1, ("dmm", "value"), .005), (1, ("dmm", "unit"), "mA"),
            (1, ("dmm", "value"), float("nan")), (1, ("psu", "vout"), 0.),
            (1, ("psu", "iout"), .02), (1, ("solver", "dc_valid"), False),
            (2, ("dmm", "hold"), True), (2, ("diagnostics", 0, "open_branch"), True),
        ):
            with self.subTest(phase=phase, keys=keys):
                bad = copy.deepcopy(cycle)
                node = bad[phase]
                for key in keys[:-1]:
                    node = node[key]
                node[keys[-1]] = value
                self.assertIsNone(ro._regulator_open_cycle(bad, probe))
        for bad in (cycle[:2], [opened] * 3, [nominal] * 3, [nominal, opened, point(4.8, False)]):
            self.assertIsNone(ro._regulator_open_cycle(bad, probe))
        self.assertIsNone(ro._regulator_open_cycle(cycle, {**probe, "psuV": 15.}))

    @unittest.skipUnless(ro._default_cli().is_file(), "build lab_cli before running LM7805 fault test")
    def test_lm7805_native_fault_is_u1_open_and_restored_not_load_removal(self):
        raw = json.loads((rr.SOURCES_DIR / "LM7805.json").read_bytes())
        record = rr.validate_source_record(raw, verify_pdf=False)
        self.assertNotIn("v4FaultId", record["probe"])
        fault, = (row for row in ro.observe_part(record) if row["layer"] == "faults")
        self.assertEqual(fault["observed"], 1.0)
        evidence = fault["faultVerification"]
        self.assertEqual(evidence["status"], "open_restored")
        self.assertEqual(evidence["scope"], "U1_electrical_open_branch")
        self.assertGreater(evidence["samples"]["nominal"]["loadA"], .047)
        self.assertAlmostEqual(evidence["samples"]["open"]["inputV"], 10., places=2)
        self.assertAlmostEqual(evidence["samples"]["open"]["loadA"], 0., places=6)
        self.assertEqual(evidence["samples"]["nominal"], evidence["samples"]["restored"])
        for stale in ({"v4FaultId": "fault_reverse_polarity"}, {"faultMode": "open"}):
            wrong = {**record, "probe": {**record["probe"], **stale}}
            fault, = (row for row in ro.observe_part(wrong) if row["layer"] == "faults")
            self.assertEqual(fault["observed"], 0.0)
            self.assertEqual(fault["faultVerification"]["status"], "unsupported_probe")

    def test_all_registered_reference_sources_and_observations_pass(self):
        sources = rr.load_all_sources(verify_pdf=False)
        if not sources:
            return  # Phase 0 before batch1 is populated
        obs_file = ROOT / "evidencias" / "catalog_reference" / "batch1_observations.json"
        self.assertTrue(obs_file.is_file(), "Missing generated batch1_observations.json for registered sources")
        doc = json.loads(obs_file.read_text(encoding="utf-8-sig"))
        self.assertEqual(doc.get("schema"), "tec.catalog-reference-observations/1")
        self.assertEqual(doc.get("failedChecks"), [])
        self.assertEqual(doc.get("partsEvaluated"), len(sources))
        self.assertEqual(doc.get("partsWithinTolerance"), len(sources))
        self.assertGreaterEqual(len(sources), 93)

    @unittest.skipUnless(ro._default_cli().is_file(), "build lab_cli before running live run_batch")
    def test_live_run_batch_executes_independently_without_copying_expected(self):
        ds_dir = rr.default_datasheets_dir()
        if not (ds_dir / "1N4001-D.pdf").is_file() or not (ds_dir / "2N7000-onsemi.pdf").is_file():
            self.skipTest("Requires local verified PDFs in D:\\Descargas\\Datasheets")
        with tempfile.TemporaryDirectory() as td:
            tdir = Path(td)
            src_sub = tdir / "sources"
            src_sub.mkdir()
            for part in ("1N4007", "2N7000", "LM317", "7400", "Sn63Pb37"):
                (src_sub / f"{part}.json").write_bytes((rr.SOURCES_DIR / f"{part}.json").read_bytes())
            out_json = tdir / "live_obs.json"
            rep = ro.run_batch(out_json, cli=ro._default_cli(), sources_dir=src_sub, datasheets_dir=ds_dir)
            self.assertEqual(rep["partsEvaluated"], 5)
            self.assertEqual(rep["partsWithinTolerance"], 5, rep["failedChecks"])
            self.assertEqual(rep["failedChecks"], [])
            pinout_rows = [o for o in rep["observations"] if o["layer"] == "pinout"]
            self.assertEqual(len(pinout_rows), 4)
            self.assertTrue(all(o.get("pinoutVerification") == "roles_match_export" for o in pinout_rows))


if __name__ == "__main__":
    unittest.main()
