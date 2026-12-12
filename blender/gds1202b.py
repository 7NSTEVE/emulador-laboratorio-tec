"""Reconstrucción 3D de alta fidelidad del osciloscopio GW Instek GDS-1202B.
Dimensiones verificadas: 384 x 208 x 127.3 mm (ficha oficial GW Instek GDS-1000B).
Fiel a IMG_0073, IMG_0082, IMG_0085, IMG_0088:
  - Carátula UV 4K en bezel, panel de controles y bahía inferior
  - 7 softkeys inferiores + HARDCOPY + 5 softkeys laterales + MENU OFF + OPTION
  - Perillas estriadas gris claro (no negro) con 72 estrías, tapas claras y marcas oscuras
  - Teclas translúcidas iluminadas CH1, CH2, Autoset (azul), Run/Stop (verde)
  - Puerto USB metálico, terminales 2V/GND de compensación, 3 BNCs mecanizados
  - Sonda CH1 interactiva (PROBE_PIVOT) con conector moldeado + anillo rosa
"""
import bpy, math, os
from mathutils import Vector
from materials import (
    make_mat, textured_panel_mat, glass_mat, screen_mat,
    box, front_panel_plate, cyl_y, cyl_z, text_decal, cable,
    fluted_knob, bnc_connector, parent_children, empty, dust_mat
)

