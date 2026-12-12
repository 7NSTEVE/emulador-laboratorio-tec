#!/usr/bin/env python3
"""Genera texturas UV de alta resolución (carátulas, serigrafía, protoboard,
laminado de mesa y mapas de rugosidad) para la escena 3D fotorrealista.
Salida: blender/textures/*.png
"""
import math, random
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont, ImageFilter

OUT = Path(__file__).resolve().parent.parent / "blender" / "textures"
OUT.mkdir(parents=True, exist_ok=True)

def font(size, bold=False):
    path = "C:/Windows/Fonts/arialbd.ttf" if bold else "C:/Windows/Fonts/arial.ttf"
    try:
        return ImageFont.truetype(path, size)
    except Exception:
        return ImageFont.load_default()

_PHOTO_TILE = None

def _photo_grain_tile():
    """Tesela de grano fotografico: tools/photo_grain_tile.png, desde el
    residuo de alta frecuencia del panel crema en foco del GDS en IMG_0073
    (recorte 1023px, zona (240,406,315,420) verificada con rejilla en s55;
    sigma residual 0.86 amplificada a 34, x4 nearest). None si falta el asset."""
    global _PHOTO_TILE
    if _PHOTO_TILE is not None:
        return _PHOTO_TILE
    try:
        p = Path(__file__).resolve().parent / "photo_grain_tile.png"
        _PHOTO_TILE = Image.open(p).convert("RGB")
    except Exception:
        _PHOTO_TILE = False
    return _PHOTO_TILE or None

def _grain(img, alpha=0.06, sigma=34):
    """Grano de camara: tesela fotografica real de IMG_0071 (s53, antes ruido
    sintetico s41) con sigma normalizada; blend 6% -> desviacion ~2 sobre la
    base, como las zonas planas de foto (p5 1.2-1.9, s41)."""
    tile = _photo_grain_tile()
    if tile is None:
        noise = Image.effect_noise(img.size, sigma).convert("RGB")
        return Image.blend(img, noise, alpha)
    canvas = Image.new("RGB", img.size)
    tw, th = tile.size
    _rng = random.Random(53)  # volteos aleatorios: sin motivo repetido visible
    for yy in range(0, img.height, th):
        for xx in range(0, img.width, tw):
            t = tile
            if _rng.random() < 0.5:
                t = t.transpose(Image.FLIP_LEFT_RIGHT)
            if _rng.random() < 0.5:
                t = t.transpose(Image.FLIP_TOP_BOTTOM)
            canvas.paste(t, (xx, yy))
    return Image.blend(img, canvas, alpha)

def draw_gw_logo(d, x, y, h, color=(235, 235, 235)):
    """Dibuja el logotipo GW INSTEK fiel al original."""
    f = font(int(h * 0.95), bold=True)
    d.text((x, y), "GW", fill=color, font=f)
    # subrayado doble bajo la W como en GW Instek
    d.rectangle([x + int(h * 0.85), y + int(h * 0.88), x + int(h * 1.65), y + int(h * 0.98)], fill=(235, 115, 28))
    d.text((x + int(h * 1.85), y), "INSTEK", fill=color, font=f)

def draw_ground_sym(d, cx, cy, sz, col=(30, 30, 30), w=2):
    d.line([(cx, cy - sz), (cx, cy)], fill=col, width=w)
    d.line([(cx - sz * 0.7, cy), (cx + sz * 0.7, cy)], fill=col, width=w)
    d.line([(cx - sz * 0.45, cy + sz * 0.35), (cx + sz * 0.45, cy + sz * 0.35)], fill=col, width=w)
    d.line([(cx - sz * 0.2, cy + sz * 0.7), (cx + sz * 0.2, cy + sz * 0.7)], fill=col, width=w)

