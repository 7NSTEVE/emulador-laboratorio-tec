# Rediseño visual y funcional del laboratorio

**Alcance.** Actualizar la mesa 3D y la consola 2D sin sustituir el motor eléctrico, el firmware disponible, las integraciones o las prácticas. Trabajar en este árbol, sin reactivar los dos planes anteriores. Las cifras de acabado de la auditoría son opiniones; no serán criterios de aceptación.

## 1. Reproducir y fijar línea base

- Cotejar las 20 capturas informadas con los archivos de evidencia. Registrar por separado observación visual, defecto reproducible y propuesta. Conservar antes/después, versión, resolución y estado de simulación.
- Repetir inicio del esquemático en procesos independientes; probar vuelta completa con paneles y verificar que no se oculten display y botones. Registrar rendimiento base comparable a 1080p y 1440p.
- Reproducir etiqueta de práctica/preset, voltaje de la tabla, terminación del generador y criterio de rizado. Separar lectura medida, parámetro nominal, norma de aceptación y cálculo de desviación.

## 2. Corregir lo que impide operar y aprender

- Mantener el circuito activo identificado; mostrar magnitudes y unidades correctas, rotular canales y no confundir desvío frente a valor teórico con cumplimiento de un límite.
- Mantener un esquema visible y navegable cuando se abra y reabra; dejar un estado vacío explícito cuando no haya componentes.
- En 3D, centrar el área útil al abrir paneles y eliminar oclusiones de cámara. Mantener acceso a todos los instrumentos y a sus controles físicos. En 2D, mejorar jerarquía, legibilidad de protoboard y componentes, etiquetas y rutas de conexiones. Verificar modos claro y oscuro y revisar control por teclado y escalado.

## 3. Afinar escena, componentes y equipos

- Corregir artefactos, apoyos, luz, sombras, reflejos y materiales con capturas de referencia. Inspeccionar frente, lados, parte posterior y superior de cada equipo. Distinguir detalle respaldado por fotos de aproximaciones.
- Mejorar rotulado, lectura de polaridad, encapsulados y contactos. Dar opciones para inspeccionar conexiones sin oclusión, preservando nodos, puntos de interacción y conectividad. Verificar protoboard, puntas, LM3914 y Arduino en prácticas reales.
- Evaluar por separado funcionalidades nuevas propuestas de Arduino, IA y experiencia educativa. No usar un control decorativo como prueba de operatividad ni agregar una capacidad no verificada a la lista de funciones terminadas.

## 4. Integrar y cerrar con evidencia

- Compilar ambos ejecutables del árbol actual. Correr CTest, pruebas de motor e integraciones, interacciones reales, capturas comparables y evaluación de rendimiento. Informar las pruebas que no pudieron ejecutarse sin equipararlas a éxito.
- Matriz de entrega: hallazgo, corrección, prueba, evidencia y estado: CONFIRMED, FAILED, PENDING o BLOCKED. Conservar funciones y mostrar explícitamente lo que siga pendiente; no declarar fotorealismo ni paridad por una compilación aprobada.

## Línea base comprobada

- 20 PNG originales; se contrastaron directamente la escena trasera gris (13), el esquema vacío y el repintado posterior (09 y 19), la oclusión en práctica (06/07), la iluminación del modo oscuro (17) y el posterior liso del GDS (20). Las dos capturas del esquema no coinciden en selección: por sí solas no demuestran una causa ni intermitencia aleatoria.
- La consola 2D reproduce el preset incorrecto al entrar por el identificador de Lab 10. La fila RL mezcla una tensión de punto de operación de 0 V y una corriente RMS de 6,512 mA sin marcar la diferencia.
- HighZ en el generador y una carga física externa de 50 Ω pueden coexistir. El rizado de 0,188 Vpp satisface un límite de 0,30 Vpp pese a superar la referencia teórica de 0,05 Vpp. En ambos casos, el problema que se corrige es de etiquetado y lectura, no de las ecuaciones.

## Matriz de alcance de la auditoría

