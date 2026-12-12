# R7 | Contraste externo de dos circuitos RC

No se añade un motor de simulación a la app: es un conjunto de referencias externas.
Ejecute desde esta carpeta (Python 3.9+ sin dependencias):
    python verify.py "ruta\al\build" comparacion.json
Se requieren lab_cli y engine_tests de R7 con --rc-step-csv. El modo --ac-only termina con código 2 (parcial). Éxito completo = 0; fallo = 1. El programa compara tablas ya calculadas, no instala ngspice ni llama a Internet.

Para regenerar las tablas en OTRO directorio con una instalación de ngspice disponible:
    python regenerate.py /ruta/a/ngspice nueva_referencia
    python verify.py "ruta\al\build" prueba.json --reference nueva_referencia

Referencia calculada con ngspice 44.2 de Debian 13 AMD64 en una carpeta temporal aislada, no en Windows. SHA-256 de ngspice_44.2+ds-1_amd64.deb: 4d76721dd91416055b1088cfc58626d4db47b91afda7c73258c0968ba6e4d24e, cotejado con https://packages.debian.org/trixie/amd64/ngspice/download antes de extraer. Descargas y manuales del proyecto: https://ngspice.sourceforge.io/download.html y https://ngspice.sourceforge.io/docs.html . No se redistribuye binario. El aviso de ausencia de spinit se conserva: se usó -n -b, sin personalización de usuario; nada requiere modelos de extensión. El manifiesto reference/source.json registra llamadas, SHA-256 del binario, fuentes, tablas crudas y reducidas; los 50 060 puntos crudos se pueden regenerar, no se incluyen.

1. Escalón aislado: de 0 a 5 V con subida de 1 ns, R=1 kΩ, C=100 µF, sin ESR ni sondas. Constante de tiempo 0,1 s. Método trapezoidal, paso máximo 10 µs. Se interpola linealmente a 1001 instantes del motor, de 0 a 0,5 s cada 0,5 ms. Sin desplazamiento ni reajuste temporal. El verificador recalcula aparte 5(1-exp(-t/0,1)); no usa la columna analítica del candidato. Referencia frente a expresión exacta ≤1 µV. Motor frente a referencia ≤50 mV en todo el registro, ≤10 mV a 0,1 y 0,5 s. Se informa también el primer punto aunque pase: el integrador heredado anticipaba un paso a t=0.
2. Senoidal de práctica 10: pequeña señal .ac a 2 V pico = 4 Vpp en circuito abierto, circuito lineal. Rg=50 Ω, R=1 kΩ, ESR=2 Ω, C=10 nF. CH1 siempre 1 MΩ || 46 pF, CH2 1 MΩ || 46 pF o 10 MΩ || 10 pF. Las tablas tienen 12 frecuencias por configuración; se contrastan los 24 casos de 2,5 a 30 kHz a intervalos de 2,5 kHz, incluidos los diez casos históricos de 2,5/5/10/20/30 kHz. Se comparan en orden [CH1, CH2, CH1−CH2] en Vpp y fase CH2 respecto de CH1 en grados. Se proyectan dos períodos del motor antes del ADC en la fundamental; se exige ≤0,45% en magnitud y ≤0,30° en fase. Para lecturas de la pantalla virtual de 8 bits a 1 V/div: ≤85 mV en magnitud y ≤0,50° en fase. Se conserva la carga de las sondas: ni la división ideal ni la simple resta de dos amplitudes escalares son el oráculo.

Los límites fueron fijados antes de cotejar el candidato. Esto no caracteriza osciloscopios físicos, otras frecuencias o configuraciones, ni fallas no lineales. Los SHA de las simulaciones no prueban por sí solos integridad frente a cambios del manifiesto: coteje el hash del paquete completo.

