"""TEC v3 H0. Read-only, deterministic, pseudonymous corpus inventory (Python 3.11+).
The optional 7-Zip binary must be explicitly trusted and outside the corpus.
Only the first container layer is inspected. No extraction, macros or scripts.
"""
import argparse
from collections import Counter
from dataclasses import dataclass
import hashlib
import json
import os
from pathlib import Path, PurePosixPath
import re
import stat
import struct
import subprocess
import sys
import threading
from urllib.parse import unquote
from xml.parsers import expat
import zipfile
import zlib

ZIP_KINDS = {".zip", ".jar", ".f3d", ".slx", ".pdsprj", ".ggb", ".docx", ".pptx", ".xlsx"}
REFERENCE = {".jar", ".f3d", ".slx", ".pdsprj", ".ggb", ".7z"}
KNOWN = set((".pdf .jpg .bmp .mp4 .png .docx .pptx .txt .md .jpeg .mp3 .xlsx .gif .jfif "
             ".ms14 .m .slx .ggb .pdsprj .f3d .stl .c .asm .cpp .v .ino .pde .vcd .h .jar "
             ".sh .zip .ds_store .7z .exe .json .properties .asv .o .dsn .xml .dat .cdb .rels "
             ".dsgcfg .smbh .smb .protein .dsgcfgrule .js .class .html .mf .git .py .pyc .save "
             ".goodnotesmeta .bin .emf .wmf .svg .vml .wav .tiff .odttf .fntdata .tif .ttf .wdp").split())

# Extension declarations and payload observations are independent. These labels
# never expose arbitrary basenames, URLs or paths from the corpus.
KNOWN.update((".kicad_pro .kicad_sch .kicad_pcb .kicad_sym .kicad_mod .asc .asy .raw .net .plt "
              ".cir .sp .spi .lib .sub .mod .ms10 .ms11 .ms12 .ms13 .lyt .idx .mat .mlx .mdl "
              ".sldd .oct .opj .olb .prjpcb .schdoc .pcbdoc .schlib .pcblib .sch .brd .lbr "
              ".grc .sv .svh .vhd .vhdl .xdc .sdc .qsf .qpf .bit .hex .elf .eep .s .ld .ini "
              ".ipynb .toml .step .stp .iges .igs .f3z .fcstd .obj .glb .gltf .fbx .3mf .ply "
              ".gbr .ger .drl .gcode .csv .tsv .wfm .tdms .h5 .s1p .s2p .s3p .s4p .snp "
              ".msh .mph .aedt .vtk .vtu ._customchars ._helloworld ._serialdisplay "
              "._examples ._liquidcrystal_i2c-master").split())
ROLES = {"makefile": "makefile", "compile_command": "build_recipe",
         "code_complete": "source_candidate", "platformio.ini": "platformio_config"}
_EXPECTED = {".exe": {"MZ"}, ".class": {"JAVA_CLASS"}, ".pdf": {"PDF"},
             ".png": {"PNG"}, ".elf": {"ELF64", "ELF32", "ELF"}, ".7z": {"7Z"},
             ".jpg": {"JPEG"}, ".jpeg": {"JPEG"}, ".jfif": {"JPEG"}, ".gif": {"GIF"},
             ".bmp": {"BMP"}, ".ms14": {"MSM_COMPRESSED"}}
_EXPECTED.update({e: {"ZIP"} for e in ZIP_KINDS})
NONE = "no_extension"
BLOCK = 1024 * 1024


@dataclass(frozen=True)
class Limits:
    files: int = 100000
    levels: int = 64
    members: int = 8192
    directory_bytes: int = 4 * BLOCK
    member_bytes: int = 64 * BLOCK
    expanded_bytes: int = 512 * BLOCK
    ratio: int = 1000
    total_members: int = 50000
    total_expanded: int = 2 * 1024 * BLOCK
    seven_bytes: int = 16 * BLOCK
    seven_output: int = 2 * BLOCK
    timeout: int = 10
    metadata_bytes: int = 256 * 1024
    total_relations: int = 50000


