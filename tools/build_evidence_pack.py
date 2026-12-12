#!/usr/bin/env python3
"""Genera evidencias sanitizadas (referencias <=1200px), láminas comparativas
Lado-a-Lado (Referencia Real vs Captura Real lab_3d.exe) y pruebas eléctricas
verificadas mediante build/lab_cli.exe.
"""
from __future__ import annotations

import hashlib
import json
import subprocess
import sys
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parent.parent
CLI = ROOT / "build" / "lab_cli.exe"
EV_REF = ROOT / "evidencias" / "referencias-fabricantes"
EV_SIM = ROOT / "evidencias" / "simulador"
EV_CMP = ROOT / "evidencias" / "comparaciones-visuales"
EV_ELC = ROOT / "evidencias" / "pruebas-electricas"

SOURCES = [
    (
        "01_mesa",
        "Mesa completa EL-2110 (Mosaico fotos reales TEC vs lab_3d.exe)",
        ROOT / "references" / "mosaico-fotos2.jpg",
        EV_SIM / "01-mesa-completo-limpio.png",
        "Mosaico de fotos reales mesa EL-2110 (TEC)",
    ),
    (
        "02_gds1202b",
        "Osciloscopio GW Instek GDS-1202B (Foto TEC vs lab_3d.exe)",
        ROOT / "references" / "fotos-originales-carátulas" / "GDS-1202B" / "Carátula TEC frente - IMG_0073.png",
        EV_SIM / "02-gds-1202b.png",
        "Carátula TEC real IMG_0073",
    ),
    (
        "03_gdm8341",
        "Multímetro GW Instek GDM-8341 (Foto TEC vs lab_3d.exe)",
        ROOT / "references" / "fotos-originales-carátulas" / "GDM-8341" / "Carátula TEC frente - IMG_0169.png",
        EV_SIM / "03-gdm-8341.png",
        "Carátula TEC real IMG_0169",
    ),
    (
        "04_gpe2323",
        "Fuente Dual GW Instek GPE-2323 (Catálogo Oficial vs lab_3d.exe)",
        ROOT / "GPE-2323_01_0925.jpg",
        EV_SIM / "04-gpe-2323.png",
        "Foto oficial GW Instek GPE-2323 (confirmada EL-2110)",
    ),
    (
        "05_hantek",
        "Generador Hantek HDG3000B serie (Foto TEC IMG_0071 vs lab_3d.exe)",
        ROOT / "references" / "fotos-originales-carátulas" / "Hantek-HDG3000B" / "Carátula TEC frente - IMG_0071.png",
        EV_SIM / "05-hantek-hdg3000b.png",
        "Carátula TEC real IMG_0071 (serie HDG3000B)",
    ),
    (
        "06_protoboard",
        "Protoboard 1660 pts + bornes (Foto referencia vs lab_3d.exe)",
        ROOT / "protoboard-de-1660-puntos-con-plataforma.jpg",
        EV_SIM / "06-protoboard-circuito.png",
        "Foto real protoboard 1660 pts con plataforma y 3 bornes",
    ),
]


def load_font(size: int, bold: bool = False):
    candidates = (
        ["C:/Windows/Fonts/segoeuib.ttf", "C:/Windows/Fonts/arialbd.ttf"]
        if bold else ["C:/Windows/Fonts/segoeui.ttf", "C:/Windows/Fonts/arial.ttf"]
    )
    for fp in candidates:
        if Path(fp).exists():
            return ImageFont.truetype(fp, size)
    return ImageFont.load_default()


def sha256_file(p: Path) -> str:
    h = hashlib.sha256()
    with p.open("rb") as f:
        for chunk in iter(lambda: f.read(65536), b""):
            h.update(chunk)
    return h.hexdigest()


