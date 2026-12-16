"""V4 4.3: independent mesh equations and optional ngspice AC vs actual CLI.

No scientific Python dependencies. With --ngspice, compare real R/L/C decks
at 60 Hz. --oracle-only checks the two independent references before a build.
--regression optionally replays the pinned historical V4 §§4.1-4.3 targets.
--dynamic uses SciPy for independent converter and DC-machine references.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import math
from pathlib import Path
import re
import subprocess
import tempfile


CASES = (
    ("balanced", 208, (10, 10, 10)),
    ("resistive", 120 * math.sqrt(3), (10, 20, 30)),
    ("inductive", 400, (8 + 6j, 8 + 6j, 8 + 6j)),
    ("reactive", 240, (-10j, -10j, -10j)),
    ("mixed", 230, (3 - 15j, 22 + 5j, 17 - 2j)),
    ("unequal", 480, (1.3 + 0.4j, 100 - 150j, 1500)),
    ("small_currents", 1e-3, (1e8 + 1e8j, 2e8 - 1e8j, 3e8)),
)
REJECTIONS = (
    (None, 2), ("", 2), ("208:10:0", 2), ("208:10:0:20:0:30:0:", 2),
    ("208:10:0:20:0:30:0:delta:Y_floating", 2),
    ("208:10:0:20:0:30:0:delta_floating", 2),
    ("208:nan:0:20:0:30:0:Y_floating", 2),
    ("0:10:0:20:0:30:0:Y_floating", 1),
    ("208:-10:0:20:0:30:0:Y_floating", 1),
    ("208:0:0:20:0:30:0:Y_floating", 1),
    ("208:0:10:0:10:0:-5:Y_floating", 1),
)
MODES = ("Y", "Y_floating", "delta")
RTOL = 1e-9
ATOL = 1e-10


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def mesh_reference(line, z, mode):
    """Solve KVL in two loops, not a weighted-admittance star-point formula."""
    a = line / math.sqrt(3)
    b, c = complex(-a / 2, -line / 2), complex(-a / 2, line / 2)
    za, zb, zc = z
    if mode == "Y_floating":
        # (Za+Zb) i1 - Zb i2 = Vab ; -Zb i1 + (Zb+Zc) i2 = Vbc
        det = za * zb + zb * zc + zc * za
        i1 = ((a - b) * (zb + zc) + (b - c) * zb) / det
        i2 = ((b - c) * (za + zb) + (a - b) * zb) / det
        ia, ib, ic = i1, i2 - i1, -i2
        drops = (ia * za, ib * zb, ic * zc)
        shift = a - drops[0]
    elif mode == "Y":
        ia, ib, ic = a / za, b / zb, c / zc
        drops, shift = (a, b, c), 0j
    else:
        drops, shift = (a - b, b - c, c - a), None
        iab, ibc, ica = (v / r for v, r in zip(drops, z))
        ia, ib, ic = iab - ica, ibc - iab, ica - ibc
    # Source-side power, independent of C++'s sum of load powers.
    power = a * ia.conjugate() + b * ib.conjugate() + c * ic.conjugate()
    amps = tuple(map(abs, (ia, ib, ic)))
    mean = sum(amps) / 3
    return {
        "connection": mode, "deltaLoad": mode == "delta", "floatingNeutral": mode == "Y_floating",
        "vLineRmsV": line, "vPhaseRmsV": {"Y": a, "delta": line, "Y_floating": None}[mode],
        **{f"vBranch{k}RmsV": abs(v) for k, v in zip("ABC", drops)},
        **{f"iLine{k}": value for k, value in zip("ABC", amps)},
        "neutralShiftRealV": None if shift is None else shift.real,
        "neutralShiftImagV": None if shift is None else shift.imag,
        "neutralShiftRmsV": None if shift is None else abs(shift),
        "neutralCurrentA": abs(ia + ib + ic) if mode == "Y" else 0.0,
        "kclResidualA": 0.0, "activePowerW": power.real, "reactivePowerVar": power.imag,
        "apparentPowerVA": abs(power), "powerFactor": power.real / abs(power),
        "powerFactorDefined": True, "powerFactorDefinition": "P/|sum(S_branch)|",
        "unbalancePct": max(abs(i - mean) for i in amps) / mean * 100,
    }


def net_factor_cases():
    """Closed forms avoid computing a floating-point PF oracle as 0/0.

    In ideal Y and delta, squared branch voltage is Vline²/3 or Vline².
    For pure reactances Qk=Ubranch²/Xk. The X=10,10,-5 network has zero
    net complex power but nonzero current; it is singular for a floating Y.
    In an isolated star, star-to-delta gives S = Vline² conj(sum(Zi) /
    sum(Zi Zj)); X=10,10,-20 is nonsingular but cancels its net power.
    """
    for mode in MODES:
        xc = -20j if mode == "Y_floating" else -5j
        for label, line, z, factor in (
            ("cancelled", 208, (10j, 10j, xc), None),
            ("below_resolution", 208, (10j, 10j, xc - 1e-14j), None),
            ("near_resolved", 208, (10j, 10j, xc - 1e-7j), 0.0),
            ("balanced_zero", 208, (-10j, -10j, -10j), 0.0),
            ("balanced_tiny", 1e-12, (8+6j, 8+6j, 8+6j), 0.8),
        ):
            if mode == "Y_floating":
                a, b, c = z
                s = line**2 * (sum(z) / (a*b + b*c + c*a)).conjugate()
                p, q = s.real, s.imag
            else:
                v2 = line * line / (3 if mode == "Y" else 1)
                p = math.fsum(v2 * r.real / abs(r)**2 for r in z)
                q = math.fsum(v2 * r.imag / abs(r)**2 for r in z)
            yield label, line, z, mode, {
                "connection": mode, "activePowerW": p, "reactivePowerVar": q,
                "apparentPowerVA": math.hypot(p, q),
                "powerFactorDefinition": "P/|sum(S_branch)|",
                "powerFactorDefined": factor is not None, "powerFactor": factor,
            }


def spice_ac(exe, line, z, mode):
    """Generate individual voltage sources and physical series R/L or R/C legs."""
    deck = ["V4 three-phase independent AC reference"]
    outputs = {}
    for k, end, imp, phase in zip("abc", {"Y": "000", "Y_floating": "nnn", "delta": "bca"}[mode],
                                  z, (0, -120, 120)):
        deck.append(f"V{k} {k} 0 DC 0 AC {line / math.sqrt(3):.17g} {phase}")
        node = k
        if imp.real:
            node = f"r{k}" if imp.imag else end
            deck.append(f"R{k} {k} {node} {imp.real:.17g}")
        if imp.imag > 0:
            deck.append(f"L{k} {node} {end} {imp.imag / (120 * math.pi):.17g}")
        if imp.imag < 0:
            deck.append(f"C{k} {node} {end} {-1 / (120 * math.pi * imp.imag):.17g}")
        outputs[f"iLine{k.upper()}"] = f"mag(i(v{k}))"
        outputs[f"vBranch{k.upper()}RmsV"] = f"mag(v({k},{end}))" if end != "0" else f"mag(v({k}))"
    if mode == "Y_floating":
        outputs.update(neutralShiftRealV="real(v(n))", neutralShiftImagV="imag(v(n))")
    deck.extend([".control", "set numdgt=15", "ac lin 1 60 60", "print " + " ".join(outputs.values()),
                 "quit", ".endc", ".end", ""])
    run = subprocess.run([str(exe), "-n", "-b"], input="\n".join(deck), capture_output=True,
                         text=True, timeout=20, errors="replace")
    matches = dict(re.findall(r"(?im)^\s*(\S+)\s*=\s*([+\-.0-9eE]+)\s*$", run.stdout))
    if run.returncode or any(v not in matches for v in outputs.values()):
        raise ValueError(f"ngspice rc={run.returncode}: {run.stderr[-300:]} {run.stdout[-300:]}")
    return {key: float(matches[expr]) for key, expr in outputs.items()}


def compare(expected, actual, rtol=RTOL, atol=ATOL):
    errors = []
    for key, want in expected.items():
        got = actual.get(key)
        if key not in actual:
            errors.append(f"{key} absent")
        elif type(want) in (float, int):
            if type(got) not in (float, int) or not math.isclose(got, want, rel_tol=rtol, abs_tol=atol):
                errors.append(f"{key}: expected {want}, got {got}")
        elif type(got) != type(want) or got != want:
            errors.append(f"{key}: expected {want}, got {got}")
    return errors


def regression(cli, fixture):
    """Reuse declared targets/tolerances, never the old actual values or pass flags."""
    if digest(fixture) != "2806fa49ee9ad1df039e4defcdc616d93507b8f3dd8385a11d6ab1c796921da5":
        raise ValueError("unexpected reference file; refusing to execute unreviewed arguments")
    allowed = set("--v4-synth-passive --v4-wire --v4-trace --v4-fault --v4-repair-actions "
                  "--v4-expand-ic --v4-em2d --v4-p1 --v4-p2 --v4-rho-c-m3 --v4-motor "
                  "--v4-converter --v4-three-phase --v4-vlsi-cmos --v4-ecg --v4-physics "
                  "--v4-digital-timing".split())
    for case in json.loads(fixture.read_text(encoding="utf-8-sig"))["cases"]:
        args, target = case["args"], case["expected"]
        if not args or args[0] not in allowed or any(x.startswith("--") and x not in allowed for x in args):
            raise ValueError(f"unreviewed CLI argument: {args}")
        row = {k: case[k] for k in ("section", "args", "expected_ok", "expected", "atol", "rtol")}
        errors = row["errors"] = []
        row["id"], row["spec"] = args[0], args[1:]
        try:
            run = subprocess.run([str(cli), *args], capture_output=True, timeout=30,
                                 cwd=Path(__file__).resolve().parents[1])
            result = json.loads(run.stdout)
            row["code"] = run.returncode
            if run.returncode != case["code"] or result.get("ok") is not case["expected_ok"]:
                errors.append("unexpected exit status or ok field")
            if not case["expected_ok"] and not result.get("error"):
                errors.append("missing rejection diagnostic")
            errors.extend(compare(target, result, case["rtol"], case["atol"]))
            fields = list(target) + ["error"]
            if args[0] == "--v4-fault":
                # Require measurements, not just the application's status booleans.
                changed = False
                for suffix in ("VoutV", "CurrentA"):
                    keys = [stage + suffix for stage in ("nominal", "faulted", "repaired")]
                    nominal, faulted, repaired = (result[k] for k in keys)
                    changed |= not math.isclose(nominal, faulted, abs_tol=1e-12, rel_tol=1e-8)
                    wanted = nominal if case["expected_ok"] else faulted
                    if not math.isclose(repaired, wanted, abs_tol=1e-12, rel_tol=1e-8):
                        errors.append(f"incorrect post-repair {suffix}")
                    fields.extend(keys)
                if not changed:
                    errors.append("no measurable fault")
            elif args[0] == "--v4-motor":
                fields += ["energyBalanceResidualW", "thermalBalanceResidualW"]
                if not (0 <= result["energyBalanceResidualW"] < 1e-4 and
                        0 <= result["thermalBalanceResidualW"] < 1e-7):
                    errors.append("motor energy residual too large")
            elif args[0] == "--v4-expand-ic":
                fields += ["sampleOutputV"]
                row["deck_sha256"] = hashlib.sha256(result["spiceNetlist"].encode()).hexdigest()
            row["actual"] = {k: result[k] for k in fields if k in result}
        except (KeyError, TypeError, ValueError, OSError, subprocess.SubprocessError) as exc:
            errors.append(str(exc))
        yield row


def converter_reference(topology, load):
    """Exact switched state transitions; periodic orbit, zero event, Gauss integration."""
    import numpy as np
    from scipy.linalg import expm
    from scipy.optimize import brentq

    vin, period, inductance, cap = 12.0, 1 / 50000, 220e-6, 100e-6
    on_time = off_time = period / 2
    ron, winding, esr, vf = .05, .08, .03, .45
    k = load / (load + esr)
    # State x = [iL, vC, 1]. A constant third component includes the source.
    def matrix(source, feeding_load, diode):
        a = np.zeros((3, 3))
        a[0, 0] = -(winding + (0 if diode else ron) + feeding_load * k * esr) / inductance
        a[0, 1] = -feeding_load * k / inductance
        a[0, 2] = (source * vin - diode * vf) / inductance
        a[1, 0] = feeding_load * k / cap
        a[1, 1] = -1 / ((load + esr) * cap)
        return a

    buck, boost = topology == "buck", topology == "boost"
    on = matrix(True, buck, False)
    off = matrix(boost, True, True)
    idle = np.diag([0.0, on[1, 1], 0.0])
    first = expm(on * on_time)
    full = expm(off * off_time) @ first
    i0, v0 = np.linalg.solve(np.eye(2) - full[:2, :2], full[:2, 2])
    ccm = bool(i0 > 0)
    conduction = off_time
    if not ccm:
        # In DCM the initial current is zero. Solve for the exact time the
        # diode stops conducting, enforcing capacitor periodicity throughout.
        def at_stop(t):
            arc = expm(off * t) @ first
            decay = math.exp(idle[1, 1] * (off_time - t))
            v = arc[1, 2] * decay / (1 - arc[1, 1] * decay)
            return arc[0, 1] * v + arc[0, 2], v
        conduction = brentq(lambda t: at_stop(t)[0], 0, off_time, xtol=1e-18)
        i0, v0 = 0., at_stop(conduction)[1]
    x = np.array([i0, v0, 1.])
    start = x.copy()
    nodes, weights = np.polynomial.legendre.leggauss(12)
    quantities = np.zeros(8)
    for state_matrix, width, sourced, fed in ((on, on_time, True, buck), (off, conduction, boost, True),
                                             (idle, off_time - conduction, False, False)):
        if width == 0:
            continue
        for node, weight in zip(nodes, weights):
            i, v, _ = expm(state_matrix * ((node+1)*width/2)) @ x
            ic = (load * fed * i - v) / (load + esr)
            vo = v + esr * ic
            quantities += (weight * width / (2 * period)) * np.array([
                vo, i, vin * i * sourced, vo**2 / load, i**2 * ron if state_matrix is on else 0,
                i**2 * winding, ic**2 * esr, i * vf if state_matrix is off else 0])
        x = expm(state_matrix * width) @ x
    if np.max(np.abs(x-start)) > 1e-8 or abs(quantities[2] - sum(quantities[3:])) > 1e-8:
        raise ArithmeticError("independent converter reference failed periodicity/energy")
    return dict(zip(("voutAvgV", "iInductorAvgA", "pInW", "pOutW", "switchConductionLossW",
                     "inductorCopperLossW", "capacitorEsrLossW", "diodeLossW"),
                    map(float, quantities)), ccmMode=ccm)


def motor_reference(locked):
    from scipy.integrate import solve_ivp

    def rates(t, state):
        i, w, temp = state
        r = 2 * (1 + .00393 * (temp-25))
        return ((12 - i*r - .1*w) / .005, 0 if locked else (.1*i - .0001*w - .01) / .002,
                (r*i*i - (temp-25)/15) / 4)

    run = solve_ivp(rates, (0, 8 if locked else 2), (0, 0, 25), method="DOP853", rtol=1e-10,
                    atol=1e-12, events=lambda t, x: x[2] - 130)
    if not run.success:
        raise ArithmeticError(run.message)
    times = run.t_events[0]
    return dict(steadyCurrentA=float(run.y[0, -1]), steadyOmegaRadS=float(run.y[1, -1]),
                finalTempC=float(run.y[2, -1]), peakTempC=float(max(run.y[2])),
                thermalTrip=bool(len(times)), thermalTripTimeS=float(times[0]) if len(times) else None)


def dynamic_oracles(cli):
    specs = [("--v4-motor", f"12:.01:{int(locked)}", motor_reference(locked)) for locked in (False, True)]
    specs += [("--v4-converter", f"{name}:12:0.5:{load}", converter_reference(name, load))
              for name in ("buck", "boost", "buck_boost") for load in (10, 250)]
    for option, spec, target in specs:
        row = {"id": option, "spec": spec, "expected": target, "errors": []}
        if cli:
            run = subprocess.run([str(cli), option, spec], capture_output=True, timeout=30, check=True)
            result = row["actual"] = json.loads(run.stdout)
            basic = {k: v for k, v in target.items() if not k.endswith("LossW")}
            row["errors"] += compare(basic, result, rtol=1e-5, atol=1e-9)
            if option == "--v4-converter":
                losses = {k: v for k, v in target.items() if k.endswith("LossW")}
                row["errors"] += compare(losses, result, rtol=.002, atol=1e-10)
                if not (0 <= result.get("powerBalanceResidualW", math.inf) < 1e-8 and
                        abs(result.get("storedEnergyRateW", math.inf)) < 1e-5):
                    row["errors"].append("power balance or periodicity")
        yield row


def command(exe, work, spec, code):
    cmd = [str(exe), "--v4-three-phase"] + ([] if spec is None else [spec])
    run = subprocess.run(cmd, cwd=work, capture_output=True, timeout=20)
    if run.returncode != code:
        raise ValueError(f"expected rc={code}, got {run.returncode}: {run.stderr[-150:]!r}")
    if code == 2:
        if b"--v4-three-phase" not in run.stderr or run.stdout.strip():
            raise ValueError("missing parse diagnostic or unexpected stdout")
        return {"error": run.stderr.decode(errors="replace").strip()}
    result = json.loads(run.stdout)
    if result.get("ok") is not (code == 0) or (code and not result.get("error")):
        raise ValueError(f"inconsistent result {result}")
    return result


def main():
    parser = argparse.ArgumentParser()
    source = parser.add_mutually_exclusive_group(required=True)
    source.add_argument("--cli", type=Path)
    source.add_argument("--oracle-only", action="store_true")
    parser.add_argument("--ngspice", type=Path, help="ngspice batch executable")
    parser.add_argument("--regression", type=Path, help="frozen V4 cierre-integral/fisica.json fixture")
    parser.add_argument("--dynamic", action="store_true", help="independent SciPy AC/DC numerical checks")
    parser.add_argument("--report", type=Path)
    args = parser.parse_args()
    if args.oracle_only and not args.ngspice:
        parser.error("--oracle-only requires --ngspice")
    if args.regression and not args.cli:
        parser.error("--regression requires --cli")
    cli = args.cli.resolve() if args.cli else None
    spice = args.ngspice.resolve() if args.ngspice else None
    paths = [p.resolve() for p in (cli, spice, Path(__file__), args.regression) if p]
    before = {str(p): digest(p) for p in paths}
    rows = []
    with tempfile.TemporaryDirectory(prefix="v4-phase-") as work:
        for label, line, z in CASES:
            for mode in MODES:
                spec = ":".join([str(line), *(str(n) for r in z for n in (r.real, r.imag)), mode])
                target = mesh_reference(line, z, mode)
                row = {"id": f"{label}/{mode}", "spec": spec, "expected": target, "errors": []}
                rows.append(row)
                try:
                    if cli:
                        row["actual"] = command(cli, work, spec, 0)
                        row["errors"] += compare(target, row["actual"])
                    if spice:
                        row["ngspice"] = spice_ac(spice, line, z, mode)
                        row["errors"] += compare(row["ngspice"], target)
                        if cli:
                            row["errors"] += compare(row["ngspice"], row["actual"])
                except (KeyError, ValueError, OSError, subprocess.SubprocessError) as exc:
                    row["errors"].append(str(exc))
        if cli:
            for label, line, z, mode, target in net_factor_cases():
                spec = ":".join([str(line), *(str(n) for r in z for n in (r.real, r.imag)), mode])
                row = {"id": f"pf_{label}/{mode}", "spec": spec, "expected": target, "errors": []}
                rows.append(row)
                try:
                    row["actual"] = command(cli, work, spec, 0)
                    row["errors"] += compare(target, row["actual"])
                    if not all(row["actual"]["iLine" + k] > 0 for k in "ABC"):
                        row["errors"].append("expected circulating line current")
                except (KeyError, TypeError, ValueError, OSError, subprocess.SubprocessError) as exc:
                    row["errors"].append(str(exc))
            for spec, code in REJECTIONS:
                row = {"id": "reject", "spec": spec, "expected_code": code, "errors": []}
                rows.append(row)
                try:
                    row["actual"] = command(cli, work, spec, code)
                except (KeyError, ValueError, OSError, subprocess.SubprocessError) as exc:
                    row["errors"].append(str(exc))
        unwanted = [p.name for p in Path(work).iterdir()]
    phase_count = len(rows)
    if args.regression:
        rows.extend(regression(cli, args.regression))
    if args.dynamic:
        rows.extend(dynamic_oracles(cli))
    same = before == {str(p): digest(p) for p in paths}
    failures = [r for r in rows if r["errors"]]
    for row in failures:
        print(row["id"], row["spec"], row["errors"])
    ok = same and not failures and not unwanted
    print(f"V4 physics: {len(rows)-len(failures)}/{len(rows)} ({phase_count} three-phase, "
          f"{len(rows)-phase_count} other); CLI={bool(cli)}; "
          f"ngspice={bool(spice)}; same binaries={same}; unexpected files={unwanted}")
    if args.report:
        args.report.write_text(json.dumps({"pass": ok, "sha256": before, "same_binary_end": same,
                                          "rtol": RTOL, "atol": ATOL, "cases": rows, "unexpected": unwanted},
                                         indent=2, allow_nan=False) + "\n", encoding="utf-8")
    return int(not ok)


if __name__ == "__main__":
    raise SystemExit(main())
