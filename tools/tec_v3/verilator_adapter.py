"""Bounded Verilator reference simulation via native Windows OSS CAD Suite (with Ubuntu WSL fallback).

No arbitrary HDL from MCP: generate a controlled unsigned-adder test bench.
No resident service, no shell, one build job, temporary filesystem.
"""
import json
import os
import pathlib
import re
import subprocess
import tempfile
from native_mingw import DEFAULT_UCRT_ROOT, linker_flags

NATIVE_OSS_CAD_ROOTS = (
    pathlib.Path(r"D:\DevTools\oss-cad-suite"),
)

WORKER = r'''
import json, pathlib, re, subprocess, tempfile
r=json.load(__import__("sys").stdin)
n,a,b=r["width"],r["a"],r["b"]
sv=f"""module tb;
logic [{n-1}:0] a,b;
wire [{n}:0] sum = {{1'b0,a}} + {{1'b0,b}};
initial begin
  a={n}'d{a}; b={n}'d{b};
  #1;
  $display("LAB_RESULT=%0d",sum);
  $finish;
end
endmodule
"""
with tempfile.TemporaryDirectory(prefix="lab-verilator-") as d:
    p=pathlib.Path(d)
    (p/"tb.sv").write_text(sv,encoding="utf-8")
    build=subprocess.run(["verilator","--binary","--timing","-j","1","--top-module","tb","--Mdir","obj_dir","tb.sv"],cwd=p,capture_output=True,text=True,timeout=100)
    if build.returncode:
        raise RuntimeError("Verilator build failed: "+build.stderr[-3500:]+build.stdout[-1500:])
    run=subprocess.run([str(p/"obj_dir"/"Vtb")],cwd=p,capture_output=True,text=True,timeout=10)
    matches=re.findall(r"(?m)^LAB_RESULT=(\d+)\s*$",run.stdout)
    if run.returncode or len(matches)!=1:
        raise RuntimeError("Verilator run failed: "+run.stderr[-2000:]+run.stdout[-2000:])
    result=int(matches[0])
version=subprocess.check_output(["verilator","--version"],text=True).strip()
print("LAB_WSL_RESULT="+json.dumps({"ok":result==a+b,"backend":"Verilator","runtime":"wsl2","version":version,
    "width":n,"a":a,"b":b,"sum":result,"expected_sum":a+b,
    "low_bits":result&((1<<n)-1),"carry":result>>n,
    "scope":"generated unsigned adder RTL; not full HDL import or live bench"}))
'''


def find_native_verilator() -> tuple[pathlib.Path, pathlib.Path] | None:
    env_root = os.environ.get("LAB_OSS_CAD_SUITE")
    roots = ([pathlib.Path(env_root)] if env_root else []) + list(NATIVE_OSS_CAD_ROOTS)
    for root in roots:
        vbin = root / "bin" / "verilator_bin.exe"
        vinc = root / "share" / "verilator" / "include"
        if vbin.is_file() and vinc.is_dir():
            return vbin, root
    return None


_FORBIDDEN_HDL = re.compile(
    r"(`include|\$system|\$fopen|\$fwrite|\$readmem|import\s+\"DPI|export\s+\"DPI)",
    re.IGNORECASE,
)


