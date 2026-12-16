# Auditoría de código desconectado del laboratorio

Fecha: 13 de diciembre de 2026. Árbol activo: `D:\Proyectos\Emulador Electrónica`, rama `master`, revisión de partida `bbed266` más los cambios de trabajo compartidos. No se crearon ramas, worktrees ni carpetas paralelas. La auditoría no atribuye autoría por el nombre de una carpeta.

## Qué se comprobó

- Git local, su reflog y stash, los directorios `src/`, `tools/`, `tests/`, `prototipo-web/`, `blender/`, `data/`, configuración CMake/Ninja, CTest, recursos QML, consumidor de Qt y empaquetador portable.
- 289 archivos fuente y de configuración examinados en el árbol activo antes del cambio preventivo. Los 48 archivos de implementación nativa bajo `src/` estaban en el grafo de compilación. Las seis pantallas QML estaban en el recurso y alcanzadas desde la app. Esto no demuestra que todas las funciones dentro de un archivo sean llamadas.
- 105 fuentes y archivos de prueba nuevos aún no rastreados en el momento del inventario (8 en `src`, 55 en `tests` y 42 en `tools`). Sí estaban en el árbol de trabajo, de modo que no equivalen a 105 módulos desconectados. No se añadieron al índice sin instrucción expresa.
- Respaldo de consolidación `_backups_codex/Consolidacion-laboratorio-20261212.7z`: 2.496 entradas de código/configuración tras un filtrado preliminar de dependencias y salidas comunes; 341 con ruta o contenido idéntico al árbol activo, 1.364 variantes con equivalente de ruta y 791 rutas candidatas sin equivalente exacto. No son 791 funciones faltantes: quedan pruebas puntuales, staging, repeticiones y scripts de evidencia. Se cotejaron 51 parches sin aplicarlos; cuatro cotejos concluyeron por contexto (tres comprobaciones hacia delante, una hacia atrás). Un parche que no aplica en ninguno de los dos sentidos queda indeterminado, no se asume perdido.
- Subcarpetas históricas dentro del repo, paquete previo al Drive, paquetes de auditoría, scripts del catálogo y verificación, y el proyecto Electron externo con sus respaldos. No se ejecutaron archivos recuperados como programas externos ni instaladores del Drive. Solo se compilaron el código de medición inspeccionado y la prueba traducidos al árbol activo, además de las pruebas del repositorio.
- Límites: la búsqueda de símbolos es estática y no prueba usos dinámicos/reflexivos o cambios en máquinas que no se inspeccionaron. Las funciones Qt pueden estar expuestas aunque no se les vea llamada en la interfaz. No se ampliaron las rutas a proyectos ajenos.

## Fuera del árbol activo o sin consumidor

