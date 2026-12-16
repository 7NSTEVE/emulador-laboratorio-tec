#!/usr/bin/env python3
"""Validate the v4 source catalog. Flags describe scope, not measured parity.

Use --markdown to print the course table from the validated Plan 809 graph.
Use --json --cli build/lab_cli.exe for the reproducible native trace report.
Source-only validation needs no binary, network, GPU or third-party modules.
"""
from __future__ import annotations

import argparse
from collections import Counter
from datetime import date
import hashlib
import json
import math
from pathlib import Path
import re
import sys
import subprocess

ROOT = Path(__file__).resolve().parent.parent
CAT_DIR = ROOT / "data" / "catalog"
# The interoperability suite imports modules directly from tools/tec_v3.
# A sibling tec_v3.py can shadow an implicit namespace package in that mode.
if str(ROOT / "tools" / "tec_v3") not in sys.path:
    sys.path.insert(0, str(ROOT / "tools" / "tec_v3"))
if str(ROOT / "tools" / "catalog") not in sys.path:
    sys.path.insert(0, str(ROOT / "tools" / "catalog"))
from material_properties import UNITS
from catalog_expansion import course_report, load, report, validate_reference_observations
import reference_registry
SCHEMAS = {
    "master_catalog_v4.json": "tec.catalog-db/4.0",
    "materials_v4.json": "tec.materials-db/4.0",
    "plan809_traceability_v4.json": "tec.plan809-traceability/4.0",
    "fault_taxonomy_v4.json": "tec.fault-taxonomy/4.0",
}
REQUIRED_LAYERS = {
    "visual3d", "materialDims", "package", "symbol", "footprint", "pinout",
    "electrical", "physicsModel", "thermalMech", "parasitics", "faults",
    "datasheet", "automatedTests",
}
# If the flag is set, its corresponding data cannot be an empty shell.
LAYER_FIELDS = {
    "package": "package3d", "symbol": "schematicSymbol", "footprint": "footprintPcb",
    "electrical": "electricalParams", "thermalMech": "thermalParams", "pinout": "pinout",
    "parasitics": "parasitics", "faults": "faultModes", "datasheet": "datasheetRef",
}
STATUSES = {"SIMULATED_VERIFIED", "PARAMETRIC_MODEL", "CATALOG_SPEC_PENDING_SOLVER"}
REQUIRED_MATERIAL_FAMILIES = {
    "conductors", "resistive", "semiconductors", "insulators", "dielectrics",
    "magnetics", "pcb_substrates", "thermal_interface", "solders", "chemicals",
    "adhesives", "encapsulants", "printing_3d", "mechanical", "optical", "electrolytes",
}
PROPERTIES = {
    "resistivityOhmM", "tempCoeffPerK", "thermalConductivityWmK", "relativePermittivity",
    "relativePermeability", "dielectricStrengthVmm", "specificHeatJkgK", "ctePpmK",
    "meltingPointC", "densityKgM3",
}


def require(ok, message):
    if not ok:
        raise ValueError(message)


def unique_keys(pairs):
    result = {}
    for key, value in pairs:
        require(key not in result, f"duplicate JSON key: {key}")
        result[key] = value
    return result


def finite(value):
    n = float(value)
    require(math.isfinite(n), f"non-finite value: {value}")
    return n


def load_json(name):
    raw = (CAT_DIR / name).read_bytes()
    data = json.loads(raw.decode("utf-8"), object_pairs_hook=unique_keys,
                      parse_float=finite, parse_constant=finite)
    require(isinstance(data, dict) and data.get("schema") == SCHEMAS[name], f"{name}: invalid schema")
    require(re.fullmatch(r"4\.0\.\d+", data.get("version", "")), f"{name}: incompatible version")
    date.fromisoformat(data["updated"])
    return data, hashlib.sha256(raw).hexdigest()


def nonblank(value):
    return isinstance(value, str) and value.strip() and value == value.strip()


def strings(values, where, optional=False):
    require(isinstance(values, list) and (optional or values)
            and all(nonblank(v) for v in values) and len(values) == len(set(values)),
            f"{where}: expected a list of distinct nonblank strings")
    return set(values)


def index(rows, label, minimum, key="id"):
    require(isinstance(rows, list) and len(rows) >= minimum, f"{label}: expected >= {minimum} records")
    result = {}
    for row in rows:
        require(isinstance(row, dict) and nonblank(row.get(key)), f"{label}: missing {key}")
        ident = row[key]
        require(ident not in result, f"{label}: duplicate {ident}")
        if key != "domain":
            require(nonblank(row.get("name")), f"{label}: {ident} missing name")
        result[ident] = row
    return result


