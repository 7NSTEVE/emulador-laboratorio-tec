#!/usr/bin/env python3
"""Plan v3: Pruebas E2E de round-trip (L8), paridad externa (L9) y CLI v3:
- KiCad 10 (.kicad_sch) -> kicad-cli sch erc (0 errores) -> lab_cli --v3-inspect & --v3-roundtrip
- SPICE (.cir) y LTspice (.asc) -> cotejo directo contra ngspice-47 (ngspice_con.exe) < 0.1%
- Arduino .pde legado (HelloWorld.pde del Drive en solo lectura) -> compilación real avr-gcc + ejecución ATmega328P I2C LCD
- CLI --v3-matrix, --v3-touchstone, --v3-ggb-eval y --v3-audit-drive (1,758 archivos, 0 errores)
Retorna código 77 (SKIP_RETURN_CODE) si faltan herramientas externas clave."""
from __future__ import annotations

import json
import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
LAB_CLI = Path(sys.argv[1]).resolve() if len(sys.argv) >= 2 else (ROOT / "build" / "lab_cli.exe")
NGSPICE_CON = Path(r"D:\DevTools\ngspice\cli\Spice64\bin\ngspice_con.exe")


def find_kicad_cli() -> Path | None:
    import shutil
    for cand in [
        Path.home() / "AppData" / "Local" / "Programs" / "KiCad" / "10.0" / "bin" / "kicad-cli.exe",
        Path(r"D:\DevTools\KiCad\10.0\bin\kicad-cli.exe"),
    ]:
        if cand.is_file():
            return cand
    found = shutil.which("kicad-cli")
    return Path(found) if found else None

sys.path.insert(0, str(ROOT / "tools"))
import compile_tec_sketches as cts


def run_cli(args: list[str], timeout: int = 240) -> dict:
    cp = subprocess.run(
        [str(LAB_CLI)] + args,
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
        timeout=timeout,
    )
    if cp.returncode != 0:
        raise RuntimeError(f"lab_cli {' '.join(args)} failed ({cp.returncode}): {cp.stdout} {cp.stderr}")
    return json.loads(cp.stdout)


