#!/usr/bin/env python3
"""Mineria del corpus Recursos Drive TEC para armar la lista de materiales (BOM).

Extrae texto de PDF, DOCX, PPTX, TXT, MD, codigo, HDL, modelos de simulacion,
listados de contenedores y cadenas de binarios; luego cuenta componentes,
equipos, herramientas y numeros de parte contra un lexico versionado.

Uso (desde la raiz del repositorio):
  D:\\DevTools\\Python311\\python.exe tools/bom_tec/extraer_bom.py minar
  D:\\DevTools\\Python311\\python.exe tools/bom_tec/extraer_bom.py agregar

La cache de texto queda fuera del repositorio, en D:\\Temp\\opencode\\tec_bom_texto.
Las evidencias (JSONL y CSV) se escriben en evidencias/bom_tec.
"""
from __future__ import annotations

import argparse
import concurrent.futures
import csv
from contextlib import contextmanager
import gzip
import hashlib
import json
import os
import re
import subprocess
import sys
import time
import tempfile
import zlib
import unicodedata
import zipfile
from collections import Counter, defaultdict
from pathlib import Path

RAIZ_REPO = Path(__file__).resolve().parents[2]
CORPUS = RAIZ_REPO / "Recursos Drive TEC"
ARBOL = CORPUS / "Tec San Carlos (copia parcial)"
CACHE = Path(r"D:\Temp\opencode\tec_bom_texto")
CACHE_OCR = Path(r"D:\Temp\opencode\tec_bom_texto_ocr")
SALIDA = RAIZ_REPO / "evidencias" / "bom_tec"
LEXICO = Path(__file__).with_name("lexico_componentes.json")

EXT_TEXTO = {
    ".txt", ".md", ".csv", ".json", ".jsonl", ".log", ".py", ".sh", ".c", ".h",
    ".cpp", ".v", ".asm", ".m", ".ino", ".pde", ".vcd", ".properties", ".asv",
    ".gitignore",
}
EXT_ZIP_TEXTO = {".slx", ".ggb"}
EXT_BINARIO = {".ms14", ".pdsprj", ".f3d", ".jar", ".exe", ".iso", ".7z", ".zip"}
EXT_SALTAR = {".part", ".sqlite", ".lock"}

MAX_PAGINAS_PDF = 1200
MAX_CARACTERES_PDF = 12_000_000
MAX_BYTES_TEXTO = 20_000_000
MAX_ENTRADAS_ZIP_TEXTO = 400
MAX_BYTES_STRINGS = 40_000_000


# ---------------------------------------------------------------- utilidades

def normalizar(texto: str) -> str:
    """Minusculas, sin tildes ni diacriticos, con guiones y comillas simples."""
    texto = unicodedata.normalize("NFD", texto)
    texto = "".join(c for c in texto if unicodedata.category(c) != "Mn")
    texto = texto.lower()
    texto = texto.replace("\u2010", "-").replace("\u2011", "-").replace("\u2013", "-")
    texto = texto.replace("\u2014", "-").replace("\u2019", "'").replace("\u201c", '"')
    texto = texto.replace("\u201d", '"').replace("\u00ba", "o").replace("\u00aa", "a")
    return texto


def leer_texto(path: Path, limite: int = MAX_BYTES_TEXTO) -> str:
    with path.open("rb") as stream:
        datos = stream.read(limite)
    for codificacion in ("utf-8-sig", "utf-8", "cp1252", "latin-1"):
        try:
            return datos.decode(codificacion)
        except UnicodeDecodeError:
            continue
    return datos.decode("latin-1", errors="replace")


def cadenas_imprimibles(datos: bytes, minimo: int = 4) -> str:
    """Cadenas ASCII y UTF-16LE legibles de un binario."""
    ascii_re = re.compile(rb"[\x20-\x7e]{%d,}" % minimo)
    utf16_re = re.compile(rb"(?:[\x20-\x7e]\x00){%d,}" % minimo)
    partes = [m.group().decode("ascii", errors="replace") for m in ascii_re.finditer(datos)]
    for m in utf16_re.finditer(datos):
        try:
            partes.append(m.group().decode("utf-16-le", errors="replace"))
        except UnicodeDecodeError:
            pass
    return "\n".join(partes)


