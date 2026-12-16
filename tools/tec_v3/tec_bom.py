"""BOM de fuentes docentes y evidencia de inventario. No crea SKU ni ejecuta archivos."""
from __future__ import annotations

from collections import Counter, defaultdict
import hashlib
import json
import math
from pathlib import Path, PureWindowsPath
import re

from catalog_expansion import DOMAINS, LAYERS, STATUSES, norm, read_object, reject_duplicates

ROOT = Path(__file__).resolve().parents[2]
HASH = re.compile("[a-f0-9]{64}")
PN = re.compile(r"[A-Z0-9][A-Z0-9_.+-]{0,79}")
TERM = re.compile("[a-z0-9_]+")
PARAMETERS = {"resistanceOhm", "capacitanceF", "voltageV", "currentA", "ratedVoltageV",
              "powerW", "frequencyHz", "peakVoltageV"}
DRIVE = Path("Recursos Drive TEC/Tec San Carlos (copia parcial)/03 Sistemas Digitales/Diseño Lógico")
DOCUMENTS = {f"P{n:02d}": Path(f"Instructivos/Laboratorio_{n}.pdf") for n in range(1, 11)}
DOCUMENTS.update({"DL-PDF": DRIVE / "Proyectos/Lista componentes para proyectos.pdf",
                  "DL-DOCX": DRIVE / "Material/Componentes.docx"})


def _assert(condition, message):
    if not condition:
        raise ValueError(message)


def _number(value):
    return type(value) in (int, float) and math.isfinite(value) and value > 0


def _text(value):
    return isinstance(value, str) and value.strip() == value and bool(value)


def _profiles(bom):
    """Validate variant identity and keep examples distinct from literal order codes."""
    profiles = bom.get("profilesByPart")
    _assert(isinstance(profiles, dict) and profiles.keys() == bom["planByPart"].keys(),
            "Falta revisar una referencia literal de la BOM")
    for code, row in profiles.items():
        _assert(isinstance(row, dict), f"Ficha inválida: {code}")
        state = row.get("status")
        if state in {"pending", "conflict"}:
            _assert(set(row) == {"status", "reason"} and _text(row["reason"]),
                    f"Conflicto sin explicar o ficha no confirmada usada como modelo: {code}")
            continue
        _assert(state in {"literal_datasheet", "manufacturer_example"} and
                all(_text(row.get(k)) for k in ("part", "supplier", "source", "document",
                                                "locator", "drawing", "function", "footprintExample"))
                and row["source"].startswith("https://") and
                row["part"] == (code if state == "literal_datasheet" else "SN" + code),
                f"Procedencia o variante no coincidente: {code}")
        if "registryBinding" in row:
            binding = row["registryBinding"]
            _assert(state == "literal_datasheet" and isinstance(binding, dict) and
                    set(binding) == {"part", "documentId", "revision", "pdfSha256"} and
                    binding["part"] == code and _text(binding["documentId"]) and _text(binding["revision"]) and
                    isinstance(binding["pdfSha256"], str) and HASH.fullmatch(binding["pdfSha256"]),
                    f"Enlace de procedencia de referencia inválido: {code}")
        pins = row.get("pins")
        _assert(isinstance(pins, list) and all(_text(s) for s in pins)
                and len(set(pins)) == len(pins), f"Pinout duplicado o incompleto: {code}")
        if row["function"] == "rectifier":
            shape = row.get("geometryMm", {})
            limits = row.get("limits", {})
            _assert(pins == ["K", "A"] and isinstance(shape, dict) and isinstance(limits, dict)
                    and all(isinstance(shape.get(k), list) and len(shape[k]) == 2
                            and all(_number(n) for n in shape[k]) and shape[k][0] <= shape[k][1]
                            for k in ("bodyLength", "bodyDiameter", "leadDiameter"))
                    and all(_number(shape.get(k)) for k in ("nearBodyExclusion", "freeLeadMin"))
                    and all(_number(limits.get(k)) for k in ("vrrmV", "vrmsV", "vfMaxV", "vfAtA",
                                                             "vfAtJunctionC", "avgRectifiedA"))
                    and limits["vrmsV"] <= limits["vrrmV"] and _text(limits.get("avgConditions")),
                    f"Rectificador sin cotas, límites o polaridad: {code}")
        else:
            op = row["function"]
            _assert(op in {"AND", "OR", "NOT"} and len(pins) == 14 and pins[6] == "GND"
                    and pins[13] == "VCC" and set(pins) == {"GND", "VCC"} | {
                        f"{n}{suffix}" for n in range(1, 7 if op == "NOT" else 5)
                        for suffix in ("AY" if op == "NOT" else "ABY")},
                    f"Pinout lógico incompleto: {code}")
    return profiles


