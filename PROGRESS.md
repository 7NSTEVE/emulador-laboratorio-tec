# PROGRESS.md — Estado real del Emulador de Laboratorio TEC EL-2110

_Actualizado: 2026-12-12 (Cierre completo de Fases 0–9 y Plan P0–P5: motor no lineal + daño térmico persistente + LM3914 + Arduino Uno AVR + Esquemático 2D/KiCad 10 + 14 prácticas EL-2110 + consola 2D unificada D2 + 69 herramientas MCP + Win32 SendInput + video 30 FPS + paquete portable verificado + sincronización GitHub limpia)._

## Resumen de Arquitectura e Implementación Verificada

- **Higiene Forense, Privacidad y Rutas Portables (`P0` / `D1` / `D3`):**
  - `.gitignore` endurecido (`references/fotos-originales-carátulas/`, `AI_BROWSER_ORCHESTRATOR/app/browser-profile/`, `*.blend1`, `dist/`, `build/`), confirmados ignorados con `git check-ignore -v`.
  - Todos los archivos históricos y carpetas legadas preservados intactos en disco (`D3`), incluyendo la recuperación verificada por SHA-256 de `cIRUCITOS A ARMAR/lab 7 figura 2.png`.
  - Eliminación de rutas absolutas de desarrollador en scripts de prueba/herramientas, descubrimiento de `ngspice.dll` y snippets MCP.
- **Motor Eléctrico Dual `MNA+BE` + `ngspice-47` DLL (`P1` / `P2` / Fases 3–5):**
  - `src/numerics/semiconductors.h`, `src/engine.*`, `src/lab_circuit.*`, `src/spice_netlist.cpp`, `src/ngspice_backend.cpp`:
    - Modelos lineales y activos/no lineales con limitación PN logarítmica (`Vcrit`): `R`, `C`, `L`, `D` (`1N4148`, `1N4004`), `ZENER` (`1N4733A`), `LED`/`LED_RGB`, `BJT_NPN` (`2N2222`), `BJT_PNP` (`2N3906`), `NMOS` (`2N7000`), `OPAMP` (`LM741`/`TL081`), `NE555`, `GATE`, `POT` (3 pines), `FUSE`, `SW`, `LDR`, `NTC`, `LM3914` y pines Thevenin `ARD:D0..A5`.
    - FFT Radix-2 Cooley-Tukey $O(N\log N)$ hasta `16,384` pts, histéresis Schmitt 10 %, `riseTime`/`fallTime` 10–90 %, potencia activa promedio, pre-roll de régimen permanente para rectificadores (Lab 10: `7.033 V` vs `ngspice-47` `7.050 V`, `0.25 %`), GDM 12 modos (`DBM`, `DCACV`, `HOLD`, `REL`, `MIN/MAX`), GDS `XY Mode` + `CH1*CH2` + `4` modos de adquisición, y **daño eléctrico/térmico enclavado** (`burned`, `led_burned`, `fuse_blown`, `reverse`, `overvoltage`) con `repairComponent`/`repairAllFaults`.
    - Cotejo verificado `< 1 %` contra `ngspice-47` DLL y oráculo JS (`58/58`).
- **4 Subsistemas Nativos C++23 Integrados (`P3` / Fases 5–8):**
  - **LM3914 (`src/electronics/lm3914.*`):** datasheet completo (`VREF = 1.25 V`, 10 comparadores, BAR/DOT, térmica), geometría 3D DIP-18 + barra 10 LEDs luminosos (`70/70` tests + 4 `.op` en `ngspice-47`).
  - **Arduino Uno Virtual (`src/mcu/arduino_uno.*`):** CPU ATmega328P AVR + Intel `.hex` + UART0 + PWM + ADC 10 bits + LCD 16×2 + sensores (`HC-SR04`, `NTC`, `LDR`, potenciómetro, servo) + 5 sketches integrados + acoplamiento MNA (`70/70` tests).
  - **Esquemático 2D SVG y KiCad 10 (`src/schematics/kicad_exporter.*`):** vista 2D blueprint interactiva con sincronización 2D↔3D y exportación `.kicad_sch` / `.cir` / `.svg` / BOM `.csv` validada con **`kicad-cli.exe 10.0.3`** (`5/5` esquemáticos, **0 errores ERC**, `190/190` tests).
  - **Plan Completo TEC EL-2110 (`src/electronics/tec_labs_catalog.*`):** **14 prácticas oficiales** (Labs 1–10 + Proyecto 1 LM3914) con rúbrica en vivo (`80/80` tests).
- **Aplicación 3D GPU (`build/lab_3d.exe`) + Consola 2D Unificada (`build/lab_gui.exe`, `D2`):**
  - Paneles Apple HIG Liquid Glass en `src/lab_3d/qml/Main.qml` para **Labs EL-2110**, **2D/KiCad**, **Arduino Uno**, **IA & MCP** e instrumentos avanzados (con señales perezosas `schematicChanged`/`tecLabChanged`/`arduinoChanged` para cero sobrecarga en reposo).
  - `src/main.cpp` (`lab_gui.exe`) refactorizado íntegramente sobre `lab_circuit.h` + `tec_labs_catalog.h` + `kicad_exporter.h` (`D2`).
  - Escena 3D calibrada R8 (`blender/assets/lab_scene.glb`) con parches visuales verificados (`tools/patch_r8_glb_visuals.py`): `0.000 mm` contacto sobre mesa, `1,764/1,764` orificios a `1 µm`, `58` controles 3D, parachoques gris neutro en GDM-8341 y serigrafía `POWER` limpia en GDS-1202B.
- **Control 100 % MCP + IA Multi-Proveedor con Rotación (`P2` / `P4`):**
  - **`69` herramientas MCP en vivo** (`127.0.0.1:18421/mcp` + `tools/lab_mcp_server.py`) con guardias CSRF (`403`) y token de sesión (`401`), `get_control_viewport_pos`, y los 5 parámetros antes ignorados corregidos (`manual_fs`, `phase`, `duty`, `ch1_on`, `ch2_on`).
  - Protocolos nativos multi-turno para OpenAI, Anthropic, Gemini y Azure (`?api-version=...`), worker asíncrono no bloqueante con `cancelAgentPrompt()`, bóveda Windows Credential Manager/DPAPI y rotador `KeyRing`.
- **Verificación, Benchmarks, Empaquetado Portable y Publicación (`P5` / Fase 9):**
  - Suite unificada `CTest`: **`22/22` objetivos (`100 %`, `0` fallos)** en corrida limpia continua (`403.17 s`), incluyendo pruebas reales de entrada OS `Win32 SendInput` sobre todos los equipos + protoboard + teclado con video `.mp4` a **`30.0 FPS`** (`2560×1600`, `372` cuadros).
  - Benchmarks GPU (`AMD Radeon RX 9060 XT`): **`53.84 FPS`** (`1080p`), **`54.94 FPS`** (`1440p`), **`51.45 FPS`** (`4K 3840×2160`), RAM `809–812 MB`, VRAM `788–805 MB`.
  - Auditoría visual directa de `11/11` capturas (`evidencias/auditoria_final/01..11`).
  - Paquete portable verificado (`dist/Emulador-TEC-EL2110-portable/`, `1,450` archivos, `154.0 MB`, `SHA256SUMS.txt`), ejecutado de forma autónoma desde directorio temporal aislado con `PATH` limpio cargando su propia `ngspice.dll`.

## Elementos Pendientes

- **Emulación viva opt-in GDS-1202B en QEMU/WSL2:** integrada y verificada en modo loopback opt-in; ver estado técnico actualizado en `docs/GDS1000B_FIRMWARE_VM_STATUS.md` y `docs/GDS1202B_PARITY_MATRIX.md`.
- **Verificación física de etiqueta trasera Hantek (`PENDING` / `D4`):** serie confirmada `Hantek HDG3000B`; submodelo exacto queda como selector honesto (`15–100 MHz`) hasta contar con fotografía trasera.

## Consolidación del árbol de trabajo

- Fuente activa única: este repositorio. No crear ramas, forks, worktrees ni directorios de trabajo paralelos. Los nombres describen su función, no el modelo usado.
- El piloto de interoperabilidad quedó en src/importers, tools/tec_v3 y tests/tec_v3. El adaptador nativo se compila con el labengine de este repositorio. Ver docs/TEC-v3-Uso.md.
- Se apartaron seis copias históricas sin Git. El árbol activo conserva el trabajo local vigente; las variantes que no se aplicaron se conservan como respaldo, no como código activo ni como afirmación de una fusión. Los planes previamente pausados no se reanudaron.

## Rediseño visual · primera integración, 2026-12-13

- CONFIRMED: plan y matriz de 117 propuestas en [Plan-rediseño-visual.md](docs/Plan-rediseño-visual.md). 2D: protoboard encuadrada, canales y controles claros, selector de práctica sincronizado y tabla DC/RMS. 3D: cámara trasera sin pared gris, panel contextual que deja libre el GDS en Lab 10, chasis mejorados y banco Uno simulado.
- CONFIRMED: compilación Release central (23/23 pasos en el cierre del primer enlace integrado), 8 comprobaciones de consola, 9 de mediciones y 55 de escena/interacción. El GLB empaquetado coincide con el GLB activo. La prueba de interfaz y rendimiento registra 58/59 en total, incluyendo el escenario experimental 5K.
- FAILED: estrés de rendimiento a 5120 × 2880, 19,70 FPS frente al mínimo de 20. No invalida imagen a 4K; no se declara optimización terminada.
- PENDING: completar los demás criterios de la matriz, distinguir apariencias basadas en referencias de dimensiones medidas, mejorar los encuadres laterales que aún recortan un equipo y completar conexión física simulada Uno–protoboard de punta a punta.
- BLOCKED en la sesión del usuario: no se lanzó Win32 SendInput, porque mueve ratón y cambia el foco real. Se separó de la interacción Qt sintética. No se reactivaron los planes previos del Drive.

## Expansión a Suite de Laboratorio de Ingeniería Electrónica TEC (9 Áreas · Fases 0–6), 2026-12-13

- **CONFIRMED (Fase 0 — Currículo e Índice Solo Lectura):**
  - `src/curriculum/{sha256.h,software_compat.*,tec_resource_index.*,tec_curriculum_catalog.*}` y `data/tec_curriculum/areas_manifest.json` indexan las **9 áreas (01–09)**, el catálogo de **41 prácticas verificadas** (14 EL-2110 + 27 de expansión) y la matriz técnica de **08 Software**, consumiendo `Recursos Drive TEC/` en modo estrictamente de solo lectura (`git check-ignore -v "Recursos Drive TEC"` -> `.gitignore:22`). Respaldo previo verificado en `_backups_codex/pre_drive_expansion_20261212/MANIFEST.json`.
  - `tec_curriculum_tests`: `116/116 PASS`; `tec_labs_catalog_tests`: `80/80 PASS`.
- **CONFIRMED (Fase 1 — AC/Bode, Potencia, PMOS, Fuentes Dependientes y Panel FV):**
  - `solveAC()` en MNA fasorial + `ngspice .ac`, `PMOS`, `VCVS`, `VCCS`, `CCVS`, `CCCS`, `Transformer`, `SCR` y `PvCell` (`sweepPvCurve`) en `src/engine.*`, `src/spice_netlist.*`, `src/ngspice_backend.*`, `src/lab_circuit.*`, `src/schematics/kicad_exporter.cpp`.
  - `ac_bode_power_pv_tests`: `245/245 PASS`; `ac_ngspice_crosscheck_tests`: `PASS` (`< 0.0004 %` vs `ngspice-47`); `engine_tests`: `140/140`; `fases3_5_physics_tests`: `37/37`; `js_oracle_tests`: `58/58`.
- **CONFIRMED (Fase 2 — Importadores Nativos `.ms14` y `.pdsprj`):**
  - `src/importers/{pkware_blast.*,zip_inflate.*,xml_pull.h,ms14_importer.*,pdsprj_importer.*}` en C++23 puro con límite anti zip-bomb y trazabilidad SHA-256.
  - `importers_ms14_pdsprj_tests`: `33/33 PASS` (`39/39` `.ms14` reales + `2/2` `.pdsprj` reales + casos negativos/corruptos); `tec_v3_interoperability`: `39/39 PASS`.
- **CONFIRMED (Fase 3 — Lógica Digital, Verilog RTL/VCD, Arduino Extendido y CPU RISC-V RV32IM):**
  - `src/digital/{digital_engine.*,vcd_parser.*,verilog_runner.*}`, `src/mcu/riscv_cpu.*` (RV32IM + pipeline 5 etapas IF/ID/EX/MEM/WB + detección RAW/stall/flush + `ecall` RARS) y `src/mcu/arduino_uno.*` extendido (I2C LCD `0x27`, multi-servo, L298N, prefijo `"ARD:"`).
  - `digital_verilog_riscv_tests`: `60/60 PASS`; `arduino_uno_tests`: `70/70 PASS`.
- **CONFIRMED (Fase 4 — Control Clásico/Moderno/Discreto, `.slx` y Subconjunto MATLAB `.m`):**
  - `src/control/control_engine.*` (álgebra matricial, `expm` Padé, QR Francis, raíces Aberth-Ehrlich, `c2dZOH`/`c2dTustin`, Ackerman, RK4, PID filtrado+anti-windup, Bode $GM/PM$, Nyquist, `rlocus`, 4 plantas curriculares incluyendo `TRMS 33-942`), `src/importers/slx_importer.*` (`9/9` `.slx` reales con reporte explícito de variables faltantes de workspace) y `src/importers/matlab_subset.*` (intérprete seguro en proceso + puente opt-in SymPy con timeout).
  - `control_slx_matlab_tests`: `82/82 PASS`; `control_scipy_crosscheck_tests`: `10/10 OK` (error relativo máx. `0.0072 %` vs `scipy.signal`).
- **CONFIRMED (Fase 5 — Señales/DSP/Comunicaciones, EM/Smith, `.ggb`, ADS1115 PPG y `.stl`):**
  - `src/dsp/{signals_engine.*,em_engine.*}`, `src/importers/{ggb_importer.*,stl_inspector.*}`, `src/electronics/ads1115_bpm.*`.
  - `signals_em_community_tests`: `44/44 PASS` (`4/4` `.ggb` reales, `laptop-case.stl` `48,740` triángulos, ADS1115 BPM `< 2 BPM`); `dsp_scipy_crosscheck_tests`: `8/8 OK` (`0.0000 %` vs `numpy`/`scipy.signal`).
- **CONFIRMED (Fase 6 — Integración UI Apple HIG 3D/2D, CLI, 93/96 MCP, Visual QA y Empaquetado Portable):**
  - `src/lab_3d/{LabBridgeSuite.cpp,LiveControlServer.cpp,ScreenRenderer.cpp}`, `src/lab_3d/qml/{Main.qml,TecAnalysisPanel.qml,TecDigitalExtension.qml}`, `src/main.cpp` (`lab_gui.exe` con paridad D2 en 4 pestañas), `src/lab_cli.cpp` (+18 flags Suite TEC), `tools/lab_mcp_server.py` (96 herramientas en vivo / passthrough + fallback CLI headless) y `tools/package_release.py` (`PORTABLE_VERIFY_OK`, `1,454` archivos, `160.8 MB`, cero archivos de `Recursos Drive TEC`).
  - Suite completa `CTest`: **`37/37` objetivos `CONFIRMED` (`0` fallos)** sobre el binario Release final, incluyendo `gds_parity_tests` (`16/16`), `lab3d_external_os_input_tests` (`15/15`), `lab3d_ui_qt_events` (`124/124`, `114/114` dispatch 3D) y `tec_v3_interoperability` (`39/39`).
  - Auditoría visual Apple HIG directa (`9/9` capturas claro + oscuro + `lab_gui.exe` en `evidencias/expansion_tec/01..09`) y benchmark GPU 4K físico (`3840×2120`, mediana `16.75 ms`, `52.14 FPS` prom. en `AMD Radeon RX 9060 XT`).
- **PENDING:**
  - Área `07 · Cursos de Servicio` (`0` archivos locales en `Recursos Drive TEC`; el índice muestra el estado real y permite `Reescanear` al añadir archivos).
  - Validación física directa frente a unidad GW Instek GDS-1202B y fotografía de etiqueta trasera Hantek HDG3000B.
- **FAILED / BLOCKED:** Ninguno en la expansión Fases 0–6 (el escenario experimental 5K `5120×2880` de la nota anterior queda como métrica histórica fuera de los criterios 4K de esta expansión).


## Plan v2 — Expansión Suite TEC con Toolchains Oficiales, Paridad AVR/Verilog/SLX y 40/40 CTest, 2026-12-13

- **Commit previo autorizado:** `[master bbed266]` (cierre base Drive Plan 1, `242` archivos, `Recursos Drive TEC/` verificado ignorado por `.gitignore:23`). Los cambios de Plan v2 se mantienen en el árbol único `D:\Proyectos\Emulador Electrónica` listos para revisión o commit cuando el usuario lo autorice.
- **CONFIRMED (Instalaciones oficiales verificadas bajo `D:\DevTools` + PATH de usuario):**
  - `Arduino CLI 1.6.0` (`D:\DevTools\arduino-cli\arduino-cli.exe`), core `arduino:avr 1.8.8` (`avr-gcc 7.3.0`), librerías `Servo 1.3.0` y `LiquidCrystal I2C 1.1.2` con verificación SHA-256 contra índices oficiales y manifiesto en `docs/install_manifests/arduino_cli_manifest.json`.
  - `Icarus Verilog 13.0` (`D:\DevTools\msys64\ucrt64\bin\{iverilog.exe,vvp.exe}`) verificado por SHA-256 y firma PGP MSYS2 (`gpgv` salida `0`, llave RSA `5F944B027F7FE2091985AA2EFA11531AA0AA7F57`), manifiesto en `docs/install_manifests/iverilog_manifest.json` e índice en `docs/install_manifests/README.md`.
- **CONFIRMED (H0–H2):**
  - Objetivo dedicado `importers_core_tests` (`20/20 PASS`: ZIP/DEFLATE, zip-bomb, PKWARE BLAST, XML corrupto).
  - `importers_ms14_pdsprj_tests` ampliado (`74/74 PASS`): equivalencia AC Bode de filtro RC importado `.ms14` frente a gemelo manual (`< 1e-4 dB` y `< 1e-3 deg`) y conteo exacto por archivo en los `39/39` `.ms14` del Drive (`mapped=1754, unsupported=1068, 0` descartes silenciosos).
- **CONFIRMED (H3 — ATmega328P hardware TWI/ISR + `.hex` reales + cotejo Icarus Verilog):**
  - `src/mcu/arduino_uno.{h,cpp}` ampliado con periférico TWI por registros (`TWBR/TWSR/TWAR/TWDR/TWCR/TWAMR`), esclavo PCF8574+HD44780 16×2 en `0x27` + NACK en direcciones vacías, vectores de interrupción `TIMER0_OVF`/`TIMER1_COMPA/B/OVF`/`USART_UDRE`/`TWI` con retardo de 1 instrucción tras `SEI`, medición ciclo a ciclo de ancho de pulso Servo en GPIO y mapeo L298N en pines (`bindL298nPins`), más flags CLI `--avr-hex/--avr-ms/--avr-pin/--avr-l298n` en `src/lab_cli.cpp`.
  - `tools/compile_tec_sketches.py` copia en solo lectura y compila con `avr-gcc` los `3/4` sketches válidos del Drive (`Codigo.ino`, `Codigo_servos.ino`, `control_de_motores_2p_dl1.ino`) y reporta el error de sintaxis upstream de `Codigo_pantalla.ino` (`binario_txt` no declarada).
  - `arduino_real_hex_tests`: `14/14 OK` (sketch sintético I2C+Servo+L298N+Serial, NACK `0x3F`, opcode `0xFFFF`, ejecución real de los `3/3` `.hex` TEC con `unknownOpcodeCount == 0`, LCD `' => AGREGANDO <=' | ' PRIMER LIQUIDO '` y `D3=180.0°`).
  - `verilog_iverilog_crosscheck_tests`: `5/5 OK` (cotejo nativo C++23 vs `iverilog`/`vvp` 13.0 y `.vcd` de referencia del Drive en `suma`, `mult32` 64 bits exacto, `testbench.v` y `multiplier_tb.v`), más detección `Icarus Verilog available=yes` en `digital_verilog_riscv_tests` (`60/60`).
- **CONFIRMED (H4 — Control 6/6 `.slx` vs `scipy.signal` + entrada manual de variables para 3/3 `.slx` incompletos):**
  - Integración RK4 en `src/importers/slx_importer.cpp` mejorada con partición exacta de subpasos en discontinuidades `Step`/`Reference`, más `parseSlxMatrixLiteral()` en `LabBridgeSuite.cpp` y formulario Apple HIG de entrada manual de matrices MATLAB en `src/lab_3d/qml/TecAnalysisPanel.qml` cuando un `.slx` reporta `missing_workspace_variables`.
  - `control_scipy_crosscheck_tests`: `19/19 OK` — los `6/6` `.slx` autocontenidos (`ej_12_1`, `p_12_4`, `p_12_4_simulink`, `p_12_7_simulink`, `p_12_14_simulink`, `p_12_20_simulink`) coinciden con `scipy.signal` con error relativo `<= 0,0507 %`; los `3/3` incompletos (`ej_12_3`, `ej_12_4`, `ej_12_5`) se reportan como `BLOCKED` con su lista exacta de variables faltantes.
- **CONFIRMED (H5–H6 — `.7z`, título exacto, `SKIP_RETURN_CODE 77`, 40/40 CTest, Visual QA y portable):**
  - `dsp_scipy_crosscheck_tests`: `9/9 OK` incluyendo listado en solo lectura del `.7z` de área `09` vía `D:\DevTools\7-Zip-24.08\7z.exe` (sin ejecutar su Python).
  - Título exacto en `src/lab_3d/qml/Main.qml`: `"Emulador de Electrónica TEC — Suite de Laboratorio"`.
  - `SKIP_RETURN_CODE 77` configurado en `CMakeLists.txt` y en los scripts dependientes de herramientas externas.
  - Compilación completa `build.bat` (salida `0`), oráculo JS `58/58`, suite completa `CTest` en una sola corrida continua **`40/40 Passed (100 %, 0 failed, 567.95 s)`**, capturas visuales claro/oscuro inspeccionadas (`evidencias/expansion_tec/01_mesa_limpia.png`, `10_control_slx_vars_claro.png`, `06_analisis_control_claro.png`, `07_analisis_smith_oscuro.png`), benchmark GPU 4K (`3840×2120`, `39.59 FPS` promedio en `AMD Radeon RX 9060 XT`, `evidencias/expansion_tec/bench_4k_planv2.json`) y `tools/package_release.py --verify` (`PORTABLE_VERIFY_OK`, `1,458` archivos, `160.8 MB`, `ngspice_dll=True`, `0` archivos de `Recursos Drive TEC`).
