"""Independent XyceNF DC resistor-divider reference; portable Windows CLI."""
import csv,json,math,os,subprocess,tempfile
from pathlib import Path
DEFAULT=r"D:\DevTools\Xyce\7.10\portable\bin\Xyce.exe"
def validate(r):
    if not isinstance(r,dict) or r.get("kind")!="dc_divider":raise ValueError("expected dc_divider")
    for key in ("r1_ohm","r2_ohm"):
        v=r.get(key)
        if type(v) not in (int,float) or not math.isfinite(v) or not 1<=v<=1e9:raise ValueError("invalid "+key)
    return {"r1_ohm":float(r["r1_ohm"]),"r2_ohm":float(r["r2_ohm"])}
def evaluate(r):
    r=validate(r)
    exe=Path(os.environ.get("LAB_XYCE_EXE",DEFAULT)).resolve(strict=True)
    with tempfile.TemporaryDirectory(prefix="tec-xyce-") as d:
        p=Path(d)
        (p/"divider.cir").write_text("TEC Xyce reference\nV1 in 0 DC 1\nR1 in out %.17g\nR2 out 0 %.17g\n.DC V1 1 3 1\n.PRINT DC FORMAT=CSV V(out) I(V1)\n.END\n"%(r["r1_ohm"],r["r2_ohm"]),encoding="ascii")
        run=subprocess.run([str(exe),"divider.cir"],cwd=p,capture_output=True,text=True,errors="replace",timeout=60)
        files=list(p.glob("*.csv"))
        if run.returncode or len(files)!=1:raise RuntimeError("Xyce failed: "+run.stderr[-2500:]+run.stdout[-2500:])
        with files[0].open() as f:raw=list(csv.DictReader(f))
        rows=[]
        for i,row in enumerate(raw,1):
            cols={k.strip().upper():v for k,v in row.items() if k is not None}
            if not cols.get("V(OUT)") or not cols.get("I(V1)"):continue
            vin=float(i);v=float(cols["V(OUT)"]);current=float(cols["I(V1)"])
            expected=vin*r["r2_ohm"]/(r["r1_ohm"]+r["r2_ohm"])
            current_expected=-vin/(r["r1_ohm"]+r["r2_ohm"])
            rows.append({"vin_V":vin,"vout_V":v,"source_current_A":current,"analytic_vout_V":expected,"analytic_source_current_A":current_expected})
    ok=len(rows)==3 and all(math.isclose(x["vout_V"],x["analytic_vout_V"],rel_tol=1e-6,abs_tol=1e-10) and math.isclose(x["source_current_A"],x["analytic_source_current_A"],rel_tol=1e-6,abs_tol=1e-12) for x in rows)
    version=subprocess.check_output([str(exe),"-v"],text=True,errors="replace",timeout=15).strip()
    return {"ok":ok,"backend":"XyceNF","version":version,"rows":rows,"scope":"independent DC divider reference; official Windows serial binary, not pure open-source build or live bench"}

