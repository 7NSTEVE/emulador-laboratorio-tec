# Especificación Maestra — Catálogo Versionado y Suite Multidominio TEC Plan 809 (Plan v4)

_Fecha de verificación: 2026-12-13 · Árbol canónico: `D:\Proyectos\Emulador Electrónica` (`master`)_

## 1. Alcance Arquitectónico

La Suite de Laboratorio Virtual de Ingeniería Electrónica del TEC extiende el núcleo EL-2110 con datos versionados y modelos educativos identificados (`data/catalog/*.json`) y motores físicos multidominio en C++23 (`src/catalog/master_catalog_db.*`, `src/physics/multidomain_engines.*`). Ninguna familia se limita a listas cerradas en código fuente ni se declara con paridad completa si faltan capas por verificar.

### 1.1 Bases de Datos Versionadas (`data/catalog/`)

| Archivo | Esquema | Contenido Verificado | SHA-256 |
| --- | --- | --- | --- |
| `data/catalog/master_catalog_v4.json` | `tec.catalog-db/4.0` | `49` fichas de componentes, instrumentos y sistemas en `36` familias agrupadoras con `13` banderas explícitas por capa (`626/637` activas + `11` justificadas en `layerApplicability` = `0` sin justificar), referencia técnica (`datasheetRef`), estado honesto (`49` `SIMULATED_VERIFIED`, `0` `PARAMETRIC_MODEL`, `0` `CATALOG_SPEC_PENDING_SOLVER`, `49/49` con `physicsModel: true`) y `limitations` explícitas (revisión `4.0.2`, 2026-12-16; paridad comercial Lote 1+2 `93` referencias / `18/463` filas `reference_verified`) | `e47661ac5608f9a20fd95e689ad72a5bcd692a0adf970f1096b5d92ef1b3e654` |
| `data/catalog/materials_v4.json` | `tec.materials-db/4.0` | `48` materiales físicos parametrizados en `16` familias representadas, incluyendo TDS de fabricante verificados por SHA-256 local y rango numérico en `mat_flux_rosin` (`900 kg/m³`), `mat_ipa`, `mat_adhesive_epoxy_ca`, `mat_solder_sn63pb37`, `mat_solder_sn60pb40`, `mat_solder_sac305` y `mat_solder_snbi` (revisión `4.0.2`, 2026-12-16) | `3c65f56ade730dad4cc1b6f90c37cc08f8919cada1c882ee84bc4b6e1b48d75b` |
| `data/catalog/plan809_traceability_v4.json` | `tec.plan809-traceability/4.0` | `19` laboratorios virtuales (`18` de ingeniería electrónica + banco de Física General II/III), `32` cursos/agrupadores del Plan Oficial 809 del TEC (`EL2110`..`EL5610`, `ELECTIVAS`, `FI1102`, `FI2103`) con 59 relaciones curso–laboratorio recíprocas y `18` dominios de software de referencia | `6073c5a6ce7d79acdd44d54488c59cbd1c76a05ac7466491853999fc5abc2443` |
| `data/catalog/fault_taxonomy_v4.json` | `tec.fault-taxonomy/4.0` | `14` categorías de avería y `16` herramientas de banco/reparación catalogadas; 16 de 16 herramientas con al menos una acción 3D verificada; cada una tiene un alcance acotado | `1a6fe469409cab9ad9dd60cd524f18ed3a7dc902c9a04d74063bd066be1d4910` |

La integridad estructural, enlaces recíprocos curso↔laboratorio y reglas de honestidad de las `13` capas se validan automáticamente en CTest (`catalog_v4_schema_validate` -> `tools/validate_catalog_v4.py`, `fails=0`). Adicionalmente, el ámbito extendido de referencia por secciones reside en `data/catalog/expansion_scope.json` y se audita mediante `tools/tec_v3/lab_exchange.py`.

## 2. Cobertura de 19 Laboratorios y Trazabilidad Plan Oficial 809 (`32` Cursos)