[Cotejo de los 117 criterios](../evidencias/expansion_tec/plan_v4_20261213/fotorrealismo-v4/auditoria-visual-117.md) · [Datos de mallas, texturas y encaje](../evidencias/expansion_tec/plan_v4_20261213/fotorrealismo-v4/auditoria-visual-activos.json). El corte del 14 de diciembre de 2026 suma 3 marcas respaldadas por pruebas GPU/Qt directas (`025`, `041`, `116` -> **30/117** marcadas; **87/117** siguen abiertas). Separa mediciones de activos, ejecuciones anteriores y pruebas faltantes; no mide el fotorrealismo como porcentaje.

Las 117 entradas son propuestas de intervención, no 117 fallos reproducidos. Marcar cada una solo con evidencia; una capacidad ya existente no cuenta como mejora nueva.

### 1. Motor gráfico y ambiente

- [ ] 001. Iluminación físicamente fundamentada
- [ ] 002. Sombras de contacto realistas
- [ ] 003. Oclusión ambiental
- [ ] 004. Reflejos físicamente coherentes
- [ ] 005. Materiales PBR
- [x] 006. Corrección de artefactos en superficies superpuestas — Rejillas GDS: fondo separado 2,5 mm; inspección visual sin interferencia observada.
- [x] 007. Suavizado de normales — Carcasas actualizadas; ver tomas individuales y modelador reproducible.
- [ ] 008. Bordes geométricos detallados
- [ ] 009. Texturas de alta resolución
- [ ] 010. Antialiasing
- [ ] 011. Laboratorio físico completo
- [ ] 012. Mesa con estructura y soportes realistas
- [ ] 013. Entorno basado en fotografías reales del TEC
- [x] 014. Corrección del papel suspendido sobre el borde — Papel apoyado, con margen verificado de 64,2 mm al canto.

### 2. Instrumentos electrónicos 3D

- [x] 015. Reconstrucción de las partes traseras — Cuatro traseras en el GLB activo y visibles en la órbita de mesa. Algunos primeros planos laterales aún se recortan.
- [ ] 016. Conectores posteriores según referencias reales
- [x] 017. Entradas de alimentación — Entrada de alimentación posterior incorporada según referencias en los cuatro modelos.
- [x] 018. Rejillas de ventilación — Rejillas con fondo separado, verificadas en captura real.
- [x] 019. Tornillos y ensamblajes — Tornillos y ensamblajes posteriores añadidos según referencia; no pretende ser despiece.
- [ ] 020. Etiquetas de identificación y seguridad
- [ ] 021. Perillas con estrías realistas
- [ ] 022. Botones con animaciones físicas
- [ ] 023. Carcasas con materiales diferenciados
- [ ] 024. Vidrio de las pantallas
- [x] 025. Iluminación de indicadores — Verificado en píxeles reales de GPU y RGBA8 (`lab3d_ui_qt_events`): `hantek_output_lamps` (`off/on 212/234`, `on/on 234/234`, `on/off 234/212`), `gpe_output_lamp_green_pixels` (`114 → 232`) y `gdm_vfd_smoke_and_cells` (`lit 8780`, ánodos oscuros `10004`, halo `948`).
- [ ] 026. Fidelidad dimensional
- [ ] 027. Patas y soportes
- [ ] 028. Conectores BNC detallados
- [ ] 029. Bornes banana detallados
- [ ] 030. Revisión visual completa en 360 grados

### 3. Protoboard y componentes

- [ ] 031. Orificios con profundidad y contactos metálicos
- [ ] 032. Separación entre filas y rieles
- [ ] 033. Numeración legible en 2D y 3D
- [ ] 034. Visualización de conexiones internas
- [ ] 035. Modo de inspección de nodos
- [ ] 036. Modelos de componentes por encapsulado real
- [ ] 037. Polaridad visible de los diodos
- [ ] 038. Polaridad visible de capacitores
- [ ] 039. Bandas de resistencias verificadas
- [ ] 040. Pines y terminales de circuitos integrados
- [x] 041. LED con iluminación convincente — Emisión acoplada a corriente MNA real verificada en `r4_led_current_and_tint`/`r4_led_off` (`lab3d_ui_qt_events`) e inspeccionada en `build/test-results/master_visual_qa/{01_lab9_panel_pot,02_proyecto1_lm3914_battery,04_digital_gray_counter}.png`.
- [ ] 042. Selector visual de componentes
- [ ] 043. Búsqueda por referencia y fabricante
- [ ] 044. Edición de valores directamente sobre componentes
- [ ] 045. Prevención de solapamientos
- [ ] 046. Modo de inspección sin cables obstructivos

