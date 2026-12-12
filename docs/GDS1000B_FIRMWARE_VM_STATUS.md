# Estado Técnico — Paquete `GDS-1000B-1.32-prueba-VM.zip`, `GDS-1000B-v1.32-oficial.zip` e Investigación WSL

_Actualizado: 2026-12-12 tras inspección estática no invasiva en WSL2 Ubuntu 26.04 LTS sobre la copia privada oficial provista por el usuario._

- **Fuentes analizadas (solo lectura en `D:\Descargas`, fuera del repositorio):**
  1. `D:\Descargas\GDS-1000B-1.32-prueba-VM.zip` (`37,477` bytes).
  2. `D:\Descargas\GDS-1000B-v1.32-oficial.zip` (`24,690,040` bytes).
- **Integridad verificada en WSL (`CONFIRMED`):**
  - `sha256sum -c SHA256SUMS` del paquete VM: **`19/19` archivos `OK`**.
  - `D:\Descargas\GDS-1000B-v1.32-oficial.zip`: SHA-256 **`ed6f2e4abfd5746283b67ea350122fddfe54e60a075392990189253c9bfb97e2`** — **coincidencia exacta (`MATCHES_PIN=True`)** con `repetir/constantes.py`.
  - `gds1000b_V1.32.upg` extraído en `/tmp` de WSL: SHA-256 **`2cee9e66ce63372ad88ed36db714b5541cd2d01fbdcec809b81f79c80d065dd5`** (`CONFIRMED`).
  - `/usr/bin/gds1000b` (`16,862,004` B) extraído de UBIFS en `/tmp`: SHA-256 **`7693c250007ee1a9268fc665be48ed561d174e9db0bc1395e7b850940d0d3386`** (`CONFIRMED`).
- **Veredicto oficial del paquete VM:** `APP_STARTED_NOT_PANEL_VERIFIED` (`evidencias/nor-b.json`, `evidencias/repeticion.json`) y `APP_UART_MARKERS_ONLY` (`evidencias/nor-c.json`).
- **Relación con el simulador educativo (`build/lab_3d.exe`):** **ESTRICTAMENTE SEPARADO / NO INTEGRADO.** El osciloscopio del laboratorio usa emulación conductual determinista validada por manual (`GDS-1202B`) y por `ngspice-47` (`src/engine.*`, `src/lab_circuit.*`, `src/ngspice_backend.*`, `src/lab_3d/ScreenRenderer.cpp`). Ningún binario, DTB, imagen ni fragmento del firmware del fabricante se copia ni se integra en el repositorio.

## 1. Evidencias Verificadas (Paquete VM + ZIP Oficial en WSL)

| Dato | Valor verificado directamente | Estado |
| --- | --- | --- |
| Integridad `SHA256SUMS` (19 archivos) | `19/19 OK` ejecutado en WSL2 (`2026-12-12`) | `CONFIRMED` |
| `D:\Descargas\GDS-1000B-v1.32-oficial.zip` (`24,690,040 B`) | SHA-256 `ed6f2e4abfd5746283b67ea350122fddfe54e60a075392990189253c9bfb97e2` | `CONFIRMED` |
| `gds1000b_V1.32.upg` | SHA-256 `2cee9e66ce63372ad88ed36db714b5541cd2d01fbdcec809b81f79c80d065dd5` | `CONFIRMED` |
| Kernel Linux `3.12.0-xilinx` (`vmlinux` descomprimido `6,307,332 B`) | `kernel.uImage` SHA-256 `78eb11c7e46ca8626df59ae3b2d1564cf6f8252f95f499023339aeee749281d2` | `CONFIRMED` |
| Binario ARMv7 `/usr/bin/gds1000b` (`16,862,004 B`, entry `0xe718`) | SHA-256 `7693c250007ee1a9268fc665be48ed561d174e9db0bc1395e7b850940d0d3386`; solo enlaza `librt`, `libpthread`, `libm`, `libgcc_s`, `libc` | `CONFIRMED` |
| Motor gráfico de `/usr/bin/gds1000b` | **Microwindows 0.92** embebido (`/home/dso-git/microwindows-0.92/src/drivers/scr_fb.c`), **NO Qt/X11** | `CONFIRMED` |
| Controlador `GW FB0` (`original-board.dtb` + `lcd-ioctl.json`) | `gw,gds-lcdc` @ `0x88800000` (`0x2000` B), `num-of-layers=3`, `row-stride=0x320` (800 px), `column-stride=0x5a0` (1440 = 3×480), `layer-0-data-width=0x10` (16 bpp RGB565), `vmem=0x07c00000..0x07ffffff` (`4 MiB`) | `CONFIRMED` |
| Muestras de framebuffer en corrida VM | 13 lecturas totales (6 s .. 100 s): **`0` bytes no nulos de `2,304,000`** (`sha256: 0d2039545940e7775d22c8d82079282c91be29af0203faa77e2bff78a67bed0f`) | `CONFIRMED` (sin imagen) |
| Script de arranque `/etc/init.d/S90dso` | Monta UBIFS `user` en `/home/dso`, desempaqueta `/etc/dso.tar` (`186` archivos, incl. apps Lua y `DroidSansFallback.ttf`), levanta `eth0` y lanza `/usr/bin/gds1000b &` | `CONFIRMED` |

