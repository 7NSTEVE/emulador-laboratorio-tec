"""Read, analyze and round-trip an explicit Touchstone v1 .s1p S11 subset."""
import argparse
import cmath
import hashlib
import json
import math
from pathlib import Path
import re

FREQ = {"hz": 1., "khz": 1e3, "mhz": 1e6, "ghz": 1e9}
FORM = {"ri", "ma", "db"}
NUM = re.compile(r"^[+-]?(?:[0-9]+(?:\.[0-9]*)?|\.[0-9]+)(?:e[+-]?[0-9]+)?$", re.I)
MAX_BYTES = 2*1024*1024
MAX_ROWS = 20000


def number(tok):
    if not NUM.fullmatch(tok):
        raise ValueError("expected a finite numeric literal")
    x = float(tok)
    if not math.isfinite(x):
        raise ValueError("nonfinite number")
    return x


def parse(data):
    if len(data) > MAX_BYTES:
        raise ValueError("Touchstone byte budget exceeded")
    options = None
    rows = []
    for i, line in enumerate(data.decode("utf-8-sig").splitlines(), 1):
        s = line.partition("!")[0].strip()
        if not s:
            continue
        try:
            if s.startswith("#"):
                if options is not None:
                    raise ValueError("repeated option line")
                a = s[1:].casefold().split()
                if len(a) != 5 or a[0] not in FREQ or a[1] != "s" or a[2] not in FORM or a[3] != "r":
                    raise ValueError("explicit v1 S11 option line required: # <unit> S <RI|MA|DB> R <ohm>")
                z0 = number(a[4])
                if not 1e-9 <= z0 <= 1e12:
                    raise ValueError("reference impedance outside supported range")
                options = (a[0], a[2], z0)
                continue
            if options is None or len(rows) == MAX_ROWS:
                raise ValueError("missing options or data-row budget exceeded")
            f,x,y = map(number,s.split())
            f *= FREQ[options[0]]
            if not math.isfinite(f) or f < 0 or (rows and f <= rows[-1]["frequency_Hz"]):
                raise ValueError("frequencies must be finite, nonnegative and strictly rising")
            form = options[1]
            if form == "ri":
                g = complex(x,y)
            else:
                if form == "ma" and x < 0:
                    raise ValueError("negative reflection magnitude")
                m = x if form == "ma" else 10**(x/20)
                if form == 'db' and not m:
                    raise ValueError('dB magnitude underflows numeric range')
                g = cmath.rect(m,math.radians(y))
            if not math.isfinite(abs(g)) or abs(g)>1e6:
                raise ValueError("reflection outside supported numeric range")
            rows.append({"frequency_Hz":f,"s11_re":g.real,"s11_im":g.imag})
        except (ValueError,OverflowError) as e:
            raise ValueError(f"line {i}: {e}") from e
    if not rows:
        raise ValueError("missing S11 data")
    return {"schema":"tec.touchstone.s11.v1","reference_ohm":options[2],
            "input_encoding":options[1],"source_sha256":hashlib.sha256(data).hexdigest(),"rows":rows}


def metrics(project):
    z0 = project["reference_ohm"]
    for row in project["rows"]:
        g = complex(row["s11_re"],row["s11_im"])
        m = abs(g)
        status = "active-or-nonpassive" if m>1 else ("total-reflection" if m==1
                 else ("matched" if m==0 else "partial-reflection"))
        z = z0 * (1+g)/(1-g) if g != 1 else None
        yield {**row,"reflection_magnitude":m,"reflected_power_fraction":m*m,
               "vswr":(1+m)/(1-m) if m<1 else None,
               "return_loss_dB":-20*math.log10(m) if m>0 else None,
               "impedance_ohm": {"re":z.real,"im":z.imag} if z is not None else None,
               "status":status}


def renormalize(project, target):
    if not math.isfinite(target) or not 1e-9 <= target <= 1e12:
        raise ValueError("reference impedance outside supported range")
    z0=project["reference_ohm"]
    a,b=z0-target,z0+target
    rows=[]
    for row in project["rows"]:
        g=complex(row["s11_re"],row["s11_im"])
        d=b+a*g
        if d == 0:
            raise ValueError("renormalization is singular for this load")
        gn=(a+b*g)/d
        if not math.isfinite(abs(gn)) or abs(gn)>1e6:
            raise ValueError("renormalized reflection outside numeric range")
        rows.append({**row,"s11_re":gn.real,"s11_im":gn.imag})
    return {**project,"reference_ohm":target,"prior_reference_ohm":z0,"rows":rows}


def export_ri(project):
    rows = [f'# Hz S RI R {project["reference_ohm"]:.17g}']
    for r in project["rows"]:
        rows.append(f'{r["frequency_Hz"]:.17g} {r["s11_re"]:.17g} {r["s11_im"]:.17g}')
    payload = ("\n".join(rows)+"\n").encode("ascii")
    back=parse(payload)
    if back["rows"] != project["rows"] or back["reference_ohm"] != project["reference_ohm"]:
        raise ValueError("normalized S11 round-trip mismatch")
    return payload


def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument("source",type=Path)
    ap.add_argument("--output",type=Path,help="new S1P normalized to RI/Hz")
    ap.add_argument("--reference-ohm",type=float,help="renormalize without changing the physical load")
    a=ap.parse_args()
    try:
        if a.source.suffix.casefold() != ".s1p" or (a.output and a.output.suffix.casefold() != ".s1p"):
            raise ValueError("only files with .s1p suffix are accepted")
        with a.source.open("rb") as stream:
            data=stream.read(MAX_BYTES+1)
        p=parse(data)
        if a.reference_ohm is not None:
            p=renormalize(p,a.reference_ohm)
        if a.output:
            with a.output.open("xb") as out:
                out.write(export_ri(p))
        print(json.dumps({**p,"metrics":list(metrics(p))},allow_nan=False))
    except (OSError,ValueError,OverflowError) as e:
        ap.error(str(e))


if __name__=="__main__":
    main()
