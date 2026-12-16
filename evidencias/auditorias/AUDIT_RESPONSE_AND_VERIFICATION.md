# Informe Final de Auditoría, Correcciones y Verificación (`AUDIT_RESPONSE_AND_VERIFICATION.md`)

## 1. Hallazgos Auditados y Estado de Cierre (`H01`–`H09` + Overhaul Visual)

| Código | Descripción | Estado | Dónde se corrigió y cómo se verificó |
| --- | --- | --- | --- |
| `H01` | Desacoplo estricto `probe="off"` vs voltaje teórico de nodo + capacitancia real (`14/46/10 pF`) | `CONFIRMED` | `src/lab_circuit.cpp`, `src/lab_3d/LabBridge.cpp`, `src/lab_3d/ScreenRenderer.cpp`, `tools/make_scope_screen.py`, `tools/lab_mcp_server.py`. Verificado en `engine_tests`, `lab_cli_tests`, `mcp_server_tests`, `--ui-test` (`node@20V=10.00V -> scopeIn=0.0000V`) y visualmente con BNC limpio en `evidencias/simulador/07-divisor-off-10v.png`. |
| `H02` | Ausencia de interacciones reales por mouse/rueda/arrastre en CI | `CONFIRMED` | `src/lab_3d/main.cpp` (`--ui-test` con eventos reales `QMouseEvent`/`QWheelEvent` y proyección 3D->viewport), `Main.qml` (incluyendo órbita y zoom en zona vacía). Verificado en `15/15 PASS` sin falsos positivos (`evidencias/interacciones/ui_run/ui_test_report.json`). |
| `H03` | Controles GLB no pickables individualmente en Qt Quick 3D | `CONFIRMED` | `blender/export_modular.py` exporta `58` `.glb` con origen local en pivote; `LabBridge::markSubtreePickable` + `Main.qml` `Repeater3D`. Verificado por `view3d.pick()` real sobre `58/58` controles + `PB_SURFACE` (0 decorativos). |
| `H04` | Rotación 1-2-5 bidireccional de perillas y depresión física de botones | `CONFIRMED` | `LabBridge::activateControl`, `controlAngleDeg`, `controlDepressed`, `Behavior` en `animNode`, incluyendo `GDS_KNOB_HPOS`, `GDS_KNOB_VARIABLE` y `GDS_BTN_ACQUIRE`. Verificado giro `81°->108°` con rueda +/– y arrastre en `--ui-test`. |
| `H05` | Sustitución de fuente DC provisional por **GW Instek GPE-2323** dual real (`CH1/CH2`, Indep/Series/Parallel) | `CONFIRMED` | `src/lab_circuit.{h,cpp}`, `ScreenRenderer.cpp` (7 segmentos sin cero tachado), `blender/instruments.py`. Verificado `20.0000V` serie, CV/CC paralelo, MCP `provisional: false` y `evidencias/simulador/04-gpe-2323.png`. |
| `H06` | Protoboard 1660 pts interactiva en 3D con inserción real de R/C/D y cables catenarios | `CONFIRMED` | `LabBridge::nearestBreadboardEndpoint`, `clickBreadboardPoint`, `moveComponent`, `removeComponent`, `rebuildDynamicMeshes`, `markChassisPickable`. Verificado montaje real `R3` (`2.5000V`), rechazo mismo agujero, `move` a `H:4:15..20` (`3.3333V`), `remove`, `wire` (`2->3`) y split-rail `/21` (`06_protoboard_after.png`). |
| `H07` | Disparo por flanco real en ventana temporal, Freeze `Run/Stop`, detección Nyquist/Aliasing, Invert y Cursores | `CONFIRMED` | `src/engine.{h,cpp}`, `src/lab_circuit.cpp` (`hPosDiv`, `highResAcq`), `prototipo-web/src/engine.js`, `ScreenRenderer.cpp`. Verificado `triggered=false` fuera de pico, `aliased=true` a `400/500 kHz`, reducción ruido `0.06250->0.03125 V` y Freeze en `--ui-test` (`03_gds_stop_freeze.png`). |
| `H08` | Medición real de frame time GPU/CPU/VRAM/RAM multi-resolución (`--benchmark`) y estabilidad 600 frames | `CONFIRMED` | `src/lab_3d/main.cpp` (`selectBestDxgiAdapter()` + `IDXGIAdapter3` VRAM + soak), `evidencias/benchmarks/BENCHMARK_REPORT.md` + `bench_{1080p,1440p,4k,soak_600f}.json`. Medido **`55.8–56.4 FPS`** en GPU discreta **`AMD Radeon RX 9060 XT`** (`654.5–669.2 MB` VRAM, `569–575 MB` RAM) incluso en `3840x2160` (4K). |
| `H09` | Validación estricta de manifiesto/assets y portabilidad fuera de CWD | `CONFIRMED` | `ManifestLoader.{h,cpp}`, CMake `POST_BUILD` copy, `tests/test_lab3d_packaging.py` (`3/3 OK`). |
| Visual `1.1–1.6` | Colores CH1 amarillo / CH2 cian GDS-1202B, eliminación `POWER_INSERTO`, malla 64-estrías, mesa antideslizante sin tiling, hoja EL-2110 texturizada, pared clara sin silueta oscura, placa Hantek sin texto duplicado, 7-seg GPE-2323/GDM-8341 y capturas macro `2560x1440` | `CONFIRMED` | `blender/{gds1202b,instruments,materials}.py`, `tools/{make_panel_textures,make_studio_ibl,make_scope_screen,make_psu_screen}.py`, `ScreenRenderer.cpp`, `--size 2560x1440`. Inspeccionado en `evidencias/simulador/12..15` y `evidencias/comparaciones-visuales/`. |

## 2. Estructura Auditada de `evidencias/`

- `evidencias/simulador/`: `16` capturas reales de `build/lab_3d.exe` (incluyendo tomas macro `2560x1440` `12..15`) + `2` capturas reales de `build/lab_gui.exe` (`qt2d_preset_0.png`, `qt2d_preset_1.png`).
- `evidencias/referencias-fabricantes/`: `6` imágenes de referencia reales sanitizadas (`<=1200 px`) + `PROVENANCE.md` con SHA-256 (`Equipos.zip` no copiado).
- `evidencias/comparaciones-visuales/`: `6` láminas lado a lado (`comp_01_mesa.png` .. `comp_06_protoboard.png`) comparando fotografía real vs `build/lab_3d.exe`.
- `evidencias/interacciones/ui_run/`: `ui_test_report.json` (`15/15 PASS`) y sus `6` capturas de estado antes/después.
- `evidencias/pruebas-electricas/`: `electrical_proofs.json`, `RESUMEN_PRUEBAS_ELECTRICAS.md` y `panel_curvas_y_fft.png` generados directamente desde `build/lab_cli.exe`.
- `evidencias/benchmarks/`: `bench_{1080p,1440p,4k,soak_600f}.json` y `BENCHMARK_REPORT.md` (`35` ítems en `EVIDENCE_MANIFEST.md`).
- `evidencias/3d/`: renders históricos offline de Blender Cycles etiquetados explícitamente en `README_CYCLES_ONLY.md` para no confundirse con ejecución en tiempo real.

## 3. Reproducción Directa

```powershell
cmd /c build.bat
& "D:\DevTools\CMake\bin\ctest.exe" --test-dir build --output-on-failure -V
build\lab_3d.exe --benchmark 1920x1080 --frames 180 --bench-out evidencias\benchmarks\bench_1080p.json
```
