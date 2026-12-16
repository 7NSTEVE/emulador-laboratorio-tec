"""Cotejo cruzado independiente (< 0.5%) entre control_engine (C++23) y scipy.signal."""
from __future__ import annotations

import hashlib
import json
import math
import pathlib
import subprocess
import sys


# El oráculo es específico de estos nueve diagramas y horizontes. No se
# atribuye su resultado a otro archivo que simplemente tenga el mismo nombre.
SLX_REFERENCES = {
    "ej_12_1.slx": (10, "2efadfda147c29623b23a17eeb8435988f1a4e036974b7ba67af09888c409a66"),
    "ej_12_3.slx": (10, "ef6512669b07325d7a58fa2e346caf5741c38f92b682e858217ed155e69a0700"),
    "ej_12_4.slx": (10, "39a8889b2113706f235452dddefcf090e5fd36c1d44736a23083150566273f6e"),
    "ej_12_5.slx": (0.3, "a04504fd42a015c42b5e8c902b36829bd753c7fbd133224bbe066b2272c2ffa8"),
    "p_12_4.slx": (3, "87dc84af6a45df20cf2ebe9b1f39f8b7d7459c5364597775674a888b2607e78f"),
    "p_12_4_simulink.slx": (3, "eb5735edad87393abbb04bd2f64d2391a1f02926da95b2f689a38f6400b38b67"),
    "p_12_7_simulink.slx": (10, "1097d5d45f97cd4f6e012f07d69ffec48a690a5571545535394088873659b5f8"),
    "p_12_14_simulink.slx": (10, "095e77097c5918e2960c348e0f596edee9686b95e8f9cbc8c5294cd8d021ecc9"),
    "p_12_20_simulink.slx": (0.5, "a5c4d49a5aa95dd61ac4fec2592291b448e1489801c3f6a98402f321725da1a7"),
}

# These exact diagrams expose a scalar Scope and ToWorkspace output on the
# same model wire and a distinct ToWorkspace "t" driven by Clock.
SLX_CLOCK_EXPORTS = frozenset((
    "p_12_4.slx", "p_12_4_simulink.slx", "p_12_7_simulink.slx",
    "p_12_14_simulink.slx", "p_12_20_simulink.slx",
))


def validate_trace(report: dict, stop: float) -> None:
    dt = min(0.05, max(0.001, stop / 500))
    count = round(stop / dt) + 1
    if (report.get("ok") is not True or report.get("status") != "simulated" or
            report.get("missingVariables") != [] or report.get("sampleCount") != count or
            report.get("stopTime") != stop or report.get("dt") != dt):
        raise ValueError(f"estado o malla incorrecta: {report.get('error')}")
    channels = report.get("signals")
    if not isinstance(channels, dict) or report.get("primarySignalName") not in channels:
        raise ValueError("falta el canal primario")
    for values in [report.get("time"), report.get("primarySignal"), *channels.values()]:
        if (not isinstance(values, list) or len(values) != count or
                not all(type(v) in (int, float) and math.isfinite(v) for v in values)):
            raise ValueError("canal incompleto o no finito")
    times = report["time"]
    if (times[0] != 0 or times[-1] != stop or
            any(abs(t - i * dt) > 1e-12 for i, t in enumerate(times))):
        raise ValueError("tiempos distintos de los del diagrama")
    if channels[report["primarySignalName"]] != report["primarySignal"]:
        raise ValueError("inconsistencia entre el canal observado y la traza primaria")


