#!/usr/bin/env python3
"""Prueba E2E externa real con eventos de sistema operativo Windows (Win32 SendInput)
sobre controles físicos 3D de TODOS los instrumentos + protoboard + teclado + video real 30 FPS.

Verifica desde FUERA del proceso mediante Win32 SendInput (ratón, rueda, arrastre, teclado):
  1. Órbita 3D y zoom con rueda del ratón sobre el viewport.
  2. GDS-1202B: clic OS en GDS_JACK_CH1 (conecta sonda 1x), rueda OS en GDS_KNOB_CH1_VDIV
     (cambia V/div) y clic OS en GDS_BTN_RUNSTOP (congela/reanuda traza).
  3. GDM-8341: clic OS en GDM_BTN_ACV y GDM_BTN_DCV (cambia modo real del multímetro).
  4. GPE-2323: clic OS en GPE_BTN_OUTPUT (conmuta salida) y rueda OS en GPE_KNOB_CH1_V (cambia voltaje).
  5. Hantek HDG3000B: clic OS en HAN_BTN_OUT1 (conmuta salida CH1 del generador).
  6. Protoboard: 2 clics OS directos sobre hoyos proyectados (H:4:18 -> H:4:25) con herramienta cable
     creando un cable físico real en el circuito.
  7. Teclado OS: atajos reales Ctrl+Z (Deshacer) y Ctrl+Y (Rehacer).
  8. Video real a 30.0 FPS (>= 180 cuadros, >= 6 s) mostrando las interacciones, Lab 7B XY,
     Lab 10 Puente Rectificador, Proyecto 1 LM3914, Esquemático 2D y Arduino Uno, validado con cv2.VideoCapture.
"""
import ctypes
from ctypes import wintypes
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
OUT_DIR = ROOT / "evidencias" / "interacciones"
OUT_MP4 = OUT_DIR / "lab3d_external_interaction.mp4"
OUT_REPORT = OUT_DIR / "external_os_input_report.json"

user32 = ctypes.windll.user32

INPUT_MOUSE = 0
INPUT_KEYBOARD = 1
MOUSEEVENTF_LEFTDOWN = 0x0002
MOUSEEVENTF_LEFTUP = 0x0004
MOUSEEVENTF_WHEEL = 0x0800
KEYEVENTF_KEYUP = 0x0002
VK_CONTROL = 0x11
VK_Z = 0x5A
VK_Y = 0x59


class MOUSEINPUT(ctypes.Structure):
    _fields_ = [("dx", wintypes.LONG), ("dy", wintypes.LONG), ("mouseData", wintypes.DWORD),
                ("dwFlags", wintypes.DWORD), ("time", wintypes.DWORD), ("dwExtraInfo", ctypes.POINTER(ctypes.c_ulong))]


class KEYBDINPUT(ctypes.Structure):
    _fields_ = [("wVk", wintypes.WORD), ("wScan", wintypes.WORD), ("dwFlags", wintypes.DWORD),
                ("time", wintypes.DWORD), ("dwExtraInfo", ctypes.POINTER(ctypes.c_ulong))]


class _INPUT_UNION(ctypes.Union):
    _fields_ = [("mi", MOUSEINPUT), ("ki", KEYBDINPUT)]


class INPUT(ctypes.Structure):
    _fields_ = [("type", wintypes.DWORD), ("u", _INPUT_UNION)]


def free_port() -> int:
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def find_hwnd_for_pid(pid: int) -> int:
    found = []
    EnumWindowsProc = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)

    def cb(hwnd, _lp):
        if not user32.IsWindowVisible(hwnd):
            return True
        wpid = wintypes.DWORD()
        user32.GetWindowThreadProcessId(hwnd, ctypes.byref(wpid))
        if wpid.value == pid:
            r = wintypes.RECT()
            user32.GetClientRect(hwnd, ctypes.byref(r))
            if (r.right - r.left) >= 400 and (r.bottom - r.top) >= 300:
                found.append(hwnd)
        return True

    user32.EnumWindows(EnumWindowsProc(cb), 0)
    return found[0] if found else 0