def leer_pdf(path: Path) -> tuple[str, int]:
    import fitz  # PyMuPDF

    partes: list[str] = []
    total = 0
    with fitz.open(path) as doc:
        paginas = min(doc.page_count, MAX_PAGINAS_PDF)
        for i in range(paginas):
            t = doc.load_page(i).get_text("text")
            if t:
                partes.append(t)
                total += len(t)
                if total >= MAX_CARACTERES_PDF:
                    break
    return "\n".join(partes), paginas


def leer_docx(path: Path) -> str:
    import docx

    d = docx.Document(str(path))
    partes = [p.text for p in d.paragraphs]
    for tabla in d.tables:
        for fila in tabla.rows:
            partes.append(" | ".join(c.text for c in fila.cells))
    return "\n".join(partes)


def leer_pptx(path: Path) -> str:
    partes = []
    presupuesto = MAX_BYTES_TEXTO
    with zipfile.ZipFile(path) as z:
        for nombre in sorted(z.namelist()):
            if re.match(r"ppt/(slides|notesSlides)/.*\.xml$", nombre):
                if z.getinfo(nombre).file_size > presupuesto:
                    raise ValueError("PPTX excede el presupuesto de texto")
                datos = z.read(nombre)
                presupuesto -= len(datos)
                xml = datos.decode("utf-8", errors="replace")
                texto = re.sub(r"<[^>]+>", " ", xml)
                texto = re.sub(r"\s+", " ", texto)
                partes.append(texto)
    return "\n".join(partes)


def leer_zip_texto(path: Path) -> str:
    partes = []
    with zipfile.ZipFile(path) as z:
        entradas = [n for n in z.namelist() if re.search(r"\.(xml|json|txt|md|v|vhd|vhdl|m|c|cpp|h|ino|pde|py)$", n, re.I)]
        presupuesto = MAX_BYTES_TEXTO
        for nombre in entradas[:MAX_ENTRADAS_ZIP_TEXTO]:
            if z.getinfo(nombre).file_size > 4_000_000:
                continue
            if z.getinfo(nombre).file_size > presupuesto:
                raise ValueError("ZIP excede el presupuesto de texto")
            datos = z.read(nombre)
            presupuesto -= len(datos)
            partes.append(datos.decode("utf-8", errors="replace"))
    return "\n".join(partes)


def listar_zip(path: Path) -> str:
    with zipfile.ZipFile(path) as z:
        return "\n".join(z.namelist())


def listar_7z(path: Path) -> str:
    ejecutable = shutil_which_7z()
    if not ejecutable:
        raise FileNotFoundError("Se requiere 7-Zip")
    salida = subprocess.run(
        [ejecutable, "l", "-ba", "-slt", str(path)],
        capture_output=True, timeout=180, check=True, stdin=subprocess.DEVNULL,
    ).stdout
    texto = salida.decode("utf-8", errors="replace")
    rutas = re.findall(r"^Path = (.+)$", texto, re.M)
    return "\n".join(rutas)


_ruta_7z: str | None = None


def shutil_which_7z() -> str | None:
    global _ruta_7z
    if _ruta_7z is None:
        for candidato in (r"C:\Program Files\7-Zip\7z.exe", "7z"):
            if candidato == "7z" or Path(candidato).exists():
                _ruta_7z = candidato
                break
    return _ruta_7z


def extraer(path: Path) -> tuple[str, str, dict]:
    """Devuelve (texto, estado, metadatos)."""
    ext = path.suffix.lower()
    meta: dict = {}
    try:
        if ext == ".pdf":
            texto, paginas = leer_pdf(path)
            meta["paginas"] = paginas
            if not texto.strip():
                return "", "sin_texto", meta
            return texto, "ok", meta
        if ext == ".docx":
            return leer_docx(path), "ok", meta
        if ext == ".pptx":
            return leer_pptx(path), "ok", meta
        if ext in EXT_TEXTO or path.name.lower() == ".gitignore":
            return leer_texto(path), "ok", meta
        if ext in EXT_ZIP_TEXTO:
            return leer_zip_texto(path), "ok", meta
        if ext in (".pdsprj", ".f3d", ".jar"):
            return listar_zip(path) + "\n" + leer_zip_texto(path), "contenedor", meta
        if ext in (".zip", ".7z", ".iso"):
            return listar_zip(path) if ext == ".zip" else listar_7z(path), "contenedor", meta
        if ext == ".ms14":
            with path.open("rb") as stream:
                datos = stream.read(MAX_BYTES_STRINGS)
            return cadenas_imprimibles(datos), "binario", meta
        if ext in EXT_SALTAR:
            return "", "saltado", meta
        return "", "sin_lectura", meta
    except Exception as exc:  # noqa: BLE001
        meta["error"] = f"{type(exc).__name__}: {exc}"
        return "", "error", meta