def build_gds1202b(tex_dir, screen_png, scope_x=-0.10, scope_y=0.16):
    BW, BH, BD = 0.384, 0.208, 0.1273
    FRONT_Y = scope_y - BD / 2
    BODY_Z = 0.012 + BH / 2
    FY = FRONT_Y - 0.004

    M = {
        'beige':      make_mat("gds_beige", (0.455, 0.425, 0.352), 0.48, noise_rough=True, grain=640, smudge=0.35, color_var=0.12, coat=0.06, wear_edges=0.45),
        'beige_p':    make_mat("gds_beige_p", (0.505, 0.475, 0.402), 0.44, noise_rough=True, grain=680, smudge=0.25, coat=0.08),
        'bezel_d':    make_mat("gds_bezel_d", (0.048, 0.050, 0.055), 0.36, noise_rough=True, grain=600, smudge=0.25, wear_edges=0.50),
        'btn_dark':   make_mat("gds_btn_dark", (0.068, 0.070, 0.076), 0.36, noise_rough=True, grain=700, coat=0.10),
        'btn_light':  make_mat("gds_btn_light", (0.52, 0.52, 0.50), 0.40, noise_rough=True, grain=750),
        'knob_light': make_mat("gds_knob_light", (0.72, 0.72, 0.70), 0.52, noise_rough=True, bump=0.35, grain=900, smudge=0.28),  # s56: gris claro como nativo IMG_0069 (antes 0.38 oscuro)
        'knob_cap':   make_mat("gds_knob_cap", (0.56, 0.56, 0.54), 0.34, noise_rough=True, grain=850),
        'ink':        make_mat("gds_ink", (0.07, 0.07, 0.075), 0.55),
        'white':      make_mat("gds_white", (0.92, 0.92, 0.90), 0.50),
        'metal':      make_mat("gds_metal", (0.72, 0.73, 0.75), 0.22, metallic=1.0),
        'hole':       make_mat("gds_hole", (0.025, 0.025, 0.028), 0.90),
        'blue_lit':   make_mat("gds_blue_lit", (0.12, 0.34, 0.72), 0.28, emission=(0.12, 0.36, 0.85), emission_strength=0.26, coat=0.2),
        'green_lit':  make_mat("gds_green_lit", (0.28, 0.78, 0.22), 0.28, emission=(0.24, 0.80, 0.20), emission_strength=0.30, coat=0.2),
        'ch1_lit':    make_mat("gds_ch1_lit", (0.94, 0.84, 0.26), 0.28, emission=(0.95, 0.84, 0.24), emission_strength=0.28, coat=0.15),
        'ch2_lit':    make_mat("gds_ch2_lit", (0.30, 0.78, 0.94), 0.28, emission=(0.28, 0.78, 0.96), emission_strength=0.28, coat=0.15),
        'red_btn':    make_mat("gds_red_btn", (0.78, 0.26, 0.26), 0.36),
        'purp_btn':   make_mat("gds_purp_btn", (0.38, 0.28, 0.66), 0.36),
        'pink':       make_mat("gds_pink", (0.86, 0.42, 0.56), 0.40),
        'cable_k':    make_mat("gds_cable_k", (0.020, 0.020, 0.022), 0.34, noise_rough=True, grain=650, coat=0.12),
    }

    objs = []
    # Carcasa principal + rejillas laterales con ranura real
    objs.append(box("GDS1202B_CARCASA", (scope_x, scope_y, BODY_Z), (BW, BD, BH), M['beige'], bevel=0.008))
    _polvo = dust_mat("polvo_gds")
    objs.append(box("GDS_POLVO_TAPA", (scope_x, scope_y + 0.008, BODY_Z + BH / 2 + 0.0004), (BW * 0.82, BD * 0.72, 0.0006), _polvo, bevel=0.0))
    for sx in (-1, 1):
        objs.append(box(f"VENT_POLVO_TSUP_{sx}", (scope_x + sx * (BW / 2 + 0.0002), scope_y + 0.010, 0.180), (0.0012, 0.090, 0.0025), _polvo, bevel=0.0004))
        for _ey in (-0.046, 0.046):
            objs.append(box(f"VENT_POLVO_ESQ_{sx}_{_ey}", (scope_x + sx * (BW / 2 + 0.0002), scope_y + 0.010 + _ey, 0.115), (0.0012, 0.0020, 0.130), _polvo, bevel=0.0004))
    # Fondo rehundido de rejillas laterales reales (sin cajas sueltas de polvo)
    for sx in (-1, 1):
        objs.append(box(f"VENT_FONDO_{sx}", (scope_x + sx * (BW / 2 - 0.001), scope_y + 0.010, 0.115), (0.002, 0.095, 0.135), M['hole'], bevel=0.001))
        # Cavidad profunda tras las ranuras: fondo interior oscuro + lecho de polvo en su base
        objs.append(box(f"VENT_CAVIDAD_{sx}", (scope_x + sx * (BW / 2 - 0.006), scope_y + 0.010, 0.115), (0.002, 0.090, 0.130), M['hole'], bevel=0.001))
        objs.append(box(f"VENT_POLVO_FONDO_{sx}", (scope_x + sx * (BW / 2 - 0.003), scope_y + 0.010, 0.052), (0.004, 0.088, 0.0018), _polvo, bevel=0.0004))
        for _ey in (-0.040, 0.040):
            bpy.ops.mesh.primitive_ico_sphere_add(subdivisions=2, radius=0.004, location=(scope_x + sx * (BW / 2 - 0.002), scope_y + 0.010 + _ey, 0.053))
            _vpile = bpy.context.active_object; _vpile.name = f"VENT_POLVO_ESQ_{sx}_{_ey}"
            _vpile.scale = (0.5, 1.0, 0.35)
            bpy.ops.object.transform_apply(location=False, rotation=False, scale=True)
            _vpile.data.materials.append(_polvo)
            objs.append(_vpile)
    for i in range(6):
        objs.append(box(f"VENT_L_{i}", (scope_x - BW / 2 - 0.0008, scope_y + 0.010, 0.056 + i * 0.022), (0.0028, 0.084, 0.0065), M['hole'], bevel=0.0008))
        objs.append(box(f"VENT_R_{i}", (scope_x + BW / 2 + 0.0008, scope_y + 0.010, 0.056 + i * 0.022), (0.0028, 0.084, 0.0065), M['hole'], bevel=0.0008))
        objs.append(box(f"VENT_POLVO_L_{i}", (scope_x - BW / 2 - 0.0002, scope_y + 0.010, 0.056 + i * 0.022 - 0.0045), (0.0012, 0.084, 0.0020), _polvo, bevel=0.0004))
        objs.append(box(f"VENT_POLVO_R_{i}", (scope_x + BW / 2 + 0.0002, scope_y + 0.010, 0.056 + i * 0.022 - 0.0045), (0.0012, 0.084, 0.0020), _polvo, bevel=0.0004))

    # Patas delanteras esculpidas y asidero trasero (bail)
    for sx in (-1, 1):
        objs.append(box(f"GDS_PATA_{sx}", (scope_x + sx * 0.145, scope_y - 0.044, 0.006), (0.024, 0.024, 0.012), M['beige_p'], bevel=0.002))
        objs.append(box(f"GDS_BAIL_ARM_{sx}", (scope_x + sx * 0.178, scope_y + 0.055, 0.048), (0.009, 0.018, 0.096), M['knob_cap'], bevel=0.002))
    objs.append(box("GDS_BAIL_BAR", (scope_x, scope_y + 0.058, 0.004), (0.365, 0.014, 0.008), M['knob_cap'], bevel=0.002))
    for _sx in (-1, 1):
        bpy.ops.mesh.primitive_ico_sphere_add(subdivisions=2, radius=0.007, location=(scope_x + _sx * 0.178, scope_y + 0.055, 0.003))
        _bpile = bpy.context.active_object; _bpile.name = f"BAIL_POLVO_{_sx}"
        _bpile.scale = (1.0, 0.8, 0.3)
        bpy.ops.object.transform_apply(location=False, rotation=False, scale=True)
        _bpile.data.materials.append(_polvo)
        objs.append(_bpile)

    # Junta oscura perimetral + panel base
    objs.append(box("PANEL_JUNTA", (scope_x, FRONT_Y + 0.0004, BODY_Z), (BW - 0.002, 0.002, BH - 0.002), M['hole'], bevel=0.0))
    objs.append(box("PANEL_POLVO_INF", (scope_x, FRONT_Y - 0.0049, 0.014), (BW - 0.02, 0.0008, 0.003), _polvo, bevel=0.0004))

    # --- Bezel izquierdo con serigrafía UV 4K (228 x 170 mm)
    bezel_w, bezel_h = 0.228, 0.170
    bezel_cx = scope_x - BW / 2 + bezel_w / 2
    bezel_cz = BODY_Z + 0.016
    bezel_mat = textured_panel_mat("GDS_BEZEL_UV", os.path.join(tex_dir, "gds1202b_bezel.png"), rough=0.38, bump=0.10)
    objs.append(front_panel_plate("BEZEL", bezel_cx, FY, bezel_cz, bezel_w, bezel_h, 0.009, bezel_mat, bevel=0.0045))  # s56: borde redondeado mayor (QA Frijol)
    # Polvo acumulado en esquinas inferiores del bezel (gravedad)
    for _sx in (-1, 1):
        objs.append(box(f"BEZEL_POLVO_ESQ_{_sx}", (bezel_cx + _sx * (bezel_w / 2 - 0.008), FY - 0.0049, bezel_cz - bezel_h / 2 + 0.004),
                        (0.014, 0.0008, 0.005), _polvo, bevel=0.0004))
    objs.append(box("BEZEL_POLVO_INF", (bezel_cx, FY - 0.0049, bezel_cz - bezel_h / 2 + 0.002),
                    (bezel_w - 0.03, 0.0008, 0.003), _polvo, bevel=0.0004))

    # --- Pantalla LCD 7" (154 x 93 mm) + marco rebajado + cristal anti-reflejo
    scr_w, scr_h = 0.154, 0.093
    scr_cx, scr_cz = bezel_cx - 0.016, bezel_cz - 0.002
    # Marco REBAJADO: cuatro cejas, no una placa maciza. Una placa entera
    # tapaba el LCD (el plano quedaba 0.25 mm por detrás de su cara frontal y
    # la pantalla se renderizaba como un panel gris vacío).
    _mz = FY - 0.0046
    objs.append(box("PANTALLA_MARCO_SUP", (scr_cx, _mz, scr_cz + scr_h / 2 + 0.002), (scr_w + 0.008, 0.0022, 0.004), M['hole'], bevel=0.0008))
    objs.append(box("PANTALLA_MARCO_INF", (scr_cx, _mz, scr_cz - scr_h / 2 - 0.002), (scr_w + 0.008, 0.0022, 0.004), M['hole'], bevel=0.0008))
    objs.append(box("PANTALLA_MARCO_IZQ", (scr_cx - scr_w / 2 - 0.002, _mz, scr_cz), (0.004, 0.0022, scr_h + 0.008), M['hole'], bevel=0.0008))
    objs.append(box("PANTALLA_MARCO_DER", (scr_cx + scr_w / 2 + 0.002, _mz, scr_cz), (0.004, 0.0022, scr_h + 0.008), M['hole'], bevel=0.0008))
    # Polvo en las esquinas internas del marco del LCD
    for _sx in (-1, 1):
        for _sz in (-1, 1):
            objs.append(box(f"PANTALLA_POLVO_ESQ_{_sx}_{_sz}", (scr_cx + _sx * (scr_w / 2 - 0.003), _mz - 0.0006, scr_cz + _sz * (scr_h / 2 - 0.003)),
                            (0.005, 0.0008, 0.004), _polvo, bevel=0.0004))
    objs.append(box("PANTALLA_POLVO_INF", (scr_cx, _mz - 0.0006, scr_cz - scr_h / 2 + 0.002), (scr_w - 0.01, 0.0008, 0.003), _polvo, bevel=0.0004))

    _scr_mat = screen_mat("PANTALLA_5V_MAT", screen_png, strength=1.8)  # s52: menos fondo emitido (esquinas med 65 vs foto 31-37)
    bpy.ops.mesh.primitive_plane_add(size=1.0, location=(scr_cx, FY - 0.0052, scr_cz), rotation=(math.pi / 2, 0, 0))
    scr5 = bpy.context.active_object
    scr5.name = "PANTALLA_5V"
    scr5.dimensions = (scr_w, scr_h, 0)
    bpy.ops.object.transform_apply(location=False, rotation=False, scale=True)
    scr5.data.materials.append(_scr_mat)
    objs.append(scr5)

    _glass = glass_mat("PANTALLA_CRISTAL_MAT", rough=0.055, smudge=0.9)  # s47/s49: sigmaMAD foto 14.8; esquina lavada por reflejo (med 107)
    bpy.ops.mesh.primitive_plane_add(size=1.0, location=(scr_cx, FY - 0.0062, scr_cz), rotation=(math.pi / 2, 0, 0))
    _gl_o = bpy.context.active_object; _gl_o.name = "PANTALLA_CRISTAL"
    _gl_o.dimensions = (scr_w + 0.002, scr_h + 0.002, 0)
    bpy.ops.object.transform_apply(location=False, rotation=False, scale=True)
    _gl_o.data.materials.append(_glass)
    objs.append(_gl_o)

    # 7 softkeys inferiores (rectángulos redondeados fieles a foto oficial GDS-1202B)
    for i in range(7):
        sx = scr_cx - scr_w / 2 + 0.0125 + i * (scr_w - 0.025) / 6.0
        b = box(f"SOFTKEY_{i}", (sx, FY - 0.0058, scr_cz - scr_h / 2 - 0.019),
                (0.0155, 0.0050, 0.0068), M['btn_light'], bevel=0.0018)
        objs.append(b)

    # Columna derecha del bezel: HARDCOPY + 5 softkeys grandes + MENU OFF + OPTION
    rx = bezel_cx + 0.0915
    objs.append(cyl_y("BTN_HARDCOPY", (rx, FY - 0.0058, bezel_cz + 0.056), 0.0040, 0.0045, M['btn_light'], verts=24, bevel=0.0008))
    for i in range(5):
        rz = bezel_cz + 0.036 - i * 0.0165
        objs.append(cyl_y(f"SOFTKEY_R_{i}", (rx, FY - 0.0058, rz), 0.0052, 0.0048, M['btn_light'], verts=28, bevel=0.0009))
    objs.append(cyl_y("BTN_MENU_OFF", (rx, FY - 0.0058, bezel_cz - 0.049), 0.0040, 0.0045, M['btn_light'], verts=24, bevel=0.0008))
    objs.append(cyl_y("BTN_OPTION", (rx, FY - 0.0058, bezel_cz - 0.066), 0.0040, 0.0045, M['btn_light'], verts=24, bevel=0.0008))

    # --- Panel derecho de controles UV 4K (156 x 170 mm)
    pan_w = BW - bezel_w
    pan_cx = bezel_cx + bezel_w / 2 + pan_w / 2
    pan_mat = textured_panel_mat("GDS_PANEL_UV", os.path.join(tex_dir, "gds1202b_panel.png"), rough=0.45, bump=0.08)
    objs.append(front_panel_plate("PANEL_DERECHO", pan_cx, FY + 0.001, bezel_cz, pan_w, bezel_h, 0.006, pan_mat, bevel=0.0015))

    # Coordenadas relativas al borde izquierdo del panel derecho
    px0 = pan_cx - pan_w / 2
    pz_top = bezel_cz + bezel_h / 2

    def pbtn(name, rx_mm, rz_mm, w_mm=20.0, h_mm=10.5, mat=None, label=None, text_mat=None, tsz=0.0036):
        wx = px0 + rx_mm / 1000.0
        wz = pz_top - rz_mm / 1000.0
        o = box(name, (wx, FY - 0.0038, wz), (w_mm / 1000.0, 0.0055, h_mm / 1000.0), mat or M['btn_dark'], bevel=0.0022)
        objs.append(o)
        if label:
            objs.append(text_decal(name + "_lbl", label, tsz, (wx, FY - 0.0068, wz), text_mat or M['white']))
        return o

    def prbtn(name, rx_mm, rz_mm, r_mm=5.2, mat=None, label=None, text_mat=None, tsz=0.0048):
        wx = px0 + rx_mm / 1000.0
        wz = pz_top - rz_mm / 1000.0
        o = cyl_y(name, (wx, FY - 0.0038, wz), r_mm / 1000.0, 0.0055, mat or M['btn_dark'], verts=28, bevel=0.0010)
        objs.append(o)
        if label:
            objs.append(text_decal(name + "_lbl", label, tsz, (wx, FY - 0.0068, wz), text_mat or M['white'], bold=True))
        return o

    def pknob(name, rx_mm, rz_mm, r_mm=11.0, depth_mm=15.0, fluting=64):
        wx = px0 + rx_mm / 1000.0
        wz = pz_top - rz_mm / 1000.0
        k = fluted_knob(name, (wx, FY - 0.007, wz), r_mm / 1000.0, depth_mm / 1000.0,
                        M['knob_light'], M['knob_cap'], M['ink'], fluting=max(48, fluting))
        objs.append(k)
        return k

    # VARIABLE + Select
    pknob("KNOB_VARIABLE", 13.0, 17.0, 11.5, 16.0)
    pbtn("BTN_Select", 13.0, 41.0, 13.5, 8.5, M['btn_light'], "Select", M['ink'], 0.0030)

    # Grupo superior 8 teclas oscuras (Measure..Utility) + columna derecha (Autoset..Default)
    for i, lab in enumerate(("Measure", "Cursor", "APP", "Acquire")):
        pbtn("BTN_" + lab, 44.0 + i * 23.0, 12.0, 18.5, 10.5, M['btn_dark'], lab, M['white'], 0.0035)
    for i, lab in enumerate(("Display", "Help", "SaveRecall", "Utility")):
        pbtn("BTN_" + lab, 44.0 + i * 23.0, 25.0, 18.5, 10.5, M['btn_dark'], lab, M['white'], 0.0033)

    pbtn("BTN_Autoset", 141.0, 12.0, 20.0, 10.5, M['blue_lit'], "Autoset", M['white'], 0.0036)
    pbtn("BTN_RunStop", 141.0, 25.5, 20.0, 10.5, M['green_lit'], "Run/Stop", M['ink'], 0.0034)
    pbtn("BTN_Single", 141.0, 39.0, 20.0, 10.5, M['btn_light'], "Single", M['ink'], 0.0035)
    pbtn("BTN_Default", 141.0, 52.5, 20.0, 10.5, M['btn_light'], "Default", M['ink'], 0.0035)

    # HORIZONTAL (flechas < >, Search, Set/Clear, POSITION knob, Zoom, Play/Pause, SCALE knob)
    pbtn("BTN_H_Left", 36.0, 51.0, 11.5, 8.0, M['btn_light'], "<-", M['ink'], 0.0038)
    pbtn("BTN_H_Right", 58.0, 51.0, 11.5, 8.0, M['btn_light'], "->", M['ink'], 0.0038)
    pbtn("BTN_Search", 47.0, 44.5, 13.0, 7.8, M['btn_light'], "Search", M['ink'], 0.0029)
    pbtn("BTN_SetClear", 47.0, 58.0, 13.0, 7.8, M['btn_light'], "Set/Clear", M['ink'], 0.0026)
    pknob("KNOB_HPOS", 74.0, 51.0, 8.5, 14.0)
    pbtn("BTN_Zoom", 90.0, 45.0, 12.5, 7.8, M['btn_light'], "Zoom", M['ink'], 0.0029)
    pbtn("BTN_PlayPause", 90.0, 57.5, 12.5, 7.8, M['btn_light'], ">/||", M['ink'], 0.0029)
    pknob("KNOB_HSCALE", 109.0, 52.0, 12.5, 16.5, fluting=64)

    # VERTICAL (POSITION x2, M/R/B, CH1 amarillo / CH2 cian iluminados, SCALE x2)
    pknob("KNOB_VPOS1", 20.0, 89.0, 8.8, 14.0, fluting=64)
    pknob("KNOB_VPOS2", 74.0, 89.0, 8.8, 14.0, fluting=64)
    prbtn("BTN_MATH", 47.0, 85.0, 5.2, M['red_btn'], "M", M['white'])
    prbtn("BTN_REF_R", 47.0, 97.5, 5.2, M['btn_light'], "R", M['ink'])
    prbtn("BTN_BUS_B", 47.0, 110.5, 5.2, M['purp_btn'], "B", M['white'])
    pbtn("BTN_CH1", 20.0, 113.0, 17.5, 11.0, M['ch1_lit'], "CH1", M['ink'], 0.0040)
    pbtn("BTN_CH2", 74.0, 113.0, 17.5, 11.0, M['ch2_lit'], "CH2", M['ink'], 0.0040)
    pknob("KNOB_CH1_SCALE", 20.0, 144.5, 12.5, 16.5, fluting=64)
    pknob("KNOB_CH2_SCALE", 74.0, 144.5, 12.5, 16.5, fluting=64)

    # TRIGGER (LEVEL knob + Menu / 50% / Force-Trig)
    pknob("KNOB_TRIGGER", 141.0, 86.0, 10.5, 15.0, fluting=64)
    pbtn("BTN_TR_Menu", 141.0, 113.0, 19.0, 10.0, M['btn_dark'], "Menu", M['white'], 0.0034)
    pbtn("BTN_TR_50", 141.0, 129.0, 19.0, 10.0, M['btn_dark'], "50%", M['white'], 0.0034)
    pbtn("BTN_TR_Force", 141.0, 145.0, 19.0, 10.0, M['btn_dark'], "Force-Trig", M['white'], 0.0030)

    # --- Bahía inferior UV 4K (384 x 38 mm): POWER, USB, 2V Comp, 3 BNCs
    low_h = 0.038
    low_cz = 0.012 + low_h / 2
    low_mat = textured_panel_mat("GDS_LOWER_UV", os.path.join(tex_dir, "gds1202b_lower.png"), rough=0.45, bump=0.07)
    objs.append(front_panel_plate("PANEL_INF", scope_x, FY + 0.001, low_cz, BW - 0.004, low_h, 0.006, low_mat, bevel=0.0015))

    # Inserto azul marino POWER limpio (malla convexa limpia sin solapamiento coplanar ni mancha inferior izq)
    px_pwr = scope_x - BW / 2 + 0.044
    _lx = scope_x - BW / 2
    _navy_pwr = make_mat("gds_power_navy", (0.10, 0.17, 0.30), 0.38, noise_rough=True, grain=700)
    objs.append(box("POWER_INSERTO", (_lx + 0.062, FY - 0.0024, low_cz), (0.106, 0.0022, 0.029), _navy_pwr, bevel=0.0025))
    objs.append(text_decal("TXT_POWER", "POWER", 0.0042, (_lx + 0.078, FY - 0.0038, low_cz + 0.006), M['white'], bold=True))
    objs.append(text_decal("TXT_POWER_IO", "I   O", 0.0030, (_lx + 0.080, FY - 0.0038, low_cz - 0.005), M['white']))
    objs.append(cyl_y("POWER_POZO", (px_pwr, FY - 0.0026, low_cz), 0.0115, 0.0026, M['metal'], verts=48))
    objs.append(cyl_y("POWER", (px_pwr, FY - 0.0046, low_cz), 0.0086, 0.0065, M['knob_light'], verts=48, bevel=0.0008))

    # Puerto USB Type-A metálico + 2V comp lugs
    px_usb = scope_x - BW / 2 + 0.128
    objs.append(box("USB_SHELL", (px_usb, FY - 0.0028, low_cz), (0.0075, 0.004, 0.0145), M['metal'], bevel=0.0005))
    objs.append(box("USB_CAV", (px_usb, FY - 0.0042, low_cz), (0.0052, 0.002, 0.0115), M['hole'], bevel=0.0002))
    objs.append(box("USB_POLVO_INF", (px_usb, FY - 0.0046, low_cz - 0.004), (0.0045, 0.0008, 0.002), _polvo, bevel=0.0003))
    objs.append(box("USB_TONGUE", (px_usb + 0.001, FY - 0.0040, low_cz), (0.0018, 0.003, 0.010), M['btn_light'], bevel=0.0002))
    objs.append(box("USB_POLVO_INF", (px_usb, FY - 0.0044, low_cz - 0.004), (0.005, 0.0008, 0.002), _polvo, bevel=0.0003))
    px_comp = scope_x - BW / 2 + 0.150
    objs.append(box("COMP_SLOT", (px_comp, FY - 0.0025, low_cz), (0.0085, 0.003, 0.017), M['hole'], bevel=0.0004))
    objs.append(box("COMP_LUG_2V", (px_comp, FY - 0.0045, low_cz + 0.0045), (0.0045, 0.005, 0.0012), M['metal'], bevel=0.0002))
    objs.append(box("COMP_LUG_GND", (px_comp, FY - 0.0045, low_cz - 0.0045), (0.0045, 0.005, 0.0012), M['metal'], bevel=0.0002))
    objs.append(box("COMP_POLVO_INF", (px_comp, FY - 0.0049, low_cz - 0.007), (0.007, 0.0008, 0.002), _polvo, bevel=0.0003))
    # Escurrimiento de polvo bajo USB y terminales de compensación (gravedad)
    objs.append(box("USB_POLVO_CHORRO", (px_usb, FY - 0.0049, low_cz - 0.012), (0.004, 0.0008, 0.012), _polvo, bevel=0.0003))
    objs.append(box("COMP_POLVO_CHORRO", (px_comp, FY - 0.0049, low_cz - 0.014), (0.005, 0.0008, 0.010), _polvo, bevel=0.0003))

    # Conectores BNC detallados: CH1, CH2, EXT TRIG
    bnc_ch1_x = scope_x - BW / 2 + 0.220
    bnc_ch2_x = scope_x - BW / 2 + 0.270
    bnc_ext_x = scope_x - BW / 2 + 0.346
    for nm, bx in (("BNC_CH1", bnc_ch1_x), ("BNC_CH2", bnc_ch2_x), ("BNC_EXT", bnc_ext_x)):
        objs += bnc_connector(nm, (bx, FY - 0.0035, low_cz - 0.002), M['metal'], M['hole'])
        # Escurrimiento de polvo bajo cada BNC horizontal
        objs.append(box(nm + "_polvo_chorro", (bx, FY - 0.0048, low_cz - 0.014), (0.0040, 0.0008, 0.012), _polvo, bevel=0.0003))

    # Inclinación real de trabajo (-9.2°) pivotada en fila BNC
    tilt_piv = empty("SCOPE_TILT", (scope_x, FRONT_Y - 0.011, low_cz - 0.002))
    parent_children(tilt_piv, objs)
    tilt_piv.rotation_euler = (-0.16, 0, 0)

    # --- Sonda CH1 interactiva (PROBE_PIVOT) + conector moldeado con anillo rosa
    bnc_pt = Vector((bnc_ch1_x, FY - 0.016, low_cz - 0.002))
    probe_piv = empty("PROBE_PIVOT")
    pparts = []
    pparts.append(cyl_y("SONDA_PLUG", (0.0, -0.016, 0.0), 0.0088, 0.032, M['btn_dark'], verts=28, bevel=0.001))
    pparts.append(cyl_y("SONDA_BOOT", (0.0, -0.036, 0.0), 0.0055, 0.018, M['cable_k'], verts=24))
    bpy.ops.mesh.primitive_torus_add(major_radius=0.0090, minor_radius=0.0016, major_segments=24, minor_segments=8,
                                     location=(0, -0.025, 0), rotation=(math.pi / 2, 0, 0))
    ring1 = bpy.context.active_object; ring1.name = "SONDA_ANILLO"; ring1.data.materials.append(M['pink']); pparts.append(ring1)

    plug10 = cyl_y("SONDA_PLUG_10X", (0.0, -0.016, 0.0), 0.0096, 0.034, M['btn_dark'], verts=28)
    plug10.hide_render = True
    pparts.append(plug10)
    bpy.ops.mesh.primitive_torus_add(major_radius=0.0098, minor_radius=0.0016, major_segments=24, minor_segments=8,
                                     location=(0, -0.025, 0), rotation=(math.pi / 2, 0, 0))
    ring10 = bpy.context.active_object; ring10.name = "SONDA_ANILLO_10X"; ring10.data.materials.append(M['btn_dark']); ring10.hide_render = True
    pparts.append(ring10)

    pparts.append(cable("SONDA_CABLE", [(0, -0.044, 0), (0.09, -0.09, -0.015), (0.20, -0.04, -0.018), (0.315, -0.006, -0.013)], M['cable_k']))
    # Cuerpo completo de sonda con gancho retráctil realista (hook grabber) + manga de agarre + anillo rosa
    tip_body = cyl_y("SONDA_PUNTA", (0.326, -0.012, -0.012), 0.0036, 0.036, M['btn_dark'], verts=20, bevel=0.0006)
    tip_body.rotation_euler = (math.pi / 2 - 0.48, 0, 0)
    pparts.append(tip_body)
    tip_collar = cyl_y("SONDA_COLLAR", (0.326, -0.016, -0.016), 0.0044, 0.010, M['knob_cap'], verts=20)
    tip_collar.rotation_euler = (math.pi / 2 - 0.48, 0, 0)
    pparts.append(tip_collar)
    tip_nose = cyl_y("SONDA_HOOK", (0.326, -0.024, -0.024), 0.0014, 0.014, M['metal'], verts=16)
    tip_nose.rotation_euler = (math.pi / 2 - 0.48, 0, 0)
    pparts.append(tip_nose)
    parent_children(probe_piv, pparts)
    probe_piv.location = tuple(bnc_pt)

    # Sonda fija CH2 con anillo rosa y caída natural sobre el mesón
    ch2_pt = Vector((bnc_ch2_x, FY - 0.016, low_cz - 0.002))
    cyl_y("SONDA_CH2_PLUG", (ch2_pt.x, ch2_pt.y - 0.016, ch2_pt.z), 0.0088, 0.032, M['btn_dark'], verts=28)
    cyl_y("SONDA_CH2_BOOT", (ch2_pt.x, ch2_pt.y - 0.036, ch2_pt.z), 0.0055, 0.018, M['cable_k'], verts=24)
    bpy.ops.mesh.primitive_torus_add(major_radius=0.0090, minor_radius=0.0016, major_segments=24, minor_segments=8,
                                     location=(ch2_pt.x, ch2_pt.y - 0.025, ch2_pt.z), rotation=(math.pi / 2, 0, 0))
    ring2 = bpy.context.active_object; ring2.name = "SONDA_CH2_ANILLO"; ring2.data.materials.append(M['pink'])
    cable("SONDA_CH2", [(ch2_pt.x, ch2_pt.y - 0.044, ch2_pt.z), (ch2_pt.x + 0.04, ch2_pt.y - 0.14, 0.010),
                        (ch2_pt.x + 0.02, -0.15, 0.003), (ch2_pt.x - 0.05, -0.26, 0.003)], M['cable_k'])

    bpy.context.view_layer.update()
    panel_normal = (tilt_piv.matrix_world.to_3x3() @ Vector((0.0, -1.0, 0.0))).normalized()
    b1_obj = bpy.data.objects.get("BNC_CH1_barrel")
    b2_obj = bpy.data.objects.get("BNC_CH2_barrel")
    bnc_ch1_world = (b1_obj.matrix_world.translation + panel_normal * 0.010) if b1_obj else (
        tilt_piv.matrix_world @ Vector((0.0, 0.0, 0.0))
    )
    bnc_ch2_world = (b2_obj.matrix_world.translation + panel_normal * 0.010) if b2_obj else (
        bnc_ch1_world + Vector((0.05, 0.0, 0.0))
    )

    return {
        "tilt_piv": tilt_piv,
        "probe_piv": probe_piv,
        "pparts": pparts,
        "bnc_pt": bnc_pt,
        "bnc_ch1_world": bnc_ch1_world,
        "bnc_ch2_world": bnc_ch2_world,
        "panel_normal": panel_normal,
        "scr5": scr5,
    }
