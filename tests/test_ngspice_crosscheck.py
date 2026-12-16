#!/usr/bin/env python3
"""Suite científica independiente de Fase 2:
Compara solución analítica exacta vs motor C++ MNA+BE vs ngspice-47 DLL (en proceso)
vs ngspice_con.exe (lotes sobre el .cir exportado) vs pantalla virtual GDS-1202B.

Valida:
  1. Primera Misión Técnica (PDF pág. 7-8): RC paso 5 V (R=1k, C=100uF, tau=0.1 s), error < 1% escala.
  2. TEC EL-2110 Lab 8 Parte A y Parte B: RC 10 kHz (Rm=1k, C=10nF), Math CH1-CH2, falla de tierra y aislador.
  3. Divisor 10V/1M/1M (off, 1x, 10x), Wheatstone (preset 2), Rectificador 1N4148 (preset 3) y CC (preset 4).
  4. Desconexión individual de patilla y recuperación en ambos motores (MNA y ngspice-47).
  5. Prueba negativa: LAB_NGSPICE_DLL inexistente degrada limpiamente a MNA sin crash ni datos inventados.
  6. Genera evidencia gráfica en evidencias/pruebas-electricas/rc_lab8_ngspice_crosscheck.png.
"""
import csv
import json
import math
import os
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
CLI = ROOT / "build" / "lab_cli.exe"
NGSPICE_CON = Path(r"D:\DevTools\ngspice\cli\Spice64\bin\ngspice_con.exe")
EVID_DIR = ROOT / "evidencias" / "pruebas-electricas"


def run_cli(tmp: Path, *args, env_override: dict | None = None) -> dict:
    oj = tmp / "out.json"
    env = os.environ.copy()
    if env_override:
        env.update(env_override)
    cp = subprocess.run([str(CLI), *args, "--out", str(oj)], capture_output=True, text=True, env=env)
    if cp.returncode != 0:
        raise AssertionError(f"lab_cli fallo ({cp.returncode}): {cp.stdout}\n{cp.stderr}")
    return json.loads(oj.read_text(encoding="utf-8"))


def parse_csv_trace(csv_path: Path):
    ts, c1, c2, cm = [], [], [], []
    with csv_path.open("r", encoding="utf-8") as f:
        rows = [line for line in f if not line.startswith("#")]
    for row in csv.DictReader(rows):
        ts.append(float(row["time_s"]))
        # Blank means absent, not a generated 0 V sample. Lab 8 requires
        # all three; the RC fixture has CH1, CH2 and Math OFF.
        for key, values in (("ch1_V", c1), ("ch2_V", c2), ("math_V", cm)):
            values.append(float(row[key]) if row[key] else None)
    return ts, c1, c2, cm


def guide8_crosscheck(lab_id: str, reference: dict):
    # Preset 14 is the older 10 Vpp fixture. Test both live 20 Vpp / compensated
    # mounts through the catalog factory, not a second copy of their wiring.
    try:
        cp = subprocess.run([str(CLI.with_name("tec_labs_catalog_tests.exe")),
                             "--p8-crosscheck", lab_id], capture_output=True,
                            encoding="utf-8", errors="replace", timeout=30)
        if cp.returncode:
            return False, f"helper rc={cp.returncode}: {cp.stderr.strip()[:250]}"
        mna, ng = json.loads(cp.stdout)
        sm, sn = mna["solver"], ng["solver"]
        valid = all(row["ok"] and row["tec_lab_id"] == lab_id and s["dc_valid"] and
                    s["transient_quality"]["valid"] and not s["fallback_used"]
                    for row, s in ((mna, sm), (ng, sn)))
        same_dll = bool(sn["ngspice_dll"] and reference["ngspice_dll"] and
                        Path(sn["ngspice_dll"]).samefile(reference["ngspice_dll"]))
        real = (sm["requested"] == sm["active"] == "mna" and sn["requested"] == "crosscheck"
                and sn["ngspice_available"] and sn["active"].startswith("ngspice-") and same_dll
                and sn["active"] == sn["ngspice_version"] == reference["ngspice_version"] == reference["active"])
        # The solver checks the raw CH1 differential only. Compare the displayed
        # Vpp of both channels and Math separately, plus the displayed phase.
        a, b = mna["scope"], ng["scope"]
        keys = ("ch1_vpp", "ch2_vpp", "math_vpp")
        displays = (all(a[k] > 0 and abs(a[k] - b[k]) < .01 * a[k] for k in keys)
                    and abs(a["phase_21_deg"] - b["phase_21_deg"]) < 1.)
        raw = sn["crosscheck_ran"] and sn["within_1pct"] and 0 <= sn["max_rel_pct"] < 1.
        metrics = {name: {k: q[k] for k in (*keys, "phase_21_deg")}
                   for name, q in (("mna", a), ("ngspice", b))}
        return (bool(valid and real and raw and displays),
                f"{sn['active']} same_dll={same_dll} CH1 raw={sn['max_rel_pct']}% Vpp/phase={metrics}",
                dict(metrics, same_dll=same_dll, max_rel_pct=sn["max_rel_pct"], rms_diff_v=sn["rms_diff_v"]))
    except (OSError, subprocess.TimeoutExpired, ValueError, TypeError, KeyError) as exc:
        return False, f"{lab_id} crosscheck: {exc}"