# ---------------------------------------------------------------- lexico

class Lexico:
    def __init__(self, ruta: Path):
        datos = json.loads(ruta.read_text(encoding="utf-8"))
        self.categorias = datos["categorias"]
        self.terminos = {t["id"]: t for t in datos["terminos"]}
        self.por_frase: dict[str, str] = {}
        self.mayusculas: list[tuple[str, re.Pattern]] = []
        frases = []
        for t in datos["terminos"]:
            for pat in t["patrones"]:
                if t.get("sensible_mayusculas") and pat == "led":
                    continue  # se maneja aparte, distingue mayusculas
                p = normalizar(pat)
                self.por_frase[p] = t["id"]
                frases.append(p)
        frases = sorted(set(frases), key=len, reverse=True)
        alternancia = "|".join(re.escape(f) for f in frases)
        self.regex = re.compile(r"(?<!\w)(?:" + alternancia + r")(?!\w)")
        self.regex_led = re.compile(r"(?<!\w)LED(?!\w)")
        # pasada tolerante a espacios perdidos por OCR: frases largas sin espacios
        self.por_frase_compacta: dict[str, str] = {}
        for p, tid in self.por_frase.items():
            compacta = re.sub(r"\s+", "", p)
            if len(compacta) >= 8:
                self.por_frase_compacta[compacta] = tid
        compactas = sorted(self.por_frase_compacta, key=len, reverse=True)
        self.regex_compacta = re.compile(
            r"(?<!\w)(?:" + "|".join(re.escape(c) for c in compactas) + r")(?!\w)"
        ) if compactas else None
        self._cache_match = {}

    def analizar(self, texto: str, crudo: str | None = None, tolerante: bool = False) -> Counter:
        conteo: Counter = Counter()
        normal = normalizar(texto)
        for m in self.regex.finditer(normal):
            frase = m.group(0)
            tid = self.por_frase.get(frase)
            if tid is None:  # puede pasar si una frase es prefijo de otra
                tid = self._resolver(frase)
            if tid:
                conteo[tid] += 1
        if crudo is not None:
            n = len(self.regex_led.findall(crudo))
            if n:
                conteo["led"] += n
        if tolerante and self.regex_compacta is not None:
            compacto = re.sub(r"\s+", "", normal)
            extra: Counter = Counter()
            for m in self.regex_compacta.finditer(compacto):
                tid = self.por_frase_compacta.get(m.group(0))
                if tid:
                    extra[tid] += 1
            for tid, n in extra.items():
                if not conteo.get(tid):
                    conteo[tid] = n
        return conteo

    def _resolver(self, frase: str) -> str | None:
        if frase in self._cache_match:
            return self._cache_match[frase]
        for p, tid in self.por_frase.items():
            if frase.startswith(p):
                self._cache_match[frase] = tid
                return tid
        return None


# ------------------------------------------------------- numeros de parte

