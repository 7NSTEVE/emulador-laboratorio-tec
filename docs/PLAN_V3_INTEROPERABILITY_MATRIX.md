# Plan v3 — Especificación Maestra de Interoperabilidad Universal (`L1–L9`)

_Actualizado: 2026-12-13 · Árbol único: `D:\Proyectos\Emulador Electrónica` · Esquema IR: `tec.universal-project/3.0` · Matriz: `tec.interoperability-matrix/3.0`._

---

## 1. Arquitectura de Representación Intermedia Universal (`tec.universal-project/3.0`)

En lugar de importadores aislados que descartan estructura, dependencias o recursos embebidos cuando un bloque aún no dispone de traducción directa al motor de simulación, el laboratorio implementa una **Representación Intermedia Universal sin pérdidas estructurales** en C++23 puro (`src/project/universal_project_ir.h`, `src/project/universal_project_ir.cpp`):

- **Detección por bytes mágicos antes que por extensión (`sniffFileMagic`):**
  - Clasifica contenedores y binarios por cabecera real (`PK\x03\x04` ZIP/OPC/OOXML/JAR/SLX/GGB/F3D/PDSPRJ, `7z\xBC\xAF\x27\x1C`, `\x7FELF` ELF32/ELF64, `#! ... vvp` scripts Icarus Verilog VVP como `suma_tb.exe`, `MZ` PE32/PE64, `%PDF-`, PNG, JPEG/JFIF, BMP, GIF, MP4/ISO BMFF, MP3/ID3, KiCad S-expression `(kicad_sch`, LTspice `Version 4`, Touchstone `# ... S`, SPICE netlist, Verilog, VCD, MATLAB, C/C++/Makefile/Arduino `.ino`/`.pde`).
- **Preservación de contenedores y miembros internos (`ArchiveEntryInfo`):**
  - Conserva ruta relativa, tamaño descomprimido, tamaño comprimido, método de compresión (incluyendo método `93` Zstandard en Fusion 360 `.f3d` y PKWARE DCL/DEFLATE), rol funcional y vista previa textual segura.
- **Grafo de dependencias y elementos editables (`ProjectDependency`, `EditableElement`):**
  - Registra relaciones OPC `.rels`, imports Python/C/C++, módulos Verilog, subcircuitos y elementos editables con dominio (`circuit`, `digital`, `control`, `math`, `rf`, `cad`), pines, valores numéricos y parámetros.
- **Preservación explícita de elementos no traducidos (`UnsupportedElement`):**
  - Todo bloque, directiva, script auxiliar o flujo binario que aún no tenga motor de simulación nativo permanece intacto en el IR y sobrevive serialización/deserialización JSON (`universalProjectToJson` / `universalProjectFromJson`).
- **Verificación de round-trip L8 (`verifyUniversalProjectRoundTrip`):**
  - Ejecuta `import -> edit (opcional) -> serialize JSON -> deserialize JSON -> comparar estructura, conteo de entradas, dependencias, elementos editables y elementos no soportados` reportando `losslessStructure` y `editPreserved`.

---

## 2. Escala de Compatibilidad Real (`L1–L9`)

| Nivel | Nombre | Criterio técnico verificable |
| :---: | --- | --- |
| **L1** | Reconocimiento | Identificación determinista de formato y versión por cabecera/bytes mágicos y SHA-256. |
| **L2** | Desempaquetado | Lectura e inventario completo de estructura y miembros internos de contenedores (ZIP/OPC/7z/Zstd/DDB). |
| **L3** | Importación | Reconstrucción estructurada de objetos, componentes, pines, redes, bloques o geometría en el IR/motor. |
| **L4** | Edición | Modificación programática/interactiva de elementos compatibles conservando integridad topológica y de datos. |
| **L5** | Simulación | Ejecución física, matemática, lógica o temporal en motores nativos (`MNA+BE`, `ngspice-47`, `DigitalCircuit`, `ATmega328P`, `RV32IM`, `control_engine`, `signals_engine`, `em_engine`, evaluador dinámico `.ggb`). |
| **L6** | Proyecto integral | Resolución de bibliotecas, dependencias entre módulos, relaciones jerárquicas y recursos auxiliares. |
| **L7** | Exportación | Escritura determinista en formatos interoperables (`.cir`, `.kicad_sch`, `.svg`, `.vcd`, `.s2p`/Touchstone, `.csv`, `.json` IR). |
| **L8** | Round-trip | Ciclo `importar -> editar -> exportar -> reimportar` con verificación cuantitativa de preservación sin pérdidas silenciosas. |
| **L9** | Paridad funcional | Contraste cuantitativo independiente frente a la herramienta de referencia en los casos cubiertos; nunca se declara L9 global cuando persisten brechas en proyectos complejos o dialectos no cubiertos. |

