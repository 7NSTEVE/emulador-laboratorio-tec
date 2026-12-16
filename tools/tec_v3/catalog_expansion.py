"""Traceable catalog expansion. A paper specification is not verified simulation."""
from __future__ import annotations

from collections import Counter, defaultdict
from dataclasses import dataclass
import json
import math
from pathlib import Path, PurePosixPath
import re
import unicodedata

ROOT = Path(__file__).resolve().parents[2]
DOMAINS = {
    "electronics": {2, 3, 4, 10, 26},
    "digital": {5, 6, 7},
    "workbench": {11, 12, 13, 19, 20},
    "systems": {8, 9, 14, 15, 16, 17, 22, 23},
    "materials": {18, 19, 21},
    "curriculum": {1, 24, 25, 27},
}
STATUSES = ("specified", "generic_verified", "reference_verified")
LAYERS = ("visual3d", "materialDims", "package", "symbol", "footprint", "pinout",
          "electrical", "physicsModel", "thermalMech", "parasitics", "faults",
          "datasheet", "automatedTests")
SLUG = re.compile(r"[a-z0-9]+(?:-[a-z0-9]+)*\Z")


def reject_duplicates(pairs):
    result = {}
    for name, value in pairs:
        if name in result:
            raise ValueError(f"campo JSON repetido: {name}")
        result[name] = value
    return result


def read_object(path):
    value = json.loads(path.read_text(encoding="utf-8-sig"), object_pairs_hook=reject_duplicates)
    if not isinstance(value, dict):
        raise ValueError(f"{path.name}: se esperaba un objeto")
    return value


def norm(s):
    return " ".join(re.sub(r"[^a-z0-9+/&.-]+", " ",
                          "".join(c for c in unicodedata.normalize("NFKD", s.casefold())
                                  if not unicodedata.combining(c))).split())


def tokens(s):
    return set(re.findall(r"[a-z0-9]+(?:[.-][a-z0-9]+)*(?:\+{1,2})?", norm(s)))


def evidence_paths(root, raw, checked=None):
    if not isinstance(raw, list):
        raise ValueError("evidence debe ser una lista")
    paths = []
    for item in raw:
        if not isinstance(item, str) or not item.strip() or "\\" in item or ":" in item:
            raise ValueError("evidence debe usar rutas relativas del repo separadas por /")
        if checked is not None and item in checked:
            paths.append(item)
            continue
        p = PurePosixPath(item)
        if not p.parts or p.is_absolute() or ".." in p.parts or (p.as_posix() not in {"CMakeLists.txt", "AGENTS.md"} and p.parts[0] not in {
                "src", "tests", "tools", "docs", "data", "evidencias", "build", "prototipo-web", "blender"
        }):
            raise ValueError(f"evidencia fuera de alcance: {item}")
        resolved = (root / p).resolve()
        if not resolved.is_relative_to(root) or not resolved.is_file():
            raise ValueError(f"evidencia no encontrada: {item}")
        if checked is not None:
            checked.add(item)
        paths.append(item)
    return paths


def validate_reference_observations(root, ident, refs, layer_map, required_layers=None):
    """Require measurements indexed by exact part and layer, not just file paths.

    One report can cover several layers and parts. Its figures are reported
    results, never an independent certification of a commercial device.
    """
    target_layers = set(LAYERS) if required_layers is None else set(required_layers)
    accepted = set()
    for path in {p for paths in layer_map.values() for p in paths if p.endswith(".json")}:
        if not path.startswith(("tests/", "build/test-results/", "evidencias/")):
            continue
        doc = read_object(root / path)
        if doc.get("schema") != "tec.catalog-reference-observations/1":
            continue
        results = doc.get("observations")
        if not isinstance(results, list):
            raise ValueError(f"{ident}: observaciones de referencia inválidas")
        for record in results:
            if not isinstance(record, dict):
                raise ValueError(f"{ident}: observación inválida")
            if record.get("id") != ident:
                continue
            ref, layer = record.get("reference"), record.get("layer")
            if (ref not in refs or layer not in target_layers or path not in layer_map.get(layer, ())
                    or not all(isinstance(record.get(k), str) and record[k].strip()
                               for k in ("metric", "unit", "source", "test"))):
                raise ValueError(f"{ident}: observación sin referencia, capa, fuente o prueba")
            data = [record.get(k) for k in ("expected", "observed", "tolerance")]
            if any(type(x) not in (float, int) or not math.isfinite(x) for x in data):
                raise ValueError(f"{ident}: medición inválida")
            expected, observed, tolerance = data
            if tolerance < 0 or abs(expected - observed) > tolerance:
                raise ValueError(f"{ident}: observación fuera de tolerancia: {ref}, {layer}")
            accepted.add((ref, layer))
    if len(accepted) != len(refs) * len(target_layers):
        raise ValueError(f"{ident}: faltan observaciones por referencia y capa")


