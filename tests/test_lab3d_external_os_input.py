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
import shutil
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
user32.GetForegroundWindow.restype = wintypes.HWND
user32.WindowFromPoint.argtypes = [wintypes.POINT]
user32.WindowFromPoint.restype = wintypes.HWND


class InputRoutingError(RuntimeError):
    """El escritorio no garantiza que el siguiente evento llegue a la ventana del ensayo."""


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
    if not user32.ClientToScreen(hwnd, ctypes.byref(pt)):
        raise InputRoutingError("ClientToScreen no pudo convertir la posición")
    return pt.x, pt.y


def projected_client(pos: dict, width: int, height: int, expected: str) -> tuple[int, int]:
    # Qt's logical coordinates and the Win32 caller's DPI context need not
    # coincide. Do not multiply by DPR again when Windows virtualizes the client.
    if not pos.get("inside_window") or pos.get("picked_id") != expected:
        raise InputRoutingError(f"Objetivo Qt no confirmado: {expected}, proyección={pos}")
    x = round(pos["x"] * width / pos["window_width"])
    y = round(pos["y"] * height / pos["window_height"])
    if not (0 <= x < width and 0 <= y < height):
        raise InputRoutingError(f"Fuera del cliente: {x},{y} en {width}x{height}")
    return x, y


def projected_screen(hwnd: int, pos: dict, expected: str) -> tuple[int, int]:
    rect = wintypes.RECT()
    if not user32.GetClientRect(hwnd, ctypes.byref(rect)):
        raise InputRoutingError("No se pudo obtener el área de cliente")
    return client_to_screen(hwnd, *projected_client(pos, rect.right, rect.bottom, expected))


def ensure_foreground(hwnd: int) -> None:
    if not hwnd or user32.GetForegroundWindow() != hwnd:
        raise InputRoutingError(f"La ventana del ensayo perdió el foco: hwnd={hwnd}")


def guarded_move(hwnd: int, sx: int, sy: int, delay: float) -> None:
    ensure_foreground(hwnd)
    point = wintypes.POINT(sx, sy)
    if user32.WindowFromPoint(point) != hwnd or not user32.SetCursorPos(sx, sy):
        raise InputRoutingError(f"Objetivo tapado o inaccesible: {sx},{sy}")
    time.sleep(delay)
    ensure_foreground(hwnd)
    cursor = wintypes.POINT()
    if (not user32.GetCursorPos(ctypes.byref(cursor)) or user32.WindowFromPoint(cursor) != hwnd
            or abs(cursor.x - sx) > 1 or abs(cursor.y - sy) > 1):
        raise InputRoutingError(f"Cursor desviado: esperado={sx},{sy} actual={cursor.x},{cursor.y}")


def send_mouse(flags: int, delta: int = 0) -> None:
    inp = INPUT()
    inp.type = INPUT_MOUSE
    inp.u.mi.dwFlags = flags
    inp.u.mi.mouseData = ctypes.c_uint32(delta).value
    if user32.SendInput(1, ctypes.byref(inp), ctypes.sizeof(INPUT)) != 1:
        raise InputRoutingError(f"SendInput rechazó el ratón: flags={flags} delta={delta}")


def os_click(sx: int, sy: int, hwnd: int) -> None:
    guarded_move(hwnd, sx, sy, 0.025)
    send_mouse(MOUSEEVENTF_LEFTDOWN)
    try:
        time.sleep(0.025)
    finally:
        send_mouse(MOUSEEVENTF_LEFTUP)
    time.sleep(0.16)


def os_wheel(sx: int, sy: int, delta: int, hwnd: int) -> None:
    guarded_move(hwnd, sx, sy, 0.05)
    send_mouse(MOUSEEVENTF_WHEEL, delta)
    time.sleep(0.18)


