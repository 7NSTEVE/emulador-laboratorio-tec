#!/usr/bin/env python3
"""Live GDS-1202B Native Windows Firmware VM Performance, Latency & 60s Endurance Benchmark.

Measures on the actual compiled binaries (zero mocks):
  1. Daemon + QEMU native boot time (wall s) and active shared-memory transport (`win32-shm`).
  2. Official 3D DXGI benchmark (`lab_3d.exe --benchmark 1920x1080 --gds-firmware-bridge ...`)
     reporting 3D FPS, 1% low, p99 frame time, GPU adapter/VRAM, RAM, CPU%, recompute breakdown,
     and live GDS LCD frame rate during active 3D rendering.
  3. Steady-state zero-copy Win32 shared-memory LCD FPS inside interactive `lab_3d.exe`.
  4. Real end-to-end latencies (ms): front-panel buttons, knobs, SCPI queries, `:TIM:SCAL` changes.
  5. Live 3D viewport verification screenshots (CH1+CH2 ON vs CH2 OFF with live 4 Vpp signal).
  6. Continuous 60-second multi-instrument endurance (GDS-1202B live FW + GDM-8341 + GPE-2323 + Hantek)
     with periodic RAM/CPU sampling across `lab_3d.exe`, `gds_bridge_daemon.exe`, and `qemu-system-arm.exe`,
     followed by clean shutdown and orphan-process verification (`0` orphans).
"""
from __future__ import annotations

import argparse
import ctypes
from ctypes import wintypes
import hashlib
import json
import os
import socket
import statistics
import subprocess
import sys
import tempfile
import time
import urllib.error
import urllib.request
from datetime import datetime, timezone
from pathlib import Path
from typing import Any

ROOT = Path(__file__).resolve().parents[2]
LAB_3D = ROOT / "build" / "lab_3d.exe"
GDS_DAEMON = ROOT / "build" / "gds_bridge_daemon.exe"
DEFAULT_OUT = ROOT / "evidencias" / "gds_parity" / "gds_live_perf_endurance.json"
DEFAULT_SHOT_DIR = ROOT / "evidencias" / "gds_parity"


# Win32 process telemetry helpers (RAM Working Set & CPU times, zero external deps)
class PROCESS_MEMORY_COUNTERS_EX(ctypes.Structure):
    _fields_ = [
        ("cb", wintypes.DWORD),
        ("PageFaultCount", wintypes.DWORD),
        ("PeakWorkingSetSize", ctypes.c_size_t),
        ("WorkingSetSize", ctypes.c_size_t),
        ("QuotaPeakPagedPoolUsage", ctypes.c_size_t),
        ("QuotaPagedPoolUsage", ctypes.c_size_t),
        ("QuotaPeakNonPagedPoolUsage", ctypes.c_size_t),
        ("QuotaNonPagedPoolUsage", ctypes.c_size_t),
        ("PagefileUsage", ctypes.c_size_t),
        ("PeakPagefileUsage", ctypes.c_size_t),
        ("PrivateUsage", ctypes.c_size_t),
    ]


class FILETIME(ctypes.Structure):
    _fields_ = [("dwLowDateTime", wintypes.DWORD), ("dwHighDateTime", wintypes.DWORD)]


_k32 = ctypes.windll.kernel32
_psapi = ctypes.windll.psapi
PROCESS_QUERY_LIMITED_INFORMATION = 0x1000


def _ft_to_sec(ft: FILETIME) -> float:
    return ((ft.dwHighDateTime << 32) | ft.dwLowDateTime) / 1e7


