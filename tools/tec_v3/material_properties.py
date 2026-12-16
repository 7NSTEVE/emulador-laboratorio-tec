"""Consulta sin valores de relleno y modelo didáctico 1D de una muestra uniforme."""
from __future__ import annotations

import hashlib
import json
import math
import os
import re
from pathlib import Path

DATABASE = Path(__file__).resolve().parents[2] / "data" / "catalog" / "materials_v4.json"
UNITS = {
    "densityKgM3": "kg/m^3",
    "resistivityOhmM": "Ohm*m (at 20 C)",
    "tempCoeffPerK": "1/K",
    "thermalConductivityWmK": "W/(m*K)",
    "relativePermittivity": "dimensionless",
    "relativePermeability": "dimensionless",
    "dielectricStrengthVmm": "V/mm",
    "specificHeatJkgK": "J/(kg*K)",
    "ctePpmK": "ppm/K",
    "meltingPointC": "degC",
}
POSITIVE = {"densityKgM3", "resistivityOhmM", "thermalConductivityWmK",
            "relativePermittivity", "relativePermeability", "specificHeatJkgK"}
REFERENCE_C = 20.0


def _number(name, value, *, positive=False):
    if type(value) not in (float, int):
        raise ValueError(f"{name}: se requiere un número")
    try:
        result = float(value)
    except OverflowError as exc:
        raise ValueError(f"{name}: fuera de rango") from exc
    if not math.isfinite(result) or (positive and result <= 0):
        raise ValueError(f"{name}: valor no finito o fuera de rango")
    return result


def _lookup(ident):
    if __package__:
        from .catalog_expansion import read_object
    else:
        from catalog_expansion import read_object

    data = read_object(DATABASE)
    rows, units = data.get("materials"), data.get("units")
    if (data.get("schema") != "tec.materials-db/4.0" or not isinstance(rows, list)
            or not isinstance(units, dict) or not all(isinstance(row, dict) for row in rows)):
        raise ValueError("Esquema de materiales no reconocido")
    matches = [row for row in rows if row.get("id") == ident]
    if len(matches) != 1:
        raise ValueError(f"Material ausente o ambiguo: {ident}")
    row = matches[0]
    for key in ("name", "family", "provenance"):
        if not isinstance(row.get(key), str) or not row[key].strip():
            raise ValueError(f"{ident}: falta {key}")

    properties = {}
    for key, unit in UNITS.items():
        if row.get(key) is None:
            continue
        if units.get(key) != unit:
            raise ValueError(f"{key}: unidad ausente o distinta de {unit}")
        value = _number(key, row[key], positive=key in POSITIVE)
        if (key == "dielectricStrengthVmm" and value < 0) or (key == "meltingPointC" and value <= -273.15):
            raise ValueError(f"{key}: valor físicamente inválido")
        properties[key] = value
    return {
        "schema": "tec.material-sample/1", "materialId": ident, "name": row["name"],
        "family": row["family"], "provenance": row["provenance"], "version": data.get("version"),
        "properties": properties, "units": {k: units[k] for k in properties},
        "missingProperties": sorted(UNITS.keys() - properties.keys()),
    }


