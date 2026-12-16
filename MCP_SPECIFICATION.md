# MCP_SPECIFICATION.md — Control 100 % MCP (Interno y Externo) + Suite TEC + Motores Avanzados v4 + Agente IA

El Emulador de Electrónica TEC (Suite de Laboratorio de 9 Áreas y Plan Oficial 809) es **100 % inspeccionable, operable y configurable vía MCP JSON-RPC 2.0**, tanto **externamente** (por cualquier agente IA externo conectado por `stdio` o HTTP loopback) como **internamente** (por el agente IA embebido dentro de `build/lab_3d.exe`).

## 1. Arquitectura Dual de Conexión

1. **Servidor HTTP JSON-RPC 2.0 embebido en `build/lab_3d.exe` (`src/lab_3d/LiveControlServer.*`):**
   - Escucha en loopback **`http://127.0.0.1:18421/mcp`** (y `/rpc`, `/health`; puerto configurable vía `--control-port <puerto>` o desactivable con `--no-control-server`), con protección CSRF (`Origin`/`Host` `403`) y token de sesión (`401`).
   - Publica descriptor de autodescubrimiento en `%LOCALAPPDATA%\TEC_Lab_Emulator\live_instance.json`.
   - `tools/list` devuelve exactamente **`130` herramientas nativas** en `build/lab_3d.exe` (`/health` -> `tools_count: 130`). Cubren la escena 3D, cámara, UI, motor eléctrico `MNA`/`ngspice-47`, instrumentos, paridad GDS-1202B, Arduino Uno AVR (incluyendo SPI/EEPROM/PCINT/INT0-1/5 esclavos I2C), KiCad 10, currículo de 9 áreas, AC/Bode, Control/SLX/MATLAB, DSP/EM/Smith, Digital/Verilog/RISC-V/ARM Cortex-M/Jerarquía de Memoria, PV/ADS1115/GGB/STL, interoperabilidad universal v3 (`tec.universal-project/3.0`), catálogo maestro versionado Plan 809 v4 + motores avanzados (EM 3D Yee FDTD/Laplace 3D, PLC IEC 61131-3 ST+LD, VLSI TCAD + GDSII v6.0 DRC/LVS, RF PLL/DDS/AD633, CAD B-Rep STEP AP214/STL) y subsistema IA.
2. **Puente MCP `stdio` para clientes externos (`tools/lab_mcp_server.py`):**
   - Detecta automáticamente la instancia viva de `lab_3d.exe` vía `LAB_LIVE_URL` o `live_instance.json` (con bypass explícito de proxy para `127.0.0.1`).
   - **Inventario exacto verificado por `tools/list` (`2026-12-15`):**
     - `lab_3d.exe` HTTP `/mcp` directo: **`130`** herramientas nativas únicas.
     - `tools/lab_mcp_server.py` `stdio` conectado a `lab_3d.exe`: **`143`** herramientas únicas (`130` nativas de `lab_3d.exe` + `3` de gestión del puente `live_status`/`connect_live_gui`/`launch_live_gui` + `10` adaptadores externos `external_*`).
     - `tools/lab_mcp_server.py --headless` (sin GUI): **`87`** herramientas únicas (`76` CLI/motores v4 + `live_status` + `10` adaptadores `external_*`; `89` si se arranca sin `--headless` y sin instancia viva). Vuelva a consultar `tools/list` al cambiar de conexión.
3. **Agente IA Interno (`src/lab_3d/AiAgentManager.*` + panel Apple HIG `"IA & MCP"`):**
   - Invoca el mismo catálogo unificado de herramientas MCP dentro del proceso con bucle multi-turno (`tool_calls`) compatible con OpenAI-compatible, Anthropic Messages, Google Gemini, Azure OpenAI y Ollama local.

## 2. Catálogo de herramientas MCP por ruta de acceso

