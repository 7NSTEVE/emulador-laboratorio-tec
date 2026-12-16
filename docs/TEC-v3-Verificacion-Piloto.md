# Evidencia de la primera implementación TEC v3

## H0: inventario ejecutable y repetible

Dos pasadas en solo lectura sobre la copia TEC: 1.758/1.758 archivos con SHA-256, 39 categorías y cero errores de índice. Ambas reprodujeron la misma huella de manifiesto:
85e05d382e9c8718d14c3d1f946674ef193069e16071d1aca9323f3707fe85fd.

Se verificaron 83 contenedores y 5.361 miembros en primera capa, incluidos los 1.030 del subconjunto de la especificación. Se calcularon 5.313 huellas de miembros. Los 31 miembros F3D con códec no disponible y los 17 del 7z biomédico están listados, no hasheados individualmente. Los archivos físicos contenedores sí tienen huella. Evidencia: H0-corpus-primera.json y H0-corpus-segunda.json.

## H1: piloto Multisim

Proyecto MS14 sintético con conexiones reales en CiComponent/CiPort/CiNode y bloques DCL. El adaptador usa el lector nativo, no el nombre ni la huella para asociar un circuito. Importación, edición de R2 y reimportación en formato TEC: 3,333333 V a 2,500000 V. ngspice corroboró los dos valores con una diferencia absoluta máxima de 0,000000334 V (incluye redondeo de su salida). La huella del MS14 original no cambió. Evidencia: H1-MS14-patron-evidencia.json y H1-MS14-divisor-editado.tec.json.

Cobertura real: 39/39 contenedores leídos, 38 con proyección de topología y uno sin registros de componentes. Hay 2.822 registros de origen y 430 elementos R/V proyectados; ningún circuito completo está resuelto con este piloto. Un elemento proyectado no equivale a un circuito listo para simular. Evidencia reproducible: H1-MS14-cobertura-validada.json.

## H1: piloto Proteus

Dos PDS reales, ocho miembros. Se interpretaron 103 instancias, 327 pines y 255 polilíneas de cable en el perfil observado 813/830. Se vincularon 303 pines mediante punteros; 24 no tenían puntero asignado. Los 510 extremos de cable se contabilizaron sin discordancias: 303 enlaces de pin y 207 incidencias de nodo. Los grupos por etiquetas coincidentes son hipótesis separadas. No se ejecutó un modelo ni se verificó una red completa contra un netlist de la aplicación original. Evidencia: proteus_evidence.json.

## Qué falta para cerrar H1

Un archivo de referencia exportado desde Proteus con la conectividad de cada proyecto, y una comparación de pines/redes y de estados esperados, permitirían validar las uniones por etiqueta y el resto del DSN. En Multisim, ampliar los elementos y resolver terminales que actualmente se reportan abiertos o ambiguos; después contrastar con la herramienta de origen. La salida editable del piloto es TEC JSON, no un escritor MS14 ni PDS.

Los resultados de este informe corresponden al piloto previo a su incorporación al repositorio único. Consulte TEC-v3-Uso.md para las rutas y pruebas actuales. Los planes 1 y 2 no se reanudaron.
Pruebas integradas de este piloto: 39/39 con Python 3.11 y el lector nativo MS14. Resultado y nombres de prueba en VERIFICACION-v3-tests.log.


## Primera ampliación verificada, 2026-12-13

En el árbol único se añadió un punto de entrada para seis adaptadores, un registro de evidencia por formato/versión/dirección/alcance y un importador SPICE R/V DC. Los informes quedaron en build/test-results/interoperabilidad: corpus-integrado-final.json, matriz-evidencia-v3-final.json y la evidencia de cada frente.