def validate(cat, mats, plan, faults):
    entries = index(cat["entries"], "catalog", 49)
    materials = index(mats["materials"], "materials", 47)
    labs = index(plan["laboratories"], "labs", 19)
    courses = index(plan["courses"], "courses", 32, "code")
    software = index(plan["softwareReferences"], "software", 18, "domain")
    modes = index(faults["faultModes"], "faults", 14)
    tools = index(faults["workbenchTools"], "tools", 16)
    require(nonblank(plan.get("planReference")) and nonblank(plan.get("mappingScope")),
            "missing plan provenance or educational mapping scope")
    require(strings(cat["eSeriesSupported"], "IEC series") ==
            {"E3", "E6", "E12", "E24", "E48", "E96", "E192"}, "unsupported or missing IEC series")
    require(len({e["family"] for e in entries.values()}) >= 36, "missing catalog families")
    require(set(UNITS) == PROPERTIES and all(mats["units"].get(p) == UNITS[p] for p in PROPERTIES),
            "missing or inconsistent physical units")
    require(REQUIRED_MATERIAL_FAMILIES <= {m["family"] for m in materials.values()}, "missing material family")
    for ident, m in materials.items():
        require(nonblank(m.get("provenance")) and nonblank(m.get("family")), f"{ident}: missing material provenance")
        for p in PROPERTIES:
            value = m.get(p)
            require(type(value) in (int, float) and math.isfinite(value), f"{ident}: invalid {p}")
            if p in {"densityKgM3", "thermalConductivityWmK", "specificHeatJkgK", "relativePermittivity",
                     "relativePermeability", "resistivityOhmM"}:
                require(value > 0, f"{ident}: non-positive {p}")
        require(m["dielectricStrengthVmm"] >= 0 and m["meltingPointC"] > -273.15, f"{ident}: physical bounds")
    for ident, mode in modes.items():
        require(type(mode.get("simulatedInEngine")) is bool and mode.get("parameters")
                and nonblank(mode.get("physicalEffect")), f"{ident}: missing effect or parameters")
        strings(mode["repairActions"], ident)
    for ident, tool in tools.items():
        require(type(tool.get("functional3d")) is bool and nonblank(tool.get("action")), f"{ident}: invalid tool")
        if tool["functional3d"]:
            require(nonblank(tool.get("scope3d")) and nonblank(tool.get("verified3dCheck")),
                    f"{ident}: 3D requires scope and an identified interaction check")
    pcb = entries["pcb_fab_repair_tools"]["electricalParams"]
    require((pcb["toolsCount"], pcb["faultModesCount"]) == (len(tools), len(modes)), "workbench totals differ")
    for domain, sw in software.items():
        strings(sw["references"], domain)
        require(nonblank(sw.get("nativeIntegration")), f"{domain}: scope missing")
    # Course family labels include aliases and documented gaps; they are
    # not all literal master catalog keys. The shared bridge resolves them.
    from_labs, from_courses, referenced_tests = set(), set(), set()
    for lid, lab in labs.items():
        require(lab.get("engineStatus") in STATUSES and nonblank(lab.get("domain")), f"{lid}: unknown engine status")
        strings(lab["engines"], lid)
        from_labs.update((code, lid) for code in strings(lab["courses"], lid))
    for code, course in courses.items():
        strings(course["families"], code)
        referenced_tests.update(strings(course["verifiedTests"], code))
        from_courses.update((code, lid) for lid in strings(course["labs"], code))
    require(from_courses == from_labs, f"one-way course/lab links: {sorted(from_courses ^ from_labs)}")
    require(len(from_courses) >= 59, "missing course/lab assignments")
    cmake = (ROOT / "CMakeLists.txt").read_text(encoding="utf-8-sig")
    registered = set(re.findall(r"(?im)^\s*add_test\s*\(\s*NAME\s+\"?([\w.-]+)", cmake))
    require(referenced_tests <= registered,
            f"unregistered course test names: {sorted(referenced_tests - registered)}")
    tool_checks(tools, registered)
    represented = set()
    for eid, entry in entries.items():
        for prop in ("category", "family", "datasheetRef"):
            require(nonblank(entry.get(prop)), f"{eid}: missing {prop}")
        strings(entry["manufacturers"], eid)
        strings(entry["pinout"], eid)
        linked_labs = strings(entry["labIds"], eid)
        codes = strings(entry["plan809Courses"], eid)
        require(linked_labs <= labs.keys() and codes <= courses.keys(), f"{eid}: unknown lab or course")
        # A shared entry may have many labs and courses. Both projections of its
        # real course/lab intersection must preserve every assigned membership.
        matched = {(code, lid) for code in codes for lid in linked_labs if (code, lid) in from_courses}
        missing_codes = codes - {code for code, _ in matched}
        missing_labs = linked_labs - {lid for _, lid in matched}
        require(not missing_codes and not missing_labs,
                f"{eid}: unreachable courses {sorted(missing_codes)}, labs {sorted(missing_labs)}")
        represented.update(matched)
        require(strings(entry["faultModes"], eid, optional=True) <= modes.keys(), f"{eid}: unknown fault")
        layers = entry["layers"]
        require(isinstance(layers, dict) and set(layers) == REQUIRED_LAYERS
                and all(type(v) is bool for v in layers.values()), f"{eid}: expected exactly 13 boolean layers")
        applicability = entry.get("layerApplicability")
        na_layers = set()
        if applicability is not None:
            require(isinstance(applicability, dict) and set(applicability) <= REQUIRED_LAYERS,
                    f"{eid}: invalid layerApplicability")
            for layer_name, spec in applicability.items():
                require(isinstance(spec, dict) and type(spec.get("applicable")) is bool,
                        f"{eid}: layerApplicability.{layer_name} requires boolean applicable")
                if spec["applicable"] is False:
                    require(nonblank(spec.get("justification")) and len(spec["justification"].strip()) >= 10,
                            f"{eid}: layerApplicability.{layer_name} requires explicit justification")
                    require(layers[layer_name] is False,
                            f"{eid}: non-applicable layer {layer_name} cannot be marked True")
                    na_layers.add(layer_name)
        for field in ("electricalParams", "thermalParams", "parasitics"):
            require(isinstance(entry.get(field), dict), f"{eid}: invalid {field}")
        for layer, field in LAYER_FIELDS.items():
            require(not layers[layer] or entry.get(field), f"{eid}: {layer} set but {field} empty")
        parity_flag = entry.get("referenceParityVerified")
        require(type(parity_flag) is bool, f"{eid}: invalid referenceParityVerified")
        if parity_flag is True:
            refs = entry.get("verifiedReferences")
            obs_path = entry.get("referenceObservations")
            variants = entry.get("verifiedVariants")
            require(isinstance(refs, list) and refs and all(nonblank(r) for r in refs)
                    and nonblank(obs_path),
                    f"{eid}: no evidence of exact device parity in the family catalog")
            required_layers = REQUIRED_LAYERS - na_layers
            require(required_layers, f"{eid}: no applicable layers for parity")
            validate_reference_observations(
                ROOT, eid, refs, {lk: [obs_path] for lk in required_layers},
                required_layers=required_layers,
            )
            if variants is not None:
                req_dims = {"functional", "physical", "electrical", "visual", "regression"}
                require(isinstance(variants, dict) and set(variants) >= set(refs),
                        f"{eid}: verifiedVariants must cover every verified reference")
                for ref in refs:
                    dims = variants[ref]
                    require(isinstance(dims, dict) and set(dims) >= req_dims
                            and all(nonblank(dims[d]) for d in req_dims),
                            f"{eid}: variant {ref} missing required 5-dimension evidence")
        status = entry["implementationStatus"]
        require(status in STATUSES, f"{eid}: unknown status {status}")
        require(layers["physicsModel"] == (status != "CATALOG_SPEC_PENDING_SOLVER"),
                f"{eid}: physicsModel contradicts {status}")
        limits = entry["limitations"]
        require(isinstance(limits, list) and (limits or status == "SIMULATED_VERIFIED"),
                f"{eid}: limitations required")
        for lim in limits:
            require(isinstance(lim, dict) and all(nonblank(lim.get(k)) for k in ("evidence", "cause", "impact")),
                    f"{eid}: limitations require evidence, cause and impact")
    require(from_courses <= represented, f"unqueryable course/lab filters: {sorted(from_courses - represented)}")
    return len(from_courses), len(referenced_tests)


