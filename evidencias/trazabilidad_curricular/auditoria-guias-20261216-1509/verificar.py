"""Comprobación de solo lectura. No ejecuta el laboratorio, Excel ni simuladores."""
from pathlib import Path
import csv, json, hashlib, statistics as st, math as m, re, sys
EV=Path(__file__).resolve().parent.parent
ROOT=EV.parents[1]
inputs={}
data={}
checks={}
def read(path):
    path=Path(path)
    raw=path.read_bytes()
    inputs[str(path.relative_to(ROOT))]={'bytes':len(raw),'sha256':hashlib.sha256(raw).hexdigest()}
    return raw
def check(k,ok):
    if k in checks: raise ValueError(k)
    checks[k]=bool(ok)
def csvrows(name):
    lines=read(EV/(name+'.csv')).decode('utf-8-sig').splitlines()
    rows=list(csv.DictReader(q for q in lines if not q.startswith('#')))
    if not rows or any(None in r or None in r.values() for r in rows): raise ValueError('Tabla dañada: '+name)
    return rows
def col(rows,k):
    x=[float(r[k]) for r in rows]
    if not all(map(m.isfinite,x)): raise ValueError('Valor no finito: '+k)
    return x
def pp(x): return max(x)-min(x)
def grid(t):
    dt=[b-a for a,b in zip(t,t[1:])]
    if not dt or min(dt)<=0 or pp(dt)>1.e-11: raise ValueError('Malla irregular')
    return st.fmean(dt)
def freq(t,y):
    periods=[]
    for d in (1,-1):
        # Histéresis para no contar como ciclos los rebotes de un código ADC en cero.
        ts=[]
        armed=False
        level=pp(y)*.15
        for a,b,v,w in zip(t,t[1:],y,y[1:]):
            if d*v < -level: armed=True
            if armed and d*v<=0<d*w:
                ts.append(a-v*(b-a)/(w-v))
                armed=False
        periods.extend(b-a for a,b in zip(ts,ts[1:]))
    return 1/st.median(periods)
def phase(t,y,f):
    wt=[2*m.pi*f*u for u in t]
    return m.degrees(m.atan2(m.fsum(m.cos(a)*v for a,v in zip(wt,y)),m.fsum(m.sin(a)*v for a,v in zip(wt,y))))
def sig(name):
    rows=csvrows(name)
    t,x=col(rows,'time_s'),col(rows,'ch1_V')
    dt=grid(t)
    data[name]={'n':len(t),'dt_s':dt,'cobertura_s':dt*len(t),'Vpp1':pp(x)}
    return rows,t,x,data[name]
def cmp(x,y):
    if len(x)!=len(y): raise ValueError('Cantidades de muestras distintas')
    return max(abs(a-b) for a,b in zip(x,y))
for n in (7,8,10):
    read(ROOT/'Instructivos'/f'Laboratorio_{n}.pdf')
for tag,target,angle in [('ch1',None,None),('400mV',.4,0),('800mV',.8,180)]:
    rows,t,x,s=sig('lab7_live3d_fig1_'+tag)
    s['freq1_Hz']=freq(t,x)
    s['error_CH1_pct']=(pp(x)-10)*10
    check('7A '+tag+' frecuencia (±1%)',abs(s['freq1_Hz']-1000)<10)
    if target is None:
        check('7A CH2 inactivo',all(r['ch2_V']=='' for r in rows))
        check('7A §5.3 CH1 10±0.10 Vpp',abs(pp(x)-10)<=.1)
    else:
        y=col(rows,'ch2_V')
        phi=m.remainder(phase(t,y,1000)-phase(t,x,1000),360)
        s.update(Vpp2=pp(y),delta_fase_grados=phi)
        check('7A '+tag+' amplitud/fase (±2% y ±5°)',abs(pp(y)-target)<.02*target and abs(m.remainder(phi-angle,360))<5)
rows,t,x,s=sig('lab7_live3d_fig2_xy')
y=col(rows,'ch2_V')
v=[1.05*a+b for a,b in zip(x,y)]
s.update(Vpp2=pp(y),Vpp_generador_inferido=pp(v),Hz_inferido=freq(t,v),punto_V_XY=min(zip(x,y)),pico_diodo_mA_inferido=-min(x))
check('7B fuente inferida con R1=1kΩ y Rs=50Ω (±2%)',abs(pp(v)-20)<.4 and abs(s['Hz_inferido']-100)<2)
check('7B ramas directa e inversa',any(a<-8 and -.9<b<-.45 for a,b in zip(x,y)) and any(abs(a)<=3*5/128 and b>8.5 for a,b in zip(x,y)))
for i,letter,sign,target in [(1,'A',-1,20),(2,'B',1,10)]:
    live='lab8_live3d_fig%d_math'%i
    for name in (live,'lab8_part'+letter+'_math'):
        rows,t,x,s=sig(name)
        y,z=col(rows,'ch2_V'),col(rows,'math_V')
        err=cmp(z,[a+sign*b for a,b in zip(x,y)])
        s.update(Vpp2=pp(y),VppM=pp(z),error_max_Math_V=err,freq1_Hz=freq(t,x),delta_fase_grados=m.remainder(phase(t,y,10000)-phase(t,x,10000),360))
        check(name+' identidad Math y frecuencia',err<1.e-6 and abs(s['freq1_Hz']-10000)<100)
        if name==live:
            check(name+' amplitud CH1 (±2%)',abs(pp(x)-target)<=.02*target)
            check(name+' dos períodos nominales',s['cobertura_s']>=.0002-1.e-12)
            qt=ROOT/'build/test-results/ui-fit'/('lab-p8'+letter.lower()+'-scope.csv')
            check(name+' bytes de captura Qt idénticos',qt.is_file() and read(qt)==read(EV/(live+'.csv')))
