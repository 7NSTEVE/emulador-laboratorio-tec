"""Reconcile --v3-audit-drive and detailed H0 without rehashing the corpus.

Use --root once for an independent size check, ZIP central-directory observations
and a bounded prefix of shebang .exe candidates. Use --observations on subsequent
runs for entirely offline replay. No member is extracted or executed.
"""
import argparse
from collections import Counter, defaultdict
import hashlib
import json
from pathlib import Path
import stat
import zipfile

from evidence_matrix import dump_new, read_json
from tec_inventory import identity, kind, preflight, Limits, NONE, REFERENCE

OFFICE = {".docx", ".xlsx", ".pptx"}
NATIVE = REFERENCE | {".zip"}
ROLES = {"makefile": "build_makefile", "build_recipe": "build_recipe",
         "elf_binary": "elf_binary", "source_candidate": "disassembly_listing"}
LEGACY_LEVELS = {"arduino_sketch": "arduino_avr", "verilog_hdl": "verilog_vcd",
                 "waveform_vcd": "verilog_vcd"}


def require(cond, message):
    if not cond:
        raise ValueError(message)


def manifest_rows(h0):
    """Recalculate the stored JSON row hash, not the payload hashes."""
    summary = h0["summary"]
    require(summary["schema"] == "tec.v3.inventory/1" and summary["depth"] == 1
            and summary["complete_index"] and not summary["errors"], "incomplete H0 index")
    seen, files, by_archive = set(), {}, defaultdict(list)
    digest = hashlib.sha256()
    for collection in ("files", "members"):
        for row in h0[collection]:
            require(row["id"] not in seen and type(row["size"]) is int and row["size"] >= 0,
                    "duplicate occurrence or invalid size")
            seen.add(row["id"])
            digest.update(json.dumps(row, sort_keys=True, separators=(",", ":")).encode() + b"\n")
            if collection == "files":
                files[row["id"]] = row
            else:
                require(row["parent"] in files and "member_count" in files[row["parent"]],
                        "member without indexed container")
                by_archive[row["parent"]].append(row)
    require(digest.hexdigest() == summary["manifest_sha256"], "changed H0 manifest")
    for ident, row in files.items():
        if "member_count" in row:
            members = by_archive[ident]
            require(row["member_count"] == len(members)
                    and len({r["ordinal"] for r in members}) == len(members), "H0 member count")
    require(len(files) == summary["files"] and len(h0["members"]) == summary["members"]
            and sum(r["size"] for r in files.values()) == summary["bytes"]
            and Counter(r["kind"] for r in files.values()) == summary["by_extension"]
            and summary["categories"] == len(summary["by_extension"]), "inconsistent H0 summary")
    return files, by_archive


def observe(root, h0):
    """Inspect metadata only, except 120 bytes for each misleading .exe header."""
    files, by_archive = manifest_rows(h0)
    root = Path(root).resolve(strict=True)
    work = [(root, identity("tec-v3", 0, "root"))]
    stats = Counter(files=0, bytes=0, directories=0, zip_directories=0,
                    vvp_executables=0, prefix_bytes=0)
    dotfiles = Counter()
    # Only these archive types have dotfile aliases in the measured corpus.
    # Check every relevant central record instead of assuming that all .rels
    # are hidden: _rels/.rels is hidden, but document.xml.rels is not.
    while work:
        directory, parent = work.pop()
        stats["directories"] += 1
        require(stats["directories"] + stats["files"] <= Limits.files, "filesystem budget")
        for ordinal, path in enumerate(sorted(directory.iterdir(), key=lambda x: (x.name.casefold(), x.name))):
            ident = identity(parent, ordinal, path.name)
            st = path.lstat()
            require(not stat.S_ISLNK(st.st_mode) and not getattr(st, "st_file_attributes", 0) & 0x400,
                    "unexpected symbolic link or reparse point")
            if stat.S_ISDIR(st.st_mode):
                work.append((path, ident))
                continue
            row = files.get(ident)
            require(row and stat.S_ISREG(st.st_mode) and st.st_size == row["size"]
                    and kind(path.name) == row["kind"], "physical file differs from H0 metadata")
            stats["files"] += 1
            stats["bytes"] += st.st_size
            if row["kind"] == ".exe" and row.get("signature") == "SHEBANG":
                with path.open("rb") as stream:
                    head = stream.read(120)
                stats["prefix_bytes"] += len(head)
                stats["vvp_executables"] += int(head.startswith(b"#!") and len(head) >= 16
                                                and (b"vvp" in head or b":ivl_version" in head))
            if row["kind"] not in {".slx", ".jar", ".zip"}:
                continue
            stats["zip_directories"] += 1
            with path.open("rb") as stream:
                preflight(stream, st.st_size, Limits())
                with zipfile.ZipFile(stream) as arc:
                    index = arc.infolist()
                    members = by_archive[ident]
                    require(sum(not m.is_dir() for m in index) == len(members), "ZIP count changed")
                    for member in members:
                        pos = member["ordinal"]
                        require(0 <= pos < len(index), "ZIP ordinal changed")
                        entry = index[pos]
                        name = entry.orig_filename
                        require(member["id"] == identity(ident, pos, name)
                                and member["kind"] == kind(name) and member["size"] == entry.file_size
                                and member["crc32"] == f"{entry.CRC:08x}", "ZIP directory changed")
                        leaf = name.replace("\\", "/").rsplit("/", 1)[-1]
                        if leaf.startswith(".") and "." not in leaf[1:] and member["kind"] != NONE:
                            dotfiles[member["kind"]] += 1
    require(stats["files"] == len(files), "missing physical files")
    return {"schema": "tec.corpus-observations/1", "manifest": h0["summary"]["manifest_sha256"],
            "metadata": dict(stats), "native_extensionless_dotfiles": dict(dotfiles)}


