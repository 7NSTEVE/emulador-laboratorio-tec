#!/usr/bin/env python3
"""Pruebas de protocolo e integración para tools/lab_mcp_server.py."""
import json
import os
import subprocess
import sys
import tempfile

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
SERVER = os.path.join(ROOT, "tools", "lab_mcp_server.py")


class McpClient:
    def __init__(self):
        self.proc = subprocess.Popen(
            [sys.executable, SERVER],
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
        )
        self._id = 0

    def request(self, method, params=None):
        self._id += 1
        req = {"jsonrpc": "2.0", "id": self._id, "method": method, "params": params or {}}
        self.proc.stdin.write((json.dumps(req) + "\n").encode("utf-8"))
        self.proc.stdin.flush()
        line = self.proc.stdout.readline()
        if not line:
            raise RuntimeError(f"MCP EOF: {self.proc.stderr.read().decode('utf-8', 'replace')}")
        return json.loads(line.decode("utf-8"))

    def call_tool(self, name, arguments=None):
        r = self.request("tools/call", {"name": name, "arguments": arguments or {}})
        res = r["result"]
        if res.get("isError"):
            raise AssertionError(f"Tool {name} error: {res}")
        return json.loads(res["content"][0]["text"])

    def close(self):
        self.proc.stdin.close()
        self.proc.wait(timeout=10)


def main():
    cli = McpClient()
    fails = 0
    def check(cond, msg):
        nonlocal fails
        if not cond:
            print("FAIL:", msg)
            fails += 1
        else:
            print("OK  :", msg)

    try:
        init = cli.request("initialize")
        check(init["result"]["serverInfo"]["name"] == "tec-electronics-lab-mcp", "initialize serverInfo")
        tools = cli.request("tools/list")["result"]["tools"]
        names = {t["name"] for t in tools}
        check({"lab_state", "place_component", "set_probe", "read_screen", "audit_precision"} <= names,
              f"tools/list expone {len(names)} herramientas")

        inv = cli.call_tool("list_instruments")["instruments"]
        psu = next(x for x in inv if x["id"] == "gpe2323")
        hk = next(x for x in inv if x["id"] == "hdg3000b")
        check(psu["model"] == "GPE-2323" and "series" in hk["model"].lower(),
              "inventario confirma GPE-2323 y Hantek serie")

        audit = cli.call_tool("audit_precision")
        check(audit["all_passed"] is True and len(audit["checks"]) == 3,
              f"audit_precision 10V/1M/1M pasa: {audit['checks']}")

        # Flujo real (H01 + H05): con probe off, osciloscopio desconectado (=0V) y nodo teórico=5V; al conectar 1x cae a 3.333333V
        cli.call_tool("set_preset", {"preset_id": 0})
        cli.call_tool("set_dmm_mode", {"probes": "off"})
        m_off = cli.call_tool("set_probe", {"ch": 1, "mode": "off"})
        check(abs(m_off["circuit"]["node_mid_v"] - 5.0) < 1e-4 and abs(m_off["scope"]["ch1_dc"]) < 1e-9,
              f"H01 off via MCP -> node={m_off['circuit']['node_mid_v']:.4f}V scope={m_off['scope']['ch1_dc']:.4f}V")
        m = cli.call_tool("set_probe", {"ch": 1, "mode": "1x"})
        check(abs(m["scope"]["ch1_dc"] - 10.0 / 3.0) < 1e-4, f"sonda 1x via MCP -> {m['scope']['ch1_dc']:.6f} V")
        m_psu = cli.call_tool("set_psu", {"mode": "series", "voltage": 10.0})
        check(abs(m_psu["psu"]["series_vout"] - 20.0) < 0.05, f"H05 GPE-2323 series via MCP -> {m_psu['psu']['series_vout']:.4f} V")
        cli.call_tool("set_psu", {"mode": "indep", "voltage": 10.0})
        cli.call_tool("set_probe", {"ch": 1, "mode": "1x"})
        m_scr = cli.call_tool("read_screen", {"instrument": "scope"})
        check(os.path.exists(m_scr["image_path"]), f"read_screen genera {m_scr['image_path']}")

        # Cambiar componente + guardar/cargar proyecto
        with tempfile.TemporaryDirectory() as td:
            p = os.path.join(td, "proj.json")
            cli.call_tool("place_component", {"id": "R3", "kind": "R", "a": "H:4:6", "b": "H:4:11", "nominal": 1000000.0})
            m2 = cli.call_tool("measure")
            check(abs(m2["scope"]["ch1_dc"] - 2.5) < 1e-4, f"componente extra R3 en paralelo carga el nudo -> {m2['scope']['ch1_dc']:.4f} V")
            cli.call_tool("save_project", {"path": p})
            cli.call_tool("set_preset", {"preset_id": 1})
            m_load = cli.call_tool("load_project", {"path": p})
            check(abs(m_load["scope"]["ch1_dc"] - m2["scope"]["ch1_dc"]) < 1e-5, "save/load project preserva circuito exacto")
    finally:
        cli.close()

    if fails:
        print(f"RESUMEN MCP: {fails} fallo(s)")
        return 1
    print("RESUMEN MCP: todas las pruebas pasaron OK")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