- **Puente (`tools/lab_mcp_server.py`)**: `live_status`, `connect_live_gui`, `launch_live_gui`.
- **Inspección y Metrología**: `lab_state`, `list_instruments`, `measure`, `read_screen`, `audit_precision`, `capture_3d_viewport`, `get_control_viewport_pos`.
- **Cámara 3D, UI y Controles Físicos 3D (`58/58`)**: `list_3d_controls`, `activate_3d_control`, `set_camera_view`, `set_camera_orbit`, `set_ui_config` (incluyendo `dark_theme`/`dark`, `analysis_panel_open`, `labs_tab`, `analysis_tab` `0..3`, `digital_tab`).
- **Protoboard Libre, Componentes, Cables y Undo/Redo**: `set_preset` (`0..14`), `clear_breadboard`, `place_component`, `remove_component`, `disconnect_pin`, `connect_wire`, `remove_wire`, `undo`, `redo`, `save_project`, `load_project`, `repair_all_faults`.
  - Banco vivo: `lab_state.ui.dmm_probes_detached` significa que no queda ninguna punta conectada; `lab_state.ui.can_replace_fuse` exige además el fusible virtual de mA abierto. `repair_all_faults` conserva `repaired_count` y distingue `dmm_fuse_replaced` de `dmm_fuse_blocked`; un bloqueo del GDM no impide reparar fallos independientes de la protoboard.
- **Motor Eléctrico y Exportaciones**: `set_solver_backend` (`mna` | `ngspice` | `crosscheck`), `export_spice_netlist` (`.cir`), `export_scope_csv`, `export_scope_png`, `export_kicad_schematic`, `export_schematic_svg`, `export_bom_csv`.
- **Instrumentos y GDS-1202B SCPI / Firmware Bridge**: `press_button`, `turn_knob`, `set_probe`, `set_scope_endpoints`, `set_scope_math`, `set_ground_isolator`, `set_dmm_mode`, `set_dmm_endpoints`, `set_gen`, `set_psu`, `gds_scpi`, `gds_menu_state`, `gds_firmware_start`, `gds_firmware_stop`, `gds_firmware_status`, `gds_firmware_scpi`, `gds_parity_run`.
- **EL-2110, LM3914 y Arduino Uno**: `list_tec_labs`, `load_tec_lab`, `evaluate_tec_lab`, `lm3914_evaluate`, `arduino_load_sketch`, `arduino_step`, `arduino_set_sensor`, `arduino_state`.
- **Suite TEC 9 Áreas (18 herramientas — Fases 0–6)**:
  - Currículo, índice solo lectura e importación: `tec_list_areas`, `tec_list_practices`, `tec_load_practice`, `tec_query_resources`, `tec_software_compat`, `tec_import_file`.
  - Análisis AC/Bode y Fotovoltaica: `run_ac_bode_sweep`, `pv_sweep_curve`.
  - Control, Simulink y MATLAB: `control_analyze`, `control_simulate_slx` (recupera literales embebidos de `ModelWorkspace` en `9/9` `.slx` y acepta overrides en arreglos JSON o sintaxis MATLAB; reporta `blocked: true` solo si faltan variables externas), `matlab_run_script` (incluye matrices 2D, álgebra lineal, espacio de estados, `for`/`if` y respaldo simbólico nativo).
  - Señales, DSP y Electromagnetismo: `dsp_analyze_signals`, `em_analyze_line_smith`.
  - Digital, Verilog/VCD y RISC-V: `verilog_simulate` (con `parameter`/`localparam`), `riscv_load_and_run` (RV32IMF+Zicsr+Sv32+BHT+L1).
  - Comunidad, Geometría y Mecánica: `ads1115_ppg_simulate`, `ggb_inspect`, `stl_inspect`.
- **Interoperabilidad Universal v3 (`5` herramientas — `tec.universal-project/3.0`)**:
  - `v3_import_project_ir`, `v3_audit_interoperability_matrix`, `v3_edit_project_ir`, `v3_export_interoperable`, `v3_touchstone_analyze`.
