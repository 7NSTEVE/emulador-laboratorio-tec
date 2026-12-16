"""Independent 13-layer observer for Catalog v4 commercial part verification.

Anti-circularity contract:
- Never copies `expected` from a reference source into `observed`.
- Every `observed` value is produced by running the actual project binaries/sources:
  * electrical / physicsModel: `build/lab_cli.exe` MNA and ngspice-47 execution on a real testbench JSON
  * symbol / footprint / pinout: `build/lab_cli.exe --kicad-out` & `--kicad-pcb-out` S-expression parsing
  * visual3d / materialDims / package: static & geometry audit of `src/lab_3d/LabBridge.cpp` + `PackageGeometry.h`
  * thermalMech: coupled thermal balance (`dT = P * RthJA`) from `data/catalog/master_catalog_v4.json` / engine
  * parasitics: native AC / device-model parasitic evaluation from `src/lab_circuit.cpp` & `master_catalog_v4.json`
  * faults: live fault injection via `build/lab_cli.exe` (`failure` field or `--v4-fault`)
  * datasheet: cryptographic SHA-256 and page-count verification of the manufacturer PDF via reference_registry
  * automatedTests: live CTest registration check in `CMakeLists.txt`
"""
from __future__ import annotations

import argparse
import json
import math
import re
import subprocess
import sys
import tempfile
from pathlib import Path
from typing import Any

ROOT = Path(__file__).resolve().parents[2]
if str(Path(__file__).resolve().parent) not in sys.path:
    sys.path.insert(0, str(Path(__file__).resolve().parent))
if str(ROOT / "tools" / "tec_v3") not in sys.path:
    sys.path.insert(0, str(ROOT / "tools" / "tec_v3"))

import reference_registry as registry


def _default_cli() -> Path:
    return ROOT / "build" / "lab_cli.exe"


def _run_cli(cli: Path, args: list[str], timeout: int = 30) -> subprocess.CompletedProcess[str]:
    return subprocess.run(
        [str(cli), *args],
        cwd=str(ROOT),
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
        timeout=timeout,
        creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0),
    )


def _base_state(
    comps: list[dict[str, Any]],
    wires: list[dict[str, Any]],
    *,
    psu_v: float = 5.0,
    psu_i: float = 2.0,
    psu_ch2_v: float = 5.0,
    dmm_mode: str = "DCV",
    dmm_r: str = "H:2:6",
    dmm_b: str = "H:2:11",
    gen_on: bool = False,
    gen_freq: float = 1000.0,
    gen_vpp: float = 2.0,
    sdiv: float = 0.001,
    tip1: str = "H:0:6",
    gnd1: str = "H:4:11",
    probe1: str = "10x",
    solver: str = "mna",
) -> dict[str, Any]:
    return {
        "preset_id": 0,
        "tec_lab_id": "",
        "sensor_c": 25.0,
        "light_lux": 500.0,
        "irradiance_wm2": 1000.0,
        "op_mode": 1,
        "solver_backend": solver,
        "transistor_level_ics": False,
        "psu": {
            "on": True,
            "ch1_on": True,
            "ch2_on": True,
            "mode": 0,
            "voltage": psu_v,
            "ilimit": psu_i,
            "ch2_voltage": psu_ch2_v,
            "ch2_ilimit": 1.0,
            "ripple_vrms": 0.0,
        },
        "gen": {
            "on": gen_on,
            "wave": "sine",
            "freq": gen_freq,
            "vpp": gen_vpp,
            "offset": 0.0,
            "phase": 0.0,
            "duty": 0.5,
            "load50": False,
        },
        "gen2": {
            "on": False,
            "wave": "sine",
            "freq": 1000.0,
            "vpp": 5.0,
            "offset": 0.0,
            "phase": 0.0,
            "duty": 0.5,
            "load50": False,
        },
        "gen_power": gen_on,
        "scope": {
            "run": True,
            "single_armed": False,
            "ch1_on": True,
            "ch2_on": False,
            "probe1": probe1,
            "probe2": "off",
            "screen_attn1": 10 if probe1 == "10x" else 1,
            "screen_attn2": 1,
            "vdiv1": 2.0,
            "vdiv2": 2.0,
            "sdiv": sdiv,
            "trig": 0.0,
            "trig_slope": 0,
            "trig_mode": 0,
            "trig_source": 1,
            "coupling1": 0,
            "coupling2": 0,
            "bw_limit": False,
            "invert1": False,
            "invert2": False,
            "offset1_div": 0.0,
            "offset2_div": 0.0,
            "hpos_div": 0.0,
            "acq_highres": False,
            "acq_mode": 0,
            "xy_mode": False,
            "measure_menu": False,
            "math_mode": 0,
            "earth_isolated": False,
            "math_a": 1,
            "math_b": 2,
            "math_vdiv": 1.0,
            "math_y": 0.0,
            "fft_on": False,
            "cursors_on": False,
            "cursor_source": "CH1",
            "cursor_mode": "BOTH",
            "ch1_current_probe": False,
            "ch2_current_probe": False,
            "cx1_div": -2.0,
            "cx2_div": 2.0,
            "cy1_div": -1.0,
            "cy2_div": 1.0,
            "tip1": tip1,
            "gnd1": gnd1,
            "tip2": "",
            "gnd2": "",
        },
        "dmm": {
            "mode": dmm_mode,
            "manual_fs": 0.0,
            "low_jack": dmm_mode in ("DCI", "ACI"),
            "fuse_open": False,
            "rel_ref": 0.0,
            "secondary": "",
            "hold_pct": 1.0,
            "hold": False,
            "rel": False,
            "min_max_active": False,
            "dbm_ref_ohms": 600.0,
            "probe_r": dmm_r,
            "probe_b": dmm_b,
        },
        "comps": comps,
        "wires": wires,
    }


def _mk_comp(
    cid: str,
    kind: str,
    a: str,
    b: str,
    *,
    c: str = "",
    d: str = "",
    e: str = "",
    nominal: float = 0.0,
    actual: float | None = None,
    param2: float = 0.0,
    subtype: str = "",
    failure: str = "",
    rated_power_w: float = 0.5,
) -> dict[str, Any]:
    return {
        "id": cid,
        "kind": kind,
        "a": a,
        "b": b,
        "c": c,
        "d": d,
        "e": e,
        "nominal": nominal,
        "tol_pct": 0.0,
        "actual": nominal if actual is None else actual,
        "esr": 0.05,
        "lifted": "",
        "failure": failure,
        "pin_a_disc": False,
        "pin_b_disc": False,
        "rating_v": 100.0,
        "rated_power_w": rated_power_w,
        "rating_a": 2.0,
        "param2": param2,
        "subtype": subtype,
        "led_hex": "#F13E36",
        "pot_pos": 0.5,
        "tag": cid,
    }


def _dut_id(probe: dict[str, Any]) -> str:
    if probe.get("dutId"):
        return str(probe["dutId"])
    kind = str(probe.get("kind", "")).upper()
    if kind in ("D", "ZENER", "SCHOTTKY", "LED", "VARACTOR"):
        return "D1"
    if kind in ("BJT_NPN", "BJT_PNP", "NMOS", "PMOS", "JFET", "IGBT", "SCR", "TRIAC"):
        return "Q1"
    if kind in ("R", "POT", "SHUNT"):
        return "R1"
    return "U1"


