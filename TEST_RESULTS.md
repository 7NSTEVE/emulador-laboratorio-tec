# TEST_RESULTS.md — Evidencias ejecutadas y resultados exactos

_Actualizado: 2026-12-12 tras el cierre integral de P0–P5 (Fases 3–9). Todas las pruebas se ejecutaron en una sola corrida limpia sobre la compilación Release MSVC x64 (`19.44`) + C++23 + Qt `6.8.3` + `ngspice-47` + KiCad `10.0.3` en Windows 11 Pro (`AMD Ryzen 7 5700G`, `48 GB RAM`, `AMD Radeon RX 9060 XT 16 GB`)._

## Suite Unificada `CTest` (`22/22` objetivos — `100% tests passed, 0 tests failed`)

Comando exacto ejecutado sobre los binarios y escena 3D finales:
`"D:\DevTools\CMake\bin\ctest.exe" --test-dir "D:\Proyectos\Emulador Electrónica\build" --output-on-failure`
Resultado directo: **`Command exited with code 0`** · **`100% tests passed, 0 tests failed out of 22`** · **`Total Test time (real) = 403.17 sec`**.

| # | Objetivo CTest | Duración | Resultado / Conteo Verificado | Estado |
| --- | --- | ---: | --- | --- |
| 1 | `engine_tests` | `0.82 s` | **`140 ok, 0 fallos`** (MNA+BE, divisor `off/1x/10x`, Shockley/PN `Vcrit`, Zener, BJT NPN/PNP, NMOS, OPAMP, NE555, POT, FUSE, SW, LDR, daño persistente, Lab 8, Lab 10 pre-roll, FFT Radix-2, XY, CSV) | `CONFIRMED` |
| 2 | `ai_key_rotation_tests` | `0.12 s` | **`43 ok, 0 fallos`** (17 proveedores IA, bóveda Windows Credential Manager/DPAPI, `401/402/403/429/400`, rotación `429→401→200`, `failover`/`round_robin`, Azure `?api-version=...`, Anthropic/Gemini) | `CONFIRMED` |
| 3 | `lm3914_tests` | `0.01 s` | **`70 passed, 0 failed`** (datasheet LM3914, `VREF = 1.25 V`, 10 comparadores, BAR/DOT, térmica + 4 verificaciones `.op` en `ngspice-47`) | `CONFIRMED` |
| 4 | `arduino_uno_tests` | `0.01 s` | **`70 passed, 0 failed`** (ATmega328P AVR, Intel `.hex`, UART0, PWM, ADC 10b, LCD 16×2, HC-SR04/servo/NTC/LDR, 5 sketches, acoplamiento Thevenin MNA) | `CONFIRMED` |
| 5 | `fases3_5_physics_tests` | `0.16 s` | **`37 passed, 0 failed`** (no idealidades, daño enclavado, Zener `1N4733A` `5.2149 V`, BJT/MOSFET/OPAMP, GDM `DBM`/`DCACV`/`MIN-MAX`, GDS `XY`/`CH1*CH2`) | `CONFIRMED` |
| 6 | `kicad_exporter_tests` | `0.08 s` | **`190 passed, 0 failed`** (generador `.kicad_sch`, SVG 2D blueprint, BOM `.csv`, `.cir`, etiquetas de red y asignación de pines) | `CONFIRMED` |
| 7 | `tec_labs_catalog_tests` | `0.03 s` | **`80 passed, 0 failed`** (14 prácticas oficiales TEC EL-2110: Labs 1–10 partes A/B + Proyecto 1 LM3914 y rúbricas de evaluación) | `CONFIRMED` |
| 8 | `js_oracle_tests` | `0.09 s` | **`58 ok, 0 fallos`** (paridad oráculo JS `prototipo-web/src/engine.js` con solver C++ y riel dividido `/21`) | `CONFIRMED` |
| 9 | `divisor_cli_tests` | `0.66 s` | **`RESULTADO: TODO OK`** (`divisor_cli.exe` metrológico `off/1x/10x`) | `CONFIRMED` |
| 10 | `rc_step_export` | `1.37 s` | **`PASS`** (`1,001` muestras lógicas, error máximo `0.02488 V` contra solución analítica RC) | `CONFIRMED` |
| 11 | `rc_ntc_reference` | `1.23 s` | **`11 + 5 reference cases passed`** (11 puntos RC + 5 puntos térmicos NTC `0..80 °C`) | `CONFIRMED` |
| 12 | `lab_cli_tests` | `1.15 s` | **`PASS`** (presets, H01, H05 GPE dual/serie/paralelo, H07 trigger y detección aliasing `500 kHz`) | `CONFIRMED` |
| 13 | `mcp_server_tests` | `59.00 s` | **`PASS`** (puente MCP `stdio` JSON-RPC 2.0 en modo headless, presets, pines, SPICE, CSV y Lab 8) | `CONFIRMED` |
| 14 | `analytical_crosscheck` | `0.50 s` | **`CROSSCHECK ANALITICO: 100% verificado`** (divisor `10/18/24 V`, Shockley bisección, Wheatstone, DCI `90.91 mA`) | `CONFIRMED` |
| 15 | `ngspice_crosscheck_tests` | `2.59 s` | **`17/17 OK (0 fallos)`** (`ngspice-47`: RC GPE `0.4123 %`, RC Hantek `50 Ω` `0.5478 %`, Lab 8 `0.0034 %`, divisor/Wheatstone/1N4148/CC `0.0000–0.0005 %`, fallback DLL ausente) | `CONFIRMED` |
| 16 | `kicad_cli_verify` | `4.43 s` | **`5/5 schematics passed, 0 failed`** (`kicad-cli.exe 10.0.3` real: `sch export svg` + `sch erc` con **0 errores ERC**) | `CONFIRMED` |
| 17 | `lab3d_support_contact` | `0.13 s` | **`PASS`** (`154,847` triángulos verificados, `0.000 mm` contacto de los 13 apoyos sobre la mesa en `lab_scene.glb` parcheado) | `CONFIRMED` |
| 18 | `lab3d_anchors` | `0.11 s` | **`PASS`** (`1,764/1,764` centros de orificio validados a `1 µm` + 3 bornes BP huecos con anclas en collares) | `CONFIRMED` |
| 19 | `lab3d_packaging_tests` | `5.99 s` | **`3/3 OK`** (CWD ajeno `exit=0`, `--assets` vacíos `exit=3`, manifiesto corrupto `exit=3`) | `CONFIRMED` |
| 20 | `mcp_live_bridge_tests` | `9.46 s` | **`PASS`** (`69` herramientas MCP en vivo, CSRF `403`, token `401`, OpenAI `429→401→200`, Anthropic, Gemini, Azure `?api-version=2024-10-21`, 0 secretos en texto plano, captura `mcp_live_ai_panel.png`) | `CONFIRMED` |
| 21 | `lab3d_external_os_input_tests` | `69.97 s` | **`9/9 PASS (0 fails)`** (`Win32 SendInput` real: rueda, órbita, clics OS sobre GDS/GDM/GPE/Hantek/protoboard, `Ctrl+Z/Y`, video `.mp4` **`30.0 FPS`**, `12.40 s`, `372` cuadros, `2560×1600`, `31,986,199 B`) | `CONFIRMED` |
| 22 | `lab3d_ui_qt_events` | `245.25 s` | **`119/119 PASS (0 fails)`** (`evidencias/interacciones/ui_run/ui_test_report.json`, incluyendo `panel_3d_click_dispatch: 93/93`, R4/R5/R8, montaje libre RC, pin desconectado y NTC) | `CONFIRMED` |

