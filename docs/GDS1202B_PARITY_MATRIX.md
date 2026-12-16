# Matriz de Paridad Exhaustiva — GW Instek GDS-1202B (V1.32)

## 1. Alcance y Procedencia Técnica

- **Referencia de firmware:** GW Instek GDS-1202B (`*IDN? -> GW,GDS-1202B,EMU000001,V1.32`) ejecutado sin modificar dentro de QEMU `10.0.0` nativo Windows x64 (`xilinx-zynq-gds1000b`, sin WSL2 ni Python en runtime) con PL FPGA modelado (`tools/gds_vm/qemu_devices/{gds1000b_fpga_core,gds1000b_lcdc,gds1000b_iofpga}.c`) y puente nativo C++23 (`build/gds_bridge_daemon.exe` + memoria compartida `win32-shm`).
- **Artefactos técnicos en el repositorio:** Se versionan los artefactos derivados estructurales (`data/gds1202b/{keymap,menu_atlas}.json`), los parches unificados de QEMU (`tools/gds_vm/patches/`), los dispositivos PL FPGA y el paquete oficial incluido (`data/gds1202b/firmware/GDS-1000B-v1.32-oficial.zip`).
- **Validación contra equipo físico real:** `PENDING` (pendiente de cotejo con osciloscopio físico GW Instek GDS-1202B). Todas las marcas `CONFIRMED` en este documento acreditan paridad verificada contra el **firmware oficial sin modificar + PL FPGA modelado** y el **Manual de Usuario / Manual de Programación SCPI GDS-1000B**.

### Artefactos derivados versionados

| Archivo | Contenido | SHA-256 |
|---|---|---|
| `data/gds1202b/keymap.json` | 64 controles físicos GDS-1202B (`49 CONFIRMED`, `8 NOT_AVAILABLE_ON_1202B`, `7 HARDWARE_ONLY`) | `4afd317337ac535aa7e79c59b8e918487d222608349a0ff48451c98f88a6ce39` |
| `data/gds1202b/menu_atlas.json` | Atlas completo 15 raíces · 83 nodos · 439 aristas · `fixpoint_reached=True` | `51415416f5ab3b1a4bed5c90cbac2f30a2f73692036b48e8091629758ef8aa6b` |

## 2. Esquema JSON Fijo de `data/gds1202b/menu_atlas.json`

```json
{
  "schema_version": 1,
  "instrument": "GDS-1202B",
  "firmware_version": "V1.32",
  "scpi_idn": "GW,GDS-1202B,GDS1202B-VM,V1.32",
  "generated_utc": "ISO-8601 UTC",
  "fixpoint_reached": true,
  "crawl_stats": { "roots_crawled": 15, "total_nodes": 83, "total_edges": 439, "unique_scpi_keys_mutated": 67, "ocr_unique_slots": 610, "elapsed_s": 724.54 },
  "default_lrn": { ":CHANnel1:COUPling": "DC", "... (142 campos *LRN?)": "..." },
  "mutated_scpi_keys": [ "... (67 claves SCPI mutadas por el panel frontal)" ],
  "roots": { "<root_name>": { "key": "<name>", "raw": 45, "root_node_id": "ch1_000", "node_count": 3, "edge_count": 17, "fixpoint": true } },
  "nodes": [
    {
      "id": "ch1_000", "root": "ch1", "node_role": "bottom_menu|side_menu", "path": ["ch1"],
      "bottom_open": true, "side_open": false, "bottom_hash": "sha256_16", "side_hash": "sha256_16", "menu_hash": "sha256_16",
      "side_header": "",
      "bottom_slots": [{ "slot": 1, "key": "f1", "label": "...", "active": false }],
      "side_slots": [{ "slot": 1, "key": "side1", "label": "...", "active": false }],
      "scpi_diff_from_default": { "<scpi_key>": "<val>" },
      "edges": [{ "action": "f4", "slot_label": "...", "to": "ch1_001", "kind": "open_submenu|inline_cycle|side_select|submenu_page|menu_switch|modal_guarded|noop|close", "scpi_changes": {} }],
      "inline_cycles": { "f1": [{ "step": 1, "slot_label": "...", "scpi_changes_from_parent": {} }] }
    }
  ]
}
```

## 3. Cobertura de las 15 Raíces de Menú del Firmware (Gate G3)

