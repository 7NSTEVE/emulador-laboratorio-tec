# Estado Técnico — Emulación Viva del Firmware Oficial GW Instek GDS-1202B (V1.32) en Windows x64 Nativo e Integración Opt-In con `lab_3d.exe`

_Consolidado técnico vigente: 2026-12-15. Documento único sin mezcla de métricas históricas ni referencias obsoletas a WSL2/Python en el runtime de usuario final._

- **Estado vigente (`CONFIRMED`):** **`NATIVE_WIN64_VM_VERIFIED` + `WIN32_SHM_60FPS_VERIFIED` + `PARITY_17_OF_17_VERIFIED` + `PORTABLE_SELF_CONTAINED_VERIFIED`**
  - Modelo instanciado: **`GW Instek GDS-1202B`** (`200 MHz`, `2 canales`, `1 GSa/s`, `5 ns/div`, `Firmware V1.32`, `*IDN? -> GW,GDS-1202B,EMU000001,V1.32`).
  - Modo por defecto de `lab_3d.exe`: motor determinista nativo C++23/`ngspice-47` y renderizador `ScreenRenderer.cpp` (`1600×960`).
  - Modo de firmware real: **estrictamente opt-in** (`--gds-firmware-live`, `--gds-firmware-bridge 127.0.0.1:<puerto>`, botón UI `"FW Real"` o herramienta MCP `gds_firmware_start`), operando exclusivamente sobre loopback `127.0.0.1`.

---

## 1. Arquitectura Nativa Vigente (`Windows x64`, cero WSL2 y cero Python en runtime destino)

El binario oficial sin modificar `/usr/bin/gds1000b` (`16 862 004 B`, SHA-256 `7693c250007ee1a9268fc665be48ed561d174e9db0bc1395e7b850940d0d3386`) y `kernel.uImage` (`Linux 3.12.0-xilinx`) se extraen y verifican en memoria desde `data/gds1202b/firmware/GDS-1000B-v1.32-oficial.zip` directamente por el demonio nativo C++23 `build/gds_bridge_daemon.exe` (`src/gds_vm/gds_bridge_daemon.cpp`), que construye `virtual-nor.dtb` (`libfdt-1.dll`), `ephemeral.cpio.gz` (`liblzo2-2.dll` + `zlib1.dll`, `tmpfs` en `/home/dso/`, `bwconf=0x02` = `200 MHz`, `SYSINFO.FIX` = `GDS-1202B`, `sched_rt_runtime_us=90000`, `sched_rt_period_us=100000`, `stty raw` en `/dev/ttyPS0` y `/dev/ttyGS0 -> /dev/ttyPS0`) y `blank-user.raw` (`64 MiB`), lanzando `gds_vm/qemu-system-arm.exe` dentro de un Windows Job Object (`JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE`).

### Fuentes versionadas de QEMU (`tools/gds_vm/`)

Las modificaciones sobre QEMU `10.0.0` upstream están consolidadas en parches unificados versionados (sin parcheo ad-hoc por cadenas):
- `tools/gds_vm/patches/0001-hw-misc-gds1000b-meson.patch`: registro de dispositivos en `hw/misc/meson.build`.
- `tools/gds_vm/patches/0002-cadence-uart-64b-fifo.patch`: ampliación del FIFO RX/TX UART de `16 B` a **`64 B`** en `include/hw/char/cadence_uart.h` conforme al Zynq-7000 TRM UG585 §19.2.
- `tools/gds_vm/patches/0003-xilinx-zynq-gds1000b-machine.patch`: máquina `xilinx-zynq-gds1000b` en `hw/arm/xilinx_zynq.c` (`256 MiB` DDR mapeados, `124 MiB` lowmem, DTB en `0x03e00000`, `0x07c00000` vmem, `0x08000000` DDR de adquisición).
- `tools/gds_vm/qemu_devices/{gds1000b_vm.h,gds1000b_fpga_core.c,gds1000b_lcdc.c,gds1000b_iofpga.c}`: periféricos PL FPGA virtuales.

### Mapa de dispositivos MMIO y transporte