PATRONES_PARTE: list[tuple[str, re.Pattern]] = [
    ("diodo", re.compile(r"\b1N\d{3,4}[A-Z]?\b", re.I)),
    ("transistor", re.compile(r"\b2N\d{3,4}[A-Z]?\b", re.I)),
    ("transistor", re.compile(r"\b(?:BC|BD|TIP|MJE|MPS|MJD)\d{2,4}[A-Z]?\b", re.I)),
    ("mosfet", re.compile(r"\bIRF[A-Z0-9]{3,6}\b", re.I)),
    ("mosfet", re.compile(r"\b2S[KJ]\d{3,4}[A-Z]*\b", re.I)),
    ("zener", re.compile(r"\bBZ[XY]\d{2,4}[A-Z]?\b", re.I)),
    ("integrado", re.compile(r"\b(?:LM|NE|TL|LF|UA|MC|SG|OP|LT|MAX|AD|INA|TDA|MCP|XR|ICL|DG)\d{2,4}[A-Z]?\b", re.I)),
    ("logica", re.compile(r"\b74(?:LS|HC|HCT|ALS|S|F|AC|ACT|LVC|AHC)?\d{2,3}[A-Z]?\b", re.I)),
    ("logica", re.compile(r"\b(?:SN|DM|HD|MC|TC|GD)74(?:LS|HC|HCT|ALS|S|F|AC|ACT|LVC|AHC)?\d{2,3}[A-Z]?\b", re.I)),
    ("cmos", re.compile(r"\b(?:CD|HCF|HEF)4\d{3}[A-Z]?\b", re.I)),
    ("micro", re.compile(r"\bPIC(?:10|12|16|18|24|32)[A-Z]{1,2}\d{2,4}[A-Z]*\b", re.I)),
    ("micro", re.compile(r"\bAT(?:mega|tiny|89)\d{2,4}[A-Z]*\b", re.I)),
    ("micro", re.compile(r"\bESP(?:32|8266)[A-Z0-9_-]{0,30}\b", re.I)),
    ("micro", re.compile(r"\bSTM32[A-Z0-9_]{0,30}\b", re.I)),
    ("micro", re.compile(r"\bMSP430[A-Z0-9_]{0,30}\b", re.I)),
    ("modulo", re.compile(r"\b(?:HC-SR04|HX711|MAX\d{3,5}|ADS\d{3,4}|MPU\d{4}|DS\d{3,4}|DHT\d{2}|SG90|MG996R|L298N?|L293D|ULN2003A?|28BYJ-\d+|NEMA\d+|PCF8574|HD44780|SG3525|TL494|UC3842|IR2110|LM3914)\b", re.I)),
]


# Una sola pasada: LM3914, TL494, SG3525 y MAX coinciden en más de una familia.
_PARTE = re.compile("|".join(rx.pattern for _, rx in PATRONES_PARTE), re.I)


def numeros_parte(texto: str) -> Counter:
    c: Counter = Counter()
    for m in _PARTE.finditer(texto):
        pn = m.group(0).upper().rstrip("-")
        if pn.isascii():
            c[pn] += 1
    return c


# ---------------------------------------------------------------- proceso

@contextmanager
def escritura_atomica(destino: Path):
    """Publicar el resultado solo tras cerrar con éxito el archivo temporal."""
    destino.parent.mkdir(parents=True, exist_ok=True)
    tmp = tempfile.NamedTemporaryFile(dir=destino.parent, prefix=".tec-bom-", delete=False)
    try:
        with tmp:
            yield tmp
        os.replace(tmp.name, destino)
    finally:
        Path(tmp.name).unlink(missing_ok=True)


def huella(path: Path) -> str:
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def clave_cache_ocr(digest: str, directorio: Path, limite: int = 0) -> Path:
    marca = f"-p{limite}" if limite else ""
    return directorio / f"ocr2-{digest}{marca}.txt.gz"


def guardar_texto(path: Path, texto: str):
    with escritura_atomica(path) as stream:
        with gzip.GzipFile(fileobj=stream, mode="wb", compresslevel=6, mtime=0) as packed:
            packed.write(texto.encode("utf-8", errors="replace"))


def leer_cache(path: Path) -> str | None:
    try:
        with gzip.open(path, "rb") as stream:
            datos = stream.read(4 * MAX_BYTES_STRINGS + 1)
        if len(datos) <= 4 * MAX_BYTES_STRINGS:
            return datos.decode("utf-8")
    except (OSError, EOFError, UnicodeDecodeError, zlib.error):
        pass
    return None


