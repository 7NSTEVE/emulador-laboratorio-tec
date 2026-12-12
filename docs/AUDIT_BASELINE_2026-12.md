# Auditoría de Línea Base — Fase 0 (`2026-12-12`)

## 1. Estado Pre-Cambio del Repositorio Canónico (`D:\Proyectos\Emulador Electrónica`)

- **Commit HEAD previo:** `74e8d82` (`Sesión 56`, rama `master`, sin remoto configurado).
- **Working tree previo:** ~38 archivos rastreados modificados sin commitear y múltiples directorios nuevos sin rastrear (`src/lab_3d/`, `tests/test_analytical_crosscheck.py`, `tests/test_lab3d_packaging.py`, `evidencias/...`).
- **Artefactos huérfanos en raíz (enviados a Papelera de reciclaje en Fase 0, sin código fuente asociado):**

| Archivo `.obj` | Bytes | SHA-256 (16 hex) | Acción |
| --- | ---: | --- | --- |
| `ags_shim.obj` | 8,828 | `94B2E727E801A506` | Papelera |
| `ags_shim2.obj` | 19,959 | `77BF35693461B23B` | Papelera |
| `ags_shim3.obj` | 38,950 | `B82D0BE12633F4BA` | Papelera |
| `ags_test.obj` | 9,837 | `9F0864973BF1132D` | Papelera |
| `ags_test_patched.obj` | 9,193 | `8EC19D735FBE7977` | Papelera |
| `ags_test_shim.obj` | 9,861 | `AAC0E3000EF61BBE` | Papelera |
| `ags_worker_test.obj` | 5,227 | `5E5FB6CD3E6C9082` | Papelera |
| `apc_test.obj` | 51,628 | `4AB3A30BAB5CD3BA` | Papelera |
| `dxgi_enum.obj` | 7,765 | `0CD0DB706C34E731` | Papelera |
| `dxgi_game_like.obj` | 15,105 | `8F7200FD331026A4` | Papelera |
| `pso_test.obj` | 40,643 | `0D0567334A73383D` | Papelera |
| `shader_compile_test.obj` | 37,465 | `A59839FCD19D91A8` | Papelera |

## 2. Clasificación de Subcarpetas en `D:\Proyectos\Emulador Electrónica` (Conservadas, Ninguna Eliminada)

| Carpeta | Clasificación | Estado Git tras Fase 0 |
| --- | --- | --- |
| `src/`, `tests/`, `tools/`, `blender/`, `prototipo-web/`, `docs/`, `evidencias/`, `references/` | **Proyecto canónico activo** | Rastreado |
| `build/` | Salida temporal de compilación | Ignorado |
| `Simulador de laboratorio de electrónica/` (subrepo `c1f009b`) | Prototipo histórico Electron/React GDS-1202B | Conservado en disco, ignorado en Git |
| `Simulador-GDS-1202B - copia/` (subrepo `c1f009b`, duplicado del anterior) | Copia histórica del prototipo Electron/React | Conservado en disco, ignorado en Git |
| `Simulador_Unity_Pro/` | Prototipo Unity 6000.5.1f1 (requiere licencia) | Conservado en disco, ignorado en Git |
| `Voltimetro-LM3914-3D/` y `_backups_codex/` | Proyecto auxiliar LM3914 3D web | Conservado en disco, ignorado en Git |
| `AI_BROWSER_ORCHESTRATOR/` | Herramienta externa Python | Conservado en disco, ignorado en Git |
| `Instructivos/`, `Laboratorios_A_Completar/`, `cIRUCITOS A ARMAR/`, `lab 3/`, `Lab 4/`, `Lab 9/`, `Libros/`, `FOTOS DE LOS LABS/`, `GPT PERSONALIZADO/` | Material docente y referencias EL-2110 | Conservado en disco, ignorado en Git |
| `external_audit_packages/`, `analysis_exports/` | Paquetes históricos de auditoría externa | Conservado en disco, ignorado en Git |

## 3. Ejecución CTest Pre-Cambio (Baseline Real `2026-12-12`)

Comando: `"D:\DevTools\CMake\bin\ctest.exe" --test-dir build --output-on-failure -V`