| Componente | Dirección / Canal | Función verificada |
| --- | --- | --- |
| `xilinx-zynq-gds1000b` (`hw/arm/xilinx_zynq.c` + `cadence_uart.h`) | DDR `256 MiB` (`124 MiB` lowmem + DTB `0x03e00000` + vmem `0x07c00000` + acq `0x08000000`); FIFO UART `64 B` | Arranque determinista sin `Bad page state` ni kernel panic (`11,50 s` pared / `9,26 s` uptime guest hasta `*IDN?`). |
| `gds1000b-lcdc` (`tools/gds_vm/qemu_devices/gds1000b_lcdc.c`) | `0x88800000` (`0x10000` B); **`+0x0084`** máscara real `CH1..CH4`, **`+0x0088`** máscara `REF1..REF4` | Compositor RGB565 de 3 capas con caché `O(1)` de LUT alpha/chroma-key (`64 KiB`), controlador PL Ring DMA (`+0x8000..+0x8020`, `10 000` muestras `uint8` por canal centradas en `128` a `25 códigos/div`), rasterizador dual CH1+CH2 (`750×400`) que **respeta estrictamente el bit real `LCDC + 0x0084`** (`(ch_disp_mask >> ch) & 1`, sin heurísticas por señal) y escritura directa a memoria compartida Win32 `Local\gds1000b_fb_*` (`800×480×3` RGB888). |
| `gds1000b-iofpga` (`tools/gds_vm/qemu_devices/gds1000b_iofpga.c`) | `0x7882ff00` | Cola FIFO de botones/encoders (`KEY`, `KEYCLEAR`, `ENC`), maestro SPI, FRAM virtual `FM25CL` (`32 KiB`), sensor `LM95071`, LEDs frontales (`dev_id=8`), `+0x20=0` (2 canales GDS-1202B), `+0x50=0x000c`, `ch_disp_mask` en `STATUS` y canal de control no bloqueante `gdsctl`. |
| `gds1000b-fpga-core` (`tools/gds_vm/qemu_devices/gds1000b_fpga_core.c`) | `0x78800000` | `FPGA1 version(2K)=43` (`+0x400`), ready+PLL (`+0x408=5`), contador de frecuencia `1 GHz` (`+0x40c..+0x414`), disparo (`+0x128=0x0004`), sincronización DDR de adquisición `0x08000000 + (ch<<25)` e inyección `SCREEN` sin signo (`uint8`). |
| `gds_bridge_daemon.exe` (`src/gds_vm/gds_bridge_daemon.cpp`) | Loopback TCP `127.0.0.1:<puerto>` + Win32 SHM `Local\gds1000b_fb_<pid>_<puerto>` | Expone `STATUS`, **`RENDER`/`FRAME_SHM`** (cero-copia Win32 SHM con throttle `16 ms`, hasta `~60 FPS`), `FRAME` (`GDSF` legacy compatible), `BTN`, `KNOB`, `KNOBPUSH`, `SCPI` (con barrera `*IDN?` tras setters pesados y `KEYCLEAR` antes de `*RST`), `SYNC`, `SCREEN`, `QUIT` y `--watch-stdin`. |
| `FirmwareBridgeClient` (`src/lab_3d/FirmwareBridgeClient.{h,cpp}`) | Cliente Qt `QTcpSocket` + `OpenFileMappingA(FILE_MAP_READ)` | Adjunta automáticamente la memoria compartida Win32 (`frame_transport: "win32-shm"`) en `127.0.0.1` con sondeo `16 ms` y respaldo automático a `tcp-gdsf` cuando no hay memoria compartida (p. ej. servidor mock de `firmware_bridge_tests`). |

---

## 2. Procedencia SHA-256 de los Binarios Finales Verificados (`2026-12-16` · Oleadas 0–6)

Todas las verificaciones finales (`120/121` objetivos CTest aprobados sobre el juego binario final inmutado; `#64 lab3d_external_os_input_tests` interrumpida únicamente por movimiento físico del ratón durante sesión activa tras aprobar en `114,30 s` sobre el build previo `E3432150…`; `gds_parity_tests` `17/17 PASS` incl. `B3` Win32 `SendInput`, `nanovna_firmware_tests`, `tinysa_firmware_tests`, `lab3d_nanovna_live_tests` `21/21`, `lab3d_tinysa_live_tests` `10/10`), capturas 3D/2D y verificación portable (`1 689` archivos, `263 160 076 B` / `250,97 MiB`) fueron ejecutadas **sin recompilaciones posteriores** sobre los siguientes artefactos exactos (verificados byte a byte entre `build/`, `data/` y `dist/Emulador-Electronica-portable/`):

