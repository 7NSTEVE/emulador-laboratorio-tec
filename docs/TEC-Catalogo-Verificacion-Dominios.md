# Catálogo TEC · verificación de dominios y Plan 809

**Corte del 13 de diciembre de 2026.** El archivo [curriculum.json](../data/catalog/expansion/curriculum.json) registra los 18 laboratorios del §1, los 18 perfiles de software del §24, las 25 filas docentes del §25 y los 15 requisitos del §27. La física general del §23 constituye el banco adicional en [la matriz del plan](../data/catalog/plan809_traceability_v4.json). Los nombres de cursos y los objetivos técnicos tienen orígenes distintos.

## Qué se cotejó con el TEC

La [ficha oficial de la Licenciatura en Ingeniería Electrónica](https://www.tec.ac.cr/licenciatura-ingenieria-electronica-0) identifica el plan 809, incluye San Carlos y muestra la actualización del 20 de octubre de 2025. Se cotejaron los 24 códigos EL explícitos del §25 y sus títulos. Los rótulos breves de la propuesta se conservan como etiquetas de búsqueda. En `references` de cada entrada curricular figuran el contenido propuesto y el nombre del curso según la ficha. No se atribuye al TEC la selección de equipos, software, prácticas ni familias.

- EL4419 corresponde a Análisis y control de sistemas lineales; EL5522, a Taller de comunicaciones eléctricas; EL5610, a Taller integrador.
- Física general II y III corresponden a FI1102 y FI2103. FI1201 es Laboratorio física general I y FI2101 no consta en la ficha consultada. Se corrigieron los vínculos del banco, no se cambió su modelo.
- `ELECTIVAS` es una agrupación interna, no una asignatura. EL5800 y EL5830 son los dos cursos de teoría electiva; EL5840 es el taller electivo y EL5617, el trabajo final de graduación. La ficha no acredita las especialidades concretas propuestas para ellos.
- La tabla docente del adjunto contiene 25 filas. El índice operativo v4.0.2 añade FI1102, FI2103, EL1100, EL1200, EL4702, EL4607 y EL5609: **32 filas (31 cursos identificados y un agrupador)**, no el plan de estudios entero. Las siete incorporaciones no modifican el texto fuente del §25.

**Contraste con la fuente académica.** Se encontraron los 31 códigos de curso del catálogo en la [página oficial del TEC](https://www.tec.ac.cr/licenciatura-ingenieria-electronica-0). Tras normalizar mayúsculas, acentos y espacios, 29 títulos coinciden. Dos rótulos internos no son literales:

- EL1100 figura como *Introducción a la ingeniería* en el TEC; el catálogo añade «Electrónica».
- EL4607 figura como *Normalización técnica (estándares industriales)*; el catálogo usa el título corto.

Se registran como diferencias de nombre, no como cursos ausentes. La matriz de 59 enlaces del proyecto no procede de una tabla de asignaciones de laboratorio publicada por el TEC.

Los **59 vínculos** entre curso y laboratorio se consultan en ambos sentidos. El validador comprueba que no falten vínculos inversos ni haya duplicados. Los 27 nombres distintos de pruebas indicados en `verifiedTests` figuraban en el registro CTest; estar registrado no equivale a haber superado una práctica.

## Cómo interpretar la evidencia

Recuento del 14 de diciembre de 2026. Para reproducir cada fila use `python -B tools/tec_v3/lab_exchange.py plan --section N --details` con N igual a 1, 24, 25 o 27. El corte anterior registraba 18, 14, 22 y 4 casos respectivamente. En §27 siguen solo especificados los requisitos 5, 9, 14 y 15.

| Sección | Filas | Caso parcial comprobado | Solo especificación | Paridad integral |
| --- | ---: | ---: | ---: | ---: |
| 1 · Laboratorios | 18 | 18 | 0 | 0 |
| 24 · Software | 18 | 18 | 0 | 0 |
| 25 · Prácticas y cursos | 25 | 25 | 0 | 0 |
| 27 · Requisitos | 15 | 11 | 4 | 0 |

`generic_verified` indica un caso acotado, no la verificación de todos los productos, todos los ejercicios ni todas las variantes. Por ejemplo, el caso del inversor CMOS prueba una curva de transferencia y reglas de geometría; no sustituye un flujo completo de fabricación. `specified` conserva un objetivo sin atribuirle ejecución. Las rutas de `evidence` permiten inspeccionar implementaciones y pruebas; `remaining` señala el límite y la comprobación siguiente. El estado de un motor en la matriz v4 no certifica por sí solo una referencia comercial.

**Familias y cursos.** La matriz operativa contiene **111** pares curso–familia: **81** vínculos directos, **26** alias explícitos y **4** asociaciones tipadas a materiales. Por ejemplo, `instruments_dmm` puede resolverse mediante una ficha de banco bajo `instruments_scope`. Es una asociación didáctica, no prueba de que cada multímetro exista físicamente en el banco. La herramienta consulta `expansion_course_bridge.json`, verifica que cada ficha y curso tengan al menos un laboratorio común y exige que todos los pares declarados estén cubiertos.

**Capas: publicación y corrida.** El plan histórico declara 600/637 activas, 37 negativas y 42 fichas visuales. El maestro de la transición `carrier-7-20261213` declara 607/637 y 49 fichas visuales. Quedan 30 negativas en 12 fichas: 1 de encapsulado, 4 de huella, 1 eléctrica, 10 térmico-mecánicas, 8 de parásitos y 6 de averías. Las 37 fichas con todas las banderas activas no equivalen a 37 referencias comerciales verificadas. `negativeLayersByEntry` permite identificar cada brecha.

**Auditoría de la fuente.** `--spec` compara los identificadores de esquema y las huellas SHA-256 de las cuatro tablas del plan, y exige los 32 códigos, títulos y vínculos sin duplicados. No verifica de nuevo una página externa ni convierte las asignaciones didácticas en asignaciones oficiales. La matriz independiente de filtros CLI revisa los 59 pares aceptados y sus 549 complementarios, 51 filtros individuales, 118 filtros de estado, 3 entradas desconocidas y 51 proyecciones: 831 casos en total.

**Cambio autorizado por identificador, nunca implícito.** La verificación literal `--spec` debe señalar en la línea 13 que el maestro actual no es el de la publicación. El modo separado `--spec-transition carrier-7-20261213` exige las huellas anterior y nueva, recupera los bytes históricos solo en memoria, verifica los cuatro archivos históricos y los 32 registros, y comprueba que el único cambio sean siete pasos de `visual3d` de falso a verdadero en los IDs declarados. Una ficha adicional, un valor numérico en vez de un booleano o un cambio de pinout no son aceptables. Ninguna evidencia visual se infiere del JSON: el informe marca `nativeFrame: pending` y el cotejo de capturas se hace por separado. No se corrige el SHA-256 del plan para forzar coincidencia.

## Qué falta demostrar por práctica · 14 de diciembre de 2026

El inventario y el circuito miden cosas distintas. `lab_exchange.py bom --practice 8 --details --verify-sources` permite revisar una lista y la huella de su guía. Los identificadores se resuelven en [tec_labs_catalog.cpp](../src/electronics/tec_labs_catalog.cpp). Una evaluación grabada del circuito de ejemplo no acredita que se pueda montar, medir, guardar y volver a abrir desde la mesa vacía. Se conserva el árbol de datos original, sin cambiar cantidades ausentes por uno.

| EL2110 | Renglones / cantidad ausente | Casos nativos disponibles (sufijo de `labN_`) | Comprobación pendiente en un montaje manual |
| --- | ---: | --- | --- |
| P1 | 8 / 7 | ohm_dci | Comparar la corriente que entrega la fuente con la lectura en serie y con las corrientes de rama. |
| P2 | 14 / 2 | single_dci, single_dcv, resistors_loading | Repetir la lectura al conectar el instrumento y registrar la variación por carga. |
| P3 | 7 / 6 | kvl_kcl_series, kcl_parallel, fault_ammeter | Verificar signos de corriente, suma de tensiones y la conexión incorrecta del amperímetro. |
| P4 | 8 / 2 | wheatstone, superposition | Ajustar el puente hasta el equilibrio y cotejar la superposición con la respuesta completa. |
| P5 | 5 / 2 | ac_kvl_kcl | Verificar fasores y separar eficaz, pico y pico a pico. |
| P6 | 4 / 3 | scope_dc_ac_tr | Cambiar acoplamiento, base de tiempo y disparo y observar la respuesta. |
| P7 | 6 / 2 | divider_400, divider_800, xy_guide, xy_diode | Confirmar ejes y polaridad del trazado XY. En los dos divisores, contrastar los 9,41 Vpp del caso del generador con los 10 Vpp esperados. |
| P8 | 6 / 4 | rc_math, rc_math_b | Contrastar cursores sobre Math, no sobre CH1, y verificar exportaciones PNG y CSV de ambas partes. |
| P9 | 16 / 1 | pot_resistance, led_fuse_protection, scope_divider, scope_diode_xy | Medir el potenciómetro, comprobar la protección y la polaridad del 1N4001G. |
| P10 | 7 / 3 | bridge_rectifier, bridge_rectifier_5k | Comparar el rizado con cargas de 1 y 5 kΩ; verificar las cuatro polaridades y la referencia 1N4004. |

**P7: dos discrepancias esperadas.** En el corte de las 07:47 UTC, [la prueba de currículo](../tests/tec_curriculum_tests.cpp) exigía que a los dos divisores les faltara un criterio por diferencia entre los generadores de la guía y el modelo. Una prueba de regresión que confirme ese desacuerdo no equivale a aprobar los dos montajes.

**P8: criterio físico.** La guía (pp. 1 y 4–7) indica 1 kΩ y 10 nF. A 10 kHz son 100 µs por ciclo. Para dos ciclos hacen falta al menos 200 µs en pantalla: 20 µs/div si son diez divisiones. Los dos canales se ajustan a 5 V/div y acoplamiento AC. En A, 10 V **pico** en CH1 corresponden a 20 Vpp; medir CH1 − CH2. En B se piden 10 V **pico a pico**, aislamiento de tierras, CH2 invertido y CH1 + CH2. No aplicar dos veces la inversión si se trabaja con las muestras ya presentadas. Registrar por separado periodo y excursión vertical de la traza matemática.

**Otros frentes docentes.** La lista EL3307 tiene otros 22 renglones. Su existencia no prueba una práctica de lógica digital. La evaluación final requiere además un montaje completo de LM3914, periféricos Arduino, respuesta de control y lógica digital, bancos de Física II y III y dos recorridos independientes (aprendizaje con ayuda y examen sin revelar respuestas). La [revisión de referencias de la BOM](BOM-Recursos-Drive-TEC.md) distingue identificadores observados de modelos de fabricante.

### Qué significa un resultado de curso

El catálogo nativo distingue los 24 montajes de EL2110 (23 ejercicios y un proyecto) y 38 experimentos adicionales. Entre estos últimos, 27 tienen criterios de banco y 11 dependen de paneles específicos: Gray, multiplicador, Arduino, RISC-V, AM, QPSK, carta de Smith, dos de control, Verilog y PPG. Un cálculo MNA satisfactorio no demuestra que un programa haya movido los servos, que un mensaje haya llegado a la pantalla o que el ejercicio esté resuelto. Las entradas sin rúbrica del banco quedan **sin evaluar**, no aprobadas por 0/0.

En las rúbricas adicionales, una lectura ausente se representa por `null`, nunca por cero. Se comprueban el resultado del solucionador, los instrumentos y la magnitud. La atenuación de un filtro no es medible sin señal de entrada, un CH2 desconectado no representa una salida nula y la potencia de R2 no sustituye a la de una carga retirada. [Pruebas de regresión](../tests/tec_curriculum_tests.cpp).

#### Denominadores de la evaluación del 15 de diciembre

| Fuente | Qué cuenta | Resultado del corte y límite |
| --- | --- | --- |
| *Evaluación del emulador*, pp. 3–4 | 27 cursos o áreas con calificación orientativa | 4 con buena base, 15 parciales, 7 insuficientes y 1 condicionado al proyecto final. No es una suite ni una calificación oficial. |
| [Casos Plan 809, corte 013342](../evidencias/expansion_tec/plan_integral/evaluacion-tec-integrado-20261216-013342/externo-plan809_course_results.json) | 51 filas: 46 casos ejecutados y 5 fuera de alcance | 44/46 pasan; fallan TRMS de EL-5409 y fotovoltaica de EL-5854. Una fila puede agrupar criterios, usar un preset o simular instrumentos; no acredita toda su guía, incluido el montaje físico. |
| [Casos EL-2110 desde mesa vacía, corte 013342](../evidencias/expansion_tec/plan_integral/evaluacion-tec-integrado-20261216-013342/externo-el2110_empty_bench_results.json) | 26 casos de las diez guías y 2 del proyecto LM3914 | Guías: 22/26 pasan. Proyecto: 1/2 pasa. Total: 23/28; no son 23 guías. Las guías 2–8 pasan todas sus muestras seleccionadas; ninguna queda certificada de principio a fin por este informe. |
| *Evaluación del emulador*, pp. 21–23 | 98 objetivos CTest registrados en la auditoría histórica | 29 de 30 ejecutados pasan, uno agota el tiempo y 68 no se ejecutan. No sumar estos objetivos con filas de sus informes ni extrapolarlos al registro de una compilación posterior. |

El informe Plan 809 enlaza por código 22 de las categorías nombradas en el PDF; las tres identidades de electivas del informe (`EL-5807`, `EL-5854`, `VFCI`) corresponden a una sola categoría de la evaluación. EL-2110 tiene informe aparte. EL-1200, EL-2111 y EL-3215 no tienen filas en estos dos informes. Que exista una fila positiva no amplía el resultado a un curso ni a todos sus incisos.

En las guías de EL-2110 quedaron cuatro filas en fallo: barrido de 100 Ω de P1, dos operaciones de P9 y comparación de rizado entre 1 y 5 kΩ de P10. En P1 la pendiente registrada concuerda, pero no pasó el criterio compuesto que también exige los seis puntos. P8 A valida la cadena CSV y la diferencia de canales; P8 B escribe el CSV y valida la amplitud matemática, sin reimportar el archivo. Ninguna de las dos filas comprueba Excel ni un gráfico externo. P10 no informa un cotejo ngspice en este corte.

**EL-5854, alcance de la fila fotovoltaica.** El [reporte posterior](../evidencias/trazabilidad_curricular/plan809_course_results.json) registra 46 de 46 casos ejecutados (más cinco filas fuera de alcance), incluido 1/1 para `electiva_pv_iv_mpp`. Su referencia `Guías Semanales/W1 Orientation.pdf` (hoja 1, SHA-256 `740d2e8029b7b237f02ba7354629fcc13332bdd526726843b511c9b28f4436b9`) identifica el curso, no prescribe ese barrido. El criterio ejecutado mide una sola tensión virtual de 16,5–25 V con carga fija nominal de 20 Ω; no usa instrumentos físicos ni demuestra curvas I–V/P–V, MPP, Voc/Isc o respuesta a cambios de irradiancia y temperatura. Se aclaró el rótulo de la prueba en la fuente; los reportes históricos conservan lo que emitió el binario de su corte.

**EL-5807, qué cubre Tarea 1.** La hoja 1 de `VLSI/Tareas y Prácticas/Tarea_1.pdf` (SHA-256 `f4d2f33e22d587e2a8b7dabfc093f673e6c0193bc4b1e059603ec4f7681ddeda`) pide en 3(a–d) esquemas a nivel transistor de NAND3, OR3, MUX4 y AOI 2-1; el punto 4 pide sus diagramas físicos de palitos. En el mismo reporte, el inversor 8/8, NAND2 4/4 y el caso GDSII/DRC/LVS más Deal–Grove 1/1 son pruebas de modelos propios: no cubren por sí solas esos incisos. Primera comprobación pendiente, anclada al punto 3(a): armar la NAND de seis transistores y verificar las ocho combinaciones, con salida baja sólo para `111`. La mutación que fija la tercera entrada a 1 debe fallar para `110`. Para el punto 4, exigir además el diagrama de esa misma celda y cotejar sus redes contra el esquema. No se ejecutó esa comprobación en este corte.

#### Piloto documental de materiales: densidad del IPA

`python -B tools/validate_catalog_v4.py --material-tds` coteja una sola propiedad con la [ficha oficial del IPA líquido MG 824, Ver. 3.04, p. 2](https://mgchemicals.com/downloads/tds/tds-824-l.pdf#page=2). Usa el PDF local de huella exacta, verifica la página y la condición ASTM D4052 a 20 °C, y compara 785,5 kg/m³ del modelo con el intervalo documental 785–786 kg/m³. Para 1 mL da 0,7855 g. No mide densidad, volatilidad ni permitividad en el banco. Este piloto es separado: no modifica las 43 comprobaciones SI acotadas y 4 fichas de catálogo, ni afirma verificación completa por fabricante.

- **Soldadura Sn63/Pb37:** el PDF cotejado es MG 488x Ver. 1.03 aunque su nombre local diga Sn60. La p. 2 distingue valores típicos bibliográficos de 26 °C y punto eutéctico; no atribuirles otra serie o un ensayo de lote.
- **Epoxi MG 8332:** la p. 2 declara densidad de la mezcla y rigidez dieléctrica después del curado. Falta comprobar esas condiciones en el modelo; no inferir conductividad térmica.
- **Flux MG 835:** la p. 1 declara 900 kg/m³ para el líquido, frente a 1.070 kg/m³ del valor nominal del catálogo. Queda pendiente precisar el estado y corregir la discrepancia, no aprobarlo.

Para incorporar campos estructurados al catálogo se requiere una revisión de materiales publicada con su propio SHA-256. La línea 14 de la especificación tiene la huella literal de la revisión 4.0.1; el piloto no cambia el archivo ni relaja esa comparación.

### Rúbrica de captura P8

En `python -B tools/tec_v3/lab_exchange.py model workbench <archivo.json>`, utilice `mode: "el2110_scope_math"`, `part: "A"` o `"B"`, y `capture` como el objeto de salida completo de `lab_cli --state-in … --out -`. No se usa una imagen ni un nombre de práctica como prueba de conexión. Seleccione explícitamente `cursor_source: "MATH"` y `cursor_mode: "BOTH"`, mida un período con los cursores verticales y sitúe los horizontales sobre los extremos de Math. Las capturas antiguas sin fuente ni unidad no sirven para acreditar los cursores.

- `feedback: "learn"` entrega diagnóstico por criterio, guía por SHA-256 y valores nominales procedentes de la BOM. Con `x = 2πfRC`, en A la ganancia CH2/CH1 es `1/√(1+x²)`, la fase `−atan(x)` y la amplitud de Math es `Vpp1·x/√(1+x²)`. En B la ganancia es `1/x`, la fase −90° y la amplitud de Math es `Vpp1·√(1+1/x²)`.
- `feedback: "exam"` oculta las soluciones y las pistas y muestra el recuento. No supervisa la identidad ni limita intentos. `ok` indica que se procesó la solicitud; **solo** `passed` indica que la captura cumple los diez controles.
- Se cotejan conexiones declaradas, sondas, escalas, operación, unidad y tiempos; el ajuste senoidal comprueba amplitud y fase de las tres vistas reducidas. Se exige que Math sea coherente muestra a muestra (redondeo de cuatro decimales), en voltios, sin multiplicación en V². La amplitud se toma de `math_span` y su dimensión de `math_unit`, no del nombre de compatibilidad `math_vpp`. Los cursores deben reconstruir los deltas con su escala, incluso si se invierte su orden. Esta prueba no autentica un montaje físico, el búfer completo, la colocación inicial de las pinzas ni las exportaciones PNG/CSV.

**Contraste nativo del 14 de diciembre de 2026.** Ejecutable `build/lab_cli.exe` (última escritura 07:52:48 UTC; verificación a las 07:53 UTC), SHA-256 verificado antes y después de las ocho adquisiciones: `c985cf00a73bf040c5e521b4b733ecdd7398d31f32bea87f069a6b2b4c39de1a`. Se tomaron los estados `*.entrada.json` de [corte-01](../evidencias/expansion_tec/plan_v4_persistente/practicas/p8-cursores-math/corte-01/). En las entradas de prueba, sin cambiar los originales, se activaron los cursores en modo BOTH y se indicó la fuente de la tabla; solo para el producto se cambió además `math_mode` a 3. Se invocó `--state-in <estado> --out -` y se entregó la salida a `lab_exchange.model_action("workbench", …)` con la parte de la guía correspondiente.

| Estado | Fuente y operación | Δt | Δ vertical | Controles | SHA-256 de la salida (prefijo) |
| --- | --- | ---: | ---: | ---: | --- |
| A-2 | MATH, resta | 100 µs | 10,546875 V | 10/10 | `a909f32326fd` |
| A-2-inverso | MATH, resta | 100 µs | −10,546875 V | 10/10 | `6a1a9313cc4f` |
| A-5 | MATH, resta | 100 µs | 10,546875 V | 10/10 | `5f782c896e54` |
| B-10 | MATH, suma | 100 µs | 18,828125 V | 10/10 | `4d02fac8a31b` |
| A-5 | CH1, resta | 100 µs | 10,546875 V | 8/10 | `2647dec969cf` |
| A-2 | MATH, producto | 100 µs | no aplicable en V | 5/10 | `881ec529f3d6` |
| A-base | MATH, resta | 80 µs | 10 V | 8/10 | `16143975c0c8` |
| B-base | MATH, suma | 80 µs | 10 V | 8/10 | `5e0b469250c7` |

Los primeros cuatro casos cumplen la rúbrica. Los cuatro controles negativos fallan como corresponde: CH1 reproduce la misma cifra por coincidencia de escalas, pero no mide la traza pedida; la multiplicación comunica `math_unit="V2"` y `cursor_dv=null`; los estados base no cubren el período con los cursores. Las seis salidas históricas, sin las nuevas claves, no acreditan la práctica. Los prefijos son del flujo de salida del ejecutable de este corte, no de archivos históricos reemplazados ni de capturas de pantalla.

### Proyecto 1: contraste del voltímetro de barra

La evaluación histórica de `proyecto1_lm3914` indicaba 5/5 para el modelo calibrado de 10 V. Eso no acredita un divisor real sin ajustar. El auditor `model workbench` acepta `mode: "el2110_lm3914"` y `state` con el estado nativo del proyecto, **no** con la salida de las mediciones. Identifica tres resistencias por conectividad, comprueba ambos retornos, DMM, polaridad del condensador y los cinco terminales agregados del modelo. Una pieza omitida, un cable de retorno ausente o una resistencia sin valor real no se reemplazan por valores por defecto.

Según [TI LM3914, SNVS761B](https://www.ti.com/lit/ds/symlink/lm3914.pdf), pp. 3, 4 y 9, el término de ajuste y la carga de la escalera interna importan si RHI se conecta a REF OUT, con RLO a masa:

- `Vref = Vbg·(1 + R2/R1) + Iadj·R2`. Con 1 210 Ω y 8 470 Ω, 1,25 V e Iadj nula dan 10 V ideales. Con 1,28 V y 75 µA típicos, el divisor pediría **10,87525 V**. A 12 V de alimentación hay 10,5 V disponibles en la región especificada, un déficit de **0,37525 V**. Es una demanda teórica fuera de margen, no una tensión predicha ni medida.
- Dentro de la región de trabajo, `ILED ≈ 10·(Vbg/R1 + Vref/Rescalera)` con 12 kΩ típicos. Fuera de margen no se informa un número de LEDs ni corriente estimada. La combinación de alta demanda es una prueba de sensibilidad, no una predicción garantizada.
- El resultado separa la continuidad del modelo de la validez eléctrica. La plantilla no representa los diez LED como diez redes independientes. Para cerrar la práctica faltan conexiones discretas, tolerancias y barrido con medidas por salida, temperatura e informe del montaje desde cero.

**Control negativo sobre el estado guardado.** El archivo de ensayo `build/test-results/guia-el2110/proyecto1_lm3914.json` cumple el cableado de los cinco terminales agregados. Diez ensayos, cada uno omitiendo por separado uno de sus cinco componentes o uno de los cinco cables, se rechazaron. No se ejecutó el proyecto con un LM3914 físico.

**Rúbrica nativa: 14 de diciembre de 2026, 08:18 UTC.** `evaluateTecLab` usa las redes de la placa y el punto DC de `solveBench`. Distingue el voltaje de CH2 antes de los 39 kΩ del que llega al pin SIG tras la carga modelada de 10 MΩ: a 5,5 V ideales se esperan aproximadamente 5,479 V en SIG. El voltaje de alimentación se toma entre V+ y GND del componente. La lectura del GDM se contrasta con CH2, no reemplaza a SIG. Los nodos ausentes y las capturas que contradicen el montaje no puntúan. La tensión de referencia sigue siendo un cálculo de divisor, no una salida de referencia activa en la matriz eléctrica.

- El montaje simulado con CH1 y la variante con una batería de 12 V en lugar de CH1 pasan el criterio de barra. Con 9 V no se concede regulación ni se predicen cinco LED encendidos. La batería invertida, la batería en paralelo con CH1, CH2 sin retorno y un límite de 20 mA para los cinco sumideros fallan. Una punta de medida puede tocar una patilla expuesta, pero dos terminales insertados no ocupan el mismo agujero.
- La rúbrica admite invertir y renombrar una resistencia con el mismo cableado. Si R2 baja a 6050 Ω, la referencia nominal calculada pasa a 7,5 V: la calibración no la devuelve automáticamente a 10 V. Los diez casos de pieza/cable ausente también se ensayan contra una captura nominal anterior.
- El auditor Python reconoce la alimentación alternativa, pero sin medición en carga solo informa el voltaje en vacío como cota superior. `python -B -X utf8 -m unittest test_workbench_measurements` con `PYTHONPATH=tools/tec_v3;tests/tec_v3`: 31/31. Ejecución directa de `build/tec_labs_catalog_tests.exe` (SHA-256 `AE850CFBC4B2550D…`): **318/318** para el conjunto, no para este proyecto aislado.

### Diseño lógico: contador Gray de tres bits

En la simulación, la entrada Q0 sigue en `H:4:10`, pero la XOR recibe esa señal y un cero lógico en vez de mantener una salida alta enfrentada a otro controlador. La salida tiene su propia fila 12, compartida por la resistencia, la punta del GDM y la sonda de CH1. Un puente une los retornos de ambos lados de la placa.

A las 08:19 UTC, `build/tec_curriculum_tests.exe` (SHA-256 `1BE8FD92280BC2F7…`) pasó **196/196** comprobaciones. `DigitalCircuit::grayCounter(3)` alimentó la simulación eléctrica desde el reinicio hasta volver a cero: `000 → 001 → 011 → 010 → 110 → 111 → 101 → 100 → 000`. En cada estado se comprobó la corriente de los tres LED: entre 5 y 12 mA para un uno y menos de 1 µA en valor absoluto para un cero. La corriente del controlador de Q0 permaneció por debajo de 10 µA en valor absoluto. No se ensayaron en esta prueba el hardware físico, los botones de la aplicación ni la persistencia de la secuencia.

### Diseño lógico P2: observación de mandos de servo

El objetivo es distinguir la tensión instantánea de mando, el equivalente DC del pin y la tensión resuelta en la red. La prueba en `arduino_uno_tests` está diseñada para comparar los pines D3, D5, D6 y D9 en tres tramas y comprobar el retorno a PWM normal y el radar en D9. La interfaz prevista entre `ArduinoUno::toJson()` y `LabBridge::arduinoStateMap()` expone, para cada pin de servo del modelo didáctico, `servoFrameUs`, `servoPulseUs` y `servoCommandV`. No cambian el acoplamiento DC de la placa ni acreditan una captura del GDS. El camino `--avr-hex` no sintetiza estos pulsos.

El perfil didáctico utiliza pulsos de 1 a 2 ms en tramas de 20 ms. La [biblioteca Servo de Arduino](https://github.com/arduino-libraries/Servo/blob/master/src/Servo.h) especifica un intervalo mínimo de refresco de 20 ms y límites predeterminados distintos (544 a 2400 µs). No se acredita aquí equivalencia con la biblioteca completa, las interrupciones del AVR, la carga mecánica ni cuatro servos físicos. En la plantilla aún faltan los conductores D2, D3, D5, D6 y D9 para llevar las señales a la placa de pruebas.

## Límites de compatibilidad

La [verificación de los proyectos de origen](TEC-v3-Verificacion-Piloto.md) distingue los ensayos de control de la equivalencia del proyecto completo. Estos son los pendientes de ese informe, no resultados de una nueva ejecución en las aplicaciones de origen:

| Formato | Qué se puede inspeccionar o ensayar | Qué falta para comparar el proyecto real |
| --- | --- | --- |
| Multisim MS14 | Contenedores, dispositivos proyectados y divisor de control | Resolver los componentes opacos y terminales de las redes reales. Verificar corrientes y voltajes nodo a nodo antes de atribuir paridad. |
| Proteus PDS | Registros, cableado y simulación exploratoria de lógica | Resolver 19 controles y tres relojes sin fuente explícita mediante la red de origen. El modo verificado no debe deducirlos de etiquetas. |
| Simulink SLX | [Recuperación del workspace](TEC-Simulink-Workspace-Original.md): seis modelos con parámetros en los bloques y tres con variables originales, cotejados con SciPy | Comparar las mismas señales con Simulink original y documentar las diferencias. SciPy no prueba la equivalencia del entorno completo. |
| Fusion F3D | Contenedor y relaciones de sus miembros | Recuperar geometría y restricciones, editar un cuerpo y comparar dimensiones tras reimportar. Una malla de vista previa no demuestra edición paramétrica. |

Tampoco se acreditan síntesis de bitstreams FPGA, ejecución de proyectos PLC industriales, modelado volumétrico electromagnético general, una cadena completa de diseño de chips, ni intervenciones físicas arbitrarias con cada herramienta del banco 3D. Los casos biomédicos son ejercicios educativos de señales.

## Reproducción desde la raíz compartida

```powershell
python -B tools/validate_catalog_v4.py --spec --json
.\build\lab_cli.exe --v4-plan809
.\build\lab_cli.exe --tec-software
.\build\master_catalog_multidomain_v4_tests.exe
python -B -c "from tools.tec_v3.catalog_expansion import load,report; d=load(); print({i:report(d,section=i)['coverage'] for i in (1,24,25,27)})"
```

La consulta de software de la CLI describe adaptadores operativos, no los 18 objetivos del §24. En la revisión de catálogo ampliada se ejecutaron 165 comprobaciones nativas de catálogo y 89 de solvers avanzados, sin fallos en los binarios identificados en la evidencia. Son resultados de esos ejecutables, no de cualquier recompilación posterior. Se comprobó además en memoria que el validador rechazara códigos de curso o laboratorio repetidos, enlaces duplicados, una relación unilateral y una referencia obsoleta a FI-2101. Para certificar una entrega hay que repetir las pruebas sobre la misma compilación final y contrastar los resultados de interacción y regresión visual.

La transición carrier-7-20261213 corresponde al catálogo histórico y debe rechazar una huella de destino distinta. Para el maestro observado en la segunda tanda (prefijo SHA-256 0B00D434), el modo --spec valida 626 de 637 capas declaradas y 11 excepciones registradas. No prueba por sí solo medición física, geometría por referencia ni paridad externa.
