#!/usr/bin/env python3
"""Prueba CTest E2E del puente opt-in de firmware GDS-1000B en lab_3d.exe.

100 % autosuficiente: usa un servidor TCP loopback sintético (127.0.0.1) que habla el
protocolo GDSF/STATUS/BTN/KNOB/SCREEN/QUIT sin requerir ningún archivo de firmware
del fabricante. Verifica:
  1. Ingesta viva de frames RGB888 800x480 en lab_3d.exe y badge honesto.
  2. Reenvío bidireccional de clics/perillas 3D (GDS_BTN_*, GDS_KNOB_*) y herramientas MCP.
  3. Streaming de muestras cuantizadas de circuito (SCREEN) desde labengine.
  4. Rechazo de hosts no-loopback (seguridad 127.0.0.1).
  5. Desconexión limpia y restauración inmediata del renderizado nativo C++ (1600x960).
"""
from __future__ import annotations

import json
import os
import socket
import struct
import subprocess
import sys
import tempfile
import threading
import time
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
LAB_3D = ROOT / "build" / "lab_3d.exe"


def free_port() -> int:
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def read_png_dimensions_and_pixel00(png_path: Path) -> tuple[int, int, tuple[int, int, int]]:
    import zlib
    data = png_path.read_bytes()
    assert data[:8] == b"\x89PNG\r\n\x1a\n", f"Not PNG: {png_path}"
    pos = 8
    w = h = color_type = bit_depth = 0
    idat = bytearray()
    while pos < len(data):
        ln = struct.unpack(">I", data[pos:pos + 4])[0]
        ctype = data[pos + 4:pos + 8]
        chunk = data[pos + 8:pos + 8 + ln]
        pos += 12 + ln
        if ctype == b"IHDR":
            w, h, bit_depth, color_type = struct.unpack(">IIBB", chunk[:10])
        elif ctype == b"IDAT":
            idat.extend(chunk)
        elif ctype == b"IEND":
            break
    raw = zlib.decompress(bytes(idat))
    bpp = 4 if color_type == 6 else 3
    stride = w * bpp
    # First row (filter byte at 0, pixel(0,0) at 1..1+bpp)
    filt = raw[0]
    assert filt in (0, 1, 2, 3, 4)
    # Sample pixel (0,0) when filter is 0 or 1/2/3/4 (for uniform row 0 top-left, raw bytes == pixel!)
    r, g, b = raw[1], raw[2], raw[3]
    return w, h, (r, g, b)


class SyntheticGdsBridgeServer:
    def __init__(self) -> None:
        self.port = free_port()
        self.buttons: list[str] = []
        self.knobs: list[tuple[str, int]] = []
        self.syncs: list[tuple[float, float, float, int]] = []
        self.screens: list[tuple[int, float, int]] = []
        self.frames_served = 0
        self.rgb_color = (220, 35, 195)  # Distinct magenta before BTN_MEASURE
        self._stop = threading.Event()
        self._lock = threading.Lock()
        self._srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        self._srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self._srv.bind(("127.0.0.1", self.port))
        self._srv.listen(4)
        self._srv.settimeout(0.2)
        self._thread = threading.Thread(target=self._accept_loop, daemon=True)
        self._thread.start()

    def _make_frame(self) -> bytes:
        with self._lock:
            r, g, b = self.rgb_color
        return bytes([r, g, b]) * (800 * 480)

    def _accept_loop(self) -> None:
        while not self._stop.is_set():
            try:
                conn, _ = self._srv.accept()
            except socket.timeout:
                continue
            except OSError:
                break
            threading.Thread(target=self._handle, args=(conn,), daemon=True).start()

    def _handle(self, conn: socket.socket) -> None:
        conn.settimeout(10.0)
        rf = conn.makefile("rb")
        try:
            while not self._stop.is_set():
                line = rf.readline(65536)
                if not line:
                    break
                text = line.decode("utf-8", "replace").strip()
                if not text:
                    continue
                parts = text.split(None, 3)
                cmd = parts[0].upper()
                if cmd == "STATUS":
                    rep = {"ok": True, "ready": True, "state": "running", "w": 800, "h": 480, "fpga1_ver": 43}
                    conn.sendall((json.dumps(rep) + "\n").encode())
                elif cmd == "FRAME":
                    payload = self._make_frame()
                    with self._lock:
                        self.frames_served += 1
                    hdr = b"GDSF" + struct.pack("<III", 800, 480, len(payload))
                    conn.sendall(hdr + payload)
                elif cmd == "BTN" and len(parts) >= 2:
                    btn = parts[1]
                    with self._lock:
                        self.buttons.append(btn)
                        if "MEASURE" in btn.upper():
                            self.rgb_color = (25, 225, 95)  # Switch to distinct green
                    conn.sendall((json.dumps({"ok": True, "cmd": "BTN", "name": btn}) + "\n").encode())
                elif cmd == "KNOB" and len(parts) >= 3:
                    name, delta = parts[1], int(parts[2])
                    with self._lock:
                        self.knobs.append((name, delta))
                    conn.sendall((json.dumps({"ok": True, "cmd": "KNOB", "name": name, "delta": delta}) + "\n").encode())
                elif cmd == "SYNC" and len(parts) >= 4:
                    sp = text.split()
                    with self._lock:
                        self.syncs.append((float(sp[1]), float(sp[2]), float(sp[3]), int(sp[4]) if len(sp) >= 5 else 0))
                    conn.sendall(b'{"ok":true,"cmd":"SYNC"}\n')
                elif cmd == "SCREEN" and len(parts) >= 4:
                    ch = int(parts[1])
                    freq = float(parts[2])
                    nbytes = len(parts[3].strip()) // 2
                    with self._lock:
                        self.screens.append((ch, freq, nbytes))
                    conn.sendall((json.dumps({"ok": True, "cmd": "SCREEN", "ch": ch, "npts": nbytes}) + "\n").encode())
                elif cmd == "QUIT":
                    conn.sendall(b'{"ok":true,"cmd":"QUIT"}\n')
                    break
                else:
                    conn.sendall(b'{"ok":false,"error":"unknown"}\n')
        except Exception:
            pass
        finally:
            try:
                rf.close()
                conn.close()
            except Exception:
                pass

    def close(self) -> None:
        self._stop.set()
        try:
            self._srv.close()
        except Exception:
            pass


