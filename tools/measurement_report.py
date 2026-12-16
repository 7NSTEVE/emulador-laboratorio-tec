#!/usr/bin/env python3
"""Registro local y determinista de las mediciones del laboratorio.

python tools/measurement_report.py --out-dir build/test-results/informe salida.json [otra.json ...]
Entradas: lab_cli --out, evaluación TEC guardada (evaluate_tec_lab / load_tec_lab),
respuesta JSON-RPC de esas herramientas, o verificacion-mediciones.json del Lab 10.
El orden de archivos define el orden del registro; no se infieren horas de captura.
Para un solo archivo se admite --theory calculo.json, por ejemplo:
{"source":"Divisor ideal: Vin * R2 / (R1 + R2)",
 "values":{"scope.ch1_mean":{"value":5,"unit":"V"}}}
La teoría no sustituye la rúbrica ni se usa para inventar aprobaciones.
"""
from __future__ import annotations

import argparse
import hashlib
import html
import json
import math
from pathlib import Path


def require(condition, message):
    if not condition:
        raise ValueError(message)


def number(value):
    require(type(value) in (int, float) and math.isfinite(value), "Número no válido")
    return value


def string(value):
    require(isinstance(value, str) and value.strip(), "Falta texto o unidad")
    return value


def load(path):
    raw = path.read_bytes()
    source = {"name": path.name, "sha256": hashlib.sha256(raw).hexdigest()}
    data = json.loads(raw.decode("utf-8-sig"))
    require(isinstance(data, dict), "Se esperaba un objeto JSON")
    return source, data


def comparison(measured, reference):
    delta = None if measured is None else number(measured - reference)
    relative = None if delta is None or reference == 0 else number(abs(delta / reference) * 100)
    return {"value": reference, "delta": delta, "relative_pct": relative}


def rubric(ev, audit=False):
    checks = ev.get("checks")
    require(isinstance(checks, list) and checks, "Evaluación vacía")
    rows = []
    seen = set()
    for field in checks:
        require(isinstance(field, dict), "Criterio no válido")
        key = string(field["metricId"])
        require(key not in seen, f"Métrica duplicada: {key}")
        seen.add(key)
        unit = string(field["unit"])
        measured = field["measured"]
        if measured is not None:
            number(measured)
        passed = field["passed"]
        require(type(passed) is bool and not (passed and measured is None),
                f"Resultado incompatible con la lectura: {key}")
        reference = number(field["expected"])
        rows.append({"metric": key, "label": string(field["label"]), "measured": measured,
                     "unit": unit, "passed": passed, "criterion": string(field["criterionText"])
                     if field.get("criterionText") else "",
                     "reference": comparison(measured, reference) if unit != "bool"
                     else {"value": reference, "delta": None, "relative_pct": None}})
    count = sum(r["passed"] for r in rows)
    if audit:
        # This file reports the QA check, not the full evaluation envelope.
        # Never use its outer 'passed' as the student's grade.
        return {"title": "Lab 10 · Comprobación de la rúbrica", "kind": "Extracto de verificación",
                "rows": rows, "passed": None}
    require(type(ev["passed"]) is bool and type(ev["totalCount"]) is int
            and type(ev["passedCount"]) is int and ev["totalCount"] == len(rows)
            and ev["passedCount"] == count and (not ev["passed"] or count == len(rows)),
            "El resumen de evaluación no concuerda con sus criterios")
    return {"title": string(ev["title"]), "lab_id": string(ev["labId"]),
            "kind": "Evaluación TEC", "rows": rows, "passed": ev["passed"]}