def validate_item(root, domain, obj, *, checked=None):
    if not isinstance(obj, dict):
        raise ValueError(f"{domain}: entrada inválida")
    ident = obj.get("id")
    section = obj.get("section")
    if not isinstance(ident, str) or not SLUG.fullmatch(ident):
        raise ValueError(f"{domain}: id inválido: {ident}")
    if type(section) is not int or section not in DOMAINS[domain]:
        raise ValueError(f"{ident}: sección {section} fuera de {domain}")
    label = obj.get("label")
    if not isinstance(label, str) or not norm(label):
        raise ValueError(f"{ident}: etiqueta inválida")
    refs = obj.get("references")
    if not isinstance(refs, list) or not refs or any(not isinstance(r, str) or not r.strip() for r in refs):
        raise ValueError(f"{ident}: referencias vacías o inválidas")
    if len(set(map(norm, refs))) != len(refs) or not all(norm(r) for r in refs):
        raise ValueError(f"{ident}: referencias ambiguas o duplicadas")
    status = obj.get("status")
    if status not in STATUSES:
        raise ValueError(f"{ident}: estado inválido")
    if "generic_tested_references" in obj:
        subset = obj["generic_tested_references"]
        if (status != "generic_verified" or not isinstance(subset, list) or not subset
                or any(ref not in refs for ref in subset) or len(set(subset)) != len(subset)):
            raise ValueError(f"{ident}: referencias genéricas sin declarar o repetidas")
    if status != "reference_verified" and {"verified_references", "layer_evidence"} & obj.keys():
        raise ValueError(f"{ident}: la verificación comercial no corresponde al estado")
    remaining = obj.get("remaining", "")
    if not isinstance(remaining, str) or (status != "reference_verified" and not remaining.strip()):
        raise ValueError(f"{ident}: faltan brechas concretas")
    ev = evidence_paths(root, obj.get("evidence", []), checked)
    if status != "specified" and not any(x.startswith(("tests/", "build/test-results/", "evidencias/")) for x in ev):
        raise ValueError(f"{ident}: se exige evidencia de prueba para {status}")
    na_layers = obj.get("not_applicable_layers")
    if na_layers is not None:
        if (not isinstance(na_layers, dict) or not na_layers
                or not set(na_layers).issubset(LAYERS)
                or any(not isinstance(v, str) or len(v.strip()) < 10 for v in na_layers.values())):
            raise ValueError(f"{ident}: not_applicable_layers requiere capa válida y justificación explícita")
    # Existing functional results can be cited without claiming all 13 layers.
    # Only the stronger, layer-by-layer proof qualifies for complete reference parity.
    truth = False
    if status == "reference_verified":
        verified = obj.get("verified_references")
        layer_map = obj.get("layer_evidence")
        na_set = set(na_layers) if na_layers else set()
        expected_layers = set(LAYERS) - na_set
        if (not isinstance(verified, list) or any(not isinstance(x, str) for x in verified)
                or len(verified) != len(refs) or set(verified) != set(refs) or not isinstance(layer_map, dict)
                or set(layer_map) != expected_layers or not expected_layers):
            raise ValueError(f"{ident}: paridad exige referencias exactas y 13 capas de evidencia")
        for layer, layer_paths in layer_map.items():
            if not evidence_paths(root, layer_paths):
                raise ValueError(f"{ident}: evidencia vacía para {layer}")
        validate_reference_observations(root, ident, refs, layer_map, required_layers=expected_layers)
        truth = True
    return dict(obj, domain=domain, parity_proved=truth)


@dataclass(frozen=True)
class Dataset:
    scope: dict
    items: list
    domains: tuple
    prose: dict | None = None


