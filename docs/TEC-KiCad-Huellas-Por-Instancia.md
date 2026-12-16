# Huellas KiCad 10 por componente y exportación PCB de 2 y 4 capas

El exportador KiCad del laboratorio deja las huellas del esquema en blanco salvo que se elijan explícitamente. Se admite selección explícita por **ID del banco** tanto desde CLI como desde la interfaz 3D (`2D/KiCad`) y el servidor MCP en vivo, además de exportación de placa PCB de **2 y 4 capas** (`.kicad_pcb` formato `20241229`, apilamiento FR-4 `1,600 mm` `F.Cu/In1.Cu/In2.Cu/B.Cu` vía `--kicad-pcb-layers`) con ruteo Manhattan en corredores sin colisión y paso vertical dinámico calculado según la cantidad de pines por integrado. La asignación afecta el archivo exportado y no infiere huellas ni potencia a partir del valor eléctrico.

## Huellas KiCad 10 locales verificadas (30 huellas en 20 tipos)

| Tipo exacto del banco | Huellas KiCad 10 locales admitidas | Correspondencia de pines |
| --- | --- | --- |
| `R` | `Resistor_THT:R_Axial_DIN0207_L6.3mm_D2.5mm_P7.62mm_Horizontal`, `Resistor_THT:R_Axial_DIN0204_L3.6mm_D1.6mm_P5.08mm_Horizontal`, `Resistor_THT:R_Axial_DIN0414_L11.9mm_D4.5mm_P15.24mm_Horizontal` | Pines 1 y 2 |
| `SHUNT` | `Resistor_THT:R_Axial_DIN0414_L11.9mm_D4.5mm_P15.24mm_Horizontal` | Pines 1 y 2 (shunt axial) |
| `CP` | `Capacitor_THT:CP_Radial_D10.0mm_P5.00mm`, `Capacitor_THT:CP_Radial_D5.0mm_P2.00mm` | Pin 1 positivo, pin 2 negativo |
| `C` | `Capacitor_THT:C_Disc_D5.0mm_W2.5mm_P5.00mm` | Pines 1 y 2 |
| `L` | `Inductor_THT:L_Axial_L7.0mm_D3.3mm_P10.16mm_Horizontal_Fastron_MICC`, `Inductor_THT:L_Axial_L9.5mm_D4.0mm_P12.70mm_Horizontal_Fastron_SMCC` | Pines 1 y 2 |
| `D` | `Diode_THT:D_DO-41_SOD81_P10.16mm_Horizontal`, `Diode_THT:D_DO-35_SOD27_P7.62mm_Horizontal` | Pad `1` cátodo (`K`, roundrect), Pad `2` ánodo (`A`) — remapeado al orden nativo KiCad 10 |
| `ZENER` | `Diode_THT:D_DO-35_SOD27_P7.62mm_Horizontal`, `Diode_THT:D_DO-41_SOD81_P10.16mm_Horizontal` | Pad `1` cátodo (`K`), Pad `2` ánodo (`A`) |
| `SCHOTTKY` | `Diode_THT:D_DO-41_SOD81_P10.16mm_Horizontal` | Pad `1` cátodo (`K`), Pad `2` ánodo (`A`) |
| `VARACTOR` | `Diode_THT:D_DO-35_SOD27_P7.62mm_Horizontal` | Pad `1` cátodo (`K`), Pad `2` ánodo (`A`) |
| `LED` | `LED_THT:LED_D5.0mm`, `LED_THT:LED_D3.0mm` | Pad `1` cátodo (`K`, rect), Pad `2` ánodo (`A`) |
| `XTAL` | `Crystal:Crystal_HC49-U_Vertical` | Pines 1 y 2 (paso 4.88 mm) |
| `POT` | `Potentiometer_THT:Potentiometer_Bourns_3296W_Vertical`, `Potentiometer_THT:Potentiometer_Bourns_3386P_Vertical` | Pines 1, 2 (cursor), 3 |
| `BJT_NPN` / `BJT_PNP` | `Package_TO_SOT_THT:TO-92_Inline` | Pines 1=C, 2=B, 3=E |
| `NMOS` / `PMOS` | `Package_TO_SOT_THT:TO-92_Inline`, `Package_TO_SOT_THT:TO-220-3_Vertical` | Exportación genérica 1=D, 2=G, 3=S. **No validada por referencia**: [Vishay 2N7000](https://www.vishay.com/docs/70226/70226.pdf#page=1) usa S/G/D, e [Infineon IRF540NPbF](https://www.infineon.com/assets/row/public/documents/24/49/infineon-irf540n-datasheet-en.pdf#page=8) usa G/D/S. Revisar el número de parte y el mapa de nodos antes de fabricar. |
| `JFET` | `Package_TO_SOT_THT:TO-92_Inline` | Pines 1=D, 2=G, 3=S |
| `IGBT` | `Package_TO_SOT_THT:TO-220-3_Vertical` | Pines 1=C, 2=G, 3=E |
| `TRIAC` | `Package_TO_SOT_THT:TO-220-3_Vertical` | Pines 1=MT2, 2=MT1, 3=G |
| `REGULATOR` | `Package_TO_SOT_THT:TO-220-3_Vertical` | Pines 1=IN, 2=GND, 3=OUT |

Los tipos `D`, `ZENER`, `SCHOTTKY`, `VARACTOR` y `LED` ya están integrados con remapeo exacto de polaridad (`Pad 1 = K`, `Pad 2 = A`) alineado con las bibliotecas estándar `Diode_THT` y `LED_THT` de KiCad 10, verificado en `kicad_exporter_tests` y `kicad_cli_verify`.

## Uso (CLI, Qt/QML y MCP en vivo)

Desde la raíz del repo, después de compilar:

```powershell
build\lab_cli.exe --kicad-footprints-list
build\lab_cli.exe --preset 10 --kicad-out build\rc-con-huella.kicad_sch --kicad-footprint "Rm=Resistor_THT:R_Axial_DIN0207_L6.3mm_D2.5mm_P7.62mm_Horizontal"
build\lab_cli.exe --preset 8 --kicad-out build\led-con-huellas.kicad_sch --kicad-footprint "CP1=Capacitor_THT:CP_Radial_D10.0mm_P5.00mm" --kicad-footprint "R1=Resistor_THT:R_Axial_DIN0207_L6.3mm_D2.5mm_P7.62mm_Horizontal"
build\lab_cli.exe --preset 8 --kicad-pcb-out build\preset8.kicad_pcb --kicad-pcb-layers 4
```

- **Qt / QML (`build\lab_3d.exe`):** en el panel **2D/KiCad**, el botón **PCB** exporta `.kicad_pcb` (2L/4L) y, al seleccionar un componente compatible en la lista inferior, aparece el selector explícito `Huella <ID>:` (`objectName: "fpCombo"`) con las opciones verificadas para su tipo (verificado con `QMouseEvent` real en `lab3d_ui_qt_events` -> `kicad_fpcombo_qt_mouse_and_pcb4_export`).
- **MCP en vivo:** herramientas `list_kicad_footprints`, `set_kicad_footprint` y `export_kicad_pcb` expuestas en `LiveControlServer` y `tools/lab_mcp_server.py`.
- **Verificación `kicad-cli 10.0.3`:** `kicad_cli_verify` valida `5/5` esquemáticos (`0` errores ERC) y placas 2L y 4L bajo `kicad-cli pcb drc --severity-all` con **`0` errores, `0` advertencias (`lib_footprint_issues=0`) y `0` ítems sin conectar**, además de exportación de Gerbers y taladros (`pcb export gerbers` / `pcb export drill`, salida `0`). Placas `> 4` capas, pares diferenciales/impedancia controlada y certificación DRC de fabricante siguen fuera de alcance (`PENDING`).
