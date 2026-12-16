#!/usr/bin/env python3
"""OCR de los PDF escaneados del corpus Recursos Drive TEC.

Lee los PDF sin texto detectados por el minero, los rasteriza con PyMuPDF y les
aplica RapidOCR. Guarda el texto OCR en una cache aparte (fuera del repositorio)
y un resumen con hashes en evidencias/bom_tec. El minero recoge esa cache y la
marca como origen OCR.

Uso:
  D:\\Temp\\opencode\\ocr_env\\Scripts\\python.exe tools/bom_tec/ocr_bom.py
  ... --incluir-libros --trabajadores 6
"""
from __future__ import annotations

import argparse
import concurrent.futures
import json
import os
import time
from pathlib import Path

from extraer_bom import clave_cache_ocr, guardar_texto, huella, leer_cache

RAIZ_REPO = Path(__file__).resolve().parents[2]
CORPUS = RAIZ_REPO / "Recursos Drive TEC"
EVIDENCIA = RAIZ_REPO / "evidencias" / "bom_tec"
CACHE_OCR = Path(r"D:\Temp\opencode\tec_bom_texto_ocr")
DPI = 200


def normalizar(s: str) -> str:
    import unicodedata
    s = unicodedata.normalize("NFD", s)
    s = "".join(c for c in s if unicodedata.category(c) != "Mn")
    return s.lower()


def prioridad(ruta: str) -> int:
    r = normalizar(ruta).replace("/", "\\")
    if any(k in r for k in ("practica", "proyecto", "laboratorio", "taller")):
        return 0
    if any(k in r for k in ("examen", "quiz", "quices")):
        return 1
    if any(k in r for k in ("apunte", "material", "formulario", "tutoria", "presentacion", "resumen", "clase")):
        return 2
    if "\\01 libros\\" in r or "\\02 solucionarios\\" in r:
        return 4
    return 3


def _fuente(corpus, relative):
    path = (corpus / relative).resolve()
    if not path.is_relative_to(corpus.resolve()) or path.suffix.lower() != ".pdf":
        raise ValueError("Ruta OCR fuera del corpus o archivo no PDF")
    return path


_MOTOR = None


def _init_motor():
    global _MOTOR
    from rapidocr_onnxruntime import RapidOCR
    _MOTOR = RapidOCR()