def client_to_screen(hwnd: int, cx: int, cy: int) -> tuple[int, int]:
    pt = wintypes.POINT(cx, cy)
    user32.ClientToScreen(hwnd, ctypes.byref(pt))
    return pt.x, pt.y


def os_click(sx: int, sy: int) -> None:
    user32.SetCursorPos(sx, sy)
    time.sleep(0.06)
    arr = (INPUT * 2)()
    arr[0].type = INPUT_MOUSE
    arr[0].u.mi.dwFlags = MOUSEEVENTF_LEFTDOWN
    arr[1].type = INPUT_MOUSE
    arr[1].u.mi.dwFlags = MOUSEEVENTF_LEFTUP
    user32.SendInput(2, arr, ctypes.sizeof(INPUT))
    time.sleep(0.18)


def os_wheel(sx: int, sy: int, delta: int) -> None:
    user32.SetCursorPos(sx, sy)
    time.sleep(0.05)
    inp = INPUT()
    inp.type = INPUT_MOUSE
    inp.u.mi.dwFlags = MOUSEEVENTF_WHEEL
    inp.u.mi.mouseData = ctypes.c_uint32(delta).value
    user32.SendInput(1, ctypes.byref(inp), ctypes.sizeof(INPUT))
    time.sleep(0.18)


def os_drag(x0: int, y0: int, x1: int, y1: int, steps: int = 8) -> None:
    user32.SetCursorPos(x0, y0)
    time.sleep(0.05)
    dn = INPUT()
    dn.type = INPUT_MOUSE
    dn.u.mi.dwFlags = MOUSEEVENTF_LEFTDOWN
    user32.SendInput(1, ctypes.byref(dn), ctypes.sizeof(INPUT))
    for i in range(1, steps + 1):
        nx = int(x0 + (x1 - x0) * i / steps)
        ny = int(y0 + (y1 - y0) * i / steps)
        user32.SetCursorPos(nx, ny)
        time.sleep(0.025)
    up = INPUT()
    up.type = INPUT_MOUSE
    up.u.mi.dwFlags = MOUSEEVENTF_LEFTUP
    user32.SendInput(1, ctypes.byref(up), ctypes.sizeof(INPUT))
    time.sleep(0.18)


def os_hotkey(vk_mod: int, vk_key: int) -> None:
    arr = (INPUT * 4)()
    for i, (vk, fl) in enumerate([(vk_mod, 0), (vk_key, 0), (vk_key, KEYEVENTF_KEYUP), (vk_mod, KEYEVENTF_KEYUP)]):
        arr[i].type = INPUT_KEYBOARD
        arr[i].u.ki.wVk = vk
        arr[i].u.ki.dwFlags = fl
    user32.SendInput(4, arr, ctypes.sizeof(INPUT))
    time.sleep(0.22)


def rpc_tool(url: str, name: str, args: dict | None = None) -> dict:
    payload = {"jsonrpc": "2.0", "id": 1, "method": "tools/call", "params": {"name": name, "arguments": args or {}}}
    req = urllib.request.Request(url, data=json.dumps(payload).encode("utf-8"), method="POST",
                                 headers={"Content-Type": "application/json"})
    opener = urllib.request.build_opener(urllib.request.ProxyHandler({}))
    with opener.open(req, timeout=20.0) as resp:
        data = json.loads(resp.read().decode("utf-8"))
    return json.loads(data["result"]["content"][0]["text"])


