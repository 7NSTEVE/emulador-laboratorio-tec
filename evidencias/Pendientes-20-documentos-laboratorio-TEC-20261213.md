# Qué falta en los 20 documentos del laboratorio TEC

Corte del 13 de diciembre de 2026, noche de Costa Rica. Árbol único: **D:\Proyectos\Emulador Electrónica**. «Probado» significa que hay un resultado concreto; «integrado en código» no significa compilado; «propuesta» no cuenta como implementada. El inventario no vuelve a ejecutar CTest, las máquinas virtuales, ni los escaneos de discos.

## Primero: qué afecta más al uso real

1. **Autoarmado 2D → 3D.** La app anterior ensayó cuatro dibujos desde cero (64 comprobaciones en la prueba Qt). El puente de Wheatstone de cinco resistencias se aplicó al código canónico a las 23:35; al iniciar este cotejo faltaba compilarlo y comprobarlo en Qt. No hay autoarmado general de LED, DIP, ramas arbitrarias, ni equivalencia y recuperación certificadas para todo un proyecto. La guarda de terminal omitido, la colisión GND/0 al reimportar y Deshacer al mover una pieza siguen pendientes de integración.
2. **Medir bien.** El cursor Math de P8 usa la escala equivocada en los casos comprobados; el lector puede tratar Math apagado como medición válida, y el producto CH1×CH2 necesita V² de extremo a extremo. También falta propagar correctamente pasos MNA no convergentes, sin confirmar daños provisionales ni dar un aprobado falso. En P1, medir una rama y no la corriente total todavía puede satisfacer las tolerancias reconstruidas.
3. **Paneles y prácticas.** Hay instrumentos y prácticas utilizables, pero no validación completa por manual, hardware y procedimiento. La corrida del 13 por la noche obtuvo **68/72** (SymPy, MCP MCU/VHDL/BOM, arranque del servicio GDS y foco de ventana son los cuatro fallos); los ensayos posteriores seleccionados no sustituyen esa corrida.
4. **Fotorrealismo y catálogo.** El corte reciente muestra **459/463 filas con algún caso genérico, 4 especificadas y 0 con paridad por referencia exacta**. En el maestro de 49 fichas faltan **30 capas en 12 fichas**. Ni las 459 filas ni una bandera visual demuestran exactitud comercial. Hay que cerrar un instrumento o pieza por vez con dimensiones, vistas, conexiones, comportamiento y una prueba desde la app.

## Auditoría por documento

### 1. AUDIT_BASELINE_2026-12.md
- **L66–85 y L91–110:** acta inicial e hito posterior, no plan operativo vigente. Montaje manual, patillas levantadas, ngspice, SPICE y casos analíticos de RC/divisor/diodo ya tienen evidencia; no se deben reconstruir desde cero.
- **Pendiente:** sincronización 2D/3D general y sin pérdidas (más allá del subconjunto y los 64 checks existentes); paridad de mediciones, conectores y controles según manuales; daños avanzados y persistencia/restauración por tipo, no solo fusible y ejemplos; biblioteca/encapsulados/huellas de forma específica; firmware y periféricos Arduino fuera del subconjunto respaldado y cobertura de sensores/actuadores; diez prácticas guionadas y completables de inicio a fin desde mesa vacía, con fallos y mediciones validados; prueba de ratón y teclado externo con foco estable; repetición limpia del producto distribuible y auditoría independiente.
- **No confundir:** existe portable probado y exportación KiCad posterior; «instalador final» y auditoría independiente siguen sin quedar acreditados por el portable. Git local no demuestra respaldo remoto. Un benchmark en la RX no basta para las laptops objetivo.