| Código | Curso o agrupador | Laboratorios asociados |
|---|---|---|
| `EL2110` | Laboratorio de Mediciones Electricas | `lab_electrical_measurements`, `lab_dc_ac_circuits` |
| `EL2113` | Circuitos Electricos en Corriente Continua | `lab_dc_ac_circuits` |
| `EL2111` | Laboratorio de Circuitos Electricos | `lab_dc_ac_circuits`, `lab_electrical_measurements` |
| `EL2114` | Circuitos Electricos en Corriente Alterna | `lab_dc_ac_circuits` |
| `EL2207` | Elementos Activos | `lab_analog_electronics` |
| `EL3212` | Circuitos Discretos | `lab_analog_electronics` |
| `EL3215` | Laboratorio de Electronica Analogica | `lab_analog_electronics`, `lab_electronic_repair` |
| `EL3307` | Diseno Logico | `lab_digital_electronics` |
| `EL3216` | Circuitos Integrados Analogicos | `lab_analog_electronics` |
| `EL3310` | Diseno de Sistemas Digitales | `lab_digital_electronics`, `lab_computer_architecture` |
| `EL4513` | Teoria Electromagnetica I | `lab_electromagnetism` |
| `EL4703` | Senales y Sistemas | `lab_signals_systems` |
| `EL3217` | Taller de Diseno Analogico | `lab_analog_electronics`, `lab_pcb_fabrication`, `lab_electronic_repair` |
| `EL3313` | Taller de Diseno Digital | `lab_digital_electronics`, `lab_microcontrollers` |
| `EL4201` | Procesamiento Electronico de Potencia | `lab_power_electronics`, `lab_renewable_energy` |
| `EL4419` | Análisis y control de sistemas lineales | `lab_automatic_control` |
| `EL4514` | Teoria Electromagnetica II | `lab_electromagnetism`, `lab_telecommunications` |
| `EL4314` | Arquitectura de Computadoras I | `lab_computer_architecture` |
| `EL5408` | Control Automatico | `lab_automatic_control` |
| `EL5409` | Laboratorio de Control Automatico | `lab_automatic_control`, `lab_robotics_automation` |
| `EL5513` | Comunicaciones Electricas I | `lab_telecommunications`, `lab_signals_systems` |
| `EL5521` | Comunicaciones Electricas II | `lab_telecommunications` |
| `EL5522` | Taller de comunicaciones eléctricas | `lab_telecommunications`, `lab_electromagnetism` |
| `EL5610` | Taller integrador | `lab_microcontrollers`, `lab_pcb_fabrication`, `lab_robotics_automation`, `lab_mechanical_cad`, `lab_biomedical_electronics`, `lab_electronic_repair` |
| `ELECTIVAS` | Electivas y graduación (agrupador interno) | `lab_microelectronics_vlsi`, `lab_biomedical_electronics`, `lab_renewable_energy`, `lab_robotics_automation`, `lab_mechanical_cad` |
| `FI1102` | Física general II | `lab_general_physics`, `lab_electromagnetism` |
| `FI2103` | Física general III | `lab_general_physics`, `lab_electromagnetism` |
| `EL1100` | Introduccion a la Ingenieria Electronica | `lab_electrical_measurements`, `lab_dc_ac_circuits` |
| `EL1200` | Introduccion a la Electronica | `lab_dc_ac_circuits`, `lab_analog_electronics` |
| `EL4702` | Probabilidad y Estadistica | `lab_signals_systems` |
| `EL4607` | Normalizacion Tecnica | `lab_pcb_fabrication`, `lab_electrical_measurements` |
| `EL5609` | Formulacion de Proyectos | `lab_pcb_fabrication`, `lab_mechanical_cad` |

## 3. Reglas de Honestidad de 13 Capas

Cada entrada del catálogo declara explícitamente las 13 capas: `visual3d`, `materialDims`, `package`, `symbol`, `footprint`, `pinout`, `electrical`, `physicsModel`, `thermalMech`, `parasitics`, `faults`, `datasheet`, `automatedTests`.

- El esquema describe 637 banderas (49 × 13): 607 afirmativas y 30 negativas. `visual3d` se declara en las 49 fichas con portadores/mallas procedimentales dedicadas, sin afirmar que todas las variantes comerciales de cada ficha tengan carcasa física calibrada.
- Ninguna entrada con estado `CATALOG_SPEC_PENDING_SOLVER` puede marcar `physicsModel: true`.
- Toda entrada con estado distinto de `SIMULATED_VERIFIED` declara `limitations` concretas con causa e impacto.
- Ningún modelo genérico sustituye silenciosamente a una referencia comercial sin marcarlo en su ficha.
- Las `4` entradas previamente pendientes de solver especializado ahora disponen de motores nativos ejecutables en C++23 (`physicsModel: true`); los escenarios acotados EM y PLC se verifican por prueba, mientras TCAD y CAD persisten como modelos paramétricos. No equivale a paridad de familia ni a una herramienta industrial completa:
  1. `rf_telecom_em_2d` → FDTD Yee volumétrico 3D (cavidad PEC `TE101`, error `0.051 %`) + Laplace 3D SOR (`parallel_plate_3d`, esferas concéntricas).
  2. `ctrl_robotics_plc_trms` → Runtime IEC 61131-3 nativo con Structured Text (`ST`) + Ladder (`LD`), `TON`/`TOF`/`TP`, `CTU`/`CTD`, `R_TRIG`/`F_TRIG`, `SR`/`RS` y secuencia estrella-triángulo (`src/control/plc_runtime.*`).
  3. `vlsi_cmos_pdk_stdcell` → Proceso TCAD (oxidación Deal-Grove seca/húmeda, implantación LSS + difusión Crank-Nicolson, litografía Rayleigh 193 nm) + codificador/decodificador binario Calma GDSII v6.0 con DRC de anchura/separación y LVS topológico acotado al inversor CMOS rectangular de referencia (`src/physics/multidomain_advanced.cpp`).
  4. `cad_enclosure_f3d_stl` → Kernel B-Rep paramétrico nativo con exportación ISO 10303-21 STEP AP214 (topología Euler válida), STL binario hermético y disipador térmico $R_{\theta,sa}$ (`src/importers/cad_brep_step.*`).

### Alcance extendido separado

La validación oficial curso–laboratorio del catálogo maestro no implica
paridad del alcance extendido: las 27 secciones acumulan 463 filas (409 con
verificación genérica, 3 parciales y 51 especificadas). No se verificó la
paridad de referencias comerciales particulares del ámbito extendido.
`tools/tec_v3/lab_exchange.py plan --require-complete` señala esa brecha
aunque el validador estructural V4 y sus 59 parejas curso–laboratorio pasen.

## 4. Motores Físicos y Paramétricos Implementados y Verificados