def main() -> int:
    if not LAB_3D.exists():
        print(f"FAIL: Falta {LAB_3D}")
        return 1

    fails = 0
    checks = []

    def check(name: str, cond: bool, detail: str):
        nonlocal fails
        print(("OK  : " if cond else "FAIL: ") + f"{name} -> {detail}")
        checks.append({"name": name, "pass": bool(cond), "detail": detail})
        if not cond:
            fails += 1

    port = free_port()
    mcp_url = f"http://127.0.0.1:{port}/mcp"
    health_url = f"http://127.0.0.1:{port}/health"

    orig_pt = wintypes.POINT()
    user32.GetCursorPos(ctypes.byref(orig_pt))

    with tempfile.TemporaryDirectory() as td:
        frames_dir = Path(td) / "frames"
        frames_dir.mkdir()
        ai_cfg = Path(td) / "ai_ext_test.json"
        frame_paths: list[Path] = []

        def snap():
            idx = len(frame_paths) + 1
            p = frames_dir / f"frame_{idx:03d}.png"
            rpc_tool(mcp_url, "capture_3d_viewport", {"path": str(p)})
            frame_paths.append(p)
            return p

        def click_3d_control(hwnd: int, ctrl_id: str) -> bool:
            pos = rpc_tool(mcp_url, "get_control_viewport_pos", {"control_id": ctrl_id})
            if not pos.get("found"):
                return False
            sx, sy = client_to_screen(hwnd, int(round(pos["x"])), int(round(pos["y"])))
            os_click(sx, sy)
            return True

        def wheel_3d_control(hwnd: int, ctrl_id: str, delta: int) -> bool:
            pos = rpc_tool(mcp_url, "get_control_viewport_pos", {"control_id": ctrl_id})
            if not pos.get("found"):
                return False
            sx, sy = client_to_screen(hwnd, int(round(pos["x"])), int(round(pos["y"])))
            os_wheel(sx, sy, delta)
            return True

        def click_3d_endpoint(hwnd: int, ep: str) -> bool:
            pos = rpc_tool(mcp_url, "get_control_viewport_pos", {"endpoint": ep})
            if not pos.get("found"):
                return False
            sx, sy = client_to_screen(hwnd, int(round(pos["x"])), int(round(pos["y"])))
            os_click(sx, sy)
            return True

        gui = subprocess.Popen(
            [str(LAB_3D), "--control-port", str(port), "--ai-memory-vault", "--ai-config", str(ai_cfg),
             "--camera", "GDS-1202B", "--clean", "--size", "1280x800"],
            stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True
        )
        try:
            deadline = time.monotonic() + 25.0
            hwnd = 0
            while time.monotonic() < deadline:
                if gui.poll() is not None:
                    raise RuntimeError(f"lab_3d salio ({gui.returncode})")
                try:
                    opener = urllib.request.build_opener(urllib.request.ProxyHandler({}))
                    with opener.open(health_url, timeout=1.5) as r:
                        if json.loads(r.read().decode("utf-8")).get("status") == "ok":
                            hwnd = find_hwnd_for_pid(gui.pid)
                            if hwnd:
                                break
                except Exception:
                    pass
                time.sleep(0.25)

            check("external_window_found", hwnd != 0, f"pid={gui.pid} hwnd={hwnd}")
            if not hwnd:
                return 1

            HWND_TOPMOST = wintypes.HWND(-1)
            SWP_NOMOVE = 0x0002
            SWP_NOSIZE = 0x0001
            SWP_SHOWWINDOW = 0x0040
            user32.ShowWindow(hwnd, 9)
            user32.SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW)
            user32.SetForegroundWindow(hwnd)
            time.sleep(0.40)

            rect = wintypes.RECT()
            user32.GetClientRect(hwnd, ctypes.byref(rect))
            cw, ch = rect.right - rect.left, rect.bottom - rect.top
            sx_empty, sy_empty = client_to_screen(hwnd, int(cw * 0.14), int(ch * 0.25))
            os_click(sx_empty, sy_empty)
            snap()

            # 1. Rueda y arrastre externos reales de Windows sobre zona 3D libre (zoom + órbita)
            cam0 = rpc_tool(mcp_url, "lab_state")["ui"].get("camera_summary", "")
            os_wheel(sx_empty, sy_empty, 240)
            snap()
            cam_zoom = rpc_tool(mcp_url, "lab_state")["ui"].get("camera_summary", "")
            os_drag(sx_empty, sy_empty, sx_empty + 85, sy_empty + 30)
            snap()
            cam_orbit = rpc_tool(mcp_url, "lab_state")["ui"].get("camera_summary", "")
            check("os_mouse_wheel_and_drag_orbit",
                  cam_zoom != cam0 and cam_orbit != cam_zoom,
                  f"cam0=[{cam0}] -> zoom=[{cam_zoom}] -> orbit=[{cam_orbit}]")

            # 2. GDS-1202B: clic OS en GDS_JACK_CH1 + rueda OS en GDS_KNOB_CH1_VDIV + clic OS en GDS_BTN_RUNSTOP
            rpc_tool(mcp_url, "set_camera_view", {"view": "GDS-1202B"})
            time.sleep(0.25)
            st_gds0 = rpc_tool(mcp_url, "lab_state")["state"]["scope"]
            ok_jack = click_3d_control(hwnd, "GDS_JACK_CH1")
            snap()
            ok_knob = wheel_3d_control(hwnd, "GDS_KNOB_CH1_VDIV", 120)
            snap()
            ok_run = click_3d_control(hwnd, "GDS_BTN_RUNSTOP")
            snap()
            st_gds1 = rpc_tool(mcp_url, "lab_state")["state"]["scope"]
            check("os_click_gds_jack_knob_runstop",
                  ok_jack and ok_knob and ok_run
                  and st_gds1["probe1"] != st_gds0["probe1"]
                  and abs(st_gds1["vdiv1"] - st_gds0["vdiv1"]) > 1e-6
                  and st_gds1["run"] != st_gds0["run"],
                  f"probe1:{st_gds0['probe1']}->{st_gds1['probe1']} vdiv1:{st_gds0['vdiv1']}->{st_gds1['vdiv1']} run:{st_gds0['run']}->{st_gds1['run']}")

            # 3. GDM-8341: clic OS directo en botón físico GDM_BTN_ACV y GDM_BTN_DCV
            rpc_tool(mcp_url, "set_camera_view", {"view": "GDM-8341"})
            time.sleep(0.25)
            ok_acv = click_3d_control(hwnd, "GDM_BTN_ACV")
            snap()
            m_acv = rpc_tool(mcp_url, "lab_state")["state"]["dmm"]["mode"]
            ok_dcv = click_3d_control(hwnd, "GDM_BTN_DCV")
            snap()
            m_dcv = rpc_tool(mcp_url, "lab_state")["state"]["dmm"]["mode"]
            check("os_click_gdm8341_buttons",
                  ok_acv and ok_dcv and m_acv == "ACV" and m_dcv == "DCV",
                  f"GDM mode via OS clicks: {m_acv} -> {m_dcv}")

            # 4. GPE-2323: clic OS en GPE_BTN_OUTPUT + rueda OS en GPE_KNOB_CH1_V
            rpc_tool(mcp_url, "set_camera_view", {"view": "GPE-2323"})
            time.sleep(0.25)
            psu0 = rpc_tool(mcp_url, "lab_state")["state"]["psu"]
            ok_psu_btn = click_3d_control(hwnd, "GPE_BTN_OUTPUT")
            snap()
            psu1 = rpc_tool(mcp_url, "lab_state")["state"]["psu"]
            ok_psu_knob = wheel_3d_control(hwnd, "GPE_KNOB_CH1_V", 120)
            snap()
            psu2 = rpc_tool(mcp_url, "lab_state")["state"]["psu"]
            check("os_click_gpe2323_output_and_knob",
                  ok_psu_btn and ok_psu_knob
                  and psu1["on"] != psu0["on"]
                  and abs(psu2["voltage"] - psu0["voltage"]) > 0.1,
                  f"GPE on:{psu0['on']}->{psu1['on']} V:{psu0['voltage']}->{psu2['voltage']}")

            # 5. Hantek HDG3000B: clic OS en HAN_BTN_OUT1
            rpc_tool(mcp_url, "set_camera_view", {"view": "Hantek"})
            time.sleep(0.25)
            gen0 = rpc_tool(mcp_url, "lab_state")["state"]["gen"]["on"]
            ok_han = click_3d_control(hwnd, "HAN_BTN_OUT1")
            snap()
            gen1 = rpc_tool(mcp_url, "lab_state")["state"]["gen"]["on"]
            check("os_click_hantek_output1",
                  ok_han and gen1 != gen0,
                  f"Hantek CH1 on via OS click: {gen0} -> {gen1}")

            # 6. Protoboard: cablear un jumper real mediante 2 clics OS en hoyos proyectados + Ctrl+Z / Ctrl+Y
            rpc_tool(mcp_url, "set_camera_view", {"view": "Protoboard"})
            rpc_tool(mcp_url, "set_ui_config", {"active_tool": "wire"})
            time.sleep(0.25)
            w0 = len(rpc_tool(mcp_url, "lab_state")["state"]["wires"])
            ok_h1 = click_3d_endpoint(hwnd, "H:4:18")
            ok_h2 = click_3d_endpoint(hwnd, "H:4:25")
            snap()
            w1 = len(rpc_tool(mcp_url, "lab_state")["state"]["wires"])
            check("os_click_breadboard_wire",
                  ok_h1 and ok_h2 and w1 == w0 + 1,
                  f"Cables via 2 clics OS en protoboard: {w0} -> {w1}")

            # 7. Teclado OS real: Ctrl+Z deshace el cable y Ctrl+Y lo rehace
            user32.SetForegroundWindow(hwnd)
            os_hotkey(VK_CONTROL, VK_Z)
            snap()
            w_undo = len(rpc_tool(mcp_url, "lab_state")["state"]["wires"])
            os_hotkey(VK_CONTROL, VK_Y)
            snap()
            w_redo = len(rpc_tool(mcp_url, "lab_state")["state"]["wires"])
            check("os_keyboard_ctrl_z_and_ctrl_y",
                  w_undo == w0 and w_redo == w1,
                  f"wires: {w1} -> Ctrl+Z:{w_undo} -> Ctrl+Y:{w_redo}")

            # 8. Secuencia visual completa para video 30 FPS (Lab 7B XY, Lab 10 Puente, Proyecto 1, 2D Schematic, Arduino, Mesa)
            for view_name, ui_cfg, lab_id in [
                ("GDS-1202B", {"labs_panel_open": False, "schematic_panel_open": False, "arduino_panel_open": False, "drawer_open": False}, "lab7_xy_diode"),
                ("GDS-1202B", {"labs_panel_open": True, "drawer_open": False}, "lab10_bridge_rectifier"),
                ("Mesa", {"labs_panel_open": True, "drawer_open": False}, "proyecto1_lm3914"),
                ("Protoboard", {"schematic_panel_open": True, "labs_panel_open": False, "drawer_open": False}, None),
                ("Mesa", {"arduino_panel_open": True, "schematic_panel_open": False, "drawer_open": False}, None),
                ("Mesa", {"arduino_panel_open": False, "ai_panel_open": True, "drawer_open": True}, None),
                ("Mesa", {"ai_panel_open": False, "drawer_open": False}, None),
            ]:
                if lab_id:
                    rpc_tool(mcp_url, "load_tec_lab", {"lab_id": lab_id})
                rpc_tool(mcp_url, "set_camera_view", {"view": view_name})
                rpc_tool(mcp_url, "set_ui_config", ui_cfg)
                time.sleep(0.22)
                snap()

            # 9. Codificar video suave 30.0 FPS (>= 180 cuadros, ~8-10 s) con transiciones cross-fade reales
            OUT_DIR.mkdir(parents=True, exist_ok=True)
            encoded_ok = False
            enc_detail = ""
            try:
                import cv2
                import numpy as np
                imgs = []
                for p_img in frame_paths:
                    im = cv2.imdecode(np.fromfile(str(p_img), dtype=np.uint8), cv2.IMREAD_COLOR)
                    if im is not None:
                        imgs.append(im)
                if len(imgs) >= 2:
                    h, w = imgs[0].shape[:2]
                    w -= (w % 2)
                    h -= (h % 2)
                    imgs = [cv2.resize(im, (w, h)) if (im.shape[1] != w or im.shape[0] != h) else im for im in imgs]
                    fps = 30.0
                    writer = cv2.VideoWriter(str(OUT_MP4), cv2.VideoWriter_fourcc(*"mp4v"), fps, (w, h))
                    written = 0
                    hold_frames = 12   # 0.4 s por escena clave
                    fade_frames = 6    # 0.2 s de transición suave a 30 FPS
                    for idx, im in enumerate(imgs):
                        for _ in range(hold_frames):
                            writer.write(im)
                            written += 1
                        if idx + 1 < len(imgs):
                            nxt = imgs[idx + 1]
                            for f in range(1, fade_frames + 1):
                                alpha = f / float(fade_frames + 1)
                                blend = cv2.addWeighted(im, 1.0 - alpha, nxt, alpha, 0.0)
                                writer.write(blend)
                                written += 1
                    writer.release()

                    cap = cv2.VideoCapture(str(OUT_MP4))
                    cap_fps = cap.get(cv2.CAP_PROP_FPS)
                    decoded = 0
                    mid_frame = None
                    while True:
                        ok_f, fr = cap.read()
                        if not ok_f:
                            break
                        decoded += 1
                        if decoded == max(1, written // 2):
                            mid_frame = fr
                    cap.release()
                    if mid_frame is not None:
                        ok_enc, buf_png = cv2.imencode(".png", mid_frame)
                        if ok_enc:
                            (OUT_DIR / "external_interaction_keyframe.png").write_bytes(buf_png.tobytes())
                    dur_s = decoded / max(1.0, cap_fps)
                    encoded_ok = (OUT_MP4.exists() and OUT_MP4.stat().st_size > 100_000 and decoded >= 180 and cap_fps >= 29.0)
                    enc_detail = f"encoder=opencv-mp4v, fps={cap_fps:.1f}, duration_s={dur_s:.2f}, keyframes={len(imgs)}, decoded_frames={decoded}, size={w}x{h}, mp4_bytes={OUT_MP4.stat().st_size if OUT_MP4.exists() else 0}"
            except Exception as exc:
                enc_detail = f"opencv error: {exc}"
            check("external_interaction_mp4_30fps", encoded_ok, enc_detail)
        finally:
            if hwnd:
                try:
                    user32.SetWindowPos(hwnd, wintypes.HWND(-2), 0, 0, 0, 0, 0x0002 | 0x0001)
                except Exception:
                    pass
            user32.SetCursorPos(orig_pt.x, orig_pt.y)
            if gui.poll() is None:
                gui.terminate()
                try:
                    gui.wait(timeout=5)
                except Exception:
                    gui.kill()

    OUT_REPORT.write_text(json.dumps({
        "all_passed": fails == 0,
        "fails": fails,
        "video_path": str(OUT_MP4),
        "checks": checks
    }, indent=2), encoding="utf-8")

    if fails:
        print(f"EXTERNAL OS INPUT FALLO: {fails} fallo(s)")
        return 1
    print(f"EXTERNAL OS INPUT: {len(checks)}/{len(checks)} OK -> {OUT_MP4}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
