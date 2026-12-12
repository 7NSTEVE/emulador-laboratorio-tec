# DECISIONS — decisiones de arquitectura y sus motivos

| # | Decisión | Motivo | Alternativa descartada |
|---|---|---|---|
| D1 | **C++17 + Qt6 Widgets** en vez de web/JS | petición explícita del usuario ("hágalo mejor en C++"); Qt/MSVC ya instalados | Web (prototipo JS, conservado como oráculo) |
| D2 | **Motor propio MNA/BE/NR** en vez de ngspice | ngspice no está instalado; un motor pequeño es auditable y cubre las prácticas CC/CA/RC/diodo básicas con pruebas analíticas | Instalar ngspice (sigue siendo candidato futuro para modelos de fabricante) |
| D3 | **Sin Unreal/Blender por ahora** | UE5 no está instalado (descarga de decenas de GB, decisión del usuario); Qt entrega la mesa funcional ya | "Render" con imágenes planas disfrazadas de 3D (prohibido por el prompt) |
| D4 | **Instrumentos como elementos de la netlist** | es la única forma honesta de que la carga/burden afecten la medida | Mostrar el valor ideal del solver en la pantalla del instrumento |
| D5 | **Fuente DC provisional etiquetada** | el modelo real no aparece en las fotos; inventarlo violaría D3 del prompt maestro | Buscar una fuente "parecida" en internet y presentarla como la del TEC |
| D6 | **Referencias solo miniaturas** | 323 MB de originales no deben versionarse; el ZIP queda en Descargas | Copiar Equipos.zip al repo |
| D7 | **Prototipo JS conservado como oráculo** | 36 pruebas idénticas en dos implementaciones = validación cruzada real | Borrarlo al pasar a C++ (se perdería la segunda opinión) |
| D8 | **Backward-Euler** y no trapezoidal | L-estable con diodos y escalones; trapezoidal oscila en circuitos conmutados | Trapezoidal/RK con dt adaptativo (mejora futura, BACKLOG) |
| D9 | **Blender 5.1 escena paralela; 2D queda como prototipo** (corrección sesión 2, dirección Frijol) | el 2D no es sustituto aceptable del objetivo; Blender ya estaba instalado, Unreal no se toca sin permiso | Seguir solo en 2D, o fachada con foto (prohibido por el prompt) |
| D10 | **Pantalla 3D alimentada por `divisor_cli` + texturas generadas** | la pantalla debe leer/alterar el motor existente, no ser imagen fija | Dibujar la traza a mano en Blender |
