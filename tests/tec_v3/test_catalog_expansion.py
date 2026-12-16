
from pathlib import Path
import json
import tempfile
import unittest
from unittest.mock import patch

from catalog_expansion import Dataset, DOMAINS, LAYERS, ROOT, course_report, evidence_paths, load, report, validate_item
import lab_exchange


class CatalogExpansionTest(unittest.TestCase):
    def setUp(self):
        d=tempfile.TemporaryDirectory()
        self.addCleanup(d.cleanup)
        self.root=Path(d.name).resolve()
        (self.root/"tests").mkdir()
        (self.root/"tests/passed.py").write_text("# sample provenance\n",encoding="utf-8")
        self.ev="tests/passed.py"
        self.sample={"id":"mos-level-one","label":"MOSFET canal N","section":3,
                     "references":["2N7000","BS170"],"status":"specified",
                     "remaining":"Faltan ensayos por dispositivo.","evidence":[]}

    def test_actual_scope_retains_27_sections_and_463_rows(self):
        current=load()
        baseline=report(Dataset(current.scope,[],()))
        self.assertEqual((baseline["section_count"],baseline["rows"]),(27,463))
        self.assertEqual(baseline["missing_domains"],sorted(DOMAINS))
        self.assertEqual(baseline["coverage"],{"unmapped":463})
        self.assertEqual(len(report(current,section=11,details=True)["sections"][0]["requirements"]),50)

    def test_truthful_query_and_completion_gate(self):
        row=validate_item(self.root,"electronics",self.sample)
        scope={"sections":[{"section":3,"title":"Semiconductores","requirements":[],
                            "table_rows":[{"label":"MOSFET canal N","fields":["2N7000, BS170"]},
                                          {"label":"Diodos","fields":["1N4148"]}]}]}
        data=Dataset(scope,[row],("electronics",))
        selected=report(data,section=3,query="2n7000",details=True)
        self.assertEqual(selected["coverage"],{"specified":1})
        self.assertFalse(selected["complete_reference_parity"])
        self.assertFalse(report(data,require_complete=True)["ok"])
        with self.assertRaisesRegex(ValueError,"entero"):
            report(data,section=3,require_complete=True)

    def test_split_rows_do_not_inherit_another_reference_status(self):
        a=dict(self.sample, references=["Uno R3"], status="generic_verified", evidence=[self.ev])
        b=dict(self.sample, id="uno-r4", references=["Uno R4"])
        scope={"sections":[{"section":3,"title":"Reference split","requirements":[],
                            "table_rows":[{"label":a["label"],"fields":["Uno R3, Uno R4"]}]}]}
        ds=Dataset(scope,[validate_item(self.root,"electronics",x) for x in (a,b)],("electronics",))
        self.assertEqual(report(ds)["coverage"],{"partial":1})
        self.assertEqual(report(ds,query="Uno R4")["coverage"],{"specified":1})

    def test_multiple_references_do_not_inherit_generic_claim(self):
        a=dict(self.sample, status="generic_verified", evidence=[self.ev])
        scope={"sections":[{"section":3,"title":"Devices","requirements":[],
                            "table_rows":[{"label":a["label"],"fields":["2N7000, BS170"]}]}]}
        ds=Dataset(scope,[validate_item(self.root,"electronics",a)],("electronics",))
        self.assertEqual(report(ds)["coverage"],{"generic_verified":1})
        self.assertEqual(report(ds,query="BS170")["coverage"],{"specified":1})

    def test_source_crosswalk_and_narrative_filters(self):
        ds = load()
        result = report(ds, details=True)
        rows = [r for s in result["sections"] for r in s["requirements"]]
        narrative = [r for s in result["sections"] for r in s["prose"]]
        self.assertEqual(len(rows), 463)
        self.assertEqual(len(narrative), 53)
        self.assertEqual(sum(len(s["table_rows"]) for s in ds.scope["sections"]), 430)
        entries = {x["id"]: x for x in ds.items}
        by_row = {i for r in rows for i in r["items"]}
        by_text = {i for r in narrative for i in r["items"]}
        self.assertFalse(by_row & by_text)
        self.assertEqual(by_row | by_text, set(entries))
        # 468 table-row items + 36 narrative items = 504 annotations (17 Batch 1 splits unified in Batch 2)
        self.assertEqual((len(by_row), len(by_text)), (468, 36))
        for r in rows + narrative:
            for item in r["items"]:
                self.assertIn(r["line"], entries[item]["sourceLines"])
        # 74HCT upgraded to reference_verified via digital-familias-74hct-ref (TI SCLS042F, 13/13 layers)
        for key, state in (("74LS", "generic_verified"), ("74HCT", "reference_verified"), ("74ACT", "specified")):
            hit = report(ds, section=5, query=key, details=True)
            self.assertEqual(hit["rows"], 0)
            self.assertEqual(hit["prose"], {"partial": 1})
            self.assertEqual(hit["sections"][0]["prose"][0]["line"], 173)
            self.assertEqual(hit["annotations"][0]["status"], state)
        self.assertEqual([r["line"] for r in report(
            ds, section=2, query="E3", details=True)["sections"][0]["prose"]], [81])

    def test_narrative_orphans_and_invalid_sources_are_rejected(self):
        import copy
        from catalog_expansion import source_crosswalk
        ds = load()
        for ids in (["missing"], ["digital-uno"], ["digital-familias"]*2):
            bad = copy.deepcopy(ds.prose)
            bad["173"]["annotationIds"] = ids
            with self.assertRaisesRegex(ValueError, "narrativa|sin origen"):
                source_crosswalk(ds.scope, ds.items, bad)
        bad = copy.deepcopy(ds.prose)
        bad["173"].pop("annotationIds")
        with self.assertRaisesRegex(ValueError, "sin origen"):
            source_crosswalk(ds.scope, ds.items, bad)
        source = copy.deepcopy(ds.scope)
        source["sections"][0]["requirements"][0]["line"] = 17
        with self.assertRaisesRegex(ValueError, "duplicada"):
            source_crosswalk(source, ds.items, ds.prose)

    def test_generic_claims_are_bounded_in_annotations_and_queries(self):
        good = dict(self.sample, status="generic_verified", evidence=[self.ev],
                    generic_tested_references=["2N7000"])
        for bad in (["a-missing-device"], ["2N7000"] * 2, "2N7000", []):
            with self.subTest(bad=bad), self.assertRaisesRegex(ValueError, "genéricas"):
                validate_item(self.root, "electronics", dict(good, generic_tested_references=bad))
        with self.assertRaisesRegex(ValueError, "duplicadas"):
            validate_item(self.root, "electronics", dict(good, references=["2N7000", "2n7000"]))
        row = {"label": self.sample["label"], "fields": ["2N7000, BS170"]}
        scope = {"sections": [{"section": 3, "title": "Transistores", "requirements": [], "table_rows": [row]}]}
        ds = Dataset(scope, [validate_item(self.root, "electronics", good)], ("electronics",))
        hit = report(ds, query="MOSFET BS170", details=True)
        self.assertEqual(hit["coverage"], {"specified": 1})
        self.assertEqual(hit["annotations"][0]["status"], "specified")
        self.assertEqual(hit["annotations"][0]["family_status"], "generic_verified")
        self.assertEqual(report(ds, query="MOSFET 2N7000")["coverage"], {"generic_verified": 1})
        self.assertEqual(report(ds, query="2N7000 BS170")["annotation_count"], 0)
        with self.assertRaisesRegex(ValueError, "términos"):
            report(ds, query="....")

    def test_expansion_master_link_counts_and_material_units(self):
        import sys
        with patch.object(sys, "path", [str(ROOT / "tools"), *sys.path]):
            import validate_catalog_v4 as validator
            faults = validator.load_json("fault_taxonomy_v4.json")[0]
            mats = validator.load_json("materials_v4.json")[0]
            summary = validator.audit_expansion(faults)
            self.assertEqual(summary["annotations"], summary["rowAnnotations"] + summary["narrativeAnnotations"])
            self.assertEqual(set(summary["toolBindings"]), {t["id"] for t in faults["workbenchTools"]})
            self.assertFalse(summary["completeReferenceParity"])
            with patch.object(validator.reference_registry, "default_datasheets_dir", return_value=self.root):
                checks = validator.audit_materials(mats)
            self.assertEqual(checks["checks"]["lookup"], 48)
            self.assertEqual(checks["checks"]["thermal_stack"], 11)
            self.assertEqual(checks["checks"]["sensible_heat"], 8)
            self.assertEqual(checks["evidenceCounts"], {"bounded_test": 48})
            for ident, model in {
                "mat_flux_rosin": "chemical_fluid", "mat_ipa": "chemical_fluid",
                "mat_adhesive_epoxy_ca": "cured_dielectric",
                "mat_electrolyte_liion": "ionic_electrolyte",
            }.items():
                with self.subTest(material=ident):
                    self.assertIn(model, checks["modelsByMaterial"][ident])
                    self.assertEqual(checks["evidenceByMaterial"][ident]["class"], "bounded_test")
            self.assertFalse(any(r["manufacturerVerified"] for r in checks["evidenceByMaterial"].values()))
            materials = report(load(), section=18, details=True)["annotations"]
            self.assertEqual({r["id"] for entry in materials for r in entry.get("materialRecords", [])},
                             set(checks["modelsByMaterial"]))
            self.assertEqual(report(load(), section=18, query="Sn60Pb40")["coverage"], {"reference_verified": 1})
            self.assertEqual(report(load(), section=18, query="SAC305")["coverage"], {"reference_verified": 1})
            self.assertEqual(checks["checks"]["parallel_plate"], 13)
            self.assertEqual(checks["checks"]["closed_core"], 4)
            self.assertEqual(checks["checks"]["resistance"], 10)
            self.assertNotIn("bar", checks["modelsByMaterial"]["mat_electrolyte_liion"])
            mats["materials"][0]["densityKgM3"] *= 1000.
            with self.assertRaisesRegex(ValueError, "material lookup"):
                validator.audit_materials(mats)

    def test_material_tds_hash_is_separate_from_bounded_model(self):
        import hashlib
        import sys
        with patch.object(sys, "path", [str(ROOT / "tools"), *sys.path]):
            import validate_catalog_v4 as validator
            mats = validator.load_json("materials_v4.json")[0]
            structured = {r["id"]: r["manufacturerTds"] for r in mats["materials"]
                          if "manufacturerTds" in r}
            self.assertEqual(set(structured), {
                "mat_flux_rosin", "mat_ipa", "mat_adhesive_epoxy_ca",
                "mat_solder_sn63pb37", "mat_solder_sn60pb40", "mat_solder_sac305", "mat_solder_snbi",
            })
            # No real manufacturer's values are implied by these synthetic bytes.
            for ident, tds in structured.items():
                raw = f"%PDF-1.4\n% synthetic digest witness: {ident}\n%%EOF\n".encode("ascii")
                tds["sha256"] = hashlib.sha256(raw).hexdigest()
                (self.root / tds["localFilename"]).write_bytes(raw)
            bad = self.root / structured["mat_flux_rosin"]["localFilename"]
            bad.write_bytes(b"%PDF-1.4\n% unrelated bytes\n%%EOF\n")
            with patch.object(validator.reference_registry, "default_datasheets_dir", return_value=self.root):
                actual = validator.audit_materials(mats)
            self.assertEqual(actual["evidenceCounts"], {"bounded_test": 48})
            self.assertEqual(actual["manufacturerTdsVerifiedCount"], 6)
            self.assertEqual({ident for ident, row in actual["evidenceByMaterial"].items()
                              if row["manufacturerVerified"]}, {
                "mat_ipa", "mat_adhesive_epoxy_ca",
                "mat_solder_sn63pb37", "mat_solder_sn60pb40", "mat_solder_sac305", "mat_solder_snbi",
            })

    def test_ipa_tds_parser_is_condition_specific(self):
        import sys
        with patch.object(sys, "path", [str(ROOT / "tools"), *sys.path]):
            import validate_catalog_v4 as validator
            sample = ("824 Technical Data Sheet\n"
                      "Density @20 °C [68 °F]      ASTM D 4052   0.785—0.786 g/mL\n"
                      "Rev. Date: 24 May 2023 / Ver. 3.04\n")
            self.assertTrue(validator._match_ipa_density_page(sample))
            for a, b in (("824 Technical", "8241 Technical"), ("3.04", "3.03"), ("20 °C", "25 °C"),
                         ("D 4052", "D 1078"), ("0.786", "0.787"), ("Density", "Specific gravity"),
                         ("g/mL", "g/L")):
                with self.subTest(a=a, b=b):
                    self.assertFalse(validator._match_ipa_density_page(sample.replace(a, b)))
            mats = validator.load_json("materials_v4.json")[0]
            with self.assertRaisesRegex(ValueError, "local PDF missing"):
                validator.audit_ipa_tds_pilot(mats, self.root)
            (self.root / "mg-824-ipa-tds.pdf").write_bytes(b"%PDF-1.6\n%%EOF\n")
            with self.assertRaisesRegex(ValueError, "SHA-256 did not match"):
                validator.audit_ipa_tds_pilot(mats, self.root)

    def test_ipa_tds_local_fixture_if_present(self):
        import sys
        from importlib.util import find_spec
        with patch.object(sys, "path", [str(ROOT / "tools"), *sys.path]):
            import validate_catalog_v4 as validator
            base = validator.reference_registry.default_datasheets_dir()
            if not find_spec("fitz") or not (base / "mg-824-ipa-tds.pdf").is_file():
                self.skipTest("requires the exact local 824-L TDS and PyMuPDF")
            mats = validator.load_json("materials_v4.json")[0]
            actual = validator.audit_ipa_tds_pilot(mats, base)
            self.assertEqual(actual["status"], "local_sha_page_and_density_verified")
            self.assertEqual(actual["page"], 2)
            self.assertEqual(actual["temperatureC"], 20)
            self.assertEqual(actual["densityKgM3"], {"catalog": 785.5, "minimum": 785, "maximum": 786})
            self.assertEqual(actual["sampleMassKg"], .0007855)
            self.assertFalse(actual["manufacturerVerified"])
            row = next(m for m in mats["materials"] if m["id"] == "mat_ipa")
            row["densityKgM3"] = 786.01
            with self.assertRaisesRegex(ValueError, "density outside"):
                validator.audit_ipa_tds_pilot(mats, base)

    def test_ui_reports_are_a_separate_strict_gate(self):
        import sys
        with patch.object(sys, "path", [str(ROOT / "tools"), *sys.path]):
            import validate_catalog_v4 as validator
            expected = {"wk_tool_soldering_iron": {"id": "tool_soldering_iron", "suite": "lab3d_workshop"}}
            output = self.root / "tests" / "ui_test_report.json"
            data = {"all_passed": True, "fails": 0, "timestamp": "2026-12-13T00:00:00Z",
                    "input_source": "synthetic unittest fixture",
                    "checks": [{"pass": True, "name": "wk_tool_soldering_iron", "detail": "fixture"}]}
            output.write_text(json.dumps(data), encoding="utf-8")
            valid = validator.audit_ui_reports([output], expected)
            self.assertEqual(valid["tools"], 1)
            self.assertEqual(valid["checksWithCapture"], 0)
            self.assertEqual(valid["reports"][0]["inputSource"], data["input_source"])
            with self.assertRaisesRegex(ValueError, "missing UI checks"):
                validator.audit_ui_reports([], expected)
            with self.assertRaisesRegex(ValueError, "multiple results"):
                validator.audit_ui_reports([output, output], expected)
            data["checks"][0]["pass"] = False
            output.write_text(json.dumps(data), encoding="utf-8")
            with self.assertRaisesRegex(ValueError, "malformed"):
                validator.audit_ui_reports([output], expected)

    def _course_fixture(self):
        base=self.root / "data" / "catalog"
        base.mkdir(parents=True)
        fixtures={
            "plan809_traceability_v4.json":{"courses":[{"code":"EL2110","families":["dmm","actuator"]}]},
            "master_catalog_v4.json":{"entries":[{"id":"meter","name":"Meter","family":"dmm",
                                               "plan809Courses":["EL2110"],"implementationStatus":"CATALOG"}]},
            "expansion_course_bridge.json":{"schema":"tec.catalog-expansion.course-bridge/1","links":[
                {"course":"EL2110","family":"dmm","entries":["meter"],"status":"direct","reason":"Exacto"},
                {"course":"EL2110","family":"actuator","entries":[],"status":"gap","reason":"Sin enlace"},
            ]},
        }
        for name,val in fixtures.items():
            (base/name).write_text(json.dumps(val),encoding="utf-8")
        return base,fixtures

    def test_course_bridge_maps_exact_ids_and_normalizes_code(self):
        self._course_fixture()
        one=course_report("EL-2110",self.root)
        self.assertEqual(one["statuses"],{"direct":1,"gap":1})
        self.assertEqual(one["relationships"][0]["entries"][0]["id"],"meter")
        self.assertEqual(course_report(None,self.root)["overall_relationship_count"],2)
        with self.assertRaisesRegex(ValueError,"código no encontrado"):
            course_report("ER404",self.root)

    def test_course_bridge_rejects_missing_links_and_fake_direct(self):
        base,fixtures=self._course_fixture()
        name="expansion_course_bridge.json"
        obj=fixtures[name]
        obj["links"].pop()
        (base/name).write_text(json.dumps(obj),encoding="utf-8")
        with self.assertRaisesRegex(ValueError,"no cubre"):
            course_report(None,self.root)
        cat=fixtures["master_catalog_v4.json"]
        cat["entries"][0]["plan809Courses"]=[]
        (base/"master_catalog_v4.json").write_text(json.dumps(cat),encoding="utf-8")
        with self.assertRaisesRegex(ValueError,"no verificable"):
            course_report(None,self.root)

    def test_actual_course_routes_include_examples_and_exact_material_provenance(self):
        current = course_report(with_examples=True)
        self.assertGreaterEqual(current["overall_relationship_count"], 111)
        self.assertNotIn("gap", current["statuses"])
        self.assertEqual(sum(current["statuses"].values()), current["relationship_count"])
        routes = {(item["course"], item["family"]): item for item in current["relationships"]}
        for pair, row in routes.items():
            if row["status"] == "material":
                self.assertEqual({m["id"] for m in row["materials"]}, set(row["model"]["materialIds"]))
                self.assertTrue(all(m["provenance"] for m in row["materials"]))
            if "model" in row and row["model"]["domain"] != "lab_cli":
                self.assertEqual(len(row["model"]["requests"]), len(row["examples"]))
        for code in ("EL4703", "EL5513", "EL5521", "EL5522"):
            model = routes[code, "instruments_spectrum"]["model"]
            self.assertEqual(model["arguments"][:2], ["--v4-vinstrument", "tinysa"])
        self.assertEqual([x["device"] for x in routes["EL2207", "instruments_curve_tracer"]["examples"]],
                         ["diode", "nmos"])
        self.assertEqual(routes["EL2114", "instruments_lcr"]["examples"][0]["kind"], "capacitive")
        self.assertAlmostEqual(routes["EL5513", "instruments_rf_gen"]["examples"][0]["load_power_w"], 0.0015)
        for code in ("FI1102", "FI2103"):
            result = routes[code, "materials_thermal"]["examples"][0]
            self.assertAlmostEqual(result["thermalResistanceKPerW"], 10/6)
        self.assertNotIn("examples", course_report("EL2114")["relationships"][-1])
        with patch("builtins.print") as output:
            self.assertEqual(lab_exchange.main(["plan", "--course", "EL-4513", "--details"]), 0)
            result = json.loads(output.call_args.args[0])
            samples = {r["family"]: r.get("examples") for r in result["relationships"]}
            self.assertGreater(samples["materials_dielectrics"][0]["capacitanceF"], 0)
            self.assertGreater(samples["materials_magnetics"][0]["inductanceH"], 0)
            self.assertAlmostEqual(samples["instruments_gaussmeter"][0]["reading_gauss"], 22)

    def test_course_bridge_rejects_unreachable_alias_and_fake_model(self):
        base, fixtures = self._course_fixture()
        def save():
            for key, doc in fixtures.items():
                (base / key).write_text(json.dumps(doc), encoding="utf-8")
        course = fixtures["plan809_traceability_v4.json"]["courses"][0]
        host = fixtures["master_catalog_v4.json"]["entries"][0]
        row = fixtures["expansion_course_bridge.json"]["links"][0]
        row["status"] = "alias"
        course["labs"] = ["lab_a"]
        host["labIds"] = ["lab_b"]
        save()
        with self.assertRaisesRegex(ValueError, "no verificable"):
            course_report(None, self.root)
        host["labIds"] = ["lab_a"]
        row["modelHost"] = "meter"
        save()
        with self.assertRaisesRegex(ValueError, "sin modelo"):
            course_report(None, self.root)
        host["teachingModels"] = {"dmm": {"domain": "lab_cli", "arguments": ["--other"]}}
        save()
        with self.assertRaisesRegex(ValueError, "nativa"):
            course_report(None, self.root)

    def test_validator_rejects_regressions_without_touching_project_files(self):
        import copy
        import sys
        with patch.object(sys, "path", [str(ROOT / "tools"), *sys.path]):
            import validate_catalog_v4 as validator
            documents = [validator.load_json(name)[0] for name in validator.SCHEMAS]
            self.assertGreaterEqual(validator.validate(*documents)[0], 59)
            def entry(d):
                return next(x for x in d[0]["entries"] if x["id"] == "res_shunt_manganin")
            changes = [
                (lambda d: entry(d)["labIds"].remove("lab_dc_ac_circuits"), "unreachable courses"),
                (lambda d: entry(d)["labIds"].append("lab_general_physics"), "unreachable courses"),
                (lambda d: entry(d)["layers"].update(pinout="false"), "13 boolean layers"),
                (lambda d: entry(d)["layers"].pop("visual3d"), "13 boolean layers"),
                (lambda d: entry(d).update(referenceParityVerified=True), "no evidence"),
                (lambda d: entry(d).update(implementationStatus="CATALOG_SPEC_PENDING_SOLVER"), "physicsModel"),
                (lambda d: entry(d).update(implementationStatus="PARAMETRIC_MODEL", limitations=[]), "limitations"),
                (lambda d: entry(d)["limitations"][0].update(impact=""), "evidence, cause and impact"),
                (lambda d: d[0]["eSeriesSupported"].pop(), "IEC series"),
                (lambda d: d[1]["units"].update(densityKgM3="g/cm3"), "inconsistent physical units"),
                (lambda d: d[2]["courses"][0]["verifiedTests"].append("nonexistent_qa"), "unregistered"),
                (lambda d: d[2]["courses"][0]["labs"].pop(), "one-way"),
                (lambda d: d[2]["courses"].pop(), "32 records"),
                (lambda d: d[3]["workbenchTools"][0].update(
                    verified3dCheck="lab3d_workshop/wk_tool_crimper"), "3D check"),
                (lambda d: d[3]["workbenchTools"][0].update(
                    verified3dCheck="ghost/test"), "tool test suite"),
            ]
            for change, reason in changes:
                bad = copy.deepcopy(documents)
                change(bad)
                with self.subTest(reason=reason), self.assertRaisesRegex(ValueError, reason):
                    validator.validate(*bad)

    def test_published_spec_matches_manifest_and_each_course(self):
        import sys
        with patch.object(sys, "path", [str(ROOT / "tools"), *sys.path]):
            import validate_catalog_v4 as validator
            files = {name: validator.load_json(name) for name in validator.SCHEMAS}
            hashes = {name: value[1] for name, value in files.items()}
            plan = files["plan809_traceability_v4.json"][0]
            raw = (ROOT / "docs/PLAN_V4_MASTER_CATALOG_SPEC.md").read_bytes()
            proof = validator.audit_specification(raw, hashes, plan)
            self.assertEqual(set(proof["fileLines"]), set(files))
            self.assertEqual(set(proof["courseLines"]), {row["code"] for row in plan["courses"]})
            digest = hashes["materials_v4.json"].encode()
            changes = [raw.replace(digest, b"0"*64, 1), raw.replace(b"| `EL2110` |", b"| `EL9999` |", 1),
                       raw.replace(b"| Laboratorio de Mediciones Electricas |", b"| Incorrecto |", 1),
                       raw.replace(b"`lab_electrical_measurements`, `lab_dc_ac_circuits`", b"`lab_dc_ac_circuits`", 1)]
            for i, modified in enumerate(changes):
                with self.subTest(change=i), self.assertRaisesRegex(ValueError, "specification"):
                    validator.audit_specification(modified, hashes, plan)

    def test_visual_transition_rejects_drift_even_when_the_totals_still_match(self):
        import sys
        with patch.object(sys, "path", [str(ROOT / "tools"), *sys.path]):
            import validate_catalog_v4 as validator
            current = (ROOT / "data/catalog/master_catalog_v4.json").read_bytes()
            # Synthesize a matching before/after pair in memory to verify verify_visual_delta strictly
            base_doc = json.loads(current)
            for e in base_doc["entries"]:
                if e["id"] in validator.VISUAL_CARRIERS:
                    e["layers"]["visual3d"] = False
            original = json.dumps(base_doc).encode("utf-8")
            changes = validator.verify_visual_delta(original, current)
            self.assertEqual(len(changes), 7)
            self.assertEqual({c["id"] for c in changes}, set(validator.VISUAL_CARRIERS))
            for wrong in (original, current + b" "):
                with self.assertRaisesRegex(ValueError, "target SHA-256"):
                    validator.restore_visual_baseline(wrong)
            with self.assertRaisesRegex(ValueError, "unknown identifier"):
                validator.audit_spec_transition(b"", {}, {}, current, "automatic")
            with self.assertRaisesRegex(ValueError, "target changed"):
                validator.audit_spec_transition(b"", {"master_catalog_v4.json": "0"*64}, {},
                                                current, "carrier-7-20261213")
            for field in ("pinout", "reorder", "visual", "unrelated", "reversion", "extra"):
                altered = json.loads(current)
                items = altered["entries"]
                carrier = next(x for x in items if x["id"] == "ic_comp_inamp_audio")
                if field == "pinout":
                    carrier["pinout"].reverse()
                elif field == "reorder":
                    items[0], items[1] = items[1], items[0]
                elif field == "visual":
                    carrier["layers"]["visual3d"] = 1
                elif field == "reversion":
                    carrier["layers"]["visual3d"] = False
                elif field == "unrelated":
                    items[0]["layers"]["visual3d"] = False
                else:
                    altered["unapproved"] = True
                with self.subTest(field=field), self.assertRaisesRegex(ValueError, "exactly seven"):
                    validator.verify_visual_delta(original, json.dumps(altered).encode())
            shifted = json.loads(original)
            rows = shifted["entries"]
            shifted_carrier = next(x for x in rows if x["id"] == "ic_comp_inamp_audio")
            shifted_carrier["layers"]["visual3d"] = True
            rows[0]["layers"]["visual3d"] = False
            with self.assertRaisesRegex(ValueError, "expected false"):
                validator.verify_visual_delta(json.dumps(shifted).encode(), current)

    def test_evidence_paths_are_bounded_in_repo(self):
        self.assertEqual(evidence_paths(self.root,[self.ev]),[self.ev])
        for bad in ("../nope","C:/other.txt","/tmp/nope","tests/void.py","tests/../secret"):
            with self.subTest(bad=bad), self.assertRaises(ValueError):
                evidence_paths(self.root,[bad])

    def test_generic_needs_evidence_but_not_vendor_parity(self):
        self.sample["status"]="generic_verified"
        with self.assertRaisesRegex(ValueError,"prueba"):
            validate_item(self.root,"electronics",self.sample)
        self.sample["evidence"]=[self.ev]
        self.assertFalse(validate_item(self.root,"electronics",self.sample)["parity_proved"])

    def test_reference_status_requires_every_declared_reference_and_layer(self):
        self.sample.update(status="reference_verified",evidence=[self.ev],
                           verified_references=["2N7000"],layer_evidence={k:[self.ev] for k in LAYERS})
        with self.assertRaisesRegex(ValueError,"13 capas"):
            validate_item(self.root,"electronics",self.sample)
        self.sample["verified_references"].append("BS170")
        self.sample["layer_evidence"].pop("faults")
        with self.assertRaisesRegex(ValueError,"13 capas"):
            validate_item(self.root,"electronics",self.sample)
        self.sample["layer_evidence"]["faults"]=[self.ev]
        # A single unexecuted test file named 13 times is not proof.
        with self.assertRaisesRegex(ValueError, "observaciones"):
            validate_item(self.root, "electronics", self.sample)
        rel = "tests/measurements.json"
        for layer in LAYERS:
            self.sample["layer_evidence"][layer].append(rel)
        observations = [{"id": self.sample["id"], "layer": k, "reference": ref,
                         "metric": "synthetic fixture", "unit": "1", "source": "fixture",
                         "test": self.ev, "expected": 1, "observed": 1, "tolerance": 0}
                        for k in LAYERS for ref in self.sample["references"]]
        def check():
            data = {"schema": "tec.catalog-reference-observations/1", "observations": observations}
            (self.root / rel).write_text(json.dumps(data), encoding="utf-8")
            return validate_item(self.root, "electronics", self.sample)["parity_proved"]
        self.assertTrue(check())
        observations[-1]["observed"] = 2
        with self.assertRaisesRegex(ValueError, "fuera de tolerancia"):
            check()
        observations.pop()
        with self.assertRaisesRegex(ValueError, "faltan observaciones"):
            check()

    def test_common_cli_declares_plan_and_model_and_refuses_incomplete_plan(self):
        with patch("builtins.print") as p:
            self.assertEqual(lab_exchange.main(["catalog"]),0)
            routes=json.loads(p.call_args.args[0])["actions"]
            self.assertIn("plan",routes)
            self.assertIn("model",routes)
        with patch("builtins.print") as p:
            self.assertEqual(lab_exchange.main(["plan","--section","18","--query","cobre"]),0)
            self.assertGreater(json.loads(p.call_args.args[0])["rows"],0)
        with patch("builtins.print"):
            r=lab_exchange.main(["plan","--require-complete"])
            self.assertEqual(r,1 if not report(load(ROOT))["complete_reference_parity"] else 0)


if __name__=="__main__":
    unittest.main()

