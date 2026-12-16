"""Exportador modular para Qt Quick 3D (lab_3d.exe).
Separa chasis/entorno estáticos de controles interactivos individuales, piezas
reutilizables y manifiesto scene_manifest.json con anclas exactas (H03/H04/H06).
"""
import json
import math
import os
import bpy
from mathutils import Matrix, Vector


def _to_gltf_vec(v: Vector) -> Vector:
    return Vector((float(v.x), float(v.z), float(-v.y)))


def _gltf_pos_quat_panel(mw: Matrix):
    """Para controles de panel frontal: local glTF +Z apunta hacia -Y_blender (normal exterior)."""
    r3 = mw.to_3x3().normalized()
    ug = _to_gltf_vec(r3 @ Vector((1.0, 0.0, 0.0))).normalized()
    vg = _to_gltf_vec(r3 @ Vector((0.0, 0.0, 1.0))).normalized()
    ng = _to_gltf_vec(r3 @ Vector((0.0, -1.0, 0.0))).normalized()
    mg = Matrix((ug, vg, ng)).transposed()
    qg = mg.to_quaternion()
    p = mw.translation
    return (
        [float(p.x), float(p.z), float(-p.y)],
        [float(qg.w), float(qg.x), float(qg.y), float(qg.z)],
        [float(ng.x), float(ng.y), float(ng.z)],
    )


def _gltf_pos_quat_frame(mw: Matrix):
    """Transform estándar Blender->glTF (+X->+X, +Z->+Y, -Y->+Z) para marcos de referencia."""
    pos, quat, _ = _gltf_pos_quat_panel(mw)
    return pos, quat


def _clone_for_origin(objs, origin_mw: Matrix):
    """Duplica objetos, convierte FONT a MESH y lleva su origen al centro global."""
    inv = origin_mw.normalized().inverted()
    clones = []
    for src in objs:
        if src.type not in ('MESH', 'FONT', 'CURVE'):
            continue
        c = src.copy()
        if src.data is not None:
            c.data = src.data.copy()
        bpy.context.collection.objects.link(c)
        c.parent = None
        c.matrix_world = inv @ src.matrix_world
        if c.type in ('FONT', 'CURVE'):
            bpy.ops.object.select_all(action='DESELECT')
            c.select_set(True)
            bpy.context.view_layer.objects.active = c
            try:
                bpy.ops.object.convert(target='MESH')
                c = bpy.context.active_object
            except Exception:
                pass
        clones.append(c)
    return clones


def _export_selected_glb(objs, out_path: str):
    os.makedirs(os.path.dirname(out_path), exist_ok=True)
    bpy.ops.object.select_all(action='DESELECT')
    for o in objs:
        if o.type in ('MESH', 'EMPTY', 'CURVE'):
            o.select_set(True)
    bpy.ops.export_scene.gltf(
        filepath=out_path,
        export_format='GLB',
        use_selection=True,
        export_apply=True,
        export_materials='EXPORT',
        export_yup=True,
    )


def _cleanup_clones(clones):
    bpy.ops.object.select_all(action='DESELECT')
    for o in clones:
        if o.name in bpy.data.objects:
            bpy.data.objects.remove(o, do_unlink=True)


