# Cierre de la auditoría y ruta competitiva del emulador

Esta matriz enlaza los hallazgos F01–F28 de la auditoría de diseño con el producto nativo. Los IDs con prefijo «Auditoría» no son los F01–F50 de Referencia-flujo-147. Complementa el [plan integral de 42 requisitos](PLAN_INTEGRAL_CIERRE_TEC.md), la [matriz curricular](MATRIZ_TRAZABILIDAD_CURRICULAR.md) y los planes de [interoperabilidad](PLAN_V3_INTEROPERABILITY_MATRIX.md), [catálogo](PLAN_V4_MASTER_CATALOG_SPEC.md) y [diseño visual](Plan-rediseño-visual.md). Un resultado anterior se conserva como antecedente, no como verificación de una compilación nueva.

## Puerta de cierre técnico

| Auditoría | Punto de entrada / aceptación |
| --- | --- |
| F01 | Prácticas 3D: ratón, Enter, Espacio y acción accesible ejecutan la misma ruta; práctica correcta por ID y familia; el foco es visible y la falla avisa. Seleccionar ID no prueba arranque de módulo ni validez del ejercicio. |
| F02 | 2D y 3D: una práctica de EL-2110 y otra que sí tiene rúbrica curricular obtienen idénticos criterios al evaluar, editar y reevaluar. Práctica sin rúbrica rotula explícitamente su estado; no se inventa 0/0. |
| F03 | Bode: motor efectivo, solicitado, referencia y revisión visibles; falla del solicitado comprobada y sin atribución falsa. Caso ideal y caso con sonda se separan. |
| F04 | Bode: dos bandas sincronizadas, magnitud en dB, fase en grados, frecuencia en Hz; comprobar corte RC, cursor y exportación de los mismos valores. |
| F05 | 2D/3D: cambiar red, circuito o variante invalida la lectura que ya no corresponde. La referencia histórica está etiquetada. Un trabajo que responde tarde no se hace vigente. |
| F06 | Digital: ventana con al menos 401 transiciones y 8 señales; nombre completo, tiempos y bus X/Z fidedignos; ruta de Simular HDL y de Importar VCD verificadas por separado. |
| F07 | PID: al elegir planta se presentan exactamente las ganancias efectivas; verificar defaults, cambio explícito, rango y reinicio. |
| F08 | Tema 2D oscuro: medir contraste de pestañas seleccionadas, inactivas y foco, además de nombres accesibles. Captura no sustituye lector. |
| F09–F11 | Cliente 1280×720 y 640×480, texto aumentado y DPI variable; no atrapar foco ni obligar a apuntar a un terminal 3D. Criterios del corte: Win32, teclado desde inicio y lector en sesiones distintas. |
| F12–F16 | Separar autoevaluación local de examen, descarga del instrumento, acciones de reparación y recuperación; conservar ejecución, vista y selección. Biblioteca orientada a objetivo y no a identificador de motor. |
| F17–F22 | Distinguir demo de análisis configurable; ejes y resolución legibles; consistencia 2D/3D y retícula, luz de tarea, glosario y evidencia de cada cierre visual. |
| F23 | Editar solo nominal conserva etiqueta, tolerancia, geometría y potencia. Editor obsoleto no sobreescribe cambios de una revisión posterior; Undo y recuperación verificables. |
| F24 | Abrir A y B, editar, Undo, exportar y volver a abrir: extras, planos y huellas no cruzan proyectos ni sobreviven como datos espurios. |
| F25–F28 | Diagnóstico separa estados de solver/salida/cableado; destacar selección del conductor, permitir inspeccionar resultados que exceden el resumen y no confundir cero con resolución. |

## Ruta competitiva tras la integridad

1. **Abrir y medir**: una práctica de extremo a extremo con ID de red estable, elección accesible de OUT y GND, lectura ideal separada de carga, cambio de R1 y resultado repetible en una copia. Validar 1 591,55 Hz → 795,77 Hz en un RC ideal de 100 nF (R 1 kΩ → 2 kΩ), no contra una medida cargada.
2. **Aula y digital**: distinguir dos entregas numéricamente iguales de revisiones diferentes; depuración, VCD paginado y navegación del evento hasta pin. Mantener modelos de simulación declarados.
3. **Interoperabilidad**: comparar pares terminal–red y atributos antes y después de importar/exportar; no contar como éxito el mero hecho de abrir o exportar. Revisión de fabricación es un caso aparte.
4. **RF y rendimiento**: puerto e impedancia explícitos, gráfica Smith circular, tabla/curva/archivo Touchstone en la misma revisión; métricas de entrada, foto y cuadro separadas.

No se declara superioridad comercial, equivalencia física ni cierre completo por contar casos aprobados. Fotografías de etiquetas, contraste con bancos físicos y medición en la laptop requieren equipos de referencia; la integración local y las pruebas de software no dependen de esos recursos.

## Corte 01:04–01:07, 16 de diciembre de 2026 (Costa Rica)

CONFIRMED: 11/11 objetivos dirigidos de CTest, sin cambios en SHA-256 durante el pase (3D 7D94FADD…, 2D 4610E5B9…). Los objetivos Qt no acreditan interacción Win32 con Narrador. La [evidencia del pase](../evidencias/interacciones/correcciones-prioritarias-20261216/ctest-despues.txt) corresponde a ese conjunto, no a un build posterior.