| Prioridad | Origen | Estado y siguiente paso |
| --- | --- | --- |
| P0 | R10: `src/numerics/waveform_stats.h`, `tests/r10_math.cpp` | La medición corregida quedó únicamente en el respaldo. La sonda reprodujo en la biblioteca anterior 0 Hz para pulsos de 10 kHz al 1 % y 5 %, flancos de 100,8 µs para transiciones interpoladas de 0,8 µs y pérdida de escala RMS en los extremos numéricos. Recuperado al único motor mediante `lab::analyzeTrace` y registrado como `waveform_stats_tests`. |
| P1 | R10: `tests/r10_circuit.py`, `tests/r10_tec_oracle.py` y `evidencia-r10/verificar_firmware_real.py` | Solo en el respaldo por esas rutas. Comparar casos y oráculos con los tests activos antes de portar. El script de evidencia de firmware no es la aplicación ni prueba por sí mismo su arranque. |
| P1 | QA: HOLD, fuente GPE, Hantek, fuente del disparo GDS, temporización/AC y XY | Hay funcionalidad activa equivalente para varias áreas (p. ej. HOLD y Hantek CH2), pero sus pruebas dedicadas no están en CTest bajo las rutas del respaldo. No aplicar los paquetes completos. Extraer de cada uno las aserciones que aún falten y verificar comportamiento. |
| P1 | R9: `evidencias/r9/board/r9_endpoint.patch` | La comprobación sin escribir admite el parche hacia delante y no a la inversa. Revisar su delta y casos de geometría con la protoboard actual, no aplicar solo porque Git lo admite. R9 también contiene herramientas de chasis, iluminación, carátulas, captura, una demo y verificadores de firmware en carpetas temporales. |
| P1 | QA: `fase-interop/interop-kicad.patch` y `fase-interop/interop-ntc.patch` | Son aplicables sin cambios al probar contexto, pero faltan los scripts viejos `tools/lab_to_kicad.py` y `tools/ntc_adc_lab.py`. El exportador KiCad nativo sí se usa desde Qt y existe un test NTC. Comparar escenarios y capacidades, no introducir motores paralelos. |
| P1 | `Recursos Drive TEC/_catalogo-claude/catalogo_tec.py` y `pruebas/test_catalogo_tec.py` | Catálogo SQLite de Claude y sus pruebas. Tiene comandos propios, pero no lo llaman CMake, la GUI, MCP ni la entrada común. No confundir con el inventario independiente de TEC v3. Considerar una adopción de lectura o una exportación de interoperabilidad, sin importar instaladores. |
| P2 | `Recursos Drive TEC/_verificacion/` | Utilidades de copiar, cotejar y validar descargas. Son operativas, no parte del producto; mantenerlas separadas de la simulación. |
| P2 | Planes Drive: `src/tec_dispatch.cpp`, `src/control/control_json.h`, `src/importers/f3d_inspector.cpp`, cuatro pantallas antiguas y pruebas `p1_*` | 23 candidatos de archivo con raíz Planes Drive en el filtro. La app ya dispone de despacho propio, importador F3D nativo, paneles TEC y pruebas; falta cotejar los casos diferenciales. No reintroducir las implementaciones anteriores sin demostrar una capacidad perdida. |
| P2 | TEC v3 primitivo | Seis de trece archivos archivados tienen contenido idéntico en el árbol; los otros siete tienen sucesores por ruta, nombre o función, incluyendo el importador/adapter MS14 y el inventario. La diferencia de versión no prueba código perdido. |
| Legado | `D:\A- Proyectos Antigravity Codex\Simuladores\Simulador Laboratorio Electrónico` | Aplicación Electron/React/Three con addon C++ independiente. Se identificaron 45 archivos en el núcleo seleccionado (src, electron, native src/include/tests y scripts), fuera del grafo Qt. Incluye LM3914, panel de osciloscopio y banco de trabajo; usar como referencia técnica, no como segundo árbol activo. |
| Legado | `Simulador de laboratorio de electrónica/`, `Simulador-GDS-1202B - copia/`, `Simulador_Unity_Pro/`, `Voltimetro-LM3914-3D/`, `external_audit_packages/`, `analysis_exports/` | Prototipos, código de Unity, copias Electron y fragmentos preparados para auditorías. Están ignorados y fuera de la aplicación Qt. En Unity se encontraron 18 archivos de código de escena, interacción, cableado y exportación SPICE; en LM3914, 10 de React/TS/QA. No mezclar estos proyectos por nombre. |

### Pruebas de QA con rutas ausentes

`gdm_hold_panel_tests.cpp`, `gdm_hold_tests.cpp`, `gds_display_tests.cpp`, `gds_xy_tests.cpp`, `gpe_panel_tests.cpp`, `hantek_output_tests.cpp`, `hantek_panel_tests.cpp`, `joint_panel_tests.cpp`, `P8PanelQa.h`, `test_dmm_same_net.py`, `test_el2110_practica.py`, `test_gdm_timebase.py`, `test_gds_ac_timing.py`, `test_gds_trigger_source.py`, `test_lab_to_kicad.py`, `test_scope_refresh.py`, `test_thermal_ac.py`. Además, un fixture antiguo `tests/fixtures/el2110/lab03.json`. La lista cubre las rutas mencionadas por los parches revisados; verificar equivalencia de aserciones antes de mover cada prueba.

### En el árbol, pero sin uso de producto identificado

