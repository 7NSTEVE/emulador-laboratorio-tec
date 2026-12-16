"""Bounded Level 5 MAT adapter for real 2-D doubles, little endian, uncompressed.

Use a single .mat path to inspect, or repeated --statement with --output new.mat
to export caller-authored expressions. --unit NAME UNIT is explicit, never inferred.
The optional TEC_metadata_v1 variable is a reserved byte vector, not a MATLAB
units standard. This does not support HDF5, objects, compression or execution.

Format reference: https://www.mathworks.com/help/pdf_doc/matlab/matfile_format.pdf
"""
from __future__ import annotations

import argparse
import hashlib
import json
import math
from pathlib import Path
import re
import stat
import struct

MAX_FILE = 4 * 1024 * 1024
MAX_ELEMENTS = 131072
MAX_TOTAL = 262144
MAX_DIM = 8192
MAX_ARRAYS = 128
MAX_META = 16384

HEADER = (b"MATLAB 5.0 MAT-file, TEC real matrix exchange".ljust(116, b" ")
          + b"\x00"*8 + b"\x00\x01IM")
MI_INT8, MI_UINT8, MI_INT32, MI_UINT32, MI_DOUBLE, MI_MATRIX = 1, 2, 5, 6, 9, 14
MX_DOUBLE, MX_UINT8 = 6, 9
METADATA = "TEC_metadata_v1"
META_SCHEMA = "tec.mat.annotations.v1"
NAME = re.compile(r"[A-Za-z][A-Za-z0-9_]{0,62}")


def _sha(data):
    return hashlib.sha256(data).hexdigest()


def _json_bytes(obj):
    return json.dumps(obj, allow_nan=False, sort_keys=True, separators=(",", ":")).encode("utf-8")


def _unique(pairs):
    out = {}
    for key, value in pairs:
        if key in out:
            raise ValueError("duplicate_key")
        out[key] = value
    return out


def _name(name):
    if not isinstance(name, str) or not NAME.fullmatch(name) or name == METADATA:
        raise ValueError("invalid_or_reserved_name")
    return name


def _shape(m, n):
    if not 1 <= m <= MAX_DIM or not 1 <= n <= MAX_DIM or m*n > MAX_ELEMENTS:
        raise ValueError("invalid_or_oversize_dimensions")


def _check_meta(doc, arrays):
    allowed = {"schema", "units", "program_sha256", "values_sha256"}
    if (not isinstance(doc, dict) or set(doc) - allowed or doc.get("schema") != META_SCHEMA
            or not ({"units", "program_sha256"} & doc.keys())):
        raise ValueError("invalid_metadata")
    if "program_sha256" in doc:
        digest = doc["program_sha256"]
        if not isinstance(digest, str) or not re.fullmatch(r"[0-9a-f]{64}", digest):
            raise ValueError("invalid_program_hash")
    if "units" in doc:
        units = doc["units"]
        if not isinstance(units, dict) or not units or not units.keys() <= arrays.keys():
            raise ValueError("invalid_unit_target")
        if any(type(v) is not str or not 1 <= len(v) <= 64 or not v.isprintable() or v.strip() != v
               for v in units.values()):
            raise ValueError("invalid_unit_label")
    if doc.get("values_sha256") != _sha(_json_bytes(arrays)):
        raise ValueError("metadata_values_mismatch")


def _tag(dtype, raw):
    if 1 <= len(raw) <= 4:
        return struct.pack("<HH", dtype, len(raw)) + raw.ljust(4, b"\0")
    return struct.pack("<II", dtype, len(raw)) + raw + b"\0" * (-len(raw) % 8)


def _pack_matrix(name, m, n, payload, *, metadata=False):
    data = (_tag(MI_UINT32, struct.pack("<II", MX_UINT8 if metadata else MX_DOUBLE, 0))
            + _tag(MI_INT32, struct.pack("<ii", m, n))
            + _tag(MI_INT8, name.encode("ascii"))
            + _tag(MI_UINT8 if metadata else MI_DOUBLE, payload))
    return _tag(MI_MATRIX, data)


def encode(arrays, *, units=None, program_sha256=None):
    """Produce one self-contained MAT file. 'arrays' maps names to rows of reals."""
    if type(arrays) is not dict or not 1 <= len(arrays) <= MAX_ARRAYS:
        raise ValueError("invalid_array_count")
    chunks, normalized, total = [HEADER], {}, 0
    for name, matrix in arrays.items():
        _name(name)
        if type(matrix) is not list or not matrix or type(matrix[0]) is not list:
            raise ValueError("expected_rectangular_rows")
        m, n = len(matrix), len(matrix[0])
        _shape(m, n)
        total += m*n
        if total > MAX_TOTAL:
            raise ValueError("array_element_budget")
        if any(type(row) is not list or len(row) != n for row in matrix):
            raise ValueError("expected_rectangular_rows")
        for row in matrix:
            for value in row:
                if (type(value) not in (int, float) or type(value) is int and abs(value) > 2**53
                        or not math.isfinite(value)):
                    raise ValueError("expected_finite_double")
        rows = [[float(x) for x in row] for row in matrix]
        normalized[name] = rows
        # MAT is column-major even though the public representation uses rows.
        raw = struct.pack(f"<{m*n}d", *(rows[i][j] for j in range(n) for i in range(m)))
        chunks.append(_pack_matrix(name, m, n, raw))
    if units is not None or program_sha256 is not None:
        doc = {"schema": META_SCHEMA, "values_sha256": _sha(_json_bytes(normalized))}
        if units is not None:
            doc["units"] = units
        if program_sha256 is not None:
            doc["program_sha256"] = program_sha256
        _check_meta(doc, normalized)
        data = _json_bytes(doc)
        if len(data) > MAX_META:
            raise ValueError("metadata_limit")
        chunks.append(_pack_matrix(METADATA, 1, len(data), data, metadata=True))
    raw = b"".join(chunks)
    if len(raw) > MAX_FILE:
        raise ValueError("file_limit")
    return raw