def source_crosswalk(scope, items, prose):
    """Separate labelled requirements from narrative provenance; neither is proof."""
    sections = scope["sections"]
    end = scope.get("source", {}).get("lines")
    starts = [s.get("line") for s in sections]
    if (type(end) is not int or end < 1 or any(type(x) is not int for x in starts)
            or not all(0 < a < b for a, b in zip(starts, starts[1:] + [end+1]))):
        raise ValueError("límites de sección inválidos")
    indexed = {r["id"]: r for r in items}
    by_label = defaultdict(list)
    for row in items:
        by_label[(row["section"], norm(row["label"]))].append(row["id"])
    seen, labels, narrative, table = set(), set(), set(), set()
    by_id = defaultdict(list)
    for sec, stop in zip(sections, starts[1:] + [end+1]):
        for kind in ("table_rows", "requirements"):
            if not isinstance(sec.get(kind), list):
                raise ValueError(f"sección sin {kind}")
            for source in sec[kind]:
                line = source.get("line")
                if type(line) is not int or not sec["line"] < line < stop or line in seen:
                    raise ValueError(f"línea de origen duplicada o fuera de su sección: {line}")
                seen.add(line)
                if kind == "table_rows":
                    fields = source.get("fields")
                    if (not source.get("label") or not isinstance(fields, list) or not fields
                            or not all(isinstance(v, str) and v.strip() for v in fields)):
                        raise ValueError(f"fila de tabla sin contenido: {line}")
                elif not isinstance(source.get("statement"), str) or not source["statement"].strip():
                    raise ValueError(f"enunciado ausente: {line}")
                if source.get("label"):
                    key = (sec["section"], norm(source["label"]))
                    ids = by_label.get(key)
                    if not ids or key in labels:
                        raise ValueError(f"fila sin anotación o rótulo ambiguo: {line}")
                    labels.add(key)
                    table.update(ids)
                else:
                    ids = prose[str(line)].get("annotationIds", [])
                    if (not isinstance(ids, list) or any(not isinstance(i, str) or i not in indexed
                            or indexed[i]["section"] != sec["section"] for i in ids)
                            or len(set(ids)) != len(ids)):
                        raise ValueError(f"anotación narrativa desconocida, repetida o de otra sección: {line}")
                    narrative.update(ids)
                for ident in ids:
                    by_id[ident].append(line)
    if table & narrative or set(indexed) != table | narrative:
        raise ValueError(f"anotaciones ambiguas o sin origen: {sorted((table & narrative) | (set(indexed) - table - narrative))}")
    return dict(by_id)


def attach_materials(base, items):
    """One primary §18 row per inventory family; related variants remain distinct."""
    by_family = defaultdict(list)
    seen = set()
    for material in read_object(base / "materials_v4.json")["materials"]:
        ident = material["id"]
        if ident in seen:
            raise ValueError(f"material repetido: {ident}")
        seen.add(ident)
        by_family[material["family"]].append({k: material[k] for k in ("id", "name", "provenance")})
    linked = set()
    for row in items:
        if "materialFamily" not in row:
            continue
        family = row["materialFamily"]
        if (row["section"] != 18 or row["domain"] != "materials"
                or not isinstance(family, str) or family not in by_family or family in linked):
            raise ValueError(f"{row['id']}: familia de materiales inválida o repetida")
        linked.add(family)
        row["materialRecords"] = by_family[family]
    if linked != set(by_family):
        raise ValueError(f"familias de materiales sin vínculo: {sorted(set(by_family) - linked)}")


def attach_workbench_tools(base, items):
    """Expose bounded 3D actions without claiming all variants of a tool."""
    catalog = read_object(base / "fault_taxonomy_v4.json")["workbenchTools"]
    tools = {t["id"]: t for t in catalog}
    seen = set()
    for row in items:
        if "workbenchToolIds" not in row:
            continue
        ids = row["workbenchToolIds"]
        if (row["section"] != 20 or row["domain"] != "workbench" or not isinstance(ids, list)
                or not ids or not all(isinstance(i, str) and i in tools for i in ids)
                or len(set(ids)) != len(ids) or seen.intersection(ids)):
            raise ValueError(f"{row['id']}: vínculo de herramienta inválido o repetido")
        seen.update(ids)
        row["toolActions"] = [{k: tools[i][k] for k in ("id", "action", "functional3d",
                                                        "scope3d", "verified3dCheck")} for i in ids]
    if len(tools) != len(catalog) or set(tools) != seen:
        raise ValueError("vínculos de herramientas incompletos o duplicados")


