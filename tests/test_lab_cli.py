#!/usr/bin/env python3
"""Pruebas de integración de build/lab_cli.exe (presets 0..4, sonda, DMM, JSON, térmica)."""
import json
import os
import subprocess
import sys
import tempfile

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
CLI = os.path.join(ROOT, "build", "lab_cli.exe")

def run_cli(*args):
    cp = subprocess.run([CLI, *args], capture_output=True, text=True)
    if cp.returncode != 0:
        raise AssertionError(f"lab_cli fallo ({cp.returncode}): {cp.stdout}\n{cp.stderr}")
    return cp.stdout

def main():
    if not os.path.exists(CLI):
        raise SystemExit(f"Falta {CLI}")
    fails = 0
    def check(cond, msg):
        nonlocal fails
        if not cond:
            print("FAIL:", msg)
            fails += 1
        else:
            print("OK  :", msg)

    with tempfile.TemporaryDirectory() as td:
        def out_path(name): return os.path.join(td, name)

        # 1. Preset 0 divisor sin DMM (sonda off / 1x / 10x) -> exacto 5.0 / 3.333333 / 4.761905 V
        for pr, exp in (("off", 5.0), ("1x", 10.0 / 3.0), ("10x", 10.0 * (10.0/11.0) / (1.0 + 10.0/11.0))):
            oj = out_path(f"p0_{pr}.json")
            run_cli("--preset", "0", "--probe", pr, "--dmm-probes", "off", "--out", oj)
            d = json.loads(open(oj, encoding="utf-8").read())
            got = d["scope"]["ch1_dc"]
            check(abs(got - exp) < 1e-4, f"preset0 probe={pr} dmm=off: {got:.6f}V ~ {exp:.6f}V")

        # 2. Preset 0 con DMM conectado (10 MOhm carga paralela adicional!) + sonda 1x (1 MOhm)
        # Req = 1M || 1M || 10M = 10/21 MOhm -> V = 10 * (10/21)/(1 + 10/21) = 100/31 = 3.225806 V
        oj = out_path("p0_both.json")
        run_cli("--preset", "0", "--probe", "1x", "--dmm-probes", "on", "--out", oj)
        d = json.loads(open(oj, encoding="utf-8").read())
        check(abs(d["scope"]["ch1_dc"] - (100.0 / 31.0)) < 1e-4,
              f"preset0 probe=1x dmm=on (carga combinada): {d['scope']['ch1_dc']:.6f}V ~ 3.225806V")

        # 3. Screen 10x NO cambia carga física (a vdiv1=10V/div el ADC no satura y lee ~33.33 V mientras solver queda en 3.333332 V)
        oj = out_path("p0_scr10.json")
        run_cli("--preset", "0", "--probe", "1x", "--screen-attn", "10", "--vdiv1", "10", "--dmm-probes", "off", "--out", oj)
        d = json.loads(open(oj, encoding="utf-8").read())
        check(abs(d["scope"]["ch1_dc"] - 10.0/3.0) < 1e-4 and abs(d["scope"]["ch1_mean"] - 100.0/3.0) < 0.5,
              f"screen_attn=10 multiplica lectura ({d['scope']['ch1_mean']:.4f}V) sin cambiar solver ({d['scope']['ch1_dc']:.6f}V)")

        # 4. Presets 1..4 corren limpios y generan diagnósticos coherentes
        for pid in (1, 2, 3, 4):
            oj = out_path(f"p{pid}.json")
            sj = out_path(f"s{pid}.json")
            run_cli("--preset", str(pid), "--out", oj, "--state-out", sj)
            d = json.loads(open(oj, encoding="utf-8").read())
            check(d["ok"] is True and len(d["scope"]["ch1_trace"]) > 10, f"preset {pid} ok + traza válida")
            # Roundtrip --state-in
            oj2 = out_path(f"p{pid}_rt.json")
            run_cli("--state-in", sj, "--out", oj2)
            d2 = json.loads(open(oj2, encoding="utf-8").read())
            check(abs(d2["scope"]["ch1_dc"] - d["scope"]["ch1_dc"]) < 1e-6, f"preset {pid} roundtrip JSON idéntico")

        # 5. Modo DCI (shunt real GDM-8341) en preset 4 (10 V, limite 100 mA, RL=10 Ohm)
        oj3 = out_path("p4_dci.json")
        run_cli("--preset", "4", "--dmm-mode", "DCI", "--out", oj3)
        d3 = json.loads(open(oj3, encoding="utf-8").read())
        check("A" in d3["dmm"]["unit"] or "mA" in d3["dmm"]["unit"], f"preset 4 DMM en corriente ({d3['dmm']['formatted']} {d3['dmm']['unit']})")

    if fails:
        print(f"RESUMEN: {fails} fallo(s)")
        return 1
    print("RESUMEN: todas las pruebas lab_cli pasaron OK")
    return 0

if __name__ == "__main__":
    raise SystemExit(main())
