"""One pinned C17 + C++17 fixture: graph, compiler dependencies, linkage and output.

    python -B tools/tec_v3/check_c_link.py          # compile and inspect objects only
    python -B tools/tec_v3/check_c_link.py --run    # also link and run the local fixture

No source, command, flag or build-file arguments. The data folder is not an input.
"""
from __future__ import annotations

import argparse
from fractions import Fraction
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile

from digital_projects import analyze


ROOT = Path(__file__).resolve().parents[2]
FIXTURE = ROOT / "tests/tec_v3/fixtures/adc_link"
# Validate even the header, before invoking the compiler. Normalize checkout newlines.
PINS = {
    "adc_scale.h": "272c510160898098213efc7410d8516b4fbc27809c7d321bc9ce2c7803b6091d",
    "adc_scale.c": "fe528d427760b4cae2719b89e98e2b89177d42f57a4ca36bca04d8a56e6582da",
    "probe.cpp": "9d10598598e17965b10a464380c76247ec28fef0611afd698e18c73ed83587f9",
}
REFS = (1_000_000, 2_500_000, 3_300_000, 5_000_000)
UNITS = (("adc_scale.c", "gcc", "c17", "T"), ("probe.cpp", "g++", "c++17", "U"))


def toolchain():
    suffix = ".exe" if os.name == "nt" else ""
    gcc = shutil.which("gcc")
    dirs = [Path("D:/DevTools/msys64/ucrt64/bin")] if suffix else []
    if gcc:
        dirs.append(Path(gcc).resolve().parent)
    for folder in dirs:
        tools = {name: folder / (name + suffix) for name in ("gcc", "g++", "nm", "objdump")}
        if all(p.is_file() and not p.resolve().is_relative_to(ROOT) for p in tools.values()):
            return tools
    return None


def fixture_graph():
    if FIXTURE.resolve() != FIXTURE or {p.name for p in FIXTURE.iterdir()} != set(PINS):
        raise ValueError("expected only the three fixture files")
    graph = analyze(FIXTURE)
    for name, digest in PINS.items():
        source = (FIXTURE / name).read_bytes().replace(b"\r\n", b"\n")
        if hashlib.sha256(source).hexdigest() != digest:
            raise ValueError(f"unrecognized fixture content: {name}")
    local = {e["source"]: e["target"] for e in graph["links"] if e["status"] == "resolved"}
    if (graph["summary"]["diagnostics"] or graph["cycles"]
            or graph["summary"]["statuses"] != {"resolved": 2, "external": 2}
            or local != {unit[0]: "adc_scale.h" for unit in UNITS}):
        raise ValueError("unexpected lexical dependencies")
    return graph


def check_dependencies(text, work, source, header):
    # GCC -MMD, relative paths with no spaces, one object rule per unit.
    target, _, paths = text.replace("\\\n", " ").partition(":")
    files = [(work / name).resolve() for name in paths.split()]
    if target != source + ".o" or files != [FIXTURE / source, FIXTURE / header]:
        raise ValueError(f"compiler dependency mismatch for {source}")


def check_symbols(text, expected):
    matches = [t[-2] for row in text.splitlines()
               if len(t := row.split()) >= 2 and t[-1] == "adc_microvolts"]
    if matches != [expected]:
        raise ValueError(f"expected one {expected} symbol for adc_microvolts")


def verify_values(output):
    """Reconstruct the full ordered grid independently; no floating-point oracle."""
    lines = output.splitlines()
    if len(lines) != 4096 * len(REFS):
        raise ValueError("incomplete or extra rows")
    worst = Fraction(0)
    midpoints = []
    for idx, line in enumerate(lines):
        ref_idx, code = divmod(idx, 4096)
        ref = REFS[ref_idx]
        exact = Fraction(code * ref, 4095)
        # Odd denominator implies there are no exact half ties.
        observed_ref, observed_code, observed = map(int, line.split())
        if (observed_ref, observed_code, observed) != (ref, code, round(exact)):
            raise ValueError(f"numeric mismatch at reference {ref}, code {code}")
        worst = max(worst, abs(exact - observed))
        if code == 2048:
            midpoints.append(observed)
    return {"checkedRows": len(lines), "referencesUv": list(REFS), "code2048Uv": midpoints,
            "maxRoundingErrorUv": str(worst), "negativeChecks": ["code>4095", "zero reference", "null output"],
            "outputSha256": hashlib.sha256(b"\n".join(lines)).hexdigest()}


def check(*, execute=False):
    graph = fixture_graph()
    tools = toolchain()
    if not tools:
        raise FileNotFoundError("GCC, G++, nm and objdump required")
    build = ROOT / "build"
    build.mkdir(exist_ok=True)
    if build.resolve() != build:
        raise ValueError("expected a local build directory")
    with tempfile.TemporaryDirectory(dir=build) as tmp:
        work = Path(tmp)
        env = {"PATH": str(tools["gcc"].parent), "TEMP": tmp, "TMP": tmp, "TMPDIR": tmp,
               "LC_ALL": "C", "SOURCE_DATE_EPOCH": "946684800"}
        if os.name == "nt":
            env["SYSTEMROOT"] = os.environ["SYSTEMROOT"]
            env["PATH"] += os.pathsep + str(Path(env["SYSTEMROOT"]) / "System32")

        def run(*args):
            return subprocess.run(args, cwd=work, env=env, stdin=subprocess.DEVNULL,
                                  stdout=subprocess.PIPE, check=True, timeout=30).stdout

        report = {"scope": "fixed synthetic 12-bit endpoint scaling, not a physical ADC",
                  "links": graph["links"], "sourceSha256Lf": PINS, "objects": [],
                  "target": run(tools["gcc"], "-dumpmachine").decode().strip(),
                  "symbol": "adc_microvolts", "executed": False}
        for unit, command, std, kind in UNITS:
            compiler, obj = tools[command], unit + ".o"
            run(compiler, "-std=" + std, "-O2", "-Wall", "-Wextra", "-Werror",
                "-MMD", "-MF", unit + ".d", "-c", os.path.relpath(FIXTURE / unit, work), "-o", obj)
            header = next(e["target"] for e in graph["links"] if e["source"] == unit and "target" in e)
            check_dependencies((work / (unit + ".d")).read_text(), work, unit, header)
            check_symbols(run(tools["nm"], "-g", obj).decode(), kind)
            desc = run(tools["objdump"], "-f", obj).decode()
            fmt = next(line.split()[-1] for line in desc.splitlines() if "file format" in line)
            report["objects"].append({"unit": unit, "standard": std, "format": fmt, "symbolType": kind,
                                      "compiler": run(compiler, "--version").decode().splitlines()[0],
                                      "confirmedHeader": header, "sha256": hashlib.sha256((work / obj).read_bytes()).hexdigest()})
        if execute:
            exe = work / ("probe.exe" if os.name == "nt" else "probe")
            run(tools["g++"], "adc_scale.c.o", "probe.cpp.o", "-o", exe.name)
            report["numeric"] = verify_values(run(exe))
            report["executed"] = True
        return report


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--run", action="store_true", help="Also link and run this specific fixture")
    print(json.dumps(check(execute=parser.parse_args().run), sort_keys=True, indent=2))
