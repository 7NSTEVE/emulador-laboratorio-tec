"""Opt-in re-binding check for five fixed, self-contained TEC state-feedback SLX.

Run from the repository root, passing the folder containing ej_12_1.slx etc.
The native executable is fixed under build/. No downloaded executable, MATLAB
script, external workspace or instrument is used. The temporary symbolicization
is a controlled test, NOT the missing workspace of any other student model.
"""
from __future__ import annotations

import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile

import numpy as np
import scipy
from scipy.linalg import expm

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools" / "tec_v3"))
import control_projects as control  # noqa: E402

# This test intentionally uses only the known model variants and their exact
# topology. Matrix values are read from the original package, not guessed.
CASES = {
    "ej_12_1.slx": "2efadfda147c29623b23a17eeb8435988f1a4e036974b7ba67af09888c409a66",
    "p_12_4.slx": "87dc84af6a45df20cf2ebe9b1f39f8b7d7459c5364597775674a888b2607e78f",
    "p_12_4_simulink.slx": "eb5735edad87393abbb04bd2f64d2391a1f02926da95b2f689a38f6400b38b67",
    "p_12_7_simulink.slx": "1097d5d45f97cd4f6e012f07d69ffec48a690a5571545535394088873659b5f8",
    "p_12_14_simulink.slx": "095e77097c5918e2960c348e0f596edee9686b95e8f9cbc8c5294cd8d021ecc9",
}
NATIVE = ROOT / "build" / ("lab_cli.exe" if sys.platform == "win32" else "lab_cli")
MAPPING = {"1": "B", "4": "C", "5": "A", "6": "-K"}


def require(condition, message):
    if not condition:
        raise ValueError(message)


def native(folder, data):
    path = folder / "case.slx"
    path.write_bytes(data)
    run = subprocess.run([str(NATIVE), "--slx", str(path)], capture_output=True, timeout=30)
    return json.loads(run.stdout)


def step_reference(t, ws, event):
    # Solve x'=(A-BK)x+B u, y=Cx, x(0)=0 with exact matrix exponential,
    # not the lab's ODE integrator. The time offset need not be on the grid.
    a, b, c, k = (np.asarray(ws[key], dtype=float) for key in "ABCK")
    aug = np.zeros((a.shape[0]+1, a.shape[0]+1))
    aug[:-1, :-1] = a - b @ k
    aug[:-1, -1:] = b
    return np.array([0.0 if time <= event else
                     (c @ expm(aug * (time-event))[:-1, -1]).item() for time in t])


def check(data, folder):
    source = control.slx_project(data)
    require(not source["diagnostics"] and len(source["systems"]) == 1, "not_self_contained")
    system = source["systems"][0]
    by_sid = {b["sid"]: b for b in system["blocks"]}
    ws, patches = {}, {}
    for sid, name in MAPPING.items():
        params = by_sid[sid]["params"]
        require(params["Multiplication"] == "Matrix(K*u)", "gain_semantics")
        value = control.literal(params["Gain"])
        require(value is not None, "missing_original_literal")
        sign = -1 if name.startswith("-") else 1
        ws[name.lstrip("-")] = [[sign * x for x in row] for row in value]
        patches[sid, "Gain", "Gain"] = name
    # Same unit-step default (1 s) as existing native and scipy crosscheck,
    # unless the exact input specifies an explicit Time.
    step = by_sid["8"]["params"]
    event = float(step.get("Time", "1"))
    require(float(step.get("Before", "0")) == 0 and float(step.get("After", "1")) == 1,
            "not_a_unit_step")
    symbolic = control._rewrite(data, {system["part"]: patches})
    missing = native(folder, symbolic)
    require(missing["status"] == "missing_workspace_variables"
            and sorted(missing["missingVariables"]) == sorted(ws)
            and "primarySignal" not in missing, "missing_workspace_should_block")
    doc = {"schema": control.WORKSPACE_SCHEMA, "model_sha256": control.sha(symbolic),
           "variables": ws}
    rebound, receipt = control.bind_workspace(symbolic, json.dumps(doc).encode("utf-8"))
    baseline = native(folder, data)
    actual = native(folder, rebound)
    require(baseline.get("ok") and actual.get("ok") and baseline["time"] == actual["time"]
            and actual["primarySignal"] == baseline["primarySignal"], "native_rebind_drift")
    t, y = (np.asarray(actual[key], dtype=float) for key in ("time", "primarySignal"))
    require(len(t) > 1 and t.shape == y.shape and t[0] == 0 and np.all(np.diff(t) > 0)
            and np.isfinite(y).all() and t[-1] == float(source["solver"]["StopTime"]), "time_grid")
    reference = step_reference(t, ws, event)
    peak = float(np.max(np.abs(reference)))
    error = float(np.max(np.abs(reference-y)))
    require(peak > 0 and error/peak < 0.005, "trace_tolerance")
    require(np.max(np.abs(y[t <= event])) <= 1e-8, "output_before_unit_step")
    return {"original_sha256": source["sha256"], "symbolic_sha256": control.sha(symbolic),
            "rebound_sha256": receipt["after"], "unchanged_members": receipt["other_members_verified"],
            "bound_references": receipt["references"], "missing_symbols_blocked": True,
            "native_primary_exact_match": True, "samples": len(t), "event_s": event,
            "stop_s": t[-1].item(), "reference_peak": peak, "max_abs_error": error,
            "max_abs_error_over_peak": error/peak}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    args = parser.parse_args()
    rows = []
    with tempfile.TemporaryDirectory(dir=ROOT / "build") as tmp:
        for name, digest in CASES.items():
            with (args.folder / name).open("rb") as stream:
                data = stream.read(control.MAX_FILE + 1)
            require(control.sha(data) == digest, "unexpected_input_version")
            rows.append(check(data, Path(tmp)))
    with NATIVE.open("rb") as stream:
        native_hash = hashlib.file_digest(stream, "sha256").hexdigest()
    result = {"method": "SciPy expm augmented state transition, primary channel of unit-step SISO",
              "scope": "five fixed self-contained examples with controlled symbolicization; not vendor parity",
              "scipy": scipy.__version__, "native_sha256": native_hash, "cases": rows,
              "samples": sum(r["samples"] for r in rows),
              "worst_error_over_peak": max(r["max_abs_error_over_peak"] for r in rows),
              "limit": 0.005}
    print(json.dumps(result, indent=2, sort_keys=True, allow_nan=False))


if __name__ == "__main__":
    main()