- **Definición y declaración, sin llamada encontrada:** `binom` en control; `protocolFromString`; `listCurriculumByCourse`; los generadores DSP `genRect`, `genTri`, `genSinc`, `genStep`, `genTripleSinc`, `genPulse`, `genChirp`; `AvrCore::pushUartRx`, `setArefVolts`, `analogInputVolts`, `setLcdI2cAddress`; los breakpoints de RISC-V; y los envoltorios `importSpiceNetlistFile`, `importLtspiceAscFile` e `importKicadSchFile`. El importador real puede usar el método de texto subyacente, no quitar esa función por nombre.
- **Expuestos a Qt sin consumidor encontrado:** `LabBridge::sendFirmwareKnobPush` y `LabBridge::selectTecCourse`. No se clasifican como código muerto definitivo. El análisis bruto también marca callbacks de Qt y constructores por limitaciones del método; no cuentan como hallazgos confirmados.
- **Solo pruebas identificadas:** exportadores C++ `exportElementsToSpiceNetlist` y `exportTouchstoneText`, `designChebyshev1Lowpass` y `designQuarterWaveTransformer`. Son candidatos a una interfaz de usuario si aportan una función, no necesariamente a borrar.
- **Usado mediante herramientas, no incluido en el portable:** `tools/tec_v3/lab_exchange.py` y los módulos Python que conecta (Proteus verificado, señales, documentos y mallas). Funciona desde la consola y CTest. No hay llamada desde el arranque Qt/CLI/MCP; `tools/package_release.py` copia al portable el puente MCP y no esa suite. La integración anterior fue en el árbol y en la herramienta común, no en esos ejecutables o en la distribución portable.
- **Utilidades/manuales y fixtures:** scripts de regenerar imágenes y evidencia, comparaciones numéricas auxiliares, fixtures, y tres tests Quick directos. No son huérfanos solo por no ejecutarse en cada arranque. Su modo de uso queda en [Cierre de integración](Cierre-de-integracion.md).

## Índices y evidencia local

En `build/test-results/interoperabilidad/`:

- `auditoria-arbol-activo.json`: ubicación, tipo de enlace, estado Git y coincidencias con carpetas externas.
- `auditoria-codigo-desconectado.json`: además incluye el índice del directorio histórico de respaldos Electron.
- `auditoria-indice-respaldo.json` y `auditoria-respaldo-cotejado.json`: rutas y CRC de entradas, comparación con sus equivalentes y resultados de `git apply --check` sin modificar el árbol.
- `auditoria-simbolos-candidatos.json`: candidatos estáticos brutos; no es lista de borrado.
- `auditoria-sonda-ondas.txt`: medición de referencia anterior al rescate.


### Hallazgos durante el cierre

- `evidencias/auditoria_visual_chatgpt_20261213/capture_extra.py` es un script de captura de evidencia guardado junto a las imágenes; no es funcionalidad del lab ni se ejecuta desde la suite. La sonda de ondas de esta auditoría está separada bajo `build/test-results`.
- La comprobación detectó una entrega hecha mientras se auditaba: `tools/validate_catalog_v4.py`, sin entrada CTest inicialmente. Se conectó como `catalog_v4_structure`. En ejecución directa validó 49 componentes, 47 materiales, 19 laboratorios y 26 cursos con cero fallos. El catálogo sigue siendo datos y validación estructural; no se ha verificado su exposición al usuario en la GUI, CLI ni MCP.
- La publicación portable de la ronda anterior conserva evidencia histórica. El nuevo binario invalida sus hashes; no se presenta la verificación anterior como evidencia de esta compilación.


- En la segunda comprobación sobre el árbol que seguía cambiando, el control detuvo el cierre por `src/catalog/master_catalog_db.cpp`: ya existía el archivo, pero no tenía destino en la configuración CMake ni consumidor de producto hallado en ese corte. No se revirtió el trabajo concurrente. Queda pendiente repetir sobre el árbol compartido una vez conectada esa implementación.
- Se cotejaron los índices accesibles de Papelera de C: y D: por nombres del laboratorio; no apareció otra copia con ese nombre en los índices consultados. No se restauró nada.

### Cierre del hallazgo del catálogo v4

El caso que inicialmente detuvo el cierre ya quedó conectado: `src/catalog/master_catalog_db.cpp` figura en `labengine`, tiene consumidores en `lab_cli.cpp` y `LabBridgeSuite.cpp` y pasa el control de integración. El validador de datos queda registrado una sola vez como `catalog_v4_schema_validate`. Las 48 comprobaciones nativas del catálogo pasaron en el Release que incluye el contador y la exportación SPICE de esta fase. Esto cierra ese hallazgo en particular; no cierra las demás rutas de QA y legados del inventario.

### Cierre adicional de consumidores C++23, pruebas QA P1 y paquete portable (2026-12-13)

