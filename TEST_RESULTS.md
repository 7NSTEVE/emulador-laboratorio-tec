# TEST_RESULTS.md — Evidencias ejecutadas y resultados exactos

_Actualizado: 2026-12-13 tras completar el **Plan v2 (H0–H6)** con toolchains oficiales verificadas (`Arduino CLI 1.6.0` + `avr-gcc 7.3.0` + `Icarus Verilog 13.0`), periférico hardware TWI/ISR en ATmega328P, cotejo `6/6` `.slx` vs `scipy.signal`, entrada manual de variables `.slx`, listado solo lectura `.7z` y `SKIP_RETURN_CODE 77` sobre compilación Release MSVC x64 (`19.44`) + C++23 + Qt `6.8.3` + `ngspice-47` + KiCad `10.0.3` + Python `3.11` / `scipy` / `sympy` en Windows 11 Pro (`AMD Ryzen 7 5700G`, `48 GB RAM`, `AMD Radeon RX 9060 XT 16 GB`)._

## Suite Unificada `CTest` Plan v2 (`40/40` objetivos — `40 CONFIRMED`, `0 FAILED`, `0 SKIPPED`)

Comando ejecutado directamente sobre los binarios Release finales tras `cmd /c build.bat` (salida `0`):
- `"D:\DevTools\node\node.exe" prototipo-web\tests\engine.test.js` -> **`RESULTADO: 58 ok, 0 fallos`** (`exit=0`)
- `"D:\DevTools\CMake\bin\ctest.exe" --test-dir build --output-on-failure` -> **`100% tests passed, 0 tests failed out of 40`** (`Total Test time (real) = 567.95 sec`, `exit=0`)

| # | Objetivo CTest | Duración | Resultado / Conteo Verificado | Estado |
| --- | --- | ---: | --- | --- |
| 1 | `engine_tests` | `1.00 s` | **`140 ok, 0 fallos`** | `CONFIRMED` |
| 2 | `ai_key_rotation_tests` | `0.17 s` | **`43 ok, 0 fallos`** | `CONFIRMED` |
| 3 | `lm3914_tests` | `0.07 s` | **`70 passed, 0 failed`** | `CONFIRMED` |
| 4 | `arduino_uno_tests` | `0.03 s` | **`70 passed, 0 failed`** (ATmega328P TWI hardware `0x27`, Timer0/1 ISR, Servo GPIO, L298N, `"ARD:"`) | `CONFIRMED` |
| 5 | `fases3_5_physics_tests` | `0.32 s` | **`37 passed, 0 failed`** | `CONFIRMED` |
| 6 | `kicad_exporter_tests` | `0.15 s` | **`190 passed, 0 failed`** | `CONFIRMED` |
| 7 | `tec_labs_catalog_tests` | `0.03 s` | **`80 passed, 0 failed`** | `CONFIRMED` |
| 8 | `gds_menu_model_tests` | `0.05 s` | **`96 passed, 0 failed`** (`439/439` aristas / `83/83` nodos / `15/15` raíces) | `CONFIRMED` |
| 9 | `tec_curriculum_tests` | `0.98 s` | **`116 passed, 0 failed`** (9 áreas `01–09`, 41 prácticas, índice RO Drive TEC, matriz `08 Software`, SHA-256) | `CONFIRMED` |
| 10 | `importers_core_tests` | `0.03 s` | **`20 passed, 0 failed`** (H0: ZIP/DEFLATE, zip-bomb, PKWARE BLAST, XML corrupto) | `CONFIRMED` |
| 11 | `ac_bode_power_pv_tests` | `1.06 s` | **`249 passed, 0 failed`** (`solveAC()`, `ngspice-47`, `PMOS`, dependientes, trafo, `SCR`, `PvCell`) | `CONFIRMED` |
| 12 | `importers_ms14_pdsprj_tests` | `4.69 s` | **`74 passed, 0 failed`** (`39/39` `.ms14` `mapped=1754, unsupported=1068, 0` descartes, equivalencia AC `< 1e-4 dB` vs gemelo manual, `2/2` `.pdsprj`) | `CONFIRMED` |
| 13 | `digital_verilog_riscv_tests` | `0.17 s` | **`60 passed, 0 failed`** (`Icarus Verilog available=yes`, motor 4 estados, VCD, Verilog RTL, RV32IM pipeline 5 etapas) | `CONFIRMED` |
| 14 | `control_slx_matlab_tests` | `5.64 s` | **`82 passed, 0 failed`** (LTI/SS/ZOH/Tustin/Ackermann/PID/Bode/Nyquist/Rlocus, `9/9` `.slx`, scripts `.m`, puente SymPy + fallback) | `CONFIRMED` |
| 15 | `signals_em_community_tests` | `0.18 s` | **`44 passed, 0 failed`** (DSP/FFT/filtros/comms, EM/Smith/stub/Brewster, `4/4` `.ggb`, `laptop-case.stl`, ADS1115 PPG `< 2 BPM`) | `CONFIRMED` |
| 16 | `js_oracle_tests` | `0.09 s` | **`58 ok, 0 fallos`** (`node prototipo-web/tests/engine.test.js`) | `CONFIRMED` |
| 17 | `divisor_cli_tests` | `0.33 s` | **`RESULTADO: TODO OK`** | `CONFIRMED` |
| 18 | `rc_step_export` | `1.24 s` | **`PASS`** (`1,001` muestras, error máx. `0.02488 V`) | `CONFIRMED` |
| 19 | `rc_ntc_reference` | `1.43 s` | **`11 + 5 reference cases passed`** | `CONFIRMED` |
| 20 | `lab_cli_tests` | `0.99 s` | **`PASS`** (presets + Suite TEC CLI + rutas acentuadas Windows) | `CONFIRMED` |
| 21 | `mcp_server_tests` | `2.93 s` | **`PASS`** (`tools/lab_mcp_server.py` `stdio` headless) | `CONFIRMED` |
| 22 | `measurement_report_tests` | `0.39 s` | **`8/8 OK`** | `CONFIRMED` |
| 23 | `lab3d_benchmark_contract` | `0.51 s` | **`5/5 OK`** | `CONFIRMED` |
| 24 | `analytical_crosscheck` | `0.51 s` | **`CROSSCHECK ANALITICO: 100% verificado`** | `CONFIRMED` |
| 25 | `ngspice_crosscheck_tests` | `4.68 s` | **`17/17 OK (0 fallos)`** (`SKIP_RETURN_CODE 77`) | `CONFIRMED` |
| 26 | `ac_ngspice_crosscheck_tests` | `1.21 s` | **`PASS`** (`< 0.0004 %` vs `ngspice-47 .ac`, `SKIP_RETURN_CODE 77`) | `CONFIRMED` |
| 27 | `control_scipy_crosscheck_tests` | `2.15 s` | **`19/19 OK`** (`6/6` `.slx` autocontenidos vs `scipy.signal` error `<= 0.0507 %`; `3/3` incompletos `ej_12_3`/`ej_12_4`/`ej_12_5` reportados `BLOCKED` con variables faltantes exactas; `SKIP_RETURN_CODE 77`) | `CONFIRMED` |
| 28 | `dsp_scipy_crosscheck_tests` | `2.26 s` | **`9/9 OK`** (Butterworth/Chebyshev/FIR/FFT/DSB-SC `0.0000 %` vs `numpy`/`scipy.signal` + listado RO `.7z` área `09` vía `7z.exe`; `SKIP_RETURN_CODE 77`) | `CONFIRMED` |
| 29 | `verilog_iverilog_crosscheck_tests` | `2.21 s` | **`5/5 OK`** (nativo C++23 vs `Icarus Verilog 13.0` + `.vcd` de referencia en `suma`, `mult32` 64 bits exacto, `testbench.v`, `multiplier_tb.v`; `SKIP_RETURN_CODE 77`) | `CONFIRMED` |
| 30 | `arduino_real_hex_tests` | `22.48 s` | **`14/14 OK`** (compilación `avr-gcc` + ejecución `.hex` en ATmega328P: I2C `0x27`, Timer1 ISR Servo `180°`, L298N `CW 0.78`, `USART_UDRE`, NACK `0x3F`, opcode `0xFFFF`, `3/3` `.ino` Drive ejecutados con `unkOp=0` y reporte de error upstream en `Codigo_pantalla.ino`; `SKIP_RETURN_CODE 77`) | `CONFIRMED` |
| 31 | `kicad_cli_verify` | `4.54 s` | **`5/5 schematics passed, 0 failed`** (`kicad-cli.exe 10.0.3`, `0` ERC) | `CONFIRMED` |
| 32 | `lab3d_support_contact` | `0.16 s` | **`PASS`** (`154,847` triángulos, `0.000 mm` contacto) | `CONFIRMED` |
| 33 | `lab3d_anchors` | `0.13 s` | **`PASS`** (`1,764/1,764` orificios a `1 µm`) | `CONFIRMED` |
| 34 | `lab3d_packaging_tests` | `6.10 s` | **`5/5 OK`** | `CONFIRMED` |
| 35 | `mcp_live_bridge_tests` | `9.53 s` | **`PASS`** (`96` herramientas en vivo / `93` nativas, CSRF `403`, token `401`) | `CONFIRMED` |
| 36 | `firmware_bridge_tests` | `4.55 s` | **`PASS`** | `CONFIRMED` |
| 37 | `gds_parity_tests` | `102.35 s` | **`16/16 CONFIRMED (0 fallos, 0 divergencias)`** (`SKIP_RETURN_CODE 77`) | `CONFIRMED` |
| 38 | `lab3d_external_os_input_tests` | `112.51 s` | **`15/15 OK (0 fails)`** (`Win32 SendInput` real) | `CONFIRMED` |
| 39 | `lab3d_ui_qt_events` | `266.53 s` | **`124/124 PASS (0 fails)`** (`panel_3d_click_dispatch: 114/114`) | `CONFIRMED` |
| 40 | `tec_v3_interoperability` | `2.55 s` | **`39/39 OK`** | `CONFIRMED` |

## Evidencias Nuevas Plan v2 (Visual QA, 4K GPU, Manifiestos e Empaquetado Portable)

- **Manifiestos de instalación verificada:** `docs/install_manifests/arduino_cli_manifest.json`, `docs/install_manifests/iverilog_manifest.json`, `docs/install_manifests/README.md`.
- **Compilación de `.ino` reales (fuera del Drive):** `tools/compile_tec_sketches.py` -> `build/tec_sketches_hex/compile_manifest.json` (`3/4` compilados: `Codigo.hex` `24,052 B`, `Codigo_servos.hex` `12,278 B`, `control_de_motores_2p_dl1.hex` `9,852 B`; `Codigo_pantalla.ino` falla en origen por `binario_txt`).
- **Auditoría Visual Apple HIG actualizada (`evidencias/expansion_tec/`):**
  - `01_mesa_limpia.png` — Mesa 3D limpia con título exacto `"Emulador de Electrónica TEC — Suite de Laboratorio"`.
  - `10_control_slx_vars_claro.png` — Pestaña `Análisis → Control` cargando `ej_12_3.slx`: estado `BLOCKED` con gráfica en blanco (sin fabricar datos) y formulario de entrada manual para `A, B, C, K` en sintaxis MATLAB.
  - `06_analisis_control_claro.png` — Misma pestaña tras suministrar `A, B, C, K`: respuesta RK4 real (`SLX Scope · Mp=0.3% · ts=3.22s · yss=0.133`).
  - `07_analisis_smith_oscuro.png` — Pestaña `Análisis → Señales & EM` en tema oscuro (Carta de Smith `VSWR=2.62 · RL=7.0 dB · Zin=20.0-j10.0 Ω · Stub d=0.199λ, l=0.125λ`).
- **Benchmark GPU 4K físico Plan v2 (`evidencias/expansion_tec/bench_4k_planv2.json`):** `3840×2120` (`1920×1080` @ DPR `2`), `120` cuadros en `AMD Radeon RX 9060 XT`, **`39.59 FPS`** promedio (mediana `22.78 ms`, RAM `882 MB`, VRAM `743.8 MB`, carga `3004.9 ms`).
- **Empaquetado portable Plan v2 (`tools/package_release.py --verify`):** `PACKAGE_OK` (`1,458` archivos, `160,828,747 B`, `ngspice_dll=True`, `0` archivos de `Recursos Drive TEC`) -> **`PORTABLE_VERIFY_OK`** en directorio temporal aislado (`cli=12196B, gui_png=234280B, 3d_png=3105473B`).

---

## Histórico — Expansión Drive Plan 1 (`37/37` objetivos)

Verificado sobre el binario Release final (`build/lab_3d.exe`, `build/lab_gui.exe`, `build/lab_cli.exe` y `14` ejecutables de prueba):
- Corrida continua `ctest --test-dir build --output-on-failure -V`: `#1..#20`, `#23..#34`, `#37` (`33/33` `Passed` en una sola pasada, incluyendo `gds_parity_tests` `16/16` y `tec_v3_interoperability` `39/39`).
- Pruebas añadidas al catálogo CMake (`#21` y `#22`) y pruebas de interacción 3D/OS (`#35` y `#36`) ejecutadas y verificadas `Passed` sobre el mismo binario Release final (`#21+#22`: `0.63 s`; `#36`: `124/124`, `289.99 s`; `#35`: `15/15`, `116.69 s`).

| # | Objetivo CTest | Resultado / Conteo Verificado | Estado |
| --- | --- | --- | --- |
| 1 | `engine_tests` | **`140 ok, 0 fallos`** (MNA+BE, divisor `off/1x/10x`, Shockley/PN `Vcrit`, Zener, BJT, NMOS, OPAMP, NE555, POT, FUSE, SW, LDR, daño persistente, Lab 8, Lab 10 pre-roll, FFT Radix-2, XY, CSV) | `CONFIRMED` |
| 2 | `ai_key_rotation_tests` | **`43 ok, 0 fallos`** (17 proveedores IA, bóveda DPAPI/Credential Manager, rotación `429→401→200`, OpenAI/Anthropic/Gemini/Azure) | `CONFIRMED` |
| 3 | `lm3914_tests` | **`70 passed, 0 failed`** (`VREF = 1.25 V`, 10 comparadores, BAR/DOT, térmica + 4 `.op` en `ngspice-47`) | `CONFIRMED` |
| 4 | `arduino_uno_tests` | **`70 passed, 0 failed`** (ATmega328P AVR, `.hex`, UART0, PWM, ADC 10b, LCD 16×2 I2C `0x27`, multi-servo, L298N, HC-SR04/NTC/LDR, acoplamiento `"ARD:"`) | `CONFIRMED` |
| 5 | `fases3_5_physics_tests` | **`37 passed, 0 failed`** (daño enclavado, Zener `1N4733A`, BJT/MOSFET/OPAMP, GDM `DBM`/`DCACV`/`MIN-MAX`, GDS `XY`/`CH1*CH2`) | `CONFIRMED` |
| 6 | `kicad_exporter_tests` | **`190 passed, 0 failed`** (`.kicad_sch`, SVG 2D blueprint, BOM `.csv`, `.cir`, soporte `PMOS`/`Transformer`/`SCR`/`PvCell`) | `CONFIRMED` |
| 7 | `tec_labs_catalog_tests` | **`80 passed, 0 failed`** (14 prácticas oficiales TEC EL-2110 y rúbricas en vivo) | `CONFIRMED` |
| 8 | `gds_menu_model_tests` | **`96 passed, 0 failed`** (`439/439` aristas / `83/83` nodos / `15/15` raíces / `0` divergencias, `*IDN?`, `*LRN?` 142 campos, 36 mediciones, EN↔ES) | `CONFIRMED` |
| 9 | `tec_curriculum_tests` | **`116 passed, 0 failed`** (Fase 0: 9 áreas `01–09`, 41 prácticas, índice solo lectura Drive TEC `1,764` registros / `1,758` copias locales, matriz `08 Software`, SHA-256, modo autónomo sin Drive) | `CONFIRMED` |
| 10 | `ac_bode_power_pv_tests` | **`245 passed, 0 failed`** (Fase 1: `solveAC()` Bode/RLC/filtros, `PMOS`, `VCVS/VCCS/CCVS/CCCS`, transformador, `SCR`, curva I-V/P-V `PvCell`, 27 prácticas nuevas) | `CONFIRMED` |
| 11 | `importers_ms14_pdsprj_tests` | **`33 passed, 0 failed`** (Fase 2: `39/39` `.ms14` reales PKWARE BLAST/XML, `2/2` `.pdsprj` reales ZIP/XML, casos corruptos y protección zip-bomb) | `CONFIRMED` |
| 12 | `digital_verilog_riscv_tests` | **`60 passed, 0 failed`** (Fase 3: motor lógico 4 estados, parser VCD, simulador Verilog RTL, CPU RISC-V RV32IM `fibonacci`/`factorial`/`sum_array`, pipeline 5 etapas, RAW/stall/flush, `ecall` RARS) | `CONFIRMED` |
| 13 | `control_slx_matlab_tests` | **`82 passed, 0 failed`** (Fase 4: LTI/SS/ZOH/Tustin/Ackermann/PID/Bode/Nyquist/Rlocus, 4 plantas incl. `TRMS 33-942`, `9/9` `.slx` reales, scripts `.m` control/comunicaciones, puente SymPy opt-in + fallback) | `CONFIRMED` |
| 14 | `signals_em_community_tests` | **`44 passed, 0 failed`** (Fase 5: convolución, FFT/PSD, Butterworth/Chebyshev/Notch/FIR, AM-DSB-SC/FM/QPSK/BER, línea EM/Carta de Smith/stub, ondas planas, `4/4` `.ggb` reales, `laptop-case.stl` `48,740` triángulos, ADS1115 PPG `< 2 BPM`) | `CONFIRMED` |
| 15 | `js_oracle_tests` | **`58 ok, 0 fallos`** (`node prototipo-web/tests/engine.test.js`) | `CONFIRMED` |
| 16 | `divisor_cli_tests` | **`RESULTADO: TODO OK`** (`divisor_cli.exe` `off/1x/10x`) | `CONFIRMED` |
| 17 | `rc_step_export` | **`PASS`** (`1,001` muestras lógicas, error máx. `0.02488 V`) | `CONFIRMED` |
| 18 | `rc_ntc_reference` | **`11 + 5 reference cases passed`** | `CONFIRMED` |
| 19 | `lab_cli_tests` | **`PASS`** (presets, H01/H05/H07 + 10 verificaciones Suite TEC CLI: `--tec-areas`, `--ac-bode`, `--control-analyze`, `--matlab-run`, `--dsp-analyze`, `--em-line`, `--verilog-sim`, `--riscv-run`, `--pv-sweep`, `--ads1115-bpm`) | `CONFIRMED` |
| 20 | `mcp_server_tests` | **`PASS`** (`tools/lab_mcp_server.py` `stdio` headless + catálogo Suite TEC) | `CONFIRMED` |
| 21 | `measurement_report_tests` | **`8/8 OK`** (`test_measurement_report.py`) | `CONFIRMED` |
| 22 | `lab3d_benchmark_contract` | **`5/5 OK`** (`test_lab3d_benchmark.py`) | `CONFIRMED` |
| 23 | `analytical_crosscheck` | **`CROSSCHECK ANALITICO: 100% verificado`** | `CONFIRMED` |
| 24 | `ngspice_crosscheck_tests` | **`17/17 OK (0 fallos)`** (MNA vs `ngspice-47` DLL `< 1 %`) | `CONFIRMED` |
| 25 | `ac_ngspice_crosscheck_tests` | **`PASS`** (`solveAC()` vs `ngspice-47 .ac` en RC/RLC/Bode: error máx. `< 0.0004 %`) | `CONFIRMED` |
| 26 | `control_scipy_crosscheck_tests` | **`10/10 OK`** (C++23 `control_engine` vs `scipy.signal`: error relativo máx. `0.0072 %`) | `CONFIRMED` |
| 27 | `dsp_scipy_crosscheck_tests` | **`8/8 OK`** (C++23 `signals_engine` vs `numpy`/`scipy.signal`: error `0.0000 %`) | `CONFIRMED` |
| 28 | `kicad_cli_verify` | **`5/5 schematics passed, 0 failed`** (`kicad-cli.exe 10.0.3`, **0 errores ERC**) | `CONFIRMED` |
| 29 | `lab3d_support_contact` | **`PASS`** (`154,847` triángulos, `0.000 mm` contacto) | `CONFIRMED` |
| 30 | `lab3d_anchors` | **`PASS`** (`1,764/1,764` orificios a `1 µm`) | `CONFIRMED` |
| 31 | `lab3d_packaging_tests` | **`5/5 OK`** (CWD ajeno `exit=0`, `--assets` vacíos `exit=3`, manifiesto corrupto `exit=3`, guardias `--input-check`) | `CONFIRMED` |
| 32 | `mcp_live_bridge_tests` | **`PASS`** (`96` herramientas MCP en vivo vía puente `stdio` / `93` nativas en `lab_3d.exe`; CSRF `403`, token `401`, las 13 pruebas vivas Suite TEC, OpenAI/Anthropic/Gemini/Azure, 0 secretos en texto plano) | `CONFIRMED` |
| 33 | `firmware_bridge_tests` | **`PASS`** (`frames=17, buttons=2, knobs=2, screens=4`) | `CONFIRMED` |
| 34 | `gds_parity_tests` | **`16/16 CONFIRMED (0 fallos, 0 divergencias)`** (`439/439` aristas, `142/142` `*LRN?`, `15/15` raíces 3D, `Win32 SendInput` real en modo VM, `207/208` concordancia numérica) | `CONFIRMED` |
| 35 | `lab3d_external_os_input_tests` | **`15/15 OK (0 fails)`** (`Win32 SendInput` real: `57/57` controles GDS + `4/4` Push-to-Zero, EN↔ES, GDM/GPE/Hantek/protoboard, `Ctrl+Z/Y`, video `.mp4` `32,611,255 B`, `30.0 FPS`, `480` cuadros, `2560×1600`) | `CONFIRMED` |
| 36 | `lab3d_ui_qt_events` | **`124/124 PASS (0 fails)`** (`panel_3d_click_dispatch: 114/114`, R4/R5/R8, montaje libre RC, NTC y banco Arduino Uno 3D) | `CONFIRMED` |
| 37 | `tec_v3_interoperability` | **`39/39 OK`** (`tools/tec_v3` + `tec_ms14_native.exe`) | `CONFIRMED` |

## Auditoría Visual Apple HIG — Suite TEC (`evidencias/expansion_tec/`)

Todas las capturas fueron generadas con el ejecutable Release final e inspeccionadas visualmente (contraste claro/oscuro, tipografía, alineación, cero solapamientos, cero emojis, cero tarjetas anidadas, cero neón):
- `evidencias/expansion_tec/01_mesa_limpia.png` — Mesa 3D limpia con barra superior Apple HIG (`Cursos TEC`, `2D/KiCad`, `Análisis`, `Digital / MCU`, `IA & MCP`, `Controles`).
- `evidencias/expansion_tec/02_lab_gui_2d.png` — Consola 2D `lab_gui.exe` (paridad D2: filtro de áreas `01–09`, selector de 41 prácticas, 4 pestañas `Protoboard y Diagnóstico` / `Bode / AC` / `Control y Señales` / `Digital / RISC-V`).
- `evidencias/expansion_tec/03_cursos_tec_claro.png` — Panel `Cursos TEC` (modo claro, pestaña `Prácticas`).
- `evidencias/expansion_tec/04_cursos_tec_oscuro.png` — Panel `Cursos TEC` (modo oscuro, pestaña `Archivos TEC`: `1,764` archivos / `1,758` copias locales verificadas con nombres saneados, prefijo SHA-256 y botón `Abrir`).
- `evidencias/expansion_tec/05_analisis_bode_claro.png` — Panel `Análisis → Bode / AC` sobre `lab8_rc_math` (`f_c (-3 dB): 15119.1 Hz`, 101 pts, magnitud y fase + osciloscopio 3D activo).
- `evidencias/expansion_tec/06_analisis_control_claro.png` — Panel `Análisis → Control` (`TRMS 33-942` PID: `tr=6.59s · ts=9.10s · Mp=0.0% · yss=0.920`).
- `evidencias/expansion_tec/07_analisis_smith_oscuro.png` — Panel `Análisis → Señales & EM` en modo oscuro (Carta de Smith `VSWR=2.62 · RL=7.0 dB · Zin=20.0-j10.0 Ω · Stub d=0.199λ, l=0.125λ`).
- `evidencias/expansion_tec/08_digital_riscv_claro.png` — Panel `Digital / MCU → RISC-V` (`fibonacci`, código ensamblador, `PC=0x400038 · Ciclos=59 · HALT`, `Pipeline 5 etapas`, banco completo `x0–x31` con `a0=13`, `Salida ecall: 13`).
- `evidencias/expansion_tec/09_digital_vcd_oscuro.png` — Panel `Digital / MCU → HDL / VCD` en modo oscuro (trazador vectorial VCD `suma` con cursores `T1=0.2`, `T2=0.7`, `Δt=0.5`).

## Rendimiento GPU 4K (`AMD Radeon RX 9060 XT`, 90 cuadros medidos)

| Configuración | Archivo JSON | Píxeles físicos | Avg FPS | Median (ms) | Carga (ms) | RAM Working Set | VRAM Usada |
| --- | --- | --- | ---: | ---: | ---: | ---: | ---: |
| `1920×1080` @ DPR `2` (4K físico) | `evidencias/expansion_tec/bench_4k_phys.json` | `3840×2120` | **`52.14`** | **`16.75`** | `2420.7` | `848.5 MB` | `744.8 MB` |
| `3840×2160` @ DPR `2` | `evidencias/expansion_tec/bench_4k.json` | `3844×2120` | **`37.59`** | `24.76` | `2497.5` | `848.8 MB` | `759.3 MB` |

## Empaquetado Portable Aislado (`tools/package_release.py --verify`)

- Paquete generado: `dist/Emulador-TEC-EL2110-portable/` (`1,454` archivos, `160,801,688 B`, `ngspice_dll=True`, incluye `data/gds1202b` y `data/tec_curriculum`, **0 archivos de `Recursos Drive TEC`**).
- Verificación en directorio temporal limpio con `PATH` reducido (`PORTABLE_VERIFY_OK`): `lab_cli --tec-areas` (`9` áreas, modo autónomo sin Drive ni `MathEnv_Stable`), `lab_cli --preset 13 --solver crosscheck` (`12,196 B`), `lab_gui --shot` (`234,280 B`) y `lab_3d --clean --shot` (`3,103,011 B`).
- `git check-ignore -v "Recursos Drive TEC"` -> `.gitignore:22:Recursos Drive TEC/`.

---

## Histórico Anterior de Verificación (Paridad GDS-1202B y Rediseño Visual)

Comando exacto ejecutado sobre los binarios, atlas derivados y escena 3D finales:
`"D:\DevTools\CMake\bin\ctest.exe" --test-dir "D:\Proyectos\Emulador Electrónica\build" --output-on-failure`
Resultado directo: **`Command exited with code 0`** · **`100% tests passed, 0 tests failed out of 25`** · **`Total Test time (real) = 566.66 sec`**.