def _footprint_sample(request):
    """Inspect a named example in the installed KiCad library, never a guessed rectangle.

    KiCad file units, pad geometry and separate paste apertures:
    https://dev-docs.kicad.org/en/file-formats/sexpr-intro/#footprint-pad
    """
    if request.keys() - {"model", "reference", "xMm", "yMm", "rotationDeg", "pinMap", "wireDiameterMm"}:
        raise ValueError("Parámetro de huella desconocido")
    if __package__:
        from .catalog_expansion import read_object
    else:
        from catalog_expansion import read_object
    ref = request.get("reference")
    if not isinstance(ref, str) or not ref:
        raise ValueError("Se requiere una referencia concreta de encapsulado")
    profile = None
    if request.get("model") == "bom_footprint":
        if "pinMap" in request or "wireDiameterMm" in request:
            raise ValueError("La ficha BOM fija el pinout y las cotas. Use footprint para una huella libre.")
        if __package__:
            from .tec_bom import _profiles
        else:
            from tec_bom import _profiles
        profile = _profiles(read_object(DATABASE.parent / "tec_bom.json")).get(ref)
        if not profile or profile["status"] not in ("manufacturer_example", "literal_datasheet"):
            raise ValueError("Referencia sin dibujo verificable o con identidad en conflicto")
        options = [profile["footprintExample"]]
        request = dict(request, pinMap={str(i + 1): signal for i, signal in enumerate(profile["pins"])})
        if "geometryMm" in profile:
            request["wireDiameterMm"] = profile["geometryMm"]["leadDiameter"][1]
    else:
        rows = read_object(DATABASE.parent / "expansion/materials.json")["items"]
        options = [row["footprintExamples"][ref] for row in rows if ref in row.get("footprintExamples", {})]
    if len(options) != 1 or not re.fullmatch(r"[A-Za-z0-9_-]+:[A-Za-z0-9_.-]+", options[0]):
        raise ValueError("Ejemplo de huella ausente o ambiguo")
    library, name = options[0].split(":")
    override = os.environ.get("KICAD10_FOOTPRINT_DIR")
    roots = [Path(override)] if override else [
        Path.home() / "AppData/Local/Programs/KiCad/10.0/share/kicad/footprints",
        Path("C:/Program Files/KiCad/10.0/share/kicad/footprints"),
        Path("D:/DevTools/KiCad/10.0/share/kicad/footprints"),
        Path("/usr/share/kicad/footprints")]
    root = next((p.resolve() for p in roots if p.is_dir()), None)
    if root is None:
        raise ValueError("Se necesitan las huellas locales de KiCad 10 o KICAD10_FOOTPRINT_DIR")
    path = (root / (library + ".pretty") / (name + ".kicad_mod")).resolve()
    if not path.is_relative_to(root) or not path.is_file() or path.stat().st_size > 2**20:
        raise ValueError(f"Huella no disponible: {options[0]}")
    raw = path.read_bytes()
    tree = _footprint_tree(raw.decode("utf-8-sig"))
    if tree[:2] != ["footprint", name]:
        raise ValueError("La identidad de la huella no coincide con la ficha")
    origin_x = _number("xMm", request.get("xMm", 0))
    origin_y = _number("yMm", request.get("yMm", 0))
    angle = _number("rotationDeg", request.get("rotationDeg", 0)) % 360
    co, si = math.cos(math.radians(angle)), math.sin(math.radians(angle))
    # Front copper, +Y downward in file coordinates. Positive rotation is CCW.
    pads, terminals = [], set()
    for pad in tree[2:]:
        if not isinstance(pad, list) or pad[:1] != ["pad"]:
            continue
        if not 4 <= len(pad) or len(pads) >= 1024:
            raise ValueError("Definición de contactos fuera del alcance")
        def field(key, optional=False):
            hits = [v[1:] for v in pad[4:] if isinstance(v, list) and v[:1] == [key]]
            if not hits and optional:
                return []
            if len(hits) != 1:
                raise ValueError(f"Se esperaba un campo de pad {key}")
            return hits[0]
        pin, mounting, shape = pad[1:4]
        at, dimensions, layers = field("at"), field("size"), field("layers")
        drill = field("drill", True)
        if (mounting not in ("thru_hole", "smd") or len(at) not in (2, 3) or len(dimensions) != 2
                or len(drill) != int(mounting == "thru_hole") or not layers
                or not isinstance(pin, str) or not all(isinstance(s, str) for s in layers)):
            raise ValueError("Geometría de contacto no admitida")
        x, y = (_number("at", float(coord)) for coord in at[:2])
        width, height = (_number("size", float(coord), positive=True) for coord in dimensions)
        if pin:
            terminals.add(pin)
        pads.append({"pin": pin or None, "type": mounting, "shape": shape, "layers": layers,
                     "xMm": _number("xMm", origin_x + co*x + si*y),
                     "yMm": _number("yMm", origin_y - si*x + co*y),
                     "angleDeg": (angle + (_number("at", float(at[2])) if len(at) == 3 else 0)) % 360,
                     "widthMm": width, "heightMm": height,
                     "drillMm": _number("drill", float(drill[0]), positive=True) if drill else None})
    if not terminals:
        raise ValueError("Sin contactos eléctricos")
    signals = request.get("pinMap", {})
    if "pinMap" in request and (not isinstance(signals, dict) or set(signals) != terminals or
                                not all(isinstance(s, str) and s.strip() for s in signals.values())):
        raise ValueError("La asignación debe cubrir exactamente los números de terminal de la huella")
    diameter = None
    if "wireDiameterMm" in request:
        diameter = _number("wireDiameterMm", request["wireDiameterMm"], positive=True)
        if any(not p["drillMm"] for p in pads if p["pin"]):
            raise ValueError("Sólo un terminal perforado admite diámetro de conductor")
    for p in pads:
        if p["pin"] and signals:
            p["signal"] = signals[p["pin"]]
        if diameter is not None and p["drillMm"]:
            p["diametralClearanceMm"] = p["drillMm"] - diameter
    distances = (math.hypot(a["xMm"] - b["xMm"], a["yMm"] - b["yMm"])
                 for i, a in enumerate(pads) for b in pads[:i]
                 if a["pin"] and b["pin"] and a["pin"] != b["pin"])
    extra = {}
    if profile:
        extra = {"partSource": profile, "referenceParityVerified": False,
                 "boardSide": "front", "diameterBasis": "maximum" if diameter is not None else None}
        if len(pads) != len(terminals) or any(p["type"] != "thru_hole" for p in pads):
            raise ValueError("Se esperaba un pad perforado por patilla de esta BOM")
        # A drill match by itself would accept a footprint with the wrong span,
        # numbering, or a swapped pin: also check the actual shape after rotation.
        mapped = {p["pin"]: p for p in pads}
        def sep(a, b):
            pa, pb = mapped[str(a)], mapped[str(b)]
            return math.hypot(pa["xMm"] - pb["xMm"], pa["yMm"] - pb["yMm"])
        if profile["function"] == "rectifier":
            spacing = sep(1, 2)
            if not math.isclose(spacing, 10.16, abs_tol=1e-6):
                raise ValueError("Paso de la huella DO-41 distinto del ejemplo 10,16 mm")
            geom = profile["geometryMm"]
            extra.update(leadPitchMm=spacing, cathodePad="1",
                         straightAllowanceEachSideMm=(spacing - geom["bodyLength"][1]) / 2)
        else:
            for i in range(1, 8):
                for j in range(1, 8):
                    if not math.isclose(sep(i, 15 - j), math.hypot(7.62, (j-i)*2.54), abs_tol=1e-6):
                        raise ValueError("Geometría PDIP-14 incoherente con las dos hileras del ejemplo")
            extra.update(leadPitchMm=sep(1, 2), rowSpacingMm=sep(1, 14))
    return {"model": request["model"], "reference": ref, "footprintId": options[0], **extra,
            "sourceSha256": hashlib.sha256(raw).hexdigest(), "terminals": sorted(terminals),
            "minimumPinCenterDistanceMm": min(distances, default=None),
            "fitsNominalDrill": None if diameter is None else all(
                p["diametralClearanceMm"] > 0 for p in pads if p["pin"]),
            "pads": pads, "scope": "Ejemplo de biblioteca en cara frontal. Dimensiones nominales, no "
            "tolerancias, apilado ni validación del componente. En pads custom solo se mide el ancla."}


