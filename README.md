# Laboratorio 3D de electronica del TEC | R8

Simulador didactico independiente. No es software oficial del TEC ni ejecuta firmware de los instrumentos reales.

## Compilar y probar

Se verifico con C++23, CMake/Ninja, MSVC x64 y Qt 6.8.3. Para el laboratorio 3D instale los modulos Qt Widgets, Quick, Quick Controls, Quick 3D y Quick 3D Asset Utils. Instale tambien Python y Node.js para ejecutar todas las pruebas.

```powershell
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DLAB_REQUIRE_QT=ON "-DCMAKE_PREFIX_PATH=C:/Qt/6.8.3/msvc2022_64"
cmake --build build
ctest --test-dir build --output-on-failure
```

En Windows ejecute los comandos desde una consola de desarrollador x64 y sustituya la ruta de Qt por la suya. En la PC de desarrollo, `build.bat` usa las herramientas instaladas en `D:\DevTools` y coloca las DLL de Qt junto al ejecutable. CMake copia los modelos y recursos 3D a `build/assets`.

```powershell
.\build\lab_3d.exe --preset 10 --camera GDS-1202B --clean
```

El [EXE de la R8](https://github.com/7NSTEVE/emulador-laboratorio-tec/releases/tag/r8) no es un instalador y no funciona sin sus DLL y recursos. Las pruebas de interaccion automatizadas usan eventos sinteticos de Qt; no certifican uso con raton fisico, paridad completa con el equipo real ni fotorealismo.

## Capturas de la R8

![Mesa R8](evidencias/r8/mesa.png)

[Osciloscopio](evidencias/r8/gds.png) | [Multimetro](evidencias/r8/gdm.png) | [Fuente](evidencias/r8/gpe.png) | [Generador](evidencias/r8/hantek.png) | [Protoboard](evidencias/r8/placa.png)

## Capturas anteriores

Las [capturas del ejecutable](evidencias/simulador/) corresponden a la revision publica anterior y se conservan como referencia historica. Son capturas de Qt Quick 3D, no renders de Blender.

Este repositorio incluye el codigo del motor, las interfaces, las pruebas, los scripts de modelado y los recursos preparados para ejecutar la escena. No incluye firmware, fotografias originales del laboratorio ni documentos privados.