def _crosswalk(root, bom):
    """Relaciona catálogos sin ejecutar comandos del inventario ni reclasificar estados."""
    directory = root / "data/catalog"
    plan = {}
    for domain in sorted(DOMAINS):
        doc = read_object(directory / "expansion" / (domain + ".json"))
        _assert(doc.get("domain") == domain and isinstance(doc.get("items"), list),
                "Fragmento de expansión incorrecto")
        for row in doc["items"]:
            _assert(isinstance(row, dict) and _text(row.get("id")) and row["id"] not in plan
                    and row.get("status") in STATUSES and row.get("section") in DOMAINS[domain]
                    and _text(row.get("label")) and isinstance(row.get("references"), list) and
                    all(_text(r) for r in row["references"]), "Fila inválida en la expansión")
            plan[row["id"]] = row
    tools = read_object(directory / "fault_taxonomy_v4.json").get("workbenchTools")
    materials = read_object(directory / "materials_v4.json").get("materials")
    _assert(isinstance(tools, list) and isinstance(materials, list), "Falta inventario de taller o materiales")
    for field, ids in (("toolsByTerm", {t["id"] for t in tools}),
                       ("materialsByTerm", {m["id"] for m in materials}), ("planByTerm", plan)):
        links = bom.get(field)
        _assert(isinstance(links, dict) and links, f"Faltan enlaces de {field}")
        for term, values in links.items():
            _assert(TERM.fullmatch(term) and isinstance(values, list) and values and
                    all(_text(v) and v in ids for v in values) and len(values) == len(set(values)),
                    f"Enlace inválido {field}: {term}")
    parts = {item["part"] for b in bom["bills"] for item in b["items"] if "part" in item}
    _assert(isinstance(bom.get("planByPart"), dict) and bom["planByPart"].keys() == parts and
            all(_text(k) and k in plan for k in bom["planByPart"].values()), "Referencia de BOM sin resolver")
    _profiles(bom)
    return plan, {x["id"]: x for x in tools}


def _links(bom, term, part=None):
    ids = bom["planByTerm"].get(term, [])
    if part in bom["planByPart"]:
        ids = [bom["planByPart"][part]]
    return {"candidateIds": bom["familiesByTerm"].get(term, []), "planIds": ids,
            "toolIds": bom["toolsByTerm"].get(term, []), "materialIds": bom["materialsByTerm"].get(term, [])}


