# Auditoría Exhaustiva de Botones, Menús, Funciones y Manuales Oficiales

Fecha de auditoría inicial: 2026-12-16
Alcance: contraste control por control, menú por menú, submenú por submenú, borne por borne y especificación por especificación de todos los equipos de mesa del emulador (`build/lab_3d.exe`) contra sus manuales oficiales en disco y fotos de carátula real.

## 1. Documentos de Referencia Verificados en Disco

| Equipo | Manual oficial / Referencia verificada en disco | Modelo exacto |
|---|---|---|
| **GW Instek GDM-8341** | `references/fotos-originales-carátulas/GDM-8341/Manuales oficiales/Manual de usuario GDM-834X.pdf` (159 pp., Rev. D) + `Carátula TEC frente - IMG_0169.png` | GDM-8341 (50 000 cuentas, sin `TEMP`, sin USB Host frontal ni GPIB del 8342) |
| **GW Instek GPE-2323** | Manual oficial `82GP343230E01` (serie GPE-1326/2323/3323/4323) + `evidencias/referencias-fabricantes/ref_04_gpe2323.jpg` + referencia cruzada `GPE-3060_6030_UserManual_EN_Rev0_20240527.pdf` (excluye GPE-1323 digital monocanal) | GPE-2323 (Dual 2 × 0–32 V / 0–3 A lineal, 2 interruptores mecánicos de tracking, 4 perillas, Set View/Lock, On/Off, Power, 5 bornes) |
| **Hantek HDG3000B** | `references/fotos-originales-carátulas/Hantek-HDG3000B/Manuales oficiales/Manual de usuario HDG3000B.pdf` (102 pp.) + `Manual de programacion HDG3000B.pdf` (87 pp.) + `HDG3000B Quick Guide.pdf` (22 pp.) + `Carátula TEC frente - IMG_0071.png` | Serie HDG3000B (2 canales, 15–100 MHz según variante, 250 MSa/s, contador 80 MHz, 16 armónicos, 13 modulaciones, Sweep, Burst) |
| **GW Instek GDS-1202B** | `references/fotos-originales-carátulas/GDS-1202B/Manuales oficiales/Manual de usuario GDS-1000B.pdf` (249 pp.) + `Manual de programacion GDS-1000B.pdf` (169 pp.) + `data/gds1202b/{keymap,menu_atlas}.json` | GDS-1202B (200 MHz, 2 canales + EXT, V1.32, 64 controles, 15 raíces de menú, 36 mediciones automáticas, modo nativo y modo firmware vivo) |
| **NanoVNA-H4 / tinySA Ultra** | Perfiles firmware STM32F303 en `src/lab_3d/FirmwareBusManager.cpp` + `Main.qml` (`VNA_BTN_LEFT/PUSH/RIGHT`, `SA_BTN_LEFT/PUSH/RIGHT`) | Ejecución real de binarios oficiales en QEMU nativo (`480×320` win32-shm) |

---

## 2. Hallazgos Forenses de Línea Base (Antes de Remediación)

### 2.1 GW Instek GDM-8341 (18 teclas físicas + 4 bornes)
1. **5 elementos modelados en `lab_scene.glb` pero sin área clicable en `PanelAreas.inc`:** `GDM_POWER` (`POWER`), `GDM_B2_3` (`TRIG`/`INT-EXT`), `GDM_B2_4` (`MENU`), `GDM_J_12A` (`MAX 12A` / `10A`) y `GDM_J_COM` (`COM`).
2. **`SHIFT + MX/MN` (`MATH`) en stub:** `LabBridge.cpp:2093,2711` devolvía `"GDM: MATH pendiente de implementar"` y `ScreenRenderer.cpp:1360` tenía `MATH` fijo en `false`. Faltaban `MX+B`, `1/X` y `REF%` (manual pp. 72–75).
3. **Menú `MENU` completamente ausente (manual pp. 27–28, 49, 76–83):** faltaban `MEAS -> INPUT R` (`10 MΩ` vs `>10 GΩ` en 500 mV/5 V DCV), `MEAS -> CONT` (`0–1000 Ω`), `MEAS -> INJACK` (`VOLT`/`500mA`/`10A`), `SYSTEM -> BEEP`, `LIGHT (1..5)`, `VER`, `S/N`, `LANG`, `FACTORY` y `I/O -> USB`.
4. **Borne `10A/12A` ausente y error de shunt:** `DmmState` solo modelaba `bool lowJack` (`0.5 A`); faltaba `highJack` (`5 A / 10 A` hasta `12 A`), `engine.cpp:2846` usaba `0.05 Ω` en lugar de `0.01 Ω` (p. 151) y el cable rojo 3D no se conectaba al borne `GDM_12A`.
5. **Tasa de refresco `◁`/`▷` (`S`/`M`/`F`) ausente:** `LabBridge.cpp:2695` rechazaba `LEFT`/`RIGHT` fuera de `REL#`/`COMP` y `ScreenRenderer.cpp` no mostraba `S`/`M`/`F`.
6. **`TRIG` / `SHIFT + TRIG` (`INT/EXT`) ausente:** `LabBridge.cpp:2664` referenciaba `GDM_BTN_TRIG` como código muerto; no existía disparo manual/externo ni anunciador `EXT`.
7. **Bug de `HOLD` atrapado en panel lateral (`Main.qml:4892`):** activar `HOLD` en el panel derecho no permitía apagarlo al volver a hacer clic.
8. **Dos caminos conflictivos para `dBm`:** `SHIFT + DIODE` usaba `GdmLevelPanel` (correcto, `2..8000 Ω` + `W`) mientras el botón `DBM` del panel derecho usaba `DmmMode::DBM` (solo AC, pantalla secundaria vacía).
9. **`DC+AC` V/I:** `engine.cpp:2865` daba rango tope `1000 V` a `DCACV` en lugar de `750 V` (p. 152), `LabBridge.cpp:2826` lo bloqueaba como `"rango fijo"`, y `DCACI` no existía.
10. **Modo dual `2ND` limitado y anunciador apagado:** solo 5 de 22 combinaciones válidas (faltaban `DCI+ACI`, `ACI+DCI`, `ACI+FREQ/PERIOD`, `FREQ+PERIOD`, etc.) y el anunciador `2ND` del VFD solo se encendía en `MX/MN`.
11. **Editor `REL#`/`COMP` sin cambio de signo (`+/-`)** en `GdmReferencePanel.h`.

