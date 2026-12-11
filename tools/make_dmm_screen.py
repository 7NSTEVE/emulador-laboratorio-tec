#!/usr/bin/env python3
"""Textura VFD auténtica del multímetro GW Instek GDM-8341 (1200x280) desde el motor C++.
Reproduce fielmente el display fluorescente al vacío de IMG_0164 / IMG_0166 / IMG_0169:
  - Filtro de vidrio púrpura-oscuro con matriz fantasma de segmentos apagados
  - Dígitos de 7 segmentos con brillo cian-hielo fosforescente y halo sutil
  - Lectura primaria + medición secundaria + indicadores DC/AC/AUTO/S/REL
"""
import json, sys
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont, ImageFilter

SEG_MAP = {
    '0': "abcdef", '1': "bc", '2': "abged", '3': "abgcd", '4': "fgbc",
    '5': "afgcd", '6': "afgedc", '7': "abc", '8': "abcdefg", '9': "abcdfg",
    '-': "g", ' ': "", 'O': "abcdef", 'L': "fed",
}

def draw_7seg(d, x, y, w, h, ch, on_col, off_col):
    t = max(4, int(w * 0.16))
    hw = h * 0.5
    segs = {
        'a': [(x + t, y), (x + w - t, y), (x + w - t * 1.4, y + t), (x + t * 1.4, y + t)],
        'b': [(x + w, y + t * 0.5), (x + w, y + hw - t * 0.5), (x + w - t, y + hw - t), (x + w - t, y + t * 1.3)],
        'c': [(x + w, y + hw + t * 0.5), (x + w, y + h - t * 0.5), (x + w - t, y + h - t * 1.3), (x + w - t, y + hw + t)],
        'd': [(x + t, y + h), (x + w - t, y + h), (x + w - t * 1.4, y + h - t), (x + t * 1.4, y + h - t)],
        'e': [(x, y + hw + t * 0.5), (x, y + h - t * 0.5), (x + t, y + h - t * 1.3), (x + t, y + hw + t)],
        'f': [(x, y + t * 0.5), (x, y + hw - t * 0.5), (x + t, y + hw - t), (x + t, y + t * 1.3)],
        'g': [(x + t, y + hw), (x + t * 1.4, y + hw - t * 0.55), (x + w - t * 1.4, y + hw - t * 0.55),
              (x + w - t, y + hw), (x + w - t * 1.4, y + hw + t * 0.55), (x + t * 1.4, y + hw + t * 0.55)],
    }
    active = SEG_MAP.get(ch, "")
    for k, poly in segs.items():
        d.polygon(poly, fill=on_col if k in active else off_col)

def fnt(sz, bold=True):
    p = "C:/Windows/Fonts/arialbd.ttf" if bold else "C:/Windows/Fonts/arial.ttf"
    try:
        return ImageFont.truetype(p, sz)
    except Exception:
        return ImageFont.load_default()

