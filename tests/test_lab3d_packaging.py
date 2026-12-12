#!/usr/bin/env python3
"""Prueba de empaquetamiento y validación estricta de assets (H09) para build/lab_3d.exe."""
import json
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
EXE = Path(sys.argv[1]).resolve() if len(sys.argv) == 2 else ROOT / "build" / "lab_3d.exe"


def main() -> int:
    if not EXE.exists():
        print(f"FAIL: Falta {EXE}")
        return 1

    fails = 0
    def check(cond: bool, msg: str):
        nonlocal fails
        print(("OK  : " if cond else "FAIL: ") + msg)
        if not cond:
            fails += 1

    with tempfile.TemporaryDirectory() as td:
        tmp = Path(td)
        foreign_cwd = tmp / "arbitrary_foreign_dir"
        foreign_cwd.mkdir()
        shot_ok = tmp / "shot_foreign.png"

        # Interactive evidence may neither be mixed with synthetic events nor
        # overwrite a prior report, even if running from another build folder.
        evidence = tmp / "evidence"
        cp = subprocess.run([str(EXE), "--input-check", str(evidence), "--ui-test", str(tmp / "qt")],
                            cwd=str(foreign_cwd), capture_output=True, timeout=12)
        check(cp.returncode == 2 and b"INPUT_CHECK_ERROR" in cp.stderr and not evidence.exists(),
              "Se rechaza combinar captura interactiva con eventos Qt inyectados")
        evidence.mkdir()
        prior = evidence / "input_check.json"
        prior.write_bytes(b"unchanged")
        cp = subprocess.run([str(EXE), "--input-check", str(evidence)],
                            cwd=str(foreign_cwd), capture_output=True, timeout=12)
        check(cp.returncode == 2 and b"INPUT_CHECK_ERROR" in cp.stderr and prior.read_bytes() == b"unchanged",
              "No se sobrescribe la evidencia previa")

        # 1. Ejecutar desde CWD externo sin --assets -> debe usar assets/ empaquetados junto al exe
        cp = subprocess.run([str(EXE), "--clean", "--shot", str(shot_ok)],
                            cwd=str(foreign_cwd), capture_output=True, text=True, timeout=40)
        check(cp.returncode == 0 and shot_ok.exists() and shot_ok.stat().st_size > 10000,
              f"Ejecución desde CWD ajeno ({foreign_cwd.name}) genera captura válida ({cp.returncode})")

        # 2. Negativa: --assets apuntando a carpeta vacía debe fallar limpiamente con código 3
        empty_dir = tmp / "missing_assets"
        empty_dir.mkdir()
        cp_miss = subprocess.run([str(EXE), "--assets", str(empty_dir)],
                                 cwd=str(foreign_cwd), capture_output=True, text=True, timeout=20)
        check(cp_miss.returncode == 3 and "ASSET_VALIDATION_ERROR" in cp_miss.stderr,
              f"Assets faltantes rechazados limpiamente (exit={cp_miss.returncode})")

        # 3. Negativa: scene_manifest.json corrupto debe fallar con error explícito
        corrupt_dir = tmp / "corrupt_assets"
        corrupt_dir.mkdir()
        (corrupt_dir / "lab_scene.glb").write_bytes(b"glTF" + b"\x00" * 2048)
        (corrupt_dir / "scene_manifest.json").write_text("{corrupt json!!!", encoding="utf-8")
        cp_bad = subprocess.run([str(EXE), "--assets", str(corrupt_dir)],
                                cwd=str(foreign_cwd), capture_output=True, text=True, timeout=20)
        check(cp_bad.returncode == 3 and "corrupto" in cp_bad.stderr.lower(),
              f"Manifiesto corrupto rechazado limpiamente (exit={cp_bad.returncode})")

    return 1 if fails else 0


if __name__ == "__main__":
    raise SystemExit(main())
