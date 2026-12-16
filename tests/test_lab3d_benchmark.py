"""Offline tests of the benchmark contract. All frame data here are synthetic."""
import hashlib
import json
from pathlib import Path
import unittest
from unittest.mock import patch

if __package__:
    from .test_lab3d_visual_regression import TARGETS, FRAMES, validate_trace, compare_benchmarks, benchmark
else:
    from test_lab3d_visual_regression import TARGETS, FRAMES, validate_trace, compare_benchmarks, benchmark


def fixture(pixels, offset=0):
    logical, scale, _ = TARGETS[pixels]
    # With n=90, element 85 is 40, p99 is 75 and the spike is frame 9.
    frames = [20] * FRAMES
    frames[9] = 75
    frames[20:24] = [40] * 4
    frames = [t + offset for t in frames]
    return {"resolution": logical, "device_pixel_ratio": scale, "window_pixels": pixels,
            "frames_measured": len(frames), "frame_times_ms": frames, "frame_times_order": "chronological",
            "avg_ms": sum(frames) / FRAMES, "avg_fps": 1000 * FRAMES / sum(frames),
            "max_ms": 75 + offset, "p95_ms": 40 + offset, "p99_ms": 75 + offset,
            "load_ms": 700, "wall_time_s": 3, "cpu_time_s": 3.75, "cpu_util_approx_pct": 125,
            "working_set_mb": 800, "private_mb": 1200, "gpu_name": "test", "active_dxgi_adapter_index": 0,
            "graphics_quality": "high", "scene_pixels": pixels,
            "gpu_verified": True, "gpu_verification": "qt-device-dxgi-luid", "gpu_backend": "d3d11",
            "gpu_luid": "0000000000000042", "gpu_software": False,
            "dxgi_adapters": [{"name": "test", "index": 0, "luid": "0000000000000042", "software": False}]}


