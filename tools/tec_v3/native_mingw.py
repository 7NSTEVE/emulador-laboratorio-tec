"""Locate the configured MinGW compiler's own PE startup files and libraries."""
import ctypes
import os
from pathlib import Path
import re
import subprocess


DEFAULT_UCRT_ROOT = Path(r"D:\DevTools\msys64\ucrt64")


def _short_alias(path):
    """8.3 names are optional on Windows volumes; never create one."""
    from ctypes import wintypes

    short_name = ctypes.WinDLL("kernel32", use_last_error=True).GetShortPathNameW
    short_name.argtypes = (wintypes.LPCWSTR, wintypes.LPWSTR, wintypes.DWORD)
    short_name.restype = wintypes.DWORD
    length = short_name(str(path), None, 0)
    if not 0 < length <= 32768:
        return None
    buffer = ctypes.create_unicode_buffer(length)
    returned = short_name(str(path), buffer, length)
    return Path(buffer.value) if 0 < returned < length and buffer.value.isascii() else None


def _layout_flags(root, target, version):
    if (not re.fullmatch(r"[A-Za-z0-9_]+-w64-mingw32", target)
            or not re.fullmatch(r"[0-9]+(?:\.[0-9]+){0,4}", version)):
        return []
    gcc_lib = root / "lib" / "gcc" / target / version
    ld_bin = root / target / "bin"
    sys_lib = root / "lib"
    if not all(p.is_file() for p in (gcc_lib / "crtbegin.o", gcc_lib / "crtend.o", ld_bin / "ld.exe",
                                     sys_lib / "crt2.o", sys_lib / "libkernel32.a")):
        return []
    return ["-B" + path.as_posix() + "/" for path in (gcc_lib, ld_bin, sys_lib)]


def linker_flags(compiler, env):
    if os.name != "nt":
        return []
    # Do not resolve the executable: an ASCII spelling may reference a
    # compiler installed under a path that its native linker cannot open.
    compiler = Path(compiler).absolute()
    root = compiler.parent.parent
    if not str(root).isascii():
        candidates = (_short_alias(root), DEFAULT_UCRT_ROOT)
        for alias in candidates:
            if alias is not None and str(alias).isascii():
                try:
                    if (alias / "bin" / compiler.name).samefile(compiler):
                        root = alias
                        break
                except OSError:
                    pass
        else:
            # No equivalent ASCII spelling found. Ordinary compiler discovery
            # may still work; never substitute another compiler/toolchain.
            return []
    if not (root / "lib" / "gcc").is_dir():
        return []
    try:
        def reported(arg):
            got = subprocess.run([str(compiler), arg], check=True, capture_output=True,
                                 text=True, encoding="ascii", errors="replace", env=env, timeout=10)
            return got.stdout.strip()

        return _layout_flags(root, reported("-dumpmachine"), reported("-dumpfullversion"))
    except (OSError, subprocess.SubprocessError):
        return []