| # | Objetivo CTest | Duración | Resultado / Conteo Verificado | Estado |
| --- | --- | ---: | --- | --- |
| 1 | `engine_tests` | `0.87 s` | **`140 ok, 0 fallos`** (MNA+BE, divisor `off/1x/10x`, Shockley/PN `Vcrit`, Zener, BJT NPN/PNP, NMOS, OPAMP, NE555, POT, FUSE, SW, LDR, daño persistente, Lab 8, Lab 10 pre-roll, FFT Radix-2, XY, CSV) | `CONFIRMED` |
| 2 | `ai_key_rotation_tests` | `0.15 s` | **`43 ok, 0 fallos`** (17 proveedores IA, bóveda Windows Credential Manager/DPAPI, `401/402/403/429/400`, rotación `429→401→200`, `failover`/`round_robin`, Azure `?api-version=...`, Anthropic/Gemini) | `CONFIRMED` |
| 3 | `lm3914_tests` | `0.06 s` | **`70 passed, 0 failed`** (datasheet LM3914, `VREF = 1.25 V`, 10 comparadores, BAR/DOT, térmica + 4 verificaciones `.op` en `ngspice-47`) | `CONFIRMED` |
| 4 | `arduino_uno_tests` | `0.04 s` | **`70 passed, 0 failed`** (ATmega328P AVR, Intel `.hex`, UART0, PWM, ADC 10b, LCD 16×2, HC-SR04/servo/NTC/LDR, 5 sketches, acoplamiento Thevenin MNA) | `CONFIRMED` |
| 5 | `fases3_5_physics_tests` | `0.20 s` | **`37 passed, 0 failed`** (no idealidades, daño enclavado, Zener `1N4733A` `5.2149 V`, BJT/MOSFET/OPAMP, GDM `DBM`/`DCACV`/`MIN-MAX`, GDS `XY`/`CH1*CH2`) | `CONFIRMED` |
| 6 | `kicad_exporter_tests` | `0.19 s` | **`190 passed, 0 failed`** (generador `.kicad_sch`, SVG 2D blueprint, BOM `.csv`, `.cir`, etiquetas de red y asignación de pines) | `CONFIRMED` |
| 7 | `tec_labs_catalog_tests` | `0.04 s` | **`80 passed, 0 failed`** (14 prácticas oficiales TEC EL-2110: Labs 1–10 partes A/B + Proyecto 1 LM3914 y rúbricas de evaluación) | `CONFIRMED` |
| 8 | `gds_menu_model_tests` | `0.03 s` | **`96 passed, 0 failed`** (recorrido exhaustivo **`439/439` aristas / `83/83` nodos / `15/15` raíces / `0` divergencias**, `*IDN?`, `*LRN?` 142 campos, `GdsMeasurements36` 36 ítems + `ROVShoot = 0 %`, bloqueo `EXT` 2-ch, trampa modal `Help`, popups no soportados, `Push-to-Zero`, idioma **English [default] ↔ Español**) | `CONFIRMED` |
| 9 | `js_oracle_tests` | `0.30 s` | **`58 ok, 0 fallos`** (paridad oráculo JS `prototipo-web/src/engine.js` con solver C++ y riel dividido `/21`) | `CONFIRMED` |
| 10 | `divisor_cli_tests` | `0.41 s` | **`RESULTADO: TODO OK`** (`divisor_cli.exe` metrológico `off/1x/10x`) | `CONFIRMED` |
| 11 | `rc_step_export` | `1.18 s` | **`PASS`** (`1,001` muestras lógicas, error máximo `0.02488 V` contra solución analítica RC) | `CONFIRMED` |
| 12 | `rc_ntc_reference` | `1.92 s` | **`11 + 5 reference cases passed`** (11 puntos RC + 5 puntos térmicos NTC `0..80 °C`) | `CONFIRMED` |
| 13 | `lab_cli_tests` | `0.90 s` | **`PASS`** (presets, H01, H05 GPE dual/serie/paralelo, H07 trigger y detección aliasing `500 kHz`) | `CONFIRMED` |
| 14 | `mcp_server_tests` | `56.90 s` | **`PASS`** (puente MCP `stdio` JSON-RPC 2.0 en modo headless, presets, pines, SPICE, CSV y Lab 8) | `CONFIRMED` |
| 15 | `analytical_crosscheck` | `0.44 s` | **`CROSSCHECK ANALITICO: 100% verificado`** (divisor `10/18/24 V`, Shockley bisección, Wheatstone, DCI `90.91 mA`) | `CONFIRMED` |
| 16 | `ngspice_crosscheck_tests` | `2.60 s` | **`17/17 OK (0 fallos)`** (`ngspice-47`: RC GPE `0.4123 %`, RC Hantek `50 Ω` `0.5478 %`, Lab 8 `0.0034 %`, divisor/Wheatstone/1N4148/CC `0.0000–0.0005 %`, fallback DLL ausente) | `CONFIRMED` |
| 17 | `kicad_cli_verify` | `4.15 s` | **`5/5 schematics passed, 0 failed`** (`kicad-cli.exe 10.0.3` real: `sch export svg` + `sch erc` con **0 errores ERC**) | `CONFIRMED` |
| 18 | `lab3d_support_contact` | `0.13 s` | **`PASS`** (`154,847` triángulos verificados, `0.000 mm` contacto de los 13 apoyos sobre la mesa en `lab_scene.glb` parcheado) | `CONFIRMED` |
| 19 | `lab3d_anchors` | `0.12 s` | **`PASS`** (`1,764/1,764` centros de orificio validados a `1 µm` + 3 bornes BP huecos con anclas en collares) | `CONFIRMED` |
| 20 | `lab3d_packaging_tests` | `5.81 s` | **`3/3 OK`** (CWD ajeno `exit=0`, `--assets` vacíos `exit=3`, manifiesto corrupto `exit=3`) | `CONFIRMED` |
| 21 | `mcp_live_bridge_tests` | `8.44 s` | **`PASS`** (`75` herramientas MCP en vivo incluyendo `gds_scpi`, `gds_firmware_scpi`, `gds_menu_state`, `gds_parity_run`; CSRF `403`, token `401`, OpenAI `429→401→200`, Anthropic, Gemini, Azure, 0 secretos en texto plano) | `CONFIRMED` |
| 22 | `firmware_bridge_tests` | `4.31 s` | **`PASS`** (protocolo TCP `QImage` `800×480` RGB888, envío `KEY`/`ENC`/`KNOBPUSH`/`SCPI`/`SYNC`, desconexión y respaldo nativo limpio sin QEMU) | `CONFIRMED` |
| 23 | `gds_parity_tests` | `105.05 s` | **`16/16 CONFIRMED (0 fallos, 0 divergencias)`** (`evidencias/gds_parity/parity_report.json`): `*IDN?`, `142/142` claves `*LRN?`, `141/141` defaults, `22/22` roundtrips SCPI, bloqueo `EXT` 2-ch, **`439/439 (100.0 %)` aristas del atlas (`83/83` nodos)**, **`15/15` raíces 3D**, **`Win32 SendInput` real en modo firmware VM** (`V/div`, `s/div`, `CH2 ON`, `Default`), trampa `Help`, `Push-to-Zero`, `5/5` popups no soportados, caminata aleatoria `25/25`, `14/14` presets EL-2110, `216/216` consultas nativas (36×6) y **`207/208 (99.52 %)`** concordancia numérica frente al firmware V1.32 (`core_V_pass=True`) | `CONFIRMED` |
| 24 | `lab3d_external_os_input_tests` | `120.29 s` | **`15/15 PASS (0 fails)`** (`Win32 SendInput` real: rueda, órbita, **los `57/57` controles físicos 3D del GDS-1202B + `4/4` Push-to-Zero verificados por estado**, cambio de idioma **`ENGLISH → SPANISH → ENGLISH`** desde `Utility → Language`, 7 raíces atlas, 5 popups, `Help`, `Probe Comp 2 Vpp`, `EXT`, `Power`, GDM/GPE/Hantek/protoboard, `Ctrl+Z/Y`, video `.mp4` `36,182,405 B`, `30.0 FPS`, `16.00 s`, `480` cuadros, `2560×1600`) | `CONFIRMED` |
| 25 | `lab3d_ui_qt_events` | `252.10 s` | **`119/119 PASS (0 fails)`** (`evidencias/interacciones/ui_run/ui_test_report.json`, incluyendo **`panel_3d_click_dispatch: 114/114`** con `56` áreas estáticas calibradas + `58` controles de manifiesto, R4/R5/R8, montaje libre RC, pin desconectado y NTC) | `CONFIRMED` |

## Paridad Exhaustiva GDS-1202B (V1.32) — Compuertas G1–G7

- **Referencia verificada:** Firmware oficial sin modificar GW Instek GDS-1202B (`*IDN? -> GW,GDS-1202B,GDS1202B-VM,V1.32`) ejecutado en QEMU externo (`xilinx-zynq-gds1000b`) bajo WSL2 (`gdsqa`) con PL FPGA modelado (`gds1000b_iofpga.c`), más manuales oficiales de usuario y programación SCPI.
- **Artefactos derivados en el repositorio:**
  - `data/gds1202b/keymap.json` — 64 controles clasificados (`49 CONFIRMED`, `8 NOT_AVAILABLE_ON_1202B`, `7 HARDWARE_ONLY`).
  - `data/gds1202b/menu_atlas.json` — 15/15 raíces con `fixpoint_reached: true`, 83 nodos, 439 aristas, 67 claves SCPI mutadas, 610 slots OCR.
  - `docs/GDS1202B_PARITY_MATRIX.md` — Matriz completa de 64 controles, 15 raíces, ~150 funciones del manual y compuertas G1–G7.
  - `evidencias/gds_parity/parity_report.json` y `evidencias/gds_parity/parity_report.md` — Reporte diferencial (`passed=16, failed=0, divergences=0`, UTC `2026-12-13T04:27:01Z`).
- **Idioma de menús GDS-1202B y modo dual:** Inglés por defecto (`ENGLISH`, como el equipo del TEC) con conmutación en vivo a Español (`SPANISH`) vía `Utility → F1 (Language) → Side2 (Español)`, botón `Menu: EN / Menú: ES` o SCPI `:SYSTem:LANGuage SPANish|ENGLish`. Modo dual opcional: núcleo nativo C++23 por defecto o firmware oficial V1.32 vía botón `FW Real` / `--gds-firmware-live`.
- **Auditoría visual nativa (6 capturas generadas por `lab_3d.exe` e inspeccionadas visualmente):**
  - `evidencias/interacciones/gds_audit_utility.png` — menú `Utility` en inglés.
  - `evidencias/interacciones/gds_audit_utility_es.png` — menú `Utility → Idioma` con `Español` activo.
  - `evidencias/interacciones/gds_audit_bus.png` — menú `Bus` (`BUS1` UART/I2C/SPI/CAN/LIN).
  - `evidencias/interacciones/gds_audit_unsupported_popup.png` — popup `"Not supported for this model!"`.
  - `evidencias/interacciones/gds_audit_help.png` — pantalla completa `Help` con trampa modal V1.32.
  - `evidencias/interacciones/gds_audit_probe_comp.png` — señal cuadrada calibrada `CAL 2Vpp / 1 kHz`.
- **Limpieza de procesos:** `ZERO_ORPHAN_VM` tras finalizar `CTest`.

## Benchmarks GPU Multi-Resolución (`AMD Radeon RX 9060 XT`, 90 cuadros medidos)

| Resolución | Archivo JSON | Avg FPS | Median (ms) | p99 (ms) | 1 % Low FPS | Carga (ms) | RAM Working Set | GPU VRAM Usada |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| `1920×1080` | `evidencias/benchmarks/bench_final_1080p.json` | **`53.84`** | `16.70` | `58.02` | `17.24` | `2036.4` | `808.94 MB` | `788.25 MB` |
| `2560×1440` | `evidencias/benchmarks/bench_final_1440p.json` | **`54.94`** | `16.67` | `56.04` | `17.84` | `1886.1` | `811.55 MB` | `805.25 MB` |
| `3840×2160` (4K) | `evidencias/benchmarks/bench_final_4k.json` | **`51.45`** | `16.77` | `59.94` | `16.68` | `1928.2` | `809.98 MB` | `804.50 MB` |

## Empaquetado Portable Autocontenido (`tools/package_release.py --verify`)

