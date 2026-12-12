# BLENDER_GDS1202B.md — Escena 3D fotorrealista (Blender 5.1.2 Cycles HIP + GLB)

## Arquitectura modular (`blender/`)

- `blender/materials.py`: Materiales PBR (`Principled BSDF` con micrograno, desgaste de aristas y rugosidad variable), GPU HIP (`AMD Radeon RX 9060 XT`) + AgX, placas UV planas locales, vidrio Fresnel y perillas estriadas.
- `blender/gds1202b.py`: **GW Instek GDS-1202B** (`384 × 208 × 127.3 mm`), UV 4K, 7+5 softkeys, perillas estriadas gris claro, USB, `2V`/GND, 3 BNCs y sonda CH1 (`PROBE_PIVOT`) con gancho y collarín rosa.
- `blender/instruments.py`:
  - **GW Instek GDM-8341** (`265 × 107 × 302 mm`): VFD dual 50,000 cuentas, 12 teclas doble leyenda, `SHIFT/EXIT`, pad 4 vías + `Auto/Enter`, plugs angulares y cable enrollado.
  - **Hantek HDG3000B serie** (`308 × 110 × 232 mm`): protectores de goma, placa trapezoidal `Hantek HDG3000B FoX` en relieve 3D, 6 softkeys, keypad 4×3, 7 teclas verdes, jog wheel y BNC Output 1/2.
  - **GW Instek GPE-2323** (`210 × 155 × 317.5 mm`): carátula UV 4K azul marino/crema con franja naranja, LCD dual 0–32 V / 3 A, 4 perillas CH1/CH2, botones `Series/Parallel/Independent`, `Set View`, `On/Off` verde, `POWER` y 5 jacks banana con cables CH1+/- hacia bornes de protoboard.
  - **Protoboard doble MB-102 verde con 3 bornes** (`Verde`, `Azul`, `Amarillo`) + mesón azul marino del TEC.
- `blender/build_scene.py`: Cámaras `front`, `close`, `dmm`, `hantek`, `psu`, `proto`, `3q`; exporta `blender/assets/lab_scene.glb` + `blender/assets/screen_anchors.json` para `build/lab_3d.exe`.
