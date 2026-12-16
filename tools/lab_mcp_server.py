#!/usr/bin/env python3
"""Servidor MCP stdio (JSON-RPC 2.0) para el Emulador de Laboratorio de Electrónica.

Regla arquitectónica:
  - El agente solo opera el laboratorio mediante controles físicos reales
    (protoboard, componentes, cables, sondas, perillas, botones, fuente GPE-2323, generador).
  - Ninguna herramienta puede sobrescribir lecturas ni saltarse el motor eléctrico C++
    (build/lab_cli.exe -> labengine).
  - El generador Hantek se reporta como serie HDG3000B (variante exacta pendiente de etiqueta trasera).
"""
from __future__ import annotations

import argparse
import json
import math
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
# A portable installation places the executables beside tools/, not in build/.
BIN = ROOT if (ROOT / "lab_cli.exe").is_file() else ROOT / "build"
CLI = BIN / "lab_cli.exe"
LAB_3D = BIN / "lab_3d.exe"
TOOLS_DIR = ROOT / "tools"
SCR_OUT_DIR = Path(os.environ.get("LAB_TEST_EVIDENCE_DIR", ROOT / "evidencias" / "mcp_screens"))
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
            "current_shunts_ohms": {"le_5mA": 100.0, "50mA_to_500mA": 1.0, "5A_to_12A": 0.01},
            "dimensions_mm": [265, 107, 302],
        },
        "controls": ["mode", "manual_fs", "hold", "rel", "minmax", "rate", "jack", "probe_r", "probe_b"],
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
            "waves": ["sine", "square", "triangle", "ramp", "pulse", "noise", "arb", "harmonic", "dc"],
        },
        "controls": ["channel", "on", "wave", "freq", "vpp", "offset", "phase", "duty", "load50", "mod_mode", "sweep_on", "burst_on", "sync_out"],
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
        # Editing a value or moving the terminals must not silently turn a
        # 5 W part into a 1/4 W part. A replacement of another kind, however,
        # must not inherit the old package or thermal rating.
        previous = next((item for item in self._state.get("comps", [])
                         if item["id"] == cid and item["kind"] == kind), {})
        subtype = args.get("subtype", previous.get("subtype", ""))
        watts = args.get("rated_power_w", previous.get("rated_power_w", 0.25))
        if not isinstance(subtype, str):
            raise ValueError("subtype debe ser texto")
        if type(watts) not in (float, int) or not 0.001 <= watts <= 1000.0:
            raise ValueError("rated_power_w debe estar entre 0.001 y 1000 W")
        comp = {
            "id": cid,
            "kind": kind,
            "subtype": subtype,
            "rated_power_w": float(watts),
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
        # Same reference convention as the live controls: keep the source
        # unchanged unless the client explicitly sets amplitude or offset.
        if "load50" in args and args["load50"] != g["load50"]:
            ratio = 0.5 if args["load50"] else 2.0
            for key in ("vpp", "offset"):
                if key not in args:
                    g[key] *= ratio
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
            p["ilimit"] = max(0.01, min(3.0, float(args["ilimit"])))
        if "ch2_voltage" in args:
            p["ch2_voltage"] = max(0.0, min(32.0, float(args["ch2_voltage"])))
        if "ch2_ilimit" in args:
            p["ch2_ilimit"] = max(0.01, min(3.0, float(args["ch2_ilimit"])))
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
            elif ctl == "coupling2":
                sc["coupling2"] = (int(sc.get("coupling2", 0)) + 1) % 3
            elif ctl == "invert1":
                sc["invert1"] = not sc.get("invert1", False)
            elif ctl == "invert2":
                sc["invert2"] = not sc.get("invert2", False)
            elif ctl == "acquire":
                sc["acq_mode"] = (int(sc.get("acq_mode", 0)) + 1) % 4
            elif ctl == "math":
                sc["math_mode"] = (int(sc.get("math_mode", 0)) + 1) % 5
            elif ctl == "default":
                sc.update({"run": True, "vdiv1": 2.0, "vdiv2": 2.0, "sdiv": 0.001, "trig": 0.0,
                           "coupling1": 0, "coupling2": 0, "bw_limit": False, "measure_menu": False, "fft_on": False})
            elif ctl == "autoset":
                out = self.sync()
                vpp = max(out["scope"].get("ch1_vpp", 0.5), abs(out["scope"].get("ch1_dc", 0.0)), 0.5)
                for vd in (0.05, 0.1, 0.2, 0.5, 1.0, 2.0, 5.0, 10.0):
                    if vd * 3.2 >= vpp:
                        sc["vdiv1"] = vd
                        break
            else:
                raise ValueError(f"Botón desconocido en GDS-1202B (headless): {ctl}")
        elif dev in ("gdm", "gdm8341", "dmm"):
            if ctl in ("dcv", "acv", "dci", "aci", "ohm", "cont", "diode", "cap", "freq", "period", "dbm", "dcacv", "dcaci"):
                dm["mode"] = ctl.upper()
            elif ctl == "hold":
                dm["hold"] = not dm.get("hold", False)
            elif ctl == "rel":
                dm["rel"] = not dm.get("rel", False)
            elif ctl == "auto":
                dm["manual_fs"] = 0.0
            elif ctl == "jack_v":
                dm["low_jack"] = False
                dm["high_jack"] = False
            elif ctl == "jack_ma":
                dm["low_jack"] = True
                dm["high_jack"] = False
            elif ctl == "jack_12a":
                dm["low_jack"] = False
                dm["high_jack"] = True
            else:
                raise ValueError(f"Botón desconocido en GDM-8341 (headless): {ctl}")
        elif dev in ("hantek", "hdg3000b", "gen"):
            if ctl == "output1":
                self._state["gen"]["on"] = not self._state["gen"].get("on", True)
            elif ctl == "output2":
                self._state.setdefault("gen2", {})["on"] = not self._state.get("gen2", {}).get("on", False)
            elif ctl in ("wave_next", "wave"):
                ws = ["sine", "square", "triangle", "ramp", "pulse", "noise", "arb", "harmonic", "dc"]
                cur = self._state["gen"].get("wave", "sine")
                self._state["gen"]["wave"] = ws[(ws.index(cur) + 1) % len(ws)] if cur in ws else "sine"
            elif ctl == "mod":
                cur = self._state["gen"].get("mod_mode", "none")
                self._state["gen"]["mod_mode"] = "am" if cur == "none" else "none"
            elif ctl == "sweep":
                self._state["gen"]["sweep_on"] = not self._state["gen"].get("sweep_on", False)
            elif ctl == "burst":
                self._state["gen"]["burst_on"] = not self._state["gen"].get("burst_on", False)
            else:
                raise ValueError(f"Botón desconocido en Hantek (headless): {ctl}")
        elif dev in ("psu", "dc_psu", "gpe2323"):
            if ctl == "output":
                self._state["psu"]["on"] = not self._state["psu"].get("on", True)
            elif ctl == "indep":
                self._state["psu"]["mode"] = 0
                self._state["psu"]["on"] = False
            elif ctl == "series":
                self._state["psu"]["mode"] = 1
                self._state["psu"]["on"] = False
            elif ctl == "parallel":
                self._state["psu"]["mode"] = 2
                self._state["psu"]["on"] = False
            else:
                raise ValueError(f"Botón desconocido en GPE-2323 (headless): {ctl}")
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
        mm = {"off": 0, "sub": 1, "ch1-ch2": 1, "add": 2, "ch1+ch2": 2,
              "mul": 3, "ch1*ch2": 3, "div": 4, "ch1/ch2": 4}.get(str(mode).lower())
        if mm is None:
            raise ValueError("mode debe ser off, ch1-ch2, ch1+ch2, ch1*ch2 o ch1/ch2")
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
    {"name":"external_xyce_divider","description":"Independent DC divider sweep using the installed XyceNF serial reference; does not change live bench readings.","inputSchema":{"type":"object","properties":{"r1_ohm":{"type":"number","minimum":1,"maximum":1e9},"r2_ohm":{"type":"number","minimum":1,"maximum":1e9}},"required":["r1_ohm","r2_ohm"],"additionalProperties":False}},
    {"name":"external_openems_waveguide","description":"Independent ideal WR42 TE10 FDTD simulation via openEMS, not live bench acquisition.","inputSchema":{"type":"object","properties":{"frequency_hz":{"type":"number","minimum":2e10,"maximum":2.6e10}},"required":["frequency_hz"],"additionalProperties":False}},
    {"name":"external_modelica_decay","description":"Independent first order ODE simulation via OpenModelica, not live circuit co-simulation.","inputSchema":{"type":"object","properties":{"tau_s":{"type":"number","minimum":1e-6,"maximum":1000},"initial":{"type":"number","minimum":-1e6,"maximum":1e6},"stop_s":{"type":"number","minimum":1e-6,"maximum":10000}},"required":["tau_s","initial","stop_s"],"additionalProperties":False}},
    {"name": "external_simavr_add", "description": "Execute a controlled AVR addition on ATmega328P using simavr in WSL, independent of the live bench.",
     "inputSchema": {"type":"object","properties":{"a":{"type":"integer","minimum":0,"maximum":255},"b":{"type":"integer","minimum":0,"maximum":255}},"required":["a","b"],"additionalProperties":False}},
    {"name": "external_sigrok_uart", "description": "Decode supplied UART 8N1 sampled logic with libsigrokdecode; not live instrument acquisition.",
     "inputSchema": {"type":"object","properties":{"samples":{"type":"array","minItems":16,"maxItems":262144,"items":{"type":"integer","enum":[0,1]}},"sample_rate_hz":{"type":"integer","minimum":400,"maximum":100000000},"baudrate":{"type":"integer","minimum":50,"maximum":3000000},"expected":{"type":"array","maxItems":8192,"items":{"type":"integer","minimum":0,"maximum":255}}},"required":["samples","sample_rate_hz","baudrate"],"additionalProperties":False}},
    {"name": "external_verilator_adder", "description": "Compile and simulate a generated unsigned adder RTL with Verilator in Ubuntu WSL; not an arbitrary HDL execution route.",
     "inputSchema": {"type": "object", "properties": {
         "width": {"type": "integer", "minimum": 1, "maximum": 32},
         "a": {"type": "integer", "minimum": 0, "maximum": 4294967295},
         "b": {"type": "integer", "minimum": 0, "maximum": 4294967295}},
         "required": ["width", "a", "b"], "additionalProperties": False}},
    {"name": "external_fftw_spectrum", "description": "Independent FFTW spectrum of explicitly supplied samples; not a reading from the live oscilloscope.",
     "inputSchema": {"type": "object", "properties": {
         "samples": {"type": "array", "minItems": 4, "maxItems": 65536, "items": {"type": "number", "minimum": -1e100, "maximum": 1e100}},
         "sample_rate_hz": {"type": "number", "minimum": 1e-9, "maximum": 1e15},
         "window": {"type": "string", "enum": ["rectangular", "hann"]}},
         "required": ["samples", "sample_rate_hz"], "additionalProperties": False}},
    {"name": "external_fritzing_part", "description": "Read a specific installed Fritzing FZP catalog entry, its pin references and SVG assets; not a 3D model or simulated component.",
     "inputSchema": {"type": "object", "properties": {
         "part": {"type": "string", "maxLength": 512, "description": "Catalog-relative path such as core/resistor.fzp"}},
         "required": ["part"], "additionalProperties": False}},
    {"name": "external_devsim_plate", "description": "Independent DEVSIM 1D dielectric solve in SI units; does not change the live bench or its readings.",
     "inputSchema": {"type": "object", "properties": {
         "length_m": {"type": "number", "minimum": 1e-9, "maximum": 1},
         "area_m2": {"type": "number", "minimum": 1e-16, "maximum": 1},
         "relative_permittivity": {"type": "number", "minimum": 1, "maximum": 10000},
         "voltage_V": {"type": "number", "minimum": -10000, "maximum": 10000},
         "cells": {"type": "integer", "minimum": 4, "maximum": 1000}},
         "required": ["length_m", "area_m2", "relative_permittivity", "voltage_V"], "additionalProperties": False}},
    {"name": "external_renode_thumb", "description": "Independent bounded STM32F4 Thumb execution in virtual SRAM; no live bench or host execution.",
     "inputSchema": {"type": "object", "properties": {
         "halfwords": {"type": "array", "minItems": 1, "maxItems": 128, "items": {"type": "integer", "minimum": 0, "maximum": 65535}},
         "steps": {"type": "integer", "minimum": 1, "maximum": 256},
         "expected_r0": {"type": "integer", "minimum": 0, "maximum": 4294967295}},
         "required": ["halfwords", "steps"], "additionalProperties": False}},
    {"name": "lab_state", "description": "Devuelve estado físico actual de protoboard/instrumentos y última salida del solver C++.",
     "inputSchema": {"type": "object", "properties": {}, "additionalProperties": False}},
    {"name": "list_instruments", "description": "Lista los instrumentos modelados del laboratorio de electrónica con especificaciones y controles.",
     "inputSchema": {"type": "object", "properties": {}, "additionalProperties": False}},
    {"name": "set_preset", "description": "Carga uno de los presets del laboratorio (0..14; 5=dos cargas de 50 Ω, 10=RC Lab 8 (fig. 1), 12=mesa vacía, 13=escalón RC 5 V, 14=Lab 8 completo).",
     "inputSchema": {"type": "object", "properties": {"preset_id": {"type": "integer", "minimum": 0, "maximum": 14}}, "required": ["preset_id"]}},
    {"name": "place_component", "description": "Coloca o actualiza un componente físico (R, C, L, D, POT) entre dos nodos del circuito.",
     "inputSchema": {"type": "object", "properties": {
         "id": {"type": "string"}, "kind": {"type": "string", "enum": ["R", "C", "L", "D", "POT"]},
         "a": {"type": "string"}, "b": {"type": "string"}, "nominal": {"type": "number"},
         "tol_pct": {"type": "number"}, "esr": {"type": "number"}, "pot_pos": {"type": "number"},
         "subtype": {"type": "string"}, "rated_power_w": {"type": "number", "minimum": 0.001, "maximum": 1000.0}},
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
    {"name": "set_gen", "description": "Configura el generador Hantek HDG3000B serie (onda, frecuencia, amplitud, offset, fase, referencia HighZ o 50 Ω).",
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
    {"name": "set_scope_math", "description": "Configura el canal Math del GDS-1202B (off, ch1-ch2, ch1+ch2, ch1*ch2, ch1/ch2).",
     "inputSchema": {"type": "object", "properties": {"mode": {"type": "string", "enum": ["off", "ch1-ch2", "ch1+ch2", "ch1*ch2", "ch1/ch2"]}}, "required": ["mode"]}},
    {"name": "firmware_touch", "description": "Envía un toque táctil (x 0..479, y 0..319) a la pantalla 480x320 de NanoVNA-H4 o tinySA Ultra (requiere GUI 3D en vivo).",
     "inputSchema": {"type": "object", "properties": {"profile": {"type": "string", "enum": ["nanovna_h4", "tinysa_ultra"]}, "x": {"type": "integer"}, "y": {"type": "integer"}}, "required": ["profile", "x", "y"]}},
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
    {"name": "tec_list_areas", "description": "Lista las 9 áreas curriculares de Ingeniería Electrónica (01..09) con prácticas y recursos locales.",
     "inputSchema": {"type": "object", "properties": {}}},
    {"name": "tec_list_practices", "description": "Lista las prácticas curriculares filtradas por área o curso.",
     "inputSchema": {"type": "object", "properties": {"area_code": {"type": "string"}, "course_code": {"type": "string"}}}},
    {"name": "tec_list_resources", "description": "Consulta el índice solo lectura por área, curso exacto, extensión o búsqueda. Devuelve alias y huella de catálogo.",
     "inputSchema": {"type": "object", "properties": {
         "area_code": {"type": "string"}, "course_code": {"type": "string"},
         "ext": {"type": "string"}, "query": {"type": "string"},
         "max_results": {"type": "integer", "minimum": 1, "maximum": 500},
         "rescan": {"type": "boolean"}}}},
    {"name": "tec_software_compat", "description": "Devuelve la matriz de compatibilidad técnica de 08 Software.",
     "inputSchema": {"type": "object", "properties": {}}},
    {"name": "tec_import_file", "description": "Importa/inspecciona un archivo técnico (.ms14, .pdsprj, .slx, .m, .v, .vcd, .asm, .ino, .ggb, .stl).",
     "inputSchema": {"type": "object", "properties": {"path": {"type": "string"}}, "required": ["path"]}},
    {"name": "run_ac_bode_sweep", "description": "Ejecuta un barrido AC / Bode sobre la protoboard (MNA AC o ngspice). En CLI: 10 Hz a 1 MHz, 20 puntos por década.",
     "inputSchema": {"type": "object", "properties": {"f_start_hz": {"type": "number"}, "f_stop_hz": {"type": "number"}, "points_per_decade": {"type": "integer"}, "use_ngspice": {"type": "boolean"}}}},
    {"name": "control_analyze", "description": "Analiza una planta curricular o función de transferencia (step, pid, bode, nyquist, rlocus).",
     "inputSchema": {"type": "object", "properties": {"plant": {"type": "string"}, "mode": {"type": "string"}}}},
    {"name": "control_simulate_slx", "description": "Simula un modelo Simulink .slx por integración RK4.",
     "inputSchema": {"type": "object", "properties": {"path": {"type": "string"}}, "required": ["path"]}},
    {"name": "matlab_run_script", "description": "Ejecuta un script seguro del subconjunto MATLAB (.m).",
     "inputSchema": {"type": "object", "properties": {"code_or_path": {"type": "string"}, "enable_sympy": {"type": "boolean"}}, "required": ["code_or_path"]}},
    {"name": "dsp_analyze_signals", "description": "FFT/PSD, DSB-LC/SC (150 Hz y 75 Hz), FM/PM, ASK/FSK/BPSK/QPSK con ojo y BER, filtros H(s)/H(z).",
     "inputSchema": {"type": "object", "properties": {"mode": {"type": "string", "enum": [
         "fft", "am_dsb_lc", "am_dsb_sc", "am_dsb_sc_tec", "fm", "pm", "ask", "fsk", "bpsk", "qpsk",
         "butterworth", "chebyshev1", "notch"]}}, "required": ["mode"]}},
    {"name": "em_analyze_line_smith", "description": "Analiza línea de transmisión / Carta de Smith / stub / onda plana.",
     "inputSchema": {"type": "object", "additionalProperties": False, "properties": {
         "mode": {"type": "string", "enum": ["line", "plane_wave"], "default": "line"},
         "z0": {"type": "number", "default": 50.0},
         "r_load": {"type": "number", "default": 100.0},
         "x_load": {"type": "number", "default": 50.0},
         "length_m": {"type": "number", "default": 0.25},
         "freq_hz": {"type": "number", "description": "300 MHz para línea o 1 GHz para onda plana si se omite"},
         "vf": {"type": "number", "default": 1.0},
         "alpha_np_m": {"type": "number", "default": 0.0},
         "solve_stub": {"type": "boolean", "default": True},
         "er1": {"type": "number", "default": 1.0},
         "er2": {"type": "number", "default": 4.0},
         "sigma2": {"type": "number", "default": 0.0},
         "incidence_deg": {"type": "number", "default": 30.0}}}},
    {"name": "inspect_ggb_file", "description": "Inspecciona un archivo GeoGebra .ggb.",
     "inputSchema": {"type": "object", "properties": {"path": {"type": "string"}}, "required": ["path"]}},
    {"name": "verilog_simulate", "description": "Simula Verilog RTL nativo (.v) en C++23.",
     "inputSchema": {"type": "object", "properties": {"source": {"type": "string"}}, "required": ["source"]}},
    {"name": "vcd_inspect", "description": "Inspecciona un archivo IEEE 1364 .vcd.",
     "inputSchema": {"type": "object", "properties": {"path": {"type": "string"}}, "required": ["path"]}},
    {"name": "riscv_load_and_run", "description": "Ejecuta código RISC-V RV32IM (.asm o preset).",
     "inputSchema": {"type": "object", "properties": {"program": {"type": "string"}, "action": {"type": "string"}}}},
    {"name": "pv_sweep_curve", "description": "Barre curvas I-V y P-V de panel fotovoltaico.",
     "inputSchema": {"type": "object", "properties": {"irradiance_wm2": {"type": "number"}, "temp_c": {"type": "number"}}}},
    {"name": "ads1115_ppg_simulate", "description": "Simula adquisición ADS1115 16 bits + PPG sintético educativo + BPM.",
     "inputSchema": {"type": "object", "properties": {"target_bpm": {"type": "number"}}}},
    {"name": "inspect_stl_file", "description": "Inspecciona un archivo 3D STL binario/ASCII.",
     "inputSchema": {"type": "object", "properties": {"path": {"type": "string"}}, "required": ["path"]}},
    {"name": "v3_inspect_project", "description": "Inspecciona cualquier archivo o proyecto en UniversalProject IR sin perdida (L1-L9).",
     "inputSchema": {"type": "object", "properties": {"path": {"type": "string"}}, "required": ["path"]}},
    {"name": "v3_roundtrip_project", "description": "Ejecuta verificacion round-trip sin perdida sobre UniversalProject IR.",
     "inputSchema": {"type": "object", "properties": {"path": {"type": "string"}, "edit_element_id": {"type": "string"}, "edit_value": {"type": "number"}}, "required": ["path"]}},
    {"name": "v3_interoperability_matrix", "description": "Devuelve la matriz maestra de interoperabilidad Plan v3 (escala L1-L9).",
     "inputSchema": {"type": "object", "properties": {}}},
    {"name": "v3_ggb_evaluate", "description": "Evalua dinamicamente un archivo GeoGebra (.ggb) con deslizadores.",
     "inputSchema": {"type": "object", "properties": {"path": {"type": "string"}, "sliders": {"type": "object"}}, "required": ["path"]}},
    {"name": "v3_touchstone_analyze", "description": "Importa y analiza parametros S Touchstone (.s1p/.s2p/.snp).",
     "inputSchema": {"type": "object", "properties": {"path": {"type": "string"}}, "required": ["path"]}},
    {"name": "v4_catalog_query", "description": "Consulta el catalogo maestro v4 por texto, laboratorio, curso del Plan 809 o estado. Sin filtros devuelve el inventario actualizado.",
     "inputSchema": {"type": "object", "properties": {"query": {"type": "string"}, "lab_id": {"type": "string"}, "course_code": {"type": "string"}, "status": {"type": "string"}}}},
    {"name": "v4_synthesize_passive", "description": "Sintetiza pasivo parametrico IEC 60063 (E3..E192), banda de colores/SMD y estres termico.",
     "inputSchema": {"type": "object", "properties": {"kind": {"type": "string", "enum": ["R", "C", "L"]}, "value": {"type": "number"}, "e_series": {"type": "string"}, "tol_pct": {"type": "number"}, "rated_power_w": {"type": "number"}, "applied_voltage_v": {"type": "number"}}, "required": ["value"]}},
    {"name": "v4_plan809_traceability", "description": "Devuelve la matriz completa de trazabilidad del Plan Oficial 809.",
     "inputSchema": {"type": "object", "properties": {}}},
    {"name": "v4_em2d_solve", "description": "Resuelve Laplace en placas o coaxial, Poisson uniforme en placas o magnetostática 2D (wire, loop, helmholtz).",
     "inputSchema": {"type": "object", "properties": {"mode": {"type": "string", "enum": ["parallel_plate", "coax", "wire", "loop", "helmholtz"]}, "p1": {"type": "number"}, "p2": {"type": "number"}, "rho_c_m3": {"type": "number", "description": "Carga volumétrica uniforme en C/m³, solo para parallel_plate. Predeterminado: 0."}}, "required": ["mode"]}},
    {"name": "v4_three_phase_analyze", "description": "Red equilibrada de alimentación. Y con neutro, Y_floating sin neutro o delta. Tensión RMS entre líneas positiva, R >= 0 y X en ohmios por rama A/B/C o AB/BC/CA, Z no nula. Solo cálculo; no modifica el banco. FP neto = P/|ΣS|. Cuando la potencia compleja se cancela, powerFactor es null y powerFactorDefined es false.",
     "inputSchema": {"type": "object", "properties": {
         "connection": {"type": "string", "enum": ["Y", "Y_floating", "delta"]},
         "v_line_rms_v": {"type": "number"},
         "ra_ohm": {"type": "number"}, "xa_ohm": {"type": "number"},
         "rb_ohm": {"type": "number"}, "xb_ohm": {"type": "number"},
         "rc_ohm": {"type": "number"}, "xc_ohm": {"type": "number"}},
         "required": ["connection", "v_line_rms_v", "ra_ohm", "xa_ohm", "rb_ohm", "xb_ohm", "rc_ohm", "xc_ohm"]}},
    {"name": "v4_electromechanical_sim", "description": "Simula motor CC acoplado (electrico/mecanico/termico) o convertidor Buck/Boost/Buck-Boost.",
     "inputSchema": {"type": "object", "properties": {"kind": {"type": "string", "enum": ["dc_motor", "buck", "boost", "buck_boost"]}, "v_in": {"type": "number"}, "param": {"type": "number"}, "locked_rotor": {"type": "boolean"}, "r_load": {"type": "number"}}, "required": ["kind"]}},
    {"name": "v4_fault_and_repair_tool", "description": "Simula una de 14 averías y su reparación en un circuito de prueba aislado (isolated_fixture), sin modificar el banco activo, o expande un IC a transistores (CMOS_INV, TTL_7400, LM741, TL081, NE555, LM3914).",
     "inputSchema": {"type": "object", "properties": {"fault_id": {"type": "string"}, "expand_ic": {"type": "string"}, "repair_actions": {"type": "array", "items": {"type": "string"}}}}},
    {"name": "v4_em3d_solve", "description": "Ejecuta solver electromagnetico volumetrico 3D (fdtd cavidad TE101, waveguide/waveguide_cutoff TE10 Mur ABC, pml Berenger 3D, fem_parallel_plate/fem_coax/fem_stl_box/fem_stl_lshape/fem_step_heatsink FEM tetraedrico 3D P1, fem_coax_p2 coaxial curvo P2 de malla fija, parallel_plate_3d, sphere).",
     "inputSchema": {"type": "object", "properties": {"mode": {"type": "string", "enum": ["fdtd", "fdtd_cavity", "waveguide", "waveguide_te10", "waveguide_cutoff", "pml", "fdtd_pml", "fem_parallel_plate", "fem_coax", "fem_coax_p2", "fem_stl_box", "fem_stl_lshape", "fem_step_heatsink", "parallel_plate_3d", "sphere"]}, "er": {"type": "number"}}, "required": ["mode"]}},
    {"name": "list_kicad_footprints", "description": "Lista las asociaciones disponibles entre tipos de componente y huellas KiCad 10, con su asignación de pines.",
     "inputSchema": {"type": "object", "properties": {}}},
    {"name": "export_kicad_pcb", "description": "Exporta el circuito activo a placa PCB KiCad 10 de 2 o 4 capas (.kicad_pcb, DRC 0) con huellas opcionales.",
     "inputSchema": {"type": "object", "properties": {"path": {"type": "string"}, "footprints": {"type": "object"}, "layers": {"type": "integer"}}, "required": ["path"]}},
    {"name": "v3_mat_inspect", "description": "Inspecciona un archivo binario MATLAB Level-5 (.mat, comprimido zlib o sin comprimir) en C++23 nativo.",
     "inputSchema": {"type": "object", "properties": {"path": {"type": "string"}}, "required": ["path"]}},
    {"name": "v3_eda_inspect", "description": "Inspecciona archivos Gerber RS-274X, Excellon .drl, VHDL, EAGLE XML, Qucs o mallas OBJ/PLY en C++23 nativo.",
     "inputSchema": {"type": "object", "properties": {"path": {"type": "string"}}, "required": ["path"]}},
    {"name": "v4_plc_run", "description": "Ejecuta código ST personalizado o un escenario PLC IEC 61131-3: motor_starter, tank_level, conveyor_counter o ladder_blocks.",
     "inputSchema": {"type": "object", "properties": {"program_or_scenario": {"type": "string"}, "num_scans": {"type": "integer"}, "cycle_time_ms": {"type": "number"}}, "required": ["program_or_scenario"]}},
    {"name": "v4_vlsi_tcad_gdsii", "description": "Ejecuta VLSI TCAD de proceso (Deal-Grove + Crank-Nicolson + Rayleigh) o flujo binario GDSII v6.0 + DRC/LVS.",
     "inputSchema": {"type": "object", "properties": {"mode": {"type": "string", "enum": ["tcad_wet", "tcad_dry", "gdsii"]}, "cell_name": {"type": "string"}, "ox_temp_c": {"type": "number"}, "ox_time_min": {"type": "number"}, "wavelength_nm": {"type": "number"}, "na": {"type": "number"}}, "required": ["mode"]}},
    {"name": "v4_rf_ic_sim", "description": "Simula ICs analogicos/RF: PLL CD4046 (pll), DDS AD9833 (dds) o multiplicador AD633 (ad633_am, ad633_dsb_sc, ad633_doubler, ad633_dc).",
     "inputSchema": {"type": "object", "properties": {"kind": {"type": "string", "enum": ["pll", "cd4046", "dds", "ad9833", "ad633_am", "ad633_dsb_sc", "ad633_doubler", "ad633_dc"]}, "p1": {"type": "number"}, "p2": {"type": "number"}}, "required": ["kind"]}},
    {"name": "v4_cad_parametric_step", "description": "Genera y valida CAD B-Rep parametrico (enclosure o heatsink) en ISO 10303-21 STEP AP214 + STL binario + R_theta_sa.",
     "inputSchema": {"type": "object", "properties": {"mode": {"type": "string", "enum": ["enclosure", "heatsink"]}, "material": {"type": "string"}, "width_mm": {"type": "number"}, "depth_mm": {"type": "number"}, "height_mm": {"type": "number"}, "fin_count": {"type": "integer"}, "power_w": {"type": "number"}}, "required": ["mode"]}},
    {"name": "arm_cortex_m_run", "description": "Ejecuta nucleo nativo ARM Cortex-M0/M3 Thumb-16/32 (Flash/SRAM/GPIO/USART1).",
     "inputSchema": {"type": "object", "properties": {"n_max": {"type": "integer"}}}},
    {"name": "memory_hierarchy_sim", "description": "Simula jerarquia L1/L2 LRU + SDRAM (sequential o strided) y calcula AMAT.",
     "inputSchema": {"type": "object", "properties": {"pattern": {"type": "string", "enum": ["sequential", "strided"]}}}},
    {"name": "v4_sensor_sim", "description": "Simula sensores de campo Plan 809 y BOM: hx711, gps_nmea, mq_gas, ph_nernst, lidar_uart, mpx5050dp (educativo), hc05_bt, rc522_rfid, ds1307_rtc, xbee_rf o flame_flex_vib.",
     "inputSchema": {"type": "object", "properties": {"kind": {"type": "string", "enum": ["hx711", "gps_nmea", "mq_gas", "ph_nernst", "lidar_uart", "mpx5050dp", "hc05_bt", "rc522_rfid", "ds1307_rtc", "xbee_rf", "flame_flex_vib"]}, "p1": {"type": "number"}, "p2": {"type": "number"}, "payload": {"type": "string"}}, "required": ["kind"]}},
    {"name": "v4_robot_6dof", "description": "Calcula cinematica directa DH e inversa LM de brazo robotico 6-GDL.",
     "inputSchema": {"type": "object", "properties": {"solve_ik": {"type": "boolean"}, "tx_mm": {"type": "number"}, "ty_mm": {"type": "number"}, "tz_mm": {"type": "number"}}}},
    {"name": "v4_display_sim", "description": "Simula pantallas WS2812B 24-bit GRB o TFT SPI ILI9341 RGB565.",
     "inputSchema": {"type": "object", "properties": {"kind": {"type": "string"}, "p1": {"type": "number"}, "p2": {"type": "number"}}, "required": ["kind"]}},
    {"name": "v4_virtual_instrument", "description": "Simula instrumentos virtuales Plan 809 y BOM (nanovna, smu_4q, saleae_8ch, tinysa, lcr_meter, analog_dmm, analog_scope_crt, mso_mixed, awg_arb, pattern_gen, electronic_load, electrometer, picoammeter, megohmmeter, otdr, component_tester, bench_profile, galvanometer, aneng_sz08, aneng_sz02, wattmeter, freq_counter, ni_elvis).",
     "inputSchema": {"type": "object", "properties": {"kind": {"type": "string", "enum": ["nanovna", "smu_4q", "saleae_8ch", "tinysa", "lcr_meter", "analog_dmm", "analog_scope_crt", "mso_mixed", "awg_arb", "pattern_gen", "electronic_load", "electrometer", "picoammeter", "megohmmeter", "otdr", "component_tester", "bench_profile", "galvanometer", "aneng_sz08", "aneng_sz02", "wattmeter", "freq_counter", "ni_elvis"]}, "p1": {"type": "number"}, "p2": {"type": "number"}, "p3": {"type": "number"}}, "required": ["kind"]}},
    {"name": "v4_advanced_device", "description": "Simula SiC MOSFET, GaN HEMT, TL431 o INA128.",
     "inputSchema": {"type": "object", "properties": {"kind": {"type": "string", "enum": ["sic_mosfet", "gan_hemt", "tl431", "ina128"]}, "p1": {"type": "number"}, "p2": {"type": "number"}}, "required": ["kind"]}},
    {"name": "v4_monte_carlo_tolerance", "description": "Analisis estadistico Monte Carlo (0.01%..20%) comparado contra RSS analitico.",
     "inputSchema": {"type": "object", "properties": {"topology": {"type": "string", "enum": ["divider", "rc_cutoff", "rlc_resonance"]}, "nom1": {"type": "number"}, "tol_pct1": {"type": "number"}, "nom2": {"type": "number"}, "tol_pct2": {"type": "number"}, "trials": {"type": "integer"}}, "required": ["topology"]}},
    {"name": "v4_passive_scale_parasitics", "description": "Analiza pasivos pF..F / nH..H con saturacion L(I), parasitos ESR/ESL/DCR/SRF, BVD y lineas de retardo.",
     "inputSchema": {"type": "object", "properties": {"kind": {"type": "string", "enum": ["capacitor", "inductor", "cm_choke", "piezo_xtal", "delay_line"]}, "value_si": {"type": "number"}, "freq_hz": {"type": "number"}, "current_a": {"type": "number"}, "temp_c": {"type": "number"}}, "required": ["kind", "value_si"]}},
    {"name": "v4_subsystem_model", "description": "Ejecuta modelos fisicos/matematicos C++23 por dominio Plan 809.",
     "inputSchema": {"type": "object", "properties": {"domain": {"type": "string"}, "model": {"type": "string"}, "p1": {"type": "number"}, "p2": {"type": "number"}, "p3": {"type": "number"}}, "required": ["domain", "model"]}},
    {"name": "v4_mcu_multiarch_run", "description": "Ejecuta nucleos ISA C++23 multiarquitectura (PIC16, MSP430, 8051, 6502, STM32, Cortex-M, ESP32-C3, RP2040/2350, AVR, DSP Q15, NVMe/SATA/USB, L1/L2/L3+TLB+BHT).",
     "inputSchema": {"type": "object", "properties": {"arch": {"type": "string"}, "param": {"type": "integer"}}, "required": ["arch"]}},
    {"name": "v4_vhdl_fpga_run", "description": "Ejecuta simulador VHDL 4-estados, perfiles FPGA/CPLD (Nexys 4 DDR Artix-7, Cyclone, iCE40, CPLD) e ICs BOM (74LS384N, CD40192B, 74LS194A, 2181AS).",
     "inputSchema": {"type": "object", "properties": {"mode": {"type": "string"}, "p1": {"type": "number"}, "p2": {"type": "number"}, "payload": {"type": "string"}}, "required": ["mode"]}},
    {"name": "v3_hdf5_datasets", "description": "Lee datasets numericos HDF5 / MATLAB v7.3 (.h5/.mat) en C++23 nativo.",
     "inputSchema": {"type": "object", "properties": {"path": {"type": "string"}}, "required": ["path"]}},
    {"name": "v4_fpga_synth_pnr", "description": "Ejecuta sintesis RTL (Yosys), Place-and-Route (nextpnr), STA (icetime) y verificacion de bitstream FPGA nativo Windows x64.",
     "inputSchema": {"type": "object", "properties": {"verilog": {"type": "string"}, "family": {"type": "string", "enum": ["ice40", "ecp5", "xilinx"]}, "top_module": {"type": "string"}}}},
    {"name": "v4_scada_bus_run", "description": "Ejecuta bus SCADA industrial unificado en loopback (Modbus TCP/RTU CRC-16 + MQTT v3.1.1 + OPC-UA) acoplado a PlcRuntime.",
     "inputSchema": {"type": "object", "properties": {"scenario": {"type": "string"}, "setpoint": {"type": "number"}, "scans": {"type": "integer"}}}},
    {"name": "v4_em_fem_adaptive", "description": "Resuelve FEM 3D tetraedrico P1/P2 con frontera curva NURBS/analitica y refinamiento adaptativo h de Kelly.",
     "inputSchema": {"type": "object", "properties": {"geometry": {"type": "string", "enum": ["curved_coax", "eccentric_sphere", "step_nurbs"]}, "poly_order": {"type": "integer"}, "max_levels": {"type": "integer"}, "er": {"type": "number"}, "step_path": {"type": "string"}}}},
    {"name": "v4_quantum_tcad_run", "description": "Ejecuta solver cuantico autoconsistente Schrodinger-Poisson + transporte Landauer-NEGF para nodos sub-7 nm (FinFET/GAAFET).",
     "inputSchema": {"type": "object", "properties": {"node": {"type": "string", "enum": ["7nm", "5nm", "3nm", "2nm"]}, "architecture": {"type": "string", "enum": ["finfet", "gaafet"]}, "gate_length_nm": {"type": "number"}, "vdd_v": {"type": "number"}}}},
    {"name": "inject_bench_fault", "description": "Inyecta una averia fisica real sobre un componente activo de la mesa 3D (requiere modo live GUI).",
     "inputSchema": {"type": "object", "properties": {"comp_id": {"type": "string"}, "fault_mode": {"type": "string"}}, "required": ["comp_id", "fault_mode"]}},
    {"name": "apply_rework_tool", "description": "Aplica herramienta de diagnostico o reparacion 3D con enclavamientos de energia y ESD (requiere modo live GUI).",
     "inputSchema": {"type": "object", "properties": {"comp_id": {"type": "string"}, "tool_id": {"type": "string"}}, "required": ["tool_id"]}},
    {"name": "v3_export_ms14", "description": "Exporta el circuito activo a formato experimental .ms14 empaquetado PKWARE DCL con verificacion de relectura.",
     "inputSchema": {"type": "object", "properties": {"path": {"type": "string"}}, "required": ["path"]}},
    {"name": "v3_export_pdsprj", "description": "Exporta vista previa digital binaria .pdsprj (CDB7 + ISIS DSN) con verificacion local de endpoints.",
     "inputSchema": {"type": "object", "properties": {"path": {"type": "string"}}, "required": ["path"]}},
    {"name": "v3_stl_repair", "description": "Repara aristas no-manifold, triangulos degenerados y orientacion normal en una malla 3D STL.",
     "inputSchema": {"type": "object", "properties": {"input_path": {"type": "string"}, "output_path": {"type": "string"}}, "required": ["input_path", "output_path"]}},
    {"name": "run_kicad_pcb_drc", "description": "Ejecuta kicad-cli pcb drc --severity-all --format json sobre un archivo .kicad_pcb.",
     "inputSchema": {"type": "object", "properties": {"path": {"type": "string"}}, "required": ["path"]}},
    {"name": "firmware_profiles_list", "description": "Lista todos los perfiles del Bus Unificado Multi-Instrumento (GDS-1202B, NanoVNA-H4, tinySA Ultra, HDG3000B, GDM-8341).",
     "inputSchema": {"type": "object", "properties": {}}},
    {"name": "firmware_vm_start", "description": "Inicia un perfil de firmware real en modo live GUI.",
     "inputSchema": {"type": "object", "properties": {"profile": {"type": "string"}, "port": {"type": "integer"}}, "required": ["profile"]}},
    {"name": "firmware_vm_stop", "description": "Detiene un perfil de firmware real en modo live GUI.",
     "inputSchema": {"type": "object", "properties": {"profile": {"type": "string"}, "stop_remote": {"type": "boolean"}}, "required": ["profile"]}},
    {"name": "firmware_vm_status", "description": "Consulta el estado en vivo de un perfil o de todos los perfiles de firmware.",
     "inputSchema": {"type": "object", "properties": {"profile": {"type": "string"}}}},
    {"name": "firmware_vm_control", "description": "Envia un control fisico (boton, encoder o jog) a un perfil de firmware en modo live GUI.",
     "inputSchema": {"type": "object", "properties": {"profile": {"type": "string"}, "control": {"type": "string"}, "delta": {"type": "integer"}, "push": {"type": "boolean"}}, "required": ["profile", "control"]}},
    {"name": "firmware_vm_command", "description": "Ejecuta un comando SCPI o consola shell en el perfil de instrumento especificado.",
     "inputSchema": {"type": "object", "properties": {"profile": {"type": "string"}, "command": {"type": "string"}, "timeout_ms": {"type": "integer"}}, "required": ["profile", "command"]}},
    {"name": "firmware_vm_stimulus", "description": "Inyecta estimulos de circuito (dut, dut_table S11/S21 o espectro FFT) al perfil de firmware especificado.",
     "inputSchema": {"type": "object", "properties": {"profile": {"type": "string"}, "stimulus": {"type": "object"}}, "required": ["profile", "stimulus"]}},
    {"name": "hdg_scpi", "description": "Ejecuta comandos o consultas SCPI del generador Hantek HDG3000B (CH1/CH2, AM/FM/PM/FSK/PWM, SWEEP, BURST, TRIGGER, SYST:ERR?).",
     "inputSchema": {"type": "object", "properties": {"command": {"type": "string"}}, "required": ["command"]}},
    {"name": "gdm_scpi", "description": "Ejecuta comandos o consultas SCPI del multimetro GW Instek GDM-8341 (CONF, MEAS, READ?, FETC?, SENS:DET:RATE, CALC, SYST:ERR?).",
     "inputSchema": {"type": "object", "properties": {"command": {"type": "string"}}, "required": ["command"]}},
]


# Validate against the exact contracts returned by tools/list before any
# str(), int() or truth-value conversion can silently change an input.
_CORE_V4_NAMES = {
    "v4_catalog_query", "v4_synthesize_passive", "v4_plan809_traceability", "v4_em2d_solve",
    "v4_electromechanical_sim", "v4_fault_and_repair_tool", "v4_em3d_solve", "v4_plc_run",
    "v4_vlsi_tcad_gdsii", "v4_rf_ic_sim", "v4_cad_parametric_step", "arm_cortex_m_run",
    "memory_hierarchy_sim", "v4_advanced_device", "v4_three_phase_analyze",
    "v4_sensor_sim", "v4_virtual_instrument", "v4_mcu_multiarch_run", "v4_vhdl_fpga_run",
}
_CORE_V4_SCHEMAS = {t["name"]: t["inputSchema"] for t in TOOLS if t["name"] in _CORE_V4_NAMES}
for _schema in _CORE_V4_SCHEMAS.values():
    _schema["additionalProperties"] = False


def _check_v4_arguments(name: str, args: dict[str, Any]) -> None:
    schema = _CORE_V4_SCHEMAS[name]
    if not isinstance(args, dict):
        raise ValueError("arguments debe ser un objeto")
    for key in schema.get("required", ()):
        if key not in args:
            raise ValueError(f"Falta el argumento: {key}")
    for key, value in args.items():
        spec = schema["properties"].get(key, {})
        kind = spec.get("type")
        numeric = type(value) in (int, float) and math.isfinite(value)
        valid = ((kind == "string" and isinstance(value, str))
                 or (kind == "number" and numeric)
                 or (kind == "integer" and numeric and -(2**31) <= value < 2**31 and value == int(value))
                 or (kind == "boolean" and isinstance(value, bool))
                 or (kind == "array" and isinstance(value, list)))
        if not valid or ("enum" in spec and value not in spec["enum"]):
            raise ValueError(f"Argumento no válido: {key}")
    # The compact CLI syntax treats an empty slot as an omitted option.
    # Explicit empty strings must produce the same errors as the Qt path.
    if name == "v4_synthesize_passive" and args.get("e_series") == "":
        raise ValueError("Serie normalizada vacía")
    if name == "v4_vlsi_tcad_gdsii" and args.get("mode") == "gdsii" and args.get("cell_name") == "":
        raise ValueError("Indique el nombre de la celda.")
    if name == "v4_cad_parametric_step" and args.get("material") == "":
        raise ValueError("Material CAD vacío")
    if name == "v4_em2d_solve" and "rho_c_m3" in args and args["mode"] != "parallel_plate":
        raise ValueError("rho_c_m3 requiere parallel_plate")
    if name == "v4_em3d_solve" and args["mode"] == "fem_coax_p2" and args.get("er", 1.0) < 1.0:
        raise ValueError("er debe ser un número finito mayor o igual que 1")
    if name == "v4_fault_and_repair_tool" and "expand_ic" in args and "fault_id" in args:
        raise ValueError("Indique expand_ic o fault_id, no ambos")
    if name == "v4_mcu_multiarch_run" and not args["arch"].strip():
        raise ValueError("Argumento no válido: arch")
    if name == "v4_vhdl_fpga_run" and not args["mode"].strip():
        raise ValueError("Argumento no válido: mode")


def _em_cli_arguments(args: dict[str, Any]) -> list[str]:
    if not isinstance(args, dict):
        raise ValueError("arguments debe ser un objeto")
    mode = args.get("mode", "line")
    if not isinstance(mode, str) or mode.lower() not in ("line", "plane_wave"):
        raise ValueError("mode debe ser line o plane_wave")
    mode = mode.lower()
    if mode == "line":
        defaults = {"z0": 50.0, "r_load": 100.0, "x_load": 50.0, "length_m": .25,
                    "freq_hz": 300e6, "vf": 1.0, "alpha_np_m": 0.0, "solve_stub": True}
        opt = "--em-smith-spec"
    else:
        defaults = {"freq_hz": 1e9, "er1": 1.0, "er2": 4.0, "sigma2": 0.0, "incidence_deg": 30.0}
        opt = "--em-plane-wave"
    for key in args:
        if key != "mode" and key not in defaults:
            raise ValueError(f"Argumento incompatible con {mode}: {key}")
    parts = []
    for key, default in defaults.items():
        value = args.get(key, default)
        if key == "solve_stub":
            if type(value) is not bool:
                raise ValueError("solve_stub debe ser booleano")
            parts.append("1" if value else "0")
        else:
            if type(value) not in (float, int) or not math.isfinite(value):
                raise ValueError(f"Argumento numerico no valido: {key}")
            parts.append(str(value))
    return [opt, ":".join(parts)]


def dispatch_tool(session: LabSession, name: str, args: dict[str, Any]) -> Any:
    if name in _CORE_V4_SCHEMAS:
        _check_v4_arguments(name, args)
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
    if name in ("firmware_touch", "firmware_vm_touch"):
        raise RuntimeError("firmware_touch requiere la GUI 3D viva (use launch_live_gui o connect_live_gui)")
    if name == "set_ground_isolator":
        return session.set_ground_isolator(bool(args["isolated"]))
    if name == "export_spice_netlist":
        return session.export_spice_netlist(str(args["path"]))
    if name == "export_scope_csv":
        return session.export_scope_csv(str(args["path"]))
    # Suite TEC headless fallback via lab_cli.exe
    def _cli_json(extra: list[str]) -> Any:
        if extra[0].startswith("--v4-") and len(extra) > 1 and not extra[1].strip():
            raise ValueError(f"Parametro vacio para {extra[0]}")
        cp = subprocess.run([str(CLI), *extra], capture_output=True, encoding="utf-8", errors="replace")
        if not cp.stdout.strip():
            raise RuntimeError(f"lab_cli sin salida ({cp.returncode}): {cp.stderr}")
        return json.loads(cp.stdout)

    if name == "tec_list_areas":
        return _cli_json(["--tec-areas"])
    if name == "tec_list_practices":
        ex = ["--tec-practices"]
        if args.get("area_code"):
            ex += ["--area", str(args["area_code"])]
        return _cli_json(ex)
    if name == "tec_software_compat":
        return _cli_json(["--tec-software"])
    if name == "tec_list_resources":
        # El subproceso siempre lee el índice desde cero, también con rescan=true.
        limit = max(1, min(500, int(args.get("max_results", 150))))
        ex = ["--tec-resources", "--tec-limit", str(limit)]
        for key, option in (("area_code", "--area"), ("course_code", "--tec-course"),
                            ("ext", "--tec-ext"), ("query", "--tec-query")):
            if args.get(key):
                ex += [option, str(args[key])]
        return _cli_json(ex)
    if name == "tec_import_file":
        return _cli_json(["--import-file", str(args["path"])])
    if name == "run_ac_bode_sweep":
        # The preset ID is only provenance: a user may have rewired the board.
        if (args.get("f_start_hz", 10) != 10 or args.get("f_stop_hz", 1e6) != 1e6
                or args.get("points_per_decade", 20) != 20):
            raise ValueError("CLI admite 10 Hz a 1 MHz con 20 puntos por decada; para otros rangos use la GUI 3D")
        solver = "ngspice" if args.get("use_ngspice", False) else "mna"
        with tempfile.TemporaryDirectory() as td:
            state = Path(td) / "state.json"
            state.write_text(json.dumps(session._state), encoding="utf-8")
            sweep = _cli_json(["--state-in", str(state), "--ac-sweep", "--solver", solver])
        if sweep.get("ok") and any(
            f != 0.0 and not 10.0 <= f <= 1e6
            for f in (sweep["cutoffMinus3DbHz"], sweep["resonanceHz"])
        ):
            raise RuntimeError(f"{solver}: frecuencia de corte o resonancia fuera del barrido de 10 Hz a 1 MHz")
        return sweep
    if name == "control_analyze":
        return _cli_json(["--control-plant", str(args.get("plant", "mass_spring_damper")),
                          "--control-mode", str(args.get("mode", "step"))])
    if name == "control_simulate_slx":
        return _cli_json(["--slx", str(args["path"])])
    if name == "matlab_run_script":
        return _cli_json(["--matlab", str(args["code_or_path"])])
    if name == "dsp_analyze_signals":
        return _cli_json(["--dsp-mode", str(args.get("mode", "fft"))])
    if name == "em_analyze_line_smith":
        return _cli_json(_em_cli_arguments(args))
    if name == "inspect_ggb_file":
        return _cli_json(["--inspect-ggb", str(args["path"])])
    if name == "verilog_simulate":
        return _cli_json(["--verilog", str(args.get("source", "suma"))])
    if name == "vcd_inspect":
        return _cli_json(["--vcd", str(args["path"])])
    if name == "riscv_load_and_run":
        return _cli_json(["--riscv", str(args.get("program", "fibonacci"))])
    if name == "pv_sweep_curve":
        return _cli_json(["--pv-sweep", "--pv-irrad", str(args.get("irradiance_wm2", 1000.0)),
                          "--pv-temp", str(args.get("temp_c", 25.0))])
    if name == "ads1115_ppg_simulate":
        return _cli_json(["--ads1115-bpm", str(args.get("target_bpm", 72.0))])
    if name == "inspect_stl_file":
        return _cli_json(["--inspect-stl", str(args["path"])])
    if name == "v3_inspect_project":
        return _cli_json(["--v3-inspect", str(args["path"])])
    if name == "v3_roundtrip_project":
        cmd = ["--v3-roundtrip", str(args["path"])]
        if args.get("edit_element_id"):
            cmd += ["--v3-edit", f"{args['edit_element_id']}={args.get('edit_value', 0.0)}"]
        return _cli_json(cmd)
    if name == "v3_interoperability_matrix":
        return _cli_json(["--v3-matrix"])
    if name == "v3_ggb_evaluate":
        return _cli_json(["--v3-ggb-eval", str(args["path"])])
    if name == "v3_touchstone_analyze":
        return _cli_json(["--v3-touchstone", str(args["path"])])
    if name == "v4_catalog_query":
        q = str(args.get("query", "")).strip()
        filters = []
        for key, opt in (("lab_id", "lab"), ("course_code", "course"), ("status", "status")):
            if args.get(key):
                filters += [f"--v4-catalog-{opt}", str(args[key])]
        return _cli_json(["--v4-catalog-search", q or "*", *filters] if q or filters else ["--v4-catalog-summary"])
    if name == "v4_synthesize_passive":
        spec = f"{args.get('kind', 'R')}:{args.get('value', 1000)}:{args.get('e_series', 'E24')}:{args.get('tol_pct', 1.0)}:{args.get('rated_power_w', 0.25)}:{args.get('applied_voltage_v', 0.0)}"
        return _cli_json(["--v4-synth-passive", spec])
    if name == "v4_plan809_traceability":
        return _cli_json(["--v4-plan809"])
    if name == "v4_em2d_solve":
        cmd = ["--v4-em2d", args["mode"]]
        for key in ("p1", "p2", "rho_c_m3"):
            if key in args:
                cmd += ["--v4-" + key.replace("_", "-"), str(args[key])]
        return _cli_json(cmd)
    if name == "v4_three_phase_analyze":
        keys = ("v_line_rms_v", "ra_ohm", "xa_ohm", "rb_ohm", "xb_ohm", "rc_ohm", "xc_ohm", "connection")
        return _cli_json(["--v4-three-phase", ":".join(str(args[k]) for k in keys)])
    if name == "v4_electromechanical_sim":
        k = str(args.get("kind", "dc_motor")).lower()
        if k == "dc_motor":
            stall = 1 if args.get("locked_rotor") else 0
            return _cli_json(["--v4-motor", f"{args.get('v_in', 12.0)}:{args.get('param', 0.05)}:{stall}"])
        return _cli_json(["--v4-converter", f"{k}:{args.get('v_in', 24.0)}:{args.get('param', 0.5)}:{args.get('r_load', 10.0)}"])
    if name == "v4_fault_and_repair_tool":
        cmd = ["--v4-fault", str(args.get("fault_id", "fault_cold_solder"))]
        if "repair_actions" in args:
            actions = args["repair_actions"]
            if (args.get("expand_ic") or not isinstance(actions, list)
                    or any(not isinstance(a, str) or not a or "," in a for a in actions)):
                raise ValueError("repair_actions requiere una lista de herramientas para una averia")
            cmd += ["--v4-repair-actions", ",".join(actions)]
        if args.get("expand_ic"):
            return _cli_json(["--v4-expand-ic", str(args["expand_ic"])])
        return _cli_json(cmd)
    if name == "v4_em3d_solve":
        return _cli_json(["--v4-em3d", str(args.get("mode", "fdtd")).lower(), "--v4-er", str(args.get("er", 1.0))])
    if name == "list_kicad_footprints":
        return _cli_json(["--kicad-footprints-list"])
    if name == "export_kicad_pcb":
        with tempfile.TemporaryDirectory() as td:
            state = Path(td) / "state.json"
            state.write_text(json.dumps(session._state), encoding="utf-8")
            cmd = ["--state-in", str(state), "--kicad-pcb-out", str(args["path"])]
            if "layers" in args:
                cmd += ["--kicad-pcb-layers", str(int(args["layers"]))]
            for cid, fp in (args.get("footprints") or {}).items():
                cmd += ["--kicad-footprint", f"{cid}={fp}"]
            return _cli_json(cmd)
    if name == "v3_mat_inspect":
        return _cli_json(["--mat-inspect", str(args["path"])])
    if name == "v3_eda_inspect":
        return _cli_json(["--eda-inspect", str(args["path"])])
    if name == "v4_plc_run":
        cmd = ["--v4-plc", str(args.get("program_or_scenario", "motor_starter"))]
        if "num_scans" in args:
            cmd += ["--v4-num-scans", str(int(args["num_scans"]))]
        if "cycle_time_ms" in args:
            cmd += ["--v4-cycle-ms", str(args["cycle_time_ms"])]
        return _cli_json(cmd)
    if name == "v4_vlsi_tcad_gdsii":
        mode = str(args.get("mode", "tcad_wet")).lower()
        if mode == "gdsii":
            return _cli_json(["--v4-gdsii", str(args.get("cell_name", "CMOS_INV_X1"))])
        if mode not in ("tcad_wet", "tcad_dry"):
            raise ValueError("Modo VLSI desconocido")
        return _cli_json(["--v4-vlsi-tcad", mode.removeprefix("tcad_"),
                          "--v4-ox-temp-c", str(args.get("ox_temp_c", 1000.0)),
                          "--v4-ox-time-min", str(args.get("ox_time_min", 60.0)),
                          "--v4-wavelength-nm", str(args.get("wavelength_nm", 193.0)),
                          "--v4-na", str(args.get("na", 1.35))])
    if name == "v4_rf_ic_sim":
        cmd = ["--v4-rf-ic", args["kind"]]
        for key in ("p1", "p2"):
            if key in args:
                cmd += ["--v4-" + key, str(args[key])]
        return _cli_json(cmd)
    if name == "v4_cad_parametric_step":
        mode = str(args.get("mode", "enclosure")).lower()
        material = "Aluminum_6061" if mode == "heatsink" else "ABS"
        return _cli_json(["--v4-cad", mode, "--v4-material", str(args.get("material", material)),
                          "--v4-width-mm", str(args.get("width_mm", 100.0)),
                          "--v4-depth-mm", str(args.get("depth_mm", 70.0)),
                          "--v4-height-mm", str(args.get("height_mm", 35.0)),
                          "--v4-fin-count", str(int(args.get("fin_count", 10))),
                          "--v4-power-w", str(args.get("power_w", 15.0))])
    if name == "arm_cortex_m_run":
        return _cli_json(["--arm-cortex-m", "demo", "--v4-n-max", str(int(args.get("n_max", 10)))])
    if name == "memory_hierarchy_sim":
        return _cli_json(["--mem-hierarchy", str(args.get("pattern", "sequential")).lower()])
    if name == "v4_sensor_sim":
        cmd = ["--v4-sensor", str(args.get("kind", "hx711")).lower(),
               "--v4-p1", str(args.get("p1", 100.0)), "--v4-p2", str(args.get("p2", 25.0))]
        if args.get("payload"):
            cmd += ["--v4-payload", str(args["payload"])]
        return _cli_json(cmd)
    if name == "v4_robot_6dof":
        mode = "ik" if args.get("solve_ik", True) else "fk"
        return _cli_json(["--v4-robot6dof", mode,
                          "--v4-tx", str(args.get("tx_mm", 260.0)),
                          "--v4-ty", str(args.get("ty_mm", 90.0)),
                          "--v4-tz", str(args.get("tz_mm", 240.0))])
    if name == "v4_display_sim":
        return _cli_json(["--v4-display", str(args.get("kind", "ws2812b")).lower(),
                          "--v4-p1", str(args.get("p1", 0.0)), "--v4-p2", str(args.get("p2", 0.0))])
    if name == "v4_virtual_instrument":
        return _cli_json(["--v4-vinstrument", str(args.get("kind", "nanovna")).lower(),
                          "--v4-p1", str(args.get("p1", 1.0)), "--v4-p2", str(args.get("p2", 50.0)),
                          "--v4-p3", str(args.get("p3", 0.0))])
    if name == "v4_advanced_device":
        return _cli_json(["--v4-adv-device", str(args.get("kind", "sic_mosfet")).lower(),
                          "--v4-p1", str(args.get("p1", 15.0)), "--v4-p2", str(args.get("p2", 10.0))])
    if name == "v4_monte_carlo_tolerance":
        return _cli_json(["--v4-mc-tol", str(args.get("topology", "divider")).lower(),
                          "--v4-p1", str(args.get("nom1", 10000.0)),
                          "--v4-tol1", str(args.get("tol_pct1", 5.0)),
                          "--v4-p2", str(args.get("nom2", 10000.0)),
                          "--v4-tol2", str(args.get("tol_pct2", 5.0)),
                          "--v4-trials", str(int(args.get("trials", 2000)))])
    if name == "v4_passive_scale_parasitics":
        return _cli_json(["--v4-passive-scale", str(args.get("kind", "capacitor")).lower(),
                          "--v4-p1", str(args.get("value_si", 1e-6)),
                          "--v4-p2", str(args.get("freq_hz", 10000.0)),
                          "--v4-p3", str(args.get("current_a", 0.5)),
                          "--v4-ox-temp-c", str(args.get("temp_c", 25.0))])
    if name == "v4_subsystem_model":
        spec = f"{str(args.get('domain', '')).lower()}:{str(args.get('model', '')).lower()}"
        if spec == "electromagnetics:point_charges_coulomb":
            # Leave omitted parameters absent so only C++ supplies the defaults.
            opts = ["--v4-subsystem", spec]
            for key in ("p1", "p2", "p3"):
                if key in args:
                    opts.extend(["--v4-" + key, str(args[key])])
            return _cli_json(opts)
        return _cli_json(["--v4-subsystem", spec,
                          "--v4-p1", str(args.get("p1", 0.0)),
                          "--v4-p2", str(args.get("p2", 0.0)),
                          "--v4-p3", str(args.get("p3", 0.0))])
    if name == "v4_mcu_multiarch_run":
        return _cli_json(["--v4-mcu-arch", str(args.get("arch", "")).lower(),
                          "--v4-n-max", str(int(args.get("param", 10)))])
    if name == "v4_vhdl_fpga_run":
        cmd = ["--v4-vhdl-fpga", str(args.get("mode", "")).lower(),
               "--v4-p1", str(args.get("p1", 0.0)), "--v4-p2", str(args.get("p2", 0.0))]
        if args.get("payload"):
            cmd += ["--v4-payload", str(args["payload"])]
        return _cli_json(cmd)
    if name == "v3_hdf5_datasets":
        return _cli_json(["--v3-hdf5", str(args["path"])])
    if name == "v4_fpga_synth_pnr":
        cmd = ["--v4-fpga-synth", str(args.get("verilog", "counter")),
               "--v4-fpga-family", str(args.get("family", "ice40"))]
        if args.get("top_module"):
            cmd += ["--verilog-top", str(args["top_module"])]
        return _cli_json(cmd)
    if name == "v4_scada_bus_run":
        return _cli_json(["--v4-scada-sim", str(args.get("scenario", "tank_motor_hmi")),
                          "--v4-p1", str(args.get("setpoint", 75.0)),
                          "--v4-num-scans", str(int(args.get("scans", 16)))])
    if name == "v4_em_fem_adaptive":
        cmd = ["--v4-fem-adaptive", str(args.get("geometry", "curved_coax")),
               "--v4-p1", str(int(args.get("poly_order", 2))),
               "--v4-p2", str(int(args.get("max_levels", 3))),
               "--v4-er", str(args.get("er", 2.25))]
        if args.get("step_path"):
            cmd += ["--v4-fem-stl", str(args["step_path"])]
        return _cli_json(cmd)
    if name == "v4_quantum_tcad_run":
        spec = f"{str(args.get('node', '3nm')).lower()}:{str(args.get('architecture', 'gaafet')).lower()}"
        cmd = ["--v4-quantum-tcad", spec]
        if "gate_length_nm" in args:
            cmd += ["--v4-p1", str(args["gate_length_nm"])]
        if "vdd_v" in args:
            cmd += ["--v4-p2", str(args["vdd_v"])]
        return _cli_json(cmd)
    if name == "v3_export_ms14":
        return _cli_json(["--preset", str(session.state.get("preset", 0)), "--export-ms14", str(args["path"])])
    if name == "v3_export_pdsprj":
        return _cli_json(["--export-pdsprj", str(args["path"])])
    if name == "v3_stl_repair":
        return _cli_json(["--v3-stl-repair", str(args["input_path"]), str(args["output_path"])])
    if name == "run_kicad_pcb_drc":
        return _cli_json(["--kicad-drc", str(args["path"])])
    if name == "hdg_scpi":
        return _cli_json(["--preset", str(session.state.get("preset", 0)), "--hdg-scpi", str(args["command"])])
    if name == "gdm_scpi":
        return _cli_json(["--preset", str(session.state.get("preset", 0)), "--gdm-scpi", str(args["command"])])
    if name == "firmware_profiles_list":
        return {
            "ok": True,
            "mode": "headless",
            "profiles": [
                {"id": "gds1202b", "display_name": "GW Instek GDS-1202B", "runnable": True, "default_port": 18430},
                {"id": "nanovna_h4", "display_name": "NanoVNA-H4 v1.2.46", "runnable": True, "default_port": 18431},
                {"id": "tinysa_ultra", "display_name": "tinySA Ultra", "runnable": True, "default_port": 18435},
                {"id": "hdg3000b", "display_name": "Hantek HDG3000B", "runnable": False, "default_port": 18432},
                {"id": "gdm8341", "display_name": "GW Instek GDM-8341", "runnable": False, "default_port": 18433},
                {"id": "gpe2323", "display_name": "GPE-2323 (Modelo Conductual Nativo)", "runnable": False, "default_port": 18434},
            ],
        }
    if name in ("inject_bench_fault", "apply_rework_tool", "firmware_vm_start", "firmware_vm_stop",
                "firmware_vm_status", "firmware_vm_control", "firmware_vm_command", "firmware_vm_stimulus"):
        return {"ok": False, "requires_live_gui": True,
                "error": f"La herramienta '{name}' requiere lab_3d.exe activo con puente MCP live."}
    raise ValueError(f"Herramienta desconocida: {name}")


def _external_backend(name: str, args: dict[str, Any]) -> dict[str, Any]:
    routes = {"external_devsim_plate": ("tcad", "parallel_plate_1d", 70),
              "external_renode_thumb": ("embedded", "stm32f4_thumb", 135),
              "external_fftw_spectrum": ("dsp", "real_spectrum", 60),
              "external_verilator_adder": ("hdl", "unsigned_adder", 165),
              "external_simavr_add": ("avr", "avr_add", 105),
              "external_sigrok_uart": ("protocol", "uart_8n1", 75),
              "external_openems_waveguide": ("em", "wr42_te10", 195),
              "external_modelica_decay": ("modelica", "first_order_decay", 165),
              "external_xyce_divider": ("xyce", "dc_divider", 85)}
    domain, kind, timeout = routes[name]
    spec = next(t["inputSchema"] for t in TOOLS if t["name"] == name)
    if not isinstance(args, dict) or set(args) - set(spec["properties"]) or set(spec["required"]) - set(args):
        raise ValueError("Invalid external backend arguments")
    # Reuse the existing validated CLI route; subprocess isolates solver output from JSON-RPC.
    with tempfile.TemporaryDirectory(prefix="tec_external_") as directory:
        request = Path(directory) / "request.json"
        request.write_text(json.dumps({**args, "kind": kind}, allow_nan=False), encoding="utf-8")
        proc = subprocess.run([sys.executable, "-B", str(TOOLS_DIR / "tec_v3" / "lab_exchange.py"),
                               "model", domain, str(request)], capture_output=True,
                              text=True, encoding="utf-8", errors="replace", timeout=timeout)
        try:
            payload = json.loads(proc.stdout)
        except ValueError as exc:
            raise RuntimeError("External backend failed: " + proc.stderr[-2500:]) from exc
        if not isinstance(payload, dict) or payload.get("domain") != domain or (proc.returncode and payload.get("ok") is not False):
            raise RuntimeError("Unexpected external backend response")
        return payload


def _external_fritzing(args: dict[str, Any]) -> dict[str, Any]:
    if not isinstance(args,dict) or set(args)!={"part"} or not isinstance(args["part"],str) or not 1<=len(args["part"])<=512:
        raise ValueError("expected one catalog-relative part")
    proc=subprocess.run([sys.executable,"-B",str(TOOLS_DIR/"tec_v3"/"lab_exchange.py"),
                         "fritzing","--part="+args["part"]],capture_output=True,
                        text=True,encoding="utf-8",errors="replace",timeout=30)
    if proc.returncode:
        raise RuntimeError("Fritzing query failed: "+proc.stderr[-2000:])
    payload=json.loads(proc.stdout)
    if not isinstance(payload,dict) or payload.get("schema")!="tec.fritzing.part/1":
        raise RuntimeError("Unexpected Fritzing response")
    return payload


def handle_rpc(session: LabSession, live: LiveGuiClient | None, req: dict[str, Any]) -> dict[str, Any] | None:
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
            if live is None:
                # --headless: no discovery, launch or redirection to an open bench.
                merged.pop("connect_live_gui", None)
                merged.pop("launch_live_gui", None)
            elif live.is_connected():
                try:
                    lr = live.rpc("tools/list")
                    for lt in lr.get("result", {}).get("tools", []):
                        merged[lt["name"]] = lt
                except Exception:
                    pass
            result = {"tools": list(merged.values())}
        elif method == "tools/call":
            tname = params.get("name", "")
            targs = params.get("arguments", {})
            if tname == "external_fritzing_part":
                payload = _external_fritzing(targs)
                result = {"content": [{"type": "text", "text": json.dumps(payload, indent=2)}],
                          "isError": payload.get("ok") is not True}
            elif tname in ("external_devsim_plate", "external_renode_thumb", "external_fftw_spectrum", "external_verilator_adder", "external_simavr_add", "external_sigrok_uart", "external_openems_waveguide", "external_modelica_decay", "external_xyce_divider"):
                # Explicit independent analysis routes, not physical instrument readings.
                payload = _external_backend(tname, targs)
                result = {"content": [{"type": "text", "text": json.dumps(payload, indent=2)}],
                          "isError": payload.get("ok") is not True}
            elif tname == "live_status":
                h = live.health() if live else None
                payload = {"connected": h is not None, "url": live._discover_url() if live else None, "health": h,
                           "mode": "live_3d" if h else "headless_cli"}
                result = {"content": [{"type": "text", "text": json.dumps(payload, indent=2)}], "isError": False}
            elif live is None and tname in ("connect_live_gui", "launch_live_gui"):
                raise ValueError("Servidor iniciado con --headless: solo lab_cli")
            elif tname == "connect_live_gui":
                payload = live.connect(str(targs["url"]))
                result = {"content": [{"type": "text", "text": json.dumps(payload, indent=2)}], "isError": False}
            elif tname == "launch_live_gui":
                payload = live.launch(int(targs.get("port", 18421)), bool(targs.get("dark", False)),
                                      bool(targs.get("ai_memory_vault", False)))
                result = {"content": [{"type": "text", "text": json.dumps(payload, indent=2)}], "isError": False}
            elif live is not None and live.is_connected():
                lr = live.rpc("tools/call", {"name": tname, "arguments": targs})
                if "result" in lr:
                    result = lr["result"]
                else:
                    return {"jsonrpc": "2.0", "id": rid, "error": lr.get("error", {"code": -32000, "message": "Live RPC error"})}
            else:
                payload = dispatch_tool(session, tname, targs)
                checks_ok = tname.startswith("v4_") or tname in (
                    "arm_cortex_m_run", "memory_hierarchy_sim", "em_analyze_line_smith")
                error = checks_ok and isinstance(payload, dict) and payload.get("ok") is False
                result = {"content": [{"type": "text", "text": json.dumps(payload, indent=2)}], "isError": error}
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
    parser = argparse.ArgumentParser(description="Servidor MCP stdio del laboratorio de electrónica.")
    parser.add_argument("--headless", action="store_true",
                        help="Usar solo lab_cli, sin descubrir ni modificar una mesa 3D abierta.")
    args = parser.parse_args()
    session = LabSession()
    live = None if args.headless else LiveGuiClient()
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
        if live is not None:
            live.close()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
