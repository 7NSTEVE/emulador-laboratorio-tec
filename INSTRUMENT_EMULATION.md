# INSTRUMENT_EMULATION — cómo se emula cada equipo

Principio: **el instrumento entra en la netlist** (`solveBench()` en `src/lab_circuit.cpp` y exportador SPICE). La lectura se deriva del circuito ya modificado por el instrumento, nunca de valores ideales.

## GW Instek GDS-1202B (osciloscopio) — modelo confirmado

- 2 canales independientes (`CH1` amarillo, `CH2` cian) + canal **Math** (Fase 1/2: `CH1 - CH2`, `CH1 + CH2`), puntas y pinzas GND ubicables sobre la protoboard 3D.
- Carga eléctrica real: `off` (desconectado), `bnc` (`1 MΩ ∥ 14 pF`), `1x` (`1 MΩ ∥ 46 pF`), `10x` (`10 MΩ ∥ 10 pF`).
- Atenuación de pantalla (`1x`/`10x`) desacoplada de la sonda física; escala `V/div`, `s/div`, posición vertical/horizontal, trigger por flanco/nivel/fuente, acoplamiento `DC/AC/GND`, `Invert`, `BW 20 MHz`, `Run/Stop/Single`, `Autoset`, `Sample/High-Res`, `FFT` (Hann), cursores `ΔT / 1/ΔT / ΔV`, aislador de tierras y exportación `.CSV`/`.PNG`.

## GW Instek GDM-8341 (multímetro) — modelo confirmado

- Modos: `DCV`, `ACV`, `DCI`, `ACI`, `OHM`, `CONT` (pitido < 50 Ω), `DIODE`, `CAP`, `FREQ`, `HOLD`, `REL`, `2ND`, autorango / rango manual (50,000 cuentas, doble VFD).
- Cargas reales: `10 MΩ` (`11.1 MΩ` / `10.1 MΩ` por rango) en voltaje; shunts `100 Ω` / `1 Ω` / `0.05 Ω` en corriente; `1 mA` en óhmetro/diodo.

## GW Instek GPE-2323 (fuente DC dual) — modelo confirmado

- 2 canales `0–32 V` / `0.01–3.2 A`, resistencia interna `0.05 Ω`, limitación real `CV/CC` y modos con relés internos `Independent`, `Series` (hasta 64 V entre `CH1+` y `CH2-`) y `Parallel` (doble límite de corriente).

## Hantek HDG3000B (serie) — variante exacta por confirmar ⚠️

- Confirmada la serie `HDG3000B`; submodelo exacto pendiente de etiqueta trasera física.
- Ondas `sine`, `square`, `triangle`, `ramp`, `noise`; frecuencia, amplitud `Vpp`, offset, fase, duty, impedancia de salida real `50 Ω` y calibración `HighZ / 50Ω`.

## Nivel de emulación

Emulación **conductual/funcional determinista** basada en manuales y fichas técnicas. **No** ejecuta firmware del fabricante dentro del simulador (ver `docs/GDS1000B_FIRMWARE_VM_STATUS.md` para el experimento aislado de VM).
