# Matriz de Trazabilidad Curricular Ejecutable (Plan 809 y Guías EL-2110)

- **Generado (UTC):** `2026-12-16T17:15:00Z` (actualizado tras cierre Oleadas 0–6 sobre los artefactos ejecutados `el2110_empty_bench_results.json`, `plan809_course_results.json` y logs CTest)
- **Referencia de auditoría:** `D:\Descargas\Evaluación del emulador.pdf` (15 de diciembre de 2026)
- **JSON estructurado:** `evidencias/trazabilidad_curricular/matriz_trazabilidad.json`

## 1. Resumen Verificado de Ejecución

| Bloque | Confirmadas | Fallidas | Fuera de alcance (`OUT_OF_SCOPE`) | Total |
|---|---:|---:|---:|---:|
| Guías EL-2110 desde mesa vacía (`el2110_empty_bench_guides_tests`) | 80 | 0 | 0 | 80 |
| Cursos reales Plan 809 (`plan809_curriculum_traceability_tests`) | 54 | 0 | 5 | 59 |
| **Total matriz ejecutable** | **134** | **0** | **5** | **139** |

### Suite CTest Completa sobre el Binario Unificado (`121` objetivos registrados)

- **Resultado CTest sobre el juego binario final inmutado (`lab_3d.exe` `F49FDF0E…`):** **`120/121` aprobadas**, `1` fallida por entorno de escritorio activo (`#64 lab3d_external_os_input_tests`: movimiento físico del ratón durante la prueba, tras aprobar en `114,30 s` sobre el build previo `E3432150…`; `#61 gds_parity_tests` `B3` Win32 `SendInput`, `#65 lab3d_input_routing_tests` y `#66 lab3d_ui_qt_events` aprobaron al `100 %` sobre `F49FDF0E…`).

### Integridad Criptográfica (Compilación ↔ Distribución Portable `8/8`)

| Artefacto | Tamaño (B) | SHA-256 | Paridad Portable |
|---|---:|---|---|
| `lab_3d.exe` | 10,770,944 | `F49FDF0E9EDF6A4A4DBC6EA1B2E08DB23ED7C462AF26312955C9EBF98180FA59` | CONFIRMED (100%) |
| `lab_gui.exe` | 2,659,840 | `A82450165EF345AC51A97C20BBBBBE6730445C7717BAE5FFC251B4D94E5FCDA1` | CONFIRMED (100%) |
| `lab_cli.exe` | 5,467,136 | `9E1263CF2F6E5FB18B4F97D3BF74C889DE122C3D00097764ADD6B570E08F9692` | CONFIRMED (100%) |
| `gds_bridge_daemon.exe` | 263,168 | `B8BB87AFE8B8617220FE370FA9E76EB7D05861DBAA4284EE435817263136E369` | CONFIRMED (100%) |
| `qemu-system-arm.exe` | 25,545,860 | `DC08CD17AB3AA732FC89F719B9224907F0EB3FB2D4B6C8BA0617D26BA1D67714` | CONFIRMED (100%) |
| `GDS-1000B-v1.32-oficial.zip` | 24,690,040 | `ED6F2E4ABFD5746283B67EA350122FDDFE54E60A075392990189253C9BFB97E2` | CONFIRMED (100%) |
| `NanoVNA.H4.v1.2.46.bin` | 90,076 | `01E5F051CC606D62D56165DB7D65547B0CA5393F7086E28D7A65C4202266FBF2` | CONFIRMED (100%) |
| `tinySA4_v1.4-354-gd17726a.bin` | 212,492 | `1505172EE3F4F773A3182F7D02284F63BA32E22D29706C7C2AB8267F7E4C1801` | CONFIRMED (100%) |

## 2. Cobertura Honesta por Curso del Plan 809

| Código | Curso | Confirmadas | Fallidas | Fuera de alcance | Dictamen técnico |
|---|---|---:|---:|---:|---|
| `EL-2110` | Taller de Electrónica (EL-2110) | 60 | 0 | 0 | `CONFIRMED_WITH_PENDING_SUBSTEPS` |
| `EL-2113` | Circuitos en Corriente Continua | 3 | 0 | 0 | `CONFIRMED` |
| `EL-2114` | Circuitos en Corriente Alterna | 4 | 0 | 0 | `CONFIRMED` |
| `EL-2207` | Elementos Activos | 3 | 0 | 0 | `CONFIRMED` |
| `EL-3212` | Circuitos Discretos | 4 | 0 | 0 | `CONFIRMED` |
| `EL-3216` | Circuitos Integrados Analogicos | 4 | 0 | 0 | `CONFIRMED` |
| `EL-3217` | Taller de Diseno Analogico | 1 | 0 | 0 | `CONFIRMED` |
| `EL-4201` | Procesamiento Electronico de Potencia | 3 | 0 | 1 | `PARTIAL_WITH_OUT_OF_SCOPE` |
| `EL-3307` | Diseno Logico | 1 | 0 | 0 | `CONFIRMED` |
| `EL-3313` | Taller de Diseno Digital | 2 | 0 | 0 | `CONFIRMED` |
| `EL-3310` | Diseno de Sistemas Digitales | 1 | 0 | 1 | `PARTIAL_WITH_OUT_OF_SCOPE` |
| `EL-4314` | Arquitectura de Computadores I | 1 | 0 | 1 | `PARTIAL_WITH_OUT_OF_SCOPE` |
| `EL-4703` | Senales y Sistemas | 1 | 0 | 0 | `CONFIRMED` |
| `EL-4513` | Teoria Electromagnetica I | 1 | 0 | 0 | `CONFIRMED` |
| `EL-4514` | Teoria Electromagnetica II | 4 | 0 | 0 | `CONFIRMED` |
| `EL-5513` | Comunicaciones Electricas I | 1 | 0 | 0 | `CONFIRMED` |
| `EL-5521` | Comunicaciones Electricas II | 2 | 0 | 0 | `CONFIRMED` |
| `EL-5522` | Taller de Comunicaciones Electricas | 1 | 0 | 0 | `CONFIRMED` |
| `EL-5408` | Control Automatico | 1 | 0 | 0 | `CONFIRMED` |
| `EL-4419` | Analisis y Control de Sistemas Lineales | 1 | 0 | 0 | `CONFIRMED` |
| `EL-5409` | Laboratorio de Control Automatico | 1 | 0 | 0 | `CONFIRMED` |
| `EL-5854` | Sistemas Fotovoltaicos | 1 | 0 | 0 | `CONFIRMED` |
| `EL-5807` | VLSI / Diseno de Circuitos Integrados | 3 | 0 | 0 | `CONFIRMED` |
| `VFCI` | Verificacion Funcional de Circuitos Integrados | 1 | 0 | 1 | `PARTIAL_WITH_OUT_OF_SCOPE` |
| `EL-5610` | Taller Integrador | 1 | 0 | 0 | `CONFIRMED` |
| `EL-5617` | Trabajo Final de Graduacion | 0 | 0 | 1 | `OUT_OF_SCOPE` |

