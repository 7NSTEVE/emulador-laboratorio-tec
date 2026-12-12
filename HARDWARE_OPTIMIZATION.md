# HARDWARE_OPTIMIZATION.md — Aprovechamiento del hardware local

- **GPU**: `AMD Radeon RX 9060 XT` usada activamente tanto en Blender Cycles con backend **HIP** (`CYCLES_DEVICE: GPU HIP: True`, 6 vistas a 192 spp en ~2m46s) como en el visor interactivo `lab_3d.exe` vía Qt6 Quick 3D RHI.
- **CPU / Compilación**: `MSVC 14.44` + `Ninja` + `CMake 4.3.3` + `Qt 6.8.3 (msvc2022_64)`.
- **Texturas vivas a cero disco**: `LabScreenTextureData` actualiza `QImage::Format_RGBA8888` en memoria sin subprocesos Python ni lecturas en disco durante la interacción.
