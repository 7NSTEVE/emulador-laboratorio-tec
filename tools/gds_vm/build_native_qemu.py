#!/usr/bin/env python3
"""Patch, build, and bundle native Windows x64 qemu-system-arm.exe with
GDS-1000B virtual PL FPGA devices (zero WSL2, zero C: installation).

Usage:
    python tools/gds_vm/build_native_qemu.py [--qemu-root D:\\gds1000b-vm]
"""
from __future__ import annotations

import argparse
import os
import re
import shutil
import struct
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
DEVICES_DIR = Path(__file__).resolve().parent / "qemu_devices"
PATCHES_DIR = Path(__file__).resolve().parent / "patches"
MSYS2_BASH = Path(r"D:\DevTools\msys64\usr\bin\bash.exe")
UCRT64_BIN = Path(r"D:\DevTools\msys64\ucrt64\bin")
GIT_EXE = Path(r"D:\DevTools\Tools\Git\cmd\git.exe")

DEVICE_FILES = (
    "gds1000b_vm.h",
    "gds1000b_fpga_core.c",
    "gds1000b_lcdc.c",
    "gds1000b_iofpga.c",
)

ARM_MACHINE_FILES = (
    "nanovna_h4_machine.c",
    "tinysa_ultra_machine.c",
)

QEMU_PATCHES = (
    "0001-hw-misc-gds1000b-meson.patch",
    "0002-cadence-uart-64b-fifo.patch",
    "0003-xilinx-zynq-gds1000b-machine.patch",
    "0004-hw-arm-nanovna-h4-meson.patch",
    "0005-hw-arm-tinysa-ultra-meson.patch",
)


def pe_imported_dlls(pe_path: Path) -> list[str]:
    """Read PE32/PE32+ import directory DLL names without external tools."""
    data = pe_path.read_bytes()
    if len(data) < 0x40 or data[:2] != b"MZ":
        return []
    pe_off = struct.unpack_from("<I", data, 0x3c)[0]
    if data[pe_off:pe_off + 4] != b"PE\x00\x00":
        return []
    num_sec = struct.unpack_from("<H", data, pe_off + 6)[0]
    opt_sz = struct.unpack_from("<H", data, pe_off + 20)[0]
    opt_off = pe_off + 24
    magic = struct.unpack_from("<H", data, opt_off)[0]
    dd_off = opt_off + (112 if magic == 0x20b else 96)
    imp_rva, imp_sz = struct.unpack_from("<II", data, dd_off + 8)
    if imp_rva == 0:
        return []
    sec_off = opt_off + opt_sz
    sections = []
    for i in range(num_sec):
        s = sec_off + i * 40
        vsz, vrva, rsz, roff = struct.unpack_from("<IIII", data, s + 8)
        sections.append((vrva, max(vsz, rsz), roff))

    def rva_to_off(rva: int) -> int | None:
        for vrva, vsz, roff in sections:
            if vrva <= rva < vrva + vsz:
                return roff + (rva - vrva)
        return None

    off = rva_to_off(imp_rva)
    if off is None:
        return []
    dlls: list[str] = []
    while off + 20 <= len(data):
        _, _, _, name_rva, _ = struct.unpack_from("<IIIII", data, off)
        if name_rva == 0:
            break
        noff = rva_to_off(name_rva)
        if noff is not None:
            end = data.find(b"\x00", noff)
            if end > noff:
                dlls.append(data[noff:end].decode("ascii", errors="ignore"))
        off += 20
    return dlls


def collect_ucrt64_dlls(root_binaries: list[Path], out_dir: Path) -> list[str]:
    """Copy exact recursive UCRT64 DLL closure into out_dir."""
    out_dir.mkdir(parents=True, exist_ok=True)
    queue = list(root_binaries)
    seen: set[str] = set()
    copied: list[str] = []
    while queue:
        cur = queue.pop(0)
        for dll in pe_imported_dlls(cur):
            low = dll.lower()
            if low in seen:
                continue
            seen.add(low)
            cand = UCRT64_BIN / dll
            if not cand.exists():
                # Case-insensitive lookup in UCRT64_BIN
                matches = [p for p in UCRT64_BIN.glob("*.dll") if p.name.lower() == low]
                cand = matches[0] if matches else None
            if cand and cand.is_file():
                dst = out_dir / cand.name
                shutil.copy2(cand, dst)
                copied.append(cand.name)
                queue.append(dst)
    return sorted(copied)