def mcp_call(url: str, tool: str, args: dict | None = None) -> tuple[bool, dict]:
    payload = {
        "jsonrpc": "2.0",
        "id": 1,
        "method": "tools/call",
        "params": {"name": tool, "arguments": args or {}},
    }
    req = urllib.request.Request(
        url,
        data=json.dumps(payload).encode("utf-8"),
        method="POST",
        headers={"Content-Type": "application/json"},
    )
    opener = urllib.request.build_opener(urllib.request.ProxyHandler({}))
    with opener.open(req, timeout=15.0) as resp:
        body = json.loads(resp.read().decode("utf-8"))
    res = body["result"]
    ok = not bool(res.get("isError"))
    data = json.loads(res["content"][0]["text"])
    return ok, data


def wait_health(port: int, proc: subprocess.Popen, timeout: float = 20.0) -> None:
    opener = urllib.request.build_opener(urllib.request.ProxyHandler({}))
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        if proc.poll() is not None:
            raise RuntimeError(f"lab_3d.exe exited early with code {proc.returncode}")
        try:
            with opener.open(f"http://127.0.0.1:{port}/health", timeout=2.0) as r:
                if r.status == 200:
                    return
        except Exception:
            time.sleep(0.2)
    raise TimeoutError("lab_3d.exe MCP health timeout")


