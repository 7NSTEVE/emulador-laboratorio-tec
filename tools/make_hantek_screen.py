#!/usr/bin/env python3
"""Pantalla de alta resolución del Hantek HDG3000B (1200x720) desde el JSON del motor C++.
Reproduce fielmente la UI de IMG_0071 y IMG_0093:
  - Pestañas CH1 (verde-amarillo) y CH2 (celeste)
  - Lista de parámetros Frequency / Amplitude / Offset / Phase con selección azul
  - Recuadro de onda con traza amarilla + flecha vertical de amplitud
  - Barra de estado y 6 botones softkey alineados con los 6 botones físicos
"""
import json, sys
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont

def fnt(sz, bold=False):
    p = "C:/Windows/Fonts/arialbd.ttf" if bold else "C:/Windows/Fonts/arial.ttf"
    try:
        return ImageFont.truetype(p, sz)
    except Exception:
        return ImageFont.load_default()

def render_hantek_screen(st: dict, out: Path):
    g = st["gen"]
    W, H = 1200, 720
    img = Image.new("RGB", (W, H), (22, 26, 36))
    d = ImageDraw.Draw(img)

    f_tab = fnt(48, True)
    f_row = fnt(40, True)
    f_st = fnt(32, False)
    f_sk = fnt(28, True)

    d.rounded_rectangle([18, 16, 305, 96], 8, fill=(224, 232, 134))
    d.text((34, 28), "CH1", fill=(24, 26, 22), font=f_tab)
    d.rounded_rectangle([310, 16, 600, 96], 8, fill=(84, 152, 214))
    d.text((326, 28), "CH2", fill=(42, 62, 86), font=f_tab)
    d.line([(18, 98), (W - 18, 98)], fill=(224, 232, 134), width=4)

    wave_name = {"sine": "Sine", "square": "Square", "triangle": "Triangle", "ramp": "Ramp", "noise": "Noise"}.get(g["wave"], "Sine")
    rows = [
        ("Frequency", f"{float(g['freq']):,.3f} Hz"),
        ("Amplitude", f"{float(g['vpp']):.3f} Vpp"),
        ("Offset",    f"{float(g['offset']):.3f} V"),
        ("Phase",     f"{float(g['phase']):.2f} deg"),
    ]
    for i, (k, v) in enumerate(rows):
        y = 122 + i * 68
        if i == 1:
            d.rectangle([18, y - 4, 616, y + 54], fill=(42, 128, 224))
        d.text((24, y), k, fill=(242, 246, 255), font=f_row)
        d.text((242, y), v, fill=(255, 255, 255), font=f_row)
    # S44: retirados CH2/Load/Edit/TrigSrc/Burst y USB/LAN/Trig superiores.
    # El recorte de IMG_0071 (s43) muestra solo 4 filas de parametros y la
    # zona superior derecha vacia; ademas TrigSrc y Burst se solapaban (misma y).

    gx0, gy0, gx1, gy1 = 640, 124, 1178, 456
    d.rectangle([gx0, gy0, gx1, gy1], fill=(10, 14, 22), outline=(95, 115, 145), width=2)
    # S44: caja de onda LIMPIA como IMG_0071 (recorte s43): solo el seno y la
    # flecha de amplitud de la izquierda. Fuera TrigLvl/Cursor/dX/dY/Out/barra
    # y la linea central discontinua: densidad inventada en sesiones previas.
    tr = g.get("trace") or [0.0]
    span_v = max(1e-6, float(g["vpp"]))
    pts = []
    for i, v in enumerate(tr):
        x = gx0 + 48 + (gx1 - gx0 - 66) * i / max(1, len(tr) - 1)
        y = (gy0 + gy1) / 2 - max(-span_v, min(span_v, v - float(g["offset"]))) / (span_v * 1.25) * ((gy1 - gy0) / 2 - 14)
        pts.append((x, y))
    d.line(pts, fill=(238, 236, 152), width=5)

    ax = gx0 + 24
    d.line([(ax, gy0 + 20), (ax, gy1 - 20)], fill=(110, 198, 245), width=4)
    d.polygon([(ax - 9, gy0 + 28), (ax + 9, gy0 + 28), (ax, gy0 + 10)], fill=(110, 198, 245))
    d.polygon([(ax - 9, gy1 - 28), (ax + 9, gy1 - 28), (ax, gy1 - 10)], fill=(110, 198, 245))

    on_s = "ON" if g.get("on", True) else "OFF"
    ld_s = "50Ω" if g.get("load50", False) else "HighZ"
    d.rectangle([18, 488, W - 18, 542], fill=(228, 234, 194))
    d.text((28, 496), f"{wave_name},{on_s},{ld_s},Conti", fill=(20, 24, 30), font=f_st)

    cells = ["Return", "Frequency", "Amplitude", "Offset", "Phase", "Trigger"]
    cw = (W - 36) / len(cells)
    for i, c in enumerate(cells):
        x0 = 18 + i * cw
        col = (68, 158, 244) if i == 2 else (78, 134, 212)
        d.rounded_rectangle([x0, 558, x0 + cw - 8, H - 16], 10, fill=col, outline=(170, 212, 255), width=2)
        if c:
            # Iconos por tecla segun el recorte de IMG_0071 (s43): Return <-,
            # Frequency/Amplitude/Offset gancho, Phase flecha abajo, Trigger sin icono.
            _wht = (255, 255, 255)
            if i == 0:
                d.line([(x0 + 30, 592), (x0 + 12, 592)], fill=_wht, width=3)
                d.polygon([(x0 + 10, 592), (x0 + 20, 585), (x0 + 20, 599)], fill=_wht)
            elif i in (1, 2, 3):
                d.line([(x0 + 28, 584), (x0 + 14, 584), (x0 + 14, 598), (x0 + 23, 598)], fill=_wht, width=3)
                d.polygon([(x0 + 28, 598), (x0 + 21, 592), (x0 + 21, 604)], fill=_wht)
            elif i == 4:
                d.line([(x0 + 20, 582), (x0 + 20, 600)], fill=_wht, width=3)
                d.polygon([(x0 + 20, 605), (x0 + 13, 595), (x0 + 27, 595)], fill=_wht)
            d.text((x0 + (14 if i == 5 else 36), 578), c, fill=_wht, font=f_sk)

    out.parent.mkdir(parents=True, exist_ok=True)
    img.save(out)

if __name__ == "__main__":
    st = json.loads(Path(sys.argv[1]).read_text(encoding="utf-8"))
    out = Path(sys.argv[2])
    render_hantek_screen(st, out)
    print(f"{out}: wave={st['gen']['wave']}")
