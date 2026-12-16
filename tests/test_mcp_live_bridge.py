#!/usr/bin/env python3
"""Prueba E2E completa del puente MCP en vivo (externo + interno), seguridad HTTP
(CSRF 403 / token 401), herramientas Fases 3-8 (14 prácticas EL-2110, LM3914, KiCad 10,
Arduino Uno) y rotador de API keys estilo Servulus en los 4 protocolos de IA
(OpenAI-compat, Anthropic Messages, Google Gemini y Azure OpenAI con ?api-version=...).
"""
import http.server
import json
import os
import socket
import subprocess
import sys
import tempfile
import threading
import time
import urllib.error
import urllib.request
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
LAB_3D = ROOT / "build" / "lab_3d.exe"
MCP_SERVER = ROOT / "tools" / "lab_mcp_server.py"
EVID_DIR = Path(os.environ.get("LAB_TEST_EVIDENCE_DIR", ROOT / "evidencias" / "simulador"))
EVID_SHOT = EVID_DIR / "mcp_live_ai_panel.png"


def free_port() -> int:
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


class MockMultiProtocolAiServer:
    """Servidor HTTP local que simula OpenAI-compat, Anthropic, Gemini y Azure OpenAI."""

    def __init__(self) -> None:
        self.port = free_port()
        self.seen_auth: list[str] = []
        self.seen_paths: list[str] = []
        self.anthropic_tool_result_ok = False
        self.gemini_fn_response_ok = False
        self.azure_query_preserved = False
        self.calls = 0
        parent = self

        class Handler(http.server.BaseHTTPRequestHandler):
            def log_message(self, format, *args):
                pass

            def _send_json(self, code: int, obj: dict, extra_headers: dict | None = None):
                data = json.dumps(obj).encode("utf-8")
                self.send_response(code)
                self.send_header("Content-Type", "application/json")
                self.send_header("Content-Length", str(len(data)))
                if extra_headers:
                    for k, v in extra_headers.items():
                        self.send_header(k, v)
                self.end_headers()
                self.wfile.write(data)

            def do_POST(self):
                n = int(self.headers.get("Content-Length", "0"))
                raw = self.rfile.read(n).decode("utf-8", "replace")
                body = json.loads(raw) if raw else {}
                parent.seen_paths.append(self.path)
                parent.calls += 1

                # 1. Anthropic /v1/messages
                if "/messages" in self.path:
                    xkey = self.headers.get("x-api-key", "")
                    parent.seen_auth.append(xkey)
                    msgs = body.get("messages", [])
                    has_tr = any(
                        isinstance(m.get("content"), list)
                        and any(b.get("type") == "tool_result" for b in m["content"])
                        for m in msgs
                    )
                    if not has_tr:
                        self._send_json(200, {
                            "id": "msg_mock_1",
                            "type": "message",
                            "role": "assistant",
                            "content": [
                                {"type": "text", "text": "Consultando catalogo TEC..."},
                                {"type": "tool_use", "id": "toolu_1", "name": "list_tec_labs", "input": {}},
                            ],
                        })
                    else:
                        parent.anthropic_tool_result_ok = True
                        self._send_json(200, {
                            "id": "msg_mock_2",
                            "type": "message",
                            "role": "assistant",
                            "content": [{"type": "text", "text": "Anthropic OK: 14 practicas EL-2110 verificadas."}],
                        })
                    return

                # 2. Google Gemini :generateContent
                if ":generateContent" in self.path:
                    gkey = self.headers.get("x-goog-api-key", "")
                    parent.seen_auth.append(gkey)
                    contents = body.get("contents", [])
                    has_fr = any(
                        any("functionResponse" in p for p in c.get("parts", []))
                        for c in contents
                    )
                    if not has_fr:
                        self._send_json(200, {
                            "candidates": [{
                                "content": {
                                    "role": "model",
                                    "parts": [{
                                        "functionCall": {
                                            "name": "get_schematic_summary",
                                            "args": {}
                                        }
                                    }]
                                }
                            }]
                        })
                    else:
                        parent.gemini_fn_response_ok = True
                        self._send_json(200, {
                            "candidates": [{
                                "content": {
                                    "role": "model",
                                    "parts": [{"text": "Gemini OK: resumen esquematico 2D recibido."}]
                                }
                            }]
                        })
                    return

                # 3. Azure OpenAI (?api-version=...)
                if "api-version=" in self.path:
                    parent.azure_query_preserved = True
                    akey = self.headers.get("api-key", "")
                    parent.seen_auth.append(akey)
                    self._send_json(200, {
                        "id": "chatcmpl-azure-1",
                        "choices": [{
                            "message": {"role": "assistant", "content": "Azure query string ?api-version preservado OK."}
                        }]
                    })
                    return

                # 4. OpenAI-compatible (/v1/chat/completions) con rotación 429 -> 401 -> 200
                auth = self.headers.get("Authorization", "")
                key = auth[7:] if auth.startswith("Bearer ") else auth
                parent.seen_auth.append(key)

                if key == "sk-test-rate-limited-1111":
                    self._send_json(429, {"error": {"message": "Rate limit reached"}}, {"Retry-After": "30"})
                    return
                if key == "sk-test-invalid-key-2222":
                    self._send_json(401, {"error": {"message": "Invalid API key"}})
                    return

                msgs = body.get("messages", [])
                has_tool_reply = any(m.get("role") == "tool" for m in msgs)
                if not has_tool_reply:
                    resp = {
                        "id": "chatcmpl-mock-1",
                        "choices": [{
                            "message": {
                                "role": "assistant",
                                "content": "",
                                "tool_calls": [
                                    {
                                        "id": "call_1",
                                        "type": "function",
                                        "function": {"name": "set_preset", "arguments": json.dumps({"preset_id": 13})}
                                    },
                                    {
                                        "id": "call_2",
                                        "type": "function",
                                        "function": {"name": "set_solver_backend", "arguments": json.dumps({"backend": "crosscheck"})}
                                    }
                                ]
                            }
                        }]
                    }
                else:
                    resp = {
                        "id": "chatcmpl-mock-2",
                        "choices": [{
                            "message": {
                                "role": "assistant",
                                "content": "Circuito RC Paso 5V (Preset 13) cargado y verificado con ngspice-47 en modo cotejo <1%."
                            }
                        }]
                    }
                self._send_json(200, resp)

        self.httpd = http.server.ThreadingHTTPServer(("127.0.0.1", self.port), Handler)
        self.thread = threading.Thread(target=self.httpd.serve_forever, daemon=True)
        self.thread.start()

    def close(self) -> None:
        self.httpd.shutdown()
        self.httpd.server_close()


class StdioMcpClient:
    def __init__(self, env: dict[str, str]):
        self.proc = subprocess.Popen(
            [sys.executable, str(MCP_SERVER)],
            stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE, env=env
        )
        self._id = 0

    def request(self, method: str, params: dict | None = None) -> dict:
        self._id += 1
        req = {"jsonrpc": "2.0", "id": self._id, "method": method, "params": params or {}}
        self.proc.stdin.write((json.dumps(req) + "\n").encode("utf-8"))
        self.proc.stdin.flush()
        line = self.proc.stdout.readline()
        if not line:
            raise RuntimeError(f"MCP EOF: {self.proc.stderr.read().decode('utf-8', 'replace')}")
        return json.loads(line.decode("utf-8"))

    def call_tool(self, name: str, args: dict | None = None) -> dict:
        r = self.request("tools/call", {"name": name, "arguments": args or {}})
        res = r["result"]
        if res.get("isError"):
            raise AssertionError(f"Tool {name} fallo: {res}")
        return json.loads(res["content"][0]["text"])

    def close(self) -> None:
        try:
            self.proc.stdin.close()
            self.proc.wait(timeout=8)
        except Exception:
            self.proc.kill()


def raw_http_status(url: str, headers: dict[str, str], payload: dict | None = None) -> int:
    data = json.dumps(payload).encode("utf-8") if payload is not None else None
    req = urllib.request.Request(url, data=data, method="POST" if data is not None else "GET", headers=headers)
    opener = urllib.request.build_opener(urllib.request.ProxyHandler({}))
    try:
        with opener.open(req, timeout=5.0) as resp:
            return resp.status
    except urllib.error.HTTPError as e:
        return e.code