- Carpeta generada (P5 previo a Fases GDS-1202B): `D:\Proyectos\Emulador Electrónica\dist\Emulador-TEC-EL2110-portable\` (`1,450` archivos, `154,026,151 B`, `ngspice_dll=True`). _Nota: requiere re-empaquetado cuando se desee incluir los binarios y `data/gds1202b/` de la última compilación Release._
- Verificación previa en directorio temporal aislado (`PATH = C:\Windows\System32;C:\Windows`): **`PORTABLE_VERIFY_OK`**.

## Auditoría Visual Directa (`evidencias/auditoria_final/` + `evidencias/interacciones/`)

Todas las capturas fueron generadas con el ejecutable Release e inspeccionadas visualmente:
- `01_mesa_completa.png`, `02_gds1202b_closeup.png`, `03_gdm8341_closeup.png`, `04_gpe2323_closeup.png`, `05_hantek_closeup.png`, `06_lab7b_xy_diode.png` (`PASS 4/4`), `07_lab10_bridge_rectifier.png` (`7.033 V`, `PASS 4/4`), `08_proyecto1_lm3914.png` (`PASS 5/5`), `09_schematic_2d_kicad.png`, `10_arduino_uno_panel.png`, `11_lab_gui_2d_unified.png`.
- Nuevas capturas nativas GDS-1202B: `gds_audit_utility.png`, `gds_audit_bus.png`, `gds_audit_unsupported_popup.png`, `gds_audit_help.png`, `gds_audit_probe_comp.png`.

## Elementos Pendientes

- **Validación contra unidad física real GW Instek GDS-1202B en laboratorio TEC EL-2110 (`PENDING`):** Toda la paridad acreditada (`CONFIRMED`) corresponde al firmware oficial sin modificar `GDS-1202B V1.32` corriendo sobre PL FPGA modelado en QEMU + manuales oficiales; la comparación directa con un equipo físico del laboratorio sigue `PENDING`.
- **Submodelo exacto Hantek HDG3000B (`PENDING` / `UNKNOWN` — Decisión `D4`):** serie confirmada; etiqueta trasera pendiente de fotografía física.
- **Re-empaquetado portable con binarios de paridad GDS-1202B y respaldo en GitHub (`PENDING`):** los cambios de paridad GDS-1202B están compilados y verificados localmente (`25/25` CTest) y quedan listos para empaquetarse en `dist\` y sincronizarse en GitHub cuando el usuario lo indique.

## Verificación de la consolidación

- Compilación Release completa desde build/ en este repo. Se limpió la salida de compilación tras un fallo de la pasada incremental; la prueba engine_tests pasó con binarios limpios.
- CTest: engine_tests y tec_v3_interoperability aprobados; el segundo ejecutó 39 pruebas. También pasó kicad_cli_verify con salidas en build/test-results/kicad.
- La prueba de línea de comandos desde este checkout importó el patrón MS14 y releyó la edición en TEC JSON. Contraste con ngspice: 3,333333 V a 2,5 V. No se verificó la suite completa de interacción ni se reanudaron planes anteriores.
- Git lista una rama y un árbol de trabajo. La validación del historial empaquetado se registra por separado; no equivale a una fusión de todos los experimentos archivados.

## Resultados del rediseño · 2026-12-13

| Prueba dirigida | Resultado | Evidencia |
| --- | --- | --- |
| Consola 2D: práctica, selección, temas, zoom, DC/RMS | 8/8; captura 3840 × 2160 de Qt fuera de pantalla | build/test-results/revision-interfaz/controles-2d.json y despues-2160.png |
| Mediciones 3D: rizado/límite, referencia 50 Ω y Math | 9/9; 0,1875 Vpp < 0,30 Vpp con desviación a referencia de 275 % | build/test-results/revision-interfaz/verificacion-mediciones.json |
| Vista 3D integrada | 55/55 comprobaciones visuales; 3 primeras aperturas y 3 reaperturas del esquema, 8 ángulos de mesa; 52 PNG con SHA-256 comprobado | build/test-results/auditoria-visual/despues/20261213-003405 y 20261213-003729 |
| Rendimiento en píxeles físicos | 1080p: 32,02 FPS; 1440p: 36,80; 4K: 28,56. 5K: 19,70, por debajo del piso de 20 | benchmark-*.json en la misma salida |
| Geometría Arduino | 4 casos de componente y captura del ejecutable. No certifica conexión manual completa de pines a protoboard | build/test-results/arduino-bench-pick.log y arduino-bench-real.png |

El informe visual global quedó en 58/59 (55 visuales y tres de cuatro benchmarks). En ángulos laterales muy cerrados aún se ocultan parcialmente algunos equipos; el test no los confunde con una escena vacía. Los FPS de esta corrida no se comparan directamente con cifras históricas sin comprobar DPR y condiciones de carga.


### Repetición dirigida de controles GDS (01:10, hora de Costa Rica)

- Release arrancó y produjo eventos Qt reales sobre la aplicación 3D. Pasaron de nuevo Measure → Add → CH2 → Pk-Pk/Period, Measure → Remove, las cuatro perillas que vuelven a cero y Trigger 50 % con CH2 a 2,5 V.
- Evidencia: build/test-results/revision-interfaz/interacciones-qt-stdout.txt y ui-qt-final/r8_gds_time_menu.png. El tiempo de 240 s cortó la suite después de estas verificaciones, por lo que esa ejecución no certifica un cierre completo. Se detuvo nuestra corrida CTest parcial tras detectar otra suite en paralelo, sin cerrar la ajena.


### Componentes y registros de la segunda fase (previo a integración)

- Preferencias de panel y atajos: 9/9 pruebas Qt aisladas; incluye editar, aplicar, deshacer y persistir.
- Arduino: 8/8 pruebas Qt aisladas de componente, terminales y controles NTC. La prueba de conexión real dentro de la aplicación sigue aparte.
- Contrato de benchmark de píxeles físicos: 5/5 pruebas sintéticas; no indica mejoras de FPS. Los JSON antiguos no guardan orden cronológico y no se equiparan al nuevo contrato.
- Registro de mediciones: 8/8 pruebas. Cuatro lecturas de Lab 10 y comparación de divisor real del simulador: 3,334 V vs 3,33333322 V por cálculo independiente. Evidencias en build/test-results/revision-interfaz/informe-mediciones e informe-divisor.
- Una corrida separada de entrada Win32 reportó 55/57 controles del GDS. No se repitió la entrada de Windows en esta sesión. En el censo Qt anterior las dos parejas de botones eran distinguibles; la causa Win32 no quedó demostrada.


### Release de la segunda fase

- Compilación y despliegue concluidos; arranque sin mensajes de error Qt. Pasaron 4/4 casos dirigidos de Arduino: NTC 38→43→38 °C, montaje y cableado D13/GND a 1 kΩ, carga 4,87805 V y 4,87805 mA con transición a cero, y sensor A0 independiente con carga D13. Capturas y reporte bajo build/test-results/revision-fase-2/uno-qt.
- Verificadas en captura real las vistas GDM derecha, GPE izquierda y protoboard cenital. El corte lateral es una opción de cámara; las mallas siguen en su sitio. No se afirma acabado fotográfico.
- 4/4 pruebas CTest dirigidas: informe, contrato del benchmark, apoyos y anclas. Suite Qt completa y tasas medidas se verifican por separado.


### Cierre de interfaz y rendimiento de la segunda fase

- Release: Qt 124/124; censo interno 114/114 controles. El inspector seleccionó y liberó W1 comparando la topología antes y después. R8 Measure/Trigger y Uno también pasaron. Sin stderr Qt. Reporte: build/test-results/revision-fase-2/qt-completa/ui_test_report.json.
- Win32 por separado: evidencias/interacciones/external_os_input_report.json registró la repetición independiente en 57/57 y cuatro perillas a cero. No se diagnosticó el fallo anterior de dos clics ni se lo atribuye a la GPU.
- Benchmark repetido tres veces por resolución física, RX 9060 XT, 12/12 corridas sobre el umbral. Medianas (mín.–máx.) FPS: 1080p 36,90 (35,78–39,46); 1440p 37,75 (35,85–42,41); 4K 38,53 (37,75–40,38); 5K 35,10 (34,75–36,29). A 4K, una corrida representativa registró 856,9 MiB de memoria residente y 763 MiB de VRAM. Tiempos cronológicos y SHA en build/test-results/auditoria-visual/manual/20261213-015310. No es una comparación A/B con la fase anterior.


## Interoperabilidad TEC v3: corpus e integración

- CTest tec_v3_interoperability: 101 pruebas descubiertas; 100 aprobadas y una omitida en Python 3.11 por falta de Zstandard estándar. En Python 3.14 pasaron las 101.
- H0 en Python 3.14: dos inventarios idénticos, 1.758/1.758 SHA-256 de archivos físicos, 5.344/5.361 SHA-256 de miembros, sin errores de índice. Evidencia en build/test-results/interoperabilidad.
- SPICE con un .include local: 3,333333 V antes, 2,5 V después de editar R2; relectura neutral 2,5 V. Diferencia máxima respecto a ngspice 47: 0,000000334 V. No se ejecutó un netlist del Drive.
- Simulink: 9/9 reempaquetados, 185/185 bytes internos preservados (por miembro), 6/6 ediciones de Gain reimportadas y 114 miembros no modificados. En un SLX real, duplicar Gain duplicó las 501 muestras del emulador (error absoluto < 1,1×10⁻⁸).


## Interoperabilidad TEC v3, segunda ronda

- Python 3.14: 145/145. CTest tec_v3_interoperability en Python 3.11: 144 aprobadas y una omitida por soporte Zstandard. Corrida final en build/test-results/interoperabilidad/ronda2-pruebas-314.txt y ronda2-pruebas-ctest.txt.
- 7 comprobaciones de evidencia verificaron CD4013, diagnóstico MS14, workspace SLX, traza del multiplicador, escritura/reimportación STL, lectura XLSX y SPICE AC. Matriz: build/test-results/interoperabilidad/matriz-evidencia-v3-ronda2.json.
- Los resultados del corpus, los oráculos independientes y los fixtures nuevos tienen alcances separados; ninguno se usa para declarar paridad global.

## Interoperabilidad TEC v3, tercera ronda

192/192 pruebas Python 3.14. Compilación Release dirigida del CLI y 41/41 pruebas nativas de interoperabilidad. Confirmadas 21 filas en --v3-matrix, sin saltar niveles no acreditados. Evidencia bajo build/test-results/interoperabilidad: ronda3-pruebas-314.txt, ronda3-nativa-pruebas.txt, matriz-nativa-auditoria-ronda3.json y matriz-evidencia-v3-ronda3.json.


## Cuarta ronda TEC v3: cierre nativo

- 233/233 pruebas Python 3.14 y 70/70 pruebas nativas Arduino en Release. Logs ronda4-integracion-314.txt y ronda4-avr-pruebas.txt en build/test-results/interoperabilidad.
- AVR: las cuatro interrupciones Timer0 y la secuencia D13/UART HLHL se mantuvieron. Se corrigieron los 16 ciclos de deriva: de 262.416 a 262.400, exactamente el presupuesto del fixture. Se verificó también el intervalo entre interrupciones, no sólo el contador.
- KiCad: 6/8 → 8/8 incidencias contra KiCad CLI 10.0.3 con las mismas entradas. Los dos huecos pequeños quedan abiertos; el cruce sin unión se mantiene separado. Una sola hoja; no hay soporte jerárquico completo ni paridad de simulación.
- Matriz acumulada: 34 alcances verificados/documentados en matriz-evidencia-v3-ronda4.json; cada alcance conserva sus compuertas y resultados parciales, no son 34 familias con paridad.

## Quinta ronda TEC v3: verificación integrada

- 271/271 pruebas Python 3.14 y 5/5 suites nativas dirigidas. Release completo, lab_gui.exe y lab_3d.exe reconstruidos, arranque 3D comprobado en captura 2.560×1.600; no se presenta el subconjunto dirigido como otra ejecución completa de CTest.
- Auditoría nativa: siguen los 1.758 archivos. Ya no existen los 14 L9 asignados por formato. Las pruebas C++ detectan pérdida de campos, valores de doble precisión, tamaños enteros exactos y edición inválida; el caso Proteus del CLI rechaza el número aplicado a una proyección no numérica.
- Evidencias: build/test-results/interoperabilidad/ronda5-integracion-314.txt, ronda5-nativas.txt, ronda5-arbol-compartido.json y matriz-evidencia-v3-ronda5.json.


## Sexta ronda TEC v3: cierre integrado

- 319/319 pruebas Python 3.14. Pruebas nativas directas sobre el Release compartido: 44/44 de interoperabilidad y 70/70 AVR. El dry-run de Ninja no tuvo trabajos pendientes; no se lanzó compilación paralela.
- Una sola entrada validó 9 dominios y los intercambios CSV/TSV, VCD, SLX con unidad explícita y GLB. Verificador positivo: 47 ámbitos, 54 evidencias, 97 módulos, 3 ejecutables coincidentes. Verificador negativo: detectó que el manifiesto de ronda 5 no corresponde a los binarios recompilados.
- Evidencia: build/test-results/interoperabilidad/ronda6-integracion-314.txt, ronda6-release-verificado.json y matriz-evidencia-v3-ronda6.json. No se vuelve a certificar paridad ni suites ajenas por el estado de sus procesos.

### Evidencia de la auditoría de integración (2026-12-13)

- Release `build.bat`: código 0, recompilación del motor y de las aplicaciones, y `engine_tests` pasado por el propio script. El oráculo JS pasó en CTest.
- Medición rescatada: **87/87** aserciones. Antes: `auditoria-sonda-ondas.txt`. Después: `auditoria-integracion-medicion.txt`.
- Control de integración: siete pruebas unitarias, incluida una fuente suelta fuera del árbol esperado y un ciclo Python sin consumidor. No se usaron entradas de teclado o ratón del sistema para estas comprobaciones.
- Validación directa de catálogo v4: 49 entradas, 47 materiales, 19 labs, 26 cursos, 14 fallas modeladas en la taxonomía y 0 fallos de validación estructural. Esto no acredita implementación eléctrica de cada entrada.


### Catálogo maestro: regresión medida (13-dic-2026)

| Verificación | Resultado |
| --- | --- |
| `build.bat` Release en el único checkout | código 0 |
| Digital + Verilog/RISC-V | 826 comprobaciones, 0 fallos |
| Interoperabilidad universal, incluidas 7 comprobaciones MOS Level 1 | 51 comprobaciones, 0 fallos |
| Catálogo multidominio | 48 comprobaciones, 0 fallos |
| Python, suite integrada sobre snapshot final | 369 pruebas contabilizadas, 368 pasaron y 1 omitida |
| Auditoría de integración | 0 incidencias, catálogo nativo compilado y consumido |
| CTest conjunto (sin los tests de interacción externos/directos Qt excluidos) | 43/45. GDS agotó la espera del daemon; el empaquetado Qt no pudo abrir el ejecutable (WinError 32). No se inició un tercer CTest durante las dos corridas concurrentes. |
| Portable como producto | 1.470 archivos, 162.333.714 bytes. `lab_cli --v4-plan809` funciona en el paquete con PATH de sistema; los seis fragmentos y datos nativos están presentes, y no se incluyó el Drive. |
| CMOS nativo contra ngspice-47 | A Vin 0/2,5/5 V, Vout ngspice = 4,999975/2,498889/2,504987e-11 V. Comportamiento lógico cotejado; no identidad numérica ni validación de proceso. |
| Compuerta de paridad del plan | Se rechaza como corresponde: 0 filas con las 13 capas demostradas por referencia. |

Registro: `build/test-results/interoperabilidad/catalogo-expansion-*`. Las pruebas no certifican el hardware comercial, los modelos no ensayados o los formatos multifichero completos.

## Corrida Completa Final — Plan v3 + Plan v4 + Integración Conjunta (`2026-12-13`)

Ejecutada sobre el árbol canónico único `D:\Proyectos\Emulador Electrónica` (`master`) tras la corrección QML de `Catálogo v4` (`src/lab_3d/qml/Main.qml`) y compilación Release limpia (`cmd /c build.bat`, salida `0`):

| Verificación | Resultado | Evidencia / Métricas |
| --- | --- | --- |
| Compilación Release (`cmd /c build.bat`) | **CONFIRMED (`0`)** | `lab_gui.exe`, `lab_3d.exe`, `lab_cli.exe`, `INTEGRATION_OK: 0 incidencias; 47 pruebas CTest; Qt=sí` |
| Suite completa CTest (`ctest --test-dir build --output-on-failure`) | **CONFIRMED (`47/47`, `0` fallos)** | `100 %` aprobadas en una sola corrida ininterrumpida (`659.36 s`), incluyendo `gds_parity_tests` (`124.72 s`), `lab3d_external_os_input_tests` (`118.54 s`), `lab3d_ui_qt_events` (`267.20 s`), `tec_v3_interoperability` (`39.72 s`), `source_integration_gate` (`3.19 s`) |
| `master_catalog_multidomain_v4_tests` | **CONFIRMED (`48/48`, `0` fallos)** | E3–E192 + sobrecalentamiento `1 kΩ ¼ W` vs `10 W`, EM 2D (`0.000 %` placas paralelas, `0.028 %` coaxial), motor CC + rotor bloqueado (`134.9 °C`), Buck/Boost/Buck-Boost CCM/DCM, 3-fase Y/Δ, VLSI CMOS/DRC, ECG educativo `AD8232`, Física II/III, 14 averías MNA + reparación, expansión a transistores, temporización digital (`74LS`/`74HC`/`CD4000`) |
| `catalog_v4_schema_validate` (`tools/validate_catalog_v4.py`) | **CONFIRMED (`0` fallos)** | `49` familias (`35` `SIMULATED_VERIFIED`, `10` `PARAMETRIC_MODEL`, `4` `CATALOG_SPEC_PENDING_SOLVER`), `47` materiales (`16` familias), `19` labs, `27` cursos Plan 809 (`FI1102`/`FI2103` recíprocos), `14` averías, `16` herramientas, `18` dominios software |
| Oráculo JavaScript (`node prototipo-web/tests/engine.test.js`) | **CONFIRMED (`58/58`, `0` fallos)** | Paridad MNA + carga de sondas + GDS/GDM/GPE + protoboard split-rail |
| MCP en vivo (`build/lab_3d.exe`) + puente `stdio` (`tools/lab_mcp_server.py`) | **CONFIRMED (`104` vivo / `107` `stdio`)** | Verificadas las `6` herramientas `v4_*` (positivas + caso negativo `fault_nonexistent_test` rechazado con `isError=True`) y `0` errores QML bajo `QT_FORCE_STDERR_LOGGING=1` |
| Auditoría visual UI `Cursos TEC → Catálogo v4` | **CONFIRMED** | `evidencias/expansion_tec/12_v4_catalogo_maestro_plan809.png` (`3200×1800`, `4,361,926 B`), inspeccionada visualmente: resumen `49/47/19/27/14`, alerta térmica `1kΩ ¼W @20V` (`P=0.40 W`, `Tj=97.0 °C`), badges `13/13` y `12/13` legibles sin recorte ni solapamiento |
| Empaquetado portable aislado (`python tools/package_release.py --verify`) | **CONFIRMED (`PORTABLE_VERIFY_OK`)** | `dist/Emulador-TEC-EL2110-portable`: `1,471` archivos, `162,360,135 B`, `ngspice_dll=True`, `data/catalog/` presente, `Recursos Drive TEC/` ausente (`False`) e ignorado por `.gitignore:23` |

- **FAILED:** `0` pruebas fallidas en la corrida final.
- **PENDING:** Verificación física contra hardware real GW Instek GDS-1202B, confirmación de submodelo exacto Hantek HDG3000B (etiqueta trasera) y las `4` entradas declaradas `CATALOG_SPEC_PENDING_SOLVER` en `docs/PLAN_V4_MASTER_CATALOG_SPEC.md`.
- **BLOCKED:** Ningún bloqueador técnico activo en el árbol de compilación o pruebas.

### Simulink: recuperación de parámetros originales

- Release de esta fase: código 0. C++ de control: 82/82. Prueba CLI sintética de lector de literales: 3/3, incluido rechazo atómico de expresiones, fuentes externas, nombres duplicados y workspaces ambiguos. Inventario Python: 17/17.
- Cotejo SciPy: 9/9 archivos SLX del corpus de Control. `ej_12_3` y `ej_12_4` entregaron 501 muestras cada uno. `ej_12_5` entregó 301 muestras por serie, con 22 series más su campo de primaria, error relativo al pico no mayor a 1,46×10⁻⁸. Ambos observadores, estados, errores y cuatro entradas Scope se cotejaron con SciPy. No se ejecutaron los scripts incluidos ni se modificaron archivos originales.
- La salida de procedencia fija hash de archivo y miembro XML original y registra que ambas copias Drive tienen hash igual. Evidencia en `build/test-results/interoperabilidad/slx-originales-*` y `slx-original-ej-12-*-traza.json`.
- CTest de la compilación previa a este cambio: 47/47 al finalizar la corrida coordinada, incluidos los casos antes afectados por el timeout y el archivo bloqueado. Firmware GDS: 16/16 controles agrupados y 207/208 comparaciones numéricas en tolerancia; una diferencia de fase que ya existía (62,5°) y ocho lecturas no numéricas. No es paridad con el equipo físico.
- Regresión dirigida después del cambio SLX: 7/7 objetivos CTest, cero fallos; ver "build/test-results/interoperabilidad/slx-originales-ctest.txt".


### Verificación del piloto KiCad

- Release `build.bat`: código 0. Pruebas de la entrada CLI: 9/9; cubren asignación por ID de banco, rechazo de tipo/ID/huella inválidos y duplicados, salida existente protegida y equivalencia de redes mediante KiCad 10.0.3 real.
- Ensayo independiente del preset 8: las únicas diferencias del texto exportado son dos valores Footprint. KiCad devolvió las mismas tres redes, ocho terminales y la misma polaridad de CP1. Evidencia: `build/test-results/interoperabilidad/huellas-kicad/verificacion.json`, junto con los esquemas y netlists antes/después.
- Regresión dirigida posterior al piloto: 7/7 CTest, cero fallos (exportación KiCad, KiCad CLI, CLI del banco, interoperabilidad y control de integración).


### Banco visual y gráficas integradas (2026-12-13)

- **CONFIRMED:** Release código 0; integración sin incidencias, 50 objetivos registrados. CTest dirigido: 12/12, incluyendo empaquetado, preferencias QML, inventario, anclajes, soporte, MCP y motor. Registro en build/test-results/fotorrealismo/graficas/ctest-calidad.txt.
- **CONFIRMED:** 62 recursos, 59 GLB, 224.835 triángulos inspeccionados, 1.764 aperturas y 12 crestas del mando Hantek. Verificación de GPU: 27/27 y 9/9 comprobaciones para 19 clases colocables y ocho presentes al cargar un proyecto. Las tres pruebas de superficies fallaron en la captura defectuosa y pasaron al restaurar las mallas Qt. Esta prueba no acreditaba encaje de patillas.
- **CONFIRMED:** el recorrido inicial en Ligera pasó 125/126 controles de interacción. El único fallo fue el censo de clics sintéticos; luego se aisló cada clic y el censo final pasó 114/114. Son corridas separadas, no una suite única de 126/126. Informes: graficas/interacciones-integrada y graficas/paneles-final en build/test-results/fotorrealismo.
- **CONFIRMED:** mismo binario/escena para ambos modos, con Radeon integrada confirmada por la traza Qt D3D11. Buffer Ligera 1280×644 vs Alta 1920×966 a 1080p. El p95 bajó de 53,5–63,2 ms a 44,9–47,5 ms; la RAM residente pasó de 973–974 a 824–850 MB. Evidencias en evidencias/fotorrealismo_20261213/rendimiento-integrada.json.
- **FAILED (limitación de prueba):** dos verificaciones de picking de Arduino bajo Qt Quick Test offscreen no tienen QRhi. El recorrido nativo D3D11 sí probó Arduino.
- **PENDING:** i3-U/Ryzen 3 en máquina real, y paridad fotográfica. Corrección de encaje DIP/LED iniciada tras un marcaje visual del usuario.


### Encaje de terminales tras el marcaje visual

- **CONFIRMED:** Release 0 y 5/5 objetivos CTest, incluidos lab3d_fitted_terminals, anclajes, inventario, preferencias y control de integración; archivo build/test-results/fotorrealismo/ctest-encaje.txt.
- **CONFIRMED:** --fit-test mide la intersección real de los ejes de las mallas con el plano de las aperturas y detecta extremos levantados; aceptó 6/6 escenarios y 22 inserciones (LED recto, abierto, levantado, RGB, LM741 directo y adaptador). Tolerancia 0,15 mm; se reportó un residuo máximo menor a 0,0001 mm en éstos. No es medición de tolerancias de una placa física. Ver evidencias/fotorrealismo_20261213/encaje-terminales.json.
- **CONFIRMED:** --components pasó 32/32 comprobaciones tras cambiar los fixtures a montajes con sentido físico y añadir el caso legado con aislamiento visible. Usó 9 capturas de la aplicación. Evidencias de encaje y comparativa en evidencias/fotorrealismo_20261213/.
- **CONFIRMED:** se probó el lanzador portable Medir-laptop.cmd en dos resoluciones reales de ventana, 1280×720 y 1920×1080, ambos en Alta y Ligera. Se empaquetó y verificó el ZIP final en dist/Emulador-TEC-EL2110-prueba-laptop.zip.
- **PENDING/BLOCKED:** la laptop i7-U/8 GB no estaba conectada al último control. La prueba local sigue pendiente; no se infiere su rendimiento ni el de las series i3-U/Ryzen 3.


## Verificación Integral — Cierre de Limitaciones Resolubles (`KNOWN_LIMITATIONS.md`, 2026-12-13)

Ejecutada sobre el árbol canónico único `D:\Proyectos\Emulador Electrónica` (`master`), integrando los cambios concurrentes del repositorio sin sobrescritura (`build/lab_3d.exe` unificado):

| Verificación | Resultado | Evidencia / Métricas Exactas |
| --- | --- | --- |
| Compilación limpia Release (`cmake --build build --target clean && build.bat`) | **CONFIRMED (`0`)** | `114/114` pasos Ninja sin errores (`labengine.lib`, `lab_cli.exe`, `lab_gui.exe`, `lab_3d.exe`, pruebas C++) |
| Oráculo JavaScript (`node prototipo-web/tests/engine.test.js`) | **CONFIRMED (`58/58`)** | `RESULTADO: 58 ok, 0 fallos` |
| `engine_tests` / `ac_bode_power_pv_tests` / `master_catalog_multidomain_v4_tests` | **CONFIRMED** | `140/140`, `249/249`, `59/59` (`LM741` 20 BJT + `JfetN` 2N5457 cotejados vs `ngspice-47`) |
| `arduino_uno_tests` / `arduino_real_hex_tests` | **CONFIRMED** | `78/78` C++ y `16/16` (`avr-gcc 7.3.0` `.hex` reales: SPI/EEPROM/PCINT/INT0-1/I2C, `unkOp=0`) |
| `digital_verilog_riscv_tests` / `verilog_iverilog_crosscheck_tests` | **CONFIRMED** | `837/837` (RV32IMF+Sv32+BHT+L1, ARM Cortex-M Thumb, L1/L2+SDRAM, Verilog `localparam`) y `fails=0` vs `iverilog 13.0` |
| `advanced_multidomain_solvers_tests` | **CONFIRMED (`28/28`)** | EM 3D Yee FDTD `TE101` (`0.051 %`) + Laplace 3D, PLC IEC 61131-3 ST+LD, VLSI TCAD + GDSII v6.0 DRC/LVS, RF PLL/DDS/AD633, CAD B-Rep STEP AP214 (Euler válido) + STL |
| `control_slx_matlab_tests` / `control_scipy_crosscheck_tests` | **CONFIRMED** | `92/92` (MATLAB 2D/control/simbólico nativo) y `9/9` `.slx` vs `scipy.signal` (`<= 0.0507 %` / `1.46×10⁻⁸`) |
| `catalog_v4_schema_validate` (`tools/validate_catalog_v4.py`) | **CONFIRMED (`0` fallos)** | `entries=49` (`35` `SIMULATED_VERIFIED`, `14` `PARAMETRIC_MODEL`, `0` `CATALOG_SPEC_PENDING_SOLVER`, `49/49` `physicsModel: true`), `materials=47`, `labs=19`, `courses=27`, `faults=14` |
| `lab_cli_tests` / `mcp_server_tests` / `mcp_live_bridge_tests` | **CONFIRMED** | `lab_cli_tests` PASS (+8 flags nuevos), `mcp_server_tests` PASS (`61` headless), `mcp_live_bridge_tests` PASS (`114` herramientas MCP en vivo = `111` nativas + `3` `stdio`, CSRF `403`, token `401`) |
| Suite CTest completa + revalidación tras integración concurrente (`51` objetivos) | **CONFIRMED (`51/51` verificados)** | Corrida continua inicial `48/49` (`677.78 s`; incl. `gds_parity_tests`, `lab3d_external_os_input_tests`, `tec_v3_interoperability`, `kicad_cli_verify`, `ngspice_crosscheck_tests`, `ac_ngspice_crosscheck_tests`, `dsp_scipy_crosscheck_tests`). Revalidación limpia sobre el binario unificado: `lab3d_ui_qt_events` **PASS (`126/126`, `panel_3d_click_dispatch: 114/114`, `292.06 s`)**, `lab3d_fitted_terminals` **PASS (`6/6`, `16.76 s`)**, `lab3d_preferences_qml` **PASS (`0.45 s`)**, `source_integration_gate` **PASS (`INTEGRATION_OK: 0 incidencias; 51 pruebas CTest; Qt=sí`)**, `source_integration_checks_tests` **PASS (`7/7`)** |
| Exportación Blender 5.1 R8 en un comando (`blender/build_scene.py --mode export`) | **CONFIRMED** | Validada en directorio temporal aislado con `test_lab3d_supports.py` (`passed: true`, `0.000 mm` en 13 soportes, 59 GLB, `154,659` triángulos) y `test_lab3d_anchors.py` (`0.0000–0.0001 mm`, `1,764` orificios a `1 µm`, 3 bornes huecos) |
| Auditoría visual Apple HIG (`Análisis → Avanzado`) | **CONFIRMED (`0` errores QML)** | `evidencias/expansion_tec/13_v4_motores_avanzados_claro.png` y `14_v4_motores_avanzados_oscuro.png` (`3200×1800`, `QT_FORCE_STDERR_LOGGING=1`, `QML_ERROR_COUNT: 0`) |
| Empaquetado portable (`python -B tools/package_release.py --verify`) | **CONFIRMED (`PORTABLE_VERIFY_OK`)** | `dist/Emulador-TEC-EL2110-portable`: `1,472` archivos, `164,508,473 B`, `ngspice_dll=True`, `data/catalog/master_catalog_v4.json` SHA-256 coincidente, `Recursos Drive TEC` ausente (`False`) e ignorado en `.gitignore:23` |

- **FAILED:** `0` en los resultados finales verificados (el fallo inicial de `panel_3d_click_dispatch` durante la corrida concurrente se resolvió mediante aislamiento de `QPointingDevice` por control en `src/lab_3d/main.cpp` y cerró en `126/126 PASS` / `114/114` en corrida limpia).
- **PENDING / EXTERNAL:** Etiqueta trasera física Hantek HDG3000B (`UNKNOWN`), validación física frente a osciloscopio GDS-1202B real del TEC, área `07` vacía en copia solo lectura del Drive, laptops físicas i3-U/i7-U/Ryzen 3, claves cloud reales de IA y paridad comercial 13/13 por número de parte individual.
- **BLOCKED:** Ningún bloqueador técnico activo en el árbol de compilación o pruebas (`Codigo_pantalla.ino` conserva error de sintaxis upstream `binario_txt` en copia de solo lectura del Drive).

---

## Verificación Integral — Consolidación C++23, KiCad 10 PCB, AVR/RVC, Interoperabilidad Nativa y Portable (`2026-12-13`)

Ejecutada sobre el árbol canónico único `D:\Proyectos\Emulador Electrónica` (`master`, compilación Release MSVC x64 C++23 en el 100 % de objetivos):

| Verificación | Resultado | Evidencia / Métricas Exactas |
| --- | --- | --- |
| Compilación Release (`cmd /c build.bat`) | **CONFIRMED (`0`)** | `lab_gui.exe`, `lab_3d.exe`, `lab_cli.exe`, `tec_ms14_native.exe`, pruebas C++23; `INTEGRATION_OK: 0 incidencias; 52 pruebas CTest; Qt=sí` |
| Suite completa CTest (`ctest --test-dir build --output-on-failure`) | **CONFIRMED (`52/52`, `0` fallos)** | **`100% tests passed, 0 tests failed out of 52`** (`668.18 s`), incluyendo `gds_parity_tests`, `lab3d_external_os_input_tests`, `lab3d_ui_qt_events`, `mcp_live_bridge_tests`, `firmware_bridge_tests`, `kicad_cli_verify`, `lab3d_packaging_tests`, `source_integration_gate`, `qa_panel_instruments_tests`, `js_oracle_tests`, `arduino_real_hex_tests`, `ngspice_crosscheck_tests`, `control_scipy_crosscheck_tests`, `dsp_scipy_crosscheck_tests`, `verilog_iverilog_crosscheck_tests`, `v3_roundtrip_and_parity_tests`, `tec_v3_interoperability` |
| Suite Python 3.14 `tec_v3` (`unittest discover -s tests/tec_v3`) | **CONFIRMED (`384/384`, `0` omitidas)** | `Ran 384 tests in 26.907s — OK` (incluyendo descompresión nativa Zstandard `.f3d` y `test_ms14_readiness.py` `11/11`) |
| `engine_tests` + `js_oracle_tests` + `ac_bode_power_pv_tests` | **CONFIRMED** | `146 ok, 0 fallos` (`SchottkyDiode`, `Igbt`, `Triac`), `58 ok, 0 fallos` (`node prototipo-web/tests/engine.test.js`), `249 passed, 0 failed` (`ngspice-47`) |
| `arduino_uno_tests` / `digital_verilog_riscv_tests` | **CONFIRMED** | `86 passed, 0 failed` (WDT/SLEEP/ACSR/ICP1/UART RX/AREF/LCD addr) y `843 passed, 0 failed` (RVC 16-bit, RARS bitmap `0x10040000`, directivas extendidas, breakpoints) |
| `control_slx_matlab_tests` / `universal_interoperability_v3_tests` / `importers_ms14_pdsprj_tests` | **CONFIRMED** | `101 passed, 0 failed` (MAT v5 zlib/uncompressed vs `scipy.io.savemat` `< 1e-12`; `23/23` `.m` Drive OK vía autocarga `.slx`), `66 passed, 0 failed` (`1,758` archivos corpus, `0` sin clasificar, SPICE `.subckt`/`.param`, LTspice `.raw`/`.asy`, Touchstone `1..16p`, Gerber/Excellon/VHDL/EAGLE/Qucs/OBJ/PLY), `74 passed, 0 failed` (`39/39` `.ms14` `mapped=1809, unsupported=1013`) |
| `advanced_multidomain_solvers_tests` / `qa_panel_instruments_tests` | **CONFIRMED** | `31 passed, 0 failed` (FDTD 3D `TE10` Mur ABC: `0.167 dB` @ 10 GHz, `25.77 dB` vs `28.38 dB` @ 4 GHz) y `23 passed, 0 failed` (rescate QA P1: GDM-8341, GPE-2323, Hantek, GDS-1202B XY/disparo/adquisición, térmica AC RMS tras corregir `rThetaJA`) |
| KiCad 10.0.3 PCB DRC & Gerbers (`kicad-cli 10.0.3`) | **CONFIRMED** | `0` errores DRC y `0` ítems sin conectar en Presets `0`, `8`, `10`, `12` y exportación MCP en vivo `build/test-results/live_mcp_preset8.kicad_pcb` (`3` advertencias `lib_footprint_issues` de huellas embebidas; Gerbers y taladros `rc=0`) |
| MCP en vivo + `stdio` + revalidación focalizada (`4/4` CTest) | **CONFIRMED** | `mcp_live_bridge_tests` (`119` herramientas en vivo = `116` nativas + `3` `stdio`, CSRF `403`, token `401`), `mcp_server_tests` (`65` headless), `lab3d_packaging_tests` (`5/5`), `source_integration_gate` (`INTEGRATION_OK: 0 incidencias; 52 pruebas CTest; Qt=sí`) |
| Auditoría Visual QA (`lab_3d.exe` Release final) | **CONFIRMED (`0` errores QML)** | `evidencias/visual_qa_20261213.png` (`1280×720`, mesa limpia con GDM `4.7619 V` real) y `evidencias/visual_qa_kicad_panel_20261213.png` (panel `2D/KiCad` con botones `KiCad`/`PCB`/`SVG`/`SPICE` y selector de huellas explícito; `QML_ERROR_COUNT: 0`) |
| Empaquetado portable (`py -3.14 -B tools/package_release.py --verify`) | **CONFIRMED (`PORTABLE_VERIFY_OK`)** | `dist/Emulador-TEC-EL2110-portable`: `1,525` archivos, `166,493,404 B`, `ngspice_dll=True`, `tec_ms14_native.exe`, `tools/tec_v3/lab_exchange.py catalog` y `plan --course EL2110` verificados en directorio temporal aislado (`cli=12193B`, `gui_png=234280B`, `3d_png=3364656B`), `0` archivos de `Recursos Drive TEC/` |

- **FAILED:** `0`.
- **PENDING:** Validación física contra unidad real GW Instek GDS-1202B, etiqueta trasera física Hantek HDG3000B (`UNKNOWN`), área `07` vacía en Drive local, pruebas en laptops físicas i3-U/i7-U/Ryzen 3, claves cloud reales de IA, paridad comercial 13/13 (`0/463 reference_verified` en `data/catalog/expansion_scope.json`), escritores nativos de formatos propietarios (`.ms14`/`.pdsprj`/`.f3d` ASM B-Rep `.smb`/`.smbh`), revisión selectiva de `r9_endpoint.patch` y `catalogo_tec.py`.
- **BLOCKED (externos de origen / datos físicos):** `Codigo_pantalla.ino` (error de sintaxis upstream `binario_txt` en copia de solo lectura del Drive), `34` aristas no manifold del STL de corpus, traza VCD truncada del corpus (termina antes de `done=1`) y validación clínica de los demos biomédicos (`clinicallyValidated: false`).

## Piloto 3D de pinza ESD y fusible virtual del GDM-8341 (2026-12-13)

- **CONFIRMED:** `engine_tests` 175/175; oráculo JS 61/61; Qt 2D 15/15 (7 GDM), reparación bloqueada con punta roja, COM o ambas y lectura en serie real de 15,103 mA al reconectar.
- **CONFIRMED:** 13/13 con clicks Qt y selección de mallas tanto en Ligera a 1280×720 como en Alta a 1920×1080, con el SHA estable antes y después de ejecutar. Cancelación 4/4; pinza 6 mm, cartucho antiguo desplazado 18,2 mm y contactos dentro de 0,05 mm en el corte didáctico. [Manifiesto](evidencias/expansion_tec/plan_v4_20261213/pinza-esd/verificacion-final.json).
- **CONFIRMED:** 12 comprobaciones GDM dentro de la aceptación MCP completa. Encaje general 33/33, anclajes, soporte, gate de integración e inventario visual. El inventario separa 8 tipos con ramas de malla pero sin fixtures, y sigue dejando el encapsulado de secuenciales sin escena identificada.
- **FAILED en la primera ronda, resuelto por separado:** `lab3d_asset_inventory` exigía las 28 banderas anteriores del catálogo. Se revisó el cruce exacto de 43 declaraciones y se volvió a pasar el inventario. `mcp_live_bridge_tests` encontró un binario anterior al arreglo de pulsos WS2812B; tras reenlazar pasó el puente completo. No se suman pruebas de binarios distintos como una única corrida agregada.
- **PENDING:** 14/16 herramientas aún sin caso 3D verificado. No se revalidaron la suite global, la VM GDS, la GPU de la laptop ni el paquete portable para este piloto.
- Evidencia: [ronda inicial](evidencias/expansion_tec/plan_v4_20261213/pinza-esd/ctest-final.txt), [MCP después del reenlace](evidencias/expansion_tec/plan_v4_20261213/pinza-esd/mcp-reenlace.txt), [inventario](evidencias/expansion_tec/plan_v4_20261213/pinza-esd/inventario.txt), [captura Ligera](evidencias/expansion_tec/plan_v4_20261213/pinza-esd/conciliado-ligera/18c_tweezers.png).

---

## Verificación Integral — Revisión Adversarial, Corrección de Física/Parsers/KiCad/MCU y Cierre 54/54 (`2026-12-13`)

Ejecutada sobre el árbol canónico único `D:\Proyectos\Emulador Electrónica` (`master`) tras compilación limpia Release C++23 (`cmake --build build --target clean` + `cmd /c build.bat`):

| Verificación | Resultado | Evidencia / Métricas Exactas |
| --- | --- | --- |
| Compilación limpia Release C++23 (`build.bat`) | **CONFIRMED (`0`)** | `CXX_MODE __cplusplus=202302 __cpp_lib_expected=202211 _MSVC_LANG=202302 _MSC_VER=1944`; `INTEGRATION_OK: 0 incidencias; 54 pruebas CTest; Qt=sí` |
| Suite completa CTest (`54` objetivos) | **CONFIRMED (`54/54`, `0` fallos)** | `#1–#47` pasados consecutivamente (`0` fallos, incl. `gds_parity_tests`, `lab3d_external_os_input_tests`, `lab3d_ui_qt_events`, `mcp_live_bridge_tests`, `kicad_cli_verify`, `ngspice_crosscheck_tests`, `ac_ngspice_crosscheck_tests`, `arduino_real_hex_tests`, `control_scipy_crosscheck_tests`, `dsp_scipy_crosscheck_tests`, `verilog_iverilog_crosscheck_tests`) + `#48–#54` pasados en continuación (`7/7`, `122.43 s`, incl. `lab3d_gdm_virtual_fuse`, `lab3d_fitted_terminals`, `lab3d_preferences_qml`, `tec_v3_interoperability`, `waveform_stats_tests`, `source_integration_gate`, `source_integration_checks_tests`) sobre el mismo binario |
| `engine_tests` + `js_oracle_tests` + `ac_bode_power_pv_tests` | **CONFIRMED** | `175 ok, 0 fallos`, `61 ok, 0 fallos` (`node prototipo-web/tests/engine.test.js`, incl. `Schottky`, `Igbt`, `Triac` Q3), `274 passed, 0 failed` (`ngspice-47`: IGBT activo `< 5 mA`, IGBT+Schottky inductivo, TRIAC Q1/Q3 OFF `> 11.9 V` y enclavado `< 2.2 V`, dimmer AC 60 Hz) |
| `arduino_uno_tests` / `digital_verilog_riscv_tests` | **CONFIRMED** | `98 passed, 0 failed` (incl. `STS 0x0060` ventana exacta `WDCE` 4 ciclos y rechazo en ciclo 5) y `878 passed, 0 failed` (incl. rechazo RV32C reservado `bit12=1`, `c.addi4spn`, `.section .rodata/.text`, `reset()` limpia `bitmapMem_`) |
| `control_slx_matlab_tests` / `universal_interoperability_v3_tests` | **CONFIRMED** | `108 passed, 0 failed` (MAT v5 `NaN`/`Inf` -> JSON `null`, rechazo de desbordamiento 64 bits, detección MAT v7.3 HDF5, rechazo zlib `FDICT`) y `88 passed, 0 failed` (SPICE `{10+1/-2*4}==8.0`, ciclo `.subckt`, exportación `Zener`/`SchottkyDiode`, LTspice `.raw` anti-OOM/truncamiento, Gerber `.gm1`, OBJ no hermético, Altium `.SchDoc`, `1,758` archivos corpus `0` sin clasificar) |
| `kicad_exporter_tests` + `kicad_cli_verify` (`kicad-cli 10.0.3`) | **CONFIRMED** | `201 passed, 0 failed`; `5/5` esquemáticos ERC `0` errores; `1/1` PCB denso `07_dense_20net_stress.kicad_pcb` (`>= 20` redes, `>= 25` componentes, pasos físicos reales de pads): `kicad-cli pcb drc` **`0` errores, `0` ítems sin conectar**, Gerbers+Drill `5` archivos (`rc=0`) |
| Suite Python 3.14 `tec_v3` (`unittest discover -s tests/tec_v3`) | **CONFIRMED (`384/384`, `0` omitidas)** | `Ran 384 tests in 82.520s — OK` (con `kicad_probe.exe`, `tec_ms14_native.exe` y Zstd `.f3d` nativo) |
| Auditoría visual 3D de encapsulados procedimentales nuevos | **CONFIRMED** | `evidencias/visual_qa_new_packages_20261213.png` (`3000×1840`): `IGBT`, `TRIAC`, `REGULATOR` (`TO-220`), `JFET` (`TO-92`), `XTAL` (`HC-49S`), `SHUNT` (`KELVIN_4W`), `SCHOTTKY`, `VARACTOR` con terminales horizontales continuos en `XTAL`/`SHUNT` |
| Empaquetado portable (`py -3.14 -B tools/package_release.py --verify`) | **CONFIRMED (`PORTABLE_VERIFY_OK`)** | `dist/Emulador-TEC-EL2110-portable`: `1,525` archivos, `167,521,992 B`, `ngspice_dll=True`, `PORTABLE_CATALOG_OK: 4 SHA256`, `cli=12193B`, `gui_png=238131B`, `3d_png=3364717B`, `0` archivos de `Recursos Drive TEC/` |

- **FAILED:** `0` en las suites CTest (`54/54`), Python 3.14 `tec_v3` (`384/384`), oráculo JS (`61/61`) y verificación portable. Compuerta estricta deliberada `lab_exchange.py plan --require-complete`: código `1` (`0/463 reference_verified`).
- **PENDING / BLOCKED:** Validación física GDS-1202B, etiqueta trasera física Hantek HDG3000B (`UNKNOWN`), área `07` vacía del Drive, `Codigo_pantalla.ino` (error upstream en Drive solo lectura), STL no manifold (`34` aristas), VCD truncado del corpus, laptops físicas i3-U/i7-U/Ryzen 3, claves cloud IA, validación clínica biomédica, paridad comercial 13/13 (`0/463`), escritores nativos `.ms14`/`.pdsprj`/`.f3d` ASM B-Rep.

## Cierre V4: catálogo, motores y banco de herramientas

- **CONFIRMED:** [CTest núcleo](evidencias/expansion_tec/plan_v4_20261213/cierre-integral/ctest-nucleo-validado.txt): 18/18 de la selección ejecutada, sin fallos ni omitidos; no es la suite completa de 58 registrada.
- **CONFIRMED:** [matriz del CLI](evidencias/expansion_tec/plan_v4_20261213/cierre-integral/cli-matriz-recompilada.json) 831/831; [física](evidencias/expansion_tec/plan_v4_20261213/cierre-integral/fisica.json) 157/157; [motores y CPU](evidencias/expansion_tec/plan_v4_20261213/cierre-integral/motores-cpu.json) 89 y 929 nativas, 6 520 diferenciales sin discrepancias, 22 sólidos STEP y dos envolventes STL comprobadas.
- **CONFIRMED:** [MCP vivo](evidencias/expansion_tec/plan_v4_20261213/cierre-integral/mcp-vivo-final.txt) y [contratos](evidencias/expansion_tec/plan_v4_20261213/cierre-integral/contratos-v4-paridad.json) 13/13 y 48/48; [pruebas de averías y expansiones](evidencias/expansion_tec/plan_v4_20261213/cierre-integral/contratos-v4-fallas.json). [Taller Ligera](evidencias/expansion_tec/plan_v4_20261213/cierre-integral/taller-ligera/ui_test_report.json) y [Taller Alta](evidencias/expansion_tec/plan_v4_20261213/cierre-integral/taller-alta/ui_test_report.json) 19/19 por perfil, incluidas las 14 herramientas nuevas.
- **FAILED en el registro histórico GDS:** [auditoría](evidencias/expansion_tec/plan_v4_20261213/cierre-integral/gds-auditoria.json) 207/216 pares totales dentro de tolerancia; una fase discrepante y ocho sin lectura comparable. No se enmascaran al informar los 16/16 controles de la ronda anterior. La prueba pura de enrutamiento no desplaza el cursor ni revalida el equipo físico.
- **PENDING / fuera de esta aceptación:** rendimiento de esta versión en GPU de laptop, referencias comerciales exactas y resultado del ensayo completo de entrada del sistema operativo en el binario final.

---

## Verificación Integral — Expansión Bloque 2 C++23, MS14 `19/19` en `ngspice-47`, EM 3D PML/FEM, Formatos Universales y Portable (`2026-12-13`)

Ejecutada sobre el árbol canónico único `D:\Proyectos\Emulador Electrónica` (`master`, compilación unificada MSVC x64 C++23 Release):

| Verificación | Resultado | Evidencia / Métricas Exactas |
| --- | --- | --- |
| Compilación unificada Release C++23 (`cmd /c build.bat`) | **CONFIRMED (`0`)** | `CXX_MODE __cplusplus=202302 __cpp_lib_expected=202211 _MSVC_LANG=202302 _MSC_VER=1944`; `lab_gui.exe`, `lab_3d.exe`, `lab_cli.exe`, `tec_ms14_native.exe`, todas las pruebas C++23; `INTEGRATION_OK: 0 incidencias; 58 pruebas CTest; Qt=sí` |
| Suite CTest completa + revalidación tras conciliación concurrente | **CONFIRMED (`0` fallos finales)** | Corrida completa continua `52/54` (`760.79 s`, incl. `gds_parity_tests`, `lab3d_ui_qt_events`, `lab3d_gdm_virtual_fuse`, `lab3d_fitted_terminals`, `tec_v3_interoperability`, `arduino_real_hex_tests`, `ngspice_crosscheck_tests`, `ac_ngspice_crosscheck_tests`, `control_scipy_crosscheck_tests`, `dsp_scipy_crosscheck_tests`, `verilog_iverilog_crosscheck_tests`) + revalidación limpia de `#46 lab3d_external_os_input_tests` (**`15/15 OK`, `122.25 s`**) + revalidación unificada de `21` suites clave + `6/6` nuevas (`mcp_server_tests`, `v4_spice_exports_tests`, `catalog_v4_all_cli_filters`, `mcp_live_bridge_tests` con `126` herramientas en vivo, `lab3d_input_routing_tests`, `lab3d_workshop`, `source_integration_gate`, `source_integration_checks_tests`) |
| `advanced_multidomain_solvers_tests` + `master_catalog_multidomain_v4_tests` | **CONFIRMED** | `75 passed, 0 failed` (3D PML `-76.80 dB` / `-51.61 dB` vs PEC; 3D FEM tet `2.85×10⁻¹³ %` en 625 tet y coax 2,160 tet; sensores `hx711`/`gps_nmea` `*4A`/`mq_gas`/`ph_nernst`/`lidar_uart`; 6-GDL IK `0.049 mm`; `ws2812b`/`ili9341`; `nanovna`/`smu_4q`/`saleae_8ch`/`tinysa`; `sic_mosfet`/`gan_hemt`/`tl431`/`ina128`; GDSII SVG) y `140 passed, 0 failed` |
| `importers_ms14_pdsprj_tests` + `ngspice-47` `.op` en Drive `.ms14` | **CONFIRMED** | `74 passed, 0 failed`; corpus real Drive `39` `.ms14`: **`2,744` mapeados / `78` sin soporte (`97.24 %`)**, **`19/19` archivos 100 %-mapeados simulados limpios en `ngspice_con.exe -b` `.op`** (`0` matrices singulares) |
| `control_slx_matlab_tests` + `universal_interoperability_v3_tests` | **CONFIRMED** | `108 passed, 0 failed` (incl. Simulink `.mdl` legado + bloques no lineales + MAT v5 `FDICT` con `0x78 0x3F` válido RFC 1950) y `88 passed, 0 failed` (incl. KiCad jerárquico multihoja, Altium `.PrjPCB`/OLE2 `.SchDoc`, OrCAD `.opj`, GNU Radio `.grc`, NI TDMS, Scope WFM, Gmsh `.msh`, 3MF, IGES, FBX, LEF/DEF, HDF5/MAT v7.3, `.mlx`, SPICE `.subckt`/`.param`, `1,758` archivos corpus `0` sin clasificar) |
| `engine_tests` + Oráculo JS (`node prototipo-web/tests/engine.test.js`) + `ac_bode_power_pv_tests` | **CONFIRMED** | `engine_tests` PASS (incl. `transistorLevelIcs=true` CMOS `NOT`), **`RESULTADO: 61 ok, 0 fallos`** en oráculo JS, `ac_bode_power_pv_tests` PASS (`ngspice-47` Schottky/IGBT/TRIAC Q1 & Q3) |
| KiCad 10 `22` huellas + estrés PCB denso (`kicad-cli 10.0.3`) | **CONFIRMED** | `kicad_exporter_tests` **`201 passed, 0 failed`**, `kicad_cli_verify` PASS, `07_dense_20net_stress.kicad_pcb` (`25` comps / `>=20` redes) `kicad-cli pcb drc`: **`0` errores, `0` sin conectar** |
| Catálogo v4 (`validate_catalog_v4.py`) + Suite Python 3.14 `tec_v3` | **CONFIRMED** | `CATALOG_V4_VALIDATE: entries=49 materials=47 labs=19 courses=32 faults=14 fails=0`; `test_catalog_expansion.py` `10/10 OK` (`210` `generic_verified`, `4` `partial`, `249` `specified`, `0` `reference_verified`); suite completa `tests/tec_v3` en Python 3.14: **`Ran 384 tests in 71.614s — OK` (`0` omitidas)** |
| Auditoría Visual GPU 3D (`lab_3d.exe` vía MCP en vivo) | **CONFIRMED (`QML_ERROR_COUNT: 0`)** | `evidencias/visual_qa_packages_20261213.png` (`5,399,575 B`, vista cercana de protoboard con `14` encapsulados procedimentales: `5W` cerámico, `SHUNT`, `XTAL`, `SCHOTTKY`, `JFET`, `REGULATOR`, `IGBT`, `TRIAC`, `HEATSINK`, `MCU_BOARD`, `MEM_IC`, `PLC_MOD`, `ECG_MOD`, `VLSI_DIE`) y `evidencias/visual_qa_fpcombo_20261213.png` (`4,482,532 B`, panel `2D/KiCad` con `CP1` seleccionado y ComboBox `Huella CP1: Capacitor_THT:CP_Radial_D10.0mm_P5.00mm`) |
| Paquete portable final (`py -3.14 -B tools/package_release.py --verify`) | **CONFIRMED (`PORTABLE_VERIFY_OK`)** | `dist/Emulador-TEC-EL2110-portable`: **`1,525` archivos, `167,724,950 B`, `ngspice_dll=True`**, `PORTABLE_CATALOG_OK: 4 SHA256; MCP headless: 14 fichas EL2110`, `cli=12193B`, `gui_png=238131B`, `3d_png=3366430B`, `0` archivos de `Recursos Drive TEC/` (`git check-ignore -v` confirmado `.gitignore:23`) |