def audit_specification(raw, hashes, plan):
    """Compare the published v4 manifest and full course table; no prose auto-grading."""
    records = {r["code"]: r for r in plan["courses"]}
    matched, files = {}, {}
    for n, text in enumerate(raw.decode("utf-8-sig").splitlines(), start=1):
        if not text.startswith("| " + "`"):
            continue
        cells = [cell.strip() for cell in text.strip("|").split("|")]
        key = cells[0].strip("`")
        if key.startswith("data/catalog/"):
            name = key.removeprefix("data/catalog/")
            require(name in SCHEMAS and name not in files and len(cells) == 4
                    and cells[1].strip("`") == SCHEMAS[name]
                    and cells[-1].strip("`").lower() == hashes[name],
                    f"specification line {n}: duplicate or mismatched file/schema/SHA-256 for {key}")
            files[name] = n
        elif key in records or re.fullmatch(r"(?:EL|FI)\d{4}", key):
            require(key in records and key not in matched and len(cells) == 3,
                    f"specification line {n}: duplicate, unknown or malformed course {key}")
            wanted = records[key]
            labs = [v.strip().strip("`") for v in cells[2].split(",")]
            require(cells[1] == wanted["name"] and sorted(labs) == sorted(wanted["labs"]),
                    f"specification line {n}: title or lab assignment mismatch for {key}")
            matched[key] = n
    require(set(files) == set(SCHEMAS) and set(matched) == set(records),
            "missing files or courses in the versioned specification")
    return {"sha256": hashlib.sha256(raw).hexdigest(), "fileLines": files, "courseLines": matched,
            "scope": "Exact schemas, file hashes, titles and labs. No inference of physical or curricular parity."}


# A dated release declaration, not a new version of the historical plan.
# Never infer a migration from the number of True flags alone.
VISUAL_TRANSITION = "carrier-7-20261213"
VISUAL_FROM_SHA256 = "fbbe899945f1b1914c9a043718f74873d4c2248519caaa51eb79d81653dc3b0a"
VISUAL_TO_SHA256 = "e8d30217dc5d315de78e10f0a2113c77d73da34232135b4d776cab1e6ea021b7"
VISUAL_CARRIERS = {
    "ic_comp_inamp_audio": "INAMP_IC",
    "ic_pll_dds_mux_ad633": "RF_IC",
    "dig_ff_counters_msi_alu": "MSI_IC",
    "inst_advanced_vna_spec_logic_fluke": "VINST_POD",
    "rf_telecom_em_2d": "RF_MOD",
    "pcb_fab_repair_tools": "PCB_COUPON",
    "phys_general_ii_iii_bench": "PHYS_RIG",
}


def restore_visual_baseline(current):
    """Undo only seven declarations in memory. No dependency on a stale build/ or dist/."""
    require(hashlib.sha256(current).hexdigest() == VISUAL_TO_SHA256,
            "transition: unrecognized target SHA-256")
    original = current
    token = b'"visual3d": true'
    for key in VISUAL_CARRIERS:
        marker = b'"id": "' + key.encode("ascii") + b'"'
        require(original.count(marker) == 1, f"transition: expected one {key}")
        start = original.index(marker)
        at = original.find(token, start)
        require(at > start, f"transition: missing declaration for {key}")
        original = original[:at] + b'"visual3d": false' + original[at + len(token):]
    require(hashlib.sha256(original).hexdigest() == VISUAL_FROM_SHA256,
            "transition: original SHA-256 cannot be reproduced")
    return original


def verify_visual_delta(original, current):
    """Compare the entire trees, including all non-visual fields and array order."""
    expected = json.loads(original, object_pairs_hook=unique_keys, parse_constant=finite)
    actual = json.loads(current, object_pairs_hook=unique_keys, parse_constant=finite)
    changes = []
    for index, entry in enumerate(expected["entries"]):
        key = entry["id"]
        if key not in VISUAL_CARRIERS:
            continue
        require(entry["layers"]["visual3d"] is False, f"transition: expected false for {key}")
        entry["layers"]["visual3d"] = True
        changes.append({"id": key, "path": f"/entries/{index}/layers/visual3d",
                        "before": False, "after": True, "kind": VISUAL_CARRIERS[key],
                        "nativeFrame": "pending", "commercialParityProven": False})
    require(len(changes) == 7 and {c["id"] for c in changes} == set(VISUAL_CARRIERS)
            and json.dumps(expected, sort_keys=True) == json.dumps(actual, sort_keys=True),
            "transition: expected exactly seven visual3d declarations and no other changes")
    return changes


