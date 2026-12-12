#!/usr/bin/env python3
"""Empaquetador portable verificado para el Emulador de Laboratorio TEC EL-2110.

Genera dist/Emulador-TEC-EL2110-portable/ con:
  - lab_3d.exe, lab_gui.exe, lab_cli.exe, divisor_cli.exe
  - assets/ (escena modular GLB, 58 controles, IBL HDR y scene_manifest.json)
  - Dependencias Qt6 (via windeployqt.exe o desde build/) y ngspice.dll
  - tools/lab_mcp_server.py (puente MCP externo listo para agentes IA)
  - SHA256SUMS.txt (integridad forense verificable de cada archivo empaquetado)

Con --verify, copia el paquete a un directorio temporal FUERA del repositorio y
prueba lab_cli.exe, lab_gui.exe y lab_3d.exe de forma completamente autónoma.
"""
from __future__ import annotations

import argparse
import hashlib
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
BUILD = ROOT / "build"
DIST_DIR = ROOT / "dist" / "Emulador-TEC-EL2110-portable"

WINDEPLOYQT_CANDIDATES = [
    Path(r"D:\DevTools\Qt\6.8.3\msvc2022_64\bin\windeployqt.exe"),
    Path(r"C:\Qt\6.8.3\msvc2022_64\bin\windeployqt.exe"),
]
NGSPICE_DLL_CANDIDATES = [
    Path(r"D:\DevTools\ngspice\dll\Spice64_dll\dll-vs\ngspice.dll"),
    BUILD / "ngspice.dll",
]


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def find_first(candidates: list[Path]) -> Path | None:
    for c in candidates:
        if c.exists():
            return c
    return None


def copy_runtime_deps_from_build(out_dir: Path) -> None:
    for item in BUILD.iterdir():
        if item.suffix.lower() == ".dll":
            shutil.copy2(item, out_dir / item.name)
    for sub in ("platforms", "imageformats", "styles", "tls", "networkinformation", "qml", "generic", "iconengines", "assetimporters"):
        src = BUILD / sub
        if src.exists() and src.is_dir():
            dst = out_dir / sub
            if dst.exists():
                shutil.rmtree(dst)
            shutil.copytree(src, dst)


def build_package(out_dir: Path) -> dict:
    exes = ["lab_3d.exe", "lab_gui.exe", "lab_cli.exe", "divisor_cli.exe"]
    for exe in exes:
        if not (BUILD / exe).exists():
            raise FileNotFoundError(f"Falta binario compilado: {BUILD / exe}")

    if out_dir.exists():
        shutil.rmtree(out_dir)
    out_dir.mkdir(parents=True, exist_ok=True)

    for exe in exes:
        shutil.copy2(BUILD / exe, out_dir / exe)

    assets_src = BUILD / "assets"
    if not assets_src.exists():
        assets_src = ROOT / "blender" / "assets"
    shutil.copytree(assets_src, out_dir / "assets")

    # Copiar puente MCP externo
    tools_out = out_dir / "tools"
    tools_out.mkdir(parents=True, exist_ok=True)
    shutil.copy2(ROOT / "tools" / "lab_mcp_server.py", tools_out / "lab_mcp_server.py")

    # Dependencias Qt6 (preferir copia limpia ya desplegada en build/, luego reforzar con windeployqt si hace falta)
    copy_runtime_deps_from_build(out_dir)
    windeploy = find_first(WINDEPLOYQT_CANDIDATES)
    if windeploy and not (out_dir / "Qt6Core.dll").exists():
        qml_dir = ROOT / "src" / "lab_3d" / "qml"
        for target_exe in ("lab_3d.exe", "lab_gui.exe"):
            cmd = [str(windeploy), "--release", "--no-translations", "--no-system-d3d-compiler"]
            if target_exe == "lab_3d.exe" and qml_dir.exists():
                cmd += ["--qmldir", str(qml_dir)]
            cmd.append(str(out_dir / target_exe))
            subprocess.run(cmd, check=True, capture_output=True, text=True)

    # Motor SPICE real ngspice-47 DLL + dependencias hermanas (sndfile, samplerate, libomp140)
    ng_dll = find_first(NGSPICE_DLL_CANDIDATES)
    ng_included = False
    if ng_dll:
        for sibling_dll in sorted(ng_dll.parent.glob("*.dll")):
            shutil.copy2(sibling_dll, out_dir / sibling_dll.name)
        ng_included = (out_dir / "ngspice.dll").exists()

    readme_txt = (
        "Emulador de Laboratorio de Electrónica TEC EL-2110 (Paquete Portable Windows x64)\n"
        "=================================================================================\n\n"
        "Ejecutables incluidos:\n"
        "  - lab_3d.exe      : Laboratorio 3D GPU (Qt Quick 3D + MNA/ngspice-47 + MCP vivo + IA + 14 prácticas EL-2110 + KiCad 10 + Arduino Uno)\n"
        "  - lab_gui.exe     : Consola de escritorio 2D canónica (comparte 100% el modelo físico labengine)\n"
        "  - lab_cli.exe     : Motor de línea de comandos para automatización, SPICE y pruebas\n"
        "  - divisor_cli.exe : Verificador metrológico del divisor 10V / 1M / 1M\n"
        "  - tools/lab_mcp_server.py : Puente MCP stdio (JSON-RPC 2.0) para agentes IA externos\n\n"
        "Integridad:\n"
        "  Consulte SHA256SUMS.txt para verificar la huella SHA-256 de cada archivo del paquete.\n"
    )
    (out_dir / "LEAME_PORTABLE.txt").write_text(readme_txt, encoding="utf-8")

    # Generar SHA256SUMS.txt
    files = sorted(p for p in out_dir.rglob("*") if p.is_file() and p.name != "SHA256SUMS.txt")
    lines = []
    total_bytes = 0
    for f in files:
        rel = f.relative_to(out_dir).as_posix()
        digest = sha256_file(f)
        total_bytes += f.stat().st_size
        lines.append(f"{digest}  {rel}")
    sums_path = out_dir / "SHA256SUMS.txt"
    sums_path.write_text("\n".join(lines) + "\n", encoding="utf-8")

    return {
        "out_dir": str(out_dir),
        "file_count": len(files) + 1,
        "total_bytes": total_bytes + sums_path.stat().st_size,
        "ngspice_dll_included": ng_included,
        "sha256sums": str(sums_path),
    }


