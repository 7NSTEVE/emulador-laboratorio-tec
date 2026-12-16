# Plan integral de cierre del laboratorio TEC

Fecha inicial: 2026-12-14. Registro de los 42 ítems y las 20 fuentes de la auditoría recibida. No reemplaza los planes técnicos ni presume que sus cifras históricas sigan vigentes.

**Corte: 14 de diciembre de 2026, 11:12:23 UTC.** La revisión `3AA9B06E…` superó los 72 objetivos seleccionados de los 74 registrados. El portable de esa misma revisión arrancó fuera del repositorio. Siguen pendientes la paridad del firmware, la entrada directa del sistema operativo y la prueba de rendimiento en la laptop.

## Criterios de cierre

- Consumidor real en el árbol canónico: Qt, CLI, MCP o herramienta manual documentada. Sin ramas, copias ni implementaciones paralelas; coordinar archivos compartidos.
- Registrar huellas, comandos, resultados y evidencia. Ejecutar una sola compilación y un solo pase Qt a la vez, sin controlar el escritorio del usuario.
- No equiparar modelo genérico, render y paridad comercial. En contacto directo: metal con metal en la patilla correcta, mismo nodo eléctrico, rechazo del aislante y retiro.
- Validar la distribución en una ubicación aislada y cotejar las 20 fuentes antes del cierre.

## Compilación de partida

E83A3848… / escena 29F452D7…: 4/4 CTest selectivos, 38/38 de encaje y 61/61 de taller, tanto en calidad Alta como en Ligera. [Pruebas y huellas](../evidencias/expansion_tec/plan_v4_20261213/fotorrealismo-v4/contacto-20261214-064745/evidencias-sha256.json). No equivale a la suite integral. En ese momento, el portable aún correspondía a `DB871C63…`.

## Núcleo

| ID | Requisito | Estado y alcance |
| --- | --- | --- |
| 01 | Mediciones MNA | Parcial: el motor pasó de 247/247 a 264/264 comprobaciones en dos revisiones distintas. No son 264 circuitos ni mediciones en equipos físicos. |
| 02 | Cursores Math | Parcial: en el panel 3D del GDS se movieron pares de cursores, se midió sobre Math y se cerraron los cursores sin perder la operación. No se probó cada combinación de modos. |
| 03 | Unidades V² | Parcial: el producto de canales mostró ΔY = −8 V²; no se acepta como Vpp en P8. Se distingue de suma y resta en voltios. |
| 04 | Referencia GND/0 | Parcial: con GND y 0 separados se midieron 0,400000 V; con puente explícito, 0,666667 V en ambos sentidos. Se comprobó en DC, AC y SPICE. |
| 05 | Terminales omitidos | Parcial: contactos c/d, 80/80 inválidos rechazados y 11/11 válidos aceptados. Se recuperaron 24 patillas y 8 nodos del filtro pasabajas de MS14. Otros formatos siguen pendientes. |
| 06 | Corriente total | Parcial: P1 rechazó un desvío de 18 mA; P3, una derivación de 10 mA aun con las cuatro lecturas originales correctas. La prueba incluye la carga del voltímetro. |

## Flujo del laboratorio

| ID | Requisito | Estado y alcance |
| --- | --- | --- |
| 07 | Autoarmado 2D → 3D | Parcial: el editor alcanzó 99/99 en Qt, incluidas la mesa vacía y las prácticas guiadas. No demuestra el autoarmado de un circuito arbitrario. |
| 08 | Sincronización 3D → 2D | Parcial: condensador polarizado, puente de Wheatstone y ramas resistivas. Se comprobaron los ocho terminales del montaje con R3 invertida y la correspondencia de las etiquetas con los contactos físicos. |
| 09 | Deshacer y rehacer | Parcial: deshacer y rehacer restituyeron el estado guardado tras cambiar de proyecto. Se rechazó una huella inválida sin alterar el montaje. |
| 10 | Persistencia completa | Parcial: se abrieron en procesos nuevos un condensador polarizado, un LED y una resistencia sin dibujo 2D. La reapertura de Ramas R se probó en el editor, no en otro proceso. |
| 11 | Circuitos arbitrarios | Pendiente de cotejo y cierre. |
| 12 | Contacto real de instrumentos | Parcial: 61/61 en encaje, incluidas las puntas del GDM y del GDS y las pinzas sobre dos diodos. Faltan otras fuentes de señal y encapsulados. |

## Fotorrealismo y rendimiento

| ID | Requisito | Estado y alcance |
| --- | --- | --- |
| 13 | Cuatro instrumentos principales | Parcial: 159/159 comprobaciones de interfaz en Qt, incluidos el retorno de OUT2 del Hantek y el menú Math del GDS. No demuestra paridad del firmware ni del hardware. |
| 14 | Protoboard | Parcial: 1764/1764 orificios abiertos en el nivel de detalle ensayado. No prueba la legibilidad en todo equipo. |
| 15 | Componentes y encapsulados | Parcial: se probó la inserción de LED, LED RGB y encapsulados DIP, además del levantamiento de terminales de LED y DIP. Faltan otros encapsulados. |
| 16 | Cables y colisiones | Parcial: puentes Dupont, separación de fundas y dos montajes precargados de P9. Esto no acredita una sesión completa de cableado manual de P4 o P9. |
| 17 | Interfaz y legibilidad | Parcial: taller en calidad Ligera a 1280 × 720, 32/32 comprobaciones. Falta acreditar la legibilidad general de las carátulas. |
| 18 | Rendimiento sin pérdida visual | Pendiente: se identificó la GPU activa del escritorio en una sola ejecución. No hay comparación reproducible de calidad y fluidez en la laptop. |

## Prácticas TEC

| ID | Requisito | Estado y alcance |
| --- | --- | --- |
| 19 | Laboratorios desde mesa vacía | Parcial: el editor partió de la mesa vacía en el escenario 12. No demuestra que se pueda montar cada práctica desde cero. |
| 20 | Proyecto LM3914 | Parcial: [proyecto LM3914](TEC-Catalogo-Verificacion-Dominios.md). Se comprobaron el punto de operación en continua y la alimentación alternativa; la referencia y los LED siguen siendo cálculos del macromodelo. |
| 21 | Arduino y periféricos | Parcial: 107/107 pruebas nativas y 8/8 en Qt en el corte A1292C72; 9/9 en Qt con selector P2. El perfil original se probó sin señales y la extensión, con estímulos prefijados. Falta el montaje eléctrico completo. |
| 22 | Control y sistemas digitales | Parcial: [contador Gray de tres bits](TEC-Catalogo-Verificacion-Dominios.md) con corriente de los LED en el ciclo completo. No cubre el control arbitrario. |
| 23 | Física General II y III | Pendiente de cotejo y cierre. |
| 24 | Modos de aprendizaje y examen | Parcial: [ocho casos CLI de P8](TEC-Catalogo-Verificacion-Dominios.md) con controles positivos y negativos. No equivalen a un entorno de examen completo. |

## Interoperabilidad

| ID | Requisito | Estado y alcance |
| --- | --- | --- |
| 25 | Multisim | Parcial: MS14 80/80 en el corte anterior y 24/24 patillas de un archivo real. No se da por resuelta la lista histórica de 52 dispositivos. |
| 26 | Proteus | Parcial: 327/327 patillas inventariadas en dos proyectos Proteus. Los 323 pares candidatos no se conectaron automáticamente. No se validó VSM. |
| 27 | KiCad | Parcial: KiCad 10.0.3 comprobó cuatro exportaciones de R1 con y sin huella, sin errores y con 14 avisos en total. No equivale a verificar todas las patillas o una placa. |
| 28 | Simulink y MATLAB | Parcial: se cotejaron nueve SLX y se probaron las rutas de control y de intercambio. No se acredita equivalencia numérica con Simulink en general. |
| 29 | MCU y FPGA | Pendiente de cotejo y cierre. |
| 30 | Motores externos | Pendiente de cotejo y cierre. |

## Catálogo comercial

| ID | Requisito | Estado y alcance |
| --- | --- | --- |
| 31 | Capas pendientes del catálogo | Parcial: el [catálogo maestro](../data/catalog/master_catalog_v4.json) declara 607/637 capas. Faltan 30 en 12 de las 49 fichas. |
| 32 | Depuración BOM | Parcial: [BOM del TEC](BOM-Recursos-Drive-TEC.md), 12/12 huellas de origen cotejadas y 103 renglones; 33 sin cantidad y 3 sin vínculo inequívoco con el plan. |
| 33 | Validación de referencias | Parcial: dos rectificadores con referencia literal y tres ejemplos de TI sin proveedor confirmado. Sigue abierto el conflicto de identidad de 74LS384N. |
| 34 | Geometría y encapsulados | Parcial: [cinco perfiles de huella](BOM-Recursos-Drive-TEC.md) contrastados con KiCad. No se certificaron las medidas de las piezas ni la fabricación. |
| 35 | Modelos físicos adicionales | Parcial: [familia 74HCT y transiciones de soldaduras](TEC-Expansion-Catalogo-Maestro.md). No cubren el modelo completo de cada pieza. |
| 36 | Paridad comercial por referencia | Pendiente: [459/463 filas con verificación genérica](TEC-Expansion-Catalogo-Maestro.md), cuatro solo especificadas y 0/463 con paridad comercial acreditada. |

## Cierre

