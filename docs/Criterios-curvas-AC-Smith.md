# Análisis del banco: criterios de contraste de curvas

Esta hoja sirve para reproducir la prueba y detectar una curva equivocada, no para certificar un instrumento físico. El consumidor es **lab_3d → Análisis → Bode / AC**. Las referencias comparadas son LTspice 08, 10, 11 y 18, ngspice 05 y RF.Spice A/D 02–07 en `D:\Proyectos\Emulador Electrónica\evidencias\referencias-visuales-20261215`. No se incrustan capturas de terceros en la app.

## Banco RC, preset 10

1. Elija **10 · Lab 8 / RC**. En Análisis, use 10 Hz → 1 MHz, 20 puntos/década, **Barrido MNA**. El automático elige la punta de CH2, a27. Seleccione CH1, ejecute y compare; CH1 (c19) está antes de Rm. Volver a CH2 exige un nuevo barrido.
2. Coloque A cerca de 1 kHz y B cerca de 100 kHz con Mayús + clic o con los botones A/B y las flechas. Cada cursor debe señalar una muestra real, no el valor interpolado entre dos muestras. Inicio/Fin llevan a los extremos; Ctrl + flecha avanza diez índices. **Ampliar A–B** conserva el conjunto de muestras; **Ver todo** o Esc regresa al intervalo completo.
   **Muestras · A/B** despliega hasta cinco puntos originales por página dentro del intervalo visible. Seleccione una fila para mover solo el cursor activo. Los botones ±5 recorren páginas y las unidades acompañan cada valor.
3. Active **Mostrar en GDS**. Cambie Rm de 1 kΩ a 2,2 kΩ. Sin volver a calcular, deben retirarse la superposición y las lecturas. Repita el barrido y compruebe que baja la frecuencia de corte. En cambio, editar solo un campo del barrido no modifica el banco: conserva el último resultado marcado como pendiente.
4. Con GDM desconectado, elegir GDM + no debe sustituir la punta por otra. Con preset 0 y ambas puntas del multímetro conectadas, el nodo rojo de GDM + usa la excitación GPE CH1. Un generador encendido sin cable no sustituye esa fuente.
5. En **Auto** solo se eligen entradas de tensión válidas (prioridad CH2 → CH1 → nodo rojo de GDM). Si CH2 tiene una pinza de corriente o está apagado, verifique que la cabecera identifica CH1. Al apagar ambos canales sin GDM + no debe quedar curva. El modo GND, el canal apagado, la sonda desactivada y la pinza tienen avisos distintos en la selección explícita. Ocultar la traza de un canal no desconecta físicamente la sonda: su carga sigue presente.
6. Cuando no se hayan asignado puntas, Auto conserva la salida por defecto del motor (terminal B del último componente); la cabecera nombra el nodo y no le atribuye ningún canal.

**Qué se compara.** El motor inyecta una perturbación de pequeña señal de amplitud unitaria en la fuente interna elegida. La salida es el voltaje de un nodo respecto a la referencia del banco. No es la lectura RMS de un multímetro, ni CH2/CH1, ni el voltaje diferencial entre las dos pinzas. “Mostrar en GDS” superpone la curva en el instrumento virtual, no ejecuta el firmware ni obtiene datos de hardware. El cambio de revisión es deliberadamente conservador: cualquier recálculo del banco obliga a renovar el barrido.

### Oráculo analítico independiente

La variante de referencia incluye los 50 Ω del generador, dos sondas 1× (cada una 1 MΩ en paralelo con 46 pF), C1 = 10 nF con ESR = 2 Ω y las dos masas al mismo nodo del generador. No hay carga del GDM en el preset 10. Para `s = j 2πf`:

```text
Yp = 1/1e6 + s·46e-12
Zo = 1 / (Yp + 1/(2 + 1/(s·10e-9)))
H1 = 1 / (1 + 50·(Yp + 1/(Rm+Zo)))
H2 = H1 · Zo/(Rm+Zo)
```

Para cada H se usan 20 log10 |H| y el argumento principal en grados. La diferencia de fase mostrada es B−A de esos dos argumentos, sin desenvolver. No se debe interpretar un salto ±180° como una transición lineal.

| Rm | Frecuencia | Ganancia CH1 | Ganancia CH2 | Fase CH2 |
|---:|---:|---:|---:|---:|
| 1 kΩ | 1 kHz | −0,00263 dB | −0,02862 dB | −3,7887° |
| 1 kΩ | 100 kHz | −0,41363 dB | −16,54106 dB | −80,7892° |
| 1 kΩ | 1 MHz | −0,42419 dB | −36,37791 dB | −82,7953° |
| 2,2 kΩ | 1 kHz | −0,00462 dB | −0,10645 dB | −8,0660° |
| 2,2 kΩ | 100 kHz | −0,19449 dB | −23,07608 dB | −85,3312° |