- **Plan 809 y motores multidominio v4**: 6 herramientas base, 7 avanzadas de contrato compartido y rutas ampliadas incluyendo sensores, robótica 6-GDL, pantallas, instrumentos virtuales (`galvanometer` MNA Wheatstone, `aneng_sz08`, `aneng_sz02`, `wattmeter`, `freq_counter`, `ni_elvis`), Monte Carlo de tolerancias, escala pasiva, subsistemas multidisciplinarios (`materials_advanced`, `sensor_environment`, `workbench_tools`, `bom_parametric`), **CPU multiarquitectura (`v4_mcu_multiarch_run`)** y **VHDL/FPGA/ICs BOM (`v4_vhdl_fpga_run`)** (total verificado por `tools/list`: **`130`** en `lab_3d.exe /mcp`, **`143`** en `lab_mcp_server.py` conectado a `lab_3d.exe`, **`87`** en `--headless`). La sección 2.2 detalla los 13 contratos núcleo compartidos y las dos rutas multiarquitectura/FPGA añadidas.
- **Proveedores IA, Bóveda Cifrada y Rotador de API Keys**:
  - `ai_list_providers` (17 proveedores), `ai_configure_provider`, `ai_add_api_key`, `ai_remove_api_key`, `ai_key_ring_status`, `ai_reset_key_cooldowns`, `ai_run_agent_prompt`.

### 2.1. `place_component`: edición y trazabilidad de pasivos

Ejemplos de argumentos para dos llamadas independientes:

```json
{"id":"RP","kind":"R","a":"H:4:6","b":"H:4:18","nominal":47,"subtype":"POWER_AXIAL","rated_power_w":5}
```

```json
{"id":"CF","kind":"C","a":"H:14:31","b":"H:14:34","nominal":2.2e-7,"esr":0.05,"subtype":"FILM"}
```

- **Omitir y borrar no son equivalentes.** Al editar el mismo `id` y `kind`, omitir `subtype` o `rated_power_w` conserva ese valor. `subtype: ""` lo borra sin reiniciar la potencia. Al crear o cambiar de tipo, los valores omitidos son `""` y 0,25 W. La potencia debe ser numérica, de 0,001 a 1000 W inclusive; `0` y `null` no son omisiones. El subtipo no selecciona por sí solo una malla ni altera el modelo eléctrico R/C.
- **Comprobación por ruta:** `tests/test_mcp_server.py` cubre las ediciones sin GUI. `tests/test_mcp_live_bridge.py` comprueba en Qt la conservación, el borrado explícito, los dos límites y el cambio de tipo. Una edición rechazada no debe invalidar `redo` ni alterar el montaje.
- **Trazabilidad**: buscar por `id` en `lab_state.state.comps`; `rated_power_w` es la potencia nominal, no la disipada (`lab_state.output.diagnostics[].power_w`). Conservar el JSON de `save_project`: `load_project` recupera ambos campos. En los ejemplos, SPICE y el esquema KiCad conservan 47 Ω y 220 nF, no el subtipo ni los 5 W. El CSV de osciloscopio exporta trazas, no fichas de componentes.

### 2.2. Contratos del catálogo y los motores v4

Las 13 herramientas se invocan con `tools/call`. Las dos rutas validan los parámetros declarados por `tools/list`: use un objeto JSON, incluya los campos obligatorios y respete nombres, tipos y enumeraciones; un valor inválido no activa un valor predeterminado. Antes de interpretar `result.content[0].text`, compruebe `result.isError`: el texto normalmente contiene JSON, pero un argumento inválido también puede producir texto de error. Un resultado de simulación no implica que haya cambiado el montaje abierto. El nivel de detalle depende de cada modelo.

