"""Check only the project's finite unsigned multiplier fixture (Icarus + Python).

    python -B tools/tec_v3/check_multiplier.py [--save-vcd NEW.vcd]

The checker never accepts a source path or runs material from the corpus.
This does not extend, execute, or establish correctness of any archived design.
"""
from __future__ import annotations

import argparse
import hashlib
import itertools
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile

from digital_projects import _vcd


ROOT = Path(__file__).resolve().parents[2]
FIXTURE = ROOT / "tests/tec_v3/fixtures/unsigned_multiplier.v"
MASK = 0xFFFFFFFF
VECTORS = ((3, 2), (MASK, MASK), (0, MASK), (1 << 31, 2), (0xA55A1234, 0x12345678))
WIDTHS = {"clk": 1, "reset": 1, "start": 1, "a": 32, "b": 32,
          "busy": 1, "done": 1, "product": 64}
LATENCY = 32
CYCLES = 2 + len(VECTORS) * (LATENCY + 2)
HALF_PS = 5000


def simulate():
    """Build exactly one local top level. Never invoke a shell, build system or user recipe."""
    compiler, runtime = shutil.which("iverilog"), shutil.which("vvp")
    if not compiler or not runtime:
        raise FileNotFoundError("Icarus Verilog (iverilog and vvp) required")
    if any(Path(p).resolve().is_relative_to(ROOT) for p in (compiler, runtime)):
        raise ValueError("use an installed Icarus toolchain outside the source tree")
    if FIXTURE.resolve() != FIXTURE:
        raise ValueError("expected the local test fixture, not a link")
    build = ROOT / "build"
    build.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=build) as work:
        source = os.path.relpath(FIXTURE, work)  # ASCII relative name even in a Unicode checkout.
        commands = ([compiler, "-g2012", "-Wall", "-s", "mult_tb", "-o", "test.vvp", source],
                    [runtime, "-n", "test.vvp", "-vcd"])
        for command in commands:
            subprocess.run(command, cwd=work, timeout=15, check=True,
                           stdin=subprocess.DEVNULL, stdout=subprocess.PIPE)
        return Path(work, "multiplier.vcd").read_bytes()


def verify(trace):
    """Check every edge after nonblocking updates, not just the final value."""
    names = {sig["symbol"]: sig["path"][-1] for sig in trace["signals"]
             if sig["path"][:-1] == ["mult_tb"]}
    widths = {names[sig["symbol"]]: sig["width"] for sig in trace["signals"]
              if sig["symbol"] in names}
    if widths != WIDTHS or len(names) != len(WIDTHS) or trace["timescaleFs"] != 1000:
        raise ValueError("unexpected fixture signals, widths or time units")
    if trace["lastTick"] != CYCLES * 2 * HALF_PS + 1000:
        raise ValueError("incomplete or extended fixture duration")

    state, results = {}, []
    product = edge = 0
    for edge, (tick, changes) in enumerate(itertools.groupby(trace["changes"], lambda e: e[0])):
        if tick != edge * HALF_PS or edge > 2 * CYCLES:
            raise ValueError("missing clock edge or off-clock change")
        rising = edge % 2 == 1
        changed = set()
        for _, symbol, bits in changes:
            name = names.get(symbol)
            if not name or name in changed:
                raise ValueError("unexpected or repeated event")
            changed.add(name)
            if tick and name != "clk" and rising != (name in {"done", "busy", "product"}):
                raise ValueError(f"wrong edge for {name} at {tick} ps")
            if "x" in bits or "z" in bits:
                if tick or name not in {"done", "busy", "product"}:
                    raise ValueError(f"indeterminate {name} at {tick} ps")
                continue
            state[name] = int(bits, 2)
        if "clk" not in changed or state["clk"] != rising:
            raise ValueError(f"clock polarity at {tick} ps")
        if not rising:
            continue

        cycle = (edge + 1) // 2  # count rising edges from one, including two reset cycles
        if cycle <= 2:
            expected = dict(reset=1, start=0, a=0, b=0, busy=0, done=0, product=0)
        else:
            vector, age = divmod(cycle - 3, LATENCY + 2)
            a, b = VECTORS[vector]
            invert = MASK if age >= 2 else 0
            if age == LATENCY:
                product = a * b  # Independent, arbitrary-precision oracle; no shift/add logic.
                results.append({"a": a, "b": b, "acceptedCycle": cycle - age, "doneCycle": cycle,
                                "donePs": tick, "expected": str(product),
                                "observed": str(state.get("product"))})
            expected = dict(reset=0, start=int(age in (0, 2)), a=a ^ invert, b=b ^ invert,
                            busy=int(age < LATENCY), done=int(age == LATENCY), product=product)
        for name, value in expected.items():
            if state.get(name) != value:
                raise ValueError(f"cycle {cycle}: {name} expected {value}, got {state.get(name)}")
    if edge != 2 * CYCLES or len(results) != len(VECTORS):
        raise ValueError("incomplete clock sequence")
    return {"scope": "independent-fixture-only", "oracle": "unsigned Python integer multiplication",
            "cycles": CYCLES, "latencyCycles": LATENCY, "donePulseCycles": 1,
            "ignoredBusyRequests": len(VECTORS), "vectors": results, "endPs": trace["lastTick"]}


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--save-vcd", type=Path, help="New fixture trace under build/")
    args = parser.parse_args(argv)
    if args.save_vcd and (args.save_vcd.suffix != ".vcd" or
                          not args.save_vcd.resolve().is_relative_to(ROOT / "build")):
        parser.error("expected a new .vcd file in build/")
    data = simulate()
    trace = _vcd(data.decode("ascii"))
    report = verify(trace)
    report.update(generator=trace["generator"], fixtureSha256=hashlib.sha256(FIXTURE.read_bytes()).hexdigest(),
                  vcdSha256=hashlib.sha256(data).hexdigest())
    if args.save_vcd:
        with args.save_vcd.open("xb") as out:
            out.write(data)
    print(json.dumps(report, indent=2, sort_keys=True))


if __name__ == "__main__":
    main()