def export_modular_assets(assets_dir: str, bench: dict, gds: dict, gdm: dict, hk: dict, gpe: dict):
    bpy.context.view_layer.update()
    os.makedirs(assets_dir, exist_ok=True)
    ctrl_dir = os.path.join(assets_dir, "controls")
    os.makedirs(ctrl_dir, exist_ok=True)

    # 1. Anclas de pantallas LCD/VFD (compatibles con screen_anchors.json)
    anchors = {}
    for scr_name, key, dims in (
        ("PANTALLA_5V", "scope", (0.154, 0.093)),
        ("GDM_PANTALLA", "dmm", (0.168, 0.032)),
        ("HK_PANTALLA", "hantek", (0.140, 0.058)),
        ("GPE_PANTALLA", "psu", (0.102, 0.070)),
    ):
        obj = bpy.data.objects.get(scr_name)
        if obj:
            mw = obj.matrix_world
            r3 = mw.to_3x3()
            ug = _to_gltf_vec(r3 @ Vector((1.0, 0.0, 0.0))).normalized()
            vg = _to_gltf_vec(r3 @ Vector((0.0, 1.0, 0.0))).normalized()
            ng = _to_gltf_vec(r3 @ Vector((0.0, 0.0, 1.0))).normalized()
            mg = Matrix((ug, vg, ng)).transposed()
            qg = mg.to_quaternion()
            n_world = (r3 @ Vector((0.0, 0.0, 1.0))).normalized()
            p = mw.translation + n_world * 0.0010
            anchors[key] = {
                "pos": [float(p.x), float(p.z), float(-p.y)],
                "quat": [float(qg.w), float(qg.x), float(qg.y), float(qg.z)],
                "size": [float(dims[0]), float(dims[1])],
            }
    with open(os.path.join(assets_dir, "screen_anchors.json"), "w", encoding="utf-8") as af:
        json.dump(anchors, af, indent=2)

    # 2. Registro explícito 1-a-1 de controles interactivos físicos (H03 / H04)
    # Tupla: (control_id, blender_obj_name, device, kind, action, extra_child_names)
    CONTROL_SPECS = [
        # --- GDS-1202B ---
        ("GDS_KNOB_CH1_VDIV", "KNOB_CH1_SCALE", "scope", "knob", "vdiv1", []),
        ("GDS_KNOB_CH2_VDIV", "KNOB_CH2_SCALE", "scope", "knob", "vdiv2", []),
        ("GDS_KNOB_SDIV",     "KNOB_HSCALE",    "scope", "knob", "sdiv", []),
        ("GDS_KNOB_HPOS",     "KNOB_HPOS",      "scope", "knob", "hpos", []),
        ("GDS_KNOB_VPOS1",    "KNOB_VPOS1",     "scope", "knob", "offset1", []),
        ("GDS_KNOB_VPOS2",    "KNOB_VPOS2",     "scope", "knob", "offset2", []),
        ("GDS_KNOB_TRIG",     "KNOB_TRIGGER",   "scope", "knob", "trig", []),
        ("GDS_KNOB_VARIABLE", "KNOB_VARIABLE",  "scope", "knob", "variable", []),
        ("GDS_BTN_AUTOSET",   "BTN_Autoset",    "scope", "button", "autoset", ["BTN_Autoset_lbl"]),
        ("GDS_BTN_RUNSTOP",   "BTN_RunStop",    "scope", "button", "run_stop", ["BTN_RunStop_lbl"]),
        ("GDS_BTN_SINGLE",    "BTN_Single",     "scope", "button", "single", ["BTN_Single_lbl"]),
        ("GDS_BTN_DEFAULT",   "BTN_Default",    "scope", "button", "default", ["BTN_Default_lbl"]),
        ("GDS_BTN_MEASURE",   "BTN_Measure",    "scope", "button", "measure", ["BTN_Measure_lbl"]),
        ("GDS_BTN_CURSOR",    "BTN_Cursor",     "scope", "button", "cursors", ["BTN_Cursor_lbl"]),
        ("GDS_BTN_FFT",       "BTN_APP",        "scope", "button", "fft", ["BTN_APP_lbl"]),
        ("GDS_BTN_ACQUIRE",   "BTN_Acquire",    "scope", "button", "acquire", ["BTN_Acquire_lbl"]),
        ("GDS_BTN_CH1",       "BTN_CH1",        "scope", "button", "ch1", ["BTN_CH1_lbl"]),
        ("GDS_BTN_CH2",       "BTN_CH2",        "scope", "button", "ch2", ["BTN_CH2_lbl"]),
        ("GDS_BTN_TRIG_SLOPE","BTN_TR_Menu",    "scope", "button", "trig_slope", ["BTN_TR_Menu_lbl"]),
        ("GDS_BTN_TRIG_50",   "BTN_TR_50",      "scope", "button", "trig_50", ["BTN_TR_50_lbl"]),
        ("GDS_BTN_TRIG_FORCE","BTN_TR_Force",   "scope", "button", "trig_force", ["BTN_TR_Force_lbl"]),
        ("GDS_SK_COUPLING",   "SOFTKEY_0",      "scope", "button", "coupling1", []),
        ("GDS_SK_INVERT",     "SOFTKEY_2",      "scope", "button", "invert1", []),
        ("GDS_SK_BWLIMIT",    "SOFTKEY_3",      "scope", "button", "bw_limit", []),
        ("GDS_SK_PROBE",      "SOFTKEY_6",      "scope", "button", "probe_cycle", []),
        ("GDS_JACK_CH1",      "BNC_CH1_barrel", "scope", "jack",   "probe_cycle", ["BNC_CH1_nut", "BNC_CH1_washer", "BNC_CH1_ptfe", "BNC_CH1_core", "BNC_CH1_pin"]),
        ("GDS_JACK_CH2",      "BNC_CH2_barrel", "scope", "jack",   "probe2_cycle", ["BNC_CH2_nut", "BNC_CH2_washer", "BNC_CH2_ptfe", "BNC_CH2_core", "BNC_CH2_pin"]),
        # --- GDM-8341 ---
        ("GDM_BTN_DCV",       "GDM_B1_0",       "dmm", "button", "DCV", ["GDM_L1_0"]),
        ("GDM_BTN_ACV",       "GDM_B1_1",       "dmm", "button", "ACV", ["GDM_L1_1"]),
        ("GDM_BTN_OHM",       "GDM_B1_2",       "dmm", "button", "OHM", ["GDM_L1_2"]),
        ("GDM_BTN_DIODE",     "GDM_B1_3",       "dmm", "button", "DIODE", ["GDM_L1_3"]),
        ("GDM_BTN_FREQ",      "GDM_B1_4",       "dmm", "button", "FREQ", ["GDM_L1_4"]),
        ("GDM_BTN_2ND",       "GDM_B1_5",       "dmm", "button", "2ND", ["GDM_L1_5"]),
        ("GDM_BTN_REL",       "GDM_B2_0",       "dmm", "button", "REL", ["GDM_L2_0"]),
        ("GDM_BTN_HOLD",      "GDM_B2_2",       "dmm", "button", "HOLD", ["GDM_L2_2"]),
        ("GDM_BTN_AUTO",      "GDM_AUTO_ENTER", "dmm", "button", "AUTO", ["GDM_L_AUTO"]),
        ("GDM_BTN_RANGE_UP",  "GDM_NAV_UP",     "dmm", "button", "RANGE_UP", []),
        ("GDM_BTN_RANGE_DN",  "GDM_NAV_DN",     "dmm", "button", "RANGE_DN", []),
        ("GDM_JACK_V",        "GDM_J_V",        "dmm", "jack",   "probes_cycle", ["GDM_J_V_collar", "GDM_J_V_in"]),
        # --- GPE-2323 ---
        ("GPE_KNOB_CH1_V",    "GPE_KNOB_CH1_V", "psu", "knob",   "ch1_v", []),
        ("GPE_KNOB_CH1_I",    "GPE_KNOB_CH1_I", "psu", "knob",   "ch1_i", []),
        ("GPE_KNOB_CH2_V",    "GPE_KNOB_CH2_V", "psu", "knob",   "ch2_v", []),
        ("GPE_KNOB_CH2_I",    "GPE_KNOB_CH2_I", "psu", "knob",   "ch2_i", []),
        ("GPE_BTN_SERIES",    "GPE_BTN_SERIES", "psu", "button", "mode_series", []),
        ("GPE_BTN_PARALLEL",  "GPE_BTN_PARALLEL","psu","button", "mode_parallel", []),
        ("GPE_BTN_SETVIEW",   "GPE_BTN_SETVIEW","psu", "button", "mode_indep", []),
        ("GPE_BTN_OUTPUT",    "GPE_BTN_ONOFF",  "psu", "button", "output", []),
        # --- Hantek HDG3000B ---
        ("HAN_KNOB_MAIN",     "HK_JOG",         "hantek", "knob",   "freq", []),
        ("HAN_BTN_WAVE",      "HK_G_Wave",      "hantek", "button", "wave_next", ["HK_LG_Wave"]),
        ("HAN_BTN_OUT1",      "HK_OUT1_btn",    "hantek", "button", "output1", []),
        ("HAN_BTN_LOAD",      "HK_G_Setting",   "hantek", "button", "load50", ["HK_LG_Setting"]),
        ("HAN_SK_FREQ",       "HK_SK_1",        "hantek", "button", "param_freq", []),
        ("HAN_SK_AMP",        "HK_SK_2",        "hantek", "button", "param_amp", []),
        ("HAN_SK_OFFSET",     "HK_SK_3",        "hantek", "button", "param_offset", []),
        ("HAN_SK_PHASE",      "HK_SK_4",        "hantek", "button", "param_phase", []),
        ("HAN_BTN_LEFT",      "HK_NAV_L",       "hantek", "button", "val_down", ["HK_L_L"]),
        ("HAN_BTN_RIGHT",     "HK_NAV_R",       "hantek", "button", "val_up", ["HK_L_R"]),
        ("HAN_BTN_PWR",       "HK_PWR",         "hantek", "button", "output1", []),
    ]

    excluded_from_chassis = set()
    controls_manifest = []
    for cid, obj_name, dev, kind, action, extras in CONTROL_SPECS:
        root_obj = bpy.data.objects.get(obj_name)
        if not root_obj:
            continue
        group_objs = [root_obj]
        for child in root_obj.children_recursive:
            group_objs.append(child)
        for en in extras:
            eo = bpy.data.objects.get(en)
            if eo:
                group_objs.append(eo)
        for go in group_objs:
            excluded_from_chassis.add(go.name)

        pos, quat, normal = _gltf_pos_quat_panel(root_obj.matrix_world)
        clones = _clone_for_origin(group_objs, root_obj.matrix_world)
        rel_glb = f"controls/{cid}.glb"
        _export_selected_glb(clones, os.path.join(assets_dir, rel_glb))
        _cleanup_clones(clones)

        controls_manifest.append({
            "id": cid,
            "device": dev,
            "kind": kind,
            "action": action,
            "glb": rel_glb,
            "pos": pos,
            "quat": quat,
            "normal": normal,
        })

    # 3. Objetos dinámicos (cables/puntas/resistencias estáticas de Cycles) que NO van al chasis base
    dynamic_prefixes = (
        "SONDA_", "PROBE_", "GDM_PLUG_", "GDM_PIN_", "GDM_CABLE_",
        "HK_OUT1_PLUG", "HK_CABLE_", "HK_PIN_",
        "GPE_PLUG_", "GPE_CABLE_",
        "PB_R1", "PB_R2", "PB_JUMPER_",
    )
    skip_exact = {
        "PANTALLA_5V", "PANTALLA_3V33", "PANTALLA_CRISTAL",
        "GDM_PANTALLA", "GDM_PANTALLA_CRISTAL",
        "HK_PANTALLA", "HK_PANTALLA_CRISTAL",
        "GPE_PANTALLA", "GPE_PANTALLA_CRISTAL",
    }

    # 4. Terminales físicos exactos (H06) y marco de protoboard 1660 pts
    def _pt(v: Vector):
        gv = _to_gltf_vec(v)
        return [float(gv.x), float(gv.y), float(gv.z)]

    terminals = {
        "GDS_CH1": _pt(gds["bnc_ch1_world"]),
        "GDS_CH2": _pt(gds["bnc_ch2_world"]),
        "GDM_HI":  _pt(gdm["plug_r_world"]),
        "GDM_MA":  _pt(gdm["plug_ma_world"]),
        "GDM_COM": _pt(gdm["plug_k_world"]),
        "GPE_CH1_POS": _pt(gpe["plug_p_world"]),
        "GPE_CH1_NEG": _pt(gpe["plug_n_world"]),
        "GPE_GND":     _pt(gpe["gnd_world"]),
        "GPE_CH2_POS": _pt(gpe["ch2p_world"]),
        "GPE_CH2_NEG": _pt(gpe["ch2n_world"]),
        "HAN_OUT1": _pt(hk["out1_world"]),
        "HAN_OUT2": _pt(hk["out2_world"]),
        "BP:0": _pt(bench["bp_green_w"]),
        "BP:1": _pt(bench["bp_blue_w"]),
        "BP:2": _pt(bench["bp_yellow_w"]),
    }

    bp_piv = bench["board_piv"]
    bp_mw = bp_piv.matrix_world
    bp_r3 = bp_mw.to_3x3().normalized()
    # Base local de protoboard en glTF Y-up (+X entlang filas, +Z = +Y_blender columna, +Y_up = +Z_blender altura)
    bp_ux = _to_gltf_vec(bp_r3 @ Vector((1.0, 0.0, 0.0))).normalized()
    bp_uy = _to_gltf_vec(bp_r3 @ Vector((0.0, 0.0, 1.0))).normalized()
    bp_uz = _to_gltf_vec(bp_r3 @ Vector((0.0, -1.0, 0.0))).normalized()
    bp_mg = Matrix((bp_ux, bp_uy, bp_uz)).transposed()
    bp_qg = bp_mg.to_quaternion()

    manifest = {
        "version": 2,
        "screens": anchors,
        "controls": controls_manifest,
        "terminals": terminals,
        "breadboard": {
            "pos": _pt(bp_mw.translation),
            "quat": [float(bp_qg.w), float(bp_qg.x), float(bp_qg.y), float(bp_qg.z)],
            "axis_row_blender_x": [float(_to_gltf_vec(bp_r3 @ Vector((1.0, 0.0, 0.0))).x),
                                   float(_to_gltf_vec(bp_r3 @ Vector((1.0, 0.0, 0.0))).y),
                                   float(_to_gltf_vec(bp_r3 @ Vector((1.0, 0.0, 0.0))).z)],
            "axis_col_blender_y": [float(_to_gltf_vec(bp_r3 @ Vector((0.0, 1.0, 0.0))).x),
                                   float(_to_gltf_vec(bp_r3 @ Vector((0.0, 1.0, 0.0))).y),
                                   float(_to_gltf_vec(bp_r3 @ Vector((0.0, 1.0, 0.0))).z)],
            "axis_up_blender_z":  [float(_to_gltf_vec(bp_r3 @ Vector((0.0, 0.0, 1.0))).x),
                                   float(_to_gltf_vec(bp_r3 @ Vector((0.0, 0.0, 1.0))).y),
                                   float(_to_gltf_vec(bp_r3 @ Vector((0.0, 0.0, 1.0))).z)],
            "pitch": 0.00254,
            "row0_x": -0.070,
            "strip_ys": [0.025, -0.025],
            # IDs 0..3 are fixed by the legacy bench format. Two strips x four rails.
            "rail_ys": [0.046, 0.0435, 0.004, -0.046, 0.0065, -0.004, -0.0065, -0.0435],
            "top_z": 0.0133,
        },
    }
    manifest_path = os.path.join(assets_dir, "scene_manifest.json")
    with open(manifest_path, "w", encoding="utf-8") as mf:
        json.dump(manifest, mf, indent=2)
    print("MANIFEST_SAVED:", manifest_path, f"controls={len(controls_manifest)}")

    # 5. Exportar chasis + mesa/entorno estático en lab_scene.glb
    for o in list(bpy.data.objects):
        if o.type in ('FONT', 'CURVE') and not any(o.name.startswith(p) for p in dynamic_prefixes):
            if o.name in excluded_from_chassis or o.name in skip_exact:
                continue
            bpy.ops.object.select_all(action='DESELECT')
            o.select_set(True)
            bpy.context.view_layer.objects.active = o
            try:
                bpy.ops.object.convert(target='MESH')
            except Exception:
                pass

    bpy.ops.object.select_all(action='DESELECT')
    for o in bpy.data.objects:
        if o.hide_render:
            continue
        nm = o.name
        if "polvo" in nm.lower() or nm in skip_exact or nm in excluded_from_chassis or nm.startswith("VENTANA_REFLEJO"):
            continue
        if any(nm.startswith(p) for p in dynamic_prefixes):
            continue
        if o.type in ('MESH', 'EMPTY', 'CURVE'):
            o.select_set(True)

    bpy.ops.export_scene.gltf(
        filepath=os.path.join(assets_dir, "lab_scene.glb"),
        export_format='GLB',
        use_selection=True,
        export_apply=True,
        export_materials='EXPORT',
        export_yup=True,
    )
    # Keep the bevel and UVs exported by Blender; only cut the registered top
    # face, after tessellation and before producing any optimisation candidate.
    from board_cavities import perforate
    perforate(os.path.join(assets_dir, "lab_scene.glb"))
    print("GLB_EXPORTED:", os.path.join(assets_dir, "lab_scene.glb"))
    # Optional QA candidate; original runtime GLB is never replaced.
    candidate_dir = os.environ.get("LAB_MESHOPT_CANDIDATE_DIR")
    if candidate_dir:
        from meshoptimizer_stage import optimize_candidate
        optimize_candidate(os.path.join(assets_dir, "lab_scene.glb"), candidate_dir)