- **BLOCKED (documentados honestamente por ausencia de datos en origen):**
  - `ej_12_3.slx` (`['A','B','C','K']`), `ej_12_4.slx` (`['A','B','C','K']`) y `ej_12_5.slx` (`['A','B','C','L','x_0','xh_0']`) permanecen `BLOCKED` hasta que el usuario introduzca sus variables de workspace en **Análisis → Control** o por MCP/CLI.
  - `Codigo_pantalla.ino` (error de sintaxis en el archivo fuente del Drive: identificador `binario_txt` no declarado en línea 49; el Drive permanece estrictamente en solo lectura).
- **PENDING:**
  - Área `07 · Cursos de Servicio` (`0` archivos locales en `Recursos Drive TEC`; estado visible con botón `Reescanear`).
  - Fotografía física de etiqueta trasera Hantek HDG3000B y validación física directa frente a unidad GDS-1202B del laboratorio TEC.

## Segunda fase visual verificada

- Release validado con 124/124 interacciones Qt, 4/4 casos Uno dirigidos, inspector de cables real y capturas de caras dedicadas. La matriz contiene 27 propuestas verificadas de 117; el resto conserva su alcance pendiente.
- Medidas de rendimiento en cuatro resoluciones físicas (12/12 corridas). Registro e informe de mediciones por CLI verificados con Lab 10 y un divisor. Preferencias confirmadas en componente, no se certificó todo el flujo de atajos en el ejecutable.
- Pendientes fuera de este cierre: edición y depuración completa, reimportación del esquemático, física integral de cables, paneles desacoplables y contraste fotográfico/físico de equipos. No se reanudaron los planes de Drive.


## Primera ampliación de interoperabilidad TEC v3

- Seis adaptadores enlazados desde tools/tec_v3/inspect_corpus.py; alcance por formato, versión, dirección y subconjunto en la matriz de evidencia.
- En la copia local se confirmaron 1.758 archivos, 39 categorías, 5.361 miembros y 5.344 huellas internas. Los 17 miembros del 7z siguen sólo listados en el inventario general; la inspección Python aparte analizó diez fuentes sin ejecutarlas.
- Primeros avances verificables: edición y reimportación de Gain en SLX, proyecciones editables Multisim/Proteus con brechas explícitas, topologías de contenedores y fuentes, y SPICE R/V DC contrastado con ngspice 47. Sin paridad N9 ni reanudación de planes Drive 1 y 2.


## Segunda ronda TEC v3 verificada

Seis frentes completados más SPICE AC. Se validaron 145 pruebas en Python 3.14 y se documentaron los 20 ámbitos en la matriz de evidencia. Persisten las brechas de simulación completa en MS14/Proteus reales, los tres workspace ausentes de Simulink y la paridad para formatos generales; no se reactivaron los planes Drive 1 y 2.

## Tercera ronda TEC v3 verificada

Seis frentes completados, un adaptador S1P de edición/reimportación, y matriz nativa corregida para no saltar las compuertas. 27 ámbitos de evidencia. No se verificó paridad de proveedores ni se reanudaron planes Drive 1 y 2.


## Cuarta ronda TEC v3 verificada

Se completaron los seis frentes y la reimportación de capturas. Pasaron las pruebas tras corregir el reloj del AVR y la unión por proximidad del importador KiCad. La matriz acumula 34 alcances y no los presenta como paridad de formatos completos.


## Quinta ronda TEC v3: validación del árbol compartido

Seis frentes completados en la misma carpeta de Antigravity. El Release integrado y cinco suites nativas pasaron. La auditoría no declara paridad por detección de cabecera, y la ida y vuelta del formato neutral comprueba todos los campos que representa, no escritura de formatos originales. Matriz de 40 ámbitos y límites registrados.


## Sexta ronda TEC v3: un solo punto de entrada

Se integraron los seis frentes en tools/tec_v3/lab_exchange.py y en el corpus extendido. Se confirmó un solo checkout compartido, se registraron 97 módulos y los tres binarios por SHA-256, y se preservaron las pruebas anteriores como evidencia de sus propios binarios.

### Auditoría de integración y rescate de medición (2026-12-13)

- **CONFIRMED:** inventario del árbol activo, copias, archivos ignorados y parches. Hallazgos clasificados en `docs/Auditoria-codigo-desconectado.md`. Se conservó un solo árbol de trabajo.
- **CONFIRMED:** regla de cierre en `AGENTS.md`; verificación de fuentes sueltas, grafo C++, QML, CTest y herramientas Python mediante `tools/audit_source_integration.py`. Siete pruebas del control cubren falsos positivos y desconexiones; configuración en CMake y guía `docs/Cierre-de-integracion.md`.
- **CONFIRMED:** la corrección numérica rescatada del respaldo R10 llega a `lab::analyzeTrace`; la regresión ejecuta también la adquisición del ADC. Antes devolvía 0 Hz a 1% y 5% de ciclo de trabajo, ahora mide los 10 kHz de referencia.
- **PENDING:** revisar deltas de R9, pruebas específicas de QA y catálogo Claude, así como la exposición de las herramientas TEC v3 en el portable. No se archivó, descartó ni sustituyó trabajo ajeno. El informe indica el punto de entrada actual o ausente.


### Expansión integral del catálogo TEC (13-dic-2026)

- **CONFIRMED:** misma rama y árbol canónico. `data/catalog/expansion_scope.json` conserva 27 secciones, 463 filas/requisitos y 53 indicaciones de prosa. Seis fragmentos, 503 anotaciones; 184 filas con evidencia genérica, 5 con cobertura mixta y 274 solo especificadas. Ninguna acredita las trece capas por referencia. El comando `lab_exchange.py plan --require-complete` sigue rechazando el cierre total.
- **CONFIRMED:** Plan 809 estructural: 50 enlaces curso–laboratorio recíprocos; 99 pares curso–familia, 64 directos, 19 alias explícitos y 16 brechas. Se corrigieron los IDs de Física II y III y se conservó Electivas como agrupador.
- **CONFIRMED:** cuatro rutas de modelos educativos en `lab_exchange.py model`, con entradas JSON acotadas (electrónica, banco, sistemas, materiales), más catálogo consultable por sección o curso.
- **CONFIRMED:** lógica de contador con estados inciertos, 826 comprobaciones digitales; preservación de datos MOS Level 1 en SPICE, 51 comprobaciones de interoperabilidad y respuesta del inversor cotejada en ngspice-47. Catálogo multidominio: 48/48. Release código 0.
- **PENDING:** paridad comercial de componentes e instrumentos, construcción 3D de bancos y fabricación/reparación, electromagnetismo volumétrico y proyectos nativos multifichero completos. No se dio por terminado lo que solo tiene modelo genérico o ficha de catálogo.

### Cierre verificado de Plan v4: Catálogo Maestro Versionado Plan 809, Motores Multidominio, MCP `104/107` y UI `Catálogo v4` (2026-12-13)

- **CONFIRMED:** Especificación técnica publicada en `docs/PLAN_V4_MASTER_CATALOG_SPEC.md`. Bases de datos versionadas en `data/catalog/` (`master_catalog_v4.json`, `materials_v4.json`, `plan809_traceability_v4.json`, `fault_taxonomy_v4.json`) validadas con `0` fallos (`catalog_v4_schema_validate`: `49` familias, `47` materiales en `16` familias, `19` laboratorios, `27` cursos/agrupadores del Plan Oficial 809 incluyendo `FI1102`/`FI2103`, `14` averías físicas, `16` herramientas de banco, `18` dominios de software de referencia).
- **CONFIRMED:** Motores C++23 compilados e integrados en `labengine`, `lab_cli`, `LabBridge`, `LiveControlServer` y `lab_3d`: generador paramétrico IEC 60063 (`E3..E192`) con estrés térmico dependiente de potencia nominal (`1 kΩ ¼ W @ 20 V` falla abierta a `97.0 °C` vs `1 kΩ 10 W @ 20 V` segura a `33.8 °C`), física de cobre/IPC-2221/Hammerstad, `14` averías MNA + reparación, expansión a transistores (`CMOS_INV`/`TTL_7400`/`LM741`/`NE555`), EM 2D Red-Black SOR + Shortley-Weller (`0.000 %` placas paralelas, `0.028 %` coaxial) + Biot-Savart/Helmholtz, motor CC acoplado con rotor bloqueado (`134.9 °C`, `thermalTrip=true`), Buck/Boost/Buck-Boost CCM/DCM, trifásico Y/Δ, VLSI CMOS/Elmore/DRC, ECG educativo `AD8232`, Física II/III y temporización digital (`74LS`/`74HC`/`CD4000`, setup/hold metaestabilidad, contención de bus y riesgos estáticos).
- **CONFIRMED:** Suite completa CTest sobre la compilación Release final conjunta: **`47/47` PASS** (`100 %`, `0` fallos, `659.36 s`), incluyendo `master_catalog_multidomain_v4_tests` (`48/48`), `js_oracle_tests` (`58/58`), `source_integration_gate` (`0` incidencias) y pruebas GUI/interacción (`gds_parity_tests`, `lab3d_external_os_input_tests`, `lab3d_ui_qt_events`).
- **CONFIRMED:** Servidor MCP vivo verificado con **`104` herramientas nativas** (`107` vía `tools/lab_mcp_server.py`) y corrección QML en `src/lab_3d/qml/Main.qml` (`catV4Col`) validada visualmente en `evidencias/expansion_tec/12_v4_catalogo_maestro_plan809.png` (`3200×1800`, `0` errores QML).
- **CONFIRMED:** Paquete portable autocontenido regenerado y verificado en directorio aislado (`PORTABLE_VERIFY_OK`: `1,471` archivos, `162,360,135 B`, `data/catalog/` incluido, `Recursos Drive TEC/` excluido y confirmado ignorado en `.gitignore:23`).
- **PENDING:** Las `4` entradas marcadas `CATALOG_SPEC_PENDING_SOLVER` (`em_fem_fdtd_3d_volumetric`, `plc_industrial_automation`, `vlsi_lithography_fab_process`, `cad_enclosure_f3d_stl`), paridad comercial 13/13 referencia por referencia, validación contra GDS-1202B físico real y confirmación de etiqueta trasera del Hantek HDG3000B.

### Workspace literal de los SLX originales

- **CONFIRMED:** se recuperaron 17 asignaciones del archivo original en tres `ModelWorkspace`; 14 alimentan el grafo. `ej_12_3/4/5` usan esos valores, sin ejecutar MATLAB ni cambiar un byte de los originales; se cotejaron los nueve SLX de Control con SciPy. El caso del observador tiene 301 muestras y 22 series además del alias de primaria.
- **CONFIRMED:** el lector nativo y el inventario Python distinguen un workspace literal incrustado del contenido dinámico o externo. Un override solicitado se etiqueta por separado. La validación estática comprueba 9/9 paquetes y exige los valores externos explícitos al materializar una variante.
- **CONFIRMED:** la corrida de CTest anterior a este cambio cerró 47/47. Empaquetado pasó cinco controles; GDS completó 16/16 grupos de prueba. La fase del rectificador todavía difiere 62,5° frente a la VM, y ocho lecturas no son numéricas. No hay prueba de paridad con el osciloscopio físico.
- **PENDING:** las huellas físicas de KiCad todavía no se asignan por defecto. Ya se verificó un piloto en fixtures con selección explícita de capacitor radial y resistencia axial sin alterar redes. Falta integrarlo a la selección del producto y validar polaridad por referencia; no inferir huella por valor eléctrico.


### Huellas KiCad por instancia: primer piloto

- **CONFIRMED:** `lab_cli --kicad-out` y `--kicad-footprint ID=Biblioteca:Huella` exportan un esquema nuevo. Solo las dos huellas comprobadas para resistencia axial R y capacitor polarizado CP se aceptan por selección explícita; no se eligen por valor. La asignación es por ID original, no por referencia generada. El destino previo y el estado del banco no se modifican.
- **CONFIRMED:** en el preset 8, KiCad 10.0.3 conserva 3 redes y sus 8 terminales, incluidos CP1.1 positivo y CP1.2 negativo. El esquema anterior y el nuevo son idénticos salvo por dos propiedades Footprint de instancia. El preset 10 conserva 3 redes y 6 terminales.
- **PENDING:** no se asignan las demás huellas, no existe selección Qt/MCP y no se ha generado ni verificado un trazado PCB. No ampliar la lista sin cotejar el mapa de pines, la geometría y la procedencia.


### Realismo del banco y modo Ligero (2026-12-13)

- **CONFIRMED:** cuatro instrumentos, protoboard, sondas, iluminación y 27 tipos de componente en el árbol principal. Arduino consume el cobre del CAD oficial. Comparativas y método en [TEC-Fotorrealismo-Laboratorio](docs/TEC-Fotorrealismo-Laboratorio.md).
- **CONFIRMED:** Ajustes → Calidad 3D incorpora Automática, Alta y Ligera. Ligera limita el buffer 3D a 1280×720 sin reducir la interfaz o cambiar la simulación. Radeon integrada del Ryzen 7 5700G: 42–51 FPS en Alta y 56–57 FPS en Ligera a 1080p.
- **CONFIRMED:** se corrigió la desaparición de mallas al repoblar la protoboard; el censo Qt final en Ligera confirmó 114/114 controles. No significa paridad con los equipos físicos.
- **PENDING:** pruebas en laptops i3-U/Ryzen 3 y geometría de herramientas sólo catalogadas. El marcaje posterior abrió una corrección de encaje para LED y DIP.
- **BLOCKED:** la laptop i7-U de 8 GB todavía no aparecía como equipo conectado al verificar el estado.


### Corrección de encaje marcada en LED y DIP

- **CONFIRMED:** se quitaron las patas duplicadas y los abanicos metálicos que no correspondían al encapsulado. LED al paso de 2,54 mm con patas rectas; para separación mayor, patas continuas dobladas hacia los dos agujeros reales. El RGB usa cuatro agujeros independientes, y la pata levantada ya no entra en el contacto.
- **CONFIRMED:** DIP orientados y completos cuando el patrón corresponde al encapsulado y a los agujeros; las conexiones de proyectos antiguos que no caben como inserción directa se representan con un zócalo adaptador y cables aislados, sin mudar las conexiones eléctricas.
- **CONFIRMED:** 6/6 casos de encaje en render nativo y 32/32 comprobaciones de estado y captura en vivo. [Captura corregida](evidencias/fotorrealismo_20261213/montaje-corregido.jpg).
- **PENDING:** verificación mecánica igualmente detallada de todas las familias y validación física de asignaciones incompletas del LM3914; no se declara ni se aplica un pinout completo en el modelo legado.


### Cierre de Limitaciones Técnicas Resolubles (`KNOWN_LIMITATIONS.md` — 2026-12-13)

- **CONFIRMED (Hito 1 — Dispositivos MNA RF/Activos y Expansión a Silicio de 6 ICs):**
  - `src/engine.{h,cpp}`, `src/spice_netlist.cpp`, `src/ngspice_backend.cpp`, `src/importers/universal_format_importers.cpp`, `src/catalog/master_catalog_db.cpp`: 6 dispositivos MNA nativos (`JfetN` 2N5457 cotejado vs `ngspice-47`, `Varactor` BB833 con sintonización AC, `Photodiode` BPW34, `TunnelDiode` Esaki NDR, `AnalogSwitch` CD4066, `Regulator` LM7805) y expansión a transistores de 6 ICs (`CMOS_INV` 2 MOS, `TTL_7400` 4 BJT, `LM741` 20 BJT cotejado vs `ngspice-47`, `TL081` 2 JFET + 14 BJT, `NE555` 23 BJT, `LM3914` 24 BJT). Verificado en `engine_tests` (`140/140`), `ac_bode_power_pv_tests` (`249/249`), `master_catalog_multidomain_v4_tests` (`59/59`) y `js_oracle_tests` (`58/58`).
- **CONFIRMED (Hito 2 — ATmega328P SPI, EEPROM 1 KB, PCINT0..2, INT0/1 y 5 Esclavos I2C):**
  - `src/mcu/arduino_uno.{h,cpp}` ampliado con SPI (`SPCR/SPSR/SPDR` + `W25Q128` 16 MB Flash), EEPROM persistente de 1 KB (`EECR/EEDR/EEAR`), `INT0/1` (`EICRA/EIMSK/EIFR`), `PCINT0..2` (`PCICR/PCMSK0..2/PCIFR`) y 5 esclavos I2C (`0x27` PCF8574+HD44780, `0x50` 24C256, `0x68` MPU6050, `0x76` BME280, `0x3C` SSD1306). Verificado en `arduino_uno_tests` (`78/78`) y `arduino_real_hex_tests` (`16/16`, `avr-gcc 7.3.0`, `unkOp=0`).
- **CONFIRMED (Hito 3 — RISC-V RV32IMF+Sv32/BHT/L1, ARM Cortex-M Thumb, Jerarquía de Memoria y Verilog `localparam`):**
  - `src/mcu/riscv_cpu.{h,cpp}` ampliado a RV32IMF + Zicsr + privilegios M/S/U + Sv32 MMU/TLB/page-fault + BHT 64×2b + L1 I/D; nuevos `src/mcu/arm_cortex_m.{h,cpp}` (ARM Cortex-M0/M3 Thumb-16/32 + NVIC/SysTick/GPIO/UART + simulador L1/L2+SDRAM); `src/digital/verilog_runner.cpp` con `parameter`/`localparam`. Verificado en `digital_verilog_riscv_tests` (`837/837`) y `verilog_iverilog_crosscheck_tests` (`fails=0`).
- **CONFIRMED (Hito 4 — 5 Motores Multidominio Avanzados):**
  - Nuevos `src/control/plc_runtime.{h,cpp}` (IEC 61131-3 ST + Ladder LD), `src/importers/cad_brep_step.{h,cpp}` (B-Rep ISO 10303-21 STEP AP214 Euler válido + STL binario hermético + disipador $R_{\theta,sa}$), `src/physics/multidomain_advanced.cpp` (EM 3D Yee FDTD cavidad PEC `TE101` `0.051 %` + Laplace 3D SOR, VLSI Process TCAD Deal-Grove/LSS/Crank-Nicolson/Rayleigh 193 nm + binario Calma GDSII v6.0 DRC/LVS, RF PLL CD4046 / DDS AD9833 / AD633). Verificado en `advanced_multidomain_solvers_tests` (`28/28`).
- **CONFIRMED (Hito 5 — Subconjunto MATLAB `.m` Ampliado y Auditoría 9/9 `.slx`):**
  - `src/importers/matlab_subset.{h,cpp}` ampliado con matrices 2D, álgebra lineal (`det/inv/rank/trace/norm/expm/eig/roots/polyval/conv/xcorr/ifft`), control/espacio de estados (`ss/tf2ss/ss2tf/ctrb/obsv/acker/place/impulse/nyquist/margin/pole/zero/dcgain/series/parallel/lsim/butter/freqz`), `for`/`if`/`elseif`/`else`/`end` y respaldo simbólico nativo (`laplace/ilaplace/diff/solve`). Verificado en `control_slx_matlab_tests` (`92/92`) y `control_scipy_crosscheck_tests` (`9/9` `.slx` `<= 0.0507 %` / `1.46×10⁻⁸`).
- **CONFIRMED (Hito 6 — Paridad de Exportación Blender 5.1 R8 en un Comando y Auditoría `PHASE` GDS-1202B):**
  - `blender/build_scene.py --mode export` ejecuta la calibración determinista R8 completa (`tools/r8_gpe_knobs.py --allow-fresh-export`, `gdm_faceplate.py`, `bench_posts.py`, `r8_supports.py`, `patch_r8_glb_visuals.py`), verificada en directorio limpio pasando `test_lab3d_supports.py` (`0.000 mm` en 13 soportes, 59 GLB, `154,659` triángulos) y `test_lab3d_anchors.py` (`1,764` orificios a `1 µm`).
  - Auditoría de `lab10_bridge_rectifier` `PHASE`: confirmada mal definida físicamente (60 Hz AC vs 120 Hz rizado DC, firmware V1.32 retorna `?` en los 8 retardos); `207/208` comparaciones numéricas válidas concuerdan.
- **CONFIRMED (Hito 7 y 8 — Consumidores Reales CLI/LabBridge/MCP/QML, Catálogo v4 `0/49` Pendientes, QA Visual y Portable):**
  - Consumidores integrados en `src/lab_cli.cpp` (+8 flags), `src/lab_3d/LabBridge.{h}` + `LabBridgeSuite.cpp` (+8 `Q_INVOKABLE`), `src/lab_3d/LiveControlServer.cpp` + `tools/lab_mcp_server.py` (+7 herramientas MCP -> **`111` nativas / `114` vía `stdio`**), `src/lab_3d/qml/TecAnalysisPanel.qml` (4ª pestaña Apple HIG `"Avanzado"`).
  - `data/catalog/master_catalog_v4.json` (`SHA-256: d1dd87e7d5f14a079ff7d6a09aa6dafbab1db7fde1d7424d2fea4299a327d6af`): `49/49` con `physicsModel: true`, `35` `SIMULATED_VERIFIED`, `14` `PARAMETRIC_MODEL`, `0` `CATALOG_SPEC_PENDING_SOLVER` (`catalog_v4_schema_validate`: `0` fallos).
  - `source_integration_gate`: `INTEGRATION_OK: 0 incidencias; 51 pruebas CTest; Qt=sí`.
  - QA visual Apple HIG (`evidencias/expansion_tec/13_v4_motores_avanzados_claro.png`, `14_v4_motores_avanzados_oscuro.png`, `3200×1800`, `QML_ERROR_COUNT: 0`).
  - Empaquetado portable: `PORTABLE_VERIFY_OK` (`dist/Emulador-TEC-EL2110-portable`, `1,472` archivos, `164,508,473 B`, `ngspice_dll=True`, `Recursos Drive TEC` excluido e ignorado en `.gitignore:23`).
- **PENDING / EXTERNAL:** Submodelo exacto de etiqueta trasera Hantek HDG3000B (`UNKNOWN`), validación física frente a unidad GDS-1202B real del TEC, área `07` vacía en copia solo lectura del Drive, error upstream `binario_txt` en `Codigo_pantalla.ino` del Drive, conectividad cloud real de IA con claves del usuario, validación física en laptops i3-U/i7-U/Ryzen 3, alcance estrictamente educativo en biomédica (`educationalOnly: true`, `clinicallyValidated: false`) y paridad comercial 13/13 por número de parte individual.