def validate(request):
    if not isinstance(request, dict):
        raise ValueError("expected dict request")
    kind = request.get("kind")
    if kind == "verilog_sim":
        code = request.get("verilog_code")
        top = request.get("top_module")
        ports = request.get("output_ports")
        vectors = request.get("vectors")
        if not isinstance(code, str) or not 10 <= len(code) <= 32768 or _FORBIDDEN_HDL.search(code):
            raise ValueError("verilog_code invalid, too large, or contains disallowed directives")
        if not isinstance(top, str) or not re.fullmatch(r"[A-Za-z_][A-Za-z0-9_]{0,47}", top):
            raise ValueError("invalid top_module identifier")
        if not isinstance(ports, list) or not 1 <= len(ports) <= 16 or any(
                not isinstance(p, str) or not re.fullmatch(r"[A-Za-z_][A-Za-z0-9_]{0,31}", p) for p in ports):
            raise ValueError("output_ports must be 1..16 identifiers")
        if not isinstance(vectors, list) or not 1 <= len(vectors) <= 256:
            raise ValueError("vectors must be 1..256 input dictionaries")
        clean_vecs = []
        for vec in vectors:
            if not isinstance(vec, dict) or len(vec) > 16:
                raise ValueError("each vector must be a dict of <=16 input assignments")
            cv = {}
            for k, v in vec.items():
                if not isinstance(k, str) or not re.fullmatch(r"[A-Za-z_][A-Za-z0-9_]{0,31}", k):
                    raise ValueError(f"invalid input port {k}")
                if type(v) is not int or not 0 <= v <= 0xFFFFFFFF:
                    raise ValueError(f"invalid integer value for {k}")
                cv[k] = v
            clean_vecs.append(cv)
        return {
            "kind": "verilog_sim",
            "verilog_code": code,
            "top_module": top,
            "output_ports": ports,
            "vectors": clean_vecs,
            "trace_vcd": bool(request.get("trace_vcd", True)),
        }
    if kind != "unsigned_adder":
        raise ValueError("expected unsigned_adder or verilog_sim")
    n = request.get("width")
    if type(n) is not int or not 1 <= n <= 32:
        raise ValueError("width must be 1..32")
    for key in ("a", "b"):
        v = request.get(key)
        if type(v) is not int or not 0 <= v < (1 << n):
            raise ValueError(f"invalid {key} for width")
    return {"kind": "unsigned_adder", "width": n, "a": request["a"], "b": request["b"]}


def _evaluate_native(r, vbin: pathlib.Path, oss_root: pathlib.Path):
    n, a, b = r["width"], r["a"], r["b"]
    gxx = pathlib.Path(os.environ.get("LAB_MSYS_GXX", str(DEFAULT_UCRT_ROOT / "bin" / "g++.exe")))
    if not gxx.is_file():
        raise RuntimeError("Native Verilator requires MSYS2 UCRT64 g++.exe")

    sv = (
        f"module adder(\n"
        f"  input  logic [{n-1}:0] a,\n"
        f"  input  logic [{n-1}:0] b,\n"
        f"  output logic [{n}:0]   sum\n"
        f");\n"
        f"  assign sum = {{1'b0, a}} + {{1'b0, b}};\n"
        f"endmodule\n"
    )
    cpp_main = (
        '#include "Vadder.h"\n'
        '#include "verilated.h"\n'
        '#include <cstdio>\n'
        'double sc_time_stamp() { return 0.0; }\n'
        'int main(int argc, char** argv) {\n'
        '    Verilated::commandArgs(argc, argv);\n'
        '    Vadder top;\n'
        f'    top.a = {a}u;\n'
        f'    top.b = {b}u;\n'
        '    top.eval();\n'
        '    std::printf("LAB_RESULT=%llu\\n", static_cast<unsigned long long>(top.sum));\n'
        '    return 0;\n'
        '}\n'
    )
    env_ver = os.environ.copy()
    env_ver["VERILATOR_ROOT"] = str(oss_root / "share" / "verilator")
    env_ver["PATH"] = os.pathsep.join([str(oss_root / "bin"), str(oss_root / "lib"), env_ver.get("PATH", "")])
    env_gxx = os.environ.copy()
    env_gxx["PATH"] = str(gxx.parent) + os.pathsep + env_gxx.get("PATH", "")
    gxx_flags = linker_flags(gxx, env_gxx)
    vinc = oss_root / "share" / "verilator" / "include"
    with tempfile.TemporaryDirectory(prefix="lab-verilator-") as d:
        p = pathlib.Path(d)
        (p / "adder.sv").write_text(sv, encoding="utf-8")
        (p / "sim_main.cpp").write_text(cpp_main, encoding="utf-8")
        gen = subprocess.run(
            [str(vbin), "--cc", "--top-module", "adder", "--Mdir", "obj_dir", "adder.sv"],
            cwd=str(p), env=env_ver, capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=60,
        )
        if gen.returncode:
            raise RuntimeError("Verilator codegen failed: " + gen.stderr[-3000:] + gen.stdout[-1500:])
        obj_dir = p / "obj_dir"
        gen_cpp = sorted(str(x) for x in obj_dir.glob("Vadder*.cpp"))
        compile_cmd = [
            str(gxx), *gxx_flags, "-std=c++17", "-O2",
            f"-I{obj_dir}", f"-I{vinc}", f"-I{vinc / 'vltstd'}",
            "sim_main.cpp",
            str(vinc / "verilated.cpp"),
            str(vinc / "verilated_threads.cpp"),
            *gen_cpp,
            "-lpsapi", "-lbcrypt", "-lpthread",
            "-o", str(obj_dir / "Vadder.exe"),
        ]
        bld = subprocess.run(compile_cmd, cwd=str(p), env=env_gxx, capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=90)
        if bld.returncode:
            raise RuntimeError("Verilator native C++ compile failed: " + bld.stderr[:3000] + "\n...\n" + bld.stderr[-1000:])
        run = subprocess.run([str(obj_dir / "Vadder.exe")], cwd=str(p), env=env_gxx, capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=15)
        matches = re.findall(r"(?m)^LAB_RESULT=(\d+)\s*$", run.stdout)
        if run.returncode or len(matches) != 1:
            raise RuntimeError("Verilator native run failed: " + run.stderr[-2000:] + run.stdout[-2000:])
        result = int(matches[0])
        version = subprocess.check_output([str(vbin), "--version"], env=env_ver, text=True, encoding="utf-8", errors="replace", timeout=15).strip()
    return {
        "ok": result == a + b,
        "backend": "Verilator",
        "runtime": "native-windows-x64",
        "version": version,
        "width": n,
        "a": a,
        "b": b,
        "sum": result,
        "expected_sum": a + b,
        "low_bits": result & ((1 << n) - 1),
        "carry": result >> n,
        "scope": "generated unsigned adder RTL; not full HDL import or live bench",
    }