def instrument_output(data):
    require(data.get("ok") is True, "La simulación no produjo una salida válida")
    scope, dmm = data["scope"], data["dmm"]
    require(isinstance(scope, dict) and isinstance(dmm, dict), "Faltan los instrumentos")
    rows = []
    for channel in ("ch1", "ch2"):
        reason = ("Sonda desconectada" if scope[channel + "_connected"] is not True else
                  "Canal desactivado" if scope[channel + "_on"] is not True else
                  "Adquisición detenida" if scope["run"] is not True else "")
        for suffix, label, unit in (("mean", "Media", "V"), ("vpp", "Pico a pico", "Vpp"),
                                    ("rms", "Valor eficaz", "Vrms"), ("freq", "Frecuencia", "Hz")):
            key = channel + "_" + suffix
            if key not in scope:
                continue
            reading = scope[key]
            why = reason
            if not why and (reading is None or (suffix == "freq" and reading == 0)):
                why = "Sin lectura"
            rows.append({"metric": "scope." + key, "label": channel.upper() + " · " + label,
                         "unit": unit, "measured": None if why else number(reading),
                         "criterion": why, "passed": None})
    # 'value' uses SI, but 'unit' follows the displayed scale: e.g. 0.0151 A vs 15.103 mA.
    display = dmm["formatted"]
    why = ("Puntas desconectadas" if dmm["connected"] is not True else
           "Borne incorrecto" if dmm.get("jack_mismatch") else
           "Fuera de rango" if dmm["overload"] or display == "OL" else
           "Sin lectura" if display in ("----", "", None) else "")
    mode = string(dmm["mode"])
    flags = " ".join(k.upper() for k in ("hold", "rel") if dmm.get(k))
    rows.append({"metric": "dmm.formatted", "label": f"Multímetro · {mode} {flags}".strip(),
                 "measured": None if why else number(float(string(display))),
                 "display": None if why else display, "unit": "" if why else string(dmm["unit"]),
                 "criterion": why, "passed": None})
    title = data.get("tec_lab_id") or f"Preajuste {data['preset_id']}"
    settings = {k: scope[k] for k in ("sdiv", "probe1", "probe2", "screen_attn1", "screen_attn2",
                                      "vdiv1", "vdiv2", "aliased") if k in scope}
    return {"title": string(title), "kind": "Instrumentos simulados", "rows": rows, "passed": None,
            "solver": data.get("solver", {}).get("active"), "scope_settings": settings}


def snapshot(path):
    source, data = load(path)
    if data.get("jsonrpc") == "2.0":
        contents = data["result"]["content"]
        require(len(contents) == 1 and contents[0]["type"] == "text", "Respuesta MCP ambigua")
        data = json.loads(contents[0]["text"])
    if isinstance(data.get("checks"), dict) and "rubrica_lab10_recalculo" in data["checks"]:
        record = rubric(data["checks"]["rubrica_lab10_recalculo"], audit=True)
    elif "evaluation" in data or "checks" in data:
        record = rubric(data.get("evaluation", data))
        if "loaded_lab_id" in data:
            require(data["loaded_lab_id"] == record["lab_id"], "Práctica y rúbrica distintas")
    else:
        record = instrument_output(data.get("output", data))
    return {"source": source, **record}


def add_theory(record, path):
    source, theory = load(path)
    values = theory["values"]
    require(isinstance(values, dict) and values, "Faltan valores teóricos")
    rows = {row["metric"]: row for row in record["rows"]}
    for metric, target in values.items():
        require(metric in rows, f"Métrica teórica desconocida: {metric}")
        row = rows[metric]
        require(target["unit"] == row["unit"] and row["unit"] not in ("", "bool"),
                f"Unidades no comparables: {metric}")
        row["theory"] = comparison(row["measured"], number(target["value"]))
    record["theory_source"] = {**source, "description": string(theory["source"])}


def fmt(value, unit, precision=10):
    if value is None:
        return "Sin lectura"
    if unit == "bool":
        return "Sí" if value > .5 else "No"
    return f"{value:.{precision}g}".replace(".", ",") + " " + unit


