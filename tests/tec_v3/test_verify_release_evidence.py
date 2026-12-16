"""Isolated, synthetic metadata tests: no checkout operations or execution."""
from copy import deepcopy
import hashlib
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from evidence_matrix import assemble
import verify_release_evidence as release


def write(path, obj):
    path.write_text(json.dumps(obj, sort_keys=True), encoding="utf8")


class ReleaseTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name).resolve()
        self.ev = self.root / release.EVIDENCE
        self.ev.mkdir(parents=True)
        self.build = self.root / "build"
        self.state = {"worktrees": 1, "single_checkout": True, "head": "a" * 40, "branch": "example"}
        self.enterContext(patch.object(release, "git_state", return_value=self.state))
        self.enterContext(patch.object(release, "ROOT", self.root))
        self.enterContext(patch.object(release, "CORE", {"CMakeLists.txt"}))
        (self.root / "CMakeLists.txt").write_bytes(b"# fixture")
        self.cache = self.build / "CMakeCache.txt"
        self.cache.write_text(f"CMAKE_HOME_DIRECTORY:INTERNAL={self.root}\n"
                              f"CMAKE_CACHEFILE_DIR:INTERNAL={self.build}\n", encoding="utf8")
        self.manifest = dict(self.state, checkout=str(self.root), cmake_source_matches=True,
                             release_sha256={})
        for name in release.RELEASE:
            payload = b"not executable " + name.encode()
            (self.build / name).write_bytes(payload)
            self.manifest["release_sha256"][name] = hashlib.sha256(payload).hexdigest()
        self.evidence = self.ev / "measurement.json"
        write(self.evidence, {"fixture": True})
        status = {"state": "passed", "evidence": [self.evidence.name], "note": "synthetic"}
        self.claims = [{"family": "fixture", "version": "1", "direction": "import", "scope": "local",
                        "gates": {"recognize": status, "simulate": status}}]
        self.matrix = assemble(self.claims, self.ev)
        self.publish(2)

    def publish(self, index):
        write(self.ev / f"ronda{index}-arbol-compartido.json", self.manifest)
        write(self.ev / f"compuertas-ronda{index}.json", self.claims)
        write(self.ev / f"matriz-evidencia-v3-ronda{index}.json", self.matrix)

    def verify(self, number=None):
        return release.verify(self.root, round_number=number)

    def test_latest_is_numeric_deterministic_no_automatic_promotions(self):
        self.publish(10)
        report = self.verify()
        self.assertEqual(report, self.verify())
        self.assertTrue(report["ok"], report)
        self.assertEqual(report["round"], 10)
        self.assertEqual(report["contiguous_counts"], {"1": 1})
        self.assertEqual(self.verify(2)["round"], 2)
        self.assertFalse(self.verify(77)["ok"])
        self.assertNotIn(str(self.root), json.dumps(report))

    def test_incomplete_new_round_never_falls_back_silently(self):
        write(self.ev / "matriz-evidencia-v3-ronda11.json", self.matrix)
        result = self.verify()
        self.assertFalse(result["ok"])
        self.assertEqual(result["errors"][0]["code"], "required_file_missing")
        self.assertTrue(self.verify(2)["ok"])

    def test_detects_stale_cmake_and_another_checkout(self):
        self.cache.write_text("CMAKE_HOME_DIRECTORY:INTERNAL=X:/different\n", encoding="utf8")
        response = self.verify()
        self.assertFalse(response["checks"]["cmake_build"])
        self.assertFalse(response["checks"]["cmake_source"])
        self.assertFalse(response["ok"])
        self.manifest["checkout"] = str(self.root.parent)
        self.publish(2)
        self.assertFalse(self.verify()["checks"]["checkout"])
        self.assertEqual(release.verify(self.root.parent)["errors"][0]["code"], "foreign_checkout")

    def test_detects_other_head_or_more_worktrees(self):
        self.state.update(single_checkout=False, worktrees=2, head="b" * 40)
        report = self.verify()
        self.assertFalse(report["checks"]["git_identity"])
        self.assertFalse(report["checks"]["checkout"])

    def test_release_changed_and_missing_source_module(self):
        (self.build / "lab_gui.exe").write_bytes(b"stale")
        self.manifest["module_sha256"] = {"tools/tec_v3/missing.py": "1" * 64}
        self.publish(2)
        report = self.verify()
        self.assertFalse(report["ok"])
        self.assertEqual({e["code"] for e in report["errors"]},
                         {"release_hash_mismatch", "module_missing"})

    def test_no_later_gate_jump_or_note_drift(self):
        self.matrix["claims"][0]["verified_through"] = 5
        self.publish(2)
        result = self.verify()
        self.assertFalse(result["checks"]["reassembled"])
        self.assertFalse(result["checks"]["contiguous_gates"])
        self.matrix = assemble(self.claims, self.ev)
        self.matrix["claims"][0]["gates"]["simulate"]["note"] = "edited"
        self.publish(2)
        self.assertFalse(self.verify()["ok"])

    def test_missing_evidence_and_tamper_are_distinct(self):
        write(self.evidence, {"fixture": False})
        self.assertEqual(self.verify()["errors"][0]["code"], "evidence_hash_mismatch")
        self.evidence.unlink()
        self.assertEqual(self.verify()["errors"][0]["code"], "evidence_missing")

    def test_rejects_paths_outside_snapshot_before_replaying(self):
        for name in ("../secret.json", "D:/data.json", "/etc/data.json", "a\\share.json"):
            with self.subTest(name=name):
                modified = deepcopy(self.matrix)
                modified["sources_sha256"] = {name: "b" * 64}
                write(self.ev / "matriz-evidencia-v3-ronda2.json", modified)
                with patch.object(release, "assemble") as builder:
                    report = self.verify()
                    self.assertFalse(report["ok"])
                    builder.assert_not_called()

    def test_linked_payload_changed_even_if_parent_json_is_valid(self):
        saved = self.ev / "recorded.tsv"
        saved.write_bytes(b"past")
        write(self.evidence, {"trace": release.file_hash(saved)})
        self.matrix = assemble(self.claims, self.ev)
        self.publish(2)
        with patch.dict(release.LINKS, {self.evidence.name: {"trace": saved.name}}):
            self.assertTrue(self.verify()["ok"])
            saved.write_bytes(b"changed")
            report = self.verify()
            self.assertFalse(report["ok"])
            self.assertTrue(report["checks"]["evidence_hashes"])
            self.assertFalse(report["checks"]["linked_artifacts"])
