"""Bridge the existing lab_cli --slx primary JSON trace to a time-domain capture.

Time is in seconds. The caller must declare the primary signal unit; it is never
deduced from a scope name. 'V' uses the existing capture_csv voltage schema.
All other labels use a separate one-channel CSV with an explicit unit header.
No resampling, interpolation, rasterization or unit scaling on trace export.
"""
from __future__ import annotations

import argparse
import csv
import hashlib
import io
import json
import math
from pathlib import Path
import re
import struct

import capture_csv as voltage

CHANNEL = re.compile(r"[a-z][a-z0-9_]{0,30}")
UNIT = re.compile(r"1|[a-zA-Z][a-zA-Z0-9_/^.-]{0,23}")
MARKER = "# tec.slx-trace/1 "
MAX_JSON = 16*1024*1024


def _hash(data):
    return hashlib.sha256(data).hexdigest()


def _names(channel, unit, delimiter, model_sha256=None):
    if (type(channel) is not str or not CHANNEL.fullmatch(channel) or type(unit) is not str
            or not UNIT.fullmatch(unit) or delimiter not in (",", "\t")):
        raise ValueError("explicit_channel_lowercase_unit_and_delimiter_required")
    if model_sha256 is not None and (type(model_sha256) is not str
                                      or not re.fullmatch("[a-f0-9]{64}", model_sha256)):
        raise ValueError("invalid_model_hash")


def _float(x):
    if type(x) not in (int, float) or abs(x) > 1e12 or not math.isfinite(x):
        raise ValueError("invalid_finite_sample")
    return float(x)


def _primary(simulation):
    if (type(simulation) is not dict or simulation.get("ok") is not True
            or simulation.get("status") != "simulated" or simulation.get("missingVariables")):
        raise ValueError("requires_completed_simulation")
    n = simulation.get("sampleCount")
    t, y = simulation.get("time"), simulation.get("primarySignal")
    if (type(n) is not int or not 2 <= n <= voltage.MAX_ROWS or type(t) is not list
            or type(y) is not list or len(t) != n or len(y) != n):
        raise ValueError("invalid_sample_count")
    t = [_float(x) for x in t]
    if any(x >= z for x, z in zip(t, t[1:])):
        raise ValueError("nonincreasing_time")
    return t, [_float(x) for x in y]


def _pairs(items):
    doc = {}
    for k, v in items:
        if k in doc:
            raise ValueError("duplicate_json_key")
        doc[k] = v
    return doc


def _bitwise(a, b):
    return (len(a) == len(b)
            and all(struct.pack("<d", u) == struct.pack("<d", v) for u, v in zip(a, b)))


def _tag(channel, unit, model_sha256):
    meta = {"channel": channel, "unit": unit, "time_unit": "s"}
    if model_sha256 is not None:
        meta["model_sha256"] = model_sha256
    return MARKER + json.dumps(meta, separators=(",", ":"), sort_keys=True)


def read_trace(data, *, channel="primary", delimiter=","):
    """Read the requested native capture voltage or a marked generic SLX trace."""
    _names(channel, "V", delimiter)
    if not 0 < len(data) <= voltage.MAX_BYTES:
        raise ValueError("invalid_trace_size")
    first = data.split(b"\n", 1)[0].decode("utf-8-sig").rstrip("\r")
    meta = {}
    if first.startswith(MARKER):
        if len(first) > 512:
            raise ValueError("metadata_limit")
        meta = json.loads(first[len(MARKER):], object_pairs_hook=_pairs)
        if (not isinstance(meta, dict) or set(meta)-{"unit", "channel", "time_unit", "model_sha256"}
                or meta.get("channel") != channel or meta.get("time_unit") != "s"):
            raise ValueError("invalid_trace_metadata")
        _names(channel, meta.get("unit"), delimiter, meta.get("model_sha256"))
    unit = meta.get("unit", "V")
    if unit == "V":
        capture = voltage.parse(data, delimiter)
        if channel in capture["channels_V2"]:
            raise ValueError("capture_unit_mismatch")
        if channel not in capture["channels_V"]:
            raise ValueError("missing_capture_channel")
        if capture["tec_display_zeros_may_be_padding"]:
            raise ValueError("display_padding_not_measurement")
        if channel=="math":
            issue = voltage.screen_math_issue(capture)
            if issue:
                raise ValueError(issue)
        if meta and capture["source_columns"] != ["time_s", channel+"_V"]:
            raise ValueError("tagged_voltage_header_mismatch")
        t, y = capture["time_s"], capture["channels_V"][channel]
        if None in y:
            raise ValueError("missing_samples_no_interpolation")
        adapter = "capture_csv"
    else:
        # Generic files intentionally do not match voltage.parse's unit grammar.
        source = io.StringIO(data.decode("utf-8-sig"), newline="")
        source.readline()
        rows = csv.reader(source, delimiter=delimiter, strict=True)
        t, y = [], []
        try:
            if next(rows, None) != ["time_s", channel+"_value"]:
                raise ValueError("generic_header_mismatch")
            for row in rows:
                if len(row) != 2 or len(t) >= voltage.MAX_ROWS:
                    raise ValueError("invalid_generic_sample")
                ti = voltage.read_value(row[0], 1.0)
                if t and ti <= t[-1]:
                    raise ValueError("nonincreasing_time")
                t.append(ti)
                y.append(voltage.read_value(row[1], 1.0))
        except csv.Error as exc:
            raise ValueError("invalid_generic_csv") from exc
        if len(t) < 2:
            raise ValueError("invalid_sample_count")
        adapter = "generic"
    result = {"channel": channel, "unit": unit, "time_s": t, "samples": y,
              "adapter": adapter, "source_sha256": _hash(data)}
    if "model_sha256" in meta:
        result["model_sha256"] = meta["model_sha256"]
    return result