def apply_versioned_patch(qemu_src: Path, patch_file: Path) -> None:
    """Apply a versioned unified diff idempotently using git apply --check / -R --check."""
    if not patch_file.is_file():
        raise RuntimeError(f"Missing versioned QEMU patch: {patch_file}")
    git_cmd = str(GIT_EXE) if GIT_EXE.is_file() else "git"
    # Check if already applied cleanly (reverse-check succeeds)
    r_rev = subprocess.run(
        [git_cmd, "apply", "--reverse", "--check", "--ignore-whitespace", str(patch_file)],
        cwd=str(qemu_src), capture_output=True, text=True,
    )
    if r_rev.returncode == 0:
        print(f"[patch] verified already applied: {patch_file.name}")
        return
    # Verify forward apply and apply cleanly
    r_fwd = subprocess.run(
        [git_cmd, "apply", "--check", str(patch_file)],
        cwd=str(qemu_src), capture_output=True, text=True,
    )
    if r_fwd.returncode != 0:
        raise RuntimeError(
            f"Versioned patch {patch_file.name} does not apply cleanly to {qemu_src}:\n"
            f"{r_fwd.stderr.strip()}"
        )
    subprocess.run([git_cmd, "apply", str(patch_file)], cwd=str(qemu_src), check=True)
    print(f"[patch] applied {patch_file.name}")


def patch_qemu_tree(qemu_src: Path) -> None:
    hw_misc = qemu_src / "hw" / "misc"
    for name in DEVICE_FILES:
        src = DEVICES_DIR / name
        dst = hw_misc / name
        if not dst.exists() or dst.read_bytes() != src.read_bytes():
            shutil.copy2(src, dst)
            print(f"[patch] copied {name} -> {dst}")

    hw_arm = qemu_src / "hw" / "arm"
    for name in ARM_MACHINE_FILES:
        src = DEVICES_DIR / name
        dst = hw_arm / name
        if not dst.exists() or dst.read_bytes() != src.read_bytes():
            shutil.copy2(src, dst)
            print(f"[patch] copied {name} -> {dst}")

    for patch_name in QEMU_PATCHES:
        apply_versioned_patch(qemu_src, PATCHES_DIR / patch_name)


def fix_build_ninja_paths(build_dir: Path) -> None:
    bn = build_dir / "build.ninja"
    if not bn.exists():
        return
    raw = bn.read_bytes()
    orig = raw
    pat = re.compile(rb"D(?:\$:|:)/Lenguajes[^/\"'\r\n]*/msys64")
    if pat.search(raw):
        raw = pat.sub(
            lambda mm: b"D$:/DevTools/msys64" if b"$:" in mm.group(0) else b"D:/DevTools/msys64",
            raw,
        )
    # Normalize relocated D:/gds1000b-vm paths to relative paths so incremental ninja works in-repo
    if b"gds1000b-vm/" in raw and not Path(r"D:\gds1000b-vm\src\qemu-10.0.0").is_dir():
        raw = raw.replace(b"D$:/gds1000b-vm/src/", b"../src/")
        raw = raw.replace(b"D:/gds1000b-vm/src/", b"../src/")
        raw = raw.replace(b"D$:/gds1000b-vm/build/", b"./")
        raw = raw.replace(b"D:/gds1000b-vm/build/", b"./")
    if raw != orig:
        bn.write_bytes(raw)
        print("[fix] normalized paths in build.ninja for in-repo incremental build")


def msys_path(p: Path) -> str:
    s = str(p.resolve()).replace("\\", "/")
    if len(s) >= 2 and s[1] == ":":
        return f"/{s[0].lower()}{s[2:]}"
    return s


