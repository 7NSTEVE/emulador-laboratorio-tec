"""Small versioned circuit interchange for H1; not an MS14/PDS writer."""
import copy
import json
import math
from pathlib import Path

SCHEMA = "tec.dc-circuit/1"
LIMIT = 96


def canonical(project):
    """Validate the neutral subset and preserve all JSON fields without guessing."""
    if not isinstance(project, dict) or project.get("schema") != SCHEMA:
        raise ValueError("unsupported circuit schema")
    ground = project.get("reference")
    nets = project.get("nets")
    parts = project.get("components")
    if not isinstance(nets, list) or not 1 <= len(nets) <= LIMIT:
        raise ValueError("invalid number of nets")
    if not isinstance(parts, list) or not 1 <= len(parts) <= LIMIT:
        raise ValueError("invalid number of components")
    ids = [n.get("id") if isinstance(n, dict) else None for n in nets]
    if any(not isinstance(x, str) or not x.strip() for x in ids):
        raise ValueError("empty net identifier")
    if len(set(ids)) != len(ids) or ground not in ids:
        raise ValueError("duplicates or missing reference")
    seen = set()
    for c in parts:
        if not isinstance(c, dict):
            raise ValueError("invalid component record")
        name, kind, value, pins = (c.get(k) for k in ("id", "kind", "value", "pins"))
        if not isinstance(name, str) or not name.strip() or name in seen:
            raise ValueError("missing or duplicate component identifier")
        seen.add(name)
        if kind not in ("R", "V"):
            raise ValueError("component kind not in this pilot subset")
        if type(value) not in (int, float) or abs(value) > 1e15 or not math.isfinite(value):
            raise ValueError("invalid component value")
        if kind == "R" and value < 1e-12:
            raise ValueError("resistance below supported range")
        if not isinstance(pins, list) or len(pins) != 2 or any(p not in ids for p in pins) or pins[0] == pins[1]:
            raise ValueError("invalid or unresolved pin connection")
    out = copy.deepcopy(project)
    out["nets"].sort(key=lambda n: n["id"])
    out["components"].sort(key=lambda c: c["id"])
    json.dumps(out, allow_nan=False)
    return out


def edit_value(project, component_id, value):
    out = canonical(project)
    for c in out["components"]:
        if c["id"] == component_id:
            c["value"] = value
            return canonical(out)
    raise ValueError("unknown component")


def solve(project):
    p = canonical(project)
    node_ids = [x["id"] for x in p["nets"] if x["id"] != p["reference"]]
    ix = {k: j for j, k in enumerate(node_ids)}
    v_ids = [c["id"] for c in p["components"] if c["kind"] == "V"]
    vi = {k: j + len(ix) for j, k in enumerate(v_ids)}
    n = len(ix) + len(vi)
    a = [[0.0] * (n + 1) for _ in range(n)]
    for c in p["components"]:
        x, y = (ix.get(pin) for pin in c["pins"])
        if c["kind"] == "V":
            j = vi[c["id"]]
            for node, sign in ((x, 1.0), (y, -1.0)):
                if node is not None:
                    a[node][j] += sign
                    a[j][node] += sign
            a[j][-1] = c["value"]
        else:
            g = 1.0 / c["value"]
            for node, other in ((x, y), (y, x)):
                if node is not None:
                    a[node][node] += g
                    if other is not None:
                        a[node][other] -= g
    original = [row.copy() for row in a]
    # Normalize each row to use a pivot threshold insensitive to units.
    for row in a:
        top = max(abs(x) for x in row[:-1])
        if top:
            for j in range(n + 1):
                row[j] /= top
    for i in range(n):
        pivot = max(range(i, n), key=lambda row: abs(a[row][i]))
        if abs(a[pivot][i]) < 1e-14:
            raise ValueError("singular or ill-conditioned circuit")
        a[i], a[pivot] = a[pivot], a[i]
        for j in range(i + 1, n):
            f = a[j][i] / a[i][i]
            for k in range(i, n + 1):
                a[j][k] -= f * a[i][k]
    ans = [0.0] * n
    for i in range(n-1, -1, -1):
        ans[i] = (a[i][-1] - math.fsum(a[i][j] * ans[j] for j in range(i+1,n))) / a[i][i]
    for row in original:
        terms = [row[i] * ans[i] for i in range(n)]
        if abs(math.fsum(terms) - row[-1]) > 1e-9 * max(1.0, abs(row[-1]), math.fsum(abs(x) for x in terms)):
            raise ValueError("unstable numeric solution")
    return {"voltages_V": {p["reference"]: 0.0, **{k: ans[j] for k, j in ix.items()}},
            "source_currents_A": {k: ans[j] for k, j in vi.items()}}


def save(project, path):
    data = json.dumps(canonical(project), ensure_ascii=False, sort_keys=True, indent=2) + "\n"
    with Path(path).open("x", encoding="utf-8", newline="\n") as file:
        file.write(data)


def load(path):
    with Path(path).open(encoding="utf-8") as file:
        return canonical(json.load(file))


def divider_fixture():
    return {"schema": SCHEMA, "reference": "0", "nets": [{"id": n} for n in ("0","vin","vout")],
            "components": [{"id":"V1","kind":"V","value":5.0,"pins":["vin","0"]},
                           {"id":"R1","kind":"R","value":1000.0,"pins":["vin","vout"]},
                           {"id":"R2","kind":"R","value":2000.0,"pins":["vout","0"]}]}