| Artefacto | Tamaño (bytes) | SHA-256 | Coincidencia en portable |
| --- | ---: | --- | --- |
| `build/lab_3d.exe` | `10 770 944` | `f49fdf0e9edf6a4a4dbc6ea1b2e08db23ed7c462af26312955c9ebf98180fa59` | `CONFIRMED` (idéntico) |
| `build/lab_gui.exe` | `2 659 840` | `a82450165ef345ac51a97c20bbbbbe6730445c7717bae5ffc251b4d94e5fcda1` | `CONFIRMED` (idéntico) |
| `build/lab_cli.exe` | `5 467 136` | `9e1263cf2f6e5fb18b4f97d3bf74c889de122c3d00097764add6b570e08f9692` | `CONFIRMED` (idéntico) |
| `build/gds_bridge_daemon.exe` | `263 168` | `b8bb87afe8b8617220fe370fa9e76eb7d05861dbaa4284ee435817263136e369` | `CONFIRMED` (idéntico) |
| `build/gds_vm/qemu-system-arm.exe` | `25 545 860` | `dc08cd17ab3aa732fc89f719b9224907f0eb3fb2d4b6c8ba0617d26ba1d67714` | `CONFIRMED` (idéntico) |
| `data/gds1202b/firmware/GDS-1000B-v1.32-oficial.zip` | `24 690 040` | `ed6f2e4abfd5746283b67ea350122fddfe54e60a075392990189253c9bfb97e2` | `CONFIRMED` (idéntico) |
| `data/firmware/nanovna_h4/NanoVNA.H4.v1.2.46.bin` | `90 076` | `01e5f051cc606d62d56165db7d65547b0ca5393f7086e28d7a65c4202266fbf2` | `CONFIRMED` (idéntico) |
| `data/firmware/tinysa_ultra/tinySA4_v1.4-354-gd17726a.bin` | `212 492` | `1505172ee3f4f773a3182f7d02284f63ba32e22d29706c7c2ab8267f7e4c1801` | `CONFIRMED` (idéntico) |

Además de `xilinx-zynq-gds1000b`, el mismo binario `qemu-system-arm.exe` integra `nanovna-h4` (`NanoVNA-H4 v1.2.46`, `lcd_non_black=12828`) y `tinysa-ultra` (`tinySA4_v1.4-354-gd17726a`, pines `PB11` LCD_CS / `PB10` LCD_DC + `BSRR +0x1A` + `mmio_dbgmcu`, `480×320` en vivo vía `win32-shm` con `lcd_non_black=5653` y `tinysa_px=465034` en portable limpio, más unidad 3D `tinysaBench3d` en `lab_3d.exe` y `lab3d_tinysa_live_tests` `10/10 PASS`). `gds_bridge_daemon.exe` incorpora drenaje previo del canal de control `m_ctl.drain()` + timeout `STATUS` de `1200 ms`.

Artefactos internos verificados en memoria por `gds_bridge_daemon.exe` al extraer el ZIP oficial:
- `gds1000b_V1.32.upg`: `2cee9e66ce63372ad88ed36db714b5541cd2d01fbdcec809b81f79c80d065dd5`
- `kernel.uImage` (`Linux 3.12.0-xilinx`): `78eb11c7e46ca8626df59ae3b2d1564cf6f8252f95f499023339aeee749281d2`
- `original-board.dtb`: `da5b47c2e143e6fd0f3ee70709de2f0556b1163ee3c207e4c731fd29dfc050a2`
- `/usr/bin/gds1000b` (`16 862 004 B`): `7693c250007ee1a9268fc665be48ed561d174e9db0bc1395e7b850940d0d3386`

---

## 3. Separación Honesta: Runtime Portable Nativo vs Herramientas de Desarrollo y Adaptadores Auxiliares