def run_ninja(qemu_root: Path, build_dir: Path) -> None:
    import shlex
    pyfix = shlex.quote(msys_path(qemu_root / "pyfix"))
    bdir = shlex.quote(msys_path(build_dir))
    env_prefix = (
        f"export PATH=/ucrt64/bin:/usr/bin; export LC_ALL=C; export LANG=C; "
        f"export TEMP=/d/Temp; export TMP=/d/Temp; export PYTHONPATH={pyfix}; "
    )
    # 1. Normalize relocated/non-ASCII paths BEFORE invoking ninja so all cached .obj stay incremental
    fix_build_ninja_paths(build_dir)
    if Path(r"D:\gds1000b-vm\src\qemu-10.0.0").is_dir():
        meson_regen = env_prefix + f"ninja -C {bdir} build.ninja"
        subprocess.run([str(MSYS2_BASH), "-lc", meson_regen], check=False)
        fix_build_ninja_paths(build_dir)

    # 2. Now compile only the changed GDS-1000B / NanoVNA / tinySA C files and link qemu-system-arm.exe
    cmd_str = env_prefix + f"ninja -C {bdir} qemu-system-arm.exe"
    r = subprocess.run([str(MSYS2_BASH), "-lc", cmd_str], check=False)
    if r.returncode != 0:
        raise RuntimeError(f"ninja build failed with exit code {r.returncode}")


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--qemu-root", type=Path, default=None)
    args = ap.parse_args()

    if args.qemu_root is not None:
        qemu_root = args.qemu_root
    elif (ROOT / "gds1000b-vm").is_dir():
        qemu_root = ROOT / "gds1000b-vm"
    else:
        qemu_root = Path(r"D:\gds1000b-vm")
    qemu_src = qemu_root / "src" / "qemu-10.0.0"
    build_dir = qemu_root / "build"
    bin_dir = qemu_root / "bin"

    if not qemu_src.is_dir():
        print(f"ERROR: QEMU source directory not found: {qemu_src}", file=sys.stderr)
        return 1

    patch_qemu_tree(qemu_src)
    run_ninja(qemu_root, build_dir)

    qemu_exe = build_dir / "qemu-system-arm.exe"
    if not qemu_exe.is_file():
        print(f"ERROR: Missing compiled binary: {qemu_exe}", file=sys.stderr)
        return 1

    bin_dir.mkdir(parents=True, exist_ok=True)
    dst_exe = bin_dir / "qemu-system-arm.exe"
    shutil.copy2(qemu_exe, dst_exe)
    strip_exe = UCRT64_BIN / "strip.exe"
    if strip_exe.is_file():
        subprocess.run([str(strip_exe), "--strip-unneeded", str(dst_exe)], check=False)
        print(f"[strip] {dst_exe} -> {dst_exe.stat().st_size / (1024*1024):.1f} MiB")

    # Extra runtime DLLs needed by gds_bridge_daemon.exe (UBIFS LZO + DTB libfdt + ZIP/gzip zlib)
    extra_dlls = [UCRT64_BIN / name for name in ("liblzo2-2.dll", "libfdt-1.dll", "zlib1.dll")]
    roots = [dst_exe]
    for ed in extra_dlls:
        if ed.is_file():
            dst = bin_dir / ed.name
            shutil.copy2(ed, dst)
            roots.append(dst)

    dlls = collect_ucrt64_dlls(roots, bin_dir)
    print(f"[bundle] copied qemu-system-arm.exe + {len(dlls)} runtime DLLs into {bin_dir}")

    # Sync compiled binary into repo build/gds_vm so local tests always exercise the newest QEMU
    repo_build_gds_vm = ROOT / "build" / "gds_vm"
    if repo_build_gds_vm.is_dir():
        shutil.copy2(dst_exe, repo_build_gds_vm / "qemu-system-arm.exe")
        print(f"[sync] updated {repo_build_gds_vm / 'qemu-system-arm.exe'}")

    # Verify standalone execution with CLEAN PATH (no MSYS2 on PATH!)
    clean_env = {"SystemRoot": os.environ.get("SystemRoot", r"C:\Windows"), "PATH": str(bin_dir)}
    r_ver = subprocess.run([str(dst_exe), "--version"], env=clean_env, capture_output=True, text=True, check=True)
    r_mach = subprocess.run([str(dst_exe), "-M", "help"], env=clean_env, capture_output=True, text=True, check=True)
    has_gds = "xilinx-zynq-gds1000b" in r_mach.stdout
    has_vna = "nanovna-h4" in r_mach.stdout
    print("[verify] standalone version:", r_ver.stdout.splitlines()[0])
    print("[verify] xilinx-zynq-gds1000b registered:", has_gds)
    print("[verify] nanovna-h4 registered:", has_vna)
    if not (has_gds and has_vna):
        return 2
    return 0


if __name__ == "__main__":
    sys.exit(main())
