# Laboratorio 3D de Electrónica del TEC (EL-2110) — R8 + Hito 1.5 Unificado

Simulador didáctico independiente en **C++23 + Qt 6.8.3 Quick 3D + `ngspice-47` DLL + MCP JSON-RPC 2.0**. No es software oficial del TEC ni ejecuta firmware propietario de los instrumentos reales.

## Qué incluye esta revisión unificada

- **Base R8 preservada al 100 %:** estándar C++23 (`std::expected`), geometría 3D verificada (`58` controles físicos seleccionables, `1,764` orificios de protoboard doble validados a `1 µm`, `0.0 mm` de contacto sobre mesa), pantallas GPU nativas para **GW Instek GDS-1202B**, **GDM-8341**, **GPE-2323 (2× 32 V / 3 A)** y **Hantek HDG3000B serie (CH1 + CH2)**, fusible virtual mA, capacitor polarizado con falla enclavada, LED/LED RGB, sensor NTC y `119/119` pruebas UI.
- **Motor eléctrico dual `MNA+BE` + `ngspice-47` DLL (`src/ngspice_backend.*`, `src/spice_netlist.*`):**
  - Carga dinámica de `ngspice-47` oficial (con fallback a `ngspice-46` de KiCad y degradación segura a `MNA`), modo **Cotejo `< 1 %`** (RC GPE `0.412 %`, RC Hantek `50 Ω` `+5 % τ` `0.548 %`, Lab 8 `10 kHz` `0.0034 %`) y exportación de netlist SPICE estándar (`.cir`, verificada en `ngspice_con.exe -b`).
  - **15 presets (`0..14`):** `0..11` de R8 + `12` (Mesa vacía libre), `13` (RC Paso 5 V `1 kΩ / 100 µF`) y `14` (Lab 8 completo `10 kHz` + `Math` + aislamiento diferencial `ISO-TRAFO`).
- **Control 100 % MCP (Interno y Externo) + Rotador de API Keys estilo Servulus (`src/ai/`, `src/lab_3d/LiveControlServer.*`, `src/lab_3d/AiAgentManager.*`, `tools/lab_mcp_server.py`):**
  - Servidor loopback `127.0.0.1:18421/mcp` embebido en `lab_3d.exe` (`42` herramientas en vivo; **`45`** con el puente `stdio` `tools/lab_mcp_server.py` y `27` en modo headless `lab_cli.exe`).
  - Panel izquierdo colapsable **`"IA & MCP"`** con `17` proveedores configurables, bóveda cifrada Windows Credential Manager / DPAPI (cero secretos en texto plano) y rotador de llaves `KeyRing` (`failover` / `round_robin`, enfriamiento por `HTTP 401/402/403/429`).
- **Pruebas externas reales de sistema operativo Windows (`Win32 SendInput`) + video `.mp4` (`tests/test_lab3d_external_os_input.py`):** complementa las pruebas sintéticas de Qt interactuando desde fuera del proceso con ratón, rueda, arrastre y atajos `Ctrl+Z`/`Ctrl+Y`.

## Compilar y probar

Se verificó con C++23, CMake/Ninja, MSVC x64 (`19.44`) y Qt 6.8.3 (`Widgets`, `Quick`, `QuickControls2`, `Quick3D`, `Quick3DAssetUtils`, `Network`), más Python 3.11 y Node.js.

```powershell
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DLAB_REQUIRE_QT=ON "-DCMAKE_PREFIX_PATH=D:/DevTools/Qt/6.8.3/msvc2022_64"
cmake --build build
ctest --test-dir build --output-on-failure
```

En la PC de desarrollo, `build.bat` configura, compila y ejecuta `windeployqt` automáticamente. CMake copia los modelos y recursos 3D a `build/assets`.

```powershell
.\build\lab_3d.exe --preset 13 --camera GDS-1202B
```

## Evidencias visuales verificadas

![Panel IA & MCP y cotejo ngspice-47](evidencias/simulador/mcp_live_ai_panel.png)

![Cotejo eléctrico Analítico vs MNA vs ngspice-47](evidencias/pruebas-electricas/rc_lab8_ngspice_crosscheck.png)

![Mesa R8](evidencias/r8/mesa.png)

[Osciloscopio R8](evidencias/r8/gds.png) | [Multímetro R8](evidencias/r8/gdm.png) | [Fuente R8](evidencias/r8/gpe.png) | [Generador R8](evidencias/r8/hantek.png) | [Protoboard R8](evidencias/r8/placa.png) | [Video interacción externa Win32](evidencias/interacciones/lab3d_external_interaction.mp4)

Este repositorio público incluye el código fuente, las pruebas automatizadas, los scripts de modelado, la documentación técnica y los recursos verificados para ejecutar la escena. **No incluye firmware propietario, fotografías originales privadas del laboratorio, manuales PDF de terceros ni credenciales.**
