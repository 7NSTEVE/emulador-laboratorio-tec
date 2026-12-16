#!/usr/bin/env python3
"""Cotejo cruzado independiente AC/Bode: labengine (C++23) vs ngspice-47 CLI vs solución analítica compleja."""
import cmath
import math
import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
BUILD = ROOT / "build"
NGSPICE_CON = Path(r"D:\DevTools\ngspice\cli\Spice64\bin\ngspice_con.exe")


def run_ngspice_ac(netlist: str, out_node: str) -> list[tuple[float, complex]]:
    with tempfile.TemporaryDirectory() as td:
        cir = Path(td) / "test.cir"
        cir.write_text(netlist, encoding="utf-8")
        proc = subprocess.run(
            [str(NGSPICE_CON), "-b", str(cir)],
            capture_output=True,
            text=True,
            timeout=30,
        )
        if proc.returncode != 0:
            raise RuntimeError(f"ngspice_con fallo (rc={proc.returncode}): {proc.stderr[:400]}")
        pts = []
        row_re = re.compile(
            r"^\s*\d+\s+([+-]?\d+(?:\.\d+)?(?:e[+-]?\d+)?)\s+"
            r"([+-]?\d+(?:\.\d+)?(?:e[+-]?\d+)?),\s*([+-]?\d+(?:\.\d+)?(?:e[+-]?\d+)?)",
            re.IGNORECASE,
        )
        for line in proc.stdout.splitlines():
            m = row_re.match(line)
            if m:
                pts.append((float(m.group(1)), complex(float(m.group(2)), float(m.group(3)))))
        if not pts:
            raise RuntimeError(f"Sin puntos AC parseados para {out_node}. stdout:\n{proc.stdout[:500]}")
        return pts


def main() -> int:
    # 1. Ejecutar el binario nativo ac_bode_power_pv_tests (que ya hace cotejo interno MNA vs ngspice.dll)
    exe = BUILD / "ac_bode_power_pv_tests.exe"
    if not exe.exists():
        print(f"[FAIL] No existe {exe}")
        return 1
    p = subprocess.run([str(exe)], cwd=str(ROOT), capture_output=True, text=True, timeout=60)
    print(p.stdout.strip())
    if p.stderr.strip():
        print(p.stderr.strip(), file=sys.stderr)
    if p.returncode != 0:
        print(f"[FAIL] ac_bode_power_pv_tests fallo con codigo {p.returncode}")
        return 1

    # 2. Cotejo analítico independiente vs ngspice_con.exe (si está presente)
    if not NGSPICE_CON.exists():
        print("[SKIP] ngspice_con.exe no encontrado (código 77)")
        return 77

    # RC LPF: R=10k, C=15.9154943nF (fc=1000 Hz)
    rc_net = """* RC LPF AC crosscheck
v1 in 0 dc 0 ac 1 0
r1 in out 10000
c1 out 0 15.9154943e-9
.ac dec 10 10 100000
.print ac v(out)
.end
"""
    rc_pts = run_ngspice_ac(rc_net, "out")
    max_rc_err = 0.0
    for f, h_ng in rc_pts:
        w = 2.0 * math.pi * f
        h_ana = 1.0 / (1.0 + 1j * w * 10000.0 * 15.9154943e-9)
        rel = abs(h_ng - h_ana) / max(abs(h_ana), 1e-6) * 100.0
        max_rc_err = max(max_rc_err, rel)
    assert max_rc_err < 0.1, f"RC LPF ngspice vs analitico error={max_rc_err:.4f}%"

    # Series RLC resonance: L=10mH, C=1uF, R=20 Ohm
    rlc_net = """* RLC Series AC crosscheck
v1 in 0 dc 0 ac 1 0
l1 in n1 10e-3
c1 n1 out 1e-6
r1 out 0 20
.ac dec 20 100 20000
.print ac v(out)
.end
"""
    rlc_pts = run_ngspice_ac(rlc_net, "out")
    max_rlc_err = 0.0
    for f, h_ng in rlc_pts:
        w = 2.0 * math.pi * f
        z_tot = 20.0 + 1j * w * 10e-3 + 1.0 / (1j * w * 1e-6)
        h_ana = 20.0 / z_tot
        rel = abs(h_ng - h_ana) / max(abs(h_ana), 1e-6) * 100.0
        max_rlc_err = max(max_rlc_err, rel)
    assert max_rlc_err < 0.1, f"RLC ngspice vs analitico error={max_rlc_err:.4f}%"

    print(
        f"[PASS] test_ac_ngspice_crosscheck: RC max_err={max_rc_err:.5f}% "
        f"({len(rc_pts)} pts), RLC max_err={max_rlc_err:.5f}% ({len(rlc_pts)} pts)"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