- **Resultado pre-cambio:** `7/8` aprobados, **`1/8` FALLIDO (`lab3d_packaging_tests`)**.
  1. `engine_tests`: **PASS** (`63 ok, 0 fallos`)
  2. `js_oracle_tests`: **PASS** (`56 ok, 0 fallos`)
  3. `divisor_cli_tests`: **PASS** (`8 ok, 0 fallos`)
  4. `lab_cli_tests`: **PASS** (`22 ok, 0 fallos`)
  5. `mcp_server_tests`: **PASS** (`10 ok, 0 fallos`)
  6. `analytical_crosscheck`: **PASS** (`12 ok, 0 fallos`)
  7. `lab3d_packaging_tests`: **FAIL** — `TimeoutExpired` a los 40 s en `lab_3d.exe --clean --shot ...`. **Causa raíz identificada en código:** condición de carrera en `Main.qml:305` (`shotDelay.restart()` disparaba `QCoreApplication::quit()` durante el bucle `readyWait`/`pumpEventsMs(250)` de `src/lab_3d/main.cpp:351-364` **antes** de entrar a `app.exec()`, dejando la ventana abierta indefinidamente). Se corrige en Fase 0.
  8. `lab3d_ui_real_interaction`: **PASS** (`15 PASS, 0 fails`)

## 4. Toolchain SPICE / EDA Verificado Localmente

- **`ngspice-47` oficial (instalado y verificado por SHA1+MD5 oficial SourceForge):**
  - DLL 64-bit (`ngspice-47_dll_64.7z`, SHA-256 `5bf5eec7db989f74849cdb32f7df62693f4f149cceeebcbd222eb35c2bb821eb`): `D:\DevTools\ngspice\dll\Spice64_dll\dll-vs\ngspice.dll` + `include\ngspice\sharedspice.h` + `lib\ngspice\*.cm` + `share\ngspice\scripts\spinit`.
  - CLI 64-bit (`ngspice-47_64.7z`, SHA-256 `59225971bd68cdd1199443649aa4615a9e6d684933f205ab49006a3942518f5a`): `D:\DevTools\ngspice\cli\Spice64\bin\ngspice_con.exe` (agregado solo a `USER PATH`).
  - Manifiesto completo: `D:\DevTools\ngspice\INSTALL_MANIFEST.json`.
- **Fallback verificado (KiCad 10.0.3 preinstalado):**
  - `C:\Users\nelso\AppData\Local\Programs\KiCad\10.0\bin\ngspice.dll` (`ngspice-46`, KLU + 7 codemodels XSPICE).
  - `C:\Users\nelso\AppData\Local\Programs\KiCad\10.0\bin\kicad-cli.exe` (`10.0.3`, útil para Fase 6).

## 5. Lista Maestra de Aceptación (20 ítems — Línea Base Pre-Fase 0)

| # | Criterio | Estado inicial (Pre-Hito 1) |
| --- | --- | --- |
| 1 | Repositorio principal consolidado y respaldado | `PENDING` (working tree sucio, sin commit canónico) |
| 2 | Compilación reproducible desde cero | `PENDING` (fallo `lab3d_packaging_tests` por race `--shot`) |
| 3 | Montaje libre sobre protoboard | `PARTIAL` (sin mesa vacía, solo 4 valores fijos, sin cablear instrumentos) |
| 4 | Conexiones y desconexiones eléctricas reales | `PARTIAL` (sin desconexión individual de patilla ni borrado de cables) |
| 5 | Integración funcional con `ngspice` | `NOT_RUN` (sin backend SPICE) |
| 6 | Validación matemática de circuitos | `PARTIAL` (MNA vs analítico existe; falta MNA vs `ngspice` vs analítico en RC/Lab 8) |
| 7 | Instrumentos controlables físicamente con el ratón | `CONFIRMED` (58 controles 3D en `lab_3d.exe`) |
| 8 | Mediciones contrastadas con manuales | `PARTIAL` (faltan Math CH1±CH2, aislador de tierras, CSV/PNG en GDS-1202B) |
| 9 | Fallas eléctricas que modifican el circuito | `PARTIAL` (CV/CC, carga sonda/DMM; falta corto tierra scope, riel partido, patilla suelta) |
| 10 | Componentes dañados con estado persistente | `PENDING` (Fase 4) |
| 11 | Biblioteca de componentes validada | `PENDING` (Fase 5) |
| 12 | Esquemático 2D sincronizado | `PENDING` (Fase 6) |
| 13 | Exportación SPICE | `PENDING` (Fase 2) |
| 14 | Exportación KiCad | `PENDING` (Fase 6) |
| 15 | Arduino ejecutando firmware real | `PENDING` (Fase 7) |
| 16 | Sensores y actuadores funcionales | `PENDING` (Fase 7) |
| 17 | Prácticas del TEC verificadas | `PARTIAL` (presets básicos 0..4; falta RC/Lab 8 completo desde mesa vacía) |
| 18 | Pruebas automatizadas de regresión | `PARTIAL` (7/8 en baseline por fallo de `--shot`) |
| 19 | Rendimiento medido en el ejecutable real | `CONFIRMED` (`evidencias/benchmarks/bench_*.json`, 55.8–56.4 FPS hasta 4K) |
| 20 | Instalador final y auditoría independiente | `PENDING` (Fase 9) |

