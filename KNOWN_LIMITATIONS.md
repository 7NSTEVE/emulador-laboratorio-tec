# Limitaciones Conocidas (`KNOWN_LIMITATIONS.md`)

1. **Integración `ngspice-47` (Fase 2 + Correcciones C1/C5/C6/C7 verificadas):**
   - `ngspice-47` oficial (DLL 64-bit + CLI + XSPICE + KLU) está instalado y verificado en `D:\DevTools\ngspice` (`INSTALL_MANIFEST.json`) e integrado en `src/ngspice_backend.cpp` y `src/spice_netlist.cpp`, con fallback automático a `ngspice-46` en KiCad 10.0 (`C:\Users\nelso\AppData\Local\Programs\KiCad\10.0\bin\ngspice.dll`) y degradación segura a `MNA` nativo si ninguna DLL está presente (`17/17 OK` en `tests/test_ngspice_crosscheck.py`, `< 1 %` frente a MNA+BE en RC Fuente GPE `0.412 %`, RC Generador Hantek `50 Ω` `0.548 %` y Lab 8 `0.006 %`). Las fases 3–9 permanecen pendientes fuera de Hito 1.5.
2. **Exportación SPICE `.cir` vs Esquemático KiCad (C6):**
   - La exportación actual genera netlist SPICE estándar (`.cir`, verificada en `ngspice_con.exe -b` con `exit = 0`), no archivos `.kicad_sch`; la generación y validación de esquemáticos KiCad corresponde a la Fase 6.
3. **Selección automática de GPU discreta por DXGI (`QT_D3D_ADAPTER_INDEX`):**
   - `src/lab_3d/main.cpp` (`selectBestDxgiAdapter()`) selecciona automáticamente el adaptador DXGI con mayor VRAM dedicada (`AMD Radeon RX 9060 XT`, `16254 MB` → `55.8–56.4 FPS` hasta `3840x2160`). Sobrescribible manualmente con `QT_D3D_ADAPTER_INDEX=0` o `1`.
4. **Submodelo exacto Hantek HDG3000B:**
   - Serie confirmada **Hantek HDG3000B**; variante exacta (`HDG3012B..3102B`) pendiente de verificación física de etiqueta trasera.
5. **Paquete experimental `GDS-1000B-1.32-prueba-VM.zip` y ZIP oficial `GDS-1000B-v1.32-oficial.zip`:**
   - Veredicto `APP_STARTED_NOT_PANEL_VERIFIED` (framebuffer `GW FB0` con 0 bytes no nulos; Microwindows 0.92 + `gw-lcdc@88800000` / `gds_wfrm_swctl` `-EFAULT` / `gds_iofpga` sin PL FPGA en QEMU). Re-ejecución viva en WSL bloqueada por ausencia de `qemu-system-arm`, `libfdt1` y usuario Linux no-root (no se instalan paquetes del sistema sin permiso explícito). Se mantiene estrictamente separado en `docs/GDS1000B_FIRMWARE_VM_STATUS.md` y nunca se copia ni integra en `build/lab_3d.exe`.
6. **Bóveda de API keys en pruebas automatizadas vs uso real:**
   - En uso normal, `lab_3d.exe` cifra y almacena todas las API keys en Windows Credential Manager / DPAPI (verificado con ronda real en `ai_key_rotation_tests.exe`). Las pruebas E2E (`mcp_live_bridge_tests`, `lab3d_external_os_input_tests`) pasan `--ai-memory-vault` y `--ai-config <temp>` para no contaminar la configuración real del usuario.
7. **Publicación en GitHub (`BLOCKED`):**
   - Sin remoto git configurado (`git remote -v` vacío) y `gh auth status` expirado (`exit = 1`); los commits de trabajo son estrictamente locales (sin `git push`).
