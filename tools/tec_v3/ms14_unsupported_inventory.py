"""Reproducible inventory of unsupported Multisim (.ms14) device instances (Pilar B1).

Scans the 39 corpus .ms14 files via `build/lab_cli.exe --ms14` (or validates
`evidencias/interop/ms14_unsupported.json` when `--verify-existing` is passed),
classifies every unsupported device into `implementable` vs `incomplete_origin_draft`,
and writes `evidencias/interop/ms14_unsupported.json`.
"""
from __future__ import annotations

import argparse
from collections import Counter
import json
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
DEFAULT_OUT = ROOT / "evidencias" / "interop" / "ms14_unsupported.json"
CORPUS_ROOT = ROOT / "Recursos Drive TEC" / "Tec San Carlos (copia parcial)"

ORIGIN_DRAFT_PREFIXES = (
    "Sin terminales conectados",
    "Sección digital incompleta",
    "Terminal abierto o cortocircuitado",
)


def classify_reason(reason: str) -> str:
    r = (reason or "").strip()
    if any(r.startswith(p) for p in ORIGIN_DRAFT_PREFIXES):
        return "incomplete_origin_draft"
    return "implementable"


def scan_corpus(cli: Path, corpus_root: Path) -> dict:
    files = sorted(corpus_root.rglob("*.ms14"))
    total_mapped = 0
    total_unsupported = 0
    by_reason: Counter[str] = Counter()
    by_part_reason: Counter[str] = Counter()
    by_classification: Counter[str] = Counter()
    instances: list[dict] = []

    for ms14 in files:
        proc = subprocess.run(
            [str(cli), "--ms14", str(ms14)],
            cwd=str(ROOT),
            capture_output=True,
            text=True,
            encoding="utf-8",
            errors="replace",
            timeout=30,
        )
        if proc.returncode != 0:
            raise RuntimeError(f"lab_cli --ms14 failed for {ms14}: {proc.stderr[:200]}")
        doc = json.loads(proc.stdout)
        total_mapped += int(doc.get("mappedCount", doc.get("mapped", 0)))
        unsup = doc.get("unsupportedDevices", doc.get("unsupported", []))
        if isinstance(unsup, list):
            for u in unsup:
                total_unsupported += 1
                reason = str(u.get("reason", ""))
                part = str(u.get("part", u.get("type", "")))
                fam = str(u.get("family", ""))
                cls = classify_reason(reason)
                by_reason[reason] += 1
                by_part_reason[f"{fam}::{part} | {reason}"] += 1
                by_classification[cls] += 1
                instances.append({
                    "file": ms14.relative_to(corpus_root).as_posix(),
                    "id": str(u.get("id", "")),
                    "ref": str(u.get("ref", "")),
                    "family": fam,
                    "part": part,
                    "reason": reason,
                    "classification": cls,
                })

    return {
        "schema": "lab.interop.ms14-unsupported-inventory/1",
        "filesScanned": len(files),
        "totalMapped": total_mapped,
        "totalUnsupported": total_unsupported,
        "byClassification": dict(by_classification.most_common()),
        "byReason": dict(by_reason.most_common()),
        "byPartAndReason": dict(by_part_reason.most_common()),
        "instances": instances,
    }


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description="Generate or verify Multisim .ms14 unsupported device inventory")
    ap.add_argument("--cli", type=Path, default=ROOT / "build" / "lab_cli.exe")
    ap.add_argument("--corpus", type=Path, default=CORPUS_ROOT)
    ap.add_argument("--out", type=Path, default=DEFAULT_OUT)
    ap.add_argument("--verify-existing", action="store_true")
    args = ap.parse_args(argv)

    if args.verify_existing:
        doc = json.loads(args.out.read_text(encoding="utf-8"))
        insts = doc.get("instances", [])
        cls_counts = Counter(classify_reason(i.get("reason", "")) for i in insts)
        print(
            f"MS14_INVENTORY_OK: files={doc.get('filesScanned')} mapped={doc.get('totalMapped')} "
            f"unsupported={doc.get('totalUnsupported')} classification={dict(cls_counts)}"
        )
        return 0 if doc.get("totalUnsupported") == len(insts) else 1

    report = scan_corpus(args.cli, args.corpus)
    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_text(json.dumps(report, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    print(
        f"MS14_INVENTORY_WRITTEN: {args.out} files={report['filesScanned']} "
        f"mapped={report['totalMapped']} unsupported={report['totalUnsupported']} "
        f"classification={report['byClassification']}"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
