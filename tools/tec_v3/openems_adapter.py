"""Independent openEMS rectangular PEC waveguide TE10 reference using Python 3.14."""
import json, math, os, subprocess, sys, tempfile
from pathlib import Path

ROOT=Path(r"D:\DevTools\openEMS\0.37.0")
MARKER="TEC_OPENEMS_RESULT="

def validate(r):
    if not isinstance(r,dict) or r.get("kind")!="wr42_te10":raise ValueError("expected wr42_te10")
    f=r.get("frequency_hz",24e9)
    if type(f) not in (float,int) or not math.isfinite(f) or not 20e9<=f<=26e9:raise ValueError("frequency must be 20..26 GHz")
    return {"kind":"wr42_te10","frequency_hz":float(f)}

def solve(r):
    r=validate(r)
    root=Path(os.environ.get("LAB_OPENEMS_DIR",str(ROOT))).resolve(strict=True)
    sys.path.insert(0,str(root/"python314"))
    dll=os.add_dll_directory(str(root/"openEMS"))
    os.environ["CSXCAD_INSTALL_PATH"]=str(root/"openEMS")
    import numpy as np
    import openEMS as package
    from openEMS import openEMS
    from CSXCAD import ContinuousStructure
    import tempfile
    a,b,length=10700.,4300.,50000.
    unit=1e-6
    f=r["frequency_hz"]
    c0=299792458.
    mesh_res=c0/26e9/unit/25
    fdtd=openEMS(NrTS=8000,EndCriteria=1e-5)
    fdtd.SetGaussExcite(23e9,3e9)
    fdtd.SetBoundaryCond([0,0,0,0,3,3])
    csx=ContinuousStructure()
    fdtd.SetCSX(csx)
    mesh=csx.GetGrid();mesh.SetDeltaUnit(unit)
    for axis,dim in (("x",a),("y",b),("z",length)):
        mesh.AddLine(axis,[0,dim])
    start=[0,0,10*mesh_res];stop=[a,b,15*mesh_res]
    mesh.AddLine("z",[start[2],stop[2]])
    p1=fdtd.AddRectWaveGuidePort(0,start,stop,"z",a*unit,b*unit,"TE10",1)
    start=[0,0,length-10*mesh_res];stop=[a,b,length-15*mesh_res]
    mesh.AddLine("z",[start[2],stop[2]])
    p2=fdtd.AddRectWaveGuidePort(1,start,stop,"z",a*unit,b*unit,"TE10")
    mesh.SmoothMeshLines("all",mesh_res,ratio=1.4)
    d=sys.argv[2]
    fdtd.Run(d,cleanup=False,numThreads=1)
    for p in (p1,p2):p.CalcPort(d,np.array([f]))
    s11=complex((p1.uf_ref/p1.uf_inc)[0])
    s21=complex((p2.uf_ref/p1.uf_inc)[0])
    z=complex((p1.uf_tot/p1.if_tot)[0])
    fc=c0/(2*a*unit)
    expected=376.730313668/math.sqrt(1-(fc/f)**2)
    rel=abs(z.real-expected)/expected
    ok=all(math.isfinite(v) for v in (abs(s11),abs(s21),z.real,z.imag,rel)) and rel<.12 and abs(s11)<.2 and .75<abs(s21)<1.25
    return {"ok":ok,"backend":"openEMS","version":package.__version__,"model":r,"cutoff_hz":fc,
        "s11_magnitude":abs(s11),"s21_magnitude":abs(s21),"impedance_real_ohm":z.real,"impedance_imag_ohm":z.imag,
        "analytic_impedance_ohm":expected,"relative_impedance_error":rel,"scope":"ideal PEC WR42 TE10 FDTD reference; not live circuit or RF device parity"}

def evaluate(r):
    r=validate(r)
    with tempfile.TemporaryDirectory(prefix="tec-openems-") as directory:
        p=subprocess.run(["py","-3.14","-B",str(Path(__file__).resolve()),"--worker",directory],input=json.dumps(r),
            capture_output=True,text=True,encoding="utf-8",errors="replace",timeout=180)
    rows=[s[len(MARKER):] for s in p.stdout.splitlines() if s.startswith(MARKER)]
    if p.returncode or len(rows)!=1:raise RuntimeError("openEMS failed: "+p.stderr[-3500:]+p.stdout[-1500:])
    return json.loads(rows[0])

if __name__=="__main__":
    if len(sys.argv)!=3 or sys.argv[1]!="--worker":raise SystemExit("Use lab_exchange.py model em REQUEST.json")
    print(MARKER+json.dumps(solve(json.load(sys.stdin)),allow_nan=False))

