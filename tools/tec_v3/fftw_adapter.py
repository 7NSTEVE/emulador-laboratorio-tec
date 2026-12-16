"""Optional FFTW spectral analysis via isolated pyFFTW worker, SI units.

This is an independent analysis route, not a replacement for instrument firmware
or the real-time C++ acquisition path. One worker thread, bounded input size.
"""
import json
import math
import os
from pathlib import Path
import subprocess
import sys

DEFAULT = r"D:\DevTools\FFTW\pyfftw-0.15.1"
MARKER = "TEC_FFTW_RESULT="


def validate(request):
    if not isinstance(request,dict) or request.get("kind") != "real_spectrum":
        raise ValueError("expected real_spectrum")
    x = request.get("samples")
    fs = request.get("sample_rate_hz")
    window = request.get("window","rectangular")
    if (not isinstance(x,list) or not 4 <= len(x) <= 65536 or
        any(type(v) not in (int,float) or not math.isfinite(v) or abs(v)>1e100 for v in x)):
        raise ValueError("expected 4..65536 finite bounded real samples")
    if type(fs) not in (int,float) or not math.isfinite(fs) or not 1e-9 <= fs <= 1e15:
        raise ValueError("invalid sample_rate_hz")
    if window not in ("rectangular","hann"):
        raise ValueError("unsupported window")
    return {"kind":"real_spectrum","samples":x,"sample_rate_hz":float(fs),"window":window}


def solve_worker(request):
    r=validate(request)
    sys.path.insert(0,str(Path(os.environ.get("LAB_PYFFTW_DIR",DEFAULT)).resolve(strict=True)))
    import numpy as np
    import pyfftw
    x=np.asarray(r["samples"],dtype=np.float64)
    n=x.size
    w=np.hanning(n) if r["window"]=="hann" else np.ones(n)
    signal=x*w
    result=pyfftw.interfaces.numpy_fft.rfft(signal,threads=1,planner_effort="FFTW_ESTIMATE")
    reference=np.fft.rfft(signal)
    err=float(np.max(np.abs(reference-result)))
    tolerance=1e-10*max(1.0,float(np.max(np.abs(reference))))
    f=np.fft.rfftfreq(n,1/r["sample_rate_hz"])
    scale=np.full(len(result),2.0)
    scale[0]=1.0
    if n%2==0: scale[-1]=1.0
    amplitude=np.abs(result)*scale/np.sum(w)
    peak=int(np.argmax(amplitude[1:]))+1
    return {"ok":err<=tolerance,"backend":"FFTW","fftw_version":pyfftw.fftw_version,
            "pyfftw_version":pyfftw.__version__,"sample_count":int(n),"window":r["window"],
            "sample_rate_hz":r["sample_rate_hz"],"frequency_hz":f.tolist(),
            "real":result.real.tolist(),"imaginary":result.imag.tolist(),
            "amplitude_peak":amplitude.tolist(),"peak_frequency_hz":float(f[peak]),
            "peak_amplitude":float(amplitude[peak]),"max_complex_error_vs_numpy":err,
            "scope":"independent FFTW spectrum; not instrument acquisition"}


def _worker_python():
    override = os.environ.get("LAB_PYFFTW_PYTHON", "").strip()
    if override and Path(override).is_file():
        return override
    pkg_dir = Path(os.environ.get("LAB_PYFFTW_DIR", DEFAULT)) / "pyfftw"
    cur_tag = f"cp{sys.version_info.major}{sys.version_info.minor}"
    if any(pkg_dir.glob(f"*{cur_tag}*.pyd")):
        return sys.executable
    if any(pkg_dir.glob("*cp311*.pyd")):
        py311 = Path(r"D:\DevTools\Python311\python.exe")
        if py311.is_file():
            return str(py311)
    return sys.executable


def evaluate(request):
    r=validate(request)
    p=subprocess.run([_worker_python(),"-B",str(Path(__file__).resolve()),"--worker"],
        input=json.dumps(r),capture_output=True,text=True,encoding="utf-8",errors="replace",timeout=45)
    if p.returncode:
        raise RuntimeError("FFTW worker failed: "+p.stderr[-2500:])
    rows=[s[len(MARKER):] for s in p.stdout.splitlines() if s.startswith(MARKER)]
    if len(rows)!=1:
        raise RuntimeError("FFTW worker did not return one result")
    return json.loads(rows[0])


if __name__=="__main__":
    if sys.argv[1:]!=["--worker"]:
        raise SystemExit("Use lab_exchange.py model dsp REQUEST.json")
    print(MARKER+json.dumps(solve_worker(json.load(sys.stdin)),allow_nan=False))