def verify_portable_clean_dir(pkg_dir: Path) -> None:
    with tempfile.TemporaryDirectory(prefix="el2110_portable_verify_") as td:
        clean_pkg = Path(td) / "portable"
        shutil.copytree(pkg_dir, clean_pkg)
        env = os.environ.copy()
        # Aislar PATH de Qt/ngspice para demostrar portabilidad real autocontenida
        sys_root = os.environ.get("SystemRoot", r"C:\Windows")
        env["PATH"] = f"{sys_root}\\System32;{sys_root}"

        # 1. lab_cli.exe + verificacion ngspice.dll autocontenida
        out_json = Path(td) / "cli_out.json"
        r_cli = subprocess.run([str(clean_pkg / "lab_cli.exe"), "--preset", "13", "--solver", "crosscheck", "--out", str(out_json)],
                               cwd=str(clean_pkg), env=env, capture_output=True, text=True, timeout=20)
        if r_cli.returncode != 0 or not out_json.exists():
            raise RuntimeError(f"Portable lab_cli fallo ({r_cli.returncode}): {r_cli.stderr}")
        import json as _json
        cli_data = _json.loads(out_json.read_text(encoding="utf-8"))
        solver_info = cli_data.get("solver", {})
        ng_ok = bool(solver_info.get("ngspice_available", False))
        cc_ok = bool(solver_info.get("crosscheck_ran", False))
        ng_path = str(solver_info.get("ngspice_dll", ""))
        if not ng_ok or not cc_ok:
            raise RuntimeError(f"Portable lab_cli no cargo ngspice.dll autocontenida: {solver_info}")
        if str(clean_pkg).lower() not in ng_path.lower():
            raise RuntimeError(f"Portable lab_cli cargo ngspice externo en vez del paquete: {ng_path}")

        # 2. lab_gui.exe --shot
        gui_png = Path(td) / "portable_gui.png"
        r_gui = subprocess.run([str(clean_pkg / "lab_gui.exe"), "--preset", "0", "--shot", str(gui_png)],
                               cwd=str(clean_pkg), env=env, capture_output=True, text=True, timeout=30)
        if r_gui.returncode != 0 or not gui_png.exists() or gui_png.stat().st_size < 10_000:
            raise RuntimeError(f"Portable lab_gui fallo ({r_gui.returncode}): {r_gui.stderr}")

        # 3. lab_3d.exe --clean --shot
        shot_3d = Path(td) / "portable_3d.png"
        r_3d = subprocess.run([str(clean_pkg / "lab_3d.exe"), "--clean", "--size", "1280x720", "--shot", str(shot_3d)],
                              cwd=str(clean_pkg), env=env, capture_output=True, text=True, timeout=45)
        if r_3d.returncode != 0 or not shot_3d.exists() or shot_3d.stat().st_size < 30_000:
            raise RuntimeError(f"Portable lab_3d fallo ({r_3d.returncode}): stdout={r_3d.stdout} stderr={r_3d.stderr}")

        print(f"PORTABLE_VERIFY_OK: clean_dir={clean_pkg} cli={out_json.stat().st_size}B gui_png={gui_png.stat().st_size}B 3d_png={shot_3d.stat().st_size}B")


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=str(DIST_DIR))
    ap.add_argument("--verify", action="store_true")
    args = ap.parse_args()

    out_dir = Path(args.out)
    info = build_package(out_dir)
    print(f"PACKAGE_OK: {info['out_dir']} files={info['file_count']} bytes={info['total_bytes']} ngspice_dll={info['ngspice_dll_included']}")
    if args.verify:
        verify_portable_clean_dir(out_dir)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
