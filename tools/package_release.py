#!/usr/bin/env python3
"""Empaquetador portable verificado para el Emulador de Laboratorio de Electrónica.

Genera dist/Emulador-Electronica-portable/ con:
  - lab_3d.exe, lab_gui.exe, lab_cli.exe, divisor_cli.exe, tec_ms14_native.exe
  - assets/ (escena modular GLB, 58 controles, IBL HDR y scene_manifest.json)
  - Dependencias Qt6 (via windeployqt.exe o desde build/) y ngspice.dll
  - tools/lab_mcp_server.py (puente MCP externo listo para agentes IA)
  - SHA256SUMS.txt (integridad forense verificable de cada archivo empaquetado)

Con --verify, copia el paquete a un directorio temporal FUERA del repositorio y
prueba lab_cli.exe, lab_gui.exe y lab_3d.exe de forma completamente autónoma.
No reemplaza una entrega existente hasta comprobar la nueva en dist/.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
import shutil
import socket
import stat
import subprocess
import sys
import tempfile
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
BUILD = ROOT / "build"
DIST_DIR = ROOT / "dist" / "Emulador-Electronica-portable"

CORE_EXECUTABLES = ("lab_3d.exe", "lab_gui.exe", "lab_cli.exe", "divisor_cli.exe", "tec_ms14_native.exe")
EXECUTABLES = CORE_EXECUTABLES + ("gds_bridge_daemon.exe",)
GDS_VM_BIN_CANDIDATES = [
    BUILD / "gds_vm",
    Path(r"D:\gds1000b-vm\bin"),
]
CATALOG_FILES = ("master_catalog_v4.json", "plan809_traceability_v4.json", "materials_v4.json", "fault_taxonomy_v4.json")
MANIFEST = "SHA256SUMS.txt"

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


def check_entry(path: Path) -> None:
    # No seguir enlaces, uniones de Windows o carpetas docentes al copiar ni al publicar.
    if (path.name.casefold() == "recursos drive tec" or path.is_symlink() or
            getattr(path.lstat(), "st_file_attributes", 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT):
        raise ValueError(f"Ruta no admitida en el portable: {path}")


def checked_output(out_dir: Path) -> Path:
    dist = ROOT / "dist"
    if dist.is_symlink() or dist.resolve() != dist:
        raise ValueError(f"dist no puede ser un enlace: {dist}")
    target = Path(os.path.abspath(out_dir))
    if (target.parent != dist or target.resolve() != target or target.is_symlink()
            or target.name.startswith(".") or target.name.casefold() == "recursos drive tec"):
        raise ValueError(f"--out debe ser una subcarpeta directa de {dist}: {target}")
    if target.exists():
        check_entry(target)
        if not target.is_dir():
            raise ValueError(f"--out no es una carpeta: {target}")
    return target


def copy_tree(src: Path, dst: Path) -> None:
    check_entry(src)

    def ignored(base: str, names: list[str]) -> set[str]:
        for name in names:
            check_entry(Path(base) / name)
        return shutil.ignore_patterns("__pycache__", "*.pyc")(base, names)

    shutil.copytree(src, dst, ignore=ignored)


def inventory(directory: Path) -> tuple[dict[str, str], int]:
    """Hash every file except the inventory itself, including unexpected files."""
    check_entry(directory)
    entries = {}
    size = 0
    for path in sorted(directory.rglob("*")):
        check_entry(path)
        if path.is_file() and path != directory / MANIFEST:
            entries[path.relative_to(directory).as_posix()] = sha256_file(path)
            size += path.stat().st_size
    return entries, size


def check_package(directory: Path, *, match_build: bool = False) -> None:
    entries, _ = inventory(directory)
    manifest = directory / MANIFEST
    req_exes = EXECUTABLES if match_build else CORE_EXECUTABLES
    if (not manifest.is_file() or not (directory / "LEAME_PORTABLE.txt").is_file()
            or not all(exe in entries for exe in req_exes)):
        raise ValueError(f"No se reconoce una entrega portable completa: {directory}")
    expected = manifest.read_text(encoding="utf-8").splitlines()
    if sorted(expected) != sorted(f"{digest}  {name}" for name, digest in entries.items()):
        raise ValueError(f"Hay archivos modificados, faltantes o sin registrar en {directory}")
    if match_build:
        origins = {name: BUILD / name for name in EXECUTABLES}
        origins["tools/lab_mcp_server.py"] = ROOT / "tools" / "lab_mcp_server.py"
        for path in (ROOT / "data" / "catalog").rglob("*.json"):
            origins[path.relative_to(ROOT).as_posix()] = path
        # CAD and attribution travel together. An installed build may use
        # the parametric fallback; never publish a silently incomplete bundle.
        for filename, expected_sha in (
            ("SOIC-8.glb", "f326c598134216ccd7caeb57e6815ce8b703a3f2dc889c5a4d3647fb95e429cb"),
            ("SOIC-8.md", "89002c7a389520c0dd6bfb271d901f4694b47432c8b60768014bc038965cc29a"),
        ):
            name = "data/catalog/packages/" + filename
            path = ROOT / name
            if not path.is_file() or path.stat().st_size > 103216:
                raise ValueError(f"Falta el recurso CAD o su atribución: {name}")
            data = path.read_bytes()
            if path.suffix == ".md":
                data = data.replace(b"\r\n", b"\n")
            if hashlib.sha256(data).hexdigest() != expected_sha:
                raise ValueError(f"SHA de CAD o atribución no reconocido: {name}")
            origins[name] = path
        for name, source in origins.items():
            if entries.get(name) != sha256_file(source):
                raise ValueError(f"Portable distinto de la compilación o fuente actual: {name}")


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
            copy_tree(src, dst)


def _assemble(out_dir: Path) -> dict:
    for exe in EXECUTABLES:
        if not (BUILD / exe).exists():
            raise FileNotFoundError(f"Falta binario compilado: {BUILD / exe}")

    out_dir.mkdir()

    for exe in EXECUTABLES:
        shutil.copy2(BUILD / exe, out_dir / exe)

    assets_src = BUILD / "assets"
    if not assets_src.exists():
        assets_src = ROOT / "blender" / "assets"
    copy_tree(assets_src, out_dir / "assets")

    # Copiar datos limpios de atlas GDS-1202B, firmwares oficiales (NanoVNA-H4), currículo y catálogo maestro v4
    for rel_data in ("data/gds1202b", "data/firmware", "data/tec_curriculum", "data/catalog"):
        src_d = ROOT / rel_data
        if src_d.exists() and src_d.is_dir():
            dst_d = out_dir / rel_data
            copy_tree(src_d, dst_d)

    # Copiar puente MCP externo y herramientas de intercambio TEC v3 (sin __pycache__)
    tools_out = out_dir / "tools"
    tools_out.mkdir(parents=True, exist_ok=True)
    shutil.copy2(ROOT / "tools" / "lab_mcp_server.py", tools_out / "lab_mcp_server.py")
    tec_v3_src = ROOT / "tools" / "tec_v3"
    if tec_v3_src.exists() and tec_v3_src.is_dir():
        copy_tree(tec_v3_src, tools_out / "tec_v3")
    shutil.copy2(ROOT / "tools" / "Medir-laptop.cmd", out_dir / "Medir-laptop.cmd")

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

    # Descompresor Zstd nativo para Fusion 360 .f3d (ZIP metodo 93 sin subproceso 7z)
    for zstd_cand in (BUILD / "libzstd.dll", Path(r"D:\DevTools\msys64\ucrt64\bin\libzstd.dll"), Path(r"D:\DevTools\ImHex\libzstd.dll")):
        if zstd_cand.is_file():
            shutil.copy2(zstd_cand, out_dir / "libzstd.dll")
            break

    # QEMU ARM nativo Windows x64 + DLLs mínimas para firmware real GDS-1202B (cero WSL2/Python)
    gds_vm_src = find_first([c for c in GDS_VM_BIN_CANDIDATES if (c / "qemu-system-arm.exe").is_file()])
    gds_vm_included = False
    if gds_vm_src:
        gds_vm_dst = out_dir / "gds_vm"
        gds_vm_dst.mkdir(parents=True, exist_ok=True)
        for item in sorted(gds_vm_src.iterdir()):
            if item.is_file() and item.suffix.lower() in (".exe", ".dll"):
                shutil.copy2(item, gds_vm_dst / item.name)
        gds_vm_included = (gds_vm_dst / "qemu-system-arm.exe").is_file()

    readme_txt = (
        "Emulador de Laboratorio de Electrónica (Paquete Portable Windows x64)\n"
        "=====================================================================\n\n"
        "Ejecutables incluidos:\n"
        "  - lab_3d.exe          : Laboratorio 3D GPU (Qt Quick 3D + MNA/ngspice-47 + MCP vivo + IA + 14 prácticas EL-2110 + KiCad 10 + Arduino Uno)\n"
        "  - lab_gui.exe         : Consola de escritorio 2D canónica (comparte 100% el modelo físico labengine)\n"
        "  - lab_cli.exe         : Motor de línea de comandos para automatización, SPICE, KiCad PCB, MAT/EDA y pruebas\n"
        "  - divisor_cli.exe     : Verificador metrológico del divisor 10V / 1M / 1M\n"
        "  - tec_ms14_native.exe : Extractor topológico nativo C++23 para contenedores .ms14\n"
        "  - gds_bridge_daemon.exe : Puente nativo C++23 para ejecutar el SO/firmware real del GDS-1202B con gds_vm/qemu-system-arm.exe (sin WSL2 ni Python)\n"
        "  - tools/lab_mcp_server.py : Puente MCP stdio (JSON-RPC 2.0) para agentes IA externos\n"
        "  - tools/tec_v3/lab_exchange.py : Utilidades de intercambio v3 (plan, catálogos, modelos, verificadores)\n\n"
        "Integridad:\n"
        "  Consulte SHA256SUMS.txt para verificar la huella SHA-256 de cada archivo del paquete.\n"
    )
    (out_dir / "LEAME_PORTABLE.txt").write_text(readme_txt, encoding="utf-8")

    # Generar SHA256SUMS.txt
    files, total_bytes = inventory(out_dir)
    lines = [f"{digest}  {name}" for name, digest in files.items()]
    sums_path = out_dir / MANIFEST
    sums_path.write_text("\n".join(lines) + "\n", encoding="utf-8")

    return {
        "out_dir": str(out_dir),
        "file_count": len(files) + 1,
        "total_bytes": total_bytes + sums_path.stat().st_size,
        "ngspice_dll_included": ng_included,
        "gds_vm_included": gds_vm_included,
        "sha256sums": str(sums_path),
    }


def build_package(out_dir: Path, *, verify: bool = False) -> dict:
    target = checked_output(out_dir)
    target.parent.mkdir(exist_ok=True)
    stage = Path(tempfile.mkdtemp(prefix=".portable-", dir=target.parent))
    previous, pending = stage / "previous", stage / "pending"
    published = False
    try:
        info = _assemble(pending)
        if verify:
            verify_portable_clean_dir(pending)
        # Validate again at publication, catching concurrent rebuilds or catalog edits.
        check_package(pending, match_build=True)
        if checked_output(target).exists():
            if any(target.iterdir()):
                check_package(target)  # Never discard an unrelated or locally changed directory.
            target.rename(previous)
        try:
            pending.rename(target)
            published = True
        except BaseException:
            if previous.exists():
                previous.rename(target)
            raise
        info.update(out_dir=str(target), sha256sums=str(target / MANIFEST))
        return info
    finally:
        # If rollback itself fails, keep the original under 'previous' for recovery.
        if (published or not previous.exists()) and stage.resolve().parent == ROOT / "dist":
            shutil.rmtree(stage)


def verify_portable_clean_dir(pkg_dir: Path) -> None:
    with tempfile.TemporaryDirectory(prefix="el2110_portable_verify_") as td:
        clean_pkg = Path(td) / "portable"
        copy_tree(pkg_dir, clean_pkg)
        check_package(clean_pkg, match_build=True)
        env = os.environ.copy()
        # Aislar PATH de Qt/ngspice para demostrar portabilidad real autocontenida
        sys_root = os.environ.get("SystemRoot", r"C:\Windows")
        env["PATH"] = f"{sys_root}\\System32;{sys_root}"

        for key in ("QT_PLUGIN_PATH", "QT_QPA_PLATFORM_PLUGIN_PATH", "QML_IMPORT_PATH", "QML2_IMPORT_PATH",
                    "LAB_NGSPICE_DLL", "LAB_TEC_RESOURCES_DIR", "SPICE_SCRIPTS",
                    "LAB_LIVE_URL", "LAB_LIVE_TOKEN", "PYTHONPATH", "PYTHONHOME"):
            env.pop(key, None)
        # 0. Garantizar que Recursos Drive TEC NUNCA se incluyó y data/tec_curriculum sí existe
        if (clean_pkg / "Recursos Drive TEC").exists():
            raise RuntimeError("ERROR: Recursos Drive TEC no debe empaquetarse en el paquete portable")
        if not (clean_pkg / "data" / "tec_curriculum" / "areas_manifest.json").exists():
            raise RuntimeError("Falta data/tec_curriculum/areas_manifest.json en el paquete portable")

        # 0b. Verificar operación autónoma de Suite TEC y Catálogo Maestro v4 sin Drive ni MathEnv_Stable
        r_suite = subprocess.run([str(clean_pkg / "lab_cli.exe"), "--tec-areas"],
                                 cwd=str(clean_pkg), env=env, capture_output=True, text=True, timeout=15)
        if r_suite.returncode != 0 or '"09"' not in r_suite.stdout:
            raise RuntimeError(f"Portable lab_cli --tec-areas fallo: {r_suite.stderr}")
        # Launch outside the portable directory: resolve data from the executable,
        # and check the four *loaded* databases rather than merely the schema name.
        r_v4 = subprocess.run([str(clean_pkg / "lab_cli.exe"), "--v4-catalog-summary"],
                              cwd=td, env=env, capture_output=True, encoding="utf-8", timeout=15)
        if r_v4.returncode:
            raise RuntimeError(f"Portable lab_cli --v4-catalog-summary fallo: {r_v4.stderr}")
        catalog = json.loads(r_v4.stdout)
        expected = {file: sha256_file(ROOT / "data" / "catalog" / file) for file in CATALOG_FILES}
        hashes = {file: value.lower() for file, value in catalog.get("fileSha256", {}).items()}
        if not catalog.get("ok") or catalog.get("schema") != "tec.catalog-summary/4.0" or hashes != expected:
            raise RuntimeError(f"Portable: catalogo cargado no coincide con la fuente: {hashes}")
        query = {"jsonrpc": "2.0", "id": 1, "method": "tools/call",
                 "params": {"name": "v4_catalog_query", "arguments": {"course_code": "EL2110"}}}
        mcp = subprocess.run([sys.executable, "-B", str(clean_pkg / "tools" / "lab_mcp_server.py"), "--headless"],
                             cwd=td, env=env, input=json.dumps(query) + "\n", capture_output=True,
                             encoding="utf-8", timeout=30)
        if mcp.returncode:
            raise RuntimeError(f"Portable MCP headless fallo: {mcp.stderr}")
        result = json.loads(mcp.stdout)["result"]
        if result.get("isError"):
            raise RuntimeError(f"Portable MCP catalogo fallo: {result}")
        hits = json.loads(result["content"][0]["text"]).get("entries")
        source_catalog = json.loads((ROOT / "data" / "catalog" / "master_catalog_v4.json").read_text(encoding="utf-8"))
        expected_ids = sorted(e["id"] for e in source_catalog["entries"] if "EL2110" in e["plan809Courses"])
        if (not hits or not all("EL2110" in hit["plan809Courses"] for hit in hits)
                or sorted(hit["id"] for hit in hits) != expected_ids):
            raise RuntimeError("Portable MCP no devuelve el conjunto exacto de fichas de EL2110")
        print(f"PORTABLE_CATALOG_OK: {len(hashes)} SHA256; MCP headless: {len(hits)} fichas EL2110")
        if not (clean_pkg / "tec_ms14_native.exe").exists():
            raise RuntimeError("Falta tec_ms14_native.exe en el paquete portable")
        r_ex_cat = subprocess.run([sys.executable, "-B", str(clean_pkg / "tools" / "tec_v3" / "lab_exchange.py"), "catalog"],
                                  cwd=str(clean_pkg), env=env, capture_output=True, text=True, timeout=20)
        if r_ex_cat.returncode != 0 or '"tec.lab-exchange/1"' not in r_ex_cat.stdout:
            raise RuntimeError(f"Portable tools/tec_v3/lab_exchange.py catalog fallo: {r_ex_cat.stderr}")
        r_ex_course = subprocess.run([sys.executable, "-B", str(clean_pkg / "tools" / "tec_v3" / "lab_exchange.py"), "plan", "--course", "EL2110"],
                                     cwd=str(clean_pkg), env=env, capture_output=True, text=True, timeout=20)
        if r_ex_course.returncode != 0 or '"tec.catalog-expansion.course-report/1"' not in r_ex_course.stdout:
            raise RuntimeError(f"Portable tools/tec_v3/lab_exchange.py plan --course EL2110 fallo: {r_ex_course.stderr}")

        # 1. lab_cli.exe + verificacion ngspice.dll autocontenida
        out_json = Path(td) / "cli_out.json"
        r_cli = subprocess.run([str(clean_pkg / "lab_cli.exe"), "--preset", "13", "--solver", "crosscheck", "--out", str(out_json)],
                               cwd=str(clean_pkg), env=env, capture_output=True, text=True, timeout=20)
        if r_cli.returncode != 0 or not out_json.exists():
            raise RuntimeError(f"Portable lab_cli fallo ({r_cli.returncode}): {r_cli.stderr}")
        cli_data = json.loads(out_json.read_text(encoding="utf-8"))
        solver_info = cli_data.get("solver", {})
        ng_ok = bool(solver_info.get("ngspice_available", False))
        cc_ok = bool(solver_info.get("crosscheck_ran", False))
        ng_path = str(solver_info.get("ngspice_dll", ""))
        if not ng_ok or not cc_ok:
            raise RuntimeError(f"Portable lab_cli no cargo ngspice.dll autocontenida: {solver_info}")
        if Path(ng_path).resolve() != clean_pkg / "ngspice.dll":
            raise RuntimeError(f"Portable lab_cli cargo ngspice externo en vez del paquete: {ng_path}")

        # 2. lab_gui.exe --shot
        gui_png = Path(td) / "portable_gui.png"
        r_gui = subprocess.run([str(clean_pkg / "lab_gui.exe"), "--preset", "0", "--shot", str(gui_png)],
                               cwd=str(clean_pkg), env=env, capture_output=True, text=True, timeout=30)
        if r_gui.returncode != 0 or not gui_png.exists() or gui_png.stat().st_size < 10_000:
            raise RuntimeError(f"Portable lab_gui fallo ({r_gui.returncode}): {r_gui.stderr}")

        # 3. lab_3d.exe --clean --shot
        shot_3d = Path(td) / "portable_3d.png"
        r_3d = subprocess.run([str(clean_pkg / "lab_3d.exe"), "--clean", "--no-control-server", "--ai-memory-vault", "--size", "1280x720", "--shot", str(shot_3d)],
                              cwd=str(clean_pkg), env=env, capture_output=True, text=True, timeout=45)
        if r_3d.returncode != 0 or not shot_3d.exists() or shot_3d.stat().st_size < 30_000:
            raise RuntimeError(f"Portable lab_3d fallo ({r_3d.returncode}): stdout={r_3d.stdout} stderr={r_3d.stderr}")

        # 4. gds_bridge_daemon.exe + gds_vm/qemu-system-arm.exe + firmware oficial embebido (cero WSL2/Python/PATH externo)
        gds_qemu = clean_pkg / "gds_vm" / "qemu-system-arm.exe"
        gds_fw = clean_pkg / "data" / "gds1202b" / "firmware" / "GDS-1000B-v1.32-oficial.zip"
        nanovna_fw = clean_pkg / "data" / "firmware" / "nanovna_h4" / "NanoVNA.H4.v1.2.46.bin"
        tinysa_fw = clean_pkg / "data" / "firmware" / "tinysa_ultra" / "tinySA4_v1.4-354-gd17726a.bin"
        gds_daemon = clean_pkg / "gds_bridge_daemon.exe"
        for req_p in (gds_daemon, gds_qemu, gds_fw, nanovna_fw, tinysa_fw):
            if not req_p.is_file():
                raise RuntimeError(f"Falta componente autocontenido de firmware real en portable: {req_p}")
        env_gds = dict(env)
        env_gds["PATH"] = f"{clean_pkg / 'gds_vm'};{sys_root}\\System32;{sys_root}"
        for k_gds in ("GDS_VM_QEMU_EXE", "GDS_VM_FIRMWARE_ZIP", "GDS_VM_RUNTIME_DIR", "GDS_VM_KEYMAP"):
            env_gds.pop(k_gds, None)
        r_qm = subprocess.run([str(gds_qemu), "-M", "help"], cwd=str(clean_pkg / "gds_vm"),
                              env=env_gds, capture_output=True, text=True, timeout=15)
        if (r_qm.returncode != 0 or "xilinx-zynq-gds1000b" not in r_qm.stdout or
                "nanovna-h4" not in r_qm.stdout or "tinysa-ultra" not in r_qm.stdout):
            raise RuntimeError(f"Portable qemu-system-arm fallo o faltan maquinas GDS/NanoVNA/tinySA: rc={r_qm.returncode} err={r_qm.stderr}")

        with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as s_free:
            s_free.bind(("127.0.0.1", 0))
            gds_port = s_free.getsockname()[1]
        daemon_env = dict(env)
        for k_gds in ("GDS_VM_QEMU_EXE", "GDS_VM_FIRMWARE_ZIP", "GDS_VM_RUNTIME_DIR", "GDS_VM_KEYMAP"):
            daemon_env.pop(k_gds, None)
        dproc = subprocess.Popen(
            [str(gds_daemon), "--host", "127.0.0.1", "--port", str(gds_port)],
            cwd=str(clean_pkg), env=daemon_env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
        )
        gds_idn = ""
        try:
            deadline = time.monotonic() + 60.0
            while time.monotonic() < deadline:
                if dproc.poll() is not None:
                    out_d = dproc.stdout.read() if dproc.stdout else ""
                    raise RuntimeError(f"Portable gds_bridge_daemon salio prematuramente ({dproc.returncode}): {out_d[-800:]}")
                try:
                    with socket.create_connection(("127.0.0.1", gds_port), timeout=2.0) as cs:
                        cs.sendall(b"STATUS\n")
                        ln = cs.makefile("r", encoding="utf-8", errors="replace").readline().strip()
                        if ln:
                            st = json.loads(ln)
                            if st.get("error"):
                                raise RuntimeError(f"Portable gds_bridge_daemon reporto error: {st['error']}")
                            if st.get("ready"):
                                gds_idn = str(st.get("idn", ""))
                                break
                except RuntimeError:
                    raise
                except Exception:
                    pass
                time.sleep(0.4)
            if "GDS-1202B" not in gds_idn or "V1.32" not in gds_idn:
                raise RuntimeError(f"Portable gds_bridge_daemon no alcanzo estado listo con IDN V1.32 (idn={gds_idn!r})")
        finally:
            try:
                with socket.create_connection(("127.0.0.1", gds_port), timeout=2.0) as cs:
                    cs.sendall(b"QUIT\n")
                    cs.recv(256)
            except Exception:
                pass
            try:
                dproc.wait(timeout=5)
            except Exception:
                dproc.kill()
                dproc.wait(timeout=3)

        # 5. Verificar arranque autocontenido --profile nanovna_h4 en cuarto limpio
        with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as s_free2:
            s_free2.bind(("127.0.0.1", 0))
            nv_port = s_free2.getsockname()[1]
        nv_proc = subprocess.Popen(
            [str(gds_daemon), "--profile", "nanovna_h4", "--host", "127.0.0.1", "--port", str(nv_port)],
            cwd=str(clean_pkg), env=daemon_env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
        )
        nv_ver = ""
        try:
            nv_deadline = time.monotonic() + 25.0
            while time.monotonic() < nv_deadline:
                if nv_proc.poll() is not None:
                    out_n = nv_proc.stdout.read() if nv_proc.stdout else ""
                    raise RuntimeError(f"Portable nanovna_h4 salio prematuramente ({nv_proc.returncode}): {out_n[-600:]}")
                try:
                    with socket.create_connection(("127.0.0.1", nv_port), timeout=2.0) as cs:
                        cs.sendall(b'{"cmd":"status"}\n')
                        ln = cs.makefile("r", encoding="utf-8", errors="replace").readline().strip()
                        if ln:
                            st = json.loads(ln)
                            if st.get("vm_ready"):
                                nv_ver = str(st.get("version", ""))
                                break
                except Exception:
                    pass
                time.sleep(0.3)
            if not nv_ver:
                raise RuntimeError("Portable nanovna_h4 no alcanzo estado listo en 25s")
        finally:
            try:
                with socket.create_connection(("127.0.0.1", nv_port), timeout=2.0) as cs:
                    cs.sendall(b'{"cmd":"quit"}\n')
                    cs.recv(256)
            except Exception:
                pass
            try:
                nv_proc.wait(timeout=5)
            except Exception:
                nv_proc.kill()
                nv_proc.wait(timeout=3)

        # 6. Verificar arranque autocontenido --profile tinysa_ultra en cuarto limpio (ST7796S lcd_px > 5000)
        with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as s_free3:
            s_free3.bind(("127.0.0.1", 0))
            sa_port = s_free3.getsockname()[1]
        sa_proc = subprocess.Popen(
            [str(gds_daemon), "--profile", "tinysa_ultra", "--host", "127.0.0.1", "--port", str(sa_port)],
            cwd=str(clean_pkg), env=daemon_env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
        )
        sa_ver = ""
        sa_px = 0
        try:
            sa_deadline = time.monotonic() + 25.0
            while time.monotonic() < sa_deadline:
                if sa_proc.poll() is not None:
                    out_s = sa_proc.stdout.read() if sa_proc.stdout else ""
                    raise RuntimeError(f"Portable tinysa_ultra salio prematuramente ({sa_proc.returncode}): {out_s[-600:]}")
                try:
                    with socket.create_connection(("127.0.0.1", sa_port), timeout=2.0) as cs:
                        cs.sendall(b'{"cmd":"status"}\n')
                        ln = cs.makefile("r", encoding="utf-8", errors="replace").readline().strip()
                        if ln:
                            st = json.loads(ln)
                            if st.get("vm_ready") and int(st.get("lcd_px", 0)) > 5000:
                                sa_ver = str(st.get("version", ""))
                                sa_px = int(st.get("lcd_px", 0))
                                break
                except Exception:
                    pass
                time.sleep(0.3)
            if not sa_ver or sa_px <= 5000:
                raise RuntimeError(f"Portable tinysa_ultra no alcanzo estado listo con lcd_px>5000 en 25s (ver={sa_ver!r}, px={sa_px})")
        finally:
            try:
                with socket.create_connection(("127.0.0.1", sa_port), timeout=2.0) as cs:
                    cs.sendall(b'{"cmd":"quit"}\n')
                    cs.recv(256)
            except Exception:
                pass
            try:
                sa_proc.wait(timeout=5)
            except Exception:
                sa_proc.kill()
                sa_proc.wait(timeout=3)

        print(f"PORTABLE_VERIFY_OK: clean_dir={clean_pkg} cli={out_json.stat().st_size}B gui_png={gui_png.stat().st_size}B 3d_png={shot_3d.stat().st_size}B gds_vm_idn={gds_idn} nanovna_ver={nv_ver} tinysa_ver={sa_ver} tinysa_px={sa_px}")


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=str(DIST_DIR))
    ap.add_argument("--verify", action="store_true")
    args = ap.parse_args()

    out_dir = Path(args.out)
    info = build_package(out_dir, verify=args.verify)
    print(f"PACKAGE_OK: {info['out_dir']} files={info['file_count']} bytes={info['total_bytes']} ngspice_dll={info['ngspice_dll_included']} gds_vm={info['gds_vm_included']}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
