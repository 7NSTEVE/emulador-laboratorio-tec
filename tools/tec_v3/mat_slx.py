"""Hash-bound MAT5 -> numeric workspace -> SLX bridge.

Inspect first:  python mat_slx.py model.slx parameters.mat
Then supply both reported hashes, --map SLX_NAME MAT_NAME for every required
variable and --output new.slx (or new.json for the verified workspace only).
Optional --require-unit SLX_NAME UNIT matches an explicit annotation verbatim.
No guessed names, conversion, transposition, code execution or input overwrite.
"""
from __future__ import annotations

import argparse
import json
from pathlib import Path
import stat
from xml.etree import ElementTree as ET
from xml.parsers import expat
import zipfile
import zlib

import control_projects as slx
import mat_arrays as mat


def _info(table, source):
    item = {"array": source, **table["origin"][source]}
    units = table.get("annotations", {}).get("units", {})
    if source in units:
        item["unit"] = units[source]
    return item


def inspect(model, mat_data):
    """Return explicit names and hashes but no raw array values or paths."""
    graph, table = slx.slx_project(model), mat.decode(mat_data)
    return {"model_sha256": graph["sha256"], "mat_sha256": table["sha256"],
            "required": graph["workspace"]["required"], "diagnostics": graph["diagnostics"],
            "available": [_info(table, name) for name in sorted(table["arrays"])]}


def _pairs(rows, error):
    result = {}
    if not isinstance(rows, (list, tuple)) or len(rows) > mat.MAX_ARRAYS:
        raise ValueError(error)
    for pair in rows:
        if (not isinstance(pair, (list, tuple)) or len(pair) != 2
                or not all(isinstance(x, str) and 1 <= len(x) <= 64 for x in pair)
                or pair[0] in result):
            raise ValueError(error)
        result[pair[0]] = pair[1]
    return result


def bind(model, mat_data, *, model_sha256, mat_sha256, mapping, require_units=()):
    """Require the caller to pin both files and supply target/source name pairs.

    Additional non-selected MAT arrays do not enter the workspace. This is a
    structural check, not authentication of the parameters or engineering units.
    Both returned payloads are verified in memory before writing either one.
    """
    if len(model) > slx.MAX_FILE or len(mat_data) > mat.MAX_FILE:
        raise ValueError("file_limit")
    if slx.sha(model) != model_sha256:
        raise ValueError("model_hash_mismatch")
    if slx.sha(mat_data) != mat_sha256:
        raise ValueError("mat_hash_mismatch")
    pairs = _pairs(mapping, "invalid_or_duplicate_target")
    if not pairs:
        raise ValueError("explicit_mapping_required")
    if len(set(pairs.values())) != len(pairs):
        raise ValueError("duplicate_mat_source")
    units = _pairs(require_units, "invalid_or_duplicate_unit")
    if units.keys() - pairs.keys():
        raise ValueError("unexpected_unit_target")
    expected = set(slx.slx_project(model)["workspace"]["required"])
    if expected - pairs.keys():
        raise ValueError("missing_workspace_target")
    if pairs.keys() - expected:
        raise ValueError("unused_workspace_target")
    table = mat.decode(mat_data)
    bindings, variables = [], {}
    for target, source in sorted(pairs.items()):
        if source not in table["arrays"]:
            raise ValueError("missing_mat_array")
        info = _info(table, source)
        m, n = info["shape"]
        if m*n > 2048:
            raise ValueError("workspace_matrix_limit")
        if target in units and info.get("unit") != units[target]:
            raise ValueError("missing_or_mismatched_unit")
        variables[target] = table["arrays"][source]
        bindings.append({"target": target, **info})
    doc = {"schema": slx.WORKSPACE_SCHEMA, "model_sha256": model_sha256, "variables": variables}
    workspace = json.dumps(doc, sort_keys=True, allow_nan=False, separators=(",", ":")).encode("utf-8")
    bound, proof = slx.bind_workspace(model, workspace)
    receipt = {"schema": "tec.mat-slx-binding.v1", "model_sha256": model_sha256,
               "mat_sha256": mat_sha256, "bindings": bindings,
               "unselected_arrays": len(table["arrays"]) - len(pairs), "verified": proof}
    if "program_sha256" in table.get("annotations", {}):
        receipt["declared_program_sha256"] = table["annotations"]["program_sha256"]
    return workspace, bound, receipt


def _read(path, extension, maximum):
    meta = path.lstat()
    if (path.suffix.lower() != extension or not stat.S_ISREG(meta.st_mode)
            or getattr(meta, "st_file_attributes", 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT):
        raise ValueError("regular_input_required")
    with path.open("rb") as fp:
        data = fp.read(maximum+1)
    if len(data) > maximum:
        raise ValueError("file_limit")
    return data


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("model", type=Path)
    parser.add_argument("mat", type=Path)
    parser.add_argument("--model-sha256")
    parser.add_argument("--mat-sha256")
    parser.add_argument("--map", action="append", nargs=2, metavar=("SLX_NAME", "MAT_NAME"))
    parser.add_argument("--require-unit", action="append", nargs=2, metavar=("SLX_NAME", "UNIT"))
    parser.add_argument("--output", type=Path, help="New .slx or .json only, never overwritten.")
    args = parser.parse_args()
    try:
        model = _read(args.model, ".slx", slx.MAX_FILE)
        table = _read(args.mat, ".mat", mat.MAX_FILE)
        if not any((args.output, args.model_sha256, args.mat_sha256, args.map, args.require_unit)):
            result = inspect(model, table)
        else:
            if (not args.output or args.output.suffix.lower() not in (".json", ".slx")
                    or not (args.model_sha256 and args.mat_sha256 and args.map)):
                parser.error("require both SHA-256 values, explicit --map pairs and --output new.slx or new.json")
            workspace, bound, result = bind(
                model, table, model_sha256=args.model_sha256, mat_sha256=args.mat_sha256,
                mapping=args.map, require_units=args.require_unit or ())
            is_workspace = args.output.suffix.lower() == ".json"
            with args.output.open("xb") as fp:
                fp.write(workspace if is_workspace else bound)
            result["written"] = "workspace" if is_workspace else "slx"
        print(json.dumps(result, ensure_ascii=True, allow_nan=False, indent=2, sort_keys=True))
    except (ValueError, LookupError, OverflowError, slx.Skip, ET.ParseError, OSError, RuntimeError,
            EOFError, zipfile.BadZipFile, zlib.error, expat.ExpatError) as exc:
        parser.error(str(exc))


if __name__ == "__main__":
    main()
