"""Small native SPICE R/C/V linear AC importer, solver and writer."""
import argparse
import cmath
from copy import deepcopy
import hashlib
import json
import math
from pathlib import Path
import re
import subprocess
import tempfile

from spice_subset import numeric

MAX_BYTES = 96 * 1024
MAX_NODES = 48
MAX_POINTS = 600
PART = re.compile(r"[rcv][a-z0-9_]{0,31}", re.I)
NODE = re.compile(r"[a-z0-9_]{1,32}", re.I)


def parse(payload):
    if len(payload) > MAX_BYTES:
        raise ValueError("netlist too large")
    lines = payload.decode("utf-8-sig").splitlines()
    if not lines or not lines[0].strip():
        raise ValueError("missing SPICE title")
    parts, names, nets = [], set(), set()
    sweep, ended = None, False
    for lineno, line in enumerate(lines[1:], 2):
        line = line.strip()
        if not line or line.startswith("*"):
            continue
        try:
            if ended:
                raise ValueError("literal after .end")
            raw = line.casefold().split()
            name = raw[0]
            if name == ".end" and len(raw) == 1:
                ended = True
                continue
            if name == ".ac" and len(raw) == 5 and raw[1] in {"dec", "lin"} and sweep is None:
                n = int(raw[2])
                if not 1 <= n <= MAX_POINTS:
                    raise ValueError("invalid AC count")
                lo, hi = (numeric(x) for x in raw[3:])
                if not 1e-9 <= lo <= hi <= 1e12:
                    raise ValueError("invalid AC range")
                sweep = {"scale": raw[1], "count": n, "start_Hz": lo, "stop_Hz": hi}
                frequencies(sweep)
                continue
            if not PART.fullmatch(name) or name in names or len(raw) < 4:
                raise ValueError("unsupported statement or duplicate part")
            a, b = raw[1:3]
            if not all(NODE.fullmatch(v) for v in (a,b)) or a == b:
                raise ValueError("invalid node pair")
            kind = name[0]
            if kind == "v":
                if len(raw) not in {5, 6} or raw[3] != "ac":
                    raise ValueError("voltage source requires a literal AC amplitude and optional phase")
                value = numeric(raw[4])
                phase = numeric(raw[5]) if len(raw) == 6 else 0.
                if value < 0:
                    raise ValueError("invalid AC magnitude")
            else:
                if len(raw) != 4:
                    raise ValueError("R/C requires a single literal value")
                value, phase = numeric(raw[3]), None
                if value < 1e-18:
                    raise ValueError("R/C value must be positive and above the minimum")
            if abs(value) > 1e15:
                raise ValueError("value outside numeric budget")
            parts.append({"id": name, "kind": kind, "a": a, "b": b,
                          "value": value, "phase_deg": phase, "source_line": lineno})
            names.add(name)
            nets.update((a, b))
            if len(nets) > MAX_NODES or len(parts) > 128:
                raise ValueError("circuit exceeds size budget")
        except ValueError as exc:
            raise ValueError(f"line {lineno}: {exc}") from exc
    if not sweep or "0" not in nets or not any(p["kind"] == "v" for p in parts):
        raise ValueError("expected .ac, reference node 0, and an independent AC source")
    return {"schema": "tec.ac-circuit/1", "source_sha256": hashlib.sha256(payload).hexdigest(),
            "analysis": sweep, "parts": parts, "nets": sorted(nets)}


def frequencies(sweep):
    lo, hi, n = sweep["start_Hz"], sweep["stop_Hz"], sweep["count"]
    if sweep["scale"] == "lin":
        if n == 1:
            return [lo]
        return [lo+(hi-lo)*i/(n-1) for i in range(n)]
    count = math.floor(math.log10(hi/lo)*n+1e-10)+1
    if count > MAX_POINTS:
        raise ValueError("AC sweep exceeds point cap")
    return [lo*10**(i/n) for i in range(count)]


def _linear_solve(matrix):
    n = len(matrix)
    original = [r.copy() for r in matrix]
    for row in matrix:
        scale = max(abs(x) for x in row[:-1])
        if scale:
            for j in range(n+1):
                row[j] /= scale
    for i in range(n):
        pivot = max(range(i, n), key=lambda j: abs(matrix[j][i]))
        if abs(matrix[pivot][i]) < 1e-14:
            raise ValueError("singular AC network")
        matrix[i], matrix[pivot] = matrix[pivot], matrix[i]
        for j in range(i+1, n):
            scale = matrix[j][i]/matrix[i][i]
            for k in range(i, n+1):
                matrix[j][k] -= scale*matrix[i][k]
    out = [0j]*n
    for i in range(n-1,-1,-1):
        out[i]=(matrix[i][-1]-sum(matrix[i][j]*out[j] for j in range(i+1,n)))/matrix[i][i]
    if not all(math.isfinite(x.real) and math.isfinite(x.imag) for x in out):
        raise ValueError("nonfinite AC solution")
    for row in original:
        terms = [x*y for x,y in zip(row[:-1],out)]
        if abs(sum(terms)-row[-1]) > 1e-9*max(1e-20, abs(row[-1]), sum(map(abs,terms))):
            raise ValueError("unstable AC solution")
    return out