| Frente | Confirmado | No inferir |
|---|---|---|
| Inventario | 1.758 archivos, 39 categorías, 83 contenedores, 5.361 miembros de primera capa, 5.344 hashes de miembros y 17 solo listados en 7z. Dos pasadas idénticas con Python 3.14. | No es todo Drive; no equivale a importación. |
| Multisim y Proteus | 39 MS14, 38 con 2.822 registros, 34 cambios numéricos y 4 alias. 2 PDS con 103 instancias, 66 puertas combinacionales reconocidas y 6 redes conocidas. | Ningún MS14 real listo para DC completo. Proteus no tiene paridad secuencial, escritor nativo ni equivalencia topológica completa. |
| MATLAB y Simulink | 23 .m, 9 SLX, 185 miembros, 148 relaciones, 151 bloques. Se reempaquetaron 9/9 sin cambiar bytes internos y se reimportaron seis ediciones Gain. Un caso cotejado con 501 muestras. | Tres modelos necesitan variables de workspace; no se ejecutó MATLAB ni se certificó Simulink. |
| Digital | 80 entradas (56 fuentes/trazas y 24 auxiliares), 184 referencias y dos VCD. Cinco muestras del sumador comprobadas. | Multiplicador sin valor final: la captura termina antes de done=1. El ELF x86-64 no se ejecutó. |
| CAD y GeoGebra | 36 miembros F3D con SHA-256 y 14 relaciones, 61 objetos GGB y 9 barridos; malla STL de 48.740 triángulos. | No hay CAD paramétrico ni volumen fiable del STL no manifold. No se ejecutó JavaScript. |
| Documentos | 60 paquetes Office, 4.263 partes, 4.082 relaciones internas, 48 externas no abiertas; 1.493 cabeceras PDF/multimedia; 10 fuentes Python inspeccionadas. | No hay visor, recálculo Office, reproductor o ejecución del proyecto Python. |
| SPICE | Divisor con archivo auxiliar: 3,333333 V → 2,5 V, corroborado por ngspice 47. JSON neutral reimportado con fuentes intactas. | Caso R/V DC; no demuestra compatibilidad general de dialectos. |

Ningún resultado de esta ampliación acredita paridad N9 con un proveedor. No se habilitaron todos los formatos propuestos ni se reanudaron los planes 1 y 2.

## Segunda ronda: pruebas de edición y modelos de referencia

El adjunto del 13 de diciembre a las 09:48 CR es idéntico al anterior; se trabajaron brechas diferenciadas en el mismo árbol en lugar de repetir el inventario.

- SPICE AC: filtro R/C lineal de 1 kΩ, edición C1 de 100 a 200 nF y reimportación de un .cir nuevo. Frecuencias de corte teóricas 1.591,55 y 795,77 Hz. Cotejados 41 puntos complejos por estado con ngspice 47; error máximo 8,1×10⁻¹⁶ V. No se acredita ningún dialecto completo.
- Verilog: 5/5 productos en Icarus Verilog 13.0, traza de 172 ciclos, done de un ciclo y 32 ciclos de latencia. El caso 0xffffffff² conserva 64 bits; el caso 3×2 entrega 6. Son fuentes de prueba nuevas, no ejecución del corpus; la VCD original queda inconclusa.
- Simulink: workspace literal ligado al SHA-256 del modelo. Cinco SLX autocontenidos se convirtieron en copias simbólicas, se verificó el rechazo sin valores y se recuperaron 2.505 muestras iguales al repasar los literales originales. Error máximo normalizado 2,081×10⁻⁸ relativo al pico contra SciPy. Los tres proyectos de origen sin workspace auténtico no se rellenaron.
- STL binario: un cubo de 10 mm se editó a 20×10×30 mm, conservó 8 vértices/12 triángulos y se reimportó. Cálculo 1.000→6.000 mm³ para el fixture, cotejado por el CLI nativo y Blender 5.1.2. La malla del corpus conserva 34 aristas no manifold y no se certifica volumen.


- Proteus: fixture CDB/DSN sintético con CD4013; tabla de estados, recuperación de X, retención y ocho flancos de un divisor por dos. No se ejecutaron los PDS del corpus ni se agregaron 74LS193/386, relojes derivados o formas de onda analógicas.
- MS14: 39/39 archivos y huellas cotejados; 38 con dispositivos opacos y proyección R/V fragmentada, uno sin registros. Ninguno se simuló como completo. Prueba positiva aparte: divisor 3,3333 V→2,5 V.
- XLSX: el único libro de la copia tiene 1.299 celdas (927 con valor), una hoja y cero fórmulas. Una fórmula con caché se comprobó por separado en fixture sin evaluarla.
- Integración: 145/145 en Python 3.14. CTest en Python 3.11: 144 aprobadas y una omitida por ZIP Zstandard. Informe completo: build/test-results/interoperabilidad/matriz-evidencia-v3-ronda2.json (20 ámbitos separados).

## Tercera ronda: rutas reales y expedientes de prueba

Se reutilizó la misma especificación. Los resultados de esta fase no constituyen una simulación completa de los 39 MS14, los dos PDS ni del corpus MATLAB.

