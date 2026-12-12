"""Modelos 3D fotorrealistas para GDM-8341, Hantek HDG3000B, protoboard verde
doble con 3 bornes (verde/azul/amarillo) y mesón azul marino del TEC.
"""
import bpy, math, os
from mathutils import Vector
from materials import (
    make_mat, textured_panel_mat, glass_mat, screen_mat,
    box, front_panel_plate, top_plate, cyl_y, cyl_z, text_decal, cable,
    fluted_knob, bnc_connector, parent_children, empty, dust_mat
)

def build_gdm8341(tex_dir, dmm_png, loc=(0.52, 0.17, 0.004), rot=(-0.30, 0, -0.16)):
    """GW Instek GDM-8341 (265 x 107 x 302 mm) fiel a IMG_0164 / IMG_0166 / IMG_0169."""
    W, H, D = 0.265, 0.107, 0.302
    M = {
        'grey':      make_mat("gdm_grey", (0.48, 0.49, 0.49), 0.50, noise_rough=True, grain=640, smudge=0.25, wear_edges=0.40),
        'grey_lt':   make_mat("gdm_grey_lt", (0.64, 0.65, 0.63), 0.44, noise_rough=True, grain=700),
        'cream_btn': make_mat("gdm_btn_cream", (0.76, 0.75, 0.71), 0.42, noise_rough=True, grain=720),
        'blue_btn':  make_mat("gdm_shift", (0.06, 0.28, 0.84), 0.34, noise_rough=True, grain=700),
        'dark':      make_mat("gdm_dark", (0.045, 0.045, 0.050), 0.36, noise_rough=True, grain=650),
        'red_jack':  make_mat("gdm_red_jack", (0.66, 0.05, 0.05), 0.32),
        'plug_grey': make_mat("gdm_plug_grey", (0.70, 0.70, 0.68), 0.42, noise_rough=True, grain=650),
        'plug_red':  make_mat("gdm_plug_red", (0.72, 0.08, 0.08), 0.38, noise_rough=True, grain=650),
        'ink':       make_mat("gdm_ink", (0.07, 0.07, 0.08), 0.55),
        'white':     make_mat("gdm_white", (0.93, 0.93, 0.91), 0.50),
        'metal':     make_mat("gdm_metal", (0.72, 0.73, 0.75), 0.22, metallic=1.0),
        'cable_r':   make_mat("gdm_cable_r", (0.64, 0.045, 0.038), 0.36, noise_rough=True, grain=600),
        'cable_k':   make_mat("gdm_cable_k", (0.018, 0.018, 0.020), 0.34, noise_rough=True, grain=600),
    }
    parts = []
    # Carcasa principal + bota perimetral azul-gris redondeada (fiel a GDM-8341_01_0124.jpg)
    parts.append(box("GDM_CARCASA", (0, 0, H / 2), (W, D, H), M['grey'], bevel=0.008))
    bump_mat = make_mat("gdm_bumper_blue", (0.36, 0.44, 0.54), 0.56, noise_rough=True, grain=750)
    parts.append(box("GDM_BUMP_TOP", (0, -D * 0.42, H + 0.002), (W + 0.008, 0.044, 0.010), bump_mat, bevel=0.004))
    parts.append(box("GDM_BUMP_BOT", (0, -D * 0.42, 0.001), (W + 0.008, 0.044, 0.010), bump_mat, bevel=0.004))
    for sx in (-1, 1):
        parts.append(box(f"GDM_BUMP_S_{sx}", (sx * (W / 2 + 0.001), -D * 0.42, H / 2), (0.011, 0.044, H + 0.006), bump_mat, bevel=0.004))
    # Frente UV 4K
    FY = -D / 2 - 0.001
    front_mat = textured_panel_mat("GDM_FRONT_UV", os.path.join(tex_dir, "gdm8341_front.png"), rough=0.42, bump=0.07)
    parts.append(front_panel_plate("GDM_FRONTAL", 0.0, FY, H / 2, W - 0.008, H - 0.008, 0.004, front_mat, bevel=0.002))
    parts.append(box("GDM_POLVO_INF", (0.0, FY - 0.0026, 0.004), (W - 0.03, 0.0008, 0.003), dust_mat("polvo_gdm_inf"), bevel=0.0004))
    _polvo_gdm = dust_mat("polvo_gdm_frente")
    for _sx in (-1, 1):
        parts.append(box(f"GDM_POLVO_ESQ_{_sx}", (_sx * (W / 2 - 0.010), FY - 0.0026, 0.006), (0.016, 0.0008, 0.004), _polvo_gdm, bevel=0.0004))

    # Display VFD con marco oscuro + filtro purpúreo-cristal (altura calibrada bajo barra GW INSTEK)
    scr_cx, scr_cz = -0.029, 0.069
    scr_w, scr_h = 0.168, 0.032
    parts.append(box("GDM_DISPLAY_MARCO", (scr_cx, FY - 0.0018, scr_cz), (scr_w + 0.006, 0.002, scr_h + 0.005), M['dark'], bevel=0.001))
    _polvo_gdmlcd = dust_mat("polvo_gdm_lcd")
    for _sx in (-1, 1):
        for _sz in (-1, 1):
            parts.append(box("GDM_LCD_POLVO_ESQ", (scr_cx + _sx * (scr_w / 2 - 0.003), FY - 0.0028, scr_cz + _sz * (scr_h / 2 - 0.003)),
                             (0.005, 0.0008, 0.004), _polvo_gdmlcd, bevel=0.0004))
    _dmm_mat = screen_mat("GDM_PANTALLA_MAT", dmm_png, strength=1.8)  # s52: fondo emitido mas bajo
    bpy.ops.mesh.primitive_plane_add(size=1.0, location=(scr_cx, FY - 0.0032, scr_cz), rotation=(math.pi / 2, 0, 0))
    dmm_scr = bpy.context.active_object; dmm_scr.name = "GDM_PANTALLA"
    dmm_scr.dimensions = (scr_w, scr_h, 0)
    bpy.ops.object.transform_apply(location=False, rotation=False, scale=True)
    dmm_scr.data.materials.append(_dmm_mat)
    parts.append(dmm_scr)
    bpy.ops.mesh.primitive_plane_add(size=1.0, location=(scr_cx, FY - 0.0042, scr_cz), rotation=(math.pi / 2, 0, 0))
    _dgl = bpy.context.active_object; _dgl.name = "GDM_PANTALLA_CRISTAL"
    _dgl.dimensions = (scr_w + 0.001, scr_h + 0.001, 0)
    bpy.ops.object.transform_apply(location=False, rotation=False, scale=True)
    # s47: sigmaMAD foto 8.9 en esquina de cristal del GDM
    _dgl.data.materials.append(glass_mat("GDM_CRISTAL_MAT", rough=0.045, smudge=0.8, tint=(0.82, 0.70, 0.90)))
    parts.append(_dgl)

    # POWER en pozo circular
    parts.append(cyl_y("GDM_POWER_RING", (-0.111, FY - 0.0018, 0.036), 0.0095, 0.0025, M['grey_lt'], verts=28))
    parts.append(cyl_y("GDM_POWER", (-0.111, FY - 0.0035, 0.036), 0.0074, 0.005, M['cream_btn'], verts=28, bevel=0.0008))
    parts.append(box("GDM_POWER_POLVO_CHORRO", (-0.111, FY - 0.0026, 0.024), (0.004, 0.0008, 0.010), dust_mat("polvo_gdm_pwr"), bevel=0.0003))

    # 12 botones de doble leyenda (2 filas x 6)
    row1 = ["DCV", "ACV", "Ω/•))", "->|/⊣⊢", "Hz/P", "2ND"]
    row2 = ["REL", "MX/MN", "HOLD", "TRIG", "MENU", "SHIFT\nEXIT"]
    for i, lab in enumerate(row1):
        bx = -0.0905 + i * 0.0205
        parts.append(box(f"GDM_B1_{i}", (bx, FY - 0.0032, 0.042), (0.0155, 0.0045, 0.0105), M['cream_btn'], bevel=0.0020))
        parts.append(text_decal(f"GDM_L1_{i}", lab, 0.0032, (bx, FY - 0.0056, 0.042), M['ink'], bold=True))
    for i, lab in enumerate(row2):
        bx = -0.0905 + i * 0.0205
        is_sh = (i == 5)
        parts.append(box(f"GDM_B2_{i}", (bx, FY - 0.0032, 0.021), (0.0155, 0.0045, 0.0105),
                         M['blue_btn'] if is_sh else M['grey_lt'], bevel=0.0020))
        parts.append(text_decal(f"GDM_L2_{i}", lab, 0.0028 if is_sh else 0.0031,
                                (bx, FY - 0.0056, 0.021), M['white'] if is_sh else M['ink'], bold=True))

    # Pad direccional circular 4 vías + botón central Auto/Enter (fiel a IMG_0164)
    nav_cx, nav_cz = 0.044, 0.032
    parts.append(cyl_y("GDM_NAV_RING", (nav_cx, FY - 0.0025, nav_cz), 0.0195, 0.003, M['grey_lt'], verts=40, bevel=0.0006))
    for nm, dx, dz, sz in (("UP", 0, 0.0125, (0.011, 0.004, 0.007)), ("DN", 0, -0.0125, (0.011, 0.004, 0.007)),
                           ("LF", -0.0125, 0, (0.007, 0.004, 0.011)), ("RT", 0.0125, 0, (0.007, 0.004, 0.011))):
        parts.append(box("GDM_NAV_" + nm, (nav_cx + dx, FY - 0.0042, nav_cz + dz), sz, M['cream_btn'], bevel=0.0014))
    parts.append(cyl_y("GDM_AUTO_ENTER", (nav_cx, FY - 0.0048, nav_cz), 0.0072, 0.0045, M['cream_btn'], verts=28, bevel=0.0008))
    parts.append(text_decal("GDM_L_AUTO", "Auto\nEnter", 0.0025, (nav_cx, FY - 0.0072, nav_cz), M['ink'], bold=True))

    # 4 terminales de seguridad banana (2x2) + 2 plugs angulares insertados (negro + rojo)
    jacks = [
        ("GDM_J_V",    0.114, 0.080, M['red_jack']),
        ("GDM_J_MA",   0.092, 0.056, M['grey_lt']),
        ("GDM_J_COM",  0.114, 0.056, M['dark']),
        ("GDM_J_12A",  0.114, 0.032, M['red_jack']),
    ]
    for nm, jx, jz, jmat in jacks:
        parts.append(cyl_y(nm, (jx, FY - 0.0032, jz), 0.0076, 0.0062, jmat, verts=36, bevel=0.0012))
        parts.append(cyl_y(nm + "_collar", (jx, FY - 0.0058, jz), 0.0054, 0.0022, M['dark'], verts=28))
        parts.append(cyl_y(nm + "_in", (jx, FY - 0.0066, jz), 0.0034, 0.0022, M['metal'], verts=24))
    parts.append(box("GDM_LCD_POLVO_INF", (scr_cx, FY - 0.0028, scr_cz - scr_h / 2 + 0.002), (scr_w - 0.01, 0.0008, 0.003), _polvo_gdmlcd, bevel=0.0004))

    # Plugs angulares en VΩ y COM (fiel a IMG_0164)
    for nm, jx, jz, pmat in (("GDM_PLUG_R", 0.114, 0.080, M['plug_red']), ("GDM_PLUG_K", 0.114, 0.056, M['plug_grey'])):
        parts.append(cyl_y(nm + "_shroud", (jx, FY - 0.011, jz), 0.0066, 0.016, pmat, verts=28, bevel=0.0012))
        parts.append(box(nm + "_elbow", (jx + 0.008, FY - 0.019, jz - 0.004), (0.022, 0.010, 0.010), pmat, bevel=0.0022, rot=(0, -0.35, 0)))

    # Asidero (bail) redondeado con discos laterales estriados (fiel a GDM-8341_01_0124.jpg)
    for sx in (-1, 1):
        parts.append(cyl_z(f"GDM_HUB_{sx}", (sx * 0.137, 0.01, 0.055), 0.017, 0.010, bump_mat, verts=36, bevel=0.0012))
        arm = cyl_z(f"GDM_BAIL_{sx}", (sx * 0.137, -0.006, -0.004), 0.0068, 0.285, M['grey_lt'], verts=24, bevel=0.0015)
        arm.rotation_euler = (math.pi / 2 + 0.38, 0, 0)
        parts.append(arm)
    bar = cyl_z("GDM_BAIL_BAR", (0, -0.135, -0.056), 0.0072, 0.278, M['grey_lt'], verts=28, bevel=0.0015)
    bar.rotation_euler = (0, math.pi / 2, 0)
    parts.append(bar)

    piv = empty("GDM8341", (0, D / 2, 0))
    parent_children(piv, parts)
    piv.location = loc
    piv.rotation_euler = rot
    bpy.context.view_layer.update()

    # Use the actual metal inserts. The parent inverse includes a half-depth shift.
    contacts = {obj.name: obj.matrix_world.translation.copy() for obj in parts}
    tw = contacts["GDM_J_V_in"]
    maw = contacts["GDM_J_MA_in"]
    bw = contacts["GDM_J_COM_in"]
    n_w = (piv.matrix_world.to_3x3() @ Vector((0.0, -1.0, 0.0))).normalized()
    return {"piv": piv, "plug_r_world": tw, "plug_ma_world": maw, "plug_k_world": bw, "panel_normal": n_w}