- **FAILED:** `0` en las corridas finales verificadas sobre el árbol unificado (compuerta deliberada `lab_exchange.py plan --require-complete`: código `1` por `0/463 reference_verified`).
- **PENDING:** validación física contra osciloscopio real GW Instek GDS-1202B, fotografía de etiqueta trasera física Hantek HDG3000B (`UNKNOWN`), área `07` vacía del Drive, medición física en laptops serie U, claves cloud IA reales, `249/463` filas `specified` y `0/463` `reference_verified` (paridad comercial 13/13), escritores propietarios `.ms14`/`.pdsprj`/`.f3d`, decodificación B-Rep ASM `.smb`/`.smbh`, `78` dispositivos MS14 restantes, `24` conexiones implícitas `.pdsprj`, y re-corrida monolítica única de los `58/58` objetivos tras las integraciones concurrentes (se validaron `52/54` + re-run limpio `#46` + las `21` suites clave + `6/6` nuevas = cobertura completa verificada).
- **BLOCKED (externos de origen / datos físicos):** `Codigo_pantalla.ino` (error de sintaxis upstream `binario_txt` en copia solo lectura), `34` aristas no manifold del STL de corpus, traza VCD truncada del corpus (`done=1` ausente) y validación clínica biomédica (`clinicallyValidated: false`).

## 2026-12-13 - BOM del corpus Recursos Drive TEC

| Comprobacion | Resultado | Evidencia |
| --- | --- | --- |
| Mineria del corpus (1 772 archivos) | **CONFIRMED**: 1 772 procesados, 293 s en frio y ~40 s con cache | `evidencias/bom_tec/resumen.json` |
| Familias y numeros de parte | **CONFIRMED**: 155 familias y 607 numeros de parte | `evidencias/bom_tec/terminos_resumen.csv`, `numeros_parte.csv` |
| Cobertura de lectura | **PENDING**: 103 PDF sin texto (escaneados) y 362 archivos sin lectura (imagenes, video, audio, instaladores) | `evidencias/bom_tec/sin_texto.txt`, `archivos_resumen.csv` |
| Documento de sintesis | **CONFIRMED**: `docs/BOM-Recursos-Drive-TEC.md` | revision del documento |


## 2026-12-13 — Plan V4, enlace Release 2 (17:24 CR)

- **CONFIRMED:** enlace Release 2 y control de integración sin incidencias; GPE serie/H05, escritura GDSII/SVG, geometría nativa y activos desplegados con resultados por binario.
- **FAILED/PENDING:** carga de sonda a COM; validación del diálogo/visor y la nueva suite gráfica por turnos; expansión externa no certificada por una etiqueta. El portable aún no corresponde a este corte.
- Registro de huellas, enlaces y límites: [Plan V4, Release 2](evidencias/expansion_tec/plan_v4_persistente/RESUMEN_RELEASE_2.md).

## 2026-12-13 - Integracion inicial de motores externos

- CONFIRMED: meshoptimizer/gltfpack 1.3 instalado con SHA-256 oficial. blender/meshoptimizer_stage.py invocado opcionalmente desde blender/export_modular.py con LAB_MESHOPT_CANDIDATE_DIR. Escena real: 12891284 -> 8917616 bytes, sin perdida de nombres, original intacto. NO se promovio el candidato; paridad visual y rendimiento en runtime PENDING. Evidencia: evidencias/meshoptimizer_v1_3/.
- CONFIRMED: DEVSIM 2.13.0 instalado aislado; tools/tec_v3/devsim_adapter.py conectado a lab_exchange.py model tcad, solve real de dielectrico 1D, error de carga 3.308722450212111e-24 C y balance cero. Evidencia: evidencias/devsim_2_13/.
- CONFIRMED: Renode 1.17.1 portable instalado con SHA-256 oficial; tools/tec_v3/renode_adapter.py conectado a lab_exchange.py model embedded; STM32F4, 3 instrucciones Thumb, R0=43, exit 0. Evidencia: evidencias/renode_1_17_1/. ELF y cosimulacion con banco/3D PENDING.
- CONFIRMED: OCP ya instalado; verificador CAD emitio las tres geometrias de referencia. 5/5 pruebas existentes de lab_exchange y 4/4 nuevas pruebas de adaptadores pasaron. Las 4 nuevas se incluyen en el descubrimiento unittest de tec_v3; no se corrio toda la suite CTest en este cambio.
- FAILED: transaccion MSYS2 para meshoptimizer/verilator/fftw por conflicto gcc-libs, abortada sin forzar reemplazos. PENDING: Verilator, FFTW, simavr, Xyce, openEMS, OpenModelica, Fritzing Parts, libsigrokdecode, conexion UI/MCP y validacion de los motores restantes. No se modifico el motor electrico nativo, ni se sustituyeron recursos 3D activos.
- Manifiesto: docs/install_manifests/external_engines_20261213.json. No se ejecuto una compilacion paralela sobre el trabajo concurrente.

## 2026-12-13 - Continuacion de motores externos y catalogo Fritzing

- CONFIRMED: Fritzing Parts instalado (revision 27535f2fd02097be9bed229b75aa8e9be282a4a0, 1796 fichas core). tools/tec_v3/fritzing_adapter.py integrado con lab_exchange.py fritzing (inventario y --part) y MCP external_fritzing_part. Se preservan propiedades, IDs de pines, buses, referencias SVG y plantillas SPICE sin ejecutar. Resistor, diodo, capacitor y protoboard de muestra con referencias SVG de pin resueltas; Arduino Uno de muestra tiene 12 referencias de pin no resueltas. No equivale a modelos 3D ni a simulacion verificada. Inventario masivo iniciado, resultado final pendiente al escribir este registro.
- CONFIRMED: pyFFTW 0.15.1 instalado aislado, sin actualizar MSYS2. tools/tec_v3/fftw_adapter.py integrado con lab_exchange.py model dsp y MCP external_fftw_spectrum. Seno de prueba: 64 Hz, amplitud 2.5, DC 0.25; error maximo complejo vs NumPy 1.07868258532047e-14. No se reemplazo el FFT nativo del osciloscopio.
- CONFIRMED: 3/3 test_fritzing_adapter, 2/2 test_fftw_adapter, 2/2 test_catalog_spectrum_mcp (real stdio), 5/5 test_lab_exchange. Intervencion previa: 4/4 test_external_mcp (DEVSIM real, Renode enrutamiento y rechazos). Herramientas MCP independientes del banco vivo.
- EVIDENCE: evidencias/fritzing_parts_27535f2f/resistor.json, evidencias/fftw_0_15_1/result.json. Manifiesto docs/install_manifests/external_engines_continuation_20261213.json.
- PENDING: fusion del catalogo externo con el catalogo nativo, modelos fisicos y 3D, FFTW nativo en adquisicion, Renode MCP real, Verilator, simavr, OpenModelica, openEMS, Xyce, libsigrokdecode, UI/cosimulacion y suite CTest completa. Ningun recurso 3D activo sustituido.

- CONFIRMED (WSL): Ubuntu 26.04 LTS, apt transaction 25 new packages, zero upgrades/removals, exit 0. Installed Verilator 5.032-1, simavr/libsimavr-dev 1.6+dfsg-3build2, sigrok-cli 0.7.2-1build3 and libsigrokdecode-dev 0.5.3-4build5. No MSYS2 changes.
- CONFIRMED: tools/tec_v3/verilator_adapter.py via lab_exchange.py model hdl generated RTL compiled and simulated in WSL. 8-bit unsigned adder 250+17=267, low bits 11, carry 1, exit 0; evidencias/verilator_wsl/result.json. MCP external_verilator_adder registered; 2/2 route/validation tests passed. Full HDL import, live cosimulation, real MCP execution and simavr/sigrok adapter implementation PENDING.

## 2026-12-13 - OCR del corpus (seguimiento)

| Comprobación | Resultado | Evidencia |
| --- | --- | --- |
| OCR de PDF escaneados | **CONFIRMED**: 93 documentos, 697 páginas, 477 486 caracteres, 4 795 s | `evidencias/bom_tec/ocr_resumen.json` |
| Re-minería con texto OCR | **CONFIRMED**: 1 772 archivos, 155 familias, 609 números de parte | `evidencias/bom_tec/resumen.json` |
| Cobertura restante | **PENDING**: 10 libros sin texto y 362 archivos no legibles (imagen/video/audio/instaladores) | `evidencias/bom_tec/sin_texto.txt`, `archivos_resumen.csv` |

---

## Verificación Monolítica Unificada C++23 — Cierre de Ítems PENDING (`70/70` CTest, `2026-12-13`)

Ejecutada sobre el árbol canónico único `D:\Proyectos\Emulador Electrónica` (`master`, compilación Release MSVC x64 `19.44` C++23 `/permissive- /Zc:__cplusplus /utf-8` + Qt `6.8.3` + `ngspice-47` + KiCad `10.0.3`):

| Verificación | Resultado | Evidencia / Métricas Exactas |
| --- | --- | --- |
| Compilación Release C++23 (`cmd /c build.bat`) | **CONFIRMED (`exit 0`)** | `CXX_MODE __cplusplus=202302 __cpp_lib_expected=202211 _MSVC_LANG=202302 _MSC_VER=1944`; `INTEGRATION_OK: 0 incidencias; 70 pruebas CTest; Qt=sí` |
| **Corrida monolítica ininterrumpida CTest (`#1..#70`)** | **CONFIRMED (`70/70`, `0` fallos)** | **`100% tests passed, 0 tests failed out of 70`** (`Total Test time (real) = 1341.45 sec`, `exit 0`), log completo en `evidencias/ctest_monolithic_final_20261213.txt` |
| Ninja + MSVC español incremental (`#70 ninja_header_deps_tests`) | **CONFIRMED** | `9 passed, 0 failed` (`37.95 s` en monolítico); `chcp 65001` en `build.bat` + normalización UTF-8 de `CMAKE_CL_SHOWINCLUDES_PREFIX` en `CMakeLists.txt` |
| Motor DC flotante + Oráculo JS (`#1`, `#14`, `#26`) | **CONFIRMED** | `engine_tests`: **`185 ok, 0 fallos`**; `ac_bode_power_pv_tests`: **`274 passed, 0 failed`**; `node prototipo-web/tests/engine.test.js`: **`RESULTADO: 64 ok, 0 fallos`** |
| KiCad 10 PCB 2L/4L + `0` DRC warnings + Qt `fpCombo` (`#9`, `#47`, `#57`) | **CONFIRMED** | `kicad_exporter_tests`: **`204 passed, 0 failed`**; `kicad_cli_verify`: `5/5` esquemáticos `0` ERC, `2/2` PCBs 2L + 4L bajo `--severity-all` -> **`0` errores, `0` advertencias (`lib_footprint_issues=0`), `0` sin conectar**; `lab3d_ui_qt_events` (`build/test-results/ui-qt/ui_test_report.json`): **`151 checks, 0 fails`**, incl. `kicad_fpcombo_qt_mouse_and_pcb4_export: CP1=Capacitor_THT:CP_Radial_D10.0mm_P5.00mm sch=19828B pcb4=12315B` |
| `49/49` `visual3d` + `PackageViewer.qml` `RuntimeLoader` (`#24`, `#46`, `#50`, `#59`) | **CONFIRMED** | `carrier_geometry_tests`: **`1763/1763 checks passed`**; `validate_catalog_v4.py`: **`entries=49 materials=47 labs=19 courses=32 faults=14 fails=0`**, **`visual3d=49/49`**, `607/637` indicadores; `lab3d_package` (`build/test-results/ui-package/ui_test_report.json`): **`14 checks, 0 fails`** (`pkg_cad_soic8` contraste pin-1 `84.69`, `pkg_cad_fallback`, `pkg_cad_restored`); captura GPU real `evidencias/expansion_tec/08_carriers_visual3d_49_de_49.png` (`3200×1920`, `6,021,153 B`, `QML_ERROR_COUNT=0`) |
| `.ms14` `98.16 %` + `ngspice-47` `.op` + `.pdsprj` (`#15`) | **CONFIRMED** | `importers_ms14_pdsprj_tests`: **`76 passed, 0 failed`**; corpus `39` `.ms14`: **`2,770/2,822` (`98.16 %`, `52` sin soporte, `0` tipos desconocidos)** y **`25/25` archivos no vacíos 100 %-mapeados con salida `0` en `ngspice-47 .op`**; `.pdsprj`: `24` pines sin puntero explícito confirmados abiertos (`18 + 6`), modo `proteus_verified` estricto |
| `expansion_scope` `409/463` + Solvers C++23 + FEM STL/HDF5/EAGLE/Qucs (`#19`, `#20`, `#21`, `#31`, `#52`) | **CONFIRMED** | `universal_interoperability_v3_tests`: **`95 passed, 0 failed`** (HDF5/MAT v7.3 `OHDR` v2 compact/contiguous + EAGLE/Qucs simulables en `solveDC`); `master_catalog_multidomain_v4_tests`: **`184 passed, 0 failed`**; `advanced_multidomain_solvers_tests`: **`117 passed, 0 failed`** (Monte Carlo `[82]`, escala pasiva/saturación `[84]/[85]`, +12 instrumentos, 18 dominios, FEM STL/STEP 3D `fem_stl_box`/`fem_stl_lshape`/`fem_step_heatsink`); `expansion_scope.json`: **`409 generic_verified`, `3 partial`, `51 specified`, `0 reference_verified`** (`lab_exchange.py plan --require-complete` `rc=1` honesto); `expansion_prose.json`: `15 context`, `37 partial`, `1 specified`; MCP vivo **`128` herramientas** |
| Paridad GDS-1202B V1.32 vivo + `one_sided=0` (`#11`, `#54`) | **CONFIRMED** | `gds_menu_model_tests`: **`117 passed, 0 failed`**; `gds_parity_tests` (`build/test-results/gds-parity/parity_report.md`, `96.20 s` en monolítico): **`passed=16, failed=0`**, **`within_tol=207/208`**, **`one_sided=0` (antes `8`)**, **`unavailable_both=8`** (`FRR..LFF` `?` en ambos lados), `core_V_pass=True`, `1` discrepancia documentada (`lab10_bridge_rectifier PHASE`: `-111.9°` vs `-174.4°`) |
| Suite `tests/tec_v3` (`#66` Python 3.11 y Python 3.14) | **CONFIRMED (`0` fallos en 3.11 y 3.14)** | Python 3.11 (`#66 tec_v3_interoperability`): **`Ran 435 tests in 94.343s — OK (skipped=3)`** (`49.39 s` en revalidación final). Python 3.14 (`PYTHONPATH=tools\tec_v3` + `TEC_MS14_NATIVE` + `TEC_KICAD_PROBE`, tras ajuste de worker ABI en `tools/tec_v3/fftw_adapter.py`): **`Ran 435 tests in 59.271s — OK (skipped=2)`** (`0` fallos, `0` errores; solo las 2 pruebas opt-in `LAB_TEST_ADVANCED_BACKENDS`/`LAB_TEST_WSL_BACKENDS` omitidas por diseño) |
| Compuerta de integración (`#68`, `#69`) | **CONFIRMED** | `source_integration_gate`: **`INTEGRATION_OK: 0 incidencias; 70 pruebas CTest; Qt=sí`**; `source_integration_checks_tests`: PASS |
| Revalidación post-ajuste `matlab_subset` (`sympyTimeoutMs=30000`) + `fftw_adapter` | **CONFIRMED (`9/9`, `0` fallos)** | `ctest -R "^(control_slx_matlab_tests\|control_scipy_crosscheck_tests\|lab_cli_tests\|mcp_server_tests\|mcp_live_bridge_tests\|tec_v3_interoperability\|source_integration_gate\|source_integration_checks_tests\|ninja_header_deps_tests)$"`: **`9/9 Passed (128.66 s)`**, `control_slx_matlab_tests`: **`108 passed, 0 failed`** (`1.65 s`) |
| Empaquetado portable (`py -3.14 -B tools/package_release.py --verify`) | **CONFIRMED (`PORTABLE_VERIFY_OK`)** | `dist/Emulador-TEC-EL2110-portable`: **`1,539` archivos, `171,517,284 B`, `ngspice_dll=True`**, `PORTABLE_CATALOG_OK: 4 SHA256`, `cli=12193B`, `gui_png=238384B`, `3d_png=3382037B`, **`0` archivos de `Recursos Drive TEC/`** (`git check-ignore -v` -> `.gitignore:23`) |

- **FAILED:** `0` en la corrida monolítica CTest (`70/70`), revalidación post-ajuste (`9/9`), `tests/tec_v3` en Python 3.11 (`435` `OK`) y Python 3.14 (`435` `OK`, `0` fallos), oráculo JS (`64/64`), `validate_catalog_v4.py` (`0` fallos), `source_integration_gate` (`0` incidencias) y verificación portable (`PORTABLE_VERIFY_OK`). Compuerta estricta `lab_exchange.py plan --require-complete`: código `1` deliberado (`0/463 reference_verified`).
- **PENDING / BLOCKED:** Validación física directa contra GW Instek GDS-1202B, etiqueta trasera física Hantek HDG3000B (`UNKNOWN`), área `07` vacía del Drive, `Codigo_pantalla.ino` (error upstream `binario_txt` en solo lectura), STL no manifold (`34` aristas), VCD truncado del corpus, laptops físicas serie U, claves cloud IA, validación clínica biomédica, `51/463` filas `specified` + `0/463 reference_verified` + nota `[867]`, `52` partes incompletas en borradores `.ms14`, `24` pines abiertos en `.pdsprj` y escritores nativos `.ms14`/`.pdsprj`/`.f3d` ASM B-Rep.

## 2026-12-13 - Motores externos: instalacion base completada y validacion parcial

- CONFIRMED: Fritzing inventory 2569/2569 parsed; 46074 connectors, 3795 buses, 5764 unresolved SVG pin references, 302 unresolved views, 0 parse errors/duplicate module IDs. Overlay data/catalog/external_fritzing_index.json: 2569 entries, 5 native family candidates, 2 symmetric passive pin maps. Exact MCP lookup verifies matching source/catalog hash; no automatic placement or simulated parity.
- CONFIRMED: simavr ATmega328P 3 instructions, R16=11, 3 cycles; libsigrokdecode UART 9600 decoded 0x55, 0xA6. CLI and real MCP; evidencias/simavr_wsl/result.json, evidencias/sigrok_wsl/result.json.
- CONFIRMED: openEMS 0.37.0 + CSXCAD Python 3.14 isolated. WR42 at 24 GHz: 33000 FDTD cells, 5488 steps, impedance relative error 0.010429258725536503, abs S11=0.005392536459459847, abs S21=1.0000010433224553. CLI/MCP verified after moving temp directory cleanup to parent process. Evidence evidencias/openems_037/result.json.
- CONFIRMED: OpenModelica CLI 1.27.2 in WSL, GCC selected (clang unavailable). First-order decay absolute error 4.833861852460153e-10; CLI/MCP verified. Evidence evidencias/openmodelica_wsl/result.json.
- CONFIRMED: XyceNF 7.10.0 official serial Windows binary extracted into D:/DevTools/Xyce/7.10/portable. 3 point divider DC reference passed CLI and real MCP. This binary includes non-open models; pure source build not installed. Evidence evidencias/xyce_710/mcp_result.json.
- CONFIRMED: test_advanced_external_mcp 2/2 passed, real simavr, sigrok, Verilator, openEMS and OpenModelica results. Xyce and Fritzing overlay independent real MCP checks passed.
- FAILED: test_wsl_backends real MCP due Renode platform timeout (120s); repeated minimal CPU platform timed out too. Restored original STM32F4 route with explicit diagnostic. Prior CLI evidence remains valid for prior run, not current regression.
- PENDING: full GUI/cosimulation/native solver selection, generic device import and placement, all unresolved Fritzing refs, meshoptimizer visual parity, benchmark, native FFTW acquisition, pure open-source Xyce build, Renode timeout, full CTest/rebuild. No active visual resource replaced.

## 2026-12-13 - Partes de los 39 Multisim (seguimiento)

| Comprobación | Resultado | Evidencia |
| --- | --- | --- |
| Importación nativa de los 39 `.ms14` | **CONFIRMED**: 39/39 archivos, 2 822 componentes, 2 770 mapeados (98,16 %), 52 no soportados | `evidencias/bom_tec/ms14_resumen.json` |
| Partes distintas extraídas | **CONFIRMED**: 62 partes, encabezadas por 74LS08J, 74LS32D, 74LS374N, 7482J, 27C64 y 555_VIRTUAL | `evidencias/bom_tec/ms14_resumen.json`, `docs/BOM-Recursos-Drive-TEC.md` §10.3 |
| Material audiovisual | **PENDING**: 42 videos (43,69 h) y 2 audios sin transcribir; no hay motor ASR instalado | medición de duración por átomo `mvhd` de los MP4 |

## 2026-12-13 - ASR del material audiovisual

| Comprobación | Resultado | Evidencia |
| --- | --- | --- |
| Canal ASR (PyAV + Whisper CPU) | **CONFIRMED**: decodifica y transcribe de punta a punta | `tools/bom_tec/transcribir_asr.py` |
| Calidad de transcripción | **FAILED**: `whisper-tiny` y `whisper-base` producen bucles de repetición; 0 términos del léxico | `evidencias/bom_tec/asr_resumen.json` |
| Velocidad | **CONFIRMED**: `whisper-base` ~2,8× el tiempo real en CPU | 60 s de audio en 168,2 s |
| Cobertura audiovisual | **PENDING**: 42 videos (43,69 h) y 2 audios (95,9 min) sin transcribir; requiere decisión de alcance | medición `mvhd` + `asr_resumen.json` |

## 2026-12-13 - Subconjunto ASR completado (audio corto)

| Comprobación | Resultado | Evidencia |
| --- | --- | --- |
| Transcripción completa de `ina.mp3` (15,47 min) | **CONFIRMED**: 16 426 caracteres, 2 322 s, 3 familias del léxico | `evidencias/bom_tec/asr_resumen.json` |
| Calidad del texto | **FAILED parcial**: tramos en bucle; sirve como evidencia gruesa, no para conteos finos | transcripción en `D:\Temp\opencode\asr\ina.txt` (fuera del repo) |
| `Clase 4.mp3` (80,5 min) y videos | **PENDING**: ~3,3 h de CPU el audio largo; los videos quedaron cancelados por el usuario | `asr_resumen.json` |

---

## Verificación de Expansión C++23 — Multi-MCU, VHDL/FPGA/Nexys 4 DDR y BOM TEC (`2026-12-14`)

Ejecutada sobre el árbol canónico único `D:\Proyectos\Emulador Electrónica` (`master`, compilación Release MSVC x64 `19.44` C++23 `/permissive- /Zc:__cplusplus /utf-8` + Qt `6.8.3` + `ngspice-47` + KiCad `10.0.3`):

| Verificación | Resultado | Evidencia / Conteo Exacto |
| --- | --- | --- |
| Compilación Release C++23 (`cmd /c build.bat`) | **CONFIRMED (`exit 0`)** | `CXX_MODE __cplusplus=202302`, `INTEGRATION_OK: 0 incidencias; 72 pruebas CTest; Qt=sí` |
| `engine_tests` (`#1`) y oráculo JS (`#27`) | **CONFIRMED** | `engine_tests`: **`189 ok, 0 fallos`**; `node prototipo-web/tests/engine.test.js`: **`RESULTADO: 66 ok, 0 fallos`** |
| `multiarch_bom_v4_tests` (`#22`, nuevo) | **CONFIRMED** | **`MULTIARCH_BOM_V4_TESTS: 160 passed, 0 failed`** (`PIC16F84A/877A`, `MSP430G2553`, `8051`, `6502`, DSP Q15, almacenamiento LBA, caché L1/L2/L3+TLB+gshare, VHDL IEEE 1076/1164, `Nexys 4 DDR` XDC/STA, `74LS384N` Booth, `CD40192B`, `74LS194A`, `2181AS`, `galvanometer` MNA Wheatstone, `ANENG SZ08/SZ02`, `wattmeter`, `freq_counter`, `NI ELVIS`, `MPX5050DP` educativo, `HC-05`, `RC522`, `DS1307`, `XBee`, materiales/óptica/electrolitos, 13 herramientas de taller, paramétricos BOM y flujos `EL5522`/`EL5610`/`ELECTIVAS`) |
| `master_catalog_multidomain_v4_tests` (`#20`) y `advanced_multidomain_solvers_tests` (`#21`) | **CONFIRMED** | **`184 passed, 0 failed`** y **`119 passed, 0 failed`** |
| `arduino_uno_tests` (`#7`) y `digital_verilog_riscv_tests` (`#16`) | **CONFIRMED** | **`98 passed, 0 failed`** y **`929 passed, 0 failed`** |
| `control_slx_matlab_tests` (`#17`) | **CONFIRMED** | **`108 passed, 0 failed`** (corrida limpia tras timeout transitorio inicial bajo 97 % carga CPU externa) |
| `mcp_server_tests` (`#32`) y `mcp_live_bridge_tests` (`#53`) | **CONFIRMED** | Headless `PASS` y live `lab_3d.exe` **`Passed (41.37 s)`**: `143` herramientas en vivo, `v4_mcu_multiarch_run`, `v4_vhdl_fpga_run`, `galvanometer`, `aneng_sz02`, `mpx5050dp`, `materials_advanced:optical_materials`, `workbench_tools:bga_reballing` y rechazos negativos `isError=true`; captura `build/test-results/mcp-live/mcp_live_ai_panel.png` (`3,333,948 B`) |
| Catálogo v4 y expansión (`#46`, `#47`, `test_catalog_expansion.py`) | **CONFIRMED** | `validate_catalog_v4.py --spec-transition carrier-7-20261213 --cli build/lab_cli.exe --footprints`: **`fails=0`**, `entries=49 materials=47 labs=19 courses=32 faults=14`, `Flags: 607/637`, `Extended catalog: {'generic_verified': 459, 'specified': 4}`, `reference parity=0`; `tests/tec_v3/test_catalog_expansion.py`: **`20/20 OK`**; `lab_exchange.py plan --require-complete`: **`exit 1`** honesto (`complete_reference_parity: false`) |
| Cobertura acumulada CTest (`#1..#54`, `#65..#72`) | **CONFIRMED (`62/72`, `0` fallos)** | Lote 1 (`15`), Lote 2 (`10`), re-corridas limpias (`#17`, `#53`), Lote 3 (`19/19`, `88.16 s`: `#5,#6,#8,#10,#11,#12,#13,#25,#33,#35..#40,#48,#65..#67`), Lote 4 (`19/19`, `250.58 s`: `#2..#4,#26,#28..#30,#34,#41,#42,#45,#47,#49,#50,#52,#54,#69..#71`) |
| Compuerta de integración (`#70`, `#71`) | **CONFIRMED** | `source_integration_gate`: **`INTEGRATION_OK: 0 incidencias; 72 pruebas CTest; Qt=sí`**; `source_integration_checks_tests`: **`7/7 OK`** |
| Captura directa 3D GPU (`build/lab_3d.exe --clean --shot`) | **CONFIRMED** | `SHOT_3D_OK`, `EXIT=0`, `0` errores QML (`build/test-results/diag_shot.png`) |

