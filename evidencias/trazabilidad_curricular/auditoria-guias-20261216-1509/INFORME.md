# ¿Se pueden completar las prácticas 7, 8 y 10 tal como las pide el TEC?

**Corte del 16 de diciembre de 2026** · Evidencia principal de las 14:32–14:33, hora de Costa Rica. **Veredicto: cobertura parcial en las tres.** Hay señales coherentes y mediciones reproducibles, pero una meta de la guía 7 no se alcanza, la evidencia temporal de la 8 está incompleta y faltan los dos oscilogramas independientes de la 10.

El resultado 80/80 del banco C++ incluye 3 registros para la guía 7, 2 para la 8 y 20 para la 10. No son porcentajes de cobertura. El recorrido 3D carga circuitos prediseñados mediante MCP; el banco C++ construye conexiones por programa. Ninguno demuestra a un estudiante armando cada circuito desde cero con ratón y teclado. No abrí la aplicación, no recompilé y no modifiqué código compartido.

## Qué corregir primero

| Prioridad | Evidencia que falta o induce a error | Criterio para cerrar |
|---|---|---|
| 1 | P7A §5.3: CH1 no llega a 10 Vpp medidos | Distinguir en la interfaz la meta del TEC del límite del generador. Mostrar consigna, resistencia de salida y medición real. Aprobar la consigna solo con 9,90–10,10 Vpp medidos y sin recorte; si no es posible con el equipo elegido, dejarla pendiente. |
| 2 | P8A: cursores temporales a 80 µs en señal de 100 µs | Colocar los cursores sobre dos puntos homólogos del mismo sentido, medir 100 µs y 10 kHz con tolerancia de una muestra (0,1 µs) más resolución de pantalla. Guardar la captura temporal y la de amplitud Math por separado. |
| 3 | P10 §5.8: una sola superposición, sin dos capturas duales | Exportar un PNG y un CSV con Vg y VL simultáneos en CC para cada carga. Conservar la referencia como una tercera imagen comparativa, no como reemplazo. |
| 4 | P10: condición de rizado distinta de la informada | Elegir una sola tolerancia justificada, exportar Vpp de las dos cargas, razón, clipping, escala y muestras. Añadir prueba de frontera: 22/32,8125 mV no satisface la regla publicada del 60 %. |
| 5 | P7B: el panel XY conserva cursores de tiempo de YT | No dibujar dT, 1/dT ni barras temporales en XY. Restaurarlas al volver a YT. Verificar la imagen, no solamente el valor de la consulta. |

## Práctica 7 · Divisor y diodo

Guía, pp. 7–9, §§5.1–5.9. La captura con CH2 apagado arroja **9,40625 Vpp**, 1.000,08 Hz; se observan casi cinco períodos. Desviación en amplitud: **−5,9375 %**. El catálogo explica la limitación y la regresión exige expresamente que no se cumpla la meta (§5.3). Es una prueba válida de la carga del generador, no de cumplimiento del objetivo.

- Dos resistencias de 2 kΩ en serie dan 4 kΩ. En paralelo con P1 de 1 kΩ resultan 800 Ω. Con 50 Ω internos y 20 Vpp nominales, CH1 mide aproximadamente 20 × 800 / (850 × 2) = **9,4118 Vpp**. Para alcanzar 10 Vpp harían falta 10 × 2 × 850 / 800 = **21,25 Vpp nominales** bajo esas hipótesis. No se debe maquillar la señal ni eliminar la resistencia interna.
- §§5.6 y 5.7: 399,219 mVpp a −0,086° y 800,781 mVpp a −179,960°. Ambas son consistentes con el objetivo. En el C++ se rotula el caso de 800 mV como §5.6 en vez de §5.7.
- §§5.8–5.9: se detectan las dos regiones del diodo en 686 pares de muestras. Con la convención de la figura y R1=1 kΩ, un punto X=−8,8672 V, Y=−0,7031 V corresponde a 8,8672 mA en directa. La combinación 1,05X+Y estima 20,0547 Vpp y 100,002 Hz antes de la resistencia de salida. Es una **inferencia**, no una captura de calibración. El PNG XY conserva barras verticales y «dT=--- 1/dT=---» sobre la leyenda. El código sigue pintando cursores si están habilitados aunque el tiempo no sea válido.
- Falta acreditar la secuencia de centrar GND en ambos canales, pasar a CC, cambiar P1 físicamente sin invertir CH2 y pasar al circuito del diodo. Medir los cambios intermedios y registrar el paso por el cero del divisor.