### 2.2 GW Instek GPE-2323 (4 perillas + 5 interruptores/botones + 5 bornes)
1. **5 bornes físicos sin área clicable 3D:** `GPE_J_CH1P`, `GPE_J_CH1N`, `GPE_J_GND`, `GPE_J_CH2P`, `GPE_J_CH2N` existen en `lab_scene.glb` pero no en `PanelAreas.inc`.
2. **Paso grueso en perillas y sliders:** `0.5 V` / `0.05 A` sin modo fino (`0.01 V` / `0.001 A` en 4 dígitos, `0.1 V` / `0.01 A` en 3 dígitos), y sliders de corriente desalineados (`0.01 + 0.05k`) sin campos numéricos de precisión.
3. **Bug de clic en perilla (`LabBridge.cpp:2196`):** un clic sin arrastre (`deltaSteps=0`) incrementaba `+0.5 V` / `+50 mA`.
4. **Bug de `Set View` (`LabBridge.cpp:6357`):** girar cualquier perilla apagaba `m_psuView = false`, impidiendo ver el setpoint mientras se ajusta.
5. **Bug de `Lock` al cambiar tracking (`LabBridge.cpp:6346`):** cambiar `Indep/Series/Parallel` no desbloqueaba `m_psuLock` (manual `82GP343230E01`).
6. **Bug de aviso de confirmación (`LabBridge.cpp:2881`):** al guardar 3/4 dígitos mostraba el mensaje de arranque ON/OFF.
7. **Bugs eléctricos:** `PSU_GND` flotaba sin conexión a tierra de protección PE (`0`); `solveBenchAC` (`lab_circuit.cpp:3955`) ignoraba modo Series/Parallel y sus relés.
8. **Bug MCP (`LiveControlServer.cpp:1286-1287`):** `press_button("psu", "series"|"parallel")` enviaba los interruptores mecánicos invertidos/incompletos y `list_instruments` reportaba `max_i: 3.2` en vez de `3.0`.
9. **Panel lateral incompleto (`Main.qml:4998-5052`):** faltaban `POWER` (dejaba bloqueada la tarjeta al apagar), `Set View`, `Lock`, `3/4 dígitos`, `Startup ON/OFF`, `Ripple`, lectura viva `Iout` a 3 decimales y suma Serie/Paralelo.

### 2.3 Hantek HDG3000B (34 controles clicables + 3 conectores frontales sin área)
1. **4 teclas principales en stub `"función no emulada"` (`LabBridge.cpp:2151, 2956-2977`):** `HAN_BTN_MOD`, `HAN_BTN_SWEEP`, `HAN_BTN_BURST`, `HAN_BTN_TRIGGER`.
2. **Bug de caché LCD (`LabBridge.cpp:718-729`) y previsualización sin modulación (`lab_circuit.cpp:2427-2435`):** `updateHantek()` no incluía campos Mod/Sweep/Burst y `genPreview` omitía modulación/barrido/ráfaga.
3. **Bug en onda `DC` (`HantekOutput.h:14`):** `pp <= 0` devolvía `Limit::outside`, impidiendo activar la salida en modo `dc`.
4. **Bug de pulsación de perilla (`HAN_KNOB_MAIN`, `deltaSteps=0`)** y de tecla `+/-` (`HAN_BTN_KEY_SIGN` no alternaba signo).
5. **Menú `[Wave]` incompleto:** faltaban `Pulse`, página 2 (`Arb`, `Harmonic`, `DC`, `CH1=CH2`).
6. **Menú `[Setting]` incompleto:** faltaban `Symmetry` (Ramp), `Width/Duty` y `Edge Time` (`Leading`/`Trailing`) en Pulse, `High/Low Level`, submenú `Phase (0°/Sync)`, ocultación de Freq/Phase en Noise, y tope de frecuencia ligado a la variante (`15–100 MHz`).
7. **Menú `[Utility]` mínimo:** faltaban `Counter` (80 MHz), `Sync`, `Store/Recall`, `Units` completos, `Clock Src`, `Startup`, `Intensity` y `System Info`.
8. **Motor y SCPI:** `burstMode` (`GAT`/`INF`) y `trigSource` (`EXT`/`MAN`) desconectados en `stampBenchGenerators()`; faltaban 8 modulaciones (`DSB-AM`, `ASK`, `PSK`, `BPSK`, `QPSK`, `3FSK`, `4FSK`, `OSK`), `Symmetry`, `Pulse Edge`, `Arb`/`Harmonic`, y comandos SCPI nativos Hantek (`:MOD:*`, `DPeriod`, `NPeriods`, `HARMonic:*`, `COUNter:*`).
9. **3 conectores frontales en `lab_scene.glb` sin área clicable:** `HK_USB_CAV`, `HK_OUT1_core`, `HK_OUT2_core`.

