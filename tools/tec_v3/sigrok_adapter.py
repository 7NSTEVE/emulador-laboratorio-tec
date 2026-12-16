"""UART 8N1 through sigrok: sampled legacy input and a pinned local physical capture."""
import configparser
import hashlib
import io
import json
import os
import pathlib
import re
import subprocess
import tempfile
import zipfile

NATIVE_SIGROK_CANDIDATES = (
    pathlib.Path(r"D:\DevTools\sigrok-cli\0.7.2\sigrok-cli.exe"),
    pathlib.Path(r"D:\DevTools\sigrok-cli\sigrok-cli.exe"),
)

# The Windows sigrok distribution includes this example in examples/.
# There is no user-supplied file or executable path in this capture mode.
_OFFICIAL_EXE = NATIVE_SIGROK_CANDIDATES[0]
_OFFICIAL_EXE_BYTES = 13_093_621
_OFFICIAL_EXE_SHA256 = "54c6529790be7923e0f4b77710a2f0653c3534d1e6f19780db27d8f465356699"
_CAPTURE_ID = "mtk3339_8n1_9600"
_CAPTURE_PATH = _OFFICIAL_EXE.parent / "examples" / f"{_CAPTURE_ID}.sr"
_CAPTURE_BYTES = 5_442
_CAPTURE_SHA256 = "561343ebf500406aabb2d2f3c801a22eaf0a975fe859771b06005619e5e6643a"
_CAPTURE_SAMPLES = 845_282
_CAPTURE_SAMPLE_RATE = 200_000
_CAPTURE_BAUD = 9_600

WORKER = r'''
import json, pathlib, re, subprocess, tempfile
r=json.load(__import__("sys").stdin)
with tempfile.TemporaryDirectory(prefix="lab-sigrok-") as d:
    p=pathlib.Path(d)/"uart.bin"
    p.write_bytes(bytes(r["samples"]))
    cmd=["sigrok-cli","-i",str(p),"-I",f'binary:numchannels=1:samplerate={r["sample_rate_hz"]}',
         "-P",f'uart:rx=0:baudrate={r["baudrate"]}',"-A","uart=rx-data","--protocol-decoder-samplenum"]
    a=subprocess.run(cmd,capture_output=True,text=True,timeout=25)
    if a.returncode:raise RuntimeError(a.stderr[-2500:])
    frames=[]
    for line in a.stdout.splitlines():
        m=re.fullmatch(r"(\d+)-(\d+)\s+uart-\d+:\s+([0-9a-fA-F]{2})\s*",line)
        if not m:raise RuntimeError("unexpected UART annotation: "+line)
        frames.append({"start_sample":int(m[1]),"end_sample":int(m[2]),"byte":int(m[3],16)})
    data=[f["byte"] for f in frames]
    version=subprocess.check_output(["dpkg-query","-W","-f=${Version}","libsigrokdecode4"],text=True).strip()
print("LAB_WSL_RESULT="+json.dumps({"ok":r["expected"] is None or data==r["expected"],"backend":"libsigrokdecode","runtime":"wsl2","version":version,"bytes":data,"frames":frames,"sample_rate_hz":r["sample_rate_hz"],"baudrate":r["baudrate"],"scope":"UART 8N1 sampled logic, independent of live acquisition"}))
'''


def find_native_sigrok() -> pathlib.Path | None:
    env_p = os.environ.get("LAB_SIGROK_CLI")
    if env_p and pathlib.Path(env_p).is_file():
        return pathlib.Path(env_p)
    for cand in NATIVE_SIGROK_CANDIDATES:
        if cand.is_file():
            return cand
    return None


def validate(r):
    if not isinstance(r, dict) or r.get("kind") != "uart_8n1":
        raise ValueError("expected uart_8n1")
    samples, fs, baud = r.get("samples"), r.get("sample_rate_hz"), r.get("baudrate")
    if not isinstance(samples, list) or not 16 <= len(samples) <= 262144 or any(type(x) is not int or x not in (0, 1) for x in samples):
        raise ValueError("expected 16..262144 binary logic samples")
    if type(fs) is not int or type(baud) is not int or not 50 <= baud <= 3000000 or not 8 * baud <= fs <= 100000000:
        raise ValueError("invalid baudrate or sample rate (at least 8 samples/bit)")
    expected = r.get("expected")
    if expected is not None and (not isinstance(expected, list) or len(expected) > 8192 or any(type(x) is not int or not 0 <= x <= 255 for x in expected)):
        raise ValueError("expected must be a byte array")
    return {"samples": samples, "sample_rate_hz": fs, "baudrate": baud, "expected": expected}