- **Consumidores conectados en producto (`src/lab_cli.cpp`, `src/lab_3d/LabBridge*`, `src/lab_3d/LiveControlServer.cpp`, `tools/lab_mcp_server.py`):**
  - `AvrCore::pushUartRx`, `setArefVolts`, `setLcdI2cAddress` -> `--avr-uart-rx`, `--avr-aref`, `--avr-lcd-addr` y herramienta MCP `arduino_configure_io`.
  - Breakpoints RISC-V -> `--riscv-bp` y métodos `LabBridge` / `LiveControlServer`.
  - `LabBridge::sendFirmwareKnobPush` y `LabBridge::selectTecCourse` -> conectados en `LiveControlServer.cpp` / `LabBridgeSuite.cpp`.
  - `exportElementsToSpiceNetlist`, `exportTouchstoneText`, `designChebyshev1Lowpass` y `designQuarterWaveTransformer` -> conectados en `lab_cli.cpp` (`--v3-spice-export`, `--v3-touchstone-export`, `--v3-touchstone-interp`, `--dsp-chebyshev`, `--em-qwave`) y puente Qt/MCP.
- **Rescate de aserciones QA P1 en C++23 (`tests/qa_panel_instruments_tests.cpp`):**
  - Registrada como `qa_panel_instruments_tests` en `CMakeLists.txt` (`23/23 PASS`), cubriendo GDM-8341 (`same-net`, `10MΩ`, `REL`, `OHM`, `DIODE`, validación `HOLD` en JSON), GPE-2323 (`CV`/`CC`, recuperación, modo Serie, `OFF`), Hantek (`50Ω`, `load50`, factores de cresta, silencio), GDS-1202B (elipse XY, disparo, acoplamientos `DC/AC/GND`, 4 modos de adquisición) y calentamiento térmico RMS en AC (que detectó y corrigió la fórmula fija de `rThetaJA = 220 °C/W` en resistencias de alta potencia en `src/lab_circuit.cpp`).
- **Inclusión de `tools/tec_v3/` y `tec_ms14_native.exe` en el paquete portable (`tools/package_release.py`):**
  - `package_release.py --verify` empaqueta ahora `tec_ms14_native.exe` y `tools/tec_v3/` (sin `__pycache__`) y verifica en directorio temporal aislado `lab_exchange.py catalog` y `lab_exchange.py plan --course EL2110` (`PORTABLE_VERIFY_OK`).
- **Control de integración:** `source_integration_gate` devuelve `INTEGRATION_OK: 0 incidencias; 58 pruebas CTest; Qt=sí`.
- **Cotejo diferencial P1 completado sobre `_backups_codex/Consolidacion-laboratorio-20261212.7z` y `Recursos Drive TEC/_catalogo-claude/` (2026-12-13):**
  - **`r9_endpoint.patch` (RESCATADO E INTEGRADO):** Integrado en `src/lab_3d/LabBridge.cpp` (`componentAtHole` en modos `remove` y `move`), ampliado para cubrir también el tercer terminal `c` de dispositivos de 3 patillas (`BJT`/`MOSFET`/`IGBT`/`TRIAC`/`POT`/`OPAMP`), priorizando impacto físico directo en el orificio sobre búsqueda por tira compartida (`rawNetOfEndpoint`).
  - **`interop-kicad.patch` (`tools/lab_to_kicad.py`) y `interop-ntc.patch` (`tools/ntc_adc_lab.py`):** Superados por `src/schematics/kicad_exporter.{h,cpp}` (22 huellas verificadas + PCB 2 capas DRC=0 en C++23) y el banco NTC nativo con `lab_cli --solver crosscheck --export-spice`; no se reintroducen motores Python paralelos.
  - **`r10_circuit.py`:** Ejecutado en modo de solo lectura contra `build/lab_cli.exe` y `ngspice_con.exe`; confirmó que la física `SCOPE_GROUND_LINK` y `GEN_SCOPE_RETURN` ya está activa y probada en `engine_tests.cpp`, diferenciándose únicamente en que el árbol actual exige `gnd2` explícito para conectar la sonda 2 (en vez de heredar implícitamente `gnd1` cuando `gnd2==""`).
  - **`Recursos Drive TEC/_catalogo-claude/catalogo_tec.py`:** Auditado en solo lectura (`ESTADO.md`); indexa los mismos `1,764`/`1,758` archivos del Drive ya indexados en C++23 nativo por `TecResourceIndex` y `universal_project_ir.cpp` (`0` sin clasificar).
  - **Subproyectos legados aislados en `.gitignore`:** `Simulador_Unity_Pro/`, `Simulador de laboratorio de electrónica/`, `Simulador-GDS-1202B - copia/`, `Voltimetro-LM3914-3D/` se mantienen aislados fuera del grafo Qt por diseño.