def check_gdm_compare(mcp: StdioMcpClient, check) -> None:
    # Live C++ panel entry points, not a simulation of the answers or a
    # claim to have exercised Windows mouse routing.
    call = mcp.call_tool
    def key(name: str):
        return call("activate_3d_control", {"control_id": "GDM_BTN_" + name})

    def panel(state):
        return state["ui"]["dmm_panel"]

    base = call("set_preset", {"preset_id": 0})
    initial = base["output"]["dmm"]["value"]
    shifted = call("press_button", {"device": "gdm", "control": "shift"})
    upper = call("press_button", {"device": "gdm", "control": "hold"})
    check(panel(shifted)["shift"] and shifted["state"]["dmm"]["mode"] == "DCV"
          and panel(upper)["compare_stage"] == "HIGH" and not panel(upper)["hold"],
          "GDM: SHIFT + HOLD inicia COMP, no activa HOLD ni crea un modo SHIFT")
    draft = key("RANGE_UP")
    lower = key("AUTO")
    check(panel(lower)["compare_stage"] == "LOW"
          and abs(panel(lower)["high_si"] - initial - 1.) < .0001
          and draft["state"]["dmm"]["manual_fs"] == 0.
          and draft["output"]["dmm"]["value"] == initial,
          "GDM: el límite no cambia el rango del circuito ni la lectura de entrada")
    key("RANGE_DN")
    measured = key("AUTO")
    check(panel(measured)["compare_result"] == "PASS"
          and abs(panel(measured)["low_si"] - initial + 1.) < .0001,
          "GDM: segundo Enter mide dentro de la banda")
    images = []
    for label, voltage in (("PASS", 10.), ("HIGH", 13.), ("LOW", 6.)):
        snap = call("set_psu", {"on": True, "voltage": voltage})
        path = EVID_DIR / f"gdm-comp-{label}.png"
        result = call("read_screen", {"instrument": "dmm", "path": str(path)})
        check(panel(snap)["compare_result"] == label and result["saved"]
              and result["telemetry"]["dmm"]["formatted"] == panel(snap)["primary"],
              f"GDM: COMP {label} y captura del VFD con fuente a {voltage} V")
        images.append(path.read_bytes())
    check(len(set(images)) == 3, "GDM: tres pantallas distintas, no prueba de fidelidad óptica")
    lost = call("set_dmm_mode", {"probes": "off"})
    restored = call("set_dmm_mode", {"probes": "on"})
    check(panel(lost)["compare_result"] is None and panel(restored)["compare_result"] == "LOW",
          "GDM: desconectar borra la clasificación y al volver se mide de nuevo")
    key("SHIFT")
    closed = key("HOLD")
    key("SHIFT")
    key("HOLD")
    cancelled = key("SHIFT")
    check(not panel(closed)["compare"] and not panel(cancelled)["compare"]
          and not panel(cancelled)["shift"], "GDM: salir y cancelar no dejan SHIFT armado")
    reset = call("set_preset", {"preset_id": 0})
    key("HOLD")
    hold = key("RANGE_UP")
    unchanged = call("set_psu", {"on": True, "voltage": 10.5})
    changed = call("set_psu", {"on": True, "voltage": 12.})
    released = call("set_dmm_mode", {"hold": False})
    check(panel(hold)["hold_pct"] == 10. and panel(unchanged)["primary"] == panel(reset)["primary"]
          and unchanged["output"]["dmm"]["value"] != initial
          and panel(changed)["primary"] != panel(reset)["primary"]
          and not panel(released)["hold"], "GDM: HOLD retiene el visor, no el circuito, y admite liberación lógica")
    call("set_preset", {"preset_id": 0})


def check_gds_trigger_counter(mcp: StdioMcpClient, check) -> None:
    # Two physical 50-ohm loads, different channels for TRIG and MEAS.
    call = mcp.call_tool
    def scpi(command):
        return call("gds_scpi", {"command": command})["reply"]

    call("set_preset", {"preset_id": 5})
    scpi(":TRIG:SOUR CH1")
    scpi(":MEAS:SOUR1 CH2")
    hz = float(scpi(":TRIG:FREQ?"))
    measured = float(scpi(":MEAS:FREQ?"))
    check(abs(hz - 1000.) < .5 and abs(measured - 500.) < 5.,
          f"GDS: TRIG en CH1 {hz} Hz, MEAS en CH2 {measured} Hz")
    scpi(":TIM:SCAL 1E-3")
    response = call("set_gen", {"on": True, "wave": "sine", "freq": 100., "offset": 0.})
    menu = response["gds_menu_model"]
    hz = float(scpi(":TRIGger:FREQuency?"))
    check(menu["trigger_counter_status"] == "valid" and abs(hz - 100.) < .1
          and abs(menu["trigger_counter_hz"] - hz) < .0006
          and abs(response["output"]["scope"]["trigger_counter_hz"] - hz) < .0006
          and menu["trigger_counter_text"].endswith(" Hz"),
          f"GDS: 1 ms/div y 100 Hz, contador previo al recorte: {menu['trigger_counter_text']}")
    shot = call("read_screen", {"instrument": "scope", "path": str(EVID_DIR / "gds-trigger-100Hz.png")})
    check(shot["saved"] and shot["telemetry"]["scope"]["trigger_counter_status"] == "valid",
          "GDS: captura del instrumento con lectura válida del contador")
    call("press_button", {"device": "scope", "control": "run_stop"})
    disabled = call("set_gen", {"on": False})
    stopped = disabled["gds_menu_model"]
    check(not disabled["state"]["scope"]["run"] and scpi(":TRIG:FREQ?") == "infmHz"
          and stopped["trigger_counter_status"] == "unavailable"
          and stopped["trigger_counter_text"] == "--"
          and disabled["output"]["scope"]["trigger_counter_hz"] is None,
          "GDS: apagar la fuente borra el contador incluso con el trazo detenido")
    call("set_preset", {"preset_id": 0})


def check_gdm_fuse(mcp: StdioMcpClient, check, work: Path) -> None:
    """Avería del GDM virtual: ni la historia ni la reparación global saltan el enclavamiento."""
    call = mcp.call_tool
    series = call("set_preset", {"preset_id": 6})
    good = series["output"]["dmm"]
    check(good["connected"] and not good["fuse_open"] and abs(good["value"] - .0151) < .0001,
          "GDM: referencia de la practica virtual 6 con 15.1 mA")
    project = {"path": str(work / "gdm-series.json")}
    call("save_project", project)
    call("set_preset", {"preset_id": 7})
    trip = call("activate_3d_control", {"control_id": "GDM_JACK_MA"})
    check(trip["state"]["dmm"]["fuse_open"] and not trip["output"]["dmm"]["connected"],
          "GDM: la practica virtual 7 abre el fusible de mA")

    def blocked(snapshot, red, black):
        refused = call("repair_all_faults")
        meter = refused["state"]["dmm"]
        measured = refused["output"]["dmm"]
        ui = refused["ui"]
        check((meter["probe_r"], meter["probe_b"]) == (red, black)
              and meter["fuse_open"] and measured["fuse_open"] and not measured["connected"]
              and measured["shunt_rms_A"] == 0 and refused["repaired_count"] == 0
              and refused["dmm_fuse_blocked"] is True and refused["dmm_fuse_replaced"] is False
              and ui["dmm_probes_detached"] is False and ui["can_replace_fuse"] is False
              and refused["state"] == snapshot["state"]
              and all(ui[k] == snapshot["ui"][k] for k in ("can_undo", "can_redo", "tick")),
              f"GDM: reparacion bloqueada sin mutaciones (roja={bool(red)}, COM={bool(black)})")

    red, black = (series["state"]["dmm"][k] for k in ("probe_r", "probe_b"))
    prior = call("undo")
    check(prior["undone"] and prior["state"]["preset_id"] == 6 and prior["ui"]["can_redo"]
          and prior["state"]["dmm"]["fuse_open"], "GDM: deshacer no repara el fusible")
    blocked(prior, red, black)
    again = call("redo")
    fixture = ROOT / "tests" / "tec_v3" / "fixtures" / "ms14_divider.ms14"
    imported = call("tec_import_file", {"path": str(fixture)})
    import hashlib
    source = imported.get("provenance", {})
    expected_sha = hashlib.sha256(fixture.read_bytes()).hexdigest()
    check(source.get("sha256") == imported.get("sha256") == expected_sha
          and source.get("bytes") == fixture.stat().st_size
          and source.get("timestamp_utc", "").endswith("Z")
          and "curso" in source and "seccion" in source
          and source.get("ruta_nfc", "").startswith("recurso-")
          and imported.get("path") == source["ruta_nfc"]
          and fixture.name not in json.dumps(imported),
          "MCP: procedencia SHA-256 real del divisor sin publicar su nombre ni su ruta")
    divider = call("lab_state")["state"]
    check(imported["ok"] and imported["mappedCount"] >= 2 and divider["dmm"]["fuse_open"]
          and sorted(c["nominal"] for c in divider["comps"] if c["kind"] == "R") == [1000, 2000],
          "GDM: importar el divisor sintetico .ms14 cambia el circuito, no el fusible abierto")
    tec = call("load_tec_lab", {"lab_id": "lab8_rc_math"})
    reopened = call("load_project", project)
    check(again["redone"] and reopened["state"]["preset_id"] == 6
          and all(s["state"]["dmm"]["fuse_open"] for s in (again, tec, reopened)),
          "GDM: rehacer, practica TEC y proyecto sano conservan el fusible abierto")
    for lead, endpoint in (("probe_r", red), ("probe_b", black)):
        single = call("set_dmm_mode", {"probes": "off", lead: endpoint})
        blocked(single, red if lead == "probe_r" else "", black if lead == "probe_b" else "")

    off = call("set_dmm_mode", {"probes": "off"})
    repaired = call("repair_all_faults")
    expected = {**off["state"], "dmm": {**off["state"]["dmm"], "fuse_open": False}}
    check(off["ui"]["dmm_probes_detached"] and off["ui"]["can_replace_fuse"]
          and repaired["state"] == expected and repaired["dmm_fuse_replaced"] is True
          and repaired["dmm_fuse_blocked"] is False and repaired["repaired_count"] == 1
          and not repaired["ui"]["can_replace_fuse"] and not repaired["output"]["dmm"]["connected"],
          "GDM: sin puntas solo cambia el fusible y se cuenta una reposicion")
    repeat = call("repair_all_faults")
    check(repeat["repaired_count"] == 0 and not repeat["dmm_fuse_replaced"]
          and not repeat["dmm_fuse_blocked"] and repeat["state"] == expected,
          "GDM: reparar de nuevo sin averia es inocuo")
    restored = call("set_dmm_mode", {"probes": "on"})["output"]["dmm"]
    check(restored["connected"] and not restored["fuse_open"] and restored["shunt_rms_A"] > 0
          and abs(restored["value"] - .0151) < .0001,
          f"GDM: tras reponer y reconectar se recuperan {restored['value'] * 1000:.3f} mA")
    # El historial contiene aún una foto de la práctica TEC con el fusible averiado.
    previous, current = call("undo"), call("redo")
    check(previous["undone"] and previous["ui"]["tec_lab_id"] == "lab8_rc_math"
          and not previous["state"]["dmm"]["fuse_open"] and current["redone"]
          and current["state"]["preset_id"] == 6 and not current["state"]["dmm"]["fuse_open"]
          and current["output"]["dmm"]["connected"] and abs(current["output"]["dmm"]["value"] - .0151) < .0001,
          "GDM: la historia no resucita la averia tras reponer el fusible")