def _query_status(item, query):
    """Do not transfer a generic test to an untested variant in the same family."""
    state = item["status"]
    if not query or state != "generic_verified":
        return state
    specific = query - tokens(item["label"])
    tested = item.get("generic_tested_references")
    if tested is None:
        tested = item["references"] if len(item["references"]) == 1 else []
    return state if not specific or any(specific <= tokens(ref) for ref in tested) else "specified"


def load(root=ROOT):
    root = Path(root).resolve()
    base = root / "data" / "catalog"
    scope = read_object(base / "expansion_scope.json")
    sections = scope.get("sections")
    if (scope.get("schema") != "tec.catalog-expansion.scope/1" or not isinstance(sections, list)
            or [x["section"] for x in sections] != list(range(1, 28))):
        raise ValueError("el alcance maestro debe contener las 27 secciones en orden")
    paths = list((base / "expansion").glob("*.json"))
    seen, items = set(), []
    ds = set()
    checked = set()  # per load, not shared between roots or later runs
    for p in sorted(paths):
        frag = read_object(p)
        domain = frag.get("domain")
        if (domain not in DOMAINS or p.stem != domain or frag.get("schema") != "tec.catalog-expansion.domain/1"
                or domain in ds or not isinstance(frag.get("items"), list) or not frag["items"]):
            raise ValueError(f"fragmento inválido: {p.name}")
        ds.add(domain)
        for obj in frag["items"]:
            row = validate_item(root, domain, obj, checked=checked)
            if row["id"] in seen:
                raise ValueError(f"id repetido: {row['id']}")
            seen.add(row["id"])
            items.append(row)
    prose=read_object(base / "expansion_prose.json")
    keys={str(x["line"]) for sec in sections for x in sec["requirements"] if not x.get("label")}
    assessments=prose.get("assessments")
    if (prose.get("schema")!="tec.catalog-expansion.prose/1" or not isinstance(assessments,dict)
            or set(assessments)!=keys or any(
                not isinstance(v,dict) or v.get("status") not in ("context","partial","specified")
                or not isinstance(v.get("reason"),str) or not v["reason"].strip() for v in assessments.values())):
        raise ValueError("cada línea narrativa necesita una evaluación explícita")
    origins = source_crosswalk(scope, items, assessments)
    for item in items:
        item["sourceLines"] = origins[item["id"]]
    attach_materials(base, items)
    attach_workbench_tools(base, items)
    return Dataset(scope, items, tuple(sorted(ds)), assessments)


