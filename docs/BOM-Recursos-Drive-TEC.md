# BOM del laboratorio de electrónica a partir del corpus `Recursos Drive TEC`

_Fecha: 2026-12-13 · Árbol: `D:\Proyectos\Emulador Electrónica` · Corpus: `Recursos Drive TEC\Tec San Carlos (copia parcial)` + archivos sueltos (1 772 archivos minados)._

Este documento responde a una pregunta concreta: **qué componentes electrónicos, equipos, herramientas, piezas y complementos se mencionan realmente en el material del TEC**, para ir armando la lista de materiales (BOM) del emulador de laboratorio: qué hay que conseguir, qué hay que construir en 3D y qué funcionamiento hay que replicar.

No es un inventario institucional del laboratorio EL-2110 ni una lista de compras cerrada: es la evidencia documental del corpus, clasificada y contada.

---

## Revisión trazable de la BOM · 14 de diciembre de 2026

Para saber qué se puede montar, distinguir **mención en texto**, **renglón de lista docente**, **ejemplo de fabricante**, **ajuste geométrico** y **pieza verificada en banco**. Los recuentos de minería que siguen son históricos. El cotejo reproducible de [la BOM estructurada](../data/catalog/tec_bom.json) y del inventario se hace en la raíz del proyecto:

```powershell
python -B tools/tec_v3/lab_exchange.py bom --details --inventory evidencias/bom_tec --verify-sources
python -B tools/tec_v3/lab_exchange.py bom --part 74LS384N --details --inventory evidencias/bom_tec
python -B tools/tec_v3/lab_exchange.py bom --practice 8 --details --verify-sources
```

Se cotejaron **12/12 SHA-256** (10 guías y 2 listas). Hay **103 renglones**: 81 de EL2110, 22 de EL3307. En 33 no se especifica la cantidad. Se reconocen 97 vínculos por renglón a familias y 100 a elementos del plan. Tres renglones siguen sin un vínculo inequívoco: «Aislador de tierras» en EL2110 P8, y «Kit de componentes» y «Medidor general» en EL3307. No se completaron nombres, fabricantes ni cantidades por conjetura. El [desglose por práctica](TEC-Catalogo-Verificacion-Dominios.md) enumera los montajes que aún deben demostrarse.

### Nueve identificadores literales de las listas