| # | Raíz | Tecla física (`raw`) | Nodos | Aristas | Punto fijo (`fixpoint`) | Submenús / Funciones principales cubiertas en el núcleo nativo C++23 |
|---:|---|---:|---:|---:|---|---|
| 1 | `ch1` | `45` | 3 | 17 | CONFIRMED | Coupling (DC/AC/GND), Impedance (1MΩ fijo), Invert, Bandwidth (Full/20M/100M), Expand (Ground/Center), Position (Set 0), Probe (V/I, Atten, Deskew) |
| 2 | `ch2` | `53` | 3 | 17 | CONFIRMED | Mismo árbol completo independiente para CH2 + encendido automático de CH2 |
| 3 | `trigger` | `39` | 7 | 37 | CONFIRMED | Type (Edge/Delay/Pulse/Video/Others), Source (CH1/CH2/Alternate/ACLine/EXT con bloqueo 2ch), Coupling (DC/AC/HF/LF/NoiseRej), Slope, Level (TTL/ECL/50%), Mode (Auto/Normal), Holdoff |
| 4 | `measure` | `17` | 13 | 67 | CONFIRMED | Add (36 mediciones oficiales: 16 V/I + 11 Time + 9 Delay/Phase), Remove, Gating (Off/Screen/Cursors), Display All, High-Low (Auto/Hist/MinMax), Statistics, Ref Levels (90/50/10%) |
| 5 | `cursor` | `18` | 1 | 7 | CONFIRMED | H Cursor, V Cursor, H Unit (s/Hz/%/°), Position (X1/X2/Y1/Y2), Tracking, Readouts dT/1/dT/dV |
| 6 | `math` | `46` | 7 | 37 | CONFIRMED | Dual Wfm (+, -, ×, ÷), FFT (Hanning/Hamming/Blackman/Rect, dB/Vrms), Advanced Math (expresiones + VAR1/VAR2) |
| 7 | `acquire` | `20` | 4 | 22 | CONFIRMED | Mode (Sample/PeakDet/Average/HighRes), Record Length (1k/10k/100k/1M/10M), XY Mode, Roll Mode, Interpolation (Sin(x)/x / Linear) |
| 8 | `display` | `33` | 4 | 22 | CONFIRMED | Mode (Vectors/Dots), Persistence (Off/Variable/Infinite), Waveform/Graticule Intensity, Graticule (Full/Grid/Cross/Frame) |
| 9 | `zoom` | `37` | 1 | 7 | CONFIRMED | Ventana horizontal Zoom ON/OFF, escala secundaria Zoom s/div y posición Zoom |
| 10 | `utility` | `36` | 11 | 57 | CONFIRMED | System Info, I/O (USB-CDC, sin Ethernet en 2ch), Language, Date/Time, Buzzer, Probe Comp (1kHz–200kHz), Self Cal/Diag, Hardcopy Config |
| 11 | `save_recall` | `35` | 9 | 47 | CONFIRMED | Save/Recall Setup (S1–S20, `*SAV`/`*RCL`), Save Waveform (CSV/LSF), Save Image (PNG/BMP), File Utilities, Edit Label Keypad |
| 12 | `ref` | `47` | 6 | 32 | CONFIRMED | Referencias R1–R4 ON/OFF, Vertical/Horizontal escala, Edit Labels, Ref Details, Save To File |
| 13 | `bus` | `48` | 11 | 57 | CONFIRMED | Decodificación serial BUS1 (UART/I2C/SPI/CAN/LIN), Define Inputs, Threshold, Configure, Display (Hex/Bin/ASCII), Event Table, Edit Labels |
| 14 | `app` | `19` | 2 | 12 | CONFIRMED | Menú APP del panel frontal (Go-NoGo, DVM, DataLog, Digital Filter, Mask — botón físico distinto de MATH/FFT) |
| 15 | `help` | `34` | 1 | 1 | CONFIRMED | Sistema Help interactivo a pantalla completa (conmutación exclusiva vía KEY 34; Default no sale de Help) |

## 4. Inventario Completo de los 64 Controles Físicos del GDS-1202B (Gate G1 + Fase 5)

