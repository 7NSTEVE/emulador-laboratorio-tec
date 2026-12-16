# Laboratorio 3D de Electrónica del TEC (EL-2110) — Fases 0–9 Completas (P0–P5)

Simulador didáctico en **C++23 + Qt 6.8.3 Quick 3D + `ngspice-47` DLL + KiCad 10 + Arduino Uno AVR + MCP JSON-RPC 2.0** para el laboratorio EL-2110 del TEC.

## Qué incluye esta versión (Cierre P0–P5 / Fases 3–9)

- **Escena 3D física calibrada (R8 preservada + pulido visual P5):**
  - Geometría 3D validada a `0.000 mm` de contacto sobre la mesa (`13` puntos de apoyo, `154,847` triángulos verificados), `1,764` orificios de protoboard doble validados a `1 µm`, `58` controles físicos 3D seleccionables, y parches visuales aplicados sobre el GLB calibrado (parachoques gris neutro en **GDM-8341** acorde a foto real y serigrafía UV limpia sin duplicados en el botón `POWER` del **GDS-1202B**).
  - Pantallas GPU nativas en tiempo real (`QPainter` -> `QQuick3DTextureData`) para **GW Instek GDS-1202B**, **GW Instek GDM-8341** (12 modos incluyendo `DBM`, `DCACV`, `HOLD`, `REL`, `MIN/MAX`), **GW Instek GPE-2323 (2× 32 V / 3 A)** y **Hantek HDG3000B serie (CH1 + CH2, variante seleccionable `15–100 MHz`, `D4`)**.
- **Motor eléctrico dual `MNA+BE` + `ngspice-47` DLL (`src/engine.*`, `src/lab_circuit.*`, `src/numerics/semiconductors.h`, `src/ngspice_backend.*`, `src/spice_netlist.*`):**
  - Componentes lineales y no lineales/activos en MNA Newton-Raphson con limitación logarítmica PN (`Vcrit`) y exportación/cotejo SPICE real: `R`, `C`, `L`, `D` (`1N4148`, `1N4004`), `ZENER` (`1N4733A`), `LED` / `LED_RGB`, `BJT_NPN` (`2N2222`), `BJT_PNP` (`2N3906`), `NMOS` (`2N7000`), `OPAMP` (`LM741`/`TL081`), `NE555`, `GATE`, `POT` (3 pines), `FUSE`, `SW`, `LDR`, `NTC`, `LM3914` y acoplamiento Thevenin de pines Arduino (`ARD:D0..A5`).
  - FFT Radix-2 Cooley-Tukey $O(N\log N)$ hasta `16,384` pts, histéresis Schmitt del 10 %, `riseTime`/`fallTime` 10–90 %, potencia activa promedio, modo `XY` + `Math (CH1-CH2 / CH1+CH2 / CH1*CH2)` + `4` modos de adquisición, y **daño eléctrico/térmico persistente enclavado** (`burned`, `led_burned`, `fuse_blown`, `reverse`, `overvoltage`) con reparación individual/global (`repairComponent` / `repairAllFaults`).
  - Cotejo verificado `< 1 %` frente a `ngspice-47`: RC fuente GPE (`0.4123 %`), RC generador Hantek `50 Ω` (`0.5478 %`), Lab 8 `10 kHz` (`0.0034 %`), Lab 10 rectificador de onda completa en régimen permanente (`7.033 V` vs `7.050 V`, `0.25 %`), Zener `1N4733A` (`5.2149 V` vs `5.2149 V`).
- **4 Subsistemas Nativos C++23 Integrados (`labengine` + UI Apple HIG Liquid Glass + MCP):**
  1. **IC LM3914 (`src/electronics/lm3914.*`):** modelo físico completo de datasheet (VREF `1.25 V`, red de 10 comparadores, modos BAR/DOT, disipación térmica, 3D DIP-18 + barra de 10 LEDs luminosos, `70/70` tests + 4 `.op` en `ngspice-47`).
  2. **Arduino Uno virtual ATmega328P (`src/mcu/arduino_uno.*`):** intérprete AVR + carga Intel `.hex` + UART0 + PWM + ADC 10 bits + LCD 16×2 + sensores (`HC-SR04`, `NTC`, `LDR`, potenciómetro, servo) + 5 sketches integrados (`blink_d13`, `pwm_fade_d9`, `adc_voltmeter_a0`, `ntc_temp_alarm`, `hcsr04_servo_radar`) + acoplamiento eléctrico opcional al MNA (`70/70` tests).
  3. **Esquemático 2D SVG y Exportación KiCad 10 (`src/schematics/kicad_exporter.*`):** vista 2D blueprint en vivo sincronizada con selección bidireccional 2D↔3D, exportación `.kicad_sch` / `.cir` / `.svg` / BOM `.csv` validada con **`kicad-cli.exe 10.0.3`** (`sch export svg` + `sch erc`: **5/5 esquemáticos, 0 errores ERC**, `190/190` tests).
  4. **Catálogo Oficial TEC EL-2110 (`src/electronics/tec_labs_catalog.*`):** las **14 prácticas oficiales** (Labs 1–10 incluyendo partes A/B + Proyecto 1 LM3914) con rúbrica de verificación en vivo (`80/80` tests).