---

## 3. Auditoría Completa en Solo Lectura del Corpus Local (`1,758` archivos · `39` categorías)

Ejecutada mediante `build/lab_cli.exe --v3-audit-drive` y validada en `universal_interoperability_v3_tests` y `v3_roundtrip_and_parity_tests` sobre `Recursos Drive TEC\Tec San Carlos (copia parcial)` en modo estrictamente de solo lectura (sin modificar, ejecutar ni copiar archivos al índice Git ni al paquete portable):

- **Archivos escaneados:** `1,758` (`0` errores de acceso, `0` archivos sin clasificar).
- **Categorías por extensión:** `39` (`38` extensiones incluyendo `.ds_store` + `1` categoría `(sin_ext)` con `23` archivos: `11` `Makefile`, `10` `compile_command`, `1` `Emulator_RISC_V` ELF64 x86-64 PIE, `1` `code_complete`).
- **Contenedores inspeccionados internamente:** `23` archivos contenedor con **`1,098` miembros internos** indexados sin ejecución (`2` `.pdsprj`, `9` `.slx`, `2` `.f3d`, `4` `.ggb`, `1` `.jar`, `4` `.zip`, `1` `.7z`).

### Distribución exacta de las 39 categorías observadas en disco

| Categoría | Cantidad | Categoría | Cantidad | Categoría | Cantidad | Categoría | Cantidad |
| --- | ---: | --- | ---: | --- | ---: | --- | ---: |
| `.pdf` | 1,163 | `.c` | 19 | `.mp3` | 2 | `.json` | 1 |
| `.jpg` | 132 | `.asm` | 16 | `.pdsprj` | 2 | `.properties` | 1 |
| `.bmp` | 108 | `.md` | 11 | `.vcd` | 2 | `.sh` | 1 |
| `.mp4` | 42 | `.slx` | 9 | `.7z` | 1 | `.stl` | 1 |
| `.png` | 41 | `.cpp` | 6 | `.asv` | 1 | `.xlsx` | 1 |
| `.ms14` | 39 | `.v` | 5 | `.exe` | 1 | | |
| `.docx` | 34 | `.ggb` | 4 | `.gif` | 1 | | |
| `.pptx` | 25 | `.ino` | 4 | `.h` | 1 | | |
| `(sin_ext)` | 23 | `.zip` | 4 | `.jar` | 1 | | |
| `.m` | 23 | `.ds_store` | 3 | `.jfif` | 1 | | |
| `.txt` | 21 | `.jpeg` | 3 | | | | |
| | | `.pde` | 3 | | | | |
| | | `.f3d` | 2 | | | | |

### Hallazgos binarios y estructurales clave resueltos en Plan v3

1. **Proteus `.pdsprj` (`2/2` proyectos reales, `8` miembros internos `.dsn/.cdb/.xml/.dat`):**
   - `src/importers/pdsprj_importer.{h,cpp}` decodifica nativamente en C++23 el binario `ROOT.CDB` (perfil `CDB7_SINGLE_ROOT`, `813/830`) + `ROOT.DSN`, reconstruye instancias, cables y redes (`CONTADOR GRAY.pdsprj`: `23` partes, `53` instancias, `131` cables, `51` redes, `53/53` mapeadas, `0` sin soporte, `0` extremos inválidos, VCD real `2,459 B`; `Copia de Maquina de estados con minimos flipflops.pdsprj`: `30` partes, `50` instancias, `124` cables, `50` redes, `50/50` mapeadas, `0` sin soporte, VCD real `2,104 B`) y simula directamente el netlist decodificado en `DigitalCircuit` sin sustituirlo por gemelos fijos.
