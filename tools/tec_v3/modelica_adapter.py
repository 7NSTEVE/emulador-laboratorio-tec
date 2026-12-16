"""Independent OpenModelica first-order ODE reference via native Windows omc.exe (with WSL fallback)."""
import csv
import json
import math
import os
import pathlib
import re
import subprocess
import tempfile

NATIVE_OMC_CANDIDATES = (
    pathlib.Path(r"D:\DevTools\OpenModelica\current\bin\omc.exe"),
    pathlib.Path(r"D:\DevTools\OpenModelica\bin\omc.exe"),
)

WORKER = r'''
import csv, json, math, pathlib, subprocess, tempfile
r=json.load(__import__("sys").stdin)
omc=pathlib.Path.home()/".local/share/tec-openmodelica/bin/omc"
with tempfile.TemporaryDirectory(prefix="lab-omc-") as d:
 p=pathlib.Path(d)
 tau,x0,t=r["tau_s"],r["initial"],r["stop_s"]
 model=f"""model LabDecay
 parameter Real tau={tau:.17g};
 Real x(start={x0:.17g},fixed=true);
equation
 der(x)=-x/tau;
end LabDecay;
"""
 (p/"LabDecay.mo").write_text(model)
 (p/"run.mos").write_text(f'setCompiler("gcc");\nsetCXXCompiler("g++");\nsetCommandLineOptions("-n=1");\nloadFile("LabDecay.mo");\nsimulate(LabDecay, startTime=0, stopTime={t:.17g}, numberOfIntervals=100, tolerance=1e-10, outputFormat="csv");\ngetErrorString();\n')
 a=subprocess.run([str(omc),"run.mos"],cwd=p,capture_output=True,text=True,timeout=120)
 result=p/"LabDecay_res.csv"
 if a.returncode or not result.is_file():raise RuntimeError(a.stderr[-3000:]+a.stdout[-3000:])
 with result.open() as f:rows=list(csv.DictReader(f))
 if not rows:raise RuntimeError("empty CSV")
 last=rows[-1];value=float(last["x"]);time=float(last["time"])
 expected=x0*math.exp(-t/tau);err=abs(value-expected)
 ok=math.isfinite(value) and abs(time-t)<=max(1e-12,abs(t)*1e-9) and err<=max(1e-8,abs(x0)*1e-6)
 version=subprocess.check_output([str(omc),"--version"],text=True).strip()
 print("LAB_WSL_RESULT="+json.dumps({"ok":ok,"backend":"OpenModelica","runtime":"wsl2","version":version,"tau_s":tau,"initial":x0,"stop_s":t,"time_s":time,"value":value,"analytic":expected,"absolute_error":err,"scope":"first-order decay ODE, independent reference; not arbitrary Modelica or live cosimulation"}))
'''


def find_native_omc() -> pathlib.Path | None:
    env_p = os.environ.get("LAB_OPENMODELICA_OMC")
    if env_p and pathlib.Path(env_p).is_file():
        return pathlib.Path(env_p)
    for cand in NATIVE_OMC_CANDIDATES:
        if cand.is_file():
            return cand
    return None


_FORBIDDEN_MO = re.compile(
    r"\b(external|system|Include|Library|Modelica\.Utilities\.System|Modelica\.Utilities\.Files)\b",
    re.IGNORECASE,
)