| Subsistema | Dependencia en equipo destino (Portable) | Estado / Nota técnica |
| --- | --- | --- |
| `lab_3d.exe` + `lab_gui.exe` + `lab_cli.exe` + `ngspice-47` | **Windows x64 nativo** (0 WSL2, 0 Python) | `CONFIRMED` en `dist/Emulador-Electronica-portable/` con `PATH` limpio `C:\Windows\System32;C:\Windows`. |
| Firmware GDS-1202B V1.32 (`gds_bridge_daemon.exe` + `gds_vm/qemu-system-arm.exe` + ZIP oficial) | **Windows x64 nativo** (0 WSL2, 0 Python) | `CONFIRMED` (`PORTABLE_VERIFY_OK`, `gds_vm_idn=GW,GDS-1202B,EMU000001,V1.32`). |
| Motores nativos AVR/RISC-V/ARM/PIC/MSP430/8051/6502, UART/SPI/I2C/CAN, Verilog/VHDL, Simulink/RK4 | **Windows x64 nativo** (C++23 dentro de `lab_3d.exe`/`lab_cli.exe`) | `CONFIRMED` — no requieren WSL2 ni Python. |
| Scripts de compilación, pruebas y empaquetado (`tools/gds_vm/build_native_qemu.py`, `tools/gds_vm/benchmark_live_vm.py`, `tools/package_release.py`, `tests/gds_parity/run_parity.py`) | Python 3.11 en máquina de desarrollo (NO requerido en equipo destino) | `CONFIRMED` — son herramientas de desarrollo/QA, no dependencias del ejecutable final. |
| 4 oráculos externos opcionales de referencia (`tools/tec_v3/{simavr,sigrok,verilator,modelica}_adapter.py`) | **Windows x64 nativo** (solo máquina de desarrollo; cero WSL2 por defecto) | `CONFIRMED` en `native_external_adapters_tests` (`12/12 OK`, `83,69 s`): `simavr 1.7` (MinGW-UCRT64), `sigrok-cli 0.7.2`, `Verilator 5.044/5.055` (+ VCD `verilated_rtmd.cpp`) y `OpenModelica` corriendo nativamente en Windows x64 sin requerir WSL2. Ninguno de los 4 es necesario en el portable de usuario final. |

---

## 4. Resultados Verificados de la Corrida Final (`2026-12-15`)

### 4.1 Paridad diferencial completa (`tests/gds_parity/run_parity.py` -> `evidencias/gds_parity/parity_report.{json,md}`)

- **Resultado total:** **`17/17 CONFIRMED`, `0 FAILED`** (`elapsed = 254,75 s`, `exit 0`).
- **Transporte y conectividad (`setup/bridge_connected`):** `connected=True`, `transport='win32-shm'`, `tools=130`.
- **Suite A (`5/5`):** `*IDN?` (`V1.32`), `*LRN?` **`142/142` claves exactas**, **`141/141` valores por defecto**, **`22/22` roundtrips SCPI** (incluyendo `:CHAN1:BWL 20MHz/100MHz/FULL`), bloqueo `EXT` con `CH1+CH2` activos.
- **Suite B (`7/7`):**
  - `atlas_all_439_edges_100pct`: **`439/439` aristas (`100,0 %`), `83/83` nodos alcanzables, `0` divergencias**.
  - `atlas_roots_3d_dispatch`: **`15/15` raíces 3D** + `help_toggle_trap_v132` + `knob_push_to_zero_hpos` + `5/5` popups no soportados.
  - **`ch2_real_visibility_lcdc_0x84` (`CONFIRMED`):** con seno vivo `4 Vpp / 1 kHz` inyectado simultáneamente en CH1 y CH2:
    - `CH1 ON + CH2 ON`: `ch_disp_mask=3, led=67, ch1_yellow_px=2849, ch2_cyan_px=3392`
    - `CH1 ON + CH2 OFF` (señal viva en CH2): `ch_disp_mask=1, led=65, ch1_yellow_px=3392, ch2_cyan_px=0`
    - `CH1 OFF + CH2 ON` (señal viva en CH1): `ch_disp_mask=2, led=66, ch1_yellow_px=0, ch2_cyan_px=3392`
  - **`live_firmware_os_sendinput` (`B3`, `CONFIRMED`):** eventos reales Win32 `SendInput` con guardias intactos (`ensure_foreground`, `WindowFromPoint`, `SetCursorPos`) validados directamente sobre el firmware en vivo (`fw V/div: 100 mV -> 200 mV -> Default 2.00 V`, `fw s/div: 10 us -> 20 us`, `fw CH2: ON`).