rows,t,x,s=sig('lab10_live3d_ref_compare')
baseline=csvrows('lab10_rl_comparison')
s['Hz_ch1']=freq(t,x)
for load,key in [('1k','ref1_V'),('5k','ch2_V')]:
    z=col(rows,key)
    delta=cmp(z,col(baseline,'vl_'+load+'_V_ADC'))
    s[load]={'Vpp_ADC':pp(z),'media_V_todas':st.fmean(z),'media_V_sin_primera':st.fmean(z[1:]),'diferencia_V_max_con_fixture_ADC':delta,'Vpp_preADC_fixture':pp(col(baseline,'vl_'+load+'_V_fisico'))}
    s[load]['n_diferentes_ADC']=sum(a!=b for a,b in zip(z,col(baseline,'vl_'+load+'_V_ADC')))
    check('10 '+load+' malla y VL en ±1 código ADC de 62,5 mV',cmp(t,col(baseline,'time_'+load+'_s'))<1.e-9 and delta<=2*8/256+1.e-9)
s['delta_Vg_ADC_V_max']=cmp(x,col(baseline,'vg_5k_V_ADC'))
check('10 Vg 5k vs CSV del banco',s['delta_Vg_ADC_V_max']<1.e-9)
j=json.loads(read(EV/'el2110_empty_bench_results.json'))
data['pruebas_por_guia']={k:sum(r['guide'].endswith(f'_{k}.pdf') for r in j['rows']) for k in (7,8,10)}
branches=csvrows('lab10_branch_currents')
data['corrientes_mA']={}
for ohm in (1000,5000):
    for q in ('Ig AAC','Ic ADC','IL ADC'):
        group=[r for r in branches if r['quantity']==q and int(r['rl_ohm'])==ohm]
        times=col(group,'time_s')
        grid(times)
        current=col(group,'i_shunt_A')
        value=1000*(st.pstdev(current) if q.startswith('Ig') else st.fmean(current))
        tag=q+' RL='+str(ohm//1000)+'k'
        expected,=[r['obtained'] for r in j['rows'] if r['guide'].endswith('_10.pdf') and r['inciso'].endswith(tag)]
        data['corrientes_mA'][tag]={'n':len(current),'t_s':[times[0],times[-1]],'calculado':value,'GDM':expected}
        check('10 '+tag+' vs redondeo GDM',abs(value-expected)<(.0005001 if q.startswith('IL') else .0050001))
check('10 corrientes sin grupos omitidos',len(branches)==sum(k['n'] for k in data['corrientes_mA'].values()))
nom=json.loads(read(EV/'lab10_nominal_solver_comparison.json'))
data['nominal']={}
check('10 dos cargas',sorted(r['rl_ohm'] for r in nom['cases'])==[1000,5000])
for r in nom['cases']:
    mna,ng=r['mna'],r['ngspice']
    a,b=mna['vl_raw_mean_v'],ng['vl_raw_mean_v']
    data['nominal'][r['rl_ohm']]={'MNA_V':a,'ngspice_V':b,'delta_mV':1000*abs(a-b),'pct_sobre_ngspice':100*abs(a-b)/abs(b),'delta_max_puntual_mV_reportado':1000*r['aligned_delta']['max_abs_vl_v']}
    check('10 ngspice '+str(r['rl_ohm'])+' ficha comparable y sin fallback',r['same_nominal_input_except_solver'] and not r['fallback_used'] and r['ngspice_active']=='ngspice-47' and r['status']=='COMPARABLE' and not r['solver_error'] and mna['count']>0 and all(mna[k]==ng[k] for k in ('count','first_s','last_s')))
doc=read(ROOT/'docs/MATRIZ_TRAZABILIDAD_CURRICULAR.md').decode('utf-8-sig')
outdated=[]
for png in sorted(EV.glob('lab*.png')):read(png)
for f in ('build/test-results/ui-fit/lab-p8a-scope.png','build/test-results/ui-fit/lab-p8b-scope.png','build/test-results/ui-fit/ui_test_report.json','tests/el2110_empty_bench_guides_tests.cpp','tests/test_lab3d_scope_ref_and_guides.py','src/lab_3d/ScreenRenderer.cpp','src/lab_3d/main.cpp','src/electronics/tec_labs_catalog.cpp'):
    if (ROOT/f).is_file():read(ROOT/f)
for filename,n,sha in re.findall(r'\|\s*' + chr(96) + r'([^/\s|]+)' + chr(96) + r'\s*\|\s*([\d,]+)\s*\|\s*' + chr(96) + r'([0-9A-Fa-f]{64})'+chr(96),doc):
    key=str((EV/filename).relative_to(ROOT))
    if key in inputs and (int(n.replace(',',''))!=inputs[key]['bytes'] or sha.lower()!=inputs[key]['sha256']):outdated.append(filename)
data['huellas_desactualizadas_en_matriz']=outdated
result={'alcance':'Lectura de CSV/JSON sin validar píxeles, uso manual ni hardware. Tolerancias de diagnóstico, no nota curricular.','datos':data,'controles':checks,'no_superados':[k for k,b in checks.items() if not b],'insumos':inputs}
print(json.dumps(result,ensure_ascii=False,indent=2,allow_nan=False))
if '--estricto' in sys.argv and result['no_superados']:sys.exit(1)
