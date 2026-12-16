"""Opt-in SciPy MAT5 -> explicit workspace -> SLX -> lab_cli trace test.

Pass the folder containing the five exact self-contained fixtures. Only hashes
in control_workspace_crosscheck.CASES are accepted. Never fills absent original
workspace variables in other models. No source scripts run.
"""
import argparse
from io import BytesIO
import json
from pathlib import Path
import tempfile

import numpy as np
import scipy
from scipy.io import savemat

from control_workspace_crosscheck import CASES, MAPPING, NATIVE, ROOT, native, require, step_reference
import control_projects as slx
import mat_slx as bridge


NAMES = {"A": "stateMatrix", "B": "inputColumn", "C": "sensorRow", "K": "stateFeedback"}
FACTOR = -0.75


def scipy_file(variables):
    stream = BytesIO()
    savemat(stream, {NAMES[k]: np.asarray(v, dtype=np.float64) for k, v in variables.items()},
            format="5", do_compression=False)
    return stream.getvalue()


def bind(data, array_file):
    return bridge.bind(data, array_file, model_sha256=slx.sha(data), mat_sha256=slx.sha(array_file),
                       mapping=list(NAMES.items()))


def case(original, folder):
    project = slx.slx_project(original)
    require(not project["diagnostics"] and len(project["systems"]) == 1, "not_self_contained")
    system = project["systems"][0]
    by_sid = {b["sid"]: b for b in system["blocks"]}
    values, changes = {}, {}
    for sid, label in MAPPING.items():
        gain = by_sid[sid]["params"]
        require(gain["Multiplication"] == "Matrix(K*u)", "unexpected_gain")
        matrix = slx.literal(gain["Gain"])
        require(matrix is not None, "not_literal")
        values[label.lstrip("-")] = [[-v if label.startswith("-") else v for v in row] for row in matrix]
        changes[sid, "Gain", "Gain"] = label
    event = float(by_sid["8"]["params"].get("Time", "1"))
    symbolic = slx._rewrite(original, {system["part"]: changes})
    absent = native(folder, symbolic)
    require(absent.get("status") == "missing_workspace_variables"
            and sorted(absent["missingVariables"]) == sorted(NAMES)
            and "primarySignal" not in absent, "missing_values_were_not_blocked")
    # First reproduce the known model exactly from differently named MATLAB arrays.
    source = scipy_file(values)
    workspace, bound, proof = bind(symbolic, source)
    require(json.loads(workspace)["variables"] == values, "source_values_changed")
    original_trace, baseline = native(folder, original), native(folder, bound)
    require(original_trace["ok"] and baseline["ok"] and original_trace["time"] == baseline["time"]
            and original_trace["primarySignal"] == baseline["primarySignal"], "restoration_error")
    # One controlled variation: change only C (readout) in a separate MAT.
    variation = {**values, "C": (np.asarray(values["C"])*FACTOR).tolist()}
    changed_source = scipy_file(variation)
    try:
        bridge.bind(symbolic, changed_source, model_sha256=slx.sha(symbolic),
                    mat_sha256=proof["mat_sha256"], mapping=list(NAMES.items()))
    except ValueError as exc:
        require(str(exc) == "mat_hash_mismatch", "unexpected_failure_mode")
    else:
        raise ValueError("stale_mat_binding_accepted")
    try:
        bind(symbolic, scipy_file({k: a for k, a in values.items() if k != "B"}))
    except ValueError as exc:
        require(str(exc) == "missing_mat_array", "unexpected_missing_input_mode")
    else:
        raise ValueError("missing_array_accepted")
    _, changed_model, changed_proof = bind(symbolic, changed_source)
    actual = native(folder, changed_model)
    require(actual["ok"] and actual["time"] == baseline["time"], "variation_time_grid")
    t = np.asarray(actual["time"])
    y = np.asarray(actual["primarySignal"])
    require(t.shape == y.shape and len(t) > 1 and np.all(np.diff(t) > 0)
            and t[0] == 0 and t[-1] == float(project["solver"]["StopTime"]), "time_grid")
    reference = step_reference(t, variation, event)
    amplitude = float(np.max(np.abs(reference)))
    peak_error = float(np.max(np.abs(y-reference)))
    scaling_error = float(np.max(np.abs(y-FACTOR*np.asarray(baseline["primarySignal"]))))
    require(amplitude > 0 and peak_error/amplitude < 0.005 and scaling_error < 2e-8,
            "changed_trace_out_of_tolerance")
    return {"original_sha256": slx.sha(original), "derived_symbolic_sha256": slx.sha(symbolic),
            "first_mat_sha256": proof["mat_sha256"], "changed_mat_sha256": changed_proof["mat_sha256"],
            "derived_final_sha256": changed_proof["verified"]["after"], "samples_per_trace": len(t),
            "arrays_bound_per_pass": len(proof["bindings"]),
            "unchanged_members_per_pass": changed_proof["verified"]["other_members_verified"],
            "exact_restore": True, "stale_binding_rejected": True, "missing_array_rejected": True,
            "native_missing_blocked": True, "changed_error_over_peak": peak_error/amplitude,
            "max_abs_error_vs_expected_scale": scaling_error}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    args = parser.parse_args()
    rows = []
    native_hash = slx.sha(NATIVE.read_bytes())
    with tempfile.TemporaryDirectory(dir=ROOT / "build") as folder:
        for name, digest in CASES.items():
            with (args.folder / name).open("rb") as stream:
                original = stream.read(slx.MAX_FILE+1)
            require(slx.sha(original) == digest, "unexpected_source")
            rows.append(case(original, Path(folder)))
    require(native_hash == slx.sha(NATIVE.read_bytes()), "native_changed_during_test")
    print(json.dumps({"scope": "controlled symbolic derivatives only; primary channel, not vendor parity",
                      "method": "SciPy savemat -> pinned MAT5 mapping -> SLX -> native vs SciPy expm",
                      "scipy": scipy.__version__, "native_sha256": native_hash,
                      "array_mapping": NAMES, "C_multiplier": FACTOR, "cases": rows,
                      "samples_per_pass": sum(r["samples_per_trace"] for r in rows),
                      "worst_error_over_peak": max(r["changed_error_over_peak"] for r in rows),
                      "worst_scaling_residual": max(r["max_abs_error_vs_expected_scale"] for r in rows)},
                     indent=2, allow_nan=False, sort_keys=True))


if __name__ == "__main__":
    main()