class Skip(Exception):
    """A public, fixed diagnostic code only."""


def kind(name):
    # No arbitrary filename fragments are ever included in the report.
    leaf = name.replace("\\", "/").rsplit("/", 1)[-1].casefold()
    ext = (leaf if leaf in KNOWN else PurePosixPath(leaf).suffix)
    return ext if ext in KNOWN else ("other" if ext else NONE)


def identity(parent, ordinal, name):
    h = hashlib.sha256()
    for field in (parent, str(ordinal), name):
        b = field.encode("utf-8", "surrogatepass")
        h.update(len(b).to_bytes(8, "big"))
        h.update(b)
    return h.hexdigest()


def stream_hash(f, size):
    h = hashlib.sha256()
    remaining = size
    prefix = b""
    while remaining:
        b = f.read(min(remaining, BLOCK))
        if not b:
            raise Skip("short_read")
        if not prefix:
            prefix = b[:64]
        h.update(b)
        remaining -= len(b)
    if f.read(1):
        raise Skip("size_mismatch")
    return h.hexdigest(), prefix


def signature(b):
    for magic, label in ((b"MSMCompressedElectronicsWorkbenchXML", "MSM_COMPRESSED"),
                         (b"\x7fELF\x01", "ELF32"), (b"\xca\xfe\xba\xbe", "JAVA_CLASS"),
                         (b"#!", "SHEBANG"), (b"GIF87a", "GIF"), (b"GIF89a", "GIF"),
                         (b"ID3", "ID3"), (b"glTF", "GLB"), (b"PK\x03\x04", "ZIP"), (b"PK\x05\x06", "ZIP"),
                         (b"7z\xbc\xaf\x27\x1c", "7Z"), (b"%PDF-", "PDF"),
                         (b"\x7fELF\x02", "ELF64"), (b"\x7fELF", "ELF"),
                         (b"MZ", "MZ"), (b"\x89PNG\r\n\x1a\n", "PNG"),
                         (b"\xff\xd8\xff", "JPEG"), (b"BM", "BMP")):
        if b.startswith(magic):
            return label
    if b[4:8] == b"ftyp":
        return "ISO_BMFF"
    return "undetermined"



def annotate(row, name, head):
    observed = signature(head)
    row["signature"] = observed
    expected = _EXPECTED.get(row["kind"])
    if expected:
        row["signature_matches"] = observed in expected
    role = ROLES.get(name.replace("\\", "/").rsplit("/", 1)[-1].casefold())
    if role:
        row["role"] = role
    elif row["kind"] == NONE and observed.startswith("ELF"):
        row["role"] = "elf_binary"
    if observed == "JAVA_CLASS" and len(head) >= 8:
        row["class_major"] = int.from_bytes(head[6:8], "big")
    elif observed == "PDF" and re.match(rb"%PDF-\d\.\d", head):
        row["pdf_version"] = head[5:8].decode("ascii")
    elif observed == "7Z" and len(head) >= 8:
        row["archive_version"] = f"{head[6]}.{head[7]}"