### 2. Auditoria-codigo-desconectado.md
- **L14–40 vs L63–84:** el catálogo maestro ya consume CMake/CLI/Qt; waveform_stats, selección TEC, knob push GDS, breakpoints RISC-V, parte del I/O AVR y varias exportaciones ya tienen consumidor. R9 endpoint se rescató; KiCad/NTC históricos y SQLite viejo tienen equivalentes de producto. El empaquetado de tec_v3 está documentado en un corte posterior: no es una omisión universal.
- **Pendiente:** cotejar aserciones no equivalentes de R10 (oráculo TEC y evidencia de firmware), del conjunto QA antiguo (HOLD/GPE/Hantek/disparo/XY/AC/temporización), y casos diferenciales de pantallas/despacho/F3D/pruebas de Planes Drive. Rastrear funciones que aún solo aparecen definidas o llamadas por pruebas, como generadores DSP o lecturas AVR concretas, antes de conectarlas o descartarlas. Revalidar que los consumidores se ejercen por la entrada real y que la versión portable usada corresponde a la que los incluye.
- **No hacer:** importar las 791 rutas candidatas como «funciones faltantes», duplicar SQLite/motores o reactivar Electron/Unity para cubrir nombres repetidos. No tomar los callbacks que el escaneo no reconoce por código muerto.

### 3. BOM-Recursos-Drive-TEC.md
- **L13–20, L487–510, L576–620, L731–741 y L767–775:** 1.772 archivos minados, 155 familias encontradas y 609 candidatos a números de parte; unos son ruido. 93 PDF de curso con OCR. Los 39 MS14 se pudieron inspeccionar; 2.770/2.822 dispositivos mapeados, **52 sin soporte**, no 52 proyectos. Falta resolver pines abiertos y secciones digitales incompletas caso por caso y contrastar tensiones/corrientes de redes reales.
- **Pendiente de datos:** depurar números de parte, terminar cotejo comercial no cubierto por la muestra de §10.4, confirmar modelos/manuales/fotos y evidencia física de cada pieza que se priorice. Los libros escaneados fuera de alcance, 362 archivos no textuales, video y el audio largo no se vuelven “sin componentes” por falta de lectura. No relanzar el lote de 42 videos cancelado según PROGRESS L408 sin nueva orden; el audio corto ya se transcribió con calidad parcial. El área 07 está vacía; seis copias de Software faltan en su ubicación, con duplicados en la raíz: no bloquean el emulador.
- **Pendiente visual dedicado (L582):** VNA, analizador de espectro y lógico, vatímetro, frecuencímetro, LCR, trazador I–V, multímetros ANENG, TRMS 33-942/péndulo, PLC S7, FV, Nexys 4 DDR, HC-05, NEO-6M, RC522, PIR, RTC, XBee, MPX5050DP/ADS1115, display 2181AS. Tener modelo numérico no sustituye malla, panel ni controles. §9.3 lista catorce familias paramétricas: shunts; cristal/SAW; Schottky; RF/opto; JFET; comparación/instrumentación/audio; reguladores; PLL/DDS/multiplicador; MCU/FPGA; memorias; instrumentos avanzados; PCB/reparación; VLSI; CAD/disipadores. Varios subcasos ya calculan (incluido galvanómetro de §14.1, que contradice L619), pero falta paridad integral por pieza y variante.
- **No es lista de compras:** no se verificaron existencias del TEC ni se necesitan ejecutar instaladores o duplicados de Software.

### 4. Búsqueda_Cátedras_QG_CDI_MG.md
- **L3–7, L95, L527, L1708–2206:** inventario por nombre, no búsqueda dentro de documentos: 27.395 coincidencias brutas, 9.187 tras filtros. 85 entradas QG, 429 CDI, 1.178 MG; incluye carpetas, duplicados y ruido.
- **Pendiente documental, no del ejecutable:** validar encabezados/códigos y tipo de material, separar Química General I de Química Básica/laboratorio, CDI de coincidencias por «integral», MG acrónimo no académico, material de otras cátedras y rutas de papelera. Desduplicar por contenido cuando se tenga permiso para leerlo, inventariar fechas/semestres/sources faltantes y confirmar disponibilidad de copias sincronizadas. No concluir que existe un examen a partir del nombre.