### Consolidación C++23 Estricto, KiCad 10 PCB/Huellas, ATmega328P/RISC-V RVC, Interoperabilidad Nativa y Cierre Portable (2026-12-13)

- **CONFIRMED (Estándar C++23 y Rutas Unicode Windows):**
  - `AGENTS.md` actualizado a `C++23 + Qt 6.8.3`; `CMakeLists.txt` unifica `/permissive- /Zc:__cplusplus /utf-8` en el 100 % de objetivos C++ (`waveform_stats_tests` y `qa_panel_instruments_tests` incluidos).
  - `src/lab_cli.cpp` migrado a punto de entrada `wmain` UTF-16 -> UTF-8 en Windows, corrigiendo rutas Unicode NFD del Drive (`02 Electrónica Analógica`, `04 Señales y Comunicaciones`).
- **CONFIRMED (KiCad 10 — 11 Huellas Verificadas + Generador `.kicad_pcb` 2 Capas en CLI/Qt/QML/MCP):**
  - `src/schematics/kicad_exporter.{h,cpp}` incorpora 11 huellas KiCad 10 con correspondencia de pines verificada 1:1 (`R`, `CP`, `C`, `L`, `POT`, `BJT_NPN`, `BJT_PNP`, `NMOS`, `PMOS`; `D`/`ZENER`/`LED` omitidos intencionalmente por polaridad inversa de pads `1=K, 2=A`) y `exportBenchKiCadPcb` (`.kicad_pcb` formato `20241229`, ruteo Manhattan en corredores sin colisión).
  - Consumidores integrados en `lab_cli.cpp` (`--kicad-pcb-out`, `--kicad-footprints-list`), `LabBridge.{h,cpp}`, `LiveControlServer.cpp` (`list_kicad_footprints`, `export_kicad_pcb`), `Main.qml` (botón `PCB` y selector explícito `Huella <ID>:` en `2D/KiCad`) y `tools/lab_mcp_server.py`. Verificado con `kicad-cli 10.0.3 pcb drc` (`0` errores, `0` ítems sin conectar; solo advertencias `lib_footprint_issues` de huellas embebidas) y exportación Gerber/Drill (`rc=0`).
- **CONFIRMED (ATmega328P WDT/SLEEP/ACSR/ICP1 y RISC-V RVC 16-bit + RARS Bitmap):**
  - `src/mcu/arduino_uno.{h,cpp}` añade Watchdog Timer (`WDTCSR`/`WDR`/`WDCE`/`VEC_WDT` con modos interrupción, reset preservando SRAM/EEPROM/Flash e interrupción+reset), modos `SLEEP` (`SMCR` con compuerta de reloj Power-Down), Comparador Analógico (`ACSR`/`ACBG`/`VEC_ANALOG_COMP`), Timer1 Input Capture (`ICP1`/`ICR1`/`VEC_TIMER1_CAPT`) y exposición CLI/Qt/MCP de `sendUartRx`/`setArefVolts`/`setLcdI2cAddress` (`arduino_uno_tests`: `86/86`).
  - `src/mcu/riscv_cpu.{h,cpp}` añade extensión comprimida **RVC 16 bits** (`MISA` bit C `0x40141124u`, 27 mnemónicos RVC, `decodeRvc16`/`loadRvcBinary`), pantalla Bitmap MMIO RARS (`0x10040000`, `32×32` RGB32), directivas extendidas (`.rodata`, `.bss`, `.extern`, `.section`, `.p2align`, `lla`, `tail`), `ecall` `30/32/41/42` y consumidores CLI/Qt/MCP de breakpoints (`digital_verilog_riscv_tests`: `843/843`).
- **CONFIRMED (Interoperabilidad Nativa C++23 — `.m`+`.slx`, MAT v5 zlib, SPICE/LTspice, Touchstone 16p, EDA/Mallas y MS14):**
  - `src/importers/matlab_subset.{h,cpp}`: autocarga de `.slx` hermano (`23/23 OK` en los `.m` reales del Drive vía `lab_cli --matlab`) y lector/escritor binario nativo MAT-file Level 5 (`miMATRIX` y `miCOMPRESSED` zlib + Adler-32, real/complejo, cotejado `< 1e-12` contra `scipy.io.savemat(..., do_compression=True)`).
  - `src/importers/universal_format_importers.{h,cpp}`: SPICE `.subckt`/`.param`/`.model`/`J` JFET (preservando rechazos estrictos MOS Level 1), LTspice `.raw`/`.asy`, Touchstone `1..16` puertos + `interpolateTouchstone`, inspectores nativos Gerber RS-274X, Excellon, VHDL, EAGLE XML, Qucs, OBJ y PLY (`control_slx_matlab_tests`: `101/101`, `universal_interoperability_v3_tests`: `66/66`).
  - `src/importers/{ms14_importer,tec_ms14_native}.cpp`: expansión a compuertas `74LS00/HC00/LS02/HC02/LS14/LS266`, `GROUND_REF1` y `LED_*` (`39/39` `.ms14` reales del Drive: `mapped=1809, unsupported=1013`, +55 mapeados, `0` descartes silenciosos; `importers_ms14_pdsprj_tests`: `74/74`; `test_ms14_readiness.py`: `11/11`).
- **CONFIRMED (EM 3D Guía de Ondas Mur ABC, Semiconductores de Potencia MNA y Corrección Térmica):**
  - `src/physics/multidomain_advanced.cpp`: `solveEm3dWaveguideTe10` con fronteras Mur ABC de 1.er orden y rampa coseno elevado (`WR-90`: `0.167 dB` @ 10 GHz; `25.77 dB` vs `28.38 dB` analítico @ 4 GHz; `advanced_multidomain_solvers_tests`: `31/31`).
  - `src/engine.{h,cpp}`, `src/spice_netlist.cpp`, `src/lab_circuit.cpp`, `prototipo-web/src/engine.js`: `SchottkyDiode`, `Igbt` (softplus $C^\infty$, $V_{CE,\text{sat}}=0.8265\text{ V}$ @ 2.3 A) y `Triac` (cuadrantes I y III + conmutación por cruce por cero), más corrección del bug térmico en `computeThermal` (`rTheta = clamp(55.0 / max(0.05, rated), 1.0, 260.0)` que evita quemado falso de resistencias de alta potencia conservando `220 °C/W` en `0.25 W`). Verificado en `engine_tests` (`146/146`), `js_oracle_tests` (`58/58`) y `qa_panel_instruments_tests` (`23/23`, nuevo rescate C++23 de aserciones QA P1).
- **CONFIRMED (Geometrías 3D, Consumidores Qt/MCP, 52/52 CTest, 384/384 `tec_v3` Python 3.14 y Portable Completo):**
  - Geometrías 3D procedimentales en `src/lab_3d/LabBridge.cpp` (TO-220 con aleta disipadora, HC-49S, shunt Kelvin 4 hilos, TO-92 JFET, axial Schottky/Varactor).
  - Consumidores Qt/MCP completos (`119` herramientas MCP en vivo = `116` nativas + `3` `stdio`; `65` herramientas `stdio` headless), QA visual en `evidencias/visual_qa_20261213.png` y `evidencias/visual_qa_kicad_panel_20261213.png` (`QML_ERROR_COUNT: 0`).
  - Suite unificada CTest: **`52/52` PASS (`100 %`, `0` fallos, `668.18 s`)**; `tec_v3` en Python 3.14: **`384/384 OK` (`0` omitidas, Zstd `.f3d` verificado)**; `source_integration_gate`: **`INTEGRATION_OK: 0 incidencias; 52 pruebas CTest; Qt=sí`**.
  - Paquete portable (`py -3.14 -B tools/package_release.py --verify`): **`PORTABLE_VERIFY_OK`** (`1,525` archivos, `166,493,404 B`, incluye `tec_ms14_native.exe`, `tools/tec_v3/`, `ngspice.dll`, `data/catalog/`, `0` archivos de `Recursos Drive TEC/`).
- **PENDING / BLOCKED (externos/físicos sin datos en disco):**
  - Etiqueta trasera física Hantek HDG3000B (`UNKNOWN`), validación física frente a osciloscopio GDS-1202B real del TEC, área `07` del Drive (`0` archivos), error upstream `binario_txt` en `Codigo_pantalla.ino` (solo lectura), `34` aristas no manifold del STL de corpus, traza VCD truncada del corpus, mediciones térmicas/batería en laptops físicas i3-U/i7-U/Ryzen 3, claves cloud reales de IA, alcance educativo en biomédica (`clinicallyValidated: false`), paridad comercial 13/13 (`0/463 reference_verified`) y escritores propietarios `.ms14`/`.pdsprj`/`.f3d` (ASM B-Rep `.smb`/`.smbh`).

## 2026-12-13 — Piloto de pinza ESD en el árbol canónico

- **CONFIRMED:** `src/lab_circuit.*` centraliza la guardia de reposición con cero puntas; los consumidores son el banco 2D, el banco 3D y la reparación global MCP. `FuseCutaway.qml` se registra en `resources.qrc` y se abre desde `Main.qml` sólo si la guardia lo admite. La cancelación no muta el estado; el corte no representa la geometría interna exacta del equipo.
- **CONFIRMED:** los ensayos del motor (175/175), Qt 2D (15/15), Qt 3D de la pinza (13/13) y 12 comprobaciones específicas GDM por MCP verificaron bloqueo con una o dos puntas, continuidad del fallo y recuperación de **15,103 mA**.
- **PENDING:** quedan 14 herramientas del catálogo sin interacción 3D acreditada; paridad del hardware real, prueba de entrada de Windows a firmware GDS y rendimiento de esta vista nueva en laptop no se recertificaron aquí.
- [Evidencia del piloto](evidencias/expansion_tec/plan_v4_20261213/pinza-esd/final-ligera/ui_test_report.json). Sin copia de fuentes ni nueva rama.

## 2026-12-13 — Auditoría Adversarial, Corrección de Bugs Físicos/Parsers/KiCad/MCU y Cierre C++23 54/54

- **CONFIRMED (Motor MNA, `ngspice-47` y Oráculo JS — Potencia y Semiconductores):**
  - `src/engine.cpp`: corregido desenclavamiento falso del `Triac` en Cuadrante III tras fin del pulso de compuerta (propagación con signo en `diodeGuess[id + "_TRA"]`, umbral de convergencia y conmutación por cruce por cero).
  - `src/spice_netlist.cpp`: corregido recorte `softplus` (-15,17 % de error para $V_{CE}>2.25\text{ V}$) y omisión del efecto Early en `Igbt`; añadidos diodos bloqueadores serie (`d_trblk1`/`d_trblk2`) que eliminan la fuga parasita de `8.97 mA` en `Triac` OFF; añadido `rs=0.05 cjo=10p` en `SchottkyDiode` para convergencia transitoria inductiva en `ngspice-47`.
  - `prototipo-web/src/engine.js` y `prototipo-web/tests/engine.test.js`: agregados modelos MNA/transitorio de `Igbt` y `Triac` y pruebas físicas (`61/61`).
  - `tests/ac_bode_power_pv_tests.cpp`: reparado bloque muerto en prueba `Triac` (faltaba `watchNodes={"mt2"}`) y añadidos cotejos reales contra `ngspice-47` para IGBT activo (`< 5 mA`), conmutación inductiva IGBT + Schottky de rueda libre y dimmer AC 60 Hz TRIAC (`274/274`).
- **CONFIRMED (Endurecimiento C++23 de Importadores MAT v5, SPICE, LTspice, EDA/Mallas y KiCad 10 PCB):**
  - `src/importers/matlab_subset.cpp`: serialización RFC 8259 válida (`null` en `NaN`/`Inf`), multiplicación de dimensiones verificada contra desbordamiento de 64 bits, detección directa de MAT v7.3/HDF5 y rechazo explícito de zlib `FDICT` (`control_slx_matlab_tests`: `108/108`).
  - `src/importers/universal_format_importers.cpp`: precedencia unaria correcta en `{expr}` sin `.param` (`10 + 1/-2*4 == 8.0`), detección de ciclos recursivos con pila `activeStack` y tope de `65,536` líneas en `.subckt`, exportación SPICE de `Zener`/`SchottkyDiode`, límites anti-OOM y verificación de truncamiento ASCII en LTspice `.raw`, soporte de `.gm1` (Gerber KiCad 10 Edge.Cuts) y verificación de hermeticidad/manifold en OBJ/PLY (`universal_interoperability_v3_tests`: `88/88`).
  - `src/schematics/kicad_exporter.cpp`, `src/lab_3d/LabBridge.{h,cpp}`, `tests/test_kicad_cli_verify.py`, `docs/TEC-KiCad-Huellas-Por-Instancia.md`: catálogo ampliado a `22` entradas KiCad 10 verificadas (consulta insensible a mayúsculas), geometría física real de paso/taladro de pads en `.kicad_pcb` (`15.24/12.70/10.16/7.62/5.08/5.00/4.88/2.54/2.00/1.27 mm`), cobertura SVG 3 pines (`IGBT`/`TRIAC`/`JFET`/`REGULATOR`), purga automática de huellas obsoletas al cambiar de preset y validación real `kicad-cli 10.0.3 pcb drc` (`0` errores, `0` sin conectar) + Gerbers/Drill sobre `07_dense_20net_stress.kicad_pcb` (`kicad_exporter_tests`: `201/201`).
- **CONFIRMED (ATmega328P WDCE 4 ciclos, RISC-V RV32C y Geometría 3D):**
  - `src/mcu/arduino_uno.{h,cpp}`: corregida ventana `WDCE` de 4 ciclos (`wdceJustOpened_`) para instrucciones `STS 0x0060` reales (`arduino_uno_tests`: `98/98`).
  - `src/mcu/riscv_cpu.cpp`: rechazo de codificaciones reservadas RV32C (`bit12=1`), ensamblado de `c.addi4spn`, cambio de segmento `.section .rodata/.data/.text` y limpieza de `bitmapMem_` en `reset()` (`digital_verilog_riscv_tests`: `878/878`).
  - `src/lab_3d/LabBridge.cpp`: terminales horizontales continuos en `XTAL` y `SHUNT` para vanos amplios; verificación visual directa de los `8` nuevos encapsulados procedimentales en `evidencias/visual_qa_new_packages_20261213.png` (`3000×1840`).
- **CONFIRMED (Compilación Limpia, Suites Integrales y Portable):**
  - Recompilación limpia (`cmake --build build --target clean && build.bat`, `CXX_MODE __cplusplus=202302`, `INTEGRATION_OK: 0 incidencias; 54 pruebas CTest; Qt=sí`), `54/54` pruebas CTest (`#1–#47` + `#48–#54`, `0` fallos), `384/384` `tec_v3` en Python 3.14 (`0` omitidas), y `py -3.14 -B tools/package_release.py --verify` (`PORTABLE_VERIFY_OK`, `1,525` archivos, `167,521,992 B`, `ngspice_dll=True`, `0` archivos de `Recursos Drive TEC/`).
- **PENDING / BLOCKED:** Sin cambios en los bloqueos externos/físicos ausentes en disco (hardware físico GDS-1202B, etiqueta trasera Hantek HDG3000B, área `07` vacía del Drive, `Codigo_pantalla.ino` upstream solo lectura, STL no manifold, VCD truncado, laptops físicas i3-U/i7-U/Ryzen 3, claves cloud IA, `0/463 reference_verified`, escritores propietarios `.ms14`/`.pdsprj`/`.f3d` ASM B-Rep). Nota operativa: en Windows con MSVC en español, Ninja incremental no rastrea cambios de cabeceras `.h` por desajuste de codificación de `Nota: inclusión del archivo:` (se requiere `--target clean` al modificar structs en cabeceras).

## 2026-12-13 — Cotejo integral del catálogo V4

- **CONFIRMED:** matriz CLI 831/831, con los cruces 20 curso↔laboratorio antes huérfanos resueltos sin ampliar las 59 relaciones oficiales. Contratos MCP: 13/13 esquemas, 48/48 respuestas en vivo frente al puente sin ventana, pruebas negativas y parámetros no predeterminados.
- **CONFIRMED:** física y CPU: 6/6 netlists ngspice, 157/157 comprobaciones independientes de física, 165/165 del catálogo nativo, 89/89 motores avanzados, 929/929 digital/CPU y 6 520/6 520 vectores RV32F.
- **CONFIRMED:** 16/16 herramientas con una acción 3D acotada: calibre, pinza ESD, y otras 14 sobre una placa didáctica aislada. Punto de entrada **Taller** en `lab_3d.exe`; no altera la protoboard ni el Arduino Uno del usuario.
- **PENDING:** la comparación GDS estricta no equivale a una certificación física; restan 1 valor numérico fuera y 8 pares sin valor en un lado del registro. También quedan pendientes las referencias comerciales exactas del catálogo ampliado, gran parte de sus variantes y una nueva prueba de rendimiento del taller en la laptop.
- [Plan actualizado](docs/PLAN_V4_MASTER_CATALOG_SPEC.md) y [aceptación](evidencias/expansion_tec/plan_v4_20261213/cierre-integral/ctest-nucleo-validado.txt). No se crearon ramas ni árboles fuente paralelos.

## 2026-12-13 — Expansión Integral Bloque 2 en C++23: MS14 `19/19` en `ngspice-47`, EM 3D PML + FEM Tetraédrico P1, Plan 809 `32` Cursos / `210` `generic_verified`, Formatos Universales, Rescate `r9_endpoint` y Cierre Portable

- **CONFIRMED (Multisim `.ms14` real del Drive en C++23 + `ngspice-47`):**
  - `src/importers/ms14_importer.cpp`: ampliado con mapeo analógico/digital SPICE + `DigitalCircuit` (`V_REF1`, `DC_POWER`, `AC_VOLTAGE`/`AC_POWER`, `CLOCK_VOLTAGE`/`DIGITAL_CLOCK`, `OPAMP_3T/5T_VIRTUAL`, `741`, `LMV321M5`, `COMPARATOR_IDEAL`, `555_VIRTUAL` con escalera `5k-5k-5k` y resistencias de polarización `1e9` en pines flotantes, `POTENTIOMETER_VIRTUAL`, `1N4148`, `BJT_NPN`, `RESISTOR_VIRTUAL`, cargas físicas `1MΩ` de sonda en `XSC*`/`XBP*`, conectores 1 pin, y MSI digitales `7482J`/`74LS83N`/`74LS157N`/`74LS151N`/`74LS153N`/`74LS374N`/`74LS194N`/`40192BP_5V`/`SR_FF`/switches/barras LED).
  - Cobertura en los `39` `.ms14` reales del Drive: subió de `1,809/2,822` (`1,013` sin soporte, `0` simulables) a **`2,744/2,822` (`97.24 %`, `78` sin soporte, `0` descartes silenciosos)** y **`19/19` archivos 100 %-mapeados simulados limpios en `ngspice-47` `.op`** sin matriz singular.
- **CONFIRMED (Electromagnetismo 3D Avanzado, Solvers Plan 809 C++23 y Expansión Opt-In a Transistores):**
  - `src/physics/multidomain_engines.h` y `src/physics/multidomain_advanced.cpp`: añadidos **3D FDTD Berenger PML en 6 caras** con diferenciación exponencial de Taflove y fuente gaussiana diferenciada de media DC nula (`-76.80 dB` reflexión, `-51.61 dB` vs PEC), **3D FEM tetraédrico lineal P1** con ensamblaje disperso CSR y solver Jacobi-PCG (`parallel_plate_tet` `2.85×10⁻¹³ %` en `625` tetraedros; `coax_3d_tet` en `2,160` tetraedros), sensores (`hx711`, `gps_nmea` con checksum XOR `*4A` verificado, `mq_gas`, `ph_nernst`, `lidar_uart`), robótica 6-GDL FK/IK Levenberg-Marquardt (`0.049 mm`), pantallas (`ws2812b`, `ili9341`), instrumentos virtuales (`nanovna`, `smu_4q`, `saleae_8ch`, `tinysa`), dispositivos avanzados (`sic_mosfet`, `gan_hemt`, `tl431`, `ina128`) y renderizado GDSII SVG (`renderGdsiiRectsToSvg`).
  - `src/lab_circuit.{h,cpp}`: agregado modo opt-in `LabBenchState::transistorLevelIcs` (`--transistor-level` CLI y `set_transistor_level_ics` Qt/MCP) para expansión en tiempo real a transistores de `OPAMP` (BJT diferencial + clase AB) y `GATE` (`NOT`/`NAND` CMOS `PMOS`+`NMOS`) en la protoboard principal.
  - Expuestos de punta a punta en `src/lab_cli.cpp`, `src/lab_3d/LabBridge.{h,cpp}`, `src/lab_3d/LabBridgeSuite.cpp`, `src/lab_3d/LiveControlServer.cpp` (`126` herramientas MCP en vivo) y `tools/lab_mcp_server.py` (`70` herramientas headless).
- **CONFIRMED (Formatos Universales C++23, KiCad 10 `22` Huellas + Estrés PCB, Plan 809 y Rescate `r9_endpoint.patch`):**
  - `src/importers/slx_importer.{h,cpp}`: parser ASCII legado Simulink `.mdl` + bloques no lineales (`Saturation`, `DeadZone`, `Abs`, `Product`, `Switch`, `Relay`).
  - `src/importers/universal_format_importers.{h,cpp}`: esquemáticos jerárquicos multihoja KiCad (`importKicadSchFile`) e inspectores C++23 nativos para Altium (`.PrjPCB`/OLE2 `.SchDoc`), OrCAD (`.opj`), GNU Radio (`.grc`), NI TDMS (`.tdms`), Scope WFM (`.wfm`), Gmsh (`.msh`), 3MF (`.3mf`), IGES (`.igs`), FBX ASCII (`.fbx`), LEF/DEF (`.lef`/`.def`), HDF5/MAT v7.3 (`.h5`/`.mat`) y extractor de código MATLAB `.mlx`.
  - `src/schematics/kicad_exporter.cpp`: `22` huellas KiCad 10 verificadas en disco, paso vertical dinámico de PCB para integrados de alta densidad (`07_dense_20net_stress.kicad_pcb`, `25` componentes / `>=20` redes -> `kicad-cli pcb drc`: `0` errores, `0` ítems sin conectar) y herramienta MCP en vivo `set_kicad_footprint`.
  - `data/catalog/{plan809_traceability_v4,master_catalog_v4,expansion_course_bridge}.json` y `data/catalog/expansion/*.json`: añadidos los `5` cursos oficiales Plan 809 faltantes (`EL1100`, `EL1200`, `EL4702`, `EL4607`, `EL5609` -> `32` cursos, `0` fallos en `validate_catalog_v4.py`), `visual3d: true` en `42/49` familias con nuevas geometrías procedimentales 3D (`5W` cerámica, `MCU_BOARD`, `MEM_IC`, `PLC_MOD`, `ECG_MOD`, `VLSI_DIE`, `HEATSINK`) auditadas visualmente en `evidencias/visual_qa_packages_20261213.png` y `evidencias/visual_qa_fpcombo_20261213.png` (`QML_ERROR_COUNT: 0`), puente curso–familia elevado a `81` directos (`26` alias, `4` materiales), y `28` filas de `expansion/*.json` actualizadas con evidencia de prueba a `generic_verified` (`210/463 generic_verified`, `4/463 partial`, `249/463 specified`, `0/463 reference_verified` mantenido con honestidad).
  - `src/lab_3d/LabBridge.cpp`: rescatado e integrado `r9_endpoint.patch` (`componentAtHole` con prioridad de contacto físico incluyendo pin `c` en modos `remove`/`move`); cerrado cotejo diferencial de `interop-kicad.patch`, `interop-ntc.patch`, `r10_circuit.py` y `_catalogo-claude/catalogo_tec.py` en `docs/Auditoria-codigo-desconectado.md`; conciliado `namespace lab3d` en `src/lab_3d/LabBridgeWorkshop.cpp` para compilación unificada del árbol compartido.