def zstd_member(fp, info, central):
    """Single Zstd frame, bounded decoder window and output; never write an entry."""
    from compression import zstd
    fp.seek(info.header_offset)
    raw = fp.read(30)
    if len(raw) != 30 or raw[:4] != b"PK\x03\x04":
        raise Skip("invalid_local_header")
    flags, method = struct.unpack_from("<HH", raw, 6)
    n_name, n_extra = struct.unpack_from("<HH", raw, 26)
    name = fp.read(n_name).decode("utf-8" if flags & 0x800 else "cp437")
    if method != 93 or flags != info.flag_bits or name != info.orig_filename or flags & 0x61:
        raise Skip("invalid_local_header")
    offset = fp.seek(n_extra, 1)
    if offset + info.compress_size > central:
        raise Skip("invalid_data_bounds")
    decoder = zstd.ZstdDecompressor(options={zstd.DecompressionParameter.window_log_max: 26})
    h = hashlib.sha256()
    prefix = b""
    crc = size = 0
    remaining = info.compress_size
    try:
        while not decoder.eof:
            chunk = b""
            if decoder.needs_input:
                chunk = fp.read(min(remaining, 65536))
                if not chunk:
                    raise Skip("truncated_payload")
                remaining -= len(chunk)
            data = decoder.decompress(chunk, min(BLOCK, info.file_size + 1 - size))
            size += len(data)
            if size > info.file_size:
                raise Skip("size_mismatch")
            if len(prefix) < 64:
                prefix += data[:64-len(prefix)]
            h.update(data)
            crc = zlib.crc32(data, crc)
    except zstd.ZstdError as exc:
        raise Skip("invalid_zstd") from exc
    if size != info.file_size or crc != info.CRC or remaining or decoder.unused_data:
        raise Skip("bad_frame")
    return h.hexdigest(), prefix


def relation_edges(node, name, data, index, row, budget):
    """Resolve SLX package-local part references, not simulation semantics."""
    owner = name.removesuffix(".rels")
    if owner == "_rels/":
        source = node["id"]
        folder = []
    else:
        parts = owner.split("/")
        if len(parts) < 2 or parts[-2] != "_rels":
            raise Skip("invalid_relationship_location")
        folder = parts[:-2]
        owner_ids = index.get("/".join(folder + [parts[-1]]), ())
        source = owner_ids[0] if len(owner_ids) == 1 else None
    edges = []
    pkg = "http://schemas.openxmlformats.org/package/2006/relationships"
    def start(tag, attrs):
        if tag != pkg + "}Relationship":
            return
        if not budget["relations"]:
            raise Skip("relationship_limit")
        budget["relations"] -= 1
        target = attrs.get("Target", "")
        edge = {"source": source, "relationship": row["id"], "ordinal": len(edges),
                "ref_id": identity(row["id"], 0, attrs.get("Id", "")),
                "type_id": identity("type", 0, attrs.get("Type", "")),
                "target_id": identity(node["id"], 0, target)}
        if attrs.get("TargetMode") == "External":
            edge["status"] = "external"
        elif source is None:
            edge["status"] = "orphan_source"
        elif attrs.get("TargetMode", "Internal") != "Internal" or not target:
            edge["status"] = "invalid"
        else:
            target = unquote(target.split("#", 1)[0], errors="strict")
            path = [] if target.startswith("/") else folder.copy()
            if any(token in target for token in (":", "\\", "\0", "?")) or target.startswith("//"):
                edge["status"] = "unsafe"
            else:
                for component in target.split("/"):
                    if component == "..":
                        if not path:
                            edge["status"] = "unsafe"
                            break
                        path.pop()
                    elif component not in {"", "."}:
                        path.append(component)
                else:
                    ids = index.get("/".join(path), ())
                    edge["status"] = "missing" if not ids else "ambiguous" if len(ids) > 1 else "resolved"
                    if len(ids) == 1:
                        edge["target"] = ids[0]
        edges.append(edge)
    def block(*_):
        raise Skip("forbidden_xml_declaration")
    parser = expat.ParserCreate(namespace_separator="}")
    parser.StartDoctypeDeclHandler = parser.ExternalEntityRefHandler = block
    parser.StartElementHandler = start
    try:
        parser.Parse(data, True)
    except (expat.ExpatError, UnicodeError, ValueError, LookupError) as exc:
        raise Skip("invalid_rel_xml") from exc
    return edges


