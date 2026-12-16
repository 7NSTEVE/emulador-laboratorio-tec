"""Independent registry of traceable manufacturer reference sources for Catalog v4.

Separation from simulation (anti-circularity):
- This module reads ONLY static datasheet/TDS source files under data/catalog/reference_sources/
  and data/catalog/tolerance_policy.json, plus optionally verifies the SHA-256 and page count
  of external manufacturer PDFs stored outside the repository (default: D:\\Descargas\\Datasheets).
- It NEVER imports or executes the circuit solver, KiCad exporter, or 3D renderer.
"""
from __future__ import annotations

import hashlib
import json
import math
import os
from pathlib import Path
import re
from typing import Any

ROOT = Path(__file__).resolve().parents[2]
SOURCES_DIR = ROOT / "data" / "catalog" / "reference_sources"
POLICY_PATH = ROOT / "data" / "catalog" / "tolerance_policy.json"

REQUIRED_LAYERS = (
    "visual3d",
    "materialDims",
    "package",
    "symbol",
    "footprint",
    "pinout",
    "electrical",
    "physicsModel",
    "thermalMech",
    "parasitics",
    "faults",
    "datasheet",
    "automatedTests",
)
VALID_KINDS = ("typical", "max", "min", "nominal", "exact", "range_mid")
HEX64_RE = re.compile(r"^[0-9a-fA-F]{64}$")
PART_SLUG_RE = re.compile(r"^[A-Za-z0-9._+-]{1,64}$")


def _reject_duplicates(pairs: list[tuple[str, Any]]) -> dict[str, Any]:
    out: dict[str, Any] = {}
    for k, v in pairs:
        if k in out:
            raise ValueError(f"duplicate JSON key: {k}")
        out[k] = v
    return out


def _read_json(path: Path) -> dict[str, Any]:
    raw = path.read_text(encoding="utf-8-sig")
    data = json.loads(raw, object_pairs_hook=_reject_duplicates)
    if not isinstance(data, dict):
        raise ValueError(f"{path.name}: expected JSON object")
    return data


def _nonblank(val: Any) -> bool:
    return isinstance(val, str) and bool(val.strip())


def load_tolerance_policy(policy_path: Path = POLICY_PATH) -> dict[str, Any]:
    policy = _read_json(policy_path)
    if policy.get("schema") != "catalog.tolerance-policy/1":
        raise ValueError("tolerance_policy.json: invalid schema")
    layers = policy.get("layers")
    if not isinstance(layers, dict) or set(layers.keys()) != set(REQUIRED_LAYERS):
        raise ValueError("tolerance_policy.json: must define all 13 layers")
    for layer, spec in layers.items():
        if not isinstance(spec, dict) or not _nonblank(spec.get("metricKind")) or not _nonblank(spec.get("basis")):
            raise ValueError(f"tolerance_policy.json: incomplete spec for {layer}")
        rel = spec.get("maxRelativeTolerance")
        if type(rel) not in (int, float) or not math.isfinite(rel) or rel < 0:
            raise ValueError(f"tolerance_policy.json: invalid maxRelativeTolerance for {layer}")
    return policy


def default_datasheets_dir() -> Path:
    env = os.environ.get("LAB_DATASHEETS_DIR", "").strip()
    if env:
        return Path(env)
    return Path(r"D:\Descargas\Datasheets")


def verify_local_pdf(
    local_filename: str,
    expected_sha256: str,
    required_pages: list[int],
    datasheets_dir: Path | None = None,
) -> dict[str, Any]:
    """Verify external manufacturer PDF hash and page bounds when present locally."""
    if "/" in local_filename or "\\" in local_filename or ".." in local_filename or ":" in local_filename:
        raise ValueError(f"localFilename must be a bare filename, got: {local_filename}")
    base = datasheets_dir if datasheets_dir is not None else default_datasheets_dir()
    pdf_path = base / local_filename
    if not pdf_path.is_file():
        return {"present": False, "path": str(pdf_path), "sha256Match": False, "pagesValid": False, "pageCount": 0}
    raw = pdf_path.read_bytes()
    actual_sha = hashlib.sha256(raw).hexdigest().lower()
    sha_match = actual_sha == expected_sha256.lower()
    is_pdf = raw.startswith(b"%PDF")
    page_count = 0
    pages_valid = False
    if is_pdf:
        try:
            import fitz  # PyMuPDF
            with fitz.open(str(pdf_path)) as doc:
                page_count = doc.page_count
            pages_valid = all(1 <= p <= page_count for p in required_pages)
        except ImportError:
            try:
                import pypdf
                reader = pypdf.PdfReader(str(pdf_path))
                page_count = len(reader.pages)
                pages_valid = all(1 <= p <= page_count for p in required_pages)
            except ImportError:
                # Fallback without PyMuPDF/pypdf: verify PDF header and EOF marker only
                pages_valid = b"%%EOF" in raw[-2048:]
                page_count = -1
    return {
        "present": True,
        "path": str(pdf_path),
        "sizeBytes": len(raw),
        "actualSha256": actual_sha,
        "sha256Match": sha_match,
        "isPdf": is_pdf,
        "pageCount": page_count,
        "pagesValid": pages_valid,
    }


