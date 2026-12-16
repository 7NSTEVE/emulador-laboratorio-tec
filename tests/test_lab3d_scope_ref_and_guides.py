#!/usr/bin/env python3
"""Prueba E2E viva en lab_3d.exe (via puente MCP loopback):
1. Limpia el banco a mesa 100% vacia (clear_breadboard)
2. Carga/construye Lab 10 puente rectificador (RL = 1 kOhm) y guarda CH2 en referencia R1
3. Modifica RL en vivo a 5 kOhm durante simulacion activa
4. Verifica referencia 1 kOhm y ambas medias CC sin mover la escala; separa
   el rizado físico del que la cuantización del GDS puede resolver
5. Exporta CSV comparativo (verificando columna ref1_V y encabezado # ref1_label=RL=1k)
6. Captura pantalla real PNG del GDS-1202B con superposicion R1 activa
7. Exporta y comprueba los oscilogramas de las dos figuras de Lab 8 desde sus fixtures de guía
8. Deriva cursores, fase y curva XY de capturas del Lab 7, sin dar por alcanzados 10 Vpp
"""
import csv
import json
import math
import os
import socket
import subprocess
import sys
import tempfile
import time
import urllib.request
from pathlib import Path
from statistics import fmean

ROOT = Path(__file__).resolve().parent.parent
LAB_3D = ROOT / "build" / "lab_3d.exe"
MCP_SERVER = ROOT / "tools" / "lab_mcp_server.py"
EVID_DIR = ROOT / "evidencias" / "trazabilidad_curricular"


def free_port() -> int:
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


class StdioMcpClient:
    def __init__(self, env: dict[str, str]):
        self.proc = subprocess.Popen(
            [sys.executable, str(MCP_SERVER)],
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            env=env,
        )
        self._id = 0

    def request(self, method: str, params: dict | None = None) -> dict:
        self._id += 1
        req = {"jsonrpc": "2.0", "id": self._id, "method": method, "params": params or {}}
        self.proc.stdin.write((json.dumps(req) + "\n").encode("utf-8"))
        self.proc.stdin.flush()
        line = self.proc.stdout.readline()
        if not line:
            raise RuntimeError(f"MCP EOF: {self.proc.stderr.read().decode('utf-8', 'replace')}")
        return json.loads(line.decode("utf-8"))

    def call_tool(self, name: str, args: dict | None = None) -> dict:
        r = self.request("tools/call", {"name": name, "arguments": args or {}})
        res = r["result"]
        if res.get("isError"):
            raise AssertionError(f"Tool {name} fallo: {res}")
        return json.loads(res["content"][0]["text"])

    def close(self) -> None:
        try:
            self.proc.stdin.close()
            self.proc.wait(timeout=8)
        except Exception:
            self.proc.kill()


def scope_samples(path: Path) -> tuple[list[str], list[list[float]]]:
    with path.open(encoding="utf-8-sig", newline="") as f:
        comments = []
        while (line := f.readline()).startswith("#"):
            comments.append(line.strip())
        columns = next(csv.reader([line]), [])
        if columns != ["time_s", "ch1_V", "ch2_V", "math_V"]:
            raise AssertionError(f"P8 requiere tiempo en segundos y tres trazas en voltios: {columns}")
        rows = [[float(cell) for cell in row] for row in csv.reader(f)]
        if len(rows) < 100 or any(len(row) != 4 or not all(map(math.isfinite, row)) for row in rows):
            raise AssertionError("P8: captura incompleta o con celdas no numéricas")
        return comments, rows


def ch1_frequency(rows: list[list[float]]) -> float:
    ts, vs = [r[0] for r in rows], [r[1] for r in rows]
    lo, hi = min(vs), max(vs)
    mid, threshold = (lo + hi) / 2, (hi - lo) * 0.08
    if threshold <= 0:
        return 0.0
    # Hysteresis rejects multiple crossings from dither close to zero.
    periods = []
    for sign in (1, -1):
        prev = sign * (vs[0] - mid)
        armed = prev <= -threshold
        strikes = []
        for i in range(1, len(ts)):
            cur = sign * (vs[i] - mid)
            if cur <= -threshold:
                armed = True
            if armed and prev < threshold <= cur:
                strikes.append(ts[i - 1] + (ts[i] - ts[i - 1]) * (threshold - prev) / (cur - prev))
                armed = False
            prev = cur
        periods.extend(b - a for a, b in zip(strikes, strikes[1:]))
    return len(periods) / sum(periods) if periods and sum(periods) > 0 else 0.0