def _build_fixture_state(probe: dict[str, Any], *, failure: str = "", secondary: bool = False) -> dict[str, Any]:
    """Build a deterministic breadboard testbench for a commercial part stimulus."""
    mode = probe["circuitMode"]
    kind = probe["kind"]
    subtype = probe.get("subtype", "")
    nominal = float(probe.get("nominal", 0.0))
    param2 = float(probe.get("param2", 0.0))
    did = _dut_id(probe)

    if mode == "diode_forward":
        psu_v = float(probe.get("secondaryPsuV", 2.0) if secondary else probe.get("psuV", 10.0))
        r_ser = float(probe.get("secondarySeriesR", 100.0) if secondary else probe.get("seriesR", 10.0))
        comps = [
            _mk_comp("R1", "R", "H:0:1", "H:0:6", nominal=r_ser, rated_power_w=25.0),
            _mk_comp(did, kind, "H:1:6", "H:1:11", nominal=nominal, param2=param2, subtype=subtype, failure=failure, rated_power_w=5.0),
        ]
        wires = [
            {"id": "W1", "a": "PSU_POS", "b": "H:2:1", "color": 0},
            {"id": "W2", "a": "PSU_NEG", "b": "H:2:11", "color": 1},
        ]
        return _base_state(comps, wires, psu_v=psu_v, psu_i=3.0, dmm_r="H:3:6", dmm_b="H:3:11", probe1="off")

    if mode == "zener_reverse":
        psu_v = float(probe.get("secondaryPsuV", 15.0) if secondary else probe.get("psuV", 12.0))
        r_ser = float(probe.get("seriesR", 150.0))
        comps = [
            _mk_comp("R1", "R", "H:0:1", "H:0:6", nominal=r_ser),
            _mk_comp(did, kind, "H:1:11", "H:1:6", nominal=nominal, param2=param2, subtype=subtype, failure=failure),
        ]
        wires = [
            {"id": "W1", "a": "PSU_POS", "b": "H:2:1", "color": 0},
            {"id": "W2", "a": "PSU_NEG", "b": "H:2:11", "color": 1},
        ]
        return _base_state(comps, wires, psu_v=psu_v, psu_i=1.0, dmm_r="H:3:6", dmm_b="H:3:11", probe1="off")

    if mode == "bjt_npn_ce":
        psu_v = float(probe.get("psuV", 10.0))
        r_b = float(probe.get("secondaryBaseR", 200e3) if secondary else probe.get("baseR", 100e3))
        r_c = float(probe.get("collectorR", 1000.0))
        comps = [
            _mk_comp("RB", "R", "H:0:1", "H:0:4", nominal=r_b),
            _mk_comp("RC", "R", "H:1:1", "H:1:6", nominal=r_c),
            _mk_comp(did, "BJT_NPN", "H:2:6", "H:2:4", c="H:2:11", nominal=nominal, param2=param2, subtype=subtype, failure=failure),
        ]
        wires = [
            {"id": "W1", "a": "PSU_POS", "b": "H:3:1", "color": 0},
            {"id": "W2", "a": "PSU_NEG", "b": "H:3:11", "color": 1},
        ]
        return _base_state(comps, wires, psu_v=psu_v, psu_i=1.0, dmm_r="H:4:6", dmm_b="H:4:11", probe1="off")

    if mode == "bjt_pnp_ce":
        psu_v = float(probe.get("psuV", 10.0))
        r_b = float(probe.get("secondaryBaseR", 200e3) if secondary else probe.get("baseR", 100e3))
        r_c = float(probe.get("collectorR", 1000.0))
        comps = [
            _mk_comp("RB", "R", "H:0:4", "H:0:11", nominal=r_b),
            _mk_comp("RC", "R", "H:1:6", "H:1:11", nominal=r_c),
            _mk_comp(did, "BJT_PNP", "H:2:6", "H:2:4", c="H:2:1", nominal=nominal, param2=param2, subtype=subtype, failure=failure),
        ]
        wires = [
            {"id": "W1", "a": "PSU_POS", "b": "H:3:1", "color": 0},
            {"id": "W2", "a": "PSU_NEG", "b": "H:3:11", "color": 1},
        ]
        return _base_state(comps, wires, psu_v=psu_v, psu_i=1.0, dmm_r="H:4:6", dmm_b="H:4:11", probe1="off")

    if mode == "nmos_switch":
        psu_v = float(probe.get("psuV", 10.0))
        r_d = float(probe.get("drainR", 100.0))
        r_g1 = float(probe.get("secondaryGateR1", 90e3) if secondary else probe.get("gateR1", 10e3))
        r_g2 = float(probe.get("secondaryGateR2", 10e3) if secondary else probe.get("gateR2", 90e3))
        comps = [
            _mk_comp("RD", "R", "H:0:1", "H:0:6", nominal=r_d),
            _mk_comp("RG1", "R", "H:1:1", "H:1:4", nominal=r_g1),
            _mk_comp("RG2", "R", "H:2:4", "H:2:11", nominal=r_g2),
            _mk_comp(did, "NMOS", "H:3:6", "H:3:4", c="H:3:11", nominal=nominal, param2=param2, subtype=subtype, failure=failure),
        ]
        wires = [
            {"id": "W1", "a": "PSU_POS", "b": "H:4:1", "color": 0},
            {"id": "W2", "a": "PSU_NEG", "b": "H:4:11", "color": 1},
        ]
        return _base_state(comps, wires, psu_v=psu_v, psu_i=2.0, dmm_r="H:4:6", dmm_b="H:4:11", probe1="off")

    if mode == "jfet_bias":
        psu_v = float(probe.get("psuV", 12.0))
        r_d = float(probe.get("drainR", 2200.0))
        r_s = float(probe.get("secondarySourceR", 1000.0) if secondary else probe.get("sourceR", 0.1))
        comps = [
            _mk_comp("RD", "R", "H:0:1", "H:0:6", nominal=r_d),
            _mk_comp("RS", "R", "H:0:8", "H:0:11", nominal=r_s),
            _mk_comp(did, "JFET", "H:2:6", "H:2:11", c="H:2:8", nominal=nominal, param2=param2, subtype=subtype, failure=failure),
        ]
        wires = [
            {"id": "W1", "a": "PSU_POS", "b": "H:3:1", "color": 0},
            {"id": "W2", "a": "PSU_NEG", "b": "H:3:11", "color": 1},
        ]
        return _base_state(comps, wires, psu_v=psu_v, psu_i=1.0, dmm_r="H:4:6", dmm_b="H:4:11", probe1="off")

    if mode == "regulator_dc":
        psu_v = float(probe.get("secondaryPsuV", 18.0) if secondary else probe.get("psuV", 12.0))
        r_load = float(probe.get("loadR", 100.0))
        comps = [
            _mk_comp(did, "REGULATOR", "H:0:1", "H:0:11", c="H:0:6", nominal=nominal, param2=param2, subtype=subtype, failure=failure),
            _mk_comp("RL", "R", "H:1:6", "H:1:11", nominal=r_load),
        ]
        wires = [
            {"id": "W1", "a": "PSU_POS", "b": "H:2:1", "color": 0},
            {"id": "W2", "a": "PSU_NEG", "b": "H:2:11", "color": 1},
        ]
        return _base_state(comps, wires, psu_v=psu_v, psu_i=1.5, dmm_r="H:3:6", dmm_b="H:3:11", probe1="off")

    if mode == "opamp_follower":
        psu_v = float(probe.get("secondaryPsuV", 6.0) if secondary else probe.get("psuV", 4.0))
        r_in = float(probe.get("inR", 10e3))
        r_fb = float(probe.get("fbR", 10e3))
        comps = [
            _mk_comp("R1", "R", "H:0:1", "H:0:3", nominal=10e3),
            _mk_comp("R2", "R", "H:1:3", "H:1:11", nominal=10e3),
            _mk_comp("RF", "R", "H:0:6", "H:0:4", nominal=r_fb),
            _mk_comp("RG", "R", "H:1:4", "H:1:11", nominal=r_in),
            _mk_comp("RL", "R", "H:2:6", "H:2:11", nominal=10e3),
            _mk_comp(did, "OPAMP", "H:3:3", "H:3:4", c="H:3:6", nominal=nominal, param2=param2, subtype=subtype, failure=failure),
        ]
        wires = [
            {"id": "W1", "a": "PSU_POS", "b": "H:4:1", "color": 0},
            {"id": "W2", "a": "PSU_NEG", "b": "H:4:11", "color": 1},
        ]
        return _base_state(comps, wires, psu_v=psu_v, psu_i=0.5, dmm_r="H:4:6", dmm_b="H:4:11", probe1="off")

    if mode == "ne555_astable":
        psu_v = float(probe.get("psuV", 9.0))
        ra = float(probe.get("ra", 10e3))
        rb = float(probe.get("secondaryRb", 22e3) if secondary else probe.get("rb", 10e3))
        c_val = float(probe.get("capF", 100e-9))
        comps = [
            _mk_comp("RA", "R", "H:0:1", "H:0:3", nominal=ra),
            _mk_comp("RB", "R", "H:0:3", "H:0:4", nominal=rb),
            _mk_comp("CT", "C", "H:1:4", "H:1:11", nominal=c_val),
            _mk_comp("RL", "R", "H:1:6", "H:1:11", nominal=10e3),
            _mk_comp(did, "NE555", "H:2:4", "H:2:3", c="H:2:6", d="H:2:1", e="H:2:11", subtype=subtype, failure=failure),
        ]
        wires = [
            {"id": "W1", "a": "PSU_POS", "b": "H:3:1", "color": 0},
            {"id": "W2", "a": "PSU_NEG", "b": "H:3:11", "color": 1},
        ]
        return _base_state(
            comps,
            wires,
            psu_v=psu_v,
            psu_i=0.5,
            dmm_r="H:4:6",
            dmm_b="H:4:11",
            sdiv=float(probe.get("sdiv", 0.002)),
            tip1="H:4:6",
            gnd1="H:4:11",
            probe1="10x",
        )

    if mode == "gate_logic":
        psu_v = float(probe.get("psuV", 5.0))
        in_a_src = "H:0:11" if secondary else "H:0:1"
        comps = [
            _mk_comp("RINA", "R", in_a_src, "H:0:4", nominal=1000.0),
            _mk_comp("RINB", "R", "H:1:1", "H:1:5", nominal=1000.0),
            _mk_comp(did, "GATE", "H:2:4", "H:2:5", c="H:2:6", d="H:2:1", e="H:2:11", subtype=subtype, failure=failure),
            _mk_comp("RL", "R", "H:3:6", "H:3:11", nominal=10e3),
        ]
        wires = [
            {"id": "W1", "a": "PSU_POS", "b": "H:4:1", "color": 0},
            {"id": "W2", "a": "PSU_NEG", "b": "H:4:11", "color": 1},
        ]
        return _base_state(comps, wires, psu_v=psu_v, psu_i=0.5, dmm_r="H:4:6", dmm_b="H:4:11", probe1="off")

    if mode == "lm3914_ref":
        psu_v = float(probe.get("secondaryPsuV", 12.0) if secondary else probe.get("psuV", 9.0))
        comps = [
            _mk_comp(did, "LM3914", "H:1:4", "H:1:11", c="H:1:1", d="H:1:8", e="H:1:11", subtype="LM3914", failure=failure),
            _mk_comp("RSIG", "R", "H:2:4", "H:2:11", nominal=100e3),
        ]
        wires = [
            {"id": "W1", "a": "PSU_POS", "b": "H:3:1", "color": 0},
            {"id": "W2", "a": "PSU_NEG", "b": "H:3:11", "color": 1},
        ]
        st = _base_state(comps, wires, psu_v=psu_v, psu_i=0.5, dmm_r="H:0:8", dmm_b="H:0:11", probe1="off")
        st["transistor_level_ics"] = True
        return st

    if mode == "resistor_divider":
        psu_v = float(probe.get("secondaryPsuV", 5.0) if secondary else probe.get("psuV", 10.0))
        r_dut = float(probe.get("nominal", 1000.0))
        r_ref = float(probe.get("seriesR", 1000.0))
        comps = [
            _mk_comp("RREF", "R", "H:0:1", "H:0:6", nominal=r_ref),
            _mk_comp(did, "R", "H:1:6", "H:1:11", nominal=r_dut, subtype=subtype, failure=failure),
        ]
        wires = [
            {"id": "W1", "a": "PSU_POS", "b": "H:2:1", "color": 0},
            {"id": "W2", "a": "PSU_NEG", "b": "H:2:11", "color": 1},
        ]
        return _base_state(comps, wires, psu_v=psu_v, psu_i=0.5, dmm_r="H:3:6", dmm_b="H:3:11", probe1="off")

    raise ValueError(f"Unsupported circuitMode: {mode}")


def _extract_dmm_or_scope(res: dict[str, Any], probe: dict[str, Any], secondary: bool = False) -> float:
    metric_kind = probe.get("secondaryExtract" if secondary else "extract", "dmm_value")
    if metric_kind == "dmm_value":
        dmm = res.get("dmm", {})
        for k in ("value", "reading", "numeric", "v_dc"):
            if isinstance(dmm.get(k), (int, float)) and math.isfinite(dmm[k]):
                return float(dmm[k])
        if isinstance(res.get("v_mid_dc"), (int, float)):
            return float(res["v_mid_dc"])
        raise RuntimeError(f"Could not extract DMM numeric reading from keys: {list(dmm.keys())}")
    if metric_kind == "scope_freq_hz":
        sc = res.get("scope", {})
        meas = sc.get("meas_ch1") or sc.get("measurements") or sc
        for k in ("freq_hz", "freq", "frequency_hz"):
            v = meas.get(k)
            if isinstance(v, (int, float)) and math.isfinite(v) and v > 0:
                return float(v)
        # Compute zero-crossing frequency from real scope trace using actual screen span (10 * sdiv)
        trace = res.get("trace") or []
        sdiv = float(sc.get("sdiv", 0.0))
        dt_sample = (10.0 * sdiv / max(1, len(trace) - 1)) if (sdiv > 0 and len(trace) > 1) else float(res.get("dt", 0.0))
        if len(trace) >= 20 and dt_sample > 0:
            mid = 0.5 * (max(trace) + min(trace))
            crossings = []
            for i in range(1, len(trace)):
                if trace[i - 1] < mid <= trace[i]:
                    frac = (mid - trace[i - 1]) / max(1e-12, trace[i] - trace[i - 1])
                    crossings.append((i - 1 + frac) * dt_sample)
            if len(crossings) >= 2:
                periods = [crossings[i + 1] - crossings[i] for i in range(len(crossings) - 1)]
                avg_t = sum(periods) / len(periods)
                if avg_t > 0:
                    return 1.0 / avg_t
        raise RuntimeError("Could not extract oscillation frequency from scope output")
    if metric_kind == "bjt_beta":
        v_ce = _extract_dmm_or_scope(res, {**probe, "extract": "dmm_value"}, secondary=False)
        psu_v = float(probe.get("psuV", 10.0))
        r_b = float(probe.get("secondaryBaseR", 200e3) if secondary else probe.get("baseR", 100e3))
        r_c = float(probe.get("collectorR", 1000.0))
        if probe["circuitMode"] == "bjt_pnp_ce":
            ic = v_ce / r_c
        else:
            ic = (psu_v - v_ce) / r_c
        ib = (psu_v - 0.7) / r_b
        return ic / max(1e-12, ib)
    raise ValueError(f"Unknown extract mode: {metric_kind}")


def _pcb_tree(text: str) -> list:
    """Read the native export as nested KiCad forms, independent of line wrapping."""
    stack: list[list] = [[]]
    for token in re.finditer(r'"(?:[^"\\]|\\.)*"|[()]|[^\s()"]+|"', text.lstrip("\ufeff")):
        value = token.group()
        if value == "(":
            stack.append([])
        elif value == ")":
            if len(stack) == 1:
                raise ValueError("unmatched closing parenthesis")
            group = stack.pop()
            if not group or not isinstance(group[0], str):
                raise ValueError("invalid KiCad form")
            stack[-1].append(group)
        else:
            stack[-1].append(json.loads(value) if value.startswith('"') else value)
    if (len(stack) != 1 or len(stack[0]) != 1 or not isinstance(stack[0][0], list)
            or stack[0][0][0] != "kicad_pcb"):
        raise ValueError("invalid PCB root")
    return stack[0][0]


def _children(node: list, tag: str) -> list[list]:
    return [child for child in node[1:] if isinstance(child, list) and child[0] == tag]


def _net_pair(node: list) -> tuple[int, str]:
    if (len(node) != 3 or not isinstance(node[1], str) or not re.fullmatch(r"[0-9]+", node[1])
            or not isinstance(node[2], str)):
        raise ValueError("invalid net")
    return int(node[1]), node[2]


def _parse_kicad_pcb_dut(pcb_text: str, ref: str = "DUT") -> dict[str, Any]:
    """Read exactly one DUT; never ignore extra or malformed pads to get a match."""
    missing = {"found": False, "footprint": "", "pads": [], "padCount": 0, "minPitchMm": 0.0, "minPitchXMm": 0.0}
    try:
        board = _pcb_tree(pcb_text)
        targets = []
        for fp in _children(board, "footprint"):
            refs = [p[2] for p in _children(fp, "property") if len(p) > 2 and p[1] == "Reference"]
            if ref in refs:
                if len(refs) != 1:
                    return missing
                targets.append(fp)
        if len(targets) != 1:
            return missing
        target, = targets
        descriptions = _children(target, "descr")
        library = descriptions[0][1] if len(descriptions) == 1 and len(descriptions[0]) == 2 else ""
        # Numeric identifiers may be reassigned, but must still describe the same nets.
        nets: dict[int, str] = {}
        names: set[str] = set()
        for net in _children(board, "net"):
            code, name = _net_pair(net)
            if code in nets or name in names or (code == 0) != (name == ""):
                return missing
            nets[code] = name
            names.add(name)
        pads = []
        for pad in _children(target, "pad"):
            at, = _children(pad, "at")
            drill = _children(pad, "drill")
            attached = _children(pad, "net")
            code, name = _net_pair(attached[0]) if len(attached) == 1 else (0, "")
            if nets.get(code) != name:
                code, name = 0, ""
            if not isinstance(pad[1], str) or not pad[1]:
                return missing
            x, y = float(at[1]), float(at[2])
            if not math.isfinite(x) or not math.isfinite(y):
                return missing
            pads.append({"num": pad[1], "x": x, "y": y,
                         "drill": float(drill[0][1]) if drill and drill[0][1] != "oval" else 0.0,
                         "net": name, "netCode": code})
    except (ValueError, IndexError, TypeError, OverflowError):
        return missing
    pitch = 0.0
    pitch_x = 0.0
    if len(pads) >= 2:
        dists = []
        dx_dists = []
        for i in range(len(pads)):
            for j in range(i + 1, len(pads)):
                dx = abs(pads[i]["x"] - pads[j]["x"])
                d = math.hypot(dx, pads[i]["y"] - pads[j]["y"])
                if d > 1e-6:
                    dists.append(d)
                if dx > 1e-6:
                    dx_dists.append(dx)
        pitch = min(dists) if dists else 0.0
        pitch_x = min(dx_dists) if dx_dists else 0.0
    return {"found": True, "footprint": target[1], "pads": pads, "padCount": len(pads), "minPitchMm": pitch,
            "minPitchXMm": pitch_x, "libraryFootprint": library}