def validate_source_record(
    record: dict[str, Any],
    policy: dict[str, Any] | None = None,
    *,
    verify_pdf: bool = False,
    datasheets_dir: Path | None = None,
) -> dict[str, Any]:
    """Validate a single commercial part reference source definition."""
    if policy is None:
        policy = load_tolerance_policy()
    if record.get("schema") != "catalog.reference-source/1":
        raise ValueError("reference source: invalid schema")
    part = record.get("part")
    if not _nonblank(part) or not PART_SLUG_RE.fullmatch(part):
        raise ValueError(f"reference source: invalid part name: {part!r}")
    if not _nonblank(record.get("expansionItemId")):
        raise ValueError(f"{part}: missing expansionItemId")
    if not _nonblank(record.get("manufacturer")):
        raise ValueError(f"{part}: missing manufacturer")

    doc = record.get("document")
    if not isinstance(doc, dict):
        raise ValueError(f"{part}: missing document metadata")
    for k in ("title", "documentId", "revision", "url", "localFilename", "sha256"):
        if not _nonblank(doc.get(k)):
            raise ValueError(f"{part}: document.{k} is required")
    if not HEX64_RE.fullmatch(doc["sha256"]):
        raise ValueError(f"{part}: document.sha256 must be 64 hex chars")
    if not doc["url"].startswith(("https://", "http://")):
        raise ValueError(f"{part}: document.url must be http(s)")

    params = record.get("parameters")
    if not isinstance(params, list) or not params:
        raise ValueError(f"{part}: parameters must be a non-empty list")

    seen_layers: set[str] = set()
    cited_pages: list[int] = []
    for idx, p in enumerate(params):
        if not isinstance(p, dict):
            raise ValueError(f"{part}: parameter[{idx}] must be an object")
        layer = p.get("layer")
        if layer not in REQUIRED_LAYERS:
            raise ValueError(f"{part}: unknown layer {layer!r}")
        if layer in seen_layers:
            raise ValueError(f"{part}: duplicate layer entry {layer}")
        seen_layers.add(layer)
        for k in ("metric", "unit", "condition", "kind"):
            if not _nonblank(p.get(k)):
                raise ValueError(f"{part}/{layer}: missing {k}")
        if p["kind"] not in VALID_KINDS:
            raise ValueError(f"{part}/{layer}: invalid kind {p['kind']!r}")
        page = p.get("page")
        if type(page) is not int or page < 1:
            raise ValueError(f"{part}/{layer}: page must be integer >= 1")
        cited_pages.append(page)
        expected = p.get("expected")
        tol = p.get("tolerance")
        if type(expected) not in (int, float) or not math.isfinite(expected):
            raise ValueError(f"{part}/{layer}: invalid expected value")
        if type(tol) not in (int, float) or not math.isfinite(tol) or tol < 0:
            raise ValueError(f"{part}/{layer}: invalid tolerance")

    na_raw = record.get("notApplicableLayers") or {}
    if not isinstance(na_raw, dict):
        raise ValueError(f"{part}: notApplicableLayers must be a dict")
    na_layers: dict[str, str] = {}
    for layer_name, just in na_raw.items():
        if layer_name not in REQUIRED_LAYERS:
            raise ValueError(f"{part}: unknown notApplicableLayers key {layer_name!r}")
        if not _nonblank(just) or len(just.strip()) < 10:
            raise ValueError(f"{part}/{layer_name}: notApplicableLayers requires justification >= 10 chars")
        if layer_name in seen_layers:
            raise ValueError(f"{part}/{layer_name}: layer cannot be both observed and notApplicable")
        na_layers[layer_name] = just.strip()

    missing = sorted(set(REQUIRED_LAYERS) - seen_layers - set(na_layers))
    if missing:
        raise ValueError(f"{part}: missing required layers in source record: {missing}")

    pdf_check = None
    if verify_pdf:
        pdf_check = verify_local_pdf(doc["localFilename"], doc["sha256"], cited_pages, datasheets_dir)
        if pdf_check["present"]:
            if not pdf_check["sha256Match"]:
                raise ValueError(
                    f"{part}: local PDF SHA-256 mismatch "
                    f"(expected {doc['sha256'].lower()}, got {pdf_check['actualSha256']})"
                )
            if not pdf_check["pagesValid"]:
                raise ValueError(
                    f"{part}: cited page exceeds local PDF pageCount={pdf_check['pageCount']}"
                )
    return {
        "part": part,
        "expansionItemId": record["expansionItemId"],
        "manufacturer": record["manufacturer"],
        "document": doc,
        "parameters": params,
        "notApplicableLayers": na_layers,
        "probe": record.get("probe", {}),
        "pdfCheck": pdf_check,
    }


def load_all_sources(
    sources_dir: Path = SOURCES_DIR,
    policy_path: Path = POLICY_PATH,
    *,
    verify_pdf: bool = False,
    datasheets_dir: Path | None = None,
) -> dict[str, dict[str, Any]]:
    policy = load_tolerance_policy(policy_path)
    loaded: dict[str, dict[str, Any]] = {}
    if not sources_dir.is_dir():
        return loaded
    for path in sorted(sources_dir.glob("*.json")):
        rec = validate_source_record(
            _read_json(path),
            policy,
            verify_pdf=verify_pdf,
            datasheets_dir=datasheets_dir,
        )
        part = rec["part"]
        if part in loaded:
            raise ValueError(f"duplicate part in reference_sources: {part}")
        rec["sourceFile"] = str(path.relative_to(ROOT).as_posix()) if path.is_relative_to(ROOT) else str(path)
        loaded[part] = rec
    return loaded


def format_source_citation(rec: dict[str, Any], param: dict[str, Any]) -> str:
    doc = rec["document"]
    return (
        f"{rec['manufacturer']} {doc['documentId']} ({doc['revision']}), "
        f"p.{param['page']}, sha256={doc['sha256'][:16]} [{param['condition']}]"
    )
