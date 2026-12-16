# Piloto de interoperabilidad TEC v3: uso en el repositorio principal

Este piloto se compila en el mismo árbol que el emulador. No requiere copiar el repositorio ni abrir otro proyecto. La carpeta build/ es una salida, no código fuente.

- Compilar con build.bat.
- Probar desde la raíz con ctest --test-dir build -R ^tec_v3_interoperability$ --output-on-failure.
- Ejecutar el patrón desde la raíz: py -3.11 -B tools/tec_v3/tec_v3.py multisim tests/tec_v3/fixtures/ms14_divider.ms14 --probe N102 .
- Inventario en solo lectura: py -3.11 -I -B tools/tec_v3/tec_inventory.py "<copia local TEC>" --sevenzip "<ruta local a 7z.exe>". Si se usa --output debe ser nuevo y externo a la carpeta de entrada.
- Proteus: py -3.11 -B tools/tec_v3/proteus_v3.py "<proyecto.pdsprj>". --detail revela referencias locales; el resumen predeterminado no las incluye.

El intercambio editable es TEC JSON. No se escribe MS14/PDS nativo ni se declara paridad del esquema completo de Proteus. Los Planes 1 y 2 no se reanudan con esta consolidación.


## Inspección integrada y evidencia por compuertas

Ejecutar desde la raíz. Python 3.14 permite verificar miembros ZIP Zstandard en F3D con el inventario general. El lector nativo de MS14 usa la versión compilada en build. 7-Zip es opcional y debe ser una instalación local, fuera de los recursos.

    py -3.14 -B tools/tec_v3/inspect_corpus.py "Recursos Drive TEC/Tec San Carlos (copia parcial)" --sevenzip "C:/Program Files/7-Zip/7z.exe" --output "build/test-results/interoperabilidad/corpus-nuevo.json"

Puede repetirse --domain con inventory, circuits, control, digital, geometry o documents. La herramienta no sobreescribe resultados, no escribe dentro de la colección y no sigue vínculos externos. Un comando exitoso sólo acredita que se generó el informe.

El importador SPICE limitado a resistencias y fuentes DC literales admite .include local, .op y JSON neutral; no .lib, parámetros, expresiones ni transitorios:

    python -B tools/tec_v3/spice_subset.py tests/tec_v3/fixtures/spice/divisor.cir --output build/test-results/interoperabilidad/spice-nuevo.tec.json

Regenerar la matriz preservando el informe original:

    python -B tools/tec_v3/evidence_matrix.py build/test-results/interoperabilidad/compuertas-finales.json --evidence-root build/test-results/interoperabilidad --output build/test-results/interoperabilidad/matriz-nueva.json

La matriz distingue formato, versión, dirección y subconjunto; calcula el nivel acumulado sin saltar brechas. Vincula evidencias con SHA-256 y exige un oráculo versionado para declarar paridad. No sustituye la revisión de cada evidencia.

## Barrido SPICE AC y relectura del .cir

El importador AC acepta componentes R/C/V lineales y valores literales, y un barrido .ac dec o lin en un solo archivo. No acepta .include, subcircuitos o comandos en el archivo de entrada. Es independiente del importador DC con includes. Ejemplo con una edición controlada de C1 y un cotejo opcional:

    python -B tools/tec_v3/spice_ac.py tests/tec_v3/fixtures/spice/pasa-bajos.cir --probe out --edit-cap C1 200n --ngspice "D:/DevTools/ngspice/cli/Spice64/bin/ngspice_con.exe" --output build/test-results/interoperabilidad/ac-otro.cir

Se escribe y se relee un .cir nuevo, y se coteja su respuesta compleja con un netlist generado, nunca con scripts/comandos embebidos del material original.

## Touchstone S11: cambio de referencia y reimportación