def _evaluate_native(r, exe: pathlib.Path, *, direction="rx"):
    with tempfile.TemporaryDirectory(prefix="lab-sigrok-") as d:
        p = pathlib.Path(d) / "uart.bin"
        p.write_bytes(bytes(r["samples"]))
        cmd = [
            str(exe),
            "-i", str(p),
            "-I", f'binary:numchannels=1:samplerate={r["sample_rate_hz"]}',
            "-P", f'uart:{direction}=0:baudrate={r["baudrate"]}',
            "-A", f"uart={direction}-data",
            "--protocol-decoder-samplenum",
        ]
        a = subprocess.run(cmd, cwd=str(exe.parent), capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=30)
        if a.returncode:
            raise RuntimeError("native sigrok-cli failed: " + a.stderr[-2500:] + a.stdout[-1000:])
        frames = []
        for line in a.stdout.splitlines():
            line = line.strip()
            if not line:
                continue
            m = re.fullmatch(r"(\d+)-(\d+)\s+uart-\d+:\s+([0-9a-fA-F]{2})", line)
            if not m:
                raise RuntimeError("unexpected UART annotation: " + line)
            frames.append({"start_sample": int(m[1]), "end_sample": int(m[2]), "byte": int(m[3], 16)})
        data = [f["byte"] for f in frames]
        ver_out = subprocess.check_output([str(exe), "--version"], cwd=str(exe.parent), text=True, encoding="utf-8", errors="replace", timeout=15)
        ver_m = re.search(r"libsigrokdecode\s+([^\s(]+)", ver_out)
        version = ver_m.group(1) if ver_m else ver_out.splitlines()[0].strip()
    return {
        "ok": r["expected"] is None or data == r["expected"],
        "backend": "libsigrokdecode",
        "runtime": "native-windows-x64",
        "version": version,
        "bytes": data,
        "frames": frames,
        "sample_rate_hz": r["sample_rate_hz"],
        "baudrate": r["baudrate"],
        "scope": "UART 8N1 sampled logic, independent of live acquisition",
    }


def _validate_capture_request(request):
    allowed = {"kind", "protocol", "capture_id", "start_sample", "sample_count", "expected"}
    if request.get("protocol") != "uart" or request.get("capture_id") != _CAPTURE_ID or request.keys() - allowed:
        raise ValueError("expected protocol_decode/uart with the pinned MTK3339 capture_id")
    start, count = request.get("start_sample"), request.get("sample_count")
    if (type(start) is not int or type(count) is not int or start < 0 or
            not 256 <= count <= 262_144 or start + count > _CAPTURE_SAMPLES):
        raise ValueError("capture window must contain 256..262144 samples within the official capture")
    expected = request.get("expected")
    if expected is not None and (not isinstance(expected, list) or not 1 <= len(expected) <= 8192 or any(
            type(x) is not int or not 0 <= x <= 255 for x in expected)):
        raise ValueError("expected must be a nonempty byte array")
    return start, count, expected


def _read_official_uart_window(start, count):
    # The archive is a bounded, immutable snapshot; never extract entries to disk.
    try:
        with _CAPTURE_PATH.open("rb") as stream:
            raw = stream.read(_CAPTURE_BYTES + 1)
    except OSError as exc:
        raise RuntimeError("the official native sigrok capture is unavailable") from exc
    if len(raw) != _CAPTURE_BYTES or hashlib.sha256(raw).hexdigest() != _CAPTURE_SHA256:
        raise RuntimeError("official sigrok capture size or SHA-256 mismatch")

    with zipfile.ZipFile(io.BytesIO(raw)) as session:
        members = session.infolist()
        if len(members) != 3 or set(session.namelist()) != {"version", "metadata", "logic-1"}:
            raise RuntimeError("unexpected sigrok session members")
        if (session.getinfo("version").file_size != 1 or session.read("version") != b"1" or
                not 1 <= session.getinfo("metadata").file_size <= 1024 or
                session.getinfo("logic-1").file_size != _CAPTURE_SAMPLES):
            raise RuntimeError("unexpected sigrok session member size or version")
        metadata = configparser.ConfigParser(interpolation=None)
        # Old libsigrok indented the trigger key; strip per line, not within values.
        metadata.read_string("\n".join(line.strip() for line in session.read("metadata").decode("ascii").splitlines()))
        device = metadata["device 1"]
        if any(device.get(k) != val for k, val in {
            "driver": "ols", "capturefile": "logic-1", "unitsize": "1",
            "samplerate": "200 kHz", "probe1": "TX"
        }.items()):
            raise RuntimeError("unexpected capture channel or timing metadata")
        with session.open("logic-1") as logic:
            logic.seek(start)
            window = logic.read(count)
    if len(window) != count:
        raise RuntimeError("official sigrok capture returned an incomplete sample window")
    return bytes(sample & 1 for sample in window)


