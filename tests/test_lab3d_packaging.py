#!/usr/bin/env python3
"""Prueba de empaquetamiento y validación estricta de assets (H09) para build/lab_3d.exe."""
import json
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path
from unittest.mock import patch

ROOT = Path(__file__).resolve().parent.parent
EXE = Path(sys.argv[1]).resolve() if len(sys.argv) == 2 else ROOT / "build" / "lab_3d.exe"


def check_portable_publish(tmp: Path, check) -> None:
    """Ejercitar la transacción sin tocar dist/ real ni lanzar los binarios de prueba."""
    sys.path.insert(0, str(ROOT / "tools"))
    try:
        import package_release as pkg
    finally:
        sys.path.pop(0)

    def rejected(operation, exception=ValueError):
        try:
            operation()
        except exception:
            return True
        return False

    root = tmp.resolve() / "sample"
    build = root / "build"
    target = root / "dist" / "portable"
    for sub in ("build/assets", "data/catalog", "tools"):
        (root / sub).mkdir(parents=True, exist_ok=True)
    for exe in pkg.EXECUTABLES:
        (build / exe).write_bytes(b"fixture-1")
    for tool in ("lab_mcp_server.py", "Medir-laptop.cmd"):
        (root / "tools" / tool).write_bytes(b"")
    (root / "data/catalog/master_catalog_v4.json").write_text("{}", encoding="utf-8")
    with patch.multiple(pkg, ROOT=root, BUILD=build, WINDEPLOYQT_CANDIDATES=[], NGSPICE_DLL_CANDIDATES=[]):
        check(all(rejected(lambda: pkg.build_package(bad)) for bad in
                  (root, root / "dist", build, target / "child", target.parent / ".." / "tools")),
              "Publicación restringida a un único destino bajo dist/")
        # Fixture only: a verified release must carry the CAD and its license.
        cad = Path("data/catalog/packages")
        (root / cad).mkdir()
        glb, credit = cad / "SOIC-8.glb", cad / "SOIC-8.md"
        for rel in (glb, credit):
            check(rejected(lambda: pkg.build_package(target)) and not target.exists(),
                  f"Bloqueo al faltar {rel.name}, sin publicar un paquete incompleto")
            (root / rel).write_bytes((ROOT / rel).read_bytes())
        pkg.build_package(target)
        baseline, _ = pkg.inventory(target)
        for rel in (glb, credit):
            asset = root / rel
            check(baseline.get(rel.as_posix()) == pkg.sha256_file(ROOT / rel),
                  f"Portable contiene {rel.name} con el hash del original")
            asset.write_bytes(b"incorrect-cad-or-credit")
            check(rejected(lambda: pkg.build_package(target)) and pkg.inventory(target)[0] == baseline,
                  f"Se rechaza {rel.name} modificado sin sustituir la entrega")
            asset.write_bytes((ROOT / rel).read_bytes())
        (build / "lab_cli.exe").write_bytes(b"fixture-2")
        with patch.object(pkg, "verify_portable_clean_dir", side_effect=RuntimeError("simulated")):
            check(rejected(lambda: pkg.build_package(target, verify=True), RuntimeError)
                  and pkg.inventory(target)[0] == baseline,
                  "Una verificación fallida conserva íntegra la entrega anterior")
        # Una entrada nueva no registrada o un fichero alterado nunca se descartan.
        extra = target / "local.txt"
        extra.write_bytes(b"local")
        check(rejected(lambda: pkg.build_package(target)) and extra.read_bytes() == b"local",
              "Se rechaza sobrescribir archivos ajenos al manifiesto")
        extra.unlink()
        check(rejected(lambda: pkg.check_package(target, match_build=True)),
              "Se detecta un ejecutable obsoleto aunque su manifiesto sea válido")
        rename = Path.rename

        def fail_publish(path, dst):
            if path.name == "pending":
                raise PermissionError("simulated")
            return rename(path, dst)

        with patch.object(Path, "rename", fail_publish):
            check(rejected(lambda: pkg.build_package(target), PermissionError)
                  and pkg.inventory(target)[0] == baseline,
                  "Un fallo al publicar restaura la entrega anterior")
        pkg.build_package(target)
        pkg.check_package(target, match_build=True)
        check((target / "lab_cli.exe").read_bytes() == b"fixture-2"
              and set(target.parent.iterdir()) == {target},
              "Actualización por SHA sin restos de preparación")
        (target / "lab_cli.exe").write_bytes(b"modified")
        check(rejected(lambda: pkg.check_package(target)), "Se detecta un archivo manipulado")
        (build / "assets" / "Recursos Drive TEC").mkdir()
        check(rejected(lambda: pkg.build_package(target))
              and set(target.parent.iterdir()) == {target},
              "Se excluye Recursos Drive TEC también en subcarpetas")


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
        check_portable_publish(tmp, check)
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

        # 4. CH2 del generador no puede cablearse a un punto ficticio de la escena.
        assets = EXE.parent / "assets"
        dual_dir = tmp / "hantek_assets"
        dual_dir.mkdir()
        shutil.copyfile(assets / "lab_scene.glb", dual_dir / "lab_scene.glb")
        shutil.copytree(assets / "controls", dual_dir / "controls")
        source = (assets / "scene_manifest.json").read_bytes()
        for case, coords in (("ausente", None), ("mal formado", [0.0, 0.0])):
            manifest = json.loads(source)
            if coords is None:
                del manifest["terminals"]["HAN_OUT2"]
            else:
                manifest["terminals"]["HAN_OUT2"] = coords
            (dual_dir / "scene_manifest.json").write_text(json.dumps(manifest), encoding="utf-8")
            cp_ch2 = subprocess.run([str(EXE), "--assets", str(dual_dir), "--clean", "--shot",
                                     str(tmp / "unexpected_ch2.png")],
                                    cwd=foreign_cwd, capture_output=True, timeout=40)
            check(cp_ch2.returncode == 3 and b"ASSET_VALIDATION_ERROR" in cp_ch2.stderr
                  and b"HAN_OUT2" in cp_ch2.stderr,
                  f"Se rechaza HAN_OUT2 {case} antes de abrir la escena (exit={cp_ch2.returncode})")

    return 1 if fails else 0


if __name__ == "__main__":
    raise SystemExit(main())