2. **Fusion 360 `.f3d` (`2/2` proyectos reales, `30` entradas ZIP/Zstd método `93` cada uno):**
   - `src/importers/f3d_importer.{h,cpp}` decodifica contenedores ZIP con método `93` (Zstandard) en solo lectura: extrae `Manifest.dat` (`FusionDocType`, versión `3-2-0-0`, `"Documento de Fusion"`), dimensiones de `Previews/small.png` (`256×256`), inventario de flujos B-Rep (`.smb`/`.smbh`, `2`), materiales (`.protein`, `1`), mallas OGS (`3`) y configuraciones (`.dsgcfg`/`.dsgcfgrule`, `2`), preservando las `30/30` entradas en round-trip JSON.
3. **GeoGebra dinámico `.ggb` (`4/4` proyectos reales, `20` miembros internos `.xml/.png/.js`):**
   - `src/importers/ggb_importer.{h,cpp}` preserva el archivo `geogebra_javascript.js` y sus callbacks (`ggbOnInit`) junto a las `5` entradas ZIP, y añade evaluador matemático recursivo dinámico (`evaluateGgbDocument`) con sobreescritura en vivo de deslizadores, curvas `f(x)`, derivadas numéricas `Derivative(fn)` y vectores 2D/3D (verificado en `P2.17.ggb`: deslizador `a=2.0` recalcula `B=(0, -4, 10)` y `g'(x)`).
4. **Simulink `.slx` (`9/9` proyectos reales, `185` miembros OPC `.xml/.rels/.json/.png`):**
   - `src/importers/slx_importer.{h,cpp}` preserva el paquete OPC completo (relaciones `.rels`, metadatos `.json`, dimensiones de miniatura `.png`, sistemas `simulink/systems/*.xml`) y mantiene simulación RK4 exacta con partición en eventos `Step` (`6/6` autocontenidos `<= 0.0507 %` vs `scipy.signal`; `3/3` con variables externas reportados explícitamente con entrada manual en UI/CLI/MCP).
5. **Proyecto biomédico `.7z` (`BPMYPRESIONSTEVENYFABRICIO.7z`, `17` archivos internos: `10 .py`, `6 .pyc`, `1 .save`):**
   - `inspect7zArchiveReadOnly()` extrae en solo lectura (sin ejecutar Python externo) el grafo de módulos, imports y arquitectura hardware completa: `MAX30102` (`I2C 0x57`), `ADS1115` (`I2C 0x48` / `a_mmhg`), `RPi.GPIO`, `paho.mqtt`, `pyairtable` y ambas interfaces `GTK3/Cairo` y `Pygame`.
6. **SPICE (`.cir/.sp/.spi/.net`), LTspice (`.asc`), KiCad 10 (`.kicad_sch`) y Touchstone RF (`.s1p/.s2p/.snp`):**
   - `src/importers/universal_format_importers.{h,cpp}` añade importadores/exportadores nativos C++23 con coordenadas KiCad en nanómetros (exactitud sub-rejilla verificada frente a `kicad-cli sch export netlist`), paridad DC/AC frente a `ngspice-47` (`9.000000 V` exacto), cálculo RF completo (`VSWR`, pérdida de retorno `RL`, pérdida de inserción `IL`, `Zin`) y round-trip `< 1e-5`.
7. **Binarios especiales y sketches Arduino `.pde` legados:**
   - `Emulator_RISC_V` clasificado por bytes mágicos como `ELF64 x86-64` (`ET_DYN`, sin ejecución); `suma_tb.exe` clasificado correctamente como script `Icarus Verilog VVP 12.0` (no binario Win32 PE); `rars1_6.jar` inspeccionado en solo lectura (`764` miembros internos + `META-INF/MANIFEST.MF`).
   - Sketch legado `HelloWorld.pde` (Arduino IDE 1.0, biblioteca `LiquidCrystal_I2C-master`) compilado desde copia temporal en solo lectura con `avr-gcc` (`9,533 B`) y ejecutado en el ATmega328P emulado con TWI `0x27` (`2.5 s`, cubriendo la doble espera `delay(1000)` de `lcd.init(); lcd.init();`): pantalla confirmada `'   Hello, world!'`, `backlight=True`, `unknownOpcodeCount=0`.