- **Proteus real:** 303/327 pines conectados, 214 redes explícitas. Dos cortes combinacionales con 74LS08 pasaron 18/18 combinaciones 0/1/X. Los diez biestables conservan 19 entradas de control sin cable; las etiquetas sin conexión explícita no se fusionaron. No es ejecución secuencial de todo el PDS.
- **Multisim a SPICE:** divisor sintético R/V exportado, editado y reimportado; 3,3333→2,5 V, con coincidencia ngspice 47. Un MS14 original incompleto se rechazó sin generar red. No se escribe MS14.
- **MATLAB numérico:** gramática cerrada y solver sin eval. 25 fixtures contrastados con SciPy; error máximo 8,27×10⁻¹⁴. Se reconocieron 40/120 expresiones candidatas; 0 archivos .m reales completos dentro del subconjunto.
- **RISC-V:** 10 programas de prueba en el CLI nativo contra un oráculo matemático; Fibonacci(7)=13, factorial(4)=24, además de límites de 32 bits. No se ejecutó el ELF del Drive.
- **GeoGebra:** un deslizador editado y reimportado en fixture; lector nativo confirmó cambios de coordenadas y recursos comprimidos intactos. Ejercicio real en memoria: 4/4 recursos intactos. No ejecuta JS ni replica GeoGebra completo.
- **DOCX:** 34/34 fuentes intactas. Segundo analizador confirmó 25.497 registros en orden y 15.994 fragmentos de texto. Sin renderizado ni evaluación de campos.
- **Touchstone:** cuatro cargas de prueba se reimportaron con Z0 de 50 y 75 Ω, ocho puntos cotejados con el CLI nativo; los topes de presentación no se confunden con valores físicos.
- **Matriz nativa:** 21 filas verificadas tras recompilar. achievedLevel no salta compuertas; highestIndependentLevel conserva hitos separados. Las pruebas de casos reducidos no se presentan como paridad para una familia.

Evidencia por alcance: build/test-results/interoperabilidad/matriz-evidencia-v3-ronda3.json. Auditoría del CLI: matriz-nativa-auditoria-ronda3.json en el mismo directorio.

## Cuarta ronda: formatos y verificación de dos regresiones nativas

- **Proteus 74LS386:** reconocida una instancia real con A←1.Q, B←2.Q e Y→1.D. Se verificaron 9/9 pares ternarios y 243 combinaciones del corte compartido. No son estados observados ni una secuencia completa; seis entradas S/R continúan sin cable.
- **MAT:** MAT v5 little endian sin comprimir y matrices double 2D. Once matrices de prueba verificadas con SciPy en ambos sentidos y 11 entradas no compatibles rechazadas. No se encontraron .mat en la copia. Metadatos de unidades opcionales con declaración explícita.
- **OBJ ↔ STL:** un prisma triangular conservó 6 vértices, 8 caras orientadas y las dimensiones 3 × 4 × 2 cm. Blender confirmó el ciclo completo; el lector nativo confirmó 12.000 mm³ en el STL. Sin quads, texturas, modelos CAD ni unidades implícitas.
- **PDF:** 8 archivos en muestra limitada, 7 completos y 16/202 páginas del largo. 39 páginas leídas, 4 con imágenes además de texto. Huellas de los 8 intactas. Sin OCR ni equivalencia visual.
- **Captura CSV/TSV:** 2.000 muestras de una adquisición RC del CLI se releyeron sin pérdida en el TSV. RMS de los canales coincide con NumPy sobre sus muestras válidas. No se rellenaron ausencias ni se confundió con una medición de equipo físico.
- **Regresiones reproducidas:** KiCad 10.0.3 deja abierto un hueco de 0,01 mm o 0,0005 mm; el importador anterior los conectaba por proximidad. AVR cargaba 4 ciclos extra por interrupción fuera del presupuesto y no avanzaba el timer durante la entrada. La verificación con los binarios recompilados es independiente de la reproducción inicial.


**Cierre nativo de la cuarta ronda:** 233 pruebas Python 3.14 y 70 pruebas AVR aprobadas. Tras recompilar, el fixture Timer0 queda en 262.400 ciclos con cuatro IRQ y UART HLHL. En KiCad CLI 10.0.3 se obtuvieron 8/8 coincidencias frente a 6/8 del binario anterior, sin unir los dos huecos de prueba. Se verificó una sola hoja, no la jerarquía. Matriz: build/test-results/interoperabilidad/matriz-evidencia-v3-ronda4.json.

