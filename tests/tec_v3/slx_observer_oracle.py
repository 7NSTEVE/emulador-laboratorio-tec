"""SciPy cross-check of the original TEC ej_12_5 observer exercise.

Usage: python slx_observer_oracle.py ej_12_5.slx [native_report.json]
Without a report, only this checkout's build/lab_cli is used. The SLX is a
data source: no MATLAB runtime, expression interpreter or callbacks are run.
"""
from __future__ import annotations

import argparse
import hashlib
import io
import json
from pathlib import Path
import re
import subprocess
import sys
import xml.etree.ElementTree as ET
from zipfile import ZipFile

import numpy as np
from scipy import signal


# Pin the audited topology: the Mux wiring and subsystem equations below
# are specific to this exercise, not a second general-purpose SLX importer.
SHA256 = "a04504fd42a015c42b5e8c902b36829bd753c7fbd133224bbe066b2272c2ffa8"
CLI = Path(__file__).resolve().parents[2] / "build" / ("lab_cli.exe" if sys.platform == "win32" else "lab_cli")


def require(condition, message):
    if not condition:
        raise ValueError("ej_12_5: " + message)


def read_case(path):
    path = Path(path)
    require(path.stat().st_size == 125891, "unexpected original package size")
    data = path.read_bytes()
    require(hashlib.sha256(data).hexdigest() == SHA256, "unknown model topology")
    with ZipFile(io.BytesIO(data)) as z:
        model = ET.fromstring(z.read("simulink/blockdiagram.xml"))
        root = ET.fromstring(z.read("simulink/systems/system_root.xml"))
        cfg = ET.fromstring(z.read("simulink/configSet0.xml"))
    workspace = model.find("Model/ModelWorkspace")
    require(workspace is not None and workspace.findtext("P[@Name='WSDataSource']") == "MATLAB Code",
            "wrong workspace")
    values = {}
    for line in workspace.findtext("P[@Name='WSMATLABCode']", "").splitlines():
        match = re.fullmatch(r"(A|B|C|K|L|x_0|xh_0) = \[([- 0-9;]+)\];", line)
        require(match and match[1] not in values, "expected distinct literal assignments")
        values[match[1]] = np.array([[int(v) for v in row.split()]
                                    for row in match[2].split(";")], dtype=float)
    require({k: v.shape for k, v in values.items()} == {
        "A": (3, 3), "B": (3, 1), "C": (1, 3), "K": (1, 3),
        "L": (3, 1), "x_0": (3, 1), "xh_0": (3, 1),
    }, "unexpected workspace dimensions")
    # K is declared but NOT in this diagram's signal path.
    ramp = root.find("Block[@SID='11']/InstanceData")
    slope, start, initial = (float(ramp.findtext(f"P[@Name='{k}']"))
                             for k in ("slope", "start", "InitialOutput"))
    tf = root.find("Block[@SID='10']")
    num, den = (list(map(float, tf.findtext(f"P[@Name='{key}']").strip("[]").split()))
                for key in ("Numerator", "Denominator"))
    stop = float(cfg.findtext(".//P[@Name='StopTime']"))
    return values, (slope, start, initial), (num, den), stop


def reference(case, time):
    ws, (slope, start, initial), transfer, _ = case
    a, b, c, gain = (ws[k] for k in ("A", "B", "C", "L"))
    x0, estimate0 = (ws[k].ravel() for k in ("x_0", "xh_0"))
    u = initial + slope * np.maximum(time - start, 0.0)
    # SciPy propagates an exact linear ramp via matrix exponentials, independent
    # of the native Runge-Kutta method. The TF path drives the closed observer.
    _, y, x = signal.lsim((a, b, c, [[0.0]]), U=u, T=time, X0=x0, interp=True)
    _, y_tf, _ = signal.lsim(transfer, U=u, T=time, interp=True)
    require(np.allclose(y, y_tf, rtol=1e-9, atol=1e-12), "state and transfer paths disagree")
    # Since yTF == Cx here, the two state errors satisfy independent homogeneous
    # systems with initial error x0 - estimate0. Neither uses the unused K.
    def error(dynamics):
        system = (dynamics, np.zeros((3, 1)), np.eye(3), np.zeros((3, 1)))
        return signal.lsim(system, U=0, T=time, X0=x0 - estimate0)[1]

    e_open, e_closed = error(a), error(a - gain @ c)
    x_open, x_closed = x - e_open, x - e_closed
    y_open, y_closed = (x_open @ c.T).ravel(), (x_closed @ c.T).ravel()
    # SID 29/port 1 is Mux 46: plant Cx, Transfer Fcn, open, closed.
    # SID 78/port 1 is the first output error, not the primary signal.
    channels = {
        "Scope": y, "Scope[0]": y, "Scope[1]": y_tf,
        "Scope[2]": y_open, "Scope[3]": y_closed, "Scope1": y_tf - y_open,
        "Scope1:p2": y_tf - y_closed,
    }
    for base, states in (("Scope:p2", x_open), ("Scope:p3", x_closed), ("Scope:p4", x),
                         ("Scope1:p3", e_open), ("Scope1:p4", e_closed)):
        channels.update({f"{base}[{j}]": col for j, col in enumerate(states.T)})
    return channels


