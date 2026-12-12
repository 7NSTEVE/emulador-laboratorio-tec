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
EVID_SHOT = ROOT / "evidencias" / "simulador" / "mcp_live_ai_panel.png"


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
            [str(LAB_3D), "--control-port", str(live_port), "--ai-memory-vault", "--ai-config", str(ai_cfg_path)],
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
            }
            check(required <= names and len(names) >= 65, f"tools/list en vivo expone {len(names)} herramientas (>=65)")

            # 3. Control 100% de 3D + parámetros antes ignorados + undo/redo
            ctrls = mcp.call_tool("list_3d_controls")
            check(ctrls["count"] == 58, f"list_3d_controls enumera {ctrls['count']}/58 controles 3D")

            s_bnc = mcp.call_tool("activate_3d_control", {"control_id": "GDS_JACK_CH1", "delta_steps": 1})
            check(s_bnc["state"]["scope"]["probe1"] == "1x", f"activate_3d_control GDS_JACK_CH1 -> probe1={s_bnc['state']['scope']['probe1']}")

            # Verificar los 5 parámetros previamente ignorados (manual_fs, phase, duty, ch1_on, ch2_on)
            s_dmm = mcp.call_tool("set_dmm_mode", {"mode": "DCV", "manual_fs": 50.0})
            s_gen = mcp.call_tool("set_gen", {"wave": "square", "freq": 1234.5, "vpp": 4.5, "phase": 45.0, "duty": 0.3})
            s_psu = mcp.call_tool("set_psu", {"on": True, "ch1_on": True, "ch2_on": False})
            check(abs(s_dmm["state"]["dmm"]["manual_fs"] - 50.0) < 1e-6
                  and abs(s_gen["state"]["gen"]["phase"] - 45.0) < 1e-3
                  and abs(s_gen["state"]["gen"]["duty"] - 0.3) < 1e-3
                  and s_psu["state"]["psu"]["ch2_on"] is False,
                  "Los 5 parametros MCP (manual_fs, phase, duty, ch1_on, ch2_on) se propagan al estado fisico")

            s_empty = mcp.call_tool("clear_breadboard")
            check(len(s_empty["state"]["comps"]) == 0 and len(s_empty["state"]["wires"]) == 0,
                  "clear_breadboard en vivo limpia la protoboard 3D")

            mcp.call_tool("place_component", {"id": "R1", "kind": "R", "a": "H:4:1", "b": "H:4:6", "nominal": 1000.0})
            s_undo = mcp.call_tool("undo")
            s_redo = mcp.call_tool("redo")
            check(len(s_undo["state"]["comps"]) == 0 and len(s_redo["state"]["comps"]) == 1,
                  "undo/redo remotos por MCP sincronizan estado vivo 3D")

            # 3b. Nuevas herramientas Fases 6-8: 14 prácticas EL-2110, LM3914, KiCad 10, SVG, Arduino Uno
            labs_cat = mcp.call_tool("list_tec_labs")
            check(labs_cat["count"] == 14, f"list_tec_labs expone {labs_cat['count']} practicas oficiales TEC EL-2110")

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