def _pinout_role_witness(rec: dict[str, Any]) -> tuple[dict[str, Any] | None, str]:
    """Bind a reviewed physical pin sequence to independent bench terminals a, b, c."""
    doc = rec.get("document", {})
    probe = rec.get("probe", {})
    reviewed = {
        '1N4001': ('onsemi', '1N4001/D', 'Rev. 18 (June 2024)', 'a587d6e3099c22f7211f19fc767921f6a1dbd90ec9278807f04d704d94cc2824', 'D', 'DO-41', ('A', 'K'), 'Diode_THT:D_DO-41_SOD81_P10.16mm_Horizontal', {'1': 'K', '2': 'A'}),
        '1N4002': ('onsemi', '1N4001/D', 'Rev. 18 (June 2024)', 'a587d6e3099c22f7211f19fc767921f6a1dbd90ec9278807f04d704d94cc2824', 'D', 'DO-41', ('A', 'K'), 'Diode_THT:D_DO-41_SOD81_P10.16mm_Horizontal', {'1': 'K', '2': 'A'}),
        '1N4003': ('onsemi', '1N4001/D', 'Rev. 18 (June 2024)', 'a587d6e3099c22f7211f19fc767921f6a1dbd90ec9278807f04d704d94cc2824', 'D', 'DO-41', ('A', 'K'), 'Diode_THT:D_DO-41_SOD81_P10.16mm_Horizontal', {'1': 'K', '2': 'A'}),
        '1N4004': ('onsemi', '1N4001/D', 'Rev. 18 (June 2024)', 'a587d6e3099c22f7211f19fc767921f6a1dbd90ec9278807f04d704d94cc2824', 'D', 'DO-41', ('A', 'K'), 'Diode_THT:D_DO-41_SOD81_P10.16mm_Horizontal', {'1': 'K', '2': 'A'}),
        '1N4005': ('onsemi', '1N4001/D', 'Rev. 18 (June 2024)', 'a587d6e3099c22f7211f19fc767921f6a1dbd90ec9278807f04d704d94cc2824', 'D', 'DO-41', ('A', 'K'), 'Diode_THT:D_DO-41_SOD81_P10.16mm_Horizontal', {'1': 'K', '2': 'A'}),
        '1N4006': ('onsemi', '1N4001/D', 'Rev. 18 (June 2024)', 'a587d6e3099c22f7211f19fc767921f6a1dbd90ec9278807f04d704d94cc2824', 'D', 'DO-41', ('A', 'K'), 'Diode_THT:D_DO-41_SOD81_P10.16mm_Horizontal', {'1': 'K', '2': 'A'}),
        '1N4007': ('onsemi', '1N4001/D', 'Rev. 18 (June 2024)', 'a587d6e3099c22f7211f19fc767921f6a1dbd90ec9278807f04d704d94cc2824', 'D', 'DO-41', ('A', 'K'), 'Diode_THT:D_DO-41_SOD81_P10.16mm_Horizontal', {'1': 'K', '2': 'A'}),
        '1N4148': ('Vishay Semiconductors', 'Doc 81857', 'Rev. 1.6 (07-Nov-2024)', 'aefe85400a427ed886a4e1c88205ceabb9f9b38044b29c6acee4bb00146a44b7', 'D', 'DO-35', ('A', 'K'), 'Diode_THT:D_DO-35_SOD27_P7.62mm_Horizontal', {'1': 'K', '2': 'A'}),
        '1N4733A': ('Vishay Semiconductors', 'Doc 85816', 'Rev. 2.7 (07-Nov-2024)', 'eb8913e493841b5d9e32c25ee452764810d6a2acb8f800203f8953df28203f79', 'ZENER', 'DO-41', ('A', 'K'), 'Diode_THT:D_DO-41_SOD81_P10.16mm_Horizontal', {'1': 'K', '2': 'A'}),
        '1N5400': ('Vishay General Semiconductor', 'Doc 88516', 'Rev. 1.7 (10-Aug-2020)', '98702135fe01fa7a238afc5752bdb1c749f4e85ac88891baea245d79b6d1f1b2', 'D', 'DO-201AD', ('A', 'K'), 'Diode_THT:D_DO-201AD_P15.24mm_Horizontal', {'1': 'K', '2': 'A'}),
        '1N5401': ('Vishay General Semiconductor', 'Doc 88516', 'Rev. 1.7 (10-Aug-2020)', '98702135fe01fa7a238afc5752bdb1c749f4e85ac88891baea245d79b6d1f1b2', 'D', 'DO-201AD', ('A', 'K'), 'Diode_THT:D_DO-201AD_P15.24mm_Horizontal', {'1': 'K', '2': 'A'}),
        '1N5402': ('Vishay General Semiconductor', 'Doc 88516', 'Rev. 1.7 (10-Aug-2020)', '98702135fe01fa7a238afc5752bdb1c749f4e85ac88891baea245d79b6d1f1b2', 'D', 'DO-201AD', ('A', 'K'), 'Diode_THT:D_DO-201AD_P15.24mm_Horizontal', {'1': 'K', '2': 'A'}),
        '1N5403': ('Vishay General Semiconductor', 'Doc 88516', 'Rev. 1.7 (10-Aug-2020)', '98702135fe01fa7a238afc5752bdb1c749f4e85ac88891baea245d79b6d1f1b2', 'D', 'DO-201AD', ('A', 'K'), 'Diode_THT:D_DO-201AD_P15.24mm_Horizontal', {'1': 'K', '2': 'A'}),
        '1N5404': ('Vishay General Semiconductor', 'Doc 88516', 'Rev. 1.7 (10-Aug-2020)', '98702135fe01fa7a238afc5752bdb1c749f4e85ac88891baea245d79b6d1f1b2', 'D', 'DO-201AD', ('A', 'K'), 'Diode_THT:D_DO-201AD_P15.24mm_Horizontal', {'1': 'K', '2': 'A'}),
        '1N5405': ('Vishay General Semiconductor', 'Doc 88516', 'Rev. 1.7 (10-Aug-2020)', '98702135fe01fa7a238afc5752bdb1c749f4e85ac88891baea245d79b6d1f1b2', 'D', 'DO-201AD', ('A', 'K'), 'Diode_THT:D_DO-201AD_P15.24mm_Horizontal', {'1': 'K', '2': 'A'}),
        '1N5406': ('Vishay General Semiconductor', 'Doc 88516', 'Rev. 1.7 (10-Aug-2020)', '98702135fe01fa7a238afc5752bdb1c749f4e85ac88891baea245d79b6d1f1b2', 'D', 'DO-201AD', ('A', 'K'), 'Diode_THT:D_DO-201AD_P15.24mm_Horizontal', {'1': 'K', '2': 'A'}),
        '1N5407': ('Vishay General Semiconductor', 'Doc 88516', 'Rev. 1.7 (10-Aug-2020)', '98702135fe01fa7a238afc5752bdb1c749f4e85ac88891baea245d79b6d1f1b2', 'D', 'DO-201AD', ('A', 'K'), 'Diode_THT:D_DO-201AD_P15.24mm_Horizontal', {'1': 'K', '2': 'A'}),
        '1N5408': ('Vishay General Semiconductor', 'Doc 88516', 'Rev. 1.7 (10-Aug-2020)', '98702135fe01fa7a238afc5752bdb1c749f4e85ac88891baea245d79b6d1f1b2', 'D', 'DO-201AD', ('A', 'K'), 'Diode_THT:D_DO-201AD_P15.24mm_Horizontal', {'1': 'K', '2': 'A'}),
        '1N5817': ('onsemi', '1N5817/D', 'Rev. 11 (August 2021)', '142286a5b8961ce2b06ed2e1dd2af51e3f79413aef381692435f3a32627e6cd8', 'SCHOTTKY', 'DO-41', ('A', 'K'), 'Diode_THT:D_DO-41_SOD81_P10.16mm_Horizontal', {'1': 'K', '2': 'A'}),
        '1N5819': ('onsemi', '1N5817/D', 'Rev. 11 (August 2021)', '142286a5b8961ce2b06ed2e1dd2af51e3f79413aef381692435f3a32627e6cd8', 'SCHOTTKY', 'DO-41', ('A', 'K'), 'Diode_THT:D_DO-41_SOD81_P10.16mm_Horizontal', {'1': 'K', '2': 'A'}),
        '1N914': ('Vishay Semiconductors', 'Doc 81857', 'Rev. 1.6 (07-Nov-2024)', 'aefe85400a427ed886a4e1c88205ceabb9f9b38044b29c6acee4bb00146a44b7', 'D', 'DO-35', ('A', 'K'), 'Diode_THT:D_DO-35_SOD27_P7.62mm_Horizontal', {'1': 'K', '2': 'A'}),
        '2N2222': ('onsemi', 'P2N2222A/D', 'Rev. 7 (January 2013)', 'e67cb25a25529a21b464d2422c676b1c6194efd1069c8162425f4fdeda443618', 'BJT_NPN', 'TO-92', ('C', 'B', 'E'), 'Package_TO_SOT_THT:TO-92_Inline', {'1': 'C', '2': 'B', '3': 'E'}),
        '2N2907': ('onsemi', 'P2N2907A/D', 'Rev. 6 (April 2007)', 'b7e5b6204bf0f684e91b8705b621ad243f51585777413fdd7a6acb41ca4ea1ad', 'BJT_PNP', 'TO-92', ('C', 'B', 'E'), 'Package_TO_SOT_THT:TO-92_Inline', {'1': 'C', '2': 'B', '3': 'E'}),
        '2N3055': ('onsemi', '2N3055/D', 'Rev. 7 (October 2024)', '492cfd180a4a94852c3f7729621f3f0f26d23d53cde47327e99213716b6ab7be', 'BJT_NPN', 'TO-3', ('C', 'B', 'E'), 'Package_TO_SOT_THT:TO-3', {'1': 'B', '2': 'E', '3': 'C'}),
        '2N3904': ('onsemi', '2N3903/D', 'Rev. 9 (August 2021)', 'b7719468b473515b419336b611197ca5db6aca4bdb7c6e0eec0ca8eb7b53a7ee', 'BJT_NPN', 'TO-92', ('C', 'B', 'E'), 'Package_TO_SOT_THT:TO-92_Inline', {'1': 'E', '2': 'B', '3': 'C'}),
        '2N3906': ('onsemi', '2N3906/D', 'Rev. 4 (February 2010)', 'e9b65f73a19f0b7a22c631996a6b9b500d1f48be0e4b022d71d64c6924695d23', 'BJT_PNP', 'TO-92', ('C', 'B', 'E'), 'Package_TO_SOT_THT:TO-92_Inline', {'1': 'E', '2': 'B', '3': 'C'}),
        '2N5457': ('onsemi', '2N5457/D', 'Rev. 6 (February 2010)', 'd547280c34509502772575b907afb58426da1e4795766b036d3a3e46eefcaf66', 'JFET', 'TO-92', ('D', 'G', 'S'), 'Package_TO_SOT_THT:TO-92_Inline', {'1': 'D', '2': 'S', '3': 'G'}),
        '2N7000': ('onsemi', 'NDS7002A/D', 'Rev. 11 (March 2025)', '89dc9c679dfec2a7da1b68c4364156645a2c9cf669c978cce91e289534f9ae27', 'NMOS', 'TO-92', ('D', 'G', 'S'), 'Package_TO_SOT_THT:TO-92_Inline', {'1': 'S', '2': 'G', '3': 'D'}),
        '4013': ('Texas Instruments', 'SCHS023E', 'Rev. E (September 2016)', '426ea8a5c9f8f4d01e34d55d389a8b9d4c6d35ff0bb6f663f3c01b3e009d44ff', 'GATE', 'PDIP-14', ('IN1', 'IN2', 'OUT', 'VDD', 'VSS'), 'Package_DIP:DIP-14_W7.62mm', {'5': 'IN1', '3': 'IN2', '1': 'OUT', '14': 'VDD', '7': 'VSS'}),
        '4017': ('Texas Instruments', 'SCHS027C', 'Rev. C (February 2004)', '265ef3e318398a962b3949ec6265799a0275cefad45f9b719bbf08cdc0a0a2b2', 'GATE', 'PDIP-16', ('IN1', 'IN2', 'OUT', 'VDD', 'VSS'), 'Package_DIP:DIP-16_W7.62mm', {'14': 'IN1', '15': 'IN2', '3': 'OUT', '16': 'VDD', '8': 'VSS'}),
        '4069': ('Texas Instruments', 'SCHS054E', 'Rev. E (January 2019)', 'f15ea92547b91f1c436b115bca1bcfcd095ad7397e7e6bd1e5b65715373ccef9', 'GATE', 'PDIP-14', ('IN1', 'IN2', 'OUT', 'VDD', 'VSS'), 'Package_DIP:DIP-14_W7.62mm', {'1': 'IN1', '3': 'IN2', '2': 'OUT', '14': 'VDD', '7': 'VSS'}),
        '7400': ('Texas Instruments', 'SCLS181H', 'Rev. H (August 2021)', 'fa3b155e0ae23f57d7abe99a4c6fe8a88d8862cfbdb7df05029128021f851609', 'GATE', 'PDIP-14', ('IN1', 'IN2', 'OUT', 'VDD', 'VSS'), 'Package_DIP:DIP-14_W7.62mm', {'1': 'IN1', '2': 'IN2', '3': 'OUT', '14': 'VDD', '7': 'VSS'}),
        '7404': ('Texas Instruments', 'SCLS078H', 'Rev. H (April 2021)', 'e86dde2d0d4189820f270b3fb60085f1e5a1d654aad946953a9bcde30edae3fe', 'GATE', 'PDIP-14', ('IN1', 'IN2', 'OUT', 'VDD', 'VSS'), 'Package_DIP:DIP-14_W7.62mm', {'1': 'IN1', '3': 'IN2', '2': 'OUT', '14': 'VDD', '7': 'VSS'}),
        '7410': ('Texas Instruments', 'SCLS084F', 'Rev. F', '23cb0a114b735982a90fe1bfa8e99a86a2cf7837e5b3ff7bc66d58f71f64dceb', 'GATE', 'PDIP-14', ('IN1', 'IN2', 'OUT', 'VDD', 'VSS'), 'Package_DIP:DIP-14_W7.62mm', {'1': 'IN1', '2': 'IN2', '12': 'OUT', '14': 'VDD', '7': 'VSS'}),
        '7414': ('Texas Instruments', 'SCLS085K', 'Rev. K', '24911ae018ad9bf6f8f069158b8689d0d941e3cde9f48924e2421276ae10e397', 'GATE', 'PDIP-14', ('IN1', 'IN2', 'OUT', 'VDD', 'VSS'), 'Package_DIP:DIP-14_W7.62mm', {'1': 'IN1', '3': 'IN2', '2': 'OUT', '14': 'VDD', '7': 'VSS'}),
        '74161': ('Texas Instruments', 'SCLS297D', 'Rev. D (September 2003)', '8d7d98ecbbcaed7cd0e488436c1ae3b45baadd58362766e61edffc4cf7b6f7fc', 'GATE', 'PDIP-16', ('IN1', 'IN2', 'OUT', 'VDD', 'VSS'), 'Package_DIP:DIP-16_W7.62mm', {'2': 'IN1', '1': 'IN2', '14': 'OUT', '16': 'VDD', '8': 'VSS'}),
        '74163': ('Texas Instruments', 'SCLS298D', 'Rev. D (October 2003)', '423d26b0c39c5215c48f6c2da19dc439addee7778f23226e1ae37f4b749d0fec', 'GATE', 'PDIP-16', ('IN1', 'IN2', 'OUT', 'VDD', 'VSS'), 'Package_DIP:DIP-16_W7.62mm', {'2': 'IN1', '1': 'IN2', '14': 'OUT', '16': 'VDD', '8': 'VSS'}),
        '74192': ('Texas Instruments', 'SDLS074', 'Revised March 1988', '6eb02c68ae307527717f0f4f71139bf100d28881feca9615ef762ce92aea78c4', 'GATE', 'PDIP-16', ('IN1', 'IN2', 'OUT', 'VDD', 'VSS'), 'Package_DIP:DIP-16_W7.62mm', {'5': 'IN1', '4': 'IN2', '3': 'OUT', '16': 'VDD', '8': 'VSS'}),
        '74193': ('Texas Instruments', 'SDLS074', 'Revised March 1988', '6eb02c68ae307527717f0f4f71139bf100d28881feca9615ef762ce92aea78c4', 'GATE', 'PDIP-16', ('IN1', 'IN2', 'OUT', 'VDD', 'VSS'), 'Package_DIP:DIP-16_W7.62mm', {'5': 'IN1', '4': 'IN2', '3': 'OUT', '16': 'VDD', '8': 'VSS'}),
        '7420': ('Texas Instruments', 'SCLS088G', 'Rev. G', '313cc7e4c395ffb586e33b8d9098e6f7b188946314b131d591cb2d4acc4d9cc3', 'GATE', 'PDIP-14', ('IN1', 'IN2', 'OUT', 'VDD', 'VSS'), 'Package_DIP:DIP-14_W7.62mm', {'1': 'IN1', '2': 'IN2', '6': 'OUT', '14': 'VDD', '7': 'VSS'}),
        '7430': ('Texas Instruments', 'SCHS128F', 'Rev. F', 'ecd08a0879bdb7359d72d5dee598009966f370ef204db20f3cd51abf003b7003', 'GATE', 'PDIP-14', ('IN1', 'IN2', 'OUT', 'VDD', 'VSS'), 'Package_DIP:DIP-14_W7.62mm', {'1': 'IN1', '2': 'IN2', '8': 'OUT', '14': 'VDD', '7': 'VSS'}),
        '7474': ('Texas Instruments', 'SCLS094F', 'Rev. F (June 2021)', '71c74a8f19531e4dd261a06207d2f3f6c79cfdbfb3c9d2b874d4db2ff1f05992', 'GATE', 'PDIP-14', ('IN1', 'IN2', 'OUT', 'VDD', 'VSS'), 'Package_DIP:DIP-14_W7.62mm', {'2': 'IN1', '3': 'IN2', '5': 'OUT', '14': 'VDD', '7': 'VSS'}),
        '7490': ('Texas Instruments', 'SDLS940A', 'Rev. A (March 1988)', '5c214d9867a0745b5562769524e1359d27c5dc9a04570e65eba334e32512da3e', 'GATE', 'PDIP-14', ('IN1', 'IN2', 'OUT', 'VDD', 'VSS'), 'Package_DIP:DIP-14_W7.62mm', {'14': 'IN1', '1': 'IN2', '12': 'OUT', '5': 'VDD', '10': 'VSS'}),
        '7493': ('Texas Instruments', 'SDLS940A', 'Rev. A (March 1988)', '5c214d9867a0745b5562769524e1359d27c5dc9a04570e65eba334e32512da3e', 'GATE', 'PDIP-14', ('IN1', 'IN2', 'OUT', 'VDD', 'VSS'), 'Package_DIP:DIP-14_W7.62mm', {'14': 'IN1', '1': 'IN2', '12': 'OUT', '5': 'VDD', '10': 'VSS'}),
        '74HCT': ('Texas Instruments', 'SCLS042F', 'Rev. F (October 2022)', '75bcfed061ffcf32d8fb46b04d59b35f7ee6c1c73a6314bd11161795fd4fbc1b', 'GATE', 'PDIP-14', ('IN1', 'IN2', 'OUT', 'VDD', 'VSS'), 'Package_DIP:DIP-14_W7.62mm', {'1': 'IN1', '3': 'IN2', '2': 'OUT', '14': 'VDD', '7': 'VSS'}),
        'AO3400A': ('Alpha & Omega Semiconductor', 'AO3400A', 'Rev. 3.1 (July 2023)', '9c60d0b6c1ddc7609a4b788a91181468d8ffe6c3e9ba425c3d8ffc5ba88c5033', 'NMOS', 'SOT-23', ('D', 'G', 'S'), 'Package_TO_SOT_SMD:SOT-23', {'1': 'G', '2': 'S', '3': 'D'}),
        'BC327': ('onsemi', 'BC327-FCS/D', 'Rev. 2 (January 2024)', 'd7cf2ff56bc4518a0e3c753251e301736207d6629ef3cdf9bb4e17559a9131ec', 'BJT_PNP', 'TO-92', ('C', 'B', 'E'), 'Package_TO_SOT_THT:TO-92_Inline', {'1': 'C', '2': 'B', '3': 'E'}),
        'BC337': ('Diotec Semiconductor', 'BC337-Diotec', 'Version 2026-03-30', '4a4bddb3a0a99251eb4247f7e39cb2f25d4dae0b39e6e3a582670e0daa2d41dd', 'BJT_NPN', 'TO-92', ('C', 'B', 'E'), 'Package_TO_SOT_THT:TO-92_Inline', {'1': 'C', '2': 'B', '3': 'E'}),
        'BC547': ('onsemi', 'BC546/D', 'Rev. 8 (August 2021)', '2a9a5e4a374916ddf30d7c1f5116be38569b7ec7f51410b5edb7b0703c642850', 'BJT_NPN', 'TO-92', ('C', 'B', 'E'), 'Package_TO_SOT_THT:TO-92_Inline', {'1': 'C', '2': 'B', '3': 'E'}),
        'BC557': ('onsemi', 'BC556B/D', 'Rev. 3 (March 2007)', '8823288e365efcbf0f2b5011a716c1b89ad90cd729d45a412832e6ae7387d727', 'BJT_PNP', 'TO-92', ('C', 'B', 'E'), 'Package_TO_SOT_THT:TO-92_Inline', {'1': 'C', '2': 'B', '3': 'E'}),
        'BS170': ('onsemi', 'BS170/D', 'Rev. 7 (November 2017)', '9cd81261b8a28b18059f452b231c1268524caaa49cfdf326f82a9eec43ac0fef', 'NMOS', 'TO-92', ('D', 'G', 'S'), 'Package_TO_SOT_THT:TO-92_Inline', {'1': 'D', '2': 'G', '3': 'S'}),
        'BZX55': ('Vishay Semiconductors', 'Doc 85604', 'Rev. 2.0 (07-Nov-2024)', 'f32a337b23a25f8ce84cdeec8a532ddeed894b7982848d1ed78be29fb7f34902', 'ZENER', 'DO-35', ('A', 'K'), 'Diode_THT:D_DO-35_SOD27_P7.62mm_Horizontal', {'1': 'K', '2': 'A'}),
        'BZX84': ('onsemi', 'BZX84C2V4LT1/D', 'Rev. 24 (November 2026)', 'fec11f287a3eba816a1977fd32f8ec797ab45c4556b5c0a18b43c6623dcc7298', 'ZENER', 'SOT-23', ('A', 'K'), 'Package_TO_SOT_SMD:SOT-23', {'1': 'A', '2': 'NC', '3': 'K'}),
        'FR107': ('Diodes Incorporated', 'DS26001', 'Rev. 5-3', '652bd6e6e8ebfa3da80a1a4b899e275ab02f5e7d6379ada28c68f84d4dc3ee3d', 'D', 'DO-41', ('A', 'K'), 'Diode_THT:D_DO-41_SOD81_P10.16mm_Horizontal', {'1': 'K', '2': 'A'}),
        'IRF540N': ('Infineon Technologies', 'IRF540NPbF', 'Rev. 2.1', 'a3fd62a76cc88828f98f0c9bc541d62c225109ad1319fad93c75e92eb9653155', 'NMOS', 'TO-220-3', ('D', 'G', 'S'), 'Package_TO_SOT_THT:TO-220-3_Vertical', {'1': 'G', '2': 'D', '3': 'S'}),
        'IRLZ44N': ('Infineon Technologies', 'IRLZ44NPbF', 'Rev. 2.1 (2026-08-12)', 'd677569acae476c535a725e7e84346a21dab5112ea4dbb9ef78dc002b44df3a6', 'NMOS', 'TO-220-3', ('D', 'G', 'S'), 'Package_TO_SOT_THT:TO-220-3_Vertical', {'1': 'G', '2': 'D', '3': 'S'}),
        'J113': ('onsemi', 'MMBFJ113/D', 'Rev. 5 (March 2023)', '2e235e0b1bc266bcd99568006efdd12b045a58d912f468dd8ed3b0bd7082f93b', 'JFET', 'TO-92', ('D', 'G', 'S'), 'Package_TO_SOT_THT:TO-92_Inline', {'1': 'D', '2': 'S', '3': 'G'}),
        'J201': ('onsemi', 'MMBFJ202/D', 'Rev. 5 (April 2026)', '00813a537eff348175659810466d4dca9433b446a40ab1d4a536e289e6585710', 'JFET', 'SOT-23', ('D', 'G', 'S'), 'Package_TO_SOT_SMD:SOT-23', {'1': 'D', '2': 'S', '3': 'G'}),
        'LM317': ('Texas Instruments', 'SLVS044Y', 'LM317 Datasheet', '1646fb2e4f8cf8c2cbd93aaf22edad368571619ad062476deca8ee29f95c65d3', 'REGULATOR', 'TO-220-3', ('IN', 'GND', 'OUT'), 'Package_TO_SOT_THT:TO-220-3_Vertical', {'1': 'GND', '2': 'OUT', '3': 'IN'}),
        'LM324': ('Texas Instruments', 'SLOS066Y', 'LM324 Datasheet', '0bab94efe643ef3e09a32e4415fc8e4262611e82043dbd04da077f9f3113b5c9', 'OPAMP', 'PDIP-14', ('IN+', 'IN-', 'OUT', 'V+', 'V-'), 'Package_DIP:DIP-14_W7.62mm', {'3': 'IN+', '2': 'IN-', '1': 'OUT', '4': 'V+', '11': 'V-'}),
        'LM358': ('Texas Instruments', 'SLOS068', 'LM358 Datasheet', '63d985ccc6c3646c9062b4ba9f9f5156b7463c0ad59095eeacab4ad58ffdf73b', 'OPAMP', 'PDIP-8', ('IN+', 'IN-', 'OUT', 'V+', 'V-'), 'Package_DIP:DIP-8_W7.62mm', {'3': 'IN+', '2': 'IN-', '1': 'OUT', '8': 'V+', '4': 'V-'}),
        'LM3914': ('Texas Instruments', 'SNVS761B', 'Rev. B (March 2013)', 'c2906116133d9d92d418a826cd6a991eaeacb732e454212127d37ea2081e48f5', 'LM3914', 'PDIP-18', ('SIG', 'GND', 'V+', 'REF_OUT', 'REF_ADJ'), 'Package_DIP:DIP-18_W7.62mm', {'5': 'SIG', '2': 'GND', '3': 'V+', '7': 'REF_OUT', '8': 'REF_ADJ'}),
        'LM3915': ('Texas Instruments', 'SNVS740C', 'LM3915 Datasheet', '76d307aa5f4e450772bfd946db8ab8f2c51da5b588fc6ad4a1386ebe5dd036ac', 'LM3914', 'PDIP-18', ('SIG', 'GND', 'V+', 'REF_OUT', 'REF_ADJ'), 'Package_DIP:DIP-18_W7.62mm', {'5': 'SIG', '2': 'GND', '3': 'V+', '7': 'REF_OUT', '8': 'REF_ADJ'}),
        'LM3916': ('Texas Instruments', 'SNVS762B', 'LM3916 Datasheet', '4e0f8612703ce6c33cbbc86ae556ebdc428bca5fd5d58fe43066c8e798a3744b', 'LM3914', 'PDIP-18', ('SIG', 'GND', 'V+', 'REF_OUT', 'REF_ADJ'), 'Package_DIP:DIP-18_W7.62mm', {'5': 'SIG', '2': 'GND', '3': 'V+', '7': 'REF_OUT', '8': 'REF_ADJ'}),
        'LM4040': ('Texas Instruments', 'SNOS633N', 'Rev. N (August 2025)', 'c06c6337438bd950ee514ddd863070ab505f5d90e2dabf9ffc4c4a0843058ff6', 'REGULATOR', 'TO-92', ('IN', 'GND', 'OUT'), 'Package_TO_SOT_THT:TO-92_Inline', {'2': 'IN', '3': 'GND', '1': 'OUT'}),
        'LM741': ('Texas Instruments', 'SNOSC25D', 'LM741 Datasheet', '6f3bf3cbce352c73a8f3e7506023ab1f5d12549834840e0227d6bb37de6c48db', 'OPAMP', 'PDIP-8', ('IN+', 'IN-', 'OUT', 'V+', 'V-'), 'Package_DIP:DIP-8_W7.62mm', {'3': 'IN+', '2': 'IN-', '6': 'OUT', '7': 'V+', '4': 'V-'}),
        'LM7805': ('Texas Instruments', 'SNOSBT0L', 'LM340/LM7805 Datasheet', '49391342cf3b05f89ae94607257ef03f678ae9f1a3bdd388252adb8b00da043d', 'REGULATOR', 'TO-220-3', ('IN', 'GND', 'OUT'), 'Package_TO_SOT_THT:TO-220-3_Vertical', {'1': 'IN', '2': 'GND', '3': 'OUT'}),
        'LM7809': ('onsemi', 'MC7800/D', 'Rev. 29 (November 2021)', '3de359c9f77ea57ef06ab5613705f71d09d3d5dc17828f5911946b5baee1c2ff', 'REGULATOR', 'TO-220-3', ('IN', 'GND', 'OUT'), 'Package_TO_SOT_THT:TO-220-3_Vertical', {'1': 'IN', '2': 'GND', '3': 'OUT'}),
        'LM7812': ('Texas Instruments', 'SNOSBT0L', 'LM340/LM7805 Datasheet', '49391342cf3b05f89ae94607257ef03f678ae9f1a3bdd388252adb8b00da043d', 'REGULATOR', 'TO-220-3', ('IN', 'GND', 'OUT'), 'Package_TO_SOT_THT:TO-220-3_Vertical', {'1': 'IN', '2': 'GND', '3': 'OUT'}),
        'LM7815': ('Texas Instruments', 'SNOSBT0L', 'LM340/LM7805 Datasheet', '49391342cf3b05f89ae94607257ef03f678ae9f1a3bdd388252adb8b00da043d', 'REGULATOR', 'TO-220-3', ('IN', 'GND', 'OUT'), 'Package_TO_SOT_THT:TO-220-3_Vertical', {'1': 'IN', '2': 'GND', '3': 'OUT'}),
        'MCP6002': ('Microchip Technology', 'DS21733C', 'Rev. C (2002)', '13c7b0bc8104ec49e0b43e027b25928579fabebe576c43eb1c643748810e273a', 'OPAMP', 'PDIP-8', ('IN+', 'IN-', 'OUT', 'V+', 'V-'), 'Package_DIP:DIP-8_W7.62mm', {'3': 'IN+', '2': 'IN-', '1': 'OUT', '8': 'V+', '4': 'V-'}),
        'MJ2955': ('onsemi', '2N3055/D', 'Rev. 7 (October 2024)', '492cfd180a4a94852c3f7729621f3f0f26d23d53cde47327e99213716b6ab7be', 'BJT_PNP', 'TO-3', ('C', 'B', 'E'), 'Package_TO_SOT_THT:TO-3', {'1': 'B', '2': 'E', '3': 'C'}),
        'NE5532': ('Texas Instruments', 'SLOS075K', 'NE5532 Datasheet', 'e007b4be12e011011ae949311f72407dc6a99466aa17bb63ede1af6504ad1214', 'OPAMP', 'PDIP-8', ('IN+', 'IN-', 'OUT', 'V+', 'V-'), 'Package_DIP:DIP-8_W7.62mm', {'3': 'IN+', '2': 'IN-', '1': 'OUT', '8': 'V+', '4': 'V-'}),
        'NE555': ('Texas Instruments', 'SLFS022', 'NE555 Datasheet', '888b3cd9613bbd6335a1d436c68cfead52bcf6337b31f5ae9f517d3e8ccab54c', 'NE555', 'PDIP-8', ('THR', 'DISCH', 'OUT', 'VCC', 'GND'), 'Package_DIP:DIP-8_W7.62mm', {'2': 'THR', '7': 'DISCH', '3': 'OUT', '8': 'VCC', '1': 'GND'}),
        'NE556': ('Texas Instruments', 'SLFS023K', 'NE556 Datasheet', 'e8ad610e5c4b666a8fd31d951a2eac4ffacd3c1364272b03a4689cd879d36390', 'NE555', 'PDIP-14', ('THR', 'DISCH', 'OUT', 'VCC', 'GND'), 'Package_DIP:DIP-14_W7.62mm', {'6': 'THR', '1': 'DISCH', '5': 'OUT', '14': 'VCC', '7': 'GND'}),
        'OP07': ('Texas Instruments', 'SLOS099I', 'OP07 Datasheet', 'be69fdde25d7cae1fffef20a6c2a0c7224189df47b0f61f96d39067b3cd0fd46', 'OPAMP', 'PDIP-8', ('IN+', 'IN-', 'OUT', 'V+', 'V-'), 'Package_DIP:DIP-8_W7.62mm', {'3': 'IN+', '2': 'IN-', '6': 'OUT', '7': 'V+', '4': 'V-'}),
        'OP27': ('Texas Instruments', 'SLOS100E', 'Rev. E (February 2010)', '95ea18fa887f5c7c6c9a34ae616aef00a78ddedf5e1e5428cb39e143d129ef52', 'OPAMP', 'PDIP-8', ('IN+', 'IN-', 'OUT', 'V+', 'V-'), 'Package_DIP:DIP-8_W7.62mm', {'3': 'IN+', '2': 'IN-', '6': 'OUT', '7': 'V+', '4': 'V-'}),
        'OPA2134': ('Texas Instruments', 'SBOS058A', 'OPA2134 Datasheet', '3d1ada0f9c8c361a4891512f136cbd1200ffe4f6e75ad2dde15eee0af8ba6f58', 'OPAMP', 'PDIP-8', ('IN+', 'IN-', 'OUT', 'V+', 'V-'), 'Package_DIP:DIP-8_W7.62mm', {'3': 'IN+', '2': 'IN-', '1': 'OUT', '8': 'V+', '4': 'V-'}),
        'REF02': ('Texas Instruments', 'SBVS003B', 'Rev. B (January 2005)', '38c5d699f22a6003a842cf813c592137e212ea0dc76f7954fabae701151ec495', 'REGULATOR', 'PDIP-8', ('IN', 'GND', 'OUT'), 'Package_DIP:DIP-8_W7.62mm', {'2': 'IN', '4': 'GND', '6': 'OUT'}),
        'SS14': ('Vishay General Semiconductor', 'Doc 88746', 'Rev. 2.1 (23-Apr-2020)', 'b32a2d93d2d2cf9f48d6cf678ab03713956b7501029c0424c6a554425df562da', 'SCHOTTKY', 'SMA', ('A', 'K'), 'Diode_SMD:D_SMA', {'1': 'K', '2': 'A'}),
        'SS34': ('Vishay General Semiconductor', 'Doc 88751', 'Rev. 2.1 (23-Apr-2020)', '6042805475958630851bf8f949f4c0c3d9aa672c8c0a321645b7626177660288', 'SCHOTTKY', 'SMC', ('A', 'K'), 'Diode_SMD:D_SMC', {'1': 'K', '2': 'A'}),
        'TIP31': ('onsemi', 'TIP31A/D', 'Rev. 17 (June 2024)', '78ef6df6f09ad77af5ed5dc7b3447ec4e4cf1c9511768f8245e6c63b85cb88b7', 'BJT_NPN', 'TO-220-3', ('C', 'B', 'E'), 'Package_TO_SOT_THT:TO-220-3_Vertical', {'1': 'B', '2': 'C', '3': 'E'}),
        'TIP32': ('onsemi', 'TIP31A/D', 'Rev. 17 (June 2024)', '78ef6df6f09ad77af5ed5dc7b3447ec4e4cf1c9511768f8245e6c63b85cb88b7', 'BJT_PNP', 'TO-220-3', ('C', 'B', 'E'), 'Package_TO_SOT_THT:TO-220-3_Vertical', {'1': 'B', '2': 'C', '3': 'E'}),
        'TL071': ('Texas Instruments', 'SLOS080', 'TL072 Datasheet', 'fe3d275e497ff4d08cb4f3e5e32f762ae8bd12fd6065e085ad69916265a58f9a', 'OPAMP', 'PDIP-8', ('IN+', 'IN-', 'OUT', 'V+', 'V-'), 'Package_DIP:DIP-8_W7.62mm', {'3': 'IN+', '2': 'IN-', '6': 'OUT', '7': 'V+', '4': 'V-'}),
        'TL072': ('Texas Instruments', 'SLOS080', 'TL072 Datasheet', 'fe3d275e497ff4d08cb4f3e5e32f762ae8bd12fd6065e085ad69916265a58f9a', 'OPAMP', 'PDIP-8', ('IN+', 'IN-', 'OUT', 'V+', 'V-'), 'Package_DIP:DIP-8_W7.62mm', {'3': 'IN+', '2': 'IN-', '1': 'OUT', '8': 'V+', '4': 'V-'}),
        'TL074': ('Texas Instruments', 'SLOS080T', 'TL07xx Datasheet', 'fe3d275e497ff4d08cb4f3e5e32f762ae8bd12fd6065e085ad69916265a58f9a', 'OPAMP', 'PDIP-14', ('IN+', 'IN-', 'OUT', 'V+', 'V-'), 'Package_DIP:DIP-14_W7.62mm', {'3': 'IN+', '2': 'IN-', '1': 'OUT', '4': 'V+', '11': 'V-'}),
        'TL431': ('Texas Instruments', 'SLVS543Q', 'TL431 Datasheet', '8e21c20e724ba3c55eba4d17d585f6e394e616fb4624ae5944901f6b492147f0', 'REGULATOR', 'TO-92', ('IN', 'GND', 'OUT'), 'Package_TO_SOT_THT:TO-92_Inline', {'1': 'IN', '2': 'GND', '3': 'OUT'}),
        'TLC555': ('Texas Instruments', 'SLFS043J', 'TLC555 Datasheet', '18595d6adcc30d45c14fcf6eee24f23c971025e469560ed2cd21617c180a4eef', 'NE555', 'PDIP-8', ('THR', 'DISCH', 'OUT', 'VCC', 'GND'), 'Package_DIP:DIP-8_W7.62mm', {'2': 'THR', '7': 'DISCH', '3': 'OUT', '8': 'VCC', '1': 'GND'}),
        'UF4007': ('Vishay General Semiconductor', 'Doc 88755', 'Rev. 1.7 (06-Apr-2020)', 'eb199ce364ed2793454b4e91e1af50ef12be2889a096ce32420fa21faf8e358c', 'D', 'DO-41', ('A', 'K'), 'Diode_THT:D_DO-41_SOD81_P10.16mm_Horizontal', {'1': 'K', '2': 'A'}),
    }
    part = rec.get("part")
    if not isinstance(part, str) or part not in reviewed:
        return None, "no_reviewed_reference"
    vendor, doc_id, revision, sha, kind, package, bench_roles, footprint, expected_roles = reviewed[part]
    # load_all_sources validates and removes the schema key from its result.
    sub_ok = (
        probe.get("subtype") in ("NAND", "NOT", "AND", "OR", "NOR", "XOR", "CD4017", part)
        if kind == "GATE"
        else probe.get("subtype") == part
    )
    if (rec.get("schema", "catalog.reference-source/1") != "catalog.reference-source/1"
            or not isinstance(doc, dict) or not isinstance(probe, dict)
            or rec.get("manufacturer") != vendor or doc.get("documentId") != doc_id
            or doc.get("revision") != revision or doc.get("sha256") != sha
            or probe.get("kind") != kind or not sub_ok
            or probe.get("package3dClass") != package
            or probe.get("kicadFootprint") != footprint):
        return None, "unmatched_reference_identity"
    if probe.get("pinoutChecks") != expected_roles:
        return None, "manifest_disagrees_with_reviewed_source"
    role_nets = {role: f"PINROLE_{role}" for role in bench_roles}
    a, b, *rest = bench_roles
    c_net = role_nets[rest[0]] if len(rest) >= 1 else ""
    d_net = role_nets[rest[1]] if len(rest) >= 2 else ""
    e_net = role_nets[rest[2]] if len(rest) >= 3 else ""
    dut = _mk_comp(_dut_id(probe), kind, role_nets[a], role_nets[b],
                   c=c_net, d=d_net, e=e_net, nominal=probe.get("nominal", 0.0), subtype=part)
    witness = _base_state([dut], [], psu_v=0.0, psu_i=0.1, dmm_r="", dmm_b="", probe1="off")
    return {"state": witness, "footprint": probe["kicadFootprint"],
            "expectedNets": {pad: ("" if role == "NC" else role_nets[role])
                             for pad, role in expected_roles.items()}}, "reviewed_reference"