def jar_manifest(data, index, node):
    text = data.decode("utf-8").replace("\r\n", "\n").replace("\r", "\n")
    main = text.split("\n\n", 1)[0].replace("\n ", "")
    attrs = {}
    for line in main.split("\n"):
        key, sep, value = line.partition(": ")
        if sep:
            key = key.casefold()
            if key in attrs:
                raise Skip("ambiguous_manifest")
            attrs[key] = value
    meta = {"dependency_count": len(attrs.get("class-path", "").split())}
    if re.fullmatch(r"\d{1,3}\.\d{1,3}", attrs.get("manifest-version", "")):
        meta["manifest_version"] = attrs["manifest-version"]
    if "main-class" in attrs:
        ids = index.get(attrs["main-class"].replace(".", "/") + ".class", ())
        meta["main_class_status"] = "missing" if not ids else "ambiguous" if len(ids) > 1 else "resolved"
        if len(ids) == 1:
            meta["main_class_id"] = ids[0]
    # Manifest Class-Path is relative to the *external* JAR location. Never
    # follow it or mistake a class-path directory for a bundled resource.
    refs = attrs.get("class-path", "").split()
    if len(refs) > 1024:
        raise Skip("dependency_limit")
    meta["classpath_refs"] = [{"status": "external_unchecked", "id": identity(node["id"], i, ref)}
                              for i, ref in enumerate(refs)]
    return meta


def preflight(fp, size, limits):
    # Validate EOCD and bound directory allocation BEFORE ZipFile indexes it.
    base = max(0, size - 65557)
    fp.seek(base)
    tail = fp.read(65557)
    pos = tail.rfind(b"PK\x05\x06")
    if pos < 0 or pos + 22 > len(tail):
        raise Skip("bad_directory")
    disk, first, count, total, length, off, comment = struct.unpack_from("<4H2IH", tail, pos + 4)
    if disk or first or count != total or total == 65535 or length == 0xffffffff:
        raise Skip("multipart_or_zip64")
    if total > limits.members or length > limits.directory_bytes:
        raise Skip("directory_limit")
    if pos + comment + 22 != len(tail) or off + length != base + pos:
        raise Skip("bad_directory_bounds")
    # A forged count must not allow unbounded entry allocation.
    fp.seek(off)
    data = fp.read(length)
    cursor = 0
    for _ in range(total):
        if data[cursor:cursor+4] != b"PK\x01\x02" or cursor+46 > length:
            raise Skip("bad_entry")
        cursor += 46 + sum(struct.unpack_from("<3H", data, cursor+28))
    if cursor != length:
        raise Skip("directory_count_mismatch")
    return total


def member(parent, ordinal, name, size):
    path = name.replace("\\", "/")
    unsafe = (path.startswith("/") or ".." in path.split("/") or ":" in path or "\0" in path)
    return dict(id=identity(parent, ordinal, name), parent=parent, ordinal=ordinal,
                kind=kind(name), size=size, unsafe_path=unsafe, sha256=None)