def validate_clock_scope(report: dict, stop: float, y_ref) -> tuple[float, float]:
    validate_trace(report, stop)
    channels = report["signals"]
    if report["primarySignalName"] != "y_12_4" or set(channels) != {"Scope", "y_12_4", "t"}:
        raise ValueError("canales esperados: Scope, y_12_4 (primario), t (Clock en segundos)")
    if len(y_ref) != report["sampleCount"] or not all(math.isfinite(v) for v in y_ref):
        raise ValueError("referencia de Scope incompleta o no finita")
    # dt is already pinned independently from StopTime by validate_trace.
    # Compare the logged Clock, not a copy of the report's time array.
    dt = report["dt"]
    clock_error = max(abs(actual - i * dt) for i, actual in enumerate(channels["t"]))
    if not math.isfinite(clock_error) or clock_error > 1e-12:
        raise ValueError(f"Clock t no coincide en segundos: error {clock_error:.9g} s")
    peak = max(max(abs(v) for v in y_ref), 1e-9)
    scope_error = max(abs(actual - expected) for actual, expected in
                      zip(channels["Scope"], y_ref, strict=True)) / peak
    if not math.isfinite(scope_error) or scope_error >= 0.005:
        raise ValueError(f"Scope vs SciPy supera el 0.5 %: error relativo {scope_error:.9g}")
    return clock_error, scope_error


def check_clock_scope_mutations() -> int:
    """Independent small report; no SLX, MATLAB, or simulator execution."""
    stop, dt = 0.004, 0.001
    time = [i * dt for i in range(5)]
    y_ref = [0.0, 0.2, 0.5, 0.7, 0.8]
    signals = {"Scope": y_ref, "y_12_4": y_ref, "t": time}
    valid = {
        "ok": True, "status": "simulated", "missingVariables": [],
        "sampleCount": len(time), "stopTime": stop, "dt": dt, "time": time,
        "primarySignalName": "y_12_4", "primarySignal": y_ref, "signals": signals,
    }
    validate_clock_scope(valid, stop, y_ref)
    mutations = {
        "milliseconds mislabeled as seconds": dict(valid, signals=dict(signals, t=[1000*x for x in time])),
        "Scope is clock instead of response": dict(valid, signals=dict(signals, Scope=time)),
        "missing Scope": dict(valid, signals={"y_12_4": y_ref, "t": time}),
        "unexpected channel": dict(valid, signals=dict(signals, extra=y_ref)),
        "primary alias swapped": dict(valid, primarySignalName="Scope"),
    }
    for description, bad in mutations.items():
        validate_trace(bad, stop)  # all are plausible by the preceding shape-only contract
        try:
            validate_clock_scope(bad, stop, y_ref)
        except ValueError:
            continue
        raise AssertionError(f"SLX clock/Scope contract accepted {description}")
    return len(mutations)


def find_math_python() -> pathlib.Path | None:
    cand = pathlib.Path(r"D:\DevTools\MathEnv_Stable\Scripts\python.exe")
    if cand.exists():
        return cand
    return None


