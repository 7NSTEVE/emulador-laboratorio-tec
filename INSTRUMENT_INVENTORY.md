# INSTRUMENT_INVENTORY — Inventario Trazable de Equipos (TEC EL-2110)

Fuente principal: `D:\Descargas\Equipos.zip` (41 archivos útiles: 27 fotos HEIC/DNG/JPG + 14 videos MOV; detalle por archivo y miniaturas seguras en `references/inventory.json` y `references/mosaico-fotos2.jpg`), complementada con la documentación oficial del laboratorio TEC EL-2110 (`EL-2110-Lab_ME_IIS-2026.pdf`, `GPE-1323_1205User Manual_EN Rev 0 20250709.pdf`, `GDM-8342_User_Manual_EN_Ver_D_20230823.pdf`, `GDS-1000B_User_Manual_EN_20240731`, `HDG3000B Quick Guide.pdf`).

| Equipo | Identificación | Evidencia | Estado |
|---|---|---|---|
| Osciloscopio | **GW Instek GDS-1202B** (200 MHz, 1 GS/s, 2 canales, CH1 amarillo / CH2 cian / Math magenta) | Logo/modelo legibles en carátula en `IMG_0073–0076`, `IMG_0082–0089` y manual oficial `GDS-1000B` | ✅ Confirmado y modelado 3D + 2D |
| Multímetro de banco | **GW Instek GDM-8341** (50,000 cuentas, VFD dual, bumper gris neutro frío) | `IMG_0164`, `IMG_0166`, `IMG_0169` y manual de serie `GDM-8341/8342` | ✅ Confirmado y modelado 3D + 2D |
| Fuente DC dual | **GW Instek GPE-2323** (`2 × 32 V / 3 A`, modos Independiente / Serie / Paralelo) | Confirmado por inventario EL-2110, fotos `GPE-2323_01_0925` y manual oficial `GPE-1323/2323` | ✅ Confirmado y modelado 3D + 2D |
| Generador de funciones | **Hantek serie HDG3000B** (2 canales, salida `50 Ω`, `HighZ` / `50 Ω`) | `IMG_0071` (pantalla CH1/CH2), `IMG_0093` y `HDG3000B Quick Guide.pdf` | ⚠️ Serie confirmada; submodelo exacto (`HDG3012B..3102B`) seleccionable en UI hasta confirmar etiqueta trasera (Decisión D4) |
| Protoboard | Doble tira `63 × 10` (`1,764` orificios + 8 rieles divididos cada 21 filas + 3 bornes banana Verde/Azul/Amarillo sobre base verde) | `IMG_0072`, `0077`, `0090–0092`, `0165` | ✅ Geometría verificada a `1 µm` (`lab3d_anchors`) |
| Mesa / sondas / cables banana | Superficie azul laminada, sondas `off / BNC 14 pF / 1x 46 pF / 10x 10 pF`, cables catenarios dinámicos | Varias fotografías del banco físico TEC | ✅ Recreados y validados a `0.000 mm` de apoyo (`lab3d_support_contact`) |

## Pendiente de verificación física en el laboratorio (opcional)

1. Fotografía de la etiqueta trasera del generador **Hantek HDG3000B** para fijar el submodelo exacto (`15–100 MHz`) sin suposiciones.
2. Fotografías de los paneles traseros y pantallas de información de versión de firmware de los equipos reales del laboratorio.
