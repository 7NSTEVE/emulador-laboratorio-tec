#!/usr/bin/env python3
"""Verify all 4 external reference adapters (sigrok, OpenModelica, Verilator, simavr)
run natively on Windows x64 with zero WSL2 invocation."""
from __future__ import annotations

import os
import sys
import unittest
from pathlib import Path
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
if str(ROOT / "tools" / "tec_v3") not in sys.path:
    sys.path.insert(0, str(ROOT / "tools" / "tec_v3"))

import modelica_adapter
import sigrok_adapter
import simavr_adapter
import verilator_adapter
import native_mingw


def encode_uart_8n1(data: list[int], samples_per_bit: int = 16) -> list[int]:
    bits = [1] * (samples_per_bit * 2)
    for byte in data:
        bits.extend([0] * samples_per_bit)
        for i in range(8):
            bits.extend([(byte >> i) & 1] * samples_per_bit)
        bits.extend([1] * samples_per_bit)
    bits.extend([1] * (samples_per_bit * 2))
    return bits


def official_uart_request(**overrides):
    return {
        "kind": "protocol_decode", "protocol": "uart", "capture_id": "mtk3339_8n1_9600",
        "start_sample": 34, "sample_count": 866, "expected": [0x31, 0x39, 0x2C, 0x33],
        **overrides,
    }


