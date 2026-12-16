# Del circuito vacío a la placa: matriz de 147 referencias

**Unidad de revisión: una imagen, no una función desarrollada.** Hay 67 referencias con criterios de ensayo acotados, 25 con una base que revisar, 48 con una brecha concreta y 7 ilustraciones o composiciones. Varias filas comparten el mismo ensayo. Ninguna columna acredita por sí sola equivalencia visual, escala, fidelidad de instrumentos o fabricación.

## Cómo leerla

- **E · Ensayo**: hay un criterio ejecutable para el alcance indicado. Vale como prueba del recorrido únicamente cuando el informe de esa ejecución contiene las comprobaciones exigidas y pasa la validación. Sin informe, queda **sin verificar**. La columna de límites sigue vigente aunque pase.
- **B · Base parcial**: existe un punto de partida en el código. Falta probar la operación de la referencia o completar su interacción.
- **P · Pendiente**: equivalencia no demostrada en la interfaz revisada. La letra de módulo indica dónde trabajar, no que ya exista la función.
- **I · Ilustración**: composición o plano de otro equipo. Orienta el diseño; no es prueba ni requisito de compatibilidad con otro fabricante.

En cada grupo el número identifica el archivo del mismo prefijo en el manifiesto del programa. No se reutilizan las imágenes como fondos, controles ni recursos de la aplicación. El directorio local de originales es <code>D:\Proyectos\Emulador Electrónica\evidencias\referencias-visuales-20261215</code>. Los enlaces de módulo apuntan al único árbol de código. Las líneas de base son una revisión de este árbol, no afirmaciones sobre productos ajenos.

| Clave | Módulo de la aplicación |
| --- | --- |
| M | [Mesa, cámaras y acceso a espacios](../src/lab_3d/qml/Main.qml) |
| C | [Catálogo y destinos de colocación](../src/lab_3d/qml/ComponentCatalog.qml) |
| H | [Contactos físicos y avisos](../src/lab_3d/qml/BreadboardCue.qml) |
| S | [Dibujo de símbolos y redes](../src/lab_3d/qml/SchematicEditor.qml) |
| P | [Editor de placa](../src/lab_3d/qml/PcbEditor.qml) |
| K | [Huellas, cobre y exportación KiCad](../src/schematics/kicad_exporter.cpp) |
| V | [Inventario del montaje físico y CSV](../src/lab_3d/LabBridgeInventory.cpp) |
| I | [Instrumentos y conexiones](../src/lab_3d/LabBridge.cpp) |
| E | [Banco y cálculo eléctrico](../src/lab_circuit.cpp) |
| N | [Puente de ngspice](../src/ngspice_backend.cpp) |
| A | [Interacción de análisis y trazas](../src/lab_3d/qml/TecAnalysisPanel.qml) |
| D | [Procesamiento de señales y electromagnetismo](../src/dsp/em_engine.cpp) |
| U | [Arduino y entradas digitales](../src/lab_3d/qml/ArduinoBench.qml) |
| J | [Proyecto e interoperabilidad](../src/project/universal_project_ir.cpp) |

## Qué se comprueba y qué no

1. [Recorrido sin plantilla](../tests/reference_workflow_ui.inc). La mesa 12 se comprueba vacía, se añade y borra un símbolo y se ensaya Nuevo, Deshacer y Rehacer. Se dibuja un divisor 5 V / 1 kΩ / 1 kΩ; no se aplica su previsualización. Se comprueba que un NPN conserva C/B/E en el dibujo, no se ofrece como pieza de dos patillas y se puede deshacer. Se eligen cuatro agujeros de la mesa por separado. La placa importada de esa mesa debe mostrar dos componentes y la importada del dibujo debe incluir además la fuente.
2. Se cambia el contorno rectangular, se colocan huellas, se intenta una conexión de redes incompatibles y se trazan tres pistas. Guardar y reabrir el borrador y escribir KiCad se prueban en el puente C++, **no** en los selectores nativos del sistema. Al leer el informe, el verificador compara el archivo exportado con el borrador: exige seis patillas, los pares V1.1–R1.1, R1.2–R2.1 y R2.2–V1.2 en tres redes distintas, las coordenadas, las capas, los anchos y el contorno editados. La comprobación geométrica se limita a esta placa didáctica sin giros ni quiebres; no es un lector general de KiCad.
3. Se regresa a la mesa y se conectan los dos bornes desde el catálogo. Un clic sobre OUTPUT debe dar aproximadamente 2,5 V en el nodo medio y 2,5 mA de A hacia B en ambas resistencias; levantar R2.B debe llevarlo a aproximadamente 5 V y deshacer debe recuperar la lectura. Es el resultado del solver sin multímetro, no una medición de equipo real.
4. [Contactos y carga](../tests/breadboard_contacts_ui.inc) usa preparaciones separadas para validar ocupación, conexiones, carga del voltímetro y recuperación. [Barrido y cursores](../tests/bode_workflow_ui.inc) parte de un RC conocido. Esas dos preparaciones **no** se presentan como creación desde cero. Los eventos se dirigen a la ventana de Qt y a controles concretos, sin ratón global.
5. La guía «Arquitectura Liquid Glass y HIG» (50 páginas; SHA-256 03e8441d958de5cba205e80a6d7830cd2600fe89e9f7a47244176d219feaddc7), en particular sus secciones de jerarquía, accesibilidad y objetivos de escritorio de las pp. 4–13 y 30–34, se usó como referencia de jerarquía, foco, controles, reversibilidad y estado. El umbral de 28 unidades lógicas para dos acciones principales es una adaptación de escritorio, no una conversión universal de puntos. El ensayo comprueba nombre, rol, parada de tabulación, foco de búsqueda y avisos textuales concretos. En los dos accesos principales exige 4,5:1 de contraste entre los colores opacos de rótulo y fondo a escala normal; no mide la aplicación entera. No sustituye probar contraste alto, ampliación del texto, orden completo de teclado, lector de pantalla, movimiento reducido o pruebas con usuarios. No se usa la transparencia como criterio de éxito.

El dibujo independiente y la red física son documentos distintos en este recorrido: se prueba que no se pisan. El comparador se ensaya con CH1 y componentes de dos terminales R/C/CP (hasta 40) y, por separado, un Zener 1N4733A manual. Contrasta redes, polaridad, continuidad y valores sin corregir la mesa. Se distingue la comprobación en pantalla al levantar y reinsertar una patilla de los casos de cortos, polaridad y redes colgantes ensayados por API. Esto **no** demuestra sincronización bidireccional automática, comparación multipin general ni equivalencia con la PCB.

### Evidencia conservada del primer recorrido

El 15 de diciembre de 2026 a las 13:11:33 de Costa Rica se verificaron **50/50** controles del recorrido aislado, con 26 imágenes: 41 del recorrido sin plantilla y 9 adicionales de contactos. Es una corrección del primer intento de 47/50. El ensayo ahora espera que la vista se estabilice antes de pulsar sobre b12. No se usó este informe para dar por válidos ensayos añadidos después.

- Aplicación SHA-256: 7d0f11dd69607fc63d6dbb09e0061b3c3a9f89f4abe9ba5b96f7cf47686b3b60. El divisor sin voltímetro pasó de 2,4999375 V a 4,999999995 V al abrir R2.B, y volvió a 2,4999375 V tras deshacer.
- Exportación SHA-256: 4ecfca4de0706a9d8db4923355e17ea194c19d3e4ccc4e0dc38e62e6906f1572. Se cotejaron seis patillas, tres redes y tres segmentos. KiCad 10.0.3 no señaló errores, advertencias ni conexiones pendientes al comprobar una copia de bytes idénticos en un directorio aislado.
- Archivo local: <code>D:\Proyectos\Emulador Electrónica\evidencias\referencias-implementacion-20261215\contactos-verde</code>. Consulte ahí ui_test_report.json, drc.json y SHA256SUMS.txt. Los enlaces del JSON contienen rutas de ejecución originales: use los PNG del mismo nombre de la carpeta archivada, no capturas reemplazables del directorio de compilación.