### 2.4 GW Instek GDS-1202B (64 controles, 15 raíces de menú, nativo + firmware vivo)
1. **6 botones 3D rotos en modo firmware vivo (`--gds-firmware-live`):** `GDS_BTN_TRIG_SLOPE`, `GDS_SK_COUPLING`, `GDS_SK_FFT`, `GDS_SK_INVERT`, `GDS_SK_BWLIMIT`, `GDS_SK_PROBE` rechazados con `unknown_button` por `gds_bridge_daemon.cpp:896`; además `syncScopeToFirmware` sobrescribía `Default`/`Autoset`.
2. **Bug crítico en menú `CH2` (`LabBridge.cpp:2550-2633`, `ScreenRenderer.cpp:1091-1103`):** los softkeys `F1..F7` con `CH2` seleccionado mutaban y mostraban `CH1`.
3. **Bug oculto en `GdsMeasurements.h:146`:** seleccionar `"Ampl"` (`index=5`) añadía `Frequency` en lugar de `Amplitude`.
4. **`Measure` F3–F7 en stub (`"Measure: opción no emulada"`):** faltaban 25/36 mediciones en UI 3D, `Delay`/`Source 2`, `Gating`, `Display All`, `High-Low`, `Statistics` y `Reference Levels`.
5. **Bug en `Acquire -> XY -> Triggered XY` (`GdsScpi.cpp:634`):** rechazaba `"XY MODE"` emitido por el atlas.
6. **Bug en `Probe Comp` (`ScreenRenderer.cpp:712-721`):** pintaba cuadrada sintética ignorando `coupling1`, `invert1`, `bwLimit` y `probeCompDutyPct`.
7. **Bug en `GDS_KNOB_TRIG` (`LabBridge.cpp:2470`) y `ScreenRenderer.cpp:1121`:** paso siempre escalado por `vdiv1` aunque `trigSource==2`, y mostraba `"CH3"` en vez de `"EXT"`.
8. **Raíces del atlas sin renderizado ni efecto real en `ScreenRenderer.cpp`:** `Display` (`Dots`, `Persistence`, `Intensity`, `Graticule`), `Zoom` (pantalla dividida + `Play/Pause`), `Ref` (`R1..R4`), `Bus` (`UART/I2C/SPI/CAN/LIN` + tabla), `Save/Recall` (`S1..S20`), `Hardcopy`, `Utility` (`System Info`, `Probe Comp`), `APP` (menú vacío sin `Go-NoGo`/`DVM`/`DataLog`/`Filter`), `Trigger` (`Type`, `Coupling`, `Holdoff`, `Either`, `Level` presets), `Math` (`÷`, ventanas/fuente/unidad FFT, expresiones avanzadas), `Acquire` (`PeakDetect`, promedio `2..256`, `RecordLength`), más decenas de artefactos OCR en `menu_atlas.json` y `side1` noops.

---

## 3. Matriz Completa de Trazabilidad Post-Remediación (6 Instrumentos)

Fecha de remediación y verificación: 2026-12-16
Consumidores verificados: `build/lab_3d.exe` (3D Qt Quick 3D + paneles laterales QML + servidor MCP vivo), `build/lab_gui.exe` (consola 2D), `build/lab_cli.exe`, `build/gds_bridge_daemon.exe`, `build/gds_vm/qemu-system-arm.exe`, `tools/lab_mcp_server.py`.

### 3.1 GW Instek GDM-8341 (22 controles físicos: 18 teclas + 4 bornes)