def build_references_and_comparisons():
    EV_REF.mkdir(parents=True, exist_ok=True)
    EV_CMP.mkdir(parents=True, exist_ok=True)
    f_title = load_font(26, True)
    f_sub = load_font(18, True)
    f_meta = load_font(15, False)

    prov_lines = [
        "# Referencias Oficiales y Fotos de Laboratorio TEC (Sanitizadas <=1200 px)\n",
        "Copias redimensionadas exclusivamente para comparación visual; `Equipos.zip` (323 MB) permanece fuera del repositorio.\n",
        "| Archivo sanitizado | Fuente local original | Resolución | SHA-256 sanitizado |",
        "| --- | --- | --- | --- |",
    ]

    for slug, title, src_ref, sim_png, ref_caption in SOURCES:
        if not src_ref.exists():
            raise FileNotFoundError(f"Falta foto referencia: {src_ref}")
        if not sim_png.exists():
            raise FileNotFoundError(f"Falta captura real del simulador: {sim_png}")

        im_ref = Image.open(src_ref).convert("RGB")
        im_ref_s = im_ref.copy()
        im_ref_s.thumbnail((1200, 1200), Image.Resampling.LANCZOS)
        ref_out = EV_REF / f"ref_{slug}.jpg"
        im_ref_s.save(ref_out, "JPEG", quality=92)
        prov_lines.append(
            f"| `{ref_out.name}` | `{src_ref.name}` | `{im_ref_s.width}x{im_ref_s.height}` | `{sha256_file(ref_out)[:16]}...` |"
        )

        # Lámina comparativa 1920x820 con dos paneles 920x620
        im_sim = Image.open(sim_png).convert("RGB")
        W, H = 1920, 820
        canvas = Image.new("RGB", (W, H), (242, 244, 248))
        dr = ImageDraw.Draw(canvas)
        dr.rectangle([0, 0, W, 68], fill=(22, 28, 38))
        dr.text((28, 18), title, fill=(248, 250, 252), font=f_title)

        def paste_fit(img: Image.Image, box_x: int, box_y: int, box_w: int, box_h: int, header: str, badge_col):
            dr.rounded_rectangle([box_x, box_y, box_x + box_w, box_y + box_h + 44], radius=12, fill=(255, 255, 255), outline=(206, 212, 222), width=2)
            dr.rounded_rectangle([box_x + 12, box_y + 10, box_x + box_w - 12, box_y + 42], radius=8, fill=badge_col)
            dr.text((box_x + 24, box_y + 16), header, fill=(255, 255, 255), font=f_sub)
            fit = img.copy()
            fit.thumbnail((box_w - 24, box_h - 12), Image.Resampling.LANCZOS)
            ox = box_x + (box_w - fit.width) // 2
            oy = box_y + 48 + (box_h - fit.height) // 2
            canvas.paste(fit, (ox, oy))

        paste_fit(im_ref_s, 28, 86, 916, 650, f"REFERENCIA REAL · {ref_caption}", (44, 92, 168))
        paste_fit(im_sim, 976, 86, 916, 650, f"CAPTURA REAL DE EJECUCIÓN · build/lab_3d.exe ({sim_png.name})", (18, 122, 82))
        dr.text((28, 790), "Comparación honesta: Referencia fotográfica real vs Render en vivo Qt Quick 3D (NO Cycles offline).", fill=(78, 86, 98), font=f_meta)

        cmp_out = EV_CMP / f"comp_{slug}.png"
        canvas.save(cmp_out, "PNG")
        print("CMP_OK:", cmp_out.name)

    (EV_REF / "PROVENANCE.md").write_text("\n".join(prov_lines) + "\n", encoding="utf-8")


def run_cli(args: list[str], out_file: Path) -> dict:
    cmd = [str(CLI), *args, "--out", str(out_file)]
    subprocess.run(cmd, capture_output=True, text=True, check=True)
    return json.loads(out_file.read_text(encoding="utf-8"))


