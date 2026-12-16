#!/usr/bin/env python3
"""Independent steady-state phasor and thermistor checks for native lab_cli.
No JS, ngspice, NumPy, files from students, or C++ formulas are imported.
Run: python tests/test_rc_ntc.py build/lab_cli.exe [path/to/report.json]
"""
import cmath
import csv
import json
import math
import statistics
import subprocess
import sys
import tempfile
from pathlib import Path


def reference(f, vpp, second_probe):
    """Continuous steady-state solution. Phasors use peak-to-peak scaling."""
    jw = 2j * math.pi * f
    y1 = 1/1e6 + jw * 46e-12
    y2 = y1 if second_probe == "1x" else 1/1e7 + jw * 10e-12
    zc = 2 + 1/(jw * 10e-9)  # series ESR
    shunt = 1/(y2 + 1/zc)
    zin = 1/(y1 + 1/(1000 + shunt))
    vin = vpp * zin/(50 + zin)
    vc = vin * shunt/(1000 + shunt)
    return vin, vc, vin-vc


def fit(trace, time, f):
    """Project complete cycles; also quantify distortion + residual noise."""
    basis = [cmath.exp(2j*math.pi*f*t) for t in time]
    mean = statistics.fmean(trace)
    coeff = 2*sum((v-mean)*z.conjugate() for v,z in zip(trace,basis))/len(trace)
    residual = math.sqrt(statistics.fmean((v-mean-(coeff*z).real)**2 for v,z in zip(trace,basis)))
    return 2*coeff, residual/(abs(coeff)/math.sqrt(2))


def run(cli, folder, state):
    folder = Path(folder)
    src, dst, samples = (folder/k for k in ("in.json","out.json","samples.csv"))
    src.write_text(json.dumps(state), encoding="ascii")
    subprocess.run([str(cli),"--state-in",str(src),"--samples-out",str(samples),"--out",str(dst)],
                   check=True,capture_output=True)
    with samples.open(encoding="ascii",newline="") as fp:
        data = list(csv.DictReader(fp))
    return json.loads(dst.read_bytes()), data


def rc_case(cli, folder, f, probe, vpp):
    # Exactly two periods in ten divisions. Do not use the engine's frequency
    # estimator or the shortened JSON traces as an independent time base.
    vd = vpp/4
    st = {"preset_id":10,"gen":{"freq":f,"vpp":vpp},
          "scope":{"sdiv":.2/f,"probe2":probe,"screen_attn2":10 if probe=="10x" else 1,
                   "vdiv1":vd,"vdiv2":vd,"math_vdiv":vd}}
    out, rows = run(cli,folder,st)
    scope = out["scope"]
    def values(k):
        return [float(d[k]) for d in rows]
    t, av, bv, a, b, m = [values(k) for k in
        ("t_s","before_ch1_v","before_ch2_v","ch1_v","ch2_v","math_v")]
    assert len(t) == scope["record_length"]
    assert abs(f*(t[-1]+t[1])-2) < .0015
    assert max(abs(x-y-z) for x,y,z in zip(a,b,m)) < 1e-8
    expected = reference(f,vpp,probe)
    raw = [fit(tr,t,f) for tr in (av,bv,[x-y for x,y in zip(av,bv)])]
    adc = [fit(tr,t,f) for tr in (a,b,m)]
    vpp_shown = [scope[i+"_vpp"] for i in ("ch1","ch2","math")]
    expected_deg = math.degrees(cmath.phase(expected[1]/expected[0]))
    phase = lambda fits: math.degrees(cmath.phase(fits[1][0]/fits[0][0]))
    record = dict(hz=f,source_vpp=vpp,probe2=probe,n=len(t),expected_vpp=list(map(abs,expected)),
                  measured_vpp=vpp_shown,expected_deg=expected_deg,measured_deg=scope["phase_21_deg"],
                  engine_fit_deg=phase(raw),adc_fit_deg=phase(adc),
                  engine_fit_vpp=[abs(c) for c,r in raw],adc_fit_vpp=[abs(c) for c,r in adc],
                  engine_residual_relative=[r for c,r in raw],adc_residual_relative=[r for c,r in adc])
    print(f"RC f={f:5d} Hz, {vpp:g} Vpp, CH2={probe}: shown {vpp_shown}; phase {record['measured_deg']} vs {expected_deg:.3f}")
    for (c,r), (d,n), ideal, shown in zip(raw,adc,expected,vpp_shown):
        assert abs(abs(c/ideal)-1) < .0045, record
        assert abs(abs(d/ideal)-1) < .008, record
        # Absolute residual floor of two independent 8-bit ADCs, in V.
        # Use volts here: subtracting nearly identical waves shrinks the
        # fundamental but not the quantization error.
        assert r < .002 and n*abs(d)/(2*math.sqrt(2)) < .018*vd, record
        assert abs(shown-abs(ideal)) < .085*vd, record  # two-channel, 8-bit peak-to-peak
    assert abs(phase(raw)-expected_deg) < .3, record
    assert abs(phase(adc)-expected_deg) < .4, record
    assert scope["phase_21_deg"] is not None and abs(scope["phase_21_deg"]-expected_deg)<.5,record
    assert abs(scope["ch1_freq"]/f-1)<.025, record
    return record


