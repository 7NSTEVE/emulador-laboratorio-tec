"""Exact four-state event table for the digital VCD subset, not voltage samples.

The first line preserves VCD scale, end tick, declarations and aliases. Each
event gets its own row, including multiple writes at one tick. Blank means no
record yet; bX and bZ are recorded values. Bit strings carry a 'b' prefix to
prevent spreadsheets converting them to numbers. Time is integer femtoseconds.
"""
from __future__ import annotations

import argparse
import csv
import io
import json
from pathlib import Path
import re

from digital_projects import MAX_BYTES, MAX_TRACE_EVENTS, _vcd


SCHEMA = "tec.vcd-states/1"
PREFIX = f"# {SCHEMA} "
MAX_TABLE = 8 * 1024 * 1024
MAX_HEADER = 128 * 1024
MAX_CHANNELS = 128
MAX_TICK = 10**24 - 1
SCALES = {10**n for n in range(18)}  # 1 fs to 100 s


def _layout(trace):
    if (not isinstance(trace, dict)
            or set(trace) != {"scope", "timescaleFs", "lastTick", "generator", "signals", "changes"}
            or trace["scope"] != "recorded-digital-events-only"
            or type(trace["timescaleFs"]) is not int or trace["timescaleFs"] not in SCALES
            or type(trace["lastTick"]) is not int or not 0 <= trace["lastTick"] <= MAX_TICK
            or (trace["generator"] is not None and not isinstance(trace["generator"], str))
            or not isinstance(trace["signals"], list) or not 1 <= len(trace["signals"]) <= MAX_CHANNELS
            or not isinstance(trace["changes"], list) or len(trace["changes"]) > MAX_TRACE_EVENTS):
        raise ValueError("invalid digital metadata, missing timescale or table limit")
    columns = ["tick", "time_fs", "source", "raw"]
    aliases, widths = {}, {}
    for i, sig in enumerate(trace["signals"]):
        if (not isinstance(sig, dict) or set(sig) != {"path", "range", "symbol", "type", "width"}
                or not isinstance(sig["path"], list) or not 1 <= len(sig["path"]) <= 49
                or type(sig["width"]) is not int or not 1 <= sig["width"] <= 4096):
            raise ValueError("invalid digital signal")
        for word in [*sig["path"], sig["symbol"], sig["type"], sig["range"] or "-"]:
            if not isinstance(word, str) or not re.fullmatch(r"[!-~]{1,256}", word):
                raise ValueError("expected printable VCD identifiers")
        if not isinstance(sig["range"], str):
            raise ValueError("invalid signal range")
        symbol = sig["symbol"]
        if widths.setdefault(symbol, sig["width"]) != sig["width"]:
            raise ValueError("inconsistent alias width")
        aliases.setdefault(symbol, []).append(i)
        columns.append(f"q{i}:" + ".".join(sig["path"]) + sig["range"])
    if sum(s["width"] for s in trace["signals"]) > 8192:
        raise ValueError("too many bits per row")
    return columns, aliases, widths


def _check(tick, symbol, bits, previous, end, widths):
    if (type(tick) is not int or not previous <= tick <= end
            or not isinstance(symbol, str) or symbol not in widths
            or not isinstance(bits, str) or len(bits) > widths[symbol]
            or not re.fullmatch("[01xz]+", bits)):
        raise ValueError("invalid digital change or time order")


def _row(tick, symbol, bits, scale, aliases, widths, state):
    # Short VCD vectors extend with 0, except a leading X/Z extends itself.
    fill = bits[0] if bits[0] in "xz" else "0"
    full = "b" + bits.rjust(widths[symbol], fill).upper()
    for index in aliases[symbol]:
        state[index] = full
    return [str(tick), str(tick * scale), f"q{aliases[symbol][0]}", "b" + bits, *state]


def parse(data):
    """Read raw VCD bytes. Returns the same event model as digital_projects."""
    if len(data) > MAX_BYTES:
        raise ValueError("VCD size limit")
    trace = _vcd(data.decode("utf-8-sig"))
    _layout(trace)
    return trace


def measure(trace):
    """Summarize physical-symbol changes, counting aliases only once."""
    _, aliases, widths = _layout(trace)
    previous = rising = falling = x_events = z_events = 0
    last, times = {}, set()
    for tick, symbol, bits in trace["changes"]:
        _check(tick, symbol, bits, previous, trace["lastTick"], widths)
        previous = tick
        times.add(tick)
        x_events += "x" in bits
        z_events += "z" in bits
        if widths[symbol] == 1:
            rising += last.get(symbol) == "0" and bits == "1"
            falling += last.get(symbol) == "1" and bits == "0"
            last[symbol] = bits
    return {"schema": SCHEMA, "signals": len(trace["signals"]),
            "aliases": len(trace["signals"]) - len(aliases), "events": len(trace["changes"]),
            "eventTicks": len(times), "timescaleFs": trace["timescaleFs"],
            "endFs": trace["lastTick"] * trace["timescaleFs"], "xEvents": x_events,
            "zEvents": z_events, "scalarRisingEdges": rising, "scalarFallingEdges": falling}


