"""One read-only entry point for the TEC v3 corpus adapters."""
import argparse
import json
from pathlib import Path

from evidence_matrix import dump_new

DOMAINS = ("inventory", "circuits", "control", "digital", "geometry", "documents")
EXTENDED_DOMAINS = DOMAINS + ("academic", "proteus_verified", "f3d_crosscheck")


def load_domain(domain, root, sevenzip):
    # Lazy to keep the simple inventory usable without the native reader.
    if domain == "inventory":
        from tec_inventory import inventory
        return inventory(root, sevenzip=sevenzip)
    if domain == "circuits":
        from circuit_interchange import corpus
        return corpus(root)
    if domain == "control":
        from control_projects import scan
        return scan(root, verify_gain=True)
    if domain == "digital":
        from digital_projects import analyze
        return analyze(root)
    if domain == "geometry":
        from geometry_projects import corpus
        return corpus(root)
    if domain == "documents":
        from document_projects import inspect_corpus
        return inspect_corpus(root, sevenzip=sevenzip)
    if domain == "academic":
        from academic_documents import scan
        return scan(root)
    if domain == "proteus_verified":
        from proteus_verified import audit
        return audit(root)
    if domain == "f3d_crosscheck":
        from f3d_crosscheck import audit
        return audit(root)
    raise ValueError("unknown domain")


def inspect(root, domains=DOMAINS, sevenzip=None):
    root = root.resolve(strict=True)
    if not root.is_dir() or not domains or any(d not in EXTENDED_DOMAINS for d in domains):
        raise ValueError("a physical directory and known domains are required")
    selected = [d for d in EXTENDED_DOMAINS if d in domains]
    results = {d: load_domain(d, root, sevenzip) for d in selected}
    return {"schema": "tec.interop.corpus.v1", "domains": results,
            "scope": "read-only source; results scoped by adapter; no vendor parity implied"}


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("root", type=Path)
    select = p.add_mutually_exclusive_group()
    select.add_argument("--domain", action="append", choices=EXTENDED_DOMAINS)
    select.add_argument("--all-domains", action="store_true")
    p.add_argument("--sevenzip", type=Path)
    p.add_argument("--output", type=Path, required=True)
    a = p.parse_args()
    try:
        root = a.root.resolve(strict=True)
        new = a.output.resolve()
        if new.is_relative_to(root) or new.exists():
            raise ValueError("choose a new output file outside the source tree")
        result = inspect(root, EXTENDED_DOMAINS if a.all_domains else (a.domain or DOMAINS), a.sevenzip)
        dump_new(new, result)
        # The per-format report, not CLI success, shows each measured outcome.
        print(json.dumps({"schema": result["schema"], "domains": list(result["domains"])}))
    except (OSError, ValueError, RuntimeError) as exc:
        p.error(str(exc))


if __name__ == "__main__":
    main()