def _read(root):
    directory = root / "data/catalog"
    bom = read_object(directory / "tec_bom.json")
    _assert(bom.get("schema") == "tec.bom/1", "Versión de BOM desconocida")
    native = read_object(directory / "master_catalog_v4.json")
    entries = native.get("entries")
    _assert(isinstance(entries, list) and entries, "Catálogo V4 sin entradas")
    by_id = {}
    for entry in entries:
        _assert(isinstance(entry, dict) and _text(entry.get("id")) and entry["id"] not in by_id,
                "Identificador V4 inválido o duplicado")
        by_id[entry["id"]] = entry
    sources = bom.get("sources")
    _assert(isinstance(sources, dict) and set(sources) == DOCUMENTS.keys(), "Faltan fuentes de la BOM")
    for key, source in sources.items():
        _assert(isinstance(source, dict) and source.get("file") == DOCUMENTS[key].name
                and isinstance(source.get("sha256"), str) and HASH.fullmatch(source["sha256"])
                and source.get("usage") == "reference-only", f"Referencia documental inválida: {key}")
    bridge = bom.get("familiesByTerm")
    _assert(isinstance(bridge, dict) and bridge, "Falta enlace de familias")
    for term, ids in bridge.items():
        _assert(TERM.fullmatch(term) and isinstance(ids, list) and ids and
                all(_text(k) and k in by_id for k in ids) and len(ids) == len(set(ids)),
                f"Enlace V4 inválido: {term}")
    bills = bom.get("bills")
    _assert(isinstance(bills, list) and bills, "Falta BOM")
    seen = set()
    for bill in bills:
        _assert(isinstance(bill, dict) and _text(bill.get("location")) and
                isinstance(bill.get("items"), list) and bill["items"], "Lista vacía o sin ubicación")
        practice = bill.get("practice")
        _assert(practice is None or (type(practice) is int and 1 <= practice <= 10), "Práctica inválida")
        _assert(practice not in seen, "Lista repetida por práctica")
        seen.add(practice)
        expected = ("EL2110", [f"P{practice:02d}"]) if practice else ("EL3307", ["DL-DOCX", "DL-PDF"])
        _assert((bill.get("course"), bill.get("sources")) == expected, "Fuente o curso incorrecto")
        items = set()
        for item in bill["items"]:
            _assert(isinstance(item, dict) and _text(item.get("name")) and
                    {"name", "quantity", "term", "unit"} <= item.keys() <=
                    {"name", "quantity", "term", "unit", "note", "optional", "scope", "part", "parameters"},
                    "Fila BOM inválida")
            _assert(item["unit"] in ("unit", "m", "pack", "software")
                    and (item["quantity"] is None or (type(item["quantity"]) is int and item["quantity"] > 0))
                    and (item["term"] is None or (_text(item["term"]) and TERM.fullmatch(item["term"])))
                    and type(item.get("optional", False)) is bool, "Cantidad, unidad o término inválido")
            if "part" in item:
                _assert(_text(item["part"]) and PN.fullmatch(item["part"]), "Número de parte inválido")
            if "note" in item:
                _assert(_text(item["note"]), "Nota vacía")
            if "scope" in item:
                _assert(item["scope"] in ({7: ("1", "2"), 9: ("1", "2a+2b", "2b")}.get(practice, ())),
                        "Figura incompatible")
            parameters = item.get("parameters", {})
            _assert(isinstance(parameters, dict) and parameters.keys() <= PARAMETERS and
                    all(_number(v) for v in parameters.values()), "Parámetro SI inválido")
            identity = (item["name"], item.get("part"), item.get("scope"), tuple(sorted(parameters.items())))
            _assert(identity not in items, "Requisito BOM duplicado")
            items.add(identity)
    _assert(seen == {None, *range(1, 11)}, "No están las diez guías y la lista de compras")
    return bom, by_id


def _check_source(root, key, record):
    """Las rutas posibles son fijas, no las controla el archivo JSON."""
    path = (root / DOCUMENTS[key]).resolve()
    _assert(path.is_relative_to(root.resolve()), "Fuente fuera del espacio de trabajo")
    if not path.is_file():
        return "missing"
    with path.open("rb") as stream:
        digest = hashlib.file_digest(stream, "sha256").hexdigest()
    return "match" if digest == record["sha256"] else "changed"