### 4. Cables y conexiones

- [ ] 047. Curvatura físicamente convincente
- [ ] 048. Gravedad y caída natural
- [ ] 049. Colisiones con instrumentos
- [ ] 050. Colisiones con componentes
- [ ] 051. Longitudes ajustables
- [ ] 052. Conectores desmontables
- [ ] 053. Puntas de osciloscopio realistas
- [ ] 054. Pinzas de cocodrilo
- [ ] 055. Cables coaxiales
- [x] 056. Selección y resaltado de cables - Prueba Qt real del inspector: W1 seleccionado y liberado, sin cambiar la topología.
- [ ] 057. Reubicación de cables
- [ ] 058. Prevención de intersecciones visuales
- [ ] 059. Vista de continuidad eléctrica

### 5. Interfaz y navegación

- [x] 060. Sistema de diseño visual propio — Tema compartido y jerarquía revisada en las dos interfaces. Validado en capturas de la consola y del inspector.
- [x] 061. Barra de herramientas organizada — Separación de navegación, acciones, práctica y controles mediante pruebas de consola y banco.
- [ ] 062. Paneles acoplables
- [ ] 063. Paneles redimensionables
- [ ] 064. Paneles que no oculten instrumentos
- [ ] 065. Modo oscuro integral
- [ ] 066. Tipografía consistente
- [ ] 067. Iconografía profesional
- [ ] 068. Unificación del idioma
- [ ] 069. Atajos de teclado configurables
- [ ] 070. Cámara libre
- [ ] 071. Colisiones de cámara
- [ ] 072. Vista ortográfica
- [x] 073. Vista superior - Captura del ejecutable: protoboard alineada, rótulos y tres bornes visibles (revision-fase-2/protoboard-superior.png).
- [ ] 074. Zoom sobre componentes
- [ ] 075. Encuadre automático según paneles abiertos
- [ ] 076. Modo pantalla completa
- [x] 077. Compatibilidad con 1080p, 1440p y 4K - Render medido a 1920×1080, 2560×1440 y 3840×2160 píxeles físicos. Se probó 5K por separado.
- [ ] 078. Escalado DPI
- [ ] 079. Accesibilidad y navegación por teclado

### 6. Simulación 2D y esquemáticos

- [x] 080. Corrección del esquemático negro intermitente — Mitigado con reintento y estado de carga. Tres aperturas y tres reaperturas con trazas. La condición original negra no se reprodujo en la línea base funcional.
- [ ] 081. Representación reconocible de topologías eléctricas
- [ ] 082. Editor esquemático ampliable
- [ ] 083. Zoom y desplazamiento
- [ ] 084. Etiquetas sin solapamientos
- [ ] 085. Correspondencia visual 2D y 3D
- [ ] 086. Resaltado de nodos
- [ ] 087. Gráficas profesionales
- [x] 088. Identificación de todos los canales — CH1, CH2 y matemática etiquetados en las prácticas de prueba; unidades del producto en V².
- [x] 089. Mediciones con unidades claras — Voltajes, corrientes y RMS/DC separados en la tabla; rúbrica explicita unidades.
- [x] 090. Verificación de voltajes reportados en la tabla — Lab 10: RL 6,512 V RMS y 6,512 mA RMS; 0 V y 0 A corresponden al punto DC.
- [x] 091. Sincronización de selectores de prácticas — Resolver Lab 10 por ID ya sincroniza el selector. Ensayo de consola 8/8.
- [ ] 092. Exportaciones verificadas mediante reimportación

### 7. Arduino e IA

