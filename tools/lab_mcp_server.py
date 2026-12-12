#!/usr/bin/env python3
"""Servidor MCP stdio (JSON-RPC 2.0) para el Emulador de Laboratorio de Electrónica TEC.

Regla arquitectónica:
  - El agente solo opera el laboratorio mediante controles físicos reales
    (protoboard, componentes, cables, sondas, perillas, botones, fuente GPE-2323, generador).
  - Ninguna herramienta puede sobrescribir lecturas ni saltarse el motor eléctrico C++
    (build/lab_cli.exe -> labengine).
  - El generador Hantek se reporta como serie HDG3000B (variante exacta pendiente de etiqueta trasera).
"""
from __future__ import annotations

import json
import os
import subprocess
import sys
import tempfile
import time
import urllib.error
import urllib.request
from pathlib import Path
from typing import Any

ROOT = Path(__file__).resolve().parent.parent
CLI = ROOT / "build" / "lab_cli.exe"
LAB_3D = ROOT / "build" / "lab_3d.exe"
TOOLS_DIR = ROOT / "tools"
SCR_OUT_DIR = ROOT / "evidencias" / "mcp_screens"
DISCOVERY_PATH = Path(os.environ.get("LOCALAPPDATA", str(Path.home()))) / "TEC_Lab_Emulator" / "live_instance.json"


