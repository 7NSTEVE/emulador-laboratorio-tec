"""Independent simavr ATmega328P reference execution (native Windows x64 first, WSL2 fallback)."""
import json
import os
import pathlib
import re
import subprocess
import tempfile
from native_mingw import DEFAULT_UCRT_ROOT, linker_flags

DEFAULT_NATIVE_ROOT = pathlib.Path(r"D:\DevTools\simavr\1.7")
DEFAULT_GCC = DEFAULT_UCRT_ROOT / "bin" / "gcc.exe"

C_TEMPLATE = r"""#include <stdint.h>
#include <stdio.h>
#include <simavr/sim_avr.h>
int main(void) {
    avr_t *avr = avr_make_mcu_by_name("atmega328p");
    if (!avr || avr_init(avr) != 0) return 2;
    avr->frequency = 16000000;
    uint8_t code[] = {%s};
    avr_loadcode(avr, code, sizeof(code), 0);
    avr->pc = 0;
    for (unsigned i = 0; i < %d; i++) {
        if (avr_run(avr) != cpu_Running) return 3;
    }
    printf("TEC_AVR_RESULT=%%u,%%u,%%llu\n", avr->data[%d], avr->pc, (unsigned long long)avr->cycle);
    avr_terminate(avr);
    return 0;
}
"""

WORKER = r'''
import json, pathlib, subprocess, tempfile
r=json.load(__import__("sys").stdin)
words=r["words"]
source=r"""#include <stdint.h>
#include <stdio.h>
#include <simavr/sim_avr.h>
int main(void) {
    avr_t *avr=avr_make_mcu_by_name("atmega328p");
    if (!avr || avr_init(avr)!=0) return 2;
    avr->frequency=16000000;
    uint8_t code[]={%s};
    avr_loadcode(avr,code,sizeof(code),0);
    avr->pc=0;
    for (unsigned i=0;i<%d;i++) {
        if (avr_run(avr)!=cpu_Running) return 3;
    }
    printf("TEC_AVR_RESULT=%%u,%%u,%%llu\n",avr->data[%d],avr->pc,(unsigned long long)avr->cycle);
    avr_terminate(avr);
    return 0;
}
""" % (",".join(str(x) for w in words for x in (w&255,w>>8)),r["steps"],r["register"])
with tempfile.TemporaryDirectory(prefix="tec-avr-") as d:
    p=pathlib.Path(d)
    (p/"main.c").write_text(source,encoding="utf-8")
    b=subprocess.run(["gcc","-std=c17","-O2","main.c","-lsimavr","-o","runner"],cwd=p,capture_output=True,text=True,timeout=30)
    if b.returncode: raise RuntimeError(b.stderr[-3000:])
    a=subprocess.run([str(p/"runner")],cwd=p,capture_output=True,text=True,timeout=10)
    rows=[s.split("=",1)[1] for s in a.stdout.splitlines() if s.startswith("TEC_AVR_RESULT=")]
    if a.returncode or len(rows)!=1: raise RuntimeError(a.stderr[-2000:]+a.stdout[-2000:])
    value,pc,cycles=map(int,rows[0].split(","))
print("TEC_WSL_RESULT="+json.dumps({"ok":value==r["expected"],"backend":"simavr","runtime":"wsl2","mcu":"atmega328p","register":r["register"],"value":value,"expected":r["expected"],"pc_bytes":pc,"cycles":cycles,"scope":"bounded AVR instruction execution; no live GPIO or circuit cosimulation"}))
'''


C_HEX_TEMPLATE = r"""#include <stdint.h>
#include <stdio.h>
#include <simavr/sim_avr.h>
#include <simavr/avr_uart.h>
static uint8_t g_uart[1024];
static unsigned g_uart_len = 0;
static void uart_cb(struct avr_irq_t *irq, uint32_t value, void *param) {
    (void)irq; (void)param;
    if (g_uart_len < sizeof(g_uart)) g_uart[g_uart_len++] = (uint8_t)(value & 0xFFu);
}
int main(void) {
    avr_t *avr = avr_make_mcu_by_name("atmega328p");
    if (!avr || avr_init(avr) != 0) return 2;
    avr->frequency = 16000000;
    avr_irq_t *irq = avr_io_getirq(avr, AVR_IOCTL_UART_GETIRQ('0'), UART_IRQ_OUTPUT);
    if (irq) avr_irq_register_notify(irq, uart_cb, NULL);
    uint8_t code[] = {%s};
    avr_loadcode(avr, code, sizeof(code), 0);
    avr->pc = 0;
    for (unsigned i = 0; i < %d; i++) {
        int st = avr_run(avr);
        if (st != cpu_Running && st != cpu_Sleeping) return 3;
    }
    printf("TEC_AVR_HEX=");
    for (unsigned r = 0; r < 32; r++) printf("%%s%%u", r ? "," : "", (unsigned)avr->data[r]);
    printf("|%%u|%%llu|%%u,%%u,%%u|", (unsigned)avr->pc, (unsigned long long)avr->cycle,
           (unsigned)avr->data[0x25], (unsigned)avr->data[0x28], (unsigned)avr->data[0x2B]);
    for (unsigned i = 0; i < g_uart_len; i++) printf("%%02x", g_uart[i]);
    printf("\n");
    avr_terminate(avr);
    return 0;
}
"""