def parse_csv(data):
    """Reconstruct changes and reject state columns inconsistent with those changes."""
    if len(data) > MAX_TABLE:
        raise ValueError("table size limit")
    stream = io.StringIO(data.decode("utf-8-sig"), newline="")
    head = stream.readline(MAX_HEADER + 1)
    if not head.startswith(PREFIX) or len(head) > MAX_HEADER:
        raise ValueError("expected four-state table header")
    try:
        trace = json.loads(head[len(PREFIX):])
    except RecursionError as exc:
        raise ValueError("metadata nesting limit") from exc
    if not isinstance(trace, dict) or "changes" in trace:
        raise ValueError("invalid digital metadata")
    count = trace.pop("rowCount", None)
    if type(count) is not int or not 0 <= count <= MAX_TRACE_EVENTS:
        raise ValueError("invalid row count")
    trace["changes"] = []
    columns, aliases, widths = _layout(trace)
    state = [""] * len(trace["signals"])
    previous = 0
    try:
        reader = csv.reader(stream, strict=True)
        if next(reader, []) != columns:
            raise ValueError("unexpected digital columns")
        for row in reader:
            if (len(row) != len(columns) or len(trace["changes"]) >= MAX_TRACE_EVENTS
                    or not re.fullmatch("[0-9]{1,24}", row[0])
                    or not re.fullmatch("q[0-9]{1,3}", row[2]) or not row[3].startswith("b")):
                raise ValueError("invalid digital event row")
            tick, i, bits = int(row[0]), int(row[2][1:]), row[3][1:]
            if i >= len(state):
                raise ValueError("unknown digital channel")
            symbol = trace["signals"][i]["symbol"]
            _check(tick, symbol, bits, previous, trace["lastTick"], widths)
            if row != _row(tick, symbol, bits, trace["timescaleFs"], aliases, widths, state):
                raise ValueError("time, source, alias or state mismatch")
            trace["changes"].append([tick, symbol, bits])
            previous = tick
    except csv.Error as exc:
        raise ValueError("invalid digital CSV") from exc
    if len(trace["changes"]) != count:
        raise ValueError("table row count mismatch")
    return trace


def export_csv(trace):
    """Emit normalized state table bytes and verify the complete event round trip."""
    columns, aliases, widths = _layout(trace)
    metadata = {k: v for k, v in trace.items() if k != "changes"}
    metadata["rowCount"] = len(trace["changes"])
    head = PREFIX + json.dumps(metadata, separators=(",", ":"), sort_keys=True) + "\n"
    if len(head) > MAX_HEADER:
        raise ValueError("metadata too large")
    stream = io.StringIO(newline="")
    stream.write(head)
    writer = csv.writer(stream, lineterminator="\n")
    writer.writerow(columns)
    previous = 0
    state = [""] * len(trace["signals"])
    for tick, symbol, bits in trace["changes"]:
        _check(tick, symbol, bits, previous, trace["lastTick"], widths)
        writer.writerow(_row(tick, symbol, bits, trace["timescaleFs"], aliases, widths, state))
        if stream.tell() > MAX_TABLE:
            raise ValueError("table size limit")
        previous = tick
    table = stream.getvalue().encode("ascii")
    if parse_csv(table) != trace:
        raise ValueError("event round trip mismatch")
    return table


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("source", type=Path)
    ap.add_argument("--output", type=Path, help="new four-state CSV table")
    args = ap.parse_args(argv)
    try:
        is_vcd = args.source.suffix.lower() == ".vcd"
        if not is_vcd and args.source.suffix.lower() != ".csv":
            raise ValueError("expected .vcd or digital .csv")
        with args.source.open("rb") as source:
            data = source.read((MAX_BYTES if is_vcd else MAX_TABLE) + 1)
        trace = parse(data) if is_vcd else parse_csv(data)
        if args.output:
            if args.output.suffix.lower() != ".csv":
                raise ValueError("expected new .csv destination")
            table = export_csv(trace)
            with args.output.open("xb") as stream:
                stream.write(table)
        print(json.dumps(measure(trace), sort_keys=True))
    except (OSError, ValueError) as exc:
        ap.error(str(exc))


if __name__ == "__main__":
    main()