### Segunda tanda archivada

El 15 de diciembre de 2026 se comprobaron **17 grupos seleccionados de 82**, no la batería completa. Los siete primeros terminaron antes de una desconexión. Los diez restantes se ejecutaron de nuevo sobre el mismo binario, sin recompilar. Los informes de la interfaz registran el SHA-256 del ejecutable 151ad60ceff29142222c5ca724479a94e45cf443f231d493c8256a293eb00720.

- Esquema: 111/111; edición en vivo: 19/19; recorrido y contactos: 61/61; análisis: 23/23. Son **214 comprobaciones y 91 imágenes**. No son 214 funciones distintas.
- Al abrir sin argumentos, un observador aislado confirmó el selector en la mesa vacía, sin piezas ni cables, y 58 controles cargados. Este dato no prueba que cada control emule todo el equipo.
- Los tres pares de terminales de la exportación de esa tanda correspondieron a tres redes. KiCad 10.0.3: cero errores, advertencias y uniones sin trazar en el divisor de 81 × 51 mm. No se generaliza a cualquier placa.
- Índice histórico: <code>D:\Proyectos\Emulador Electrónica\evidencias\referencias-implementacion-20261215\segunda-tanda\VERIFICAR-147.html</code>. Contiene 53 referencias con verificación parcial. Los resultados de esa tanda no validan cambios posteriores.

### Tercera tanda archivada

Los **17 grupos seleccionados de 82** pasaron en una misma ejecución de 309,62 s. SHA-256 del ejecutable: 9c1e86800a473d3764e63c764bbd6245c4e154c87a6c6d3ab4f99c0e3ce0b8b2. Esquema: 115/115; edición en vivo: 19/19; recorrido y contactos: 78/78; análisis: 28/28. **240 comprobaciones y 104 capturas**; 53 referencias parcialmente comprobadas. Índice: <code>D:\Proyectos\Emulador Electrónica\evidencias\referencias-implementacion-20261215\tercera-tanda\VERIFICAR-147.html</code>.

En cinco capturas nativas de la misma placa se encontraron 225/225 muestras de guía antes de trazar, 472/472 de cobre en los recorridos previstos y 0/593 en los recorridos excluidos. Estas muestras no son trazas distintas. El archivo final conservó tres pistas libres, 106,3212 mm de cobre y las tres redes previstas; KiCad 10.0.3 registró cero errores, advertencias y uniones pendientes para esa placa.

La ayuda inicial debe dar acceso a Piezas y 2D/KiCad y retirarse tras montar. El catálogo debe expresar una sola vez el prefijo; al abandonar 2,2kΩ debe quedar 2,2 con kΩ, equivalente a 2200 Ω. Al colocar RV1 en el dibujo, el cursor W es terminal lógico c y pad físico 2. No se coloca en la mesa con la herramienta de dos patillas.

En la PCB del dibujo se prueba cambiar el paso de R1 a 7,62 mm sin modificar R2 ni las redes y volver al soporte inicial de 2,54 mm. Se prueban temporalmente ambas rutas de 45° y una de 90°, se deshace cada una y se exporta el divisor con tres segmentos libres. La inspección de codos corresponde al editor, no a ese archivo final ni a un control de fabricación.

### Cuarta tanda y repetición aislada del recorrido de referencia

El primer binario (SHA-256 aadc60f2910b04c81cc9761e76b8747babf8cb5d6c3db5f07b85b898ac0e26e7) pasó **16 de 17** grupos. Falló un clic de restauración al cambiar el tamaño de la ventana. Se aisló en Qt una pérdida de clic mientras aún se mueve el panel. Se corrigió el ensayo, no el circuito: demora el único clic hasta que deje de moverse y registra la posición y el signo antes y después.

En el segundo binario (SHA-256 70fc8d674db74269ce6db439974df534dbc2678dba643902614db602c49abaa9) se ejecutó **solo el grupo 64: 87/87 comprobaciones, 43 capturas y 36 referencias verificadas en parte**. No es una aprobación conjunta de 17 grupos. El panel registró movimiento y seis transiciones antes de estabilizarse a los 233 ms, con desplazamiento 72 y centro del botón en (86,5; 621). Se verificó un clic, cambio de signo y conservación del banco. Índice: <code>D:\Proyectos\Emulador Electrónica\evidencias\referencias-implementacion-20261215\cuarta-reintento-64\VERIFICAR-147.html</code>.

En T05 el puente admite una guía, seleccionada con clics. Se comprobó el desplazamiento sin ocupar el orificio ni crear una nueva conexión, el historial y la reapertura de un proyecto previo. El rótulo del contacto ocultó buena parte del arco en la captura; la acción es verificable, pero la visibilidad del trazado quedó pendiente.

La referencia L05 se comprueba parcialmente al seleccionar R2 con el teclado en el esquema de la mesa y leer el punto de operación de CC, no una medición GDM. El divisor usa dos resistencias de 1 kΩ y CH1 de 5 V con 0,05 Ω internos. Al invertir la referencia deben cambiar de signo voltaje y corriente, nunca la potencia absorbida, el montaje ni su revisión. Al levantar la patilla B debe desaparecer el resultado de la rama en vez de mostrar un cero o la lectura anterior. Deshacer debe restaurar el estado eléctrico en una sola acción. La vista oscura de 960 × 720 se verifica solo para este inspector.

### Quinta tanda: nombre del cable y origen de las lecturas

En el primer intento (0256a82c…) se pasó 16/17 grupos y 89/91 comprobaciones en el recorrido de referencia: «Automático» aparecía recortado. Tras corregir la anchura adaptable, DB1AAC37… alcanzó 91/91, pero el conjunto se quedó en 15/17. Falló el ejercicio del 2N7000 y Windows impidió abrir un ejecutable durante la verificación de marcas (WinError 32). La repetición aislada de esta última pasó 1/1 sin sustituir el binario. No se suma al 15/17.

El siguiente binario (SHA-256 b48196445c7cf2214e66537f5b71ee17df00b3af09f1b5496c2a79a0fb9f84da) pasó **17/17 grupos seleccionados**, no la suite global. lab_3d.exe conservó el SHA-256 antes y después. lab_cli.exe cambió durante la ejecución de 717DB06A8ACBBD310585EB67473C7019306FBD7266A801296CDDCADB25BAF23B a CDBDEB8E5909EBB1978D729EB5D63986E1F66EAF510623DC7DCEB1F1DD8140E6. No se acredita un solo juego inmutable de todos los binarios. El ejercicio del MOSFET y la revisión de marcas se repitieron por separado con las tres huellas estables: 2/2, sin sumarlo al recuento de 17. Véase <code>D:\Proyectos\Emulador Electrónica\evidencias\referencias-implementacion-20261215\ctest-quinta-mosfet-cli-final.log</code>.

Sus cuatro recorridos de interfaz registraron **259 comprobaciones y 114 PNG de la misma ejecución**: 116 de esquema, 19 de sincronización, 91 desde vacío y 33 de análisis e inspección. De las 147 referencias, 56 contaban con una interacción documentada y verificada, no equivalencia completa. El aviso de contacto aún ocultó parte del puente azul sin guía, aunque el arco rojo guiado sí coincidió en 183/183 posiciones de pantalla. Véase <code>D:\Proyectos\Emulador Electrónica\evidencias\referencias-implementacion-20261215\quinta-mosfet\VERIFICAR-147.html</code>.

### Sexta tanda: ramal dibujado y montaje independiente