def lab7_crossings(times: list[float], values: list[float]) -> list[float]:
    """Rising midpoint crossings; a Schmitt band rejects ADC dither."""
    lo, hi = min(values), max(values)
    mid, band = (lo + hi) / 2, 0.08 * (hi - lo)
    if band <= 0:
        return []
    armed = values[0] < mid - band
    result = []
    pending = None
    for i in range(1, len(times)):
        prev, cur = values[i - 1], values[i]
        if cur < mid - band:
            armed, pending = True, None
        if armed and prev < mid <= cur:
            pending = times[i - 1] + (times[i] - times[i - 1]) * (mid - prev) / (cur - prev)
        if cur >= mid + band and pending is not None:
            result.append(pending)
            armed, pending = False, None
    return result


def lab7_capture(mcp: StdioMcpClient, path: Path, ch2_on: bool):
    saved = mcp.call_tool("export_scope_csv", {"path": str(path)})
    if saved.get("saved") is not True or saved.get("bytes") != path.stat().st_size:
        raise AssertionError(f"Lab 7: no se guardó la adquisición GDS en {path.name}")
    with path.open(encoding="utf-8-sig", newline="") as f:
        reader = csv.DictReader(line for line in f if not line.startswith("#"))
        if reader.fieldnames != ["time_s", "ch1_V", "ch2_V", "math_V"]:
            raise AssertionError(f"Lab 7: unidades de captura incorrectas: {reader.fieldnames}")
        rows = list(reader)
    if len(rows) < 100 or any(row["math_V"] or bool(row["ch2_V"]) != ch2_on for row in rows):
        raise AssertionError("Lab 7: captura incompleta o canal oculto/Math publicado como una medida")
    ts = [float(row["time_s"]) for row in rows]
    ch1 = [float(row["ch1_V"]) for row in rows]
    ch2 = [float(row["ch2_V"]) for row in rows] if ch2_on else []
    dt = ts[1] - ts[0]
    if (dt <= 0 or not all(math.isfinite(v) for v in ts + ch1 + ch2)
            or any(abs(t - i * dt) > 1e-11 for i, t in enumerate(ts))):
        raise AssertionError("Lab 7: muestras no finitas o base de tiempo irregular")
    return ts, ch1, ch2


def lab7_screen(mcp: StdioMcpClient, path: Path) -> bool:
    saved = mcp.call_tool("export_scope_png", {"path": str(path)})
    png = path.read_bytes() if path.is_file() else b""
    return (saved.get("saved") is True and saved.get("bytes") == len(png) and len(png) > 1024
            and png.startswith(b"\x89PNG\r\n\x1a\n") and png[12:16] == b"IHDR")