def audit_spec_transition(raw, hashes, plan, current, transition):
    """Prove an explicit release delta while checking the unmodified publication literally."""
    master = "master_catalog_v4.json"
    require(transition == VISUAL_TRANSITION, "transition: unknown identifier")
    require(hashes[master] == hashlib.sha256(current).hexdigest(),
            "transition: target changed during validation")
    original = restore_visual_baseline(current)
    changes = verify_visual_delta(original, current)
    published = {**hashes, master: hashlib.sha256(original).hexdigest()}
    proof = audit_specification(raw, published, plan)
    proof["transition"] = {
        "id": transition, "literalMatchCurrent": False,
        "publishedSha256": published, "currentSha256": hashes, "changes": changes,
        "scope": "Exact declaration delta only. Native frame review, interaction and visual parity are separate."
    }
    return proof


IPA_LIQUID_TDS_SHA256 = "614c8660641e62cc00097d41ef83cabe95573bac26a67540ddbf2a53bd911f54"


def _match_ipa_density_page(text):
    # The specified density range is not the adjacent specific-gravity range.
    return all(re.search(pattern, text) for pattern in (
        r"824 Technical Data Sheet",
        r"Ver\.\s*3\.04",
        r"Density\s*@\s*20\s*°C[^\n]*ASTM\s+D\s*4052[^\n]*0\.785\s*[—–-]\s*0\.786\s*g/mL",
    ))


def audit_ipa_tds_pilot(mats, datasheets_dir=None):
    """Verify only the documented 20 C density of the pinned MG 824 liquid."""
    rows = [m for m in mats["materials"] if m["id"] == "mat_ipa"]
    require(len(rows) == 1 and f"sha256={IPA_LIQUID_TDS_SHA256[:12]}" in rows[0].get("provenance", ""),
            "824-L TDS: source alias in the pinned material is missing")
    # This is an opt-in witness, not a mutation of the release material manifest.
    base = Path(datasheets_dir or reference_registry.default_datasheets_dir()).resolve()
    path = (base / "mg-824-ipa-tds.pdf").resolve()
    require(path.is_relative_to(base) and path.is_file(),
            "824-L TDS: local PDF missing or outside datasheets folder")
    with path.open("rb") as stream:
        raw = stream.read(4 * 1024 * 1024 + 1)
    require(len(raw) <= 4 * 1024 * 1024 and raw.startswith(b"%PDF-")
            and hashlib.sha256(raw).hexdigest() == IPA_LIQUID_TDS_SHA256,
            "824-L TDS: bytes or SHA-256 did not match")
    try:
        import fitz
    except ImportError as exc:
        raise ValueError("824-L TDS: local PDF parser PyMuPDF not installed") from exc
    try:
        with fitz.open(stream=raw, filetype="pdf") as doc:
            require(doc.page_count >= 2, "824-L TDS: cited page 2 not available")
            text = doc[1].get_text(sort=True)
    except (RuntimeError, IndexError) as exc:
        raise ValueError("824-L TDS: cited page 2 unreadable") from exc
    require(_match_ipa_density_page(text), "824-L TDS: page 2 lacks the exact reference and conditions")
    rho = rows[0].get("densityKgM3")
    require(type(rho) in (int, float) and math.isfinite(rho) and 785 <= rho <= 786,
            "824-L TDS: catalog density outside the documented interval")
    volume = 1e-6  # 1 mL in SI.
    return {"materialId": "mat_ipa", "documentId": "MG-824-L-TDS", "supplier": "MG Chemicals",
            "revision": "Ver. 3.04 (24 May 2023)", "sha256": IPA_LIQUID_TDS_SHA256,
            "url": "https://mgchemicals.com/downloads/tds/tds-824-l.pdf", "page": 2, "method": "ASTM D4052",
            "status": "local_sha_page_and_density_verified", "temperatureC": 20,
            "densityKgM3": {"catalog": rho, "minimum": 785, "maximum": 786},
            "sampleVolumeM3": volume, "sampleMassKg": round(rho * volume, 12),
            "sampleMassIntervalKg": [0.000785, 0.000786],
            "manufacturerVerified": False, "scope": "documentary comparison for density only"}