## 6. Progreso Verificado Tras Hito 1 (Fases 0, 1 y 2 — `2026-12-12`)

| # | Criterio | Estado Post-Hito 1 | Evidencia verificada |
| --- | --- | --- | --- |
| 1 | Repositorio principal consolidado y respaldado | `CONFIRMED` | Commits locales limpios por fase (`cd6d96d`, `5e97443`, Fase 2), `.gitignore` depurado, 12 `.obj` huérfanos en Papelera |
| 2 | Compilación reproducible desde cero | `CONFIRMED` | `cmd /c build.bat` + `ctest` `9/9` (`100 %`, `222` aserciones, `0` fallos); race `--shot` y UTF-16 CLI corregidos |
| 3 | Montaje libre sobre protoboard | `CONFIRMED` | Preset 5 mesa vacía, R/C/L/D paramétricos, 5 colores visuales de cable, terminales de instrumentos, Undo/Redo 64 pasos |
| 4 | Conexiones y desconexiones eléctricas reales | `CONFIRMED` | `Soltar pin` individual (A/B) con indicador ámbar 3D, borrado de cables, avisos de circuito abierto/corto/riel `/21` |
| 5 | Integración funcional con `ngspice` | `CONFIRMED` | `ngspice-47` DLL + `ngspice-46` fallback + degradación limpia a MNA; UI 3D/CLI/MCP |
| 6 | Validación matemática de circuitos | `CONFIRMED` | MNA vs `ngspice-47` vs analítico `< 1 %`: RC Paso 5V (`0.412 %`), Lab 8 (`0.006 %`), Divisor (`0.0002 %`), Shockley (`0.0005 %`) |
| 7 | Instrumentos controlables físicamente con el ratón | `CONFIRMED` | 58 controles 3D + `PB_SURFACE` verificados en `lab_3d.exe --ui-test` (`17/17 PASS`) |
| 8 | Mediciones contrastadas con manuales | `PARTIAL` | Añadidos Math `CH1-CH2`/`CH1+CH2`, sonda 3D CH2, aislador de tierras Lab 8, CSV/PNG en GDS-1202B; expansión de manuales en Fase 3 |
| 9 | Fallas eléctricas que modifican el circuito | `PARTIAL` | Añadidos lazo de tierra BNC-GEN (Lab 8 Parte B), patilla abierta, riel partido `/21` y cortos directos; fallas avanzadas en Fase 4 |
| 10 | Componentes dañados con estado persistente | `PENDING` | Fase 4 |
| 11 | Biblioteca de componentes validada | `PENDING` | Fase 5 |
| 12 | Esquemático 2D sincronizado | `PENDING` | Fase 6 |
| 13 | Exportación SPICE | `CONFIRMED` | `.cir` con `.print tran` desde UI 3D, CLI (`--export-spice`) y MCP, verificado con `ngspice_con.exe -b` (`exit=0`) |
| 14 | Exportación KiCad | `PENDING` | Fase 6 (`kicad-cli 10.0.3` ya detectado) |
| 15 | Arduino ejecutando firmware real | `PENDING` | Fase 7 |
| 16 | Sensores y actuadores funcionales | `PENDING` | Fase 7 |
| 17 | Prácticas del TEC verificadas | `PARTIAL` | Divisor 10V/1M/1M, RC Paso 5V (`τ=0.1s`) y Lab 8 RC 10kHz Partes A/B verificados; resto de guías en Fase 8 |
| 18 | Pruebas automatizadas de regresión | `CONFIRMED` | `9/9` suites CTest (`222` checks, `0` fallos) |
| 19 | Rendimiento medido en el ejecutable real | `CONFIRMED` | `55.8–56.4 FPS` hasta 4K en `AMD Radeon RX 9060 XT` (`evidencias/benchmarks/bench_*.json`) |
| 20 | Instalador final y auditoría independiente | `PENDING` | Fase 9 |