Puntos de control: catálogo, líneas 1123–1135; prueba MCP, 190–204 y 277–309; prueba C++, 630–647; renderizador, 764–788 y 957–1003. Las líneas son las del corte auditado.

## Práctica 8 · RC y Math

La guía numera dos secuencias distintas: simulación, pp. 4–5, y medición, pp. 6–7. En A pide 10 V **pico** (20 Vpp ideales); en B, 10 V **pico a pico**. Mezclarlas lleva a validar resultados incorrectos.

| Circuito 3D | CH1, Vpp | CH2, Vpp | Math, Vpp | Comprobación |
|---|---:|---:|---:|---|
| A | 19,765625 | 16,679688 | 10,546875 | CH1 − CH2, error máximo 0 V |
| B | 10 | 15,898438 | 18,828125 | CH1 + CH2 ya invertido, error máximo 0 V |

Son 2.000 muestras por caso, paso de 100 ns, dos períodos nominales y 10 kHz medidos. Los CSV de Qt y del recorrido 3D son idénticos por caso. La amplitud pico equivalente de A es 9,8828 V, no 10 V exactos; el criterio de ±2 % del comprobador es diagnóstico, no una tolerancia otorgada por el TEC.

- La captura Qt de A sí muestra el par de cursores horizontales para medir la amplitud de Math: ΔY=10,5469 V. Los cursores de tiempo están separados 80 µs (12,50 kHz); esto demuestra dónde se ubicaron, no un defecto en el generador. En las dos imágenes del recorrido 14:33 no se documentó la medición con cursores.
- Para B, el código Qt inicializa el indicador de cursor como satisfecho sin medirlo. La guía exige Y en A, no en B. Cambiar el informe de B a «no aplica» para evitar atribuirle una medición inexistente.
- El banco C++ separado usa 10 Vpp de consigna en los dos casos. Entrega CH1 de 10 y 5,625 Vpp y Math de 5,375 y 10,3125 Vpp. Comprueba las operaciones, **no** las dos amplitudes pedidas. Conservarlo como regresión y añadir un caso fiel a la guía.
- Pendiente: documentar GND→CA, 5 V/div ambos, medidas CH1/CH2 y frecuencia, desactivar Math **antes** de recablear, aislar las referencias virtuales de B e invertir CH2 una vez. El test carga B y después desactiva Math. Importar el CSV en una hoja de cálculo y reconstruir las tres curvas con tiempo y unidades; analizar el CSV no prueba que se haya hecho esa parte.

Puntos de control: prueba MCP, 477–519; prueba C++, 695–755; controlador Qt, 2269–2285. El informe de Qt de las 14:24 es una evidencia complementaria y no certifica que el binario fuera el mismo que a las 14:33.

## Práctica 10 · Rectificador y filtro

La guía, pp. 6–7, §§5.1–5.8, pide calibración directa, armado en protoboard, dos cargas sucesivas, cuatro medidas de multímetro por carga y **dos oscilogramas completos**.

| RL | Ig, mA CA | Ic, mA CC | IL, mA CC | VL, V CC (GDM) | Media MNA / ngspice, V |
|---|---:|---:|---:|---:|---:|
| 1 kΩ | 12,8828 | 0,2300 | 7,0255 | 7,032 | 7,029638 / 7,030602 |
| 5 kΩ | 5,1070 | 0,8746 | 1,5799 | 7,901 | 7,893928 / 7,894890 |

Las seis corrientes se recalcularon en 278 muestras por configuración, entre 0,899979 y 0,975 s. Ig se obtuvo como RMS sin componente continua; Ic e IL como medias con signo. Las seis coinciden con el redondeo del multímetro virtual. No son lecturas simultáneas ni de régimen permanente. Las cifras VDC se tomaron del resultado de la prueba, no de una lectura física.