### 5. Búsqueda_Cátedras_QG_CDI_MG_parcial_CE.md
- **L3–7, L119, L550, L1687–2180:** la foto previa dice C:, D: y E: pese a «parcial_CE» en el nombre; 27.344 coincidencias brutas y 9.140 filtradas, con 109 QG, 428 CDI y 1.134 MG. Los recuentos difieren; no sumarlos al informe más reciente.
- **Pendiente:** comparar rutas únicas entre ambos cortes, revisar recuperables y reclasificadas, y conciliar exclusiones y duplicados. Conservar como registro previo, no relanzar un barrido de todo el equipo ni mezclarlo con los pendientes de ingeniería.

### 6. Cierre-de-integracion.md
- **L3–8 y L10–33:** es un procedimiento, no un backlog. Falta cerrar cada entrega vigente con inventario de archivos, consumidor real, resultado y huella del binario, artefactos y estado de lo no probado. Pasar la compuerta de fuentes no sustituye accionar el control desde la GUI/CLI/MCP.
- **Aplicado a este corte:** identificar archivos nuevos no rastreados y el delta útil; compilar/practicar Wheatstone en el árbol único antes de declararlo operativo; comprobar paquete por separado y pruebas directas QML cuando correspondan. Capturas y scripts manuales no son funciones de arranque. No publicar ni recuperar copias antiguas en bloque.

### 7. GDS1000B_FIRMWARE_VM_STATUS.md
- **L5–16, L20–31, L35–58:** hay evidencia histórica de Linux y binario ARM V1.32 oficiales sin modificar, con FPGA/ADC/DMA/FRAM/LCD modelados, configuración de modelo y puente opt-in desde Windows/WSL. No es prueba de un osciloscopio físico ni el backend por defecto.
- **Pendiente:** reproducir arranque/cierre y controles con la versión actual sin depender del estado de WSL; resolver readiness/timeout del daemon (en CTest reciente no estuvo listo en 40 s); comprobar reconexión y cierre limpio; verificar que Sync/Screen, botones, perillas y lecturas atraviesen el puente vivo, no solo servidor mock; medir contra unidad física. Los ejemplos de Lab 8/10 anteriores y el mock no sustituyen esta regresión. Mantener el firmware fuera de la distribución del laboratorio conforme al alcance actual.

### 8. GDS1202B_PARITY_MATRIX.md
- **L3–8, L134–178:** 15 raíces/83 nodos/439 aristas y medidas SCPI son evidencia de software. De 64 controles clasificados, 49 confirmados en esa ronda, 8 no disponibles para el 1202B y 7 hardware-only; no inventar funciones de otros modelos.
- **Pendiente:** repetir contra VM viva estable, demostrar que entradas externas alteren estado real, corregir la diferencia de fase y aclarar ocho pares sin dato (auditoría estricta 207 dentro de tolerancia, 1 fuera y 8 incomparables, no 216 iguales). Cotejar 36 mediciones, atenuación/carga, contador de disparo vs frecuencia de traza, Math/cursores, exportación y carátula contra unidad física. La prueba de foco/entrada de Windows y el arranque GDS no quedaron verdes en 68/72. Las cifras históricas 16/16 y 25/25 no se trasladan automáticamente al binario nuevo.

### 9. HISTORICAL_RESCUE_AUDIT.md
- **L11–18:** rescatar solo deltas que no estén ya en el único proyecto: checklist de mandos y recetas de prácticas, y equivalencia de las seis mallas KiCad (R axial, dos capacitores, DO41, LED y Bourns 3386) contra las piezas que la aplicación renderiza hoy. LM3914 ya tiene trabajo nativo; falta cotejar contra el legado/datasheet las funciones no demostradas: punto/barra, protección y límites, térmica/caída y Proyecto 1 con recorrido de principio a fin. No resucitar FastAPI, segundo motor ni duplicado de GDS.
- **L20–25:** «sin remoto» es histórico; hoy existe origin. Eso no prueba que todos los cambios estén publicados o que haya autenticación válida. Verificación de remoto, commits y audiencia solo si procede; nada de subir históricos/firmware/recursos privados.

