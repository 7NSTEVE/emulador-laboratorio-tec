"""Regression coverage for the distributable BOM command and live corpus pipeline."""
import csv
from copy import deepcopy
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools/tec_v3"))
sys.path.insert(0, str(ROOT / "tools/bom_tec"))

import tec_bom
import extraer_bom as miner
import ocr_bom

CLI = ROOT / "tools/tec_v3/lab_exchange.py"
MINER = ROOT / "tools/bom_tec/extraer_bom.py"


def run(program, *args, expected=0):
    proc = subprocess.run([sys.executable, "-B", "-X", "utf8", str(program), *map(str, args)],
                          capture_output=True, encoding="utf8", timeout=60, cwd=ROOT)
    if proc.returncode != expected:
        raise AssertionError(f"{proc.returncode}: {proc.stderr} {proc.stdout[:300]}")
    return proc.stdout


def write_records(folder, records, name="coincidencias_archivo.jsonl"):
    path = folder / name
    path.write_text("".join(json.dumps(x) + "\n" for x in records), encoding="utf8")
    return path


def mention(path, **counts):
    return {"ruta": path, "tipo": Path(path).suffix.lower(), "bytes": 122, "estado": "cache", **counts}


class CourseBOM(unittest.TestCase):
    def test_guide_and_purchase_lists(self):
        report = tec_bom.report(details=True)
        self.assertEqual(report["courses"], {"EL2110": 81, "EL3307": 22})
        self.assertEqual(len(report["documents"]), 12)
        self.assertEqual({r["practice"] for r in report["items"]}, {None, *range(1, 11)})
        self.assertEqual(report["rowsWithCandidate"] + report["rowsWithoutCandidate"], report["rows"])
        self.assertEqual(report["rows"], report["unverifiedRows"])
        self.assertFalse(tec_bom.report(require_complete=True)["ok"])
        self.assertFalse(tec_bom.report(part="ABSENT", require_complete=True)["ok"])
        self.assertEqual({s["usage"] for s in report["documents"].values()}, {"reference-only"})
        terms = {t["id"] for t in json.loads(miner.LEXICO.read_text(encoding="utf8"))["terminos"]}
        crosswalk = json.loads((ROOT/"data/catalog/tec_bom.json").read_text(encoding="utf8"))
        for key in ("familiesByTerm", "planByTerm", "toolsByTerm", "materialsByTerm"):
            self.assertTrue(crosswalk[key].keys() <= terms)
        self.assertTrue({r["term"] for r in report["items"] if r["term"]} <= terms)

    def test_links_are_not_hardware_verification(self):
        report = tec_bom.report(details=True)
        self.assertEqual(report["rowsWithCandidate"], 97)
        self.assertEqual(report["rowsWithPlanLink"], 100)
        self.assertEqual(report["rowsWithoutLink"], 3)
        self.assertEqual(set(report["toolReferences"]), {"tool_caliper", "tool_wire_stripper"})
        self.assertEqual(report["planReferences"]["digital-ff-d"]["literalPartMatches"], [])
        self.assertEqual(report["planReferences"]["electronics-3-diodos-rectificadores"]
                         ["literalPartMatches"], ["1N4004"])
        self.assertEqual(tec_bom.report(query="peladora", details=True)["items"][0]["toolIds"],
                         ["tool_wire_stripper"])
        self.assertFalse(tec_bom.report(query="peladora", require_complete=True)["ok"])

    def test_traceable_profiles_and_practice_review(self):
        full = tec_bom.report(details=True)
        self.assertEqual(full["referenceReview"], {
            "literal_datasheet": 2, "manufacturer_example": 3, "pending": 3, "conflict": 1})
        self.assertEqual(set(full["practiceReview"]), {str(n) for n in range(1, 11)})
        self.assertEqual(sum(row["rows"] for row in full["practiceReview"].values()), 81)
        self.assertFalse(any(row["emptyBenchVerifiedByBom"] for row in full["practiceReview"].values()))
        self.assertEqual(full["practiceReview"]["8"]["withoutLink"], ["Aislador de tierras"])
        for profile in full["referenceProfiles"].values():
            self.assertFalse(profile["referenceParityVerified"])
            self.assertEqual(len(profile["unverifiedCommercialLayers"]), 13)
        p = full["referenceProfiles"]
        self.assertEqual(p["1N4001G"]["limits"]["vrrmV"], 50)
        self.assertEqual(p["1N4004"]["limits"]["vrrmV"], 400)
        self.assertEqual(p["74LS04N"]["pins"][1], "1Y")
        self.assertEqual(p["74LS08N"]["pins"][1], "1B")
        self.assertEqual(p["74LS384N"]["status"], "conflict")
        self.assertNotIn("pins", p["74LS384N"])
        selected = tec_bom.report(practice=10, details=True)
        self.assertEqual(set(selected["referenceProfiles"]), {"1N4004"})
        self.assertEqual(set(selected["practiceReview"]), {"10"})
        self.assertEqual(tec_bom.report(part="74LS374N", details=True)["referenceProfiles"], {})
        bom = tec_bom._read(ROOT)[0]
        for key, invalid in (("1N4004", {"pins": ["A", "K"]}),
                             ("74LS04N", {"pins": p["74LS08N"]["pins"]}),
                             ("74LS08N", {"part": "SN74LS32N"}),
                             ("74LS384N", {"pins": ["CLK", "D"]})):
            with self.subTest(key=key), patch.dict(bom["profilesByPart"][key], invalid), \
                    self.assertRaises(ValueError):
                tec_bom._profiles(bom)

    def test_p10_nominal_reference_link_does_not_certify_a_physical_part(self):
        selected = tec_bom.report(practice=10, details=True)
        evidence, = selected["documentaryChecks"]
        self.assertEqual(evidence["status"], "manifest_consistent")
        self.assertTrue(all(evidence["checks"].values()))
        self.assertEqual((evidence["practice"], evidence["part"], evidence["quantity"], evidence["unit"]),
                         (10, "1N4004", 4, "unit"))
        self.assertEqual(evidence["guide"]["sha256"], selected["documents"]["P10"]["sha256"])
        self.assertEqual(evidence["guide"]["verification"], "not_checked")
        self.assertEqual(evidence["reference"]["pdfVerification"], "not_checked")
        self.assertEqual(evidence["forwardVoltage"], {
            "currentA": 1.0, "junctionC": 25.0, "typicalV": 0.93, "maximumV": 1.1, "page": 2})
        self.assertFalse(evidence["physicalMeasurementVerified"])
        self.assertFalse(evidence["referenceParityVerified"])
        self.assertEqual(tec_bom.report(practice=9, part="1N4001G", details=True)["documentaryChecks"], [])
        self.assertFalse(tec_bom.report(practice=10, part="1N4004", require_complete=True)["ok"])

        row, = (item for item in selected["items"] if item.get("part") == "1N4004")
        profile = selected["referenceProfiles"]["1N4004"]
        guide = {**selected["documents"]["P10"], "verification": "match"}
        record = tec_bom.read_object(ROOT / evidence["reference"]["registry"])
        for field, change in (
            ("exactPart", lambda ref: ref.update(part="1N4001")),
            ("documentPin", lambda ref: ref["document"].update(sha256="0" * 64)),
            ("pinout", lambda ref: ref["probe"].update(pinoutChecks={"1": "A", "2": "K"})),
            ("forwardVoltageCondition", lambda ref: next(p for p in ref["parameters"]
                 if p["layer"] == "electrical").update(condition="IF=1.0 A, TJ=25 C (typ 0.93 V, max 0.93 V)")),
            ("forwardVoltageCondition", lambda ref: next(p for p in ref["parameters"]
                 if p["layer"] == "electrical").update(expected=1.2, condition="IF=1.0 A, TJ=25 C (typ 1.2 V, max 1.1 V)")),
            ("forwardVoltageCondition", lambda ref: next(p for p in ref["parameters"]
                 if p["layer"] == "electrical").update(expected=0.0, condition="IF=1.0 A, TJ=25 C (typ 0 V, max 1.1 V)")),
        ):
            altered = deepcopy(record)
            change(altered)
            with self.subTest(field=field), patch.object(tec_bom, "read_object", return_value=altered):
                outcome = tec_bom._rectifier_documentary_check(ROOT, row, profile, guide)
                self.assertEqual(outcome["status"], "manifest_mismatch")
                self.assertFalse(outcome["checks"][field])
                self.assertNotIn("forwardVoltage", outcome)
        changed_row = tec_bom._rectifier_documentary_check(ROOT, {**row, "quantity": 5}, profile, guide)
        self.assertEqual(changed_row["status"], "manifest_mismatch")
        self.assertNotIn("forwardVoltage", changed_row)
        for verification in ("changed", "missing"):
            outcome = tec_bom._rectifier_documentary_check(ROOT, row, profile, {**guide, "verification": verification})
            self.assertEqual(outcome["status"], "guide_unverified")
            self.assertNotIn("forwardVoltage", outcome)
        with patch.object(tec_bom, "read_object", side_effect=FileNotFoundError):
            outcome = tec_bom._rectifier_documentary_check(ROOT, row, profile, guide)
            self.assertEqual(outcome["status"], "reference_manifest_unavailable")
            self.assertNotIn("forwardVoltage", outcome)

    def test_do_not_invent_quantities_or_substitute_parts(self):
        rows = tec_bom.report(course="EL-3307", details=True)["items"]
        self.assertEqual([(r["quantity"], r["unit"]) for r in rows if r["unit"] == "m"], [(20, "m")])
        self.assertEqual([r["quantity"] for r in rows if r.get("optional")], [None])
        self.assertEqual([r["quantity"] for r in rows if r["term"] == "protoboard"], [8])
        self.assertEqual(tec_bom.report(part="74LS374N")["rows"], 0)
        row, = tec_bom.report(part="74ls384n", details=True)["items"]
        self.assertEqual((row["part"], row["quantity"], row["unit"]), ("74LS384N", 1, "pack"))
        self.assertIn("No sustituir", row["note"])
        self.assertEqual(tec_bom.report(query="catodo comun")["rows"], 1)

    def test_figures_distinct_and_values_si(self):
        def part(n, figure, key):
            return [x for x in tec_bom.report(practice=n, figure=figure, details=True)["items"]
                    if x["term"] == key]
        self.assertEqual(part(7, "1", "resistor")[0]["quantity"], 2)
        self.assertNotIn("part", part(7, "2", "diodo")[0])
        self.assertEqual(part(8, None, "capacitor")[0]["parameters"]["capacitanceF"], 1e-8)
        self.assertEqual([part(9, f, "potenciometro")[0]["parameters"]["resistanceOhm"]
                          for f in ("1", "2a", "2b")], [1000, 10000, 10000])
        self.assertEqual(part(9, "2a", "diodo"), [])
        self.assertEqual(part(9, "2b", "diodo")[0]["part"], "1N4001G")
        self.assertEqual(part(10, None, "diodo")[0]["quantity"], 4)
        self.assertEqual(part(10, None, "capacitor")[0]["parameters"],
                         {"capacitanceF": .0015, "ratedVoltageV": 25})
        self.assertEqual([r["parameters"]["powerW"] for r in part(10, None, "resistor")], [.5, .5])

    def test_cli_and_non_overwriting_reports(self):
        self.assertIn("bom", json.loads(run(CLI, "catalog"))["actions"])
        with tempfile.TemporaryDirectory() as tmp:
            dest = Path(tmp) / "bom.json"
            run(CLI, "bom", "--practice", 8, "--require-complete", "--details", "--report", dest, expected=1)
            data = dest.read_bytes()
            self.assertFalse(json.loads(data)["ok"])
            run(CLI, "bom", "--report", dest, expected=2)
            self.assertEqual(dest.read_bytes(), data)
        for kwargs in ({"practice": 7, "figure": "2a"}, {"practice": 9, "course": "EL3307"},
                       {"course": "EL1234"}, {"part": ""}, {"query": "  "}, {"figure": "1"}):
            with self.assertRaises(ValueError):
                tec_bom.report(**kwargs)

    def test_source_integrity_and_scope(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            doc = root / tec_bom.DOCUMENTS["P01"]
            doc.parent.mkdir()
            record = {"sha256": hashlib.sha256(b"a").hexdigest()}
            self.assertEqual(tec_bom._check_source(root, "P01", record), "missing")
            doc.write_bytes(b"a")
            self.assertEqual(tec_bom._check_source(root, "P01", record), "match")
            doc.write_bytes(b"b")
            self.assertEqual(tec_bom._check_source(root, "P01", record), "changed")

    def test_invalid_catalog_contract(self):
        bom, entries = tec_bom._read(ROOT)
        for field, invalid in [("quantity", True), ("quantity", -1), ("quantity", .25),
                               ("unit", "packs?"), ("parameters", {"resistanceOhm": float("inf")}),
                               ("parameters", {"unchecked": 12}), ("scope", "2b")]:
            with self.subTest(field=field, value=invalid), \
                    patch.dict(bom["bills"][0]["items"][0], {field: invalid}), \
                    patch.object(tec_bom, "read_object", side_effect=[bom, {"entries": list(entries.values())}]), \
                    self.assertRaises(ValueError):
                tec_bom._read(ROOT)


class EvidenceBOM(unittest.TestCase):
    def test_review_counts_unique_content_and_does_not_promote_priority(self):
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            rows = [mention("courses/a.pdf", numeros_parte={"74LS08N": 4}, sha256="a"*64),
                    mention("courses/copy.pdf", numeros_parte={"74LS08N": 8}, sha256="a"*64),
                    mention("01 Libros/b.pdf", numeros_parte={"RANDOM": 30}),
                    mention("course/c.pdf", numeros_parte_nombre={"74LS384N": 1})]
            write_records(folder, rows)
            result = tec_bom.report(inventory=folder, details=True)["inventory"]["partReview"]
            self.assertEqual(result["duplicateVotes"], 1)
            self.assertEqual(result["documentsWithoutHash"], 2)
            self.assertEqual(result["reviewPriority"], {"alta": 1, "media": 1, "ruido_probable": 1})
            self.assertEqual(result["queues"], {"bom_conflict": 1, "bom_manufacturer_example": 1,
                                                "bibliography_only": 1})
            self.assertFalse(any(p["referenceParityVerified"] for p in result["candidates"].values()))
            self.assertNotIn("copy.pdf", json.dumps(result))
            rows[1]["sha256"] = "bad"
            write_records(folder, rows)
            with self.assertRaises(ValueError):
                tec_bom.report(inventory=folder)

    def test_historical_overlap_without_republishing_private_documents(self):
        overlaps = {"SN74LS08N": 2, "DM74LS194A": 7, "HD74LS194A": 7, "CD4046B": 1}
        with tempfile.TemporaryDirectory() as tmp:
            dest = Path(tmp)
            records = [mention(k + ".PDF", numeros_parte={k: v}, numeros_parte_nombre={k: 1})
                       for k, v in overlaps.items()]
            write_records(dest, records)
            report = json.loads(run(MINER, "agregar", "--salida", dest))
            self.assertEqual(report["pares_archivo_parte"], 4)
            self.assertEqual(report["solapamientos_nombre_texto"], 4)
            with (dest / "numeros_parte.csv").open(encoding="utf-8-sig") as fh:
                rows = list(csv.DictReader(fh))
            self.assertEqual(len(rows), 4)
            for r in rows:
                self.assertEqual((r["archivos"], r["archivos_material"], r["nombres"]), ("1", "1", "1"))
                self.assertEqual(int(r["menciones_texto"]), overlaps[r["numero_parte"]])
                self.assertEqual(int(r["menciones"]), overlaps[r["numero_parte"]] + 1)

    def test_live_miner_cache_and_isolation(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            corpus, cache, out = root / "corpus", root / "cache", root / "results"
            corpus.mkdir()
            doc = corpus / "LM3914.md"
            doc.write_text("LM3914", encoding="utf8")
            folder = corpus / "Tec San Carlos (copia parcial)/01 Libros"
            folder.mkdir(parents=True)
            (folder / "Libro.txt").write_text("TL494", encoding="utf8")
            (folder / "descarga.part").write_text("LM741", encoding="utf8")
            ignored = corpus / "_descarga-directa"
            ignored.mkdir()
            (ignored / "duplicate.txt").write_text("LM3914", encoding="utf8")
            cmd = ("minar", "--corpus", corpus, "--cache", cache, "--cache-ocr", root / "ocr",
                   "--salida", out, "--trabajadores", 1)
            run(MINER, *cmd)
            source = out / "coincidencias_archivo.jsonl"
            first = source.read_bytes()
            self.assertEqual(len(first.splitlines()), 2)
            inv = json.loads(run(CLI, "bom", "--inventory", out, "--part", "LM3914"))["inventory"]
            self.assertEqual(inv["part"]["document"], {"files": 1, "materialFiles": 1, "bodyFiles": 1,
                                                       "titleFiles": 1, "bodyHits": 1, "titleHits": 1})
            self.assertEqual(inv["legacyRecords"], 0)
            self.assertEqual(tec_bom.report(inventory=out, part="TL494")["inventory"]["part"]["document"]["materialFiles"], 0)
            run(MINER, *cmd, "--limite", 1)
            self.assertEqual(first, source.read_bytes())
            sample = out / "coincidencias_muestra.jsonl"
            self.assertEqual(json.loads(sample.read_text(encoding="utf8"))["estado"], "cache")
            doc.write_text("LM3915", encoding="utf8")
            run(MINER, *cmd)
            current = json.loads(source.read_bytes().splitlines()[0])
            self.assertEqual(current["numeros_parte"], {"LM3915": 1})
            self.assertEqual(current["numeros_parte_nombre"], {"LM3914": 1})
            self.assertNotEqual(current["sha256"], json.loads(first.splitlines()[0])["sha256"])

    def test_part_patterns_distinct_hits(self):
        for k in ("LM3914", "TL494", "MAX123", "SG3525", "MAX30102", "74LS08N"):
            self.assertEqual(miner.numeros_parte(f"{k.lower()} {k}"), {k: 2})

    def test_ocr_full_and_partial_caches_do_not_alias(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            doc = root / "guide.pdf"
            doc.write_bytes(b"v1")
            digest = miner.huella(doc)
            cache = root / "ocr"
            full = miner.clave_cache_ocr(digest, cache)
            partial = miner.clave_cache_ocr(digest, cache, 1)
            miner.guardar_texto(partial, "LM3914")
            self.assertIsNone(miner.leer_cache(full))
            miner.guardar_texto(full, "TL494")
            with patch.object(miner, "CACHE", root / "extract"), patch.object(miner, "CACHE_OCR", cache), \
                    patch.object(miner, "extraer", return_value=("", "sin_texto", {})):
                self.assertEqual(miner._texto_vigente(doc, doc.name, {})[:2], ("TL494", "ocr"))
                doc.write_bytes(b"v2")
                self.assertEqual(miner._texto_vigente(doc, doc.name, {})[:2], ("", "sin_texto"))
            full.write_bytes(b"corrupt")
            self.assertIsNone(miner.leer_cache(full))
            with self.assertRaises(ValueError):
                ocr_bom._fuente(root, "../not_in_corpus.pdf")

    def test_associated_ms14_is_not_a_document_or_a_purchase(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            path = "private/b.ms14"
            record = mention(path, numeros_parte_binario={"74LS384N": 38}, sha256="a"*64)
            write_records(root, [record])
            imported = {"ruta": "Recursos Drive TEC\\private\\b.ms14", "ok": True, "sha256": "a"*64,
                        "componentCount": 2, "mapeadas": [{"part":"74LS374N","mapping":"DigitalCircuit"}],
                        "no_soportadas": [{"part":"74LS374N", "mapping":"Falta reloj"}]}
            write_records(root, [imported], "ms14_componentes.jsonl")
            report = tec_bom.report(inventory=root, part="74LS374N")
            self.assertNotIn("private", json.dumps(report))
            self.assertEqual(report["rows"], 0)
            self.assertIsNone(report["inventory"]["part"]["document"])
            self.assertEqual(report["inventory"]["part"]["ms14"], {"mapped":1, "unsupported":1})
            query = tec_bom.report(inventory=root, part="74LS384N")
            self.assertEqual(query["rows"], 1)
            self.assertEqual(query["inventory"]["distinctPartCandidates"], 0)
            self.assertIsNone(query["inventory"]["part"]["ms14"])
            for key, value in (("sha256", "b"*64), ("componentCount", 1), ("ruta", "not-in-inventory.ms14")):
                write_records(root, [{**imported, key:value}], "ms14_componentes.jsonl")
                with self.assertRaises(ValueError):
                    tec_bom.report(inventory=root)

    def test_duplicates_invalid_counts_and_partial_publication(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            for entries in ([mention("private/a.pdf"), mention("PRIVATE\\A.PDF")],
                            [mention("../escape.txt")], [mention("x.pdf", numeros_parte={"A": False})],
                            [mention("x.pdf", terminos={"led": -3})], []):
                with self.assertRaises(ValueError):
                    tec_bom.read_mentions(write_records(root, entries))
            path = root / "coincidencias_archivo.jsonl"
            path.write_bytes(b"prior")
            with self.assertRaises(ValueError):
                with miner.escritura_atomica(path) as stream:
                    stream.write(b"partial")
                    raise ValueError("interruption")
            self.assertEqual(path.read_bytes(), b"prior")


if __name__ == "__main__":
    unittest.main()
