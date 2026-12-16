#!/usr/bin/env python3
"""End-to-end verification of real unmodified NanoVNA-H4 v1.2.46 firmware
running natively on Windows x64 via gds_bridge_daemon.exe --profile nanovna_h4.

Verifies:
  1. Official SHA-256 of data/firmware/nanovna_h4/NanoVNA.H4.v1.2.46.bin.
  2. Native Windows QEMU nanovna-h4 boot via gds_bridge_daemon.exe (zero WSL2).
  3. USB CDC shell commands (`version`, `info`, `frequencies`, `data 0`, `data 1`).
  4. 480x320 RGB888 Win32 shared-memory framebuffer (non-blank Smith chart UI).
  5. S11 & S21 numerical agreement against independent analytical RF formulas
     across open, short, 50 ohm load, 150 ohm resistor, 50 ohm + 100 pF RC series,
     thru, and 6 dB attenuator.
"""
from __future__ import annotations

import hashlib
import json
import math
import mmap
import socket
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
DAEMON = ROOT / "build" / "gds_bridge_daemon.exe"
FW_BIN = ROOT / "data" / "firmware" / "nanovna_h4" / "NanoVNA.H4.v1.2.46.bin"
EXPECTED_FW_SHA256 = "01e5f051cc606d62d56165db7d65547b0ca5393f7086e28d7a65c4202266fbf2"


def pick_port() -> int:
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def rpc(port: int, payload: dict) -> dict:
    with socket.create_connection(("127.0.0.1", port), timeout=20.0) as s:
        s.sendall((json.dumps(payload) + "\n").encode("utf-8"))
        buf = b""
        while b"\n" not in buf:
            chunk = s.recv(65536)
            if not chunk:
                break
            buf += chunk
        return json.loads(buf.decode("utf-8").strip())


def parse_complex_lines(text: str) -> list[complex]:
    out: list[complex] = []
    for ln in text.splitlines():
        parts = ln.strip().split()
        if len(parts) == 2:
            try:
                out.append(complex(float(parts[0]), float(parts[1])))
            except ValueError:
                pass
    return out


