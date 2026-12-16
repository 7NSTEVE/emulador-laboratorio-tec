"""Strict-mode positive controls, fail-closed diagnostics, and label isolation."""
from io import BytesIO
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch
from zipfile import ZipFile

import circuit_interchange as ci
import proteus_sequential as seq
import proteus_verified as pv
from proteus_v3 import read_project, summary
from test_proteus_74ls386 import gate
from test_proteus_sequential import source, frames
from test_proteus_v3 import archive, fixture, st


def named_wires(bridge):
    """LOGICSTATE and probe share a label; optional *explicit* junction."""
    files = fixture(bridge=bridge, label=b"CLOCK")
    db, ds = files["ROOT.CDB"], files["ROOT.DSN"]
    for model, pin in [(b"LOGICSTATE", b"Q0"), (b"LOGICPROBE", b"D0")]:
        db = db.replace(st(b"P")+st(b"1"), st(pin)+st(b"1"), 1)
        db = db.replace(st(b"TEST")*2, st(model)*2, 1)
        ds = ds.replace(st(b"TEST"), st(model), 1)
    files["ROOT.CDB"], files["ROOT.DSN"] = db, ds
    return archive(files)


class StrictProteusTest(unittest.TestCase):
    def setUp(self):
        tmp = TemporaryDirectory(prefix="verified_logic_")
        self.addCleanup(tmp.cleanup)
        self.path = Path(tmp.name) / "synthetic.pdsprj"

    def blocked(self, raw):
        self.path.write_bytes(raw)
        # No speculative combinational view or sequential solver is permitted
        # before a blocked decision; even looking at frames is unnecessary.
        with (patch.object(ci, "propagate", side_effect=AssertionError("unexpected propagation")),
              patch.object(seq, "simulate", side_effect=AssertionError("unexpected execution")),
              self.assertRaises(pv.Blocked) as blocked):
            pv.simulate_verified(self.path, None)
        report = blocked.exception.report
        self.assertFalse(report["simulated"])
        self.assertFalse(report["ready"])
        self.assertNotIn("trace", report)
        self.assertEqual(self.path.read_bytes(), raw)
        return report

    def test_open_set_reset_never_become_zero(self):
        result = self.blocked(source("floating"))
        self.assertEqual(result["blockers"]["open_4013_control"], ["21.R", "21.S"])
        self.assertEqual(result["clock_and_controls"]["21"], {"CLK": "11"})

    def test_same_label_is_not_explicit_connectivity(self):
        result = self.blocked(named_wires(False))
        self.assertEqual((result["explicit_nets"], result["candidate_nets_not_used"]), (2, 1))
        self.assertEqual(result["blockers"]["input_without_explicit_driver"], ["49.D0"])
        self.assertEqual(result["unmerged_driver_candidates"]["49.D0"]["not_connected_to"], ["12.Q0"])
        self.path.write_bytes(named_wires(True))
        run = pv.simulate_verified(self.path, [{"t_ns": 0, "drives": {"12": 1}}])
        self.assertEqual(run["trace"][0]["settled_probes"], {"49": 1})

    def test_unsupported_control_and_contention_stop_execution(self):
        generated = self.blocked(source("generated"))
        self.assertEqual(generated["blockers"]["derived_4013_control"], ["22.CLK"])
        competing = self.blocked(source("contended"))
        self.assertIn("multiple_drivers", competing["blockers"])
        self.assertIn("31.D0", competing["blockers"]["ambiguous_input"])

    def test_missing_xor_input_and_wrong_package(self):
        self.assertEqual(self.blocked(gate(open_b=True))["blockers"]["open_input"], ["12.B"])
        self.assertEqual(self.blocked(gate(package=b"SO14"))["rejected_xor"], {"12": "unverified_package"})

    def test_verified_xor_truth_with_explicit_sources(self):
        self.path.write_bytes(gate())
        stream = [{"t_ns": i, "drives": {"10": i >> 1, "11": i & 1}} for i in range(4)]
        run = pv.simulate_verified(self.path, stream)
        self.assertEqual([row["settled_probes"]["13"] for row in run["trace"]], [0, 1, 1, 0])
        self.assertEqual(run["verified_xor"], ["12"])
        with self.assertRaisesRegex(ValueError, "TTL"):
            pv.simulate_verified(self.path, stream, vdd=10)

    def test_verified_sequential_capture_and_retention(self):
        raw = source("direct")
        self.path.write_bytes(raw)
        stream = frames((0, 0, 1, 1), (0, 0, 0, 1), (1, 0, 0, 1), (0, 0, 0, 0), (1, 0, 0, 0))
        result = pv.simulate_verified(self.path, stream)
        self.assertTrue(result["simulated"])
        self.assertEqual(result["scope"], "root_only")
        self.assertEqual(result["project_integral_status"], "not_verified")
        self.assertEqual(result["project_integral_blockers"], {})
        self.assertFalse(result["project_integral_ready"])
        self.assertEqual([row["settled_probes"]["31"] for row in result["trace"]], [0, 0, 1, 1, 0])
        self.assertEqual(self.path.read_bytes(), raw)

    def test_explicit_initialization_and_inputs_required(self):
        self.path.write_bytes(source("direct"))
        for stream in (frames((0, 0, 0, 1)), frames((0, 1, 1, 1)), frames((0, 0, 1, "X")),
                       frames((0, 0, 1, True)), frames((0, 0, 1, 2)), frames((0, 0, 1)),
                       frames((0, 0, 1, 1), (0, 0, 0, 1), step=1), []):
            with self.subTest(stream=stream), self.assertRaises(ValueError):
                pv.simulate_verified(self.path, stream)

    def test_audit_never_simulates_and_separates_parse_failures(self):
        self.path.write_bytes(source("direct"))
        self.path.with_name("open.PDSPRJ").write_bytes(source("floating"))
        self.path.with_name("invalid.pdsprj").write_bytes(b"invalid")
        with patch.object(ci, "propagate", side_effect=AssertionError("unexpected propagation")):
            result = pv.audit(self.path.parent)
            self.assertEqual(ci.encoded(result), ci.encoded(pv.audit(self.path.parent)))
        totals = result["totals"]
        self.assertEqual([totals[k] for k in ("files", "failed", "eligible", "blocked", "simulated")],
                         [3, 1, 1, 1, 0])
        self.assertNotIn("invalid.pdsprj", str(result))

    def test_default_import_view_preserved(self):
        self.path.write_bytes(gate())
        preflight = ci.import_project(self.path, derive_view=False)
        self.assertNotIn("view", preflight)
        self.assertEqual(ci.edit(preflight, []), ci.import_project(self.path))

    def test_nested_schematics_and_lib_members_do_not_verify_a_project(self):
        seed = gate(model=b"74LS08", modfile=b"DRIVER.LIB")
        self.path.write_bytes(seed)
        stream = [{"t_ns": i, "drives": {"10": i >> 1, "11": i & 1}} for i in range(4)]
        root_only = pv.simulate_verified(self.path, stream)
        self.assertEqual(root_only["scope"], "root_only")
        self.assertFalse(root_only["project_integral_ready"])
        self.assertEqual(root_only["project_integral_blockers"], {"unresolved_model_reference": 1})
        before = ci.import_project(self.path, derive_view=False)["projection"]
        with ZipFile(BytesIO(seed)) as z:
            files = {name: z.read(name) for name in z.namelist()}
        with ZipFile(BytesIO(named_wires(True))) as z:
            child = z.read("ROOT.DSN")  # Same local label/IDs in both candidate paths.
        additions = {"Sheets/á/Cell.Dsn": child, "Sheets/B/Cell.Dsn": child,
                     "Sheets/C/Fake.DSN": b"x" + child,
                     "Libs/A/Driver.Lib": b"opaque\x00\xff", "Libs/B/Driver.Lib": b"opaque\x00\xff"}
        raw = archive({**files, **additions})
        self.path.write_bytes(raw)
        details = read_project(self.path, include_scope=True)
        covered = details["design_scope"]
        counts = {"opaque_library_member": 2, "unrecognized_dsn_member": 1,
                  "unresolved_hierarchy": 2, "unresolved_model_reference": 1}
        self.assertEqual(covered["project_integral_status"], "blocked")
        self.assertEqual(covered["project_integral_blockers"], counts)
        self.assertFalse(covered["project_integral_ready"])
        self.assertEqual(covered["model_references"],
                         [{"part": "91", "type": "MODFILE", "reference": "DRIVER.LIB",
                           "status": "unresolved_external"}])
        members = covered["design_members"]
        self.assertEqual([m["original_path"] for m in members], list(additions))
        self.assertEqual([m["path"] for m in members], [name.upper() for name in additions])
        self.assertEqual([m["sha256"] for m in members], [ci.digest(payload) for payload in additions.values()])
        self.assertEqual([m["bytes"] for m in members], [len(payload) for payload in additions.values()])
        self.assertEqual([m["header"] for m in members],
                         ["isis_signature", "isis_signature", "unrecognized", "not_verified", "not_verified"])
        self.assertTrue(all(m["coverage"] == "opaque" and m["status"] == "preserved_uninterpreted" for m in members))
        self.assertEqual(members[0]["sha256"], members[1]["sha256"])
        self.assertEqual(members[3]["sha256"], members[4]["sha256"])
        public = summary(details)
        self.assertEqual(public["project_integral_blockers"], counts)
        self.assertNotIn("Cell.Dsn", str(public))
        self.assertNotIn("DRIVER.LIB", str(public))

        after, sidecar = ci.import_proteus_project(self.path, include_scope=True)
        self.assertEqual(sidecar, covered)
        self.assertEqual(after, ci.import_project(self.path, derive_view=False))
        self.assertNotIn("design_scope", after["projection"])
        self.assertEqual(after["projection"]["sections"], before["sections"])
        self.assertEqual(after["projection"]["pin_map"], before["pin_map"])
        self.assertEqual(after["projection"]["model_references"], before["model_references"])
        checked = pv.assess(self.path)
        self.assertTrue(checked["ready"])  # Eligible ROOT, not whole project.
        self.assertFalse(checked["simulated"])
        self.assertFalse(checked["project_integral_ready"])
        self.assertEqual(checked["project_integral_blockers"], counts)
        trace = pv.simulate_verified(self.path, stream)
        self.assertEqual(trace["trace"], root_only["trace"])
        self.assertEqual([row["settled_probes"]["13"] for row in trace["trace"]], [0, 0, 0, 1])
        self.assertEqual(trace["scope"], "root_only")
        self.assertFalse(trace["project_integral_ready"])
        self.assertEqual(self.path.read_bytes(), raw)


if __name__ == "__main__":
    unittest.main()