## Benchmarks GPU Multi-Resolución (`AMD Radeon RX 9060 XT`, 90 cuadros medidos)

| Resolución | Archivo JSON | Avg FPS | Median (ms) | p99 (ms) | 1 % Low FPS | Carga (ms) | RAM Working Set | GPU VRAM Usada |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| `1920×1080` | `evidencias/benchmarks/bench_final_1080p.json` | **`53.84`** | `16.70` | `58.02` | `17.24` | `2036.4` | `808.94 MB` | `788.25 MB` |
| `2560×1440` | `evidencias/benchmarks/bench_final_1440p.json` | **`54.94`** | `16.67` | `56.04` | `17.84` | `1886.1` | `811.55 MB` | `805.25 MB` |
| `3840×2160` (4K) | `evidencias/benchmarks/bench_final_4k.json` | **`51.45`** | `16.77` | `59.94` | `16.68` | `1928.2` | `809.98 MB` | `804.50 MB` |

## Empaquetado Portable Autocontenido (`tools/package_release.py --verify`)

- Carpeta generada: `D:\Proyectos\Emulador Electrónica\dist\Emulador-TEC-EL2110-portable\` (`1,450` archivos, `154,026,151 B`, `ngspice_dll=True` junto con `sndfile.dll`, `samplerate.dll` y `libomp140.x86_64.dll`).
- Manifiesto de integridad: `SHA256SUMS.txt` (`192,327 B`, SHA-256 `9883a13778c477d32af45f028e74318856831e1a487a604bd5a1e136d4355691`).
- Verificación independiente en directorio temporal aislado (`PATH = C:\Windows\System32;C:\Windows`): **`PORTABLE_VERIFY_OK`** (`lab_cli.exe` con `ngspice-47` propio cargado desde la carpeta temporal, `lab_gui.exe` `149,428 B` PNG, `lab_3d.exe` `3,135,311 B` PNG).

## Auditoría Visual Directa (`evidencias/auditoria_final/`)

Todas las capturas fueron generadas con el ejecutable final e inspeccionadas visualmente:
- `01_mesa_completa.png`, `02_gds1202b_closeup.png` (serigrafía `POWER` sin duplicados), `03_gdm8341_closeup.png` (parachoques gris neutro + VFD `4.7619 V`), `04_gpe2323_closeup.png`, `05_hantek_closeup.png`, `06_lab7b_xy_diode.png` (`PASS 4/4`), `07_lab10_bridge_rectifier.png` (`7.033 V`, `PASS 4/4`), `08_proyecto1_lm3914.png` (DIP-18 + 10 LEDs, `PASS 5/5`), `09_schematic_2d_kicad.png`, `10_arduino_uno_panel.png` (LCD + sliders + 20 pines + Serial Monitor), `11_lab_gui_2d_unified.png` (consola 2D `D2`).

## Elementos Bloqueados o Pendientes

- **Submodelo exacto Hantek HDG3000B (`PENDING` / `D4`):** serie confirmada; etiqueta trasera pendiente de fotografía física.
- **Emulación viva QEMU del firmware oficial GDS-1000B (`BLOCKED`):** ver `docs/GDS1000B_FIRMWARE_VM_STATUS.md` (`APP_STARTED_NOT_PANEL_VERIFIED`).