def validate(r):
    if not isinstance(r, dict):
        raise ValueError("expected dict request")
    kind = r.get("kind")
    if kind == "modelica_ode":
        code = r.get("model_code")
        name = r.get("model_name")
        stop_s = r.get("stop_s")
        intervals = r.get("intervals", 100)
        if not isinstance(code, str) or not 16 <= len(code) <= 32768 or _FORBIDDEN_MO.search(code):
            raise ValueError("model_code invalid, too large, or contains disallowed external/system calls")
        if not isinstance(name, str) or not re.fullmatch(r"[A-Za-z_][A-Za-z0-9_]{0,47}", name):
            raise ValueError("invalid model_name identifier")
        if type(stop_s) not in (int, float) or not math.isfinite(stop_s) or not 1e-6 <= stop_s <= 1e4:
            raise ValueError("invalid stop_s")
        if type(intervals) is not int or not 10 <= intervals <= 2000:
            raise ValueError("intervals must be 10..2000")
        return {"kind": "modelica_ode", "model_code": code, "model_name": name, "stop_s": float(stop_s), "intervals": intervals}
    if kind != "first_order_decay":
        raise ValueError("expected first_order_decay or modelica_ode")
    vals = []
    for k, lo, hi in (("tau_s", 1e-6, 1e3), ("initial", -1e6, 1e6), ("stop_s", 1e-6, 1e4)):
        v = r.get(k)
        if type(v) not in (int, float) or not math.isfinite(v) or not lo <= v <= hi:
            raise ValueError("invalid " + k)
        vals.append(float(v))
    if vals[2] / vals[0] > 1000:
        raise ValueError("stop/tau exceeds bounded model range")
    return {"kind": "first_order_decay", **dict(zip(("tau_s", "initial", "stop_s"), vals))}


def _evaluate_native(r, omc: pathlib.Path):
    with tempfile.TemporaryDirectory(prefix="lab-omc-") as d:
        p = pathlib.Path(d)
        tau, x0, t = r["tau_s"], r["initial"], r["stop_s"]
        model = (
            f"model LabDecay\n"
            f"  parameter Real tau={tau:.17g};\n"
            f"  Real x(start={x0:.17g},fixed=true);\n"
            f"equation\n"
            f"  der(x)=-x/tau;\n"
            f"end LabDecay;\n"
        )
        (p / "LabDecay.mo").write_text(model, encoding="utf-8")
        mos = (
            'setCommandLineOptions("-n=1");\n'
            'loadFile("LabDecay.mo");\n'
            f'simulate(LabDecay, startTime=0, stopTime={t:.17g}, numberOfIntervals=100, tolerance=1e-10, outputFormat="csv");\n'
            'getErrorString();\n'
        )
        (p / "run.mos").write_text(mos, encoding="utf-8")
        env = os.environ.copy()
        om_root = omc.parent.parent
        env["OPENMODELICAHOME"] = str(om_root)
        vcvars = pathlib.Path(r"D:\DevTools\VSBuildTools\VC\Auxiliary\Build\vcvars64.bat")
        if vcvars.is_file():
            bat = p / "run_omc.bat"
            bat.write_text(f'@echo off\r\ncall "{vcvars}" >nul\r\n"{omc}" run.mos\r\n', encoding="utf-8")
            a = subprocess.run(["cmd.exe", "/c", str(bat)], cwd=str(p), env=env, capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=120)
        else:
            a = subprocess.run([str(omc), "run.mos"], cwd=str(p), env=env, capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=120)
        result = p / "LabDecay_res.csv"
        if a.returncode or not result.is_file():
            raise RuntimeError("native OpenModelica failed: " + a.stderr[-3000:] + a.stdout[-3000:])
        with result.open(encoding="utf-8") as f:
            rows = list(csv.DictReader(f))
        if not rows:
            raise RuntimeError("empty CSV")
        last = rows[-1]
        value = float(last["x"])
        time_s = float(last["time"])
        expected = x0 * math.exp(-t / tau)
        err = abs(value - expected)
        ok = math.isfinite(value) and abs(time_s - t) <= max(1e-12, abs(t) * 1e-9) and err <= max(1e-8, abs(x0) * 1e-6)
        version = subprocess.check_output([str(omc), "--version"], env=env, text=True, encoding="utf-8", errors="replace", timeout=15).strip()
    return {
        "ok": ok,
        "backend": "OpenModelica",
        "runtime": "native-windows-x64",
        "version": version,
        "tau_s": tau,
        "initial": x0,
        "stop_s": t,
        "time_s": time_s,
        "value": value,
        "analytic": expected,
        "absolute_error": err,
        "scope": "first-order decay ODE, independent reference; not arbitrary Modelica or live cosimulation",
    }


