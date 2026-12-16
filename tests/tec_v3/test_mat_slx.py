"""Local synthetic fixtures for the MAT5 to SLX bridge, no vendor runtimes."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

import control_projects as slx
import mat_arrays as mat
import mat_slx as bridge
from test_control_projects import fixture


def pinned(model, arrays, mapping, units=()):
    return bridge.bind(model, arrays, model_sha256=slx.sha(model), mat_sha256=slx.sha(arrays),
                       mapping=mapping, require_units=units)


class MatSlxBridgeTests(unittest.TestCase):
    def setUp(self):
        self.model = fixture(root_gain="+K")
        self.table = mat.export_program("response=[3 -2]\nK=[5 7]", units={"response": "V"})
        self.mapping = [("K", "response")]

    def test_explicit_mapping_no_guess_signed_and_nested(self):
        report = bridge.inspect(self.model, self.table)
        self.assertEqual(report["required"], ["K"])
        self.assertNotIn("[3.0, -2.0]", json.dumps(report))
        ws, data, receipt = pinned(self.model, self.table, self.mapping, [("K", "V")])
        self.assertEqual(json.loads(ws)["variables"], {"K": [[3, -2]]})
        self.assertEqual(receipt["verified"]["workspace_sha256"], slx.sha(ws))
        self.assertEqual(receipt["verified"]["after"], slx.sha(data))
        self.assertEqual(receipt["unselected_arrays"], 1)
        self.assertEqual(receipt["bindings"][0]["unit"], "V")
        self.assertEqual(receipt["bindings"][0]["shape"], [1, 2])
        self.assertEqual(receipt["verified"]["systems_updated"], 2)
        result = slx.slx_project(data)
        self.assertFalse(result["workspace"]["required"])
        for g, signed in zip(result["systems"], ([[3, -2]], [[-3, 2]])):
            self.assertEqual(slx.literal(g["blocks"][0]["params"]["Gain"]), signed)

    def test_wrong_hash_no_fallback(self):
        for model, raw, error in ((fixture(), self.table, "model_hash_mismatch"),
                                  (self.model, mat.encode({"response": [[3, -2]]}), "mat_hash_mismatch")):
            with self.assertRaisesRegex(ValueError, error):
                bridge.bind(model, raw, model_sha256=slx.sha(self.model), mat_sha256=slx.sha(self.table),
                            mapping=self.mapping)

    def test_missing_extra_or_duplicate_names(self):
        for mapping, reason in (([], "explicit_mapping_required"),
                                ([("k", "K")], "missing_workspace_target"),
                                ([("K", "absent")], "missing_mat_array"),
                                ([("K", "K"), ("K", "response")], "duplicate_target"),
                                ([("K", "K"), ("A", "K")], "duplicate_mat_source"),
                                ([("K", "K"), ("A", "response")], "unused_workspace_target")):
            with self.subTest(reason=reason), self.assertRaisesRegex(ValueError, reason):
                pinned(self.model, self.table, mapping)

    def test_units_do_not_convert_or_infer(self):
        for unit, mapping in (("mV", self.mapping), ("V", [("K", "K")])):
            with self.assertRaisesRegex(ValueError, "mismatched_unit"):
                pinned(self.model, self.table, mapping, [("K", unit)])
        with self.assertRaisesRegex(ValueError, "unexpected_unit_target"):
            pinned(self.model, self.table, self.mapping, [("other", "V")])

    def test_shape_limits_and_state_convention(self):
        blocks = "".join(f'<Block BlockType="Gain" SID="{sid}"><P Name="Gain">{key}</P></Block>'
                         for sid, key in enumerate("ABC", 2))
        system = fixture(extra_blocks=blocks)
        arrays = mat.encode({"A": [[0, 1], [0, 0]], "B": [[0], [1]],
                             "C": [[2, 1]], "K": [[1], [0]]})
        with self.assertRaisesRegex(ValueError, "state_workspace_shape_mismatch"):
            pinned(system, arrays, [(k, k) for k in "ABCK"])
        with self.assertRaisesRegex(ValueError, "workspace_matrix_limit"):
            pinned(self.model, mat.encode({"response": [[0]*2049]}), self.mapping)

    def test_cli_dry_run_no_partial_output_no_overwrite(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            model, table = root/"model.slx", root/"table.mat"
            model.write_bytes(self.model)
            table.write_bytes(self.table)
            cmd = [sys.executable, "-B", bridge.__file__, str(model), str(table)]

            def run(args):
                return subprocess.run(cmd+args, capture_output=True, timeout=20)

            report = json.loads(run([]).stdout)
            self.assertEqual(len(list(root.iterdir())), 2)
            args = ["--model-sha256", report["model_sha256"], "--mat-sha256", report["mat_sha256"]]
            bad = root/"bad.slx"
            self.assertNotEqual(run(args+["--map", "K", "Missing", "--output", str(bad)]).returncode, 0)
            self.assertFalse(bad.exists())
            args += ["--map", "K", "response", "--require-unit", "K", "V", "--output"]
            out, config = root/"out.slx", root/"values.json"
            self.assertEqual(run(args+[str(out)]).returncode, 0)
            self.assertEqual(run(args+[str(config)]).returncode, 0)
            self.assertNotEqual(run(args+[str(out)]).returncode, 0)
            self.assertEqual(slx.bind_workspace(self.model, config.read_bytes())[0], out.read_bytes())
            self.assertEqual(model.read_bytes(), self.model)
            self.assertEqual(table.read_bytes(), self.table)


if __name__ == "__main__":
    unittest.main()