El adaptador de un puerto admite encabezado explícito y pares RI/MA/DB de acuerdo con la sintaxis documentada por el [IBIS Open Forum](https://ibis.org/touchstone_ver2.0/), sin reclamar compatibilidad Touchstone 2.0. Puede normalizar .s1p a Hz/RI y cambiar Z0 sin cambiar la carga física:

    python -B tools/tec_v3/touchstone_subset.py tests/tec_v3/fixtures/cargas.s1p --reference-ohm 75 --output build/test-results/interoperabilidad/cargas-75-nuevo.s1p

El contraste con el lector nativo verifica valores finitos. Para |S11| = 1 la ROE es infinita; el JSON neutral la representa como nulo con estado explícito, mientras el lector existente emplea un tope numérico para mostrarla.

La matriz del CLI muestra el nivel declarado consecutivo en achievedLevel y guarda el mayor hito independiente en highestIndependentLevel. No representa una certificación de todos los archivos de una familia. Para ver qué se midió y qué quedó parcial, consulte las matrices de evidencia con SHA-256.

## Capturas de osciloscopio CSV/TSV

El lector acepta tiempo explícito en s/ms/us/ns y canales de voltaje en V/mV/uV. Conserva muestras ausentes y comentarios. Marca el posible relleno con ceros de la exportación de pantalla del GDS, que no distingue una muestra cero de un canal ausente. Para un registro con ausencias explícitas, use la captura completa del CLI:

    build/lab_cli.exe --preset 10 --samples-out build/test-results/interoperabilidad/captura-nueva.csv --out build/test-results/interoperabilidad/estado-captura-nuevo.json
    python -B tools/tec_v3/capture_csv.py build/test-results/interoperabilidad/captura-nueva.csv --output build/test-results/interoperabilidad/captura-nueva.tsv

El informe distingue RMS sobre muestras y RMS de la interpolación lineal en intervalos conocidos, sin rellenar huecos. No importa un circuito a partir de la traza ni simula osciloscopios de terceros.

**Guardias dimensionales y de conectividad vigentes (`2026-12-14`, verificadas en `engine_tests` y `lab_cli_tests`):**
- `math_mode = 0` no emite ceros sintéticos como canal `Math` válido (`math_unit: null`, columnas ausentes vacías en CSV).
- `CH1 × CH2` (`math_mode = 3`) reporta explícitamente `math_unit: "V2"`, `cursor_unit: "V2"` (sin sobrescribir `cursor_dv` legado) y encabezado `math_V2` en la exportación CSV, manteniendo la escala vertical del cursor en `V²/div`.
- La normalización de redes conserva distintos el nodo nombrado `GND` y el nodo literal `0` salvo que exista un puente explícito entre ambos; los terminales omitidos, nulos o malformados en JSON se rechazan atómicamente sin alterar el banco activo.
- Los pasos transitorios o iteraciones DC MNA sin convergencia rechazan la medición (`ok: false`, sin publicar corrientes ni voltajes residuales).

## Entrada común del intercambio TEC v3

Los adaptadores se mantienen en este mismo repositorio y se pueden invocar juntos con tools/tec_v3/lab_exchange.py. Los subcomandos cargan solo los lectores necesarios. No cambian originales ni requieren otra rama.

    python -B tools/tec_v3/lab_exchange.py catalog
    py -3.14 -B tools/tec_v3/lab_exchange.py corpus "Recursos Drive TEC/Tec San Carlos (copia parcial)" --all-domains --sevenzip "C:/Program Files/7-Zip/7z.exe" --report build/test-results/interoperabilidad/corpus-consulta-nueva.json
    python -B tools/tec_v3/lab_exchange.py trace build/test-results/interoperabilidad/multiplicador.vcd --normalize build/test-results/interoperabilidad/multiplicador-nuevo.csv
    python -B tools/tec_v3/lab_exchange.py trace build/test-results/interoperabilidad/slx-current.csv --normalize build/test-results/interoperabilidad/corriente-nueva.tsv
    python -B tools/tec_v3/lab_exchange.py mesh build/test-results/interoperabilidad/geometria-obj-inicial-cm.obj build/test-results/interoperabilidad/prisma-nuevo.glb --source-unit cm --source-up Z
    python -B tools/tec_v3/lab_exchange.py release . --round 6
    python -B tools/tec_v3/external_catalog_overlay.py

El corpus extendido agrega el índice académico común, Proteus verificado y el contraste F3D sin alterar el resultado por defecto de la entrada anterior. `tools/tec_v3/external_catalog_overlay.py` construye el índice de procedencia de solo lectura de Fritzing contra el catálogo nativo (`data/catalog/external_fritzing_index.json`) sin auto-colocación ni equivalencia eléctrica automática. El modo Proteus verificado rechaza proyectos sin conectividad suficiente antes de simular; la proyección exploratoria previa conserva su propio alcance. Las trazas con unidades no voltaje y las tablas VCD con X/Z no se convierten en señal de voltaje. El verificador de Release comprueba hashes: si Antigravity u otro colaborador recompila, el manifiesto anterior ya no certifica los nuevos archivos.