- [x] 093. Arduino Uno tridimensional — Arduino Uno cargado y visible en la escena del ejecutable.
- [x] 094. Sensores físicamente representados — Sensor de distancia visible; estado del escenario de prueba 18,0 cm mostrado en panel y en pantalla.
- [x] 095. Servomotores interactivos — Servo ligado a la salida real simulada; 24,63° mostrado como 25°.
- [x] 096. Pantallas y módulos electrónicos — Pantalla LCD y módulos visibles, alimentados por el estado simulado.
- [ ] 097. Editor de código integrado
- [ ] 098. Monitor serial profesional
- [x] 099. Conexiones de pines sobre la mesa - Clics Qt en D13/GND y protoboard: carga de 1 kΩ, 4,87805 V / 4,87805 mA, transición a cero. Cuatro pruebas en revision-fase-2/uno-qt.
- [ ] 100. Depuración de ejecución
- [ ] 101. Interfaz conversacional de IA
- [ ] 102. Historial de operaciones del agente
- [ ] 103. Visualización de cambios ejecutados
- [ ] 104. Cancelación de operaciones
- [ ] 105. Configuración de proveedores separada del área de trabajo

### 8. Experiencia educativa TEC

- [ ] 106. Instructivos integrados y ampliables
- [ ] 107. Modo aprendizaje paso a paso
- [ ] 108. Modo examen
- [ ] 109. Modo experimentación libre
- [ ] 110. Explicación de errores de conexión
- [x] 111. Rúbricas con criterios explícitos — Rúbrica muestra valor, referencia, tolerancia o límite.
- [x] 112. Distinción entre error porcentual y límites aceptables — Rizado frente al límite separado del desvío porcentual; ver prueba funcional de Lab 10.
- [x] 113. Registro de mediciones - Exportación por CLI; Lab 10 validó cuatro lecturas con unidades y procedencia en registro.json.
- [x] 114. Comparación entre teoría y simulación - Divisor cargado: 3,334 V del osciloscopio virtual frente a 3,33333322 V del cálculo independiente; no es una medición en equipo físico.
- [x] 115. Informes de laboratorio - HTML imprimible (con SVG 2D, tabla DC/RMS y rúbrica) y Markdown disponibles desde CLI, consola 2D (`lab_gui.exe`) y laboratorio 3D (`lab_3d.exe` en `Prácticas` y `2D/KiCad`).
- [x] 116. Simulación de fallas físicas — Fallas eléctricas/térmicas persistentes (`burned`, `led_burned`, `fuse_blown`, `reverse`, `overvoltage`) y levantamiento de patillas verificados en `lab3d_ui_qt_events` (`r4_fuse_latch_and_restore`, `r4_cp_branch_isolated`, `r4_cp_persists_until_replaced`, `r4_leg_lift`) y `master_catalog_multidomain_v4_tests` (`14` averías); la reparación interactiva 3D de cualquier avería arbitraria sobre la mesa sigue `PENDING` (taller 3D actual cubre calibre y fusible mA del GDM).
- [ ] 117. Prácticas guiadas sin revelar inmediatamente la solución


## Convenciones de verificación

- Usar el mismo preset, encuadre, resolución y opciones de simulación para la foto antes/después; indicar cuando una toma nueva sea de otro estado.
- Para código en uso, tomar la evidencia de los ejecutables bajo build/ y no de una previsualización de Blender. Usar 1920 × 1080 y 2560 × 1440; anotar el escalado y distinguir 4K de una imagen ampliada. No equiparar diferencias de FPS durante tareas de fondo con regresiones del render.
- CTest y capturas automáticas escriben resultados aislados en build/test-results/; no sobreescribir las capturas originales. La prueba Win32 con ratón y teclado del sistema requiere sesión libre para no interferir con quien usa el equipo.
- Línea base de regresión: 25 de 25 pruebas no interactivas aprobadas. Se registró en build/test-results/revision-interfaz/ctest-base.txt antes de la integración; no es el resultado de la versión rediseñada.

## Primera integración