def _rectifier_documentary_check(root, row, profile, guide):
    """Cotejo P10: cantidad docente y criterios nominales de una referencia exacta.

    Sólo compara manifiestos. No mide el banco ni lee el PDF de fabricante.
    """
    binding = profile["registryBinding"]
    locator = Path("data/catalog/reference_sources") / (binding["part"] + ".json")
    result = {
        "status": "reference_manifest_unavailable",
        "practice": 10, "part": row["part"], "quantity": row["quantity"], "unit": row["unit"],
        "guide": {"id": "P10", "locator": row["location"], "sha256": guide["sha256"],
                  "verification": guide.get("verification", "not_checked")},
        "reference": {"registry": locator.as_posix(), "manufacturer": profile["supplier"],
                      **binding, "pdfVerification": "not_checked"},
        "physicalMeasurementVerified": False, "referenceParityVerified": False,
    }
    path = (root / locator).resolve()
    if not path.is_relative_to(root.resolve()):
        return result
    try:
        record = read_object(path)
    except (OSError, ValueError, TypeError):
        return result
    document = record.get("document")
    document = document if isinstance(document, dict) else {}
    probe = record.get("probe")
    probe = probe if isinstance(probe, dict) else {}
    parameters = record.get("parameters")
    electrical = [value for value in parameters if isinstance(value, dict) and value.get("layer") == "electrical"] \
        if isinstance(parameters, list) else []
    criterion = electrical[0] if len(electrical) == 1 else {}
    condition = criterion.get("condition")
    limits = profile["limits"]
    number = r"([0-9]+(?:\.[0-9]+)?)"
    values = re.fullmatch(fr"IF={number} A, TJ={number} C \(typ {number} V, max {number} V\)",
                          condition) if isinstance(condition, str) else None
    numeric = tuple(float(value) for value in values.groups()) if values else ()
    rated = (criterion.get("kind") == "typical" and criterion.get("unit") == "V" and criterion.get("page") == 2
             and numeric == (limits["vfAtA"], limits["vfAtJunctionC"], criterion.get("expected"), limits["vfMaxV"])
             and 0 < numeric[2] <= numeric[3])
    checks = {
        "teachingQuantity": row["quantity"] == 4 and row["unit"] == "unit",
        "exactPart": record.get("schema") == "catalog.reference-source/1"
                     and record.get("part") == profile["part"] == row["part"]
                     and record.get("manufacturer") == profile["supplier"]
                     and record.get("expansionItemId") in row["planIds"]
                     and probe.get("subtype") == row["part"],
        "documentPin": document.get("url") == profile["source"] and document.get("sha256") == binding["pdfSha256"]
                       and document.get("documentId") == binding["documentId"]
                       and document.get("revision") == binding["revision"],
        "pinout": probe.get("pinoutChecks") == {"1": profile["pins"][0], "2": profile["pins"][1]},
        "forwardVoltageCondition": rated,
    }
    result["checks"] = checks
    result["status"] = "manifest_consistent" if all(checks.values()) else "manifest_mismatch"
    if result["guide"]["verification"] in {"missing", "changed"}:
        result["status"] = "guide_unverified"
    if result["status"] == "manifest_consistent":
        result["forwardVoltage"] = {"currentA": numeric[0], "junctionC": numeric[1],
                                    "typicalV": numeric[2], "maximumV": numeric[3], "page": 2}
    return result


def _canonical_path(raw):
    _assert(_text(raw), "Falta la ruta de evidencia")
    path = PureWindowsPath(raw)
    _assert(not path.anchor and path.parts and ".." not in path.parts and ":" not in raw,
            "Ruta de evidencia inválida")
    return path.as_posix().casefold()


def _records(path):
    seen = set()
    digest = hashlib.sha256()
    rows = []
    with path.open("rb") as stream:
        for line, raw in enumerate(stream, 1):
            digest.update(raw)
            if not raw.strip():
                continue
            try:
                obj = json.loads(raw.decode("utf-8-sig"), object_pairs_hook=reject_duplicates)
                _assert(isinstance(obj, dict), "Registro no estructurado")
                key = _canonical_path(obj.get("ruta"))
                _assert(key not in seen, "Ruta repetida")
                seen.add(key)
                rows.append(obj)
            except ValueError as e:
                raise ValueError(f"{path.name}, línea {line}: {e}") from e
    _assert(rows, f"{path.name} no contiene registros")
    return rows, digest.hexdigest()


def read_mentions(path):
    """Valida el JSONL antes de producir CSV. Las cadenas MS14 no son texto de la guía."""
    records, digest = _records(path)
    for row in records:
        _assert(_text(row.get("estado")) and _text(row.get("tipo")) and
                type(row.get("bytes")) is int and row["bytes"] >= 0, "Metadatos incompletos")
        for prefix, pattern in (("terminos", TERM), ("numeros_parte", PN)):
            for suffix in ("", "_nombre", "_binario"):
                counts = row.get(prefix + suffix, {})
                _assert(isinstance(counts, dict) and all(pattern.fullmatch(k) and
                        type(v) is int and v > 0 for k, v in counts.items()), "Contador de menciones inválido")
    return records, digest


def book_or_key(route):
    return bool({"01 libros", "02 solucionarios"} & set(_canonical_path(route).split("/")[:-1]))


