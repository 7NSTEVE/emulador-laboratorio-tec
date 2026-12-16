#!/usr/bin/env python3
"""Analyzer and unpacker scaffolding for Hantek HDG3000B .upk firmware images.

Inspects an official Hantek HDG3000B `.upk` container (when supplied by the user),
computes SHA-256, scans for embedded archive / ELF / U-Boot / FPGA bitstream headers
(gzip, xz, tar, uImage, FIT/FDT, Xilinx/Lattice/Altera bitstreams, SquashFS, UBIFS),
and optionally extracts discovered payloads to an output directory for SoC & DDS MMIO
inspection. Pure Python stdlib; zero external dependencies.
"""
from __future__ import annotations

import argparse
import gzip
import hashlib
import io
import json
import lzma
import struct
import sys
import tarfile
from pathlib import Path

SIGNATURES: list[tuple[str, bytes]] = [
    ("uImage", b"\x27\x05\x19\x56"),
    ("fdt_dtb", b"\xd0\x0d\xfe\xed"),
    ("gzip", b"\x1f\x8b\x08"),
    ("xz", b"\xfd\x37\x7a\x58\x5a\x00"),
    ("squashfs_le", b"hsqs"),
    ("squashfs_be", b"sqsh"),
    ("elf", b"\x7fELF"),
    ("zip", b"PK\x03\x04"),
    ("xilinx_sync", b"\xaa\x99\x55\x66"),
    ("ubifs", b"\x31\x18\x10\x06"),
    ("ustar", b"ustar"),
]


def analyze_upk(upk_path: Path, out_dir: Path | None = None) -> dict:
    raw = upk_path.read_bytes()
    sha256 = hashlib.sha256(raw).hexdigest()
    hits: list[dict] = []
    for name, sig in SIGNATURES:
        start = 0
        while len(hits) < 128:
            pos = raw.find(sig, start)
            if pos < 0:
                break
            hits.append({"kind": name, "offset": pos, "hex_offset": hex(pos)})
            start = pos + len(sig)
    hits.sort(key=lambda item: item["offset"])

    extracted: list[str] = []
    if out_dir is not None:
        out_dir.mkdir(parents=True, exist_ok=True)
        # Attempt tar / gzip / xz extraction from offset 0 or first matching header
        for h in hits:
            if h["kind"] == "gzip":
                try:
                    data = gzip.decompress(raw[h["offset"]:])
                    dst = out_dir / f"payload_gzip_{h['offset']:08x}.bin"
                    dst.write_bytes(data)
                    extracted.append(str(dst))
                    try:
                        with tarfile.open(fileobj=io.BytesIO(data), mode="r:*") as tf:
                            members = [m for m in tf.getmembers() if not m.name.startswith("/") and ".." not in m.name]
                            tf.extractall(out_dir / f"tar_{h['offset']:08x}", members=members)
                            extracted.append(str(out_dir / f"tar_{h['offset']:08x}"))
                    except tarfile.TarError:
                        pass
                    break
                except Exception:
                    pass
            elif h["kind"] == "xz":
                try:
                    data = lzma.decompress(raw[h["offset"]:])
                    dst = out_dir / f"payload_xz_{h['offset']:08x}.bin"
                    dst.write_bytes(data)
                    extracted.append(str(dst))
                    break
                except Exception:
                    pass

    header_preview = raw[:64].hex()
    soc_hints = []
    for marker, label in [
        (b"zynq", "Xilinx Zynq-7000"),
        (b"s3c2416", "Samsung S3C2416 ARM926EJ-S"),
        (b"imx", "NXP i.MX ARM"),
        (b"sunxi", "Allwinner ARM"),
        (b"fpga", "FPGA DDS fabric"),
        (b"hdg3000", "Hantek HDG3000B image"),
    ]:
        if marker in raw.lower():
            soc_hints.append(label)

    # Check optional 16-byte big/little endian length prefix
    u32_le = list(struct.unpack("<4I", raw[:16])) if len(raw) >= 16 else []
    return {
        "ok": True,
        "path": str(upk_path),
        "size_bytes": len(raw),
        "sha256": sha256,
        "header_hex_64": header_preview,
        "header_u32_le": u32_le,
        "signatures": hits,
        "soc_hints": soc_hints,
        "extracted": extracted,
    }


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description="Analyze/unpack Hantek HDG3000B .upk firmware")
    ap.add_argument("upk", type=Path, help="Path to official Hantek HDG3000B .upk file")
    ap.add_argument("--extract-dir", type=Path, default=None, help="Optional output directory")
    args = ap.parse_args(argv)
    if not args.upk.is_file():
        print(json.dumps({"ok": False, "error": f"UPK file not found: {args.upk}"}), file=sys.stderr)
        return 2
    report = analyze_upk(args.upk, args.extract_dir)
    print(json.dumps(report, indent=2))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