def analyze(project, probe):
    nets={name:i for i,name in enumerate(x for x in project["nets"] if x != "0")}
    if probe not in nets:
        raise ValueError("probe must name a nonreference node")
    parts=project["parts"]
    sources={p["id"]: len(nets)+i for i,p in enumerate(p for p in parts if p["kind"]=="v")}
    size=len(nets)+len(sources)
    for hz in frequencies(project["analysis"]):
        mat=[[0j]*(size+1) for _ in range(size)]
        for p in parts:
            a,b=nets.get(p["a"]),nets.get(p["b"])
            if p["kind"]=="v":
                k=sources[p["id"]]
                for node,sgn in ((a,1),(b,-1)):
                    if node is not None:
                        mat[node][k] += sgn
                        mat[k][node] += sgn
                mat[k][-1] = cmath.rect(p["value"], math.radians(p["phase_deg"]))
            else:
                y = 1/p["value"] if p["kind"]=="r" else 2j*math.pi*hz*p["value"]
                for node,other in ((a,b),(b,a)):
                    if node is not None:
                        mat[node][node]+=y
                        if other is not None:
                            mat[node][other]-=y
        x=_linear_solve(mat)[nets[probe]]
        yield {"frequency_Hz":hz,"real_V":x.real,"imag_V":x.imag,
               "amplitude_V":abs(x),"phase_deg":math.degrees(cmath.phase(x))}


def export(project):
    parts=project["parts"]
    a=project["analysis"]
    out=["TEC verified linear AC subset"]
    for part in parts:
        kind=part["kind"]
        row=f'{part["id"]} {part["a"]} {part["b"]}'
        if kind=="v":
            row+=f' AC {part["value"]:.17g} {part["phase_deg"]:.17g}'
        else:
            row+=f' {part["value"]:.17g}'
        out.append(row)
    out+= [f'.ac {a["scale"]} {a["count"]} {a["start_Hz"]:.17g} {a["stop_Hz"]:.17g}',".end"]
    if any("\r" in row or "\n" in row for row in out):
        raise ValueError("unexpected newline in model")
    data=("\n".join(out)+"\n").encode("ascii")
    parse(data)
    return data



def crosscheck(project, probe, executable):
    exe = Path(executable)
    if not exe.is_absolute() or not exe.is_file():
        raise ValueError("select a trusted local ngspice console executable")
    own = list(analyze(project, probe))
    circuit = export(project).decode("ascii").removesuffix(".end\n")
    circuit += (".control\nrun\nset wr_singlescale\nset numdgt=15\n"
                f"wrdata oracle.dat v({probe})\nquit\n.endc\n.end\n")
    with tempfile.TemporaryDirectory(prefix="tec-ac-check-") as folder:
        root = Path(folder)
        (root/"generated.cir").write_text(circuit, encoding="ascii")
        r = subprocess.run([str(exe.resolve()), "-b", "generated.cir"], cwd=folder,
                           capture_output=True, timeout=20)
        if r.returncode:
            raise ValueError("ngspice did not complete the generated AC fixture")
        with (root/"oracle.dat").open(encoding="ascii") as f:
            data = f.read(MAX_BYTES+1)
        if len(data) > MAX_BYTES:
            raise ValueError("ngspice output exceeds budget")
    trace = [[float(x) for x in line.split()] for line in data.splitlines() if line.strip()]
    if len(trace) != len(own) or any(len(row) != 3 or not all(map(math.isfinite,row)) for row in trace):
        raise ValueError("ngspice returned an invalid trace")
    ferr = max(abs(a["frequency_Hz"]-b[0]) for a,b in zip(own,trace))
    error = max(abs(complex(a["real_V"],a["imag_V"])-complex(b[1],b[2])) for a,b in zip(own,trace))
    if ferr > 1e-6 or error > 1e-9:
        raise ValueError("native AC and ngspice exceed tolerance")
    return {"points":len(own),"max_complex_V_error":error,"max_frequency_Hz_error":ferr}


def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("source",type=Path)
    p.add_argument("--probe",required=True)
    p.add_argument("--edit-cap",nargs=2,metavar=("CAPACITOR","VALUE"))
    p.add_argument("--output",type=Path)
    p.add_argument("--ngspice",type=Path,metavar="TRUSTED_CONSOLE")
    a=p.parse_args()
    try:
        with a.source.open("rb") as f:
            original=parse(f.read(MAX_BYTES+1))
        project=deepcopy(original)
        if a.edit_cap:
            name,value=a.edit_cap
            record=next((x for x in project["parts"] if x["kind"]=="c" and x["id"]==name.casefold()),None)
            if not record:
                raise ValueError("unknown capacitor")
            record["value"]=numeric(value)
        payload=export(project)
        reloaded=parse(payload)
        out={"scope":"linear AC R/C/V, actual frequency sweep","source_sha256":original["source_sha256"],
             "original":list(analyze(original,a.probe)),"reimported":list(analyze(reloaded,a.probe))}
        if a.ngspice:
            out["ngspice"]={"original":crosscheck(original,a.probe,a.ngspice),
                            "reimported":crosscheck(reloaded,a.probe,a.ngspice)}
        if a.output:
            with a.output.open("xb") as f:
                f.write(payload)
        print(json.dumps(out,allow_nan=False))
    except (ValueError,OSError,OverflowError,subprocess.SubprocessError) as e:
        p.error(str(e))


if __name__ == "__main__":
    main()