El recorrido asimétrico nace en una mesa vacía. Añade una tercera patilla sobre el tramo de X, cablea las diez patillas en cuatro redes y cierra el dibujo sin autoarmar. Coloca a mano cuatro resistencias (1 kΩ, 2 kΩ, 1 kΩ y 3 kΩ), dos puentes y la fuente de 5 V. La referencia óptima no se infiere de una sola lectura: con 50 mΩ en serie, X = 5 × (4000/3) / (1000 + 0,05 + 4000/3) ≈ 2,8571 V e Y = ¾ X ≈ 2,1428 V. Se contrasta la suma de corrientes y la partición de terminales antes y después de levantar R3.A, ponerla una columna fuera y corregirla. Solo se reimporta el montaje ya reparado. No se verifica autorrecuperación de alias de una red rota ni compatibilidad con símbolos arbitrarios.

**Resultados de la sexta tanda, sin mezclar ejecutables.** Tras un bloqueo inicial de compilación se probaron seis grupos nativos por separado. En el reintento, el ejecutable 597d2bba…901f80 pasó 17 de 18 grupos seleccionados y 284/288 comprobaciones de interfaz. El nuevo circuito asimétrico pasó 17/17: mover R3.A de h19 a h20 elevó X de 2,85708 a 3,33328 V y llevó Y a cero. Al volver a h19 se recuperaron las lecturas y la importación conservó X e Y. Otro cálculo por ecuaciones nodales racionales reprodujo los tres estados y comprobó el balance de potencia con residuo máximo de 4,68 × 10⁻⁸ mW. Son medidas del modelo, no del banco físico. La prueba del LED esperaba el nombre LED1 cuando el montaje había creado LED2: cuatro fallos. Informe parcial y 132 capturas: <code>D:\Proyectos\Emulador Electrónica\evidencias\referencias-implementacion-20261215\fallo-597d2bba\LEAME.txt</code>.

Con el identificador real de la pieza, la repetición exclusiva del recorrido de referencia (SHA 6fc68fcf…4da80d) pasó 99/99 comprobaciones y generó 50 PNG. El modelo de LED en serie dio 2,822445 mA. En cuatro capturas, la luminancia lineal media del centro de la lente fue 0,3195 encendida, 0,2608 invertida y 0,1248 averiada y reabierta. La insignia apareció solo en las dos últimas, a menos de 1 px del punto esperado. La placa pasó la comprobación de seis pads y el DRC de KiCad, sin conexiones pendientes. La máscara de sombras del puente azul detectó 167/183 muestras, por debajo del 95 % requerido. Por separado, el contraste cromático del eje del cable frente al fondo ubicó 183/183, frente a solo 20/183 con la obstrucción anterior. Índice del recorrido aislado (31 filas con evidencia acotada): <code>D:\Proyectos\Emulador Electrónica\evidencias\referencias-implementacion-20261215\sexta-led\VERIFICAR-147.html</code>. No se combina con la ejecución anterior para afirmar 18/18.

### Octava tanda: del montaje a la placa y al análisis por intervalo

El 15/12/2026, el ejecutable con SHA-256 **945bac8a1b817bfba4f18e150fcc5e06251538ca6e72cf4d62feeefce1957b2d** pasó **19 de 19 grupos seleccionados**, no toda la suite. La interfaz conservó su huella al comienzo y al final. Durante la ejecución cambió lab_cli.exe, de 6C6951516C0A20977B8721DC4A700AAD7C8FA1DB29B598494E328079713E58F9 a 8C609762C03E80A3D302B2DCF1FD738C98D47EAD488F39CBB868E7BECCA7065F. La evidencia corresponde al mismo binario gráfico, no a un juego invariable de todos los programas. Los cinco recorridos de interfaz suman 317 comprobaciones y 149 capturas; varias de las 66 referencias comparten pruebas. Se cuenta cada captura una vez. El intento anterior, con un error de carga del diálogo, se conserva aparte (13/19, carpeta <code>fallo-73764d59</code>). [Ver evidencia de esta tanda](../evidencias/referencias-implementacion-20261215/octava-reintento/VERIFICAR-147.html).

- **Inventario y rastreo (T07, T09, M08).** El lector independiente verificó los 45 campos por fila de dos CSV: uno con cuatro resistencias, cuatro conexiones y un canal, y otro con una resistencia, un condensador polarizado y un puente. El segundo distingue 2.200 Ω nominales de 2.215,4 Ω efectivos, y conserva orientación, tolerancia y una etiqueta textual con signo igual, coma y comillas. Se rechazaron 19 alteraciones sintéticas en memoria sin cambiar los archivos. Se comprobó el estado del LED en el inventario. Desde el esquema se probó el rastreo de una patilla insertada y el rechazo de una patilla al aire y de una conexión pendiente.
- **Actualización de PCB (A09, A10).** Se revisó el cambio de origen del dibujo a la mesa, primero cancelándolo y después validándolo y aplicándolo. Desaparecen V1 y sus dos pistas. Se conserva R1.2 a R2.1: 608 de 608 columnas con cobre visible en el tramo central, ninguna a 1 mm a ambos lados. Deshacer recupera la placa original. La inspección de píxeles no sustituye una revisión eléctrica ni mecánica.
- **Intervalo de tensión (L11).** En el GDS virtual se introdujo con teclado 0,0317 a 0,2817 ms desde el inicio del registro. El diálogo mostró 47 muestras de CH1, promedio 0,491478 V, RMS total 0,599680 V y RMS sin promedio 0,343606 V. Sus rótulos se leen completos en la captura ensayada. Falta traducir el cierre y unificar los decimales: el botón de cierre dice «Close» y la línea de tiempo usa punto, no la coma del resto. Otra comprobación, de 46 muestras y distinta adquisición, se hizo directamente contra los datos del canal. Se rechazaron intervalo insuficiente, límites fuera de rango y CH2 desconectado. No se probó arrastre de cursores ni corriente.
- **Límites de la comparación visual.** El detector estricto encontró 167 de 183 puntos del puente azul; no pasó su umbral. El contraste de color medido sobre el eje encontró 183 de 183 frente a cero en los controles. Son criterios distintos. Los resultados no certifican todos los colores, dimensiones ni estados de la interfaz.

### Séptima tanda: inventario, localización de infracciones y escalas del GDS simulado

La lista incluye componentes y cables presentes en el banco, aunque estén averiados o tengan una patilla al aire. Separa canales GPE y del generador con al menos un borne unido directamente. No cuenta aparatos no conectados, sondas independientes, módulos externos al banco, material de la PCB ni símbolos que sigan solo en el dibujo. No calcula precios. Agrupa referencias para consulta y conserva una fila CSV por instancia con sus valores y contactos, en vez de exportar una sola resistencia equivalente. Las columnas de cada borne indican su última posición y estado; una guía no es una unión. El token usa la revisión y el SHA-256 del contenido sin filtrar. La prueba de placa introduce una pista que invade R1.2 y localiza la infracción con el teclado antes de deshacerla.

**Resultados por ejecutable. No se suman como una misma prueba.**

- `6558b136ec852e248f8f92c711def2c3ec25c757a19c135d42c58a192e2ac16e`: **17 de 18 grupos seleccionados**. Pasaron por completo 4 recorridos de interfaz (262 comprobaciones, 123 capturas): esquema, sincronización, mesa/PCB y rama asimétrica. Demostraron 48 tramos de referencia. El inventario se releyó desde el CSV de 45 campos por fila (4 resistencias, 4 cables y un canal). No se ensayó el selector nativo de archivos. Bode dio 37/39. El contador partió cruces por huecos de un píxel y se descartó ese informe para acreditar referencias.
- `6edec50b84d1143f58a2c76382bf468d3dd195306ffe1f83bdbbc8f284ceecc6`: repetición **solo de Bode: 1 de 1**, 39 comprobaciones y 18 capturas de ventana, más tres imágenes directas de la señal. Acredita otros 14 tramos. Al pasar de 1 a 0,5 V/div se duplica la altura; de 200 a 500 µs/div el ciclo pasa de cinco a dos divisiones sin variar la altura. Ajuste independiente de la señal y comparación con la pantalla 3D. No demuestra estabilidad del disparo ni posiciones de canal.