def check_hantek_outputs(mcp, check):
    call = mcp.call_tool

    def button(name):
        return call("press_button", {"device": "hantek", "control": name})

    def press(cid):
        return call("activate_3d_control", {"control_id": "HAN_" + cid, "delta_steps": 1})

    def acquired(data):
        return tuple(data["output"]["scope"][k] for k in ("ch1_vpp","ch2_vpp"))

    start = call("set_preset", {"preset_id": 5})
    ch1, ch2 = acquired(start)
    check(start["ui"]["han_channel"] == 1 and 1.85 < ch1 < 2.15 and .85 < ch2 < 1.15,
          "Hantek: two real 50-ohm DUTs, both outputs active, edit CH1")
    muted = button("output2")
    check(muted["ui"]["han_channel"] == 1 and muted["state"]["gen"]["on"]
          and not muted["state"]["gen2"]["on"] and acquired(muted)[1] < .10
          and abs(acquired(muted)[0]-ch1)<.10,
          "OUT2: only CH2 silenced; include ADC noise, do not require exact 0 Vpp")
    both = button("output2")
    selected = button("channel")
    check(selected["ui"]["han_channel"] == 2 and selected["state"] == both["state"],
          "Hantek: channel editor independent of output state")
    muted = button("output1")
    check(muted["ui"]["han_channel"] == 2 and muted["state"]["gen2"]["on"]
          and not muted["state"]["gen"]["on"] and acquired(muted)[0] < .10
          and abs(acquired(muted)[1]-ch2)<.10, "OUT1: only CH1 silenced from CH2 editor")
    restored = button("output1")
    before = call("set_gen", {"offset": .25})
    matched = call("set_gen", {"load50": True})
    check(matched["state"]["gen"] == restored["state"]["gen"]
          and matched["state"]["gen2"]["vpp"] == 1.
          and matched["state"]["gen2"]["offset"] == .125
          and abs(acquired(before)[1]-acquired(matched)[1]) < .10,
          "Hantek: HighZ/50 halves displayed Vpp/DC, preserves actual loaded Vpp")
    for dc in (2.01,-2.01):
        failure = mcp.request("tools/call", {"name": "set_gen", "arguments":
                             {"vpp": 6., "offset": dc}})["result"]
        check(failure.get("isError") is True and call("lab_state")["state"] == matched["state"],
              f"Hantek: reject excess peak at {dc:g} V offset without partial mutation")

    call("set_gen", {"offset": 0.})
    press("SK_AMP")
    press("BTN_KEY_0")
    zero = press("SK_PHASE")  # fourth softkey during amplitude entry, not phase
    press("BTN_KEY_SIGN")
    press("BTN_KEY_6")
    minus_six = press("SK_PHASE")
    check(abs(zero["state"]["gen2"]["vpp"]-.632455532)<.001
          and abs(minus_six["state"]["gen2"]["vpp"]-.316978638)<.001
          and minus_six["state"]["gen"] == start["state"]["gen"],
          "Hantek: 0/-6 dBm in CH2 sine with zero DC and matched reference, CH1 untouched")
    highz = call("set_gen", {"load50": False})
    press("BTN_KEY_0")
    blocked = press("SK_PHASE")
    check(blocked["state"] == highz["state"], "Hantek: no dBm under HighZ")
    press("SK_BACK")
    call("set_preset", {"preset_id": 0})