def query_pid_metrics(pid: int) -> dict[str, Any] | None:
    h = _k32.OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, False, pid)
    if not h:
        return None
    try:
        pmc = PROCESS_MEMORY_COUNTERS_EX()
        pmc.cb = ctypes.sizeof(pmc)
        ws_mb = priv_mb = peak_mb = 0.0
        if _psapi.GetProcessMemoryInfo(h, ctypes.byref(pmc), pmc.cb):
            ws_mb = pmc.WorkingSetSize / (1024.0 * 1024.0)
            priv_mb = pmc.PrivateUsage / (1024.0 * 1024.0)
            peak_mb = pmc.PeakWorkingSetSize / (1024.0 * 1024.0)
        c_ft, e_ft, k_ft, u_ft = FILETIME(), FILETIME(), FILETIME(), FILETIME()
        cpu_s = 0.0
        if _k32.GetProcessTimes(h, ctypes.byref(c_ft), ctypes.byref(e_ft), ctypes.byref(k_ft), ctypes.byref(u_ft)):
            cpu_s = _ft_to_sec(k_ft) + _ft_to_sec(u_ft)
        return {
            "pid": pid,
            "working_set_mb": round(ws_mb, 2),
            "private_mb": round(priv_mb, 2),
            "peak_ws_mb": round(peak_mb, 2),
            "cpu_time_s": round(cpu_s, 3),
        }
    finally:
        _k32.CloseHandle(h)


def find_pids_by_name(exe_name: str) -> list[int]:
    out = subprocess.check_output(
        ["tasklist", "/FI", f"IMAGENAME eq {exe_name}", "/FO", "CSV", "/NH"],
        text=True, encoding="utf-8", errors="replace",
    )
    pids: list[int] = []
    for line in out.splitlines():
        line = line.strip()
        if not line or line.startswith("INFO:"):
            continue
        parts = [p.strip().strip('"') for p in line.split(",")]
        if len(parts) >= 2 and parts[0].lower() == exe_name.lower():
            try:
                pids.append(int(parts[1]))
            except ValueError:
                pass
    return pids


def sha256_file(path: Path | None) -> dict[str, Any] | None:
    if path is None or not path.is_file():
        return None
    h = hashlib.sha256()
    with path.open("rb") as fh:
        for chunk in iter(lambda: fh.read(1 << 20), b""):
            h.update(chunk)
    return {"path": str(path), "size_bytes": path.stat().st_size, "sha256": h.hexdigest()}


def resolve_vm_assets() -> tuple[Path | None, Path | None]:
    q_cands = [
        Path(os.environ["GDS_VM_QEMU_EXE"]) if os.environ.get("GDS_VM_QEMU_EXE") else None,
        ROOT / "build" / "gds_vm" / "qemu-system-arm.exe",
        Path(r"D:\gds1000b-vm\bin\qemu-system-arm.exe"),
    ]
    f_cands = [
        Path(os.environ["GDS_VM_FIRMWARE_ZIP"]) if os.environ.get("GDS_VM_FIRMWARE_ZIP") else None,
        ROOT / "data" / "gds1202b" / "firmware" / "GDS-1000B-v1.32-oficial.zip",
        Path(r"D:\Descargas\GDS-1000B-v1.32-oficial.zip"),
    ]
    return (
        next((p for p in q_cands if p is not None and p.is_file()), None),
        next((p for p in f_cands if p is not None and p.is_file()), None),
    )


def free_port() -> int:
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def daemon_cmd(port: int, cmd: str, timeout: float = 5.0) -> str:
    with socket.create_connection(("127.0.0.1", port), timeout=timeout) as s:
        s.settimeout(timeout)
        s.sendall((cmd.strip() + "\n").encode("utf-8"))
        return s.makefile("r", encoding="utf-8", errors="replace").readline().strip()


def wait_daemon_ready(port: int, proc: subprocess.Popen, timeout_s: float = 75.0) -> tuple[float, dict[str, Any]]:
    t0 = time.monotonic()
    deadline = t0 + timeout_s
    while time.monotonic() < deadline:
        if proc.poll() is not None:
            raise RuntimeError(f"gds_bridge_daemon exited early rc={proc.returncode}")
        try:
            line = daemon_cmd(port, "STATUS", timeout=2.5)
            if line:
                d = json.loads(line)
                if d.get("error"):
                    raise RuntimeError(f"daemon error: {d['error']}")
                if d.get("ready"):
                    return round(time.monotonic() - t0, 3), d
        except Exception:
            pass
        time.sleep(0.20)
    raise RuntimeError("Timeout waiting for gds_bridge_daemon READY")