def run_scipy_verify(data: dict) -> tuple[bool, list[str]]:
    import numpy as np
    from scipy import signal

    msgs: list[str] = []
    ok = True

    mutation_count = check_clock_scope_mutations()
    msgs.append(f"OK   SLX named-channel contract: {mutation_count}/{mutation_count} synthetic mutations rejected")

    def assert_close(label: str, actual: float, ref: float, rel_tol: float = 0.005, abs_tol: float = 1e-4):
        nonlocal ok
        err = abs(actual - ref)
        scale = max(abs(ref), 1.0)
        rel = err / scale
        if not math.isfinite(err) or err >= abs_tol or rel >= rel_tol:
            ok = False
            msgs.append(f"FAIL {label}: actual={actual:.8f} ref={ref:.8f} rel={rel*100:.4f}%")
        else:
            msgs.append(f"OK   {label}: actual={actual:.6f} ref={ref:.6f} rel={rel*100:.4f}%")

    # 1. Step response of G1(s) = 4 / (s^2 + 2s + 4)
    sys1 = signal.TransferFunction([4.0], [1.0, 2.0, 4.0])
    t1 = np.array(data["step1_t"], dtype=float)
    y1_cpp = np.array(data["step1_y"], dtype=float)
    _, y1_ref = signal.step(sys1, T=t1)
    max_step_err = float(np.max(np.abs(y1_cpp - y1_ref)))
    assert_close("G1 step max abs error", max_step_err, 0.0, rel_tol=0.005, abs_tol=0.005)

    # 2. Bode of G1(s)
    w1 = np.array(data["bode1_w"], dtype=float)
    _, mag_ref, phase_ref = signal.bode(sys1, w=w1)
    mag_err = float(np.max(np.abs(np.array(data["bode1_magDb"]) - mag_ref)))
    ph_err = float(np.max(np.abs(np.array(data["bode1_phaseDeg"]) - phase_ref)))
    assert_close("G1 Bode mag max error (dB)", mag_err, 0.0, rel_tol=0.005, abs_tol=0.01)
    assert_close("G1 Bode phase max error (deg)", ph_err, 0.0, rel_tol=0.005, abs_tol=0.05)

    # 3. c2d ZOH (Ts = 0.1 s)
    num_zoh, den_zoh, _ = signal.cont2discrete(([4.0], [1.0, 2.0, 4.0]), 0.1, method="zoh")
    num_zoh = np.trim_zeros(num_zoh.flatten(), "f")
    den_zoh = np.trim_zeros(den_zoh.flatten(), "f")
    cpp_zoh_num = np.array(data["zoh1_num"], dtype=float)
    cpp_zoh_den = np.array(data["zoh1_den"], dtype=float)
    assert_close("c2dZOH num max error", float(np.max(np.abs(cpp_zoh_num - num_zoh))), 0.0, abs_tol=1e-4)
    assert_close("c2dZOH den max error", float(np.max(np.abs(cpp_zoh_den - den_zoh))), 0.0, abs_tol=1e-4)

    # 4. c2d Tustin / bilinear (Ts = 0.1 s)
    num_tus, den_tus, _ = signal.cont2discrete(([4.0], [1.0, 2.0, 4.0]), 0.1, method="bilinear")
    num_tus = np.trim_zeros(num_tus.flatten(), "f")
    den_tus = np.trim_zeros(den_tus.flatten(), "f")
    assert_close("c2dTustin num max error", float(np.max(np.abs(np.array(data["tustin1_num"]) - num_tus))), 0.0, abs_tol=1e-4)
    assert_close("c2dTustin den max error", float(np.max(np.abs(np.array(data["tustin1_den"]) - den_tus))), 0.0, abs_tol=1e-4)

    # 5. Gain margin on G2(s) = 1 / (s+1)^3
    assert_close("G2 gain margin (dB)", data["bode2_gmDb"], 20.0 * math.log10(8.0), rel_tol=0.005, abs_tol=0.1)
    assert_close("G2 phase crossover (rad/s)", data["bode2_wpc"], math.sqrt(3.0), rel_tol=0.005, abs_tol=0.02)

    # 6. Closed-loop state-space ej_12_1 (from C++ unit export)
    A = np.array([[0.0, 1.0, 0.0], [0.0, 0.0, 1.0], [-406.3, -139.3, -20.81]])
    B = np.array([[0.0], [0.0], [1.0]])
    C = np.array([[100.0, 20.0, 0.0]])
    D = np.array([[0.0]])
    ss_sys = signal.StateSpace(A, B, C, D)
    t_ss = np.array(data["ss_t"], dtype=float)
    y_ss_cpp = np.array(data["ss_y"], dtype=float)
    _, y_ss_ref = signal.step(ss_sys, T=t_ss)
    ss_max_err = float(np.max(np.abs(y_ss_cpp - y_ss_ref)))
    ss_rel = ss_max_err / max(float(np.max(np.abs(y_ss_ref))), 1e-12)
    assert_close("ej_12_1 SS max rel error", ss_rel, 0.0, rel_tol=0.005, abs_tol=0.005)

    # Malla gruesa respecto de la constante 1/12 s. El primer intento RK4
    # debe ser rechazado; scipy.signal.lsim usa exponencial matricial con FOH.
    tr = np.asarray(data["ramp_t"], dtype=float)
    yr = np.asarray(data["ramp_y"], dtype=float)
    if (tr.shape != (11,) or tr.shape != yr.shape or
            not np.allclose(tr, np.linspace(0, 4, 11), atol=1e-12, rtol=0) or data["ramp_rejected"] <= 0):
        ok = False
        msgs.append("FAIL malla o rechazos del RK4 adaptativo")
    else:
        _, ramp_ref, _ = signal.lsim(([3.0], [1.0, 12.0]), U=tr, T=tr, interp=True)
        ramp_error = float(np.max(np.abs(yr - ramp_ref)) / np.max(np.abs(ramp_ref)))
        assert_close("RK4 adaptativo rampa 3/(s+12) vs scipy.signal", ramp_error, 0, abs_tol=1e-6)

    # 7. Real Drive TEC: 9 original .slx; three with in-package literal workspace
    repo = pathlib.Path(__file__).resolve().parents[1]
    lab_cli = repo / "build" / "lab_cli.exe"
    if len(sys.argv) >= 3 and sys.argv[2] != "--inner":
        lab_cli = pathlib.Path(sys.argv[2])
    slx_dir = (
        repo
        / "Recursos Drive TEC"
        / "Tec San Carlos (copia parcial)"
        / "05 Control"
        / "Control Automático"
        / "Simulaciones"
        / "Espacio de Estados"
    )
    if slx_dir.is_dir() and lab_cli.is_file():
        def run_cli_slx(fname: str) -> dict:
            path = slx_dir / fname
            stop, digest = SLX_REFERENCES[fname]
            if not path.is_file() or hashlib.sha256(path.read_bytes()).hexdigest() != digest:
                return {"ok": False, "error": "diagrama ausente o SHA-256 distinto"}
            cp = subprocess.run(
                [str(lab_cli), "--slx", str(path)],
                capture_output=True,
                text=True,
                encoding="utf-8",
                errors="replace",
                timeout=30,
            )
            if cp.returncode:
                return {"ok": False, "error": f"CLI rc={cp.returncode}: {cp.stdout[:200]}"}
            try:
                report = json.loads(cp.stdout)
                validate_trace(report, stop)
                return report
            except ValueError as e:
                return {"ok": False, "error": str(e)}

        verified_exports = set()

        def check_clock_scope(fname: str, report: dict, ref) -> None:
            nonlocal ok
            if fname not in SLX_CLOCK_EXPORTS:
                return
            try:
                clock_error, scope_error = validate_clock_scope(report, SLX_REFERENCES[fname][0], ref)
                verified_exports.add(fname)
                msgs.append(f"OK   SLX {fname} named exports: t error {clock_error:.3g} s; "
                            f"Scope max peak relative error {scope_error:.6g}")
            except ValueError as e:
                ok = False
                msgs.append(f"FAIL SLX {fname} named exports: {e}")

        step_specs = [
            ("ej_12_1.slx", [[0, 1, 0], [0, 0, 1], [0, -4, -5]], [[0], [0], [1]], [[100, 20, 0]], [[406.3, 135.3, 15.81]], 1.0),
            ("p_12_4.slx", [[0, 1, 0], [0, 0, 1], [-30, -43, -14]], [[0], [0], [1]], [[50, 0, 0]], [[14630.9, 1419.46, 65.99]], 1.0),
            ("p_12_4_simulink.slx", [[0, 1, 0], [0, 0, 1], [-30, -43, -14]], [[0], [0], [1]], [[50, 0, 0]], [[14630.9, 1419.46, 65.99]], 1.0),
            ("p_12_7_simulink.slx", [[0, 1, 0], [0, 0, 1], [0, -35, -12]], [[0], [0], [1]], [[40, 20, 0]], [[228.4, 56.42, 12.0]], 0.0),
            ("p_12_14_simulink.slx", [[-3, 1, 0], [0, -8, 1], [0, 0, -10]], [[0], [0], [1]], [[3, 1, 0]], [[92.49, 36.86, -7.0]], 0.0),
        ]
        for fname, Am, Bm, Cm, Km, t_step in step_specs:
            d = run_cli_slx(fname)
            if not d.get("ok"):
                ok = False
                msgs.append(f"FAIL SLX {fname}: simulation failed ({d.get('error')})")
                continue
            t_v = np.array(d["time"], dtype=float)
            y_v = np.array(d["primarySignal"], dtype=float)
            A_np = np.array(Am, dtype=float)
            B_np = np.array(Bm, dtype=float)
            C_np = np.array(Cm, dtype=float)
            K_np = np.array(Km, dtype=float)
            sys_cl = signal.StateSpace(A_np - B_np @ K_np, B_np, C_np, [[0.0]])
            y_ref = np.zeros_like(t_v)
            mask = t_v >= t_step - 1e-12
            if np.any(mask):
                tau = np.maximum(0.0, t_v[mask] - t_step)
                if tau[0] > 1e-12:
                    _, _, x_init = signal.lsim(sys_cl, U=np.array([1.0, 1.0]), T=np.array([0.0, tau[0]]), interp=False)
                    # X0 ya corresponde a tau[0]; no volver a propagarse desde 0.
                    _, y_s, _ = signal.lsim(sys_cl, U=np.ones_like(tau), T=tau-tau[0], X0=x_init[-1], interp=False)
                    y_ref[mask] = y_s
                else:
                    _, y_s = signal.step(sys_cl, T=tau)
                    y_ref[mask] = y_s
            peak = max(float(np.max(np.abs(y_ref))), 1e-9)
            rel_err = float(np.max(np.abs(y_v - y_ref))) / peak
            assert_close(f"SLX {fname} vs scipy.signal max rel", rel_err, 0.0, rel_tol=0.005, abs_tol=0.005)
            check_clock_scope(fname, d, y_ref)

        # 6th self-contained SLX: p_12_20_simulink.slx (Luenberger observer error e'=(A-LC)e, e(0)=[-1,-1,-1])
        d20 = run_cli_slx("p_12_20_simulink.slx")
        if not d20.get("ok"):
            ok = False
            msgs.append(f"FAIL SLX p_12_20_simulink.slx: {d20.get('error')}")
        else:
            t20 = np.array(d20["time"], dtype=float)
            y20 = np.array(d20["primarySignal"], dtype=float)
            A20 = np.array([[-7, 1, 0], [-10, 0, 1], [0, 0, 0]], dtype=float)
            C20 = np.array([[1, 0, 0]], dtype=float)
            L20 = np.array([[353], [20490], [750000]], dtype=float)
            _, y20_ref, _ = signal.lsim(
                signal.StateSpace(A20 - L20 @ C20, np.zeros((3, 1)), C20, [[0.0]]),
                U=np.zeros_like(t20),
                T=t20,
                X0=[-1.0, -1.0, -1.0],
            )
            peak20 = max(float(np.max(np.abs(y20_ref))), 1e-9)
            rel20 = float(np.max(np.abs(y20 - y20_ref))) / peak20
            assert_close("SLX p_12_20_simulink.slx vs scipy.signal max rel", rel20, 0.0, rel_tol=0.005, abs_tol=0.005)
            check_clock_scope("p_12_20_simulink.slx", d20, y20_ref)
        if verified_exports != SLX_CLOCK_EXPORTS:
            ok = False
            msgs.append(f"FAIL SLX named exports not verified: {sorted(SLX_CLOCK_EXPORTS - verified_exports)}")

        # Exact embedded workspace values from the original SLX packages, not
        # the numerical variants used by the textbook or the old sampleWs.
        embedded_steps = [
            ("ej_12_3.slx",
             [[-2,1],[0,-1]], [[0],[1]], [[10,0]], [[211,13]]),
            ("ej_12_4.slx",
             [[-5,1,0],[0,-2,1],[0,0,-1]], [[0],[0],[1]], [[4,1,0]], [[-20,10,-2]]),
        ]
        for fname, A_emb, B_emb, C_emb, K_emb in embedded_steps:
            d=run_cli_slx(fname)
            if (not d.get("ok") or d.get("status")!="simulated" or d.get("missingVariables")
                    or d.get("workspaceSource")!="embedded_model_workspace_literals"):
                ok=False
                msgs.append(f"FAIL SLX {fname} embedded workspace: {d.get('error')}")
                continue
            t=np.asarray(d["time"],dtype=float)
            y=np.asarray(d["primarySignal"],dtype=float)
            A_np,B_np,C_np,K_np=(np.asarray(x,dtype=float) for x in (A_emb,B_emb,C_emb,K_emb))
            closed=A_np-B_np@K_np
            # The stored diagram uses the Step block defaults (0→1 at t=1 s).
            pos=np.searchsorted(t,1.0-1e-10)
            yr=np.zeros_like(t)
            window=t[pos:]-1.0
            if window.size>1:
                _,yr[pos:]=signal.step(signal.StateSpace(closed,B_np,C_np,[[0.0]]),T=window)
            peak=max(float(np.max(np.abs(yr))),1.e-9)
            err=float(np.max(np.abs(yr-y)))/peak
            assert_close(f"SLX embedded {fname} original vs SciPy max rel",
                         err,0.0,rel_tol=0.005,abs_tol=0.005)

        import importlib.util
        oracle_path=pathlib.Path(__file__).with_name("tec_v3")/"slx_observer_oracle.py"
        spec=importlib.util.spec_from_file_location("slx_observer_oracle",oracle_path)
        oracle=importlib.util.module_from_spec(spec)
        spec.loader.exec_module(oracle)
        try:
            obs=oracle.check(slx_dir/"ej_12_5.slx",run_cli_slx("ej_12_5.slx"),
                               require_observers=True)
            msgs.append(f"OK   SLX embedded ej_12_5.slx observer vs SciPy: {obs}")
        except ValueError as e:
            ok=False
            msgs.append(f"FAIL SLX ej_12_5 original observer: {e}")
    elif not lab_cli.is_file():
        ok = False
        msgs.append("FAIL falta lab_cli para verificar las trazas SLX")
    else:
        msgs.append("[SKIP] No hay corpus SLX para verificar los 9 diagramas")

    return ok, msgs


