"""Cotejo cruzado independiente (< 0.5%) entre signals_engine (C++23) y numpy/scipy.signal."""
from __future__ import annotations

import json
import pathlib
import subprocess
import sys


def find_math_python() -> pathlib.Path | None:
    cand = pathlib.Path(r"D:\DevTools\MathEnv_Stable\Scripts\python.exe")
    return cand if cand.exists() else None


def run_verify(data: dict) -> tuple[bool, list[str]]:
    import numpy as np
    from scipy import signal

    msgs: list[str] = []
    ok = True

    def assert_close(label: str, actual: float, ref: float, rel_tol: float = 0.005, abs_tol: float = 1e-4):
        nonlocal ok
        err = abs(actual - ref)
        rel = err / abs(ref) if ref else err
        if not np.isfinite(err) or err > max(abs_tol, rel_tol * abs(ref)):
            ok = False
            msgs.append(f"FAIL {label}: actual={actual:.8f} ref={ref:.8f} rel={rel*100:.4f}%")
        else:
            msgs.append(f"OK   {label}: actual={actual:.10g} ref={ref:.10g} abs={err:.3g}")

    def check_series(label, actual, expected, atol=2e-10, rtol=1e-9):
        nonlocal ok
        a, b = np.asarray(actual, dtype=float), np.asarray(expected, dtype=float)
        if a.shape != b.shape or not b.size or not np.isfinite(a).all() or not np.isfinite(b).all():
            ok = False
            msgs.append(f"FAIL {label}: empty, non-finite or mismatched {a.shape}/{b.shape}")
            return
        delta = np.abs(a - b)
        valid = np.all(delta <= atol + rtol * np.abs(b))
        ok = bool(ok and valid)
        msgs.append(f"{'OK  ' if valid else 'FAIL'} {label}: n={b.size}, max_abs={delta.max():.6g}")

    # 1. Butterworth 4th order (fc=250 Hz, fs=2000 Hz)
    b_ref, a_ref = signal.butter(4, 250.0 / 1000.0, btype="low")
    check_series("Butterworth b", data["butter_b"], b_ref)
    check_series("Butterworth a", data["butter_a"], a_ref)

    # 2. Chebyshev Type I 4th order (0.5 dB ripple, fc=250 Hz, fs=2000 Hz)
    cb_ref, ca_ref = signal.cheby1(4, 0.5, 250.0 / 1000.0, btype="low")
    check_series("Chebyshev1 b", data["cheby_b"], cb_ref)
    check_series("Chebyshev1 a", data["cheby_a"], ca_ref)

    # Check the exported H(s) and H(z) over their entire shared physical grid.
    # A notch has independent zeros at j*w0 and on the unit circle. The project's
    # digital section uses the bilinear transform with prewarping at the notch.
    for label, hz, fs_pair in (("butter", 1000, 10000), ("cheby", 1000, 10000), ("notch", 60, 1000)):
        pair = data[f"{label}_pair"]
        grid = np.linspace(0, fs_pair / 2, 501)
        omega = 2 * np.pi * hz
        if label == "butter":
            analog = signal.butter(4, omega, analog=True)
            digital = signal.butter(4, hz, fs=fs_pair)
        elif label == "cheby":
            analog = signal.cheby1(4, 1, omega, analog=True)
            digital = signal.cheby1(4, 1, hz, fs=fs_pair)
        else:
            def notch(w):
                return [1, 0, w**2], [1, w/20, w**2]
            analog = notch(omega)
            digital = signal.bilinear(*notch(2 * fs_pair * np.tan(np.pi * hz / fs_pair)), fs=fs_pair)
        check_series(f"{label} grid", pair["freqHz"], grid)
        for branch, coeff, response in (
            ("analog", analog, signal.freqs(*analog, worN=2 * np.pi * grid)[1]),
            ("digital", digital, signal.freqz(*digital, worN=grid, fs=fs_pair)[1]),
        ):
            observed = pair[branch]
            for name, values in zip(("b", "a"), coeff):
                check_series(f"{label} {branch} {name}", observed[name], values, atol=1e-11, rtol=1e-7)
            # The serialized chart rounds dB and phase. Verify the complex
            # response instead of comparing undefined phase at transmission zeros.
            measured = np.power(10.0, np.asarray(observed["magDb"]) / 20)
            phase = np.deg2rad(observed["phaseDeg"])
            vector = measured * np.exp(1j * phase)
            check_series(f"{label} {branch} |H-Href|", np.abs(vector - response), np.zeros_like(grid),
                         atol=5e-7)

    # 3. FIR lowpass (order=40, fc=150 Hz, fs=10000 Hz, Hamming)
    fir_ref = signal.firwin(41, 150.0 / 5000.0, window="hamming")
    check_series("FIR 150 Hz", data["fir_b"], fir_ref)

    # 4. Hann-windowed FFT single-sided magnitude on 50 Hz + 180 Hz
    fs = 1000.0
    n = 256
    t = np.arange(n) / fs
    x = 2.0 * np.cos(2.0 * np.pi * 50.0 * t) + 0.8 * np.cos(2.0 * np.pi * 180.0 * t)
    win = 0.5 * (1.0 - np.cos(2.0 * np.pi * np.arange(n) / (n - 1)))
    X = np.fft.rfft(x * win)
    scale = np.full_like(X, 2.0, dtype=float)
    scale[0] = 1.0
    scale[-1] = 1.0
    mag_ref = np.abs(X) * scale / np.sum(win)
    check_series("FFT bins", data["spec_freq"], np.fft.rfftfreq(n, 1/fs))
    check_series("FFT amplitudes", data["spec_magLin"], mag_ref)
    for kind, length, nfft in (("hann", 256, 256), ("hamming", 255, 255), ("blackman", 255, 256)):
        window = signal.get_window(kind, length, fftbins=False)
        _, density = signal.periodogram(x[:length], fs=fs, window=window, nfft=nfft,
                                        scaling="density", detrend=False)
        check_series(f"PSD {kind} {length}/{nfft}", data[f"psd_{kind}"], density, atol=1e-13)

    # 5. Compare both the stated cutoff and the literal TEC fir1 call.
    fs_d = 10000.0
    ts_d = 1.0 / fs_d
    N_d = 5000
    t_d = -ts_d / 2.0 * (N_d - 1) + np.arange(N_d) * ts_d
    tri = lambda u: np.where((u > -1.0) & (u < 1.0), 1.0 - np.abs(u), 0.0)
    m_d = tri((t_d + 0.01) / 0.01) - tri((t_d - 0.01) / 0.01)
    c_d = np.cos(2.0 * np.pi * 300.0 * t_d)
    s_dem = (m_d * c_d) * (2.0 * c_d)
    h_d = signal.firwin(41, 150.0 / 5000.0, window="hamming")
    s_rec = signal.lfilter(h_d, [1.0], s_dem)
    check_series("AM-DSB-SC message", data["dsb_message"], m_d)
    check_series("AM-DSB-SC modulated", data["dsb_modulated"], m_d * c_d)
    check_series("AM-DSB-SC cutoff 150 Hz", data["dsb_demod"], s_rec)
    # demodulacion_dsb_sc.m L51-54: fir1(40,W*Ts) uses Wn=0.015, or 75 Hz.
    h_tec = signal.firwin(41, 150.0 * ts_d, window="hamming")
    check_series("AM-DSB-SC TEC fir1(40,W*Ts)", data["dsb_tec_demod"],
                 signal.lfilter(h_tec, [1.0], s_dem))
    corr = np.corrcoef(m_d[:-20], s_rec[20:])[0, 1]
    assert_close("AM-DSB-SC correlation", float(data["dsb_demod_corr"]), corr, rel_tol=1e-8, abs_tol=1e-9)

    # 6. Read-only listing of Area 09 .7z archive via 7z.exe (never executing archive Python)
    repo = pathlib.Path(__file__).resolve().parents[1]
    sevenz = pathlib.Path(r"D:\DevTools\7-Zip-24.08\7z.exe")
    arch = (
        repo
        / "Recursos Drive TEC"
        / "Tec San Carlos (copia parcial)"
        / "09 Aportes de la Comunidad"
        / "BPMYPRESIONSTEVENYFABRICIO.7z"
    )
    if arch.is_file() and sevenz.is_file():
        cp = subprocess.run(
            [str(sevenz), "l", str(arch)],
            capture_output=True,
            text=True,
            encoding="utf-8",
            errors="replace",
            timeout=20,
        )
        if cp.returncode == 0 and "leer_ads1115.py" in cp.stdout and "test_bpm.py" in cp.stdout:
            msgs.append("OK   Area 09 .7z read-only listing via 7z.exe (leer_ads1115.py + test_bpm.py, zero execution)")
        else:
            ok = False
            msgs.append(f"FAIL Area 09 .7z listing via 7z.exe (rc={cp.returncode})")

    return ok, msgs


def main() -> int:
    repo = pathlib.Path(__file__).resolve().parents[1]
    exe = repo / "build" / "signals_em_community_tests.exe"
    if len(sys.argv) >= 2 and sys.argv[1] != "--inner":
        exe = pathlib.Path(sys.argv[1])

    if "--inner" not in sys.argv:
        try:
            import numpy  # noqa: F401
            import scipy.signal  # noqa: F401
        except ImportError:
            math_py = find_math_python()
            if math_py is None:
                print("[SKIP] scipy no disponible en el entorno actual (código 77).")
                return 77
            r = subprocess.run([str(math_py), __file__, str(exe), "--inner"], check=False)
            return r.returncode

    proc = subprocess.run([str(exe), "--export-crosscheck-json"], capture_output=True, text=True, check=True)
    data = json.loads(proc.stdout)
    ok, msgs = run_verify(data)
    for m in msgs:
        print(m)
    return 0 if ok else 1


if __name__ == "__main__":
    raise SystemExit(main())