| Herramienta | Argumentos de `params.arguments` | Resultado y alcance |
| --- | --- | --- |
| `v4_catalog_query` | `query`, `lab_id`, `course_code`, `status` | Sin filtros, `{}` o `{"query":""}` devuelve el resumen con `entryCount` y `fileSha256`. `{"query":"*"}` devuelve `entries` y `matchCount`. Si se filtra por curso y laboratorio, el par debe figurar en ambos índices del Plan 809; compartir una ficha no basta. |
| `v4_synthesize_passive` | `value` en Ω, F o H según `kind` (`R`, `C`, `L`); `e_series`, `tol_pct`, `rated_power_w`, `applied_voltage_v` | Valor comercial `snappedValue`, tolerancia y parásitos. El cálculo de disipación y apertura por sobrecarga corresponde a `R`. No coloca el componente en la placa. |
| `v4_plan809_traceability` | `{}` | Documento `tec.plan809-traceability/4.0` con `courses` y `laboratories`. Comprobar `schema`; el documento no requiere un campo `ok`. |
| `v4_em2d_solve` | `mode`, `p1`, `p2`, `rho_c_m3` | `parallel_plate` y `coax`: tensión (10 V por defecto) y permitividad relativa (4,4; mínimo 1). Solo en `parallel_plate` se admite `rho_c_m3`: densidad volumétrica uniforme con signo en C/m³. Omitirla o usar 0 conserva Laplace; un valor distinto de cero resuelve Poisson. `wire`, `loop`, `helmholtz`: corriente con signo (2 A por defecto; 0 apaga el campo) y distancia o radio positivo en m (0,1 por defecto). |
| `v4_electromechanical_sim` | `kind`, `v_in`, `param` y, según el caso, `locked_rotor` o `r_load` | `dc_motor`: `param` es el par de carga (N·m); informa velocidad y disparo térmico. En `buck`, `boost` y `buck_boost`, es el ciclo de trabajo y `r_load` se expresa en Ω. |
| `v4_fault_and_repair_tool` | `fault_id` y, opcionalmente, `repair_actions`; o bien `expand_ic` | Ensayo aislado de avería y reparación simulada, o expansión didáctica de un integrado. Véanse los casos de la sección 2.3. |
| `v4_em3d_solve` | `mode`, `er` | Cavidad PEC TE101 (`fdtd`), guía TE10 (`waveguide`, `waveguide_cutoff`), frontera absorbente (`pml`), elementos finitos (`fem_parallel_plate`, `fem_coax`) o electrostática (`parallel_plate_3d`, `sphere`). `er` es la permitividad relativa; valores menores que 1 se rechazan. En PML, el paso temporal escala con √εr a Courant constante. FEM usa 625 tetraedros en placas y 2160 en coaxial en ambos servidores. |
| `v4_plc_run` | `program_or_scenario`, `num_scans`, `cycle_time_ms` | Texto estructurado (ST) o uno de los escenarios `motor_starter`, `tank_level`, `conveyor_counter`, `ladder_blocks` (LD). Devuelve `scansExecuted`, `totalTimeMs` y `finalVars`. No importa un proyecto PLC arbitrario. |
| `v4_vlsi_tcad_gdsii` | `mode`: `tcad_wet` o `tcad_dry` con `ox_temp_c`, `ox_time_min`, `wavelength_nm`, `na`; o `gdsii` con `cell_name` | TCAD paramétrico de proceso. En GDSII se genera y relee una celda inversora de referencia: `drcClean`, `lvsMatched` y `gdsBytes` (tamaño, no archivo). `cell_name` nombra la celda, no importa un diseño externo. |
| `v4_rf_ic_sim` | `kind`, `p1`, `p2` | `pll` (CD4046): frecuencias de referencia, Hz. `dds` (AD9833): frecuencia objetivo y reloj, Hz. `ad633_am`, `ad633_dsb_sc`, `ad633_doubler`, `ad633_dc`: entrada Y1 (V) e índice de modulación según modo. Se preservan el signo de Y1 y el índice cero. En PLL y DDS se rechazan frecuencias nulas o negativas; solo omitir los parámetros activa los valores predeterminados. Un modo desconocido no se sustituye por AM. |
| `v4_cad_parametric_step` | `mode` (`enclosure` o `heatsink`), `material`, `width_mm`, `depth_mm`, `height_mm`, `fin_count`, `power_w` | B-Rep paramétrico: `stepCheck`, `stlCheck`, tamaños en bytes y `stepPreview` de hasta 512 bytes; para el disipador, `rThetaSaCW` y `heatsinkTempC`. Los archivos completos se escriben desde la CLI con `--v4-cad`, `--cad-step-out` y `--cad-stl-out`, no desde esta llamada. |
| `arm_cortex_m_run` | `n_max` (entero, acotado a 1–200) | Demostración Thumb: suma de 1 a `n_max` en `r0` y salida UART. Esta llamada no carga firmware. |
| `memory_hierarchy_sim` | `pattern`: `sequential` o `strided` | Trazas predefinidas de cachés L1/L2 y SDRAM: accesos, aciertos y tiempo medio de acceso. No son medidas del equipo anfitrión. |
| `v4_mcu_multiarch_run` | `arch`, `param` (entero opcional, por defecto `10`) | Ejecuta núcleos ISA reales C++23 (`pic16f84a`, `pic16f877a`, `msp430g2553`, `8051`, `6502`, perfiles `stm32*`/`cortex_m*`/`esp32*`/`rp2040`/`arduino_*`/`atmega*`/`attiny85`), filtro FIR DSP `dsp_q15`, almacenamiento por bloques (`storage_nvme`/`sata`/`usb`) y jerarquía `mem_l1l2l3_vm`/`branch_pred` (L1/L2/L3 + TLB + Sv32 + BHT/gshare). Rechaza arquitecturas desconocidas con `isError: true`. |
| `v4_vhdl_fpga_run` | `mode`, `p1`, `p2`, `payload` | Simulador IEEE 1076/1164 `vhdl_eval` (4 estados `'0','1','X','Z'`, asignaciones concurrentes y `process(clk)`), tarjetas/familias FPGA/CPLD (`nexys4ddr` XC7A100T con validación de pines XDC y STA, `artix7`, `spartan7`, `zynq7020`, `cyclone_iv`, `max10`, `arria10`, `ice40_hx8k`, `ecp5_85f`, `cpld_*`) e integrados concretos del BOM TEC (`74ls384n` multiplicador Booth 8×1 con `isBoothMultiplierNotDff=1`, `cd40192b`, `74ls194a`, `2181as`). Sin síntesis ni bitstreams propietarios. |