- [Prácticas y puentes 3D](../evidencias/interacciones/correcciones-prioritarias-20261216/despues-practicas-pruebas.json): 69 fichas y diez familias, clic Qt y diez activaciones con foco de prueba. Rúbrica después de editar tanto en EL-2110 como en EL-2113. El alcance es la ruta de arranque, no el contenido completo de cada práctica.
- [2D](../evidencias/interacciones/correcciones-prioritarias-20261216/despues-2d-pruebas.json): 26/26, con estaciones accesibles por nombre, datos no disponibles diferenciados de cero, guardado atómico, proyectos e historial aislados, gráficas sin datos obsoletos.
- [Contraste 2D](../evidencias/interacciones/correcciones-prioritarias-20261216/2d_metrica_pestanas.json): 9,76:1 seleccionada y 11,05:1 inactiva en oscuro; 6,44:1 y 5,46:1 en claro. Muestras visuales, no foco ni lector. El mínimo observado de cliente fue mayor que 640×480.
- [Bode, PID y Smith](../evidencias/interacciones/correcciones-prioritarias-20261216/despues-bode-informe.json): 57/57 comprobaciones nativas; PID Motor DC muestra 100 / 200 / 10 y consigna 1, sus valores realmente usados. Las gráficas de comparación declaran sus escalas.
- [Esquema N04](../evidencias/interacciones/correcciones-prioritarias-20261216/despues-esquema-n04.json) y 34 comprobaciones QML de esquema; contraste, navegación de pin por teclado y rechazo de revisión antigua, con verificación de historial.
- Traza digital: 8 comprobaciones Qt y adaptador de 8 canales con 4097 cambios (4096 visibles, frontera marcada) y bus 10xz conservado. No guardar una vista previa truncada como si fuera el VCD íntegro.

PENDING: guía desplazada fuera del viewport al abrir (en corrección), guardado y reapertura de traza íntegra, flujo RC completo de las seis vistas, diseño compacto y pruebas de lector, además de los requisitos pendientes de las matrices de catálogo, currículo e interoperabilidad. BLOCKED para acreditar: pruebas físicas de hardware y laptop, y validación cruzada de aplicaciones externas no disponibles. No se dio por completado el plan global.

## Segunda tanda: ajustes verificados y correcciones dirigidas

- CONFIRMED 3D en AD096BF3…: [16/16 comprobaciones](../evidencias/interacciones/correcciones-prioritarias-20261216/ajustes-practicas-pruebas.json): apertura de 69 fichas, guía y botón de retorno visibles, foco en la tarjeta original, 5 rutas de salida con escritura comprobada, protección de archivo previo y tres rutas de reparación con criterio común. No prueba manufactura, todos los formatos ni disco lleno.
- CONFIRMED 2D en DEEB8950…: [32/32 comprobaciones](../evidencias/interacciones/correcciones-prioritarias-20261216/ajustes-2d-pruebas.json) e interfaz/exportador KiCad [2/2 objetivos](../evidencias/interacciones/correcciones-prioritarias-20261216/ctest-informes-2d.txt). Curso efectivo en informe, sin ceros ficticios, criterios legibles y sin reutilizar curvas viejas. Los rótulos neutrales del SVG corrigen un fallo intermedio de dos verificaciones de informe.
- CONFIRMED intercambio VCD/CSV independiente: [8/8 pruebas](../evidencias/interacciones/correcciones-prioritarias-20261216/vcd-csv-reapertura.txt), reconcilia 4099 eventos, ocho señales, alias, X/Z y tiempos enteros exactos, incluso por encima de 2^53. No equivale a guardar o reabrir el proyecto nativo con la traza completa.
- CONFIRMED prueba QML específica de aislamiento A→B: antes, el dibujo separado de A se reemplazaba cuando B se abría sin dibujo; después, el vínculo se corta y no vuelve a escribir sobre B. [Resultado final 36/36](../evidencias/interacciones/correcciones-prioritarias-20261216/final-esquema-qml.txt) en QML; no es un lector de pantalla o la ruta completa del producto.
- FAILED en pase intermedio de 3D [6/7 objetivos](../evidencias/interacciones/correcciones-prioritarias-20261216/ctest-ajustes-3d.txt): esquema completo 119/122. En el mismo informe pasaron las 3 comprobaciones nuevas de selección R1.b → placa → dibujo. La prueba de huella seguía exigiendo rechazar TO-220 en BJT genérico pese a la ampliación del catálogo; se mantuvieron TO-92/TO-220 positivos y se reemplazó el caso negativo por una huella de potenciómetro de tres terminales. Se reejecuta la suite, no se borra el resultado anterior.

## Cierre del corte de implementación (16 dic., 01:22)

CONFIRMED: en lab_3d.exe FDFC0E7C… se repitieron las 16 verificaciones curriculares, 69 fichas por clic Qt y teclado en las diez familias. La [suite nativa completa de esquemas](../evidencias/interacciones/correcciones-prioritarias-20261216/final-esquema-nativo.json) pasó 129/129, incluido TO-92 inline 1,27 mm, TO-220 genérico 2,54 mm, rechazo 3296W incompatible, recorrido NPN y potenciómetro e ida/vuelta por pin. Se conserva el fallo del pase anterior para trazabilidad.

En lab_gui.exe 3433A360… se repitieron 32/32 invariantes de la consola real con Qt offscreen y huella estable. Se conservan las capturas de las compilaciones identificadas. La suite seleccionada, los controles archivados y las demostraciones no sustituyen el pase completo de todos los objetivos CTest ni la validación con Windows UIA/Narrador.

PENDING: Rastro de medición de extremo a extremo entre las seis vistas, modo compacto y Narrador, trazas HDL completas guardadas dentro del proyecto, procedencia unificada del voltaje nominal/cargado/medido y estado de resolución, variantes curriculares y de catálogo, interoperabilidad externa y cierre del plan integral. No se actualizó el portable ni se acreditó paridad física/comercial.