| ID | Requisito | Estado y alcance |
| --- | --- | --- |
| 37 | Integración en el repositorio canónico | En curso; sin ramas ni copias. |
| 38 | Regresiones pendientes | Parcial: en 3AA9B06E pasaron [72/72 objetivos en 1012,49 s](../evidencias/expansion_tec/plan_integral/ctest-integrado-20261214-105414/ctest-console.txt), con [código de salida 0 y sin cambios desde la compilación](../evidencias/expansion_tec/plan_integral/ctest-integrado-20261214-105414/verificacion.json). Se excluyeron `gds_parity_tests` y `lab3d_external_os_input_tests`. |
| 39 | Portable actualizado | Verificado en 3AA9B06E: [paquete de las 11:11:23](../evidencias/expansion_tec/plan_integral/portable-20261214-111123/portable.log), 1541 archivos y 175 017 786 bytes, con `ngspice.dll` y sin el corpus del TEC. Arrancaron la CLI, la interfaz gráfica y el laboratorio 3D en una carpeta limpia. Coincidieron [las seis huellas](../evidencias/expansion_tec/plan_integral/portable-20261214-111123/huellas.json) por pares: `lab_3d.exe`, `lab_scene.glb` y `Medir-laptop.cmd`. Incluir el script no acredita la prueba en la laptop. |
| 40 | Pruebas en equipo real | Pendiente: la prueba en una RX 9060 XT de escritorio no verifica el portable en la laptop ni sustituye una comparación con instrumentos físicos. |
| 41 | Actualizar veinte documentos | En curso: los documentos enlazados se cotejaron para este corte. Falta verificar en conjunto las veinte fuentes. |
| 42 | Auditoría final | Pendiente: no se ha acreditado un cierre conjunto de los 42 requisitos en una única revisión. |

Los avances se integran en [PROGRESS.md](../PROGRESS.md); los resultados y sus límites, en [TEST_RESULTS.md](../TEST_RESULTS.md).

## Avances posteriores a A1292C72

Los encabezados identifican las revisiones del ejecutable 3D. Las horas son UTC y las huellas abreviadas son prefijos SHA-256. Las cifras de cada prueba son independientes: no se suman entre revisiones.

### Pruebas dirigidas

- **7CBB9B07, 10:12:36.** [4/4 objetivos](../evidencias/expansion_tec/plan_integral/ctest-dirigido-20261214-101236/ctest-console.txt) ([verificación](../evidencias/expansion_tec/plan_integral/ctest-dirigido-20261214-101236/verificacion.json), registro `D3A02C1D07C0…`). Pasaron [49/49 comprobaciones de encaje](../evidencias/expansion_tec/plan_integral/ctest-dirigido-20261214-101236/ui-fit-report.json): en P9 se comprobaron las empuñaduras y las pinzas de retorno del GDS en el divisor y el montaje XY con diodo, ambos precargados. El catálogo de prácticas registró 353/353 aserciones. En P8 no se sustituyen las muestras ausentes por un Vpp anterior; en P10, el recorte en CH1 a 2 V/div desapareció al volver a 5 V/div.
- **519DCEC3, 10:19:25.** [6/6 objetivos](../evidencias/expansion_tec/plan_integral/ctest-dirigido-20261214-101925/ctest-console.txt) ([verificación](../evidencias/expansion_tec/plan_integral/ctest-dirigido-20261214-101925/verificacion.json), registro `406E7AD21FE0…`). Las **14 899/14 899** comprobaciones son del conjunto de recepción de la protoboard, no de 14 899 circuitos. En la [prueba del editor (94/94)](../evidencias/expansion_tec/plan_integral/ctest-dirigido-20261214-101925/ui_test_report.json), Ramas R rechazó la bifurcación estándar, propuso la alternativa de seis pines y cuatro cables y comprobó una separación mínima de 0,488 mm entre fundas en 58 perfiles.
- **FC257276, compilación de las 10:29:38.** El [registro del motor](../evidencias/expansion_tec/plan_integral/estabilizacion-20261214-102938/build.log) (`8160384FDB76…`, línea 336) muestra **264/264**. A las 10:31:12 pasaron [5/5 objetivos](../evidencias/expansion_tec/plan_integral/ctest-dirigido-20261214-103112/ctest-console.txt) ([verificación](../evidencias/expansion_tec/plan_integral/ctest-dirigido-20261214-103112/verificacion.json), registro `42A4A9475E6B…`). El catálogo obtuvo **361/361**, con ocho comprobaciones de P3: se contrastó la corriente de la fuente con las cargas, incluido el voltímetro, y se rechazaron datos ausentes o sin convergencia.
- **SLX en FC257276.** El control SLX/MATLAB registró **108/108** y la interoperabilidad V3 **116/116**. Son conjuntos diferentes. Se rechazaron puertos incorrectos, identificadores repetidos y señales con varios controladores. En los **9/9 modelos** cotejados se conservaron 158 conexiones dirigidas, 112 señales de salida distintas y 270 asociaciones de terminales después de expandir los subsistemas. Son recuentos de la representación interna, no etiquetas XML sin procesar ni resultados certificados por MATLAB.

Los tres archivos de CTest conservan las listas de objetivos y sus resultados, no cada aserción. Los totales internos de 353, 14 899, 361, 108 y 116 proceden de la salida detallada observada durante las ejecuciones. La comparación independiente de los XML de los nueve modelos SLX se hizo en memoria, sin informe separado.

### Contactos, cursores y esquemas

- **AA6F88FA.** [57/57 en encaje](../evidencias/expansion_tec/plan_integral/acoples-fit-20261214-102253-aa6f88fa/ui_test_report.json) ([18 archivos cotejados](../evidencias/expansion_tec/plan_integral/acoples-fit-20261214-102253-aa6f88fa/validacion.json)). Con el 1N4148 de vidrio y el 1N4004 de resina se verificaron el contacto sobre metal, el rechazo del aislante y la retirada. En el GDS pasaron [4/4 pruebas del panel](../evidencias/expansion_tec/plan_integral/gds-cursores-panel-20261214-102403-aa6f88fa/ui_test_report.json) (`9D9767D107D8…`, [huellas](../evidencias/expansion_tec/plan_integral/gds-cursores-panel-20261214-102403-aa6f88fa/huellas-despues.json)): movimiento por pares, Δt = 85 µs y ΔY = −8 V² en el producto Math. Los 117/117 controles alcanzables no demuestran paridad del firmware.
- **92335D7F.** [61/61 en encaje](../evidencias/expansion_tec/plan_integral/acoples-fit-20261214-103555-92335d7f/ui_test_report.json) ([20 archivos cotejados](../evidencias/expansion_tec/plan_integral/acoples-fit-20261214-103555-92335d7f/validacion.json)). Las vistas macro de las mordazas mostraron separaciones de 39,34 y 62,90 píxeles en las dos capturas, no milímetros. El [editor pasó 96/96](../evidencias/expansion_tec/plan_integral/medicion-r-20261214-103631-92335d7f-103959/ui_test_report.json) ([verificación](../evidencias/expansion_tec/plan_integral/medicion-r-20261214-103631-92335d7f-103959/verificacion.json)): se reabrió Ramas R con R3 invertida. Sobre R2, el GDS de 1 MΩ y el GDM de 10 MΩ dieron 2,4984383 V; al invertir las puntas del GDM, −2,4984383 V. Corriente de CH1: 7,5008116 mA.
- **71BEB0B0 y 6618E99E.** Se comprobaron las direcciones impresas al girar CH1 y C1 y los rótulos de las redes del puente ([98/98](../evidencias/expansion_tec/plan_integral/medicion-r-20261214-104406-71beb0b0-104512/ui_test_report.json)). Después se verificó el retorno de R4 sin una derivación falsa en monocromo ([99/99](../evidencias/expansion_tec/plan_integral/medicion-r-20261214-104833-6618e99e-105007/ui_test_report.json), `7F14CE857946…`; [verificación](../evidencias/expansion_tec/plan_integral/medicion-r-20261214-104833-6618e99e-105007/verificacion.json)). Las sesiones fueron independientes y usaron eventos internos de Qt.

### Selector de Arduino P2

En `FC257276…`, [seis llamadas locales por MCP](../evidencias/expansion_tec/plan_integral/p2-mcp-20261214-102938-fc257276-103438/verificacion.json) comprobaron el listado de perfiles, la selección, el rechazo de un identificador desconocido y el regreso a la extensión. En `6618E99E…`, **Digital / MCU → Arduino Uno** pasó [9/9 en la interfaz](../evidencias/expansion_tec/plan_integral/p2-selector-20261214-104809-6618e99e-104927/ui_test_report.json) ([23 huellas estables](../evidencias/expansion_tec/plan_integral/p2-selector-20261214-104809-6618e99e-104927/verificacion.json); [12 archivos cotejados](../evidencias/expansion_tec/plan_integral/p2-selector-20261214-104809-6618e99e-104927/huellas-evidencias.json)).

- [P2 · Código original](../evidencias/expansion_tec/plan_integral/p2-selector-20261214-104809-6618e99e-104927/uno-p2-curso-sin-entradas.png): tras el saludo y diez pasos de 0,1 s, el panel y la LCD indicaron «P2 SIN DATOS / Entrada D8». No aparecieron el puente H ni ángulos de servo sin orden. Es un perfil lógico, no la ejecución del firmware.
- [P2 · Extensión L298N](../evidencias/expansion_tec/plan_integral/p2-selector-20261214-104809-6618e99e-104927/uno-p2-servo-hubs.png): se recuperaron el puente y los brazos. Se probaron los cuatro ejes, 16 intersecciones sobre los brazos, giro y parada, además del regreso al radar. Las entradas se fijaron en la prueba; las celdas D4 y D13 aún mostraban 0,0 V de Thévenin pese al estímulo alto. No se validan como lecturas físicas.

### Escritorio y segunda revisión integrada

