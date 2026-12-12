#!/usr/bin/env python3
"""Captura el paquete completo de auditoría visual (11 vistas 3D/2D) y benchmarks GPU (1080p/1440p/4K)."""
from __future__ import annotations

import json
import socket
import subprocess
import sys
import tempfile
import time
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
LAB_3D = ROOT / "build" / "lab_3d.exe"
LAB_GUI = ROOT / "build" / "lab_gui.exe"
OUT_DIR = ROOT / "evidencias" / "auditoria_final"
BENCH_DIR = ROOT / "evidencias" / "benchmarks"


def free_port() -> int:
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def rpc_tool(url: str, name: str, args: dict | None = None) -> dict:
    payload = {"jsonrpc": "2.0", "id": 1, "method": "tools/call", "params": {"name": name, "arguments": args or {}}}
    req = urllib.request.Request(url, data=json.dumps(payload).encode("utf-8"), method="POST",
                                 headers={"Content-Type": "application/json"})
    opener = urllib.request.build_opener(urllib.request.ProxyHandler({}))
    with opener.open(req, timeout=25.0) as resp:
        data = json.loads(resp.read().decode("utf-8"))
    return json.loads(data["result"]["content"][0]["text"])


def run_benchmarks() -> dict:
    BENCH_DIR.mkdir(parents=True, exist_ok=True)
    summary = {}
    for label, res in (("1080p", "1920x1080"), ("1440p", "2560x1440"), ("4k", "3840x2160")):
        out_json = BENCH_DIR / f"bench_final_{label}.json"
        cp = subprocess.run(
            [str(LAB_3D), "--benchmark", res, "--frames", "90", "--bench-out", str(out_json)],
            capture_output=True, text=True, timeout=90
        )
        if cp.returncode != 0 or not out_json.exists():
            raise RuntimeError(f"Benchmark {label} fallo ({cp.returncode}): {cp.stderr or cp.stdout}")
        data = json.loads(out_json.read_text(encoding="utf-8"))
        summary[label] = data
        print(f"BENCH {label}: avg_fps={data.get('avg_fps')} p99_ms={data.get('p99_ms')} low1_fps={data.get('one_pct_low_fps')} ram_mb={data.get('ram_mb')} vram_mb={data.get('vram_mb')}")
    return summary


def capture_views() -> list[str]:
    OUT_DIR.mkdir(parents=True, exist_ok=True)
    saved: list[str] = []

    # 1. lab_gui.exe (D2 refactored canonical 2D desktop)
    gui_png = OUT_DIR / "11_lab_gui_2d_unified.png"
    cp_gui = subprocess.run([str(LAB_GUI), "--lab", "lab10_bridge_rectifier", "--shot", str(gui_png)],
                            capture_output=True, text=True, timeout=30)
    if cp_gui.returncode != 0 or not gui_png.exists():
        raise RuntimeError(f"lab_gui --shot fallo ({cp_gui.returncode}): {cp_gui.stderr}")
    saved.append(str(gui_png))
    print(f"SHOT OK: {gui_png} ({gui_png.stat().st_size} B)")

    # 2. 10 views from live lab_3d.exe
    port = free_port()
    mcp_url = f"http://127.0.0.1:{port}/mcp"
    health_url = f"http://127.0.0.1:{port}/health"

    with tempfile.TemporaryDirectory() as td:
        ai_cfg = Path(td) / "ai_audit.json"
        gui = subprocess.Popen(
            [str(LAB_3D), "--control-port", str(port), "--ai-memory-vault", "--ai-config", str(ai_cfg),
             "--clean", "--size", "1500x920"],
            stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True
        )
        try:
            deadline = time.monotonic() + 25.0
            while time.monotonic() < deadline:
                if gui.poll() is not None:
                    raise RuntimeError(f"lab_3d termino ({gui.returncode}): {gui.stderr.read()}")
                try:
                    opener = urllib.request.build_opener(urllib.request.ProxyHandler({}))
                    with opener.open(health_url, timeout=1.5) as r:
                        if json.loads(r.read().decode("utf-8")).get("status") == "ok":
                            break
                except Exception:
                    time.sleep(0.25)
            time.sleep(0.5)

            shots = [
                ("01_mesa_completa.png", None, 0, "Mesa",
                 {"drawer_open": False, "labs_panel_open": False, "schematic_panel_open": False, "arduino_panel_open": False, "ai_panel_open": False}),
                ("02_gds1202b_closeup.png", None, 0, "GDS-1202B",
                 {"drawer_open": False, "labs_panel_open": False}),
                ("03_gdm8341_closeup.png", None, 0, "GDM-8341",
                 {"drawer_open": False}),
                ("04_gpe2323_closeup.png", None, 0, "GPE-2323",
                 {"drawer_open": False}),
                ("05_hantek_closeup.png", None, 5, "Hantek",
                 {"drawer_open": False}),
                ("06_lab7b_xy_diode.png", "lab7_xy_diode", None, "GDS-1202B",
                 {"labs_panel_open": True, "drawer_open": False}),
                ("07_lab10_bridge_rectifier.png", "lab10_bridge_rectifier", None, "GDS-1202B",
                 {"labs_panel_open": True, "drawer_open": False}),
                ("08_proyecto1_lm3914.png", "proyecto1_lm3914", None, "Protoboard",
                 {"labs_panel_open": True, "drawer_open": False}),
                ("09_schematic_2d_kicad.png", "lab10_bridge_rectifier", None, "Protoboard",
                 {"labs_panel_open": False, "schematic_panel_open": True, "drawer_open": False, "selected_comp_id": "D1"}),
                ("10_arduino_uno_panel.png", None, 0, "Mesa",
                 {"schematic_panel_open": False, "arduino_panel_open": True, "drawer_open": True}),
            ]

            for fname, lab_id, preset_id, cam_view, ui_cfg in shots:
                if lab_id is not None:
                    rpc_tool(mcp_url, "load_tec_lab", {"lab_id": lab_id})
                elif preset_id is not None:
                    rpc_tool(mcp_url, "set_preset", {"preset_id": preset_id})
                if fname == "10_arduino_uno_panel.png":
                    rpc_tool(mcp_url, "arduino_select_sketch", {"sketch_id": "hcsr04_servo_radar"})
                    rpc_tool(mcp_url, "arduino_set_sensors", {"distance_cm": 18.0, "ambient_temp_c": 32.0, "light_lux": 640.0})
                    rpc_tool(mcp_url, "arduino_step", {"dt_sec": 0.25})
                rpc_tool(mcp_url, "set_camera_view", {"view": cam_view})
                rpc_tool(mcp_url, "set_ui_config", ui_cfg)
                time.sleep(0.45)
                out_p = OUT_DIR / fname
                cap = rpc_tool(mcp_url, "capture_3d_viewport", {"path": str(out_p)})
                if not cap.get("saved") or not out_p.exists():
                    raise RuntimeError(f"Fallo captura {fname}: {cap}")
                saved.append(str(out_p))
                print(f"SHOT OK: {out_p} ({out_p.stat().st_size} B)")
        finally:
            if gui.poll() is None:
                gui.terminate()
                try:
                    gui.wait(timeout=5)
                except Exception:
                    gui.kill()
    return saved


def main() -> int:
    shots = capture_views()
    benches = run_benchmarks()
    report = OUT_DIR / "final_audit_summary.json"
    report.write_text(json.dumps({"shots": shots, "benchmarks": benches}, indent=2), encoding="utf-8")
    print(f"FINAL_AUDIT_OK: {len(shots)} shots, {len(benches)} benchmarks -> {report}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