def _texto_vigente(path, rel, registro):
    ext = path.suffix.lower()
    if (ext not in EXT_TEXTO | EXT_ZIP_TEXTO | EXT_BINARIO | {".docx", ".pptx", ".pdf"}
            and path.name.lower() != ".gitignore"):
        return extraer(path)
    inicial = path.stat()
    digest = huella(path)
    registro["sha256"] = digest
    cache = CACHE / f"v2-{digest}{ext}.txt.gz"
    texto = leer_cache(cache)
    nuevo = texto is None
    if nuevo:
        texto, estado, meta = extraer(path)
    else:
        estado, meta = "cache", {}
    actual = path.stat()
    if (inicial.st_size, inicial.st_mtime_ns) != (actual.st_size, actual.st_mtime_ns):
        raise ValueError(f"Archivo modificado durante la lectura: {rel}")
    registro["bytes"] = actual.st_size
    if nuevo and texto:
        guardar_texto(cache, texto)
    if estado != "error" and not texto.strip() and ext == ".pdf":
        # No confundir un OCR parcial o de otra versión del PDF con el texto íntegro.
        ocr = leer_cache(clave_cache_ocr(digest, CACHE_OCR))
        if ocr and ocr.strip():
            texto, estado, meta["ocr"] = ocr, "ocr", True
        else:
            estado = "sin_texto"
            anterior = hashlib.sha1(rel.encode("utf-8")).hexdigest() + ".txt.gz"
            if (CACHE_OCR / anterior).exists():
                meta["ocr_heredado_sin_huella"] = True
    return texto, estado, meta


def procesar(entrada: dict) -> dict:
    path = Path(entrada["abs"])
    rel = entrada["rel"]
    nombre = path.name
    registro = {
        "minerSchema": 2,
        "ruta": rel,
        "tipo": path.suffix.lower() or "(sin extension)",
        "bytes": entrada["bytes"],
    }
    lexico = _LEXICO
    nombre_term = lexico.analizar(nombre, crudo=nombre)
    nombre_pn = numeros_parte(nombre)
    if nombre_term:
        registro["terminos_nombre"] = dict(nombre_term)
    if nombre_pn:
        registro["numeros_parte_nombre"] = dict(nombre_pn)

    texto, estado, meta = _texto_vigente(path, rel, registro)
    registro["estado"] = estado
    registro.update(meta)
    registro["caracteres"] = len(texto)
    term = lexico.analizar(texto, crudo=texto, tolerante=(estado == "ocr"))
    pn = numeros_parte(texto)
    clave_terminos = "terminos_binario" if path.suffix.lower() == ".ms14" else "terminos"
    clave_pn = "numeros_parte_binario" if path.suffix.lower() == ".ms14" else "numeros_parte"
    if term:
        registro[clave_terminos] = dict(term)
    if pn:
        registro[clave_pn] = dict(pn)
    return registro


_LEXICO: Lexico


def _init_worker(cache, cache_ocr):
    global _LEXICO, CACHE, CACHE_OCR
    CACHE, CACHE_OCR = cache, cache_ocr
    _LEXICO = Lexico(LEXICO)


def enumerar() -> list[dict]:
    entradas: list[dict] = []
    vistos: set[str] = set()

    def agregar(path: Path, base: Path):
        rel = str(path.relative_to(base))
        if rel.casefold() in vistos:
            raise ValueError(f"Ruta repetida: {rel}")
        if not path.resolve().is_relative_to(base.resolve()):
            raise ValueError(f"Enlace fuera del corpus: {rel}")
        if path.suffix.lower() in EXT_SALTAR:
            return
        vistos.add(rel.casefold())
        entradas.append({"abs": str(path), "rel": rel, "bytes": path.stat().st_size})

    # archivos sueltos de la raiz del corpus (instaladores, ISOs, data.zip, guias)
    for p in sorted(CORPUS.iterdir()):
        if p.is_file():
            agregar(p, CORPUS)
    # arbol principal verificado
    for p in sorted(ARBOL.rglob("*")):
        if p.is_file():
            agregar(p, CORPUS)
    # _descarga-directa es una copia duplicada del arbol: no se mina de nuevo
    return entradas


def minar(trabajadores: int, limite: int = 0):
    entradas = enumerar()
    if not entradas:
        raise ValueError("Corpus vacío; no se sustituye ningún inventario")
    if limite:
        entradas = entradas[:limite]
    # Una prueba acotada nunca reemplaza el inventario ni sus resúmenes.
    nombre = "coincidencias_muestra.jsonl" if limite else "coincidencias_archivo.jsonl"
    salida = SALIDA / nombre
    inicio = time.time()
    with escritura_atomica(salida) as fh, concurrent.futures.ProcessPoolExecutor(
        max_workers=trabajadores, initializer=_init_worker, initargs=(CACHE, CACHE_OCR)
    ) as pool:
        # map conserva el orden y propaga los fallos de proceso en vez de perder filas.
        for hechos, registro in enumerate(pool.map(procesar, entradas), 1):
            fh.write((json.dumps(registro, ensure_ascii=False) + "\n").encode("utf-8"))
            if hechos % 100 == 0:
                print(f"{hechos}/{len(entradas)} archivos  ({time.time()-inicio:.0f} s)", flush=True)
    print(f"Terminado: {hechos} archivos en {time.time()-inicio:.0f} s -> {salida}", flush=True)


