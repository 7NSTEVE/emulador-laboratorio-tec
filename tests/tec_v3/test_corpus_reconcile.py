"""Reconcile small synthetic snapshots. No CLI scan or real corpus is needed."""
import copy
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch
import zipfile

import corpus_reconcile as comparator
from tec_inventory import inventory


class ReconcileTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.base = Path(temp.name)
        self.root = self.base / "private-data"
        self.root.mkdir()
        self.make_zip("model.slx", ["_rels/.rels", "simulink/_rels/part.xml.rels"])
        self.make_zip("project.zip", ["src/.git", "notes.txt"])
        self.make_zip("report.docx", ["word/document.xml"])
        (self.root / "Makefile").write_bytes(b"not executed")
        (self.root / "opaque.exe").write_bytes(b"#!/local/vvp\n:ivl_version test\n")
        self.h0 = inventory(self.root, full=True)
        self.native = {"ok": True, "accessErrors": 0, "unclassifiedFiles": 0, "totalFiles": 5,
                       "extensionCategoryCount": 5, "containerArchivesInspected": 2,
                       "embeddedEntriesInspected": 4,
                       "byExtension": {".slx": 1, ".exe": 1, ".zip": 1, ".docx": 1, "(sin_ext)": 1},
                       "byDetectedFormat": {"simulink_slx": 1, "archive_zip": 1, "ooxml_docx": 1,
                                            "build_makefile": 1, "iverilog_vvp": 1},
                       "embeddedByExtension": {"(sin_ext)": 2, ".rels": 1, ".txt": 1},
                       "byHighestLevel": {"L1": 4, "L3": 1}}
        self.obs = comparator.observe(self.root, self.h0)

    def make_zip(self, name, members):
        with zipfile.ZipFile(self.root / name, "w") as z:
            for member in members:
                z.writestr(member, b"<r/>")

    def result(self):
        return comparator.reconcile(self.native, self.h0, self.obs)

    def test_normalizes_hidden_names_only_and_separates_office(self):
        report = self.result()
        self.assertTrue(report["counts_match"])
        self.assertEqual(report["dotfiles_reclassified"], 2)
        self.assertEqual(self.obs["native_extensionless_dotfiles"], {".git": 1, ".rels": 1})
        self.assertEqual(report["scopes"]["office"], {"containers": 1, "members": 1})
        self.assertEqual(report["native"], {"containers": 2, "members": 4})
        self.assertIsNone(report["bytes"]["native"])
        self.assertEqual(report["bytes"]["metadata"], report["bytes"]["h0"])
        self.assertNotIn("private-data", json.dumps(report))
        self.assertNotIn("opaque.exe", json.dumps(report))

    def test_observation_never_opens_a_zip_member(self):
        with patch.object(zipfile.ZipFile, "open", side_effect=AssertionError("unexpected decompression")):
            self.assertEqual(comparator.observe(self.root, self.h0), self.obs)

    def test_matching_totals_do_not_mask_wrong_members_or_signature(self):
        self.native["embeddedByExtension"].update({".txt": 0, ".xml": 1})
        self.native["byDetectedFormat"].update({"iverilog_vvp": 0, "pe_executable": 1})
        report = self.result()
        self.assertFalse(report["counts_match"])
        self.assertTrue(report["checks"]["native_members"])
        self.assertTrue(report["checks"]["format_totals"])
        self.assertFalse(report["checks"]["embedded_extensions"])
        self.assertFalse(report["checks"]["vvp_header"])

    def test_reports_known_size_discrepancy_and_no_inferred_parity(self):
        self.native["totalBytes"] = 1
        self.native["byHighestLevel"] = {"L9": 5}
        report = self.result()
        self.assertFalse(report["checks"]["native_bytes"])
        self.assertFalse(report["level_caveat"]["per_file_parity_inferred"])
        self.assertEqual(report["level_caveat"]["native_l9_count"], 5)

    def test_snapshot_drift_or_tamper_fails_closed(self):
        old = copy.deepcopy(self.obs)
        self.obs["manifest"] = "other"
        with self.assertRaisesRegex(ValueError, "cross-snapshot"):
            self.result()
        self.obs = old
        self.h0["members"][0]["size"] += 1
        with self.assertRaisesRegex(ValueError, "manifest"):
            self.result()

    def test_reordered_equal_size_zip_does_not_match(self):
        self.make_zip("project.zip", ["notes.txt", "src/.git"])
        with self.assertRaisesRegex(ValueError, "ZIP directory changed"):
            comparator.observe(self.root, self.h0)

    def test_replay_uses_saved_observations_and_never_overwrites(self):
        n, h, out = (self.base / x for x in ("native.json", "h0.json", "one.json"))
        h.write_text(json.dumps(self.h0), encoding="utf8")
        n.write_text(json.dumps(self.native), encoding="utf8")
        cmd = [sys.executable, "-B", comparator.__file__, "--inventory", str(h), "--native", str(n)]
        def invoke(*args):
            return subprocess.run(cmd + list(args), timeout=10, capture_output=True)
        self.assertNotEqual(invoke("--root", self.root, "--output", self.root / "bad.json").returncode, 0)
        self.assertEqual(invoke("--root", self.root, "--output", out).returncode, 0)
        (self.root / "new.txt").write_text("changed", encoding="utf8")
        replay = self.base / "two.json"
        self.assertEqual(invoke("--observations", out, "--output", replay).returncode, 0)
        first, second = (json.loads(p.read_bytes()) for p in (out, replay))
        self.assertIn("observations", second.pop("source_sha256"))
        first.pop("source_sha256")
        self.assertEqual(first, second)
        self.assertNotEqual(invoke("--observations", out, "--output", replay).returncode, 0)


if __name__ == "__main__":
    unittest.main()
