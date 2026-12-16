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
        for part, correct in (("IRF540N", ("G", "D", "S")), ("2N7000", ("S", "G", "D"))):
            with self.subTest(part=part):
                raw = json.loads((rr.SOURCES_DIR / f"{part}.json").read_text(encoding="utf-8-sig"))
                record = rr.validate_source_record(raw, verify_pdf=False)
                record["probe"]["pinoutChecks"] = {"1": "D", "2": "G", "3": "S"}
                self.assertEqual(ro._pinout_role_witness(record), (None, "manifest_disagrees_with_reviewed_source"))
                # Only the fixture supplies the independently read physical sequence.
                record["probe"]["pinoutChecks"] = {str(n): role for n, role in enumerate(correct, 1)}
                witness, reason = ro._pinout_role_witness(record)
                self.assertEqual(reason, "reviewed_reference")
                self.assertIsNotNone(witness)
                component, = witness["state"]["comps"]
                self.assertEqual([component[k] for k in ("a", "b", "c")], ["PINROLE_D", "PINROLE_G", "PINROLE_S"])
                self.assertEqual(witness["state"]["wires"], [])
                fp = witness["footprint"]

                def pcb(roles=correct, pad_numbers=None, ref="Q1", lib=fp, local=None):
                    local = fp.split(":", 1)[1] if local is None else local
                    rows = [f'(kicad_pcb\n\t(footprint "{local}"',
                            f'\t\t(descr "{lib}")', f'\t\t(property "Reference" "{ref}")']
                    for i, role in enumerate(roles, 1):
                        n = i if pad_numbers is None else pad_numbers[i - 1]
                        rows.append(f'\t\t(pad "{n}" thru_hole circle (at {i} 0) (drill 1) '
                                    f'(net {i} "PINROLE_{role}"))')
                    return ro._parse_kicad_pcb_dut("\n".join(rows + ["\t)", ")"]), "Q1")

                valid = [order for order in permutations(correct) if ro._pinout_matches_witness(pcb(order), witness)]
                self.assertEqual(valid, [correct])
                invalid_boards = (
                    pcb((*correct, "X")), pcb(correct[:2]), pcb(pad_numbers=(1, 2, 2)),
                    pcb((correct[0], correct[0], correct[2])), pcb(ref="Q2"), pcb(lib="Other:" + fp.split(":", 1)[1]),
                    pcb(local="generic"), {**pcb(), "found": False},
                )
                for board in invalid_boards:
                    self.assertFalse(ro._pinout_matches_witness(board, witness))
                self.assertFalse(ro._pinout_matches_witness(pcb(), None))
                for wrong in (
                    {**record, "part": "NMOS"}, {**record, "manufacturer": "Generic"},
                    {**record, "schema": "not-a-reference-source"},
                    {**record, "document": {**record["document"], "sha256": "0" * 64}},
                    {**record, "probe": {**record["probe"], "subtype": "NMOS"}},
                ):
                    self.assertIsNone(ro._pinout_role_witness(wrong)[0])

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
        self.assertGreaterEqual(len(sources), 37)


if __name__ == "__main__":
    unittest.main()