- Ambos casos nominales indican ngspice-47 activo, sin sustitución, 184 muestras alineadas entre 0,90025 y 0,9498125 s. Diferencias absolutas de las medias: **0,96368 y 0,96197 mV** (0,01371 y 0,01218 % del valor ngspice). Se contrastaron los resúmenes; no se volvió a ejecutar ngspice. La matriz, línea 65, conserva un «PENDING» de una corrida anterior.
- La captura final contiene Vg de 5 kΩ, VL de 5 kΩ y VL guardada de 1 kΩ; no conserva Vg de 1 kΩ. La captura inicial del test va a una carpeta temporal. Un CSV del banco C++ sí conserva ambos pares; no es el mismo recorrido 3D. Comparando VL código por código, 4/185 y 5/185 muestras difieren en 62,5 mV, un nivel ADC a 2 V/div. No hay base para atribuir la causa.
- Las dos VL digitalizadas abarcan 187,5 mVpp en la pantalla general; esa escala no distingue el rizado. En el zoom CA a 50 mV/div solo se guarda 32,8125 mVpp a 1 kΩ. Se acepta para 5 kΩ menos de 28 mV y menos del 72 % aunque se informa menos de 25 mV y del 60 %. Ejemplo **hipotético**: 22 mV son 67,05 %; pasarían el código y no el informe. No se deduce que el rizado real haya fallado.
- Existe una prueba aparte a 4 s cuyo máximo de |Ic media| reportado es 0,0002212 mA. Construye un circuito programático con resistencia de sensado de 0,2 Ω aunque el comentario dice 1 Ω. No reemplaza las mediciones anteriores. Conservar las dos medias firmadas, las dos IL y las muestras de 3,90 a 4,00 s para permitir una verificación independiente.
- Pendiente: capturar antes de cargar el circuito la salida directa BNC de 10 Vp a 60 Hz con nivel centrado. Luego documentar polaridades, cambio exclusivo de RL 1→5 kΩ, amperímetro en serie con bornes y modo adecuados y voltímetro en paralelo en ambos casos. La lectura de Vg=18,75 Vpp bajo carga no verifica ni refuta la calibración inicial.

Puntos de control: prueba MCP, 370–435 y 464–474; prueba C++, 1687–1755. El inventario de la matriz tampoco coincide con el JSON del banco y tres PNG; véase la lista exacta en mediciones.json.

## Cierre y reproducción

1. En cada guía separar los estados **comprobado numéricamente**, **comprobado en pantalla**, **montaje manual confirmado** y **pendiente**. No mezclar GDS/Hantek virtuales con los Agilent citados ni presentar una ejecución interna como uso de Multisim o hardware.
2. Adjuntar por separado la simulación previa solicitada, el cuestionario y análisis del estudiante (§§4 y 6) y referencias IEEE (§7). Las respuestas son trabajo del estudiante; la aplicación debe permitir registrarlas, no darlas por aprobadas.
3. Comprobador autónomo de solo lectura, Python 3.11 estándar. Ejecutado dos veces con salida idéntica: **31/32 controles de diagnóstico**. El único incumplimiento numérico marcado es P7A §5.3. Los pendientes visuales y de uso manual se evaluaron aparte y no se cuentan en esos 32. Con --estricto el código de salida 1 es intencional mientras exista el incumplimiento. La ejecución normal emite JSON y devuelve 0 si la lectura es válida.

```powershell
$env:PYTHONIOENCODING="utf-8"
python -B "D:\Proyectos\Emulador Electrónica\evidencias\trazabilidad_curricular\auditoria-guias-20261216-1509\verificar.py" --estricto
```

## Archivos completos

