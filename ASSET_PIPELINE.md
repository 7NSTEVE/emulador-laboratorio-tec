# ASSET_PIPELINE — de Equipos.zip a referencias utilizables

Pipeline reproducible: `tools/build_reference_inventory.py`
(ffmpeg del sistema + pillow-heif para HEIC; respaldo PIL para DNG).

```
D:\Descargas\Equipos.zip  (original, intacto, fuera del repo)
  ├─ sha256 por archivo (41 útiles, sin __MACOSX)
  ├─ clasificación por instrumento (mapa IMG_nnnn del PDF de la conversación)
  ├─ miniaturas ≤480 px en references/thumbs/ (foto y fotograma MOV)
  └─ references/inventory.json  (trazabilidad completa)
```

## Problemas reales encontrados (y resueltos en el pipeline)

- El ffmpeg de MSYS2 falla con STATUS_DLL_NOT_FOUND al decodificar: se usa
  el ffmpeg de WinGet (ruta fija con override por `FFMPEG_BIN`).
- Los HEIC de iPhone traen >100 flujos (tiles + miniaturas): ffmpeg no los
  ensambla (salían thumbs negros). Solución: pillow-heif + PIL con
  corrección EXIF. Resultado: 40/41 miniaturas correctas (verificadas
  visualmente: GDM-8341 IMG_0166 y Hantek IMG_0071 legibles).
- Los DNG se miniaturizan desde la previsualización embebida (sin revelar
  el RAW completo: suficiente para referencia de panel).

## Regla

Los originales (323 MB) nunca entran al repo. Las miniaturas (≈1.2 MB) y
`references/mosaico-fotos2.jpg` (copia de `photos2.jpg` del usuario) son
la única material visual versionado.