def evidence_by_key(records, field, *, include_paths=False):
    """Unión por documento y candidato. Las menciones de nombre y cuerpo son canales distintos."""
    result = {}
    for record in records:
        body = record.get(field, {})
        titles = record.get(field + "_nombre", {})
        if not body and not titles:
            continue
        material = not book_or_key(record["ruta"])
        for key in sorted(body.keys() | titles.keys()):
            item = result.setdefault(key, {"files": 0, "materialFiles": 0, "bodyFiles": 0,
                                          "titleFiles": 0, "bodyHits": 0, "titleHits": 0})
            item["files"] += 1
            item["materialFiles"] += int(material)
            item["bodyFiles"] += int(key in body)
            item["titleFiles"] += int(key in titles)
            item["bodyHits"] += body.get(key, 0)
            item["titleHits"] += titles.get(key, 0)
            if include_paths:
                for group in (("paths", "materialPaths") if material else ("paths",)):
                    if len(item.setdefault(group, [])) < 4:
                        item[group].append(record["ruta"])
    return result


def _ms14(path, records):
    imports, digest = _records(path)
    expected = {_canonical_path(r["ruta"]): r for r in records if r["tipo"] == ".ms14"}
    examined, seen_hashes = set(), set()
    tally, parts = Counter(), defaultdict(Counter)
    for row in imports:
        key = _canonical_path(row["ruta"]).removeprefix("recursos drive tec/")
        _assert(key in expected and key not in examined, "MS14 sin documento único en el inventario")
        examined.add(key)
        if row.get("ok") is not True:
            tally["failedFiles"] += 1
            continue
        sha = row.get("sha256")
        _assert(isinstance(sha, str) and HASH.fullmatch(sha), "Falta huella MS14")
        if "sha256" in expected[key]:
            _assert(expected[key]["sha256"] == sha, "Las dos generaciones de MS14 no coinciden")
            tally["matchedHashes"] += 1
        if sha in seen_hashes:
            tally["duplicateFiles"] += 1
            continue
        seen_hashes.add(sha)
        mapped, rejected = row.get("mapeadas"), row.get("no_soportadas")
        _assert(isinstance(mapped, list) and isinstance(rejected, list) and
                type(row.get("componentCount")) is int and len(mapped) + len(rejected) == row["componentCount"],
                "MS14: no concilian los registros")
        tally["records"] += row["componentCount"]
        for bucket, group in (("mapped", mapped), ("unsupported", rejected)):
            for component in group:
                _assert(isinstance(component, dict) and isinstance(component.get("part"), str)
                        and _text(component.get("mapping")), "MS14: mapeo inválido")
                name = component["part"].strip().upper()
                tally[bucket] += 1
                parts[name][bucket] += 1
                if bucket == "mapped" and component["mapping"] == "SPICE + LabBenchState":
                    tally["explicitSpiceAndBench"] += 1
                    parts[name]["explicitSpiceAndBench"] += 1
    return {"sha256": digest, "sourceFiles": len(expected), "reportedFiles": len(examined),
            "missingFiles": len(expected) - len(examined), "uniqueParsedFiles": len(seen_hashes),
            **tally}, parts


def _screen_parts(records, pns, component_parts, bom, *, part=None, details=False):
    """One vote per document or content hash. Never promote a string to a device."""
    sources = defaultdict(dict)
    unknown_hashes = set()
    for record in records:
        keys = record.get("numeros_parte", {}).keys() | record.get("numeros_parte_nombre", {}).keys()
        if not keys:
            continue
        digest = record.get("sha256")
        if digest is not None:
            _assert(isinstance(digest, str) and HASH.fullmatch(digest), "Huella de candidato inválida")
            ident = ("sha256", digest)
        else:
            ident = ("path", _canonical_path(record["ruta"]))
            unknown_hashes.add(ident)
        for key in keys:
            votes = sources[key].setdefault(ident, set())
            if not book_or_key(record["ruta"]):
                votes.add("course")
            if key in record.get("numeros_parte_nombre", {}):
                votes.add("title")

    confidence, queues = Counter(), Counter()
    candidates = {}
    for key in sorted(pns):
        votes = sources[key].values()
        count = len(votes)
        courses = sum("course" in v for v in votes)
        titles = sum("title" in v for v in votes)
        level = ("alta" if titles or courses >= 2 else "media" if courses
                 else "baja" if count >= 2 else "ruido_probable")
        confidence[level] += 1
        doc = bom["profilesByPart"].get(key)
        in_ms14 = key in component_parts
        if doc:
            reason = "bom_" + doc["status"]
        elif in_ms14:
            reason = "parsed_ms14_only"
        elif courses:
            reason = "course_text_only"
        else:
            reason = "bibliography_only"
        queues[reason] += 1
        if (part == key or (part is None and details)):
            candidates[key] = {"priority": level, "queue": reason, "sourceVotes": count,
                               "duplicateVotes": pns[key]["files"] - count,
                               "inBom": doc is not None, "inMs14": in_ms14,
                               "referenceParityVerified": False}
    out = {"reviewPriority": dict(sorted(confidence.items())), "queues": dict(sorted(queues.items())),
           "documentsWithoutHash": len(unknown_hashes),
           "duplicateVotes": sum(pns[k]["files"] - len(sources[k]) for k in pns),
           "reviewedAsHardware": 0,
           "scope": "Prioridad de revisión por evidencia textual, no validación. Sin huella se distingue por ruta."}
    if details or part:
        out["candidates"] = candidates
    return out