def build_hantek_hdg3000b(tex_dir, hantek_png, loc=(-0.74, 0.26, 0.004), rot=(-0.06, 0, 0.30)):
    """Hantek HDG3000B (serie, 308 x 110 x 232 mm) fiel a IMG_0071 / IMG_0093."""
    W, H, D = 0.308, 0.110, 0.232
    FY = -D / 2
    M = {
        'body':    make_mat("hk_body", (0.055, 0.057, 0.062), 0.46, noise_rough=True, grain=640, smudge=0.22, wear_edges=0.50),
        'rubber':  make_mat("hk_rubber", (0.036, 0.038, 0.042), 0.62, noise_rough=True, bump=0.28, grain=820),
        'btn_d':   make_mat("hk_btn_d", (0.075, 0.078, 0.085), 0.38, noise_rough=True, grain=700),
        'btn_w':   make_mat("hk_btn_w", (0.78, 0.80, 0.82), 0.32, emission=(0.70, 0.80, 0.90), emission_strength=0.45),
        'green':   make_mat("hk_green", (0.12, 0.64, 0.24), 0.36, noise_rough=True, grain=700, coat=0.10),
        'metal':   make_mat("hk_metal", (0.72, 0.73, 0.75), 0.22, metallic=1.0),
        'hole':    make_mat("hk_hole", (0.02, 0.02, 0.024), 0.90),
        'ink':     make_mat("hk_ink", (0.07, 0.07, 0.08), 0.55),
        'white':   make_mat("hk_white", (0.93, 0.93, 0.91), 0.50),
        'yellow':  make_mat("hk_yellow", (0.92, 0.78, 0.14), 0.38),
        'g_ring':  make_mat("hk_g_ring", (0.22, 0.78, 0.28), 0.38),
    }
    hk = []
    hk.append(box("HK_CARCASA", (0, 0, H / 2), (W, D, H), M['body'], bevel=0.006))
    # Protectores de goma estilizados y ajustados en las 4 esquinas (sec 1.5, fiel a photo ref HDG3000B)
    for sx in (-1, 1):
        for sz in (0.012, H - 0.010):
            b = box(f"HK_BUMPER_{sx}_{int(sz*1000)}", (sx * (W / 2 - 0.010), FY + 0.020, sz),
                    (0.038, 0.046, 0.015), M['rubber'], bevel=0.0045)
            for p in b.data.polygons: p.use_smooth = True
            hk.append(b)
    # Soporte plegable inferior con ángulo
    hk.append(box("HK_STAND", (0, -0.02, -0.018), (0.275, 0.14, 0.012), M['rubber'], bevel=0.003, rot=(0.24, 0, 0)))

    # Frente UV 4K (incluye placa superior Hantek HDG3000B Series — sin duplicado 3D superpuesto)
    fmat = textured_panel_mat("HK_PANEL_UV", os.path.join(tex_dir, "hantek_panel.png"), rough=0.44, bump=0.08)
    hk.append(front_panel_plate("HK_FRONT", 0.0, FY - 0.001, H / 2, W - 0.012, H - 0.008, 0.004, fmat, bevel=0.0018))
    _fox_mat_dummy = True
    # Pantalla a color + cristal
    scr_cx, scr_cz = -0.054, 0.059
    scr_w, scr_h = 0.140, 0.058
    hk.append(box("HK_BEZEL", (scr_cx, FY - 0.0025, scr_cz), (scr_w + 0.008, 0.003, scr_h + 0.007), M['hole'], bevel=0.0015))
    _polvo_hkc = dust_mat("polvo_hk_lcd")
    for _sx in (-1, 1):
        for _sz in (-1, 1):
            hk.append(box("HK_LCD_POLVO_ESQ", (scr_cx + _sx * (scr_w / 2 - 0.003), FY - 0.0046, scr_cz + _sz * (scr_h / 2 - 0.003)),
                          (0.005, 0.0008, 0.004), _polvo_hkc, bevel=0.0004))
    hk.append(box("HK_LCD_POLVO_INF", (scr_cx, FY - 0.0046, scr_cz - scr_h / 2 + 0.002), (scr_w - 0.01, 0.0008, 0.003), _polvo_hkc, bevel=0.0004))
    _hk_mat = screen_mat("HK_PANTALLA_MAT", hantek_png, strength=1.6)  # s52: fondo emitido mas bajo
    bpy.ops.mesh.primitive_plane_add(size=1.0, location=(scr_cx, FY - 0.0042, scr_cz), rotation=(math.pi / 2, 0, 0))
    _hk_scr = bpy.context.active_object; _hk_scr.name = "HK_PANTALLA"
    _hk_scr.dimensions = (scr_w, scr_h, 0)
    bpy.ops.object.transform_apply(location=False, rotation=False, scale=True)
    _hk_scr.data.materials.append(_hk_mat)
    hk.append(_hk_scr)
    hk.append(box("HK_PANTALLA_CRISTAL", (scr_cx, FY - 0.0054, scr_cz), (scr_w + 0.001, 0.001, scr_h + 0.001),
                  glass_mat("HK_CRISTAL_MAT", rough=0.05, smudge=0.9), bevel=0.0003))  # s47: pareja alineada foto/render ratio 3.0

    # 6 softkeys oscuros justo debajo de la pantalla (como IMG_0071)
    for i in range(6):
        sx = scr_cx - scr_w / 2 + 0.012 + i * (scr_w - 0.024) / 5.0
        hk.append(box(f"HK_SK_{i}", (sx, FY - 0.0038, 0.020), (0.016, 0.0045, 0.0075), M['btn_d'], bevel=0.0016))

    # Columna izquierda: P, ?, USB metálico, POWER
    hk.append(box("HK_BTN_P", (-0.138, FY - 0.0035, 0.084), (0.011, 0.004, 0.008), M['btn_w'], bevel=0.0015))
    hk.append(text_decal("HK_L_P", "P", 0.0038, (-0.138, FY - 0.0058, 0.084), M['ink'], bold=True))
    hk.append(box("HK_BTN_Q", (-0.138, FY - 0.0035, 0.066), (0.011, 0.004, 0.008), M['btn_w'], bevel=0.0015))
    _polvo_hkb = dust_mat("polvo_hk_btn2")
    for _bz in (0.076, 0.058):
        hk.append(box("HK_BTN_POLVO_CHORRO", (-0.138, FY - 0.0034, _bz), (0.003, 0.0008, 0.008), _polvo_hkb, bevel=0.0003))
    _polvo_hkb = dust_mat("polvo_hk_btn")
    for _bz in (0.076, 0.058):
        hk.append(box("HK_BTN_POLVO_CHORRO", (-0.138, FY - 0.0034, _bz), (0.003, 0.0008, 0.008), _polvo_hkb, bevel=0.0003))
    hk.append(text_decal("HK_L_Q", "?", 0.0038, (-0.138, FY - 0.0058, 0.066), M['ink'], bold=True))
    hk.append(box("HK_USB_SHELL", (-0.138, FY - 0.003, 0.044), (0.008, 0.004, 0.016), M['metal'], bevel=0.0005))
    hk.append(box("HK_USB_CAV", (-0.138, FY - 0.0045, 0.044), (0.005, 0.002, 0.012), M['hole'], bevel=0.0002))
    hk.append(box("HK_USB_POLVO_INF", (-0.138, FY - 0.0048, 0.0385), (0.004, 0.0008, 0.002), dust_mat("polvo_hk_usb"), bevel=0.0003))
    hk.append(box("HK_PWR", (-0.138, FY - 0.0035, 0.021), (0.014, 0.0045, 0.012), M['btn_w'], bevel=0.002))

    # Teclado numérico 4x3 oscuro ovalado
    keyrows = [("1", "2", "3"), ("4", "5", "6"), ("7", "8", "9"), (".", "0", "+/-")]
    for ri, row in enumerate(keyrows):
        for ci, lab in enumerate(row):
            bx = 0.026 + ci * 0.0195
            bz = 0.086 - ri * 0.0135
            b = cyl_y(f"HK_KEY_{ri}_{ci}", (bx, FY - 0.0035, bz), 0.0052, 0.0045, M['btn_d'], verts=24, bevel=0.0008)
            b.scale = (1.35, 1.0, 0.80)
            bpy.ops.object.select_all(action='DESELECT'); b.select_set(True)
            bpy.context.view_layer.objects.active = b
            bpy.ops.object.transform_apply(location=False, rotation=False, scale=True)
            hk.append(b)
            hk.append(text_decal(f"HK_LK_{ri}_{ci}", lab, 0.0034, (bx, FY - 0.0060, bz), M['white'], bold=True))

    # 7 botones verdes de función
    g_btns = [("Wave", 0.026, 0.031), ("Sweep", 0.0455, 0.028), ("Mod", 0.065, 0.031),
              ("Setting", 0.026, 0.018), ("Utility", 0.0455, 0.015), ("Burst", 0.065, 0.018),
              ("Trigger", 0.065, 0.006)]
    _polvo_hkb2 = dust_mat("polvo_hk_btn2")
    for lab, bx, bz in g_btns:
        hk.append(box("HK_G_" + lab, (bx, FY - 0.0035, bz), (0.016, 0.0045, 0.0085), M['green'], bevel=0.0022))
        hk.append(box("HK_GPOLVO_" + lab, (bx, FY - 0.0034, bz - 0.008), (0.012, 0.0008, 0.003), _polvo_hkb2, bevel=0.0003))
        hk.append(text_decal("HK_LG_" + lab, lab, 0.0028, (bx, FY - 0.0060, bz), M['ink'], bold=True))

    # Jog wheel estriado oscuro (72 estrías)
    jog_piv = fluted_knob("HK_JOG", (0.114, FY - 0.006, 0.072), 0.0185, 0.013,
                          M['rubber'], M['body'], M['white'], fluting=72)
    hk.append(jog_piv)
    hk.append(box("HK_JOG_POLVO_CHORRO", (0.114, FY - 0.0034, 0.048), (0.0035, 0.0008, 0.012), dust_mat("polvo_hk_jog2"), bevel=0.0003))
    # Polvo acumulado en la base del jog (gravedad)
    bpy.ops.mesh.primitive_torus_add(major_radius=0.019, minor_radius=0.0012, major_segments=24, minor_segments=6,
                                     location=(0.114, FY - 0.004, 0.072), rotation=(math.pi / 2, 0, 0))
    _jpd = bpy.context.active_object; _jpd.name = "HK_JOG_POLVO_BASE"
    _jpd.data.materials.append(dust_mat("polvo_hk_jog"))
    hk.append(_jpd)

    # Navegación < / > y botones Output 1 / 2 + BNCs amarillo/verde
    hk.append(box("HK_NAV_L", (0.098, FY - 0.0035, 0.046), (0.016, 0.0045, 0.010), M['btn_d'], bevel=0.002))
    hk.append(text_decal("HK_L_L", "<", 0.0048, (0.098, FY - 0.0060, 0.046), M['white'], bold=True))
    hk.append(box("HK_NAV_R", (0.130, FY - 0.0035, 0.046), (0.016, 0.0045, 0.010), M['btn_d'], bevel=0.002))
    hk.append(text_decal("HK_L_R", ">", 0.0048, (0.130, FY - 0.0060, 0.046), M['white'], bold=True))

    for nm, bx, rmat in (("HK_OUT1", 0.098, M['yellow']), ("HK_OUT2", 0.128, M['g_ring'])):
        hk.append(box(nm + "_btn", (bx, FY - 0.0035, 0.031), (0.015, 0.0045, 0.0085), M['btn_w'], bevel=0.002))
        hk += bnc_connector(nm, (bx, FY - 0.003, 0.016), M['metal'], M['hole'])
        bpy.ops.mesh.primitive_torus_add(major_radius=0.0088, minor_radius=0.0014, major_segments=24, minor_segments=8,
                                         location=(bx, FY - 0.005, 0.016), rotation=(math.pi / 2, 0, 0))
        rg = bpy.context.active_object; rg.name = nm + "_ring"; rg.data.materials.append(rmat); hk.append(rg)

    # Plug BNC conectado en Output 1
    hk.append(cyl_y("HK_OUT1_PLUG", (0.098, FY - 0.021, 0.016), 0.0086, 0.024, M['btn_d'], verts=24))
    _polvo_out = dust_mat("polvo_hk_out2")
    for _bx in (0.098, 0.128):
        hk.append(box("HK_POLVO_CHORRO", (_bx, FY - 0.0034, 0.006), (0.0035, 0.0008, 0.010), _polvo_out, bevel=0.0003))
    # Escurrimiento de polvo bajo las salidas horizontales (gravedad sobre el panel)
    _polvo_out = dust_mat("polvo_hk_out")
    for _bx in (0.098, 0.128):
        hk.append(box("HK_POLVO_CHORRO", (_bx, FY - 0.0034, 0.006), (0.0035, 0.0008, 0.010), _polvo_out, bevel=0.0003))

    hk_piv = empty("HANTEK_HDG3000B")
    parent_children(hk_piv, hk)
    hk_piv.location = loc
    hk_piv.rotation_euler = rot
    bpy.context.view_layer.update()
    out1_w = hk_piv.matrix_world @ Vector((0.098, FY - 0.017, 0.016))
    out2_w = hk_piv.matrix_world @ Vector((0.128, FY - 0.017, 0.016))
    n_w = (hk_piv.matrix_world.to_3x3() @ Vector((0.0, -1.0, 0.0))).normalized()
    return {"piv": hk_piv, "jog_piv": jog_piv, "out1_world": out1_w, "out2_world": out2_w, "panel_normal": n_w}