def _footprint_tree(data):
    """Bounded KiCad S-expression reader for local library footprints."""
    stack = [[]]
    pattern = re.compile(r'\s+|"(?:[^"\\]|\\.)*"|[()]|[^\s()"]+')
    pos = 0
    while pos < len(data):
        match = pattern.match(data, pos)
        if not match or len(stack) > 64:
            raise ValueError("Estructura KiCad inválida")
        pos, token = match.end(), match.group()
        if token.isspace():
            continue
        if token == "(":
            stack.append([])
        elif token == ")":
            if len(stack) < 2:
                raise ValueError("Paréntesis sin apertura")
            part = stack.pop()
            stack[-1].append(part)
        else:
            stack[-1].append(json.loads(token) if token.startswith('"') else token)
    if len(stack) != 1 or len(stack[0]) != 1 or not isinstance(stack[0][0], list):
        raise ValueError("Falta la raíz de la huella")
    return stack[0][0]


def _field_sample(request, out):
    # Capacitor sin efectos de borde y toroide sin entrehierro: MIT 6.013, caps. 3 y 4.
    # https://ocw.mit.edu/courses/6-013-electromagnetics-and-applications-spring-2009/
    props = out["properties"]
    model = request["model"]
    common = {"model", "materialId", "lengthM", "areaM2"}
    length = _number("lengthM", request.get("lengthM"), positive=True)
    area = _number("areaM2", request.get("areaM2"), positive=True)
    out.update(lengthM=length, areaM2=area, model=model)
    if model == "parallel_plate":
        if request.keys() - common - {"voltageV"} or out["family"] not in (
                "dielectrics", "insulators", "pcb_substrates"):
            raise ValueError("Se requiere un dieléctrico homogéneo entre placas")
        voltage = _number("voltageV", request.get("voltageV"))
        er = _number("relativePermittivity", props.get("relativePermittivity"), positive=True)
        capacitance = _number("capacitanceF", 8.8541878188e-12 * er * area / length, positive=True)
        field = _number("fieldVPerM", voltage / length)
        strength = props.get("dielectricStrengthVmm")
        out.update(voltageV=voltage, capacitanceF=capacitance, fieldVPerM=field,
                   exceedsStrength=None if not strength else abs(field) >= 1000.0 * strength,
                   chargeC=_number("chargeC", capacitance * voltage),
                   storedEnergyJ=_number("storedEnergyJ", 0.5 * capacitance * voltage * voltage),
                   scope="Placas ideales sin bordes; estimación lineal previa a la ruptura, sin pérdidas.")
    elif model == "closed_core":
        if request.keys() - common - {"turns", "currentA"} or out["family"] != "magnetics":
            raise ValueError("Se requiere un material magnético para el núcleo cerrado")
        turns = request.get("turns")
        if type(turns) is not int or not 1 <= turns <= 1_000_000:
            raise ValueError("turns: entero de 1 a 1000000")
        current = _number("currentA", request.get("currentA"))
        mur = _number("relativePermeability", props.get("relativePermeability"), positive=True)
        mu = 1.25663706127e-6 * mur
        h = _number("fieldAPerM", turns * current / length)
        b = _number("fluxDensityT", mu * h)
        inductance = _number("inductanceH", turns * turns * mu * area / length, positive=True)
        out.update(turns=turns, currentA=current, fieldAPerM=h, fluxDensityT=b,
                   fluxWb=_number("fluxWb", b * area), inductanceH=inductance,
                   storedEnergyJ=_number("storedEnergyJ", 0.5 * inductance * current * current),
                   scope="Incremento lineal en el camino medio, sin remanencia, saturación, pérdidas ni histéresis.")
    else:
        raise ValueError("Modelo de campo desconocido")
    return out