def report(ds, section=None, query=None, details=False, require_complete=False):
    lookup = defaultdict(list)
    q = tokens(query) if query else set()
    if len(q) > 1:
        q -= {"y", "e", "o", "u", "de", "del"}
    if query is not None and not q:
        raise ValueError("la consulta requiere términos de búsqueda")
    matching = []
    for item in ds.items:
        if section is not None and item["section"] != section:
            continue
        if q:
            family = tokens(item["label"]) | tokens(str(item.get("priority", "")))
            if not any(q <= family | tokens(ref) for ref in item["references"]):
                continue
            item = dict(item, family_status=item["status"], status=_query_status(item, q))
        matching.append(item)
        lookup[(item["section"], norm(item["label"]))].append(item)
    matches = {r["id"]: r for r in matching}
    prose = ds.prose or {}
    selected = [s for s in ds.scope["sections"] if section is None or s["section"] == section]
    counts = Counter()
    prose_counts = Counter()
    results = []
    for s in selected:
        serial = s["section"]
        subset = []
        wanted = list(s["table_rows"]) + [x for x in s["requirements"] if x.get("label")]
        source_prose = []
        for sentence in s["requirements"]:
            if sentence.get("label"):
                continue
            assessment = prose.get(str(sentence["line"]), {"status": "unassessed"})
            linked = [i for i in assessment.get("annotationIds", []) if i in matches]
            # A single annotation may cover several source sentences. A hit
            # in one must not silently attach unrelated numerical requirements.
            specific = q <= tokens(sentence["statement"])
            if q and not specific and not any(len(matches[i].get("sourceLines", [])) <= 1
                                              or q <= tokens(matches[i]["label"]) for i in linked):
                continue
            prose_counts[assessment["status"]] += 1
            source_prose.append(dict(sentence, assessment=assessment, items=linked))
        for row in wanted:
            opts = lookup[(serial, norm(row["label"]))]
            source_tokens = tokens(" ".join((row["label"], *row.get("fields", []),
                                             row.get("statement", ""))))
            if q and not opts and not q <= source_tokens:
                continue
            status = "unmapped"
            if opts:
                states = {o["status"] for o in opts}
                status = next(iter(states)) if len(states) == 1 else "partial"
                if status == "reference_verified":
                    proof_tokens = tokens(" ".join(v for o in opts for v in
                                                  (o["label"], *o["verified_references"])))
                    if not source_tokens.issubset(proof_tokens):
                        status = "partial"
            counts[status] += 1
            subset.append(dict(row, status=status, items=[x["id"] for x in opts]))
        results.append({"section": serial, "title": s["title"], "total": len(subset),
                        **({"requirements": subset, "prose": source_prose} if details else {})})
    # A query cannot claim whole-plan completion by selecting just a passing row.
    if require_complete and (section is not None or query):
        raise ValueError("--require-complete evalúa el plan entero; quite los filtros")
    complete = len(ds.domains) == len(DOMAINS) and bool(results) and sum(counts.values()) > 0 and (
        all(r.get("parity_proved") for r in matching)
        and sum(counts.values()) == counts["reference_verified"]
        and not any(prose_counts[k] for k in ("partial","specified","unassessed"))
    )
    return {"schema": "tec.catalog-expansion.report/1", "ok": not require_complete or complete,
            "complete_reference_parity": complete if section is None and not query else False,
            "section_count": len(results), "rows": sum(counts.values()), "coverage": dict(sorted(counts.items())),
            "prose": dict(sorted(prose_counts.items())),
            "missing_domains": sorted(set(DOMAINS) - set(ds.domains)),
            "annotation_count": len(matching), "sections": results,
            **({"annotations": matching} if details else {})}


def _model_details(row, entries, materials, with_examples):
    host = row.get("modelHost")
    family = row["family"]
    if host is None:
        if row["status"] == "material":
            raise ValueError(f"falta la ficha de materiales para {family}")
        return {}
    if row["entries"] != [host]:
        raise ValueError(f"la ficha no pertenece al vínculo {family}")
    model = entries[host].get("teachingModels", {}).get(family)
    if not isinstance(model, dict):
        raise ValueError(f"ficha sin modelo: {family}")
    domain = model.get("domain")
    out = {"model": model}
    if domain == "lab_cli":
        # Show a known native command, never execute commands read from catalog data.
        args = model.get("arguments")
        if (row["status"] != "alias" or family != "instruments_spectrum" or
                not isinstance(args, list) or args[:2] != ["--v4-vinstrument", "tinysa"] or
                args[2::2] != ["--v4-p1", "--v4-p2", "--v4-power-w"] or len(args) != 8 or
                not all(isinstance(x, str) and re.fullmatch(r"[0-9]+(?:\.[0-9]+)?", x)
                        and 0 < float(x) < float("inf") for x in args[3::2])):
            raise ValueError(f"ruta nativa inválida: {family}")
        return out
    requests = model.get("requests")
    if not isinstance(requests, list) or not requests or not all(isinstance(x, dict) for x in requests):
        raise ValueError(f"muestras ausentes: {family}")
    if domain == "materials":
        if __package__:
            from .material_properties import evaluate
        else:
            from material_properties import evaluate
        allowed = {
            "materials_dielectrics": ("parallel_plate", {"dielectrics"}),
            "materials_magnetics": ("closed_core", {"magnetics"}),
            "materials_thermal": (None, {"conductors", "resistive", "thermal_interface"}),
        }
        ids = model.get("materialIds")
        if (row["status"] != "material" or family not in allowed or not isinstance(ids, list)
                or not ids or not all(isinstance(i, str) and i in materials and
                                      materials[i]["family"] in allowed[family][1] for i in ids)
                or len(ids) != len(set(ids)) or not all(x.get("materialId") in ids
                    and x.get("model") == allowed[family][0] for x in requests)):
            raise ValueError(f"muestra incompatible con {family}")
        out["materials"] = [{k: materials[i][k] for k in ("id", "name", "family", "provenance")}
                            for i in ids]
    elif domain == "workbench":
        if __package__:
            from .workbench_measurements import evaluate
        else:
            from workbench_measurements import evaluate
        modes = {"instruments_lcr": "lcr", "instruments_gaussmeter": "gaussmeter",
                 "instruments_rf_gen": "rf_generator", "instruments_curve_tracer": "curve_tracer"}
        if (row["status"] != "alias" or family not in modes
                or any(x.get("mode") != modes[family] for x in requests)):
            raise ValueError(f"instrumento incompatible con {family}")
    else:
        raise ValueError(f"dominio de modelo inválido: {family}")
    if with_examples:
        results = [evaluate(x) for x in requests]
        if any(not r.get("ok", True) for r in results):
            raise ValueError(f"ejemplo inválido para {family}")
        out["examples"] = results
    return out


