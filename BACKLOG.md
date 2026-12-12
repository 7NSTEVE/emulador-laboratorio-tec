# BACKLOG — Mejoras Futuras Opcionales

## Completado e integrado en esta versión (Fases 3–9 / P0–P5)
- [x] Canal CH2 y modos físicos `Independent / Series / Parallel` en **GW Instek GPE-2323**.
- [x] Componentes activos y no ideales en `labengine` + `ngspice-47`: Zener (`1N4733A`), BJT NPN/PNP (`2N2222`, `2N3906`), MOSFET NMOS (`2N7000`), OpAmp (`LM741`/`TL081`), `NE555`, compuertas lógicas, potenciómetro 3 terminales, fusibles, interruptores, LDR, NTC, `1N4004`, `LM3914` y daño térmico/eléctrico persistente enclavado.
- [x] Esquemático 2D SVG vivo con selección bidireccional 2D ↔ 3D y exportación **KiCad 10 (`.kicad_sch`)** verificada con `kicad-cli.exe 10.0.3` (`sch export svg` + `sch erc`, 0 errores).
- [x] **Arduino Uno virtual (ATmega328P AVR)** con cargador Intel `.hex`, UART0, PWM, ADC 10-bit, sensores (HC-SR04, NTC, LDR, Servo, Buzzer, LCD 16x2) y acoplamiento eléctrico directo a la protoboard (`ARD:D0..A5`).
- [x] Catálogo completo y rúbrica automática de las **10 prácticas TEC EL-2110 (14 configuraciones + Proyecto 1 LM3914)**.
- [x] Refactorización D2 de `lab_gui.exe` sobre `lab_circuit.h` y corrección visual GLB (`POWER_INSERTO` retirado, bumper gris neutro en GDM-8341).

## Mejoras futuras opcionales (fuera del bloque actual)
- Confirmar variante exacta del generador **Hantek HDG3000B** desde fotografía de su etiqueta trasera en TEC San Carlos.
- Evolucionar los macromodelos conductuales de `NE555` y `LM3914` hacia subcircuitos SPICE a nivel de transistor interno si se requiere análisis de conmutación sub-nanosegundo.
- Añadir análisis AC de barrido en frecuencia (diagramas de Bode en magnitud/fase) directamente sobre el panel del osciloscopio.
- Re-evaluar emulación de firmware GDS-1000B únicamente si en el futuro se dispone de soporte hardware/FPGA para `gw-lcdc` / `gds_iofpga` (actualmente `BLOCKED`).