La [compilación de las 10:52:18](../evidencias/expansion_tec/plan_integral/estabilizacion-20261214-105218/binarios.json) generó `3AA9B06E3746…`. Se cotejaron 372/372 huellas de [entrada](../evidencias/expansion_tec/plan_integral/estabilizacion-20261214-105218/fuentes-antes.json) y [salida](../evidencias/expansion_tec/plan_integral/estabilizacion-20261214-105218/fuentes-despues.json). En la [prueba de escritorio](../evidencias/expansion_tec/plan_integral/piloto-luid-20261214-105218-3aa9b06e/benchmark-1920x1080-01.json) (`17FF66BD63AE…`), Qt y DXGI identificaron por LUID la **AMD Radeon RX 9060 XT** en D3D11. Fue [una sola ejecución](../evidencias/expansion_tec/plan_integral/piloto-luid-20261214-105218-3aa9b06e/validacion.json) de 90 fotogramas a 1920 × 1080 en calidad Alta, con carga externa no aislada. No mide la GPU integrada ni la laptop.

El [segundo conjunto de 72 objetivos](../evidencias/expansion_tec/plan_integral/ctest-integrado-20261214-105414/ctest-list.txt) seguía en curso al corte de las 10:54:14. Terminó a las 11:11:07 con [72 aprobados y ningún fallo](../evidencias/expansion_tec/plan_integral/ctest-integrado-20261214-105414/LastTest.log) (`9CC0238FC9B4…`). A las 11:12:23 se verificó el portable de esta revisión: ejecutable 3D `3AA9B06E3746…`, escena `29F452D70DA2…` y script de medición `2D3EAA60819F…`. Los resultados del paquete A1292C72 que se detallan a continuación son históricos.

## Corte integrado A1292C72

**Alcance.** El [resumen histórico de 74 objetivos](../evidencias/expansion_tec/plan_integral/ctest-20261214-092632/resumen-derivado-ctest.json) registra 67 aprobados y 7 fallidos. El objetivo de paridad GDS se contó como aprobado entonces, pero omitió la comparación. En la [revisión dirigida 32F82BC6](../evidencias/expansion_tec/plan_integral/ctest-20261214-094015-32f82bc6/LastTest.log) pasaron 10 de 11; la ventana perdió el foco durante la prueba de entrada directa (líneas 396–409). Los resultados de distintas revisiones no se suman.

Entre las 09:49:48 y las 10:06:07, CTest completó los [72 objetivos seleccionados](../evidencias/expansion_tec/plan_integral/ctest-integrado-20261214-094948/ctest-list.txt) con [72 aprobados, 0 fallidos en 978,47 s](../evidencias/expansion_tec/plan_integral/ctest-integrado-20261214-094948/ctest-console.txt). La [verificación final](../evidencias/expansion_tec/plan_integral/ctest-integrado-20261214-094948/verificacion.json) registró código de salida 0 y ningún cambio desde la compilación. Coincidieron las 371 huellas de los inventarios de [entrada](../evidencias/expansion_tec/plan_integral/estabilizacion-20261214-094333/fuentes-antes.json) y [salida](../evidencias/expansion_tec/plan_integral/estabilizacion-20261214-094333/fuentes-despues.json). Al comparar por nombre los 74 objetivos originales con estos 72, faltan exactamente `gds_parity_tests` y `lab3d_external_os_input_tests`. No se verificaron el firmware ni la entrada real del sistema operativo.

### Evidencia del mismo conjunto

Salvo indicación contraria, los números de línea remiten al [registro de CTest archivado](../evidencias/expansion_tec/plan_integral/ctest-integrado-20261214-094948/LastTest.log) (`897EEA8F1AE6…`). Los [binarios](../evidencias/expansion_tec/plan_integral/estabilizacion-20261214-094333/binarios.json) corresponden a la compilación de las 09:43:33: 3D `A1292C725B7B…`, `engine_tests.exe` `7D8F02980B76…`, CLI `783FB3B302D0…` y escena `29F452D70DA2…`.

- **Motor:** 247/247 (línea 276), también en el [registro de compilación](../evidencias/expansion_tec/plan_integral/estabilizacion-20261214-094333/build.log) (líneas 167–170 y 319). Las seis escalas de resistencia del GDM cubrieron 14 casos automáticos y manuales. En circuito abierto, los límites simulados fueron 5,999940 V en escala fija y 5,499994 V en automática. La práctica 1 detectó una derivación de 330 Ω y rechazó el montaje (líneas 1037–1044).
- **Qt:** [159/159 en los paneles](../evidencias/expansion_tec/plan_integral/ctest-integrado-20261214-094948/ui-qt-report.json) y [90/90 en el editor](../evidencias/expansion_tec/plan_integral/ctest-integrado-20261214-094948/schematic-report.json) (líneas 3429–3729 y 3808–3958). El menú Math reprodujo 2,109 Vpp de diferencia, 7,000 Vpp de suma y 3,294 V² de pico a pico para el producto. Los eventos se enviaron a la ventana de Qt, sin usar el ratón del sistema.
- **Puntas y pinzas:** 47/47 en encaje (líneas 4074–4136). También se cotejaron el [informe aislado](../evidencias/expansion_tec/plan_integral/gds-pinzas-fit-20261214-094437-a1292c72/ui_test_report.json) y las [huellas de dos capturas](../evidencias/expansion_tec/plan_integral/gds-pinzas-fit-20261214-094437-a1292c72/huellas-despues.json). El GDM marcó 4,7619 V; con la pinza de retorno colocada primero, el GDS mostró 3,33333 V en CH1. Se comprobó el rechazo del esmalte y del plástico, la retirada y la separación de las fundas en dos posiciones.
- **Arduino e importación:** 107/107 y 84/84, respectivamente (líneas 666 y 1394).
- **Electrónica de potencia:** el convertidor reductor dio 4,75825 V en régimen frente a 4,7619 V ideales; se rechazó la captura con submuestreo a 5 ms/div (líneas 1372–1373 y 2264–2265).

### Verificaciones separadas

- **CLI, 09:49:15:** 77/77 mediante `--state-in` con el ejecutable `783FB3B302D0…`: 34 de resistencia, 31 de diodo y continuidad, 8 de GND/0 y 4 de la práctica 10. Se observó la salida en consola, sin archivo de resultados. Es una prueba distinta de `lab_cli_tests` de CTest y no acredita el tratamiento de un cortocircuito ideal como resistencia cero.
- **UNO, 09:46–09:47:** [8/8 en Qt](../evidencias/expansion_tec/plan_integral/acoples-uno-20261214-094333-a1292c72/ui_test_report.json) con [7/7 archivos cotejados](../evidencias/expansion_tec/plan_integral/acoples-uno-20261214-094333-a1292c72/validacion.json). Se pulsaron los cuatro ejes de los servos y se verificaron 16 intersecciones con sus brazos en la escena. El motor pasó de giro horario al 78 % de ciclo útil a parada. La prueba de P2 usó entradas lógicas prefijadas. La medición con carga en D13 no sustituye la prueba de los cuatro servos cableados.
- **Reapertura en otro proceso:** con `32F82BC6…`, el [condensador polarizado y el LED](../evidencias/expansion_tec/plan_integral/reapertura-20261214-093301-32f82bc6-094054/verificacion.json) conservaron sus estados al deshacer y rehacer. Con `A1292C72…`, el [editor original](../evidencias/expansion_tec/plan_integral/huellas3d-20261214-094437-a1292c72-094515/verificacion.json) (PID 51356) guardó una resistencia sin esquema 2D. Un [proceso nuevo](../evidencias/expansion_tec/plan_integral/reapertura-kicad-20261214-094437-a1292c72-094822/verificacion.json) (PID 24936) la abrió, rechazó un bloque inválido sin cambiar el proyecto y alternó los estados con y sin huella. En cada reapertura coincidieron las cinco comparaciones de estado. Se cotejaron los manifiestos: [12 archivos de la primera reapertura](../evidencias/expansion_tec/plan_integral/reapertura-20261214-093301-32f82bc6-094054/huellas-evidencias.json), [52 del editor](../evidencias/expansion_tec/plan_integral/huellas3d-20261214-094437-a1292c72-094515/huellas-evidencias.json) y [16 de la segunda reapertura](../evidencias/expansion_tec/plan_integral/reapertura-kicad-20261214-094437-a1292c72-094822/huellas-evidencias.json).
- **KiCad:** el [registro de operaciones](../evidencias/expansion_tec/plan_integral/reapertura-kicad-20261214-094437-a1292c72-094822/flujo.json) muestra cuatro exportaciones. [Asignado](../evidencias/expansion_tec/plan_integral/reapertura-kicad-20261214-094437-a1292c72-094822/asignado.kicad_sch) y [deshacer](../evidencias/expansion_tec/plan_integral/reapertura-kicad-20261214-094437-a1292c72-094822/deshacer.kicad_sch) coinciden byte a byte (`F5CEF302A22D…`), con huella axial DIN0414 de paso 15,24 mm. [Sin huella](../evidencias/expansion_tec/plan_integral/reapertura-kicad-20261214-094437-a1292c72-094822/sin-huella.kicad_sch) y [rehacer](../evidencias/expansion_tec/plan_integral/reapertura-kicad-20261214-094437-a1292c72-094822/rehacer.kicad_sch) también coinciden (`709FC5D591BC…`). En CTest, KiCad 10.0.3 verificó **otros** cinco esquemas y dos placas (líneas 2537 y 2791–2800). En una [prueba independiente de las cuatro exportaciones](../evidencias/expansion_tec/plan_integral/kicad-erc-r1-20261214-101414-a1292c72/verificacion.json) (`1D1BF894933C…`) se generaron cuatro listas de conexiones y cuatro informes ERC: 8/8 operaciones correctas, 0 errores y 14 avisos. R1 conservó su valor de 1 kΩ y las conexiones 1 → S32L y 2 → S26L. Ocho avisos correspondieron a etiquetas de un solo pin y seis a bibliotecas. No se verificó una placa con esta prueba.