def build_breadboard_and_bench(tex_dir, loc=(-0.17, -0.24, 0.0), rot=(0, 0, math.radians(-6))):
    """Mesón azul marino laminado, pared/ventana del TEC y protoboard verde doble con 3 bornes."""
    M = {
        'table':   textured_panel_mat("MESA_UV", os.path.join(tex_dir, "lab_bench_albedo.png"), rough=0.48, bump=0.08, grain=450, smudge=0.25),
        'wall':    make_mat("pared_lab", (0.58, 0.56, 0.52), 0.90, noise_rough=True, bump=0.02, grain=160),  # pared clara de laboratorio TEC para separar silueta negra Hantek
        'green':   make_mat("pb_placa_verde", (0.010, 0.21, 0.058), 0.34, noise_rough=True, grain=520, coat=0.14),
        'board':   textured_panel_mat("PB_TOP_UV", os.path.join(tex_dir, "breadboard_top.png"), rough=0.48, bump=0.06, grain=750),
        'hole':    make_mat("pb_hoyo", (0.04, 0.04, 0.045), 0.88),
        'metal':   make_mat("pb_metal", (0.74, 0.75, 0.77), 0.20, metallic=1.0),
        'bp_g':    make_mat("bp_verde", (0.05, 0.56, 0.16), 0.35),
        'bp_b':    make_mat("bp_azul", (0.06, 0.24, 0.72), 0.35),
        'bp_y':    make_mat("bp_amarillo", (0.86, 0.70, 0.06), 0.35),
        'res_tan': make_mat("res_tan", (0.78, 0.66, 0.44), 0.42, noise_rough=True, grain=700),
        'cable_r': make_mat("pb_cable_r", (0.66, 0.045, 0.035), 0.36, noise_rough=True, grain=600, coat=0.12),
        'cable_k': make_mat("pb_cable_k", (0.018, 0.018, 0.020), 0.34, noise_rough=True, grain=600, coat=0.12),
        'cable_b': make_mat("pb_cable_b", (0.06, 0.24, 0.76), 0.36, noise_rough=True, grain=600),
        'paper':   textured_panel_mat("pb_papel_uv", os.path.join(tex_dir, "lab_note_sheet.png"), rough=0.76, bump=0.04, grain=450),
    }

    # Mesón azul marino 1:1 (cero patrón repetitivo) + pared limpia + ventana esmerilada sin líneas Z-fighting
    top_plate("MESA", 0.05, 0.02, -0.022, 2.4, 1.2, 0.044, M['table'], bevel=0.006)
    box("PARED", (0.05, 0.85, 0.55), (4.6, 0.04, 1.35), M['wall'], bevel=0.0)
    box("VENTANA_MARCO", (0.72, 0.815, 0.65), (0.64, 0.025, 0.68), make_mat("win_fr", (0.58, 0.56, 0.52), 0.52), bevel=0.006)
    box("VENTANA_VIDRIO", (0.72, 0.824, 0.65), (0.58, 0.016, 0.62),
        make_mat("win_gl", (0.72, 0.82, 0.90), 0.25, emission=(0.68, 0.80, 0.92), emission_strength=0.45), bevel=0.0)
    pap = top_plate("PAPEL", -0.52, -0.50, 0.0018, 0.21, 0.28, 0.0036, M['paper'], bevel=0.0006)
    pap.rotation_euler = (0, 0, 0.24)

    # Protoboard verde doble con 3 bornes (verde, azul, amarillo) como IMG_0090 / IMG_0165
    board_piv = empty("PROTOBOARD")
    bparts = []
    bparts.append(box("PB_PLACA_VERDE", (-0.010, 0, 0.0018), (0.215, 0.145, 0.0036), M['green'], bevel=0.0025))
    bparts.append(top_plate("PB_CUERPO", 0.008, 0, 0.0082, 0.172, 0.108, 0.010, M['board'], bevel=0.0016))

    # 3 bornes a la izquierda (Verde arriba, Azul medio, Amarillo abajo — fiel a IMG_0090)
    for idx, (bnm, by, bmat) in enumerate((("BP_VERDE", 0.036, M['bp_g']),
                                            ("BP_AZUL", 0.0, M['bp_b']),
                                            ("BP_AMARILLO", -0.036, M['bp_y']))):
        bp_o = cyl_z(bnm + "_base", (-0.102, by, 0.012), 0.0085, 0.018, bmat, verts=48, bevel=0.0008)
        for p in bp_o.data.polygons: p.use_smooth = True
        bparts.append(bp_o)
        bp_c = cyl_z(bnm + "_core", (-0.102, by, 0.014), 0.0042, 0.016, M['metal'], verts=28)
        for p in bp_c.data.polygons: p.use_smooth = True
        bparts.append(bp_c)
        # Anillo de polvo en la boca del borne
        bpy.ops.mesh.primitive_torus_add(major_radius=0.0060, minor_radius=0.0011, major_segments=20, minor_segments=6,
                                         location=(-0.102, by, 0.0205))
        _bpd = bpy.context.active_object; _bpd.name = bnm + "_polvo"
        _bpd.data.materials.append(dust_mat(f"polvo_{bnm}"))
        bparts.append(_bpd)
        # Polvo acumulado en la base del borne (donde asienta por gravedad)
        bpy.ops.mesh.primitive_torus_add(major_radius=0.0088, minor_radius=0.0013, major_segments=20, minor_segments=6,
                                         location=(-0.102, by, 0.0045))
        _bpdb = bpy.context.active_object; _bpdb.name = bnm + "_polvo_base"
        _bpdb.data.materials.append(_bpd.data.materials[0])
        bparts.append(_bpdb)

    # Hoyos en ambas tiras (2.54 mm real)
    verts, faces = [], []
    def disc(cx, cy, z, r=0.0009, sides=8):
        base = len(verts); verts.append((cx, cy, z))
        for i in range(sides):
            a = 2 * math.pi * i / sides
            verts.append((cx + r * math.cos(a), cy + r * math.sin(a), z))
        for i in range(sides):
            faces.append((base, base + 1 + i, base + 1 + (i + 1) % sides))

    pitch = 0.00254
    for strip_y in (0.025, -0.025):
        for r in range(63):
            x = -0.070 + r * pitch
            for c in range(5):
                disc(x, strip_y - 0.0125 + c * pitch, 0.0133)
                disc(x, strip_y + 0.0045 + c * pitch, 0.0133)
        for ry in (strip_y - 0.021, strip_y - 0.0185, strip_y + 0.0185, strip_y + 0.021):
            for r in range(63):
                disc(-0.070 + r * pitch, ry, 0.0133)

    mesh = bpy.data.meshes.new("PB_HOYOS")
    mesh.from_pydata(verts, [], faces); mesh.update()
    holes = bpy.data.objects.new("PB_HOYOS", mesh)
    bpy.context.collection.objects.link(holes)
    holes.data.materials.append(M['hole'])
    bparts.append(holes)

    # Polvo acumulado dentro de hoyos cercanos a esquinas/bordes (determinista)
    import random as _rnd
    _rng = _rnd.Random(4242)
    _dv, _df = [], []
    def _ddisc(cx, cy, z, r=0.00075, sides=8):
        b = len(_dv); _dv.append((cx, cy, z))
        for i in range(sides):
            a = 2 * math.pi * i / sides
            _dv.append((cx + r * math.cos(a), cy + r * math.sin(a), z))
        for i in range(sides):
            _df.append((b, b + 1 + i, b + 1 + (i + 1) % sides))
    _hole_pts = []
    for strip_y in (0.025, -0.025):
        for r in range(63):
            x = -0.070 + r * pitch
            for c in range(5):
                _hole_pts.append((x, strip_y - 0.0125 + c * pitch))
                _hole_pts.append((x, strip_y + 0.0045 + c * pitch))
    _corner = [p for p in _hole_pts if abs(p[0]) > 0.068 or abs(p[1]) > 0.030]
    for hx, hy in _corner + _rng.sample(_hole_pts, 36):
        _ddisc(hx, hy, 0.0118)
    _pmesh = bpy.data.meshes.new("PB_POLVO_HOYOS")
    _pmesh.from_pydata(_dv, [], _df); _pmesh.update()
    _pholes = bpy.data.objects.new("PB_POLVO_HOYOS", _pmesh)
    bpy.context.collection.objects.link(_pholes)
    _pholes.data.materials.append(dust_mat("polvo_pb"))
    bparts.append(_pholes)
    # Montones de polvo en las esquinas de la placa verde (acumulación por gravedad)
    _polvo_pb = _pholes.data.materials[0]
    for _cx, _cy in ((-0.098, 0.062), (0.058, 0.062), (-0.098, -0.062), (0.058, -0.062)):
        bpy.ops.mesh.primitive_ico_sphere_add(subdivisions=2, radius=0.006, location=(_cx, _cy, 0.0042))
        _pile = bpy.context.active_object; _pile.name = "PB_POLVO_ESQ"
        _pile.scale = (1.0, 0.7, 0.25)
        bpy.ops.object.transform_apply(location=False, rotation=False, scale=True)
        _pile.data.materials.append(_polvo_pb)
        bparts.append(_pile)

    # Divisor R1 / R2 de 1 MOhm (marrón-negro-verde-dorado) con forma real de resistencia axial
    def axial_resistor(name, x0, x1, y, bands_rgb):
        g = []
        cx = (x0 + x1) * 0.5
        body_o = cyl_z(name + "_cuerpo", (cx, y, 0.0178), 0.0024, 0.0135, M['res_tan'], verts=20, bevel=0.0007)
        body_o.rotation_euler = (0, math.pi / 2, 0)
        g.append(body_o)
        for j, col in enumerate(bands_rgb):
            bm = make_mat(f"{name}_b{j}", col, 0.40)
            bpy.ops.mesh.primitive_torus_add(major_radius=0.00245, minor_radius=0.00042, major_segments=18, minor_segments=6,
                                             location=(cx - 0.0042 + j * 0.0026, y, 0.0178), rotation=(0, math.pi / 2, 0))
            t = bpy.context.active_object; t.name = f"{name}_banda{j}"; t.data.materials.append(bm); g.append(t)
        g.append(cable(name + "_lead_l", [(x0, y, 0.0128), (x0, y, 0.0178), (cx - 0.0068, y, 0.0178)], M['metal'], 0.00042))
        g.append(cable(name + "_lead_r", [(cx + 0.0068, y, 0.0178), (x1, y, 0.0178), (x1, y, 0.0128)], M['metal'], 0.00042))
        return g

    # 1 MOhm = marrón (1), negro (0), verde (x100k), dorado (5%)
    b1M = [(0.16, 0.06, 0.02), (0.03, 0.03, 0.03), (0.04, 0.42, 0.12), (0.76, 0.60, 0.14)]
    bparts += axial_resistor("PB_R1", -0.040, -0.014, 0.022, b1M)
    bparts += axial_resistor("PB_R2", -0.010,  0.016, 0.022, b1M)
    # Puentes cortos entre bornes y protoboard (en hoyos vecinos sin atravesar resistencias)
    bparts.append(cable("PB_JUMPER_R", [(-0.102, 0.036, 0.018), (-0.070, 0.036, 0.025), (-0.040, 0.032, 0.013)], M['cable_r'], 0.0009))
    bparts.append(cable("PB_JUMPER_B", [(-0.102, 0.0, 0.018), (-0.068, -0.010, 0.024), (0.016, 0.015, 0.013)], M['cable_b'], 0.0009))

    parent_children(board_piv, bparts)
    board_piv.location = loc
    board_piv.rotation_euler = rot
    bpy.context.view_layer.update()

    node_world = board_piv.matrix_world @ Vector((-0.012, 0.014, 0.014))
    r2_world = board_piv.matrix_world @ Vector((0.016, 0.012, 0.014))
    in_world = board_piv.matrix_world @ Vector((-0.040, 0.014, 0.014))
    bp_green_w = board_piv.matrix_world @ Vector((-0.102, 0.036, 0.022))
    bp_blue_w = board_piv.matrix_world @ Vector((-0.102, 0.0, 0.022))
    bp_yellow_w = board_piv.matrix_world @ Vector((-0.102, -0.036, 0.022))
    return {"board_piv": board_piv, "node_world": node_world, "r2_world": r2_world,
            "in_world": in_world, "bp_green_w": bp_green_w, "bp_blue_w": bp_blue_w, "bp_yellow_w": bp_yellow_w}