def zip_members(fp, node, limits, budget):
    count = preflight(fp, node["size"], limits)
    if count > budget["members"]:
        raise Skip("total_member_limit")
    budget["members"] -= count
    with zipfile.ZipFile(fp) as archive:
        items = archive.infolist()
        if len(items) != count:
            raise Skip("mismatched_index")
        expanded = 0
        rows = []
        index = {}
        for i, item in enumerate(items):
            if not item.is_dir():
                index.setdefault(item.orig_filename, []).append(identity(node["id"], i, item.orig_filename))
        node["duplicate_member_names"] = sum(len(ids)-1 for ids in index.values())
        markers = {".slx": {"simulink/blockdiagram.xml", "_rels/.rels"},
                   ".ggb": {"geogebra.xml"}, ".pdsprj": {"ROOT.DSN", "PROJECT.XML"},
                   ".jar": {"META-INF/MANIFEST.MF"}, ".f3d": {"Manifest.dat", "Properties.dat"},
                   ".docx": {"[Content_Types].xml", "word/document.xml"},
                   ".xlsx": {"[Content_Types].xml", "xl/workbook.xml"},
                   ".pptx": {"[Content_Types].xml", "ppt/presentation.xml"}}
        if node["kind"] in markers:
            node["family_markers_unique"] = all(len(index.get(key, ())) == 1 for key in markers[node["kind"]])
        for i, info in enumerate(items):
            if info.is_dir():
                continue
            row = member(node["id"], i, info.orig_filename, info.file_size)
            row.update(method=info.compress_type, packed_size=info.compress_size,
                       crc32=f"{info.CRC:08x}", path_id=identity(node["id"], 0, info.orig_filename),
                       duplicated_name=len(index[info.orig_filename]) != 1)
            is_rel = node["kind"] == ".slx" and row["kind"] == ".rels"
            is_manifest = node["kind"] == ".jar" and info.orig_filename == "META-INF/MANIFEST.MF"
            is_version = node["kind"] == ".slx" and info.orig_filename == "metadata/mwcorePropertiesReleaseInfo.xml"
            metadata = is_rel or is_manifest or is_version
            payload = None
            expanded += info.file_size
            reason = None
            if row["unsafe_path"] or stat.S_ISLNK(info.external_attr >> 16):
                reason = "unsafe_entry"
            elif info.flag_bits & 1:
                reason = "encrypted"
            elif info.compress_type not in {0, 8, getattr(zipfile, "ZIP_ZSTANDARD", -1)}:
                reason = "unsupported_codec"
            elif (info.file_size > limits.member_bytes or expanded > limits.expanded_bytes
                  or info.file_size > budget["bytes"]
                  or info.file_size > max(1, info.compress_size) * limits.ratio):
                reason = "payload_limit"
            if not reason:
                budget["bytes"] -= info.file_size
                try:
                    if info.compress_type == 93:
                        row["sha256"], head = zstd_member(fp, info, archive.start_dir)
                    else:
                        with archive.open(info) as src:
                            if metadata and info.file_size <= limits.metadata_bytes:
                                payload = src.read(info.file_size + 1)
                                if len(payload) != info.file_size or src.read(1):
                                    raise Skip("size_mismatch")
                                row["sha256"] = hashlib.sha256(payload).hexdigest()
                                head = payload[:64]
                            else:
                                row["sha256"], head = stream_hash(src, info.file_size)
                    annotate(row, info.orig_filename, head)
                except (Skip, OSError, RuntimeError, ValueError, EOFError, zipfile.BadZipFile, zlib.error):
                    reason = "member_read_error"
            if metadata:
                try:
                    if payload is None:
                        raise Skip("metadata_not_read")
                    if is_rel:
                        row["relationships"] = relation_edges(node, info.orig_filename, payload, index, row, budget)
                    elif is_manifest:
                        row["manifest"] = jar_manifest(payload, index, node)
                    elif is_version:
                        release = re.search(rb"<release>(R[0-9]{4}[ab])</release>", payload)
                        if release:
                            row["release_marker"] = release[1].decode("ascii")
                        else:
                            raise Skip("unrecognized_release")
                except (Skip, UnicodeError) as exc:
                    row["metadata_error"] = str(exc) if isinstance(exc, Skip) else "invalid_text"
            row["status"] = reason or "hashed"
            rows.append(row)
        return rows