---

## 4. Matriz Maestra de Compatibilidad (`21` filas · `tec.interoperability-matrix/3.0`)

Los niveles **Verificado** provienen directamente de `build/lab_cli.exe --v3-matrix` (`src/project/interoperability_matrix.cpp`). Cada fila reporta con rigor el nivel real verificado de punta a punta sin inflar paridad L9 sobre formatos donde aún existen brechas pendientes.

| Prioridad | ID | Ecosistema | Extensiones | Drive obs. | Nivel verificado | Meta | Módulo principal | Pruebas verificadoras | Brecha técnica honesta |
| :---: | --- | --- | --- | ---: | :---: | :---: | --- | --- | --- |
| P0 | `multisim_ms14` | NI Multisim | `.ms14,.ms13,.ms12,.ms11,.ms10` | 39 | **L2** | L9 | `ms14_importer.cpp` + `universal_project_ir.cpp` | `importers_ms14_pdsprj_tests` + `universal_interoperability_v3_tests` + `tec_v3_interoperability` | 39 `.ms14` observados (`mapped=1754, unsupported=1068`); 38 topologías parciales y edición/SPICE solo en el subconjunto validado. |
| P0 | `proteus_pdsprj` | Proteus Design Suite | `.pdsprj,.dsn,.cdb` | 2 | **L2** | L9 | `pdsprj_importer.cpp` (`ROOT.CDB`+`ROOT.DSN`→`DigitalCircuit`) | `importers_ms14_pdsprj_tests` + `universal_interoperability_v3_tests` + `tec_v3_interoperability` | 2 `.pdsprj` decodificados en C++23 (`53/53` y `50/50` inst., VCD real), pero aún con modelos parciales respecto a todo el simulador Proteus completo. |
| P0 | `simulink_slx` | Simulink | `.slx,.mdl,.sldd` | 9 | **L2** | L9 | `slx_importer.cpp` (OPC completo + RK4 en eventos `Step`) | `control_slx_matlab_tests` + `control_scipy_crosscheck_tests` + `tec_v3_interoperability` | 9 `.slx` empaquetados (185 entradas) y 6 simulados `<=0.051 %` vs SciPy; 3 sin variables originales de workspace; SciPy contrasta subconjunto, no paridad Simulink completa. |
| P0 | `matlab_m` | MATLAB / GNU Octave | `.m,.asv,.mat,.mlx` | 24 | **L5** | L9 | `matlab_subset.cpp` + SymPy opt-in | `control_slx_matlab_tests` + `tec_v3_interoperability` | Pendiente soporte completo de toolboxes, `.mat` complejos y `.mlx` enriquecido. |
| P0 | `arduino_avr` | Arduino / AVR MCU | `.ino,.pde,.hex` | 7 | **L5** | L9 | `arduino_uno.cpp` + `compile_tec_sketches.py` | `arduino_uno_tests` + `arduino_real_hex_tests` + `v3_roundtrip_and_parity_tests` + `tec_v3_interoperability` | TWI `0x27`, Timer0/1 ISR exacto por ciclo, Servo, L298N, `HelloWorld.pde` y `3/4` `.ino` verificados; SPI, EEPROM y `PCINT` pendientes. |
| P0 | `verilog_vcd` | Verilog RTL / VCD | `.v,.sv,.vcd` | 7 | **L5** | L9 | `verilog_runner.cpp` + `vcd_parser.cpp` + Icarus `13.0` | `digital_verilog_riscv_tests` + `verilog_iverilog_crosscheck_tests` + `tec_v3_interoperability` | Cotejo nativo vs `iverilog 13.0` en fixtures didácticos; falta SystemVerilog avanzado y síntesis FPGA (`.xdc/.qsf/.bit`). |
| P0 | `riscv_asm` | RISC-V / Ensamblador | `.asm,.s` | 16 | **L5** | L9 | `riscv_cpu.cpp` (RV32IM + pipeline 5 etapas + `ecall` RARS) | `digital_verilog_riscv_tests` + `tec_v3_interoperability` | Pendiente paridad L9 en programas extensos (79 KB) con pseudo-directivas y syscalls gráficos de RARS. |
| P0 | `c_cpp_projects` | C / C++ / Makefiles | `.c,.cpp,.h,Makefile,compile_command` | 48 | **L3** | L8 | `universal_format_importers.cpp` + `universal_project_ir.cpp` | `universal_interoperability_v3_tests` | Extracción de dependencias/targets completa; pendiente compilación/ejecución aislada de proyectos gráficos SDL/C multiarchivo. |
| P1 | `spice_netlist` | SPICE / ngspice | `.cir,.sp,.spi,.net,.lib,.sub,.mod` | 0 | **L5** | L9 | `universal_format_importers.cpp` + `engine.cpp` + `ngspice_backend.cpp` | `universal_interoperability_v3_tests` + `v3_roundtrip_and_parity_tests` + `tec_v3_interoperability` | Round-trip + paridad `ngspice-47` en netlists DC/AC de referencia; no abarca todos los dialectos ni subcircuitos complejos. |
| P1 | `kicad_sch` | KiCad | `.kicad_sch,.kicad_pro,.kicad_pcb,.kicad_sym,.kicad_mod` | 0 | **L5** | L9 | `kicad_exporter.cpp` + `universal_format_importers.cpp` (`toKiPt` nm) | `kicad_exporter_tests` + `kicad_cli_verify` + `v3_roundtrip_and_parity_tests` + `tec_v3_interoperability` | `.kicad_sch` hoja única con ERC `0`, exactitud sub-rejilla nm y round-trip L8; falta jerarquía multipágina y `.kicad_pcb`. |
| P1 | `ltspice_asc` | LTspice | `.asc,.asy,.raw,.plt` | 0 | **L5** | L9 | `universal_format_importers.cpp` (`importLtspiceAsc`) | `universal_interoperability_v3_tests` + `v3_roundtrip_and_parity_tests` | Importación geométrica con uniones T + MNA + round-trip JSON; símbolos `.asy` personalizados y `.raw` binarios pendientes. |
| P1 | `fusion360_f3d` | Fusion 360 CAD | `.f3d,.f3z,.smb,.smbh,.protein,.dsgcfg` | 2 | **L2** | L6 | `f3d_importer.cpp` (ZIP/Zstd método `93`) | `universal_interoperability_v3_tests` | `30/30` entradas + `Manifest.dat` + `small.png` + inventario B-Rep/OGS/Protein; L3–L5 requieren kernel B-Rep paramétrico completo para `.smb/.smbh`. |
| P1 | `mesh_stl` | Modelos 3D STL | `.stl,.obj,.glb,.gltf,.3mf,.ply` | 1 | **L3** | L7 | `stl_inspector.cpp` + `tools/tec_v3/obj_stl.py` | `signals_em_community_tests` + `universal_interoperability_v3_tests` + `tec_v3_interoperability` | Inspección y estadísticas de mallas STL/OBJ verificadas; edición de mallas CAD y formatos STEP/IGES/FBX/3MF pendientes. |
| P1 | `geogebra_ggb` | GeoGebra Dinámico | `.ggb,.js` | 4 | **L5** | L9 | `ggb_importer.cpp` (evaluador dinámico + JS preservado) | `signals_em_community_tests` + `universal_interoperability_v3_tests` + `tec_v3_interoperability` | Deslizadores, `f(x)`, `Derivative` y vectores 3D evaluados + JS preservado; motor CAS completo y ejecución JS interactiva pendientes. |
| P1 | `python_biomedical_7z` | Python Multi-Archivo / 7-Zip | `.7z,.py,.pyc` | 1 | **L3** | L8 | `universal_format_importers.cpp` + `ads1115_bpm.cpp` | `dsp_scipy_crosscheck_tests` + `universal_interoperability_v3_tests` | Arquitectura completa `MAX30102`+`ADS1115`+`GPIO`+`MQTT`+`Airtable`+`GTK/Pygame` extraída en solo lectura sin ejecutar código externo. |
| P1 | `rf_touchstone` | Radiofrecuencia Touchstone | `.s1p,.s2p,.s3p,.s4p,.snp` | 0 | **L5** | L9 | `universal_format_importers.cpp` + `em_engine.cpp` | `universal_interoperability_v3_tests` + `v3_roundtrip_and_parity_tests` + `tec_v3_interoperability` | Métricas RF (`VSWR`, `RL`, `IL`, `Zin`) y round-trip `< 1e-5` verificados; interpolación >4 puertos y EM 2D/3D FEM pendientes. |
| P1 | `elf_vvp_binaries` | Binarios ELF / VVP / Ejecutables | `Emulator_RISC_V,.exe,code_complete` | 3 | **L2** | L3 | `universal_format_importers.cpp` (`sniffFileMagic`) | `universal_interoperability_v3_tests` | Inspección segura de cabeceras ELF64 / PE / Icarus VVP en solo lectura sin ejecución externa. |
| P2 | `academic_docs` | Documentos PDF / Office / Texto | `.pdf,.docx,.pptx,.xlsx,.txt,.md` | 1,255 | **L2** | L4 | `universal_format_importers.cpp` + `tools/tec_v3/{pdf,docx,xlsx}_reader.py` | `universal_interoperability_v3_tests` + `tec_v3_interoperability` | Inspección OOXML/PDF/texto en solo lectura; editor Office nativo fuera del alcance del motor eléctrico. |
| P2 | `multimedia` | Imágenes, Video y Audio | `.jpg,.jpeg,.jfif,.bmp,.png,.gif,.mp4,.mp3` | 330 | **L1** | L3 | `universal_format_importers.cpp` (cabeceras multimedia) | `universal_interoperability_v3_tests` | Detección por cabecera mágica; reproductor multimedia embebido no requerido para simulación eléctrica. |
| P2 | `archives_misc` | Contenedores ZIP / JAR / Config / Metadatos | `.zip,.jar,.json,.properties,.sh,.ds_store` | 11 | **L2** | L4 | `universal_format_importers.cpp` (ZIP/JAR manifest + inventario interno) | `universal_interoperability_v3_tests` | Preservación estructural completa incluyendo `.goodnotesmeta`, `.o`, `._*`, `.class`. |
| P2 | `pcb_eda_future` | Altium / EAGLE / OrCAD / Qucs-S / Gerber / FEM | `.PrjPCB,.SchDoc,.PcbDoc,.brd,.lbr,.opj,.gbr,.drl,.grc,.vhd,.vhdl,.step,.stp,.igs,.wfm,.tdms,.h5,.msh,.mph,.aedt` | 0 | **L1** | L6 | `interoperability_matrix.cpp` (registro maestro v3) | `universal_interoperability_v3_tests` | Registrados honestamente como pendientes de parsers específicos sin fabricar compatibilidad. |