def _normalized(raw):
    require(set(raw).isdisjoint({NONE}), "ambiguous native extension key")
    require(all(type(x) is int and x >= 0 for x in raw.values()), "invalid extension counts")
    return Counter({NONE if name == "(sin_ext)" else name: count for name, count in raw.items()})


def reconcile(native, h0, observations, matrix=None):
    files, by_archive = manifest_rows(h0)
    info = h0["summary"]
    require(observations["schema"] == "tec.corpus-observations/1"
            and observations["manifest"] == info["manifest_sha256"], "cross-snapshot observations")
    stats = observations["metadata"]
    scopes = {}
    for name, extensions in (("reference", REFERENCE), ("zip", {".zip"}), ("office", OFFICE)):
        group = [key for key in by_archive if files[key]["kind"] in extensions]
        scopes[name] = {"containers": len(group), "members": sum(len(by_archive[k]) for k in group)}
    require(scopes["reference"]["members"] == info["reference_members"]
            and sum(x["members"] for x in scopes.values()) == info["members"]
            and sum(x["containers"] for x in scopes.values()) == len(by_archive),
            "unreconciled H0 container scope")
    require(stats["zip_directories"] == sum(r["kind"] in {".zip", ".jar", ".slx"} for r in files.values()),
            "insufficient ZIP metadata")
    embedded = Counter(m["kind"] for parent, rows in by_archive.items()
                       if files[parent]["kind"] in NATIVE for m in rows)
    dotfiles = observations["native_extensionless_dotfiles"]
    for ext, n in dotfiles.items():
        require(ext.startswith(".") and type(n) is int and 0 < n <= embedded[ext], "invalid dotfile count")
        embedded[ext] -= n
        embedded[NONE] += n
    n_containers = scopes["reference"]["containers"] + scopes["zip"]["containers"]
    native_bytes = native.get("totalBytes")
    formats = native["byDetectedFormat"]
    checks = {
        "native_access": native["ok"] and native["accessErrors"] == 0,
        "files": native["totalFiles"] == stats["files"] == info["files"],
        "size_metadata": stats["bytes"] == info["bytes"],
        "extensions": _normalized(native["byExtension"]) == Counter(info["by_extension"])
                      and native["extensionCategoryCount"] == info["categories"],
        "format_totals": sum(formats.values()) == info["files"]
                         and native["unclassifiedFiles"] == formats.get("generic_data", 0),
        "extensionless_roles": all(formats.get(fmt, 0) == info["extensionless_roles"].get(role, 0)
                                   for role, fmt in ROLES.items()),
        "vvp_header": stats["vvp_executables"] == formats.get("iverilog_vvp", 0),
        "native_containers": n_containers == native["containerArchivesInspected"],
        "native_members": sum(embedded.values()) == native["embeddedEntriesInspected"],
        "embedded_extensions": _normalized(native["embeddedByExtension"]) == embedded,
        "level_histogram_total_only": sum(native["byHighestLevel"].values()) == info["files"]}
    if native_bytes is not None:
        checks["native_bytes"] = native_bytes == info["bytes"]
    levels = {"native_l9_count": native["byHighestLevel"].get("L9", 0),
              "per_file_parity_inferred": False}
    if matrix is not None:
        catalog = {r["id"]: r for r in matrix["rows"]}
        alias_counts = Counter()
        for fmt, target in LEGACY_LEVELS.items():
            alias_counts[target] += formats.get(fmt, 0)
        levels.update(alias_cohort={k: {"files": n, "catalog_contiguous": catalog[k]["achievedLevel"],
                                        "catalog_parity": catalog[k]["levels"][8]}
                                    for k, n in alias_counts.items() if n},
                      alias_cohort_size_matches_l9=sum(alias_counts.values()) == levels["native_l9_count"])
    return {"schema": "tec.corpus-reconcile/1", "checks": checks, "counts_match": all(checks.values()),
            "files": info["files"], "bytes": {"native": native_bytes, "h0": info["bytes"],
                                              "metadata": stats["bytes"]},
            "scopes": scopes, "h0": {"containers": len(by_archive), "members": info["members"],
                                     "member_status": info["payload_status"]},
            "native": {"containers": native["containerArchivesInspected"],
                       "members": native["embeddedEntriesInspected"]},
            "dotfiles_reclassified": sum(dotfiles.values()), "level_caveat": levels,
            "scope": "aggregate counts, not identical bytes, import success or application parity",
            "observations": observations}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--native", type=Path, required=True)
    parser.add_argument("--inventory", type=Path, required=True)
    parser.add_argument("--matrix", type=Path)
    source = parser.add_mutually_exclusive_group(required=True)
    source.add_argument("--root", type=Path)
    source.add_argument("--observations", type=Path, help="previous reconciliation JSON for offline replay")
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    if args.output.exists() or (args.root and args.output.resolve().is_relative_to(args.root.resolve())):
        parser.error("choose a new output outside the corpus")
    reports, hashes = {}, {}
    for key in ("inventory", "native", "matrix", "observations"):
        item = getattr(args, key)
        if item:
            reports[key], hashes[key] = read_json(item)
    h0 = reports["inventory"]
    facts = observe(args.root, h0) if args.root else reports["observations"]["observations"]
    report = reconcile(reports["native"], h0, facts, reports.get("matrix"))
    report["source_sha256"] = hashes
    dump_new(args.output, report)
    print(json.dumps(report, sort_keys=True))
    return int(not report["counts_match"])


if __name__ == "__main__":
    raise SystemExit(main())