### 4.1 Generador Paramétrico IEC 60063 (`E3..E192`) y Física Térmica (`src/catalog/master_catalog_db.cpp`)
- Ajuste a series comerciales `E3`, `E6`, `E12`, `E24`, `E48`, `E96`, `E192`, tolerancias `0.01 %..20 %`, potencias de 0,001 a 1000 W, parásitos (`ESL`, `ESR`, capacitancia parásita), código de colores IEC 60062 (3, 4 y 5 bandas; al 20 % se omite la banda de tolerancia si el valor es representable) y marcado SMD (`3/4` dígitos / EIA-96). Se verifican los casos representativos, no mediciones de banco de todas las combinaciones. [Series de referencia Vishay](https://www.vishay.com/docs/28372/e-series.pdf), [codificación EIA-96 de Bourns](https://www.bourns.com/docs/product-datasheets/cr-a.pdf#page=10).
- Una resistencia de 4,7 Ω al 1 % admite `4R70`; un condensador de 0,47 pF, `R47`. Para 1,21 nF el formato de condensador de dos cifras significativas no alcanza: se devuelve un código vacío, no `122` (1,20 nF). Se comprueba por decodificación cada código emitido entre 12 192 combinaciones de R/C (381 bases × 16 décadas × 2). [IEC 60062](https://webstore.iec.ch/en/publication/65655), [Bourns](https://www.bourns.com/docs/product-datasheets/cwm-q.pdf#page=3) y [Yageo](https://media.digikey.com/pdf/data%20sheets/yageo%20pdfs/ccseries_mlcc_2002.pdf#page=5).
- Estrés térmico dependiente de potencia nominal (`Rth_ja` y temperatura máxima de operación):
  - `1 kΩ ¼ W @ 20 V`: `P = 0.40 W` (`160 %`), `Tj = 97.0 °C` -> `failedOpen = true` (falla abierta por sobrecalentamiento).
  - `1 kΩ 10 W @ 20 V`: `P = 0.40 W` (`4 %`), `Tj = 33.8 °C` -> `failedOpen = false` (operación segura).

Los modelos térmicos por potencia son estimaciones educativas; no constituyen una curva de fabricante para cada cápsula ni reproducen todas las condiciones de montaje.

### 4.2 Física de Pistas PCB, Cables No Ideales, 14 Averías y Expansión a Transistores
- Impedancia característica de microstrip (Hammerstad-Jensen), capacidad de corriente IPC-2221 y resistencia eléctrica del cobre dependiente de temperatura (`α = 0.00393 /°C`) y resistencia térmica axial `L/(kA)` con conductividad fija; no es la resistencia térmica hasta ambiente.
- **Cable cilíndrico macizo**: `build\lab_cli.exe --v4-wire 1:1:20:1e6:2:mat_copper` recibe `longitud_m:diámetro_mm:temperatura_°C:frecuencia_Hz:corriente_RMS_A:material`. Acepta números finitos, longitud y diámetro positivos, temperatura desde −273,15 °C hasta antes de la fusión y resistividad efectiva positiva; frecuencia e intensidad RMS no negativas. En continua, la profundidad pelicular figura como `null`. El ejemplo da `Rdc = 21,3904 mΩ`, `Rac = 87,5810 mΩ`, `Xint = 81,6768 mΩ` y pérdida de `0,350324 W`.
  - La impedancia interna se calcula con `Z/Rdc = z I₀(z)/(2 I₁(z))`, `z = (1+j)·radio/δ`, mediante [fracción continua](https://dlmf.nist.gov/10.33) y [expansión asintótica](https://dlmf.nist.gov/10.40). Se cotejaron 15 puntos en cobre: continua y 14 frecuencias entre 1 μHz y 1 GHz. No incluye retorno, proximidad, aislante ni inductancia externa. Es un cálculo de cable individual; no cambia los puentes ideales de la protoboard.
- Las `14` categorías se ejercitan en circuitos de prueba MNA DC/AC o en el motor acoplado, con su receta desde la taxonomía. Sin intervención, o con una acción que no corresponde, la avería permanece. No son 14 reparaciones físicas interactivas en la escena 3D; las 16 herramientas del catálogo tienen una acción 3D comprobada de alcance didáctico; no se equiparan con las 14 averías interactivas del banco.
- Expansión a nivel de transistores individuales (`CMOS_INV` 2 MOS, `TTL_7400` 4 BJT, `LM741` 20 BJT cotejado vs `ngspice-47`, `TL081` 2 JFET + 14 BJT, `NE555` 23 BJT + escalera 5k-5k-5k, `LM3914` 24 BJT + 10 comparadores) con seis netlists válidas en ngspice-47 y verificación DC. En las 6/6 netlists exportadas, `|ΔV| < 1 mV` frente a MNA (máximo 0,4321 mV en NE555). El seguidor TL081 tiene varias raíces: a ±12 V se inicializa el emisor de Q8 con `.nodeset V(U1_e8)=-11.8` (aprox. 1 mA en 220 Ω sobre VEE). Es una [estimación de arranque](https://ngspice.sourceforge.io/docs/ngspice-manual.pdf#page=322), no una condición impuesta a la salida. Resultado: 1,001096 V en ngspice y 1,001086 V en MNA. Sin estimación, ngspice-47 obtuvo 1,283327 V. La prueba `v4_spice_exports_tests` informa ambas corridas. Es una expansión didáctica, no equivalencia del silicio. Además hay `6` semiconductores/activos MNA nativos (`JfetN` 2N5457 cotejado vs `ngspice-47`, `Varactor` BB833 AC, `Photodiode` BPW34, `TunnelDiode` Esaki NDR, `AnalogSwitch` CD4066 y `Regulator` LM7805).

### 4.3 Motores Multidominio (`src/physics/multidomain_engines.cpp`)
- **Electromagnetismo 2D (`solveElectrostatic2D`, `solveMagnetostatic2D`)**:
  - Laplace 2D mediante Red-Black SOR con corrección de celda cortada Shortley-Weller e integración de flujo de Gauss. Poisson añade densidad volumétrica uniforme `ρ` (C/m³) sólo para placas: lados aislados, placa inferior a tierra y superior al voltaje indicado. La densidad se especifica en C++, CLI (`--v4-rho-c-m3`), MCP (`rho_c_m3`) o panel QML (`ρ (C/m³)`); se omite para obtener `ρ=0`. Este parámetro sólo se ofrece para placas, con `εr ≥ 1`.
    - Placas paralelas: error relativo `0.000 %` frente a solución analítica. En Laplace se calcula la respuesta a 1 V y se escala al sesgo solicitado: a 0 V el campo y la energía son nulos, no así la capacitancia diferencial.
    - Cable coaxial 2D: error relativo `0.028 %` frente a `2πε / ln(b/a)`. El campo máximo se estima en la superficie interior, no en el contorno intermedio usado para integrar la carga.
  - Biot-Savart numérico 3D para alambre recto, espira circular y bobinas de Helmholtz (`error < 0.5 %` respecto a solución cerrada). Se conserva el signo de la corriente: para un hilo a −2 A y distancia de 50 μm se obtiene −7,99973 mT frente a −8 mT.
- **Máquina CC Acoplada Eléctrico-Mecánico-Térmico (`simulateDcMotorCoupled`)**:
  - Integración acoplada de corriente de armadura, velocidad angular, fuerza contraelectromotriz, par electromagnético y temperatura de devanado.
  - Condición nominal (`12 V`, `0.01 N·m`): `ω = 114.9 rad/s`, `thermalTrip = false`.
  - Rotor bloqueado (`lockedRotorFault = true`, `8 s`): `ω = 0.0 rad/s`, `finalTempC = 134.9 °C`, `thermalTrip = true`.
  - El balance RK4 integra energía de entrada, pérdidas en cobre y rozamiento, trabajo de carga y energía magnética y cinética. Se separa calor almacenado y disipado. Frente a DOP853 se verifican ambos escenarios; el residuo electromecánico medio es 1,72 μW en marcha y 0,43 μW con rotor bloqueado.
- **Electrónica de Potencia y Sistemas Trifásicos (`simulatePowerConverter`, `analyzeThreePhaseNetwork`)**:
  - Simulación transitoria de conmutación para convertidores `Buck`, `Boost` y `Buck-Boost` con detección de régimen `CCM`/`DCM` en ventana estacionaria (`Buck 12 V, D=0.5, R=10 Ω` -> `Vout ≈ 5.715 V`, `CCM`). El ajuste de duty respeta los flancos; se verificó el balance de entrada/salida también en DCM. Para Buck-Boost se informa la magnitud de salida. Las tres topologías se cotejaron a 12 V y D = 0,5 con cargas de 10 y 250 Ω contra una solución independiente por exponencial de matriz, cruce de corriente cero y cuadratura (error relativo máximo 3,64 × 10⁻⁶).
  - Análisis fasorial trifásico en configuraciones estrella (`Y`) y triángulo (`Δ`), factor de potencia y desequilibrio de neutro. Se separa tensión de línea de tensión en la rama y la estrella supone un neutro ideal conectado. No simula neutro flotante.
- **Microelectrónica VLSI (`simulateVlsiCmosInverter`)**:
  - Curva de transferencia CMOS (modelo Shichman-Hodges), márgenes de ruido `NM_H`/`NM_L`, retardo Elmore RC y comprobación DRC de geometría mínima. Se resuelven los dos puntos de pendiente −1 y se evalúan los niveles garantizados `VOH = Vout(VIL)` y `VOL = Vout(VIH)`. A 1,8 V: `VIL = 0,759648 V`, `VIH = 1,008263 V`, `NM_L = 0,643430 V`, `NM_H = 0,675843 V` y Elmore = 19,2 ps. Se rechaza `VDD ≤ Vtn + |Vtp|`: este modelo no cubre inversión débil.
- **Electrónica Biomédica Educativa (`simulateEcgAd8232`)**:
  - Cadena sintética `AD8232` con filtrado Notch 60 Hz y detección didáctica de picos QRS/BPM por umbral y período refractario (no Pan–Tompkins completo), etiquetada explícitamente `educationalOnly = true`, `clinicallyValidated = false`.
- **Banco de Física General II y III (`simulatePhysicsExperiment`)**:
  - Oscilador armónico amortiguado (`shm`), efecto Venturi (`venturi`), ciclo termodinámico de Carnot (`carnot`) y ecuación de lentes delgadas (`optics`, objeto a 2,5 f en el escenario actual).
- **Temporización Digital Avanzada (`analyzeDigitalTiming`)**:
  - Retardos de propagación `tPLH`/`tPHL` dependientes de familia lógica (`74LS`, `74HC`, `CD4000`), violaciones de `setup`/`hold` (metaestabilidad -> `Logic::X`), contención de bus (`0` vs `1` -> `Logic::X`) y riesgos estáticos (glitches).

**Evidencia §§4.1–4.3**: [165 verificaciones nativas del catálogo y motores](../evidencias/expansion_tec/plan_v4_20261213/cierre-integral/fisica-maestro-nativo.json) y [157 casos CLI con argumentos, referencias, tolerancias, resultados y SHA-256](../evidencias/expansion_tec/plan_v4_20261213/cierre-integral/fisica.json). Son pruebas de software; no constituyen mediciones de banco.

### 4.4 Motores Especializados y Arquitectura de Procesadores (`src/physics/multidomain_advanced.cpp`, `src/control/plc_runtime.*`, `src/importers/cad_brep_step.*`, `src/mcu/arm_cortex_m.*`, `src/mcu/riscv_cpu.*`)
- **Electromagnetismo Volumétrico 3D (`solveEm3dFdtdCavity`, `solveElectrostatic3D`)**: cavidad PEC 3D Yee FDTD (modo `TE101` con error `0.051 %` vs analítico) y Laplace 3D SOR (`parallel_plate_3d`, esferas concéntricas `< 3 %`).
- **Automatización Industrial PLC subconjunto de IEC 61131-3 (`src/control/plc_runtime.*`)**: intérprete Structured Text (`ST`) + evaluador Ladder (`LD`) con bloques `TON`/`TOF`/`TP`, `CTU`/`CTD`, `R_TRIG`/`F_TRIG`, `SR`/`RS` y ciclo de arranque motor estrella-triángulo (`Y→Δ`). `ladder_blocks` comprueba ambos lenguajes por escaneo, incluidos valores de salida, carga y prioridades; no es una implementación general de toda IEC 61131-3.
- **VLSI Process TCAD y GDSII v6.0 (`simulateVlsiProcessTcad`, `generateAndVerifyGdsii`)**: oxidación Deal-Grove seca/húmeda, implantación LSS + difusión Crank-Nicolson, resolución Rayleigh 193 nm y flujo binario Calma GDSII v6.0 (emisor, parser, DRC de ancho y separación, y LVS topológico para el patrón CMOS rectangular de referencia, no PDK/LVS general).
- **ICs Analógicos RF (`simulatePllCd4046`, `simulateDdsAd9833`, `simulateAd633Multiplier`)**: PLL `CD4046` (enganche de fase/frecuencia), DDS `AD9833` (acumulador 28 bits + ventana Blackman-Harris SFDR) y multiplicador analógico `AD633` (AM con portadora y DSB-SC diferenciadas). La prueba espectral se hace sobre el modelo paramétrico, no con un SPICE a transistores del integrado.
- **CAD B-Rep Paramétrico (`src/importers/cad_brep_step.*`)**: generación de sólidos cerrados (carcasa electrónica y disipador con aletas) exportados a ISO 10303-21 STEP AP214 (invariante Euler $V-E+F=2$) y STL binario hermético + cálculo térmico $R_{\theta,sa}$. El invariante Euler se aplica por sólido (2), no a todo el ensamblaje desconectado; verificación topológica independiente en carcasa de 9 sólidos y disipador de 13. El STL es una envolvente única.
- **Microarquitectura (`src/mcu/riscv_cpu.*`, `src/mcu/arm_cortex_m.*`, `src/mcu/arduino_uno.*`)**: subconjunto RISC-V RV32IMF + Zicsr con RV32F que incluye FMA, FCLASS, FMIN/FMAX, cinco modos de redondeo y banderas acumuladas FFLAGS/FCSR + M/S/U + Sv32 MMU/TLB + BHT 64×2b + L1 I/D; sin paginación de instrucciones del ensamblador ni RAM física sobre 4 GiB en el simulador; ARM Cortex-M0/M3 educativo con Thumb-16 y un subconjunto Thumb-2 (BL y MOVW/MOVT), NVIC didáctico de 32 IRQ, SysTick, GPIO y UART; simulador de jerarquía L1/L2 + SDRAM; ATmega328P con SPI (`W25Q128`), EEPROM 1 KB, `PCINT0..2`/`INT0-1` y 5 esclavos I2C (`0x27`, `0x50`, `0x68`, `0x76`, `0x3C`).

## 5. Puntos de Entrada Reales (CLI, LabBridge, MCP, QML y Portable)

1. **CLI**: catálogo, síntesis pasiva, trazabilidad, pista PCB y cable circular, física, motor y convertidores, fallas/recetas, EM2D/EM3D, red trifásica, temporización digital, ECG educativo, PLC, TCAD/GDSII, RF, CAD STEP/STL, ARM y jerarquía de memoria. Se conservan los comandos base y los argumentos nuevos se ejercitan con valores no predeterminados.
2. **Qt/QML**: los 17 métodos del alcance original tienen consumidores de vista en **Cursos TEC → Catálogo v4** y **Análisis → Avanzado**. El catálogo admite búsqueda, filtros por curso/laboratorio y muestra los límites declarados por ficha.
3. **MCP**: paridad de las 13 herramientas del alcance v4 entre servidor vivo y puente sin interfaz, incluyendo parámetros no predeterminados, argumentos inválidos y acciones de reparación omitidas frente a vacías.
4. **Portable**: verificación aislada del ejecutable, ngspice, catálogo y puente MCP arrancado desde otro directorio. Se excluye `Recursos Drive TEC/`; los tamaños y hashes se registran en el informe de cada construcción.

## 6. Evidencia de verificación

La ronda base de esta sección corresponde al árbol canónico y a los binarios Release de esa revisión, no
sólo a la presencia de código. Los resultados que dependen del entorno se
mantienen separados de los resultados del solver.

| Bloque | Resultado | Alcance comprobado |
| --- | --- | --- |
| Catálogo y trazabilidad | 49 fichas, 47 materiales, 19 laboratorios, 27 cursos, 14 averías; validador con 0 fallos | 559 consultas CLI: 50 parejas oficiales, 463 no oficiales vacías, y los 46 filtros individuales. En MCP sin ventana pasaron 4 comprobaciones de cruce. |
| Motor maestro multidominio | 140/140 | Series, EIA-96, térmica, microstrip, averías aisladas y expansión de CI, además de potencia, física, electromagnetismo y temporización. |
| Motores especializados | 59/59 | EM3D, simulación por escaneos de PLC (ST y LD), TCAD/GDSII, RF y CAD. Dos STEP con comprobación de topología por sólido en la evidencia adicional. |
| Electrostática y motores por CLI | 27 casos multidominio y 91 adicionales de Poisson | Carga uniforme positiva/negativa, regresión a Laplace, valores inválidos; los límites de cada escenario se mantienen en §4. |
| Ngspice independiente | 6/6 netlists interpretan y resuelven `.op` | 5/6 tensiones coinciden con MNA a menos de 1 mV; raíz alternativa del TL081 documentada. [Evidencia](../evidencias/expansion_tec/plan_v4_20261213/ngspice-expansion.json). |
| Digital, AVR y otros cruces | 871/871 digital/RISC‑V; 96/96 AVR; 16/16 HEX; 101/101 control/SLX; 58/58 JS | Subconjuntos de arquitectura y firmware educativos; el ensayo HEX incluye un caso de fuente inválida reclamado por el test. |
| Integración CLI/Qt/MCP | 12/12 pruebas del núcleo y 9/9 de aceptación Release | MCP sin ventana y en vivo; en vivo asignó y rechazó huellas KiCad de instancia y verificó AREF/LCD mediante sus datos reales. [Núcleo](../evidencias/expansion_tec/plan_v4_20261213/nucleo-ctest.txt) · [Aceptación](../evidencias/expansion_tec/plan_v4_20261213/ctest-v4-aceptacion-estable.txt). |
| Vista Qt | [Catálogo](../evidencias/expansion_tec/plan_v4_20261213/plan-v4-catalogo.png), [Avanzado claro](../evidencias/expansion_tec/plan_v4_20261213/plan-v4-avanzado-claro.png) y [oscuro](../evidencias/expansion_tec/plan_v4_20261213/plan-v4-avanzado-oscuro.png) | Capturas nativas 1920×1080, con SHA y cero errores de carga QML en la sesión. Los solvers se comprobaron aparte vía CLI, MCP y CTest. |
| Portable final | `dist/Emulador-TEC-EL2110-v4`, 1525 archivos, 167051401 B; `PORTABLE_VERIFY_OK` | En una carpeta limpia desde otro directorio: cuatro catálogos con SHA idéntico, MCP devolvió 14 fichas EL2110, ngspice autocontenido y arranque con capturas GUI/3D. |

Los 13 contratos MCP del V4 están en [MCP_SPECIFICATION.md](../MCP_SPECIFICATION.md).
La pasada comprobó 65 nombres en el servidor sin ventana y 120 al conectarse
al vivo por stdio (117 nativos, más tres de conexión de ese puente).
`list_kicad_footprints` enumera **20 asociaciones** verificadas, no 20
geometrías distintas.


### Resultado de CTest de la ronda base

**50 aprobadas de 51 seleccionadas** de las 52 registradas. Fallidas:
`gds_parity_tests`. Omitidas por CTest: `ninguna`.
No se seleccionó la prueba independiente `lab3d_external_os_input_tests`
de inyección de ratón del sistema operativo. La ronda de Qt verificó
126/126 comprobaciones y
114/114 despachos a
controles, y el encaje 33/33.
[Suite íntegra seleccionada](../evidencias/expansion_tec/plan_v4_20261213/ctest-v4-final.txt) ·
[Resumen SHA-256 y resultados](../evidencias/expansion_tec/plan_v4_20261213/resultado-final.json).

En la [paridad auxiliar GDS](../evidencias/expansion_tec/plan_v4_20261213/paridad-gds.md)
la VM respondió y pasaron 15/16 comprobaciones; los clics/rueda Win32 no
cambiaron los valores leídos del firmware (causa aún sin aislar). En la
comparación numérica, 207/208 valores quedaron dentro de tolerancia y
subsiste una diferencia de fase. Esto no es paridad del instrumento físico.


## 7. Cotejo de cierre por sección

| Sección | Evidencia y estado |
| --- | --- |
| 1–3: actas del catálogo, capas y plan | Validación de los cuatro JSON y las 59 parejas de la edición vigente. La matriz CLI verifica la proyección en ambos sentidos; véase §9. |
| 4.1–4.2: síntesis, térmica, pistas, averías e IC | Pruebas Master y nodos SPICE reales. Quedan modelos educativos; TL081 tiene más de un punto de operación, y las recetas ensayadas no equivalen a reparar el banco 3D activo. |
| 4.3: motores multidominio | Verificados los escenarios y entradas documentados, incluyendo Poisson uniforme por CLI, conversiones, Y/Δ con neutro ideal, ECG sintético y temporización. No extrapolar a casos fuera del escenario. |
| 4.4: motores especializados y CPU | Pruebas de los bloques PLC en ST/LD, EM3D, TCAD/GDS, RF, ISA educativa, STEP y STL. Archivos de evidencia: [carcasa STEP](../evidencias/expansion_tec/plan_v4_20261213/cad/enclosure.step), [disipador STEP](../evidencias/expansion_tec/plan_v4_20261213/cad/heatsink.step) y [salida Ladder](../evidencias/expansion_tec/plan_v4_20261213/plc-ladder-blocks.json). |
| 5: acceso y distribución | CLI, Qt y dos rutas MCP verificados según los casos de §6. Portable final verificado desde carpeta limpia. |
| 6: evidencia | Informes descritos arriba; **no es una suite global sin fallos ni cobertura completa de hardware**. |

Las 16 herramientas tienen un caso 3D acreditado en su banco didáctico. No se verificó paridad física de todos los modelos comerciales. El alcance extendido y la paridad comercial
o de firmware se mantienen como pendientes separados. Ningún estado
`SIMULATED_VERIFIED` certifica un banco físico ni todas sus variantes.

## 8. Pinza ESD: reposición virtual del GDM-8341

En la práctica 7, la conexión errónea al borne de mA dispara el fusible simulado. El fallo se conserva al pasar a la práctica 6. En 3D, retire ambas puntas y abra **Pinza ESD · Fusible mA**. Retire el cartucho averiado, tome el repuesto y encájelo en los contactos. Sólo **Confirmar** cambia el fusible; cerrar o cancelar mantiene el circuito tal como estaba. Al reconectar, el banco vuelve a indicar **15,103 mA**. Es un corte didáctico, no una reproducción del interior del equipo físico.

- Motor: una guardia común a la reposición directa y a la global; quedan bloqueadas con roja, COM o ambas conectadas. El fusible de la protoboard es independiente. El banco 2D puede retirar y volver a poner las puntas y reparar con la misma guardia, sin la escena didáctica.
- Qt a 1280×720, Ligera: **13/13** en el flujo de fusible, con eventos para los objetos 3D, cuatro puntos de cancelación, sesión interrumpida por una punta reconectada y ambos contactos encajados dentro de la tolerancia de 0,05 mm del modelo.
- [Pinza y repuesto](../evidencias/expansion_tec/plan_v4_20261213/pinza-esd/conciliado-ligera/18c_tweezers.png) · [contactos encajados](../evidencias/expansion_tec/plan_v4_20261213/pinza-esd/conciliado-ligera/18d_seated.png) · [lectura restablecida](../evidencias/expansion_tec/plan_v4_20261213/pinza-esd/conciliado-ligera/18e_restored.png) · [reporte Qt](../evidencias/expansion_tec/plan_v4_20261213/pinza-esd/conciliado-ligera/ui_test_report.json).
- El catálogo marca esta operación de taller, no un manipulador universal ni toda la familia de herramientas. Los 8 tipos con rama de malla genérica sin fixture no se cuentan como piezas con encaje 3D probado.

Reenlace final: 13/13 en Ligera a 1280×720 y 13/13 en Alta a 1920×1080, más el puente MCP completo. [Dimensiones, SHA y controles](../evidencias/expansion_tec/plan_v4_20261213/pinza-esd/verificacion-final.json) · [MCP](../evidencias/expansion_tec/plan_v4_20261213/pinza-esd/mcp-reenlace.txt). La ronda no actualizó el portable de §6 ni certificó toda la suite global.

## 9. Verificación integral del plan

### Catálogo y trazabilidad

La matriz ejecuta 831 comprobaciones sobre el CLI real: 59 pares oficiales aceptados, 549 combinaciones no oficiales vacías, 51 filtros individuales, 118 intersecciones con estado, 3 entradas desconocidas y 51 proyecciones curso/laboratorio. Se corrigieron 13 afiliaciones de curso sin laboratorio alcanzable y 7 afiliaciones inversas. La edición 4.0.2 conserva 32 cursos, 19 laboratorios y 59 asociaciones; las 111 relaciones curso/familia se reparten en 81 directas, 26 alias y 4 referencias tipadas a materiales, no equivalencias comerciales.

### Física, motores y entradas

- Física: 157 casos de CLI (120 resultados y 37 rechazos esperados); motor maestro nativo 165/165. Seis expansiones de IC comprobadas con ngspice-47, todas dentro de 1 mV con la condición inicial explícita de TL081.
- Motores: 89/89 en el ejecutable nativo avanzado y 929/929 en el binario digital/CPU; 6 520 vectores RV32F exactos contrastados con fracciones racionales, incluidas las banderas de excepción. Conserva límites educativos de ISA, PDK, MCU y hardware.
- Entradas: 32 casos CLI y 69 comprobaciones MCP sin interfaz; carga firmada de Poisson por C++, CLI, Qt y MCP. En MCP vivo coincidieron 13/13 esquemas y 48/48 respuestas válidas con el puente sin interfaz; el MCP sin interfaz ensayó 80 casos adicionales de reparación y seis expansiones de CI. El modelo de ferritas, cable, operadores digitales y equipos comerciales queda acotado a sus ensayos declarados.

### Taller 3D

En `build/lab_3d.exe`, el botón **Taller** de la barra inferior abre una placa didáctica aislada y sin alimentación. No cambia la protoboard, el Arduino Uno ni el historial del proyecto. Cerrar descarta la práctica. Las 14 acciones nuevas complementan el calibre y la pinza ESD, con 16/16 herramientas verificadas en un caso concreto, no en todos sus usos:

| Grupo | Acción verificada en la placa didáctica |
| --- | --- |
| ESD | Descarga RC y acceso a chips sólo con pulsera conectada. |
| Corte, pelado y crimpado | Cable AWG 22 de 30 a 24 mm, extremo desnudo de 5 mm y casquillo cerrado. |
| Cautín, desoldador y continuidad | Unión J1, retiro del filete y prueba real del modelo entre A y B: `OL → 0,109 Ω → OL`. |
| Microscopio y cámara IR | Zoom 3× y comparación de temperaturas en J1, R1 y BGA. |
| Aire caliente y estación BGA | Retirar/recolocar R1 y asentar los 16 contactos de la matriz didáctica. |
| Baño ultrasónico | Quitar fundente; bloqueo mientras la placa está a 60 °C o más. |
| Programador | Rechazo de checksum erróneo, grabación Intel HEX y verificación de la imagen de 1 KiB en el AVR aislado, sin ejecutarla. |
| Destornillador | Encaje del tornillo virtual y bloqueo de acceso con la tapa cerrada. |

Prueba Qt nativa: 19/19 en Ligera a 1280×720 y 19/19 en Alta a 1920×1080; 10 capturas en cada modo. La escena es un modelo educativo, no la réplica del interior de un equipo real ni una medición de FPS de laptop.

### Aceptación de esta revisión

- [Cotejo de cada línea](../evidencias/expansion_tec/plan_v4_20261213/cierre-integral/cotejo-linea-por-linea.json), con SHA del plan y la ruta de evidencia correspondiente. Los encabezados y formatos no son pruebas.
- [Núcleo](../evidencias/expansion_tec/plan_v4_20261213/cierre-integral/ctest-nucleo-validado.txt) **18/18**; [integración Release](../evidencias/expansion_tec/plan_v4_20261213/cierre-integral/ctest-integracion-final.txt) **6/6**, ambas pruebas seleccionadas, no un CTest integral de 58.
- [Taller Release](../evidencias/expansion_tec/plan_v4_20261213/cierre-integral/taller-release/ui_test_report.json) confirma 19/19; [huellas del binario y los cuatro JSON](../evidencias/expansion_tec/plan_v4_20261213/cierre-integral/binarios-y-datos-finales.json).
- [Catálogo](../evidencias/expansion_tec/plan_v4_20261213/cierre-integral/catalogo-trazabilidad.json) · [Matriz CLI](../evidencias/expansion_tec/plan_v4_20261213/cierre-integral/cli-matriz-recompilada.json) · [Física](../evidencias/expansion_tec/plan_v4_20261213/cierre-integral/fisica.json) · [CPU / motores](../evidencias/expansion_tec/plan_v4_20261213/cierre-integral/motores-cpu.json) · [Contratos](../evidencias/expansion_tec/plan_v4_20261213/cierre-integral/contratos-v4-entradas.json).

### Portable verificado

Se publicó `dist/Emulador-TEC-EL2110-v4` después de probar una copia limpia fuera del repositorio. [Verificación de paquete](../evidencias/expansion_tec/plan_v4_20261213/cierre-integral/portable-verificado.txt): **1 525 archivos, 167 724 950 bytes**, ngspice incluido, cuatro catálogos con SHA idéntico y prueba del puente sin interfaz. La app nativa y el servidor HTTP del simulador funcionan sin Python del usuario; el puente externo por stdio y `lab_exchange.py` requieren Python aparte. El firmware real del GDS y QEMU son opcionales y no vienen en el portable. No se midió esta revisión en otro Windows físico.

El binario del paquete (SHA-256 `DB871C63141AF8E40FB2A0F91E88F7A5A1BDDD26871B3BCD493842EC145903BB`) se probó en **1080p Ligera** con directorio de trabajo temporal: 13/13 en el fusible y 19/19 en el taller. El CLI portable devolvió 12 fichas de mediciones eléctricas para EL2110, incluida la ficha corregida 1N4148. [Prueba funcional y SHA del manifiesto](../evidencias\expansion_tec\plan_v4_20261213\cierre-integral/portable-prueba-funcional.json).

### Límites que no se maquillan

- Las referencias comerciales particulares y todas las variantes de paquetes del alcance extendido no quedan certificadas por los modelos genéricos.
- La auditoría estricta del registro del osciloscopio compara 216 pares: 207 dentro de tolerancia, 1 valor numérico fuera y 8 pares sin valor en uno de los lados. Es distinta de los 16/16 controles de la ronda anterior y no se etiqueta como paridad completa.
- Los 8 modelos genéricos sin fixture del banco y los instrumentos de terceros no reciben una etiqueta de encaje exacto por estar catalogados.

- El ensayo de GDSII verifica codificación y lectura de bytes en memoria; no acredita una exportación a KLayout ni que la vista SVG fija represente el mismo diseño de prueba.

## Criterio pendiente: correspondencia de terminales por referencia

No se da por verificada una observación de pinout por contar terminales ni por pasar DRC. El cotejo del 15 de diciembre detectó que el observador acepta permutaciones de roles en fixtures de 1N4007 y LM7805 en una prueba aislada del predicado. La próxima compuerta debe cruzar terminal físico, rol eléctrico y su red; tolerar únicamente renumeraciones que preserven esa relación; y rechazar intercambio de pines, unión de redes, circuito abierto y terminal extra no declarado. Véase la advertencia de [huellas por instancia](TEC-KiCad-Huellas-Por-Instancia.md). Esto no invalida otras mediciones, pero esa observación no sirve por sí sola como aceptación de paridad comercial.