- `D:\Proyectos\Emulador Electrónica\evidencias\trazabilidad_curricular\auditoria-guias-20261216-1509\mediciones.json`
- `D:\Proyectos\Emulador Electrónica\evidencias\trazabilidad_curricular\auditoria-guias-20261216-1509\verificar.py`
- `D:\Proyectos\Emulador Electrónica\Instructivos\Laboratorio_7.pdf`
- `D:\Proyectos\Emulador Electrónica\Instructivos\Laboratorio_8.pdf`
- `D:\Proyectos\Emulador Electrónica\Instructivos\Laboratorio_10.pdf`
- `D:\Proyectos\Emulador Electrónica\evidencias\trazabilidad_curricular\lab7_live3d_fig1_ch1.csv`
- `D:\Proyectos\Emulador Electrónica\evidencias\trazabilidad_curricular\lab7_live3d_fig1_400mV.csv`
- `D:\Proyectos\Emulador Electrónica\evidencias\trazabilidad_curricular\lab7_live3d_fig1_800mV.csv`
- `D:\Proyectos\Emulador Electrónica\evidencias\trazabilidad_curricular\lab7_live3d_fig2_xy.csv`
- `D:\Proyectos\Emulador Electrónica\evidencias\trazabilidad_curricular\lab8_live3d_fig1_math.csv`
- `D:\Proyectos\Emulador Electrónica\build\test-results\ui-fit\lab-p8a-scope.csv`
- `D:\Proyectos\Emulador Electrónica\evidencias\trazabilidad_curricular\lab8_partA_math.csv`
- `D:\Proyectos\Emulador Electrónica\evidencias\trazabilidad_curricular\lab8_live3d_fig2_math.csv`
- `D:\Proyectos\Emulador Electrónica\build\test-results\ui-fit\lab-p8b-scope.csv`
- `D:\Proyectos\Emulador Electrónica\evidencias\trazabilidad_curricular\lab8_partB_math.csv`
- `D:\Proyectos\Emulador Electrónica\evidencias\trazabilidad_curricular\lab10_live3d_ref_compare.csv`
- `D:\Proyectos\Emulador Electrónica\evidencias\trazabilidad_curricular\lab10_rl_comparison.csv`
- `D:\Proyectos\Emulador Electrónica\evidencias\trazabilidad_curricular\el2110_empty_bench_results.json`
- `D:\Proyectos\Emulador Electrónica\evidencias\trazabilidad_curricular\lab10_branch_currents.csv`
- `D:\Proyectos\Emulador Electrónica\evidencias\trazabilidad_curricular\lab10_nominal_solver_comparison.json`
- `D:\Proyectos\Emulador Electrónica\docs\MATRIZ_TRAZABILIDAD_CURRICULAR.md`
- `D:\Proyectos\Emulador Electrónica\evidencias\trazabilidad_curricular\lab10_gds_ref1_overlay.png`
- `D:\Proyectos\Emulador Electrónica\evidencias\trazabilidad_curricular\lab7_live3d_fig1_400mV.png`
- `D:\Proyectos\Emulador Electrónica\evidencias\trazabilidad_curricular\lab7_live3d_fig1_800mV.png`
- `D:\Proyectos\Emulador Electrónica\evidencias\trazabilidad_curricular\lab7_live3d_fig1_cursors.png`
- `D:\Proyectos\Emulador Electrónica\evidencias\trazabilidad_curricular\lab7_live3d_fig2_xy.png`
- `D:\Proyectos\Emulador Electrónica\evidencias\trazabilidad_curricular\lab8_live3d_fig1_math.png`
- `D:\Proyectos\Emulador Electrónica\evidencias\trazabilidad_curricular\lab8_live3d_fig2_math.png`
- `D:\Proyectos\Emulador Electrónica\build\test-results\ui-fit\lab-p8a-scope.png`
- `D:\Proyectos\Emulador Electrónica\build\test-results\ui-fit\lab-p8b-scope.png`
- `D:\Proyectos\Emulador Electrónica\build\test-results\ui-fit\ui_test_report.json`
- `D:\Proyectos\Emulador Electrónica\tests\el2110_empty_bench_guides_tests.cpp`
- `D:\Proyectos\Emulador Electrónica\tests\test_lab3d_scope_ref_and_guides.py`
- `D:\Proyectos\Emulador Electrónica\src\lab_3d\ScreenRenderer.cpp`
- `D:\Proyectos\Emulador Electrónica\src\lab_3d\main.cpp`
- `D:\Proyectos\Emulador Electrónica\src\electronics\tec_labs_catalog.cpp`