def draw_warning_tri(d, cx, cy, sz, col=(30, 30, 30), w=2):
    pts = [(cx, cy - sz), (cx - sz * 0.88, cy + sz * 0.65), (cx + sz * 0.88, cy + sz * 0.65)]
    d.polygon(pts, outline=col, width=w)
    d.line([(cx, cy - sz * 0.35), (cx, cy + sz * 0.18)], fill=col, width=w)
    d.ellipse([cx - w, cy + sz * 0.32, cx + w, cy + sz * 0.48], fill=col)

def make_gds1202b_bezel():
    """Carátula frontal del bezel oscuro del GDS-1202B (228x170 mm -> 2280x1700 px)."""
    W, H = 2280, 1700
    # Sesion 40: bezel neutro (58,57,56) en vez de azulado (56,58,63); ver nota Hantek s39.
    img = Image.new("RGB", (W, H), (58, 57, 56))
    d = ImageDraw.Draw(img)
    # Grano plástico sutil
    rng = random.Random(42)
    px = img.load()
    for y in range(0, H, 2):
        for x in range(0, W, 2):
            v = rng.randint(-4, 4)
            c = (58 + v, 57 + v, 56 + v)
            px[x, y] = c
            if x + 1 < W: px[x + 1, y] = c
            if y + 1 < H: px[x, y + 1] = c

    # Franja superior con borde curvo/biselado y acento naranja VPO
    d.rounded_rectangle([38, 34, W - 40, 200], 18, fill=(44, 46, 50), outline=(72, 74, 80), width=3)
    # Línea naranja inferior de la franja + bloque VPO derecho
    d.polygon([(52, 168), (1540, 168), (1680, 74), (W - 55, 74), (W - 55, 186), (52, 186)], fill=(224, 102, 22))
    d.polygon([(1680, 74), (W - 55, 74), (W - 55, 186), (1600, 186)], fill=(228, 108, 26))

    draw_gw_logo(d, 74, 72, 54, (236, 236, 232))
    d.text((430, 72), "GDS-1202B", fill=(236, 236, 232), font=font(56, True))
    d.text((1040, 74), "Digital Storage Oscilloscope", fill=(222, 224, 226), font=font(32, False))
    d.text((1040, 114), "200 MHz   1 GS/s", fill=(222, 224, 226), font=font(32, False))
    d.text((1780, 82), "VPO", fill=(242, 168, 74), font=font(56, True))
    d.text((1700, 152), "Visual Persistence Oscilloscope", fill=(28, 22, 18), font=font(21, True))

    # Líneas indicadoras / debajo de la pantalla (7 softkeys inferiores)
    # Área pantalla en el bezel (coords relativas 0..2280, 0..1700):
    # Bezel centro X=114mm, pantalla centro X=114-16=98mm -> 980px, W=1540, H=930, top=1700-(930+330)=...
    # En blender Z+ es arriba; en textura UV de cara frontal Y=0 arriba.
    scr_cx = 980
    scr_w = 1540
    for i in range(7):
        sx = int(scr_cx - scr_w / 2 + 125 + i * (scr_w - 250) / 6)
        d.line([(sx + 10, 1338), (sx - 8, 1388)], fill=(155, 160, 168), width=4)

    # Columna derecha: HARDCOPY + 5 líneas horizontales + MENU OFF + OPTION
    rx = 2035
    d.text((rx - 68, 212), "HARDCOPY", fill=(220, 222, 225), font=font(21, True))
    for i in range(5):
        ry = 480 + i * 165
        d.line([(1845, ry), (1925, ry)], fill=(155, 160, 168), width=4)
    d.text((rx - 66, 1252), "MENU OFF", fill=(220, 222, 225), font=font(20, True))
    d.text((rx - 48, 1426), "OPTION", fill=(220, 222, 225), font=font(20, True))

    img.save(OUT / "gds1202b_bezel.png")