---

## 5. Interfaces Operativas Plan v3 (CLI, LabBridge y MCP)

- **CLI determinista (`build/lab_cli.exe`):**
  - `--v3-inspect <archivo>` (IR universal `tec.universal-project/3.0`)
  - `--v3-roundtrip <archivo> [--v3-edit <ID=VAL>]` (verificación L8 sin pérdidas)
  - `--v3-matrix` (matriz maestra L1–L9 `tec.interoperability-matrix/3.0`)
  - `--v3-audit-drive [ruta]` (auditoría en solo lectura de las 39 categorías y contenedores anidados)
  - `--v3-touchstone <archivo.sNp>` (análisis RF `VSWR`/`RL`/`IL`/`Zin`)
  - `--v3-ggb-eval <archivo.ggb>` (evaluación dinámica de deslizadores, curvas `f(x)`, derivadas y puntos 2D/3D)
- **Servidor MCP vivo (`build/lab_3d.exe` -> `98` herramientas nativas; `tools/lab_mcp_server.py` -> `101` herramientas en vivo):**
  - `v3_inspect_project`, `v3_roundtrip_project`, `v3_interoperability_matrix`, `v3_ggb_evaluate`, `v3_touchstone_analyze`.
- **Puente Qt/3D (`LabBridge` + `TecDigitalExtension.qml`):**
  - Importación directa de `.pdsprj` decodificado en C++23 hacia el visor vectorial **Digital / MCU → HDL / VCD** preservando automáticamente las ondas decodificadas (ver captura visual `evidencias/expansion_tec/11_v3_proteus_decoded_vcd.png`).

