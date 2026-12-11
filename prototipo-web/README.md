# prototipo-web — oráculo de validación (no es la aplicación)

Prototipo JS del motor eléctrico, creado antes de que el usuario pidiera
pasarlo a C++. Se conserva porque sus 36 pruebas reproducen exactamente los
mismos valores que el motor C++ actual: dos implementaciones independientes
coincidiendo = validación cruzada.

Ejecutar: `node prototipo-web\tests\engine.test.js` → 36 ok, 0 fallos.

La aplicación vigente es C++/Qt (`src/main.cpp`, `src/engine.cpp`).
