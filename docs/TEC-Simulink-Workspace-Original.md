# Recuperación del workspace original de los tres SLX de Control

El importador leía correctamente los bloques pero no recuperaba las variables del `ModelWorkspace`. El origen de los valores está dentro de cada archivo, en `simulink/blockdiagram.xml` → `ModelInformation/Model/ModelWorkspace/P[@Name='WSMATLABCode']`. Las dos copias locales de cada modelo tienen el mismo SHA-256. Los scripts `.m` vecinos grafican una salida; no suministran estos parámetros.

| Archivo | Variables del repositorio original realmente usadas por el grafo | Cotejo independiente |
| --- | --- | --- |
| `ej_12_3.slx` | A, B, C, K. El paquete usa K = [211, 13], distinto del 211,5 del texto docente. | Respuesta al escalón con SciPy y el estado inicial real del diagrama. |
| `ej_12_4.slx` | A, B, C, K. La fila C del paquete es [4, 1, 0], no la fila del ejemplo reproducido en el libro. | Respuesta al escalón con SciPy a partir del modelo guardado. |
| `ej_12_5.slx` | A, B, C, L, x_0, xh_0. El K declarado no se usa. El xh_0 del paquete es [100; 100; 100]. | 301 muestras, 22 series exportadas más la primaria; planta, transferencia, observadores y errores. Error máximo relativo al pico: 1,46 × 10⁻⁸. |

La entrada `build/lab_cli.exe --slx <ruta>` lee los tres originales sin editar sus ZIP ni ejecutar MATLAB. El mismo importador sirve a Qt y MCP. El lector solo acepta asignaciones independientes de escalares o matrices numéricas finitas, una por línea y con límites de tamaño. Una declaración dinámica, duplicada, mal formada o externa bloquea la lectura implícita; no se usa parcialmente un script, ni se ejecutan callbacks. Una sustitución solicitada de workspace se refleja como `embedded_literals_with_explicit_override`.

La salida conserva la serie primaria y añade `signals`. Un Scope con varias entradas conserva su salida primaria histórica; sus puertos adicionales usan identificadores como `Scope:p2[0]`. El nombre entre corchetes es el componente del vector y `p2` es el puerto 2. Las advertencias de divergencia ya no equivalen a una simulación exitosa.

- Regresión nativa de control: 82/82.
- Tres pruebas del importador en la entrada CLI con archivos controlados, incluidas expresiones, valores duplicados y fuentes de workspace externas rechazadas.
- Cotejo SciPy de los nueve archivos originales: las seis trazas con parámetros en los bloques y los tres casos con workspace incrustado. Esto demuestra esos modelos y señales, no paridad con MATLAB para cualquier archivo.
- Evidencia: `build/test-results/interoperabilidad/slx-originales-procedencia.json`, `slx-original-ej-12-*-traza.json`, `slx-originales-scipy.txt` y `slx-originales-negativos.txt`.