def audit_materials(mats):
    """Cross-check all records and SI invariants, not the truth of a datasheet."""
    from material_properties import evaluate

    def check(result, key, expected):
        require(math.isclose(result[key], expected, rel_tol=1e-11, abs_tol=0.0),
                f"{result['materialId']}: inconsistent {key}")

    checks = Counter()
    inventory = {}
    # Do not infer a solid phase or state of cure from a nominal softening point.
    uncertain = {"mat_electrolyte_liion", "mat_thermal_paste", "mat_adhesive_epoxy_ca", "mat_flux_rosin"}
    for row in mats["materials"]:
        ident = row["id"]
        family = row["family"]
        lookup = evaluate({"materialId": ident})
        require(lookup["properties"] == {key: row[key] for key in UNITS}
                and lookup["units"] == UNITS and lookup["provenance"] == row["provenance"]
                and lookup["name"] == row["name"] and lookup["family"] == family,
                f"{ident}: material lookup changed values, units or provenance")
        matched = inventory[ident] = ["lookup"]
        if row["meltingPointC"] > 25 and ident not in uncertain:
            # 100 mm x 1 mm², 5 K above reference. Back-substitute into SI balances.
            bar = evaluate({"materialId": ident, "lengthM": .1, "areaM2": 1e-6, "tempC": 25})
            check(bar, "volumeM3", 1e-7)
            check(bar, "massKg", row["densityKgM3"] * 1e-7)
            check(bar, "heatCapacityJPerK", row["densityKgM3"] * row["specificHeatJkgK"] * 1e-7)
            check(bar, "thermalResistanceKPerW", 100000 / row["thermalConductivityWmK"])
            check(bar, "deltaLengthM", row["ctePpmK"] * 5e-7)
            matched.append("bar")
            if family in {"conductors", "resistive"}:
                check(bar, "resistanceOhm", 1e5 * row["resistivityOhmM"] * (1 + 5*row["tempCoeffPerK"]))
                matched.append("resistance")
            else:
                require("resistanceOhm" not in bar, f"{ident}: invalid DC resistor assumption")
        if family in {"dielectrics", "insulators", "pcb_substrates"}:
            sample = evaluate({"model": "parallel_plate", "materialId": ident,
                               "lengthM": .001, "areaM2": .01, "voltageV": -2})
            check(sample, "fieldVPerM", -2000.)
            check(sample, "capacitanceF", 8.8541878188e-11 * row["relativePermittivity"])
            check(sample, "chargeC", -2 * sample["capacitanceF"])
            check(sample, "storedEnergyJ", -sample["chargeC"])
            matched.append("parallel_plate")
        if family == "magnetics":
            sample = evaluate({"model": "closed_core", "materialId": ident, "lengthM": .1,
                               "areaM2": .0001, "turns": 10, "currentA": -.01})
            check(sample, "fieldAPerM", -1.)
            check(sample, "fluxDensityT", -1.25663706127e-6 * row["relativePermeability"])
            check(sample, "inductanceH", -1000 * sample["fluxWb"])
            check(sample, "storedEnergyJ", -.05 * sample["fluxWb"])
            matched.append("closed_core")
        if family in {"semiconductors", "thermal_interface", "encapsulants", "pcb_substrates"}:
            request = {"model": "thermal_stack", "layers": [{"materialId": ident, "thicknessM": .0001}],
                       "areaM2": .0001, "powerW": .5, "sinkC": 25., "contactsKPerW": [.1, .2]}
            stack = evaluate(request)
            resistance = .3 + 1 / row["thermalConductivityWmK"]
            check({**stack, "materialId": ident}, "thermalResistanceKPerW", resistance)
            check({**stack, "materialId": ident}, "sourceC", 25 + .5 * resistance)
            matched.append("thermal_stack")
        if family in {"solders", "printing_3d", "mechanical"}:
            heat = evaluate({"model": "sensible_heat", "materialId": ident, "massKg": .002,
                             "initialC": 20., "finalC": 25.})
            check(heat, "sensibleHeatJ", row["specificHeatJkgK"] / 100)
            matched.append("sensible_heat")
        if family == "chemicals":
            fl = evaluate({"model": "chemical_fluid", "materialId": ident, "volumeM3": 1e-6, "tempC": 20.})
            check(fl, "massKg", row["densityKgM3"] * 1e-6)
            check(fl, "relativePermittivity", row["relativePermittivity"])
            matched.append("chemical_fluid")
        if family == "adhesives":
            ad = evaluate({"model": "cured_dielectric", "materialId": ident, "thicknessM": 1e-3, "areaM2": 1e-4})
            check(ad, "breakdownVoltageV", row["dielectricStrengthVmm"])
            check(ad, "thermalResistanceKPerW", 1e-3 / (1e-4 * row["thermalConductivityWmK"]))
            matched.append("cured_dielectric")
        if family == "electrolytes":
            el = evaluate({"model": "ionic_electrolyte", "materialId": ident, "thicknessM": 25e-6, "areaM2": 1e-4, "tempC": 25.})
            check(el, "ionicConductivitySPerM", 1.0 / row["resistivityOhmM"])
            check(el, "separatorResistanceOhm", row["resistivityOhmM"] * 25e-6 / 1e-4)
            matched.append("ionic_electrolyte")
        checks.update(matched)

    ds_base = Path(reference_registry.default_datasheets_dir()).resolve()
    evidence = {}
    for m in mats["materials"]:
        tds = m.get("manufacturerTds") if isinstance(m.get("manufacturerTds"), dict) else None
        tds_verified = False
        if tds and all(nonblank(tds.get(k)) for k in ("supplier", "documentId", "url", "sha256")) and isinstance(tds.get("page"), int):
            local_name = tds.get("localFilename", "")
            if local_name:
                pdf_p = (ds_base / local_name).resolve()
                if pdf_p.is_relative_to(ds_base) and pdf_p.is_file():
                    tds_verified = (hashlib.sha256(pdf_p.read_bytes()).hexdigest().lower() == tds["sha256"].lower())
            ranges = tds.get("expectedScalarRanges")
            if isinstance(ranges, dict):
                for prop_k, bounds in ranges.items():
                    require(isinstance(bounds, list) and len(bounds) == 2,
                            f"{m['id']}: invalid expectedScalarRanges for {prop_k}")
                    val = m.get(prop_k)
                    require(isinstance(val, (int, float)) and bounds[0] <= float(val) <= bounds[1],
                            f"{m['id']}: {prop_k}={val} outside manufacturerTds range {bounds}")
        evidence[m["id"]] = {
            "class": "bounded_test" if len(inventory[m["id"]]) > 1 else "catalog_only",
            "family": m["family"], "name": m["name"], "provenance": m["provenance"],
            "manufacturerVerified": tds_verified,
            "tdsDocumentId": tds.get("documentId") if tds else None,
        }
    return {"scope": "SI checks against stored scalars + local SHA-256 verified manufacturerTds when present.",
            "checks": dict(checks), "modelsByMaterial": inventory,
            "evidenceCounts": dict(Counter(m["class"] for m in evidence.values())),
            "manufacturerTdsVerifiedCount": sum(1 for m in evidence.values() if m["manufacturerVerified"]),
            "evidenceByMaterial": evidence}