De los 63 criterios de interacción, L05 requiere que el inspector y los casos de excitación pasen **en un mismo binario**. Revalidarlo conjuntamente antes de contarlo; ninguna cifra equivale a paridad visual completa.

Índices históricos: `D:\Proyectos\Emulador Electrónica\evidencias\referencias-implementacion-20261215\indice-septima-6558b136.html` y `D:\Proyectos\Emulador Electrónica\evidencias\referencias-implementacion-20261215\septima-periodo\VERIFICAR-147.html`.

## Reproducción

Desde la raíz, con el ejecutable ya compilado, ejecutar los ensayos CTest de esta revisión y después el validador. La ejecución sin parámetros solo controla integridad de la matriz, módulos y referencias de prueba. La galería se verifica localmente mediante hash de manifiesto y de cada archivo, dimensiones y decodificación; no hace peticiones web. El arranque sin argumentos se observa en una ejecución aislada sin acceder a las preferencias del usuario. Cada informe visual que se proporcione debe estar completo, con capturas contemporáneas y el mismo SHA-256 del ejecutable actual. Si un grupo falla, omita ese argumento, sin atribuir el resultado a filas que lo requieren; sin recorrido completo, omita también el DRC. La salida HTML local permite filtrar por estado y enlaza los originales, la evidencia y los límites. Omitir juntos los argumentos de KiCad y del directorio DRC permite revisar las conexiones sin ejecutar el verificador externo; en ese caso no se certifica el DRC.

```powershell
Set-Location -LiteralPath 'D:\Proyectos\Emulador Electrónica'
& 'D:\DevTools\CMake\bin\ctest.exe' --test-dir build --output-on-failure -R '^(lab3d_empty_startup|lab3d_reference_workflow|lab3d_asymmetric_workflow|lab3d_bode_ui|lab3d_live_sync|lab3d_schematic|reference_traceability)$'
if ($LASTEXITCODE -ne 0) { throw 'No validar capturas de otra ejecución.' }
& 'D:\DevTools\Python311\python.exe' -B tests\test_reference_traceability.py --gallery evidencias\referencias-visuales-20261215 --live build\test-results\live-sync\ui_test_report.json --drawing build\test-results\schematic\ui_test_report.json --asymmetric build\test-results\asymmetric-workflow\ui_test_report.json --workflow build\test-results\reference-workflow\ui_test_report.json --bode build\test-results\bode\ui_test_report.json --kicad-cli "$env:LOCALAPPDATA\Programs\KiCad\10.0\bin\kicad-cli.exe" --drc-dir evidencias\referencias-implementacion-20261215\placa-qa --html evidencias\referencias-visuales-20261215\VERIFICAR-147.html
```

### Ensayo aislado N04

No se incorporan sus PNG al manifiesto histórico de 12 vistas. La prueba usa eventos Qt de la misma ventana y mide, por separado, el montaje en 3D y las tensiones calculadas de ambos nodos. El estado E indica que existe un ensayo, no que haya un informe aprobado. No adjunte un informe fallido, anterior a este cambio ni de otro ejecutable.

```powershell
Set-Location -LiteralPath 'D:\Proyectos\Emulador Electrónica'
& 'D:\DevTools\CMake\bin\ctest.exe' --test-dir build --output-on-failure -R '^lab3d_schematic_n04$'
if ($LASTEXITCODE -ne 0) { throw 'No validar evidencia N04 de una ejecución fallida.' }
& 'D:\DevTools\Python311\python.exe' -B tests\test_reference_traceability.py --n04 build\test-results\schematic-n04\ui_test_report.json
```

## 01-Tinkercad · 20

| ID | Tipo | Módulo | Comprobaciones | Qué se exige | Lo que no se debe inferir |
| --- | --- | --- | --- | --- | --- |
| T01 | E | M | ref_blank,ref_start_hint,ref_new,ref_top_access,ref_toolbar_contrast,ref_start_hint_removed | Empezar con hoja y placa vacías, mostrar las dos formas de empezar y retirar la ayuda al montar; insertar R, Nuevo, deshacer y rehacer. | No prueba una galería de proyectos, cuentas ni nube. |
| T02 | E | C | ref_top_access,ref_catalog_open,ref_catalog_focus,ref_no_results,ref_catalog_destination,ref_catalog_unfilter | Buscar piezas, bloquear colocaciones inválidas y recorrer con flechas los destinos: todas, protoboard y solo esquema. | Se cotejan 21 tipos: 13 físicos y 8 solo en dibujo; no se equipara al catálogo completo. |
| T03 | E | M | ref_manual,ref_first_lead,asym_hand_mount | Colocar dos resistores en cuatro orificios exactos y, en un segundo circuito, cuatro en ocho orificios elegidos a mano. | No verifica autoencuadre de cualquier montaje o tamaño de mesa. |
| T04 | B | U | - | Abrir una plantilla de Arduino Uno sin sustituir de oficio la edición libre. | El banco de Arduino y sus ejemplos no demuestran paridad con Starters. |
| T05 | E | M | board_contact_wire_visual_bend,board_contact_wire_bend_undo,board_contact_wire_bend_persistence | Mover un punto intermedio de un puente, conservando terminales y red al deshacer y volver a abrir. | Una guía no conductora por puente interno, mediante clics. No implica varias curvas ni arrastre libre. |
| T06 | E | M | ref_wire_palette_custom,ref_wire_palette_restore,board_contact_palette_keyboard_wire,board_contact_palette_preserves_move | Cambiar el color del siguiente cable con flechas; comprobar seis nombres, retención del primer extremo y montaje de un puente azul. | No recolorea todos los cables existentes. La conservación de la intención de mover se comprueba en la API, no con un lector de pantalla. |
| T07 | E | V | asym_empty_inventory,asym_close_inventory_empty,asym_listed,asym_csv,asym_inventory_stale,live_inventory_ratings,live_inventory_csv,board_contact_led_inventory | Consultar cantidades, referencias y valores de las piezas montadas, sin contar el esquema que no se ha armado. | La referencia muestra una pila BAT1 de 3 V, un LED D1 y R1 de 220 Ω. Se contrastan por separado el inventario de cuatro resistencias, el condensador polarizado, la tolerancia y la etiqueta de R1, y el estado virtual del LED. No se ensaya esa pila. El CSV por instancia se comprueba en la API, no en el selector nativo de Windows. No es una cotización ni la BOM de una PCB. |
| T08 | E | C | ref_units,ref_prefix_once,ref_prefix_override,ref_si_kilo,ref_bad_value,ref_one_pf,ref_half_pf | Cambiar prefijo de 1 kΩ a 1 MΩ y volver, interpretar 2,2kΩ sin duplicar el prefijo, priorizar unidades explícitas y distinguir 1 de 0,5 pF. | Ensayo del selector, no de cada encapsulado. |
| T09 | E | E | board_contact_led_free_series,ref_led_legend,ref_led_legend_cancel | Encender y apagar la salida con el LED y la resistencia en serie ya colocados; cotejar luz y corriente calculadas. | Se comprueban la ficha de color, el orden ánodo/cátodo y la emisión del modelo; no hay calibración en candelas ni comparación con un LED físico. |
| T10 | E | E | board_contact_led_fault_anchor,board_contact_led_fault_persistence | Anclar un aviso al LED averiado, guardar el montaje ya apagado y comprobar la avería al abrirlo y la sustitución. | Umbral de ensayo temporal y daño virtual ya sucedido. No se acredita una advertencia preventiva ni una ficha de fabricante. |
| T11 | E | H | ref_divider_open,ref_divider_undo,board_contact_lift_and_solve,asym_airborne | Levantar una patilla del divisor y otra de un ramal. Identificar el contacto abierto y el cambio de tensión. | Fallo de continuidad, no todas las sobrecargas. |
| T12 | E | M | ref_source,ref_divider,asym_supply,asym_energise | Conectar ambos bornes con la salida apagada, ajustar el límite de 500 a 100 mA y pulsar OUTPUT en la GPE. | El ajuste inicial de 5 V no prueba el rango completo ni ambas fuentes. |
| T13 | B | I | - | Medir el desequilibrio de un puente Wheatstone con las puntas del multímetro. | Hay circuito y multímetro; no está verificada la secuencia completa de la captura. |
| T14 | B | I | - | Acoplar generador y osciloscopio; variar frecuencia y verificar la nueva escala de la senoidal. | Una imagen de la traza no certifica su calibración. |
| T15 | P | U | - | Programar una micro:bit y observar sus sensores ante una entrada interactiva. | Un Arduino o un sensor aislado no demuestran soporte micro:bit. |
| T16 | P | U | - | Editar bloques Arduino y observar la ejecución de ese mismo programa en la placa. | Código textual y HEX no equivalen a un editor por bloques. |
| T17 | P | U | - | Detener el programa en una línea marcada y reanudar desde ella. | Avanzar una instrucción no prueba puntos de interrupción por línea. |
| T18 | B | U | - | Vincular un error de compilación con la línea, causa y acción correctiva. | Existen diagnósticos del banco; falta probar ubicación y recuperación del error. |
| T19 | E | S | ref_physical_svg,ref_open_lead,ref_manual_undo,live_open_2d,live_open_3d,live_reinsert_3d,live_contact_history,asym_reimport,asym_reimport_history | Reimportar el montaje reparado conservando diez terminales y dos nombres de red. Deshacer y rehacer sin alterar la mesa. | También se comprueba la reinserción en vivo con una resistencia y un condensador. El borrador independiente no se actualiza solo. |
| T20 | E | P | ref_pcb_bench,ref_pcb_drawing,ref_backend_export | Pasar del montaje o dibujo al editor de placa y producir una placa KiCad local. | No realiza una publicación en Fusion ni acredita fabricación. |

