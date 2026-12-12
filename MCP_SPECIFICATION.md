# MCP_SPECIFICATION.md — Control 100 % MCP (Interno y Externo) + Agente IA y Rotador de API Keys

El Emulador de Laboratorio TEC EL-2110 es **100 % inspeccionable, operable y configurable vía MCP JSON-RPC 2.0**, tanto **externamente** (por cualquier agente IA externo conectado por `stdio` o HTTP loopback) como **internamente** (por el agente IA embebido dentro de `build/lab_3d.exe`).

## 1. Arquitectura Dual de Conexión

1. **Servidor HTTP JSON-RPC 2.0 embebido en `build/lab_3d.exe` (`src/lab_3d/LiveControlServer.*`):**
   - Escucha en loopback **`http://127.0.0.1:18421/mcp`** (y `/rpc`, `/health`; puerto configurable vía `--control-port <puerto>` o desactivable con `--no-control-server`).
   - Publica descriptor de autodescubrimiento en `%LOCALAPPDATA%\TEC_Lab_Emulator\live_instance.json`.
   - Expone **`42` herramientas MCP en vivo** que operan directamente sobre la escena 3D, cámara, UI, motor eléctrico `MNA`/`ngspice-47`, instrumentos y subsistema IA.
2. **Puente MCP `stdio` para clientes externos (`tools/lab_mcp_server.py`):**
   - Detecta automáticamente la instancia viva de `lab_3d.exe` vía `LAB_LIVE_URL` o `live_instance.json` (con bypass explícito de proxy para `127.0.0.1`).
   - Cuando `lab_3d.exe` está vivo, reenvía todas las llamadas al proceso 3D en tiempo real y añade `3` herramientas de gestión del puente (`live_status`, `connect_live_gui`, `launch_live_gui`) → **`45` herramientas totales**.
   - Si no hay instancia GUI abierta, opera automáticamente en modo determinista headless contra `build/lab_cli.exe` (`27` herramientas).
3. **Agente IA Interno (`src/lab_3d/AiAgentManager.*` + panel Apple HIG `"IA & MCP"`):**
   - Invoca el mismo catálogo unificado de herramientas MCP dentro del proceso con bucle multi-turno (`tool_calls`) compatible con OpenAI-compatible, Anthropic Messages, Google Gemini y Ollama local.

## 2. Catálogo de Herramientas MCP (`42` en vivo + `3` de puente = `45`)

- **Puente (`tools/lab_mcp_server.py`)**: `live_status`, `connect_live_gui`, `launch_live_gui`.
- **Inspección y Metrología**: `lab_state`, `list_instruments`, `measure`, `read_screen`, `audit_precision`, `capture_3d_viewport`.
- **Cámara 3D, UI y Controles Físicos 3D (`58/58`)**: `list_3d_controls`, `activate_3d_control`, `set_camera_view`, `set_camera_orbit`, `set_ui_config`.
- **Protoboard Libre, Componentes, Cables y Undo/Redo**: `set_preset` (`0..7`), `clear_breadboard`, `place_component`, `remove_component`, `disconnect_pin`, `connect_wire`, `remove_wire`, `undo`, `redo`, `save_project`, `load_project`.
- **Motor Eléctrico y Exportaciones**: `set_solver_backend` (`mna` | `ngspice` | `crosscheck`), `export_spice_netlist` (`.cir`), `export_scope_csv`, `export_scope_png`.
- **Instrumentos**: `press_button`, `turn_knob`, `set_probe`, `set_scope_endpoints`, `set_scope_math`, `set_ground_isolator`, `set_dmm_mode`, `set_dmm_endpoints`, `set_gen`, `set_psu`.
- **Proveedores IA, Bóveda Cifrada y Rotador de API Keys (estilo Servulus)**:
  - `ai_list_providers` (17 proveedores), `ai_configure_provider` (URL, modelo, estrategia `failover` / `round_robin`, proveedor activo),
  - `ai_add_api_key` (guarda en Credential Manager / DPAPI; solo devuelve vista enmascarada), `ai_remove_api_key`,
  - `ai_key_ring_status` (salud, conteo de peticiones/fallos y cooldown restante por llave, sin secretos),
  - `ai_reset_key_cooldowns`,
  - `ai_run_agent_prompt` (ejecuta una instrucción con bucle `tool_calls` y rotación transparente de llaves).

## 3. Seguridad Metrológica y de Credenciales

- Ninguna herramienta puede falsificar lecturas eléctricas: todos los voltajes, corrientes y trazas salen siempre del motor C++ (`MNA+BE` / `ngspice-47`).
- Las API keys **jamás** se escriben en texto plano en `ai_providers.json`, logs, stdout ni Git; residen exclusivamente en Windows Credential Manager / DPAPI (`src/ai/secret_vault.*`) y se limpian de memoria con `SecureZeroMemory`.
- `list_instruments` reporta explícitamente `GW Instek GPE-2323` (`0–32 V / 3 A`) y `Hantek HDG3000B series (exact variant unconfirmed)`.