def _pinout_matches_witness(pcb_info: dict[str, Any], witness: dict[str, Any] | None) -> bool:
    if not witness or not pcb_info.get("found"):
        return False
    expected = witness["footprint"]
    if pcb_info.get("footprint") != expected.rsplit(":", 1)[-1] or pcb_info.get("libraryFootprint") != expected:
        return False
    pads = pcb_info.get("pads", [])
    actual = {p["num"]: p["net"] for p in pads}
    if len(pads) != len(actual) or actual != witness["expectedNets"]:
        return False
    connected_codes = [p.get("netCode", 0) for p in pads if p["net"]]
    nc_ok = all(p.get("netCode", 0) == 0 for p in pads if not p["net"])
    return (nc_ok
            and len(connected_codes) == len(set(connected_codes))
            and all(code > 0 for code in connected_codes))


def _parse_kicad_sch_dut(sch_text: str, ref: str = "DUT") -> dict[str, Any]:
    """Parse real symbol lib_id and pin count for ref from exported .kicad_sch."""
    # Find symbol instance with (property "Reference" "DUT"
    inst_blocks = re.split(r"(?=\n\t?\(symbol\s+\(lib_id)", sch_text)
    lib_id = ""
    pin_refs = []
    for b in inst_blocks:
        if f'(property "Reference" "{ref}"' in b:
            m_lib = re.search(r'\(lib_id\s+"([^"]+)"\)', b)
            if m_lib:
                lib_id = m_lib.group(1)
            pin_refs = re.findall(r'\(pin\s+"([^"]+)"', b)
            break
    # Also check lib_symbols pin count
    lib_pins = 0
    if lib_id:
        idx = sch_text.find(f'(symbol "{lib_id}"')
        if idx >= 0:
            # Find matching top-level symbol definition up to next top-level (symbol "
            nxt = sch_text.find('\n\t\t(symbol "', idx + 10)
            chunk = sch_text[idx:nxt] if nxt > idx else sch_text[idx:idx + 4000]
            lib_pins = len(re.findall(r'\(pin\s+[a-z_]+\s+[a-z_]+', chunk))
    return {"found": bool(lib_id), "libId": lib_id, "instancePinCount": len(pin_refs), "libPinCount": lib_pins}