- Binarios C++ y escena empaquetada desde el repositorio único. El GLB activo y el GLB del paquete coinciden (SHA-256 0a71b83b43fa14385156f4c34dd86184ddbd34398d7108693b2eb8edc76a3ae4). Para regenerar detalles mecánicos de la escena calibrada: `python -B tools/scene_mechanics.py` (inspección) o `--apply` (escritura explícita).
- Se reprodujeron dos fallos del banco 3D: la vista de 180° era casi uniforme y el botón de encendido del GDS caía bajo el panel de prácticas. En la primera corrida integrada, la vista de 180° muestra las cuatro traseras y el botón de encendido quedó dentro del espacio útil. La verificación de todas las vistas sigue separada de la fidelidad fotográfica.
- La consola 2D identificó Lab 10, separó punto DC de RMS y mostró los componentes, sondas y polaridad sin el cruce de etiquetas original. El ensayo `--check-ui` cubre ocho comprobaciones. La captura 3840 × 2160 fue de Qt sin pantalla y no certifica interacción en un monitor físico.
- En el GDS se distinguieron CH1/CH2 y las operaciones de matemática. Para Lab 10: rizado 0,1875 Vpp, máximo 0,30 Vpp y desvío de 275 % respecto a 0,05 Vpp. Cambiar solo la referencia HighZ/50 Ω dejó invariantes las medidas físicas. Son nueve pruebas funcionales de la aplicación; no son pruebas de firmware real ni del equipo físico.
- El banco Uno incluye geometría, 23 terminales de interacción y transductores enlazados al simulador. Hay pruebas Qt del componente y una captura real. Falta confirmar el recorrido manual completo Uno–protoboard.

## Siguiente iteración y presupuestos

- Cámara: ofrecer encuadre individual que no cruce los equipos vecinos; la órbita general no debe ocultarlos. Aceptar con trasera y laterales de cada instrumento completos, manteniendo proyección de los controles.
- Banco: conexión Uno–protoboard reproducida con eventos y captura, inspección de continuidad y rutas que destapen componentes sin modificar la conectividad. Revisar por separado atajos configurables, persistencia de paneles e informes de la práctica.
- Rendimiento reversible: evaluar instancias agrupadas solo para mallas opacas no seleccionables y deduplicación exacta de texturas de pantallas. Mantener selección, emisión, materiales, sombras, estado STOP/HOLD y todos los renderizados de referencia. Medir al menos tres pares de 300 cuadros, con DPI real explícito. No reducir calidad a 4K para superar el estrés de 5K. Registrar los tiempos crudos en orden antes de calcular percentiles.

## Qué no entregó la primera ronda

**Estado de la matriz:** 20 propuestas tienen evidencia y están marcadas; las otras 97 incluyen mejoras parciales, no implementadas y no verificadas. No son 97 fallos reproducidos.

| Frente | Parcial o pendiente |
| --- | --- |
| Consola y esquemático | Se mitigó el arranque negro, pero no se reprodujo su causa original. Falta un editor de esquemas completo, pruebas en montajes densos y cotejo por reimportación de los formatos exportados. |
| Navegación y controles | Hay redimensionamiento y colapso con acoplamiento fijo. Sin desacople libre. Los atajos y anchos configurables pasaron 9 pruebas de componente; falta comprobar el flujo completo del ejecutable. Los cortes laterales opcionales GDM/GPE se verificaron en captura real; no son colisiones físicas. |
| Escena y carcasas | Cuatro traseras visibles, sin certificar medidas físicas ni equivalencia fotográfica. Faltan detalle fino de carcasas y conectores en todas las caras, óptica del vidrio y cotejo visual contra referencias a escala. |
| Protoboard, cables y Arduino | Algunas rutas aún cruzan el LM3914. No hay simulación completa de colisiones, gravedad o longitud de cables. La conexión Uno D13/GND a carga de 1 kΩ pasó de punta a punta, incluido el cambio a cero y A0 independiente. Falta comprobar un flujo de edición y depuración. |
| Enseñanza e IA | Se hizo explícita la rúbrica. No se entregaron de punta a punta las nuevas prácticas guiadas, exámenes, informes y cambios del flujo IA que propone el documento. Las funciones previas no deben confundirse con entregas nuevas. |
| QA | Qt pasó 124/124, incluidos 114/114 controles del censo, Measure/Trigger e inspector. El primer ensayo Win32 dio 55/57; una repetición independiente registró 57/57. No se aisló la causa original. El benchmark de esta fase pasó los cuatro umbrales, incluido 5K; no se comparan corridas incompatibles. La paridad de firmware y el contraste físico son verificaciones separadas. |