**Comprobación de las placas.** En `Análisis → Avanzado → EM 2D → Placas paralelas`, ingrese la carga y pulse **Ejecutar**. Con 2 V y εr = 2, se obtiene un máximo de 2 V/m a carga cero y de 6 V/m para cualquiera de los signos de 1,416670050048 × 10⁻¹⁰ C/m³. La capacitancia diferencial permanece igual. Equivalente por `v4_em2d_solve`: `{"mode":"parallel_plate","p1":2,"p2":2,"rho_c_m3":-1.416670050048e-10}`.

En una búsqueda, `verifiedLayers` y `totalLayers` son **recuentos**, no una certificación por variante. `limitations` resume la evidencia de la ficha. Para leer `implementationStatus`, las 13 banderas de `layers` y el detalle de cada limitación (causa, impacto y mitigación), consultar `data/catalog/master_catalog_v4.json`. Por ejemplo, el modelo eléctrico de una resistencia de potencia no garantiza que el cuerpo visible sea una carcasa cerámica de 10 W.

### 2.3. Qué se repara en `v4_fault_and_repair_tool`

Cada llamada con `fault_id` ejecuta un circuito de prueba didáctico independiente (`scope: "isolated_fixture"`). Compara tensión y corriente en estado nominal, con avería y después de la secuencia indicada. No repara equipo físico, no sustituye componentes de la protoboard activa ni conserva pasos entre llamadas. `measurement` identifica la magnitud y `peakTempC: null` indica que ese ensayo no modeló temperatura.