### Distribución portable

El [registro de empaquetado](../evidencias/expansion_tec/plan_integral/portable-20261214-100720/portable.log) confirma la prueba de arranque de la CLI, la interfaz gráfica y el laboratorio 3D en una carpeta limpia fuera del repositorio. El paquete `dist/Emulador-TEC-EL2110-v4` contiene 1541 archivos (174 817 130 bytes), incluye `ngspice.dll` y no contiene la carpeta de recursos del TEC. Se comprobaron cuatro huellas del catálogo y 14 fichas EL2110 por MCP sin interfaz. Se cotejaron las [cinco huellas del ejecutable 3D y de la escena](../evidencias/expansion_tec/plan_integral/portable-20261214-100720/huellas.json) entre el paquete, la compilación y el GLB canónico. La prueba no midió el rendimiento en la laptop.

## Historial anterior al corte integrado

### Estabilización 1: primer lote integrado

- [Compilación y huellas B307E248…](../evidencias/expansion_tec/plan_integral/estabilizacion-20261214-070909/binarios.json): se recompilaron LabBridgeSchematic y LiveControlServer con dependencias explícitas. La comprobación de compilación validó 89 objetos. Durante la compilación cambió un script no compilado (tec_bom.py); el C++ vigilado y el GLB permanecieron estables.
- [Qt esquemático](../evidencias/expansion_tec/plan_integral/estabilizacion-20261214-070909/schematic/ui_test_report.json): 69/69; cubre el piloto, no cualquier circuito. No se controló el escritorio.
- [Lote P0](../evidencias/expansion_tec/plan_integral/estabilizacion-20261214-070909/ctest-p0.txt): 6/10. Pasaron engine, multiarch BOM, ngspice, V3 dirigida, empaquetado de activos e integración. Lab 10 falló en catálogo y MCP por convergencia; CLI falló en nueve casos H05 con alias de nodos. La prueba de Ninja falló también por un `NameError` y por coincidir con otra compilación del mismo árbol. No atribuir todo el lote a una instantánea inmutable.
- No se ejecutó el encaje GDS en B307: otro proceso ocupó el equipo al finalizar el esquema. Se conservó el portable anterior. Las correcciones siguientes deben validarse con el nuevo hash antes de publicar.

### Verificación por revisión: 14 de diciembre de 2026

Las horas son UTC. Cada fracción cuenta comprobaciones de su propia prueba, no requisitos cerrados. Las huellas que se muestran abreviadas son prefijos SHA-256. Las sesiones de Qt usaron eventos internos; no acreditan pruebas con instrumentos físicos.

#### Motor eléctrico y terminales

La compilación iniciada a las 08:53:33 terminó con código de salida 0. Los dos inventarios de 370 archivos coinciden: [antes](../evidencias/expansion_tec/plan_integral/estabilizacion-20261214-085333/fuentes-antes.json) y [después](../evidencias/expansion_tec/plan_integral/estabilizacion-20261214-085333/fuentes-despues.json). El [registro de compilación](../evidencias/expansion_tec/plan_integral/estabilizacion-20261214-085333/build.log) (`9B57EB3BB737…`, línea 319) muestra **243/243** en el motor. El [manifiesto de binarios](../evidencias/expansion_tec/plan_integral/estabilizacion-20261214-085333/binarios.json) identifica `engine_tests.exe` (`8FE7914A8547…`) y `lab_cli.exe` (`0D5CF6814002…`).

- Líneas 61–62: se rechazaron 80 contactos c/d inválidos sin dejar cambios parciales; se aceptaron 11 casos válidos y se conservaron los terminales opcionales.
- Líneas 70–74 y 166: el montaje con GND separado del nodo 0 dio 0,400000 V. El puente explícito dio 0,666667 V en ambos sentidos. La punta negra del multímetro no crea ese puente.
- Líneas 99–100, 161–169 y 314–317: 360/360 puntos del diodo flotante, con un residuo máximo de corriente de 3,781 pA; diodo en directa, inversa y circuito abierto; resonancia y pérdidas del cristal.

#### Instrumentación y editor

- **Hantek y GDS, 08:36–08:43.** [155/155 en Qt](../evidencias/expansion_tec/plan_integral/hantek-retorno-20261214-083309-46819d2b/ui_test_report.json), binario `46819D2B…`. OUT2 bajó 2 mm y volvió a su posición sin mover OUT1. En el menú Math, la resta dio 2,109 Vpp; la suma, 7,000 Vpp; y el producto, 3,294 V² de pico a pico. La [huella final](../evidencias/expansion_tec/plan_integral/hantek-retorno-20261214-083309-46819d2b/huellas-despues.json) coincide con la [huella inicial del ejecutable](../evidencias/expansion_tec/plan_integral/hantek-retorno-20261214-083309-46819d2b/huellas-antes.json), pero cambiaron dos fuentes y tres objetos de compilación. Se cotejaron el informe y las cinco capturas con huella registrada. No se ensayó aquí el firmware original.
- **Esquemático, 08:45–08:47.** [86/86 en Qt](../evidencias/expansion_tec/plan_integral/persistencia-20261214-084506-03425a7e-084553/ui_test_report.json), binario `03425A7E…`. Se guardó el proyecto con condensador polarizado, se deshizo el montaje, se dibujó otro circuito y se reabrió el primero en el editor **sin reiniciar el proceso**. Se verificaron el dibujo, las patillas, las conexiones y las huellas. La [verificación](../evidencias/expansion_tec/plan_integral/persistencia-20261214-084506-03425a7e-084553/verificacion.json) registró 12 vistas y un error de referencia de QML: `activePot is not defined`. Coincidieron las [49 huellas de evidencia](../evidencias/expansion_tec/plan_integral/persistencia-20261214-084506-03425a7e-084553/huellas-evidencias.json).

#### Pruebas nativas y proyectos importados

- **Arduino, 08:51:36.** Ejecución directa de [arduino_uno_tests](../tests/arduino_uno_tests.cpp): **107/107**, código 0, ejecutable `FFA337AD60C5…` sin cambios durante la prueba. Se corrigió el desbordamiento de pila del ejecutable de pruebas sin eliminar comprobaciones. Los cuatro mandos D3/D5/D6/D9 usan pulsos didácticos de 1 a 2 ms en tramas de 20 ms. El [montaje de P2](../src/curriculum/tec_curriculum_catalog.cpp) no equivale al circuito del curso: el programa original usa 500–2500 µs y reserva D7 y D2 como entradas del tiempo. El modelo eléctrico de la placa resuelve el equivalente de corriente continua, no la forma de onda en los servos.
- **Importadores, 08:56:16.** Ejecución directa de [importers_ms14_pdsprj_tests](../tests/importers_ms14_pdsprj_tests.cpp): **84/84**, código 0, ejecutable `EB31FEFE9578…`. El total incluye MS14 y Proteus. En dos archivos PDS se cotejaron **327/327 patillas**: 173 en el contador Gray (`E3BA7AC0BACD…`) y 154 en la máquina de estados (`70A0598E20DF…`), incluidas 18 y 6 sin conexión. Se conservaron 214 redes explícitas (99 y 115). Los **323 pares candidatos** (147 y 176) se guardan como metadatos, no como conexiones conductoras. La misma etiqueta de reloj no une por sí sola la fuente a las tres entradas. El ciclo de ida y vuelta solo comprueba el formato JSON intermedio. No se probó la exportación binaria ni la ejecución de VSM.

Los dos recuentos de pruebas nativas anteriores proceden de la salida de consola, no de archivos de resultados independientes. La compilación de las 08:53:33 sustituyó el ejecutable de Arduino; no se atribuye la ejecución de las 08:51 a ese nuevo binario.

#### Encaje y taller

- **Encaje, 08:56.** [46/46 comprobaciones](../evidencias/expansion_tec/plan_integral/acoples-fit-20261214-085333-2b63b2eb/ui_test_report.json), binario `2B63B2EB…`, 1280 × 720. Se probaron el contacto y la retirada de las puntas, el rechazo del aislante, los puentes Dupont y los alojamientos de la protoboard. La [validación](../evidencias/expansion_tec/plan_integral/acoples-fit-20261214-085333-2b63b2eb/validacion.json) conserva 14/14 archivos con huellas coincidentes. El ejecutable no cambió, pero sí `LabBridge.cpp`, `LabBridge.h` y `ScreenRenderer.cpp`.
- **Taller, 08:59–09:00.** [32/32 comprobaciones](../evidencias/expansion_tec/plan_integral/acoples-workshop-20261214-085844-b12e2ad1/ui_test_report.json), binario `B12E2AD1…`, calidad Ligera a 1280 × 720. Se comprobaron las mordazas, la sonda de continuidad, la cámara térmica y el destornillador. La [validación](../evidencias/expansion_tec/plan_integral/acoples-workshop-20261214-085844-b12e2ad1/validacion.json) conserva 25/25 archivos con huellas coincidentes. Las 25 fuentes y los 9 archivos de ejecución vigilados permanecieron estables. Esta sesión no permite comparar el rendimiento de dos equipos.

## Corte de cierre integral 2026-12-15 (`0CFF2F48…`)

