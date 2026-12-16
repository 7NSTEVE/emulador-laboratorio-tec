#!/usr/bin/env python3
"""Genera la textura de la pantalla del GW Instek GDS-1202B (1600x960 supersampled 2x
del panel WVGA 800x480) directamente desde el JSON del motor C++ (divisor_cli o lab_cli).
Reproduce fielmente la UI de IMG_0073, IMG_0082, IMG_0085 y IMG_0088:
  - Barra superior GW INSTEK / memoria / tasa de muestreo / barra memoria / Trig'd
  - Retícula 10x8 punteada con ejes centrales graduados
  - Trazas CH1 (cian) y CH2 (verde-amarillo) con persistencia VPO multicapa real
  - Insignias de medidas inferiores, menú contextual derecho opcional y 7 softkeys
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

def fmt_si(v, unit):
    av = abs(v)
    if av >= 1e3: return f"{v/1e3:.2f}k{unit}"
    if av >= 1.0: return f"{v:.2f}{unit}"
    if av >= 1e-3: return f"{v*1e3:.0f}m{unit}"
    return f"{v*1e6:.0f}u{unit}"

def render_scope_screen(state: dict, out: Path, vdiv: float = 2.0,
                        ghost_v: float | None = None, factor: float = 1.0,
                        show_menu: bool = False):
    W, H = 1600, 960
    img = Image.new("RGB", (W, H), (3, 5, 11))
    d = ImageDraw.Draw(img)

    f_logo = fnt(26, True)
    f_md = fnt(24, True)
    f_sm = fnt(21, True)
    f_xs = fnt(19, False)

    sc = state.get("scope", {})
    if sc:
        ch1_trace = sc.get("ch1_trace") or [0.0, 0.0]
        ch2_trace = sc.get("ch2_trace") or []
    else:
        ch1_trace = state.get("trace") or [state.get("v_mid_dc", 0.0)]
        ch2_trace = []
    ch2_on = bool(sc.get("ch2_on", False)) and len(ch2_trace) >= 2
    math_trace = sc.get("math_trace") or []
    math_on = len(math_trace) >= 2 and sc.get("math_unit") in {"V", "V2"}
    math_vdiv = float(sc.get("math_vdiv", 1.))
    math_on = math_on and math_vdiv > 0.
    vdiv1 = float(sc.get("vdiv1", vdiv)) if sc else vdiv
    vdiv2 = float(sc.get("vdiv2", 2.0)) if sc else 2.0
    sdiv = float(sc.get("sdiv", 0.001)) if sc else 0.001
    show_menu = show_menu or bool(sc.get("measure_menu", False))

    # Marco azul oscuro exterior de la grilla (como IMG_0073)
    d.rectangle([10, 8, W - 10, H - 96], fill=(10, 18, 42), outline=(42, 74, 150), width=2)
    gx0, gy0, gx1, gy1 = 68, 62, 1576 if not show_menu else 1280, 774
    d.rectangle([gx0, gy0, gx1, gy1], fill=(2, 4, 9), outline=(92, 134, 215), width=2)

    # Retícula punteada 10x8 + ejes centrales con subticks
    gw, gh = gx1 - gx0, gy1 - gy0
    cx, cy = (gx0 + gx1) / 2, (gy0 + gy1) / 2
    for i in range(1, 10):
        x = gx0 + gw * i / 10.0
        for y in range(gy0 + 8, gy1, 18):
            d.ellipse([x - 1, y - 1, x + 1, y + 1], fill=(95, 125, 175))
    for i in range(1, 8):
        y = gy0 + gh * i / 8.0
        for x in range(gx0 + 8, gx1, 18):
            d.ellipse([x - 1, y - 1, x + 1, y + 1], fill=(95, 125, 175))
    for i in range(1, 50):
        x = gx0 + gw * i / 50.0
        d.line([(x, cy - 4), (x, cy + 4)], fill=(125, 155, 205), width=1)
    for i in range(1, 40):
        y = gy0 + gh * i / 40.0
        d.line([(cx - 4, y), (cx + 4, y)], fill=(125, 155, 205), width=1)

    def y_of(v, vd):
        return cy - max(-4.0 * vd, min(4.0 * vd, v)) / vd * (gh / 8.0)

    def draw_vpo_trace(samples, vd, core_col, mid_col, glow_col, scale_f=1.0):
        if len(samples) < 2:
            return
        pts = [(gx0 + gw * i / (len(samples) - 1), y_of(v * scale_f, vd)) for i, v in enumerate(samples)]
        # Persistencia VPO multicapa (halo difuso + fósforo medio + núcleo brillante)
        for dx, col, w in ((-6, glow_col, 6), (6, glow_col, 6), (-2, mid_col, 4), (2, mid_col, 4)):
            d.line([(x + dx, y) for x, y in pts], fill=col, width=w)
        d.line(pts, fill=core_col, width=4)
        d.line(pts, fill=(235, 255, 255), width=2)

    if ghost_v is not None:
        gy = y_of(ghost_v * factor, vdiv1)
        for dy, c in ((-3, (18, 65, 105)), (0, (36, 118, 178)), (3, (18, 65, 105))):
            d.line([(gx0, gy + dy), (gx1, gy + dy)], fill=c, width=3)

    scale1 = factor if "scope" not in state else 1.0
    if ch2_on:
        draw_vpo_trace(ch2_trace, vdiv2, (74, 208, 255), (28, 125, 188), (10, 56, 98))
    draw_vpo_trace(ch1_trace, vdiv1, (255, 224, 62), (168, 142, 24), (72, 60, 12), scale_f=scale1)

    if math_on:
        math_offset = float(sc.get("math_y", 0.)) * math_vdiv
        draw_vpo_trace([v + math_offset for v in math_trace], math_vdiv,
                       (255, 145, 207), (178, 70, 133), (92, 28, 75))

    # Marcadores de tierra / nivel en el borde izquierdo (1=amarillo, 2=cian, fiel a GDS-1202B)
    y0_1 = y_of(0, vdiv1)
    d.polygon([(gx0 - 32, y0_1 - 11), (gx0 - 6, y0_1 - 11), (gx0 + 2, y0_1), (gx0 - 6, y0_1 + 11), (gx0 - 32, y0_1 + 11)],
              fill=(245, 214, 58))
    d.text((gx0 - 27, y0_1 - 10), "1", fill=(10, 14, 22), font=f_xs)
    if ch2_on:
        y0_2 = y_of(0, vdiv2)
        d.polygon([(gx0 - 32, y0_2 - 11), (gx0 - 6, y0_2 - 11), (gx0 + 2, y0_2), (gx0 - 6, y0_2 + 11), (gx0 - 32, y0_2 + 11)],
                  fill=(58, 188, 245))
        d.text((gx0 - 27, y0_2 - 10), "2", fill=(10, 14, 22), font=f_xs)

    # Barra superior GW INSTEK | puntos reales | tasa de muestreo real | memoria | Trig'd/Stop
    rec_len = int(sc.get("record_length", len(ch1_trace))) if sc else len(ch1_trace)
    fs_hz = float(sc.get("sample_rate_hz", 0.0)) if sc else 0.0
    fs_txt = f"{fmt_si(fs_hz, 'Sa/s')}" if fs_hz > 0 else "DC/Step"
    d.text((22, 18), "GW INSTEK", fill=(235, 242, 255), font=f_logo)
    d.text((255, 22), f"{rec_len} pts", fill=(210, 226, 250), font=f_sm)
    d.text((390, 22), fs_txt, fill=(210, 226, 250), font=f_sm)
    d.rectangle([575, 16, 860, 48], fill=(8, 14, 28), outline=(210, 155, 78), width=2)
    d.text((868, 20), "Mem", fill=(210, 226, 250), font=f_sm)
    d.rectangle([685, 22, 745, 42], fill=(55, 125, 210))
    d.polygon([(715, 50), (707, 60), (723, 60)], fill=(235, 120, 45))
    d.line([(970, 44), (988, 44), (988, 22), (1006, 22), (1006, 44), (1024, 44)], fill=(230, 238, 255), width=3)
    trig_st = "Stop" if not sc.get("run", True) else ("Trig'd" if sc.get("triggered", True) else "Auto")
    d.text((1048, 20), trig_st, fill=(235, 245, 255) if sc.get("run", True) else (255, 118, 96), font=f_md)
    d.text((1145, 20), "Edge", fill=(150, 190, 240), font=f_xs)
    d.text((1145, 46), "Normal" if sc.get("trig_mode", 0) == 1 else "Auto", fill=(150, 190, 240), font=f_xs)
    d.text((880, 20), "2Vcal", fill=(150, 190, 240), font=f_xs)
    probe_lbl = sc.get("probe1", "off") if sc else state.get("probe_mode", "off")
    d.text((1370, 20), f"Probe {probe_lbl}", fill=(255, 216, 118), font=f_sm)
    rin_txt = "10MΩ" if probe_lbl == "10x" else ("OPEN" if probe_lbl == "off" else ("1MΩ//14pF" if probe_lbl == "bnc" else "1MΩ//46pF"))
    d.text((1370, 46), rin_txt, fill=(150, 190, 240), font=f_xs)
    d.text((1210, 20), "USB", fill=(150, 190, 240), font=f_xs)
    d.text((1320, 20), "Ext", fill=(150, 190, 240), font=f_xs)
    d.text((1210, 46), "Save", fill=(150, 190, 240), font=f_xs)
    d.text((1210, 72), "LAN", fill=(150, 190, 240), font=f_xs)
    d.text((1210, 98), "Recall", fill=(150, 190, 240), font=f_xs)

    # Badges de medidas automáticas encima de la barra inferior (H01: nunca lee v_mid_dc en modo lab_cli)
    v_shown = (sc.get("ch1_displayed_dc", sc.get("ch1_dc", 0.0)) if sc else state.get("v_mid_dc", 0.0) * scale1)
    vmax = sc.get("ch1_vmax", v_shown) * scale1
    vmean = sc.get("ch1_mean", v_shown) * scale1
    vrms = sc.get("ch1_rms", abs(v_shown)) * scale1
    freq = sc.get("ch1_freq", 0.0)
    d.rectangle([gx0 + 10, gy1 - 44, gx0 + 1150, gy1 - 6], fill=(6, 12, 26))
    d.text((gx0 + 18, gy1 - 38), f"1 Mean {vmean:.4f}V", fill=(250, 235, 110), font=f_sm)
    d.text((gx0 + 310, gy1 - 38), f"1 Max {vmax:.3f}V", fill=(250, 235, 110), font=f_sm)
    d.text((gx0 + 560, gy1 - 38), f"1 RMS {vrms:.3f}V", fill=(250, 235, 110), font=f_sm)
    if freq > 0:
        d.text((gx0 + 820, gy1 - 38), f"F {fmt_si(freq, 'Hz')}", fill=(230, 240, 255), font=f_sm)
    if not ch2_on and not freq:
        d.text((gx0 + 820, gy1 - 38), "CH2 ---", fill=(170, 190, 130), font=f_sm)
    # Keep the cursor and Math cards clear of the trigger overlay, and do
    # not print a 10k sample count on a shorter acquisition.
    if not sc.get("cursors_on") and not math_on:
        trigger = f"Trig CH{sc.get('trig_source',1)}  {sc.get('trig_level',0.):.5g} V"
        d.text((gx0 + 10, gy0 + 8), trigger, fill=(150, 190, 240), font=f_xs)
    d.text((gx1 - 150, gy0 + 8), "MENU", fill=(150, 190, 240), font=f_xs)
    d.polygon([(gx1 - 2, cy - 10), (gx1 - 28, cy), (gx1 - 2, cy + 10)], fill=(235, 180, 60))

    # Barra inferior de canales + base de tiempo + trigger
    d.rounded_rectangle([gx0, gy1 + 10, 620, gy1 + 56], 8, fill=(14, 24, 52), outline=(78, 118, 195), width=2)
    d.ellipse([gx0 + 14, gy1 + 19, gx0 + 42, gy1 + 47], fill=(235, 220, 75))
    d.text((gx0 + 22, gy1 + 22), "1", fill=(15, 18, 26), font=f_sm)
    d.text((gx0 + 54, gy1 + 21), f"= {fmt_si(vdiv1, 'V')}", fill=(240, 230, 120), font=f_sm)
    d.ellipse([gx0 + 230, gy1 + 19, gx0 + 258, gy1 + 47], fill=(70, 195, 245))
    d.text((gx0 + 238, gy1 + 22), "2", fill=(15, 18, 26), font=f_sm)
    d.text((gx0 + 270, gy1 + 21), f"= {fmt_si(vdiv2, 'V')}", fill=(125, 225, 255), font=f_sm)

    d.rounded_rectangle([850, gy1 + 10, 1576, gy1 + 56], 8, fill=(14, 24, 52), outline=(78, 118, 195), width=2)
    d.text((875, gy1 + 21), f"{fmt_si(sdiv, 's')}   0.00000s", fill=(235, 242, 255), font=f_sm)
    d.text((1245, gy1 + 21), "1  _/-  0.00V  DC", fill=(245, 230, 115), font=f_sm)
    # S45: contador en su caja propia sobre la barra, derecha, como en IMG_0073
    # (alli lee 276.248MHz con traza de ruido; aqui guiones: escalon DC del motor).
    d.rounded_rectangle([gx1 - 215, gy1 - 62, gx1 - 16, gy1 - 24], 6, fill=(14, 24, 52), outline=(78, 118, 195), width=2)
    d.text((gx1 - 200, gy1 - 52), "Freq --- Hz", fill=(150, 190, 240), font=f_xs)

    # Menú lateral derecho opcional (como IMG_0085 / IMG_0088)
    if show_menu:
        mx0 = 1300
        d.rectangle([mx0, gy0, 1576, gy1], fill=(24, 46, 98), outline=(140, 188, 245), width=2)
        for i, it in enumerate(["Add", "V/I\nMean", "Time\nPeriod", "Source 1\nCH1", "Source 2\nCH2", "FFT\nWindow\n1Mpts"]):
            y0 = gy0 + 12 + i * 112
            d.rounded_rectangle([mx0 + 12, y0, 1564, y0 + 100], 12, fill=(58, 108, 188), outline=(170, 212, 255), width=2)
            d.multiline_text((mx0 + 28, y0 + 22), it, fill=(255, 255, 255), font=f_sm, spacing=6)
        d.text((mx0 + 14, gy1 - 34), "Cursors: dT ---  dV ---", fill=(190, 220, 255), font=f_xs)
        d.text((mx0 + 14, gy1 - 62), "FFT: --- Hz  Peak ---", fill=(190, 220, 255), font=f_xs)
        d.text((mx0 + 14, gy1 - 90), "X1 ---  X2 ---", fill=(190, 220, 255), font=f_xs)
        d.text((gx0 + 10, gy1 - 84), "Wave Inspector  Acq: Normal  Roll: OFF", fill=(150, 190, 240), font=f_xs)
    # Cursores ΔV / ΔT reales si están activos
    if sc and sc.get("cursors_on", False):
        cx1_px = gx0 + (float(sc.get("cx1_div", -2.0)) + 5.0) / 10.0 * gw
        cx2_px = gx0 + (float(sc.get("cx2_div", 2.0)) + 5.0) / 10.0 * gw
        cy1_px = cy - float(sc.get("cy1_div", -1.0)) * (gh / 8.0)
        cy2_px = cy - float(sc.get("cy2_div", 1.0)) * (gh / 8.0)
        mode = sc.get("cursor_mode", "BOTH")
        show_x = mode in {"BOTH", "HORIZONTAL"}
        show_y = mode in {"BOTH", "VERTICAL"}
        if show_x:
            d.line([(cx1_px, gy0), (cx1_px, gy1)], fill=(255, 195, 72), width=2)
            d.line([(cx2_px, gy0), (cx2_px, gy1)], fill=(255, 195, 72), width=2)
        if show_y:
            d.line([(gx0, cy1_px), (gx1, cy1_px)], fill=(120, 235, 190), width=2)
            d.line([(gx0, cy2_px), (gx1, cy2_px)], fill=(120, 235, 190), width=2)
        d.rectangle([gx0 + 16, gy0 + 12, gx0 + 470, gy0 + 68], fill=(12, 22, 46), outline=(120, 180, 240), width=1)
        if show_x:
            dt, hz = sc.get("cursor_dt"), sc.get("cursor_freq_hz")
            a = fmt_si(dt, "s") if dt is not None else "---"
            b = fmt_si(hz, "Hz") if hz is not None else "---"
            d.text((gx0 + 24, gy0 + 16), f"dT={a}  1/dT={b}", fill=(255, 224, 130), font=f_xs)
        if show_y:
            qty = sc.get("cursor_delta", sc.get("cursor_dv"))
            unit = {"V": "V", "V2": "V²"}.get(sc.get("cursor_unit", "V"))
            val = f"{qty:.6g} {unit}" if qty is not None and unit else "---"
            d.text((gx0 + 24, gy0 + 42), f"{sc.get('cursor_source', 'CH1')} dY={val}", fill=(150, 245, 200), font=f_xs)

    if math_on:
        mode = sc.get("math_mode")
        op = {1: "−", 2: "+", 3: "×"}.get(mode, "?")
        unit = "V²" if sc.get("math_unit") == "V2" else "V"
        label = (f"M  CH{sc.get('math_a',1)} {op} CH{sc.get('math_b',2)}"
                 f"    {math_vdiv:.5g} {unit}/div")
        if sc.get("math_vpp") is not None:
            label += f"    {sc['math_vpp']:.5g} {unit}pp"
        y_math = gy0 + (76 if sc.get("cursors_on") else 12)
        d.rectangle([gx0 + 16, y_math, gx0 + 38 + d.textlength(label, font=f_xs), y_math + 28],
                    fill=(12, 22, 46))
        d.text((gx0 + 24, y_math + 2), label, fill=(255, 145, 207), font=f_xs)

    # 7 softkeys inferiores (fiel a IMG_0073: 7 botones físicos bajo la pantalla)
    atten_txt = f"Voltage {sc.get('screen_attn1', 1)}x"
    cells = [
        "Coupling\nDC AC GND",
        "Impedance\n1MΩ",
        "Invert\nOn Off",
        "Bandwidth\nFull",
        "Expand\nBy Ground",
        "Position\n0.000V",
        f"Probe\n{atten_txt}",
    ]
    cw = (W - 24) / len(cells)
    for i, c in enumerate(cells):
        x0 = 12 + i * cw
        d.rounded_rectangle([x0, H - 88, x0 + cw - 10, H - 10], 10,
                            fill=(64, 118, 204), outline=(165, 208, 255), width=2)
        d.rounded_rectangle([x0 + 4, H - 84, x0 + cw - 14, H - 48], 7, fill=(88, 142, 224))
        d.multiline_text((x0 + 16, H - 76), c, fill=(255, 255, 255), font=f_sm, align="center", spacing=4)

    out.parent.mkdir(parents=True, exist_ok=True)
    img.save(out)

if __name__ == "__main__":
    state = json.loads(Path(sys.argv[1]).read_text(encoding="utf-8"))
    out = Path(sys.argv[2])
    vdiv = 2.0
    if len(sys.argv) > 3 and not sys.argv[3].startswith("--"):
        vdiv = float(sys.argv[3])
    ghost_v = float(sys.argv[sys.argv.index("--ghost") + 1]) if "--ghost" in sys.argv else None
    factor = float(sys.argv[sys.argv.index("--factor") + 1]) if "--factor" in sys.argv else 1.0
    menu = "--menu" in sys.argv
    render_scope_screen(state, out, vdiv, ghost_v, factor, menu)
    print(f"{out}: OK")