def inventory_report(directory, bom, *, part=None, query=None, details=False):
    records, digest = read_mentions(directory / "coincidencias_archivo.jsonl")
    terms = evidence_by_key(records, "terminos")
    pns = evidence_by_key(records, "numeros_parte")
    states = Counter(r["estado"] for r in records)
    links = {key: _links(bom, key) for key in sorted(terms)}
    unmatched = [key for key, row in links.items() if not any(row.values())]
    result = {"sha256": digest, "records": len(records), "states": dict(sorted(states.items())),
              "terms": len(terms), "termsWithFamilyCandidate": len(terms.keys() & bom["familiesByTerm"].keys()),
              "termsWithPlanLink": len(terms.keys() & bom["planByTerm"].keys()),
              "termsWithAnyLink": len(terms) - len(unmatched), "unlinkedTerms": unmatched,
              "distinctPartCandidates": len(pns), "documentPartPairs": sum(x["files"] for x in pns.values()),
              "bodyTitleOverlap": sum(x["bodyFiles"] + x["titleFiles"] - x["files"] for x in pns.values()),
              "legacyRecords": sum(r.get("minerSchema") != 2 for r in records),
              "warning": "No sumar menciones con piezas. En registros históricos se pueden solapar patrones."}
    path = directory / "ms14_componentes.jsonl"
    parts = {}
    if path.is_file():
        result["ms14"], parts = _ms14(path, records)
    result["partReview"] = _screen_parts(records, pns, parts, bom, part=part, details=details and not query)
    if details and not part:
        result["termCounts"] = {k: {**terms[k], **links[k]}
                                for k in sorted(terms) if not query or query in norm(k.replace("_", " "))}
    if part:
        result["part"] = {"query": part, "document": pns.get(part), "ms14": parts.get(part)}
    return result