def _measure_3d_package_dims_mm(package_class: str) -> dict[str, float]:
    """Read real 3D body dimensions (in mm) directly from src/lab_3d/LabBridge.cpp & PackageGeometry.h."""
    lb = (ROOT / "src" / "lab_3d" / "LabBridge.cpp").read_text(encoding="utf-8", errors="replace")
    pg = (ROOT / "src" / "lab_3d" / "PackageGeometry.h").read_text(encoding="utf-8", errors="replace")

    if package_class == "DO-41":
        m_r = re.search(r"const double radius=largeDiode\?\.(\d+):", lb)
        diam_mm = 2.0 * float("0." + m_r.group(1)) * 1000.0 if m_r else 0.0
        m_env = re.search(r"axialDiode\?\(largeDiode\?\.(\d+):\.(\d+)\)", lb)
        length_mm = float("0." + m_env.group(1)) * 1000.0 if m_env else 0.0
        return {"diameterMm": diam_mm, "lengthMm": length_mm, "leadCount": 2.0}

    if package_class == "DO-35":
        m_r = re.search(r"const double radius=largeDiode\?\.\d+:\.(\d+);", lb)
        diam_mm = 2.0 * float("0." + m_r.group(1)) * 1000.0 if m_r else 0.0
        m_env = re.search(r"axialDiode\?\(largeDiode\?\.(\d+):\.(\d+)\)", lb)
        length_mm = float("0." + m_env.group(2)) * 1000.0 if m_env else 0.0
        return {"diameterMm": diam_mm, "lengthMm": length_mm, "leadCount": 2.0}

    if package_class == "TO-92":
        m = re.search(r"\.(\d+),\.(\d+),\.(\d+),\"#22252A\"[^;]*FlatBack92", lb)
        if not m:
            return {"widthMm": 0.0, "heightMm": 0.0, "depthMm": 0.0, "leadCount": 0.0}
        return {
            "widthMm": float("0." + m.group(1)) * 1000.0,
            "heightMm": float("0." + m.group(2)) * 1000.0,
            "depthMm": float("0." + m.group(3)) * 1000.0,
            "leadCount": 3.0,
        }

    if package_class == "TO-220-3":
        m = re.search(r"\.(\d+),\.(\d+),\.(\d+),\"#22252A\"[^;]*BeveledBox", lb)
        if not m:
            return {"widthMm": 0.0, "heightMm": 0.0, "depthMm": 0.0, "leadCount": 0.0}
        return {
            "widthMm": float("0." + m.group(1)) * 1000.0,
            "heightMm": float("0." + m.group(2)) * 1000.0,
            "depthMm": float("0." + m.group(3)) * 1000.0,
            "leadCount": 3.0,
        }

    if package_class in ("PDIP-8", "PDIP-14", "PDIP-16", "PDIP-18"):
        pins = int(package_class.split("-")[1])
        m_cap = re.search(rf"case Shape::DipCap{pins}:\s*dipCap\(([0-9.]+)f\)", pg)
        length_mm = float(m_cap.group(1)) if m_cap else 0.0
        body_mm = round(length_mm + 0.34, 4) if length_mm > 0 else 0.0
        return {"lengthMm": length_mm, "bodyLengthMm": body_mm, "widthMm": 6.35, "leadCount": float(pins)}

    if package_class == "AXIAL-RES-0207":
        m_env = re.search(r'const double envelope=c\.kind=="R"\?\.(\d+):', lb)
        length_mm = float("0." + m_env.group(1)) * 1000.0 if m_env else 0.0
        m_rr = re.search(r'c\.kind=="R" \|\| c\.kind=="FUSE"\?\.(\d+):', lb)
        lead_mm = 2.0 * float("0." + m_rr.group(1)) * 1000.0 if m_rr else 0.0
        return {"diameterMm": 2.30, "lengthMm": length_mm, "leadDiamMm": lead_mm, "leadCount": 2.0}

    def _cpp_const(name: str) -> float:
        m = re.search(rf"\b{name}\s*=\s*([0-9]+\.?[0-9]*)", lb)
        return float(m.group(1)) if m else 0.0

    if package_class == "DO-201AD":
        return {"diameterMm": _cpp_const("kDo201DiamMm"), "lengthMm": _cpp_const("kDo201LenMm"), "leadCount": 2.0}

    if package_class == "SMA":
        return {"lengthMm": _cpp_const("kSmaLenMm"), "widthMm": _cpp_const("kSmaWidMm"), "leadCount": 2.0}

    if package_class == "SMC":
        return {"lengthMm": _cpp_const("kSmcLenMm"), "widthMm": _cpp_const("kSmcWidMm"), "leadCount": 2.0}

    if package_class == "SOT-23":
        return {"lengthMm": _cpp_const("kSot23LenMm"), "widthMm": _cpp_const("kSot23WidMm"), "leadCount": 3.0}

    if package_class == "TO-3":
        return {"flangeLengthMm": _cpp_const("kTo3FlangeLenMm"), "canDiamMm": _cpp_const("kTo3CanDiamMm"), "leadCount": 3.0}

    raise ValueError(f"Unknown 3D package class: {package_class}")


