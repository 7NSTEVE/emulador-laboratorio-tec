#!/usr/bin/env python3
"""Transcripcion ASR acotada del material audiovisual del corpus TEC.

Decodifica el audio con PyAV (FFmpeg embebido, no depende del ffmpeg del PATH),
transcribe con Whisper de transformers y cuenta los terminos del lexico BOM.
Las transcripciones completas quedan fuera del repositorio (material de curso
con derechos); en evidencias solo se guarda el resumen con conteos.

Uso (desde la raiz del repositorio):
  D:\\DevTools\\Python311\\python.exe tools/bom_tec/transcribir_asr.py --archivo ina.mp3 --minutos-max 5
  ... --modelo openai/whisper-base --todo --orden tamano
"""
from __future__ import annotations

import argparse
import json
import time
from pathlib import Path

import av
import numpy as np

RAIZ_REPO = Path(__file__).resolve().parents[2]
CORPUS = RAIZ_REPO / "Recursos Drive TEC" / "Tec San Carlos (copia parcial)"
EVIDENCIA = RAIZ_REPO / "evidencias" / "bom_tec"
SALIDA_DEFECTO = Path(r"D:\Temp\opencode\asr")
FRECUENCIA = 16_000


def decodificar(path: Path, max_segundos: float) -> np.ndarray:
    """Audio mono a 16 kHz como float32."""
    with av.open(str(path), mode="r") as contenedor:
        flujo = next((s for s in contenedor.streams if s.type == "audio"), None)
        if flujo is None:
            raise ValueError(f"sin pista de audio: {path.name}")
        remuestreador = av.AudioResampler(format="flt", layout="mono", rate=FRECUENCIA)
        trozos: list[np.ndarray] = []
        total = 0
        for cuadro in contenedor.decode(flujo):
            for salida in remuestreador.resample(cuadro):
                datos = salida.to_ndarray().reshape(-1).astype(np.float32)
                trozos.append(datos)
                total += datos.size
                if total >= max_segundos * FRECUENCIA:
                    return np.concatenate(trozos)[: int(max_segundos * FRECUENCIA)]
        for salida in remuestreador.resample(None):
            datos = salida.to_ndarray().reshape(-1).astype(np.float32)
            trozos.append(datos)
        return np.concatenate(trozos) if trozos else np.zeros(0, dtype=np.float32)


def duracion(path: Path) -> float:
    with av.open(str(path), mode="r") as c:
        return float(c.duration or 0) / av.time_base


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--archivo", default="", help="nombre o fragmento del archivo de audio/video")
    ap.add_argument("--extension", default="", help="filtrar por extension, por ejemplo .mp3")
    ap.add_argument("--todo", action="store_true", help="todos los audios y videos")
    ap.add_argument("--orden", choices=["ruta", "tamano"], default="tamano")
    ap.add_argument("--minutos-max", type=float, default=5.0, help="minutos de audio a transcribir por archivo (0 = todo)")
    ap.add_argument("--modelo", default="openai/whisper-tiny")
    ap.add_argument("--salida", type=Path, default=SALIDA_DEFECTO)
    ap.add_argument("--idioma", default="spanish")
    ap.add_argument("--limite", type=int, default=0, help="maximo de archivos")
    args = ap.parse_args()

    medios = [p for p in CORPUS.rglob("*") if p.suffix.lower() in (".mp4", ".mp3")]
    if args.extension:
        medios = [p for p in medios if p.suffix.lower() == args.extension.lower()]
    if args.archivo:
        medios = [p for p in medios if args.archivo.lower() in p.name.lower()]
    elif not args.todo:
        ap.error("indique --archivo o --todo")
    medios.sort(key=(lambda p: p.stat().st_size) if args.orden == "tamano" else (lambda p: str(p)))
    if args.limite:
        medios = medios[: args.limite]
    if not medios:
        print("sin archivos que coincidan")
        return 1

    import torch  # import perezoso: tarda decenas de segundos en este equipo
    from transformers import pipeline

    hilos = max(1, (torch.get_num_threads() or 1))
    print(f"modelo={args.modelo} torch={torch.__version__} cuda={torch.cuda.is_available()} hilos={hilos}", flush=True)
    asr = pipeline("automatic-speech-recognition", model=args.modelo, device=-1,
                   chunk_length_s=30, stride_length_s=5)

    from extraer_bom import Lexico, LEXICO  # mismo lexico que el minero
    lexico = Lexico(LEXICO)
    args.salida.mkdir(parents=True, exist_ok=True)
    resumen = []
    for i, medio in enumerate(medios, 1):
        t0 = time.time()
        dur = duracion(medio)
        max_seg = (args.minutos_max * 60) if args.minutos_max else dur
        max_seg = min(max_seg, dur)
        print(f"[{i}/{len(medios)}] {medio.name}  dur={dur/60:.2f} min  a transcribir={max_seg/60:.2f} min", flush=True)
        try:
            audio = decodificar(medio, max_seg)
            r = asr({"array": audio, "sampling_rate": FRECUENCIA},
                    generate_kwargs={"language": args.idioma, "condition_on_prev_tokens": False})
            texto = (r.get("text") or "").strip()
            destino = args.salida / (medio.stem + "_" + medio.suffix.lstrip(".") + ".txt")
            destino.write_text(texto, encoding="utf-8")
            terminos = lexico.analizar(texto, crudo=texto)
            registro = {
                "archivo": medio.name,
                "transcripcion": destino.name,
                "ruta": str(medio.relative_to(RAIZ_REPO)),
                "duracion_s": round(dur, 1),
                "transcrito_s": round(len(audio) / FRECUENCIA, 1),
                "caracteres": len(texto),
                "sha256_texto": __import__("hashlib").sha256(texto.encode("utf-8")).hexdigest(),
                "terminos": dict(terminos),
                "modelo": args.modelo,
                "segundos_corrida": round(time.time() - t0, 1),
                "estado": "ok",
            }
        except Exception as exc:  # noqa: BLE001
            registro = {"archivo": medio.name, "estado": "error", "error": f"{type(exc).__name__}: {exc}"}
        resumen.append(registro)
        print("   ->", json.dumps({k: registro.get(k) for k in ("estado", "caracteres", "segundos_corrida")}, ensure_ascii=False), flush=True)

    destino = EVIDENCIA / "asr_resumen.json"
    anterior = json.loads(destino.read_text(encoding="utf-8")) if destino.exists() else []
    anterior.extend(resumen)
    destino.write_text(json.dumps(anterior, ensure_ascii=False, indent=2), encoding="utf-8")
    print(f"resumen en {destino}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