## 02-LTspice · 18

| ID | Tipo | Módulo | Comprobaciones | Qué se exige | Lo que no se debe inferir |
| --- | --- | --- | --- | --- | --- |
| L01 | B | N | - | Editar R y C, iniciar un transitorio y ver la carga RC de esa misma red. | Hay transitorio y dibujo; falta una prueba del ciclo completo desde el gráfico. |
| L02 | E | S | live_value_only,live_zoom_edit,live_wrong_unit,live_range | Cambiar parámetros de fuente, resistencia y condensador identificados por referencia. | Cubre R1 y CP1, rechazo de unidad e intervalo; no cubre todos los campos de la fuente ni un transitorio. |
| L03 | E | C | ref_arm,ref_one_pf,ref_half_pf,ref_catalog_cancel | Elegir R y C con sus unidades y cancelar sin introducir componentes fantasma. | No equivale a una biblioteca comercial de modelos. |
| L04 | B | I | - | Elegir un nodo en el esquema y trazar su tensión respecto de una referencia conocida. | Las sondas físicas no prueban el gesto directo sobre cualquier red del esquema. |
| L05 | E | S | ref_dc_probe,ref_dc_reverse,ref_dc_compact,ref_dc_restore,ref_dc_open,ref_dc_repaired,dc_static_t0,dc_static_shield_only,dc_static_ch2_wired,dc_static_output_off,dc_static_constant,dc_static_gpe_ch2,dc_static_gpe_return_only,dc_static_gpe_ch2_off,dc_static_gpe_zero_ripple | Inspeccionar corriente con signo, invertir la referencia y distinguir punto de operación CC de la solución estática en t = 0. | Lectura calculada de un resistor. No es RMS, traza temporal ni medición del multímetro. Las excitaciones de control se preparan por API. |
| L06 | P | S | - | Arrastrar de una red a otra y ver la diferencia ordenada V(a)−V(b). | El voltímetro del banco no verifica el arrastre entre redes 2D. |
| L07 | B | I | - | Mover la referencia de una sonda y ver qué medida cambia y cuál no. | Comprobar la referencia real y no asumir que toda tierra es el mismo nodo. |
| L08 | E | A | bode_zoom,bode_rerun | Acercar un intervalo de la gráfica y recuperar el barrido completo tras cambiar el circuito. | Prueba de Bode; no acredita transitorio y esquema simultáneos. |
| L09 | P | A | - | Apilar una gráfica de corriente y otra de tensión con origen de tiempo común. | Magnitud y fase del mismo barrido no son dos señales temporales. |
| L10 | E | A | bode_markers,bode_key | Mover dos cursores y leer coordenadas y diferencia con ratón y teclado. | Se ensaya frecuencia, no tiempo y tensión. |
| L11 | E | I | ref_interval_acquired,ref_interval_invalid,ref_interval_dialog | Seleccionar un intervalo y calcular su promedio y RMS con unidades de la traza. | Delimitación numérica en milisegundos sobre una captura virtual de tensión en CH1. Tiempo relativo al inicio del registro, no al disparo. No incluye arrastre gráfico, corriente, firmware ni calibración física. |
| L12 | P | A | - | Agregar y editar una expresión que combine dos trazas, con control de unidades. | La selección de canal no es un lenguaje de expresiones. |
| L13 | P | A | - | Conservar varias curvas etiquetadas por el valor del parámetro barrido. | Recalcular una sola curva no cubre esta interacción. |
| L14 | P | N | - | Asociar un símbolo seleccionado a un subcircuito SPICE externo compatible. | Un exportador de netlist no verifica la vinculación interactiva. |
| L15 | P | N | - | Reordenar pines del modelo y rechazar omisiones, duplicados o polaridad incompatible. | Importar el archivo sin validar sus terminales no basta. |
| L16 | P | S | - | Generar desde el modelo un símbolo editable que preserve todos sus pines. | Un símbolo genérico de dos pines no constituye una conversión. |
| L17 | B | A | - | Modificar grosor, estilo y legibilidad de cursores y trazas sin cambiar la señal. | Hay cursores; no está verificado un editor de estilos persistente. |
| L18 | E | A | bode_ch1,bode_ch2_rc,bode_markers,bode_expired,bode_oracle,bode_clamp,bode_hidden,bode_probe | Comparar magnitud y fase de CH1 y CH2; distinguir canal apagado, pinza, sonda desconectada y referencia a tierra; caducar datos tras editar. | El ensayo de corte RC no acredita estabilidad de lazo ni márgenes para cualquier amplificador. |

## 03-KiCad · 31

