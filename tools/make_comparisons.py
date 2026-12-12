#!/usr/bin/env python3
"""Genera hojas comparativas lado a lado entre fotos reales del TEC y renders Cycles 3D."""
from pathlib import Path
import os
from PIL import Image, ImageDraw, ImageFont, ImageOps

ROOT = Path(__file__).resolve().parent.parent
REFS = Path(os.environ.get("LAB_REFS_DIR", str(ROOT / "evidencias" / "referencias-fabricantes")))
EVID = ROOT / "evidencias" / "3d"

PAIRS = [
    ("ref_02_gds1202b.jpg", "frontal_close_5v.png", "comparacion-frontal-recorte.png",
     "Real TEC: GW Instek GDS-1202B (IMG_0073)", "Render 3D Cycles HIP: GDS-1202B (VPO + sonda 5V)"),
    ("ref_03_gdm8341.jpg", "dmm_close.png", "comparacion-gdm.png",
     "Real TEC: GW Instek GDM-8341 (IMG_0164)", "Render 3D Cycles HIP: GDM-8341 (VFD + plugs)"),
    ("ref_05_hantek.jpg", "hantek_close.png", "comparacion-hantek.png",
     "Real TEC: Hantek HDG3000B serie (IMG_0071)", "Render 3D Cycles HIP: Hantek HDG3000B serie"),
    ("ref_06_protoboard.jpg", "proto_close.png", "comparacion-proto.png",
     "Real TEC: Protoboard doble + 3 bornes (IMG_0090)", "Render 3D Cycles HIP: Protoboard + divisor 1M/1M"),
    (str(ROOT / "GPE-2323_01_0925.jpg"),
     "gpe_close.png", "comparacion-gpe.png",
     "Referencia EL-2110: GW Instek GPE-2323", "Render 3D Cycles HIP: GW Instek GPE-2323"),
]

def fnt(sz):
    try:
        return ImageFont.truetype("C:/Windows/Fonts/arialbd.ttf", sz)
    except Exception:
        return ImageFont.load_default()

def side_by_side(ref_name: str, ren_name: str, out_name: str, cap_l: str, cap_r: str):
    p_l = Path(ref_name) if os.path.isabs(ref_name) else (REFS / ref_name)
    p_r = EVID / ren_name
    if not p_l.exists() or not p_r.exists():
        print(f"SKIP {out_name}: falta {p_l.exists()} / {p_r.exists()}")
        return False
    il = ImageOps.exif_transpose(Image.open(p_l)).convert("RGB")
    ir = Image.open(p_r).convert("RGB")
    W, H = 960, 600
    il_f = ImageOps.contain(il, (W, H))
    ir_f = ImageOps.contain(ir, (W, H))
    canvas = Image.new("RGB", (W * 2 + 24, H + 56), (18, 20, 24))
    d = ImageDraw.Draw(canvas)
    f = fnt(24)
    canvas.paste(il_f, ((W - il_f.width) // 2, 48 + (H - il_f.height) // 2))
    canvas.paste(ir_f, (W + 24 + (W - ir_f.width) // 2, 48 + (H - ir_f.height) // 2))
    d.text((16, 12), cap_l, fill=(235, 238, 245), font=f)
    d.text((W + 40, 12), cap_r, fill=(140, 220, 255), font=f)
    out_p = EVID / out_name
    canvas.save(out_p)
    print("CMP_OK:", out_p)
    return True

def main():
    ok = 0
    for row in PAIRS:
        if side_by_side(*row):
            ok += 1
    return 0 if ok == len(PAIRS) else 1

if __name__ == "__main__":
    raise SystemExit(main())