def check_lab7(mcp: StdioMcpClient, check, temporary: Path) -> None:
    def scpi(command: str) -> str:
        result = mcp.call_tool("gds_scpi", {"command": command})
        if result.get("ok") is not True:
            raise AssertionError(f"Lab 7: SCPI no ejecutado: {command}: {result}")
        return result["reply"]

    def rejected(command: str) -> bool:
        payload = mcp.request("tools/call", {
            "name": "gds_scpi", "arguments": {"command": command},
        })["result"]
        return payload.get("isError") is True

    def snapshot() -> dict:
        result = mcp.call_tool("lab_state")
        if result.get("mode") != "live_3d":
            raise AssertionError("Lab 7: no se conectó al banco 3D vivo")
        return result

    def span(values: list[float]) -> float:
        return max(values) - min(values)

    prefix = "lab7_live3d"
    load = mcp.call_tool("load_tec_lab", {"lab_id": "lab7_divider_400"})
    baseline = load["state"]
    scpi(":TIM:SCAL 0.0005")
    scpi(":CHAN2:DISP OFF")  # Display off, not a disconnected physical probe.
    hidden = snapshot()["state"]
    ts, ch1, _ = lab7_capture(mcp, EVID_DIR / f"{prefix}_fig1_ch1.csv", ch2_on=False)
    edges = lab7_crossings(ts, ch1)
    if len(edges) < 3:
        raise AssertionError("Lab 7A: se requieren tres cruces homólogos y dos períodos observados")
    sdiv = hidden["scope"]["sdiv"]
    check(load.get("loaded_lab_id") == "lab7_divider_400" and not hidden["scope"]["ch2_on"]
          and all(hidden["scope"][key] == baseline["scope"][key] for key in ("tip2", "gnd2", "probe2"))
          and hidden["scope"]["coupling1"] == hidden["scope"]["coupling2"] == 0
          and sdiv == 0.0005 and ts[-1] > 0.002,
          "P7A: CH2 oculto sin quitar la sonda; CH1 en CC con al menos dos ciclos")
    pp1 = span(ch1)
    guide_reached = abs(pp1 - 10.0) <= 0.10  # Rúbrica de guía; no confundir con alcance del test.
    check(baseline["gen"]["vpp"] == 20.0 and not baseline["gen"]["load50"]
          and abs(pp1 - 10.0 * 800.0 / 850.0) < 0.10 and not guide_reached,
          f"P7A: CH1={pp1:.4f} Vpp de carga; meta de 10 Vpp NO ALCANZADA "
          "(generador 20 Vpp nominal en Hi-Z; la regresión no aprueba la rúbrica completa)")

    # Map actual exported sample positions to screen-relative cursor time.
    # The renderer spans its full 10 divisions from sample 0 to sample n-1.
    first, second = (sdiv * (10.0 * edge / ts[-1] - 5.0) for edge in edges[1:3])
    scpi(":CURS:SOUR CH1")
    scpi(":CURS:MOD H")
    scpi(f":CURS:H1P {1e6 * first:.9f}us")
    scpi(f":CURS:H2P {1e3 * second:.12f}ms")
    cursor = snapshot()["output"]["scope"]
    delta = float(scpi(":CURS:HDEL?"))
    hz = 1 / delta if delta > 0 else 0.0
    # La respuesta SCPI usa cuatro cifras significativas; la telemetría conserva precisión.
    check(abs(delta - (second - first)) < 6e-7 and abs(delta - 0.001) < 10e-6
          and cursor["cursor_dt"] is not None and abs(cursor["cursor_dt"] - (second - first)) < 5e-9
          and cursor["cursor_freq_hz"] is not None and abs(cursor["cursor_freq_hz"] - 1000.0) < 10,
          f"P7A: Δt={delta * 1e3:.5f} ms y f={hz:.2f} Hz, cruces medidos de CH1")
    invalid_units = rejected(":CURS:H1P 1V")
    invalid_range = rejected(":CURS:H2P 3ms")  # +/-2.5 ms at 500 us/div
    after_invalid = float(scpi(":CURS:HDEL?"))
    scpi(f":CURS:H1P {second:.12f}")
    scpi(f":CURS:H2P {first:.12f}")
    check(invalid_units and invalid_range and after_invalid == delta
          and abs(float(scpi(":CURS:HDEL?")) + delta) < 5e-9,
          "P7A: rechaza unidad V y tiempo fuera de pantalla sin mover cursores; invertir orden invierte signo")
    scpi(f":CURS:H1P {first:.12f}")
    scpi(f":CURS:H2P {second:.12f}")
    check(lab7_screen(mcp, EVID_DIR / f"{prefix}_fig1_cursors.png"), "P7A: pantalla GDS de los cursores")
    scpi(":CURS:MOD OFF")
    scpi(":CHAN2:DISP ON")

    pot = next(part for part in baseline["comps"] if part["id"] == "P1")
    previous_ch1 = pp1
    for anti, position, scale2, target, phase in [
        (False, .52125, .05, .4, 0.0),
        (True, .4575, .1, .8, 180.0),
    ]:
        if anti:
            # Same board and terminal C, only the pot wiper and range change.
            args = {key: pot[key] for key in ("id", "kind", "a", "b", "c", "nominal", "tol_pct", "tag")}
            mcp.call_tool("place_component", {**args, "pot_pos": position})
        scpi(f":CHAN2:SCAL {scale2}")
        label = "800mV" if anti else "400mV"
        now = snapshot()
        st, scope_output = now["state"], now["output"]["scope"]
        s = st["scope"]
        p1 = next(p for p in st["comps"] if p["id"] == "P1")
        ts, v1, v2 = lab7_capture(mcp, EVID_DIR / f"{prefix}_fig1_{label}.csv", ch2_on=True)
        c1, c2 = lab7_crossings(ts, v1), lab7_crossings(ts, v2)
        if len(c1) < 3 or len(c2) < 3:
            raise AssertionError(f"P7A {label}: faltan cruces de las dos señales adquiridas")
        period = (c1[-1] - c1[0]) / (len(c1) - 1)
        # The +/−180-degree branch wraps; circularly average phase, not time.
        angles = [2 * math.pi * (min(c2, key=lambda t: abs(t - t1)) - t1) / period for t1 in c1[1:-1]]
        measured = math.degrees(math.atan2(fmean(map(math.sin, angles)), fmean(map(math.cos, angles))))
        mean1, mean2 = fmean(v1), fmean(v2)
        cov = fmean((u - mean1) * (v - mean2) for u, v in zip(v1, v2))
        phase21 = scope_output["phase_21_deg"]
        check(st["wires"] == baseline["wires"] and st["gen"] == baseline["gen"]
              and [(p["id"], p["a"], p["b"], p["c"]) for p in st["comps"]]
                  == [(p["id"], p["a"], p["b"], p["c"]) for p in baseline["comps"]]
              and p1["pot_pos"] == position and s["ch2_on"] and not s["invert2"]
              and s["coupling1"] == s["coupling2"] == 0 and s["vdiv2"] == scale2
              and abs(span(v1) - previous_ch1) < 0.10 and abs(span(v2) - target) <= .015
              and abs(math.remainder(measured - phase, 360.0)) < 5.0
              and phase21 is not None and abs(math.remainder(phase21 - measured, 360.0)) < 5.0
              and abs(math.remainder(phase21 - phase, 360.0)) <= 2.0
              and (cov < 0 if anti else cov > 0),
              f"P7A {label}: CH2={span(v2):.4f} Vpp, fase de CSV={measured:.2f}°, "
              f"panel={phase21}°, escala {scale2 * 1000:g} mV/div, P1={position}")
        check(lab7_screen(mcp, EVID_DIR / f"{prefix}_fig1_{label}.png"), f"P7A {label}: pantalla GDS")

    load = mcp.call_tool("load_tec_lab", {"lab_id": "lab7_xy_guide"})
    mcp.call_tool("set_scope_xy", {"enabled": False})
    scpi(":CHAN2:INV OFF")
    t_raw, x_raw, y_raw = lab7_capture(mcp, temporary / "lab7_fig2_yt_raw.csv", ch2_on=True)
    scpi(":CHAN2:INV ON")
    scpi(":CURS:SOUR CH1")
    scpi(":CURS:MOD H")
    scpi(":CURS:H1P -1ms")
    scpi(":CURS:H2P 1ms")
    yt_delta = float(scpi(":CURS:HDEL?"))
    live = mcp.call_tool("set_scope_xy", {"enabled": True})
    sc, out = live["state"]["scope"], live["output"]["scope"]
    ts, x, y = lab7_capture(mcp, EVID_DIR / f"{prefix}_fig2_xy.csv", ch2_on=True)
    # X measures VR1, not amperes. The given 1 kOhm lets us derive the
    # conduction current in the chosen diode orientation: I_D = -X / 1000.
    # Compare as synchronous pairs, not two independently measured Vpp.
    lsb = 5 / 128
    reconstructed = [1.05 * a + b for a, b in zip(x, y)]
    freq = ch1_frequency([[t, v] for t, v in zip(ts, reconstructed)])
    max_invert_err = max(abs(a + b) for a, b in zip(y_raw, y))
    check(load.get("loaded_lab_id") == "lab7_xy_guide" and live.get("mode") == "live_3d"
          and sc["xy_mode"] and sc["earth_isolated"] and sc["invert2"] and sc["vdiv1"] == sc["vdiv2"] == 5
          and sc["tip1"] == "H:1:1" and sc["tip2"] == "H:1:21"
          and sc["gnd1"] == "H:1:11" and sc["gnd2"] == "H:2:11"
          and out["xy_count"] == len(ts) == len(x_raw) == len(y_raw) and ts == t_raw
          and max(abs(a - b) for a, b in zip(x_raw, x)) <= 3 * lsb and max_invert_err <= 3 * lsb
          and any(a < -8.0 and -.9 < b < -.45 for a, b in zip(x, y))
          and any(abs(a) <= 3 * lsb and b > 8.5 for a, b in zip(x, y))
          and max(map(abs, x + y)) < 4 * 5 and abs(freq - 100) < 3 and abs(span(reconstructed) - 20) < .45,
          f"P7B: XY n={out['xy_count']}, X/Y en V, frecuencia reconstruida {freq:.2f} Hz, "
          f"error máximo de inversión CH2={max_invert_err:.5f} V; puntos de corte y conducción distintos")
    check(abs(yt_delta - .002) < 1e-9 and out["cursor_dt"] is None and rejected(":CURS:HDEL?")
          and lab7_screen(mcp, EVID_DIR / f"{prefix}_fig2_xy.png"),
          "P7B: captura PNG XY y no presenta un Δt de YT en modo XY")