def _parse_intel_hex(hex_text: str) -> bytes:
    if not isinstance(hex_text, str) or not hex_text.strip() or len(hex_text) > 131072:
        raise ValueError("hex_text must be a bounded Intel HEX string")
    mem: dict[int, int] = {}
    upper = 0
    saw_eof = False
    for raw_line in hex_text.splitlines():
        line = raw_line.strip()
        if not line:
            continue
        if not line.startswith(":") or len(line) < 11 or len(line) % 2 == 0:
            raise ValueError("invalid Intel HEX record")
        raw = bytes.fromhex(line[1:])
        if (sum(raw) & 0xFF) != 0:
            raise ValueError("Intel HEX checksum mismatch")
        count, addr, rec_type = raw[0], (raw[1] << 8) | raw[2], raw[3]
        if len(raw) != count + 5:
            raise ValueError("Intel HEX byte count mismatch")
        payload = raw[4:4 + count]
        if rec_type == 0:
            for i, b in enumerate(payload):
                ea = upper + addr + i
                if ea >= 32768:
                    raise ValueError("Intel HEX exceeds ATmega328P 32 KB flash")
                mem[ea] = b
        elif rec_type == 1:
            saw_eof = True
            break
        elif rec_type == 2 and count == 2:
            upper = ((payload[0] << 8) | payload[1]) << 4
        elif rec_type == 4 and count == 2:
            upper = ((payload[0] << 8) | payload[1]) << 16
    if not saw_eof or not mem:
        raise ValueError("Intel HEX missing data or EOF record")
    size = max(mem) + 1
    if size % 2:
        size += 1
    out = bytearray(0xFF for _ in range(size))
    for k, v in mem.items():
        out[k] = v
    return bytes(out)


def validate(r):
    if not isinstance(r, dict):
        raise ValueError("expected dict request")
    kind = r.get("kind")
    if kind == "avr_hex":
        code_bytes = _parse_intel_hex(r.get("hex_text", ""))
        steps = r.get("steps", 64)
        if type(steps) is not int or not 1 <= steps <= 200000:
            raise ValueError("steps must be 1..200000")
        return {"kind": "avr_hex", "code_bytes": list(code_bytes), "steps": steps}
    if kind != "avr_add":
        raise ValueError("expected avr_add or avr_hex")
    a, b = r.get("a"), r.get("b")
    if any(type(x) is not int or not 0 <= x <= 255 for x in (a, b)):
        raise ValueError("a and b must be unsigned bytes")
    # LDI R16,a; LDI R17,b; ADD R16,R17; RJMP .
    def ldi(reg, k):
        return 0xE000 | ((k & 0xF0) << 4) | ((reg - 16) << 4) | (k & 15)
    return {"kind": "avr_add", "words": [ldi(16, a), ldi(17, b), 0x0F01, 0xCFFF], "steps": 3, "register": 16, "expected": (a + b) & 255}


def _find_native_simavr():
    if os.environ.get("LAB_USE_WSL") == "1":
        return None
    root = pathlib.Path(os.environ.get("LAB_SIMAVR_ROOT", str(DEFAULT_NATIVE_ROOT)))
    lib_a = root / "lib" / "libsimavr.a"
    inc = root / "include"
    gcc = pathlib.Path(os.environ.get("LAB_MSYS_GCC", str(DEFAULT_GCC)))
    if lib_a.is_file() and inc.is_dir() and gcc.is_file():
        return root, lib_a, inc, gcc
    return None


