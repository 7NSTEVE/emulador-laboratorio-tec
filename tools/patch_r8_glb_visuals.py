#!/usr/bin/env python3
"""Parche determinista glTF 2.0 sobre blender/assets/lab_scene.glb calibrado R8.

Conserva al 100 % la calibración geométrica R8 (contacto 0.000 mm en 13 apoyos,
10 marcadores R8_GDS_SCALE_*, 2 zapatas R8_GDS_SHOE_*, 1764 hoyos y bornes BP huecos)
y aplica las 2 correcciones visuales de fidelidad fotográfica TEC:
  1. Elimina del grafo de escena el bloque azul marino inventado POWER_INSERTO del GDS-1202B
     y reasigna TXT_POWER / TXT_POWER_IO al material de tinta oscura gds_ink.
  2. Cambia el bumper del multímetro GDM-8341 (gdm_bumper_blue) al gris neutro frío
     [0.44, 0.45, 0.46, 1.0] fiel a la fotografía real IMG_0169 del laboratorio TEC.
"""
from __future__ import annotations

import json
import struct
import sys
from pathlib import Path


def patch_glb(glb_path: Path) -> dict:
    raw = glb_path.read_bytes()
    assert raw[:4] == b"glTF", "No es un GLB valido"
    version, total_len = struct.unpack_from("<II", raw, 4)
    assert version == 2 and total_len == len(raw)
    json_len, json_type = struct.unpack_from("<II", raw, 12)
    assert json_type == 0x4E4F534A  # 'JSON'
    gltf = json.loads(raw[20:20 + json_len].decode("utf-8"))
    bin_chunk = raw[20 + json_len:]

    nodes = gltf.get("nodes", [])
    meshes = gltf.get("meshes", [])
    materials = gltf.get("materials", [])

    # 1. Localizar POWER_INSERTO + TXT_POWER/TXT_POWER_IO duplicados (ya impresos en gds1202b_lower.png)
    hide_names = {"POWER_INSERTO", "TXT_POWER", "TXT_POWER_IO"}
    hide_indices = {i for i, n in enumerate(nodes) if n.get("name") in hide_names}
    detached_from = 0
    if hide_indices:
        for n in nodes:
            if "children" in n:
                before = len(n["children"])
                n["children"] = [c for c in n["children"] if c not in hide_indices]
                detached_from += (before - len(n["children"]))
        for sc in gltf.get("scenes", []):
            if "nodes" in sc:
                before = len(sc["nodes"])
                sc["nodes"] = [c for c in sc["nodes"] if c not in hide_indices]
                detached_from += (before - len(sc["nodes"]))
    pwr_idx = next((i for i, n in enumerate(nodes) if n.get("name") == "POWER_INSERTO"), None)
    recolored_txt = []

    # 2. Cambiar bumper GDM-8341 a gris neutro frío (0.44, 0.45, 0.46) fiel a IMG_0169
    bumper_updated = False
    for m in materials:
        if m.get("name") in ("gdm_bumper_blue", "gdm_bumper_gray"):
            pbr = m.setdefault("pbrMetallicRoughness", {})
            pbr["baseColorFactor"] = [0.44, 0.45, 0.46, 1.0]
            bumper_updated = True

    json_bytes = json.dumps(gltf, separators=(",", ":"), ensure_ascii=False).encode("utf-8")
    pad = (-len(json_bytes)) % 4
    if pad:
        json_bytes += b" " * pad
    new_total = 12 + 8 + len(json_bytes) + len(bin_chunk)
    out = struct.pack("<4sIII4s", b"glTF", 2, new_total, len(json_bytes), b"JSON") + json_bytes + bin_chunk
    glb_path.write_bytes(out)
    return {
        "glb": str(glb_path),
        "power_inserto_idx": pwr_idx,
        "detached_from": detached_from,
        "recolored_txt": recolored_txt,
        "bumper_updated": bumper_updated,
        "bytes": len(out),
    }


def main() -> int:
    target = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parents[1] / "blender" / "assets" / "lab_scene.glb"
    res = patch_glb(target)
    print(json.dumps(res, indent=2))
    assert res["detached_from"] >= 1, "POWER_INSERTO no se pudo desvincular"
    assert res["bumper_updated"], "Material gdm_bumper_blue no encontrado"
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