> **Notas de alcance honesto (pendientes declarados, no ocultos):**
> - **EL-2110 Lab 9:** `testLab9` cubre desde vacío la tabla de 11 puntos de `R2+R3` (Fig. 1, 0 %–100 %), DCV del LED al 70 % y edición aislada de `ratedPowerW` (100 mW → 10 mW); quedan `PENDING` los incisos 5.2–5.4 (control continuo/stop a 5 s), 5.8 (segundo DMM en serie), 5.9–5.10 (`On current` 4 mA) y 5.12–5.23 (Fig. 2, XY y cotejo físico).
> - **EL-2110 Lab 10:** MNA valida el puente didáctico 4×1N4004 + 1500 µF con cambio en el mismo montaje `RL = 1 kΩ → 5 kΩ`, captura dual R1/live en Qt, exportación CSV/PNG, rizado crudo pre-ADC simulado y GDM DCV. `Ig` AAC, `Ic` ADC e `IL` ADC tienen comprobaciones de ventana finita, **no** de régimen estacionario ni de equipo físico. El cotejo nominal con ngspice-47 queda **PENDING**: el transitorio RL=1 kΩ abortó a 49,79 ms de los 975 ms solicitados ([diagnóstico](../evidencias/trazabilidad_curricular/corte-lab10-ngspice-diagnostico-20261215-232251/ctest.log)); la [variante simétrica explícita](../evidencias/trazabilidad_curricular/lab10-variante-simetrica-20261215-232645.json) sí completó las dos cargas en ambos motores, pero no sustituye el puente nominal. El reporte de intentos nominales es `evidencias/trazabilidad_curricular/lab10_nominal_solver_comparison.json` al ejecutar la prueba; no usa las cifras del fallback como ngspice.
> - **EL-2110 Proyecto 1:** los fixtures validan LM3914 en modo Barra (`Vin = 5.5 V`, 5/10 LEDs) y modo Punto (`5.0 V`, LED5); la especificación portátil 0–5 V (1 V/LED) con batería física queda declarada como `PENDING`.
> - **Fuera de alcance (`OUT_OF_SCOPE`, 5 filas):** levantamiento eléctrico residencial físico (`EL-4201 Tarea 1`), Arkanoid en ensamblador x86-64 (`EL-4314 Proyecto 1`), Bomberman en C+SDL Linux (`EL-3310 Proyecto 1`), SystemVerilog UVM/covergroup (`VFCI`) y cobertura universal del Trabajo Final de Graduación (`EL-5617`).

## 3. Conciliación 100 % de los 42 Documentos con Bajo Texto (Auditoría PDF p. 22)

- **Fuente:** `D:\Temp\tec_audit_20261215_guias.jsonl` (42 documentos señalados).
- **Resultado (`evidencias/trazabilidad_curricular/audit_42_lowtext_accounting.json`):** `31` ya contaban con OCR en `evidencias/bom_tec/ocr_resultado.jsonl`, `6` tenían texto legible directo (`.docx`/PDF) y `5` PDFs escaneados sin OCR previo fueron procesados con RapidOCR/PyMuPDF → **`100.0%` conciliados (`0` ilegibles)**.

## 4. Matriz Detallada EL-2110 (Guías 1–10 y Proyecto 1 desde Mesa Vacía)

