"""Import and round-trip bounded voltage and V² product captures from CSV/TSV."""
import argparse
import csv
import hashlib
import io
import json
import math
from pathlib import Path
import re

MAX_BYTES = 8*1024*1024
MAX_ROWS = 100000
MAX_CHANNELS = 32
TIME = re.compile(r"^(?:time|t)_(s|ms|us|ns)$",re.I)
CHAN = re.compile(r"^([a-z][a-z0-9_]{0,30})_(v|mv|uv|v2|v²|v\^2)$",re.I)
NUM = re.compile(r"^[+-]?(?:[0-9]+(?:\.[0-9]*)?|\.[0-9]+)(?:e[+-]?[0-9]+)?$",re.I)
SCALES = {"s":1., "ms":1e-3, "us":1e-6, "ns":1e-9, "v":1., "mv":1e-3, "uv":1e-6}


# Both headers have been emitted by this lab. Check all comments, since a
# transport may prepend its own comment. No inference from a run of zeros.
_TEC_SCREEN = re.compile(
    r"^(?:GW\s+Instek\s+GDS-1202B\b|"
    r"Emulador\s+Laboratorio\s+TEC\s+EL-2110\s*[-–—:]?\s*"
    r"Exportaci[oó]n\s+CSV\s+Osciloscopio\s+GDS-1202B\b)", re.I
)


def screen_math_issue(p):
    squared = "math" in p.get("channels_V2", {})
    if not (p.get("tec_display") or p["tec_display_zeros_may_be_padding"]) or (
            not squared and "math" not in p["channels_V"]):
        return None
    modes = []
    for note in p["comments"]:
        for field in note.split(","):
            key, sep, value = field.partition("=")
            if key.strip().casefold() == "math_mode":
                modes.append(value.strip() if sep else "")
    if not modes:
        return "math_mode_unknown"
    if len(modes) != 1 or modes[0] not in {"0", "1", "2", "3"}:
        return "math_mode_malformed"
    if modes[0] == "0":
        return "math_disabled"
    if modes[0] == "3" and not squared:
        return "math_product_requires_V2"
    if modes[0] != "3" and squared:
        return "math_voltage_requires_V"
    return None


def read_value(text, factor):
    text=text.strip()
    if not NUM.fullmatch(text):
        raise ValueError("expected a finite numeric sample")
    x=float(text)*factor
    if not math.isfinite(x) or abs(x)>1e12:
        raise ValueError("sample outside numeric budget")
    return x


def parse(data, delimiter=","):
    if len(data)>MAX_BYTES or delimiter not in {",","\t"}:
        raise ValueError("invalid capture size or delimiter")
    lines = data.decode("utf-8-sig").splitlines()
    start, notes = 0, []
    for line in lines:
        if not line.strip() or line.lstrip().startswith("#"):
            start+=1
            if line.strip():
                if len(line)>2048 or len(notes)>=24:
                    raise ValueError("header comments exceed budget")
                notes.append(line.lstrip()[1:].strip())
        else:
            break
    r=csv.reader(lines[start:], delimiter=delimiter, strict=True)
    try:
        fields=next(r,[])
        if not 2<=len(fields)<=MAX_CHANNELS+1:
            raise ValueError("expected time and at least one voltage channel")
        header=[x.strip().casefold() for x in fields]
        tm=TIME.fullmatch(header[0])
        volts=[CHAN.fullmatch(x) for x in header[1:]]
        if not tm or any(m is None for m in volts):
            raise ValueError("use explicit time_s/ms/us/ns and channel_V/mV/uV/V2 units")
        names=[m[1] for m in volts]
        if len(set(names))!=len(names):
            raise ValueError("duplicate channel name, even after unit normalization")
        # Keep products out of channels_V, including in downstream SLX matching.
        squared={m[1] for m in volts if m[2] in {"v2", "v²", "v^2"}}
        channels={name:[] for name in names}
        times=[]
        for i,row in enumerate(r, start+2):
            if not row or all(not v.strip() for v in row):
                continue
            if len(row)!=len(fields) or len(times)>=MAX_ROWS:
                raise ValueError(f"row {i}: wrong column count or sample cap")
            t=read_value(row[0],SCALES[tm[1]])
            if times and t<=times[-1]:
                raise ValueError(f"row {i}: time must be strictly increasing")
            times.append(t)
            for name,m,val in zip(names,volts,row[1:]):
                channels[name].append(read_value(val,1. if name in squared else SCALES[m[2]]) if val.strip() else None)
    except csv.Error as exc:
        raise ValueError("invalid CSV syntax") from exc
    if len(times)<2:
        raise ValueError("need at least two samples")
    tec_display=any(_TEC_SCREEN.match(note) for note in notes)
    missing=[field.partition("=")[2].strip().casefold() for note in notes
             for field in note.split(",") if field.partition("=")[0].strip().casefold()=="missing"]
    return {"schema":"tec.voltage-capture/1","source_sha256":hashlib.sha256(data).hexdigest(),
            "source_columns":fields,"comments":notes,
            "tec_display":tec_display,
            "tec_display_zeros_may_be_padding":tec_display and missing!=["blank"],
            "time_s":times,"channels_V":{k:v for k,v in channels.items() if k not in squared},
            "channels_V2":{k:v for k,v in channels.items() if k in squared}}