def vector(raw, name):
    require(isinstance(raw, list) and all(type(v) in (float, int) for v in raw),
            f"{name} must be an array of numbers")
    values = np.asarray(raw, dtype=float)
    require(np.all(np.isfinite(values)), f"{name} has nonfinite samples")
    return values


def check(slx_path, report, *, require_observers=False):
    """Validate a parsed lab_cli --slx report, never treating names as samples."""
    case = read_case(slx_path)
    require(isinstance(report, dict) and report.get("ok") is True
            and report.get("status") == "simulated" and report.get("missingVariables") == [],
            "not simulated with a resolved workspace")
    require(report.get("workspaceSource") == "embedded_model_workspace_literals",
            "expected only the embedded workspace")
    require(report.get("primarySignalName") == "Scope", "expected Scope: Mux[0] = Cx")
    time = vector(report.get("time"), "time")
    require(time.size == report.get("sampleCount") and 100 <= time.size <= 10001
            and report.get("stopTime") == case[-1]
            and time[0] == 0.0 and np.all(np.diff(time) > 0)
            and np.allclose(time, np.linspace(0.0, case[-1], time.size), atol=1e-9, rtol=0),
            "incomplete or nonuniform sample grid")
    expected = reference(case, time)
    errors = {}

    def compare(key, raw, target):
        values = vector(raw, key)
        require(values.shape == target.shape, f"length mismatch: {key}")
        peak = float(np.max(np.abs(target)))
        require(peak > 0, f"degenerate reference: {key}")
        errors[key] = float(np.max(np.abs(values - target))) / peak
        require(errors[key] < 0.005, f"{key} peak-normalized error {errors[key]:.6g} >= 0.005")

    compare("primarySignal", report.get("primarySignal"), expected["Scope"])
    channels = report.get("signals", {})
    require(isinstance(channels, dict), "signals must be an object of numeric arrays")
    for key in sorted(expected.keys() & channels.keys()):
        compare(key, channels[key], expected[key])
    missing = sorted(expected.keys() - errors.keys())
    if require_observers:
        require(not missing, f"unverified observer channels: {missing}")
    return {
        "ok": True, "sha256": SHA256, "sample_count": int(time.size),
        "primary": "Scope, SID 29 port 1, Mux 46 component 0: plant Cx",
        "peak_relative_errors": errors, "max_relative_error": max(errors.values()),
        "observer_outputs_checked": {"Scope[2]", "Scope[3]"}.issubset(errors),
        "not_checked": missing,
        "scope_limit": "Only exported samples above; no claims for other scope ports or MATLAB parity.",
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("slx", type=Path)
    parser.add_argument("report", nargs="?", type=Path)
    parser.add_argument("--require-observers", action="store_true")
    args = parser.parse_args()
    if args.report:
        report = json.loads(args.report.read_text(encoding="utf-8-sig"))
    else:
        read_case(args.slx)  # Check the exact fixture before asking the native CLI to read it.
        proc = subprocess.run([str(CLI), "--slx", str(args.slx.resolve())],
                              capture_output=True, check=True, timeout=30)
        report = json.loads(proc.stdout)
    print(json.dumps(check(args.slx, report, require_observers=args.require_observers), indent=2, allow_nan=False))


if __name__ == "__main__":
    main()
