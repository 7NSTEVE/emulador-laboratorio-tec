"""Verify the active checkout, its CMake build and a local TEC release matrix.

API: verify(root=ROOT, round_number=None). Reads artifacts, never rebuilds,
runs a lab binary, scans the corpus or promotes a declared compatibility level.
"""
import argparse
from collections import Counter
import hashlib
import json
import os
from pathlib import Path
import re
import stat
import subprocess

from evidence_matrix import LEVELS, assemble, dump_new, read_json

ROOT = Path(__file__).resolve().parents[2]
EVIDENCE = "build/test-results/interoperabilidad"
RELEASE = {"lab_cli.exe", "lab_gui.exe", "lab_3d.exe"}
CORE = {"CMakeLists.txt", "src/main.cpp", "src/lab_cli.cpp", "src/lab_3d/main.cpp",
        "src/project/interoperability_matrix.cpp", "src/importers/universal_format_importers.cpp",
        "tools/tec_v3/evidence_matrix.py"}
NUMBER = re.compile(r"matriz-evidencia-v3-ronda([1-9][0-9]{0,5})\.json")
SHA = re.compile(r"[0-9a-f]{64}")
# Links inside measured evidence, kept separate from the matrix's JSON hashes.
LINKS = {
    "captura-rc-contraste.json": {"source_sha256": "captura-rc-nativa.csv",
                                  "tsv_sha256": "captura-rc-reimportada.tsv"},
    "geometria-ggb-edicion.json": {"source_sha256": "geometria-ggb-inicial.ggb",
                                    "output_sha256": "geometria-ggb-editado.ggb"},
    "geometria-stl-edicion.json": {"source_sha256": "geometria-stl-cubo-10mm.stl",
                                    "output_sha256": "geometria-stl-prisma-20x10x30mm.stl"},
    "geometria-obj-a-stl.json": {"source_sha256": "geometria-obj-inicial-cm.obj",
                                  "output_sha256": "geometria-obj-binario-mm.stl"},
    "geometria-stl-a-obj.json": {"source_sha256": "geometria-obj-binario-mm.stl",
                                  "output_sha256": "geometria-obj-regreso-cm.obj"},
    "kicad-contraste.json": {"before_sha256": "kicad-pines-antes.json",
                              "after_sha256": "kicad-pines-final.json"},
    "touchstone-s11-evidencia.json": {"export_sha256": "touchstone-s11-referencia75.s1p"},
}
# Historical producer identities are not a release manifest. A later rebuild
# may change the producer without invalidating the captured input/output pair.
PRODUCERS = {
    "ms14-diagnostico.json": ("reader_sha256", "build/tec_ms14_native.exe"),
    "ms14-spice.json": ("exporter_sha256", "tools/tec_v3/ms14_spice.py"),
    "kicad-pines-final.json": ("probe_sha256", "build/kicad_probe.exe"),
    "proteus-cli-diff-post.json": ("cli_sha256", "build/lab_cli.exe"),
    "proteus-cli-sintetico-post.json": ("cli_sha256", "build/lab_cli.exe"),
}


def local(base, relative):
    """Never open a dependency through a symlink, junction, absolute path or ADS."""
    if not isinstance(relative, str) or any(c in relative for c in "\\:\0"):
        raise ValueError("unsafe_relative_path")
    dest = base
    for name in relative.split("/"):
        if name in ("", ".", "..") or name.rstrip(" .") != name:
            raise ValueError("unsafe_relative_path")
        dest = dest / name
        st = dest.lstat()
        if stat.S_ISLNK(st.st_mode) or getattr(st, "st_file_attributes", 0) & 0x400:
            raise ValueError("link_or_reparse")
    if not dest.resolve(strict=True).is_relative_to(base):
        raise ValueError("outside_checkout")
    return dest


def file_hash(path):
    before = path.stat()
    if not stat.S_ISREG(before.st_mode) or before.st_size > 256 * 1024**2:
        raise ValueError("artifact_type_or_size")
    with path.open("rb") as stream:
        value = hashlib.file_digest(stream, "sha256").hexdigest()
    after = path.stat()
    if (before.st_ino, before.st_size, before.st_mtime_ns) != (after.st_ino, after.st_size, after.st_mtime_ns):
        raise ValueError("artifact_changed")
    return value


