# SOIC-8 · CAD de KiCad

**Original:** SOIC-8_3.9x4.9mm_P1.27mm.step 3D STEP model for use in ECAD systems
- Autor y crédito: Copyright (C) 2025, KiCAD.
- Procedencia: [Biblioteca KiCad / Package_SO](https://gitlab.com/kicad/libraries/kicad-packages3D/-/blob/master/Package_SO.3dshapes/SOIC-8_3.9x4.9mm_P1.27mm.step). El enlace es de consulta: identifica los datos usados el SHA del STEP instalado con KiCad 10.0.3.
- STEP SHA-256: `07f46cff378d30e6c27dfd5a03092c795323f86d91c71fc7e743f4f418dc553a`.
- Archivo local adaptado: `SOIC-8.glb`. SHA-256: `f326c598134216ccd7caeb57e6815ce8b703a3f2dc889c5a4d3647fb95e429cb`.
- Esta adaptación del modelo se ofrece bajo [CC BY-SA 4.0](https://creativecommons.org/licenses/by-sa/4.0/legalcode). Se conserva el aviso original y su excepción para diseños electrónicos; no se invoca la excepción para redistribuir una colección.
- Cambios del proyecto EL-2110: teselación del sólido STEP a 0,004 mm / 0,15 rad, 3 092 triángulos, escala en metros, transformación de ejes y agrupación de resina, terminales y marca. Los factores de metalicidad y rugosidad son aproximados.
- Geometría genérica, no CAD suministrado por TI ni reproducción de una marca, lote, chip interno o función eléctrica. Ejemplo mecánico de envolvente D de 8 contactos inspirado en las cotas nominales del [LM393DR](https://www.ti.com/lit/ds/symlink/lm393.pdf).
- Adaptación adicional de la base de resina: de 0,100 a 0,147 mm (0,0057874″) sobre el asiento a partir del hombro fijo de 0,825 mm, normales corregidas y todos los contactos originales sin desplazar. Control en pulgadas: [TI D0008A, 4214825/C, nota 1 y detalle A](https://www.ti.com/lit/ds/symlink/lm393.pdf#page=43), 0,004–0,010″. Esto no certifica todas las tolerancias ni una huella de producción.
- Comprobaciones nominales: 4,90 × 6,00 × 1,75 mm con las patillas incluidas. Paso 1,27 mm; en planta (+Y arriba de la pieza, +Z hacia el borde inferior de la imagen) pin 1 abajo a la izquierda. Verifique de forma independiente antes de fabricar.

## Aviso del archivo original

```text
/* SOIC-8_3.9x4.9mm_P1.27mm.step 3D STEP model for use in ECAD systems
 * Copyright (C) 2025, KiCAD
 *
 * This work is licensed under the
 * [Creative Commons CC-BY-SA 4.0 License](https://creativecommons.org/licenses/by-sa/4.0/legalcode),
 * with the following exception:
 *
 * To the extent that the creation of electronic designs that use 'Licensed Material' can be
 * considered to be 'Adapted Material', then the copyright holder waives article 3 of the license
 * with respect to these designs and any generated files which use data provided as part of the
 * 'Licensed Material'.
 *
 * You are free to use the library data in your own projects without the obligation to share your
 * project files under this or any other license agreement. However, if you wish to distribute
 * these libraries, or parts thereof (including in modified form) as a collection then the exception
 * above does not apply. Please refer to
 * https://gitlab.com/kicad/libraries/kicad-packages3D/-/blob/master/LICENSE.md for further clarification
 * of the exception.
 *
 * Disclaimer of Warranties and Limitation of Liability.
 * These libraries are provided in the hope that they will be useful, but are provided without warranty of any kind, express or implied.
 * USE 3D CAD DATA AT YOUR OWN RISK
 * DO NOT RELY UPON ANY INFORMATION FOUND HERE WITHOUT INDEPENDENT VERIFICATION.
 */
```
