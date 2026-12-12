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


def draw_7seg_char(d, x, y, w, h, ch, color, ghost_col):
    segs = {
        "0": "abcdef", "1": "bc", "2": "abged", "3": "abgcd", "4": "fgbc",
        "5": "afgcd", "6": "afgcde", "7": "abc", "8": "abcdefg", "9": "afgbcd",
        "-": "g", " ": "",
    }.get(ch, "")
    t = max(4, int(h * 0.115))
    pad = max(2, t // 2)
    rects = {
        "a": [x + pad, y, x + w - pad, y + t],
        "b": [x + w - t, y + pad, x + w, y + h // 2 - pad // 2],
        "c": [x + w - t, y + h // 2 + pad // 2, x + w, y + h - pad],
        "d": [x + pad, y + h - t, x + w - pad, y + h],
        "e": [x, y + h // 2 + pad // 2, x + t, y + h - pad],
        "f": [x, y + pad, x + t, y + h // 2 - pad // 2],
        "g": [x + pad, y + h // 2 - t // 2, x + w - pad, y + h // 2 + t // 2],
    }
    for s_name, rect in rects.items():
        d.rounded_rectangle(rect, t // 3, fill=color if s_name in segs else ghost_col)


def draw_7seg_text(d, x, y, text, digit_w, digit_h, gap, color, ghost_col):
    cx = x
    for ch in text:
        if ch == ".":
            r = max(4, int(digit_h * 0.065))
            d.ellipse([cx - gap // 2 - r, y + digit_h - 2 * r, cx - gap // 2 + r, y + digit_h], fill=color)
        else:
            draw_7seg_char(d, cx, y, digit_w, digit_h, ch, color, ghost_col)
            cx += digit_w + gap


def render_psu_screen(st: dict, out: Path):
    psu = st.get("psu", {})
    on = bool(psu.get("on", True))
    mode_name = psu.get("mode_name") or ("Series" if psu.get("mode", 0) == 1 else ("Parallel" if psu.get("mode", 0) == 2 else "Independent"))
    cc1 = bool(psu.get("cc_mode", False))
    cc2 = bool(psu.get("ch2_cc_mode", False))
    v1_show = float(psu.get("vout", psu.get("set_v", 10.0))) if (on and psu.get("ch1_on", True)) else float(psu.get("set_v", 10.0))
    i1_show = float(psu.get("iout", 0.0)) if (on and psu.get("ch1_on", True)) else float(psu.get("set_ilim", 0.5))
    v2_show = float(psu.get("ch2_vout", psu.get("ch2_set_v", 5.0))) if (on and psu.get("ch2_on", True)) else float(psu.get("ch2_set_v", 5.0))
    i2_show = float(psu.get("ch2_iout", 0.0)) if (on and psu.get("ch2_on", True)) else float(psu.get("ch2_set_ilim", 0.5))

    W, H = 1200, 760
    img = Image.new("RGB", (W, H), (8, 10, 14))
    d = ImageDraw.Draw(img)
    d.rounded_rectangle([12, 12, W - 12, H - 12], 14, fill=(10, 12, 16), outline=(54, 62, 76), width=3)
    d.line([(28, 340), (W - 28, 340)], fill=(120, 132, 150), width=3)

    f_unit = fnt(56, True)
    f_lbl = fnt(34, True)
    f_st = fnt(48, True)

    for row_idx, (ch_num, vv, ii, is_cc) in enumerate((
        ("1", v1_show, i1_show, cc1),
        ("2", v2_show, i2_show, cc2),
    )):
        y0 = 42 if row_idx == 0 else 366
        d.ellipse([36, y0 + 52, 92, y0 + 108], fill=(228, 232, 240))
        d.text((54, y0 + 58), ch_num, fill=(12, 14, 18), font=f_lbl)
        tag = "CV" if not is_cc else "CC"
        tag_col = (242, 130, 82) if (on and is_cc) else (200, 212, 230)
        d.text((135, y0 + 12), "Set" if not on else ("Out " + tag), fill=tag_col, font=f_lbl)
        draw_7seg_text(d, 135, y0 + 72, f"{vv:05.2f}", 56, 120, 18, (242, 248, 255), (26, 32, 42))
        d.text((488, y0 + 148), "V", fill=(225, 234, 248), font=f_unit)
        draw_7seg_text(d, 610, y0 + 72, f"{ii:05.3f}", 56, 120, 18, (242, 248, 255), (26, 32, 42))
        d.text((1005, y0 + 148), "A", fill=(225, 234, 248), font=f_unit)

    d.text((425, 675), f"{mode_name}", fill=(170, 182, 200), font=f_lbl)
    st_col = (84, 236, 132) if on else (238, 242, 248)
    d.text((970, 662), "ON" if on else "OFF", fill=st_col, font=f_st)
    img.save(out)
    print(out)


if __name__ == "__main__":
    p = sys.argv[1]
    out = Path(sys.argv[2])
    st = json.loads(Path(p).read_text(encoding="utf-8"))
    render_psu_screen(st, out)