def audit_expansion(faults):
    ds = load(ROOT)
    summary = report(ds)
    tables = sum(len(s["table_rows"]) for s in ds.scope["sections"])
    labelled = summary["rows"] - tables
    require(not summary["missing_domains"] and not summary["coverage"].get("unmapped")
            and tables >= 430 and labelled >= 33 and len(ds.prose) >= 53,
            "missing master expansion domains, table rows, labelled rows or narrative statements")
    narrative = {ident for a in ds.prose.values() for ident in a.get("annotationIds", [])}
    rows = {i["id"]: i for i in ds.items}
    action_bindings = {action["id"]: entry["id"] for entry in rows.values()
                       for action in entry.get("toolActions", [])}
    require(set(action_bindings) == {t["id"] for t in faults["workbenchTools"]},
            "expansion tools differ from the master taxonomy")
    files = [CAT_DIR / "expansion_scope.json", CAT_DIR / "expansion_prose.json",
             *sorted((CAT_DIR / "expansion").glob("*.json"))]
    return {"sections": summary["section_count"], "rows": summary["rows"],
            "tableRows": tables, "labelledStatements": labelled, "prose": summary["prose"],
            "coverage": summary["coverage"], "annotations": len(rows),
            "rowAnnotations": len(rows) - len(narrative), "narrativeAnnotations": len(narrative),
            "referenceMentions": sum(len(r["references"]) for r in rows.values()),
            "toolBindings": action_bindings, "completeReferenceParity": summary["complete_reference_parity"],
            "sha256": {str(p.relative_to(CAT_DIR).as_posix()): hashlib.sha256(p.read_bytes()).hexdigest()
                       for p in files}}


def tool_checks(tools, registered):
    """Check the supplied CTest route, not just that a nonempty string was provided."""
    sources = {"lab3d_workshop": "tests/workshop_ui.inc",
               "lab3d_gdm_virtual_fuse": "tests/fuse_cutaway_ui.inc",
               "lab3d_fitted_terminals": "src/lab_3d/main.cpp"}
    definitions = {}
    indexed = {}
    for ident, tool in tools.items():
        if not tool["functional3d"]:
            continue
        suite, _, value = tool["verified3dCheck"].partition("/")
        require(suite in registered and suite in sources, f"{ident}: unknown tool test suite")
        if suite not in definitions:
            text = (ROOT / sources[suite]).read_text(encoding="utf-8-sig")
            definitions[suite] = set(re.findall(r'\baddCheck\s*\(\s*"([^"]+)"', text))
        checks = value.split(",")
        expected = {"tool_tweezers": {"r4_fuse_grip_3d", "r4_fuse_seat_3d", "r4_fuse_latch_and_restore"},
                    "tool_caliper": {"caliper_centres_noninvasive"}}.get(ident, {"wk_" + ident})
        require(len(checks) == len(expected) and set(checks) == expected
                and expected <= definitions[suite] and not expected.intersection(indexed),
                f"{ident}: mismatched, duplicate or absent 3D check")
        indexed.update({name: {"id": ident, "suite": suite} for name in checks})
    return indexed


def audit_ui_reports(paths, expected):
    """Read existing Qt JSON reports on request. Never launch a GUI in schema checks."""
    found, inputs = {}, []
    for path in paths:
        path = Path(path).resolve(strict=True)
        raw = path.read_bytes()
        doc = json.loads(raw.decode("utf-8-sig"), object_pairs_hook=unique_keys,
                         parse_constant=finite, parse_float=finite)
        source, checks = doc["input_source"], doc["checks"]
        require(doc["all_passed"] is True and type(doc["fails"]) is int and doc["fails"] == 0
                and nonblank(source) and nonblank(doc["timestamp"]) and isinstance(checks, list) and checks
                and all(c["pass"] is True and nonblank(c["name"]) for c in checks)
                and len({c["name"] for c in checks}) == len(checks),
                f"{path}: failing or malformed UI report")
        relevant = [c for c in checks if c["name"] in expected]
        require(relevant, f"{path}: UI report has no requested tool checks")
        inputs.append({"path": str(path), "sha256": hashlib.sha256(raw).hexdigest(),
                       "timestamp": doc["timestamp"], "inputSource": source, "checks": len(checks)})
        for record in relevant:
            name = record["name"]
            require(name not in found, f"multiple results for {name}; use one run per suite")
            detail = record.get("detail")
            require(isinstance(detail, str) and detail.strip(), f"{name}: missing interaction details")
            evidence = {**expected[name], "reportIndex": len(inputs) - 1, "detail": detail}
            if record.get("screenshot"):
                png = (path.parent / record["screenshot"]).resolve(strict=True)
                require(png.parent == path.parent and png.suffix.lower() == ".png"
                        and png.is_file() and png.stat().st_size < 64 * 1024 * 1024,
                        f"{name}: screenshot outside this run or invalid image")
                image = png.read_bytes()
                require(image.startswith(b"\x89PNG\r\n\x1a\n") and image.endswith(b"IEND\xaeB\x60\x82"),
                        f"{name}: missing PNG boundaries")
                evidence.update(screenshot=str(png), screenshotSha256=hashlib.sha256(image).hexdigest())
            found[name] = evidence
    require(set(found) == set(expected), f"missing UI checks: {sorted(set(expected)-set(found))}")
    return {"scope": "Supplied Qt test reports only; no inferred hardware, OS mouse or visual parity.",
            "tools": len({d["id"] for d in found.values()}), "reports": inputs, "checks": found,
            "checksWithCapture": sum("screenshot" in d for d in found.values())}


def audit_footprints():
    from material_properties import evaluate
    source = CAT_DIR / "expansion/materials.json"
    raw = source.read_bytes()
    rows = json.loads(raw.decode("utf-8"), object_pairs_hook=unique_keys)["items"]
    examples, pads, terminals = {}, 0, 0
    for row in rows:
        for ref, identifier in row.get("footprintExamples", {}).items():
            require(ref in row["references"] and ref not in examples, f"ambiguous footprint {ref}")
            sample = evaluate({"model": "footprint", "reference": ref})
            require(sample["footprintId"] == identifier, f"footprint {ref} changed")
            pads += len(sample["pads"])
            terminals += len(sample["terminals"])
            examples[ref] = {"identifier": identifier, "sha256": sample["sourceSha256"],
                             "padCount": len(sample["pads"]), "terminalCount": len(sample["terminals"]),
                             "minimumPinCenterDistanceMm": sample["minimumPinCenterDistanceMm"]}
    require(len(examples) >= 34 and raw == source.read_bytes(), "footprint inventory incomplete or changed")
    return {"scope": "Installed KiCad reference examples; not complete 3D bodies or measured tolerances.",
            "sourceSha256": hashlib.sha256(raw).hexdigest(), "count": len(examples), "padCount": pads,
            "terminalCount": terminals, "examples": examples}