def make_gds1202b_panel():
    """Panel derecho de controles del GDS-1202B (156x170 mm -> 1560x1700 px)."""
    W, H = 1560, 1700
    img = Image.new("RGB", (W, H), (200, 192, 174))  # s40: crema mas calido/oscuro, tono medido IMG_0073
    d = ImageDraw.Draw(img)
    f_sec = font(26, True)
    f_sub = font(20, True)
    f_sm = font(17, True)

    # Zona superior VARIABLE
    d.text((34, 14), "VARIABLE", fill=(36, 36, 38), font=f_sm)
    d.text((88, 326), "Select", fill=(36, 36, 38), font=f_sub)

    # Placa oscura superior de 8 botones (Measure..Utility)
    d.rounded_rectangle([320, 40, 1275, 315], 26, fill=(166, 162, 150), outline=(105, 102, 96), width=3)

    # HORIZONTAL bracket & labels
    d.line([(320, 362), (585, 362)], fill=(45, 45, 48), width=4)
    d.line([(830, 362), (1165, 362)], fill=(45, 45, 48), width=4)
    d.text((602, 347), "HORIZONTAL", fill=(34, 34, 36), font=f_sec)
    d.text((650, 396), "< POSITION >", fill=(34, 34, 36), font=f_sub)
    d.text((695, 622), "PUSH TO\nZERO", fill=(40, 40, 42), font=f_sm)
    d.text((1045, 396), "SCALE", fill=(34, 34, 36), font=f_sub)

    # VERTICAL bracket & labels
    d.line([(68, 720), (365, 720)], fill=(45, 45, 48), width=4)
    d.line([(565, 720), (885, 720)], fill=(45, 45, 48), width=4)
    d.text((382, 704), "VERTICAL", fill=(34, 34, 36), font=f_sec)

    d.text((135, 756), "POSITION", fill=(34, 34, 36), font=f_sub)
    d.text((675, 756), "POSITION", fill=(34, 34, 36), font=f_sub)
    d.text((135, 982), "PUSH TO ZERO", fill=(40, 40, 42), font=f_sm)
    d.text((675, 982), "PUSH TO ZERO", fill=(40, 40, 42), font=f_sm)
    d.text((435, 765), "MATH", fill=(34, 34, 36), font=f_sm)
    d.text((442, 902), "REF", fill=(34, 34, 36), font=f_sm)
    d.text((442, 1038), "BUS", fill=(34, 34, 36), font=f_sm)

    # SCALE (CH1 amarillo, CH2 azul)
    d.text((155, 1260), "SCALE", fill=(34, 34, 36), font=f_sub)
    d.text((695, 1260), "SCALE", fill=(34, 34, 36), font=f_sub)
    for cx, col in ((200, (230, 185, 22)), (740, (42, 118, 224))):
        for k in range(9):
            a = math.radians(-130 + k * 32.5)
            px = cx + int(115 * math.sin(a))
            pz = 1445 - int(115 * math.cos(a))
            r = 8 if k % 2 == 0 else 5
            d.ellipse([px - r, pz - r, px + r, pz + r], fill=col)

    # TRIGGER columna derecha
    d.line([(1285, 646), (1505, 646)], fill=(45, 45, 48), width=4)
    d.text((1330, 658), "TRIGGER", fill=(34, 34, 36), font=f_sec)
    d.text((1358, 704), "LEVEL", fill=(34, 34, 36), font=f_sub)
    d.text((1348, 982), "PUSH TO ZERO", fill=(40, 40, 42), font=f_sm)

    img = _grain(img)
    img.save(OUT / "gds1202b_panel.png")