class NativeExternalAdaptersTests(unittest.TestCase):
    def test_sigrok_native_windows(self) -> None:
        baud, spb = 9600, 16
        samples = encode_uart_8n1([0x55, 0xA6], spb)
        sr = sigrok_adapter.evaluate({
            "kind": "uart_8n1",
            "baudrate": baud,
            "sample_rate_hz": baud * spb,
            "samples": samples,
            "expected": [0x55, 0xA6],
        })
        self.assertTrue(sr["ok"])
        self.assertEqual(sr.get("runtime"), "native-windows-x64")
        self.assertEqual(sr["bytes"], [0x55, 0xA6])

    def test_sigrok_official_uart_capture_windows(self) -> None:
        with patch.dict(os.environ, {"LAB_USE_WSL": "0"}):
            result = sigrok_adapter.evaluate(official_uart_request())
        self.assertTrue(result["ok"], result)
        self.assertEqual(result["runtime"], "native-windows-x64")
        self.assertEqual(result["source_format"], "sigrok_sr")
        self.assertEqual(result["capture_type"], "physical_reference_example")
        self.assertEqual(result["capture_sha256"], "561343ebf500406aabb2d2f3c801a22eaf0a975fe859771b06005619e5e6643a")
        self.assertEqual((result["channel"], result["sample_rate_hz"], result["baudrate"]), ("TX", 200_000, 9600))
        self.assertEqual(result["bytes"], [0x31, 0x39, 0x2C, 0x33])
        self.assertEqual((result["start_sample"], result["sample_count"], result["capture_sample_count"]),
                         (34, 866, 845_282))
        self.assertEqual(result["sample_window_sha256"], "aec6314a3ec2d14e6b1bedce3f2ac4fa6f5ef7778a44d97e197182422036d147")
        self.assertEqual(len(result["frames"]), 4)
        for frame in result["frames"]:
            self.assertLessEqual(55, frame["start_sample"])
            self.assertLess(frame["start_sample"], frame["end_sample"])
            self.assertLessEqual(frame["end_sample"], 900)

    def test_sigrok_official_uart_rejects_wrong_format_window_or_wsl(self) -> None:
        invalid_requests = [
            official_uart_request(protocol="spi"), official_uart_request(capture_id="other"),
            official_uart_request(path="any.vcd"), official_uart_request(start_sample=True),
            official_uart_request(start_sample=-1), official_uart_request(sample_count=255),
            official_uart_request(sample_count=262_145), official_uart_request(start_sample=845_000, sample_count=900),
            official_uart_request(expected=[256]), official_uart_request(expected=[]),
        ]
        with patch.object(sigrok_adapter, "_read_official_uart_window") as read_window, \
             patch.object(sigrok_adapter, "_evaluate_native") as run_native:
            for request in invalid_requests:
                with self.subTest(request=request), self.assertRaises(ValueError):
                    sigrok_adapter.evaluate(request)
            with patch.dict(os.environ, {"LAB_USE_WSL": "1"}), self.assertRaisesRegex(ValueError, "requires native"):
                sigrok_adapter.evaluate(official_uart_request())
            read_window.assert_not_called()
            run_native.assert_not_called()

    def test_sigrok_official_uart_rejects_changed_capture_or_executable(self) -> None:
        with patch.dict(os.environ, {"LAB_USE_WSL": "0"}), \
             patch.object(sigrok_adapter, "_evaluate_native") as run_native:
            with patch.object(sigrok_adapter, "_CAPTURE_SHA256", "0" * 64), \
                 self.assertRaisesRegex(RuntimeError, "capture size or SHA-256 mismatch"):
                sigrok_adapter.evaluate(official_uart_request())
            with patch.object(sigrok_adapter, "_OFFICIAL_EXE_SHA256", "0" * 64), \
                 self.assertRaisesRegex(RuntimeError, "executable size or SHA-256 mismatch"):
                sigrok_adapter.evaluate(official_uart_request())
            run_native.assert_not_called()

    def test_openmodelica_native_windows(self) -> None:
        om = modelica_adapter.evaluate({"kind": "first_order_decay", "tau_s": 0.001, "initial": 5.0, "stop_s": 0.005})
        self.assertTrue(om["ok"])
        self.assertEqual(om.get("runtime"), "native-windows-x64")
        self.assertLess(om["absolute_error"], 1e-6)

    def test_verilator_native_windows(self) -> None:
        vr = verilator_adapter.evaluate({"kind": "unsigned_adder", "width": 8, "a": 250, "b": 17})
        self.assertTrue(vr["ok"])
        self.assertEqual(vr.get("runtime"), "native-windows-x64")
        self.assertEqual(vr["sum"], 267)
        self.assertEqual(vr["carry"], 1)

    def test_simavr_native_windows(self) -> None:
        av = simavr_adapter.evaluate({"kind": "avr_add", "a": 200, "b": 75})
        self.assertTrue(av["ok"])
        self.assertEqual(av.get("runtime"), "native-windows-x64")
        self.assertEqual(av["value"], 19)
        self.assertEqual(av["expected"], 19)

    def test_simavr_avr_hex_native_windows(self) -> None:
        # LDI R16,0x2A (0xE20A); LDI R17,0x10 (0xE110); ADD R16,R17 (0x0F01); RJMP . (0xCFFF)
        rec_bytes = bytes([0x08, 0x00, 0x00, 0x00, 0x0A, 0xE2, 0x10, 0xE1, 0x01, 0x0F, 0xFF, 0xCF])
        chk = (-sum(rec_bytes)) & 0xFF
        hex_txt = ":" + (rec_bytes + bytes([chk])).hex().upper() + "\n:00000001FF\n"
        res = simavr_adapter.evaluate({"kind": "avr_hex", "hex_text": hex_txt, "steps": 6})
        self.assertTrue(res["ok"])
        self.assertEqual(res.get("runtime"), "native-windows-x64")
        self.assertEqual(res["registers"][16], 0x3A)
        self.assertGreater(res["cycles"], 0)

    def test_sigrok_spi_sampled_protocol_decode(self) -> None:
        # SPI Mode 0 byte 0xA5 (MSB-first: 1,0,1,0,0,1,0,1)
        bits = [1, 0, 1, 0, 0, 1, 0, 1]
        clk, mosi, cs = [0, 0], [0, 0], [1, 0]
        for b in bits:
            clk.extend([0, 0, 1, 1])
            mosi.extend([b, b, b, b])
            cs.extend([0, 0, 0, 0])
        clk.extend([0, 0]); mosi.extend([0, 0]); cs.extend([1, 1])
        res = sigrok_adapter.evaluate({
            "kind": "protocol_decode",
            "protocol": "spi",
            "sample_rate_hz": 1_000_000,
            "channels": {"clk": clk, "mosi": mosi, "cs": cs},
            "options": {"cpol": 0, "cpha": 0, "wordsize": 8},
        })
        self.assertTrue(res["ok"])
        self.assertEqual(res.get("runtime"), "native-windows-x64")
        self.assertTrue(any("A5" in ln.upper() for ln in res["annotations"]), res["annotations"])

    def test_verilator_verilog_sim_native_windows(self) -> None:
        sv = (
            "module xor_unit(input logic [7:0] a, input logic [7:0] b, output logic [7:0] y);\n"
            "  assign y = a ^ b;\n"
            "endmodule\n"
        )
        res = verilator_adapter.evaluate({
            "kind": "verilog_sim",
            "top_module": "xor_unit",
            "verilog_code": sv,
            "output_ports": ["y"],
            "vectors": [{"a": 0xAA, "b": 0x55}, {"a": 0xF0, "b": 0x0F}],
            "trace_vcd": True,
        })
        self.assertTrue(res["ok"])
        self.assertEqual(res.get("runtime"), "native-windows-x64")
        self.assertEqual([c["y"] for c in res["cycles"]], [0xFF, 0xFF])
        self.assertGreater(res["vcd_bytes"], 20)

    def test_openmodelica_ode_native_windows(self) -> None:
        mo = (
            "model HarmonicCheck\n"
            "  Real x(start=1.0, fixed=true);\n"
            "  Real v(start=0.0, fixed=true);\n"
            "equation\n"
            "  der(x) = v;\n"
            "  der(v) = -x;\n"
            "end HarmonicCheck;\n"
        )
        res = modelica_adapter.evaluate({
            "kind": "modelica_ode",
            "model_name": "HarmonicCheck",
            "model_code": mo,
            "stop_s": 3.141592653589793,
            "intervals": 80,
        })
        self.assertTrue(res["ok"])
        self.assertEqual(res.get("runtime"), "native-windows-x64")
        self.assertAlmostEqual(res["last_row"]["x"], -1.0, places=3)


class NativeMingwLayoutTests(unittest.TestCase):
    def test_flags_use_only_matching_triplet_and_version(self) -> None:
        root = Path("fixture-ucrt")
        target, version = "x86_64-w64-mingw32", "25.4.3"
        cc = root / "lib" / "gcc" / target / version
        ld = root / target / "bin"
        lib = root / "lib"
        files = {cc / "crtbegin.o", cc / "crtend.o", ld / "ld.exe", lib / "crt2.o", lib / "libkernel32.a"}
        with patch.object(Path, "is_file", autospec=True, side_effect=files.__contains__):
            self.assertEqual(native_mingw._layout_flags(root, target, version),
                             ["-B" + p.as_posix() + "/" for p in (cc, ld, lib)])
            for wrong_target, wrong_version in [(target, "25.4.4"), ("arm-none-eabi", version),
                                                (target, "../other")]:
                self.assertEqual(native_mingw._layout_flags(root, wrong_target, wrong_version), [])
            files.remove(ld / "ld.exe")
            self.assertEqual(native_mingw._layout_flags(root, target, version), [])


if __name__ == "__main__":
    unittest.main(verbosity=2)
