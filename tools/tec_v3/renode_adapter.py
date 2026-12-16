"""Bounded STM32F4 Thumb instruction execution through portable Renode.

Runs an isolated virtual machine, not host code. Currently loads raw Thumb
halfwords at SRAM base; ELF, GPIO co-simulation and live 3D are not implemented.
"""
import os
from pathlib import Path
import re
import subprocess

DEFAULT = r"D:\DevTools\Renode\1.17.1\renode_1.17.1-portable\renode.exe"


def evaluate(request):
    if not isinstance(request, dict) or request.get("kind") != "stm32f4_thumb":
        raise ValueError("expected stm32f4_thumb")
    words = request.get("halfwords")
    steps = request.get("steps")
    if (not isinstance(words, list) or not 1 <= len(words) <= 128
            or any(type(w) is not int or not 0 <= w <= 65535 for w in words)
            or type(steps) is not int or not 1 <= steps <= 256):
        raise ValueError("expected 1..128 Thumb halfwords and 1..256 steps")
    expected = request.get("expected_r0")
    if expected is not None and (type(expected) is not int or not 0 <= expected <= 0xffffffff):
        raise ValueError("expected_r0 must be uint32")
    exe = Path(os.environ.get("LAB_RENODE_EXE", DEFAULT)).resolve(strict=True)
    if len(words) % 2:
        words = words + [0xe7fe]
    commands = ["mach create", "machine LoadPlatformDescription @platforms/cpus/stm32f4.repl"]
    for i in range(0, len(words), 2):
        commands.append(f"sysbus WriteDoubleWord 0x{0x20000000+2*i:x} 0x{words[i]|(words[i+1]<<16):08x}")
    commands += ["cpu PC 0x20000001", f"cpu Step {steps}", "cpu GetRegister 0", "quit"]
    try:
        run = subprocess.run([str(exe), "--disable-gui", "--console", "--plain", "-e", "; ".join(commands)],
                             cwd=exe.parent, stdin=subprocess.DEVNULL, capture_output=True,
                             text=True, errors="replace", timeout=120)
    except subprocess.TimeoutExpired as exc:
        log=exc.stdout or b""
        if isinstance(log,bytes):log=log.decode("utf-8",errors="replace")
        raise RuntimeError("Renode platform execution timed out: "+log[-2000:]) from exc
    output = run.stdout + "\n" + run.stderr
    values = re.findall(r"(?im)^\s*(0x[0-9a-f]+)\s*$", output)
    if run.returncode or "Renode is quitting" not in output or len(values) < 2:
        raise RuntimeError("Renode did not complete bounded execution: " + output[-2500:])
    r0 = int(values[-1],16)
    return {"ok": expected is None or r0 == expected, "backend":"Renode",
            "platform":"STM32F4", "pc_after":values[-2], "r0":r0, "expected_r0":expected,
            "steps":steps, "scope":"bounded Thumb instruction execution in SRAM",
            "console":output[-10000:]}

