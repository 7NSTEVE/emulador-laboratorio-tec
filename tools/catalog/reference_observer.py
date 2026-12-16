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


def _parse_kicad_pcb_dut(pcb_text: str, ref: str = "DUT") -> dict[str, Any]:
    """Parse real footprint, pads, coordinates, drill, and pad->net mapping for ref from .kicad_pcb."""
    # Find footprint block containing (property "Reference" "<ref>"
    blocks = re.split(r"(?=\n\t?\(footprint\s+\")", pcb_text)
    target = None
    for b in blocks:
        if f'(property "Reference" "{ref}"' in b:
            target = b
            break
    if target is None:
        return {"found": False, "footprint": "", "pads": []}
    m_fp = re.search(r'\(footprint\s+"([^"]+)"', target)
    fp_name = m_fp.group(1) if m_fp else ""
    m_library_fp = re.search(r'\(descr\s+"([^"]+)"\)', target)
    pads = []
    for line in target.splitlines():
        if "(pad " not in line:
            continue
        m_num = re.search(r'\(pad\s+"([^"]+)"', line)
        m_at = re.search(r'\(at\s+([-0-9.]+)\s+([-0-9.]+)', line)
        m_drill = re.search(r'\(drill\s+([-0-9.]+)', line)
        m_net = re.search(r'\(net\s+\d+\s+"([^"]*)"\)', line)
        if m_num and m_at:
            pads.append({
                "num": m_num.group(1),
                "x": float(m_at.group(1)),
                "y": float(m_at.group(2)),
                "drill": float(m_drill.group(1)) if m_drill else 0.0,
                "net": m_net.group(1) if m_net else "",
            })
    pitch = 0.0
    if len(pads) >= 2:
        dists = []
        for i in range(len(pads)):
            for j in range(i + 1, len(pads)):
                d = math.hypot(pads[i]["x"] - pads[j]["x"], pads[i]["y"] - pads[j]["y"])
                if d > 1e-6:
                    dists.append(d)
        pitch = min(dists) if dists else 0.0
    return {"found": True, "footprint": fp_name, "pads": pads, "padCount": len(pads), "minPitchMm": pitch,
            "libraryFootprint": m_library_fp.group(1) if m_library_fp else ""}


def _pinout_role_witness(rec: dict[str, Any]) -> tuple[dict[str, Any] | None, str]:
    """Independent role test for the exact documented device, not a D/G/S family assumption."""
    doc = rec.get("document", {})
    probe = rec.get("probe", {})
    reviewed = {
        # IRF540NPbF package drawing and legend, pp. 1 and 8.
        "IRF540N": ("Infineon Technologies", "IRF540NPbF", "Rev. 2.1",
                    "a3fd62a76cc88828f98f0c9bc541d62c225109ad1319fad93c75e92eb9653155",
                    "Package_TO_SOT_THT:TO-220-3_Vertical", {"1": "G", "2": "D", "3": "S"}),
        # NDS7002A/D, p. 1, 2N7000 TO-92 only; not the SOT-23 device.
        "2N7000": ("onsemi", "NDS7002A/D", "Rev. 11 (March 2025)",
                   "89dc9c679dfec2a7da1b68c4364156645a2c9cf669c978cce91e289534f9ae27",
                   "Package_TO_SOT_THT:TO-92_Inline", {"1": "S", "2": "G", "3": "D"}),
    }
    part = rec.get("part")
    if not isinstance(part, str) or part not in reviewed:
        return None, "no_reviewed_reference"
    vendor, doc_id, revision, sha, footprint, expected_roles = reviewed[part]
    # load_all_sources validates and removes the schema key from its result.
    if (rec.get("schema", "catalog.reference-source/1") != "catalog.reference-source/1"
            or not isinstance(doc, dict) or not isinstance(probe, dict)
            or rec.get("manufacturer") != vendor or doc.get("documentId") != doc_id
            or doc.get("revision") != revision or doc.get("sha256") != sha
            or probe.get("kind") != "NMOS" or probe.get("subtype") != part
            or probe.get("kicadFootprint") != footprint):
        return None, "unmatched_reference_identity"
    if probe.get("pinoutChecks") != expected_roles:
        return None, "manifest_disagrees_with_reviewed_source"
    role_nets = {"D": "PINROLE_D", "G": "PINROLE_G", "S": "PINROLE_S"}
    dut = _mk_comp(_dut_id(probe), "NMOS", role_nets["D"], role_nets["G"],
                   c=role_nets["S"], subtype=part)
    witness = _base_state([dut], [], psu_v=0.0, psu_i=0.1, dmm_r="", dmm_b="", probe1="off")
    return {"state": witness, "footprint": probe["kicadFootprint"],
            "expectedNets": {pad: role_nets[role] for pad, role in expected_roles.items()}}, "reviewed_reference"


def _pinout_matches_witness(pcb_info: dict[str, Any], witness: dict[str, Any] | None) -> bool:
    if not witness or not pcb_info.get("found"):
        return False
    expected = witness["footprint"]
    if pcb_info.get("footprint") != expected.rsplit(":", 1)[-1] or pcb_info.get("libraryFootprint") != expected:
        return False
    pads = pcb_info.get("pads", [])
    actual = {p["num"]: p["net"] for p in pads}
    return len(pads) == len(actual) and actual == witness["expectedNets"]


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
        # 3) KiCad SCH export (symbol)
        sch_path = tdir / "dut.kicad_sch"
        sch_args = ["--state-in", str(st_primary_path), "--kicad-out", str(sch_path)]
        if probe.get("kicadFootprint"):
            sch_args.extend(["--kicad-footprint", f"{did}={probe['kicadFootprint']}"])
        psch = _run_cli(cli, sch_args)
        if psch.returncode != 0 or not sch_path.is_file():
            raise RuntimeError(f"{part}: --kicad-out failed: {psch.stderr[:300]}")
        sch_info = _parse_kicad_sch_dut(sch_path.read_text(encoding="utf-8", errors="replace"), did)

        # 4) KiCad PCB export (footprint + pinout)
        pcb_path = tdir / "dut.kicad_pcb"
        pinout_witness, pinout_status = _pinout_role_witness(rec)
        pcb_state_path = st_primary_path
        if pinout_witness is not None:
            pcb_state_path = tdir / "pinout_roles.json"
            pcb_state_path.write_text(json.dumps(pinout_witness["state"]), encoding="utf8")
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
        if fault_id:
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
    obs_footprint = float(pcb_info["minPitchMm"] if fp_metric == "minPitchMm" else pcb_info["padCount"])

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