- **Compilación y huellas verificadas (`CONFIRMED`):** `lab_3d.exe` `0CFF2F48ED45…`, `lab_gui.exe` `402D03C8BE40…`, `lab_cli.exe` `71B6EBEE281E…`, `lab_scene.glb` `5CC3FE37ECCF…`. `cmd /c build.bat` terminó con código `0`, `INTEGRATION_OK: 0 incidencias; 75 pruebas CTest; Qt=sí`, `ninja_header_deps_tests` (`90` objetos, `0` con `#deps 0`).
- **Cero marca `"TEC"` en la app (`CONFIRMED`):** eliminada toda aparición visible de `"TEC"` / `"Tecnológico de Costa Rica"` en 3D, 2D, hoja 3D del GLB, exportadores, MCP y distribución portable (`dist/Emulador-Electronica-portable/LEAME_PORTABLE.txt`). Verificado por `no_tec_branding_tests` (`PASS`, `0` violaciones) y por inspección visual directa de `6/6` capturas en `evidencias/cierre_20261215/`.
- **Correcciones e integraciones en el árbol canónico (`CONFIRMED`):** 7 correcciones P0 (`BATTERY` sin patas duplicadas, IA cancelable con memoria multi-turno y `tool_trace`, `NE555` conductual en SPICE/AC, `LM3914` bandgap+escalera en `lab_circuit.cpp`, `repairComponentById` con undo condicional, `measuredVoltage` en pines Arduino, `potControlRow.activePot`), símbolos SVG IEEE/IEC + halo de selección (`kicad_exporter_tests` `208/208`), `SchematicEditor` con `darkTheme` y zoom/pan, `DmmTouch`/`ScopeContacts` restaurados en Deshacer/Rehacer, persistencia JSON de `transistor_level_ics`/`external_pins`/`dmm.min_val`/`max_val`, Deshacer/Rehacer + informe HTML en `lab_gui.exe`, panel educativo (Modo Examen con bloqueo real + pasos verificables + `"Desde cero"` + botón `"Informe"` en 3D), Arduino Sketch IDE + `.hex` + UART TX, RISC-V breakpoints + editor Verilog personalizado, corrientes DC reales de rama `ngspice` para 17 tipos (`engine_tests` `268/268`), bucles MATLAB `while` (`control_slx_matlab_tests` `109/109`) y respaldo `iverilog`/`vvp` (`digital_verilog_riscv_tests` `964/964`).
- **Verificación y portable (`CONFIRMED`):** **`73/75` objetivos CTest aprobados (`0` fallos)**, oráculo JS `66/66`, `validate_catalog_v4.py` `0` fallos, y `tools/package_release.py --verify` -> **`PORTABLE_VERIFY_OK`** (`dist/Emulador-Electronica-portable`, `1 541` archivos, `175 249 095 B`, `ngspice_dll=True`, SHA-256 idénticos a `build/`).
- **Bloqueos y pendientes que persisten honestamente (`BLOCKED` / `PENDING`):** `#56 gds_parity_tests` (`BLOCKED`: disco WSL2 `ext4.vhdx` ausente en el host), `#57 lab3d_external_os_input_tests` (`BLOCKED`: sesión de escritorio interactiva), `git commit`/`push` sin autorización explícita, paridad comercial `13/13` (`0/463 reference_verified`, `4/463 specified`), contraste físico con GDS-1202B y etiqueta trasera Hantek HDG3000B (`UNKNOWN`), medición térmica/batería en laptops físicas i3-U/i7-U/Ryzen 3-U y área `07` vacía del Drive.

## Alcance documental de la segunda tanda · 2026-12-15

Se localizaron **23 archivos, 8 889 líneas físicas**. La tabla identifica la versión leída al abrir la tanda, antes de añadir esta sección. No es un acta de aceptación: las auditorías y registros históricos no son por sí solos requisitos nuevos. Cada criterio operativo necesita consumidor, prueba y versión; los resultados históricos conservan el alcance de su propia revisión.

| N.º | Documento | Líneas al inicio | SHA-256 (prefijo) |
| --- | --- | ---: | --- |
| 1 | [AUDIT_BASELINE_2026-12.md](AUDIT_BASELINE_2026-12.md) | 110 | `75348026D360` |
| 2 | [Auditoria-codigo-desconectado.md](Auditoria-codigo-desconectado.md) | 85 | `3FAB73DC44D0` |
| 3 | [BOM-Recursos-Drive-TEC.md](BOM-Recursos-Drive-TEC.md) | 818 | `6D245D1A7193` |
| 4 | [Búsqueda_Cátedras_QG_CDI_MG.md](B%C3%BAsqueda_C%C3%A1tedras_QG_CDI_MG.md) | 2663 | `B9682C6E130B` |
| 5 | [Búsqueda_Cátedras_QG_CDI_MG_parcial_CE.md](B%C3%BAsqueda_C%C3%A1tedras_QG_CDI_MG_parcial_CE.md) | 2617 | `88357865825A` |
| 6 | [Cierre-de-integracion.md](Cierre-de-integracion.md) | 57 | `943675B2C4F4` |
| 7 | [Criterios-curvas-AC-Smith.md](Criterios-curvas-AC-Smith.md) | 66 | `F5C7766C0939` |
| 8 | [GDS1000B_FIRMWARE_VM_STATUS.md](GDS1000B_FIRMWARE_VM_STATUS.md) | 165 | `CA7269C9C504` |
| 9 | [GDS1202B_PARITY_MATRIX.md](GDS1202B_PARITY_MATRIX.md) | 178 | `16F011EDB85A` |
| 10 | [HISTORICAL_RESCUE_AUDIT.md](HISTORICAL_RESCUE_AUDIT.md) | 25 | `E438732CCE1E` |
| 11 | [PLAN_INTEGRAL_CIERRE_TEC.md](PLAN_INTEGRAL_CIERRE_TEC.md) | 200 | `44516DC22481` |
| 12 | [PLAN_V3_INTEROPERABILITY_MATRIX.md](PLAN_V3_INTEROPERABILITY_MATRIX.md) | 128 | `ED237773AF16` |
| 13 | [PLAN_V4_MASTER_CATALOG_SPEC.md](PLAN_V4_MASTER_CATALOG_SPEC.md) | 256 | `07AE18875EC2` |
| 14 | [Plan-rediseño-visual.md](Plan-redise%C3%B1o-visual.md) | 247 | `E6985EF9F569` |
| 15 | [Referencia-flujo-147.md](Referencia-flujo-147.md) | 312 | `C3E5208ABAE1` |
| 16 | [TEC-Catalogo-Verificacion-Dominios.md](TEC-Catalogo-Verificacion-Dominios.md) | 150 | `CF8D8B48B71C` |
| 17 | [TEC-Expansion-Catalogo-Maestro.md](TEC-Expansion-Catalogo-Maestro.md) | 139 | `68BB4156605A` |
| 18 | [TEC-Fotorrealismo-Laboratorio.md](TEC-Fotorrealismo-Laboratorio.md) | 359 | `32939152E00E` |
| 19 | [TEC-KiCad-Huellas-Por-Instancia.md](TEC-KiCad-Huellas-Por-Instancia.md) | 43 | `2D90245DFC44` |
| 20 | [TEC-Simulink-Workspace-Original.md](TEC-Simulink-Workspace-Original.md) | 19 | `29EDCBC75ECE` |
| 21 | [TEC-v3-Especificacion.md](TEC-v3-Especificacion.md) | 63 | `44C57680B6EB` |
| 22 | [TEC-v3-Uso.md](TEC-v3-Uso.md) | 77 | `98AFA94F4BA0` |
| 23 | [TEC-v3-Verificacion-Piloto.md](TEC-v3-Verificacion-Piloto.md) | 112 | `7A78144F5A95` |

Primer corte Drive 1: [20/20 pruebas seleccionadas](../evidencias/expansion_tec/plan_integral/drive1-integrado-20261215-233911/ctest-console.txt), incluido el arranque 3D, con [cotejo de la revisión](../evidencias/expansion_tec/plan_integral/drive1-integrado-20261215-233911/verificacion-posterior.json). No sustituye las compuertas pendientes ni autoriza dar por concluido Drive 1 o iniciar Drive 2.

### Hallazgos y criterios abiertos