class LiveGuiClient:
    """Puente HTTP JSON-RPC 2.0 hacia la instancia viva de build/lab_3d.exe (loopback 127.0.0.1)."""

    def __init__(self) -> None:
        self._explicit_url: str | None = os.environ.get("LAB_LIVE_URL") or None
        self._explicit_token: str | None = os.environ.get("LAB_LIVE_TOKEN") or None
        self._spawned: subprocess.Popen | None = None

    def _discover_info(self) -> tuple[str | None, str | None]:
        url = self._explicit_url
        tok = self._explicit_token
        if DISCOVERY_PATH.exists():
            try:
                data = json.loads(DISCOVERY_PATH.read_text(encoding="utf-8"))
                disc_url = str(data.get("url") or "")
                if not url and disc_url:
                    url = disc_url
                if not tok and data.get("token") and (not url or disc_url == url):
                    tok = str(data["token"])
            except Exception:
                pass
        return url, tok

    def _discover_url(self) -> str | None:
        return self._discover_info()[0]

    def _http_json(self, url: str, payload: dict[str, Any] | None = None, timeout: float = 15.0) -> dict[str, Any]:
        _, tok = self._discover_info()
        headers: dict[str, str] = {}
        if tok:
            headers["X-Lab-Token"] = tok
        if payload is None:
            req = urllib.request.Request(url, method="GET", headers=headers)
        else:
            raw = json.dumps(payload).encode("utf-8")
            headers["Content-Type"] = "application/json"
            req = urllib.request.Request(url, data=raw, method="POST", headers=headers)
        opener = urllib.request.build_opener(urllib.request.ProxyHandler({}))
        with opener.open(req, timeout=timeout) as resp:
            return json.loads(resp.read().decode("utf-8"))

    def health(self) -> dict[str, Any] | None:
        url = self._discover_url()
        if not url:
            return None
        hurl = url.rsplit("/", 1)[0] + "/health"
        try:
            return self._http_json(hurl, None, timeout=6.0)
        except Exception:
            return None

    def is_connected(self) -> bool:
        if self._explicit_url:
            return True
        return self.health() is not None

    def connect(self, url: str) -> dict[str, Any]:
        self._explicit_url = url.strip() or None
        h = self.health()
        if not h:
            raise RuntimeError(f"No se pudo conectar a lab_3d vivo en {url}")
        return {"connected": True, "url": self._discover_url(), "health": h}

    def launch(self, port: int = 18421, dark: bool = False, ai_memory_vault: bool = False) -> dict[str, Any]:
        if self.is_connected():
            return {"already_running": True, "url": self._discover_url(), "health": self.health()}
        if not LAB_3D.exists():
            raise RuntimeError(f"No existe {LAB_3D}")
        args = [str(LAB_3D), "--control-port", str(int(port))]
        if dark:
            args.append("--dark")
        if ai_memory_vault:
            args.append("--ai-memory-vault")
        self._spawned = subprocess.Popen(args, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
        deadline = time.monotonic() + 20.0
        while time.monotonic() < deadline:
            if self._spawned.poll() is not None:
                raise RuntimeError(f"lab_3d termino prematuramente ({self._spawned.returncode})")
            if port > 0:
                self._explicit_url = f"http://127.0.0.1:{port}/mcp"
            h = self.health()
            if h:
                return {"launched": True, "pid": self._spawned.pid, "url": self._discover_url(), "health": h}
            time.sleep(0.25)
        raise RuntimeError("Timeout esperando LIVE_MCP_READY de lab_3d.exe")

    def rpc(self, method: str, params: dict[str, Any] | None = None, timeout: float = 45.0) -> dict[str, Any]:
        url = self._discover_url()
        if not url:
            raise RuntimeError("No hay instancia viva de lab_3d.exe conectada")
        return self._http_json(url, {"jsonrpc": "2.0", "id": 1, "method": method, "params": params or {}}, timeout=timeout)

    def close(self) -> None:
        if self._spawned and self._spawned.poll() is None:
            self._spawned.terminate()
            try:
                self._spawned.wait(timeout=4)
            except Exception:
                self._spawned.kill()

INSTRUMENTS = [
    {
        "id": "gds1202b",
        "brand": "GW Instek",
        "model": "GDS-1202B",
        "status": "confirmed_in_photos",
        "kind": "oscilloscope",
        "specs": {
            "channels": 2,
            "bandwidth_mhz": 200,
            "sample_rate_gs": 1.0,
            "input_impedance": "1 MOhm // 14 pF (BNC desnudo); ~46 pF (sonda 1x + cable); 10 MOhm // 10 pF (10x)",
            "dimensions_mm": [384, 208, 127.3],
        },
        "controls": [
            "run_stop", "autoset", "single", "default", "measure_menu", "fft",
            "ch1_on", "ch2_on", "probe1", "probe2", "screen_attn1", "screen_attn2",
            "vdiv1", "vdiv2", "sdiv", "trig", "coupling1", "bw_limit",
        ],
    },
    {
        "id": "gdm8341",
        "brand": "GW Instek",
        "model": "GDM-8341",
        "status": "confirmed_in_photos",
        "kind": "multimeter",
        "specs": {
            "counts": 50000,
            "display": "Dual VFD",
            "voltage_input_ohms": "10 MOhm (11.1/10.1 MOhm según escala)",
            "current_shunts_ohms": {"le_5mA": 100.0, "50mA_to_500mA": 1.0, "5A_to_10A": 0.05},
            "dimensions_mm": [265, 107, 302],
        },
        "controls": ["mode", "manual_fs", "hold", "rel", "probe_r", "probe_b"],
    },
    {
        "id": "hdg3000b",
        "brand": "Hantek",
        "model": "HDG3000B series (exact variant unconfirmed)",
        "status": "series_confirmed_variant_pending",
        "kind": "function_generator",
        "specs": {
            "channels": 2,
            "output_impedance_ohms": 50.0,
            "dimensions_mm": [308, 110, 232],
            "waves": ["sine", "square", "triangle", "ramp", "noise"],
        },
        "controls": ["on", "wave", "freq", "vpp", "offset", "phase", "duty", "load50"],
    },
    {
        "id": "gpe2323",
        "brand": "GW Instek",
        "model": "GPE-2323",
        "status": "confirmed_in_el2110_refs",
        "kind": "power_supply",
        "specs": {
            "max_v": 32.0,
            "max_i": 3.0,
            "channels": 2,
            "dimensions_mm": [210.0, 155.0, 317.5],
        },
        "controls": ["on", "ch1_on", "ch2_on", "mode", "voltage", "ilimit", "ch2_voltage", "ch2_ilimit"],
    },
    {
        "id": "breadboard_mb102",
        "brand": "Twin-strip green-base MB-102",
        "model": "Dual 63x10 breadboard + 3 binding posts (Green/Blue/Yellow)",
        "status": "confirmed_in_photos",
        "kind": "protoboard",
    },
]


class LabSession:
    """Estado mutable del laboratorio respaldado por build/lab_cli.exe."""

    def __init__(self) -> None:
        self._state: dict[str, Any] = {}
        self._last_output: dict[str, Any] = {}
        self.set_preset(0)

    def _run_cli(self, state: dict[str, Any] | None = None, preset: int | None = None,
                 extra_args: list[str] | None = None) -> tuple[dict[str, Any], dict[str, Any]]:
        if not CLI.exists():
            raise RuntimeError(f"No existe el binario del motor: {CLI}")
        with tempfile.TemporaryDirectory() as td:
            td_p = Path(td)
            out_json = td_p / "out.json"
            state_out = td_p / "state_out.json"
            cmd = [str(CLI), "--out", str(out_json), "--state-out", str(state_out)]
            if state is not None:
                state_in = td_p / "state_in.json"
                state_in.write_text(json.dumps(state, indent=2), encoding="utf-8")
                cmd += ["--state-in", str(state_in)]
            elif preset is not None:
                cmd += ["--preset", str(preset)]
            if extra_args:
                cmd += extra_args
            cp = subprocess.run(cmd, capture_output=True, text=True)
            if cp.returncode != 0 and not out_json.exists():
                raise RuntimeError(f"lab_cli fallo ({cp.returncode}): {cp.stderr or cp.stdout}")
            out_data = json.loads(out_json.read_text(encoding="utf-8"))
            st_data = json.loads(state_out.read_text(encoding="utf-8"))
            return st_data, out_data

    def sync(self) -> dict[str, Any]:
        st_data, out_data = self._run_cli(state=self._state)
        self._state = st_data
        self._last_output = out_data
        return out_data

    def set_preset(self, preset_id: int) -> dict[str, Any]:
        st_data, out_data = self._run_cli(preset=int(preset_id))
        self._state = st_data
        self._last_output = out_data
        return out_data

    def state_snapshot(self) -> dict[str, Any]:
        return {"state": self._state, "output": self._last_output}

    def place_component(self, args: dict[str, Any]) -> dict[str, Any]:
        cid = str(args["id"])
        kind = str(args["kind"]).upper()
        if kind not in ("R", "C", "L", "D", "POT"):
            raise ValueError(f"Tipo no soportado: {kind}")
        comp = {
            "id": cid,
            "kind": kind,
            "a": str(args["a"]),
            "b": str(args["b"]),
            "nominal": float(args.get("nominal", 1000.0)),
            "tol_pct": float(args.get("tol_pct", 1.0)),
            "actual": float(args.get("actual", args.get("nominal", 1000.0))),
            "esr": float(args.get("esr", 0.2)),
            "pot_pos": float(args.get("pot_pos", 0.5)),
            "tag": str(args.get("tag", cid)),
        }
        comps = [c for c in self._state.get("comps", []) if c.get("id") != cid]
        comps.append(comp)
        self._state["comps"] = comps
        return self.sync()

    def remove_component(self, cid: str) -> dict[str, Any]:
        self._state["comps"] = [c for c in self._state.get("comps", []) if c.get("id") != cid]
        return self.sync()

    def connect_wire(self, args: dict[str, Any]) -> dict[str, Any]:
        wid = str(args.get("id") or f"W{len(self._state.get('wires', [])) + 1}")
        wire = {"id": wid, "a": str(args["a"]), "b": str(args["b"]), "color": int(args.get("color", 0))}
        wires = [w for w in self._state.get("wires", []) if w.get("id") != wid]
        wires.append(wire)
        self._state["wires"] = wires
        return self.sync()

    def set_probe(self, args: dict[str, Any]) -> dict[str, Any]:
        ch = int(args.get("ch", 1))
        if ch not in (1, 2):
            raise ValueError("ch debe ser 1 o 2")
        sc = self._state["scope"]
        if "mode" in args:
            mode = str(args["mode"])
            if mode not in ("off", "bnc", "1x", "10x"):
                raise ValueError("mode de sonda debe ser off, bnc, 1x o 10x")
            sc[f"probe{ch}"] = mode
        if "screen_attn" in args:
            attn = int(args["screen_attn"])
            if attn not in (1, 10):
                raise ValueError("screen_attn debe ser 1 o 10")
            sc[f"screen_attn{ch}"] = attn
        if "tip" in args:
            sc[f"tip{ch}"] = str(args["tip"])
        if "gnd" in args:
            sc[f"gnd{ch}"] = str(args["gnd"])
        return self.sync()

    def set_dmm_mode(self, args: dict[str, Any]) -> dict[str, Any]:
        dm = self._state["dmm"]
        for k, key in (("mode", "mode"), ("manual_fs", "manual_fs"), ("hold", "hold"),
                       ("rel", "rel"), ("probe_r", "probe_r"), ("probe_b", "probe_b")):
            if k in args:
                dm[key] = args[k]
        if args.get("probes") == "off":
            dm["probe_r"] = ""
            dm["probe_b"] = ""
        return self.sync()

    def set_gen(self, args: dict[str, Any]) -> dict[str, Any]:
        g = self._state["gen"]
        for k in ("on", "wave", "freq", "vpp", "offset", "phase", "duty", "load50"):
            if k in args:
                g[k] = args[k]
        return self.sync()

    def set_psu(self, args: dict[str, Any]) -> dict[str, Any]:
        p = self._state["psu"]
        if "on" in args:
            p["on"] = bool(args["on"])
        if "ch1_on" in args:
            p["ch1_on"] = bool(args["ch1_on"])
        if "ch2_on" in args:
            p["ch2_on"] = bool(args["ch2_on"])
        if "mode" in args:
            m = args["mode"]
            if isinstance(m, str):
                p["mode"] = {"indep": 0, "series": 1, "parallel": 2}.get(m.lower(), 0)
            else:
                p["mode"] = max(0, min(2, int(m)))
        if "voltage" in args:
            p["voltage"] = max(0.0, min(32.0, float(args["voltage"])))
        if "ilimit" in args:
            p["ilimit"] = max(0.01, min(3.2, float(args["ilimit"])))
        if "ch2_voltage" in args:
            p["ch2_voltage"] = max(0.0, min(32.0, float(args["ch2_voltage"])))
        if "ch2_ilimit" in args:
            p["ch2_ilimit"] = max(0.01, min(3.2, float(args["ch2_ilimit"])))
        return self.sync()

    def press_button(self, args: dict[str, Any]) -> dict[str, Any]:
        dev = str(args["device"]).lower()
        ctl = str(args["control"]).lower()
        sc = self._state["scope"]
        dm = self._state["dmm"]
        if dev in ("gds", "gds1202b", "scope"):
            if ctl == "run_stop":
                sc["run"] = not sc.get("run", True)
            elif ctl == "ch1":
                sc["ch1_on"] = not sc.get("ch1_on", True)
            elif ctl == "ch2":
                sc["ch2_on"] = not sc.get("ch2_on", False)
            elif ctl == "measure":
                sc["measure_menu"] = not sc.get("measure_menu", False)
            elif ctl == "fft":
                sc["fft_on"] = not sc.get("fft_on", False)
            elif ctl == "bw_limit":
                sc["bw_limit"] = not sc.get("bw_limit", False)
            elif ctl == "coupling1":
                sc["coupling1"] = (int(sc.get("coupling1", 0)) + 1) % 3
            elif ctl == "default":
                sc.update({"run": True, "vdiv1": 2.0, "vdiv2": 2.0, "sdiv": 0.001, "trig": 0.0,
                           "coupling1": 0, "bw_limit": False, "measure_menu": False, "fft_on": False})
            elif ctl == "autoset":
                out = self.sync()
                vpp = max(out["scope"].get("ch1_vpp", 0.5), abs(out["scope"].get("ch1_dc", 0.0)), 0.5)
                for vd in (0.05, 0.1, 0.2, 0.5, 1.0, 2.0, 5.0, 10.0):
                    if vd * 3.2 >= vpp:
                        sc["vdiv1"] = vd
                        break
            else:
                raise ValueError(f"Botón desconocido en GDS-1202B: {ctl}")
        elif dev in ("gdm", "gdm8341", "dmm"):
            if ctl in ("dcv", "acv", "dci", "aci", "ohm", "cont", "diode", "cap", "freq"):
                dm["mode"] = ctl.upper()
            elif ctl == "hold":
                dm["hold"] = not dm.get("hold", False)
            elif ctl == "rel":
                dm["rel"] = not dm.get("rel", False)
            elif ctl == "auto":
                dm["manual_fs"] = 0.0
            else:
                raise ValueError(f"Botón desconocido en GDM-8341: {ctl}")
        elif dev in ("hantek", "hdg3000b", "gen"):
            if ctl == "output1":
                self._state["gen"]["on"] = not self._state["gen"].get("on", True)
            elif ctl == "wave_next":
                ws = ["sine", "square", "triangle", "ramp", "noise"]
                cur = self._state["gen"].get("wave", "sine")
                self._state["gen"]["wave"] = ws[(ws.index(cur) + 1) % len(ws)] if cur in ws else "sine"
            else:
                raise ValueError(f"Botón desconocido en Hantek: {ctl}")
        elif dev in ("psu", "dc_psu", "gpe2323"):
            if ctl == "output":
                self._state["psu"]["on"] = not self._state["psu"].get("on", True)
            else:
                raise ValueError(f"Botón desconocido en GPE-2323: {ctl}")
        else:
            raise ValueError(f"Instrumento desconocido: {dev}")
        return self.sync()

    def turn_knob(self, args: dict[str, Any]) -> dict[str, Any]:
        dev = str(args["device"]).lower()
        ctl = str(args["control"]).lower()
        val = float(args["value"])
        if dev in ("gds", "gds1202b", "scope"):
            if ctl in ("vdiv1", "vdiv2", "sdiv", "trig"):
                self._state["scope"][ctl] = val
            else:
                raise ValueError(f"Perilla desconocida en GDS-1202B: {ctl}")
        elif dev in ("hantek", "hdg3000b", "gen"):
            if ctl in ("freq", "vpp", "offset", "phase", "duty"):
                self._state["gen"][ctl] = val
            else:
                raise ValueError(f"Perilla desconocida en Hantek: {ctl}")
        elif dev in ("psu", "dc_psu", "gpe2323"):
            if ctl in ("voltage", "ilimit", "ch2_voltage", "ch2_ilimit"):
                self._state["psu"][ctl] = val
            else:
                raise ValueError(f"Perilla desconocida en GPE-2323: {ctl}")
        else:
            raise ValueError(f"Instrumento desconocido: {dev}")
        return self.sync()

    def read_screen(self, instrument: str) -> dict[str, Any]:
        out = self.sync()
        SCR_OUT_DIR.mkdir(parents=True, exist_ok=True)
        inst = instrument.lower()
        with tempfile.TemporaryDirectory() as td:
            out_json = Path(td) / "out.json"
            out_json.write_text(json.dumps(out), encoding="utf-8")
            if inst in ("scope", "gds", "gds1202b"):
                png = SCR_OUT_DIR / "scope_screen.png"
                vdiv = float(self._state["scope"].get("vdiv1", 2.0))
                cmd = [sys.executable, str(TOOLS_DIR / "make_scope_screen.py"), str(out_json), str(png), str(vdiv)]
                if self._state["scope"].get("measure_menu"):
                    cmd.append("--menu")
                subprocess.run(cmd, check=True, capture_output=True)
                return {"instrument": "GDS-1202B", "image_path": str(png), "telemetry": out["scope"]}
            if inst in ("dmm", "gdm", "gdm8341"):
                png = SCR_OUT_DIR / "dmm_screen.png"
                subprocess.run([sys.executable, str(TOOLS_DIR / "make_dmm_screen.py"), str(out_json), str(png)],
                               check=True, capture_output=True)
                return {"instrument": "GDM-8341", "image_path": str(png), "telemetry": out["dmm"]}
            if inst in ("hantek", "hdg3000b", "gen"):
                png = SCR_OUT_DIR / "hantek_screen.png"
                subprocess.run([sys.executable, str(TOOLS_DIR / "make_hantek_screen.py"), str(out_json), str(png)],
                               check=True, capture_output=True)
                return {"instrument": "Hantek HDG3000B series", "image_path": str(png), "telemetry": out["gen"]}
            if inst in ("psu", "gpe", "gpe2323"):
                png = SCR_OUT_DIR / "psu_screen.png"
                subprocess.run([sys.executable, str(TOOLS_DIR / "make_psu_screen.py"), str(out_json), str(png)],
                               check=True, capture_output=True)
                return {"instrument": "GW Instek GPE-2323", "image_path": str(png), "telemetry": out["psu"]}
        raise ValueError(f"Instrumento sin pantalla: {instrument}")

    def set_solver_backend(self, backend: str) -> dict[str, Any]:
        b = str(backend).lower()
        if b not in ("mna", "ngspice", "crosscheck"):
            raise ValueError("backend debe ser mna, ngspice o crosscheck")
        self._state["solver_backend"] = b
        return self.sync()

    def clear_breadboard(self) -> dict[str, Any]:
        return self.set_preset(12)

    def disconnect_pin(self, cid: str, pin: str, disconnected: bool = True) -> dict[str, Any]:
        key = "pin_b_disc" if str(pin).upper() == "B" else "pin_a_disc"
        found = False
        for c in self._state.get("comps", []):
            if c.get("id") == cid:
                c[key] = bool(disconnected)
                found = True
        if not found:
            raise ValueError(f"Componente no encontrado: {cid}")
        return self.sync()

    def set_scope_math(self, mode: str) -> dict[str, Any]:
        mm = {"off": 0, "sub": 1, "ch1-ch2": 1, "add": 2, "ch1+ch2": 2}.get(str(mode).lower())
        if mm is None:
            raise ValueError("mode debe ser off, ch1-ch2 o ch1+ch2")
        self._state["scope"]["math_mode"] = mm
        return self.sync()

    def set_ground_isolator(self, isolated: bool) -> dict[str, Any]:
        self._state["scope"]["earth_isolated"] = bool(isolated)
        return self.sync()

    def export_spice_netlist(self, path: str) -> dict[str, Any]:
        p = Path(path)
        p.parent.mkdir(parents=True, exist_ok=True)
        self._run_cli(state=self._state, extra_args=["--export-spice", str(p)])
        return {"exported_spice": str(p), "bytes": p.stat().st_size}

    def export_scope_csv(self, path: str) -> dict[str, Any]:
        p = Path(path)
        p.parent.mkdir(parents=True, exist_ok=True)
        self._run_cli(state=self._state, extra_args=["--export-csv", str(p)])
        return {"exported_csv": str(p), "bytes": p.stat().st_size}

    def audit_precision(self) -> dict[str, Any]:
        # Auditoría independiente contra ecuaciones de Kirchhoff para divisor 10 V / 1 MOhm / 1 MOhm (H01 estricto)
        base_saved = json.loads(json.dumps(self._state))
        try:
            checks = []
            for probe, expected in (("off", 5.0), ("1x", 10.0 / 3.0), ("10x", 10.0 * (10.0 / 11.0) / (1.0 + 10.0 / 11.0))):
                self.set_preset(0)
                self.set_dmm_mode({"probes": "off"})
                out = self.set_probe({"ch": 1, "mode": probe})
                if probe == "off":
                    got_node = out["circuit"]["node_mid_v"]
                    got_scope = out["scope"]["ch1_dc"]
                    passed = abs(got_node - expected) < 1e-4 and (not out["scope"]["ch1_connected"]) and abs(got_scope) < 1e-9
                    checks.append({
                        "case": "divider_10V_1M_1M_probe_off",
                        "expected_node_v": round(expected, 6),
                        "measured_node_v": round(got_node, 6),
                        "expected_scope_in_v": 0.0,
                        "measured_scope_in_v": round(got_scope, 6),
                        "pass": passed,
                    })
                else:
                    got = out["scope"]["ch1_dc"]
                    checks.append({
                        "case": f"divider_10V_1M_1M_probe_{probe}",
                        "expected_v": round(expected, 6),
                        "measured_v": round(got, 6),
                        "abs_err_v": round(abs(got - expected), 9),
                        "pass": abs(got - expected) < 1e-4,
                    })
            return {"all_passed": all(c["pass"] for c in checks), "checks": checks}
        finally:
            self._state = base_saved
            self.sync()


TOOLS = [
    {"name": "lab_state", "description": "Devuelve estado físico actual de protoboard/instrumentos y última salida del solver C++.",
     "inputSchema": {"type": "object", "properties": {}, "additionalProperties": False}},
    {"name": "list_instruments", "description": "Lista los instrumentos modelados del laboratorio TEC con especificaciones y controles.",
     "inputSchema": {"type": "object", "properties": {}, "additionalProperties": False}},
    {"name": "set_preset", "description": "Carga uno de los presets del laboratorio (0..7; 5=mesa vacía, 6=RC 5V, 7=Lab 8).",
     "inputSchema": {"type": "object", "properties": {"preset_id": {"type": "integer", "minimum": 0, "maximum": 14}}, "required": ["preset_id"]}},
    {"name": "place_component", "description": "Coloca o actualiza un componente físico (R, C, L, D, POT) entre dos nodos del circuito.",
     "inputSchema": {"type": "object", "properties": {
         "id": {"type": "string"}, "kind": {"type": "string", "enum": ["R", "C", "L", "D", "POT"]},
         "a": {"type": "string"}, "b": {"type": "string"}, "nominal": {"type": "number"},
         "tol_pct": {"type": "number"}, "esr": {"type": "number"}, "pot_pos": {"type": "number"}},
         "required": ["id", "kind", "a", "b", "nominal"]}},
    {"name": "remove_component", "description": "Retira un componente de la protoboard por su id.",
     "inputSchema": {"type": "object", "properties": {"id": {"type": "string"}}, "required": ["id"]}},
    {"name": "connect_wire", "description": "Conecta un puente/cable entre dos nodos del circuito.",
     "inputSchema": {"type": "object", "properties": {
         "id": {"type": "string"}, "a": {"type": "string"}, "b": {"type": "string"}, "color": {"type": "integer"}},
         "required": ["a", "b"]}},
    {"name": "press_button", "description": "Pulsa un botón físico de GDS-1202B, GDM-8341, Hantek HDG3000B o GPE-2323.",
     "inputSchema": {"type": "object", "properties": {
         "device": {"type": "string"}, "control": {"type": "string"}}, "required": ["device", "control"]}},
    {"name": "turn_knob", "description": "Gira una perilla física a un valor calibrado (vdiv1, sdiv, trig, freq, vpp, voltage, ilimit, etc.).",
     "inputSchema": {"type": "object", "properties": {
         "device": {"type": "string"}, "control": {"type": "string"}, "value": {"type": "number"}},
         "required": ["device", "control", "value"]}},
    {"name": "set_probe", "description": "Conecta/cambia la sonda del osciloscopio (off/bnc/1x/10x) o su escala en pantalla (1/10).",
     "inputSchema": {"type": "object", "properties": {
         "ch": {"type": "integer", "enum": [1, 2]}, "mode": {"type": "string", "enum": ["off", "bnc", "1x", "10x"]},
         "screen_attn": {"type": "integer", "enum": [1, 10]}, "tip": {"type": "string"}, "gnd": {"type": "string"}},
         "required": ["ch"]}},
    {"name": "set_dmm_mode", "description": "Configura el multímetro GDM-8341 (modo, rango manual, hold, rel, puntas).",
     "inputSchema": {"type": "object", "properties": {
         "mode": {"type": "string"}, "manual_fs": {"type": "number"}, "hold": {"type": "boolean"},
         "rel": {"type": "boolean"}, "probes": {"type": "string", "enum": ["on", "off"]}}}},
    {"name": "set_gen", "description": "Configura el generador Hantek HDG3000B serie (onda, frecuencia, amplitud, offset, fase, 50 Ohm).",
     "inputSchema": {"type": "object", "properties": {
         "on": {"type": "boolean"}, "wave": {"type": "string"}, "freq": {"type": "number"},
         "vpp": {"type": "number"}, "offset": {"type": "number"}, "phase": {"type": "number"},
         "duty": {"type": "number"}, "load50": {"type": "boolean"}}}},
    {"name": "set_psu", "description": "Configura la fuente GW Instek GPE-2323 (salida, canales CH1/CH2, modo indep/series/parallel).",
     "inputSchema": {"type": "object", "properties": {
         "on": {"type": "boolean"}, "ch1_on": {"type": "boolean"}, "ch2_on": {"type": "boolean"},
         "mode": {"type": ["integer", "string"]},
         "voltage": {"type": "number"}, "ilimit": {"type": "number"},
         "ch2_voltage": {"type": "number"}, "ch2_ilimit": {"type": "number"}}}},
    {"name": "measure", "description": "Ejecuta el motor eléctrico C++ (MNA+BE) y devuelve todas las mediciones reales de los instrumentos.",
     "inputSchema": {"type": "object", "properties": {}, "additionalProperties": False}},
    {"name": "read_screen", "description": "Renderiza la pantalla actual de scope, dmm, hantek o psu en PNG y devuelve ruta + telemetría.",
     "inputSchema": {"type": "object", "properties": {"instrument": {"type": "string", "enum": ["scope", "dmm", "hantek", "psu"]}},
                     "required": ["instrument"]}},
    {"name": "save_project", "description": "Guarda el estado físico actual del circuito en un archivo JSON.",
     "inputSchema": {"type": "object", "properties": {"path": {"type": "string"}}, "required": ["path"]}},
    {"name": "load_project", "description": "Carga un estado físico guardado en JSON y recalcula el circuito.",
     "inputSchema": {"type": "object", "properties": {"path": {"type": "string"}}, "required": ["path"]}},
    {"name": "audit_precision", "description": "Audita la cadena metrológica (10V/1M/1M con carga de sonda) sin circularidad.",
     "inputSchema": {"type": "object", "properties": {}, "additionalProperties": False}},
    {"name": "set_solver_backend", "description": "Selecciona el motor eléctrico activo: mna, ngspice o crosscheck.",
     "inputSchema": {"type": "object", "properties": {"backend": {"type": "string", "enum": ["mna", "ngspice", "crosscheck"]}}, "required": ["backend"]}},
    {"name": "clear_breadboard", "description": "Vacía completamente la protoboard para montaje libre desde cero.",
     "inputSchema": {"type": "object", "properties": {}, "additionalProperties": False}},
    {"name": "disconnect_pin", "description": "Desconecta o reconecta individualmente la patilla A o B de un componente.",
     "inputSchema": {"type": "object", "properties": {"id": {"type": "string"}, "pin": {"type": "string", "enum": ["A", "B"]}, "disconnected": {"type": "boolean"}}, "required": ["id", "pin"]}},
    {"name": "set_scope_math", "description": "Configura el canal Math del GDS-1202B (off, ch1-ch2, ch1+ch2).",
     "inputSchema": {"type": "object", "properties": {"mode": {"type": "string", "enum": ["off", "ch1-ch2", "ch1+ch2"]}}, "required": ["mode"]}},
    {"name": "set_ground_isolator", "description": "Activa o desactiva el modelo de transformador de aislamiento / sonda diferencial del osciloscopio (nunca desconectar tierra PE física).",
     "inputSchema": {"type": "object", "properties": {"isolated": {"type": "boolean"}}, "required": ["isolated"]}},
    {"name": "export_spice_netlist", "description": "Exporta el circuito montado a una netlist SPICE estándar (.cir con .print tran).",
     "inputSchema": {"type": "object", "properties": {"path": {"type": "string"}}, "required": ["path"]}},
    {"name": "export_scope_csv", "description": "Exporta las trazas del osciloscopio (CH1, CH2, Math) a CSV.",
     "inputSchema": {"type": "object", "properties": {"path": {"type": "string"}}, "required": ["path"]}},
    {"name": "live_status", "description": "Informa si este servidor MCP está conectado a la ventana 3D viva (lab_3d.exe) o en modo headless (lab_cli.exe).",
     "inputSchema": {"type": "object", "properties": {}, "additionalProperties": False}},
    {"name": "connect_live_gui", "description": "Conecta el puente MCP a una instancia viva de lab_3d.exe en http://127.0.0.1:<puerto>/mcp.",
     "inputSchema": {"type": "object", "properties": {"url": {"type": "string"}}, "required": ["url"]}},
    {"name": "launch_live_gui", "description": "Lanza la aplicación 3D real (build/lab_3d.exe) con el puente MCP vivo y conecta automáticamente todas las herramientas.",
     "inputSchema": {"type": "object", "properties": {"port": {"type": "integer"}, "dark": {"type": "boolean"}, "ai_memory_vault": {"type": "boolean"}}}},
]


def dispatch_tool(session: LabSession, name: str, args: dict[str, Any]) -> Any:
    if name == "lab_state":
        return session.state_snapshot()
    if name == "list_instruments":
        return {"instruments": INSTRUMENTS}
    if name == "set_preset":
        return session.set_preset(int(args["preset_id"]))
    if name == "place_component":
        return session.place_component(args)
    if name == "remove_component":
        return session.remove_component(str(args["id"]))
    if name == "connect_wire":
        return session.connect_wire(args)
    if name == "press_button":
        return session.press_button(args)
    if name == "turn_knob":
        return session.turn_knob(args)
    if name == "set_probe":
        return session.set_probe(args)
    if name == "set_dmm_mode":
        return session.set_dmm_mode(args)
    if name == "set_gen":
        return session.set_gen(args)
    if name == "set_psu":
        return session.set_psu(args)
    if name == "measure":
        return session.sync()
    if name == "read_screen":
        return session.read_screen(str(args["instrument"]))
    if name == "save_project":
        p = Path(args["path"])
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_text(json.dumps(session._state, indent=2), encoding="utf-8")
        return {"saved": str(p)}
    if name == "load_project":
        p = Path(args["path"])
        session._state = json.loads(p.read_text(encoding="utf-8"))
        return session.sync()
    if name == "audit_precision":
        return session.audit_precision()
    if name == "set_solver_backend":
        return session.set_solver_backend(str(args["backend"]))
    if name == "clear_breadboard":
        return session.clear_breadboard()
    if name == "disconnect_pin":
        return session.disconnect_pin(str(args["id"]), str(args["pin"]), bool(args.get("disconnected", True)))
    if name == "set_scope_math":
        return session.set_scope_math(str(args["mode"]))
    if name == "set_ground_isolator":
        return session.set_ground_isolator(bool(args["isolated"]))
    if name == "export_spice_netlist":
        return session.export_spice_netlist(str(args["path"]))
    if name == "export_scope_csv":
        return session.export_scope_csv(str(args["path"]))
    raise ValueError(f"Herramienta desconocida: {name}")


def handle_rpc(session: LabSession, live: LiveGuiClient, req: dict[str, Any]) -> dict[str, Any] | None:
    rid = req.get("id")
    method = req.get("method", "")
    params = req.get("params") or {}

    if method == "notifications/initialized":
        return None
    if rid is None:
        return None

    try:
        if method == "initialize":
            result = {
                "protocolVersion": "2024-11-05",
                "capabilities": {"tools": {}},
                "serverInfo": {"name": "tec-electronics-lab-mcp", "version": "2.0.0"},
            }
        elif method == "ping":
            result = {}
        elif method == "tools/list":
            merged: dict[str, dict[str, Any]] = {t["name"]: t for t in TOOLS}
            if live.is_connected():
                try:
                    lr = live.rpc("tools/list")
                    for lt in lr.get("result", {}).get("tools", []):
                        merged[lt["name"]] = lt
                except Exception:
                    pass
            result = {"tools": list(merged.values())}
        elif method == "tools/call":
            tname = params.get("name", "")
            targs = params.get("arguments") or {}
            if tname == "live_status":
                h = live.health()
                payload = {"connected": h is not None, "url": live._discover_url(), "health": h,
                           "mode": "live_3d" if h else "headless_cli"}
                result = {"content": [{"type": "text", "text": json.dumps(payload, indent=2)}], "isError": False}
            elif tname == "connect_live_gui":
                payload = live.connect(str(targs["url"]))
                result = {"content": [{"type": "text", "text": json.dumps(payload, indent=2)}], "isError": False}
            elif tname == "launch_live_gui":
                payload = live.launch(int(targs.get("port", 18421)), bool(targs.get("dark", False)),
                                      bool(targs.get("ai_memory_vault", False)))
                result = {"content": [{"type": "text", "text": json.dumps(payload, indent=2)}], "isError": False}
            elif live.is_connected():
                lr = live.rpc("tools/call", {"name": tname, "arguments": targs})
                if "result" in lr:
                    result = lr["result"]
                else:
                    return {"jsonrpc": "2.0", "id": rid, "error": lr.get("error", {"code": -32000, "message": "Live RPC error"})}
            else:
                payload = dispatch_tool(session, tname, targs)
                result = {"content": [{"type": "text", "text": json.dumps(payload, indent=2)}], "isError": False}
        else:
            return {"jsonrpc": "2.0", "id": rid, "error": {"code": -32601, "message": f"Method not found: {method}"}}
        return {"jsonrpc": "2.0", "id": rid, "result": result}
    except Exception as exc:
        if method == "tools/call":
            return {"jsonrpc": "2.0", "id": rid,
                    "result": {"content": [{"type": "text", "text": f"ERROR: {exc}"}], "isError": True}}
        return {"jsonrpc": "2.0", "id": rid, "error": {"code": -32000, "message": str(exc)}}


def _read_message(stream) -> tuple[dict[str, Any] | None, bool]:
    """Lee un mensaje JSON-RPC por Content-Length o línea JSON; devuelve (msg, use_framing)."""
    while True:
        line = stream.readline()
        if not line:
            return None, False
        s = line.strip()
        if not s:
            continue
        if s.lower().startswith(b"content-length:"):
            length = int(s.split(b":", 1)[1].strip())
            while True:
                hdr = stream.readline()
                if not hdr or hdr.strip() == b"":
                    break
            body = stream.read(length)
            return json.loads(body.decode("utf-8")), True
        return json.loads(s.decode("utf-8")), False


def _write_message(stream, msg: dict[str, Any], use_framing: bool) -> None:
    raw = json.dumps(msg).encode("utf-8")
    if use_framing:
        stream.write(f"Content-Length: {len(raw)}\r\n\r\n".encode("ascii") + raw)
    else:
        stream.write(raw + b"\n")
    stream.flush()


def main() -> int:
    session = LabSession()
    live = LiveGuiClient()
    stdin = sys.stdin.buffer
    stdout = sys.stdout.buffer
    try:
        while True:
            req, framed = _read_message(stdin)
            if req is None:
                break
            resp = handle_rpc(session, live, req)
            if resp is not None:
                _write_message(stdout, resp, framed)
    finally:
        live.close()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