def make_gds1202b_lower():
    """Franja inferior POWER / USB / 2V Comp / CH1 / CH2 / EXT TRIG (380x40 mm -> 3800x400 px)."""
    W, H = 3800, 400
    img = Image.new("RGB", (W, H), (200, 192, 174))  # s40: crema mas calido/oscuro, tono medido IMG_0073
    d = ImageDraw.Draw(img)
    # Fondo negro para etiquetas de los 3 BNC
    d.rounded_rectangle([2060, 14, 3680, 92], 10, fill=(36, 38, 42))
    d.text((2165, 32), "CH1", fill=(240, 240, 236), font=font(42, True))
    d.text((2665, 32), "CH2", fill=(240, 240, 236), font=font(42, True))
    d.text((3290, 32), "EXT TRIG", fill=(240, 240, 236), font=font(40, True))

    # POWER (desplazado a la derecha del botón)
    d.text((625, 165), "POWER", fill=(30, 30, 32), font=font(34, True))
    d.text((650, 255), "I     O", fill=(30, 30, 32), font=font(24, True))

    # USB y 2V comp
    d.text((1095, 185), "USB", fill=(30, 30, 32), font=font(24, True))
    d.text((1570, 58), "2V", fill=(30, 30, 32), font=font(28, True))
    d.line([(1625, 86), (1645, 86), (1645, 60), (1665, 60), (1665, 86), (1685, 86)], fill=(30, 30, 32), width=4)
    draw_ground_sym(d, 1645, 322, 22, (30, 30, 32), 4)

    # Especificaciones BNC impresas junto a cada conector
    for bx in (2415, 2915, 3225):
        draw_warning_tri(d, bx, 145, 20, (30, 30, 32), 3)
        d.text((bx - 68, 178), "1MΩ//14pF", fill=(30, 30, 32), font=font(22, True))
        d.text((bx - 72, 208), "300Vrms MAX", fill=(30, 30, 32), font=font(20, True))
        d.text((bx - 32, 238), "CAT I", fill=(30, 30, 32), font=font(20, True))
        draw_ground_sym(d, bx, 310, 22, (30, 30, 32), 3)

    img = _grain(img)
    img.save(OUT / "gds1202b_lower.png")

def make_gdm8341_front():
    """Panel frontal completo del GDM-8341 (265x107 mm -> 2650x1070 px)."""
    W, H = 2650, 1070
    img = Image.new("RGB", (W, H), (205, 200, 192))  # s40: frontal GDM menos claro y mas calido; medido IMG_0164 (150,145,141)
    d = ImageDraw.Draw(img)

    # Carcasa/bezel gris oscuro superior envolviendo el display VFD
    d.rounded_rectangle([35, 30, 2020, 495], 28, fill=(72, 74, 78))
    d.rounded_rectangle([70, 44, 1985, 134], 12, fill=(56, 58, 62))
    draw_gw_logo(d, 110, 66, 38, (238, 238, 234))
    d.text((430, 66), "GDM-8341", fill=(238, 238, 234), font=font(42, True))
    d.text((1120, 72), "50000 Counts Dual Measurement Multimeter", fill=(224, 226, 228), font=font(29, True))

    # Recorte crema del teclado inferior + panel derecho blanco de terminales
    d.rounded_rectangle([55, 515, 2010, 1020], 20, fill=(232, 230, 220), outline=(185, 182, 174), width=3)
    d.rounded_rectangle([2035, 55, 2600, 1020], 20, fill=(232, 230, 220), outline=(185, 182, 174), width=3)

    # Etiquetas POWER
    d.text((150, 565), "POWER", fill=(30, 30, 32), font=font(26, True))
    d.text((135, 865), "I         O", fill=(30, 30, 32), font=font(22, True))

    # Etiquetas secundarias encima de los 12 botones
    # Fila 1: DCV, ACV, Ohm, Diode/Cont, Hz/P, 2ND
    d.line([(365, 552), (500, 552)], fill=(30, 30, 32), width=3)
    d.line([(620, 552), (735, 552)], fill=(30, 30, 32), width=3)
    d.text((512, 538), "DC + AC", fill=(30, 30, 32), font=font(22, True))
    sec1 = [("DCI", (25, 80, 185)), ("ACI", (25, 80, 185)), ("dB", (25, 80, 185)),
            ("dBm", (25, 80, 185)), ("", (30, 30, 32)), ("LOCAL", (30, 30, 32))]
    for i, (txt, col) in enumerate(sec1):
        bx = 420 + i * 205
        if txt == "LOCAL":
            d.rounded_rectangle([bx - 52, 568, bx + 52, 604], 6, fill=(45, 45, 48))
            d.text((bx - 42, 574), txt, fill=(240, 240, 240), font=font(22, True))
        elif txt:
            d.text((bx - 24, 574), txt, fill=col, font=font(24, True))

    sec2 = [("REL#", (25, 80, 185)), ("MATH", (25, 80, 185)), ("COMP", (25, 80, 185)),
            ("INT/EXT", (25, 80, 185)), ("", (30, 30, 32)), ("", (30, 30, 32))]
    for i, (txt, col) in enumerate(sec2):
        bx = 420 + i * 205
        if txt:
            d.text((bx - 42, 780), txt, fill=col, font=font(23, True))

    # RANGE+ / RANGE- alrededor del pad circular derecho
    d.text((1708, 514), "RANGE +", fill=(30, 30, 32), font=font(25, True))
    d.text((1708, 966), "RANGE -", fill=(30, 30, 32), font=font(25, True))

    # Panel derecho de terminales (4 jacks)
    draw_warning_tri(d, 2145, 180, 34, (30, 30, 32), 4)
    d.text((2075, 250), "CAT II  600V", fill=(30, 30, 32), font=font(27, True))
    d.text((2305, 88), "INPUT", fill=(30, 30, 32), font=font(25, True))
    d.text((2270, 128), "V Ω ->| -|-", fill=(30, 30, 32), font=font(23, True))
    d.text((2280, 355), "MAX\n0.5A", fill=(30, 30, 32), font=font(23, True))
    d.text((2490, 355), "MAX\n1000V =\n750V ~", fill=(30, 30, 32), font=font(21, True))
    d.text((2105, 540), "FUSE\nT0.5A\n250V", fill=(30, 30, 32), font=font(22, True))
    d.text((2240, 520), "MAX\n500Vpk", fill=(30, 30, 32), font=font(20, True))
    d.text((2365, 550), "COM", fill=(30, 30, 32), font=font(26, True))
    d.text((2495, 540), "MAX\n12A", fill=(30, 30, 32), font=font(22, True))
    draw_warning_tri(d, 2515, 745, 24, (30, 30, 32), 3)

    img = _grain(img)
    img.save(OUT / "gdm8341_front.png")

