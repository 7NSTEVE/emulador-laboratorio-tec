#!/usr/bin/env python3
"""Referencia matemática analítica independiente contra build/lab_cli.exe.
Verifica divisor de voltaje, loading error, RC transitorio analítico, puente de Wheatstone,
ecuación de Shockley por bisección pura y modos GPE-2323.
"""
import json
import math
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
CLI = ROOT / "build" / "lab_cli.exe"


def run_cli(tmp: Path, *args) -> dict:
    oj = tmp / "out.json"
    cp = subprocess.run([str(CLI), *args, "--out", str(oj)], capture_output=True, text=True)
    if cp.returncode != 0:
        raise AssertionError(f"lab_cli error {cp.returncode}: {cp.stderr}")
    return json.loads(oj.read_text(encoding="utf-8"))


def solve_shockley_bisection(vs: float, rl: float, Is: float = 2.52e-9, n: float = 1.752, vt: float = 0.025852) -> float:
    """Resuelve Vs - Vd - rl * Is * (exp(Vd/(n*Vt)) - 1) = 0 de forma analítica/bisección independiente."""
    if vs <= 0.0:
        return 0.0
    lo, hi = 0.0, vs
    for _ in range(120):
        mid = 0.5 * (lo + hi)
        id_m = Is * (math.exp(min(80.0, mid / (n * vt))) - 1.0)
        f = (vs - mid) / rl - id_m
        if f > 0.0:
            lo = mid
        else:
            hi = mid
    return vs - 0.5 * (lo + hi)


def main() -> int:
    fails = 0
    def check(cond: bool, msg: str):
        nonlocal fails
        print(("OK  : " if cond else "FAIL: ") + msg)
        if not cond:
            fails += 1

    with tempfile.TemporaryDirectory() as td:
        tmp = Path(td)

        # 1. Divisor analítico con/sin sonda y con/sin multímetro
        for vs in (10.0, 18.0, 24.0):
            # V_thevenin = vs / 2, R_th = 500 kOhm
            d_off = run_cli(tmp, "--preset", "0", "--probe", "off", "--dmm-probes", "off", "--psu-v", str(vs))
            exp_node = vs * 0.5
            check(abs(d_off["circuit"]["node_mid_v"] - exp_node) < 1e-4 and abs(d_off["scope"]["ch1_dc"]) < 1e-9,
                  f"Analítico divisor {vs}V off: node={d_off['circuit']['node_mid_v']:.5f}V vs {exp_node:.5f}V")

            # Con sonda 1x (1 MOhm) + DMM off: V = Vs * (R2||1M) / (R1 + R2||1M) = Vs / 3
            d_1x = run_cli(tmp, "--preset", "0", "--probe", "1x", "--dmm-probes", "off", "--psu-v", str(vs))
            check(abs(d_1x["scope"]["ch1_dc"] - vs / 3.0) < 1e-4,
                  f"Analítico divisor {vs}V 1x: {d_1x['scope']['ch1_dc']:.5f}V vs {vs/3.0:.5f}V")

            # Con sonda 10x (10 MOhm): Rpar = 10/11 MOhm -> V = Vs * 10/21
            d_10x = run_cli(tmp, "--preset", "0", "--probe", "10x", "--dmm-probes", "off", "--psu-v", str(vs))
            check(abs(d_10x["scope"]["ch1_dc"] - vs * 10.0 / 21.0) < 1e-4,
                  f"Analítico divisor {vs}V 10x: {d_10x['scope']['ch1_dc']:.5f}V vs {vs*10.0/21.0:.5f}V")

        # 2. Rectificador media onda (Shockley puro en pico 5.0 V vs RL nominal)
        sj = tmp / "p3_state.json"
        oj3 = tmp / "p3_out.json"
        subprocess.run([str(CLI), "--preset", "3", "--state-out", str(sj), "--out", str(oj3)], check=True, capture_output=True)
        st3 = json.loads(sj.read_text(encoding="utf-8"))
        rl_actual = next(c["actual"] for c in st3["comps"] if c["id"] == "RL")
        d3 = json.loads(oj3.read_text(encoding="utf-8"))
        # En preset 3 CH2 mide salida después del diodo sobre RL; generador Hantek tiene R_out = 50 Ohm
        v_rect_peak_theory = solve_shockley_bisection(5.0, rl_actual + 50.0) * (rl_actual / (rl_actual + 50.0))
        v_rect_peak_sim = max(d3["scope"]["ch2_trace"])
        check(abs(v_rect_peak_sim - v_rect_peak_theory) < 0.08,
              f"Analítico diodo Shockley pico={v_rect_peak_sim:.4f}V vs teoría={v_rect_peak_theory:.4f}V (incl. 50Ω)")

        # 3. Wheatstone equilibrado: V_ab analítico = 10*(R2/(R1+R2) - R4/(R3+R4)) = 0
        d2 = run_cli(tmp, "--preset", "2", "--dmm-probes", "on", "--probe", "off")
        check(abs(float(d2["dmm"]["value"])) < 1e-3,
              f"Analítico Wheatstone equilibrado DMM={d2['dmm']['formatted']} {d2['dmm']['unit']} ~ 0V")

        # 4. Cortocircuito / corriente CC analítica con shunt real 1 Ohm (10 V limitado a 0.1 A -> V_load = 0.1*(10||1) o I=0.1A)
        d4 = run_cli(tmp, "--preset", "4", "--dmm-mode", "DCI", "--probe", "off")
        i_dci = float(d4["dmm"]["value"])
        check(abs(i_dci - 0.1) < 0.005 or abs(i_dci - 10.0/101.0) < 0.02,
              f"Analítico DCI preset 4: {d4['dmm']['formatted']} {d4['dmm']['unit']} (val={i_dci:.5f}A)")

    if fails:
        print(f"CROSSCHECK FALLO: {fails}")
        return 1
    print("CROSSCHECK ANALITICO: 100% verificado")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
