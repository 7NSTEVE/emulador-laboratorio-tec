#!/usr/bin/env python3
"""Compare C++23 CLI to independent ngspice data, no native dependency."""
from pathlib import Path
import argparse, cmath, csv, hashlib, json, math, statistics, subprocess, tempfile

HERE=Path(__file__).resolve().parent
LIMITS={'engine_vpp_relative':.0045,'engine_phase_deg':.30,
        'shown_vpp_v':.085,'shown_phase_deg':.50,
        'step_all_v':.05,'step_tau_and_5tau_v':.01,'ngspice_analytical_step_v':1e-6}
def require(ok,why):
    if not ok: raise ValueError(why)
def numeric(x):
    y=float(x); require(math.isfinite(y),'nonfinite input'); return y
def sha(p): return hashlib.sha256(p.read_bytes()).hexdigest()
def read(p):
    with p.open(encoding='utf-8-sig',newline='') as fp: return list(csv.DictReader(fp))
def run(exe,args,folder):
    p=subprocess.run([str(exe),*map(str,args)],cwd=folder,timeout=60,capture_output=True)
    require(p.returncode==0,f'{exe.name}: {p.stderr[-500:]!r}')
def fit(data,basis):
    mean=statistics.fmean(data)
    return 4*sum((v-mean)*b for v,b in zip(data,basis))/len(data) # Vpp complex
def compare_ac(cli,tmp,r):
    f=int(r['hz']); probe=r['probe2']
    st={'preset_id':10,'gen':{'freq':f,'vpp':4,'wave':'sine','offset':0},
        'scope':{'sdiv':.2/f,'probe1':'1x','probe2':probe,'screen_attn2':10 if probe=='10x' else 1,
                 'vdiv1':1,'vdiv2':1,'math_vdiv':1}}
    src=tmp/'in.json'; dst=tmp/'out.json'; samples=tmp/'samples.csv'
    src.write_text(json.dumps(st),encoding='ascii')
    run(cli,['--state-in',src,'--samples-out',samples,'--out',dst],tmp)
    scope=json.loads(dst.read_bytes())['scope']
    rows=read(samples)
    t,a,b=([numeric(row[key]) for row in rows] for key in ('t_s','before_ch1_v','before_ch2_v'))
    require(len(t)==scope['record_length'] and len(t)>=16 and all(x<y for x,y in zip(t,t[1:])),'time grid')
    require(abs(f*(t[-1]+t[1]-2*t[0])-2)<.0015,'expected two periods')
    basis=[cmath.exp(-2j*math.pi*f*x) for x in t]
    z1=fit(a,basis); z2=fit(b,basis)
    raw=[abs(z1),abs(z2),abs(z1-z2)]
    raw_p=math.degrees(cmath.phase(z2/z1))
    keys=['ch1_vpp','ch2_vpp','math_vpp']
    ref=[numeric(r[k]) for k in keys]; ref_p=numeric(r['phase_21_deg'])
    shown=[numeric(scope[k]) for k in keys]; shown_p=numeric(scope['phase_21_deg'])
    errors={'engine_vpp_relative':max(abs(x/y-1) for x,y in zip(raw,ref)),
            'engine_phase_deg':abs(raw_p-ref_p),'shown_vpp_v':max(abs(x-y) for x,y in zip(shown,ref)),
            'shown_phase_deg':abs(shown_p-ref_p)}
    return dict(hz=f,probe2=probe,n=len(t),ngspice_vpp=ref,engine_vpp=raw,shown_vpp=shown,
                ngspice_deg=ref_p,engine_deg=raw_p,shown_deg=shown_p,errors=errors,
                samples_sha256=sha(samples),passed=all(v<=LIMITS[k] for k,v in errors.items()))
def compare_step(exe,tmp,ref):
    p=tmp/'step_engine.csv'
    run(exe,['--rc-step-csv',p],tmp)
    rows=read(p)
    require(len(rows)==len(ref)==1001, 'need 1001 time-aligned samples')
    data=[]
    for i,(u,r) in enumerate(zip(rows,ref)):
        t,x=numeric(u['t_s']),numeric(u['vc_v'])
        require(abs(t-i/2000)<1e-10 and abs(t-numeric(r['t_s']))<1e-10,'time axis changed')
        y=numeric(r['v_ngspice']); exact=-5*math.expm1(-10*t)
        require(abs(y-exact)<=LIMITS['ngspice_analytical_step_v'],'ngspice vs analytical')
        data.append(dict(t_s=t,engine_v=x,ngspice_v=y,analytic_v=exact,error_v=x-y))
    worst=max(data,key=lambda d:abs(d['error_v']))
    ok=(abs(worst['error_v'])<=LIMITS['step_all_v'] and
        max(abs(data[i]['error_v']) for i in (200,1000))<=LIMITS['step_tau_and_5tau_v'])
    return dict(n=len(data),worst=worst,checkpoints=[data[i] for i in (0,200,1000)],
                rms_v=math.sqrt(statistics.fmean(d['error_v']**2 for d in data)),
                samples_sha256=sha(p),passed=ok)
def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('build',type=Path)
    ap.add_argument('report',type=Path)
    ap.add_argument('--reference',type=Path,default=HERE/'reference')
    ap.add_argument('--ac-only',action='store_true',help='diagnostic; does NOT validate step')
    opt=ap.parse_args()
    manifest=json.loads((opt.reference/'source.json').read_bytes())
    for name in ('step','ac_1x','ac_10x'):
        require(sha(HERE/('rc_'+name+'.cir'))==manifest['runs'][name]['source_sha256'],'changed netlist')
    for name in ('step.csv','ac.csv'):
        require(sha(opt.reference/name)==manifest['tables'][name],'changed reference')
    def binary(name):
        b=opt.build.resolve()/name
        if not b.exists(): b=b.with_suffix('.exe')
        return b.resolve(strict=True)
    cli=binary('lab_cli')
    res=dict(limits=LIMITS,ngspice=manifest['ngspice'],lab_cli_sha256=sha(cli),ac=[],step=None)
    rows=read(opt.reference/'ac.csv')
    require(sorted((int(r['hz']),r['probe2']) for r in rows)==
            [(f,p) for f in range(2500,30001,2500) for p in ('10x','1x')],'AC grid')
    # Compare the entire pair of AC sweeps, not only the original ten cases.
    for r in rows:
        with tempfile.TemporaryDirectory() as tmp: item=compare_ac(cli,Path(tmp),r)
        res['ac'].append(item)
        print('AC',item['hz'],item['probe2'],item['passed'],item['errors'])
    if not opt.ac_only:
        exe=binary('engine_tests')
        res['engine_tests_sha256']=sha(exe)
        with tempfile.TemporaryDirectory() as tmp: res['step']=compare_step(exe,Path(tmp),read(opt.reference/'step.csv'))
        print('step',res['step'])
    res['complete']=not opt.ac_only
    res['passed']=all(a['passed'] for a in res['ac']) and res['complete'] and res['step']['passed']
    opt.report.write_text(json.dumps(res,indent=2,allow_nan=False)+'\n',encoding='ascii')
    print('PASS' if res['passed'] else 'PARTIAL' if opt.ac_only else 'FAIL')
    if not res['passed']: raise SystemExit(2 if opt.ac_only else 1)
if __name__=='__main__': main()