def _part(data, pos, expected, limit):
    if pos+8 > len(data):
        raise ValueError("truncated_tag")
    type_code, small = struct.unpack_from("<HH", data, pos)
    if type_code != expected:
        raise ValueError("unsupported_element_type")
    if small:
        if small > 4:
            raise ValueError("invalid_small_tag")
        start, size, end = pos+4, small, pos+8
    else:
        start = pos+8
        size = struct.unpack_from("<I", data, pos+4)[0]
        end = start + size + (-size % 8)
    if not 0 < size <= limit or end > len(data):
        raise ValueError("invalid_element_size")
    if any(data[start+size:end]):
        raise ValueError("nonzero_padding")
    return data[start:start+size], end


def _read_matrix(data):
    flags, p = _part(data, 0, MI_UINT32, 8)
    dims, p = _part(data, p, MI_INT32, 8)
    label, p = _part(data, p, MI_INT8, 63)
    if len(flags) != 8 or len(dims) != 8:
        raise ValueError("unsupported_matrix_header")
    kind, reserved = struct.unpack("<II", flags)
    m, n = struct.unpack("<ii", dims)
    name = label.decode("ascii")
    if reserved or kind != (MX_UINT8 if name == METADATA else MX_DOUBLE):
        raise ValueError("unsupported_array_class_or_flags")
    if name == METADATA:
        if m != 1 or not 1 <= n <= MAX_META:
            raise ValueError("invalid_metadata_shape")
        payload, p = _part(data, p, MI_UINT8, MAX_META)
        if len(payload) != n:
            raise ValueError("invalid_metadata_length")
    else:
        _name(name)
        _shape(m, n)
        payload, p = _part(data, p, MI_DOUBLE, 8*MAX_ELEMENTS)
        if len(payload) != 8*m*n:
            raise ValueError("value_length_mismatch")
    if p != len(data):
        raise ValueError("unexpected_matrix_tail")
    return name, m, n, payload


def decode(data):
    """Inspect an exact subset. No extraction, decompression or external access."""
    if len(data) > MAX_FILE:
        raise ValueError("file_limit")
    if (len(data) < 128 or not data.startswith(b"MATLAB 5.0 MAT-file")
            or data[116:124] != b"\0"*8 or data[124:128] != b"\x00\x01IM"):
        raise ValueError("requires_mat5_little_endian")
    arrays, origins = {}, {}
    pos, total, meta = 128, 0, None
    while pos < len(data):
        offset = pos
        body, pos = _part(data, pos, MI_MATRIX, MAX_FILE)
        name, m, n, payload = _read_matrix(body)
        if name in origins:
            raise ValueError("duplicate_array_name")
        origins[name] = {"shape": [m, n], "byte_offset": offset,
                         "element_size": pos-offset, "payload_sha256": _sha(payload)}
        if name == METADATA:
            meta = payload
            continue
        total += m*n
        if total > MAX_TOTAL or len(arrays) >= MAX_ARRAYS:
            raise ValueError("array_element_budget")
        flat = struct.unpack(f"<{m*n}d", payload)
        if any(not math.isfinite(x) for x in flat):
            raise ValueError("nonfinite_array")
        arrays[name] = [list(flat[i::m]) for i in range(m)]
    if not arrays:
        raise ValueError("no_matrices")
    out = {"format": "MAT5-LE-2D-double", "sha256": _sha(data), "arrays": arrays,
           "origin": origins}
    if meta is not None:
        try:
            doc = json.loads(meta.decode("utf-8"), object_pairs_hook=_unique)
        except RecursionError as exc:
            raise ValueError("metadata_depth_limit") from exc
        _check_meta(doc, arrays)
        out["annotations"] = doc
    return out


def export_program(source, units=None):
    """Only for inline, self-authored real expressions in the closed grammar."""
    from matlab_numeric import parse_program, evaluate
    ast = parse_program(source)
    variables = evaluate(ast)
    data = encode(variables, units=units, program_sha256=_sha(_json_bytes(ast)))
    if decode(data)["arrays"] != variables:
        raise ValueError("export_roundtrip_mismatch")
    return data


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("input", type=Path, nargs="?")
    parser.add_argument("--statement", action="append", help="One inline assignment, repeat in order.")
    parser.add_argument("--unit", nargs=2, metavar=("NAME", "UNIT"), action="append")
    parser.add_argument("--output", type=Path, help="New .mat only, never overwritten.")
    parser.add_argument("--values", action="store_true", help="Include values, not just metadata.")
    args = parser.parse_args()
    try:
        if args.input:
            if (args.statement or args.output or args.unit or args.input.suffix.lower() != ".mat"
                    or not args.input.is_file() or args.input.is_symlink()
                    or getattr(args.input.lstat(), "st_file_attributes", 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT):
                parser.error("provide one regular .mat or export inline data, not both")
            with args.input.open("rb") as fp:
                data = fp.read(MAX_FILE+1)
        else:
            if not args.statement or not args.output or args.output.suffix.lower() != ".mat":
                parser.error("export requires --statement and --output new.mat")
            units = _unique(args.unit) if args.unit else None
            data = export_program("\n".join(args.statement), units=units)
        report = decode(data)
        if args.output:
            with args.output.open("xb") as fp:
                fp.write(data)
        if not args.values:
            del report["arrays"]
        print(json.dumps(report, ensure_ascii=True, allow_nan=False, indent=2))
    except (OSError, ValueError) as exc:
        parser.error(str(exc))


if __name__ == "__main__":
    main()