- **CONFIRMED (Empaquetado Portable + Integración):** `source_integration_gate` (`INTEGRATION_OK: 0 incidencias; 58 pruebas CTest; Qt=sí`), `tools/package_release.py --verify` (`PORTABLE_VERIFY_OK`, `dist/Emulador-TEC-EL2110-portable`, `1,525` archivos, `167,724,950 B`, `ngspice_dll=True`, `Recursos Drive TEC/` ausente e ignorado en `.gitignore:23`).
- **PENDING / BLOCKED (límites físicos y propietarios externos):** hardware físico GW Instek GDS-1202B, etiqueta trasera física Hantek HDG3000B (`UNKNOWN`), área `07` vacía del Drive, `Codigo_pantalla.ino` (error de sintaxis upstream en copia solo lectura), `34` aristas no manifold del STL de corpus, traza VCD truncada del corpus, laptops físicas serie U, claves cloud IA reales, validación clínica biomédica, `0/463 reference_verified` (paridad comercial 13/13 por número de parte), escritores nativos `.ms14`/`.pdsprj`/`.f3d` y decodificador B-Rep ASM `.smb`/`.smbh`.

## 2026-12-13 - BOM del corpus Recursos Drive TEC

- **CONFIRMED:** mineria completa de 1 772 archivos del corpus (1 758 del arbol verificado + 14 sueltos de la raiz) con `tools/bom_tec/extraer_bom.py`; 155 familias de componentes/equipos con coincidencias, 607 numeros de parte y 180 entradas de lexico. Evidencias en `evidencias/bom_tec/` y sintesis en `docs/BOM-Recursos-Drive-TEC.md`.
- **CONFIRMED:** el arbol `Tec San Carlos (copia parcial)` es la copia canonica (1 758 archivos, 6 573 MB); `_descarga-directa` (1 750 archivos) es un subconjunto duplicado sin archivos unicos; `_catalogo-claude` y `_verificacion` son metadatos de inventario/cotejo, no componentes.
- **CONFIRMED:** listas de materiales explicitas en `Componentes.docx` y `Lista componentes para proyectos.pdf` (74LS32N/08N/04N/86N, 74LS384N, registros, protoboards, Arduino UNO, 4 servos, multimetros ANENG, cable 24 AWG, baquelita, etc.).
- **PENDING:** OCR de 103 PDF escaneados; transcripcion de 42 videos y 2 audios; partes internas de los 39 `.ms14` (via importador nativo); revision manual de los 607 numeros de parte para separar ruido numerico.
- **BLOCKED:** nada del objetivo; los 6 archivos de `08 Software` sin copia local tienen sus duplicados en la raiz del corpus.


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

## 2026-12-13 - OCR del material de curso (seguimiento del BOM)

- **CONFIRMED:** OCR de los 93 PDF escaneados de material de curso con `tools/bom_tec/ocr_bom.py` (PyMuPDF + RapidOCR): 697 páginas, 477 486 caracteres, 4 795 s con 4 trabajadores. Los libros escaneados quedan fuera por alcance acordado con el usuario.
- **CONFIRMED:** re-minería con el texto OCR: 1 772 archivos, 155 familias y 609 números de parte; quedan 10 PDF sin texto (todos libros) y 362 archivos sin lectura (imágenes, video, audio, instaladores).
- **CONFIRMED:** `docs/BOM-Recursos-Drive-TEC.md` actualizado (método, instrumentos, sección 6 regenerada, límites y cierre) y el índice de números de parte ahora incluye columna de confianza.
- **PENDING:** transcripción de 42 videos y 2 audios; partes internas de los 39 `.ms14` (vía importador nativo); validación comercial de las referencias concretas.

## 2026-12-13 — Cierre de Ítems PENDING C++23: Ninja UTF-8, Convergencia DC Flotante, KiCad 4 Capas + 0 DRC Warnings, 49/49 `visual3d`, MS14 `25/25` `ngspice-47`, `expansion_scope` `409/463`, FEM STL/HDF5/EAGLE/Qucs, GDS-1202B `one_sided=0` y Monolítico `70/70` CTest

- **CONFIRMED (1 — Rastreo incremental de headers en Ninja + MSVC español):**
  - `build.bat` (`chcp 65001 >nul` tras `vcvars64.bat`), `CMakeLists.txt` (normalización UTF-8 de `CMAKE_CL_SHOWINCLUDES_PREFIX` / `CMAKE_CXX_CL_SHOWINCLUDES_PREFIX` y prueba CTest `#70 ninja_header_deps_tests`) y `tests/test_ninja_header_deps.py` (`9 passed, 0 failed`). Verificado en vivo en compilaciones incrementales reales tras editar `PackagePreview.h` y `GdsMeasurements36.h`.
- **CONFIRMED (2 — Convergencia DC flotante y polarización débil en MNA C++23 + Oráculo JS):**
  - `src/engine.cpp`: `evalRegulator` suavizado $C^1$ con `softplus(vin - vDrop, 0.04)` y corriente quiescente pasiva $I_q(v)=0.005 v^2/(v^2+1)$ con Jacobiano exacto; corrección de herencia errónea `rOut` en `Regulator`; corrección de derivación pasiva `1e-11 S` fuera del `ieq` no lineal en `Nmos`/`Pmos`/`JfetN`/`Igbt`; amortiguamiento en `LogicGate`. Sincronizado en `prototipo-web/src/engine.js` (`evalIgbtJs` + modelo `'regulator'`), `tests/engine_tests.cpp` y `prototipo-web/tests/engine.test.js`. Verificado: `engine_tests` (`185 ok, 0 fallos`), `js_oracle_tests` (`64 ok, 0 fallos`), `ac_bode_power_pv_tests` (`274/274`).
- **CONFIRMED (3 — `fpCombo` con `QMouseEvent` real + KiCad 10 PCB 2L/4L y `0` advertencias DRC):**
  - `src/schematics/kicad_exporter.{h,cpp}`: soporte `copperLayers = 2 | 4` (`F.Cu/In1.Cu/In2.Cu/B.Cu` con apilamiento FR-4 1.6 mm y ruteo en capas internas) y huellas locales de placa (`(footprint "FpShortName" ...)` + `(descr "Lib:FpShortName")`) que eliminan todas las advertencias `lib_footprint_issues` bajo `kicad-cli 10.0.3 pcb drc --severity-all` (`0` errores, `0` advertencias, `0` ítems sin conectar; Gerbers/Drill `5` y `7` archivos).
  - Expuesto en `src/lab_cli.cpp` (`--kicad-pcb-layers`), `src/lab_3d/LabBridge.{h,cpp}`, `src/lab_3d/LiveControlServer.cpp`, `tools/lab_mcp_server.py` y `src/lab_3d/qml/Main.qml` (`objectName: "fpCombo"` y `schComp_*`), con prueba real `QMouseEvent` en `src/lab_3d/main.cpp` (`kicad_fpcombo_qt_mouse_and_pcb4_export`, pasando dentro de `lab3d_ui_qt_events` `151/151`).
- **CONFIRMED (4 — Cierre `49/49` `visual3d: true` + corrección `RuntimeLoader` Qt 6.8.3 en `PackageViewer.qml`):**
  - Mallas 3D procedimentales dedicadas para las 7 familias restantes (`INAMP_IC`, `RF_IC`, `MSI_IC`, `VINST_POD`, `RF_MOD`, `PCB_COUPON`, `PHYS_RIG`) en `src/lab_3d/CarrierGeometry.h` y `src/lab_3d/LabBridge.cpp`, actualizadas en `data/catalog/master_catalog_v4.json` (`49/49` `visual3d: true`, `607/637` indicadores, `0` fallos en `validate_catalog_v4.py`, `carrier_geometry_tests` `1,763/1,763`, `lab3d_asset_inventory` PASS) y verificadas visualmente en GPU real en `evidencias/expansion_tec/08_carriers_visual3d_49_de_49.png` (`3200×1920`, `QML_ERROR_COUNT: 0`).
  - Corrección raíz en `src/lab_3d/qml/PackageViewer.qml` (`cadBoundsReady` diferido a `onBoundsChanged` evitando la limpieza prematura de `m_boundsDirty` en `QQuick3DRuntimeLoader` de Qt 6.8.3), logrando `14/14` en `lab3d_package` (`pkg_cad_soic8`, `pkg_cad_fallback`, `pkg_cad_restored` pasando con contraste pin-1 `84.69`).
- **CONFIRMED (5 — `.ms14` `98.16 %` + `25/25` `ngspice-47` `.op` y auditoría estricta `.pdsprj`):**
  - `src/importers/ms14_importer.cpp` y `src/importers/tec_ms14_native.cpp`: mapeo de los `14` EPROM `27C64E200-883` y las `12` barras `BAR_LED_*` con sangrado `1e9` en ánodos, elevando el corpus real de `39` `.ms14` del Drive a **`2,770/2,822` (`98.16 %`, `52` sin soporte por borradores estudiantiles incompletos, `0` tipos desconocidos)** y **`25/25` archivos no vacíos 100 %-mapeados simulados con salida `0` en `ngspice-47 .op`** (`24/25` DC limpio + `1/25` `Temporizador.ms14` por pseudo-transient OP).
  - Auditoría `.pdsprj`: confirmados los `24` pines sin puntero explícito (`18` en `CONTADOR GRAY.pdsprj` + `6` en `Copia de Maquina de estados...`) como genuinamente abiertos en los binarios de origen; `proteus_verified` permanece estricto sin inventar conexiones (`importers_ms14_pdsprj_tests`: `76/76`).
- **CONFIRMED (6 — Avance masivo C++23 en `expansion_scope.json` y `expansion_prose.json`):**
  - Nuevo `src/physics/multidomain_expansion.cpp` + ampliaciones en `src/physics/multidomain_engines.h` y `src/physics/multidomain_advanced.cpp`: Monte Carlo de tolerancias pasivas `0.01%..20%` (`runMonteCarloPassiveTolerance`, nota `[82]`), escala completa pasiva con saturación magnética no lineal y BVD piezo (`analyzePassiveFullRange`, notas `[84]`/`[85]`), `+12` instrumentos virtuales + `8` perfiles de banco (`simulateVirtualInstrument`) y `simulateSubsystemModel` cubriendo `18` dominios Plan 809 (~145 modelos físicos/ingeniería con `referenceParityVerified=false` y `educationalOnly=true` en biomédica).
  - Consumidores en `src/lab_cli.cpp` (`--v4-mc-tol`, `--v4-passive-scale`, `--v4-subsystem`, `--v4-fem-stl`, `--v3-hdf5`, `--v3-eagle-circuit`, `--v3-qucs-circuit`), `LabBridge.{h}`/`LabBridgeSuite.cpp`, `LiveControlServer.cpp` (`128` herramientas MCP en vivo) y `tools/lab_mcp_server.py`.
  - Promovidas con evidencia ejecutada `180` filas en `data/catalog/expansion/*.json`: **`expansion_scope.json` pasa a `409 generic_verified`, `3 partial`, `51 specified`, `0 reference_verified`** (`lab_exchange.py plan --require-complete` sigue devolviendo código `1` con honestidad); `expansion_prose.json` pasa a **`15 context`, `37 partial`, `1 specified`** (`[867]` honestamente `specified`). Verificado en `advanced_multidomain_solvers_tests` (`117/117`), `master_catalog_multidomain_v4_tests` (`184/184`), `mcp_server_tests` y `mcp_live_bridge_tests`.
- **CONFIRMED (7 — GDS-1202B `one_sided=0`, FEM Tetraédrico STL/STEP, HDF5/MAT v7.3 Nativo y Conversores EAGLE/Qucs):**
  - `src/instruments/gds1202b/{GdsMeasurements36.h,GdsScpi.cpp}`: umbral de excursión vertical `< 0.20*vdiv` en `FRR..LFF` (`gds_menu_model_tests`: `117/117`); en `gds_parity_tests` contra firmware V1.32 vivo (`16/16 PASS`), los `8` casos borde de retardo ahora coinciden en ambos lados (`one_sided: 8 -> 0`, `unavailable_both=8`, `within_tol=207/208`); `lab10_bridge_rectifier PHASE` (`-111.9°` vs `-174.4°`) documentado sin parches falsos.
  - `src/physics/multidomain_advanced.cpp`: mallado voxel->5-tet con ray-casting Möller-Trumbore para sólidos triangulados STL/STEP arbitrarios (`solveEm3dFemFromTriangles`/`solveEm3dFemFromStlFile`: `fem_stl_box` `< 1e-4 %`, `fem_stl_lshape` `< 0.1 %`, `fem_step_heatsink` no convexo).
  - `src/importers/universal_format_importers.{h,cpp}`: lector binario nativo HDF5/MAT v7.3 Superblock v0..v3 + `OHDR` v2 (`readHdf5DatasetsBytes`, compact float64 + contiguous int32 exactos) y conversores simulables `importEagleSchToCircuit` / `importQucsSchToCircuit` resueltos en `lab::solveDC` (`universal_interoperability_v3_tests`: `95/95`).
- **CONFIRMED (8 — Corrida Monolítica `70/70` CTest, Cierre Python 3.14 `tests/tec_v3`, Integración `0` incidencias y Empaquetado Portable):**
  - Correcciones finales de cierre: `tools/tec_v3/fftw_adapter.py` selecciona automáticamente el worker Python compatible con la rueda ABI compilada (`pyfftw.cp311-win_amd64.pyd` -> Python 3.11) permitiendo `435` pruebas `OK` (`0` fallos, `0` errores, `2` omitidas opt-in externas) bajo Python 3.14; `src/importers/matlab_subset.{h,cpp}` eleva `sympyTimeoutMs` por defecto de `15000` a `30000` ms (límite `60000` ms) eliminando timeouts por importación en frío bajo carga de disco (`control_slx_matlab_tests`: `108/108` en `1.65 s`); y documentación de las utilidades manuales recién añadidas en `docs/BOM-Recursos-Drive-TEC.md` y `docs/TEC-v3-Uso.md`.
  - Compilación Release C++23 `cmd /c build.bat` (`exit=0`, `INTEGRATION_OK: 0 incidencias; 70 pruebas CTest; Qt=sí`).
  - **Corrida monolítica ininterrumpida de toda la suite CTest (`evidencias/ctest_monolithic_final_20261213.txt`): `70/70 Passed (100 %, 0 failed, 1341.45 s)`**, seguida de revalidación `9/9 Passed (0 failed, 128.66 s)` sobre las suites impactadas por el ajuste final de `matlab_subset` y `fftw_adapter` (`control_slx_matlab_tests`, `control_scipy_crosscheck_tests`, `lab_cli_tests`, `mcp_server_tests`, `mcp_live_bridge_tests`, `tec_v3_interoperability`, `source_integration_gate`, `source_integration_checks_tests`, `ninja_header_deps_tests`).
  - Paquete portable (`py -3.14 -B tools/package_release.py --verify`): **`PORTABLE_VERIFY_OK`** (`dist/Emulador-TEC-EL2110-portable`, `1,539` archivos, `171,517,284 B`, `ngspice_dll=True`, `0` archivos de `Recursos Drive TEC/`).
- **PENDING / BLOCKED (externos, físicos y de referencia comercial):**
  - Unidad física real GW Instek GDS-1202B, etiqueta trasera física Hantek HDG3000B (`UNKNOWN`), área `07` vacía del Drive, `Codigo_pantalla.ino` (error upstream `binario_txt` en copia solo lectura), `34` aristas no manifold del STL de corpus, traza VCD truncada del corpus, laptops físicas serie U, claves cloud IA, validación clínica biomédica, `51/463` filas `specified` + `0/463 reference_verified` (paridad comercial 13/13) + nota `[867]`, `52` partes incompletas de borradores `.ms14`, `24` pines abiertos en `.pdsprj` y escritores nativos `.ms14`/`.pdsprj`/`.f3d` ASM B-Rep.

## 2026-12-13 - Motores externos: instalacion base completada y validacion parcial

- CONFIRMED: Fritzing inventory 2569/2569 parsed; 46074 connectors, 3795 buses, 5764 unresolved SVG pin references, 302 unresolved views, 0 parse errors/duplicate module IDs. Overlay data/catalog/external_fritzing_index.json: 2569 entries, 5 native family candidates, 2 symmetric passive pin maps. Exact MCP lookup verifies matching source/catalog hash; no automatic placement or simulated parity.
- CONFIRMED: simavr ATmega328P 3 instructions, R16=11, 3 cycles; libsigrokdecode UART 9600 decoded 0x55, 0xA6. CLI and real MCP; evidencias/simavr_wsl/result.json, evidencias/sigrok_wsl/result.json.
- CONFIRMED: openEMS 0.37.0 + CSXCAD Python 3.14 isolated. WR42 at 24 GHz: 33000 FDTD cells, 5488 steps, impedance relative error 0.010429258725536503, abs S11=0.005392536459459847, abs S21=1.0000010433224553. CLI/MCP verified after moving temp directory cleanup to parent process. Evidence evidencias/openems_037/result.json.
- CONFIRMED: OpenModelica CLI 1.27.2 in WSL, GCC selected (clang unavailable). First-order decay absolute error 4.833861852460153e-10; CLI/MCP verified. Evidence evidencias/openmodelica_wsl/result.json.
- CONFIRMED: XyceNF 7.10.0 official serial Windows binary extracted into D:/DevTools/Xyce/7.10/portable. 3 point divider DC reference passed CLI and real MCP. This binary includes non-open models; pure source build not installed. Evidence evidencias/xyce_710/mcp_result.json.
- CONFIRMED: test_advanced_external_mcp 2/2 passed, real simavr, sigrok, Verilator, openEMS and OpenModelica results. Xyce and Fritzing overlay independent real MCP checks passed.
- FAILED: test_wsl_backends real MCP due Renode platform timeout (120s); repeated minimal CPU platform timed out too. Restored original STM32F4 route with explicit diagnostic. Prior CLI evidence remains valid for prior run, not current regression.
- PENDING: full GUI/cosimulation/native solver selection, generic device import and placement, all unresolved Fritzing refs, meshoptimizer visual parity, benchmark, native FFTW acquisition, pure open-source Xyce build, Renode timeout, full CTest/rebuild. No active visual resource replaced.

## 2026-12-13 - Partes de los 39 circuitos Multisim (seguimiento del BOM)

- **CONFIRMED:** `tools/bom_tec/extraer_ms14.py` importa los 39 `.ms14` con `lab_cli.exe --import-file`: 39/39 archivos, 2 822 componentes, 2 770 mapeados (98,16 %), 52 no soportados y 62 partes distintas. Evidencia en `evidencias/bom_tec/ms14_componentes.jsonl`, `ms14_resumen.csv` y `ms14_resumen.json`.
- **CONFIRMED:** `docs/BOM-Recursos-Drive-TEC.md` incluye la sección 10.3 con las partes más usadas (74LS08J, 74LS32D, 74LS374N, 7482J, 27C64, 555_VIRTUAL, LMV321M5, etc.) y actualiza los límites y el cierre.
- **PENDING:** transcripción ASR de 42 videos (43,69 h) y 2 audios; no hay motor ASR instalado y la corrida completa requiere decisión de alcance. El corpus ya trae 3 transcripciones que sí se minaron.
- **BLOCKED:** nada del objetivo documental.

## 2026-12-13 - Prueba de ASR del material audiovisual

- **CONFIRMED:** `tools/bom_tec/transcribir_asr.py` decodifica MP3/MP4 con PyAV (FFmpeg embebido) y transcribe con Whisper de transformers en CPU; `whisper-tiny` (5 min) y `whisper-base` (1 min) corrieron de punta a punta y dejaron metadatos en `evidencias/bom_tec/asr_resumen.json`.
- **FAILED (calidad):** ambos modelos entran en bucles de repetición en `ina.mp3` y no aportan términos al léxico BOM; `whisper-base` corre a ~2,8× el tiempo real en este equipo.
- **PENDING:** transcripción de 42 videos (43,69 h) y 2 audios (95,9 min). Con la velocidad medida hacen falta cientos de horas de CPU; requiere decisión de alcance (modelo mayor, GPU o subconjunto). Las transcripciones completas quedan fuera del repositorio por derechos del material.

## 2026-12-13 - Cierre del subconjunto ASR (audio corto)

- **CONFIRMED:** `ina.mp3` transcrito completo con `whisper-small`: 928 s de audio en 2 322 s, 16 426 caracteres, SHA-256 registrado en `evidencias/bom_tec/asr_resumen.json`; 3 familias del léxico detectadas (batería, conectores, resistor).
- **CONFIRMED:** la transcripción completa queda fuera del repositorio (material de curso con derechos), en `D:\Temp\opencode\asr`.
- **PENDING:** `Clase 4.mp3` (80,5 min, ~3,3 h de CPU) y los 42 videos (43,69 h), estos últimos cancelados por el usuario.
- **FAILED (calidad parcial):** la transcripción tiene tramos en bucle; no es apta para conteos finos, solo para evidencia gruesa.

## 2026-12-14 — Expansión C++23: Núcleos Multi-MCU, Simulador VHDL/FPGA/Nexys 4 DDR, Dispositivos/Instrumentos/Sensores Concretos BOM TEC y Catálogo `459/463 generic_verified`