## Cobertura visual reproducible del laboratorio 3D

La lista del catálogo, la geometría cargada y las capturas miden cosas distintas. No sumar sus cantidades ni convertirlas en un porcentaje de fotorrealismo.

| Qué revisar | Ruta de producción y prueba |
| --- | --- |
| Mesa, hoja, protoboard y chasis | `Main.qml → RuntimeLoader → assets/lab_scene.glb`. Contar únicamente nodos de la escena activa y sus materiales. En la línea base, 250 de 253 mallas eran alcanzables. `tools/patch_r8_glb_visuals.py` separó intencionalmente `POWER_INSERTO`, `TXT_POWER` y `TXT_POWER_IO`: la textura inferior ya contiene los rótulos. No reactivar las copias. |
| GDS-1202B, GDM-8341, HDG3000B y GPE-2323 | Cuatro anclas de pantalla, 58 GLB de controles del manifiesto (27, 12, 11 y 8 respectivamente; 42 botones, 13 perillas y 3 conectores). Las 56 áreas de `PanelAreas.inc` son objetivos de interacción, no 56 modelos más. Contrastar el frente, perfiles, tapa y dorso con `--tour`; completar las vistas tapadas con `--oblique`. |
| Componentes colocables | `place_component → LabBridge::upsertComponent → rebuildDynamicMeshes → bridge.dynamicMeshes`. `--components` contrasta la enumeración del ejecutable en vivo y monta 20 casos para 19 tipos; `C` se prueba como disco de 100 nF y cuerpo de 100 µF. Comprueba nominales, posición de terminales y cambio local frente a la placa vacía; conserva tomas cenitales y oblicuas. Son muestras sin alimentar, no un ensayo eléctrico ni de fidelidad geométrica. |
| Componentes adicionales del proyecto | `--project-components` escribe en la carpeta de la prueba un JSON de la mesa libre, sin cables y con irradiancia cero. Lo abre con `load_project → LabBridge::loadJson → parseBenchStateJson`. Comprueba estado y cambio local de PMOS, SCR, panel fotovoltaico, transformador y las fuentes VCVS, VCCS, CCVS y CCCS. Las fuentes ideales se representan mediante módulos didácticos, no como dispositivos físicos específicos. Son ocho tipos distintos de los 19 del menú MCP; una diferencia de píxeles no acredita por sí sola que no se usó una forma genérica. |
| Cables, puntas y módulos | El cableado nace de terminales de la mesa; comprobar además una práctica conectada (Lab 10 o LM3914). El Uno, HC-SR04, servo, LCD y módulo térmico se construyen en `ArduinoBench.qml`; no forman parte de los 19 tipos ni del GLB estático. El ensayo de radar no cubre por sí solo el módulo térmico. |
| Catálogo v4 | `data/catalog/master_catalog_v4.json` declara `visual3d` en 30 de 49 fichas en la línea base; las otras 19 no lo declaran. Una ficha agrupa variantes. El ensayo de SCR no cubre todos los TRIAC o IGBT; el panel fotovoltaico no prueba todos los convertidores. No acreditar los módulos ADC/DAC, instrumentos avanzados ni el equipo de retrabajo por estas capturas. El inventario detalla ambos conjuntos de fichas por ID. |

**Referencias y arte.** Para el cotejo local de esta línea base se verificaron los 23 originales indicados por `SHA256 originales TEC.json` en `references/fotos-originales-carátulas/`. Las carátulas de referencia del GDS (IMG_0073, 8064 × 4415), GDM (IMG_0169, 6935 × 3507) y Hantek (IMG_0071, 4032 × 2026) son recortes del TEC. La imagen de GPE-2323 de 900 × 900 es de producto, no una toma de esa unidad en el laboratorio. Los seis mapas frontales de la escena inicial corresponden a arte generado por `tools/make_panel_textures.py`, no a esas fotos. Las capturas de pantalla tampoco son fotos de hardware.

Desde la raíz del repositorio, después de compilar:

