"""Check the native time base against a closed-form, unloaded charging RC."""
import csv
import math
from pathlib import Path
import subprocess
import sys
import tempfile

def check_record(path):
    with path.open("r", encoding="ascii", newline="") as source:
        rows = csv.DictReader(source)
        if rows.fieldnames != ["t_s", "vc_v", "analytic_v"]:
            raise ValueError("unexpected columns")
        samples = [(float(r["t_s"]), float(r["vc_v"]), float(r["analytic_v"])) for r in rows]
    if len(samples) != 1001:
        raise ValueError("expected the full 1001-point trace")
    worst = 0.0
    previous = 0.0
    for i, (t, vc, exported_reference) in enumerate(samples):
        if not math.isclose(t, i / 2000, rel_tol=0., abs_tol=1e-15):
            raise ValueError(f"incorrect timestamp {i}")
        ref = 5 * (1 - math.exp(-t/(1000 * 100e-6)))
        if not math.isclose(exported_reference, ref, rel_tol=0., abs_tol=1e-13):
            raise ValueError(f"incorrect analytic column {i}")
        if not previous <= vc <= 5.0 or abs(vc - ref) > 0.05:
            raise ValueError(f"invalid solution at {t}: {vc} vs {ref}")
        previous = vc
        worst = max(worst, abs(vc - ref))
    print(f"RC: 1001 logical timestamps; max error {worst:.9f} V; initial Vc {samples[0][1]:.9f} V")

if __name__ == "__main__":
    exe = str(Path(sys.argv[1]).resolve())
    with tempfile.TemporaryDirectory() as tmp:
        dest = Path(tmp)/"step.csv"
        args = [exe, "--rc-step-csv"]
        subprocess.run([*args, str(dest)], cwd=tmp, capture_output=True, check=True, timeout=60)
        check_record(dest)
        for command in (args, [*args, tmp], [exe, "--unknown", str(dest)]):
            if subprocess.run(command, cwd=tmp, capture_output=True, timeout=60).returncode != 2:
                raise ValueError("did not reject missing path, unwritable output, or unknown flag")
        check_record(dest)