_STACK_FAMILIES = {"conductors", "resistive", "semiconductors", "insulators", "pcb_substrates",
                   "thermal_interface", "solders", "encapsulants", "printing_3d", "mechanical", "optical"}


def _temperature(name, value):
    t = _number(name, value)
    if t <= -273.15:
        raise ValueError(f"{name}: temperatura inferior o igual al cero absoluto")
    return t


def _solder_phase(request):
    """Classify a sample or integrate a piecewise-linear thermal profile in seconds.

    The chart gives boundaries, not latent heat, wetting, liquid fraction, or a
    verdict on joint quality. Time exactly on a boundary is reported separately.
    """
    if __package__:
        from .catalog_expansion import read_object
    else:
        from catalog_expansion import read_object
    if set(request) not in ({"model", "reference", "tempC"}, {"model", "reference", "profile"}):
        raise ValueError("Use reference y tempC, o reference y profile de muestras [s, °C]")
    rows = read_object(DATABASE.parent / "expansion/materials.json")["items"]
    ident = request.get("reference")
    solder_rows = [r for r in rows if r["id"].startswith("material-soldaduras")]
    base_entry, = (r for r in solder_rows if r["id"] == "material-soldaduras")
    ranges = base_entry["meltingRanges"]
    allowed_refs = {ref for r in solder_rows for ref in r.get("references", [])}
    if not isinstance(ident, str) or ident not in ranges or ident not in allowed_refs:
        raise ValueError("Se requiere una aleación con intervalo documentado")
    entry = base_entry
    alloy = ranges[ident]
    low, high = (_number(k, alloy[k]) for k in ("solidusC", "liquidusC"))
    if not -273.15 < low <= high:
        raise ValueError("Intervalo de fusión inválido")

    def phase(c):
        if c < low:
            return "solid"
        if c > high:
            return "liquid"
        if low == high:
            return "eutectic_boundary"
        return "solidus" if c == low else "liquidus" if c == high else "mixed"

    out = {"schema": "tec.solder-phase/1", "model": "solder_phase", "reference": ident,
           **alloy, "source": entry["meltingRangeSource"], "referenceParityVerified": False,
           "scope": "Equilibrio por intervalo tabulado. Sin fracción líquida, calor latente ni calidad de unión."}
    profile = request.get("profile") if "profile" in request else [[0, request["tempC"]]]
    if not isinstance(profile, list) or not (2 if "profile" in request else 1) <= len(profile) <= 100000:
        raise ValueError("Perfil: de 2 a 100000 puntos")
    points = []
    for point in profile:
        if not isinstance(point, list) or len(point) != 2:
            raise ValueError("Se requieren pares [s, °C]")
        t = _number("timeS", point[0])
        c = _number("tempC", point[1])
        if t < 0 or c <= -273.15 or (points and t <= points[-1][0]):
            raise ValueError("Tiempo no negativo y creciente, °C superiores al cero absoluto")
        points.append((t, c))
    out.update(tempC=points[-1][1], phase=phase(points[-1][1]))
    if len(points) == 1:
        return out
    times = dict.fromkeys(("solid", "mixed", "liquid", "solidus", "liquidus", "eutectic_boundary"), 0.0)
    for (t0, c0), (t1, c1) in zip(points, points[1:]):
        cuts = [0.0, 1.0]
        for edge in {low, high}:
            if min(c0, c1) < edge < max(c0, c1):
                cuts.append((edge - c0) / (c1 - c0))
        cuts.sort()
        for a, b in zip(cuts, cuts[1:]):
            key = phase(c0 + (c1 - c0) * ((a + b) / 2))
            times[key] += (b - a) * (t1 - t0)
    duration = points[-1][0] - points[0][0]
    if not math.isclose(math.fsum(times.values()), duration, rel_tol=1e-10):
        raise ValueError("La suma de intervalos no concilia con la duración")
    out.update(durationS=duration, timeInStateS=times, peakC=max(c for _, c in points),
               interpolation="linear", sampleCount=len(points))
    return out