def course_report(code=None, root=ROOT, *, with_examples=False):
    """Join the source curriculum and catalog without treating aliases as parity."""
    root=Path(root).resolve() / "data" / "catalog"
    bridge=read_object(root / "expansion_course_bridge.json")
    plan=read_object(root / "plan809_traceability_v4.json")
    catalog=read_object(root / "master_catalog_v4.json")
    courses={x["code"]:x for x in plan["courses"]}
    entries={x["id"]:x for x in catalog["entries"]}
    if len(courses)!=len(plan["courses"]) or len(entries)!=len(catalog["entries"]):
        raise ValueError("código de curso o id de catálogo repetido")
    expected={(k,f) for k,v in courses.items() for f in v["families"]}
    if bridge.get("schema")!="tec.catalog-expansion.course-bridge/1" or not isinstance(bridge.get("links"),list):
        raise ValueError("formato de matriz curso-familia inválido")
    materials = {}
    if any(isinstance(r, dict) and r.get("status") == "material" for r in bridge["links"]):
        rows = read_object(root / "materials_v4.json")["materials"]
        materials = {m["id"]: m for m in rows}
        if len(materials) != len(rows):
            raise ValueError("material repetido")
    if code is not None:
        code=unicodedata.normalize("NFKC",code.strip()).upper().replace("-","")
        if code not in courses:
            raise ValueError(f"código no encontrado en el Plan 809 asociado: {code}")
    seen=set()
    selected=[]
    statuses=Counter()
    for row in bridge["links"]:
        key=(row["course"], row["family"])
        if key not in expected or key in seen:
            raise ValueError(f"vínculo inexistente o repetido: {key}")
        seen.add(key)
        ids=row.get("entries")
        status=row.get("status")
        if (not isinstance(ids,list) or any(not isinstance(i,str) or i not in entries for i in ids)
                or len(ids)!=len(set(ids)) or status not in ("direct","alias","material","gap")
                or not isinstance(row.get("reason"),str) or not row["reason"].strip()
                or (status=="gap") != (not ids)):
            raise ValueError(f"vínculo incompleto: {key}")
        resolved=[entries[i] for i in ids]
        course_labs = set(courses[key[0]].get("labs", []))
        if any(key[0] not in e.get("plan809Courses", []) or
               (course_labs and not course_labs.intersection(e.get("labIds", []))) or
               (status == "direct" and e["family"] != key[1]) for e in resolved):
            raise ValueError(f"correspondencia no verificable: {key}")
        matches = code is None or key[0] == code
        details = _model_details(row, entries, materials, with_examples and matches)
        if matches:
            statuses[status]+=1
            selected.append({**row,**details,"entries":[{"id":e["id"],"name":e["name"],"family":e["family"],
                                             "implementationStatus":e["implementationStatus"]}
                                            for e in resolved]})
    if seen!=expected:
        raise ValueError("la matriz no cubre todas las relaciones literales oficiales/propuestas")
    return {"ok":True,"schema":"tec.catalog-expansion.course-report/1",
            "scope":"educational traceability and bounded examples; no hardware or vendor parity",
            "relationship_count":len(selected),"overall_relationship_count":len(expected),
            "statuses":dict(sorted(statuses.items())),"course":courses.get(code),
            "relationships":selected}