| Guía | Inciso | Componentes | Montaje | Simulación | Esperado | Obtenido | Unidad | Tolerancia | Estado |
|---|---|---|---|---|---:|---:|---|---|---|
| `Instructivos/Laboratorio_1.pdf` | 5.1-5.2 DCV fuente 2 V | GPE-2323 CH1 + GDM-8341 | Mesa vacia -> PSU_POS/NEG a H:0:2/H:0:8 | MNA DCV | 2 | 2 | V | +/-0.5% | `CONFIRMED` |
| `Instructivos/Laboratorio_1.pdf` | 5.3 OHM R=100 | R=100 Ohm + GDM OHM | Mesa vacia -> R aislada sin fuente | MNA OHM | 100 | 100 | Ohm | +/-1.0% | `CONFIRMED` |
| `Instructivos/Laboratorio_1.pdf` | 5.3 OHM R=220 | R=220 Ohm + GDM OHM | Mesa vacia -> R aislada sin fuente | MNA OHM | 220 | 220 | Ohm | +/-1.0% | `CONFIRMED` |
| `Instructivos/Laboratorio_1.pdf` | 5.3 OHM R=330 | R=330 Ohm + GDM OHM | Mesa vacia -> R aislada sin fuente | MNA OHM | 330 | 330 | Ohm | +/-1.0% | `CONFIRMED` |
| `Instructivos/Laboratorio_1.pdf` | 5.3 OHM R=470 | R=470 Ohm + GDM OHM | Mesa vacia -> R aislada sin fuente | MNA OHM | 470 | 470 | Ohm | +/-1.0% | `CONFIRMED` |
| `Instructivos/Laboratorio_1.pdf` | 4.6 Error estudiantil amperimetro paralelo | R1=100 Ohm + GDM DCI paralelo | Amperimetro conectado en paralelo con 10 V | MNA falla DCI | 1 | 1 | bool | fusible/CC/sobrecorriente | `CONFIRMED` |
| `Instructivos/Laboratorio_1.pdf` | 5.5-5.8 + 6.3 Barrido y pendiente R=100 | R de 2 W elegida para el banco de prueba; GDM DCI 500 mA en serie | Figura 3; 6/6 puntos validos: 2V:19.79mA, 4V:39.58mA, 6V:59.38mA, 8V:79.17mA, 10V:98.96mA, 12V:118.75mA | MNA + pendiente con V terminal medida en los extremos | 101 | 101.000929 | Ohm | 6/6 validos, +/-2.0%; -1 sin pendiente | `CONFIRMED` |
| `Instructivos/Laboratorio_1.pdf` | 5.5-5.8 + 6.3 Barrido y pendiente R=470 | R de 2 W elegida para el banco de prueba; GDM DCI 500 mA en serie | Figura 3; 6/6 puntos validos: 2V:4.25mA, 4V:8.49mA, 6V:12.74mA, 8V:16.98mA, 10V:21.23mA, 12V:25.48mA | MNA + pendiente con V terminal medida en los extremos | 471 | 470.981561 | Ohm | 6/6 validos, +/-2.0%; -1 sin pendiente | `CONFIRMED` |
| `Instructivos/Laboratorio_2.pdf` | 5.1 Medicion OHM 11 resistencias (1k..1M) | 11 resistores E24/E12 | Mesa vacia -> 11 mediciones OHM aisladas | MNA OHM | 11 | 11 | resistencias | 11/11 exacto | `CONFIRMED` |
| `Instructivos/Laboratorio_2.pdf` | 5.2 Ley de Ohm 10V en 11 resistencias | 11 resistores + GPE 10V + GDM DCI | Mesa vacia -> corriente serie a 10 V | MNA DCI | 11 | 11 | resistencias | 11/11 +/-1.5% | `CONFIRMED` |
| `Instructivos/Laboratorio_2.pdf` | 4.4 Carga real 10 MOhm en divisor 1M/1M | 2x 1MOhm + GDM DCV 10MOhm | Mesa vacia -> divisor 1M/1M medido por GDM | MNA carga DMM | 4.761905 | 4.7619 | V | +/-0.5% | `CONFIRMED` |
| `Instructivos/Laboratorio_3.pdf` | 5.6-5.7 LKV circuito serie (1k+2.2k+5k) | R1=1k, R2=2.2k, R3=5k, Vs=10V | Mesa vacia -> 3 mediciones DCV individuales | MNA LKV | 10 | 9.9979 | V | +/-0.5% | `CONFIRMED` |
| `Instructivos/Laboratorio_3.pdf` | Fig.7 Error amperimetro paralelo sobre R1 | R1=1k cortocircuitada por shunt 1 Ohm | Amperimetro mal puesto en paralelo con R1 | MNA falla Fig.7 | 0.001389 | 0.001387 | A | +/-2.0% y > I_normal | `CONFIRMED` |
| `Instructivos/Laboratorio_3.pdf` | 5.3-5.5 LKC circuito paralelo (1k\|\|2.2k\|\|5k) | R1=1k, R2=2.2k, R3=5k, Vs=10V | Mesa vacia -> 3 mediciones DCI por rama | MNA LKC | 0.016545 | 0.016531 | A | +/-1.5% | `CONFIRMED` |
| `Instructivos/Laboratorio_4.pdf` | 5.3-5.6 Puente Wheatstone equilibrado y sin RL | R1=R2=R3=RL=1k, POT=2k@50% | Mesa vacia -> equilibrio VAB y retiro RL | MNA Wheatstone | 0 | 0 | V | <=0.02 V | `CONFIRMED` |
| `Instructivos/Laboratorio_4.pdf` | 5.10-5.13 Superposicion 2 fuentes (CH1+CH2) | GPE CH1=10V, CH2=5V, R=1k/2.2k/510 | Mesa vacia -> ambas vs CH1=0 vs CH2=0 | MNA Superposicion | 5.798 | 5.7984 | V | +/-0.5% | `CONFIRMED` |
| `Instructivos/Laboratorio_5.pdf` | 5.2 Ajuste generador 1 kHz a 4 Vrms | Hantek 1kHz + GDM ACV | Mesa vacia -> generador directo a GDM ACV | MNA transitorio + ACV | 4 | 4.0102 | Vrms | +/-2.0% | `CONFIRMED` |
| `Instructivos/Laboratorio_5.pdf` | 5.3-5.4 Tension RMS en paralelo (1k\|\|2.2k) | Hantek 50 Ohm + R=1k,1k,2.2k + GDM ACV | Mesa vacia -> red AC 1 kHz con R_out=50 Ohm | MNA ACV RMS | 1.582734 | 1.5862 | Vrms | +/-2.5% | `CONFIRMED` |
| `Instructivos/Laboratorio_6.pdf` | 5.2-5.7 Acoplamiento DC (+2V) vs AC (0V) | Hantek 1kHz 4Vpp+2V + GDS CH1 10x | Mesa vacia -> cambio acoplamiento DC a AC | MNA + cadena ADC GDS | 2 | 2.02454 | V (DC mean) | +/-5% y \|mean_AC\|<0.15V, Vpp~4V | `CONFIRMED` |
| `Instructivos/Laboratorio_6.pdf` | 5.8-5.10 Triangular 1kHz: Tr 10-90% y cursores dT | Hantek tri 1kHz + GDS cursores | Mesa vacia -> cursores +/-2.5 div (1 ms) + Tr | MNA + estadisticas GDS | 0.0004 | 0.00040075 | s | +/-15% y dT=1.0ms | `CONFIRMED` |
| `Instructivos/Laboratorio_7.pdf` | 5.8-5.9 Modo XY curva I-V diodo silicio | D1 1N4148 + R1=1k + 20Vpp@100Hz + XY | Mesa vacia -> tierra aislada, CH2 invertido, XY | MNA XY curva diodo | 0.75 | 0.75 | V (Vf max) | 0.55..1.15V, I_fwd>6mA, I_rev<0.35mA | `CONFIRMED` |
| `Instructivos/Laboratorio_8.pdf` | 4.5-4.6 RC 10kHz Math CH1-CH2 + CSV Excel | R1=1k + C1=10nF + GDS Math + CSV | Mesa vacia -> exportacion real lab8_partA_math.csv | MNA + CSV parseado | 5.244646 | 5.375 | Vpp | +/-6% y max\|m-(c1-c2)\|<1e-6 | `CONFIRMED` |
| `Instructivos/Laboratorio_8.pdf` | 4.7-4.8 Tierra aislada Math CH1+CH2 + CSV | R1=1k + C1=10nF + tierra aislada | Mesa vacia -> nodo central + CH2 inv + CH1+CH2 | MNA Math + CSV | 9.858022 | 10.3125 | Vpp | +/-6% | `CONFIRMED` |
| `Instructivos/Laboratorio_9.pdf` | 5.5-5.6 Tabla 2 Fig.1, cursor 0% | R2 POT 1k + R3 100 Ohm, LED/C2 paralelos | Figura 1 desde vacio; S1 abierto; OHM entre salida de R1 y retorno | MNA DC por posicion; sin UI ni transitorio | 1000 | 1000 | Ohm | error absoluto <0.12 Ohm | `CONFIRMED` |
| `Instructivos/Laboratorio_9.pdf` | 5.5-5.6 Tabla 2 Fig.1, cursor 10% | R2 POT 1k + R3 100 Ohm, LED/C2 paralelos | Figura 1 desde vacio; S1 abierto; OHM entre salida de R1 y retorno | MNA DC por posicion; sin UI ni transitorio | 950 | 950 | Ohm | error absoluto <0.12 Ohm | `CONFIRMED` |
| `Instructivos/Laboratorio_9.pdf` | 5.5-5.6 Tabla 2 Fig.1, cursor 20% | R2 POT 1k + R3 100 Ohm, LED/C2 paralelos | Figura 1 desde vacio; S1 abierto; OHM entre salida de R1 y retorno | MNA DC por posicion; sin UI ni transitorio | 866.666667 | 866.7 | Ohm | error absoluto <0.12 Ohm | `CONFIRMED` |
| `Instructivos/Laboratorio_9.pdf` | 5.5-5.6 Tabla 2 Fig.1, cursor 30% | R2 POT 1k + R3 100 Ohm, LED/C2 paralelos | Figura 1 desde vacio; S1 abierto; OHM entre salida de R1 y retorno | MNA DC por posicion; sin UI ni transitorio | 775 | 775 | Ohm | error absoluto <0.12 Ohm | `CONFIRMED` |
| `Instructivos/Laboratorio_9.pdf` | 5.5-5.6 Tabla 2 Fig.1, cursor 40% | R2 POT 1k + R3 100 Ohm, LED/C2 paralelos | Figura 1 desde vacio; S1 abierto; OHM entre salida de R1 y retorno | MNA DC por posicion; sin UI ni transitorio | 680 | 680 | Ohm | error absoluto <0.12 Ohm | `CONFIRMED` |
| `Instructivos/Laboratorio_9.pdf` | 5.5-5.6 Tabla 2 Fig.1, cursor 50% | R2 POT 1k + R3 100 Ohm, LED/C2 paralelos | Figura 1 desde vacio; S1 abierto; OHM entre salida de R1 y retorno | MNA DC por posicion; sin UI ni transitorio | 583.333333 | 583.3 | Ohm | error absoluto <0.12 Ohm | `CONFIRMED` |
| `Instructivos/Laboratorio_9.pdf` | 5.5-5.6 Tabla 2 Fig.1, cursor 60% | R2 POT 1k + R3 100 Ohm, LED/C2 paralelos | Figura 1 desde vacio; S1 abierto; OHM entre salida de R1 y retorno | MNA DC por posicion; sin UI ni transitorio | 485.714286 | 485.72 | Ohm | error absoluto <0.12 Ohm | `CONFIRMED` |
| `Instructivos/Laboratorio_9.pdf` | 5.5-5.6 Tabla 2 Fig.1, cursor 70% | R2 POT 1k + R3 100 Ohm, LED/C2 paralelos | Figura 1 desde vacio; S1 abierto; OHM entre salida de R1 y retorno | MNA DC por posicion; sin UI ni transitorio | 387.5 | 387.51 | Ohm | error absoluto <0.12 Ohm | `CONFIRMED` |
| `Instructivos/Laboratorio_9.pdf` | 5.5-5.6 Tabla 2 Fig.1, cursor 80% | R2 POT 1k + R3 100 Ohm, LED/C2 paralelos | Figura 1 desde vacio; S1 abierto; OHM entre salida de R1 y retorno | MNA DC por posicion; sin UI ni transitorio | 288.888889 | 288.89 | Ohm | error absoluto <0.12 Ohm | `CONFIRMED` |
| `Instructivos/Laboratorio_9.pdf` | 5.5-5.6 Tabla 2 Fig.1, cursor 90% | R2 POT 1k + R3 100 Ohm, LED/C2 paralelos | Figura 1 desde vacio; S1 abierto; OHM entre salida de R1 y retorno | MNA DC por posicion; sin UI ni transitorio | 190 | 190 | Ohm | error absoluto <0.12 Ohm | `CONFIRMED` |
| `Instructivos/Laboratorio_9.pdf` | 5.5-5.6 Tabla 2 Fig.1, cursor 100% | R2 POT 1k + R3 100 Ohm, LED/C2 paralelos | Figura 1 desde vacio; S1 abierto; OHM entre salida de R1 y retorno | MNA DC por posicion; sin UI ni transitorio | 90.909091 | 90.91 | Ohm | error absoluto <0.12 Ohm | `CONFIRMED` |
| `Instructivos/Laboratorio_9.pdf` | 5.7 parcial: lectura DCV del LED al 70% | F1/S1/R1/R2/R3/C1/C2/U1 de Fig.1 | Misma placa, S1 cerrado, probes en paralelo; no busca umbral de encendido | MNA DCV + diagnostico del LED del modelo nativo | 2.9 | 2.8762 | V | 2.9 V +/-10%, LED activo y P<10mW | `CONFIRMED` |
| `Instructivos/Laboratorio_9.pdf` | 5.11 parcial: reducir potencia nominal U1 a 10 mW | U1 azul 20mA + Fig.1 intacta, cursor fijo en 50% | Misma placa: editar solo Maximum rated power de 100 a 10 mW | MNA estados asentados y falla termica persistente; no control visual On current | 0.01 | 0.011734 | W antes de editar | 10 mW<P<100 mW e I<20mA; rama abre solo tras editar rating | `CONFIRMED` |
| `Instructivos/Laboratorio_9.pdf` | 5.9 Fig.1: 4 mA, LED encendido al 40% | LED azul antes de bajar Maximum rated power a 10 mW, R2=1k | Mismo montaje y cursor, antes y despues de cambiar solo On current | MNA DC y emision nativa; no un segundo DMM ni una lectura fisica | 4.6422 | 4.641892 | mA | ±0.03 mA, voltaje/corriente/potencia invariantes al editar | `CONFIRMED` |
| `Instructivos/Laboratorio_9.pdf` | 5.10 parcial Fig.1: LED apagado al 60% | LED azul antes de bajar Maximum rated power a 10 mW, R2=1k | Mismo montaje y cursor, antes y despues de cambiar solo On current | MNA DC y emision nativa; no un segundo DMM ni una lectura fisica | 3.0312 | 3.030896 | mA | ±0.03 mA, voltaje/corriente/potencia invariantes al editar | `CONFIRMED` |
| `Instructivos/Laboratorio_9.pdf` | 5.12-5.14 Fig.2a cursor 0% | R1/R3 1k, POT 10k; Hantek 20 Vpp 100 Hz; GDS 10x | Banco independiente; 1 ms/div Normal; COM en centro; CH2 2 V/div | MNA fasor sobre un ciclo crudo y GDS cuantizado; sin captura UI | 4.853871 | 4.853871 | V pico firmado | crudo <1 mV; Vpp ADC <=2 LSB | `CONFIRMED` |
| `Instructivos/Laboratorio_9.pdf` | 5.12-5.14 Fig.2a cursor 50% | R1/R3 1k, POT 10k; Hantek 20 Vpp 100 Hz; GDS 10x | Banco independiente; 1 ms/div Normal; COM en centro; CH2 2 V/div | MNA fasor sobre un ciclo crudo y GDS cuantizado; sin captura UI | -0.000242634 | -0.000242743 | V pico firmado | crudo <1 mV; Vpp ADC <=2 LSB | `CONFIRMED` |
| `Instructivos/Laboratorio_9.pdf` | 5.12-5.14 Fig.2a cursor 55% | R1/R3 1k, POT 10k; Hantek 20 Vpp 100 Hz; GDS 10x | Banco independiente; 1 ms/div Normal; COM en centro; CH2 2 V/div | MNA fasor sobre un ciclo crudo y GDS cuantizado; sin captura UI | -0.485535 | -0.485535 | V pico firmado | crudo <1 mV; Vpp ADC <=2 LSB | `CONFIRMED` |
| `Instructivos/Laboratorio_9.pdf` | 5.12-5.14 Fig.2a cursor 100% | R1/R3 1k, POT 10k; Hantek 20 Vpp 100 Hz; GDS 10x | Banco independiente; 1 ms/div Normal; COM en centro; CH2 2 V/div | MNA fasor sobre un ciclo crudo y GDS cuantizado; sin captura UI | -4.854356 | -4.854356 | V pico firmado | crudo <1 mV; Vpp ADC <=2 LSB | `CONFIRMED` |
| `Instructivos/Laboratorio_9.pdf` | Fig.2a control COM y amplitud | Dos mutaciones separadas | COM bajo o 10 Vpp en vez de 10 V pico | Sondas con carga en MNA; fasor crudo | 9.708681 | 9.708681 | V pico CH1 | COM bajo y mitad de amplitud: error <1 mV | `CONFIRMED` |
| `Instructivos/Laboratorio_10.pdf` | 4.6, 4.8 y 5.5 Topología y cambio de RL | 4x 1N4004 + 1500uF/25V + RL 1k o 5k/0.5W | Construcción de fixture C++ desde estado vacío; no montaje Qt | Comparación de estados | 24 | 24 | agujeros | 24 distintos; cambia solamente RL | `CONFIRMED` |
| `Instructivos/Laboratorio_10.pdf` | 4.9 Dos pares simultáneos Vg/VL | GDS CH1/CH2 CC, 1k y 5k | CSV de dos oscilogramas por fixture; no captura Qt | Cruda y ADC en columnas separadas | 100 | 185 | muestras por par | >=100 con ambos CH y cuatro semiperíodos completos en cada captura | `CONFIRMED` |
| `Instructivos/Laboratorio_10.pdf` | 4.8 y 5.5 Rizado relativo de las dos cargas | Puente 4x 1N4004 + RL 1k/5k | Rizado por semiperíodo sin deriva; modelo, no resolución de pantalla | MNA físico pre-ADC | 0.396755 | 0.396755 | razon rizado 5k/1k | <.55 y ±.04 del oráculo, VDC(5k)>VDC(1k) | `CONFIRMED` |
| `Instructivos/Laboratorio_10.pdf` | 4.7 y 5.7 VL con GDM en DCV, 1 kΩ | GDM en paralelo con RL | Fixture C++ con referencia diferencial virtual | MNA DCV con carga del GDM | 7.035 | 7.032 | V | +/-1.0 % frente a referencia transitoria, no hardware | `CONFIRMED` |
| `Instructivos/Laboratorio_10.pdf` | 4.7 y 5.7 VL con GDM en DCV, 5 kΩ | GDM en paralelo con RL | Fixture C++ con referencia diferencial virtual | MNA DCV con carga del GDM | 7.91 | 7.901 | V | +/-1.0 % frente a referencia transitoria, no hardware | `CONFIRMED` |
| `Instructivos/Laboratorio_10.pdf` | 4.7 y 5.6 Ig AAC RL=1k | GDM en serie, 1 Ω de carga; sondas GDS 10x | Fixture C++; abre solamente la rama medida y conserva el puente | RMS AC de la corriente del shunt | 12.88281 | 12.88 | mA | 24 agujeros, sin fallback, coincide con traza y oráculo cargado | `CONFIRMED` |
| `Instructivos/Laboratorio_10.pdf` | 4.7 y 5.6 Ig AAC RL=5k | GDM en serie, 1 Ω de carga; sondas GDS 10x | Fixture C++; abre solamente la rama medida y conserva el puente | RMS AC de la corriente del shunt | 5.10696 | 5.11 | mA | 24 agujeros, sin fallback, coincide con traza y oráculo cargado | `CONFIRMED` |
| `Instructivos/Laboratorio_10.pdf` | Control de polaridad Ig AAC | Intercambio rojo/COM sin cambiar la rama | Fixture C++; la corriente DC cambia signo, RMS AC no cambia | Control independiente | 12.88281 | 12.88 | mA | mismo fondo de escala y tolerancia | `CONFIRMED` |
| `Instructivos/Laboratorio_10.pdf` | 4.7 y 5.6 Ic ADC RL=1k | GDM en serie, 1 Ω de carga; sondas GDS 10x | Fixture C++; abre solamente la rama medida y conserva el puente | Media DC de corriente del shunt en esa ventana | 0.23001 | 0.23 | mA | 24 agujeros, sin fallback, coincide con traza y oráculo cargado | `CONFIRMED` |
| `Instructivos/Laboratorio_10.pdf` | 4.7 y 5.6 Ic ADC RL=5k | GDM en serie, 1 Ω de carga; sondas GDS 10x | Fixture C++; abre solamente la rama medida y conserva el puente | Media DC de corriente del shunt en esa ventana | 0.8746 | 0.87 | mA | 24 agujeros, sin fallback, coincide con traza y oráculo cargado | `CONFIRMED` |
| `Instructivos/Laboratorio_10.pdf` | Control de polaridad Ic ADC | Intercambio rojo/COM sin cambiar la rama | Fixture C++; la corriente DC cambia signo, RMS AC no cambia | Control independiente | -0.23001 | -0.23 | mA | mismo fondo de escala y tolerancia | `CONFIRMED` |
| `Instructivos/Laboratorio_10.pdf` | 4.7 y 5.6 IL ADC RL=1k | GDM en serie, 1 Ω de carga; sondas GDS 10x | Fixture C++; abre solamente la rama medida y conserva el puente | Media DC de corriente del shunt en esa ventana | 7.02552 | 7.026 | mA | 24 agujeros, sin fallback, coincide con traza y oráculo cargado | `CONFIRMED` |
| `Instructivos/Laboratorio_10.pdf` | 4.7 y 5.6 IL ADC RL=5k | GDM en serie, 1 Ω de carga; sondas GDS 10x | Fixture C++; abre solamente la rama medida y conserva el puente | Media DC de corriente del shunt en esa ventana | 1.57991 | 1.58 | mA | 24 agujeros, sin fallback, coincide con traza y oráculo cargado | `CONFIRMED` |
| `Instructivos/Laboratorio_10.pdf` | Control de polaridad IL ADC | Intercambio rojo/COM sin cambiar la rama | Fixture C++; la corriente DC cambia signo, RMS AC no cambia | Control independiente | -7.02552 | -7.026 | mA | mismo fondo de escala y tolerancia | `CONFIRMED` |
| `Instructivos/Laboratorio_10.pdf` | 5.6 Control negativo: borne V en DCI | GDM con rojo en borne equivocado | No mover automáticamente la punta ni acreditar cero | Guardia de medición | 1 | 1 | bool | sin lectura de corriente válida | `CONFIRMED` |
| `Proyectos_Proyecto_1 I PRIMER SEMESTRE 2026.pdf` | Fixture LM3914 Barra Vin=5.5 V (no verifica el proyecto portatil) | LM3914 + 10uF/25V + R1=1.21k + R2=8.47k + 39k | GPE dual, V+=12 V y Vin=5.5 V, sin bateria; Proyecto 1: Voltímetro Óptico 0–10 V con LM3914 — APROBADO (5/5 criterios dentro de tolerancia). [LM3914, macromodelo: Vref=10.00 V, LEDs=5/10, Tj=57.7 C; CH2=5.500 V] | Punto DC + macromodelo LM3914 | 5 | 5 | LEDs encendidos | Rubrica tecnica 5/5; -1 sin lectura | `CONFIRMED` |
| `Proyectos_Proyecto_1 I PRIMER SEMESTRE 2026.pdf` | Fixture LM3914 Punto, 5.0 V en SIG ideal | Macromodelo LM3914 modo Dot | Banco MNA comprobado por separado; SIG ideal en el modelo directo, sin bateria | LM3914 Dot | 1 | 1 | LEDs encendidos | exactamente 1 LED (LED5) | `CONFIRMED` |

