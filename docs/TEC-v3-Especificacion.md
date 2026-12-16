# Especificación maestra de interoperabilidad TEC v3

Estado: especificación maestra y criterios de aceptación. La primera ampliación verificó seis frentes y un importador SPICE acotado; ver el cierre en [TEC-v3-Verificacion-Piloto.md](TEC-v3-Verificacion-Piloto.md). La paridad por formato no se da por lograda. Los planes 1 y 2 no se reanudaron.

## 1. Línea base comprobada

La copia local de Tec San Carlos tiene **1.758 archivos**, **38 extensiones y 23 archivos sin extensión**, sin errores de enumeración. Se distribuyen así: 1.585 documentos/medios, 80 simulación y CAD, 58 programación y 35 contenedores/configuración/otros. El CSV adjunto detalla las 39 categorías. No es un conteo del Drive completo ni un indicador de compatibilidad.

El directorio de los contenedores principales da **1.030 miembros de archivo**: Proteus 8, Simulink 185, Fusion 36, GeoGebra 20, JAR 764 y el 7z biomédico 17. Se excluyeron directorios. Son entradas dentro de los archivos ya contados, no 1.030 archivos adicionales en disco. No es un censo interno exhaustivo de todos los ZIP ni documentos Office.

Evidencia previa de la copia de trabajo, no certificación de v3: Multisim clasificó 1.754 de 2.822 registros; 1.068 quedaron sin soporte. Proteus leyó el contenedor, no reconstruyó de forma general ROOT.DSN. Simulink ejecutó 9 modelos y 39 canales en pruebas aisladas contra SciPy; eso no es paridad medida contra Simulink. F3D se inspeccionó como archivo y STL se midió como malla. Verificación integrada anterior detenida; ningún nivel se hereda automáticamente.

## 2. Qué medimos

Registrar por **formato + versión + dirección + operación + alcance** las compuertas N1–N9. Cada una lleva resultado independiente: aprobado, parcial, falló, no probado o no aplica con justificación. El nivel acumulado se detiene en la primera brecha que aplique. Un archivo que solo se preserva no cuenta como importado; una miniatura no cuenta como geometría; una ejecución aislada no equivale a paridad.

| Nivel | Evidencia requerida |
|---|---|
| N1 Reconocimiento | Firma, familia, versión y ambigüedades. La extensión es un indicio. |
| N2 Desempaquetado | Nombres, orden, tamaños, huellas e inventario de miembros, sin pérdidas silenciosas. |
| N3 Importación | Correspondencia verificable de objetos, atributos, unidades y relaciones. |
| N4 Edición | Una edición controlada cambia solo los objetos y dependencias esperados. |
| N5 Simulación | Medición física, numérica o lógica contrastada con un caso de referencia. |
| N6 Proyecto integral | Jerarquía, bibliotecas y dependencias resueltas o diagnosticadas sin adivinar. |
| N7 Exportación | Lee la salida una herramienta independiente. Declare versión destino y pérdidas. |
| N8 Ida y vuelta | Importar, editar, exportar y reimportar; compare semántica y bytes de los miembros intactos. |
| N9 Paridad | Comparar con la aplicación de origen versionada, mismos estímulos y parámetros, métricas y tolerancias publicadas. |

## 3. Representación intermedia del proyecto

- **Originales inmutables:** archivo raíz o contenedor, miembro, padre, posición, nombre original, formato, versión, longitud y SHA-256. El hash deduplica bytes; no combina dos entradas con la misma huella. No compartir nombres privados en resultados remotos por defecto.
- **Modelo interpretable y editable:** objetos con ID y localizador de origen (puerto, nodo, componente, señal, sólido, capa o recurso), propiedades tipadas, unidades, jerarquía y campos opacos. Registrar dependencias como resueltas, faltantes, ambiguas, externas o cíclicas. Mantener por separado la revisión editable y sus resultados.
- **Procesamiento acotado:** sin ejecución automática de fuentes, clases o ejecutables importados. No extraer archivos fuera de la raíz. Presupuestos de memoria, tiempo, profundidad y expansión comprobados antes de desempaquetar. Preservar originales; exportar a destino nuevo y registrar cada parte no representable.
- **Registro de prueba:** ID, huellas de entrada, versión del adaptador y del oráculo, configuración, nivel, cobertura, métricas, tolerancias, pérdidas y estado. Diferenciar referencia analítica, cotejo independiente y comparación con la aplicación de origen.
- **Pruebas comunes:** nombres repetidos, Unicode, dos rutas con mismos bytes, enlace ausente/ambiguo/cíclico, truncamiento, expansión excesiva, miembro desconocido, importación repetida, edición mínima y lectura independiente de la salida. Los bytes de un miembro opaco intacto se comparan por SHA-256.

## 4. Trabajo por prioridad