def make_hantek_panel():
    """Panel frontal del Hantek HDG3000B (308x110 mm -> 3080x1100 px)."""
    W, H = 3080, 1100
    img = Image.new("RGB", (W, H), (44, 46, 50))
    d = ImageDraw.Draw(img)
    # Placa superior con insignia azul Hantek + modelo HDG3000B serie en alto contraste
    d.polygon([(780, 18), (2220, 18), (2170, 128), (830, 128)], fill=(34, 37, 42), outline=(120, 128, 138), width=3)
    d.rounded_rectangle([855, 34, 1275, 110], 8, fill=(24, 96, 206))
    d.text((905, 44), "Hantek", fill=(248, 250, 255), font=font(56, True))
    d.text((1305, 38), "HDG3000B", fill=(240, 244, 250), font=font(34, True))
    d.text((1305, 78), "Waveform Generator Series", fill=(196, 204, 218), font=font(24, False))

    # Arco de puntos / ticks a la izquierda del jog wheel
    cx, cy = 2620, 355
    for i in range(6):
        ang = math.radians(130 + i * 20)
        x0 = cx + int(195 * math.cos(ang))
        y0 = cy - int(195 * math.sin(ang))
        x1 = cx + int((220 + i * 4) * math.cos(ang))
        y1 = cy - int((220 + i * 4) * math.sin(ang))
        d.line([(x0, y0), (x1, y1)], fill=(235, 238, 244), width=10 + i)

    # Brackets blancos Edit / Function / CH1/2 / Output
    d.line([(2262, 220), (2294, 220), (2294, 560), (2262, 560)], fill=(232, 236, 242), width=5)
    d.text((2306, 385), "Edit", fill=(242, 246, 252), font=font(25, True))
    d.rounded_rectangle([1760, 696, 1980, 730], 10, fill=(230, 234, 240))
    d.text((1810, 701), "Function", fill=(26, 28, 34), font=font(23, True))
    d.line([(1680, 905), (2040, 1020)], fill=(232, 236, 242), width=6)
    d.text((1820, 970), "CH1/2", fill=(242, 246, 252), font=font(26, True))

    # Output 1 / 2 / 50 Ohm
    d.text((2612, 842), "Output", fill=(245, 248, 255), font=font(28, True))
    d.text((2396, 765), "1", fill=(250, 232, 110), font=font(34, True))
    d.text((2935, 765), "2", fill=(110, 235, 130), font=font(34, True))
    d.text((2625, 1020), "50 Ω", fill=(236, 240, 246), font=font(26, True))

    img = _grain(img)
    img.save(OUT / "hantek_panel.png")

