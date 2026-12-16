#!/usr/bin/env python3
"""Compila sketches Arduino (.ino) reales a Intel .hex usando arduino-cli (arduino:avr:uno)
sin modificar nunca los archivos originales de Recursos Drive TEC (copia en carpeta temporal)."""
from __future__ import annotations

import argparse
import hashlib
import json
import os
import shutil
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
DEFAULT_OUT = ROOT / "build" / "tec_sketches_hex"


def find_arduino_cli() -> tuple[Path | None, Path | None]:
    candidates = [
        Path(os.environ.get("ARDUINO_CLI", "")) if os.environ.get("ARDUINO_CLI") else None,
        Path(r"D:\DevTools\arduino-cli\arduino-cli.exe"),
    ]
    which = shutil.which("arduino-cli")
    if which:
        candidates.append(Path(which))
    for c in candidates:
        if c and c.is_file():
            cfg = c.parent / "arduino-cli.yaml"
            return c, (cfg if cfg.is_file() else None)
    return None, None


def find_drive_copy_root() -> Path | None:
    env_dir = os.environ.get("LAB_TEC_RESOURCES_DIR")
    candidates = []
    if env_dir:
        candidates.append(Path(env_dir))
    candidates.append(ROOT / "Recursos Drive TEC")
    for base in candidates:
        if not base.is_dir():
            continue
        sub = base / "Tec San Carlos (copia parcial)"
        return sub if sub.is_dir() else base
    return None


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(65536), b""):
            h.update(chunk)
    return h.hexdigest()


def compile_sketch(cli: Path, cfg: Path | None, sketch_ino: Path, out_dir: Path, fqbn: str = "arduino:avr:uno") -> dict:
    stem = sketch_ino.stem
    src_sha = sha256_file(sketch_ino)
    out_dir.mkdir(parents=True, exist_ok=True)

    with tempfile.TemporaryDirectory(prefix="tec_ino_build_") as td:
        tmp_sketch_dir = Path(td) / stem
        tmp_sketch_dir.mkdir(parents=True, exist_ok=True)
        # Copy .ino (and any sibling headers if present) without touching the source directory
        shutil.copy2(sketch_ino, tmp_sketch_dir / f"{stem}.ino")
        for sib in sketch_ino.parent.iterdir():
            if sib.is_file() and sib.suffix.lower() in (".h", ".hpp", ".c", ".cpp") and sib != sketch_ino:
                shutil.copy2(sib, tmp_sketch_dir / sib.name)

        tmp_out = Path(td) / "out"
        cmd = [str(cli)]
        if cfg:
            cmd += ["--config-file", str(cfg)]
        cmd += ["compile", "--fqbn", fqbn, "--output-dir", str(tmp_out), str(tmp_sketch_dir)]

        cp = subprocess.run(cmd, capture_output=True, text=True, timeout=120)
        hex_candidates = sorted(tmp_out.glob("*.ino.hex")) if tmp_out.is_dir() else []
        hex_candidates = [p for p in hex_candidates if "with_bootloader" not in p.name]
        if cp.returncode == 0 and hex_candidates:
            dst_hex = out_dir / f"{stem}.hex"
            shutil.copy2(hex_candidates[0], dst_hex)
            return {
                "sketch": sketch_ino.name,
                "source_sha256": src_sha,
                "ok": True,
                "fqbn": fqbn,
                "hex_path": str(dst_hex),
                "hex_bytes": dst_hex.stat().st_size,
                "hex_sha256": sha256_file(dst_hex),
                "stdout": cp.stdout.strip(),
                "stderr": cp.stderr.strip(),
            }
        return {
            "sketch": sketch_ino.name,
            "source_sha256": src_sha,
            "ok": False,
            "fqbn": fqbn,
            "exit_code": cp.returncode,
            "stdout": cp.stdout.strip(),
            "stderr": cp.stderr.strip(),
        }


def compilation_summary(results: list[dict], *, require_all: bool = False) -> dict:
    """'any' preserves the legacy exit code. Neither policy accepts an empty batch."""
    total = len(results)
    if any(type(r.get("ok")) is not bool for r in results):
        raise ValueError("Cada resultado de compilación debe tener un estado ok booleano.")
    compiled = sum(r["ok"] for r in results)
    complete = total > 0 and compiled == total
    return {
        "ok": complete if require_all else compiled > 0,
        "success_policy": "all" if require_all else "any",
        "all_compiled": complete,
        "partial": 0 < compiled < total,
        "total": total,
        "compiled": compiled,
        "failed": total - compiled,
    }


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description="Compila sketches Arduino TEC a Intel .hex (solo lectura del Drive).")
    ap.add_argument("--sketch", type=Path, help="Ruta a un archivo .ino específico para compilar.")
    ap.add_argument("--out-dir", type=Path, default=DEFAULT_OUT, help="Directorio de salida para .hex y manifest.")
    ap.add_argument("--fqbn", default="arduino:avr:uno", help="Placa destino (por defecto arduino:avr:uno).")
    ap.add_argument("--require-all", action="store_true",
                    help="Exige que compile todo el lote no vacío. Por defecto basta un sketch válido.")
    args = ap.parse_args(argv)

    cli, cfg = find_arduino_cli()
    if not cli:
        print(json.dumps({"ok": False, "skipped": True, "reason": "arduino-cli no instalado"}))
        return 77

    sketches: list[Path] = []
    if args.sketch:
        if not args.sketch.is_file():
            print(json.dumps({"ok": False, "error": f"Sketch no encontrado: {args.sketch}"}))
            return 2
        sketches = [args.sketch]
    else:
        drive = find_drive_copy_root()
        if not drive:
            print(json.dumps({"ok": False, "skipped": True, "reason": "Recursos Drive TEC no disponible"}))
            return 77
        sketches = sorted(drive.rglob("*.ino"))

    results = [compile_sketch(cli, cfg, s, args.out_dir, args.fqbn) for s in sketches]
    report = {
        **compilation_summary(results, require_all=args.require_all),
        "arduino_cli": str(cli),
        "fqbn": args.fqbn,
        "results": results,
    }
    args.out_dir.mkdir(parents=True, exist_ok=True)
    (args.out_dir / "compile_manifest.json").write_text(json.dumps(report, indent=2), encoding="utf-8")
    print(json.dumps(report, indent=2))
    return 0 if report["ok"] else 1


if __name__ == "__main__":
    raise SystemExit(main())