| Documento | Tramos o caso clave | Hallazgo / siguiente verificación |
| --- | --- | --- |
| AUDIT_BASELINE_2026-12 | 1–110 | Acta de línea base; no acredita binario vigente. Mantener pendientes de instrumento físico y validación de referencia. |
| Auditoria-codigo-desconectado | 1–84 | Ocho módulos digitales tienen consumidor en labengine. ADC consulta una ruta distinta del getter; pruebas T, registros 3/5 y temporizador no se trasladaron. |
| BOM-Recursos-Drive-TEC | 60, 271, 530, 564–568, 630–662, 703, 818 | Separar menciones, fichas y familias. Hay recuentos históricos incompatibles; la procedencia y paridad de cada variante requieren prueba propia. |
| Búsqueda_Cátedras_QG_CDI_MG | 1–2663 | Inventario histórico de rutas; 2 610 entradas comparadas por lectura. La lista no demuestra presencia actual ni contenido. |
| Búsqueda_Cátedras_QG_CDI_MG_parcial_CE | 1–2617 | 2 587 entradas; 2 563 comunes a la otra lista. Diferencias de alcance, no dos corpus curriculares independientes. |
| Cierre-de-integracion | 1–57 | Procedimiento operativo. Repetir puerta de integración y prueba del consumidor real; no extraer duplicados históricos. |
| Criterios-curvas-AC-Smith | 1–44; 46–66 | Curvas RC y Smith tienen oráculos históricos de un puerto, no hardware ni multipuerto. Comparar fase sin confundir fase principal y desenrollada. |
| GDS1000B_FIRMWARE_VM_STATUS | 37–54 | Huella de lab_3d difiere entre tabla y expediente de paridad. Benchmark archivado mide 59,8 FPS LCD y registra passed:false; no se relanzó la VM. |
| GDS1202B_PARITY_MATRIX | G1–G7; 145 | Resultados históricos de simulación separados de los 216 casos y de la validación física. Resolver discrepancia documental de tiempo base. |
| HISTORICAL_RESCUE_AUDIT | 1–25 | Lectura histórica; no restaurar variantes de respaldo que duplican módulos o pruebas vigentes. |
| PLAN_INTEGRAL_CIERRE_TEC | 42 criterios | La primera tanda acredita 20 pruebas seleccionadas del corte 233911. No extiende su aceptación a todos los criterios ni a las revisiones nuevas. |
| PLAN_V3_INTEROPERABILITY_MATRIX | 7–36, 40–112, 116–128 | La copia parcial, inventario de capas y niveles por familia no prueban paridad. Proteus conserva 214 redes explícitas separadas de 323 candidatos. |
| PLAN_V4_MASTER_CATALOG_SPEC | 13, 59–65, 193–195, 237–256 | 49 fichas, 626 capas declaradas y 11 excepciones. El predicado histórico no distingue permutaciones de roles de terminal; se documenta límite y próximo negativo. |
| Plan-rediseño-visual | 7–26, 36–179, 243–247 | 117 IDs, 30 marcados y 87 abiertos al corte leído. Verificar, no afirmar 87 fallos; siguen pendientes tema 2D y regresión visual sobre binario actual. |
| Referencia-flujo-147 | 1–39, 41–125, 127–312 | 147 criterios: E66+B26+P48+I7. Las pruebas Bode/recorrido/esquemático disponibles se vinculan a binarios históricos, no al actual. |
| TEC-Catalogo-Verificacion-Dominios | 25–42, 142 | Receta actual usa --spec; la transición carrier-7 rechaza correctamente un SHA distinto. Cobertura declarada no es paridad física. |
| TEC-Expansion-Catalogo-Maestro | 1–54, 56–79, 131–138 | Se corrigieron las dos condiciones de medida de TI SN74HCT00. Los recuentos de filas, anotaciones, fichas y variantes no se suman. |
| TEC-Fotorrealismo-Laboratorio | 10–26, 48–70, 125–135, 230–235, 315–351 | 23/23 referencias locales cotejadas: 13 GDS, 3 GDM, 2 Hantek y 5 protoboard. Sin foto GPE del banco; falta equipo real y prueba de contactos/legibilidad. |
| TEC-KiCad-Huellas-Por-Instancia | 1–43 | 30 perfiles/20 tipos históricos. Señaladas dos discrepancias en el pinout físico MOS; DRC sin errores no confirma correspondencia pad–rol. |
| TEC-Simulink-Workspace-Original | modelos 12.3, 12.4 y 12.5 | Nueve modelos con cotejo histórico SciPy; observador 12.5 con 301 muestras. No equivale a prueba contra Simulink. |
| TEC-v3-Especificacion | 15–35, 39–53, 55–63 | H0–H4 aún no cerradas globalmente. Caso de dos instancias, bus invertido, 16 estados Gray y edición de pin sigue pendiente. |
| TEC-v3-Uso | 1–30, 32–64, 65–77 | Entradas locales y alcances SPICE/Touchstone/capturas. La salida neutral no reescribe proyectos nativos. |
| TEC-v3-Verificacion-Piloto | 3–25, 28–112 | Seis rondas y manifiestos acotados. La identidad de miembros PDS se añade al JSON neutral; no 21 familias completas ni VSM. |

### Corte 001642 y pendientes verificables

[Release y 27/27 pruebas seleccionadas](../evidencias/expansion_tec/plan_integral/docs23-integrado-20261216-001642/ctest-console.txt) de una misma revisión, incluida V3, con [huellas estables](../evidencias/expansion_tec/plan_integral/docs23-integrado-20261216-001642/verificacion.json). La selección no es el cierre de Drive 1, de los 42 requisitos o de Drive 2.

| Plan original | Caso discriminante | Estado en 001642 |
| --- | --- | --- |
| Drive 1 L157 y L282 | Inversor CMOS: dos cruces de pendiente −1; medir VIL, VIH, NML y NMH con carga y descartar curva incompleta. Probar que RL=33 Ω o retirar NMOS no obtiene crédito por solo VOH. | Rúbrica de VTC parcial. |
| Drive 1 L168–172 y L283 | MS14: quitar el enlace inverso de un puerto conservando CiPort y CiNode; no inferir un ramal eléctrico ni conectar masa unilateral. | Lectura estructural y conversión del subconjunto son verificaciones distintas. |
| Drive 1 L199 y L284 | RARS/Venus: la misma secuencia de registros imprime «11» o «A» según ABI explícita; una llamada fuera del subconjunto no se interpreta como RARS. | Compatibilidad Venus no demostrada en el corte. |
| Drive 1 L209 y L257 | C2D de G(s)=1/(s+2), Ts=0,1: ZOH/Tustin en MCP vivo, rechazar Ts negativo, conservar el período de G(z) en step. | El puente trata G(s) como discreta antes de convertir. |
| Drive 1 L232, L258 y L265 | Smith: carga adaptada y atenuación no deben convertirse en los parámetros de la demo por una llamada MCP sin interfaz. | Los parámetros sólo están demostrados en el puente vivo, no en stdio. |
| Drive 1 L247–255 | Archivos: área 05 muestra cursos sin práctica; «Todos» no hereda EL-2110. Área 07 conserva cero cursos con archivos. | Listado del selector sólo desde prácticas. |
| Rediseño L87/L103, fotorealismo L288, Integral 12/15/34 | Mismo componente 2→4→1→2 terminales, verificando encaje y lectura Kelvin; sin declarar material físico por malla. | Falta regresión de contactos C/D del binario vigente. |

### Verificación del corte 003106