| # | ID 3D / Simulador | Nombre firmware | Tipo | Código raw / enc | Estado firmware | Estado 3D / Nativo |
|---:|---|---|---|---|---|---|
| 1 | `GDS_SK_F1` | `Bottom Softkey F1` | `button` | `KEY 1 (0x42)` | `CONFIRMED` | CONFIRMED (3D + GdsMenuModel + SCPI) |
| 2 | `GDS_SK_F2` | `Bottom Softkey F2` | `button` | `KEY 2 (0x43)` | `CONFIRMED` | CONFIRMED (3D + GdsMenuModel + SCPI) |
| 3 | `GDS_SK_F3` | `Bottom Softkey F3` | `button` | `KEY 3 (0x44)` | `CONFIRMED` | CONFIRMED (3D + GdsMenuModel + SCPI) |
| 4 | `GDS_SK_F4` | `Bottom Softkey F4` | `button` | `KEY 4 (0x45)` | `CONFIRMED` | CONFIRMED (3D + GdsMenuModel + SCPI) |
| 5 | `GDS_SK_F5` | `Bottom Softkey F5` | `button` | `KEY 5 (0x46)` | `CONFIRMED` | CONFIRMED (3D + GdsMenuModel + SCPI) |
| 6 | `GDS_SK_F6` | `Bottom Softkey F6` | `button` | `KEY 6 (0x47)` | `CONFIRMED` | CONFIRMED (3D + GdsMenuModel + SCPI) |
| 7 | `GDS_SK_F7` | `Bottom Softkey F7` | `button` | `KEY 7 (0x48)` | `CONFIRMED` | CONFIRMED (3D + GdsMenuModel + SCPI) |
| 8 | `GDS_SIDE_1` | `Side Softkey 1 (Top)` | `button` | `KEY 14 (0x4f)` | `CONFIRMED` | CONFIRMED (3D + GdsMenuModel + SCPI) |
| 9 | `GDS_SIDE_2` | `Side Softkey 2` | `button` | `KEY 13 (0x4e)` | `CONFIRMED` | CONFIRMED (3D + GdsMenuModel + SCPI) |
| 10 | `GDS_SIDE_3` | `Side Softkey 3` | `button` | `KEY 12 (0x4d)` | `CONFIRMED` | CONFIRMED (3D + GdsMenuModel + SCPI) |
| 11 | `GDS_SIDE_4` | `Side Softkey 4` | `button` | `KEY 11 (0x4c)` | `CONFIRMED` | CONFIRMED (3D + GdsMenuModel + SCPI) |
| 12 | `GDS_SIDE_5` | `Side Softkey 5 (Bottom)` | `button` | `KEY 10 (0x4b)` | `CONFIRMED` | CONFIRMED (3D + GdsMenuModel + SCPI) |
| 13 | `GDS_BTN_MENU_OFF` | `Menu Off` | `button` | `KEY 9 (0x4a)` | `CONFIRMED` | CONFIRMED (3D + GdsMenuModel + SCPI) |
| 14 | `GDS_BTN_SELECT` | `Select` | `button` | `KEY 16 (0x51)` | `CONFIRMED` | CONFIRMED (3D + GdsMenuModel + SCPI) |
| 15 | `GDS_BTN_HARDCOPY` | `Hardcopy` | `button` | `KEY 15 (0x50)` | `CONFIRMED` | CONFIRMED (3D + GdsMenuModel + SCPI) |
| 16 | `GDS_BTN_OPTION` | `Option (MSO/LA)` | `button` | `KEY 8 (0x49)` | `NOT_AVAILABLE_ON_1202B` | NOT_AVAILABLE_ON_1202B (popup/no-op) |
| 17 | `GDS_BTN_MEASURE` | `Measure` | `button` | `KEY 17 (0x52)` | `CONFIRMED` | CONFIRMED (3D + GdsMenuModel + SCPI) |
| 18 | `GDS_BTN_CURSOR` | `Cursor` | `button` | `KEY 18 (0x53)` | `CONFIRMED` | CONFIRMED (3D + GdsMenuModel + SCPI) |
| 19 | `GDS_BTN_APP` | `APP` | `button` | `KEY 19 (0x54)` | `CONFIRMED` | CONFIRMED (3D + GdsMenuModel + SCPI) |
| 20 | `GDS_BTN_ACQUIRE` | `Acquire` | `button` | `KEY 20 (0x55)` | `CONFIRMED` | CONFIRMED (3D + GdsMenuModel + SCPI) |
| 21 | `GDS_BTN_AUTOSET` | `Autoset` | `button` | `KEY 21 (0x56)` | `CONFIRMED` | CONFIRMED (3D + GdsMenuModel + SCPI) |
| 22 | `GDS_BTN_SINGLE` | `Single` | `button` | `KEY 22 (0x57)` | `CONFIRMED` | CONFIRMED (3D + GdsMenuModel + SCPI) |
| 23 | `GDS_BTN_RUNSTOP` | `Run/Stop` | `button` | `KEY 23 (0x58)` | `CONFIRMED` | CONFIRMED (3D + GdsMenuModel + SCPI) |
| 24 | `GDS_BTN_DEFAULT` | `Default` | `button` | `KEY 24 (0x59)` | `CONFIRMED` | CONFIRMED (3D + GdsMenuModel + SCPI) |
| 25 | `GDS_BTN_DISPLAY` | `Display` | `button` | `KEY 33 (0x62)` | `CONFIRMED` | CONFIRMED (3D + GdsMenuModel + SCPI) |
| 26 | `GDS_BTN_HELP` | `Help` | `button` | `KEY 34 (0x63)` | `CONFIRMED` | CONFIRMED (3D + GdsMenuModel + SCPI) |
| 27 | `GDS_BTN_SAVE_RECALL` | `Save/Recall` | `button` | `KEY 35 (0x64)` | `CONFIRMED` | CONFIRMED (3D + GdsMenuModel + SCPI) |
| 28 | `GDS_BTN_UTILITY` | `Utility` | `button` | `KEY 36 (0x65)` | `CONFIRMED` | CONFIRMED (3D + GdsMenuModel + SCPI) |
| 29 | `GDS_BTN_ZOOM` | `Zoom` | `button` | `KEY 37 (0x66)` | `CONFIRMED` | CONFIRMED (3D + GdsMenuModel + SCPI) |
| 30 | `GDS_BTN_PLAY_PAUSE` | `Play/Pause` | `button` | `KEY 38 (0x67)` | `CONFIRMED` | CONFIRMED (3D + GdsMenuModel + SCPI) |
| 31 | `GDS_BTN_SEARCH` | `Search` | `button` | `KEY 41 (0x6a)` | `NOT_AVAILABLE_ON_1202B` | NOT_AVAILABLE_ON_1202B (popup/no-op) |
| 32 | `GDS_BTN_SEARCH_LEFT` | `Search Arrow Left` | `button` | `KEY 42 (0x6b)` | `NOT_AVAILABLE_ON_1202B` | NOT_AVAILABLE_ON_1202B (popup/no-op) |
| 33 | `GDS_BTN_SEARCH_RIGHT` | `Search Arrow Right` | `button` | `KEY 43 (0x6c)` | `NOT_AVAILABLE_ON_1202B` | NOT_AVAILABLE_ON_1202B (popup/no-op) |
| 34 | `GDS_BTN_SET_CLEAR` | `Set/Clear` | `button` | `KEY 44 (0x6d)` | `NOT_AVAILABLE_ON_1202B` | NOT_AVAILABLE_ON_1202B (popup/no-op) |
| 35 | `GDS_BTN_TRIG_MENU` | `Trigger Menu` | `button` | `KEY 39 (0x68)` | `CONFIRMED` | CONFIRMED (3D + GdsMenuModel + SCPI) |
| 36 | `GDS_BTN_TRIG_50` | `Trigger 50%` | `button` | `KEY 40 (0x69)` | `CONFIRMED` | CONFIRMED (3D + GdsMenuModel + SCPI) |
| 37 | `GDS_BTN_TRIG_FORCE` | `Force-Trig` | `button` | `KEY 56 (0x79)` | `CONFIRMED` | CONFIRMED (3D + GdsMenuModel + SCPI) |
| 38 | `GDS_BTN_CH1` | `CH1` | `button` | `KEY 45 (0x6e)` | `CONFIRMED` | CONFIRMED (3D + GdsMenuModel + SCPI) |
| 39 | `GDS_BTN_CH2` | `CH2` | `button` | `KEY 53 (0x76)` | `CONFIRMED` | CONFIRMED (3D + GdsMenuModel + SCPI) |
| 40 | `GDS_BTN_MATH` | `Math` | `button` | `KEY 46 (0x6f)` | `CONFIRMED` | CONFIRMED (3D + GdsMenuModel + SCPI) |
| 41 | `GDS_BTN_REF` | `Ref` | `button` | `KEY 47 (0x70)` | `CONFIRMED` | CONFIRMED (3D + GdsMenuModel + SCPI) |
| 42 | `GDS_BTN_BUS` | `Bus` | `button` | `KEY 48 (0x71)` | `CONFIRMED` | CONFIRMED (3D + GdsMenuModel + SCPI) |
| 43 | `GDS_PUSH_VPOS1` | `CH1 Position Push-to-Zero` | `knob_push` | `KEY 50 (0x73)` | `CONFIRMED` | CONFIRMED (3D + GdsMenuModel + SCPI) |
| 44 | `GDS_PUSH_VPOS2` | `CH2 Position Push-to-Zero` | `knob_push` | `KEY 52 (0x75)` | `CONFIRMED` | CONFIRMED (3D + GdsMenuModel + SCPI) |
| 45 | `GDS_PUSH_HPOS` | `Horizontal Position Push-to-Zero` | `knob_push` | `KEY 68 (0x85)` | `CONFIRMED` | CONFIRMED (3D + GdsMenuModel + SCPI) |
| 46 | `GDS_PUSH_TRIG` | `Trigger Level Push-to-Zero` | `knob_push` | `KEY 71 (0x88)` | `CONFIRMED` | CONFIRMED (3D + GdsMenuModel + SCPI) |
| 47 | `GDS_BTN_CH4_4CH_ONLY` | `CH4 (4-ch models only)` | `button` | `KEY 55 (0x78)` | `NOT_AVAILABLE_ON_1202B` | NOT_AVAILABLE_ON_1202B (popup/no-op) |
| 48 | `GDS_PUSH_VPOS3_4CH_ONLY` | `VPos3 Push (4-ch only)` | `knob_push` | `KEY 70 (0x87)` | `NOT_AVAILABLE_ON_1202B` | NOT_AVAILABLE_ON_1202B (popup/no-op) |
| 49 | `GDS_PUSH_VPOS4_4CH_ONLY` | `VPos4 Push (4-ch only)` | `knob_push` | `KEY 72 (0x89)` | `NOT_AVAILABLE_ON_1202B` | NOT_AVAILABLE_ON_1202B (popup/no-op) |
| 50 | `GDS_KNOB_VARIABLE` | `Variable Knob` | `encoder` | `ENC 1` | `CONFIRMED` | CONFIRMED (3D + GdsMenuModel + SCPI) |
| 51 | `GDS_KNOB_HPOS` | `Horizontal Position Knob` | `encoder` | `ENC 2 + PUSH KEY 68` | `CONFIRMED` | CONFIRMED (3D + GdsMenuModel + SCPI) |
| 52 | `GDS_KNOB_SDIV` | `Horizontal Scale (Time/div)` | `encoder` | `ENC 3` | `CONFIRMED` | CONFIRMED (3D + GdsMenuModel + SCPI) |
| 53 | `GDS_KNOB_TRIG` | `Trigger Level Knob` | `encoder` | `ENC 4 + PUSH KEY 71` | `CONFIRMED` | CONFIRMED (3D + GdsMenuModel + SCPI) |
| 54 | `GDS_KNOB_VPOS1` | `CH1 Vertical Position Knob` | `encoder` | `ENC 5 + PUSH KEY 50` | `CONFIRMED` | CONFIRMED (3D + GdsMenuModel + SCPI) |
| 55 | `GDS_KNOB_VPOS2` | `CH2 Vertical Position Knob` | `encoder` | `ENC 6 + PUSH KEY 52` | `CONFIRMED` | CONFIRMED (3D + GdsMenuModel + SCPI) |
| 56 | `GDS_KNOB_CH1_VDIV` | `CH1 Vertical Scale (V/div)` | `encoder` | `ENC 9` | `CONFIRMED` | CONFIRMED (3D + GdsMenuModel + SCPI) |
| 57 | `GDS_KNOB_CH2_VDIV` | `CH2 Vertical Scale (V/div)` | `encoder` | `ENC 10` | `CONFIRMED` | CONFIRMED (3D + GdsMenuModel + SCPI) |
| 58 | `GDS_JACK_CH1` | `CH1 BNC Input` | `bnc` | `—` | `HARDWARE_ONLY` | CONFIRMED (3D + eléctrico/UI nativo) |
| 59 | `GDS_JACK_CH2` | `CH2 BNC Input` | `bnc` | `—` | `HARDWARE_ONLY` | CONFIRMED (3D + eléctrico/UI nativo) |
| 60 | `GDS_JACK_EXT_TRIG` | `EXT TRIG BNC Input` | `bnc` | `—` | `HARDWARE_ONLY` | CONFIRMED (3D + eléctrico/UI nativo) |
| 61 | `GDS_TERM_PROBE_COMP` | `Probe Comp 2V / 1kHz Output` | `terminal` | `—` | `HARDWARE_ONLY` | CONFIRMED (3D + eléctrico/UI nativo) |
| 62 | `GDS_TERM_GND` | `Front Ground Terminal` | `terminal` | `—` | `HARDWARE_ONLY` | CONFIRMED (3D + eléctrico/UI nativo) |
| 63 | `GDS_PORT_USB_HOST` | `Front USB Host Port` | `usb` | `—` | `HARDWARE_ONLY` | CONFIRMED (3D + eléctrico/UI nativo) |
| 64 | `GDS_BTN_POWER` | `Power Switch` | `power_switch` | `—` | `HARDWARE_ONLY` | CONFIRMED (3D + eléctrico/UI nativo) |