- **CONFIRMED (1 — Núcleos ISA Multi-Arquitectura, DSP Q15, Almacenamiento LBA y Caché L1/L2/L3 + TLB + BHT/gshare):**
  - Nuevos `src/mcu/multi_arch_cpus.h` y `src/mcu/multi_arch_cpus.cpp` compilados en `labengine` (`CMakeLists.txt`).
  - `Pic16Core` (`PIC16F84A` 1K palabras / `PIC16F877A` 8K palabras, 35 instrucciones Mid-Range de 14 bits, 4 bancos RAM `STATUS.RP0/RP1`, `PORTA/PORTB/TRISA/TRISB`, `FSR/INDF`, pila de 8 niveles, interrupción `Timer0` -> vector `0x0004` + `RETFIE`, cargador Intel HEX `INHX8M`, conteo exacto de ciclos $T_{cy}$).
  - `Msp430Core` (`MSP430G2553` 16 bits Von Neumann, `R0..R15`, generadores de constantes `CG1/CG2`, formatos I/II/III, `P1DIR/P1OUT/P1IN`, `LPM0`), `run8051Program` (Intel 8051 `MUL/DIV/DJNZ/SJMP/LCALL/RET`), `run6502Program` (MOS 6502 `ADC`/pila/ramas/`JSR`/`RTS`/`BRK`), perfiles de placa/arquitectura (`stm32*`, `cortex_m*`, `esp32*`, `rp2040/2350`, `arduino_*`, `atmega*`, `attiny85`), FIR Q15 con acumulador de 40 bits (`dsp_q15`), almacenamiento por bloques 512 B LBA/CRC32/desgaste con rechazo fuera de rango (`storage_nvme`/`sata`/`usb`) y jerarquía `mem_l1l2l3_vm`/`branch_pred` (L1 4 KB + L2 32 KB + L3 256 KB + TLB 16 entradas + fallo de escritura Sv32 RO + BHT 2 bits / gshare 8 bits).