### 10. PLAN_V3_INTEROPERABILITY_MATRIX.md
- **L88–112:** rebasar las 21 filas con el binario y las pruebas vigentes, por versión y dirección de intercambio. No volver a declarar como ausentes SLX con workspace recuperado, AVR SPI/EEPROM/PCINT, los ensayos KiCad/MAT5, .asy/.raw y Touchstone ya cubiertos; sobreviven brechas de alcance por dialecto.
- **Pendiente por grupos:** (i) Multisim: terminales conocidos y redes reales, fuentes/controladores desconocidos, sin inventar mapeos; Proteus: recuperar pines/relojes/controles, comparar contra export de origen; SPICE/LTspice: modelos dialectales y parámetros, análisis y roundtrip no ensayados, reportar pérdidas; (ii) Simulink/MATLAB: ampliar bloques/solver/MLX/toolboxes y distinguir SymPy del modelo SLX; Octave/SciPy como oráculos con unidades, no equivalencia universal; (iii) HDL/FPGA/MCU: eventos/temporización, periferia/memorias y cosimulación reales por dispositivo; (iv) KiCad/Fusion/3D: edición paramétrica, más huellas y verificación de red/DRC al reimportar; (v) ejecución C/C++ de origen aislada, documentos y media solo en lo que agrega trazabilidad. No se exige construir una suite Office ni un reproductor. Los cuatro fallos actuales requieren repetir solo los casos afectados tras corregirlos.

### 11. PLAN_V4_MASTER_CATALOG_SPEC.md
- **§§1–3 (L11–78):** corregir resúmenes de épocas distintas (27/32 cursos y 409/459 filas genéricas); no mezclar 49 fichas nativas, 47 materiales, 19 laboratorios, 32 códigos/agrupadores y 463 filas de expansión. Faltan 30 banderas del maestro y certificación de referencias exactas; inventario por ficha al final. Los 59 vínculos oficiales y 111 vínculos curso–familia son conteos distintos.
- **§4.1–4.2:** de casos de potencia, temperatura, parásitos y averías a pruebas por cápsula/condición y fallos reproducibles en el circuito interactivo. Cable redondo no modela retorno/proximidad/aislante ni cambia los jumpers ideales. Ampliar transitorios de integrados, raíces alternativas TL081 y comportamiento de pasos MNA fallidos; las comparaciones DC no prueban transitorio. No afirmar que 14 tipos de fallo son 14 reparaciones 3D.
- **§4.3–4.4:** extender los solvers acotados que se quieran convertir en función de producto: EM carga distribuida y geometrías no demostradas, neutro flotante, distintos regímenes/cargas de potencia, PLC/IEC más allá de los bloques ensayados, CAD abierto y electromagnetismo general, TCAD/GDSII interoperable (archivo abierto y cotejado en otro lector, no solo ida y vuelta en memoria), PDK/LVS no general, RF IC no acreditado con modelo comercial a transistores; ampliar ISA y periféricos cuando se solicite, no confundir con una CPU completa. ECG es educativo, no clínico.
- **§§5–9 y L252–256:** terminar paridad entre entradas reales y corregir los cuatro fallos vigentes; validar ratón externo, osciloscopio físico, métricas visuales y ajuste de herramientas/modelos genéricos. Hay un caso de taller para cada una de 16 herramientas en placa didáctica, no protocolo arbitrario de reparación del banco. Revalidar el portable que resulte del siguiente corte (el empaquetado anterior no incluye automáticamente cambios recientes). Faltan trazabilidad individual en las 463 filas y comprobaciones fotográficas, dimensionales y eléctricas por variante.

### 12. Plan-rediseño-visual.md
- **L5–26, L36–177 y L220–239:** hay 117 criterios: 27 marcados, 90 sin marcar. No son 90 carencias confirmadas: hay avances parciales posteriores. Falta actualizar el checklist con capturas del binario, criterio de aceptación y SHA de recursos. Ver **Anexo A** para cada ítem sin marcar, agrupado sin omisiones.
- **Prioridad funcional:** impedir oclusiones y recortes de paneles, contraste/legibilidad/escalado/teclado, y completar la edición y vínculo 2D/3D; después comparar materiales, carcasa, lentes, tornillos/caras laterales y cables con referencias reales. «Esquemático negro» mitigado, no se reprodujo el fallo original; informe imprimible comprobado en CLI, no botón 3D. Etiquetas Math/V² validadas en casos previos no absuelven el error de cursor P8 ni el CSV crudo.