```bat
python -B -S tests\test_lab3d_visual_regression.py --inventory-only
python -B tests\test_lab3d_visual_regression.py --components --size 1920x1080 --label despues
python -B tests\test_lab3d_visual_regression.py --project-components --size 1920x1080 --label despues
python -B tests\test_lab3d_visual_regression.py --tour --runs 1 --size 1920x1080 --label despues
python -B tests\test_lab3d_visual_regression.py --oblique --size 1920x1080 --label despues
```

El inventario no abre ventanas ni requiere fotos o Pillow. Comprueba que los recursos instalados coinciden con los actuales y escribe `build/test-results/auditoria-visual/inventory.json` solo al aprobar; un informe anterior no acredita una ejecución fallida. Para comparar con un binario histórico usar las mismas opciones de captura, `--binary RUTA\lab_3d.exe --label antes`; comparar su `visual.json` y PNG con los de `despues`, no exigir que el paquete antiguo coincida con los recursos nuevos. La prueba de colocación compara cada zona con la misma cámara y placa vacía de su proceso, no con una foto ni con capturas de otra compilación.

## Corte visual y de interfaz (`2026-12-15`)

- **Verificado en capturas en vivo (`evidencias/cierre_20261215/`):** `6/6` vistas de `lab_3d.exe` (`0CFF2F48…`) y `lab_gui.exe` (`402D03C8…`) inspeccionadas directamente con cero apariciones visibles de `"TEC"` (incluyendo la hoja 3D `lab_note_sheet` en `lab_scene.glb` `5CC3FE37…`), política DPI `PassThrough`, botón `"ICs: Macro / ICs: Transistores"` en el cajón de protoboard, y botones de informe HTML/MD integrados en 3D y 2D.
- **Mejoras integradas en el código principal pendientes de pruebas dedicadas por criterio antes de marcar más casillas de la matriz 117:** `SchematicEditor.qml` con `darkTheme` y zoom/desplazamiento (`Ctrl+Rueda` y botones `−`/`100%`/`+`), editor directo de valor y botón individual `"Reparar"` en el panel 2D/3D, editor Sketch Arduino + carga `.hex` + entrada UART TX, puntos de ruptura RISC-V + editor Verilog personalizado, Modo Examen con bloqueo de `opMode=0`/IA y lista verificable de pasos de práctica.
- **Observación visual cerrada (`2026-12-16` · Oleadas 0 y 5):** en `evidencias/interacciones/final_oleada6_gui_dark.png` (`build/lab_gui.exe --dark --preset 10`, SHA-256 `A8245016…`), las pestañas del contenedor `Protoboard` muestran contraste oscuro legible (`QTabBar::tab` estilizado en `src/main.cpp`) y cero menciones visibles de `"TEC"`. Adicionalmente quedaron integrados en `lab_3d.exe` (`F49FDF0E…`): evasión 3D de paquetes altos (`LM3914`, `NE555`, `OPAMP`, `GATE`, `REGULATOR`, `POT`, `TRAFO`, `IGBT`, `TRIAC`) en rutas de cables de protoboard, botón `Ocultar cables` (`hideBoardWires`), enfoque sobre componente seleccionado (`btnFocusSelectedComp`), vuelo de cámara por teclado (`Alt+W/A/S/D/Q/E`), ventanas desacoplables sincronizadas (`Análisis`, `2D/KiCad`, `Digital`, `IA`), monitor serial + depurador AVR por instrucción y puntos de ruptura PC (`arduino_uno_tests`), tarjeta visual de cambios IA con resaltado 3D y botón `Revertir último cambio IA`, verificación por reimportación de `.kicad_sch` exportados (`verifyExportedKicadSch`), bloque interactivo Flujo 147 (`Consola SPICE`, barrido paramétrico, expresiones de onda y calculadora microstrip RF en `TecAnalysisPanel.qml`) y unidad 3D interactiva `tinySA Ultra` con pantalla viva `480×320` (`lab3d_tinysa_live_tests` `10/10`). Los criterios físicos, fotográficos y de rendimiento térmico en laptops siguen abiertos sin marcar hasta disponer de hardware real.
