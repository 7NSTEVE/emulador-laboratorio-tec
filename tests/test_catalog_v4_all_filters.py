"""Compare the real V4 CLI against every official course/lab pair and every complement.

The catalog JSON supplies the graph and entries, not the query implementation.
No GUI or optional toolchain is needed.
"""
from __future__ import annotations

import argparse
import hashlib
import itertools
import json
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
CREATE_NO_WINDOW = getattr(subprocess, "CREATE_NO_WINDOW", 0)


def file_sha(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def compare(cli: Path, directory: Path) -> dict:
    catalog = directory / "master_catalog_v4.json"
    trace = directory / "plan809_traceability_v4.json"
    before = {p.name: file_sha(p) for p in (cli, catalog, trace)}
    entries = json.loads(catalog.read_bytes())["entries"]
    plan = json.loads(trace.read_bytes())
    courses = {row["code"]: set(row["labs"]) for row in plan["courses"]}
    labs = {row["id"]: set(row["courses"]) for row in plan["laboratories"]}
    edges = {(course, lab) for course, labids in courses.items() for lab in labids}
    assert edges == {(course, lab) for lab, codes in labs.items() for course in codes}
    statuses = sorted({entry["implementationStatus"] for entry in entries})
    checked = {"associated": 0, "unassociated": 0, "individual": 0, "status": 0, "unknown": 0, "course_projection": 0, "lab_projection": 0}
    failures: list[dict] = []

    with tempfile.TemporaryDirectory(prefix="tec-catalog-query-") as run_dir:
        def check(group: str, course: str | None = None, lab: str | None = None, status: str | None = None) -> set[str]:
            cmd = [str(cli)]
            for flag, value in (("--v4-catalog-course", course), ("--v4-catalog-lab", lab), ("--v4-catalog-status", status)):
                if value is not None:
                    cmd.extend((flag, value))
            expected = {
                entry["id"]
                for entry in entries
                if (course is None or course in entry["plan809Courses"])
                and (lab is None or lab in entry["labIds"])
                and (status is None or status == entry["implementationStatus"])
                and (course is None or lab is None or (course, lab) in edges)
            }
            result = subprocess.run(cmd, cwd=run_dir, capture_output=True, timeout=12, creationflags=CREATE_NO_WINDOW)
            actual: set[str] = set()
            try:
                response = json.loads(result.stdout.decode("utf-8-sig"))
                actual_rows = response["entries"]
                actual = {row["id"] for row in actual_rows}
                ok = (
                    result.returncode == 0
                    and response.get("schema") == "tec.catalog-search/4.0"
                    and response.get("ok") is True
                    and response.get("matchCount") == len(actual_rows) == len(actual)
                    and expected == actual
                )
                detail = {"missing": sorted(expected - actual), "extra": sorted(actual - expected), "count": response.get("matchCount")}
            except (ValueError, KeyError, TypeError) as exc:
                ok = False
                detail = {"response_error": str(exc), "stderr": result.stderr.decode("utf-8", errors="replace")[:400]}
            if not ok:
                failures.append({"course": course, "lab": lab, "status": status, **detail})
            checked[group] += 1
            return actual

        projected = {course: set() for course in courses}
        projected_labs = {lab: set() for lab in labs}
        for course, lab in itertools.product(sorted(courses), sorted(labs)):
            associated = (course, lab) in edges
            actual = check("associated" if associated else "unassociated", course, lab)
            if associated:
                projected[course].update(actual)
                projected_labs[lab].update(actual)
        for course in sorted(courses):
            actual = check("individual", course=course)
            checked["course_projection"] += 1
            if actual != projected[course]:
                failures.append({"course": course, "without_course_lab": sorted(actual - projected[course]),
                                 "pair_only": sorted(projected[course] - actual)})
        for lab in sorted(labs):
            actual = check("individual", lab=lab)
            checked["lab_projection"] += 1
            if actual != projected_labs[lab]:
                failures.append({"lab": lab, "without_lab_course": sorted(actual - projected_labs[lab]),
                                 "pair_only": sorted(projected_labs[lab] - actual)})
        for (course, lab), status in itertools.product(sorted(edges), statuses):
            check("status", course, lab, status)
        check("unknown", course="ZZ9999")
        check("unknown", lab="lab_unknown_v4")
        check("unknown", course="ZZ9999", lab=next(iter(labs)))

    after = {p.name: file_sha(p) for p in (cli, catalog, trace)}
    if before != after:
        failures.append({"revision_changed": {"before": before, "after": after}})
    return {"executed": sum(checked.values()), "groups": checked, "sha256": before, "stable_inputs": before == after, "failures": failures}


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("cli", type=Path)
    parser.add_argument("--report", type=Path)
    args = parser.parse_args()
    result = compare(args.cli.resolve(), ROOT / "data" / "catalog")
    output = json.dumps(result, ensure_ascii=False, indent=2) + "\n"
    if args.report:
        args.report.parent.mkdir(parents=True, exist_ok=True)
        args.report.write_text(output, encoding="utf-8")
    summary = {**result, "failures": result["failures"][:12]}
    print(json.dumps(summary, ensure_ascii=True, indent=2))
    return int(bool(result["failures"]))


if __name__ == "__main__":
    raise SystemExit(main())
