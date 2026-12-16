#!/usr/bin/env python3
"""Extrae la lista de partes de los .ms14 del corpus con el importador nativo.

Usa `lab_cli.exe --import-file`, que imprime el JSON del importador MS14 con
las partes mapeadas y no soportadas de cada circuito. Deja la evidencia en
evidencias/bom_tec y no modifica los archivos originales.

Uso (desde la raiz del repositorio):
  D:\\DevTools\\Python311\\python.exe tools/bom_tec/extraer_ms14.py
"""
from __future__ import annotations

import csv
import json
import subprocess
import sys
from collections import Counter
from pathlib import Path

RAIZ_REPO = Path(__file__).resolve().parents[2]
CORPUS = RAIZ_REPO / "Recursos Drive TEC" / "Tec San Carlos (copia parcial)"
LAB_CLI = RAIZ_REPO / "build" / "lab_cli.exe"
SALIDA = RAIZ_REPO / "evidencias" / "bom_tec"


def main() -> int:
    if not LAB_CLI.is_file():
        print(f"falta {LAB_CLI}; compile el objetivo lab_cli", file=sys.stderr)
        return 2
    archivos = sorted(CORPUS.rglob("*.ms14"))
    SALIDA.mkdir(parents=True, exist_ok=True)
    registros = []
    for i, archivo in enumerate(archivos, 1):
        try:
            proc = subprocess.run(
                [str(LAB_CLI), "--import-file", str(archivo)],
                capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=180,
            )
            datos = json.loads(proc.stdout) if proc.stdout.strip() else {"ok": False, "error": f"rc={proc.returncode}"}
        except Exception as exc:  # noqa: BLE001
            datos = {"ok": False, "error": f"{type(exc).__name__}: {exc}"}
        registro = {
            "ruta": str(archivo.relative_to(RAIZ_REPO)),
            "ok": datos.get("ok", False),
            "error": datos.get("error", ""),
            "sha256": datos.get("sha256", ""),
            "xmlBytes": datos.get("xmlBytes", 0),
            "componentCount": datos.get("componentCount", 0),
            "pinCount": datos.get("pinCount", 0),
            "nodeCount": datos.get("nodeCount", 0),
            "gateCount": datos.get("gateCount", 0),
            "benchParts": datos.get("benchParts", 0),
            "mapeadas": [
                {"ref": c.get("ref"), "part": c.get("part"), "mapping": c.get("mapping"), "valueSI": c.get("valueSI")}
                for c in datos.get("mapped", [])
            ],
            "no_soportadas": [
                {"ref": c.get("ref"), "part": c.get("part"), "mapping": c.get("mapping")}
                for c in datos.get("unsupported", [])
            ],
            "warnings": datos.get("warnings", []),
        }
        registros.append(registro)
        print(f'{i:2d}/{len(archivos)} ok={registro["ok"]} partes={registro["componentCount"]:3d} '
              f'mapeadas={len(registro["mapeadas"]):3d} sin_soporte={len(registro["no_soportadas"]):2d} {archivo.name}', flush=True)

    with (SALIDA / "ms14_componentes.jsonl").open("w", encoding="utf-8") as fh:
        for r in registros:
            fh.write(json.dumps(r, ensure_ascii=False) + "\n")

    with (SALIDA / "ms14_resumen.csv").open("w", encoding="utf-8-sig", newline="") as fh:
        w = csv.writer(fh)
        w.writerow(["ruta", "ok", "componentes", "mapeadas", "no_soportadas", "benchParts", "gateCount", "xmlBytes", "error"])
        for r in registros:
            w.writerow([r["ruta"], r["ok"], r["componentCount"], len(r["mapeadas"]), len(r["no_soportadas"]),
                        r["benchParts"], r["gateCount"], r["xmlBytes"], r["error"]])

    partes = Counter()
    por_archivo = Counter()
    for r in registros:
        vistas = set()
        for c in r["mapeadas"]:
            nombre = c["part"] or (c["mapping"] or "").split(":")[-1].strip() or "(sin nombre)"
            partes[nombre] += 1
            vistas.add(nombre)
        for n in vistas:
            por_archivo[n] += 1

    resumen = {
        "archivos": len(registros),
        "ok": sum(1 for r in registros if r["ok"]),
        "componentes_totales": sum(r["componentCount"] for r in registros),
        "mapeadas": sum(len(r["mapeadas"]) for r in registros),
        "no_soportadas": sum(len(r["no_soportadas"]) for r in registros),
        "partes_distintas": len(partes),
        "top_partes": [{"parte": p, "usos": n, "archivos": por_archivo[p]} for p, n in partes.most_common(60)],
    }
    (SALIDA / "ms14_resumen.json").write_text(json.dumps(resumen, ensure_ascii=False, indent=2), encoding="utf-8")
    print(json.dumps({k: v for k, v in resumen.items() if k != "top_partes"}, ensure_ascii=False, indent=2))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