| Control / Función | Referencia Manual GDM-834X (Rev. D) | Implementación Canónica | Estado |
|---|---|---|---|
| `GDM_BTN_POWER` | p. 14 — Interruptor de red frontal | `PanelAreas.inc`, `LabBridge.cpp`, `ScreenRenderer.cpp`, `Main.qml` (apaga VFD y desacopla entrada) | `CONFIRMED` |
| `GDM_BTN_DCV` / `SHIFT+DCV` (`DCI`) | pp. 16, 40–42 | DCV (`500 mV..1000 V`, `10 MΩ` o `>10 GΩ` en 500 mV/5 V) y DCI (`500 µA..500 mA` / `5 A..10 A`) | `CONFIRMED` |
| `GDM_BTN_ACV` / `SHIFT+ACV` (`ACI`) | pp. 16, 40–42 | ACV (`500 mV..750 V` True-RMS) y ACI (`500 µA..500 mA` / `5 A..10 A`) | `CONFIRMED` |
| `DCV + ACV` (`DC+AC V`) y `SHIFT` (`DC+AC I`) | pp. 42, 152 | `DCACV` con tope `750 V` y selección de rango habilitada; `DCACI` con shunt `0.5 A` / `12 A` | `CONFIRMED` |
| `GDM_BTN_OHM` / alt (`CONT`) / `SHIFT` (`dB`) | pp. 17, 45–47, 65–67 | Resistencia `500 Ω..50 MΩ`, continuidad con umbral `MENU -> MEAS -> CONT` (`0..1000 Ω`), `dB` relativo | `CONFIRMED` |
| `GDM_BTN_DIODE` / alt (`CAP`) / `SHIFT` (`dBm`) | pp. 17, 47–48, 65–67 | Diodo, capacitancia, `dBm` unificado vía `GdmLevelPanel` (`2..8000 Ω` + lectura `W` en secundaria) | `CONFIRMED` |
| `GDM_BTN_FREQ` / alt (`PER`) / `SHIFT` (`TEMP` N/A 8341) | pp. 17, 49 | Frecuencia/Período sobre ventana dedicada 4 ciclos; `SHIFT+FREQ` reporta honestamente ausencia de `TEMP` en GDM-8341 | `CONFIRMED` |
| `GDM_BTN_2ND` / `SHIFT+2ND` (`LOCAL`) | pp. 17, 52–54 | 22 combinaciones válidas de medición dual (incl. `DCI+ACI`, `ACI+DCI`, `ACI+FREQ/PER`, `FREQ+PER`), anunciador `2ND` VFD; `SHIFT+2ND` libera bloqueo remoto `LOCAL` | `CONFIRMED` |
| `GDM_BTN_REL` / `SHIFT+REL` (`REL#`) | pp. 18, 63–64 | Referencia relativa `REL` y editor dígito por dígito `REL#` con cambio de signo (`+/-`) | `CONFIRMED` |
| `GDM_BTN_MXMN` / `SHIFT+MXMN` (`MATH`) | pp. 18, 60–62, 72–75 | `MAX/MIN/AVG` + `MATH` real (`MX+B`, `1/X`, `REF%`) y anunciador `MATH` en VFD (0 stubs) | `CONFIRMED` |
| `GDM_BTN_HOLD` / `SHIFT+HOLD` (`COMP`) | pp. 18, 59, 68–71 | `HOLD` con conmutación limpia desde 3D y panel lateral; `COMP` (`HI/IN/LO`) con editor `+/-` | `CONFIRMED` |
| `GDM_BTN_TRIG` / `SHIFT+TRIG` (`INT/EXT`) | pp. 18, 57–58 | Disparo manual único en modo `EXT` y conmutación `INT/EXT` con anunciador `EXT` en VFD | `CONFIRMED` |
| `GDM_BTN_MENU` (`SYS`/`MEAS`/`I-O`) | pp. 19, 27–28, 49, 76–83 | `MEAS` (`INPUT R 10M/10G`, `CONT 0..1000 Ω`, `INJACK V/500mA/10A`), `SYSTEM` (`BEEP`, `LIGHT 1..5`, `VER`, `S/N`, `LANG`, `FACTORY` reset), `I/O` (`USB`) | `CONFIRMED` |
| `GDM_BTN_SHIFT`, `AUTO`, `RANGE_UP`, `RANGE_DN` | pp. 19–20, 40–44 | Modificador `SHIFT/EXIT`, `AUTO/ENTER`, escala manual arriba/abajo | `CONFIRMED` |
| `GDM_BTN_LEFT` / `GDM_BTN_RIGHT` | pp. 20, 50 | Tasa de refresco `S` (Slow) / `M` (Medium) / `F` (Fast) visible en VFD fuera de editores; cursor de dígito en `REL#`/`COMP`/`MENU` | `CONFIRMED` |
| `GDM_JACK_V`, `GDM_JACK_COM`, `GDM_JACK_MA`, `GDM_JACK_12A` | pp. 15, 151 | 4 bornes clicables en 3D; `GDM_JACK_12A` activa `highJack`, shunt físico `0.01 Ω` (`engine.cpp`) y enrutamiento 3D de punta roja al borne `MAX 12A` | `CONFIRMED` |

### 3.2 GW Instek GPE-2323 (14 controles físicos: 4 perillas + 5 botones/interruptores + 5 bornes)

