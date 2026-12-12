#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Camino operativo EN VIVO (prueba automatizada, revisión Frijol):
construye la escena, ejecuta los operadores del laboratorio
(off -> sonda 1x -> sonda 10x -> off -> factor de pantalla 10x) y verifica
en cada paso que el SOLVER (divisor_cli) y la LECTURA mostrada coinciden
con lo esperado. Renderiza un frame por paso en evidencias/3d/live/.

Ejecutar:
  blender.exe --background --python blender/test_live_path.py
"""
import json, os, sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.argv = [sys.argv[0], "--", "--mode", "none"]
exec(compile(open(os.path.join(HERE, "build_scene.py"), encoding="utf-8").read(),
             "build_scene.py", "exec"), globals())

scene = bpy.context.scene
set_engine_eevee()
scene.camera = cam_close
scene.render.resolution_x, scene.render.resolution_y = 800, 450
scene.frame_set(1)
out_dir = os.path.abspath(os.path.join(HERE, "..", "evidencias", "3d", "live"))
os.makedirs(out_dir, exist_ok=True)
scene.render.image_settings.file_format = 'PNG'

def check(name, cond, detail=""):
    print(("LIVE_OK  " if cond else "LIVE_FAIL") + f" {name} {detail}")
    if not cond:
        raise SystemExit(f"FALLO en {name}: {detail}")

def step(n, op, expect_solver, expect_shown, label):
    getattr(bpy.ops.lab, op)()
    st = json.loads(open(os.path.join(HERE, "state", "live.json"), encoding="utf-8").read())
    factor = LAB_STATE["screen_attn"] / (10 if LAB_STATE["probe"] == "10x" else 1)
    shown = st["v_mid_dc"] * factor
    check(f"paso{n} solver {label}", abs(st["v_mid_dc"] - expect_solver) < 1e-3,
          f"probe={LAB_STATE['probe']} solver={st['v_mid_dc']:.6f} esperado={expect_solver:.6f}")
    check(f"paso{n} lectura {label}", abs(shown - expect_shown) < 1e-3,
          f"mostrado={shown:.4f} esperado={expect_shown:.4f}")
    scene.render.filepath = os.path.join(out_dir, f"paso{n}.png")
    bpy.ops.render.render(write_still=True)
    return st

step(1, "probe_off", 5.0, 5.0, "sin sonda")
step(2, "probe_1x", 10.0 / 3.0, 10.0 / 3.0, "sonda 1x fisica")
step(3, "probe_10x", 100.0 / 21.0, 100.0 / 210.0, "sonda 10x fisica (pantalla aun en 1x: lee /10)")
step(4, "probe_off", 5.0, 5.0, "desconectada")
step(5, "probe_1x", 10.0 / 3.0, 10.0 / 3.0, "reconectada 1x")
bpy.ops.lab.screen_10x()
st = json.loads(open(os.path.join(HERE, "state", "live.json"), encoding="utf-8").read())
check("paso6 factor de pantalla NO cambia la carga",
      abs(st["v_mid_dc"] - 10.0 / 3.0) < 1e-3 and abs(st["v_mid_dc"] * 10 - 100.0 / 3.0) < 1e-2,
      f"solver={st['v_mid_dc']:.6f} con ajuste de pantalla 10x y sonda 1x (mostrado=33.3333)")
scene.render.filepath = os.path.join(out_dir, "paso6.png")
bpy.ops.render.render(write_still=True)

# Paso 7: generador Hantek — siguiente onda desde el panel (motor -> pantalla)
scene.camera = cam_hk
bpy.ops.lab.gen_next_wave()
gst = json.loads(open(os.path.join(HERE, "state", "hantek_live.json"), encoding="utf-8").read())
check("paso7 generador -> square", gst["gen"]["wave"] == "square"
      and max(gst["gen"]["trace"]) > 2.4 and min(gst["gen"]["trace"]) < -2.4,
      f"wave={gst['gen']['wave']} max={max(gst['gen']['trace']):.3f}")
scene.render.filepath = os.path.join(out_dir, "paso7_hantek.png")
bpy.ops.render.render(write_still=True)
print("LIVE_PATH_OK todos los pasos verificados")
