"""Time-domain export and no-resampling checks; synthetic values only."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

import capture_csv as voltage
import slx_capture as trace


def example():
    return {"ok": True, "status": "simulated", "sampleCount": 4,
            "time": [-0.0001, 0, 0.05, 0.1003], "primarySignal": [-0.0, 0.1, -0.15, 0.4]}


class SlxCaptureTests(unittest.TestCase):
    def test_voltage_uses_existing_adapter_without_resampling(self):
        for delimiter in (",", "\t"):
            sim = example()
            data = trace.export_trace(sim, unit="V", channel="out", model_sha256="a"*64,
                                      delimiter=delimiter)
            capture = voltage.parse(data, delimiter)
            self.assertEqual(capture["time_s"], sim["time"])
            self.assertEqual(capture["channels_V"]["out"], sim["primarySignal"])
            self.assertFalse(voltage.measure(capture)["uniform_time"])
            self.assertEqual(trace.read_trace(data, channel="out", delimiter=delimiter)["model_sha256"], "a"*64)
            same = trace.compare_capture(sim, data, channel="out", unit="V", delimiter=delimiter)
            self.assertTrue(same["same_time_bits"] and same["same_value_bits"])
            self.assertFalse(same["resampled"])

    def test_nonvolt_is_not_mislabeled_or_scaled(self):
        for unit in ("A", "rad/s", "1", "mV"):
            data = trace.export_trace(example(), unit=unit)
            result = trace.read_trace(data)
            self.assertEqual((result["adapter"], result["unit"]), ("generic", unit))
            self.assertEqual(result["samples"], example()["primarySignal"])
            with self.assertRaises(ValueError):
                voltage.parse(data)
            with self.assertRaisesRegex(ValueError, "incompatible_units"):
                trace.compare_capture(example(), data, unit="V")

    def test_reject_missing_samples_grid_change_and_padding(self):
        data = trace.export_trace(example(), unit="V")
        with self.assertRaisesRegex(ValueError, "time_grid_mismatch"):
            trace.compare_capture(example(), data.replace(b"0.1003,", b"0.1004,"), unit="V")
        with self.assertRaisesRegex(ValueError, "missing_samples"):
            trace.compare_capture(example(), data.replace(b",-0.15", b","), unit="V")
        padded = b"# GW Instek GDS-1202B - Emulador\ntime_s,primary_V\n0,0\n1,0\n"
        with self.assertRaisesRegex(ValueError, "display_padding"):
            trace.read_trace(padded)

    def test_raw_comparison_and_signed_zero(self):
        data = trace.export_trace(example(), unit="V")
        result = trace.compare_capture(example(), data.replace(b",-0.0", b",0.0"), unit="V")
        self.assertFalse(result["same_value_bits"])
        self.assertEqual(result["max_abs_error"], 0)
        result = trace.compare_capture(example(), data.replace(b",-0.15", b",0.35"), unit="V")
        self.assertEqual(result["max_abs_error"], 0.5)
        self.assertEqual(result["rms_error"], .25)

    def test_no_undocumented_default_or_bad_samples(self):
        for patch in ({"ok": False}, {"sampleCount": 3}, {"missingVariables": ["A"]},
                      {"status": "missing_workspace_variables"}, {"time": [0, 0, 1, 2]},
                      {"primarySignal": [None, 1, 2, 3]}, {"time": [0, 1, 2, float("inf")]},
                      {"primarySignal": [True, 2, 3, 4]}):
            with self.assertRaises(ValueError):
                trace.export_trace({**example(), **patch}, unit="V")
        for unit in ("", None, "V\n", "=1+2", "A,0"):
            with self.assertRaises(ValueError):
                trace.export_trace(example(), unit=unit)
        with self.assertRaises(ValueError):
            trace.export_trace(example(), channel="CH1", unit="V")

    def test_generic_metadata_and_rows_must_agree(self):
        data = trace.export_trace(example(), unit="A")
        for bad in (data.replace(b'"unit":"A"', b'"unit":"V"'),
                    data.replace(b'primary_value', b'primary_V'),
                    data.replace(b"0.1003,", b"0.05,"), data.replace(b",-0.15", b",nan"),
                    data.replace(b'"unit":"A"', b'"unit":"A","unit":"A"')):
            with self.assertRaises(ValueError):
                trace.read_trace(bad)

    def test_cli_compare_does_not_overwrite(self):
        with tempfile.TemporaryDirectory() as folder:
            base = Path(folder)
            source, out = base/"trace.json", base/"signal.tsv"
            source.write_text(json.dumps(example()), encoding="utf-8")
            cmd = [sys.executable, "-B", trace.__file__, str(source), "--unit", "V"]

            def run(option):
                return subprocess.run(cmd+[option, str(out)], capture_output=True, timeout=20)

            self.assertEqual(run("--output").returncode, 0)
            first = out.read_bytes()
            self.assertTrue(json.loads(run("--compare").stdout)["same_value_bits"])
            self.assertNotEqual(run("--output").returncode, 0)
            self.assertEqual(first, out.read_bytes())


if __name__ == "__main__":
    unittest.main()