### 13. TEC-Catalogo-Verificacion-Dominios.md
- **L25–36:** a su corte, cuatro secciones aún sin paridad integral: laboratorios 18/18 acotados; software 14/18 (4 sin piloto); prácticas/cursos 22/25 (3 sin piloto); requisitos 4/15 (11 por comprobar a esa fecha). Actualizar esos recuentos con las 459 genéricas de la expansión; no extrapolar los números de la tabla a la edición nueva.
- **L36–51:** faltan 30 capas en 12 fichas; conservar transición exacta de siete visual3d y comprobar imágenes por separado. Multisim/Proteus/Fusion siguen limitados; la recuperación de variables de los tres SLX **ya se hizo**, así que esta tabla está desactualizada ahí. Lo que falta es validación de más proyectos, sin confundir cobertura con cursor del catálogo o asociación didáctica con inventario oficial.
- **L53:** no hay acreditación de FPGA industrial, PLC total, EM general, flujo de chips completo ni uso arbitrario del banco 3D. El caso biomédico no es clínico.

### 14. TEC-Expansion-Catalogo-Maestro.md
- **L18–45, L103–108:** el inventario conserva 463 filas y 53 enunciados adicionales (15 contexto, 34 parciales, 4 solo especificados a ese corte). §103–108 es más reciente: **459 genéricas, 0 parciales en el recuento de filas, 4 especificadas, 0 de referencia**. Las cuatro filas son requisitos **5, 9, 14 y 15 de §27**; 74HCT y Sn60Pb40 siguen enunciados sin referencia verificada. No sumar las 53 notas a las 463 como piezas ni los tipos de estado entre poblaciones.
- **Pendiente:** las 13 capas por referencia/fabricante; fabricación y reparación en circuitos arbitrarios fuera de la placa didáctica; síntesis/bitstreams de FPGA; malla NURBS adaptativa; EM general; paneles y mallas calibrados; importación de proyectos multifichero y paridad nodo a nodo. De 47 materiales, cuatro aún solo se comparan como datos en el ensayo descrito (flux, IPA, adhesivos agrupados y electrolito); no confundir calor sensible con fusión/proceso ni una muestra genérica con aleación exacta. La compuerta estricta debe seguir rechazando el cierre mientras falte evidencia.

### 15. TEC-Fotorrealismo-Laboratorio.md
- **L8–46, L170–211 y L246–359:** cuatro equipos con frente/dorso/controles y componentes de prueba no bastan para exactitud del banco. Terminar concordancia por modelo y variante, vista de cada cara sin recorte, referencia de escala y acabado, mallas/PBR/textos/vidrio, encajes y contacto metálico, profundidad y lectura de la protoboard, cableado con terminales reales y sin intersecciones. Etiqueta posterior Hantek sin confirmar; foto GPE de producto no es foto del TEC. En el inventario de la corrida nueva, **47/49 familias aparecen como cobertura parcial** y 2 como nodos de escena; las 254 mallas y 62 activos no son 254 componentes completos.
- **Montajes:** potenciómetro de panel P4/P9; LM3914 con V+/MODE y diez LED; batería del Proyecto 1 con bornes y puntas; L298N con motor y cuatro servos; contador Gray. Verificar también diodos/capacitores/sondas según guía concreta, polaridad y bandas; quedan discrepancias visibles como patilla de R1 que atraviesa otro resistor de P4 y distinción de tolerancia. Hay 1.764 cavidades nuevas respaldadas por análisis del activo, pero no las declaro fieles en todas las vistas/activos instalados sin prueba correspondiente. Pinza/fusible GDM y ocho encapsulados añadidos son casos acotados, no el banco entero.
- **Rendimiento L46–134, L212–238 y L316–345:** repetir perfiles comparables 720p/1080p/1440p, misma escena y acciones, p50/p95/frame pacing, RAM/VRAM y CPU separadas, varias corridas en Iris Xe y laptops U reales. Revisar retardo al abrir panel y oclusiones. Hacer la comparación A/B del giro de perilla separando solver, pantallas y mallas (L233–237). No confundir una mediana fluida con cuadros lentos, ni memoria compartida con consumo duplicado.