class BenchmarkContract(unittest.TestCase):
    def test_adapter_must_match_observed_device(self):
        pixels = next(iter(TARGETS))
        data = fixture(pixels)
        for key, alt in (("gpu_verified", False), ("gpu_backend", "unsupported"), ("gpu_software", True),
                         ("gpu_verification", "unverified"), ("gpu_luid", "0"*16),
                         ("gpu_luid", "0000000000000043"), ("active_dxgi_adapter_index", 1),
                         ("gpu_name", "requested"), ("dxgi_adapters", []),
                         ("dxgi_adapters", data["dxgi_adapters"]*2), ("gpu_used_vram_mb", 120),
                         ("gpu_used_nonlocal_mb", 2), ("graphics_quality", "auto"),
                         ("scene_pixels", "0x0"), ("scene_pixels", "9999x720"),
                         ("gpu_request_honored", True), ("active_dxgi_adapter_index", False)):
            with self.subTest(key=key), self.assertRaises(ValueError):
                validate_trace({**data, key: alt}, pixels)
        mismatch = {**data, "requested_dxgi_adapter_index": 1, "gpu_request_honored": False, "gpu_backend": "d3d12"}
        observed = validate_trace(mismatch, pixels)
        self.assertEqual(observed["gpu_luid"], data["gpu_luid"])
        self.assertFalse(observed["gpu_request_honored"])
        with self.assertRaisesRegex(ValueError, "Requested"):
            validate_trace({**mismatch, "gpu_request_honored": True}, pixels)

    def test_local_and_nonlocal_usage_are_optional_not_percentages(self):
        pixels = next(iter(TARGETS))
        data = fixture(pixels)
        data["gpu_used_nonlocal_mb"] = data["dxgi_adapters"][0]["used_nonlocal_mb"] = 127.5
        data["gpu_used_vram_mb"] = data["dxgi_adapters"][0]["used_vram_mb"] = 0
        trace = validate_trace(data, pixels)
        self.assertEqual(trace["gpu_used_nonlocal_mb"], 127.5)
        self.assertEqual(trace["gpu_used_vram_mb"], 0)
        data["gpu_used_nonlocal_mb"] = data["dxgi_adapters"][0]["used_nonlocal_mb"] = -1
        with self.assertRaises(ValueError):
            validate_trace(data, pixels)

    def test_four_distinct_rasters(self):
        for pixels in TARGETS:
            with self.subTest(pixels=pixels):
                data = fixture(pixels)
                check = validate_trace(data, pixels)
                self.assertTrue(check["ok"])
                self.assertEqual(check["max_frame_index_0based"], 9)
                self.assertEqual(check["frames_over_50ms"], 1)
                self.assertEqual(check["p95_ms"], 40)
                self.assertEqual(check["cpu_util_approx_pct"], 125)
                self.assertIsNone(check["gpu_used_vram_mb"])
                self.assertEqual(data["frame_times_ms"][9], 75)

    def test_reject_legacy_sorted_or_inconsistent_data(self):
        pixels = "3840x2160"
        data = fixture(pixels)
        for key, value in (("window_pixels", "1920x1080"), ("device_pixel_ratio", 1),
                           ("frame_times_order", None), ("frame_times_ms", sorted(data["frame_times_ms"])),
                           ("frame_times_ms", [float("nan")] * FRAMES), ("frames_measured", 89),
                           ("p95_ms", 20), ("p99_ms", 40), ("avg_fps", 100), ("cpu_util_approx_pct", 60)):
            with self.subTest(key=key), self.assertRaises(ValueError):
                validate_trace({**data, key: value}, pixels)

    def test_mesa_workload_is_backward_compatible_but_not_interchangeable(self):
        pixels = "1920x1080"
        data = fixture(pixels)
        mesa = {"camera": "Mesa", "benchmark_workload": "Mesa/preset0/orbit+GPE/v1"}
        self.assertEqual(validate_trace(data, pixels), validate_trace({**data, **mesa}, pixels))
        for labels in ({"camera": "Mesa"}, {"benchmark_workload": mesa["benchmark_workload"]},
                       {**mesa, "camera": "Protoboard"},
                       {**mesa, "benchmark_workload": "Mesa/preset1/orbit+GPE/v1"},
                       {"camera": "Protoboard", "benchmark_workload": "Protoboard/preset0/detail-orbit/v1"}):
            with self.subTest(labels=labels), self.assertRaisesRegex(ValueError, "camera or workload"):
                validate_trace({**data, **labels}, pixels)

    def test_performance_failure_is_not_a_missing_trace(self):
        trace = validate_trace(fixture("5120x2880", 30), "5120x2880")
        self.assertTrue(trace["gpu_verified"])
        self.assertLess(trace["fps"], trace["floor_fps"])
        self.assertFalse(trace["ok"])

    def test_fractional_desktop_scale_drives_all_four_physical_targets(self):
        # Emulate the child process and filesystem: this MUST NOT launch Qt.
        assets = b"fixture"
        raw_files = {}
        def simulated(cmd, **kwargs):
            path = Path(cmd[cmd.index("--bench-out") + 1])
            dpr = 1.25 * float(kwargs["env"]["QT_SCALE_FACTOR"])
            self.assertIn("--capture-session", cmd)
            self.assertIn("--no-control-server", cmd)
            if path.name == "dpi-probe.json":
                self.assertEqual(dpr, 1.25)
                data = {"device_pixel_ratio": dpr}
            else:
                logical = cmd[cmd.index("--benchmark") + 1]
                pixels = "x".join(str(round(int(axis)*dpr)) for axis in logical.split("x"))
                data = fixture(pixels)
                self.assertEqual(int(cmd[cmd.index("--frames") + 1]), FRAMES)
            raw_files[path] = json.dumps(data).encode()
        digest = hashlib.sha256(assets).hexdigest()
        result = {"checks": [], "scene_sha256": digest, "binary_sha256": digest}
        with patch("subprocess.run", side_effect=simulated) as proc, \
             patch.object(Path, "read_bytes", autospec=True, side_effect=lambda p: raw_files.get(p, assets)), \
             patch("builtins.print"):
            benchmark(Path("fixture"), result, 2, None)
        self.assertEqual(proc.call_count, 9)
        self.assertEqual([c["window_pixels"] for c in result["checks"]], list(TARGETS) * 2)

    def test_pairs_require_matching_metadata_and_raw_hash(self):
        raw_files = {}
        def report(side, offset):
            checks = []
            for pixels in TARGETS:
                raw = json.dumps(fixture(pixels, offset)).encode()
                raw_files[Path(side) / f"benchmark-{pixels}-01.json"] = raw
                checks.append({"window_pixels": pixels, "trial": 1,
                               "trace_sha256": hashlib.sha256(raw).hexdigest()})
            return {"completed": True, "checks": checks, "binary_sha256": side,
                    "scene_sha256": "scene", "benchmark_conditions": {"repeats": 1}}
        before, after = report("a", 0), report("b", 1)
        def compare():
            with patch.object(Path, "read_text", return_value=json.dumps(before)), \
                 patch.object(Path, "read_bytes", autospec=True, side_effect=raw_files.__getitem__):
                return compare_benchmarks(Path("a/visual.json"), after, Path("b"))
        pairs = compare()["pairs"]
        self.assertEqual(len(pairs), 4)
        self.assertTrue(all(p["delta_b_minus_a"]["p95_ms"] == 1 for p in pairs))
        key = Path("b") / f"benchmark-{next(iter(TARGETS))}-01.json"
        old = raw_files[key]
        for field in ("gpu_luid", "gpu_backend", "graphics_quality", "scene_pixels"):
            altered = json.loads(old)
            if field == "gpu_luid":
                altered[field] = altered["dxgi_adapters"][0]["luid"] = "0000000000000043"
            else:
                altered[field] = {"gpu_backend": "d3d12", "graphics_quality": "light", "scene_pixels": "1280x720"}[field]
            raw_files[key] = json.dumps(altered).encode()
            after["checks"][0]["trace_sha256"] = hashlib.sha256(raw_files[key]).hexdigest()
            with self.assertRaisesRegex(ValueError, "mismatched GPU"):
                compare()
        raw_files[key] = old
        after["checks"][0]["trace_sha256"] = hashlib.sha256(old).hexdigest()
        before["scene_sha256"] = "other"
        with self.assertRaisesRegex(ValueError, "different"):
            compare()
        before["scene_sha256"] = "scene"
        before["checks"][0]["trace_sha256"] = "changed"
        with self.assertRaisesRegex(ValueError, "changed"):
            compare()
        del before["benchmark_conditions"]
        with self.assertRaisesRegex(ValueError, "legacy"):
            compare()


if __name__ == "__main__":
    unittest.main()