def main() -> int:
    repo = pathlib.Path(__file__).resolve().parents[1]
    exe = repo / "build" / "control_slx_matlab_tests.exe"
    lab_cli = repo / "build" / "lab_cli.exe"
    pos_args = [a for a in sys.argv[1:] if a != "--inner"]
    if len(pos_args) >= 1:
        exe = pathlib.Path(pos_args[0])
    if len(pos_args) >= 2:
        lab_cli = pathlib.Path(pos_args[1])

    # Si no estamos en el entorno con scipy, re-invocar MathEnv_Stable automaticamente
    if "--inner" not in sys.argv:
        try:
            import numpy  # noqa: F401
            import scipy.signal  # noqa: F401
        except ImportError:
            math_py = find_math_python()
            if math_py is None:
                print("[SKIP] scipy no disponible en el entorno actual (código 77).")
                return 77
            r = subprocess.run([str(math_py), __file__, str(exe), str(lab_cli), "--inner"], check=False)
            return r.returncode

    proc = subprocess.run([str(exe), "--export-crosscheck-json"], capture_output=True, text=True, check=True)
    data = json.loads(proc.stdout)
    ok, msgs = run_scipy_verify(data)
    for m in msgs:
        print(m)
    if ok and any(m.startswith("[SKIP]") for m in msgs):
        return 77
    return 0 if ok else 1


if __name__ == "__main__":
    raise SystemExit(main())
