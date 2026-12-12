# Auditoría de Rescate de Subproyectos Históricos (`docs/HISTORICAL_RESCUE_AUDIT.md`)

_Fecha: 2026-12-12 · Atiende la Corrección #2 de `Revisar-plan-del-emulador-conversacion-completa.pdf` (pág. 7): auditar y catalogar código y assets útiles en subcarpetas históricas antes de mantenerlas excluidas del árbol Git canónico. Ninguna carpeta fue eliminada._

## 1. Resumen Ejecutivo

Todas las carpetas históricas y paralelas dentro de `D:\Proyectos\Emulador Electrónica` fueron inspeccionadas directamente en disco (sin borrarlas). El repositorio canónico único es `D:\Proyectos\Emulador Electrónica` (`src/`, `tests/`, `tools/`, `blender/`, `prototipo-web/`, `docs/`, `evidencias/`).

## 2. Inventario y Evaluación de Rescate por Subproyecto

| Subcarpeta histórica | Stack / Commit | Hallazgos verificados en código | Decisión de rescate en repositorio canónico |
| --- | --- | --- | --- |
| `Simulador de laboratorio de electrónica/` | Electron + React + TypeScript (`git HEAD c1f009b`, sin remoto) | Contiene: (a) `src/simulation/electricalEngine.ts` (37.5 KB, rechazo transitorio tipado C3a y LTE step-doubling), (b) `src/simulation/circuitPresets.ts` (catálogo textual de los 10 laboratorios EL-2110), (c) `docs/NUMERICAL_PHYSICS_CONSTITUTION.md` y `docs/INSTRUMENTOS_REALES_EL2110.md` (contratos de diseño), (d) recortes PNG/JPG de los 4 paneles en `src/assets/instruments/`. | **Superado en motor y 3D** por `src/engine.cpp` + `ngspice-47` DLL + `build/lab_3d.exe` (Qt Quick 3D nativo 58 controles). **Rescatable en Fases 3 y 8:** definiciones curriculares de los 10 laboratorios (`circuitPresets.ts`) y checklist de menús en `INSTRUMENTOS_REALES_EL2110.md`. |
| `Simulador-GDS-1202B - copia/` | Electron + React + TypeScript (`git HEAD c1f009b`, **duplicado exacto** del anterior) | Mismo historial Git (`c1f009b` / `bfc4bb8`). | Sin código único adicional; mantenido fuera de Git por `.gitignore`. |
| `Simulador_Unity_Pro/` | Unity 6000.5.1f1 (requiere licencia) | **Asset útil encontrado:** `Assets/EL2110/Models/KiCad/` contiene **6 mallas `.obj` 3D de componentes KiCad** (`resistor_axial_0207.obj`, `cap_ceramic_disc.obj`, `cap_electrolytic_radial.obj`, `diode_do41.obj`, `led_5mm.obj`, `pot_bourns_3386.obj`). | **Candidato de rescate para Fase 5 (Biblioteca de componentes 3D):** convertir esos 6 modelos `.obj` a `.glb` vía Blender para sustituir cilindros paramétricos cuando se incorporen LED, potenciómetro Bourns 3386 y capacitores cerámicos/electrolíticos. |
| `Voltimetro-LM3914-3D/` | Vite + React + Three.js | **Código único encontrado:** `src/electronics/lm3914.ts` (19.8 KB) y `lm3914.test.ts` (5.7 KB) con modelo eléctrico completo de hoja de datos del CI **LM3914** (modos Barra/Punto, envoltura de referencia, protección pin 5, cálculo térmico y caídas de riel para el Proyecto 1 de EL-2110). | **Candidato de rescate para Fase 5 / Fase 8:** portar el modelo eléctrico y tests del LM3914 a C++ (`labengine`) + `.subckt` SPICE para cubrir `Proyectos_Proyecto_1`. |
| `Lab 4/Simulador/` y `Lab 4/Simulador_Pro/` | HTML/JS + FastAPI `spice_engine.py` (PySpice) | `spice_engine.py` (3.8 KB) es un prototipo temprano con FastAPI/PySpice que asumía valores simplificados y modelo `1N4148` parcial. | **Superado completamente** por la integración nativa C++ `ngspice-47` DLL (`src/ngspice_backend.cpp`, `src/spice_netlist.cpp`) y `lab_3d.exe` (`16/16` pruebas SPICE aprobadas). No requiere rescate. |
| `AI_BROWSER_ORCHESTRATOR/` | Python + Playwright GUI | Automatizador de pestañas web (ChatGPT/Codex/Gemini) con perfil de navegador local. | **Ajeno al simulador de electrónica.** No se integra en el emulador (la integración de IA del emulador usa MCP JSON-RPC 2.0 + APIs oficiales con bóveda DPAPI y rotador de llaves estilo Servulus). |

## 3. Estado de Conciliación con GitHub (Corrección #3)

- `git -C "D:\Proyectos\Emulador Electrónica" remote -v` devuelve vacío (sin remoto configurado en el repositorio principal).
- Ninguno de los subrepositorios (`Simulador de laboratorio de electrónica`, `Simulador-GDS-1202B - copia`) tiene remoto configurado.
- `gh auth status` devuelve `GH_EXIT=1`: las tres cuentas en keyring (`7NSTEVE`, `nzx18steve`, `Nortitech`) tienen token vencido/inválido (`The token in keyring is invalid`).
- **Estado:** `BLOCKED` externamente hasta que Nelson ejecute `gh auth refresh -h github.com` y autorice explícitamente la URL del remoto y el comando `git push`. Mientras tanto, todo el historial canónico se mantiene consolidado y limpio en la rama local `master`.