def measure(p):
    t=p["time_s"]
    n=len(t)
    duration=t[-1]-t[0]
    step=duration/(n-1)
    max_dev=max(abs((b-a)-step) for a,b in zip(t,t[1:]))
    rows={}
    screen = p["tec_display_zeros_may_be_padding"]
    issue = screen_math_issue(p)
    squared=p.get("channels_V2", {})
    for name, sample in {**p["channels_V"], **squared}.items():
        dim="V2" if name in squared else "V"
        raw_count = sum(v is not None for v in sample)
        reason = issue if name == "math" else None
        if reason:
            # Preserve raw samples for auditing, never compute V from V² or OFF.
            sample = [None] * n
        valid=[v for v in sample if v is not None]
        intervals=[(t[i+1]-t[i],sample[i],sample[i+1]) for i in range(n-1)
                   if sample[i] is not None and sample[i+1] is not None]
        known_dt=math.fsum(x[0] for x in intervals)
        # Exact integral of squared linear interpolation on known contiguous intervals.
        integr=math.fsum(dt*(a*a+a*b+b*b)/3 for dt,a,b in intervals)
        avg=math.fsum(dt*(a+b)/2 for dt,a,b in intervals)
        rows[name]={"known_samples":len(valid),"missing_samples":n-len(valid),
                    "unit":"V²" if name in squared else "V",
                    f"vpp_observed_{dim}":max(valid)-min(valid) if valid else None,
                    f"dc_sample_mean_{dim}":math.fsum(valid)/len(valid) if valid else None,
                    f"rms_samples_{dim}":math.sqrt(math.fsum(v*v for v in valid)/len(valid)) if valid else None,
                    "covered_duration_s":known_dt,
                    f"mean_on_known_intervals_{dim}":avg/known_dt if known_dt else None,
                    f"rms_linear_on_known_intervals_{dim}":math.sqrt(integr/known_dt) if known_dt else None}
        if screen or reason:
            rows[name].update(raw_numeric_cells=raw_count,
                              measurement_eligible=False,
                              quality_reason=reason or "display_only_padding_possible")
    return {"sample_count":n,"start_s":t[0],"stop_s":t[-1],"duration_s":duration,
            "nominal_step_s":step,"uniform_time":max_dev<=max(1e-15,abs(step)*1e-6),
            "channels":rows}


def export_csv(p,delimiter=","):
    issue = screen_math_issue(p)
    if issue in {"math_product_requires_V2", "math_voltage_requires_V", "math_mode_malformed"}:
        # Preserve the historical no-mode diagnostic roundtrip, but block
        # malformed settings and known products under a voltage header.
        raise ValueError(issue)
    target=io.StringIO(newline="")
    for note in p["comments"]:
        if "\n" in note or "\r" in note:
            raise ValueError("capture comment must be a single line")
        target.write("# "+note+"\n")
    w=csv.writer(target,delimiter=delimiter,lineterminator="\n")
    columns=[(name+"_"+unit, values) for unit in ("V","V2")
             for name, values in p.get("channels_"+unit,{}).items()]
    w.writerow(["time_s",*(name for name,_ in columns)])
    for i,t in enumerate(p["time_s"]):
        w.writerow([repr(t),*("" if values[i] is None else repr(values[i]) for _,values in columns)])
    payload=target.getvalue().encode("utf-8")
    b=parse(payload,delimiter)
    if (b["time_s"]!=p["time_s"] or b["channels_V"]!=p["channels_V"] or
            b["channels_V2"]!=p.get("channels_V2",{}) or
            b["comments"]!=p["comments"] or
            b["tec_display_zeros_may_be_padding"]!=p["tec_display_zeros_may_be_padding"]):
        raise ValueError("normalized capture mismatch")
    return payload


def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument("source",type=Path)
    ap.add_argument("--output",type=Path,help="new, normalized capture CSV/TSV")
    a=ap.parse_args()
    try:
        src=a.source.suffix.casefold()
        dst=a.output.suffix.casefold() if a.output else ".csv"
        if src not in {".csv",".tsv"} or dst not in {".csv",".tsv"}:
            raise ValueError("expected .csv or .tsv")
        with a.source.open("rb") as f:
            p=parse(f.read(MAX_BYTES+1),"\t" if src==".tsv" else ",")
        report=measure(p)
        if a.output:
            data=export_csv(p,"\t" if dst==".tsv" else ",")
            with a.output.open("xb") as f:
                f.write(data)
            report["export_sha256"]=hashlib.sha256(data).hexdigest()
        report.update(schema=p["schema"],source_sha256=p["source_sha256"],
                      tec_display_zeros_may_be_padding=p["tec_display_zeros_may_be_padding"])
        print(json.dumps(report,ensure_ascii=True,allow_nan=False))
    except (OSError,ValueError,OverflowError) as e:
        ap.error(str(e))


if __name__=="__main__":
    main()