def _sensible_heat(request, out):
    """One solid specimen, no phase transition, losses, or temperature history."""
    keys = {"model", "materialId", "massKg", "initialC", "finalC"}
    if set(request) != keys or out["family"] not in _STACK_FAMILIES - {"thermal_interface"}:
        raise ValueError("Se requiere una muestra sólida, masa y temperaturas inicial y final")
    mass = _number("massKg", request["massKg"], positive=True)
    initial = _temperature("initialC", request["initialC"])
    final = _temperature("finalC", request["finalC"])
    props = out["properties"]
    limit = _number("meltingPointC", props.get("meltingPointC"))
    if max(initial, final) >= limit:
        raise ValueError("El calor sensible no cubre el umbral nominal ni un cambio de fase")
    cp = _number("specificHeatJkgK", props.get("specificHeatJkgK"), positive=True)
    capacity = _number("heatCapacityJPerK", mass * cp, positive=True)
    out.update(model="sensible_heat", massKg=mass, initialC=initial, finalC=final,
               heatCapacityJPerK=capacity, sensibleHeatJ=_number("sensibleHeatJ", capacity*(final-initial)),
               scope="Q = m·cp·ΔT. Calor específico constante. El signo positivo es calor absorbido. "
                     "No estima tiempo, pérdidas, calor latente, transición de fase ni perfil de soldadura.")
    return out