def _evaluate_native_ode(r, omc: pathlib.Path):
    name = r["model_name"]
    stop_s = r["stop_s"]
    intervals = r["intervals"]
    with tempfile.TemporaryDirectory(prefix="lab-omc-ode-") as d:
        p = pathlib.Path(d)
        (p / f"{name}.mo").write_text(r["model_code"], encoding="utf-8")
        mos = (
            'setCommandLineOptions("-n=1");\n'
            f'loadFile("{name}.mo");\n'
            f'simulate({name}, startTime=0, stopTime={stop_s:.17g}, numberOfIntervals={intervals}, tolerance=1e-9, outputFormat="csv");\n'
            'getErrorString();\n'
        )
        (p / "run.mos").write_text(mos, encoding="utf-8")
        env = os.environ.copy()
        env["OPENMODELICAHOME"] = str(omc.parent.parent)
        vcvars = pathlib.Path(r"D:\DevTools\VSBuildTools\VC\Auxiliary\Build\vcvars64.bat")
        if vcvars.is_file():
            bat = p / "run_omc.bat"
            bat.write_text(f'@echo off\r\ncall "{vcvars}" >nul\r\n"{omc}" run.mos\r\n', encoding="utf-8")
            a = subprocess.run(["cmd.exe", "/c", str(bat)], cwd=str(p), env=env, capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=120)
        else:
            a = subprocess.run([str(omc), "run.mos"], cwd=str(p), env=env, capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=120)
        result = p / f"{name}_res.csv"
        if a.returncode or not result.is_file():
            raise RuntimeError("native OpenModelica ODE failed: " + a.stderr[-2500:] + a.stdout[-2500:])
        with result.open(encoding="utf-8") as f:
            reader = csv.DictReader(f)
            cols = list(reader.fieldnames or [])
            rows = [{k: float(v) for k, v in row.items()} for row in reader]
        version = subprocess.check_output([str(omc), "--version"], env=env, text=True, encoding="utf-8", errors="replace", timeout=15).strip()
    return {
        "ok": len(rows) > 0,
        "backend": "OpenModelica",
        "runtime": "native-windows-x64",
        "version": version,
        "kind": "modelica_ode",
        "model_name": name,
        "columns": cols,
        "row_count": len(rows),
        "first_row": rows[0] if rows else {},
        "last_row": rows[-1] if rows else {},
        "rows": rows[:256],
        "scope": "validated bounded native OpenModelica ODE model returning CSV time series",
    }


def evaluate(r):
    r = validate(r)
    if os.environ.get("LAB_USE_WSL") != "1":
        omc = find_native_omc()
        if omc is not None:
            if r.get("kind") == "modelica_ode":
                return _evaluate_native_ode(r, omc)
            return _evaluate_native(r, omc)
    if r.get("kind") == "modelica_ode":
        raise RuntimeError("modelica_ode requires native Windows OpenModelica")
    distro = os.environ.get("LAB_WSL_DISTRO", "Ubuntu")
    if not re.fullmatch(r"[A-Za-z0-9_. -]{1,80}", distro):
        raise ValueError("invalid distro")
    p = subprocess.run(
        ["wsl.exe", "--distribution", distro, "--exec", "python3", "-c", WORKER],
        input=json.dumps(r), capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=150,
    )
    rows = [s.split("=", 1)[1] for s in p.stdout.splitlines() if s.startswith("LAB_WSL_RESULT=")]
    if p.returncode or len(rows) != 1:
        raise RuntimeError("OpenModelica worker: " + p.stderr[-4500:] + p.stdout[-2000:])
    return json.loads(rows[0])
