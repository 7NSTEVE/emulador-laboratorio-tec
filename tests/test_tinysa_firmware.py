#!/usr/bin/env python3
"""Integration test for tinySA Ultra (tinySA4) real official firmware running natively
on Windows x64 inside qemu-system-arm.exe (-M tinysa-ultra) via gds_bridge_daemon.exe."""
from __future__ import annotations

import json
import socket
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
DAEMON = ROOT / "build" / "gds_bridge_daemon.exe"


def rpc(port: int, obj: dict, timeout: float = 10.0) -> dict:
    with socket.create_connection(("127.0.0.1", port), timeout=timeout) as s:
        s.settimeout(timeout)
        s.sendall((json.dumps(obj) + "\n").encode("utf-8"))
        buf = b""
        while b"\n" not in buf:
            chunk = s.recv(4096)
            if not chunk:
                break
            buf += chunk
        return json.loads(buf.split(b"\n", 1)[0].decode("utf-8"))


def main() -> int:
    if not DAEMON.is_file():
        print(f"[FAIL] Missing daemon: {DAEMON}", file=sys.stderr)
        return 1

    # 1. Verify profile catalog lists tinysa_ultra as runnable
    lp = subprocess.run([str(DAEMON), "--list-profiles"], capture_output=True, text=True, timeout=10)
    if lp.returncode != 0:
        print(f"[FAIL] --list-profiles failed: {lp.stderr}", file=sys.stderr)
        return 1
    profs = {p["id"]: p for p in json.loads(lp.stdout)["profiles"]}
    assert "tinysa_ultra" in profs and profs["tinysa_ultra"]["runnable"], profs

    # 2. Boot real unmodified tinySA4 firmware in native Windows QEMU
    proc = subprocess.Popen(
        [str(DAEMON), "--profile", "tinysa_ultra", "--port", "0", "--watch-stdin"],
        stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
    )
    port = 0
    try:
        t0 = time.monotonic()
        while time.monotonic() - t0 < 10.0:
            line = proc.stdout.readline()
            if not line:
                break
            if "FIRMWARE_BRIDGE_LISTENING tinysa_ultra 127.0.0.1:" in line:
                port = int(line.strip().rsplit(":", 1)[1])
                break
        if port <= 0:
            err = proc.stderr.read() if proc.stderr else ""
            print(f"[FAIL] tinysa_ultra did not emit FIRMWARE_BRIDGE_LISTENING: {err}", file=sys.stderr)
            return 1

        # Wait up to 15s for real firmware VM readiness
        ready_status = None
        while time.monotonic() - t0 < 15.0:
            st = rpc(port, {"cmd": "status"})
            if st.get("vm_ready") and st.get("ready"):
                ready_status = st
                break
            time.sleep(0.25)
        if not ready_status:
            st = rpc(port, {"cmd": "status"})
            print(f"[FAIL] tinysa_ultra VM not ready in 15s: {st}", file=sys.stderr)
            return 1
        print(f"[PASS] tinySA Ultra VM ready: version={ready_status.get('version')} lcd_px={ready_status.get('lcd_px')}")

        # 3. Inject bench FFT spectrum stimulus via Bus v2
        stim = rpc(port, {
            "cmd": "stimulus",
            "points": [
                {"freq_hz": 10e6, "dbm": -85.0},
                {"freq_hz": 30e6, "dbm": -20.0},
                {"freq_hz": 50e6, "dbm": -90.0},
            ],
        })
        assert stim.get("ok") and stim.get("points_loaded") == 3, stim
        print(f"[PASS] SPECTRUM stimulus loaded: {stim}")

        # 4. Verify real USB CDC shell commands (`version`, `info`)
        vrep = rpc(port, {"cmd": "shell", "command": "version", "timeout_ms": 8000})
        assert vrep.get("ok") and "tinySA" in str(vrep.get("reply", "")), vrep
        irep = rpc(port, {"cmd": "shell", "command": "info", "timeout_ms": 8000})
        assert irep.get("ok") and len(str(irep.get("reply", "")).strip()) > 10, irep
        print(f"[PASS] tinySA Ultra shell version/info ok: {vrep.get('reply', '').splitlines()[0]}")

        # 5. Trigger render over Win32 SHM + inspect actual RGB888 ST7796S pixels (>5000 non-black)
        import base64, struct, zlib
        non_black = 0
        rgb = b""
        for _ in range(12):
            fr = rpc(port, {"cmd": "render", "include_b64": True})
            assert fr.get("ok") and fr.get("w") == 480 and fr.get("h") == 320, fr
            rgb = base64.b64decode(fr.get("rgb_b64", ""))
            assert len(rgb) == 480 * 320 * 3, len(rgb)
            non_black = sum(1 for i in range(0, len(rgb), 3) if rgb[i] or rgb[i + 1] or rgb[i + 2])
            if non_black > 5000:
                break
            time.sleep(0.3)
        assert non_black > 4000, f"tinySA ST7796S framebuffer too dark: non_black={non_black} (expected >4000)"
        out_png = ROOT / "build" / "test-results" / "tinysa_lcd.png"
        out_png.parent.mkdir(parents=True, exist_ok=True)
        def _png_chunk(tag: bytes, data: bytes) -> bytes:
            return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)
        rows = b"".join(b"\x00" + rgb[y * 480 * 3:(y + 1) * 480 * 3] for y in range(320))
        png_bytes = (b"\x89PNG\r\n\x1a\n"
                     + _png_chunk(b"IHDR", struct.pack(">IIBBBBB", 480, 320, 8, 2, 0, 0, 0))
                     + _png_chunk(b"IDAT", zlib.compress(rows, 6))
                     + _png_chunk(b"IEND", b""))
        out_png.write_bytes(png_bytes)
        print(f"[PASS] tinySA Ultra Win32 SHM render ok: non_black={non_black}/153600 png={out_png}")

        # 6. Clean Bus v2 quit
        q = rpc(port, {"cmd": "quit"})
        assert q.get("ok"), q
        proc.wait(timeout=5)
        print("[SUMMARY] tinysa_firmware_tests: PASSED")
        return 0
    finally:
        if proc.poll() is None:
            proc.terminate()
            try:
                proc.wait(timeout=3)
            except subprocess.TimeoutExpired:
                proc.kill()


if __name__ == "__main__":
    sys.exit(main())