| ID | Tipo | Módulo | Comprobaciones | Qué se exige | Lo que no se debe inferir |
| --- | --- | --- | --- | --- | --- |
| K01 | E | J | sch_cp_project_reopen,sch_project_history,sch_project_invalid,ref_backend_roundtrip | Crear, guardar y reabrir un documento que agrupe esquema, PCB, simulación y recursos. | Se verifican dos documentos separados: banco con esquema y borrador de placa, no un gestor unificado. |
| K02 | E | S | ref_new,ref_draw,asym_blank,asym_symbols | Empezar en blanco, girar una fuente y escribir los valores de cuatro resistencias sin plantilla. | No prueba jerarquía de hojas ni componentes arbitrarios. |
| K03 | E | S | ref_draw,ref_catalog_open,ref_catalog_to_drawing,ref_npn_terminals,ref_cancel_npn,ref_catalog_pot,ref_pot_to_drawing,ref_pot_terminals,ref_cancel_pot | Elegir símbolos compatibles y colocarlos mediante clic o teclado sin plantilla. | Comprueba el divisor, Q1 con colector/base/emisor y RV1 con extremos y cursor. No prueba una biblioteca externa. |
| K04 | P | S | - | Dibujar un símbolo nuevo con patillas, números y tipos eléctricos editables. | Elegir un símbolo existente no es crearlo. |
| K05 | E | K | sch_manual_footprint_open,sch_manual_footprint_history,sch_manual_footprint_invalid,ref_pcb_nets,ref_pcb_footprint,ref_pcb_footprint_undo,ref_pcb_mechanical_profiles | Cambiar solo la huella de R1, comprobar que los perfiles conocidos pasan de uno a dos, preservar las redes y deshacer. | El cambio de alcance mecánico se prueba en R1 axial. La correspondencia de seis patillas se revisa en el divisor. |
| K06 | E | S | sch_reject_dangling,sch_reject_short,sch_reject_bypass | Ejecutar comprobación de reglas eléctricas y distinguir pin flotante, conflicto y corto. | La detección en la vista previa del montaje es parcial; no equivale a ERC completo ni a todo conflicto entre salidas. |
| K07 | P | S | - | Seleccionar un error de ERC y enfocar el pin exacto culpable en la hoja. | Un mensaje global sin salto no reproduce la referencia. |
| K08 | B | N | - | Distinguir símbolos con modelo simulable de los que solo tienen dibujo. | El catálogo y el motor existen; no está probada la correspondencia global. |
| K09 | P | N | - | Seleccionar un modelo SPICE externo y mostrar versión y terminales antes de usarlo. | Sin equivalencia demostrada del diálogo. |
| K10 | P | N | - | Cruzar visualmente números de pin, roles y orden de un modelo SPICE. | La revisión de cobre no certifica el pinout SPICE. |
| K11 | B | N | - | Ajustar paso temporal, inicio y fin, y diagnosticar valores fuera de rango. | Barrido AC y transitorio requieren controles distintos. |
| K12 | B | A | - | Mostrar formas de onda con canales, resultados, errores y estado de ejecución. | Falta demostrar el conjunto de operaciones sobre una traza arbitraria. |
| K13 | P | S | - | Anotar tensiones de operación sobre las redes sin confundir nombres con medidas. | Las etiquetas de red no constituyen una lectura. |
| K14 | E | A | bode_expired,bode_rerun | Invalidar el resultado al variar un componente y recalcular con la nueva revisión. | Recalcular no demuestra ajuste continuo arrastrando un deslizador. |
| K15 | E | P | ref_contour,ref_place_pcb,ref_route | Diseñar una placa rectangular y situar y conectar huellas manualmente. | Dos caras y conjunto de huellas acotado. |
| K16 | E | P | ref_pcb_drawing,ref_pcb_nets | Traer del dibujo no aplicado seis conexiones de pad sin confundirlo con la mesa. | Pendiente revisar conflictos de ediciones posteriores y cambios cruzados. |
| K17 | E | P | ref_bad_trace,ref_pcb_45,ref_pcb_45_flip,ref_pcb_90,ref_pcb_free,ref_route,ref_track_undo | Trazar pad a pad a 45°, invertir el codo, trazar a 90° y volver a libre; rechazar redes incorrectas, deshacer y rehacer. | No acredita empuje de pistas, vías o ajuste de longitudes. |
| K18 | E | K | ref_backend_reject,ref_bad_trace | Rechazar cobre entre redes ajenas y exportación con una pista ausente. | Verificación local; no sustituye un DRC de fabricación. |
| K19 | P | P | - | Crear reglas de separación y ancho por clases de red y ámbito. | Elegir grosor en una lista no es un editor de reglas. |
| K20 | P | P | - | Crear y editar huellas con pads, taladros y orientación propios. | Colocar una huella existente no modifica su definición. |
| K21 | P | P | - | Girar una vista 3D de la PCB que refleje el contorno y cada colocación. | La protoboard 3D no es una PCB 3D. |
| K22 | P | P | - | Trazar una vista física de placa con materiales e iluminación verificables. | No considerar una vista de banco como render de PCB. |
| K23 | P | J | - | Importar un esquema gEDA y comprobar redes, valores y referencias. | Sin correspondencia demostrada de formato y revisión. |
| K24 | P | J | - | Importar una PCB PADS y verificar huellas, capas y cobre. | No inferir compatibilidad de la exportación KiCad. |
| K25 | P | P | - | Inspeccionar Gerber por capa, orientación y registro de taladro. | Exportar un diseño editable no abre Gerber. |
| K26 | P | S | - | Configurar hoja, cajetín, escala y datos del autor antes de dibujar. | Nuevo limpia el lienzo, no configura una hoja técnica. |
| K27 | E | S | ref_new,ref_draw | Colocar símbolos sin conexiones previas y poder comenzar otra vez. | El ensayo no reproduce la biblioteca completa. |
| K28 | E | S | ref_draw,ref_network_labels,asym_label,asym_branch,asym_design | Dar nombres X e Y, conectar una patilla al tramo de un cable existente y distinguir diez terminales en cuatro redes. | Se pulsa un tramo limpio, no un cruce ambiguo. El color por sí solo no demuestra conectividad. |
| K29 | E | P | ref_contour | Cambiar ancho y alto del contorno en milímetros sin alterar los pads. | Contorno rectangular; no polígono libre, ranura ni arco. |
| K30 | E | P | ref_place_pcb,ref_pcb_history | Colocar por coordenadas, girar, deshacer y restablecer las ubicaciones elegidas. | Prueba V1, R1 y R2; no valida todo encapsulado. |
| K31 | P | P | - | Generar fotoplot y archivos de perforación con selección de capas y comprobación posterior. | El archivo .kicad_pcb no es una salida Gerber. |

## 04-ngspice · 16

| ID | Tipo | Módulo | Comprobaciones | Qué se exige | Lo que no se debe inferir |
| --- | --- | --- | --- | --- | --- |
| N01 | P | N | - | Separar entrada de comandos, barrido NMOS, estado y cancelación de la gráfica. | No se confirmó una consola WinGUI equivalente integrada. |
| N02 | B | N | - | Mostrar circuito cargado, configuración, eventual error y resultado del motor. | Hay puente de simulación; falta comprobar la experiencia de consola. |
| N03 | P | N | - | Mantener juntos terminal, instrucciones de simulación y curva de amplificador operacional. | Un panel de Bode no reemplaza una consola interactiva. |
| N04 | E | E | sch_n04_draw,sch_n04_preview,sch_n04_topology,sch_n04_jackets,sch_n04_two_taps,sch_n04_undo | Dibujar y montar una cascada RC no polar de dos etapas desde cero, contrastar dos tensiones en la misma rejilla temporal y deshacer. | Un circuito de CH1 con 1 kΩ, 2,2 kΩ, 100 nF y 47 nF. Tensiones calculadas por MNA en una copia de la mesa montada, sin sondas ni adquisición, no ngspice ni paridad de gráficos. La holgura compara tres mallas de cables, no todo el montaje. |
| N05 | E | A | bode_auto,bode_ch2_rc,bode_markers | Mostrar respuesta RC en AC con frecuencia, magnitud y fase legibles. | La interacción no prueba que cada punto provenga de ngspice. |
| N06 | B | A | - | Leer las curvas de un barrido con fondo claro y leyendas distinguibles. | Comprobar contraste, leyendas y curva NMOS específica. |
| N07 | P | N | - | Vincular transitorio y transferencia DC del mismo inversor entre ventanas. | No mezclar modo AC ni secuencia lógica con el barrido DC. |
| N08 | P | A | - | Variar una dimensión y conservar familias de salida, ganancia y consumo. | Repetir un barrido descartando el anterior no es equivalente. |
| N09 | P | A | - | Graficar ganancia máxima frente a alimentación y rastrear el origen de cada punto. | Se requiere una métrica por ejecución, no el máximo de una sola curva. |
| N10 | P | A | - | Superponer 27 corridas de magnitud y fase con selección de series. | Una curva de dos canales no prueba una familia paramétrica. |
| N11 | E | A | bode_auto,bode_markers,bode_zoom,bode_key | Recorrer puntos discretos de un barrido logarítmico y restablecer escala. | Ensayo visual del barrido; no prueba el origen numérico de cada muestra. |
| N12 | P | A | - | Comparar modelos o circuitos en un plano AC común y mantener su procedencia. | Comparar dos nodos de un RC no compara dos modelos. |
| N13 | I | N | - | Observar el reparto de espacio entre consola, gráfico y editor. | Composición documental, no una sola función nativa que marcar como implementada. |
| N14 | I | N | - | Conservar relación entre esquema, netlist y gráfica del inversor como criterio visual. | Composición, no prueba que una sola aplicación ofrezca esas tres superficies. |
| N15 | I | N | - | Distinguir selección, configuración y lanzamiento en programas auxiliares. | DuSpiceStart y DuSpicePlot no forman parte del motor ngspice. |
| N16 | I | N | - | Examinar la salida del amplificador y la posibilidad de inspeccionar sus datos. | La interfaz de Gnuplot y DuSpice es un ejemplo externo. |