## 2. Volcado Exacto del Device Tree (`original-board.dtb`) y Drivers del Kernel

Inspección directa de `original-board.dtb` (parseo FDT read-only en WSL sobre el ZIP oficial) y cadenas de `vmlinux` descomprimido:

1. **Mapa de memoria original (`/chosen` y `/memory@0`):**
   - `reg = 0x0 .. 0x10000000` (`256 MiB` DDR).
   - `bootargs`: `mem=124M memmap=4M$0x7C00000 memmap=128M$0x08000000`.
   - `0x07C00000..0x07FFFFFF` (`4 MiB`): memoria de video (`vmem`) para las 3 capas del LCDC.
   - `0x08000000..0x0FFFFFFF` (`128 MiB`): memoria reservada para buffers de adquisición/segmentos de formas de onda (`gds_wfrm_swctl`).
2. **Controlador de pantalla (`/amba@0/gw-lcdc@88800000` → `drivers/video/gw/gwfb/of/gwfb-of.c`):**
   - `compatible = "gw,gds-lcdc"`, `reg = <0x88800000 0x2000>`.
   - `num-of-layers = 3`, `row-stride = 0x320` (`800`), `column-stride = 0x5a0` (`1440` = `3 × 480`), `layer-0-data-width = 16` (`RGB565`), `vmem-baseaddr = 0x7c00000`, `vmem-highaddr = 0x7ffffff`.
   - En `vmlinux` el driver lee propiedades `num-of-layers`, `layer-%d-data-width`, `layer-%d-offset`, `active-layer`, `pixel-component-layer` y expone `gwfb` (`/dev/fb0`).
3. **Controlador de formas de onda (`/amba@0/gds_wfrm_swctl` → `drivers/gw/gds_wfrm_swctl.c`):**
   - `compatible = "gw,gds-wfrm-swctl"`, `seginfo-base = 0xfd4c000`, `channel-source = ch1..ch4, refa..refd, math1, math2`.
   - En QEMU falla en el arranque con **`probe of gds_wfrm_swctl.1 failed with error -14` (`-EFAULT`)**, ya que el DTB parcheado de la VM no provee el bloque físico completo en `0x0fd4c000` ni el IP FPGA correspondiente.
4. **Periféricos FPGA (`/amba@0/gds_iofpga`, `iofpga-base = 0x7882ff00` → `drivers/gw/gds_iofpga.c`):**
   - Subdispositivos declarados en el DTB: `dvr0..dvr3` (`ad5207` potenciómetros digitales), `adc` (`hmcad1511` 1 GSa/s), `vco` (`adf4360` PLL), `sensor` (`lm95071`), `led` (`gds_led`), `fram` (`fm25cl`), `fe` (`gds1000b_fe`).

## 3. Causa Raíz Forense del Framebuffer Cero (`GW FB0`)

Cruzando `/usr/bin/gds1000b`, `vmlinux`, `original-board.dtb` y `evidencias/nor-c-uart.txt`:

1. **Microwindows 0.92 con ruta personalizada `/tmp/fb0` y apertura de `/dev/fb0`:**
   - `/usr/bin/gds1000b` compila estáticamente `microwindows-0.92/src/drivers/scr_fb.c` con soporte para `/dev/fb0`, `/dev/fb/0` y una ruta específica de GW Instek **`/tmp/fb0`** (junto con `Error opening %s`, `Error reading screen info`, `Unsupported %ld color (%d bpp)`, `Error mmaping %s`).