def main() -> int:
    if not LAB_3D.exists():
        print(f"FAIL: Falta {LAB_3D}")
        return 1

    fails = 0

    def check(cond: bool, msg: str):
        nonlocal fails
        print(("OK  : " if cond else "FAIL: ") + msg)
        if not cond:
            fails += 1

    mock_ai = MockMultiProtocolAiServer()
    live_port = free_port()
    with tempfile.TemporaryDirectory() as td:
        td_p = Path(td)
        ai_cfg_path = td_p / "ai_providers_test.json"

        gui = subprocess.Popen(
            [str(LAB_3D), "--capture-session", "--control-port", str(live_port), "--ai-memory-vault", "--ai-config", str(ai_cfg_path)],
            stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True
        )
        mcp = None
        try:
            # 1. Esperar /health de lab_3d.exe
            health = None
            hurl = f"http://127.0.0.1:{live_port}/health"
            mcp_url = f"http://127.0.0.1:{live_port}/mcp"
            deadline = time.monotonic() + 25.0
            while time.monotonic() < deadline:
                if gui.poll() is not None:
                    raise RuntimeError(f"lab_3d salio antes de listo ({gui.returncode}): {gui.stderr.read()}")
                try:
                    opener = urllib.request.build_opener(urllib.request.ProxyHandler({}))
                    with opener.open(hurl, timeout=1.5) as resp:
                        health = json.loads(resp.read().decode("utf-8"))
                        break
                except Exception:
                    time.sleep(0.25)
            check(health is not None and health.get("status") == "ok" and health.get("controls_count") == 58,
                  f"lab_3d.exe /health activo en puerto {live_port} (controls={health.get('controls_count') if health else None})")

            # 1b. Seguridad HTTP: bloquear Origin externo (403), Host externo (403) y token inválido (401)
            rpc_ping = {"jsonrpc": "2.0", "id": 1, "method": "ping", "params": {}}
            st_evil_origin = raw_http_status(mcp_url, {"Content-Type": "application/json", "Origin": "https://evil.example"}, rpc_ping)
            st_evil_host = raw_http_status(mcp_url, {"Content-Type": "application/json", "Host": "evil.example"}, rpc_ping)
            st_bad_tok = raw_http_status(mcp_url, {"Content-Type": "application/json", "X-Lab-Token": "invalid-token-xyz"}, rpc_ping)
            check(st_evil_origin == 403 and st_evil_host == 403 and st_bad_tok == 401,
                  f"Seguridad HTTP loopback: evil Origin={st_evil_origin}, evil Host={st_evil_host}, bad token={st_bad_tok}")

            # 2. Conectar servidor MCP externo (stdio) al lab_3d.exe vivo
            env = os.environ.copy()
            env["LAB_LIVE_URL"] = mcp_url
            mcp = StdioMcpClient(env)
            mcp.request("initialize")
            ls = mcp.call_tool("live_status")
            check(ls["connected"] is True and ls["mode"] == "live_3d", f"MCP externo conectado en vivo: {ls['url']}")

            tools = mcp.request("tools/list")["result"]["tools"]
            names = {t["name"] for t in tools}
            required = {
                "lab_state", "list_3d_controls", "activate_3d_control", "set_camera_view",
                "set_ui_config", "capture_3d_viewport", "get_control_viewport_pos",
                "clear_breadboard", "place_component", "disconnect_pin", "undo", "redo",
                "set_solver_backend", "set_scope_xy", "set_scope_acq_mode",
                "repair_component", "repair_all_faults", "list_tec_labs", "load_tec_lab",
                "evaluate_tec_lab", "lm3914_evaluate", "export_kicad_schematic",
                "export_schematic_svg", "get_schematic_summary",
                "arduino_get_state", "arduino_select_sketch", "arduino_step", "arduino_set_sensors",
                "ai_list_providers", "ai_configure_provider", "ai_add_api_key",
                "ai_remove_api_key", "ai_key_ring_status", "ai_reset_key_cooldowns",
                "ai_run_agent_prompt", "ai_cancel_prompt",
                "tec_list_areas", "tec_list_practices", "tec_list_resources", "tec_software_compat",
                "tec_import_file", "run_ac_bode_sweep", "control_analyze", "control_simulate_slx",
                "matlab_run_script", "dsp_analyze_signals", "em_analyze_line_smith", "inspect_ggb_file",
                "verilog_simulate", "vcd_inspect", "riscv_load_and_run", "pv_sweep_curve",
                "ads1115_ppg_simulate", "inspect_stl_file",
                "v4_em3d_solve", "v4_plc_run", "v4_vlsi_tcad_gdsii",
                "v4_rf_ic_sim", "v4_cad_parametric_step", "arm_cortex_m_run", "memory_hierarchy_sim",
                "v4_mcu_multiarch_run", "v4_vhdl_fpga_run",
            }
            check(required <= names and len(names) >= 99, f"tools/list en vivo expone {len(names)} herramientas (>=99)")

            # 3. Control 100% de 3D + parámetros antes ignorados + undo/redo
            ctrls = mcp.call_tool("list_3d_controls")
            check(ctrls["count"] == 58, f"list_3d_controls enumera {ctrls['count']}/58 controles 3D")
            # The same short names also feed the lower status line on small
            # screens. Include chassis picks, not just the moving GLBs.
            targets = ctrls["controls"] + ctrls["panel_areas"]
            by_id = {item["id"]: item.get("hint", "").strip() for item in targets}
            check(len(by_id) == len(targets) == ctrls["total_pickable_count"] and
                  ctrls["panel_areas_count"] == len(ctrls["panel_areas"]) >= 56,
                  f"Controles y áreas físicas con ID único: {len(by_id)}")
            raw_hints = [key for key, hint in by_id.items() if not hint or key in hint]
            check(not raw_hints, f"Ayuda sin identificadores internos: {raw_hints}")
            keys = {key[12:]: hint for key, hint in by_id.items() if key.startswith("HAN_BTN_KEY_")}
            check(len(set(keys.values())) >= 12 and {"DOT", "SIGN"} <= keys.keys() and
                  all(str(i) in keys.get(str(i), "") for i in range(10)),
                  "Hantek: 10 dígitos identificados, punto y signo distintos")

            s_bnc = mcp.call_tool("activate_3d_control", {"control_id": "GDS_JACK_CH1", "delta_steps": 1})
            check(s_bnc["state"]["scope"]["probe1"] == "1x", f"activate_3d_control GDS_JACK_CH1 -> probe1={s_bnc['state']['scope']['probe1']}")

            # Same CH1 sequence as the Windows input gate, but independent of
            # system cursor routing. Never substitute this result for a real OS event.
            mcp.call_tool("set_camera_view", {"view": "GDS-1202B"})
            mcp.call_tool("capture_3d_viewport", {"path": str(td_p / "ch1.png")})
            knob_id = "GDS_KNOB_CH1_VDIV"
            pos = mcp.call_tool("get_control_viewport_pos", {"control_id": knob_id})
            check(pos.get("inside_window") and pos["window_dpr"] > 0
                  and 0 <= pos["x"] < pos["window_width"] and 0 <= pos["y"] < pos["window_height"]
                  and pos["picked_id"] == knob_id, f"GDS: proyección y selección Qt tras conectar CH1: {pos}")

            def scope_step(cid, delta=1):
                return mcp.call_tool("activate_3d_control", {"control_id": cid, "delta_steps": delta})["state"]["scope"]

            after_jack = s_bnc["state"]["scope"]
            after_knob = scope_step(knob_id)
            after_stop = scope_step("GDS_BTN_RUNSTOP")
            after_run = scope_step("GDS_BTN_RUNSTOP")
            after_restore = scope_step(knob_id, -1)
            states = [after_jack, after_knob, after_stop, after_run, after_restore]
            readings = [(s["probe1"], s["vdiv1"], s["run"]) for s in states]
            check(readings == [("1x", 2, True), ("1x", 5, True), ("1x", 5, False), ("1x", 5, True), ("1x", 2, True)],
                  f"GDS: secuencia MCP CH1, V/div, Run/Stop, restitución (sin ratón del sistema): {readings}")

            check_hantek_outputs(mcp, check)

            # Verificar los 5 parámetros previamente ignorados (manual_fs, phase, duty, ch1_on, ch2_on)
            s_dmm = mcp.call_tool("set_dmm_mode", {"mode": "DCV", "manual_fs": 50.0})
            s_gen = mcp.call_tool("set_gen", {"wave": "square", "freq": 1234.5, "vpp": 4.5, "phase": 45.0, "duty": 0.3})
            s_psu = mcp.call_tool("set_psu", {"on": True, "ch1_on": True, "ch2_on": False})
            check(abs(s_dmm["state"]["dmm"]["manual_fs"] - 50.0) < 1e-6
                  and abs(s_gen["state"]["gen"]["phase"] - 45.0) < 1e-3
                  and abs(s_gen["state"]["gen"]["duty"] - 0.3) < 1e-3
                  and s_psu["state"]["psu"]["ch2_on"] is False,
                  "Los 5 parametros MCP (manual_fs, phase, duty, ch1_on, ch2_on) se propagan al estado fisico")

            check_gdm_compare(mcp, check)
            check_gds_trigger_counter(mcp, check)
            check_gdm_fuse(mcp, check, td_p)
            s_empty = mcp.call_tool("clear_breadboard")
            check(len(s_empty["state"]["comps"]) == 0 and len(s_empty["state"]["wires"]) == 0,
                  "clear_breadboard en vivo limpia la protoboard 3D")

            mcp.call_tool("place_component", {"id": "R1", "kind": "R", "a": "H:4:1", "b": "H:4:6", "nominal": 1000.0})
            s_undo = mcp.call_tool("undo")
            s_redo = mcp.call_tool("redo")
            check(len(s_undo["state"]["comps"]) == 0 and len(s_redo["state"]["comps"]) == 1,
                  "undo/redo remotos por MCP sincronizan estado vivo 3D")

            # Same contract as headless: absence is not a request to reset a physical rating.
            props = next(t for t in tools if t["name"] == "place_component")["inputSchema"]["properties"]
            power_schema = props["rated_power_w"]
            check(power_schema.get("minimum") == .001 and power_schema.get("maximum") == 1000
                  and props["subtype"]["type"] == "string", "place_component en vivo publica limites y subtipo")
            power = {"id": "R1", "kind": "R", "a": "H:4:6", "b": "H:4:18", "nominal": 47}

            def rating(snapshot):
                part = next(c for c in snapshot["state"]["comps"] if c["id"] == power["id"])
                return part["kind"], part["nominal"], part["subtype"], part["rated_power_w"]

            check(rating(s_redo) == ("R", 1000, "", .25), "Alta sin potencia: 0.25 W")
            mcp.call_tool("place_component", dict(power, subtype="POWER_AXIAL", rated_power_w=5))
            edited = mcp.call_tool("place_component", dict(power, nominal=56))
            before = mcp.call_tool("undo")
            check(rating(edited) == ("R", 56, "POWER_AXIAL", 5)
                  and before["undone"] and rating(before) == ("R", 47, "POWER_AXIAL", 5),
                  "Edicion y undo conservan la potencia y el subtipo del mismo componente")
            # An invalid edit must not push a snapshot: doing so would discard the pending redo.
            for field, value in (("rated_power_w", 0), ("rated_power_w", None), ("rated_power_w", True),
                                 ("rated_power_w", "5"), ("rated_power_w", .0009), ("rated_power_w", 1001),
                                 ("subtype", None), ("subtype", 42)):
                response = mcp.request("tools/call", {"name": "place_component",
                                       "arguments": {**power, "nominal": 68, field: value}})["result"]
                check(response.get("isError") is True and field in response["content"][0]["text"],
                      f"place_component rechaza {field}={value!r}")
            after = mcp.call_tool("lab_state")
            again = mcp.call_tool("redo")
            check(after["state"]["comps"] == before["state"]["comps"] and after["ui"]["can_redo"]
                  and again["redone"] and rating(again) == rating(edited),
                  "Errores no mutan el circuito ni eliminan redo")
            project = {"path": str(td_p / "passive.json")}
            mcp.call_tool("save_project", project)
            cleared = mcp.call_tool("place_component", dict(power, subtype=""))
            low = mcp.call_tool("place_component", dict(power, subtype="POWER_AXIAL", rated_power_w=.001))
            high = mcp.call_tool("place_component", dict(power, rated_power_w=1000))
            replaced = mcp.call_tool("place_component", dict(power, kind="C", nominal=2.2e-7))
            check(rating(cleared) == ("R", 47, "", 5) and rating(low) == ("R", 47, "POWER_AXIAL", .001)
                  and rating(high) == ("R", 47, "POWER_AXIAL", 1000)
                  and rating(replaced) == ("C", 2.2e-7, "", .25),
                  "Borrado explicito, limites inclusivos y sustitucion sin heredar ficha")
            check(rating(mcp.call_tool("load_project", project)) == rating(edited),
                  "Proyecto 3D guardado recupera subtipo, valor y potencia")

            # Lab 10 needs a 25 V capacitor placed from scratch. This test
            # exercises only the editing capability, not the assembled guide.
            volts = props["rating_v"]
            keep_schema = next(t for t in tools if t["name"] == "clear_breadboard")["inputSchema"]["properties"]
            check(volts["minimum"] == .1 and volts["maximum"] == 100 and keep_schema["preserve_lab"]["type"] == "boolean",
                  "MCP vivo declara rating_v del capacitor y bandera preserve_lab")
            lab10 = "lab10_bridge_rectifier"
            selected = mcp.call_tool("load_tec_lab", {"lab_id": lab10})
            empty = mcp.call_tool("clear_breadboard", {"preserve_lab": True})
            empty_state = empty["state"]
            check(selected["state"]["tec_lab_id"] == lab10 and bool(selected["state"]["comps"])
                  and empty_state["tec_lab_id"] == lab10 and empty["ui"]["tec_lab_id"] == lab10
                  and empty_state["comps"] == [] and empty_state["wires"] == []
                  and all(not empty_state["scope"][k] for k in ("tip1", "gnd1", "tip2", "gnd2"))
                  and all(not empty_state["dmm"][k] for k in ("probe_r", "probe_b")),
                  "Desde cero conserva Lab 10 y retira todas sus piezas, cables y sondas")
            capacitor = dict(id="TEST_RATED_CP", kind="CP", a="H:5:1", b="H:5:6", nominal=.0015, esr=.15)

            def capacitor_rating(shot):
                c = next(c for c in shot["state"]["comps"] if c["id"] == capacitor["id"])
                return c["kind"], c["nominal"], c["rating_v"]

            check(capacitor_rating(mcp.call_tool("place_component", capacitor)) == ("CP", .0015, 10),
                  "La colocación sin rating_v conserva el valor por defecto previo de 10 V")
            rated = mcp.call_tool("place_component", dict(capacitor, rating_v=25.))
            edited = mcp.call_tool("place_component", dict(capacitor, nominal=.0016))
            cap_before = mcp.call_tool("undo")
            check(capacitor_rating(rated) == ("CP", .0015, 25) and capacitor_rating(edited) == ("CP", .0016, 25)
                  and cap_before["undone"] and capacitor_rating(cap_before) == ("CP", .0015, 25),
                  "Asignar 25 V y editar el capacitor sin aplicar un reset silencioso, con undo")
            for invalid in (0, .099, 101, -1, None, True, "25"):
                response = mcp.request("tools/call", {"name": "place_component",
                                       "arguments": dict(capacitor, rating_v=invalid)})["result"]
                check(response.get("isError") is True and "rating_v" in response["content"][0]["text"],
                      f"Rechazar rating_v inválido antes de tocar el historial: {invalid!r}")
            response = mcp.request("tools/call", {"name": "place_component",
                                   "arguments": dict(capacitor, kind="R", nominal=1000, rating_v=25)})["result"]
            check(response.get("isError") is True and "rating_v" in response["content"][0]["text"],
                  "rating_v no se aplica a una resistencia")
            response = mcp.request("tools/call", {"name": "clear_breadboard",
                                   "arguments": {"preserve_lab": "true"}})["result"]
            check(response.get("isError") is True and "preserve_lab" in response["content"][0]["text"],
                  "preserve_lab rechaza cadenas antes de limpiar el banco")
            cap_after = mcp.call_tool("lab_state")
            cap_redo = mcp.call_tool("redo")
            check(cap_after["state"]["comps"] == cap_before["state"]["comps"]
                  and cap_after["state"]["tec_lab_id"] == lab10 and cap_after["ui"]["can_redo"]
                  and cap_redo["redone"] and capacitor_rating(cap_redo) == ("CP", .0016, 25),
                  "Ninguna entrada inválida cambia el circuito o descarta Rehacer")
            cap_project = {"path": str(td_p / "capacitor-rating.json")}
            mcp.call_tool("save_project", cap_project)
            new_part = mcp.call_tool("place_component", dict(capacitor, kind="R", nominal=1000))
            reopened = mcp.call_tool("load_project", cap_project)
            check(capacitor_rating(new_part) == ("R", 1000, 10)
                  and capacitor_rating(reopened) == ("CP", .0016, 25) and reopened["state"]["tec_lab_id"] == lab10,
                  "Cambio de tipo no hereda rating_v; el proyecto reabierto sí conserva los 25 V declarados")
            empty_default = mcp.call_tool("clear_breadboard")
            check(empty_default["state"]["tec_lab_id"] == "" and empty_default["state"]["comps"] == []
                  and empty_default["state"]["wires"] == [], "La limpieza por defecto sigue quitando la guía activa")

            # 3b. Montajes EL-2110, LM3914, KiCad 10, SVG, Arduino Uno
            labs_cat = mcp.call_tool("list_tec_labs")
            baseline = {
                "lab1_ohm_dci", "lab2_resistors_loading", "lab3_kvl_kcl_series", "lab3_kcl_parallel",
                "lab3_fault_ammeter", "lab4_wheatstone", "lab4_superposition", "lab5_ac_kvl_kcl",
                "lab6_scope_dc_ac_tr", "lab7_xy_diode", "lab8_rc_math", "lab9_led_fuse_protection",
                "lab10_bridge_rectifier", "proyecto1_lm3914",
            }
            limited = ("lab7_divider_400", "lab7_divider_800")
            variants = ("lab2_single_dci", "lab2_single_dcv", "lab7_xy_guide",
                        "lab8_rc_math_b", "lab9_pot_resistance", "lab9_scope_divider",
                        "lab9_scope_diode_xy", "lab10_bridge_rectifier_5k")
            known = {lab["id"] for lab in labs_cat["labs"]}
            check(len(known) == labs_cat["count"] and baseline.union(variants, limited) <= known,
                  f"list_tec_labs: {len(known)} montajes; 14 originales y 10 ampliaciones EL-2110")
            for lab_id in limited:
                active = mcp.call_tool("load_tec_lab", {"lab_id": lab_id})
                ev = active["evaluation"]
                missed = [c for c in ev["checks"] if not c["passed"]]
                check(active["loaded_lab_id"] == lab_id and ev["passed"] is False and len(missed) == 1
                      and missed[0]["metricId"] == "scope.ch1_vpp" and missed[0]["expected"] == 10
                      and abs(missed[0]["measured"] - 10 * 800 / 850) < .05,
                      f"load_tec_lab({lab_id}): detectar brecha Hantek/Agilent, no fingir 10 Vpp")
            for lab_id in variants:
                active = mcp.call_tool("load_tec_lab", {"lab_id": lab_id})
                check(active["loaded_lab_id"] == lab_id and active["evaluation"]["passed"] is True,
                      f"load_tec_lab({lab_id}): {active['evaluation'].get('summary')}")

            l8 = mcp.call_tool("load_tec_lab", {"lab_id": "lab8_rc_math"})
            check(l8["evaluation"]["passed"] is True, f"load_tec_lab(lab8_rc_math) rubrica PASS ({l8['evaluation'].get('passedCount')}/{l8['evaluation'].get('totalCount')})")

            l10 = mcp.call_tool("load_tec_lab", {"lab_id": "lab10_bridge_rectifier"})
            check(l10["evaluation"]["passed"] is True, f"load_tec_lab(lab10_bridge_rectifier) rubrica PASS ({l10['evaluation'].get('passedCount')}/{l10['evaluation'].get('totalCount')})")

            lm_ev = mcp.call_tool("lm3914_evaluate", {"input_v": 5.0, "supply_v": 12.0, "display_mode": "bar", "scale_mode": "project_10v"})
            lm_lit = lm_ev.get("result", {}).get("litCount")
            check(lm_ev["ok"] is True and lm_lit == 5, f"lm3914_evaluate(5V/10V) -> litCount={lm_lit}")

            kicad_path = td_p / "mcp_lab10.kicad_sch"
            svg_path = td_p / "mcp_lab10.svg"
            exp_k = mcp.call_tool("export_kicad_schematic", {"path": str(kicad_path)})
            exp_s = mcp.call_tool("export_schematic_svg", {"path": str(svg_path)})
            check(exp_k["saved"] is True and kicad_path.stat().st_size > 2000 and exp_s["saved"] is True and svg_path.stat().st_size > 1000,
                  f"export_kicad_schematic ({exp_k.get('bytes')} B) y export_schematic_svg ({exp_s.get('bytes')} B) OK")

            mcp.call_tool("arduino_select_sketch", {"sketch_id": "hcsr04_servo_radar"})
            mcp.call_tool("arduino_set_sensors", {"distance_cm": 14.0})
            ard_st = mcp.call_tool("arduino_step", {"dt_sec": 0.25})
            lcd_txt = ard_st.get("actuators", {}).get("lcdLine0", "") + " " + ard_st.get("actuators", {}).get("lcdLine1", "")
            check(ard_st.get("sketchId") == "hcsr04_servo_radar" and "14" in lcd_txt,
                  f"Arduino Uno virtual via MCP HC-SR04 -> LCD='{lcd_txt.strip()}'")

            # 3c. Herramientas Suite TEC 9 áreas en vivo (Fase 6)
            areas_r = mcp.call_tool("tec_list_areas")
            check(len(areas_r.get("areas", [])) == 9, f"tec_list_areas en vivo: {len(areas_r.get('areas', []))}/9 areas")
            practs_r = mcp.call_tool("tec_list_practices", {"area_code": "02"})
            check(practs_r.get("count", 0) >= 6, f"tec_list_practices(02): {practs_r.get('count', 0)} practicas")
            resource_filter = {"area_code": "04", "course_code": "CE-I", "ext": "PDF", "max_results": 1}
            resource_r = mcp.call_tool("tec_list_resources", {**resource_filter, "rescan": True})
            summary = resource_r.get("summary", {})
            rows = resource_r.get("entries", [])
            resource_ok = (summary.get("driveRootPath") == summary.get("copyRootPath") == ""
                           and resource_r.get("count") == len(rows) <= 1)
            if rows:
                item = rows[0]
                alias = item.get("rutaNfc", "")
                course = item.get("curso", "")
                same = mcp.call_tool("tec_list_resources", {**resource_filter, "course_code": course, "query": alias})
                other = mcp.call_tool("tec_list_resources", {**resource_filter, "course_code": "CE-II", "query": alias})
                resource_ok = (resource_ok and item.get("areaCode") == "04" and alias.startswith("recurso-")
                               and alias == item.get("name") and item.get("extension") == ".pdf"
                               and course.startswith("recurso-") and same.get("entries") == rows and other.get("count") == 0)
            check(resource_ok, "tec_list_resources: reescaneo y filtros públicos sin publicar rutas de disco")
            sw_r = mcp.call_tool("tec_software_compat")
            check(len(sw_r.get("software", [])) >= 6, "tec_software_compat OK")
            rc_initial = mcp.call_tool("set_preset", {"preset_id": 10})["state"]["scope"]

            # Presence and value differ: omit a field to keep it, "" to lift it.
            def update_ch2(**fields):
                snapshot = mcp.call_tool("set_probe", {"ch": 2, **fields})
                sc, measured = snapshot["state"]["scope"], snapshot["output"]["scope"]
                check(all(sc[k] == rc_initial[k] for k in ("probe1", "tip1", "gnd1", "screen_attn1")),
                      f"GDS: CH1 conservado tras cambiar CH2 {fields}")
                return sc, measured

            tied, scope_tied = update_ch2(gnd="H:1:26")
            check(tied["tip2"] == rc_initial["tip2"] and scope_tied["shared_ground"],
                  "GDS: cambiar pinza no cambia punta")
            clip, scope_clip = update_ch2(tip="")
            check(not clip["tip2"] and clip["gnd2"] == "H:1:26"
                  and scope_clip["shared_ground"] and not scope_clip["ch2_connected"],
                  "GDS: con la punta retirada, la pinza sigue uniendo retornos")
            for field, bad in (("gnd", None), ("tip", False), ("ch", 3)):
                invalid = mcp.request("tools/call", {"name": "set_probe",
                    "arguments": {"ch": 2, "mode": "off", field: bad}})["result"]
                check(bool(invalid.get("isError")), f"GDS: rechaza {field} inválido antes de mutar")
            parked, scope_open = update_ch2(gnd="")
            check(not parked["tip2"] and not parked["gnd2"] and parked["probe2"] == rc_initial["probe2"]
                  and not scope_open["shared_ground"] and not scope_open["ch2_connected"],
                  "GDS: retirar la pinza abre el retorno, conserva el BNC")
            tip_only, scope_tip = update_ch2(tip=rc_initial["tip2"])
            check(not tip_only["gnd2"] and not scope_tip["ch2_connected"],
                  "GDS: la punta sola no completa la entrada")
            restored, measured = update_ch2(gnd=rc_initial["gnd2"])
            check(measured["ch2_connected"] and not measured["shared_ground"]
                  and all(restored[k] == rc_initial[k] for k in ("tip2", "gnd2", "probe2")),
                  "GDS: recupera la lectura al restablecer los dos contactos")
            def gds_query(command):
                reply = mcp.call_tool("gds_scpi", {"command": command})
                check(reply.get("ok") is True, f"GDS SCPI: {command}")
                return reply.get("reply")
            product = mcp.call_tool("set_scope_math", {"mode": "ch1*ch2"})["output"]["scope"]
            check(product["math_trace"] and product.get("math_unit") == "V2"
                  and 3.2 < product["math_vpp"] < 3.4, "GDS: CH1 × CH2 se mide en V²")
            for cmd in (":MATH:DUAL:SCAL 0.125", ":CURS:SOUR MATH", ":CURS:MOD V",
                        ":CURS:V1P -0.25", ":CURS:V2P 0.375"):
                gds_query(cmd)
            y = mcp.call_tool("lab_state")["output"]["scope"]
            check(y["cursor_source"] == "MATH" and y["cursor_unit"] == "V2"
                  and y["cursor_delta"] == .625 and y["cursor_dv"] is None and gds_query(":CURS:VDEL?") == "6.250E-01",
                  "GDS: posiciones, escala y unidad de la traza producto concuerdan con SCPI")
            gds_query(":MEAS:SOUR1 MATH")
            gds_query(":STOP")
            gds_query(":MATH:DISP OFF")
            check(gds_query(":MEAS:PK2PK?") == "?",
                  "GDS: STOP + Math OFF descarta la medida del producto anterior")
            gds_query(":MEAS:SOUR1 CH1")
            gds_query(":RUN")
            mcp.call_tool("set_preset", {"preset_id": 10})
            ac_r = mcp.call_tool("run_ac_bode_sweep", {"f_start_hz": 10.0, "f_stop_hz": 1e6, "points_per_decade": 15})
            check(ac_r.get("ok") is True and ac_r.get("pointCount", 0) >= 30, "run_ac_bode_sweep en vivo OK")
            ctrl_r = mcp.call_tool("control_analyze", {"plant": "trms_33942", "mode": "pid"})
            check(ctrl_r.get("ok") is True and ctrl_r.get("response", {}).get("stepInfo", {}).get("stable") is True,
                  "control_analyze(trms_33942, pid) estable OK")
            # G(s)=1/(s+2), Ts=0.1. Oráculos cerrados de escalón:
            # ZOH: (1-exp(-2*k*Ts))/2. Tustin: 1/2-(5/11)*(9/11)**k.
            analysis = {"num": "1", "den": "1 2", "ts": 0.1, "t_end": 0.3}
            times = (0.0, 0.1, 0.2, 0.3)
            for method, expected in (
                ("c2d_zoh", (0.0, 0.090634623461, 0.164839976982, 0.225594181953)),
                ("c2d_tustin", (0.045454545455, 0.128099173554, 0.195717505635, 0.251041595519)),
            ):
                converted = mcp.call_tool("control_analyze", dict(analysis, mode=method))
                trace = converted.get("response", {})
                trace_t, trace_y = trace.get("t", []), trace.get("y", [])
                check(converted.get("ok") is True and trace.get("ok") is True
                      and len(trace_t) == len(trace_y) == len(times)
                      and all(abs(a - b) < 1e-9 for a, b in zip(trace_t, times))
                      and all(abs(a - b) < 1e-9 for a, b in zip(trace_y, expected)),
                      f"MCP {method}: convierte G(s) personalizado y conserva las muestras de G(z)")
            gs_bad = mcp.request("tools/call", {
                "name": "control_analyze",
                "arguments": dict(analysis, mode="c2d_zoh", ts=-0.1),
            })["result"]
            bad_payload = json.loads(gs_bad["content"][0]["text"])
            check(gs_bad.get("isError") is True and bad_payload.get("ok") is False
                  and "Ts debe ser positivo" in bad_payload.get("error", "")
                  and "response" not in bad_payload,
                  "MCP c2d_zoh: rechaza Ts negativo sin simular con un valor por defecto")
            discrete = mcp.call_tool("control_analyze", dict(analysis, den="1 -0.5", mode="step"))
            discrete_trace = discrete.get("response", {})
            check(discrete.get("ok") is True and discrete_trace.get("t") == list(times)
                  and discrete_trace.get("y") == [0.0, 1.0, 1.5, 1.75],
                  "MCP step: G(z) personalizado conserva su Ts original")
            for num, den, expected_error in (
                ("1 basura", "1 2", "numerador"),
                ("[]", "1 2", "numerador"),
                ("1", "1 1e309", "denominador"),
                ("1", "1,,2", "denominador"),
                ("1", "[1 2", "denominador"),
                ("1", "0 0", "denominador no nulo"),
            ):
                invalid_coeffs = mcp.request("tools/call", {
                    "name": "control_analyze",
                    "arguments": {"num": num, "den": den, "mode": "step", "t_end": 0.25},
                })["result"]
                invalid_payload = json.loads(invalid_coeffs["content"][0]["text"])
                check(invalid_coeffs.get("isError") is True and invalid_payload.get("ok") is False
                      and expected_error in invalid_payload.get("error", "")
                      and not ({"tfString", "polesZeros", "response"} & invalid_payload.keys()),
                      f"MCP step: rechaza coeficientes incorrectos {num!r}/{den!r} sin gráfica sustituta")
            same_horizon = {"mode": "step", "t_end": 0.25}
            implicitly_curricular = mcp.call_tool("control_analyze", same_horizon)
            explicitly_curricular = mcp.call_tool("control_analyze", dict(same_horizon, plant="mass_spring_damper"))
            check(implicitly_curricular.get("ok") is True
                  and implicitly_curricular.get("response") == explicitly_curricular.get("response"),
                  "MCP step: omitir planta y coeficientes conserva la planta curricular predeterminada")
            denominator_default = mcp.call_tool("control_analyze", dict(same_horizon, num=" +1e0 "))
            default_explicit = mcp.call_tool("control_analyze", dict(same_horizon, num="[1]", den="[1,\t2;4]"))
            check(denominator_default.get("ok") is True
                  and denominator_default.get("response") == default_explicit.get("response"),
                  "MCP step: omitir denominador conserva [1 2 4] y la lista explícita equivalente")
            mat_r = mcp.call_tool("matlab_run_script", {"code_or_path": "s=tf('s'); G=1/(s+2); step(feedback(G*3,1));"})
            check(mat_r.get("ok") is True and mat_r.get("plotCount", 0) >= 1, "matlab_run_script inline OK")
            dsp_r = mcp.call_tool("dsp_analyze_signals", {"mode": "qpsk", "p1": 8.0, "p2": 2000})
            check(dsp_r.get("ok") is True and len(dsp_r.get("constellationI", [])) > 100, "dsp_analyze_signals(qpsk) OK")
            check(len(dsp_r.get("eyeTraces", [])) == 24 and len(dsp_r.get("eyeTime", [])) == 33 and
                  len(dsp_r.get("berCurveTheory", [])) == 9, "MCP QPSK: ojo y BER")
            fft_r = mcp.call_tool("dsp_analyze_signals", {"mode": "fft"})
            check(fft_r.get("ok") and len(fft_r["freqHz"]) == len(fft_r["psdLinearHz"]) ==
                  len(fft_r["psdDbHz"]) == len(fft_r["magLinear"]) > 100, "MCP FFT y PSD lineal/dB")
            tec_r = mcp.call_tool("dsp_analyze_signals", {"mode": "am_dsb_sc_tec"})
            check(tec_r.get("ok") and tec_r.get("lpfCutoffHz") == 75, "MCP AM-DSB-SC TEC: W*Ts")
            for kind in ("butterworth", "chebyshev1", "notch"):
                pair = mcp.call_tool("dsp_analyze_signals", {"mode": kind})
                check(pair.get("ok") and pair["mode"] == kind and len(pair["freqHz"]) ==
                      len(pair["digital"]["magDb"]) == len(pair["analog"]["phaseDeg"]) == 501,
                      f"MCP {kind}: filtros analogico y digital")
            em_r = mcp.call_tool("em_analyze_line_smith", {"mode": "line", "z0": 50.0, "r_load": 100.0, "x_load": 50.0})
            check(em_r.get("ok") is True and em_r.get("singleStub", {}).get("ok") is True, "em_analyze_line_smith + stub OK")
            vl_r = mcp.call_tool("verilog_simulate", {"source": "suma"})
            check(vl_r.get("ok") is True and vl_r.get("channelCount", 0) >= 3, "verilog_simulate(suma) OK")
            rv_r = mcp.call_tool("riscv_load_and_run", {"program": "fibonacci", "action": "run"})
            check(rv_r.get("ok") is True and "13" in str(rv_r.get("console", "")), "riscv_load_and_run(fibonacci) -> 13 OK")
            pv_r = mcp.call_tool("pv_sweep_curve", {"irradiance_wm2": 1000.0, "temp_c": 25.0})
            check(pv_r.get("ok") is True and pv_r.get("pmppW", 0.0) > 30.0, "pv_sweep_curve OK")
            ppg_r = mcp.call_tool("ads1115_ppg_simulate", {"target_bpm": 75.0})
            check(ppg_r.get("ok") is True and abs(ppg_r.get("estimatedBpm", 0.0) - 75.0) < 2.5, "ads1115_ppg_simulate(75) OK")

            # 3d. Nuevos motores multidominio avanzados via MCP en vivo
            from test_mcp_server import check_v4_routes
            check_v4_routes(mcp, tools, check, compare_headless=True)
            em3d_r = mcp.call_tool("v4_em3d_solve", {"mode": "fdtd", "er": 1.0})
            check(em3d_r.get("ok") is True and em3d_r.get("cflStable") is True and em3d_r.get("relErrorPct", 99.0) < 2.0,
                  f"v4_em3d_solve(fdtd) err={em3d_r.get('relErrorPct')}% OK")
            plc_r = mcp.call_tool("v4_plc_run", {"program_or_scenario": "motor_starter"})
            check(plc_r.get("ok") is True and plc_r.get("finalVars", {}).get("MOTOR_DELTA", 0.0) > 0.5,
                  "v4_plc_run(motor_starter) OK")
            gds_r = mcp.call_tool("v4_vlsi_tcad_gdsii", {"mode": "gdsii", "cell_name": "CMOS_INV_X1"})
            check(gds_r.get("ok") is True and gds_r.get("drcClean") is True and gds_r.get("lvsMatched") is True,
                  "v4_vlsi_tcad_gdsii(gdsii) DRC+LVS OK")
            pll_r = mcp.call_tool("v4_rf_ic_sim", {"kind": "pll"})
            check(pll_r.get("ok") is True and pll_r.get("locked") is True, "v4_rf_ic_sim(pll) locked OK")
            cad_r = mcp.call_tool("v4_cad_parametric_step", {"mode": "heatsink", "material": "Aluminum_6061", "fin_count": 12, "power_w": 15.0})
            check(cad_r.get("ok") is True and cad_r.get("stepCheck", {}).get("eulerValid") is True and cad_r.get("rThetaSaCW", 0.0) > 0.5,
                  f"v4_cad_parametric_step(heatsink) R_th={cad_r.get('rThetaSaCW')} C/W OK")
            arm_r = mcp.call_tool("arm_cortex_m_run", {"n_max": 10})
            check(arm_r.get("ok") is True and arm_r.get("r0") == 55 and arm_r.get("uartTx") == "OK\n",
                  "arm_cortex_m_run(10) r0=55 uart='OK\\n' OK")
            mem_r = mcp.call_tool("memory_hierarchy_sim", {"pattern": "sequential"})
            check(mem_r.get("ok") is True and mem_r.get("l1HitRatePct", 0.0) > 90.0,
                  f"memory_hierarchy_sim(sequential) L1={mem_r.get('l1HitRatePct')}% OK")
            ic741_r = mcp.call_tool("v4_fault_and_repair_tool", {"expand_ic": "LM741"})
            check(ic741_r.get("ok") is True and ic741_r.get("transistorCount", 0) == 20,
                  f"v4_fault_and_repair_tool(expand_ic=LM741) 20 BJT OK")

            # 3e. Nuevas herramientas KiCad PCB/huellas, EM 3D guía de ondas y Arduino IO via MCP en vivo
            fps_r = mcp.call_tool("list_kicad_footprints")
            check(fps_r.get("count", 0) >= 18, f"list_kicad_footprints expone {fps_r.get('count', 0)} huellas")
            mcp.call_tool("set_preset", {"preset_id": 8})
            sfp_r = mcp.call_tool("set_kicad_footprint", {
                "comp_id": "CP1",
                "footprint": "Capacitor_THT:CP_Radial_D10.0mm_P5.00mm"
            })
            check(sfp_r.get("updated") is True and sfp_r.get("instance_footprints", {}).get("CP1") == "Capacitor_THT:CP_Radial_D10.0mm_P5.00mm",
                  "set_kicad_footprint asigna huella explicita a CP1 en vivo")
            bad_fp = mcp.request("tools/call", {"name": "set_kicad_footprint", "arguments": {"comp_id": "CP1", "footprint": "BadLib:Nope"}})["result"]
            check(bool(bad_fp.get("isError")), "set_kicad_footprint rechaza huella invalida")
            pcb_path = td_p / "live_preset8.kicad_pcb"
            pcb_r = mcp.call_tool("export_kicad_pcb", {"path": str(pcb_path)})
            check(pcb_r.get("saved") is True and pcb_path.exists() and "(kicad_pcb" in pcb_path.read_text(encoding="utf-8"),
                  f"export_kicad_pcb genero {pcb_path.stat().st_size if pcb_path.exists() else 0} B")
            # Switching presets must clear stale instance footprints so KiCad/PCB exports keep working
            mcp.call_tool("set_preset", {"preset_id": 0})
            sch0_path = td_p / "live_preset0_after_switch.kicad_sch"
            pcb0_path = td_p / "live_preset0_after_switch.kicad_pcb"
            sch0_r = mcp.call_tool("export_kicad_schematic", {"path": str(sch0_path)})
            pcb0_r = mcp.call_tool("export_kicad_pcb", {"path": str(pcb0_path)})
            check(sch0_r.get("saved") is True and pcb0_r.get("saved") is True,
                  "Cambio de preset purga huellas obsoletas y export_kicad_schematic/pcb siguen funcionando")
            wg_pass = mcp.call_tool("v4_em3d_solve", {"mode": "waveguide"})
            wg_cut = mcp.call_tool("v4_em3d_solve", {"mode": "waveguide_cutoff"})
            check(wg_pass.get("ok") is True and wg_pass.get("measuredAttenDb", 99.0) < 2.0 and
                  wg_cut.get("ok") is True and wg_cut.get("measuredAttenDb", 0.0) > 15.0,
                  f"v4_em3d_solve waveguide ({wg_pass.get('measuredAttenDb')} dB) & cutoff ({wg_cut.get('measuredAttenDb')} dB) OK")
            pml_r = mcp.call_tool("v4_em3d_solve", {"mode": "pml"})
            fem_r = mcp.call_tool("v4_em3d_solve", {"mode": "fem_parallel_plate", "er": 2.0})
            check(pml_r.get("ok") is True and pml_r.get("pmlReflectionDb", 0.0) < -20.0 and
                  fem_r.get("ok") is True and fem_r.get("relErrorPct", 99.0) < 1.0,
                  f"v4_em3d_solve PML ({pml_r.get('pmlReflectionDb')} dB) & FEM 3D tet (err={fem_r.get('relErrorPct')}%) OK")
            p2 = mcp.call_tool("v4_em3d_solve", {"mode": "fem_coax_p2", "er": 4.4})
            check(p2.get("ok") is True and p2.get("mode") == "coax_3d_tet_p2"
                  and p2.get("nodeCount") == 1312 and p2.get("tetCount") == 640
                  and p2.get("pcgIterations", 0) > 0 and 0 <= p2["residualNorm"] < 1e-10
                  and abs(p2["capacitanceNumericalF"] * 1e12 / 4.4562219943 - 1.0) < .0025,
                  f"MCP Qt: FEM P2 coaxial, C={p2.get('capacitanceNumericalF')} F; residuo={p2.get('residualNorm')}")
            for er in (0.5, "4.4", True):
                p2_rejected = mcp.request("tools/call", {"name": "v4_em3d_solve",
                    "arguments": {"mode": "fem_coax_p2", "er": er}})["result"]
                check(p2_rejected.get("isError") is True, f"MCP Qt: FEM P2 rechaza εr inválido {er!r}")
            sens_r = mcp.call_tool("v4_sensor_sim", {"kind": "gps_nmea"})
            rob_r = mcp.call_tool("v4_robot_6dof", {"solve_ik": True, "tx_mm": 260.0, "ty_mm": 90.0, "tz_mm": 240.0})
            disp_r = mcp.call_tool("v4_display_sim", {"kind": "ws2812b"})
            vins_r = mcp.call_tool("v4_virtual_instrument", {"kind": "smu_4q", "p1": 5.0, "p2": 0.1})
            adv_r = mcp.call_tool("v4_advanced_device", {"kind": "tl431", "p1": 10000.0, "p2": 10000.0})
            tx_on = mcp.call_tool("set_transistor_level_ics", {"enabled": True})
            tx_off = mcp.call_tool("set_transistor_level_ics", {"enabled": False})
            check(sens_r.get("ok") is True and sens_r.get("metrics", {}).get("checksumValid") == 1.0 and
                  rob_r.get("ok") is True and rob_r.get("ikSolved") is True and
                  disp_r.get("ok") is True and vins_r.get("ok") is True and adv_r.get("ok") is True and
                  tx_on.get("transistor_level_ics") is True and tx_off.get("transistor_level_ics") is False,
                  "v4_sensor_sim / v4_robot_6dof / v4_display_sim / v4_virtual_instrument / v4_advanced_device / set_transistor_level_ics OK")
            pic_r = mcp.call_tool("v4_mcu_multiarch_run", {"arch": "pic16f84a", "param": 10})
            msp_r = mcp.call_tool("v4_mcu_multiarch_run", {"arch": "msp430g2553", "param": 10})
            nx_r = mcp.call_tool("v4_vhdl_fpga_run", {"mode": "nexys4ddr", "p1": 11.0, "p2": 5.0})
            b74_r = mcp.call_tool("v4_vhdl_fpga_run", {"mode": "74ls384n", "p1": -9.0, "p2": 7.0})
            gal_r = mcp.call_tool("v4_virtual_instrument", {"kind": "galvanometer", "p1": 1010.0, "p2": 100.0})
            sz2_r = mcp.call_tool("v4_virtual_instrument", {"kind": "aneng_sz02", "p1": 2.0, "p2": 1.0})
            mpx_r = mcp.call_tool("v4_sensor_sim", {"kind": "mpx5050dp", "p1": 16.0, "p2": 5.0})
            opt_r = mcp.call_tool("v4_subsystem_model", {"domain": "materials_advanced", "model": "optical_materials", "p1": 0.0, "p2": 587.56})
            bga_r = mcp.call_tool("v4_subsystem_model", {"domain": "workbench_tools", "model": "bga_reballing", "p1": 0.45, "p2": 0.80, "p3": 0.12})
            check(pic_r.get("ok") is True and pic_r.get("metrics", {}).get("wReg") == 55 and
                  msp_r.get("ok") is True and msp_r.get("metrics", {}).get("r5Sum") == 55 and
                  nx_r.get("ok") is True and nx_r.get("metrics", {}).get("leds16Sum") == 11 and nx_r.get("metrics", {}).get("timingMet") == 1 and
                  b74_r.get("ok") is True and b74_r.get("metrics", {}).get("product16") == -63 and b74_r.get("metrics", {}).get("isBoothMultiplierNotDff") == 1 and
                  gal_r.get("ok") is True and abs(gal_r.get("measurements", {}).get("galvCurrentMicroA", 0.0) + 11.281588) < 0.05 and
                  sz2_r.get("ok") is True and sz2_r.get("measurements", {}).get("trueRms") == 1 and sz2_r.get("measurements", {}).get("countsMax") == 9999 and
                  mpx_r.get("ok") is True and mpx_r.get("metrics", {}).get("educationalOnly") == 1 and mpx_r.get("metrics", {}).get("clinicallyValidated") == 0 and
                  opt_r.get("ok") is True and abs(opt_r.get("metrics", {}).get("refractiveIndex", 0.0) - 1.5168) < 0.002 and
                  bga_r.get("ok") is True and bga_r.get("metrics", {}).get("releasePass") == 1 and bga_r.get("metrics", {}).get("bridgeClearanceMm", 0.0) > 0.3,
                  "v4_mcu_multiarch_run / v4_vhdl_fpga_run / BOM instruments, sensors & subsystems en vivo OK")
            bad_mcu = mcp.request("tools/call", {"name": "v4_mcu_multiarch_run", "arguments": {"arch": "unknown_cpu_xyz"}})["result"]
            bad_fpga = mcp.request("tools/call", {"name": "v4_vhdl_fpga_run", "arguments": {"mode": "unknown_fpga_xyz"}})["result"]
            check(bool(bad_mcu.get("isError")) and bool(bad_fpga.get("isError")),
                  "v4_mcu_multiarch_run y v4_vhdl_fpga_run rechazan modos desconocidos en vivo")
            aio_r = mcp.call_tool("arduino_configure_io", {"aref_volts": 3.3, "lcd_i2c_addr": 0x3f, "uart_rx": "PING\n"})
            persisted_io = mcp.call_tool("arduino_get_state")
            check(all(abs(state.get("avr", {}).get("arefVolts", -1) - 3.3) < 1e-9
                      and state.get("actuators", {}).get("lcdI2cAddr") == 0x3f
                      and all(isinstance(state["actuators"].get(k), str) and len(state["actuators"][k]) == 16
                              for k in ("lcdLine0", "lcdLine1"))
                      for state in (aio_r, persisted_io)),
                  "arduino_configure_io aplica AREF 3.3 V y LCD 0x3f y conserva su estado en vivo")

            # 4. Configurar proveedor IA OpenAI-compat + 3 llaves en anillo rotador
            provs = mcp.call_tool("ai_list_providers")
            check(len(provs["providers"]) >= 17, f"ai_list_providers expone {len(provs['providers'])} proveedores")

            mcp.call_tool("ai_configure_provider", {
                "provider_id": "custom",
                "base_url": f"http://127.0.0.1:{mock_ai.port}/v1",
                "model": "mock-el2110-agent",
                "strategy": "failover",
                "set_active": True,
            })
            r_k1 = mcp.call_tool("ai_add_api_key", {"provider_id": "custom", "label": "key-1", "api_key": "sk-test-rate-limited-1111"})
            mcp.call_tool("ai_add_api_key", {"provider_id": "custom", "label": "key-2", "api_key": "sk-test-invalid-key-2222"})
            mcp.call_tool("ai_add_api_key", {"provider_id": "custom", "label": "key-3", "api_key": "sk-test-healthy-key-3333"})
            check("1111" in r_k1["masked_preview"] and "sk-test-rate-limited-1111" not in json.dumps(r_k1),
                  "ai_add_api_key enmascara la llave y nunca devuelve el secreto en claro")
            cfg_raw = ai_cfg_path.read_text(encoding="utf-8") if ai_cfg_path.exists() else ""
            check("sk-test-rate-limited-1111" not in cfg_raw and "sk-test-healthy-key-3333" not in cfg_raw,
                  "ai_providers.json no almacena ningun secreto en texto plano")

            # 5. OpenAI-compat: rota 429 (k1) -> 401 (k2) -> 200 tool_calls (k3)
            ai_res = mcp.call_tool("ai_run_agent_prompt", {
                "prompt": "Carga el circuito RC Paso 5V y activa el cotejo con ngspice-47",
                "provider_id": "custom",
                "max_steps": 4,
            })
            check(ai_res["ok"] is True and ai_res["key_label"] == "key-3" and len(ai_res["tool_trace"]) == 2,
                  f"Agente IA OpenAI-compat roto a {ai_res.get('key_label')} y ejecuto {len(ai_res.get('tool_trace', []))} herramientas")
            check(mock_ai.seen_auth[:3] == ["sk-test-rate-limited-1111", "sk-test-invalid-key-2222", "sk-test-healthy-key-3333"],
                  "Secuencia real de rotacion HTTP k1(429)->k2(401)->k3(200)")

            ring_st = mcp.call_tool("ai_key_ring_status", {"provider_id": "custom"})
            by_lbl = {k["label"]: k for k in ring_st["keys"]}
            check(by_lbl["key-1"]["cooling_down"] is True and by_lbl["key-2"]["cooling_down"] is True and by_lbl["key-3"]["cooling_down"] is False,
                  "KeyRing mantiene k1 y k2 en cooldown y k3 sana tras rotacion")

            st_after = mcp.call_tool("lab_state")
            check(st_after["state"]["preset_id"] == 13 and st_after["output"]["solver"]["within_1pct"] is True,
                  f"Agente interno cambio realmente lab_3d a Preset 13 + ngspice-47 ({st_after['output']['solver']['max_rel_pct']:.3f}%)")

            # 5b. Anthropic /v1/messages (tool_use + tool_result multi-turno)
            mcp.call_tool("ai_configure_provider", {
                "provider_id": "anthropic",
                "base_url": f"http://127.0.0.1:{mock_ai.port}/v1/messages",
                "model": "claude-mock",
                "strategy": "failover",
                "set_active": False,
            })
            mcp.call_tool("ai_add_api_key", {"provider_id": "anthropic", "label": "ant-1", "api_key": "sk-ant-mock-9999"})
            ant_res = mcp.call_tool("ai_run_agent_prompt", {
                "prompt": "Lista las practicas TEC EL-2110",
                "provider_id": "anthropic",
                "max_steps": 3,
            })
            check(ant_res["ok"] is True and mock_ai.anthropic_tool_result_ok and len(ant_res["tool_trace"]) == 1,
                  f"Protocolo Anthropic Messages multi-turno tool_use/tool_result OK: {ant_res.get('reply', '')[:60]}")

            # 5c. Google Gemini :generateContent (functionCall + functionResponse multi-turno)
            mcp.call_tool("ai_configure_provider", {
                "provider_id": "google",
                "base_url": f"http://127.0.0.1:{mock_ai.port}/v1beta",
                "model": "gemini-mock",
                "strategy": "failover",
                "set_active": False,
            })
            mcp.call_tool("ai_add_api_key", {"provider_id": "google", "label": "gem-1", "api_key": "AIzaMockKey8888"})
            gem_res = mcp.call_tool("ai_run_agent_prompt", {
                "prompt": "Resume el esquematico 2D",
                "provider_id": "google",
                "max_steps": 3,
            })
            check(gem_res["ok"] is True and mock_ai.gemini_fn_response_ok and len(gem_res["tool_trace"]) == 1,
                  f"Protocolo Gemini generateContent multi-turno functionCall/functionResponse OK: {gem_res.get('reply', '')[:60]}")

            # 5d. Azure OpenAI (?api-version=... preservado en WinHttpCrackUrl)
            mcp.call_tool("ai_configure_provider", {
                "provider_id": "azure",
                "base_url": f"http://127.0.0.1:{mock_ai.port}/openai/deployments/el2110/chat/completions?api-version=2024-10-21",
                "model": "el2110",
                "strategy": "failover",
                "set_active": False,
            })
            mcp.call_tool("ai_add_api_key", {"provider_id": "azure", "label": "az-1", "api_key": "azure-mock-key-7777"})
            az_res = mcp.call_tool("ai_run_agent_prompt", {
                "prompt": "Verifica Azure",
                "provider_id": "azure",
                "max_steps": 2,
            })
            check(az_res["ok"] is True and mock_ai.azure_query_preserved,
                  f"Protocolo Azure OpenAI preserva ?api-version=2024-10-21 OK")

            # 6. Abrir panel IA & MCP en vivo y capturar pantalla 3D real para auditoría visual
            mcp.call_tool("set_ui_config", {"ai_panel_open": True, "drawer_open": True, "dark_theme": False})
            time.sleep(0.35)
            EVID_DIR.mkdir(parents=True, exist_ok=True)
            cap = mcp.call_tool("capture_3d_viewport", {"path": str(EVID_SHOT)})
            check(cap["saved"] is True and EVID_SHOT.exists() and EVID_SHOT.stat().st_size > 50_000,
                  f"capture_3d_viewport genero {EVID_SHOT} ({EVID_SHOT.stat().st_size if EVID_SHOT.exists() else 0} B)")
        finally:
            if mcp:
                mcp.close()
            mock_ai.close()
            if gui.poll() is None:
                gui.terminate()
                try:
                    gui.wait(timeout=5)
                except Exception:
                    gui.kill()

    if fails:
        print(f"MCP LIVE BRIDGE FALLO: {fails} fallo(s)")
        return 1
    print("MCP LIVE BRIDGE: todas las pruebas pasaron OK")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
