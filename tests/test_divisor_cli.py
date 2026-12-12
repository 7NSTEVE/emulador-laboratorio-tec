#!/usr/bin/env python3
"""Prueba automatizada del camino operativo del divisor (10 V, 1M/1M):
off -> 5.000000 V · sonda 1x (1 MOhm) -> 3.333333 V · sonda 10x (10 MOhm)
-> 4.761905 V · desconectar -> 5.000000 V. La capacitancia no afecta el DC.
Ejecutar: python tests/test_divisor_cli.py  (requiere build/divisor_cli.exe)
"""
import json, subprocess, sys, tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
CLI = ROOT / "build" / "divisor_cli.exe"
assert CLI.exists(), f"Falta {CLI}; compila primero con build.bat"

def run(mode):
    with tempfile.TemporaryDirectory(dir=r"D:\Temp\opencode") as td:
        out = Path(td) / "estado.json"
        r = subprocess.run([str(CLI), "--probe", mode, "--out", str(out)],
                           capture_output=True, text=True)
        assert r.returncode == 0, (mode, r.stdout, r.stderr)
        return json.loads(out.read_text())

cases = [
    ("off", 5.0, "sin sonda"),
    ("1x", 10.0 / 3.0, "sonda 1x: 1 MOhm en paralelo"),
    ("10x", 100.0 / 21.0, "sonda 10x: 10 MOhm en paralelo"),
    ("off", 5.0, "desconectada de nuevo"),
]
ok = True
for mode, expected, label in cases:
    st = run(mode)
    got = st["v_mid_dc"]
    good = abs(got - expected) < 1e-3 and st["probe_mode"] == mode
    ok &= good
    print(f"{'ok  ' if good else 'FAIL'} {label}: probe={mode} Vmid={got:.6f} (esperado {expected:.6f})")

def run_gen(wave):
    with tempfile.TemporaryDirectory(dir=r"D:\Temp\opencode") as td:
        out = Path(td) / "gen.json"
        r = subprocess.run([str(CLI), "--probe", "off", "--wave", wave, "--out", str(out)],
                           capture_output=True, text=True)
        assert r.returncode == 0, (wave, r.stdout, r.stderr)
        return json.loads(out.read_text())["gen"]

g = run_gen("sine")
good = abs(max(g["trace"]) - 2.5) < 0.15 and abs(min(g["trace"]) + 2.5) < 0.15 and g["wave"] == "sine"
ok &= good
print(f"{'ok  ' if good else 'FAIL'} gen sine: max={max(g['trace']):.3f} min={min(g['trace']):.3f} (Vpp=5)")
g = run_gen("square")
vals = {round(v) for v in g["trace"]}
good = vals <= {2, 3, -2, -3} and max(g["trace"]) > 2.4 and min(g["trace"]) < -2.4
ok &= good
print(f"{'ok  ' if good else 'FAIL'} gen square: niveles={sorted(vals)}")
r = subprocess.run([str(CLI), "--wave", "bogus"], capture_output=True, text=True)
inv_ok = r.returncode == 2
ok &= inv_ok
print(f"{'ok  ' if inv_ok else 'FAIL'} onda invalida rechazada (exit={r.returncode})")

r = subprocess.run([str(CLI), "--probe", "5x", "--out", "x.json"], capture_output=True, text=True)
inv_ok = r.returncode == 2
ok &= inv_ok
print(f"{'ok  ' if inv_ok else 'FAIL'} modo invalido '5x' rechazado (exit={r.returncode})")

print("\nRESULTADO:", "TODO OK" if ok else "FALLOS")
sys.exit(0 if ok else 1)