def _require_official_sigrok():
    # Enforce the pinned native distribution for this capture. In particular,
    # LAB_SIGROK_CLI may still affect the legacy synthetic path, not this one.
    digest = hashlib.sha256()
    try:
        with _OFFICIAL_EXE.open("rb") as stream:
            remaining = _OFFICIAL_EXE_BYTES
            while remaining:
                block = stream.read(min(remaining, 65_536))
                if not block:
                    break
                digest.update(block)
                remaining -= len(block)
            if remaining or stream.read(1) or digest.hexdigest() != _OFFICIAL_EXE_SHA256:
                raise RuntimeError("native sigrok executable size or SHA-256 mismatch")
    except OSError as exc:
        raise RuntimeError("the pinned native sigrok executable is unavailable; no WSL fallback for this mode") from exc
    return _OFFICIAL_EXE


def _evaluate_official_uart(request):
    start, count, expected = _validate_capture_request(request)
    if os.environ.get("LAB_USE_WSL") == "1":
        raise ValueError("protocol_decode with the official capture requires native Windows sigrok")
    samples = _read_official_uart_window(start, count)
    exe = _require_official_sigrok()
    out = _evaluate_native({
        "samples": samples, "sample_rate_hz": _CAPTURE_SAMPLE_RATE,
        "baudrate": _CAPTURE_BAUD, "expected": expected,
    }, exe, direction="tx")
    frames = out["frames"]
    if any(not 0 <= row["start_sample"] < row["end_sample"] <= count for row in frames):
        raise RuntimeError("sigrok returned an annotation outside the requested capture window")
    for row in frames:
        row["start_sample"] += start
        row["end_sample"] += start
    out.update({
        "ok": bool(frames) and out["ok"],
        "capture_id": _CAPTURE_ID, "source_format": "sigrok_sr",
        "capture_type": "physical_reference_example", "channel": "TX",
        "capture_sha256": _CAPTURE_SHA256, "sigrok_exe_sha256": _OFFICIAL_EXE_SHA256,
        "sample_window_sha256": hashlib.sha256(samples).hexdigest(),
        "start_sample": start, "sample_count": count, "capture_sample_count": _CAPTURE_SAMPLES,
        "scope": "UART 8N1 data annotations from a pinned physical reference; not live acquisition or VCD",
    })
    if not frames:
        out["error"] = "no UART data annotations in the capture window"
    elif not out["ok"]:
        out["error"] = "UART bytes do not match expected data"
    return out