- **Consola 2D Unificada (`src/main.cpp` -> `lab_gui.exe`, Decisión `D2`):** refactorizada por completo sobre el motor canónico `lab_circuit.h` + `tec_labs_catalog.h` + `kicad_exporter.h` (eliminando el solver divergente, colores invertidos y etiquetas provisionales).
- **Control 100 % MCP (Interno y Externo) + Rotador de API Keys estilo Servulus (`src/ai/`, `src/lab_3d/LiveControlServer.*`, `src/lab_3d/AiAgentManager.*`, `tools/lab_mcp_server.py`):**
  - Servidor loopback `127.0.0.1:18421/mcp` con protección CSRF (`Origin`/`Host` -> `403`) y token por sesión (`401`), con **123 herramientas HTTP nativas**. El puente MCP por `stdio` anuncia **126** en vivo (las 123 nativas más 3 de gestión) y **70** con `--headless`.
  - `17` proveedores de IA configurables en bóveda Windows Credential Manager / DPAPI, formatos multi-turno nativos para OpenAI, Anthropic (`tool_use`/`tool_result`), Gemini (`functionCall`/`functionResponse`) y Azure (`?api-version=...`), worker asíncrono no bloqueante con cancelación y rotador `KeyRing` (`failover` / `round_robin`).
## Usar el portable V4 en Windows

La entrega V4 está en `dist/Emulador-TEC-EL2110-v4/`. El destino predeterminado de `tools/package_release.py` es `dist/Emulador-TEC-EL2110-portable/`. Conserve la carpeta completa: incluye cinco ejecutables (`lab_3d.exe`, `lab_gui.exe`, `lab_cli.exe`, `divisor_cli.exe` y `tec_ms14_native.exe`), Qt 6, ngspice, la escena 3D, el catálogo, el puente MCP y `SHA256SUMS.txt`.

- **Sin Python:** abra `lab_3d.exe` para la mesa 3D o `lab_gui.exe` para la consola 2D. La CLI y el servidor MCP HTTP de la mesa 3D también son nativos.
- **MCP por stdio:** el intérprete de Python es externo y no se incluye. Se verificó con Python 3.11 y su biblioteca estándar. Desde la carpeta del portable, configure el cliente para ejecutar `python tools/lab_mcp_server.py` con la mesa abierta, o `python tools/lab_mcp_server.py --headless` para trabajar solo con `lab_cli.exe`.
- **Osciloscopio GDS-1202B:** por defecto usa el modelo simulado. Para el modo de firmware se necesita un servicio externo en ejecución. Conéctese con `lab_3d.exe --gds-firmware-live` o indique la dirección con `lab_3d.exe --gds-firmware-bridge host:puerto`. El portable no incluye ese servicio, QEMU ni la imagen del firmware.

## Compilar, probar y empaquetar

Verificado con **C++23**, CMake/Ninja, MSVC x64 (`19.44`) y Qt 6.8.3 (`Widgets`, `Quick`, `QuickControls2`, `Quick3D`, `Quick3DAssetUtils`, `Network`), Python 3.11, Node.js, `ngspice-47` y KiCad `10.0.3`.

```powershell
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DLAB_REQUIRE_QT=ON "-DCMAKE_PREFIX_PATH=D:/DevTools/Qt/6.8.3/msvc2022_64"
cmake --build build
ctest --test-dir build --output-on-failure
python tools/package_release.py --out dist/Emulador-TEC-EL2110-v4 --verify
```

En la PC de desarrollo, `build.bat` configura, compila y ejecuta `windeployqt` automáticamente.

```powershell
.\build\lab_3d.exe --preset 13 --camera GDS-1202B
.\build\lab_gui.exe --preset 10
```

## Evidencias visuales y video verificados

![Mesa completa 3D](evidencias/auditoria_final/01_mesa_completa.png)

![Lab 7B modo XY diodo](evidencias/auditoria_final/06_lab7b_xy_diode.png)

![Lab 10 rectificador onda completa](evidencias/auditoria_final/07_lab10_bridge_rectifier.png)

![Proyecto 1 LM3914 barra 10 LEDs](evidencias/auditoria_final/08_proyecto1_lm3914.png)

![Esquemático 2D sincronizado y KiCad 10](evidencias/auditoria_final/09_schematic_2d_kicad.png)

![Panel Arduino Uno virtual](evidencias/auditoria_final/10_arduino_uno_panel.png)

[Primer plano GDS-1202B](evidencias/auditoria_final/02_gds1202b_closeup.png) | [Primer plano GDM-8341](evidencias/auditoria_final/03_gdm8341_closeup.png) | [Primer plano GPE-2323](evidencias/auditoria_final/04_gpe2323_closeup.png) | [Primer plano Hantek](evidencias/auditoria_final/05_hantek_closeup.png) | [Consola 2D unificada lab_gui](evidencias/auditoria_final/11_lab_gui_2d_unified.png) | [Cotejo ngspice-47](evidencias/pruebas-electricas/rc_lab8_ngspice_crosscheck.png) | [Video interacción OS Win32 30 FPS](evidencias/interacciones/lab3d_external_interaction.mp4)

Este repositorio incluye código fuente, pruebas automatizadas, scripts de modelado, documentación técnica y evidencias verificadas; las fotografías pesadas del laboratorio (`references/fotos-originales-carátulas/`), perfiles locales de navegador, respaldos y credenciales quedan excluidos del índice Git mediante `.gitignore`.