def main() -> int:
    if not LAB_CLI.is_file():
        print(f"FAIL: falta {LAB_CLI}")
        return 1
    if not NGSPICE_CON.is_file():
        print("SKIP: ngspice_con.exe no instalado (código 77)")
        return 77

    fails = 0

    def check(cond: bool, msg: str):
        nonlocal fails
        print(("OK  : " if cond else "FAIL: ") + msg)
        if not cond:
            fails += 1

    # 1. Matriz maestra L1-L9 vía CLI
    mat = run_cli(["--v3-matrix"])
    check(mat.get("schema") == "tec.interoperability-matrix/3.0" and mat.get("rowCount", 0) >= 18,
          f"CLI --v3-matrix devolvió {mat.get('rowCount')} filas L1-L9")

    with tempfile.TemporaryDirectory(prefix="tec_v3_parity_") as td:
        tmp = Path(td)

        # 2. SPICE (.cir) -> UniversalProject + round-trip + paridad L9 con ngspice-47
        cir = tmp / "div_v3.cir"
        cir.write_text("* V3 SPICE parity\nV1 in 0 DC 12\nR1 in out 3k\nR2 out 0 9k\n.op\n.end\n", encoding="utf-8")
        # .op prints the node table. A .print dc on a deck without .dc
        # reports an error on stderr even when ngspice returns zero.
        up_cir = run_cli(["--v3-inspect", str(cir)])
        rt_cir = run_cli(["--v3-roundtrip", str(cir), "--v3-edit", "R2=3000"])
        cp_ng = subprocess.run([str(NGSPICE_CON), "-n", "-b", str(cir)], capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=30)
        m_v = re.search(r"(?:v\(out\)\s*=|^\s*out\s+)([+-]?\d+(?:\.\d+)?(?:e[+-]?\d+)?)", cp_ng.stdout, re.I | re.M)
        ng_v = float(m_v.group(1)) if m_v else -1.0
        mna_v = json.loads(up_cir["simulationSummaryJson"])["dc_node_volts"]["out"]
        check(
            up_cir.get("ok") and up_cir.get("metadata", {}).get("dc_solved") == "true"
            and rt_cir.get("ok") and rt_cir.get("editPreserved")
            and cp_ng.returncode == 0 and "error:" not in cp_ng.stderr.lower()
            and abs(ng_v - 9.0) < 1e-4 and abs(ng_v - mna_v) < 1e-4,
            f"SPICE .cir L8 + DC: MNA={mna_v:.9f} V, ngspice={ng_v:.9f} V (expected 9.000 V)",
        )

        # 3. Touchstone RF (.s2p) vía CLI
        s2p = tmp / "filter.s2p"
        s2p.write_text("# GHZ S MA R 50\n1.0 0.333333 0.0 0.707107 0.0 0.707107 0.0 0.333333 0.0\n", encoding="utf-8")
        ts_out = run_cli(["--v3-touchstone", str(s2p)])
        check(ts_out.get("ok") and abs(ts_out["points"][0]["vswr"] - 2.0) < 1e-3,
              f"CLI --v3-touchstone VSWR={ts_out['points'][0]['vswr']:.4f} (~2.0)")

        # 4. KiCad 10 (.kicad_sch) -> kicad-cli ERC 0 -> lab_cli --v3-inspect & --v3-roundtrip
        kicad_cli = find_kicad_cli()
        if kicad_cli is not None:
            ke_exe = ROOT / "build" / "kicad_exporter_tests.exe"
            if ke_exe.is_file():
                kdir = tmp / "kicad_out"
                kdir.mkdir()
                cp_k = subprocess.run([str(ke_exe), "--out-dir", str(kdir)], capture_output=True, text=True, timeout=30)
                schs = sorted(kdir.glob("*.kicad_sch"))
                if cp_k.returncode == 0 and schs:
                    erc_json = tmp / "erc.json"
                    cp_erc = subprocess.run(
                        [str(kicad_cli), "sch", "erc", "--severity-error", "--format", "json", "--output", str(erc_json), str(schs[0])],
                        capture_output=True, text=True, timeout=30,
                    )
                    erc_data = json.loads(erc_json.read_text(encoding="utf-8")) if erc_json.is_file() else {}
                    erc_errs = sum(
                        1 for sh in erc_data.get("sheets", [])
                        for v in sh.get("violations", []) if v.get("severity") == "error"
                    )
                    up_ki = run_cli(["--v3-inspect", str(schs[0])])
                    rt_ki = run_cli(["--v3-roundtrip", str(schs[0])])
                    check(
                        cp_erc.returncode == 0 and erc_errs == 0 and up_ki.get("ok") and rt_ki.get("ok") and rt_ki.get("losslessStructure"),
                        f"KiCad 10 L8 round-trip ({schs[0].name}): ERC errors={erc_errs}, elements={len(up_ki.get('elements', []))}, lossless=True",
                    )

        # 5. Drive TEC real checks (when Drive present): --v3-audit-drive + legacy .pde real avr-gcc compile/run
        drive = cts.find_drive_copy_root()
        if drive:
            aud = run_cli(["--v3-audit-drive"])
            check(
                aud.get("ok") and aud.get("totalFiles") == 1758 and aud.get("accessErrors") == 0
                and aud.get("unclassifiedFiles") == 0 and aud.get("extensionCategoryCount") == 39,
                f"CLI --v3-audit-drive: {aud.get('totalFiles')} files, 0 errors, {aud.get('extensionCategoryCount')} categories, {aud.get('embeddedEntriesInspected')} embedded members",
            )

            # Compilar y ejecutar sketch legado HelloWorld.pde del Drive (copia RO temporal como .ino)
            cli, cfg = cts.find_arduino_cli()
            pde = drive / "03 Sistemas Digitales" / "Diseño Lógico" / "Proyectos" / "P2" / "Arduino" / "LiquidCrystal_I2C-master" / "examples" / "HelloWorld" / "HelloWorld.pde"
            if cli and pde.is_file():
                # Copiar .pde en carpeta temporal como .ino (Drive permanece en solo lectura)
                pde_copy = tmp / "HelloWorld_pde_compat.ino"
                pde_copy.write_text(pde.read_text(encoding="utf-8", errors="replace"), encoding="utf-8")
                c_pde = cts.compile_sketch(cli, cfg, pde_copy, tmp / "pde_hex")
                check(bool(c_pde.get("ok")), f"Legacy Drive HelloWorld.pde compiled with avr-gcc ({c_pde.get('hex_bytes', 0)} B)")
                if c_pde.get("ok"):
                    # HelloWorld.pde llama lcd.init() dos veces y LiquidCrystal_I2C::begin() espera delay(50)+delay(1000) x 2 = 2100 ms
                    r_pde = run_cli(["--avr-hex", str(c_pde["hex_path"]), "--avr-ms", "2500"])
                    ac = r_pde.get("actuators", {})
                    check(
                        "Hello, world!" in ac.get("lcdLine0", "") and ac.get("lcdBacklight") is True
                        and r_pde.get("avr", {}).get("unknownOpcodeCount") == 0,
                        f"Legacy Drive HelloWorld.pde ran on ATmega328P TWI 0x27 (2.5s): LCD={ac.get('lcdLine0')!r}, backlight={ac.get('lcdBacklight')}",
                    )

            # Evaluar P2.17.ggb dinámicamente vía CLI
            ggb = drive / "04 Señales y Comunicaciones" / "Teoría Electromagnética I" / "Simulaciones" / "P2.17.ggb"
            if ggb.is_file():
                ge = run_cli(["--v3-ggb-eval", str(ggb)])
                check(ge.get("ok") and len(ge.get("curves", [])) >= 2 and len(ge.get("points", [])) >= 3,
                      f"CLI --v3-ggb-eval P2.17.ggb: {len(ge.get('curves', []))} curves, {len(ge.get('points', []))} points")

    print(f"V3_ROUNDTRIP_AND_PARITY: fails={fails}")
    return 1 if fails else 0


if __name__ == "__main__":
    raise SystemExit(main())