def _evaluate_sampled_protocol(request):
    proto = request.get("protocol")
    if proto not in ("uart", "spi", "i2c", "can"):
        raise ValueError("protocol must be one of uart, spi, i2c, can")
    if os.environ.get("LAB_USE_WSL") == "1":
        raise ValueError("protocol_decode requires native Windows sigrok")
    exe = find_native_sigrok()
    if exe is None:
        raise RuntimeError("native sigrok-cli.exe not found")

    vcd_text = request.get("vcd_text")
    channels = request.get("channels")
    fs = request.get("sample_rate_hz", 1000000)
    if type(fs) is not int or not 100 <= fs <= 100_000_000:
        raise ValueError("invalid sample_rate_hz")

    options = request.get("options") or {}
    if not isinstance(options, dict):
        raise ValueError("options must be a dict")
    for k, v in options.items():
        if not re.fullmatch(r"[A-Za-z0-9_]{1,24}", str(k)) or not re.fullmatch(r"[A-Za-z0-9._-]{1,32}", str(v)):
            raise ValueError(f"invalid decoder option {k}={v}")

    with tempfile.TemporaryDirectory(prefix="lab-sigrok-proto-") as td:
        p = pathlib.Path(td)
        if vcd_text is not None:
            if not isinstance(vcd_text, str) or not 16 <= len(vcd_text) <= 262_144:
                raise ValueError("vcd_text must be 16..262144 chars")
            inp = p / "capture.vcd"
            inp.write_text(vcd_text, encoding="utf-8")
            in_fmt = "vcd"
            proto_spec = proto
            if options:
                proto_spec += ":" + ":".join(f"{k}={v}" for k, v in options.items())
        elif isinstance(channels, dict) and channels:
            names = list(channels.keys())
            if len(names) > 8:
                raise ValueError("at most 8 channels supported")
            n_samples = len(channels[names[0]])
            if not 8 <= n_samples <= 262_144:
                raise ValueError("channel length must be 8..262144")
            packed = bytearray(n_samples)
            for idx, nm in enumerate(names):
                if not re.fullmatch(r"[A-Za-z0-9_]{1,16}", str(nm)):
                    raise ValueError("invalid channel name")
                arr = channels[nm]
                if not isinstance(arr, list) or len(arr) != n_samples or any(type(x) is not int or x not in (0, 1) for x in arr):
                    raise ValueError(f"invalid binary samples for channel {nm}")
                for s_i, bit in enumerate(arr):
                    if bit:
                        packed[s_i] |= (1 << idx)
            inp = p / "capture.bin"
            inp.write_bytes(bytes(packed))
            in_fmt = f"binary:numchannels={len(names)}:samplerate={fs}"
            ch_map = [f"{nm}={idx}" for idx, nm in enumerate(names)]
            opt_map = [f"{k}={v}" for k, v in options.items()]
            proto_spec = proto + ":" + ":".join(ch_map + opt_map)
        else:
            raise ValueError("protocol_decode requires capture_id, channels, or vcd_text")

        cmd = [str(exe), "-i", str(inp), "-I", in_fmt, "-P", proto_spec, "--protocol-decoder-samplenum"]
        a = subprocess.run(cmd, cwd=str(exe.parent), capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=30)
        if a.returncode != 0:
            raise RuntimeError("native sigrok protocol_decode failed: " + a.stderr[-2000:] + a.stdout[-1000:])
        annotations = [ln.strip() for ln in a.stdout.splitlines() if ln.strip()]
        ver_out = subprocess.check_output([str(exe), "--version"], cwd=str(exe.parent), text=True, encoding="utf-8", errors="replace", timeout=15)
        ver_m = re.search(r"libsigrokdecode\s+([^\s(]+)", ver_out)
        version = ver_m.group(1) if ver_m else ver_out.splitlines()[0].strip()

    return {
        "ok": len(annotations) > 0,
        "backend": "libsigrokdecode",
        "runtime": "native-windows-x64",
        "version": version,
        "protocol": proto,
        "sample_rate_hz": fs,
        "annotations": annotations[:512],
        "annotation_count": len(annotations),
        "scope": f"native sigrok {proto.upper()} protocol decoding from digital samples/VCD",
    }


def evaluate(request):
    if isinstance(request, dict) and request.get("kind") == "protocol_decode":
        if "capture_id" in request or ("channels" not in request and "vcd_text" not in request):
            return _evaluate_official_uart(request)
        return _evaluate_sampled_protocol(request)
    r = validate(request)
    if os.environ.get("LAB_USE_WSL") != "1":
        exe = find_native_sigrok()
        if exe is not None:
            return _evaluate_native(r, exe)
    distro = os.environ.get("LAB_WSL_DISTRO", "Ubuntu")
    if not re.fullmatch(r"[A-Za-z0-9_. -]{1,80}", distro):
        raise ValueError("invalid distro")
    p = subprocess.run(
        ["wsl.exe", "--distribution", distro, "--exec", "python3", "-c", WORKER],
        input=json.dumps(r), capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=60,
    )
    rows = [s.split("=", 1)[1] for s in p.stdout.splitlines() if s.startswith("LAB_WSL_RESULT=")]
    if p.returncode or len(rows) != 1:
        raise RuntimeError("sigrok worker: " + p.stderr[-2500:] + p.stdout[-1000:])
    return json.loads(rows[0])