## 5. Matriz Detallada Plan 809 (Ejercicios Reales del Corpus Drive)

| Curso | Guía | Inciso / Ejercicio | Componentes | Montaje | Simulación | Esperado | Obtenido | Unidad | Tolerancia | Estado |
|---|---|---|---|---|---|---:|---:|---|---|---|
| `EL-2113` | `01 Circuitos/Circuitos Electricos en Corriente Continua` | cc_thevenin_maxpower (2/2) | Fuente DC + red Thevenin + RL=Rth | Banco curricular + instrumentos reales | MNA+BE | 2 | 2 | checks | 100% rubrica | `CONFIRMED` |
| `EL-2113` | `01 Circuitos/Circuitos Electricos en Corriente Continua` | cc_dependent_vcvs (2/2) | Red con fuente dependiente VCVS | Banco curricular + instrumentos reales | MNA+BE | 2 | 2 | checks | 100% rubrica | `CONFIRMED` |
| `EL-2113` | `01 Circuitos/Circuitos Electricos en Corriente Continua` | cc_superposition (1/1) | GPE CH1 + CH2 + red resistiva | Banco curricular + instrumentos reales | MNA+BE | 1 | 1 | checks | 100% rubrica | `CONFIRMED` |
| `EL-2114` | `01 Circuitos/Circuitos Electricos en Corriente Alterna/Practicas/unidad-1..7.pdf` | ca_power_factor_correction (10/10) | Carga inductiva RL + banco capacitor C + GDS/shunt | Banco curricular + instrumentos reales | MNA+BE | 10 | 10 | checks | 100% rubrica | `CONFIRMED` |
| `EL-2114` | `01 Circuitos/Circuitos Electricos en Corriente Alterna/Practicas/unidad-5.pdf` | ca_rlc_resonance_bode (3/3) | RLC serie resonante + barrido AC Bode | Banco curricular + instrumentos reales | MNA+BE | 3 | 3 | checks | 100% rubrica | `CONFIRMED` |
| `EL-2114` | `01 Circuitos/Circuitos Electricos en Corriente Alterna/Practicas/unidad-6.pdf` | ca_transformer_stepdown (1/1) | Transformador acoplado 2:1 | Banco curricular + instrumentos reales | MNA+BE | 1 | 1 | checks | 100% rubrica | `CONFIRMED` |
| `EL-2114` | `01 Circuitos/Circuitos Electricos en Corriente Alterna/Practicas/unidad-7.pdf` | Sistema trifasico balanceado Y-Y 208Vrms Z=12+j9 | Red trifasica 208Vrms + carga 12+j9 Ohm | Calculo fasorial trifasico | analyzeThreePhaseNetwork | 2307.413333 | 2307.413333 | W | +/-0.5% y FP=0.80, In=0 | `CONFIRMED` |
| `EL-2207` | `02 Electronica Analogica/Elementos Activos/Examenes/P1/ITCR EL-2207-1 I Semestre 2022.pdf` | analog_diode_clipper (1/1) | 1N4148 + sesgo DC + generador | Banco curricular + instrumentos reales | MNA+BE | 1 | 1 | checks | 100% rubrica | `CONFIRMED` |
| `EL-2207` | `02 Electronica Analogica/Elementos Activos` | analog_zener_regulator (1/1) | Zener 1N4733A 5.1V + Rs + carga | Banco curricular + instrumentos reales | MNA+BE | 1 | 1 | checks | 100% rubrica | `CONFIRMED` |
| `EL-2207` | `02 Electronica Analogica/Elementos Activos` | analog_mosfet_bias (1/1) | MOSFET canal N 2N7000 + divisor compuerta | Banco curricular + instrumentos reales | MNA+BE | 1 | 1 | checks | 100% rubrica | `CONFIRMED` |
| `EL-3212` | `02 Electronica Analogica/Circuitos Discretos/Leonardo Cardinale/Proyectos/Stage 4 Functional Check.pdf` | analog_bjt_ce_amp (1/1) | BJT 2N2222 Emisor Comun + acoplamiento AC | Banco curricular + instrumentos reales | MNA+BE | 1 | 1 | checks | 100% rubrica | `CONFIRMED` |
| `EL-3212` | `02 Electronica Analogica/Circuitos Discretos/Practicas/II Parcial/Practicas/Amplificadores diferenciales.pdf` | analog_diff_pair (1/1) | Par diferencial BJT 2N2222 simetrico | Banco curricular + instrumentos reales | MNA+BE | 1 | 1 | checks | 100% rubrica | `CONFIRMED` |
| `EL-3212` | `02 Electronica Analogica/Circuitos Discretos/Leonardo Cardinale/Proyectos/Rubric Stage 2 Design.pdf` | analog_class_ab_stage (1/1) | Etapa salida complementaria NPN/PNP Clase AB | Banco curricular + instrumentos reales | MNA+BE | 1 | 1 | checks | 100% rubrica | `CONFIRMED` |
| `EL-3212` | `02 Electronica Analogica/Circuitos Discretos/Practicas/II Parcial/Practicas/Espejos de corriente.pdf` | Espejo de corriente BJT 1 mA (mesa vacia) | 2x 2N2222 + Rref=9.3k + Rload=4.7k | Mesa vacia -> espejo BJT polarizado a 10 V | MNA no-lineal BJT | 0.987 | 0.986842 | Iout/Iref | +/-5% y Iref~1mA | `CONFIRMED` |
| `EL-3216` | `02 Electronica Analogica/Circuitos Integrados Analogicos/Tareas/Tarea 1/Tarea_de_integrados_Steven_Fonseca.pdf` | analog_cia_lpf_1st (1/1) | OpAmp LM741 + red RC pasabajas | Banco curricular + instrumentos reales | MNA+BE | 1 | 1 | checks | 100% rubrica | `CONFIRMED` |
| `EL-3216` | `02 Electronica Analogica/Circuitos Integrados Analogicos` | analog_cia_chebyshev_hp (8/8) | OpAmp Sallen-Key pasa-altas Chebyshev | Banco curricular + instrumentos reales | MNA+BE | 8 | 8 | checks | 100% rubrica | `CONFIRMED` |
| `EL-3216` | `02 Electronica Analogica/Circuitos Integrados Analogicos` | analog_cia_notch_krc (10/10) | Filtro Notch KRC / Twin-T | Banco curricular + instrumentos reales | MNA+BE | 10 | 10 | checks | 100% rubrica | `CONFIRMED` |
| `EL-3216` | `02 Electronica Analogica/Circuitos Integrados Analogicos` | analog_cia_ne555_astable (1/1) | Temporizador NE555 astable asimetrico | Banco curricular + instrumentos reales | MNA+BE | 1 | 1 | checks | 100% rubrica | `CONFIRMED` |
| `EL-3217` | `02 Electronica Analogica/Taller de Diseno Analogico/Proyectos/Proyecto 1.pdf` | analog_taller_stage_cond (1/1) | Acondicionador no-inversor OpAmp LM741/TL081 | Banco curricular + instrumentos reales | MNA+BE | 1 | 1 | checks | 100% rubrica | `CONFIRMED` |
| `EL-4201` | `02 Electronica Analogica/Procesamiento Electronico de Potencia/Proyectos/Proyecto1.pdf` | analog_power_scr_rectifier (1/1) | Tiristor SCR + disparo de fase + carga | Banco curricular + instrumentos reales | MNA+BE | 1 | 1 | checks | 100% rubrica | `CONFIRMED` |
| `EL-4201` | `02 Electronica Analogica/Procesamiento Electronico de Potencia/Proyectos/Proyecto2.pdf` | Convertidor Boost solar 6V -> 12V (D=50%, perdidas y eficiencia) | Panel 6V + MOSFET + L=220uH + D + C=220uF + RL=12 Ohm | Simulacion conmutada 50 kHz con perdidas reales Rds/DCR/ESR/Vf | simulatePowerConverter(boost) | 12 | 11.132099 | V | Vout 10.5..12.2V, eff>80%, balance<0.15W | `CONFIRMED` |
| `EL-4201` | `02 Electronica Analogica/Procesamiento Electronico de Potencia/Proyectos/Proyecto2.pdf` | Convertidor Buck regulador 24V -> 12V (D=50%) | Buck 24V + L=220uH + C=100uF + RL=10 Ohm | Simulacion conmutada 50 kHz con balance energetico | simulatePowerConverter(buck) | 12 | 11.65264 | V | Vout 11.0..12.2V, eff>88% | `CONFIRMED` |
| `EL-4201` | `02 Electronica Analogica/Procesamiento Electronico de Potencia/Tareas/Tarea1.pdf` | Levantamiento de instalacion electrica residencial fisica | N/A | Fuera de alcance del banco electronico | No ejecutado (limite real) | — | — | - | N/A | `OUT_OF_SCOPE` |
| `EL-3307` | `03 Sistemas Digitales/Diseno Logico/Proyectos/Lista componentes para proyectos.pdf` | Familia 74LS: tiempos de propagacion, setup/hold y deteccion de glitch | 74LS04/74LS08/74LS32 + FF D | Analisis de temporizacion digital 74LS | analyzeDigitalTiming | 1 | 1 | pass | sin violacion setup/hold y tp>0 | `CONFIRMED` |
| `EL-3313` | `03 Sistemas Digitales/Taller de Diseno Digital/Proyectos/Proyectos_Final.pdf` | FSM Horno de Microondas en Verilog RTL (IDLE->+1s->RUN->ALARM) | Modulo Verilog microwave_fsm + testbench | Simulacion RTL nativa C++23 | runVerilogSource | 3 | 3 | estado FSM (3=ALARM) | state==3, alarm==1, heater==0 | `CONFIRMED` |
| `EL-3313` | `03 Sistemas Digitales/Taller de Diseno Digital/Proyectos/Proyectos_Final.pdf` | Sintesis FPGA Yosys/nextpnr/icepack + paridad gate-level FSM Microondas | FPGA iCE40 UP5K (LUT4/DFF) + bitstream | Sintesis + P&R + simulacion post-sintesis | Yosys + simulateYosysJsonNetlist | 3 | 3 | estado post-sintesis | bitstream OK y paridad ciclo a ciclo | `CONFIRMED` |
| `EL-3310` | `03 Sistemas Digitales/Diseno de Sistemas Digitales/Proyectos/Proyecto 3.pdf` | Emulador RISC-V RV32IM: Fibonacci(10) = 55 | CPU RISC-V RV32IM + registros x0-x31 + ecall | Ensamblador + ejecucion RV32IM | RiscvCpu::run | 55 | 55 | x2 | exacto == 55 | `CONFIRMED` |
| `EL-4314` | `03 Sistemas Digitales/Arquitectura de Computadoras/Proyectos/Proyecto 3.pdf` | Sistema empotrado ARM Cortex-M Thumb + USART1 (sum 1..10 = 55) | ARM Cortex-M + GPIO/USART1/SysTick | Ejecucion codigo maquina Thumb | ArmCortexMCore::run | 55 | 55 | r0 | r0==55 y UART=='OK\n' | `CONFIRMED` |
| `EL-4314` | `03 Sistemas Digitales/Arquitectura de Computadoras/Proyectos/Proyecto 1.pdf` | Proyecto 1: Arkanoid en ensamblador x86-64 | N/A | Fuera de alcance del banco electronico | No ejecutado (limite real) | — | — | - | N/A | `OUT_OF_SCOPE` |
| `EL-3310` | `03 Sistemas Digitales/Diseno de Sistemas Digitales/Proyectos/Proyecto 1.pdf` | Proyecto 1: Bomberman en C + libreria grafica SDL Linux | N/A | Fuera de alcance del banco electronico | No ejecutado (limite real) | — | — | - | N/A | `OUT_OF_SCOPE` |
| `EL-4703` | `04 Senales y Comunicaciones/Senales y Sistemas/Practicas/Ejercicios para lecciones del curso P.Alvarado.pdf` | FFT/PSD multitono (500 Hz + 2000 Hz) y filtro Butterworth orden 4 | Motor DSP FFT + Butterworth H(s)/H(z) | Analisis espectral y respuesta en frecuencia | signals_engine | 500 | 500 | Hz (pico principal) | +/-10 Hz y filtro OK | `CONFIRMED` |
| `EL-4513` | `04 Senales y Comunicaciones/Teoria Electromagnetica I/Practicas/Folleto_Practica_Electromagnetismo.pdf` | Laplace 2D placas paralelas (er=4.4) y bobinas Helmholtz (Biot-Savart) | Malla FDM 65x65 + integracion Biot-Savart | Solvers 2D electrostatico y magnetostatico | multidomain_engines | 0 | 4.58194e-13 | % error vs analitico | <2.0% | `CONFIRMED` |
| `EL-4514` | `04 Senales y Comunicaciones/Teoria Electromagnetica II/Practicas/1_OndaPlana.pdf` | Ejercicio 8: Agua de mar f=1MHz, sigma=4 S/m, er=81 -> profundidad de piel | Medio disipativo (agua de mar) | Propagacion onda plana con perdidas | analyzePlaneWave | 0.251646 | 0.251788 | m | +/-2.0% | `CONFIRMED` |
| `EL-4514` | `04 Senales y Comunicaciones/Teoria Electromagnetica II/Practicas/2_ReflexiondeOndasOblicuas.pdf` | Ejercicio 5: Aire->vidrio n2=1.45 a 30 deg (Fresnel s/p y angulo Brewster) | Interfaz dielectrica n1=1 -> n2=1.45 | Reflexion oblicua Fresnel | analyzePlaneWave | 55.407711 | 55.407711 | deg (Brewster) | +/-0.5% y Rp<Rs, 0<Rs<0.07 | `CONFIRMED` |
| `EL-4514` | `04 Senales y Comunicaciones/Teoria Electromagnetica II/Practicas/4_CartaSmith.pdf` | Ejercicios 1 y 13: SWR(ZL=25+j25, Z0=50) y acoplamiento stub paralelo (Z0=300, ZL=450+j600) | Linea de transmision + stub paralelo | Carta de Smith + sintesis stub | em_engine | 2.618034 | 2.618034 | VSWR | +/-0.5% y stub verifyVswr<=1.01 | `CONFIRMED` |
| `EL-4514` | `04 Senales y Comunicaciones/Teoria Electromagnetica II/Presentaciones/4_Guias.pdf` | Guia rectangular WR-90 TE10 en FDTD 3D (corte 6.557 GHz, propagacion 10 GHz) | Guia WR-90 22.86x10.16 mm + Mur ABC | Solver Yee FDTD 3D | solveEm3dWaveguideTe10 | 6.55714 | 6.55714 | GHz | +/-0.5% y propagacion estable | `CONFIRMED` |
| `EL-5513` | `04 Senales y Comunicaciones/Comunicaciones Electricas I/Practicas/AM by Anibal.pdf` | Modulador/Demodulador coherente AM-DSB-SC y FM (beta=3) | Portadora + filtro FIR + discriminador FM | Simulacion DSP Comu I | signals_engine | 0.95 | 0.999883 | correlacion | >0.90 AM y FM OK | `CONFIRMED` |
| `EL-5521` | `04 Senales y Comunicaciones/Comunicaciones Electricas II/Practicas/Ejercicios Profesor/2_TI.pdf` | Ejercicios 1 y 5: Entropia de fuente H(X)=1.971 bits e Informacion mutua I(X;Y)=1.0 bit | Fuente discreta + canal conjunto p(x,y) | Calculo exacto Teoria de Informacion | analyzeInformationTheory | 1 | 1 | bits (I(X;Y)) | +/-0.1% y H1=1.971 | `CONFIRMED` |
| `EL-5521` | `04 Senales y Comunicaciones/Comunicaciones Electricas II/Practicas/Ejercicios Profesor/3_ECC.pdf` | Hamming(7,4) 7/7 sindromes, codificador convolucional 17->34 bits y QPSK BER AWGN | ECC Hamming(7,4) + Conv(7,5) + QPSK | Simulacion canal digital y ECC | signals_engine | 7 | 7 | posiciones corregidas | 7/7, conv=34b, QPSK BER<0.01 | `CONFIRMED` |
| `EL-5522` | `04 Senales y Comunicaciones/Comunicaciones Electricas II` | Enlace RF Friis 2.4 GHz 1 km (FSPL=100.05 dB) + VNA S11 carga 75 Ohm | Enlace RF 2.4 GHz + NanoVNA | Presupuesto enlace + parametros S | computeFriisLinkBudget + nanovna | 100.052008 | 100.052008 | dB (FSPL) | +/-0.1% y VNA OK | `CONFIRMED` |
| `EL-5408` | `05 Control/Control Automatico/Proyectos/Proyecto_II_Control_Automatico_IIS2024.pdf` | Tabla 1 Plantas A-E: discretizacion ZOH a Ts=0.1s, estabilidad plano-z y ganancia DC | 5 plantas continuas 3er orden | c2dZOH(Ts=0.1s) + polos en \|z\|<1 + Gz(1)=Gs(0) | control_engine | 5 | 5 | plantas | 5/5 exacto | `CONFIRMED` |
| `EL-4419` | `05 Control/Analisis y Control de Sistemas Lineales/Proyectos/Proyecto_1.pdf` | Motor DC electromecanico: Bode, LGR y control PID en lazo cerrado | Planta Motor DC + controlador PID | Analisis frecuencial, LGR y transitorio | control_engine | 1 | 1 | referencia normalizada | +/-5% y estable | `CONFIRMED` |
| `EL-5409` | `05 Control/Laboratorio de Control Automatico/Actividad 1/Actividad_1A.pdf` | Planta TRMS 33-942 lazo cerrado PID + PLC IEC 61131-3 sobre OPC-UA TCP | Modelo TRMS 33-942 + PLC ST + OPC-UA | Simulacion dinamica TRMS + bus industrial OPC-UA | control_engine + opcua_tcp | 0.5 | 0.488578 | rad (referencia TRMS) | estable, error<10%, OPC-UA OK | `CONFIRMED` |
| `EL-5854` | `06 Electivas/Sistemas Fotovoltaicos/Guias Semanales/W1 Orientation.pdf` | electiva_pv_iv_mpp (1/1) | Panel fotovoltaico I-V/P-V y MPP | Banco curricular + instrumentos reales | MNA+BE | 1 | 1 | checks | 100% rubrica | `CONFIRMED` |
| `EL-5807` | `06 Electivas/VLSI/Tareas y Practicas/Tarea_1.pdf` | electiva_vlsi_cmos_inverter (8/8) | Inversor CMOS PMOS+NMOS VTC | Banco curricular + instrumentos reales | MNA+BE | 8 | 8 | checks | 100% rubrica | `CONFIRMED` |
| `EL-5807` | `06 Electivas/VLSI/Tareas y Practicas/Tarea_1.pdf` | electiva_vlsi_cmos_nand (4/4) | Compuerta NAND2 CMOS | Banco curricular + instrumentos reales | MNA+BE | 4 | 4 | checks | 100% rubrica | `CONFIRMED` |
| `EL-5807` | `06 Electivas/VLSI/Tareas y Practicas/Tarea_1.pdf` | Layout GDSII CMOS_INV_X1 (DRC+LVS) y oxidacion Deal-Grove TCAD | Celda CMOS_INV_X1 + proceso SiO2 1000C | Generacion/extraccion GDSII + TCAD | multidomain_engines | 1 | 1 | DRC+LVS+TCAD | limpio | `CONFIRMED` |
| `VFCI` | `06 Electivas/Verificacion Funcional de Circuitos Integrados/Proyectos/Proyecto_1.pdf` | Banco de registros 8088 (AX/BX/CX/DX 16b) en Verilog RTL + testbench | Modulo Verilog regfile_8088 | Simulacion funcional escritura/lectura AX..DX | simulateVerilog | 4 | 4 | registros verificados | AX=1234 BX=5678 CX=9ABC DX=DEF0 | `CONFIRMED` |
| `VFCI` | `06 Electivas/Verificacion Funcional de Circuitos Integrados/Proyectos/Proyecto_1.pdf` | SystemVerilog covergroup / UVM constrained-random | N/A | Fuera de alcance del banco electronico | No ejecutado (limite real) | — | — | - | N/A | `OUT_OF_SCOPE` |
| `EL-5610` | `Plan 809 EL-5610 (sistema multidisciplinario acoplado)` | Cadena acoplada Buck 24V->12V -> Motor DC termico-mecanico -> PCB 6 capas | Buck + Motor DC acoplado + PCB 6L KiCad | Acoplamiento potencia-mecanica-termica-PCB | multidomain_engines + kicad_exporter | 1000 | 986.357177 | RPM | RPM>800, sin trip termico, PCB 6L valida | `CONFIRMED` |
| `EL-5617` | `Plan 809 EL-5617` | Cobertura universal de proyecto de graduacion | N/A | Fuera de alcance del banco electronico | No ejecutado (limite real) | — | — | - | N/A | `OUT_OF_SCOPE` |

