"""Compile and simulate one original ATmega328P fixture, never a corpus file.

    python -B tools/tec_v3/check_avr.py [--save-hex build/NEW.hex] [--strict-cycles]

Requires installed AVR GCC, avr-objcopy and build/lab_cli. No board, upload,
Arduino runtime or external source path. UART checks UDR writes, not wire timing.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parents[2]
FIXTURE = ROOT / "tests/tec_v3/fixtures/uno_timer_uart.c"
EXE = ".exe" if os.name == "nt" else ""
CLI = ROOT / "build" / ("lab_cli" + EXE)
CLOCK = 16_000_000
PERIOD_US = 256 * 256 * 1_000_000 // CLOCK  # 8-bit overflow with prescaler /256
# Bracket the first four overflows. Allow 16 us for startup and ISR completion.
SAMPLES = [1000] + [edge * PERIOD_US + offset for edge in range(1, 5) for offset in (-16, 16)]


def toolchain():
    gcc = shutil.which("avr-gcc")
    dirs = [Path(gcc).resolve().parent] if gcc else []
    if os.name == "nt":
        # Arduino CLI's installed AVR package may not be on PATH.
        base = Path("D:/DevTools/arduino-cli/data/packages/arduino/tools/avr-gcc")
        dirs.extend(sorted(base.glob("*/bin"), reverse=True))
    for folder in dirs:
        pair = tuple(folder / (name + EXE) for name in ("avr-gcc", "avr-objcopy"))
        if all(p.is_file() and not p.resolve().is_relative_to(ROOT) for p in pair):
            return pair
    return None


def image_size(data):
    """Independent Intel HEX check for contiguous, zero-based, <=32 KiB output."""
    size, eof = 0, False
    for line in data.splitlines():
        if eof or not line.startswith(b":"):
            raise ValueError("unexpected HEX record")
        record = bytes.fromhex(line[1:].decode("ascii"))
        if len(record) < 5 or record[0] + 5 != len(record) or len(line) != 1 + 2 * len(record):
            raise ValueError("HEX record length")
        if sum(record) & 255:
            raise ValueError("HEX checksum")
        if record == bytes.fromhex("00000001FF"):
            eof = True
        elif record[3] or int.from_bytes(record[1:3], "big") != size or not record[0]:
            raise ValueError("non-contiguous or unexpected HEX record type")
        else:
            size += record[0]
    if not eof or not 0 < size <= 32768 or size % 2:
        raise ValueError("missing EOF or invalid flash size")
    return size


def simulate():
    tools = toolchain()
    if not tools:
        raise FileNotFoundError("install AVR GCC and avr-objcopy before running this check")
    if FIXTURE.resolve() != FIXTURE or CLI.resolve() != CLI:
        raise ValueError("expected a local fixture and lab_cli, not a link")
    gcc, objcopy = tools
    with tempfile.TemporaryDirectory(dir=CLI.parent) as work:
        env = dict(os.environ, TEMP=work, TMP=work, TMPDIR=work)
        for key in ("CPATH", "C_INCLUDE_PATH", "COMPILER_PATH", "LIBRARY_PATH", "GCC_EXEC_PREFIX"):
            env.pop(key, None)

        def run(*cmd):
            return subprocess.run(cmd, cwd=work, env=env, timeout=20, check=True,
                                  stdin=subprocess.DEVNULL, stdout=subprocess.PIPE).stdout

        version = run(gcc, "--version").decode("ascii", "replace").splitlines()[0]
        run(gcc, "-Os", "-mmcu=atmega328p", "-DF_CPU=16000000UL",
            os.path.relpath(FIXTURE, work), "-o", "timer.elf")
        run(objcopy, "-O", "ihex", "-R", ".eeprom", "timer.elf", "timer.hex")
        data = Path(work, "timer.hex").read_bytes()
        image_size(data)
        samples = [json.loads(run(CLI, "--avr-hex", "timer.hex", "--avr-ms", f"{us / 1000:.3f}"))
                   for us in SAMPLES]
        # Locate the minimum requested cycle count at which each of IRQs 1
        # and 4 has entered. The difference cancels C startup time. If the
        # entry cost is charged but timers stand still, it grows by 12 cycles.
        thresholds = []
        for event in (1, 4):
            lo = SAMPLES[2 * event - 1] * CLOCK // 1_000_000
            hi = SAMPLES[2 * event] * CLOCK // 1_000_000
            while hi - lo > 1:
                mid = (lo + hi) // 2
                ms = f"{mid * 1000 / CLOCK:.7f}"
                snap = json.loads(run(CLI, "--avr-hex", "timer.hex", "--avr-ms", ms))
                if snap["avr"]["interruptCount"] < event:
                    lo = mid
                else:
                    hi = mid
            thresholds.append(hi)
        return version, data, samples, thresholds


def verify(data, samples, thresholds):
    """Compare independent reset-to-time runs. Do not hide interrupt cycle drift."""
    size = image_size(data)
    rows = []
    for us, state in zip(SAMPLES, samples, strict=True):
        count = us // PERIOD_US
        high = bool(count % 2)
        port = 32 if high else 0
        uart = "".join("HL"[i % 2] for i in range(count))
        target = us * CLOCK // 1_000_000
        avr = state["avr"]
        led = next(p for p in state["pins"] if p["index"] == 13)
        if state["sketchId"] != "custom_hex" or state["clockHz"] != CLOCK:
            raise ValueError(f"wrong board mode or time at {us} us")
        expected = {"programBytes": size, "ddrB": 32, "portB": port, "pinB": port,
                    "interruptCount": count, "unknownOpcodeCount": 0}
        for key, value in expected.items():
            if avr.get(key) != value:
                raise ValueError(f"{key} at {us} us: expected {value}, got {avr.get(key)}")
        if avr["sp"] != samples[0]["avr"]["sp"] or not avr["sreg"] & 0x80:
            raise ValueError(f"interrupt return state at {us} us")
        if led["name"] != "D13" or led["mode"] != "OUTPUT" or led["digitalHigh"] is not high:
            raise ValueError(f"D13 at {us} us")
        serial = state["actuators"]["serialLog"]
        if serial != uart:
            raise ValueError(f"UART at {us} us: expected {uart!r}, got {serial!r}")
        # The idle instruction is a two-cycle RJMP. A step may round up by
        # one cycle. An older core additionally counted four cycles per IRQ
        # outside the step budget. Preserve and flag that discrepancy.
        delta = avr["cycles"] - target
        if delta not in (0, 1, 4 * count, 4 * count + 1):
            raise ValueError(f"unexpected cycle count at {us} us: delta={delta}")
        # The step can finish a two-cycle RJMP one cycle past the request.
        # Validate the reported CPU clock against the actual cycle count to 1 ns.
        # Legacy IRQ drift remains an explicit cycleBudgetMatch=False, never a pass.
        reported = state["simTimeSec"] * CLOCK
        times = (avr["cycles"],) if delta <= 1 else (avr["cycles"], target, target + 1)
        if not any(abs(reported - cycles) <= CLOCK * 1e-9 for cycles in times):
            raise ValueError(f"CPU time disagrees with executed cycles at {us} us")
        rows.append({"us": us, "interrupts": avr["interruptCount"], "d13": led["digitalHigh"],
                     "uart": serial, "targetCycles": target, "actualCycles": avr["cycles"],
                     "excessCycles": delta})
    expected_span = 3 * PERIOD_US * CLOCK // 1_000_000
    measured_span = thresholds[1] - thresholds[0]
    if abs(measured_span - expected_span) > 1:
        raise ValueError(f"IRQ threshold separation {measured_span} vs {expected_span} cycles")
    return {"irq1And4Thresholds": thresholds, "threePeriodsCycles": measured_span,
            "scope": "local standalone C fixture; simulated D13 and UART bytes, not physical timing",
            "clockHz": CLOCK, "timer0OverflowUs": PERIOD_US, "programBytes": size,
            "hexSha256": hashlib.sha256(data).hexdigest(), "functionalMatch": True,
            "cycleBudgetMatch": all(r["excessCycles"] <= 1 for r in rows), "samples": rows}


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--save-hex", type=Path, help="New fixture HEX under build/")
    parser.add_argument("--strict-cycles", action="store_true", help="Exit 1 if IRQ cost exceeds budget")
    args = parser.parse_args(argv)
    if args.save_hex and (args.save_hex.suffix != ".hex" or
                          not args.save_hex.resolve().is_relative_to(ROOT / "build")):
        parser.error("expected a new .hex file in build/")
    digest = hashlib.sha256(CLI.read_bytes()).hexdigest()
    compiler, data, samples, thresholds = simulate()
    if hashlib.sha256(CLI.read_bytes()).hexdigest() != digest:
        raise RuntimeError("lab_cli changed during validation")
    report = verify(data, samples, thresholds)
    report.update(compiler=compiler, cliSha256=digest,
                  fixtureSha256=hashlib.sha256(FIXTURE.read_bytes()).hexdigest())
    if args.save_hex:
        with args.save_hex.open("xb") as fp:
            fp.write(data)
    print(json.dumps(report, sort_keys=True, indent=2))
    return int(args.strict_cycles and not report["cycleBudgetMatch"])


if __name__ == "__main__":
    raise SystemExit(main())