def _evaluate_native_verilog_sim(r, vbin: pathlib.Path, oss_root: pathlib.Path):
    gxx = pathlib.Path(os.environ.get("LAB_MSYS_GXX", str(DEFAULT_UCRT_ROOT / "bin" / "g++.exe")))
    if not gxx.is_file():
        raise RuntimeError("Native Verilator requires MSYS2 UCRT64 g++.exe")
    top = r["top_module"]
    out_ports = r["output_ports"]
    trace_vcd = r["trace_vcd"]
    lines = [
        f'#include "V{top}.h"',
        '#include "verilated.h"',
        '#include "verilated_vcd_c.h"' if trace_vcd else '',
        '#include <cstdio>',
        'double sc_time_stamp() { return 0.0; }',
        'int main(int argc, char** argv) {',
        '    Verilated::commandArgs(argc, argv);',
        f'    V{top} top;',
    ]
    if trace_vcd:
        lines += [
            '    Verilated::traceEverOn(true);',
            '    VerilatedVcdC tfp;',
            '    top.trace(&tfp, 8);',
            '    tfp.open("wave.vcd");',
        ]
    for idx, vec in enumerate(r["vectors"]):
        for k, v in vec.items():
            lines.append(f'    top.{k} = {v}u;')
        lines.append('    top.eval();')
        if trace_vcd:
            lines.append(f'    tfp.dump({idx * 10});')
        fmt = ",".join(f'{p}=%llu' for p in out_ports)
        args = ", ".join(f'static_cast<unsigned long long>(top.{p})' for p in out_ports)
        lines.append(f'    std::printf("LAB_CYCLE={idx}:{fmt}\\n", {args});')
    if trace_vcd:
        lines.append('    tfp.close();')
    lines += ['    return 0;', '}']
    cpp_main = "\n".join(lines) + "\n"

    env_ver = os.environ.copy()
    env_ver["VERILATOR_ROOT"] = str(oss_root / "share" / "verilator")
    env_ver["PATH"] = os.pathsep.join([str(oss_root / "bin"), str(oss_root / "lib"), env_ver.get("PATH", "")])
    env_gxx = os.environ.copy()
    env_gxx["PATH"] = str(gxx.parent) + os.pathsep + env_gxx.get("PATH", "")
    gxx_flags = linker_flags(gxx, env_gxx)
    vinc = oss_root / "share" / "verilator" / "include"

    with tempfile.TemporaryDirectory(prefix="lab-verilator-sim-") as d:
        p = pathlib.Path(d)
        (p / f"{top}.sv").write_text(r["verilog_code"], encoding="utf-8")
        (p / "sim_main.cpp").write_text(cpp_main, encoding="utf-8")
        vargs = [str(vbin), "--cc"] + (["--trace"] if trace_vcd else []) + ["--top-module", top, "--Mdir", "obj_dir", f"{top}.sv"]
        gen = subprocess.run(vargs, cwd=str(p), env=env_ver, capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=60)
        if gen.returncode:
            raise RuntimeError("Verilator verilog_sim codegen failed: " + gen.stderr[-2500:])
        obj_dir = p / "obj_dir"
        gen_cpp = sorted(str(x) for x in obj_dir.glob(f"V{top}*.cpp"))
        extra_v = [str(vinc / "verilated_vcd_c.cpp")] if trace_vcd else []
        if trace_vcd and (vinc / "verilated_rtmd.cpp").is_file():
            extra_v.append(str(vinc / "verilated_rtmd.cpp"))
        compile_cmd = [
            str(gxx), *gxx_flags, "-std=c++17", "-O2",
            f"-I{obj_dir}", f"-I{vinc}", f"-I{vinc / 'vltstd'}",
            "sim_main.cpp",
            str(vinc / "verilated.cpp"),
            str(vinc / "verilated_threads.cpp"),
            *extra_v, *gen_cpp,
            "-lpsapi", "-lbcrypt", "-lpthread",
            "-o", str(obj_dir / f"V{top}.exe"),
        ]
        bld = subprocess.run(compile_cmd, cwd=str(p), env=env_gxx, capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=90)
        if bld.returncode:
            raise RuntimeError("Verilator verilog_sim compile failed: " + bld.stderr[-2500:])
        run = subprocess.run([str(obj_dir / f"V{top}.exe")], cwd=str(p), env=env_gxx, capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=15)
        if run.returncode != 0:
            raise RuntimeError("Verilator verilog_sim run failed: " + run.stderr[-1500:])
        results = []
        for ln in run.stdout.splitlines():
            if ln.startswith("LAB_CYCLE="):
                _, body = ln.split("=", 1)
                cyc_str, kv_str = body.split(":", 1)
                row = {"cycle": int(cyc_str)}
                for pair in kv_str.split(","):
                    k, v = pair.split("=", 1)
                    row[k] = int(v)
                results.append(row)
        vcd_txt = (p / "wave.vcd").read_text(encoding="utf-8", errors="replace") if (trace_vcd and (p / "wave.vcd").is_file()) else ""
        version = subprocess.check_output([str(vbin), "--version"], env=env_ver, text=True, encoding="utf-8", errors="replace", timeout=15).strip()
    return {
        "ok": len(results) == len(r["vectors"]),
        "backend": "Verilator",
        "runtime": "native-windows-x64",
        "version": version,
        "kind": "verilog_sim",
        "top_module": top,
        "cycles": results,
        "vcd_bytes": len(vcd_txt),
        "vcd_text": vcd_txt[:32768],
        "scope": "bounded native Windows Verilator RTL simulation with VCD capture",
    }


def evaluate(request):
    r = validate(request)
    if os.environ.get("LAB_USE_WSL") != "1":
        native = find_native_verilator()
        if native is not None:
            if r.get("kind") == "verilog_sim":
                return _evaluate_native_verilog_sim(r, native[0], native[1])
            return _evaluate_native(r, native[0], native[1])
    if r.get("kind") == "verilog_sim":
        raise RuntimeError("verilog_sim requires native Windows OSS CAD Suite Verilator")
    distro = os.environ.get("LAB_WSL_DISTRO", "Ubuntu")
    if not re.fullmatch(r"[A-Za-z0-9_. -]{1,80}", distro):
        raise ValueError("invalid WSL distro name")
    run = subprocess.run(
        ["wsl.exe", "--distribution", distro, "--exec", "python3", "-c", WORKER],
        input=json.dumps(r), capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=150,
    )
    marker = "LAB_WSL_RESULT="
    rows = [s[len(marker):] for s in run.stdout.splitlines() if s.startswith(marker)]
    if run.returncode or len(rows) != 1:
        raise RuntimeError("WSL Verilator failed: " + run.stderr[-3500:] + run.stdout[-1500:])
    return json.loads(rows[0])
