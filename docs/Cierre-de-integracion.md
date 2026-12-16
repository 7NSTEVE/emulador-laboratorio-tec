# Cierre de integración del laboratorio

## Verificación obligatoria

1. Anote los archivos, el consumidor real y la prueba desde la que se ejercita cada entrega. Los módulos que funcionan solo por CLI, MCP o como herramienta manual deben decirlo explícitamente. Integración de producto y empaquetado no son equivalentes a tener un archivo compilado.
2. Ejecute `cmake --build build --target source_integration_check` y luego las pruebas de la entrega sobre el único directorio activo. El chequeo también se ejecuta en el build Release y como `source_integration_gate` en CTest en configuraciones con base de compilación. Si hay archivos nuevos sin seguimiento, inclúyalos antes de publicar; no haga commit ni push sin la instrucción correspondiente.
3. Use `git status --short --untracked-files=all` y coteje con la lista de entregables. Si faltan cambios que quedaron como parche en un respaldo, recupere solo el delta útil y verifíquelo; nunca reemplace archivos vigentes con copias antiguas. Anote cualquier pendiente con ubicación y próximo paso.
4. El chequeo estático encuentra archivos nativos fuera del grafo, cabeceras sin include, recursos QML sin pantalla, pruebas fuera de CTest y herramientas Python sin un consumidor estático o modo manual. No garantiza que cada función individual sea alcanzable ni encuentra entregas no declaradas fuera del árbol. Por eso se exige también una prueba de uso real y el cotejo de todas las entregas.

## Utilidades manuales existentes

No se cargan al arrancar el laboratorio. Sus entradas y consumidores no son la GUI ni `lab_cli.exe`:

| Ruta | Uso manual y verificación |
| --- | --- |
| `blender/test_live_path.py` | Diagnóstico de la ruta local en Blender; ejecutar con Blender, no como prueba del runtime C++. |
| `tools/build_evidence_pack.py` | Generar el paquete de evidencia; revisar el índice y las salidas del comando. |
| `tools/calibrate_panel.py` | Calibrar coordenadas de una carátula desde el flujo visual; cotejar el resultado con su referencia. |
| `tools/generate_audit_tables.py` | Regenerar tablas de auditoría de controles; revisar rutas y recuentos en el resultado. |
| `tools/make_comparisons.py` | Elaborar comparaciones visuales; revisar las imágenes producidas. |
| `tools/make_studio_ibl.py` | Generar un entorno de iluminación; inspeccionar la imagen generada. |
| `tools/rebuild_r8.py` | Regeneración visual histórica. No usarlo para sobrescribir los activos de producción sin comparar. |
| `tools/package_release.py` | Empaquetado portable. Se ejecuta por separado del build normal. |
| `tools/audit_source_integration.py` | Comprobación invocada por CMake y CTest. |

Las pruebas QML directas `tests/tst_arduino_bench.qml`, `tests/tst_bench_preferences.qml` y `tests/tst_connection_inspector.qml` se ejecutan con Qt Quick Test (`qmltestrunner -input tests` desde la raíz, con el Qt del proyecto). La prueba de interacción de la aplicación registrada en CTest es `lab3d_ui_qt_events`; no es el mismo conjunto de pruebas.


También se ejecutan bajo demanda y no forman parte del arranque:

- `tools/build_reference_inventory.py`: genera el inventario de fotos y activos de referencia descrito en ASSET_PIPELINE.md.
- `tools/patch_r8_glb_visuals.py`: utilería histórica de reexportación GLB; cotejar la malla producida antes de modificar activos vigentes.
- `tools/scene_mechanics.py`: generar propuestas de geometría de la mesa, conforme al plan de rediseño visual.



### Comprobación manual del registro de referencias de fabricante

El módulo `tools/catalog/reference_registry.py` expone una API de solo lectura. No es un ejecutable ni llama al motor eléctrico. Para validar el registro disponible, desde la raíz del repositorio ejecute:

```powershell
python -B -c 'from tools.catalog.reference_registry import load_tolerance_policy, load_all_sources; p=load_tolerance_policy(); s=load_all_sources(); print(len(p["layers"]),len(s))'
```

Imprime capas de política validadas y fichas de origen leídas. Un segundo valor cero significa que no se validó ninguna ficha de fabricante. Este modo no abre PDF externos; no demuestra que una referencia exista o que una pieza coincida con ella.


### Ejecutar el observador de referencias

Con fuentes ya registradas y lab_cli.exe compilado, el observador procesa el lote en archivos de prueba y escribe un informe separado; no modifica la política ni los registros fuente. Revise opciones primero:

```powershell
python -B tools/catalog/reference_observer.py --help
python -B tools/catalog/reference_observer.py --cli build/lab_cli.exe --out evidencias/catalog_reference/batch1_observations.json
```

Un lote sin registros no acredita ninguna pieza. Para reproducir el informe conserve el ejecutable y los archivos de origen usados.

### Inventario MS14: verificación manual sin reescribir el historial

Desde la raíz canónica, comprobar la consistencia interna del informe histórico sin abrir el corpus ni regenerar su archivo:

    python -B tools/tec_v3/ms14_unsupported_inventory.py --verify-existing

Este modo verifica que el recuento de instancias del JSON coincida con su lista; no reimporta los proyectos. Para regenerar, aportar una ruta nueva con --out dentro de evidencias/interop y registrar el binario y las huellas de los archivos de origen. No usar el destino por defecto para una nueva corrida sobre evidencia ya archivada.


### Diagnóstico independiente de superficies CAD

`tools/tec_v3/nurbs_mesh_bridge.py` es una herramienta local de diagnóstico. Con OCP instalado puede teselar un cuerpo de prueba coaxial y mostrar su resumen sin escribir archivos:

```powershell
python -B tools/tec_v3/nurbs_mesh_bridge.py --inner-mm 1 --outer-mm 3 --length-mm 10
```

El informe no entrega una malla volumétrica al FEM ni acredita importación NURBS en el emulador. El FEM estructurado de referencia y el modelo compacto Landauer se prueban como funciones separadas de cualquier integración CAD o transporte NEGF.

### Inspector manual HDG3000B: lectura sin extracción

Desde la raíz del proyecto, sólo si dispone de un archivo UPK oficial propio:

```powershell
python -B tools/gds_vm/unpack_hdg3000b.py "<ruta-al-UPK-propio>"
```

Sin `--extract-dir`, el inspector sólo lee el archivo y muestra un resumen local (incluida la ruta de entrada). No extrae, ejecuta ni arranca firmware. El perfil HDG3000B sigue bloqueado hasta disponer del UPK y de la etiqueta trasera; esta inspección no acredita ejecución ni paridad.