## 05-Altium · 25

| ID | Tipo | Módulo | Comprobaciones | Qué se exige | Lo que no se debe inferir |
| --- | --- | --- | --- | --- | --- |
| A01 | B | J | - | Crear un proyecto con nombre, tipo y ubicación explícitos. | No hay prueba de flujo empresarial ni de sincronización remota. |
| A02 | E | S | ref_new,ref_blank | Crear una hoja realmente vacía y comprobar el historial. | Una hoja no incorpora todos los tipos de documento de Altium. |
| A03 | E | C | ref_catalog_npn,ref_catalog_to_drawing | Filtrar transistores por familia, encapsulado y parámetros técnicos. | Prueba de búsqueda por familia NPN y selección de destino, no de filtrado paramétrico ni encapsulado. |
| A04 | B | K | - | Comparar alternativas de huella para un MLCC 22 nF ±5 %, 16 V, X7R, 0603 SMD, con vista del encapsulado. | La foto muestra un capacitor no polarizado. El cambio de huella axial de R y las pruebas con CP radial no prueban este MLCC ni la selección entre perfiles IPC y del fabricante. |
| A05 | E | C | ref_arm,ref_first_lead,ref_keep_pending,ref_manual | Elegir parámetros antes de insertar; el primer clic no termina la colocación. | Prueba física de dos terminales, no una hoja de propiedades universal. |
| A06 | E | S | live_value_only,live_history,live_range | Cambiar valor y unidad de una resistencia colocada sin perder sus contactos. | Cubre lectura, cambio a 2,2 kΩ y deshacer en R1; no acredita todas las familias de piezas. |
| A07 | E | S | ref_network_labels,ref_pcb_nets | Identificar por texto tres redes y comprobar la correspondencia de sus pads. | No prueba renombrado global ni redes jerárquicas. |
| A08 | B | P | - | Localizar el mismo objeto al seleccionarlo desde esquema y PCB en ambas direcciones. | La selección 2D↔protoboard no equivale a selección 2D↔PCB. |
| A09 | E | P | ref_eco_preview,ref_eco_cancel | Agrupar altas, bajas y cambios de terminal de una actualización antes de aceptarla. | Al cambiar del esquema a la mesa: revisar V1 y sus dos pistas retiradas, y una pista compatible. No se comprueban todas las altas ni las sustituciones entre huellas. |
| A10 | E | P | ref_eco_preview,ref_eco_cancel,ref_eco_validate,ref_eco_apply,ref_eco_undo | Validar cada cambio de ingeniería, revisar conflictos y aceptar o cancelar la lista. | Validación del conjunto y aplicación reversible en una sola acción. No hay aquí aceptación por fila ni resolución automática de conflictos mecánicos. |
| A11 | E | P | ref_contour | Editar el tamaño físico de placa y comprobar que la topología se conserva. | Sin edición libre de bordes curvos. |
| A12 | E | P | ref_place_pcb,ref_pcb_history,ref_pcb_mechanical_scope | Colocar tres huellas sin generar cobre implícito; al completar las pistas, separar conectividad y cobertura de perfiles físicos. | Solo una de estas tres huellas tiene el perfil verificado. El DRC de cobre no equivale a una revisión de montaje. |
| A13 | E | P | ref_route,ref_bad_trace,ref_track_undo | Trazar con estado de pendientes, identificar pares incompatibles y corregirlos. | No se acredita enrutado diferencial ni impedancia controlada. |
| A14 | B | K | - | Visualizar holgura de la pista durante su desplazamiento y el objeto conflictivo. | Un chequeo de distancia posterior no es una previsualización continua. |
| A15 | P | P | - | Gestionar zonas de cobre, prioridad y recálculo de rellenos. | El cobre manual entre pads no crea polígonos. |
| A16 | P | P | - | Configurar una matriz de separación por clases de red y validarla en placa. | No sustituir normas del usuario por una constante fija. |
| A17 | P | P | - | Filtrar por consulta combinada de objeto, red y capa. | Ocultar una cara de cobre no es un motor de consultas. |
| A18 | E | P | ref_pcb_violation_location,ref_pcb_violation_focus,ref_pcb_violation_undo | Elegir una infracción y localizar en el lienzo el punto y el objeto afectado. | Una pista frontal entre V1.1 y R1.1 invade R1.2; se comprueba foco por teclado, posición y reversibilidad. No cubre otras reglas, objetos ni capas. |
| A19 | P | P | - | Inspeccionar el PCB montado en una escena 3D propia, con zoom y giro. | No se cuenta el 3D de protoboard ni una exportación externa. |
| A20 | P | P | - | Mover un plano de corte y leer la superposición de capas y componentes. | No confundir con el corte de un fusible en otro módulo. |
| A21 | B | A | - | Seleccionar señales de simulación, ver sus ejes y añadir una gráfica independiente. | La evidencia de Bode se limita a un escenario RC. |
| A22 | P | P | - | Seleccionar capas Gerber, formato y aperturas antes de generar. | Un diseño KiCad editable no es una entrega CAM. |
| A23 | P | P | - | Separar perforaciones metalizadas y no metalizadas y verificar unidades y origen. | No se confirma un generador NC Drill. |
| A24 | P | P | - | Revisar el conjunto de archivos de fabricación y su versión antes de publicar. | El bloqueo de una sola placa incompleta no aprueba el paquete. |
| A25 | P | P | - | Generar una hoja superior con cotas, leyenda, escala y referencias de fabricación. | Una captura del lienzo no es un plano acotado. |

## 06-RFSpice · 20