def _thermal_stack(request):
    """Steady 1D stack. List layers from source to sink; contacts include both ends."""
    if set(request) != {"model", "layers", "areaM2", "powerW", "sinkC", "contactsKPerW"}:
        raise ValueError("Se requieren capas, área, potencia, temperatura de sumidero y contactos en K/W")
    layers, contacts = request["layers"], request["contactsKPerW"]
    if (not isinstance(layers, list) or not 1 <= len(layers) <= 64
            or not isinstance(contacts, list) or len(contacts) != len(layers) + 1):
        raise ValueError("Se admiten entre 1 y 64 capas y exactamente N+1 resistencias de contacto")
    area = _number("areaM2", request["areaM2"], positive=True)
    power = _number("powerW", request["powerW"])
    sink = _temperature("sinkC", request["sinkC"])
    contacts = [_number("contactsKPerW", r) for r in contacts]
    if power < 0 or any(r < 0 for r in contacts):
        raise ValueError("La potencia y las resistencias de contacto no pueden ser negativas")
    rows = []
    for layer in layers:
        if (not isinstance(layer, dict) or set(layer) != {"materialId", "thicknessM"}
                or not isinstance(layer["materialId"], str)):
            raise ValueError("Cada capa requiere materialId y thicknessM")
        sample = _lookup(layer["materialId"])
        if sample["family"] not in _STACK_FAMILIES:
            raise ValueError(f"{sample['materialId']}: medio fuera del alcance de conducción en capas")
        thickness = _number("thicknessM", layer["thicknessM"], positive=True)
        k = _number("thermalConductivityWmK", sample["properties"].get("thermalConductivityWmK"), positive=True)
        limit = _number("meltingPointC", sample["properties"].get("meltingPointC"))
        resistance = _number("thermalResistanceKPerW", thickness / area / k, positive=True)
        rows.append({"materialId": sample["materialId"], "name": sample["name"],
                     "provenance": sample["provenance"], "version": sample["version"],
                     "thicknessM": thickness, "thermalConductivityWmK": k,
                     "thermalResistanceKPerW": resistance, "nominalLimitC": limit})
    drops = [_number("contactDropK", r*power) for r in contacts]
    temperature = sink
    for i in reversed(range(len(rows))):
        row = rows[i]
        cold = _temperature("coldFaceC", temperature + drops[i+1])
        delta = _number("layerDropK", row["thermalResistanceKPerW"] * power)
        temperature = _temperature("hotFaceC", cold + delta)
        if temperature >= row["nominalLimitC"]:
            raise ValueError(f"{row['materialId']}: la cara caliente alcanza el umbral nominal del modelo")
        row.update(hotFaceC=temperature, coldFaceC=cold, layerDropK=delta)
    total = _number("thermalResistanceKPerW", sum(contacts) + sum(
        row["thermalResistanceKPerW"] for row in rows), positive=True)
    return {"schema": "tec.thermal-stack/1", "model": "thermal_stack", "areaM2": area,
            "powerW": power, "sinkC": sink, "sourceC": _temperature("sourceC", temperature + drops[0]),
            "heatFluxWm2": _number("heatFluxWm2", power / area), "layers": rows,
            "contactsKPerW": contacts, "contactDropsK": drops, "thermalResistanceKPerW": total,
            "scope": "Conducción estacionaria 1D, de la fuente al sumidero. Contactos ingresados en K/W, "
                     "incluidos ambos extremos; no se infieren presión, convección, transitorios, cambio "
                     "de fase ni la temperatura de unión real."}


