# Expansión integral del catálogo maestro TEC

Fuente: adjunto del 13 de diciembre de 2026 (884 líneas, 27 secciones) y su conversación de contexto. El alcance del adjunto es acumulativo; las auditorías de interoperabilidad anteriores no se reemplazan. [Plan 809 publicado por el TEC](https://www.tec.ac.cr/licenciatura-ingenieria-electronica-0). Este catálogo es una especificación del proyecto, no un inventario institucional de equipo.

## Uso desde el mismo árbol construido

```powershell
py -B tools/tec_v3/lab_exchange.py plan
py -B tools/tec_v3/lab_exchange.py plan --section 11 --details
py -B tools/tec_v3/lab_exchange.py plan --section 5 --query "74LS" --details
py -B tools/tec_v3/lab_exchange.py plan --course EL2110
py -B tools/tec_v3/lab_exchange.py plan --require-complete
build\lab_cli.exe --v4-catalog-summary
build\lab_cli.exe --v4-plan809
build\lab_cli.exe --v4-expand-ic CMOS_INV
```

`ok=true` en el inventario significa que se pudo leer y clasificar, no que ya exista un modelo funcional para cada referencia. La opción `--require-complete` devuelve 1 mientras falten pruebas de paridad y condiciones narrativas pendientes. Un resultado por nombre de parte no se apropia de la evidencia de una familia genérica. La distinción entre estados es deliberada:

- `specified`: especificación preservada; no hay paridad operativa demostrada.
- `generic_verified`: prueba genérica explícita en una parte de la familia.
- `partial`: fila de varias anotaciones de distinto nivel o demostración incompleta.
- `reference_verified`: exige las referencias exactas y evidencia reproducible de las trece capas, no solo extraer parámetros o mostrar una malla. Las familias no heredan este estado de una referencia aislada.

Se conserva el texto de cada fila y de 53 indicaciones complementarias en `data/catalog/expansion_scope.json`. Sus 15 notas de contexto, 37 alcances parciales y 1 solo especificado se clasifican en `expansion_prose.json`. El informe de un curso distingue coincidencia directa, alias explícito, asociación de material y falta de vínculo, sin confundir una asociación académica con simulación validada.

## Corte reproducible del catálogo v4

Desde `D:\Proyectos\Emulador Electrónica`, `python -B tools/validate_catalog_v4.py --spec-transition carrier-7-20261213 --json --cli build/lab_cli.exe --footprints` contrasta los esquemas y las cuatro huellas históricas, la transición exacta de siete declaraciones visuales, cada fila del plan de cursos, los ejemplos instalados de KiCad y el resultado del ejecutable. Use `--ui-report` tres veces para aportar una corrida de taller, una de fusible y una de calibre. No se inicia la GUI al leer informes. Se exige que estén completos, sin errores ni comprobaciones duplicadas. Una captura asociada no prueba realismo fotográfico.

El modo literal `--spec` no acepta ese cambio y debe reportar discrepancia en la línea 13. La opción de transición no edita el documento ni otorga crédito a una imagen o una variante comercial sin ensayos independientes. Véase [Verificación por dominios](TEC-Catalogo-Verificacion-Dominios.md).

La tabla del adjunto y la base de fichas comerciales no son la misma población:

| Unidad | Total | Qué se obtuvo |
| --- | ---: | --- |
| Filas de referencia | 463 | 430 filas tabuladas más 33 requisitos rotulados. |
| Enunciados adicionales | 53 | 15 de contexto, 37 parciales y 1 aún sin caso. Se cuentan aparte. |
| Anotaciones | 503 | 468 vinculadas a filas y 35 a enunciados. Una sola puede abarcar varias líneas. |
| Menciones en listas | 1 632 | Incluyen variantes, parámetros y requisitos; no son 1 632 dispositivos distintos. |
| Fichas nativas | 49 | Publicación: 600/637; transición: 607/637. De las 49, 37 declaran las 13 capas y 12 reúnen las 30 negativas. Ninguna acredita equivalencia comercial completa. |

El corte fuente de la especificación contabilizaba **227** filas genéricas, **4** parciales y **232** solo especificadas. Con los casos SI de semiconductores en volumen, aislantes, soldaduras, encapsulados, polímeros de impresión 3D y materiales mecánicos, el corte de materiales registra **233 / 4 / 226**. Se identifica el alcance de cada caso en `sampleScope`. En particular, conducción de calor en silicio no verifica una unión p-n, ni calor sensible valida una estación de soldadura. Las 16 acciones del taller se enlazan por `workbenchToolIds` a 15 rótulos sin convertir automáticamente sus variantes en funciones probadas.

`plan --section 5 --query 74LS --details` recupera el enunciado 173 aun cuando no existe una fila tabulada con ese nombre. `plan --section 18 --query SAC305 --details` identifica el caso térmico de la aleación, y `Sn60Pb40` dispone de un caso de transición de fase. En búsquedas, `family_status` es la clasificación de la familia y `status` la de la coincidencia; una consulta no mezcla palabras de referencias distintas. `--require-complete` permanece negativo. Para declarar `reference_verified` ya no basta citar el mismo archivo de prueba 13 veces: la capa debe enlazar observaciones de la referencia concreta, con fuente, prueba, métrica, unidad, valor esperado, medición y tolerancia. La revisión externa de esas fuentes sigue siendo necesaria.

### Dos casos térmicos reproducibles

Cada ejemplo se entrega como archivo JSON para `python -B tools/tec_v3/lab_exchange.py model materials RUTA_DEL_JSON`.

1. **Capas en serie.** [Entrada de la pila](../evidencias/expansion_tec/plan_v4_persistente/catalogo/pila-termica.json) · [Salida](../evidencias/expansion_tec/plan_v4_persistente/catalogo/pila-termica-resultado.json). Silicio de 0,5 mm, pasta de 0,05 mm y aluminio 6061 de 2 mm, sección común de 100 mm², potencia de 2 W y sumidero a 25 °C. El resultado de **25,519883 °C** en la cara de la fuente incluye cuatro contactos (0,01 / 0,02 / 0,03 / 0,01 K/W). El orden de las capas es fuente → sumidero. Para N capas se requieren N+1 resistencias de contacto, incluidas ambas fronteras. Se resuelve cada caída mediante ΔT = P·R y cada capa mediante R = L/(k·A). Sin convección, dispersión lateral ni transitorio; no es una temperatura de unión de fabricante.
2. **Calor sensible.** [Entrada SAC305](../evidencias/expansion_tec/plan_v4_persistente/catalogo/calor-sensible.json) · [Salida](../evidencias/expansion_tec/plan_v4_persistente/catalogo/calor-sensible-resultado.json). Para 2 g y 20 → 25 °C, Q = m·cₚ·ΔT = **2,32 J**. La señal se invierte al enfriar. La operación rechaza estados que alcancen el umbral nominal: no infiere calor latente, fusión, tiempo de proceso ni mojado.

De las **47 fichas**, 43 pasan al menos un ensayo matemático acotado y 4 solo permiten contrastar datos en este corte (flux, IPA, adhesivos agrupados y electrolito). Ninguna se presenta como referencia de fabricante contrastada independientemente. Las comprobaciones se solapan: 41 barras, 10 resistencias, 13 placas paralelas, 4 núcleos, 11 capas térmicas y 7 balances de calor sensible. La clave `materialChecks.evidenceByMaterial` distingue los casos y su procedencia.

## Capas sin demostrar por ficha · 14 de diciembre de 2026

Fuente: `entries[].layers` en el [maestro v4](../data/catalog/master_catalog_v4.json). Se conserva cada identificador y su lista de valores falsos. La última columna propone la **primera** evidencia que falta, no un ensayo ya superado ni un sustituto de las demás capas.

| Identificador | Capas pendientes | Primer contraste necesario |
| --- | --- | --- |
| `ic_pll_dds_mux_ad633` | thermalMech | Vincular una variante y encapsulado a su curva de disipación y a una medición térmica. |
| `cpu_riscv_rv32im` | thermalMech, parasitics, faults | Identificar una implementación física de la ISA antes de asignarle consumo, carga de pines y averías. |
| `mcu_stm32_esp32_rp2040_pic_fpga` | thermalMech, parasitics, faults | Separar placa y chip, medir carga de entrada y probar una salida sobrecargada en el modelo. |
| `mem_eeprom_sram_flash_dram` | thermalMech, parasitics, faults | Escoger tecnología y número de parte; caracterizar transiciones del bus y retención. |
| `inst_advanced_vna_spec_logic_fluke` | footprint, thermalMech, parasitics, faults | Definir una interfaz física de un equipo y comparar impedancia y planos de referencia de sus puertos. |
| `disp_lcd_oled_tft_7seg_ws2812` | parasitics | Medir la carga de datos y alimentación de un módulo concreto. |
| `rf_telecom_em_2d` | thermalMech | Asociar una estructura física y material a pérdidas y temperatura. |
| `ctrl_robotics_plc_trms` | footprint, thermalMech, parasitics | Contrastar conectores y parámetros del actuador con el montaje físico de una variante. |
| `vlsi_cmos_pdk_stdcell` | footprint, thermalMech | Cotejar la celda con las reglas geométricas y las esquinas térmicas del proceso elegido. |
| `bio_ecg_ppg_educational` | thermalMech | Documentar soporte y acoplamiento del transductor en un banco didáctico. |
| `cad_enclosure_f3d_stl` | electrical, parasitics, faults | Identificar el material y verificar continuidad, aislamiento y acoplamiento en un caso constructivo. |
| `phys_general_ii_iii_bench` | package, footprint, thermalMech, parasitics, faults | Delimitar cada aparato, fijaciones y conexiones antes de asignar parámetros y fallos. |

Balance: **30** negativas (10 térmico-mecánicas, 8 de parásitos, 6 de avería, 4 de huella, 1 eléctrica, 1 de encapsulado). Que las 37 fichas restantes declaren las 13 capas no verifica una sola referencia comercial. Los perfiles de la [BOM](BOM-Recursos-Drive-TEC.md) no modifican estas banderas ni el SHA de la transición.

## Casos reproducibles de lógica y soldadura

- **74HCT.** [Texas Instruments SN74HCT00, SCLS062F](https://www.ti.com/lit/ds/symlink/sn74hct00.pdf), pp. 1, 4–5. Con `build/lab_cli.exe --v4-subsystem bom_parametric:logic_family_profile --v4-p1 5 --v4-p2 4.5 --out -` se selecciona el perfil 5, no una tensión de 5 V. La ficha especifica VOH ≥ 3,84 V a VCC = 4,5 V e IOH = −4 mA, y VOL ≤ 0,33 V a VCC = 5,5 V e IOL = +4 mA. Los márgenes de 1,84 V y 0,47 V combinan límites de dos condiciones distintas; no acreditan ambos límites a 4,5 V. Para la NAND, `build/lab_cli.exe --v4-subsystem bom_parametric:sn74hct00_nand --v4-p1 2.1 --v4-p2 1.4 --v4-p3 5 --out -` devuelve `logicKnown=0` sin `logicY`: 1,4 V está entre 0,8 y 2 V. El retardo a 25 °C y 50 pF se interpola entre los extremos de la tabla; no es una medición del chip ni se extiende a 74ACT. [Pruebas C++](../tests/multiarch_bom_v4_tests.cpp).
- **Soldadura.** [Tabla de aleaciones de Kester](https://www.kester.com/knowledge-base/alloy-temperature-chart): Sn60Pb40, 183–190 °C; Sn63Pb37, 183 °C; SAC305, 217–220 °C. Entrada JSON para `python -B tools/tec_v3/lab_exchange.py model materials <archivo.json>`: `{"model":"solder_phase","reference":"Sn60Pb40","profile":[[0,180],[20,200],[40,180]]}`. En los dos tramos lineales hay **6 s en sólido, 14 s en mezcla y 20 s en líquido**. Se calculan cruces de temperatura, no fracción líquida, calor latente, mojado ni resistencia de la junta. El modelo de fases no infiere una composición para SnBi. [Pruebas térmicas](../tests/tec_v3/test_material_properties.py).

Son dos coincidencias acotadas, no dos filas nuevas. El detalle de `plan --section 5 --query 74HCT --details` corresponde a un enunciado, no a una fila de tabla. La cobertura por fila sigue siendo 459/463; paridad comercial completa: 0/463.

## Casos ejecutables añadidos

El comando `model` lee un objeto JSON local; sirve para experimentos educativos controlados, no para identificación de equipos físicos ni despacho a servicios externos. Use archivos nuevos en `build/test-results/interoperabilidad` para los ensayos.

| Dominio | Entrada de ejemplo | Qué ejecuta |
| --- | --- | --- |
| Electrónica | `{"model":"resistor","ohm":1000,"voltage_v":20,"rating_w":0.25,"theta_k_w":180}` | Corriente, potencia, temperatura estacionaria y sobrecarga; también hay capacitor, diodo, rectificador, batería, interruptor térmico e inducción EMI. |
| Banco | `{"mode":"tdr","round_trip_s":1e-7,"velocity_factor":0.66,"z0_ohm":50,"reflection":0.5}` | Tiempo de ida y vuelta, 9,893 m y discontinuidad ideal; se agregaron LCR/ESR e impedancia equivalente de redes de continuidad con contactos. |
| Sistemas | `{"model":"calorimeter"}` | Calentador, pérdidas, masa y lectura ADC; también dos tanques y campo axial de solenoide finito. |
| Materiales | `{"materialId":"mat_copper","lengthM":0.1,"areaM2":0.000001,"tempC":25}` | Propiedades con procedencia, resistencia, masa y expansión de barra uniforme. No inventa propiedades que no se registraron. |

```powershell
py -B tools/tec_v3/lab_exchange.py model electronics build/test-results/interoperabilidad/peticion-resistencia.json
```

## Qué quedó conectado en producto

- El contador digital propaga incertidumbre por bit en lugar de congelar toda la salida. Las matrices de prueba cubren estados lógicos, lógica combinacional, memoria de estado, desplazamiento, contador, FSM y pulsos breves.
- La exportación SPICE universal serializa NMOS/PMOS con terminales D/G/S/B, bulk unido a la fuente y parámetros del modelo Level 1, y la importación los reconoce. Rechaza explícitamente un bulk independiente, modelo de otro nivel y dimensiones incompletas. No se presenta como importador de MOSFET de fabricante con modelo avanzado.
- El catálogo nativo carga el Plan 809, y su validación comprueba códigos y vínculos curso–laboratorio recíprocos. Física II y III quedan asociados a FI1102 y FI2103; ELECTIVAS es un agrupador. El motor educativo sigue separado de una acreditación clínica o física.
- El empaquetador existente incorpora los datos locales del catálogo. Los comandos `plan` y `model` documentados aquí son de la herramienta del repo y no se prometen como comandos nativos del ejecutable portable.

- KiCad permite [selección explícita de dos huellas por instancia](TEC-KiCad-Huellas-Por-Instancia.md) sin cambiar la conectividad. El piloto no asigna huellas automáticamente, no genera una PCB y no certifica fabricación.

## Inventario preliminar de menciones en el corpus TEC

Antes de proponer una ficha en el catálogo se pueden buscar **candidatos**, no piezas verificadas. Esta herramienta de uso manual no modifica el catálogo, no importa circuitos ni calcula cantidades de compra.

**Prueba sin el corpus real.** Desde la raíz de este árbol de trabajo, con Python 3.11, PyMuPDF (`fitz`) y `python-docx` (`docx`):

```powershell
python -B evidencias/expansion_tec/plan_v4_persistente/catalogo/validar_bom_aislado.py
```

El ensayo local usa el léxico real y ambos subcomandos con rutas de entrada, caché y salida redirigidas a un directorio nuevo. Comprueba TXT, Markdown, PDF, DOCX y nombres internos de ZIP, la exclusión de parciales y de la copia duplicada y la distinción entre libro y material. La prueba está ligada a las huellas de la versión revisada. Evidencia: `evidencias/expansion_tec/plan_v4_persistente/catalogo/bom-fixture-__5qg2o5/evidencia.json`.

**Uso con recursos autorizados, solo en un entorno de análisis separado.** Se requiere `tools/bom_tec/lexico_componentes.json` y una copia local de `Recursos Drive TEC/Tec San Carlos (copia parcial)`. También se leen los archivos sueltos de `Recursos Drive TEC`. No mezcle generaciones: la caché fija `D:\Temp\opencode\tec_bom_texto` se identifica por ruta relativa, no por contenido. Si las fuentes cambiaron, use un entorno con caché independiente y vacía. Verifique espacio y permisos de escritura. Para listar 7z/ISO se requiere 7-Zip. Los PDF escaneados no reciben OCR. No publique textos, nombres ni rutas del corpus.

El primer comando **sobrescribe** `evidencias/bom_tec/coincidencias_archivo.jsonl`, incluso si se usa `--limite`. Conserve los resultados previos y no ejecute dos mineros a la vez. Revise los errores y concilie el número de archivos esperados con las líneas del JSONL antes del segundo comando; un proceso que termina sin error puede haber omitido entradas.

```powershell
python -B tools/bom_tec/extraer_bom.py minar --trabajadores 1
python -B tools/bom_tec/extraer_bom.py agregar
```

La agregación actualiza en la misma carpeta `terminos_resumen.csv`, `terminos_por_area.csv`, `numeros_parte.csv`, `archivos_resumen.csv`, `sin_texto.txt` y `resumen.json`. Revise los registros individualmente. Por ejemplo, el ensayo con un solo `LM3914.md` y una sola aparición de LM3914 en el texto arrojó **2 archivos y 4 menciones** para esa parte: coinciden dos patrones y se suman nombre y contenido. Deduzca archivos distintos por ruta y referencia en el JSONL; para obtener apariciones reales contraste el original y elimine coincidencias superpuestas. No confunda una mención, un nombre de archivo o una cadena binaria con la presencia física o el consumo de una pieza. Valide modelo, encapsulado, cantidad, fuente y conexión antes de proponer una ficha.

## Brechas que siguen abiertas

- **Corte actualizado 2026-12-14 (`data/catalog/expansion/*.json`):** con la integración C++23 de núcleos multiarquitectura (`src/mcu/multi_arch_cpus.*`), VHDL/FPGA/Nexys 4 DDR e ICs BOM (`src/digital/vhdl_fpga.*`), instrumentos y sensores concretos del BOM (`src/physics/multidomain_advanced.cpp`), y modelos cuantitativos de materiales avanzados, entorno de sensores, taller y paramétricos (`src/physics/multidomain_expansion.cpp`), la cobertura ejecutable genérica alcanza **`459 generic_verified`, `0 partial`, `4 specified` y `0 reference_verified`** (verificado con `validate_catalog_v4.py --spec-transition carrier-7-20261213 --cli build/lab_cli.exe --footprints`, `test_catalog_expansion.py` y `multiarch_bom_v4_tests` (212 comprobaciones correctas en el ejecutable del 14 de diciembre)). Las `4` filas restantes `specified` corresponden a requisitos de paridad comercial 13/13 en Sección 27 (`Requisito 5`, `Requisito 9`, `Requisito 14`, `Requisito 15`); `74HCT` y `Sn60Pb40` tienen ahora ejemplos acotados, y `lab_exchange.py plan --require-complete` continúa devolviendo código `1` (`complete_reference_parity: false`).
- Modelado físico por referencia exacta de fabricante en las 13 capas (`0/463 reference_verified`), fabricación/reparación de circuitos arbitrarios fuera del taller aislado, síntesis y bitstreams propietarios de FPGA, mallado CAD adaptativo sobre superficies NURBS y resolución electromagnética general más allá de los casos acotados FDTD/SOR/FEM, fotorrealismo y medidas físicas de panel de todos los equipos, y equivalencia de importadores multifichero.
- Mantener casos de interoperabilidad como evidencia diferenciada: descompresión, extracción, importación, conexiones, parámetros, simulación y paridad. Los tres ejemplos SLX pendientes de Control ya usan las matrices de su propio archivo y se cotejaron con SciPy. Véase [recuperación del workspace original](TEC-Simulink-Workspace-Original.md). Esto no certifica formatos o modelos de terceros.
- Cada avance siguiente debe completar un caso observable desde el usuario, con referencia y prueba de regresión. No se cierra el plan total mientras la compuerta estricta siga fallando.

Evidencia histórica de interoperabilidad: `build/test-results/interoperabilidad/catalogo-expansion-*`. Detalle curricular: [verificación de dominios](TEC-Catalogo-Verificacion-Dominios.md).