| Referencia | Alcance comprobable | Falta |
| --- | --- | --- |
| 1N4001G (P9), 1N4004 (P10) | [onsemi 1N4001/D, rev. 18](https://www.onsemi.com/pdf/datasheet/1n4001-d.pdf), pp. 2, 5 y 6: 50 y 400 V de tensión inversa repetitiva máxima respectivamente. DO-41, Case 59-10, estilo 1: banda y pin 1 = cátodo, pin 2 = ánodo. | Confirmar proveedor del lote, medidas y curvas en banco. La hoja coincide con los identificadores, no identifica las piezas físicas. |
| 74LS04N, 74LS08N, 74LS32N | Ejemplos TI: [SN74LS04](https://www.ti.com/lit/ds/symlink/sn74ls04.pdf), [SN74LS08](https://www.ti.com/lit/ds/symlink/sn74ls08.pdf) y [SN74LS32](https://www.ti.com/lit/ds/symlink/sn74ls32.pdf). Distribución de terminales en vista superior de p. 1 y opción PDIP. | El prefijo no aparece en la lista; comprobar fabricante y variante antes de usar valores de una hoja como identidad definitiva. |
| 74LS384N | La lista lo denomina biestable D, pero el modelo local corresponde a un multiplicador. | Resolver el conflicto con el inventario físico. [SN74LS374N](https://www.ti.com/product/SN74LS374/part-details/SN74LS374N) es un ejemplo distinto, **no** una sustitución automática. |
| 74LS86N, SZ02, SZ08 | Identificadores conservados literalmente. | Conseguir hoja y variante exactas. No confundir 86 con 86A ni trasladar las especificaciones de un multímetro al otro. |

En el informe, `referenceReview` cuenta **2** coincidencias literales de hoja, **3** ejemplos de fabricante, **1** conflicto y **3** pendientes. Con `--details`, `referenceProfiles` muestra la fuente por identificador y las 13 capas comerciales aún sin acreditar; `pendingFamilyLayers` es una lista diferente, perteneciente a la familia genérica. `practiceReview` no concede crédito de montaje por el hecho de existir una lista.

### Nota de lectura · dos hojas históricas de Texas Instruments

Los dos textos de fabricante se localizaron en reproducciones de los libros originales. Prueban la función de esas **variantes TI**, no el fabricante ni el marcado de los componentes que recibió el curso. No se han modificado los estados del inventario ni se acredita una huella nueva.

- [The TTL Data Book, 2.ª ed., boletín DL-S 7611825](https://bitsavers.trailing-edge.com/components/ti/_dataBooks/1976_TI_The_TTL_Data_Book_2ed/07.pdf), revisión de octubre de 1976, pp. 7-65 y 7-68: **SN74LS86**, opción N, cuatro XOR de dos entradas, vista de catorce terminales. No es necesario suponer que la lista quiere decir 86A. Falta cotejar la referencia física y su huella.
- [Suplemento TI, ficha D2419](https://bitsavers.trailing-edge.com/components/ti/_dataBooks/1981_TI_1981_Supplement_to_The_TTL_Data_Book_for_Design_Engineers_2ed.pdf), enero de 1981, p. 65: **SN74LS384**, opción N, multiplicador secuencial 8 × 1 en complemento a dos. La función coincide con el modelo local y contradice el rótulo de biestable D. No se ha identificado qué pieza pretendía pedir la cátedra.

### Comprobación geométrica, no paridad

El comando `python -B tools/tec_v3/lab_exchange.py model materials <archivo.json>` acepta, por ejemplo, `{"model":"bom_footprint","reference":"1N4001G","rotationDeg":90}`. Lee la huella de KiCad 10 instalada, registra su SHA-256 y aplica el mapa de pines del perfil, sin aceptar un pinout inyectado. Solo hay perfiles geométricos para los dos rectificadores y los tres ejemplos TI de la tabla.

- En la huella axial horizontal de 10,16 mm, taladro de 1,10 mm y diámetro máximo de terminal de 0,86 mm dejan **0,24 mm de holgura diametral nominal**. No es una certificación de montaje: faltan tolerancia de fabricación, metalización y doblado. La cota del terminal excluye los 1,27 mm próximos al cuerpo.
- En los ejemplos PDIP-14 se comprueban paso de 2,54 mm, separación entre hileras de 7,62 mm, GND en 7 y VCC en 14. El resultado no acredita un sólido 3D, su inserción en protoboard ni la equivalencia eléctrica.

### Cola de revisión de menciones

`inventory.partReview` cuenta cada documento una vez por SHA-256 o, si falta, por ruta normalizada. En el inventario histórico, 61 documentos con menciones carecen de huella. Las 609 cadenas candidatas no son 609 piezas: 540 quedan en bibliografía/solucionarios, 61 en texto docente sin ficha, 2 se cruzan con MS14 sin ficha y 6 tienen perfil de la BOM (1 coincidencia literal de hoja, 3 ejemplos, 1 conflicto, 1 pendiente). Que solo 6 de las 9 referencias explícitas aparezcan en la minería demuestra por qué ambas fuentes se conservan por separado.

La prioridad de revisión (17 alta, 50 media, 111 baja y 431 de ruido probable) se basa en título y variedad de fuentes, no en certeza de identidad. Conservar las 609 cadenas para auditoría: la función no las convierte en dispositivos. En `ms14_componentes.jsonl` hay 39 proyectos con 2 822 componentes registrados, 2 770 mapeados y 52 sin soporte. Es un inventario archivado, no una reejecución de los proyectos en sus aplicaciones originales.

## 1. Resumen ejecutivo

- Se minaron **1 772 archivos** del corpus (1 758 del árbol principal verificado + 14 archivos sueltos de la raíz, incluido `data.zip`).
- Se extrajo texto de PDF, DOCX, PPTX, TXT/MD, código, HDL, modelos Simulink/GeoGebra y listados de contenedores. Además, **93 PDF escaneados se procesaron con OCR** (697 páginas, 477 486 caracteres) de evaluaciones, prácticas, proyectos, apuntes y manuales; los 11 libros escaneados quedan fuera por alcance.
- El léxico de componentes tiene **180 entradas** en 16 categorías; **155 familias** aparecieron al menos una vez y **609 números de parte distintos** se detectaron.
- Las familias más mencionadas son: **resistencias (211 archivos)**, **capacitores (187)**, **compuertas 74xx (119)**, **interruptores (114)**, **transistores BJT (103)**, **inductores/bobinas (101)**, **cables (91)**, **contadores (84)**, **multiplexores (72)**.
- En instrumentos: **fuente de alimentación (49)**, **osciloscopio (26)**, **voltímetro (24)**, **generador de funciones (15)**, **multímetro (15)**, **vatímetro (9)**, **analizador de espectro (6)**, **analizador lógico (4)**.
- Hay **una lista de materiales explícita y numérica** en el corpus: `Componentes.docx` y `Lista componentes para proyectos.pdf` del curso de Diseño Lógico (ver §10).
- El corpus también aporta **39 circuitos Multisim, 9 modelos Simulink, 2 proyectos Proteus, 4 modelos GeoGebra, 4 sketches Arduino y 3 modelos 3D** (`.stl`/`.f3d`).
- **10 PDFs siguen sin texto extraíble** (todos libros) y **362 archivos** no son legibles como texto (imágenes, video, audio, instaladores). Esos quedan como cobertura pendiente, no como "sin componentes".

---

## 2. Fuentes y método

### 2.1 Fuentes

| Fuente | Qué es | Uso |
|---|---|---|
| `Recursos Drive TEC\Tec San Carlos (copia parcial)` | Copia local verificada del Drive TEC: **1 758 archivos, 6 573 MB** | Corpus principal minado |
| `Recursos Drive TEC\*.iso`, `*.exe`, `data.zip`, `*.docx`, `*.pdf` | Archivos sueltos de la raíz del corpus | Minados cuando son legibles; los instaladores solo se documentan |
| `_verificacion\inventario-drive.jsonl` | Inventario completo del Drive: **2 130 entradas (366 carpetas + 1 764 archivos)** | Referencia de rutas y tamaños |
| `_verificacion\Faltantes-Drive-TEC-actualizado.txt` | 1 758 de 1 764 verificados; **6 faltantes**, todos de `08 Software` | Trazabilidad de la copia |
| `_catalogo-claude\catalogo.sqlite` | Catálogo consultable del inventario (metadatos, no abre archivos) | Estadísticas por área y tipo |
| `_descarga-directa` | **1 750 archivos duplicados** del árbol principal (subconjunto exacto, sin archivos únicos) | No se minó de nuevo; confirmado duplicado por comparación de rutas |
| `data\catalog\master_catalog_v4.json` | **49 familias** ya modeladas por el proyecto | Cotejo de cobertura |

### 2.2 Método

1. **Extracción de texto** con `tools/bom_tec/extraer_bom.py`: PyMuPDF para PDF; python-docx para DOCX; XML de PPTX/SLX/GGB; lectura directa de TXT/MD/código; listados de ZIP/7Z/ISO; cadenas imprimibles de `.ms14`.
   - `python tools/bom_tec/ocr_bom.py` — invocación manual (PyMuPDF + RapidOCR) para PDFs escaneados sin texto extraíble, priorizando prácticas, proyectos, laboratorios y evaluaciones; genera una caché OCR separada en `D:\Temp\opencode\tec_bom_texto_ocr`. El minero la recoge, la marca con origen `ocr` y tolera los espacios que el OCR pierde entre palabras.
   - `python tools/bom_tec/extraer_ms14.py` — invocación manual sobre los 39 circuitos `.ms14` del corpus vía `build/lab_cli.exe --import-file` para generar `evidencias/bom_tec/ms14_componentes.jsonl`, `ms14_resumen.csv` y `ms14_resumen.json`.
   - `python tools/bom_tec/transcribir_asr.py` — invocación manual ASR acotada (PyAV + Whisper) sobre material audiovisual del corpus, guardando únicamente conteos agregados del léxico en `evidencias/bom_tec/`.
2. **Caché de texto** comprimida fuera del repositorio (`D:\Temp\opencode\tec_bom_texto`), para poder volver a contar sin re-extraer.
3. **Conteo por léxico** (`tools/bom_tec/lexico_componentes.json`): frases normalizadas (minúsculas, sin tildes) con límites de palabra. Cada término tiene id, nombre, categoría y especificidad.
4. **Detección de números de parte** con expresiones por familia: `74xx`, `40xx`, `LM/NE/TL/LF/UA/AD/...`, `2N/1N/BC/BD/TIP/IRF/...`, PIC, ATmega, ESP32, módulos (`HC-SR04`, `HX711`, `MAX30102`, `ADS1115`, …).
5. **Agregados** por término, por área del curso y por tipo de archivo; se distingue "material de curso" de "libros/solucionarios" y se asigna una confianza a cada número de parte (`alta` si está en un nombre de archivo o en 2+ materiales, `media`, `baja`, `ruido_probable`).

Además, las partes internas de los **39 circuitos Multisim** se extrajeron con el importador nativo del proyecto (`lab_cli.exe --import-file`, ver §10.3), con evidencia en `evidencias/bom_tec/ms14_componentes.jsonl`.

### 2.3 Evidencias reproducibles

En `evidencias/bom_tec/`:

| Archivo | Contenido |
|---|---|
| `coincidencias_archivo.jsonl` | Un registro por archivo: términos y números de parte encontrados, estado, caracteres |
| `terminos_resumen.csv` | 155 familias: archivos, menciones, en material de curso, en nombres de archivo |
| `terminos_por_area.csv` | Cobertura de cada familia por área (01 Circuitos … 09 Aportes) |
| `numeros_parte.csv` | Los 609 números de parte con archivos, menciones, confianza y rutas de ejemplo |
| `archivos_resumen.csv` | Un renglón por archivo procesado |
| `ocr_resultado.jsonl` | Un registro por PDF escaneado: páginas, páginas OCR, caracteres, estado |
| `ocr_resumen.json` | Totales del OCR (93 documentos, 697 páginas, 477 486 caracteres) |
| `ms14_componentes.jsonl` | Partes mapeadas y no soportadas de cada uno de los 39 circuitos Multisim |
| `ms14_resumen.csv` / `ms14_resumen.json` | Resumen por archivo y las 62 partes distintas con usos |
| `sin_texto.txt` | Archivos sin texto extraíble (10 libros escaneados y binarios sin cadenas útiles) |
| `resumen.json` | Totales de la corrida |

---

## 3. Composición del corpus

### 3.1 Por área (archivos del inventario)

| Área | Archivos | Tipo dominante |
|---|---:|---|
| 04 Señales y Comunicaciones | 700 | Documentos (671) |
| 03 Sistemas Digitales | 548 | Imágenes de apuntes (265) + documentos (155) |
| 02 Electrónica Analógica | 263 | Documentos (211) + presentaciones (23) |
| 06 Electivas | 110 | Documentos (52) + video (42) |
| 05 Control | 71 | Documentos (46) + modelos Simulink (23) |
| 01 Circuitos | 58 | Documentos |
| 08 Software | 13 | Instaladores y guías |
| 09 Aportes de la Comunidad | 1 | Proyecto comprimido |
| 07 Cursos de Servicio | 0 | Área vacía en el Drive |

Estructura interna recurrente de cada área: `01 Libros`, `02 Solucionarios`, y por curso `Exámenes`, `Material`, `Prácticas`, `Presentaciones`, `Proyectos`, `Simulaciones`, `Tareas`, `Tutorías` y `Apuntes`. Cada subcarpeta aporta un tipo distinto de evidencia: los libros y solucionarios dan los conceptos y números de parte genéricos; las prácticas, proyectos y simulaciones dan los circuitos concretos; los exámenes confirman qué se espera que el estudiante sepa usar.

### 3.2 Por tipo

`documento` 1 196 · `imagen` 286 · `video` 42 · `código` 49 · `circuito` 41 · `modelo_simulación` 36 · `texto` 32 · `presentación` 25 · `sin extensión` 25 · `ejecutable/instalador` 9 · `HDL` 7 · `contenedor` 6 · `modelo 3D` 3 · `audio` 2 · `datos` 2 · `hoja de cálculo` 1 · `Google Doc nativo` 1 · `respaldo` 1.

### 3.3 Formatos técnicos presentes

| Formato | Cantidad | Qué aporta |
|---|---:|---|
| `.ms14` (Multisim 14) | 39 | Circuitos analógicos y digitales: 555, filtros, multiplicador, registros, máquina de estados, ROM, datapath |
| `.slx` / `.asv` (Simulink) | 9 + 1 | Modelos de control (espacio de estados) |
| `.pdsprj` (Proteus) | 2 | `CONTADOR GRAY`, `Máquina de estados con mínimos flip-flops` |
| `.ggb` (GeoGebra) | 4 | Simulaciones de Señales y Sistemas y Electromagnetismo |
| `.ino` / `.pde` | 4 + 3 | Arduino/Processing (LCD I2C, servos, motor) |
| `.v` / `.asm` / `.c` / `.cpp` / `.m` | 5 / 16 / 19 / 6 / 23 | HDL, ensamblador RISC-V, C, scripts MATLAB |
| `.stl` / `.f3d` | 1 / 2 | Modelos 3D del proyecto de potencia (carcasa de laptop) |
| `.zip` / `.7z` | 4 / 1 | Entregables, librerías y proyecto biomédico |

### 3.4 Archivos sueltos de la raíz de `Recursos Drive TEC`, uno por uno

| Archivo | Tamaño | Qué es | Aporte a la BOM |
|---|---:|---|---|
| `.gitignore` | 3 B | Contiene `*` | Ninguno |
| `Copy of Copia de SW_DVD5_Office_Professional_Plus_2016_W32_Spanish_MLF_X20-41360.iso` | 820 MB | Imagen de instalación de Office 2016 | Ninguno (no es electrónica) |
| `Copy of SW_DVD5_Office_Professional_Plus_2016_W32_Spanish_MLF_X20-41360.iso` | 820 MB | Duplicado de la anterior | Ninguno |
| `Copy of data.zip` | 571 MB | `DXSDK_Jun.exe` + librerías Arduino para Proteus (`DATA/*.LIB`: Uno, Nano, Mini, Genuino, Bluetooth, Flame, Flex, Gas, GPS, LCD, PIR, RTC, Ultrasonic, Vibration, XBee) | **Alto**: módulos que los estudiantes simulan en Proteus |
| `Copy of Guia de Instalación.txt` | 1,2 KB | Guía de instalación de Multisim | Bajo (software) |
| `Copy of Guia_Instalacion_Multisim_macOS.pdf` | 292 KB | Guía de Multisim en macOS | Bajo (software) |
| `Copy of NI License Activator.exe` | 574 KB | Utilidad de licencias de NI | Ninguno a la BOM |
| `Copy of NI_Circuit_Design_Suite_14_0_1.exe` | 704 MB | Instalador de Multisim 14 / Ultiboard | **Medio**: herramienta de simulación usada por los cursos |
| `Copy of OFFICE 2016 SCRIPT.pdf` | 85 KB | Guía de Office 2016 en Fedora | Ninguno |
| `Copy of Office365_ES-Script-.pdf` | 52 KB | Guía de Office 365 en Ubuntu | Ninguno |
| `Copy of office2016-fedora.sh` | 13 KB | Script de instalación de Office en Fedora | Ninguno |
| `Copy of Proteus 8.13 SP0 Pro.exe` | 446 MB | Instalador de Proteus 8.13 | **Medio**: herramienta de simulación |
| `Copy of readme.txt` | 49 B | Texto genérico de instalación | Ninguno |
| `Copy of TUTORIAL.docx` | 6,6 KB | Solo contiene un enlace a YouTube | Ninguno |

Los instaladores de Multisim y Proteus se documentan como software; no se ejecutan ni se descomprimen.

### 3.5 `_catalogo-claude` (10 archivos)

| Archivo | Qué es |
|---|---|
| `catalogo.sqlite` | Base de datos generada con las 2 130 entradas del inventario, clasificadas por área, curso, tipo, estado y cola de validación |
| `catalogo_tec.py` | Programa que construye y consulta el catálogo a partir del inventario |
| `inventario.csv` | El inventario en CSV (una fila por entrada), con nombre original y normalizado |
| `cola_validacion.csv` | Archivos técnicos priorizados para revisión (136: 41 circuitos, 36 modelos, 49 de código, 7 HDL, 3 3D) |
| `problemas.csv` | Hallazgos de validación con severidad (6 advertencias, el resto informativos) |
| `colisiones.csv` | Colisiones de rutas o IDs (0 grupos) |
| `resumen.json` | Conteos completos de la corrida |
| `ESTADO.md` | Informe legible del catálogo |
| `LEEME.md` | Documentación de uso del catálogo |
| `pruebas/test_catalogo_tec.py` | Pruebas con datos sintéticos |

Este catálogo describe el corpus; no contiene componentes por sí mismo.

### 3.6 `_verificacion` (67 archivos)

**Inventario y cotejo**
- `inventario-drive.jsonl`: las 2 130 entradas del Drive (ruta, MIME, tamaño, ID).
- `inventario-frag-000.txt` … `inventario-frag-031.txt`: el mismo inventario partido en 32 fragmentos de ~11 KB.
- `cotejo-20261212-135001-2679f5.json`: cotejo de los 1 764 archivos (SHA-256, tamaños, estados).
- `cotejo-ampliado-conector.json`: cotejo de los 14 archivos recuperados por el conector.
- `Faltantes-Drive-TEC.txt` y `Faltantes-Drive-TEC-actualizado.txt`: listas de faltantes (14 primero; 6 al final).
- `directa-estado.json`, `directa-eventos.jsonl`, `directa-errores.jsonl`, `directa-stdout.log`, `directa-stderr.log`, `directa.lock`: estado y diario de la descarga directa.

**Herramientas**
- `integrar_tec.py`: integra partes ZIP contra el inventario (modos `--check`, `--verify`, publicación).
- `verificar_directo.py`: coteja un árbol descargado contra el inventario y publica solo si está completo.
- `probar_integracion.py` y `probar_directo.py`: autopruebas con datos sintéticos.
- `pruebas-sinteticas.json` y `pruebas-directo.json`: resultados de referencia de esas autopruebas.
- `finalizar_copia.py`, `finalizador-estado.json`, `finalizador-verificacion.log`: cierre de la copia.
- `LEEME-integracion.md` y `LEEME-directa.md`: documentación de ambas vías.

**Recuperación del conector**
- `recuperacion-conector/*.part`: 8 partes descargadas (590,9 MB) más `integrar_suplemento.py` y `plan-verificado.json`.

### 3.7 `_descarga-directa`

1 750 archivos, 5 982 MB: subconjunto exacto del árbol principal. Las 1 750 rutas existen en el árbol principal con el mismo tamaño (comparación normalizada a NFC) y SHA-256 idéntico en las 5 muestras verificadas. No se volvió a minar para no duplicar conteos.

### 3.8 Inventario completo del árbol

La relación archivo por archivo de los 1 772 procesados (ruta, tipo, bytes, estado, páginas, caracteres y términos principales) está en `evidencias/bom_tec/archivos_resumen.csv`. Ese CSV es el registro completo de la investigación; este documento lo resume y lo interpreta.


---

## 4. Equipos e instrumentos

### 4.1 Banco oficial EL-2110 (equipo físico de referencia)

Estos son los equipos confirmados del laboratorio, ya modelados en el proyecto:

| Equipo | Modelo | Estado |
|---|---|---|
| Osciloscopio | **GW Instek GDS-1202B** (200 MHz, 1 GS/s, 2 canales) | Confirmado y modelado 3D + 2D |
| Multímetro de banco | **GW Instek GDM-8341** (50 000 cuentas, VFD dual) | Confirmado y modelado 3D + 2D |
| Fuente DC dual | **GW Instek GPE-2323** (2 × 32 V / 3 A) | Confirmada y modelada 3D + 2D |
| Generador de funciones | **Hantek HDG3000B** (2 canales, 50 Ω) | Serie confirmada; submodelo pendiente de etiqueta trasera |
| Protoboard | Doble tira 63 × 10 (1 764 orificios) | Geometría verificada |

### 4.2 Instrumentos mencionados en el corpus

| Instrumento | Archivos | Menciones | Evidencia principal |
|---|---:|---:|---|
| Fuente de alimentación | 49 | 1 591 | Todas las áreas; 14 en Electrónica Analógica, 11 en Circuitos |
| Osciloscopio | 26 | 374 | 9 en Sistemas Digitales, 6 en Circuitos |
| Voltímetro | 24 | 517 | 8 en Señales y Comunicaciones, 7 en Circuitos |
| Generador de funciones | 15 | 98 | 4 en Analógica, 4 en Digitales |
| Multímetro | 15 | 115 | 6 en Digitales |
| Termómetro / termopar | 12 | 46 | 5 en Digitales |
| Amperímetro | 11 | 353 | 7 en Circuitos |
| Entrenador / kit (NI ELVIS, myDAQ, myRIO, Analog Discovery, Lab-Volt, Emona, Scientech) | 10 | 74 | 7 en Sistemas Digitales |
| Puente de Wheatstone | 8 | 39 | Circuitos, Señales y Comunicaciones |
| Vatímetro | 9 | 46 | 6 en Circuitos |
| Analizador de espectro | 6 | 20 | Circuitos, Analógica, Comunicaciones |
| Óhmetro | 5 | 33 | Circuitos |
| Analizador lógico | 4 | 43 | Sistemas Digitales |
| Punta de prueba / sonda | 4 | 7 | Analógica, Digitales |
| Frecuencímetro | 3 | 40 | Sistemas Digitales |
| Galvanómetro | 3 | 30 | Circuitos |
| Registrador / DAQ | 3 | 6 | Analógica, Control, Electivas |
| Tacómetro | 2 | 35 | Laboratorio de Control |
| Analizador de redes (VNA) | 3 | 5 | Circuitos |
| Fuente de alto voltaje | 1 | 1 | Circuitos |
| Trazador de curvas | 1 | 2 | Electrónica Analógica |

Plantas y equipos de laboratorio identificados con nombre propio:

- **TRMS 33-942** de Feedback Instruments: sistema de rotor gemelo tipo helicóptero con dos motores DC, tacogeneradores, potenciómetros de posición y contrapeso, usado en el Laboratorio de Control Automático (`33-942rotor.pdf`, `TRMS.pdf`, `Guía_Modelo_TRMS.pdf`).
- **Péndulo invertido** (guía de modelo en el mismo laboratorio).
- **Motor DC con carga** (actividades 1 y 2).
- **PLC Siemens S7-1200/1500** (cursos de control, línea `control`).
- **Nexys 4 DDR** (FPGA Xilinx Artix-7): aparece en el esquemático del Taller de Diseño Digital.
- **Kit solar fotovoltaico**: panel, batería, controlador de carga e inversor (curso Sistemas Fotovoltaicos).

### 4.3 Observaciones

- El corpus menciona muchos **instrumentos de banco clásicos** (fuente, osciloscopio, generador, multímetro), pero **casi no menciona pinza amperimétrica, megómetro, LCR, luxómetro ni medidor de SWR** (0 coincidencias): no hay evidencia documental para priorizarlos.
- La **fuente de alimentación** es el instrumento con más presencia en el corpus (47 archivos), por encima del osciloscopio.
- El **osciloscopio digital del banco** se usa, sobre todo, en las áreas 01, 02 y 03.

---

## 5. Herramientas de taller y banco

| Herramienta | Archivos | Notas |
|---|---:|---|
| Pulsera / tapete antiestático | 18 | 7 en Digitales, 5 en Comunicaciones |
| Programador / grabador (PICkit, USBasp, JTAG) | 12 | 10 en Sistemas Digitales |
| Taladro / Dremel / broca | 6 | |
| Lupa / microscopio | 5 | |
| Prensa / tornillo de banco | 4 | |
| Pinzas / alicates | 3 | |
| Cautín / estación de soldadura | 2 | |
| Guantes / gafas de seguridad | 2 | |
| Sierra / lima / cutter | 2 | |
| Pelacables ("peladora de cable automática") | 1 | Aparece en `Componentes.docx` |
| Desoldador, destornillador, llaves, tercera mano, horno de reflujo | 0 | **No se mencionan** en el corpus |

Herramientas compradas/documentadas explícitamente por los estudiantes (de `Componentes.docx`):

- Peladora de cable automática.
- Multímetro manual **ANENG SZ08**.
- Multímetro automático **ANENG SZ02**.
- Vernier digital ("Vienner digital" en el documento).
- "Medidor general" (nombre genérico; probablemente otro multímetro).
- Cable de alambrado calibre **24 AWG** (20 metros).
- Protoboard × 8.
- Baquelita perforada.

---

## 6. Componentes electrónicos por familia

Cada tabla lista **todas** las familias del léxico que el corpus menciona, con el número de archivos y de menciones tras la pasada de OCR. La columna «Material de curso» excluye libros y solucionarios. La evidencia completa (archivo por archivo) está en `evidencias/bom_tec/`; el detalle numérico en `terminos_resumen.csv`.

### 6.1 Componentes pasivos

| Familia | Archivos | Menciones | Material de curso | Referencias concretas |
|---|---:|---:|---:|---|
| Resistor / resistencia | 211 | 8171 | 175 | Valor comercial E3-E192; pelicula metalica, carbon, SMD |
| Capacitor / condensador | 187 | 5215 | 144 | Ceramico, electrolitico, tantalio, poliester, variable/trimmer |
| Inductor / bobina | 101 | 3780 | 74 | Toroidal, ferrita, choque |
| Cristal / resonador / oscilador | 63 | 1136 | 45 | Cristal de cuarzo, resonador ceramico |
| Bateria / pila / portapilas | 58 | 842 | 23 | Pilas AA/9 V, acumuladores |
| Transformador | 43 | 1082 | 23 | Red, aislamiento, toma central |
| Buzzer / parlante / microfono | 39 | 551 | 14 |  |
| Potenciometro / trimmer / reostato | 35 | 427 | 10 | Lineal, logaritmico, preset |
| Fusible / breaker | 23 | 213 | 1 |  |
| Rele | 20 | 251 | 3 |  |
| Termistor / RTD | 16 | 88 | 3 | NTC, PTC, PT100 |
| Varistor | 10 | 244 | 3 | MOV |
| LDR / fotorresistencia | 7 | 12 | 1 | GL5528 y similares |

### 6.2 Semiconductores discretos

| Familia | Archivos | Menciones | Material de curso | Referencias concretas |
|---|---:|---:|---:|---|
| Transistor BJT | 103 | 5167 | 70 | 2N2222, 2N3904, 2N3906, BC547, BD139/140, TIP31/32/41/42, 2N3055 |
| Diodo rectificador | 56 | 2672 | 29 | 1N4001-1N4007, 1N5408, 1N4148 |
| MOSFET | 49 | 1275 | 35 | IRF540, IRFZ44, 2N7000, BS170, IRFP250 |
| LED | 31 | 856 | 11 | Rojo, verde, azul, RGB, IR |
| Diodo Schottky | 23 | 208 | 10 | 1N5819, BAT54 |
| Diodo Zener | 18 | 515 | 11 | 1N4733, 1N750, BZX55 |
| SCR / tiristor | 18 | 740 | 10 | C106, TIC106, 2N5064 |
| Fototransistor / fotodiodo | 16 | 183 | 3 |  |
| Supresor TVS | 11 | 14 | 4 |  |
| Darlington / arreglo | 10 | 96 | 3 | TIP120, ULN2003 |
| DIAC | 10 | 86 | 4 | DB3 |
| JFET | 8 | 457 | 0 | 2N5457, MPF102 |
| Optoacoplador | 6 | 24 | 2 | 4N25, 4N35, PC817, MOC3021 |
| TRIAC | 6 | 77 | 3 | BT136, BTA16, MAC97 |
| IGBT | 4 | 82 | 2 |  |
| Puente rectificador | 3 | 7 | 1 |  |
| UJT | 2 | 90 | 0 | 2N2646 |
| Diodo detector / germanio | 1 | 2 | 0 |  |

### 6.3 Circuitos integrados analógicos

| Familia | Archivos | Menciones | Material de curso | Referencias concretas |
|---|---:|---:|---:|---|
| Temporizador 555/556 | 53 | 303 | 21 | NE555, LM555, TLC555 |
| Amplificador operacional | 47 | 3035 | 29 | LM741, LM358, LM324, TL071/072/074, LF351/353/411, NE5532, OP07, OP27 |
| VCO / oscilador | 24 | 536 | 13 | XR2206, ICL8038 |
| Comparador analogico | 22 | 547 | 11 | LM311, LM339, LM393, LT1016 |
| PLL | 21 | 465 | 11 | CD4046, NE567 |
| Sensor analogico integrado | 13 | 70 | 4 | LM35, DS18B20, LM335, LM3914, galgas |
| Regulador lineal de voltaje | 11 | 153 | 5 | 7805/7809/7812/7905/7912, LM317, LM337, LM1117 |
| Amplificador de RF | 9 | 84 | 3 |  |
| Mezclador RF | 8 | 261 | 2 | NE602, SA612 |
| Regulador conmutado / convertidor | 8 | 72 | 1 | LM2576, LM2596, MC34063 |
| Referencia de voltaje | 6 | 73 | 2 | TL431 |
| Amplificador de instrumentacion | 5 | 68 | 2 | AD620, INA128, INA114 |
| Amplificador de audio | 4 | 59 | 1 | LM386, TDA2030 |
| ADC / DAC | 3 | 20 | 0 | ADC0808/0809/0804, DAC0808, MCP3008 |
| Multiplicador analogico | 2 | 2 | 0 | AD633 |

### 6.4 Circuitos integrados digitales y programables

| Familia | Archivos | Menciones | Material de curso | Referencias concretas |
|---|---:|---:|---:|---|
| Compuertas logicas 74xx | 119 | 5165 | 84 | 7400/02/04/08/10/20/32/86, 74LS/74HC/74HCT |
| Contador digital | 84 | 4724 | 51 | 7490/7493/74161/74190/74193/74393, CD4017/4020/4040/4029 |
| Sumador / comparador digital | 84 | 2429 | 55 | 7483/7485/74283, ALU 74181 |
| Multiplexor / demultiplexor | 72 | 2426 | 47 | 74151/74153/74157, CD4051/4053/4066 |
| Flip-flop / latch | 57 | 3667 | 36 | 7474/7476/74112/74175, CD4013/4027 |
| Registro de desplazamiento | 57 | 938 | 23 | 74164/74194/74165, 74HC595, CD4094 |
| Decodificador | 50 | 2242 | 24 | 74138/74139/74154, 7447/7448, CD4511 |
| FPGA / HDL | 50 | 5172 | 35 | Verilog, VHDL, SystemVerilog, UVM, Verilator, GTKWave, Quartus, Vivado, ModelSim, Nexys 4 DDR |
| Teclado / encoder / DIP switch | 29 | 482 | 13 | Teclado 4x4, encoder rotativo |
| Memoria RAM/ROM/EEPROM | 28 | 2114 | 16 | 6116, 62256, 27C256, 28C256, 24C02 |
| Microcontrolador | 24 | 182 | 11 | PIC16F84/877, ATmega328/32, ATtiny85, MSP430, ESP32/8266, STM32, Raspberry Pi |
| Monoestable / multivibrador | 17 | 280 | 10 | 74121/74123 |
| UART / RS-232 / USB-serial | 8 | 281 | 2 | MAX232, CH340, FTDI |
| LCD / display | 6 | 31 | 3 | LCD 16x2/20x4 (HD44780), 7 segmentos, OLED |
| Reloj de tiempo real | 3 | 18 | 0 | DS1307, DS3231 |

### 6.5 Módulos, tarjetas y sensores

| Familia | Archivos | Menciones | Material de curso | Referencias concretas |
|---|---:|---:|---:|---|
| Bluetooth | 42 | 225 | 13 | HC-05/06, BLE |
| Modulo RF | 15 | 88 | 4 | 433 MHz, nRF24, LoRa |
| GPS | 14 | 149 | 4 | NEO-6M |
| Arduino | 12 | 109 | 12 | UNO, Nano, Mega; en proyectos: LCD I2C, servos |
| Motor DC | 12 | 42 | 5 |  |
| Servomotor | 11 | 70 | 7 | SG90, MG996R |
| Joystick | 4 | 7 | 1 |  |
| Modulo rele / SSR | 3 | 5 | 2 |  |
| Motor paso a paso | 3 | 21 | 1 | 28BYJ-48, NEMA |
| Driver de motor / puente H | 2 | 2 | 2 | L293D, L298N, ULN2003 |
| Raspberry Pi | 2 | 2 | 2 |  |
| RFID | 2 | 91 | 0 | RC522 |
| Sensor flex / de fuerza | 2 | 18 | 0 |  |
| Sensor de gas | 1 | 1 | 1 | MQ-2 |
| Sensor de movimiento PIR | 1 | 1 | 1 |  |
| Sensor ultrasonico | 1 | 2 | 0 | HC-SR04 |

### 6.6 Conexión, prototipado y mecánica

| Familia | Archivos | Menciones | Material de curso | Referencias concretas |
|---|---:|---:|---:|---|
| Interruptor / pulsador | 114 | 3861 | 74 | Incluye DIP switch |
| Cables y alambre | 91 | 2389 | 51 | Jumper, UTP, coaxial, BNC, banana, 24 AWG |
| Conectores y terminales | 43 | 252 | 18 | BNC, banana, cocodrilo, DB9, USB, SMA, zocalos DIP, borneras |
| PCB / placa de circuito impreso | 20 | 294 | 9 | Incluye FR4 y tira de cobre |
| Cinta aislante | 17 | 31 | 10 |  |
| Tornilleria y separadores | 11 | 77 | 2 |  |
| Protoboard / breadboard | 8 | 20 | 4 | 830 y 1660 puntos |
| Disipador / pasta termica | 7 | 58 | 3 |  |
| Termorretractil / espagueti | 3 | 10 | 3 |  |

### 6.7 Electrónica de potencia

| Familia | Archivos | Menciones | Material de curso | Referencias concretas |
|---|---:|---:|---:|---|
| Inversor de potencia | 27 | 728 | 9 | Onda cuadrada/senoidal, DC-AC |
| Snubber | 3 | 12 | 1 |  |

### 6.8 RF y comunicaciones

| Familia | Archivos | Menciones | Material de curso | Referencias concretas |
|---|---:|---:|---:|---|
| Modulador / demodulador | 84 | 3775 | 49 |  |
| Antena | 81 | 2358 | 56 |  |
| Linea de transmision | 54 | 999 | 27 |  |
| Filtro RF | 27 | 282 | 13 |  |
| Atenuador / carga RF | 6 | 14 | 1 |  |

### 6.9 Control, robótica y automatización

| Familia | Archivos | Menciones | Material de curso | Referencias concretas |
|---|---:|---:|---:|---|
| Planta de temperatura / actuador | 34 | 217 | 24 | Horno, ventilador, bomba, electrovalvula, sensor de nivel |
| Control PID | 23 | 505 | 13 |  |
| Robot / drone | 7 | 87 | 1 |  |
| PLC | 4 | 90 | 0 | Siemens S7, ladder |

### 6.10 Electrónica biomédica

| Familia | Archivos | Menciones | Material de curso | Referencias concretas |
|---|---:|---:|---:|---|
| ECG / electrodos | 15 | 27 | 7 | AD8232, electrodos |
| Sensor de pulso / oximetro | 2 | 9 | 0 | MAX30102, PPG |

### 6.11 Física y electromagnetismo

| Familia | Archivos | Menciones | Material de curso | Referencias concretas |
|---|---:|---:|---:|---|
| Capacitor de placas paralelas | 25 | 132 | 22 | Practicas de electrostatica |
| Solenoide / electroiman | 19 | 84 | 11 | Ley de Ampere, Faraday, materiales magneticos |

### 6.12 Energía solar fotovoltaica

| Familia | Archivos | Menciones | Material de curso | Referencias concretas |
|---|---:|---:|---:|---|
| Panel / celda solar | 7 | 19 | 4 | Modulo FV |
| Medidor de irradiancia | 4 | 28 | 3 |  |
| Controlador de carga solar | 2 | 4 | 2 | MPPT/PWM |

## 7. Software y herramientas de simulación

| Software | Archivos | Menciones |
|---|---:|---:|
| MATLAB | 57 | 2 157 |
| GNU Octave | 48 | 103 |
| Quartus / Vivado / ISE / ModelSim | 36 | 573 |
| RARS (RISC-V) | 25 | 1 184 |
| Simulink | 22 | 640 |
| LTspice / PSpice / OrCAD | 17 | 2 180 |
| Cadence / Synopsys / Silvaco | 16 | 45 |
| NI Multisim | 9 | 416 |
| GeoGebra | 8 | 40 |
| LabVIEW | 7 | 196 |
| Python | 7 | 9 |
| Arduino IDE | 3 | 3 |
| Logisim / Tinkercad / Falstad | 2 | 4 |
| Proteus | 2 | 90 |
| COMSOL / ANSYS / HFSS / CST | 1 | 5 |
| KiCad / Altium / Eagle | 1 | 3 |

Instaladores presentes en el corpus (solo se documentan, no se ejecutan): **NI Circuit Design Suite 14.0.1 (Multisim)**, **Proteus 8.13 SP0**, e imágenes de **Microsoft Office Professional Plus 2016** para Windows y guiones de instalación en Linux. Las imágenes de Office no aportan nada a la BOM de electrónica.

---

## 8. Índice de referencias concretas

Resumen curado; el índice crudo completo está en `evidencias/bom_tec/numeros_parte.csv` (609 referencias, clasificadas por confianza: 17 `alta`, 50 `media`, 111 `baja` y 431 `ruido_probable`). El ruido numérico es inevitable: números de página y designadores de esquemático también parecen "partes" (por ejemplo, la serie `7425`, `7451`, `7418`, `74563`… aparece en `RadiacionSolar_CostaRica_2006.pdf`).

### 8.1 Lógica TTL/CMOS citada en material de curso

- Compuertas: **74LS04N, 74LS08N, 74LS32N, 74LS86N** (datasheets físicos en `P1/Datasheets`).
- Flip-flops: **74LS384N** (así en `Componentes.docx`; conflicto de identificación abierto, no sustituir por 74LS74/74LS374), JK opcional (74LS76/74LS112).
- Registros: **74LS194A** (DM74LS194A y HD74LS194A con datasheet), 74HC595.
- Contadores: **CD40192B** (datasheet), 7490/7493/74161/74193, CD4017.
- Decodificadores: 7447/7448/74138/74139/74154.
- Multiplexores: 74151/74153/74157.
- Sumadores/ALU: 7483/74283/74181.
- PLL: **CD4046B** (datasheet).

### 8.2 Analógicos citados en material de curso

- Opamps: LM741, LM358, LM324, LM101/LM101A, LF351, LF411, OP27, LT1016 (comparador rápido), AD622 (amplificador de instrumentación), NE5517 (transconductancia), AD8465/AD8468 (comparadores).
- Temporizadores: LM555/NE555.
- Reguladores: 7805, LM317, LM337.
- Otros: LM386 (audio), TL051C, TIP120, 2N3055, INA226 (sensor de corriente), ESP32, HD44780 (controlador LCD).

### 8.3 Diodos y transistores

1N914, 1N4001–1N4007, 1N4733, 1N750, 1N5819 · 2N2222, 2N3904, 2N3906, 2N3055, 2N3823 · BC547, BD139/140, TIP31/32/41/42, TIP120 · IRF540, IRFZ44N, 2N7000, BS170 · 2N2646 (UJT) · 2N5064/C106 (SCR) · BTA16/MAC97 (TRIAC) · DB3 (DIAC) · 4N25/4N35/PC817/MOC3021 (opto).

### 8.4 Módulos y tarjetas

Arduino UNO/Nano/Mega · Raspberry Pi · ESP32/ESP8266 · Nexys 4 DDR (Artix-7) · PIC16F84A/PIC16F877A/PIC18F4550 · ATmega328P/ATmega32/ATtiny85 · MSP430 · STM32 · LCD 16×2 HD44780 + I2C PCF8574 · HC-SR04 · HX711 · MAX30102 · ADS1115 · MPU6050 · DS18B20 · DHT11/22 · MQ-2 · HC-05 · NEO-6M · RC522 · L298N/L293D · ULN2003 · 28BYJ-48 · SG90/MG996R · XBee · módulo RTC · sensor de vibración · sensor PIR · sensor de llama · sensor flex · sensor de gas.

---

### 8.5 Cobertura frente al catálogo V4

El catálogo `data/catalog/master_catalog_v4.json` tiene **49 familias**. Casi todo lo que el corpus menciona cae dentro de alguna:

| Ámbito del corpus | Entrada(s) V4 que lo cubren |
|---|---|
| Pasivos (R, C, L, transformador, cristal, potenciómetro, NTC/PTC/LDR/MOV) | `res_metal_film_param`, `res_power_wirewound`, `res_shunt_manganin`, `res_pot_lin_log`, `res_ntc_ptc_ldr_mov`, `cap_ceramic_film_mica`, `cap_electrolytic_super_x2`, `ind_power_toroid_choke`, `xfmr_power_rf_flyback_3ph`, `xtal_quartz_saw_delay` |
| Diodos, BJT, JFET, MOSFET, SCR/TRIAC/IGBT | `diode_*`, `led_rgb_uv_ir`, `bjt_*`, `jfet_*`, `mosfet_*`, `power_scr_triac_igbt_sic_gan` |
| ICs analógicos | `ic_opamp_*`, `ic_comp_inamp_audio`, `ic_timer_ne555_family`, `ic_reg_lm78xx_lm317_tl431`, `ic_adc_dac_ads1115_mcp4725`, `ic_pll_dds_mux_ad633` |
| Digitales y memorias | `dig_ttl_cmos_gates`, `dig_ff_counters_msi_alu`, `mem_eeprom_sram_flash_dram` |
| MCU, FPGA y CPU | `mcu_arduino_uno_atmega328p`, `cpu_riscv_rv32im`, `mcu_stm32_esp32_rp2040_pic_fpga` |
| Módulos, sensores y actuadores | `sens_suite_temp_dist_imu_env`, `act_motor_dc_coupled`, `disp_lcd_oled_tft_7seg_ws2812` |
| Conexión y prototipado | `conn_breadboard_cables_probes`, `prot_switches_relays_opto` |
| Potencia y renovables | `pwr_converters_drivers_renewables` |
| RF y telecomunicaciones | `rf_telecom_em_2d` |
| Control, robótica y PLC | `ctrl_robotics_plc_trms` |
| Biomédica | `bio_ecg_ppg_educational` |
| Física general | `phys_general_ii_iii_bench` |
| CAD y modelos 3D | `cad_enclosure_f3d_stl` |
| Instrumentos | `inst_gds1202b_gdm8341_gpe2323_hantek`, `inst_advanced_vna_spec_logic_fluke` |

Referencias concretas del corpus que **no** aparecen con nombre propio en ninguna ficha V4 (quedan cubiertas solo por familia):

`Nexys 4 DDR` (Artix-7), `TRMS 33-942`, multímetros `ANENG SZ08/SZ02`, display `2181AS`, `XBee`, sensor de presión `MPX5050DP`, `HC-05`, `NEO-6M`, `RC522`, módulos PIR/RTC/llama/flex/gas/vibración, y la mayoría de referencias `74xx` concretas (`74LS384N`, `74LS86N`, `CD40192B`, …).

---

## 9. Lista de materiales priorizada

Criterio: **P0** es el banco oficial ya cubierto; **P1** lo que más se usa en el corpus y aún no tiene modelo específico; **P2** kits para la réplica física del banco; **P3** material de un curso o proyecto concreto.

| Prioridad | Ítem | Evidencia | Acción |
|---|---|---|---|
| **P0** | Osciloscopio GDS-1202B, multímetro GDM-8341, fuente GPE-2323, generador Hantek HDG3000B, protoboard 1 660 | Banco EL-2110 | Ya modelados / verificar submodelo Hantek |
| **P1** | Fuente de alimentación ajustable (modelo genérico además de GPE-2323) | 47 archivos | Replicar modos CV/CC, serie/paralelo |
| **P1** | Generador de funciones genérico | 15 archivos | Ya cubierto por Hantek; añadir funciones arbitrarias |
| **P1** | Multímetro de mano (ANENG SZ08/SZ02 citados) | 15 archivos + BOM | Modelar multímetro de mano |
| **P1** | Frecuencímetro | 3 archivos | Modelar |
| **P1** | Vatímetro | 8 archivos | Modelar |
| **P1** | Analizador de espectro / analizador lógico | 6 / 4 archivos | Cubiertos por `inst_advanced_vna_spec_logic_fluke`; faltan modelos específicos |
| **P1** | Puente de Wheatstone / galvanómetro | 8 / 3 archivos | Modelar como instrumento didáctico |
| **P1** | Entrenador NI ELVIS / myDAQ / Analog Discovery | 10 archivos | Decidir cuál es el entrenador de referencia |
| **P1** | TRMS 33-942, péndulo invertido, motor DC, PLC S7, planta de temperatura | Laboratorio de Control | Replicar lazos de control |
| **P2** | Kit de resistencias 1/4 W E12, capacitores cerámicos/electrolíticos, inductores, potenciómetros, cristales, relés, fusibles, termistores, LDR, varistores | Pasivos (§6.1) | Comprar kit físico + modelar valores |
| **P2** | Diodos 1N4007/1N4148/1N4733/1N5819, LEDs, BJT 2N2222/3904/3906/BC547, MOSFET IRF540/2N7000, TIP31/2N3055, SCR/TRIAC/DIAC | §6.2 | Comprar + modelar curvas |
| **P2** | Opamps LM741/LM358/LM324/TL072, 555, LM317/7805, LM311/339, LM386, ADC0808/DAC0808, CD4046 | §6.3 | Comprar + modelar |
| **P2** | Compuertas 74LS00/04/08/32/86, FF 74LS74/76/374, contadores 7490/93/161/193/4017/40192, mux 74151/153, decod 7447/74138, registros 74LS194/74HC595, sumadores 7483/74283 | §6.4 + BOM del curso | Comprar + modelar |
| **P2** | Arduino UNO, LCD 16×2 I2C, 4 servos, motor DC, pulsadores, display 7 segmentos, protoboard, baquelita, cable 24 AWG | BOM del curso | Comprar + modelar |
| **P2** | Multímetros ANENG SZ08/SZ02, vernier digital, peladora automática, cautín, estaño, flux, pulsera antiestática | BOM del curso + taller | Comprar físico |
| **P3** | Kit solar FV (panel, batería, controlador de carga, inversor, piranómetro) | Sistemas Fotovoltaicos | Modelar planta + instrumentos |
| **P3** | Nexys 4 DDR / FPGA | Taller de Diseño Digital | Modelar tarjeta y HDL |
| **P3** | ADS1115 + sensor de presión **MPX5050DP** (proyecto de presión arterial) | `BPMYPRESION...7z` | Replicar adquisición |
| **P3** | XBee, sensor de vibración, sensor de llama, sensor flex, sensor de gas, PIR, RTC | `data.zip` (Proteus) | Modelar módulos |

---

### 9.1 Comprar (banco físico)

Lo que hay que conseguir para replicar físicamente las prácticas del corpus. Las cantidades son las que declara la fuente cuando las declara (la lista del curso de Diseño Lógico).

| Ítem | Referencia / cantidad | Evidencia |
|---|---|---|
| Compuertas OR | 74LS32N × 2 paquetes | `Componentes.docx` |
| Compuertas AND | 74LS08N × 2 paquetes | `Componentes.docx` |
| Compuertas NOT | 74LS04N × 2 paquetes | `Componentes.docx` |
| Compuertas XOR | 74LS86N × 1 paquete | `Componentes.docx` |
| Flip-flop D | 74LS384N × 1 paquete (rótulo docente en conflicto con el modelo; no sustituir) | `Componentes.docx` |
| Flip-flop JK | opcional (74LS76/74LS112) | `Componentes.docx` |
| Registros de desplazamiento | 5 unidades (74LS194 / 74HC595) | `Componentes.docx` |
| DIP switch 8 bits | 1 paquete | `Componentes.docx` |
| Protoboard | 8 unidades (830/1 660 puntos) | `Componentes.docx` |
| Kit de componentes e inductores | 1 paquete cada uno | `Componentes.docx` |
| Cable 24 AWG | 20 metros | `Componentes.docx` |
| Peladora de cable automática | 1 unidad | `Componentes.docx` |
| Multímetro manual | ANENG SZ08 × 1 | `Componentes.docx` |
| Multímetro automático | ANENG SZ02 × 1 | `Componentes.docx` |
| Vernier digital | 1 unidad | `Componentes.docx` |
| "Medidor general" | 1 unidad (nombre genérico del documento) | `Componentes.docx` |
| Arduino UNO | 1 unidad | `Componentes.docx` |
| Servomotor | 4 unidades (SG90/MG996R) | `Componentes.docx` |
| Pulsadores | 1 paquete | `Componentes.docx` |
| Display 7 segmentos | 1 paquete, cátodo común (2181AS) | `Componentes.docx` |
| Baquelita perforada | 1 unidad | `Componentes.docx` |
| Cautín, estaño, flux, pulsera antiestática | 1 juego | Corpus (§5) |
| LCD 16×2 I2C, HC-SR04, DHT11, PIR, HC-05, DS1307, teclado 4×4, L293D/ULN2003, motor DC, step motor | 1 cada uno | `data.zip`, proyectos Arduino |
| Banco de instrumentos | GDS-1202B, GDM-8341, GPE-2323, HDG3000B | EL-2110 (§4.1) |
| Plantas de control | TRMS 33-942, péndulo invertido, PLC S7 | Laboratorio de Control |
| Kit solar FV | panel, batería, controlador de carga, inversor | Curso Sistemas Fotovoltaicos |

### 9.2 Construir en 3D

Estado real en el repositorio (no una intención):

- **Existe:** los cuatro instrumentos del banco con sus controles interactivos como GLB (**58 piezas**: 27 del osciloscopio, 12 del multímetro, 8 de la fuente y 11 del generador), la escena del laboratorio (`lab_scene.glb`), la protoboard con terminales, los anclajes de pantalla y la carta de posiciones de controles (`blender/assets/scene_manifest.json`).
- **Existe a nivel de familia:** las **49 familias** del catálogo V4 declaran `visual3d: true`; **14 encapsulados procedimentales** (5 W cerámico, SHUNT, XTAL, SCHOTTKY, JFET, REGULATOR, IGBT, TRIAC, HEATSINK, MCU_BOARD, MEM_IC, PLC_MOD, ECG_MOD, VLSI_DIE) fueron auditados en QA visual con `QML_ERROR_COUNT: 0` según la evidencia registrada en `PROGRESS.md`.
- **Falta modelo dedicado:** instrumentos adicionales que el corpus menciona (VNA, analizador de espectro, analizador lógico, vatímetro, frecuencímetro, LCR, trazador de curvas, multímetros de mano ANENG), plantas de laboratorio (TRMS 33-942, péndulo), PLC S7, kit solar FV, tarjeta Nexys 4 DDR y módulos concretos (HC-05, NEO-6M, RC522, PIR, RTC, XBee, MPX5050DP, ADS1115, display 2181AS).
- **El corpus no aporta modelos 3D de componentes:** sus únicos archivos 3D son mecánicos (`laptop-case.stl`, `laptop-case.f3d` y `tapa de teclado.f3d` del proyecto de potencia).

### 9.3 Replicar funcionamiento

Estado declarado en `data/catalog/master_catalog_v4.json`: **35 entradas `SIMULATED_VERIFIED` y 14 `PARAMETRIC_MODEL`**.

| Bloque | Estado | Entrada V4 |
|---|---|---|
| Banco oficial: osciloscopio, multímetro, fuente y generador | SIMULATED_VERIFIED | `inst_gds1202b_gdm8341_gpe2323_hantek` |
| Control: TRMS 33-942, péndulo, PLC, robótica | SIMULATED_VERIFIED | `ctrl_robotics_plc_trms` |
| Potencia y renovables (incluye solar/MPPT) | SIMULATED_VERIFIED | `pwr_converters_drivers_renewables` |
| ECG/PPG biomédico | SIMULATED_VERIFIED | `bio_ecg_ppg_educational` |
| Arduino UNO y CPU RISC-V | SIMULATED_VERIFIED | `mcu_arduino_uno_atmega328p`, `cpu_riscv_rv32im` |
| Protoboards, cables, sondas e interruptores | SIMULATED_VERIFIED | `conn_breadboard_cables_probes`, `prot_switches_relays_opto` |
| Pantallas LCD/OLED/7 segmentos | SIMULATED_VERIFIED | `disp_lcd_oled_tft_7seg_ws2812` |
| Física general II y III | SIMULATED_VERIFIED | `phys_general_ii_iii_bench` |

Las **14 familias en `PARAMETRIC_MODEL`** son la siguiente meta de replicación a fondo:

1. `res_shunt_manganin` — shunt de 4 hilos, redes resistivas y resistencia fusible.
2. `xtal_quartz_saw_delay` — cristal, resonador cerámico, piezo, SAW y línea de retardo.
3. `diode_schottky_1n5819` — Schottky 1N5817/1N5819/SS14/SS34.
4. `diode_special_rf_opto` — varicap, túnel, PIN, Gunn, avalancha, fotodiodo BPW34 y VCSEL.
5. `jfet_2n5457_j201` — JFET canal N J201/2N5457/J113.
6. `ic_comp_inamp_audio` — comparadores LM311/339/393, instrumentación AD620/INA128/INA333 y audio LM386/TDA2030.
7. `ic_reg_lm78xx_lm317_tl431` — reguladores 78xx/79xx/LM317/LM337/LDO y referencia TL431.
8. `ic_pll_dds_mux_ad633` — AD633, PLL CD4046/LM565, DDS AD9833/XR2206, switches CD4051-4066 y filtros SCF.
9. `mcu_stm32_esp32_rp2040_pic_fpga` — STM32, ESP32/S3/C3, RP2040/RPi, PIC16/18/dsPIC, MSP430, 8051/Z80/6502 y FPGA Artix-7/Zynq/Cyclone/iCE40.
10. `mem_eeprom_sram_flash_dram` — EEPROM, SRAM, Flash, SDRAM/DDR, FRAM/MRAM y microSD.
11. `inst_advanced_vna_spec_logic_fluke` — VNA, espectro, lógica, SMU, LCR/ESR, TDR, gaussímetro, trazador I-V y generador RF.
12. `pcb_fab_repair_tools` — fabricación de PCB y estación de reparación funcional.
13. `vlsi_cmos_pdk_stdcell` — celdas CMOS, VTC, márgenes de ruido, potencia dinámica, Elmore RC, DRC y FinFET/GAAFET.
14. `cad_enclosure_f3d_stl` — carcasas CAD, disipadores de aluminio e impresión 3D.

Otras brechas observadas:

- **Galvanómetro:** 0 referencias en `src/` (no hay implementación), aunque el corpus lo menciona en 3 documentos.
- **Los 39 circuitos Multisim del corpus se importan con el importador nativo:** esta corrida midió **2 770/2 822 dispositivos mapeados (98,16 %)** y 52 no soportados (§10.3); según la evidencia del proyecto, 19/19 archivos simulados limpios en ngspice-47.

---

## 10. Listas de materiales explícitas del corpus

### 10.1 `Componentes.docx` y `Lista componentes para proyectos.pdf`

Curso: Diseño Lógico (EL-3307). Es la lista de compras real del curso, con cantidades:

| Componente | Cantidad recomendada |
|---|---|
| OR 74LS32N | 2 paquetes |
| AND 74LS08N | 2 paquetes |
| NOT 74LS04N | 2 paquetes |
| XOR 74LS86N | 1 paquete |
| Flip-flop tipo D 74LS384N | 1 paquete |
| Flip-flop JK | opcional |
| Registros de desplazamiento | 5 unidades |
| DIP switch 8 bits | 1 paquete |
| Protoboard | 8 unidades |
| Kit de componentes | 1 paquete |
| Paquete de inductores | 1 paquete |
| Cable 24 AWG | 20 metros |
| Peladora de cable automática | 1 unidad |
| Multímetro manual ANENG SZ08 | 1 unidad |
| Multímetro automático ANENG SZ02 | 1 unidad |
| Vernier digital | 1 unidad |
| Medidor general | 1 unidad |
| Arduino UNO | 1 unidad |
| Servomotor | 4 unidades |
| Pulsadores | 1 paquete |
| Visualizador 7 segmentos cátodo común | 1 paquete |
| Baquelita perforada | 1 unidad |

### 10.2 Datasheets de proyectos

- **P1 (combinacional)**: SN74LS04N, SN74LS08N, SN74LS32; display 7 segmentos 2181AS; matriz de LEDs.
- **P2 (máquina de estados)**: Arduino UNO, LCD 16×2 I2C (dirección 0x27), 4 servos, motor DC; Proteus `CONTADOR GRAY` y `Máquina de estados con mínimos flip-flops`.
- **P3 (control microprogramado)**: CD40192B, DM74LS194A/HD74LS194A; Multisim con ROM, datapath, sumador, registros, máquina de estados y multiplicador.
- **Power Electronics (EL-4201)**: proyecto con modelos 3D de carcasa de laptop (`.f3d`/`.stl`), apuntes de rectificadores, inversores y convertidores DC-DC.

### 10.3 Partes de los 39 circuitos Multisim

Extraídas con el importador nativo (`lab_cli.exe --import-file`, `src/importers/ms14_importer.cpp`), sin modificar los originales. Resultado de esta corrida: **39/39 archivos importados, 2 822 componentes, 2 770 mapeados (98,16 %) y 52 sin soporte** (casi todos por terminales sin conectar o secciones digitales incompletas), con **62 partes distintas**. La evidencia por archivo está en `evidencias/bom_tec/ms14_componentes.jsonl` y el resumen en `ms14_resumen.json`.

| Parte (como la reporta el importador) | Usos | Archivos |
|---|---:|---:|
| conector de red | 569 | 10 |
| GROUND | 499 | 37 |
| RESISTOR_VIRTUAL | 411 | 35 |
| 74LS08J | 279 | 6 |
| VCC | 190 | 24 |
| 74LS32D | 111 | 6 |
| 74LS08N | 70 | 16 |
| V_REF1 | 49 | 4 |
| 74LS04N | 41 | 13 |
| 74LS86D | 41 | 7 |
| 74LS374N | 39 | 16 |
| 74LS32N | 34 | 14 |
| CAPACITOR_VIRTUAL | 32 | 16 |
| LED_blue | 32 | 10 |
| BAR_LED_BLUE_FOUR | 25 | 10 |
| DSWPK_3 | 25 | 11 |
| 74LS04D | 24 | 6 |
| LED_green | 20 | 4 |
| DSWPK_2 | 20 | 11 |
| 7482J | 20 | 7 |
| BAR_LED_BLUE_TEN | 20 | 6 |
| DSWPK_4 | 18 | 9 |
| DIGITAL_CLOCK | 17 | 14 |
| OPAMP_3T_VIRTUAL | 16 | 6 |
| DSWPK_5 | 15 | 8 |
| 27C64E200-883 (EPROM) | 14 | 7 |
| VDD / VSS | 11 / 1 | 8 / 1 |
| 741 (opamp) | 8 | 3 |
| 74LS86N | 8 | 7 |
| 74LS157N | 7 | 7 |
| 74LS151N | 5 | 5 |
| 74LS194N | 4 | 2 |
| 555_VIRTUAL | 2 | 2 |
| COMPARATOR_IDEAL, 1N4148, BJT_NPN, SR_FF, POTENTIOMETER_VIRTUAL, LMV321M5, 40192BP_5V, 74LS83N, 74LS153N, PB_DPST | 1–2 cada una | varios |

Las 52 partes no soportadas son, en su mayoría, `GROUND` suelto, compuertas o dip switches con terminales sin conectar, y `74LS374N` sin pares D/Q o sin reloj en `Registro_3 bits_Simple_Con Reset.ms14`, `DATAPATH.ms14` y `Circuito secuencial_v2_GUIA MONTAJE.ms14`. La lista completa está en el JSONL.

---

### 10.4 Validación comercial de referencias (consulta web, 2026-12-13)

| Referencia | Qué se confirmó | Fuente consultada |
|---|---|---|
| `74LS384N` | TI D2419 confirma multiplicador 8×1 para SN74LS384, no el biestable D de la lista. Falta identificar la pieza docente. Véase la nota de lectura. | alldatasheet (SN74LS384N), LCSC C3588233, chipdir |
| `2181AS` | Display LED de 7 segmentos, 0,28 pulgadas, 1 dígito, cátodo común, rojo; fabricantes XLITX / Toplight (TOP-CC-2181AS); ~10×7,4×6 mm, 8 pines | xlitx.com, ledtoplite.com, 3DContentCentral |
| `TRMS 33-942` | Twin Rotor MIMO System de Feedback Instruments: haz con rotor principal y de cola, 2 motores DC con tacogeneradores, potenciómetros de posición, contrapeso, interfaz PCL-812/RT-DAC y software MATLAB/Simulink | manuales Feedback 33-007-xM5 |
| `ANENG SZ08` | Multímetro digital de 1 999 cuentas, rango automático/manual, NCV, 10 MΩ de entrada, hasta 1 000 V DC / 750 V AC / 10 A | anengmultimeterstore, martview |
| `ANENG SZ02` | Multímetro digital de 9 999 cuentas, True RMS, NCV, capacidad, frecuencia y temperatura | sunnysoft, kunkune |

Estas consultas solo confirman que las referencias comerciales existen y qué son; no se compró nada ni se validó precio.

## 11. Lo que el corpus NO menciona



Términos buscados sin ninguna coincidencia (25 del léxico):

`lcr_metro`, `pinza_amperimetrica`, `megometro`, `calibrador` (el vernier sí aparece en el BOM pero no como término en los documentos), `luxometro`, `medidor_swr`, `generador_rf`, `decibelimetro`, `medidor_campo`, `decada_patron`, `medidor_energia`, `desoldador`, `destornillador`, `llaves`, `tercera_mano`, `horno_reflujo`, `driver_display`, `sensor_temp_humedad` (DHT en texto), `sensor_llama` (solo en librerías Proteus), `tarjeta_sd`, `variador`, `driver_compuerta`, `sensor_distancia`, `diodo_bloqueo`, `mplab_ccs`.

Esto no significa que no existan en el laboratorio: significa que **el corpus no los documenta** y, por tanto, no hay evidencia para priorizarlos.

---

## 12. Límites y pendientes

- **10 PDFs siguen sin texto** (todos libros escaneados, fuera del alcance acordado): no aportan a la BOM de material de curso. Lista en `evidencias/bom_tec/sin_texto.txt`.
- **OCR aplicado a 93 PDFs** (697 páginas): el OCR puede confundir caracteres y perder espacios; los conteos sobre esos textos son indicativos y el minero los marca con origen `ocr`.
- **2 audios transcritos con `whisper-small`** (`tools/bom_tec/transcribir_asr.py`, PyAV + Whisper en CPU): `ina.mp3` (15,47 min → 16 426 caracteres en 2 322 s) y `Clase 4.mp3` (80,5 min → 57 273 caracteres en 9 594 s). La calidad es irregular, con tramos en bucle: sirve como evidencia gruesa (multiplexor, interruptor, decodificador, cables, FPGA/HDL, sumador, contador), no para conteos finos. **42 videos (43,69 h) cancelados por el usuario.** El corpus ya incluye **3 transcripciones de clases** (S1 y S2 de Verificación Funcional) que sí se minaron. Los MP4 son válidos; el `ffmpeg` del toolchain no carga sus DLL fuera de MSYS2 en este shell (limitación del entorno, no del corpus).
- **39 `.ms14`**: partes extraídas con el importador nativo (39/39 archivos, 2 770/2 822 dispositivos mapeados); quedan **52 dispositivos no soportados** por terminales abiertos o secciones digitales incompletas (`evidencias/bom_tec/ms14_componentes.jsonl`).
- **Instaladores `.exe` e `.iso`** (Multisim, Proteus, Office): no se ejecutan ni se descomprimen aquí; solo se documentan.
- **Ruido en números de parte**: los patrones `74xx`, `LM`, `AD` también capturan números de página y designadores de esquemático (por ejemplo `PIC10001` de un plano Nexys, ya corregido en el patrón). El CSV clasifica la confianza (`alta` 17, `media` 50, `baja` 111, `ruido_probable` 431); la sección §8 está curada a mano.
- **Detección por palabras**: "resistencia" también significa la magnitud física, y "interruptor"/"switch" aparece en contextos genéricos. Los conteos sirven para priorizar, no para contar unidades.
- **07 Cursos de Servicio** está vacío en el Drive: 0 archivos.
- **6 archivos del inventario siguen sin copia local**, todos de `08 Software`; sus duplicados sí están en la raíz del corpus (NI Circuit Design Suite, Proteus, ISOs de Office, data.zip, License Activator).

---

## 13. Reproducibilidad

Desde la raíz del repositorio:

```powershell
D:\DevTools\Python311\python.exe tools\bom_tec\extraer_bom.py minar
D:\DevTools\Python311\python.exe tools\bom_tec\extraer_bom.py agregar
# opcional: OCR de los PDF escaneados que sigan sin texto
D:\DevTools\Python311\python.exe tools\bom_tec\ocr_bom.py --trabajadores 4
```

La primera corrida tardó **293 s** en frío (1 772 archivos, 8 trabajadores) y **~45 s** con caché. El OCR de 93 documentos (697 páginas) tardó **4 795 s** con 4 trabajadores. El léxico es editable en `tools/bom_tec/lexico_componentes.json`; al cambiarlo basta con repetir `minar` y `agregar`.

---

## 14. Cierre de integración

- **Archivos entregados**: `tools/bom_tec/extraer_bom.py` (minero), `tools/bom_tec/ocr_bom.py` (OCR), `tools/bom_tec/lexico_componentes.json` (léxico), este documento y las evidencias de `evidencias/bom_tec/`.
- **Consumidor**: este documento y la cola de trabajo del catálogo V4 (prioridades de modelado); las evidencias las consume cualquier revisión posterior del BOM.
- **Prueba**: corrida completa sobre 1 772 archivos con resultados en `evidencias/bom_tec/resumen.json` (155 familias, 609 números de parte, 93 PDF con OCR, 10 sin texto, 362 sin lectura).
- **Resultado**: CONFIRMED la extracción del corpus, el OCR del material de curso, las partes de los 39 circuitos Multisim, los 2 audios transcritos y la clasificación; PENDING la validación comercial de las referencias restantes. Los videos quedaron fuera por decisión del usuario.

### 14.1 Cobertura nativa C++23 integrada desde el BOM (2026-12-14)

Se implementaron en C++23 nativo (sin dependencias propietarias) y se conectaron a `build/lab_cli.exe`, `LabBridge`, servidor MCP en vivo/headless (`tools/lab_mcp_server.py`, `LiveControlServer.cpp`) y UI `Análisis → Avanzado` (`src/lab_3d/qml/TecAnalysisPanel.qml`) los siguientes ítems concretos priorizados del BOM:

- **Instrumentos de banco y portátiles (`src/physics/multidomain_advanced.cpp`):** galvanómetro de bobina móvil D'Arsonval acoplado mediante puente de Wheatstone resuelto con `lab::solveDC()` (`galvanometer`), multímetro manual `ANENG SZ08` (1 999 cuentas, 10 MΩ, error +11,07 % average-responding en onda cuadrada), multímetro automático `ANENG SZ02` (9 999 cuentas, True RMS), vatímetro de 4 terminales con pérdidas de inserción (`wattmeter`), frecuencímetro recíproco (`freq_counter`) y consola `NI ELVIS` con limitación de corriente (`ni_elvis`).
- **Digital, VHDL, FPGA e integrados concretos (`src/digital/vhdl_fpga.*`):** simulador VHDL IEEE 1076/1164 de 4 estados (`vhdl_eval`), tarjeta **Digilent Nexys 4 DDR (`XC7A100T-1CSG324C`)** con validación de pines XDC y STA, familias FPGA/CPLD (`artix7`, `spartan7`, `zynq7020`, `cyclone_iv`, `max10`, `arria10`, `ice40_hx8k`, `ecp5_85f`, `cpld_*`), **SN74LS384N** (multiplicador serie 8×1 en complemento a dos por algoritmo de Booth con marca explícita `isBoothMultiplierNotDff=1`), **CD40192B** (contador síncrono BCD ascendente/descendente), **74LS194A** (registro de desplazamiento universal bidireccional de 4 bits) y **2181AS** (display rojo de 7 segmentos cátodo común de 0,28", 8 pines, `Vf = 1,85 V`).
- **Microcontroladores y memoria (`src/mcu/multi_arch_cpus.*`):** núcleos ISA ejecutables reales para **PIC16F84A / PIC16F877A** (14 bits Mid-Range, 35 instrucciones, RAM por bancos, Timer0 ISR, carga Intel HEX `INHX8M`), **MSP430G2553** (16 bits Von Neumann + `LPM0`), **Intel 8051**, **MOS 6502**, perfiles STM32/Cortex-M/ESP32/RP2040/Arduino, filtro FIR Q15 (`dsp_q15`), almacenamiento por bloques LBA/CRC32 (`storage_nvme`/`sata`/`usb`) y jerarquía `mem_l1l2l3_vm`/`branch_pred`.
- **Sensores y módulos concretos (`src/physics/multidomain_advanced.cpp`, `src/physics/multidomain_expansion.cpp`):** **MPX5050DP** + ADS1115 (reportando explícitamente `educationalOnly=1, clinicallyValidated=0`), **HC-05** Bluetooth SPP, **RC522** RFID 13,56 MHz con BCC XOR, **DS1307** RTC BCD I2C `0x68`, **XBee** IEEE 802.15.4 API `0x7E`, sensores de llama/flex/vibración (`flame_flex_vib`), puente Kelvin de 4 hilos (`kelvin_4wire_shunt`), margen de cristal Pierce (`pierce_xtal_margin`) y perfiles de familias lógicas (`logic_family_profile`).
- **Verificación ejecutada:** `multiarch_bom_v4_tests` (`160 passed, 0 failed`), `mcp_server_tests` (`PASS`), `mcp_live_bridge_tests` (`PASS` contra `lab_3d.exe` con `143` herramientas en vivo), `validate_catalog_v4.py --spec-transition carrier-7-20261213 --cli build/lab_cli.exe --footprints` (`fails=0`, `459 generic_verified / 4 specified / 0 reference_verified`). Siguen pendientes la paridad comercial 13/13 por número de parte de fabricante (`0/463 reference_verified`) y las transcripciones de audio/video fuera del alcance actual.