Estas pruebas actualizaron siete filas de la tabla anterior: selector de Archivos en el binario Qt, C2D MCP vivo, cotejo de campos SLX, ABI Venus CLI, reciprocidad MS14, parámetros EM headless y validador puro VTC. [Informe](../TEST_RESULTS.md#corte-estable-003106--15-de-diciembre-hora-de-costa-rica) y [huellas](../evidencias/expansion_tec/plan_integral/docs23-deltas-20261216-003106/verificacion.json). No se reetiquetan 101 pruebas como pasadas ni los 23 documentos como cerrados. Kelvin conserva validación eléctrica, visual y de puntería separadas; B-rep y VSM no reciben crédito de parsers o de fixtures sustitutos. Drive 1 sigue abierto; Drive 2 no se inicia.

### Verificación del corte 004046

Acredita una curva VTC adquirida con instrumentos simulados en evaluación explícita (41 pares, 8/8), holgura superficial de Kelvin en el caso probado, giro del delegado de servo único, filtro oficial de CA/Potencia, rechazo de coeficientes de Control mal formados y fixture Proteus sintética de dos relojes. Véanse la [evidencia y límites](../TEST_RESULTS.md#corte-estable-004046--15-de-diciembre-costa-rica). No equivale a calibrar el instrumento, puntas directas a c/d, ejecutar firmware original, paridad VSM o completar Drive 1/Drive 2.

### Verificación del corte 005754

[Corte y huellas](../TEST_RESULTS.md#corte-estable-005754--15-de-diciembre-costa-rica). Avance de Drive 1 L155 e Integral #15/26: factor de potencia del banco virtual, contacto DMM en tallos C/D y edición neutral de una fixture Proteus. Continúa pendiente lo que requiere evidencia física, otras puntas e instrumentos, persistencia de poses, VSM y exportación nativa. Los catálogos, procedimientos y documentos de referencia de los 23 aportan distintos papeles; no se multiplican pruebas que apuntan a una misma evidencia. Drive 1 sigue abierto; Drive 2 no se inicia.

### Corte 010850: verificación y límite

[Resultado](../TEST_RESULTS.md#corte-010850-contactos-y-filtro): avanzan Control con G(s) en el binario Qt, P2 conductual con carga, punta GDS Kelvin, Gray importado de fixture y control de identidad pad↔terminal. El filtro Chebyshev activo se implementó y se cotejó en casos válidos, pero la rúbrica aún aceptó una captura de DC inválida en ese corte. Nada de esto autoriza declarar terminado Drive 1 ni avanzar Drive 2.

### Corrección eléctrica 011642

[7/7 de una selección dirigida y 8/8 criterios del Chebyshev en el puente vivo](../TEST_RESULTS.md#corte-dirigido-011642--15-dic-costa-rica), con banco sin cambios. Rechaza el punto de operación inválido antes de generar capturas; no acredita los otros filtros ni los casos físicos. Los cambios visuales de 010850 se mantienen registrados con sus propias huellas, sin presentar ambas pruebas como una sola suite. Drive 1 sigue abierto y Drive 2 no se inicia.

## Evaluación del emulador · matriz de aceptación

Fuente de alcance: `Evaluación del emulador.pdf`, 23 páginas, SHA-256 `72D1BD342064E12E8B480445EF1E9D18E40AAAAC34B52A46DE01C3309B584B0B`. El recuento de pruebas y corpus en pp.15–22 es una observación histórica atribuida al PDF, no a los binarios de hoy. La aceptación se registra por **curso → guía/revisión → inciso → componentes/instrumentos → montaje reproducible → resultado esperado → resultado observado → evidencia de la revisión**. Verificación textual, caso aislado, práctica completa y validación física son estados distintos. Los ejemplos de pp.11–12 no fijan requisitos ni referencias comerciales por sí solos.

| Prioridad del PDF | Páginas | Compuerta de aceptación y límite actual |
| --- | --- | --- |
| Inventario de guías y proyectos por curso | 12, 17–20, 22 | Reconciliar 1 270 documentos observados y los 514 candidatos (405 con texto, 42 insuficientes y 67 repetidos); conservar IDs por contenido y separar OCR previo no emparejado. La selección por nombre no contiene todo el corpus. |
| Requisitos de cada guía | 12, 20–23 | Registrar inciso y procedencia, componentes, instrumentos, acciones, unidades y tolerancia. Una coincidencia de palabra no es una práctica verificada; sin fuente o tolerancia, marcar pendiente sin inventarlas. |
| Montar desde mesa vacía | 4–5, 13 | Proyecto nuevo 3D, sin preset prearmado, crear circuitos válidos, corregir circuito abierto y descartar contacto inválido, comparar lectura y partición de redes. Los casos existentes no cubren topologías arbitrarias. |
| Sincronización bidireccional | 13, 21 | Una edición en 2D llega a 3D y viceversa; comprobar estado, medir, deshacer/rehacer, guardar y reabrir. No acreditar el flujo por dos pantallas separadas. |
| Prácticas completas | 13, 20–21 | Diez guías EL-2110: cotejar cada operación. Prioridad para Lab 8 Math/CSV y sus unidades, Lab 9 edición durante simulación y Lab 10 ondas bajo cargas distintas; no aprobar por un valor precargado. |
| Contraste metrológico | 6–7, 13 | Revisión exacta, mediciones reales y comparación independiente; la captura GDS virtual, un parser o el éxito de CTest no sustituyen al instrumento. |
| MCU, FPGA y periféricos | 7, 13 | Acreditar cada núcleo, placa, periférico y programa de forma separada; fixture sintética no avala firmware arbitrario, radio ni temporización física. |
| Potencia, Control, DSP y comunicaciones | 3–4, 9, 13 | Corridas por magnitud, rango, carga y caso negativo. Los ensayos de factor de potencia, Chebyshev, G(s) y P2 existentes se asignan a casos acotados, no a cursos completos. |
| Motores multidominio especializados | 8–10, 13 | Modelos y acoplamientos con referencia independiente y dominio declarado. Sin modelo verificable, hardware o equivalencia externa no se afirma cobertura del proyecto multidisciplinario. |
| Cobertura individual y evidencia de producto | 13–14, 21–23 | Separar validación por guía, nivel N1–N9 por ruta, y ejecución del binario. Conservar huellas, RC, pruebas omitidas y resultados físicos no medidos. Investigar por separado el timeout histórico de Qt y efectos laterales de `--help`. |

### EL-2110: primer corte de trazabilidad

| Guía | Criterio inicial según pp.20–21 | Aceptación inicial |
| --- | --- | --- |
| 1 | Instrumentos, mesa y CC, conexión segura de V/A | Existe base; falta demostrar todos los incisos desde mesa vacía. |
| 2 | Ohm, bandas y valor medido | Existe base; falta cotejar operación, rango y referencia de cada inciso. |
| 3 | Redes serie/paralelo y mediciones Kirchhoff | Existe base; falta montaje completo y medidas individuales por inciso. |
| 4 | Potenciómetro, resistencia de carga y fuentes | Parcial; separar ajuste, carga y evidencia de qué red se construyó. |
| 5 | Seno, valor eficaz y corriente CA | Existe base; medir forma, unidades y rango en todo el procedimiento. |
| 6 | GDS: frecuencia, amplitud y fase | Parcial; comparar magnitudes/cursores contra señal conocida, sin afirmar banco físico. |
| 7 | XY, diodos y cursores | Parcial; medir por caso, registrar escala y canales. |
| 8 | Math/RC; exportar CSV y graficar | Prioritario; verificar datos reales del banco, campos, unidad, frecuencia y lectura del archivo. |
| 9 | LED/potenciómetro, edición en simulación | Prioritario; cambio actualiza el circuito y la lectura sin reiniciar ni usar una demo de reemplazo. |
| 10 | 1N4004, 1500 µF y cargas distintas | Prioritario; comparar ondas, descarga/rizado y cargas, no un único punto. |

No equivale a una certificación curricular oficial ni a paridad comercial. Mantener pendientes los montajes, mediciones y fuentes no observados.

### Conciliación inicial del expediente de evaluación

- El JSONL histórico de inspección tiene 514 filas: 405 con texto, 42 con texto insuficiente y 67 marcadas duplicadas. Sus punteros de duplicación no son SHA individuales. De las 514, 416 rutas pertenecen al alcance textual del corpus local y 98 quedan fuera de ese prefijo; eso no valida el agregado histórico de 1 270 ni la totalidad de las guías. Los diez instructivos P01–P10 identificados sí coinciden por SHA con la BOM y suman 107 páginas.
- El OCR histórico tiene 93 registros; 31 de los 42 pendientes coinciden por ruta normalizada y páginas, **no por bytes**. Restan 5 PDF y 6 documentos de otros formatos sin pareja, y cotejar el contenido de las coincidencias. El análisis automático no sustituye lectura semántica de 405 documentos.
- Lab 8, aún parcial: §4.3 A, CH1 10 V pico (20 Vpp), Math CH1–CH2; §4.6 y §§4.7–4.8 B, CH1 10 Vpp, CH2 invertido y Math suma. Las dos variantes piden señales, cursores y exportación; CSV y PNG reales del instrumento, no un CSV sintético del solver. Lab 9 §5.1, Fig.1, construye el montaje; §§5.2 y 5.5–5.6 cambian S1 y ajustan 11 posiciones del cursor durante la simulación. Lab 10 §§4.6–4.9 y 5.1–5.7: conservar puente 1N4004 y capacitor 1500 µF/25 V, cambiar 1 kΩ por 5 kΩ, comparar oscilogramas y corrientes. Ninguno tiene todavía pase íntegro por guía.
- Interfaz 3D: un reporte local con `0066CA50…` tiene 169/169 por eventos internos Qt. Responde al timeout de 45,46 s del PDF sólo como contraste histórico, no como repetición del mismo binario o límite. El objetivo CTest actual no fija 45 s; sus tiempos de 267–404 s en otros cortes no explican la causa exacta del timeout anterior.
- CLI: el ejecutable previo `0570E322…` reprodujo el efecto lateral de ayuda exclusivamente en temporales (creó `lab_result.json`). La fuente canónica ya valida `--help/-h//?` antes de simular y tiene una prueba. Pendiente recompilar y repetir con huella nueva; no se declara corregido en ese ejecutable.

### Primera ejecución bajo la evaluación PDF

La [compilación 013342 y los resultados del proceso externo](../TEST_RESULTS.md#evaluación-pdf-compilación-013342) se registran por separado. CLI ayuda ya no escribe el archivo incidental. EL-2110 tiene 22/26 filas aprobadas sin contar proyecto LM3914 y Plan 809 44/46 ejecutadas más cinco fuera de alcance. Estos no son porcentajes de guías completas o de cobertura total. Los negativos en P1, P9, P10, TRMS y FV permanecen abiertos hasta montar casos compatibles y repetir.

### Incisos verificados en 014014

[Casos y límites del corte](../TEST_RESULTS.md#evaluación-pdf-corte-014014): 41 filas positivas de guías EL-2110 y dos técnicas del proyecto no acreditan 10 guías terminadas. Lab 8 tiene adquisiciones A/B y CSV real del osciloscopio virtual; Lab 9 tiene parte de Fig.1 desde vacío con 11 lecturas y sincronía; Lab 10 tiene la comparación del mismo circuito con distintas cargas y diferencia entre resolución del dato visible y cálculo crudo. Si se cuenta tiempo de pruebas, separar CTest dirigido, UI/interop larga, verificación de release y tiempo de espera por procesos externos. Drive 1 y la evaluación completa siguen abiertos.

## Ejecución conjunta: evaluación y plan maestro de Antigravity

El plan maestro recibido el 15 de diciembre tiene SHA-256 0D9FFD4A0917EEB5094A95B67A0B1E536C2EDA7B5106EF9603D45DA64C2B7262. Se coteja contra el árbol único y la matriz del PDF. Su inventario es un corte histórico, no el estado actual.

| Fase y líneas del plan maestro | Corte inicial |
| --- | --- |
| 0 · 114–134 | trace_interval_tests y native_external_adapters_tests ya estaban registrados; el segundo ya usa unittest.TestCase. Corregidos en fuente la copia local de data/firmware, el puerto NanoVNA, su descriptor QEMU y el nombre ROOT del script. Falta comprobar los binarios nuevos. |
| 1 · 137–173 | Inventario de 49 fichas (626/637 banderas; 11 no aplicables justificadas). Por separado, sobre 463 filas fuente: 445 genéricas, 17 parciales y una de referencia. No equivale a paridad comercial de las fichas ni a la cobertura de sus materiales. |
| 2 · 177–233 | Cotejar contra el producto: transistor, FPGA, bus industrial local, FEM, TCAD y reparación 3D. Un comando o un modelo de demostración no acredita la cadena completa. |
| 3 · 237–293 | Conservar originales. La inspección y el informe neutro no acreditan un escritor nativo. Separar lectura, escritura, relectura, paridad y apertura externa. |
| 4 · 297–335 | Conservar perfiles e interfaz GDS existentes. Arranque NanoVNA, pantalla, estímulo desde el circuito e integración Qt son verificaciones separadas. Un descriptor no acredita un firmware funcional. |
| 5 · 339–394 | Guardias de integración, verificación visual, suite completa y paquete portable pendientes de los cambios consolidados. Resultados previos sólo acreditan los binarios que se probaron. |

No se instalan suites externas por defecto ni se reemplazan datos originales. Se documenta como pendiente cualquier apertura externa que no se pueda reproducir.


### Hallazgos del primer cotejo fino

| Líneas | Alcance existente y brecha |
| --- | --- |
| 139–164 | Catálogo: conservar criterio de evidencia por referencia. El TDS candidato IPA mide densidad de 785–786 kg/m³ a 20 °C; no demuestra volatilidad ni permitividad. Flux líquido: 900 kg/m³ en ficha frente a 1070 en modelo, no aprobar. El SHA histórico del catálogo no se sustituye sin una nueva revisión verificable. |
| 179–185 | OPAMP discreto vivo es de 5 BJT genéricos; los modelos 20/16 están fuera de mesa. NOT/NAND tienen ruta discreta, no las otras compuertas. LM3914 tiene nodos internos pero sus LED no se gobiernan todavía por colector. Regulador e interruptor tienen macromodelos. |
| 187–195 | iCE40 real (Yosys/nextpnr); faltan verificación inversa/hash del bitstream, pines explícitos y otras familias. Los controles FPGA existentes no consumen ese resultado. |
| 197–203 | Modbus TCP y OPC-UA parcial ya tienen código. No hay cadena integrada PLC–Modbus RTU/TCP–MQTT–OPC-UA en los puntos de producto solicitados. |
| 205–223 | P2 coaxial y FinFET 2D con Density-Gradient sí; NURBS adaptativo, SP y NEGF no acreditados. Comparar residual, mallas y solución analítica; no renombrar un modelo para darlo por hecho. |
| 225–233 | Taller y reparación básica en mesa ya integrados. Hay acciones de diagnóstico que cambian la falla y faltan bloqueos de energía/ESD y la prueba del recorrido por la interfaz; primero demostrar un ciclo completo seguro en la simulación. |
| 239–272 | MS14 y PDS tienen prototipos que no acreditan edición fiel de archivos originales. STL 34→0 no-manifold tiene evidencia histórica. F3D conserva inventario y una reconstrucción parcial, no reconstruye topología NURBS ni historial. |
| 274–295 | PCB 6/8 capas y casos matemáticos existentes; faltan ruta general de pares, zonas y paridad EM. Cuatro adaptadores nativos y respaldo WSL optativo; microcasos no equivalen a entradas originales ni a exposición Qt/MCP. |
| 299–335 | Hay perfiles y cliente con dimensiones por perfil, además de dos puentes. No equivalen a bus v2 común, estímulo desde la mesa o tres nuevas paridades. Mantener alias y verificar funciones SCPI por manual y por canal antes de marcarlo completo. |


Nota de paridad eléctrica de PCB: los cuatro DRC históricos de KiCad 10.0.3 reportaron cero violaciones y cero conexiones pendientes, sin zonas. Eso no certifica impedancia. En la placa 8 capas rotulada 100 Ω, el límite mínimo de ancho exporta 0,20 mm. Con los parámetros registrados, la fórmula del proyecto da aproximadamente 91,05 Ω; para 100 Ω requeriría cerca de 0,1664 mm con esa misma separación. Se requiere ajustar el diseño o declarar el objetivo inalcanzable con las restricciones; nunca mostrar 100 Ω por el nombre de la prueba.


### Segundo lote conjunto, previo a compilación

- Fase 4A: ambos puentes anuncian el perfil y puerto en un formato común y conservan su anuncio anterior. NanoVNA sólo admite el puente IPv4 local. Se añadió la prueba de rechazo de una dirección no local, sin arrancar firmware. No equivale a protocolo v2 completo.
- Fase 4B: ya hay evidencia histórica de integración NanoVNA con Qt (21/21, LCD visible y equivalente RC seleccionado). No prueba una tabla S11/S21 de una red arbitraria ni sustituye la verificación del nuevo binario.
- Fase 2A: el piloto explícito LM741 en modo a transistores enlaza el núcleo de 20 BJTs con sus cinco terminales conectados. El macro rápido se conserva. La prueba nueva se limita al punto DC; quedan por comprobar el régimen transitorio, AC y el alcance de otras variantes.
- Fase 3B/PDF: los comandos que producen informes neutros PDS sólo aceptan consola o un JSON nuevo, no sobrescriben el original ni un destino existente y declaran referencias pendientes. El informe no es un proyecto Proteus ejecutable.


### Lab 7 verificado en la suite anterior a la compilación conjunta

La prueba `lab3d_scope_ref_and_guides_tests` pasó en 9,38 s (106 pruebas de la suite anterior, 103 aprobadas y tres fallos ajenos a esta prueba). Hay cuatro CSV y cuatro PNG de las capturas Qt en `evidencias/trazabilidad_curricular/lab7_live3d_fig*`. El canal CH1 midió 9,40625 Vpp: se verificaron cursores y fase, **no** se alcanzaron los 10 Vpp de la guía. Los cruces de CH1 dieron 1,001627 ms; al mover sólo el potenciómetro, CH2 midió 0,39921875 y 0,80078125 Vpp, con fases cercanas a 0° y 180°. En XY hay 686 pares a 100,024 Hz; la conducción llegó a X ≈ −8,867 V y el bloqueo a Y = 10 V. Los pares se contrastan con la adquisición, no se presentan como una descarga directa de la memoria de puntos XY.


### Retest 021630 y diferencias de alcance

La compilación de este corte enlazó los binarios, pasó la guardia de integración (0 incidencias; 107 pruebas registradas) y comprobó las dependencias Ninja. El propio proceso de compilación se detuvo en la prueba del motor, 267/268: el LM741 de 20 transistores no convergió al sustituir al modelo previo de 24 V. La prueba focalizada sí observó 1,000160 V en el punto DC del piloto con rieles ±12 V, y avisó que el transitorio no convergió. No se silenció la advertencia. Se cambió la selección a un subtipo explícito LM741_20BJT, dejando el LM741 normal en su ruta estable; el corte de retest nuevo debe acreditarlo. En 021630 también cambiaron fuentes ajenas mientras compilaba, por lo que no se usa como certificación de conjunto.

El adaptador sigrok decodificó en Windows x64 una ventana local, fijada por SHA, de la captura UART publicada con su instalación: 31 39 2C 33 hexadecimal. Pasaron 4/4 pruebas focalizadas. Esto acredita sólo esa captura y el caso sintético anterior, no importación arbitraria ni SPI/I²C/CAN. El piloto MOS 1D pasó cuatro casos de DEVSIM en memoria y ahora tiene prueba registrada, pero no acredita inversión, Schrödinger–Poisson autoconsistente ni NEGF. El contador Proteus y el cálculo pasivo de dos puertos quedaron en código con pruebas pendientes de compilación; no se envían tablas a firmware ni se afirma compatibilidad con VSM.


### Retest 023108: se corrigió el arranque del motor

El `build.bat` terminó con RC 0. Motor **268/268**, guardia de integración 0 incidencias/107 pruebas. En la selección posterior pasaron **19/21** (147,36 s). Pasaron la prueba de perfiles de firmware sin arrancar la VM, CLI de informes Proteus, PCB de 8 capas, iCE40 estricto, FEM P2, MOS 1D, UART nativo, reparación virtual y los ensayos dirigidos de guías. No se ejecutó toda la suite ni se certificó el firmware, el hardware o la paridad comercial.

Dos objetivos fallan: S11/S21 de la red pasiva al mover C1 (oráculo ABCD, 22 puntos) y el fixture de Proteus 74LS193 (cuatro controles abiertos y control compartido; se observa X, pero no se satisface todo el criterio). No se reducen tolerancias para contar estos criterios como verdes. Los SHA de fuentes coinciden antes y al terminar la compilación; después de CTest, cinco rutas de fuente cambiaron (motor, circuito, cabecera de catálogo y prueba de transistores). Por eso los resultados identifican el binario compilado del corte 023108, no el código cambiante posterior. Huellas y logs en `evidencias/expansion_tec/plan_integral/evaluacion-maestro-retest-20261216-023108/`.


### Cortes de pilotos e integración en curso

- Los ejecutables de AC/PV y MS14/PDSPrj enlazados en 024044 pasaron individualmente 430/430 y 24/24. No fueron una corrida exitosa del control global de integración. En 024939, en binarios distintos, Qt pasó el cálculo pasivo de dos puertos sin VM; el resultado fue 6/9, con fallos de SCADA, FPGA y una excepción de acceso en otra revisión de la prueba de escritor. Cambiar la cabecera DigitalCircuit durante la compilación hizo plausible una mezcla de objetos ABI, no un diagnóstico definitivo de la falla del contador.
- En SCADA simulado, 12 ciclos sólo permiten nivel 80; la prueba ampliada conserva la meta 95 y el umbral de alarma, exige tiempo suficiente y mantiene el caso que debe quedar a 80. Para FPGA se reprodujo, con Verilog sintético local, que Yosys fallaba con sólo bin en la ruta del proceso y sí sintetizaba con bin y lib; no se atribuye a eso un pase de P&R sin ejecutarlo.
- 025527 enlazó los ejecutables, pero no pasó la guardia global: se añadió FirmwareBusManager sin destino durante el corte y cambiaron otros módulos. No se inició su selección CTest consolidada. El próximo paso es registrar y probar el inventario de perfiles apagados sin abrir sockets ni iniciar firmware; no se migran los controles existentes sin evidencia.