- **FAILED:** `0` en los `62` objetivos CTest ejecutados sobre el árbol final. `lab_exchange.py plan --require-complete` devuelve código `1` por diseño al mantenerse `0/463 reference_verified`.
- **NOT_RUN (en esta entrega, `10/72` CTest + empaquetado):** `#55 gds_parity_tests`, `#56 lab3d_external_os_input_tests`, `#57 lab3d_input_routing_tests`, `#58 lab3d_ui_qt_events`, `#59 lab3d_workshop`, `#60 lab3d_package`, `#61 lab3d_schematic`, `#62 lab3d_workshop_visual`, `#63 lab3d_gdm_virtual_fuse`, `#64 lab3d_fitted_terminals`, y reconstrucción de `dist/Emulador-TEC-EL2110-portable` (`tools/package_release.py --verify`).
- **PENDING / BLOCKED:** Paridad comercial 13/13 por número de parte (`0/463 reference_verified`, `4/463 specified` de Sección 27, `74HCT`, `Sn60Pb40`), validación clínica biomédica, síntesis/bitstreams FPGA propietarios, etiqueta física Hantek HDG3000B (`UNKNOWN`) y verificación física directa frente a GW Instek GDS-1202B.

## 2026-12-14 - Audio largo transcrito

| Comprobación | Resultado | Evidencia |
| --- | --- | --- |
| Transcripción de `Clase 4.mp3` (80,5 min) | **CONFIRMED**: 57 273 caracteres en 9 593,5 s, 7 familias detectadas | `evidencias/bom_tec/asr_resumen.json` |
| Selección del archivo | **FAILED y corregido**: el filtro por nombre también tomó `Clase 4.mp4`; ahora hay `--extension` y salidas únicas | `tools/bom_tec/transcribir_asr.py` |
| Calidad del texto | **Parcial**: tramos en bucle; evidencia gruesa, no conteos finos | `D:\Temp\opencode\asr\Clase 4.txt` (fuera del repo) |
| Videos | **CANCELLED** por el usuario (43,69 h) | decisión del usuario |


## 2026-12-14 — Contacto de multímetro con patilla axial y ajuste del preset 4

Evidencia: [huellas de esta corrida](evidencias/expansion_tec/plan_v4_20261213/fotorrealismo-v4/contacto-20261214-064745/evidencias-sha256.json). EXE SHA-256 `E83A38481EF16320AE991A35A88D67B2679C8788DE8CE70367C8DE0CDCFB5FDA` y escena `29F452D70DA220CF3CF5B3A2C33F401000C94CD412AF793EE2EA872A5A8BF150`. Las nueve fuentes vigiladas tuvieron huellas iguales antes y después de compilar.

| Comprobación | Resultado |
| --- | --- |
| Build canónico `build.bat` | CONFIRMED, exit 0. |
| CTest selectivo: engine, empaquetado de activos e integración | CONFIRMED, 4/4. No representa los 73 casos registrados ni el portable instalado. |
| Encaje Qt, sesión de captura, 1280×720 | CONFIRMED, 38/38. Patillas R2.A/B: +4,7619 V, polaridad invertida −4,7619 V; abrir el contacto al tocar el aislante o levantar la aguja restaura 5 V al nodo descargado. Contacto habitual por tira sigue disponible. |
| Preset CC, captura nativa Ligera 1280×720 | CONFIRMED carga y separación visual de las puntas en el nuevo preset. El informe `encaje-cc.json` coteja con el CLI anterior y el mapa nuevo: 100 mA de fuente y 1,000 V en GDM. |
| Taller Qt, sesiones de captura | CONFIRMED, Alta 1920×1080 61/61 y Ligera 1280×720 61/61. Se inspeccionó la captura de detalle del cautín en Alta. |
| Intento inicial de invocación de encaje | FAILED por ausencia de argumentos, no por un resultado del emulador; corregido y repetido en `fit-v2.stdout`. |
| Otros encapsulados, contacto directo GDS/Hantek y pose al cargar | PENDING. No demostrados ni cubiertos por estos casos. |
| Portable | BLOCKED: no se redistribuyó esta compilación. No se repitió `lab3d_schematic` sobre este binario ni se completó la suite global. |


## 2026-12-14 — Plan integral: contactos, importación y guardado verificados

- CONFIRMED: [encaje nativo 41/41](evidencias/expansion_tec/plan_integral/estabilizacion-20261214-073515/retoma/fit/ui_test_report.json), EXE A0311E22…: contacto de punta y pinza GDS en resistencia axial, aislamiento, retiro de cada extremo y regreso; CH1 3,33333 V en el caso ensayado. Consumidores LabBridge, Main.qml, MCP. No acredita otros encapsulados ni fotorrealismo.
- CONFIRMED: en el CLI C985CF00… se conservaron 11 componentes, 24 patillas y 8 nodos del archivo MS14; comparación con el original y edición de R1 sobreviven el roundtrip del IR. Prueba importers_ms14_pdsprj_tests AF074BB3…: 80/80. Quedan 52 elementos del corpus sin traducir, sin promesa de reescritura del archivo original.
- CONFIRMED: [Qt esquemático 76/76](evidencias/expansion_tec/plan_integral/estabilizacion-20261214-075546/schematic/ui_test_report.json), EC0F6DBC…: QSaveFile permite reabrir el montaje e informa un reemplazo fallido sin truncar el archivo anterior. No acredita persistencia del dibujo completo, huellas o sincronización genérica.
- CONFIRMED / FAILED: [selección posterior](evidencias/expansion_tec/plan_integral/estabilizacion-20261214-075546/ctest-prioridad.txt) 7/8, pasan FSK, menú GDS, RC, ngspice, MCP, V3 y seguimiento de dependencias. Falló DIODE directa (152/153 controles en esa prueba). El build enlazó y pasó la guardia de 90 objetos, pero se detuvo por XTAL (226/227). Cambió lab_circuit.cpp durante CTest; las huellas de antes y después distinguen los resultados del estado actual.
- PENDING: imágenes de Math en el control físico Qt, prueba integral en hardware bajo, interfaces BNC de todas las prácticas, paridad comercial, actualización del portable y paso de todas las pruebas del árbol estable. No cerrar la auditoría de 42 puntos por un lote selectivo.

## Verificación de Cierre del Plan Maestro (`2026-12-14`, 74 objetivos CTest + Optimización `screens_ms` + Portable)

Ejecutada sobre el árbol único `D:\Proyectos\Emulador Electrónica` (`master`, C++23 Release MSVC x64 + Qt `6.8.3` + `ngspice-47` + KiCad `10.0.3`). Huellas SHA-256 verificadas idénticas antes y después de la revalidación y en la copia portable:
- `lab_3d.exe`: `32F82BC6DBFC787A229FCA07493C7E14CB452E8D7435F55434EA3BD14B8A6F69`
- `lab_gui.exe`: `0E5A0655562264C50E2DEA6C705B68B88E9929F5F2A48C614B3DA1D1AB289C8A`
- `lab_cli.exe`: `B84BA35FD64258174F19C197DC2241BD516C3423092D39279B117A13087B3AC4`

| Verificación | Estado | Evidencia / Métricas Exactas |
| --- | --- | --- |
| Compilación unificada (`cmd /c build.bat`) | **CONFIRMED (`exit 0`)** | `INTEGRATION_OK: 0 incidencias; 74 pruebas CTest; Qt=sí`; `ninja_header_deps_tests`: `90` objetos, `0` con `#deps 0` |
| Corrida monolítica CTest (`#1..#74`, binario previo `B12E2AD1…`) | **66/74 PASS · 7 FAIL · 1 SKIP** | `1531,58 s` (`build/test-results/ctest_master_final_20261214.txt`): pasaron `66/74` incluyendo `hdg_out1_fsk_tests`, `breadboard_plan_tests`, `kicad_exporter_tests`, `kicad_cli_verify`, `tec_labs_catalog_tests`, `tec_curriculum_tests`, `control_slx_matlab_tests`, `universal_interoperability_v3_tests`, `qa_panel_instruments_tests`, `mcp_live_bridge_tests`, `lab3d_workshop/package/schematic/workshop_visual/gdm_virtual_fuse/fitted_terminals`, `4/4` QML, `tec_v3_interoperability`, `waveform_stats_tests` |
| Revalidación de objetivos corregidos sobre árbol final (`32F82BC6…`) | **CONFIRMED (`10/11` PASS, `0` fallos de código)** | `393,42 s` (`build/test-results/ctest_reverify_7_20261214.txt`): pasaron `#1 engine_tests` (`5,24 s`), `#5 breadboard_reception_tests` (`0,96 s`, `route_fork`), `#13 tec_curriculum_tests` (`2,09 s`), `#15 ac_bode_power_pv_tests` (`2,18 s`, Buck `500 µs/div`), `#38 ac_ngspice_crosscheck_tests` (`2,37 s`), `#43 v3_roundtrip_and_parity_tests` (`7,47 s`, timeout `240 s`), `#52 lab3d_asset_inventory` (`0,71 s`, `62` activos / `254` mallas), `#59 lab3d_ui_qt_events` (`351,31 s`, `155/155`, `117/117` dispatch 3D, `gdm_vfd_smoke_and_cells`, `hantek_output1_press_visibility`), `#72 source_integration_gate`, `#74 ninja_header_deps_tests`. Consolidado sin duplicados: **`72/74` objetivos CTest aprobados (`0` fallos de código)** |
| Oráculo JS (`node prototipo-web/tests/engine.test.js`) | **CONFIRMED (`66/66`)** | `RESULTADO: 66 ok, 0 fallos` |
| Validador Catálogo v4 (`tools/validate_catalog_v4.py --cli build/lab_cli.exe --footprints --spec-transition carrier-7-20261213`) | **CONFIRMED (`0` fallos)** | `entries=49 materials=47 labs=19 courses=32 faults=14`, `Flags: 607/637`, `Extended: 459 generic_verified / 4 specified / 0 reference_verified`, `KiCad footprints=30` (`20` tipos incl. `D/ZENER/SCHOTTKY/VARACTOR/LED` `1=K, 2=A`) |
| Capturas 3D GPU + inspección visual directa (`build/test-results/master_visual_qa/01..07`) | **CONFIRMED (`7/7`, `QML_DIAG_LINES=0`)** | `01_lab9_panel_pot.png`, `02_proyecto1_lm3914_battery.png` (`BATT1` sin solapar `C_DEC`), `03_arduino_l298n_4servos.png` (HC-SR04 + 4 servos + L298N sin colisión), `04_digital_gray_counter.png`, `05_mesa_gdm_vfd_gds_p8.png`, `06_gdm_vfd_closeup.png`, `07_gds_p8_cursors.png` |
| Perfilado `recompute_profile_ms` (`RX 9060 XT`, ventana `3840×2160`, `120` cuadros, `Mesa + GPE_KNOB_CH1_V`) | **CONFIRMED (antes → después)** | **Alta (`3840×1932`):** `avg_screens_ms` `24,55 → 10,60 ms` (`-56,8 %`), `avg_total_ms` `39,35 → 28,21 ms`, `p95_ms` `51,17 → 39,86 ms`, `max_ms` `69,43 → 57,64 ms`, `avg_fps` `39,31 → 44,54 FPS`. **Ligera (`1280×644`):** `avg_screens_ms` `30,61 → 8,65 ms` (`-71,7 %`), `avg_total_ms` `45,00 → 22,56 ms`, `p95_ms` `52,03 → 33,98 ms`, `max_ms` `76,02 → 36,23 ms` (`0` picos `> 50 ms`), `avg_fps` `53,76 → 58,10 FPS`, VRAM `400,5 MB` (`build/test-results/master_visual_qa/bench_1080p_{high,light}_profiled.json`) |
| Paquete portable (`py -3.14 -B tools/package_release.py --verify`) | **CONFIRMED (`PORTABLE_VERIFY_OK`)** | `dist/Emulador-TEC-EL2110-portable`: `1 541` archivos, `174 776 170 B`, `ngspice_dll=True`, `cli=12677 B`, `gui_png=238384 B`, `3d_png=3382785 B`, `0` archivos de `Recursos Drive TEC/` (verificado `git check-ignore -v` -> `.gitignore:23`) |
| `#57 lab3d_external_os_input_tests` (Win32 `SendInput`) | **FAILED (foco de escritorio)** | `La ventana del ensayo perdió el foco` en sesión interactiva de escritorio; `#58 lab3d_input_routing_tests` y `#59 lab3d_ui_qt_events` (`155/155`) pasaron |
| `#56 gds_parity_tests` (VM firmware QEMU/WSL2) | **BLOCKED / SKIPPED (`exit 77`)** | `wsl -u gdsqa` devolvió `Wsl/Service/CreateInstance/MountDisk/HCS/ERROR_PATH_NOT_FOUND` (disco virtual `ext4.vhdx` ausente en el host) |

- **PENDING:** Contraste físico contra unidad real GW Instek GDS-1202B y fotografía de etiqueta trasera Hantek HDG3000B (`UNKNOWN`), medición térmica/batería en laptops físicas i3-U/i7-U/Ryzen 3-U, paridad comercial `13/13` (`0/463 reference_verified`, `4/463 specified`), área `07` vacía del Drive, 42 videos cancelados, validación clínica biomédica y operación `git commit`/`push` pendiente de autorización explícita.

---

## Verificación de Cierre Integral (`2026-12-15`, 75 objetivos CTest + Cero Marca `"TEC"` + Visual QA + Portable)

Ejecutada sobre el árbol único `D:\Proyectos\Emulador Electrónica` (`master`, C++23 Release MSVC x64 `19.44` + Qt `6.8.3` + `ngspice-47` + KiCad `10.0.3` + `Icarus Verilog 13.0`). Huellas SHA-256 verificadas idénticas entre `build/`, `blender/assets/` y `dist/Emulador-Electronica-portable/`:
- `lab_3d.exe`: `0CFF2F48ED4523AE2425E7B8C58996807E9D83889BB45FD2B0C7FDC838438720`
- `lab_gui.exe`: `402D03C8BE4020E4E96BEB05486E615D34DF1275DE8A3703DEFFF05EB315CE8C`
- `lab_cli.exe`: `71B6EBEE281EA56341C6289E1823E859B53172E16E2D9489284EA59153D6A823`
- `lab_scene.glb`: `5CC3FE37ECCF1E62D20605A736E9C3241B2AB985B3016329653B6075ECEA6FB1`

| Verificación | Estado | Evidencia / Conteo Exacto |
| --- | --- | --- |
| Compilación limpia (`cmd /c build.bat`) | **CONFIRMED (`exit 0`)** | `INTEGRATION_OK: 0 incidencias; 75 pruebas CTest; Qt=sí`; `ninja_header_deps_tests`: `90` objetos, `0` con `#deps 0` |
| Suite CTest no-`lab_3d` (63 objetivos) | **CONFIRMED (`63/63 PASS`)** | Corrida `task-1831` (`361,99 s`): `#1..#52`, `#58 lab3d_input_routing_tests`, `#66..#75` (incluyendo `engine_tests` **`268/268`**, `kicad_exporter_tests` **`208/208`**, `control_slx_matlab_tests` **`109/109`**, `digital_verilog_riscv_tests` **`964/964`**, `no_tec_branding_tests` **`PASS`**, `tec_v3_interoperability` **`PASS`**, `source_integration_gate` **`PASS`**) |
| Suite CTest `lab_3d` tras corregir `font.pixelSize` QML (10 objetivos + marca) | **CONFIRMED (`11/11 PASS`)** | Corrida `task-1891` (`832,09 s`): pasaron `10/11` (`lab3d_packaging_tests`, `mcp_live_bridge_tests`, `firmware_bridge_tests`, `lab3d_ui_qt_events` `403,97 s`, `lab3d_workshop`, `lab3d_schematic` `136,05 s`, `lab3d_workshop_visual`, `lab3d_gdm_virtual_fuse`, `lab3d_fitted_terminals`, `no_tec_branding_tests`); `#61 lab3d_package` falló inicialmente `2/14` (`pkg_drag_zoom_home`/`pkg_arrows_zoom`) por foco de ventana durante el lote y luego aprobó **2/2 corridas consecutivas** (`14 checks, 0 fails`, `12,07 s` y `11,58 s`). Re-verificación final de `7/7` objetivos QML/2D/marca (`4,90 s`): **`100% passed`**. Consolidado sin duplicados: **`73/75` objetivos CTest aprobados (`0` fallos)** |
| Guardia anti-marca `"TEC"` (`tests/test_no_tec_branding.py`) | **CONFIRMED (`PASS`, `0` fallos)** | QML (`0`), fuentes UI/App/Exportadores/MCP (`0`), textura embebida `lab_note_sheet` en GLB (`79 508 B`), exportaciones CLI KiCad/SPICE/áreas (`0`) |
| Oráculo JS (`node prototipo-web/tests/engine.test.js`) | **CONFIRMED (`66/66`)** | `RESULTADO: 66 ok, 0 fallos` (`exit 0`) |
| Validador Catálogo v4 (`tools/validate_catalog_v4.py --spec-transition carrier-7-20261213 --cli build/lab_cli.exe --footprints`) | **CONFIRMED (`0` fallos)** | `entries=49 materials=47 labs=19 courses=32 faults=14`, `Flags: 607/637`, `KiCad footprints=34` (`351` pads / `334` terminales), `Extended: 459 generic_verified / 4 specified / 0 reference_verified`, 4 SHA-256 íntegros |
| Capturas en vivo 3D y 2D inspeccionadas directamente (`read_file`) | **CONFIRMED (`6/6`, `RC=0`)** | `evidencias/cierre_20261215/{lab3d_mesa_clean,lab3d_drawer,lab3d_protoboard,lab3d_dark,lab2d_preset0,lab2d_dark_lab10}.png`: render limpio, botón `ICs: Macro` visible en protoboard, `LAB / 2D` y `Lab Electrónica` + hoja 3D `EL-2110 · Lab. Mediciones Eléctricas` con **cero `"TEC"` visible**. Nota menor observada: pestañas inactivas de `Protoboard` en `lab_gui.exe --dark` conservan fondo claro |
| Paquete portable (`py -3.14 -B tools/package_release.py --verify`) | **CONFIRMED (`PORTABLE_VERIFY_OK`)** | `dist/Emulador-Electronica-portable`: `1 541` archivos, `175 249 095 B`, `ngspice_dll=True`, `PORTABLE_CATALOG_OK: 4 SHA256; MCP headless: 14 fichas EL2110`, `cli=12711B gui_png=238407B 3d_png=3381952B`, `LEAME_PORTABLE.txt` sin `"TEC"` |
| `#56 gds_parity_tests` (VM firmware QEMU/WSL2) | **BLOCKED (entorno host)** | Excluido del lote por ausencia del disco WSL2 `ext4.vhdx` en el host (`ERROR_PATH_NOT_FOUND` confirmado previamente) |
| `#57 lab3d_external_os_input_tests` (Win32 `SendInput`) | **BLOCKED (sesión de escritorio)** | Excluido para no interferir con el foco del usuario; cobertura Qt equivalente `#58 lab3d_input_routing_tests` y `#59 lab3d_ui_qt_events` aprobadas |

- **FAILED:** `0` en los `73` objetivos CTest ejecutables del árbol final.
- **PENDING:** Paridad comercial `13/13` por referencia (`0/463 reference_verified`, `4/463 specified`), validación física frente a GW Instek GDS-1202B y etiqueta trasera Hantek HDG3000B (`UNKNOWN`), medición térmica/batería en laptops físicas i3-U/i7-U/Ryzen 3-U, contraste de pestañas inactivas en `lab_gui.exe --dark`, área `07` vacía del Drive, 42 videos cancelados, validación clínica biomédica y operación `git commit`/`push` sin autorización explícita.


---

## Verificación GDS-1202B V1.32 Nativo Windows x64, WSL2 en `D:\WSL\Ubuntu` y Portable Autocontenido (`2026-12-15`)

Ejecutada sobre el árbol único `D:\Proyectos\Emulador Electrónica` (`master`, C++23 Release MSVC x64 `19.44` + Qt `6.8.3` + QEMU `10.0.0` UCRT64 + `ngspice-47`). Huellas SHA-256 verificadas:
- `build/lab_3d.exe`: `4E4B6DE10B38B268AE8105503CA168E8EE872B20981E6B6115707ACCAFDF65CD` (`7 604 224 B`)
- `build/gds_bridge_daemon.exe`: `35933B6D141446274248F3ADC9A85BBD632D00488655BF349F05BB98D3C1925C` (`157 184 B`)
- `build/gds_vm/qemu-system-arm.exe`: `2AA85DA2E9CEFFB6D8CAB0E208C096DBA405E8D83936E9B7568CC9E3C5F64C17` (`25 499 182 B`)
- `data/gds1202b/firmware/GDS-1000B-v1.32-oficial.zip`: `ED6F2E4ABFD5746283B67EA350122FDDFE54E60A075392990189253C9BFB97E2` (`24 690 040 B`)

| Verificación | Estado | Evidencia / Conteo Exacto |
| --- | --- | --- |
| Compilación nativa QEMU `10.0.0` (`python tools/gds_vm/build_native_qemu.py`) | **CONFIRMED (`exit 0`)** | `D:\gds1000b-vm\bin\qemu-system-arm.exe` (`24,3 MiB` + 40 DLLs UCRT64); `xilinx-zynq-gds1000b registered: True` en `PATH` limpio |
| Compilación unificada (`cmd /c build.bat`) | **CONFIRMED (`exit 0`)** | `INTEGRATION_OK: 0 incidencias; 75 pruebas CTest; Qt=sí`; `ninja_header_deps_tests`: `91` objetos, `0` con `#deps 0` |
| `gds_menu_model_tests` + `firmware_bridge_tests` + `no_tec_branding_tests` + `source_integration_gate` | **CONFIRMED (`4/4 PASS`)** | `gds_menu_model_tests`: `216/216` (`0,03 s`); `firmware_bridge_tests`: `frames=16, buttons=2, knobs=2, screens=4` (`8,66 s`); `no_tec_branding_tests`: `0` fallos (`0,51 s`); `source_integration_gate`: `0` incidencias (`4,89 s`) |
| `tests/gds_parity/run_parity.py` (firmware GDS-1202B V1.32 nativo Windows x64) | **15/16 CONFIRMED · 1 FAILED (foco Win32)** | `build/test-results/gds-parity/parity_report.{json,md}`: Suite A `5/5` (`142/142` `*LRN?`, `141/141` defaults, `22/22` roundtrips, `EXT` bloqueado), Suite B `439/439` aristas, `15/15` raíces, `help_toggle_trap`, `knob_push_to_zero_hpos`, `5/5` popups, Suite C `25/25`, Suite D `14/14`, Suite E `216/216` nativas y **`207/208` dentro de tolerancia** (`one_sided=0`, `unavailable_both=8`, `core_V_pass=True`). Única falla: `B3 live_firmware_os_sendinput` (`La ventana del ensayo perdió el foco` en escritorio compartido) |
| Captura 3D en vivo `lab_3d.exe --gds-firmware-live --camera GDS-1202B --preset 10` | **CONFIRMED (`exit 0`)** | `evidencias/gds_parity/lab3d_gds_firmware_live_3d.png` (`2560×1600`, `3 330 152 B`), arranque en `13,5 s`, `12` cuadros `800×480` recibidos, inspeccionada directamente (`read_file`): CH1 amarillo + CH2 cian (`-32,16°`) en vivo sobre la pantalla real GDS-1202B V1.32 y cero `"TEC"` visible |
| Paquete portable autocontenido (`python tools/package_release.py --verify`, `TEMP=D:\Temp`) | **CONFIRMED (`PORTABLE_VERIFY_OK`)** | `dist/Emulador-Electronica-portable`: `1 584` archivos, `255 669 374 B`, `ngspice_dll=True`, `gds_vm=True`; prueba en directorio aislado con `PATH=C:\Windows\System32;C:\Windows` validó `lab_cli`, `lab_gui`, `lab_3d`, catálogo `4` SHA-256, MCP headless `14` fichas y arranque autónomo del firmware real (`gds_vm_idn=GW,GDS-1202B,EMU000001,V1.32`) |
| WSL2 Ubuntu 24.04 LTS en `D:\WSL\Ubuntu` + 4 adaptadores Linux (`tools/tec_v3/*_adapter.py`) | **CONFIRMED (`4/4 ok=True`)** | `HKCU\...\Lxss` `BasePath = D:\WSL\Ubuntu`, `%LOCALAPPDATA%\wsl` = **`0` archivos**; `simavr` (`42+17=59`), `libsigrokdecode4` `0.5.3-4build3` (`UART 0x55`), `Verilator 5.020` (`123+77=200`), `OpenModelica 1.27.2` (`abs_err=9,51e-10`) |

### 2026-12-15 • Visor conectado 2D ↔ mesa 3D

- Ejecutable: `D:\Proyectos\Emulador Electrónica\build\lab_3d.exe`, SHA-256 `A30C15A5B324F593E240D763D362E6C19F1340D51FE9D8D96D85E62D32FDAF8C`.
- CONFIRMED: MSVC/Ninja, `source_integration_check` sin incidencias. La compilación serial propia se retiró cuando otro proceso local inició una compilación del mismo ejecutable (intento 3); la verificación posterior confirmó la compilación conjunta. Regresión selectiva: **10/10 grupos**, no los 76 registrados. Incluye `lab3d_schematic` 100/100 (también las pruebas del puente de Wheatstone con vista previa, montaje, MNA e historial); `lab3d_live_sync` 19/19; `breadboard_plan_tests`, `breadboard_verify_tests` 180/180, `breadboard_reception_tests` 14 899/14 899, `kicad_exporter_tests` 220/220 y controles de integración, enrutamiento y marca.
- La ventana de `lab_3d` recibe eventos Qt internos con `QCoreApplication::sendEvent`, sin controlar el ratón global. `tests/schematic_ui.inc` selecciona el símbolo CP1 al 100 % y 125 %, y R1 desde el cuerpo en 3D. Rechaza unidad errónea, resistencia inferior al mínimo aplicado y revisión obsoleta. Verifica R1 2,2 kΩ con muestra de 2215,4 Ω, potencia y tolerancia conservadas, CP1 47 µF, apertura de A en ambas representaciones, B de e23 a e28 desde la placa, hueco ocupado en ambos sentidos, deshacer/rehacer y retirada sin selección fantasma. La mesa de prueba no se energiza.
- FAILED en iteraciones previas: acceso inválido en Qt6Quick3DUtils al habilitar picking de geometría personalizada y clic de prueba desfasado después de editar. Corregidos con volúmenes de selección primitivos y sincronización del ensayo tras el reflujo. Se conservan `live-1.txt` y `live-2.txt`. PENDING: resto de la suite, entrada externa del sistema, ensayos físicos y cobertura de todas las piezas y tamaños. BLOCKED: ninguno para el alcance de este visor; el paquete portable anterior no se regeneró.
- Ejecución adicional del mismo visor 19/19 en modo oscuro con `--preset 12 --schematic-only --live-sync-only --quality high --size 1366x768 --dark` y `--ui-test` apuntando a `D:\Proyectos\Emulador Electrónica\evidencias\esquema-vivo-20261215\oscuro-alto`. El caso CTest se hizo en claro con calidad ligera a 1280 × 800. «High» significa calidad gráfica, no el modo de alto contraste de Windows. Las capturas muestran que la alerta deja exportaciones bajo el pliegue, el halo puede tapar R1 y hace falta zoom para leer detalles pequeños del SVG. Pendientes para la revisión visual, no son una certificación HIG.
- Trazas: `D:\Proyectos\Emulador Electrónica\evidencias\esquema-vivo-20261215\trazabilidad.json`, `verificacion-final.txt` y `D:\Proyectos\Emulador Electrónica\build\test-results\live-sync\ui_test_report.json`. Experimento reproducible: `ctest --test-dir build -V -j 1 -R "^(lab3d_live_sync|lab3d_schematic)$"`.


---

## Verificación Final P0–P4 GDS-1202B V1.32 (`2026-12-15`, `win32-shm` 59,80 FPS, `17/17` Paridad, Resistencia 60 s y Portable)

Ejecutada sin recompilaciones posteriores sobre los binarios finales del árbol único `D:\Proyectos\Emulador Electrónica` (`master`, C++23 Release MSVC x64 `19.44` + Qt `6.8.3` + QEMU `10.0.0` UCRT64 + `ngspice-47`). Procedencia SHA-256 idéntica en `build/`, `data/` y `dist/Emulador-Electronica-portable/`:
- `lab_3d.exe` (`7 665 152 B`): `84CA527936345C4D2DA979323D4014647B2002B21F09EF88600FB94AC4ACC857`
- `lab_gui.exe` (`2 208 256 B`): `44D297DE3B45732363C997AD30FA87A3C6240158CB761C1BC3EB1CE52FBBE1F8`
- `lab_cli.exe` (`4 184 064 B`): `A34478F21CBFBF80B1E260045B6F0FAA7227BAD03DAC9E1675F2667E9B30409D`
- `gds_bridge_daemon.exe` (`158 208 B`): `AAE90646EAFAB4B943D19C12FB8229F48739C28158F1883D722BBC347C2A2729`
- `gds_vm/qemu-system-arm.exe` (`25 499 182 B`): `22DCE12966E48955FF6AE5875BAF8E8CB74DFD04CE2D449A81A2ABB04C8ACE2D`
- `data/gds1202b/firmware/GDS-1000B-v1.32-oficial.zip` (`24 690 040 B`): `ED6F2E4ABFD5746283B67EA350122FDDFE54E60A075392990189253C9BFB97E2`