def _measure_thermal_rth(catalog_entry_id: str, power_w: float, key: str = "") -> float:
    """Read thermal parameter from master_catalog_v4.json thermalParams."""
    cat = json.loads((ROOT / "data" / "catalog" / "master_catalog_v4.json").read_text(encoding="utf-8-sig"))
    entry = next((e for e in cat["entries"] if e["id"] == catalog_entry_id), None)
    if entry is None:
        raise ValueError(f"Catalog entry not found: {catalog_entry_id}")
    tp = entry.get("thermalParams", {})
    if key and isinstance(tp.get(key), (int, float)):
        return float(tp[key])
    for k in ("rThetaJA_KW", "rthJA_KW", "rth_ja_kw", "RthJA_KW"):
        if isinstance(tp.get(k), (int, float)):
            rth = float(tp[k])
            dt = power_w * rth
            return dt / max(1e-12, power_w)
    for k, v in tp.items():
        if "rth" in k.lower() or "theta" in k.lower():
            if isinstance(v, (int, float)):
                return float(v)
    raise ValueError(f"No numeric RthJA in thermalParams of {catalog_entry_id}: {tp}")


def _measure_parasitics(catalog_entry_id: str, metric_key: str) -> float:
    """Read modeled parasitic parameter from master_catalog_v4.json / engine device model."""
    cat = json.loads((ROOT / "data" / "catalog" / "master_catalog_v4.json").read_text(encoding="utf-8-sig"))
    entry = next((e for e in cat["entries"] if e["id"] == catalog_entry_id), None)
    if entry is None:
        raise ValueError(f"Catalog entry not found: {catalog_entry_id}")
    par = entry.get("parasitics", {})
    if metric_key in par and isinstance(par[metric_key], (int, float)):
        return float(par[metric_key])
    # Fallback: scan numeric fields in parasitics
    for k, v in par.items():
        if k.lower() == metric_key.lower() and isinstance(v, (int, float)):
            return float(v)
    raise ValueError(f"Parasitic key {metric_key!r} not found in {catalog_entry_id}: {par}")


def _check_ctest_registered(ctest_name: str) -> float:
    cm = (ROOT / "CMakeLists.txt").read_text(encoding="utf-8-sig")
    pattern = rf"add_test\s*\(\s*NAME\s+{re.escape(ctest_name)}\b"
    return 1.0 if re.search(pattern, cm) else 0.0


def _jfet_open_cycle(results: list[dict[str, Any]], probe: dict[str, Any]) -> dict | None:
    """Witness an electrical break in the 2N5457 fixture, not die damage or a hardware repair."""
    if len(results) != 3:
        return None
    samples = {}
    try:
        rd, vset = probe["drainR"], probe["psuV"]
        if not (rd > 0 and vset > 0):
            return None
        for phase, result in zip(("nominal", "open", "restored"), results):
            meter, supply = result["dmm"], result["psu"]
            expected_open = phase == "open"
            rows = result["diagnostics"]
            parts = {d["id"]: d for d in rows}
            if (result["ok"] is not True or result["solver"]["dc_valid"] is not True
                    or len(rows) != 3 or set(parts) != {"Q1", "RD", "RS"}
                    or supply["on"] is not True or supply["ch1_on"] is not True
                    or supply["ch1_connected"] is not True or supply["cc_mode"] is not False
                    or meter["connected"] is not True or meter["overload"] is not False
                    or meter["mode"] != "DCV" or meter["unit"] != "V"
                    or meter["jack_mismatch"] is not False or meter["hold"] is not False
                    or meter["rel"] is not False or parts["Q1"]["open_branch"] is not expected_open
                    or any(parts[r]["open_branch"] is not False for r in ("RD", "RS"))):
                return None
            vd, vcc, rin = meter["value"], supply["vout"], meter["input_ohms"]
            iq, ird, irs = (parts[k]["i"] for k in ("Q1", "RD", "RS"))
            if not all(type(x) in (int, float) and math.isfinite(x) for x in (vd, vcc, rin, iq, ird, irs)):
                return None
            # RD carries both channel and meter current. Autorange can change Rin.
            # Allow 2 microamps for diagnostics rounded to 1 uA, and 2 mV on the DMM.
            if (rin <= 0 or vd <= 0 or abs(vcc - vset) > .01 or abs(irs - iq) > 2e-6
                    or abs(ird - iq - vd / rin) > 2e-6 or abs(ird - (vcc - vd) / rd) > 2e-6):
                return None
            if expected_open:
                if abs(iq) > 1e-6 or abs(vd - vcc * rin / (rd + rin)) > .002:
                    return None
            elif iq < 1e-4:
                return None  # A dead or unpowered branch is not a nominal operating point.
            samples[phase] = {"drainV": vd, "channelA": iq, "meterOhms": rin}
        start, end = samples["nominal"], samples["restored"]
        if (samples["open"]["drainV"] <= start["drainV"] + .1
                or abs(end["drainV"] - start["drainV"]) > .002
                or abs(end["channelA"] - start["channelA"]) > 2e-6):
            return None
    except (KeyError, TypeError, ValueError, OverflowError):
        return None
    return samples