---

## 6. Actualización Verificada de Interoperabilidad (`2026-12-16` · Cierre Oleadas 0–6)

- **NI Multisim `.ms14` y Proteus `.pdsprj`:** cobertura ampliada a `2 770 / 2 822` dispositivos mapeados (`98,16 %`) con los `52` dispositivos pendientes clasificados en `evidencias/interop/ms14_unsupported.json` (`incomplete_origin_draft`), escritores nativos C++23 ampliados a `17+` familias de dispositivos (`CP`, `SCHOTTKY`, `BJT_PNP`, `NMOS`, `PMOS`, `JFET`, `IGBT`, `TRIAC`, `SCR`, `NE555`, `GATE`, `LM3914`, `REGULATOR`, `TRAFO`, `BATTERY`, `SW`, `FUSE`) y verificados en round-trip interno (`ms14_pdsprj_writer_tests`, `importers_ms14_pdsprj_tests`, incl. `74LS193` y `netR`). Sigue `PENDING` la apertura externa directa dentro de NI Multisim y Labcenter Proteus comerciales y el netlist comercial de Proteus para certificar las 24 etiquetas abiertas.
- **STL y Fusion 360 `.f3d`:** reparación manifold verificada en `laptop-case.stl` (`34 -> 0` aristas no-manifold) y exportación de sólidos `.smb`/`.smbh` a ISO 10303-21 STEP AP214 expuesta en CLI (`--v3-f3d-export-step`) y `LabBridge` (`exportF3dToStep`/`exportF3dToMesh`, `stl_repair_tests` + `universal_interoperability_v3_tests` `124/124`). Sigue `PENDING` el historial paramétrico completo y escritor nativo `.f3d`.
- **KiCad 10 esquemático jerárquico y PCB multicapa:** importador jerárquico multi-instancia con guardia de ciclos y enlace de `(sheet (pin ...))` expuesto en `--v3-kicad-sch` / `importKicadSchProject`; exportación y preservación de trazado manual PCB en `2/4/6/8` capas (pares diferenciales, zonas de cobre, A*, RO4350B, netclasses, pinouts físicos `IGBT`/`TRIAC`/`JFET`), exportación Gerber RS-274X + taladro Excellon `.drl` desde `PcbEditor.qml` (`"Gerber/Drill"`) y validación en `kicad_exporter_tests`, `pcb_multilayer_impedance_tests` (`29/29`) y `kicad_cli_verify` (`5/5` esquemáticos ERC `0`, `9/9` PCBs DRC `0/0/0`).
- **MATLAB `.m/.mat/.mlx`, GeoGebra `.ggb`, FPGA ECP5 y RISC-V:** delegación `.mat` v7.3 HDF5 en `readMatV5Bytes()`, soporte `.mlx` y `load('file.mat')` (`control_slx_matlab_tests` `132/132`); llamadas a funciones definidas por usuario en `.ggb`; round-trip binario Lattice ECP5 `ecpunpack -> ecppack` con SHA-256 exacto (`fpga_synth_pnr_tests` `9/9`); syscalls RARS `3/5/6/7/8/9/12` y Venus `9/34/35/36` (`digital_verilog_riscv_tests` `1007/1007`, `lab_cli_tests`).
- **4/4 adaptadores externos nativos Windows x64:** `simavr`, `sigrok`, `Verilator` (+ VCD) y `OpenModelica` verificados 100 % nativos en Windows x64 (`native_external_adapters_tests` `12/12 OK`, cero WSL2 por defecto).
- **Simulink `.slx`:** `9/9` `.slx` del corpus leídos nativamente desde `ModelWorkspace` (`<= 1,46×10⁻⁸` vs SciPy) y `23/23` `.m` ejecutables; modelos externos con callbacks dinámicos siguen bloqueados deliberadamente.