| Control / Función | Referencia Manual `82GP343230E01` | Implementación Canónica | Estado |
|---|---|---|---|
| `GPE_BTN_POWER` | Encendido de red (salida arranca según `Startup`) | Clicable en 3D y fuera del bloque deshabilitado en panel lateral `Main.qml`; acordes `SetView+Power` (3/4 dígitos) y `Output+Power` (`Startup ON/OFF`) | `CONFIRMED` |
| `GPE_KNOB_CH1_V`, `CH1_I`, `CH2_V`, `CH2_I` | Ajuste `0–32 V / 0–3 A`, paso fino/grueso | Clic sin arrastre (`deltaSteps=0`) conmuta paso Fino (`0.01 V`/`0.001 A` en 4d; `0.1 V`/`0.01 A` en 3d) vs Grueso (`0.5 V`/`0.05 A`) sin sumar `+0.5 V`; respeta `Set View` activo; sliders/campos de precisión en panel lateral | `CONFIRMED` |
| `GPE_BTN_SERIES`, `GPE_BTN_PARALLEL` | Relés mecánicos Indep / Series / Parallel | Apagan salida al conmutar, desbloquean `m_psuLock`, modelan topología serie (`64 V / 3 A`) y paralelo (`32 V / 6 A`) en solvers DC (`stampBenchSources`) y AC (`solveBenchAC`); MCP `press_button` corregido | `CONFIRMED` |
| `GPE_BTN_SETVIEW` (clic / pulsación larga `Lock`) | Vista de consignas y bloqueo de panel | `Set View` persiste durante giro de perillas; pulsación larga bloquea/desbloquea controles; mensaje de confirmación de resolución 3/4 dígitos corregido | `CONFIRMED` |
| `GPE_BTN_OUTPUT` | Habilitación de salida con LED verde | Conmuta salida (salvo bloqueo `Lock`), actualiza LED verde 3D y lectura viva `CV`/`CC` | `CONFIRMED` |
| `GPE_JACK_CH1_POS`, `CH1_NEG`, `GND`, `CH2_POS`, `CH2_NEG` | 5 bornes frontales (`±CH1`, `PE GND`, `±CH2`) | 5 áreas clicables en `PanelAreas.inc`; `PSU_GND` conectado a tierra de protección PE (`0`) en `lab_circuit.cpp` | `CONFIRMED` |

### 3.3 Hantek HDG3000B (37 controles físicos: 10 función + 6 softkeys + 12 teclado + 2 flechas + 1 perilla + Power/Default/Help + USB + 2 BNC)

| Control / Función | Referencia Manual HDG3000B (102 pp.) | Implementación Canónica | Estado |
|---|---|---|---|
| `HAN_BTN_PWR`, `HAN_BTN_DEFAULT`, `HAN_BTN_HELP` | pp. 12–13 | Encendido, restauración de fábrica (`*RST`) y ayuda contextual real por pantalla/menú | `CONFIRMED` |
| `HAN_BTN_WAVE` (2 páginas) | pp. 12, 22–34 | Pág. 1: `Sine`, `Square`, `Triangle`, `Ramp`, `Pulse`, `More`; Pág. 2: `Noise`, `Arb`, `Harmonic`, `DC` (corregido `HantekOutput.h`), `CH1=CH2` | `CONFIRMED` |
| `HAN_BTN_LOAD` (`Setting`) + `HAN_SK_BACK..WAVE` | pp. 12, 22–34 | Sensible a forma de onda: `Duty` (Square/Pulse), `Symmetry` (Ramp), `Width`/`Lead`/`Trail Edge` (Pulse), `Arb Type`, `Harmonic Order/Amp/Phase`, `High/Low Level`, `Phase 0°/Sync`, oculta Freq/Phase en Noise | `CONFIRMED` |
| `HAN_BTN_MOD` (13 modulaciones) | pp. 36–52 | `AM`, `FM`, `PM`, `FSK`, `ASK`, `PSK`, `PWM`, `DSB-AM`, `BPSK`, `QPSK`, `3FSK`, `4FSK`, `OSK` (default `5 ms`), tasa/profundidad/desviación + simulación eléctrica real en `engine.cpp` y vista previa LCD | `CONFIRMED` |
| `HAN_BTN_SWEEP` | pp. 53–56 | Barrido `Linear`/`Log`, `Start/Stop Freq`, `Sweep Time`, `Return Time`, `Source` (`INT`/`EXT`/`MAN`), efecto eléctrico en transitorio | `CONFIRMED` |
| `HAN_BTN_BURST` | pp. 57–61 | Ráfaga `NCYC`/`GAT`/`INF`, `Cycles`, `Period`, `Phase`, `Trig Source` (`INT`/`EXT`/`MAN`), acoplado en `stampBenchGenerators()` | `CONFIRMED` |
| `HAN_BTN_TRIGGER` | pp. 12, 61 | Disparo manual inmediato para `Sweep`/`Burst` en fuente `MAN` con feedback LCD/estado | `CONFIRMED` |
| `HAN_BTN_UTILITY` (2 páginas) | pp. 64–78 | `CH1/CH2 Set` (`Load 50Ω/HighZ`, `Invert`, `Sync`, `CH1=CH2`), `Units`, `Counter` 80 MHz (lectura real), `Store/Recall` (`S1..S10`), `Clock Src`, `Startup`, `Intensity`, `System Info`, selector variante `15..100 MHz` | `CONFIRMED` |
| `HAN_BTN_CHANNEL`, `OUT1`, `OUT2` | pp. 12–13 | Selección `CH1/CH2` independiente, salidas independientes con LEDs 3D y caché LCD completa (`Mod`/`Sweep`/`Burst`) | `CONFIRMED` |
| `HAN_BTN_KEY_0..9`, `DOT`, `SIGN`, `LEFT`, `RIGHT`, `KNOB_MAIN` | p. 13 | Teclado numérico completo con alternancia real de signo `+/-` (`SIGN`) y pulsación de perilla `KNOB_MAIN` (`deltaSteps=0`) | `CONFIRMED` |
| `HAN_PORT_USB_HOST`, `HAN_JACK_OUT1`, `HAN_JACK_OUT2` | p. 13 | 3 conectores frontales clicables en `PanelAreas.inc`; impedancia física de salida `50 Ω` | `CONFIRMED` |
| SCPI nativo HDG3000B | Manual de programación (87 pp.) | `:MOD:*`, `DPeriod`, `NPeriods`, `HARMonic:*`, `COUNter:*` validados en `hdg_scpi_mod_tests` y `instrument_full_panel_manual_parity_tests` | `CONFIRMED` |