def make_breadboard_top():
    """Serigrafía superior de protoboard doble 1660 pts (172x108 mm -> 2048x1286 px, fiel a photo ref)."""
    W, H = 2048, 1286
    img = Image.new("RGB", (W, H), (239, 238, 232))
    d = ImageDraw.Draw(img)
    f_n = font(21, True)
    f_l = font(23, True)

    # Canal central de cada protoboard y separador entre tiras
    for gy in (410, 875):
        d.rectangle([85, gy - 16, W - 85, gy + 16], fill=(224, 223, 217), outline=(204, 203, 198), width=2)
    d.line([(60, 643), (W - 60, 643)], fill=(198, 197, 191), width=4)

    # Franjas de rieles rojo (+) y azul (-) en los 4 bloques horizontales
    rail_ys = ((46, (206, 36, 36), "+"), (120, (32, 82, 204), "-"),
               (580, (206, 36, 36), "+"), (655, (32, 82, 204), "-"),
               (1145, (206, 36, 36), "+"), (1235, (32, 82, 204), "-"))
    for ry, col, sym in rail_ys:
        for seg in range(3):
            x0 = 112 + seg * 612
            d.line([(x0, ry), (x0 + 575, ry)], fill=col, width=5)
        d.text((50, ry - 15), sym, fill=col, font=font(28, True))
        d.text((W - 76, ry - 15), sym, fill=col, font=font(28, True))

    # Numeración nítida 0, 5, 10 .. 60 izquierda a derecha alineada a paso 2.54mm
    # En blender local x = -0.070 + r * 0.00254 sobre placa 0.172 m (u = (x+0.086)/0.172)
    for r in range(0, 61, 5):
        u = (-0.070 + r * 0.00254 + 0.086) / 0.172
        x = int(u * W)
        lbl = str(r)
        d.text((x - 10, 152), lbl, fill=(38, 40, 44), font=f_n)
        d.text((x - 10, 530), lbl, fill=(38, 40, 44), font=f_n)
        d.text((x - 10, 706), lbl, fill=(38, 40, 44), font=f_n)
        d.text((x - 10, 1094), lbl, fill=(38, 40, 44), font=f_n)

    # Letras de columna A-E y F-J (correspondiendo a cada fila física 2.54 mm)
    for strip_cy in (0.025, -0.025):
        for idx, ch in enumerate("ABCDE"):
            vy = strip_cy + 0.0125 - idx * 0.00254
            py = int((1.0 - (vy + 0.054) / 0.108) * H)
            d.text((46, py - 12), ch, fill=(38, 40, 44), font=f_l)
            d.text((W - 72, py - 12), ch, fill=(38, 40, 44), font=f_l)
        for idx, ch in enumerate("FGHIJ"):
            vy = strip_cy - 0.0045 - idx * 0.00254
            py = int((1.0 - (vy + 0.054) / 0.108) * H)
            d.text((46, py - 12), ch, fill=(38, 40, 44), font=f_l)
            d.text((W - 72, py - 12), ch, fill=(38, 40, 44), font=f_l)

    img.save(OUT / "breadboard_top.png")