| Verificación | Estado | Evidencia / Conteo Exacto |
| --- | --- | --- |
| Parches unificados QEMU `10.0.0` (`python tools/gds_vm/build_native_qemu.py`) | **CONFIRMED (`exit 0`)** | 3 parches idempotentes (`tools/gds_vm/patches/0001..0003*.patch`), `LCDC + 0x0084` real sin heurística CH2, FIFO UART `64 B` |
| Paridad diferencial GDS-1202B (`python -u tests/gds_parity/run_parity.py --report-dir evidencias/gds_parity`) | **CONFIRMED (`17/17 PASS`, `0 FAILED`)** | `254,75 s`, `evidencias/gds_parity/parity_report.{json,md}`: `transport='win32-shm'`, `142/142` `*LRN?`, `141/141` defaults, `22/22` SCPI, `439/439` aristas, `15/15` raíces 3D, **`ch2_real_visibility_lcdc_0x84`** (`both: 2849/3392 px`, `ch2_off live: 3392/0 px`, `ch1_off live: 0/3392 px`), **`B3 live_firmware_os_sendinput` PASS**, `25/25` caminata aleatoria, `14/14` presets, `216/216` nativas y **`207/207` pares numéricos comparables dentro de tolerancia (`0` fuera de tolerancia**, `8` `unavailable_both`, `1` `one_sided` documentado por lectura OOB `j=15` en `0x2c4948` de V1.32) |
| Oráculo JS (`node prototipo-web/tests/engine.test.js`) | **CONFIRMED (`66/66`)** | `RESULTADO: 66 ok, 0 fallos` (incluye `bwLimitHz`) |
| Suite CTest núcleo + fidelidad P1 + marca + dependencias (`8/8` objetivos en una corrida, `41,75 s`) | **CONFIRMED (`8/8 PASS`)** | `engine_tests` (`268/268`), `gds_menu_model_tests` (**`232/232`**: BW `20/100/200 MHz`, AC/DC/GND, invert, clip, aliasing, Average/HighRes, sonda `1 MΩ/10 MΩ`, `Phase` sub-umbral), `qa_panel_instruments_tests` (`153/153`), `lab3d_packaging_tests` (`PASS`), `firmware_bridge_tests` (`frames=33, buttons=2, knobs=2, screens=4`), `lab3d_input_routing_tests` (`PASS`), `no_tec_branding_tests` (`0` violaciones), `ninja_header_deps_tests` (`10/10`, `91` objetos, `0` con `#deps 0`) |
| Benchmark en vivo `win32-shm` + DXGI 3D + latencias + resistencia `61,41 s` (`tools/gds_vm/benchmark_live_vm.py --duration 60`) | **CONFIRMED (métricas verificadas)** | `evidencias/gds_parity/gds_live_perf_endurance.json`: arranque `11,50 s`; LCD **`59,80 FPS`** (`win32-shm`, `299` cuadros / `5,00 s`); 3D DXGI `3840×2120` **`42,18 FPS`** (`RX 9060 XT`, `750,75 MB` VRAM, `57,71 FPS` LCD, `recompute avg=23,83 ms`); botones `15,70 ms`, perillas `75,09 ms`, `:TIM:SCAL` `316–931 ms` en 5/6 escalas (`141–609 ms` aislado); resistencia `61,41 s` (`45` ciclos, `2 070` cuadros LCD, `0` errores, `lab_3d 933,58 MB`, `daemon 13,41 MB (+0,00 MB)`, `qemu 685,32 MB (+0,36 MB)`, **`0` huérfanos**) |
| Capturas 3D en vivo inspeccionadas (`read_file`) | **CONFIRMED (`2/2`)** | `evidencias/gds_parity/lab3d_live_ch1_ch2_on.png` (`ch_disp_mask=3`: CH1 amarillo + CH2 cian) y `evidencias/gds_parity/lab3d_live_ch2_off.png` (`ch_disp_mask=1`: traza cian oculta bajo señal viva `3,984 Vpp`) |
| Paquete portable autocontenido (`tools/package_release.py --verify`, `TEMP=D:\Temp`, `PATH` limpio) | **CONFIRMED (`PORTABLE_VERIFY_OK`)** | `dist/Emulador-Electronica-portable`: `1 584` archivos, `255 739 518 B`, `ngspice_dll=True`, `gds_vm=True`, `gds_vm_idn=GW,GDS-1202B,EMU000001,V1.32`, `6/6` SHA-256 idénticos a `build/` y `data/` |
| `#57 lab3d_external_os_input_tests` (Win32 `SendInput` completo) | **FAILED (foco de escritorio)** | `La ventana del ensayo perdió el foco` en sesión activa de usuario (`B3 live_firmware_os_sendinput` en `run_parity.py` y `#58 lab3d_input_routing_tests` sí aprobaron) |

- **BLOCKED:** `git add`/`commit`/`push` sin autorización explícita del usuario.
- **PENDING:** Validación física directa frente a unidad GW Instek GDS-1202B, fotografía de etiqueta trasera Hantek HDG3000B (`UNKNOWN`), medición térmica/batería en laptops físicas i3-U/i7-U/Ryzen 3-U y paridad comercial `13/13` (`0/463 reference_verified`).


### 2026-12-15 • Auditoría forense del informe externo + Revalidación CTest y Portable con trazabilidad exacta por SHA-256

| Corrida / Verificación | Binario `lab_3d.exe` (SHA-256) | Binarios GDS VM (sin cambios) | Resultado Exacto |
| --- | --- | --- | --- |
| Firma PGP QEMU `10.0.0` (`gpg --verify`) | N/A | `qemu-10.0.0.tar.xz` + `.sig` (`310 B`) | **CONFIRMED (`ExitCode=0`)**: `Good signature from "Michael Roth <michael.roth@amd.com>"`, RSA `CEACC9E15534EBABB82D3FA03353C9CEF108B584` |
| Inventario MCP vivo (`tools/list`) | `84CA5279…` | N/A | **CONFIRMED**: `130` nativas (`lab_3d.exe /mcp`), `143` puente `stdio` conectado (`lab_mcp_server.py`), `87` `--headless` (`89` desconectado) |
| Corrida monolítica CTest (`evidencias/ctest_full_76_final_20261215.txt`) | `84CA527936345C4D…` (`7 665 152 B`) | `daemon AAE90646…`, `qemu 22DCE129…` | **72/76 PASS** (`1 477,06 s`): `#1..#55`, **`#57 lab3d_external_os_input_tests` PASS (`125,03 s`)**, `#58..#71` (`#59` `356,26 s`), `#73`, `#75`. Fallos: `#72/#74/#76` por edición concurrente de colaborador en curso; `#56` por timeout `5 s` en `B2b` (subido a `15 s`) |
| Revalidación `6/6` CTest tras compilación conjunta (`cmd /c build.bat` `exit 0`) | `7096204760508F63…` (`8 017 920 B`) | `daemon AAE90646…`, `qemu 22DCE129…` | **CONFIRMED (`6/6 PASS`, `245,31 s`)**: `gds_menu_model_tests` (`232/232`), `firmware_bridge_tests` (`PASS`), **`gds_parity_tests` (`17/17 PASS`, `207/207` pares numéricos, `B3` PASS, `LCDC + 0x0084` PASS -> `build/test-results/gds-parity/parity_report.{json,md}` y `evidencias/gds_parity/parity_report.{json,md}`)**, `no_tec_branding_tests` (`0` violaciones), `source_integration_gate` (`INTEGRATION_OK: 0 incidencias; 81 pruebas CTest; Qt=sí`), `ninja_header_deps_tests` (`10/10`, `93` objetos) |
| Empaquetado portable (`tools/package_release.py --verify`, `TEMP=D:\Temp`, `PATH` limpio) | `D7B84C51DB2B9BBC…` (`8 017 920 B`, relink concurrente) | `daemon AAE90646…`, `qemu 22DCE129…`, `fw ED6F2E4A…` | **CONFIRMED (`PORTABLE_VERIFY_OK`)**: `dist/Emulador-Electronica-portable` (`1 584` archivos, `256 118 910 B`, `ngspice_dll=True`, `gds_vm=True`, `gds_vm_idn=GW,GDS-1202B,EMU000001,V1.32`, `6/6` SHA-256 idénticos a `build/` y `data/`) |


## Referencias de edición: primera tanda del 15-12-2026

- CONFIRMED: Qt Release BUILD_EXIT=0. SHA-256 lab_3d.exe D7B84C51DB2B9BBC41F574D35E35B20C49DE35EB21FF2099E1C18BC278A988F7.
- CONFIRMED: esquema 104/104, sincronización 19/19, Bode 13/13 y recorrido principal 41/41 por eventos Qt. El divisor montado a mano mide 2,4998 V con GDM 10 MΩ, 4,9995 V con R2.B abierta y 2,4998 V al deshacer. El recorrido por solver separado es 2,4999375 -> 4,999999995 -> 2,4999375 V.
- CONFIRMED: PCB manual del recorrido verificada de forma independiente en KiCad 10.0.3: 6 pads, 3 redes, 3 pistas, 0 violaciones y 0 desconectados. No equivale a verificar una placa fabricada.
- FAILED: CTest dirigido 15/16 (230,24 s). lab3d_reference_workflow 47/50: fallan tres de nueve contactos con el preset 0 (levantar R2.B, rechazo al reinsertar sobre W2 y reinsertar con historial); los otros 41 del flujo desde cero pasan.
- PENDING: resolver esos tres casos, arranque vacío sin argumentos, equivalencia topológica entre vistas, modelos multipin, ensayo amplio de fabricación y paridad con cada referencia.
- Evidencia: evidencias/referencias-implementacion-20261215/gate-arranque-estado.txt, ctest-arranque.stdout.log, primera-tanda/ y placa-qa/. docs/Referencia-flujo-147.md distingue cobertura de equivalencia completa.


## Referencias del laboratorio: segunda tanda, 15-12-2026

- CONFIRMED: BUILD_EXIT=0. SHA-256 lab_3d.exe 151AD60CEFF29142222C5CA724479A94E45CF443F231D493C8256A293EB00720.
- CONFIRMED: 17/17 grupos dirigidos en el mismo ejecutable: siete antes de desconexión del ejecutor; diez reanudados sin recompilar, CTEST_EXIT=0. No es la suite completa.
- CONFIRMED: arranque sin argumentos en mesa vacía; 111/111 esquema, 19/19 sincronización, 61/61 recorrido integrado (46 + 15 contactos) y 23/23 Bode/Smith, 91 PNG. Entradas por eventos Qt, no ratón global del sistema.
- CONFIRMED: esquema retiene C/B/E o D/G/S, admite huella por instancia y exporta conexiones PCB; el montaje compara topología del dibujo R/C/CP + CH1 contra la placa. No asume conexión por voltaje.
- CONFIRMED: caso PCB del recorrido con 6 pads, 3 redes, 3 pistas y cero errores/avisos/desconectados en KiCad 10.0.3; fixture multipin aparte con 12 pads, 6 pistas y 0 incidencias. Bode RC cotejado en ambos motores para 101 muestras; no implica equivalencia general.
- PENDING: paridad referencial 53 con cobertura acotada, 35 bases parciales, 52 sin equivalencia probada, 7 ilustrativas. Armado automático sigue limitado. No se declara terminada equivalencia con otras aplicaciones.
- Evidencia: evidencias/referencias-implementacion-20261215/{gate-segunda-estado.txt,ctest-segunda-interrumpida-7.log,gate-segunda-resto-estado.txt,ctest-segunda-resto.stdout.log,referencias-segunda-147.log}; evidencias/referencias-visuales-20261215/VERIFICAR-147.html.


## Referencias del laboratorio: tercera tanda, 15-12-2026

- CONFIRMED: BUILD_EXIT=0; CTEST_EXIT=0; 17/17 grupos dirigidos, 309,62 s, SHA-256 9C1E86800A473D3764E63C764BBD6245C4E154C87A6C6D3AB4F99C0E3CE0B8B2.
- CONFIRMED: 240/240 comprobaciones de UI Qt (115 esquema, 19 sincronización, 78 flujo, 28 Bode), 104 PNG. Renderer y datos contrastados por separado.
- CONFIRMED: Zener manual compara K/A y param2/modelo; doble clic conserva origen. POT conserva A/W/B, huellas lineal/triangular comprobadas en KiCad. PCB acepta 45/90/libre y deshacer de huella sin cambiar redes restantes.
- CONFIRMED: 257 pruebas del exportador/290 motor AC; KiCad 5 ERC / 5 DRC en fixtures. Placa de la UI 81x51 mm, 6 pads y 3 redes, sin incidencias reportadas.
- PENDING: inspección CC firmada, puntos de unión visibles, perfiles de huellas restantes. Autoarmado sigue limitado; 53 referencias tienen una comprobación acotada, no paridad. Zener no verifica regulación ni autoarmado; POT no habilita montaje automático.
- Evidencias: evidencias/referencias-implementacion-20261215/{gate-tercera-estado.txt,ctest-tercera.stdout.log,placa-qa/,medicion-visual/}, evidencias/referencias-visuales-20261215/VERIFICAR-147.html.


## Referencias del laboratorio: cuarta tanda, 15-12-2026

- CONFIRMED: compilación AADC60F283DB0D2F526DCA298F4E1929129BB15C09AF82D95F0BD12E8046826E7, 16/17 grupos dirigidos. El único fallo fue un clic de restauración consumido mientras se movía la vista.
- CONFIRMED: reintento del grupo de 87 pasos con sincronización de prueba, sin modificar producto, SHA 70FC8D674DB74269CE6DB439974DF534DBC2678DBA643902614DB602C49ABAA9. CTEST_EXIT=0, 87/87; al estabilizar el movimiento, un clic restaura V/I, mantiene P y el banco intactos. No se presenta como los 17 grupos al mismo SHA.
- CONFIRMED: 116/116 esquema con junta real y cruce separado, 21/21 contactos incluido vértice visual preservado en JSON, 262/262 pruebas C++ de PCB, 6/6 DRC de placas y 18 geometrías THT cotejadas con bibliotecas instaladas. DRC de cobre no sustituye comprobación de espacio físico de todos los encapsulados.
- EVIDENCE: evidencias/referencias-implementacion-20261215/{gate-cuarta-estado.txt,ctest-cuarta.stdout.log,gate-cuarta-reintento-estado.txt,ctest-cuarta-reintento.stdout.log,placa-qa/,nota-r4-curva-cable.md}.


## Referencias del laboratorio: quinta tanda, 15-12-2026
- CONFIRMED: BUILD_EXIT=0, CTEST_EXIT=0, 17/17 grupos dirigidos en 322,32 s. SHA-256 de lab_3d.exe antes/después B48196445C7CF2214E66537F5B71EE17DF00B3AF09F1B5496C2A79A0FB9F84DA; 259/259 comprobaciones Qt y 114 PNG.
- CONFIRMED: paleta de seis nombres sin recorte, accesible por teclado y sin perder un contacto; ramal desde pin a trazo inequívoco, cruce ambiguo no une redes; inspector separa CC de solución estática t=0; PCB y DRC del caso real 6 pads/3 redes, 0/0/0 incidencias.
- CONFIRMED: se ajustó únicamente el ejercicio local analog_mosfet_bias (R1 de 70 kΩ a 62,4 kΩ, Vg≈3,25 V); no se cambió ni el modelo 2N7000 ni la tolerancia. Reintento aislado de motor y branding: 2/2 con huellas de los tres ejecutables estables. La huella del CLI sí cambió durante la corrida grande: 717DB06A… → CDBDEB8E…; no se atribuye un solo CLI a los 17 grupos.
- PENDING: 56 referencias con evidencia limitada, 34 base parcial, 50 pendientes y 7 ilustrativas; no equivale a paridad completa. El aviso de terminal todavía tapa parte del puente azul sin curva y el autoarmado no es general.
- Evidencia: evidencias/referencias-implementacion-20261215/{quinta-mosfet/VERIFICAR-147.html,gate-quinta-mosfet-estado.txt,ctest-quinta-mosfet.stdout.log,ctest-quinta-mosfet-cli-final.log}.


## Referencias del laboratorio: sexta tanda, 15-12-2026
- CONFIRMED: recorrido asimétrico desde hoja y banco vacíos 17/17 en 32,11 s. X=2,85708163 V, Y=2,14281122 V. R3.A a h20 abre la rama: X=3,33327778 V, Y=0 V, R3/R4=0 mA. Reponerla en h19 restaura nodos/corriente y reimportar preserva X/Y; no se probó recuperar alias tras importar primero la falla. KCL independiente y delta de potencia residual ≤4,68×10⁻⁸ mW.
- CONFIRMED: 17/18 grupos sobre SHA UI 597D2BBAE88FF014D0E5E713CDF4E75C4749F52BCEC37C309D5E1AE280901F80; el grupo restante falló al buscar LED1 en vez de LED2. Reintento de ese grupo 99/99 con SHA UI 6FC68FCFEDDD38095D2C780565AEA98C375B3ED40A9D22AF5728EBF27E4DA80D cambiando sólo la prueba de identificación, no se presenta como corrida única. LED de serie 2,822445 mA; se apaga al invertir y después de daño virtual, se conserva al reabrir y se repara.
- CONFIRMED: puente azul visible en 183/183 píxeles por predominio de color frente a 0/183 sin puente. 18 perfiles exactos de KiCad, estado montaje 1/3→2/3→1/3 sin cambiar la placa exportada y 277/277 exportador; no garantía dimensional industrial. CH2 independiente con rizado y señal conectada es solución calculada t=0; sólo retorno/salida apagada/rizado cero no lo es. No incluye tracking.
- EVIDENCE: evidencias/referencias-implementacion-20261215/{fallo-597d2bba/LEAME.txt,sexta-led/VERIFICAR-147.html,gate-sexta-reintento-estado.txt,gate-sexta-led-estado.txt,placa-qa/}. La galería guía mejoras concretas; no autoarmado ni paridad general.


## Referencias del laboratorio: séptima tanda, 15-12-2026
- CONFIRMED: reintento principal 17/18 grupos dirigidos en 411,28 s; SHA UI 6558B136EC852E248F8F92C711DEF2C3EC25C757A19C135D42C58A192E2AC16E. En los cuatro recorridos verdes: 116/116 esquema, 19/19 vivo, 105/105 taller, 22/22 ramal. El foco pasó tras esperar el cierre de transiciones antes del único clic, sin forzarlo.
- CONFIRMED: Rastreo muestra 2 tiras y 10 contactos unidos por W1; no propaga a través de R1 ni de una curva visual. El riel 21 + 21 se une solo con puente. Inventario/CSV incluye 9 instancias y 45 columnas de este montaje, no todo el catálogo. Verificador independiente rechaza 11 corrupciones. PCB localiza incidencia V1.1→R1.1 junto a R1.2 en (17,54;12,00) mm y conserva placa e historial.
- CONFIRMED: Bode aislado 1/1 en 55,12 s, 39/39 comprobaciones, SHA UI 6EDEC50B…EECC6. La prueba distingue voltaje analógico (≈1,905 Vpp) del ADC y no cuenta fragmentos de un cruce como ciclos. Altura 1,90→3,81 div y período 5→2 div al cambiar ejes. 18 PNG del panel y 3 señales directas. Pruebas separadas: no son 18/18 con un único SHA ni verificación física o firmware.
- PENDING: 48 referencias con alcance demostrado en los cuatro informes principales y 14 en el reintento Bode; L05 requiere ambas familias en el mismo binario. No equivalencia general, ni publicación, ramas, worktrees o checkout adicional.
- EVIDENCE: evidencias/referencias-implementacion-20261215/{indice-septima-6558b136.html,septima-periodo/VERIFICAR-147.html,gate-septima-foco-gds-estado.txt,gate-septima-periodo-estado.txt,placa-qa/}.


## Referencias del laboratorio: octava tanda, 15-12-2026
- CONFIRMED: BUILD_EXIT=0 y CTEST_EXIT=0, 19/19 grupos en 420,62 s. SHA UI antes y después 945BAC8A1B817BFBA4F18E150FCC5E06251538CA6E72CF4D62FEEEFCE1957B2D. 317 comprobaciones Qt (116 esquema, 21 vivo, 113 taller, 25 ramal, 42 Bode), 149 capturas. 66 referencias acotadas, 26 bases, 48 brechas, 7 ilustrativas.
- CONFIRMED: Ctrl+L en esquema localiza conexiones por alias y contacto, sin mutación. Esquema vivo → h19 saltó a la conexión real; rechaza patilla al aire o puente pendiente sin condicionar interfaz incorrectamente. LED de catálogo muestra siguiente color y orientación A/B, no cambia LEDs puestos.
- CONFIRMED: Previa de actualización de PCB muestra pérdidas; cancelar conserva placa, validar comprueba revisión, aplicar registra un solo Undo. KiCad 10.0.3 en placa de referencia: 0/0/0. Inventario conserva nominal 2,2 kΩ, efectivo 2215,4 Ω, tolerancia y etiqueta literal; lector independiente del CSV rechaza 19 mutaciones.
- CONFIRMED: intervalo de adquisición virtual CH1 0,0317 a 0,2817 ms; 47 muestras, promedio 0,491478 V, RMS total 0,599680 V, RMS AC 0,343606 V. Texto con coma decimal introducido mediante teclas y Escape real. Tensión virtual, no corriente, DMM, firmware, ni arrastre sobre gráfico de osciloscopio.
- MANTENER MATIZ: el CLI cambió durante la corrida de 6C695151… a 8C609762…. Repetición aislada de branding/exportaciones 1/1 con CLI y UI estables. No se atribuye un único CLI a los 19 grupos.
- EVIDENCE: evidencias/referencias-implementacion-20261215/{octava-reintento/VERIFICAR-147.html,gate-octava-reintento-estado.txt,ctest-octava-reintento.stdout.log,ctest-octava-cli-final.log}.

## Reanudación secuencial de Plan Drive 1 · 2026-12-15

- CONFIRMED: `python -B tests/test_arduino_real_hex.py --manifest-only` terminó con código 0: 1 022 lotes sintéticos y 17 negativos del diagnóstico. En el caso CLI simulado 3/4, modo por defecto retorna 0 y modo estricto 1. No implica recompilar ni ejecutar los cuatro originales.
- CONFIRMED: `qmllint` terminó con código 0 en `Main.qml`. El enlace de área 07 produjo el texto esperado con biblioteca ausente, área desconocida, y 0, 1 y 12 archivos; no es una prueba de GUI.
- CONFIRMED, configuración previa al nuevo build: el auditor de integración registró 0 incidencias y 98 objetivos configurados, y sus 7 comprobaciones unitarias pasaron. Cantidad configurada no equivale a resultados.
- CONFIRMED, corte histórico: [corrida 113508](evidencias/expansion_tec/plan_integral/ctest-integrado-20261214-113508/ctest-console.txt) aprobó las 72 seleccionadas en 1 146,82 s. Su [registro de revisión](evidencias/expansion_tec/plan_integral/ctest-integrado-20261214-113508/verificacion.json) excluyó paridad firmware GDS e ingreso global de Windows y no detectó cambios desde esa compilación. No es el binario más reciente.


## Cierre Pilares A, B y C · Verificación sobre binarios finales (`082EE9ED…`) · 2026-12-15

### Identidad criptográfica de los binarios ensayados y empaquetados (7/7 coincidencia exacta `build/`/`data/` ↔ `dist/Emulador-Electronica-portable/`)
| Artefacto | Bytes | SHA-256 | Coincide portable |
| --- | ---: | --- | --- |
| `build/lab_3d.exe` | 9 050 624 | `082EE9ED49F615EC7EAFA828F9BB36E327CB5ECC70D0ACE4FC33624DD4489FC9` | `CONFIRMED` |
| `build/lab_gui.exe` | 2 300 416 | `AB5C740A9A9DFC543744140BA4E843E1926D77370FA3B4CE378B468694DAF45A` | `CONFIRMED` |
| `build/lab_cli.exe` | 4 465 152 | `D7B441B16718138DEE3829C4D81D63B28B5EA475CF24B520DDC1FF5E8728C4EE` | `CONFIRMED` |
| `build/gds_bridge_daemon.exe` | 213 504 | `BB0FFC14BCF1835F83EE87B6FF79D5A6684128580A38B8E70B7CAACEA6E2E0C9` | `CONFIRMED` |
| `build/gds_vm/qemu-system-arm.exe` | 25 522 308 | `697079FEDDCF9E7A4E563C3D914A8E2809264BC96F2BBDA57751B21A3161CE6B` | `CONFIRMED` |
| `data/gds1202b/firmware/GDS-1000B-v1.32-oficial.zip` | 24 690 040 | `ED6F2E4ABFD5746283B67EA350122FDDFE54E60A075392990189253C9BFB97E2` | `CONFIRMED` |
| `data/firmware/nanovna_h4/NanoVNA.H4.v1.2.46.bin` | 90 076 | `01E5F051CC606D62D56165DB7D65547B0CA5393F7086E28D7A65C4202266FBF2` | `CONFIRMED` |

### Resultados exactos sobre la compilación final (`cmd /c build.bat` exit `0`, `98` objetivos CTest, `INTEGRATION_OK: 0 incidencias`)
- **Bloque de 24 compuertas CTest core + Pilares A/B/C (`24/24 PASS`, tras corrección `pause/resume` en `nanovna_firmware_tests`):**
  - `#1 engine_tests` PASS (`8,24 s`)
  - `#10 kicad_exporter_tests` PASS (`1,01 s`, `290/290`)
  - `#16 importers_ms14_pdsprj_tests` PASS (`2,25 s`, `33/33`)
  - `#25 ne555_lm3914_live_transistor_tests` PASS (`13,82 s`)
  - `#29 firmware_host_profile_tests` PASS (`0,48 s`, `17/17`)
  - `#30 js_oracle_tests` PASS (`0,37 s`) + `node prototipo-web/tests/engine.test.js` PASS (`66 ok, 0 fallos`)
  - `#51 catalog_reference_observations_tests` PASS (`0,50 s`, `31/31` partes, `403/403` observaciones)
  - `#58 firmware_bridge_tests` PASS (`4,40 s`)
  - `#60 nanovna_firmware_tests` PASS (`17,60 s`, `boot_ms=1021, v1.2.46, lcd_non_black=12828, max_err<=0.00053`)
  - `#62 lab3d_input_routing_tests` PASS (`0,48 s`)
  - `#74 lab3d_arbitrary_fault_repair_tests` PASS (`0,65 s`, `24/24`)
  - `#78 lab3d_schematic_drawing_qml` PASS (`12,36 s`, `29/29`)
  - `#81 tec_v3_interoperability` PASS (`62,77 s`, `476` pruebas Python)
  - `#82 native_external_adapters_tests` PASS (`26,07 s`, `4/4` nativo Windows x64 sin WSL2)
  - `#83 devsim_finfet_quantum_tests` PASS (`1,77 s`, `4/4`, `dVth=+56,34 mV`, centroide `+1,453 nm`)
  - `#84 no_tec_branding_tests` PASS (`0,48 s`, `0` violaciones)
  - `#85 ms14_pdsprj_writer_tests` PASS (`0,02 s`, `16/16`)
  - `#86 stl_repair_tests` PASS (`0,38 s`, `14/14`, `34 -> 0` aristas no-manifold en `laptop-case.stl`)
  - `#87 pcb_multilayer_impedance_tests` PASS (`2,59 s`, `21/21`, `4/4` `kicad-cli pcb drc --severity-all` = `0`)
  - `#88 plc_modbus_tcp_tests` PASS (`0,02 s`, `29/29`)
  - `#89 fpga_synthesis_tests` PASS (`1,63 s`, `20/20`, `Yosys/nextpnr-ice40/icepack` bitstreams `104 090 B`)
  - `#90 fem_curved_p2_tests` PASS (`0,04 s`, `13/13`, `0,00673 %` vs `1,9413 %` P1)
  - `#91 bench_arbitrary_fault_physics_tests` PASS (`0,12 s`, `13/13`)
  - `#94 source_integration_gate` PASS (`6,45 s`, `0` incidencias)
- **Validación de catálogo v4 (`tools/validate_catalog_v4.py --spec --cli build/lab_cli.exe`):** `CONFIRMED` (`entries=49 materials=47 labs=19 courses=32 faults=14 fails=0`, `41 SIMULATED_VERIFIED`, `8 PARAMETRIC_MODEL`, `626/637` banderas declaradas).
- **Interacción UI Qt 3D (`#63 lab3d_ui_qt_events` + `--uno-only`):**
  - En corrida completa `lab3d_ui_qt_events` (`build/test-results/ui-qt/ui_test_report.json`): `165/169 PASS`, incluyendo `r8_banana_posts_divider_meter_rewire` **PASS** (`V open=5, GDM=4.7619, lifted=5, restored=4.7619`, captura `build/test-results/ui-qt/r8_posts_wired.png`); `4` fallos (`uno_p2_catalog_selector`, `uno_p2_motor_package`, `uno_p2_four_servo_hubs`, `uno_p2_motor_framing`) debidos al cierre del popup `unoSketchBox` al perder foco la ventana durante la corrida larga de 6 min.
  - En corrida dedicada `--uno-only` (`build/test-results/ui-qt-uno/ui_test_report.json`) sobre exactamente el mismo binario `082EE9ED…`: **`12/12 PASS (0 fails, 27 s)`**, aprobando las 4 verificaciones `uno_p2_*` (no se reporta como corrida monolítica única de 169/169).
- **Paridad firmware GDS-1202B (`#59 gds_parity_tests`, `build/test-results/gds-parity/parity_report.{json,md}`):**
  - `16/17 PASS`, `1 FAIL` (`B_panel/live_firmware_os_sendinput: La ventana del ensayo perdió el foco: hwnd=855218` — escritorio interactivo compartido de Windows). Aprobadas `16/16` verificaciones sin foco exclusivo, incluyendo `win32-shm`, `142/142` `*LRN?`, `439/439` aristas, `ch2_real_visibility_lcdc_0x84` y `207/207` pares numéricos comparables dentro de tolerancia (`0` fuera de tolerancia, `1` `one_sided` documentado por defecto del firmware V1.32 en `PHASE`, `8` `unavailable_both`). Nota: la misma `qemu-system-arm.exe` (`697079FE…`) + `gds_bridge_daemon.exe` (`BB0FFC14…`) aprobó `17/17 PASS` en corrida previa sin interferencia de foco.
- **Cobertura del resto de la suite de 98 pruebas (`#1..#98`):** en la barrida monolítica previa a los dos parches finales de 3 líneas (`SchematicEditor.qml` y `main.cpp:2584`), `94/98` pasaron en una sola pasada y las dos pruebas que habían fallado (`#78` y `#63/r8_banana`) ya fueron corregidas y verificadas en la compilación actual. Quedan en `FAILED` únicamente las pruebas dependientes de foco exclusivo Win32 (`#59 B3` y `#61 lab3d_external_os_input_tests`, cubierto funcionalmente por `#62 lab3d_input_routing_tests` PASS) mientras el escritorio esté en uso activo.
- **Empaquetado portable (`python tools/package_release.py --verify`):** `CONFIRMED` (`PORTABLE_CATALOG_OK: 4 SHA256; MCP headless: 14 fichas EL2110`, `PORTABLE_VERIFY_OK: clean_dir=D:\Temp\el2110_portable_verify_hcsqk7u8\portable cli=12711B gui_png=238407B 3d_png=3384134B gds_vm_idn=GW,GDS-1202B,EMU000001,V1.32`, `PACKAGE_OK: files=1619 bytes=258150848 ngspice_dll=True gds_vm=True`, y arranque `NanoVNA-H4 v1.2.46` verificado en `dist/Emulador-Electronica-portable/`: `vm_ready=True, boot_ms=1376`).
- CONFIRMED, registro de ejecución de [Drive 1, corte 233246](evidencias/expansion_tec/plan_integral/drive1-integrado-20261215-233246/ctest-console.txt): compilación Release RC0 y 19/19 objetivos en 84,37 s. Control aislado 108/108 (9/9 SLX, sin ejecutar scripts MATLAB), HDL sintético independiente RC0 y manifiesto Arduino RC0.
- PENDING, identidad de la revisión: [verificacion.json](evidencias/expansion_tec/plan_integral/drive1-integrado-20261215-233246/verificacion.json) registró cambios de huella en dos archivos de interfaz/descripción durante la prueba, aunque los binarios no cambiaron. No se acredita el estado actual con esta corrida; se conservan los cambios concurrentes y se repite en una revisión estable.
- CONFIRMED, lógica de navegación aislada: 12/12 casos sobre el despacho QML de tipos reales de banco, misma acción para clic, teclado y accesibilidad. Lint QML RC0. Falta ejecutar el producto con la revisión final.