def ntc_case(cli, folder, temp):
    # R25 and B are illustrative parameters, not a commercial part calibration.
    sensor = 10000*math.exp(3950*(1/(273.15+temp)-1/298.15))
    bottom = 1/(1/sensor + 1/1e7)
    ref = 5*bottom/(.05+10000+bottom)
    y,_ = run(cli,folder,{"preset_id":11,"sensor_c":temp})
    reading = y["dmm"]["value"]
    record = dict(temp_C=temp,ntc_Ohm=sensor,loaded_V=ref,dmm_V=reading)
    print(f"NTC {temp:3d} C: expected {ref:.6f} V, DMM {reading:.4f} V")
    assert abs(y["diagnostics"][1]["ntc_ohms"]-sensor)<.001,record
    assert abs(reading-ref)<.00011,record
    return record


def math_contract(cli, folder):
    """Both exports and the displayed quantity use one physical dimension."""
    root = Path(folder)
    src, result, raw, display = [root/k for k in ("math.json","result.json","adc.csv","display.csv")]
    state = {"preset_id":10, "scope":{"cursors_on":True,"cursor_source":"MATH",
                                      "cy1_div":-2,"cy2_div":3,"math_vdiv":.125}}
    for mode, dim, delta in ((3,"V2",.625),(0,None,None),(2,"V",.625),(1,"V",.625)):
        src.write_text(json.dumps(state),encoding="ascii")
        subprocess.run([str(cli),"--state-in",str(src),"--math",str(mode),
                        "--samples-out",str(raw),"--export-csv",str(display),"--out",str(result)],
                       check=True,capture_output=True)
        scope=json.loads(result.read_bytes())["scope"]
        assert scope["math_mode"]==mode and bool(scope["math_trace"])==bool(mode)
        assert scope["math_unit"]==dim and scope["cursor_unit"]==dim
        assert scope["cursor_source"]=="MATH" and scope["cursor_delta"]==delta
        assert scope["cursor_dv"]==(None if mode==3 else delta)
        assert scope["cursor_status"]==("valid" if mode else "math_off")
        assert (scope["cy1_div"],scope["cy2_div"])==(-2,3)
        if mode==3:
            # For phase-shifted sinusoids with zero DC, the 2f peak-to-peak
            # product is (Vpp1/2)*(Vpp2/2), independent of their phase.
            vin, vc, _ = reference(10000,4,"1x")
            assert math.isclose(scope["math_vpp"], abs(vin)*abs(vc)/4,rel_tol=.035)
        if mode==0:
            assert scope["math_trace"]==[] and scope["math_rms"] is None and scope["math_vpp"] is None
        def records(path):
            with path.open(encoding="utf-8",newline="") as fp:
                return list(csv.DictReader(line for line in fp if not line.startswith("#")))
        before,shown=records(raw), records(display)
        assert len(before)==len(shown)==scope["record_length"] and shown
        key="math_V2" if mode==3 else "math_V"
        assert key in shown[0] and key.lower() in before[0]
        for a,b in zip(before,shown):
            assert a[key.lower()]==b[key]
            if not mode:
                assert b[key]==""
            else:
                x,y = float(b["ch1_V"]),float(b["ch2_V"])
                expected={3:x*y,2:x+y,1:x-y}[mode]
                assert math.isclose(float(b[key]),expected,rel_tol=1e-11,abs_tol=1e-12)
    state["scope"].update(math_mode=3, ch2_current_probe=True)
    mixed,rows=run(cli,folder,state)
    sc=mixed["scope"]
    assert sc["cursor_status"]=="unsupported_probe_unit" and sc["math_unit"] is None
    assert not sc["math_trace"] and sc["math_rms"] is None and sc["math_span"] is None
    assert rows and all(not r["math_v2"] and not r["before_ch2_v"] and not r["ch2_v"] for r in rows)
    scope,rows=run(cli,folder,{"preset_id":10,"scope":{"probe2":"off","math_mode":3}})
    assert rows and scope["scope"]["math_unit"] is None and not scope["scope"]["math_trace"]
    assert all(r["math_v2"]==r["ch2_v"]==r["before_ch2_v"]=="" and r["ch1_v"] for r in rows)


def main():
    cli = Path(sys.argv[1]).resolve()
    with tempfile.TemporaryDirectory() as folder:
        math_contract(cli,folder)
        rc = [rc_case(cli,folder,f,probe,4) for f in (2500,5000,10000,20000,30000)
              for probe in ("1x","10x")]
        rc.append(rc_case(cli,folder,10000,"1x",20))
        ntc = [ntc_case(cli,folder,t) for t in (-20,0,25,50,80)]
    if len(sys.argv)>2:
        Path(sys.argv[2]).write_text(json.dumps({"rc":rc,"ntc":ntc},indent=2),encoding="ascii")
    print("RC / NTC: 11 + 5 independent reference cases passed.")


if __name__ == "__main__":
    main()