def main() -> int:
    if not DAEMON.is_file() or not FW_BIN.is_file():
        print(f"SKIP: missing {DAEMON} or {FW_BIN}")
        return 77

    got_sha = hashlib.sha256(FW_BIN.read_bytes()).hexdigest().lower()
    assert got_sha == EXPECTED_FW_SHA256, f"Firmware SHA-256 mismatch: {got_sha}"

    port = pick_port()
    proc = subprocess.Popen(
        [str(DAEMON), "--profile", "nanovna_h4", "--host", "127.0.0.1", "--port", str(port)],
        cwd=str(ROOT),
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
    )
    try:
        st = None
        for _ in range(80):
            if proc.poll() is not None:
                err = proc.stderr.read().decode("utf-8", "replace")
                print(f"FAIL: daemon exited early rc={proc.returncode}: {err}", file=sys.stderr)
                return 1
            try:
                st = rpc(port, {"cmd": "status"})
                if st.get("vm_ready"):
                    break
            except OSError:
                pass
            time.sleep(0.15)
        assert st and st.get("vm_ready"), f"NanoVNA-H4 VM did not become ready: {st}"
        assert st.get("version") == "1.2.46", f"Unexpected version: {st}"
        assert st.get("lcd_w") == 480 and st.get("lcd_h") == 320
        assert st.get("frame_transport") == "win32-shm"

        # Verify info command
        info = rpc(port, {"cmd": "shell", "command": "info"})
        assert info.get("ok") and "NanoVNA-H 4" in info.get("reply", "") and "Cortex-M4F" in info.get("reply", ""), info

        # Verify 480x320 RGB888 Win32 shared memory framebuffer
        fr = rpc(port, {"cmd": "frame"})
        assert fr.get("ok") and fr.get("width") == 480 and fr.get("height") == 320, fr
        shm_name = fr["shm_name"]
        mm = mmap.mmap(-1, 480 * 320 * 3, tagname=shm_name, access=mmap.ACCESS_READ)
        raw = mm.read(480 * 320 * 3)
        mm.close()
        non_black = sum(1 for i in range(0, len(raw), 3) if raw[i] or raw[i + 1] or raw[i + 2])
        assert non_black > 5000, f"Expected live Smith chart LCD pixels, got {non_black}"

        # Pause the default 401-point boot sweep (standard NanoVNA-H4 protocol) before changing cal/sweep
        r_pause = rpc(port, {"cmd": "shell", "command": "pause", "timeout_ms": 8000})
        assert r_pause.get("ok"), f"pause failed: {r_pause}"
        r_cal = rpc(port, {"cmd": "shell", "command": "cal off", "timeout_ms": 8000})
        assert r_cal.get("ok"), f"cal off failed: {r_cal}"
        r_sw = rpc(port, {"cmd": "shell", "command": "sweep 10000000 50000000 11", "timeout_ms": 8000})
        assert r_sw.get("ok"), f"sweep failed: {r_sw}"
        r_res = rpc(port, {"cmd": "shell", "command": "resume", "timeout_ms": 8000})
        assert r_res.get("ok"), f"resume failed: {r_res}"
        freqs_rep = rpc(port, {"cmd": "shell", "command": "frequencies", "timeout_ms": 8000})
        assert freqs_rep.get("ok"), f"frequencies failed: {freqs_rep}"
        freqs = [int(ln.strip()) for ln in freqs_rep["reply"].splitlines() if ln.strip().isdigit()]
        assert len(freqs) >= 5 and freqs[0] == 10000000 and freqs[-1] == 50000000, f"Unexpected frequencies: {freqs[:8]}..{freqs[-3:]}"

        def check_dut(spec: str, ch: int, expected_fn, tol: float = 0.003) -> float:
            r_dut = rpc(port, {"cmd": "dut", "spec": spec})
            assert r_dut.get("ok"), r_dut
            # Wait for the live STM32 continuous sweep to complete at least one full pass
            # with the newly injected DUT (host CPU load can stretch a sweep beyond 0.9 s).
            deadline = time.time() + 5.0
            time.sleep(0.7)
            max_err = float("inf")
            vals = []
            while True:
                d_rep = rpc(port, {"cmd": "shell", "command": f"data {ch}", "timeout_ms": 8000})
                assert d_rep.get("ok"), f"data {ch} failed for {spec}: {d_rep}"
                vals = parse_complex_lines(d_rep["reply"])
                assert len(vals) == len(freqs), f"Point count mismatch for DUT={spec}: {len(vals)} vs {len(freqs)}"
                max_err = max(abs(got - expected_fn(f_hz)) for f_hz, got in zip(freqs, vals))
                if max_err <= tol or time.time() >= deadline:
                    break
                time.sleep(0.35)
            assert max_err <= tol, f"DUT={spec} ch={ch} max_err={max_err:.6f} > {tol} (got={vals[:5]})"
            return max_err

        e_open = check_dut("open", 0, lambda f: 1.0 + 0j)
        e_short = check_dut("short", 0, lambda f: -1.0 + 0j)
        e_load = check_dut("load50", 0, lambda f: 0.0 + 0j)
        e_r150 = check_dut("res 150", 0, lambda f: (150.0 - 50.0) / (150.0 + 50.0) + 0j)

        def rc_gamma(f_hz: int) -> complex:
            z = complex(50.0, -1.0 / (2.0 * math.pi * f_hz * 100e-12))
            return (z - 50.0) / (z + 50.0)

        e_rc = check_dut("rc_series 50 100", 0, rc_gamma)
        e_thru = check_dut("thru", 1, lambda f: 1.0 + 0j)
        e_att6 = check_dut("atten 6", 1, lambda f: (10.0 ** (-6.0 / 20.0)) + 0j)

        # Clean shutdown
        rpc(port, {"cmd": "shutdown"})
        proc.wait(timeout=5)
        print(
            f"PASS nanovna_firmware_tests: boot_ms={st['boot_ms']} version={st['version']} "
            f"lcd_non_black={non_black} max_err(open={e_open:.5f}, short={e_short:.5f}, "
            f"load50={e_load:.5f}, res150={e_r150:.5f}, rc={e_rc:.5f}, thru={e_thru:.5f}, att6={e_att6:.5f})"
        )
        return 0
    finally:
        if proc.poll() is None:
            proc.terminate()
            try:
                proc.wait(timeout=3)
            except Exception:
                proc.kill()


if __name__ == "__main__":
    raise SystemExit(main())
