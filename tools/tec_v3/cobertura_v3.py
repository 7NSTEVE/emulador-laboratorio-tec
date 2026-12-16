"""Read-only corpus coverage, without filenames in the report."""
import argparse
from collections import Counter
import hashlib
import json
import os
from pathlib import Path
import stat

from ms14_adapter import load_ms14


def selected(root, suffix):
    for parent, dirs, files in os.walk(root, followlinks=False):
        def physical_child(name):
            path = Path(parent) / name
            try:
                info = path.lstat()
                return not (path.is_symlink() or getattr(info, "st_file_attributes", 0)
                            & getattr(stat, "FILE_ATTRIBUTE_REPARSE_POINT", 0))
            except OSError:
                return False
        dirs[:] =(sorted(d for d in dirs if physical_child(d)))
        for name in sorted(files):
            path = Path(parent) / name
            if path.suffix.casefold() == suffix and physical_child(name):
                yield path


def multisim(root):
    totals, problems = Counter(), Counter()
    rows = []
    for path in selected(root, ".ms14"):
        entry = hashlib.sha256(path.relative_to(root).as_posix().encode("utf-8")).hexdigest()[:16]
        totals["files"] += 1
        try:
            graph = load_ms14(path)
        except (OSError, ValueError, RuntimeError) as error:
            totals["failed"] += 1
            rows.append({"id": entry, "mode": "failed", "error_type": type(error).__name__})
            continue
        if graph["readyForDC"]:
            mode = "dc_subset_ready"
        elif graph["records"]:
            mode = "topology_projection"
        else:
            mode = "container_only"
        totals[mode] += 1
        vals = {"id": entry, "mode": mode, "components_source": len(graph["records"]),
                "projected_rv": len(graph["components"]), "nets": len(graph["nets"]),
                "sha256": graph["sha256"], "diagnostics": graph["diagnostics"]}
        for k in ("components_source", "projected_rv", "nets"):
            totals[k] += vals[k]
        problems.update(graph["diagnostics"])
        rows.append(vals)
    return {"format": ".ms14", "mode": "read-only coverage, no native writer or parity",
            "totals": totals, "diagnostics": problems, "files": rows}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path)
    parser.add_argument("--output", type=Path)
    args = parser.parse_args()
    root = args.root.resolve(strict=True)
    if not root.is_dir():
        parser.error("root must be a local directory")
    data = multisim(root)
    if args.output:
        with args.output.open("x", encoding="utf-8", newline="\n") as stream:
            json.dump(data, stream, ensure_ascii=False, indent=2, sort_keys=True)
            stream.write("\n")
    print(json.dumps({k:v for k,v in data.items() if k != "files"}, ensure_ascii=True))
    return 1 if not data["totals"]["files"] or data["totals"]["failed"] else 0


if __name__ == "__main__":
    raise SystemExit(main())