def main() -> int:
    if not LAB_3D.exists():
        print(f"FAIL: missing {LAB_3D}")
        return 1

    mock = SyntheticGdsBridgeServer()
    mcp_port = free_port()
    mcp_url = f"http://127.0.0.1:{mcp_port}/mcp"

    tmp_dir = Path(tempfile.mkdtemp(prefix="gds_fw_bridge_test_"))
    proc = subprocess.Popen(
        [
            str(LAB_3D),
            "--capture-session", "--control-port", str(mcp_port),
            "--gds-firmware-bridge", f"127.0.0.1:{mock.port}",
            "--ai-memory-vault",
            "--clean",
        ],
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
    )

    try:
        wait_health(mcp_port, proc)

        # 1. Wait for live 800x480 frame ingestion from synthetic bridge
        fw_st = {}
        deadline = time.monotonic() + 10.0
        while time.monotonic() < deadline:
            ok, fw_st = mcp_call(mcp_url, "gds_firmware_status")
            assert ok, fw_st
            if fw_st.get("has_live_frame") and fw_st.get("frames_received", 0) >= 2:
                break
            time.sleep(0.15)

        assert fw_st.get("connected") is True, f"Not connected: {fw_st}"
        assert fw_st.get("vm_ready") is True, f"VM not ready: {fw_st}"
        assert fw_st.get("has_live_frame") is True, f"No live frame: {fw_st}"
        assert fw_st.get("badge") == "GDS-1202B Firmware VM (externo)", f"Wrong badge: {fw_st}"
        assert fw_st.get("frame_width") == 800 and fw_st.get("frame_height") == 480, fw_st

        # 2. Verify live 800x480 synthetic magenta frame is returned by read_screen("scope")
        shot1 = tmp_dir / "scope_fw_1.png"
        ok, rs1 = mcp_call(mcp_url, "read_screen", {"instrument": "scope", "path": str(shot1)})
        assert ok and rs1.get("saved"), rs1
        w1, h1, rgb1 = read_png_dimensions_and_pixel00(shot1)
        assert (w1, h1) == (800, 480), f"Expected 800x480, got {w1}x{h1}"
        assert rgb1 == (220, 35, 195), f"Expected magenta (220,35,195), got {rgb1}"

        # 3. Verify 3D button & knob forwarding over TCP
        ok, _ = mcp_call(mcp_url, "activate_3d_control", {"control_id": "GDS_BTN_MEASURE", "delta_steps": 1})
        assert ok
        ok, _ = mcp_call(mcp_url, "activate_3d_control", {"control_id": "GDS_KNOB_SDIV", "delta_steps": 2})
        assert ok
        ok, _ = mcp_call(mcp_url, "gds_firmware_button", {"control": "utility"})
        assert ok
        ok, _ = mcp_call(mcp_url, "gds_firmware_knob", {"control": "vdiv1", "delta": -1})
        assert ok

        # Trigger circuit waveform streaming (Preset 13 = RC Step 5V)
        ok, _ = mcp_call(mcp_url, "set_preset", {"preset_id": 13})
        assert ok

        time.sleep(0.45)
        assert "GDS_BTN_MEASURE" in mock.buttons, f"Missing GDS_BTN_MEASURE in {mock.buttons}"
        assert "utility" in mock.buttons, f"Missing utility in {mock.buttons}"
        assert ("GDS_KNOB_SDIV", 2) in mock.knobs, f"Missing GDS_KNOB_SDIV in {mock.knobs}"
        assert ("vdiv1", -1) in mock.knobs, f"Missing vdiv1 in {mock.knobs}"
        assert len(mock.syncs) >= 1, f"No SYNC scale packets received: {mock.syncs}"
        assert any(ch == 0 and npts == 500 for (ch, _f, npts) in mock.screens), f"No CH0 SCREEN packet: {mock.screens}"

        # Verify updated green frame after BTN_MEASURE
        shot2 = tmp_dir / "scope_fw_2.png"
        ok, rs2 = mcp_call(mcp_url, "read_screen", {"instrument": "scope", "path": str(shot2)})
        assert ok and rs2.get("saved")
        w2, h2, rgb2 = read_png_dimensions_and_pixel00(shot2)
        assert (w2, h2) == (800, 480) and rgb2 == (25, 225, 95), f"Expected green (25,225,95), got {rgb2}"

        # 4. Verify non-loopback host is rejected (security boundary)
        ok_bad, res_bad = mcp_call(mcp_url, "gds_firmware_start", {"mode": "bridge", "host": "8.8.8.8", "port": 18430})
        assert not ok_bad, f"Non-loopback host should have been rejected: {res_bad}"

        # 5. Clean disconnect & fallback to native C++ ScreenRenderer (1600x960)
        ok, stop_res = mcp_call(mcp_url, "gds_firmware_stop", {"stop_remote": False})
        assert ok and stop_res.get("stopped") is True, stop_res
        time.sleep(0.25)
        ok, fw_off = mcp_call(mcp_url, "gds_firmware_status")
        assert ok and fw_off.get("connected") is False and fw_off.get("has_live_frame") is False, fw_off
        assert fw_off.get("badge") == "", fw_off

        shot3 = tmp_dir / "scope_native_fallback.png"
        ok, rs3 = mcp_call(mcp_url, "read_screen", {"instrument": "scope", "path": str(shot3)})
        assert ok and rs3.get("saved")
        w3, h3, _rgb3 = read_png_dimensions_and_pixel00(shot3)
        assert (w3, h3) == (1600, 960), f"Expected native fallback 1600x960, got {w3}x{h3}"

        print(
            f"PASS firmware_bridge_tests: frames={mock.frames_served}, "
            f"buttons={len(mock.buttons)}, knobs={len(mock.knobs)}, screens={len(mock.screens)}"
        )
        return 0
    finally:
        proc.terminate()
        try:
            proc.wait(timeout=5)
        except Exception:
            proc.kill()
        mock.close()
        for f in tmp_dir.glob("*"):
            try:
                f.unlink()
            except Exception:
                pass
        try:
            tmp_dir.rmdir()
        except Exception:
            pass


if __name__ == "__main__":
    raise SystemExit(main())