def agregar(entrada: Path | None = None):
    # El minero y el comando distribuible de intercambio usan la misma regla de unión.
    sys.path.insert(0, str(RAIZ_REPO / "tools" / "tec_v3"))
    from tec_bom import book_or_key, evidence_by_key, read_mentions

    ruta = entrada or SALIDA / "coincidencias_archivo.jsonl"
    lexico = Lexico(LEXICO)
    registros, sha = read_mentions(ruta)
    por_pn = evidence_by_key(registros, "numeros_parte", include_paths=True)
    SALIDA.mkdir(parents=True, exist_ok=True)
    por_termino: dict[str, dict] = defaultdict(lambda: {"archivos": 0, "menciones": 0, "archivos_nombre": 0, "menciones_nombre": 0, "archivos_material": 0, "menciones_material": 0, "rutas": []})
    por_termino_area: dict[str, Counter] = defaultdict(Counter)
    por_termino_area_men: dict[str, Counter] = defaultdict(Counter)
    estados = Counter()
    terminos_archivo = Counter()
    for r in registros:
        estados[r.get("estado", "?")] += 1
        partes = r["ruta"].replace("\\", "/").split("/")
        area = partes[1] if len(partes) > 1 and partes[0].startswith("Tec San Carlos") else "Raiz del corpus"
        es_libro = book_or_key(r["ruta"])
        for tid, n in (r.get("terminos") or {}).items():
            d = por_termino[tid]
            d["archivos"] += 1
            d["menciones"] += n
            terminos_archivo[tid] += 1
            por_termino_area[tid][area] += 1
            por_termino_area_men[tid][area] += n
            if not es_libro:
                d["archivos_material"] += 1
                d["menciones_material"] += n
            if len(d["rutas"]) < 6:
                d["rutas"].append(r["ruta"])
        for tid, n in (r.get("terminos_nombre") or {}).items():
            d = por_termino[tid]
            d["archivos_nombre"] += 1
            d["menciones_nombre"] += n

    with (SALIDA / "terminos_resumen.csv").open("w", encoding="utf-8-sig", newline="") as fh:
        w = csv.writer(fh)
        w.writerow(["id", "nombre", "categoria", "especificidad", "archivos", "menciones", "archivos_material", "menciones_material", "archivos_nombre", "menciones_nombre", "rutas_ejemplo"])
        for tid, d in sorted(por_termino.items(), key=lambda kv: (-kv[1]["archivos"], kv[0])):
            t = lexico.terminos.get(tid, {})
            w.writerow([tid, t.get("nombre", tid), t.get("categoria", ""), t.get("especificidad", ""),
                        d["archivos"], d["menciones"], d["archivos_material"], d["menciones_material"],
                        d["archivos_nombre"], d["menciones_nombre"], " | ".join(d["rutas"])])

    with (SALIDA / "numeros_parte.csv").open("w", encoding="utf-8-sig", newline="") as fh:
        w = csv.writer(fh)
        w.writerow(["numero_parte", "archivos", "menciones", "archivos_material", "nombres", "confianza",
                    "rutas_ejemplo", "rutas_material", "archivos_texto", "menciones_texto", "menciones_nombre"])
        for pn, d in sorted(por_pn.items(), key=lambda kv: (-kv[1]["files"],
                             -(kv[1]["bodyHits"] + kv[1]["titleHits"]), kv[0])):
            if d["titleFiles"] or d["materialFiles"] >= 2:
                confianza = "alta"
            elif d["materialFiles"] == 1:
                confianza = "media"
            elif d["files"] >= 2:
                confianza = "baja"
            else:
                confianza = "ruido_probable"
            w.writerow([pn, d["files"], d["bodyHits"] + d["titleHits"], d["materialFiles"], d["titleFiles"],
                        confianza, " | ".join(d["paths"]), " | ".join(d.get("materialPaths", [])),
                        d["bodyFiles"], d["bodyHits"], d["titleHits"]])

    with (SALIDA / "terminos_por_area.csv").open("w", encoding="utf-8-sig", newline="") as fh:
        w = csv.writer(fh)
        w.writerow(["id", "nombre", "categoria", "area", "archivos", "menciones"])
        for tid, areas in sorted(por_termino_area.items(), key=lambda kv: (-sum(kv[1].values()), kv[0])):
            t = lexico.terminos.get(tid, {})
            for area, n in areas.most_common():
                w.writerow([tid, t.get("nombre", tid), t.get("categoria", ""), area, n, por_termino_area_men[tid][area]])

    with (SALIDA / "archivos_resumen.csv").open("w", encoding="utf-8-sig", newline="") as fh:
        w = csv.writer(fh)
        w.writerow(["ruta", "tipo", "bytes", "estado", "paginas", "caracteres", "terminos_distintos", "terminos_top"])
        for r in registros:
            term = r.get("terminos") or {}
            top = " ; ".join(f"{k}={v}" for k, v in sorted(term.items(), key=lambda kv: -kv[1])[:8])
            w.writerow([r["ruta"], r["tipo"], r["bytes"], r.get("estado", ""), r.get("paginas", ""), r.get("caracteres", ""), len(term), top])

    sin_texto = [r["ruta"] for r in registros if r.get("estado") in ("sin_texto", "error", "sin_lectura")]
    (SALIDA / "sin_texto.txt").write_text("\n".join(sin_texto), encoding="utf-8")

    resumen = {
        "archivos_procesados": len(registros),
        "sha256_entrada": sha,
        "registros_heredados": sum(r.get("minerSchema") != 2 for r in registros),
        "pares_archivo_parte": sum(d["files"] for d in por_pn.values()),
        "solapamientos_nombre_texto": sum(d["bodyFiles"] + d["titleFiles"] - d["files"] for d in por_pn.values()),
        "estados": dict(estados),
        "terminos_distintos": len(por_termino),
        "numeros_parte_distintos": len(por_pn),
        "generado": time.strftime("%Y-%m-%d %H:%M:%S"),
    }
    (SALIDA / "resumen.json").write_text(json.dumps(resumen, ensure_ascii=False, indent=2), encoding="utf-8")
    print(json.dumps(resumen, ensure_ascii=False, indent=2))