### 3.4 GW Instek GDS-1202B (64 controles físicos, 15 raíces de menú, nativo + firmware vivo V1.32)

| Grupo / Controles | Referencia Manual GDS-1000B (249 pp.) | Implementación Canónica | Estado |
|---|---|---|---|
| `GDS_BTN_CH1`, `CH2`, `GDS_SK_F1..F7` (`COUPLING`, `INVERT`, `BWLIMIT`, `PROBE`, etc.) | pp. 33–45 | Softkeys `F1..F7` independientes para `CH1` y `CH2`; `GDS_BTN_CH1`/`CH2` aplica regla real de hardware *select-before-hide* (p. 33) | `CONFIRMED` |
| `GDS_BTN_MEASURE` + `F1..F7` + `Variable`/`Select` | pp. 86–98 | Las 36 mediciones automáticas (corregido índice `Ampl`), `Add`/`Remove`, `Source 1/2`, `Gating`, `Display All`, `High-Low`, `Statistics`, `Reference Levels` (0 stubs) | `CONFIRMED` |
| `GDS_BTN_TRIG_MENU`, `TRIG_50`, `TRIG_FORCE`, `TRIG_SLOPE`, `KNOB_TRIG` | pp. 107–128 | F1–F7 completos (`Type`, `Source` incl. `EXT` en pantalla, `Coupling`, `Slope` incl. `Either`, `Mode`, `Holdoff`, `Level` presets); paso de `KNOB_TRIG` escalado por fuente activa | `CONFIRMED` |
| `GDS_BTN_MATH` (`+`, `-`, `×`, `÷`, `FFT`, `Advanced`) | pp. 62–72 | División `CH1 ÷ CH2`, FFT con fuente (`CH1`/`CH2`), ventanas (`Rectangular`/`Hamming`/`Hanning`/`Blackman`) y unidad (`dB`/`Vrms` lineal) | `CONFIRMED` |
| `GDS_BTN_ACQUIRE`, `DISPLAY`, `CURSOR`, `ZOOM`, `PLAY_PAUSE` | pp. 50–85 | `Sample`/`PeakDetect`/`Average 2..256`/`XY`/`Triggered XY`, `Dots`/`Vectors`/`Persistence`/`Intensity`/`Graticule`, cursores `H/V/HV` + `MATH`, `Zoom` pantalla dividida + temporizador `Play/Pause` | `CONFIRMED` |
| `GDS_BTN_REF`, `BUS`, `SAVE_RECALL`, `HARDCOPY`, `UTILITY`, `APP`, `HELP` | pp. 129–196 | `Ref R1..R4`, `Bus` (`UART/I2C/SPI/CAN/LIN` + Event Table), `Save/Recall` (`S1..S20`), `Hardcopy` PNG real, `Utility` (`Language EN/ES`, `System Info`, `Probe Comp` respetando acople/inversión/BW/duty), `APP` (`DVM`, `Go-NoGo`, `Digital Filter`, `DataLog`), `Help` modal | `CONFIRMED` |
| `GDS_SIDE_1..5`, `MENU_OFF`, `AUTOSET`, `SINGLE`, `RUNSTOP`, `DEFAULT` | pp. 18–32 | `GDS_SIDE_1..5` con manejo contextual cuando no hay menú lateral abierto (0 `"Control no mapeado"`); `syncScopeToFirmware` protegido para no pisar `Default`/`Autoset` en VM | `CONFIRMED` |
| `GDS_BTN_OPTION`, `SEARCH`, `SEARCH_LEFT/RIGHT`, `SET_CLEAR` + `4CH_ONLY` (8) | p. 18 | Popup fiel `"Not supported for this model!"` en GDS-1202B 2-ch (paridad 100 % con V1.32) | `CONFIRMED` |
| `GDS_KNOB_CH1/2_VDIV`, `VPOS1/2`, `SDIV`, `HPOS`, `TRIG`, `VARIABLE` + 4 `PUSH_*` | pp. 18–32 | Giro bidireccional + `Push-to-Zero` verificados en Qt y `Win32 SendInput` | `CONFIRMED` |
| `GDS_JACK_CH1`, `CH2`, `EXT_TRIG`, `TERM_PROBE_COMP`, `TERM_GND`, `PORT_USB_HOST`, `BTN_POWER` (7) | pp. 18–23 | Carga real de sonda `1 MΩ//14 pF`, `1 MΩ//46 pF`, `10 MΩ//10 pF`; terminales clicables y mapeo completo en `gds_bridge_daemon.cpp` | `CONFIRMED` |
| `data/gds1202b/menu_atlas.json` | Atlas V1.32 | 511 erratas OCR depuradas conservando íntegros `83` nodos y `439` aristas (`15/15` raíces) | `CONFIRMED` |

