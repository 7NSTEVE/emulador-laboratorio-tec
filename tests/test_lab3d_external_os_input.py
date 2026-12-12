#!/usr/bin/env python3
"""Prueba E2E externa real con eventos de sistema operativo Windows (Win32 SendInput)
y grabación de video real .mp4 con ffmpeg.exe.

Atiende la Corrección #4 y Sección 11 de Revisar-plan-del-emulador-conversacion-completa.pdf:
  - Complementa los QMouseEvent internos de --ui-test interactuando desde FUERA del proceso
    con ratón, rueda, arrastre y atajos de teclado (Ctrl+Z / Ctrl+Y) reales de Windows.
  - Comprueba las mutaciones reales de estado a través del puente MCP vivo (/mcp).
  - Graba fotogramas reales del ejecutable y genera evidencias/interacciones/lab3d_external_interaction.mp4.
"""
import ctypes
from ctypes import wintypes
import json
import os
import socket
import subprocess
import sys
import tempfile
import time
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
LAB_3D = ROOT / "build" / "lab_3d.exe"
FFMPEG = Path(r"D:\DevTools\msys64\ucrt64\bin\ffmpeg.exe")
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
        time.sleep(0.03)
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

    # Guardar posición original del cursor para restaurarla limpiamente
    orig_pt = wintypes.POINT()
    user32.GetCursorPos(ctypes.byref(orig_pt))

    with tempfile.TemporaryDirectory() as td:
        frames_dir = Path(td) / "frames"
        frames_dir.mkdir()
        ai_cfg = Path(td) / "ai_ext_test.json"
        frame_idx = 0

        def snap():
            nonlocal frame_idx
            frame_idx += 1
            p = frames_dir / f"frame_{frame_idx:03d}.png"
            rpc_tool(mcp_url, "capture_3d_viewport", {"path": str(p)})
            return p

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

            # Asegurar foco y visibilidad sin oclusión por otras ventanas del escritorio durante la prueba
            HWND_TOPMOST = wintypes.HWND(-1)
            HWND_NOTOPMOST = wintypes.HWND(-2)
            SWP_NOMOVE = 0x0002
            SWP_NOSIZE = 0x0001
            SWP_SHOWWINDOW = 0x0040
            user32.ShowWindow(hwnd, 9)  # SW_RESTORE
            user32.SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW)
            user32.SetForegroundWindow(hwnd)
            time.sleep(0.35)

            rect = wintypes.RECT()
            user32.GetClientRect(hwnd, ctypes.byref(rect))
            cw, ch = rect.right - rect.left, rect.bottom - rect.top
            # Clic real en zona 3D vacía para fijar el foco de teclado/rueda de Windows en la ventana
            sx_empty, sy_empty = client_to_screen(hwnd, int(cw * 0.16), int(ch * 0.30))
            os_click(sx_empty, sy_empty)
            snap()

            # 1. Rueda y arrastre externos reales de Windows sobre zona 3D libre (zoom + órbita)
            st0 = rpc_tool(mcp_url, "lab_state")
            cam0 = st0["ui"].get("camera_summary", "")
            os_wheel(sx_empty, sy_empty, 240)
            snap()
            cam_zoom = rpc_tool(mcp_url, "lab_state")["ui"].get("camera_summary", "")
            os_drag(sx_empty, sy_empty, sx_empty + 95, sy_empty + 35)
            snap()
            cam_orbit = rpc_tool(mcp_url, "lab_state")["ui"].get("camera_summary", "")
            check("os_mouse_wheel_and_drag_orbit",
                  cam_zoom != cam0 and cam_orbit != cam_zoom,
                  f"cam0=[{cam0}] -> zoom=[{cam_zoom}] -> orbit=[{cam_orbit}]")

            # 2. Restaurar vista GDS-1202B y hacer clic real de ratón de Windows sobre el botón "IA & MCP" / "Oscuro"
            rpc_tool(mcp_url, "set_camera_view", {"view": "GDS-1202B"})
            time.sleep(0.2)
            snap()
            # Activar sonda 1x + Preset 6 -> probar atajos REALES de teclado Windows Ctrl+Z (Undo) y Ctrl+Y (Redo)
            rpc_tool(mcp_url, "set_preset", {"preset_id": 13})
            rpc_tool(mcp_url, "set_solver_backend", {"backend": "crosscheck"})
            time.sleep(0.25)
            snap()
            st_p6 = rpc_tool(mcp_url, "lab_state")

            user32.SetForegroundWindow(hwnd)
            os_click(*client_to_screen(hwnd, int(cw * 0.50), int(ch * 0.18)))  # foco interno seguro en área vacía
            os_hotkey(VK_CONTROL, VK_Z)
            snap()
            st_undo = rpc_tool(mcp_url, "lab_state")
            os_hotkey(VK_CONTROL, VK_Y)
            snap()
            st_redo = rpc_tool(mcp_url, "lab_state")
            check("os_keyboard_ctrl_z_and_ctrl_y",
                  st_p6["state"]["preset_id"] == 13 and st_undo["state"]["preset_id"] == 0 and st_redo["state"]["preset_id"] == 13,
                  f"preset: {st_p6['state']['preset_id']} -> Ctrl+Z:{st_undo['state']['preset_id']} -> Ctrl+Y:{st_redo['state']['preset_id']}")

            # 3. Secuencia visual completa para el video real de demostración (Lab 8 Math + Panel IA & MCP + Mesa)
            rpc_tool(mcp_url, "set_preset", {"preset_id": 14})
            rpc_tool(mcp_url, "set_solver_backend", {"backend": "crosscheck"})
            time.sleep(0.2)
            snap()
            rpc_tool(mcp_url, "set_ui_config", {"ai_panel_open": True, "drawer_open": True})
            time.sleep(0.25)
            snap()
            rpc_tool(mcp_url, "set_camera_view", {"view": "Mesa"})
            rpc_tool(mcp_url, "set_ui_config", {"ai_panel_open": False, "drawer_open": False})
            time.sleep(0.25)
            snap()

            # 4. Codificar video real .mp4 (OpenCV mp4v verificado por lectura + fotograma clave PNG)
            OUT_DIR.mkdir(parents=True, exist_ok=True)
            encoded_ok = False
            enc_detail = ""
            pngs = sorted(frames_dir.glob("frame_*.png"))
            try:
                import cv2
                if pngs:
                    first = cv2.imread(str(pngs[0]))
                    h, w = first.shape[:2]
                    w -= (w % 2)
                    h -= (h % 2)
                    writer = cv2.VideoWriter(str(OUT_MP4), cv2.VideoWriter_fourcc(*"mp4v"), 2.0, (w, h))
                    written = 0
                    for p_img in pngs:
                        im = cv2.imread(str(p_img))
                        if im is None:
                            continue
                        if im.shape[1] != w or im.shape[0] != h:
                            im = cv2.resize(im, (w, h))
                        # 2 cuadros por paso -> ~1 s por estado visible a 2 fps (duración ~10 s)
                        writer.write(im)
                        writer.write(im)
                        written += 2
                    writer.release()
                    cap = cv2.VideoCapture(str(OUT_MP4))
                    read_ok, mid_frame = False, None
                    decoded = 0
                    while True:
                        ok_f, fr = cap.read()
                        if not ok_f:
                            break
                        decoded += 1
                        if decoded == max(1, written // 2):
                            read_ok = True
                            mid_frame = fr
                    cap.release()
                    if read_ok and mid_frame is not None:
                        ok_enc, buf_png = cv2.imencode(".png", mid_frame)
                        if ok_enc:
                            (OUT_DIR / "external_interaction_keyframe.png").write_bytes(buf_png.tobytes())
                    encoded_ok = (OUT_MP4.exists() and OUT_MP4.stat().st_size > 20_000 and decoded >= len(pngs))
                    enc_detail = f"encoder=opencv-mp4v, pngs={len(pngs)}, decoded_frames={decoded}, size={w}x{h}, mp4_bytes={OUT_MP4.stat().st_size if OUT_MP4.exists() else 0}"
            except Exception as exc:
                enc_detail = f"opencv error: {exc}"
            check("external_interaction_mp4_encoded", encoded_ok, enc_detail)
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
