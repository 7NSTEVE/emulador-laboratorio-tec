import json
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools" / "tec_v3"))
from evidence_matrix import assemble, dump_new, read_json


class EvidenceMatrixTest(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.ev = self.root / "evidence.json"
        self.ev.write_text('{"verified": true}', encoding="utf-8")

    def row(self, **gates):
        return {"family": "example", "version": "1", "direction": "import", "scope": "fixture-rv",
                "gates": gates}

    def status(self, state="passed"):
        return {"state": state, "note": "measured only in the fixture",
                "evidence": ["evidence.json"]}

    def test_gaps_do_not_mean_more_compatibility(self):
        row = self.row(recognize=self.status(), unpack=self.status("partial"),
                       edit=self.status(), simulate=self.status())
        result = assemble([row], self.root)
        saved = result["claims"][0]
        self.assertEqual(saved["verified_through"], 1)
        self.assertEqual(saved["gates"]["simulate"]["state"], "passed")
        self.assertEqual(len(result["sources_sha256"]["evidence.json"]), 64)

    def test_nonapplicable_requires_justification_and_does_not_block(self):
        row = self.row(recognize=self.status(),
                       unpack={"state": "not_applicable", "note": "plain text"},
                       **{"import": self.status()})
        self.assertEqual(assemble([row], self.root)["claims"][0]["verified_through"], 3)
        row["gates"]["unpack"]["note"] = ""
        with self.assertRaises(ValueError):
            assemble([row], self.root)

    def test_duplicate_provenance_and_escape_rejected(self):
        row = self.row(recognize=self.status())
        with self.assertRaises(ValueError):
            assemble([row, row], self.root)
        row["gates"]["recognize"]["evidence"] = ["../evidence.json"]
        with self.assertRaises(ValueError):
            assemble([row], self.root)

    def test_parity_has_an_explicit_oracle(self):
        row = self.row(parity=self.status())
        with self.assertRaises(ValueError):
            assemble([row], self.root)
        row["gates"]["parity"]["oracle"] = {"name": "reference simulator", "version": "1"}
        self.assertEqual(assemble([row], self.root)["claims"][0]["verified_through"], 0)

    def test_originals_unchanged_and_duplicate_evidence_keys_rejected(self):
        original = self.ev.read_bytes()
        with self.assertRaises(FileExistsError):
            dump_new(self.ev, {})
        self.assertEqual(self.ev.read_bytes(), original)
        self.ev.write_text('{"x":1,"x":2}', encoding="utf-8")
        with self.assertRaises(ValueError):
            read_json(self.ev)
