#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
Escena 3D Fotorrealista del Laboratorio de Ingeniería Electrónica del TEC (San Carlos).
Modelos paramétricos de alta fidelidad con texturas UV 4K y pantallas vivas desde labengine (C++):
  - GW Instek GDS-1202B (384x208x127.3 mm, perillas estriadas gris claro, 7+5 softkeys, USB/2V/BNC)
  - GW Instek GDM-8341 (265x107x302 mm, display VFD, pad 4 vías Auto/Enter, 4 jacks + plugs)
  - Hantek HDG3000B serie (308x110x232 mm, bumpers de goma, 6 softkeys, teclado, jog, Output 1/2)
  - Protoboard verde doble con 3 bornes (verde/azul/amarillo) y mesón azul marino laminado

Uso (Blender 5.1, Cycles HIP GPU en RX 9060 XT):
  blender.exe --background --python blender/build_scene.py -- --mode still --camera close --out evidencias/3d/frontal_close_5v.png --samples 128
  blender.exe --background --python blender/build_scene.py -- --mode export --out blender/assets/lab_scene.glb
"""
import json, math, os, subprocess, sys
from pathlib import Path
from mathutils import Vector

HERE = os.path.dirname(os.path.abspath(__file__))
if HERE not in sys.path:
    sys.path.insert(0, HERE)
ROOT = os.path.abspath(os.path.join(HERE, ".."))

import bpy
from materials import make_mat, cable, look_at, enable_gpu_cycles
from gds1202b import build_gds1202b
from instruments import build_gdm8341, build_hantek_hdg3000b, build_breadboard_and_bench, build_gpe2323

ARGS = {}
argv = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
for i, a in enumerate(argv):
    if a.startswith("--") and i + 1 < len(argv):
        ARGS[a[2:]] = argv[i + 1]

TEX_DIR = os.path.join(HERE, "textures")
SCR_DIR = os.path.join(HERE, "screens")
STATE_DIR = os.path.join(HERE, "state")
os.makedirs(SCR_DIR, exist_ok=True)
os.makedirs(STATE_DIR, exist_ok=True)

_LAB_PY = r"D:\DevTools\Python311\python.exe"
_CLI_LAB = os.path.join(ROOT, "build", "lab_cli.exe")
_CLI_DIV = os.path.join(ROOT, "build", "divisor_cli.exe")

def _ensure_initial_assets():
    # Asegurar texturas UV 4K y pantallas iniciales desde el motor C++
    # Siempre regenerar paneles: condicionados a existencia, los cambios de
    # tools/make_panel_textures.py quedaban invisibles (sesion 39).
    subprocess.run([_LAB_PY, os.path.join(ROOT, "tools", "make_panel_textures.py")], check=True)
    cli = _CLI_DIV if os.path.exists(_CLI_DIV) else _CLI_LAB
    s5 = os.path.join(STATE_DIR, "divisor_sin_sonda.json")
    s3 = os.path.join(STATE_DIR, "divisor_con_sonda.json")
    sh = os.path.join(STATE_DIR, "hantek.json")
    subprocess.run([cli, "--probe", "off", "--out", s5], check=True, capture_output=True)
    subprocess.run([cli, "--probe", "1x", "--out", s3], check=True, capture_output=True)
    subprocess.run([cli, "--probe", "off", "--wave", "sine", "--freq", "100", "--vpp", "10", "--out", sh], check=True, capture_output=True)
    subprocess.run([_LAB_PY, os.path.join(ROOT, "tools", "make_scope_screen.py"), s5, os.path.join(SCR_DIR, "screen_5V.png"), "2.0"], check=True)
    # S45: sin --menu: rejilla llena como IMG_0073 (el menu lateral era invencion
    # para acercamientos; los operadores en vivo ya generaban sin menu).
    subprocess.run([_LAB_PY, os.path.join(ROOT, "tools", "make_scope_screen.py"), s3, os.path.join(SCR_DIR, "screen_3V33.png"), "2.0", "--ghost", "5.0"], check=True)
    subprocess.run([_LAB_PY, os.path.join(ROOT, "tools", "make_dmm_screen.py"), "5.0000", os.path.join(SCR_DIR, "dmm_screen.png")], check=True)
    subprocess.run([_LAB_PY, os.path.join(ROOT, "tools", "make_hantek_screen.py"), sh, os.path.join(SCR_DIR, "hantek_screen.png")], check=True)
    subprocess.run([_LAB_PY, os.path.join(ROOT, "tools", "make_psu_screen.py"), s5, os.path.join(SCR_DIR, "psu_screen.png")], check=True)

_ensure_initial_assets()

def clean_scene():
    bpy.ops.object.select_all(action='SELECT')
    bpy.ops.object.delete()
    for block in (bpy.data.meshes, bpy.data.curves, bpy.data.materials, bpy.data.cameras, bpy.data.lights, bpy.data.images):
        for item in list(block):
            if item.users == 0:
                block.remove(item)

clean_scene()

# --- Construcción modular de instrumentos y entorno ---
SCOPE_X, SCOPE_Y = -0.10, 0.16
bench = build_breadboard_and_bench(TEX_DIR, loc=(-0.17, -0.24, 0.0), rot=(0, 0, math.radians(-6)))
gds = build_gds1202b(TEX_DIR, os.path.join(SCR_DIR, "screen_5V.png"), scope_x=SCOPE_X, scope_y=SCOPE_Y)
gdm = build_gdm8341(TEX_DIR, os.path.join(SCR_DIR, "dmm_screen.png"), loc=(0.52, 0.17, 0.004), rot=(-0.30, 0, -0.16))
hk  = build_hantek_hdg3000b(TEX_DIR, os.path.join(SCR_DIR, "hantek_screen.png"), loc=(-0.74, 0.26, 0.004), rot=(-0.06, 0, 0.30))
gpe = build_gpe2323(TEX_DIR, os.path.join(SCR_DIR, "psu_screen.png"), loc=(0.88, 0.18, 0.0), rot=(0.0, 0.0, -0.34))

probe_piv = gds["probe_piv"]
pparts = gds["pparts"]
bnc_pt = gds["bnc_pt"]
scr5 = gds["scr5"]
jog_piv = hk["jog_piv"]

# Segundo plano de pantalla para frame 33 de animación histórica
from materials import screen_mat
_scr3_mat = screen_mat("PANTALLA_3V33_MAT", os.path.join(SCR_DIR, "screen_3V33.png"), strength=1.1)  # s52: fondo emitido mas bajo
bpy.ops.mesh.primitive_plane_add(size=1.0, location=scr5.location, rotation=(math.pi / 2, 0, 0))
scr3 = bpy.context.active_object; scr3.name = "PANTALLA_3V33"
scr3.dimensions = (0.154, 0.093, 0)
bpy.ops.object.transform_apply(location=False, rotation=False, scale=True)
scr3.data.materials.append(_scr3_mat)
scr3.parent = scr5.parent
scr3.matrix_parent_inverse = scr5.matrix_parent_inverse
scr3.hide_render = True

# Cables entre instrumentos y protoboard con entrada vertical limpia a los hoyos
_m_cr = make_mat("c_rojo", (0.62, 0.040, 0.032), 0.36, noise_rough=True, grain=600)
_m_ck = make_mat("c_negro", (0.018, 0.018, 0.020), 0.34, noise_rough=True, grain=600)
_m_pin = make_mat("c_pin_metal", (0.76, 0.77, 0.79), 0.20, metallic=1.0)
nw, r2w, inw = bench["node_world"], bench["r2_world"], bench["in_world"]
from materials import cyl_z as _cyl_z
_cyl_z("GDM_PIN_R", (nw.x, nw.y, nw.z + 0.002), 0.0007, 0.011, _m_pin, verts=16)
_cyl_z("GDM_PIN_K", (r2w.x, r2w.y, r2w.z + 0.002), 0.0007, 0.011, _m_pin, verts=16)
_cyl_z("HK_PIN_OUT1", (inw.x, inw.y, inw.z + 0.002), 0.0007, 0.011, _m_pin, verts=16)
cable("GDM_CABLE_ROJO", [tuple(gdm["plug_r_world"]), (0.38, -0.04, 0.04), (0.08, -0.14, 0.016),
                           (nw.x + 0.02, nw.y - 0.01, 0.025), (nw.x, nw.y, 0.022), (nw.x, nw.y, 0.014)], _m_cr, 0.0012)
cable("GDM_CABLE_NEGRO", [tuple(gdm["plug_k_world"]), (0.45, -0.05, 0.03), (0.18, -0.16, 0.012),
                            (r2w.x + 0.02, r2w.y - 0.01, 0.025), (r2w.x, r2w.y, 0.022), (r2w.x, r2w.y, 0.014)], _m_ck, 0.0012)
cable("HK_CABLE_OUT1", [tuple(hk["out1_world"]), (-0.54, -0.06, 0.016), (-0.34, -0.16, 0.012),
                          (inw.x - 0.02, inw.y - 0.01, 0.025), (inw.x, inw.y, 0.022), (inw.x, inw.y, 0.014)], _m_ck, 0.0014)
bp_g, bp_b = bench["bp_green_w"], bench["bp_blue_w"]
cable("GPE_CABLE_POS", [tuple(gpe["plug_p_world"]), (0.68, -0.10, 0.018), (0.28, -0.22, 0.010),
                          (bp_g.x - 0.03, bp_g.y - 0.02, 0.024), tuple(bp_g)], _m_cr, 0.0014)
cable("GPE_CABLE_NEG", [tuple(gpe["plug_n_world"]), (0.72, -0.14, 0.016), (0.30, -0.26, 0.010),
                          (bp_b.x - 0.03, bp_b.y - 0.02, 0.024), tuple(bp_b)], _m_ck, 0.0014)

# Montones de polvo sobre la mesa junto a las bases de los instrumentos (gravedad)
from materials import dust_mat as _dust_mat_bench
for _px, _py in ((-0.28, -0.02), (0.10, 0.02), (0.52, -0.06), (-0.62, 0.08)):
    bpy.ops.mesh.primitive_ico_sphere_add(subdivisions=2, radius=0.012, location=(_px, _py, 0.0012))
    _pile = bpy.context.active_object; _pile.name = "POLVO_MESA"
    _pile.scale = (1.3, 0.9, 0.22)
    bpy.ops.object.transform_apply(location=False, rotation=False, scale=True)
    _pile.data.materials.append(_dust_mat_bench("polvo_mesa"))

# Ángulos sonda CH1 (reposo vs conectada al nudo del divisor)
node_world = bench["node_world"]
ang_node = math.atan2(node_world.y - bnc_pt.y, node_world.x - bnc_pt.x)
ang_rest = math.radians(-38)
probe_piv.rotation_euler = (0, 0, ang_rest)

# --- Iluminación realista de laboratorio universitario + ventana reflejada ---
def area_light(name, loc, energy, size, color=(1, 0.98, 0.94), target=None, size_y=None):
    ld = bpy.data.lights.new(name, 'AREA')
    ld.energy = energy; ld.shape = 'RECTANGLE'
    ld.size = size; ld.size_y = size_y if size_y is not None else size * 0.7
    ld.color = color
    o = bpy.data.objects.new(name, ld); bpy.context.collection.objects.link(o)
    o.location = loc; look_at(o, target or (SCOPE_X, 0.04, 0.09))
    return o

# Sesion 42: luz ambiental calida de laboratorio (fotos: pared beige 211,196,161,
# cast calido general) en vez de estudio frio azulado.
area_light("LUZ_VENTANA", (1.45, -0.15, 1.05), 52, 0.16, (1.0, 0.95, 0.86), target=(SCOPE_X, 0.02, 0.10), size_y=1.40)
area_light("LUZ_TECHO_L", (-0.65, -0.40, 1.45), 30, 1.2, (1.0, 0.96, 0.88), target=(-0.25, 0.06, 0.08), size_y=0.6)
area_light("LUZ_TECHO_R", (0.55, -0.45, 1.45), 28, 1.2, (1.0, 0.96, 0.88), target=(0.35, 0.06, 0.08), size_y=0.6)
area_light("LUZ_RELLENO", (0.10, -1.25, 0.55), 5, 1.2, (1.0, 0.94, 0.88), target=(0.0, 0.02, 0.09))  # s51: detras de camara mas oscuro (foto) que la sala

_sun = bpy.data.lights.new("SOL_VENTANA", 'SUN')
_sun.energy = 1.4; _sun.angle = math.radians(10.0); _sun.color = (1.0, 0.97, 0.92)
_so = bpy.data.objects.new("SOL_VENTANA", _sun); bpy.context.collection.objects.link(_so)
_so.rotation_euler = (math.radians(52), math.radians(-18), math.radians(38))

_refl_mat = make_mat("ventana_reflejo", (0.84, 0.90, 0.88), 0.4, emission=(0.84, 0.92, 0.90), emission_strength=0.18)  # s49/s51: reflejo de sala tras camara mas debil (esquinas foto med 29-37)
_refl = bpy.data.objects.new("VENTANA_REFLEJO", bpy.data.meshes.new("vrm"))
from materials import box as _box
_refl_o = _box("VENTANA_REFLEJO", (0.55, -1.85, 0.85), (0.85, 0.02, 1.15), _refl_mat, bevel=0.0)
_refl_b1 = _box("VENTANA_REFLEJO_T", (0.55, -1.836, 0.85), (0.85, 0.004, 0.028), make_mat("vrb", (0.08, 0.08, 0.08), 0.5), bevel=0.0)
_refl_b2 = _box("VENTANA_REFLEJO_M", (0.55, -1.836, 0.85), (0.028, 0.004, 1.15), bpy.data.materials["vrb"], bevel=0.0)
for _ro in (_refl_o, _refl_b1, _refl_b2):
    if hasattr(_ro, "visible_camera"):
        _ro.visible_camera = False
        _ro.visible_diffuse = False
        _ro.visible_transmission = False

world = bpy.data.worlds[0] if bpy.data.worlds else bpy.data.worlds.new("Mundo")
bpy.context.scene.world = world
world.use_nodes = True
world.node_tree.nodes["Background"].inputs[0].default_value = (0.080, 0.070, 0.055, 1)
world.node_tree.nodes["Background"].inputs[1].default_value = 0.30  # s51: sala tras camara mas oscura; ambiente general baja un poco

scene = bpy.context.scene
try: scene.view_settings.view_transform = 'AgX'
except Exception: pass
try: scene.view_settings.look = 'AgX - Medium High Contrast'
except Exception: pass
scene.view_settings.exposure = -0.35

# --- Cámaras equivalentes a las fotos reales ---
def camera(name, loc, target, lens, fstop=None):
    cd = bpy.data.cameras.new(name); cd.lens = lens; cd.sensor_width = 36.0
    if fstop:
        cd.dof.use_dof = True; cd.dof.aperture_fstop = fstop
        cd.dof.focus_distance = (Vector(target) - Vector(loc)).length
    o = bpy.data.objects.new(name, cd); bpy.context.collection.objects.link(o)
    o.location = loc; look_at(o, target)
    return o

cam_front = camera("CAM_FRONTAL", (-0.10, -0.96, 0.24), (-0.10, 0.06, 0.110), 50, 11.0)
cam_close = camera("CAM_FRONTAL_CLOSE", (-0.102, -0.82, 0.155), (-0.102, 0.08, 0.115), 70, 11.0)
cam_dmm   = camera("CAM_DMM", (0.56, -0.78, 0.28), (0.51, -0.10, 0.125), 70, 11.0)
cam_hk    = camera("CAM_HANTEK", (-0.68, -0.58, 0.22), (-0.73, 0.14, 0.068), 64, 11.0)
cam_psu   = camera("CAM_PSU", (0.72, -0.54, 0.18), (0.87, 0.02, 0.082), 55, 16.0)
cam_pb    = camera("CAM_PROTO", (-0.17, -0.40, 0.34), (-0.17, -0.24, 0.015), 55, 11.0)
cam_3q    = camera("CAM_3Q", (-1.38, -1.78, 0.90), (-0.06, 0.02, 0.095), 42, 11.0)

# Compositor glare sutil
scene.use_nodes = True
_ng = bpy.data.node_groups.new("Comp_LabTEC", 'CompositorNodeTree')
scene.compositing_node_group = _ng
_rl = _ng.nodes.new("CompositorNodeRLayers")
_gl = _ng.nodes.new("CompositorNodeGlare")
_gl.inputs["Type"].default_value = "Fog Glow"
_gl.inputs["Quality"].default_value = "High"
_gl.inputs["Threshold"].default_value = 1.15
_gl.inputs["Size"].default_value = 0.50
_gl.inputs["Strength"].default_value = 0.25
_ng.interface.new_socket(name="Image", in_out='OUTPUT', socket_type='NodeSocketColor')
_cp = _ng.nodes.new("NodeGroupOutput")
_ng.links.new(_rl.outputs["Image"], _gl.inputs["Image"])
_ng.links.new(_gl.outputs["Image"], _cp.inputs[0])

def set_engine_cycles(samples):
    enable_gpu_cycles(scene, samples)
    scene.render.film_transparent = False

def set_engine_eevee():
    for eng in ('BLENDER_EEVEE_NEXT', 'BLENDER_EEVEE'):
        try: scene.render.engine = eng; return
        except Exception: continue

# Animación histórica (mantiene compatibilidad con --mode anim y --screen 3v33)
scene.frame_start, scene.frame_end = 1, 60
knob_piv = bpy.data.objects["KNOB_CH1_SCALE"]
knob_piv.rotation_euler = (0, 0, 0); knob_piv.keyframe_insert("rotation_euler", frame=1)
knob_piv.rotation_euler = (0, -2.3, 0); knob_piv.keyframe_insert("rotation_euler", frame=22)
knob_piv.rotation_euler = (0, -2.3, 0); knob_piv.keyframe_insert("rotation_euler", frame=60)
probe_piv.rotation_euler = (0, 0, ang_rest); probe_piv.keyframe_insert("rotation_euler", frame=1)
probe_piv.rotation_euler = (0, 0, ang_node); probe_piv.keyframe_insert("rotation_euler", frame=32)
probe_piv.rotation_euler = (0, 0, ang_node); probe_piv.keyframe_insert("rotation_euler", frame=60)
for f, h5, h3 in ((1, False, True), (32, False, True), (33, True, False), (60, True, False)):
    scr5.hide_render = h5; scr5.keyframe_insert("hide_render", frame=f)
    scr3.hide_render = h3; scr3.keyframe_insert("hide_render", frame=f)
scene.frame_set(1)

# --- Camino operativo EN VIVO (operadores LabTEC) ---
LAB_STATE = {"probe": "off", "screen_attn": 1}
GEN_STATE = {"wave": "sine"}
_GEN_WAVES = ["sine", "square", "triangle", "ramp", "noise"]

def _lab_recompute():
    mode_probe = LAB_STATE["probe"]
    state_json = os.path.join(STATE_DIR, "live.json")
    subprocess.run([_CLI_DIV, "--probe", mode_probe, "--out", state_json], check=True, capture_output=True)
    st = json.loads(open(state_json, encoding="utf-8").read())
    probe_attn = 10 if mode_probe == "10x" else 1
    factor = LAB_STATE["screen_attn"] / probe_attn
    live_png = os.path.join(SCR_DIR, "screen_live.png")
    cmd = [_LAB_PY, os.path.join(ROOT, "tools", "make_scope_screen.py"),
           state_json, live_png, "2.0", "--factor", str(factor)]
    if mode_probe != "off":
        cmd += ["--ghost", "5.0"]
    subprocess.run(cmd, check=True, capture_output=True)
    for o in (probe_piv, scr5, scr3):
        if o.animation_data:
            o.animation_data_clear()
    scr5.hide_render = False
    scr3.hide_render = True
    probe_piv.rotation_euler = (0, 0, ang_rest if mode_probe == "off" else ang_node)
    for o in pparts:
        if o.name in ("SONDA_PLUG_10X", "SONDA_ANILLO_10X"):
            o.hide_render = mode_probe != "10x"
        elif o.name in ("SONDA_PLUG", "SONDA_ANILLO"):
            o.hide_render = mode_probe == "10x"
    img = bpy.data.images.get("screen_5V.png")
    if img:
        img.filepath_raw = live_png
        img.reload()
    bpy.context.view_layer.update()
    shown = st["v_mid_dc"] * factor
    print(f"LAB: probe={mode_probe} solver={st['v_mid_dc']:.6f} V factor={factor:g} mostrado={shown:.4f} V")
    return st, shown

def _lab_recompute_hantek():
    state_json = os.path.join(STATE_DIR, "hantek_live.json")
    subprocess.run([_CLI_DIV, "--probe", "off", "--wave", GEN_STATE["wave"], "--out", state_json],
                   check=True, capture_output=True)
    live_png = os.path.join(SCR_DIR, "hantek_live.png")
    subprocess.run([_LAB_PY, os.path.join(ROOT, "tools", "make_hantek_screen.py"), state_json, live_png],
                   check=True, capture_output=True)
    img = bpy.data.images.get("hantek_screen.png")
    if img:
        img.filepath_raw = live_png
        img.reload()
    jog_piv.rotation_euler.y += 0.6
    bpy.context.view_layer.update()
    st = json.loads(open(state_json, encoding="utf-8").read())
    print(f"LAB-GEN: wave={GEN_STATE['wave']} trace_max={max(st['gen']['trace']):.3f}")
    return st

class LAB_OT_ProbeOff(bpy.types.Operator):
    bl_idname = "lab.probe_off"; bl_label = "Desconectar sonda"
    def execute(self, context): LAB_STATE["probe"] = "off"; _lab_recompute(); return {'FINISHED'}

class LAB_OT_Probe1x(bpy.types.Operator):
    bl_idname = "lab.probe_1x"; bl_label = "Conectar sonda 1x (1 MOhm)"
    def execute(self, context): LAB_STATE["probe"] = "1x"; _lab_recompute(); return {'FINISHED'}

class LAB_OT_Probe10x(bpy.types.Operator):
    bl_idname = "lab.probe_10x"; bl_label = "Conectar sonda 10x (10 MOhm)"
    def execute(self, context): LAB_STATE["probe"] = "10x"; _lab_recompute(); return {'FINISHED'}

class LAB_OT_Screen1x(bpy.types.Operator):
    bl_idname = "lab.screen_1x"; bl_label = "Pantalla: ajuste 1x"
    def execute(self, context): LAB_STATE["screen_attn"] = 1; _lab_recompute(); return {'FINISHED'}

class LAB_OT_Screen10x(bpy.types.Operator):
    bl_idname = "lab.screen_10x"; bl_label = "Pantalla: ajuste 10x (no cambia la carga)"
    def execute(self, context): LAB_STATE["screen_attn"] = 10; _lab_recompute(); return {'FINISHED'}

class LAB_OT_GenNext(bpy.types.Operator):
    bl_idname = "lab.gen_next_wave"; bl_label = "Generador: siguiente onda"
    def execute(self, context):
        GEN_STATE["wave"] = _GEN_WAVES[(_GEN_WAVES.index(GEN_STATE["wave"]) + 1) % len(_GEN_WAVES)]
        _lab_recompute_hantek(); return {'FINISHED'}

class LAB_PT_Panel(bpy.types.Panel):
    bl_idname = "LAB_PT_panel"; bl_label = "Laboratorio TEC — En Vivo"
    bl_space_type = 'VIEW_3D'; bl_region_type = 'UI'; bl_category = "LabTEC"
    def draw(self, context):
        self.layout.operator("lab.probe_off")
        self.layout.operator("lab.probe_1x")
        self.layout.operator("lab.probe_10x")
        self.layout.operator("lab.screen_1x")
        self.layout.operator("lab.screen_10x")
        self.layout.operator("lab.gen_next_wave")

for _cls in (LAB_OT_ProbeOff, LAB_OT_Probe1x, LAB_OT_Probe10x, LAB_OT_Screen1x, LAB_OT_Screen10x, LAB_OT_GenNext, LAB_PT_Panel):
    try: bpy.utils.register_class(_cls)
    except Exception: pass

# --- Guardar .blend y ejecutar modo solicitado ---
mode = ARGS.get("mode", "still")
out = ARGS.get("out", os.path.join(ROOT, "evidencias", "3d", "frontal.png"))
samples = int(ARGS.get("samples", "96"))
res = ARGS.get("res", "1600x900")
rw, rh = (int(v) for v in res.split("x"))
scene.render.resolution_x, scene.render.resolution_y = rw, rh
scene.render.resolution_percentage = 100

blend_path = os.path.join(HERE, "gds1202b_scene.blend")
bpy.ops.wm.save_as_mainfile(filepath=blend_path)
print("BLEND_GUARDADO:", blend_path)

if mode == "none":
    print("MODO none: escena construida y guardada")
elif mode == "gallery":
    set_engine_cycles(samples)
    out_dir = os.path.join(ROOT, "evidencias", "3d")
    os.makedirs(out_dir, exist_ok=True)
    shots = [
        ("frontal_close_5v.png", cam_close, 1),
        ("frontal_close_3v33.png", cam_close, 33),
        ("dmm_close.png", cam_dmm, 1),
        ("hantek_close.png", cam_hk, 1),
        ("gpe_close.png", cam_psu, 1),
        ("proto_close.png", cam_pb, 33),
        ("mesa_completa_3q.png", cam_3q, 33),
    ]
    for fname, cam_o, fr in shots:
        scene.camera = cam_o
        scene.frame_set(fr)
        scene.render.filepath = os.path.join(out_dir, fname)
        bpy.ops.render.render(write_still=True)
        print("RENDER_OK:", scene.render.filepath)
elif mode == "export":
    glb_out = os.path.abspath(out)
    assets_dir = os.path.dirname(glb_out)
    os.makedirs(assets_dir, exist_ok=True)
    # Desconectar nodos procedurales que glTF 2.0 no hornea para conservar los Base Color / Roughness reales
    for mat in bpy.data.materials:
        if not mat.use_nodes or not mat.node_tree:
            continue
        nt = mat.node_tree
        bsdf = nt.nodes.get("Principled BSDF")
        if not bsdf:
            continue
        for inp_name in ("Base Color", "Roughness", "Normal"):
            inp = bsdf.inputs.get(inp_name)
            if not inp or not inp.links:
                continue
            src_node = inp.links[0].from_node
            if inp_name == "Base Color" and src_node.type == 'TEX_IMAGE':
                continue
            for lk in list(inp.links):
                nt.links.remove(lk)
    scr3.hide_viewport = True; scr3.hide_render = True
    from export_modular import export_modular_assets
    export_modular_assets(assets_dir, bench, gds, gdm, hk, gpe)
    # Calibración mecánica/visual R8 integrada (0.000 mm contacto en 13 apoyos,
    # 10 marcadores GDS, 2 zapatas, 3 bornes BP huecos, perillas GPE esculpidas,
    # bumper gris neutro GDM-8341 y sin malla duplicada POWER_INSERTO).
    if ARGS.get("skip-r8", "0") not in ("1", "true", "yes"):
        import shutil, tempfile
        tools_dir = os.path.join(ROOT, "tools")
        with tempfile.TemporaryDirectory() as tmpdir:
            raw_copy = os.path.join(tmpdir, "raw")
            ov_dir = os.path.join(tmpdir, "overlay")
            shutil.copytree(assets_dir, raw_copy)
            subprocess.run([_LAB_PY, "-B", os.path.join(tools_dir, "gdm_faceplate.py"), raw_copy, ov_dir], check=True)
            subprocess.run([_LAB_PY, "-B", os.path.join(tools_dir, "r8_gpe_knobs.py"), "--allow-fresh-export",
                            os.path.join(raw_copy, "controls"), os.path.join(ov_dir, "controls")], check=True)
            shutil.copy2(os.path.join(ov_dir, "lab_scene.glb"), os.path.join(assets_dir, "lab_scene.glb"))
            ov_ctrl = os.path.join(ov_dir, "controls")
            if os.path.isdir(ov_ctrl):
                for fname in os.listdir(ov_ctrl):
                    if fname.endswith(".glb"):
                        shutil.copy2(os.path.join(ov_ctrl, fname), os.path.join(assets_dir, "controls", fname))
            scene_glb = os.path.join(assets_dir, "lab_scene.glb")
            r8_tmp = os.path.join(tmpdir, "lab_scene_r8.glb")
            subprocess.run([_LAB_PY, "-B", os.path.join(tools_dir, "bench_posts.py"), scene_glb], check=True)
            subprocess.run([_LAB_PY, "-B", os.path.join(tools_dir, "r8_supports.py"), scene_glb, r8_tmp], check=True)
            shutil.copy2(r8_tmp, scene_glb)
            subprocess.run([_LAB_PY, "-B", os.path.join(tools_dir, "patch_r8_glb_visuals.py"), scene_glb], check=True)
            print("R8_CALIBRATION_APPLIED:", scene_glb)
elif mode == "anim":
    set_engine_eevee()
    scene.render.film_transparent = False
    scene.camera = cam_front
    frame_dir = os.path.abspath(out)
    os.makedirs(frame_dir, exist_ok=True)
    scene.render.filepath = os.path.join(frame_dir, "frame_")
    scene.render.image_settings.file_format = 'PNG'
    bpy.ops.render.render(animation=True)
    print("ANIM_OK frames en", frame_dir)
else:
    set_engine_cycles(samples)
    camname = ARGS.get("camera", "front")
    cam_map = {"front": cam_front, "close": cam_close, "dmm": cam_dmm, "hantek": cam_hk, "psu": cam_psu, "proto": cam_pb, "3q": cam_3q}
    scene.camera = cam_map.get(camname, cam_3q)
    which = ARGS.get("screen", "5v")
    scene.frame_set(33 if which == "3v33" else 1)
    scene.render.filepath = os.path.abspath(out)
    os.makedirs(os.path.dirname(scene.render.filepath), exist_ok=True)
    bpy.ops.render.render(write_still=True)
    print("RENDER_OK:", scene.render.filepath)