def compare_capture(simulation, data, *, unit, channel="primary", delimiter=","):
    """Compare to a supplied trace only on the same time grid; no alignment."""
    _names(channel, unit, delimiter)
    t, y = _primary(simulation)
    other = read_trace(data, channel=channel, delimiter=delimiter)
    if other["unit"] != unit:
        raise ValueError("incompatible_units")
    if not _bitwise(t, other["time_s"]):
        raise ValueError("time_grid_mismatch_no_resampling")
    delta = [a-b for a, b in zip(y, other["samples"])]
    return {"unit": unit, "channel": channel, "adapter": other["adapter"], "sample_count": len(t),
            "start_s": t[0], "stop_s": t[-1], "same_time_bits": True,
            "same_value_bits": _bitwise(y, other["samples"]), "resampled": False,
            "max_abs_error": max(map(abs, delta)),
            "rms_error": math.sqrt(math.fsum(x*x for x in delta)/len(t)),
            "capture_sha256": other["source_sha256"]}


def export_trace(simulation, *, unit, channel="primary", model_sha256=None, delimiter=","):
    """Emit and re-read every native JSON sample before returning any bytes."""
    _names(channel, unit, delimiter, model_sha256)
    t, y = _primary(simulation)
    tag = _tag(channel, unit, model_sha256)
    if unit == "V":
        data = voltage.export_csv({"comments": [tag[2:]], "time_s": t,
                                   "channels_V": {channel: y},
                                   "tec_display_zeros_may_be_padding": False}, delimiter)
    else:
        sink = io.StringIO(newline="")
        sink.write(tag+"\n")
        writer = csv.writer(sink, delimiter=delimiter, lineterminator="\n")
        writer.writerow(["time_s", channel+"_value"])
        writer.writerows((repr(a), repr(b)) for a, b in zip(t, y))
        data = sink.getvalue().encode("ascii")
    report = compare_capture(simulation, data, unit=unit, channel=channel, delimiter=delimiter)
    if not report["same_value_bits"]:
        raise ValueError("trace_roundtrip_mismatch")
    return data


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path, help="Existing lab_cli --slx simulation JSON")
    parser.add_argument("--unit", required=True, help="V for volts; e.g. A, rad or 1 for a generic channel")
    parser.add_argument("--channel", default="primary")
    group = parser.add_mutually_exclusive_group(required=True)
    group.add_argument("--output", type=Path, help="New .csv or .tsv, never overwritten")
    group.add_argument("--compare", type=Path, help="Existing .csv or .tsv; identical times required")
    args = parser.parse_args()
    try:
        path = args.output or args.compare
        if args.source.suffix.lower() != ".json" or path.suffix.lower() not in (".csv", ".tsv"):
            parser.error("expected .json and .csv/.tsv")
        with args.source.open("rb") as fp:
            raw = fp.read(MAX_JSON+1)
        if len(raw) > MAX_JSON:
            parser.error("source exceeds budget")
        simulation = json.loads(raw.decode("utf-8-sig"), object_pairs_hook=_pairs)
        opts = {"unit": args.unit, "channel": args.channel,
                "delimiter": "\t" if path.suffix.lower() == ".tsv" else ","}
        if args.output:
            data = export_trace(simulation, **opts)
        else:
            with path.open("rb") as fp:
                data = fp.read(voltage.MAX_BYTES+1)
        report = compare_capture(simulation, data, **opts)
        if args.output:
            with path.open("xb") as fp:
                fp.write(data)
        report["input_json_sha256"] = _hash(raw)
        print(json.dumps(report, sort_keys=True, allow_nan=False))
    except (ValueError, OSError, RecursionError, OverflowError) as exc:
        parser.error(str(exc))


if __name__ == "__main__":
    main()