def ocr_pdf(tarea: dict) -> dict:
    import fitz
    import numpy as np

    ruta_rel = tarea["ruta"]
    ruta = _fuente(tarea["corpus"], ruta_rel)
    max_paginas = tarea["max_paginas"]
    digest = tarea["sha256"]
    registro = {"ruta": ruta_rel, "sha256": digest, "paginas": 0, "paginas_ocr": 0, "caracteres": 0, "estado": "ok", "error": ""}
    try:
        with fitz.open(ruta) as doc:
            total = doc.page_count
            n = total if max_paginas <= 0 else min(total, max_paginas)
            partes: list[str] = []
            for i in range(n):
                pix = doc.load_page(i).get_pixmap(dpi=DPI)
                img = np.frombuffer(pix.samples, dtype=np.uint8).reshape(pix.height, pix.width, pix.n)
                if pix.n == 4:
                    img = img[:, :, :3]
                if pix.n >= 3:
                    img = img[:, :, ::-1]  # RGB -> BGR
                resultado, _ = _MOTOR(img)
                if resultado:
                    partes.append("\n".join(t[1] for t in resultado if t and len(t) > 1))
            texto = "\n".join(partes)
            if huella(ruta) != digest:
                raise ValueError("El PDF cambió durante el OCR")
            salida = clave_cache_ocr(digest, tarea["cache"], n if n < total else 0)
            guardar_texto(salida, texto)
            registro.update(paginas=total, paginas_ocr=n, caracteres=len(texto))
            if n < total:
                registro["estado"] = "parcial"
    except Exception as exc:  # noqa: BLE001
        registro["estado"] = "error"
        registro["error"] = f"{type(exc).__name__}: {exc}"
    return registro


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--incluir-libros", action="store_true", help="tambien los libros y solucionarios escaneados")
    ap.add_argument("--max-paginas", type=int, default=0, help="limite de paginas por documento (0 = todas)")
    ap.add_argument("--trabajadores", type=int, default=max(2, min(6, (os.cpu_count() or 4) // 2)))
    ap.add_argument("--limite", type=int, default=0, help="solo N documentos (pruebas)")
    ap.add_argument("--corpus", type=Path, default=CORPUS)
    ap.add_argument("--salida", type=Path, default=EVIDENCIA)
    ap.add_argument("--cache-ocr", type=Path, default=CACHE_OCR)
    args = ap.parse_args()
    corpus, evidencia, cache = args.corpus.resolve(), args.salida.resolve(), args.cache_ocr.resolve()
    if args.max_paginas < 0 or args.limite < 0 or args.trabajadores < 1:
        ap.error("Límites inválidos")
    if any(p.is_relative_to(corpus) for p in (evidencia, cache)):
        ap.error("Salida y caché deben quedar fuera del corpus")
    entrada = evidencia / "coincidencias_archivo.jsonl"
    registros = [json.loads(l) for l in entrada.read_text(encoding="utf-8-sig").splitlines() if l.strip()]
    pendientes = [r["ruta"] for r in registros if r.get("estado") == "sin_texto" and r.get("tipo") == ".pdf"]
    tareas = []
    for ruta in sorted(pendientes, key=lambda r: (prioridad(r), r)):
        if not args.incluir_libros and prioridad(ruta) == 4:
            continue
        digest = huella(_fuente(corpus, ruta))
        if leer_cache(clave_cache_ocr(digest, cache)) is not None:
            continue
        if args.max_paginas and leer_cache(clave_cache_ocr(digest, cache, args.max_paginas)) is not None:
            continue
        tareas.append({"ruta": ruta, "sha256": digest, "corpus": corpus, "cache": cache,
                       "max_paginas": args.max_paginas})
        if args.limite and len(tareas) == args.limite:
            break

    print(f"{len(tareas)} documentos por OCR ({args.trabajadores} trabajadores)", flush=True)
    inicio = time.time()
    resultados = []
    with concurrent.futures.ProcessPoolExecutor(max_workers=args.trabajadores, initializer=_init_motor) as pool:
        futuros = [pool.submit(ocr_pdf, t) for t in tareas]
        for i, fut in enumerate(concurrent.futures.as_completed(futuros), 1):
            try:
                reg = fut.result()
            except Exception as exc:  # noqa: BLE001
                reg = {"ruta": "?", "estado": "error", "error": str(exc)}
            resultados.append(reg)
            if i % 5 == 0 or i == len(tareas):
                print(f"{i}/{len(tareas)} ({time.time()-inicio:.0f} s) {reg.get('ruta','')[:90]}", flush=True)

    evidencia.mkdir(parents=True, exist_ok=True)
    with (evidencia / "ocr_resultado.jsonl").open("a", encoding="utf-8") as fh:
        for reg in resultados:
            fh.write(json.dumps(reg, ensure_ascii=False) + "\n")
    resumen = {
        "documentos": len(resultados),
        "paginas_ocr": sum(r.get("paginas_ocr", 0) for r in resultados),
        "paginas_totales": sum(r.get("paginas", 0) for r in resultados),
        "caracteres": sum(r.get("caracteres", 0) for r in resultados),
        "errores": [r for r in resultados if r.get("estado") == "error"],
        "segundos": round(time.time() - inicio, 1),
    }
    (evidencia / "ocr_resumen.json").write_text(json.dumps(resumen, ensure_ascii=False, indent=2), encoding="utf-8")
    print(json.dumps({k: v for k, v in resumen.items() if k != "errores"}, ensure_ascii=False, indent=2))


if __name__ == "__main__":
    main()
