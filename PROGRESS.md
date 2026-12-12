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

## Elementos Bloqueados o Pendientes Fuera de Alcance

- **Emulación del firmware oficial GDS-1000B en QEMU (`BLOCKED`):** ver `docs/GDS1000B_FIRMWARE_VM_STATUS.md` (`APP_STARTED_NOT_PANEL_VERIFIED`, sin FPGA PL ni `qemu-system-arm` en WSL).
- **Verificación física de etiqueta trasera Hantek (`PENDING` / `D4`):** serie confirmada `Hantek HDG3000B`; submodelo exacto queda como selector honesto (`15–100 MHz`) hasta contar con fotografía trasera.
