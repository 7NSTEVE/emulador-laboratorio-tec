#!/usr/bin/env python3
"""Pruebas de integración de build/lab_cli.exe (presets 0..4, sonda, DMM, JSON, térmica)."""
import json
import os
import subprocess
import sys
import tempfile

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
CLI = os.path.join(ROOT, "build", "lab_cli.exe")

def run_cli(*args):
    cp = subprocess.run([CLI, *args], capture_output=True, text=True)
    if cp.returncode != 0:
        raise AssertionError(f"lab_cli fallo ({cp.returncode}): {cp.stdout}\n{cp.stderr}")
    return cp.stdout

def main():
    if not os.path.exists(CLI):
        raise SystemExit(f"Falta {CLI}")
    fails = 0
    def check(cond, msg):
        nonlocal fails
        if not cond:
            print("FAIL:", msg)
            fails += 1
        else:
            print("OK  :", msg)

    with tempfile.TemporaryDirectory() as td:
        def out_path(name): return os.path.join(td, name)

        # 1. H01: Separación estricta node_mid_v vs scope input (off/bnc/1x/10x)
        # Con sonda off: osciloscopio desconectado (0 V entrada/pantalla), nodo circuito 5.0 V (y 10.0 V a PSU=20V)
        oj10 = out_path("p0_off_10.json")
        run_cli("--preset", "0", "--probe", "off", "--dmm-probes", "off", "--psu-v", "10", "--out", oj10)
        d10 = json.loads(open(oj10, encoding="utf-8").read())
        check(abs(d10["circuit"]["node_mid_v"] - 5.0) < 1e-4 and d10["scope"]["ch1_connected"] is False and abs(d10["scope"]["ch1_input_dc"]) < 1e-9 and abs(d10["scope"]["ch1_dc"]) < 1e-9,
              f"H01 probe=off @10V: node={d10['circuit']['node_mid_v']:.6f}V, scope_in={d10['scope']['ch1_input_dc']:.6f}V (conn={d10['scope']['ch1_connected']})")

        oj20 = out_path("p0_off_20.json")
        run_cli("--preset", "0", "--probe", "off", "--dmm-probes", "off", "--psu-v", "20", "--out", oj20)
        d20 = json.loads(open(oj20, encoding="utf-8").read())
        check(abs(d20["circuit"]["node_mid_v"] - 10.0) < 1e-4 and d20["scope"]["ch1_connected"] is False and abs(d20["scope"]["ch1_dc"]) < 1e-9,
              f"H01 probe=off @20V: node={d20['circuit']['node_mid_v']:.6f}V, scope_in={d20['scope']['ch1_input_dc']:.6f}V")

        for pr, exp in (("bnc", 10.0 / 3.0), ("1x", 10.0 / 3.0), ("10x", 10.0 * (10.0/11.0) / (1.0 + 10.0/11.0))):
            oj = out_path(f"p0_{pr}.json")
            run_cli("--preset", "0", "--probe", pr, "--dmm-probes", "off", "--out", oj)
            d = json.loads(open(oj, encoding="utf-8").read())
            got = d["scope"]["ch1_dc"]
            check(d["scope"]["ch1_connected"] is True and abs(got - exp) < 1e-4, f"preset0 probe={pr} dmm=off: {got:.6f}V ~ {exp:.6f}V")

        # 2. Preset 0 con DMM conectado (10 MOhm carga paralela adicional!) + sonda 1x (1 MOhm)
        # Req = 1M || 1M || 10M = 10/21 MOhm -> V = 10 * (10/21)/(1 + 10/21) = 100/31 = 3.225806 V
        oj = out_path("p0_both.json")
        run_cli("--preset", "0", "--probe", "1x", "--dmm-probes", "on", "--out", oj)
        d = json.loads(open(oj, encoding="utf-8").read())
        check(abs(d["scope"]["ch1_dc"] - (100.0 / 31.0)) < 1e-4,
              f"preset0 probe=1x dmm=on (carga combinada): {d['scope']['ch1_dc']:.6f}V ~ 3.225806V")

        # 3. Screen 10x NO cambia carga física (a vdiv1=10V/div el ADC no satura y lee ~33.33 V mientras entrada queda en 3.333332 V)
        oj = out_path("p0_scr10.json")
        run_cli("--preset", "0", "--probe", "1x", "--screen-attn", "10", "--vdiv1", "10", "--dmm-probes", "off", "--out", oj)
        d = json.loads(open(oj, encoding="utf-8").read())
        check(abs(d["scope"]["ch1_dc"] - 10.0/3.0) < 1e-4 and abs(d["scope"]["ch1_displayed_dc"] - 100.0/3.0) < 1e-3 and abs(d["scope"]["ch1_mean"] - 100.0/3.0) < 0.5,
              f"screen_attn=10 multiplica lectura ({d['scope']['ch1_mean']:.4f}V) sin cambiar carga ({d['scope']['ch1_dc']:.6f}V)")

        # 4. Presets 1..4 corren limpios y generan diagnósticos coherentes
        for pid in (1, 2, 3, 4):
            oj = out_path(f"p{pid}.json")
            sj = out_path(f"s{pid}.json")
            run_cli("--preset", str(pid), "--out", oj, "--state-out", sj)
            d = json.loads(open(oj, encoding="utf-8").read())
            check(d["ok"] is True and len(d["scope"]["ch1_trace"]) > 10, f"preset {pid} ok + traza válida")
            # Roundtrip --state-in
            oj2 = out_path(f"p{pid}_rt.json")
            run_cli("--state-in", sj, "--out", oj2)
            d2 = json.loads(open(oj2, encoding="utf-8").read())
            check(abs(d2["scope"]["ch1_dc"] - d["scope"]["ch1_dc"]) < 1e-6, f"preset {pid} roundtrip JSON idéntico")

        # 5. Modo DCI (shunt real GDM-8341) en preset 4 (10 V, limite 100 mA, RL=10 Ohm)
        oj3 = out_path("p4_dci.json")
        run_cli("--preset", "4", "--dmm-mode", "DCI", "--out", oj3)
        d3 = json.loads(open(oj3, encoding="utf-8").read())
        check("A" in d3["dmm"]["unit"] or "mA" in d3["dmm"]["unit"], f"preset 4 DMM en corriente ({d3['dmm']['formatted']} {d3['dmm']['unit']})")

        # 6. H05: GPE-2323 dual canal (Independent, Series=20V, Parallel CV/CC)
        # Full-scale display does not imply a nominal 3.2 A setpoint (manual pp.45-46).
        ocap, scap = out_path("gpe_cap.json"), out_path("gpe_cap_state.json")
        run_cli("--preset", "0", "--psu-i", "3.2", "--psu-ch2-i", "3.01",
                "--out", ocap, "--state-out", scap)
        with open(ocap, encoding="utf-8") as fp: capped=json.load(fp)["psu"]
        with open(scap, encoding="utf-8") as fp: saved=json.load(fp)["psu"]
        check(capped["set_ilim"] == capped["ch2_set_ilim"] == saved["ilimit"] == saved["ch2_ilimit"] == 3.
              and capped["tec_unit_confirmed"] is False, "GPE-2323 3 A/channel: CLI and export")
        st_ind = {
            "preset_id": 0, "op_mode": 1,
            "psu": {"on": True, "ch1_on": True, "ch2_on": True, "mode": 0, "voltage": 10.0, "ilimit": 0.5, "ch2_voltage": 5.0, "ch2_ilimit": 0.5},
            "gen": {"on": False, "wave": "sine", "freq": 1000, "vpp": 5, "offset": 0, "phase": 0, "duty": 0.5, "load50": False},
            "scope": {"probe1": "off"}, "dmm": {"probe_r": "", "probe_b": ""},
            "comps": [
                {"id": "R1", "kind": "R", "a": "H:4:1", "b": "H:4:11", "nominal": 100.0, "actual": 100.0},
                {"id": "R2", "kind": "R", "a": "H:9:1", "b": "H:9:11", "nominal": 100.0, "actual": 100.0},
            ],
            "wires": [
                {"id": "W1", "a": "PSU_CH1_POS", "b": "H:0:1", "color": 0},
                {"id": "W2", "a": "PSU_CH1_NEG", "b": "H:0:11", "color": 1},
                {"id": "W3", "a": "PSU_CH2_POS", "b": "H:5:1", "color": 2},
                {"id": "W4", "a": "PSU_CH2_NEG", "b": "H:5:11", "color": 3},
            ],
        }
        s_ind_p = out_path("gpe_indep_in.json")
        o_ind_p = out_path("gpe_indep_out.json")
        open(s_ind_p, "w", encoding="utf-8").write(json.dumps(st_ind))
        run_cli("--state-in", s_ind_p, "--out", o_ind_p)
        gi = json.loads(open(o_ind_p, encoding="utf-8").read())["psu"]
        check(gi["provisional"] is False and abs(gi["vout"] - 10.0) < 0.02 and abs(gi["ch2_vout"] - 5.0) < 0.02,
              f"H05 GPE indep: CH1={gi['vout']:.3f}V CH2={gi['ch2_vout']:.3f}V")

        st_ser = dict(st_ind)
        st_ser["psu"] = {"on": True, "ch1_on": True, "ch2_on": True, "mode": 1, "voltage": 10.0, "ilimit": 0.5, "ch2_voltage": 10.0, "ch2_ilimit": 0.5}
        st_ser["comps"] = [{"id": "RL", "kind": "R", "a": "H:4:1", "b": "H:4:11", "nominal": 1000.0, "actual": 1000.0}]
        st_ser["wires"] = [
            {"id": "W1", "a": "PSU_CH1_POS", "b": "H:0:1", "color": 0},
            {"id": "W2", "a": "PSU_CH2_NEG", "b": "H:0:11", "color": 1},
        ]
        s_ser_p, o_ser_p = out_path("gpe_ser_in.json"), out_path("gpe_ser_out.json")
        open(s_ser_p, "w", encoding="utf-8").write(json.dumps(st_ser))
        run_cli("--state-in", s_ser_p, "--out", o_ser_p)
        gs = json.loads(open(o_ser_p, encoding="utf-8").read())["psu"]
        check(abs(gs["series_vout"] - 20.0) < 0.05, f"H05 GPE series 10V+10V = {gs['series_vout']:.4f}V")

        st_par = dict(st_ind)
        st_par["psu"] = {"on": True, "ch1_on": True, "ch2_on": True, "mode": 2, "voltage": 10.0, "ilimit": 0.5, "ch2_voltage": 10.0, "ch2_ilimit": 0.5}
        st_par["comps"] = [{"id": "RL", "kind": "R", "a": "H:4:1", "b": "H:4:11", "nominal": 12.0, "actual": 12.0}]
        st_par["wires"] = [
            {"id": "W1", "a": "PSU_CH1_POS", "b": "H:0:1", "color": 0},
            {"id": "W2", "a": "PSU_CH1_NEG", "b": "H:0:11", "color": 1},
        ]
        s_par_p, o_par_p = out_path("gpe_par_in.json"), out_path("gpe_par_out.json")
        open(s_par_p, "w", encoding="utf-8").write(json.dumps(st_par))
        run_cli("--state-in", s_par_p, "--out", o_par_p)
        gp = json.loads(open(o_par_p, encoding="utf-8").read())["psu"]
        check(gp["cc_mode"] is False and gp["vout"] > 9.9, f"H05 GPE parallel 0.83A<1A en CV: {gp['vout']:.4f}V")

        # 7. H07: GDS-1202B trigger real y detección de aliasing/Nyquist
        oj_tr = out_path("p3_trig.json")
        run_cli("--preset", "3", "--trig", "1.5", "--trig-slope", "0", "--out", oj_tr)
        dt1 = json.loads(open(oj_tr, encoding="utf-8").read())["scope"]
        check(dt1["triggered"] is True and dt1["record_length"] >= 400 and dt1["sample_rate_hz"] > 1000,
              f"H07 trigger flanco OK (pts={dt1['record_length']} fs={dt1['sample_rate_hz']:.1f}Hz)")
        oj_nt = out_path("p3_notrig.json")
        run_cli("--preset", "3", "--trig", "20.0", "--out", oj_nt)
        dt2 = json.loads(open(oj_nt, encoding="utf-8").read())["scope"]
        check(dt2["triggered"] is False, "H07 trigger fuera de rango marca triggered=false")
        oj_al = out_path("p3_alias.json")
        run_cli("--preset", "3", "--freq", "500000", "--sdiv", "0.001", "--out", oj_al)
        da = json.loads(open(oj_al, encoding="utf-8").read())["scope"]
        check(da["aliased"] is True, f"H07 aliasing detectado (f=500kHz vs nyquist={da['nyquist_hz']:.1f}Hz)")

    if fails:
        print(f"RESUMEN: {fails} fallo(s)")
        return 1
    print("RESUMEN: todas las pruebas lab_cli pasaron OK")
    return 0

if __name__ == "__main__":
    raise SystemExit(main())
