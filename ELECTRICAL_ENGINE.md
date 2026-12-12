# ELECTRICAL_ENGINE — motor eléctrico y verificación SPICE

Implementación nativa en `src/engine.cpp` (C++17 STL puro) con paridad en `prototipo-web/src/engine.js` e integración progresiva con **`ngspice-47`** (Fase 2, `D:\DevTools\ngspice`, fallback `ngspice-46` en KiCad 10.0).

## Motor nativo C++17 (`src/engine.cpp`)

- **MNA** (Análisis Nodal Modificado) con eliminación gaussiana y pivoteo parcial. Nodo de tierra `"0"` fijado a `0 V`; `Gmin = 1e-12 S` por nodo.
- **DC**: capacitores abiertos; inductores `1e5 S`; diodos por Newton-Raphson amortiguado (`0.5 V/iter`, 100 iter DC / 50 iter transitorio, 1N4148 `Is = 2.52e-9 A`, `n = 1.752`).
- **Transitorio**: Backward-Euler (L-estable) con paso `dt = tEnd / steps` y condiciones iniciales `v0`/`i0`.
- **CV/CC**: re-solución iterativa sustituyendo fuentes limitadas por fuentes de corriente al límite `ilimit`.
- **Cadena metrológica**: `acquireScopeChannel()` (ADC 8-bit, acoplo DC/AC/GND, BW 20 MHz, ruido front-end, trigger, Nyquist/aliasing), `computeFFT()` (ventana Hann), `measureDmm()` (50,000 cuentas y shunts por rango GDM-8341) y `computeThermal()`.

## Motor externo `ngspice` (Fase 2)

- Instalación oficial verificada: **`ngspice-47`** (`D:\DevTools\ngspice`, KLU + XSPICE + OpenMP, manifiesto en `D:\DevTools\ngspice\INSTALL_MANIFEST.json`) con fallback a **`ngspice-46`** de KiCad 10.0.
- El motor nativo MNA+BE se conserva como referencia rápida y prueba de regresión; ambos motores deben concordar dentro de `< 1.0%` de la escala de referencia en las prácticas validadas antes de aplicar cuantización instrumental.

## Límites conocidos

- Backward-Euler amortigua oscilaciones LC de alta frecuencia si `dt` no resuelve finamente el periodo (mitigado al resolver con `ngspice` en circuitos avanzados).
- No modela líneas de transmisión, saturación magnética ni física exacta de explosiones térmicas (las fallas visuales son aproximaciones educativas).
