"""Controlled time-domain SLX captures, not readings of a physical instrument.

Usage: python -B tests/tec_v3/slx_capture_crosscheck.py <ej_12_1.slx> [--save-dir DIR]
The input is used solely as a known closed-loop wiring template. Replace all
four gain matrices in memory. The resulting deterministic test measures
dx/dt = u - x, u(t) = 1 V for t >= 1 s; x(0)=0. The other states are stable
and unexcited. Measure y=x, or y=(0.5 A/V)x using an ideal transconductance.
"""
from __future__ import annotations

import argparse
import json
import math
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT/"tools"/"tec_v3"))
import capture_csv as voltage  # noqa: E402
import control_projects as slx  # noqa: E402
import slx_capture as trace  # noqa: E402

EXE = ROOT/"build"/("lab_cli.exe" if sys.platform == "win32" else "lab_cli")
TEMPLATE = "2efadfda147c29623b23a17eeb8435988f1a4e036974b7ba67af09888c409a66"


def require(condition, reason):
    if not condition:
        raise ValueError(reason)


def one(source, temp, gain, unit):
    original = slx.slx_project(source)
    system = original["systems"][0]
    changes = {("1", "Gain", "Gain"): "[1;0;0]",
               ("4", "Gain", "Gain"): f"[{gain} 0 0]",
               ("5", "Gain", "Gain"): "[-1 0 0;0 -2 0;0 0 -3]",
               ("6", "Gain", "Gain"): "[0 0 0]"}
    derived = slx._rewrite(source, {system["part"]: changes})
    check = slx.slx_project(derived)
    require(not check["diagnostics"] and check["systems"][0]["edges"] == system["edges"]
            and check["solver"] == original["solver"], "fixture_structure")
    model = temp/"derived.slx"
    model.write_bytes(derived)
    run = subprocess.run([str(EXE), "--slx", str(model)], capture_output=True, timeout=30, check=True)
    result = json.loads(run.stdout)
    payload = trace.export_trace(result, unit=unit, model_sha256=slx.sha(derived))
    reloaded = trace.read_trace(payload)
    receipt = trace.compare_capture(result, payload, unit=unit)
    require(receipt["same_time_bits"] and receipt["same_value_bits"]
            and reloaded["model_sha256"] == slx.sha(derived), "raw_sample_drift")
    t, y = reloaded["time_s"], reloaded["samples"]
    require(t[0] == 0 and t[-1] == 10 and 1.0 in t, "step_time")
    analytic = [-gain * math.expm1(-max(0.0, ti-1.0)) for ti in t]
    error = max(abs(a-b) for a, b in zip(y, analytic))
    require(error < 1e-7 and all(v == 0 for v, ti in zip(y, t) if ti <= 1), "analytic_rc_mismatch")
    receipt.update(model_sha256=slx.sha(derived), native_json_sha256=slx.sha(run.stdout),
                   event_s=1.0, time_constant_s=1.0, gain_per_volt=gain,
                   max_abs_error_vs_analytic=error, final_sample=y[-1])
    if unit == "V":
        imported = voltage.parse(payload)
        require(imported["channels_V"]["primary"] == result["primarySignal"]
                and imported["time_s"] == result["time"], "external_adapter_mismatch")
        receipt["voltage_adapter_exact"] = True
    else:
        try:
            voltage.parse(payload)
        except ValueError:
            receipt["voltage_adapter_rejected_non_voltage"] = True
        else:
            raise ValueError("non_voltage_as_volts")
    return receipt, payload


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("template", type=Path)
    parser.add_argument("--save-dir", type=Path, help="Existing destination for the two CSV files")
    args = parser.parse_args()
    with args.template.open("rb") as fp:
        source = fp.read(slx.MAX_FILE+1)
    require(slx.sha(source) == TEMPLATE, "unexpected_template")
    tool_hash = slx.sha(EXE.read_bytes())
    with tempfile.TemporaryDirectory(dir=ROOT/"build") as folder:
        examples = {"slx-rc.csv": one(source, Path(folder), 1, "V"),
                    "slx-current.csv": one(source, Path(folder), 0.5, "A")}
    require(slx.sha(EXE.read_bytes()) == tool_hash, "native_binary_changed")
    if args.save_dir:
        require(args.save_dir.is_dir(), "destination_must_exist")
        for name, (_, data) in examples.items():
            target = args.save_dir/name
            if target.exists():
                with target.open("rb") as fp:
                    require(fp.read(len(data)+1) == data, "will_not_overwrite_existing_file")
            else:
                with target.open("xb") as fp:
                    fp.write(data)
    print(json.dumps({"native_sha256": tool_hash, "wiring_template_sha256": TEMPLATE,
                      "scope": "controlled first-order step, not original exercise or measured hardware",
                      "samples": "lab_cli JSON primarySignal, no interpolation or timing changes",
                      "oracle": "separate analytic comparison only; y=g*(1-exp(-max(t-1,0)))",
                      "captures": {k: v[0] for k,v in examples.items()}},
                     indent=2, allow_nan=False, sort_keys=True))


if __name__ == "__main__":
    main()