Entre 1 kHz y 100 kHz, con Rm = 1 kΩ, se esperan **99 kHz, −16,512 dB y −77,000°** en B−A. Para este banco, tolerancia de contraste sugerida: 0,005 dB y 0,02° contra la fórmula en la misma frecuencia; la interpolación del corte se juzga aparte. El corte a −3,0103 dB desde el máximo dentro de la banda cae cerca de 15 075,51 Hz y 7 050,79 Hz respectivamente. Con 20 puntos/década e interpolación lineal de dB frente a log10(f) se esperan **15 050,81 Hz** y **7 049,12 Hz**. No comparar con 1/(2π Rm C1) como si las sondas, la ESR y la impedancia de fuente fueran nulas.

### Capas de prueba

- `tests/tst_bode.qml`: Qt Quick aislado, mapa de muestras deliberadamente no uniforme y puente de prueba. Comprueba interacción y presentación; no prueba el motor.
- `tests/ac_bode_power_pv_tests.cpp`: motor nativo; incluye la ausencia deliberada de la DLL de ngspice solo durante la última prueba del proceso Windows. Un resultado MNA de respaldo debe conservar el motivo y no etiquetarse como ngspice.
- `tests/bode_workflow_ui.inc`: `lab_3d.exe --ui-test <carpeta> --preset 10 --bode-ui-test --quality light --size 1366x900`. Usa eventos Qt dentro de la ventana real, no clics globales del sistema. La alteración de Rm y los casos de datos negativos usan el puente directamente. El informe de ejecución del lote, no esta hoja, determina qué se comprobó efectivamente.

## RF: no confundir una posición en la línea con una frecuencia

En la carta de Smith de una línea, Γ cambia con la distancia incluso a frecuencia fija. Si el eje es la frecuencia, en cambio, cada muestra debe evaluarse en el mismo puerto de entrada. Para Z₀ = 50 Ω, carga constante 100 + j50 Ω, longitud 0,25 m, factor de velocidad 1 y atenuación nula:

```text
ΓL = (ZL−Z₀)/(ZL+Z₀) = 0,4 + j0,2
Γin(f) = ΓL · exp(−j4πf·0,25/299792458)
Zin(f) = Z₀ · (1+Γin)/(1−Γin)
```

A 300 MHz se espera Γin ≈ −0,400434 − j0,199130; |Γ| ≈ 0,447214; fase ≈ −153,5596°; Zin ≈ 19,9913 − j9,9522 Ω. Con carga adaptada ZL = Z₀, Γ = 0: su fase no está definida. Una línea de carga constante no es una extracción S de una PCB o una medición VNA. Esta referencia no valida multipuertos, archivos Touchstone ni un equipo físico.

### Recorrido reproducible: Análisis → Señales

1. **Smith · línea**: el parámetro de cada punto es su distancia desde la carga (0 mm) hasta la entrada (250 mm por defecto), a 300 MHz y 50 Ω fijos. **Entrada** debe dar la impedancia anterior. No confundir la posición 0 con el plano de entrada.
2. **Barrido S11**: fije Z₀ = 50 Ω, R = 100 Ω, X = +50 Ω, línea de 250 mm, 30 → 570 MHz y 101 muestras lineales. La ubicación corresponde al mismo puerto en todas las muestras. Las flechas mueven una muestra; Inicio y Fin van a los extremos. Si la curva pasa por el mismo lugar varias veces, los controles de posición permiten distinguir muestras superpuestas.
3. Compruebe la muestra 51 de 101 a 300 MHz. En **Muestras**, cambie entre rectangular, polar y dB sin mover el punto seleccionado. Debe obtener los valores anteriores y 20 log10 |S11| = −6,990 dB. En una línea ideal sin pérdidas y con carga constante, la magnitud no cambia. La fase principal salta de ±180° a ∓180°: no se traza una diagonal ficticia.
4. En **S11 · |Γ| y fase**, una cuarta parte del ancho útil corresponde a la muestra 26 de 101: 165 MHz, |S11| ≈ 0,447214 y fase ≈ −72,5035°. El marcador se comparte entre la carta y las curvas de S11 y de Z11. En **Z11 · R y X**, verifique que a 165 MHz Zin ≈ 42,960 − j45,809 Ω, mientras que a 435 MHz Zin ≈ 23,284 + j21,224 Ω. Volver a 300 MHz y elegir **Z11 · Ω** en la tabla debe dar 19,991 − j9,952 Ω. Se calcula Zin = Z11 de este único puerto; no se modela un dispositivo de dos puertos.
5. Pruebe R = 50 Ω, X = 0: la reflexión debe quedar en el origen. Su magnitud es cero, el nivel en dB es −∞ y no hay fase que mostrar. Con 2 muestras y 30 → 570 MHz en la línea de 250 mm, el barrido debe rechazar la separación angular (>45° por paso), sin reutilizar la curva anterior. Se trata de un límite de muestreo del visor, no de una propiedad del instrumento físico.

**Alcance del modelo.** El barrido usa la misma función nativa de línea de transmisión que la carta por distancia; no consulta hardware ni importa una tabla precomputada. R y X representan una carga compleja constante en la banda. Un capacitor o una inductancia reales normalmente harían variar X con la frecuencia. Un único puerto no entrega S21, S12 ni S22. El criterio de contraste es 10⁻⁷ sobre cada componente de Γ a 300 MHz y tolerancia de redondeo en las lecturas mostradas.