def _specialized_material_model(request, out):
    """Bounded SI models for chemicals, adhesives, and ionic electrolytes (Phase 1)."""
    model = request["model"]
    props = out["properties"]
    if model == "chemical_fluid":
        if out["family"] != "chemicals":
            raise ValueError("chemical_fluid requiere familia chemicals")
        vol = _number("volumeM3", request.get("volumeM3", 1e-6), positive=True)
        temp = _number("tempC", request.get("tempC", REFERENCE_C))
        rho = _number("densityKgM3", props.get("densityKgM3"), positive=True)
        cp = _number("specificHeatJkgK", props.get("specificHeatJkgK"), positive=True)
        er = _number("relativePermittivity", props.get("relativePermittivity"), positive=True)
        mass = _number("massKg", rho * vol, positive=True)
        out.update(
            model="chemical_fluid", volumeM3=vol, tempC=temp,
            massKg=mass, heatCapacityJPerK=_number("heatCapacityJPerK", mass * cp, positive=True),
            relativePermittivity=er,
            softeningMarginC=_number("softeningMarginC", props["meltingPointC"] - temp),
            scope="Modelo SI acotado de fluido/flux a 20 C sin volatilizacion ni cinetica quimica.",
        )
        return out
    if model == "cured_dielectric":
        if out["family"] != "adhesives":
            raise ValueError("cured_dielectric requiere familia adhesives")
        thick = _number("thicknessM", request.get("thicknessM", 1e-3), positive=True)
        area = _number("areaM2", request.get("areaM2", 1e-4), positive=True)
        k = _number("thermalConductivityWmK", props.get("thermalConductivityWmK"), positive=True)
        bd = _number("dielectricStrengthVmm", props.get("dielectricStrengthVmm"))
        out.update(
            model="cured_dielectric", thicknessM=thick, areaM2=area,
            breakdownVoltageV=_number("breakdownVoltageV", bd * (thick * 1000.0)),
            thermalResistanceKPerW=_number("thermalResistanceKPerW", thick / (area * k), positive=True),
            capacitanceF=_number("capacitanceF", 8.8541878188e-12 * props["relativePermittivity"] * area / thick, positive=True),
            scope="Adhesivo curado 1D (rigidez dielectrica y conduccion estacionaria).",
        )
        return out
    if model == "ionic_electrolyte":
        if out["family"] != "electrolytes":
            raise ValueError("ionic_electrolyte requiere familia electrolytes")
        thick = _number("thicknessM", request.get("thicknessM", 25e-6), positive=True)
        area = _number("areaM2", request.get("areaM2", 1e-4), positive=True)
        temp = _number("tempC", request.get("tempC", 25.0))
        rho0 = _number("resistivityOhmM", props.get("resistivityOhmM"), positive=True)
        alpha = _number("tempCoeffPerK", props.get("tempCoeffPerK", -0.02))
        rho_t = _number("resistivityAtTempOhmM", max(1e-6, rho0 * (1.0 + alpha * (temp - 25.0))), positive=True)
        sigma = _number("ionicConductivitySPerM", 1.0 / rho_t, positive=True)
        r_sep = _number("separatorResistanceOhm", rho_t * thick / area, positive=True)
        out.update(
            model="ionic_electrolyte", thicknessM=thick, areaM2=area, tempC=temp,
            resistivityAtTempOhmM=rho_t, ionicConductivitySPerM=sigma,
            separatorResistanceOhm=r_sep,
            scope="Conduccion ionica linealizada alrededor de 25 C en separador poroso 1D.",
        )
        return out
    return None