def git_state(root):
    env = {k: v for k, v in os.environ.items() if not k.upper().startswith("GIT_")}
    def git(*args):
        return subprocess.check_output(["git", "--no-optional-locks", "-C", str(root), *args],
                                       env=env, timeout=10, stderr=subprocess.DEVNULL).decode("utf8").strip()
    worktrees = [v[9:] for v in git("worktree", "list", "--porcelain", "-z").split("\0")
                 if v.startswith("worktree ")]
    return {"worktrees": len(worktrees), "head": git("rev-parse", "--verify", "HEAD"),
            "branch": git("symbolic-ref", "--short", "HEAD"),
            "single_checkout": len(worktrees) == 1 and Path(worktrees[0]) == root
            and Path(git("rev-parse", "--show-toplevel")) == root
            and git("rev-parse", "--git-common-dir") == ".git"}


def cmake_paths(root):
    cache = local(root, "build/CMakeCache.txt")
    fields = {}
    for line in cache.read_text(encoding="utf-8-sig").splitlines():
        name, _, value = line.partition("=")
        key = name.partition(":")[0]
        if key in {"CMAKE_HOME_DIRECTORY", "CMAKE_CACHEFILE_DIR"}:
            if key in fields:
                raise ValueError("duplicate_cmake_directory")
            fields[key] = Path(value)
    return {"cmake_source": fields.get("CMAKE_HOME_DIRECTORY") == root,
            "cmake_build": fields.get("CMAKE_CACHEFILE_DIR") == root / "build"}


def through(row):
    """A passed later test cannot jump over partial/failed/untested gates."""
    verified = 0
    for level, key in enumerate(LEVELS, 1):
        gate = row["gates"][key]
        if gate["level"] != level:
            raise ValueError("incorrect_gate_order")
        if gate["state"] == "passed":
            verified = level
        elif gate["state"] != "not_applicable":
            break
    return verified


