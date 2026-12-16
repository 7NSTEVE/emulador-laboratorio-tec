"""Native CLI differential tests use the existing, generated XOR fixture only."""
import argparse
from copy import deepcopy
from pathlib import Path
import sys
from tempfile import TemporaryDirectory
import unittest

import circuit_interchange as ci
import proteus_74ls386 as ls
import proteus_native_check as nc
from test_proteus_74ls386 import gate


def fixture_probe():
    """Observe the CLI's numeric self-check; never request real project edits."""
    with TemporaryDirectory(prefix="proteus_check_") as directory:
        path = Path(directory) / "synthetic.pdsprj"
        path.write_bytes(gate(open_b=True))
        original = ci.digest(path.read_bytes())
        overlay = ci.import_project(path)
        native = nc.inspect_one(path)
        numeric = nc.native("--v3-roundtrip", path, numeric_probe="INST_10=2")
        logic = ls.evaluate(overlay, {"10": 1, "11": 0})["logic"]
        rejected = False
        try:
            ls.evaluate(overlay, {"10": 2})
        except ValueError:
            rejected = True
        ci.require(original == ci.digest(path.read_bytes()), "fixture changed")
        return {"schema": "tec.proteus-cli-fixture/1", "scope": "synthetic_open_xor_only",
                "cli_sha256": ci.digest(nc.CLI.read_bytes()), "source_unchanged": True,
                "native_xor_mapped_with_open_pin": native["xor_mapped_with_open_pin"],
                "native_report": native["native_digital_report"],
                "native_ir_numeric_attempt": {"spec": "INST_10=2", "result": numeric},
                "ternary_rejects_2": rejected, "ternary_probe_with_open_B": logic["probes"]["13"],
                "limits": ["native_probe_value_not_exposed", "no_pds_rewrite", "no_external_simulator"]}


class PartitionTest(unittest.TestCase):
    def test_different_names_same_partition(self):
        r = nc.partition({"A": "1", "B": "1", "C": None},
                         {"A": "z", "B": "z", "C": None}, 1, 1)
        self.assertTrue(r["same_partition"])

    def test_pin_swap_does_not_change_counts_but_changes_pairs(self):
        r = nc.partition({"A": "1", "B": "1", "C": "2", "D": "2"},
                         {"A": "1", "B": "2", "C": "1", "D": "2"}, 2, 2)
        self.assertFalse(r["same_partition"])
        self.assertEqual((r["additional_pin_pairs"], r["lost_pin_pairs"]), (2, 2))

    def test_no_new_pair_is_needed_to_detect_a_changed_open_pin(self):
        r = nc.partition({"A": "1", "B": None}, {"A": None, "B": "x"}, 1, 1)
        self.assertEqual(r["changed_nc"], ["A", "B"])
        self.assertFalse(r["same_partition"])
        with self.assertRaisesRegex(ValueError, "pin IDs"):
            nc.partition({"A": "1"}, {"B": "1"}, 1, 1)

    def test_merges_count_pin_pairs_not_number_of_labels(self):
        ref = {str(k): ("a" if k < 3 else "b") for k in range(7)}
        r = nc.partition(ref, dict.fromkeys(ref, "one"), 2, 1)
        self.assertEqual(r["additional_pin_pairs"], 3*4)
        self.assertEqual(r["lost_pin_pairs"], 0)
        self.assertEqual(r["joined_reference_nets"], [["a", "b"]])


@unittest.skipUnless(nc.CLI.is_file(), "local lab_cli target not built")
class NativeTest(unittest.TestCase):
    def setUp(self):
        tmp = TemporaryDirectory(prefix="native_pds_")
        self.addCleanup(tmp.cleanup)
        self.path = Path(tmp.name) / "xor.pdsprj"
        self.path.write_bytes(gate())
        self.original = self.path.read_bytes()

    def tearDown(self):
        self.assertEqual(self.original, self.path.read_bytes())

    def test_real_native_import_and_neutral_report(self):
        report = nc.inspect_one(self.path)
        self.assertTrue(report["against_explicit"]["same_partition"])
        self.assertTrue(report["against_label_candidates"]["same_partition"])
        self.assertTrue(report["decoded_counts_match"])
        self.assertEqual(report["neutral_self_check"]["editsApplied"], 0)
        self.assertEqual(report["sha256"], ci.digest(self.original))

    def test_comparator_rejects_identity_and_detects_count_preserving_swaps(self):
        doc = ci.import_project(self.path)
        raw = nc.native("--v3-inspect", self.path)
        altered = deepcopy(raw)
        gate_row = next(r for r in altered["elements"] if r["kind"] == "74LS386")
        labels = dict(p.split("=", 1) for p in gate_row["pins"])
        labels["A"], labels["B"] = labels["B"], labels["A"]
        gate_row["pins"] = [p + "=" + label for p, label in labels.items()]
        verdict = nc.compare(doc, altered)["against_explicit"]
        self.assertFalse(verdict["same_partition"])
        self.assertEqual(verdict["lost_pin_pairs"], 2)
        self.assertEqual(verdict["additional_pin_pairs"], 2)
        altered["rootSha256"] = "0"*64
        with self.assertRaisesRegex(ValueError, "same source"):
            nc.compare(doc, altered)

    def test_open_b_probe_is_not_a_vsm_result(self):
        probe = fixture_probe()
        self.assertTrue(probe["source_unchanged"])
        self.assertTrue(probe["ternary_rejects_2"])
        self.assertEqual(probe["ternary_probe_with_open_B"], "X")
        # Do not encode acceptance of invalid values as a requirement.
        self.assertIn("ok", probe["native_ir_numeric_attempt"]["result"])

    def test_report_is_reproducible_and_does_not_include_the_source_path(self):
        report = nc.audit(self.path.parent)
        self.assertEqual(report["totals"]["unique"], 1)
        self.assertEqual(ci.encoded(report), ci.encoded(nc.audit(self.path.parent)))
        self.assertNotIn(b"xor.pdsprj", ci.encoded(report))


if __name__ == "__main__":
    if "--evidence" in sys.argv:
        parser = argparse.ArgumentParser()
        parser.add_argument("--evidence", type=Path, required=True)
        ns = parser.parse_args()
        ci.save(fixture_probe(), ns.evidence)
    else:
        unittest.main()
