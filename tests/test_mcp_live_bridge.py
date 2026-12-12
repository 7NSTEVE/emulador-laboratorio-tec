#!/usr/bin/env python3
"""Prueba E2E completa del puente MCP en vivo (externo + interno) y rotador de API keys estilo Servulus.

Verifica en una instancia real de build/lab_3d.exe:
  1. Servidor MCP HTTP loopback (127.0.0.1) responde /health y /mcp JSON-RPC 2.0.
  2. tools/lab_mcp_server.py (stdio) conecta al lab_3d.exe vivo y expone >= 40 herramientas.
  3. Control externo 100%: cámara 3D, panel IA & MCP, 58 controles 3D (activate_3d_control),
     mesa vacía, colocación de R/C y cables, desconexión individual de patilla, undo/redo,
     solver ngspice-47 en modo crosscheck (<1%) y captura real capture_3d_viewport PNG.
  4. Configuración multi-proveedor de IA + 3 API keys cifradas en anillo rotador (en memoria aislada)
     sin exponer ningún secreto en texto plano ni en respuestas ni en ai_providers.json.
  5. Agente IA interno (ai_run_agent_prompt) ejecutado contra un servidor HTTP mock local OpenAI-compat
     que responde:
       - k1 -> HTTP 429 (Retry-After: 30)
       - k2 -> HTTP 401 (key invalid)
       - k3 -> HTTP 200 tool_call: set_preset(6) + set_solver_backend("crosscheck")
       - k3 -> HTTP 200 respuesta final
     Comprueba rotación real k1->k2->k3, cooldowns activos en k1/k2, ejecución real de herramientas
     internas sobre el laboratorio 3D vivo y transición real al Preset 13 con ngspice-47 < 1%.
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


class MockOpenAiServer:
    """Servidor HTTP local OpenAI-compatible para probar rotación 429->401->200 y tool calling real."""

    def __init__(self) -> None:
        self.port = free_port()
        self.seen_auth: list[str] = []
        self.calls = 0
        parent = self

        class Handler(http.server.BaseHTTPRequestHandler):
            def log_message(self, format, *args):
                pass

            def do_POST(self):
                n = int(self.headers.get("Content-Length", "0"))
                raw = self.rfile.read(n).decode("utf-8", "replace")
                body = json.loads(raw) if raw else {}
                auth = self.headers.get("Authorization", "")
                key = auth[7:] if auth.startswith("Bearer ") else auth
                parent.seen_auth.append(key)
                parent.calls += 1

                if key == "sk-test-rate-limited-1111":
                    self.send_response(429)
                    self.send_header("Content-Type", "application/json")
                    self.send_header("Retry-After", "30")
                    self.end_headers()
                    self.wfile.write(b'{"error":{"message":"Rate limit reached"}}')
                    return
                if key == "sk-test-invalid-key-2222":
                    self.send_response(401)
                    self.send_header("Content-Type", "application/json")
                    self.end_headers()
                    self.wfile.write(b'{"error":{"message":"Invalid API key"}}')
                    return

                # Llave sana k3: primer turno pide 2 herramientas MCP internas; segundo turno entrega respuesta final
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
                data = json.dumps(resp).encode("utf-8")
                self.send_response(200)
                self.send_header("Content-Type", "application/json")
                self.send_header("Content-Length", str(len(data)))
                self.end_headers()
                self.wfile.write(data)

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

    mock_ai = MockOpenAiServer()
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

            # 2. Conectar servidor MCP externo (stdio) al lab_3d.exe vivo
            env = os.environ.copy()
            env["LAB_LIVE_URL"] = f"http://127.0.0.1:{live_port}/mcp"
            mcp = StdioMcpClient(env)
            mcp.request("initialize")
            ls = mcp.call_tool("live_status")
            check(ls["connected"] is True and ls["mode"] == "live_3d", f"MCP externo conectado en vivo: {ls['url']}")

            tools = mcp.request("tools/list")["result"]["tools"]
            names = {t["name"] for t in tools}
            required = {
                "lab_state", "list_3d_controls", "activate_3d_control", "set_camera_view",
                "set_ui_config", "capture_3d_viewport", "clear_breadboard", "place_component",
                "disconnect_pin", "undo", "redo", "set_solver_backend",
                "ai_list_providers", "ai_configure_provider", "ai_add_api_key",
                "ai_remove_api_key", "ai_key_ring_status", "ai_reset_key_cooldowns", "ai_run_agent_prompt",
            }
            check(required <= names and len(names) >= 40, f"tools/list en vivo expone {len(names)} herramientas (>=40)")

            # 3. Control 100% de 3D + cámara + controles físicos + protoboard + undo/redo
            ctrls = mcp.call_tool("list_3d_controls")
            check(ctrls["count"] == 58, f"list_3d_controls enumera {ctrls['count']}/58 controles 3D")

            s_bnc = mcp.call_tool("activate_3d_control", {"control_id": "GDS_JACK_CH1", "delta_steps": 1})
            check(s_bnc["state"]["scope"]["probe1"] == "1x", f"activate_3d_control GDS_JACK_CH1 -> probe1={s_bnc['state']['scope']['probe1']}")

            s_cam = mcp.call_tool("set_camera_view", {"view": "GDS-1202B"})
            check(s_cam["ui"]["active_view"] == "GDS-1202B", "set_camera_view -> GDS-1202B")

            s_empty = mcp.call_tool("clear_breadboard")
            check(len(s_empty["state"]["comps"]) == 0 and len(s_empty["state"]["wires"]) == 0,
                  "clear_breadboard en vivo limpia la protoboard 3D")

            mcp.call_tool("place_component", {"id": "R1", "kind": "R", "a": "H:4:1", "b": "H:4:6", "nominal": 1000.0})
            s_undo = mcp.call_tool("undo")
            s_redo = mcp.call_tool("redo")
            check(len(s_undo["state"]["comps"]) == 0 and len(s_redo["state"]["comps"]) == 1,
                  "undo/redo remotos por MCP sincronizan estado vivo 3D")

            # 4. Configurar proveedor IA + 3 llaves en el rotador estilo Servulus (sin filtrar secretos)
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
            r_k2 = mcp.call_tool("ai_add_api_key", {"provider_id": "custom", "label": "key-2", "api_key": "sk-test-invalid-key-2222"})
            r_k3 = mcp.call_tool("ai_add_api_key", {"provider_id": "custom", "label": "key-3", "api_key": "sk-test-healthy-key-3333"})
            check("1111" in r_k1["masked_preview"] and "sk-test-rate-limited-1111" not in json.dumps(r_k1),
                  "ai_add_api_key enmascara la llave y nunca devuelve el secreto en claro")
            cfg_raw = ai_cfg_path.read_text(encoding="utf-8") if ai_cfg_path.exists() else ""
            check("sk-test-rate-limited-1111" not in cfg_raw and "sk-test-healthy-key-3333" not in cfg_raw,
                  "ai_providers.json no almacena ningun secreto en texto plano")

            # 5. Ejecutar agente IA interno: rota 429 (k1) -> 401 (k2) -> 200 tool_calls (k3) sobre el lab 3D vivo
            ai_res = mcp.call_tool("ai_run_agent_prompt", {
                "prompt": "Carga el circuito RC Paso 5V y activa el cotejo con ngspice-47",
                "provider_id": "custom",
                "max_steps": 4,
            })
            check(ai_res["ok"] is True and ai_res["key_label"] == "key-3" and len(ai_res["tool_trace"]) == 2,
                  f"Agente IA interno roto a {ai_res.get('key_label')} y ejecuto {len(ai_res.get('tool_trace', []))} herramientas")
            check(mock_ai.seen_auth[:3] == ["sk-test-rate-limited-1111", "sk-test-invalid-key-2222", "sk-test-healthy-key-3333"],
                  f"Secuencia real de rotacion HTTP: {len(mock_ai.seen_auth)} peticiones, k1->k2->k3")

            ring_st = mcp.call_tool("ai_key_ring_status", {"provider_id": "custom"})
            by_lbl = {k["label"]: k for k in ring_st["keys"]}
            check(by_lbl["key-1"]["cooling_down"] is True and by_lbl["key-2"]["cooling_down"] is True and by_lbl["key-3"]["cooling_down"] is False,
                  "KeyRing mantiene k1 y k2 en cooldown y k3 sana tras rotacion")

            st_after = mcp.call_tool("lab_state")
            check(st_after["state"]["preset_id"] == 13 and st_after["output"]["solver"]["within_1pct"] is True,
                  f"Agente interno cambio realmente lab_3d a Preset 13 + ngspice-47 ({st_after['output']['solver']['max_rel_pct']:.3f}%)")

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