def audit_native(cli, entries, plan, hashes):
    # Use fixed arguments only: the data in a teaching model is never a command.
    def run(*args):
        result = subprocess.run([str(cli), *args], check=True, capture_output=True, timeout=20,
                                creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        return json.loads(result.stdout.decode("utf-8-sig"), object_pairs_hook=unique_keys,
                          parse_float=finite, parse_constant=finite)
    digest = hashlib.sha256(cli.read_bytes()).hexdigest()
    summary = run("--v4-catalog-summary")
    require(summary.get("ok") is True and summary["fileSha256"] == hashes,
            "native catalog versions differ from validated source")
    require(run("--v4-plan809") == plan, "native curriculum changed during loading")
    query = run("--v4-catalog-search", "*")
    actual = index(query["entries"], "native", len(entries))
    require(query.get("ok") is True and query["matchCount"] == len(actual) == len(entries),
            "native search count differs")
    for entry in entries:
        eid = entry["id"]
        row = actual[eid]
        for field in ("name", "family", "category", "layers", "referenceParityVerified",
                      "implementationStatus", "plan809Courses", "labIds", "faultModes", "pinout",
                      "footprintPcb", "schematicSymbol", "package3d", "datasheetRef"):
            require(row[field] == entry[field], f"{eid}: native {field} differs")
        require(all(type(flag) is bool for flag in row["layers"].values()) and
                row["referenceParityVerified"] == entry["referenceParityVerified"] and
                row["totalLayers"] == len(REQUIRED_LAYERS) and
                row["declaredLayers"] == row["verifiedLayers"] == sum(entry["layers"].values()) and
                row["limitations"] == [lim["evidence"] for lim in entry["limitations"]],
                f"{eid}: inconsistent flags, parity or limitations in native results")
    args = ["--v4-vinstrument", "tinysa", "--v4-p1", "100", "--v4-p2", "20", "--v4-power-w", "100"]
    route = next(e["teachingModels"]["instruments_spectrum"] for e in entries
                 if "instruments_spectrum" in e.get("teachingModels", {}))
    require(route["arguments"] == args, "native spectrum example differs from its acceptance case")
    spectrum = run(*args)
    require(spectrum.get("ok") is True and spectrum.get("instrument") == "tinysa" and
            spectrum["measurements"]["centerMHz"] == 100 and spectrum["measurements"]["rbwKHz"] == 100,
            "native spectrum example failed")
    require(hashlib.sha256(cli.read_bytes()).hexdigest() == digest, "native binary changed during inspection")
    return {"sha256": digest, "entriesCompared": len(actual),
            "layerFlagsCompared": sum(len(x["layers"]) for x in actual.values()),
            "planMatches": True, "fileHashesMatch": True, "spectrum": spectrum}


def audit_report(cat, mats, plan, faults, mapping, hashes, pairs, test_count):
    entries = cat["entries"]
    flags = Counter(k for e in entries for k, value in e["layers"].items() if value)
    links = [{"course": r["course"], "family": r["family"], "status": r["status"],
              "ids": [e["id"] for e in r["entries"]],
              **({"modelHost": r["modelHost"]} if "modelHost" in r else {})} for r in mapping["relationships"]]
    examples = {r["family"]: {"model": r["model"], "examples": r.get("examples", [])}
                for r in mapping["relationships"] if "model" in r}
    return {"schema": "tec.catalog-trace-audit/1", "ok": True,
            "scope": "Structural consistency and bounded didactic examples; not device or hardware parity.",
            "catalogVersion": cat["version"], "planVersion": plan["version"],
            "sha256": {**hashes, "expansion_course_bridge.json":
                       hashlib.sha256((CAT_DIR / "expansion_course_bridge.json").read_bytes()).hexdigest()},
            "counts": {"entries": len(entries), "families": len({e["family"] for e in entries}),
                       "materials": len(mats["materials"]), "materialFamilies": len({m["family"] for m in mats["materials"]}),
                       "laboratories": len(plan["laboratories"]), "courses": len(plan["courses"]),
                       "softwareReferences": len(plan["softwareReferences"]), "courseLabLinks": pairs,
                       "registeredTestsReferenced": test_count, "faults": len(faults["faultModes"]),
                       "tools": len(faults["workbenchTools"]), "layersTrue": sum(flags.values()),
                       "layersFalse": len(REQUIRED_LAYERS) * len(entries) - sum(flags.values()),
                       "referenceParityVerified": sum(e["referenceParityVerified"] for e in entries),
                       "reachableCourseMemberships": sum(len(e["plan809Courses"]) for e in entries),
                       "reachableLabMemberships": sum(len(e["labIds"]) for e in entries),
                       "distinctTeachingModels": len(examples),
                       "evaluatedPythonExamples": sum(len(r["examples"]) for r in examples.values())},
            "layers": flags, "statuses": Counter(e["implementationStatus"] for e in entries),
            "negativeLayersByEntry": {e["id"]: sorted(k for k, v in e["layers"].items() if not v)
                                        for e in entries},
            "nonVisualEntries": [e["id"] for e in entries if not e["layers"]["visual3d"]],
            "courseFamilyStatuses": mapping["statuses"], "links": links, "teachingModels": examples}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    output = parser.add_mutually_exclusive_group()
    output.add_argument("--markdown", action="store_true", help="Print validated course/lab links as a table")
    output.add_argument("--json", action="store_true", help="Emit machine-readable audit and examples")
    parser.add_argument("--cli", type=Path, help="Also compare all native fields via this built lab_cli")
    parser.add_argument("--footprints", action="store_true", help="Inspect the installed KiCad footprint examples")
    parser.add_argument("--material-tds", action="store_true",
                        help="Check the pinned local IPA TDS (LAB_DATASHEETS_DIR, no network)")
    specification = parser.add_mutually_exclusive_group()
    specification.add_argument("--spec", action="store_true", help="Check document hashes and every published course row")
    specification.add_argument("--spec-transition", choices=(VISUAL_TRANSITION,),
                               help="Verify the historical manifest plus an explicitly pinned release delta")
    parser.add_argument("--ui-report", action="append", type=Path,
                        help="Audit a supplied Qt report; repeat for workshop, fuse and caliper")
    args = parser.parse_args()
    try:
        (cat, mats, plan, faults), hashes = zip(*(load_json(name) for name in SCHEMAS))
        pairs, test_count = validate(cat, mats, plan, faults)
        tolerance_policy = reference_registry.load_tolerance_policy()
        ref_sources = reference_registry.load_all_sources(verify_pdf=False)
        mapping = course_report(root=ROOT, with_examples=True)
        require(mapping["statuses"].get("gap", 0) == 0, "course/family links without a consumer")
        declared = {(e["id"], family) for e in cat["entries"] for family in e.get("teachingModels", {})}
        used = {(r["modelHost"], r["family"]) for r in mapping["relationships"] if "modelHost" in r}
        require(declared == used, f"model(s) not connected to courses: {sorted(declared ^ used)}")
        audit = audit_report(cat, mats, plan, faults, mapping, dict(zip(SCHEMAS, hashes)), pairs, test_count)
        audit["tolerancePolicyVersion"] = tolerance_policy["version"]
        audit["referenceSourcesCount"] = len(ref_sources)
        if args.spec or args.spec_transition:
            raw = (ROOT / "docs" / "PLAN_V4_MASTER_CATALOG_SPEC.md").read_bytes()
            digest = dict(zip(SCHEMAS, hashes))
            if args.spec:
                audit["specification"] = audit_specification(raw, digest, plan)
            else:
                current = (CAT_DIR / "master_catalog_v4.json").read_bytes()
                audit["specification"] = audit_spec_transition(raw, digest, plan, current, args.spec_transition)
        audit["expansion"] = audit_expansion(faults)
        audit["materialChecks"] = audit_materials(mats)
        if args.material_tds:
            audit["materialChecks"]["documentaryPilot"] = audit_ipa_tds_pilot(mats)
        if args.ui_report:
            suites = {t["verified3dCheck"].partition("/")[0] for t in faults["workbenchTools"] if t["functional3d"]}
            checks = tool_checks({t["id"]: t for t in faults["workbenchTools"]}, suites)
            audit["uiReports"] = audit_ui_reports(args.ui_report, checks)
        if args.footprints:
            audit["footprints"] = audit_footprints()
        if args.cli:
            audit["native"] = audit_native(args.cli.resolve(strict=True), cat["entries"], plan, dict(zip(SCHEMAS, hashes)))
    except (OSError, KeyError, IndexError, TypeError, ValueError, OverflowError, AttributeError,
            StopIteration, subprocess.SubprocessError) as exc:
        print(f"CATALOG_V4_VALIDATE: fails=1: {exc}", file=sys.stderr)
        return 1
    if args.json:
        print(json.dumps(audit, ensure_ascii=False, allow_nan=False, indent=2))
        return 0
    if args.markdown:
        print("| Código | Curso o agrupador | Laboratorios asociados |\n|---|---|---|")
        for course in plan["courses"]:
            refs = ", ".join(f"`{lab}`" for lab in course["labs"])
            print(f"| `{course['code']}` | {course['name']} | {refs} |")
        return 0
    if args.material_tds:
        print(json.dumps(audit["materialChecks"]["documentaryPilot"], ensure_ascii=False))
        return 0
    for name, digest in zip(SCHEMAS, hashes):
        print(f"SHA256 {name} {digest}")
    entries = cat["entries"]
    layer_counts = Counter(k for e in entries for k, flag in e["layers"].items() if flag)
    print("Declared layers:", json.dumps(layer_counts, sort_keys=True))
    if args.footprints:
        print(f"KiCad footprint examples={audit['footprints']['count']}, "
              f"pads={audit['footprints']['padCount']}, terminals={audit['footprints']['terminalCount']}")
    if args.spec_transition:
        print("Catalog transition:", args.spec_transition, "historical SHA-256:", VISUAL_FROM_SHA256,
              "new SHA-256:", VISUAL_TO_SHA256, "literal match: no; seven native frame reviews pending")
    if args.spec or args.spec_transition:
        print("Specification SHA-256:", audit["specification"]["sha256"],
              "matched courses:", len(audit["specification"]["courseLines"]))
    print("Extended catalog:", audit["expansion"]["coverage"], "prose:", audit["expansion"]["prose"])
    print("SI checks:", audit["materialChecks"]["checks"])
    if args.ui_report:
        print("Supplied Qt checks:", len(audit["uiReports"]["checks"]), "tools:", audit["uiReports"]["tools"])
    print("Statuses:", json.dumps(Counter(e["implementationStatus"] for e in entries), sort_keys=True))
    print(f"Per-entry projections: courses={sum(len(e['plan809Courses']) for e in entries)}, "
          f"labs={sum(len(e['labIds']) for e in entries)}, models={len(used)}")
    print(f"Flags: {sum(layer_counts.values())}/{len(entries)*len(REQUIRED_LAYERS)} declared, "
          f"reference parity={sum(e['referenceParityVerified'] for e in entries)}")
    print(f"Course/lab filters={pairs}, referenced tests={test_count}, course/family links={mapping['statuses']}")
    print(f"Catalog tools={len(faults['workbenchTools'])}, declared 3D={sum(t['functional3d'] for t in faults['workbenchTools'])}")
    print(f"CATALOG_V4_VALIDATE: entries={len(entries)} materials={len(mats['materials'])} "
          f"labs={len(plan['laboratories'])} courses={len(plan['courses'])} faults={len(faults['faultModes'])} fails=0")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