2. **Secuencia de inicialización observada tras `LED GPIO memory mapped at address %p`:**
   - `/usr/bin/gds1000b` mapea registros de hardware vía `/dev/mem` y ejecuta `LCDC_Reg_initialize` contra la región PL/FPGA `0x88800000`, además de `devSwCtrlSetPhysRawBase` / `SendRawData2Display` contra `gds_wfrm_swctl` (`seginfo-base = 0x0fd4c000`).
   - En la corrida C de la VM, `gds1000b` **sí llega a correr** más allá de `Open parameter file /home/dso/bwconf fail` y `FPGA1 version(2K): 0`, imprimiendo `Software version: Summer Dec 20 2023, 11:05:50` y `SaveSetupCount=101!!!!!!!!!!!!!!!!!`, pero sin el IP FPGA (`0x88800000` / `0x7882ff00`), sin FRAM (`fm25cl`) y con `gds_wfrm_swctl` fallando con `-EFAULT` (`-14`), los registros MMIO leen cero y el pipeline de composición de 3 capas (`0x07c00000`) nunca recibe escrituras visibles de Microwindows ni de `SendRawData2Display`.
3. **Observación clave para un futuro experimento en QEMU (sin parchear el binario del fabricante):**
   - Comprobar en una corrida QEMU con `strace` o rastreo MMIO (`-d guest_errors,unimp`):
     a) si Microwindows intenta abrir `/tmp/fb0` o `/dev/fb0` y qué valor devuelve `ioctl(FBIOGET_VSCREENINFO)` / `mmap` (y si un dispositivo dummy o stub MMIO en `0x88800000` desbloquea el pintado de la capa UI);
     b) asignar `memmap=128M$0x08000000` (o al menos cubrir `seginfo-base = 0x0fd4c000` en RAM de QEMU) para eliminar el error `-14` (`-EFAULT`) en `gds_wfrm_swctl`.

## 4. Estado del Entorno WSL2 para Re-ejecución Viva (`BLOCKED`)

Verificado directamente en WSL2 (`Linux 6.18.33.1-microsoft-standard-WSL2`, **Ubuntu 26.04 LTS**):

| Prerrequisito | Estado | Detalle verificado |
| --- | --- | --- |
| `D:\Descargas\GDS-1000B-v1.32-oficial.zip` | `CONFIRMED` | Presente en `D:\Descargas`, SHA-256 exacto al pin (`ed6f2e4a...`) |
| `python3` / `readelf` / `strings` / `liblzo2` / `libseccomp` | `CONFIRMED` | Presentes en WSL2 Ubuntu 26.04 (`Python 3.14.4`) — permitieron toda la inspección estática y parseo FDT |
| `qemu-system-arm` (`1:10.0.13+ds-0+deb13u1`) | `BLOCKED` | **No instalado en WSL** (`which qemu-system-arm` vacío). No se ejecuta `apt install` sin autorización explícita del usuario. |
| `libfdt.so.1` | `BLOCKED` | **No instalada en WSL** (`/usr/lib/x86_64-linux-gnu/libfdt*` ausente). |
| Usuario Linux no-root (`uid != 0`) | `BLOCKED` | WSL arranca como `uid=0 (root)` y `repetir/repetir.py:4` exige `uid != 0`. |

**Pasos exactos si Nelson desea autorizar la re-ejecución viva en QEMU dentro de WSL (100 % fuera del repo):**
1. Autorizar instalación en WSL: `apt-get update && apt-get install -y qemu-system-arm libfdt1` y crear usuario sin privilegios (p. ej. `useradd -m gdsqa`).
2. Ejecutar como `gdsqa` en un directorio temporal `/tmp/gds_vm`: `python3 repetir/repetir.py` apuntando al ZIP oficial en `/mnt/d/Descargas/GDS-1000B-v1.32-oficial.zip` y luego añadir un paso de diagnóstico con `-d guest_errors,unimp` sobre `0x88800000` y `0x7882ff00`.

## 5. Regla de Separación y Propiedad

El repositorio canónico **nunca** incluye firmware propietario, `.upg`, DTB extraídos, initramfs ni binarios del fabricante. Toda simulación de osciloscopio en `build/lab_3d.exe` permanece 100 % conductual, determinista y validada contra el manual del `GDS-1202B` y `ngspice-47`.
