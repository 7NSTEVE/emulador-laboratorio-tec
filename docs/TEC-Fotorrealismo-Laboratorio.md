# Realismo visual del laboratorio 3D

El ejecutable de referencia es `build/lab_3d.exe`, producido por `build.bat` en el
mismo árbol activo que usa Antigravity. La iluminación, los materiales, las
mallas de escena y los componentes se verifican por sus consumidores reales;
una captura no acredita por sí sola equivalencia con un objeto físico.

## Referencias y criterio

- Se conservaron las carátulas calibradas de la escena actual y sus anclajes de
  pantallas, controles y conectores. El [GDS-1000B](https://www.gwinstek.com/en-US/products/detail/GDS-1000B),
  [GDM-8341](https://www.gwinstek.com/en-US/products/detail/GDM-8342_GDM-8341),
  [GPE-2323 (sin A)](https://www.gwinstek.com/en-US/products/detail/GPE-X323) y
  [Hantek HDG3000B](https://www.hantek.com/products/detail/17187) tienen
  referencias oficiales consultables; la variante exacta del Hantek del TEC
  aún requiere confirmación de la etiqueta trasera. Los enlaces no acreditan
  que esas fotos se hayan importado como texturas.
- Las [huellas 3D de KiCad](https://github.com/KiCad/kicad-packages3D) son
  referencias dimensionales para encapsulados comunes; no se copiaron como
  texturas ni se usaron como sustituto de la geometría activa. Para contrastar
  el vidrio axial DO-35, véase [Vishay 1N4148, pág. 3](https://www.vishay.com/docs/81857/1n4148.pdf#page=3).
- El trazado de cobre superior de Arduino se extrajo del archivo de placa
  oficial [UNO R3](https://docs.arduino.cc/hardware/uno-rev3/); la receta y la
  huella del origen constan en `src/lab_3d/qml/UnoCopper.svg`.
- Una referencia de familia no confirma la unidad del TEC: [sondas GW Instek](https://www.gwinstek.com/en-global/products/detail/Oscilloscope_Accessory).
  No se asigna una marca o variante a los accesorios no identificados.

## Cambios que consume el ejecutable

| Familia | Fuente activa | Qué cambia |
|---|---|---|
| Instrumentos | GLB de escena y controles, `Main.qml` | Bisel y vidrio por pantalla; asientos y anillos de control; perfiles BNC, banana y USB; 12 nervaduras del mando Hantek. |
| Banco | `ScreenRenderer.cpp` y `Main.qml` | Laminado, plástico ABS, contactos recesados por material, líneas y posición de orificios preservadas, sombras bajo apoyos. |
| Puntas, cables y pinzas | `LabBridge.cpp` y delegados QML | Tubos continuos en vez de segmentos redondos superpuestos, alivios y empuñaduras, BNC, banana, garra y pivote. |
| Componentes pasivos y optoelectrónica | `PackageGeometry.h` y `LabBridge.cpp` | Perfiles torneados, bobinado, bandas y polaridad, fundas, fusibles, lente y marco del LED. |
| Componentes activos | `LabBridge.cpp` | Geometría explícita para 27 tipos del estado del banco, con patillas y marcas; los cuatro tipos de fuente controlada son representaciones didácticas. |
| Arduino | `ArduinoBench.qml`, `UnoCopper.svg` | Cobre del CAD oficial (501 segmentos, 82 vías), cuerpo y patillas, LCD 16×2 y representación de módulos. |
| Iluminación | `tools/make_studio_ibl.py` y `blender/assets/lab_ibl.hdr` | Luminarias rectangulares, mapa lineal HDR RGBE, sombras más suaves. El empaquetado rastrea también cambios hechos sólo a los recursos. |

El respaldo visual del 12-12 y el constructor de cable histórico de Unity se
consultaron como referencia. No aportaron una malla Qt activa separada: la
implementación del banco, el cable y su inspector queda en el árbol principal.
Los tres rótulos de encendido separados en el grafo GLB son duplicados retirados
de la escena, no controles omitidos.

## Laptops y gráficas integradas

En **Ajustes → Calidad 3D**, **Ligera** conserva el modelo, los cables,
las pantallas dinámicas y la simulación. Sólo reduce los efectos de sombras
y suavizado y limita el buffer de la escena 3D a **1280×720 en la vista general** o **1600×900 en inspección cercana**,
sin reducir el tamaño lógico de controles o menús. **Alta** conserva los
efectos y la resolución nativa. **Automática** aplica Ligera al adaptador
activo con hasta 1 GiB de memoria de vídeo dedicada detectada en Windows;
si el dato no existe, conserva Alta. Se puede elegir manualmente.

Desde consola, `build/lab_3d.exe --quality light` o `--quality high`
aplica el modo sólo a esa ejecución. En el benchmark, `window_pixels`
es el tamaño de la ventana; `scene_pixels` mide el buffer 3D real.
No se debe extrapolar una APU de escritorio a una laptop serie U: para
prometer compatibilidad, probar el mismo circuito y las interacciones
en adaptadores y equipos representativos, idealmente con 8 GB de RAM,
a 720p y 1080p y tanto con batería como conectado. Para repetir una
pasada de referencia en otra máquina:

```powershell
.\build\lab_3d.exe --benchmark 1280x720 --frames 120 --quality light --capture-session --no-control-server --bench-out build/test-results/rendimiento-laptop.json
```

En equipos con escalado de Windows, revise `window_pixels` y
`scene_pixels` en vez del solo argumento lógico del comando.

### Resultados medidos

AMD Ryzen 7 5700G, Radeon integrada seleccionada y confirmada en la traza
D3D11 de Qt. El mismo binario y escena giraron la mesa y accionaron
periódicamente una perilla. Se midieron 90 cuadros por pasada, después del
calentamiento inicial. Son observaciones de escritorio, no de batería,
temperatura sostenida ni laptops de gama baja.

| Ventana | Calidad | Buffer 3D | FPS medios por pasada | p95 de cuadro | RAM residente del proceso |
|---|---|---|---:|---:|---:|
| 1920×1080 | Alta | 1920×966 | 42,1–50,9 | 53,5–63,2 ms | 973–974 MB |
| 1920×1080 | Ligera | 1280×644 | 55,6–56,7 | 44,9–47,5 ms | 824–850 MB |
| 1920×1080 | Automática → Ligera | 1280×644 | 56,8 | 47,5 ms | 826 MB |
| 1280×720 | Ligera | 1280×568 | 55,4–56,1 | 47,1–47,7 ms | 805–806 MB |

Los datos por pasada y sus huellas están en
[`rendimiento-integrada.json`](../evidencias/fotorrealismo_20261213/rendimiento-integrada.json).
Para saber cuándo conviene aumentar o reducir la calidad, compare también
los tiempos de cuadro, no sólo el promedio. La separación entre el tamaño
de la escena y el de sus menús usa el [buffer Offscreen de Qt Quick 3D](https://doc.qt.io/qt-6.8/qml-qtquick3d-view3d.html#explicitTextureWidth-prop).

## Verificación reproducible

Desde la raíz y con el ejecutable Release ya compilado:

```powershell
ctest --test-dir build -C Release --output-on-failure -R 'lab3d_asset_inventory|lab3d_support_contact|lab3d_anchors|lab3d_ui_qt_events|source_integration_gate'
py -3.14 -B tests/test_lab3d_visual_regression.py --components --size 1920x1080 --label despues
py -3.14 -B tests/test_lab3d_visual_regression.py --project-components --size 1920x1080 --label despues
py -3.14 -B tests/test_lab3d_visual_regression.py --tour --runs 1 --size 1920x1080 --bench --label despues
```

El inventario estático comprueba el contenido distribuido sin iniciar la
interfaz. Las pruebas de GPU usan el ejecutable real y guardan capturas,
parámetros y huellas en `build/test-results/auditoria-visual/`. En Qt 6.8.3
las mallas compartidas pueden perder su nodo de GPU al repoblar la mesa; el
código vuelve a publicar sus vértices al reinsertarlas. La comprobación de
superficies, con cámara fija a 1920×1080, busca el cuerpo de la resistencia,
el cobre de la bobina y la funda del capacitor, no sólo los terminales.
El modo
`--components` comprueba estado y diferencias locales alrededor de los
terminales proyectados, no similitud con una fotografía. El modo `--tour`
inspecciona cobertura de vistas y operaciones. Los resultados del portable
anterior tienen su propio hash y no sustituyen la validación del build actual.
Para regenerar el HDR rectangular: `py -3.14 -B tools/make_studio_ibl.py`.

La cobertura se registra por separado para el catálogo curricular, las clases
que se pueden colocar en la mesa, los módulos del Arduino y los recursos 3D
cargados. Herramientas de taller solo catalogadas y variantes sin modelo
preciso deben seguir marcadas PENDING; no cuentan como objetos de la escena.

## Medición en laptop Intel Iris Xe

En un Core i7-1255U, Qt confirmó D3D11 sobre Intel Iris Xe. Se usó el portable anterior a la ronda visual Diode: una pasada de 90 cuadros por modo y resolución, con la misma escena de mesa. No fue una prueba térmica sostenida ni con carga de fondo controlada.

| Ventana | Calidad | FPS medios | p95 | RAM residente | Memoria gráfica DXGI | CPU (núcleos lógicos equivalentes) |
|---|---|---:|---:|---:|---:|---:|
| 1280×720 | Alta | 31,1 | 75,6 ms | 1.059 MB | 530 MB | 3,13 |
| 1280×720 | Ligera | 48,1 | 73,8 ms | 889 MB | 481 MB | 1,22 |
| 1920×1080 | Alta | 33,6 | 72,5 ms | 1.090 MB | 612 MB | 1,67 |
| 1920×1080 | Ligera | 49,0 | 70,9 ms | 926 MB | 504 MB | 1,20 |

El consumo CPU es tiempo total del proceso entre duración, no porcentaje de toda la máquina. DXGI registra memoria, no porcentaje de actividad de la GPU; en una integrada no se suma esa cifra directamente a la RAM residente. A 1080p Ligera el cuadro típico fue de 16,7 ms, pero los cuadros lentos se sintieron: mediana y p95 describen cosas distintas. La diferencia 720p–1080p no es concluyente con una repetición. Esta prueba no representa todos los i3-U ni Ryzen 3-U. [Trazas completas](../evidencias/fotorrealismo_20261213/rendimiento-laptop-iris-xe.json).


## Comparación de montaje con Diode (ronda 2)

La captura aportada por el usuario muestra un UNO, protoboard, resistor axial,
pulsador, LED y puentes. Se compara **el montaje visible y en funcionamiento**,
no similitud de píxeles: la escena TEC mantiene su mesa azul, su portaplaca y
su escala. Ver desde **Digital / MCU → Ver montaje** o usar la cámara MCP
`Montaje UNO` (también `Montaje UNO:superior`). Esta vista ajusta el encuadre a
las dos placas sin moverlas ni cambiar el circuito. En Blink no muestra
los accesorios del otro puesto de experimentos; los 23 pines siguen disponibles.

La referencia no cubre los instrumentos TEC. Para ellos se compara la misma
vista en el ejecutable antes/después y se contrastan los rótulos con las fotos
frontales locales. Algunas letras de las teclas medían menos de 2 mm. Un
render interno pequeño y la mezcla del filtro FXAA suavizaban esos trazos.
La vista general en Ligera mantiene el límite de 1280×720; la vista de detalle
sube hasta 1600×900 cuando está cerca y no aplica FXAA. Alta usa resolución
nativa de pantalla. Esto no altera mallas de colisión, circuitos ni controles.

La protoboard conserva 1.764 centros de contacto. En Alta y de cerca carga una
malla de 42.336 triángulos en un solo lote no seleccionable; los embudos no
reemplazan la superficie de selección. En Ligera se conserva la máscara
filtrada, sin cargar esa malla. La imagen a distancia puede simplificar las
bocas por diseño. No son contactos mecánicos simulados internamente.

El catálogo maestro enumera 49 familias; 30 llevan indicador `visual3d`,
que no garantiza que todas las variantes estén modeladas. En el perímetro de pruebas de la ronda 2 hay 27 clases de
componentes del banco, 19 colocables por MCP y 8 adicionales mediante
proyectos, incluidas cuatro fuentes didácticas. En las familias más amplias,
una resistencia axial no representa la bobinada de potencia, y una puerta
DIP no representa una ALU ni un contador completo. Las herramientas de
reparación de taller que sólo figuran en catálogo **no tienen escena activa**; el calibre es la excepción validada en la ronda 3.


## Próximos montajes por práctica

**ACTUALIZACIÓN 2026-12-14 (`CONFIRMED` en escena 3D y pruebas funcionales; fidelidad fotográfica/comercial exacta permanece `PENDING`):** los 5 montajes listados abajo están integrados en `LabBridge.cpp`, `ArduinoBench.qml`, `tec_labs_catalog.cpp` y `tec_curriculum_catalog.cpp`, y fueron inspeccionados directamente en GPU real (`build/test-results/master_visual_qa/01..04`, `QML_DIAG_LINES=0`).

| Orden y referencia | Estado actual en escena 3D (`2026-12-14`) | Evidencia verificada |
|---|---|---|
| 1. EL-2110, [labs 4 y 9](../src/electronics/tec_labs_catalog.cpp). Guía 9, p. 2: 1 kΩ en fig. 1 y 10 kΩ en fig. 2. | **CONFIRMED (montaje 3D):** potenciómetro de panel con eje, indicador blanco y tres terminales ligado a `potPos`. | `build/test-results/master_visual_qa/01_lab9_panel_pot.png`, `tec_labs_catalog_tests`. |
| 2. Proyecto 1, [LM3914](../src/electronics/lm3914.cpp) elegido por el simulador. | **CONFIRMED (montaje 3D):** PDIP-18 + barra de 10 LEDs cableados en escena con `V+` y modo barra/punto conciliados. | `build/test-results/master_visual_qa/02_proyecto1_lm3914_battery.png`, `lm3914_tests`, `tec_labs_catalog_tests`. |
| 3. Proyecto 1, guía 2026, p. 1, III.1–4. | **CONFIRMED (montaje 3D):** carcasa `BATTERY` desplazada detrás de la fila A (sin solapar `C_DEC`) con dos puntas aisladas y conmutación `toggleProyecto1Battery` que desconecta `PSU_POS`/`PSU_NEG` y `PSU_CH1_POS`/`PSU_CH1_NEG`. | `build/test-results/master_visual_qa/02_proyecto1_lm3914_battery.png`, `lab3d_asset_inventory`. |
| 4. Diseño Lógico, [proyecto P2](../src/curriculum/tec_curriculum_catalog.cpp#L510), `Codigo.ino`. | **CONFIRMED (montaje 3D):** módulo `L298N`, motor CC con hélice y bastidor `2×2` de cuatro servos SG90 independientes (`UNO_SERVO` + `UNO_SERVO_<pin>`) sin colisión con `HC-SR04`. | `build/test-results/master_visual_qa/03_arduino_l298n_4servos.png`, `tec_curriculum_tests`, `arduino_real_hex_tests`. |
| 5. Diseño Lógico, [examen P2](../src/curriculum/tec_curriculum_catalog.cpp#L491), `CONTADOR GRAY.pdsprj`. | **CONFIRMED (montaje 3D):** circuito cableado en protoboard con compuerta DIP y 3 LEDs codificados `Q0–Q2` + reloj/reset en `LabBridge.cpp`. | `build/test-results/master_visual_qa/04_digital_gray_counter.png`, `tec_curriculum_tests`, `digital_verilog_riscv_tests`. |

### Evidencia nativa de la ronda 2

- [Montaje UNO](../evidencias/fotorrealismo_20261213/montaje-uno-diode.jpg):
  capturas reales de `--diode`, 13/13 comprobaciones. Al cerrar el pulsador,
  la corriente calculada fue 8,896 mA; con el pulsador abierto resultó
  prácticamente nula. Además se verificó la presencia visual del PCB y la
  serigrafía; proyectar los pines por sí solo no acreditaba que la placa se viera.
- [Rótulos y protoboard, antes y después](../evidencias/fotorrealismo_20261213/nitidez-paneles-y-protoboard.jpg):
  recortes 1:1 a 1920×1080 sin aplicar un filtro de nitidez. El marcador de
  tiempo del GDS superó la prueba dirigida de giro por MCP en el binario final
  (57 píxeles aclarados y 68 oscurecidos; mínimo 15). Eso no sustituye la
  prueba de interacción nativa completa por ratón.
- [Medición de borde en la protoboard](../evidencias/fotorrealismo_20261213/nitidez-bordes-protoboard.json):
  en una franja fija, el ancho mediano de transición 10–90 % bajó de
  2,82 a 2,46 píxeles en Ligera y de 1,96 a 1,70 en Alta. La métrica local
  no indica cuánto detalle conserva toda la escena.
- La compilación conjunta anterior al último ajuste de serigrafía pasó
  32/32 comprobaciones de piezas y las 8 comprobaciones de encaje por modo:
  1.764 bocas alineadas en Alta, ninguna malla de embudos en Ligera, y
  ocho extremos Dupont insertados en sus puntos. Los ajustes posteriores
  de panel se compilaron con el objetivo `lab_3d`.

```powershell
py -3.14 -B tests/test_lab3d_visual_regression.py --diode --size 1920x1080 --label despues
.\build\lab_3d.exe --fit-test build/test-results/ui-fit --quality high --size 1280x720
```

## Intervalos lentos en Mesa: trazas históricas

El ensayo de 90 cuadros descarta 12 iniciales y mueve la perilla CH1 de la
GPE cada 20. El reloj se reinicia antes de la orden. Por eso los intervalos
que la incluyen son los cuadros **9, 29, 49, 69 y 89** de cada pasada
(`frame_times_ms[8::20]` desde cero). Se mide el tiempo entre avisos de
`frameSwapped`, no el tiempo exclusivo de la GPU.

| Equipo y pasadas | Mediana con orden / sin orden | Intervalos >50 ms con orden / sin orden |
|---|---:|---:|
| 5700G integrada, 7 | 51,10 / 16,75 ms | 18/35 y 0/595 |
| Iris Xe, 4 | 78,98 / 20,98 ms | 20/20 y 2/340 |

En el 5700G coincidieron los cinco intervalos más lentos de cada pasada con
esas órdenes. En la Iris Xe hubo además dos picos fuera de fase (720p Alta,
cuadros 8 y 14). Se agrupan calidades y resoluciones de **binarios distintos**:
es una asociación, no una comparación de hardware ni una causa demostrada.
Fuentes: [resumen 5700G](../evidencias/fotorrealismo_20261213/rendimiento-integrada.json)
y sus trazas locales `build/test-results/fotorrealismo/graficas/calidad-*.json`;
[trazas Iris Xe](../evidencias/fotorrealismo_20261213/rendimiento-laptop-iris-xe.json).

**CONFIRMED (2026-12-14 — aislamiento `recompute_profile_ms` y optimización sin pérdida de `ScreenRenderer.cpp` / `LabScreenTextureData`):** se cronometraron por separado `advanceBench` (`solve_ms`), repintado y carga de pantallas (`screens_ms`) y reconstrucción de mallas (`meshes_ms`) durante 120 cuadros en `Mesa` con giros periódicos de `GPE_KNOB_CH1_V` sobre `AMD Radeon RX 9060 XT` (`window_pixels = 3840×2160`):
- **Causa aislada (antes):** `screens_ms` (`24,55 ms` Alta / `30,61 ms` Ligera) representaba el `62–68 %` del costo del recálculo (`solve_ms ≈ 13,3–13,6 ms`, `meshes_ms ≈ 1,1 ms`) debido al pintado en `Format_RGBA8888`, `927` elipses de retícula re-rasterizadas cada ciclo y copia de 4 pantallas sin omisión previa de Hantek.
- **Después de la optimización sin pérdida (`Format_ARGB32_Premultiplied`, caché de retícula/fondos, colapso exacto de tramos horizontales en `drawVpo`, hash previo a reserva GPU + swizzle BGRA→RGBA fusionado y omisión por huella de entrada en `refreshHantekScreen`):**
  - **Alta (`3840×1932`):** `avg_screens_ms` `24,55 → 10,60 ms` (`-56,8 %`), `avg_total_ms` `39,35 → 28,21 ms`, `p95_ms` `51,17 → 39,86 ms`, `max_ms` `69,43 → 57,64 ms`, `avg_fps` `39,31 → 44,54 FPS`.
  - **Ligera (`1280×644`):** `avg_screens_ms` `30,61 → 8,65 ms` (`-71,7 %`), `avg_total_ms` `45,00 → 22,56 ms`, `p95_ms` `52,03 → 33,98 ms`, `max_ms` `76,02 → 36,23 ms` (`0` picos `> 50 ms`), `avg_fps` `53,76 → 58,10 FPS`, VRAM `400,5 MB`.
- **PENDING:** repetir la medición con carga térmica sostenida y en batería sobre laptops físicas i3-U / i7-U / Ryzen 3-U (trazas actuales en `build/test-results/master_visual_qa/bench_1080p_{high,light}_profiled.json`).
### Cierre de interacción de la ronda 2

CTest dirigido con el binario visual final: **8/8**. La prueba de ventana
registró **126/126** comprobaciones: **114/114** objetivos despacharon
acciones Qt. El marcador SDIV giró de 0° a 30° y pasó el mismo umbral
sin modificarlo (66 píxeles aclarados y 88 oscurecidos; mínimo 15).
Esto no representa la ejecución completa de las 51 entradas de CTest.

## Pruebas nativas de la ronda 3

- Calibre: **Protoboard → Controles → Calibre**. Dos clics dan la distancia
  nominal entre centros, en mm; no mide tolerancia física ni diámetros.
  Esc sale, y los bornes elevados no se aceptan como centros de la placa.
  [Captura 25,40 mm](../evidencias/fotorrealismo_20261213/calibre-25-40-mm.png).
- **33/33** en Alta y **33/33** en Ligera. Incluye 24 casos nuevos de patas A/B
  en LED, DIP compatible y adaptador de montaje. No valida un tercer terminal
  ni las familias no DIP; el solver analógico no se cambió para este ajuste.
- **4/4** pruebas dirigidas: MCP sin ventana, MCP en vivo, contrato de
  benchmark e integración de fuente. MCP comprueba nombres descriptivos
  de los controles, edición por subtipo/potencia, validación y undo/redo.
- El benchmark ahora respeta la cámara. A 720p Ligera, en Radeon 5700G
  integrada: Protoboard sin giro de fuente, 59,6 FPS y p95 21,9 ms; Mesa
  con giro de fuente, 52,8 FPS y p95 64,5 ms. Son cargas diferentes, no un
  A/B. Una cámara inexistente devuelve código 2 y no guarda medición.
  [Trazas y resultados](../evidencias/fotorrealismo_20261213/validacion-calibre-ronda3.json).


### Auditoría del árbol compartido posterior

Inventario estático del binario `ced9d333…`: 62 activos de paquete (59 GLB),
49 familias catalogadas, 2 con malla GLB de referencia, 33 con cobertura
parcial y 14 sin representación específica identificada. Las 30 banderas
del catálogo no se modificaron. Se detectaron ocho rutas gráficas de proyecto
adicionales (`IGBT`, `JFET`, `REGULATOR`, `SCHOTTKY`, `SHUNT`, `TRIAC`,
`VARACTOR`, `XTAL`), separadas de las 27 clases ya verificadas en capturas.
La auditoría de código no acredita que esas ocho se vean bien o reproduzcan
por completo su dispositivo físico.

## Ocho encapsulados adicionales: límites de la representación

Los ocho tipos se cargan como componentes de proyecto, no mediante el enum
público de `place_component`. Una malla visible, un terminal localizado en su
orificio y un modelo eléctrico equivalente son tres verificaciones distintas.

| Tipo | Qué representa el ejecutable | Qué sigue siendo una aproximación |
|---|---|---|
| JFET | Cuerpo TO-92 y tres patas; el orden modelado D–S–G coincide con la referencia [2N5457 de onsemi](https://www.onsemi.com/download/data-sheet/pdf/2n5457-d.pdf#page=7). | Encapsulado compartido, sin rotulación específica; sólo canal N en esta rama. |
| IGBT | Cuerpo TO-220, aleta metálica y tres patas ordenadas **G–C–E** (`LabBridge.cpp` `tabCenterA`/`tabCenterB`), coincidiendo con la [referencia TO-220 de ST](https://www.st.com/resource/en/datasheet/stgp7h60df.pdf#page=1). | El taladro de la aleta es una marca oscura no perforada; sin validación comercial por número de parte. |
| REGULATOR | Cuerpo TO-220, rama eléctrica de regulador suavizada $C^1$ y patas ordenadas **IN–GND–OUT**, coincidiendo con la [referencia LM7805 de TI](https://www.ti.com/lit/ds/symlink/lm340.pdf#page=3). | Carcasa TO-220 compartida; sin validación térmica comercial específica por fabricante. |
| TRIAC | Cuerpo TO-220, rama eléctrica Q1/Q3 y patas ordenadas **T1–T2–G**, coincidiendo con el [BT136-600 de WeEn](https://www.ween-semi.com/datasheet/BT136-600%20Product%20Rev.02.pdf#page=2). | Encapsulado TO-220 compartido; sin validación de dv/dt comercial por referencia. |
| SCHOTTKY | Dos patas formadas, franja de cátodo y rama de diodo Schottky. | Cuerpo axial compartido, parecido a vidrio; no una réplica de la carcasa del 1N5819. |
| VARACTOR | Dos patas formadas y rama de capacitancia dependiente de tensión en transitorio. | Encapsulado axial compartido; no valida el aspecto de BB139 ni su comportamiento RF completo. |
| SHUNT | Cuerpo de puente resistivo y **sensado Kelvin de 4 hilos** en `src/lab_circuit.cpp` (verificado en `engine_tests`: `Vk=0,1000 V` vs `Vf=0,1100 V` eliminando caída de `10 mΩ`). | En la malla 3D genérica de protoboard sigue representándose como puente de dos terminales visibles. |
| XTAL | Cuerpo metálico tipo HC-49 y **resonador Butterworth-Van Dyke (BVD) completo** (`Lm`, `Cm`, `Rm`, `C0`) en MNA, AC y exportación SPICE (`src/lab_circuit.cpp`, verificado en `engine_tests`: pico `-4,87 dB` vs `-4,86 dB` teórico, `58,61 dB` selectividad). | Sin validación de deriva térmica/envejecimiento por referencia comercial de fabricante. |

Se mantuvieron intactas las reglas del solver. Las tres suites dirigidas
`engine_tests`, `master_catalog_multidomain_v4_tests` y
`advanced_multidomain_solvers_tests` pasaron, pero no certifican equivalencia
eléctrica de los ocho encapsulados dibujados.


### Comprobación del ejecutable

En la compilación `ced9d333a6142a935ffa20ed8949298db9ff2fa9eddacc9c684fc303e7ebcfca`,
`--extended-components` pasó **18/18** comprobaciones: carga y cámara, ocho
cuerpos visibles y ocho grupos de patas en 20 orificios distintos. Se muestrean
por separado el cuerpo y el metal sobre el orificio; ni la detección de
píxeles ni el montaje aislado verifican continuidad hasta el cuerpo, precisión
del encapsulado o convergencia de un circuito energizado.

[Montaje con etiquetas](../evidencias/fotorrealismo_20261213/ocho-componentes-3d.jpg) ·
[Informe y huellas de capturas](../evidencias/fotorrealismo_20261213/ocho-componentes/visual.json) ·
[Vista oblicua nativa](../evidencias/fotorrealismo_20261213/ocho-componentes/trial-01-extended-oblique.png).

```powershell
py -3.14 -B tests/test_lab3d_visual_regression.py --extended-components --size 1920x1080 --label despues
```

### Contraste visual en Iris Xe (segunda medición)

Capturas comparables de la laptop: versión anterior `a59b2a8d…` frente a
`ced9d333…`, misma cámara y resolución física. A 720p, en Ligera, los rótulos
principales se leen mejor y los contactos dejan de parecer cruces, pero la
carátula más cálida y los marcos oscuros del GDS cargan el aspecto. Alta
suaviza algo los bordes, sin cambiar ese problema de estilo.

Una pasada de 120 cuadros por combinación, D3D11 Intel Iris Xe:

| Vista | Ventana | Ligera FPS / p95 | Alta FPS / p95 |
|---|---|---:|---:|
| GDS | 1280×720 | 42,2 / 34,0 ms | — |
| Protoboard | 1280×720 | 33,2 / 37,1 ms | — |
| GDS | 1920×1080 | 37,0 / 37,5 ms | 20,7 / 61,5 ms |
| Protoboard | 1920×1080 | 36,9 / 37,6 ms | 20,8 / 60,0 ms |
| Mesa + ajuste GPE | 1920×1080 | 37,1 / 58,8 ms | 25,7 / 100,1 ms |

Las dos vistas de detalle se miden sin ajustar la fuente; no se comparan con
Mesa como si fueran la misma carga. La resolución menor no garantizó mayor
rendimiento en una pasada. No se controló plan de energía ni carga de fondo.
[Metadatos, métricas y huellas](../evidencias/fotorrealismo_20261213/legibilidad-iris-xe.json).


Se corrigió después el acabado del GDS sin tocar las letras: carátulas UV
frías en vez de beige y fondos de teclas menos oscuros. Se volvió a capturar
en la Iris Xe a 720p y 1080p Ligera usando el mismo ejecutable `ced9d333…`
y únicamente el recurso de escena `b428d006fcac84d5910501a0002ef5ccafa95d39382abbd1bcf44dc0eaadd485`.
Es una comprobación de aspecto; no se repitió la medición de FPS para esa corrección.

## Banco de taller: corte didáctico del fusible GDM-8341

La ronda 3 anterior puso a prueba el calibre. Esta ronda añade una segunda interacción de taller: pinzas ESD en el fusible de mA virtual del GDM. La vista usa un segundo `View3D` que existe sólo con el diálogo abierto. En Ligera se limita el tamaño de la textura; la prueba confirma que al cancelar se descarga la escena. Se comprobó la legibilidad a 1280×720 en el escritorio, no se repitió una medición de FPS en la laptop.
[Captura nativa](../evidencias/expansion_tec/plan_v4_20261213/pinza-esd/final-ligera/18c_tweezers.png) · [encaje](../evidencias/expansion_tec/plan_v4_20261213/pinza-esd/final-ligera/18d_seated.png).

## Ronda V4: referencia fotográfica, materiales y herramientas

[Cotejo de los 117 criterios](../evidencias/expansion_tec/plan_v4_20261213/fotorrealismo-v4/auditoria-visual-117.md) · [Datos de mallas, texturas y encaje](../evidencias/expansion_tec/plan_v4_20261213/fotorrealismo-v4/auditoria-visual-activos.json). El apéndice distingue los nueve montajes por comprobar, el tamaño de ventana frente al de la escena y el cupón de taller frente al banco. El control de contacto de ambas puntas se llama `wk_probe_seating` y comprueba los vértices renderizables de las agujas frente al centro de la cara superior de A y B. No verifica sondas de otros instrumentos.

La prueba funcional del V4 y las fotos de referencia prueban cosas distintas. La matriz visual distingue fotografías identificadas, modelos aproximados de familia y elementos genéricos. Las capturas son renders nativos, no fotografías de productos ni certificación de todas las variantes.

El calibre genérico conserva el cálculo de entrecentros y las dos caras de medición. Para acero satinado, carro oscuro, botones y rueda se consultó el [dibujo y fotografías de calibre de 200 mm de Mitutoyo](https://www.mitutoyo.com/webfoo/wp-content/uploads/E12047.pdf#page=4). No es una réplica dimensional o comercial de Mitutoyo. En la vista Mesa, se usa filtrado por reducción para pantallas alejadas; las tomas frontales mantienen la nitidez de las texturas nativas.

Referencias de frontal: [GW Instek GDS-1000B, panel 1202B](https://www.gwinstek.com/en-US/products/downloadSeriesDownNew/1679/133#page=10), [Hantek HDG3000B](https://www.hantek.com/uploadpic/hantek/files/20240820/HDG3000B%20Quick%20Guide.pdf#page=11) y [Arduino Uno R3](https://docs.arduino.cc/hardware/uno-rev3/). No se confirma el sufijo de la unidad física Hantek sin su etiqueta trasera.

[Antes a 1080p, Ligera](../evidencias/expansion_tec/plan_v4_20261213/fotorrealismo-v4/base/referencia-base.json). La evidencia de cierre usa capturas del binario que incorpora los cambios.
