#!/usr/bin/env python3
"""Genera un mapa equirectangular Radiance RGBE (.hdr) calibrado para estudio de laboratorio
con softboxes de techo suaves, rebote cálido de pared y piso azul marino para IBL en QtQuick3D.
"""
import math
import struct
from pathlib import Path


def _float_to_rgbe(r: float, g: float, b: float) -> bytes:
    v = max(r, g, b)
    if v < 1e-32:
        return b"\x00\x00\x00\x00"
    m, e = math.frexp(v)
    s = m * 256.0 / v
    return bytes((
        max(0, min(255, int(r * s))),
        max(0, min(255, int(g * s))),
        max(0, min(255, int(b * s))),
        max(0, min(255, e + 128)),
    ))


def build_studio_hdr(out_path: Path, w: int = 512, h: int = 256):
    out_path.parent.mkdir(parents=True, exist_ok=True)
    header = f"#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y {h} +X {w}\n".encode("ascii")
    buf = bytearray(header)
    for y in range(h):
        # theta: 0 at zenith (+Y), pi at nadir (-Y)
        v = (y + 0.5) / h
        theta = v * math.pi
        sin_t = math.sin(theta)
        cos_t = math.cos(theta)
        for x in range(w):
            u = (x + 0.5) / w
            phi = (u - 0.5) * 2.0 * math.pi
            dx = sin_t * math.cos(phi)
            dy = cos_t
            dz = sin_t * math.sin(phi)

            # Base room sky/wall/bench bounce
            if dy >= 0.0:
                # Warm bright lab ceiling + soft daylight sky blend
                t = min(1.0, dy ** 0.65)
                r = 0.42 * (1.0 - t) + 0.55 * t
                g = 0.43 * (1.0 - t) + 0.56 * t
                b = 0.46 * (1.0 - t) + 0.60 * t
            else:
                # Deep slate bench bounce below horizon
                t = min(1.0, (-dy) ** 0.7)
                r = 0.30 * (1.0 - t) + 0.08 * t
                g = 0.30 * (1.0 - t) + 0.12 * t
                b = 0.32 * (1.0 - t) + 0.22 * t

            # Left & right overhead softboxes
            for sx, sy, sz, rad, energy, cr, cg, cb in (
                (-0.45, 0.78, 0.42, 0.36, 4.2, 1.00, 0.97, 0.92),
                ( 0.50, 0.76, 0.38, 0.36, 3.6, 1.00, 0.97, 0.93),
                ( 0.72, 0.35, -0.58, 0.30, 2.2, 0.90, 0.95, 1.00),
                (-0.30, 0.25,  0.90, 0.45, 1.2, 1.00, 0.96, 0.90),
            ):
                dot = max(0.0, dx * sx + dy * sy + dz * sz)
                ang = math.acos(min(1.0, dot))
                if ang < rad:
                    falloff = (0.5 * (1.0 + math.cos(math.pi * ang / rad))) ** 1.4
                    r += energy * falloff * cr
                    g += energy * falloff * cg
                    b += energy * falloff * cb

            buf.extend(_float_to_rgbe(r, g, b))
    out_path.write_bytes(bytes(buf))
    print("HDR_SAVED:", out_path)


if __name__ == "__main__":
    build_studio_hdr(Path(__file__).resolve().parent.parent / "blender" / "assets" / "lab_ibl.hdr")