- **Suite C (`25/25`):** caminata aleatoria `seed=1202` (`0` fallos).
- **Suite D (`14/14`):** las 14 prácticas EL-2110 con `*LRN?` válido de 142 campos.
- **Suite E (`36` mediciones × `6` ondas = `216` pares):**
  - Consultas SCPI nativas: **`216/216` (`100 %`)**.
  - Pares comparables numéricos: **`207/207` dentro de tolerancia (`100,0 %`, `0` fuera de tolerancia)**, `core_V_pass=True`.
  - Pares no numéricos documentados (`9/216`): `8` `unavailable_both` (`FRR..LFF` devuelven `"?"` en ambos motores sobre el riel DC `7,03 V` con rizado `< 0,20 div` de `lab10_bridge_rectifier`) y **`1` `one_sided` (`lab10_bridge_rectifier PHASE`: nativo `"?"` vs firmware `"-1.744E+02"`)**.
  - **Causa raíz demostrada por desensamblado ARM de `/usr/bin/gds1000b` V1.32:** las 8 funciones de retardo (`FRR..LFF`, `0x2c3018..0x2c4418`) acotan el índice de búsqueda de flancos `j = min(j, 14)` (`cmp r3, #14; movhs r3, #14`) y leen el centinela `600.0f` (`"?"`) cuando CH2 no tiene flancos sobre el piso vertical; en cambio `PHASE` (`0x2c4748..0x2c4a54`) omite `movhs r3, #14` en `0x2c4938..0x2c4974`, leyendo fuera de rango `edge_time_src2[CH2][15] == edge_time_src2[CH3][0] == 0.0f` y calculando `((0.0 - t1_ch1)/period_ch1)*360 = -174,4°` incluso con DC completamente plano (`[216]*500`) en CH2. El motor nativo C++23 (`src/instruments/gds1202b/GdsMeasurements36.h`) rechaza ahora de forma coherente y físicamente correcta señales sub-umbral (`< 0,20 div`) devolviendo `"?"`.

### 4.2 Fidelidad analógica y cadena de adquisición (P1)

- `gds_menu_model_tests`: **`232 passed, 0 failed`** (`0,07 s`) — verifica limitación de ancho de banda por canal (`20 MHz`, `100 MHz`, `200 MHz FULL` con atenuación real `-3 dB` en `src/engine.cpp`, `prototipo-web/src/engine.js`, `src/lab_circuit.cpp` y `GdsSettings.h`), acoplamiento `DC/AC/GND`, inversión vertical, recorte `±4,2 div` + aliasing de Nyquist, reducción de ruido en `Average`/`HighRes` frente a `Sample`, carga física de sonda sobre fuente de `1 MΩ` (`1x` `1 MΩ -> 5,00 V`, `10x` `10 MΩ -> 9,09 V`) y rechazo de `PHASE` sub-umbral.
- `engine_tests`: **`268 ok, 0 fallos`**; oráculo JS (`node prototipo-web/tests/engine.test.js`): **`66 ok, 0 fallos`**; `firmware_bridge_tests`: **`PASS`** (`frames=33, buttons=2, knobs=2, screens=4`); `qa_panel_instruments_tests`: **`153 passed, 0 failed`**; `no_tec_branding_tests`: **`PASS` (`0` violaciones)**; `lab3d_packaging_tests`: **`PASS`**; `lab3d_input_routing_tests`: **`PASS`**; `ninja_header_deps_tests`: **`10/10 PASS`** (`91` objetos, `0` con `#deps 0`).

### 4.3 Rendimiento en vivo, memoria compartida `win32-shm`, latencias y resistencia de 60 s (P3)