def make_lab_bench():
    """Tapete azul marino satinado 1:1 del mesón EL-2110 (2048x1024, cero patrones repetitivos)."""
    W, H = 2048, 1024
    img = Image.new("RGB", (W, H), (22, 46, 94))
    rough = Image.new("L", (W, H), 152)
    px = img.load()
    rx = rough.load()
    rng = random.Random(101)
    # Variación suave no periódica (estilo tapete antiestático mate del TEC en fotos reales)
    for y in range(H):
        fy = (y - H * 0.5) / (H * 0.5)
        edge_darken = 1.0 - 0.14 * (fy * fy)
        for x in range(W):
            fx = (x - W * 0.5) / (W * 0.5)
            vign = max(0.78, edge_darken - 0.08 * (fx * fx))
            micro = rng.randint(-2, 2)
            r = max(10, min(255, int(23 * vign) + micro))
            g = max(16, min(255, int(48 * vign) + micro))
            b = max(32, min(255, int(98 * vign) + micro))
            px[x, y] = (r, g, b)
            rx[x, y] = max(110, min(210, 152 + rng.randint(-10, 10)))
    # Sutil línea de borde del tapete antiestático frontal
    d = ImageDraw.Draw(img)
    d.rectangle([14, 14, W - 14, H - 14], outline=(32, 62, 120), width=4)
    img.save(OUT / "lab_bench_albedo.png")
    rough.save(OUT / "lab_bench_rough.png")

def make_lab_note_sheet():
    """Hoja impresa / cuaderno EL-2110 con esquema del divisor resistivo (en lugar de cuadro blanco vacío)."""
    W, H = 800, 1100
    img = Image.new("RGB", (W, H), (246, 244, 238))
    d = ImageDraw.Draw(img)
    for y in range(110, H - 40, 32):
        d.line([(48, y), (W - 48, y)], fill=(214, 224, 236), width=2)
    d.line([(105, 48), (105, H - 40)], fill=(226, 178, 178), width=3)
    d.text((125, 52), "TEC · EL-2110 Lab. Mediciones Eléctricas", fill=(28, 44, 78), font=font(26, True))
    d.text((125, 118), "Práctica 1: Efecto de carga del osciloscopio", fill=(45, 52, 68), font=font(22, True))
    d.text((125, 182), "R1 = 1.0 MΩ   R2 = 1.0 MΩ   Vin = 10.0 V", fill=(45, 52, 68), font=font(20, False))
    d.text((125, 246), "Sin sonda:   Vmid = 5.000 V", fill=(35, 88, 150), font=font(21, True))
    d.text((125, 278), "Sonda 1x:    Rin=1MΩ -> Vmid = 3.333 V (-33.3%)", fill=(168, 52, 42), font=font(21, True))
    d.text((125, 310), "Sonda 10x:   Rin=10MΩ -> Vmid = 4.762 V (-4.8%)", fill=(32, 124, 62), font=font(21, True))
    # Pequeño diagrama esquemático del divisor
    d.rectangle([220, 410, 580, 680], outline=(60, 72, 92), width=3)
    d.text((245, 435), "+ Vin (GPE CH1)", fill=(168, 42, 42), font=font(19, True))
    d.text((310, 505), "[R1 = 1MΩ] --o--> Vmid (H:e6)", fill=(28, 44, 78), font=font(20, True))
    d.text((310, 585), "[R2 = 1MΩ] --o--> GND", fill=(28, 44, 78), font=font(20, True))
    img = _grain(img, alpha=0.03)
    img.save(OUT / "lab_note_sheet.png")

