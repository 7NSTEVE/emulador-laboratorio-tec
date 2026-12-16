"""Opt-in Level 5 MAT interoperability check with SciPy, no vendor or Drive input."""
from __future__ import annotations

import hashlib
from io import BytesIO
import json
from pathlib import Path
import sys

import numpy as np
import scipy
from scipy.io import loadmat, savemat
from scipy.sparse import csc_matrix

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools" / "tec_v3"))
import mat_arrays as mat  # noqa: E402


def require(condition, label):
    if not condition:
        raise ValueError(label)


def write_scipy(items, compressed=False):
    stream = BytesIO()
    savemat(stream, items, format="5", do_compression=compressed)
    return stream.getvalue()


def main():
    rows = ["G=[5 -2 0; -2 7 -1; 0 -1 3]", "I=[3;0;0]", r"V=G\I", "r=G*V-I",
            "p=I.'*V", "time_row=0:0.25:1", "rectangular=[1 2 3;4 5 6]"]
    units = {"G": "mS", "I": "mA", "V": "V", "r": "mA", "p": "mW", "time_row": "s"}
    raw = mat.export_program("\n".join(rows), units)
    original = mat.decode(raw)
    # Read the emitted MAT with a separate implementation. Filtering metadata is
    # explicit; SciPy sees it as uint8, it does not infer units or provenance.
    values = {name: arr for name, arr in loadmat(BytesIO(raw), squeeze_me=False).items()
              if not name.startswith("__")}
    require(set(values) == set(original["arrays"]) | {mat.METADATA}, "scipy_variable_set")
    meta = values[mat.METADATA]
    require(meta.dtype == np.uint8 and json.loads(meta.tobytes()) == original["annotations"],
            "scipy_metadata")
    for key, rows in original["arrays"].items():
        require(values[key].dtype == np.float64 and np.array_equal(values[key], rows),
                "scipy_matrix_mismatch")
    require(np.array_equal(values["rectangular"], [[1, 2, 3], [4, 5, 6]]), "column_order")
    require(np.allclose(values["V"].ravel(), [15/22, 9/44, 3/44], rtol=0, atol=1e-15),
            "voltage_invariant")
    reread = mat.decode(write_scipy(values))
    require(reread["arrays"] == original["arrays"] and
            reread["annotations"] == original["annotations"], "independent_rewrite")
    plain = {"scalar": np.array([[2.0]]), "x": np.array([[9., 1., -2.]]),
             "y": np.array([[0.25], [0.5]]), "long_array_name": np.arange(20.).reshape(5, 4)}
    imported = mat.decode(write_scipy(plain))
    require("annotations" not in imported, "invented_annotations")
    require({k: arr.tolist() for k, arr in plain.items()} == imported["arrays"], "plain_import")
    again = loadmat(BytesIO(mat.encode(imported["arrays"])))
    require(all(np.array_equal(again[k], arr) for k, arr in plain.items()), "plain_export")
    unsupported = {
        "complex": np.array([[1+2j]]), "sparse": csc_matrix(np.eye(3)), "text": np.array(["a"]),
        "cell": np.array([[1]], dtype=object), "logical": np.array([[True]]),
        "int32": np.array([[1]], dtype=np.int32), "single": np.array([[1]], dtype=np.float32),
        "rank3": np.ones((2, 3, 4)), "empty": np.empty((1, 0)), "nonfinite": np.array([[np.nan]]),
        "compressed": np.ones((1, 1)),
    }
    rejected = {}
    for name, item in unsupported.items():
        data = write_scipy({"x": item}, compressed=name == "compressed")
        try:
            mat.decode(data)
        except ValueError as exc:
            rejected[name] = str(exc)
        else:
            raise ValueError("accepted_unsupported_"+name)
    report = {
        "scope": "own fixtures only, Level 5 LE uncompressed finite real double matrices",
        "scipy": scipy.__version__, "numpy": np.__version__, "file_sha256": hashlib.sha256(raw).hexdigest(),
        "scipy_read_and_rewrite": len(original["arrays"]), "plain_scipy_roundtrip": len(plain),
        "unchanged_annotations": True, "plain_uses_no_annotations": True, "rejects": rejected,
        "example": original,
    }
    print(json.dumps(report, indent=2, allow_nan=False, sort_keys=True))


if __name__ == "__main__":
    main()