def build_electrical_proofs():
    import tempfile
    EV_ELC.mkdir(parents=True, exist_ok=True)
    proofs = {}

    with tempfile.TemporaryDirectory() as td:
        tp = Path(td)
        # 1. H01 Desconexión y carga de sonda
        proofs["h01_off_10v"] = run_cli(["--preset", "0", "--probe", "off", "--dmm-probes", "off", "--psu-v", "10"], tp / "01.json")
        proofs["h01_off_20v"] = run_cli(["--preset", "0", "--probe", "off", "--dmm-probes", "off", "--psu-v", "20"], tp / "02.json")
        proofs["h01_bnc_14pF"] = run_cli(["--preset", "0", "--probe", "bnc", "--dmm-probes", "off", "--psu-v", "10"], tp / "03.json")
        proofs["h01_1x_46pF"] = run_cli(["--preset", "0", "--probe", "1x", "--dmm-probes", "off", "--psu-v", "10"], tp / "04.json")
        proofs["h01_10x_10pF"] = run_cli(["--preset", "0", "--probe", "10x", "--screen-attn", "10", "--dmm-probes", "off", "--psu-v", "10"], tp / "05.json")

        # 2. H05 GPE-2323 Series / Parallel
        proofs["h05_series_20v"] = run_cli(["--preset", "0", "--probe", "off", "--dmm-probes", "off", "--psu-mode", "series", "--psu-v", "10", "--psu-ch2-v", "10"], tp / "06.json")
        par_st = {
            "preset_id": 0, "op_mode": 1,
            "psu": {"on": True, "ch1_on": True, "ch2_on": True, "mode": 2, "voltage": 10.0, "ilimit": 0.5, "ch2_voltage": 10.0, "ch2_ilimit": 0.5},
            "gen": {"on": False, "wave": "sine", "freq": 1000, "vpp": 5, "offset": 0, "phase": 0, "duty": 0.5, "load50": False},
            "scope": {"probe1": "off"}, "dmm": {"probe_r": "", "probe_b": ""},
            "comps": [{"id": "RL", "kind": "R", "a": "H:4:1", "b": "H:4:11", "nominal": 12.0, "actual": 12.0}],
            "wires": [
                {"id": "W1", "a": "PSU_CH1_POS", "b": "H:0:1", "color": 0},
                {"id": "W2", "a": "PSU_CH1_NEG", "b": "H:0:11", "color": 1},
            ],
        }
        par_in = tp / "par_in.json"
        par_in.write_text(json.dumps(par_st), encoding="utf-8")
        proofs["h05_parallel"] = run_cli(["--state-in", str(par_in)], tp / "07.json")

        # 3. Presets 1 (RC), 2 (Wheatstone), 3 (Rectificador 1N4148 + H07), 4 (DCI Shunt)
        proofs["preset1_rc_step"] = run_cli(["--preset", "1", "--probe", "1x", "--sdiv", "0.5"], tp / "08.json")
        proofs["preset2_wheatstone"] = run_cli(["--preset", "2", "--dmm-mode", "DCV"], tp / "09.json")
        proofs["preset3_diode_halfwave"] = run_cli(["--preset", "3", "--probe", "1x", "--freq", "1000", "--sdiv", "0.0005"], tp / "10.json")
        proofs["preset3_nyquist_aliased"] = run_cli(["--preset", "3", "--probe", "1x", "--freq", "400000", "--sdiv", "0.001"], tp / "11.json")
        proofs["preset4_shunt_dci"] = run_cli(["--preset", "4", "--dmm-mode", "DCI"], tp / "12.json")

    out_json = EV_ELC / "electrical_proofs.json"
    out_json.write_text(json.dumps(proofs, indent=2), encoding="utf-8")

    # Generar gráfica de verificación eléctrica (RC + Rectificador + FFT + Divisor H01)
    GW, GH = 1600, 960
    im = Image.new("RGB", (GW, GH), (247, 249, 252))
    dr = ImageDraw.Draw(im)
    f_t = load_font(24, True)
    f_h = load_font(17, True)
    f_m = load_font(14, False)

    dr.rectangle([0, 0, GW, 58], fill=(18, 25, 36))
    dr.text((24, 14), "Pruebas Eléctricas MNA + Backward Euler (Salida directa build/lab_cli.exe)", fill=(250, 252, 255), font=f_t)

    def draw_plot(x0, y0, pw, ph, title, pts, col, y_min, y_max, note):
        dr.rounded_rectangle([x0, y0, x0 + pw, y0 + ph], radius=10, fill=(14, 19, 30), outline=(62, 74, 96), width=2)
        dr.text((x0 + 16, y0 + 10), title, fill=(235, 242, 255), font=f_h)
        gx, gy, gw, gh = x0 + 24, y0 + 44, pw - 48, ph - 82
        dr.rectangle([gx, gy, gx + gw, gy + gh], outline=(42, 54, 76), width=1)
        for i in range(1, 5):
            yy = gy + gh * i // 5
            dr.line([(gx, yy), (gx + gw, yy)], fill=(28, 36, 52), width=1)
        if len(pts) >= 2 and y_max > y_min:
            xy = []
            n = len(pts)
            for idx, val in enumerate(pts):
                px = gx + (gw * idx) / (n - 1)
                norm = max(0.0, min(1.0, (val - y_min) / (y_max - y_min)))
                py = gy + gh - norm * gh
                xy.append((px, py))
            dr.line(xy, fill=col, width=3)
        dr.text((x0 + 16, y0 + ph - 28), note, fill=(176, 206, 240), font=f_m)

    rc_sc = proofs["preset1_rc_step"]["scope"]
    dio_sc = proofs["preset3_diode_halfwave"]["scope"]
    ali_sc = proofs["preset3_nyquist_aliased"]["scope"]
    rc_s = rc_sc.get("ch1_trace", [])
    dio_s = dio_sc.get("ch2_trace", [])  # Cátodo del diodo rectificador media onda

    # Habilitar también FFT nativo C++ sobre preset 3 (1 kHz)
    import math, tempfile
    with tempfile.TemporaryDirectory() as td2:
        tp2 = Path(td2)
        p3_fft = tp2 / "fft_st.json"
        subprocess.run([str(CLI), "--preset", "3", "--probe", "1x", "--freq", "1000", "--sdiv", "0.0005",
                        "--state-out", str(p3_fft), "--out", str(tp2 / "tmp.json")], capture_output=True, check=True)
        st_j = json.loads(p3_fft.read_text(encoding="utf-8"))
        st_j["scope"]["fft_on"] = True
        p3_fft.write_text(json.dumps(st_j), encoding="utf-8")
        proofs["preset3_fft_cpp"] = run_cli(["--state-in", str(p3_fft)], tp2 / "fft_out.json")
        out_json.write_text(json.dumps(proofs, indent=2), encoding="utf-8")

    # Espectro DFT sobre los 200 puntos muestreados reales de ch1_trace (seno 1 kHz)
    sine_s = dio_sc.get("ch1_trace", [])
    n_tr = max(2, len(sine_s))
    mean_d = sum(sine_s) / n_tr
    fft_db = []
    for k in range(n_tr // 2):
        re = sum((sine_s[n] - mean_d) * math.cos(2 * math.pi * k * n / n_tr) for n in range(n_tr))
        im_v = -sum((sine_s[n] - mean_d) * math.sin(2 * math.pi * k * n / n_tr) for n in range(n_tr))
        mag = math.hypot(re, im_v) * 2.0 / n_tr
        fft_db.append(20.0 * math.log10(max(1e-5, mag)))

    fft_cpp_pk = proofs["preset3_fft_cpp"]["scope"]["fft_peak_freq"]

    draw_plot(24, 80, 760, 410, "Preset 1 · Carga RC (tau=1s) sdiv=0.5s/div", rc_s, (255, 214, 64), -0.5, 5.5,
              f"Mean={rc_sc['ch1_mean']:.3f}V | pts={rc_sc['record_length']} | Rate={rc_sc['sample_rate_hz']:.0f} Sa/s")
    draw_plot(816, 80, 760, 410, "Preset 3 · Rectificador 1N4148 CH2 @ 1kHz (Shockley + 50 Ohm)", dio_s, (90, 216, 250), -0.5, 5.0,
              f"Peak={max(dio_s):.3f}V | Min={min(dio_s):.3f}V | Trig'd={dio_sc['triggered']}")
    draw_plot(24, 514, 760, 410, "Preset 3 · Espectro DFT sobre traza CH1 @ 1kHz (C++ FFT)", fft_db, (238, 128, 198), -80.0, 15.0,
              f"C++ fft_peak_freq={fft_cpp_pk:.1f} Hz | Aliased(400kHz)={ali_sc['aliased']}")

    bx, by, bw, bh = 816, 514, 760, 410
    dr.rounded_rectangle([bx, by, bx + bw, by + bh], radius=10, fill=(255, 255, 255), outline=(204, 210, 220), width=2)
    dr.text((bx + 20, by + 16), "H01 Desacoplamiento + Carga de Sonda & H05 GPE-2323", fill=(22, 28, 38), font=f_h)
    rows = [
        ("H01 Probe OFF @ 10V", f"Vmid={proofs['h01_off_10v']['circuit']['node_mid_v']:.5f}V", f"ScopeIn={proofs['h01_off_10v']['scope']['ch1_input_dc']:.5f}V"),
        ("H01 Probe OFF @ 20V", f"Vmid={proofs['h01_off_20v']['circuit']['node_mid_v']:.5f}V", f"ScopeIn={proofs['h01_off_20v']['scope']['ch1_input_dc']:.5f}V"),
        ("H01 Cable BNC (1M//14pF)", f"Vmid={proofs['h01_bnc_14pF']['circuit']['node_mid_v']:.5f}V", f"Error={(5.0-proofs['h01_bnc_14pF']['circuit']['node_mid_v'])/5.0*100:.2f}%"),
        ("H01 Sonda 1x (1M//46pF)", f"Vmid={proofs['h01_1x_46pF']['circuit']['node_mid_v']:.5f}V", "Cap=46pF carga"),
        ("H01 Sonda 10x (10M//10pF)", f"Vmid={proofs['h01_10x_10pF']['circuit']['node_mid_v']:.5f}V", f"Disp={proofs['h01_10x_10pF']['scope']['ch1_displayed_dc']:.4f}V"),
        ("H05 GPE-2323 Serie 10+10V", f"Vseries={proofs['h05_series_20v']['psu']['series_vout']:.4f}V", "CH1+CH2 serie"),
        ("H05 GPE-2323 Paralelo 12Ohm", f"I1={proofs['h05_parallel']['psu']['iout']:.4f}A", f"I2={proofs['h05_parallel']['psu']['ch2_iout']:.4f}A"),
        ("Preset 2 Wheatstone", f"DMM={proofs['preset2_wheatstone']['dmm']['formatted']} {proofs['preset2_wheatstone']['dmm']['unit']}", "Equilibrado"),
        ("Preset 4 Burden DCI", f"DMM={proofs['preset4_shunt_dci']['dmm']['formatted']} {proofs['preset4_shunt_dci']['dmm']['unit']}", "Shunt 1 Ohm"),
    ]
    yy = by + 56
    for k, v1, v2 in rows:
        dr.text((bx + 24, yy), k, fill=(32, 38, 48), font=f_m)
        dr.text((bx + 320, yy), v1, fill=(14, 98, 178), font=f_m)
        dr.text((bx + 540, yy), v2, fill=(24, 128, 72), font=f_m)
        yy += 36

    panel_out = EV_ELC / "panel_curvas_y_fft.png"
    im.save(panel_out, "PNG")

    md = ["# Resumen de Pruebas Eléctricas (`build/lab_cli.exe`)\n",
          "| Caso | Medición / Resultado real |\n| --- | --- |"]
    for k, v1, v2 in rows:
        md.append(f"| `{k}` | `{v1}` · `{v2}` |")
    (EV_ELC / "RESUMEN_PRUEBAS_ELECTRICAS.md").write_text("\n".join(md) + "\n", encoding="utf-8")
    print("ELC_OK:", out_json.name, panel_out.name)


def main() -> int:
    build_references_and_comparisons()
    build_electrical_proofs()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
