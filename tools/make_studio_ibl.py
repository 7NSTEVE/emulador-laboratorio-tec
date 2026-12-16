#!/usr/bin/env python3
"""Genera un mapa equirectangular Radiance RGBE (.hdr) calibrado para estudio de laboratorio
con luminarias rectangulares de techo, rebote de pared y mesa azul para IBL en QtQuick3D.
"""
import math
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


def _unit(v):
    norm = math.sqrt(sum(c * c for c in v))
    return tuple(c / norm for c in v)


def _dot(a, b):
    return sum(i * j for i, j in zip(a, b))


def _panel(direction, wide, tall, energy, color):
    n = _unit(direction)
    u = _unit((n[2], 0.0, -n[0]))
    v = (n[1]*u[2] - n[2]*u[1], n[2]*u[0] - n[0]*u[2], n[0]*u[1] - n[1]*u[0])
    return n, u, v, math.tan(wide), math.tan(tall), energy, color


def _write_scanline(buf, row, width):
    # Radiance's channel-wise scanlines prevent RGB bytes from being
    # mistaken for run flags by decoders that expect the current format.
    buf.extend((2, 2, width >> 8, width & 0xff))
    for channel in range(4):
        values = row[channel::4]
        start = 0
        while start < width:
            run = 1
            while run < 127 and start + run < width and values[start + run] == values[start]:
                run += 1
            if run >= 4:
                buf.extend((128 + run, values[start]))
                start += run
            else:
                # Emit field literals; cut before long repeats so flat areas compress.
                end = start + 1
                while end < width and end - start < 128:
                    if end + 3 < width and values[end] == values[end+1] == values[end+2] == values[end+3]:
                        break
                    end += 1
                buf.append(end - start)
                buf.extend(values[start:end])
                start = end


def build_studio_hdr(out_path: Path, w: int = 512, h: int = 256):
    if not 8 <= w <= 32767 or h < 1:
        raise ValueError("Radiance scanline width must be 8..32767; height must be positive")
    out_path.parent.mkdir(parents=True, exist_ok=True)
    header = f"#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y {h} +X {w}\n".encode("ascii")
    buf = bytearray(header)
    panels = (
        _panel((-.45, .78, .42), .34, .17, 4.6, (1., .975, .945)),
        _panel(( .50, .76, .38), .28, .15, 3.8, (1., .982, .962)),
        _panel(( .72, .35,-.58), .23, .18, 2.0, (.925, .965, 1.)),
        _panel((-.30, .25, .90), .34, .20, 1.1, (1., .978, .945)),
    )
    for y in range(h):
        row = bytearray()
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

            # A rectangular emitter makes edge highlights on metal and polished
            # plastics, instead of the circular glint of a synthetic spot.
            ray = (dx, dy, dz)
            for n, u, v, wide, tall, energy, color in panels:
                face = _dot(ray, n)
                if face <= 0.0:
                    continue
                q = max(abs(_dot(ray, u)) / (face * wide),
                        abs(_dot(ray, v)) / (face * tall))
                if q < 1.0:
                    t = max(0., min(1., (1. - q) / .27))
                    illum = energy * t*t*(3. - 2.*t)
                    r += illum * color[0]
                    g += illum * color[1]
                    b += illum * color[2]
            row.extend(_float_to_rgbe(r, g, b))
        _write_scanline(buf, row, w)
    out_path.write_bytes(bytes(buf))
    print("HDR_SAVED:", out_path)


if __name__ == "__main__":
    build_studio_hdr(Path(__file__).resolve().parent.parent / "blender" / "assets" / "lab_ibl.hdr")
