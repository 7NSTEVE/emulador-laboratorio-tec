"""Opt-in numeric crosscheck using self-authored examples and seeded SPD systems.

No arguments, file loading or execution of external MATLAB programs. The oracle
uses SciPy's Cholesky solver, unlike the subset's partial-pivot elimination.
"""
import json
from pathlib import Path
import sys

import numpy as np
import scipy
from scipy import linalg

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools" / "tec_v3"))
from matlab_numeric import evaluate, parse_program  # noqa: E402


def matrix(value):
    return "[" + ";".join(" ".join(map(str, row)) for row in value.tolist()) + "]"


def compare(g, i):
    lines = [f"G={matrix(g)};", f"I={matrix(i)};", r"V=G\I;", "r=G*V-I;", "p=I.'*V;"]
    program = parse_program("\n".join(lines))
    actual = evaluate(json.loads(json.dumps(program, allow_nan=False)))
    reference = linalg.solve(g.astype(float), i.astype(float), assume_a="pos")
    v = np.array(actual["V"])
    err = float(np.max(np.abs(v - reference)))
    residual = float(np.max(np.abs(g @ v - i)))
    power_error = float(np.max(np.abs(actual["p"] - i.T @ reference)))
    if not (err < 1e-11 and residual < 1e-10 and power_error < 1e-10):
        raise ValueError("numeric_oracle_disagreement")
    return {"n": len(g), "rhs": i.shape[1], "abs_error": err,
            "residual": residual, "quadratic_error": power_error}, program, actual


def main():
    # mS * V = mA; p in mW. Deterministic three-node resistive test.
    g = np.array([[5, -2, 0], [-2, 7, -1], [0, -1, 3]])
    i = np.array([[3], [0], [0]])
    first, ast, result = compare(g, i)
    seed = 739
    rng = np.random.default_rng(seed)
    rows = [first]
    for n in (2, 3, 4, 5, 8, 12):
        for k in (1, 2, 3, 4):
            a = rng.integers(-7, 8, size=(n, n))
            g = a.T @ a + np.eye(n, dtype=int)
            i = rng.integers(-10, 11, size=(n, k))
            rows.append(compare(g, i)[0])
    report = {"scope": "own data only; finite real SPD examples; no vendor comparison",
              "oracle": "scipy.linalg.solve(assume_a='pos')", "scipy": scipy.__version__,
              "numpy": np.__version__, "seed": seed, "cases": len(rows),
              "max_abs_error": max(r["abs_error"] for r in rows),
              "max_abs_residual": max(r["residual"] for r in rows),
              "max_abs_quadratic_error": max(r["quadratic_error"] for r in rows),
              "example": {"ast": ast, "values": result,
                          "units": {"G": "mS", "I": "mA", "V": "V", "r": "mA", "p": "mW"}},
              "results": rows}
    print(json.dumps(report, allow_nan=False, indent=2))


if __name__ == "__main__":
    main()