def rectifier_channels(path: Path, reference: bool) -> tuple[list[float], list[float]]:
    with path.open(encoding="utf-8-sig", newline="") as file:
        rows = list(csv.DictReader(line for line in file if not line.startswith("#")))
    live = [float(row["ch2_V"]) for row in rows]
    saved = [float(row["ref1_V"]) for row in rows] if reference else []
    return live, saved


def main() -> int:
    if not LAB_3D.is_file():
        print(f"FAIL: falta {LAB_3D}")
        return 1
    EVID_DIR.mkdir(parents=True, exist_ok=True)
    port = free_port()
    fails = 0

    def check(cond: bool, msg: str) -> None:
        nonlocal fails
        print(("OK  : " if cond else "FAIL: ") + msg)
        if not cond:
            fails += 1

    with tempfile.TemporaryDirectory(prefix="lab3d_ref_") as td:
        gui = subprocess.Popen(
            [str(LAB_3D), "--capture-session", "--control-port", str(port), "--quality", "light", "--size", "1280x720"],
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
        )
        mcp = None
        try:
            hurl = f"http://127.0.0.1:{port}/health"
            mcp_url = f"http://127.0.0.1:{port}/mcp"
            deadline = time.monotonic() + 25.0
            ready = False
            while time.monotonic() < deadline:
                if gui.poll() is not None:
                    raise RuntimeError(f"lab_3d salio ({gui.returncode}): {gui.stderr.read()}")
                try:
                    opener = urllib.request.build_opener(urllib.request.ProxyHandler({}))
                    with opener.open(hurl, timeout=1.5) as resp:
                        if json.loads(resp.read().decode("utf-8")).get("status") == "ok":
                            ready = True
                            break
                except Exception:
                    time.sleep(0.2)
            check(ready, f"lab_3d.exe /health listo en puerto {port}")

            env = os.environ.copy()
            env["LAB_LIVE_URL"] = mcp_url
            mcp = StdioMcpClient(env)
            mcp.request("initialize")
            names = {tool["name"] for tool in mcp.request("tools/list")["result"]["tools"]}
            check({"lab_state", "load_tec_lab", "scope_save_reference", "scope_compare_reference",
                   "export_scope_csv", "export_scope_png", "set_scope_math", "place_component",
                   "gds_scpi", "set_scope_xy"} <= names,
                  "MCP en vivo publica el contrato de estado, medidas, referencia y exportación")

            # 1. Mesa vacia
            s0 = mcp.call_tool("clear_breadboard")
            check(len(s0["state"]["comps"]) == 0 and len(s0["state"]["wires"]) == 0,
                  "Mesa 3D completamente vacia (0 componentes, 0 cables)")

            # 2. Montar Lab 10 (RL=1k) y guardar referencia R1
            mcp.call_tool("load_tec_lab", {"lab_id": "lab10_bridge_rectifier"})
            ref = mcp.call_tool("scope_save_reference", {"slot": 1, "channel": 2, "label": "RL=1k"})
            check(ref.get("ok") is True and ref.get("samples", 0) >= 100 and ref.get("meanV", 0.0) > 5.0,
                  f"R1 guardada desde CH2 (RL=1k): Vmed={ref.get('meanV')}V Vpp={ref.get('vppV')}V n={ref.get('samples')}")
            baseline_csv = Path(td) / "lab10_ref_1k.csv"
            baseline_export = mcp.call_tool("export_scope_csv", {"path": str(baseline_csv)})
            baseline, captured_ref = rectifier_channels(baseline_csv, reference=True)
            check(baseline_export.get("saved") is True and baseline == captured_ref and len(baseline) == ref["samples"],
                  "R1 conserva exactamente la captura CH2 de 1 kOhm")

            # 3. Modificar RL en vivo de 1 kOhm a 5 kOhm sobre el banco activo
            snapshot = mcp.call_tool("lab_state")
            check(snapshot.get("mode") == "live_3d", "lab_state inspecciona el banco 3D, no un escenario CLI")
            st_cur = snapshot["state"]
            rl_comp = next((c for c in st_cur["comps"] if c["id"] == "RL" or c.get("tag") == "RL"), None)
            check(rl_comp is not None, f"Componente RL localizada en banco vivo: {rl_comp['id'] if rl_comp else None}")
            if rl_comp is not None:
                check(rl_comp["nominal"] == 1000.0, "RL de referencia es 1 kOhm")
                mcp.call_tool("place_component", {
                    "id": rl_comp["id"],
                    "kind": "R",
                    "a": rl_comp["a"],
                    "b": rl_comp["b"],
                    "nominal": 5000.0,
                    "tol_pct": 0.0,
                    "tag": "RL",
                })
            edited = mcp.call_tool("lab_state")["state"]
            settings = ("sdiv", "vdiv2", "offset2_div", "coupling2", "probe2", "screen_attn2",
                        "invert2", "acq_mode", "acq_highres", "tip2", "gnd2")
            sc = edited["scope"]
            same_scale = all(sc[key] == st_cur["scope"][key] for key in settings)
            rl_after = next((c for c in edited["comps"] if c["id"] == "RL"), {})
            cmp_r = mcp.call_tool("scope_compare_reference", {"slot": 1, "channel": 2, "action": "compare"})
            mean1, mean5 = cmp_r["refMeanV"], cmp_r["liveMeanV"]
            pp1, pp5 = cmp_r["refVppV"], cmp_r["liveVppV"]
            check(same_scale and sc["coupling2"] == 0 and rl_after.get("nominal") == 5000.0
                  and rl_comp is not None and (rl_after["a"], rl_after["b"]) == (rl_comp["a"], rl_comp["b"])
                  and cmp_r.get("ok") is True and cmp_r["label"] == ref["label"] and cmp_r["liveChannel"] == 2
                  and math.isclose(mean1, ref["meanV"], abs_tol=1e-9)
                  and math.isclose(pp1, ref["vppV"], abs_tol=1e-9)
                  and 6.9 < mean1 < 7.2 and 7.7 < mean5 < 8.1 and mean5 - mean1 > 0.6
                  and math.isclose(cmp_r["deltaMeanV"], mean5 - mean1, abs_tol=1e-9),
                  f"Comparación CC (misma escala y retorno) R1(1k)→CH2(5k): Vmed {mean1:.4f}→{mean5:.4f} V")

            # 4. Exportar CSV comparativo y verificar columna ref1_V
            csv_path = EVID_DIR / "lab10_live3d_ref_compare.csv"
            exp_r = mcp.call_tool("export_scope_csv", {"path": str(csv_path)})
            csv_text = csv_path.read_text(encoding="utf-8") if csv_path.is_file() else ""
            check(exp_r.get("saved") is True
                  and "# ref1_label=RL=1k" in csv_text
                  and "time_s,ch1_V,ch2_V,math_V,ref1_V" in csv_text,
                  f"CSV vivo exportado con columna ref1_V ({csv_path.stat().st_size if csv_path.is_file() else 0} B)")
            live, stored = rectifier_channels(csv_path, reference=True)
            compared_n = len(live)
            # The panel averages after excluding its initial 1% of samples.
            cut = compared_n // 100 if compared_n > 100 else 0
            check(compared_n >= 100 and stored == baseline and compared_n == ref["samples"] == cmp_r["comparedSamples"]
                  and math.isclose(mean1, fmean(stored[cut:]), abs_tol=1e-8)
                  and math.isclose(mean5, fmean(live[cut:]), abs_tol=1e-8),
                  "CSV compara la misma referencia 1k y la traza 5k, íntegramente, con las medias del GDS")

            # Mirror the software front-end, not a claim about a calibrated
            # physical oscilloscope. Source: acquireScopeChannel (engine.cpp)
            # and the probe settings applied by acquireWindow (lab_circuit.cpp).
            mode = sc["acq_mode"] or (3 if sc["acq_highres"] else 0)
            vdiv = sc["vdiv2"]
            lsb = 8.0 * vdiv / (1024 if mode == 3 else 256)
            shift = sc["offset2_div"] * vdiv
            sigma = vdiv * (0.004 if sc["acq_highres"] else 0.012) * {2: 0.25, 3: 0.35}.get(mode, 1.0)
            lattice = all(abs((v + shift) / lsb - round((v + shift) / lsb)) < 1e-7
                          and abs(v + shift) < 4.2 * vdiv - 0.5 * lsb for v in stored + live)
            c = next(p["nominal"] for p in edited["comps"] if p["id"] == "C_FLT")
            f = edited["gen"]["freq"]
            # First-order discharge estimate for 2*f charging peaks; not a
            # measurement. The raw/detrended physical test is separate:
            # tests/el2110_empty_bench_guides_tests.cpp::testLab10.
            discharge = max(mean1 / 1000.0, mean5 / 5000.0) / (2.0 * f * c)
            resolved = pp1 > 0 and pp5 < pp1 * 0.55 and pp1 - pp5 > lsb
            limited = (discharge < lsb and abs(pp1 - pp5) <= 0.5 * lsb
                       and 0.0 < max(pp1, pp5) <= 6.0 * sigma + lsb + 1e-9)
            check(lattice and (resolved or limited),
                  f"Rizado ADC {'diferenciado en pantalla' if resolved else 'NO RESUELTO' if limited else 'no explicado'}: "
                  f"{pp1 * 1000:.1f}→{pp5 * 1000:.1f} mVpp; "
                  f"paso {lsb * 1000:.1f} mV, descarga estimada ≤{discharge * 1000:.1f} mV. "
                  "El contraste de rizado físico se verifica por separado en testLab10 C++.")

            # 5. Capturar pantalla PNG real del GDS-1202B con superposicion R1
            png_path = EVID_DIR / "lab10_gds_ref1_overlay.png"
            scr = mcp.call_tool("read_screen", {"instrument": "scope", "path": str(png_path)})
            check(png_path.is_file() and png_path.stat().st_size > 10000 and scr.get("instrument") == "scope",
                  f"Captura pantalla GDS-1202B con R1 guardada ({png_path.stat().st_size if png_path.is_file() else 0} B)")

            # 6. Limpiar referencia y confirmar CSV vuelve al formato base sin ref1_V
            clr = mcp.call_tool("scope_compare_reference", {"slot": 0, "action": "clear"})
            plain_csv = Path(td) / "plain.csv"
            mcp.call_tool("export_scope_csv", {"path": str(plain_csv)})
            plain_txt = plain_csv.read_text(encoding="utf-8")
            check(clr.get("ok") is True and "ref1_V" not in plain_txt and "time_s,ch1_V,ch2_V,math_V\n" in plain_txt,
                  "Limpiar Ref restaura CSV base sin columna ref1_V (retrocompatibilidad 100%)")

            # 7. P8A/B: los generadores no tienen la misma consigna. Fig. 1
            # mide Vin a 10 V pico; Fig. 2 mide VR a 10 Vpp e invierte CH2.
            # Se cargan los fixtures de las figuras, no se pretende cubrir
            # el montaje manual ni la utilización de Excel.
            for b in (False, True):
                part = "B" if b else "A"
                lab_id = "lab8_rc_math_b" if b else "lab8_rc_math"
                mode = 2 if b else 1
                loaded = mcp.call_tool("load_tec_lab", {"lab_id": lab_id})
                mcp.call_tool("set_scope_math", {"mode": "off"})
                state = mcp.call_tool("set_scope_math", {"mode": "ch1+ch2" if b else "ch1-ch2"})
                sc = state["state"]["scope"]
                output = state["output"]["scope"]
                check(loaded.get("loaded_lab_id") == lab_id and state.get("mode") == "live_3d"
                      and sc["math_mode"] == mode and sc["invert2"] is b and sc["earth_isolated"] is b
                      and sc["coupling1"] == sc["coupling2"] == 1
                      and sc["vdiv1"] == sc["vdiv2"] == 5
                      and output["ch1_connected"] and output["ch2_connected"] and output["math_unit"] == "V",
                      f"P8{part}: figura, escala, CA, referencia y Math correctos en el banco vivo")
                csv_path = EVID_DIR / f"lab8_live3d_fig{mode}_math.csv"
                png_path = EVID_DIR / f"lab8_live3d_fig{mode}_math.png"
                csv_result = mcp.call_tool("export_scope_csv", {"path": str(csv_path)})
                png_result = mcp.call_tool("export_scope_png", {"path": str(png_path)})
                comments, rows = scope_samples(csv_path)
                dt = rows[1][0] - rows[0][0]
                regular = dt > 0 and all(math.isclose(row[0], i * dt, abs_tol=1e-12) for i, row in enumerate(rows))
                error = max(abs(m - (c1 + c2 if b else c1 - c2)) for _, c1, c2, m in rows)
                _, ch1, ch2, math_v = zip(*rows)
                pp1, pp2, span = (max(v) - min(v) for v in (ch1, ch2, math_v))
                f = ch1_frequency(rows)
                check(csv_result.get("saved") is True and csv_result.get("bytes") == csv_path.stat().st_size
                      and any(f"math_mode={mode}" in line and f"iso_trafo={int(b)}" in line for line in comments)
                      and regular and len(rows) * dt >= 200e-6 - 1e-10 and abs(f - 10_000) < 200
                      and error < 1e-9 and abs(pp1 - (10 if b else 20)) < (0.3 if b else 0.5)
                      and abs(pp2 - (15.9155 if b else 16.73)) < 0.5
                      and abs(span - (18.7964 if b else 10.64)) < 0.55
                      and math.isclose(span, output["math_span"], abs_tol=0.001),
                      f"P8{part}: CSV {len(rows)} filas, f={f:.1f} Hz, CH1/CH2/Math "
                      f"{pp1:.4f}/{pp2:.4f}/{span:.4f} Vpp, residuo {error:g} V")
                png = png_path.read_bytes() if png_path.is_file() else b""
                check(png_result.get("saved") is True and png_result.get("bytes") == len(png) and len(png) > 1024
                      and png.startswith(b"\x89PNG\r\n\x1a\n") and png[12:16] == b"IHDR",
                      f"P8{part}: PNG de la captura del osciloscopio ({len(png)} B)")
            check_lab7(mcp, check, Path(td))
        finally:
            if mcp is not None:
                mcp.close()
            gui.terminate()
            try:
                gui.wait(timeout=8)
            except Exception:
                gui.kill()

    print(f"LAB3D_SCOPE_REF_AND_GUIDES: fails={fails}")
    return 0 if fails == 0 else 1


if __name__ == "__main__":
    raise SystemExit(main())