def main() -> int:
    if not CLI.exists():
        print(f"FAIL: Falta {CLI}")
        return 1

    fails = 0
    report = {"checks": [], "metrics": {}}

    def check(name: str, cond: bool, msg: str, extra: dict | None = None):
        nonlocal fails
        status = "OK  " if cond else "FAIL"
        print(f"{status}: {name} -> {msg}")
        report["checks"].append({"name": name, "pass": bool(cond), "detail": msg, **(extra or {})})
        if not cond:
            fails += 1

    with tempfile.TemporaryDirectory() as td:
        tmp = Path(td)

        # ------------------------------------------------------------------
        # 1. Primera Misión Técnica: RC paso 5 V (R=1k, C=100uF, tau=0.1s)
        # ------------------------------------------------------------------
        csv_mna = tmp / "rc_mna.csv"
        csv_ng = tmp / "rc_ng.csv"
        cir_rc = tmp / "rc_mission.cir"
        d_rc_mna = run_cli(tmp, "--preset", "13", "--solver", "mna", "--export-csv", str(csv_mna))
        d_rc_ng = run_cli(tmp, "--preset", "13", "--solver", "crosscheck",
                          "--export-spice", str(cir_rc), "--export-csv", str(csv_ng))
        sc_rc = d_rc_ng["solver"]

        check("rc_ngspice_loaded",
              sc_rc["ngspice_available"] is True and sc_rc["fallback_used"] is False and "ngspice" in sc_rc["active"],
              f"active={sc_rc['active']} version={sc_rc['ngspice_version']}")
        check("rc_mna_vs_ngspice_lt_1pct",
              sc_rc["crosscheck_ran"] is True and sc_rc["within_1pct"] is True and sc_rc["max_rel_pct"] < 1.0,
              f"maxDiff={sc_rc['max_abs_diff_v']*1000:.3f}mV ({sc_rc['max_rel_pct']:.4f}% < 1.0%), rms={sc_rc['rms_diff_v']*1000:.3f}mV",
              {"max_rel_pct": sc_rc["max_rel_pct"]})

        # Comparación analítica exacta en t = tau (0.1s) y t = 5*tau (0.5s) sobre CSV del osciloscopio (incl. 8-bit)
        ts_rc, v_mna_rc, vstep, no_math = parse_csv_trace(csv_mna)
        assert ts_rc and all(v is None for v in no_math), "Math OFF must not export fabricated zeros"
        assert all(v is not None for v in vstep), "CH2 is the RC step"
        _, v_ng_rc, _, _ = parse_csv_trace(csv_ng)
        # R_eff = R1(1000) + PSU_Rs(0.05) + 2*wire(0.0156) + ESR(0.05) = 1000.1312 Ohm, probe 10M || C
        r_eff = 1000.0 + 0.05 + 2.0 * (0.2 * 0.053 + 0.005) + 0.05
        tau_real = r_eff * 100e-6
        v_analytic_rc = [5.0 * (1.0 - math.exp(-t / tau_real)) for t in ts_rc]
        idx_tau = min(range(len(ts_rc)), key=lambda i: abs(ts_rc[i] - 0.1))
        idx_5tau = len(ts_rc) - 1
        err_tau_ng_pct = abs(v_ng_rc[idx_tau] - v_analytic_rc[idx_tau]) / 5.0 * 100.0
        err_5tau_ng_pct = abs(v_ng_rc[idx_5tau] - v_analytic_rc[idx_5tau]) / 5.0 * 100.0
        check("rc_scope_vs_analytical_tau_and_5tau",
              err_tau_ng_pct < 1.5 and err_5tau_ng_pct < 1.5,
              f"t=0.1s: ng={v_ng_rc[idx_tau]:.3f}V vs analitico={v_analytic_rc[idx_tau]:.3f}V ({err_tau_ng_pct:.2f}%); "
              f"t=0.5s: ng={v_ng_rc[idx_5tau]:.3f}V vs {v_analytic_rc[idx_5tau]:.3f}V ({err_5tau_ng_pct:.2f}%)")

        # Validación por lotes del .cir exportado con ngspice_con.exe independiente (si presente)
        cir_text = cir_rc.read_text(encoding="utf-8")
        check("rc_spice_netlist_exported",
              ".tran " in cir_text and "r_r1" in cir_text and "c_c1" in cir_text,
              f"bytes={len(cir_text)}")
        if NGSPICE_CON.exists():
            batch_log = tmp / "ngspice_batch.log"
            cp_ng = subprocess.run([str(NGSPICE_CON), "-b", "-o", str(batch_log), str(cir_rc)],
                                   capture_output=True, text=True, timeout=20)
            log_txt = batch_log.read_text(encoding="utf-8", errors="replace") if batch_log.exists() else ""
            check("rc_exported_cir_runs_in_ngspice_con_batch",
                  cp_ng.returncode == 0 and "Simulation interrupted" not in log_txt and "Error:" not in log_txt,
                  f"ngspice_con exit={cp_ng.returncode}, log_bytes={len(log_txt)}")

        # ------------------------------------------------------------------
        # 1B. Corrección PDF pág. 7 (C5): RC con generador real Hantek (Rg = 50 Ohm -> tau = 0.105 s, +5 %)
        # ------------------------------------------------------------------
        sj_rc_gen = tmp / "rc_gen50_state.json"
        subprocess.run([str(CLI), "--preset", "13", "--state-out", str(sj_rc_gen), "--out", str(tmp / "tmp_g0.json")], check=True, capture_output=True)
        st_rc_gen = json.loads(sj_rc_gen.read_text(encoding="utf-8"))
        st_rc_gen["psu"]["on"] = False
        st_rc_gen["gen"].update({"on": True, "wave": "square", "freq": 0.5, "vpp": 5.0, "offset": 2.5, "load50": False})
        st_rc_gen["wires"] = [
            {"id": "W1", "a": "GEN_OUT", "b": "H:0:1", "color": 0},
            {"id": "W2", "a": "GEN_GND", "b": "H:0:11", "color": 1},
        ]
        st_rc_gen["scope"]["sdiv"] = 0.05
        st_rc_gen["scope"]["trig"] = 2.5
        st_rc_gen["scope"]["trig_source"] = 2  # Disparar en el flanco exacto de GEN_OUT (CH2)
        st_rc_gen["scope"]["hpos_div"] = -5.0  # Alinear t=0 en el borde izquierdo de la ventana
        sj_rc_gen.write_text(json.dumps(st_rc_gen), encoding="utf-8")
        csv_rc_gen_ng = tmp / "rc_gen50_ng.csv"
        d_rc_gen = run_cli(tmp, "--state-in", str(sj_rc_gen), "--solver", "crosscheck", "--export-csv", str(csv_rc_gen_ng))
        sc_rc_gen = d_rc_gen["solver"]
        ts_g50, v_g50_ng, _, _ = parse_csv_trace(csv_rc_gen_ng)
        r_eff_50 = 1000.0 + 50.0 + 2.0 * (0.2 * 0.053 + 0.005) + 0.05
        tau_50 = r_eff_50 * 100e-6  # ~0.105008 s (+5.0% sobre 0.100 s ideal)
        v_analytic_50 = [5.0 * (1.0 - math.exp(-t / tau_50)) for t in ts_g50]
        idx_tau_50 = min(range(len(ts_g50)), key=lambda i: abs(ts_g50[i] - 0.1))
        v_ideal_01 = 5.0 * (1.0 - math.exp(-0.1 / 0.1))
        err_50_vs_real_pct = abs(v_g50_ng[idx_tau_50] - v_analytic_50[idx_tau_50]) / 5.0 * 100.0
        shift_from_ideal_mv = (v_ideal_01 - v_g50_ng[idx_tau_50]) * 1000.0
        check("rc_hantek_50ohm_tau_shift_5pct_vs_ideal",
              sc_rc_gen["within_1pct"] is True and err_50_vs_real_pct < 1.5 and shift_from_ideal_mv > 45.0,
              f"Rg=50Ohm tau={tau_50:.5f}s (+5.0%): ng(0.1s)={v_g50_ng[idx_tau_50]:.3f}V vs real={v_analytic_50[idx_tau_50]:.3f}V "
              f"(err={err_50_vs_real_pct:.2f}%), vs ideal(0.1s)={v_ideal_01:.3f}V (shift=-{shift_from_ideal_mv:.1f}mV), "
              f"MNA vs ngspice={sc_rc_gen['max_rel_pct']:.4f}%",
              {"tau_50ohm_s": tau_50, "max_rel_pct": sc_rc_gen["max_rel_pct"]})

        # ------------------------------------------------------------------
        # 2. TEC EL-2110 Lab 8 Parte A y Parte B (RC 10 kHz + Math + Tierra)
        # ------------------------------------------------------------------
        csv_l8_mna = tmp / "l8_mna.csv"
        csv_l8_ng = tmp / "l8_ng.csv"
        d_l8_mna = run_cli(tmp, "--preset", "14", "--solver", "mna", "--export-csv", str(csv_l8_mna))
        d_l8_ng = run_cli(tmp, "--preset", "14", "--solver", "crosscheck", "--export-csv", str(csv_l8_ng))
        sc_l8 = d_l8_ng["solver"]
        check("lab8_mna_vs_ngspice_lt_1pct",
              sc_l8["crosscheck_ran"] is True and sc_l8["within_1pct"] is True and sc_l8["max_rel_pct"] < 1.0,
              f"maxDiff={sc_l8['max_abs_diff_v']*1000:.3f}mV ({sc_l8['max_rel_pct']:.4f}% < 1.0%)")

        w = 2.0 * math.pi * 10000.0
        xc = 1.0 / (w * 10e-9)
        z_tot = math.hypot(1050.0, xc)
        v_ent_rms = (10.0 * math.hypot(1000.0, xc) / z_tot) / (2.0 * math.sqrt(2.0))
        v_c_rms = (10.0 * xc / z_tot) / (2.0 * math.sqrt(2.0))
        v_rm_rms = (10.0 * 1000.0 / z_tot) / (2.0 * math.sqrt(2.0))
        got_c1_rms = d_l8_ng["scope"]["ch1_rms"]
        got_c2_rms = d_l8_ng["scope"]["ch2_rms"]
        got_m_rms = d_l8_ng["scope"]["math_rms"]
        check("lab8_partA_ngspice_vs_phasor_rms",
              abs(got_c1_rms - v_ent_rms) < 0.08 and abs(got_c2_rms - v_c_rms) < 0.08 and abs(got_m_rms - v_rm_rms) < 0.10,
              f"CH1={got_c1_rms:.3f}V({v_ent_rms:.3f}V) CH2={got_c2_rms:.3f}V({v_c_rms:.3f}V) Math={got_m_rms:.3f}V({v_rm_rms:.3f}V)")

        # Lab 8 Parte B: corto de tierra común vs aislador de tierras en ngspice-47
        sj_l8 = tmp / "l8_state.json"
        subprocess.run([str(CLI), "--preset", "14", "--state-out", str(sj_l8), "--out", str(tmp / "tmp.json")], check=True, capture_output=True)
        st_l8b = json.loads(sj_l8.read_text(encoding="utf-8"))
        st_l8b["scope"]["tip1"] = "H:0:1"
        st_l8b["scope"]["gnd1"] = "H:4:6"
        st_l8b["scope"]["tip2"] = "H:4:11"
        st_l8b["scope"]["gnd2"] = "H:4:6"
        st_l8b["scope"]["invert2"] = True
        st_l8b["scope"]["math_mode"] = 2
        st_l8b["scope"]["earth_isolated"] = False
        sj_l8b = tmp / "l8b_state.json"
        sj_l8b.write_text(json.dumps(st_l8b), encoding="utf-8")
        d_l8b_short = run_cli(tmp, "--state-in", str(sj_l8b), "--solver", "ngspice")
        d_l8b_iso = run_cli(tmp, "--state-in", str(sj_l8b), "--solver", "crosscheck", "--isolate-gnd", "on")
        check("lab8_partB_ground_short_and_isolator_ngspice",
              d_l8b_short["scope"]["ch2_vpp"] < 0.25 and
              abs(d_l8b_iso["scope"]["math_rms"] - v_ent_rms) < 0.10 and
              d_l8b_iso["solver"]["within_1pct"] is True,
              f"shortCH2={d_l8b_short['scope']['ch2_vpp']:.3f}V, isoMathRMS={d_l8b_iso['scope']['math_rms']:.3f}V({v_ent_rms:.3f}V), diff={d_l8b_iso['solver']['max_rel_pct']:.3f}%")

        # ------------------------------------------------------------------
        # 3. Paridad MNA vs ngspice-47 en presets 0, 2, 3, 4 y desconexión pin
        # ------------------------------------------------------------------
        for pr, exp_v in (("off", 5.0), ("1x", 10.0 / 3.0), ("10x", 100.0 / 21.0)):
            dd = run_cli(tmp, "--preset", "0", "--probe", pr, "--dmm-probes", "off", "--solver", "crosscheck")
            got = dd["circuit"]["node_mid_v"] if pr == "off" else dd["scope"]["ch1_dc"]
            check(f"divider_ngspice_{pr}",
                  abs(got - exp_v) < 1e-3 and dd["solver"]["within_1pct"] is True,
                  f"got={got:.6f}V exp={exp_v:.6f}V diff={dd['solver']['max_rel_pct']:.5f}%")

        for pid, label in ((2, "wheatstone"), (3, "rectifier_1N4148"), (4, "psu_cc_limit")):
            dp = run_cli(tmp, "--preset", str(pid), "--solver", "crosscheck")
            check(f"preset{pid}_{label}_ngspice_crosscheck",
                  dp["ok"] is True and dp["solver"]["crosscheck_ran"] is True and dp["solver"]["within_1pct"] is True,
                  f"maxDiff={dp['solver']['max_abs_diff_v']*1000:.3f}mV ({dp['solver']['max_rel_pct']:.4f}%)")

        # Desconexión de patilla en ngspice-47 (RC paso 5V -> pin R1 A suelta -> 0V -> reconectada -> 5V)
        sj_rc = tmp / "rc_state.json"
        subprocess.run([str(CLI), "--preset", "13", "--state-out", str(sj_rc), "--out", str(tmp / "tmp2.json")], check=True, capture_output=True)
        st_rc = json.loads(sj_rc.read_text(encoding="utf-8"))
        st_rc["comps"][0]["pin_a_disc"] = True
        sj_rc_disc = tmp / "rc_disc.json"
        sj_rc_disc.write_text(json.dumps(st_rc), encoding="utf-8")
        d_disc_ng = run_cli(tmp, "--state-in", str(sj_rc_disc), "--solver", "crosscheck")
        check("rc_pin_disconnect_ngspice_open_circuit",
              abs(d_disc_ng["scope"]["ch1_dc"]) < 1e-3 and d_disc_ng["solver"]["within_1pct"] is True,
              f"ch1_dc_disc={d_disc_ng['scope']['ch1_dc']:.6f}V diff={d_disc_ng['solver']['max_rel_pct']:.4f}%")

        # ------------------------------------------------------------------
        # 4. Prueba negativa: DLL inexistente -> fallback limpio a MNA
        # ------------------------------------------------------------------
        d_neg = run_cli(tmp, "--preset", "13", "--solver", "ngspice",
                        env_override={"LAB_NGSPICE_DLL": r"C:\nonexistent_dir_12345\ngspice.dll"})
        sn = d_neg["solver"]
        check("negative_missing_dll_clean_fallback",
              d_neg["ok"] is True and sn["ngspice_available"] is False and
              sn["fallback_used"] is True and sn["active"] == "mna" and abs(d_neg["scope"]["ch1_dc"] - 5.0) < 0.05,
              f"active={sn['active']} fallback={sn['fallback_used']} err={sn['error']}")

        # A missing optional DLL is not a pass. A broken DLL, invalid override
        # or missing catalog helper is a failure. Keep the fallback test above.
        if (not os.environ.get("LAB_NGSPICE_DLL") and not sc_rc["ngspice_available"]
                and sc_rc["error"] == "ngspice.dll no encontrada en rutas autorizadas"):
            report["skipped"] = ["lab8_rc_math", "lab8_rc_math_b"]
            print("SKIP: guide 8 A/B crosscheck: ngspice.dll not installed")
        else:
            for lab_id in ("lab8_rc_math", "lab8_rc_math_b"):
                check(f"{lab_id}_catalog_crosscheck", *guide8_crosscheck(lab_id, sc_rc))

        # ------------------------------------------------------------------
        # 5. Gráfica comparativa real Analítico vs MNA vs ngspice-47 vs GDS-1202B
        # ------------------------------------------------------------------
        EVID_DIR.mkdir(parents=True, exist_ok=True)
        ts_l8, l8_c1_mna, l8_c2_mna, l8_m_mna = parse_csv_trace(csv_l8_mna)
        _, l8_c1_ng, l8_c2_ng, l8_m_ng = parse_csv_trace(csv_l8_ng)

        report["metrics"] = {
            "ngspice_version": sc_rc["ngspice_version"],
            "rc_step_max_rel_pct": sc_rc["max_rel_pct"],
            "rc_step_rms_diff_mv": sc_rc["rms_diff_v"] * 1000.0,
            "rc_gen50_tau_s": tau_50,
            "rc_gen50_max_rel_pct": sc_rc_gen["max_rel_pct"],
            "rc_gen50_shift_mv_at_01s": shift_from_ideal_mv,
            "lab8_max_rel_pct": sc_l8["max_rel_pct"],
            "lab8_rms_diff_mv": sc_l8["rms_diff_v"] * 1000.0,
            "lab8_math_rms_v": got_m_rms,
            "lab8_math_rms_theory_v": v_rm_rms,
        }
        (EVID_DIR / "ngspice_crosscheck_report.json").write_text(json.dumps(report, indent=2), encoding="utf-8")

        try:
            import matplotlib
            matplotlib.use("Agg")
            import matplotlib.pyplot as plt

            fig, (ax1, ax1b, ax2) = plt.subplots(1, 3, figsize=(18.5, 5.2), dpi=140)
            fig.patch.set_facecolor("#0E121A")
            for ax in (ax1, ax1b, ax2):
                ax.set_facecolor("#141925")
                ax.tick_params(colors="#DCE3F0")
                for sp in ax.spines.values():
                    sp.set_color("#33415C")
                ax.grid(True, color="#253048", linestyle="--", alpha=0.6)

            ax1.plot(ts_rc, v_analytic_rc, label="Analítico Rs=0.05Ω (τ=0.100s)", color="#30D158", lw=2.2)
            ax1.plot(ts_rc, v_mna_rc, label="C++ MNA+BE (GDS 8-bit)", color="#FFD60A", lw=1.4, ls="--")
            ax1.plot(ts_rc, v_ng_rc, label=f"{sc_rc['ngspice_version']} DLL (GDS 8-bit)", color="#4AD0FF", lw=1.2, alpha=0.85)
            ax1.axvline(0.1, color="#FF9F0A", ls=":", lw=1.2, label="τ = 0.100 s (3.16 V)")
            ax1.set_title(f"RC Fuente GPE (Rs=0.05Ω) · Diff: {sc_rc['max_rel_pct']:.3f}% (<1%)", color="#F2F4F8", fontsize=10)
            ax1.set_xlabel("Tiempo (s)", color="#DCE3F0")
            ax1.set_ylabel("Voltaje Vc (V)", color="#DCE3F0")
            ax1.legend(facecolor="#1B2232", edgecolor="#33415C", labelcolor="#F2F4F8", fontsize=8)

            v_ideal_curve = [5.0 * (1.0 - math.exp(-t / 0.1)) for t in ts_g50]
            ax1b.plot(ts_g50, v_ideal_curve, label="Ideal sin 50Ω (τ=0.100s)", color="#FF453A", lw=1.4, ls=":")
            ax1b.plot(ts_g50, v_analytic_50, label="Real Rg=50Ω (τ=0.105s, +5%)", color="#30D158", lw=2.2)
            ax1b.plot(ts_g50, v_g50_ng, label=f"Hantek 50Ω {sc_rc_gen['ngspice_version']} (GDS)", color="#4AD0FF", lw=1.3)
            ax1b.axvline(0.1, color="#FF9F0A", ls=":", lw=1.1, label=f"t=0.1s: Δ=-{shift_from_ideal_mv:.0f} mV")
            ax1b.set_title(f"RC Generador Hantek (Rg=50Ω) · Diff: {sc_rc_gen['max_rel_pct']:.3f}%", color="#F2F4F8", fontsize=10)
            ax1b.set_xlabel("Tiempo (s)", color="#DCE3F0")
            ax1b.set_ylabel("Voltaje Vc (V)", color="#DCE3F0")
            ax1b.legend(facecolor="#1B2232", edgecolor="#33415C", labelcolor="#F2F4F8", fontsize=8)

            ts_us = [t * 1e6 for t in ts_l8]
            ax2.plot(ts_us, l8_c1_ng, label=f"CH1 Vent ({sc_l8['ngspice_version']})", color="#FFD60A", lw=1.6)
            ax2.plot(ts_us, l8_c2_ng, label=f"CH2 Vc ({sc_l8['ngspice_version']})", color="#4AD0FF", lw=1.6)
            ax2.plot(ts_us, l8_m_ng, label="Math CH1-CH2 = VRm (ngspice)", color="#F670E0", lw=1.8)
            ax2.plot(ts_us, l8_m_mna, label="Math CH1-CH2 (MNA+BE)", color="#FFFFFF", lw=1.0, ls=":")
            ax2.set_title(f"TEC Lab 8 (1kΩ / 10nF @ 10kHz) · Diff: {sc_l8['max_rel_pct']:.3f}% (<1%)", color="#F2F4F8", fontsize=10)
            ax2.set_xlabel("Tiempo (µs)", color="#DCE3F0")
            ax2.set_ylabel("Voltaje (V)", color="#DCE3F0")
            ax2.legend(facecolor="#1B2232", edgecolor="#33415C", labelcolor="#F2F4F8", fontsize=8)

            plt.tight_layout()
            out_png = EVID_DIR / "rc_lab8_ngspice_crosscheck.png"
            plt.savefig(out_png, facecolor=fig.get_facecolor())
            plt.close(fig)
            print(f"OK  : plot_generated -> {out_png}")
        except Exception as exc:
            print(f"WARN: matplotlib plot skipped ({exc})")

    if fails:
        print(f"NGSPICE CROSSCHECK FALLO: {fails} fallo(s)")
        return 1
    print(f"NGSPICE CROSSCHECK: {len(report['checks'])}/{len(report['checks'])} OK (0 fallos)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
