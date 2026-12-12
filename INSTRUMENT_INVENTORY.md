# INSTRUMENT_INVENTORY — inventario trazable desde Equipos.zip

Fuente: `D:\Descargas\Equipos.zip` (323 MB, sha256
`423d58b6caa2cfaafe30bef2894a5df494bfd562dd997c77519f6f039d104784`),
41 archivos útiles (27 fotos HEIC/DNG/JPG + 14 videos MOV; se ignoran los
`__MACOSX`). Detalle archivo por archivo, con hash y miniatura, en
`references/inventory.json`. Mosaico original del usuario:
`references/mosaico-fotos2.jpg`.

| Equipo | Identificación | Evidencia | Estado |
|---|---|---|---|
| Osciloscopio | **GW Instek GDS-1202B** (200 MHz, 1 GS/s) | logo/modelo legibles en carátula en IMG_0073–0076, 0082–0089 | ✅ confirmado |
| Multímetro de banco | **GW Instek GDM-8341** (50000 cuentas, doble medición) | IMG_0164/0166/0169 ("13741 · 50mA") | ✅ confirmado |
| Generador de funciones | **Hantek serie HDG3000B** | IMG_0071 (pantalla CH1/CH2), IMG_0093 | ⚠️ serie sí, variante no legible |
| Protoboard | base verde, formato tipo MB-102 | IMG_0072, 0077, 0090–0092, 0165 | ⚠️ marca/modelo no legibles |
| Fuente DC | — | ninguna foto la identifica (revisado de nuevo sesión 32: IMG_4175 lateral+mini-PC, IMG_0072 protoboard; sin frente/etiqueta) | ❌ provisional en la UI |
| Mesa / sondas / cables banana | superficie azul, sondas CH, etc. | varias | ✅ recreados como entorno |

## Pendiente de fotografiar en el laboratorio (prioridad)

1. Etiqueta posterior del Hantek (variante exacta) y de la fuente DC.
2. Panel posterior de cada equipo y foto con regla (dimensiones reales).
3. Fuente(s) DC de la mesa (marca/modelo) para sustituir la provisional.
4. Pantallas de información de firmware de cada equipo.
5. Videos navegando los menús completos del GDS-1202B y el GDM-8341.