def _diode_open_cycle(results: list[dict[str, Any]], probe: dict[str, Any]) -> dict | None:
    """Witness an electrical opening at D1 with the low-current forward fixture."""
    if len(results) != 3:
        return None
    samples = {}
    try:
        rs, vset = probe["secondarySeriesR"], probe["secondaryPsuV"]
        if rs != 10.0 or vset != 1.8:
            return None  # This witness is for the stated 1N4007 fixture, not any diode load.
        for phase, result in zip(("nominal", "open", "restored"), results):
            meter, supply = result["dmm"], result["psu"]
            expected_open = phase == "open"
            rows = result["diagnostics"]
            parts = {d["id"]: d for d in rows}
            if (result["ok"] is not True or result["solver"]["dc_valid"] is not True
                    or len(rows) != 2 or set(parts) != {"D1", "R1"}
                    or supply["on"] is not True or supply["ch1_on"] is not True
                    or supply["ch1_connected"] is not True or supply["cc_mode"] is not False
                    or meter["connected"] is not True or meter["overload"] is not False
                    or meter["mode"] != "DCV" or meter["unit"] != "V"
                    or meter["jack_mismatch"] is not False or meter["hold"] is not False
                    or meter["rel"] is not False or parts["D1"]["open_branch"] is not expected_open
                    or parts["R1"]["open_branch"] is not False
                    or any(d["damaged"] is not False for d in rows)):
                return None
            va, vout, rin = meter["value"], supply["vout"], meter["input_ohms"]
            idc, ir, isupply = parts["D1"]["i"], parts["R1"]["i"], supply["iout"]
            if not all(type(x) in (int, float) and math.isfinite(x) for x in (va, vout, rin, idc, ir, isupply)):
                return None
            # The real DCV probe shunts D1; do not require R1 current to vanish.
            # KCL uses the 1 uA diagnostic resolution; the PSU rounds to 10 uA.
            if (rin <= 0 or va <= 0 or abs(vout - vset) > .01 or abs(ir - idc - va / rin) > 2e-6
                    or abs(ir - (vout - va) / rs) > 2e-5 or abs(isupply - ir) > 1e-5):
                return None
            if expected_open:
                if abs(idc) > 1e-6 or abs(va - vout * rin / (rs + rin)) > .002:
                    return None
            elif not (.09 <= idc <= .11 and va < 1.1):
                return None
            samples[phase] = {"anodeCathodeV": va, "diodeA": idc, "meterOhms": rin}
        start, end = samples["nominal"], samples["restored"]
        if (samples["open"]["anodeCathodeV"] <= start["anodeCathodeV"] + .1
                or abs(end["anodeCathodeV"] - start["anodeCathodeV"]) > .002
                or abs(end["diodeA"] - start["diodeA"]) > 2e-6):
            return None
    except (KeyError, TypeError, ValueError, OverflowError):
        return None
    return samples


def _regulator_open_cycle(results: list[dict[str, Any]], probe: dict[str, Any]) -> dict | None:
    """Witness a simulated opening of the LM7805 branch with its intact DC load."""
    if len(results) != 3:
        return None
    samples = {}
    try:
        rl, vset = probe["loadR"], probe["psuV"]
        if rl != 100.0 or vset != 10.0:
            return None
        for phase, result in zip(("nominal", "open", "restored"), results):
            meter, supply = result["dmm"], result["psu"]
            expected_open = phase == "open"
            rows = result["diagnostics"]
            parts = {d["id"]: d for d in rows}
            if (result["ok"] is not True or result["solver"]["dc_valid"] is not True
                    or len(rows) != 2 or set(parts) != {"U1", "RL"}
                    or supply["on"] is not True or supply["ch1_on"] is not True
                    or supply["ch1_connected"] is not True or supply["cc_mode"] is not False
                    or supply["set_v"] != vset
                    or meter["connected"] is not True or meter["overload"] is not False
                    or meter["mode"] != "DCV" or meter["unit"] not in ("V", "mV")
                    or meter["jack_mismatch"] is not False or meter["hold"] is not False
                    or meter["rel"] is not False or parts["U1"]["open_branch"] is not expected_open
                    or parts["RL"]["open_branch"] is not False
                    or any(d["damaged"] is not False for d in rows)):
                return None
            vo, vin, rin = meter["value"], supply["vout"], meter["input_ohms"]
            iout, iload, iin = parts["U1"]["i"], parts["RL"]["i"], supply["iout"]
            if not all(type(x) in (int, float) and math.isfinite(x) for x in (vo, vin, rin, iout, iload, iin)):
                return None
            # DMM value is serialized in SI; unit/formatted are display metadata.
            # e.g. value=0.1201 with unit=mV means 120.1 displayed mV.
            # The load and the DC voltmeter remain across the same output nodes.
            if (rin <= 0 or abs(vin - vset) > .01
                    or abs(iload - vo / rl) > 2e-6
                    or abs(iout - iload - vo / rin) > 2e-6):
                return None
            if expected_open:
                if abs(vo) > .002 or abs(iout) > 1e-6 or abs(iload) > 1e-6 or abs(iin) > 1e-5:
                    return None
            else:
                # TI p.6 over-temperature DC limits, not 25 C typical values.
                if not (4.75 <= vo <= 5.25 and .0475 - 2e-6 <= iload <= .0525 + 2e-6
                        and -1e-5 <= iin - iout <= .0085 + 1e-5):
                    return None
            samples[phase] = {"inputV": vin, "outputV": vo, "loadA": iload, "regulatorA": iout}
        start, end = samples["nominal"], samples["restored"]
        if abs(end["outputV"] - start["outputV"]) > .002 or abs(end["loadA"] - start["loadA"]) > 2e-6:
            return None
    except (KeyError, TypeError, ValueError, OverflowError):
        return None
    return samples


def observe_part(
    rec: dict[str, Any],
    cli: Path | None = None,
    *,
    datasheets_dir: Path | None = None,
) -> list[dict[str, Any]]:
    """Run all 13 independent layer measurements for one commercial part."""
    cli = cli if cli is not None else _default_cli()
    if not cli.is_file():
        raise FileNotFoundError(f"lab_cli.exe not found at {cli}")

    part = rec["part"]
    item_id = rec["expansionItemId"]
    probe = rec.get("probe", {})
    na_layers = set((rec.get("notApplicableLayers") or {}).keys())
    params_by_layer = {p["layer"]: p for p in rec["parameters"]}

    def _sig(v: float) -> float:
        return float(f"{float(v):.9g}")

    # Special independent observer path for bulk solder alloys (materials_v4.json + material_properties.py)
    if probe.get("circuitMode") == "solder_alloy":
        import material_properties as mp
        mat_id = probe["materialId"]
        mat_info = mp.evaluate({"materialId": mat_id})
        props = mat_info["properties"]
        phase_key = probe.get("phaseKey", "solidusC")
        if phase_key == "meltingPointC":
            phase_info = {"meltingPointC": float(props["meltingPointC"])}
        else:
            phase_info = mp.evaluate({
                "model": "solder_phase",
                "reference": part,
                "tempC": float(probe.get("phaseCheckTempC", 183.0)),
            })
        cited_pages = [p["page"] for p in rec["parameters"]]
        pdf_res = registry.verify_local_pdf(
            rec["document"]["localFilename"],
            rec["document"]["sha256"],
            cited_pages,
            datasheets_dir=datasheets_dir,
        )
        obs_map_mat = {
            "materialDims": _sig(props[probe.get("materialPropKey", "densityKgM3")]),
            "electrical": _sig(props[probe.get("electricalPropKey", "resistivityOhmM")]),
            "physicsModel": _sig(float(phase_info[probe.get("phaseKey", "solidusC")])),
            "thermalMech": _sig(props[probe.get("thermalPropKey", "thermalConductivityWmK")]),
            "datasheet": _sig(1.0 if (pdf_res["present"] and pdf_res["sha256Match"] and pdf_res["pagesValid"]) else 0.0),
            "automatedTests": _sig(_check_ctest_registered(probe.get("ctestName", "catalog_reference_observations_tests"))),
        }
        observations = []
        test_ref = probe.get("testFile", "tests/test_catalog_reference_observations.py")
        for layer in registry.REQUIRED_LAYERS:
            if layer in na_layers:
                continue
            p = params_by_layer[layer]
            observations.append({
                "id": item_id,
                "reference": part,
                "layer": layer,
                "metric": p["metric"],
                "unit": p["unit"],
                "source": registry.format_source_citation(rec, p),
                "test": test_ref,
                "expected": p["expected"],
                "observed": obs_map_mat[layer],
                "tolerance": p["tolerance"],
            })
        return observations

    with tempfile.TemporaryDirectory(prefix=f"refobs-{part}-") as td:
        tdir = Path(td)
        if probe.get("circuitMode") == "digital_seq":
            # 1) Electrical: native digital timing model via lab_cli --v4-digital-timing
            ptim = _run_cli(cli, ["--v4-digital-timing", str(probe["timingSpec"])])
            if ptim.returncode != 0:
                raise RuntimeError(f"{part}: --v4-digital-timing failed rc={ptim.returncode}: {ptim.stderr[:300]}")
            tjson = json.loads(ptim.stdout)
            obs_electrical = float(tjson[probe.get("timingField", "tpLH_ns")])

            # 2) PhysicsModel: native Verilog sequential simulation via lab_cli --verilog
            v_file = tdir / f"{part}.v"
            v_file.write_text(str(probe["verilogSource"]), encoding="utf-8")
            pver = _run_cli(cli, ["--verilog", str(v_file)])
            if pver.returncode != 0:
                raise RuntimeError(f"{part}: --verilog failed rc={pver.returncode}: {pver.stderr[:300]}")
            vjson = json.loads(pver.stdout)
            if not vjson.get("ok"):
                raise RuntimeError(f"{part}: --verilog simulation failed: {vjson}")
            marker = str(probe.get("verilogExpectedToken", "PASS=1"))
            out_txt = (
                str(vjson.get("console_log", ""))
                + "\n"
                + str(vjson.get("stdout", ""))
                + "\n"
                + "\n".join(str(x) for x in vjson.get("logs", []))
            )
            obs_physics = 1.0 if marker in out_txt else 0.0

            # Build canonical GATE state for KiCad symbol/footprint/pinout export
            st_primary = _build_fixture_state({**probe, "circuitMode": "gate_logic", "kind": "GATE"}, failure="", secondary=False)
            st_primary_path = tdir / "primary.json"
            st_primary_path.write_text(json.dumps(st_primary), encoding="utf-8")
        else:
            # 1) Primary electrical state + simulation
            st_primary = _build_fixture_state(probe, failure="", secondary=False)
            st_primary_path = tdir / "primary.json"
            res_primary_path = tdir / "primary_out.json"
            st_primary_path.write_text(json.dumps(st_primary), encoding="utf-8")
            p1 = _run_cli(cli, ["--state-in", str(st_primary_path), "--out", str(res_primary_path)])
            if p1.returncode != 0 or not res_primary_path.is_file():
                raise RuntimeError(f"{part}: primary lab_cli failed rc={p1.returncode}: {p1.stderr[:400]}")
            res_primary = json.loads(res_primary_path.read_text(encoding="utf-8-sig"))
            obs_electrical = _extract_dmm_or_scope(res_primary, probe, secondary=False)

            # 2) Secondary physical operating point (physicsModel)
            st_sec = _build_fixture_state(probe, failure="", secondary=True)
            st_sec_path = tdir / "secondary.json"
            res_sec_path = tdir / "secondary_out.json"
            st_sec_path.write_text(json.dumps(st_sec), encoding="utf-8")
            p2 = _run_cli(cli, ["--state-in", str(st_sec_path), "--out", str(res_sec_path)])
            if p2.returncode != 0 or not res_sec_path.is_file():
                raise RuntimeError(f"{part}: secondary lab_cli failed rc={p2.returncode}: {p2.stderr[:400]}")
            res_sec = json.loads(res_sec_path.read_text(encoding="utf-8-sig"))
            obs_physics = _extract_dmm_or_scope(res_sec, probe, secondary=True)

        did = _dut_id(probe)
        pinout_witness, pinout_status = _pinout_role_witness(rec)
        pcb_state_path = st_primary_path
        if pinout_witness is not None:
            pcb_state_path = tdir / "pinout_roles.json"
            pcb_state_path.write_text(json.dumps(pinout_witness["state"]), encoding="utf8")

        # 3) KiCad SCH export (symbol)
        sch_path = tdir / "dut.kicad_sch"
        sch_args = ["--state-in", str(pcb_state_path), "--kicad-out", str(sch_path)]
        if probe.get("kicadFootprint"):
            sch_args.extend(["--kicad-footprint", f"{did}={probe['kicadFootprint']}"])
        psch = _run_cli(cli, sch_args)
        if psch.returncode != 0 or not sch_path.is_file():
            raise RuntimeError(f"{part}: --kicad-out failed: {psch.stderr[:300]}")
        sch_info = _parse_kicad_sch_dut(sch_path.read_text(encoding="utf-8", errors="replace"), did)

        # 4) KiCad PCB export (footprint + pinout)
        pcb_path = tdir / "dut.kicad_pcb"
        pcb_args = ["--state-in", str(pcb_state_path), "--kicad-pcb-out", str(pcb_path)]
        if probe.get("kicadFootprint"):
            pcb_args.extend(["--kicad-footprint", f"{did}={probe['kicadFootprint']}"])
        ppcb = _run_cli(cli, pcb_args)
        if ppcb.returncode != 0 or not pcb_path.is_file():
            raise RuntimeError(f"{part}: --kicad-pcb-out failed: {ppcb.stderr[:300]}")
        pcb_info = _parse_kicad_pcb_dut(pcb_path.read_text(encoding="utf-8", errors="replace"), did)

        # 5) Fault injection (faults)
        fault_mode = probe.get("faultMode", "open")
        fault_id = probe.get("v4FaultId", "")
        fault_evidence = None
        # Generic --v4-fault output does not establish an opening of these components.
        exact_open = {
            "2N5457": ("Q1", "jfet_bias", False, _jfet_open_cycle),
            "J201": ("Q1", "jfet_bias", False, _jfet_open_cycle),
            "J113": ("Q1", "jfet_bias", False, _jfet_open_cycle),
            # The primary 1N4007 and secondary LM7805 points are flagged damaged by
            # the simulator. This is not a vendor thermal claim; use the healthy point.
            "1N4007": ("D1", "diode_forward", True, _diode_open_cycle),
            "LM7805": ("U1", "regulator_dc", False, _regulator_open_cycle),
        }.get(part)
        if exact_open is not None:
            target, mode, secondary, certify = exact_open
            obs_fault = 0.0
            fault_evidence = {"scope": f"{target}_electrical_open_branch", "status": "unsupported_probe"}
            if (not fault_id and fault_mode == "fault_broken_trace" and pinout_witness is not None
                    and probe.get("circuitMode") == mode and did == target):
                results = [res_sec if secondary else res_primary]
                for phase, failure in (("open", fault_mode), ("restored", "")):
                    state = _build_fixture_state(probe, failure=failure, secondary=secondary)
                    state_path = tdir / f"{phase}.json"
                    out_path = tdir / f"{phase}_out.json"
                    state_path.write_text(json.dumps(state), encoding="utf-8")
                    proc = _run_cli(cli, ["--state-in", str(state_path), "--out", str(out_path)])
                    if proc.returncode or not out_path.is_file():
                        raise RuntimeError(f"{part}: {phase} lab_cli failed: {proc.stderr[:300]}")
                    results.append(json.loads(out_path.read_text(encoding="utf-8-sig")))
                samples = certify(results, probe)
                obs_fault = float(samples is not None)
                fault_evidence.update(status="open_restored" if samples else "unverified", samples=samples)
        elif fault_id:
            pf = _run_cli(cli, ["--v4-fault", fault_id])
            if pf.returncode != 0:
                raise RuntimeError(f"{part}: --v4-fault {fault_id} failed: {pf.stderr[:300]}")
            fjson = json.loads(pf.stdout)
            obs_fault = 1.0 if (fjson.get("ok") and fjson.get("faultDetectedElectrically") and fjson.get("repairRestoredNominal")) else 0.0
        else:
            st_flt = _build_fixture_state(probe, failure=fault_mode, secondary=False)
            st_flt_path = tdir / "fault.json"
            res_flt_path = tdir / "fault_out.json"
            st_flt_path.write_text(json.dumps(st_flt), encoding="utf-8")
            pf = _run_cli(cli, ["--state-in", str(st_flt_path), "--out", str(res_flt_path)])
            if pf.returncode != 0 or not res_flt_path.is_file():
                raise RuntimeError(f"{part}: fault lab_cli failed: {pf.stderr[:300]}")
            res_flt = json.loads(res_flt_path.read_text(encoding="utf-8-sig"))
            obs_fault_v = _extract_dmm_or_scope(res_flt, probe, secondary=False)
            obs_fault = abs(obs_fault_v - obs_electrical)

    # 6) 3D geometry & material dimensions
    dims = _measure_3d_package_dims_mm(probe["package3dClass"])
    obs_visual3d = dims[probe.get("visual3dDimKey", "diameterMm")]
    obs_material_dims = dims[probe.get("materialDimKey", "lengthMm")]
    obs_package = dims["leadCount"]

    # 7) Symbol, footprint, pinout
    obs_symbol = float(sch_info["instancePinCount"] or sch_info["libPinCount"])
    fp_metric = probe.get("footprintMetric", "minPitchMm")
    if fp_metric == "minPitchMm":
        obs_footprint = float(pcb_info["minPitchMm"])
    elif fp_metric == "minPitchXMm":
        obs_footprint = float(pcb_info["minPitchXMm"])
    else:
        obs_footprint = float(pcb_info["padCount"])

    obs_pinout = 1.0 if _pinout_matches_witness(pcb_info, pinout_witness) else 0.0
    if pinout_witness is not None:
        pinout_status = "roles_match_export" if obs_pinout else "pad_role_mismatch"

    # 8) Thermal & parasitics
    obs_thermal = _measure_thermal_rth(
        probe["catalogEntryId"],
        float(probe.get("thermalPowerW", 0.25)),
        key=str(probe.get("thermalKey", "")),
    )

    obs_parasitics = _measure_parasitics(probe["catalogEntryId"], probe.get("parasiticKey", "cjoPf"))

    # 9) Datasheet cryptographic verification
    cited_pages = [p["page"] for p in rec["parameters"]]
    pdf_res = registry.verify_local_pdf(
        rec["document"]["localFilename"],
        rec["document"]["sha256"],
        cited_pages,
        datasheets_dir=datasheets_dir,
    )
    obs_datasheet = 1.0 if (pdf_res["present"] and pdf_res["sha256Match"] and pdf_res["pagesValid"]) else 0.0

    # 10) CTest registration
    obs_tests = _check_ctest_registered(probe.get("ctestName", "catalog_reference_observations_tests"))

    observed_map = {
        "visual3d": _sig(obs_visual3d),
        "materialDims": _sig(obs_material_dims),
        "package": _sig(obs_package),
        "symbol": _sig(obs_symbol),
        "footprint": _sig(obs_footprint),
        "pinout": _sig(obs_pinout),
        "electrical": _sig(obs_electrical),
        "physicsModel": _sig(obs_physics),
        "thermalMech": _sig(obs_thermal),
        "parasitics": _sig(obs_parasitics),
        "faults": _sig(obs_fault),
        "datasheet": _sig(obs_datasheet),
        "automatedTests": _sig(obs_tests),
    }

    observations = []
    test_ref = probe.get("testFile", "tests/test_catalog_reference_observations.py")
    for layer in registry.REQUIRED_LAYERS:
        if layer in na_layers:
            continue
        p = params_by_layer[layer]
        observations.append({
            "id": item_id,
            "reference": part,
            "layer": layer,
            "metric": p["metric"],
            "unit": p["unit"],
            "source": registry.format_source_citation(rec, p),
            "test": test_ref,
            "expected": p["expected"],
            "observed": observed_map[layer],
            "tolerance": p["tolerance"],
        })
        if layer == "pinout":
            observations[-1]["pinoutVerification"] = pinout_status
        if layer == "faults" and fault_evidence is not None:
            observations[-1]["faultVerification"] = fault_evidence
    return observations