### 16. TEC-KiCad-Huellas-Por-Instancia.md
- **L3–38:** se selecciona huella por instancia sin cambiar conectividad; actualizar el documento inicial de dos capas y ejemplos, porque hay evidencia posterior de 22 asociaciones, ERC 5/5 y DRC 2/2 con PCB de cuatro capas. Contar asociaciones, no geometrías diferentes por nombre.
- **Pendiente:** decidir y probar el remapeo A/K para D, ZENER y LED (el pad 1 de ciertas huellas es K, no A); más encapsulados/huellas por parte y pines; ida/vuelta red, cambios por instancia, geometría y DRC por variante. PCB de referencia aprobado no implica autoruteo general ni fabricación certificada. No automatizar la huella donde el pinout es incierto.

### 17. TEC-Simulink-Workspace-Original.md
- **L3–18:** la brecha específica de tres workspaces sí se cerró; las matrices salen de sus SLX, no de equivalentes fabricados. Evidencia reciente: nueve SLX contra SciPy, error máximo 0,0507 % reportado, y observador con 301 muestras. Actualizar las advertencias desfasadas de matriz, dominios y piloto.
- **Pendiente más allá de este documento:** cubrir nuevos modelos y espacios, entradas no literales, callbacks/bloques/solvers/toolboxes y comparación en la aplicación de origen cuando se requiera paridad. No ejecutar scripts del archivo para leer números. El fallo intermitente SymPy pertenece a otro puente; no invalida por sí solo este resultado.

### 18. TEC-v3-Especificacion.md
- **L15, L29–63:** H0 tiene inventario y descompresión trazables; no sumar miembros de dos alcances diferentes como si fueran faltantes. H1 necesita grafos recuperados y prueba de edición/relectura por archivo; H2–H4 necesitan oráculos, perturbaciones controladas, comparación de salidas/unidades/pérdidas por formato y flujos representativos de CAD, temporización, materiales multimedia/documentos.
- **Pendiente de aceptación:** rastrear cada dato/elemento de origen a IR y de IR al formato destino, documentar explícitamente lo descartado y no prometer equivalencia para un archivo solo por poder abrirlo. Los hitos propuestos no son funciones ya comprometidas para cualquier formato.

### 19. TEC-v3-Uso.md
- **L11–71:** manual, no plan. Falta volver a cotejar ejemplos y salidas con el portable de la revisión, errores/limitaciones y comandos realmente incluidos. TEC JSON no reescribe MS14/PDS; resolver DC Python y AC son subconjuntos; una curva de S11 de un puerto no cubre todo Touchstone; inventario Fritzing no implica montaje eléctrico. No añadir motores paralelos para que el manual diga “soportado”.
- **Correcciones respaldadas por casos:** Math apagada interpretada como 1.200 ceros, unidad de producto V² y redes JSON/.cir que cambian al normalizar GND/0. Exigir que una comparación rechace o declare los datos inválidos y que el roundtrip no esconda conexiones nuevas.

### 20. TEC-v3-Verificacion-Piloto.md
- **L20–25 y L90–112:** sigue faltando la netlist de Proteus de origen y cotejo de 323 pares inferidos, 19 controles y 3 relojes sin fuente en modo estricto. No sumarlos a los 18+6 pines no asignados que observó otro ensayo nativo: son unidades distintas. MS14: resolver 52 dispositivos sin inventar redes; solo algunas simulaciones y subconjuntos de origen se compararon.
- **Pendiente:** editar y reimportar cuerpos/restricciones F3D verificables, ampliar cobertura documental si se pretende agotar los 1.223 archivos (68 muestreados en ese informe); renovar huellas y cotejo contra el Release utilizado en casa. Los tres SLX de L92 ya se recuperaron. La suite nueva de interoperabilidad registró 448 casos con 3 omitidos: no son 448 ejecutados sin omisión ni equivalencia física total.