def seven_members(path, node, tool, limits, budget):
    if not tool:
        raise Skip("sevenzip_not_configured")
    if node["size"] > limits.seven_bytes:
        raise Skip("sevenzip_size_limit")
    proc = subprocess.Popen([str(tool), "l", "-t7z", "-slt", "-ba", "-sccUTF-8", "--", str(path)],
                            cwd=tool.parent, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                            stderr=subprocess.DEVNULL, shell=False,
                            creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
    timer = threading.Timer(limits.timeout, proc.kill)
    timer.start()
    try:
        with proc.stdout:
            raw = proc.stdout.read(limits.seven_output + 1)
        if len(raw) > limits.seven_output:
            raise Skip("sevenzip_output_limit")
        if proc.wait(timeout=limits.timeout):
            raise Skip("sevenzip_list_error")
    finally:
        timer.cancel()
        if proc.poll() is None:
            proc.kill()
        proc.wait()
    rows = []
    for i, block in enumerate(re.split(r"\n{2,}", raw.decode("utf-8").replace("\r\n", "\n").strip())):
        if not block:
            continue
        if i >= limits.members or not budget["members"]:
            raise Skip("member_limit")
        budget["members"] -= 1
        props = {}
        for line in block.splitlines():
            k, sep, val = line.partition(" = ")
            if not sep or k in props:
                raise Skip("sevenzip_ambiguous")
            props[k] = val
        if props.get("Attributes", "").startswith("D") or props.get("Folder") == "+":
            continue
        if not props.get("Path") or not props.get("Size", "").isdigit():
            raise Skip("sevenzip_bad_member")
        row = member(node["id"], i, props["Path"], int(props["Size"]))
        row["status"] = "listed_only"
        row["path_id"] = identity(node["id"], 0, props["Path"])
        if re.fullmatch(r"[A-Fa-f0-9]{8}", props.get("CRC", "")):
            row["declared_crc32"] = props["CRC"].lower()
        rows.append(row)
    return rows


def inventory(root, *, sevenzip=None, limits=Limits(), full=False):
    root = Path(root).resolve(strict=True)
    if not root.is_dir():
        raise Skip("not_directory")
    tool = None
    if sevenzip:
        tool = Path(sevenzip).resolve(strict=True)
        if (not Path(sevenzip).is_absolute() or tool.is_relative_to(root)
                or not tool.is_file() or tool.name.casefold() not in {"7z.exe", "7zz", "7z"}):
            raise Skip("invalid_sevenzip")
    kinds, signatures, archives, member_totals, states, errors = (Counter() for _ in range(6))
    nodes, members = [], []
    budget = {"members": limits.total_members, "bytes": limits.total_expanded,
              "relations": limits.total_relations}
    member_kinds = {}
    family_markers, member_signatures = Counter(), Counter()
    physical_bytes = 0
    dirs = 0
    root_id = identity("tec-v3", 0, "root")
    queue = [(root, root_id, 0)]
    while queue:
        folder, pid, depth = queue.pop()
        dirs += 1
        if depth > limits.levels or dirs + len(nodes) > limits.files:
            raise Skip("filesystem_limit")
        try:
            with os.scandir(folder) as listing:
                entries = []
                for entry in listing:
                    if len(entries) >= limits.files:
                        raise Skip("filesystem_limit")
                    entries.append(entry)
        except OSError:
            errors["directory_access"] += 1
            continue
        for i, entry in enumerate(sorted(entries, key=lambda e: (e.name.casefold(), e.name))):
            ident = identity(pid, i, entry.name)
            path = Path(entry.path)
            try:
                st = path.stat(follow_symlinks=False)
                if stat.S_ISLNK(st.st_mode) or getattr(st, "st_file_attributes", 0) & 0x400:
                    errors["link_or_reparse"] += 1
                    continue
                if stat.S_ISDIR(st.st_mode):
                    queue.append((path, ident, depth+1))
                    continue
                if not stat.S_ISREG(st.st_mode):
                    errors["not_regular"] += 1
                    continue
                if len(nodes) >= limits.files:
                    raise Skip("filesystem_limit")
            except OSError:
                errors["stat_failed"] += 1
                continue
            ext = kind(entry.name)
            kinds[ext] += 1
            physical_bytes += st.st_size
            node = dict(id=ident, parent=pid, ordinal=i, kind=ext, size=st.st_size, sha256=None)
            nodes.append(node)
            try:
                with path.open("rb") as stream:
                    digest, head = stream_hash(stream, st.st_size)
                    node.update(sha256=digest)
                    annotate(node, entry.name, head)
                    signatures[node["signature"]] += 1
                    if ext in ZIP_KINDS or ext == ".7z":
                        archives[ext] += 1
                        if ext == ".7z":
                            rows = seven_members(path, node, tool, limits, budget)
                        else:
                            rows = zip_members(stream, node, limits, budget)
                        members.extend(rows)
                        states.update(x["status"] for x in rows)
                        member_totals[ext] += len(rows)
                        member_kinds.setdefault(ext, Counter()).update(x["kind"] for x in rows)
                        member_signatures.update(x["signature"] for x in rows if "signature" in x)
                        if node.get("family_markers_unique"):
                            family_markers[ext] += 1
                        node.update(member_count=len(rows), member_kinds=dict(Counter(x["kind"] for x in rows)))
                    end = os.fstat(stream.fileno())
                    if (st.st_size, st.st_mtime_ns, st.st_ino) != (end.st_size, end.st_mtime_ns, end.st_ino):
                        raise Skip("changed_during_scan")
            except (Skip, OSError, RuntimeError, ValueError, EOFError, zipfile.BadZipFile,
                    zlib.error, struct.error, subprocess.SubprocessError) as exc:
                reason = str(exc) if isinstance(exc, Skip) else "read_or_container_error"
                node["error"] = reason
                errors[reason] += 1
    manifest_hash = hashlib.sha256()
    for row in nodes + members:
        manifest_hash.update(json.dumps(row, sort_keys=True, separators=(",", ":")).encode() + b"\n")
    summary = dict(schema="tec.v3.inventory/1", files=len(nodes), categories=len(kinds),
                   bytes=physical_bytes, hashed_files=sum(x["sha256"] is not None for x in nodes),
                   by_extension=dict(kinds), signatures=dict(signatures),
                   extensionless_roles=dict(Counter(x.get("role", "unknown") for x in nodes if x["kind"] == NONE)),
                   header_mismatches=dict(Counter(x["kind"] for x in nodes if x.get("signature_matches") is False)),
                   member_kinds_by_container={e: dict(c) for e, c in member_kinds.items()},
                   member_signatures=dict(member_signatures), unique_family_markers=dict(family_markers),
                   slx_relationships=dict(Counter(edge["status"] for x in members for edge in x.get("relationships", []))),
                   slx_releases=dict(Counter(x["release_marker"] for x in members if "release_marker" in x)),
                   metadata_errors=dict(Counter(x["metadata_error"] for x in members if "metadata_error" in x)),
                   jar_entrypoints=dict(Counter(x["manifest"].get("main_class_status", "undeclared")
                                               for x in members if "manifest" in x)),
                   containers=dict(archives), members_by_container=dict(member_totals),
                   reference_members=sum(member_totals[k] for k in REFERENCE),
                   members=len(members), payload_status=dict(states), errors=dict(errors),
                   complete_index=not errors, complete_member_hashes=not errors and states["hashed"] == len(members),
                   manifest_sha256=manifest_hash.hexdigest(), depth=1)
    if full:
        return {"summary": summary, "files": nodes, "members": members}
    return summary


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path)
    parser.add_argument("--sevenzip", type=Path)
    parser.add_argument("--full", action="store_true", help="Include pseudonymous occurrence records")
    parser.add_argument("--output", type=Path, help="New JSON outside the source tree")
    args = parser.parse_args()
    try:
        root = args.root.resolve(strict=True)
        if args.output and args.output.resolve().is_relative_to(root):
            raise Skip("output_inside_source")
        data = inventory(root, sevenzip=args.sevenzip, full=args.full)
        summary = data["summary"] if args.full else data
        if args.output:
            with args.output.open("x", encoding="utf-8", newline="\n") as dst:
                json.dump(data, dst, sort_keys=True, indent=2)
                dst.write("\n")
        print(json.dumps(summary, sort_keys=True))
        return 0 if summary["complete_index"] else 1
    except (OSError, Skip, ValueError) as exc:
        print(json.dumps({"error": str(exc) if isinstance(exc, Skip) else "input_or_output_error"}))
        return 2


if __name__ == "__main__":
    raise SystemExit(main())