def main():
    global CORPUS, ARBOL, CACHE, CACHE_OCR, SALIDA
    ap = argparse.ArgumentParser(description=__doc__)
    sub = ap.add_subparsers(dest="cmd", required=True)
    p = sub.add_parser("minar", help="extrae texto y cuenta terminos")
    p.add_argument("--trabajadores", type=int, default=max(2, min(8, (os.cpu_count() or 4) // 2)))
    p.add_argument("--limite", type=int, default=0, help="solo los primeros N archivos (pruebas)")
    p.add_argument("--corpus", type=Path, default=CORPUS)
    p.add_argument("--cache", type=Path, default=CACHE)
    p.add_argument("--cache-ocr", type=Path, default=CACHE_OCR)
    a = sub.add_parser("agregar", help="genera resúmenes CSV a partir del JSONL")
    a.add_argument("--entrada", type=Path, help="JSONL alternativo, por ejemplo una muestra")
    for parser in (p, a):
        parser.add_argument("--salida", type=Path, default=SALIDA)
    args = ap.parse_args()
    SALIDA = args.salida.resolve()
    try:
        if args.cmd == "minar":
            if args.limite < 0 or args.trabajadores < 1:
                ap.error("Se requiere al menos un trabajador y un límite no negativo")
            CORPUS, CACHE, CACHE_OCR = args.corpus.resolve(), args.cache.resolve(), args.cache_ocr.resolve()
            ARBOL = CORPUS / "Tec San Carlos (copia parcial)"
            if any(p.is_relative_to(CORPUS) for p in (SALIDA, CACHE, CACHE_OCR)):
                ap.error("Salida y cachés deben quedar fuera del corpus")
            minar(args.trabajadores, args.limite)
        else:
            agregar(args.entrada)
    except (OSError, ValueError, RuntimeError) as exc:
        ap.error(str(exc))


if __name__ == "__main__":
    main()