def _audit(root, report):
    section = report["checks"]
    ev = local(root, EVIDENCE)
    versions = [int(m[1]) for f in ev.iterdir() if (m := NUMBER.fullmatch(f.name))]
    if report["round"] is None:
        report["round"] = max(versions, default=0)
    number = report["round"]
    if type(number) is not int or number not in versions:
        raise ValueError("missing_matrix")
    report["latest_round"] = max(versions)
    manifest, tree_hash = read_json(local(ev, f"ronda{number}-arbol-compartido.json"))
    claims, claims_hash = read_json(local(ev, f"compuertas-ronda{number}.json"))
    matrix, matrix_hash = read_json(local(ev, f"matriz-evidencia-v3-ronda{number}.json"))
    report["input_sha256"] = {"manifest": tree_hash, "claims": claims_hash, "matrix": matrix_hash}
    actual = git_state(root)
    report["git"] = actual
    section.update(cmake_paths(root))
    section["checkout"] = actual["single_checkout"] and Path(manifest["checkout"]) == root
    section["git_identity"] = all(manifest[key] == actual[key] for key in ("worktrees", "branch", "head"))
    section["declared_cmake_match"] = manifest["cmake_source_matches"] is True
    expected = manifest["release_sha256"]
    section["release_targets"] = RELEASE.issubset(expected)
    report["release_sha256"] = {}
    report["module_sha256"] = {}
    report["artifact_sha256"] = {}
    report["producer_changes"] = []

    def check_file(base, relative, digest, category):
        try:
            if not isinstance(digest, str) or not SHA.fullmatch(digest):
                raise ValueError("missing_hash")
            path = local(base, relative)
            actual_hash = file_hash(path)
            if actual_hash != digest:
                report["errors"].append({"code": category + "_hash_mismatch", "file": relative})
                return False
            if category == "release":
                report["release_sha256"][relative] = actual_hash
            elif category == "module":
                report["module_sha256"][relative] = actual_hash
            elif category == "linked":
                report["artifact_sha256"][relative] = actual_hash
            return True
        except (OSError, ValueError) as exc:
            error = "missing" if isinstance(exc, FileNotFoundError) else "unsafe_or_invalid"
            item = {"code": category + "_" + error}
            if isinstance(relative, str) and re.fullmatch(r"[\w.-]{1,160}", relative):
                item["file"] = relative
            report["errors"].append(item)
            return False

    section["release_hashes"] = all([check_file(root / "build", k, v, "release")
                                     for k, v in sorted(expected.items())])
    # Pin the currently observed sources. A release can opt in to retrospective
    # verification with module_sha256; never infer it solely from the Git HEAD.
    declared = manifest.get("module_sha256", {})
    report["manifest_module_count"] = len(declared)
    for name in sorted(CORE - declared.keys()):
        report["module_sha256"][name] = file_hash(local(root, name))
    section["core_modules_present"] = True
    if declared:
        for name in declared:
            if not name.startswith(("src/", "tools/tec_v3/", "tests/tec_v3/")) and name != "CMakeLists.txt":
                raise ValueError("module_outside_source")
        section["module_hashes"] = all([check_file(root, k, v, "module") for k, v in sorted(declared.items())])
        section["core_modules_present"] = CORE.issubset(report["module_sha256"])
    sources = matrix["sources_sha256"]
    if not sources or not claims or len(sources) > 1024 or len(claims) > 1024:
        raise ValueError("invalid_release_size")
    section["evidence_hashes"] = all([check_file(ev, k, v, "evidence") for k, v in sorted(sources.items())])
    report.update(claim_count=len(claims), evidence_count=len(sources))
    refs = {ref for c in claims for g in c["gates"].values() for ref in g.get("evidence", [])}
    section["reference_set"] = refs == set(sources)
    if not section["evidence_hashes"] or not section["reference_set"]:
        return
    # All references were confined and pinned before allowing the matrix builder
    # to reopen them. Its parser checks JSON duplicates, sizes and oracle evidence.
    rebuilt = assemble(claims, ev)
    section["reassembled"] = all(matrix.get(k) == value for k, value in rebuilt.items())
    if "input_claims_sha256" in matrix:
        section["declared_claim_hash"] = matrix["input_claims_sha256"] == claims_hash
    section["contiguous_gates"] = all(r["verified_through"] == through(r) for r in matrix["claims"])
    report["contiguous_counts"] = dict(sorted(Counter(str(through(c)) for c in rebuilt["claims"]).items()))
    section["linked_artifacts"] = True
    relevant = set(LINKS) | set(PRODUCERS) | {"corpus-conciliacion.json"}
    for name in sorted(sources.keys() & relevant):
        data, digest = read_json(local(ev, name))
        if digest != sources[name]:
            raise ValueError("evidence_changed")
        links = {path: data[key] for key, path in LINKS.get(name, {}).items()}
        if name == "ms14-spice.json":
            for c in data["positive_cases"].values():
                links[c["netlist"]] = c["analysis"]["netlist_sha256"]
        elif name == "kicad-contraste.json":
            links["kicad-divisor.kicad_sch"] = data["controls"]["original"]["sha256"]
            links["kicad-hueco-500nm.kicad_sch"] = data["controls"]["micro_gap"]["sha256"]
        elif name == "corpus-conciliacion.json":
            previous = data["source_sha256"]
            links.update({"inventario-314.json": previous["inventory"],
                          "matriz-nativa-ronda3.json": previous["matrix"],
                          "corpus-auditoria-nativa.json": previous["native"]})
        for path, value in links.items():
            if not check_file(ev, path, value, "linked"):
                section["linked_artifacts"] = False
        if name in PRODUCERS:
            field, relative = PRODUCERS[name]
            if file_hash(local(root, relative)) != data[field]:
                report["producer_changes"].append({"evidence": name, "target": relative})


def verify(root=ROOT, *, round_number=None):
    """Return a JSON-serializable report. No subprocess except read-only Git."""
    report = {"schema": "tec.release-evidence/1", "round": round_number,
              "checks": {}, "errors": [], "ok": False,
              "scope": "artifacts and declared levels only; no rebuild, rerun or vendor parity"}
    try:
        base = Path(root).resolve(strict=True)
        if base != ROOT:
            raise ValueError("foreign_checkout")
        _audit(base, report)
        report["ok"] = not report["errors"] and all(report["checks"].values())
    except FileNotFoundError as exc:
        item = {"code": "required_file_missing"}
        if exc.filename and re.fullmatch(r"[\w.-]{1,160}", Path(exc.filename).name):
            item["file"] = Path(exc.filename).name
        report["errors"].append(item)
    except (OSError, ValueError, TypeError, AttributeError, KeyError, RecursionError, subprocess.SubprocessError) as exc:
        code = str(exc) if isinstance(exc, ValueError) and re.fullmatch(r"[a-z_]{1,64}", str(exc)) else type(exc).__name__
        report["errors"].append({"code": code})
    return report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--round", type=int, dest="number")
    parser.add_argument("--output", type=Path)
    args = parser.parse_args()
    result = verify(round_number=args.number)
    if args.output:
        if args.output.resolve().parent != local(ROOT, EVIDENCE) or args.output.exists():
            parser.error("choose a new file in the evidence directory")
        dump_new(args.output, result)
    print(json.dumps(result, sort_keys=True))
    return int(not result["ok"])


if __name__ == "__main__":
    raise SystemExit(main())
