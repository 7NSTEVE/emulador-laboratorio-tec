# ARCHITECTURE

```
Usuario (ratón 3D / QML / CLI / MCP)
        │
        ▼
┌──────────────────────────────────────────────────────────┐
│ Interfaz 3D: src/lab_3d/ (Qt 6.8.3 Quick 3D + QML)       │
│  · main.cpp (DXGI GPU discreta, --shot, --ui-test, bench)│
│  · LabBridge (58 controles 3D, PB_SURFACE, undo/redo)    │
│  · ScreenRenderer (QPainter -> QQuick3DTextureData)      │
│  · ManifestLoader (scene_manifest.json v2 + GLB/HDR)     │
│ Soporte 2D: src/main.cpp (lab_gui) · CLI: src/lab_cli.cpp│
└───────────────────────────┬──────────────────────────────┘
                            │ LabBenchState (modelo canónico)
                            ▼
┌──────────────────────────────────────────────────────────┐
│ src/lab_circuit.h/.cpp — Modelo Unificado de Mesa        │
│  · Protoboard 1660 pts (tiras a-e/f-j, rieles /21)       │
│  · Union-Find de cables + detección de rieles/cortos     │
│  · Instrumentos como elementos reales de la netlist      │
└──────────────┬───────────────────────────┬───────────────┘
               │                           │
               ▼                           ▼
┌──────────────────────────┐  ┌────────────────────────────┐
│ src/engine.h/.cpp        │  │ Fase 2: ngspice-47 DLL     │
│ MNA + Backward-Euler +   │  │ (D:\DevTools\ngspice +     │
│ NR Shockley + CV/CC      │  │  fallback KiCad ngspice-46)│
│ + Cadena metrológica     │  │ + Exportación .cir SPICE   │
└──────────────┬───────────┘  └────────────────────────────┘
               │ Paridad CI
               ▼
┌──────────────────────────┐
│ prototipo-web/src/       │
│ engine.js (Oráculo JS)   │
└──────────────────────────┘
```

## Decisiones clave

- **Separación estricta motor vs UI**: `labengine` (`src/engine.*`, `src/lab_circuit.*`) es C++17 STL puro sin dependencia de Qt; `engine_tests`, `lab_cli`, `lab_gui`, `lab_3d` y el servidor MCP comparten el mismo modelo canónico.
- **La protoboard es topología física, no dibujo**: hoyos `H:c:r` (tiras `a–e` / `f–j` por fila), rieles divididos cada 21 filas (`RAIL:idx:row`) y postes `BP:0..2`. El color de los cables es solo visual y jamás determina la función eléctrica.
- **Los instrumentos entran en la netlist**: sondas GDS-1202B (`1MΩ∥14pF`, `1MΩ∥46pF`, `10MΩ∥10pF`), DMM GDM-8341 (`10MΩ` / shunts reales), generador Hantek (`50Ω`), fuente GPE-2323 (`0.05Ω`, CV/CC, relés serie/paralelo).
- **Selección automática de GPU discreta**: `selectBestDxgiAdapter()` selecciona el adaptador DXGI con mayor VRAM dedicada antes de `QGuiApplication` (p. ej. RX 9060 XT).
- **Persistencia JSON y exportación SPICE/CSV**: `benchStateToJson()` / `loadBenchStateFromJson()` preservan topología, tolerancias e instrumentos; Fase 2 agrega exportación `.cir` y `.csv`.
