#!/usr/bin/env python3
"""Pantalla LCD dual de la fuente GW Instek GPE-2323 (1200x760) desde JSON del motor C++."""
import json
import sys
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont


def fnt(sz, bold=True):
    p = "C:/Windows/Fonts/arialbd.ttf" if bold else "C:/Windows/Fonts/arial.ttf"
    try:
        return ImageFont.truetype(p, sz)
    except Exception:
        return ImageFont.load_default()


def render_psu_screen(st: dict, out: Path):
    psu = st.get("psu", {})
    on = bool(psu.get("on", True))
    cc = bool(psu.get("cc_mode", False))
    v_show = float(psu.get("vout", psu.get("set_v", 10.0))) if on else float(psu.get("set_v", 10.0))
    i_show = float(psu.get("iout", 0.0)) if on else float(psu.get("set_ilim", 0.5))

    W, H = 1200, 760
    img = Image.new("RGB", (W, H), (8, 10, 14))
    d = ImageDraw.Draw(img)
    d.rounded_rectangle([12, 12, W - 12, H - 12], 14, fill=(10, 12, 16), outline=(54, 62, 76), width=3)
    d.line([(28, 340), (W - 28, 340)], fill=(120, 132, 150), width=3)

    f_num = fnt(132, True)
    f_unit = fnt(60, True)
    f_lbl = fnt(34, True)
    f_st = fnt(48, True)

    for row_idx, (ch_num, vv, ii, tag) in enumerate((
        ("1", v_show, i_show, "CV" if not cc else "CC"),
        ("2", 0.0, 0.0, "CV"),
    )):
        y0 = 42 if row_idx == 0 else 366
        d.ellipse([36, y0 + 52, 92, y0 + 108], fill=(228, 232, 240))
        d.text((54, y0 + 58), ch_num, fill=(12, 14, 18), font=f_lbl)
        d.text((135, y0 + 12), "Set" if not on else ("Out " + tag), fill=(200, 212, 230), font=f_lbl)
        d.text((126, y0 + 78), f"{vv:05.2f}", fill=(242, 248, 255), font=f_num)
        d.text((488, y0 + 148), "V", fill=(225, 234, 248), font=f_unit)
        d.text((610, y0 + 78), f"{ii:05.3f}", fill=(242, 248, 255), font=f_num)
        d.text((1005, y0 + 148), "A", fill=(225, 234, 248), font=f_unit)

    d.text((455, 675), "Lock" if False else "Independent", fill=(170, 182, 200), font=f_lbl)
    st_col = (84, 236, 132) if on else (238, 242, 248)
    d.text((970, 662), "ON" if on else "OFF", fill=st_col, font=f_st)
    img.save(out)
    print(out)


if __name__ == "__main__":
    p = sys.argv[1]
    out = Path(sys.argv[2])
    st = json.loads(Path(p).read_text(encoding="utf-8"))
    render_psu_screen(st, out)