### 3.5 NanoVNA-H4 y tinySA Ultra (Firmware Oficial en QEMU Nativo + Pantalla Táctil 480×320 en Vivo)

| Equipo | Firmware Oficial Ejecutado | Interacción Física, Táctil y Remota Verificada | Estado |
|---|---|---|---|
| **NanoVNA-H4** | `NanoVNA.H4.v1.2.46.bin` en `qemu-system-arm.exe` (`-M nanovna-h4`) | Pantalla táctil `480×320` en vivo (`TOUCH <x> <y> <pressed>` + ADC2 por canal en `nanovna_h4_machine.c` + comando USB-CDC `touch`/`release` en `nanovna_bridge_runner.cpp`), pick UV 3D en `VNA_SCREEN`, `MouseArea` calibrado `PreserveAspectFit` en `TecAnalysisPanel.qml`, jog 3D `VNA_BTN_LEFT/PUSH/RIGHT`, `VNA_BTN_POWER`, bornes SMA `VNA_JACK_CH0`/`CH1`, RPC MCP `firmware_touch` / `vna_firmware_control` (`lab3d_nanovna_live_tests`: `23/23 PASS`, `touch_diff_px=25023`) | `CONFIRMED` |
| **tinySA Ultra** | `tinySA4_v1.4-354-gd17726a.bin` en `qemu-system-arm.exe` (`-M tinysa-ultra`) | Pantalla táctil `480×320` en vivo (`TOUCH <x> <y> <pressed>` + ADC2 en `tinysa_ultra_machine.c` + shell `touch`/`release` en `tinysa_bridge_runner.cpp`), pick UV 3D en `SA_SCREEN`, `MouseArea` calibrado `PreserveAspectFit` + accesos rápidos (`Sweep`, `RBW`, `Marker`, `Pause/Resume`, `CAL 30M/Off`, `Atten`, `LNA`, `Recall 0`) en `TecAnalysisPanel.qml`, jog 3D `SA_BTN_LEFT/PUSH/RIGHT`, `SA_BTN_POWER`, bornes SMA `SA_JACK_RF`/`CAL`, RPC MCP `firmware_touch` (`lab3d_tinysa_live_tests`: `12/12 PASS`, `touch_diff_px=22302`) | `CONFIRMED` |

### 3.6 Paridad Consola 2D (`lab_gui.exe`) y Puente MCP (`LiveControlServer.cpp` + `tools/lab_mcp_server.py`)

- **`build/lab_gui.exe` (`src/main.cpp`):** controles completos para GDS-1202B (`CH1`/`CH2`, sondas, acoplamientos, `Inv1/2`, `BW 20M`, `V/div`, `s/div`, trigger/pendiente, `Math` incl. `÷`, `FFT`, adquisición, `XY`, `Run`/`Single`/`Autoset`/`Default`), GDM-8341 (`DCACI`, selector de borne 3 posiciones `V/Ω`/`0.5 A`/`12 A`, `HOLD`, `REL`, `MIN/MAX`, tasa `S/M/F`, `VfdWidget` sin recorte en modo claro y oscuro), GPE-2323 (`Indep`/`Serie`/`Paralelo`, tope `3.000 A`, resolución `0.01 V`/`0.001 A`, `Fino`, `SetView`, `Lock`) y Hantek HDG3000B (`CH1`/`CH2`, variante `15–100 MHz`, `50 Ω`, `Arb`/`Harmonic`/`DC`, offset/fase/duty, 13 modulaciones, `Sweep`, `Burst`, `Trig`).
- **MCP vivo (`src/lab_3d/LiveControlServer.cpp`) y puente `stdio` (`tools/lab_mcp_server.py`):** `press_button` cubre los 6 equipos (incluyendo GPE `indep`/`series`/`parallel` exactos), `set_psu` respeta tope `3.0 A` + `ripple_mv`/`fine_step`/`lock`/`set_view`, `set_gen` soporta canal/modulación/sweep/burst/sync/variante, `set_scope_math` soporta `ch1/ch2`, `read_screen` soporta `vna`/`sa`, y nueva herramienta `firmware_touch` (y acción `touch` en `vna_firmware_control`) inyecta coordenadas táctiles `0..479 × 0..319` reales.

