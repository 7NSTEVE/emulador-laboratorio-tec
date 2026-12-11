# Emulador 3D del laboratorio de electrónica

Prototipo independiente de un laboratorio didáctico. No es software oficial del TEC ni reproduce el firmware de los instrumentos. Esta copia pública se preparó para revisar el simulador; incluye el código del motor y de la interfaz, el activo 3D que carga el ejecutable y capturas de esa compilación. No contiene el historial de desarrollo, fotografías originales del laboratorio ni documentos privados.

## Capturas del ejecutable

Generadas con `lab_3d.exe --preset 0 --dmm-probes off --camera ... --shot ...` el 11 de diciembre de 2026. Son capturas del visor Qt Quick 3D, **no renders de Blender**. Configuración: divisor de 10 V con dos resistencias de 1 MΩ y sin puntas del multímetro.

![Mesa del laboratorio](evidencias/simulador/01-mesa.png)

- [Osciloscopio GW Instek GDS-1202B](evidencias/simulador/02-osciloscopio.png)
- [Multímetro GW Instek GDM-8341](evidencias/simulador/03-multimetro.png)
- [Fuente GW Instek GPE-2323](evidencias/simulador/04-fuente.png)
- [Generador Hantek serie HDG3000B](evidencias/simulador/05-generador.png)
- [Protoboard](evidencias/simulador/06-protoboard.png)

## Compilación y revisión

CMake 3.20+, compilador C++17 y Qt 6 con Widgets, Quick, QuickControls2, Quick3D y Quick3DAssetUtils para las interfaces. El motor y sus pruebas pueden compilarse sin Qt. En Windows, configure CMAKE_PREFIX_PATH hacia la instalación de Qt si CMake no la encuentra.

```sh
cmake -S . -B build
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

Ejecute lab_3d desde la raíz del repositorio para que encuentre blender/assets/lab_scene.glb. Los scripts auxiliares de pantalla requieren Python y Pillow. El código fuente de la escena Blender y los insumos fotográficos no forman parte de esta copia pública de revisión.

El motor pasó 47 pruebas en la instalación original. Prueba del divisor, con multímetro desconectado: aproximadamente 5.000 V sin sonda, 3.333 V con 1× y 4.762 V con 10×. El modo --click-test comprueba el código que atiende acciones, no un clic real en la escena. Estas capturas no demuestran FPS sostenidos ni interacción continua. La variante exacta del Hantek no está confirmada.