def make_gpe2323_front():
    """Carátula frontal GW Instek GPE-2323 (210x155 mm -> 2100x1550 px, fiel a gpe-2323.jpg)."""
    W, H = 2100, 1550
    img = Image.new("RGB", (W, H), (222, 226, 232))
    d = ImageDraw.Draw(img)
    navy = (28, 52, 88)
    lt_card = (242, 244, 248)

    # Bezel izquierdo azul marino alrededor del LCD + barra naranja inferior
    d.rounded_rectangle([45, 65, 1180, 1010], 26, fill=navy)
    d.rectangle([75, 965, 1150, 995], fill=(224, 92, 24))
    draw_gw_logo(d, 95, 108, 32, (242, 244, 248))
    d.text((385, 108), "GPE-2323", fill=(242, 244, 248), font=font(34, True))
    d.text((795, 104), "DC Power Supply", fill=(215, 224, 238), font=font(24, True))
    d.text((845, 136), "32 V  3 A", fill=(215, 224, 238), font=font(24, True))

    # Caja derecha de perillas CH1 / CH2
    d.rounded_rectangle([1205, 65, 2055, 1010], 22, fill=lt_card, outline=(170, 180, 196), width=3)
    d.rounded_rectangle([1235, 84, 1615, 134], 8, fill=navy)
    d.rounded_rectangle([1645, 84, 2025, 134], 8, fill=navy)
    d.text((1395, 94), "CH1", fill=(245, 246, 250), font=font(28, True))
    d.text((1805, 94), "CH2", fill=(245, 246, 250), font=font(28, True))

    d.text((1305, 154), "Voltage", fill=navy, font=font(23, True))
    d.text((1845, 154), "Voltage", fill=navy, font=font(23, True))
    d.text((1305, 424), "Current", fill=navy, font=font(23, True))
    d.text((1845, 424), "Current", fill=navy, font=font(23, True))

    # Bloque central Series / Parallel / Independent
    d.rounded_rectangle([1510, 265, 1750, 565], 16, fill=(226, 232, 242), outline=navy, width=3)
    d.text((1585, 282), "Series", fill=navy, font=font(22, True))
    d.text((1578, 314), "Parallel", fill=navy, font=font(22, True))
    d.text((1545, 505), "Independent", fill=navy, font=font(22, True))

    d.text((1525, 760), "Set View", fill=navy, font=font(22, True))
    d.text((1555, 930), "Lock", fill=navy, font=font(20, True))
    d.text((1825, 760), "On / Off", fill=navy, font=font(22, True))

    # Bahía inferior POWER + 5 terminales
    d.rounded_rectangle([45, 1055, 2055, 1495], 22, fill=navy)
    d.text((345, 1215), "POWER", fill=(238, 242, 248), font=font(28, True))
    d.text((365, 1285), "I   O", fill=(224, 230, 240), font=font(24, True))
    d.rounded_rectangle([760, 1078, 1980, 1472], 18, fill=lt_card)

    for tx, hdr in ((920, "+   CH1   -"), (1300, "GND"), (1585, "+   CH2   -")):
        d.text((tx - 55, 1094), hdr, fill=navy, font=font(24, True))
    d.text((945, 1132), "0-32V 3A", fill=navy, font=font(19, True))
    d.text((1520, 1132), "0-32V 3A", fill=navy, font=font(19, True))
    d.text((955, 1345), "MASTER", fill=navy, font=font(18, True))
    d.text((1540, 1345), "SLAVE", fill=navy, font=font(18, True))
    d.text((1085, 1390), "COM", fill=navy, font=font(18, True))
    d.text((1205, 1390), "SERIES OUTPUT", fill=navy, font=font(18, True))
    d.text((1195, 1422), "PARALLEL OUTPUT", fill=navy, font=font(18, True))

    img = _grain(img)
    img.save(OUT / "gpe2323_front.png")

if __name__ == "__main__":
    make_gds1202b_bezel()
    make_gds1202b_panel()
    make_gds1202b_lower()
    make_gdm8341_front()
    make_hantek_panel()
    make_breadboard_top()
    make_lab_bench()
    make_lab_note_sheet()
    make_gpe2323_front()
    print("OK textures in", OUT)
