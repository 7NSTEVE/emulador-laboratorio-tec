# PHYSICS_ENGINE — modelos físicos y su validez

| Fenómeno | Modelo | Dónde | Validez / límites |
|---|---|---|---|
| Ohm, Kirchhoff | internos al MNA | `engine.cpp` | exacto dentro del error numérico (Gmin) |
| Transitorio RC/RL | EDO discretizada backward-Euler | motor | error O(dt); τ=RC verificado a 0.3 % con dt=τ/100 |
| Diodo | Shockley + NR | motor | Is/n de 1N4148; sin Rs ni capacidad de unión |
| Calentamiento | P = V·I por componente; aviso si P > potencia nominal (R: 0.25 W, D: 0.2 W) | GUI (diagnóstico) | **no** hay red térmica ni daño acumulado: solo detección instantánea |
| Resistencia de cable | 0.053 Ω/m (AWG 22) × longitud aprox. + 0.005 Ω | GUI | longitud estimada de la geometría en pantalla + holgura |
| Capacitor real | C + ESR según valor (0.3–2 Ω provisional) | GUI | falta ESL, fuga y polaridad inversa como daño (solo aviso) |
| Tolerancia de R/C | valor real = nominal × (1 ± tol) pseudoaleatorio determinista por componente | GUI | R preset 1 %, colocada 5 %; C 20 % |
| Maxwell / campos | no implementado | — | fuera de alcance; modelos concentrados |

## Lo que NO se modela todavía (honesto)

Temperatura de unión, deriva térmica, envejecimiento, saturación magnética,
histéresis, reflexión en líneas, ruido espectral, Monte Carlo. Están en
`BACKLOG.md` con su criterio de aceptación; no se dan por hechos.