Tres formas de llamar al ensayo `fault_cold_solder`:

| Argumentos | Comportamiento esperado |
| --- | --- |
| `{"fault_id":"fault_cold_solder"}` | Al omitir `repair_actions`, el ensayo ejecuta automáticamente la secuencia de `requiredActions`. |
| `{"fault_id":"fault_cold_solder","repair_actions":[]}` | Sin intervención: `appliedActions` vacío, `repairRestoredNominal: false` e `isError: true`. La avería sigue presente en el ensayo. |
| `{"fault_id":"fault_cold_solder","repair_actions":["apply_flux","solder_joint"]}` | Secuencia explícita completa. Comprobar `faultDetectedElectrically`, `appliedActions` y `repairRestoredNominal`, no solo el envío de la petición. |

Las acciones son identificadores de `data/catalog/fault_taxonomy_v4.json`, no los nombres de las herramientas. Una secuencia incompleta, desordenada o con pasos sobrantes no restaura el estado nominal. `appliedActions` recoge el prefijo correcto. Para las 14 averías, `tests/master_catalog_multidomain_v4_tests.cpp` contrasta la secuencia válida con los casos sin intervención y con una acción errónea.

La alternativa `{"expand_ic":"LM741"}` devuelve `tec.ic-expansion/4.0` con `transistorCount`, `spiceNetlist`, `spiceComplete` y `dcConverged`. No combinar `expand_ic` con `repair_actions`. Las seis referencias (`CMOS_INV`, `TTL_7400`, `LM741`, `TL081`, `NE555`, `LM3914`) son modelos de circuito; la convergencia en continua no acredita una réplica del silicio ni paridad en todos los regímenes.

**Prueba de contrato:** `check_v4_routes` en `tests/test_mcp_server.py` comprueba los esquemas y llama a las 13 rutas sin GUI. `tests/test_mcp_live_bridge.py` reutiliza las mismas comprobaciones contra Qt. Los objetivos CTest son `mcp_server_tests` y `mcp_live_bridge_tests`, respectivamente.

## 3. Seguridad Metrológica y de Credenciales

- Ninguna herramienta puede falsificar lecturas eléctricas: todos los voltajes, corrientes y trazas salen siempre del motor C++ (`MNA+BE` / `ngspice-47`).
- Las API keys **jamás** se escriben en texto plano en `ai_providers.json`, logs, stdout ni Git; residen exclusivamente en Windows Credential Manager / DPAPI (`src/ai/secret_vault.*`) y se limpian de memoria con `SecureZeroMemory`.
- `list_instruments` reporta explícitamente `GW Instek GPE-2323` (`0–32 V / 3 A`) y `Hantek HDG3000B series (exact variant unconfirmed)`.

### Parámetros de EM sin interfaz y C2D vivo

- `em_analyze_line_smith` sin interfaz acepta `mode: line` con `z0`, `r_load`, `x_load` (Ω), `length_m`, `freq_hz`, `vf`, `alpha_np_m` y `solve_stub` booleano. `mode: plane_wave` acepta `freq_hz`, `er1`, `er2`, `sigma2` (S/m) e `incidence_deg`. Si se omiten campos, rigen los valores predeterminados del esquema; un cero explícito no se reemplaza. La validación estricta señalada corresponde al servidor sin interfaz; el puente vivo es separado.
- En el MCP vivo, `control_analyze` distingue G(s) y G(z). En `c2d_zoh` y `c2d_tustin`, `ts` es el período de la G(z) resultante, no de la entrada continua. Un período negativo es error. `step` puede usar `ts` de una G(z) ya discreta.
- Venus es un subconjunto seleccionable por CLI (`--riscv-ecall-abi venus`). No se atribuye esa selección a la herramienta MCP RISC-V en este corte.
