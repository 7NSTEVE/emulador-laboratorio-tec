"""Non-destructive gltfpack candidate stage for the TEC Blender asset pipeline.

Never promotes an asset to the runtime bundle. Compare renderings and interaction
anchors before accepting a candidate; structural checks are not visual proof.
"""
import argparse
from collections import Counter
import hashlib
import json
import os
from pathlib import Path
import struct
import subprocess
import tempfile

DEFAULT_EXE = Path(r"D:\DevTools\meshoptimizer\1.3\gltfpack.exe")


def digest(data):
    return hashlib.sha256(data).hexdigest()


def glb_json(data):
    if len(data) < 20 or struct.unpack_from("<4sII", data) != (b"glTF", 2, len(data)):
        raise ValueError("invalid GLB header")
    n, kind = struct.unpack_from("<I4s", data, 12)
    if kind != b"JSON" or n + 20 > len(data):
        raise ValueError("invalid GLB JSON chunk")
    return json.loads(data[20:20+n])


def names(doc, field):
    return Counter(o["name"] for o in doc.get(field, []) if o.get("name"))


def optimize_candidate(source, destination_dir, executable=None):
    source = Path(source).resolve(strict=True)
    exe = Path(executable or os.environ.get("LAB_GLTFPACK_EXE") or DEFAULT_EXE).resolve(strict=True)
    destination_dir = Path(destination_dir).resolve()
    if source.suffix.lower() != ".glb":
        raise ValueError("expected GLB input")
    target = destination_dir / (source.stem + ".candidate.glb")
    report = destination_dir / (source.stem + ".meshoptimizer.json")
    if target == source or target.exists() or report.exists():
        raise FileExistsError("candidate and report must be new files")
    raw = source.read_bytes()
    before = glb_json(raw)
    destination_dir.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="tec-meshopt-", dir=destination_dir) as temp:
        tmp = Path(temp) / "candidate.glb"
        # No simplification, quantization, texture conversion or compression.
        args = ["-noq", "-kn", "-km", "-ke", "-kv", "-af", "0"]
        run = subprocess.run([str(exe), "-i", str(source), "-o", str(tmp), *args],
                             capture_output=True, text=True, errors="replace", timeout=180)
        if run.returncode:
            raise RuntimeError(f"gltfpack exit {run.returncode}: {run.stderr}")
        data = tmp.read_bytes()
        after = glb_json(data)
        if source.read_bytes() != raw:
            raise RuntimeError("source changed during optimization; do not use candidate")
        missing = {key: dict(names(before, key) - names(after, key))
                   for key in ("nodes", "materials")}
        result = {
            "schema": "tec.meshoptimizer-candidate/1",
            "source": str(source), "candidate": str(target),
            "source_sha256": digest(raw), "candidate_sha256": digest(data),
            "source_bytes": len(raw), "candidate_bytes": len(data),
            "size_change_percent": 100 * (len(data) / len(raw) - 1),
            "source_unchanged": True, "flags": args,
            "missing_named_items": missing,
            "source_extensions_required": before.get("extensionsRequired", []),
            "candidate_extensions_required": after.get("extensionsRequired", []),
            "structural_name_check": not any(missing.values()),
            "visual_parity_verified": False, "runtime_promoted": False,
            "stdout": run.stdout, "stderr": run.stderr
        }
        with target.open("xb") as f:
            f.write(data)
        with report.open("x", encoding="utf-8") as f:
            json.dump(result, f, indent=2)
        return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("destination", type=Path)
    parser.add_argument("--exe", type=Path)
    a = parser.parse_args()
    print(json.dumps(optimize_candidate(a.source, a.destination, a.exe), indent=2))