def render_dmm_screen(state_or_val, out: Path):
    if isinstance(state_or_val, dict):
        dm = state_or_val.get("dmm", {})
        if dm.get("connected", True):
            val_str = str(dm.get("formatted", "5.0000"))
            unit_str = str(dm.get("unit", "V"))
            mode_str = str(dm.get("mode", "DCV"))
            sub_val = str(dm.get("sub_formatted", ""))
            sub_unit = str(dm.get("sub_unit", ""))
            rng_str = str(dm.get("range", "AUTO"))
        else:
            val_str, unit_str, mode_str, sub_val, sub_unit, rng_str = "5.0000", "V", "DCV", "", "", "AUTO"
    else:
        # S46: sin secundaria en modo valor suelto (antes duplicaba "5.0000V" arriba a la derecha)
        val_str, unit_str, mode_str, sub_val, sub_unit, rng_str = str(state_or_val), "V", "DCV", "", "", "AUTO"

    W, H = 1200, 280
    img = Image.new("RGB", (W, H), (16, 8, 20))
    glow_layer = Image.new("RGB", (W, H), (0, 0, 0))
    dg = ImageDraw.Draw(glow_layer)
    d = ImageDraw.Draw(img)

    for y in range(6, H, 10):
        d.line([(0, y), (W, y)], fill=(22, 11, 26), width=1)

    off_col = (46, 22, 48)
    on_col = (182, 245, 255)
    glow_col = (68, 178, 255)

    chars = [c for c in val_str if c != '.']
    dot_after = set()
    ci = -1
    for ch in val_str:
        if ch == '.':
            dot_after.add(ci)
        else:
            ci += 1
    while len(chars) < 6:
        chars.insert(0, ' ')
        dot_after = {k + 1 for k in dot_after}
    chars = chars[-6:]

    dx0, dy0, dw, dh, step = 110, 74, 62, 134, 82
    for idx, ch in enumerate(chars):
        px = dx0 + idx * step
        draw_7seg(d, px, dy0, dw, dh, ch, on_col, off_col)
        if ch not in (' ', ''):
            draw_7seg(dg, px, dy0, dw, dh, ch, glow_col, (0, 0, 0))
        if idx in dot_after:
            r = 8
            cx, cy = px + dw + 10, dy0 + dh - 6
            d.ellipse([cx - r, cy - r, cx + r, cy + r], fill=on_col)
            dg.ellipse([cx - r, cy - r, cx + r, cy + r], fill=glow_col)

    f_unit = fnt(62, True)
    f_sub = fnt(56, True)
    f_ann = fnt(22, True)
    d.text((626, 152), unit_str, fill=on_col, font=f_unit)
    dg.text((626, 152), unit_str, fill=glow_col, font=f_unit)

    if sub_val and sub_val not in ("0.00", "0.0000", "----"):
        stxt = f"{sub_val}{sub_unit}"
        d.text((835, 62), stxt, fill=on_col, font=f_sub)
        dg.text((835, 62), stxt, fill=glow_col, font=f_sub)
    else:
        d.text((865, 62), rng_str, fill=(135, 225, 255), font=fnt(44, True))
        dg.text((865, 62), rng_str, fill=glow_col, font=fnt(44, True))

    d.text((115, 24), "DC" if "DC" in mode_str else "AC", fill=on_col, font=f_ann)
    d.text((18, 120), "REL", fill=(52, 26, 56), font=f_ann)
    d.text((18, 200), "50000", fill=(52, 26, 56), font=f_ann)
    d.text((18, 150), "0.000", fill=(52, 26, 56), font=f_ann)
    d.text((180, 24), "AC", fill=(52, 26, 56), font=f_ann)
    d.text((385, 24), "S", fill=on_col, font=f_ann)
    d.text((650, 24), "AUTO" if rng_str == "AUTO" else "MANU", fill=(130, 215, 250), font=f_ann)
    for k, lbl in enumerate(("AUTO", "MATH", "COMP", "REL", "HOLD", "SHIFT")):
        col = (130, 215, 250) if lbl in ("AUTO", "REL", "HOLD", "SHIFT") else (52, 26, 56)
        d.text((640 + k * 92, 232), lbl, fill=col, font=fnt(18, True))
    d.text((640, 200), "RANGE AUTO", fill=(52, 26, 56), font=fnt(18, True))
    d.text((1050, 24), "USB", fill=(130, 215, 250), font=f_ann)
    # S46: filas fantasma a 42px (antes 30px con fuente 28: se pisaban)
    d.text((765, 162), "Ω", fill=(52, 26, 56), font=fnt(28, True))
    d.text((695, 162), "mV", fill=(52, 26, 56), font=fnt(28, True))
    d.text((775, 204), "kΩ", fill=(52, 26, 56), font=fnt(28, True))
    d.text((845, 204), "mA", fill=(52, 26, 56), font=fnt(28, True))
    d.text((835, 162), "Hz", fill=(52, 26, 56), font=fnt(28, True))
    d.text((895, 162), "A", fill=(52, 26, 56), font=fnt(28, True))
    d.text((1050, 64), "BAT", fill=(52, 26, 56), font=f_ann)
    d.text((800, 24), "MANU", fill=(52, 26, 56), font=f_ann)
    d.text((1050, 258), "LAN", fill=(52, 26, 56), font=fnt(18, True))  # s46: fuera de la fila AUTO..SHIFT (se pisaba con HOLD)
    d.text((1050, 200), "TRIG", fill=(52, 26, 56), font=fnt(18, True))
    d.text((115, 232), "DCV", fill=(52, 26, 56), font=fnt(18, True))

    glow_blur = glow_layer.filter(ImageFilter.GaussianBlur(7))
    px_i, px_g = img.load(), glow_blur.load()
    for y in range(H):
        for x in range(W):
            ir, ig, ib = px_i[x, y]
            gr, gg, gb = px_g[x, y]
            px_i[x, y] = (min(255, ir + int(gr * 0.6)), min(255, ig + int(gg * 0.65)), min(255, ib + int(gb * 0.75)))

    out.parent.mkdir(parents=True, exist_ok=True)
    img.save(out)

if __name__ == "__main__":
    arg1 = sys.argv[1] if len(sys.argv) > 1 else "5.0000"
    out = Path(sys.argv[2]) if len(sys.argv) > 2 else Path("blender/screens/dmm_screen.png")
    p = Path(arg1)
    if p.exists() and p.suffix.lower() == ".json":
        render_dmm_screen(json.loads(p.read_text(encoding="utf-8")), out)
    else:
        render_dmm_screen(arg1, out)
    print(out)