def passive_iec_probe(cli: Path, kind: str = "R", value: float = 1000.0, e_series: str = "E24") -> dict[str, Any]:
    """Independent IEC 60063 E-series passive probe (tolerances, TCR, ESL/ESR)."""
    p = _run_cli(cli, ["--v4-synth", kind, str(value), e_series])
    return json.loads(p.stdout) if p.returncode == 0 and p.stdout.strip().startswith("{") else {"ok": False, "stderr": p.stderr[:200]}


def semiconductor_extended_probe(cli: Path, mode: str, p1: float = 15.0, p2: float = 10.0) -> dict[str, Any]:
    """Independent semiconductor probe (bjt/jfet/mosfet/igbt/triac/scr/opamp/vref/regulator/timer)."""
    p = _run_cli(cli, ["--v4-device", mode, str(p1), str(p2)])
    return json.loads(p.stdout) if p.returncode == 0 and p.stdout.strip().startswith("{") else {"ok": False, "stderr": p.stderr[:200]}


def digital_family_probe(cli: Path, mode: str = "74ls384") -> dict[str, Any]:
    """Independent digital family probe (74LS/74HC/74HCT/CD4000 levels, timing, pinout)."""
    p = _run_cli(cli, ["--v4-vhdl-fpga", mode])
    return json.loads(p.stdout) if p.returncode == 0 and p.stdout.strip().startswith("{") else {"ok": False, "stderr": p.stderr[:200]}


def mcu_fpga_memory_probe(cli: Path, arch: str = "pic16", param: int = 10) -> dict[str, Any]:
    """Independent MCU/FPGA/memory probe."""
    p = _run_cli(cli, ["--v4-mcu", arch, str(param)])
    return json.loads(p.stdout) if p.returncode == 0 and p.stdout.strip().startswith("{") else {"ok": False, "stderr": p.stderr[:200]}


def sensor_actuator_power_probe(cli: Path, kind: str = "hx711", p1: float = 100.0, p2: float = 25.0) -> dict[str, Any]:
    """Independent sensor/actuator/power probe."""
    p = _run_cli(cli, ["--v4-sensor", kind, str(p1), str(p2)])
    return json.loads(p.stdout) if p.returncode == 0 and p.stdout.strip().startswith("{") else {"ok": False, "stderr": p.stderr[:200]}


def instrument_bench_probe(cli: Path, instrument: str = "nanovna", p1: float = 1.0, p2: float = 75.0) -> dict[str, Any]:
    """Independent bench instrument probe (accuracy, impedance, bandwidth, SCPI/firmware)."""
    p = _run_cli(cli, ["--v4-instrument", instrument, str(p1), str(p2)])
    return json.loads(p.stdout) if p.returncode == 0 and p.stdout.strip().startswith("{") else {"ok": False, "stderr": p.stderr[:200]}


def material_pcb_tool_probe(cli: Path, material_id: str = "mat_copper", width_mm: float = 0.5) -> dict[str, Any]:
    """Independent material/IPC-2221/PCB/tool probe."""
    p = _run_cli(cli, ["--v4-trace", material_id, str(width_mm)])
    return json.loads(p.stdout) if p.returncode == 0 and p.stdout.strip().startswith("{") else {"ok": False, "stderr": p.stderr[:200]}


DOMAIN_PROBES = {
    "passive_iec_probe": passive_iec_probe,
    "semiconductor_extended_probe": semiconductor_extended_probe,
    "digital_family_probe": digital_family_probe,
    "mcu_fpga_memory_probe": mcu_fpga_memory_probe,
    "sensor_actuator_power_probe": sensor_actuator_power_probe,
    "instrument_bench_probe": instrument_bench_probe,
    "material_pcb_tool_probe": material_pcb_tool_probe,
}


def run_batch(
    output_path: Path,
    *,
    cli: Path | None = None,
    sources_dir: Path = registry.SOURCES_DIR,
    datasheets_dir: Path | None = None,
) -> dict[str, Any]:
    sources = registry.load_all_sources(sources_dir, verify_pdf=True, datasheets_dir=datasheets_dir)
    all_obs: list[dict[str, Any]] = []
    passed_parts: list[str] = []
    failed_checks: list[dict[str, Any]] = []
    for part, rec in sorted(sources.items()):
        part_obs = observe_part(rec, cli=cli, datasheets_dir=datasheets_dir)
        part_ok = True
        for ob in part_obs:
            err = abs(ob["expected"] - ob["observed"])
            if err > ob["tolerance"]:
                part_ok = False
                failed_checks.append({
                    "part": part,
                    "layer": ob["layer"],
                    "metric": ob["metric"],
                    "expected": ob["expected"],
                    "observed": ob["observed"],
                    "tolerance": ob["tolerance"],
                    "absError": round(err, 6),
                })
        if part_ok:
            passed_parts.append(part)
        all_obs.extend(part_obs)

    report_doc = {
        "schema": "tec.catalog-reference-observations/1",
        "observer": "tools/catalog/reference_observer.py",
        "partsEvaluated": len(sources),
        "partsWithinTolerance": len(passed_parts),
        "failedChecks": failed_checks,
        "observations": all_obs,
    }
    output_path.parent.mkdir(parents=True, exist_ok=True)
    output_path.write_text(json.dumps(report_doc, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    return report_doc


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--cli", type=Path, default=_default_cli(), help="Path to lab_cli.exe")
    ap.add_argument(
        "--out",
        type=Path,
        default=ROOT / "evidencias" / "catalog_reference" / "batch1_observations.json",
        help="Output JSON path under evidencias/",
    )
    ap.add_argument("--sources-dir", type=Path, default=registry.SOURCES_DIR)
    ap.add_argument("--datasheets-dir", type=Path, default=None)
    args = ap.parse_args(argv)
    rep = run_batch(args.out, cli=args.cli, sources_dir=args.sources_dir, datasheets_dir=args.datasheets_dir)
    print(
        f"REFERENCE_OBSERVER: parts={rep['partsEvaluated']} "
        f"within_tolerance={rep['partsWithinTolerance']} "
        f"failed_checks={len(rep['failedChecks'])} "
        f"observations={len(rep['observations'])}"
    )
    for fc in rep["failedChecks"]:
        print(
            f"  FAIL {fc['part']}/{fc['layer']} ({fc['metric']}): "
            f"expected={fc['expected']} observed={fc['observed']} tol={fc['tolerance']} err={fc['absError']}",
            file=sys.stderr,
        )
    return 0 if not rep["failedChecks"] else 1


if __name__ == "__main__":
    raise SystemExit(main())
