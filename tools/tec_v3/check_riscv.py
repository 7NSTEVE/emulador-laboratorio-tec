"""Exercise just the built-in RV32 simulator with two self-contained programs.

Run: python -B tools/tec_v3/check_riscv.py
No file, source or program arguments. The examples are inline, not from the Drive.
The integer oracle is independent of the instruction loops. Timing checks apply
only to the lab's didactic model and its last 16 snapshots, not to physical CPUs.
"""
from __future__ import annotations

import hashlib
import json
import math
import os
from pathlib import Path
import subprocess


ROOT = Path(__file__).resolve().parents[2]
CLI = ROOT / "build" / ("lab_cli.exe" if os.name == "nt" else "lab_cli")
ABI = ("zero ra sp gp tp t0 t1 t2 s0 s1 a0 a1 a2 a3 a4 a5 a6 a7 "
       "s2 s3 s4 s5 s6 s7 s8 s9 s10 s11 t3 t4 t5 t6").split()
BASE = 0x00400000
# Stay within the simulator's first 128 recorded instructions, including the exit.
CASES = tuple(("fib", n) for n in (0, 1, 7, 22)) + tuple(
    ("factorial", n) for n in (0, 1, 4, 13, 17, 34))

# Explicit x0 write, call/return, store/overwrite/reload, print and exit.
# If exit fails, execution falls through into the routine a second time.
PROGRAM = """.text
main:
    addi x0,x0,11
    addi t1,zero,{n}
    jal ra,calc
    addi a7,zero,1
    ecall
    addi a7,zero,10
    ecall
calc:
{body}
done:
    addi sp,sp,-16
    sw a0,0(sp)
    addi a0,zero,-1
    lw t3,0(sp)
    add a0,t3,zero
    addi sp,sp,16
    jalr zero,0(ra)
"""
BODY = {
    "fib": """    addi a0,zero,0
    addi t0,zero,1
    beq t1,zero,done
loop:
    add t2,a0,t0
    add a0,t0,zero
    add t0,t2,zero
    addi t1,t1,-1
    bne t1,zero,loop""",
    "factorial": """    addi a0,zero,1
    beq t1,zero,done
loop:
    mul a0,a0,t1
    addi t1,t1,-1
    bne t1,zero,loop""",
}


def fixture(kind, n):
    if type(n) is not int or (kind, n) not in CASES:
        raise ValueError("unknown fixture")
    return PROGRAM.format(n=n, body=BODY[kind])


def fib(n):
    # Count ways of tiling n-1 places with 1s and 2s, not an iterative RV loop.
    return sum(math.comb(n - 1 - k, k) for k in range((n + 1) // 2))


def signed32(value):
    return (value + 2**31) % 2**32 - 2**31


def expected(kind, n):
    is_fib = kind == "fib"
    exact = fib(n) if is_fib else math.factorial(n)
    value = signed32(exact)
    regs = dict.fromkeys(ABI, 0)
    regs.update(sp=0x7FFFEFFC, gp=0x10010000, ra=BASE + 12, a7=10, t3=value, a0=value)
    if is_fib:
        regs["t0"] = fib(n + 1)
        regs["t2"] = fib(n + 1) if n else 0

    # Derive dynamic op order analytically. One issue per slot plus one bubble
    # per taken branch/jump and one load/use stall after the stack read.
    init = ["addi", "addi", "jal"] + ["addi"] * (2 if is_fib else 1) + ["beq"]
    body = ["add", "add", "add", "addi", "bne"] if is_fib else ["mul", "addi", "bne"]
    end = "addi sw addi lw add addi jalr addi ecall addi ecall".split()
    ops = init + body * n + end
    flushes = 2 + int(n == 0) + max(0, n - 1)
    fields = {"pc": BASE + 28, "halted": True, "faulted": False, "fault": "",
              "console": str(value), "instructions": len(ops), "cycles": len(ops) + flushes + 1,
              "branch_flushes": flushes, "load_use_stalls": 1, "raw_forwards": n + 1, "div_by_zero": 0}
    return exact, fields, regs, ops


def verify(kind, n, result):
    """Validate observable architectural state and the exposed pipeline window."""
    source = fixture(kind, n)
    exact, fields, regs, ops = expected(kind, n)
    for group, expected_fields, actual in (("result", fields, result), ("regs", regs, result.get("regs", {}))):
        for name, wanted in expected_fields.items():
            got = actual.get(name)
            if type(got) is not type(wanted) or got != wanted:
                raise ValueError(f"{kind}({n}) {group}.{name}: expected {wanted!r}, got {got!r}")
    if set(result["regs"]) != set(ABI):
        raise ValueError("unexpected register set")

    pipeline = result.get("pipeline", [])
    if len(pipeline) != 16:
        raise ValueError("incomplete pipeline window")
    cycle = 0
    for index, op in enumerate(ops):
        jumping = op in ("jal", "jalr")
        taken = ((op == "beq" and n == 0)
                 or (op == "bne" and ops[index + 1] in ("add", "mul")))
        load_use = index > 0 and ops[index - 1] == "lw"
        cycle += 1 + int(jumping or taken) + int(load_use)
        if index < len(ops) - len(pipeline):
            continue
        row = pipeline[index - len(ops)]
        if row.get("cycle") != cycle:
            raise ValueError(f"pipeline timing at instruction {index + 1}")
        if load_use and row.get("hazard") != "LOAD_USE_STALL":
            raise ValueError("missing load-use stall")
        if jumping and row.get("hazard") != "BRANCH_FLUSH":
            raise ValueError("missing jump flush")
        for offset, stage in enumerate(("IF", "ID", "EX", "MEM", "WB")):
            wanted = ops[index - offset] if index >= offset else "NOP"
            if row.get(stage) != wanted:
                raise ValueError(f"pipeline stage {stage} at instruction {index + 1}")
    return {"program": kind, "n": n, "sourceSha256": hashlib.sha256(source.encode()).hexdigest(),
            "exact": str(exact), "expectedA0": regs["a0"], "observedA0": result["regs"]["a0"],
            "registersChecked": len(regs), "windowChecked": len(pipeline),
            **{name: result[name] for name in fields}}


def simulate(kind, n):
    source = fixture(kind, n)
    if CLI.resolve() != CLI:
        raise ValueError("expected local lab_cli, not a link")
    run = subprocess.run([str(CLI), "--riscv", source], cwd=CLI.parent, check=True, timeout=10,
                         stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    return json.loads(run.stdout)


def main():
    digest = hashlib.sha256(CLI.read_bytes()).hexdigest()
    cases = [verify(k, n, simulate(k, n)) for k, n in CASES]
    if hashlib.sha256(CLI.read_bytes()).hexdigest() != digest:
        raise RuntimeError("lab_cli changed during validation")
    print(json.dumps({"scope": "own RV32IM subset fixtures only; lab-specific timing",
                      "oracle": "binomial Fibonacci and Python factorial, signed low 32 bits",
                      "cliSha256": digest, "cases": cases}, indent=2, sort_keys=True))


if __name__ == "__main__":
    main()