Medido con `python tools/gds_vm/benchmark_live_vm.py --duration 60` (`evidencias/gds_parity/gds_live_perf_endurance.json`) sobre los mismos binarios finales (`AMD Ryzen 7 5700G`, `48 GB RAM`, `AMD Radeon RX 9060 XT 16 GB`):

| Métrica | Resultado medido | Observación técnica |
| --- | --- | --- |
| Arranque nativo VM (`wall`) | **`11,50 s`** | `sched_rt_runtime_us=90000 / sched_rt_period_us=100000` (`kCacheStampVersion = gds1202b-native-vm-v9`). |
| FPS LCD en régimen estacionario (`win32-shm`) | **`59,80 FPS`** (`299` cuadros / `5,00 s`) | `frame_transport = "win32-shm"`, reportado `59,41 FPS`; elimina el cuello de botella previo de `12,5 FPS` (`80 ms` TCP). |
| Benchmark 3D DXGI 1080p HiDPI (`3840×2120`, `Mesa`, `180` cuadros) con FW activo | **`42,18 FPS` 3D** (`1% low = 21,13 FPS`, `p99 = 47,33 ms`) · **`57,71 FPS` LCD** | GPU verificada `AMD Radeon RX 9060 XT` (`d3d11`, `gpu_used_vram_mb = 750,75 MB`, `working_set_mb = 841,52 MB`, `recompute_profile_ms avg_total = 23,83 ms`, `max_total = 27,15 ms`). |
| Latencia botones frontales (`6` pulsaciones) | **`15,70 ms` prom.** (`2,47–28,66 ms`) | Vía MCP `gds_firmware_button` -> `gds_bridge_daemon.exe` -> QEMU `KEY`. |
| Latencia perillas 3D (`4` pasos) | **`75,09 ms` prom.** (`61,35–95,95 ms`) | Incluye `LabBridge::recompute()` + `ENC` al firmware. |
| Latencia `:TIM:SCAL` (`6` escalas) | **`1 208,4 ms` prom.** (`316–931 ms` en 5/6 escalas; `3 379 ms` máx. en salto `50×` `5E-3 -> 1E-4` bajo streaming 60 FPS) | En prueba aislada sin carga 60 FPS: `141–609 ms` (`304,7 ms` prom.), ~`5–10×` más rápido que el bloqueo previo de `5–6,3 s` bajo `500000/1000000`. |
| Resistencia continua `61,41 s` multi-instrumento (`GDS` + `GDM` + `GPE` + `Hantek`) | **`45` ciclos, `2 070` cuadros LCD, `0` errores, `33,71 FPS` bajo carga** | RAM final: `lab_3d.exe` `933,58 MB` (`29,34 %` CPU, estable desde `t=11,9 s`), `gds_bridge_daemon.exe` `13,41 MB` (`+0,00 MB`, `1,20 %` CPU), `qemu-system-arm.exe` `685,32 MB` (`+0,36 MB`, `95,26 %` de 1 núcleo). |
| Cierre limpio y procesos huérfanos | **`0` huérfanos** (`orphan_qemu_pids=[]`, `orphan_daemon_pids=[]`) | Verificado tras `gds_firmware_stop` + `QUIT`. |

### 4.4 Capturas 3D inspeccionadas y paquete portable autocontenido

- **Capturas 3D en vivo inspeccionadas directamente:**
  - `evidencias/gds_parity/lab3d_live_ch1_ch2_on.png`: Preset 10 (`4 Vpp / 1 kHz`), `ch_disp_mask=3, led=67` — ambas trazas CH1 amarilla y CH2 cian visibles en la pantalla oficial GDS-1202B V1.32.
  - `evidencias/gds_parity/lab3d_live_ch2_off.png`: misma señal viva `3,984 Vpp` conectada en CH2 tras `:CHAN2:DISP OFF` (`ch_disp_mask=1, led=65`) — indicador `② 1.00V` atenuado y traza cian completamente oculta.
- **Paquete portable (`tools/package_release.py --verify`, `TEMP=D:\Temp`, `PATH=C:\Windows\System32;C:\Windows`):**
  - **`PORTABLE_VERIFY_OK`**: `cli=12711B`, `gui_png=239526B`, `3d_png=3384038B`, **`gds_vm_idn=GW,GDS-1202B,EMU000001,V1.32`**, **`nanovna_ver=1.2.46`**, **`tinysa_ver=tinySA4_v1.4-354-gd17726a` (`tinysa_px=465034`)**.
  - **`PACKAGE_OK`**: `dist/Emulador-Electronica-portable/` (`1 689` archivos, `263 160 076 B`, `ngspice_dll=True`, `gds_vm=True`).