def evaluate(request):
    """Pass materialId to inspect a record; add lengthM, areaM2 and optional tempC for a bar.

    Other modes: thermal_stack (1D interfaces), sensible_heat (no phase change),
    parallel_plate, closed_core, solder_phase (solidus/liquidus), chemical_fluid,
    cured_dielectric, ionic_electrolyte and footprint.

    Dimensions are held at their 20 °C reference values in the DC and steady 1D
    thermal equations. Expansion is reported separately, not applied twice.
    """
    if not isinstance(request, dict):
        raise ValueError("Se requiere un objeto de muestra")
    if "model" not in request and request.keys() - {"materialId", "lengthM", "areaM2", "tempC"}:
        raise ValueError("Campos de barra admitidos: materialId, lengthM, areaM2, tempC")
    if request.get("model") == "solder_phase":
        return _solder_phase(request)
    if request.get("model") == "thermal_stack":
        return _thermal_stack(request)
    if request.get("model") in ("footprint", "bom_footprint"):
        return _footprint_sample(request)
    ident = request.get("materialId")
    if not isinstance(ident, str) or not ident.strip():
        raise ValueError("Se requiere materialId")
    out = _lookup(ident)
    if request.get("model") == "sensible_heat":
        return _sensible_heat(request, out)
    if request.get("model") in ("chemical_fluid", "cured_dielectric", "ionic_electrolyte"):
        return _specialized_material_model(request, out)
    if len(request) == 1:
        return out
    if "model" in request:
        return _field_sample(request, out)
    length = _number("lengthM", request.get("lengthM"), positive=True)
    area = _number("areaM2", request.get("areaM2"), positive=True)
    temp = _number("tempC", request.get("tempC", REFERENCE_C))
    props = out["properties"]
    if temp <= -273.15:
        raise ValueError("La temperatura debe superar el cero absoluto")
    if ("meltingPointC" in props
            and max(temp, REFERENCE_C) >= props["meltingPointC"]):
        raise ValueError("La barra requiere una muestra sólida a 20 °C y a la temperatura de trabajo")

    delta_t = temp - REFERENCE_C
    volume = _number("volumeM3", length * area, positive=True)
    out.update(lengthM=length, areaM2=area, tempC=temp, referenceTempC=REFERENCE_C, volumeM3=volume,
               model="Barra uniforme 1D, geometría de referencia, sin contactos ni cambio de fase. "
                     "Coeficientes constantes y aproximación lineal local; no extrapolar.")
    if "densityKgM3" in props:
        out["massKg"] = _number("massKg", volume * props["densityKgM3"], positive=True)
        if "specificHeatJkgK" in props:
            out["heatCapacityJPerK"] = _number(
                "heatCapacityJPerK", out["massKg"] * props["specificHeatJkgK"], positive=True)
    if "thermalConductivityWmK" in props:
        out["thermalResistanceKPerW"] = _number(
            "thermalResistanceKPerW", length / area / props["thermalConductivityWmK"], positive=True)
    if "ctePpmK" in props:
        delta = _number("deltaLengthM", length * props["ctePpmK"] * 1e-6 * delta_t)
        _number("expandedLengthM", length + delta, positive=True)
        out["deltaLengthM"] = delta

    # A bulk semiconductor or dielectric resistivity does not define a resistor model.
    if out["family"] not in ("conductors", "resistive"):
        out["resistanceOmitted"] = "Modelo DC limitado a conductores y resistivos"
    elif "resistivityOhmM" not in props or (delta_t and "tempCoeffPerK" not in props):
        out["resistanceOmitted"] = "Falta resistividad o coeficiente de temperatura"
    else:
        factor = 1.0 if not delta_t else 1.0 + props["tempCoeffPerK"] * delta_t
        out["resistanceOhm"] = _number(
            "resistanceOhm", props["resistivityOhmM"] * factor * length / area, positive=True)
    return out