---

## 4. Resumen de Verificación Ejecutada (2026-12-16)

- **Compilación unificada (`cmd /c build.bat`):** `exit 0`, `INTEGRATION_OK: 0 incidencias; 123 pruebas CTest; Qt=sí`, `0` objetos `src/*.cpp.obj` con `#deps 0`, `engine_tests` `284/284 PASS`, binario final `build/lab_3d.exe` SHA-256 `1CBD2E8A95AA14CDB8C11DCE9C3B0C9612A4F7BF12E18C38622BF686A53650D6`.
- **Pruebas verificadas sobre el árbol unificado final (`122/123` CTest aprobados):**
  - `instrument_full_panel_manual_parity_tests`: **`46/46 PASS`** (estado eléctrico + SCPI + física de los 4 equipos de mesa, `0` stubs).
  - `lab3d_full_panel_manual_parity_tests` (`--full-panel-manual-parity-self-test`, en `build/` y `dist/`): **`62/62 PASS`** (`130/130` controles despachados, `0` stubs, verificación de cambios reales de estado, solver y framebuffer GPU).
  - `lab3d_ui_qt_events` (`build/test-results/ui-qt/ui_test_report.json`): **`173/173 PASS (0 fails)`**, incluyendo `panel_3d_click_dispatch: Qt dispatch: 130/130, stubs=0`.
  - `lab3d_nanovna_live_tests` (en `build/` y `dist/`): **`23/23 PASS`** (táctil vivo `touch_diff_px=25023`).
  - `lab3d_tinysa_live_tests` (en `build/` y `dist/`): **`12/12 PASS`** (táctil vivo `touch_diff_px=22302`).
  - `gds_parity_tests` (`build/test-results/gds-parity/parity_report.md`): **`17/17 CONFIRMED`** (`142/142` `*LRN?`, `22/22` SCPI, `439/439` aristas, `15/15` raíces 3D, `B3` Win32 `SendInput`, `207/207` acuerdo numérico / `0` fuera de tolerancia).
  - `kicad_cli_verify` (`5/5` esquemáticos y `11/11` PCBs, `0` errores DRC), `catalog_reference_observations_tests` (`16/16 PASS` + `reference_observer.py`: `93/93` piezas / `1 181` observaciones / `0` fallos), `fpga_synth_pnr_tests` (`9/9 PASS`), `lab3d_bode_ui` (`57/57 PASS`), nivel rápido `-L fast -j 4` (`44/44 PASS`), `lab_cli_tests`, `labgui_qt_interactions`, `mcp_server_tests`, `mcp_live_bridge_tests`, `lab3d_packaging_tests`, `lab3d_connection_inspector_qml`, `lab3d_schematic_drawing_qml`, `js_oracle_tests` (`66/66`), `no_tec_branding_tests` (`0` violaciones), `ninja_header_deps_tests` (`10/10`): **PASS**.
  - Único fallo por entorno de escritorio activo: `#65 lab3d_external_os_input_tests` (`Cursor desviado: esperado=499,316 actual=598,532`).
- **Paquete portable limpio (`tools/package_release.py --verify`):** **`PORTABLE_VERIFY_OK`** en `dist/Emulador-Electronica-portable/` (`1 689` archivos, `263 675 884 B`, **`8/8` SHA-256 MATCH** y **`4/4` autopruebas ejecutadas directamente desde `dist/` PASS**).
- **Inspección visual directa:** verificadas `lab_3d_clean.png`, `lab_gui_2d_dark.png`, `14_trigger.png`, `r8_han_duty.png`, `gdm_rel_edit.png`, `04_gpe2323_series.png`, `gdm_absolute_dbm.png`, `gpe_r8_parallel.png`, `09_set_view.png`, `10_dual_50ohm.png`, `gds_cursor_math_product.png` en `evidencias/interacciones/ui_audit_manuales/`, más `evidencias/interacciones/gds_audit_{bus,utility,utility_es,probe_comp,help,unsupported_popup}.png` y `evidencias/interacciones/oleada1_tinysa_3d.png`.
- **Elementos `PENDING` / `BLOCKED` externos:** etiqueta trasera física exacta del Hantek HDG3000B (`UNKNOWN`, selector honesto `15–100 MHz`), verificación física directa frente a unidades reales en laboratorio, y volcados binarios de firmware oficiales para `GDM-8341`, `GPE-2323` y `HDG3000B` (`BLOCKED_MISSING_FIRMWARE`; permanecen en modelos conductuales + SCPI completos).