## 5. Matriz Funcional Completa (Manual de Usuario & Programación GDS-1000B / GDS-1202B)

| Categoría | Función / Subsistema | Comandos SCPI / Claves `*LRN?` | Estado nativo C++23 | Notas técnicas GDS-1202B |
|---|---|---|---|---|
| Identificación & Reset | `*IDN?`, `*RST`, `*LRN?` (142 campos) | `*IDN?`, `*RST`, `*LRN?`, `*SAV`, `*RCL`, `*OPC?`, `*CLS`, `*ESR?` | `CONFIRMED` | Formato exacto 142 campos incluyendo `:ACQuire:MODe SAMPE` y `:TRIGger:FREQuency infmHz` |
| Vertical CH1/CH2 | Escala V/div (1 mV/div .. 10 V/div, pasos 1-2-5) | `:CHANnel<1|2>:SCALe` | `CONFIRMED` | Escalera oficial 1-2-5 + atenuación de sonda |
| Vertical CH1/CH2 | Acoplamiento DC / AC / GND | `:CHANnel<1|2>:COUPling` | `CONFIRMED` | Modelado físico AC/DC/GND en adquisición |
| Vertical CH1/CH2 | Impedancia de entrada fija 1 MΩ // 14–16 pF | `:CHANnel<1|2>:IMPedance` | `CONFIRMED` | Fija 1 MΩ en GDS-1202B (sin opción 50 Ω) |
| Vertical CH1/CH2 | Límite de ancho de banda (Full 200M / 100M / 20M) | `:CHANnel<1|2>:BWLimit` | `CONFIRMED` | Filtro 3 niveles `FULL`, `20MHz`, `100MHz` |
| Vertical CH1/CH2 | Inversión de polaridad, Expand Ground/Center, Deskew | `:CHAN<x>:INVert`, `:EXPand`, `:DESKew`, `:POSition` | `CONFIRMED` | Push-to-zero de VPos1/VPos2 |
| Vertical CH1/CH2 | Sonda Voltage/Current + Atenuación (0.001x..1000x) | `:CHAN<x>:PROBe:TYPe`, `:PROBe:RATio` | `CONFIRMED` | Factor de pantalla independiente de carga física |
| Horizontal & Zoom | Base de tiempo 2 ns/div .. 100 s/div (1-2-5) | `:TIMebase:SCALe`, `:POSition`, `:EXPand` | `CONFIRMED` | Push-to-zero HPos + resolución real de muestreo |
| Horizontal & Zoom | Ventana Zoom + Play/Pause | `:TIMebase:MODe`, `:TIMebase:WINDow:SCALe`, `:WINDow:POSition` | `CONFIRMED` | Tecla física `KEY 37` (traductor 2-ch `54->37`) |
| Trigger | Edge / Delay / Pulse Width / Video / Others | `:TRIGger:TYPe`, `:SOURce`, `:COUPling`, `:EDGe:SLOPe`, `:LEVel`, `:MODe`, `:HOLDoff` | `CONFIRMED` | TTL 1.4V, ECL -1.3V, 50% automático, Force-Trig |
| Trigger | Comportamiento EXT Trigger en 2 canales (CH1+CH2 activos) | `:TRIGger:SOURce EXT` | `CONFIRMED` | En GDS-1202B `EXT` se bloquea cuando CH1 y CH2 están ambos ON (p.15/p.84 manual) |
| Trigger | Alternating Trigger, Noise Reject, HF/LF Reject | `:TRIGger:ALTernate`, `:NREJ`, `:COUPling` | `CONFIRMED` | Integrado en `GdsSettings` + `GdsScpi` |
| Acquire | Sample, Peak Detect, Average (2..256), High-Res | `:ACQuire:MODe`, `:AVERage`, `:RECOrdlength`, `:INTERpolation` | `CONFIRMED` | Record length 1k / 10k / 100k / 1M / 10M |
| Acquire | Modo XY (Curva I-V / Lissajous) | `:ACQuire:MODe XY` / `:DISPlay:XY` | `CONFIRMED` | Verificado en Lab 7B y Lab 9 |
| Display | Vectors/Dots, Persistencia, Intensidad, Retícula | `:DISPlay:MODe`, `:PERSistence`, `:WAVEform`, `:GRATicule` | `CONFIRMED` | 15 nodos/aristas verificados en atlas |
| Measure (36 ítems) | 16 mediciones V/I (`PK2PK`, `MAX`, `MIN`, `AMPL`, `HIGH`, `LOW`, `MEAN`, `CMEAN`, `RMS`, `CRMS`, `AREA`, `CAREA`, `ROVSHOOT`, `FOVSHOOT`, `RPRESHOOT`, `FPRESHOOT`) | `:MEASure:<item>?`, `:MEASUrement:MEAS<1..8>:*` | `CONFIRMED` | Todos los 16 algoritmos implementados en `GdsMeasurements36.h` |
| Measure (36 ítems) | 11 mediciones Tiempo (`FREQ`, `PER`, `RIS`, `FALL`, `PWIDTH`, `NWIDTH`, `PDUTY`, `NDUTY`, `PPULSE`, `NPULSE`, `REDGE`/`FEDGE`) | `:MEASure:<item>?`, `:MEASUrement:MEAS<1..8>:*` | `CONFIRMED` | Todos los 11 algoritmos implementados en `GdsMeasurements36.h` |
| Measure (36 ítems) | 9 mediciones Retardo/Fase (`FRR`, `FRF`, `FFR`, `FFF`, `LRR`, `LRF`, `LFR`, `LFF`, `PHAse`) | `:MEASure:<item>?`, `:MEASUrement:MEAS<1..8>:*` | `CONFIRMED` | Todos los 9 algoritmos de dos fuentes implementados |
| Measure (Config) | Gating (Off/Screen/Cursors), High-Low (Auto/Hist/MinMax), Ref Levels (90/50/10%), Statistics | `:MEASure:GATing`, `:HIGHLow`, `:STATistics`, `:REFLevels` | `CONFIRMED` | Afecta cálculo real de `GdsMeasurements36.h` |
| Cursors | H/V/Tracking, Unidades (s, Hz, %, °), Lecturas ΔT, 1/ΔT, ΔV | `:CURSor:MODe`, `:SOURce`, `:H1Position`, `:H2Position`, `:V1Position`, `:V2Position`, `:HUNIT` | `CONFIRMED` | Integrado en renderizador y SCPI |
| Math / FFT / AdvMath | Dual Wfm (+, -, ×, ÷), FFT (Hanning/Hamming/Blackman/Rect, dB/Vrms), Advanced Math | `:MATH:TYPe`, `:DUAL:*`, `:FFT:*`, `:ADVanced:*`, `:MATHVAR:*` | `CONFIRMED` | Evaluación en tiempo real y en traza congelada STOP |
| Reference Waveforms | R1..R4 almacenamiento, escala, etiquetas y exportación | `:REF<1..4>:DISPlay`, `:SCALe`, `:POSition`, `:LABel` | `CONFIRMED` | Árbol completo de 6 nodos/32 aristas en atlas |
| Serial Bus Decode | BUS1: UART, I2C, SPI, CAN, LIN, Event Table, Display Hex/Bin/ASCII | `:BUS1:TYPe`, `:STATE`, `:DISPlay`, `:UART:*`, `:I2C:*`, `:SPI:*`, `:CAN:*`, `:LIN:*`, `:LABel` | `CONFIRMED` | Árbol completo de 11 nodos/57 aristas en atlas; decodificador de tramas en `GdsSettings` + `GdsMenuModel` |
| Save / Recall | Setups S1–S20 (`*SAV`/`*RCL`), Waveforms CSV/LSF, Screen PNG, File Utilities | `:SAVe:*`, `:RECall:*`, `*SAV`, `*RCL`, `:HARDcopy:*` | `CONFIRMED` | 9 nodos/47 aristas + exportación real CSV/PNG |
| Utility & Probe Comp | System Info, I/O USB-CDC, Language, Buzzer, Probe Comp (2 Vpp, 1 kHz–200 kHz), Hardcopy | `:SYSTem:*`, `:HARDcopy:*`, `:CALibrate:*` | `CONFIRMED` | Terminal 3D `GDS_TERM_PROBE_COMP` inyecta onda cuadrada 2 Vpp calibrada |
| APP Menu | Menú APP (Go-NoGo, DVM, DataLog, Digital Filter, Mask) | Navegación de atlas `app` (`KEY 19`) | `CONFIRMED` | Separado fielmente de MATH/FFT (`GDS_BTN_FFT` abre APP, no activa FFT) |
| Help System | Ayuda interactiva a pantalla completa | Toggle exclusivo `KEY 34` (Default no sale de Help) | `CONFIRMED` | Trampa modal exacta del firmware V1.32 reproducida |
| Controles no soportados en 1202B | Option, Search, ◀, ▶, Set/Clear, CH3, CH4, Ethernet LAN | Popups `Not supported for this model!` / no-op en 2-ch | `NOT_AVAILABLE_ON_1202B` | Reproducido fielmente sin inventar funciones de modelos 4-ch/GDS-1000B-2000E |
| Hardware físico frontal | Power On/Off, BNC CH1/CH2/EXT, Probe Comp 2Vpp, GND Lug, USB Host | Controles 3D interactivos `GDS_BTN_POWER`, `GDS_JACK_EXT_TRIG`, `GDS_TERM_PROBE_COMP`, `GDS_TERM_GND`, `GDS_PORT_USB_HOST` | `CONFIRMED` | Todos mapeados en `PanelAreas.inc` + `LabBridge` |
| Validación física TEC | Cotejo con unidad física real GW Instek GDS-1202B en laboratorio EL-2110 | Comparación física directa | `PENDING` | No reclamada sin acceso al hardware físico real |