## Quinta ronda: conciliación en el mismo árbol de trabajo

Se comprobó que CMake, Git y la ruta visible de Antigravity apuntan al mismo D:/Proyectos/Emulador Electrónica. No se abrió otro checkout. Se dejaron terminar las pruebas Qt ajenas antes de reconstruir el Release.

- **Inventario:** la auditoría nativa y H0 coinciden en 1.758 archivos. El nativo enumera 1.098 miembros en 23 contenedores. Los 60 Office añaden 4.263 miembros al inventario H0. La auditoría del árbol no constituye una prueba de simulación o paridad.
- **Proteus:** el CLI conserva 327 pines en ambas proyecciones, pero añade 323 pares de terminales al unir por etiquetas respecto al cableado explícito. Es una hipótesis no validada por el netlist de origen. El JSON neutral no reescribe el PDS ni acredita paridad.
- **MAT → SLX:** mapa explícito de variables y hashes de ambos archivos. Cinco derivados controlados restauraron 2.505 muestras; editando C se contrastaron otras 2.505 con SciPy. Faltantes y archivos cambiados se rechazan. Los tres modelos sin parámetros originales siguen pendientes.
- **C/C++:** cabecera común y enlace C17/C++17 probados con un programa propio. 16.384 resultados de escalado de códigos ADC coincidieron con aritmética exacta; no se ejecutó código del Drive.
- **F3D:** dos archivos reales, 18 controles concordantes con el lector C++; 63 relaciones en el análisis complementario, faltan cuerpos y edición nativa.
- **PPTX:** 25 presentaciones, 390 diapositivas y 70 notas en el orden declarado. Un analizador separado cotejó 159 diapositivas y 51 notas en una muestra de ocho archivos. Siete centenares de vínculos a medios no implican renderizado.


**Cierre nativo de la quinta ronda:** la auditoría anterior asignaba 14 niveles L9 a partir del formato detectado. El CLI recompilado informa sólo reconocimiento o listado de directorio, sin casos L9 adjudicados por cabecera. El round-trip ahora contrasta la representación JSON completa, preserva hashes y formatos de miembros cuando están disponibles, conserva precisión numérica y distingue expresamente que no reescribe el archivo original ni recalcula. El control Proteus impide editar como número una instancia que no declara un valor editable. La comparación de 323 pares candidatos adicionales por etiqueta sigue abierta y no equivale a conectividad confirmada.

Compilación Release y cinco suites nativas de compatibilidad aprobadas; el 3D arrancó en captura aislada. Evidencia: corpus-auditoria-nativa-ronda5.json, proteus-cli-diff-post.json, proteus-cli-sintetico-post.json y matriz-evidencia-v3-ronda5.json en build/test-results/interoperabilidad. El Release es del árbol de trabajo compartido, no de una rama ni copia aparte.

## Sexta ronda: integración del código compartido

Se validó un solo árbol Git en master y la misma raíz de CMake que la ruta de Antigravity. Las comprobaciones fueron contra el Release compartido actual: Ninja en modo consulta declaró que no quedaba nada para recompilar. No se lanzó una compilación en paralelo con CTest ajeno.

- La entrada común lab_exchange.py conectó nueve dominios de inspección en una pasada. Separó capturas de voltaje, corriente SLX y estados VCD, y unió el conversor GLB con los lectores de geometría.
- Proteus verificado rechazó los dos proyectos reales antes de simularlos; los 19 controles abiertos y los tres relojes sin fuente explícita no se dedujeron de etiquetas. El modo exploratorio anterior no cambia.
- Se preservaron 420 eventos VCD, incluidas incógnitas, 501 + 501 muestras SLX V/A y 2.000 muestras de adquisición RC en TSV. Blender cotejó tres salidas GLB de control sin certificar materiales ni animaciones.
- El índice académico común verificó 499 unidades de 68 documentos procesados y dejó explícito qué PDF se muestrearon. No se presenta como procesamiento de los 1.223 archivos catalogados.
- El verificador rechazó el manifiesto anterior por tres binarios recompilados. Con el manifiesto actual enlazó las tres huellas Release, 97 archivos de módulo y 47 alcances respaldados por 54 fuentes de evidencia.

Informes: build/test-results/interoperabilidad/matriz-evidencia-v3-ronda6.json y ronda6-release-verificado.json. Compilación y pruebas deben volver a ligarse a las huellas cuando otro colaborador cambie los binarios.