| ID | Tipo | Módulo | Comprobaciones | Qué se exige | Lo que no se debe inferir |
| --- | --- | --- | --- | --- | --- |
| R01 | P | S | - | Situar una línea de transmisión con terminales de señal, retorno y parámetros distribuidos. | Un conductor ideal no equivale a un modelo RF. |
| R02 | P | A | - | Definir puertos de red y referencia de impedancia individual. | CH1 y CH2 de osciloscopio no definen puertos S. |
| R03 | E | A | bode_auto,bode_ch2_rc,bode_invalid_api | Editar límites y densidad de un barrido y rechazar límites inválidos. | Prueba AC y validación del puente; no certifica análisis de red RF. |
| R04 | E | A | smith_sweep,smith_formats | Leer una misma muestra de S₁₁ con formatos rectangular, polar y dB/fase. | Un puerto ideal. No acredita conversión Touchstone ni parámetros multipuerto. |
| R05 | E | A | smith_sweep,smith_response | Representar magnitud y fase de S₁₁ frente a frecuencia y seleccionar una muestra. | Es una carga R+jX fija sobre una línea ideal; no una lectura de analizador de redes. |
| R06 | E | A | smith_line,smith_cursor,smith_key,smith_matched,smith_sparse | Ubicar S₁₁ complejo en la carta de Smith y seguir el cursor con teclado. | La carta describe la línea ideal, no el electromagnetismo de la placa trazada. |
| R07 | E | A | smith_sweep,smith_cursor,smith_formats,smith_z11,smith_z11_table | Examinar gráfica y tabla de Z₁₁ real e imaginaria con frecuencia, cursor y unidades. | Un puerto de una línea ideal; no se prueba multipuerto ni calibración de un instrumento físico. |
| R08 | P | A | - | Seleccionar S₁₁, S₁₂, S₂₁ y S₂₂ de un dispositivo de dos puertos. | No hay prueba de la matriz S interactiva. |
| R09 | P | D | - | Dimensionar una línea microstrip con propiedades del sustrato y frecuencia. | La escena de PCB no resuelve impedancia de microstrip. |
| R10 | P | S | - | Asociar parámetros geométricos y de pérdidas a la instancia de microstrip. | No hay evidencia de un modelo editable por instancia. |
| R11 | P | S | - | Cablear los cuatro puertos de un acoplador híbrido con referencias explícitas. | No aproximarlo con un símbolo bipolar genérico. |
| R12 | P | A | - | Comparar señales temporales diferenciadas de los cuatro canales del acoplador. | Dos sondas de banco no prueban esa topología. |
| R13 | E | M | ref_manual,ref_divider,ref_divider_open,ref_divider_undo,asym_kcl | Comparar un divisor y un ramal de cuatro resistores con sus soluciones analíticas. Contrastar tensiones, corrientes y límite de CH1. | Se consulta el motor DC; no es un osciloscopio calibrado ni un divisor RF. |
| R14 | B | E | - | Mostrar tensiones de nodo y corrientes de rama en una tabla DC con referencias. | El solucionador entrega magnitudes; su tabla completa no está probada en pantalla. |
| R15 | E | I | ref_gds_vertical | Ajustar V/div y posición de canal en el osciloscopio virtual y comprobar la traza. | Se verifica la escala vertical del GDS simulado con una senoide de 1 kHz, no la posición de canal ni la equivalencia de los mandos físicos. |
| R16 | E | I | ref_gds_vertical,ref_gds_timebase | Cambiar tiempo por división, confirmar período aparente y estabilidad del disparo. | Se verifica la escala horizontal y la constancia de la altura de la traza en el simulador. No prueba estabilidad de disparo, firmware ni equipo físico. |
| R17 | E | A | bode_ch2_rc,bode_gds,bode_rerun | Barrido en frecuencia con amplitud y fase; verificar la superposición GDS tras calcular. | No acredita una medición de laboratorio físico ni todos los modos RF. |
| R18 | B | D | - | Seleccionar ventana, intervalo y escala del análisis de Fourier. | Existe FFT; falta comprobar el diálogo y la referencia de salida. |
| R19 | P | D | - | Verificar armónicos de frecuencia intermedia de un mezclador BJT no lineal. | Una FFT genérica no valida el mezclador. |
| R20 | B | U | - | Alinear transiciones digitales por canal, escala y cursor temporal. | Comparar con la ejecución real del programa y no solo con un ejemplo. |

## 07-Fritzing · 5

| ID | Tipo | Módulo | Comprobaciones | Qué se exige | Lo que no se debe inferir |
| --- | --- | --- | --- | --- | --- |
| F01 | E | E | board_contact_led_free_series,board_contact_led_reverse_dark | Montar físicamente un LED virtual en serie con un resistor, invertir el sentido y contrastar emisión y corriente. | Inversión por la API del banco. No incluye fotometría ni la biblioteca de componentes completa. |
| F02 | E | I | board_contact_ch1_loaded_divider | Medir en paralelo e identificar la carga de entrada de 10 MΩ sobre el divisor. | Conexión del GDM por API de prueba; no dos clics reales de puntas ni el mismo circuito de pilas. |
| F03 | B | I | - | Interrumpir la rama e insertar el amperímetro en serie; distinguir sobrecarga. | No se probó esta sesión la conexión manual de todas las bananas. |
| F04 | B | U | - | Cruzar las entradas, salidas y alimentación de una NAND con su símbolo y encapsulado. | La ejecución digital no demuestra que cada pin se exporte correctamente. |
| F05 | E | C | ref_catalog_npn,ref_catalog_to_drawing,ref_npn_terminals,ref_cancel_npn | Señalar componentes sin modelo físico mediante texto y estado deshabilitado, además del color. | Se advierte que el NPN no se coloca en la protoboard. Que pueda dibujarse no demuestra la simulación del transistor. |

## 08-Multisim · 12

| ID | Tipo | Módulo | Comprobaciones | Qué se exige | Lo que no se debe inferir |
| --- | --- | --- | --- | --- | --- |
| M01 | E | H | board_contact_1764_and_strict_decode | Distinguir coordenadas válidas y contactos de la protoboard. | Inventario del modelo local; no se atribuye esta geometría al manual de NI. |
| M02 | E | C | ref_catalog_open,ref_no_results,ref_arm | Buscar y elegir una pieza antes de colocarla; responder si no hay resultados. | Selector emergente en lugar de la bandeja de NI. |
| M03 | E | H | ref_first_lead,ref_keep_pending,board_contact_busy_keeps_origin,board_contact_repeat_on_origin | Recordar el primer agujero y rechazar el ocupado o el doble clic inicial sin consumir la operación. | Comprobar además la señalización visual en cada tema. |
| M04 | E | M | ref_manual,ref_views_restored | Cerrar la selección, mostrar el montaje libre y conservarlo al cambiar de vista. | No se presupone una lista obligatoria de componentes pendientes. |
| M05 | B | H | - | Comparar paso físico y cantidad de pines con los agujeros antes de insertar. | Dos terminales manuales no cubren huellas multipin o incompatibles. |
| M06 | E | H | board_contact_strip_vs_jumpers,board_contact_reject_seated_wire,asym_jumpers,board_contact_trace_wire_nets,board_contact_trace_nonconductor,board_contact_trace_split_rail | Distinguir tiras y puentes y comprobar dos cables que cruzan la ranura central sin ocupar el mismo contacto. | Rastreo: dos tiras de cinco contactos y riel partido de 21 a 42 con puente. No se demuestra autoruteo de todos los puentes. |
| M07 | B | S | - | Mantener números y roles de cada pin al representar una red lógica multipin. | El ensayo director cubre solo dos contactos por resistor. |
| M08 | E | H | ref_physical_svg,ref_open_lead,ref_manual_undo,live_3d_target,live_svg_target,live_busy_hole_3d,live_busy_hole_2d,asym_trace_live_contact,asym_trace_refuses_airborne,asym_trace_refuses_pending | Seleccionar el cuerpo de R1 y rastrear R3.A desde el esquema hasta la tira de la protoboard. | También se exige rechazar una patilla levantada, una conexión a medias y un orificio ocupado. No prueba cada pin de un integrado. |
| M09 | E | H | ref_pcb_bench,ref_pcb_nets,board_contact_compare_contact_partition,board_contact_compare_live,board_contact_compare_open_short_dangling,board_contact_compare_polarity,board_contact_compare_nonpolar,board_contact_compare_retains_preview,board_contact_compare_zener_manual,board_contact_compare_zener_negatives,asym_empty_after_drawing,asym_equal,asym_misplaced,asym_restored | Comparar dibujo y mesa sin autoarmado; localizar R3.A una columna fuera y cotejar la reparación, cortos y discrepancias del Zener. | CH1, R/C/CP y 1N4733A manual. Hay fallos adicionales por API. La placa impresa se revisa por separado. |
| M10 | I | I | - | Examinar la correspondencia física entre terminales del banco de enseñanza NI y referencias externas. | Lámina de cableado de otro hardware; no acredita integración NI. |
| M11 | I | I | - | Conservar identificación y orden de los grupos de señales en la documentación de conexiones. | Plano de hardware, no captura de una orden de software. |
| M12 | I | I | - | Relacionar instrumentos de enseñanza con sus terminales y tierras físicas. | No se infiere compatibilidad con el equipo NI del diagrama. |