## 6. Resumen de Verificación por Compuertas (G1–G7)

- **G1 (Keymap & Encoders):** `CONFIRMED` — 64/64 controles clasificados (`49 CONFIRMED`, `8 NOT_AVAILABLE_ON_1202B`, `7 HARDWARE_ONLY`) en `data/gds1202b/keymap.json`.
- **G2 (SCPI Oracle sin modificar firmware):** `CONFIRMED` — canal USB-CDC auténtico `/dev/ttyGS0 -> /dev/ttyPS0` (`*IDN?` `31.9 ms`, `*LRN?` 142 campos `47.3 ms`, `*RST`, `KEY`/`ENC`/`KNOBPUSH`).
- **G3 (Atlas exhaustivo de 15 raíces):** `CONFIRMED` — 15/15 raíces con `fixpoint_reached=true`, 83 nodos, 439 aristas, 67 claves SCPI mutadas en `data/gds1202b/menu_atlas.json`.
- **G4 (Paridad diferencial núcleo nativo vs firmware V1.32 nativo Windows x64):** `CONFIRMED` — `tests/gds_parity/run_parity.py` (`evidencias/gds_parity/parity_report.{json,md}`): **`17/17` aprobadas (`0` fallos, `0` divergencias)**: transporte cero-copia `win32-shm`, `*IDN?`, `142/142` claves `*LRN?`, `141/141` valores por defecto, `22/22` roundtrips SCPI, bloqueo `EXT` con CH1+CH2 activos, **`439/439 (100.0 %)` aristas del atlas (`83/83` nodos alcanzables)**, **`15/15` raíces 3D** (incluyendo alias `GDS_BTN_APP` y `GDS_BTN_TRIG_MENU`), visibilidad real por registro hardware **`LCDC + 0x0084`** (`CH1+CH2 ON -> 2849/3392 px`, `CH2 OFF` bajo señal viva `4 Vpp -> 0 px cian`, `CH1 OFF -> 0 px amarillos`), trampa modal `Help`, `Push-to-Zero` HPOS, `5/5` popups no soportados, caminata aleatoria `seed=1202` (`25/25`) y `14/14` presets EL-2110. `gds_menu_model_tests`: **`232/232 PASS`** (incluyendo atenuación BW `20/100/200 MHz`, AC/DC/GND, inversión, recorte `±4,2 div`, aliasing Nyquist, `Average/HighRes` y carga real de sonda `1 MΩ / 10 MΩ`).
- **G5 (36 mediciones automáticas × 6 formas de onda):** `CONFIRMED` — `216/216` consultas SCPI nativas exitosas (`GdsMeasurements36.h`) y **`207/207 (100.0 %)`** concordancia numérica en todos los pares comparables (`0` fuera de tolerancia, `core_V_pass=True`, `8` `unavailable_both` en `FRR..LFF` y `1` `one_sided` documentado en `lab10_bridge_rectifier PHASE`: nativo `"?"` frente a `-174.4°` del firmware V1.32 debido a la lectura OOB `j=15` demostrada por desensamblado ARM en `0x2c4938..0x2c4974` sobre riel DC plano `< 0,20 div`).
- **G6 (Interacción 3D real por `Win32 SendInput` en modo firmware y pruebas Qt):** `CONFIRMED` en modo firmware (`B3 live_firmware_os_sendinput` **`PASS`** en `run_parity.py`: `fw V/div: 100 mV -> 200 mV -> Default 2.00 V`, `fw s/div: 10 us -> 20 us`, `fw CH2: ON`) y `lab3d_input_routing_tests` (`PASS`); nota de entorno: `lab3d_external_os_input_tests` completo requiere sesión de escritorio sin contención de foco.
- **G7 (Auditoría visual 3D en vivo, rendimiento `win32-shm` y portable):** `CONFIRMED` — capturas 3D inspeccionadas (`evidencias/gds_parity/lab3d_live_ch1_ch2_on.png` y `lab3d_live_ch2_off.png`), **`59,80 FPS`** en el LCD vía `win32-shm`, `61,41 s` de resistencia multi-instrumento (`0` errores, `0` huérfanos) y **`PORTABLE_VERIFY_OK`** (`dist/Emulador-Electronica-portable/`, SHA-256 verificados en `docs/GDS1000B_FIRMWARE_VM_STATUS.md`).
- **Validación con fotos/unidad física real:** `PENDING` (sujeto a cotejo cuando se disponga de fotografías de pantalla o mediciones del equipo físico).
