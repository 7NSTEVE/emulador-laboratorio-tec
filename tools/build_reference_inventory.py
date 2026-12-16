#!/usr/bin/env python3
"""Inventario trazable de Equipos.zip -> references/inventory.json + miniaturas.

Clasificación por instrumento según las referencias identificadas en la
conversación original (Conversacion-emulador-laboratorio-TEC.pdf):
  GDS-1202B: IMG_0068,0069,0070,0073-0076,0082-0089,0094
  GDM-8341:  IMG_0164,0166,0169
  Hantek HDG3000B (serie): IMG_0071,0093
  Protoboard: IMG_0072,0077,0090,0091,0092,0165
Uso: python tools/build_reference_inventory.py [ruta/al/Equipos.zip]
"""
import hashlib, json, os, re, shutil, subprocess, sys, tempfile, zipfile
from pathlib import Path

_rclone = Path.home() / "AppData" / "Local" / "Microsoft" / "WinGet" / "Packages" / "Gyan.FFmpeg_Microsoft.Winget.Source_8wekyb3d8bbwe" / "ffmpeg-8.1.2-full_build" / "bin" / "ffmpeg.exe"
FFMPEG = os.environ.get("FFMPEG_BIN") or (str(_rclone) if _rclone.exists() else shutil.which("ffmpeg"))

ROOT = Path(__file__).resolve().parent.parent
ZIP_PATH = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(r"D:\Descargas\Equipos.zip")
OUT = ROOT / "references"
THUMBS = OUT / "thumbs"

MAP = {}
for n in ["0068","0069","0070","0073","0074","0075","0076","0082","0083","0084","0085","0086","0087","0088","0089","0094"]:
    MAP[n] = "GW Instek GDS-1202B (osciloscopio)"
for n in ["0164","0166","0169"]:
    MAP[n] = "GW Instek GDM-8341 (multimetro de banco)"
for n in ["0071","0093"]:
    MAP[n] = "Hantek HDG3000B serie (generador de funciones)"
for n in ["0072","0077","0090","0091","0092","0165"]:
    MAP[n] = "Protoboard de laboratorio (base verde)"

def classify(name):
    m = re.search(r"IMG_(\d+)", name)
    if not m: return "otros"
    return MAP.get(m.group(1)[-4:], "otros/mesa o componentes")

def _ffprobe_best(src: Path):
    probe = str(Path(FFMPEG).with_name("ffprobe.exe"))
    if not Path(probe).exists(): probe = shutil.which("ffprobe") or "ffprobe"
    try:
        out = subprocess.run([probe, "-v", "error", "-show_streams", "-of", "json", str(src)],
                             capture_output=True, text=True, timeout=120).stdout
        streams = [s for s in json.loads(out).get("streams", []) if s.get("codec_type") == "video"]
        if streams:
            return max(streams, key=lambda s: s.get("width", 0) * s.get("height", 0))["index"]
    except Exception:
        pass
    return None

def thumb(src: Path, dst: Path, is_video: bool):
    dst.parent.mkdir(parents=True, exist_ok=True)
    if src.suffix.upper() == ".HEIC":  # HEIC: libheif vía pillow-heif (ffmpeg no ensambla los tiles)
        try:
            import pillow_heif
            from PIL import Image, ImageOps
            pillow_heif.register_heif_opener()
            im = ImageOps.exif_transpose(Image.open(src))
            im.thumbnail((480, 480)); im.convert("RGB").save(str(dst), "JPEG", quality=80)
            if dst.exists() and dst.stat().st_size > 1000: return True
        except Exception:
            pass
    idx = None if is_video else _ffprobe_best(src)
    cmd = [FFMPEG, "-y", "-v", "error"]
    if is_video: cmd += ["-ss", "1"]
    cmd += ["-i", str(src)]
    if idx is not None: cmd += ["-map", f"0:{idx}"]
    cmd += ["-frames:v", "1", "-vf", "scale=480:-1", str(dst)]
    r = subprocess.run(cmd, capture_output=True, timeout=300)
    if r.returncode == 0 and dst.exists(): return True
    try:  # respaldo para DNG: miniatura embebida vía PIL
        from PIL import Image
        im = Image.open(src); im.thumbnail((480, 480)); im.convert("RGB").save(str(dst), "JPEG", quality=80)
        return dst.exists()
    except Exception:
        return False

def main():
    assert ZIP_PATH.exists(), f"No existe {ZIP_PATH}"
    OUT.mkdir(parents=True, exist_ok=True); THUMBS.mkdir(parents=True, exist_ok=True)
    zh = hashlib.sha256(ZIP_PATH.read_bytes()).hexdigest()
    entries = []
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        with zipfile.ZipFile(ZIP_PATH) as z:
            names = [n for n in z.namelist() if not n.startswith("__MACOSX") and not n.endswith("/")]
            # mejor fuente por foto: JPG > HEIC > DNG ; videos aparte
            base_src = {}
            for n in names:
                b = re.sub(r"\.[^.]+$", "", Path(n).name)
                ext = Path(n).suffix.upper()
                rank = {".JPG": 0, ".HEIC": 1, ".DNG": 2}.get(ext)
                if rank is not None and (b not in base_src or rank < base_src[b][0]):
                    base_src[b] = (rank, n)
            thumb_done = {}
            for n in sorted(names):
                data = z.read(n)
                sha = hashlib.sha256(data).hexdigest()
                ext = Path(n).suffix.upper()
                is_video = ext == ".MOV"
                base = re.sub(r"\.[^.]+$", "", Path(n).name)
                thumb_rel = None
                kind = "video" if is_video else "foto"
                key = base + ("_mov" if is_video else "")
                if key not in thumb_done:
                    src = tmp / (key + ext.lower())
                    src.write_bytes(data)
                    dst = THUMBS / (key + ".jpg")
                    ok = thumb(src, dst, is_video)
                    thumb_done[key] = (f"references/thumbs/{key}.jpg" if ok else None)
                    src.unlink(missing_ok=True)
                thumb_rel = thumb_done[key]
                entries.append({
                    "file": n, "bytes": len(data), "sha256": sha, "kind": kind,
                    "instrument": classify(n), "thumb": thumb_rel,
                })
    inv = {
        "source_zip": str(ZIP_PATH), "source_zip_bytes": ZIP_PATH.stat().st_size,
        "source_zip_sha256": zh, "file_count": len(entries),
        "note": "Originales preservados en el ZIP del usuario; aqui solo miniaturas e hashes.",
        "entries": entries,
    }
    (OUT / "inventory.json").write_text(json.dumps(inv, indent=2, ensure_ascii=False), encoding="utf-8")
    from collections import Counter
    print("ZIP sha256:", zh)
    print("archivos:", len(entries), Counter(e["instrument"] for e in entries))
    print("miniaturas:", sum(1 for e in entries if e["thumb"]))

if __name__ == "__main__":
    main()