## Anexo A. Los 90 criterios visuales sin marcar en el documento

Lista de trabajo del plan, no afirmación de que ninguna función exista. Las comprobaciones parciales se explican en los documentos 12 y 15.


### 1. Motor gráfico y ambiente
- 001. Iluminación físicamente fundamentada (L40)
- 002. Sombras de contacto realistas (L41)
- 003. Oclusión ambiental (L42)
- 004. Reflejos físicamente coherentes (L43)
- 005. Materiales PBR (L44)
- 008. Bordes geométricos detallados (L47)
- 009. Texturas de alta resolución (L48)
- 010. Antialiasing (L49)
- 011. Laboratorio físico completo (L50)
- 012. Mesa con estructura y soportes realistas (L51)
- 013. Entorno basado en fotografías reales del TEC (L52)

### 2. Instrumentos electrónicos 3D
- 016. Conectores posteriores según referencias reales (L58)
- 020. Etiquetas de identificación y seguridad (L62)
- 021. Perillas con estrías realistas (L63)
- 022. Botones con animaciones físicas (L64)
- 023. Carcasas con materiales diferenciados (L65)
- 024. Vidrio de las pantallas (L66)
- 025. Iluminación de indicadores (L67)
- 026. Fidelidad dimensional (L68)
- 027. Patas y soportes (L69)
- 028. Conectores BNC detallados (L70)
- 029. Bornes banana detallados (L71)
- 030. Revisión visual completa en 360 grados (L72)

### 3. Protoboard y componentes
- 031. Orificios con profundidad y contactos metálicos (L76)
- 032. Separación entre filas y rieles (L77)
- 033. Numeración legible en 2D y 3D (L78)
- 034. Visualización de conexiones internas (L79)
- 035. Modo de inspección de nodos (L80)
- 036. Modelos de componentes por encapsulado real (L81)
- 037. Polaridad visible de los diodos (L82)
- 038. Polaridad visible de capacitores (L83)
- 039. Bandas de resistencias verificadas (L84)
- 040. Pines y terminales de circuitos integrados (L85)
- 041. LED con iluminación convincente (L86)
- 042. Selector visual de componentes (L87)
- 043. Búsqueda por referencia y fabricante (L88)
- 044. Edición de valores directamente sobre componentes (L89)
- 045. Prevención de solapamientos (L90)
- 046. Modo de inspección sin cables obstructivos (L91)

### 4. Cables y conexiones
- 047. Curvatura físicamente convincente (L95)
- 048. Gravedad y caída natural (L96)
- 049. Colisiones con instrumentos (L97)
- 050. Colisiones con componentes (L98)
- 051. Longitudes ajustables (L99)
- 052. Conectores desmontables (L100)
- 053. Puntas de osciloscopio realistas (L101)
- 054. Pinzas de cocodrilo (L102)
- 055. Cables coaxiales (L103)
- 057. Reubicación de cables (L105)
- 058. Prevención de intersecciones visuales (L106)
- 059. Vista de continuidad eléctrica (L107)

### 5. Interfaz y navegación
- 062. Paneles acoplables (L113)
- 063. Paneles redimensionables (L114)
- 064. Paneles que no oculten instrumentos (L115)
- 065. Modo oscuro integral (L116)
- 066. Tipografía consistente (L117)
- 067. Iconografía profesional (L118)
- 068. Unificación del idioma (L119)
- 069. Atajos de teclado configurables (L120)
- 070. Cámara libre (L121)
- 071. Colisiones de cámara (L122)
- 072. Vista ortográfica (L123)
- 074. Zoom sobre componentes (L125)
- 075. Encuadre automático según paneles abiertos (L126)
- 076. Modo pantalla completa (L127)
- 078. Escalado DPI (L129)
- 079. Accesibilidad y navegación por teclado (L130)