### Re-empaquetado final tras limpieza de 2 cadenas `"TEC"` concurrentes y enlace conjunto (`8A5E0AF1…`) · 2026-12-15
- Limpiadas `"DSB-SC · TEC · 75 Hz"` (`src/lab_3d/qml/TecAnalysisPanel.qml:1175`) y `"ejercicio TEC"` (`tools/lab_mcp_server.py:703`).
- `CONFIRMED` sobre el árbol/binario conjunto final (`lab_3d.exe` `8A5E0AF17497D5966B25BBE49DE5067EB22FF26793B966AFE3FF4245959872FD`, `lab_gui.exe` `5333DCC6C457E24CB0880B61C5E49729520C54E32B42421B28F1DE9A6ACA8462`, `lab_cli.exe` `6319E27B2C63A967268C40BC7C6D827DB16BE9554D2C6ED201A2CA487F0C7DC9`):
  - `no_tec_branding_tests` PASS (`0` infracciones), `source_integration_gate` PASS (`0` incidencias, `98` CTest), `lab3d_schematic_drawing_qml` PASS (`12,28 s`), `lab3d_arbitrary_fault_repair_tests` PASS (`0,74 s`), `lab3d_input_routing_tests` PASS (`0,37 s`), `nanovna_firmware_tests` PASS (`21,58 s`), `firmware_host_profile_tests` PASS (`0,13 s`), `catalog_reference_observations_tests` PASS (`0,45 s`).
  - `python tools/package_release.py --verify`: `PORTABLE_VERIFY_OK` (`clean_dir=D:\Temp\el2110_portable_verify_u5vliqd4\portable cli=12711B gui_png=238407B 3d_png=3384078B gds_vm_idn=GW,GDS-1202B,EMU000001,V1.32`), `PACKAGE_OK: files=1619 bytes=258301377 ngspice_dll=True gds_vm=True`, **`7/7` coincidencia SHA-256 exacta** `build/`/`data/` ↔ `dist/Emulador-Electronica-portable/`.
- Nota de trazabilidad: `lab3d_ui_qt_events` (`165/169` + `12/12` `--uno-only`) y `gds_parity_tests` (`16/17`) corresponden al binario previo `082EE9ED…` (mismo `gds_bridge_daemon.exe` `BB0FFC14…` y `qemu-system-arm.exe` `697079FE…`).
- CONFIRMED, corte [233911](evidencias/expansion_tec/plan_integral/drive1-integrado-20261215-233911/ctest-console.txt): Release RC0 y 20/20 pruebas seleccionadas, incluido arranque 3D, en 93,53 s. [Verificación posterior](evidencias/expansion_tec/plan_integral/drive1-integrado-20261215-233911/verificacion-posterior.json): 434 fuentes y binarios cotejados sin cambios. Las tres pruebas adicionales no se repitieron en este corte por actividad ajena posterior a CTest. Los planes no se declaran cerrados.

## Segunda tanda: 23 documentos del plan · 2026-12-15