| Prioridad / grupo | Lo que debe conservar el adaptador o banco | Primera prueba de aceptación |
|---|---|---|
| P0 Multisim MS14; MS10–MS13 propuestos | Redes, pines, modelos, instrumentos, jerarquía y parámetros. Si algo queda sin soporte, no montar silenciosamente una topología incompleta. | Divisor 5 V con 1 kΩ y 2 kΩ: 3,333333 V. Editar 2 kΩ a 1 kΩ: 2,5 V. Reimportar y revisar redes. |
| P0 Proteus PDS/DSN; LYT/LIB/IDX propuestos | Reconstruir el esquema a partir de miembros y vínculos reales. Resolver .dsn y .lib por contexto y firma. | Dos instancias jerárquicas, bus invertido y 16 estados Gray. Editar un pin y verificar efecto. Reconocer una huella o abrir un circuito gemelo no basta. |
| P0 MATLAB M y Simulink SLX | MATLAB: AST, formas, dominios, entradas, semillas y dependencias. SLX: puertos, relaciones, subsistemas, parámetros, tiempo, método numérico y workspace. MAT/MLX/MDL/SLDD/OCT propuestos. | SLX: 185/185 miembros conservados; caso positivo con los workspace literales originales y casos de relación rota/variable ausente. Comparar eventos y trazas con la misma configuración; umbral piloto de traza <0,5 % con tolerancia absoluta cerca de cero. |
| P0 C/C++/H, INO y PDE | Proyecto multifichero, estándar, placa, reloj, macros, rutas, core y bibliotecas. Distinguir Arduino de Processing por el contenido. | Proyecto propio de dos unidades y una cabecera. Arduino: medir LCD/I²C, pulsos de servo, PWM, freno y UART con un HEX reproducible; puntuar el intérprete existente por separado. |
| P0 RISC-V, Verilog y VCD | ABI, ISA, símbolos, segmentos y servicios; para HDL, top, anchos, signo, 0/1/X/Z y tiempo. VCD es traza, no circuito. SV/VHDL y FPGA propuestos. | Fibonacci a0=13 y factorial a0=24, comparar PC y registros. HDL: no interpretar el 0 de una captura truncada (a 100 ns seguía en ejecución) como resultado final para 3×2; la versión propia debe dar 6 y validar el producto máximo de 32×32. Cotejar señales y escala temporal. |
| P1 KiCad, SPICE, LTspice y otros PCB/EDA propuestos | Hojas, etiquetas locales y globales, modelos, .include/.lib/.subckt, bibliotecas, referencias y metadatos por dialecto. Exportar KiCad o calcular con ngspice no demuestra importar. | RC 1 kΩ/100 nF: 1.591,55 Hz y −45° en el corte. KiCad: compartir una hoja sin fusionar redes locales incorrectas. Diagnosticar dependencias no resueltas antes de simular. |
| P1 Fusion F3D/F3Z, STEP/IGES/FCStd | Distinguir inventario de cuerpos, geometría de historial paramétrico y conversión asistida de lectura directa. Relaciones, unidades, instancias y partes desconocidas. | Placa de 20×10×2 mm y taladro Ø4 mm: 400−8π mm³. Editar a Ø6 mm: 400−18π mm³. Umbral piloto: 0,01 mm y 0,1 % de volumen. |
| P1 STL y otros formatos de malla; Gerber y fabricación propuestos | Normales, escala, bordes, transformaciones y texturas; PCB: origen, capas, aperturas y taladros. | Cubo de 10 mm cerrado: 1.000 mm³; cara ausente: detectar bordes abiertos, no informar volumen físico. PCB patrón: comprobar centros, capas y taladros. |
| P1 GeoGebra GGB | Grafo, objetos 2D/3D, deslizadores, eventos y animación. Traducir eventos soportados sin iniciar el JS del archivo. Preservar lo demás. | Reconciliar 20 miembros de cuatro proyectos. Comparar mínimo/medio/máximo/restablecimiento y diez instantes contra una traza de referencia. |
| P1 señales, RF y EM | PSD, constelación, unidades, materiales, geometría y contornos. Touchstone, GRC y mallas/formatos EM 2D/3D propuestos. Leer malla no prueba FEM. | Carga adaptada 50 Ω: Γ=0 y ROE=1. FFT/PSD: contraste de energía. FEM: placas paralelas y modos de cavidad con tres refinamientos. |
| P1 Python biomédico, JAR y formatos de compilación | Registrar módulos, manifiesto, canales, unidades y API. Clasificar ELF/EXE/PYC/CLASS por cabecera, no solo por nombre. Mantener Makefile y compile_command como datos del proyecto. | Señal de 1,2 Hz da 72 BPM ±1 en fixture propio. Un JAR con dependencia ausente se diagnostica sin cargar clases; una demo no acredita ejecutar la aplicación original. |
| P2 PDF/Office/TXT/MD | Páginas, texto, relaciones, medios, notas, fórmulas, valor almacenado y codificación. Cuando no hay texto, distinguir imagen escaneada de error. | PDF de tres páginas con una escaneada; Office con imagen, notas y fórmula cuyo resultado almacenado difiere del recalculado. |
| P2 multimedia y contenedores | Orientación, transparencia, fotogramas, pistas y tiempo; ZIP/7z con árbol virtual, preservación y diagnósticos. | JPEG rotado, PNG alfa, GIF animado y clip con tono sincronizado. ZIP truncado o con rutas/nombres duplicados no altera los originales ni oculta miembros. |

## 5. Secuencia propuesta, no ejecutada

1. **H0:** publicar el contrato de representación y el verificador pequeño; reconciliar 1.758 externos y los 1.030 miembros del subconjunto declarado; dos importaciones deterministas.
2. **H1:** Multisim y Proteus con dos proyectos sintéticos, informe de conexiones y de pérdidas. Empezar por reconstrucción verificable para Proteus; dejar modelos no resueltos visibles.
3. **H2:** control y digital contra oráculos versionados: primero SLX y Verilog/RISC-V, luego proyecto C/C++ y AVR/periféricos.
4. **H3:** GeoGebra, CAD, señales, RF y formatos de laboratorio. Empezar por las familias con muestras verificables; añadir propuestas con casos documentados propios.
5. **H4:** documentos, medios y exportadores por familia. Publicar informe de ida y vuelta, y promover a paridad solo los casos con comparación externa.

**Primera entrega que elegiría:** H0 más un circuito patrón en Multisim y Proteus. Comprueba que la misma estructura conserva dependencias y produce un grafo real en ambos casos, antes de extenderla a decenas de formatos.
