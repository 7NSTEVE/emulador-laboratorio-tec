# GRAPHICS_STANDARDS.md — Estándares visuales 3D y UI

- **Render offline / auditoría**: Blender 5.1.2, Cycles GPU HIP (`AMD Radeon RX 9060 XT`), color management `AgX - Medium High Contrast`, serigrafías 4K en `blender/textures/`.
- **Visor interactivo 3D (`build/lab_3d.exe`)**: Qt 6.8.3 Quick 3D (D3D11 RHI), antialiasing MSAA, luz direccional + sombras + textura viva de pantallas en GPU (`QQuick3DTextureData`, sin archivos temporales).
- **Interfaz HUD**: Apple HIG claro/oscuro (`ui_design_apple_hig.md`), controles progresivos sin superposición, fuentes tabulares `Consolas` para lecturas numéricas, cero emojis como iconos funcionales.
