# METROLOGY.md — Cadena metrológica de los instrumentos

1. **Los instrumentos están dentro del circuito netlist MNA**: ninguna lectura se toma directamente del nodo ideal sin cargar el circuito.
2. **GW Instek GDS-1202B (`src/engine.cpp`, `src/lab_circuit.cpp`)**:
   - Impedancia de entrada en el solver: `1 MΩ // 14 pF` en ficha nominal (~`16 pF` con sonda `1×`, `10 MΩ` con sonda `10×`).
   - En el hito `10 V / 1 MΩ / 1 MΩ`: `5.000000 V` sin carga (`4.999998 V` medido), `3.333333 V` con sonda `1×` (`3.333332 V`), `4.761905 V` con sonda `10×` (`4.761902 V`), y `3.225806 V` cuando sonda `1×` y DMM `10 MΩ` cargan simultáneamente (`3.225805 V`).
   - Cadena de adquisición (`acquireScopeChannel`): acoplo `DC` / `AC` / `GND`, filtro pasabajos de `20 MHz`, cuantización de 8 bits en `±4 div` (`screen_attn` solo multiplica la traza y nunca modifica la carga física), más FFT con ventana Hann (`computeFFT`).
3. **GW Instek GDM-8341 (`measureDmm`, `dmmShuntOhms`, `dmmInputOhms`)**:
   - Display dual de `50,000` cuentas con detección `"OL"` fuera de rango (`>1000 V`).
   - Resistencia de entrada en voltaje: `10 MΩ` (`11.1 MΩ` / `10.1 MΩ` según escala).
   - Resistencia shunt real dependiente de rango en corriente: `100 Ω` (`≤5 mA`), `1 Ω` (`50–500 mA`) y `0.05 Ω` (`5–10 A`).
4. **Hantek HDG3000B serie**: Impedancia de salida serie `50 Ω` integrada en el modelo equivalente del generador.
5. **Térmica (`computeThermal`)**: Disipación Joule $P = V \cdot I$, elevación térmica $T_j = T_{amb} + P \cdot R_{\theta JA}$ y banderas `hot` / `damaged`.