class LabMcp:
    def __init__(self, port: int) -> None:
        self.url = f"http://127.0.0.1:{port}/mcp"
        self.health_url = f"http://127.0.0.1:{port}/health"
        self.opener = urllib.request.build_opener(urllib.request.ProxyHandler({}))
        self._id = 0

    def wait_ready(self, timeout_s: float = 25.0) -> dict[str, Any]:
        dl = time.monotonic() + timeout_s
        while time.monotonic() < dl:
            try:
                with self.opener.open(self.health_url, timeout=2.0) as r:
                    return json.loads(r.read().decode("utf-8"))
            except Exception:
                time.sleep(0.25)
        raise RuntimeError("Timeout waiting for lab_3d /health")

    def call(self, name: str, args: dict[str, Any] | None = None, timeout: float = 20.0) -> tuple[bool, dict[str, Any]]:
        self._id += 1
        payload = {"jsonrpc": "2.0", "id": self._id, "method": "tools/call",
                   "params": {"name": name, "arguments": args or {}}}
        req = urllib.request.Request(
            self.url, data=json.dumps(payload).encode("utf-8"), method="POST",
            headers={"Content-Type": "application/json"},
        )
        with self.opener.open(req, timeout=timeout) as r:
            doc = json.loads(r.read().decode("utf-8"))
        res = doc.get("result", {})
        txt = res.get("content", [{}])[0].get("text", "{}")
        return (not bool(res.get("isError", False))), json.loads(txt)


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--duration", type=float, default=60.0, help="Endurance loop duration in seconds (default: 60)")
    ap.add_argument("--out", type=Path, default=DEFAULT_OUT)
    ap.add_argument("--shot-dir", type=Path, default=DEFAULT_SHOT_DIR)
    args = ap.parse_args()

    qemu_exe, fw_zip = resolve_vm_assets()
    if not LAB_3D.is_file() or not GDS_DAEMON.is_file() or qemu_exe is None or fw_zip is None:
        print("FAIL: missing lab_3d.exe, gds_bridge_daemon.exe, qemu-system-arm.exe, or firmware zip", file=sys.stderr)
        return 1

    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.shot_dir.mkdir(parents=True, exist_ok=True)

    pre_qemu_pids = set(find_pids_by_name("qemu-system-arm.exe"))
    pre_daemon_pids = set(find_pids_by_name("gds_bridge_daemon.exe"))

    fw_port = free_port()
    lab_port = free_port()
    fw_proc: subprocess.Popen | None = None
    lab_proc: subprocess.Popen | None = None

    report: dict[str, Any] = {
        "generated_utc": datetime.now(timezone.utc).isoformat(),
        "binary_sha256": {
            "lab_3d_exe": sha256_file(LAB_3D),
            "gds_bridge_daemon_exe": sha256_file(GDS_DAEMON),
            "qemu_system_arm_exe": sha256_file(qemu_exe),
            "firmware_zip": sha256_file(fw_zip),
        },
        "boot": {},
        "dxgi_3d_benchmark_1080p": {},
        "steady_state_lcd_fps": {},
        "latencies_ms": {},
        "screenshots": {},
        "endurance": {},
        "shutdown": {},
        "passed": False,
    }

    try:
        # 1. Start native Windows GDS-1202B firmware VM daemon
        fw_proc = subprocess.Popen(
            [str(GDS_DAEMON), "--host", "127.0.0.1", "--port", str(fw_port)],
            cwd=str(ROOT), stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
        )
        boot_wall_s, st_boot = wait_daemon_ready(fw_port, fw_proc)
        qemu_pids = sorted(set(find_pids_by_name("qemu-system-arm.exe")) - pre_qemu_pids)
        qemu_pid = qemu_pids[0] if qemu_pids else 0
        report["boot"] = {
            "wall_s": boot_wall_s,
            "daemon_pid": fw_proc.pid,
            "qemu_pid": qemu_pid,
            "shm_name": st_boot.get("shm_name", ""),
            "fpga1_ver": st_boot.get("fpga1_ver", ""),
            "ch_disp_mask": st_boot.get("ch_disp_mask", -1),
        }
        print(f"[BOOT] wall={boot_wall_s:.2f}s shm={st_boot.get('shm_name')} qemu_pid={qemu_pid}")

        # 2. Official 1920x1080 DXGI 3D benchmark WITH live GDS-1202B firmware streaming over win32-shm
        with tempfile.TemporaryDirectory(prefix="gds_bench_") as td:
            bench_json = Path(td) / "bench_1080p.json"
            r_b = subprocess.run(
                [str(LAB_3D), "--benchmark", "1920x1080", "--frames", "180", "--camera", "Mesa",
                 "--clean", "--gds-firmware-bridge", f"127.0.0.1:{fw_port}",
                 "--bench-out", str(bench_json)],
                cwd=str(ROOT), capture_output=True, text=True, timeout=90,
            )
            if r_b.returncode != 0 or not bench_json.is_file():
                raise RuntimeError(f"3D benchmark failed rc={r_b.returncode}: {r_b.stderr[-500:]}")
            b_data = json.loads(bench_json.read_text(encoding="utf-8"))
            b_data.pop("frame_times_ms", None)  # keep summary compact
            report["dxgi_3d_benchmark_1080p"] = b_data
            fw_b = b_data.get("gds_firmware", {})
            print(f"[3D BENCH 1080p] avg={b_data.get('avg_fps', 0):.1f} FPS | 1%low={b_data.get('one_pct_low_fps', 0):.1f} FPS | "
                  f"RAM={b_data.get('working_set_mb', 0):.0f} MB | VRAM={b_data.get('gpu_used_vram_mb', 'n/a')} MB | "
                  f"fw_transport={fw_b.get('frame_transport')} fw_fps={fw_b.get('fps', 0):.1f}")

        # 3. Interactive multi-instrument lab_3d.exe + live firmware VM
        lab_proc = subprocess.Popen(
            [str(LAB_3D), "--control-port", str(lab_port), "--ai-memory-vault",
             "--camera", "GDS-1202B", "--clean", "--size", "1280x800"],
            cwd=str(ROOT), stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
        )
        mcp = LabMcp(lab_port)
        mcp.wait_ready(timeout_s=25.0)
        mcp.call("gds_firmware_start", {"mode": "bridge", "host": "127.0.0.1", "port": fw_port})
        for _ in range(40):
            _, fst = mcp.call("gds_firmware_status")
            if fst.get("connected") and fst.get("vm_ready") and fst.get("has_live_frame") and fst.get("frame_transport") == "win32-shm":
                break
            time.sleep(0.25)

        # Configure active dual-channel preset 10 (1 kHz 4 Vpp sine)
        mcp.call("set_preset", {"preset_id": 10})
        mcp.call("set_gen", {"on": True, "wave": "sine", "freq": 1000.0, "vpp": 4.0, "offset": 0.0, "duty": 0.5, "load50": False})
        mcp.call("turn_knob", {"device": "gds", "control": "vdiv1", "value": 1.0})
        mcp.call("turn_knob", {"device": "gds", "control": "vdiv2", "value": 1.0})
        mcp.call("turn_knob", {"device": "gds", "control": "sdiv", "value": 0.0005})
        mcp.call("gds_firmware_scpi", {"command": ":CHAN1:DISP ON"})
        mcp.call("gds_firmware_scpi", {"command": ":CHAN2:DISP ON"})
        mcp.call("gds_firmware_scpi", {"command": ":CHAN1:SCAL 1E0"})
        mcp.call("gds_firmware_scpi", {"command": ":CHAN2:SCAL 1E0"})
        mcp.call("gds_firmware_scpi", {"command": ":TIM:SCAL 5E-4"})
        time.sleep(0.8)

        # Capture visual verification screenshots (CH1+CH2 ON vs CH2 OFF with live signal still connected)
        shot_both = args.shot_dir / "lab3d_live_ch1_ch2_on.png"
        shot_ch2_off = args.shot_dir / "lab3d_live_ch2_off.png"
        mcp.call("capture_3d_viewport", {"path": str(shot_both)})
        st_on = json.loads(daemon_cmd(fw_port, "STATUS"))

        mcp.call("gds_firmware_scpi", {"command": ":CHAN2:DISP OFF"})
        time.sleep(0.6)
        mcp.call("capture_3d_viewport", {"path": str(shot_ch2_off)})
        st_off = json.loads(daemon_cmd(fw_port, "STATUS"))

        mcp.call("gds_firmware_scpi", {"command": ":CHAN2:DISP ON"})
        time.sleep(0.5)
        report["screenshots"] = {
            "ch1_ch2_on": {"path": str(shot_both), "exists": shot_both.is_file(), "ch_disp_mask": st_on.get("ch_disp_mask"), "led": st_on.get("led")},
            "ch2_off_live_signal": {"path": str(shot_ch2_off), "exists": shot_ch2_off.is_file(), "ch_disp_mask": st_off.get("ch_disp_mask"), "led": st_off.get("led")},
        }

        # 4. Steady-state zero-copy Win32 shared-memory LCD FPS over 5.0 s
        _, st0 = mcp.call("gds_firmware_status")
        f0 = int(st0.get("frames_received", 0))
        t_fps0 = time.monotonic()
        time.sleep(5.0)
        t_fps1 = time.monotonic()
        _, st1 = mcp.call("gds_firmware_status")
        f1 = int(st1.get("frames_received", 0))
        dt_fps = max(0.001, t_fps1 - t_fps0)
        measured_lcd_fps = (f1 - f0) / dt_fps
        report["steady_state_lcd_fps"] = {
            "window_s": round(dt_fps, 3),
            "frames_delta": f1 - f0,
            "measured_fps": round(measured_lcd_fps, 2),
            "reported_fps": round(float(st1.get("fps", 0.0)), 2),
            "frame_transport": st1.get("frame_transport", ""),
        }
        print(f"[LCD SHM FPS] measured={measured_lcd_fps:.2f} FPS (reported={st1.get('fps', 0):.2f}, "
              f"delta={f1 - f0} frames / {dt_fps:.2f}s, transport={st1.get('frame_transport')})")

        # 5. Latency measurements (buttons, knobs, fast SCPI queries, :TIM:SCAL)
        btn_ms: list[float] = []
        for ctl in ("GDS_BTN_MEASURE", "GDS_BTN_MENU_OFF", "GDS_BTN_CH2", "GDS_BTN_CH2", "GDS_BTN_DISPLAY", "GDS_BTN_MENU_OFF"):
            ts = time.perf_counter()
            mcp.call("gds_firmware_button", {"control": ctl})
            btn_ms.append(round((time.perf_counter() - ts) * 1000.0, 2))
            time.sleep(0.15)

        knob_ms: list[float] = []
        for ctl, delta in (("GDS_KNOB_CH1_VDIV", 1), ("GDS_KNOB_CH1_VDIV", -1), ("GDS_KNOB_HPOS", 2), ("GDS_KNOB_HPOS", 0)):
            ts = time.perf_counter()
            mcp.call("activate_3d_control", {"control_id": ctl, "delta_steps": delta})
            knob_ms.append(round((time.perf_counter() - ts) * 1000.0, 2))
            time.sleep(0.20)
        time.sleep(0.8)  # let async knob SYNC settle before standalone SCPI query timing

        scpi_ms: list[float] = []
        for q in ("*IDN?", ":MEAS:PK2PK?", ":MEAS:FREQ?", ":TIM:SCAL?", ":CHAN1:SCAL?", ":CHAN2:DISP?"):
            ts = time.perf_counter()
            mcp.call("gds_firmware_scpi", {"command": q})
            scpi_ms.append(round((time.perf_counter() - ts) * 1000.0, 2))

        tim_ms: dict[str, float] = {}
        for tb in ("5E-4", "1E-3", "2E-3", "5E-3", "1E-4", "5E-5"):
            ts = time.perf_counter()
            mcp.call("gds_firmware_scpi", {"command": f":TIM:SCAL {tb}"})
            tim_ms[tb] = round((time.perf_counter() - ts) * 1000.0, 2)

        def _stats(vals: list[float]) -> dict[str, float]:
            return {
                "samples": len(vals),
                "min_ms": round(min(vals), 2),
                "avg_ms": round(statistics.mean(vals), 2),
                "max_ms": round(max(vals), 2),
            }

        report["latencies_ms"] = {
            "buttons": {**_stats(btn_ms), "values": btn_ms},
            "knobs": {**_stats(knob_ms), "values": knob_ms},
            "scpi_queries": {**_stats(scpi_ms), "values": scpi_ms},
            "tim_scal": {**_stats(list(tim_ms.values())), "per_scale": tim_ms},
        }
        print(f"[LATENCIES] btn_avg={report['latencies_ms']['buttons']['avg_ms']}ms | "
              f"knob_avg={report['latencies_ms']['knobs']['avg_ms']}ms | "
              f"scpi_avg={report['latencies_ms']['scpi_queries']['avg_ms']}ms | "
              f"tim_scal_avg={report['latencies_ms']['tim_scal']['avg_ms']}ms (max={report['latencies_ms']['tim_scal']['max_ms']}ms)")

        # 6. Continuous 60-second multi-instrument endurance loop (GDS + GDM + GPE + Hantek)
        mcp.call("gds_firmware_scpi", {"command": ":TIM:SCAL 5E-4"})
        mcp.call("gds_firmware_scpi", {"command": ":CHAN2:DISP ON"})
        end_samples: list[dict[str, Any]] = []
        t_end0 = time.monotonic()
        next_sample = t_end0
        step_idx = 0
        errors_count = 0
        waves_cycle = [
            ("sine", 1000.0, 4.0, 5.0, "DCV"),
            ("square", 1500.0, 3.2, 9.0, "ACV"),
            ("triangle", 500.0, 3.0, 12.0, "DCV"),
            ("sine", 2000.0, 2.5, 5.0, "ACV"),
        ]
        m0_lab = query_pid_metrics(lab_proc.pid) or {}
        m0_dae = query_pid_metrics(fw_proc.pid) or {}
        m0_qem = query_pid_metrics(qemu_pid) if qemu_pid else {}
        _, fst_start = mcp.call("gds_firmware_status")
        frames_start = int(fst_start.get("frames_received", 0))

        while (time.monotonic() - t_end0) < args.duration:
            w, freq, vpp, psu_v, dmm_m = waves_cycle[step_idx % len(waves_cycle)]
            try:
                mcp.call("set_gen", {"on": True, "wave": w, "freq": freq, "vpp": vpp, "offset": 0.0, "duty": 0.5, "load50": False})
                mcp.call("set_psu", {"on": True, "voltage": psu_v, "ilimit": 0.5})
                mcp.call("set_dmm_mode", {"mode": dmm_m})
                if step_idx % 3 == 0:
                    mcp.call("gds_firmware_scpi", {"command": ":MEAS:PK2PK?"})
                if step_idx % 6 == 2:
                    mcp.call("gds_firmware_scpi", {"command": ":CHAN2:DISP OFF"})
                elif step_idx % 6 == 3:
                    mcp.call("gds_firmware_scpi", {"command": ":CHAN2:DISP ON"})
            except Exception:
                errors_count += 1
            step_idx += 1

            now = time.monotonic()
            if now >= next_sample:
                _, fst_now = mcp.call("gds_firmware_status")
                end_samples.append({
                    "t_s": round(now - t_end0, 1),
                    "connected": bool(fst_now.get("connected")),
                    "vm_ready": bool(fst_now.get("vm_ready")),
                    "transport": fst_now.get("frame_transport", ""),
                    "lcd_fps": round(float(fst_now.get("fps", 0.0)), 2),
                    "frames_received": int(fst_now.get("frames_received", 0)),
                    "lab_3d": query_pid_metrics(lab_proc.pid),
                    "daemon": query_pid_metrics(fw_proc.pid),
                    "qemu": query_pid_metrics(qemu_pid) if qemu_pid else None,
                })
                next_sample += 5.0
            time.sleep(0.75)

        elapsed_end = round(time.monotonic() - t_end0, 2)
        m1_lab = query_pid_metrics(lab_proc.pid) or {}
        m1_dae = query_pid_metrics(fw_proc.pid) or {}
        m1_qem = query_pid_metrics(qemu_pid) if qemu_pid else {}
        _, fst_end = mcp.call("gds_firmware_status")
        frames_end = int(fst_end.get("frames_received", 0))

        def _cpu_pct(m0: dict, m1: dict, dt: float) -> float:
            if not m0 or not m1 or dt <= 0:
                return 0.0
            return round(((m1.get("cpu_time_s", 0.0) - m0.get("cpu_time_s", 0.0)) / dt) * 100.0, 2)

        def _ram_delta(m0: dict, m1: dict) -> float:
            if not m0 or not m1:
                return 0.0
            return round(m1.get("working_set_mb", 0.0) - m0.get("working_set_mb", 0.0), 2)

        all_connected = all(s["connected"] and s["vm_ready"] for s in end_samples)
        report["endurance"] = {
            "duration_s": elapsed_end,
            "iterations": step_idx,
            "errors": errors_count,
            "all_connected": all_connected,
            "frames_delivered": frames_end - frames_start,
            "avg_lcd_fps_under_load": round((frames_end - frames_start) / max(0.001, elapsed_end), 2),
            "process_summary": {
                "lab_3d_exe": {
                    "ws_start_mb": m0_lab.get("working_set_mb"), "ws_end_mb": m1_lab.get("working_set_mb"),
                    "ws_delta_mb": _ram_delta(m0_lab, m1_lab), "cpu_core_pct": _cpu_pct(m0_lab, m1_lab, elapsed_end),
                },
                "gds_bridge_daemon_exe": {
                    "ws_start_mb": m0_dae.get("working_set_mb"), "ws_end_mb": m1_dae.get("working_set_mb"),
                    "ws_delta_mb": _ram_delta(m0_dae, m1_dae), "cpu_core_pct": _cpu_pct(m0_dae, m1_dae, elapsed_end),
                },
                "qemu_system_arm_exe": {
                    "ws_start_mb": m0_qem.get("working_set_mb"), "ws_end_mb": m1_qem.get("working_set_mb"),
                    "ws_delta_mb": _ram_delta(m0_qem, m1_qem), "cpu_core_pct": _cpu_pct(m0_qem, m1_qem, elapsed_end),
                },
            },
            "samples": end_samples,
        }
        print(f"[ENDURANCE {elapsed_end:.1f}s] iters={step_idx} errs={errors_count} frames={frames_end - frames_start} "
              f"load_lcd_fps={report['endurance']['avg_lcd_fps_under_load']} "
              f"RAM(lab={m1_lab.get('working_set_mb')}MB, dae={m1_dae.get('working_set_mb')}MB, qemu={m1_qem.get('working_set_mb')}MB)")

        # Clean remote stop via MCP
        mcp.call("gds_firmware_stop", {"stop_remote": True})
    finally:
        try:
            daemon_cmd(fw_port, "QUIT", timeout=2.0)
        except Exception:
            pass
        for p in (lab_proc, fw_proc):
            if p is not None and p.poll() is None:
                p.terminate()
                try:
                    p.wait(timeout=6)
                except subprocess.TimeoutExpired:
                    p.kill()

    time.sleep(0.8)
    post_qemu_pids = sorted(set(find_pids_by_name("qemu-system-arm.exe")) - pre_qemu_pids)
    post_daemon_pids = sorted(set(find_pids_by_name("gds_bridge_daemon.exe")) - pre_daemon_pids)
    report["shutdown"] = {
        "orphan_qemu_pids": post_qemu_pids,
        "orphan_daemon_pids": post_daemon_pids,
        "clean_zero_orphans": (len(post_qemu_pids) == 0 and len(post_daemon_pids) == 0),
    }

    report["passed"] = (
        report["steady_state_lcd_fps"].get("frame_transport") == "win32-shm"
        and report["steady_state_lcd_fps"].get("measured_fps", 0.0) >= 30.0
        and report["latencies_ms"].get("tim_scal", {}).get("avg_ms", 9999.0) < 2000.0
        and report["latencies_ms"].get("tim_scal", {}).get("max_ms", 9999.0) < 4500.0
        and report["endurance"].get("errors", 1) == 0
        and report["endurance"].get("all_connected", False)
        and report["shutdown"].get("clean_zero_orphans", False)
        and report["screenshots"].get("ch1_ch2_on", {}).get("ch_disp_mask", 0) == 3
        and report["screenshots"].get("ch2_off_live_signal", {}).get("ch_disp_mask", -1) == 1
    )

    args.out.write_text(json.dumps(report, indent=2, ensure_ascii=False), encoding="utf-8")
    print(f"BENCHMARK_REPORT: {args.out} | passed={report['passed']} | orphans={post_qemu_pids + post_daemon_pids}")
    return 0 if report["passed"] else 1


if __name__ == "__main__":
    raise SystemExit(main())
