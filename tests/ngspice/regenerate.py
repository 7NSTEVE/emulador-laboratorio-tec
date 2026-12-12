#!/usr/bin/env python3
"""Regenerate the ngspice reference in a NEW folder (Python 3.9+)."""
import bisect, cmath, csv, hashlib, json, math, os, shutil, subprocess, sys, tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent

def sha(p):
    return hashlib.sha256(p.read_bytes()).hexdigest()

def insist(ok, why):
    if not ok: raise ValueError(why)

def write_csv(p, header, rows):
    with p.open('w', newline='', encoding='ascii') as fd:
        w=csv.writer(fd, lineterminator='\n')
        w.writerow(header)
        w.writerows(rows)

def run(exe, dst):
    dst.mkdir(exist_ok=False, parents=True)
    version = subprocess.run([str(exe),'-n','--version'], capture_output=True, check=True, timeout=20, text=True)
    meta={'ngspice':next(line.strip() for line in version.stdout.splitlines() if 'ngspice-' in line),
          'ngspice_sha256':sha(exe), 'runs':{}, 'tables':{}}
    ac=[]
    for kind in ('step','ac_1x','ac_10x'):
        source=ROOT/('rc_'+kind+'.cir')
        raw='step.dat' if kind=='step' else 'ac.dat'
        with tempfile.TemporaryDirectory() as tmp:
            work=Path(tmp)
            shutil.copyfile(source,work/source.name)
            args=['-n','-b',source.name]
            proc=subprocess.run([str(exe)]+args,cwd=tmp,capture_output=True,timeout=30,check=True,
                                env={**os.environ,'LC_ALL':'C','OMP_NUM_THREADS':'1'})
            log=(proc.stdout+proc.stderr).decode('utf-8','replace')
            insist('error' not in log.lower() and 'aborted' not in log.lower(),log)
            (dst/(kind+'.log')).write_bytes(log.encode('utf8'))
            p=work/raw
            a=[list(map(float,line.split())) for line in p.read_text('ascii').splitlines() if line.strip()]
            insist(a and all(len(r)==(2 if kind=='step' else 7) and all(map(math.isfinite,r)) for r in a),kind)
            stats=meta['runs'][kind]={'source_sha256':sha(source),'cmd':['ngspice']+args,
                                      'raw_sha256':sha(p),'raw_rows':len(a)}
            if kind=='step':
                t,v=zip(*a)
                insist(t[0]==0 and t[-1]>=.5-1e-12 and all(u<w for u,w in zip(t,t[1:])), 'bad time')
                def interp(x):
                    j=min(max(1,bisect.bisect_left(t,x)),len(t)-1)
                    return v[j-1]+(x-t[j-1])/(t[j]-t[j-1])*(v[j]-v[j-1])
                pairs=[(i/2000,interp(i/2000)) for i in range(1001)]
                err=max(abs(y+5*math.expm1(-x/.1)) for x,y in pairs)
                insist(err <= 1e-6,'reference > 1 uV')
                stats['max_error_analytic_v']=err
                write_csv(dst/'step.csv',['t_s','v_ngspice'],pairs)
            else:
                probe=kind.split('_')[-1]
                insist([r[0] for r in a]==list(range(2500,30001,2500)),'frequency grid')
                for f,ar,ai,br,bi,dr,di in a:
                    vin=complex(ar,ai); vc=complex(br,bi); delta=complex(dr,di)
                    insist(abs(vin-vc-delta)<1e-10,'branch consistency')
                    ac.append([int(f),probe,2*abs(vin),2*abs(vc),2*abs(delta),math.degrees(cmath.phase(vc/vin))])
    write_csv(dst/'ac.csv',['hz','probe2','ch1_vpp','ch2_vpp','math_vpp','phase_21_deg'],ac)
    for p in sorted(dst.iterdir()): meta['tables'][p.name]=sha(p)
    (dst/'source.json').write_text(json.dumps(meta,indent=2)+'\n',encoding='ascii')
    print(json.dumps(meta,indent=2))

if __name__=='__main__':
    if len(sys.argv)!=3: sys.exit('python regenerate.py /path/to/ngspice new_directory')
    run(Path(sys.argv[1]).resolve(strict=True),Path(sys.argv[2]).resolve())

