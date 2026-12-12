# PROGRESS.md — Estado real del Emulador de Laboratorio TEC EL-2110

_Actualizado: 2026-12-12 (Hito 1 + Hito 1.5 completados y verificados: Fases 0, 1, 2, correcciones C1–C7, control 100 % MCP interno/externo, rotador de API keys estilo Servulus e investigación WSL del firmware oficial GDS-1000B)._

## Resumen de Arquitectura e Implementación Verificada

- **Aplicación 3D Interactiva en Tiempo Real (`build/lab_3d.exe`, C++17 + Qt 6.8.3 Quick 3D + Qt6::Network)**:
  - **Escena Modular y Empaquetada (`H03`, `H04`, `H09`)**: `ManifestLoader` valida estrictamente `scene_manifest.json` v2, chasis (`lab_scene.glb`), HDR IBL (`lab_ibl.hdr`), `4` anclas de pantalla (`screen_anchors.json`), terminales 3D y **`58` archivos individuales `.glb`** (`controls/*.glb`), empaquetados junto al binario en `build/assets/` por CMake `POST_BUILD`. Argumentos CLI Windows leídos en UTF-16 nativo (`QCoreApplication::arguments()`), captura `--shot` determinista y cero advertencias QML en consola.
  - **Montaje Libre desde Mesa Vacía (Fase 1)**:
    - Presets `0..7` incluyendo **Preset 5 (`Mesa vacía`)**, **Preset 6 (`RC Paso 5V: 1kΩ / 100µF, τ = 0.1 s`)** y **Preset 7 (`TEC Lab 8: Rm = 1kΩ, C = 10nF @ 10kHz + Math CH1-CH2`)**.
    - Colocación libre de `R`, `C`, `L`, `D` con valor SI paramétrico personalizado, selector visual de color de cable (5 colores sin impacto eléctrico), cableado directo desde terminales de instrumentos (`GEN+`, `GEN-`, `PSU1+`, `PSU1-`, `CH1/GND1`, `CH2/GND2`, `DMM+/DMM-`), herramienta `Soltar pin` (desconexión/reconexión individual de patillas A/B con indicador 3D ámbar), borrado de cables/componentes en 3D y pila **Undo/Redo de 64 pasos** (`Ctrl+Z` / `Ctrl+Y`).
  - **Motor Eléctrico Dual `MNA+BE` + `ngspice-47` DLL (Fase 2 + Correcciones C1, C5, C6, C7)**:
    - Backend nativo C++ (`src/engine.cpp`) y backend SPICE oficial en proceso (`src/ngspice_backend.cpp`, `src/spice_netlist.cpp`) mediante carga dinámica de **`ngspice-47`** (`D:\DevTools\ngspice\dll\Spice64_dll\dll-vs\ngspice.dll`, con fallback a `ngspice-46` de KiCad y degradación limpia a `MNA` si la DLL falta).
    - Modo **Cotejo `< 1 %`** en UI 3D, CLI (`--solver crosscheck`) y MCP (`set_solver_backend`):
      - Caso A — RC Paso 5 V con fuente baja Z (`GPE-2323`, `Rs = 0.05 Ω`, `τ = 0.100 s`): discrepancia MNA vs `ngspice-47` = **`0.4123 %`**.
      - Caso B — RC con generador real `Hantek HDG3000B` (`Rg = 50 Ω`, `τ_real = 0.10501 s`, `+5.0 %` vs ideal): error vs analítico real = **`0.07 %`**, desplazamiento `-98.1 mV` frente a `τ = 0.100 s`, discrepancia MNA vs `ngspice-47` = **`0.5478 %`**.
      - TEC Lab 8 (`1 kΩ / 10 nF @ 10 kHz` + `Math CH1-CH2`): discrepancia MNA vs `ngspice-47` = **`0.0060 %`**.
    - Exportación directa de netlist SPICE estándar (`.cir` con `.print tran`) verificada en ejecución batch con `ngspice_con.exe -b` (`exit = 0`); etiquetada explícitamente como netlist SPICE estándar (esquemático KiCad reservado para Fase 6).
  - **Control 100 % MCP Interno y Externo + Proveedores IA + Rotador de API Keys estilo Servulus (`src/ai/`, `src/lab_3d/LiveControlServer.*`, `src/lab_3d/AiAgentManager.*`, `tools/lab_mcp_server.py`)**:
    - Servidor HTTP JSON-RPC 2.0 loopback embebido en `lab_3d.exe` (`127.0.0.1:18421/mcp`, `/rpc`, `/health`, descriptor automático `%LOCALAPPDATA%\TEC_Lab_Emulator\live_instance.json`) que expone **`42` herramientas en vivo** (más `3` herramientas de puente en `tools/lab_mcp_server.py` → **`45` herramientas** en modo conectado y **`27`** en fallback headless) controlando 100 % de la app: cámara 3D, UI/tema/paneles, los `58` controles físicos 3D, protoboard libre, componentes/pines/cables, Undo/Redo, motor eléctrico, instrumentos, exportaciones `.cir`/`.csv`/`.png`, captura del viewport 3D, configuración de proveedores IA, anillo de llaves y ejecución del agente interno.
    - Bóveda cifrada Windows (`src/ai/secret_vault.*`) adaptada de Servulus (`Windows Credential Manager` con verificación de lectura + fallback `DPAPI` por usuario en `%LOCALAPPDATA%\TEC_Lab_Emulator\protected-keys\` + limpieza `SecureZeroMemory`; cero secretos en texto plano en `ai_providers.json`, logs o Git).
    - Catálogo de **`17` proveedores de IA** (`src/ai/provider_presets.*`: Google Gemini, OpenAI, Anthropic, OpenRouter, NVIDIA NIM, Groq, DeepSeek, xAI Grok, Mistral, Together, Moonshot, GLM, Z.AI, Azure OpenAI, Ollama, LM Studio, Custom OpenAI-Compatible) con cabeceras de autenticación específicas por protocolo.
    - Rotador de llaves `KeyRing` (`src/ai/key_ring.*`) con paridad funcional de Servulus: estrategias `failover` y `round_robin`, clasificación de fallos `HTTP 401/402/403/429/400` con `Retry-After` y `retryDelay`, contadores de transporte independientes de la salud de credenciales, enfriamiento por llave, bypass de proxy en `127.0.0.1`/`localhost` y panel izquierdo Apple HIG **`"IA & MCP"`** en tiempo real en `Main.qml`.
  - **Pantallas Nativas GPU (`QPainter` -> `QQuick3DTextureData`, sin mipmaps)**:
    - **GW Instek GDS-1202B**: CH1 amarillo, CH2 cian (sonda coaxial 3D CH2), canal matemático magenta **`Math (CH1-CH2 / CH1+CH2)`**, modelo de transformador de aislamiento / sonda diferencial (`ISO-TRAFO`, advirtiendo explícitamente no desconectar jamás la tierra de protección física `PE`), exportación **CSV** y **PNG**, congelado `Stop/Single`, FFT Hann y cursores.
    - **GW Instek GDM-8341**, **GW Instek GPE-2323 (`H05`)** y **Hantek HDG3000B serie**.
  - **Selección Automática de GPU Discreta (`selectBestDxgiAdapter()`)**: `AMD Radeon RX 9060 XT` (`16254 MB` VRAM), `55.8–56.4 FPS` hasta 4K (`evidencias/benchmarks/`).
- **Verificación Automatizada Integral**:
  - Suite unificada `CTest`: **`12/12` objetivos (`100 %`, `286` comprobaciones aprobadas, `0` fallos)** incluyendo pruebas C++ de rotación de llaves + bóveda real Windows, puente MCP externo/interno en vivo con rotación HTTP `429→401→200`, e interacción externa real por `Win32 SendInput` (rueda, arrastre, `Ctrl+Z`/`Ctrl+Y`) con video `.mp4` verificado (`evidencias/interacciones/lab3d_external_interaction.mp4`).
- **Auditorías de Rescate y Firmware Externo**:
  - `docs/HISTORICAL_RESCUE_AUDIT.md` (Correcciones C2–C3: auditoría de 6 carpetas históricas y activos reutilizables).
  - `docs/GDS1000B_FIRMWARE_VM_STATUS.md` (verificación SHA-256 exacta de `D:\Descargas\GDS-1000B-v1.32-oficial.zip`, volcado DTB `gw-lcdc@88800000` / `gds_wfrm_swctl` / `gds_iofpga`, diagnóstico Microwindows 0.92 `/tmp/fb0` — estrictamente separado de `lab_3d.exe`).

## Fases Pendientes (Tras Hito 1.5)

- **Fase 3**: Fidelidad profunda de los 4 instrumentos frente a manuales (modos extra, pantallas/submenús adicionales).
- **Fase 4**: Daño eléctrico/térmico persistente en componentes y fallas avanzadas.
- **Fase 5**: Biblioteca ampliada de componentes (BJT, MOSFET, op-amp, LEDs, potenciómetros 3D, rescate de 6 modelos `.obj` KiCad y modelo LM3914).
- **Fase 6**: Esquemático 2D sincronizado y exportación/validación KiCad (`kicad-cli`).
- **Fase 7**: Arduino ejecutando firmware real + sensores/actuadores.
- **Fase 8**: Cobertura completa del plan de prácticas TEC EL-2110.
- **Fase 9**: Empaquetado final / instalador y auditoría independiente.

## Reglas de Honestidad Técnica Vigentes

- Fuente DC confirmada como **GW Instek GPE-2323 (Dual 0–32 V / 3 A)** (`provisional = false`).
- Generador nombrado como **serie Hantek HDG3000B** (submodelo exacto sujeto a etiqueta trasera física).
- Emulación conductual MNA+BE / `ngspice-47` DLL + render Qt Quick 3D en tiempo real (no es Unreal Engine, no ejecuta firmware de fabricante dentro de `lab_3d.exe`).
- Push público a GitHub no autorizado en este flujo (commits únicamente locales).
