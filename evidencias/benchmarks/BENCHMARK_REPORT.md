# Reporte de Rendimiento Real en Tiempo Real (`build/lab_3d.exe`)

Medición directa con `QQuickWindow::frameSwapped` y `QElapsedTimer::nsecsElapsed()` durante órbita continua y manipulación periódica de fuente MNA cada 20 frames (MSAA Medium 4x + ShadowMap High PCF4 + selección automática de GPU discreta vía `QT_D3D_ADAPTER_INDEX`).

## Adaptadores DXGI Enumerados en Tiempo de Ejecución

- **Adapter 0**: `AMD Radeon(TM) Graphics` — VRAM dedicada: `496 MB`, en uso: `128.3 MB`, presupuesto: `31844 MB`.
- **Adapter 1**: `AMD Radeon RX 9060 XT` — VRAM dedicada: `16254 MB`, en uso: `654.5 MB`, presupuesto: `15450 MB`.
- **Adapter 2**: `Microsoft Basic Render Driver` — VRAM dedicada: `0 MB`, en uso: `0.0 MB`, presupuesto: `31348 MB`.

## Telemetría Medida (Frames continuos + Soak Test 600 frames)

| Corrida | Avg FPS | Avg ms | Med ms | p99 ms | Max ms | 1% Low FPS | Min FPS | Load | RAM (Delta) | VRAM Usada / Ded. | CPU % |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| `1920x1080 (180 frames)` | `55.8` | `17.92` | `16.67` | `49.65` | `55.28` | `20.1` | `18.1` | `1414 ms` | `569.0 MB (-24.5)` | `654.5 MB / 16254 MB` | `73.7%` |
| `2560x1440 (180 frames)` | `56.4` | `17.72` | `16.67` | `42.87` | `69.79` | `23.3` | `14.3` | `1165 ms` | `571.0 MB (-24.5)` | `669.2 MB / 16254 MB` | `82.2%` |
| `3840x2160 (180 frames)` | `56.4` | `17.74` | `16.67` | `45.35` | `48.63` | `22.0` | `20.6` | `1169 ms` | `571.9 MB (-24.1)` | `669.0 MB / 16254 MB` | `76.2%` |
| `1920x1080 Soak (600 frames)` | `56.4` | `17.74` | `16.67` | `46.97` | `59.62` | `21.3` | `16.8` | `1187 ms` | `575.0 MB (-19.9)` | `654.8 MB / 16254 MB` | `71.4%` |

## Lectura Técnica Honesta

- Con `selectBestDxgiAdapter()` antes de crear `QGuiApplication`, cuando existe una GPU discreta (`AMD Radeon RX 9060 XT`, Adapter 1) con más VRAM que la iGPU, Qt Quick 3D/D3D11 selecciona automáticamente ese adaptador discreto sin requerir variable manual externa.
- El ajuste `ShadowMapQualityHigh + PCF4 + MSAA Medium` mantiene sombras de contacto limpias sin sacrificar nitidez de pantallas y registra variación acotada de memoria (`WorkingSet Delta`) tras 600 frames continuos.