def os_drag(x0: int, y0: int, x1: int, y1: int, hwnd: int, steps: int = 8) -> None:
    guarded_move(hwnd, x0, y0, 0.06)
    send_mouse(MOUSEEVENTF_LEFTDOWN)
    try:
        for i in range(1, steps + 1):
            nx = int(x0 + (x1 - x0) * i / steps)
            ny = int(y0 + (y1 - y0) * i / steps)
            guarded_move(hwnd, nx, ny, 0.025)
    finally:
        send_mouse(MOUSEEVENTF_LEFTUP)
    time.sleep(0.18)


def os_hotkey(vk_mod: int, vk_key: int, hwnd: int) -> None:
    ensure_foreground(hwnd)
    arr = (INPUT * 4)()
    for i, (vk, fl) in enumerate([(vk_mod, 0), (vk_key, 0), (vk_key, KEYEVENTF_KEYUP), (vk_mod, KEYEVENTF_KEYUP)]):
        arr[i].type = INPUT_KEYBOARD
        arr[i].u.ki.wVk = vk
        arr[i].u.ki.dwFlags = fl
    if user32.SendInput(4, arr, ctypes.sizeof(INPUT)) != 4:
        raise InputRoutingError("SendInput no recibió el atajo completo")
    time.sleep(0.22)


def rpc_tool(url: str, name: str, args: dict | None = None) -> dict:
    payload = {"jsonrpc": "2.0", "id": 1, "method": "tools/call", "params": {"name": name, "arguments": args or {}}}
    req = urllib.request.Request(url, data=json.dumps(payload).encode("utf-8"), method="POST",
                                 headers={"Content-Type": "application/json"})
    opener = urllib.request.build_opener(urllib.request.ProxyHandler({}))
    with opener.open(req, timeout=20.0) as resp:
        data = json.loads(resp.read().decode("utf-8"))
    return json.loads(data["result"]["content"][0]["text"])


def check_routing() -> int:
    """Pruebas aisladas: nunca mueven el cursor, activan ventanas ni inyectan entrada."""
    import unittest
    from unittest.mock import patch

    test = unittest.TestCase()
    pos = {"inside_window": True, "x": 500.0, "y": 240.0, "window_width": 1280, "window_height": 800,
           "window_dpr": 2.0, "picked_id": "GDS_KNOB_CH1_VDIV"}
    key = pos["picked_id"]
    test.assertEqual(projected_client(pos, 1280, 800, key), (500, 240))
    test.assertEqual(projected_client(pos, 2560, 1600, key), (1000, 480))
    test.assertEqual(projected_client(pos, 1600, 1000, key), (625, 300))
    for bad in ({"inside_window": False}, {"x": 1280}, {"picked_id": "GDS_JACK_CH1"}):
        test.assertRaises(InputRoutingError, projected_client, pos | bad, 1280, 800, key)

    with patch.object(sys.modules[__name__], "user32") as u32:
        u32.GetForegroundWindow.return_value = 2
        test.assertRaises(InputRoutingError, os_hotkey, VK_CONTROL, VK_Z, 1)
        test.assertRaises(InputRoutingError, os_wheel, 500, 240, 120, 1)
        u32.GetForegroundWindow.return_value = 1
        u32.WindowFromPoint.return_value = 2
        test.assertRaises(InputRoutingError, os_click, 500, 240, 1)
        u32.SetCursorPos.assert_not_called()
        u32.WindowFromPoint.return_value = 1
        u32.GetCursorPos.return_value = True  # Sigue en 0,0 en lugar de 500,240.
        test.assertRaises(InputRoutingError, os_wheel, 500, 240, 120, 1)
        u32.SendInput.assert_not_called()
        u32.SendInput.return_value = 0
        test.assertRaises(InputRoutingError, send_mouse, MOUSEEVENTF_WHEEL, 120)
    print("ROUTING_CHECK_OK: DPI, límites, objeto, foco, oclusión, desvío y fallo de entrega (sin entrada real)")
    return 0


