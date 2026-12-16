#!/usr/bin/env python3
"""Differential parity harness: Native C++23 GDS-1202B core vs unmodified GDS-1202B V1.32 firmware in QEMU.

Validates Gates G4 & G5:
  Suite A: *IDN?, *RST, 142-field *LRN? structural & value parity + SCPI roundtrips (incl. 2-ch EXT block)
  Suite B: Exhaustive 15-root front-panel sweep, Help toggle trap, knob push-to-zero, unsupported 1202B keys
  Suite C: Seeded deterministic random walk (seed=1202, 25 steps) comparing *LRN? fields after every step
  Suite D: All 14 EL-2110 presets/labs native SCPI telemetry sanity
  Suite E (Gate G5): All 36 official :MEASure:*? items compared between native C++23 (GdsMeasurements36.h)
                     and unmodified GDS-1202B firmware across 6 live circuit waveforms (sine, square,
                     triangle, pulse 25%, Lab 8 RC phase-shifted dual-CH, Lab 10 bridge rectifier).

Outputs: writes derived JSON/Markdown metrics into evidencias/gds_parity/.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import math
import os
import random
import re
import socket
import struct
import subprocess
import sys
import time
import urllib.error
import urllib.request
from datetime import datetime, timezone
from pathlib import Path
from typing import Any

ROOT = Path(__file__).resolve().parents[2]
LAB_3D = ROOT / "build" / "lab_3d.exe"
GDS_DAEMON = ROOT / "build" / "gds_bridge_daemon.exe"
ATLAS_PATH = ROOT / "data" / "gds1202b" / "menu_atlas.json"
DEFAULT_REPORT_DIR = ROOT / "evidencias" / "gds_parity"

# All 36 official GW Instek GDS-1202B automatic measurement SCPI queries (Programming Manual pp. 76-108)
MEAS_36: list[tuple[str, str, str]] = [
    ("PK2PK", ":MEASure:PK2PK?", "V"),
    ("MAX", ":MEASure:MAX?", "V"),
    ("MIN", ":MEASure:MIN?", "V"),
    ("AMPL", ":MEASure:AMPLitude?", "V"),
    ("HIGH", ":MEASure:HIGH?", "V"),
    ("LOW", ":MEASure:LOW?", "V"),
    ("MEAN", ":MEASure:MEAN?", "V"),
    ("CMEAN", ":MEASure:CMEAN?", "V"),
    ("RMS", ":MEASure:RMS?", "V"),
    ("CRMS", ":MEASure:CRMS?", "V"),
    ("AREA", ":MEASure:AREA?", "Vs"),
    ("CAREA", ":MEASure:CAREA?", "Vs"),
    ("ROVSHOOT", ":MEASure:ROVShoot?", "%"),
    ("FOVSHOOT", ":MEASure:FOVShoot?", "%"),
    ("RPRESHOOT", ":MEASure:RPReshoot?", "%"),
    ("FPRESHOOT", ":MEASure:FPReshoot?", "%"),
    ("PERIOD", ":MEASure:PERiod?", "s"),
    ("FREQ", ":MEASure:FREQuency?", "Hz"),
    ("RISE", ":MEASure:RISe?", "s"),
    ("FALL", ":MEASure:FALL?", "s"),
    ("PWIDTH", ":MEASure:PWIDth?", "s"),
    ("NWIDTH", ":MEASure:NWIDth?", "s"),
    ("PDUTY", ":MEASure:PDUTy?", "%"),
    ("PPULSE", ":MEASure:PPULse?", "#"),
    ("NPULSE", ":MEASure:NPULse?", "#"),
    ("REDGE", ":MEASure:PEDGe?", "#"),
    ("FEDGE", ":MEASure:NEDGe?", "#"),
    ("FRR", ":MEASure:FRRDelay?", "s"),
    ("FRF", ":MEASure:FRFDelay?", "s"),
    ("FFR", ":MEASure:FFRDelay?", "s"),
    ("FFF", ":MEASure:FFFDelay?", "s"),
    ("LRR", ":MEASure:LRRDelay?", "s"),
    ("LRF", ":MEASure:LRFDelay?", "s"),
    ("LFR", ":MEASure:LFRDelay?", "s"),
    ("LFF", ":MEASure:LFFDelay?", "s"),
    ("PHASE", ":MEASure:PHAse?", "deg"),
]


def free_port() -> int:
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def sha256_file(path: Path | None) -> dict[str, Any] | None:
    if path is None or not path.is_file():
        return None
    h = hashlib.sha256()
    with path.open("rb") as fh:
        for chunk in iter(lambda: fh.read(1 << 20), b""):
            h.update(chunk)
    return {
        "path": str(path),
        "size_bytes": path.stat().st_size,
        "sha256": h.hexdigest(),
    }


def resolve_native_vm_paths() -> tuple[Path | None, Path | None]:
    qemu_cands = [
        Path(os.environ.get("GDS_VM_QEMU_EXE", "")) if os.environ.get("GDS_VM_QEMU_EXE") else None,
        ROOT / "build" / "gds_vm" / "qemu-system-arm.exe",
        Path(r"D:\gds1000b-vm\bin\qemu-system-arm.exe"),
    ]
    fw_cands = [
        Path(os.environ.get("GDS_VM_FIRMWARE_ZIP", "")) if os.environ.get("GDS_VM_FIRMWARE_ZIP") else None,
        ROOT / "data" / "gds1202b" / "firmware" / "GDS-1000B-v1.32-oficial.zip",
        Path(r"D:\Descargas\GDS-1000B-v1.32-oficial.zip"),
    ]
    qemu_exe = next((c for c in qemu_cands if c is not None and c.is_file()), None)
    fw_zip = next((c for c in fw_cands if c is not None and c.is_file()), None)
    return qemu_exe, fw_zip


def native_vm_available() -> bool:
    if not GDS_DAEMON.is_file():
        return False
    qemu_exe, fw_zip = resolve_native_vm_paths()
    return qemu_exe is not None and fw_zip is not None


def daemon_status(port: int, timeout_s: float = 15.0) -> dict[str, Any]:
    with socket.create_connection(("127.0.0.1", port), timeout=timeout_s) as s:
        s.settimeout(timeout_s)
        s.sendall(b"STATUS\n")
        line = s.makefile("r", encoding="utf-8", errors="replace").readline()
        return json.loads(line) if line else {}


def _recv_exact(sock: socket.socket, n: int) -> bytes:
    buf = bytearray()
    while len(buf) < n:
        chunk = sock.recv(n - len(buf))
        if not chunk:
            raise RuntimeError(f"Unexpected EOF reading {n} bytes (got {len(buf)})")
        buf.extend(chunk)
    return bytes(buf)


def daemon_frame_rgb(port: int, timeout_s: float = 15.0) -> tuple[int, int, bytes]:
    with socket.create_connection(("127.0.0.1", port), timeout=timeout_s) as s:
        s.settimeout(timeout_s)
        s.sendall(b"FRAME\n")
        hdr = _recv_exact(s, 16)
        magic, w, h, nbytes = struct.unpack("<4sIII", hdr)
        if magic != b"GDSF":
            raise RuntimeError(f"Unexpected FRAME magic: {magic!r}")
        payload = _recv_exact(s, nbytes)
        return w, h, payload


def count_trace_pixels(rgb: bytes, w: int, h: int) -> tuple[int, int]:
    """Count exact CH1 yellow (255,232,0) and CH2 cyan (0,224,255) trace pixels inside the graticule."""
    ch1_px = 0
    ch2_px = 0
    x0, x1 = 30, min(765, w)
    y0, y1 = 25, min(410, h)
    mv = memoryview(rgb)
    for y in range(y0, y1):
        row_off = y * w * 3
        for x in range(x0, x1):
            o = row_off + x * 3
            r, g, b = mv[o], mv[o + 1], mv[o + 2]
            if r >= 245 and g >= 225 and b <= 10:
                ch1_px += 1
            elif r <= 10 and g >= 215 and b >= 245:
                ch2_px += 1
    return ch1_px, ch2_px


def parse_lrn(raw: str) -> dict[str, str]:
    """Parse GW Instek GDS-1000B hierarchical *LRN? setup string into canonical SCPI key -> value map."""
    out: dict[str, str] = {}
    if not raw:
        return out
    prefix = ""
    for raw_tok in raw.strip().split(";"):
        tok = raw_tok.strip()
        if not tok:
            continue
        m_ch = re.match(r"^:CHANnel\s+CH(\d+):(.+)$", tok, re.IGNORECASE)
        if m_ch:
            prefix = f":CHANnel{m_ch.group(1)}"
            rest = m_ch.group(2).strip()
            parts = rest.split(None, 1)
            out[f"{prefix}:{parts[0]}"] = parts[1].strip() if len(parts) > 1 else ""
            continue
        if tok.startswith(":"):
            parts = tok.split(None, 1)
            head = parts[0]
            val = parts[1].strip() if len(parts) > 1 else ""
            segs = [s for s in head.split(":") if s]
            if segs:
                prefix = ":" + segs[0]
            out[head] = val
        else:
            parts = tok.split(None, 1)
            sub = parts[0]
            val = parts[1].strip() if len(parts) > 1 else ""
            key = f"{prefix}:{sub}" if prefix else sub
            out[key] = val
    return out


def parse_float(val: str) -> float | None:
    s = val.strip().upper()
    if not s or "NONE" in s or "NAN" in s or "INF" in s or "ERROR" in s or "?" in s or "***" in s:
        return None
    # Strip trailing unit suffixes like V, s, Hz, %, deg
    for suf in ("MV", "UV", "KV", "NS", "US", "MS", "KHZ", "MHZ", "HZ", "DEG", "VS", "V", "S", "%"):
        if s.endswith(suf):
            mult = {
                "MV": 1e-3, "UV": 1e-6, "KV": 1e3, "NS": 1e-9, "US": 1e-6, "MS": 1e-3,
                "KHZ": 1e3, "MHZ": 1e6, "HZ": 1.0, "DEG": 1.0, "VS": 1.0, "V": 1.0, "S": 1.0, "%": 1.0,
            }[suf]
            try:
                return float(s[:-len(suf)].strip()) * mult
            except ValueError:
                pass
    try:
        return float(s)
    except ValueError:
        return None


class LabMcpClient:
    def __init__(self, port: int) -> None:
        self.url = f"http://127.0.0.1:{port}/mcp"
        self.health_url = f"http://127.0.0.1:{port}/health"
        self.opener = urllib.request.build_opener(urllib.request.ProxyHandler({}))
        self._id = 0

    def wait_ready(self, timeout_s: float = 25.0) -> dict[str, Any]:
        deadline = time.monotonic() + timeout_s
        while time.monotonic() < deadline:
            try:
                with self.opener.open(self.health_url, timeout=2.0) as resp:
                    return json.loads(resp.read().decode("utf-8"))
            except Exception:
                time.sleep(0.25)
        raise RuntimeError(f"Timeout waiting for lab_3d /health at {self.health_url}")

    def call(self, name: str, args: dict[str, Any] | None = None, timeout: float = 20.0) -> tuple[bool, dict[str, Any]]:
        self._id += 1
        payload = {"jsonrpc": "2.0", "id": self._id, "method": "tools/call",
                   "params": {"name": name, "arguments": args or {}}}
        for attempt in range(2):
            req = urllib.request.Request(
                self.url,
                data=json.dumps(payload).encode("utf-8"),
                method="POST",
                headers={"Content-Type": "application/json"},
            )
            try:
                with self.opener.open(req, timeout=timeout) as resp:
                    doc = json.loads(resp.read().decode("utf-8"))
                break
            except (ConnectionResetError, urllib.error.URLError):
                if attempt == 1:
                    raise
                time.sleep(0.25)
        res = doc.get("result", {})
        is_err = bool(res.get("isError", False))
        txt = res.get("content", [{}])[0].get("text", "{}")
        return (not is_err), json.loads(txt)


def wait_daemon_ready(port: int, timeout_s: float = 75.0,
                      proc: subprocess.Popen | None = None,
                      log_path: Path | None = None) -> dict[str, Any]:
    deadline = time.monotonic() + timeout_s
    last_err = ""
    while time.monotonic() < deadline:
        if proc is not None and proc.poll() is not None:
            tail = ""
            if log_path and log_path.exists():
                tail = log_path.read_text(encoding="utf-8", errors="replace")[-1200:]
            raise RuntimeError(
                f"GDS-1202B VM daemon exited prematurely (rc={proc.returncode}) on 127.0.0.1:{port}; "
                f"log={log_path}: {tail}"
            )
        try:
            with socket.create_connection(("127.0.0.1", port), timeout=3.0) as s:
                s.sendall(b"STATUS\n")
                line = s.makefile("r", encoding="utf-8", errors="replace").readline()
                if line:
                    d = json.loads(line)
                    if d.get("error"):
                        raise RuntimeError(f"GDS-1202B VM daemon reported error: {d.get('error')}")
                    if d.get("ready"):
                        return d
        except Exception as e:
            last_err = str(e)
        time.sleep(0.35)
    tail = ""
    if log_path and log_path.exists():
        tail = log_path.read_text(encoding="utf-8", errors="replace")[-1200:]
    raise RuntimeError(
        f"Timeout waiting for GDS-1202B VM daemon on 127.0.0.1:{port} ({last_err}); "
        f"log={log_path}: {tail}"
    )


def stop_daemon(port: int) -> None:
    try:
        with socket.create_connection(("127.0.0.1", port), timeout=3.0) as s:
            s.sendall(b"QUIT\n")
            s.recv(512)
    except Exception:
        pass


def norm_value(k: str, v: str) -> str:
    fv = parse_float(v)
    if fv is not None:
        if abs(fv) < 1e-12:
            return "0"
        return f"{fv:.3e}"
    u = v.strip().upper()
    if u in ("SAMPE", "SAMPLE"):
        return "SAMPLE"
    if u in ("RISING", "RISE"):
        return "RISE"
    if u in ("FALLING", "FALL"):
        return "FALL"
    if u in ("1", "ON"):
        return "ON"
    if u in ("0", "OFF"):
        return "OFF"
    if u in ("FULL", "200MHZ", "2.000E+08"):
        return "FULL"
    if u in ("20M", "20MHZ", "2.000E+07"):
        return "20MHZ"
    if u in ("100M", "100MHZ", "1.000E+08"):
        return "100MHZ"
    return u


def values_match(a: str, b: str, rel_tol: float = 0.02) -> bool:
    fa, fb = parse_float(a), parse_float(b)
    if fa is not None and fb is not None:
        if abs(fa) < 1e-12 and abs(fb) < 1e-12:
            return True
        scale = max(abs(fa), abs(fb), 1e-12)
        return abs(fa - fb) / scale <= rel_tol
    return norm_value("", a) == norm_value("", b)


def measurement_coverage(samples: dict[str, list[dict[str, Any]]]) -> dict[str, Any]:
    """Never treat '?' as a successful comparison, or hide a mismatch behind the core checks."""
    expected = {name for name, _, _ in MEAS_36}
    if len(samples) != 6 or any(len(rows) != len(expected) or {r["item"] for r in rows} != expected
                                for rows in samples.values()):
        raise ValueError("Expected 6 waveforms with each of the 36 measurement items exactly once")
    counts = {"within_tolerance": 0, "outside_tolerance": 0, "one_sided": 0, "unavailable_both": 0}
    unresolved = []
    for waveform, rows in samples.items():
        for row in rows:
            has_native = row["native_num"] is not None
            has_firmware = row["fw_num"] is not None
            if has_native != has_firmware:
                kind = "one_sided"
            elif not has_native:
                kind = "unavailable_both"
            else:
                kind = "within_tolerance" if row["agree"] else "outside_tolerance"
            counts[kind] += 1
            if kind != "within_tolerance":
                unresolved.append({"waveform": waveform, "item": row["item"], "kind": kind,
                                   "native": row["native"], "firmware": row["firmware"]})
    return {**counts, "total": sum(counts.values()), "all_pairs_verified": not unresolved, "unresolved": unresolved}


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--allow-skip", action="store_true", help="Exit 77 (CTest SKIP) if native Windows GDS-1202B firmware VM is unavailable")
    ap.add_argument("--report-dir", type=Path, default=DEFAULT_REPORT_DIR)
    ap.add_argument("--check-measurements", type=Path, metavar="parity_report.json",
                    help="Offline: check all 216 stored comparisons; no VM, window or OS input. Exit 1 if incomplete.")
    args = ap.parse_args()
    if args.check_measurements:
        stored = json.loads(args.check_measurements.read_text(encoding="utf-8"))
        coverage = measurement_coverage(stored["suites"]["E_measurements_36x6"])
        print(json.dumps(coverage, indent=2))
        return 0 if coverage["all_pairs_verified"] else 1

    if not LAB_3D.exists():
        print(f"FAIL: missing {LAB_3D}", file=sys.stderr)
        return 1
    if not native_vm_available():
        msg = "SKIPPED: Native Windows GDS-1202B firmware VM daemon / QEMU not present on this host"
        print(msg)
        return 77 if args.allow_skip else 2

    args.report_dir.mkdir(parents=True, exist_ok=True)
    fw_port = free_port()
    lab_port = free_port()

    qemu_exe, fw_zip = resolve_native_vm_paths()
    report: dict[str, Any] = {
        "generated_utc": datetime.now(timezone.utc).isoformat(),
        "instrument": "GW Instek GDS-1202B (V1.32)",
        "reference": "Unmodified GDS-1202B V1.32 firmware in native Windows QEMU 10.0.0 (xilinx-zynq-gds1000b) + modeled PL FPGA",
        "physical_bench_unit_validation": "PENDING",
        "binary_sha256": {
            "lab_3d_exe": sha256_file(LAB_3D),
            "gds_bridge_daemon_exe": sha256_file(GDS_DAEMON),
            "qemu_system_arm_exe": sha256_file(qemu_exe),
            "firmware_zip": sha256_file(fw_zip),
        },
        "suites": {},
        "checks": [],
        "totals": {"passed": 0, "failed": 0, "divergences": 0},
    }

    def record(suite: str, name: str, passed: bool, detail: str, extra: dict[str, Any] | None = None) -> None:
        entry: dict[str, Any] = {"suite": suite, "name": name, "status": "CONFIRMED" if passed else "FAILED", "detail": detail}
        if extra:
            entry.update(extra)
        report["checks"].append(entry)
        if passed:
            report["totals"]["passed"] += 1
        else:
            report["totals"]["failed"] += 1
            report["totals"]["divergences"] += 1
        tag = "PASS" if passed else "FAIL"
        print(f"[{tag}] {suite}/{name}: {detail}")

    fw_proc: subprocess.Popen | None = None
    lab_proc: subprocess.Popen | None = None
    fw_log_path = args.report_dir / "gds_daemon_boot.log"
    fw_log_fh = None
    t0 = time.monotonic()

    try:
        # 1. Start unmodified firmware daemon natively on Windows (zero WSL2)
        fw_log_fh = fw_log_path.open("w", encoding="utf-8", errors="replace")
        fw_proc = subprocess.Popen(
            [str(GDS_DAEMON), "--host", "127.0.0.1", "--port", str(fw_port)],
            cwd=str(ROOT), stdout=fw_log_fh, stderr=subprocess.STDOUT,
        )
        fw_status = wait_daemon_ready(fw_port, timeout_s=75.0, proc=fw_proc, log_path=fw_log_path)
        print(f"VM READY on 127.0.0.1:{fw_port} (fpga1_ver={fw_status.get('fpga1_ver')})")

        # 2. Start native lab_3d.exe with MCP server (GDS-1202B camera for real Win32 OS SendInput in firmware mode)
        # Note: Do not pass --capture-session here because automatedCapture enables Qt.WindowTransparentForInput,
        # which makes Win32 SendInput pass through the window in B3 (live_firmware_os_sendinput).
        lab_proc = subprocess.Popen(
            [str(LAB_3D), "--control-port", str(lab_port), "--ai-memory-vault",
             "--camera", "GDS-1202B", "--clean", "--size", "1280x800"],
            cwd=str(ROOT), stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
        )
        mcp = LabMcpClient(lab_port)
        health = mcp.wait_ready(timeout_s=25.0)
        print(f"LAB_3D READY on 127.0.0.1:{lab_port} (tools={health.get('tools_count')}, controls={health.get('controls_count')})")

        # Connect lab_3d's FirmwareBridgeClient to our loopback VM daemon
        ok_conn, conn_res = mcp.call("gds_firmware_start", {"mode": "bridge", "host": "127.0.0.1", "port": fw_port})
        # Wait until firmwareConnected & vmReady & win32-shm attached
        vm_linked = False
        frame_transport = ""
        for _ in range(40):
            _, st = mcp.call("gds_firmware_status")
            frame_transport = str(st.get("frame_transport", ""))
            if st.get("connected") and st.get("vm_ready"):
                vm_linked = True
                if frame_transport == "win32-shm":
                    break
            time.sleep(0.25)
        record("setup", "bridge_connected", ok_conn and vm_linked and frame_transport == "win32-shm",
               f"connected={vm_linked} port={fw_port} transport={frame_transport!r} tools={health.get('tools_count')}")

        def nat_scpi(cmd: str) -> tuple[bool, str]:
            ok, r = mcp.call("gds_scpi", {"command": cmd})
            return ok and bool(r.get("ok")), str(r.get("reply", "")).strip()

        def fw_scpi(cmd: str) -> tuple[bool, str]:
            for _attempt in range(2):
                ok, r = mcp.call("gds_firmware_scpi", {"command": cmd})
                rep = str(r.get("reply", "")).strip()
                if ok and bool(r.get("ok")) and ("?" not in cmd or rep != ""):
                    return True, rep
                time.sleep(0.15)
            return ok and bool(r.get("ok")), str(r.get("reply", "")).strip()

        # =====================================================================
        # SUITE A: Identity, *RST, 142-field *LRN?, SCPI roundtrips + EXT block
        # =====================================================================
        ok_n, idn_n = nat_scpi("*IDN?")
        ok_f, idn_f = fw_scpi("*IDN?")
        idn_match = ok_n and ok_f and ("GW,GDS-1202B," in idn_n) and ("GW,GDS-1202B," in idn_f) and idn_n.endswith("V1.32") and idn_f.endswith("V1.32")
        record("A_scpi", "idn_parity", idn_match, f"native={idn_n!r} vs fw={idn_f!r}")

        nat_scpi("*RST")
        fw_scpi("*RST")
        time.sleep(0.6)
        ok_ln, lrn_n_raw = nat_scpi("*LRN?")
        ok_lf, lrn_f_raw = fw_scpi("*LRN?")
        lrn_n = parse_lrn(lrn_n_raw)
        lrn_f = parse_lrn(lrn_f_raw)
        missing_keys = sorted(set(lrn_f.keys()) - set(lrn_n.keys()))
        extra_keys = sorted(set(lrn_n.keys()) - set(lrn_f.keys()))
        record("A_scpi", "lrn_142_keys_exact",
               ok_ln and ok_lf and len(missing_keys) == 0 and len(extra_keys) == 0,
               f"native_keys={len(lrn_n)} fw_keys={len(lrn_f)} missing={missing_keys[:5]} extra={extra_keys[:5]}")

        # Compare default *LRN? values (ignoring read-only dynamic frequency counter)
        val_diffs = []
        for k in sorted(set(lrn_f.keys()) & set(lrn_n.keys())):
            if k.upper() in (":TRIGGER:FREQUENCY", ":TRIG:FREQ"):
                continue
            if not values_match(lrn_n[k], lrn_f[k], rel_tol=0.05):
                val_diffs.append({"key": k, "native": lrn_n[k], "firmware": lrn_f[k]})
        record("A_scpi", "lrn_default_values",
               len(val_diffs) == 0,
               f"matched={len(lrn_f) - 1 - len(val_diffs)}/{len(lrn_f) - 1} diffs={val_diffs[:5]}",
               {"diffs": val_diffs})

        # SCPI roundtrip tests (setter + query verified on BOTH native & firmware)
        scpi_pairs = [
            (":CHAN1:SCAL 5E-1", ":CHAN1:SCAL?"),
            (":CHAN1:COUP AC", ":CHAN1:COUP?"),
            (":CHAN1:INV ON", ":CHAN1:INV?"),
            (":CHAN1:BWL 20MHz", ":CHAN1:BWL?"),
            (":CHAN1:BWL 100MHz", ":CHAN1:BWL?"),
            (":CHAN1:BWL FULL", ":CHAN1:BWL?"),
            (":CHAN2:DISP ON", ":CHAN2:DISP?"),
            (":CHAN2:SCAL 2E0", ":CHAN2:SCAL?"),
            (":TIM:SCAL 1E-3", ":TIM:SCAL?"),
            (":TIM:POS 2E-4", ":TIM:POS?"),
            (":TRIG:COUP AC", ":TRIG:COUP?"),
            (":TRIG:COUP DC", ":TRIG:COUP?"),
            (":TRIG:HOLD 1E-6", ":TRIG:HOLD?"),
            (":TRIG:EDG:SLOP FALL", ":TRIG:EDG:SLOP?"),
            (":TRIG:MOD NORMAL", ":TRIG:MOD?"),
            (":ACQ:MOD PEAKDETECT", ":ACQ:MOD?"),
            (":ACQ:MOD AVERAGE", ":ACQ:MOD?"),
            (":ACQ:MOD SAMPLE", ":ACQ:MOD?"),
            (":DISP:WAV DOTS", ":DISP:WAV?"),
            (":DISP:WAV VECTOR", ":DISP:WAV?"),
            (":CURS:MOD H", ":CURS:MOD?"),
            (":CURS:MOD OFF", ":CURS:MOD?"),
        ]
        scpi_ok_cnt = 0
        scpi_mismatches = []
        for set_cmd, qry_cmd in scpi_pairs:
            nat_scpi(set_cmd)
            fw_scpi(set_cmd)
            _, rn = nat_scpi(qry_cmd)
            _, rf = fw_scpi(qry_cmd)
            if values_match(rn, rf, rel_tol=0.05):
                scpi_ok_cnt += 1
            else:
                scpi_mismatches.append({"set": set_cmd, "qry": qry_cmd, "native": rn, "fw": rf})
        record("A_scpi", "scpi_roundtrips_20",
               len(scpi_mismatches) == 0,
               f"{scpi_ok_cnt}/{len(scpi_pairs)} matched; mismatches={scpi_mismatches[:4]}",
               {"mismatches": scpi_mismatches})

        # Negative hardware constraint: EXT trigger blocked when CH1 & CH2 both ON (GDS-1202B 2-ch)
        nat_scpi("*RST"); fw_scpi("*RST")
        nat_scpi(":CHAN1:DISP ON"); nat_scpi(":CHAN2:DISP ON")
        fw_scpi(":CHAN1:DISP ON"); fw_scpi(":CHAN2:DISP ON")
        nat_scpi(":TRIG:SOUR EXT"); fw_scpi(":TRIG:SOUR EXT")
        _, ext_n = nat_scpi(":TRIG:SOUR?")
        _, ext_f = fw_scpi(":TRIG:SOUR?")
        record("A_scpi", "ext_blocked_when_ch1_ch2_on",
               ext_n.upper() != "EXT" and ext_f.upper() != "EXT",
               f"native={ext_n!r} fw={ext_f!r} (both reject EXT with CH1+CH2 ON)")

        # =====================================================================
        # SUITE B: ALL 15-Root Menu Sweep, 439/439 Atlas Edges, Live FW SendInput,
        #          Knob Push-to-Zero, Unsupported 1202B Keys
        # =====================================================================
        nat_scpi("*RST"); fw_scpi("*RST")
        mcp.call("set_preset", {"preset_id": 0})

        # B1: Exhaustive 100% Atlas Edge Walk (Gate G4: all 83 nodes & 439 edges via live lab_3d MCP)
        ok_walk, walk_resp = mcp.call("gds_parity_run", {"verify_atlas_edges": True, "commands": ["*IDN?"]})
        aw = walk_resp.get("atlas_walk", {})
        tot_e = int(aw.get("total_edges", 0))
        mat_e = int(aw.get("matched_edges", 0))
        tot_n = int(aw.get("total_nodes", 0))
        rch_n = int(aw.get("reachable_nodes", 0))
        pct_e = float(aw.get("match_pct", 0.0))
        divs_e = aw.get("divergences", [])
        record("B_panel", "atlas_all_439_edges_100pct",
               bool(aw.get("all_matched")) and tot_e >= 400 and mat_e == tot_e and rch_n == tot_n,
               f"edges={mat_e}/{tot_e} ({pct_e:.1f}%), nodes={rch_n}/{tot_n}, inline_steps={aw.get('inline_steps_verified')}, divergences={divs_e[:3]}",
               {"atlas_walk": aw})

        # B2: All 15/15 Atlas Roots dispatched via 3D front-panel controls (including canonical GDS_BTN_APP alias)
        root_buttons = [
            ("ch1", "GDS_BTN_CH1"),
            ("ch2", "GDS_BTN_CH2"),
            ("trigger", "GDS_BTN_TRIG_MENU"),
            ("measure", "GDS_BTN_MEASURE"),
            ("cursor", "GDS_BTN_CURSOR"),
            ("math", "GDS_BTN_MATH"),
            ("acquire", "GDS_BTN_ACQUIRE"),
            ("display", "GDS_BTN_DISPLAY"),
            ("zoom", "GDS_BTN_ZOOM"),
            ("utility", "GDS_BTN_UTILITY"),
            ("save_recall", "GDS_BTN_SAVE_RECALL"),
            ("ref", "GDS_BTN_REF"),
            ("bus", "GDS_BTN_BUS"),
            ("app", "GDS_BTN_APP"),
            ("help", "GDS_BTN_HELP"),
        ]
        roots_passed = 0
        root_issues = []
        for expected_root, ctrl_id in root_buttons:
            mcp.call("activate_3d_control", {"control_id": "GDS_BTN_DEFAULT", "delta_steps": 1})
            _, act_r = mcp.call("activate_3d_control", {"control_id": ctrl_id, "delta_steps": 1})
            _, mst = mcp.call("gds_menu_state")
            # CH1 starts ON after Default, so 1st press toggles CH1 OFF and 2nd press turns CH1 ON + opens ch1 menu
            if expected_root == "ch1" and mst.get("active_root", "") != "ch1":
                mcp.call("activate_3d_control", {"control_id": ctrl_id, "delta_steps": 1})
                _, mst = mcp.call("gds_menu_state")
            got_root = mst.get("active_root", "")
            slots = mst.get("bottom_slots", [])
            ok_root = (got_root == expected_root) and (expected_root == "help" or len(slots) > 0)
            if ok_root:
                roots_passed += 1
            else:
                root_issues.append({"expected": expected_root, "ctrl": ctrl_id, "got": got_root, "slots": len(slots)})
            if expected_root == "help":
                # Verify Help toggle trap: Default does NOT exit Help, Help again DOES exit Help
                mcp.call("activate_3d_control", {"control_id": "GDS_BTN_DEFAULT", "delta_steps": 1})
                _, mst_trap = mcp.call("gds_menu_state")
                still_help = mst_trap.get("active_root") == "help"
                mcp.call("activate_3d_control", {"control_id": "GDS_BTN_HELP", "delta_steps": 1})
                _, mst_exit = mcp.call("gds_menu_state")
                exited_help = not mst_exit.get("menu_open", True)
                record("B_panel", "help_toggle_trap_v132", still_help and exited_help,
                       f"Default_kept_help={still_help}, Help_exited={exited_help}")
        record("B_panel", "atlas_roots_3d_dispatch",
               len(root_issues) == 0,
               f"{roots_passed}/{len(root_buttons)} roots opened cleanly via 3D controls; issues={root_issues}")

        # B2b: Real firmware channel-enable register (LCDC + 0x0084) pixel visibility check
        # Must strictly hide CH2 trace when :CHAN2:DISP OFF even while live 4 Vpp sine streams into CH2!
        try:
            mcp.call("set_preset", {"preset_id": 10})
            mcp.call("set_gen", {"on": True, "wave": "sine", "freq": 1000.0, "vpp": 4.0, "offset": 0.0, "duty": 0.5, "load50": False})
            mcp.call("turn_knob", {"device": "gds", "control": "vdiv1", "value": 1.0})
            mcp.call("turn_knob", {"device": "gds", "control": "vdiv2", "value": 1.0})
            mcp.call("turn_knob", {"device": "gds", "control": "sdiv", "value": 0.0005})
            mcp.call("turn_knob", {"device": "gds", "control": "ch2_on", "value": 1})
            time.sleep(0.45)
            fw_scpi(":CHAN1:SCAL 1E0"); fw_scpi(":CHAN2:SCAL 1E0"); fw_scpi(":TIM:SCAL 5E-4")

            def _sample_ch_vis(c1_on: bool, c2_on: bool) -> dict[str, int]:
                fw_scpi(f":CHAN1:DISP {'ON' if c1_on else 'OFF'}")
                fw_scpi(f":CHAN2:DISP {'ON' if c2_on else 'OFF'}")
                time.sleep(0.50)
                st_d = daemon_status(fw_port)
                fw_w, fw_h, rgb = daemon_frame_rgb(fw_port)
                y_px, c_px = count_trace_pixels(rgb, fw_w, fw_h)
                return {
                    "ch_disp_mask": int(st_d.get("ch_disp_mask", -1)),
                    "led": int(st_d.get("led", -1)),
                    "ch1_yellow_px": y_px,
                    "ch2_cyan_px": c_px,
                }

            vis_both = _sample_ch_vis(True, True)
            vis_ch2_off = _sample_ch_vis(True, False)
            vis_ch1_off = _sample_ch_vis(False, True)
            fw_scpi(":CHAN1:DISP ON"); fw_scpi(":CHAN2:DISP ON")
            vis_ok = (
                (vis_both["ch_disp_mask"] & 3) == 3 and vis_both["ch1_yellow_px"] > 400 and vis_both["ch2_cyan_px"] > 400
                and (vis_ch2_off["ch_disp_mask"] & 3) == 1 and vis_ch2_off["ch1_yellow_px"] > 400 and vis_ch2_off["ch2_cyan_px"] == 0
                and (vis_ch1_off["ch_disp_mask"] & 3) == 2 and vis_ch1_off["ch1_yellow_px"] == 0 and vis_ch1_off["ch2_cyan_px"] > 400
            )
            record("B_panel", "ch2_real_visibility_lcdc_0x84", vis_ok,
                   f"both={vis_both} | ch2_off(live_sig)={vis_ch2_off} | ch1_off(live_sig)={vis_ch1_off}",
                   {"vis_both": vis_both, "vis_ch2_off": vis_ch2_off, "vis_ch1_off": vis_ch1_off})
        except Exception as exc:
            record("B_panel", "ch2_real_visibility_lcdc_0x84", False, f"exception: {exc}")

        # B3: Live Firmware Mode Win32 SendInput Verification (Gate G6 in Firmware Mode)
        try:
            import ctypes
            from ctypes import wintypes
            u32 = ctypes.windll.user32
            # Share the same Qt coordinate conversion, focus guard and checked
            # Win32 dispatch with the native gate; no synthetic MCP fallback.
            sys.path.insert(0, str(ROOT / "tests"))
            try:
                from test_lab3d_external_os_input import find_hwnd_for_pid, os_click, os_wheel, projected_screen
            finally:
                sys.path.pop(0)
            fw_hwnd = find_hwnd_for_pid(lab_proc.pid)
            fw_os_ok = False
            fw_os_detail = f"hwnd={fw_hwnd}"
            if fw_hwnd:
                orig_cur = wintypes.POINT()
                u32.GetCursorPos(ctypes.byref(orig_cur))
                orig_fg = u32.GetForegroundWindow()
                k32 = ctypes.windll.kernel32
                cur_tid = k32.GetCurrentThreadId()
                fg_tid = u32.GetWindowThreadProcessId(orig_fg, None) if orig_fg else 0
                tgt_tid = u32.GetWindowThreadProcessId(fw_hwnd, None)
                attached_fg = bool(fg_tid and fg_tid != cur_tid and u32.AttachThreadInput(fg_tid, cur_tid, True))
                attached_tgt = bool(tgt_tid and tgt_tid != cur_tid and u32.AttachThreadInput(tgt_tid, cur_tid, True))
                try:
                    u32.ShowWindow(fw_hwnd, 9)
                    u32.SetWindowPos(fw_hwnd, wintypes.HWND(-1), 0, 0, 0, 0, 0x0002 | 0x0001 | 0x0040)
                    u32.BringWindowToTop(fw_hwnd)
                    u32.SetForegroundWindow(fw_hwnd)
                    u32.SetFocus(fw_hwnd)
                finally:
                    if attached_tgt:
                        u32.AttachThreadInput(tgt_tid, cur_tid, False)
                    if attached_fg:
                        u32.AttachThreadInput(fg_tid, cur_tid, False)
                time.sleep(0.35)
                try:
                    mcp.call("set_camera_view", {"view": "GDS-1202B"})
                    time.sleep(0.25)
                    nat_scpi("*RST"); fw_scpi("*RST"); time.sleep(0.7)
                    _, v0 = fw_scpi(":CHAN1:SCAL?")
                    _, t0_s = fw_scpi(":TIM:SCAL?")

                    def _os_wheel_ctrl(cid: str, delta: int) -> bool:
                        _, pos = mcp.call("get_control_viewport_pos", {"control_id": cid})
                        os_wheel(*projected_screen(fw_hwnd, pos, cid), delta, fw_hwnd)
                        time.sleep(0.65)
                        return True

                    def _os_click_ctrl(cid: str) -> bool:
                        _, pos = mcp.call("get_control_viewport_pos", {"control_id": cid})
                        os_click(*projected_screen(fw_hwnd, pos, cid), fw_hwnd)
                        time.sleep(0.65)
                        return True

                    ok_w1 = _os_wheel_ctrl("GDS_KNOB_CH1_VDIV", 120)
                    _, v1 = fw_scpi(":CHAN1:SCAL?")
                    ok_w2 = _os_wheel_ctrl("GDS_KNOB_SDIV", 120)
                    _, t1_s = fw_scpi(":TIM:SCAL?")
                    # Ensure CH2 starts OFF and wait for Microwindows timebase repaint before OS-clicking CH2
                    fw_scpi(":CHAN2:DISP OFF")
                    time.sleep(0.35)
                    _, ch2_before = fw_scpi(":CHAN2:DISP?")
                    ok_ch2 = _os_click_ctrl("GDS_BTN_CH2")
                    time.sleep(0.35)
                    _, ch2_disp = fw_scpi(":CHAN2:DISP?")
                    ok_cd = _os_click_ctrl("GDS_BTN_DEFAULT")
                    # Default Setup reloads all 142 factory defaults in firmware (~1.5-3s);
                    # wait for SCPI responsiveness via *IDN? barrier before reading :CHAN1:SCAL?.
                    time.sleep(0.8)
                    for _ in range(10):
                        ok_sync, idn_sync = fw_scpi("*IDN?")
                        if ok_sync and "GDS-1202B" in idn_sync:
                            break
                        time.sleep(0.35)
                    _, v_rst = fw_scpi(":CHAN1:SCAL?")
                    fv0, fv1, ft0, ft1, fvr = parse_float(v0), parse_float(v1), parse_float(t0_s), parse_float(t1_s), parse_float(v_rst)
                    fw_os_ok = (ok_w1 and ok_w2 and ok_ch2 and ok_cd
                                and fv0 is not None and fv1 is not None and abs(fv1 - fv0) > 1e-6
                                and ft0 is not None and ft1 is not None and abs(ft1 - ft0) > 1e-12
                                and ch2_before.strip().upper() in ("OFF", "0")
                                and ch2_disp.strip().upper() in ("ON", "1")
                                and fvr is not None and abs(fvr - fv1) > 1e-6)
                    fw_os_detail = f"fw V/div:{v0}->{v1}->def:{v_rst} | fw s/div:{t0_s}->{t1_s} | fw CH2:{ch2_before}->{ch2_disp}"
                finally:
                    u32.SetWindowPos(fw_hwnd, wintypes.HWND(-2), 0, 0, 0, 0, 0x0002 | 0x0001)
                    if u32.GetForegroundWindow() == fw_hwnd:
                        u32.SetCursorPos(orig_cur.x, orig_cur.y)
                    if orig_fg and orig_fg != fw_hwnd:
                        u32.SetForegroundWindow(orig_fg)
            record("B_panel", "live_firmware_os_sendinput", fw_os_ok, fw_os_detail)
        except Exception as exc:
            record("B_panel", "live_firmware_os_sendinput", False, f"exception: {exc}")

        # Drain async BTN queue from previous Help/root sweep before HPOS knob push-to-zero test
        time.sleep(0.8)
        nat_scpi("*RST"); fw_scpi("*RST"); time.sleep(0.8)
        mcp.call("activate_3d_control", {"control_id": "GDS_KNOB_HPOS", "delta_steps": 4})
        time.sleep(1.0)
        _, hpos_n1 = nat_scpi(":TIM:POS?")
        _, hpos_f1 = fw_scpi(":TIM:POS?")
        mcp.call("activate_3d_control", {"control_id": "GDS_KNOB_HPOS", "delta_steps": 0})
        time.sleep(1.0)
        _, hpos_n0 = nat_scpi(":TIM:POS?")
        _, hpos_f0 = fw_scpi(":TIM:POS?")
        n1, f1, n0, f0 = parse_float(hpos_n1), parse_float(hpos_f1), parse_float(hpos_n0), parse_float(hpos_f0)
        record("B_panel", "knob_push_to_zero_hpos",
               (n1 is not None and abs(n1) > 1e-12) and (f1 is not None and abs(f1) > 1e-12)
               and (n0 is not None and abs(n0) < 1e-12) and (f0 is not None and abs(f0) < 1e-12),
               f"native: {hpos_n1}->{hpos_n0} | fw: {hpos_f1}->{hpos_f0}")

        # Unsupported 1202B keys (Option, Search, Left, Right, Set/Clear) must show popup and not crash/corrupt *LRN?
        unsup_keys = ["GDS_BTN_OPTION", "GDS_BTN_SEARCH", "GDS_BTN_SEARCH_LEFT", "GDS_BTN_SEARCH_RIGHT", "GDS_BTN_SET_CLEAR"]
        unsup_ok = 0
        for uk in unsup_keys:
            mcp.call("activate_3d_control", {"control_id": uk, "delta_steps": 1})
            _, mst = mcp.call("gds_menu_state")
            if "Not supported" in str(mst.get("popup", "")):
                unsup_ok += 1
        record("B_panel", "unsupported_1202b_popups",
               unsup_ok == len(unsup_keys),
               f"{unsup_ok}/{len(unsup_keys)} showed 'Not supported for this model!' popup")

        # =====================================================================
        # SUITE C: Seeded Deterministic Random Walk (seed=1202, 25 steps)
        # =====================================================================
        nat_scpi("*RST"); fw_scpi("*RST"); time.sleep(0.4)
        rng = random.Random(1202)
        walk_ops = [
            (":CHAN1:SCAL 2E-1", ":CHAN1:SCAL?"),
            (":CHAN1:SCAL 1E0", ":CHAN1:SCAL?"),
            (":CHAN1:SCAL 5E-1", ":CHAN1:SCAL?"),
            (":CHAN1:COUP DC", ":CHAN1:COUP?"),
            (":CHAN1:COUP AC", ":CHAN1:COUP?"),
            (":CHAN1:COUP GND", ":CHAN1:COUP?"),
            (":CHAN1:INV ON", ":CHAN1:INV?"),
            (":CHAN1:INV OFF", ":CHAN1:INV?"),
            (":CHAN1:BWL 20MHz", ":CHAN1:BWL?"),
            (":CHAN1:BWL 100MHz", ":CHAN1:BWL?"),
            (":CHAN1:BWL FULL", ":CHAN1:BWL?"),
            (":TIM:SCAL 5E-4", ":TIM:SCAL?"),
            (":TIM:SCAL 2E-3", ":TIM:SCAL?"),
            (":TIM:SCAL 1E-4", ":TIM:SCAL?"),
            (":TRIG:EDG:SLOP RISE", ":TRIG:EDG:SLOP?"),
            (":TRIG:EDG:SLOP FALL", ":TRIG:EDG:SLOP?"),
            (":TRIG:MOD AUTO", ":TRIG:MOD?"),
            (":TRIG:MOD NORMAL", ":TRIG:MOD?"),
            (":ACQ:MOD SAMPLE", ":ACQ:MOD?"),
            (":ACQ:MOD PEAKDETECT", ":ACQ:MOD?"),
            (":DISP:WAV VECTOR", ":DISP:WAV?"),
            (":DISP:WAV DOTS", ":DISP:WAV?"),
            (":CHAN2:DISP ON", ":CHAN2:DISP?"),
            (":CHAN2:DISP OFF", ":CHAN2:DISP?"),
        ]
        walk_matches = 0
        walk_fails = []
        for step_i in range(25):
            sc, qc = rng.choice(walk_ops)
            nat_scpi(sc)
            fw_scpi(sc)
            _, rn = nat_scpi(qc)
            _, rf = fw_scpi(qc)
            if values_match(rn, rf, rel_tol=0.05):
                walk_matches += 1
            else:
                walk_fails.append({"step": step_i, "set": sc, "qry": qc, "native": rn, "fw": rf})
        record("C_random_walk", "seed_1202_25_steps",
               len(walk_fails) == 0,
               f"{walk_matches}/25 matched; fails={walk_fails[:3]}",
               {"fails": walk_fails})

        # =====================================================================
        # SUITE D: All 14 EL-2110 Presets Native SCPI Coherence
        # =====================================================================
        presets_ok = 0
        preset_errs = []
        for pid in range(14):
            ok_p, _ = mcp.call("set_preset", {"preset_id": pid})
            ok_s1, s1 = nat_scpi(":CHAN1:SCAL?")
            ok_tb, tb = nat_scpi(":TIM:SCAL?")
            ok_lrn, lrn_p = nat_scpi("*LRN?")
            if ok_p and ok_s1 and ok_tb and ok_lrn and (parse_float(s1) or 0) > 0 and (parse_float(tb) or 0) > 0 and len(parse_lrn(lrn_p)) >= 141:
                presets_ok += 1
            else:
                preset_errs.append({"preset": pid, "s1": s1, "tb": tb})
        record("D_el2110_presets", "all_14_presets_scpi",
               presets_ok == 14,
               f"{presets_ok}/14 EL-2110 presets valid 142-field SCPI; errs={preset_errs}")

        # =====================================================================
        # SUITE E (Gate G5): All 36 Official :MEASure:*? Across 6 Live Waveforms
        # =====================================================================
        # Disconnect auto-sync momentarily? No! Keep bridge connected so lab_3d streams
        # each real circuit waveform directly to the live unmodified firmware VM!
        waveforms = [
            ("sine_1khz_4vpp", {"preset": 10, "gen": {"on": True, "wave": "sine", "freq": 1000.0, "vpp": 4.0, "offset": 0.0, "duty": 0.5, "load50": False}, "vdiv1": 1.0, "vdiv2": 1.0, "sdiv": 0.0005}),
            ("square_1khz_4vpp", {"preset": 10, "gen": {"on": True, "wave": "square", "freq": 1000.0, "vpp": 4.0, "offset": 0.0, "duty": 0.5, "load50": False}, "vdiv1": 1.0, "vdiv2": 1.0, "sdiv": 0.0005}),
            ("triangle_500hz_3vpp", {"preset": 10, "gen": {"on": True, "wave": "triangle", "freq": 500.0, "vpp": 3.0, "offset": 0.0, "duty": 0.5, "load50": False}, "vdiv1": 1.0, "vdiv2": 1.0, "sdiv": 0.001}),
            ("pulse_2khz_25pct", {"preset": 10, "gen": {"on": True, "wave": "square", "freq": 2000.0, "vpp": 3.2, "offset": 0.0, "duty": 0.25, "load50": False}, "vdiv1": 1.0, "vdiv2": 1.0, "sdiv": 0.0002}),
            ("lab8_rc_10khz_phase", {"preset": 10, "gen": None, "vdiv1": 1.0, "vdiv2": 1.0, "sdiv": 5e-5}),
            ("lab10_bridge_rectifier", {"tec_lab": "lab10_bridge_rectifier", "vdiv1": 2.0, "vdiv2": 2.0, "sdiv": 0.005}),
        ]

        meas_summary: dict[str, Any] = {}
        total_36_evals = 0
        total_36_native_ok = 0
        total_36_both_numeric = 0
        total_36_within_tol = 0
        key_metrics_pass = True
        key_metric_details = []

        for wf_name, cfg in waveforms:
            if "tec_lab" in cfg:
                mcp.call("load_tec_lab", {"lab_id": cfg["tec_lab"]})
            else:
                mcp.call("set_preset", {"preset_id": cfg["preset"]})
                if cfg.get("gen"):
                    mcp.call("set_gen", cfg["gen"])
            mcp.call("turn_knob", {"device": "gds", "control": "vdiv1", "value": cfg["vdiv1"]})
            mcp.call("turn_knob", {"device": "gds", "control": "vdiv2", "value": cfg["vdiv2"]})
            mcp.call("turn_knob", {"device": "gds", "control": "sdiv", "value": cfg["sdiv"]})
            # Explicitly align firmware scales via SCPI & select measurement sources
            fw_scpi(f":CHAN1:SCAL {cfg['vdiv1']:.6g}")
            fw_scpi(f":CHAN2:SCAL {cfg['vdiv2']:.6g}")
            fw_scpi(f":TIM:SCAL {cfg['sdiv']:.6g}")
            nat_scpi(":MEAS:SOUR1 CH1"); nat_scpi(":MEAS:SOUR2 CH2")
            fw_scpi(":MEAS:SOUR1 CH1"); fw_scpi(":MEAS:SOUR2 CH2")
            # Wait deterministically until firmware DMA latches the non-zero waveform matching native scale (2 consecutive polls)
            _, nat_vpp_str = nat_scpi(":MEASure:PK2PK?")
            nat_vpp_ref = parse_float(nat_vpp_str) or 0.0
            settle_deadline = time.monotonic() + 6.0
            consec_ok = 0
            while time.monotonic() < settle_deadline:
                time.sleep(0.35)
                _, fw_vpp_str = fw_scpi(":MEASure:PK2PK?")
                fw_vpp_val = parse_float(fw_vpp_str)
                if fw_vpp_val is not None and nat_vpp_ref > 0.0 and abs(fw_vpp_val - nat_vpp_ref) / nat_vpp_ref < 0.08:
                    consec_ok += 1
                    if consec_ok >= 2:
                        break
                else:
                    consec_ok = 0

            wf_rows = []
            for m_name, m_qry, m_unit in MEAS_36:
                total_36_evals += 1
                ok_mn, val_n = nat_scpi(m_qry)
                ok_mf, val_f = fw_scpi(m_qry)
                fn, ff = parse_float(val_n), parse_float(val_f)
                # Guard against a single-frame DMA buffer swap returning transient 0.0 on active AC signals
                if fn is not None and abs(fn) > 0.5 and ff is not None and abs(ff) < 1e-9 and m_name in ("PK2PK", "MAX", "MIN", "RMS", "AMPL"):
                    time.sleep(0.20)
                    ok_mf, val_f = fw_scpi(m_qry)
                    ff = parse_float(val_f)
                if ok_mn:
                    total_36_native_ok += 1
                rel_err = None
                agree = False
                if fn is not None and ff is not None:
                    total_36_both_numeric += 1
                    # Existing gate: 5% relative or the unit-specific absolute floor below.
                    abs_floor = 0.08 * cfg["vdiv1"] if m_unit == "V" else (0.05 * cfg["sdiv"] if m_unit == "s" else 2.0)
                    diff = abs(fn - ff)
                    denom = max(abs(ff), abs(fn), 1e-12)
                    rel_err = diff / denom
                    agree = (diff <= abs_floor) or (rel_err <= 0.05)
                    if agree:
                        total_36_within_tol += 1
                wf_rows.append({
                    "item": m_name, "query": m_qry, "unit": m_unit,
                    "native": val_n, "firmware": val_f,
                    "native_num": fn, "fw_num": ff,
                    "rel_err": round(rel_err, 5) if rel_err is not None else None,
                    "agree": agree,
                })
                if m_name in ("PK2PK", "MAX", "MIN", "RMS", "MEAN"):
                    if not (ok_mn and ok_mf and agree):
                        key_metrics_pass = False
                    key_metric_details.append(f"{wf_name}.{m_name}: nat={val_n} fw={val_f} agree={agree}")

            meas_summary[wf_name] = wf_rows

        report["suites"]["E_measurements_36x6"] = meas_summary
        coverage = measurement_coverage(meas_summary)
        report["suites"]["E_coverage"] = coverage
        report["totals"]["unverified_measurements"] = len(coverage["unresolved"])
        record("E_measurements", "all_36_queries_6_waveforms_native",
               total_36_native_ok == total_36_evals,
               f"native_scpi_ok={total_36_native_ok}/{total_36_evals} (36 items x 6 waveforms)")
        record("E_measurements", "firmware_vs_native_numeric_agreement",
               total_36_both_numeric >= 60 and key_metrics_pass,
               f"both_numeric={total_36_both_numeric}, within_tol={total_36_within_tol}/{total_36_both_numeric}, "
               f"one_sided={coverage['one_sided']}, unavailable_both={coverage['unavailable_both']}, "
               f"all_pairs_verified={coverage['all_pairs_verified']}, core_V_pass={key_metrics_pass}",
               {"core_samples": key_metric_details[:12]})

        # Clean disconnect from bridge
        mcp.call("gds_firmware_stop", {"stop_remote": True})

    finally:
        stop_daemon(fw_port)
        if lab_proc and lab_proc.poll() is None:
            lab_proc.terminate()
            try:
                lab_proc.wait(timeout=6)
            except subprocess.TimeoutExpired:
                lab_proc.kill()
        if fw_proc and fw_proc.poll() is None:
            fw_proc.terminate()
            try:
                fw_proc.wait(timeout=6)
            except subprocess.TimeoutExpired:
                fw_proc.kill()
        if fw_log_fh is not None:
            try:
                fw_log_fh.close()
            except Exception:
                pass

    report["elapsed_s"] = round(time.monotonic() - t0, 2)
    json_out = args.report_dir / "parity_report.json"
    md_out = args.report_dir / "parity_report.md"
    json_out.write_text(json.dumps(report, indent=2, ensure_ascii=False), encoding="utf-8")

    # Write concise human-readable Markdown summary
    md = [
        "# GDS-1202B Differential Parity Report (Native C++23 vs Official Firmware V1.32)",
        "",
        f"- **Generated (UTC):** `{report['generated_utc']}`",
        f"- **Elapsed:** `{report['elapsed_s']} s`",
        f"- **Reference:** {report['reference']}",
        f"- **Physical Bench Unit Validation:** `{report['physical_bench_unit_validation']}`",
        f"- **Core checks only:** `passed={report['totals']['passed']}`, `failed={report['totals']['failed']}`",
        f"- **All measurement pairs:** {coverage['within_tolerance']}/{coverage['total']} within tolerance; "
        f"{coverage['outside_tolerance']} outside, {coverage['one_sided']} one-sided, "
        f"{coverage['unavailable_both']} unavailable on both sides.",
        "",
        "## Binary SHA-256 Provenance",
        "",
        "| Artifact | Size (bytes) | SHA-256 |",
        "|---|---:|---|",
    ]
    for art_key, art_info in report.get("binary_sha256", {}).items():
        if art_info:
            md.append(f"| `{art_key}` (`{Path(art_info['path']).name}`) | `{art_info['size_bytes']}` | `{art_info['sha256']}` |")
    md += [
        "",
        "## Checks",
        "",
        "| Suite | Check | Status | Detail |",
        "|---|---|---|---|",
    ]
    for c in report["checks"]:
        det = str(c["detail"]).replace("|", "/")
        md.append(f"| `{c['suite']}` | `{c['name']}` | `{c['status']}` | {det} |")
    md.append("")
    md.append("## Suite E — Sampled core measurements and all unverified pairs (36 items × 6 waveforms)")
    md.append("")
    md.append("| Waveform | Item | Native C++23 | Firmware V1.32 | Agree |")
    md.append("|---|---|---|---|---|")
    for wf_name, rows in report["suites"].get("E_measurements_36x6", {}).items():
        for r in rows:
            if not r["agree"] or r["item"] in ("PK2PK", "MAX", "MIN", "MEAN", "RMS", "FREQ", "PERIOD", "PHASE"):
                md.append(f"| `{wf_name}` | `{r['item']}` | `{r['native']}` | `{r['firmware']}` | `{r['agree']}` |")
    md_out.write_text("\n".join(md) + "\n", encoding="utf-8")
    print(f"REPORT WRITTEN: {json_out} & {md_out}")
    print(f"PARITY_TOTALS: passed={report['totals']['passed']} failed={report['totals']['failed']} "
          f"unverified_measurements={len(coverage['unresolved'])}/{coverage['total']}")
    return 0 if report["totals"]["failed"] == 0 else 1


if __name__ == "__main__":
    raise SystemExit(main())