def _evaluate_native(r, root, lib_a, inc, gcc):
    env = os.environ.copy()
    env["PATH"] = str(gcc.parent) + ";" + env.get("PATH", "")
    gcc_flags = linker_flags(gcc, env)
    if r.get("kind") == "avr_hex":
        byte_csv = ",".join(str(x) for x in r["code_bytes"])
        source = C_HEX_TEMPLATE % (byte_csv, r["steps"])
        with tempfile.TemporaryDirectory(prefix="lab-simavr-hex-") as td:
            p = pathlib.Path(td)
            (p / "main.c").write_text(source, encoding="utf-8")
            exe = p / "runner.exe"
            b = subprocess.run(
                [str(gcc), *gcc_flags, "-std=c17", "-O2", f"-I{inc}", str(p / "main.c"), str(lib_a), "-o", str(exe)],
                cwd=p, env=env, capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=30,
            )
            if b.returncode != 0:
                raise RuntimeError("native simavr hex compile failed: " + (b.stderr or "")[-2000:])
            a = subprocess.run([str(exe)], cwd=p, env=env, capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=15)
            rows = [s.split("=", 1)[1] for s in a.stdout.splitlines() if s.startswith("TEC_AVR_HEX=")]
            if a.returncode != 0 or len(rows) != 1:
                raise RuntimeError("native simavr hex run failed: " + a.stderr[-1500:] + a.stdout[-1500:])
            parts = rows[0].split("|")
            regs = [int(x) for x in parts[0].split(",")]
            pc = int(parts[1])
            cycles = int(parts[2])
            portb, portc, portd = map(int, parts[3].split(","))
            uart_hex = parts[4].strip() if len(parts) > 4 else ""
            uart_bytes = list(bytes.fromhex(uart_hex)) if uart_hex else []
        return {
            "ok": True,
            "backend": "simavr",
            "runtime": "native-windows-x64",
            "version": "1.7-win64",
            "mcu": "atmega328p",
            "kind": "avr_hex",
            "registers": regs,
            "pc_bytes": pc,
            "cycles": cycles,
            "gpio": {"PORTB": portb, "PORTC": portc, "PORTD": portd},
            "uart0_bytes": uart_bytes,
            "scope": "bounded Intel HEX execution on ATmega328P with register, GPIO and UART0 capture",
        }

    byte_csv = ",".join(str(x) for w in r["words"] for x in (w & 255, w >> 8))
    source = C_TEMPLATE % (byte_csv, r["steps"], r["register"])
    with tempfile.TemporaryDirectory(prefix="lab-simavr-") as td:
        p = pathlib.Path(td)
        (p / "main.c").write_text(source, encoding="utf-8")
        exe = p / "runner.exe"
        b = subprocess.run(
            [str(gcc), *gcc_flags, "-std=c17", "-O2", f"-I{inc}", str(p / "main.c"), str(lib_a), "-o", str(exe)],
            cwd=p, env=env, capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=30,
        )
        if b.returncode != 0:
            raise RuntimeError("native simavr compile failed: " + (b.stderr or "")[-2000:])
        a = subprocess.run([str(exe)], cwd=p, env=env, capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=10)
        rows = [s.split("=", 1)[1] for s in a.stdout.splitlines() if s.startswith("TEC_AVR_RESULT=")]
        if a.returncode != 0 or len(rows) != 1:
            raise RuntimeError("native simavr run failed: " + a.stderr[-1500:] + a.stdout[-1500:])
        value, pc, cycles = map(int, rows[0].split(","))
    return {
        "ok": value == r["expected"],
        "backend": "simavr",
        "runtime": "native-windows-x64",
        "version": "1.7-win64",
        "mcu": "atmega328p",
        "register": r["register"],
        "value": value,
        "expected": r["expected"],
        "pc_bytes": pc,
        "cycles": cycles,
        "scope": "bounded AVR instruction execution; no live GPIO or circuit cosimulation",
    }


def evaluate(request):
    r = validate(request)
    native = _find_native_simavr()
    if native is not None:
        return _evaluate_native(r, *native)
    distro = os.environ.get("LAB_WSL_DISTRO", "Ubuntu")
    if not re.fullmatch(r"[A-Za-z0-9_. -]{1,80}", distro):
        raise ValueError("invalid distro")
    p = subprocess.run(
        ["wsl.exe", "--distribution", distro, "--exec", "python3", "-c", WORKER],
        input=json.dumps(r), capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=90,
    )
    rows = [s.split("=", 1)[1] for s in p.stdout.splitlines() if s.startswith("TEC_WSL_RESULT=")]
    if p.returncode or len(rows) != 1:
        raise RuntimeError("simavr worker: " + p.stderr[-3000:] + p.stdout[-1000:])
    return json.loads(rows[0])