- **Cotejo:** [inventario y matriz de hallazgos](docs/PLAN_INTEGRAL_CIERRE_TEC.md#alcance-documental-de-la-segunda-tanda--2026-12-15), 23 documentos y 8 889 líneas en la instantánea de entrada. No se declara cerrada la lista completa.
- **Pruebas acotadas previas a integración:** lint de la interfaz Qt sin errores; seis casos de selección de curso verificados por separado. Las comprobaciones de SymPy extraído, huellas PDS y validador de catálogo no sustituyen las pruebas del binario ni el cotejo físico.
- **Intentos con error preservados:** [235039](evidencias/expansion_tec/plan_integral/docs23-integrado-20261215-235039/compilacion.json) falló al compilar puente 3D y detectó deriva de fuentes. [235458](evidencias/expansion_tec/plan_integral/docs23-integrado-20261215-235458/compilacion.json) falló en el adaptador PLC y el agregado STEP. [235616](evidencias/expansion_tec/plan_integral/docs23-integrado-20261215-235616/compilacion.json) falló en los campos de dieléctrico del panel PCB. En esos tres intentos no se lanzó la suite integrada.
- **Intentos posteriores:** [235903](evidencias/expansion_tec/plan_integral/docs23-integrado-20261215-235903/compilacion.json) necesitó agregar la cabecera de escritura STL; [000033](evidencias/expansion_tec/plan_integral/docs23-integrado-20261216-000033/compilacion.json) detectó una herramienta MS14 sin invocación documentada. Se registró y probó su modo de solo verificación, sin sobrescribir el informe.
- **Corte [000119](evidencias/expansion_tec/plan_integral/docs23-integrado-20261216-000119/ctest-console.txt):** Release RC0, puerta de integración sin incidencias y 22/25 objetivos. Dos objetivos repiten la diferencia de punto de operación IRF540 frente a ngspice. La suite V3 tiene dos errores de enlace de entorno Windows (SimAVR/Verilator), no dos fallos MS14/PDS. Se observaron 15 rutas cambiadas durante la suite y ningún binario cambiado ([huellas](evidencias/expansion_tec/plan_integral/docs23-integrado-20261216-000119/verificacion.json)); no certifica la revisión posterior. Pasaron los controles adicionales de MATLAB declarativo sintético 22/22, Control 108/108, Icarus sintético y manifiesto Arduino. No se ejecutó firmware de referencia ni entrada global.

- **Corrección dirigida del corte [001047](evidencias/expansion_tec/plan_integral/docs23-integrado-20261216-001047/ctest-electrico-console.txt):** se fijó TNOM de semiconductores en 26,85 °C, coherente con la temperatura del modelo nativo, sin relajar tolerancias. Motor, fases 3–5, AC y los dos cotejos ngspice pasaron 5/5 en 27,81 s, con [entradas y binarios verificados](evidencias/expansion_tec/plan_integral/docs23-integrado-20261216-001047/verificacion-electrica.json). No equivale a certificar el catálogo: su registro externo 4017 cambió durante el build.
- **Adaptadores:** se conservaron el compilador instalado y sus rutas; se añadió un helper para pasar al enlazador una ruta ASCII equivalente. Pasaron 3/3 pruebas dirigidas de los dos adaptadores Windows y el helper. Esa evidencia no sustituye repetir la suite V3.

### Corte integrado estable 001642 · 15 de diciembre, hora de Costa Rica

- Release RC0 y [27/27 objetivos seleccionados](evidencias/expansion_tec/plan_integral/docs23-integrado-20261216-001642/ctest-console.txt) en 178,18 s, entre 100 registrados. V3 completa en 69,96 s, cotas AC/ngspice, pruebas KiCad/MS14/PDS, índice, arranque 3D y puerta de integración sin incidencias. El ejecutable 3D es `0066CA50F10E5379F…`, Qt 2D es `E1F21586EA819694F…` y CLI `D3D21B1BF86E3C65E…`.
- [Huellas](evidencias/expansion_tec/plan_integral/docs23-integrado-20261216-001642/verificacion.json): 492 entradas en el conjunto observado, sin deriva antes/después de compilar o probar; sin deriva en los binarios inventariados. Control: 108/108, 9/9 SLX sin ejecutar archivos MATLAB, SymPy sintético 22/22, Icarus sintético RC0 y manifiesto Arduino RC0.
- La selección no acredita todos los objetivos registrados, rendimiento en gráfica integrada, paridad física, firmware de referencia o cumplimiento completo de cada plan.

### Corte estable 003106 · 15 de diciembre, hora de Costa Rica

- Release RC0 y [30/30 objetivos seleccionados de 101 registrados](evidencias/expansion_tec/plan_integral/docs23-deltas-20261216-003106/ctest-console.txt) en 180,82 s. [Huella estable](evidencias/expansion_tec/plan_integral/docs23-deltas-20261216-003106/verificacion.json) de 495 entradas y los binarios registrados; `lab_3d.exe` `59A72B9A17117E90…`, GUI `C9DB8B53593334F5…`, CLI `51A09FF3B9DF1DBC…`.
- [Registro CTest](evidencias/expansion_tec/plan_integral/docs23-deltas-20261216-003106/LastTest.log) SHA-256 `1E563040430932ABE0B066AC19CDA371E24A4286542C46C2537ECF377F19C5F8`: 409 checks AC/VTC, 103 importadores MS14/PDS, 1005 digital/RISC-V y 477 pruebas de V3 (tres omitidas internas). Pasaron CLI y MCP headless Smith/onda plana, MCP vivo C2D, cotejo SciPy de los nueve SLX y salida Scope/Clock de los cinco p_12_*. El circuito VTC completo con GPE/GDM sigue pendiente.
- [Prueba Qt del selector Archivos](evidencias/expansion_tec/plan_integral/docs23-deltas-20261216-003106/ui-curriculum.json) coincide con el ejecutable: curso sin práctica, selección independiente, vuelta a Todos y área sin archivos, con fixture temporal y señal de ComboBox; no entrada global.
- Adicionales: Control 108/108 (9 SLX), SymPy sintético 22/22, Icarus sintético y política de manifiesto Arduino RC0. No se ejecutó firmware de referencia ni se certificó el paquete de estas huellas en laptop.

### Corte estable 004046 · 15 de diciembre, Costa Rica

- Release RC0; [15/15 objetivos dirigidos de 102 registrados](evidencias/expansion_tec/plan_integral/docs23-pendientes-20261216-004046/ctest-console.txt) en 200,27 s; [huellas](evidencias/expansion_tec/plan_integral/docs23-pendientes-20261216-004046/verificacion.json) de 495 entradas y binarios sin deriva. 3D `D48E39212364A36E…`.
- Índice: EL-2114 Corriente Alterna, 21 archivos; EL-4201 Potencia, 35, y no devuelve CA por el rótulo histórico. Currículo 269/269; motor AC 409/409 y JS aprobados. No se renombraron PDF ni archivos fuente.
- CMOS: [prueba MCP en vivo](evidencias/expansion_tec/plan_integral/docs23-pendientes-20261216-004046/vtc-mcp.json), carga sin barrido y evaluación explícita 8/8 con 41 pares GPE CH2/GDM, MNA, 1,53 s de adquisición. NML 2,0595 V y NMH 1,5919 V. El estado de fuente, multímetro, cables y componentes coincide antes/después. Es un ensayo de banco simulado, no metrología física.
- Encaje: [65/65 casos nativos](evidencias/expansion_tec/plan_integral/docs23-pendientes-20261216-004046/ui-fit.json). Kelvin 2T, 4T y c/d por separado; holgura de fundas ≥0,332 mm en el [montaje virtual 4T](evidencias/expansion_tec/plan_integral/docs23-pendientes-20261216-004046/shunt-kelvin-4t.png), 0,110 Ω fuerza vs. 0,100 Ω sensado, 0,105 Ω sensado parcial. Retirar la punta desconecta; invertirla invierte signo. La punta del instrumento todavía no apunta directamente al tallo c/d: aquí se probó el contacto por orificio de red.
- [Qt servo](evidencias/expansion_tec/plan_integral/docs23-pendientes-20261216-004046/arduino-servo-pin-qt.txt): giro del nodo real D9/D3 a 0°/90°, sin comparar píxeles ni ejecutar firmware. Control MCP vivo rechaza coeficientes inválidos sin reemplazarlos por la demo. V3 incluyó fixture Proteus 2×4013: permutar relojes intercambia flancos 3/6 ↔ 4/7 µs; CLK/SET abiertos bloquean sin inferir enlaces. No demuestra VSM ni reescritura Proteus.

### Corte 005219: montajes y retornos

- Release RC0, [15/17 objetivos dirigidos](evidencias/expansion_tec/plan_integral/docs23-controles-20261216-005219/ctest-console.txt), [495 entradas y binarios sin deriva](evidencias/expansion_tec/plan_integral/docs23-controles-20261216-005219/verificacion.json). Dos pruebas fallaron por un solo montaje: Rload y Lload compartían H:3:12; el verificador de factor de potencia detectó correctamente la colisión física pese a que ambos pines estaban en la misma red. No se relajan tolerancias. El siguiente corte mueve Lload a H:0:12.
- [Encaje nativo 69/69](evidencias/expansion_tec/plan_integral/docs23-controles-20261216-005219/ui-fit.json), incluida [captura real del emulador](evidencias/expansion_tec/plan_integral/docs23-controles-20261216-005219/shunt-kelvin-dmm-contact.png). Multímetro directo C/D validado en 4T, C/D solo y rechazo en 2T. Rechaza funda, cuerpo y agujero ocupado; mover o levantar libera la punta sin reconexión fantasma. No se atribuye lo mismo al osciloscopio, la pinza o la persistencia.
- Pasaron la interfaz offscreen G(s), los pulsos AVR sintéticos sin HEX, V3 y el caso de ida y vuelta neutral de Proteus, y la BOM documental (12/12 huellas, 16/16 pruebas aisladas, 4 × 1N4004 preservados). No acredita escritura PDS/VSM ni paridad física.

### Corte estable 005754 · 15 de diciembre, Costa Rica

- Release RC0, [17/17 objetivos seleccionados de 102](evidencias/expansion_tec/plan_integral/docs23-encaje-fp-20261216-005754/ctest-console.txt) en 290,70 s. [495 entradas y binarios estables](evidencias/expansion_tec/plan_integral/docs23-encaje-fp-20261216-005754/verificacion.json), 3D `09238DC6D321CC82…`. V3: 481 pruebas, tres omitidas internamente en esta ejecución.
- Rload/Lload ocupan contactos distintos de la misma tira y red; volvió a pasar currículo y AC sin abrir tolerancias. [Factor de potencia MCP vivo](evidencias/expansion_tec/plan_integral/docs23-encaje-fp-20261216-005754/pf-mcp.json): 10/10, del 0,929528 al 0,995043 simulado, Q fundamental +15,728 mvar a −0,202 mvar, dos períodos del ADC en cada evaluación, GDS CH2 y corriente por caída en shunt. El banco de usuario no cambia, la medición es explícita y tomó 12,79 ms en MNA. La prueba nativa también pasó con ngspice-47.
- [Encaje 69/69](evidencias/expansion_tec/plan_integral/docs23-encaje-fp-20261216-005754/ui-fit.json), incluida punta DMM en metal C/D, parte de 4T, C solo, D solo y rechazo 2T. La comprobación bloquea funda/cuerpo/agujero ocupado y desconecta por mover o levantar. Al pasar 1A de la fixture se conserva el aviso térmico del limitador del banco de prueba; no certifica un montaje físico.
- G(s) QML personalizada pasó con puente simulado; la conexión Qt real quedó por verificar. AVR aislado: un GPIO transitorio no crea falso servo; se requiere la cadencia repetida y se conserva el rol L298N. Proteus: 74LS08 sintético editado y vuelto a leer en JSON neutral, archivo PDS invariable; no reescritura PDS ni VSM. No se inició Drive 2 ni se ejecutó firmware original.

## Cierre final Ronda 2 — Pilares A, B y C sobre binario unificado (`09238DC6…`) · 2026-12-15

### Identidad criptográfica final (`8/8` coincidencia exacta `build/`/`data/`/`D:\gds1000b-vm\bin` ↔ `dist/Emulador-Electronica-portable/`)
| Artefacto | Bytes | SHA-256 | Coincide portable |
| --- | ---: | --- | --- |
| `build/lab_3d.exe` | 9 380 352 | `09238DC6D321CC82942896409E3AB80D4ED888D5487F1823F5D8AC7A37F0F8F6` | `CONFIRMED` |
| `build/lab_cli.exe` | 4 676 096 | `78620EE85B7DD7B1634094E011361126BF08212C4EC48E8ACBD9E6D450947363` | `CONFIRMED` |
| `build/lab_gui.exe` | 2 355 712 | `9E93EC1875F23DA3457A3C4A54F766195710BDA42EBE2859FB62030B702362F6` | `CONFIRMED` |
| `build/gds_bridge_daemon.exe` | 213 504 | `BB0FFC14BCF1835F83EE87B6FF79D5A6684128580A38B8E70B7CAACEA6E2E0C9` | `CONFIRMED` |
| `D:\gds1000b-vm\bin\qemu-system-arm.exe` | 25 522 308 | `697079FEDDCF9E7A4E563C3D914A8E2809264BC96F2BBDA57751B21A3161CE6B` | `CONFIRMED` |
| `data/gds1202b/firmware/GDS-1000B-v1.32-oficial.zip` | 24 690 040 | `ED6F2E4ABFD5746283B67EA350122FDDFE54E60A075392990189253C9BFB97E2` | `CONFIRMED` |
| `data/firmware/nanovna_h4/NanoVNA.H4.v1.2.46.bin` | 90 076 | `01E5F051CC606D62D56165DB7D65547B0CA5393F7086E28D7A65C4202266FBF2` | `CONFIRMED` |
| `data/catalog/master_catalog_v4.json` | 124 257 | `0E46E95CA160476A407C9CC34A698D907CAD63D44E436CDFC7FD0C739F3B3234` | `CONFIRMED` |

### Compuertas verificadas directamente sobre la revisión final (`09238DC6…` / `78620EE8…`)
- **Bloque core + Ronda 2 (`20/20 PASS`, `67,00 s`):** `engine_tests`, `ne555_lm3914_live_transistor_tests`, `firmware_host_profile_tests`, `js_oracle_tests` (`66 ok, 0 fallos`), `mcp_server_tests` (`87` herramientas headless), `catalog_v4_schema_validate` (`fails=0`), `catalog_reference_observations_tests` (`37/37` partes), `firmware_bridge_tests`, `nanovna_firmware_tests` (`boot_ms=1168`, `max_err<=0,00053`), `no_tec_branding_tests` (`0` violaciones), `ms14_pdsprj_writer_tests` (`17/17`), `stl_repair_tests` (`15/15`, incl. `.smb/.smbh` → `evidencias/interop/tapa_de_teclado_smb.step`), `pcb_multilayer_impedance_tests` (`22/22`, incl. `evidencias/pcb/board_6l.kicad_pcb`), `plc_modbus_tcp_tests` (`29/29`), `plc_opcua_tcp_tests` (`22/22`), `fpga_synthesis_tests` (`22/22`, paridad post-síntesis JSON Yosys vs RTL), `fem_curved_p2_tests` (`13/13`), `bench_arbitrary_fault_physics_tests` (`13/13`), `source_integration_gate` (`INTEGRATION_OK: 0 incidencias; 102 pruebas CTest; Qt=sí`), `ninja_header_deps_tests` (`10/10`, `0` objetos con `#deps 0`).
- **Bloque vivo `lab_3d.exe` (`4/4 PASS`, `43,93 s`):**
  - `#57 mcp_live_bridge_tests` PASS (`28,76 s`, `145` herramientas vivas, `58/58` controles 3D, paridad live=headless).
  - `#75 lab3d_arbitrary_fault_repair_tests` PASS (`0,60 s`, `24/24`).
  - `#76 lab3d_nanovna_live_tests` PASS (`4,42 s`, `21/21`, `lcd_non_black=12828`, `bench_dut=rc_series 10000.00 100000.00`).
  - `#80 lab3d_schematic_drawing_qml` PASS (`10,14 s`, incl. `PcbEditor.qml` `2L/4L/6L/8L`).
- **Paridad firmware real GW Instek GDS-1202B (`#59 gds_parity_tests`):** **`17/17 PASS`** (`131,64 s`, `PARITY_TOTALS: passed=17 failed=0`, incluyendo `B_panel/live_firmware_os_sendinput`, `B_panel/ch2_real_visibility_lcdc_0x84`, `439/439` aristas, `142/142` `*LRN?`, `207/207` pares numéricos comparables dentro de tolerancia, `1` `one_sided` documentado, `8` `unavailable_both`).
- **Validadores y CLI independientes:**
  - `python tools/catalog/reference_observer.py --cli build/lab_cli.exe --out evidencias/catalog_reference/batch1_observations.json`: `REFERENCE_OBSERVER: parts=37 within_tolerance=37 failed_checks=0 observations=474` (`RC=0`).
  - `python tools/validate_catalog_v4.py --spec --cli build/lab_cli.exe`: `CATALOG_V4_VALIDATE: entries=49 materials=47 labs=19 courses=32 faults=14 fails=0` (`47 SIMULATED_VERIFIED`, `2 PARAMETRIC_MODEL`, `626/637` banderas declaradas, `Extended catalog: {'generic_verified': 445, 'partial': 17, 'reference_verified': 1}`, `0` filas `specified`).
  - `python tools/tec_v3/lab_exchange.py plan --require-complete`: salida `1` (`complete_reference_parity=false`, esperado hasta cubrir las `1 595` referencias restantes de `1 632`).
  - `python tools/tec_v3/ms14_unsupported_inventory.py --verify-existing`: `MS14_INVENTORY_OK: files=39 mapped=2770 unsupported=52 classification={'incomplete_origin_draft': 52}` (`RC=0`).
  - `build/lab_cli.exe --plc-opcua-loopback`: `{"ok":true,"protocol":"opcua_tcp","port":60090,"motor":true,"outScaled":85}` (`RC=0`); `build/lab_cli.exe --plc-modbus-loopback`: `{"ok":true,"protocol":"modbus_tcp","port":60092,"motorCoil":true,"outScaledReg":2500}` (`RC=0`).
  - `kicad-cli.exe pcb drc --severity-all --exit-code-violations --output evidencias\pcb\board_6l_drc.rpt evidencias\pcb\board_6l.kicad_pcb`: `0 violaciones, 0 objetos no conectados` (`RC=0`).
  - Suites complementarias ejecutadas en la misma ronda sobre la versión previa inmediata sin regresión: `tec_v3_interoperability` (`477` pruebas OK), `native_external_adapters_tests` (`5/5` OK), `devsim_finfet_quantum_tests` (`4/4` OK), `catalog_v4_all_cli_filters` (`831/831`), `kicad_cli_verify` (`290/290`, `5/5` SCH, `6/6` PCB), `lab3d_ui_qt_events` PASS, `lab3d_package` PASS, `lab3d_fitted_terminals` PASS, `lab3d_multiarch_bom_qml` PASS, `lab3d_empty_startup` PASS, `reference_traceability` PASS, `source_integration_checks_tests` PASS.
- **Empaquetado y prueba portable (`python tools/package_release.py --verify`):** `PORTABLE_CATALOG_OK: 4 SHA256; MCP headless: 14 fichas EL2110`, `PORTABLE_VERIFY_OK: clean_dir=D:\Temp\el2110_portable_verify_ddd4s1dx\portable cli=12711B gui_png=238407B 3d_png=3384079B gds_vm_idn=GW,GDS-1202B,EMU000001,V1.32`, `PACKAGE_OK: files=1627 bytes=258806970 ngspice_dll=True gds_vm=True` (`246,82 MiB`), más `dist\Emulador-Electronica-portable\lab_3d.exe --vna-firmware-self-test` **PASS (`21/21`, `RC=0`)**.

### Corte 010850: contactos y filtro

- Release RC0, [20/21 de 103 objetivos](evidencias/expansion_tec/plan_integral/docs23-filtros-20261216-010850/ctest-console.txt) en 313,97 s, [507 entradas y binarios sin deriva](evidencias/expansion_tec/plan_integral/docs23-filtros-20261216-010850/verificacion.json), 3D `7D08B329B10B8C76…`. El negativo curricular Chebyshev detectó evaluación con `dc.ok=false`. Los casos normales y el cotejo AC sí pasaron, pero el criterio inválido impide marcar cerrado el corte.
- [Qt Control/Bode 56/56](evidencias/expansion_tec/plan_integral/docs23-filtros-20261216-010850/bode.json), 321 muestras de escalón de 3/(2s+7), error máximo 1,23×10⁻⁸ y 200 puntos de Bode; entrada inválida no dibuja otra curva. La prueba usa teclado y señales dentro de Qt.
- [P2 15/15](evidencias/expansion_tec/plan_integral/docs23-filtros-20261216-010850/ui-arduino-p2.json), cuatro servos, 16 posiciones, D10 con 1 kΩ 4,87805 V / 4,87805 mA y 0/0 al bajar, entrada ausente y retirada de carga. Perfil conductual sin HEX de terceros, diferente de L298N.
- [Encaje 75/75](evidencias/expansion_tec/plan_integral/docs23-filtros-20261216-010850/ui-fit.json): seis casos GDS Kelvin 1×/10×, misma punta en metal, retorno independiente, escala de pantalla separada de la carga, levantar/mover desconecta y bloquea clip/BNC. No se valida persistencia de pose ni Hantek directo.
- Gray importado desde DSN sintético: 16+16 vectores con bus original/invertido, 12 cambian, etiqueta sin cable no sustituye red. V3 483 pruebas (tres omitidas internas). Observador KiCad exige terminal por pad y no acredita los dos manifiestos que discrepan de la fuente: ninguna permutación se hace pasar por paridad física.

### Corte dirigido 011642 · 15 dic., Costa Rica

- Release RC0, [7/7 pruebas eléctricas y de integración](evidencias/expansion_tec/plan_integral/docs23-filtros-dc-20261216-011642/ctest-console.txt) en 38,85 s, [507 entradas y binarios estables](evidencias/expansion_tec/plan_integral/docs23-filtros-dc-20261216-011642/verificacion.json). El corte cambia dos archivos frente a 010850 para exigir DC válido y transitorio convergente antes de evaluar Chebyshev o factor de potencia; no cambian los umbrales. Cubrió los negativos DC/transitorio/fallback.
- [Chebyshev en MCP vivo](evidencias/expansion_tec/plan_integral/docs23-filtros-dc-20261216-011642/chebyshev-mcp.json), binario `7581C9BB2E283CEA…`: 8/8 criterios, 241 puntos AC y dos capturas ADC (CH2/CH1 0,04557 a 250 Hz, 1,85320 a 10 kHz). Evaluación explícita, banco intacto y 51,88 ms de adquisición/cálculo. El circuito correcto distingue ajuste de rizado y ganancia, no un solo Vpp. Es amplificador educativo; no verifica el ancho de banda o slew-rate del LM741 físico ni los demás filtros del plan.
- No se debe sumar 20/21 de 010850 y 7/7 de 011642 como si fueran una corrida. Las pruebas visuales G(s), P2 y contacto GDS poseen sus propias huellas de 010850 y no se reejecutaron aquí.

### Evaluación PDF: reinicio de pruebas

- Primer intento [012708](evidencias/expansion_tec/plan_integral/evaluacion-tec-20261216-012708/compilacion.json) Release RC2: el parser de CLI alcanzó el límite de anidamiento MSVC C1061 y apareció un test Plan 809 añadido en paralelo. Se partió la cadena de opciones sin alterar su despacho; falta acreditar ayuda sin efectos en el ejecutable nuevo.
- Segundo intento [013148](evidencias/expansion_tec/plan_integral/evaluacion-tec-retest-20261216-013148/compilacion.json) Release RC2, sin deriva: el test Plan 809 del árbol compartido invoca interfaces Verilog/RISC-V/OPC-UA que no existen. No se eliminaron pruebas ni se calificaron como ejecutadas. Hace falta corregir esas llamadas y repetir.
- [Agregados de la inspección](evidencias/expansion_tec/plan_integral/evaluacion-tec-20261216-012708/evaluacion-auditoria-agregada.json), SHA `9AE0C070FA7EF37E322B8A7471CEF45802E2E0898AF1DCB0166E7D90EBFEEFFF`: 514 registros, 10 guías EL-2110 identificadas, 31 coincidencias OCR candidatas por ruta y páginas, sin acreditar identidad documental. Se cotejaron aparte por SHA las 10 guías con la BOM; 107 páginas. Pendientes 5 PDF y 6 formatos no PDF sin OCR emparejado, y revisión semántica.

### Evaluación PDF: compilación 013342

- [Release RC0](evidencias/expansion_tec/plan_integral/evaluacion-tec-integrado-20261216-013342/compilacion.json) con 510 huellas fuente sin cambios durante el build. Este proceso no lanzó sus pruebas porque otro CTest entró al mismo árbol. La [bitácora externa preservada](evidencias/expansion_tec/plan_integral/evaluacion-tec-integrado-20261216-013342/externo-LastTest.log) registra resultados de una selección distinta; no se atribuyen a una CTest propia ni a las 106 registradas.
- CLI reconstruida `41B94DF7C02D7C32B…`: `--help` código 0 y no crea `lab_result.json`; opción desconocida código 2 y tampoco lo crea. La suite de CLI pasó 114 comprobaciones. No se probó portable ni esto borra que el binario anterior reprodujo el efecto.
- [EL-2110 desde banco vacío](evidencias/expansion_tec/plan_integral/evaluacion-tec-integrado-20261216-013342/externo-el2110_empty_bench_results.json): 23/28 filas, incluyendo proyecto LM3914 (1/2). Sólo guías 22/26; fallan P1 (un guard del barrido aunque la pendiente coincide), P9 dos fixtures y P10 (rizado ADC indistinguible con la escala usada). Son filas seleccionadas del solver, no procedimientos completos de 10/10 guías. El CSV P8 existente tiene suma/resta coherente, pero distinta amplitud de las instrucciones originales; este no es el test nuevo del puente gráfico.
- [Plan 809](evidencias/expansion_tec/plan_integral/evaluacion-tec-integrado-20261216-013342/externo-plan809_course_results.json): 44/46 ejecutadas, 2 fallos (TRMS y fotovoltaica), otras cinco fuera de alcance en 51 filas. Las designaciones de guías no prueban que el test haya leído o replicado todos los incisos; no hay contraparte física ni GUI para cada caso. Adicionalmente quedaron rojos el test separado de Scope/Guías y un control de rótulos.

### Comprobación directa de ayuda 013740

[Cinco casos aislados](evidencias/expansion_tec/plan_integral/evaluacion-cli-20261216-013740/verificacion.json), CLI `F562B33B88FB11DB…` sin cambio durante la prueba: `--help`, `-h` y `/?` muestran ayuda y salen 0; una opción desconocida sale 2. Ninguno creó `lab_result.json` ni alteró el archivo centinela. Control `--preset 0 --out qa-positive.json` R0 sí generó exactamente la salida solicitada. Complementa la prueba del binario `41B94DF7…`; no equivale a validar un portable.

### Evaluación PDF: corte 014014

- Release RC0, [19/21 pruebas seleccionadas de 106](evidencias/expansion_tec/plan_integral/evaluacion-tec-guias-20261216-014014/ctest-console.txt), 253,06 s y [510 entradas/bins sin deriva](evidencias/expansion_tec/plan_integral/evaluacion-tec-guias-20261216-014014/verificacion.json). Dos fallaron por el mismo oráculo FV reutilizado: 17,536 V observados vs 17,4816 V calculados con ESR de otra fixture. No fue un segundo fallo físico. Binario 3D `793BAD0FEB0AAEFE…`.
- EL-2110: [41 casos de las diez guías + dos casos técnicos LM3914](evidencias/expansion_tec/plan_integral/evaluacion-tec-guias-20261216-014014/el2110_empty_bench_results.json) pasan desde banco vacío por solver. Proyecto portátil (1 V/LED, batería) sin calificar. Plan 809: [46/46 ejecutados, cinco fuera](evidencias/expansion_tec/plan_integral/evaluacion-tec-guias-20261216-014014/plan809_course_results.json). Las guías no están acreditadas al 100%; probar un inciso no certifica la guía.
- P8: [CSV y PNG A](evidencias/expansion_tec/plan_integral/evaluacion-tec-guias-20261216-014014/lab8_live3d_fig1_math.csv) y [B](evidencias/expansion_tec/plan_integral/evaluacion-tec-guias-20261216-014014/lab8_live3d_fig2_math.csv) del osciloscopio virtual, 2.000 muestras y ventana 200 µs; CH1 19,77 y 10 Vpp; Math resta/suma exacta por muestra. No se ejecutó Excel ni todo el montaje manual.
- P9: [Qt desde banco vacío](evidencias/expansion_tec/plan_integral/evaluacion-tec-guias-20261216-014014/live-sync.json), ocho piezas y seis jumpers, 11/11 lecturas con S1 abierto, R3 desde esquemático 100→150 Ω y deshacer en mismo banco. Pendientes 5 s, segundo DMM, LED On current=4 mA y la secuencia Fig.2/XY.
- P10: [CSV del mismo puente con dos cargas](evidencias/expansion_tec/plan_integral/evaluacion-tec-guias-20261216-014014/lab10_rl_comparison.csv), RL 1 kΩ→5 kΩ; GDM 7,032→7,901 V; rizado físico por ciclo 29,33→11,64 mVpp, sin reclamar régimen estacionario; ADC presenta 187,5 mVpp en ambos y no lo resuelve a esa escala. Prueba Qt conserva guía al vaciar y admite rating 25 V, las tres corrientes y armado Qt íntegro siguen pendientes. No presentar el CSV crudo como una medida de mayor precisión del osciloscopio.
- Otros dentro del mismo corte: G(z) Qt, encaje y guardado Kelvin versionado, controles de CLI/KiCad, RP2040 SIO por fixture y V3. Distintas plataformas comerciales, placas originales y hardware físico no quedaron certificados.

### Evaluación PDF: prueba dirigida FV 014549

- Release RC0 y [7/7 pruebas dirigidas](evidencias/expansion_tec/plan_integral/evaluacion-tec-fv-20261216-014549/ctest-console.txt) en 39,14 s, [510 fuentes y binarios sin deriva](evidencias/expansion_tec/plan_integral/evaluacion-tec-fv-20261216-014549/verificacion.json). 427 comprobaciones AC/FV pasaron; ambas pruebas que fallaron en 014014 son las mismas dos que volvieron a ejecutarse y pasaron aquí. No sumar ambos registros como una corrida única.
- Se corrigió sólo el oráculo de pruebas: bisección KCL independiente con ESR 0,20 Ω y cargas de dos resistencias de 40 Ω, GDM y GDS. Esperado 17,53626 V en terminales y 17,536 V cuantizado, no el MPP. Tolerancias sin cambio; en vacío exige la lectura distinta y una única carga se abre por temperatura en el negativo. `lab_3d`, `lab_cli` y `lab_gui` coinciden byte a byte con el corte 014014.
- [Plan 809 repite 46 de 46 casos ejecutados](evidencias/expansion_tec/plan_integral/evaluacion-tec-fv-20261216-014549/plan809_course_results.json), cinco filas fuera de alcance. No es cobertura de 46 guías ni paridad de cursos o aparatos reales.

---

## Cierre Unificado Final (`117/117` CTest sobre binarios inmutados `C19E39BC…` + Portable `8/8` SHA-256) · 2026-12-16

Compilación Release unificada (`cmd /c build.bat`, salida `0`, `INTEGRATION_OK: 0 incidencias; 117 pruebas CTest; Qt=sí`, `ninja_header_deps` `0` objetos `#deps 0`) verificada sin ninguna recompilación intermedia sobre el conjunto exacto de binarios y firmwares siguiente:

### Huellas SHA-256 finales (`build/` / `data/` ↔ `dist/Emulador-Electronica-portable/`)

| Artefacto | Tamaño (B) | SHA-256 | Paridad Portable |
| --- | ---: | --- | --- |
| `build/lab_3d.exe` | 10 227 712 | `C19E39BC2579276A170157ED94A69400768DABC81AE6E5ECBD88CBF179526775` | `CONFIRMED` |
| `build/lab_gui.exe` | 2 407 424 | `C45AE5E0EE7CAA424FCF0670BD9B8C1852845A35818CFBA8D73FEB418BE062FB` | `CONFIRMED` |
| `build/lab_cli.exe` | 5 117 952 | `9C0BE82DB923BB644B5D89B825A96B212A99644FAAA5AA047BC4DDD28318B7D7` | `CONFIRMED` |
| `build/gds_bridge_daemon.exe` | 262 656 | `B3E7CEAF52485257C8069E180763AD1536D6839CAF81578927C2D0E014BAB81C` | `CONFIRMED` |
| `build/gds_vm/qemu-system-arm.exe` | 25 545 348 | `B933B155AFDC2D5FAD4A65426F4EBCE0DA38EF4FCBA2BE51497DFB51368FC2A3` | `CONFIRMED` |
| `data/gds1202b/firmware/GDS-1000B-v1.32-oficial.zip` | 24 690 040 | `ED6F2E4ABFD5746283B67EA350122FDDFE54E60A075392990189253C9BFB97E2` | `CONFIRMED` |
| `data/firmware/nanovna_h4/NanoVNA.H4.v1.2.46.bin` | 90 076 | `01E5F051CC606D62D56165DB7D65547B0CA5393F7086E28D7A65C4202266FBF2` | `CONFIRMED` |
| `data/firmware/tinysa_ultra/tinySA4_v1.4-354-gd17726a.bin` | 222 100 | `1505172EE3F4F773A3182F7D02284F63BA32E22D29706C7C2AB8267F7E4C1801` | `CONFIRMED` |

### Resultados exactos de CTest sobre los binarios finales inmutados (`117/117` objetivos distintos aprobados)

- **Corrida rápida selectiva (`ctest --test-dir build -L fast -j 4`):** **`43/43 PASS`** (`32,01 s` pared vs `120,62 s*proc`, aceleración paralela real **`3,77×`**).
- **Verificación de correcciones y compuertas críticas (`evidencias/trazabilidad_curricular/ctest_fix_reverify.log`):** **`12/12 PASS`** (`565,53 s`, `0` fallos): `firmware_host_profile_tests` (`0,38 s`), `gds_parity_tests` (`288,88 s`, `17/17` incl. `ch2_real_visibility_lcdc_0x84` y `B3` Win32 `SendInput`), `lab3d_external_os_input_tests` (`119,26 s`), `lab3d_firmware_bus_inventory_tests` (`0,06 s`), `lab3d_gdsii_qml` (`1,10 s`), `lab3d_multiarch_bom_qml` (`5,61 s`), `tec_v3_interoperability` (`130,14 s`, `497` pruebas), `no_tec_branding_tests` (`0,58 s`, `0` violaciones), `scada_bus_tests` (`0,08 s`), `fpga_synth_pnr_tests` (`7,39 s`, `8/8`), `el2110_empty_bench_guides_tests` (`3,86 s`, `60/60`), `source_integration_gate` (`8,18 s`, `0` incidencias).
- **Complemento exacto de los 105 objetivos restantes sobre los mismos binarios inmutados (`evidencias/trazabilidad_curricular/ctest_complement_105.log`):** **`104/105 PASS`** (`1 639,52 s`), incluyendo `engine_tests`, `hdg_scpi_mod_tests` (`39/39`), `gdm_scpi_tests` (`22/22`), `ne555_lm3914_live_transistor_tests` (`19/19`), `js_oracle_tests` (`66/66`), `nanovna_firmware_tests` (`16,25 s`), `tinysa_firmware_tests` (`6,18 s`), `lab3d_ui_qt_events` (`381,99 s`), `lab3d_live_rework` (`17/17`), `lab3d_arbitrary_fault_repair_tests` (`32/32`), `lab3d_nanovna_live_tests` (`21/21`), `plan809_curriculum_traceability_tests` (`46/46` ejecutables + `5` `OUT_OF_SCOPE`), `kicad_cli_verify` (`5/5` SCH, `8/8` PCB), `devsim_finfet_quantum_tests`, `em_fem_adaptive_tests`, `quantum_tcad_tests`, `ninja_header_deps_tests` (`11,89 s`). El único fallo fue timeout puntual a `90,05 s` en `#92 native_external_adapters_tests` (con `10/12` subpruebas ya aprobadas) bajo compilación concurrente de otro proyecto en el host.
- **Re-verificación inmediata de `#92 native_external_adapters_tests` sobre el mismo binario inmutado (`evidencias/trazabilidad_curricular/ctest_native_adapters.log`):** **`1/1 PASS` (`12/12 OK` en `83,69 s`)**, confirmando inmediatamente la invariancia SHA-256 (`C19E39BC…` / `C45AE5E0…` / `9C0BE82D…` / `B3E7CEAF…` / `B933B155…`).
- **Trazabilidad curricular y catálogo:**
  - `docs/MATRIZ_TRAZABILIDAD_CURRICULAR.md` (`40 184 B`) y `evidencias/trazabilidad_curricular/matriz_trazabilidad.json` (`85 218 B`): `el2110=60/60`, `plan809=46/46` ejecutables (`5` `OUT_OF_SCOPE`), `42/42` documentos de bajo texto conciliados (`31` OCR previo + `6` texto directo + `5` OCR nuevo, `0` ilegibles), `8/8` paridad SHA-256 con el portable.
  - `python -B tools/tec_v3/lab_exchange.py plan`: `rows=463`, `coverage={'generic_verified': 445, 'partial': 17, 'reference_verified': 1}`, `0` filas `specified`, `complete_reference_parity=false` (`--require-complete` sale con código `1`, esperado hasta completar la paridad comercial 13/13).
- **Empaquetado portable autocontenido (`python -u tools/package_release.py --verify`, `TEMP=D:\Temp`, `PATH` aislado):**
  - `PORTABLE_CATALOG_OK: 4 SHA256; MCP headless: 14 fichas EL2110`
  - `PORTABLE_VERIFY_OK: clean_dir=D:\Temp\el2110_portable_verify_h43_06w2\portable cli=12711B gui_png=238407B 3d_png=3384041B gds_vm_idn=GW,GDS-1202B,EMU000001,V1.32 nanovna_ver=1.2.46`
  - `PACKAGE_OK: dist/Emulador-Electronica-portable files=1631 bytes=261730390 ngspice_dll=True gds_vm=True` (`249,61 MiB`)
  - Autopruebas ejecutadas directamente desde `dist/Emulador-Electronica-portable/lab_3d.exe`: `--vna-firmware-self-test` **`21/21 PASS`** (`lcd_non_black=12828`), `--live-rework-self-test` **`17/17 PASS`**, `--firmware-bus-inventory-self-test` **`PASS (profiles=6 active=0)`**.
- **Capturas 3D finales inspeccionadas visualmente:** `evidencias/interacciones/final_unified_3d_clean.png` (`8 369 207 B`) y `evidencias/interacciones/final_unified_3d_drawer.png` (`7 211 124 B`) — `4,7619 V` real en GDM-8341, `10,00 V` en GPE-2323, cero apariciones visibles `"TEC"`.

### 16 dic. — Auditoría, pruebas dirigidas del corte 01:04–01:07

- lab_3d.exe: SHA-256 7D94FADD6356F449E1D6623F8C5F2FC98BF66F43DC1DAA1E61A30C9A7ED00DB9; lab_gui.exe: 4610E5B9C269913B53AC7C8266C00E3AC07D46E9C265D2238FB821E1E1BF7AFC.
- PASS: 11/11 CTest dirigidos, 173,84 s, [registro completo](evidencias/interacciones/correcciones-prioritarias-20261216/ctest-despues.txt). [Huellas](evidencias/interacciones/correcciones-prioritarias-20261216/huellas-despues.json), [prácticas/puentes](evidencias/interacciones/correcciones-prioritarias-20261216/despues-practicas-pruebas.json), [consola 2D](evidencias/interacciones/correcciones-prioritarias-20261216/despues-2d-pruebas.json), [Bode/Control](evidencias/interacciones/correcciones-prioritarias-20261216/despues-bode-informe.json) y [esquema](evidencias/interacciones/correcciones-prioritarias-20261216/despues-esquema-n04.json).
- El corte anterior pasó 3/3 objetivos seleccionados. El primer arranque de generación del corte nuevo sufrió un bloqueo de .ninja_log por compilación simultánea, no se contó como aprobado. Las pruebas Qt no equivalen a interacción de Narrador ni a medición de laboratorio. Para las partes pendientes y bloqueadas véase [cierre de auditoría](docs/CIERRE_AUDITORIA_EMULADOR.md).

### 16 dic. — Repetición final de prácticas y esquema (01:22)

- lab_3d.exe: FDFC0E7C2AD6E51D62D23E661712249B64A3064E6B050A3331A1AED64DFED362. [Resultados CTest](evidencias/interacciones/correcciones-prioritarias-20261216/ctest-final-3d.txt): prácticas 16/16, 69 fichas y diez familias por teclado con foco de prueba; [esquema](evidencias/interacciones/correcciones-prioritarias-20261216/final-esquema-nativo.json) 129/129, QML esquema 36/36; puerta de integración sin incidencias.
- lab_gui.exe: 3433A3608EC1A672FA45F8B5F6398851209DA06D855A5B8704EC4A2327002A91. [32/32 en consola Qt offscreen](evidencias/interacciones/correcciones-prioritarias-20261216/final-2d-resumen.json) con hash estable. [Exportador KiCad e interfaz](evidencias/interacciones/correcciones-prioritarias-20261216/ctest-informes-2d.txt) pasaron 2/2 en la compilación previa de este corte.
- No se declara PASS global ni se altera el resultado del pase intermedio. Sin lector Win32, comprobación física o paquete portable rehecho.

---

## Cierre Integral Oleadas 0–6 (`120/121` CTest sobre binarios finales inmutados `F49FDF0E…` + Portable `8/8` SHA-256) · 2026-12-16

Compilación Release unificada (`cmd /c build.bat`, salida `0`, `INTEGRATION_OK: 0 incidencias; 121 pruebas CTest; Qt=sí`, `ninja_header_deps` `135` objetos / `0` con `#deps 0`, `engine_tests` **`284/284 PASS`**) verificada sin recompilaciones posteriores sobre el conjunto final inmutado:

### Huellas SHA-256 finales (`build/` / `data/` ↔ `dist/Emulador-Electronica-portable/`, `8/8 MATCH`)

| Artefacto | Tamaño (B) | SHA-256 | Paridad Portable |
| --- | ---: | --- | --- |
| `build/lab_3d.exe` | 10 770 944 | `F49FDF0E9EDF6A4A4DBC6EA1B2E08DB23ED7C462AF26312955C9EBF98180FA59` | `CONFIRMED` |
| `build/lab_gui.exe` | 2 659 840 | `A82450165EF345AC51A97C20BBBBBE6730445C7717BAE5FFC251B4D94E5FCDA1` | `CONFIRMED` |
| `build/lab_cli.exe` | 5 467 136 | `9E1263CF2F6E5FB18B4F97D3BF74C889DE122C3D00097764ADD6B570E08F9692` | `CONFIRMED` |
| `build/gds_bridge_daemon.exe` | 263 168 | `B8BB87AFE8B8617220FE370FA9E76EB7D05861DBAA4284EE435817263136E369` | `CONFIRMED` |
| `build/gds_vm/qemu-system-arm.exe` | 25 545 860 | `DC08CD17AB3AA732FC89F719B9224907F0EB3FB2D4B6C8BA0617D26BA1D67714` | `CONFIRMED` |
| `data/gds1202b/firmware/GDS-1000B-v1.32-oficial.zip` | 24 690 040 | `ED6F2E4ABFD5746283B67EA350122FDDFE54E60A075392990189253C9BFB97E2` | `CONFIRMED` |
| `data/firmware/nanovna_h4/NanoVNA.H4.v1.2.46.bin` | 90 076 | `01E5F051CC606D62D56165DB7D65547B0CA5393F7086E28D7A65C4202266FBF2` | `CONFIRMED` |
| `data/firmware/tinysa_ultra/tinySA4_v1.4-354-gd17726a.bin` | 212 492 | `1505172EE3F4F773A3182F7D02284F63BA32E22D29706C7C2AB8267F7E4C1801` | `CONFIRMED` |

### Resultados exactos por tramo CTest y suites auxiliares (`0` deriva SHA-256)

- **Nivel rápido (`ctest --test-dir build -L fast -j 4`):** **`43/43 PASS`** (`87,45 s` pared vs `213,90 s*proc`), incluyendo `engine_tests` (`284/284`), `qa_panel_instruments_tests` (`172/172`), `arduino_uno_tests`, `digital_verilog_riscv_tests` (`1007/1007`), `control_slx_matlab_tests` (`132/132`), `universal_interoperability_v3_tests` (`124/124`), `pcb_multilayer_impedance_tests` (`29/29`), `js_oracle_tests` (`66/66`), `no_tec_branding_tests` (`0` violaciones), `reference_traceability` (`147` entradas) y `source_integration_gate` (`0` incidencias).
- **Tramo no-rápido `#28..#50` (`lab_gui.exe`/`lab_cli.exe`/`firmware_host` inmutados):** **`22/22 PASS`** (incluyendo `labgui_qt_interactions`, `lab_cli_tests` con Venus `ecall 9` `sbrk` y rechazo `ecall 93`, `mcp_server_tests`, `ngspice_crosscheck_tests`, `ac_ngspice_crosscheck_tests`, `control_scipy_crosscheck_tests`, `dsp_scipy_crosscheck_tests`, `verilog_iverilog_crosscheck_tests`, `arduino_real_hex_tests`, `v3_roundtrip_and_parity_tests`, `v4_cad_occt`).
- **Tramo no-rápido `#51..#63` y `#79..#121`:** **`40/40 PASS`** sobre los binarios finales, incluyendo `catalog_v4_all_cli_filters`, `catalog_v4_schema_validate`, `catalog_reference_observations_tests` (`14/14`), `kicad_cli_verify` (`5/5` SCH ERC `0`, `9/9` PCBs DRC `0/0/0`), `lab3d_asset_inventory` (`0,65 s`), `lab3d_packaging_tests`, `mcp_live_bridge_tests`, `firmware_bridge_tests`, **`gds_parity_tests` (`17/17 PASS` en `205,00 s`, incl. `ch2_real_visibility_lcdc_0x84` y `B3` Win32 `SendInput`)**, `nanovna_firmware_tests`, `tinysa_firmware_tests` (`lcd_px=352970, non_black=5010`), `lab3d_fitted_terminals`, `lab3d_nanovna_live_tests` (`21/21`), `lab3d_tinysa_live_tests` (`10/10`), `9/9` suites QML (`#86..#94`), `tec_v3_interoperability`, `native_external_adapters_tests` (`12/12`), `fpga_synth_pnr_tests` (`9/9` incl. ECP5 round-trip), `el2110_empty_bench_guides_tests` (`80/80`), `plan809_curriculum_traceability_tests` (`54/54` + `5` `OUT_OF_SCOPE`), `ninja_header_deps_tests`.
- **Tramo `lab_3d.exe` final `#65..#79` sobre `F49FDF0E…` (`evidencias/trazabilidad_curricular/ctest_final_lab3d_15.log`):** **`15/15 PASS`** (`lab3d_input_routing_tests`, `lab3d_ui_qt_events` `358,35 s`, `lab3d_curriculum_resources_ui`, `lab3d_workshop`, `lab3d_package`, `lab3d_schematic`, `lab3d_schematic_n04`, `lab3d_live_sync`, `lab3d_reference_workflow`, `lab3d_asymmetric_workflow`, `lab3d_bode_ui`, `lab3d_workshop_visual`, `lab3d_gdm_virtual_fuse`, `lab3d_arduino_p2_ui`, `lab3d_fitted_terminals`).
- **Único objetivo `FAILED` sobre `F49FDF0E…` (`1/121`):** `#64 lab3d_external_os_input_tests` (`evidencias/trazabilidad_curricular/ctest_final_os_input.log`): aprobó `external_window_found`, `os_mouse_wheel_and_drag_orbit` y `os_click_gds_jack_knob_runstop`, pero abortó por guardia de cursor físico ante movimiento del ratón del usuario (`Cursor desviado: esperado=1280,404 actual=1273,404`); el mismo test había aprobado al `100 %` (`114,30 s`) en la corrida inmediatamente previa sobre `E3432150…` antes del ajuste de 1 cadena `"TRANSFORMER" -> "TRAFO"`.
- **Validadores independientes adicionales:**
  - Oráculo JS (`node prototipo-web/tests/engine.test.js`): **`66 ok, 0 fallos`**.
  - `validate_catalog_v4.py --spec --cli build/lab_cli.exe --footprints --material-tds`: **`exit 0`**.
  - `reference_observer.py --cli build/lab_cli.exe`: **`parts=93 within_tolerance=93 failed_checks=0 observations=1181`**.
  - `lab_exchange.py plan`: **`rows=463`, `reference_verified=18`, `partial=0`, `generic_verified=445`, `specified=0`** (`--require-complete` devuelve código `1` deliberadamente).
- **Empaquetado portable limpio (`python -u tools/package_release.py --verify`, `TEMP=D:\Temp`, `PATH` aislado):**
  - `PORTABLE_CATALOG_OK: 4 SHA256; MCP headless: 14 fichas EL2110`
  - `PORTABLE_VERIFY_OK: clean_dir=D:\Temp\el2110_portable_verify_4pglzx08\portable cli=12711B gui_png=239526B 3d_png=3384038B gds_vm_idn=GW,GDS-1202B,EMU000001,V1.32 nanovna_ver=1.2.46 tinysa_ver=tinySA4_v1.4-354-gd17726a tinysa_px=465034`
  - `PACKAGE_OK: dist/Emulador-Electronica-portable files=1689 bytes=263160076 ngspice_dll=True gds_vm=True` (`250,97 MiB`)
  - Autopruebas ejecutadas directamente desde `dist/Emulador-Electronica-portable/lab_3d.exe`: `--firmware-bus-inventory-self-test` **`PASS (profiles=6 active=0)`**, `--live-rework-self-test` **`17/17 PASS`**, `--vna-firmware-self-test` **`21/21 PASS` (`lcd_non_black=12828`)**, `--sa-firmware-self-test` **`10/10 PASS` (`lcd_non_black=5653`)**.
- **Capturas finales inspeccionadas visualmente:** `evidencias/interacciones/final_oleada6_clean_3d.png`, `evidencias/interacciones/final_oleada6_p1_lm3914.png` y `evidencias/interacciones/final_oleada6_gui_dark.png` (cero marca `"TEC"`, pestañas oscuras legibles en `lab_gui.exe --dark`).

---

## Cierre de Auditoría Exhaustiva de Equipos contra Manuales Oficiales (6 Instrumentos · Oleadas 0–7) · 2026-12-16

Compilación Release unificada (`cmd /c build.bat`, salida `0`, `INTEGRATION_OK: 0 incidencias; 123 pruebas CTest; Qt=sí`, `136` objetos fuente / `0` con `#deps 0`, `engine_tests` **`284 ok, 0 fallos`**) sobre el árbol canónico único `D:\Proyectos\Emulador Electrónica`:

### Huellas SHA-256 finales (`build/` / `data/` ↔ `dist/Emulador-Electronica-portable/`, `8/8 MATCH`)

| Artefacto | Tamaño (B) | SHA-256 | Paridad Portable |
| --- | ---: | --- | --- |
| `build/lab_3d.exe` | 11 156 992 | `1CBD2E8A95AA14CDB8C11DCE9C3B0C9612A4F7BF12E18C38622BF686A53650D6` | `CONFIRMED` |
| `build/lab_gui.exe` | 2 710 528 | `C34B85689FF4D7FC5705DCA2D8C4AADAF798E701A5A05984146A1AAE71E1C3C6` | `CONFIRMED` |
| `build/lab_cli.exe` | 5 508 608 | `CBF82D86E0231AF40DD8CA98A5B160C3E10B25E39DAFB92B2F01B9E2199025BE` | `CONFIRMED` |
| `build/gds_bridge_daemon.exe` | 272 384 | `4DC92724110213973F9E03B616ADA1B331295E0D8598BDECB747608E9393D5EC` | `CONFIRMED` |
| `build/gds_vm/qemu-system-arm.exe` | 25 546 372 | `22D4A793CDEA4360B60044AEE03C31CD0A51200D03274C5841E4E170B61B8169` | `CONFIRMED` |
| `data/gds1202b/firmware/GDS-1000B-v1.32-oficial.zip` | 24 690 040 | `ED6F2E4ABFD5746283B67EA350122FDDFE54E60A075392990189253C9BFB97E2` | `CONFIRMED` |
| `data/firmware/nanovna_h4/NanoVNA.H4.v1.2.46.bin` | 90 076 | `01E5F051CC606D62D56165DB7D65547B0CA5393F7086E28D7A65C4202266FBF2` | `CONFIRMED` |
| `data/firmware/tinysa_ultra/tinySA4_v1.4-354-gd17726a.bin` | 212 492 | `1505172EE3F4F773A3182F7D02284F63BA32E22D29706C7C2AB8267F7E4C1801` | `CONFIRMED` |

### Resultados exactos sobre los binarios finales (`1CBD2E8A…` / `C34B8568…` / `CBF82D86…` + barrido completo `123` sobre `6000DF96…`)

| Prueba / Compuerta | Resultado Exacto | Estado |
| --- | --- | --- |
| `cmd /c build.bat` | `exit 0` (`1m 35s`), `136` objetos / `0` `#deps 0`, `INTEGRATION_OK: 0 incidencias; 123 pruebas CTest; Qt=sí`, `windeployqt` OK | `CONFIRMED` |
| Verificación directa tras fix `fpga_toolchain.cpp` (`1CBD2E8A…`, 16 objetivos) | **`15/16 PASS`**: `engine_tests`, `instrument_full_panel_manual_parity_tests`, `js_oracle_tests`, `catalog_reference_observations_tests` (`16/16`), `kicad_cli_verify` (`5/5` SCH y `11/11` PCBs), `lab3d_nanovna_live_tests` (`23/23`), `lab3d_tinysa_live_tests` (`12/12`), `lab3d_firmware_bus_inventory_tests`, `lab3d_full_panel_manual_parity_tests` (`62/62`), `no_tec_branding_tests` (`0` violaciones), `fpga_synthesis_tests`, `fpga_ice40_bitstream_roundtrip`, **`fpga_synth_pnr_tests` (`9/9 PASS` en `14,84 s`)**, `source_integration_gate`, `ninja_header_deps_tests` | `CONFIRMED` |
| `#65 lab3d_external_os_input_tests` (en sesión de escritorio activa) | Guardia de seguridad por movimiento del cursor del usuario (`Cursor desviado: esperado=499,316 actual=598,532`); `gds_parity_tests` `B3` Win32 `SendInput`, `lab3d_input_routing_tests` y `lab3d_ui_qt_events` aprobaron al `100 %` | `FAILED` |
| Barrido completo complementario sobre el mismo árbol antes del relink de 3 líneas en `fpga_toolchain.cpp` (`6000DF96…`) | **`122/123` aprobados**: `-L fast` (`44/44`), lote crítico 2D/3D/QML/firmware/MCP (`19/19`), `gds_parity_tests` (`17/17 CONFIRMED`, `207/207` acuerdo numérico / `0` fuera), `lab3d_ui_qt_events` (`173/173 PASS`, `panel_3d_click_dispatch: 130/130, stubs=0`), `lab3d_bode_ui` (`57/57 PASS`), y los `54/58` restantes (`evidencias/trazabilidad_curricular/ctest_remaining_58_final.log`) | `CONFIRMED` |
| `tools/catalog/reference_observer.py` + `tools/validate_catalog_v4.py --spec --cli build/lab_cli.exe --footprints --material-tds` | **`REFERENCE_OBSERVER: parts=93 within_tolerance=93 failed_checks=0 observations=1181`**, `VALIDATE_EXIT=0` (tras fix SOT-23 `BZX84` pad `2 = NC` y paso `minPitchXMm = 0,95 mm`) | `CONFIRMED` |
| `tools/package_release.py --verify` (`TEMP=D:\Temp`, `PATH` aislado) | **`PORTABLE_VERIFY_OK`** (`1 689` archivos, `263 675 884 B`, `ngspice_dll=True`, `gds_vm=True`, `cli=12711B`, `gui_png=266266B`, `3d_png=3384154B`, `gds_vm_idn=GW,GDS-1202B,EMU000001,V1.32`, `nanovna_ver=1.2.46`, `tinysa_ver=tinySA4_v1.4-354-gd17726a`, `tinysa_px=384842`, **`8/8` SHA-256 MATCH** y **`4/4` autopruebas en `dist/` PASS**: `62/62`, `23/23`, `12/12`, `profiles=6`) | `CONFIRMED` |

- **Inspección visual directa:** verificadas `lab_3d_clean.png`, `lab_gui_2d_dark.png`, `14_trigger.png`, `r8_han_duty.png`, `gdm_rel_edit.png`, `04_gpe2323_series.png`, `gdm_absolute_dbm.png`, `gpe_r8_parallel.png`, `09_set_view.png`, `10_dual_50ohm.png`, `gds_cursor_math_product.png` en `evidencias/interacciones/ui_audit_manuales/`, más `evidencias/interacciones/gds_audit_{bus,utility,utility_es,probe_comp,help,unsupported_popup}.png` y `evidencias/interacciones/oleada1_tinysa_3d.png`.
- **Consumidores y trazabilidad completa botón por botón:** ver [`docs/AUDITORIA_MANUALES_EQUIPOS.md`](docs/AUDITORIA_MANUALES_EQUIPOS.md).