def build_gpe2323(tex_dir, psu_png, loc=(-1.06, 0.06, 0.0), rot=(0.0, 0.0, 0.44)):
    """GW Instek GPE-2323 (210 x 155 x 317.5 mm) fiel a gpe-2323.jpg y perfil EL-2110."""
    W, H, D = 0.210, 0.155, 0.3175
    FY = -D / 2 - 0.001
    M = {
        'body':      make_mat("gpe_body", (0.78, 0.80, 0.83), 0.44, noise_rough=True, grain=640, wear_edges=0.35),
        'navy':      make_mat("gpe_navy", (0.06, 0.12, 0.24), 0.38, noise_rough=True, grain=700),
        'dark':      make_mat("gpe_dark", (0.045, 0.048, 0.055), 0.38),
        'knob':      make_mat("gpe_knob", (0.72, 0.74, 0.77), 0.40, noise_rough=True, grain=820),
        'knob_cap':  make_mat("gpe_kcap", (0.80, 0.82, 0.85), 0.32),
        'green_lit': make_mat("gpe_green_lit", (0.16, 0.76, 0.30), 0.28, emission=(0.18, 0.82, 0.30), emission_strength=0.32),
        'white':     make_mat("gpe_white", (0.90, 0.91, 0.93), 0.34),
        'metal':     make_mat("gpe_metal", (0.74, 0.75, 0.78), 0.20, metallic=1.0),
        'red':       make_mat("gpe_red", (0.72, 0.06, 0.06), 0.34),
        'green_j':   make_mat("gpe_green_j", (0.08, 0.56, 0.22), 0.34),
        'ink':       make_mat("gpe_ink", (0.06, 0.07, 0.09), 0.55),
    }
    parts = []
    parts.append(box("GPE_CARCASA", (0, 0, H / 2 + 0.008), (W, D, H), M['body'], bevel=0.007))
    for sx in (-1, 1):
        for sy in (-1, 1):
            parts.append(cyl_z(f"GPE_PATA_{sx}_{sy}", (sx * 0.078, sy * 0.120, 0.004), 0.011, 0.008, M['dark'], verts=24))
    # Asa superior arqueada detallada (posts + barra cilíndrica horizontal)
    for sy in (-0.055, 0.055):
        parts.append(box(f"GPE_ASA_POST_{sy}", (0, sy, H + 0.013), (0.032, 0.014, 0.012), M['body'], bevel=0.003))
    asa_bar = cyl_z("GPE_ASA_TOP", (0, 0, H + 0.019), 0.0075, 0.122, M['body'], verts=24, bevel=0.0015)
    asa_bar.rotation_euler = (math.pi / 2, 0, 0)
    parts.append(asa_bar)

    fmat = textured_panel_mat("GPE_FRONT_UV", os.path.join(tex_dir, "gpe2323_front.png"), rough=0.40, bump=0.06)
    parts.append(front_panel_plate("GPE_FRONTAL", 0.0, FY, H / 2 + 0.008, W - 0.004, H - 0.004, 0.004, fmat, bevel=0.0018))

    # Pantalla LCD dual
    scr_cx, scr_cz = -0.0435, 0.099 + 0.008
    scr_w, scr_h = 0.102, 0.070
    parts.append(box("GPE_MARCO", (scr_cx, FY - 0.0018, scr_cz), (scr_w + 0.006, 0.002, scr_h + 0.006), M['navy'], bevel=0.0012))
    _pmat = screen_mat("GPE_PANTALLA_MAT", psu_png, strength=2.4)
    bpy.ops.mesh.primitive_plane_add(size=1.0, location=(scr_cx, FY - 0.0032, scr_cz), rotation=(math.pi / 2, 0, 0))
    pscr = bpy.context.active_object; pscr.name = "GPE_PANTALLA"
    pscr.dimensions = (scr_w, scr_h, 0)
    bpy.ops.object.transform_apply(location=False, rotation=False, scale=True)
    pscr.data.materials.append(_pmat)
    parts.append(pscr)
    bpy.ops.mesh.primitive_plane_add(size=1.0, location=(scr_cx, FY - 0.0042, scr_cz), rotation=(math.pi / 2, 0, 0))
    _pgl = bpy.context.active_object; _pgl.name = "GPE_PANTALLA_CRISTAL"
    _pgl.dimensions = (scr_w + 0.001, scr_h + 0.001, 0)
    bpy.ops.object.transform_apply(location=False, rotation=False, scale=True)
    _pgl.data.materials.append(glass_mat("GPE_CRISTAL_MAT", rough=0.025))
    parts.append(_pgl)

    # 4 perillas suaves CH1/CH2 (64 estrías)
    for nm, kx, kz in (
        ("GPE_KNOB_CH1_V", 0.031, 0.126 + 0.008), ("GPE_KNOB_CH1_I", 0.031, 0.099 + 0.008),
        ("GPE_KNOB_CH2_V", 0.085, 0.126 + 0.008), ("GPE_KNOB_CH2_I", 0.085, 0.099 + 0.008),
    ):
        parts.append(fluted_knob(nm, (kx, FY - 0.005, kz), 0.0095, 0.013, M['knob'], M['knob_cap'], M['ink'], fluting=64))

    # Botones centrales Series / Parallel / Indep, Set View y On/Off
    parts.append(box("GPE_BTN_SERIES", (0.051, FY - 0.0035, 0.112 + 0.008), (0.009, 0.004, 0.006), M['dark'], bevel=0.001))
    parts.append(box("GPE_BTN_PARALLEL", (0.065, FY - 0.0035, 0.112 + 0.008), (0.009, 0.004, 0.006), M['dark'], bevel=0.001))
    parts.append(box("GPE_BTN_SETVIEW", (0.054, FY - 0.0035, 0.069 + 0.008), (0.012, 0.004, 0.007), M['dark'], bevel=0.0015))
    parts.append(box("GPE_BTN_ONOFF", (0.084, FY - 0.0038, 0.069 + 0.008), (0.014, 0.005, 0.009), M['green_lit'], bevel=0.002))
    parts.append(cyl_y("GPE_POWER", (-0.082, FY - 0.0035, 0.028 + 0.008), 0.0085, 0.005, M['white'], verts=36, bevel=0.0008))

    # 5 bornes banana detallados (CH1+, CH1-, GND, CH2+, CH2-) con collar metálico
    for nm, bx, bmat in (
        ("GPE_J_CH1P", -0.013, M['red']), ("GPE_J_CH1N", 0.006, M['dark']),
        ("GPE_J_GND", 0.025, M['green_j']), ("GPE_J_CH2P", 0.044, M['red']), ("GPE_J_CH2N", 0.063, M['dark']),
    ):
        parts.append(cyl_y(nm + "_nut", (bx, FY - 0.0020, 0.038), 0.0072, 0.0025, M['metal'], verts=28))
        parts.append(cyl_y(nm, (bx, FY - 0.0042, 0.038), 0.0060, 0.0060, bmat, verts=32, bevel=0.0010))
        parts.append(cyl_y(nm + "_m", (bx, FY - 0.0072, 0.038), 0.0032, 0.0022, M['metal'], verts=20))

    for nm, bx, pmat in (("GPE_PLUG_P", -0.013, M['red']), ("GPE_PLUG_N", 0.006, M['dark'])):
        parts.append(cyl_y(nm + "_s", (bx, FY - 0.011, 0.038), 0.0064, 0.015, pmat, verts=28, bevel=0.001))
        parts.append(box(nm + "_e", (bx, FY - 0.019, 0.033), (0.010, 0.011, 0.018), pmat, bevel=0.002, rot=(-0.25, 0, 0)))

    piv = empty("GPE2323", (0, D / 2, 0))
    parent_children(piv, parts)
    piv.location = loc
    piv.rotation_euler = rot
    bpy.context.view_layer.update()
    # Use the actual metal inserts. The parent inverse includes a half-depth shift.
    contacts = {obj.name: obj.matrix_world.translation.copy() for obj in parts}
    pw1 = contacts["GPE_J_CH1P_m"]
    nw1 = contacts["GPE_J_CH1N_m"]
    gw = contacts["GPE_J_GND_m"]
    pw2 = contacts["GPE_J_CH2P_m"]
    nw2 = contacts["GPE_J_CH2N_m"]
    n_w = (piv.matrix_world.to_3x3() @ Vector((0.0, -1.0, 0.0))).normalized()
    return {"piv": piv, "pscr": pscr, "plug_p_world": pw1, "plug_n_world": nw1,
            "gnd_world": gw, "ch2p_world": pw2, "ch2n_world": nw2, "panel_normal": n_w}