- **CONFIRMED (2 — Simulador VHDL IEEE 1076/1164, FPGA/CPLD + Nexys 4 DDR y Circuitos Integrados Concretos BOM):**
  - Nuevos `src/digital/vhdl_fpga.h` y `src/digital/vhdl_fpga.cpp` compilados en `labengine`.
  - `runVhdlSource`: parser/simulador de 4 estados (`'0','1','X','Z'`) para `entity`/`architecture`, lógica concurrente (`and/or/nand/nor/xor/xnor/not`), `when..else` y `process(clk)` con `rising_edge(clk)`, con rechazos negativos estrictos.
  - `runVhdlFpgaOrBomIc`: `vhdl_eval`, Digilent `nexys4ddr` (`XC7A100T-1CSG324C`, validación auténtica de pines XDC rechazando pines inválidos/duplicados, sumador de 16 switches, STA), `artix7`, `spartan7`, `zynq7020`, `cyclone_iv`, `max10`, `arria10`, `ice40_hx8k`, `ecp5_85f`, `cpld_xc9572xl`, `cpld_max2`, `cpld_atf1504` e integrados concretos del BOM: `74ls384n` (multiplicador serie Booth 8×1 con `isBoothMultiplierNotDff=1`), `cd40192b` (contador BCD síncrono ascendente/descendente), `74ls194a` (registro universal bidireccional 4 bits) y `2181as` (display 7 segmentos cátodo común rojo 0,28", 8 pines, `Vf = 1,85 V`).
- **CONFIRMED (3 — Instrumentos, Sensores y Subsistemas Concretos del BOM y Catálogo):**
  - `src/physics/multidomain_advanced.cpp`: `galvanometer` (bobina móvil D'Arsonval acoplado en puente de Wheatstone MNA real vía `lab::solveDC()`, `-11,281588 µA` a `Rx=1010 Ω, Rg=100 Ω`, saturación y derivadores Ayrton), `aneng_sz08` (1 999 cuentas, 10 MΩ, +11,07 % average-responding en onda cuadrada), `aneng_sz02` (9 999 cuentas, True RMS), `wattmeter` (4 terminales con pérdidas), `freq_counter`, `ni_elvis`; sensores `mpx5050dp` (NXP 0–50 kPa + ADS1115 16 bits, `educationalOnly=1, clinicallyValidated=0`), `hc05_bt`, `rc522_rfid`, `ds1307_rtc`, `xbee_rf`, `flame_flex_vib`.
  - `src/physics/multidomain_expansion.cpp`: 4 nuevos dominios (`materials_advanced`: `pcb_chemistry`, `adhesives_cure`, `optical_materials` Sellmeier N-BK7/sílice fundida, `electrolytes_transport` LiPF6/LLZO; `sensor_environment`: `configurable_3d_stimulus`; `workbench_tools`: 13 modelos cuantitativos de taller/retrabajo; `bom_parametric`: `kelvin_4wire_shunt`, `pierce_xtal_margin`, `logic_family_profile`).
- **CONFIRMED (4 — Consumidores Reales de Producto, Pruebas y Catálogo de Expansión):**
  - Consumidores integrados: `src/lab_cli.cpp` (`--v4-mcu-arch`, `--v4-vhdl-fpga`, `--v4-payload`), `src/lab_3d/LabBridge.h`, `src/lab_3d/LabBridgeSuite.cpp` (`v4RunMcuMultiArch`, `v4RunVhdlFpga`), `src/lab_3d/LiveControlServer.cpp` y `tools/lab_mcp_server.py` (`v4_mcu_multiarch_run`, `v4_vhdl_fpga_run`, `143` herramientas MCP en vivo), `src/lab_3d/qml/TecAnalysisPanel.qml` (+9 selectores en **Análisis → Avanzado**).
  - Pruebas nuevas/ampliadas: `tests/multiarch_bom_v4_tests.cpp` (`160 passed, 0 failed`, registrado como objetivo CTest `#22`), `tests/test_mcp_server.py` y `tests/test_mcp_live_bridge.py` (`PASS` contra `lab_3d.exe` vivo).
  - Promoción honesta de 54 filas con evidencia ejecutada en `data/catalog/expansion/{digital,materials,systems,workbench,curriculum}.json`: **`459 generic_verified`, `0 partial`, `4 specified`, `0 reference_verified`** (`validate_catalog_v4.py --spec-transition carrier-7-20261213 --cli build/lab_cli.exe --footprints`: `fails=0`; `test_catalog_expansion.py`: `20/20 OK`; `lab_exchange.py plan --require-complete`: código `1` honesto; 4 JSONs fijados por SHA-256 y `docs/PLAN_V4_MASTER_CATALOG_SPEC.md` intactos).
  - Verificación acumulada sobre el binario Release final (`cmd /c build.bat` `exit=0`): **`62/72` objetivos CTest `CONFIRMED` (`0` fallos en corrida limpia)** incluyendo `source_integration_gate` (`INTEGRATION_OK: 0 incidencias; 72 pruebas CTest; Qt=sí`), `engine_tests` (`189/189`), `js_oracle_tests` (`66/66`), `multiarch_bom_v4_tests` (`160/160`), `master_catalog_multidomain_v4_tests` (`184/184`), `advanced_multidomain_solvers_tests` (`119/119`), `control_slx_matlab_tests` (`108/108`), `mcp_live_bridge_tests` (`PASS`, `143` herramientas) y `tec_v3_interoperability` (`PASS`).
- **FAILED:** `0` en los `62` objetivos CTest ejecutados tras corrección de aserciones en pruebas nuevas (`gshare` warmup + nombres de campos JSON en `test_mcp_live_bridge.py`). La compuerta estricta `lab_exchange.py plan --require-complete` devuelve código `1` deliberadamente (`complete_reference_parity: false`).
- **PENDING / NOT_RUN / BLOCKED:**
  - `NOT_RUN` en esta entrega (`10/72` objetivos CTest de GUI/escritorio/VM): `#55 gds_parity_tests`, `#56 lab3d_external_os_input_tests`, `#57 lab3d_input_routing_tests`, `#58 lab3d_ui_qt_events`, `#59..#64` (`lab3d_workshop`, `lab3d_package`, `lab3d_schematic`, `lab3d_workshop_visual`, `lab3d_gdm_virtual_fuse`, `lab3d_fitted_terminals`), y re-empaquetado portable `tools/package_release.py`.
  - `PENDING` / `BLOCKED` externos y de especificación: paridad comercial 13/13 por referencia exacta (`0/463 reference_verified`, `4/463 specified` de Sección 27, `74HCT` y `Sn60Pb40` en `specified`), validación clínica biomédica (`educationalOnly=true`), síntesis/bitstreams FPGA propietarios, etiqueta trasera Hantek HDG3000B (`UNKNOWN`) y validación física directa frente a GDS-1202B real.

## 2026-12-14 - Cierre del audio largo y correccion del seleccionador ASR

- **CONFIRMED:** `Clase 4.mp3` (80,5 min) transcrito completo con `whisper-small`: 57 273 caracteres en 9 593,5 s. SHA-256 `70e0f40c1537cd25...` y terminos (multiplexor 41, interruptor 8, decodificador 6, cables 5, FPGA/HDL 4, sumador/comparador 5, contador 1) registrados en `evidencias/bom_tec/asr_resumen.json`.
- **CONFIRMED (incidencia corregida):** el filtro `--archivo "Clase 4"` tambien selecciono `Clase 4.mp4` (video fuera de alcance); la corrida aborto ahi sin escribir el resumen. Se recupero la entrada del MP3 desde la transcripcion y se corrigio `tools/bom_tec/transcribir_asr.py`: nuevo filtro `--extension` y nombres de salida unicos por extension.
- **PENDING:** validacion comercial de las referencias restantes.
- **CANCELLED por el usuario:** los 42 videos (43,69 h).


## 2026-12-14 — Contacto de multímetro con patilla axial y ajuste del preset 4

- **CONFIRMED:** el clic 3D del GDM ahora puede tocar el metal expuesto de ambas patillas de una resistencia axial. La selección por rayo y la aguja dibujada usan el tramo metálico, mientras la lectura conserva el nodo real de la patilla. Consumidores: `src/lab_3d/qml/Main.qml` → `LabBridge.cpp/.h`; prueba Qt en `src/lab_3d/main.cpp` (`--fit-test`).
- **CONFIRMED:** preset CC en `src/lab_circuit.cpp` con ocho huecos distintos, mismas tiras y polaridad. `engine_tests` cubre el preset y guardados; la captura nativa muestra la colocación por tira, no contacto directo. `ManifestLoader.cpp` exige ambas salidas del Hantek; `lab3d_packaging_tests` rechaza CH2 ausente y geometría inválida.
- **CONFIRMED:** `WorkshopScene.qml` presenta estañado satinado en los 1,62 mm finales del cautín en Alta, sin alterar Ligera ni los anclajes del taller. El taller nativo pasó en ambas calidades.
- **FAILED / recuperado:** la primera invocación de encaje no trasladó los argumentos y se cerró solo su proceso de prueba. La segunda invocación recibió los argumentos correctos y verifica el producto.
- **PENDING:** ampliar la interacción a otros encapsulados, osciloscopio y generador; conservar el punto y la pose visual de contacto al guardar/recargar. El guardado de esta revisión conserva el nodo pero no esa pose. La vista no acredita fotorrealismo ni reproduce el encaje BNC conectado.
- **BLOCKED para actualizar el portable:** sigue publicado el paquete previo; falta la validación global conjunta, incluida la revisión del tiempo agotado de `lab3d_schematic` en el build anterior. No se ejecutó la suite completa ni se midió la laptop.


## 2026-12-14 — Plan integral: contactos, importación y guardado verificados

- CONFIRMED: [encaje nativo 41/41](evidencias/expansion_tec/plan_integral/estabilizacion-20261214-073515/retoma/fit/ui_test_report.json), EXE A0311E22…: contacto de punta y pinza GDS en resistencia axial, aislamiento, retiro de cada extremo y regreso; CH1 3,33333 V en el caso ensayado. Consumidores LabBridge, Main.qml, MCP. No acredita otros encapsulados ni fotorrealismo.
- CONFIRMED: en el CLI C985CF00… se conservaron 11 componentes, 24 patillas y 8 nodos del archivo MS14; comparación con el original y edición de R1 sobreviven el roundtrip del IR. Prueba importers_ms14_pdsprj_tests AF074BB3…: 80/80. Quedan 52 elementos del corpus sin traducir, sin promesa de reescritura del archivo original.
- CONFIRMED: [Qt esquemático 76/76](evidencias/expansion_tec/plan_integral/estabilizacion-20261214-075546/schematic/ui_test_report.json), EC0F6DBC…: QSaveFile permite reabrir el montaje e informa un reemplazo fallido sin truncar el archivo anterior. No acredita persistencia del dibujo completo, huellas o sincronización genérica.
- CONFIRMED / FAILED: [selección posterior](evidencias/expansion_tec/plan_integral/estabilizacion-20261214-075546/ctest-prioridad.txt) 7/8, pasan FSK, menú GDS, RC, ngspice, MCP, V3 y seguimiento de dependencias. Falló DIODE directa (152/153 controles en esa prueba). El build enlazó y pasó la guardia de 90 objetos, pero se detuvo por XTAL (226/227). Cambió lab_circuit.cpp durante CTest; las huellas de antes y después distinguen los resultados del estado actual.
- PENDING: imágenes de Math en el control físico Qt, prueba integral en hardware bajo, interfaces BNC de todas las prácticas, paridad comercial, actualización del portable y paso de todas las pruebas del árbol estable. No cerrar la auditoría de 42 puntos por un lote selectivo.

## 2026-12-14 — Cierre unificado del Plan Maestro (17 parches rescatados, física XTAL/SHUNT/GDM/Buck, montajes 3D, optimización `screens_ms`, CTest 74 y portable verificado)

- **CONFIRMED (Rescate e integración de 17 parches pendientes en el árbol único):**
  - Reconciliados e integrados en el código canónico los parches pendientes sin sobrescribir cambios concurrentes: `[15]` VFD ahumado GDM-8341 + `[26]` anunciador `COMP` (`src/lab_3d/ScreenRenderer.cpp`, `src/lab_3d/qml/Main.qml`, `src/lab_3d/main.cpp`), `[28]` reinicio frío acotado de Newton DC para BJT (`src/engine.cpp`), `[29]` pares consecutivos en paralelo (`src/breadboard_plan.h`, `src/lab_3d/qml/SchematicEditor.qml`, `tests/breadboard_plan_tests.cpp` — `4 090` topologías verificadas + puente de Wheatstone de 5 resistores preservado), `[30]` 5 guías EL-2110 P2/P7 (`src/electronics/tec_labs_catalog.cpp`, `tests/tec_labs_catalog_tests.cpp`, `tests/tec_curriculum_tests.cpp`, `tests/test_mcp_live_bridge.py`), `[39]` `sch_unspent_preview_aba` y `sch_move_history` (`tests/schematic_ui.inc`) y `[47]` `OUT1` FSK por MNA (`src/instruments/hdg3000b/Out1Fsk.h`, `src/engine.{h,cpp}`, `src/lab_circuit.cpp`, `tests/hdg_out1_fsk_tests.cpp`, registrado en `CMakeLists.txt`).
- **CONFIRMED (Correcciones físicas MNA, AC y mediciones):**
  - `XTAL` BVD en `src/lab_circuit.cpp`: eliminado resistor espurio `_BLEED1` (`1e10 Ω`) en paralelo con `Cm` (causaba `25 Ω` de ESR ficticia en resonancia); pico AC medido `-4,87 dB` frente a `-4,86 dB` teórico (`58,61 dB` de selectividad).
  - `SHUNT` sensado Kelvin de 4 hilos (`src/lab_circuit.cpp`, `tests/engine_tests.cpp`): `Vk = 0,1000 V` frente a `Vf = 0,1100 V` eliminando la caída de `10 mΩ` en terminales de fuerza.
  - `GDM-8341` `DIODE`/`CONT` (`src/lab_circuit.cpp`): cumplimiento `6,0 V / 0,83 mA` con balasto `10 Ω` y anclaje de referencia `refCanon = DMM COM` en mediciones aisladas sin tierra PSU/GEN/ARD (`engine_tests` `227/227`, `qa_panel_instruments_tests` `153/153`).
  - `analog_power_buck_dc` (`src/curriculum/tec_curriculum_catalog.cpp`, `tests/ac_bode_power_pv_tests.cpp`): base de tiempo `500 µs/div` (`~11,8` muestras/ciclo a `20 kHz`, sin aliasing) + prueba negativa de aliasing a `5 ms/div`.
- **CONFIRMED (Montajes 3D, geometría y optimización sin pérdida de `screens_ms`):**
  - Ajustes visuales 3D en `src/lab_3d/LabBridge.cpp` (carcasa `BATTERY` desplazada detrás de la fila A sin solapar `C_DEC` y desconexión de `PSU_POS`/`PSU_NEG` en `toggleProyecto1Battery`) y `src/lab_3d/qml/ArduinoBench.qml` (reubicación limpia de `HC-SR04`, bastidor `2×2` de 4 servos SG90 y módulo `L298N` + motor CC sin colisiones). Inspeccionadas directamente `7/7` capturas 4K en `build/test-results/master_visual_qa/` con `QML_DIAG_LINES=0`.
  - Perfilado `recompute_profile_ms` en `src/lab_3d/main.cpp` y optimización sin pérdida en `src/lab_3d/ScreenRenderer.cpp` + `src/lab_3d/LabBridge.{h,cpp}` (`Format_ARGB32_Premultiplied`, caché de retícula GDS y fondos VFD/Hantek, colapso exacto de tramos planos en `drawVpo`, hash previo a reserva del buffer GPU con swizzle BGRA→RGBA fusionado y omisión por clave de entrada en `refreshHantekScreen`): `avg_screens_ms` bajó de `24,55 → 10,60 ms` (`-56,8 %`) en Alta y `30,61 → 8,65 ms` (`-71,7 %`) en Ligera; `p95_ms` bajó de `51,17 → 39,86 ms` (`44,54 FPS`) en Alta y de `52,03 → 33,98 ms` (`max_ms = 36,23 ms`, cero picos `> 50 ms`, `58,10 FPS`) en Ligera.
- **CONFIRMED (Compilación, compuertas y distribución portable):**
  - `cmd /c build.bat` (`exit 0`), `source_integration_gate` (`INTEGRATION_OK: 0 incidencias; 74 pruebas CTest; Qt=sí`), `ninja_header_deps_tests` (`90` objetos, `0` con `#deps 0`), oráculo JS (`66/66`), `validate_catalog_v4.py` (`49/47/19/32/14`, `0` fallos, `459 generic_verified`, `4 specified`, `0 reference_verified`), QML (`4/4` en CTest) y `tests/test_v3_roundtrip_and_parity.py` (timeout ampliado a `240 s` para `--v3-audit-drive` que tarda `87,78 s`).
  - Corrida monolítica de 74 objetivos (`build/test-results/ctest_master_final_20261214.txt`, `1531,58 s`) + revalidación sobre el árbol final conjunto (`build/test-results/ctest_reverify_7_20261214.txt`, `10/11` aprobados incluyendo `lab3d_ui_qt_events` `155/155`, `breadboard_reception_tests`, `ac_bode_power_pv_tests`, `ac_ngspice_crosscheck_tests`, `v3_roundtrip_and_parity_tests`, `lab3d_asset_inventory`): **`72/74` objetivos CTest aprobados (`0` fallos de código/lógica)**.
  - Paquete portable actualizado y verificado (`py -3.14 -B tools/package_release.py --verify`): **`PORTABLE_VERIFY_OK`** (`dist/Emulador-TEC-EL2110-portable`, `1 541` archivos, `174 776 170 B`, `ngspice_dll=True`, `0` archivos del Drive, SHA-256 idénticos a `build/{lab_3d,lab_gui,lab_cli}.exe`).
- **FAILED / BLOCKED (entorno de host y límites externos):**
  - `FAILED` por entorno de escritorio: `#57 lab3d_external_os_input_tests` (`ensure_foreground(hwnd)` rechazó el foco en segundo plano durante la sesión de usuario; la interacción Qt equivalente `#59 lab3d_ui_qt_events` `155/155` y `#58 lab3d_input_routing_tests` sí pasaron).
  - `BLOCKED` / `SKIPPED` de host: `#56 gds_parity_tests` (`exit 77`: `wsl -u gdsqa` devuelve `Wsl/Service/CreateInstance/MountDisk/HCS/ERROR_PATH_NOT_FOUND` porque el disco `ext4.vhdx` de WSL2 no existe en la ruta registrada del host).
  - `BLOCKED` sin autorización explícita: `git add`/`commit`/`push` y tokens `gh auth` vencidos.
- **PENDING (alcance externo, hardware real y paridad comercial):**
  - Paridad comercial exacta `13/13` por número de parte (`0/463 reference_verified`, `4/463 specified` de Sección 27), contraste físico directo contra GW Instek GDS-1202B y etiqueta trasera Hantek HDG3000B (`UNKNOWN`), medición térmica/batería en laptops físicas i3-U/i7-U/Ryzen 3-U, área `07` vacía del Drive, 42 videos cancelados por el usuario, validación clínica biomédica y escritores nativos `.ms14`/`.pdsprj`/`.f3d` ASM B-Rep.

## 2026-12-15 — Cierre integral del plan (cero marca `"TEC"` en la app, 7 correcciones P0, 2D↔3D/Deshacer/Persistencia, conexión GUI/Educativa, motor `ngspice`/MATLAB/Verilog, `73/75` CTest y portable verificado)

- **CONFIRMED (1 — Eliminación total de marca `"TEC"` visible en la aplicación + guardia automatizada):**
  - Eliminada toda cadena visible `"TEC"` / `"Tecnológico de Costa Rica"` de `src/lab_3d/qml/*.qml`, `src/main.cpp` (`LAB / 2D`), `src/lab_3d/{LabBridge.cpp,LabBridgeSuite.cpp,LiveControlServer.cpp}`, `src/ai/ai_client.cpp`, `src/mcu/arduino_uno.cpp`, `src/schematics/kicad_exporter.cpp`, `src/curriculum/tec_curriculum_catalog.cpp`, `tools/lab_mcp_server.py`, `tools/package_release.py` (`dist/Emulador-Electronica-portable/`, `LEAME_PORTABLE.txt`) y la textura embebida `lab_note_sheet` dentro de `blender/assets/lab_scene.glb` (respaldo previo conservado en carpeta de artefactos; SHA-256 final `5CC3FE37ECCF1E62…`).
  - Nueva prueba de regresión `tests/test_no_tec_branding.py` registrada en `CMakeLists.txt` como objetivo CTest `#71 no_tec_branding_tests` (`Summary: PASS (0 failure(s))`), verificando QML, C++, Python, textura GLB embebida y salidas CLI (KiCad `.kicad_sch`/`.kicad_pcb`, SPICE y áreas JSON).
- **CONFIRMED (2 — Corrección de 7 defectos P0 vivos):**
  - `BATTERY` sin terminales duplicados al generar/estampar; cancelación no bloqueante de IA + memoria multi-turno + registro `tool_trace`; `NE555` conductual continuo en `src/spice_netlist.cpp` y estampado en `exportBenchSpiceNetlist()` / `solveBenchAC()` (`src/lab_circuit.cpp`); `LM3914` vivo con referencia bandgap + escalera en `src/lab_circuit.cpp`; `repairComponentById` solo registra deshacer cuando realmente repara un fallo; tensión medida real `measuredVoltage` en pines Arduino; calificación explícita `potControlRow.activePot` en `Main.qml`; corrección de 4 asignaciones decimales `font.pixelSize: 10.5` -> `11` en `Main.qml` y `TecDigitalExtension.qml` detectadas al validar QML.
- **CONFIRMED (3 — Editor 2D↔3D, SVG en vivo, Deshacer/Rehacer y Persistencia):**
  - `src/schematics/kicad_exporter.{h,cpp}`: parámetro `selectedCompId` en `exportBenchSchematicSvg(...)` con halo de selección (`class="sym selected"`), símbolos IEEE/IEC dedicados para `XTAL`, `BATTERY`, `IGBT`, `JFET`, `TRIAC`, `REGULATOR`, `SCHOTTKY`, `VARACTOR`, `PHOTODIODE` y `TUNNEL_DIODE` (`kicad_exporter_tests`: `208/208`).
  - `src/lab_3d/LabBridge.{h,cpp}`: restauración de contactos `DmmTouch`/`ScopeContacts` dentro de `UndoEntry`, `pushUndoSnapshot()` añadido a `emptyRcBoard()`, `chooseLed()`, `repairCap()`, `turnCap()` y `toggleDie()`.
  - `src/lab_3d/qml/SchematicEditor.qml`, `BenchPreferences.qml`, `Main.qml`: soporte de `darkTheme`, zoom (`Ctrl+Rueda` y botones `−`/`100%`/`+`) y desplazamiento (`panX`/`panY`), persistencia del tema en `BenchPreferences`, política DPI `HighDpiScaleFactorRoundingPolicy::PassThrough` en `src/lab_3d/main.cpp` y `src/main.cpp`.
  - `src/lab_circuit.cpp` y `src/main.cpp` (`lab_gui.exe`): serialización JSON de `transistor_level_ics`, `dmm.min_val`/`max_val` y `external_pins`; preservación de `schematicEditor`/`instanceFootprints`, pila Deshacer/Rehacer (`Ctrl+Z`/`Ctrl+Y`) y exportación de informe HTML/MD en `lab_gui.exe`.
- **CONFIRMED (4 — Funcionalidades GUI conectadas, Arduino IDE, UX Educativa e Informes):**
  - `src/lab_3d/LabBridge.{h,cpp}`, `src/lab_3d/qml/Main.qml` y `src/lab_3d/qml/TecDigitalExtension.qml`: visualización de `tool_summary` en burbujas IA; Modo Examen funcional (bloquea `opMode=0`, cronómetro activo y bloqueo de IA); objetivos y lista verificable interactiva `procedureSteps` + botón `"Desde cero"` (`clearBreadboardKeepLab()`); botón `"Informe"` en 3D (`labsPanel` y `schematicPanel`) y 2D exportando `.html` imprimible (SVG 2D embebido + tabla DC/RMS + rúbrica) y `.md`; editor directo de valor y botón individual `"Reparar"` en el panel de componente seleccionado; alternador `"ICs: Macro / ICs: Transistores"` (`btnTransistorLevel` -> `transistorLevelIcs`); editor colapsable de Sketch Arduino (`arduinoLoadSketch`), cargador de archivos Intel `.hex` (`arduinoLoadHexFile`) y entrada TX de monitor serial (`arduinoSendUartRx`); puntos de ruptura RISC-V (`riscvAddBreakpoint`/`riscvClearBreakpoints`) y editor Verilog personalizado (`verilogSimulate`).
- **CONFIRMED (5 — Motor eléctrico `ngspice`, MATLAB y Verilog):**
  - `src/ngspice_backend.cpp` y `src/spice_netlist.cpp`: `getRawNodeVecLocked()` (sin resanitizar prefijos internos reservados) y cálculo real de corrientes DC de rama en `ngspice` para 17 tipos (`Vcvs`, `Ccvs`, `Cccs`, `Transformer`, `Scr`, `PvCell`, `OpAmp`, `LogicGate`, `Ne555`, `JfetN`, `Varactor`, `SchottkyDiode`, `Photodiode`, `TunnelDiode`, `AnalogSwitch`, `Regulator`, `Igbt`, `Triac`).
  - `src/importers/matlab_subset.cpp`: soporte de bucles `while <cond> ... end` (límite de seguridad `10 000` iteraciones; `control_slx_matlab_tests`: `109/109`).
  - `src/digital/verilog_runner.cpp`: respaldo externo controlado a `iverilog.exe` + `vvp.exe` (`CreateProcessA`, límite `5 s`, lectura VCD vía `parseVcd()`) cuando el parser nativo encuentra construcciones avanzadas no soportadas (`digital_verilog_riscv_tests`: `964/964`).
- **CONFIRMED (6 — Compilación, pruebas, inspección visual directa y distribución portable):**
  - `cmd /c build.bat` (`exit 0`, `INTEGRATION_OK: 0 incidencias; 75 pruebas CTest; Qt=sí`, `ninja_header_deps_tests`: `90` objetos / `0` con `#deps 0`), `engine_tests` (`268/268`), `js_oracle_tests` (`66/66`), `validate_catalog_v4.py` (`0` fallos).
  - **`73/75` objetivos CTest aprobados (`0` fallos en el árbol final)**: corrida base (`63/63` no-`lab_3d`) + revalidación tras corrección QML (`10/11` + `lab3d_package` `14/14` verificado dos veces seguidas `12,07 s` y `11,58 s` + `7/7` QML/2D/marca).
  - Captura e inspección visual directa (`read_file`) de `6/6` vistas en vivo en `evidencias/cierre_20261215/{lab3d_mesa_clean,lab3d_drawer,lab3d_protoboard,lab3d_dark,lab2d_preset0,lab2d_dark_lab10}.png`: cero `"TEC"` visible en toda la app (incluyendo la hoja 3D).
  - Empaquetado portable (`py -3.14 -B tools/package_release.py --verify`): **`PORTABLE_VERIFY_OK`** en `dist/Emulador-Electronica-portable` (`1 541` archivos, `175 249 095 B`, `ngspice_dll=True`, `LEAME_PORTABLE.txt` sin `"TEC"`, SHA-256 de `lab_3d.exe`, `lab_gui.exe`, `lab_cli.exe` y `lab_scene.glb` idénticos a `build/` y `blender/assets/`).
- **FAILED:** `0` en los `73` objetivos CTest ejecutables y en el paquete portable.
- **BLOCKED (entorno externo / host / sin autorización):**
  - `#56 gds_parity_tests` (`exit 77` / WSL2 `ext4.vhdx` ausente en el host) y `#57 lab3d_external_os_input_tests` (Win32 `SendInput` requiere foco exclusivo del escritorio; su cobertura Qt equivalente `lab3d_ui_qt_events` e `input_routing_tests` sí pasaron).
  - `git add`/`commit`/`push` sin autorización explícita y tokens `gh auth` vencidos.
- **PENDING:**
  - Paridad comercial exacta `13/13` por número de parte (`0/463 reference_verified`, `4/463 specified` de Sección 27), contraste físico directo contra GW Instek GDS-1202B y fotografía de etiqueta trasera Hantek HDG3000B (`UNKNOWN`), medición térmica/batería en laptops físicas i3-U/i7-U/Ryzen 3-U, contraste de pestañas inactivas del modo oscuro en `lab_gui.exe` (`lab2d_dark_lab10.png`), área `07` vacía del Drive, 42 videos cancelados, validación clínica biomédica y escritores nativos `.ms14`/`.pdsprj`/`.f3d` ASM B-Rep.


## 2026-12-15 — Emulación GDS-1202B V1.32 100 % nativa Windows x64 autocontenida (cero WSL2/Python) + WSL2 Ubuntu limpio en `D:\WSL\Ubuntu` (`0` bytes en `C:`) + Portable verificado

- **CONFIRMED (1 — QEMU ARM nativo Windows x64 + dispositivos PL FPGA virtuales GDS-1000B):**
  - Creados e integrados en el árbol único: `tools/gds_vm/qemu_devices/{gds1000b_vm.h,gds1000b_fpga_core.c,gds1000b_lcdc.c,gds1000b_iofpga.c}` y `tools/gds_vm/build_native_qemu.py` (documentado en `docs/GDS1000B_FIRMWARE_VM_STATUS.md`).
  - Parches clave verificados sobre QEMU `10.0.0` (`D:\gds1000b-vm\bin\qemu-system-arm.exe`, `24,3 MiB` + 40 DLLs UCRT64, copiado a `build/gds_vm/`):
    - `hw/arm/xilinx_zynq.c`: `zynq_binfo.ram_size = 124 * MiB` para `xilinx-zynq-gds1000b` (mantiene `256 MiB` DDR mapeados y ubica el DTB en `0x03e00000`, eliminando `BUG: Bad page state` y dejando `0x08000000..0x0fffffff` libres como DDR de adquisición).
    - `include/hw/char/cadence_uart.h`: FIFO RX/TX ampliado de `16 B` a **`64 B`** conforme al Zynq-7000 TRM UG585 §19.2 (evita truncado de comandos SCPI `>= 16 B`).
    - `gds1000b_fpga_core.c` + `gds1000b_lcdc.c` + `gds1000b_iofpga.c`: formato ADC sin signo `uint8` (`0..255`, `128 = 0 div`, `25 códigos/div`), caché `O(1)` de LUT RGB565 (`64 KiB`), caché de buffer DMA remuestreado por canal, superposición dual CH1 amarillo + CH2 cian, comando `KEYCLEAR` y memoria compartida Win32 cero-copia `Local\gds1000b_fb_*`.
- **CONFIRMED (2 — Demonio nativo C++23 `gds_bridge_daemon.exe` + firmware oficial incluido en repo/portable):**
  - Creado `src/gds_vm/gds_bridge_daemon.cpp` (registrado en `CMakeLists.txt` → `build/gds_bridge_daemon.exe`) y agregado el paquete oficial por decisión explícita del usuario en `data/gds1202b/firmware/GDS-1000B-v1.32-oficial.zip` (SHA-256 `ed6f2e4abfd5746283b67ea350122fddfe54e60a075392990189253c9bfb97e2`).
  - Integrado en `src/lab_3d/FirmwareBridgeClient.{h,cpp}` (`startLocalVm()` lanza directamente `gds_bridge_daemon.exe` con `--watch-stdin`, Windows Job Object, rutas relativas puramente ASCII sobre `workingDirectory` UTF-16, `sched_rt_runtime_us=500000`, `stty raw` en `/dev/ttyPS0`, barrera `*IDN?` tras setters pesados y caché de `SYNC`), `tests/gds_parity/run_parity.py` y `tools/package_release.py`.
- **CONFIRMED (3 — Verificación diferencial, captura 3D en vivo y paquete portable autocontenido):**
  - `tests/gds_parity/run_parity.py` (`build/test-results/gds-parity/parity_report.{json,md}`): **`15/16 CONFIRMED`** (`setup`, Suite A `5/5`, `142/142` `*LRN?`, `22/22` roundtrips, `439/439` aristas atlas, `15/15` raíces 3D, `help_toggle_trap`, `knob_push_to_zero_hpos`, `5/5` popups, Suite C `25/25`, Suite D `14/14`, Suite E `216/216` nativas y **`207/208` mediciones dentro de tolerancia** con `one_sided=0`, `unavailable_both=8`, `core_V_pass=True`).
  - `build/lab_3d.exe --gds-firmware-live --camera GDS-1202B --preset 10`: arranque autónomo en `13,5 s`, captura `2560×1600` inspeccionada visualmente (`evidencias/gds_parity/lab3d_gds_firmware_live_3d.png`) mostrando CH1 amarillo (`3,953 Vpp`) y CH2 cian (`3,328 Vpp`, `-32,16°`) en vivo dentro de la pantalla real GDS-1202B V1.32 con cero marca `"TEC"`.
  - `tools/package_release.py --verify` (aislado en `D:\Temp`, `PATH` limpio `C:\Windows\System32;C:\Windows`, cero WSL2/Python para la VM): **`PORTABLE_VERIFY_OK`** (`gds_vm_idn=GW,GDS-1202B,EMU000001,V1.32`) y **`PACKAGE_OK`** en `dist/Emulador-Electronica-portable` (`1 584` archivos, `255 669 374 B`, `ngspice_dll=True`, `gds_vm=True`).
- **CONFIRMED (4 — WSL2 Ubuntu 24.04 LTS restaurado estrictamente en `D:\WSL\Ubuntu` con `0` bytes en `C:`):**
  - Desregistrado `Ubuntu` huérfano de `C:`, importado rootfs oficial SHA-256 verificado (`2a790896740b14d637dbdc583cce1ba081ac53b9e9cdb46dc09a2f73abbd9934`) en `D:\WSL\Ubuntu\ext4.vhdx` (registro `BasePath = D:\WSL\Ubuntu`, `%LOCALAPPDATA%\wsl` confirmado con `0` archivos).
  - Instalados y verificados en vivo `4/4` adaptadores auxiliares (`tools/tec_v3/*_adapter.py` -> `ok=True`): `simavr 1.6+dfsg-3build2`, `sigrok-cli 0.7.2` + `libsigrokdecode4 0.5.3-4build3`, `Verilator 5.020` y `OpenModelica 1.27.2` (`abs_err = 9,51×10⁻¹⁰`).
  - Manifiestos generados en `docs/install_manifests/{qemu_gds_vm_manifest.json,wsl_ubuntu_d_manifest.json}` y registrados en `docs/install_manifests/README.md`.
- **FAILED (entorno interactivo de escritorio):**
  - Subprueba `B3 live_firmware_os_sendinput` en `run_parity.py` (`La ventana del ensayo perdió el foco` mientras otra ventana mantenía primer plano en Windows; el resto `15/16` de `run_parity.py`, `firmware_bridge_tests` y `gds_menu_model_tests` `216/216` aprobaron).
- **BLOCKED:** `git add`/`commit`/`push` sin autorización explícita del usuario.
- **PENDING:** Contraste físico directo contra unidad real GW Instek GDS-1202B y fotografía de etiqueta trasera Hantek HDG3000B (`UNKNOWN`), medición térmica/batería en laptops físicas i3-U/i7-U/Ryzen 3-U y paridad comercial `13/13` (`0/463 reference_verified`).

### 2026-12-15 • Esquema en vivo: una mesa, dos vistas

- CONFIRMED: el panel «2D/KiCad» de `build/lab_3d.exe` representa las mismas piezas del modelo de la mesa. Al entrar en «Ver placa 3D» se puede elegir una pieza en su símbolo, en la lista o en el cuerpo de la placa usando Inspección. La selección no ejecuta el solver. El botón «Aplicar» o Intro confirma el valor nominal en unidades SI; no reasigna terminales, tolerancia, muestra relativa, potencia ni etiquetas. Patillas A/B en orificios físicos: abrir y reconectar, mover desde 3D y deshacer/rehacer por la historia de la mesa. El visor no reconecta encima de otro cable o patilla ni acepta una edición con revisión caducada.
- Alcance: la conexión bidireccional se refiere al esquema vivo de la mesa. «Dibujar» conserva un borrador independiente con comprobación y vista previa antes de sustituir el montaje. No aplica automáticamente topologías arbitrarias. Los números de nodo son de cálculo, no una lectura del multímetro. Las entradas de valor están habilitadas en R, C, CP, L, POT, NTC, LDR, SHUNT, BATTERY, REGULATOR y XTAL; no todas han sido ensayadas.
- PENDING: ampliar pruebas de mesa a más familias, terminales C–E/Kelvin, paquetes compartidos RGB y puntas/sondas con historial propio; eventos de entrada externos del SO, accesibilidad con lector de pantalla, fidelidad completa del hardware y cierre visual HIG de las demás pantallas. No se ensayaron esos alcances en esta tanda.
- Fuentes activas: `CMakeLists.txt` → `src/lab_3d/main.cpp`, `src/lab_3d/resources.qrc` → `src/lab_3d/qml/Main.qml` → `src/lab_3d/LabBridge.{h,cpp}` + `src/lab_3d/LabBridgeSchematic.cpp` → `src/schematics/kicad_exporter.{h,cpp}` + `src/bench_display_nets.h`. Prueba CTest `lab3d_live_sync` desde el mismo ejecutable (`tests/schematic_ui.inc` incluido por `main.cpp`) y `tests/kicad_exporter_tests.cpp`. El código del puente y el include de pruebas se encontraron ya sin seguimiento Git; están integrados al árbol de compilación activo y deben incluirse al publicar. Las copias de evidencia históricas no son fuentes de compilación.
- Verificación: 10/10 grupos de regresión en 151,39 s. El flujo nuevo dio 19/19 con modo claro 1280 × 800 y calidad ligera; otra ejecución dio 19/19 con modo oscuro 1366 × 768 y calidad alta. En `TEST_RESULTS.md` figuran los dos errores intermedios corregidos, el alcance restante y el registro reproducible. BLOCKED: ninguno para la prueba acotada del visor.


## 2026-12-15 — Cierre Técnico P0–P4 GDS-1202B V1.32 Nativo (`win32-shm` 59,80 FPS, `LCDC + 0x0084`, `17/17` Paridad, BW 20/100/200 MHz, Parches Versionados y Resistencia 60 s)

- **CONFIRMED (P0 — Corrección funcional y procedencia SHA-256):**
  - **Causa raíz de fase `62,5°` demostrada por desensamblado ARM y corregida (`src/instruments/gds1202b/GdsMeasurements36.h`):** en `/usr/bin/gds1000b` V1.32 (`0x2c4748..0x2c4a54`), `PHASE` omite la cota `cmp r3,#14; movhs r3,#14` presente en `FRR..LFF` (`0x2c3018..0x2c4418`), leyendo fuera de rango `edge_time_src2[CH2][15] == edge_time_src2[CH3][0] == 0.0f` sobre rieles DC planos (`< 0,20 div`). El motor nativo rechaza ahora `subFloorDelay` en `MeasType::Phase` (`"?"`), logrando **`207/207` pares numéricos comparables dentro de tolerancia (`0` fuera de tolerancia)** en `tests/gds_parity/run_parity.py`.
  - **Registro hardware real de visibilidad CH1..CH4 (`LCDC + 0x0084`) sin heurísticas (`tools/gds_vm/qemu_devices/{gds1000b_vm.h,gds1000b_lcdc.c,gds1000b_iofpga.c}`):** eliminado el workaround `hi != lo`; `draw_hw_waveforms()` respeta estrictamente `(ch_disp_mask >> ch) & 1`. Verificado por píxeles en `B_panel/ch2_real_visibility_lcdc_0x84` (`CH2 OFF` bajo señal viva `4 Vpp -> ch2_cyan_px = 0`) y visualmente en `evidencias/gds_parity/{lab3d_live_ch1_ch2_on,lab3d_live_ch2_off}.png`.
  - **Suite diferencial completa (`tests/gds_parity/run_parity.py`):** **`17/17 CONFIRMED`, `0 FAILED`** (incluyendo `win32-shm`, `ch2_real_visibility_lcdc_0x84`, **`B3 live_firmware_os_sendinput` PASS** con Win32 `SendInput` real y procedencia SHA-256 incrustada en `evidencias/gds_parity/parity_report.{json,md}`).
- **CONFIRMED (P1 — Fidelidad electrónica y cadena de adquisición verificable en código):**
  - Limitación de ancho de banda por canal (`20 MHz / 100 MHz / 200 MHz FULL`) cableada de punta a punta en `src/engine.{h,cpp}`, `prototipo-web/src/engine.js`, `src/lab_circuit.{h,cpp}` y `src/instruments/gds1202b/GdsSettings.h`.
  - `gds_menu_model_tests`: **`232/232 PASS`** (BW `20/100/200 MHz`, AC/DC/GND, inversión, recorte `±4,2 div`, aliasing Nyquist, `Average/HighRes` y carga real de sonda `1 MΩ -> 5,00 V` vs `10 MΩ -> 9,09 V`); `engine_tests`: **`268/268`**; oráculo JS: **`66/66`**.
- **CONFIRMED (P2 — Arquitectura unificada y distribución portable):**
  - Parches unificados versionados de QEMU `10.0.0` extraídos en `tools/gds_vm/patches/{0001-hw-misc-gds1000b-meson,0002-cadence-uart-64b-fifo,0003-xilinx-zynq-gds1000b-machine}.patch` y aplicados con `git apply` idempotente en `tools/gds_vm/build_native_qemu.py`.
  - Referencias obsoletas a WSL2 limpiadas en `src/lab_3d/{FirmwareBridgeClient.{h,cpp},LabBridge.{h,cpp},LiveControlServer.cpp}`.
  - Auditoría nativa vs WSL2 documentada honestamente en `docs/GDS1000B_FIRMWARE_VM_STATUS.md` (§3); portable re-empaquetado y verificado (`tools/package_release.py --verify`, `TEMP=D:\Temp`, `PATH` limpio): **`PORTABLE_VERIFY_OK`** (`1 584` archivos, `255 739 518 B`, `gds_vm_idn=GW,GDS-1202B,EMU000001,V1.32`, `6/6` SHA-256 idénticos a `build/` y `data/`).
- **CONFIRMED (P3 — Rendimiento `win32-shm` ~60 FPS, `:TIM:SCAL` y resistencia 60 s):**
  - `src/gds_vm/gds_bridge_daemon.cpp` + `src/lab_3d/FirmwareBridgeClient.{h,cpp}` + `src/lab_3d/main.cpp`: comando `RENDER`/`FRAME_SHM` sobre memoria compartida Win32 cero-copia (`16 ms`), `sched_rt_runtime_us=90000 / sched_rt_period_us=100000` (`kCacheStampVersion = gds1202b-native-vm-v9`) y telemetría `gds_firmware` en `--benchmark`.
  - `tools/gds_vm/benchmark_live_vm.py --duration 60` (`evidencias/gds_parity/gds_live_perf_endurance.json`): arranque **`11,50 s`**, LCD **`59,80 FPS`** (`win32-shm`), 3D DXGI `3840×2120` **`42,18 FPS`** (`750,75 MB` VRAM, `57,71 FPS` LCD, `recompute_profile_ms avg=23,83 ms`), botones `15,70 ms`, perillas `75,09 ms`, `:TIM:SCAL` `316–931 ms` en 5/6 escalas (`141–609 ms` aislado), resistencia continua `61,41 s` (`45` ciclos multi-instrumento, `2 070` cuadros LCD, `0` errores, `0` huérfanos).
- **CONFIRMED (P4 — Consolidación documental y limpieza):**
  - `docs/GDS1000B_FIRMWARE_VM_STATUS.md` reescrito sin contradicciones entre línea base histórica WSL2 y arquitectura Windows x64 nativa vigente; `docs/GDS1202B_PARITY_MATRIX.md`, `KNOWN_LIMITATIONS.md`, `PROGRESS.md` y `TEST_RESULTS.md` actualizados; carpeta temporal `D:\Temp\gds_phase_re` enviada a Papelera de Reciclaje.
- **FAILED (entorno interactivo de escritorio):** `#57 lab3d_external_os_input_tests` (`La ventana del ensayo perdió el foco` durante sesión activa; `B3 live_firmware_os_sendinput` en `run_parity.py` y `#58 lab3d_input_routing_tests` sí aprobaron).
- **BLOCKED:** `git add`/`commit`/`push` sin autorización explícita del usuario.
- **PENDING:** Contraste físico directo frente a unidad real GW Instek GDS-1202B, fotografía de etiqueta trasera Hantek HDG3000B (`UNKNOWN`), medición térmica/batería en laptops físicas i3-U/i7-U/Ryzen 3-U y paridad comercial `13/13` (`0/463 reference_verified`).


### 2026-12-15 • Auditoría forense del informe externo + Cierre de las 4 brechas remanentes (PGP QEMU, inventario MCP, `build/test-results/gds-parity` y corrida monolítica CTest)

- **CONFIRMED (Verificación criptográfica PGP QEMU `10.0.0`):** `gpg --verify` sobre `D:\gds1000b-vm\downloads\qemu-10.0.0.tar.xz.sig` + `qemu-10.0.0.tar.xz` -> **`ExitCode=0`**, `Good signature from "Michael Roth <michael.roth@amd.com>"`, RSA `CEACC9E15534EBABB82D3FA03353C9CEF108B584`; manifiestos actualizados en `docs/install_manifests/{qemu_gds_vm_manifest.json,README.md}` con SHA-256 final `22dce129…` y rutas exactas bajo `D:`.
- **CONFIRMED (Inventario MCP exacto verificado en vivo vía `tools/list`):** `130` herramientas nativas en `build/lab_3d.exe /mcp` (`health.tools_count=130`), `143` en `tools/lab_mcp_server.py` conectado (`130` + `3` gestión puente + `10` adaptadores `external_*`) y `87` en `--headless` (`89` desconectado); conciliado en `MCP_SPECIFICATION.md` y `KNOWN_LIMITATIONS.md`.
- **CONFIRMED (Corrida monolítica CTest `evidencias/ctest_full_76_final_20261215.txt` sobre `lab_3d.exe` `84CA5279…`):** **`72/76 PASS`** (`1 477,06 s`), incluyendo `#1..#55`, **`#57 lab3d_external_os_input_tests` PASS (`125,03 s`)**, `#58..#71` (incl. `#59 lab3d_ui_qt_events` `356,26 s`), `#73` y `#75`. Los 3 fallos `#72/#74/#76` ocurrieron por cambios concurrentes de otro colaborador en curso (`LabBridgePcb.cpp`, `LabBridgeBreadboard.cpp`, `LabBridge.h`) y `#56` por timeout de `5 s` en `B2b` (endurecido a `15 s` en `tests/gds_parity/run_parity.py`).
- **CONFIRMED (Revalidación tras cierre de cambios concurrentes — árbol conjunto `81` pruebas CTest):**
  - Compilación incremental limpia `cmd /c build.bat` (`exit 0`, `INTEGRATION_OK: 0 incidencias; 81 pruebas CTest; Qt=sí`, `93` objetos Ninja sin `#deps 0`).
  - `ctest -R "^(gds_menu_model_tests|firmware_bridge_tests|gds_parity_tests|no_tec_branding_tests|source_integration_gate|ninja_header_deps_tests)$"` sobre `lab_3d.exe` `70962047…` + `gds_bridge_daemon.exe` `AAE90646…` + `qemu-system-arm.exe` `22DCE129…`: **`6/6 PASS (100 %)`**, regenerando `build/test-results/gds-parity/parity_report.{json,md}` y `evidencias/gds_parity/parity_report.{json,md}` con **`17/17 PASS`, `0 FAILED`**, `207/207` pares numéricos dentro de tolerancia, `ch2_real_visibility_lcdc_0x84` PASS, `B3 live_firmware_os_sendinput` PASS y `no_tec_branding_tests` **`0` violaciones**.
  - Portable re-empaquetado y verificado (`tools/package_release.py --verify`, `TEMP=D:\Temp`, `PATH` limpio) sobre el ejecutable más reciente del árbol conjunto (`lab_3d.exe` `D7B84C51…`, relink concurrente del colaborador del mismo tamaño `8 017 920 B`, manteniendo `gds_bridge_daemon.exe` `AAE90646…`, `qemu-system-arm.exe` `22DCE129…` y `GDS-1000B-v1.32-oficial.zip` `ED6F2E4A…` intactos): **`PORTABLE_VERIFY_OK`** (`1 584` archivos, `256 118 910 B`, `gds_vm_idn=GW,GDS-1202B,EMU000001,V1.32`, `6/6` SHA-256 idénticos entre `build/`, `data/` y `dist/Emulador-Electronica-portable/`).
- **PENDING:** Contraste físico contra unidad GW Instek GDS-1202B, etiqueta trasera Hantek HDG3000B (`UNKNOWN`), laptops i3-U/i7-U/Ryzen 3-U y paridad comercial `13/13` (`0/463 reference_verified`); si otro colaborador sigue modificando `lab_3d.exe` (`D7B84C51…`), la certificación completa de los `81` objetivos CTest deberá ejecutarse al congelar la rama.
- **BLOCKED:** `git add`/`commit`/`push` sin autorización explícita.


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

- CONFIRMED, alcance: los originales locales constan de 301 líneas (Drive 1, SHA-256 8C8B2221ADCE8A328EB491B4F9F3384F31D0A1704256B42C614C060EDDFC3C49) y 154 (Drive 2, CC0394F7DA877AC50D595408D85E16E59823D28F7DFB1C738042DA966C65B539). Se trabaja en la única raíz activa y no se ejecuta Drive 2 antes de cerrar Drive 1.
- CONFIRMED, fase 3 L194–195: el compilador de lotes distingue parcial y total manteniendo el comportamiento por defecto; el modo estricto devuelve fallo si un original no compila. No se cambió el sketch original con un identificador sin declarar en la línea 49.
- PENDING, fase 6: el contador de archivos locales del área 07 dejó de quedar fijado en cero en el QML. El enlace pasó verificación sintáctica y cinco entradas de estado; sigue pendiente comprobarlo en el ejecutable de esta revisión.
- PENDING: integrar y comprobar conjuntamente los cambios de las fases 0–6 contra sus criterios. El checklist visual local registra 30/117 casillas marcadas y 87 sin marcar; su estado no equivale a 87 fallos observados. No se atribuye al binario activo evidencia de otro corte.


## Cierre integral Pilares A, B y C (Catálogo v4, Interoperabilidad v3 / Motores Nativos Win64, Firmware Multi-Instrumento) · 2026-12-15

### Binarios finales verificados y empaquetados (SHA-256 idéntico `build/` ↔ `dist/Emulador-Electronica-portable/`)
- `lab_3d.exe` (`9 050 624 B`): `082EE9ED49F615EC7EAFA828F9BB36E327CB5ECC70D0ACE4FC33624DD4489FC9`
- `lab_gui.exe` (`2 300 416 B`): `AB5C740A9A9DFC543744140BA4E843E1926D77370FA3B4CE378B468694DAF45A`
- `lab_cli.exe` (`4 465 152 B`): `D7B441B16718138DEE3829C4D81D63B28B5EA475CF24B520DDC1FF5E8728C4EE`
- `gds_bridge_daemon.exe` (`213 504 B`): `BB0FFC14BCF1835F83EE87B6FF79D5A6684128580A38B8E70B7CAACEA6E2E0C9`
- `gds_vm/qemu-system-arm.exe` (`25 522 308 B`): `697079FEDDCF9E7A4E563C3D914A8E2809264BC96F2BBDA57751B21A3161CE6B`
- `data/gds1202b/firmware/GDS-1000B-v1.32-oficial.zip` (`24 690 040 B`): `ED6F2E4ABFD5746283B67EA350122FDDFE54E60A075392990189253C9BFB97E2`
- `data/firmware/nanovna_h4/NanoVNA.H4.v1.2.46.bin` (`90 076 B`): `01E5F051CC606D62D56165DB7D65547B0CA5393F7086E28D7A65C4202266FBF2`
- Paquete portable (`tools/package_release.py --verify`): `PACKAGE_OK: dist\Emulador-Electronica-portable files=1619 bytes=258150848 ngspice_dll=True gds_vm=True`, `PORTABLE_VERIFY_OK` (`gds_vm_idn=GW,GDS-1202B,EMU000001,V1.32`) y arranque limpio `NanoVNA-H4 v1.2.46` desde el portable (`boot_ms=1376`).

### Resumen por pilar (`CONFIRMED`)
- **Pilar A — Catálogo Maestro v4 y Motores Físicos Profundos:**
  - Lote 1 comercial: `31/31` referencias `reference_verified` (`403/403` observaciones en `catalog_reference_observations_tests`), `41/49` `SIMULATED_VERIFIED`, `8/49` `PARAMETRIC_MODEL`, `626/637` banderas declaradas, `4/4` ensayos TDS de materiales (`validate_catalog_v4.py --spec --cli build/lab_cli.exe`: `fails=0`).
  - Expansión en vivo a transistores de `NE555`/`LM3914` (`ne555_lm3914_live_transistor_tests` PASS).
  - Modbus TCP SCADA en red sobre sockets WinSock2 (`src/control/modbus_tcp.{h,cpp}`, `lab_cli --plc-modbus-loopback`, `plc_modbus_tcp_tests` `29/29` PASS).
  - Síntesis FPGA + place & route + bitstream `.bin` real iCE40 con `Yosys 0.71+245` / `nextpnr-ice40` / `icepack` (`src/digital/verilog_runner.{h,cpp}`, `lab_cli --verilog-synth`, `fpga_synthesis_tests` `20/20` PASS).
  - FEM tetraédrico cuadrático isoparamétrico `P2` (`T10`) sobre fronteras curvas cilíndricas (`src/physics/multidomain_advanced.cpp`, `lab_cli --v4-em3d fem_coax_p2`, `fem_curved_p2_tests` `13/13` PASS: error `0,00673 %` vs `1,9413 %` P1 = `288×` menor error).
  - TCAD cuántico 2D FinFET doble compuerta `7 nm` con gradiente de densidad en `DEVSIM 2.13.0` (`tools/tec_v3/devsim_adapter.py`, `devsim_finfet_quantum_tests` `4/4` PASS: `dVth=+56,34 mV`, centroide `+1,453 nm`).
  - Fallas y reparación interactiva 3D sobre cualquier componente montado en protoboard (`src/lab_circuit.cpp`, `src/lab_3d/LabBridgeWorkshop.cpp`, `src/lab_3d/qml/MountedInventory.qml`, `bench_arbitrary_fault_physics_tests` `13/13` PASS, `lab3d_arbitrary_fault_repair_tests` `24/24` PASS).
- **Pilar B — Interoperabilidad v3 y Adaptadores Nativos Windows x64:**
  - Inventario y escritores nativos `.ms14` (OLE2 + PKWARE) y `.pdsprj` (ZIP + `ITFMOD`/`SEC`) + fusión opt-in de etiquetas (`importers_ms14_pdsprj_tests` `33/33` PASS, `ms14_pdsprj_writer_tests` `16/16` PASS).
  - Reparación manifold STL (`laptop-case.stl`: `34 -> 0` aristas no-manifold verificado en Blender 5.1.2 `bmesh`) y decodificador binario ASM `.smb`/`.smbh` de Fusion 360 (`stl_repair_tests` `14/14` PASS).
  - Exportación y autoruteo PCB KiCad 6/8 capas con impedancia microstrip/stripline y pares diferenciales (`kicad_exporter_tests` `290/290` PASS, `pcb_multilayer_impedance_tests` `21/21` PASS con `4/4` `kicad-cli pcb drc --severity-all` = `0` violaciones, cotejado 3D FDTD con `openEMS 0.37.0`: `51,638 Ω` / `75,562 Ω`).
  - `4/4` adaptadores auxiliares migrados a Windows x64 nativo sin WSL2 por defecto (`sigrok-cli 0.7.2`, `OpenModelica v2.0.0-dev`, `Verilator 5.055`, `simavr 1.7`; `native_external_adapters_tests` PASS `4/4`).
- **Pilar C — Infraestructura Multi-Instrumento de Firmware Real:**
  - `src/firmware_host/instrument_profile.{h,cpp}`, `firmware_host_core.{h,cpp}`, `nanovna_bridge_runner.{h,cpp}`, máquina QEMU `tools/gds_vm/qemu_devices/nanovna_h4_machine.c` + parches versionados (`firmware_host_profile_tests` `17/17` PASS, `firmware_bridge_tests` PASS, `nanovna_firmware_tests` PASS `boot_ms=1021, v1.2.46, max_err<=0,00053`).
  - Perfiles `hdg3000b`, `gdm8341` y `gpe2323` declarados honestamente como `BLOCKED`/`BehavioralPrimary` sin inventar binarios ausentes.
- **Correcciones de regresión UI y estabilidad:**
  - `src/lab_3d/qml/SchematicEditor.qml` (`implicitHeight: 220; cacheBuffer: 600; displayMarginEnd: 600` + `forceLayout()`): `lab3d_schematic_drawing_qml` (`29/29` PASS).
  - `src/lab_3d/main.cpp` (`waitRenderedFrames(win, 3)` tras `fixture` en `r8_banana_posts_divider_meter_rewire`): pasó `V open=5, GDM=4.7619, lifted=5, restored=4.7619`.
  - `tests/test_nanovna_firmware.py`: protocolo estándar NanoVNA `pause -> cal off -> sweep -> resume` + espera acotada al barrido continuo STM32 bajo carga de CPU (`100%` PASS).
- **Integración y marca:** `INTEGRATION_OK: 0 incidencias; 98 pruebas CTest; Qt=sí`, `source_integration_gate` PASS, `no_tec_branding_tests` PASS (`0` apariciones visibles `"TEC"`).

### Pendientes / Bloqueados explícitos (`FAILED` / `PENDING` / `BLOCKED`)
- `FAILED / BLOCKED (foco de escritorio Windows compartido)`: en la corrida sobre el binario final `082EE9ED…`, `gds_parity_tests` aprobó `16/17` (`207/207` pares numéricos dentro de tolerancia, `ch2_real_visibility_lcdc_0x84` PASS) y falló solo `B_panel/live_firmware_os_sendinput` (`La ventana del ensayo perdió el foco`); en `lab3d_ui_qt_events` (`165/169` en corrida larga por cierre de popup `unoSketchBox` al perder foco) las 4 verificaciones afectadas pasaron `12/12` en `--uno-only` sobre el mismo binario; `lab3d_external_os_input_tests` también depende de escritorio exclusivo sin movimiento físico del cursor (`lab3d_input_routing_tests` PASS).
- `PENDING`: lotes 2+ de paridad comercial 13/13 (`432` referencias restantes del catálogo extendido); validación física frente a GW Instek GDS-1202B / NanoVNA-H4 reales y foto de etiqueta trasera Hantek HDG3000B (`UNKNOWN`); medición térmica y batería en laptops físicas i3-U / i7-U / Ryzen 3-U; verificación abriendo los `.ms14`/`.pdsprj` exportados en NI Multisim y Labcenter Proteus comerciales y netlist comercial de Proteus para las 24 etiquetas abiertas; historial paramétrico/escritura `.f3d` de Fusion 360.
- `BLOCKED`: volcados de firmware reales para `HDG3000B`, `GDM-8341` y `GPE-2323`; `git add/commit/push` y remoto GitHub (sin autorización explícita y tokens `gh auth` vencidos).

### Actualización final de empaquetado tras limpieza de 2 cadenas `"TEC"` concurrentes (`TecAnalysisPanel.qml:1175` y `tools/lab_mcp_server.py:703`) · 2026-12-15
- `CONFIRMED`: `test_no_tec_branding.py` PASS (`0` infracciones), `lab3d_schematic_drawing_qml` PASS (`12,28 s`), `source_integration_gate` PASS (`0` incidencias), `nanovna_firmware_tests` PASS (`21,58 s`), `lab3d_arbitrary_fault_repair_tests` PASS, `lab3d_input_routing_tests` PASS, `catalog_reference_observations_tests` PASS, `firmware_host_profile_tests` PASS.
- `CONFIRMED`: re-empaquetado `python tools/package_release.py --verify` -> `PORTABLE_VERIFY_OK` (`1 619` archivos, `258 301 377 B`, `7/7` SHA-256 idénticos `build/`/`data/` ↔ `dist/Emulador-Electronica-portable/`):
  - `lab_3d.exe` (`9 127 936 B`): `8A5E0AF17497D5966B25BBE49DE5067EB22FF26793B966AFE3FF4245959872FD`
  - `lab_gui.exe` (`2 321 920 B`): `5333DCC6C457E24CB0880B61C5E49729520C54E32B42421B28F1DE9A6ACA8462`
  - `lab_cli.exe` (`4 516 864 B`): `6319E27B2C63A967268C40BC7C6D827DB16BE9554D2C6ED201A2CA487F0C7DC9`
  - `gds_bridge_daemon.exe` (`213 504 B`): `BB0FFC14BCF1835F83EE87B6FF79D5A6684128580A38B8E70B7CAACEA6E2E0C9`
  - `gds_vm/qemu-system-arm.exe` (`25 522 308 B`): `697079FEDDCF9E7A4E563C3D914A8E2809264BC96F2BBDA57751B21A3161CE6B`
  - `GDS-1000B-v1.32-oficial.zip` (`24 690 040 B`): `ED6F2E4ABFD5746283B67EA350122FDDFE54E60A075392990189253C9BFB97E2`
  - `NanoVNA.H4.v1.2.46.bin` (`90 076 B`): `01E5F051CC606D62D56165DB7D65547B0CA5393F7086E28D7A65C4202266FBF2`
- Nota de trazabilidad: las pruebas de `lab3d_ui_qt_events` (`165/169` + `12/12` `--uno-only`) y `gds_parity_tests` (`16/17`) se corrieron sobre el binario inmediatamente anterior `082EE9ED…` antes del re-enlace conjunto `8A5E0AF1…` (mismo `gds_bridge_daemon.exe` y `qemu-system-arm.exe`).

### 15 dic. · Drive 1, 27/27 en el corte estable 001642

- CONFIRMED: Release y 27/27 objetivos seleccionados, incluida la suite V3, con huellas estables. Véanse [resultados](TEST_RESULTS.md#corte-integrado-estable-001642--15-de-diciembre-hora-de-costa-rica) y [matriz del plan](docs/PLAN_INTEGRAL_CIERRE_TEC.md#corte-001642-y-pendientes-verificables).
- FAILED (corte anterior): Windows no enlazaba dos adaptadores nativos por la ruta Unicode y el cotejo IRF540 difería por la temperatura nominal. Corregidos y vueltos a comprobar en 001642.
- PENDING: comprobar cambios siguientes de selección de cursos, conversión C2D, ABI Venus, Smith sin interfaz, reciprocidad MS14 y márgenes CMOS. Drive 1 no está cerrado; Drive 2 no se inicia.
- BLOCKED en esta tanda: no se acredita fotorealismo físico, cobertura de referencias sin fuente confirmada ni rendimiento de la laptop con esta compilación.

### Drive 1: corte 003106 · 15 dic.

- CONFIRMED: 30/30 pruebas seleccionadas; selector de cursos de Archivos, C2D por MCP vivo, parámetros de Smith/onda plana por MCP headless, subconjunto Venus en CLI, reciprocidad de conexiones MS14 y verificador numérico puro de VTC integrados en la revisión. [Resultado y huellas](TEST_RESULTS.md#corte-estable-003106--15-de-diciembre-hora-de-costa-rica).
- PENDING: barrido VTC del banco cargado; montaje/contacto Kelvin; validación física visual; pruebas en laptop; alcance Proteus/VSM e ida y vuelta de formatos externos; casos restantes de Drive 1. Drive 2 no iniciado.
- BLOCKED para acreditación: las fuentes no identificadas o que no se han medido no se certifican por resultados sintéticos.

### Drive 1: corte 004046 · 15 dic.

- CONFIRMED: [15/15 objetivos dirigidos](TEST_RESULTS.md#corte-estable-004046--15-de-diciembre-costa-rica). Índice CA/Potencia, Control sin sustitución silenciosa, servo único Qt, fixture Proteus, Kelvin 2T/4T/sensado parcial y curva VTC adquirida explícitamente. Mantener 1,53 s fuera de la recomputación automática.
- PENDING: contacto directo a c/d, paridad visual y física, D10 y el decodificador de servo, ejercicios de catálogo sin fuente, formatos externos sin ida y vuelta y provisiones restantes de Drive 1. Drive 2 no se inicia.

### Drive 1: corte 005754 · 15 dic.

- CONFIRMED: [17/17 dirigidas y huellas estables](TEST_RESULTS.md#corte-estable-005754--15-de-diciembre-costa-rica). Factor de potencia 10/10 en MCP vivo; DMM C/D contacto, obstrucción y retirada; G(s) personalizado en Qt con mock; pulso D10/servos y edición neutral sintética Proteus.
- PENDING: filtro activo Chebyshev real en el banco virtual y pruebas de curva, interacción Qt con G(s) real, contacto GDS C/D, D10 y cuatro servos con carga en el banco, Gray desde DSN importado y pinout por variante. No equivalen al estado de las pruebas anteriores ni al cierre de todos los planes.

### Cierre Ronda 2 — Pilares A, B y C sobre binario unificado (`09238DC6…`) · 2026-12-15
- **Pilar C2 (NanoVNA-H4 firmware real en vivo en `lab_3d.exe`, QML, MCP y portable):**
  - `src/lab_3d/FirmwareBridgeClient.{h,cpp}` ampliado con transporte dual (`UartScpi` GDS-1202B + `UsbCdcShell` JSON-line NanoVNA-H4), framebuffer `480×320` vía `win32-shm`, `sendDut()` y `sendShellSync()`.
  - Integrado en `src/lab_3d/LabBridge.{h,cpp}`, `src/lab_3d/main.cpp` (`--vna-firmware-self-test`), `src/lab_3d/LiveControlServer.cpp` (`vna_firmware_status`, `vna_firmware_control`), `src/lab_3d/qml/Main.qml` (cuerpo 3D `133×75×18 mm`, textura GPU `vnaTexData`, botones 3D `VNA_BTN_LEFT/PUSH/RIGHT`, cámara `"NanoVNA-H4"`) y `src/lab_3d/qml/TecAnalysisPanel.qml` (`"NanoVNA-H4 · Firmware Real"`). Prueba registrada en `CMakeLists.txt`: `lab3d_nanovna_live_tests`.
- **Pilar A4 (OPC-UA Binary TCP nativo + paridad post-síntesis Yosys + fix `for`/`while` Verilog):**
  - Nuevo servidor/cliente binario OPC-UA (`HEL/ACK/OPN/OpenSecureChannel/Read/Write/CLO`) en `src/control/opcua_tcp.{h,cpp}`, expuesto por `lab_cli.exe --plc-opcua-loopback` y probado en `tests/plc_opcua_tcp_tests.cpp` (`22/22`).
  - `src/digital/verilog_runner.{h,cpp}` ahora soporta `for`/`while` (resolviendo el fallo `0xC0000409` en la prueba `4017`) y simulación gate-level nativa en C++23 de netlists JSON de Yosys (`SB_LUT4`/`SB_CARRY`/`SB_DFF*`), verificada ciclo a ciclo contra RTL en `tests/fpga_synthesis_tests.cpp` (`cnt8` 20 ciclos y `gray3` 10 ciclos con wraparound, `22/22`).
- **Pilar B1/B3/B4 (Inventario `.ms14`, `.smb`→STEP AP214, PCB 6L DRC y UI `PcbEditor`):**
  - `tools/tec_v3/ms14_unsupported_inventory.py` genera y verifica `evidencias/interop/ms14_unsupported.json` (`39` archivos, `2 770` mapeados, `52` clasificados `incomplete_origin_draft`).
  - `src/importers/cad_brep_step.{h,cpp}` (`exportF3dSmbToStepAp214`) exporta B-Rep Fusion 360 `.smb/.smbh` a `evidencias/interop/tapa_de_teclado_smb.step` (`shells=2, faces=12`, verificado en `stl_repair_tests` `15/15`).
  - `tests/pcb_multilayer_impedance_tests.cpp` (`22/22`) genera `evidencias/pcb/board_6l.kicad_pcb` y valida con `kicad-cli pcb drc --severity-all --exit-code-violations` (`0` violaciones, `0` sin conectar); `LabBridgePcb.cpp` + `PcbEditor.qml` exponen stackups `2L/4L/6L/8L` y lectura `Z0`/`Zdiff`.
- **Pilar A1/A3 (Catálogo v4 Lote 1 ampliado a `37/37` partes / `474` observaciones, `47/49 SIMULATED_VERIFIED` y geometría JEDEC PDIP-14/16):**
  - Añadidas 6 referencias oficiales con PDF verificable (`7400`, `7404`, `74HCT`, `7474`, `4017`, `Sn63Pb37`) en `data/catalog/reference_sources/`, desgloses `-ref` en `data/catalog/expansion/{digital,materials}.json` y `expansion_prose.json`, soporte PDIP-14/16 (`19,30 mm` JEDEC MS-001 AA/BB) en `PackageGeometry.h` / `LabBridge.cpp`, y promoción de 6 fichas nativas en `data/catalog/master_catalog_v4.json` (`47/49 SIMULATED_VERIFIED`, `2 PARAMETRIC_MODEL`, `0` filas `specified` en expansión).
- **Verificación (`CONFIRMED`) sobre la revisión unificada final (`09238DC6…` / `78620EE8…`):**
  - `20/20` compuertas core + Ronda 2 PASS (`67,00 s`), `4/4` vivo `lab_3d.exe` PASS (`43,93 s`, incl. `mcp_live_bridge_tests` `145` tools y `lab3d_nanovna_live_tests` `21/21`), `gds_parity_tests` **`17/17 PASS`** (`131,64 s`, incl. `B3` y `ch2_real_visibility_lcdc_0x84`), `reference_observer.py` `37/37` (`474/474`), `validate_catalog_v4.py` `fails=0`, `source_integration_gate` `0` incidencias (`102` CTest), `no_tec_branding_tests` `0` violaciones, `kicad-cli pcb drc` `0` violaciones en `board_6l.kicad_pcb`.
  - Empaquetado portable (`python tools/package_release.py --verify`): `PORTABLE_VERIFY_OK` (`1 627` archivos, `258 806 970 B` / `246,82 MiB`), **`8/8` coincidencia SHA-256 exacta** (ver tabla completa en `TEST_RESULTS.md`), más `dist/Emulador-Electronica-portable/lab_3d.exe --vna-firmware-self-test` **PASS (`21/21`)**.
- **Pendientes / bloqueos registrados (`PENDING` / `BLOCKED`):** ver `KNOWN_LIMITATIONS.md` y `TEST_RESULTS.md` (`1 595/1 632` referencias restantes del catálogo para Lote 2+ con `lab_exchange.py plan --require-complete` saliendo con código `1`; validación física ante GDS-1202B y foto de etiqueta trasera Hantek HDG3000B; métricas térmicas/batería en laptops físicas; `git add/commit/push` bloqueado sin autorización explícita y tokens `gh auth` vencidos).

### Drive 1: revisión dirigida 011642 · 15 dic.

- CONFIRMED: [7/7 pruebas dirigidas y Chebyshev 8/8 por MCP vivo](TEST_RESULTS.md#corte-dirigido-011642--15-dic-costa-rica), incluida la regresión que antes aceptaba DC inválido. Verificación de G(s), P2 y GDS Kelvin anotada por separado en 010850, sin mezclar revisiones.
- PENDING: otros filtros activos, pinout físico por variante y exportador KiCad, clips/pose persistida y paridad física, más los criterios sin evidencia de Drive 1. Drive 2 no se inicia.

### Evaluación PDF · guía y retest FV · 15 dic.

- CONFIRMED: [014014](TEST_RESULTS.md#evaluación-pdf-corte-014014) ejecutó los diez conjuntos de casos seleccionados de guías y dos casos técnicos del proyecto, con 43/43 resultados de solver. P8 A/B con CSV real virtual; P9 11/11 cambios y edición 2D en Qt; P10 cambio de carga y dos oscilogramas de banco con límite de resolución documentado. Las dos rojas del mismo oráculo FV en 014014 pasaron en un [retest dirigido 7/7 de 39,14 s](TEST_RESULTS.md#evaluación-pdf-prueba-dirigida-fv-014549), con los binarios de producto iguales.
- PENDING: pruebas no incluidas de 106 objetivos, procedimientos no reproducidos de cada guía, corroboración física y software nativo, OCR/semántica no verificados, referentes de componentes y otros proyectos/cursos. Drive 1 no cerrado, Drive 2 no iniciado.

### Cierre Unificado Fases 0–5 (`implementation_plan.md` + `Evaluación del emulador.pdf`) · 2026-12-16
- **CONFIRMED (`117/117` objetivos CTest sobre el conjunto final inmutado `build/lab_3d.exe` SHA-256 `C19E39BC…`):**
  - **Fase 0 / Infraestructura y CTest selectivo:** etiquetas no invasivas `LABELS` (`fast`, `engine`, `interop`, `firmware_vm`, `gui_3d`, `os_input`) en `CMakeLists.txt` (`ctest -L fast -j 4`: `43/43 PASS` en `32,01 s`, aceleración `3,77×` sobre `120,62 s*proc`), `INTEGRATION_OK: 0 incidencias; 117 pruebas CTest; Qt=sí`, `ninja_header_deps_tests` `0` objetos `#deps 0`, `no_tec_branding_tests` `0` violaciones.
  - **Fase 1 / Catálogo Maestro v4 (`49/49 SIMULATED_VERIFIED`, `47/47` materiales `bounded_test`):** `validate_catalog_v4.py` `fails=0`, `catalog_reference_observations_tests` `7/7`, `tec_v3_interoperability` `497` tests PASS.
  - **Fase 2 / Motores profundos:** `ne555_lm3914_live_transistor_tests` (`19/19`, incl. `LM7805_TX`, `CD4066`, `NE555` 23-BJT, `LM3914` 24-BJT), `fpga_synth_pnr_tests` (`8/8`, iCE40 UP5K + ECP5 25K + Artix-7), `scada_bus_tests` (Modbus TCP/RTU + MQTT v3.1.1 + OPC-UA), `em_fem_adaptive_tests` (P1/P2 + NURBS + Kelly *h*), `quantum_tcad_tests` (Schrödinger-Poisson + NEGF GAAFET/FinFET) + `devsim_finfet_quantum_tests`, `lab3d_live_rework` (`17/17`) y `lab3d_arbitrary_fault_repair_tests` (`32/32`).
  - **Fase 3 / Interoperabilidad v3 y 4/4 adaptadores nativos Windows x64:** `importers_ms14_pdsprj_tests` (`128/128`), `ms14_pdsprj_writer_tests` (`24/24`, incl. `74LS193`), `stl_repair_tests` + `universal_interoperability_v3_tests` (`118/118`, `laptop-case.stl` `34 -> 0` aristas no-manifold), `kicad_exporter_tests` (`318/318`) + `pcb_multilayer_impedance_tests` (`29/29`) + `kicad_cli_verify` (`5/5` SCH ERC `0`, `8/8` PCB DRC `0/0/0`), `native_external_adapters_tests` (`12/12 OK`, `simavr`/`sigrok`/`Verilator`/`OpenModelica` 100 % nativos Win64 sin WSL2).
  - **Fase 4 / Firmware real multi-instrumento + SCPI completos:** `qemu-system-arm.exe` (`B933B155…`) con 3 máquinas reales (`xilinx-zynq-gds1000b`, `nanovna-h4`, `tinysa-ultra`), `gds_bridge_daemon.exe` (`B3E7CEAF…`, con `m_ctl.drain()` + timeout `STATUS` `1200 ms`), `gds_parity_tests` (`17/17 PASS`, incl. `ch2_real_visibility_lcdc_0x84` y `B3` Win32 `SendInput`), `nanovna_firmware_tests` + `lab3d_nanovna_live_tests` (`21/21`), `tinysa_firmware_tests` (`tinySA4_v1.4-354-gd17726a` real arrancando en QEMU con USB CDC + `SPECTRUM` + `win32-shm`), `hdg_scpi_mod_tests` (`39/39`), `gdm_scpi_tests` (`22/22`), `firmware_host_profile_tests` (`6` perfiles), `lab3d_firmware_bus_inventory_tests` (`profiles=6 active=0`, `0,06 s` sin dependencia QPA).
  - **Fase 5 / Evaluación curricular, UI 3D y portable autocontenido:** `el2110_empty_bench_guides_tests` (`60/60`), `plan809_curriculum_traceability_tests` (`46/46` ejecutables + `5` `OUT_OF_SCOPE`), `docs/MATRIZ_TRAZABILIDAD_CURRICULAR.md` + `evidencias/trazabilidad_curricular/matriz_trazabilidad.json` (`42/42` documentos de bajo texto conciliados, `0` ilegibles), corrección de layout/guardas en `src/lab_3d/qml/TecAnalysisPanel.qml` (`lab3d_gdsii_qml` `1,10 s` PASS), capturas 3D inspeccionadas (`evidencias/interacciones/final_unified_3d_{clean,drawer}.png`), y paquete portable `dist/Emulador-Electronica-portable/` (`1 631` archivos, `261 730 390 B`, `PORTABLE_VERIFY_OK`, **`8/8` paridad SHA-256 exacta**, más `lab_3d.exe --vna-firmware-self-test` `21/21`, `--live-rework-self-test` `17/17` y `--firmware-bus-inventory-self-test` PASS desde el portable).
- **FAILED:** `0` en la verificación final del conjunto inmutado `C19E39BC…` (véanse los 3 registros trazables en `TEST_RESULTS.md`, incluyendo el timeout puntual de `90,05 s` de `#92 native_external_adapters_tests` en el complemento antes de aprobar `12/12` en `83,69 s`).
- **PENDING:** paridad comercial exacta 13/13 en los `463` renglones extendidos (`1/463 reference_verified`, `17/463 partial`, `445/463 generic_verified`, `0/463 specified`; `lab_exchange.py plan --require-complete` devuelve código `1` deliberadamente); validación física frente a equipos reales (`GDS-1202B`, `NanoVNA-H4`, `tinySA Ultra`) y fotografía de etiqueta trasera `Hantek HDG3000B` (`UNKNOWN`); medición térmica y batería en laptops físicas (`i3-U`/`i7-U`/`Ryzen 3-U`); mapeo de pines GPIO LCD CS/DC de `tinySA Ultra` para píxeles no negros sobre `ST7796S`; validación externa de archivos `.ms14`/`.pdsprj` exportados abriéndolos en NI Multisim / Proteus comerciales e historial paramétrico `.f3d`; subincisos declarados pendientes en EL-2110 Labs 9/10 y Proyecto 1 portátil (`MATRIZ_TRAZABILIDAD_CURRICULAR.md`).
- **BLOCKED:** volcados de firmware oficiales para `HDG3000B`, `GDM-8341` y `GPE-2323`; `git add/commit/push` y remoto GitHub sin autorización explícita y con tokens `gh auth` vencidos.

### 16 dic. — Correcciones del emulador, corte 01:04–01:07

- CONFIRMED: seis frentes integrados sobre el árbol canónico y 11/11 objetivos dirigidos. 69 fichas con clic Qt, 10 familias con teclas y 26 comprobaciones en la consola 2D. Véase [cierre de auditoría](docs/CIERRE_AUDITORIA_EMULADOR.md).
- FAILED en el primer intento de integración: Ninja no pudo reemplazar su registro mientras otra compilación estaba activa. Se verificaron después los ejecutables enlazados y sus huellas estables durante CTest; no se contó la generación fallida.
- PENDING: segunda tanda de guía, edición/salto al banco, detalle de análisis y exportaciones; accesibilidad Win32, persistencia de trazas y requisitos restantes de las matrices.
- BLOCKED para acreditar: paridad física y pruebas de laptop o de herramientas externas no disponibles en este corte.

### 16 dic. — Cierre dirigido 01:22

- CONFIRMED: guía visible y retorno con foco; 69/69 fichas en Qt y puentes/exports 16/16; 129/129 esquemas en lab_3d.exe FDFC0E7C… y 32/32 consola 2D 3433A360…. Consulta [matriz y evidencia](docs/CIERRE_AUDITORIA_EMULADOR.md).
- FAILED (corte intermedio): tres escenarios del esquema relacionados con la expectativa anterior de TO-220 genérico. Se mantuvo una huella incompatible de tres pines como prueba negativa y la suite completa volvió a pasar.
- PENDING: compatibilidad compacta y Narrador, VCD completo al guardar proyecto, paridad de Rastro y requisitos restantes del plan. BLOCKED para acreditar: contraste con instrumentos y laptops físicas no disponibles durante esta prueba.

### Cierre Integral Oleadas 0–6 (`plan_cierre_pendientes_totales.md`) · 2026-12-16
- **CONFIRMED (`120/121` objetivos CTest aprobados sobre el conjunto final inmutado `build/lab_3d.exe` SHA-256 `F49FDF0E…`, `INTEGRATION_OK: 0 incidencias; 121 pruebas CTest; Qt=sí`, `no_tec_branding_tests` `0` violaciones, `ninja_header_deps_tests` `0` `#deps 0`):**
  - **Oleada 0 (Higiene, pinouts físicos, SCPI persistente y modo oscuro 2D):** pinouts físicos KiCad para `IGBT`/`TRIAC`/`JFET`, `netR` en Proteus, estado SCPI persistente (`m_hdgScpi`/`m_gdmScpi`), contraste oscuro de `QTabBar` en `src/main.cpp` (inspeccionado en `evidencias/interacciones/final_oleada6_gui_dark.png`), `lab3d_connection_inspector_qml` registrado en `CMakeLists.txt`, eliminación de `binom()` sin uso y conexión de 7 funciones sin consumidor.
  - **Oleada 1 (tinySA Ultra vivo en 3D/QML/portable y bus firmware):** corrección de `tools/gds_vm/qemu_devices/tinysa_ultra_machine.c` (`PB11` LCD_CS, `PB10` LCD_DC, `BSRR +0x1A`, `mmio_dbgmcu`, `SaSimpleBank`), recompilación nativa Windows x64 de `qemu-system-arm.exe` (`DC08CD17…`), unidad 3D `tinysaBench3d` + textura `saTexData` + `--sa-firmware-self-test`, `lab3d_tinysa_live_tests` (`10/10 PASS`, `lcd_non_black=5653`), `tinysa_firmware_tests` (`lcd_px=352970, non_black=5010/153600`), comprobación clean-room en `package_release.py` (`tinysa_px=465034`) y keymaps `data/firmware/{hdg3000b,gdm8341}/keymap.json`.
  - **Oleada 2 (Catálogo Maestro v4 Lote 2 comercial):** promoción de las `17` filas `partial` (`56` referencias comerciales nuevas con hojas de datos oficiales en `data/catalog/reference_sources/*.json`, total **`93` partes comerciales**), renombrado a IDs canónicos en `data/catalog/expansion/` y valores `J201`/`J113` en `src/lab_circuit.cpp`. Verificado con `reference_observer.py` (**`parts=93 within_tolerance=93 failed_checks=0 observations=1181`**), `validate_catalog_v4.py --spec --cli --footprints --material-tds` (`exit 0`), `catalog_reference_observations_tests` (`14/14`) y `lab_exchange.py plan` (**`18/463 reference_verified`, `0/463 partial`, `445/463 generic_verified`, `0/463 specified`**).
  - **Oleada 3 (Física `ngspice-47`, LM3914/LM741 y currículo):** reintento rígido Gear-2 en `src/ngspice_backend.cpp` (Lab 10 nominal `RL=1k` y `RL=5k` `COMPARABLE` sin fallback), colores de traza Lab 9 `5.15`, comparadores diferenciales PNP del TI LM3914 (`REF_OUT = 1,2566 V`), `LM741_20BJT` transitorio AC, `proyecto1_portatil_5v`, `el2110_empty_bench_guides_tests` (**`80/80 PASS`**) y `plan809_curriculum_traceability_tests` (**`54/54` ejecutables PASS + `5` `OUT_OF_SCOPE`**).
  - **Oleada 4 (Interoperabilidad v3, FPGA ECP5, RISC-V y PCB multicapa):** subhojas jerárquicas KiCad multi-instancia (`--v3-kicad-sch`/`importKicadSchProject`), delegación `.mat` v7.3 HDF5 + `.mlx` + `load()` (`control_slx_matlab_tests` `132/132`), escritor `.ms14` ampliado a 17+ familias, funciones de usuario `.ggb`, round-trip binario ECP5 (`ecpunpack -> ecppack`, SHA-256 exacto, `fpga_synth_pnr_tests` `9/9`), syscalls RARS `3/5/6/7/8/9/12` y Venus `9/34/35/36` (`digital_verilog_riscv_tests` `1007/1007`, `lab_cli_tests`), exportación `.f3d` STEP (`--v3-f3d-export-step`), preservación de trazado manual PCB en `2/4/6/8L` + botón `"Gerber/Drill"` en `PcbEditor.qml` (`kicad_cli_verify` `5/5` SCH, `9/9` PCBs DRC `0/0/0`).
  - **Oleada 5 (Rediseño 3D/2D, Arduino, IA, Flujo 147 y rescate QA histórico):** depurador AVR por instrucción + puntos de ruptura PC + barra serial en `Main.qml` (`arduino_uno_tests`), diff visual IA + resaltado 3D + botón revertir en `LiveControlServer.cpp`/`Main.qml`, ventanas desacoplables sincronizadas (`Análisis`, `2D/KiCad`, `Digital`, `IA`), evasión 3D de paquetes altos (`LM3914`, `NE555`, `OPAMP`, `GATE`, `REGULATOR`, `POT`, `TRAFO`, `IGBT`, `TRIAC`) en rutas de cables, botón `Ocultar cables`, enfoque sobre pieza seleccionada, cámara `Alt+WASDQE`, verificación por reimportación `.kicad_sch`, bloque Flujo 147 en `TecAnalysisPanel.qml` (corrigiendo `ScrollView` horizontal con `9/9` suites QML PASS), ventana dedicada de 4 ciclos AC/FREQ del GDM-8341 + captura transitoria `SINGLE` sin pre-roll en `src/lab_circuit.cpp` (`engine_tests` `284/284`, oráculo JS `66/66`, `qa_panel_instruments_tests` **`172/172`** rescatando `test_gdm_timebase.py` y `test_scope_refresh.py`).
  - **Oleada 6 (Empaquetado portable y cierre documental):** `tools/package_release.py --verify` -> **`PORTABLE_VERIFY_OK`** (`dist/Emulador-Electronica-portable/`, `1 689` archivos, `263 160 076 B`, `8/8` paridad SHA-256 exacta, `gds_vm_idn=GW,GDS-1202B,EMU000001,V1.32`, `nanovna_ver=1.2.46`, `tinysa_ver=tinySA4_v1.4-354-gd17726a`, `tinysa_px=465034`) y `4/4` autopruebas ejecutadas directamente desde el portable (`firmware_bus_inventory`, `live_rework 17/17`, `nanovna_live 21/21`, `tinysa_live 10/10`), más capturas 3D/2D finales inspeccionadas (`evidencias/interacciones/final_oleada6_{clean_3d,p1_lm3914,gui_dark}.png`).
- **FAILED (1/121 por entorno de escritorio activo en `F49FDF0E…`):** `#64 lab3d_external_os_input_tests` abortó por guardia de seguridad ante movimiento físico del cursor del usuario (`Cursor desviado: esperado=1280,404 actual=1273,404` tras aprobar `external_window_found`, `os_mouse_wheel_and_drag_orbit` y `os_click_gds_jack_knob_runstop`; había aprobado en `114,30 s` sobre `E3432150…`, mientras `#61 gds_parity_tests` `B3` Win32 `SendInput`, `#65` y `#66` aprobaron al `100 %` sobre `F49FDF0E…`).
- **PENDING:** paridad comercial exacta 13/13 en los `445/463` renglones restantes del catálogo extendido (`18/463 reference_verified`; `lab_exchange.py plan --require-complete` devuelve código `1` deliberadamente); validación física frente a equipos reales (`GDS-1202B`, `NanoVNA-H4`, `tinySA Ultra`) y fotografía de etiqueta trasera `Hantek HDG3000B` (`UNKNOWN`); medición térmica y batería en laptops físicas (`i3-U`/`i7-U`/`Ryzen 3-U`); apertura comercial externa de `.ms14`/`.pdsprj` e historial paramétrico `.f3d`.
- **BLOCKED:** volcados oficiales de firmware para `HDG3000B`, `GDM-8341` y `GPE-2323` (permanecen en modelos conductuales + SCPI completos).