### 6. Simulación 2D y esquemáticos
- 081. Representación reconocible de topologías eléctricas (L135)
- 082. Editor esquemático ampliable (L136)
- 083. Zoom y desplazamiento (L137)
- 084. Etiquetas sin solapamientos (L138)
- 085. Correspondencia visual 2D y 3D (L139)
- 086. Resaltado de nodos (L140)
- 087. Gráficas profesionales (L141)
- 092. Exportaciones verificadas mediante reimportación (L146)

### 7. Arduino e IA
- 097. Editor de código integrado (L154)
- 098. Monitor serial profesional (L155)
- 100. Depuración de ejecución (L157)
- 101. Interfaz conversacional de IA (L158)
- 102. Historial de operaciones del agente (L159)
- 103. Visualización de cambios ejecutados (L160)
- 104. Cancelación de operaciones (L161)
- 105. Configuración de proveedores separada del área de trabajo (L162)

### 8. Experiencia educativa TEC
- 106. Instructivos integrados y ampliables (L166)
- 107. Modo aprendizaje paso a paso (L167)
- 108. Modo examen (L168)
- 109. Modo experimentación libre (L169)
- 110. Explicación de errores de conexión (L170)
- 116. Simulación de fallas físicas (L176)
- 117. Prácticas guiadas sin revelar inmediatamente la solución (L177)

## Anexo B. Las 30 capas que faltan en las 49 fichas maestras

Esto es distinto de las 463 filas de expansión y de una verificación comercial.

| Ficha | Capas negativas |
|---|---|
| ic_pll_dds_mux_ad633 | Térmica/mecánica |
| cpu_riscv_rv32im | Térmica/mecánica, parásitos, averías |
| mcu_stm32_esp32_rp2040_pic_fpga | Térmica/mecánica, parásitos, averías |
| mem_eeprom_sram_flash_dram | Térmica/mecánica, parásitos, averías |
| inst_advanced_vna_spec_logic_fluke | Huella, térmica/mecánica, parásitos, averías |
| disp_lcd_oled_tft_7seg_ws2812 | Parásitos |
| rf_telecom_em_2d | Térmica/mecánica |
| ctrl_robotics_plc_trms | Huella, térmica/mecánica, parásitos |
| vlsi_cmos_pdk_stdcell | Huella, térmica/mecánica |
| bio_ecg_ppg_educational | Térmica/mecánica |
| cad_enclosure_f3d_stl | Eléctrica, parásitos, averías |
| phys_general_ii_iii_bench | Encapsulado, huella, térmica/mecánica, parásitos, averías |

**Orden recomendado:** 1) ensamblar y validar Wheatstone en la app; 2) corregir terminales y Deshacer, y la validez de mediciones MNA/Math; 3) completar procedimientos de prácticas con el instrumental canónico; 4) cerrar fotorrealismo de una familia prioritaria a la vez; 5) ampliar interoperabilidad y catálogo con una prueba observable por referencia, sin reabrir corridas completas en paralelo.

## Evidencia reciente utilizada

- Corrida general y cuatro fallos: D:\Proyectos\Emulador Electrónica\evidencias\expansion_tec\plan_v4_persistente\motores\ctest_trazabilidad_2249\consola-224951.txt.
- Auditoría de huellas: D:\Proyectos\Emulador Electrónica\evidencias\expansion_tec\plan_v4_persistente\motores\ctest_trazabilidad_2249\TRAZABILIDAD-CTEST-2249.md.
- Estado de Wheatstone: D:\Proyectos\Emulador Electrónica\evidencias\expansion_tec\plan_v4_persistente\taller\topologia-no-serie-paralelo\integracion-canonica-20261213\estado.txt.
- P8 Math: D:\Proyectos\Emulador Electrónica\evidencias\expansion_tec\plan_v4_persistente\practicas\p8-cursores-math\P8-CURSORES-MATH.md.
- P1 corriente total: D:\Proyectos\Emulador Electrónica\evidencias\expansion_tec\plan_v4_persistente\practicas\p1-corriente-fuente\P1-corriente-fuente.md.
- También se cotejaron D:\Proyectos\Emulador Electrónica\PROGRESS.md y D:\Proyectos\Emulador Electrónica\TEST_RESULTS.md. Las referencias de línea corresponden a este corte, no a revisiones futuras.