def report(root=ROOT, *, course=None, practice=None, figure=None, part=None, query=None, details=False,
           inventory=None, verify_sources=False, require_complete=False):
    bom, native = _read(root)
    if course is not None:
        course = course.strip().upper().replace("-", "")
        _assert(course in {"EL2110", "EL3307"}, "BOM disponible: EL2110 o EL3307")
    if practice is not None:
        _assert(course != "EL3307" and type(practice) is int and 1 <= practice <= 10,
                "Las prácticas 1–10 corresponden a EL2110")
    if figure is not None:
        _assert(figure in {7: ("1", "2"), 9: ("1", "2a", "2b")}.get(practice, ()),
                "Use --practice 7 --figure 1|2 o --practice 9 --figure 1|2a|2b")
    if part is not None:
        part = part.strip().upper()
        _assert(PN.fullmatch(part), "Número de parte inválido")
    if query is not None:
        query = norm(query)
        _assert(query, "Consulta vacía")
    plan, tools = _crosswalk(root, bom)
    rows, sources, candidates = [], set(), set()
    for bill in bom["bills"]:
        if course and course != bill["course"] or practice and practice != bill["practice"]:
            continue
        for item in bill["items"]:
            if figure and "scope" in item and figure not in item["scope"].split("+"):
                continue
            if part and item.get("part") != part:
                continue
            if query and query not in norm(" ".join((item["name"], item.get("part", ""),
                                                     (item["term"] or "").replace("_", " ")))):
                continue
            links = _links(bom, item["term"], item.get("part"))
            candidates.update(links["candidateIds"])
            sources.update(bill["sources"])
            rows.append({**{k: v for k, v in bill.items() if k != "items"}, **item, **links})
    missing = sum(not row["candidateIds"] for row in rows)
    refs = {k for row in rows for k in row["planIds"]}
    linked_tools = {k for row in rows for k in row["toolIds"]}
    result = {"schema": "tec.bom-report/1", "ok": True, "rows": len(rows),
              "courses": dict(sorted(Counter(r["course"] for r in rows).items())),
              "familyCandidates": len(candidates), "rowsWithCandidate": len(rows) - missing,
              "rowsWithoutCandidate": missing, "unspecifiedQuantities": sum(r["quantity"] is None for r in rows),
              "rowsWithPlanLink": sum(bool(row["planIds"]) for row in rows),
              "rowsWithToolLink": sum(bool(row["toolIds"]) for row in rows),
              "rowsWithoutLink": sum(not any(row[f] for f in ("planIds", "candidateIds", "materialIds", "toolIds"))
                                     for row in rows),
              "unverifiedRows": len(rows),
              "scope": "Requisitos por guía y montaje, no sumables entre figuras. null = cantidad no indicada. "
                       "Familia, cadena y mapeo no verifican SKU, equivalencia, foto ni simulación.",
              "documents": {k: dict(bom["sources"][k]) for k in sorted(sources)}}
    if verify_sources:
        for key, record in result["documents"].items():
            record["verification"] = _check_source(root, key, record)
        result["ok"] = bool(sources) and all(s["verification"] == "match" for s in result["documents"].values())
    part_ids = sorted({x["part"] for x in rows if "part" in x})
    result["referenceReview"] = dict(sorted(Counter(
        bom["profilesByPart"][key]["status"] for key in part_ids).items()))
    if details:
        result["referenceProfiles"] = {
            key: {**bom["profilesByPart"][key], "referenceParityVerified": False,
                  "unverifiedCommercialLayers": list(LAYERS)} for key in part_ids}
        result["documentaryChecks"] = [
            _rectifier_documentary_check(root, row, bom["profilesByPart"]["1N4004"], result["documents"]["P10"])
            for row in rows
            if row["practice"] == 10 and row.get("part") == "1N4004" and
            "registryBinding" in bom["profilesByPart"]["1N4004"]]
        result["practiceReview"] = {}
        for n in sorted({r["practice"] for r in rows if r["practice"] is not None}):
            selected = [r for r in rows if r["practice"] == n]
            result["practiceReview"][str(n)] = {
                "guide": f"P{n:02d}", "rows": len(selected),
                "quantityUnspecified": sum(r["quantity"] is None for r in selected),
                "parts": sorted({r["part"] for r in selected if "part" in r}),
                "withoutLink": [r["name"] for r in selected if not any(r[k] for k in
                                ("candidateIds", "planIds", "materialIds", "toolIds"))],
                "emptyBenchVerifiedByBom": False}
        result["items"] = rows
        result["planReferences"] = {
            key: {"section": plan[key]["section"], "label": plan[key]["label"],
                  "declaredStatus": plan[key]["status"],
                  "literalPartMatches": sorted({r["part"] for r in rows if "part" in r and key in r["planIds"]
                                                and r["part"] in plan[key]["references"]})}
            for key in sorted(refs)}
        result["toolReferences"] = {
            key: {"name": tools[key]["name"], "declaredScope": tools[key].get("scope3d"),
                  "declaredCheck": tools[key].get("verified3dCheck")} for key in sorted(linked_tools)}
        result["catalog"] = {
            key: {"family": native[key].get("family"), "declaredStatus": native[key].get("implementationStatus"),
                  "declaredLayers": sum(native[key].get("layers", {}).get(k) is True for k in LAYERS),
                  "pendingFamilyLayers": [k for k in LAYERS if native[key].get("layers", {}).get(k) is not True],
                  "reference": native[key].get("datasheetRef")}
            for key in sorted(candidates)}
    if inventory is not None:
        result["inventory"] = inventory_report(inventory, bom, part=part, query=query, details=details)
    if require_complete:
        # El catálogo V4 verifica familias, no la variante/encapsulado exacto de cada renglón de esta BOM.
        result["ok"] = result["ok"] and bool(rows) and not result["unverifiedRows"]
    return result