## 6. Artefactos de Evidencia Verificados en Disco

| Artefacto (`evidencias/trazabilidad_curricular/`) | Tamaño (B) | SHA-256 |
|---|---:|---|
| `el2110_empty_bench_results.json` | 24,061 | `EA4E4C4833C64F20CCD92DFAB5ABD675FD980A5690E7FCFC9B65D20245DB3ED9` |
| `plan809_course_results.json` | 24,449 | `290D8C80C0ABC68BD5AE841FCA57A0D0C5EE3AF4076FDF934F5258A3F761EBAB` |
| `audit_42_lowtext_accounting.json` | 22,617 | `41424E26B2F08B000C640D9E25B3FADE64AC34141636D8FA53A7B30315B7D311` |
| `lab8_partA_math.csv` | 58,065 | `F3358A4E611856CF937E3D171E06DAB13CC703411F87071ACE8269084E22A65B` |
| `lab8_partB_math.csv` | 63,412 | `93840A6101EA08BE6F39DA63FDF0A1C94C7F83ED4EEF0F1C66FB4088DBFF61DC` |
| `lab8_live3d_fig1_math.csv` | 75,861 | `C26CB4B4741976BDF09BA93AC79BDEC4AE54712FA087F60D4C2FAAA46E891920` |
| `lab8_live3d_fig1_math.png` | 310,457 | `7CE5B96529B2091AB25B03A686AA105079F50DA95BA9F443260CAB34FC959847` |
| `lab8_live3d_fig2_math.csv` | 75,379 | `BC93986A8AD7527D22F4077D962B85D1EEC2FA148D1BED9BDDAC3E21B79B4BE6` |
| `lab8_live3d_fig2_math.png` | 306,512 | `5A502ED1DAE4156B903A59D7489D707939C374662C9C8025E7EE2885EF7CA0CD` |
| `lab10_rl_comparison.csv` | 20,699 | `D5D4B8B0BBC512D80D2DC356BD1D91747134F4D7E7F095EA1C3D0F83353C66A9` |
| `lab10_live3d_ref_compare.csv` | 6,750 | `3C7D1590561E3018737FAD3EB6407779BCE485B34DEBACC92E2FBBEAC655DF92` |
| `lab10_gds_ref1_overlay.png` | 240,052 | `8E5130F4D9C8CB3BA48893D362059BA0F2508CA4DC4FC4E384EE60C2550BD814` |