---

## 5. Registro Histórico (Hitos Anteriores Superados — Solo Referencia)

Las siguientes cifras corresponden a corridas históricas previas y **no** deben mezclarse con el estado nativo actual de la Sección 4:
- **Línea base WSL2 inicial (`2026-12-12`, `/home/gdsqa/gds1000b-vm-lab`):** prototipo inicial en WSL2 (`D1–D4`, `verify_panel.py` con stream crudo `GDSF` fuera de `lab_3d.exe` a `213,2 FPS`, `14/14` checks y `189/208` concordancia numérica antes de alinear las 36 mediciones y migrar a Windows nativo).
- **Primera migración Windows x64 (`2026-12-15` AM, antes del cierre P0–P4):** `15/16` en `run_parity.py` (`B3` falló por foco Win32, `207/208` con divergencia residual de `62,5°` en `lab10 PHASE`, throttle TCP `80 ms` = `12,5 FPS`, `sched_rt_runtime_us=500000` con `:TIM:SCAL ~5 s` y workaround temporal en `draw_hw_waveforms`). Todos estos puntos quedaron corregidos y verificados en la corrida final de la Sección 4.

---

## 6. Transparencia Técnica y Pendientes de Hardware Físico

- **Original sin modificar:** kernel Linux `3.12.0-xilinx`, aplicación ARMv7 `/usr/bin/gds1000b`, Microwindows 0.92, menús, `Autoset`, cursores, `Measurement Summary` y motor SCPI del fabricante.
- **Modelado por software en QEMU / `ngspice-47`:** CPU ARMv7, DDR/FRAM/SPI, bloque FPGA PL (compositor LCDC, PL Ring DMA, contador de frecuencia, ADC de 8 bits) y señales del circuito (`ngspice-47` / `engine.cpp` con impedancia `1 MΩ//46 pF` / `10 MΩ//10 pF`, ancho de banda `20/100/200 MHz`, acoplamiento AC/DC/GND y recorte `±4,2 div`).
- **`PENDING` (requiere equipo físico externo):**
  - Contraste directo frente a una unidad física GW Instek GDS-1202B (ruido electrónico real, jitter de reloj físico, calibración térmica de fábrica y tiempos reales del front-end analógico).
  - Fotografía de etiqueta trasera del generador Hantek HDG3000B (`UNKNOWN`).
  - Pruebas físicas en laptops de bajo consumo (`i3-U / i7-U / Ryzen 3-U`) con batería y carga térmica sostenida.

---

## 7. Reproducibilidad y Comandos de Uso

1. **Recompilar QEMU `10.0.0` nativo Windows x64 desde los parches versionados (`tools/gds_vm/patches/`):**
   ```bat
   python tools/gds_vm/build_native_qemu.py
   ```
2. **Compilar la aplicación y el demonio nativo C++23:**
   ```bat
   cmd /c build.bat
   ```
3. **Ejecutar paridad diferencial completa (`17/17`):**
   ```bat
   python -u tests/gds_parity/run_parity.py --report-dir evidencias/gds_parity
   ```
4. **Ejecutar benchmark de rendimiento DXGI, FPS `win32-shm`, latencias y resistencia de 60 s:**
   ```bat
   python -u tools/gds_vm/benchmark_live_vm.py --duration 60
   ```
5. **Empaquetar y verificar distribución portable autocontenida:**
   ```powershell
   $env:TEMP = "D:\Temp"; $env:TMP = "D:\Temp"; python -u tools/package_release.py --verify
   ```
6. **Uso interactivo:** abrir `build\lab_3d.exe` (o `dist\Emulador-Electronica-portable\lab_3d.exe`) y pulsar **`FW Real`** en el panel del osciloscopio GDS-1202B, o arrancar con `--gds-firmware-live`, o usar MCP `gds_firmware_start({"mode": "live"})`.