def render(record):
    esc = html.escape
    parts = ["""<!doctype html><html lang="es"><meta charset="UTF-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>Registro de mediciones · EL-2110</title>
<style>
body{margin:3% auto;padding:0 4%;max-width:1080px;font:16px/1.5 system-ui;color:#15293b}
header{font-weight:650;font-size:.82rem;letter-spacing:.09em;color:#075d51}footer{font-size:.9rem;color:#455869}
h1,h2{line-height:1.2}h2{margin:0}p{max-width:78ch}
section{margin-top:2em;border-top:3px solid #16766f;padding:1.2em 0}
small,code{display:block;font-size:.83rem;color:#455869;overflow-wrap:anywhere}
div{overflow-x:auto}table{border-collapse:collapse;width:100%;margin:1em 0}
td,th{padding:.75em .65em;text-align:left;border-bottom:1px solid #d1dce2;vertical-align:top}
thead{background:#ebf3f5}td{font-variant-numeric:tabular-nums}b{color:#075d51}.fail{color:#972f19}
@media print{body{font-size:10pt;max-width:none;padding:0}div{overflow:visible}tr{break-inside:avoid}}
</style><body><header>EL-2110 · LABORATORIO VIRTUAL</header><h1>Registro de mediciones</h1>
<p>Resultados de simulación, no mediciones de equipos físicos. La referencia de la rúbrica
no es el límite de aceptación. El resultado se conserva tal como lo emitió el evaluador.</p>"""]
    for i, run in enumerate(record["runs"], 1):
        rows = run["rows"]
        valid = sum(r["measured"] is not None for r in rows)
        result = f"{valid}/{len(rows)} lecturas disponibles"
        if any(r["passed"] is not None for r in rows):
            result += f" · {sum(r['passed'] is True for r in rows)}/{len(rows)} criterios cumplidos"
        if run["passed"] is not None:
            result += " · Aprobado" if run["passed"] else " · No aprobado"
        parts.append(f'<section><small>{i:02} · {esc(run["kind"])}</small><h2>{esc(run["title"])}</h2><p>{result}</p>')
        if run.get("scope_settings", {}).get("aliased"):
            parts.append('<p class="fail">El osciloscopio detectó aliasing. Revise el muestreo.</p>')
        if run.get("solver"):
            parts.append("<small>Motor activo: " + esc(string(run["solver"])) + "</small>")
        if "theory_source" in run:
            parts.append("<p>Cálculo teórico: " + esc(run["theory_source"]["description"]) + "</p>")
        parts.append("<div><table><thead><tr><th>Magnitud</th><th>Lectura</th><th>Comparación</th>"
                     "<th>Criterio y resultado</th></tr></thead><tbody>")
        for row in rows:
            unit = row["unit"]
            shown = (row["display"].replace(".", ",") + " " + unit if row.get("display")
                     else fmt(row["measured"], unit))
            comparisons = []
            for key, label in (("reference", "Ref."), ("theory", "Teoría")):
                if key not in row:
                    continue
                ref = row[key]
                line = label + " " + fmt(ref["value"], unit)
                if ref["delta"] is not None:
                    line += " · Δ " + fmt(ref["delta"], unit)
                    if ref["relative_pct"] is not None:
                        line += " · " + fmt(ref["relative_pct"], "%", precision=5)
                comparisons.append(esc(line))
            verdict = {True: "<b>Cumple</b>", False: '<b class="fail">No cumple</b>', None: ""}[row["passed"]]
            parts.append(f'<tr><th scope="row">{esc(row["label"])}<code>{esc(row["metric"])}</code></th>'
                         f'<td>{esc(shown)}</td><td>{"<br>".join(comparisons) or "—"}</td>'
                         f'<td>{verdict}<small>{esc(row["criterion"])}</small></td></tr>')
        parts.append("</tbody></table></div>")
        for key in ("source", "theory_source"):
            if key in run:
                source = run[key]
                parts.append(f'<code>{esc(source["name"])} · SHA-256 {source["sha256"]}</code>')
        parts.append("</section>")
    parts.append("<footer>Δ = lectura − valor de comparación. Desvío relativo = |Δ / valor| × 100; "
                 "no se calcula para valor cero. El orden corresponde a los archivos suministrados.</footer></body></html>")
    return "\n".join(parts) + "\n"


def generate(inputs, out_dir, theory=None):
    require(inputs and (not theory or len(inputs) == 1), "La teoría requiere una única entrada")
    report = {"schema": "tec.measurements.v1", "runs": [snapshot(p) for p in inputs]}
    if theory:
        add_theory(report["runs"][0], theory)
    files = {"registro.json": json.dumps(report, ensure_ascii=False, allow_nan=False, indent=2) + "\n",
             "informe.html": render(report)}
    out_dir.mkdir(parents=True, exist_ok=True)
    for name, content in files.items():
        dest = out_dir / name
        if dest.exists():
            require(dest.read_bytes() == content.encode("utf-8"),
                    f"El destino contiene otro registro: {name}. Elija otro directorio.")
    for name, content in files.items():
        dest = out_dir / name
        if not dest.exists():
            with dest.open("xb") as f:
                f.write(content.encode("utf-8"))
    return report


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("inputs", nargs="+", type=Path)
    parser.add_argument("--out-dir", required=True, type=Path)
    parser.add_argument("--theory", type=Path)
    args = parser.parse_args()
    try:
        report = generate(args.inputs, args.out_dir, args.theory)
    except (OSError, ValueError, KeyError, TypeError, AttributeError, OverflowError, IndexError) as err:
        parser.error(f"No se pudo crear el registro: {err}")
    print(f"{len(report['runs'])} captura(s) en {args.out_dir}: registro.json e informe.html")


if __name__ == "__main__":
    main()