def main() -> int:
    if not LAB_3D.exists():
        print(f"FAIL: Falta {LAB_3D}")
        return 1

    fails = 0
    checks = []
    scope_trace = []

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
            time.sleep(0.18)
            return p

        def click_3d_control(hwnd: int, ctrl_id: str) -> bool:
            pos = rpc_tool(mcp_url, "get_control_viewport_pos", {"control_id": ctrl_id})
            os_click(*projected_screen(hwnd, pos, ctrl_id), hwnd)
            return True

        def wheel_3d_control(hwnd: int, ctrl_id: str, delta: int) -> bool:
            pos = rpc_tool(mcp_url, "get_control_viewport_pos", {"control_id": ctrl_id})
            os_wheel(*projected_screen(hwnd, pos, ctrl_id), delta, hwnd)
            return True

        def click_3d_endpoint(hwnd: int, ep: str) -> bool:
            pos = rpc_tool(mcp_url, "get_control_viewport_pos", {"endpoint": ep})
            os_click(*projected_screen(hwnd, pos, "PB_SURFACE"), hwnd)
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
            orig_fg = user32.GetForegroundWindow()
            k32 = ctypes.windll.kernel32
            cur_tid = k32.GetCurrentThreadId()
            fg_tid = user32.GetWindowThreadProcessId(orig_fg, None) if orig_fg else 0
            tgt_tid = user32.GetWindowThreadProcessId(hwnd, None)
            attached_fg = bool(fg_tid and fg_tid != cur_tid and user32.AttachThreadInput(fg_tid, cur_tid, True))
            attached_tgt = bool(tgt_tid and tgt_tid != cur_tid and user32.AttachThreadInput(tgt_tid, cur_tid, True))
            try:
                user32.ShowWindow(hwnd, 9)
                user32.SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW)
                user32.BringWindowToTop(hwnd)
                user32.SetForegroundWindow(hwnd)
                user32.SetFocus(hwnd)
            finally:
                if attached_tgt:
                    user32.AttachThreadInput(tgt_tid, cur_tid, False)
                if attached_fg:
                    user32.AttachThreadInput(fg_tid, cur_tid, False)
            time.sleep(0.40)

            rect = wintypes.RECT()
            user32.GetClientRect(hwnd, ctypes.byref(rect))
            cw, ch = rect.right - rect.left, rect.bottom - rect.top
            sx_empty, sy_empty = client_to_screen(hwnd, int(cw * 0.14), int(ch * 0.25))
            os_click(sx_empty, sy_empty, hwnd)
            snap()

            # 1. Rueda y arrastre externos reales de Windows sobre zona 3D libre (zoom + órbita)
            cam0 = rpc_tool(mcp_url, "lab_state")["ui"].get("camera_summary", "")
            os_wheel(sx_empty, sy_empty, 240, hwnd)
            snap()
            cam_zoom = rpc_tool(mcp_url, "lab_state")["ui"].get("camera_summary", "")
            os_drag(sx_empty, sy_empty, sx_empty + 85, sy_empty + 30, hwnd=hwnd)
            snap()
            cam_orbit = rpc_tool(mcp_url, "lab_state")["ui"].get("camera_summary", "")
            check("os_mouse_wheel_and_drag_orbit",
                  cam_zoom != cam0 and cam_orbit != cam_zoom,
                  f"cam0=[{cam0}] -> zoom=[{cam_zoom}] -> orbit=[{cam_orbit}]")

            # 2. GDS-1202B: clic OS en GDS_JACK_CH1 + rueda OS en GDS_KNOB_CH1_VDIV + clic OS en GDS_BTN_RUNSTOP
            rpc_tool(mcp_url, "set_camera_view", {"view": "GDS-1202B"})
            time.sleep(0.25)
            def trace_scope():
                snapshot = rpc_tool(mcp_url, "lab_state")
                scope = snapshot["state"]["scope"]
                ui = snapshot["ui"]
                scope_trace.append({key: scope[key] for key in ("probe1", "vdiv1", "run")} |
                                   {key: ui.get(key) for key in ("tick", "last_pressed_btn", "camera_summary")})

            trace_scope()
            click_3d_control(hwnd, "GDS_JACK_CH1")
            snap()
            trace_scope()
            wheel_3d_control(hwnd, "GDS_KNOB_CH1_VDIV", 120)
            snap()
            trace_scope()
            click_3d_control(hwnd, "GDS_BTN_RUNSTOP")
            snap()
            trace_scope()
            steps = [(s["probe1"], s["vdiv1"], s["run"]) for s in scope_trace]
            controls = [s["last_pressed_btn"] for s in scope_trace[1:]]
            check("os_click_gds_jack_knob_runstop",
                  steps == [("off", 2, True), ("1x", 2, True), ("1x", 5, True), ("1x", 5, False)]
                  and controls == ["GDS_JACK_CH1", "GDS_KNOB_CH1_VDIV", "GDS_BTN_RUNSTOP"],
                  f"probe1, vdiv1, run={steps}; controles={controls}; cámara={[s['camera_summary'] for s in scope_trace]}")

            # 2B. GDS-1202B Paridad Completa (Gate G6): clics/rueda OS Win32 reales sobre los nuevos controles 3D
            gds_roots_os = [
                ("GDS_BTN_UTILITY", "utility"),
                ("GDS_BTN_DISPLAY", "display"),
                ("GDS_BTN_SAVE_RECALL", "save_recall"),
                ("GDS_BTN_ZOOM", "zoom"),
                ("GDS_BTN_REF", "ref"),
                ("GDS_BTN_BUS", "bus"),
                ("GDS_BTN_FFT", "app"),
            ]
            roots_ok = 0
            root_trace = []
            for cid, expected_root in gds_roots_os:
                if click_3d_control(hwnd, cid):
                    time.sleep(0.12)
                    ms = rpc_tool(mcp_url, "gds_menu_state")
                    got = ms.get("active_root", "")
                    if got == expected_root and len(ms.get("bottom_slots", [])) > 0:
                        roots_ok += 1
                    root_trace.append(f"{cid}->{got}")
                    if cid in ("GDS_BTN_UTILITY", "GDS_BTN_BUS"):
                        OUT_DIR.mkdir(parents=True, exist_ok=True)
                        shutil.copy2(snap(), OUT_DIR / f"gds_audit_{expected_root}.png")
            st_after_app = rpc_tool(mcp_url, "lab_state")["state"]["scope"]
            check("os_click_gds_atlas_menus_7_roots",
                  roots_ok == len(gds_roots_os) and (not st_after_app["fft_on"]),
                  f"{roots_ok}/{len(gds_roots_os)} roots via OS clicks (APP fft_on={st_after_app['fft_on']}): {', '.join(root_trace)}")

            # Controles no soportados en GDS-1202B: deben mostrar popup "Not supported for this model!" vía clic OS real
            unsup_os_ok = 0
            for cid in ["GDS_BTN_OPTION", "GDS_BTN_SEARCH", "GDS_BTN_SEARCH_LEFT", "GDS_BTN_SEARCH_RIGHT", "GDS_BTN_SET_CLEAR"]:
                if click_3d_control(hwnd, cid):
                    ms = rpc_tool(mcp_url, "gds_menu_state")
                    if "Not supported" in str(ms.get("popup", "")):
                        unsup_os_ok += 1
            OUT_DIR.mkdir(parents=True, exist_ok=True)
            shutil.copy2(snap(), OUT_DIR / "gds_audit_unsupported_popup.png")
            check("os_click_gds_unsupported_1202b_popups",
                  unsup_os_ok == 5,
                  f"{unsup_os_ok}/5 controles no soportados mostraron popup oficial 1202B vía Win32 SendInput")

            # Trampa modal Help V1.32 vía clics OS reales (Default no sale de Help; Help de nuevo sí sale)
            click_3d_control(hwnd, "GDS_BTN_HELP")
            time.sleep(0.20)
            ms_h1 = rpc_tool(mcp_url, "gds_menu_state")
            shutil.copy2(snap(), OUT_DIR / "gds_audit_help.png")
            click_3d_control(hwnd, "GDS_BTN_DEFAULT")
            time.sleep(0.15)
            ms_h2 = rpc_tool(mcp_url, "gds_menu_state")
            click_3d_control(hwnd, "GDS_BTN_HELP")
            time.sleep(0.15)
            ms_h3 = rpc_tool(mcp_url, "gds_menu_state")
            check("os_click_gds_help_toggle_trap",
                  ms_h1.get("active_root") == "help" and ms_h2.get("active_root") == "help" and (not ms_h3.get("menu_open", True)),
                  f"Help->Default->Help: {ms_h1.get('active_root')} -> {ms_h2.get('active_root')} -> open={ms_h3.get('menu_open')}")

            # Hardware frontal + Push-to-Zero OS real: Probe Comp 2Vpp, HPOS wheel+click, EXT 2-ch block, Power cycle
            click_3d_control(hwnd, "GDS_TERM_PROBE_COMP")
            time.sleep(0.15)
            ms_cal = rpc_tool(mcp_url, "gds_menu_state")
            shutil.copy2(snap(), OUT_DIR / "gds_audit_probe_comp.png")
            click_3d_control(hwnd, "GDS_TERM_PROBE_COMP")
            wheel_3d_control(hwnd, "GDS_KNOB_HPOS", 120)
            hp1 = rpc_tool(mcp_url, "lab_state")["state"]["scope"]["hpos_div"]
            click_3d_control(hwnd, "GDS_KNOB_HPOS")
            hp0 = rpc_tool(mcp_url, "lab_state")["state"]["scope"]["hpos_div"]
            click_3d_control(hwnd, "GDS_BTN_CH2")  # CH1 + CH2 ON
            click_3d_control(hwnd, "GDS_JACK_EXT_TRIG")
            ms_ext = rpc_tool(mcp_url, "gds_menu_state")
            click_3d_control(hwnd, "GDS_BTN_POWER")
            ms_poff = rpc_tool(mcp_url, "gds_menu_state")
            click_3d_control(hwnd, "GDS_BTN_POWER")
            ms_pon = rpc_tool(mcp_url, "gds_menu_state")
            click_3d_control(hwnd, "GDS_BTN_DEFAULT")
            check("os_click_gds_hw_probecomp_pushzero_ext_power",
                  bool(ms_cal.get("probe_comp_connected"))
                  and abs(hp1) > 1e-6 and abs(hp0) < 1e-9
                  and ("EXT" in str(ms_ext.get("popup", "")))
                  and (not ms_poff.get("power_on", True)) and bool(ms_pon.get("power_on", False)),
                  f"cal={ms_cal.get('probe_comp_connected')} hpos:{hp1}->{hp0} ext_popup={ms_ext.get('popup')!r} pwr:{ms_poff.get('power_on')}->{ms_pon.get('power_on')}")

            # 2C. Gate G6 Exhaustivo: Win32 SendInput REAL sobre CADA UNO de los 57 controles físicos 3D del GDS-1202B
            # verificando tick/last_pressed_btn/status_notice + cambio de idioma EN <-> ES desde Utility -> Language
            ensure_foreground(hwnd)
            time.sleep(0.15)
            # Idioma EN (default) -> ES vía clics OS reales: Utility -> F1 (Language) -> Side2 (Español) -> Side1 (English)
            click_3d_control(hwnd, "GDS_BTN_DEFAULT")
            click_3d_control(hwnd, "GDS_BTN_UTILITY")
            click_3d_control(hwnd, "GDS_SK_COUPLING")
            ms_en = rpc_tool(mcp_url, "gds_menu_state")
            click_3d_control(hwnd, "GDS_SIDE_2")
            ms_es = rpc_tool(mcp_url, "gds_menu_state")
            shutil.copy2(snap(), OUT_DIR / "gds_audit_utility_es.png")
            click_3d_control(hwnd, "GDS_SIDE_1")
            ms_en2 = rpc_tool(mcp_url, "gds_menu_state")
            es_f1 = (ms_es.get("bottom_slots") or [{}])[0].get("label", "")
            check("os_click_gds_language_en_es_toggle",
                  ms_en.get("language") == "ENGLISH" and ms_es.get("language") == "SPANISH"
                  and ("Idioma" in es_f1) and ms_en2.get("language") == "ENGLISH",
                  f"lang: {ms_en.get('language')}->{ms_es.get('language')} (F1={es_f1!r})->{ms_en2.get('language')}")

            all_gds_knobs = [
                "GDS_KNOB_CH1_VDIV", "GDS_KNOB_CH2_VDIV", "GDS_KNOB_SDIV", "GDS_KNOB_HPOS",
                "GDS_KNOB_VPOS1", "GDS_KNOB_VPOS2", "GDS_KNOB_TRIG", "GDS_KNOB_VARIABLE",
            ]
            all_gds_push_knobs = ["GDS_KNOB_HPOS", "GDS_KNOB_VPOS1", "GDS_KNOB_VPOS2", "GDS_KNOB_TRIG"]
            all_gds_buttons = [
                # 7 softkeys inferiores (F1..F7)
                "GDS_SK_COUPLING", "GDS_SK_FFT", "GDS_SK_INVERT", "GDS_SK_BWLIMIT", "GDS_SK_F5", "GDS_SK_F6", "GDS_SK_PROBE",
                # 5 softkeys laterales (S1..S5)
                "GDS_SIDE_1", "GDS_SIDE_2", "GDS_SIDE_3", "GDS_SIDE_4", "GDS_SIDE_5",
                # Menús y adquisición
                "GDS_BTN_CH1", "GDS_BTN_CH2", "GDS_BTN_MATH", "GDS_BTN_REF", "GDS_BTN_BUS",
                "GDS_BTN_MEASURE", "GDS_BTN_CURSOR", "GDS_BTN_FFT", "GDS_BTN_ACQUIRE",
                "GDS_BTN_DISPLAY", "GDS_BTN_UTILITY", "GDS_BTN_SAVE_RECALL", "GDS_BTN_ZOOM", "GDS_BTN_PLAY_PAUSE",
                "GDS_BTN_TRIG_SLOPE", "GDS_BTN_TRIG_50", "GDS_BTN_TRIG_FORCE",
                "GDS_BTN_AUTOSET", "GDS_BTN_RUNSTOP", "GDS_BTN_SINGLE", "GDS_BTN_MENU_OFF", "GDS_BTN_SELECT",
                "GDS_BTN_HARDCOPY", "GDS_BTN_DEFAULT",
                # No soportadas 1202B (deben mostrar popup)
                "GDS_BTN_OPTION", "GDS_BTN_SEARCH", "GDS_BTN_SEARCH_LEFT", "GDS_BTN_SEARCH_RIGHT", "GDS_BTN_SET_CLEAR",
                # Conectores y hardware frontal
                "GDS_JACK_CH1", "GDS_JACK_CH2", "GDS_JACK_EXT_TRIG",
                "GDS_TERM_PROBE_COMP", "GDS_TERM_GND", "GDS_PORT_USB_HOST",
                # Modales / Power al final (para restaurar estado limpio)
                "GDS_BTN_HELP", "GDS_BTN_POWER",
            ]
            gds57_ok = 0
            gds57_fails = []
            click_3d_control(hwnd, "GDS_BTN_DEFAULT")
            for k_id in all_gds_knobs:
                t_before = rpc_tool(mcp_url, "lab_state")["ui"].get("tick", 0)
                ok_hit = wheel_3d_control(hwnd, k_id, 120)
                st_after = rpc_tool(mcp_url, "lab_state")["ui"]
                if ok_hit and st_after.get("tick", 0) > t_before and st_after.get("last_pressed_btn") == k_id and st_after.get("status_notice", ""):
                    gds57_ok += 1
                else:
                    gds57_fails.append(f"{k_id}(wheel,got={st_after.get('last_pressed_btn')})")
            # Push-to-zero clicks sobre las 4 perillas con pulsación física
            push_zero_ok = 0
            for pk_id in all_gds_push_knobs:
                t_before = rpc_tool(mcp_url, "lab_state")["ui"].get("tick", 0)
                ok_hit = click_3d_control(hwnd, pk_id)
                st_after = rpc_tool(mcp_url, "lab_state")["ui"]
                if ok_hit and st_after.get("tick", 0) > t_before and st_after.get("last_pressed_btn") == pk_id and "Push to Zero" in st_after.get("status_notice", ""):
                    push_zero_ok += 1
                else:
                    gds57_fails.append(f"{pk_id}(push0,notice={st_after.get('status_notice')!r})")
            # Todos los 49 botones, softkeys, conectores y hardware frontal
            for b_id in all_gds_buttons:
                if b_id == "GDS_SIDE_1":
                    # Abrir Utility -> F2 (System) para que SIDE_1..5 tengan menú lateral activo de 5 ítems
                    click_3d_control(hwnd, "GDS_BTN_UTILITY")
                    click_3d_control(hwnd, "GDS_SK_FFT")
                t_before = rpc_tool(mcp_url, "lab_state")["ui"].get("tick", 0)
                ok_hit = click_3d_control(hwnd, b_id)
                st_after = rpc_tool(mcp_url, "lab_state")["ui"]
                if ok_hit and st_after.get("tick", 0) > t_before and st_after.get("last_pressed_btn") == b_id and st_after.get("status_notice", ""):
                    gds57_ok += 1
                else:
                    gds57_fails.append(f"{b_id}(got={st_after.get('last_pressed_btn')},tick={t_before}->{st_after.get('tick')})")
                # Restaurar estados modales tras verificar su cambio real
                if b_id in ("GDS_BTN_HELP", "GDS_BTN_POWER", "GDS_TERM_PROBE_COMP", "GDS_PORT_USB_HOST"):
                    click_3d_control(hwnd, b_id)
            click_3d_control(hwnd, "GDS_BTN_DEFAULT")
            total_gds57 = len(all_gds_knobs) + len(all_gds_buttons)
            check("os_click_all_57_gds_controls_state_verified",
                  gds57_ok == total_gds57 and push_zero_ok == len(all_gds_push_knobs),
                  f"57-control OS SendInput sweep: {gds57_ok}/{total_gds57} controls + {push_zero_ok}/{len(all_gds_push_knobs)} push-to-zero verified; fails={gds57_fails[:6]}")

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
            os_hotkey(VK_CONTROL, VK_Z, hwnd)
            snap()
            w_undo = len(rpc_tool(mcp_url, "lab_state")["state"]["wires"])
            os_hotkey(VK_CONTROL, VK_Y, hwnd)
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
        except InputRoutingError as exc:
            # A lost focus or a moved cursor is a failure, not an excuse to
            # silently replay input, change the state through MCP or report OK.
            check("win32_input_routing", False, str(exc))
        finally:
            if hwnd:
                try:
                    user32.SetWindowPos(hwnd, wintypes.HWND(-2), 0, 0, 0, 0, 0x0002 | 0x0001)
                except Exception:
                    pass
            if hwnd and user32.GetForegroundWindow() == hwnd:
                user32.SetCursorPos(orig_pt.x, orig_pt.y)
            if "orig_fg" in locals() and orig_fg and orig_fg != hwnd:
                try:
                    user32.SetForegroundWindow(orig_fg)
                except Exception:
                    pass
            if gui.poll() is None:
                gui.terminate()
                try:
                    gui.wait(timeout=5)
                except Exception:
                    gui.kill()

    OUT_DIR.mkdir(parents=True, exist_ok=True)
    OUT_REPORT.write_text(json.dumps({
        "all_passed": fails == 0,
        "fails": fails,
        "video_path": str(OUT_MP4),
        "checks": checks,
        "scope_trace": scope_trace
    }, indent=2), encoding="utf-8")

    if fails:
        print(f"EXTERNAL OS INPUT FALLO: {fails} fallo(s)")
        return 1
    print(f"EXTERNAL OS INPUT: {len(checks)}/{len(checks)} OK -> {OUT_MP4}")
    return 0


if __name__ == "__main__":
    if sys.argv[1:] == ["--check-routing"]:
        raise SystemExit(check_routing())
    if len(sys.argv) != 1:
        raise SystemExit("Uso: test_lab3d_external_os_input.py [--check-routing]")
    raise SystemExit(main())
